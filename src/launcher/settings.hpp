#pragma once

#include <cstdint>
#include <string>

namespace vanacore {

inline constexpr wchar_t kDefaultServer[] = L"server.catseyexi.com";

// What Windower starts pol.exe with: /game eAZcFcB turns on FFXI's quick start button
inline constexpr wchar_t kDefaultRetailArgs[] = L"/game eAZcFcB";

// vanacore.ini next to VanaCore.exe, or the file --ini names (the launcher's per account). Every key is optional; relative
// paths are from VanaCore.exe's folder. [client] pol= and ffxi= are read by VanaCore.Core (game_files.cpp), [ffxi] and
// [ffxi.registry] by registry.cpp; with retail=1 pol= and ffxi= are not used (retail.pol= picks the pol.exe to start).
struct Settings {
    std::wstring bootloader; // [client] bootloader= a bootloader (xiloader) to start the game; default: none,
                             //                   VanaCore logs in itself (login.cpp)
    bool attached = false;   // [client] attached=   1: stay with the game (closing VanaCore closes it)
    bool autoclose = false;  // [client] autoclose=  1: close the window when the game exits normally
    bool retail = false;     // [client] retail=     1: PlayOnline as installed (retail, Steam): no login, bootloader or [server];
                             //                   pol.exe from the registry (playonline.hpp) is started with VanaCore.Core in it
    std::wstring retail_region; // [client] retail.region= jp, us or eu; default: the first install the registry has
    std::wstring retail_args;   // [client] retail.args=   pol.exe's arguments; default /game eAZcFcB (FFXI's quick start button)
    std::wstring retail_pol; // [client] retail.pol= PlayOnline's folder in place of the registry's; empty: the registry's
    std::wstring pol;        // [client] pol=   PlayOnline's folder (VanaCore.Core loads it; --diagnose looks at it), absolute
    std::wstring ffxi;       // [client] ffxi=  FINAL FANTASY XI's, the same; empty: the registry's install
    std::wstring server;     // [server] server=     default: server.catseyexi.com
    std::wstring user;       // [server] user=       the login's (--user); with a bootloader, empty: it asks
    std::wstring password;   // [server] password=   the login's (--password); never log it
    std::wstring login_version; // [server] loginversion= the version VanaCore's login reports (2.0.1);
                                //                        default: its own, 3.0.0
    std::uint16_t auth_port = 0; // [server] authport=   the login server's port (xiloader's --authport); 0: 54231
    std::uint16_t data_port = 0; // [server] dataport=   the lobby's data port; 0: 54230
    std::uint16_t view_port = 0; // [server] viewport=   the lobby's view port; 0: 54001
    std::uint16_t profile_port = 0; // [server] profileport= the server's PlayOnline profile server's port (2.2 and
                                    //                     up); 0: 51220
    std::wstring fingerprint;    // [server] fingerprint= the key the login server must present (SHA256:...); default: the
                                 //                      one on record (login\servers.ini), the first seen kept
    bool hairpin = false;        // [server] hairpin=1   xiloader's hairpin fix: the map server's packets go to the login
                                 //                      server's address (a server on this network naming its public one)
    // From --json only (xiloader's settings file)
    std::wstring otp;            // "otp": the one-time password
    std::wstring language;       // "language": JP, US or EU (0, 1 or 2), as --lang
    bool trust = false;          // "trust_this_computer": a one-time password asks for a trust token without asking
};

// `ini`'s settings (vanacore.ini, or --ini's). The bootloader path comes back absolute and normalised, or empty.
Settings load_settings(const std::wstring& vanacore_dir, const std::wstring& ini);

} // namespace vanacore
