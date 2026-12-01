// keyboard.windowskeyenabled=0: a Windows key kept from Windows still reads as down to addons. An include unit of input.cpp
// (g_win_blocked, g_di_win, windows_key and g_self are in scope).
//
// A key a low-level keyboard hook keeps (block_win here, or DirectInput's own for DISCL_NOWINKEY where it doesn't read raw
// input) never reaches Windows' key state, so an addon polling GetAsyncKeyState (a keybind bar shown while the key is held:
// Masi, 2026-12-01) saw nothing. Lua finds the two functions with GetProcAddress, from LuaJIT in this DLL, and gets these.

decltype(&GetProcAddress) g_own_get_proc_address = nullptr;
std::atomic<bool> g_logged_win_state{false};

bool win_kept_down(int vk)
{
    if ((vk != VK_LWIN && vk != VK_RWIN) || windows_key())
        return false;
    const unsigned bit = vk == VK_LWIN ? 1u : 2u;
    const HWND game = window::handle();
    return ((g_win_blocked | g_di_win) & bit) != 0 && game != nullptr && GetForegroundWindow() == game;
}

SHORT with_kept(SHORT real, int vk)
{
    if (real < 0 || !win_kept_down(vk))
        return real;
    once(g_logged_win_state, L"a Windows key kept from Windows reads as down to an addon (Windows' own key state hasn't it)");
    return static_cast<SHORT>(real | 0x8000);
}

SHORT WINAPI addon_async_key_state(int vk)
{
    return with_kept(GetAsyncKeyState(vk), vk);
}

SHORT WINAPI addon_key_state(int vk)
{
    return with_kept(GetKeyState(vk), vk);
}

FARPROC WINAPI own_get_proc_address(HMODULE module, LPCSTR name)
{
    const FARPROC found = g_own_get_proc_address(module, name);
    if (found == reinterpret_cast<FARPROC>(&GetAsyncKeyState))
        return reinterpret_cast<FARPROC>(&addon_async_key_state);
    if (found == reinterpret_cast<FARPROC>(&GetKeyState))
        return reinterpret_cast<FARPROC>(&addon_key_state);
    return found;
}

void addon_key_state_hook()
{
    if (!imports::hook(g_self, "KERNEL32.dll", "GetProcAddress", &own_get_proc_address, g_own_get_proc_address))
        log::write(L"Input: addons' GetAsyncKeyState can't be watched: a Windows key kept from Windows may not read as down");
}
