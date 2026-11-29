// The home's servers: Retail (PlayOnline as installed, its own login; always first, not one to edit or delete) and the private
// servers the player adds, which VanaCore logs in to itself as XI Loader does (VanaCore.exe --server --user --password, and
// --loginversion for a version picked). Each private server has a folder, servers\<id>\: server.ini (its name, host, XI Loader
// version, link, icon, game files, and its accounts as <n>=<user>|<password>, the password sealed for this Windows user:
// DPAPI, as hex), its settings file vanacore.ini (a copy of Retail's when it's made: its graphics and Pivot its own), and its
// icon. vanacore.ini's [app.servers] lists their folders in order, [app] server the one picked ("" Retail).
//
// Add a server: the directory (kListings: a server's name, host, link and icon filled in), another launcher's install (its
// game files, server, XI Loader, Pivot overlays and Ashita / Windower addons found; the addons copied into VanaCore when it's
// saved), or by hand. The same form edits one.
#include "home.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wincrypt.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <deque>
#include <iterator>

#pragma comment(lib, "crypt32.lib")

namespace vcapp {

namespace {

constexpr std::size_t kNameMost = 40, kHostMost = 128, kLinkMost = 200, kUserMost = 64, kPasswordMost = 128; // the fields' most

// The directory: servers a player can add with their details filled in (icon: an RCDATA resource of VanaCoreApp.Dll.rc).
// `own`: it needs its own client (its launcher installs it), else it plays on the retail install.
struct Listing {
    const wchar_t *name, *host, *version, *link, *icon;
    bool own;
};
constexpr Listing kListings[] = {
    {L"CatsEyeXI", L"server.catseyexi.com", L"", L"https://discord.gg/catseyexi", L"res:SERVER_CATSEYEXI", true},
};

// The XI Loader versions the form offers ("": Auto); VanaCore's login speaks 2.x and 3.x
struct LoginVersion {
    const wchar_t *value, *label;
};
constexpr LoginVersion kVersions[] = {{L"", L"Auto"},        {L"3.0.0", L"3.0.0"}, {L"2.2.0", L"2.2.0"}, {L"2.1.2", L"2.1.2"},
                                      {L"2.1.0", L"2.1.0"}, {L"2.0.1", L"2.0.1"}, {L"2.0.0", L"2.0.0"}};

// A server's initials tile without an icon: its colour and its letters' (by its folder's name, so it keeps them)
constexpr std::uint32_t kTiles[][2] = {{0x9B6BFF, 0xFFFFFF}, {0xEE6F78, 0xFFFFFF}, {0x5FD3B3, 0x0B1020},
                                       {0x7AA2F7, 0x0B1020}, {0xE8B45C, 0x1A1408}, {0x2F8F7A, 0xFFFFFF}};

bool exists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool is_folder(const std::wstring& path)
{
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool same(const std::wstring& a, const std::wstring& b)
{
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

std::wstring trimmed(const std::wstring& s)
{
    const std::size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? std::wstring() : s.substr(a, b - a + 1);
}

std::wstring parent(const std::wstring& path)
{
    const std::size_t at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? std::wstring() : path.substr(0, at);
}

std::wstring leaf(const std::wstring& path)
{
    const std::size_t at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? path : path.substr(at + 1);
}

HMODULE module_self()
{
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&module_self), &module);
    return module;
}

// The keys of a section of `ini`, in their numbers' order when they're numbers
std::vector<std::wstring> keys_of(const std::wstring& ini, const wchar_t* section)
{
    std::vector<wchar_t> keys(16384);
    const DWORD n = GetPrivateProfileStringW(section, nullptr, L"", keys.data(), static_cast<DWORD>(keys.size()), ini.c_str());
    std::vector<std::wstring> out;
    for (const wchar_t* key = keys.data(); key < keys.data() + n && *key != 0; key += wcslen(key) + 1)
        out.push_back(key);
    std::stable_sort(out.begin(), out.end(), [](const std::wstring& a, const std::wstring& b) { return _wtoi(a.c_str()) < _wtoi(b.c_str()); });
    return out;
}

std::wstring read_ini(const std::wstring& ini, const wchar_t* section, const wchar_t* key)
{
    wchar_t text[4096] = {};
    GetPrivateProfileStringW(section, key, L"", text, 4096, ini.c_str());
    return text;
}

// `text` sealed for this Windows user (CryptProtectData), as hex; "" when it couldn't be
std::wstring seal(const std::wstring& text)
{
    if (text.empty())
        return {};
    DATA_BLOB in{static_cast<DWORD>(text.size() * sizeof(wchar_t)), reinterpret_cast<BYTE*>(const_cast<wchar_t*>(text.data()))}, out{};
    if (!CryptProtectData(&in, L"VanaCore server", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return {};
    static const wchar_t kHex[] = L"0123456789abcdef";
    std::wstring hex;
    hex.reserve(out.cbData * 2);
    for (DWORD i = 0; i < out.cbData; ++i) {
        hex += kHex[out.pbData[i] >> 4];
        hex += kHex[out.pbData[i] & 15];
    }
    LocalFree(out.pbData);
    return hex;
}

// seal()'s hex opened again: false when it can't be (sealed by another Windows user or PC, or not hex)
bool unseal(const std::wstring& hex, std::wstring& text)
{
    text.clear();
    if (hex.empty() || hex.size() % 2 != 0)
        return false;
    std::vector<BYTE> bytes(hex.size() / 2);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const auto nibble = [](wchar_t c) { return c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : -1; };
        const int hi = nibble(hex[i * 2]), lo = nibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0)
            return false;
        bytes[i] = static_cast<BYTE>(hi * 16 + lo);
    }
    DATA_BLOB in{static_cast<DWORD>(bytes.size()), bytes.data()}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return false;
    text.assign(reinterpret_cast<const wchar_t*>(out.pbData), out.cbData / sizeof(wchar_t));
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return true;
}

// One argument as the C runtime reads it back (CommandLineToArgvW's rules): in quotes, a quote and the backslashes before it
// escaped
std::wstring quoted(const std::wstring& arg)
{
    std::wstring out = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t c : arg) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}

// The first `name` (a file, or a folder with `folder`) under `root`, a level at a time down to `depth` (so a game's folder is
// found before its ROM folders are walked), looking in 4000 folders at most; "" when there's none
std::wstring find_under(const std::wstring& root, const wchar_t* name, int depth, bool folder = false)
{
    std::deque<std::pair<std::wstring, int>> queue{{root, 0}};
    int looked = 0;
    while (!queue.empty() && looked++ < 4000) {
        const auto [at, level] = queue.front();
        queue.pop_front();
        const std::wstring here = at + L"\\" + name;
        if (folder ? is_folder(here) : exists(here) && !is_folder(here))
            return here;
        if (level >= depth)
            continue;
        WIN32_FIND_DATAW found{};
        const HANDLE find = FindFirstFileW((at + L"\\*").c_str(), &found);
        if (find == INVALID_HANDLE_VALUE)
            continue;
        do {
            const std::wstring sub = found.cFileName;
            if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 || sub == L"." || sub == L".." ||
                _wcsnicmp(sub.c_str(), L"ROM", 3) == 0 || same(sub, L"sound") || same(sub, L"node_modules") || sub[0] == L'.')
                continue;
            queue.push_back({at + L"\\" + sub, level + 1});
        } while (FindNextFileW(find, &found));
        FindClose(find);
    }
    return {};
}

// A folder name from `name`: lower case letters and digits, a dash for the rest
std::wstring slug(const std::wstring& name)
{
    std::wstring out;
    for (const wchar_t c : name) {
        if (iswalnum(c) && c < 128)
            out += static_cast<wchar_t>(towlower(c));
        else if (!out.empty() && out.back() != L'-')
            out += L'-';
    }
    while (!out.empty() && out.back() == L'-')
        out.pop_back();
    return out.empty() ? L"server" : out;
}

// Writes `bytes` to `path`
bool write_file(const std::wstring& path, const void* bytes, DWORD size)
{
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    const bool ok = WriteFile(file, bytes, size, &written, nullptr) && written == size;
    CloseHandle(file);
    return ok;
}

} // namespace

// --- the servers -------------------------------------------------------------------------------------------------------

std::wstring Home::server_dir(const Server& s) const
{
    return dir_ + L"\\servers\\" + s.id;
}

