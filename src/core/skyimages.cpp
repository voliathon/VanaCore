#include "skyimages.hpp"

#include <windows.h>
#include <wincodec.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../gfx/vanacore_gfx.h"
#include "dats.hpp"
#include "json.hpp"
#include "log.hpp"

namespace vanacore::skyimages {
namespace {

constexpr int kBands = 16; // the means' bands, the horizon's to the zenith's (sky.c GFX_SKY_MEANS)
constexpr int kPeriods = 4;
const char* const kPeriodNames[kPeriods] = {"dawn", "day", "dusk", "night"};
const char* const kWeathers[20] = {"clear", "sunshine", "clouds",  "fog",    "hot",    "heatwave",      "rain",
                                   "squall", "dust",    "sandstorm", "wind", "gales",  "snow",          "blizzards",
                                   "thunder", "thunderstorms", "auroras", "stellarglare", "gloom", "darkness"};

struct Rule {
    std::uint32_t weathers = 0xFFFFFu; // bit n: 0x057's weather n
    unsigned periods = 0xFu;           // bit p: kPeriodNames[p]
    std::vector<std::wstring> pictures;
};

// A picture read on the loader thread, for on_frame to hand over
struct Picture {
    std::wstring path;
    std::vector<std::uint32_t> argb;
    unsigned w = 0, h = 0;
    float sun_u = -1.0f;
    float mean[kBands][3] = {};
    bool ok = false;
};

Settings g_set;
std::wstring g_dir;
float g_period[kPeriods][2] = {{4, 7}, {7, 17}, {17, 20}, {20, 4}};
std::vector<Rule> g_rules;
bool g_read = false;

std::mutex g_lock;
std::shared_ptr<Picture> g_done; // under g_lock
bool g_busy = false;             // under g_lock: a picture is being read
std::set<std::wstring> g_failed; // pictures that can't be read: not tried again till the rules are

std::wstring g_slot[2]; // the picture in each of the renderer's slots
int g_cur = -1, g_next = -1;
float g_mix = 0.0f, g_strength = 0.0f;
int g_rule = -2;
unsigned g_zone = 0, g_roll = 0;
ULONGLONG g_last = 0;

std::wstring widen(const std::string& s)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring out(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1)
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
    return out;
}

std::wstring file_name(const std::wstring& path)
{
    const size_t at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? path : path.substr(at + 1);
}

bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

// one rule from its JSON; false when it has no pictures
bool read_rule(const json::Value& r, const std::wstring& folder, Rule& out)
{
    if (const json::Value* w = r.find("weathers"); w != nullptr && w->is_array()) {
        out.weathers = 0;
        for (const json::Value& name : w->array)
            for (int i = 0; i < 20; ++i)
                if (name.is_string() && name.string == kWeathers[i])
                    out.weathers |= 1u << i;
    }
    if (const json::Value* p = r.find("periods"); p != nullptr && p->is_array()) {
        out.periods = 0;
        for (const json::Value& name : p->array)
            for (int i = 0; i < kPeriods; ++i)
                if (name.is_string() && name.string == kPeriodNames[i])
                    out.periods |= 1u << i;
    }
    if (const json::Value* p = r.find("pictures"); p != nullptr && p->is_array())
        for (const json::Value& name : p->array)
            if (name.is_string() && !name.string.empty())
                out.pictures.push_back(folder + widen(name.string));
    return !out.pictures.empty();
}

// the rules: config\sky\skies.json's, else VanaCore's own
void read_rules()
{
    g_read = true;
    g_rules.clear();
    g_failed.clear();
    std::wstring folder = g_dir + L"\\config\\sky\\";
    if (!exists(folder + L"skies.json"))
        folder = g_dir + L"\\addons\\vanacore\\vana\\sky\\";
    std::vector<std::uint8_t> bytes;
    json::Value v;
    std::string error;
    if (!dats::read_file(folder + L"skies.json", bytes)) {
        log::write(L"Graphics: sky: %lsskies.json can't be read: no pictures", folder.c_str());
        return;
    }
    std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (text.size() >= 3 && std::memcmp(text.data(), "\xEF\xBB\xBF", 3) == 0)
        text.remove_prefix(3);
    if (!json::parse(text, v, error) || !v.is_object()) {
        log::write(L"Graphics: sky: %lsskies.json isn't JSON (%hs): no pictures", folder.c_str(), error.c_str());
        return;
    }
    if (const json::Value* periods = v.find("periods"); periods != nullptr && periods->is_object())
        for (int i = 0; i < kPeriods; ++i)
            if (const json::Value* p = periods->find(kPeriodNames[i]); p != nullptr && p->is_array() && p->array.size() == 2 &&
                                                                       p->array[0].is_number() && p->array[1].is_number())
                g_period[i][0] = static_cast<float>(p->array[0].number), g_period[i][1] = static_cast<float>(p->array[1].number);
    if (const json::Value* rules = v.find("rules"); rules != nullptr && rules->is_array())
        for (const json::Value& r : rules->array) {
            Rule rule;
            if (r.is_object() && read_rule(r, folder, rule))
                g_rules.push_back(std::move(rule));
        }
    log::write(L"Graphics: sky: %u rules from %lsskies.json", static_cast<unsigned>(g_rules.size()), folder.c_str());
}

int period_of(double minute)
{
    const float h = static_cast<float>(minute / 60.0);
    for (int p = 0; p < kPeriods; ++p) {
        const float a = g_period[p][0], b = g_period[p][1];
        if (a <= b ? h >= a && h < b : h >= a || h < b)
            return p;
    }
    return 1;
}

// the first rule for the weather and period, -1 none
int rule_for(int weather, int period)
{
    const std::uint32_t bit = 1u << (weather >= 0 && weather < 20 ? weather : 0);
    for (size_t i = 0; i < g_rules.size(); ++i)
        if ((g_rules[i].weathers & bit) != 0 && (g_rules[i].periods & (1u << period)) != 0)
            return static_cast<int>(i);
    return -1;
}

// --- reading a picture (the loader thread) ----------------------------------------------------------------------------------

template <typename T> void let_go(T*& p)
{
    if (p != nullptr)
        p->Release();
    p = nullptr;
}

// the upper half of the panorama at `path` (a 4:1 one whole), at most `width` across, into out.argb
bool decode(const std::wstring& path, unsigned width, Picture& out)
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICBitmapClipper* clipper = nullptr;
    IWICBitmapScaler* scaler = nullptr;
    IWICFormatConverter* converter = nullptr;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
              SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) &&
              SUCCEEDED(decoder->GetFrame(0, &frame));
    UINT w = 0, h = 0;
    if (ok && SUCCEEDED(frame->GetSize(&w, &h)) && w >= 64 && h >= 16) {
        const UINT top = w >= 3 * h ? h : h / 2;
        const WICRect half = {0, 0, static_cast<INT>(w), static_cast<INT>(top)};
        IWICBitmapSource* src = nullptr;
        ok = SUCCEEDED(factory->CreateBitmapClipper(&clipper)) && SUCCEEDED(clipper->Initialize(frame, &half));
        src = clipper;
        out.w = w, out.h = top;
        if (ok && w > width) {
            out.w = width, out.h = std::max<UINT>(1, static_cast<UINT>(static_cast<unsigned long long>(top) * width / w));
            ok = SUCCEEDED(factory->CreateBitmapScaler(&scaler)) && SUCCEEDED(scaler->Initialize(src, out.w, out.h, WICBitmapInterpolationModeFant));
            src = scaler;
        }
        ok = ok && SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
             SUCCEEDED(converter->Initialize(src, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom));
        if (ok) {
            out.argb.assign(static_cast<size_t>(out.w) * out.h, 0);
            ok = SUCCEEDED(converter->CopyPixels(nullptr, out.w * 4, static_cast<UINT>(out.argb.size() * 4), reinterpret_cast<BYTE*>(out.argb.data())));
        }
    } else
        ok = false;
    let_go(converter), let_go(scaler), let_go(clipper), let_go(frame), let_go(decoder), let_go(factory);
    if (SUCCEEDED(com))
        CoUninitialize();
    return ok;
}

