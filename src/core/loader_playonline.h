// loader.cpp's include unit (inside its namespace): PlayOnline's own login, to the server's profile server.
//
// With PlayOnline's relay (loader_profile.h), polcore logs in to PlayOnline as the viewer would, as xiloader 2.2 does: a
// PlayOnline id made from the account's, a password of its own (the server checks the relay's TLS and the session
// instead), the IRC session, then the lists the viewer loads (status, friends, names, characters, groups). polcore's
// cipher on IRC is off: TLS carries it. While the game runs, a dropped connection (xi_profile restarting) doesn't end the
// game with POL-xxxx: FFXiMain doesn't see the error, and polcore reconnects 15 to 45 seconds later and reloads the
// lists.
namespace pol {

// polcore's common function table: its PlayOnline login, as xiloader 2.2 drives it
constexpr int kPolconOpen = 0x032E;       // (int kind, ConnectionData*): opens the PlayOnline connection
constexpr int kPolconStep = 0x032F;       // (): steps its connect state machine (kInetMutex's entry)
constexpr int kPolconIdle = 0x0332;       // (): lets it handle what the network has for it
constexpr int kSetPolid = 0x0353;         // (encoded id)
constexpr int kSetPassword = 0x0354;      // (encoded password, 0)
constexpr int kSetPolcomHost = 0x0355;    // (encoded host)
constexpr int kEncodePolid = 0x0356;      // (uint8_t out[8], const char* id)
constexpr int kEncodePassword = 0x0358;   // (uint8_t out[17], const char* password)
constexpr int kFormatPolid = 0x0161;      // (low, high, char out[8]): a masked id's 8 characters
constexpr int kMaskPolid = 0x0163;        // (low, high): the id masked, in edx:eax
constexpr int kEncodeHost = 0x0364;       // (uint8_t out[0x42], const char* host)
constexpr int kSetUserSlot = 0x0366;      // (int): pub\homeNN, where the game keeps PlayOnline messages
constexpr int kFileInit = 0x03A4;         // (): the file layer the game saves messages through
constexpr int kMessageNotices = 0x0408;   // (1): message notices on (else every message is marked lost)
constexpr int kSetEventHandler = 0x0120;  // (handler): where PlayOnline's events go; FFXiMain sets its own
constexpr int kNoticeHandler = 0x014E;    // polcore's IRC notice handler (read, not called)
constexpr int kPolconHandler3 = 0x0191;   // polcore's default for its third connection handler (read, not called)
constexpr int kPolconSetHandlers = 0x0367; // (void* six[6]): the handlers each IRC open puts in place
constexpr int kPolconClearError = 0x0344; // (): forgets the error its poll keeps reporting after a drop
constexpr int kPolconPoll = 0x02C1;       // (): FFXiMain's every frame; negative ends the game with POL-xxxx
constexpr int kSetMessageTitle = 0x0430;  // (int, const char*): one of its 10 Japanese message titles
constexpr int kLoadOptionCheck = 0x038C;  // option.bin: 0 under way, 1 done, negative failed
constexpr int kStoreOption = 0x038D;      // writes the loaded options to the slot (the file must exist)
constexpr int kStoreOptionCheck = 0x038E;
constexpr int kFreeOption = 0x038F;
constexpr int kLoadOptionDefault = 0x0396; // the viewer's default option.bin

// kPolconStep's states: connected, failed for good (negative ones are failures too)
constexpr int kConnected = 0x1E;
constexpr int kFailed = 0x21;

constexpr ULONGLONG kConnectMs = 60000;
constexpr ULONGLONG kRetryMinMs = 15000;
constexpr ULONGLONG kRetryMaxMs = 45000;

// What kPolconOpen reads: the connection's kind, then five dial-up settings left empty
struct ConnectionData {
    std::uint32_t kind;
    void* dial_up[5];
    std::uint32_t unused[2];
};
static_assert(sizeof(ConnectionData) == 0x20, "polcore reads 8 dwords");

// One of the lists the viewer loads after logging in: `setup` gives a ticket (one of polcore's 4 profile slots), `check`
// polls it (0 under way, 1 loaded, negative failed)
struct Load {
    const wchar_t* name;
    int setup;
    int check;
    int ticket;
    int result;
};
using Status = std::array<Load, 1>;
using Lists = std::array<Load, 4>;
constexpr Status kStatus = {{{L"status", 0x0176, 0x0177, 0, 0}}};
constexpr Lists kLists = {{{L"friends", 0x00A3, 0x00A4, 0, 0},
                           {L"names", 0x00AB, 0x00AC, 0, 0},
                           {L"characters", 0x00AF, 0x00B0, 0, 0},
                           {L"groups", 0x017F, 0x0180, 0, 0}}};

// After a drop, one step each frame
enum class Reconnect { Connected, Waiting, Opening, LoadingStatus, LoadingLists, Reloading };

Command* g_table = nullptr;
std::uint8_t g_password[17] = {}; // encoded, kept for reconnecting
int g_slot = 0;
Command g_poll = nullptr;              // polcore's kPolconPoll
Command g_set_event_handler = nullptr; // polcore's kSetEventHandler
void* g_game_handler = nullptr;        // FFXiMain's; each IRC open puts polcore's own back
Reconnect g_phase = Reconnect::Connected;
ULONGLONG g_until = 0;
bool g_status_loaded = false;
Status g_status{};
Lists g_lists{};

// polcore's IRC cipher, replaced: a plain copy (TLS carries it)
void __cdecl plain_copy(const std::uint8_t* source, std::uint8_t* destination, std::int32_t length, void*, std::int32_t)
{
    if (length > 0 && source != destination)
        std::memmove(destination, source, static_cast<size_t>(length));
}

// Turns polcore's IRC cipher off, found by its call on IRC's send path; false (reported) if this polcore hasn't it
bool turn_off_cipher(HMODULE polcore)
{
    // push 1; push edx; lea eax,[ebx+8]; push edi; lea ecx,[esp+1Ch]; push eax; push ecx; call cipher
    const std::uintptr_t site = scan::find(polcore, "6A 01 52 8D 43 08 57 8D 4C 24 1C 50 51 E8");
    if (site == 0) {
        report(L"this PlayOnline (polcore) isn't one VanaCore knows (not found: IRC cipher)");
        return false;
    }
    const std::uintptr_t call_at = site + 13;
    const auto offset = static_cast<std::int32_t>(scan::operand(call_at, 1));
    void* const cipher = reinterpret_cast<void*>(call_at + 5 + offset);
    if (!imports::jump(cipher, reinterpret_cast<void*>(&plain_copy))) {
        report(L"couldn't turn PlayOnline's own cipher off (error %lu)", GetLastError());
        return false;
    }
    return true;
}

// The English texts of PlayOnline's friend, group and character name messages (polcore's own are Japanese; the viewer
// would load these from its string table), as xiloader 2.2 sets them
void english_texts(Command* table)
{
    static const char* const kTitles[] = {
        "Let's be friends!",
        "Friend registration accepted",
        "Friend registration declined",
        "Deleted",
        "Please delete.",
        "Would you like to join a friend group?",
        "Group registration accepted",
        "Group registration declined",
        "Removed from friend group",
        "Friend group disbanded",
    };
    // the same %s as the Japanese they stand for; 3 stays polcore's
    static const char* const kTexts[] = {
        "Would you like to be friends?",
        "%s accepted friend registration.\nWill be added to Friend List.",
        "%s declined friend registration.",
        nullptr,
        "The name you entered is unavailable.\nPlease choose another name.",
        "%s has agreed to join\nthe group \"%s.\"",
        "%s has declined to join\nthe group \"%s.\"",
        "You have been removed from\nthe group \"%s.\"",
        "The group \"%s\"\nhas been disbanded.",
    };
    for (int i = 0; i < static_cast<int>(std::size(kTitles)); ++i)
        table[kSetMessageTitle](i, kTitles[i]);
    for (int i = 0; i < static_cast<int>(std::size(kTexts)); ++i)
        if (kTexts[i] != nullptr)
            table[kSetMessageText](i, kTexts[i]);
}

// Opens the PlayOnline connection, to the IRC host. polcore reads its dial-up settings through these pointers, and the
// open overwrites the password and host, so both go in after it.
void open_connection()
{
    static std::uint8_t zero[0x400] = {};
    static ConnectionData connection = {1, {zero, zero, zero, zero, zero}, {0, 0}};
    g_table[kPolconOpen](3, &connection);
    g_table[kSetPassword](g_password, 0);
    std::uint8_t host[0x42] = {};
    g_table[kEncodeHost](host, "ci000.pol.com");
    g_table[kSetPolcomHost](host);
}

// The slot picks the folder for the messages; without message notices polcore marks every incoming one lost
void configure_session()
{
    g_table[kSetUserSlot](g_slot);
    g_table[kMessageNotices](1);
}

// Runs one of polcore's option file steps to its end; true if it did
bool option_step(int check)
{
    int result = 0;
    while ((result = g_table[check]()) == 0) {
        g_table[kPolconIdle]();
        Sleep(1);
    }
    return result == 1;
}

// pub\homeNN\option.bin from the viewer's default, as making an account does: FFXiMain only loads and stores one that's
// there, so without it PlayOnline's settings in the game (the profanity filter) never last
void seed_options(const std::filesystem::path& slot)
{
    const std::filesystem::path file = slot / "option.bin";
    std::error_code error;
    const auto size = std::filesystem::file_size(file, error);
    if (!error && size != 0)
        return;
    // polcore opens it to write without making it
    if (!std::ofstream(file, std::ios::binary)) {
        log::write(L"PlayOnline: couldn't make its option file %ls", file.c_str());
        return;
    }
    g_table[kLoadOptionDefault]();
    bool seeded = option_step(kLoadOptionCheck);
    if (seeded) {
        g_table[kStoreOption]();
        seeded = option_step(kStoreOptionCheck);
    }
    g_table[kFreeOption]();
    if (!seeded)
        std::filesystem::remove(file, error); // empty, it would be loaded as the player's options
    log::write(seeded ? L"PlayOnline: made its option file" : L"PlayOnline: couldn't make its option file");
}

template <size_t N>
void start_loads(std::array<Load, N>& loads)
{
    for (Load& load : loads) {
        load.ticket = g_table[load.setup]();
        load.result = load.ticket < 0 ? load.ticket : 0;
    }
}

// Polls each load still under way once; true when none is
template <size_t N>
bool check_loads(std::array<Load, N>& loads)
{
    bool done = true;
    for (Load& load : loads) {
        if (load.result == 0)
            load.result = g_table[load.check](load.ticket);
        done = done && load.result != 0;
    }
    return done;
}

// Logs each that failed; true if all loaded
template <size_t N>
bool report_loads(const std::array<Load, N>& loads)
{
    bool loaded = true;
    for (const Load& load : loads)
        if (load.result != 1) {
            log::write(L"PlayOnline: couldn't load the %ls list (0x%X)", load.name, static_cast<unsigned>(load.result));
            loaded = false;
        }
    return loaded;
}

// Before the game starts only: waits for them (polcore gives up on one itself after 100 seconds)
template <size_t N>
bool run_loads(std::array<Load, N>& loads)
{
    start_loads(loads);
    while (!check_loads(loads)) {
        g_table[kPolconIdle]();
        Sleep(1);
    }
    return report_loads(loads);
}

ULONGLONG retry_delay()
{
    std::uint32_t random = 0;
    BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&random), sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return kRetryMinMs + random % (kRetryMaxMs - kRetryMinMs + 1);
}

