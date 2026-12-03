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

// PlayOnline's "only one copy" check ([client] retail=1): pol.exe creates a mutex named after the region
// ("PlayOnlineUS", JP's "PlayOnline", EU's its own), and when one exists already (error 183) it says so, brings the
// PlayOnline that has it to the front and exits with code 0 within a couple of milliseconds, so a second PlayOnline
// never showed a window. As with FFXI's mutex above, every copy is handed one of its own.
//
// pol.exe reaches the Unicode calls through pointers it fills itself (the Unicode layer's, not an import table), so
// these are detours on the functions rather than import hooks.
decltype(&CreateMutexW) g_create_mutex_w = nullptr;
decltype(&FindWindowW) g_find_window = nullptr;
decltype(&FindWindowExW) g_find_window_ex = nullptr;

bool is_pol_single_copy(LPCWSTR name)
{
    return name != nullptr && !IS_INTRESOURCE(name) &&
           (_wcsicmp(name, L"PlayOnline") == 0 || _wcsicmp(name, L"PlayOnlineUS") == 0 || _wcsicmp(name, L"PlayOnlineEU") == 0);
}

HANDLE WINAPI create_mutex_w(LPSECURITY_ATTRIBUTES attributes, BOOL owner, LPCWSTR name)
{
    if (!is_pol_single_copy(name))
        return g_create_mutex_w(attributes, owner, name);
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true))
        log::write(L"PlayOnline: its single-copy mutex \"%ls\" is made unnamed, so another PlayOnline can run beside "
                   L"this one",
                   name);
    const HANDLE mutex = g_create_mutex_w(attributes, owner, nullptr);
    SetLastError(ERROR_SUCCESS); // not ERROR_ALREADY_EXISTS, whatever the last call left
    return mutex;
}

// PlayOnline's windows, by class: pol.exe looks for one of its mask class ("PlayOnlineMaskUS", ...) before it makes its
// own and gives up if one is there, and for one of its main class ("PlayOnlineUS", ...) to bring that copy to the
// front. It waits for its own mask window afterwards, so the answer can't simply be "none": this process's own windows
// are given, another copy's never are. Each PlayOnline then finds nothing at the start and its own after that.
HWND WINAPI find_window(LPCWSTR class_name, LPCWSTR title)
{
    if (class_name == nullptr || IS_INTRESOURCE(class_name) || g_find_window_ex == nullptr ||
        _wcsnicmp(class_name, L"PlayOnline", 10) != 0)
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
        log::write(L"PlayOnline: a look for a window of class \"%ls\" is answered with this copy's own windows alone, so "
                   L"another PlayOnline can run beside this one",
                   class_name);
    return nullptr;
}

// FFXiMain.dll looks for windows by class through FindWindowA (its own "FFXiClass", PlayOnline's) and posts to the
// thread that owns the one found. As the game ends, PlayOnline closes behind it only if it finds a WM_QUIT the game left
// (app.dll: "Viewer is quit. Because this game posting 'WM_QUIT' message."); with several clients up only the first
// PlayOnline closed (Windower's too), most likely because the first window of the class was another client's and the
// quit went there (FFXiMain is packed, so not read; inferred). As with pol.exe's look above, only this process's
// windows are given.
decltype(&FindWindowA) g_find_window_a = nullptr;
decltype(&FindWindowExA) g_find_window_ex_a = nullptr;

bool is_game_class(LPCSTR name)
{
    return name != nullptr && !IS_INTRESOURCE(name) &&
           (_stricmp(name, "FFXiClass") == 0 || _strnicmp(name, "PlayOnline", 10) == 0);
}

HWND WINAPI find_window_a(LPCSTR class_name, LPCSTR title)
{
    if (g_find_window_ex_a == nullptr || !is_game_class(class_name))
        return g_find_window_a(class_name, title);
    const DWORD self = GetCurrentProcessId();
    bool other = false;
    for (HWND window = nullptr; (window = g_find_window_ex_a(nullptr, window, class_name, title)) != nullptr;) {
        DWORD owner = 0;
        GetWindowThreadProcessId(window, &owner);
        if (owner == self)
            return window;
        other = true;
    }
    static std::atomic<int> logged{0};
    if (other && logged.fetch_add(1) < 4)
        log::write(L"Game: a look for a window of class \"%hs\" found only another client's; answered with none, as "
                   L"that one isn't this client's",
                   class_name);
    return nullptr;
}

void on_ffximain(HMODULE module)
{
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    g_find_window_ex_a = user32 != nullptr
                             ? reinterpret_cast<decltype(&FindWindowExA)>(GetProcAddress(user32, "FindWindowExA"))
                             : nullptr;
    if (g_find_window_ex_a == nullptr ||
        !imports::hook(module, "USER32.dll", "FindWindowA", &find_window_a, g_find_window_a))
        log::write(L"Game: FFXiMain's FindWindowA couldn't be hooked; with several clients up, another client's "
                   L"window can be taken for this one's");
}

template <typename Function> bool detour_export(const wchar_t* dll, const char* name, Function hook, Function& original)
{
    HMODULE module = GetModuleHandleW(dll);
    if (module == nullptr)
        module = LoadLibraryW(dll);
    const auto function = module != nullptr ? reinterpret_cast<Function>(GetProcAddress(module, name)) : nullptr;
    return function != nullptr && imports::detour_auto(function, hook, original);
}

void install_pol_single_copy()
{
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 == nullptr)
        user32 = LoadLibraryW(L"user32.dll");
    g_find_window_ex = user32 != nullptr
                           ? reinterpret_cast<decltype(&FindWindowExW)>(GetProcAddress(user32, "FindWindowExW"))
                           : nullptr;
    const bool mutex = detour_export(L"kernel32.dll", "CreateMutexW", &create_mutex_w, g_create_mutex_w);
    const bool window = g_find_window_ex != nullptr && detour_export(L"user32.dll", "FindWindowW", &find_window, g_find_window);
    if (!mutex || !window)
        log::write(L"PlayOnline: its \"only one copy\" check can't be answered (not patched:%ls%ls): a second PlayOnline "
                   L"won't start beside this one",
                   mutex ? L"" : L" CreateMutexW", window ? L"" : L" FindWindowW");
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
    imports::when_loaded(L"FFXiMain.dll", &on_ffximain);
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
