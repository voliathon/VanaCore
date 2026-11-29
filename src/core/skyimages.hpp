#pragma once

#include <string>

// VanaCore's sky pictures ([graphics] sky, sky.images): which panorama the sky shows (src/gfx/sky.c) for the weather and the
// hour. The rules are addons\vanacore\vana\sky\skies.json's (VanaCore's own), or config\sky\skies.json's in its place when there
// is one (the player's own, its pictures beside it):
//
//   { "periods": { "dawn": [4, 7], "day": [7, 17], "dusk": [17, 20], "night": [20, 4] },
//     "rules": [ { "weathers": ["rain", "squall"], "periods": ["night"], "pictures": ["cloudy_25.jpg", "cloudy_11.jpg"] },
//                { "pictures": ["cloudy_04.jpg"] } ] }
//
// The first rule whose weathers (0x057's: clear, sunshine, clouds, fog, hot, heatwave, rain, squall, dust, sandstorm, wind,
// gales, snow, blizzards, thunder, thunderstorms, auroras, stellarglare, gloom, darkness; none: any) and periods (none: any)
// match is the one; one of its pictures is picked as it becomes the one (or the zone changes) and kept while it is. A picture
// is an equirectangular panorama (2:1, its horizon across the middle; or 4:1, the upper half alone), PNG or JPEG: its upper half
// is decoded in the background (at most `width` across), and handed to the renderer, which fades it in over `fade` seconds.
namespace vanacore::skyimages {

struct Settings {
    bool on = false;     // [graphics] sky and sky.images
    float fade = 20.0f;  // sky.fade: seconds a change of picture takes
    unsigned width = 8192; // sky.size: the widest a picture is kept (wider ones are made smaller as they're read)
    bool log = false;    // sky.log: a line as each picture is picked and read
};

// With the other [graphics] settings; `dir` VanaCore.exe's folder. The rules are read again when the settings are applied.
void configure(const Settings& settings, const std::wstring& dir);
// Each frame, outdoors or not: the weather shown (0x057's id; -1 not known, taken as clear), the Vana'diel minute (0 to 1440) and
// the zone. Picks, starts the reading of a picture, hands one over that's been read, and fades.
void on_frame(int weather, double minute, unsigned zone);

} // namespace vanacore::skyimages
