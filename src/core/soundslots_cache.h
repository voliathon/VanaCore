// The 22 sound files the game keeps loaded, and whether another can take their place. An include unit of
// soundslots.cpp (its globals are in scope), and a diagnostic only: it reads and logs, nothing else.
//
// FFXI keeps at most 22 sound files loaded, a table of {file, id, age} entries. To load another it frees the least
// recently used of them (the largest age), but only while no sound slot still holds that file at its +8
// (FUN_10248320, whose walk over the slots is one of the 26 rewritten above). It looks at that one entry alone: held,
// it frees nothing and the new sound doesn't load. A slot keeps the file it last played until it plays another, so
// with the game's 20 slots a file was let go within seconds, as the slots came round again; with 100 it can stay held
// long after it was last heard. Then nothing loads at all, and the sounds asked for again and again (footsteps: a
// wave for each kind of ground) go quiet while what is already loaded plays on. Reported 2026-12-01; take this out
// once that is closed.

// The least recently used sound file freed for the next (FUN_10248320): push esi; push edi; push <the sound lock>;
// call <enter it>; mov eax,[<the loaded files>]; xor esi,esi; xor edx,edx; lea edi,[eax+108h] (22 entries of 0Ch);
// <the one in use with the largest age>; then its file against each slot's (+8) over the slots (lea edi,[ecx+1310h]:
// one of the 26 walks, so its end is left open here - it's rewritten by then)
constexpr char kEvict[] = "56 57 68 ?? ?? ?? ?? FF 15 ?? ?? ?? ?? A1 ?? ?? ?? ?? 33 F6 33 D2 8D B8 08 01 00 00 83 38 00 74 0B "
                          "8B 48 08 3B D1 7D 04 8B D1 8B F0 83 C0 0C 3B C7 72 E9 85 F6 74 44 8B 16 85 D2 74 3C 8B 46 08 85 C0 "
                          "7E 35 8B 0D ?? ?? ?? ?? 8B C1 39 50 08 74 28 05 F4 00 00 00 8D B9 ?? ?? ?? ?? 3B C7 72 EC";
constexpr std::ptrdiff_t kEvictFiles = 14, kEvictBytes = 24, kEvictSlots = 70;
constexpr std::uint32_t kFileEntry = 0xC; // one entry: the file, its id, its age
constexpr std::uint32_t kSlotFile = 8;    // the file a slot holds
constexpr int kCacheLines = 6;            // the most lines about it a session
constexpr ULONGLONG kCacheHold = 2000;    // how long it must last to be more than a sound playing

std::uintptr_t g_files = 0;        // the global pointing at the first of the entries
std::uintptr_t g_files_slots = 0;  // the slots' global, as the eviction has it (the setup's, checked against it)
int g_files_count = 0;             // the entries there are (22)
int g_cache_lines = 0;
ULONGLONG g_cache_stuck = 0; // since when the file it would free next has been held, 0 not
bool g_cache_said = false;

struct Cache {
    bool read = false;
    int used = 0;           // entries holding a file
    unsigned oldest = 0;    // the id of the one the game would free next
    int held_by = -1;       // the slot holding it, or -1: none, or there's room for another file anyway
    int slots_holding = 0;  // slots holding a file
    int slots_past = 0;     // of those, at or past the game's own 20
};

// The loaded files and the slots as they are now; `read` false if they aren't there to be read
Cache read_cache(int slots)
{
    __try {
        Cache cache;
        const auto* entries = *reinterpret_cast<const std::uint8_t* const*>(g_files);
        const auto* first = *reinterpret_cast<const std::uint8_t* const*>(g_files_slots);
        if (entries == nullptr || first == nullptr)
            return cache;
        const std::uint8_t* oldest = nullptr;
        std::uint32_t age = 0;
        for (int i = 0; i < g_files_count; ++i) {
            const std::uint8_t* entry = entries + i * kFileEntry;
            if (*reinterpret_cast<const std::uint32_t*>(entry) == 0)
                continue;
            ++cache.used;
            const std::uint32_t theirs = *reinterpret_cast<const std::uint32_t*>(entry + 8);
            if (theirs > age) {
                age = theirs;
                oldest = entry;
            }
        }
        cache.read = true;
        if (cache.used < g_files_count || oldest == nullptr) // room for another, or none old enough to be freed
            return cache;
        const std::uint32_t file = *reinterpret_cast<const std::uint32_t*>(oldest);
        cache.oldest = *reinterpret_cast<const std::uint32_t*>(oldest + 4);
        for (int i = 0; i < slots; ++i) {
            const std::uint32_t held = *reinterpret_cast<const std::uint32_t*>(first + i * kSlot + kSlotFile);
            if (held == 0)
                continue;
            ++cache.slots_holding;
            if (i >= kGame)
                ++cache.slots_past;
            if (held == file && cache.held_by < 0)
                cache.held_by = i;
        }
        return cache;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        const Cache none;
        return none;
    }
}

// The eviction's own globals, from its code: the loaded files' table, and the slots as it reaches them (which must be
// the setup's, `slots_at`, or this isn't the code VanaCore takes it for). Quiet: a diagnostic says nothing at the start.
void find_cache(std::uintptr_t slots_at)
{
    const std::uintptr_t evict = scan::find(g_game, kEvict);
    if (evict == 0)
        return;
    const std::uint32_t bytes = scan::operand(evict, kEvictBytes);
    if (bytes == 0 || bytes % kFileEntry != 0 || scan::operand(evict, kEvictSlots) != slots_at)
        return;
    g_files = scan::operand(evict, kEvictFiles);
    g_files_slots = slots_at;
    g_files_count = static_cast<int>(bytes / kFileEntry);
}

// Twice a second (overlay.cpp): every loaded sound file in use and the one the game would free next held by a slot,
// so no other sound can load. The log alone, at most kCacheLines lines a session.
void watch_cache(int slots)
{
    if (g_files == 0 || g_cache_lines >= kCacheLines)
        return;
    const Cache cache = read_cache(slots);
    if (!cache.read)
        return;
    const ULONGLONG now = GetTickCount64();
    if (cache.held_by < 0) {
        if (g_cache_said) {
            log::write(L"Sound: the loaded sound files can be freed again (held for %llu s)", (now - g_cache_stuck) / 1000);
            ++g_cache_lines;
        }
        g_cache_stuck = 0;
        g_cache_said = false;
        return;
    }
    if (g_cache_stuck == 0)
        g_cache_stuck = now;
    if (g_cache_said || now - g_cache_stuck < kCacheHold) // a moment of it is ordinary: the file is being played
        return;
    g_cache_said = true;
    ++g_cache_lines;
    log::write(L"Sound: all %d loaded sound files are in use and the one the game would free next (id %u) is held by "
               L"sound slot %d of %d (%d slots hold a file, %d of them past the game's %d): no sound whose file isn't "
               L"loaded can play while that lasts",
               g_files_count, cache.oldest, cache.held_by, slots, cache.slots_holding, cache.slots_past, kGame);
}
