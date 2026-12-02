#include "smoothfps.hpp"

#include <windows.h>

#include <psapi.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// TrueFPS's engine, as its plugin has it (third_party\truefps\README.md); its own warnings are its own
#pragma warning(push, 0)
#pragma warning(disable : 4100 4127 4189 4244 4245 4267 4389 4456 4457 4458 4459 4505 4701 4702 4703 4706)
#include "../../third_party/truefps/caret.h"
#include "../../third_party/truefps/cutscene.h"
#include "../../third_party/truefps/smooth.h"
#include "../../third_party/truefps/watchdog.h"
#pragma warning(pop)

#include "game.hpp"
#include "log.hpp"

#pragma comment(lib, "psapi.lib")

// What TrueFPS's plugin (truefps.cpp, v1.3) does around its engine, done by VanaCore: resolve() is its resolve, frame()
// its Direct3DPresent. Left out: its window, commands, FPS counter, frame log, settings and log files, the cutscene
// speed-up, and its pacing and divisor (framerate.cpp's here). Also left out: the precise Sleep it puts in the game's own
// frame rate wait, which VanaCore skips (framerate.cpp, kWait). The game's timer is VanaCore's only while smooth timing is
// wanted, and given back when it isn't (TrueFPS keeps it till it's unloaded).

