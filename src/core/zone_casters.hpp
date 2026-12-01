#pragma once

#include <cstdint>

// The zone's own meshes for the sun's shadows ([graphics.effects] sun_zone_mesh): read from the zone's model DAT on a thread
// (zonemesh::read) and handed to the graphics (vanacore_gfx_set_zone_mesh, gfx/zonemesh.c), which give them to the sun's maps
// in place of casters.cpp's pass.
namespace vanacore::zone_casters {

// A Mog House's room as a zone for update (kRoom + packets::mog_house_room()): it has the city's zone id and a model DAT of its own.
// With the city's, the sun's and the lamps' shadows and the reflections in a Mog House were those of the city round its middle
// (2026-12-01)
constexpr int kRoom = 0x10000;

// Each frame, on the game's thread: the zone the player is in (0 none) and whether the sun's shadows are on. A new zone's
// meshes are read on a thread and handed over once read; not wanted, they're let go. known_as: the zone's id as the renderer is given
// it (vanacore_gfx_set_grass_zone, which lets another zone's meshes go): a Mog House's is the city's.
void update(int zone, bool wanted, int known_as);

// FFXiMain.dll's second key table (the meshes' block swaps; zonefloor::game_key_table has the first), read once a session. Null if
// it couldn't be found. Any thread.
const std::uint8_t* game_key_table2();

// The graphics device lost and made again: what was handed over went with it. Read and handed over again at the next update.
void forget();

} // namespace vanacore::zone_casters
