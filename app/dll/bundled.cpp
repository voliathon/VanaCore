#include "bundled.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cwctype>
#include <iterator>
#include <set>

#include "net.h"
#include "../../src/core/zipread.hpp" // (VanaCore's own zip reader, the .vcaddon packages')

namespace vcapp::bundled {

namespace {

#define CEXI_ADDONS L"https://github.com/CatsAndBoats/cexi-addons/releases/download/"

constexpr std::size_t kMostEntries = 5000;
constexpr std::uint32_t kMostFile = 32u << 20;
constexpr std::uint64_t kMostUnpacked = 256ull << 20;

// The file types addons ship, as VanaCore's packages have them (addonpkg.cpp): nothing a program could be
constexpr const char* kTypes[] = {".lua", ".json", ".xml", ".xaml", ".txt", ".md", ".csv", ".ini", ".cfg", ".yml", ".yaml", ".tbl", ".addon", ".png",
                                  ".jpg", ".jpeg", ".gif", ".bmp", ".ico", ".ttf", ".otf", ".wav", ".ogg", ".mp3", ".html", ".htm", ".css"};
constexpr const char* kBareNames[] = {"license", "licence", "copying", "notice", "authors", "contributors", "changelog", "readme", "version"};

bool exists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::string lower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string narrow(const std::wstring& s) // (an addon's name: ASCII)
{
    std::string out;
    for (const wchar_t c : s)
        out += static_cast<char>(c);
    return out;
}

// A JSON string's value after `"key":`, "" when there's none
std::string json_string(const std::string& body, const char* key)
{
    const std::string quoted = std::string("\"") + key + "\"";
    std::size_t at = body.find(quoted);
    if (at == std::string::npos)
        return {};
    at = body.find_first_not_of(" \t\r\n:", at + quoted.size());
    if (at == std::string::npos || body[at] != '"')
        return {};
    std::string value;
    for (++at; at < body.size() && body[at] != '"'; ++at) {
        if (body[at] == '\\' && at + 1 < body.size())
            ++at;
        value += body[at];
    }
    return value;
}

bool is_version(const std::wstring& s)
{
    return !s.empty() && s.size() <= 24 && std::iswdigit(s[0]) && s.find_first_not_of(L"0123456789.") == std::wstring::npos;
}

// Every folder of `path` made, its parents first
bool make_dirs(const std::wstring& path)
{
    if (exists(path))
        return true;
    const std::size_t cut = path.find_last_of(L'\\');
    if (cut != std::wstring::npos && cut > 2 && !make_dirs(path.substr(0, cut)))
        return false;
    return CreateDirectoryW(path.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

// A folder and what's in it gone. A link (a junction) inside is removed itself, never followed.
void remove_tree(const std::wstring& path)
{
    WIN32_FIND_DATAW found{};
    const HANDLE find = FindFirstFileW((path + L"\\*").c_str(), &found);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name = found.cFileName, full = path + L"\\" + name;
            if (name == L"." || name == L"..")
                continue;
            const bool dir = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            const bool link = (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            SetFileAttributesW(full.c_str(), FILE_ATTRIBUTE_NORMAL);
            if (dir && !link)
                remove_tree(full);
            else if (dir)
                RemoveDirectoryW(full.c_str());
            else
                DeleteFileW(full.c_str());
        } while (FindNextFileW(find, &found));
        FindClose(find);
    }
    RemoveDirectoryW(path.c_str());
}

template <std::size_t N>
bool listed(const char* const (&list)[N], const std::string& word)
{
    return std::any_of(std::begin(list), std::end(list), [&](const char* each) { return word == each; });
}

// A path's parts all plain names ("/" between them): none empty, . or .., none ending in a dot or space
bool plain_path(const std::string& path)
{
    std::string part;
    for (const char c : path + "/") {
        if (c == '/') {
            if (part.empty() || part.back() == '.' || part.back() == ' ')
                return false;
            part.clear();
        } else if (std::isalnum(static_cast<unsigned char>(c)) || std::string(" ._-+()[]&'").find(c) != std::string::npos) {
            part += c;
        } else {
            return false;
        }
    }
    return true;
}

// An entry that may be written: under the addon's folder, a plain path, a type addons ship
bool safe(const vanacore::zipread::Entry& e, const std::string& name)
{
    if (e.symlink() || e.size > kMostFile || e.name.size() > 160 || e.name.compare(0, name.size() + 1, name + "/") != 0)
        return false;
    if (!plain_path(e.directory() ? e.name.substr(0, e.name.size() - 1) : e.name))
        return false;
    if (e.directory())
        return true;
    const std::string file = lower(e.name.substr(e.name.find_last_of('/') + 1));
    const std::size_t dot = file.find_last_of('.');
    return dot == std::string::npos ? listed(kBareNames, file) : listed(kTypes, file.substr(dot));
}

// Every file the package has looked at before any is written
bool check(const vanacore::zipread::Archive& zip, const std::string& name, std::wstring& why)
{
    std::uint64_t total = 0;
    std::set<std::string> seen;
    for (const auto& e : zip.entries) {
        if (e.name == "addon.json")
            continue;
        total += e.size;
        if (!safe(e, name) || total > kMostUnpacked || !seen.insert(lower(e.name)).second) {
            why = L"its package has a file it shouldn't";
            return false;
        }
    }
    if (seen.count(name + "/" + name + ".lua") == 0) {
        why = L"its package has no " + net::wide(name) + L".lua";
        return false;
    }
    return true;
}

// The package's files written under `staging`
bool unpack(const std::string& package, const std::string& name, const std::wstring& staging, std::wstring& why)
{
    vanacore::zipread::Archive zip;
    std::string error, data;
    if (!vanacore::zipread::parse(package, kMostEntries, zip, error)) {
        why = L"its package is damaged";
        return false;
    }
    if (!check(zip, name, why))
        return false;
    for (const auto& e : zip.entries) {
        if (e.name == "addon.json" || e.directory())
            continue;
        std::wstring path = staging + L"\\" + net::wide(e.name.substr(name.size() + 1));
        std::replace(path.begin(), path.end(), L'/', L'\\');
        if (!vanacore::zipread::extract(zip, e, data, error)) {
            why = L"its package is damaged";
            return false;
        }
        if (!make_dirs(path.substr(0, path.find_last_of(L'\\'))) || !net::write_file(path, data)) {
            why = L"VanaCore's folder can't be written to";
            return false;
        }
    }
    return true;
}

std::wstring folder_of(const std::wstring& dir, const Addon& addon)
{
    return dir + L"\\addons\\vanacore\\" + addon.name;
}

// `addon.version = '...'` in a main file's text, "" without one
std::wstring version_in(const std::string& lua)
{
    constexpr std::size_t kKey = sizeof "addon.version" - 1;
    for (std::size_t at = 0; (at = lua.find("addon.version", at)) != std::string::npos; at += kKey) {
        const std::size_t line = lua.find_last_of('\n', at), from = line == std::string::npos ? 0 : line + 1;
        if (lua.find_first_not_of(" \t", from) != at) // (in the middle of a line: a comment, or a use of it)
            continue;
        std::size_t p = lua.find_first_not_of(" \t", at + kKey);
        if (p == std::string::npos || lua[p] != '=')
            continue;
        p = lua.find_first_not_of(" \t", p + 1);
        if (p == std::string::npos || (lua[p] != '\'' && lua[p] != '"'))
            continue;
        const std::size_t end = lua.find(lua[p], p + 1);
        return end == std::string::npos ? L"" : net::wide(lua.substr(p + 1, end - p - 1));
    }
    return {};
}

std::wstring version_of(const std::wstring& lua_path)
{
    const HANDLE file = CreateFileW(lua_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return {};
    std::string text(64 * 1024, '\0');
    DWORD got = 0;
    if (!ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &got, nullptr))
        got = 0;
    CloseHandle(file);
    text.resize(got);
    const std::wstring version = version_in(text);
    return version.empty() ? L"0" : version; // (there, without a version: any release is newer)
}

// The number at `at` in a version, `at` then past its dot
unsigned long part(const std::wstring& s, std::size_t& at)
{
    unsigned long n = 0;
    for (; at < s.size() && s[at] != L'.'; ++at)
        if (std::iswdigit(s[at]))
            n = n * 10 + static_cast<unsigned long>(s[at] - L'0');
    ++at;
    return n;
}

} // namespace

const std::vector<Addon>& list()
{
    static const std::vector<Addon> all = {
        {L"vanastore", L"VanaStore", L"The addon store: /store in game", CEXI_ADDONS L"vanastore-latest/vanastore.json", CEXI_ADDONS},
    };
    return all;
}

int compare(const std::wstring& a, const std::wstring& b)
{
    for (std::size_t i = 0, j = 0; i < a.size() || j < b.size();) {
        const unsigned long x = part(a, i), y = part(b, j);
        if (x != y)
            return x < y ? -1 : 1;
    }
    return 0;
}

bool read_feed(const Addon& addon, const std::string& body, Release& out)
{
    out = {};
    out.version = net::wide(json_string(body, "version"));
    out.url = net::wide(json_string(body, "url"));
    out.min_vanacore = net::wide(json_string(body, "min_vanacore"));
    out.sha256 = lower(json_string(body, "sha256"));
    return json_string(body, "name") == narrow(addon.name) && is_version(out.version) && out.sha256.size() == 64 &&
           out.url.rfind(addon.packages, 0) == 0 && out.url.find(L"..") == std::wstring::npos;
}

std::wstring installed(const std::wstring& dir, const Addon& addon)
{
    return version_of(folder_of(dir, addon) + L"\\" + addon.name + L".lua");
}

bool install(const std::wstring& dir, const Addon& addon, const Release& release, const std::string& package, std::wstring& why)
{
    const std::wstring target = folder_of(dir, addon), staging = dir + L"\\cache\\bundled\\" + addon.name;
    remove_tree(staging); // (one the App was closed in the middle of)
    bool ok = unpack(package, narrow(addon.name), staging, why);
    if (ok && compare(version_of(staging + L"\\" + addon.name + L".lua"), release.version) != 0) { // (it'd be downloaded at every start)
        why = L"its package isn't version " + release.version;
        ok = false;
    }
    std::wstring kept;
    if (ok && exists(target)) {
        const std::wstring was = installed(dir, addon), backups = dir + L"\\backups\\addons";
        kept = backups + L"\\" + addon.name + L" " + (is_version(was) ? was : L"0");
        remove_tree(kept);
        ok = make_dirs(backups) && MoveFileExW(target.c_str(), kept.c_str(), 0);
        if (!ok) {
            why = L"the one there can't be replaced (a file in it is open?)";
            kept.clear();
        }
    }
    if (ok && !(make_dirs(dir + L"\\addons\\vanacore") && MoveFileExW(staging.c_str(), target.c_str(), 0))) {
        why = L"VanaCore's folder can't be written to";
        ok = false;
        if (!kept.empty())
            MoveFileExW(kept.c_str(), target.c_str(), 0);
    }
    if (!ok)
        remove_tree(staging);
    return ok;
}

} // namespace vcapp::bundled
