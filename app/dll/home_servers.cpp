// The home's servers: Retail (PlayOnline as installed, its own login; always first, not one to edit or delete) and the private
// servers the player adds, which VanaCore logs in to itself as XI Loader does (VanaCore.exe --server --user --password, and
// --loginversion for a version picked). Listed in vanacore.ini's [app.servers] as <n>=<host>|<user>|<version>|<password>,
// the password sealed for this Windows user (DPAPI, as hex); the one in use [app] server, its place in the list (0 Retail).
#include "home.h"

#include <wincrypt.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>

#pragma comment(lib, "crypt32.lib")

namespace vcapp {

namespace {

constexpr std::size_t kHostMost = 128, kUserMost = 64, kPasswordMost = 128; // what the form's fields take, at most
constexpr int kServersMost = 99; // (the tab's row ids: kServerRow + row * 4 below kLogsFolder)

bool same(const std::wstring& a, const std::wstring& b)
{
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

std::wstring trimmed(const std::wstring& s)
{
    const std::size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? std::wstring() : s.substr(a, b - a + 1);
}

// The keys of a section of `ini`
std::vector<std::wstring> keys_of(const std::wstring& ini, const wchar_t* section)
{
    std::vector<wchar_t> keys(16384);
    const DWORD n = GetPrivateProfileStringW(section, nullptr, L"", keys.data(), static_cast<DWORD>(keys.size()), ini.c_str());
    std::vector<std::wstring> out;
    for (const wchar_t* key = keys.data(); key < keys.data() + n && *key != 0; key += wcslen(key) + 1)
        out.push_back(key);
    return out;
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

// The XI Loader versions the form offers ("": Auto); VanaCore's login speaks 2.x and 3.x
struct LoginVersion {
    const wchar_t *value, *label;
};
constexpr LoginVersion kVersions[] = {{L"", L"Auto"},        {L"3.0.0", L"3.0.0"}, {L"2.2.0", L"2.2.0"}, {L"2.1.2", L"2.1.2"},
                                      {L"2.1.0", L"2.1.0"}, {L"2.0.1", L"2.0.1"}, {L"2.0.0", L"2.0.0"}};

} // namespace

// --- the servers -------------------------------------------------------------------------------------------------------

void Home::load_servers()
{
    servers_.clear();
    std::vector<std::pair<int, Server>> listed;
    for (const std::wstring& key : keys_of(app_ini_, L"app.servers")) {
        if (!std::iswdigit(key[0]))
            continue;
        const std::wstring value = ini_get(L"app.servers", key.c_str());
        std::wstring parts[4];
        std::size_t from = 0;
        for (int n = 0; n < 4; ++n) { // (host|user|version|sealed: the last takes the rest)
            const std::size_t bar = n == 3 ? std::wstring::npos : value.find(L'|', from);
            parts[n] = value.substr(from, bar == std::wstring::npos ? std::wstring::npos : bar - from);
            from = bar == std::wstring::npos ? value.size() : bar + 1;
        }
        if (!trimmed(parts[0]).empty())
            listed.push_back({_wtoi(key.c_str()), Server{trimmed(parts[0]), parts[1], parts[3], trimmed(parts[2])}});
    }
    std::stable_sort(listed.begin(), listed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [index, s] : listed)
        if (static_cast<int>(servers_.size()) < kServersMost)
            servers_.push_back(s);
    server_ = std::max(0, std::min(_wtoi(ini_get(L"app", L"server", L"0").c_str()), static_cast<int>(servers_.size())));
}

// [app.servers] as the list has it (its keys taken out one by one: the section's notes stay), [app] server the one in use
void Home::save_servers()
{
    for (const std::wstring& key : keys_of(app_ini_, L"app.servers"))
        ini_set(L"app.servers", key.c_str(), nullptr);
    for (std::size_t i = 0; i < servers_.size(); ++i) {
        const Server& s = servers_[i];
        const std::wstring value = s.host + L"|" + s.user + L"|" + s.version + L"|" + s.sealed;
        ini_set(L"app.servers", std::to_wstring(i).c_str(), &value);
    }
    const std::wstring at = std::to_wstring(server_);
    ini_set(L"app", L"server", &at);
}

// The server START uses (0: Retail)
void Home::use_server(int index)
{
    if (index < 0 || index > static_cast<int>(servers_.size()))
        return;
    server_ = index;
    const std::wstring at = std::to_wstring(server_);
    ini_set(L"app", L"server", &at);
}

// What a server's called: Retail, its host, or (another has the same host) the account and the host
std::wstring Home::server_name(int index) const
{
    if (index <= 0 || index > static_cast<int>(servers_.size()))
        return L"Retail";
    const Server& s = servers_[index - 1];
    const bool twice = std::count_if(servers_.begin(), servers_.end(), [&](const Server& o) { return same(o.host, s.host); }) > 1;
    return twice ? s.user + L" @ " + s.host : s.host;
}

void Home::delete_server(int index)
{
    if (index < 0 || index >= static_cast<int>(servers_.size()))
        return;
    const Server& s = servers_[index];
    const std::wstring ask = L"Delete the server \x201C" + s.host + L"\x201D (" + s.user + L")?";
    if (MessageBoxW(window_, ask.c_str(), L"VanaCore", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2) != IDOK)
        return;
    servers_.erase(servers_.begin() + index);
    const int at = index + 1; // (its place in the pick-list)
    server_ = server_ == at ? 0 : server_ > at ? server_ - 1 : server_;
    save_servers();
}

// --- the form ----------------------------------------------------------------------------------------------------------

// The form, for a new server (-1) or servers_[index]: its password opened to type over (empty when it can't be)
void Home::open_form(int index)
{
    editing_ = index < 0 || index >= static_cast<int>(servers_.size()) ? -1 : index;
    form_ = editing_ < 0 ? Server{} : servers_[editing_];
    if (!unseal(form_.sealed, form_password_))
        form_password_.clear();
    field_ = 0;
    drop_ = -1;
    tab_ = kServers;
}

// The form shut: saved (a new one picked for START), or left as it was
void Home::close_form(bool save)
{
    if (save && form_ready()) {
        form_.host = trimmed(form_.host);
        form_.user = trimmed(form_.user);
        form_.sealed = seal(form_password_);
        if (editing_ < 0) {
            servers_.push_back(form_);
            server_ = static_cast<int>(servers_.size());
        } else {
            servers_[editing_] = form_;
        }
        save_servers();
    }
    SecureZeroMemory(form_password_.data(), form_password_.size() * sizeof(wchar_t));
    form_password_.clear();
    form_ = {};
    editing_ = -2;
    field_ = 0;
    drop_ = -1;
}

bool Home::form_ready() const
{
    return !trimmed(form_.host).empty() && !trimmed(form_.user).empty() && !form_password_.empty();
}

// A key while the form's open (WM_KEYDOWN: Enter saves it, Esc shuts it, Tab the next field; WM_CHAR: the letters,
// Backspace, Ctrl+V into the field): true when it was the form's
bool Home::form_key(UINT message, WPARAM wparam)
{
    if (editing_ < -1)
        return false;
    if (message == WM_KEYDOWN) {
        if (wparam == VK_RETURN)
            close_form(true);
        else if (wparam == VK_ESCAPE)
            close_form(false);
        else if (wparam == VK_TAB)
            field_ = (std::max(field_, 0) + ((GetKeyState(VK_SHIFT) & 0x8000) != 0 ? 2 : 1)) % 3;
        else
            return false;
        return true;
    }
    if (field_ < 0)
        return true;
    std::wstring& text = field_ == 0 ? form_.host : field_ == 1 ? form_.user : form_password_;
    const std::size_t most = field_ == 0 ? kHostMost : field_ == 1 ? kUserMost : kPasswordMost;
    const auto add = [&](wchar_t c) { // (the host and the account's name: no bar, the list's separator; the host no spaces)
        if (c >= 32 && c != 127 && text.size() < most && (field_ == 2 || c != L'|') && (field_ != 0 || c != L' '))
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

// START's arguments for the private server picked: its login (the password opened for it), its version when one's picked,
// PlayOnline's region for a JP or EU install. False when its password can't be opened here (error_ says so).
bool Home::server_args(std::wstring& args)
{
    const Server& s = servers_[server_ - 1];
    std::wstring password;
    if (!unseal(s.sealed, password)) {
        error_ = L"The password for " + s.user + L" on " + s.host +
                 L" can't be read here (it was saved by another Windows user or on another PC). Edit the server on the Servers tab and type it again.";
        return false;
    }
    args = L"--server " + quoted(s.host) + L" --user " + quoted(s.user) + L" --password " + quoted(password);
    SecureZeroMemory(password.data(), password.size() * sizeof(wchar_t));
    if (!s.version.empty())
        args += L" --loginversion " + quoted(s.version);
    if (same(install_.region, L"jp"))
        args += L" --lang JP";
    else if (same(install_.region, L"eu"))
        args += L" --lang EU";
    return true;
}

// --- the page ----------------------------------------------------------------------------------------------------------

void Home::page_servers(const D2D1_RECT_F& r)
{
    if (editing_ >= -1) {
        page_server_form(r);
        return;
    }
    float y = r.top + 8;
    canvas_.text(L"SERVERS", ui::Font::Label, r.left, y, ui::rgb(ui::pal::dim));
    canvas_.text(L"Retail or a private server: pick one beside START", ui::Font::Small, r.left + 76, y, ui::rgb(ui::pal::faint));
    const std::wstring add = L"Add Server";
    const bool can_add = static_cast<int>(servers_.size()) < kServersMost;
    const float aw = canvas_.button_width(add, ui::icon::add);
    const D2D1_RECT_F a = D2D1::RectF(r.right - aw, y - ui::kButtonH / 2, r.right, y + ui::kButtonH / 2);
    canvas_.button(a, add, ui::Button::Accent, t_of(kNewServer), can_add, ui::icon::add);
    if (can_add)
        hits_.add(kNewServer, a);
    y += 24;
    canvas_.line(r.left, y, r.right, y, ui::rgb(ui::pal::white, 0.08f));
    const float row = 30, top = y + 4;
    const int rows = static_cast<int>((r.bottom - top) / row), count = static_cast<int>(servers_.size()) + 1;
    server_scroll_ = std::max(0, std::min(server_scroll_, count - rows));
    for (int k = 0; k < rows && server_scroll_ + k < count; ++k) {
        const int i = server_scroll_ + k, id = kServerRow + i * 4;
        const float cy = top + k * row + row / 2;
        const bool picked = i == server_, over = hover_ >= id && hover_ < id + 4;
        if (over || picked)
            canvas_.fill(r.left - 6, cy - row / 2 + 1, r.right - r.left + 12, row - 2, 4, ui::rgb(picked ? ui::pal::accent : ui::pal::white, picked ? 0.1f : 0.04f));
        canvas_.glyph(picked ? ui::icon::check : ui::icon::circle, ui::Font::IconBig, r.left + 10, cy, ui::rgb(picked ? ui::pal::teal : ui::pal::faint));
        const float nx = r.left + 32, buttons = r.right - 60;
        const Server* s = i == 0 ? nullptr : &servers_[i - 1];
        canvas_.text(canvas_.fit(s == nullptr ? L"Retail" : s->host, ui::Font::Body, 220, false), ui::Font::Body, nx, cy - 1,
                     ui::rgb(picked || over ? ui::pal::white : ui::pal::text2));
        const std::wstring detail = s == nullptr ? L"PlayOnline as installed, with its own login"
                                                 : s->user + L"  \x00B7  XI Loader " + (s->version.empty() ? L"Auto" : s->version);
        canvas_.text(canvas_.fit(detail, ui::Font::Small, buttons - 12 - (nx + 232), false), ui::Font::Small, nx + 232, cy, ui::rgb(ui::pal::faint));
        hits_.add(id, D2D1::RectF(r.left - 6, cy - row / 2, s == nullptr ? r.right + 6 : buttons - 4, cy + row / 2));
        if (s == nullptr) // (Retail: nothing to edit or delete)
            continue;
        for (int part = 1; part <= 2; ++part) { // edit, delete
            const D2D1_RECT_F b = D2D1::RectF(buttons + (part - 1) * 30, cy - 12, buttons + (part - 1) * 30 + 26, cy + 12);
            const bool on = hover_ == id + part;
            if (on)
                canvas_.fill(b.left, b.top, 26, 24, 4, ui::rgb(part == 2 ? ui::pal::rose : ui::pal::white, pressed_ == id + part ? 0.22f : 0.12f));
            canvas_.glyph(part == 1 ? ui::icon::edit : ui::icon::trash, ui::Font::Icon, b.left + 13, cy,
                          ui::rgb(on ? (part == 2 ? ui::pal::rose : ui::pal::white) : ui::pal::dim));
            hits_.add(id + part, b);
            tip(id + part, part == 1 ? L"Edit" : L"Delete " + s->host);
        }
    }
    if (count > rows) { // where in the list
        const float h = r.bottom - top;
        canvas_.fill(r.right + 9, top + h * server_scroll_ / count, 2, std::max(12.0f, h * rows / count), 1, ui::rgb(ui::pal::white, 0.25f));
    }
    // (the buttons before the row under them: Hits::at takes the first match)
    std::stable_partition(hits_.list.begin(), hits_.list.end(),
                          [](const auto& h) { return h.first < kServerRow || h.first >= kLogsFolder || (h.first - kServerRow) % 4 != 0; });
}

// A text field of the form: what's typed (a password's as dots; its end showing when it's longer than the field), `hint`
// faint while it's empty, a caret when it's the field being typed in
void Home::draw_text_field(int field, const D2D1_RECT_F& box, const std::wstring& text, const wchar_t* hint, bool secret)
{
    const float w = box.right - box.left, cy = box.top + 15;
    const bool typing = field_ == field, over = hover_ == kFormField + field;
    canvas_.fill(box.left, box.top, w, 30, 4, ui::rgb(over || typing ? ui::pal::hover : ui::pal::well, 0.95f));
    canvas_.outline(box.left, box.top, w, 30, 4, typing ? ui::rgb(ui::pal::accent, 0.8f) : ui::rgb(over ? ui::pal::accent_lo : ui::pal::well_edge));
    const std::wstring shown = canvas_.fit(secret ? std::wstring(text.size(), L'\x2022') : text, ui::Font::Body, w - 24, true);
    if (shown.empty())
        canvas_.text(hint, ui::Font::Body, box.left + 10, cy - 1, ui::rgb(ui::pal::faint));
    else
        canvas_.text(shown, ui::Font::Body, box.left + 10, cy - 1, ui::rgb(ui::pal::white));
    if (typing) {
        const float cx = box.left + 10 + (shown.empty() ? 0 : canvas_.text_width(shown, ui::Font::Body)) + 1;
        canvas_.line(cx, cy - 8, cx, cy + 8, ui::rgb(ui::pal::accent2), 1.5f);
    }
    hits_.add(kFormField + field, box);
}

// The form: Host and Username, Password and the XI Loader version, Cancel and Save at its foot (Save once the first three
// are filled in)
void Home::page_server_form(const D2D1_RECT_F& r)
{
    float y = r.top + 8;
    const std::wstring title = editing_ < 0 ? L"ADD A SERVER" : L"EDIT SERVER";
    canvas_.text(title, ui::Font::Label, r.left, y, ui::rgb(ui::pal::dim));
    canvas_.text(L"VanaCore logs in to it as XI Loader does", ui::Font::Small, r.left + canvas_.text_width(title, ui::Font::Label) + 14, y,
                 ui::rgb(ui::pal::faint));
    y += 24;
    canvas_.line(r.left, y, r.right, y, ui::rgb(ui::pal::white, 0.08f));
    const float gap = 16, w = (r.right - r.left - gap) / 2, x2 = r.left + w + gap;
    float fy = y + 20;
    canvas_.text(L"HOST", ui::Font::Label, r.left, fy, ui::rgb(ui::pal::dim));
    canvas_.text(L"USERNAME", ui::Font::Label, x2, fy, ui::rgb(ui::pal::dim));
    draw_text_field(0, D2D1::RectF(r.left, fy + 12, r.left + w, fy + 42), form_.host, L"play.example.com", false);
    draw_text_field(1, D2D1::RectF(x2, fy + 12, x2 + w, fy + 42), form_.user, L"Your account's name", false);
    fy += 56;
    canvas_.text(L"PASSWORD", ui::Font::Label, r.left, fy, ui::rgb(ui::pal::dim));
    canvas_.text(L"XI LOADER VERSION", ui::Font::Label, x2, fy, ui::rgb(ui::pal::dim));
    draw_text_field(2, D2D1::RectF(r.left, fy + 12, r.left + w, fy + 42), form_password_, L"Kept for this Windows user only", true);
    std::wstring shown = form_.version;
    for (const Choice& c : version_choices())
        if (same(c.value, form_.version))
            shown = c.label;
    draw_field(kLoginVersion, D2D1::RectF(x2, fy + 12, x2 + w, fy + 42), shown);
    tip(kDrop + kLoginVersion, L"Auto: VanaCore's, or the one the server asks for");
    // at the foot: Cancel, then Save
    const float by = r.bottom - ui::kButtonH / 2, h = ui::kButtonH / 2;
    const std::wstring save = L"Save", cancel = L"Cancel";
    const float sw = canvas_.button_width(save, ui::icon::check), cw = canvas_.button_width(cancel);
    const D2D1_RECT_F s = D2D1::RectF(r.right - sw, by - h, r.right, by + h), c = D2D1::RectF(s.left - 8 - cw, by - h, s.left - 8, by + h);
    const bool ready = form_ready();
    canvas_.button(c, cancel, ui::Button::Secondary, t_of(kFormCancel));
    hits_.add(kFormCancel, c);
    canvas_.button(s, save, ui::Button::Accent, t_of(kFormSave), ready, ui::icon::check);
    if (ready)
        hits_.add(kFormSave, s);
}

bool Home::press_servers(int hit)
{
    if (hit == kNewServer) {
        open_form(-1);
        return true;
    }
    if (hit == kFormSave || hit == kFormCancel) {
        close_form(hit == kFormSave);
        return true;
    }
    if (hit >= kFormField && hit < kFormField + 3) {
        field_ = hit - kFormField;
        return true;
    }
    if (hit < kServerRow || hit >= kLogsFolder)
        return false;
    const int i = (hit - kServerRow) / 4, part = (hit - kServerRow) % 4;
    if (part == 0)
        use_server(i);
    else if (part == 1 && i > 0)
        open_form(i - 1);
    else if (part == 2 && i > 0)
        delete_server(i - 1);
    return true;
}

} // namespace vcapp
