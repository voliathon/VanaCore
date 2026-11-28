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

// the head at the top, the tabs and their page under it, the glass bar (kBar tall) the card's width at the bottom
constexpr float kW = 640, kH = 480, kPad = 26, kLogo = 56, kBar = 86, kPlayW = 140, kPlayH = 42;
constexpr std::uint32_t kVersionColour = 0xF3DE9C; // the head's version: a light yellow
constexpr wchar_t kClass[] = L"VanaCoreApp.Home";
constexpr UINT_PTR kTipTimer = 1;
constexpr UINT kTipDelay = 450; // ms the mouse rests on a control before its tooltip shows

HMODULE self()
{
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&self), &module);
    return module;
}

// `path`'s ProductVersion (its version resource's string), "" when it has none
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

} // namespace

Home::Home(const VanaCoreAppHost& host) : host_(host), dir_(host.dir), app_ini_(dir_ + L"\\vanacore.ini"), ini_(app_ini_)
{
    if (GetFileAttributesW((dir_ + L"\\VanaCore.exe").c_str()) != INVALID_FILE_ATTRIBUTES)
        game_ = dir_ + L"\\VanaCore.exe";
    reload_version();
    if (!game_.empty()) // VanaCore's addon and plugin folders, each with its README, where they aren't there
        vanacore::folders::make(dir_, [](const std::wstring&) {});
    load_profiles(); // (its file: ini_)
    load_servers();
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
    return !game_.empty() && !install_.pol.empty() &&
           (_wcsicmp(profiles_[profile_].file.c_str(), L"vanacore.ini") == 0 || GetFileAttributesW(ini_.c_str()) != INVALID_FILE_ATTRIBUTES);
}

// VanaCore.exe --retail (PlayOnline as installed), or a private server's login (home_servers.cpp), with the profile's settings
// file (--ini; none for vanacore.ini); Windows asks for administrator rights as its manifest says
bool Home::play()
{
    const std::wstring& file = profiles_[profile_].file;
    std::wstring args = L"--retail";
    if (server_ > 0 && !server_args(args))
        return false;
    if (_wcsicmp(file.c_str(), L"vanacore.ini") != 0)
        args += L" --ini \"" + file + L"\"";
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
    error_ = error == ERROR_CANCELLED ? L"Windows asked for administrator rights and they weren't given. VanaCore needs them to start PlayOnline: press START again and choose Yes."
                                     : L"Windows couldn't start " + game_ + L" (error " + std::to_wstring(error) + L"). Check it's there and that nothing (an antivirus) is holding it.";
    return false;
}