// Randomised, so players a server restart drops don't all come back at once
void retry_later(ULONGLONG now)
{
    g_phase = Reconnect::Waiting;
    g_until = now + retry_delay();
}

void dropped(int poll, ULONGLONG now)
{
    log::write(L"PlayOnline: lost the server's profile server (0x%X); reconnecting", static_cast<unsigned>(poll));
    retry_later(now);
}

void reload_later(ULONGLONG now)
{
    log::write(L"PlayOnline: its lists will be loaded again later");
    g_phase = Reconnect::Reloading;
    g_until = now + retry_delay();
}

void start_status(Reconnect phase)
{
    g_status = kStatus;
    start_loads(g_status);
    g_phase = phase;
}

// The next IRC open gives FFXiMain's event handler back, not polcore's empty default
void keep_game_handler()
{
    if (g_game_handler == nullptr)
        return;
    void* handlers[6] = {nullptr, reinterpret_cast<void*>(g_table[kNoticeHandler]), nullptr,
                         reinterpret_cast<void*>(g_table[kPolconHandler3]), nullptr, g_game_handler};
    g_table[kPolconSetHandlers](handlers);
}

void step_opening(ULONGLONG now)
{
    const int state = g_table[kPolconStep]();
    if (state == kConnected) {
        g_table[kPolconClearError](); // else the poll keeps reporting the drop
        configure_session();
        log::write(L"PlayOnline: back on the server's profile server");
        start_status(Reconnect::LoadingStatus);
    } else if (state == kFailed || state < 0 || now >= g_until) {
        log::write(L"PlayOnline: couldn't reconnect (0x%X); trying again later", static_cast<unsigned>(state));
        retry_later(now);
    }
}

