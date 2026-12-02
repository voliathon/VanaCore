#pragma once
// The Logs tab's Package Support Files: what support usually asks for, in one zip (the launcher's Package Support Files'
// VanaCore part, laid out the same): logs\ (never the chat logs; the stats .csv/.txt only from the last 3 days; no crash
// dumps), the boot scripts (scripts\*.txt) and each settings file with its login lines (user, password) left out.

#include <string>
#include <vector>

namespace vcapp::support {

// Writes `zip` (any one there before is replaced) from VanaCore's folder `dir` and the settings files `settings` (full
// paths; one that isn't there is passed over). False with `error`, in words for a player.
bool package(const std::wstring& dir, const std::vector<std::wstring>& settings, const std::wstring& zip, std::wstring& error);

} // namespace vcapp::support
