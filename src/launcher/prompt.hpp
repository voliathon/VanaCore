#pragma once

#include <initializer_list>
#include <string>

// Questions for the player in VanaCore.exe's console (a one-time password, xiloader's menus). The launchers start
// VanaCore.exe with a console window of its own, which it brings to the front to ask.
namespace vanacore::prompt {

// True if there's a console the player can type in (not a redirected or missing one)
bool interactive();

// While one lives, the console takes typing and mouse selection (main.cpp turns selection off for the game's sake: a
// click would freeze the console's output), and the window is brought to the front
class Session {
public:
    Session();
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

private:
    unsigned long mode_ = 0;
    bool restore_ = false;
};

// Asks `question` and reads the line typed (`hidden`: not shown as it's typed, for a password); false if nothing can be
// read (no console, or it was closed). The answer has no line end.
bool line(const std::wstring& question, std::wstring& answer, bool hidden = false);

// A yes or no question; Enter alone is `fallback`. False when the console can't be read.
bool yes(const std::wstring& question, bool fallback);

// A numbered menu under `title`; the number picked (1 on), or 0 if nothing can be read
int pick(const std::wstring& title, std::initializer_list<const wchar_t*> options);

// The same password asked twice (`what`: "Password", "New password") until both match; false if nothing can be read
bool new_password(const std::wstring& what, std::wstring& password);

} // namespace vanacore::prompt