// One step of a reconnect, each frame, from the game's poll (`poll`: polcore's result). A load's ticket keeps its slot
// until it's checked, so loads under way finish if IRC drops; no new ones start after a drop.
void step_reconnect(int poll)
{
    const ULONGLONG now = GetTickCount64();
    switch (g_phase) {
    case Reconnect::Connected:
        if (poll < 0)
            dropped(poll, now);
        break;
    case Reconnect::Waiting:
        if (now >= g_until) {
            keep_game_handler();
            open_connection();
            g_phase = Reconnect::Opening;
            g_until = now + kConnectMs;
        }
        break;
    case Reconnect::Opening:
        step_opening(now);
        break;
    case Reconnect::LoadingStatus:
        if (check_loads(g_status)) {
            g_status_loaded = report_loads(g_status);
            if (poll < 0) {
                dropped(poll, now);
            } else {
                g_lists = kLists;
                start_loads(g_lists);
                g_phase = Reconnect::LoadingLists;
            }
        }
        break;
    case Reconnect::LoadingLists:
        if (check_loads(g_lists)) {
            const bool loaded = report_loads(g_lists);
            if (poll < 0) {
                dropped(poll, now);
            } else if (!g_status_loaded || !loaded) {
                reload_later(now);
            } else {
                log::write(L"PlayOnline: its lists are loaded again");
                g_phase = Reconnect::Connected;
            }
        }
        break;
    case Reconnect::Reloading:
        if (poll < 0)
            dropped(poll, now);
        else if (now >= g_until)
            start_status(Reconnect::LoadingStatus);
        break;
    }
}

