#pragma once

// polcore.dll's own locks, kept to each game. polcore names some of its mutexes after where their object is in its memory:
// "f" or "b" and two letters from the address's low byte (fOA and bOA for the object at polcore+0x1132E0 in the retail
// build; also fAI, fDA, fFI and their b's). They guard nothing but that object, which every game has its own of, but
// every game loads polcore at the same address, so every game on the PC gets the same names and shares the locks. Two
// games that take a pair in opposite orders at once (polcore does both: f then b, and, holding b, f again) wait for each
// other for good: several clients zoning together froze on their loading screens until one was closed. Found thanks to
// Masikis, who reported it (2026-12-01 and 12-02) and sent the freeze dumps that showed the locks. VanaCore gives those
// mutexes no name, so each game's are its own, as with one game running.
namespace vanacore::pollocks {

// Call before polcore.dll (or polcoreEU.dll) loads: the locks are made as it starts, before its DllMain returns.
void install();

} // namespace vanacore::pollocks
