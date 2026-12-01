#pragma once

#include <cstdint>
#include <vector>

#include "zonefloor.hpp"

// Bare ground the collision calls stone. Windurst's dirt and its rock have the footsteps of stone, as its stone platforms do, and
// the floor reflections (gfx/floors.c, refl_floors: stone and metal) made a mirror of the dirt. How level it lies doesn't tell
// them apart (much of the dirt is dead level): what the zone draws there does. No Windows calls: it works on the DAT's bytes.
namespace vanacore::bare_ground {

// One for each of the floors' triangles as their pairs place them, in order (pair after pair, each its mesh's triangles): 1 where
// it's stone that the zone draws as dirt or rock. Empty for a zone with none (all but Windurst's), or when its meshes can't be read.
// `dat` the zone's model DAT, the tables as zonemesh::read's.
std::vector<std::uint8_t> find(int zone, const std::vector<std::uint8_t>& dat, const std::uint8_t* table1, const std::uint8_t* table2,
                               const zonefloor::Floors& floors);

// The zones find looks at
bool has(int zone);

} // namespace vanacore::bare_ground
