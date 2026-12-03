#include "logclean.hpp"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "log.hpp"

namespace vanacore::logclean {
namespace {

constexpr size_t kKeepNewest = 3;   // of each kind, whatever their age
constexpr int kMostDays = 3650;
constexpr ULONGLONG kDay = 864000000000ull; // in a FILETIME's 100 ns

struct File {
    std::wstring name;
    ULONGLONG written = 0;
    ULONGLONG size = 0;
};

std::wstring lowered(std::wstring text)
{
    for (wchar_t& c : text)
        c = static_cast<wchar_t>(std::towlower(c));
    return text;
}

// A file's kind: its name, lowered, with each run of digits made one '#', so every report of a sort is one kind whatever
// its date, time or process id (stats-#-#-#-#.txt, crash-#-#-#_#-#-#-pid#.dmp), and a file with no number is a kind of its own
std::wstring kind_of(const std::wstring& name)
{
    std::wstring kind;
    for (const wchar_t c : name) {
        if (c >= L'0' && c <= L'9') {
            if (kind.empty() || kind.back() != L'#')
                kind += L'#';
        } else {
            kind += c;
        }
    }
    return kind;
}

// Never deleted: the log itself, and the chat logs the player asked to have kept
bool spared(const std::wstring& name)
{
    return name == L"vanacore.log" || name.rfind(L"chatlog.", 0) == 0;
}

void clean(const std::wstring& logs, int days)
{
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN); // (the disk is the game's while it starts)
    std::map<std::wstring, std::vector<File>> kinds;
    WIN32_FIND_DATAW found;
    const HANDLE find = FindFirstFileW((logs + L"*").c_str(), &found);
    if (find == INVALID_HANDLE_VALUE)
        return;
    do {
        if ((found.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY)) != 0)
            continue;
        const std::wstring name = lowered(found.cFileName);
        if (spared(name))
            continue;
        File file;
        file.name = found.cFileName;
        file.written = (static_cast<ULONGLONG>(found.ftLastWriteTime.dwHighDateTime) << 32) | found.ftLastWriteTime.dwLowDateTime;
        file.size = (static_cast<ULONGLONG>(found.nFileSizeHigh) << 32) | found.nFileSizeLow;
        kinds[kind_of(name)].push_back(std::move(file));
    } while (FindNextFileW(find, &found));
    FindClose(find);

    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    const ULONGLONG now = (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    const ULONGLONG age = static_cast<ULONGLONG>(days) * kDay;
    unsigned deleted = 0;
    ULONGLONG bytes = 0;
    for (auto& [kind, files] : kinds) {
        if (files.size() <= kKeepNewest)
            continue;
        std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.written > b.written; });
        for (size_t i = kKeepNewest; i < files.size(); ++i) {
            const File& file = files[i];
            // (one still open, or another game's just deleted, is left: nothing to say about it)
            if (now > file.written && now - file.written > age && DeleteFileW((logs + file.name).c_str()) != 0) {
                ++deleted;
                bytes += file.size;
            }
        }
    }
    if (deleted != 0)
        log::write(L"Logs: %u files last written over %d days ago deleted, %.1f MB ([logging] keep.days; each kind's newest %u, "
                   L"the chat logs and vanacore.log are kept)",
                   deleted, days, static_cast<double>(bytes) / 1048576.0, static_cast<unsigned>(kKeepNewest));
}

} // namespace

void install(const wchar_t* ini, const wchar_t* install_dir)
{
    if (install_dir == nullptr || install_dir[0] == L'\0')
        return;
    const int days = ini != nullptr && ini[0] != L'\0' ? static_cast<int>(GetPrivateProfileIntW(L"logging", L"keep.days", 7, ini)) : 7;
    if (days <= 0)
        return; // 0: every log is kept
    std::wstring logs = install_dir;
    if (logs.back() != L'\\')
        logs += L'\\';
    logs += L"logs\\";
    std::thread(clean, std::move(logs), std::min(days, kMostDays)).detach();
}

} // namespace vanacore::logclean
