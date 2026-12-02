#include "home.h"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <vector>

#pragma comment(lib, "version.lib") // (VanaCore.Core.dll's version: GetFileVersionInfoW)

#include "version.h"
#include "../../src/core/folders_make.h" // (VanaCore's own: the same folders and READMEs it makes at start)

namespace vcapp {

namespace {

// the rail down the left (kRail wide), the head right of it, the tabs and their page under it, the glass bar (kBar tall)
// at the bottom right of the rail
constexpr float kW = 720, kH = 540, kRailW = 68, kHead = 64, kBar = 86, kPlayW = 140, kPlayH = 42;
constexpr float kRailTop = 60, kRailRow = 44, kRailBottom = kH - 54; // the rail's servers, a row each, the gear under them
constexpr std::uint32_t kVersionColour = 0xF3DE9C; // the head's version: a light yellow
constexpr std::uint32_t kNewColour = 0xFFD84A;     // a tab's NEW: a bright yellow
constexpr wchar_t kClass[] = L"VanaCoreApp.Home";
constexpr UINT_PTR kTipTimer = 1;
constexpr UINT kTipDelay = 450; // ms the mouse rests on a control before its tooltip shows
constexpr float kBarW = 6, kBarMin = 20; // a scroll bar's width, its thumb's least height (DIPs)

HMODULE self()
{
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&self), &module);
    return module;
}

std::wstring upper(std::wstring s)
{
    for (wchar_t& c : s)
        c = static_cast<wchar_t>(towupper(c));
    return s;
}

// A name's initials: two words' first letters, else its first two letters
std::wstring initials_of(const std::wstring& name)
{
    std::vector<std::wstring> words;
    std::wstring word;
    for (const wchar_t c : name + L" ") {
        if (iswspace(c)) {
            if (!word.empty())
                words.push_back(word);
            word.clear();
        } else {
            word += c;
        }
    }
    if (words.empty())
        return L"?";
    return upper(words.size() > 1 ? std::wstring{words[0][0], words[1][0]} : words[0].substr(0, 2));
}

} // namespace

std::wstring product_version(const std::wstring& path)
{
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (size == 0)
        return {};
    std::vector<BYTE> info(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, info.data()))
        return {};
    struct Translation {
        WORD language, codepage;
    }* translations = nullptr;
    UINT length = 0;
    if (!VerQueryValueW(info.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &length) ||
        length < sizeof(Translation))
        return {};
    wchar_t key[64];
    swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\ProductVersion", translations[0].language, translations[0].codepage);
    wchar_t* text = nullptr;
    if (!VerQueryValueW(info.data(), key, reinterpret_cast<void**>(&text), &length) || length == 0)
        return {};
    return text;
}

Home::Home(const VanaCoreAppHost& host) : host_(host), dir_(host.dir), app_ini_(dir_ + L"\\vanacore.ini"), ini_(app_ini_)
{
    if (GetFileAttributesW((dir_ + L"\\VanaCore.exe").c_str()) != INVALID_FILE_ATTRIBUTES)
        game_ = dir_ + L"\\VanaCore.exe";
    reload_version();
    if (!game_.empty()) // VanaCore's addon and plugin folders, each with its README, where they aren't there
        vanacore::folders::make(dir_, [](const std::wstring&) {});
    load_servers(); // (the one picked: its file is ini_)
    detect();
    load_pivot();
    if (!errors().empty())
        tab_ = kErrors;
}

void Home::reload_version()
{
    vanacore_ = product_version(dir_ + L"\\VanaCore.Core.dll");
}

bool Home::can_play() const
{
    const Server& s = current();
    const bool settings = GetFileAttributesW(server_ini(s).c_str()) != INVALID_FILE_ATTRIBUTES ||
                          (s.retail() && _wcsicmp(server_ini(s).c_str(), app_ini_.c_str()) == 0); // (no vanacore.ini: VanaCore's defaults, fine)
    return !game_.empty() && !install_.pol.empty() && !s.accounts.empty() && settings;
}

// VanaCore.exe --retail (PlayOnline as installed), or a private server's login (home_servers.cpp), with the server's settings
// file (--ini; none for Retail's vanacore.ini); Windows asks for administrator rights as its manifest says
bool Home::play()
{
    const Server& s = current();
    std::wstring args = L"--retail";
    if (!s.retail() && !server_args(args))
        return false;
    if (!s.retail())
        args += L" --ini \"servers\\" + s.id + L"\\vanacore.ini\"";
    else if (!s.accounts.empty() && _wcsicmp(s.accounts[s.account].file.c_str(), L"vanacore.ini") != 0)
        args += L" --ini \"" + s.accounts[s.account].file + L"\""; // (Retail's profile)
    struct Wipe { // (the password's in it)
        std::wstring& s;
        ~Wipe() { SecureZeroMemory(s.data(), s.size() * sizeof(wchar_t)); }
    } wipe{args};
    SHELLEXECUTEINFOW info{sizeof info};
    info.fMask = SEE_MASK_NOASYNC;
    info.hwnd = window_;
    info.lpFile = game_.c_str();
    info.lpParameters = args.c_str();
    info.lpDirectory = host_.dir;
    info.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&info))
        return true;
    const DWORD error = GetLastError();
    error_ = error == ERROR_CANCELLED ? L"Windows asked for administrator rights and they weren't given. VanaCore needs them to start the game: press START again and choose Yes."
                                     : L"Windows couldn't start " + game_ + L" (error " + std::to_wstring(error) + L"). Check it's there and that nothing (an antivirus) is holding it.";
    return false;
}

