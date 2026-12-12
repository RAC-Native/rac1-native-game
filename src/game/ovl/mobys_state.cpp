// The mobys' native words and their EE image (mobys_state.h, moby_fields.h).
#include <game/ovl/mobys_state.h>

#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac1 {

MobyPool g_moby_pool{};

namespace {
bool env_native() {
    const char* v = std::getenv("RAC1_MOBYS");
    return v != nullptr && std::strcmp(v, "native") == 0;
}
bool env_check() {
    const char* v = std::getenv("RAC1_MOBYS_CHECK");
    return v != nullptr && std::strcmp(v, "0") != 0 && v[0] != '\0';
}
const bool g_native = env_native();

constexpr uint32_t kFields = sizeof kMobyNativeWords / sizeof kMobyNativeWords[0];
struct Field {
    uint32_t off;
    uint32_t* words;
};
const Field kField[kFields] = {{kMobyNativeWords[0], g_moby_pool.next}, {kMobyNativeWords[1], g_moby_pool.stamp}, {kMobyNativeWords[2], g_moby_pool.key}};

uint32_t g_last[kFields][kMobySlots];  // the image as the last copy left it (the check's reference)
int g_ee_only = 0;
uint64_t g_flushes = 0, g_imports = 0, g_closes = 0, g_reads = 0, g_pulls = 0, g_differs = 0, g_elsewhere = 0, g_journal_writes = 0;
uint32_t g_most = 0;

uint32_t slots() { return g_moby_pool.bytes >> 8; }
uint8_t* image(uint32_t s, uint32_t f) { return static_cast<uint8_t*>(ee_ram_ptr(g_moby_pool.lo + s * 0x100 + kField[f].off)); }

void check_slots(uint32_t s0, uint32_t s1, const char* when) {
    for (uint32_t s = s0; s < s1; ++s)
        for (uint32_t f = 0; f < kFields; ++f) {
            uint32_t w;
            std::memcpy(&w, image(s, f), 4);
            if (w == g_last[f][s]) continue;
            if (g_differs++ < 20)
                std::fprintf(stderr, "[mobys] differs at %s: moby %#x (slot %u) +%#x was %08x, now %08x (written outside the view)\n", when,
                             g_moby_pool.lo + s * 0x100, s, kField[f].off, g_last[f][s], w);
            g_last[f][s] = w;  // (each change reported once)
        }
}

void put(uint32_t s0, uint32_t s1) {
    for (uint32_t s = s0; s < s1; ++s)
        for (uint32_t f = 0; f < kFields; ++f) {
            std::memcpy(image(s, f), &kField[f].words[s], 4);
            g_last[f][s] = kField[f].words[s];
        }
}
void get(uint32_t s0, uint32_t s1) {
    for (uint32_t s = s0; s < s1; ++s)
        for (uint32_t f = 0; f < kFields; ++f) {
            std::memcpy(&kField[f].words[s], image(s, f), 4);
            g_last[f][s] = kField[f].words[s];
        }
}

// the slots `n` bytes at EE `a` touch (they overlap the open array)
void range_slots(uint32_t a, uint32_t n, uint32_t& s0, uint32_t& s1) {
    const uint32_t lo = g_moby_pool.lo;
    s0 = a > lo ? (a - lo) >> 8 : 0;
    s1 = std::min(slots(), (a + n - lo + 0xff) >> 8);
}

// the array's place now: *(0x15ffd8) .. *(0x15ffe0), both included; false when the words do not hold one
bool place(uint32_t& lo, uint32_t& bytes) {
    lo = lwu(OV(0x0015ffd8));
    const uint32_t last = lwu(OV(0x0015ffe0)), end = ee_game_ram_end();
    if (lo < 0x00100000u || (lo & 0xf) != 0 || last < lo || ((last - lo) & 0xff) != 0 || last >= end || end - last < 0x100) return false;
    bytes = last - lo + 0x100;
    return true;
}

// the guard's question (guard.h, BridgeLentFn): an access to one of these words of a moby of the current list (the guard's set
// moby_native) is the view's own in EE memory while no native word stands for it: the array not open, or the pause menu's list
bool in_ee_now(uint32_t a, uint32_t n) {
    uint32_t lo, bytes;
    if (a - g_moby_pool.lo < g_moby_pool.bytes) return false;
    const BridgeScope bridge;
    if (!place(lo, bytes) || a - lo >= bytes) return false;
    for (const uint32_t w : kMobyNativeWords)
        if (((a - lo) & 0xff) >= w && ((a - lo) & 0xff) + (n != 0 ? n : 1) <= w + 4) return true;
    return false;
}
[[maybe_unused]] const bool g_ready = [] {
    if (g_native) bridge_guard_lent(&in_ee_now);
    return true;
}();
}  // namespace

