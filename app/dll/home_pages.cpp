// The server's tabs: what's installed (FFXI from the registry, else where Locate found it, or a server's own client; VanaCore
// beside the app), and the settings to make before the game starts in the server's settings file ([graphics], [pivot],
// [pivot.order]): the Overview, Graphics and Pivot pages, and the drop-downs.
#include "home.h"

#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <cwctype>
#include <cstring>
#include <cwchar>

#include "version.h"

namespace vcapp {

namespace {

bool exists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool is_folder(const std::wstring& path)
{
    const DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::wstring trimmed(std::wstring path)
{
    while (!path.empty() && (path.back() == L'\\' || path.back() == L'/'))
        path.pop_back();
    return path;
}

std::wstring parent(const std::wstring& path)
{
    const std::size_t at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? std::wstring() : path.substr(0, at);
}

bool same(const std::wstring& a, const std::wstring& b)
{
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

// HKLM\SOFTWARE\PlayOnline<region>\InstallFolder's `value` (32-bit view), "" when it isn't there
std::wstring install_value(const wchar_t* key_name, const wchar_t* value)
{
    std::wstring path = std::wstring(L"SOFTWARE\\") + key_name + L"\\InstallFolder";
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_QUERY_VALUE | KEY_WOW64_32KEY, &key) != ERROR_SUCCESS)
        return {};
    wchar_t text[MAX_PATH] = {};
    DWORD type = 0, size = sizeof(text) - sizeof(wchar_t);
    const bool ok = RegQueryValueExW(key, value, nullptr, &type, reinterpret_cast<BYTE*>(text), &size) == ERROR_SUCCESS && type == REG_SZ;
    RegCloseKey(key);
    return ok ? trimmed(text) : std::wstring();
}

// The renderers the Graphics tab offers: [graphics] renderer's value, its name
struct Renderer {
    const wchar_t *value, *name;
};
constexpr Renderer kRenderers[] = {{L"d3d12", L"DirectX 12"}, {L"d3d11", L"DirectX 11"}, {L"d3d9", L"DirectX 9"}, {L"d3d8", L"Original"}};

} // namespace

// --- vanacore.ini ------------------------------------------------------------------------------------------------------

// The server's settings file, or vanacore.ini for the app's own sections ([app], [app.servers]); VanaCore's own settings
// (its Settings tab) read vanacore.ini and are written to every server's file
std::wstring Home::ini_get(const wchar_t* section, const wchar_t* key, const wchar_t* fallback) const
{
    wchar_t text[2048] = {};
    const bool app = _wcsnicmp(section, L"app", 3) == 0 || view_ == kAppView;
    GetPrivateProfileStringW(section, key, fallback, text, 2048, (app ? app_ini_ : ini_).c_str());
    return text;
}

void Home::ini_set(const wchar_t* section, const wchar_t* key, const std::wstring* value)
{
    if (_wcsnicmp(section, L"app", 3) == 0) {
        set_in(app_ini_, section, key, value);
    } else if (view_ == kAppView) {
        for (const std::wstring& file : settings_files(false))
            set_in(file, section, key, value);
    } else {
        set_in(ini_, section, key, value);
    }
}

// `value` null: the key taken out. A new file is made UTF-16 (as VanaCore writes vanacore.ini), so Windows keeps it so.
void Home::set_in(const std::wstring& ini, const wchar_t* section, const wchar_t* key, const std::wstring* value)
{
    if (value != nullptr && !exists(ini)) {
        const HANDLE file = CreateFileW(ini.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            const BYTE bom[] = {0xFF, 0xFE};
            DWORD written = 0;
            WriteFile(file, bom, sizeof bom, &written, nullptr);
            CloseHandle(file);
        }
    }
    WritePrivateProfileStringW(section, key, value != nullptr ? value->c_str() : nullptr, ini.c_str());
}

// --- what's installed --------------------------------------------------------------------------------------------------

// FFXI: the registry's install ([client] retail.region's, else US, EU, JP as VanaCore looks), else where Locate found it
// ([client] retail.pol, [app] ffxi); its tools' gamepad config for its region; FFXiMain.dll's date
void Home::detect()
{
    install_ = {};
    const Server& server = current();
    if (server.own) { // its own client: its FINAL FANTASY XI folder, PlayOnline beside it
        if (exists(server.folder + L"\\FFXiMain.dll")) {
            install_.ffxi = server.folder;
            const std::wstring pol = parent(server.folder) + L"\\PlayOnlineViewer";
            if (exists(pol + L"\\polcore.dll") || exists(pol + L"\\pol.exe"))
                install_.pol = pol;
        }
    }
    struct Region {
        const wchar_t *name, *key, *tools;
    };
    static const Region kRegions[] = {{L"us", L"PlayOnlineUS", L"ToolsUS"}, {L"eu", L"PlayOnlineEU", L"ToolsEU"}, {L"jp", L"PlayOnline", L"Tools"}};
    const std::wstring wanted = ini_get(L"client", L"retail.region");
    for (int pass = 0; pass < 2 && install_.ffxi.empty() && !server.own; ++pass)
        for (const Region& region : kRegions) {
            if (pass == 0 && !same(wanted, region.name))
                continue;
            const std::wstring ffxi = install_value(region.key, L"0001");
            if (ffxi.empty() || !exists(ffxi + L"\\FFXiMain.dll"))
                continue;
            install_.ffxi = ffxi;
            install_.pol = install_value(region.key, L"1000");
            install_.region = region.name;
            install_.registry = true;
            break;
        }
    const std::wstring pol = trimmed(ini_get(L"client", L"retail.pol")), ffxi = trimmed(ini_get(L"app", L"ffxi"));
    if (!server.own && !pol.empty() && exists(pol + L"\\pol.exe"))
        install_.pol = pol; // (VanaCore.exe --retail starts this one: as retail.pol says)
    if (!server.own && install_.ffxi.empty() && !ffxi.empty() && exists(ffxi + L"\\FFXiMain.dll"))
        install_.ffxi = ffxi;
    if (install_.ffxi.empty())
        install_.pol.clear(); // (no game to play)
    if (install_.region.empty())
        install_.region = wanted.empty() ? L"us" : wanted;
    const wchar_t* tools = same(install_.region, L"eu") ? L"ToolsEU" : same(install_.region, L"jp") ? L"Tools" : L"ToolsUS";
    for (const wchar_t* folder : {tools, L"ToolsUS", L"ToolsEU", L"Tools"}) {
        const std::wstring at = install_.ffxi + L"\\" + folder + L"\\";
        if (!install_.ffxi.empty() && install_.pad.empty() && exists(at + L"FFXiPadConfig.exe"))
            install_.pad = at + L"FFXiPadConfig.exe";
        if (!install_.ffxi.empty() && install_.config.empty() && exists(at + L"FINAL FANTASY XI Config.exe"))
            install_.config = at + L"FINAL FANTASY XI Config.exe";
    }
    ffxi_date_.clear();
    WIN32_FILE_ATTRIBUTE_DATA data{};
    SYSTEMTIME utc{}, local{};
    if (!install_.ffxi.empty() && GetFileAttributesExW((install_.ffxi + L"\\FFXiMain.dll").c_str(), GetFileExInfoStandard, &data) &&
        FileTimeToSystemTime(&data.ftLastWriteTime, &utc) && SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local)) {
        static const wchar_t* const kMonths[] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
        ffxi_date_ = std::to_wstring(local.wDay) + L" " + kMonths[(local.wMonth + 11) % 12] + L" " + std::to_wstring(local.wYear);
    }
}