void Home::render()
{
    if (!canvas_.begin())
        return;
    hits_.clear();
    tips_.clear();
    bars_.clear();
    canvas_.card(0);
    const D2D1_RECT_F glass = D2D1::RectF(kRailW, kH - kBar, kW, kH);
    canvas_.backdrop(&glass);
    if (tab_ == kErrors && errors().empty())
        tab_ = kOverview;
    draw_rail();
    draw_head();
    // the tabs under the head, their page under them
    draw_tabs(kRailW + 16, kHead);
    draw_page(D2D1::RectF(kRailW + 12, kHead + 36, kW - 12, kH - kBar - 12));
    draw_footer();
    if (menu_)
        draw_menu();
    const bool drops = (view_ == kServerView && tab_ == kGraphics) || (view_ == kAppView && app_tab_ == kAppSettings) ||
                       (view_ == kAddView && add_tab_ == kByHand) || (view_ == kServerView && tab_ == kConfig);
    if (drop_ >= 0 && drops)
        draw_drop();
    else
        drop_ = -1;
    draw_tip();
    canvas_.end();
}

// A server's tile: its icon, else its initials on its colour
void Home::server_tile(const Server& s, const D2D1_RECT_F& r, float radius)
{
    if (!s.icon.empty() && canvas_.image(s.icon, r, radius))
        return;
    const float w = r.right - r.left;
    canvas_.fill(r.left, r.top, w, r.bottom - r.top, radius, ui::rgb(s.colour));
    canvas_.text_centred(s.retail() ? L"R" : initials_of(s.name), w > 44 ? ui::Font::Big : ui::Font::Button, (r.left + r.right) / 2,
                         (r.top + r.bottom) / 2, ui::rgb(s.ink));
}

// The rail: VanaCore's logo, each server (the picked one square-ish with a bar and a ring, the rest round), + to add one, and
// VanaCore's own settings at the foot; the wheel scrolls the servers when there are more than fit
void Home::draw_rail()
{
    canvas_.clip(D2D1::RectF(0, 0, kRailW, kH)); // (a round rectangle cut at the rail's edge: the card's corners kept)
    canvas_.fill(0, 0, kRailW + 20, kH, ui::kRadius, ui::rgb(0x060810, 0.55f));
    canvas_.unclip();
    canvas_.line(kRailW - 0.5f, 0, kRailW - 0.5f, kH, ui::rgb(ui::pal::white, 0.06f));
    const float mx = kRailW / 2;
    canvas_.logo(mx - 17, 12, 34);
    canvas_.line(mx - 15, 54.5f, mx + 15, 54.5f, ui::rgb(ui::pal::white, 0.1f));
    const int count = static_cast<int>(servers_.size()) + 1, rows = static_cast<int>((kRailBottom - kRailTop) / kRailRow);
    rail_scroll_ = std::max(0, std::min(rail_scroll_, count - rows));
    canvas_.clip(D2D1::RectF(0, kRailTop, kRailW, kRailBottom));
    for (int k = 0; k < rows && rail_scroll_ + k < count; ++k) {
        const int i = rail_scroll_ + k;
        const float cy = kRailTop + k * kRailRow + kRailRow / 2;
        const D2D1_RECT_F t = D2D1::RectF(mx - 19, cy - 19, mx + 19, cy + 19);
        if (i == static_cast<int>(servers_.size())) { // +: Add a server
            const bool on = view_ == kAddView, over = hover_ == kRailAdd;
            if (on)
                canvas_.fill(0, cy - 13, 4, 26, 2, ui::rgb(ui::pal::white));
            canvas_.fill(t.left, t.top, 38, 38, 19, ui::rgb(ui::pal::teal, on ? 0.2f : over ? 0.12f : 0.04f));
            canvas_.outline(t.left + 0.5f, t.top + 0.5f, 37, 37, 18.5f, ui::rgb(ui::pal::white, on || over ? 0.4f : 0.22f));
            canvas_.glyph(ui::icon::add, ui::Font::IconBig, mx, cy, ui::rgb(ui::pal::teal));
            hits_.add(kRailAdd, t);
            tip(kRailAdd, L"Add a server");
            continue;
        }
        const Server& s = servers_[i];
        const bool on = view_ == kServerView && i == server_, over = hover_ == kRail + i;
        if (on)
            canvas_.fill(0, cy - 13, 4, 26, 2, ui::rgb(ui::pal::white));
        else if (over)
            canvas_.fill(0, cy - 5, 4, 10, 2, ui::rgb(ui::pal::white, 0.6f));
        server_tile(s, t, on || over ? 11.0f : 19.0f);
        if (on)
            canvas_.outline(t.left - 2, t.top - 2, 42, 42, 13, ui::rgb(0x5FF0FF, 0.85f));
        if (s.own && GetFileAttributesW((s.folder + L"\\FFXiMain.dll").c_str()) == INVALID_FILE_ATTRIBUTES) { // (its game files are gone)
            canvas_.disc(t.right - 2, t.top + 2, 6.5f, ui::rgb(ui::pal::ink));
            canvas_.disc(t.right - 2, t.top + 2, 4.5f, ui::rgb(ui::pal::rose));
        }
        hits_.add(kRail + i, t);
        tip(kRail + i, s.name);
    }
    canvas_.unclip();
    if (count > rows) // where in the list
        scroll_bar(&rail_scroll_, count - rows, static_cast<float>(rows) / count, kRailW - kBarW - 3, kRailTop, kRailBottom - kRailTop);
    // VanaCore's own settings and logs
    const float gy = kH - 32;
    const bool on = view_ == kAppView, over = hover_ == kRailApp;
    const D2D1_RECT_F g = D2D1::RectF(mx - 19, gy - 19, mx + 19, gy + 19);
    if (on)
        canvas_.fill(0, gy - 12, 4, 24, 2, ui::rgb(ui::pal::white));
    if (on || over)
        canvas_.fill(g.left, g.top, 38, 38, 10, ui::rgb(ui::pal::white, on ? 0.12f : 0.07f));
    canvas_.glyph(ui::icon::settings, ui::Font::IconBig, mx, gy, ui::rgb(on || over ? ui::pal::white : ui::pal::dim));
    hits_.add(kRailApp, g);
    tip(kRailApp, L"VanaCore settings and logs");
}

