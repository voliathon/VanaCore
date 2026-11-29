#pragma once

#include <cstdint>
#include <string>

// What VanaCore keeps of a login server between starts, in its folder's login\ (as xiloader 3.0 keeps it in
// %APPDATA%\xiloader): the key each server presented (servers.ini), held to on every later connection as ssh's
// known_hosts are, and this computer's trust tokens (trust.ini, sealed for the Windows user), each of which stands in for
// an account's one-time password for 30 days. Every VanaCore.exe on the machine shares them, one at a time.
namespace vanacore::trust {

// What to make of the key a server presented
enum class Verdict {
    Known,       // the key on record
    Remember,    // trusted, and to be put on record: the first seen, a server on this machine, or the one asked for
    Changed,     // not the key on record
    PinMismatch, // not the key [server] fingerprint= (--fingerprint) asks for
};

// What a server's record is filed under: its name as given, lowercased, and the login port ("host:54231")
std::wstring server_name(const std::wstring& host, std::uint16_t port);

// A fingerprint as a player may have typed it ("sha256:ab+c/=", spaces) as fingerprints compare: "SHA256:ab+c/"
std::string normalize(const std::string& fingerprint);

// `known` is the record's key ("" none), `pinned` the one asked for ("" none). Without a pin, a server on this machine
// (127.x) is never refused, so a server of one's own being set up again isn't in the way.
Verdict judge(const std::string& known, const std::string& presented, const std::string& pinned, bool loopback);

// The key on record for the server (server_name), "" none. `dir` is VanaCore's folder.
std::string known_key(const std::wstring& dir, const std::wstring& server);

// Puts `key` on record for the server; false if the record can't be written
bool remember_key(const std::wstring& dir, const std::wstring& server, const std::string& key);

// This computer's trust token for the account on the server, and the server key it was given by; "" none (one that has
// run out is dropped)
std::string token(const std::wstring& dir, const std::wstring& server, const std::wstring& user, std::string& key);

// Keeps the token the server gave (`expires`: Unix time, 0 for 30 days from now), bound to its key; false if it
// can't be kept
bool keep_token(const std::wstring& dir, const std::wstring& server, const std::wstring& user, const std::string& token,
                long long expires, const std::string& key);

// The account's token dropped; true if there was one
bool drop_token(const std::wstring& dir, const std::wstring& server, const std::wstring& user);

// The record's files, for messages: login\servers.ini
std::wstring keys_file(const std::wstring& dir);

} // namespace vanacore::trust
