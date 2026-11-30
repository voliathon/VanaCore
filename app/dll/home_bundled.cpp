// The bundled addons (bundled.h) kept up to date as the app opens, after VanaCore itself (home_update.cpp) and the same way,
// nothing to press: the glass bar says "Checking for updates", a newer version (or one that isn't there) is downloaded (a
// bar), checked and put in addons\vanacore\, and the profile and START come back. Unlike VanaCore, wherever VanaCore.exe is
// beside the app (a zip's too). They're at the top of the Addons tab: a switch, the version and how it went. Nothing here stops
// the player: anything that fails leaves the addon as it was and gives START back, with a line.

#include "home.h"

#include <cstring>

#include "bundled.h"
#include "net.h"
#include "version.h"

namespace vcapp {

namespace {

constexpr std::size_t kMostFeed = 64u << 10, kMostPackage = 64u << 20;
constexpr std::uint32_t kVersionColour = 0xF3DE9C; // the head's light yellow

bool exists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

} // namespace

// One addon, on the updates' thread: its feed, then (a newer version) its package. `set` takes each stage; false: the app's
// closed.
Home::Bundled::Item Home::update_bundled(net::Http& http, const std::wstring& dir, std::size_t index,
                                         const std::function<bool(const Bundled::Item&)>& set)
{
    const bundled::Addon& addon = bundled::list()[index];
    Bundled::Item item;
    item.installed = bundled::installed(dir, addon);
    item.stage = Bundled::kChecking;
    set(item);
    const auto done = [&](Bundled::Stage stage, const std::wstring& note = {}) {
        item.stage = stage;
        item.note = note;
        return item;
    };
    std::string body;
    bundled::Release release;
    if (!http.get(addon.feed, L"application/octet-stream", kMostFeed, body, nullptr) || !bundled::read_feed(addon, body, release))
        return done(Bundled::kUnknown, L"Couldn't check for a newer version"); // (offline, GitHub down)
    item.version = release.version;
    if (!item.installed.empty() && bundled::compare(release.version, item.installed) <= 0)
        return done(Bundled::kCurrent);
    if (!release.min_vanacore.empty() && bundled::compare(product_version(dir + L"\\VanaCore.Core.dll"), release.min_vanacore) < 0)
        return done(Bundled::kWaiting, release.version + L" needs VanaCore " + release.min_vanacore);
    if (vanacore_in_use(dir))
        return done(Bundled::kWaiting, release.version + L" is out: close the game and check again");
    item.stage = Bundled::kDownloading;
    set(item);
    std::string package;
    int shown = -1;
    const bool got = http.get(release.url, L"application/octet-stream", kMostPackage, package, [&](std::size_t at, std::size_t total) {
        const int percent = total > 0 ? static_cast<int>(at * 100 / total) : 0;
        if (percent == shown)
            return true;
        shown = percent;
        item.progress = static_cast<float>(percent) / 100.0f;
        return set(item);
    });
    const std::wstring name = std::wstring(addon.title) + L" " + release.version;
    if (!got)
        return done(Bundled::kFailed, L"Couldn't download " + name);
    if (net::sha256_hex(package) != release.sha256)
        return done(Bundled::kFailed, L"Couldn't install " + name + L": the download is damaged");
    item.stage = Bundled::kInstalling;
    set(item);
    std::wstring why;
    if (!bundled::install(dir, addon, release, package, why))
        return done(Bundled::kFailed, L"Couldn't install " + name + L": " + why);
    item.installed = release.version;
    return done(Bundled::kCurrent);
}

// All of them in turn (the updates' thread, after VanaCore's own; `state` is busy already)
void Home::run_bundled(const std::shared_ptr<Bundled>& state, const std::wstring& dir, HWND window)
{
    if (exists(dir + L"\\VanaCore.exe")) {
        const char* const version = VCAPP_DLL_VERSION_STR;
        net::Http http((L"VanaCoreApp/" + std::wstring(version, version + std::strlen(version))).c_str());
        for (std::size_t i = 0; i < bundled::list().size(); ++i) {
            const auto set = [&](const Bundled::Item& item) {
                {
                    std::lock_guard<std::mutex> lock(state->mutex);
                    state->items[i] = item;
                }
                PostMessageW(window, ui::kRedraw, 0, 0);
                return IsWindow(window) != FALSE;
            };
            set(update_bundled(http, dir, i, set));
        }
    }
    state->busy = false;
    PostMessageW(window, ui::kRedraw, 0, 0);
}

// The glass bar's line for them: what's being done, its bar's share (-1: no bar), or the first that failed (`failed`)
std::wstring Home::bundled_line(float& share, bool& failed) const
{
    share = -1;
    failed = false;
    const bool busy = bundled_->busy;
    std::lock_guard<std::mutex> lock(bundled_->mutex);
    for (std::size_t i = 0; i < bundled_->items.size(); ++i) {
        const Bundled::Item& item = bundled_->items[i];
        const bool downloading = item.stage == Bundled::kDownloading;
        if (busy && (downloading || item.stage == Bundled::kInstalling)) {
            share = downloading ? item.progress : 1.0f;
            return (downloading ? L"Downloading " : L"Installing ") + std::wstring(bundled::list()[i].title) + L" " + item.version + L"\x2026";
        }
        if (!busy && item.stage == Bundled::kFailed) {
            failed = true;
            return item.note;
        }
    }
    return busy ? L"Checking for updates\x2026" : L"";
}

// A bundled addon's status at the right of its row on the Addons tab: one that isn't up to date can be pressed to check again
void Home::draw_bundled(int index, float right, float cy)
{
    Bundled::Item item;
    {
        std::lock_guard<std::mutex> lock(bundled_->mutex);
        item = bundled_->items[static_cast<std::size_t>(index)];
    }
    std::wstring state = item.installed.empty() ? L"NOT INSTALLED" : L"INSTALLED";
    std::uint32_t tone = ui::pal::dim;
    switch (item.stage) {
    case Bundled::kChecking:
        state = L"CHECKING";
        break;
    case Bundled::kUnknown:
        state = item.installed.empty() ? L"COULDN'T DOWNLOAD" : L"COULDN'T CHECK", tone = ui::pal::amber;
        break;
    case Bundled::kDownloading:
        state = L"DOWNLOADING " + std::to_wstring(static_cast<int>(item.progress * 100 + 0.5f)) + L"%", tone = ui::pal::accent2;
        break;
    case Bundled::kInstalling:
        state = L"INSTALLING", tone = ui::pal::accent2;
        break;
    case Bundled::kCurrent:
        state = L"UP TO DATE", tone = ui::pal::teal;
        break;
    case Bundled::kWaiting:
        state = L"UPDATE WAITING", tone = ui::pal::amber;
        break;
    case Bundled::kFailed:
        state = L"FAILED", tone = ui::pal::rose;
        break;
    default:
        break;
    }
    const float w = canvas_.text_width(state, ui::Font::Label) + 16, x = right - w;
    const bool again = (item.stage == Bundled::kUnknown || item.stage == Bundled::kWaiting || item.stage == Bundled::kFailed) && !updating();
    canvas_.fill(x, cy - 9, w, 18, 9, ui::rgb(tone, again && hover_ == kBundledCheck ? 0.34f : 0.18f));
    canvas_.outline(x, cy - 9, w, 18, 9, ui::rgb(tone, 0.6f));
    canvas_.text_centred(state, ui::Font::Label, x + w / 2, cy, ui::rgb(tone));
    if (again) {
        hits_.add(kBundledCheck, D2D1::RectF(x, cy - 12, right, cy + 12));
        tip(kBundledCheck, item.note + L": click to check again");
    }
    const std::wstring version = item.installed.empty() || item.installed == L"0" ? L"" : L"v" + item.installed;
    canvas_.text(version, ui::Font::Small, x - 10 - canvas_.text_width(version, ui::Font::Small), cy, ui::rgb(kVersionColour));
}

bool Home::press_bundled(int hit)
{
    if (hit != kBundledCheck || updating() || game_.empty())
        return false;
    start_updates(false);
    return true;
}

} // namespace vcapp