// The head right of the rail: the server's tile, name and line; Add a server's, or VanaCore's own
void Home::draw_head()
{
    const float x = kRailW + 20, right = kW - 14;
    float tx = x;
    std::wstring title, line;
    const Server& s = current();
    if (view_ == kServerView) {
        server_tile(s, D2D1::RectF(x, 15, x + 34, 49), 9);
        tx = x + 46;
    }
    if (view_ == kServerView) {
        title = s.name;
        line = s.retail() ? L"PlayOnline as installed, with its own login"
                          : s.host + L"  \x00B7  XI Loader " + (s.version.empty() ? L"Auto" : s.version) + L"  \x00B7  " +
                                (s.own ? L"its own client" : L"the retail install");
    } else if (view_ == kAddView) {
        title = L"Add a server";
        line = L"From the directory, another launcher\x2019s install, or by hand";
    } else {
        title = L"VanaCore";
    }
    const float room = right - 30 - tx;
    canvas_.text(canvas_.fit(title, ui::Font::Title, room, false), ui::Font::Title, tx, 25, ui::rgb(ui::pal::white));
    if (view_ == kAppView) { // the installed VanaCore's version (light yellow), UP TO DATE, who made it
        float bx = tx;
        const float sy = 46;
        if (!vanacore_.empty()) {
            const std::wstring version = L"v" + vanacore_, dash = L"  -  ";
            canvas_.text(version, ui::Font::Small, bx, sy, ui::rgb(kVersionColour));
            bx += canvas_.text_width(version, ui::Font::Small);
            if (up_to_date()) {
                const std::wstring pill = L"UP TO DATE";
                const float pw = canvas_.text_width(pill, ui::Font::Label) + 16, ph = 18, px = bx + 8;
                canvas_.fill(px, sy - ph / 2, pw, ph, ph / 2, ui::rgb(ui::pal::teal, 0.18f));
                canvas_.outline(px, sy - ph / 2, pw, ph, ph / 2, ui::rgb(ui::pal::teal, 0.6f));
                canvas_.text_centred(pill, ui::Font::Label, px + pw / 2, sy, ui::rgb(ui::pal::teal));
                bx = px + pw - 4;
            }
            canvas_.text(dash, ui::Font::Small, bx, sy, ui::rgb(ui::pal::dim));
            bx += canvas_.text_width(dash, ui::Font::Small);
        }
        canvas_.text(L"by: Vekien & Carver", ui::Font::Small, bx, sy, ui::rgb(ui::pal::text2));
    } else {
        canvas_.text(canvas_.fit(line, ui::Font::Small, room, false), ui::Font::Small, tx, 46, ui::rgb(ui::pal::text2));
    }
    const float cx = right - 8, cy = 22;
    canvas_.close_x(cx, cy, hover_ == kClose);
    hits_.add(kClose, D2D1::RectF(cx - 13, cy - 13, cx + 13, cy + 13));
}