// Its settings file: a private server's, or Retail's profile picked (vanacore.ini, vanacore.profile-<n>.ini)
std::wstring Home::server_ini(const Server& s) const
{
    if (s.retail())
        return s.account >= 0 && s.account < static_cast<int>(s.accounts.size()) ? dir_ + L"\\" + s.accounts[s.account].file : app_ini_;
    return server_dir(s) + L"\\vanacore.ini";
}

// Every settings file: vanacore.ini, Retail's other profiles', and each private server's (`retail_install`: only those
// playing on the retail install)
std::vector<std::wstring> Home::settings_files(bool retail_install) const
{
    std::vector<std::wstring> out{app_ini_};
    for (const Server& s : servers_) {
        if (s.retail()) {
            for (const Account& a : s.accounts)
                if (!same(a.file, L"vanacore.ini"))
                    out.push_back(dir_ + L"\\" + a.file);
        } else if (!retail_install || !s.own) {
            out.push_back(server_ini(s));
        }
    }
    return out;
}

void Home::load_servers()
{
    servers_.clear();
    // Retail and its profiles ([app.profiles] <n>=<name>|<file>, the one picked [app] profile; vanacore.ini's always one)
    Server retail;
    retail.name = L"Retail";
    retail.colour = ui::pal::accent_lo;
    for (const std::wstring& key : keys_of(app_ini_, L"app.profiles")) {
        const std::wstring value = ini_get(L"app.profiles", key.c_str());
        const std::size_t bar = value.rfind(L'|');
        if (bar == std::wstring::npos || !std::iswdigit(key[0]))
            continue;
        const std::wstring name = trimmed(value.substr(0, bar)), file = trimmed(value.substr(bar + 1));
        if (!name.empty() && !file.empty() && file.find_first_of(L"\\/:") == std::wstring::npos)
            retail.accounts.push_back({name, L"", file});
    }
    if (std::none_of(retail.accounts.begin(), retail.accounts.end(), [](const Account& a) { return same(a.file, L"vanacore.ini"); }))
        retail.accounts.insert(retail.accounts.begin(), Account{L"Default", L"", L"vanacore.ini"});
    const std::wstring profile = ini_get(L"app", L"profile");
    for (std::size_t i = 0; i < retail.accounts.size(); ++i)
        if (same(retail.accounts[i].user, profile))
            retail.account = static_cast<int>(i);
    servers_.push_back(retail);
    std::vector<std::wstring> ids;
    std::vector<std::wstring> old; // (the App 0.1.5 test build's host|user|version|password lines: made into folders)
    for (const std::wstring& key : keys_of(app_ini_, L"app.servers")) {
        const std::wstring value = trimmed(ini_get(L"app.servers", key.c_str()));
        if (value.find(L'|') != std::wstring::npos)
            old.push_back(value);
        else if (!value.empty() && std::iswdigit(key[0]))
            ids.push_back(value);
    }
    for (const std::wstring& id : ids) {
        const std::wstring file = dir_ + L"\\servers\\" + id + L"\\server.ini";
        if (!exists(file) || id.find_first_of(L"\\/:.") != std::wstring::npos)
            continue;
        Server s;
        s.id = id;
        s.name = trimmed(read_ini(file, L"server", L"name"));
        s.name = s.name.empty() ? id : s.name;
        s.host = trimmed(read_ini(file, L"server", L"host"));
        s.version = trimmed(read_ini(file, L"server", L"version"));
        s.link = trimmed(read_ini(file, L"server", L"link"));
        const std::wstring icon = trimmed(read_ini(file, L"server", L"icon"));
        s.icon = icon.empty() || icon.rfind(L"res:", 0) == 0 || icon.find(L':') != std::wstring::npos ? icon : server_dir(s) + L"\\" + icon;
        s.own = same(read_ini(file, L"server", L"files"), L"own");
        s.folder = trimmed(read_ini(file, L"server", L"folder"));
        for (const std::wstring& key : keys_of(file, L"accounts")) {
            const std::wstring value = read_ini(file, L"accounts", key.c_str());
            const std::size_t bar = value.rfind(L'|');
            if (bar != std::wstring::npos && bar > 0)
                s.accounts.push_back({value.substr(0, bar), value.substr(bar + 1)});
        }
        s.account = std::max(0, std::min(_wtoi(read_ini(file, L"server", L"account").c_str()), static_cast<int>(s.accounts.size()) - 1));
        std::size_t hash = 0;
        for (const wchar_t c : id)
            hash = hash * 31 + c;
        s.colour = kTiles[hash % 6][0], s.ink = kTiles[hash % 6][1];
        ensure_boot(s, false); // (one from before servers had their own boot script: its own now, Retail's copied)
        servers_.push_back(s);
    }
    for (const std::wstring& line : old) { // host|user|version|sealed
        std::wstring parts[4];
        std::size_t from = 0;
        for (int n = 0; n < 4; ++n) {
            const std::size_t bar = n == 3 ? std::wstring::npos : line.find(L'|', from);
            parts[n] = line.substr(from, bar == std::wstring::npos ? std::wstring::npos : bar - from);
            from = bar == std::wstring::npos ? line.size() : bar + 1;
        }
        if (trimmed(parts[0]).empty())
            continue;
        form_ = Server{};
        form_.name = form_.host = trimmed(parts[0]);
        form_.version = trimmed(parts[2]);
        editing_ = -1;
        import_.reset();
        account_password_.clear();
        std::wstring password;
        const bool opened = unseal(parts[3], password);
        SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
        close_form(true);
        Server& made = servers_.back();
        if (!parts[1].empty() && opened)
            made.accounts.push_back({parts[1], parts[3]});
        save_server(made);
    }
    if (!old.empty())
        save_servers();
    view_ = kServerView;
    tab_ = kOverview;
    account_form_ = -2;
    field_ = -1;
    const std::wstring picked = ini_get(L"app", L"server");
    server_ = 0;
    for (std::size_t i = 1; i < servers_.size(); ++i)
        if (same(servers_[i].id, picked))
            server_ = static_cast<int>(i);
    ini_ = server_ini(current());
}

// [app.servers] as the list has it (its keys taken out one by one: the section's notes stay), [app] server the one picked
void Home::save_servers()
{
    for (const std::wstring& key : keys_of(app_ini_, L"app.servers"))
        ini_set(L"app.servers", key.c_str(), nullptr);
    for (std::size_t i = 1; i < servers_.size(); ++i)
        ini_set(L"app.servers", std::to_wstring(i - 1).c_str(), &servers_[i].id);
    ini_set(L"app", L"server", &current().id);
}

// Its server.ini as it is now (its icon by its file's name when the file's in its folder); Retail's profiles in
// [app.profiles] (its keys taken out one by one: the section's notes stay), [app] profile the one picked
void Home::save_server(const Server& s)
{
    if (s.retail()) {
        for (const std::wstring& key : keys_of(app_ini_, L"app.profiles"))
            ini_set(L"app.profiles", key.c_str(), nullptr);
        for (std::size_t i = 0; i < s.accounts.size(); ++i) {
            const std::wstring value = s.accounts[i].user + L"|" + s.accounts[i].file;
            ini_set(L"app.profiles", std::to_wstring(i).c_str(), &value);
        }
        if (!s.accounts.empty())
            ini_set(L"app", L"profile", &s.accounts[s.account].user);
        return;
    }
    const std::wstring file = server_dir(s) + L"\\server.ini";
    const std::wstring folder = server_dir(s) + L"\\";
    const std::wstring icon = s.icon.size() > folder.size() && _wcsnicmp(s.icon.c_str(), folder.c_str(), folder.size()) == 0 ? s.icon.substr(folder.size()) : s.icon;
    const std::wstring files = s.own ? L"own" : L"retail", account = std::to_wstring(s.account);
    const std::pair<const wchar_t*, const std::wstring*> keys[] = {{L"name", &s.name}, {L"host", &s.host},     {L"version", &s.version}, {L"link", &s.link},
                                                                   {L"icon", &icon},   {L"files", &files},    {L"folder", &s.folder},   {L"account", &account}};
    for (const auto& [key, value] : keys)
        set_in(file, L"server", key, value);
    WritePrivateProfileStringW(L"accounts", nullptr, nullptr, file.c_str());
    for (std::size_t i = 0; i < s.accounts.size(); ++i) {
        const std::wstring value = s.accounts[i].user + L"|" + s.accounts[i].sealed;
        set_in(file, L"accounts", std::to_wstring(i).c_str(), &value);
    }
}