std::wstring Home::pick_folder(const wchar_t* title) const
{
    IFileOpenDialog* dialog = nullptr;
    std::wstring picked;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
        return picked;
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(title);
    IShellItem* item = nullptr;
    wchar_t* path = nullptr;
    if (SUCCEEDED(dialog->Show(window_)) && SUCCEEDED(dialog->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        picked = trimmed(path);
        CoTaskMemFree(path);
    }
    if (item != nullptr)
        item->Release();
    dialog->Release();
    return picked;
}

// Locate: a folder of the install (FINAL FANTASY XI's, PlayOnlineViewer's, SquareEnix or the one above it); the two found
// from it go to [app] ffxi and [client] retail.pol (VanaCore.exe --retail starts that PlayOnline)
void Home::locate()
{
    const std::wstring at = pick_folder(L"Where's FINAL FANTASY XI? (its folder, PlayOnline's, or the one they're in)");
    if (at.empty())
        return;
    std::wstring ffxi, pol;
    for (const std::wstring& p : {at, at + L"\\FINAL FANTASY XI", at + L"\\SquareEnix\\FINAL FANTASY XI", parent(at) + L"\\FINAL FANTASY XI"})
        if (ffxi.empty() && exists(p + L"\\FFXiMain.dll"))
            ffxi = p;
    for (const std::wstring& p : {at, at + L"\\PlayOnlineViewer", at + L"\\SquareEnix\\PlayOnlineViewer", parent(at) + L"\\PlayOnlineViewer",
                                  parent(ffxi) + L"\\PlayOnlineViewer"})
        if (pol.empty() && exists(p + L"\\pol.exe"))
            pol = p;
    if (ffxi.empty() || pol.empty()) {
        MessageBoxW(window_, ffxi.empty() ? L"There's no FINAL FANTASY XI (FFXiMain.dll) there." : L"There's no PlayOnline (pol.exe) beside FINAL FANTASY XI there.",
                    L"VanaCore", MB_OK | MB_ICONWARNING);
        return;
    }
    ini_set(L"app", L"ffxi", &ffxi);
    for (const std::wstring& file : settings_files(true)) // (every server on the retail install, and Retail's profiles, start it from there)
        set_in(file, L"client", L"retail.pol", &pol);
    detect();
}

void Home::open(const std::wstring& what, const wchar_t* args)
{
    ShellExecuteW(window_, nullptr, what.c_str(), args, parent(what).c_str(), SW_SHOWNORMAL);
}

// --- Pivot -------------------------------------------------------------------------------------------------------------

// [pivot] enabled and rootfolder (relative: from the app's folder), [pivot.order]'s overlays in their order (on), then the
// root's other folders (off)
void Home::load_pivot()
{
    pivot_on_ = ini_get(L"pivot", L"enabled", L"0") == L"1";
    std::wstring root = trimmed(ini_get(L"pivot", L"rootfolder", L"pivot"));
    pivot_root_ = root.size() > 1 && (root[1] == L':' || root[0] == L'\\') ? root : dir_ + L"\\" + root;
    overlays_.clear();
    std::vector<std::pair<int, std::wstring>> order;
    wchar_t keys[8192] = {};
    const DWORD n = GetPrivateProfileStringW(L"pivot.order", nullptr, L"", keys, 8192, ini_.c_str());
    for (const wchar_t* key = keys; key < keys + n && *key != 0; key += wcslen(key) + 1) {
        const std::wstring name = trimmed(ini_get(L"pivot.order", key));
        if (!name.empty() && std::iswdigit(key[0]))
            order.push_back({_wtoi(key), name});
    }
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [index, name] : order)
        overlays_.push_back({name, true});
    WIN32_FIND_DATAW found{};
    const HANDLE find = FindFirstFileW((pivot_root_ + L"\\*").c_str(), &found);
    if (find != INVALID_HANDLE_VALUE) {
        std::vector<std::wstring> others;
        do {
            const std::wstring name = found.cFileName;
            if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0 || name == L"." || name == L"..")
                continue;
            if (std::none_of(overlays_.begin(), overlays_.end(), [&](const Overlay& o) { return same(o.name, name); }))
                others.push_back(name);
        } while (FindNextFileW(find, &found));
        FindClose(find);
        std::sort(others.begin(), others.end(), [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
        for (const std::wstring& name : others)
            overlays_.push_back({name, false});
    }
}

// [pivot.order] as the list has it: its keys each taken out (the section's notes stay), then 0= on for the ones that are on
void Home::save_pivot()
{
    wchar_t keys[8192] = {};
    const DWORD n = GetPrivateProfileStringW(L"pivot.order", nullptr, L"", keys, 8192, ini_.c_str());
    std::vector<std::wstring> old;
    for (const wchar_t* key = keys; key < keys + n && *key != 0; key += wcslen(key) + 1)
        old.push_back(key);
    for (const std::wstring& key : old)
        ini_set(L"pivot.order", key.c_str(), nullptr);
    int index = 0;
    for (const Overlay& o : overlays_)
        if (o.on)
            ini_set(L"pivot.order", std::to_wstring(index++).c_str(), &o.name);
}

// --- the pages ---------------------------------------------------------------------------------------------------------

float Home::t_of(int hit) const
{
    return hover_ != hit ? 0.0f : pressed_ == hit ? 1.0f : 0.6f;
}

// A fact: a tick (teal) or a cross (rose), a line, and a dimmer one under it
void Home::fact(float x, float cy, bool ok, const std::wstring& title, const std::wstring& detail, float room)
{
    canvas_.glyph(ok ? ui::icon::check : ui::icon::cancel, ui::Font::IconBig, x + 12, cy, ui::rgb(ok ? ui::pal::teal : ui::pal::rose));
    canvas_.text(canvas_.fit(title, ui::Font::Body, room - 36, false), ui::Font::Body, x + 36, cy - 9, ui::rgb(ui::pal::text));
    canvas_.text(canvas_.fit(detail, ui::Font::Small, room - 36, true), ui::Font::Small, x + 36, cy + 10, ui::rgb(ui::pal::dim));
}

void Home::draw_page(const D2D1_RECT_F& r)
{
    canvas_.fill(r.left, r.top, r.right - r.left, r.bottom - r.top, 8, ui::rgb(ui::pal::ink, 0.92f));
    canvas_.inset_shadow(r, 8, 14);
    canvas_.outline(r.left, r.top, r.right - r.left, r.bottom - r.top, 8, ui::rgb(ui::pal::white, 0.08f));
    const D2D1_RECT_F in = D2D1::RectF(r.left + 16, r.top + 14, r.right - 16, r.bottom - 14);
    if (view_ == kAddView) {
        if (add_tab_ == kByHand)
            page_server_form(in);
        else if (add_tab_ == kDirectory)
            page_directory(in);
        else
            page_install(in);
        return;
    }
    if (view_ == kAppView) {
        if (app_tab_ == 0)
            page_settings(in);
        else
            page_logs(in);
        return;
    }
    switch (tab_) {
    case kOverview:
        page_overview(in);
        break;
    case kUpdates:
        page_updates(in);
        break;
    case kAccounts:
        page_accounts(in);
        break;
    case kAddons:
        page_addons(in);
        break;
    case kPivot:
        page_pivot(in);
        break;
    case kGraphics:
        page_graphics(in);
        break;
    case kConfig: // (the form, filled with the server picked)
        if (editing_ != server_)
            open_config();
        page_server_form(in);
        break;
    case kErrors:
        page_errors(in);
        break;
    default:
        break;
    }
}

// The server's overview: what to do next, its game files, its login and accounts (Retail: FFXI and VanaCore), and the game's
// tools and the server's link at the page's foot
void Home::page_overview(const D2D1_RECT_F& r)
{
    const Server& s = current();
    const float w = r.right - r.left, row = 46;
    const bool found = !install_.ffxi.empty();
    // the welcome: a word on VanaCore (amber, what's missing, while something keeps START from working)
    std::wstring title = L"Welcome to VanaCore",
                 next = L"Vana'diel as you remember it, made to look and run the way it always should have: modern graphics, smooth "
                        L"frame rates, sharp text, and the addons you already love.";
    bool ready = true;
    if (!found)
        title = L"FINAL FANTASY XI not found", ready = false,
        next = s.own ? s.name + L"'s client isn't where it was: choose its folder again on the Config tab."
                     : L"Show VanaCore where FINAL FANTASY XI is with Locate.";
    else if (game_.empty())
        title = updating() ? L"Installing VanaCore" : L"VanaCore not found", ready = false,
        next = updating() ? L"VanaCore is being installed in the App's folder: START works once it's done."
                          : L"VanaCore isn't in the App's folder yet: the Errors tab says why.";
    else if (!s.retail() && s.accounts.empty())
        title = L"Add an account", ready = false, next = s.name + L" needs the account you log in with: add it on the Accounts tab.";
    float cy = r.top + canvas_.callout(r.left, r.top, w, title, next, ready ? ui::pal::accent : ui::pal::amber) + 30;
    // the game files: a tick and their folder, or a cross and Locate (the retail install's)
    const float bw = canvas_.button_width(L"Locate\x2026", ui::icon::folder);
    const bool locate_here = !found && !s.own;
    if (s.retail())
        fact(r.left, cy, found, found ? L"FINAL FANTASY XI" : L"FINAL FANTASY XI not found",
             found ? install_.ffxi : L"Not in the registry: show VanaCore where it is", locate_here ? w - bw - 12 : w);
    else
        fact(r.left, cy, found, s.own ? L"Game files: its own client" : L"Game files: the retail install",
             found ? install_.ffxi : s.own ? s.folder + L" isn't there" : L"Not in the registry: show VanaCore where it is",
             locate_here ? w - bw - 12 : w);
    if (locate_here) {
        const D2D1_RECT_F b = D2D1::RectF(r.right - bw, cy - ui::kButtonH / 2, r.right, cy + ui::kButtonH / 2);
        canvas_.button(b, L"Locate\x2026", ui::Button::Accent, t_of(kLocate), true, ui::icon::folder);
        hits_.add(kLocate, b);
    }
    cy += row;
    if (s.retail()) { // VanaCore beside the app
        fact(r.left, cy, !game_.empty(), game_.empty() ? L"VanaCore not found" : L"VanaCore" + (vanacore_.empty() ? L"" : L" v" + vanacore_),
             game_.empty() ? L"Put VanaCoreApp in VanaCore's folder" : game_, w);
    } else { // its login, its accounts
        fact(r.left, cy, true, L"Login: " + s.host,
             L"XI Loader " + (s.version.empty() ? std::wstring(L"Auto: VanaCore's, or the one the server asks for") : s.version), w);
        cy += row;
        std::wstring names;
        for (const Account& a : s.accounts)
            names += (names.empty() ? L"" : L", ") + a.user;
        fact(r.left, cy, !s.accounts.empty(), s.accounts.size() == 1 ? L"1 account" : std::to_wstring(s.accounts.size()) + L" accounts",
             names.empty() ? L"None yet" : names, w);
    }
    // the game's tools at the page's foot: its gamepad config, and its folder
    const float y = r.bottom - ui::kButtonH / 2, h = ui::kButtonH / 2;
    const std::wstring pad = L"Gamepad Config", folder = L"Open Folder";
    const float pw = canvas_.button_width(pad, ui::icon::gamepad), fw = canvas_.button_width(folder, ui::icon::folder);
    const D2D1_RECT_F p = D2D1::RectF(r.left, y - h, r.left + pw, y + h);
    canvas_.button(p, pad, ui::Button::Secondary, t_of(kPad), !install_.pad.empty(), ui::icon::gamepad);
    if (!install_.pad.empty())
        hits_.add(kPad, p);
    const D2D1_RECT_F f = D2D1::RectF(p.right + 8, y - h, p.right + 8 + fw, y + h);
    canvas_.button(f, folder, ui::Button::Secondary, t_of(kFfxiFolder), found, ui::icon::folder);
    if (found)
        hits_.add(kFfxiFolder, f);
    // the server's link at the right, purple (Retail: VanaCore's Discord)
    if (!s.retail() && s.link.empty())
        return;
    const bool discord_link = s.retail() || s.link.find(L"discord") != std::wstring::npos;
    const std::wstring label = discord_link ? L"Discord" : L"Website";
    const float dw = canvas_.button_width(label, ui::icon::open);
    const D2D1_RECT_F d = D2D1::RectF(r.right - dw, y - h, r.right, y + h);
    canvas_.button(d, label, ui::Button::Purple, t_of(kDiscord), true, ui::icon::open);
    hits_.add(kDiscord, d);
    tip(kDiscord, s.retail() ? L"VanaCore's Discord" : s.link);
}

void Home::page_graphics(const D2D1_RECT_F& r)
{
    std::wstring now = ini_get(L"graphics", L"renderer", L"d3d8");
    float y = r.top + 6;
    canvas_.text(L"RENDERER", ui::Font::Label, r.left, y, ui::rgb(ui::pal::dim));
    y += 28;
    float x = r.left;
    int picked = 3;
    for (int i = 0; i < 4; ++i)
        if (same(now, kRenderers[i].value))
            picked = i;
    for (int i = 0; i < 4; ++i) {
        const float bw = canvas_.button_width(kRenderers[i].name);
        const D2D1_RECT_F b = D2D1::RectF(x, y - ui::kButtonH / 2, x + bw, y + ui::kButtonH / 2);
        canvas_.button(b, kRenderers[i].name, i == picked ? ui::Button::Accent : ui::Button::Secondary, t_of(kRenderer + i));
        hits_.add(kRenderer + i, b);
        x += bw + 6;
    }
    // the window's mode, the game's resolution and the interface's, then the frame rate: /vana's drop-downs (Client > Display,
    // Resolution, Frame rate), three a row
    y += 38;
    static const wchar_t* const kLabels[] = {L"MODE", L"RESOLUTION", L"UI RESOLUTION", L"MAX FPS", L"CUTSCENE FPS", L"BACKGROUND FPS"};
    const float gap = 12, w = (r.right - r.left - gap * 2) / 3;
    for (int d = 0; d <= kBackgroundFps; ++d) {
        const float fx = r.left + (d % 3) * (w + gap), fy = y + (d / 3) * 56;
        canvas_.text(kLabels[d], ui::Font::Label, fx, fy, ui::rgb(ui::pal::dim));
        const std::vector<Choice> list = choices(d);
        const std::wstring value = drop_value(d);
        std::wstring shown = value;
        for (const Choice& c : list)
            if (!c.sep && !c.header && same(c.value, value))
                shown = c.label;
        draw_field(d, D2D1::RectF(fx, fy + 12, fx + w, fy + 42), shown);
    }
    // at the bottom: V-Sync and the FPS counter's switches, and the game's own settings tool
    const float by = r.bottom - ui::kButtonH / 2;
    const struct {
        int hit;
        const wchar_t* label;
        bool on;
    } kSwitches[] = {{kVsync, L"V-Sync", ini_get(L"graphics", L"vsync", L"0") == L"1"},
                     {kFpsCounter, L"FPS counter", ini_get(L"client", L"fps.display", L"1") != L"0"}};
    float sx = r.left;
    for (const auto& s : kSwitches) {
        canvas_.toggle(sx, by, s.on, hover_ == s.hit);
        canvas_.text(s.label, ui::Font::Body, sx + 42, by - 1, ui::rgb(ui::pal::text));
        const float right = sx + 42 + canvas_.text_width(s.label, ui::Font::Body);
        hits_.add(s.hit, D2D1::RectF(sx, by - 11, right, by + 11));
        sx = right + 28;
    }
    tip(kFpsCounter, L"Shows the frames per second in the game");
    const std::wstring config = L"FFXI Config";
    const float cw = canvas_.button_width(config, ui::icon::settings);
    const D2D1_RECT_F c = D2D1::RectF(r.right - cw, by - ui::kButtonH / 2, r.right, by + ui::kButtonH / 2);
    canvas_.button(c, config, ui::Button::Secondary, t_of(kFfxiConfig), !install_.config.empty(), ui::icon::settings);
    if (!install_.config.empty())
        hits_.add(kFfxiConfig, c);
    tip(kFfxiConfig, L"FINAL FANTASY XI's own settings");
}

// --- the drop-downs (the Graphics tab's, the Settings tab's, the server form's) --------------------------------------------

// A drop-down's field showing `shown` (a size after " - " left out when it's too long); it opens from here (`hit` false: the
// caller adds its hit)
void Home::draw_field(int d, const D2D1_RECT_F& field, std::wstring shown, bool hit)
{
    const float w = field.right - field.left;
    const bool open = drop_ == d, over = hover_ == kDrop + d;
    canvas_.fill(field.left, field.top, w, 30, 4, ui::rgb(over || open ? ui::pal::hover : ui::pal::well, 0.95f));
    canvas_.outline(field.left, field.top, w, 30, 4, open ? ui::rgb(ui::pal::accent, 0.8f) : ui::rgb(over ? ui::pal::accent_lo : ui::pal::well_edge));
    const std::size_t dash = shown.find(L" - "); // (too long for the field: without its size)
    if (canvas_.text_width(shown, ui::Font::Body) > w - 40 && dash != std::wstring::npos)
        shown.resize(dash);
    canvas_.text(canvas_.fit(shown, ui::Font::Body, w - 40, false), ui::Font::Body, field.left + 10, field.top + 14, ui::rgb(ui::pal::text));
    canvas_.glyph(open ? ui::icon::up : ui::icon::down, ui::Font::IconBig, field.right - 16, field.top + 15, ui::rgb(over || open ? ui::pal::white : ui::pal::text2));
    if (hit)
        hits_.add(kDrop + d, field);
    drop_at_[d] = field;
}

// The frame rate drop-downs' [client] keys, and what each is unset
namespace {
struct FpsKey {
    const wchar_t *key, *fallback;
};
constexpr FpsKey kFpsKeys[] = {{L"fps.max", L"60"}, {L"fps.cutscene", L""}, {L"fps.background", L"0"}};
} // namespace

// What a drop-down has now: [ffxi] mode (unset: Borderless fullscreen, as VanaCore hands it to the game), resolution.game
// (unset: auto), resolution.ui (unset: Same as Resolution); [client] fps.max (unset: 60), fps.cutscene (unset: the same),
// fps.background (unset: 0, the same)
std::wstring Home::drop_value(int d) const
{
    if (d == kLoginVersion) // (the server form's, not a file's: "" Auto)
        return form_.version;
    if (d == kAddonFont) // ([client] imgui.font: unset, Agave)
        return trimmed(ini_get(L"client", L"imgui.font"));
    if (d >= kMaxFps) {
        const FpsKey& k = kFpsKeys[d - kMaxFps];
        const std::wstring v = trimmed(ini_get(L"client", k.key, k.fallback));
        return v.empty() ? k.fallback : v;
    }
    if (d == kMode) {
        std::wstring mode = ini_get(L"ffxi", L"mode");
        mode.erase(std::remove_if(mode.begin(), mode.end(), [](wchar_t c) { return c == L' ' || c == L'_' || c == L'-'; }), mode.end());
        for (wchar_t& c : mode)
            c = static_cast<wchar_t>(std::towlower(c));
        return mode.empty() ? L"borderlessfullscreen" : mode == L"0" ? L"fullscreen" : mode == L"1" ? L"windowed" : mode == L"2" ? L"borderless" : mode == L"3" ? L"borderlessfullscreen" : mode;
    }
    std::wstring v = ini_get(L"ffxi", d == kResolution ? L"resolution.game" : L"resolution.ui");
    v.erase(std::remove(v.begin(), v.end(), L' '), v.end());
    for (wchar_t& c : v)
        c = static_cast<wchar_t>(std::towlower(c));
    return v.empty() && d == kResolution ? L"auto" : v;
}

// A drop-down's choices, as /vana lists them (data.lua's Client page): the mode's three (the old Full screen too while the
// file has it); the resolutions' shares of the screen (and of the game window for the interface's), a line, then the sizes,
// widest first, the screen's own marked (added when it isn't one of them), and a size the file has that isn't listed
std::vector<Home::Choice> Home::choices(int d) const
{
    std::vector<Choice> out;
    if (d == kMode) {
        if (drop_value(kMode) == L"fullscreen")
            out.push_back({L"fullscreen", L"Full screen"});
        out.push_back({L"windowed", L"Windowed"});
        out.push_back({L"borderless", L"Borderless windowed"});
        out.push_back({L"borderlessfullscreen", L"Borderless fullscreen"});
        return out;
    }
    if (d == kAddonFont)
        return font_choices();
    if (d == kLoginVersion)
        return version_choices();
    if (d >= kMaxFps) { // (/vana's Max FPS, Cutscene FPS, Background FPS; a rate the file has that isn't listed too)
        if (d == kCutsceneFps)
            out.push_back({L"", L"Same as Max FPS"});
        if (d == kBackgroundFps) {
            out.push_back({L"0", L"Same as Max FPS"});
            out.push_back({L"30", L"Reduced FPS"});
        } else {
            out.push_back({L"30", L"30 FPS"});
            if (d == kMaxFps)
                out.push_back({L"45", L"45 FPS"});
            out.push_back({L"60", L"60 FPS"});
            out.push_back({L"0", L"Unlocked"});
        }
        const std::wstring now = drop_value(d);
        if (std::none_of(out.begin(), out.end(), [&](const Choice& c) { return same(c.value, now); }))
            out.push_back({now, now + L" FPS"});
        return out;
    }
    // the screen the app is on, and its work area (less the taskbar), in pixels
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &mi);
    const int mw = mi.rcMonitor.right - mi.rcMonitor.left, mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    const int ww = mi.rcWork.right - mi.rcWork.left, wh = mi.rcWork.bottom - mi.rcWork.top;
    auto size = [](int w, int h) { return std::to_wstring(w) + L" x " + std::to_wstring(h); };
    if (d == kUiResolution) {
        out.push_back({L"", L"Same as Resolution"});
        out.push_back({L"window", L"Fit the game window"});
        out.push_back({L"window-75", L"75% of the game window"});
        out.push_back({L"window-50", L"50% of the game window"});
    }
    for (int share : {100, 75, 50}) {
        const std::wstring at = mw > 0 ? L" - " + size((mw * share + 50) / 100, (mh * share + 50) / 100) : L"";
        out.push_back({share == 100 ? L"auto" : L"auto-" + std::to_wstring(share), (share == 100 ? L"Screen (auto)" : std::to_wstring(share) + L"% of the screen") + at});
        if (share == 100 && d == kResolution)
            out.push_back({L"auto-taskbar", L"Screen without the taskbar" + (ww > 0 ? L" - " + size(ww, wh) : L"")});
    }
    out.push_back({L"", L"", true});
    static const int kSizes[][2] = {{1280, 720}, {1280, 800}, {1366, 768}, {1440, 900}, {1600, 900}, {1680, 1050}, {1920, 1080},
                                    {1920, 1200}, {2400, 1350}, {2560, 1080}, {2560, 1440}, {2560, 1600}, {3440, 1440}, {3840, 2160}};
    std::vector<std::pair<int, int>> sizes;
    for (const auto& s : kSizes)
        sizes.push_back({s[0], s[1]});
    if (mw > 0 && std::find(sizes.begin(), sizes.end(), std::make_pair(mw, mh)) == sizes.end())
        sizes.push_back({mw, mh});
    std::sort(sizes.begin(), sizes.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second > b.second; });
    for (const auto& [w, h] : sizes)
        out.push_back({std::to_wstring(w) + L"x" + std::to_wstring(h), size(w, h) + (w == mw && h == mh ? L" (screen)" : L"")});
    const std::wstring now = drop_value(d);
    if (std::none_of(out.begin(), out.end(), [&](const Choice& c) { return !c.sep && same(c.value, now); }))
        out.push_back({now, now});
    return out;
}

