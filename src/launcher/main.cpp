#include <windows.h>

#include <conio.h>
#include <shellapi.h>

#include <vanacore/boot_info.hpp>
#include <vanacore/console.hpp>
#include <vanacore/log_file.hpp>
#include <vanacore/version.hpp>

#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "account.hpp"
#include "inject.hpp"
#include "install.hpp"
#include "login.hpp"
#include "playonline.hpp"
#include "prompt.hpp"
#include "report.hpp"
#include "settings.hpp"

namespace {

// The lobby's ports: data and view (the game's own). The login's is login::kAuthPort.
constexpr std::uint16_t kDataPort = 54230;
constexpr std::uint16_t kViewPort = 54001;
constexpr std::uint16_t kProfilePort = 51220;

// log_in()'s return for the menu's Exit: nothing to start
constexpr int kNothingToStart = -1;

std::wstring exe_path()
{
    wchar_t path[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    return std::wstring(path, length);
}

std::wstring exe_dir()
{
    const std::wstring full = exe_path();
    return full.substr(0, full.find_last_of(L"\\/"));
}

// This process's command line without its first word (VanaCore.exe's own name), as it was typed.
std::wstring arguments_text()
{
    const wchar_t* at = GetCommandLineW();
    if (*at == L'"') {
        for (++at; *at != L'\0' && *at != L'"'; ++at) {
        }
        if (*at == L'"')
            ++at;
    } else {
        while (*at != L'\0' && *at != L' ' && *at != L'\t')
            ++at;
    }
    while (*at == L' ' || *at == L'\t')
        ++at;
    return at;
}

bool is_elevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    const bool known = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) != FALSE;
    CloseHandle(token);
    return known && elevation.TokenIsElevated != 0;
}

// Quotes one argument so CommandLineToArgvW (and the CRT) parse it back unchanged.
std::wstring quote(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos)
        return arg;
    std::wstring out = L"\"";
    for (auto it = arg.begin();; ++it) {
        size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == arg.end()) {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (*it == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out += L'"';
        } else {
            out.append(backslashes, L'\\');
            out += *it;
        }
    }
    out += L'"';
    return out;
}

constexpr WORD kMagenta = vanacore::kConsoleMagenta;
constexpr WORD kRed = vanacore::kConsoleRed;
constexpr WORD kGrey = vanacore::kConsoleGrey;

bool g_detached = false; // attached=0 and the game is up: VanaCore left it running
bool g_refused = false;  // the login failed and a message box said so: nothing to wait for

using vanacore::out::note; // the log only
using vanacore::out::say;  // the console and the log
using vanacore::out::show; // the console only

LONG WINAPI on_crash(EXCEPTION_POINTERS* info)
{
    const EXCEPTION_RECORD& record = *info->ExceptionRecord;
    const wchar_t* name = vanacore::describe_status(record.ExceptionCode);
    note(L"CRASH: VanaCore.exe crashed: " + std::wstring(name != nullptr ? name : L"unhandled exception") + L" (0x" +
         [&] { wchar_t hex[16]; swprintf_s(hex, L"%08lX", record.ExceptionCode); return std::wstring(hex); }() +
         L") at " + vanacore::describe_address(record.ExceptionAddress));
    return EXCEPTION_CONTINUE_SEARCH;
}

// "0 (normal)", "0xC0000005 (access violation)".
std::wstring describe_exit(DWORD code)
{
    wchar_t text[64];
    if (code < 0x10000)
        swprintf_s(text, L"%lu", code);
    else
        swprintf_s(text, L"0x%08lX", code);
    const wchar_t* name = vanacore::describe_status(code);
    return name != nullptr ? std::wstring(text) + L" (" + name + L")" : text;
}

int fail(const std::wstring& message)
{
    say(stderr, L"VanaCore: " + message, kRed);
    return 1;
}

// The login failed: said on the console and in a message box, as the CatsEyeXI launcher that
// started VanaCore is where to try again. VanaCore then closes without waiting for a key, so the box is the only
// thing left: topmost, or a client already playing (full screen, in front) keeps it behind itself and the player
// sees a window appear and go with no reason given.
int refuse(const std::wstring& message, int code)
{
    say(stderr, L"VanaCore: couldn't log in: " + message, kRed);
    g_refused = true;
    const std::wstring text = message + L"\n\nPlease try again from the CatsEyeXI launcher.";
    MessageBoxW(nullptr, text.c_str(), L"CatsEyeXI", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
    return code;
}

// VanaCore.exe again with administrator rights, which Windows asks the user for (a window of its own: an elevated process
// can't share this console), and its exit code. PlayOnline's pol.exe asks for them in its manifest, as the retail game has
// always run; Windower's launcher runs it as the invoking user instead and stands in for what it then can't write.
int run_elevated()
{
    say(stdout, L"PlayOnline asks for administrator rights: Windows will ask for them for VanaCore.", kGrey);
    const std::wstring path = exe_path();
    const std::wstring directory = exe_dir();
    const std::wstring arguments = arguments_text();
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS;
    info.lpVerb = L"runas";
    info.lpFile = path.c_str();
    info.lpParameters = arguments.c_str();
    info.lpDirectory = directory.c_str();
    info.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&info) || info.hProcess == nullptr) {
        const DWORD error = GetLastError();
        return fail(error == ERROR_CANCELLED ? L"administrator rights were refused, so PlayOnline can't start."
                                             : L"couldn't ask Windows for administrator rights (error " +
                                                   std::to_wstring(error) + L").");
    }
    WaitForSingleObject(info.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    g_detached = true; // the elevated copy's window is the one that waits for a key
    note(L"the elevated VanaCore.exe exited with code " + std::to_wstring(code));
    return static_cast<int>(code);
}

