#include "trust.hpp"

#include <vanacore/tls.hpp> // winsock2.h before windows.h

#include <wincrypt.h>

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwctype>
#include <string>
#include <vector>

#include "ini.hpp"
#include "text.hpp"

#pragma comment(lib, "crypt32.lib")

namespace vanacore::trust {
namespace {

constexpr wchar_t kKeysSection[] = L"servers";
constexpr wchar_t kTokensSection[] = L"tokens";
constexpr long long kTokenDays = 30; // LandSandBoat's, when the reply doesn't say

using text::utf8;
using text::wide;

std::wstring lowered(const std::wstring& text)
{
    std::wstring out = text;
    if (!out.empty())
        CharLowerBuffW(out.data(), static_cast<DWORD>(out.size()));
    return out;
}

// Held while a record is read or written: every VanaCore.exe on the machine shares it (auto login starts several)
class Lock {
public:
    Lock() : mutex_(CreateMutexW(nullptr, FALSE, L"Local\\VanaCore.LoginRecord"))
    {
        if (mutex_ != nullptr)
            WaitForSingleObject(mutex_, 10000);
    }
    ~Lock()
    {
        if (mutex_ != nullptr) {
            ReleaseMutex(mutex_);
            CloseHandle(mutex_);
        }
    }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

private:
    HANDLE mutex_;
};

// login\<name> in VanaCore's folder, made (with a UTF-16 byte order mark, so Windows writes it as Unicode) if it isn't
// there
std::wstring record(const std::wstring& dir, const wchar_t* name, bool make)
{
    const std::wstring folder = dir + L"\\login";
    const std::wstring file = folder + L"\\" + name;
    if (make && GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) {
        CreateDirectoryW(folder.c_str(), nullptr);
        const HANDLE handle =
            CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            static const unsigned char kBom[] = {0xFF, 0xFE};
            DWORD written = 0;
            WriteFile(handle, kBom, sizeof(kBom), &written, nullptr);
            CloseHandle(handle);
        }
    }
    return file;
}

// An account's line in trust.ini: a hash of the server and the username, so the file doesn't name the account
std::wstring account_key(const std::wstring& server, const std::wstring& user)
{
    const std::string text = utf8(lowered(server + L"|" + user));
    BYTE hash[32];
    if (!tls::sha256(text.data(), text.size(), hash))
        return {};
    static const wchar_t kHex[] = L"0123456789abcdef";
    std::wstring hex;
    for (int i = 0; i < 12; ++i) {
        hex += kHex[hash[i] >> 4];
        hex += kHex[hash[i] & 15];
    }
    return hex;
}

// `text` sealed for this Windows user (DPAPI), as hex; "" if it can't be
std::wstring seal(std::string text)
{
    DATA_BLOB in{static_cast<DWORD>(text.size()), reinterpret_cast<BYTE*>(text.data())}, out{};
    const bool sealed = CryptProtectData(&in, L"VanaCore trust token", nullptr, nullptr, nullptr,
                                         CRYPTPROTECT_UI_FORBIDDEN, &out) != FALSE;
    SecureZeroMemory(text.data(), text.size());
    if (!sealed)
        return {};
    static const wchar_t kHex[] = L"0123456789abcdef";
    std::wstring hex;
    hex.reserve(out.cbData * 2);
    for (DWORD i = 0; i < out.cbData; ++i) {
        hex += kHex[out.pbData[i] >> 4];
        hex += kHex[out.pbData[i] & 15];
    }
    LocalFree(out.pbData);
    return hex;
}

// seal()'s hex opened; false if it can't be (another Windows user's or PC's, or not hex)
bool unseal(const std::wstring& hex, std::string& text)
{
    if (hex.empty() || hex.size() % 2 != 0)
        return false;
    const auto nibble = [](wchar_t c) { return c >= L'a' ? c - L'a' + 10 : c >= L'A' ? c - L'A' + 10 : c - L'0'; };
    std::vector<BYTE> bytes(hex.size() / 2);
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (!iswxdigit(hex[i * 2]) || !iswxdigit(hex[i * 2 + 1]))
            return false;
        bytes[i] = static_cast<BYTE>(nibble(hex[i * 2]) << 4 | nibble(hex[i * 2 + 1]));
    }
    DATA_BLOB in{static_cast<DWORD>(bytes.size()), bytes.data()}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return false;
    text.assign(reinterpret_cast<const char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return true;
}

} // namespace

