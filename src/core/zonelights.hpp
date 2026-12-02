#pragma once

#include <cstdint>
#include <vector>

// The zone's own lights and effects, out of its model DAT, for VanaCore's lamp lights ([graphics.effects] elight_lamp; gfx_shared.h
// gfx_zone_lights_set): what is a lamp is what the zone says is one, not guessed from what is drawn.
namespace vanacore::zonelights {

// One of the DAT's point lights (a generator, section 0x05, of element type 0x47, in the zone's `mode` directory, where the game
// keeps the lights it always has; a door's or an event's are elsewhere): where it is in the world as the game draws it, its colour (1 as
// the file's 0x80), how far the game has it reach, and its power through the day: pairs of the time (0 to 1 of the day) and the
// power, a street lamp's 0 by day; none, always 1.
struct Light {
    float at[3] = {};
    float color[3] = {};
    float range = 0;
    std::vector<float> power;
};

struct Zone {
    std::vector<Light> lights;
    std::vector<float> places; // where each of the zone's other effects is (3 floats): flames, halos, mist - not a character's
};

void parse(const std::vector<std::uint8_t>& dat, Zone& out);

// A light's power at `time` (0 to 1 of the day)
float power(const std::vector<float>& pairs, float time);

// The zone the player has come to: its DAT's bytes (empty: none known). Then each frame, the Vana'diel minute of the day.
void set(const std::vector<std::uint8_t>& dat, unsigned zone);
void update(float minute);

} // namespace vanacore::zonelights
