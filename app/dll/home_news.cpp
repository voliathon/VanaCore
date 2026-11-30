// The Updates tab: the newest VanaCore and VanaCore App releases' notes, from GitHub's releases (asked as the app opens, on a
// thread; NEW on the tab while the newest is today's). VanaCore's are its patch notes (### New / Changed / Fixed, - **Label:** text); the App's are its commits.
#include "home.h"

#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <thread>

#include "net.h"
#include "version.h"

namespace vcapp {

namespace {

constexpr wchar_t kReleases[] = L"https://api.github.com/repos/" VCAPP_GITHUB_REPO L"/releases?per_page=30";
constexpr wchar_t kReleasesPage[] = L"https://github.com/" VCAPP_GITHUB_REPO L"/releases";
constexpr std::size_t kMost = 4u << 20;
constexpr int kVanaCore = 4, kApp = 4; // how many of each the tab shows: the latest

void append_utf8(std::string& out, unsigned code)
{
    if (code < 0x80)
        out += static_cast<char>(code);
    else if (code < 0x800)
        out += {static_cast<char>(0xC0 | (code >> 6)), static_cast<char>(0x80 | (code & 0x3F))};
    else if (code < 0x10000)
        out += {static_cast<char>(0xE0 | (code >> 12)), static_cast<char>(0x80 | ((code >> 6) & 0x3F)), static_cast<char>(0x80 | (code & 0x3F))};
    else
        out += {static_cast<char>(0xF0 | (code >> 18)), static_cast<char>(0x80 | ((code >> 12) & 0x3F)), static_cast<char>(0x80 | ((code >> 6) & 0x3F)),
                static_cast<char>(0x80 | (code & 0x3F))};
}

// The JSON string value after `"key":` between `from` and `to` (UTF-8, its escapes undone), "" when there's none (or null)
std::string json_value(const std::string& body, const char* key, std::size_t from, std::size_t to)
{
    const std::string quoted = std::string("\"") + key + "\"";
    std::size_t at = body.find(quoted, from);
    if (at == std::string::npos || at >= to)
        return {};
    at = body.find_first_not_of(" \t\r\n:", at + quoted.size());
    if (at == std::string::npos || body[at] != '"')
        return {};
    std::string out;
    for (++at; at < body.size() && body[at] != '"'; ++at) {
        if (body[at] != '\\' || at + 1 >= body.size()) {
            out += body[at];
            continue;
        }
        const char e = body[++at];
        if (e == 'n')
            out += '\n';
        else if (e == 't')
            out += '\t';
        else if (e == 'u' && at + 4 < body.size()) {
            unsigned code = static_cast<unsigned>(std::strtoul(body.substr(at + 1, 4).c_str(), nullptr, 16));
            at += 4;
            if (code >= 0xD800 && code < 0xDC00 && at + 6 < body.size() && body[at + 1] == '\\' && body[at + 2] == 'u') { // (a pair)
                const unsigned low = static_cast<unsigned>(std::strtoul(body.substr(at + 3, 4).c_str(), nullptr, 16));
                code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                at += 6;
            }
            append_utf8(out, code);
        } else if (e != 'r') {
            out += e;
        }
    }
    return out;
}

std::wstring trimmed(const std::wstring& s)
{
    const std::size_t a = s.find_first_not_of(L" \t\r"), b = s.find_last_not_of(L" \t\r");
    return a == std::wstring::npos ? std::wstring() : s.substr(a, b - a + 1);
}

// Markdown's ** and ` taken out
std::wstring plain(std::wstring s)
{
    for (std::size_t at; (at = s.find(L"**")) != std::wstring::npos;)
        s.erase(at, 2);
    s.erase(std::remove(s.begin(), s.end(), L'`'), s.end());
    return trimmed(s);
}

// "2026-11-29T09:07:28Z" (UTC) as this PC's time; all 0 when it isn't one
SYSTEMTIME local_of(const std::string& iso)
{
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    SYSTEMTIME utc{}, local{};
    if (sscanf_s(iso.c_str(), "%d-%d-%dT%d:%d:%dZ", &y, &mo, &d, &h, &mi, &s) < 5 || mo < 1 || mo > 12)
        return local;
    utc.wYear = static_cast<WORD>(y), utc.wMonth = static_cast<WORD>(mo), utc.wDay = static_cast<WORD>(d);
    utc.wHour = static_cast<WORD>(h), utc.wMinute = static_cast<WORD>(mi), utc.wSecond = static_cast<WORD>(s);
    return SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local) ? local : utc;
}

// "29 Nov 2026"
std::wstring day(const SYSTEMTIME& t)
{
    static const wchar_t* const kMonths[] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
    return t.wMonth == 0 ? std::wstring() : std::to_wstring(t.wDay) + L" " + kMonths[t.wMonth - 1] + L" " + std::to_wstring(t.wYear);
}

} // namespace