// The open drop-down's list, under its field (above it when there's no room): eight rows at most, the wheel scrolls the rest
void Home::draw_drop()
{
    const std::vector<Choice> list = choices(drop_);
    const D2D1_RECT_F field = drop_at_[drop_];
    const float row = 28, sep = 9;
    const int most = 8, count = static_cast<int>(list.size());
    auto height_of = [&](const Choice& c) { return c.sep ? sep : row; };
    // the rows that show: from drop_scroll_, as many as fit in `most` rows' height
    drop_scroll_ = std::max(0, std::min(drop_scroll_, std::max(0, count - most)));
    float h = 8;
    int shown = 0;
    for (int i = drop_scroll_; i < count && h + height_of(list[i]) <= most * row + 8; ++i, ++shown)
        h += height_of(list[i]);
    const float w = std::max(field.right - field.left, 250.0f);
    const float below = field.bottom + 4, above = field.top - 4 - h;
    const float top = below + h <= canvas_.height() - 8 || above < 8 ? below : above;
    const float left = std::min(field.left, canvas_.width() - 8 - w);
    for (int i = 5; i >= 1; --i) {
        const float g = static_cast<float>(i);
        canvas_.fill(left - g, top - g + 4, w + 2 * g, h + 2 * g, 6 + g, ui::rgb(0x000000, 0.07f));
    }
    canvas_.fill(left, top, w, h, 6, ui::rgb(0x0B0E18, 0.98f));
    canvas_.outline(left, top, w, h, 6, ui::rgb(ui::pal::white, 0.14f));
    const std::wstring now = drop_value(drop_);
    float y = top + 4;
    for (int k = 0; k < shown; ++k) {
        const int i = drop_scroll_ + k;
        const Choice& c = list[i];
        if (c.sep) {
            canvas_.line(left + 10, y + sep / 2, left + w - 10, y + sep / 2, ui::rgb(ui::pal::white, 0.1f));
            y += sep;
            continue;
        }
        if (c.header) {
            canvas_.text(canvas_.fit(c.label, ui::Font::Label, w - 24, false), ui::Font::Label, left + 12, y + row / 2 + 2, ui::rgb(ui::pal::dim));
            y += row;
            continue;
        }
        const bool picked = same(c.value, now), over = hover_ == kDropItem + i;
        if (over)
            canvas_.fill(left + 4, y, w - 8, row, 4, ui::rgb(ui::pal::white, 0.08f));
        if (picked)
            canvas_.glyph(ui::icon::check, ui::Font::Icon, left + 18, y + row / 2, ui::rgb(ui::pal::teal));
        canvas_.text(canvas_.fit(c.label, ui::Font::Body, w - 44, false), ui::Font::Body, left + 34, y + row / 2 - 1,
                     ui::rgb(picked || over ? ui::pal::white : ui::pal::text2));
        hits_.add(kDropItem + i, D2D1::RectF(left + 4, y, left + w - 4, y + row));
        y += row;
    }
    if (drop_scroll_ > 0 || drop_scroll_ + shown < count) // (more than show: where in the list)
        canvas_.fill(left + w - 4, top + 6 + (h - 12) * drop_scroll_ / count, 2, std::max(12.0f, (h - 12) * shown / count), 1, ui::rgb(ui::pal::white, 0.25f));
    // (the list's rows first: Hits::at takes the first match, and the list lies over the page)
    std::stable_partition(hits_.list.begin(), hits_.list.end(), [](const auto& hit) { return hit.first >= kDropItem; });
}