void Home::render()
{
    if (!canvas_.begin())
        return;
    hits_.clear();
    tips_.clear();
    canvas_.card(0);
    const D2D1_RECT_F glass = D2D1::RectF(0, kH - kBar, kW, kH);
    canvas_.backdrop(&glass);
    const float x = kPad, right = kW - kPad;
    // the head: the logo, the name, and under it the installed VanaCore's version (light yellow) and who made it
    canvas_.logo(x - 4, kPad + 25 - kLogo / 2, kLogo);
    const float tx = x - 4 + kLogo + 14, sy = kPad + 37;
    canvas_.text(L"VanaCore", ui::Font::Title, tx, kPad + 13, ui::rgb(ui::pal::white));
    float bx = tx;
    if (!vanacore_.empty()) {
        const std::wstring version = L"v" + vanacore_, dash = L"  -  ";
        canvas_.text(version, ui::Font::Small, bx, sy, ui::rgb(kVersionColour));
        bx += canvas_.text_width(version, ui::Font::Small);
        if (up_to_date()) { // (home_update.cpp found nothing newer, or just updated it): a green pill beside the version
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
    const float cx = right - 4, cy = kPad + 12;
    canvas_.close_x(cx, cy, hover_ == kClose);
    hits_.add(kClose, D2D1::RectF(cx - 13, cy - 13, cx + 13, cy + 13));
    // the tabs under the logo, their page under them
    if (tab_ == kErrors && errors().empty())
        tab_ = kFfxi;
    draw_tabs(x - 4, kPad + kLogo + 16);
    draw_page(D2D1::RectF(x - 8, kPad + kLogo + 50, right + 8, kH - kBar - 14));
    draw_footer();
    if (menu_ || server_menu_)
        draw_menu();
    if (drop_ >= 0 && (tab_ == kGraphics || tab_ == kSettings || (tab_ == kServers && editing_ >= -1)))
        draw_drop();
    else
        drop_ = -1;
    draw_tip();
    canvas_.end();
}

// The glass bar: the profile, the server and START side by side in its middle
void Home::draw_footer()
{
    const float mid = kH - kBar / 2;
    if (draw_update(kW, kH, mid)) // (VanaCore being updated: its line and bar in their place, home_update.cpp)
        return;
    auto upper = [](std::wstring s) {
        for (wchar_t& c : s)
            c = static_cast<wchar_t>(towupper(c));
        return s;
    };
    const std::wstring profile = upper(profiles_[profile_].name), server = upper(server_name(server_));
    auto width_of = [&](const std::wstring& name) { return std::min(210.0f, std::max(130.0f, canvas_.text_width(name, ui::Font::Status) + 64)); };
    const float pw = width_of(profile), sw = width_of(server), gap = 10;
    const float left = (kW - pw - sw - gap * 2 - kPlayW) / 2;
    const D2D1_RECT_F p = draw_picker(left, pw, mid, profile, kProfile, menu_);
    tip(kProfile, L"Pick a profile");
    const D2D1_RECT_F s = draw_picker(p.right + gap, sw, mid, server, kServer, server_menu_);
    tip(kServer, L"Pick a server");
    const D2D1_RECT_F play = D2D1::RectF(s.right + gap, mid - kPlayH / 2, s.right + gap + kPlayW, mid + kPlayH / 2);
    const bool on = can_play();
    const float t = !on || hover_ != kPlay ? 0.0f : pressed_ == kPlay ? 1.0f : 0.6f;
    canvas_.button(play, L"START", ui::Button::Play, t, on, 0, ui::Font::Play);
    if (on)
        hits_.add(kPlay, play);
}

// A footer pick-list's button `w` wide from `left`: dark glass, its choice in START's lettering (cut to fit), a caret; its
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

// The open pick-list: the profiles, or Retail and the servers (each with its account, dimmer)
void Home::draw_menu()
{
    std::vector<std::wstring> names, details;
    if (menu_) {
        for (const Profile& p : profiles_)
            names.push_back(p.name);
        draw_list(kProfile, names, details, profile_, kMenu, kMenuManage, L"Manage profiles\x2026");
    } else if (server_menu_) {
        for (int i = 0; i <= static_cast<int>(servers_.size()); ++i) {
            names.push_back(i == 0 ? L"Retail" : servers_[i - 1].host);
            details.push_back(i == 0 ? L"PlayOnline" : servers_[i - 1].user);
        }
        draw_list(kServer, names, details, server_, kServerMenu, kServerManage, L"Manage servers\x2026");
    }
}

// A pick-list above the footer's button `anchor`: six of `names` at most (the one in use ticked; `details` dim at the right,
// when there are any), then `manage_label`; their hits from `first`, `manage` the last row's
void Home::draw_list(int anchor, const std::vector<std::wstring>& names, const std::vector<std::wstring>& details, int picked, int first,
                     int manage, const wchar_t* manage_label)
{
    const float row = 32;
    D2D1_RECT_F button{};
    for (const auto& [id, r] : hits_.list)
        if (id == anchor)
            button = r;
    const int shown = std::min<int>(static_cast<int>(names.size()), 6);
    const float w = std::max(button.right - button.left, details.empty() ? 220.0f : 260.0f), h = row * (shown + 1) + 10;
    const float left = std::min(button.left, kW - 8 - w);
    const D2D1_RECT_F m = D2D1::RectF(left, button.top - 8 - h, left + w, button.top - 8);
    for (int i = 6; i >= 1; --i) {
        const float g = static_cast<float>(i);
        canvas_.fill(m.left - g, m.top - g + 4, w + 2 * g, h + 2 * g, 6 + g, ui::rgb(0x000000, 0.07f));
    }
    canvas_.fill(m.left, m.top, w, h, 6, ui::rgb(0x0B0E18, 0.98f));
    canvas_.outline(m.left, m.top, w, h, 6, ui::rgb(ui::pal::white, 0.14f));
    float y = m.top + 5;
    for (int i = 0; i < shown; ++i, y += row) {
        const bool over = hover_ == first + i, on = i == picked;
        if (over)
            canvas_.fill(m.left + 4, y, w - 8, row, 4, ui::rgb(ui::pal::white, 0.08f));
        canvas_.glyph(on ? ui::icon::check : ui::icon::circle, ui::Font::Icon, m.left + 22, y + row / 2, ui::rgb(on ? ui::pal::teal : ui::pal::faint));
        float room = w - 56;
        if (i < static_cast<int>(details.size()) && !details[i].empty()) {
            const std::wstring d = canvas_.fit(details[i], ui::Font::Small, 90, false);
            const float dw = canvas_.text_width(d, ui::Font::Small);
            canvas_.text(d, ui::Font::Small, m.right - 14 - dw, y + row / 2, ui::rgb(ui::pal::faint));
            room -= dw + 10;
        }
        canvas_.text(canvas_.fit(names[i], ui::Font::Body, room, false), ui::Font::Body, m.left + 40, y + row / 2 - 1,
                     ui::rgb(on || over ? ui::pal::white : ui::pal::text2));
        hits_.add(first + i, D2D1::RectF(m.left + 4, y, m.right - 4, y + row));
    }
    canvas_.line(m.left + 10, y + 0.5f, m.right - 10, y + 0.5f, ui::rgb(ui::pal::white, 0.08f));
    const bool over = hover_ == manage;
    if (over)
        canvas_.fill(m.left + 4, y + 1, w - 8, row - 2, 4, ui::rgb(ui::pal::white, 0.08f));
    canvas_.glyph(ui::icon::settings, ui::Font::Icon, m.left + 22, y + row / 2, ui::rgb(over ? ui::pal::white : ui::pal::text2));
    canvas_.text(manage_label, ui::Font::Body, m.left + 40, y + row / 2 - 1, ui::rgb(over ? ui::pal::white : ui::pal::text2));
    hits_.add(manage, D2D1::RectF(m.left + 4, y, m.right - 4, y + row));
    // (the list's rows first: Hits::at takes the first match, and the list lies over the page)
    std::stable_partition(hits_.list.begin(), hits_.list.end(), [&](const auto& h) { return h.first >= first && h.first <= manage; });
}

// The hovered control's tooltip, once the mouse has rested on it: under it (above when there's no room), its middle on the
// control's, kept on the card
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
    if (y + h > kH - 6)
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

// The tab bar: each tab's name in a pill, the picked one lit with an accent edge; Errors (when something's wrong) in rose
void Home::draw_tabs(float x, float y)
{
    static const wchar_t* const kNames[kTabs] = {L"FFXI", L"GRAPHICS", L"PROFILES", L"SERVERS", L"PIVOT", L"ADDONS", L"LOGS", L"SETTINGS", L"ERRORS"};
    constexpr float kTabH = 26, kGap = 6;
    const std::size_t wrong = errors().size();
    auto name_of = [&](int i) { return i == kErrors ? std::wstring(kNames[i]) + L"  " + std::to_wstring(wrong) : std::wstring(kNames[i]); };
    // each tab's name 14 in from its edges, less when they'd run past the card's edge (Errors showing): to 6, then the gaps
    // between them narrower, then the pills
    float names = 0;
    int shown = 0;
    for (int i = 0; i < kTabs; ++i)
        if (i != kErrors || wrong != 0)
            names += canvas_.text_width(name_of(i), ui::Font::Label), ++shown;
    const float room = kW - kPad + 4 - x;
    float gap = kGap, pad = std::min(14.0f, (room - names - gap * (shown - 1)) / (2.0f * shown));
    if (pad < 6) {
        gap = std::max(2.0f, std::min(kGap, (room - names - 12.0f * shown) / (shown - 1)));
        pad = std::max(3.0f, std::min(6.0f, (room - names - gap * (shown - 1)) / (2.0f * shown)));
    }
    for (int i = 0; i < kTabs; ++i) {
        if (i == kErrors && wrong == 0)
            continue;
        const std::wstring name = name_of(i);
        const std::uint32_t edge = i == kErrors ? ui::pal::rose : ui::pal::accent;
        const float w = canvas_.text_width(name, ui::Font::Label) + pad * 2;
        const bool picked = tab_ == i, over = hover_ == kTab + i;
        if (picked) {
            canvas_.fill(x, y, w, kTabH, kTabH / 2, ui::rgb(edge, 0.22f));
            canvas_.outline(x, y, w, kTabH, kTabH / 2, ui::rgb(edge, 0.7f));
        } else if (over) {
            canvas_.fill(x, y, w, kTabH, kTabH / 2, ui::rgb(i == kErrors ? ui::pal::rose : ui::pal::white, i == kErrors ? 0.14f : 0.08f));
        } else if (i == kErrors) {
            canvas_.fill(x, y, w, kTabH, kTabH / 2, ui::rgb(ui::pal::rose, 0.1f));
        }
        const std::uint32_t colour = i == kErrors ? (picked ? ui::pal::white : ui::pal::rose) : picked ? ui::pal::white : over ? ui::pal::text : ui::pal::text2;
        canvas_.text_centred(name, ui::Font::Label, x + w / 2, y + kTabH / 2, ui::rgb(colour));
        hits_.add(kTab + i, D2D1::RectF(x, y, x + w, y + kTabH));
        x += w + gap;
    }
}

void Home::press(int hit)
{
    if (renaming_ >= 0 && hit != kProfileRow + renaming_ * 8 + 3) // (3: the name's box itself)
        end_rename(true);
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
        menu_ = server_menu_ = false;
        render();
        return;
    }
    if ((menu_ && hit != kProfile) || (server_menu_ && hit != kServer)) { // a click anywhere with a pick-list open: it shuts (and does what it was on)
        menu_ = server_menu_ = false;
        if (hit >= kMenu && hit < kMenuManage)
            use_profile(hit - kMenu);
        else if (hit == kMenuManage)
            tab_ = kProfiles;
        else if (hit >= kServerMenu && hit < kServerManage)
            use_server(hit - kServerMenu);
        else if (hit == kServerManage)
            tab_ = kServers;
        else if (hit == kProfile || hit == kServer) // (the other one's button: its list opens)
            (hit == kProfile ? menu_ : server_menu_) = true;
        render();
        return;
    }
    if (hit == kClose) {
        if (migration_->running) // (not while addons are being copied: the copy would stop half done)
            return;
        DestroyWindow(window_);
    } else if (hit == kProfile || hit == kServer) {
        (hit == kProfile ? menu_ : server_menu_) ^= true;
        render();
    } else if (hit == kPlay) {
        if (!can_play() || updating() || migration_->running)
            return;
        error_.clear();
        if (play()) {
            DestroyWindow(window_);
            return;
        }
        tab_ = kErrors;
        render();
    } else if (hit >= kTab && hit < kTab + kTabs) {
        tab_ = static_cast<Tab>(hit - kTab);
        if (tab_ == kLogs)
            load_logs();
        if (tab_ == kAddons)
            count_addons();
        render();
    } else if (press_servers(hit) || press_settings(hit) || press_addons(hit) || press_profiles(hit) || press_page(hit)) {
        render();
    } else {
        render();
    }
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

// The mouse over the card: hover, press, and a click where it was pressed
void Home::mouse(UINT message, LPARAM lparam)
{
    const int at = hits_.at(canvas_.to_card(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)), kNone);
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
        if (at == kNone && (menu_ || server_menu_ || drop_ >= 0 || renaming_ >= 0)) { // a click on nothing: the lists shut, a name being typed is kept
            menu_ = server_menu_ = false;
            drop_ = -1;
            if (renaming_ >= 0)
                end_rename(true);
        }
    }
    render();
}

