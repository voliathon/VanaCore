#include "session.hpp"

#include <windows.h>

#include <vanacore/boot_info.hpp>

#include <atomic>
#include <cstdio>
#include <cwchar>

#include "imports.hpp"
#include "log.hpp"

namespace vanacore::session {
namespace {

bool g_attached = false;
decltype(&CreateMutexA) g_create_mutex = nullptr;

// FFXi.dll's "only one copy" check: it creates a mutex named "Final Fantasy XI" and, if one exists (error 183), goes
// down its "already running" path, which needs PlayOnline's interface and faults without it. Ashita and Windower hand
// every copy a mutex of its own, so several clients run side by side; VanaCore does the same.
HANDLE WINAPI create_mutex(LPSECURITY_ATTRIBUTES attributes, BOOL owner, LPCSTR name)
{
    if (name == nullptr || _stricmp(name, "Final Fantasy XI") != 0)
        return g_create_mutex(attributes, owner, name);
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true))
        log::write(L"Game start: FFXI's single-copy mutex \"%hs\" is made unnamed, so another client can run beside this one",
                   name);
    const HANDLE mutex = g_create_mutex(attributes, owner, nullptr);
    SetLastError(ERROR_SUCCESS); // not ERROR_ALREADY_EXISTS, whatever the last call left
    return mutex;
}

// PlayOnline's "only one copy" check ([client] retail=1): before pol.exe makes its mask window it looks for one of
// the same class with FindWindowW ("PlayOnlineMaskUS", JP's "PlayOnlineMask", EU's "PlayOnlineMaskEU") and gives up at
// once if one is there, so a second PlayOnline exited within a millisecond and no window ever appeared. pol.exe waits
// for its own window of that class afterwards, so the answer can't simply be "none": this process's own window is
// given, another copy's never is. Each PlayOnline then finds nothing at the start and its own after that. pol.exe
// reaches FindWindowW through a pointer it fills itself (the Unicode layer's, not an import table), so the detour is
// on the function.
decltype(&FindWindowW) g_find_window = nullptr;
decltype(&FindWindowExW) g_find_window_ex = nullptr;

bool is_pol_mask(LPCWSTR class_name)
{
    return class_name != nullptr && _wcsnicmp(class_name, L"PlayOnlineMask", 14) == 0;
}

HWND WINAPI find_window(LPCWSTR class_name, LPCWSTR title)
{
    if (!is_pol_mask(class_name) || g_find_window_ex == nullptr)
        return g_find_window(class_name, title);
    const DWORD self = GetCurrentProcessId();
    for (HWND window = nullptr; (window = g_find_window_ex(nullptr, window, class_name, title)) != nullptr;) {
        DWORD owner = 0;
        GetWindowThreadProcessId(window, &owner);
        if (owner == self)
            return window;
    }
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true))
        log::write(L"PlayOnline: its \"only one copy\" check (a window of class %ls) is answered with this copy's own "
                   L"windows alone, so another PlayOnline can run beside this one",
                   class_name);
    return nullptr;
}

void install_pol_single_copy()
{
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 == nullptr)
        user32 = LoadLibraryW(L"user32.dll");
    const auto find = user32 != nullptr
                          ? reinterpret_cast<decltype(&FindWindowW)>(GetProcAddress(user32, "FindWindowW"))
                          : nullptr;
    g_find_window_ex = user32 != nullptr
                           ? reinterpret_cast<decltype(&FindWindowExW)>(GetProcAddress(user32, "FindWindowExW"))
                           : nullptr;
    if (find == nullptr || g_find_window_ex == nullptr || !imports::detour_auto(find, &find_window, g_find_window))
        log::write(L"PlayOnline: its \"only one copy\" check can't be answered (FindWindowW not patched): a second "
                   L"PlayOnline won't start beside this one");
}

void on_module(HMODULE module)
{
    if (!imports::is_windows_module(module))
        imports::hook(module, "KERNEL32.dll", "CreateMutexA", &create_mutex, g_create_mutex);
}

} // namespace

void install(bool attached, bool retail)
{
    g_attached = attached;
    imports::for_each_module(&on_module);
    if (retail)
        install_pol_single_copy(); // PlayOnline's own check, in pol.exe; the CatsEyeXI client has no viewer to make one
}

void game_started()
{
    static std::atomic<bool> done{false};
    if (done.exchange(true))
        return;
    wchar_t name[64];
    swprintf_s(name, kGameStartedEvent, GetCurrentProcessId());
    // Opens VanaCore.exe's event, or creates it if VanaCore.exe hasn't yet. The handle stays open
    // so the event outlives this call either way.
    const HANDLE event = CreateEventW(nullptr, TRUE, FALSE, name);
    if (event != nullptr)
        SetEvent(event);
    if (g_attached) {
        log::write(L"Game started");
        return;
    }
    // The game (xiloader runs it inside pol.exe) shares VanaCore.exe's console: let go of it, so
    // the window can close and closing it can't end the game. The bootloader's later console
    // output goes nowhere; attached=1 keeps it.
    FreeConsole();
    log::write(L"Game started; detached from the console (attached=0)");
}

} // namespace vanacore::session