std::wstring server_name(const std::wstring& host, std::uint16_t port)
{
    return lowered(host) + L":" + std::to_wstring(port);
}

std::string normalize(const std::string& fingerprint)
{
    std::string text;
    for (const char c : fingerprint)
        if (std::isspace(static_cast<unsigned char>(c)) == 0)
            text += c;
    if (text.size() >= 7 && _strnicmp(text.c_str(), "SHA256:", 7) == 0)
        text.erase(0, 7);
    while (!text.empty() && text.back() == '=')
        text.pop_back();
    return "SHA256:" + text;
}

Verdict judge(const std::string& known, const std::string& presented, const std::string& pinned, bool loopback)
{
    // A key asked for by name stands over the record, and replaces it
    if (!pinned.empty())
        return normalize(pinned) == presented ? Verdict::Remember : Verdict::PinMismatch;
    if (!known.empty() && known == presented)
        return Verdict::Known;
    if (known.empty() || loopback)
        return Verdict::Remember;
    return Verdict::Changed;
}

std::string known_key(const std::wstring& dir, const std::wstring& server)
{
    const Lock lock;
    return utf8(ini_read(record(dir, L"servers.ini", false), kKeysSection, server.c_str()));
}

bool remember_key(const std::wstring& dir, const std::wstring& server, const std::string& key)
{
    const Lock lock;
    return WritePrivateProfileStringW(kKeysSection, server.c_str(), wide(key).c_str(),
                                      record(dir, L"servers.ini", true).c_str()) != FALSE;
}

std::string token(const std::wstring& dir, const std::wstring& server, const std::wstring& user, std::string& key)
{
    key.clear();
    const std::wstring line = account_key(server, user);
    if (line.empty() || user.empty())
        return {};
    const Lock lock;
    const std::wstring file = record(dir, L"trust.ini", false);
    std::string text;
    if (!unseal(ini_read(file, kTokensSection, line.c_str()), text))
        return {};
    // token \n expires \n key
    const size_t first = text.find('\n');
    const size_t second = first == std::string::npos ? std::string::npos : text.find('\n', first + 1);
    if (second == std::string::npos) {
        SecureZeroMemory(text.data(), text.size());
        return {};
    }
    const long long expires = std::strtoll(text.substr(first + 1, second - first - 1).c_str(), nullptr, 10);
    std::string found = text.substr(0, first);
    key = text.substr(second + 1);
    SecureZeroMemory(text.data(), text.size());
    if (expires <= static_cast<long long>(std::time(nullptr))) {
        WritePrivateProfileStringW(kTokensSection, line.c_str(), nullptr, file.c_str()); // it ran out
        SecureZeroMemory(found.data(), found.size());
        key.clear();
        return {};
    }
    return found;
}

bool keep_token(const std::wstring& dir, const std::wstring& server, const std::wstring& user, const std::string& token,
                long long expires, const std::string& key)
{
    const std::wstring line = account_key(server, user);
    if (line.empty() || token.empty())
        return false;
    if (expires <= 0)
        expires = static_cast<long long>(std::time(nullptr)) + kTokenDays * 24 * 60 * 60;
    const std::wstring sealed = seal(token + "\n" + std::to_string(expires) + "\n" + key);
    if (sealed.empty())
        return false;
    const Lock lock;
    return WritePrivateProfileStringW(kTokensSection, line.c_str(), sealed.c_str(),
                                      record(dir, L"trust.ini", true).c_str()) != FALSE;
}

bool drop_token(const std::wstring& dir, const std::wstring& server, const std::wstring& user)
{
    const std::wstring line = account_key(server, user);
    const Lock lock;
    const std::wstring file = record(dir, L"trust.ini", false);
    if (line.empty() || ini_read(file, kTokensSection, line.c_str()).empty())
        return false;
    return WritePrivateProfileStringW(kTokensSection, line.c_str(), nullptr, file.c_str()) != FALSE;
}

std::wstring keys_file(const std::wstring& dir)
{
    return dir + L"\\login\\servers.ini";
}

} // namespace vanacore::trust
