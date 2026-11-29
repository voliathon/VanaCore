#include "polviewer.hpp"

#include <winsock2.h>
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "imports.hpp"
#include "log.hpp"
#include "scan.hpp"

namespace vanacore::polviewer {
namespace {

// polcore's function that hands out its table of functions: `*out = &table; return 0` (`pop ebp; ret 8` ends the one before).
// The table's address is the last 4 bytes of the pattern's "C7 00" (mov [eax], imm32).
constexpr char kTableGetter[] = "5D C2 08 00 55 8B EC 8B 45 0C C7 00";
constexpr std::ptrdiff_t kTableAt = 12;
// The table's entries for the member limit's switch: its setter (`mov eax,[esp+4]; mov [flag],eax; ret`) and getter
// (`mov eax,[flag]; ret`). 1 is up to 20 members, 0 PlayOnline's 4.
constexpr std::size_t kSetterAt = 0x10CC;
constexpr std::size_t kGetterAt = 0x10C8;

// PlayOnline's top-page server, and its ports (51304; JP's 51300)
constexpr std::uint8_t kTopServer[4] = {202, 67, 54, 55};
constexpr std::uint16_t kTopPorts[2] = {51304, 51300};
// The page sent in place of its first: a timer that goes to FINAL FANTASY XI at once
constexpr char kGamePage[] = "HTTP/1.1 200 OK\r\n"
                             "Content-Length: 68\r\n"
                             "\r\n"
                             "<pml><body><timer href=\"gameto:1\" enable=\"1\" delay=\"0\"></body></pml>";
constexpr int kGamePageSize = static_cast<int>(sizeof(kGamePage) - 1);
static_assert(kGamePageSize == 39 + 68, "Content-Length must be the body's");

// app.dll's frame wait while PlayOnline's window isn't in front: 12 x SleepEx(16, ...), about 0.2 s a frame on top of the
// usual wait. The 16 (push 10h) is the third byte; 0 makes each a SleepEx(0), as Windower's "Prevent POL background
// throttling" does.
constexpr char kBackgroundWait[] = "53 6A 10 FF 15 ?? ?? ?? ?? 83 6D EC 01 75 EA 57";
constexpr std::ptrdiff_t kWaitAt = 2;

using Recv = int(WINAPI*)(SOCKET socket, char* data, int size, int flags);
Recv g_recv = nullptr;
std::atomic<bool> g_fast{false}; // the page is still to replace

bool in_module(HMODULE module, std::uintptr_t address, std::size_t size)
{
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    return address >= base && address + size <= base + nt->OptionalHeader.SizeOfImage;
}

// polcore.dll (or polcoreEU.dll) as it loads, before its DllMain: the switch is in its zeroed data, which nothing else sets
void on_polcore(HMODULE module)
{
    const std::uintptr_t site = scan::find(module, kTableGetter);
    const std::uintptr_t table = scan::operand(site, kTableAt);
    if (site == 0 || !in_module(module, table, kSetterAt + 4)) {
        log::write(L"PlayOnline: polcore's table wasn't found; the member list stays at 4 accounts");
        return;
    }
    const auto setter = *reinterpret_cast<const std::uintptr_t*>(table + kSetterAt);
    const auto getter = *reinterpret_cast<const std::uintptr_t*>(table + kGetterAt);
    const auto* set = reinterpret_cast<const std::uint8_t*>(setter);
    const auto* get = reinterpret_cast<const std::uint8_t*>(getter);
    // Both must be the switch's, on the same flag
    const bool known = in_module(module, setter, 10) && in_module(module, getter, 6) &&
                       std::memcmp(set, "\x8B\x44\x24\x04\xA3", 5) == 0 && set[9] == 0xC3 && get[0] == 0xA1 &&
                       get[5] == 0xC3 && std::memcmp(set + 5, get + 1, 4) == 0;
    if (!known) {
        log::write(L"PlayOnline: polcore's member limit switch isn't where it was (table+0x%X); the member list stays at 4 accounts",
                   static_cast<unsigned>(kSetterAt));
        return;
    }
    reinterpret_cast<void(__cdecl*)(int)>(setter)(1);
    log::write(L"PlayOnline: the member list takes up to 20 accounts ([client] retail.accounts)");
}

// app.dll (or appEU.dll) as it loads, before its DllMain
void on_app(HMODULE module)
{
    const std::uintptr_t site = scan::find(module, kBackgroundWait);
    auto* wait = reinterpret_cast<std::uint8_t*>(site + kWaitAt);
    DWORD old = 0;
    if (site == 0 || *wait != 0x10 || !VirtualProtect(wait, 1, PAGE_EXECUTE_READWRITE, &old)) {
        log::write(L"PlayOnline: app.dll's background wait wasn't found; PlayOnline slows down out of focus as usual");
        return;
    }
    *wait = 0;
    VirtualProtect(wait, 1, old, &old);
    FlushInstructionCache(GetCurrentProcess(), wait, 1);
    log::write(L"PlayOnline: runs at full speed in the background ([client] retail.background)");
}

bool from_top_server(SOCKET socket)
{
    sockaddr_in peer{};
    int size = sizeof(peer);
    if (getpeername(socket, reinterpret_cast<sockaddr*>(&peer), &size) != 0 || peer.sin_family != AF_INET)
        return false;
    if (std::memcmp(&peer.sin_addr, kTopServer, sizeof(kTopServer)) != 0)
        return false;
    const std::uint16_t port = ntohs(peer.sin_port);
    return port == kTopPorts[0] || port == kTopPorts[1];
}

int WINAPI recv_fast(SOCKET socket, char* data, int size, int flags)
{
    if (g_fast.load(std::memory_order_relaxed) && size >= kGamePageSize && (flags & MSG_PEEK) == 0 &&
        from_top_server(socket) && g_fast.exchange(false)) {
        std::memcpy(data, kGamePage, kGamePageSize);
        log::write(L"PlayOnline: logged in; straight to FINAL FANTASY XI ([client] retail.fastlogin)");
        return kGamePageSize;
    }
    return g_recv(socket, data, size, flags);
}

void on_winsock(HMODULE module)
{
    if (g_recv != nullptr)
        return;
    const auto function = reinterpret_cast<Recv>(GetProcAddress(module, "recv"));
    if (function == nullptr || !imports::detour_auto(function, &recv_fast, g_recv)) {
        g_fast = false;
        log::write(L"PlayOnline: winsock's recv couldn't be patched; fast login is off for this start");
        return;
    }
    log::write(L"PlayOnline: fast login on: the first page after logging in starts FINAL FANTASY XI");
}

} // namespace

void install(const wchar_t* ini)
{
    const bool has_ini = ini != nullptr && ini[0] != L'\0';
    if (!has_ini || GetPrivateProfileIntW(L"client", L"retail.accounts", 1, ini) != 0) {
        imports::when_loaded(L"polcore.dll", &on_polcore);
        imports::when_loaded(L"polcoreEU.dll", &on_polcore);
    }
    if (!has_ini || GetPrivateProfileIntW(L"client", L"retail.background", 1, ini) != 0) {
        imports::when_loaded(L"app.dll", &on_app);
        imports::when_loaded(L"appEU.dll", &on_app);
    }
    if (!has_ini || GetPrivateProfileIntW(L"client", L"retail.fastlogin", 1, ini) != 0) {
        g_fast = true;
        imports::when_loaded(L"ws2_32.dll", &on_winsock);
    }
}

} // namespace vanacore::polviewer