// A pick from the open drop-down: written to the profile's file (a resolution pick also takes out [window] lastsize, the size
// the window's edges were dragged to, as /vana does, so the window is the size picked)
void Home::pick(int index)
{
    const std::vector<Choice> list = choices(drop_);
    if (index < 0 || index >= static_cast<int>(list.size()) || list[index].sep)
        return;
    if (list[index].header)
        return;
    const std::wstring& value = list[index].value;
    if (drop_ == kLoginVersion) {
        form_.version = value;
    } else if (drop_ == kAddonFont) {
        ini_set(L"client", L"imgui.font", value.empty() ? nullptr : &value);
    } else if (drop_ >= kMaxFps) {
        ini_set(L"client", kFpsKeys[drop_ - kMaxFps].key, value.empty() ? nullptr : &value);
    } else if (drop_ == kMode) {
        ini_set(L"ffxi", L"mode", &value);
    } else {
        ini_set(L"ffxi", drop_ == kResolution ? L"resolution.game" : L"resolution.ui", value.empty() ? nullptr : &value);
        if (drop_ == kResolution)
            ini_set(L"window", L"lastsize", nullptr);
    }
}

void Home::page_pivot(const D2D1_RECT_F& r)
{
    // the switch, the root folder, Choose and Open
    float y = r.top + 8;
    canvas_.toggle(r.left, y, pivot_on_, hover_ == kPivotOn);
    canvas_.text(L"Pivot", ui::Font::Body, r.left + 42, y - 1, ui::rgb(ui::pal::text));
    hits_.add(kPivotOn, D2D1::RectF(r.left, y - 11, r.left + 42 + canvas_.text_width(L"Pivot", ui::Font::Body), y + 11));
    const float ow = ui::kButtonH, cw = canvas_.button_width(L"Choose\x2026", ui::icon::folder), h = ui::kButtonH / 2;
    const D2D1_RECT_F open = D2D1::RectF(r.right - ow, y - h, r.right, y + h), choose = D2D1::RectF(open.left - 6 - cw, y - h, open.left - 6, y + h);
    canvas_.button(choose, L"Choose\x2026", ui::Button::Secondary, t_of(kPivotRoot), true, ui::icon::folder);
    canvas_.button(open, L"", ui::Button::Ghost, t_of(kPivotOpen), is_folder(pivot_root_), ui::icon::open);
    hits_.add(kPivotRoot, choose);
    if (is_folder(pivot_root_))
        hits_.add(kPivotOpen, open);
    tip(kPivotOpen, L"Open the overlays' folder");
    const float px = r.left + 42 + canvas_.text_width(L"Pivot", ui::Font::Body) + 14;
    canvas_.text(canvas_.fit(pivot_root_, ui::Font::Small, choose.left - 10 - px, true), ui::Font::Small, px, y, ui::rgb(ui::pal::dim));
    // the overlays: on ones in their order (looked in first at the top), then the rest
    y += 22;
    canvas_.line(r.left, y, r.right, y, ui::rgb(ui::pal::white, 0.08f));
    const float row = 27, top = y + 4;
    const int rows = static_cast<int>((r.bottom - top) / row);
    if (overlays_.empty()) {
        canvas_.text(is_folder(pivot_root_) ? L"No overlays here yet: each mod goes in a folder of its own in it" : L"There's no such folder yet: Choose one",
                     ui::Font::Small, r.left, top + row / 2, ui::rgb(ui::pal::dim));
        return;
    }
    pivot_scroll_ = std::max(0, std::min(pivot_scroll_, static_cast<int>(overlays_.size()) - rows));
    int on_count = 0;
    for (const Overlay& o : overlays_)
        on_count += o.on ? 1 : 0;
    for (int k = 0; k < rows && pivot_scroll_ + k < static_cast<int>(overlays_.size()); ++k) {
        const int i = pivot_scroll_ + k;
        const Overlay& o = overlays_[i];
        const float cy = top + k * row + row / 2;
        const int id = kRow + i * 4;
        if (hover_ >= id && hover_ < id + 4)
            canvas_.fill(r.left - 6, cy - row / 2 + 1, r.right - r.left + 12, row - 2, 4, ui::rgb(ui::pal::white, 0.04f));
        canvas_.toggle(r.left, cy, o.on, hover_ == id);
        hits_.add(id, D2D1::RectF(r.left, cy - 10, r.left + 30, cy + 10));
        tip(id, o.on ? L"Turn off" : L"Turn on");
        if (o.on)
            canvas_.text(std::to_wstring(i + 1), ui::Font::Small, r.left + 40, cy, ui::rgb(ui::pal::accent2));
        canvas_.text(canvas_.fit(o.name, ui::Font::Body, r.right - r.left - 130, true), ui::Font::Body, r.left + 58, cy - 1,
                     ui::rgb(o.on ? ui::pal::text : ui::pal::dim));
        if (!o.on)
            continue;
        const bool up = i > 0, down = i + 1 < on_count;
        const float ax = r.right - 52;
        for (int part = 1; part <= 2; ++part) {
            const bool can = part == 1 ? up : down;
            const D2D1_RECT_F b = D2D1::RectF(ax + (part - 1) * 26, cy - 11, ax + (part - 1) * 26 + 24, cy + 11);
            if (can && hover_ == id + part)
                canvas_.fill(b.left, b.top, b.right - b.left, b.bottom - b.top, 4, ui::rgb(ui::pal::white, pressed_ == id + part ? 0.16f : 0.1f));
            canvas_.glyph(part == 1 ? ui::icon::up : ui::icon::down, ui::Font::IconBig, (b.left + b.right) / 2, cy,
                          ui::rgb(can ? (hover_ == id + part ? ui::pal::white : ui::pal::text2) : ui::pal::faint));
            if (can)
                hits_.add(id + part, b), tip(id + part, part == 1 ? L"Up: looked in sooner" : L"Down: looked in later");
        }
    }
    if (static_cast<int>(overlays_.size()) > rows) // (more than fit: the wheel scrolls them)
        canvas_.text(std::to_wstring(pivot_scroll_ + 1) + L"\x2013" + std::to_wstring(std::min<int>(pivot_scroll_ + rows, static_cast<int>(overlays_.size()))) +
                         L" of " + std::to_wstring(overlays_.size()),
                     ui::Font::Small, r.right - 64, r.bottom + 3, ui::rgb(ui::pal::faint));
}

