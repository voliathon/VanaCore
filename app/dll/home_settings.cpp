// VanaCore's Settings tab (the rail's gear): what's installed (About), then VanaCore's settings (read from vanacore.ini, written to every server's file), a section each (its heading,
// then its rows: switches two a row, the name and the switch at the column's right; a drop-down across). Scrolled by the
// wheel when it's taller than the page.
#include "home.h"

#include <shellapi.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <vector>

#include "version.h"

namespace vcapp {

namespace {

// A row: a section's heading, a switch (on: its key isn't 0; unset: `fallback`), a drop-down (`drop`, home_pages.cpp's
// choices), or the About facts. `needs`: the row (an index in kRows) that must be on for this one to do anything (faded and
// fixed while it's off, as /vana locks it), -1: none
struct Row {
    enum Kind { kHeading, kSwitch, kDropDown, kAbout } kind;
    const wchar_t *section, *key, *fallback, *label, *tip;
    int needs = -1, drop = -1; // (drop: Home's Drop, kAddonFont 6)
};
constexpr Row kRows[] = {
    {Row::kHeading, nullptr, nullptr, nullptr, L"About", nullptr},
    {Row::kAbout, nullptr, nullptr, nullptr, nullptr, nullptr},
    {Row::kHeading, nullptr, nullptr, nullptr, L"Addons", nullptr},
    // /vana's Client > ImGui: read once as the game starts, so it's set here
    {Row::kDropDown, L"client", L"imgui.font", L"", L"Addon windows font", L"The font addons' and plugins' windows use, from the game's next start", -1, 6},
    // as /vana's Client > Developer > Logging has them, and Game Options > Chat's Save chat logs
    {Row::kHeading, nullptr, nullptr, nullptr, L"Logging", nullptr},
    {Row::kSwitch, L"logging", L"enabled", L"1", L"Enable logs", L"Writes logs\\vanacore.log as the game runs"},
    {Row::kSwitch, L"logging", L"crashdumps", L"1", L"Crash dumps", L"A full report and a .dmp file when the game crashes", 5},
    {Row::kSwitch, L"client", L"chatlog", L"0", L"Chat logs", L"Saves the chat to a text file, a new one each day"},
    {Row::kSwitch, L"logging", L"frametimes", L"0", L"Frame times", L"A line every 10 seconds on where the game's frames go", 5},
    {Row::kSwitch, L"logging", L"zoneload", L"0", L"Zone loading", L"Each zone change's timeline in a file of its own", 5},
    {Row::kSwitch, L"logging", L"gpu", L"0", L"GPU crash data", L"DirectX 12: where the graphics card stopped if it crashes (a little slower)", 5},
    // Retail's PlayOnline (src\core\polviewer.cpp), as Windower's Advanced options have them; from PlayOnline's next start
    {Row::kHeading, nullptr, nullptr, nullptr, L"PlayOnline", nullptr},
    {Row::kSwitch, L"client", L"retail.accounts", L"1", L"Up to 20 accounts", L"Retail: PlayOnline's member list takes up to 20 accounts in place of 4"},
    {Row::kSwitch, L"client", L"retail.fastlogin", L"1", L"Fast login", L"Retail: straight to FINAL FANTASY XI once PlayOnline has logged in"},
    {Row::kSwitch, L"client", L"retail.background", L"1", L"Full speed in background", L"Retail: PlayOnline doesn't slow down when its window isn't in front"},
};
constexpr int kRowCount = static_cast<int>(sizeof kRows / sizeof kRows[0]);
// a heading's height, a switch row's, a drop-down's, the About facts' line, after a section, between the two columns
constexpr float kHeading = 30, kLine = 32, kDropLine = 40, kFact = 22, kGap = 14, kColumnGap = 28;
constexpr int kFacts = 4, kFactRows = 2; // (two columns of two)
constexpr std::uint32_t kVersionColour = 0xF3DE9C; // VanaCore's version: the head's light yellow

std::wstring trimmed(const std::wstring& s)
{
    const std::size_t a = s.find_first_not_of(L" \t"), b = s.find_last_not_of(L" \t");
    return a == std::wstring::npos ? std::wstring() : s.substr(a, b - a + 1);
}

std::wstring lower(std::wstring s)
{
    for (wchar_t& c : s)
        c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

} // namespace

// The addon windows' font ([client] imgui.font), as /vana lists it (data.lua's imgui_font_row): Agave, then the font files in
// VanaCore's fonts\imgui\ and fonts\, then the fonts Windows installs for one user and Windows' own (the order gui.cpp looks
// in), by file name; not the icon fonts (fa-*) or Agave's own file. A font the file has that isn't one of them shows too.
std::vector<Home::Choice> Home::font_choices() const
{
    if (fonts_.empty()) {
        fonts_.push_back({L"", L"Agave (default)"});
        std::vector<std::wstring> seen = {L""};
        wchar_t windows[MAX_PATH] = {};
        if (GetWindowsDirectoryW(windows, MAX_PATH) == 0)
            wcscpy_s(windows, L"C:\\Windows");
        wchar_t* local = nullptr;
        std::size_t local_n = 0;
        const std::wstring own = _wdupenv_s(&local, &local_n, L"LOCALAPPDATA") == 0 && local != nullptr ? std::wstring(local) + L"\\Microsoft\\Windows\\Fonts" : L"";
        std::free(local);
        const std::pair<const wchar_t*, std::vector<std::wstring>> groups[] = {
            {L"VanaCore's fonts", {dir_ + L"\\fonts\\imgui", dir_ + L"\\fonts"}},
            {L"Windows fonts", {own, std::wstring(windows) + L"\\Fonts"}},
        };
        for (const auto& [name, folders] : groups) {
            std::vector<std::wstring> names;
            for (const std::wstring& folder : folders) {
                if (folder.empty())
                    continue;
                WIN32_FIND_DATAW found{};
                const HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &found);
                if (find == INVALID_HANDLE_VALUE)
                    continue;
                do {
                    const std::wstring file = found.cFileName, low = lower(file);
                    const std::size_t dot = low.rfind(L'.');
                    const std::wstring ext = dot == std::wstring::npos ? L"" : low.substr(dot);
                    if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 || (ext != L".ttf" && ext != L".otf" && ext != L".ttc") ||
                        low.rfind(L"fa-", 0) == 0 || low == L"agave-regular.ttf" || std::find(seen.begin(), seen.end(), low) != seen.end())
                        continue;
                    seen.push_back(low);
                    names.push_back(file);
                } while (FindNextFileW(find, &found));
                FindClose(find);
            }
            if (names.empty())
                continue;
            std::sort(names.begin(), names.end(), [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; });
            fonts_.push_back({L"", name, false, true});
            for (const std::wstring& file : names)
                fonts_.push_back({file, file});
        }
    }
    std::vector<Choice> out = fonts_;
    const std::wstring now = drop_value(kAddonFont);
    if (std::none_of(out.begin(), out.end(), [&](const Choice& c) { return !c.header && _wcsicmp(c.value.c_str(), now.c_str()) == 0; }))
        out.push_back({now, now});
    return out;
}