// Reads GitHub's releases on a thread: the newest few VanaCores' notes, then the newest Apps'
void Home::fetch_news()
{
    {
        std::lock_guard<std::mutex> lock(news_->mutex);
        if (news_->stage == News::kAsking)
            return;
        news_->stage = News::kAsking;
    }
    auto state = news_;
    const HWND window = window_;
    std::thread([state, window] {
        net::Http http(L"VanaCoreApp/" VCAPP_DLL_VERSION_STR);
        std::string body;
        std::vector<Release> out;
        const bool ok = http.get(kReleases, L"application/vnd.github+json", kMost, body, nullptr);
        std::vector<std::size_t> starts;
        for (std::size_t at = body.find("\"tag_name\""); at != std::string::npos; at = body.find("\"tag_name\"", at + 1))
            starts.push_back(at);
        int core = 0, app = 0;
        for (std::size_t i = 0; i < starts.size(); ++i) {
            const std::size_t from = starts[i], to = i + 1 < starts.size() ? starts[i + 1] : body.size();
            const std::wstring tag = net::wide(json_value(body, "tag_name", from, to));
            const std::string draft = body.substr(from, std::min<std::size_t>(to - from, 1200));
            if (draft.find("\"draft\":true") != std::string::npos || draft.find("\"draft\": true") != std::string::npos)
                continue;
            Release r;
            if (_wcsnicmp(tag.c_str(), L"app-v", 5) == 0 && app < kApp)
                r.product = L"VanaCore App", r.version = tag.substr(5), ++app;
            else if (tag.size() > 1 && (tag[0] == L'v' || tag[0] == L'V') && std::iswdigit(tag[1]) && core < kVanaCore)
                r.product = L"VanaCore", r.version = tag.substr(1), ++core;
            else
                continue;
            const std::string when = json_value(body, "published_at", from, to);
            r.published = local_of(when);
            r.date = day(r.published);
            const std::wstring notes = net::wide(json_value(body, "body", from, to));
            for (std::size_t start = 0; start < notes.size();) {
                std::size_t end = notes.find(L'\n', start);
                end = end == std::wstring::npos ? notes.size() : end;
                const std::wstring line = trimmed(notes.substr(start, end - start));
                start = end + 1;
                if (line.empty() || line.rfind(L"## ", 0) == 0 || line.rfind(L"Includes VanaCore App", 0) == 0) // (the tab's own header; the zip's note)
                    continue;
                NewsLine n;
                if (line.rfind(L"### ", 0) == 0) {
                    n.kind = NewsLine::kHeading;
                    n.text = trimmed(line.substr(4));
                } else if (line.rfind(L"- ", 0) == 0 || line.rfind(L"* ", 0) == 0) {
                    n.kind = NewsLine::kBullet;
                    std::wstring text = trimmed(line.substr(2));
                    if (text.rfind(L"**", 0) == 0) { // **Label:** text
                        const std::size_t close = text.find(L"**", 2);
                        if (close != std::wstring::npos) {
                            n.label = trimmed(text.substr(2, close - 2));
                            text = trimmed(text.substr(close + 2));
                        }
                    }
                    n.text = plain(text);
                    const std::wstring own = L"VanaCore App: ";
                    if (r.product == L"VanaCore App" && n.text.rfind(own, 0) == 0) { // (the App's own name before its commit's subject)
                        n.text = n.text.substr(own.size());
                        if (!n.text.empty())
                            n.text[0] = static_cast<wchar_t>(std::towupper(n.text[0]));
                    }
                } else {
                    n.text = plain(line);
                }
                if (!n.text.empty())
                    r.lines.push_back(n);
            }
            out.push_back(r);
        }
        std::stable_partition(out.begin(), out.end(), [](const Release& r) { return r.product == L"VanaCore"; }); // (VanaCore's first)
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->releases = std::move(out);
            state->stage = ok && !state->releases.empty() ? News::kGot : News::kFailed;
        }
        PostMessageW(window, ui::kRedraw, 0, 0);
    }).detach();
}

bool Home::news_today() const
{
    std::lock_guard<std::mutex> lock(news_->mutex);
    if (news_->stage != News::kGot || news_->releases.empty())
        return false;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    return std::any_of(news_->releases.begin(), news_->releases.end(), [&](const Release& r) {
        return r.published.wYear == now.wYear && r.published.wMonth == now.wMonth && r.published.wDay == now.wDay;
    });
}