// PlayOnline's region from --lang: JP, US or EU, or 0, 1 or 2. US otherwise.
std::uint32_t region(const std::wstring& text)
{
    if (_wcsicmp(text.c_str(), L"JP") == 0 || text == L"0")
        return 0;
    if (_wcsicmp(text.c_str(), L"EU") == 0 || text == L"2")
        return 2;
    if (_wcsicmp(text.c_str(), L"US") != 0 && text != L"1")
        note(L"--lang " + text + L" isn't JP, US or EU (0, 1 or 2): US");
    return 1;
}

// --ini <file>: the settings file to use in place of vanacore.ini, from VanaCore's folder unless it's a full path (the
// launcher passes the account's: vanacore.<hash of the username>.ini). VanaCore.exe and the game read it alone, in whichever
// way the game is started, and it never goes on to a bootloader or a program. "" when it isn't given.
std::wstring ini_argument(int argc, wchar_t** argv, const std::wstring& dir)
{
    std::wstring name;
    for (int i = 1; i + 1 < argc; ++i)
        if (_wcsicmp(argv[i], L"--ini") == 0)
            name = argv[++i];
    if (name.empty())
        return name;
    const bool full = (name.size() > 1 && name[1] == L':') || name.starts_with(L"\\") || name.starts_with(L"//");
    return full ? name : dir + L"\\" + name;
}

bool is_ini_argument(const wchar_t* argument)
{
    return _wcsicmp(argument, L"--ini") == 0;
}

bool has_argument(int argc, wchar_t** argv, const wchar_t* name)
{
    for (int i = 1; i < argc; ++i)
        if (_wcsicmp(argv[i], name) == 0)
            return true;
    return false;
}

// The whole of a file, as bytes; false if it can't be read
bool read_file(const std::wstring& path, std::string& text)
{
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size{};
    bool read = GetFileSizeEx(file, &size) && size.QuadPart < (1 << 20);
    if (read) {
        text.resize(static_cast<size_t>(size.QuadPart));
        DWORD got = 0;
        read = text.empty() || (ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &got, nullptr) &&
                                got == text.size());
    }
    CloseHandle(file);
    return read;
}

// One --json member into the settings; false if it has the wrong type (`json`: the file, for the message)
bool apply_json_member(const std::string& name, const vanacore::login::Field& value, vanacore::Settings& settings,
                       const std::wstring& json)
{
    using Kind = vanacore::login::Field::Kind;
    const bool text = value.kind == Kind::String;
    const bool number = value.kind == Kind::Number;
    const bool flag = value.kind == Kind::Bool;
    const auto wrong = [&] {
        say(stderr, L"VanaCore: --json " + json + L": \"" + std::wstring(name.begin(), name.end()) + L"\" has the wrong type.",
            kRed);
        return false;
    };
    if (name == "server" || name == "username" || name == "password" || name == "fingerprint") {
        if (!text)
            return wrong();
        std::wstring& to = name == "server"     ? settings.server
                           : name == "username" ? settings.user
                           : name == "password" ? settings.password
                                                : settings.fingerprint;
        to = value.text;
        if (name == "server")
            settings.retail = false;
    } else if (name == "otp" || name == "language") {
        if (!text && !number) // xiloader takes either
            return wrong();
        (name == "otp" ? settings.otp : settings.language) =
            text ? value.text : std::to_wstring(static_cast<long long>(value.number));
    } else if (name == "authport" || name == "dataport" || name == "viewport" || name == "profileport") {
        if (!number || value.number < 1 || value.number > 65535)
            return wrong();
        (name == "authport"    ? settings.auth_port
         : name == "dataport"  ? settings.data_port
         : name == "viewport"  ? settings.view_port
                               : settings.profile_port) = static_cast<std::uint16_t>(value.number);
    } else if (name == "hairpin" || name == "trust_this_computer" || name == "hide" || name == "plain") {
        if (!flag)
            return wrong();
        const bool on = value.number != 0;
        if (name == "hairpin")
            settings.hairpin = on;
        else if (name == "trust_this_computer")
            settings.trust = on;
        else if (name == "hide" && on)
            settings.attached = false; // xiloader hides its window while the game runs: attached=0 lets it go
    }
    return true;
}

