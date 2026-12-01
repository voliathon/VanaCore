#include "freezewatch.hpp"

#include <windows.h>

#include <dbghelp.h>
#include <processsnapshot.h>
#include <psapi.h>
#include <tlhelp32.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <string>
#include <vector>

#include "crash.hpp"
#include "log.hpp"
#include "window.hpp"

namespace vanacore::freezewatch {
namespace {

constexpr std::uint32_t kPoll = 500;
constexpr std::uint32_t kFirst = 10'000;  // ms without a frame: the stacks
constexpr std::uint32_t kSecond = 20'000; // the stacks again, and the dump
constexpr int kStalls = 3;                // reported a session
constexpr std::size_t kThreads = 96;
constexpr std::size_t kStack = 32 * 1024; // of each thread's, from its ESP

std::atomic<std::uint32_t> g_frame{0};   // now_ms() at the last frame
std::atomic<std::uint32_t> g_zone_in{0}; // ... at the last zone-in packet
std::atomic<DWORD> g_thread{0};          // the game's, which draws the frames
std::atomic<bool> g_armed{false};
std::atomic<bool> g_stopped{false};
int g_dumps = 0;
std::wstring g_logs;
bool g_dumped = false;

// Windows 8.1 and up; found up front, as nothing should be loaded once the game has frozen
using CaptureSnapshot = DWORD(WINAPI*)(HANDLE, PSS_CAPTURE_FLAGS, DWORD, HPSS*);
using FreeSnapshot = DWORD(WINAPI*)(HANDLE, HPSS);
CaptureSnapshot g_capture = nullptr;
FreeSnapshot g_free = nullptr;
decltype(&MiniDumpWriteDump) g_write_dump = nullptr;

// Milliseconds the PC has been awake, so a night asleep isn't a freeze. Wraps: only ever subtracted.
std::uint32_t now_ms()
{
    ULONGLONG at = 0;
    QueryUnbiasedInterruptTime(&at);
    return static_cast<std::uint32_t>(at / 10'000);
}

// The modules, read without the loader's lock (a frozen thread may hold it): describe_address would wait for it.
struct Module {
    std::uintptr_t base = 0;
    std::uintptr_t size = 0;
    wchar_t name[64] = {};
};
std::vector<Module> g_modules;

void list_modules()
{
    g_modules.clear();
    static HMODULE handles[512];
    DWORD bytes = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), handles, sizeof(handles), &bytes))
        return;
    const DWORD count = bytes < sizeof(handles) ? bytes / sizeof(HMODULE) : static_cast<DWORD>(std::size(handles));
    for (DWORD i = 0; i < count; ++i) {
        MODULEINFO info{};
        Module module;
        if (!K32GetModuleInformation(GetCurrentProcess(), handles[i], &info, sizeof(info)))
            continue;
        module.base = reinterpret_cast<std::uintptr_t>(info.lpBaseOfDll);
        module.size = info.SizeOfImage;
        K32GetModuleBaseNameW(GetCurrentProcess(), handles[i], module.name, static_cast<DWORD>(std::size(module.name)));
        g_modules.push_back(module);
    }
}

std::wstring place(std::uintptr_t address)
{
    wchar_t text[96];
    for (const Module& module : g_modules) {
        if (address - module.base < module.size) {
            swprintf_s(text, L"%ls+0x%X", module.name, static_cast<unsigned>(address - module.base));
            return text;
        }
    }
    swprintf_s(text, L"0x%08X", static_cast<unsigned>(address));
    return text;
}

// One thread as it stood: its registers and the top of its stack.
CONTEXT g_context;
std::uint32_t g_stack[kStack / 4];
std::size_t g_stack_words = 0;