// The server START uses, its settings on the tabs
void Home::use_server(int index)
{
    if (index < 0 || index >= static_cast<int>(servers_.size()))
        return;
    server_ = index;
    ini_ = server_ini(current());
    ini_set(L"app", L"server", &current().id);
    menu_ = false;
    account_form_ = -2;
    field_ = -1;
    pivot_scroll_ = account_scroll_ = addons_scroll_ = 0;
    note_.clear();
    detect();
    load_pivot();
    load_addons();
}

// The account START uses; Retail's profile: its settings on the tabs too
void Home::use_account(int index)
{
    Server& s = current();
    if (index < 0 || index >= static_cast<int>(s.accounts.size()))
        return;
    s.account = index;
    save_server(s);
    if (!s.retail())
        return;
    ini_ = server_ini(s);
    pivot_scroll_ = addons_scroll_ = 0;
    detect();
    load_pivot();
    load_addons();
}

// A shortcut on the desktop, "FFXI <name>", that starts the game with Retail's profile (VanaCore.exe --retail --ini <its
// file>; vanacore.ini's: --retail alone), in VanaCore's folder, with VanaCore.exe's icon. One already there is made again.
void Home::make_shortcut(int index)
{
    const Server& s = current();
    if (game_.empty() || !s.retail() || index < 0 || index >= static_cast<int>(s.accounts.size()))
        return;
    const Account& p = s.accounts[index];
    std::wstring name = L"FFXI " + p.user;
    for (wchar_t& c : name)
        if (wcschr(L"\\/:*?\"<>|", c) != nullptr)
            c = L'_';
    PWSTR desktop = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desktop)))
        return;
    const std::wstring path = std::wstring(desktop) + L"\\" + name + L".lnk";
    CoTaskMemFree(desktop);
    const std::wstring args = same(p.file, L"vanacore.ini") ? L"--retail" : L"--retail --ini \"" + p.file + L"\"";
    IShellLinkW* link = nullptr;
    IPersistFile* file = nullptr;
    bool made = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
        link->SetPath(game_.c_str());
        link->SetArguments(args.c_str());
        link->SetWorkingDirectory(dir_.c_str());
        link->SetIconLocation(game_.c_str(), 0);
        link->SetDescription((L"FINAL FANTASY XI with VanaCore: the " + p.user + L" profile").c_str());
        made = SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && SUCCEEDED(file->Save(path.c_str(), TRUE));
    }
    if (file != nullptr)
        file->Release();
    if (link != nullptr)
        link->Release();
    note_ = made ? L"\x201C" + name + L"\x201D is on your desktop" : L"The shortcut couldn't be made";
}

// --- the form ----------------------------------------------------------------------------------------------------------

// Add a server, the directory first
void Home::open_add()
{
    view_ = kAddView;
    editing_ = -1;
    form_ = Server{};
    add_tab_ = kDirectory, dir_scroll_ = 0;
    source_.clear();
    import_.reset();
    field_ = -1;
    menu_ = false;
    drop_ = -1;
}

// The Config tab's form: the server picked as it's saved
void Home::open_config()
{
    editing_ = current().retail() ? -1 : server_;
    form_ = current();
    source_.clear();
    import_.reset();
    drop_ = -1;
}

bool Home::form_ready() const
{
    return !trimmed(form_.name).empty() && !trimmed(form_.host).empty() && (!form_.own || exists(form_.folder + L"\\FFXiMain.dll"));
}

// The form shut: saved (a new server's folder, settings and icon made, what an install brought copied over, and it's picked:
// its Accounts tab, the form for its first account open), or left as it was
void Home::close_form(bool save)
{
    if (save && !form_ready())
        return;
    if (save) {
        Server s = form_;
        s.name = trimmed(s.name), s.host = trimmed(s.host), s.link = trimmed(s.link);
        const bool fresh = editing_ < 0;
        if (fresh) {
            const std::wstring base = slug(s.name);
            s.id = base;
            for (int n = 2; exists(dir_ + L"\\servers\\" + s.id) || std::any_of(servers_.begin(), servers_.end(), [&](const Server& o) { return same(o.id, s.id); }); ++n)
                s.id = base + L"-" + std::to_wstring(n);
            std::size_t hash = 0;
            for (const wchar_t c : s.id)
                hash = hash * 31 + c;
            s.colour = kTiles[hash % 6][0], s.ink = kTiles[hash % 6][1];
            s.accounts.clear(), s.account = 0;
        } else {
            const Server& was = servers_[editing_];
            s.id = was.id, s.colour = was.colour, s.ink = was.ink, s.accounts = was.accounts, s.account = was.account;
        }
        CreateDirectoryW((dir_ + L"\\servers").c_str(), nullptr);
        CreateDirectoryW(server_dir(s).c_str(), nullptr);
        // its settings file: a copy of Retail's, without the App's own sections (an empty one, UTF-16 as VanaCore's, without one)
        const std::wstring ini = server_ini(s);
        if (!exists(ini)) {
            if (CopyFileW(app_ini_.c_str(), ini.c_str(), TRUE)) {
                for (const wchar_t* section : {L"app", L"app.servers", L"app.profiles"})
                    WritePrivateProfileStringW(section, nullptr, nullptr, ini.c_str());
            } else {
                const BYTE bom[] = {0xFF, 0xFE};
                write_file(ini, bom, sizeof bom);
            }
        }
        // its game files: its own client's folders, else the retail install (the registry's, as VanaCore finds it)
        const std::wstring pol = parent(s.folder) + L"\\PlayOnlineViewer";
        set_in(ini, L"client", L"pol", s.own ? &pol : nullptr);
        set_in(ini, L"client", L"ffxi", s.own ? &s.folder : nullptr);
        // its addons: its own boot script, Retail's boot.txt copied to begin with
        ensure_boot(s, fresh);
        // its icon: one from elsewhere (the directory's, a picked file) copied into its folder, a new name each time
        const std::wstring folder = server_dir(s) + L"\\";
        if (!s.icon.empty() && _wcsnicmp(s.icon.c_str(), folder.c_str(), folder.size()) != 0) {
            const std::wstring stem = folder + L"icon-" + std::to_wstring(GetTickCount64());
            if (s.icon.rfind(L"res:", 0) == 0) {
                const HMODULE module = module_self();
                const HRSRC found = FindResourceW(module, s.icon.c_str() + 4, MAKEINTRESOURCEW(10));
                const HGLOBAL loaded = found != nullptr ? LoadResource(module, found) : nullptr;
                const void* bytes = loaded != nullptr ? LockResource(loaded) : nullptr;
                if (bytes != nullptr && write_file(stem + L".png", bytes, SizeofResource(module, found)))
                    s.icon = stem + L".png";
            } else {
                const std::size_t dot = s.icon.find_last_of(L'.');
                const std::wstring to = stem + (dot == std::wstring::npos || dot < s.icon.find_last_of(L'\\') ? L".png" : s.icon.substr(dot));
                if (CopyFileW(s.icon.c_str(), to.c_str(), FALSE))
                    s.icon = to;
            }
        }
        // what another launcher's install brought: its Pivot overlays on, its addons copied over (after, in the background)
        if (fresh && import_ != nullptr) {
            if (!import_->pivot_root.empty()) {
                const std::wstring on = L"1";
                set_in(ini, L"pivot", L"enabled", &on);
                set_in(ini, L"pivot", L"rootfolder", &import_->pivot_root);
                WritePrivateProfileStringW(L"pivot.order", nullptr, nullptr, ini.c_str());
                for (std::size_t i = 0; i < import_->overlays.size(); ++i)
                    set_in(ini, L"pivot.order", std::to_wstring(i).c_str(), &import_->overlays[i]);
            }
            run_migrate(import_->installs, boot_name(s));
        }
        save_server(s);
        int index = editing_;
        if (fresh)
            servers_.push_back(s), index = static_cast<int>(servers_.size()) - 1;
        else
            servers_[index] = s;
        server_ = index;
        save_servers();
        use_server(index);
        if (!fresh)
            note_ = L"Saved";
        if (fresh) { // its first account
            tab_ = kAccounts;
            account_form_ = -1;
            account_user_.clear();
            account_password_.clear();
            field_ = kFieldUser;
        }
    }
    view_ = kServerView;
    editing_ = -1;
    form_ = Server{};
    source_.clear();
    import_.reset();
    drop_ = -1;
    if (!save)
        field_ = -1;
}

