#pragma once

// Smooth timing: the game at its normal speed above 60 FPS. The engine is TrueFPS's (SQLCommit, MIT:
// https://github.com/SQLCommit/TrueFPS, third_party\truefps), driven by VanaCore in place of its Ashita plugin.
//
// FFXI counts time in 60ths of a second, at least one a frame, so above 60 FPS everything it times runs fast. TrueFPS
// takes the game's frame timer onto QueryPerformanceCounter, and its step accessor (the 60ths a frame stands for), which
// about 80 of the game's routines read, answers each by where it was called from: whole 60ths carried over frames for
// any routine not known to take less, the frame's real fraction for those that do (motion, the camera's loops, actors'
// headings and paths, effects), and its own counters (the chat cursor, menu cursors, the connection and shutdown waits)
// kept on the clock. framerate.cpp decides when it runs ([client] fps.max above 60 or 0, with framepacing.smooth) and
// holds the frame rate itself; the game is uncapped (divisor 0) while it runs.

namespace vanacore::smoothfps {

// Once a frame on the game's thread, just before Present. `wanted`: framerate.cpp asks for smooth timing and nothing
// else has the game's timing code (framepacing.cpp's patches are out). The first time it's wanted the game's code is
// looked for (logged); while wanted it's patched in and kept on the clock, and when not, every change is taken out and
// the game's own timer is back.
void frame(bool wanted);

// The game's timing is on the smooth clock this frame: the divisor should be 0.
bool running();

// False once the game's code wasn't found or couldn't be patched: smooth timing is off for the session, and
// framerate.cpp falls back to 60 FPS.
bool usable();

// Any of the game's code or its timer is VanaCore's smooth timing's now (the TrueFPS plugin must not load over it).
bool in_use();

} // namespace vanacore::smoothfps
