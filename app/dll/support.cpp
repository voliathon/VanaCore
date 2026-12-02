// The Logs tab's Package Support Files (support.h), and the zip it's written as: deflate (fixed Huffman codes, LZ77 over
// a 32 KB window) and the zip's headers. (zipread.cpp reads zips; nothing else in the App writes one.)
#include "support.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <regex>

#include "../../src/core/zipread.hpp" // (crc32)

namespace vcapp::support {

namespace {

constexpr unsigned long long kMostBytes = 256ull << 20; // a file bigger than this is passed over (it's read whole)
constexpr unsigned long long kRecent = 3ull * 24 * 60 * 60 * 10000000; // 3 days, in FILETIME's 100 ns
constexpr int kWindow = 32768, kHash = 1 << 15, kChain = 32, kLongest = 258; // deflate's window, its hash table, the chain tried, the longest match

// --- deflate -----------------------------------------------------------------------------------------------------------

class Bits {
public:
    explicit Bits(std::string& out) : out_(out) {}
    void put(std::uint32_t value, int count)
    {
        acc_ |= value << n_;
        n_ += count;
        for (; n_ >= 8; n_ -= 8, acc_ >>= 8)
            out_.push_back(static_cast<char>(acc_ & 0xFF));
    }
    // a Huffman code goes in most significant bit first
    void code(std::uint32_t code, int count)
    {
        std::uint32_t r = 0;
        for (int i = 0; i < count; ++i, code >>= 1)
            r = (r << 1) | (code & 1);
        put(r, count);
    }
    void flush()
    {
        if (n_ > 0)
            out_.push_back(static_cast<char>(acc_ & 0xFF));
        acc_ = 0, n_ = 0;
    }

private:
    std::string& out_;
    std::uint32_t acc_ = 0;
    int n_ = 0;
};

// the fixed codes' literal/length symbol
void symbol(Bits& bits, int s)
{
    if (s <= 143)
        bits.code(0x30 + s, 8);
    else if (s <= 255)
        bits.code(0x190 + s - 144, 9);
    else if (s <= 279)
        bits.code(s - 256, 7);
    else
        bits.code(0xC0 + s - 280, 8);
}

void match(Bits& bits, int length, int distance)
{
    static const int kLenBase[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const int kLenExtra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const int kDistBase[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const int kDistExtra[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    int i = 0;
    while (i < 28 && kLenBase[i + 1] <= length)
        ++i;
    symbol(bits, 257 + i);
    if (kLenExtra[i] > 0)
        bits.put(length - kLenBase[i], kLenExtra[i]);
    int j = 0;
    while (j < 29 && kDistBase[j + 1] <= distance)
        ++j;
    bits.code(j, 5);
    if (kDistExtra[j] > 0)
        bits.put(distance - kDistBase[j], kDistExtra[j]);
}

// `data` as raw deflate: one block of the fixed codes, greedy matches from hash chains (32 tried at most)
std::string deflate(const std::string& data)
{
    const auto* d = reinterpret_cast<const unsigned char*>(data.data());
    const std::size_t n = data.size();
    std::string out;
    out.reserve(n / 3 + 64);
    Bits bits(out);
    bits.put(1, 1); // the last block
    bits.put(1, 2); // fixed codes
    std::vector<int> head(kHash, -1), prev(kWindow, -1);
    const auto hash = [d](std::size_t i) { return ((d[i] << 10) ^ (d[i + 1] << 5) ^ d[i + 2]) & (kHash - 1); };
    const auto insert = [&](std::size_t i) {
        const int h = hash(i);
        prev[i & (kWindow - 1)] = head[h];
        head[h] = static_cast<int>(i);
    };
    std::size_t i = 0;
    while (i < n) {
        std::size_t best = 0, distance = 0;
        if (i + 3 <= n) {
            const std::size_t most = std::min<std::size_t>(kLongest, n - i);
            int p = head[hash(i)];
            for (int tries = kChain; p >= 0 && static_cast<std::size_t>(p) < i && i - p <= kWindow && tries > 0; --tries) {
                std::size_t len = 0;
                while (len < most && d[p + len] == d[i + len])
                    ++len;
                if (len > best) {
                    best = len, distance = i - p;
                    if (len == most)
                        break;
                }
                p = prev[p & (kWindow - 1)];
            }
            insert(i);
        }
        if (best >= 3) {
            match(bits, static_cast<int>(best), static_cast<int>(distance));
            for (std::size_t k = 1; k < best; ++k)
                if (i + k + 3 <= n)
                    insert(i + k);
            i += best;
        } else {
            symbol(bits, d[i++]);
        }
    }
    symbol(bits, 256); // the block's end
    bits.flush();
    return out;
}

// --- the zip -----------------------------------------------------------------------------------------------------------

void u16(std::string& s, unsigned v)
{
    s.push_back(static_cast<char>(v & 0xFF)), s.push_back(static_cast<char>((v >> 8) & 0xFF));
}
void u32(std::string& s, std::uint32_t v)
{
    u16(s, v & 0xFFFF), u16(s, v >> 16);
}

std::string utf8(const std::wstring& w)
{
    if (w.empty())
        return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring wide(const std::string& s, UINT page)
{
    if (s.empty())
        return {};
    const int size = MultiByteToWideChar(page, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(size, L'\0');
    MultiByteToWideChar(page, 0, s.data(), static_cast<int>(s.size()), out.data(), size);
    return out;
}

class Zip {
public:
    // an entry: its name (forward slashes), its bytes, when it was written
    void add(const std::wstring& name, const std::string& data, FILETIME written)
    {
        const std::string packed = deflate(data);
        const bool stored = packed.size() >= data.size();
        const std::string& body = stored ? data : packed;
        FILETIME local{};
        WORD date = 0x21, time = 0; // (1 Jan 1980)
        if (FileTimeToLocalFileTime(&written, &local))
            FileTimeToDosDateTime(&local, &date, &time);
        const std::string path = utf8(name);
        const std::uint32_t crc = vanacore::zipread::crc32(data.data(), data.size()), at = static_cast<std::uint32_t>(out_.size());
        const auto header = [&](std::string& s, bool central) {
            u32(s, central ? 0x02014B50 : 0x04034B50);
            if (central)
                u16(s, 20); // made by: 2.0, DOS
            u16(s, 20);     // needs 2.0
            u16(s, 0x0800); // the name's UTF-8
            u16(s, stored ? 0 : 8);
            u16(s, time), u16(s, date);
            u32(s, crc), u32(s, static_cast<std::uint32_t>(body.size())), u32(s, static_cast<std::uint32_t>(data.size()));
            u16(s, static_cast<unsigned>(path.size())), u16(s, 0);
            if (central) {
                u16(s, 0), u16(s, 0), u16(s, 0); // comment, disk, internal attributes
                u32(s, 0), u32(s, at);           // external attributes, the local header
            }
            s += path;
        };
        header(out_, false);
        out_ += body;
        header(central_, true);
        ++count_;
    }

    bool write(const std::wstring& file, std::wstring& error)
    {
        std::string end;
        u32(end, 0x06054B50);
        u16(end, 0), u16(end, 0), u16(end, count_), u16(end, count_);
        u32(end, static_cast<std::uint32_t>(central_.size())), u32(end, static_cast<std::uint32_t>(out_.size()));
        u16(end, 0);
        const HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            error = L"Couldn't write " + file + L" (Windows error " + std::to_wstring(GetLastError()) + L"): is it open somewhere?";
            return false;
        }
        bool ok = true;
        for (const std::string* part : {&out_, &central_, &end}) {
            DWORD wrote = 0;
            ok = ok && WriteFile(h, part->data(), static_cast<DWORD>(part->size()), &wrote, nullptr) && wrote == part->size();
        }
        CloseHandle(h);
        if (!ok) {
            error = L"Couldn't write " + file + L": is the disk full?";
            DeleteFileW(file.c_str());
        }
        return ok;
    }

private:
    std::string out_, central_;
    unsigned count_ = 0;
};

// --- what goes in ------------------------------------------------------------------------------------------------------

// `path`'s bytes, read while the game may still be writing it; false when it can't be read (or is too big)
bool read(const std::wstring& path, std::string& out, FILETIME& written)
{
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(h, &size) && static_cast<unsigned long long>(size.QuadPart) <= kMostBytes && GetFileTime(h, nullptr, nullptr, &written);
    if (ok) {
        out.assign(static_cast<std::size_t>(size.QuadPart), '\0');
        DWORD got = 0;
        ok = out.empty() || ReadFile(h, out.data(), static_cast<DWORD>(out.size()), &got, nullptr);
        out.resize(got);
    }
    CloseHandle(h);
    return ok;
}

bool ends_with(const std::wstring& s, const wchar_t* tail)
{
    const std::size_t n = wcslen(tail);
    return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, tail) == 0;
}

bool recent(FILETIME written)
{
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    const auto value = [](FILETIME t) { return (static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return value(now) < value(written) + kRecent;
}

// The files in `folder` (not its folders), their names
std::vector<std::wstring> files_in(const std::wstring& folder)
{
    std::vector<std::wstring> out;
    WIN32_FIND_DATAW found{};
    const HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &found);
    if (find == INVALID_HANDLE_VALUE)
        return out;
    do {
        if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0)
            out.push_back(found.cFileName);
    } while (FindNextFileW(find, &found));
    FindClose(find);
    std::sort(out.begin(), out.end());
    return out;
}

// A settings file's text without its login lines (user, username, pass, password: commented out or not), as UTF-8
// (vanacore.ini is UTF-16; an account's file is plain)
std::string without_logins(const std::string& bytes)
{
    std::wstring text;
    if (bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF && static_cast<unsigned char>(bytes[1]) == 0xFE)
        text.assign(reinterpret_cast<const wchar_t*>(bytes.data() + 2), (bytes.size() - 2) / 2);
    else
        text = wide(bytes.compare(0, 3, "\xEF\xBB\xBF") == 0 ? bytes.substr(3) : bytes, CP_UTF8);
    static const std::wregex kLogin(L"^\\s*[;#]*\\s*(user(name)?|pass(word)?)\\s*=", std::regex::icase);
    std::wstring out;
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find(L'\n', at);
        if (end == std::wstring::npos)
            end = text.size();
        std::wstring line = text.substr(at, end - at);
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        if (!std::regex_search(line, kLogin))
            out += line + L"\n";
        at = end + 1;
    }
    return utf8(out);
}

} // namespace

bool package(const std::wstring& dir, const std::vector<std::wstring>& settings, const std::wstring& zip, std::wstring& error)
{
    Zip out;
    std::string data;
    FILETIME written{};
    // logs\: the .log files always, the stats .csv/.txt files from the last 3 days, never the chat logs (chatlog.*:
    // everything said in game, tells too)
    for (const std::wstring& name : files_in(dir + L"\\logs")) {
        if (_wcsnicmp(name.c_str(), L"chatlog.", 8) == 0)
            continue;
        const bool log = ends_with(name, L".log"), stats = ends_with(name, L".csv") || ends_with(name, L".txt");
        if ((log || stats) && read(dir + L"\\logs\\" + name, data, written) && (log || recent(written)))
            out.add(L"vanacore/logs/" + name, data, written);
    }
    // the boot scripts
    for (const std::wstring& name : files_in(dir + L"\\scripts"))
        if (ends_with(name, L".txt") && read(dir + L"\\scripts\\" + name, data, written))
            out.add(L"vanacore/scripts/" + name, data, written);
    // the settings files, by their place in VanaCore's folder (a private server's is servers\<id>\vanacore.ini)
    std::vector<std::wstring> done;
    for (const std::wstring& file : settings) {
        std::wstring name = file.size() > dir.size() + 1 && _wcsnicmp(file.c_str(), (dir + L"\\").c_str(), dir.size() + 1) == 0
                                ? file.substr(dir.size() + 1)
                                : file.substr(file.find_last_of(L"\\/") + 1);
        std::replace(name.begin(), name.end(), L'\\', L'/');
        const bool seen = std::any_of(done.begin(), done.end(), [&](const std::wstring& d) { return _wcsicmp(d.c_str(), name.c_str()) == 0; });
        if (seen || !read(file, data, written))
            continue;
        done.push_back(name);
        out.add(L"vanacore/" + name, without_logins(data), written);
    }
    CreateDirectoryW(zip.substr(0, zip.find_last_of(L'\\')).c_str(), nullptr);
    return out.write(zip, error);
}

} // namespace vcapp::support
