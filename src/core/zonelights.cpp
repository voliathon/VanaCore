#include "zonelights.hpp"

#include "../gfx/vanacore_gfx.h"
#include "log.hpp"

#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>

namespace vanacore::zonelights {

namespace {

constexpr std::uint32_t kEnd = 0x00, kDirectory = 0x01, kGenerator = 0x05, kKeyframes = 0x19;
constexpr std::uint8_t kSetup = 0x01, kColor = 0x16, kPointLight = 0x58, kTimePower = 0x6C; // a generator's second stream's
constexpr std::uint8_t kPointLightElement = 0x47;
constexpr std::size_t kMostLights = 512, kMostPlaces = 2048;

std::uint32_t u32(const std::uint8_t* p)
{
    std::uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

float f32(const std::uint8_t* p)
{
    float v;
    std::memcpy(&v, p, 4);
    return v;
}

// What a generator's second stream says of it
struct Setup {
    const std::uint8_t* at = nullptr; // its position
    std::uint8_t element = 0;
    std::uint32_t color = 0x80808080u, curve = 0;
    float range = 10.0f;
};

// The stream from `offset` of the section (its header included, `length` bytes): operations of a byte and a length in 4-byte
// words (5 bits), ended by a 0
Setup read_setup(const std::uint8_t* section, std::size_t length, std::size_t offset)
{
    Setup s;
    while (offset + 4 <= length) {
        const std::uint32_t head = u32(section + offset);
        const std::uint8_t op = head & 0xFF;
        const std::size_t size = (head >> 8 & 0x1F) * 4;
        if (op == 0 || size == 0 || offset + size > length)
            break;
        const std::uint8_t* p = section + offset;
        if (op == kSetup && size >= 36)
            s.at = p + 20, s.element = p[33];
        else if (op == kColor && size >= 8)
            s.color = u32(p + 4);
        else if (op == kPointLight && size >= 8)
            s.range = f32(p + 4);
        else if (op == kTimePower && size >= 12)
            s.curve = u32(p + 8);
        offset += size;
    }
    return s;
}

// A keyframe section's pairs (a time from 0, rising, to 1; its value)
std::vector<float> read_pairs(const std::uint8_t* p, std::size_t length)
{
    std::vector<float> pairs;
    float last = -1.0f;
    for (std::size_t at = 0; at + 8 <= length && pairs.size() < 64; at += 8) {
        const float time = f32(p + at), value = f32(p + at + 4);
        if (!(time > last) || !(time <= 1.0f) || !std::isfinite(value))
            break;
        pairs.push_back(time), pairs.push_back(value);
        last = time;
    }
    return pairs;
}

Zone g_zone;
float g_sent = -1.0f; // the minute the lights were last given for; under 0: not yet

} // namespace

void parse(const std::vector<std::uint8_t>& dat, Zone& out)
{
    out = {};
    std::vector<std::uint32_t> directories;
    std::unordered_map<std::uint32_t, std::vector<float>> curves;
    std::vector<std::uint32_t> curve_of; // each light's, by its name (the keyframes can come after the generator)
    std::uint32_t mode = 0, doors = 0;
    std::memcpy(&mode, "mode", 4), std::memcpy(&doors, "door", 4);
    std::size_t at = 0;
    while (at + 16 <= dat.size()) {
        const std::uint8_t* section = dat.data() + at;
        const std::uint32_t info = u32(section + 4), type = info & 0x7F;
        const std::size_t length = static_cast<std::size_t>(info >> 7 & 0x7FFFF) * 16;
        if (length < 16 || at + length > dat.size())
            break;
        if (type == kDirectory)
            directories.push_back(u32(section));
        else if (type == kEnd && !directories.empty())
            directories.pop_back();
        else if (type == kKeyframes)
            curves.emplace(u32(section), read_pairs(section + 16, length - 16));
        else if (type == kGenerator && length >= 0x90) {
            const Setup s = read_setup(section, length, u32(section + 0x84));
            const std::uint32_t top = directories.size() > 1 ? directories[1] : 0; // (the first is the zone's own)
            if (s.at != nullptr) {
                const float x = f32(s.at), y = f32(s.at + 4), z = f32(s.at + 8);
                const bool placed = std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && (x != 0.0f || y != 0.0f || z != 0.0f);
                if (placed && s.element == kPointLightElement && top == mode && out.lights.size() < kMostLights) {
                    Light l{{x, y, z},
                            {(s.color & 0xFF) / 128.0f, (s.color >> 8 & 0xFF) / 128.0f, (s.color >> 16 & 0xFF) / 128.0f},
                            s.range,
                            {}};
                    out.lights.push_back(std::move(l));
                    curve_of.push_back(s.curve);
                } else if (placed && s.element != kPointLightElement && top != doors && out.places.size() < kMostPlaces * 3)
                    out.places.insert(out.places.end(), {x, y, z});
            }
        }
        at += length;
    }
    for (std::size_t i = 0; i < out.lights.size(); ++i)
        if (const auto c = curves.find(curve_of[i]); curve_of[i] != 0 && c != curves.end())
            out.lights[i].power = c->second;
}

float power(const std::vector<float>& pairs, float time)
{
    if (pairs.size() < 2)
        return 1.0f;
    if (time <= pairs[0])
        return pairs[1];
    for (std::size_t i = 2; i + 1 < pairs.size(); i += 2)
        if (time <= pairs[i]) {
            const float span = pairs[i] - pairs[i - 2], k = span > 0.0f ? (time - pairs[i - 2]) / span : 1.0f;
            return pairs[i - 1] + (pairs[i + 1] - pairs[i - 1]) * k;
        }
    return pairs.back();
}

void set(const std::vector<std::uint8_t>& dat, unsigned zone)
{
    parse(dat, g_zone);
    g_sent = -1.0f;
    log::write(L"Graphics: zone %u has %u lights and %u other effects of its own (its DAT)", zone,
               static_cast<unsigned>(g_zone.lights.size()), static_cast<unsigned>(g_zone.places.size() / 3));
}

void update(float minute)
{
    if (g_sent >= 0.0f && std::fabs(minute - g_sent) < 0.5f)
        return;
    g_sent = minute > 0.0f ? minute : 0.0f;
    std::vector<float> lights;
    lights.reserve(g_zone.lights.size() * 8);
    for (const Light& l : g_zone.lights) {
        // (a curve's power is the game's own units: a street lamp's 2 to 4 when lit, where a light with none has 1 - so as on or off)
        float most = 0.0f;
        for (std::size_t i = 1; i < l.power.size(); i += 2)
            most = std::fmax(most, l.power[i]);
        const float k = l.power.empty() ? 1.0f : most > 0.0f ? power(l.power, g_sent / 1440.0f) / most : 0.0f;
        lights.insert(lights.end(), {l.at[0], l.at[1], l.at[2], l.range, l.color[0], l.color[1], l.color[2], std::fmax(k, 0.0f)});
    }
    vanacore_gfx_set_zone_lights(lights.data(), static_cast<unsigned>(g_zone.lights.size()), g_zone.places.data(),
                                 static_cast<unsigned>(g_zone.places.size() / 3));
}

} // namespace vanacore::zonelights