// --json <file> (--json-file): xiloader's settings file (server, username, password, otp, language, the ports,
// fingerprint, hairpin, trust_this_computer, hide), over the settings file's [server]; the command line stands over it.
// For VanaCore's own login only: a bootloader is given --json itself. False, said, if the file can't be used.
bool apply_json(int argc, wchar_t** argv, vanacore::Settings& settings)
{
    std::wstring name;
    for (int i = 1; i + 1 < argc; ++i)
        if (_wcsicmp(argv[i], L"--json") == 0 || _wcsicmp(argv[i], L"--json-file") == 0)
            name = argv[++i];
    if (name.empty() || !settings.bootloader.empty())
        return true;
    std::string text;
    std::vector<std::pair<std::string, vanacore::login::Field>> members;
    if (!read_file(name, text) && !read_file(exe_dir() + L"\\" + name, text)) {
        say(stderr, L"VanaCore: --json " + name + L" isn't there (or can't be read).", kRed);
        return false;
    }
    const bool parsed = vanacore::login::parse_object(text, members);
    SecureZeroMemory(text.data(), text.size()); // the password
    if (!parsed) {
        say(stderr, L"VanaCore: --json " + name + L" isn't a JSON object.", kRed);
        return false;
    }
    bool ok = true;
    for (auto& [key, value] : members) {
        ok = apply_json_member(key, value, settings, name) && ok;
        SecureZeroMemory(value.text.data(), value.text.size() * sizeof(wchar_t));
    }
    return ok;
}

// This start's arguments over the settings file's: --retail is [client] retail=1, --server a private server's login (not
// retail, whatever [client] retail says), --loginversion V [server] loginversion=V (the VanaCore App's server list passes
// the last two), --hide attached=0, and --json's file (apply_json). False, said, if --json's file can't be used.
bool apply_start_arguments(int argc, wchar_t** argv, vanacore::Settings& settings)
{
    const bool json = apply_json(argc, argv, settings);
    if (has_argument(argc, argv, L"--retail"))
        settings.retail = true;
    else if (has_argument(argc, argv, L"--server"))
        settings.retail = false;
    if (has_argument(argc, argv, L"--hide"))
        settings.attached = false;
    for (int i = 1; i + 1 < argc; ++i)
        if (_wcsicmp(argv[i], L"--loginversion") == 0)
            settings.login_version = argv[++i];
    return json;
}

// The server's host, for the core (BootInfo::server): --server's, else [server] server=; none for PlayOnline as installed
std::wstring server_host(int argc, wchar_t** argv, const vanacore::Settings& settings)
{
    if (settings.retail)
        return {};
    std::wstring server = settings.server;
    for (int i = 1; i + 1 < argc; ++i)
        if (_wcsicmp(argv[i], L"--server") == 0)
            server = argv[++i];
    return server;
}

// What VanaCore's own login goes by: the settings file's [server], --json's over it, and the command line's over both
struct LoginArguments {
    vanacore::account::Options options;
    std::uint32_t language = 1; // PlayOnline's region (--lang)
    bool language_chosen = false; // --lang, or --json's "language"
    std::uint16_t data_port = kDataPort;
    std::uint16_t view_port = kViewPort;
    std::uint16_t profile_port = kProfilePort;
    bool hairpin = false;
};

// A key's fingerprint as the login compares it (they're ASCII: "SHA256:" and base64)
std::string narrow(const std::wstring& text)
{
    std::string out;
    for (const wchar_t c : text)
        out += c < 0x80 ? static_cast<char>(c) : '?';
    return out;
}

// A port argument's number (1-65535), else `fallback` (said)
std::uint16_t port_of(const wchar_t* text, const wchar_t* name, std::uint16_t fallback)
{
    const long value = std::wcstol(text, nullptr, 10);
    if (value >= 1 && value <= 65535)
        return static_cast<std::uint16_t>(value);
    say(stderr, L"VanaCore: " + std::wstring(name) + L" " + text + L" isn't a port (1-65535): " + std::to_wstring(fallback) +
                    L".", kRed);
    return fallback;
}

