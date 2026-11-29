// loader.cpp's include unit (inside its namespace): PlayOnline's connections, carried to the server's profile server.
//
// LandSandBoat has a PlayOnline profile server of its own since 2026-09-26 (xi_profile, for xiloader 2.2 and up): the
// PlayOnline friend list, PlayOnline messages and who's online. polcore dials PlayOnline's IRC (51240) and profile
// (51220) hosts. Their names are looked up as kProfilePlaceholder here, and connect() sends them to a relay on this
// machine, which carries each to the server over TLS, as xiloader's does. The server knows the account by the first 20
// bytes on each connection: its id (little-endian) and the login's session hash. The server must hold the login
// server's key (lobby_key_ok). A server before 2.2 has none: pp000.pol.com is then the stand-in on this machine
// (profile_server, loader.cpp).

constexpr char kProfilePlaceholder[] = "127.64.0.1";     // what PlayOnline's hosts are looked up as (xiloader's)
constexpr std::uint32_t kProfilePlaceholderAddress = 0x7F400001; // the same, in host byte order
constexpr std::uint16_t kIrcPort = 51240;                // polcore's, and xi_profile's
constexpr std::uint16_t kProfileDialed = 51220;          // what polcore dials for the profile server
constexpr int kProfileConnections = 8;                   // polcore holds 5 at most: IRC and its 4 profile slots

struct ProfileListener {
    SOCKET socket = INVALID_SOCKET;
    std::uint16_t dialed = 0;            // the port polcore dials
    std::uint16_t server_port = 0;       // the server's
    std::atomic<std::uint16_t> local{0}; // the relay's, on this machine (0: not listening)
};
ProfileListener g_profile_listeners[2]; // IRC, profile
std::atomic<int> g_profile_open{0};     // the relay's connections open now
std::atomic<int> g_profile_unreached{0}; // times the server's profile server couldn't be reached

struct ProfileClient {
    SOCKET local;
    std::uint16_t server_port;
};

// PlayOnline's hosts: pp000.pol.com (the profile server), ci000.pol.com (IRC), and the two others polcore knows
bool playonline_host(const char* name)
{
    static const char* const kHosts[] = {"pp000.pol.com", "ci000.pol.com", "gm000.pol.com", "gd000.pol.com"};
    for (const char* host : kHosts)
        if (_stricmp(name, host) == 0)
            return true;
    return false;
}

// polcore's connection to a PlayOnline host, sent to the relay on this machine instead: true, with `relay` its address
bool profile_redirect(const sockaddr* to, sockaddr_in& relay)
{
    if (g_login.profile_relay == 0 || t_lobby_own || to == nullptr || to->sa_family != AF_INET)
        return false;
    const auto& at = *reinterpret_cast<const sockaddr_in*>(to);
    if (at.sin_addr.s_addr != htonl(kProfilePlaceholderAddress))
        return false;
    for (const ProfileListener& listener : g_profile_listeners) {
        const std::uint16_t port = listener.local.load();
        if (port != 0 && ntohs(at.sin_port) == listener.dialed) {
            relay = at;
            relay.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            relay.sin_port = htons(port);
            return true;
        }
    }
    return false;
}

// The server's profile server out of reach: on the console the first time (PlayOnline can't log in), then only logged
// (polcore tries again every 15 to 45 seconds while the game runs)
void profile_unreached(std::uint16_t port, const std::wstring& error)
{
    if (g_profile_unreached.fetch_add(1) == 0)
        report(L"couldn't reach the server's PlayOnline profile server at %hs:%u over TLS: %ls", g_server, port,
               error.c_str());
    else
        log::write(L"PlayOnline: couldn't reach the server's profile server at %hs:%u: %ls", g_server, port,
                   error.c_str());
}