float channel(std::uint32_t c, int k) { return static_cast<float>((c >> (16 - 8 * k)) & 255) / 255.0f; }

// each band's mean colour (band k's centre k / 15 of the way from the horizon up), and where across the picture its sun is: the
// brightest cell of a 64 x 16 grid, if it's well over the picture's mean
void measure(Picture& p)
{
    double sum[kBands][3] = {}, count[kBands] = {};
    constexpr int kCols = 64, kRows = 16;
    std::vector<double> cell(kCols * kRows, 0.0);
    double all = 0.0;
    for (unsigned y = 0; y < p.h; ++y) {
        const float e = 1.0f - (static_cast<float>(y) + 0.5f) / static_cast<float>(p.h);
        const int band = std::clamp(static_cast<int>(e * (kBands - 1) + 0.5f), 0, kBands - 1);
        const int row = std::min<int>(kRows - 1, static_cast<int>(y * kRows / p.h));
        std::uint32_t* line = p.argb.data() + static_cast<size_t>(y) * p.w;
        for (unsigned x = 0; x < p.w; ++x) {
            line[x] |= 0xFF000000u;
            const float r = channel(line[x], 0), g = channel(line[x], 1), b = channel(line[x], 2);
            sum[band][0] += r, sum[band][1] += g, sum[band][2] += b;
            const double luma = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            cell[row * kCols + std::min<int>(kCols - 1, static_cast<int>(x * kCols / p.w))] += luma;
            all += luma;
        }
        count[band] += p.w;
    }
    for (int k = 0; k < kBands; ++k)
        for (int c = 0; c < 3; ++c) // a band no row fell in (a picture under 16 rows): the one under it
            p.mean[k][c] = count[k] > 0 ? static_cast<float>(sum[k][c] / count[k]) : k > 0 ? p.mean[k - 1][c] : 0.5f;
    const double per_cell = static_cast<double>(p.w) * p.h / (kCols * kRows);
    const auto best = std::max_element(cell.begin(), cell.end());
    const double mean = all / (static_cast<double>(p.w) * p.h), peak = *best / per_cell;
    p.sun_u = peak > 0.6 && peak > 1.4 * mean ? (static_cast<float>((best - cell.begin()) % kCols) + 0.5f) / kCols : -1.0f;
}