// The command line's login arguments into `login` (xiloader's: --server, --user (--username), --password (--pass),
// --otp (--otp-code), --trust, --fingerprint, --authport, --dataport, --viewport, --profileport, --lang, --hairpin;
// --email, --plain and --hide (apply_start_arguments') aren't the login's)
void read_login_arguments(int argc, wchar_t** argv, LoginArguments& login)
{
    vanacore::account::Options& options = login.options;
    for (int i = 1; i < argc; ++i) {
        const auto is = [&](std::initializer_list<const wchar_t*> names) {
            for (const wchar_t* name : names)
                if (_wcsicmp(argv[i], name) == 0)
                    return i + 1 < argc;
            return false;
        };
        const std::wstring argument = argv[i];
        if (is({L"--server"}))
            options.server.host = argv[++i];
        else if (is({L"--user", L"--username"}))
            options.user = argv[++i];
        else if (is({L"--password", L"--pass"}))
            options.password = argv[++i];
        else if (is({L"--otp", L"--otp-code"}))
            options.otp = argv[++i];
        else if (is({L"--fingerprint"}))
            options.pinned_key = narrow(argv[++i]);
        else if (is({L"--authport"}))
            options.server.port = port_of(argv[++i], L"--authport", options.server.port);
        else if (is({L"--dataport"}))
            login.data_port = port_of(argv[++i], L"--dataport", login.data_port);
        else if (is({L"--viewport"}))
            login.view_port = port_of(argv[++i], L"--viewport", login.view_port);
        else if (is({L"--lang"}))
            login.language = region(argv[++i]), login.language_chosen = true;
        else if (_wcsicmp(argument.c_str(), L"--trust") == 0)
            options.trust = true;
        else if (_wcsicmp(argument.c_str(), L"--hairpin") == 0)
            login.hairpin = true;
        else if (is({L"--ini"}) || is({L"--loginversion"}) || is({L"--json"}) || is({L"--json-file"}) || is({L"--email"}))
            ++i; // wmain's, apply_start_arguments', or xiloader's that's left out (--email)
        else if (is({L"--profileport"}))
            login.profile_port = port_of(argv[++i], L"--profileport", login.profile_port);
        else if (argument.starts_with(L"--") && _wcsicmp(argument.c_str(), L"--plain") != 0 &&
                 _wcsicmp(argument.c_str(), L"--hide") != 0 && _wcsicmp(argument.c_str(), L"--diagnose") != 0)
            note(L"ignoring " + argument + L": VanaCore's login doesn't use it");
    }
}

// The login's settings: [server] (and --json's), then the command line's
LoginArguments login_arguments(int argc, wchar_t** argv, const vanacore::Settings& settings)
{
    LoginArguments login;
    vanacore::account::Options& options = login.options;
    options.dir = exe_dir();
    options.server.host = settings.server;
    if (settings.auth_port != 0)
        options.server.port = settings.auth_port;
    options.user = settings.user;
    options.password = settings.password;
    options.otp = settings.otp;
    options.trust = settings.trust;
    options.pinned_key = narrow(settings.fingerprint);
    if (!settings.language.empty())
        login.language = region(settings.language), login.language_chosen = true;
    if (settings.data_port != 0)
        login.data_port = settings.data_port;
    if (settings.view_port != 0)
        login.view_port = settings.view_port;
    if (settings.profile_port != 0)
        login.profile_port = settings.profile_port;
    login.hairpin = settings.hairpin;
    read_login_arguments(argc, argv, login);
    // none asked for, and no PlayOnline of VanaCore's own (pol=): the region installed, if US isn't
    if (!login.language_chosen && settings.pol.empty())
        login.language = vanacore::install::installed_region(login.language);
    // [server] loginversion: the version the login reports, always (no other is tried); else VanaCore's, and the one a
    // server that refuses it asks for
    if (!settings.login_version.empty()) {
        if (vanacore::login::parse_version(settings.login_version, options.version)) {
            options.negotiate = false;
            say(stdout, L"Reporting login version " + settings.login_version + L" ([server] loginversion).", kGrey);
        } else {
            say(stderr, L"VanaCore: [server] loginversion=" + settings.login_version +
                            L" isn't a version (2.0.1); reporting VanaCore's own.", kRed);
        }
    }
    return login;
}

// The login's settings with the server's address; 0, or the exit code (said)
int prepare_login(int argc, wchar_t** argv, const vanacore::Settings& settings, LoginArguments& login)
{
    login = login_arguments(argc, argv, settings);
    vanacore::account::Options& options = login.options;
    if ((options.user.empty() || options.password.empty()) && !vanacore::prompt::interactive())
        return fail(L"no username or password to log in with. Start VanaCore from the CatsEyeXI launcher, or set "
                    L"[server] user= and password= in vanacore.ini.");
    std::wstring error;
    if (!vanacore::login::resolve(options.server.host, options.server.address, error))
        return refuse(error, vanacore::kExitServerProblem);
    return 0;
}