// A click on a page's control: true when it changed something to draw
bool Home::press_page(int hit)
{
    if (hit == kLocate) {
        locate();
        return true;
    }
    if (hit == kPad) {
        open(install_.pad);
        return false;
    }
    if (hit == kFfxiFolder) {
        open(install_.ffxi);
        return false;
    }
    if (hit == kDiscord) { // (a server's link: http or https only)
        const Server& s = current();
        std::wstring url = s.retail() ? L"https://discord.gg/vAj5RBHgV" : s.link;
        if (url.find(L"://") == std::wstring::npos)
            url = L"https://" + url;
        if (_wcsnicmp(url.c_str(), L"https://", 8) == 0 || _wcsnicmp(url.c_str(), L"http://", 7) == 0)
            ShellExecuteW(window_, nullptr, url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return false;
    }
    if (hit == kFfxiConfig) {
        open(install_.config);
        return false;
    }
    if (hit == kVsync || hit == kFpsCounter) {
        const bool vsync = hit == kVsync;
        const bool on = vsync ? ini_get(L"graphics", L"vsync", L"0") == L"1" : ini_get(L"client", L"fps.display", L"1") != L"0";
        const std::wstring value = on ? L"0" : L"1";
        ini_set(vsync ? L"graphics" : L"client", vsync ? L"vsync" : L"fps.display", &value);
        return true;
    }
    if (hit >= kRenderer && hit < kRenderer + 4) {
        const std::wstring value = kRenderers[hit - kRenderer].value;
        ini_set(L"graphics", L"renderer", &value);
        return true;
    }
    if (hit == kPivotOn) {
        pivot_on_ = !pivot_on_;
        const std::wstring value = pivot_on_ ? L"1" : L"0";
        ini_set(L"pivot", L"enabled", &value);
        return true;
    }
    if (hit == kPivotRoot) {
        std::wstring root = pick_folder(L"The folder holding Pivot's overlays");
        if (root.empty())
            return false;
        const std::wstring under = dir_ + L"\\";
        if (root.size() > under.size() && _wcsnicmp(root.c_str(), under.c_str(), under.size()) == 0)
            root = root.substr(under.size()); // (VanaCore's own folder: kept relative, as the default)
        ini_set(L"pivot", L"rootfolder", &root);
        load_pivot();
        return true;
    }
    if (hit == kPivotOpen) {
        open(pivot_root_);
        return false;
    }
    if (hit >= kRow && hit < kAccountRow) { // the Pivot's overlays
        const int i = (hit - kRow) / 4, part = (hit - kRow) % 4;
        if (i >= static_cast<int>(overlays_.size()))
            return false;
        if (part == 0) { // on: to the end of the on ones; off: to the top of the off ones
            Overlay o = overlays_[i];
            o.on = !o.on;
            overlays_.erase(overlays_.begin() + i);
            const auto at = std::find_if(overlays_.begin(), overlays_.end(), [](const Overlay& x) { return !x.on; });
            overlays_.insert(at, o);
        } else if (part == 1 && i > 0) {
            std::swap(overlays_[i], overlays_[i - 1]);
        } else if (part == 2 && i + 1 < static_cast<int>(overlays_.size()) && overlays_[i + 1].on) {
            std::swap(overlays_[i], overlays_[i + 1]);
        }
        save_pivot();
        return true;
    }
    return false;
}

} // namespace vcapp
