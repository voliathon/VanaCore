#pragma once

#include <cstdint>
#include <string>

#include "settings.hpp"

// PlayOnline and FINAL FANTASY XI on this computer, as VanaCore's own login starts them (xiloader's install checks)
namespace vanacore::install {

// --diagnose: PlayOnline and FINAL FANTASY XI where the game will load them from ([client] pol= and ffxi=, else the
// registry's install for `region`), whether VanaCore knows that polcore (the code its loader patches), and whether
// PlayOnline's folder for messages can be written to, said line by line; false if the game couldn't start from them
bool check(const Settings& settings, std::uint32_t region);

// With no --lang and no [client] pol=: the region whose PlayOnline is installed when `region`'s isn't (JP, US, EU),
// said, as xiloader picks; else `region`
std::uint32_t installed_region(std::uint32_t region);

} // namespace vanacore::install