// --diagnose: PlayOnline and FFXI on this computer, and the server, looked at without logging in or starting anything.
// The exit code: the server's problem, else kExitGameStartFailed for the install's.
int diagnose(int argc, wchar_t** argv, const vanacore::Settings& settings)
{
    LoginArguments login = login_arguments(argc, argv, settings);
    const bool installed = vanacore::install::check(settings, login.language);
    std::wstring error;
    if (!vanacore::login::resolve(login.options.server.host, login.options.server.address, error))
        return fail(error);
    const int server = vanacore::account::diagnose(login.options, login.data_port, login.view_port, login.profile_port);
    const bool fine = installed && server == 0;
    say(fine ? stdout : stderr, fine ? L"Nothing wrong found." : L"See the lines above.", fine ? vanacore::out::kGreen : kRed);
    return server != 0 ? server : installed ? 0 : vanacore::kExitGameStartFailed;
}

// VanaCore's own login ([client] bootloader unset), as xiloader 3.0's: the server held to its key, a one-time password
// asked for when the account has one, a trust token for this computer, and xiloader's menu without a username or
// password (when the console can be typed in). 0 once logged in, with what the game process needs in `login`;
// kNothingToStart for the menu's Exit; otherwise the exit code, having said why.
int log_in(int argc, wchar_t** argv, const vanacore::Settings& settings, vanacore::GameLogin& login)
{
    LoginArguments arguments;
    if (const int failed = prepare_login(argc, argv, settings, arguments); failed != 0)
        return failed;
    vanacore::account::Options& options = arguments.options;
    // The account isn't named: players send screenshots of this window, and logs, for support
    if (!options.user.empty() && !options.password.empty())
        show(stdout, L"Logging in to " + options.server.host + L"...", kGrey);
    vanacore::login::Result result;
    const vanacore::account::End end = vanacore::account::log_in(options, result);
    options.wipe();
    result.wipe();
    switch (end) {
    case vanacore::account::End::LoggedIn:
        break;
    case vanacore::account::End::Quit:
        return kNothingToStart;
    case vanacore::account::End::Untrusted:
        return refuse(result.message, vanacore::kExitServerUntrusted);
    case vanacore::account::End::ServerProblem:
        return refuse(result.message, vanacore::kExitServerProblem);
    default:
        return refuse(result.message, vanacore::kExitLoginRefused);
    }
    say(stdout, L"Logged in.", kGrey);

    login.account_id = result.account_id;
    std::memcpy(login.session_hash, result.session_hash, sizeof(login.session_hash));
    login.server_address = options.server.address;
    login.language = arguments.language;
    login.data_port = arguments.data_port;
    login.view_port = arguments.view_port;
    login.lobby_tls = vanacore::login::lobby_tls(result.version) ? 1 : 0;
    login.profile_relay = vanacore::login::profile_relay(result.version) ? 1 : 0;
    login.profile_port = arguments.profile_port;
    login.hairpin = arguments.hairpin ? 1 : 0;
    strncpy_s(login.server_key, result.server_key.c_str(), _TRUNCATE);
    note(L"Login as xiloader " + std::to_wstring(result.version[0]) + L"." + std::to_wstring(result.version[1]) + L"." +
         std::to_wstring(result.version[2]) + (login.lobby_tls != 0 ? L": the lobby over TLS" : L": the lobby plain") +
         (login.profile_relay != 0 ? L", PlayOnline to the server's profile server (port " +
                                         std::to_wstring(login.profile_port) + L")"
                                   : L", PlayOnline's profile server stood in for") +
         (login.hairpin != 0 ? L", the hairpin fix on" : L""));
    return 0;
}

// VanaCore.exe as the game process of its own login: VanaCore.Core, loaded before this ran, starts
// the game here and returns when it closes.
int run_game()
{
    using RunGame = int(WINAPI*)();
    const HMODULE core = GetModuleHandleW(L"VanaCore.Core.dll");
    const auto run = core != nullptr ? reinterpret_cast<RunGame>(GetProcAddress(core, vanacore::kRunGameExport)) : nullptr;
    if (run == nullptr) {
        vanacore::write_console_line(GetStdHandle(STD_ERROR_HANDLE),
                                     L"VanaCore: this is VanaCore's game process. Start VanaCore.exe on its own.", kRed);
        return vanacore::kExitGameStartFailed;
    }
    return run();
}

// True when the console window closes with VanaCore: it's visible and nothing else (such as a
// command prompt) is attached, i.e. VanaCore was double-clicked or started from a shortcut.
bool owns_console_window()
{
    DWORD processes[2];
    DWORD mode = 0;
    return GetConsoleWindow() != nullptr && GetConsoleProcessList(processes, 2) == 1 &&
           GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) != FALSE;
}

// What run() starts: the program, its command line, and where in VanaCore's own arguments the target's begin.
struct Target {
    std::wstring executable;
    std::wstring command_line; // may hold the bootloader's credentials: never log or print it
    int passthrough = 2;       // first argv index forwarded to the target
    bool retail = false;       // [client] retail=1: pol.exe as installed, and nothing here to wait for
};

