#include "relief_pack.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

#include "log.hpp"
#include "zipread.hpp"

namespace vanacore::relief_pack {
namespace {

constexpr std::size_t kMaxZip = 128u << 20; // a part is about 40 MB: well over that is not one of ours
constexpr std::size_t kMaxEntries = 4096;

struct Zip {
    std::wstring name;
    unsigned long long size = 0, written = 0;
};

std::vector<Zip> zips(const std::wstring& from)
{
    std::vector<Zip> out;
    WIN32_FIND_DATAW fd;
    const HANDLE h = FindFirstFileW((from + L"\\*.zip").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
        return out;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            out.push_back({ fd.cFileName, (static_cast<unsigned long long>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow,
                            (static_cast<unsigned long long>(fd.ftLastWriteTime.dwHighDateTime) << 32) |
                                fd.ftLastWriteTime.dwLowDateTime });
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(out.begin(), out.end(), [](const Zip& a, const Zip& b) { return a.name < b.name; });
    return out;
}

// what the folder was unpacked from: each zip's name, size and time, a line each
std::string stamp_of(const std::vector<Zip>& list)
{
    std::string s;
    for (const Zip& z : list) {
        char line[96];
        std::snprintf(line, sizeof line, " %llu %llu\n", z.size, z.written);
        for (wchar_t c : z.name)
            s += static_cast<char>(c < 128 ? c : '?');
        s += line;
    }
    return s;
}

std::string read_file(const std::wstring& path)
{
    std::string out;
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return out;
    char buf[4096];
    DWORD got = 0;
    while (ReadFile(h, buf, sizeof buf, &got, nullptr) && got > 0 && out.size() < (1u << 20))
        out.append(buf, got);
    CloseHandle(h);
    return out;
}

bool write_file(const std::wstring& path, const std::string& data)
{
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    DWORD put = 0;
    const bool ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &put, nullptr) && put == data.size();
    CloseHandle(h);
    return ok;
}

// a pack's file: a plain name (<hash>_<w>x<h>.dds and the rest), no folder, nothing that climbs out of the cache
bool plain_name(const std::string& n)
{
    if (n.empty() || n.size() > 120 || n[0] == '.')
        return false;
    for (char c : n)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-'))
            return false;
    return n.find("..") == std::string::npos;
}

void empty_folder(const std::wstring& dir)
{
    WIN32_FIND_DATAW fd;
    const HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
        return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

// one zip's files into `to`; false (logged) at the first it can't
bool unpack(const std::wstring& zip, const std::wstring& to, unsigned& files)
{
    zipread::Archive a;
    std::string error;
    if (!zipread::open(zip, kMaxZip, kMaxEntries, a, error)) {
        log::write(L"Graphics: Stone Relief: %ls can't be read: %hs", zip.c_str(), error.c_str());
        return false;
    }
    for (const zipread::Entry& e : a.entries) {
        if (e.directory())
            continue;
        if (!plain_name(e.name) || e.symlink()) {
            log::write(L"Graphics: Stone Relief: %ls holds %hs, not a texture pack's file", zip.c_str(), e.name.c_str());
            return false;
        }
        std::string bytes;
        if (!zipread::extract(a, e, bytes, error)) {
            log::write(L"Graphics: Stone Relief: %hs in %ls: %hs", e.name.c_str(), zip.c_str(), error.c_str());
            return false;
        }
        if (!write_file(to + L"\\" + std::wstring(e.name.begin(), e.name.end()), bytes)) {
            log::write(L"Graphics: Stone Relief: couldn't write %hs into %ls", e.name.c_str(), to.c_str());
            return false;
        }
        ++files;
    }
    return true;
}

} // namespace

std::wstring folder(const std::wstring& vanacore_dir)
{
    const std::wstring from = vanacore_dir + L"\\textures\\stone-relief";
    const std::vector<Zip> list = zips(from);
    if (list.empty()) {
        log::write(L"Graphics: Stone Relief: no textures in %ls yet (VanaStore's Downloads page fetches them: /store "
                   L"downloads); the paving is as the texture packs in [graphics] textures have it",
                   from.c_str());
        return {};
    }
    const std::wstring cache = vanacore_dir + L"\\cache";
    const std::wstring to = cache + L"\\stone-relief";
    CreateDirectoryW(cache.c_str(), nullptr);
    CreateDirectoryW(to.c_str(), nullptr);
    const std::wstring stamp_path = to + L"\\.unpacked";
    const std::string stamp = stamp_of(list);
    if (read_file(stamp_path) == stamp)
        return to;
    // new or changed zips: the folder emptied (no file of an older pack left behind) and unpacked again, the stamp last,
    // so one cut short is unpacked again at the next start
    const DWORD t0 = GetTickCount();
    DeleteFileW(stamp_path.c_str());
    empty_folder(to);
    unsigned files = 0;
    for (const Zip& z : list)
        if (!unpack(from + L"\\" + z.name, to, files)) {
            empty_folder(to);
            return {};
        }
    write_file(stamp_path, stamp);
    log::write(L"Graphics: Stone Relief: %u files unpacked from %u zips into %ls (%lu ms)", files,
               static_cast<unsigned>(list.size()), to.c_str(), static_cast<unsigned long>(GetTickCount() - t0));
    return to;
}

} // namespace vanacore::relief_pack
