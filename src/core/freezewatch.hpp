#pragma once

// The freeze watch (diagnostic, for the report of clients freezing as they zone together): a thread that sees the game's
// frames stop while a character is in. It only reads, and writes under logs\:
//   10 s without a frame   "Freeze watch:" lines in vanacore.log: what the window says, and every thread's stack
//   20 s                   the stacks again (stuck, or moving?) and, once a session, logs\freeze-<time>-pid<id>.dmp, with
//                          [logging] crashdumps not 0
//   frames again           a line saying after how long
// Three stalls a session at most. Not a stall: the window being moved or in a menu, a message box, minimized, no window,
// a debugger, the PC asleep, and the game quitting.
namespace vanacore::freezewatch {

// From crash::install. `dumps`: [logging] crashdumps.
void install(const wchar_t* install_dir, int dumps);

// The Present hook, first thing: a frame, on the game's thread.
void frame();

// The server's zone-in packet (0x00A): a character is in, so the watch is on from here.
void zone_in();

// The game is quitting or has crashed: no frames are expected any more.
void stop();

} // namespace vanacore::freezewatch