LRESULT Home::handle(UINT message, WPARAM wparam, LPARAM lparam)
{
    switch (message) {
    case WM_NCHITTEST: { // the card drags the window anywhere but on its controls
        POINT p{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        ScreenToClient(window_, &p);
        // (with the pick-list open or a name being typed, a click anywhere is the card's: it shuts them)
        return menu_ || server_menu_ || drop_ >= 0 || renaming_ >= 0 || hits_.at(canvas_.to_card(p.x, p.y), kNone) != kNone ? HTCLIENT : HTCAPTION;
    }
    case WM_CHAR:
        if (rename_key(message, wparam) || form_key(message, wparam))
            render();
        return 0;
    case WM_MOUSEMOVE:
    case WM_LBUTTONDOWN:
    case WM_LBUTTONUP:
        mouse(message, lparam);
        return 0;
    case WM_MOUSEWHEEL: // an open drop-down's list, the Pivot, Profiles and Logs lists and the Settings tab scroll (clamped when drawn)
        if (drop_ >= 0) {
            drop_scroll_ = std::max(0, drop_scroll_ + (GET_WHEEL_DELTA_WPARAM(wparam) > 0 ? -2 : 2));
            render();
        } else if (tab_ == kSettings) {
            settings_scroll_ = std::max(0, settings_scroll_ + (GET_WHEEL_DELTA_WPARAM(wparam) > 0 ? -48 : 48));
            render();
        } else if (tab_ == kPivot || tab_ == kProfiles || tab_ == kLogs || (tab_ == kServers && editing_ < -1)) {
            int& scroll = tab_ == kPivot ? pivot_scroll_ : tab_ == kLogs ? logs_scroll_ : tab_ == kServers ? server_scroll_ : profile_scroll_;
            const int before = scroll,
                      most = static_cast<int>(tab_ == kPivot ? overlays_.size() : tab_ == kLogs ? logs_.size() : tab_ == kServers ? servers_.size() + 1 : profiles_.size());
            const int step = tab_ == kLogs ? 3 : 1;
            scroll = std::max(0, std::min(scroll + (GET_WHEEL_DELTA_WPARAM(wparam) > 0 ? -step : step), most));
            if (scroll != before)
                render();
        }
        return 0;
    case WM_MOUSELEAVE:
    case WM_NCMOUSEMOVE:
        tracking_ = message == WM_MOUSELEAVE ? false : tracking_;
        if (hover_ != kNone)
            hover_ = kNone, render();
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(lparam) == HTCLIENT && hover_ != kNone) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_KEYDOWN:
        if (rename_key(message, wparam)) { // (a name being typed takes Enter and Esc)
            render();
        } else if ((menu_ || server_menu_ || drop_ >= 0) && wparam == VK_ESCAPE) {
            menu_ = server_menu_ = false;
            drop_ = -1;
            render();
        } else if (form_key(message, wparam)) { // (the server form takes Enter, Esc and Tab)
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