// The glass bar right of the rail: the server's account (Retail's profile) and START side by side in its middle
void Home::draw_footer()
{
    const float mid = kH - kBar / 2, left = kRailW, w = kW - kRailW;
    if (draw_update(left, w, kH, mid)) // (VanaCore being updated: its line and bar in their place, home_update.cpp)
        return;
    const Server& s = current();
    const float gap = 10;
    const std::wstring name = s.accounts.empty() ? L"NO ACCOUNT" : upper(s.accounts[s.account].user);
    const float pw = std::min(220.0f, std::max(150.0f, canvas_.text_width(name, ui::Font::Status) + 64));
    float x = left + (w - pw - gap - kPlayW) / 2;
    const D2D1_RECT_F p = draw_picker(x, pw, mid, name, kAccount, menu_);
    tip(kAccount, s.retail() ? L"Pick a profile" : s.accounts.empty() ? L"Add the account you log in with" : L"Pick an account");
    x = p.right + gap;
    const D2D1_RECT_F play = D2D1::RectF(x, mid - kPlayH / 2, x + kPlayW, mid + kPlayH / 2);
    const bool on = can_play();
    const float t = !on || hover_ != kPlay ? 0.0f : pressed_ == kPlay ? 1.0f : 0.6f;
    canvas_.button(play, L"START", ui::Button::Play, t, on, 0, ui::Font::Play);
    if (on)
        hits_.add(kPlay, play);
}

// The glass bar's account button `w` wide from `left`: dark glass, the account in START's lettering (cut to fit), a caret; its
// list opens above it
D2D1_RECT_F Home::draw_picker(float left, float w, float mid, std::wstring name, int hit, bool open)
{
    name = canvas_.fit(name, ui::Font::Status, w - 64, false);
    const float nw = canvas_.text_width(name, ui::Font::Status);
    const D2D1_RECT_F r = D2D1::RectF(left, mid - kPlayH / 2, left + w, mid + kPlayH / 2);
    const bool lit = hover_ == hit || open;
    for (int i = 5; i >= 1; --i) {
        const float g = static_cast<float>(i);
        canvas_.fill(r.left - g, r.top - g + 3, w + 2 * g, kPlayH + 2 * g, 4 + g, ui::rgb(0x020818, 0.07f));
    }
    canvas_.fill(r.left, r.top, w, kPlayH, 4, ui::rgb(ui::pal::ink, lit ? 0.7f : 0.82f));
    canvas_.outline(r.left, r.top, w, kPlayH, 4, lit ? ui::rgb(0x5FF0FF, 0.8f) : ui::rgb(ui::pal::white, 0.22f));
    canvas_.styled(name, ui::Font::Status, r.left + (w - 24 - nw) / 2 + 4, mid);
    canvas_.glyph(open ? ui::icon::up : ui::icon::down, ui::Font::IconBig, r.right - 20, mid, ui::rgb(lit ? ui::pal::white : ui::pal::text2));
    hits_.add(hit, r);
    return r;
}

// The account pick-list above the account button: the server's accounts (six at most, the one in use ticked), then Manage
// accounts
void Home::draw_menu()
{
    const Server& s = current();
    const float row = 32;
    D2D1_RECT_F button{};
    for (const auto& [id, r] : hits_.list)
        if (id == kAccount)
            button = r;
    const int shown = std::min<int>(static_cast<int>(s.accounts.size()), 6);
    const float w = std::max(button.right - button.left, 220.0f), h = row * (shown + 1) + 10;
    const D2D1_RECT_F m = D2D1::RectF(button.left, button.top - 8 - h, button.left + w, button.top - 8);
    for (int i = 6; i >= 1; --i) {
        const float g = static_cast<float>(i);
        canvas_.fill(m.left - g, m.top - g + 4, w + 2 * g, h + 2 * g, 6 + g, ui::rgb(0x000000, 0.07f));
    }
    canvas_.fill(m.left, m.top, w, h, 6, ui::rgb(0x0B0E18, 0.98f));
    canvas_.outline(m.left, m.top, w, h, 6, ui::rgb(ui::pal::white, 0.14f));
    float y = m.top + 5;
    for (int i = 0; i < shown; ++i, y += row) {
        const bool over = hover_ == kMenu + i, picked = i == s.account;
        if (over)
            canvas_.fill(m.left + 4, y, w - 8, row, 4, ui::rgb(ui::pal::white, 0.08f));
        canvas_.glyph(picked ? ui::icon::check : ui::icon::circle, ui::Font::Icon, m.left + 22, y + row / 2,
                      ui::rgb(picked ? ui::pal::teal : ui::pal::faint));
        canvas_.text(canvas_.fit(s.accounts[i].user, ui::Font::Body, w - 56, false), ui::Font::Body, m.left + 40, y + row / 2 - 1,
                     ui::rgb(picked || over ? ui::pal::white : ui::pal::text2));
        hits_.add(kMenu + i, D2D1::RectF(m.left + 4, y, m.right - 4, y + row));
    }
    canvas_.line(m.left + 10, y + 0.5f, m.right - 10, y + 0.5f, ui::rgb(ui::pal::white, 0.08f));
    const bool over = hover_ == kMenuManage;
    if (over)
        canvas_.fill(m.left + 4, y + 1, w - 8, row - 2, 4, ui::rgb(ui::pal::white, 0.08f));
    canvas_.glyph(ui::icon::settings, ui::Font::Icon, m.left + 22, y + row / 2, ui::rgb(over ? ui::pal::white : ui::pal::text2));
    canvas_.text(s.retail() ? L"Manage profiles\x2026" : L"Manage accounts\x2026", ui::Font::Body, m.left + 40, y + row / 2 - 1,
                 ui::rgb(over ? ui::pal::white : ui::pal::text2));
    hits_.add(kMenuManage, D2D1::RectF(m.left + 4, y, m.right - 4, y + row));
    // (the list's rows first: Hits::at takes the first match, and the list lies over the page)
    std::stable_partition(hits_.list.begin(), hits_.list.end(), [](const auto& h) { return h.first >= kMenu && h.first <= kMenuManage; });
}

