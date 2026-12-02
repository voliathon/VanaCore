// How much of an addon's errors reaches the log and the chat log (addons.cpp's report): each kind of error (its first
// line) in full the first time, a few kinds a minute, and what's held back as one count in the log a minute later. An
// addon erroring on every frame wrote nothing new after its first line, but two errors in turn wrote both every frame.
// addons.cpp includes this inside its anonymous namespace, before its Addon; it is no file of its own.
#pragma once

constexpr ULONGLONG kErrorWindowMs = 60000;  // the window the lines below are counted over
constexpr int kErrorKindsPerWindow = 5;       // kinds written in full in a window, at most
constexpr std::size_t kErrorKindsKept = 64;   // kinds remembered as written: past it, a new kind is only counted

struct ErrorLog {
    std::unordered_set<std::string> written; // the kinds written in full already
    ULONGLONG window_start = 0; // 0: no window open (no error since the last one ended)
    int window_kinds = 0;       // kinds written in full in this window
    int held = 0;               // errors only counted in this window
    int held_new = 0;           // of them, kinds never written
    std::string last_held;      // the last one counted, for the count's line
    bool quiet_said = false;    // the chat line that errors are only counted now was shown: no more chat lines after it
};

enum class ErrorWrite {
    Full,      // the log in full, the chat log its first line
    Held,      // only counted
    HeldFirst, // only counted, the first new kind held back: say so in the chat log once
};

// What to write for an error whose first line is `kind`.
inline ErrorWrite note_error(ErrorLog& log, const std::string& kind, ULONGLONG now)
{
    if (log.window_start == 0)
        log.window_start = now;
    const bool known = log.written.find(kind) != log.written.end();
    if (!known && log.window_kinds < kErrorKindsPerWindow && log.written.size() < kErrorKindsKept) {
        log.written.insert(kind);
        ++log.window_kinds;
        return ErrorWrite::Full;
    }
    ++log.held;
    log.held_new += known ? 0 : 1;
    log.last_held = kind;
    if (known || log.quiet_said)
        return ErrorWrite::Held;
    log.quiet_said = true;
    return ErrorWrite::HeldFirst;
}

// The count's line for a window that has ended with errors held back (empty when there's none), and the window closed.
inline std::string due_errors(ErrorLog& log, ULONGLONG now, bool closing = false)
{
    if (log.window_start == 0 || (!closing && now - log.window_start < kErrorWindowMs))
        return {};
    std::string line;
    if (log.held > 0)
        line = std::to_string(log.held) + " more error" + (log.held == 1 ? "" : "s") + " in the last " +
               std::to_string((now - log.window_start + 500) / 1000) + " s, not written (" +
               std::to_string(log.held_new) + " of a kind not written before); the last: " + log.last_held;
    log.window_start = 0;
    log.window_kinds = log.held = log.held_new = 0;
    log.last_held.clear();
    return line;
}