void load(std::wstring path, unsigned width)
{
    std::thread([path, width] {
        auto p = std::make_shared<Picture>();
        p->path = path;
        p->ok = decode(path, width, *p);
        if (p->ok)
            measure(*p);
        std::lock_guard<std::mutex> lock(g_lock);
        g_done = std::move(p);
        g_busy = false;
    }).detach();
}

// --- each frame ---------------------------------------------------------------------------------------------------------------

void hand_over(int slot, const Picture& p)
{
    vanacore_gfx_sky_picture(static_cast<unsigned>(slot), p.argb.data(), p.w, p.h, p.sun_u, p.mean);
    g_slot[slot] = p.path;
}

void let_slots_go()
{
    for (int k = 0; k < 2; ++k)
        if (!g_slot[k].empty())
            vanacore_gfx_sky_picture(static_cast<unsigned>(k), nullptr, 0, 0, -1.0f, nullptr), g_slot[k].clear();
    g_cur = g_next = -1, g_mix = g_strength = 0.0f, g_rule = -2;
    vanacore_gfx_sky_show(-1, -1, 0.0f, 0.0f);
}

// a picture read: into the slot not shown, the one shown fading to it (or, with none shown, fading in)
void take_done(const std::wstring& wanted)
{
    std::shared_ptr<Picture> p;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        p = std::move(g_done);
    }
    if (!p)
        return;
    if (!p->ok) {
        g_failed.insert(p->path);
        log::write(L"Graphics: sky: %ls can't be read as a picture; left out", p->path.c_str());
        return;
    }
    if (p->path != wanted || g_next >= 0)
        return; // the pick moved on while it was read
    const int slot = g_cur == 0 ? 1 : 0;
    hand_over(slot, *p);
    if (g_set.log)
        log::write(L"Graphics: sky: %ls read, %ux%u, its sun %.2f across", file_name(p->path).c_str(), p->w, p->h, p->sun_u);
    if (g_cur < 0)
        g_cur = slot, g_mix = 0.0f;
    else
        g_next = slot, g_mix = 0.0f;
}

const std::wstring& wanted_picture(int weather, double minute, unsigned zone)
{
    static const std::wstring none;
    const int period = period_of(minute);
    const int rule = rule_for(weather, period);
    if (rule != g_rule || zone != g_zone) {
        g_rule = rule, g_zone = zone;
        g_roll = static_cast<unsigned>(GetTickCount64() / 7) * 2654435761u ^ zone * 40503u;
        if (rule >= 0 && g_set.log)
            log::write(L"Graphics: sky: weather %d, %hs: rule %d", weather, kPeriodNames[period], rule + 1);
    }
    if (rule < 0)
        return none;
    const std::vector<std::wstring>& pics = g_rules[static_cast<size_t>(rule)].pictures;
    return pics[(g_roll >> 8) % pics.size()];
}

} // namespace

void configure(const Settings& settings, const std::wstring& dir)
{
    const bool was = g_set.on;
    g_set = settings;
    g_set.width = std::clamp(g_set.width, 512u, 16384u);
    if (dir != g_dir || (g_set.on && !was))
        g_dir = dir, g_read = false;
}

void on_frame(int weather, double minute, unsigned zone)
{
    if (!g_set.on) {
        if (g_cur >= 0 || g_next >= 0)
            let_slots_go();
        return;
    }
    if (!g_read)
        read_rules(), let_slots_go();
    const ULONGLONG now = GetTickCount64();
    const float dt = g_last != 0 ? std::min(static_cast<float>(now - g_last) / 1000.0f, 0.25f) : 0.0f;
    g_last = now;
    const std::wstring& wanted = wanted_picture(weather, minute, zone);
    take_done(wanted);
    const std::wstring& shown = g_next >= 0 ? g_slot[g_next] : g_cur >= 0 ? g_slot[g_cur] : std::wstring();
    bool busy;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        busy = g_busy;
        if (!busy && !g_done && g_next < 0 && !wanted.empty() && wanted != shown && g_failed.count(wanted) == 0) {
            g_busy = busy = true;
            load(wanted, g_set.width);
        }
    }
    const float step = g_set.fade > 0.0f ? dt / g_set.fade : 1.0f;
    if (g_next >= 0 && (g_mix += step) >= 1.0f)
        g_cur = g_next, g_next = -1, g_mix = 0.0f;
    // in as the first picture comes, out while there's none for the weather and hour
    const float target = !wanted.empty() && g_cur >= 0 ? 1.0f : 0.0f;
    g_strength = target > g_strength ? std::min(target, g_strength + step) : std::max(target, g_strength - step);
    vanacore_gfx_sky_show(g_cur, g_next, g_mix, g_strength);
}

} // namespace vanacore::skyimages