void Home::page_settings(const D2D1_RECT_F& r)
{
    static_assert(kAddonFont == 6, "kRows' drop-down rows name Home's Drop by its number");
    const auto on_of = [&](const Row& row) {
        const std::wstring v = trimmed(ini_get(row.section, row.key, row.fallback));
        return (v.empty() ? std::wstring(row.fallback) : v) != L"0";
    };
    // where each row goes, from the top of the content: headings and drop-downs across, switches two a row
    const float col = (r.right - r.left - kColumnGap) / 2;
    std::vector<D2D1_POINT_2F> at(kRowCount);
    float y = 0;
    int column = 0;
    for (int i = 0; i < kRowCount; ++i) {
        const Row& row = kRows[i];
        if (row.kind != Row::kSwitch && column == 1) // (a switch alone on its line: the line's done)
            y += kLine, column = 0;
        if (row.kind == Row::kHeading && i > 0)
            y += kGap;
        at[i] = {r.left + column * (col + kColumnGap), y};
        if (row.kind == Row::kSwitch) {
            if (column == 1)
                y += kLine;
            column ^= 1;
        } else {
            y += row.kind == Row::kHeading ? kHeading : row.kind == Row::kDropDown ? kDropLine : kFact * kFactRows;
        }
    }
    const float content = y + (column == 1 ? kLine : 0), view = r.bottom - r.top;
    settings_scroll_ = std::max(0, std::min(settings_scroll_, static_cast<int>(std::max(0.0f, content - view))));
    const float top = r.top - static_cast<float>(settings_scroll_);
    // drawn in the page only, a little past its padding; a control cut off by its edge can only be pressed where it shows
    const D2D1_RECT_F clip = D2D1::RectF(r.left - 8, r.top - 8, r.right + 8, r.bottom + 8);
    const auto add_hit = [&](int id, const D2D1_RECT_F& rect) {
        const D2D1_RECT_F in = D2D1::RectF(rect.left, std::max(rect.top, clip.top), rect.right, std::min(rect.bottom, clip.bottom));
        if (in.bottom > in.top)
            hits_.add(id, in);
    };
    canvas_.clip(clip);
    for (int i = 0; i < kRowCount; ++i) {
        const Row& row = kRows[i];
        const float x = at[i].x, ry = top + at[i].y;
        if (ry > clip.bottom || ry + kDropLine < clip.top)
            continue;
        const bool can = row.needs < 0 || on_of(kRows[row.needs]);
        const D2D1_COLOR_F name = ui::rgb(can ? ui::pal::text : ui::pal::faint);
        switch (row.kind) {
        case Row::kHeading: {
            std::wstring caps = row.label;
            for (wchar_t& c : caps)
                c = static_cast<wchar_t>(std::towupper(c));
            canvas_.text(caps, ui::Font::Label, x, ry + 10, ui::rgb(ui::pal::dim));
            canvas_.line(x, ry + 22, r.right, ry + 22, ui::rgb(ui::pal::white, 0.08f));
            break;
        }
        case Row::kSwitch: {
            const float cy = ry + kLine / 2;
            const bool over = hover_ == kSetting + i;
            if (over)
                canvas_.fill(x - 6, ry + 2, col + 12, kLine - 4, 4, ui::rgb(ui::pal::white, 0.04f));
            canvas_.text(canvas_.fit(row.label, ui::Font::Body, col - 44, false), ui::Font::Body, x, cy - 1, name);
            canvas_.toggle(x + col - 30, cy, on_of(row), over, can);
            if (can)
                add_hit(kSetting + i, D2D1::RectF(x - 6, ry + 2, x + col + 6, ry + kLine - 2));
            tip(kSetting + i, row.tip);
            break;
        }
        case Row::kDropDown: { // the name in the left column, the field over the right one
            const float cy = ry + kDropLine / 2 - 2, fx = r.left + col + kColumnGap;
            canvas_.text(row.label, ui::Font::Body, x, cy - 1, name);
            std::wstring shown = drop_value(row.drop);
            for (const Choice& c : choices(row.drop))
                if (!c.sep && !c.header && _wcsicmp(c.value.c_str(), shown.c_str()) == 0)
                    shown = c.label;
            draw_field(row.drop, D2D1::RectF(fx, cy - 15, r.right, cy + 15), shown, false);
            add_hit(kDrop + row.drop, D2D1::RectF(fx, cy - 15, r.right, cy + 15));
            tip(kDrop + row.drop, row.tip);
            break;
        }
        case Row::kAbout: { // VanaCore's version, the App's, FINAL FANTASY XI's date and region; GitHub at the right
            const char* const app_version = VCAPP_DLL_VERSION_STR;
            const std::pair<std::wstring, std::wstring> facts[kFacts] = {
                {L"VanaCore", vanacore_.empty() ? L"not found" : L"v" + vanacore_},
                {L"VanaCore App", L"v" + std::wstring(app_version, app_version + std::strlen(app_version))},
                {L"FINAL FANTASY XI", install_.ffxi.empty() ? L"not found" : ffxi_date_.empty() ? L"installed" : L"updated " + ffxi_date_},
                {L"Region", install_.ffxi.empty() ? L"-" : install_.region == L"jp" ? L"Japan" : install_.region == L"eu" ? L"Europe" : L"North America"},
            };
            // two columns, each its names, then its values lined up after the longest name
            float fx = x;
            for (int c = 0; c < kFacts / kFactRows; ++c) {
                float names = 0, values = 0;
                for (int k = 0; k < kFactRows; ++k) {
                    names = std::max(names, canvas_.text_width(facts[c * kFactRows + k].first, ui::Font::Small));
                    values = std::max(values, canvas_.text_width(facts[c * kFactRows + k].second, ui::Font::Small));
                }
                for (int k = 0; k < kFactRows; ++k) {
                    const int f = c * kFactRows + k;
                    const float fy = ry + k * kFact + kFact / 2;
                    canvas_.text(facts[f].first, ui::Font::Small, fx, fy, ui::rgb(ui::pal::dim));
                    canvas_.text(facts[f].second, ui::Font::Small, fx + names + 14, fy, ui::rgb(f == 0 && !vanacore_.empty() ? kVersionColour : ui::pal::text));
                }
                fx += names + 14 + values + 40;
            }
            const std::wstring gh = L"GitHub";
            const float gw = canvas_.button_width(gh, ui::icon::open);
            const D2D1_RECT_F b = D2D1::RectF(r.right - gw, ry + kFact - ui::kButtonH / 2, r.right, ry + kFact + ui::kButtonH / 2);
            canvas_.button(b, gh, ui::Button::Secondary, t_of(kGithub), true, ui::icon::open);
            add_hit(kGithub, b);
            break;
        }
        }
    }
    canvas_.unclip();
    if (content > view) // (taller than the page: where in it)
        canvas_.fill(r.right + 9, r.top + view * settings_scroll_ / content, 2, std::max(12.0f, view * view / content), 1, ui::rgb(ui::pal::white, 0.25f));
}

// A click on a switch: on writes 1, off 0 (crash dumps' Full memory, 2, shows on, and goes to 0); GitHub: VanaCore's page
bool Home::press_settings(int hit)
{
    if (hit == kGithub) {
        ShellExecuteW(window_, nullptr, L"https://github.com/" VCAPP_GITHUB_REPO, nullptr, nullptr, SW_SHOWNORMAL);
        return false;
    }
    if (hit < kSetting || hit >= kSetting + kRowCount || kRows[hit - kSetting].kind != Row::kSwitch)
        return false;
    const Row& row = kRows[hit - kSetting];
    const std::wstring v = trimmed(ini_get(row.section, row.key, row.fallback));
    const std::wstring value = (v.empty() ? std::wstring(row.fallback) : v) != L"0" ? L"0" : L"1";
    ini_set(row.section, row.key, &value);
    return true;
}

} // namespace vcapp
