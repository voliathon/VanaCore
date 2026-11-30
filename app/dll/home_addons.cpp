// The Addons tab: VanaCore's one collection of addons and plugins (addons\ashita, addons\windower, addons\vanacore,
// plugins\ashita, plugins\windower), a switch each for whether the server picked loads it at start: a /addon load (or
// /plugin load) line in its boot script, scripts\boot.txt for Retail, scripts\boot.<id>.txt for a private server (its
// settings file's [addons] boot=, which VanaCore runs). From Ashita / From Windower: the player picks the folder they played
// with and its addons, plugins, scripts and boot script come over into the collection (migrate.h), its loads into this
// server's boot script, in the background with a bar, asked first with what was found.
#include "home.h"

#include <shellapi.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iterator>
#include <thread>

namespace vcapp {

namespace {

bool exists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring plural(int n, const wchar_t* one, const wchar_t* many)
{
    return std::to_wstring(n) + L" " + (n == 1 ? one : many);
}

std::string utf8(const std::wstring& text)
{
    if (text.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string lower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A script's words (split at spaces and tabs)
std::vector<std::string> words(const std::string& line)
{
    std::vector<std::string> out;
    std::string word;
    for (const char c : line + " ") {
        if (c == ' ' || c == '\t') {
            if (!word.empty())
                out.push_back(word);
            word.clear();
        } else {
            word += c;
        }
    }
    return out;
}

// The addons VanaCore comes with, the list's top in this order (as src\core\addons.cpp's kOwnDefaults and kOwnAlwaysOn have the
// first three: they load at start without a boot script's line, /vana always)
struct Own {
    const wchar_t* name;
    bool at_start, locked;
};
constexpr Own kOwn[] = {{L"vana", true, true},        {L"vanastore", true, false},   {L"keybinds", true, false},
                        {L"freecam", false, false},   {L"loadscreen", false, false}, {L"actorscale", false, false},
                        {L"apiexplorer", false, false}, {L"mcp", false, false},      {L"sendkey", false, false}};

// Not on the list: what isn't an addon (libs)
bool listed(const std::wstring& kind, const std::wstring& name)
{
    if (_wcsicmp(name.c_str(), L"libs") == 0 || _wcsicmp(name.c_str(), L"res") == 0)
        return false;
    if (kind != L"vanacore")
        return true;
    return _wcsicmp(name.c_str(), L"vanacore") != 0;
}

// In addons\vanacore
template <class A>
bool is_own(const A& a)
{
    return !a.plugin && a.kind == L"vanacore";
}

// A boot script's lines (UTF-8, its BOM taken off), whether it had one and its line ends were CRLF
struct Script {
    std::vector<std::string> lines;
    bool bom = false, crlf = true;
};

Script read_script(const std::wstring& path)
{
    Script s;
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"rb") != 0 || file == nullptr)
        return s;
    std::string text;
    char buffer[4096];
    for (std::size_t n; (n = fread(buffer, 1, sizeof buffer, file)) > 0;)
        text.append(buffer, n);
    fclose(file);
    s.bom = text.rfind("\xEF\xBB\xBF", 0) == 0;
    if (s.bom)
        text.erase(0, 3);
    s.crlf = text.find("\r\n") != std::string::npos || text.find('\n') == std::string::npos;
    for (std::size_t start = 0; start < text.size();) {
        std::size_t end = text.find('\n', start);
        end = end == std::string::npos ? text.size() : end;
        std::string line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        s.lines.push_back(line);
        start = end + 1;
    }
    return s;
}

bool write_script(const std::wstring& path, const Script& s)
{
    std::string out = s.bom ? "\xEF\xBB\xBF" : "";
    for (const std::string& line : s.lines)
        out += line + (s.crlf ? "\r\n" : "\n");
    FILE* file = nullptr;
    if (_wfopen_s(&file, path.c_str(), L"wb") != 0 || file == nullptr)
        return false;
    const bool ok = fwrite(out.data(), 1, out.size(), file) == out.size();
    fclose(file);
    return ok;
}

// A /addon load or /plugin load line: its names, and its kind (the last word when it's ashita, windower or vanacore; ""
// none). False for any other line.
bool load_line(const std::string& line, bool plugin, std::vector<std::string>& names, std::string& kind)
{
    const std::vector<std::string> parts = words(line);
    const std::string word = plugin ? "plugin" : "addon";
    if (parts.size() < 3 || (lower(parts[0]) != "/" + word && lower(parts[0]) != "//" + word) || lower(parts[1]) != "load")
        return false;
    names.assign(parts.begin() + 2, parts.end());
    kind.clear();
    const std::string last = lower(names.back());
    if (names.size() > 1 && (last == "ashita" || last == "windower" || last == "vanacore"))
        kind = last, names.pop_back();
    return true;
}

} // namespace

// A server's boot script: its settings file's [addons] boot= when it's a file name ending .txt, else boot.txt (as VanaCore)
std::wstring Home::boot_name(const Server& s) const
{
    wchar_t text[MAX_PATH] = {};
    GetPrivateProfileStringW(L"addons", L"boot", L"", text, MAX_PATH, server_ini(s).c_str());
    std::wstring name = text;
    name.erase(0, name.find_first_not_of(L" \t"));
    name.erase(name.find_last_not_of(L" \t") + 1);
    const bool ok = name.size() > 4 && name.find_first_of(L"\\/:*?\"<>|") == std::wstring::npos && name.find(L"..") == std::wstring::npos &&
                    _wcsicmp(name.c_str() + name.size() - 4, L".txt") == 0;
    return ok ? name : L"boot.txt";
}

// A private server's own boot script: [addons] boot=boot.<id>.txt in its settings file (`fresh`: even when it names another,
// a new server's copy of Retail's having Retail's), made from Retail's boot.txt when it isn't there, so it starts with what
// Retail loads
void Home::ensure_boot(const Server& s, bool fresh)
{
    if (s.retail() || !exists(server_ini(s)))
        return;
    wchar_t text[MAX_PATH] = {};
    GetPrivateProfileStringW(L"addons", L"boot", L"", text, MAX_PATH, server_ini(s).c_str());
    if (fresh || text[0] == 0) {
        const std::wstring name = L"boot." + s.id + L".txt";
        set_in(server_ini(s), L"addons", L"boot", &name);
    }
    const std::wstring scripts = dir_ + L"\\scripts", path = scripts + L"\\" + boot_name(s);
    if (exists(path))
        return;
    CreateDirectoryW(scripts.c_str(), nullptr);
    if (!CopyFileW((scripts + L"\\boot.txt").c_str(), path.c_str(), TRUE))
        write_script(path, Script{});
}

// The collection, each with whether the server's boot script loads it, the ones VanaCore comes with first (a bundled one there
// yet or not): those that load by themselves are on unless the server's settings file has [addons] <name>=0
void Home::load_addons()
{
    addons_.clear();
    static const struct {
        const wchar_t *folder, *kind;
        bool plugin;
    } kPlaces[] = {{L"addons\\ashita", L"ashita", false}, {L"addons\\windower", L"windower", false}, {L"addons\\vanacore", L"vanacore", false},
                   {L"plugins\\ashita", L"ashita", true}, {L"plugins\\windower", L"windower", true}};
    for (const auto& place : kPlaces) {
        WIN32_FIND_DATAW found{};
        const HANDLE find = FindFirstFileW((dir_ + L"\\" + place.folder + L"\\*").c_str(), &found);
        if (find == INVALID_HANDLE_VALUE)
            continue;
        do {
            std::wstring name = found.cFileName;
            const bool folder = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (name == L"." || name == L".." || folder == place.plugin)
                continue;
            if (place.plugin) {
                if (name.size() < 5 || _wcsicmp(name.c_str() + name.size() - 4, L".dll") != 0)
                    continue;
                name.resize(name.size() - 4);
            } else if (!listed(place.kind, name)) {
                continue;
            }
            addons_.push_back({name, place.kind, place.plugin, false});
        } while (FindNextFileW(find, &found));
        FindClose(find);
    }
    for (const bundled::Addon& b : bundled::list())
        if (std::none_of(addons_.begin(), addons_.end(), [&](const Addon& a) { return is_own(a) && _wcsicmp(a.name.c_str(), b.name) == 0; }))
            addons_.push_back({b.name, L"vanacore", false, false});
    for (Addon& a : addons_) {
        for (int i = 0; i < static_cast<int>(std::size(kOwn)) && is_own(a); ++i)
            if (_wcsicmp(a.name.c_str(), kOwn[i].name) == 0)
                a.rank = i + 1, a.at_start = kOwn[i].at_start, a.locked = kOwn[i].locked;
        for (int i = 0; i < static_cast<int>(bundled::list().size()) && is_own(a); ++i)
            if (_wcsicmp(a.name.c_str(), bundled::list()[static_cast<std::size_t>(i)].name) == 0)
                a.bundled = i;
        if (a.at_start)
            a.on = a.locked || ini_on(a.name);
    }
    std::sort(addons_.begin(), addons_.end(), [](const Addon& a, const Addon& b) {
        if (a.rank != b.rank)
            return a.rank != 0 && (b.rank == 0 || a.rank < b.rank);
        const int c = _wcsicmp(a.name.c_str(), b.name.c_str());
        return c != 0 ? c < 0 : a.plugin < b.plugin;
    });
    const Script script = read_script(dir_ + L"\\scripts\\" + boot_name(current()));
    for (const std::string& line : script.lines)
        for (const bool plugin : {false, true}) {
            std::vector<std::string> names;
            std::string kind;
            if (!load_line(line, plugin, names, kind))
                continue;
            for (Addon& a : addons_) {
                if (a.at_start || a.plugin != plugin || (!kind.empty() && kind != utf8(a.kind)))
                    continue;
                for (const std::string& n : names)
                    if (lower(n) == lower(utf8(a.name)))
                        a.on = true;
            }
        }
}

// The [addons] <name> in the server's settings file of one that loads by itself: on unless it's 0 (VanaCore's default)
bool Home::ini_on(const std::wstring& name) const
{
    return GetPrivateProfileIntW(L"addons", name.c_str(), 1, ini_.c_str()) != 0;
}

// One switched: on, a `/addon load <name> <kind>` (or /plugin) line at the boot script's end; off, its name taken out of each
// line that loads it (a line left with nothing but its kind taken out). One that loads by itself: [addons] <name>=1 or 0,
// and off takes out such a line too (it'd load it after all); /vana isn't switched.
void Home::toggle_addon(int index)
{
    if (index < 0 || index >= static_cast<int>(addons_.size()))
        return;
    Addon& a = addons_[index];
    if (a.locked)
        return;
    const std::wstring path = dir_ + L"\\scripts\\" + boot_name(current());
    Script script = read_script(path);
    bool changed = false;
    const std::string name = utf8(a.name), kind = utf8(a.kind), word = a.plugin ? "plugin" : "addon";
    if (a.on) {
        for (std::size_t i = script.lines.size(); i-- > 0;) {
            std::vector<std::string> names;
            std::string line_kind;
            if (!load_line(script.lines[i], a.plugin, names, line_kind) || (!line_kind.empty() && line_kind != kind))
                continue;
            const auto had = names.size();
            names.erase(std::remove_if(names.begin(), names.end(), [&](const std::string& n) { return lower(n) == lower(name); }), names.end());
            if (names.size() == had)
                continue;
            changed = true;
            if (names.empty()) {
                script.lines.erase(script.lines.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                std::string rest;
                for (const std::string& n : names)
                    rest += " " + n;
                script.lines[i] = "/" + word + " load" + rest + (line_kind.empty() ? "" : " " + line_kind);
            }
        }
    } else if (!a.at_start) {
        while (!script.lines.empty() && script.lines.back().empty()) // (the file's last line end, not an empty line between)
            script.lines.pop_back();
        script.lines.push_back("/" + word + " load " + name + " " + kind);
    }
    if (a.at_start) {
        const std::wstring value = a.on ? L"0" : L"1";
        ini_set(L"addons", a.name.c_str(), &value);
        if (changed)
            write_script(path, script);
        a.on = ini_on(a.name);
        return;
    }
    CreateDirectoryW((dir_ + L"\\scripts").c_str(), nullptr);
    if (write_script(path, script))
        a.on = !a.on;
}

// From Ashita / From Windower: the folder picked, what's in it said and asked, then copied on a thread of its own
void Home::start_migrate(migrate::Kind kind)
{
    if (migration_->running)
        return;
    const wchar_t* name = migrate::name_of(kind);
    const std::wstring picked = pick_folder(kind == migrate::Kind::Ashita ? L"Your Ashita folder (with Ashita-cli.exe, addons and plugins)"
                                                                          : L"Your Windower folder (with Windower.exe, addons and plugins)");
    if (picked.empty())
        return;
    auto found = std::make_shared<migrate::Found>();
    std::wstring why;
    if (!migrate::find(kind, picked, dir_, *found, why)) {
        MessageBoxW(window_, why.c_str(), L"VanaCore", MB_OK | MB_ICONWARNING);
        return;
    }
    const std::wstring boot = boot_name(current());
    std::wstring ask = std::wstring(name) + L" in " + found->root + L" has:\n\n" + plural(static_cast<int>(found->addons.size()), L"addon", L"addons") +
                       L", " + plural(static_cast<int>(found->plugins.size()), L"plugin", L"plugins") + L", " +
                       plural(static_cast<int>(found->scripts.size()), L"script", L"scripts");
    if (!found->configs.empty())
        ask += L", their settings (config\\)";
    if (!found->script.empty())
        ask += L"\n" + found->script.substr(found->script.find_last_of(L'\\') + 1) + L": " + plural(found->loads, L"addon or plugin", L"addons and plugins") +
               L" it loads, and its other lines, for " + current().name + L"'s " + boot;
    ask += std::wstring(L"\n\nCopy them into VanaCore? They go in its ") + (kind == migrate::Kind::Ashita ? L"addons\\ashita and plugins\\ashita" : L"addons\\windower and plugins\\windower") +
           L" folders. Nothing VanaCore has already is replaced, and " + boot + L" is kept as it was in " + boot + L".before-migrate.";
    if (MessageBoxW(window_, ask.c_str(), L"VanaCore", MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
        return;
    run_migrate({found}, boot);
}

// `found`'s installs copied in turn on a thread of their own (the Addons tab's bar), their loads into the boot script
// scripts\<boot>, what they did added up
void Home::run_migrate(std::vector<std::shared_ptr<migrate::Found>> found, const std::wstring& boot)
{
    if (migration_->running || found.empty())
        return;
    {
        std::lock_guard<std::mutex> lock(migration_->mutex);
        migration_->running = true;
        migration_->done = false;
        migration_->kind = found.front()->kind;
        migration_->now.clear();
        migration_->progress = 0;
    }
    auto state = migration_;
    const std::wstring dir = dir_;
    const HWND window = window_;
    std::thread([state, found, dir, window, boot] {
        migrate::Result all;
        for (const auto& one : found) {
            const migrate::Result r = migrate::run(
                *one, dir,
                [&](const std::wstring& now, int done, int total) {
                    {
                        std::lock_guard<std::mutex> lock(state->mutex);
                        state->now = now;
                    }
                    state->progress = total > 0 ? static_cast<float>(done) / static_cast<float>(total) : 1.0f;
                    PostMessageW(window, ui::kRedraw, 0, 0);
                },
                boot);
            all.addons += r.addons, all.plugins += r.plugins, all.configs += r.configs, all.scripts += r.scripts;
            all.files += r.files, all.kept += r.kept, all.failed += r.failed, all.lines += r.lines, all.loads += r.loads;
            all.boot_failed = all.boot_failed || r.boot_failed;
        }
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->result = all;
            state->done = true;
            state->fresh = true;
        }
        state->running = false;
        PostMessageW(window, ui::kRedraw, 0, 0);
    }).detach();
}

void Home::page_addons(const D2D1_RECT_F& r)
{
    bool done = false, fresh = false;
    std::wstring now;
    migrate::Result result;
    {
        std::lock_guard<std::mutex> lock(migration_->mutex);
        done = migration_->done;
        fresh = migration_->fresh;
        migration_->fresh = false;
        now = migration_->now;
        result = migration_->result;
    }
    if (fresh)
        load_addons();
    const bool running = migration_->running;
    const Server& s = current();
    const std::wstring boot = boot_name(s);
    // the head: the tab's name and how many load; the boot script and the folder at its right
    float y = r.top + 8;
    const float ow = ui::kButtonH, h = ui::kButtonH / 2;
    const D2D1_RECT_F folder = D2D1::RectF(r.right - ow, y - h, r.right, y + h);
    const float bw = canvas_.button_width(boot, ui::icon::open);
    const D2D1_RECT_F open = D2D1::RectF(folder.left - 6 - bw, y - h, folder.left - 6, y + h);
    canvas_.button(open, boot, ui::Button::Secondary, t_of(kOpenBoot), true, ui::icon::open);
    canvas_.button(folder, L"", ui::Button::Ghost, t_of(kOpenAddons), true, ui::icon::folder);
    hits_.add(kOpenBoot, open);
    hits_.add(kOpenAddons, folder);
    tip(kOpenBoot, L"Open scripts\\" + boot + L": what " + s.name + L" runs at every start");
    tip(kOpenAddons, L"Open VanaCore's addons folder: every server's");
    canvas_.text(L"ADDONS", ui::Font::Label, r.left, y, ui::rgb(ui::pal::dim));
    int on = 0;
    for (const Addon& a : addons_)
        on += a.on ? 1 : 0;
    canvas_.text(canvas_.fit(std::to_wstring(on) + L" of " + std::to_wstring(addons_.size()) + L" load when " + s.name + L" starts", ui::Font::Small,
                             open.left - 12 - (r.left + 64), false),
                 ui::Font::Small, r.left + 64, y, ui::rgb(ui::pal::faint));
    y += 24;
    canvas_.line(r.left, y, r.right, y, ui::rgb(ui::pal::white, 0.08f));
    // the list: a switch, the name, its kind
    const float foot = r.bottom - 44, row = 28, top = y + 2;
    const int rows = std::max(1, static_cast<int>((foot - top) / row)), count = static_cast<int>(addons_.size());
    if (count == 0) {
        canvas_.text(L"No addons or plugins in VanaCore yet: bring yours over from Ashita or Windower", ui::Font::Small, r.left, top + row / 2,
                     ui::rgb(ui::pal::dim));
    } else {
        addons_scroll_ = std::max(0, std::min(addons_scroll_, count - rows));
        for (int k = 0; k < rows && addons_scroll_ + k < count; ++k) {
            const int i = addons_scroll_ + k;
            const Addon& a = addons_[i];
            const float cy = top + k * row + row / 2;
            const bool over = hover_ == kAddonRow + i;
            if (over && !a.locked)
                canvas_.fill(r.left - 6, cy - row / 2 + 1, r.right - r.left + 12, row - 2, 4, ui::rgb(ui::pal::white, 0.04f));
            canvas_.toggle(r.left, cy, a.on, over && !a.locked, !a.locked);
            const std::wstring name = a.bundled >= 0 ? bundled::list()[static_cast<std::size_t>(a.bundled)].title : a.name;
            canvas_.text(canvas_.fit(name, ui::Font::Body, 220, false), ui::Font::Body, r.left + 42, cy - 1, ui::rgb(a.on ? ui::pal::text : ui::pal::text2));
            const std::wstring kind = a.rank > 0 ? L"Bundled" : std::wstring(a.kind == L"ashita" ? L"Ashita" : a.kind == L"windower" ? L"Windower" : L"VanaCore") +
                                      (a.plugin ? L" plugin" : L" addon");
            const float kw = canvas_.text_width(kind, ui::Font::Small) + 14, kx = a.rank > 0 ? r.left + 150 : r.left + 272;
            canvas_.outline(kx, cy - 9, kw, 18, 9, ui::rgb(ui::pal::white, 0.14f));
            canvas_.text(kind, ui::Font::Small, kx + 7, cy, ui::rgb(ui::pal::dim));
            if (a.bundled >= 0) // (its status first: it lies on the row)
                draw_bundled(a.bundled, r.right, cy);
            hits_.add(kAddonRow + i, D2D1::RectF(r.left - 6, cy - row / 2, r.right + 6, cy + row / 2));
            tip(kAddonRow + i, a.locked ? std::wstring(L"VanaCore's own window: always on")
                               : a.on ? L"Loads when " + s.name + L" starts: click to stop it" : L"Click to load it when " + s.name + L" starts");
        }
        if (count > rows) { // where in the list
            const float hh = foot - top;
            canvas_.fill(r.right + 9, top + hh * addons_scroll_ / count, 2, std::max(12.0f, hh * rows / count), 1, ui::rgb(ui::pal::white, 0.25f));
        }
    }
    // the foot: From Ashita, From Windower, and the copy going on (a bar) or what it did
    const float by = r.bottom - ui::kButtonH / 2;
    canvas_.line(r.left, foot + 4, r.right, foot + 4, ui::rgb(ui::pal::white, 0.08f));
    float x = r.left;
    static const wchar_t* const kFrom[] = {L"From Ashita\x2026", L"From Windower\x2026"};
    for (int k = 0; k < 2; ++k) {
        const float w = canvas_.button_width(kFrom[k], ui::icon::download);
        const D2D1_RECT_F b = D2D1::RectF(x, by - h, x + w, by + h);
        canvas_.button(b, kFrom[k], ui::Button::Secondary, t_of(kFromAshita + k), !running, ui::icon::download);
        if (!running)
            hits_.add(kFromAshita + k, b);
        tip(kFromAshita + k, k == 0 ? L"Copy an Ashita folder's addons and plugins into VanaCore" : L"Copy a Windower folder's addons and plugins into VanaCore");
        x = b.right + 8;
    }
    const float room = r.right - x - 8;
    if (running) {
        canvas_.text(canvas_.fit(L"Copying " + now + L"\x2026", ui::Font::Small, room, true), ui::Font::Small, x + 8, by - 8, ui::rgb(ui::pal::text2));
        canvas_.bar(x + 8, by + 6, room, migration_->progress);
    } else if (done) {
        const bool bad = result.failed > 0 || result.boot_failed;
        const std::wstring line = result.addons + result.plugins == 0 && result.lines == 0
                                      ? L"Nothing new: VanaCore had it all already"
                                      : plural(result.addons, L"addon", L"addons") + L", " + plural(result.plugins, L"plugin", L"plugins") + L" copied" +
                                            (result.loads > 0 ? L", " + plural(result.loads, L"load", L"loads") + L" added" : L"") +
                                            (bad ? L" (some couldn't be)" : L"");
        canvas_.text(canvas_.fit(line, ui::Font::Small, room, false), ui::Font::Small, x + 8, by, ui::rgb(bad ? ui::pal::amber : ui::pal::teal));
    }
}

// A click on the Addons tab's controls: true when there's something new to draw
bool Home::press_addons(int hit)
{
    if (hit == kFromAshita || hit == kFromWindower) {
        start_migrate(hit == kFromAshita ? migrate::Kind::Ashita : migrate::Kind::Windower);
        return true;
    }
    if (hit == kOpenBoot) {
        const std::wstring boot = dir_ + L"\\scripts\\" + boot_name(current());
        if (exists(boot))
            ShellExecuteW(window_, nullptr, L"notepad.exe", (L"\"" + boot + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
        return true;
    }
    if (hit == kOpenAddons) {
        open(dir_ + L"\\addons");
        return true;
    }
    if (hit >= kAddonRow && hit < kDropItem) {
        toggle_addon(hit - kAddonRow);
        return true;
    }
    return false;
}

} // namespace vcapp
