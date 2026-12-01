#pragma once

#include <cstddef>
#include <cstdint>

// The Starlight Celebration's decorations kept on the ground. LandSandBoat makes them as the event starts, and what it
// makes that way has no GroundFlag (0x00E): the game then moves each onto the collision it finds there, so the trees round
// Bastok's planters stood in the air on the planters' tops. And as they stood too high, it sends Bastok's 1.75 yalms lower
// than they are. Each such update gets the flag here, so the game keeps the height sent, and Bastok's their own height
// back. An update that has the flag (a server that's fixed) is left as it is.
namespace vanacore::decorations {

// Each buffer the game receives, `size` bytes, its 28-byte header first: on the game's thread, before the plugins see its
// packets. Changed in place.
void on_received(std::uint8_t* buffer, std::size_t size);

} // namespace vanacore::decorations
