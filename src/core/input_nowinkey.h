// keyboard.windowskeyenabled=0 on the game's DirectInput keyboard: DISCL_NOWINKEY, set as the game opens it and again when
// the setting changes. An include unit of input.cpp (its globals and readers are in scope: g_keyboard, windows_key, once).

// keyboard.windowskeyenabled=0: the game's DirectInput keyboard is opened with DISCL_NOWINKEY, as Ashita does it, so
// DirectInput itself keeps the Windows keys from Windows while the game is in front. VanaCore's own low-level hook
// (block_win) can't: with the game in front no key reaches it (seen 2026-11-30: a key sent to the game in front never
// came to win_bind, the same key with another window in front did), so the Start menu opened whatever it did.
SetCooperativeLevelFn g_set_cooperative_level = nullptr;
HWND g_keyboard_window = nullptr; // what the game opened its keyboard with
DWORD g_keyboard_level = 0;
std::atomic<bool> g_logged_nowinkey{false};

DWORD keyboard_level(DWORD level)
{
    const bool can = (level & DISCL_FOREGROUND) != 0 && (level & DISCL_EXCLUSIVE) == 0; // (exclusive has no Windows keys)
    return !windows_key() && can ? level | DISCL_NOWINKEY : level;
}

HRESULT STDMETHODCALLTYPE set_cooperative_level(IDirectInputDevice8A* device, HWND window, DWORD level)
{
    if (device == nullptr || device != g_keyboard)
        return g_set_cooperative_level(device, window, level);
    g_keyboard_window = window;
    g_keyboard_level = level;
    const DWORD ours = keyboard_level(level);
    HRESULT result = g_set_cooperative_level(device, window, ours);
    if (FAILED(result) && ours != level)
        return g_set_cooperative_level(device, window, level);
    if (SUCCEEDED(result) && ours != level)
        once(g_logged_nowinkey, L"the Windows keys are kept from Windows while the game is in front (keyboard.windowskeyenabled=0: "
                                L"the game's DirectInput keyboard has DISCL_NOWINKEY)");
    return result;
}

// keyboard.windowskeyenabled changed while the game runs: the keyboard's level set again (it must be let go for that; out
// of front the game acquires it again as it comes back)
void apply_keyboard_level()
{
    if (g_keyboard == nullptr || g_set_cooperative_level == nullptr || g_keyboard_level == 0)
        return;
    g_keyboard->Unacquire();
    const HRESULT result = g_set_cooperative_level(g_keyboard, g_keyboard_window, keyboard_level(g_keyboard_level));
    g_keyboard->Acquire();
    log::write(L"Input: the game's DirectInput keyboard set again for keyboard.windowskeyenabled=%d (0x%08lX)",
               windows_key() ? 1 : 0, static_cast<unsigned long>(result));
}