bool g_mobys_check = g_native && env_check();

void mobys_state_note_write() {
    if (ee_journal_active()) ++g_journal_writes;
}

void mobys_state_flush() {
    if (g_moby_pool.bytes == 0) return;
    const BridgeScope bridge;
    if (g_mobys_check) check_slots(0, slots(), "a flush");
    put(0, slots());
    ++g_flushes;
}

void mobys_state_import() {
    if (!g_native || g_ee_only != 0) return;
    const BridgeScope bridge;
    g_moby_pool.bytes = 0;
    uint32_t lo, bytes;
    if (!place(lo, bytes)) return;
    if ((bytes >> 8) > kMobySlots) {
        static bool said = false;
        if (!said) std::fprintf(stderr, "[mobys] %u mobys in the level's array, %u kept natively at most: all in EE memory\n", bytes >> 8, kMobySlots);
        said = true;
        return;
    }
    g_moby_pool.lo = lo;
    g_moby_pool.bytes = bytes;
    g_most = std::max(g_most, slots());
    get(0, slots());
    ++g_imports;
}

void mobys_state_close() {
    if (g_moby_pool.bytes == 0) return;
    const BridgeScope bridge;
    if (g_mobys_check) check_slots(0, slots(), "a close");
    put(0, slots());
    g_moby_pool.bytes = 0;
    ++g_closes;
}

void mobys_state_frame_end() {
    if (!g_mobys_check || g_moby_pool.bytes == 0) return;
    const BridgeScope bridge;
    check_slots(0, slots(), "a frame's end");
    uint32_t lo = 0, bytes = 0;
    if (!place(lo, bytes) || lo != g_moby_pool.lo || bytes != g_moby_pool.bytes) ++g_elsewhere;  // (the pause menu's own list: the level's stays where it is)
}

void mobys_state_flush_range(uint32_t a, uint32_t n) {
    if (!mobys_state_overlaps(a, n)) return;
    const BridgeScope bridge;
    uint32_t s0, s1;
    range_slots(a, n, s0, s1);
    if (g_mobys_check) check_slots(s0, s1, "a record's copy");
    put(s0, s1);
    ++g_reads;
}

void mobys_state_ee_written(uint32_t a, uint32_t n) {
    if (!mobys_state_overlaps(a, n)) return;
    const BridgeScope bridge;
    uint32_t s0, s1;
    range_slots(a, n, s0, s1);
    get(s0, s1);
    ++g_pulls;
}

MobysEeOnly::MobysEeOnly() : bytes_(g_moby_pool.bytes) {
    g_moby_pool.bytes = 0;
    ++g_ee_only;
}
MobysEeOnly::~MobysEeOnly() {
    g_moby_pool.bytes = bytes_;
    --g_ee_only;
}

void mobys_state_report() {
    if (!g_native) return;
    if (g_mobys_check && g_moby_pool.bytes != 0) {
        const BridgeScope bridge;
        check_slots(0, slots(), "the end");
    }
    std::printf("[mobys] native: %u words a moby, %u mobys at most, %llu imports, %llu closes, %llu flushes, %llu records' copies, %llu pulls", kFields, g_most,
                static_cast<unsigned long long>(g_imports), static_cast<unsigned long long>(g_closes), static_cast<unsigned long long>(g_flushes),
                static_cast<unsigned long long>(g_reads), static_cast<unsigned long long>(g_pulls));
    if (g_mobys_check)
        std::printf("; check: %llu words differ, %llu frames with another list current, %llu writes under a journal", static_cast<unsigned long long>(g_differs),
                    static_cast<unsigned long long>(g_elsewhere), static_cast<unsigned long long>(g_journal_writes));
    std::printf("\n");
}

}  // namespace rac1