// The hovered control's tooltip, once the mouse has rested on it: under it (above when there's no room), its middle on the
// control's, kept on the card; a rail tile's at its right
void Home::draw_tip()
{
    if (!tip_up_ || pressed_ != kNone || hover_ == kNone)
        return;
    const std::wstring* text = nullptr;
    for (const auto& [id, t] : tips_)
        if (id == hover_)
            text = &t;
    D2D1_RECT_F at{};
    bool found = false;
    for (const auto& [id, r] : hits_.list)
        if (id == hover_ && !found)
            at = r, found = true;
    if (text == nullptr || !found)
        return;
    const float w = canvas_.text_width(*text, ui::Font::Small) + 20, h = 24;
    float x = (at.left + at.right) / 2 - w / 2, y = at.bottom + 6;
    if (at.right <= kRailW) // (the rail's: beside it)
        x = at.right + 12, y = (at.top + at.bottom) / 2 - h / 2;
    else if (y + h > kH - 6)
        y = at.top - 6 - h;
    x = std::max(8.0f, std::min(x, kW - 8 - w));
    for (int i = 4; i >= 1; --i) {
        const float g = static_cast<float>(i);
        canvas_.fill(x - g, y - g + 3, w + 2 * g, h + 2 * g, 5 + g, ui::rgb(0x000000, 0.07f));
    }
    canvas_.fill(x, y, w, h, 5, ui::rgb(0x0B0E18, 0.97f));
    canvas_.outline(x, y, w, h, 5, ui::rgb(ui::pal::white, 0.16f));
    canvas_.text(*text, ui::Font::Small, x + 10, y + h / 2, ui::rgb(ui::pal::text));
}

// The tab bar: the server's tabs (Errors, rose, when something's wrong), Add a server's ways, or VanaCore's own; each name in
// a pill, the picked one lit with an accent edge
void Home::draw_tabs(float x, float y)
{
    struct Item {
        int hit;
        std::wstring name;
        bool picked, rose, fresh = false; // (fresh: NEW in yellow, stuck on its corner)
    };
    std::vector<Item> items;
    if (view_ == kServerView) {
        static const wchar_t* const kNames[kTabs] = {L"OVERVIEW", L"UPDATES", L"ACCOUNTS", L"ADDONS", L"PIVOT", L"GRAPHICS", L"CONFIG", L"ERRORS"};
        const std::size_t wrong = errors().size();
        for (int t = 0; t < kTabs; ++t) {
            if ((t == kErrors && wrong == 0) || (t == kConfig && current().retail())) // (Retail's isn't one to change)
                continue;
            const std::wstring name = t == kErrors ? std::wstring(kNames[t]) + L"  " + std::to_wstring(wrong)
                                      : t == kAccounts && current().retail() ? L"PROFILES" // (Retail's: PlayOnline does the login)
                                                                             : kNames[t];
            items.push_back({kTab + t, name, tab_ == t, t == kErrors, t == kUpdates && news_today()});
        }
    } else if (view_ == kAddView) {
        static const wchar_t* const kNames[] = {L"DIRECTORY", L"FROM AN INSTALL", L"BY HAND"};
        for (int t = 0; t < 3; ++t)
            items.push_back({kAddTab + t, kNames[t], add_tab_ == t, false});
    } else {
        static const wchar_t* const kNames[] = {L"SETTINGS", L"LOGS"};
        for (int t = 0; t < kAppTabs; ++t)
            items.push_back({kAppTab + t, kNames[t], app_tab_ == t, false});
    }
    // each tab's name 14 in from its pill's ends, less when they'd run past the card's edge: to 6, then the gaps between them
    // narrower, then the pills
    constexpr float kTabH = 26;
    float names = 0;
    const int n = static_cast<int>(items.size());
    for (const Item& item : items)
        names += canvas_.text_width(item.name, ui::Font::Label);
    const float room = kW - 12 - x;
    float gap = 6, pad = std::min(14.0f, (room - names - gap * (n - 1)) / (2.0f * n));
    if (pad < 6 && n > 1) {
        gap = std::max(2.0f, std::min(6.0f, (room - names - 12.0f * n) / (n - 1)));
        pad = std::max(3.0f, std::min(6.0f, (room - names - gap * (n - 1)) / (2.0f * n)));
    }
    for (const Item& item : items) {
        const std::uint32_t edge = item.rose ? ui::pal::rose : ui::pal::accent;
        const float w = canvas_.text_width(item.name, ui::Font::Label) + pad * 2;
        const bool over = hover_ == item.hit;
        if (item.picked) {
            canvas_.fill(x, y, w, kTabH, kTabH / 2, ui::rgb(edge, 0.22f));
            canvas_.outline(x, y, w, kTabH, kTabH / 2, ui::rgb(edge, 0.7f));
        } else if (over) {
            canvas_.fill(x, y, w, kTabH, kTabH / 2, ui::rgb(item.rose ? ui::pal::rose : ui::pal::white, item.rose ? 0.14f : 0.08f));
        } else if (item.rose) {
            canvas_.fill(x, y, w, kTabH, kTabH / 2, ui::rgb(ui::pal::rose, 0.1f));
        }
        const std::uint32_t colour = item.rose ? (item.picked ? ui::pal::white : ui::pal::rose) : item.picked ? ui::pal::white : over ? ui::pal::text : ui::pal::text2;
        canvas_.text_centred(item.name, ui::Font::Label, x + w / 2, y + kTabH / 2, ui::rgb(colour));
        if (item.fresh) // NEW, small and yellow, stuck on its top right corner (over its edge)
            canvas_.text_centred(L"NEW", ui::Font::Tiny, x + w - 7, y + 2, ui::rgb(kNewColour), 12.0f); // (a smidge askew)
        hits_.add(item.hit, D2D1::RectF(x, y, x + w, y + kTabH));
        x += w + gap;
    }
}