// Asked first; its folder (accounts, settings, icon) goes to the Recycle Bin
void Home::delete_server()
{
    if (editing_ < 1 || editing_ >= static_cast<int>(servers_.size()))
        return;
    const Server s = servers_[editing_];
    const std::wstring ask = L"Delete the server \x201C" + s.name + L"\x201D?\n\nIts accounts and settings (servers\\" + s.id + L") go to the Recycle Bin.";
    if (MessageBoxW(window_, ask.c_str(), L"VanaCore", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) != IDOK)
        return;
    std::wstring from = server_dir(s);
    from.push_back(L'\0'); // (SHFileOperation's list: double-null ended)
    SHFILEOPSTRUCTW op{};
    op.hwnd = window_;
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    if (is_folder(server_dir(s)) && SHFileOperationW(&op) != 0)
        return;
    servers_.erase(servers_.begin() + editing_);
    editing_ = -1;
    view_ = kServerView;
    tab_ = kOverview;
    form_ = Server{};
    server_ = 0;
    save_servers();
    use_server(0);
}

std::wstring& Home::field_text(int field)
{
    switch (field) {
    case kFieldName:
        return form_.name;
    case kFieldHost:
        return form_.host;
    case kFieldLink:
        return form_.link;
    case kFieldUser:
        return account_user_;
    default:
        return account_password_;
    }
}

// A key while a form's open (WM_KEYDOWN: Enter saves it, or goes to the first field still empty; Esc shuts it, Tab the next
// field; WM_CHAR: the letters, Backspace, Ctrl+V into the field): true when it was the form's
bool Home::form_key(UINT message, WPARAM wparam)
{
    if (message == WM_KEYDOWN && wparam == VK_ESCAPE && view_ == kAddView) {
        close_form(false);
        return true;
    }
    const bool server_form = (view_ == kAddView && add_tab_ == kByHand) || (view_ == kServerView && tab_ == kConfig && !current().retail());
    const bool account_form = view_ == kServerView && tab_ == kAccounts && account_form_ != -2;
    if (!server_form && !account_form)
        return false;
    const int first = server_form ? kFieldName : kFieldUser, last = server_form ? kFieldLink : current().retail() ? kFieldUser : kFieldPassword;
    if (message == WM_KEYDOWN) {
        if (wparam == VK_RETURN) {
            if (server_form) {
                if (form_ready())
                    close_form(true);
                else
                    field_ = trimmed(form_.name).empty() ? kFieldName : trimmed(form_.host).empty() ? kFieldHost : field_;
            } else {
                press_servers(kFormSave);
            }
        } else if (wparam == VK_ESCAPE) { // (Config: what was typed let go)
            if (server_form)
                close_form(false);
            account_form_ = -2;
            field_ = -1;
        } else if (wparam == VK_TAB) {
            const int n = last - first + 1, at = field_ < first || field_ > last ? first - 1 : field_;
            field_ = first + ((at - first + ((GetKeyState(VK_SHIFT) & 0x8000) != 0 ? n - 1 : 1)) % n + n) % n;
        } else {
            return false;
        }
        return true;
    }
    if (field_ < first || field_ > last)
        return true;
    std::wstring& text = field_text(field_);
    const std::size_t most = field_ == kFieldName ? kNameMost : field_ == kFieldHost ? kHostMost : field_ == kFieldLink ? kLinkMost
                           : field_ == kFieldUser ? kUserMost : kPasswordMost;
    const auto add = [&](wchar_t c) { // (no bar in an account's name: server.ini's separator; no spaces in a host or link)
        if (c < 32 || c == 127 || text.size() >= most)
            return;
        if ((field_ == kFieldUser && c == L'|') || ((field_ == kFieldHost || field_ == kFieldLink) && c == L' '))
            return;
        text.push_back(c);
    };
    const wchar_t c = static_cast<wchar_t>(wparam);
    if (c == L'\b') {
        if (!text.empty())
            text.pop_back();
    } else if (c == 0x16 && OpenClipboard(window_)) { // Ctrl+V
        if (const HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
            if (const auto* p = static_cast<const wchar_t*>(GlobalLock(data))) {
                for (; *p != 0 && *p != L'\r' && *p != L'\n'; ++p)
                    add(*p);
                GlobalUnlock(data);
            }
        }
        CloseClipboard();
    } else {
        add(c);
    }
    return true;
}

std::vector<Home::Choice> Home::version_choices() const
{
    std::vector<Choice> out;
    for (const LoginVersion& v : kVersions)
        out.push_back({v.value, v.label});
    if (std::none_of(out.begin(), out.end(), [&](const Choice& c) { return same(c.value, form_.version); }))
        out.push_back({form_.version, form_.version});
    return out;
}

// START's arguments for the private server picked: its login with its account (the password opened for it), its version when
// one's picked, PlayOnline's region for a JP or EU install. False when its password can't be opened here (error_ says so).
bool Home::server_args(std::wstring& args)
{
    const Server& s = current();
    if (s.accounts.empty())
        return false;
    const Account& a = s.accounts[s.account];
    std::wstring password;
    if (!unseal(a.sealed, password)) {
        error_ = L"The password for " + a.user + L" on " + s.name +
                 L" can't be read here (it was saved by another Windows user or on another PC). Edit the account on the Accounts tab and type it again.";
        return false;
    }
    args = L"--server " + quoted(s.host) + L" --user " + quoted(a.user) + L" --password " + quoted(password);
    SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
    if (!s.version.empty())
        args += L" --loginversion " + quoted(s.version);
    if (same(install_.region, L"jp"))
        args += L" --lang JP";
    else if (same(install_.region, L"eu"))
        args += L" --lang EU";
    return true;
}

// --- another launcher's install ----------------------------------------------------------------------------------------

