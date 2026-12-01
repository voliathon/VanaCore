#include "aliases.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <mutex>
#include <string>
#include <vector>

#include "binds.hpp"
#include "chat.hpp"
#include "log.hpp"

namespace vanacore::aliases {
namespace {

struct Alias {
    std::string trigger; // as given (for listing)
    std::string key;     // lower case, for matching
    std::string command;
};

// How many aliases one line goes through at most (each alias once: one that leads back to itself stops there)
constexpr size_t kMaxDepth = 8;
// How many lines it becomes at most (aliases of several commands that are aliases of several more)
constexpr size_t kMaxLines = 64;

std::mutex g_lock;
std::vector<Alias> g_aliases; // in the order they were added
bool g_silent = true;         // aliases.silent

std::string lower(std::string_view text)
{
    std::string out(text);
    for (char& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// An alias's key: its trigger without the leading slashes, lower case. /dt, //dt and dt are the one alias, and a
// line's first word is looked up the same way, so an alias added as "dt" runs when /dt is typed (Ashita's own help
// says "/alias <trigger> <command>", and a trigger given without its slash used to be listed but never run).
std::string key_of(std::string_view trigger)
{
    size_t at = 0;
    while (at < trigger.size() && trigger[at] == '/')
        ++at;
    return lower(trigger.substr(at));
}

void say(const std::string& text)
{
    chat::write(chat::kDefaultMode, chat::header() + text, "VanaCore");
}

void say_error(const std::string& text)
{
    say(chat::colour(chat::kError, text));
}

// The next word of `line` from `at` (spaces between), moving `at` past it
std::string next_word(std::string_view line, size_t& at)
{
    while (at < line.size() && (line[at] == ' ' || line[at] == '\t'))
        ++at;
    const size_t start = at;
    while (at < line.size() && line[at] != ' ' && line[at] != '\t')
        ++at;
    return std::string(line.substr(start, at - start));
}

std::string rest(std::string_view line, size_t at)
{
    while (at < line.size() && (line[at] == ' ' || line[at] == '\t'))
        ++at;
    size_t end = line.size();
    while (end > at && (line[end - 1] == ' ' || line[end - 1] == '\t' || line[end - 1] == '\r'))
        --end;
    return std::string(line.substr(at, end - at));
}

void list()
{
    const std::lock_guard lock(g_lock);
    if (g_aliases.empty()) {
        say("No aliases (/alias <trigger> <command>)");
        return;
    }
    say("Aliases:");
    for (const Alias& alias : g_aliases)
        say("  " + alias.trigger + ": " + alias.command);
}

void add(std::string_view line, size_t at)
{
    Alias alias;
    alias.trigger = next_word(line, at);
    alias.command = rest(line, at);
    if (alias.trigger.empty() || alias.command.empty()) {
        say_error("/alias " + (alias.trigger.empty() ? std::string("add") : alias.trigger) +
                  ": no command (/alias <trigger> <command>)");
        return;
    }
    alias.key = key_of(alias.trigger);
    if (alias.key.empty()) {
        say_error("/alias " + alias.trigger + ": no trigger (/alias <trigger> <command>)");
        return;
    }
    {
        const std::lock_guard lock(g_lock);
        std::erase_if(g_aliases, [&](const Alias& other) { return other.key == alias.key; });
        g_aliases.push_back(alias);
    }
    log::write(L"Aliases: %hs runs \"%hs\"", alias.trigger.c_str(), alias.command.c_str());
    if (!g_silent)
        say("Alias " + alias.trigger + " runs " + alias.command);
}

void remove(std::string_view line, size_t at)
{
    const std::string trigger = next_word(line, at);
    if (trigger.empty()) {
        say_error("/alias delete <trigger>");
        return;
    }
    const std::string key = key_of(trigger);
    size_t removed = 0;
    {
        const std::lock_guard lock(g_lock);
        removed = std::erase_if(g_aliases, [&](const Alias& other) { return other.key == key; });
    }
    log::write(L"Aliases: %hs %hs", trigger.c_str(), removed != 0 ? "removed" : "wasn't one");
    if (!g_silent)
        say(removed != 0 ? "Removed the alias " + trigger : trigger + " isn't an alias");
}

// The alias a line's first word is, or null; `at` after that word. A command's line only: an alias is a command's name,
// so plain chat ("dt incoming") is never expanded.
const Alias* alias_of(std::string_view line, size_t& at)
{
    const std::string word = next_word(line, at);
    if (word.empty() || word[0] != '/')
        return nullptr;
    const std::string key = key_of(word);
    const auto alias = std::find_if(g_aliases.begin(), g_aliases.end(), [&](const Alias& each) { return each.key == key; });
    return alias != g_aliases.end() ? &*alias : nullptr;
}

// An alias's command as the lines it runs: itself, or several split at each ;
std::vector<std::string> lines_of(const Alias& alias)
{
    if (alias.command.find(';') == std::string::npos)
        return {alias.command};
    std::vector<std::string> lines = binds::script_lines(alias.command);
    if (lines.empty())
        lines.push_back(alias.command);
    return lines;
}

// `line` as the lines it runs, put at the end of `out`: aliases in `used` (those it came from) aren't expanded again
void expand_line(const std::string& line, std::vector<std::string>& used, std::vector<std::string>& out)
{
    if (out.size() >= kMaxLines)
        return;
    size_t at = 0;
    const Alias* alias = alias_of(line, at);
    if (alias == nullptr || used.size() >= kMaxDepth || std::find(used.begin(), used.end(), alias->key) != used.end()) {
        out.push_back(line);
        return;
    }
    std::vector<std::string> lines = lines_of(*alias);
    lines.back() += line.substr(at);
    used.push_back(alias->key);
    for (const std::string& each : lines)
        expand_line(each, used, out);
    used.pop_back();
}

void clear()
{
    {
        const std::lock_guard lock(g_lock);
        g_aliases.clear();
    }
    log::write(L"Aliases: cleared");
    if (!g_silent)
        say("Cleared every alias");
}

} // namespace

void install(const wchar_t* ini)
{
    g_silent = GetPrivateProfileIntW(L"input", L"aliases.silent", 1, ini) != 0;
    log::write(L"Aliases: aliases.silent=%d", g_silent ? 1 : 0);
}

bool command(std::string_view line)
{
    size_t at = 0;
    const std::string name = lower(next_word(line, at));
    if (name != "/alias" && name != "//alias")
        return false;
    size_t after = at;
    const std::string sub = lower(next_word(line, after));
    if (sub.empty())
        say_error("/alias add <trigger> <command>, /alias <trigger> <command>, /alias delete <trigger>, /alias clear, /alias list");
    else if (sub == "add")
        add(line, after);
    else if (sub == "del" || sub == "delete" || sub == "remove" || sub == "rem")
        remove(line, after);
    else if (sub == "clear")
        clear();
    else if (sub == "list")
        list();
    else
        add(line, at);
    return true;
}

bool expand(std::string_view line, std::vector<std::string>& out)
{
    const std::lock_guard lock(g_lock);
    out.clear();
    size_t at = 0;
    if (g_aliases.empty() || alias_of(line, at) == nullptr)
        return false;
    std::vector<std::string> used;
    expand_line(std::string(line), used, out);
    if (out.size() > 1)
        for (std::string& each : out)
            if (at = 0; alias_of(each, at) != nullptr)
                each.insert(0, 1, kExpanded);
    return true;
}

bool silent()
{
    return g_silent;
}

void set_silent(bool silent)
{
    g_silent = silent;
}

} // namespace vanacore::aliases
