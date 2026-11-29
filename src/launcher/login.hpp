#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace vanacore::login {

// A bootloader version, as the login server checks it (major.minor).
using Version = std::array<int, 3>;

// The version VanaCore reports first: xiloader 3.0.0's protocol. A LandSandBoat login server wants 2.0.x until
// 2026-02-12, 2.1.x (trust tokens) to 2026-09-26, 2.2.x (the profile server) to 2026-11-05, then 3.0.x (the lobby's
// data and view over TLS). The login only differs in 2.1's optional fields, which VanaCore always sends.
inline constexpr Version kVersion = {3, 0, 0};

// The login server's port (xiloader's --authport)
inline constexpr std::uint16_t kAuthPort = 54231;

// True for a version whose protocol VanaCore speaks (2.x, 3.x)
bool speaks(const Version& version);

// True if the lobby's data and view connections are TLS for this version (3.0 and up), else plain
inline bool lobby_tls(const Version& version)
{
    return version[0] >= 3;
}

// True if the server has its own PlayOnline profile server (xi_profile) for this version (2.2 and up): PlayOnline's
// connections go to it over TLS and PlayOnline logs in to it, else a stand-in on this machine answers them
inline bool profile_relay(const Version& version)
{
    return version[0] > 2 || (version[0] == 2 && version[1] >= 2);
}

// "2.0.1" (or "2.0", its patch 0) as a version; false if it isn't one (each part 0-255).
bool parse_version(const std::wstring& text, Version& version);

// What a request asks of the login server: xiloader's menu, as LandSandBoat's login server numbers it
enum class Command : int {
    Nothing = 0x00,         // nothing; the version is still checked (and refused with a message if it's wrong)
    LogIn = 0x10,
    CreateAccount = 0x20,
    ChangePassword = 0x30,  // with the one-time password, if the account has one
    CreateTotp = 0x31,      // a one-time password's secret for an authenticator app; on once VerifyTotp has a code
    RemoveTotp = 0x32,      // with a one-time password or the recovery code
    NewRecoveryCode = 0x33, // the same
    VerifyTotp = 0x34,      // the app's first code: one-time passwords are on from then, and the recovery code comes back
};

// The server's result codes
enum class Code : int {
    None = -1, // no result: the server's own message, or no reply
    Fail = 0x00, // a suspended or banned account
    LoggedIn = 0x01,
    Wrong = 0x02, // wrong username, password or one-time password
    Created = 0x03,
    Taken = 0x04,
    PasswordChanged = 0x06,
    PasswordNotChanged = 0x07,
    CreationOff = 0x08,
    NotCreated = 0x09,
    AlreadyLoggedIn = 0x0A,
    VersionUnsupported = 0x0B,
    TotpCreated = 0x10,
    TotpVerified = 0x11, // VerifyTotp's, and NewRecoveryCode's
    TotpRemoved = 0x12,
    TrustRefused = 0x13, // the trust token was refused and no one-time password came with it
};

struct Request {
    Command command = Command::LogIn;
    std::wstring user;
    std::wstring password;
    std::wstring otp;          // the one-time password (RemoveTotp and NewRecoveryCode: or the recovery code); "" none
    std::wstring new_password; // ChangePassword's
    // LogIn: this computer's trust token for the account (it stands in for the one-time password), sent only to a
    // server presenting `trust_key`, the key it was given by
    std::string trust_token;
    std::string trust_key;
    bool trust_this_computer = false; // LogIn with a one-time password: ask for a trust token

    void wipe(); // the passwords and the token, zeroed
};

enum class Outcome {
    LoggedIn,
    Done,          // an account request the server carried out (an account made, a password changed, ...)
    Refused,       // the server said no: wrong username or password, banned, already logged in, ...
    ServerProblem, // it couldn't be reached, or its reply made no sense
    Untrusted,     // its key isn't the one on record (or asked for): nothing was sent
};

struct Result {
    Outcome outcome = Outcome::ServerProblem;
    Code code = Code::None;
    std::wstring message; // for the player when it isn't LoggedIn
    bool no_reply = false; // the server took the request and sent nothing back (Command::Nothing's answer)
    std::uint32_t account_id = 0;
    std::uint8_t session_hash[16] = {};
    Version version = {}; // the version reported (the one the server took, when it answered)
    std::string server_key; // the key the server presented ("SHA256:...")
    std::string trust_token;   // LogIn with trust_this_computer: the server's token for this computer
    long long trust_expires = 0; // when it runs out (Unix time); 0 if the server didn't say (LandSandBoat: 30 days)
    std::wstring totp_uri;       // CreateTotp: otpauth://totp/...
    std::wstring recovery_code;  // VerifyTotp, NewRecoveryCode: removes the one-time password without a code

    void wipe(); // the token and the recovery code, zeroed
};

// The login server: its name (for TLS, and the key's record), its address (network byte order) and port
struct Server {
    std::wstring host;
    std::uint32_t address = 0;
    std::uint16_t port = kAuthPort;
    unsigned long timeout_ms = 15000; // for each send and receive
};

// Asked of the key a server presents (key_fingerprint) before anything is sent to it: true to go on, else false with
// the reason in `message`. None: every key goes.
using KeyCheck = std::function<bool(const std::string& key, std::wstring& message)>;

// Resolves `server` (a host name or an IPv4 address) into `address` (network byte order); false,
// with the reason in `message`, if it can't.
bool resolve(const std::wstring& server, std::uint32_t& address, std::wstring& message);

// Sends `request` to the login server as xiloader does (TLS, one JSON request, one JSON reply). The server's
// certificate is self-signed: `check` is asked about its key instead. With `negotiate`, a server that refuses
// `version` for another VanaCore speaks (its message names it) is asked again with that.
Result send(const Server& server, const Request& request, const Version& version, bool negotiate,
            const KeyCheck& check);

// A JSON value of a --json file's object: a string, a number or a bool (true is 1); anything else is Other
struct Field {
    enum class Kind { String, Number, Bool, Other } kind = Kind::Other;
    std::wstring text;
    double number = 0;
};

// `text`'s top-level members, if it's a JSON object; false if it isn't one
bool parse_object(const std::string& text, std::vector<std::pair<std::string, Field>>& members);

} // namespace vanacore::login
