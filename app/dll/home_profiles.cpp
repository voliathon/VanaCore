// What's wrong (the server's Errors tab) and VanaCore's Logs tab.
#include "home.h"
#include "support.h"

#include <shellapi.h>

#include <algorithm>
#include <cwchar>

namespace vcapp {

namespace {

bool exists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool same(const std::wstring& a, const std::wstring& b)
{
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

// logs\vanacore.log: the Logs tab keeps it first, in a light purple
bool is_main_log(const std::wstring& path)
{
    return same(path, L"logs\\vanacore.log");
}
constexpr std::uint32_t kMainLog = 0xC7B3FF, kMainLogOver = 0xE4DAFF;

} // namespace

// --- what's wrong ------------------------------------------------------------------------------------------------------

std::vector<Home::Error> Home::errors() const
{
    std::vector<Error> out;
    const Server& s = current();
    if (game_.empty() && !updating()) // (while it's being installed here: the glass bar says so)
        out.push_back({L"VanaCore isn't beside the App",
                       L"The App starts VanaCore from its own folder, " + dir_ +
                           L", and VanaCore.exe isn't there. The App installs the latest VanaCore there each time it opens "
                           L"until it can (it needs GitHub); or keep VanaCoreApp.exe in VanaCore's folder (the one with "
                           L"VanaCore.exe, VanaCore.Core.dll and addons)."});
    if (s.own && install_.ffxi.empty())
        out.push_back({s.name + L"'s client isn't there",
                       s.folder + L" has no FINAL FANTASY XI (FFXiMain.dll) any more. Choose its client's folder on the Config tab "
                                  L"again, or use the retail install.",
                       kTab + kConfig, L"Config"});
    else if (s.own && install_.pol.empty())
        out.push_back({L"No PlayOnline beside " + s.name + L"'s client",
                       L"A client's PlayOnlineViewer folder goes beside its FINAL FANTASY XI folder, and there's none beside " + s.folder +
                           L". Choose the client's main folder on the Config tab.",
                       kTab + kConfig, L"Config"});
    else if (install_.ffxi.empty())
        out.push_back({L"FINAL FANTASY XI wasn't found",
                       L"It isn't in the registry (PlayOnline's InstallFolder, US, EU or JP) and no folder's been picked. If it's "
                       L"installed, show VanaCore where: its FINAL FANTASY XI folder, PlayOnlineViewer, or the one they're in.",
                       kLocate, L"Locate\x2026"});
    else if (install_.pol.empty())
        out.push_back({L"PlayOnline wasn't found",
                       L"FINAL FANTASY XI is in " + install_.ffxi +
                           L", but there's no PlayOnline (pol.exe) for it. Show VanaCore its PlayOnlineViewer folder.",
                       kLocate, L"Locate\x2026"});
    if (s.retail() && !s.accounts.empty() && !exists(server_ini(s)) && !same(s.accounts[s.account].file, L"vanacore.ini"))
        out.push_back({L"\x201C" + s.accounts[s.account].user + L"\x201D's settings are missing",
                       s.accounts[s.account].file + L" isn't in VanaCore's folder any more, and VanaCore won't start without it. Pick "
                                                    L"another profile, or delete this one and make a new one.",
                       kTab + kAccounts, L"Profiles"});
    if (!s.retail() && !exists(server_ini(s)))
        out.push_back({s.name + L"'s settings are missing",
                       L"servers\\" + s.id + L"\\vanacore.ini isn't in VanaCore's folder any more, and VanaCore won't start without "
                                             L"it. Save the server on its Config tab to make it again.",
                       kTab + kConfig, L"Config"});
    if (!error_.empty())
        out.push_back({L"VanaCore didn't start", error_, kPlay, L"Try again"});
    return out;
}

void Home::page_errors(const D2D1_RECT_F& r)
{
    float y = r.top + 2;
    for (const Error& e : errors()) {
        const float bw = e.fix == kNone ? 0 : canvas_.button_width(e.fix_label);
        const float room = r.right - r.left - 36 - (bw > 0 ? bw + 16 : 0);
        canvas_.glyph(ui::icon::error, ui::Font::IconBig, r.left + 12, y + 11, ui::rgb(ui::pal::rose));
        canvas_.text(canvas_.fit(e.title, ui::Font::Body, room, false), ui::Font::Body, r.left + 36, y + 10, ui::rgb(ui::pal::white));
        const float h = canvas_.paragraph(e.detail, ui::Font::Small, r.left + 36, y + 22, room, ui::rgb(ui::pal::text2));
        if (e.fix != kNone) {
            const D2D1_RECT_F b = D2D1::RectF(r.right - bw, y + 2, r.right, y + 2 + ui::kButtonH);
            canvas_.button(b, e.fix_label, ui::Button::Accent, t_of(e.fix));
            hits_.add(e.fix, b);
        }
        y += 22 + h + 14;
        if (y > r.bottom - 20)
            break;
    }
}

// --- logs ----------------------------------------------------------------------------------------------------------------

// Every .log, .txt and .csv under logs\ and chatlogs\ (their folders too), newest first, VanaCore's own log at the top
void Home::load_logs()
{
    logs_.clear();
    logs_note_.clear();
    std::vector<std::wstring> folders = {L"logs", L"chatlogs"};
    for (std::size_t f = 0; f < folders.size(); ++f) {
        WIN32_FIND_DATAW found{};
        const HANDLE find = FindFirstFileW((dir_ + L"\\" + folders[f] + L"\\*").c_str(), &found);
        if (find == INVALID_HANDLE_VALUE)
            continue;
        do {
            const std::wstring name = found.cFileName, path = folders[f] + L"\\" + name;
            if (name == L"." || name == L"..")
                continue;
            if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                folders.push_back(path);
                continue;
            }
            const std::size_t dot = name.rfind(L'.');
            const std::wstring ext = dot == std::wstring::npos ? L"" : name.substr(dot);
            if (same(ext, L".log") || same(ext, L".txt") || same(ext, L".csv"))
                logs_.push_back({path, found.ftLastWriteTime, (static_cast<unsigned long long>(found.nFileSizeHigh) << 32) | found.nFileSizeLow});
        } while (FindNextFileW(find, &found));
        FindClose(find);
    }
    std::sort(logs_.begin(), logs_.end(), [](const Log& a, const Log& b) { return CompareFileTime(&a.written, &b.written) > 0; });
    std::stable_partition(logs_.begin(), logs_.end(), [](const Log& log) { return is_main_log(log.path); }); // (VanaCore's own log first)
}

void Home::page_logs(const D2D1_RECT_F& r)
{
    float y = r.top + 8;
    canvas_.text(L"LOGS", ui::Font::Label, r.left, y, ui::rgb(ui::pal::dim));
    const std::wstring folder = L"Open Folder", package = L"Package Support Files";
    const float fw = canvas_.button_width(folder, ui::icon::folder), pw = canvas_.button_width(package, ui::icon::download);
    const D2D1_RECT_F b = D2D1::RectF(r.right - fw, y - ui::kButtonH / 2, r.right, y + ui::kButtonH / 2);
    const D2D1_RECT_F p = D2D1::RectF(b.left - 8 - pw, b.top, b.left - 8, b.bottom);
    const bool noted = !logs_note_.empty();
    canvas_.text(canvas_.fit(noted ? logs_note_ : std::to_wstring(logs_.size()) + L" files, newest first: click one to open it", ui::Font::Small, p.left - 12 - (r.left + 50), false),
                 ui::Font::Small, r.left + 50, y, ui::rgb(!noted ? ui::pal::faint : logs_ok_ ? ui::pal::teal : ui::pal::rose));
    canvas_.button(p, package, ui::Button::Secondary, t_of(kPackage), true, ui::icon::download);
    hits_.add(kPackage, p);
    tip(kPackage, L"Zips the logs, boot scripts and settings (no logins, no chat logs) into support\\support-files.zip, to send to whoever's helping");
    canvas_.button(b, folder, ui::Button::Secondary, t_of(kLogsFolder), true, ui::icon::folder);
    hits_.add(kLogsFolder, b);
    y += 24;
    canvas_.line(r.left, y, r.right, y, ui::rgb(ui::pal::white, 0.08f));
    const float row = 24, top = y + 3;
    const int rows = static_cast<int>((r.bottom - top) / row), count = static_cast<int>(logs_.size());
    if (count == 0) {
        canvas_.text(L"No logs yet: VanaCore writes them in logs\\ as the game runs", ui::Font::Small, r.left, top + row / 2, ui::rgb(ui::pal::dim));
        return;
    }
    logs_scroll_ = std::max(0, std::min(logs_scroll_, count - rows));
    static const wchar_t* const kMonths[] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
    for (int k = 0; k < rows && logs_scroll_ + k < count; ++k) {
        const int i = logs_scroll_ + k;
        const Log& log = logs_[i];
        const float cy = top + k * row + row / 2;
        const bool over = hover_ == kLogRow + i;
        if (over)
            canvas_.fill(r.left - 6, cy - row / 2 + 1, r.right - r.left + 12, row - 2, 4, ui::rgb(ui::pal::white, 0.06f));
        // when (local time), the size, then the file
        SYSTEMTIME utc{}, t{};
        FileTimeToSystemTime(&log.written, &utc);
        SystemTimeToTzSpecificLocalTime(nullptr, &utc, &t);
        wchar_t when[32];
        swprintf_s(when, L"%d %s %02d:%02d", t.wDay, kMonths[(t.wMonth + 11) % 12], t.wHour, t.wMinute);
        const unsigned long long kb = (log.bytes + 1023) / 1024;
        const std::wstring size = kb >= 1024 ? std::to_wstring(kb / 1024) + L"." + std::to_wstring(kb % 1024 * 10 / 1024) + L" MB" : std::to_wstring(kb) + L" KB";
        canvas_.text(when, ui::Font::Small, r.left, cy, ui::rgb(ui::pal::dim));
        canvas_.text(size, ui::Font::Small, r.right - canvas_.text_width(size, ui::Font::Small), cy, ui::rgb(ui::pal::faint));
        canvas_.text(canvas_.fit(log.path, ui::Font::Small, r.right - r.left - 104 - 70, true), ui::Font::Small, r.left + 104, cy,
                     ui::rgb(is_main_log(log.path) ? (over ? kMainLogOver : kMainLog) : over ? ui::pal::white : ui::pal::text2));
        hits_.add(kLogRow + i, D2D1::RectF(r.left - 6, cy - row / 2, r.right + 6, cy + row / 2));
        tip(kLogRow + i, L"Open in Notepad");
    }
    if (count > rows) // where in the list
        scroll_bar(&logs_scroll_, count - rows, static_cast<float>(rows) / count, r.right + 8, top, r.bottom - top);
}

bool Home::press_logs(int hit)
{
    if (hit == kLogsFolder) {
        ShellExecuteW(window_, nullptr, (dir_ + L"\\logs").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    }
    if (hit == kPackage) { // (shown picked in Explorer)
        SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        const std::wstring zip = dir_ + L"\\support\\support-files.zip";
        std::wstring error;
        logs_ok_ = support::package(dir_, settings_files(false), zip, error);
        logs_note_ = logs_ok_ ? L"Made support\\support-files.zip: send it to whoever's helping you on Discord" : error;
        if (logs_ok_)
            ShellExecuteW(window_, nullptr, L"explorer.exe", (L"/select,\"" + zip + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        return true;
    }
    if (hit >= kLogRow && hit < kRail) { // in Notepad
        const int i = hit - kLogRow;
        if (i < static_cast<int>(logs_.size()))
            ShellExecuteW(window_, nullptr, L"notepad.exe", (L"\"" + dir_ + L"\\" + logs_[i].path + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        return true;
    }
    return false;
}

} // namespace vcapp