// One of polcore's connections, carried to the server: the account first, then whatever either side sends
DWORD WINAPI profile_relay_client(void* parameter)
{
    t_lobby_own = true;
    const std::unique_ptr<ProfileClient> client(static_cast<ProfileClient*>(parameter));
    const bool irc = client->server_port == kIrcPort;
    std::wstring error;
    const std::unique_ptr<tls::Client> server =
        tls::connect(g_login.server_address, client->server_port, g_server_host, kLobbyTimeoutMs, error);
    if (server == nullptr) {
        profile_unreached(client->server_port, error);
    } else if (lobby_key_ok(*server, client->server_port)) {
        char hello[4 + sizeof(g_login.session_hash)];
        std::memcpy(hello, &g_login.account_id, 4);
        std::memcpy(hello + 4, g_login.session_hash, sizeof(g_login.session_hash));
        server->set_timeout(0);
        static std::atomic<bool> logged[2] = {false, false};
        if (!logged[irc ? 0 : 1].exchange(true))
            log::write(L"PlayOnline: its %ls connection goes to the server's port %u over TLS", irc ? L"IRC" : L"profile",
                       client->server_port);
        if (server->write(hello, sizeof(hello)))
            relay_pump(client->local, *server,
                       irc ? L"PlayOnline: the IRC connection" : L"PlayOnline: the profile connection");
    }
    ::shutdown(client->local, SD_SEND);
    closesocket(client->local);
    --g_profile_open;
    return 0;
}

// Takes polcore's connection to `listener`, carried on a thread of its own
void profile_accept(const ProfileListener& listener)
{
    const SOCKET local = accept(listener.socket, nullptr, nullptr);
    if (local == INVALID_SOCKET)
        return;
    if (g_profile_open.fetch_add(1) >= kProfileConnections) {
        --g_profile_open;
        log::write(L"PlayOnline: refused a connection to port %u, %d are open already", listener.dialed,
                   kProfileConnections);
        closesocket(local);
        return;
    }
    auto client = std::make_unique<ProfileClient>(ProfileClient{local, listener.server_port});
    const HANDLE thread = CreateThread(nullptr, 0, &profile_relay_client, client.get(), 0, nullptr);
    if (thread != nullptr) {
        static_cast<void>(client.release()); // the thread's now
        CloseHandle(thread);
        return;
    }
    --g_profile_open;
    closesocket(local);
}

DWORD WINAPI profile_relay(void*)
{
    while (!g_lobby_closing) {
        fd_set readable;
        FD_ZERO(&readable);
        for (const ProfileListener& listener : g_profile_listeners)
            FD_SET(listener.socket, &readable);
        timeval wait{0, 250000};
        if (select(0, &readable, nullptr, nullptr, &wait) == SOCKET_ERROR)
            break; // closed: the game is closing
        for (const ProfileListener& listener : g_profile_listeners)
            if (FD_ISSET(listener.socket, &readable))
                profile_accept(listener);
    }
    return 0;
}

// Starts the relay for PlayOnline when the server has a profile server (GameLogin::profile_relay); false (reported) if
// it can't listen. Null `thread` without it.
bool profile_relay_start(HANDLE& thread)
{
    thread = nullptr;
    if (g_login.profile_relay == 0)
        return true;
    const std::uint16_t profile_port = g_login.profile_port != 0 ? g_login.profile_port : kProfileDialed;
    const std::uint16_t ports[2][2] = {{kIrcPort, kIrcPort}, {kProfileDialed, profile_port}};
    for (int i = 0; i < 2; ++i) {
        ProfileListener& listener = g_profile_listeners[i];
        listener.dialed = ports[i][0];
        listener.server_port = ports[i][1];
        const std::uint16_t port = listen_locally(listener.socket);
        if (port == 0) {
            report(L"couldn't open PlayOnline's relay on this machine (winsock error %d)", WSAGetLastError());
            return false;
        }
        listener.local = port;
    }
    thread = CreateThread(nullptr, 0, &profile_relay, nullptr, 0, nullptr);
    if (thread == nullptr) {
        report(L"couldn't start PlayOnline's relay (error %lu)", GetLastError());
        return false;
    }
    log::write(L"Game start: PlayOnline goes to the server's profile server (IRC %u, profile %u) over TLS", kIrcPort,
               profile_port);
    return true;
}

// Ends the relay's listening (its thread ends once the lobby is closing)
void profile_relay_close()
{
    for (ProfileListener& listener : g_profile_listeners) {
        listener.local = 0;
        if (listener.socket != INVALID_SOCKET)
            closesocket(listener.socket);
        listener.socket = INVALID_SOCKET;
    }
}