void Home::press(int hit)
{
    if (drop_ >= 0) { // a click anywhere with a drop-down open: it shuts (a pick in its list kept)
        if (hit >= kDropItem)
            pick(hit - kDropItem);
        drop_ = -1;
        render();
        return;
    }
    if (hit >= kDrop && hit < kDrop + kDrops) { // a drop-down opens, the list scrolled to what it has
        drop_ = hit - kDrop;
        const std::vector<Choice> list = choices(drop_);
        const std::wstring now = drop_value(drop_);
        drop_scroll_ = 0;
        for (int i = 0; i < static_cast<int>(list.size()); ++i)
            if (!list[i].sep && !list[i].header && _wcsicmp(list[i].value.c_str(), now.c_str()) == 0)
                drop_scroll_ = std::max(0, i - 3);
        menu_ = false;
        render();
        return;
    }
    if (menu_ && hit != kAccount) { // a click anywhere with the pick-list open: it shuts (and does what it was on)
        menu_ = false;
        if (hit >= kMenu && hit < kMenuManage) {
            use_account(hit - kMenu);
        } else if (hit == kMenuManage) {
            view_ = kServerView;
            tab_ = kAccounts;
        }
        render();
        return;
    }
    if (hit == kClose) {
        if (migration_->running) // (not while addons are being copied: the copy would stop half done)
            return;
        DestroyWindow(window_);
        return;
    }
    if (hit == kPlay) {
        if (!can_play() || updating() || migration_->running)
            return;
        error_.clear();
        if (play()) {
            DestroyWindow(window_);
            return;
        }
        view_ = kServerView;
        tab_ = kErrors;
    } else if (hit == kAccount) {
        if (current().accounts.empty()) { // (none yet: the Accounts tab, its form open)
            view_ = kServerView;
            tab_ = kAccounts;
            account_form_ = -1;
            account_user_.clear();
            account_password_.clear();
            field_ = kFieldUser;
        } else {
            menu_ = !menu_;
        }
    } else if (hit >= kRail && hit < kRail + static_cast<int>(servers_.size())) {
        if (view_ == kAddView) // (a form left: as Cancel)
            close_form(false);
        use_server(hit - kRail);
        view_ = kServerView;
    } else if (hit == kRailAdd) {
        open_add();
    } else if (hit == kRailApp) {
        if (view_ == kAddView)
            close_form(false);
        view_ = kAppView;
        field_ = -1;
        if (app_tab_ == kAppLogs)
            load_logs();
    } else if (hit >= kTab && hit < kTab + kTabs) {
        tab_ = static_cast<Tab>(hit - kTab);
        note_.clear();
        if (tab_ == kConfig) // (the server as it's saved: what was typed and not saved is let go)
            open_config(), field_ = -1;
        if (tab_ == kAddons)
            load_addons();
    } else if (hit >= kAddTab && hit < kAddTab + 3) {
        add_tab_ = hit - kAddTab;
    } else if (hit >= kAppTab && hit < kAppTab + kAppTabs) {
        app_tab_ = hit - kAppTab;
        if (app_tab_ == kAppLogs)
            load_logs();
    } else if (!press_news(hit) && !press_servers(hit) && !press_settings(hit) && !press_bundled(hit) && !press_addons(hit) && !press_logs(hit)) {
        press_page(hit);
    }
    render();
}

LRESULT CALLBACK Home::proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == WM_NCCREATE)
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams));
    auto* home = reinterpret_cast<Home*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (home == nullptr || home->window_ != window)
        return DefWindowProcW(window, message, wparam, lparam);
    return home->handle(message, wparam, lparam);
}