namespace vanacore::smoothfps {
namespace {

namespace tf = truefps;

tf::Module g_client;
bool g_prepared = false; // resolve() ran
bool g_failed = false;   // the game's timing wasn't found, or couldn't be taken: off for the session
bool g_running = false;  // on the smooth clock this frame

tf::JumpSite g_step_sites[2]; // the two step accessors (kStepPattern), each jumped to stepStub
bool g_step_resolved = false;
bool g_step_stuck = false; // a jump couldn't be taken out: no more tries this session

tf::CallSite g_move; // player movement's read of the frame's 60ths (kMovePattern)
bool g_move_resolved = false;
bool g_move_stuck = false;
int g_move_fails = 0;
constexpr int kMoveWriteTries = 10;
bool g_move_said = false, g_move_remove_said = false;

tf::SmoothSites g_smooth; // every routine's sites (smooth.h)

tf::WatchdogSite g_watchdog; // the connection timeout counter
tf::WatchdogClock g_watchdog_clock;
bool g_watchdog_resolved = false, g_watchdog_waiting = false;
tf::CaretSite g_caret; // the chat cursor's blink
tf::CaretClock g_caret_clock;
bool g_caret_resolved = false;
tf::MenuCursorSite g_menu_sites[tf::kMenuCursorCount];
tf::MenuCursorClock g_menu_clocks[tf::kMenuCursorCount];
uintptr_t g_camera_grace_slot = 0; // the camera's collision refresh countdown
tf::PacedCountdown g_camera_grace;
bool g_shutdown_resolved = false; // the network shutdown wait at logout
tf::PacedCountdown g_shutdown_wait;

int64_t g_last_frame = 0;
bool g_period = false; // timeBeginPeriod(1) while smooth timing is in use

void say(const char* text)
{
    log::write(L"Smooth timing: %hs", text);
}

// smooth.h's routine log: a routine that couldn't go in or come out, or was retired
void group_log(uint8_t group, const char* what)
{
    log::write(L"Smooth timing: %hs %hs", tf::kGroups[group].name, what);
}

bool find_client()
{
    const HMODULE module = GetModuleHandleW(L"FFXiMain.dll");
    MODULEINFO info{};
    if (module == nullptr || !GetModuleInformation(GetCurrentProcess(), module, &info, sizeof info))
        return false;
    g_client.base = reinterpret_cast<uintptr_t>(info.lpBaseOfDll);
    g_client.size = info.SizeOfImage;
    return true;
}

// The game's counters TrueFPS keeps on the clock besides its routines (truefps.cpp's resolve, its second half)
void resolve_counters(const std::vector<uint8_t>& image)
{
    g_watchdog = tf::resolveWatchdog(image.data(), image.size(), g_client.base);
    g_watchdog_resolved = g_watchdog.ok();
    if (!g_watchdog_resolved)
        say("the connection timeout counter wasn't found: it stays counted in frames");
    g_shutdown_resolved = tf::resolveShutdownWait(image.data(), image.size(), g_client.base, tf::g.appSlot);
    g_camera_grace_slot = tf::resolveCameraGrace(image.data(), image.size(), g_client.base);
    g_caret = tf::resolveCaret(image.data(), image.size(), g_client.base);
    g_caret_resolved = g_caret.ok();
    size_t cursors = 0;
    for (size_t i = 0; i < tf::kMenuCursorCount; ++i) {
        g_menu_sites[i] = tf::resolveMenuCursor(image.data(), image.size(), g_client.base, tf::kMenuCursors[i]);
        cursors += g_menu_sites[i].ok() ? 1 : 0;
    }
    log::write(L"Smooth timing: on the clock: connection wait %ls, shutdown wait %ls, camera collision countdown %ls, chat "
               L"cursor %ls, menu cursors %zu of %zu",
               g_watchdog_resolved ? L"found" : L"not found", g_shutdown_resolved ? L"found" : L"not found",
               g_camera_grace_slot != 0 ? L"found" : L"not found", g_caret_resolved ? L"found" : L"not found", cursors,
               tf::kMenuCursorCount);
}

// The game's routines and the policy table the step stub answers by (truefps.cpp's resolve, its smooth part)
void resolve_routines(const std::vector<uint8_t>& image)
{
    const tf::ImageView view{image.data(), image.size(), g_client.base};
    const uintptr_t accessors[2] = {g_step_sites[0].at, g_step_sites[1].at};
    size_t found = tf::resolveSmooth(view, accessors, 2, g_smooth);
    tf::publishSmoothAddresses(g_smooth);
    if (tf::g_truefpsCellPageFailed)
        say("the page for its persistent cells couldn't be reserved: the camera's eye follow and the actors' drawn "
            "positions stay on whole 60ths");
    if (!tf::setPolicyTable(g_smooth.entries, g_smooth.entryCount)) {
        found = 0;
        for (auto& group : g_smooth.groups)
            if (!group.absent)
                group.found = false, group.why = "the timing table couldn't be set up";
    }
    for (uint8_t i = 0; i < tf::kGroupCount; ++i) {
        const auto& group = g_smooth.groups[i];
        if (!group.found)
            log::write(L"Smooth timing: %hs %hs (%hs)", tf::kGroups[i].name,
                       group.absent ? "isn't in this client" : "stays on whole 60ths", group.why.c_str());
    }
    log::write(L"Smooth timing: %zu of %zu routines found", found, tf::groupsPresent(g_smooth));
}

// truefps.cpp's resolve: the game's code by its patterns, read once. False (said) if smooth timing can't run on it.
bool resolve()
{
    if (!find_client()) {
        say("FFXiMain.dll isn't loaded");
        return false;
    }
    std::vector<uint8_t> image(g_client.size);
    size_t readable = 0;
    for (size_t at = 0; at < g_client.size; at += 0x1000) {
        const size_t n = g_client.size - at < 0x1000 ? g_client.size - at : 0x1000;
        if (tf::readRaw(g_client.base + at, image.data() + at, n))
            readable += n;
    }
    const auto apps = tf::findAll(image.data(), image.size(), tf::parsePattern(tf::kAppPattern));
    if (readable == 0 || apps.size() != 1) {
        say(readable == 0 ? "the game's code couldn't be read" : "the game's frame rate setting wasn't found");
        return false;
    }
    uint32_t app_slot = 0;
    std::memcpy(&app_slot, image.data() + apps[0] + tf::kAppImmOffset, 4);
    if (!g_client.contains(app_slot, 4)) {
        say("the game's app object is outside FFXiMain.dll");
        return false;
    }
    tf::g.appSlot = app_slot;
    tf::g_truefpsAppSlot = app_slot;

    const auto moves = tf::findAll(image.data(), image.size(), tf::parsePattern(tf::kMovePattern));
    if (moves.size() == 1) {
        uint32_t imm = 0;
        std::memcpy(&imm, image.data() + moves[0] + tf::kMoveImmOffset, 4);
        g_move_resolved = imm == app_slot;
        g_move.at = g_client.base + moves[0];
        std::memcpy(g_move.original, image.data() + moves[0], 5);
    }
    const auto steps = tf::findAll(image.data(), image.size(), tf::parsePattern(tf::kStepPattern), 3);
    g_step_resolved = steps.size() == 2;
    for (size_t i = 0; g_step_resolved && i < 2; ++i) {
        uint32_t imm = 0;
        std::memcpy(&imm, image.data() + steps[i] + tf::kStepImmOffset, 4);
        if (imm != app_slot)
            g_step_resolved = false; // both read the same app object
        g_step_sites[i].at = g_client.base + steps[i];
        std::memcpy(g_step_sites[i].original, image.data() + steps[i], 5);
        g_step_sites[i].pad = tf::stepPadAt(g_step_sites[i].at);
        if (!tf::recordPad(g_step_sites[i])) {
            say("the padding after one of the game's step accessors isn't the game's own");
            g_step_resolved = false;
        }
    }
    resolve_counters(image);
    if (g_step_resolved)
        resolve_routines(image);
    log::write(L"Smooth timing: the game's timing found (app object +0x%X, step accessors %ls, player movement %ls)",
               static_cast<unsigned>(app_slot - g_client.base), g_step_resolved ? L"found" : L"NOT found",
               g_move_resolved ? L"found" : L"NOT found");
    return g_step_resolved && g_move_resolved;
}

uintptr_t current_timer()
{
    uintptr_t app = 0, timer = 0;
    if (!tf::readValue(tf::g.appSlot, app) || app == 0 || !tf::readValue(app + tf::kAppTimer, timer))
        return 0;
    return timer;
}

// The game's frame timer on QueryPerformanceCounter (truefps.cpp's installLimiter, without the Sleep): false while the
// game hasn't made it yet, or (and g_failed) if it isn't the timer TrueFPS knows
bool take_timer()
{
    const uintptr_t timer = current_timer();
    if (timer == 0)
        return false;
    if (tf::g.timer != 0 && tf::g.timer != timer) {
        tf::g.timer = 0; // the game made a new one; the old one's copy stays valid (VanaCore is never unloaded)
        say("the game replaced its frame timer; taking the new one");
    }
    if (tf::g.timer != 0)
        return true;
    uintptr_t vtable = 0;
    std::string why;
    if (!tf::readValue(timer, vtable) || !tf::verifyTimerVtable(vtable, g_client, why) || !tf::swapTimer(timer, vtable)) {
        g_failed = true;
        log::write(L"Smooth timing: off this session: %hs", why.empty() ? "the game's frame timer couldn't be taken" : why.c_str());
        return false;
    }
    say("the game's frame timer is on QueryPerformanceCounter");
    return true;
}

bool step_installed()
{
    return g_step_sites[0].state == tf::JumpSite::State::Jump && g_step_sites[1].state == tf::JumpSite::State::Jump;
}

uintptr_t stub()
{
    return reinterpret_cast<uintptr_t>(&tf::stepStub);
}

bool install_step()
{
    if (step_installed())
        return true;
    if (!g_step_resolved || g_step_stuck)
        return false;
    const char* why = nullptr;
    tf::g.stepThread = GetCurrentThreadId();
    const bool installable = tf::jumpsInstallable(g_step_sites, 2, stub(), &why);
    if (!installable || tf::installJumps(g_step_sites, 2, stub()) == tf::PatchResult::Failed) {
        g_step_resolved = false;
        g_step_stuck = tf::anyJumpLeft(g_step_sites, 2);
        g_failed = true;
        log::write(L"Smooth timing: off this session: the game's step accessors couldn't be taken (%hs)",
                   why != nullptr ? why : "the write failed");
        return false;
    }
    return true;
}

void uninstall_step()
{
    if (!tf::anyJumpLeft(g_step_sites, 2))
        return;
    if (tf::removeJumps(g_step_sites, 2, stub()) == tf::PatchResult::Failed && !g_step_stuck) {
        g_step_stuck = true;
        g_step_resolved = false;
        say("one of the game's step accessors holds code VanaCore didn't write and was left alone");
    }
}

// Player movement on the smooth clock (truefps.cpp's present): false if it couldn't be
bool install_move(bool verify)
{
    const uintptr_t target = reinterpret_cast<uintptr_t>(&tf::moveStub);
    if (tf::installCall(g_move, target, tf::writeCode, verify)) {
        g_move_fails = 0;
        return true;
    }
    const bool foreign = !g_move.dirty && !tf::bytesAre(g_move.at, g_move.original, 5);
    g_move_stuck = foreign || ++g_move_fails >= kMoveWriteTries;
    if (g_move_stuck && !g_move_said) {
        g_move_said = true;
        say(foreign ? "off this session: the player movement code holds code VanaCore didn't write"
                    : "off this session: the player movement patch couldn't be written");
    }
    return false;
}

void remove_all()
{
    const auto& g = tf::g;
    if (g.smoothStep || g.frameSmooth || g_smooth.live)
        tf::smoothClockOff();
    if (g_smooth.live || tf::anySitePatched(g_smooth))
        tf::stopSmoothPatches(g_smooth, &group_log);
    const uintptr_t target = reinterpret_cast<uintptr_t>(&tf::moveStub);
    if ((g_move.patched || g_move.dirty) && !tf::removeCall(g_move, target) && !g_move_remove_said) {
        g_move_remove_said = true;
        say("the player movement patch couldn't be taken out yet; tried again each frame");
    }
}

// The counters TrueFPS keeps on native 30 FPS frames while its clock runs, and the connection and shutdown waits
// (truefps.cpp's present, the part before its routines)
void pace_counters(double seconds)
{
    const auto& g = tf::g;
    if (g_caret_resolved && g.frameSmooth) {
        uint32_t object = 0, vtable = 0, draw = 0;
        int32_t counter = 0;
        if (tf::readValue(g_caret.slot, object) && object != 0 && tf::readValue(object, vtable) && vtable != 0 &&
            tf::readValue(uintptr_t(vtable) + 0x10, draw) && g_caret.timer >= draw && g_caret.timer - draw < tf::kCaretDrawReach &&
            tf::readValue(uintptr_t(object) + tf::kCaretCounterOffset, counter)) {
            const int32_t phase = tf::caretAdvance(g_caret_clock, counter, seconds * tf::kNativeFramesPerSecond);
            tf::writeRaw(uintptr_t(object) + tf::kCaretCounterOffset, &phase, sizeof phase);
        }
    } else if (g_caret_clock.started) {
        g_caret_clock = tf::CaretClock{};
    }
    for (size_t i = 0; i < tf::kMenuCursorCount; ++i) {
        const tf::MenuCursorSite& site = g_menu_sites[i];
        tf::MenuCursorClock& clock = g_menu_clocks[i];
        uint32_t object = 0, vtable = 0, counter = 0;
        const bool live = g.frameSmooth && site.ok() && tf::readValue(site.slot, object) && object != 0 &&
                          tf::readValue(object, vtable) && vtable == site.vtable &&
                          tf::readRaw(uintptr_t(object) + site.offset, &counter, site.width);
        if (!live) {
            clock = tf::MenuCursorClock{};
            continue;
        }
        if (clock.object != object)
            clock = tf::MenuCursorClock{object, {}};
        const auto phase = uint32_t(tf::phaseAdvance(clock.clock, counter, seconds * tf::kNativeFramesPerSecond, tf::kMenuCursorPeriod));
        tf::writeRaw(uintptr_t(object) + site.offset, &phase, site.width);
    }
    uint32_t app = 0, state = 0;
    int32_t count = 0, held = 0;
    if (g_shutdown_resolved && g.appSlot != 0 && tf::readValue(g.appSlot, app) && app != 0 &&
        tf::readValue(uintptr_t(app) + tf::kAppState, state) && state == tf::kAppStateShutdown &&
        tf::readValue(uintptr_t(app) + tf::kAppShutdownCount, count)) {
        if (tf::pacedCountdown(g_shutdown_wait, count, seconds, tf::kSafetyPollsPerSecond, &held))
            tf::writeRaw(uintptr_t(app) + tf::kAppShutdownCount, &held, sizeof held);
    } else {
        g_shutdown_wait = tf::PacedCountdown{};
    }
    if (g_camera_grace_slot != 0 && g.frameSmooth) {
        int32_t grace = 0;
        if (tf::readValue(g_camera_grace_slot, grace) &&
            tf::pacedCountdown(g_camera_grace, grace, seconds, tf::kNativeFramesPerSecond, &held))
            tf::writeRaw(g_camera_grace_slot, &held, sizeof held);
    } else {
        g_camera_grace = tf::PacedCountdown{};
    }
    uint32_t counter = 0, corrected = 0;
    if (g_watchdog_resolved && tf::readValue(g_watchdog.counter, counter)) {
        const bool was_waiting = g_watchdog_waiting;
        if (tf::watchdogCorrection(g_watchdog_clock, counter, seconds, g_watchdog.limit, &corrected) &&
            tf::writeRaw(g_watchdog.counter, &corrected, sizeof corrected))
            counter = corrected;
        g_watchdog_waiting = g_watchdog_clock.waiting;
        if (was_waiting && !g_watchdog_waiting) {
            log::write(L"Smooth timing: the game waited %.1f s for the server (counter %u of %u, kept on the clock)",
                       g_watchdog_clock.longest, counter, g_watchdog.limit);
            g_watchdog_clock.longest = 0.0;
        }
    }
}

// The local player's entity, which the cutscene move help (smooth.h, eventMoveValue) never moves
void note_player()
{
    game::PartyMember members[18];
    game::Alliance alliance;
    const bool known = game::party(members, alliance) && members[0].active && members[0].target_index != 0;
    tf::g_truefpsPlayerIndex = known ? static_cast<long>(members[0].target_index) : -1;
}

void log_boosts()
{
    static long logged = 0;
    static ULONGLONG at = 0;
    const long boosts = tf::g_truefpsEventBoosts;
    if (boosts == logged || GetTickCount64() - at < 1000)
        return;
    log::write(L"Smooth timing: a cutscene actor made no progress for half a second and got a bigger step (%ld so far)", boosts);
    logged = boosts;
    at = GetTickCount64();
}

bool prepare()
{
    if (g_prepared)
        return !g_failed;
    g_prepared = true;
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    tf::g.frequency = frequency.QuadPart;
    tf::g.waiting = false; // its precise Sleep isn't put in (VanaCore skips the game's own wait)
    tf::resetHrTimer();
    g_failed = !resolve();
    if (g_failed)
        say("off this session: the game's timing wasn't all found; above 60 FPS VanaCore holds 60");
    return !g_failed;
}

// The routine whose replaced bytes hold the game's float operand at `at` (an opcode's two bytes, then the operand), or
// nullptr
tf::Site* operand_site(uintptr_t at)
{
    for (auto& s : g_smooth.sites) {
        if (s.spec == nullptr || s.spec->floatAt < 2 || size_t(s.spec->floatAt) + 4 > size_t(s.spec->length))
            continue;
        if (s.at + uintptr_t(s.spec->floatAt) == at)
            return &s;
    }
    return nullptr;
}

// Its call is in: the code there is neither the game's bytes nor anyone else's
bool call_in(const tf::Site& s)
{
    return s.patched && !tf::bytesAre(s.at, s.original, s.spec->length) && tf::bytesAre(s.at, s.patch, s.spec->length);
}

// The code at `at - 2` is `op` with the operand `out`
bool live_operand(uintptr_t at, const uint8_t op[2], uint32_t& out)
{
    uint8_t now[6] = {};
    if (!tf::readRaw(at - 2, now, sizeof now) || std::memcmp(now, op, 2) != 0)
        return false;
    std::memcpy(&out, now + 2, 4);
    return true;
}

} // namespace

bool operand(uintptr_t at, const uint8_t op[2], uint32_t& out)
{
    const tf::Site* const s = operand_site(at);
    if (s == nullptr || !call_in(*s))
        return live_operand(at, op, out);
    const uint8_t* const saved = s->original + s->spec->floatAt;
    if (std::memcmp(saved - 2, op, 2) != 0)
        return false;
    std::memcpy(&out, saved, 4);
    return true;
}

bool swap_operand(uintptr_t at, const uint8_t op[2], uint32_t from, uint32_t to)
{
    tf::Site* const s = operand_site(at);
    uint8_t* const saved = s != nullptr ? s->original + s->spec->floatAt : nullptr;
    uint32_t held = 0;
    if (saved != nullptr)
        std::memcpy(&held, saved, 4);
    if (s != nullptr && call_in(*s)) {
        if (held != from || std::memcmp(saved - 2, op, 2) != 0)
            return false;
        std::memcpy(saved, &to, 4);
        tf::refreshConstantCopies(g_smooth); // its factor read from `to` from now
        return true;
    }
    if (s != nullptr && s->patched && !tf::bytesAre(s->at, s->original, s->spec->length))
        return false; // neither the game's bytes nor its call: left alone
    uint32_t now = 0;
    if (!live_operand(at, op, now) || now != from || !tf::swapCode32(at, from, to))
        return false;
    if (saved != nullptr && held == from)
        std::memcpy(saved, &to, 4); // the code as it'll find it when its call goes in
    return true;
}

void frame(bool wanted)
{
    auto& g = tf::g;
    const int64_t now = tf::qpcNow();
    const double seconds = g_last_frame != 0 && g.frequency != 0 ? double(now - g_last_frame) / double(g.frequency) : 0.0;
    g_last_frame = now;
    if (!wanted && !in_use())
        return;
    if (wanted && !prepare())
        wanted = false;
    if (wanted && !g_period)
        g_period = timeBeginPeriod(1) == TIMERR_NOERROR;

    // truefps.cpp's present: the clock, its step and movement, then its routines
    bool active = wanted && !g_failed && !g_move_stuck && !g_smooth.sessionOver && take_timer();
    if (active && !install_step())
        active = false;
    if (active && step_installed() && !install_move((g_smooth.frame & 15) == 0))
        active = false;
    const bool on = active && step_installed() && g_move.patched;
    if (!on) {
        remove_all();
    } else {
        g.smoothStep = true;
        tf::runSmoothPatches(g_smooth, &group_log);
    }
    tf::g_truefpsSmoothMove = g.smoothStep && g.lastFrameTicks > 0.0f ? 1 : 0;
    g.speed = 1.0f;
    if (!tf::stepPatchWanted(false, active, g_smooth) && !g_step_stuck && tf::anyJumpLeft(g_step_sites, 2))
        uninstall_step();
    if (on != g_running)
        say(on ? "on: the game at its normal speed, uncapped (divisor 0)" : "off: the game's own timing");
    g_running = on;
    if (on) {
        note_player();
        pace_counters(seconds);
        log_boosts();
    }
    // Not wanted and all out: the game's own timer back, and Windows' timer period
    if (!wanted && !tf::anySitePatched(g_smooth) && !tf::anyJumpLeft(g_step_sites, 2) && !g_move.patched && !g_move.dirty) {
        if (g.timer != 0 && tf::restoreTimer(current_timer()))
            say("the game's frame timer is its own again");
        if (g_period) {
            timeEndPeriod(1);
            g_period = false;
        }
    }
}

bool running()
{
    return g_running;
}

bool usable()
{
    return !g_failed && !g_move_stuck && !g_smooth.sessionOver;
}

bool in_use()
{
    return tf::g.timer != 0 || tf::anyJumpLeft(g_step_sites, 2) || tf::anySitePatched(g_smooth) || g_move.patched ||
           g_move.dirty || g_period;
}

} // namespace vanacore::smoothfps