void Home::page_updates(const D2D1_RECT_F& r)
{
    News::Stage stage;
    std::vector<Release> releases;
    {
        std::lock_guard<std::mutex> lock(news_->mutex);
        stage = news_->stage;
        releases = news_->releases;
    }
    if (stage == News::kNotAsked) {
        fetch_news();
        stage = News::kAsking;
    }
    // the head: the tab's name, and every release on GitHub at its right
    float y = r.top + 8;
    const std::wstring all = L"All Releases";
    const float aw = canvas_.button_width(all, ui::icon::open);
    const D2D1_RECT_F a = D2D1::RectF(r.right - aw, y - ui::kButtonH / 2, r.right, y + ui::kButtonH / 2);
    canvas_.text(L"UPDATES", ui::Font::Label, r.left, y, ui::rgb(ui::pal::dim));
    canvas_.text(canvas_.fit(L"The latest from VanaCore and the VanaCore App", ui::Font::Small, a.left - 12 - (r.left + 76), false), ui::Font::Small, r.left + 76, y,
                 ui::rgb(ui::pal::faint));
    canvas_.button(a, all, ui::Button::Secondary, t_of(kNewsAll), true, ui::icon::open);
    hits_.add(kNewsAll, a);
    y += 24;
    canvas_.line(r.left, y, r.right, y, ui::rgb(ui::pal::white, 0.08f));
    const D2D1_RECT_F area = D2D1::RectF(r.left - 6, y + 2, r.right + 6, r.bottom);
    if (stage != News::kGot) {
        const bool failed = stage == News::kFailed;
        const std::wstring line = failed ? L"The patch notes couldn't be read from GitHub." : L"Getting the latest updates\x2026";
        const float cy = (area.top + area.bottom) / 2;
        canvas_.text_centred(line, ui::Font::Body, (r.left + r.right) / 2, failed ? cy - 18 : cy, ui::rgb(failed ? ui::pal::amber : ui::pal::text2));
        if (failed) {
            const std::wstring retry = L"Try again";
            const float bw = canvas_.button_width(retry, ui::icon::sync);
            const D2D1_RECT_F b = D2D1::RectF((r.left + r.right - bw) / 2, cy + 4, (r.left + r.right + bw) / 2, cy + 4 + ui::kButtonH);
            canvas_.button(b, retry, ui::Button::Secondary, t_of(kNewsRetry), true, ui::icon::sync);
            hits_.add(kNewsRetry, b);
        }
        return;
    }
    const float room = area.bottom - area.top;
    news_scroll_ = std::max(0, std::min(news_scroll_, static_cast<int>(news_height_ - room + 8)));
    canvas_.clip(area);
    const float x = r.left, w = r.right - r.left;
    float at = area.top + 10 - news_scroll_;
    for (std::size_t i = 0; i < releases.size(); ++i) {
        const Release& rel = releases[i];
        // the release: its product and version, its day at the right
        canvas_.text(rel.product + L" " + rel.version, ui::Font::Button, x, at + 8, ui::rgb(ui::pal::white));
        canvas_.text(rel.date, ui::Font::Small, r.right - canvas_.text_width(rel.date, ui::Font::Small), at + 8, ui::rgb(ui::pal::dim));
        at += 24;
        for (const NewsLine& n : rel.lines) {
            if (n.kind == NewsLine::kHeading) {
                std::wstring name = n.text;
                for (wchar_t& c : name)
                    c = static_cast<wchar_t>(std::towupper(c));
                canvas_.text(name, ui::Font::Label, x, at + 10, ui::rgb(ui::pal::accent2));
                at += 24;
            } else {
                const float bx = n.kind == NewsLine::kBullet ? 14.0f : 0.0f;
                if (bx > 0)
                    canvas_.disc(x + 4, at + 9, 2, ui::rgb(ui::pal::faint));
                const std::wstring text = n.label.empty() ? n.text : n.label + L" " + n.text;
                at += canvas_.paragraph(text, ui::Font::Small, x + bx, at, w - bx, ui::rgb(ui::pal::text2), n.label.size(), ui::rgb(ui::pal::text)) + 5;
            }
        }
        at += 8;
        if (i + 1 < releases.size())
            canvas_.line(x, at, r.right, at, ui::rgb(ui::pal::white, 0.08f));
        at += 12;
    }
    news_height_ = at + news_scroll_ - area.top;
    canvas_.unclip();
    if (news_height_ > room) // where in it
        canvas_.fill(r.right + 9, area.top + room * news_scroll_ / news_height_, 2, std::max(12.0f, room * room / news_height_), 1, ui::rgb(ui::pal::white, 0.25f));
}

bool Home::press_news(int hit)
{
    if (hit == kNewsAll) {
        ShellExecuteW(window_, nullptr, kReleasesPage, nullptr, nullptr, SW_SHOWNORMAL);
        return true;
    }
    if (hit == kNewsRetry) {
        std::lock_guard<std::mutex> lock(news_->mutex);
        if (news_->stage != News::kAsking)
            news_->stage = News::kNotAsked; // (asked again as the page draws)
        return true;
    }
    return false;
}

} // namespace vcapp
