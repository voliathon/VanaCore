#pragma once

#include <cstdint>

static_assert(sizeof(void*) == 4, "VanaCore must be built for Win32: FFXI is a 32-bit process");

namespace vanacore {

// What VanaCore.exe's own login (login.cpp) hands the game process, which starts the game with it
// (the core's loader.cpp): VanaCore's stand-in for a bootloader such as xiloader.
struct GameLogin {
    std::uint32_t account_id;
    std::uint8_t session_hash[16];  // from the login server; the lobby's packets carry it
    std::uint32_t server_address;   // the server's IPv4 address, in network byte order
    std::uint32_t language;         // PlayOnline's region: 0 Japanese (JP), 1 English (US), 2 European (EU)
    std::uint16_t data_port;        // the lobby's data port (54230)
    std::uint16_t view_port;        // the lobby's view port (54001)
    std::uint32_t lobby_tls;        // 1: the data and view connections are TLS (xiloader 3.0's), else plain
    std::uint32_t hairpin;          // 1: --hairpin: the game's packets for the map server go to the login server's address
    std::uint16_t profile_relay;    // 1: PlayOnline's IRC and profile connections go to the server's xi_profile over
                                    // TLS, and PlayOnline logs in to it (xiloader 2.2's); 0: a stand-in on this machine
    std::uint16_t profile_port;     // xi_profile's profile port (--profileport, 51220); its IRC port is always 51240
    char server_key[64];            // the login server's key ("SHA256:...", tls::key_fingerprint), which the lobby's TLS
                                    // connections must present too; empty: not checked
};

// Passed from VanaCore.exe to VanaCore.Core.dll's VanaCoreInstall export. The launcher writes it
// into the game process; the core copies it before returning.
struct BootInfo {
    std::uint32_t size;       // sizeof(BootInfo), so either side can detect a mismatched build
    std::uint32_t version;    // kBootInfoVersion
    wchar_t install_dir[260]; // folder holding VanaCore.exe, VanaCore.Core.dll, config and logs
    wchar_t settings_ini[260]; // absolute path of vanacore.ini ([client] pol=/ffxi=, [ffxi], [ffxi.registry])
    std::uint32_t attached;   // [client] attached=1: VanaCore.exe stays with the game; mirror the log to the console
    std::uint32_t logged_in;  // 1: VanaCore logged in itself; the game process calls VanaCoreRunGame with `login`
    std::uint32_t retail;     // 1: [client] retail=1 or --retail (client.hpp): PlayOnline as installed
    GameLogin login;
    wchar_t server[256];      // the server's host (--server, else [server] server=); empty for retail
};

inline constexpr std::uint32_t kBootInfoVersion = 9;
inline constexpr char kInstallExport[] = "VanaCoreInstall";

// VanaCore.Core.dll's export that starts the game after VanaCore's own login (BootInfo::logged_in):
// int __stdcall VanaCoreRunGame(). It returns once the game has closed, with the process's exit code.
inline constexpr char kRunGameExport[] = "VanaCoreRunGame";

// VanaCore.exe's first argument when it's the game process of its own login (it runs the game
// through VanaCoreRunGame instead of launching anything).
inline constexpr wchar_t kGameHostArgument[] = L"--vanacore-game";

// Named event the core signals once the game is up (its Direct3D device exists), so VanaCore.exe
// can detach (attached=0). Formatted with the game's process ID.
inline constexpr wchar_t kGameStartedEvent[] = L"Local\\VanaCore.GameStarted.%lu";

// VanaCore.exe's exit codes for a game that never started, for the CatsEyeXI launcher.
inline constexpr int kExitLoginRefused = 3;     // wrong username or password, banned, already logged in
inline constexpr int kExitServerProblem = 4;    // the login server couldn't be reached, or its reply made no sense
inline constexpr int kExitGameStartFailed = 5;  // logged in, but PlayOnline or FFXI couldn't be started
inline constexpr int kExitServerUntrusted = 7;  // the login server's key isn't the one on record (or asked for)

// The game's exit code when VanaCore closed it because the graphics card was lost (a driver timeout): nothing it drew
// could show again (graphics::close_if_lost).
inline constexpr int kExitGraphicsCardLost = 6;

} // namespace vanacore