// [client] retail=1: PlayOnline as installed, the way Windower starts it: pol.exe from the install the registry records (or
// [client] retail.pol=), with VanaCore.Core loaded before its first instruction. PlayOnline does the login, so there is no server,
// account or bootloader here, and the game finds its own folders and settings in the real registry. 0, or the exit code.
int retail_target(const vanacore::Settings& settings, const std::wstring& settings_ini, Target& target)
{
    vanacore::playonline::Install install;
    std::wstring error;
    if (!settings.retail_pol.empty()) {
        install.pol = settings.retail_pol;
        if (GetFileAttributesW((install.pol + L"\\pol.exe").c_str()) == INVALID_FILE_ATTRIBUTES)
            return fail(L"pol.exe isn't in " + install.pol + L"\nSet [client] retail.pol= in " + settings_ini +
                        L" to PlayOnline's folder, or take it out to use the registry's.");
    } else if (!vanacore::playonline::find(settings.retail_region, install, error)) {
        return fail(error);
    }
    target.executable = install.pol + L"\\pol.exe";
    target.command_line = quote(target.executable);
    if (!settings.retail_args.empty())
        target.command_line += L' ' + settings.retail_args;
    target.passthrough = INT_MAX; // VanaCore's own arguments aren't PlayOnline's
    target.retail = true;
    // [client] retail.pol= names a folder only: its region isn't known
    const std::wstring region = install.ffxi.empty() ? L"" : L" (" + std::wstring(vanacore::playonline::name(install.region)) + L")";
    const wchar_t* given = settings.retail_pol.empty() ? L"" : L" ([client] retail.pol=)";
    say(stdout, L"Starting PlayOnline from " + install.pol + region + given + L"...", kGrey);
    return 0;
}

// CatsEyeXI: vanacore.ini's bootloader, pointed at our server unless the caller picks one. 0, or the exit code.
int bootloader_target(const vanacore::Settings& settings, const std::wstring& settings_ini, int argc, wchar_t** argv,
                      Target& target)
{
    if (GetFileAttributesW(settings.bootloader.c_str()) == INVALID_FILE_ATTRIBUTES)
        return fail(L"bootloader not found: " + settings.bootloader + L"\nSet [client] bootloader= in " + settings_ini +
                    L" (relative paths are from VanaCore.exe's folder).");
    target.executable = settings.bootloader;
    target.command_line = quote(settings.bootloader);
    // vanacore.ini's [server] fills in whatever the command line leaves out.
    const auto passed = [&](std::initializer_list<const wchar_t*> names) {
        for (int i = 1; i < argc; ++i)
            for (const wchar_t* name : names)
                if (_wcsicmp(argv[i], name) == 0)
                    return true;
        return false;
    };
    if (!passed({L"--server"}))
        target.command_line += L" --server " + quote(settings.server);
    if (!settings.user.empty() && !passed({L"--user", L"--username"}))
        target.command_line += L" --user " + quote(settings.user);
    if (!settings.password.empty() && !passed({L"--password", L"--pass"}))
        target.command_line += L" --password " + quote(settings.password);
    target.passthrough = 1;
    return 0;
}

// Everything else goes to the target, e.g. xiloader's "--lang N".
void add_passthrough(int argc, wchar_t** argv, Target& target)
{
    for (int i = target.passthrough; i < argc; ++i) {
        if (is_ini_argument(argv[i]) || _wcsicmp(argv[i], L"--loginversion") == 0) {
            ++i; // VanaCore's own, not the target's
            continue;
        }
        if (_wcsicmp(argv[i], L"--retail") != 0)
            target.command_line += L' ' + quote(argv[i]);
    }
}

