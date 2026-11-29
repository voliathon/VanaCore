#include "account.hpp"

#include <vanacore/tls.hpp> // winsock2.h before windows.h

#include <vanacore/boot_info.hpp>

#include <ctime>
#include <memory>
#include <string>

#include "prompt.hpp"
#include "report.hpp"
#include "trust.hpp"

namespace vanacore::account {
namespace {

using login::Code;
using login::Command;
using login::Outcome;
using login::Request;
using login::Result;

constexpr int kOtpTries = 3; // one-time passwords asked for after the first refusal, at most

std::wstring ascii(const std::string& text)
{
    return std::wstring(text.begin(), text.end());
}

std::wstring record_name(const Options& options)
{
    return trust::server_name(options.server.host, options.server.port);
}

bool loopback(const Options& options)
{
    return (ntohl(options.server.address) >> 24) == 127;
}

// The record's key for the server replaced by `presented`, said
void remember(const Options& options, const std::string& known, const std::string& presented)
{
    if (known.empty())
        out::say(stdout, L"First login to " + options.server.host + L" from this VanaCore: its key, " + ascii(presented) +
                             L", is kept (login\\servers.ini), and later logins are held to it.",
                 out::kGrey);
    else
        out::say(stdout, L"The login server's key is now " + ascii(presented) +
                             (options.pinned_key.empty() ? L" (a server on this machine)." : L" ([server] fingerprint=)."),
                 out::kYellow);
    if (!trust::remember_key(options.dir, record_name(options), presented))
        out::say(stderr, L"VanaCore: couldn't keep the server's key in " + trust::keys_file(options.dir) +
                             L" (is the folder writable?).", out::kRed);
}

// A key that isn't the one on record: refused, unless the player, warned, takes it
bool changed_key(const Options& options, const std::string& known, const std::string& presented, std::wstring& message)
{
    out::say(stderr, L"The login server's key has changed! On record: " + ascii(known) + L"; now: " + ascii(presented) + L".",
             out::kRed);
    out::show(stderr, L"Something between this computer and the server may be pretending to be it, to take your password. "
                      L"Or the server has a new key (its staff would have said so).", out::kRed);
    if (prompt::interactive()) {
        const prompt::Session session;
        if (prompt::yes(L"Log in with the new key, and keep it from now on? Only if the server says it has a new key.",
                        false)) {
            out::note(L"the player took the server's new key");
            if (!trust::remember_key(options.dir, record_name(options), presented))
                out::say(stderr, L"VanaCore: couldn't keep the new key in " + trust::keys_file(options.dir) + L".",
                         out::kRed);
            return true;
        }
    }
    message = L"The login server's key isn't the one on record, so nothing was sent to it. If the server has a new key, "
              L"start VanaCore with --fingerprint " + ascii(presented) + L" (or set [server] fingerprint=), or take the "
              L"server's line out of " + trust::keys_file(options.dir) + L".";
    return false;
}

// xiloader 3.0's check of the server's key, before anything is sent: the first key seen is kept, later ones are held to
// it (or to [server] fingerprint=)
bool check_key(const Options& options, const std::string& presented, std::wstring& message)
{
    const std::string known = trust::known_key(options.dir, record_name(options));
    switch (trust::judge(known, presented, options.pinned_key, loopback(options))) {
    case trust::Verdict::Known:
        return true;
    case trust::Verdict::Remember:
        if (known != presented)
            remember(options, known, presented);
        return true;
    case trust::Verdict::PinMismatch:
        message = L"The login server's key, " + ascii(presented) + L", isn't the one asked for (" +
                  ascii(trust::normalize(options.pinned_key)) + L": [server] fingerprint= or --fingerprint), so nothing "
                  L"was sent to it.";
        return false;
    case trust::Verdict::Changed:
    default:
        return changed_key(options, known, presented, message);
    }
}

End end_of(const Result& result)
{
    switch (result.outcome) {
    case Outcome::LoggedIn:
        return End::LoggedIn;
    case Outcome::Untrusted:
        return End::Untrusted;
    case Outcome::ServerProblem:
        return End::ServerProblem;
    default:
        return End::Refused;
    }
}

// One request to the server, held to its key; the version it took is used from then on
Result request(Options& options, const Request& asked)
{
    Result result = login::send(options.server, asked, options.version, options.negotiate,
                                [&](const std::string& key, std::wstring& message) {
                                    return check_key(options, key, message);
                                });
    if (result.code != Code::None) {
        options.version = result.version;
        options.negotiate = false;
    }
    return result;
}

// The login's trust token kept, said
void keep_trust(const Options& options, const Request& asked, const Result& result)
{
    if (result.trust_token.empty())
        return;
    if (!trust::keep_token(options.dir, record_name(options), asked.user, result.trust_token, result.trust_expires,
                           result.server_key)) {
        out::say(stderr, L"VanaCore: couldn't keep this computer's trust token (login\\trust.ini).", out::kRed);
        return;
    }
    const long long now = static_cast<long long>(std::time(nullptr));
    const long long days = result.trust_expires > now ? (result.trust_expires - now) / 86400 : 30;
    out::say(stdout, L"This computer is trusted for the account for " + std::to_wstring(days) +
                         (days == 1 ? L" day" : L" days") + L": no one-time password till then.", out::kGreen);
}

// The one-time password asked for, and whether to trust this computer; false if none was given
bool ask_otp(const Options& options, Request& asked)
{
    if (!prompt::line(L"One-time password (Enter to stop):", asked.otp) || asked.otp.empty())
        return false;
    asked.trust_this_computer =
        options.trust || prompt::yes(L"Trust this computer for 30 days (no one-time password till then)?", false);
    return true;
}

// A login, asking the player for a one-time password when the server wants one (after a refusal that may be for it, or
// a trust token it no longer takes), a few times at most
End log_in_asking(Options& options, Request& asked, Result& result)
{
    if (asked.trust_token.empty())
        asked.trust_token = trust::token(options.dir, record_name(options), asked.user, asked.trust_key);
    asked.trust_this_computer = asked.trust_this_computer || (options.trust && !asked.otp.empty());
    for (int tries = 0;; ++tries) {
        result = request(options, asked);
        if (result.outcome == Outcome::LoggedIn) {
            keep_trust(options, asked, result);
            return End::LoggedIn;
        }
        const bool trust_refused = result.code == Code::TrustRefused;
        if (trust_refused) {
            trust::drop_token(options.dir, record_name(options), asked.user);
            asked.trust_token.clear();
        }
        if (result.outcome != Outcome::Refused || (!trust_refused && result.code != Code::Wrong) || tries == kOtpTries ||
            !prompt::interactive())
            break;
        const prompt::Session session;
        out::say(stderr, result.message +
                             (asked.otp.empty() && !trust_refused ? L" If the account has a one-time password "
                                                                    L"(two-factor), it's needed too."
                                                                  : L""),
                 out::kRed);
        if (!ask_otp(options, asked))
            break;
    }
    if (result.outcome == Outcome::Refused && asked.otp.empty() &&
        (result.code == Code::Wrong || result.code == Code::TrustRefused) && !prompt::interactive())
        result.message += L" If the account has a one-time password, start VanaCore with --otp <code>.";
    return end_of(result);
}

// The account asked for; false if nothing was typed
bool ask_account(Request& asked, bool with_otp, const wchar_t* otp_question = L"One-time password (Enter if none):")
{
    if (!prompt::line(L"Username:", asked.user) || asked.user.empty() || !prompt::line(L"Password:", asked.password, true))
        return false;
    return !with_otp || prompt::line(otp_question, asked.otp);
}

// What the server said to an account request, in the console
void tell(const Result& result)
{
    if (result.outcome == Outcome::Done)
        out::say(stdout, result.message, out::kGreen);
    else
        out::say(stderr, result.message, out::kRed);
}

End menu_log_in(Options& options, Result& result)
{
    Request asked;
    if (!ask_account(asked, false))
        return End::Quit;
    asked.trust_token = trust::token(options.dir, record_name(options), asked.user, asked.trust_key);
    if (!asked.trust_token.empty()) {
        out::show(stdout, L"This computer is trusted for the account: no one-time password needed.", out::kGreen);
    } else if (prompt::line(L"One-time password (Enter if the account has none):", asked.otp) && !asked.otp.empty()) {
        asked.trust_this_computer =
            options.trust || prompt::yes(L"Trust this computer for 30 days (no one-time password till then)?", false);
    }
    const End end = log_in_asking(options, asked, result);
    if (end == End::LoggedIn) {
        options.user = asked.user;
        options.password = asked.password;
    } else {
        out::say(stderr, result.message, out::kRed);
    }
    asked.wipe();
    return end;
}

void create_account(Options& options)
{
    Request asked;
    asked.command = Command::CreateAccount;
    out::show(stdout, L"The new account (a username of 3 to 15 characters, a password of 6 to 32):", out::kGrey);
    if (prompt::line(L"Username:", asked.user) && !asked.user.empty() && prompt::new_password(L"Password", asked.password))
        tell(request(options, asked));
    asked.wipe();
}

void change_password(Options& options)
{
    Request asked;
    asked.command = Command::ChangePassword;
    out::show(stdout, L"The account first (its one-time password too, if it has one):", out::kGrey);
    if (ask_account(asked, true) && prompt::new_password(L"New password", asked.new_password)) {
        const Result result = request(options, asked);
        tell(result);
        // LandSandBoat takes back every trust token of an account whose password changes
        if (result.outcome == Outcome::Done)
            trust::drop_token(options.dir, record_name(options), asked.user);
    }
    asked.wipe();
}

// The otpauth:// link's secret ("secret=...&"), in groups of four for typing; "" if it has none
std::wstring setup_key(const std::wstring& uri)
{
    const size_t at = uri.find(L"secret=");
    if (at == std::wstring::npos)
        return {};
    const std::wstring secret = uri.substr(at + 7, uri.find(L'&', at) - at - 7);
    std::wstring grouped;
    for (size_t i = 0; i < secret.size(); ++i)
        grouped += (i > 0 && i % 4 == 0 ? L" " : L"") + std::wstring(1, secret[i]);
    return grouped;
}

void set_up_otp(Options& options)
{
    Request asked;
    asked.command = Command::CreateTotp;
    if (ask_account(asked, false)) {
        Result result = request(options, asked);
        if (result.outcome == Outcome::Done) {
            // On the console only: the secret is the account's second factor
            out::show(stdout, L"Add it to an authenticator app (Google Authenticator, Microsoft Authenticator, Authy, ...) "
                              L"as a setup key:", out::kGreen);
            out::show(stdout, L"    " + setup_key(result.totp_uri), out::kYellow);
            out::show(stdout, L"or as the whole link: " + result.totp_uri, out::kGrey);
            out::show(stdout, L"Then choose \"Turn it on\" with the first code the app shows. Until then, logging in "
                              L"doesn't ask for it.", out::kGrey);
            out::note(L"a one-time password was made for an account (not on until it's verified)");
        } else {
            tell(result);
        }
        result.wipe();
    }
    asked.wipe();
}

// VerifyTotp and NewRecoveryCode: the recovery code they give, on the console only
void recovery_code(Options& options, Command command)
{
    Request asked;
    asked.command = command;
    const wchar_t* question =
        command == Command::VerifyTotp ? L"The app's code:" : L"The app's code, or the recovery code:";
    if (ask_account(asked, true, question)) {
        Result result = request(options, asked);
        if (result.outcome == Outcome::Done) {
            out::say(stdout, command == Command::VerifyTotp
                                 ? L"One-time passwords are on for the account: logging in needs the app's code now."
                                 : L"The account has a new recovery code (the old one no longer works).",
                     out::kGreen);
            if (!result.recovery_code.empty())
                out::show(stdout, L"Recovery code: " + result.recovery_code + L" (write it down: it removes the one-time "
                                  L"password if the app is lost)", out::kYellow);
        } else {
            tell(result);
        }
        result.wipe();
    }
    asked.wipe();
}

void remove_otp(Options& options)
{
    Request asked;
    asked.command = Command::RemoveTotp;
    if (ask_account(asked, true, L"The app's code, or the recovery code:")) {
        const Result result = request(options, asked);
        tell(result);
        if (result.outcome == Outcome::Done)
            trust::drop_token(options.dir, record_name(options), asked.user);
    }
    asked.wipe();
}

void stop_trusting(const Options& options)
{
    std::wstring user;
    if (!prompt::line(L"Username:", user) || user.empty())
        return;
    if (trust::drop_token(options.dir, record_name(options), user))
        out::say(stdout, L"This computer is no longer trusted for the account: the next login asks for its one-time "
                         L"password.", out::kGreen);
    else
        out::show(stdout, L"This computer had no trust for that account on " + options.server.host + L".", out::kGrey);
}

void two_factor(Options& options)
{
    switch (prompt::pick(L"One-time passwords (two-factor):",
                         {L"Set one up (for an authenticator app)", L"Turn it on (the app's first code)", L"Remove it",
                          L"A new recovery code", L"Stop trusting this computer for an account", L"Back"})) {
    case 1:
        set_up_otp(options);
        break;
    case 2:
        recovery_code(options, Command::VerifyTotp);
        break;
    case 3:
        remove_otp(options);
        break;
    case 4:
        recovery_code(options, Command::NewRecoveryCode);
        break;
    case 5:
        stop_trusting(options);
        break;
    default:
        break;
    }
}

// xiloader's menu, until a login or Exit
End menu(Options& options, Result& result)
{
    const prompt::Session session;
    for (;;) {
        const int chosen = prompt::pick(L"What would you like to do? (" + options.server.host + L")",
                                        {L"Log in", L"Create a new account", L"Change an account's password",
                                         L"One-time passwords (two-factor)", L"Exit"});
        if (chosen == 1 && menu_log_in(options, result) == End::LoggedIn)
            return End::LoggedIn;
        if (chosen == 2)
            create_account(options);
        else if (chosen == 3)
            change_password(options);
        else if (chosen == 4)
            two_factor(options);
        else if (chosen != 1)
            return End::Quit;
    }
}

} // namespace

void Options::wipe()
{
    for (std::wstring* text : {&password, &otp})
        SecureZeroMemory(text->data(), text->size() * sizeof(wchar_t));
}

End log_in(Options& options, Result& result)
{
    if (options.user.empty() || options.password.empty()) {
        if (!prompt::interactive()) {
            result.message = L"no username or password to log in with. Start VanaCore from the launcher, or set [server] "
                             L"user= and password= in vanacore.ini.";
            return End::Refused;
        }
        return menu(options, result);
    }
    Request asked;
    asked.user = options.user;
    asked.password = options.password;
    asked.otp = options.otp;
    const End end = log_in_asking(options, asked, result);
    asked.wipe();
    return end;
}

namespace {

// A lobby port reached (over TLS, held to the login server's key, when `tls`); said
bool lobby_port(const Options& options, std::uint16_t port, bool tls, const std::string& key, const wchar_t* name)
{
    const std::wstring where = options.server.host + L":" + std::to_wstring(port);
    if (tls) {
        std::wstring error;
        const std::unique_ptr<tls::Client> client =
            tls::connect(options.server.address, port, options.server.host, 5000, error);
        if (client == nullptr) {
            out::say(stderr, std::wstring(name) + L" " + where + L": not reached over TLS (" + error + L").", out::kRed);
            return false;
        }
        const std::string presented = client->server_key();
        if (presented != key) {
            out::say(stderr, std::wstring(name) + L" " + where + L": its key, " + ascii(presented) +
                                 L", isn't the login server's: the game's lobby would refuse it.", out::kRed);
            return false;
        }
        out::say(stdout, std::wstring(name) + L" " + where + L": reached over TLS, with the login server's key.", out::kGrey);
        return true;
    }
    const SOCKET socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    to.sin_addr.s_addr = options.server.address;
    const bool reached = socket != INVALID_SOCKET && connect(socket, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) == 0;
    const int failure = WSAGetLastError();
    if (socket != INVALID_SOCKET)
        closesocket(socket);
    out::say(reached ? stdout : stderr,
             std::wstring(name) + L" " + where +
                 (reached ? L": reached." : L": not reached (winsock error " + std::to_wstring(failure) + L")."),
             reached ? out::kGrey : out::kRed);
    return reached;
}

// What the login server and the record make of each other, said; false if a login would fail there
bool diagnose_login(const Options& options, Result& result)
{
    Request nothing; // the version is checked, nothing else is done (LandSandBoat sends no reply)
    nothing.command = Command::Nothing;
    nothing.user = nothing.password = L"-";
    login::Server server = options.server;
    server.timeout_ms = 4000;
    std::string known;
    result = login::send(server, nothing, options.version, options.negotiate,
                         [&](const std::string&, std::wstring&) {
                             known = trust::known_key(options.dir, record_name(options));
                             return true;
                         });
    const std::wstring where = options.server.host + L":" + std::to_wstring(options.server.port);
    if (result.server_key.empty()) {
        out::say(stderr, L"Login server " + where + L": " + result.message, out::kRed);
        return false;
    }
    out::say(stdout, L"Login server " + where + L": TLS works. Its key: " + ascii(result.server_key), out::kGrey);
    const trust::Verdict verdict = trust::judge(known, result.server_key, options.pinned_key, loopback(options));
    if (verdict == trust::Verdict::Changed || verdict == trust::Verdict::PinMismatch)
        out::say(stderr, L"  Not the key " + std::wstring(verdict == trust::Verdict::Changed ? L"on record, " : L"asked for, ") +
                             ascii(verdict == trust::Verdict::Changed ? known : trust::normalize(options.pinned_key)) +
                             L": a login would be refused.", out::kRed);
    else
        out::say(stdout, known.empty() ? L"  Nothing on record for it yet (the first login keeps it)." : L"  The key on record.",
                 out::kGrey);
    const std::wstring version = std::to_wstring(result.version[0]) + L"." + std::to_wstring(result.version[1]) + L"." +
                                 std::to_wstring(result.version[2]);
    if (result.no_reply) {
        out::say(stdout, L"  It takes login version " + version + L" (xiloader's).", out::kGrey);
        return verdict != trust::Verdict::Changed && verdict != trust::Verdict::PinMismatch;
    }
    out::say(stderr, L"  It refused login version " + version + L": " + result.message, out::kRed);
    return false;
}

} // namespace

int diagnose(const Options& options, std::uint16_t data_port, std::uint16_t view_port, std::uint16_t profile_port)
{
    out::say(stdout, L"Looking at " + options.server.host + L" without logging in (--diagnose):", out::kGrey);
    WSADATA data{};
    const bool winsock = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    Result result;
    bool fine = diagnose_login(options, result);
    if (!result.server_key.empty()) {
        const bool tls = login::lobby_tls(result.version);
        fine = lobby_port(options, data_port, tls, result.server_key, L"Lobby data port") && fine;
        fine = lobby_port(options, view_port, tls, result.server_key, L"Lobby view port") && fine;
        // its own PlayOnline profile server, which PlayOnline's IRC (51240, always) and profile connections go to
        if (login::profile_relay(result.version)) {
            fine = lobby_port(options, 51240, true, result.server_key, L"PlayOnline IRC port") && fine;
            fine = lobby_port(options, profile_port, true, result.server_key, L"PlayOnline profile port") && fine;
        }
    }
    if (winsock)
        WSACleanup();
    return fine ? 0 : kExitServerProblem;
}

} // namespace vanacore::account