// A scroll bar: a faint track, its thumb lighter under the mouse and while it's dragged. Kept in bars_ for the mouse.
void Home::scroll_bar(int* scroll, int max, float share, float x, float top, float h)
{
    if (max <= 0)
        return;
    const int i = static_cast<int>(bars_.size());
    const float th = std::min(h, std::max(kBarMin, h * share)), ty = top + (h - th) * std::min(*scroll, max) / max;
    const D2D1_RECT_F thumb = D2D1::RectF(x, ty, x + kBarW, ty + th);
    bars_.push_back({scroll, max, D2D1::RectF(x - 4, top, x + kBarW + 4, top + h), thumb, top, h});
    const bool held = dragging_ == scroll, over = hover_ == kScrollBar + i;
    canvas_.fill(x, top, kBarW, h, kBarW / 2, ui::rgb(ui::pal::white, 0.05f));
    canvas_.fill(x, ty, kBarW, th, kBarW / 2, ui::rgb(ui::pal::white, held ? 0.6f : over ? 0.45f : 0.28f));
}

// The scroll bar under `p`, the topmost first; with the account list open none, with a drop-down open only its own
int Home::bar_at(D2D1_POINT_2F p) const
{
    if (menu_)
        return -1;
    for (int i = static_cast<int>(bars_.size()) - 1; i >= 0; --i) {
        const Bar& b = bars_[i];
        if ((drop_ < 0 || b.scroll == &drop_scroll_) && p.x >= b.hit.left && p.x < b.hit.right && p.y >= b.hit.top && p.y < b.hit.bottom)
            return i;
    }
    return -1;
}

// The dragged bar's thumb taken to the mouse (where on it it was held kept): its list scrolled to match
void Home::drag_bar(float y)
{
    for (const Bar& b : bars_) {
        if (b.scroll != dragging_)
            continue;
        const float room = b.h - (b.thumb.bottom - b.thumb.top);
        const float t = room > 0 ? (y - grab_ - b.top) / room : 0;
        *b.scroll = std::max(0, std::min(b.max, static_cast<int>(std::lround(t * b.max))));
        return;
    }
}

// The mouse over the card: hover, press, and a click where it was pressed; a scroll bar's thumb dragged (its track clicked:
// the thumb's middle taken there)
void Home::mouse(UINT message, LPARAM lparam)
{
    const D2D1_POINT_2F p = canvas_.to_card(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
    if (dragging_ != nullptr) {
        if (message == WM_LBUTTONUP) {
            ReleaseCapture();
            dragging_ = nullptr;
        } else if (message == WM_MOUSEMOVE) {
            drag_bar(p.y);
        }
        render();
        return;
    }
    const int bar = bar_at(p);
    if (message == WM_LBUTTONDOWN && bar >= 0) {
        const Bar& b = bars_[bar];
        dragging_ = b.scroll;
        grab_ = p.y >= b.thumb.top && p.y < b.thumb.bottom ? p.y - b.thumb.top : (b.thumb.bottom - b.thumb.top) / 2;
        SetCapture(window_);
        drag_bar(p.y);
        render();
        return;
    }
    const int at = bar >= 0 ? kScrollBar + bar : hits_.at(p, kNone);
    if (message == WM_MOUSEMOVE) {
        if (!tracking_) {
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, window_, 0};
            tracking_ = TrackMouseEvent(&t) != FALSE;
        }
        if (at == hover_)
            return;
        hover_ = at;
        tip_up_ = false; // (its tooltip after the mouse rests on it)
        SetTimer(window_, kTipTimer, kTipDelay, nullptr);
    } else if (message == WM_LBUTTONDOWN) {
        pressed_ = at;
        SetCapture(window_);
    } else {
        ReleaseCapture();
        const int was = pressed_;
        pressed_ = kNone;
        if (at != kNone && at == was) {
            press(at);
            return;
        }
        if (at == kNone && (menu_ || drop_ >= 0)) { // a click on nothing: the lists shut
            menu_ = false;
            drop_ = -1;
        }
    }
    render();
}