// What's in `root`: its game files (FFXiMain.dll's folder), its XI Loader (xiloader.exe's version), its server (Ashita's boot
// configs' --server), its Pivot overlays (Ashita's polplugins\DATs), its Ashita and Windower (migrate.h: their addons)
void Home::scan_install(const std::wstring& root)
{
    auto scan = std::make_shared<Scan>();
    scan->root = root;
    scan->name = leaf(root);
    const std::wstring main = find_under(root, L"FFXiMain.dll", 4);
    scan->ffxi = main.empty() ? L"" : parent(main);
    scan->xiloader = find_under(root, L"xiloader.exe", 4);
    if (!scan->xiloader.empty()) { // (its version resource's x.y.z, when it's one VanaCore speaks)
        const std::wstring v = product_version(scan->xiloader);
        int a = 0, b = 0, c = 0;
        if (swscanf_s(v.c_str(), L"%d.%d.%d", &a, &b, &c) == 3 && (a == 2 || a == 3))
            scan->version = std::to_wstring(a) + L"." + std::to_wstring(b) + L"." + std::to_wstring(c);
    }
    for (const migrate::Kind kind : {migrate::Kind::Ashita, migrate::Kind::Windower}) {
        auto found = std::make_shared<migrate::Found>();
        std::wstring why;
        if (!migrate::find(kind, root, dir_, *found, why))
            continue;
        scan->addons += static_cast<int>(found->addons.size());
        scan->plugins += static_cast<int>(found->plugins.size());
        if (kind == migrate::Kind::Ashita) {
            // the server its boot configs start: --server in config\boot\*.ini's command
            WIN32_FIND_DATAW f{};
            const std::wstring boot = found->root + L"\\config\\boot\\";
            const HANDLE find = FindFirstFileW((boot + L"*.ini").c_str(), &f);
            if (find != INVALID_HANDLE_VALUE) {
                do {
                    const std::wstring command = read_ini(boot + f.cFileName, L"ashita.boot", L"command");
                    const std::size_t at = command.find(L"--server ");
                    if (at == std::wstring::npos || !scan->host.empty())
                        continue;
                    std::wstring host = trimmed(command.substr(at + 9));
                    host = host.substr(0, host.find_first_of(L" \t"));
                    host.erase(std::remove(host.begin(), host.end(), L'"'), host.end());
                    scan->host = host;
                } while (FindNextFileW(find, &f));
                FindClose(find);
            }
            // its Pivot overlays: the folders in polplugins\DATs
            const std::wstring dats = found->root + L"\\polplugins\\DATs";
            const HANDLE overlays = FindFirstFileW((dats + L"\\*").c_str(), &f);
            if (overlays != INVALID_HANDLE_VALUE) {
                do {
                    const std::wstring name = f.cFileName;
                    if ((f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && name != L"." && name != L"..")
                        scan->overlays.push_back(name);
                } while (FindNextFileW(overlays, &f));
                FindClose(overlays);
                std::sort(scan->overlays.begin(), scan->overlays.end(), [](const std::wstring& x, const std::wstring& y) { return _wcsicmp(x.c_str(), y.c_str()) < 0; });
                if (!scan->overlays.empty())
                    scan->pivot_root = dats;
            }
        }
        if (!found->addons.empty() || !found->plugins.empty() || !found->lines.empty())
            scan->installs.push_back(found);
    }
    scan_ = scan;
}

// The form's own client: a folder with FINAL FANTASY XI in it (or under it)
void Home::choose_client()
{
    const std::wstring at = pick_folder(L"The server's client: its folder, with FINAL FANTASY XI and PlayOnlineViewer");
    if (at.empty())
        return;
    const std::wstring main = find_under(at, L"FFXiMain.dll", 4);
    if (main.empty()) {
        MessageBoxW(window_, L"There's no FINAL FANTASY XI (FFXiMain.dll) in that folder.", L"VanaCore", MB_OK | MB_ICONWARNING);
        return;
    }
    form_.folder = parent(main);
    form_.own = true;
}

// The form's icon: a picture file (PNG, JPEG, BMP, ICO), copied into the server's folder when it's saved
void Home::choose_icon()
{
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return;
    const COMDLG_FILTERSPEC types[] = {{L"Pictures", L"*.png;*.jpg;*.jpeg;*.bmp;*.ico;*.gif"}};
    dialog->SetFileTypes(1, types);
    dialog->SetTitle(L"The server's icon");
    IShellItem* item = nullptr;
    wchar_t* path = nullptr;
    if (SUCCEEDED(dialog->Show(window_)) && SUCCEEDED(dialog->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        form_.icon = path;
        CoTaskMemFree(path);
    }
    if (item != nullptr)
        item->Release();
    dialog->Release();
}

// --- the pages ---------------------------------------------------------------------------------------------------------

// A text field of a form: what's typed (a password's as dots; its end showing when it's longer than the field), `hint` faint
// while it's empty, a caret when it's the field being typed in
void Home::draw_text_field(int field, const D2D1_RECT_F& box, const wchar_t* hint, bool secret)
{
    const std::wstring& text = field_text(field);
    const float w = box.right - box.left, cy = box.top + 15;
    const bool typing = field_ == field, over = hover_ == kFormField + field;
    canvas_.fill(box.left, box.top, w, 30, 4, ui::rgb(over || typing ? ui::pal::hover : ui::pal::well, 0.95f));
    canvas_.outline(box.left, box.top, w, 30, 4, typing ? ui::rgb(ui::pal::accent, 0.8f) : ui::rgb(over ? ui::pal::accent_lo : ui::pal::well_edge));
    const std::wstring shown = canvas_.fit(secret ? std::wstring(text.size(), L'\x2022') : text, ui::Font::Body, w - 24, true);
    if (shown.empty())
        canvas_.text(canvas_.fit(hint, ui::Font::Body, w - 20, false), ui::Font::Body, box.left + 10, cy - 1, ui::rgb(ui::pal::faint));
    else
        canvas_.text(shown, ui::Font::Body, box.left + 10, cy - 1, ui::rgb(ui::pal::white));
    if (typing) {
        const float cx = box.left + 10 + (shown.empty() ? 0 : canvas_.text_width(shown, ui::Font::Body)) + 1;
        canvas_.line(cx, cy - 8, cx, cy + 8, ui::rgb(ui::pal::accent2), 1.5f);
    }
    hits_.add(kFormField + field, box);
}

// The Accounts tab: Add Account, its form (a name and a password) while it's open, then the server's accounts (the one START
// uses ticked; edit, delete)
void Home::page_accounts(const D2D1_RECT_F& r)
{
    Server& s = current();
    const bool profiles = s.retail(); // (Retail's: profiles, a name and a settings file each; PlayOnline does the login)
    float y = r.top + 8;
    canvas_.text(profiles ? L"PROFILES" : L"ACCOUNTS", ui::Font::Label, r.left, y, ui::rgb(ui::pal::dim));
    const std::wstring add = profiles ? L"Add Profile" : L"Add Account";
    const float aw = canvas_.button_width(add, ui::icon::add);
    const D2D1_RECT_F a = D2D1::RectF(r.right - aw, y - ui::kButtonH / 2, r.right, y + ui::kButtonH / 2);
    const std::wstring line = !note_.empty() ? note_ : profiles ? L"Each has its own settings: pick one beside START" : L"Each logs in with its own name and password";
    canvas_.text(canvas_.fit(line, ui::Font::Small, a.left - 12 - (r.left + 88), false), ui::Font::Small, r.left + 88, y,
                 ui::rgb(note_.empty() ? ui::pal::faint : ui::pal::teal));
    canvas_.button(a, add, ui::Button::Accent, t_of(kNewAccount), true, ui::icon::add);
    hits_.add(kNewAccount, a);
    y += 24;
    canvas_.line(r.left, y, r.right, y, ui::rgb(ui::pal::white, 0.08f));
    float top = y + 4;
    if (account_form_ != -2) { // the form: USERNAME and PASSWORD (a profile: its NAME), Cancel and Save
        const float gap = 16, w = (r.right - r.left - gap) / 2, fy = top + 14;
        canvas_.text(profiles ? L"NAME" : L"USERNAME", ui::Font::Label, r.left, fy, ui::rgb(ui::pal::dim));
        draw_text_field(kFieldUser, D2D1::RectF(r.left, fy + 12, r.left + w, fy + 42), profiles ? L"What to call it" : L"The account's name", false);
        if (!profiles) {
            canvas_.text(L"PASSWORD", ui::Font::Label, r.left + w + gap, fy, ui::rgb(ui::pal::dim));
            draw_text_field(kFieldPassword, D2D1::RectF(r.left + w + gap, fy + 12, r.right, fy + 42),
                            account_form_ >= 0 ? L"Empty: keep it as it is" : L"Kept for this Windows user only", true);
        } else {
            canvas_.text(canvas_.fit(account_form_ >= 0 ? L"Its settings stay in " + s.accounts[account_form_].file : L"Its settings start as a copy of " + s.accounts[s.account].user + L"'s",
                                     ui::Font::Small, r.right - (r.left + w + gap), false),
                         ui::Font::Small, r.left + w + gap, fy + 27, ui::rgb(ui::pal::dim));
        }
        const float by = fy + 64, h = ui::kButtonH / 2;
        const std::wstring save = L"Save", cancel = L"Cancel";
        const float sw = canvas_.button_width(save, ui::icon::check), cw = canvas_.button_width(cancel);
        const D2D1_RECT_F sb = D2D1::RectF(r.right - sw, by - h, r.right, by + h), cb = D2D1::RectF(sb.left - 8 - cw, by - h, sb.left - 8, by + h);
        const bool ready = !trimmed(account_user_).empty() && (profiles || account_form_ >= 0 || !account_password_.empty());
        canvas_.button(cb, cancel, ui::Button::Secondary, t_of(kFormCancel));
        hits_.add(kFormCancel, cb);
        canvas_.button(sb, save, ui::Button::Accent, t_of(kFormSave), ready, ui::icon::check);
        if (ready)
            hits_.add(kFormSave, sb);
        top = by + h + 10;
        canvas_.line(r.left, top - 4, r.right, top - 4, ui::rgb(ui::pal::white, 0.08f));
    }
    const float row = 30;
    const int rows = std::max(0, static_cast<int>((r.bottom - top) / row)), count = static_cast<int>(s.accounts.size());
    if (count == 0 && account_form_ == -2) {
        canvas_.text(L"No accounts yet: add the one you log in to " + s.name + L" with", ui::Font::Small, r.left, top + row / 2, ui::rgb(ui::pal::dim));
        return;
    }
    account_scroll_ = std::max(0, std::min(account_scroll_, count - rows));
    for (int k = 0; k < rows && account_scroll_ + k < count; ++k) {
        const int i = account_scroll_ + k, id = kAccountRow + i * 4;
        const float cy = top + k * row + row / 2;
        const bool picked = i == s.account, over = hover_ >= id && hover_ < id + 4;
        if (over || picked)
            canvas_.fill(r.left - 6, cy - row / 2 + 1, r.right - r.left + 12, row - 2, 4, ui::rgb(picked ? ui::pal::accent : ui::pal::white, picked ? 0.1f : 0.04f));
        canvas_.glyph(picked ? ui::icon::check : ui::icon::circle, ui::Font::IconBig, r.left + 10, cy, ui::rgb(picked ? ui::pal::teal : ui::pal::faint));
        const float nx = r.left + 32, buttons = r.right - (profiles ? 90 : 60);
        const float name_room = profiles ? 220 : buttons - 12 - nx;
        canvas_.text(canvas_.fit(s.accounts[i].user, ui::Font::Body, name_room, false), ui::Font::Body, nx, cy - 1,
                     ui::rgb(picked || over ? ui::pal::white : ui::pal::text2));
        if (profiles) // (its settings file)
            canvas_.text(canvas_.fit(s.accounts[i].file, ui::Font::Small, buttons - 12 - (nx + 232), true), ui::Font::Small, nx + 232, cy, ui::rgb(ui::pal::faint));
        hits_.add(id, D2D1::RectF(r.left - 6, cy - row / 2, buttons - 4, cy + row / 2));
        // a profile's desktop shortcut, then edit, delete (not vanacore.ini's)
        static const int kAccountParts[] = {1, 2}, kProfileParts[] = {3, 1, 2};
        const int* parts = profiles ? kProfileParts : kAccountParts;
        for (int n = 0; n < (profiles ? 3 : 2); ++n) {
            const int part = parts[n];
            if (part == 2 && profiles && same(s.accounts[i].file, L"vanacore.ini"))
                continue;
            const D2D1_RECT_F b = D2D1::RectF(buttons + n * 30, cy - 12, buttons + n * 30 + 26, cy + 12);
            const bool on = hover_ == id + part;
            if (on)
                canvas_.fill(b.left, b.top, 26, 24, 4, ui::rgb(part == 2 ? ui::pal::rose : ui::pal::white, pressed_ == id + part ? 0.22f : 0.12f));
            canvas_.glyph(part == 3 ? ui::icon::shortcut : part == 1 ? ui::icon::edit : ui::icon::trash, ui::Font::Icon, b.left + 13, cy,
                          ui::rgb(on ? (part == 2 ? ui::pal::rose : ui::pal::white) : ui::pal::dim));
            hits_.add(id + part, b);
            tip(id + part, part == 3 ? L"Desktop shortcut: starts FFXI with " + s.accounts[i].user : part == 1 ? (profiles ? L"Rename" : L"Edit") : L"Delete " + s.accounts[i].user);
        }
    }
    // (the buttons before the row under them: Hits::at takes the first match)
    std::stable_partition(hits_.list.begin(), hits_.list.end(),
                          [](const auto& h) { return h.first < kAccountRow || h.first >= kDrop || (h.first - kAccountRow) % 4 != 0; });
}

// The directory: each listing's icon, name and host, Added when a server has its host, else Add (the form, filled in)
void Home::page_directory(const D2D1_RECT_F& r)
{
    float y = r.top + 8;
    canvas_.text(L"DIRECTORY", ui::Font::Label, r.left, y, ui::rgb(ui::pal::dim));
    canvas_.text(L"Servers with their details ready to fill in", ui::Font::Small, r.left + 88, y, ui::rgb(ui::pal::faint));
    y += 24;
    canvas_.line(r.left, y, r.right, y, ui::rgb(ui::pal::white, 0.08f));
    const float row = 46, top = y + 2;
    const int count = static_cast<int>(std::size(kListings)), rows = static_cast<int>((r.bottom - 24 - top) / row);
    dir_scroll_ = std::max(0, std::min(dir_scroll_, count - rows));
    for (int k = 0; k < rows && dir_scroll_ + k < count; ++k) {
        const int i = dir_scroll_ + k;
        const Listing& l = kListings[i];
        const float cy = top + k * row + row / 2;
        Server tile;
        tile.id = tile.name = l.name;
        tile.icon = l.icon;
        tile.colour = ui::pal::accent_lo;
        server_tile(tile, D2D1::RectF(r.left, cy - 16, r.left + 32, cy + 16), 9);
        const bool added = std::any_of(servers_.begin(), servers_.end(), [&](const Server& s) { return same(s.host, l.host); });
        const std::wstring label = L"Add";
        const float bw = canvas_.button_width(label, ui::icon::add), room = r.right - bw - 12 - (r.left + 46);
        canvas_.text(canvas_.fit(l.name, ui::Font::Body, room, false), ui::Font::Body, r.left + 46, cy - 9, ui::rgb(ui::pal::white));
        canvas_.text(canvas_.fit(std::wstring(l.host) + L"  \x00B7  " + (l.own ? L"its own client" : L"the retail install"), ui::Font::Small, room, false),
                     ui::Font::Small, r.left + 46, cy + 10, ui::rgb(ui::pal::dim));
        if (added) {
            const std::wstring done = L"Added";
            const float dw = canvas_.text_width(done, ui::Font::Small);
            canvas_.glyph(ui::icon::check, ui::Font::Icon, r.right - dw - 14, cy, ui::rgb(ui::pal::teal));
            canvas_.text(done, ui::Font::Small, r.right - dw, cy, ui::rgb(ui::pal::teal));
        } else {
            const D2D1_RECT_F b = D2D1::RectF(r.right - bw, cy - ui::kButtonH / 2, r.right, cy + ui::kButtonH / 2);
            canvas_.button(b, label, ui::Button::Accent, t_of(kDirRow + i), true, ui::icon::add);
            hits_.add(kDirRow + i, b);
        }
        canvas_.line(r.left, cy + row / 2 - 0.5f, r.right, cy + row / 2 - 0.5f, ui::rgb(ui::pal::white, 0.05f));
    }
    canvas_.text(L"Not listed? Add it from its install, or by hand.", ui::Font::Small, r.left, r.bottom - 8, ui::rgb(ui::pal::dim));
}

// From an install: the folder picked and what's found in it, then Use These (the form, filled in)
void Home::page_install(const D2D1_RECT_F& r)
{
    float y = r.top;
    const float h = canvas_.paragraph(L"Pick another launcher's folder. VanaCore finds its game files, server, XI Loader, Pivot overlays and "
                                      L"addons, and copies the addons it doesn't have.",
                                      ui::Font::Small, r.left, y, r.right - r.left, ui::rgb(ui::pal::text2));
    y += h + 22;
    const std::wstring choose = L"Choose\x2026";
    const float cw = canvas_.button_width(choose, ui::icon::folder);
    const D2D1_RECT_F c = D2D1::RectF(r.right - cw, y - ui::kButtonH / 2, r.right, y + ui::kButtonH / 2);
    const D2D1_RECT_F box = D2D1::RectF(r.left, y - 15, c.left - 8, y + 15);
    canvas_.fill(box.left, box.top, box.right - box.left, 30, 4, ui::rgb(ui::pal::well, 0.95f));
    canvas_.outline(box.left, box.top, box.right - box.left, 30, 4, ui::rgb(ui::pal::well_edge));
    canvas_.text(canvas_.fit(scan_ ? scan_->root : L"Another launcher\x2019s folder", ui::Font::Body, box.right - box.left - 20, true), ui::Font::Body,
                 box.left + 10, y - 1, ui::rgb(scan_ ? ui::pal::text : ui::pal::faint));
    canvas_.button(c, choose, ui::Button::Secondary, t_of(kScanChoose), true, ui::icon::folder);
    hits_.add(kScanChoose, c);
    y += 26;
    if (!scan_) {
        canvas_.outline(r.left + 0.5f, y + 0.5f, r.right - r.left - 1, r.bottom - 46 - y, 6, ui::rgb(ui::pal::white, 0.12f));
        canvas_.text_centred(L"Nothing picked yet", ui::Font::Small, (r.left + r.right) / 2, (y + r.bottom - 46) / 2, ui::rgb(ui::pal::dim));
    } else {
        const Scan& s = *scan_;
        std::wstring overlays;
        for (const std::wstring& o : s.overlays)
            overlays += (overlays.empty() ? L": " : L", ") + o;
        const struct {
            bool ok;
            const wchar_t* title;
            std::wstring detail;
        } rows[] = {
            {!s.ffxi.empty(), L"Game files", s.ffxi.empty() ? L"No FINAL FANTASY XI (FFXiMain.dll) in it" : s.ffxi},
            {!s.host.empty(), L"Server", s.host.empty() ? L"Not found: type it on the next page" : s.host + L"  (its Ashita boot settings)"},
            {!s.version.empty(), L"XI Loader", s.version.empty() ? (s.xiloader.empty() ? L"Not found: Auto" : L"Its version isn't known: Auto") : s.version + L"  (" + s.xiloader + L")"},
            {!s.overlays.empty(), L"Pivot", s.overlays.empty() ? L"No overlays" : std::to_wstring(s.overlays.size()) + L" overlays" + overlays},
            {s.addons + s.plugins > 0, L"Addons",
             s.addons + s.plugins == 0 ? L"None" : std::to_wstring(s.addons) + L" addons, " + std::to_wstring(s.plugins) + L" plugins: copied into VanaCore when it's saved (none replaced)"},
        };
        float fy = y + 10;
        for (const auto& row : rows) {
            canvas_.glyph(row.ok ? ui::icon::check : ui::icon::cancel, ui::Font::Icon, r.left + 8, fy, ui::rgb(row.ok ? ui::pal::teal : ui::pal::faint));
            canvas_.text(row.title, ui::Font::Body, r.left + 26, fy - 1, ui::rgb(ui::pal::text));
            canvas_.text(canvas_.fit(row.detail, ui::Font::Small, r.right - (r.left + 112), true), ui::Font::Small, r.left + 112, fy, ui::rgb(ui::pal::dim));
            fy += 24;
        }
    }
    const std::wstring use = L"Use These";
    const float uw = canvas_.button_width(use, ui::icon::check), by = r.bottom - ui::kButtonH / 2;
    const D2D1_RECT_F u = D2D1::RectF(r.right - uw, by - ui::kButtonH / 2, r.right, by + ui::kButtonH / 2);
    const bool can = scan_ && (!scan_->ffxi.empty() || !scan_->host.empty());
    canvas_.button(u, use, ui::Button::Accent, t_of(kScanUse), can, ui::icon::check);
    if (can)
        hits_.add(kScanUse, u);
}

// The server form (Add a server by hand, filled by the directory or an install; Edit): its icon, name, host, XI Loader version
// and link, its game files, then Delete server (Edit), where it was filled from, Cancel and Save
void Home::page_server_form(const D2D1_RECT_F& r)
{
    // the icon: its tile, Choose under it
    canvas_.text(L"ICON", ui::Font::Label, r.left, r.top + 6, ui::rgb(ui::pal::dim));
    Server tile = form_;
    if (tile.id.empty())
        tile.id = L"new";
    if (editing_ < 0) {
        std::size_t hash = 0;
        for (const wchar_t c : form_.name)
            hash = hash * 31 + c;
        tile.colour = kTiles[hash % 6][0], tile.ink = kTiles[hash % 6][1];
    }
    const D2D1_RECT_F it = D2D1::RectF(r.left, r.top + 18, r.left + 56, r.top + 74);
    server_tile(tile, it, 14);
    const bool icon_over = hover_ == kIconChoose;
    if (icon_over)
        canvas_.outline(it.left - 2, it.top - 2, 60, 60, 16, ui::rgb(ui::pal::accent, 0.8f));
    canvas_.text_centred(L"Choose\x2026", ui::Font::Small, (it.left + it.right) / 2, it.bottom + 14, ui::rgb(icon_over ? ui::pal::white : ui::pal::accent2));
    hits_.add(kIconChoose, D2D1::RectF(it.left - 4, it.top, it.right + 8, it.bottom + 24));
    tip(kIconChoose, L"A picture for its icon (PNG, JPEG, ICO)");
    // the fields, two a row right of it
    const float x0 = r.left + 72, gap = 14, w = (r.right - x0 - gap) / 2, x1 = x0 + w + gap;
    canvas_.text(L"NAME", ui::Font::Label, x0, r.top + 6, ui::rgb(ui::pal::dim));
    canvas_.text(L"HOST", ui::Font::Label, x1, r.top + 6, ui::rgb(ui::pal::dim));
    draw_text_field(kFieldName, D2D1::RectF(x0, r.top + 18, x0 + w, r.top + 48), L"What to call it", false);
    draw_text_field(kFieldHost, D2D1::RectF(x1, r.top + 18, x1 + w, r.top + 48), L"play.example.com", false);
    canvas_.text(L"XI LOADER VERSION", ui::Font::Label, x0, r.top + 62, ui::rgb(ui::pal::dim));
    canvas_.text(L"DISCORD OR WEBSITE", ui::Font::Label, x1, r.top + 62, ui::rgb(ui::pal::dim));
    std::wstring shown = form_.version;
    for (const Choice& c : version_choices())
        if (same(c.value, form_.version))
            shown = c.label;
    draw_field(kLoginVersion, D2D1::RectF(x0, r.top + 74, x0 + w, r.top + 104), shown);
    tip(kDrop + kLoginVersion, L"Auto: VanaCore's, or the one the server asks for");
    draw_text_field(kFieldLink, D2D1::RectF(x1, r.top + 74, x1 + w, r.top + 104), L"Optional: https://", false);
    // its game files: the retail install, or its own client (Choose its folder)
    canvas_.text(L"GAME FILES", ui::Font::Label, r.left, r.top + 124, ui::rgb(ui::pal::dim));
    const float cw = (r.right - r.left - gap) / 2, ct = r.top + 136, ch = 52;
    for (int k = 0; k < 2; ++k) {
        const bool own = k == 1, on = form_.own == own, over = hover_ == (own ? kFilesOwn : kFilesRetail);
        const float cx = r.left + k * (cw + gap);
        canvas_.fill(cx, ct, cw, ch, 6, ui::rgb(on ? ui::pal::accent : ui::pal::well, on ? 0.12f : over ? 1.0f : 0.95f));
        canvas_.outline(cx, ct, cw, ch, 6, ui::rgb(on ? ui::pal::accent : over ? ui::pal::accent_lo : ui::pal::well_edge, on ? 0.8f : 1.0f));
        float room = cw - 24;
        if (own) {
            const std::wstring choose = L"Choose\x2026";
            const float bw = canvas_.button_width(choose);
            const D2D1_RECT_F b = D2D1::RectF(cx + cw - 10 - bw, ct + ch / 2 - 14, cx + cw - 10, ct + ch / 2 + 14);
            canvas_.button(b, choose, ui::Button::Secondary, t_of(kFilesChoose));
            hits_.add(kFilesChoose, b);
            room -= bw + 10;
        }
        canvas_.text(own ? L"Its own client" : L"The retail install", ui::Font::Body, cx + 12, ct + 17, ui::rgb(ui::pal::white));
        const std::wstring detail = !own ? L"FFXI as the registry has it" : form_.folder.empty() ? L"Choose its folder" : form_.folder;
        canvas_.text(canvas_.fit(detail, ui::Font::Small, room, own), ui::Font::Small, cx + 12, ct + 36,
                     ui::rgb(own && on && !form_.folder.empty() && !exists(form_.folder + L"\\FFXiMain.dll") ? ui::pal::rose : ui::pal::dim));
        hits_.add(own ? kFilesOwn : kFilesRetail, D2D1::RectF(cx, ct, cx + cw, ct + ch));
    }
    // the foot: Delete server (Edit), a note, Cancel and Save
    const float by = r.bottom - ui::kButtonH / 2, h = ui::kButtonH / 2;
    const std::wstring save = L"Save", cancel = L"Cancel";
    const float sw = canvas_.button_width(save, ui::icon::check), cbw = canvas_.button_width(cancel);
    const D2D1_RECT_F s = D2D1::RectF(r.right - sw, by - h, r.right, by + h), c = D2D1::RectF(s.left - 8 - cbw, by - h, s.left - 8, by + h);
    float nx = r.left;
    if (editing_ >= 0) {
        const std::wstring del = L"Delete Server";
        const float dw = canvas_.button_width(del, ui::icon::trash);
        const D2D1_RECT_F d = D2D1::RectF(r.left, by - h, r.left + dw, by + h);
        canvas_.button(d, del, ui::Button::Ghost, t_of(kFormDelete), true, ui::icon::trash);
        hits_.add(kFormDelete, d);
        nx = d.right + 12;
    }
    const bool ready = form_ready();
    std::wstring note;
    std::uint32_t tone = ui::pal::dim;
    if (!ready)
        note = trimmed(form_.name).empty() || trimmed(form_.host).empty() ? L"A name and a host to save it" : L"Choose its client's folder";
    else if (!source_.empty())
        note = L"From " + source_ + (import_ ? L": its Pivot and addons come too" : L""), tone = ui::pal::teal;
    else if (!note_.empty())
        note = note_, tone = ui::pal::teal; // (Config: Saved)
    canvas_.text(canvas_.fit(note, ui::Font::Small, c.left - 12 - nx, false), ui::Font::Small, nx, by, ui::rgb(tone));
    canvas_.button(c, cancel, ui::Button::Secondary, t_of(kFormCancel));
    hits_.add(kFormCancel, c);
    canvas_.button(s, save, ui::Button::Accent, t_of(kFormSave), ready, ui::icon::check);
    if (ready)
        hits_.add(kFormSave, s);
    // (Choose before its card under it: Hits::at takes the first match)
    std::stable_partition(hits_.list.begin(), hits_.list.end(), [](const auto& hit) { return hit.first == kFilesChoose; });
}

bool Home::press_servers(int hit)
{
    Server& s = current();
    if (hit == kNewAccount) {
        account_form_ = -1;
        account_user_.clear();
        account_password_.clear();
        field_ = kFieldUser;
        return true;
    }
    if (hit == kFormSave && view_ == kAddView) {
        close_form(true);
        return true;
    }
    if (hit == kFormSave && s.retail()) { // Retail's profile form: a new profile (a copy of the one in use's settings), or a new name
        std::wstring name = trimmed(account_user_);
        if (name.empty()) {
            field_ = kFieldUser;
            return true;
        }
        for (int n = 2; std::any_of(s.accounts.begin(), s.accounts.end(), [&](const Account& a) { return same(a.user, name) && &a - s.accounts.data() != account_form_; }); ++n)
            name = trimmed(account_user_) + L" " + std::to_wstring(n);
        if (account_form_ >= 0 && account_form_ < static_cast<int>(s.accounts.size())) {
            s.accounts[account_form_].user = name;
            save_server(s);
        } else {
            int n = 1;
            const auto file_of = [](int k) { return L"vanacore.profile-" + std::to_wstring(k) + L".ini"; };
            while (exists(dir_ + L"\\" + file_of(n)) || std::any_of(s.accounts.begin(), s.accounts.end(), [&](const Account& a) { return same(a.file, file_of(n)); }))
                ++n;
            const std::wstring file = file_of(n), path = dir_ + L"\\" + file;
            if (!CopyFileW(ini_.c_str(), path.c_str(), TRUE)) { // (no file to copy: an empty one, UTF-16 as VanaCore's)
                const BYTE bom[] = {0xFF, 0xFE};
                write_file(path, bom, sizeof bom);
            }
            s.accounts.push_back({name, L"", file});
            use_account(static_cast<int>(s.accounts.size()) - 1);
        }
        account_user_.clear();
        account_form_ = -2;
        field_ = -1;
        return true;
    }
    if (hit == kFormSave) { // the account form's: a new account (picked), or the one edited (its password kept when none's typed)
        const std::wstring user = trimmed(account_user_);
        if (user.empty() || (account_form_ < 0 && account_password_.empty())) {
            field_ = user.empty() ? kFieldUser : kFieldPassword;
            return true;
        }
        Account a{user, account_password_.empty() && account_form_ >= 0 ? s.accounts[account_form_].sealed : seal(account_password_)};
        if (account_form_ < 0 || account_form_ >= static_cast<int>(s.accounts.size()))
            s.accounts.push_back(a), s.account = static_cast<int>(s.accounts.size()) - 1;
        else
            s.accounts[account_form_] = a;
        save_server(s);
        SecureZeroMemory(account_password_.data(), account_password_.size() * sizeof(wchar_t));
        account_password_.clear();
        account_user_.clear();
        account_form_ = -2;
        field_ = -1;
        return true;
    }
    if (hit == kFormCancel) {
        if (view_ == kAddView) {
            close_form(false);
        } else {
            account_form_ = -2;
            account_password_.clear();
            field_ = -1;
        }
        return true;
    }
    if (hit == kFormDelete) {
        delete_server();
        return true;
    }
    if (hit >= kFormField && hit < kFormField + kFields) {
        field_ = hit - kFormField;
        return true;
    }
    if (hit == kFilesRetail) {
        form_.own = false;
        return true;
    }
    if (hit == kFilesOwn || hit == kFilesChoose) {
        if (hit == kFilesChoose || form_.folder.empty())
            choose_client();
        else
            form_.own = true;
        return true;
    }
    if (hit == kIconChoose) {
        choose_icon();
        return true;
    }
    if (hit == kScanChoose) {
        const std::wstring root = pick_folder(L"Another launcher's folder (its game, its Ashita or Windower)");
        if (!root.empty()) {
            SetCursor(LoadCursorW(nullptr, IDC_WAIT));
            scan_install(root);
        }
        return true;
    }
    if (hit == kScanUse && scan_) {
        form_ = Server{};
        form_.name = scan_->name;
        form_.host = scan_->host;
        form_.version = scan_->version;
        form_.own = !scan_->ffxi.empty();
        form_.folder = scan_->ffxi;
        source_ = scan_->root;
        import_ = scan_;
        add_tab_ = kByHand;
        field_ = form_.host.empty() ? kFieldHost : kFieldName;
        return true;
    }
    if (hit >= kDirRow && hit < kDirRow + static_cast<int>(std::size(kListings))) {
        const Listing& l = kListings[hit - kDirRow];
        form_ = Server{};
        form_.name = l.name, form_.host = l.host, form_.version = l.version, form_.link = l.link, form_.icon = l.icon, form_.own = l.own;
        source_ = L"the directory";
        import_.reset();
        add_tab_ = kByHand;
        field_ = -1;
        return true;
    }
    if (hit >= kAccountRow && hit < kDrop) {
        const int i = (hit - kAccountRow) / 4, part = (hit - kAccountRow) % 4;
        if (i >= static_cast<int>(s.accounts.size()))
            return true;
        if (part == 0) {
            use_account(i);
        } else if (part == 1) {
            account_form_ = i;
            account_user_ = s.accounts[i].user;
            account_password_.clear();
            field_ = s.retail() ? kFieldUser : kFieldPassword;
        } else if (part == 3) {
            make_shortcut(i);
        } else if (part == 2 && s.retail()) { // a profile: asked, its settings file to the Recycle Bin (vanacore.ini's isn't deleted)
            const Account p = s.accounts[i];
            if (same(p.file, L"vanacore.ini"))
                return true;
            const std::wstring ask = L"Delete the profile \x201C" + p.user + L"\x201D?\n\nIts settings (" + p.file + L") go to the Recycle Bin.";
            if (MessageBoxW(window_, ask.c_str(), L"VanaCore", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) != IDOK)
                return true;
            std::wstring from = dir_ + L"\\" + p.file;
            from.push_back(L'\0'); // (SHFileOperation's list: double-null ended)
            SHFILEOPSTRUCTW op{};
            op.hwnd = window_;
            op.wFunc = FO_DELETE;
            op.pFrom = from.c_str();
            op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
            if (exists(dir_ + L"\\" + p.file) && SHFileOperationW(&op) != 0)
                return true;
            s.accounts.erase(s.accounts.begin() + i);
            use_account(s.account == i ? 0 : s.account > i ? s.account - 1 : s.account);
            account_form_ = -2;
        } else if (part == 2) {
            const std::wstring ask = L"Delete the account \x201C" + s.accounts[i].user + L"\x201D from " + s.name + L"?";
            if (MessageBoxW(window_, ask.c_str(), L"VanaCore", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) == IDOK) {
                s.accounts.erase(s.accounts.begin() + i);
                s.account = std::max(0, std::min(s.account - (s.account > i ? 1 : 0), static_cast<int>(s.accounts.size()) - 1));
                save_server(s);
                account_form_ = -2;
            }
        }
        return true;
    }
    return false;
}

} // namespace vcapp
