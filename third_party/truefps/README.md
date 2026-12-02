# TrueFPS engine (vendored)

The game-timing engine of [TrueFPS](https://github.com/SQLCommit/TrueFPS) by SQLCommit, MIT licensed (`LICENSE`).
These headers are TrueFPS's own, unchanged, from commit `ef24055cc48f9bdfc76bce376bae3071f75f6576` (v1.3):
`limiter.h`, `patch.h`, `smooth.h`, `watchdog.h`, `caret.h`, `cutscene.h`, `profile.h`.

TrueFPS's Ashita plugin (`truefps.cpp`: its window, commands, overlay, settings and logs) isn't here. VanaCore drives
the engine itself from `src\core\smoothfps.cpp`, in place of the plugin's Present and packet callbacks, and holds the
frame rate with its own limit (`src\core\framerate.cpp`). To update: copy the same files from a newer TrueFPS and
check `smoothfps.cpp` against that version's `truefps.cpp` (its `resolve`, `present` and `releaseNow`).