// FFXiMain's poll, every frame: a drop isn't its to see (it would end the game with POL-xxxx), and it moves the
// reconnect on
int __cdecl poll_through_drops()
{
    const int result = g_poll();
    step_reconnect(result);
    return result > 0 ? result : 0;
}

int __cdecl keep_event_handler(void* handler)
{
    g_game_handler = handler;
    return g_set_event_handler(handler);
}

// pub\homeNN's folders for PlayOnline's messages, which polcore can't make. Slots 50 to 99 by the account (the viewer
// numbers its accounts 1 to 8), so accounts don't share messages, and retail's are left alone.
std::filesystem::path make_slot(std::uint32_t account)
{
    g_slot = 50 + static_cast<int>(account % 50);
    char name[16];
    sprintf_s(name, "home%02d", g_slot);
    const std::filesystem::path slot = std::filesystem::path(g_install_folder) / "pub" / name;
    for (const char* folder : {"s\\a", "s\\b", "r\\a", "r\\b"}) {
        std::error_code error;
        std::filesystem::create_directories(slot / "msg" / folder, error);
        if (error)
            log::write(L"PlayOnline: couldn't make its message folder %ls (%hs)", (slot / "msg" / folder).c_str(),
                       error.message().c_str());
    }
    return slot;
}

// Its id (the account's, masked and written out by polcore) and a password of its own: polcore signs with it, but the
// server never checks it (the relay's TLS and the session are what it goes by)
void make_identity(std::uint32_t account)
{
    using MaskPolid = std::uint64_t(__cdecl*)(std::uint32_t, std::uint32_t);
    const std::uint64_t masked = reinterpret_cast<MaskPolid>(g_table[kMaskPolid])(account, 0);
    char id[9] = {};
    g_table[kFormatPolid](static_cast<std::uint32_t>(masked), static_cast<std::uint32_t>(masked >> 32), id);
    static const char kCharacters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    std::uint8_t random[15] = {};
    BCryptGenRandom(nullptr, random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    char password[16] = {};
    for (size_t i = 0; i < sizeof(random); ++i)
        password[i] = kCharacters[random[i] % 32];
    g_table[kEncodePassword](g_password, password);
    SecureZeroMemory(password, sizeof(password));
    std::uint8_t encoded[8] = {};
    g_table[kEncodePolid](encoded, id);
    g_table[kSetPolid](encoded);
}

// Waits for polcore's connect state machine to connect or fail; its state
int connect_wait()
{
    const ULONGLONG deadline = GetTickCount64() + kConnectMs;
    int state = 0;
    while (GetTickCount64() < deadline) {
        state = g_table[kPolconStep]();
        if (state == kConnected || state == kFailed || state < 0)
            break;
        g_table[kPolconIdle]();
        Sleep(1);
    }
    return state;
}

// PlayOnline's login, as the viewer's, before the game starts; false (reported) if it can't connect (the game can't
// start without it). Lists that don't load are tried again in the game.
bool log_in(Command* table)
{
    g_table = table;
    make_identity(g_login.account_id);
    const std::filesystem::path slot = make_slot(g_login.account_id);
    open_connection();
    const int state = connect_wait();
    if (state != kConnected) {
        if (g_profile_unreached == 0)
            report(L"PlayOnline couldn't log in to the server's profile server (0x%X)", static_cast<unsigned>(state));
        return false;
    }
    log::write(L"PlayOnline: logged in to the server's profile server");
    configure_session();
    seed_options(slot);
    Status status = kStatus;
    Lists lists = kLists;
    const bool status_loaded = run_loads(status);
    const bool lists_loaded = run_loads(lists);
    if (!status_loaded || !lists_loaded)
        reload_later(GetTickCount64());
    else
        log::write(L"PlayOnline: its lists are loaded");
    return true;
}

// Keeps the game going when PlayOnline's connection drops: two of the table's entries are VanaCore's after this
bool keep_game_on_drops(Command* table)
{
    return replace_entry(table, kPolconPoll, reinterpret_cast<Command>(&poll_through_drops), g_poll) &&
           replace_entry(table, kSetEventHandler, reinterpret_cast<Command>(&keep_event_handler), g_set_event_handler);
}

} // namespace pol