// Between the suspend and the resume only system calls and a copy: the thread may hold the heap's, the loader's or the
// log's lock, and waiting for one here would freeze the game for good.
bool sample(DWORD id)
{
    const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
    if (thread == nullptr)
        return false;
    bool got = false;
    g_stack_words = 0;
    if (SuspendThread(thread) != static_cast<DWORD>(-1)) {
        g_context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
        MEMORY_BASIC_INFORMATION region{};
        got = GetThreadContext(thread, &g_context) != FALSE;
        if (got && VirtualQuery(reinterpret_cast<const void*>(g_context.Esp), &region, sizeof(region)) != 0 &&
            region.State == MEM_COMMIT && (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0) {
            const std::uintptr_t end = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
            const std::size_t size = end - g_context.Esp < kStack ? end - g_context.Esp : kStack;
            g_stack_words = size / 4;
            std::memcpy(g_stack, reinterpret_cast<const void*>(g_context.Esp), g_stack_words * 4);
        }
        ResumeThread(thread);
    }
    CloseHandle(thread);
    return got;
}

// Addresses as log lines, eight to a line (a line is at most 1024 characters)
void say_places(const wchar_t* what, const std::vector<std::uintptr_t>& places)
{
    std::wstring line;
    for (std::size_t i = 0; i < places.size(); ++i) {
        line += L" " + place(places[i]);
        if ((i + 1) % 8 == 0 || i + 1 == places.size()) {
            log::write_from_crash(L"Freeze watch:   %ls%ls", what, line.c_str());
            line.clear();
        }
    }
}

// The sample's frames, followed through EBP
std::vector<std::uintptr_t> frames()
{
    std::vector<std::uintptr_t> out;
    std::uint32_t at = g_context.Ebp;
    while (out.size() < 32 && at >= g_context.Esp && (at & 3) == 0) {
        const std::size_t word = (at - g_context.Esp) / 4;
        if (word + 1 >= g_stack_words)
            break;
        out.push_back(g_stack[word + 1]);
        if (g_stack[word] <= at)
            break;
        at = g_stack[word];
    }
    return out;
}

// The return addresses in the sample's stack, nearest the top first; old ones among them
std::vector<std::uintptr_t> returns(std::size_t max)
{
    std::vector<std::uintptr_t> out;
    for (std::size_t i = 0; i < g_stack_words && out.size() < max; ++i)
        if (crash::return_address(g_stack[i]))
            out.push_back(g_stack[i]);
    return out;
}

void say_thread(DWORD id, bool game)
{
    if (!sample(id))
        return;
    log::write_from_crash(L"Freeze watch: thread %lu%ls at %ls", id, game ? L" (the game's)" : L"",
                          place(g_context.Eip).c_str());
    if (game)
        say_places(L"stack", frames());
    say_places(L"on the stack", returns(game ? 48 : 12));
}

void say_threads()
{
    list_modules();
    const DWORD game = g_thread.load();
    say_thread(game, true);
    const HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (list == INVALID_HANDLE_VALUE)
        return;
    std::size_t said = 0;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Thread32First(list, &entry); more && said < kThreads; more = Thread32Next(list, &entry)) {
        if (entry.th32OwnerProcessID != GetCurrentProcessId() || entry.th32ThreadID == game ||
            entry.th32ThreadID == GetCurrentThreadId())
            continue;
        say_thread(entry.th32ThreadID, false);
        ++said;
    }
    CloseHandle(list);
}

BOOL CALLBACK is_snapshot(PVOID, const PMINIDUMP_CALLBACK_INPUT input, PMINIDUMP_CALLBACK_OUTPUT output)
{
    if (input->CallbackType == IsProcessSnapshotCallback)
        output->Status = S_FALSE; // it's a snapshot: nothing for MiniDumpWriteDump to suspend
    return TRUE;
}

void write_dump(HPSS snapshot)
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t name[96];
    swprintf_s(name, L"\\freeze-%04u-%02u-%02u_%02u-%02u-%02u-pid%lu.dmp", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
               t.wSecond, GetCurrentProcessId());
    const std::wstring path = g_logs + name;
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        log::write_from_crash(L"Freeze watch: couldn't create %ls (error %lu)", path.c_str(), GetLastError());
        return;
    }
    const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpWithDataSegs | MiniDumpWithCodeSegs | MiniDumpWithHandleData |
                                                 MiniDumpWithUnloadedModules | MiniDumpWithIndirectlyReferencedMemory |
                                                 MiniDumpWithProcessThreadData | MiniDumpWithThreadInfo |
                                                 MiniDumpIgnoreInaccessibleMemory);
    MINIDUMP_CALLBACK_INFORMATION callback{&is_snapshot, nullptr};
    const BOOL written = g_write_dump(snapshot, GetCurrentProcessId(), file, type, nullptr, nullptr, &callback);
    const DWORD error = GetLastError();
    CloseHandle(file);
    if (written) {
        log::write_from_crash(L"Freeze watch: dump written to %ls", path.c_str());
        return;
    }
    DeleteFileW(path.c_str());
    log::write_from_crash(L"Freeze watch: writing %ls failed (0x%08lX)", path.c_str(), error);
}

// The dump is of a snapshot of the process, not of the process: MiniDumpWriteDump in the process it dumps stops every
// other thread and then wants locks they may hold, and a stall that would have passed would never.
void dump()
{
    if (g_dumps <= 0 || g_dumped)
        return;
    g_dumped = true;
    if (g_capture == nullptr || g_free == nullptr || g_write_dump == nullptr) {
        log::write_from_crash(L"Freeze watch: no dump: this Windows has no process snapshots (8.1 and up)");
        return;
    }
    const auto flags = static_cast<PSS_CAPTURE_FLAGS>(
        PSS_CAPTURE_VA_CLONE | PSS_CAPTURE_HANDLES | PSS_CAPTURE_HANDLE_NAME_INFORMATION |
        PSS_CAPTURE_HANDLE_BASIC_INFORMATION | PSS_CAPTURE_HANDLE_TYPE_SPECIFIC_INFORMATION | PSS_CAPTURE_THREADS |
        PSS_CAPTURE_THREAD_CONTEXT | PSS_CREATE_USE_VM_ALLOCATIONS | PSS_CREATE_RELEASE_SECTION);
    HPSS snapshot = nullptr;
    const DWORD error = g_capture(GetCurrentProcess(), flags, CONTEXT_ALL, &snapshot);
    if (error != ERROR_SUCCESS) {
        log::write_from_crash(L"Freeze watch: no dump: the snapshot failed (error %lu)", error);
        return;
    }
    write_dump(snapshot);
    g_free(GetCurrentProcess(), snapshot);
}

