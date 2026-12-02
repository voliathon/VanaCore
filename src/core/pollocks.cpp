#include "pollocks.hpp"

#include <windows.h>

#include "imports.hpp"
#include "log.hpp"

namespace vanacore::pollocks {
namespace {

decltype(&::CreateMutexA) g_create_mutex = nullptr;

// polcore's names made from an address: 'f' or 'b', then 'A' + the high and 'A' + the low 4 bits of its low byte
bool from_address(const char* name)
{
    const auto letter = [](char c) { return c >= 'A' && c <= 'P'; };
    return name != nullptr && (name[0] == 'f' || name[0] == 'b') && letter(name[1]) && letter(name[2]) && name[3] == '\0';
}

HANDLE WINAPI create_mutex(LPSECURITY_ATTRIBUTES security, BOOL owned, LPCSTR name)
{
    return g_create_mutex(security, owned, from_address(name) ? nullptr : name);
}

// polcore.dll (or polcoreEU.dll) as it loads, before its DllMain
void on_polcore(HMODULE module)
{
    if (!imports::hook(module, "KERNEL32.dll", "CreateMutexA", &create_mutex, g_create_mutex)) {
        log::write(L"PlayOnline: polcore's CreateMutexA couldn't be hooked; its locks are shared with the other games on this PC");
        return;
    }
    log::write(L"PlayOnline: polcore's own locks (fOA, bOA, ...) are this game's alone, not shared with other games");
}

} // namespace

void install()
{
    imports::when_loaded(L"polcore.dll", &on_polcore);
    imports::when_loaded(L"polcoreEU.dll", &on_polcore);
}

} // namespace vanacore::pollocks