// The wheel: over the rail its servers; else an open drop-down's list, or the page's list (or the Settings tab) scrolls
// (clamped when drawn)
void Home::wheel(WPARAM wparam, LPARAM lparam)
{
    POINT p{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    ScreenToClient(window_, &p);
    const D2D1_POINT_2F at = canvas_.to_card(p.x, p.y);
    const int dir = GET_WHEEL_DELTA_WPARAM(wparam) > 0 ? -1 : 1;
    if (at.x < kRailW)
        rail_scroll_ = std::max(0, rail_scroll_ + dir);
    else if (drop_ >= 0)
        drop_scroll_ = std::max(0, drop_scroll_ + dir * 2);
    else if (view_ == kAppView && app_tab_ == kAppSettings)
        settings_scroll_ = std::max(0, settings_scroll_ + dir * 48);
    else if (view_ == kAppView && app_tab_ == kAppLogs)
        logs_scroll_ = std::max(0, std::min(logs_scroll_ + dir * 3, static_cast<int>(logs_.size())));
    else if (view_ == kAddView && add_tab_ == kDirectory)
        dir_scroll_ = std::max(0, dir_scroll_ + dir);
    else if (view_ == kServerView && tab_ == kUpdates)
        news_scroll_ = std::max(0, news_scroll_ + dir * 48);
    else if (view_ == kServerView && tab_ == kPivot)
        pivot_scroll_ = std::max(0, std::min(pivot_scroll_ + dir, static_cast<int>(overlays_.size())));
    else if (view_ == kServerView && tab_ == kAccounts)
        account_scroll_ = std::max(0, account_scroll_ + dir);
    else if (view_ == kServerView && tab_ == kAddons)
        addons_scroll_ = std::max(0, addons_scroll_ + dir * 2);
    else
        return;
    render();
}

LRESULT Home::handle(UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_NCHITTEST: { // the card drags the window anywhere but on its controls
        POINT p{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        ScreenToClient(window_, &p);
        // (with a list open, a click anywhere is the card's: it shuts it)
        const D2D1_POINT_2F at = canvas_.to_card(p.x, p.y);
        return menu_ || drop_ >= 0 || hits_.at(at, kNone) != kNone || bar_at(at) >= 0 ? HTCLIENT : HTCAPTION;
    }
    case WM_CHAR:
        if (form_key(message, wparam))
            render();
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
        mouse(message, lparam);
        return 0;
    case WM_MOUSEWHEEL:
        wheel(wparam, lparam);
        return 0;
    case WM_CAPTURECHANGED: // (the mouse taken away mid-drag: let go)
        if (dragging_ != nullptr && reinterpret_cast<HWND>(lparam) != window_)
            dragging_ = nullptr, render();
        return 0;
    case WM_MOUSELEAVE:
    case WM_NCMOUSEMOVE:
        tracking_ = message == WM_MOUSELEAVE ? false : tracking_;
        if (hover_ != kNone)
            hover_ = kNone, render();
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lparam) == HTCLIENT && hover_ != kNone && (hover_ < kScrollBar || hover_ >= kScrollBar + 50)) { // (a scroll bar: the arrow)
            SetCursor(LoadCursorW(nullptr, hover_ >= kFormField && hover_ < kFormField + kFields ? IDC_IBEAM : IDC_HAND));
            return TRUE;
        }
        break;
    case WM_KEYDOWN:
        if ((menu_ || drop_ >= 0) && wparam == VK_ESCAPE) {
            menu_ = false;
            drop_ = -1;
            render();
        } else if (form_key(message, wparam)) { // (a form takes Enter, Esc and Tab)
            render();
        } else if (wparam == VK_RETURN) {
            press(kPlay);
        } else if (wparam == VK_ESCAPE) {
            press(kClose);
        }
        return 0;
    case WM_TIMER:
        if (wparam == kTipTimer) {
            KillTimer(window_, kTipTimer);
            tip_up_ = hover_ != kNone;
            if (tip_up_)
                render();
            return 0;
        }
        break;
    case ui::kRedraw:
        updated(); // (VanaCore just updated: the head's version)
        render();
        return 0;
    case WM_DPICHANGED:
        canvas_.dpi_changed(HIWORD(wparam));
        render();
        return 0;
    case WM_CLOSE:
        if (!migration_->running)
            DestroyWindow(window_);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(window_, message, wparam, lparam);
}

int Home::run()
{
    if (!canvas_.start(self())) { // no Direct2D: asked plainly
        host_.splash_close();
        if (game_.empty()) {
            MessageBoxW(nullptr, L"VanaCore.exe isn't in this app's folder.", L"VanaCore", MB_OK | MB_ICONERROR);
            return 1;
        }
        return MessageBoxW(nullptr, L"Play FINAL FANTASY XI with VanaCore?", L"VanaCore", MB_OKCANCEL | MB_ICONQUESTION) == IDOK && play() ? 0 : 1;
    }
    WNDCLASSEXW wc{sizeof wc};
    wc.lpfnWndProc = &Home::proc;
    wc.hInstance = self();
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = host_.icon_big;
    wc.hIconSm = host_.icon_small;
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    POINT cursor{};
    GetCursorPos(&cursor); // made on the mouse's screen, so it has that screen's DPI from the start
    HWND window = CreateWindowExW(WS_EX_LAYERED | WS_EX_APPWINDOW, kClass, L"VanaCore", WS_POPUP | WS_SYSMENU | WS_MINIMIZEBOX, cursor.x,
                                  cursor.y, 1, 1, nullptr, nullptr, self(), this);
    if (window == nullptr) {
        host_.splash_close();
        return 1;
    }
    window_ = window;
    canvas_.attach(window, kW, kH);
    check_update(); // (before the first frame: a VanaCore being installed here isn't shown as missing first)
    fetch_news();   // (the Updates tab's notes, and NEW on it)
    render();
    ShowWindow(window, SW_SHOW);
    // over every other window (where the splash was), as the .vcaddon card comes up, without staying on top of them after:
    // Windows may refuse the foreground to a window that's a different thread's than the splash (seen 2026-11-25)
    SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetWindowPos(window, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    SetForegroundWindow(window);
    host_.splash_close(); // the app's up: the splash goes
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}

} // namespace vcapp
