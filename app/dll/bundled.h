#pragma once
// The bundled addons: ones VanaCore comes with that aren't in its repository or its releases (CatsAndBoats/cexi-addons
// publishes them). The App puts each in addons\vanacore\ and keeps it up to date, as it does VanaCore: a newer version is
// downloaded, checked and swapped in as the App opens (home_bundled.cpp). Another one is another line in bundled.cpp's list.

#include <string>
#include <vector>

namespace vcapp::bundled {

struct Addon {
    const wchar_t *name, *title, *about; // its folder (addons\vanacore\<name>), its name and a line about it
    const wchar_t* feed;                 // its newest version: {"name", "version", "url", "sha256", "min_vanacore"}
    const wchar_t* packages;             // where its packages may come from (the start of `url`)
};
const std::vector<Addon>& list();

// What an addon's feed says
struct Release {
    std::wstring version, url, min_vanacore;
    std::string sha256;
};
// The feed's text read; false when it isn't this addon's, or names a package that isn't at its address
bool read_feed(const Addon& addon, const std::string& body, Release& out);

// -1, 0, 1: versions of numbers and dots ("0.3.10" after "0.3.9"; a part that isn't there is 0)
int compare(const std::wstring& a, const std::wstring& b);

// The version in VanaCore's folder `dir` (its main file's addon.version; "0" without one), "" when it isn't there
std::wstring installed(const std::wstring& dir, const Addon& addon);

// The package (a .vcaddon: a zip with the addon's folder in it), already checked against the feed's SHA-256, put in the
// addon's place: every file checked and unpacked under cache\, then swapped in, the old folder kept in backups\addons\.
// False, with `why`, and the addon as it was, when it can't be.
bool install(const std::wstring& dir, const Addon& addon, const Release& release, const std::string& package, std::wstring& why);

} // namespace vcapp::bundled