// --ini names a file the launcher made: one that isn't there is an error, not vanacore.ini or VanaCore's defaults. 0, or the
// exit code.
int missing_settings(int argc, wchar_t** argv, const std::wstring& dir, const std::wstring& settings_ini)
{
    if (GetFileAttributesW(settings_ini.c_str()) != INVALID_FILE_ATTRIBUTES || ini_argument(argc, argv, dir).empty())
        return 0;
    say(stderr, L"VanaCore: the settings file " + settings_ini + L" (--ini) isn't there.", kRed);
    g_refused = true;
    const std::wstring text = L"VanaCore's settings file for this account isn't there:\n" + settings_ini +
                              L"\n\nPlease start the game again from the CatsEyeXI launcher, which makes it.";
    MessageBoxW(nullptr, text.c_str(), L"CatsEyeXI", MB_OK | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
    return vanacore::kExitGameStartFailed;
}

// The program wouldn't start: said, or for one that asks for administrator rights (retail's pol.exe) asked of Windows.
int launch_failed(std::wstring error, const std::wstring& executable)
{
    if (error == vanacore::kElevationRequired) {
        if (!is_elevated())
            return run_elevated();
        error = executable + L" asks for administrator rights, and Windows wouldn't give them to VanaCore.exe.";
    }
    return fail(error);
}

// PlayOnline has its own windows from here, and the game is up much later (its login, then Play): nothing to wait for.
int leave_running(void* process)
{
    say(stdout, L"PlayOnline is starting with VanaCore. This window is done (attached=0).", kGrey);
    CloseHandle(process);
    g_detached = true;
    return 0;
}

// Everything but the help text: returns the exit code, which is the game's once it has run. `settings_ini` is the settings
// file (--ini's, else vanacore.ini).
int run(int argc, wchar_t** argv, const std::wstring& settings_ini)
{
    const std::wstring first = argc > 1 ? argv[1] : L"";
    const std::wstring dir = exe_dir();
    if (const int missing = missing_settings(argc, argv, dir, settings_ini); missing != 0)
        return missing;
    if (settings_ini != dir + L"\\vanacore.ini")
        note(L"settings: " + settings_ini + L" (--ini)");
    vanacore::Settings settings = vanacore::load_settings(dir, settings_ini);
    if (!apply_start_arguments(argc, argv, settings))
        return 1;
    Target target;
    vanacore::GameLogin login{};
    bool logged_in = false; // VanaCore's own login: the game process is VanaCore.exe again

    int refused = 0;
    if (!first.empty() && !first.starts_with(L"--")) {
        target.executable = first;
        target.command_line = quote(first);
    } else if (settings.bootloader.empty() && has_argument(argc, argv, L"--diagnose")) {
        return diagnose(argc, argv, settings); // a private server's (with a bootloader, it's the bootloader's argument)
    } else if (settings.retail) {
        refused = retail_target(settings, settings_ini, target);
    } else if (settings.bootloader.empty()) {
        refused = log_in(argc, argv, settings, login);
        if (refused == kNothingToStart) {
            g_refused = true; // the menu's Exit: nothing to wait for, the window goes
            return 0;
        }
        logged_in = refused == 0;
        target.executable = exe_path();
        target.command_line = quote(target.executable) + L" " + vanacore::kGameHostArgument;
        target.passthrough = argc;
    } else {
        refused = bootloader_target(settings, settings_ini, argc, argv, target);
    }
    if (refused != 0)
        return refused;
    add_passthrough(argc, argv, target);

    // The command line itself holds the password: only the program goes in the log.
    note(L"starting " + target.executable + (settings.attached ? L" (attached=1)" : L" (attached=0)"));
    const vanacore::LaunchOptions options{target.executable, target.command_line, dir + L"\\VanaCore.Core.dll", dir,
                                          settings_ini, settings.attached, logged_in ? &login : nullptr, settings.retail,
                                          server_host(argc, argv, settings)};
    void* process = nullptr;
    std::wstring error;
    if (!vanacore::launch_and_inject(options, process, error))
        return launch_failed(error, target.executable);
    note(L"game process " + std::to_wstring(GetProcessId(process)) + L" started with VanaCore.Core");

    if (target.retail && !settings.attached)
        return leave_running(process);

    HANDLE started = nullptr;
    if (settings.attached) {
        // The game joins a job that Windows ends when VanaCore does, however VanaCore closes
        // (its window, Ctrl+C, Task Manager, a crash). The job handle is never closed by hand.
        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (job != nullptr &&
            SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
            AssignProcessToJobObject(job, process))
            say(stdout, L"Attached: this window shows VanaCore's log, and closing it closes the game.", kGrey);
        else
            say(stderr, L"VanaCore: couldn't attach to the game (error " + std::to_wstring(GetLastError()) +
                            L"); closing VanaCore won't close it.", kRed);
    } else {
        // Detach once the game is up; until then stay, so login errors stay readable.
        wchar_t name[64];
        swprintf_s(name, vanacore::kGameStartedEvent, GetProcessId(process));
        started = CreateEventW(nullptr, TRUE, FALSE, name);
    }

    // The bootloader shares this console, and the window has to outlive its last lines
    // (xiloader prints its errors, then "Closing...").
    const HANDLE waits[2] = {process, started};
    const DWORD woke = WaitForMultipleObjects(started != nullptr ? 2 : 1, waits, FALSE, INFINITE);
    if (woke == WAIT_OBJECT_0 + 1) {
        // Logged only: a console write blocks while the window is in selection mode (a click on it), and VanaCore.exe
        // must exit now whatever the window is doing.
        note(L"The game is running. VanaCore is detaching (attached=0).");
        CloseHandle(process);
        g_detached = true;
        return 0;
    }
    DWORD code = 0;
    GetExitCodeProcess(process, &code);
    CloseHandle(process);
    // Codes from 0xC0000000 up are Windows' crash codes (access violation, ...). VanaCore then
    // exits with 1, not the crash code, so it doesn't look like VanaCore itself crashed.
    if (code >= 0xC0000000) {
        say(stderr, L"VanaCore: the game crashed, exit code " + describe_exit(code) + L". See logs\\vanacore.log.",
            kRed);
        return 1;
    }
    if (logged_in && code == static_cast<DWORD>(vanacore::kExitGameStartFailed))
        say(stderr, L"VanaCore: the game couldn't start. See logs\\vanacore.log.", kRed);
    else if (code == static_cast<DWORD>(vanacore::kExitGraphicsCardLost))
        say(stderr, L"VanaCore: the graphics card stopped (a driver timeout), so the game closed. See logs\\vanacore.log.",
            kRed);
    else if (settings.attached)
        say(stdout, L"The game has closed (exit code " + describe_exit(code) + L").", kGrey);
    else
        note(L"the game exited before it was up, exit code " + describe_exit(code));
    return static_cast<int>(code);
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    const std::wstring first = argc > 1 ? argv[1] : L"";
    // The game process of VanaCore's own login: VanaCore.Core has set up already (its crash
    // handler and log too).
    if (first == vanacore::kGameHostArgument)
        return run_game();
    if (first == L"/?" || first == L"-h") {
        std::fwprintf(stderr,
                      L"usage: VanaCore.exe [--server S] [--user U --password P] [--otp CODE] [--trust]\n"
                      L"                    [--lang JP|US|EU] [--loginversion 2.1.2] [--fingerprint SHA256:...]\n"
                      L"                    [--authport N] [--dataport N] [--viewport N] [--profileport N]\n"
                      L"                    [--hairpin] [--hide] [--json FILE]\n"
                      L"                                                 logs in as xiloader 3.0 does and starts the game,\n"
                      L"                                                 from vanacore.ini (default server %ls).\n"
                      L"                                                 Without a username or password: xiloader's menu\n"
                      L"                                                 (accounts, passwords, one-time passwords). A\n"
                      L"                                                 one-time password is asked for when it's needed\n"
                      L"       VanaCore.exe --diagnose [--server S]      the server's key, login version, lobby and\n"
                      L"                                                 PlayOnline ports, without logging in\n"
                      L"       VanaCore.exe --retail                     (or [client] retail=1) PlayOnline as installed: the\n"
                      L"                                                 registry's pol.exe, no login of VanaCore's own\n"
                      L"       VanaCore.exe [bootloader arguments...]    the same through [client] bootloader=\n"
                      L"       VanaCore.exe <executable> [arguments...]  any other program, with VanaCore.Core loaded\n"
                      L"       any of them with --ini <file>             that settings file in place of vanacore.ini (from\n"
                      L"                                                 VanaCore's folder unless a full path; it must be there)\n",
                      vanacore::kDefaultServer);
        return 2;
    }
    // the settings file: --ini's, else vanacore.ini
    const std::wstring given = ini_argument(argc, argv, exe_dir());
    const std::wstring settings_ini = given.empty() ? exe_dir() + L"\\vanacore.ini" : given;
    // [logging] enabled=0 turns logs\vanacore.log off, on by default (VanaCore.Core reads the same key).
    if (GetPrivateProfileIntW(L"logging", L"enabled", 1, settings_ini.c_str()) != 0)
        vanacore::out::log().open(exe_dir());
    SetUnhandledExceptionFilter(&on_crash);
    note(L"VanaCore v" + std::wstring(vanacore::kVersion) + L" started (process " +
         std::to_wstring(GetCurrentProcessId()) + L")");
    // A click in the console window starts a text selection ("Select" in its title), which freezes every write to the
    // console until a key is pressed: VanaCore.exe would then never print or exit. Selection by click is off.
    {
        const HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
        DWORD mode = 0;
        if (GetConsoleMode(input, &mode))
            SetConsoleMode(input, (mode & ~static_cast<DWORD>(ENABLE_QUICK_EDIT_MODE)) | ENABLE_EXTENDED_FLAGS);
    }
    say(stdout, L"Welcome to CatsEyeXI VanaCore!", kMagenta);
    const int result = run(argc, argv, settings_ini);
    note(L"exiting with code " + describe_exit(static_cast<DWORD>(result)));
    // A window VanaCore owns would close now and take any error with it: wait for a key first.
    // Not after detaching: the game is running, and the window is meant to go. Not with
    // [client] autoclose=1 after a normal exit either; errors and crashes still wait.
    const bool autoclose = vanacore::load_settings(exe_dir(), settings_ini).autoclose && result == 0;
    if (!g_detached && !g_refused && !autoclose && owns_console_window()) {
        say(stdout, L"Press any key to close this window.", kGrey);
        FlushConsoleInputBuffer(GetStdHandle(STD_INPUT_HANDLE)); // drop keys typed while playing
        _getwch();
    }
    return result;
}
