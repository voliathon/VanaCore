#pragma once

// The logs folder kept from growing for ever: at each start, the files in <install_dir>\logs last written more than
// [logging] keep.days ago (7 by default; 0 keeps everything) are deleted, on a thread of its own so the start doesn't
// wait for it. Kept whatever their age: vanacore.log, the chat logs ([client] chatlog: logs\chatlog.*, the player's own
// record), each kind's newest three (a kind is a name with its numbers taken out: stats-<time>.txt, crash-<time>.dmp), and
// everything in the folders under logs.
namespace vanacore::logclean {

// From VanaCoreInstall: the settings file and VanaCore's folder.
void install(const wchar_t* ini, const wchar_t* install_dir);

} // namespace vanacore::logclean
