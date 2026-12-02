#include "install.hpp"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <vector>

#include "playonline.hpp"
#include "report.hpp"

namespace vanacore::install {
namespace {

using out::kGrey;
using out::kRed;
using out::kYellow;

const wchar_t* const kPolcore[3] = {L"viewer\\com\\polcore.dll", L"viewer\\com\\polcore.dll", L"viewer\\com\\polcoreeu.dll"};

// The code VanaCore's loader finds in polcore (loader.cpp, loader_playonline.h), what it's for, and its bytes (-1 is any)
struct Code {
    const wchar_t* name = nullptr;
    std::vector<int> bytes;
};
const Code kCode[] = {
    {L"its connection lock", {0x8B, 0x56, 0x2C, 0x8B, 0x46, 0x28, 0x8B, 0x4E, 0x24, 0x52, 0x50, 0x51}},
    {L"its connection", {0x81, 0xC6, 0x38, 0x03, 0x00, 0x00, 0x83, 0xC4, 0x04, 0x81, 0xFE}},
    {L"the profile server's port", {0x66, 0xC7, 0x46, 0x26, 0x14, 0xC8, 0x88, 0x46, 0x09, 0x8D, 0x46, 0x24}},
    {L"the profile server's port (2)", {0x66, 0xC7, 0x05, -1, -1, -1, -1, 0x14, 0xC8}}, // any build's (#13)
    {L"its IRC cipher", {0x6A, 0x01, 0x52, 0x8D, 0x43, 0x08, 0x57, 0x8D, 0x4C, 0x24, 0x1C, 0x50, 0x51, 0xE8}},
};

bool is_file(const std::wstring& path)
{
    const DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

void good(const std::wstring& line)
{
    out::say(stdout, L"  " + line, kGrey);
}

void bad(const std::wstring& line)
{
    out::say(stderr, L"  " + line, kRed);
}

bool contains(const std::uint8_t* begin, size_t size, const std::vector<int>& bytes)
{
    if (bytes.empty() || size < bytes.size())
        return false;
    for (size_t i = 0; i + bytes.size() <= size; ++i) {
        size_t j = 0;
        while (j < bytes.size() && (bytes[j] < 0 || begin[i + j] == bytes[j]))
            ++j;
        if (j == bytes.size())
            return true;
    }
    return false;
}

// Whether `bytes` are in the executable sections of the module loaded at `base`
bool in_code(const std::uint8_t* base, const std::vector<int>& bytes)
{
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE)
        return false;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE)
        return false;
    const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section)
        if ((section->Characteristics & IMAGE_SCN_MEM_EXECUTE) != 0 &&
            contains(base + section->VirtualAddress, section->Misc.VirtualSize, bytes))
            return true;
    return false;
}

// polcore, loaded and looked through for the code the loader patches; said. It's packed (its code unpacks as it
// loads), so it's loaded for real, as xiloader's --diagnose does: not for a run that goes on to start the game.
bool check_polcore(const std::wstring& dll)
{
    const HMODULE module = LoadLibraryExW(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (module == nullptr) {
        bad(L"polcore: " + dll + L" couldn't be loaded (error " + std::to_wstring(GetLastError()) + L").");
        return false;
    }
    const auto* base = reinterpret_cast<const std::uint8_t*>(module);
    std::wstring missing;
    for (const Code& code : kCode)
        if (!in_code(base, code.bytes))
            missing += std::wstring(missing.empty() ? L"" : L", ") + code.name;
    FreeLibrary(module);
    if (!missing.empty()) {
        bad(L"polcore: " + dll + L" isn't a PlayOnline VanaCore knows (not found: " + missing + L").");
        return false;
    }
    good(L"polcore: " + dll + L", a PlayOnline VanaCore knows.");
    return true;
}

// PlayOnline's folder for its messages (pub\homeNN, made at login with a profile server) can be written to; a warning
// if not (the game still starts)
void check_writable(const std::wstring& pol)
{
    const DWORD attributes = GetFileAttributesW((pol + L"\\pub").c_str());
    const bool has_pub = attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const std::wstring pub = has_pub ? pol + L"\\pub" : pol;
    const std::wstring probe = pub + L"\\vanacore-write-check.tmp";
    const HANDLE file = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        out::say(stderr,
                 L"  " + pub + L" can't be written to (error " + std::to_wstring(GetLastError()) +
                     L"): PlayOnline's messages from a server's profile server can't be kept.",
                 kYellow);
        return;
    }
    CloseHandle(file);
    good(pub + L" can be written to.");
}

} // namespace

bool check(const Settings& settings, std::uint32_t region)
{
    const std::uint32_t at = region < 3 ? region : 1;
    const auto name = playonline::name(static_cast<playonline::Region>(at));
    out::say(stdout, std::wstring(L"PlayOnline (") + name + L") and FINAL FANTASY XI on this computer:", kGrey);
    playonline::Install install;
    const bool registered = playonline::installed(static_cast<playonline::Region>(at), install);
    const std::wstring pol = !settings.pol.empty() ? settings.pol : registered ? install.pol : L"";
    const std::wstring ffxi = !settings.ffxi.empty() ? settings.ffxi : registered ? install.ffxi : L"";
    bool fine = true;
    if (pol.empty()) {
        bad(std::wstring(L"PlayOnline: no [client] pol=, and no PlayOnline ") + name +
            L" install in the registry. Set pol= in the settings file, or --lang to the region installed.");
        fine = false;
    } else {
        const std::wstring dll = pol + L"\\" + kPolcore[at];
        good(L"PlayOnline: " + pol + (settings.pol.empty() ? L" (the registry's)" : L" ([client] pol=)"));
        if (!is_file(dll)) {
            bad(L"polcore: " + dll + L" isn't there.");
            fine = false;
        } else {
            fine = check_polcore(dll);
            check_writable(pol);
        }
    }
    if (ffxi.empty()) {
        bad(std::wstring(L"FINAL FANTASY XI: no [client] ffxi=, and no install in the registry."));
        return false;
    }
    std::wstring absent;
    for (const wchar_t* file : {L"FFXi.dll", L"FFXiMain.dll"})
        if (!is_file(ffxi + L"\\" + file))
            absent += std::wstring(absent.empty() ? L"" : L", ") + file;
    if (!absent.empty()) {
        bad(L"FINAL FANTASY XI: " + ffxi + L" hasn't " + absent + L".");
        return false;
    }
    good(L"FINAL FANTASY XI: " + ffxi + (settings.ffxi.empty() ? L" (the registry's)" : L" ([client] ffxi=)"));
    return fine;
}

std::uint32_t installed_region(std::uint32_t region)
{
    playonline::Install install;
    if (playonline::installed(static_cast<playonline::Region>(region < 3 ? region : 1), install))
        return region;
    for (const playonline::Region other : {playonline::Region::US, playonline::Region::EU, playonline::Region::JP})
        if (playonline::installed(other, install)) {
            out::say(stdout, std::wstring(L"Using the PlayOnline ") + playonline::name(other) + L" install (no --lang).",
                     kGrey);
            return static_cast<std::uint32_t>(other);
        }
    return region;
}

} // namespace vanacore::install
