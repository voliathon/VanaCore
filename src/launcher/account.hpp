#pragma once

#include <cstdint>
#include <string>

#include "login.hpp"

// VanaCore.exe's login as xiloader 3.0 has it: the server held to its key, one-time passwords (asked for in the console
// when the server wants one) and trust tokens, and, with no username or password to log in with, xiloader's menu
// (log in, make an account, change a password, set up or remove a one-time password, stop trusting this computer).
namespace vanacore::account {

struct Options {
    std::wstring dir;     // VanaCore's folder: the login record (trust.hpp)
    login::Server server; // the login server: its name, address and port
    login::Version version = login::kVersion;
    bool negotiate = true; // a server that refuses `version` for another VanaCore speaks is asked again with that
    std::wstring user;
    std::wstring password;
    std::wstring otp;       // --otp: the one-time password; asked for when it's needed and not given
    bool trust = false;     // --trust: a one-time password asks for a trust token without asking the player
    std::string pinned_key; // [server] fingerprint= (--fingerprint): the key the server must present

    void wipe();
};

enum class End {
    LoggedIn,
    Quit,          // the menu's Exit: nothing to start
    Refused,       // the server said no
    ServerProblem, // it couldn't be reached, or made no sense
    Untrusted,     // its key isn't the one on record or asked for
};

// Logs in, into `result` (its message when it didn't): straight in with a username and password, asking for the
// one-time password if the server wants one; without them, xiloader's menu, when the player can be asked.
End log_in(Options& options, login::Result& result);

// --diagnose: the login server and the lobby's ports looked at, without logging in. The exit code.
int diagnose(const Options& options, std::uint16_t data_port, std::uint16_t view_port, std::uint16_t profile_port);
// (it says nothing of the verdict: --diagnose's install check goes with it)

} // namespace vanacore::account
