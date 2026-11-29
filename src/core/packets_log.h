// packets.cpp's include unit: [logging] packets.addons, the packets addons and plugins add, in a file of their own.
// Inside vanacore::packets' anonymous namespace, after Waiting.
//
// logs\packets-<date>-<time>.log (log::Report: made at the first packet, kept whether or not [logging] enabled is on), a line a
// packet, the one that added it first: "[superwarp] out 0x01A 28 bytes, seq 0x0392: 1A 0E 92 03 ..." as it went into the
// buffer, its header as VanaCore wrote it. A packet that didn't go says why ("blocked by an addon or plugin", "no room in this
// buffer: held for the next", "dropped: ..."), and one put in the game's own queue (Ashita's QueuePacket) says so: the game
// sends it itself, its sequence written then. VanaCore's own packets (/cancel, the stats window's /checkparam) aren't here.
// Off unless the settings turn it on (/vana > Client > Developer > Logging); followed while the game runs. Diagnostic: the
// file only, nothing in the chat, and at most kAddonLogLines lines a game.

std::atomic<bool> g_addon_log{false};
std::mutex g_addon_log_lock;
log::Report g_addon_report;
std::wstring g_logs;          // <VanaCore>\logs\, with its closing backslash
unsigned g_addon_lines = 0;
bool g_addon_log_failed = false;
constexpr unsigned kAddonLogLines = 20000;

void read_addon_log_setting()
{
    const bool on = !g_ini.empty() && GetPrivateProfileIntW(L"logging", L"packets.addons", 0, g_ini.c_str()) != 0;
    if (on == g_addon_log.exchange(on))
        return;
    log::write(L"Packets: the packets addons and plugins add %ls ([logging] packets.addons)",
               on ? L"are written to logs\\packets-<date>-<time>.log" : L"aren't written down");
}

std::string hex_of(const std::uint8_t* data, size_t size)
{
    static const char kDigits[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(size * 3);
    for (size_t i = 0; i < size; ++i) {
        if (i != 0)
            text += ' ';
        text += kDigits[data[i] >> 4];
        text += kDigits[data[i] & 15];
    }
    return text;
}

// One packet `sender` added (`incoming`: one it gave the game as if from the server), `data` as it is now (`size` bytes, its
// header first); `outcome` after it when it didn't simply go into the buffer. Any thread.
void addon_log(std::string_view sender, bool incoming, const std::uint8_t* data, size_t size, const char* outcome = nullptr)
{
    if (!g_addon_log.load(std::memory_order_relaxed) || sender.empty() || data == nullptr || size < 4)
        return;
    const std::lock_guard lock(g_addon_log_lock);
    if (g_addon_log_failed || g_addon_lines > kAddonLogLines || g_logs.empty())
        return;
    if (!g_addon_report.is_open() && !g_addon_report.open(g_logs, L"packets", log::file_stamp())) {
        g_addon_log_failed = true;
        log::write(L"Packets: logs\\packets-*.log couldn't be made; the packets addons add aren't written down");
        return;
    }
    if (++g_addon_lines > kAddonLogLines) {
        g_addon_report.write("(" + std::to_string(kAddonLogLines) + " packets written: no more this game)");
        return;
    }
    const unsigned id = (data[0] | data[1] << 8) & 0x1FF;
    char head[96];
    std::snprintf(head, sizeof head, "] %s 0x%03X %zu bytes, seq 0x%04X: ", incoming ? "in " : "out", id, size,
                  static_cast<unsigned>(data[2] | data[3] << 8));
    std::string line = "[" + std::string(sender) + head + hex_of(data, size);
    if (outcome != nullptr)
        line += std::string(" (") + outcome + ")";
    g_addon_report.write(line);
}

// The name packets::inject's callers give for the one adding a packet: an Ashita addon's "addon <name>" is its name
std::string sender_name(std::string_view sender)
{
    if (sender.size() > 6 && sender.substr(0, 6) == "addon ")
        sender.remove_prefix(6);
    return std::string(sender);
}