// Nothing here sends the window a message: that would wait for the frozen thread.
bool excused()
{
    const HWND window = window::handle();
    if (window == nullptr || !IsWindow(window) || IsIconic(window) || IsDebuggerPresent())
        return true;
    GUITHREADINFO info{};
    info.cbSize = sizeof(info);
    if (!GetGUIThreadInfo(g_thread.load(), &info))
        return false;
    if ((info.flags & (GUI_INMOVESIZE | GUI_INMENUMODE | GUI_SYSTEMMENUMODE | GUI_POPUPMENUMODE)) != 0)
        return true;
    wchar_t name[16] = {};
    return info.hwndActive != nullptr && GetClassNameW(info.hwndActive, name, static_cast<int>(std::size(name))) != 0 &&
           std::wcscmp(name, L"#32770") == 0; // a message box or a file dialog
}

void say_stall(std::uint32_t now, std::uint32_t quiet)
{
    DWORD front = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &front);
    log::write_from_crash(L"Freeze watch: no frame for %.1f s, %.1f s after the last zone-in packet; the window %ls messages, "
                          L"%ls",
                          quiet / 1000.0, (now - g_zone_in.load()) / 1000.0,
                          IsHungAppWindow(window::handle()) ? L"isn't taking" : L"takes",
                          front == GetCurrentProcessId() ? L"in front" : L"not in front");
}

// A stall being watched, from one look to the next
struct Stall {
    std::uint32_t since = 0; // quiet from here at the earliest
    std::uint32_t seen = 0;  // the last frame looked at
    int stage = 0;           // 1 the stacks said, 2 said again
    int reported = 0;        // this session
};

void look(Stall& stall, std::uint32_t now, bool held)
{
    const std::uint32_t beat = g_frame.load();
    if (beat != stall.seen) {
        if (stall.stage != 0)
            log::write_from_crash(L"Freeze watch: frames again, after about %.1f s", (now - stall.since) / 1000.0);
        stall.seen = stall.since = beat;
        stall.stage = 0;
        return;
    }
    if (!g_armed.load() || !log::enabled() || stall.stage == 2 || (stall.stage == 0 && stall.reported >= kStalls))
        return;
    if (stall.stage == 0 && (held || excused())) {
        stall.since = now;
        return;
    }
    const std::uint32_t quiet = now - stall.since;
    if (quiet < (stall.stage == 0 ? kFirst : kSecond))
        return;
    if (stall.stage++ == 0)
        ++stall.reported;
    say_stall(now, quiet);
    say_threads();
    if (stall.stage == 2)
        dump();
}

DWORD WINAPI watch(void*)
{
    Stall stall;
    std::uint32_t last = stall.since = now_ms();
    while (!g_stopped.load()) {
        Sleep(kPoll);
        const std::uint32_t now = now_ms();
        if (!g_stopped.load())
            look(stall, now, now - last > kPoll * 6); // held: this thread didn't run either (the process was stopped)
        last = now_ms(); // a report's own time isn't the process held
    }
    return 0;
}

} // namespace

void install(const wchar_t* install_dir, int dumps)
{
    g_dumps = dumps;
    g_logs = std::wstring(install_dir) + L"\\logs";
    if (dumps > 0) {
        if (const HMODULE dbghelp = LoadLibraryW(L"dbghelp.dll"))
            g_write_dump = reinterpret_cast<decltype(&MiniDumpWriteDump)>(GetProcAddress(dbghelp, "MiniDumpWriteDump")); // cppcheck-suppress resourceLeak ; kept
        const HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
        g_capture = reinterpret_cast<CaptureSnapshot>(GetProcAddress(kernel, "PssCaptureSnapshot"));
        g_free = reinterpret_cast<FreeSnapshot>(GetProcAddress(kernel, "PssFreeSnapshot"));
    }
    if (const HANDLE thread = CreateThread(nullptr, 0, &watch, nullptr, 0, nullptr))
        CloseHandle(thread);
}

void frame()
{
    g_thread.store(GetCurrentThreadId(), std::memory_order_relaxed);
    g_frame.store(now_ms(), std::memory_order_relaxed);
}

void zone_in()
{
    g_zone_in = now_ms();
    g_armed = true;
}

void stop()
{
    g_stopped = true;
}

} // namespace vanacore::freezewatch
