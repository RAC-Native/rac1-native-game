// The hero block's object and its EE image (hero_state.h, hero.h).
#include <game/hero/hero_state.h>
#include <game/hero/hero.h>

#include <game/bridge/guard.h>

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac1 {

namespace {
bool env_native() {
    const char* v = std::getenv("RAC1_HERO_STATE");
    return v != nullptr && std::strcmp(v, "native") == 0;
}
bool env_check() {
    const char* v = std::getenv("RAC1_HERO_CHECK");
    return v != nullptr && std::strcmp(v, "0") != 0 && v[0] != '\0';
}
}  // namespace

bool g_hero_native = env_native();

namespace hero_state_detail {
namespace {
constexpr uint32_t kSize = sizeof(Hero);
constexpr uint32_t kWords = kSize / 4;
constexpr uint32_t kMaskWords = (kWords + 63) / 64;
static_assert(kSize == 0x2310 && kSize % 4 == 0);

struct Span {
    uint32_t begin, end;  // offsets in the block, [begin, end)
};
// The arrays' extents (an array's own EE address lends the whole array).
constexpr Span kArrays[] = {
    {offsetof(Hero, floats_2c0), offsetof(Hero, floats_2c0) + sizeof(Hero::floats_2c0)},
    {offsetof(Hero, floats_2c8), offsetof(Hero, floats_2c8) + sizeof(Hero::floats_2c8)},
    {offsetof(Hero, floats_2d0), offsetof(Hero, floats_2d0) + sizeof(Hero::floats_2d0)},
    {offsetof(Hero, floats_6d0), offsetof(Hero, floats_6d0) + sizeof(Hero::floats_6d0)},
    {offsetof(Hero, trick_flags), offsetof(Hero, trick_flags) + sizeof(Hero::trick_flags)},
    {offsetof(Hero, words_700), offsetof(Hero, words_700) + sizeof(Hero::words_700)},
    {offsetof(Hero, halves_7a0), offsetof(Hero, halves_7a0) + sizeof(Hero::halves_7a0)},
    {offsetof(Hero, halves_7b0), offsetof(Hero, halves_7b0) + sizeof(Hero::halves_7b0)},
    {offsetof(Hero, racer_places), offsetof(Hero, racer_places) + sizeof(Hero::racer_places)},
    {offsetof(Hero, floats_7d0), offsetof(Hero, floats_7d0) + sizeof(Hero::floats_7d0)},
    {offsetof(Hero, anim_layers), offsetof(Hero, anim_layers) + sizeof(Hero::anim_layers)},
    {offsetof(Hero, hand_layers), offsetof(Hero, hand_layers) + sizeof(Hero::hand_layers)},
    {offsetof(Hero, fidget_angles), offsetof(Hero, fidget_angles) + sizeof(Hero::fidget_angles)},
    {offsetof(Hero, fidget_timers), offsetof(Hero, fidget_timers) + sizeof(Hero::fidget_timers)},
    {offsetof(Hero, slots), offsetof(Hero, slots) + sizeof(Hero::slots)},
    {offsetof(Hero, pos_ring), offsetof(Hero, pos_ring) + sizeof(Hero::pos_ring)},
    {offsetof(Hero, glow_points), offsetof(Hero, glow_points) + sizeof(Hero::glow_points)},
    {offsetof(Hero, queue_vec), offsetof(Hero, queue_vec) + sizeof(Hero::queue_vec)},
    {offsetof(Hero, queue_word), offsetof(Hero, queue_word) + sizeof(Hero::queue_word)},
    {offsetof(Hero, queue_a), offsetof(Hero, queue_a) + sizeof(Hero::queue_a)},
    {offsetof(Hero, queue_b), offsetof(Hero, queue_b) + sizeof(Hero::queue_b)},
    {offsetof(Hero, swarm_targets), offsetof(Hero, swarm_targets) + sizeof(Hero::swarm_targets)},
    {offsetof(Hero, swarm_drones), offsetof(Hero, swarm_drones) + sizeof(Hero::swarm_drones)},
    {offsetof(Hero, suck_slots), offsetof(Hero, suck_slots) + sizeof(Hero::suck_slots)},
    {offsetof(Hero, slot_requests), offsetof(Hero, slot_requests) + sizeof(Hero::slot_requests)},
    {offsetof(Hero, slot_kinds), offsetof(Hero, slot_kinds) + sizeof(Hero::slot_kinds)},
    {offsetof(Hero, slot_words_20f0), offsetof(Hero, slot_words_20f0) + sizeof(Hero::slot_words_20f0)},
    {offsetof(Hero, slot_words_210c), offsetof(Hero, slot_words_210c) + sizeof(Hero::slot_words_210c)},
    {offsetof(Hero, ring), offsetof(Hero, ring) + sizeof(Hero::ring)},
    {offsetof(Hero, cheat_ring), offsetof(Hero, cheat_ring) + sizeof(Hero::cheat_ring)},
    {offsetof(Hero, delayed_sounds), offsetof(Hero, delayed_sounds) + sizeof(Hero::delayed_sounds)},
    {offsetof(Hero, held_slots), offsetof(Hero, held_slots) + sizeof(Hero::held_slots)},
    {offsetof(Hero, held_owners), offsetof(Hero, held_owners) + sizeof(Hero::held_owners)},
};
// The words no field of the layout names (the posed joints +0xac0 .. +0xcff and the five moby links among them): kept
// in EE memory.
constexpr Span kUnnamed[] = {
    {0xa8, 0xb0}, {0x18c, 0x190}, {0x1fc, 0x200}, {0x24c, 0x250}, {0x264, 0x270}, {0x340, 0x350}, {0x368, 0x3b0},
    {0x3c0, 0x3d0}, {0x3fc, 0x400}, {0x4b4, 0x4b8}, {0x4c8, 0x4d0}, {0x4fc, 0x500}, {0x558, 0x560}, {0x608, 0x60c},
    {0x61c, 0x640}, {0x6b8, 0x6d0}, {0x6dc, 0x6e0}, {0x718, 0x720}, {0x730, 0x740}, {0x850, 0x854}, {0x8d0, 0x8e0},
    {0x918, 0x920}, {0x93c, 0x940}, {0x958, 0x960}, {0x964, 0x968}, {0x98c, 0x990}, {0x994, 0x998}, {0x9c0, 0x9c4},
    {0x9d8, 0x9dc}, {0x9ec, 0x9f0}, {0xa30, 0xa50}, {0xabc, 0xd00}, {0xd18, 0xd20}, {0xd24, 0xff0}, {0x1000,
    0x1004}, {0x100c, 0x1010}, {0x101c, 0x1020}, {0x1098, 0x109c}, {0x10e8, 0x10ec}, {0x1138, 0x113c}, {0x1188,
    0x118c}, {0x11d8, 0x11dc}, {0x1228, 0x122c}, {0x1278, 0x127c}, {0x12b4, 0x12b8}, {0x12c0, 0x12e0}, {0x12f0,
    0x15f4}, {0x1610, 0x1614}, {0x1618, 0x1624}, {0x1638, 0x1640}, {0x1654, 0x1660}, {0x1664, 0x17ac}, {0x17b0,
    0x1990}, {0x19a0, 0x1a34}, {0x1a38, 0x1a40}, {0x1a4c, 0x1ae4}, {0x1ae8, 0x1af0}, {0x1afc, 0x1b00}, {0x1d40,
    0x1d48}, {0x1d4c, 0x1d50}, {0x1d94, 0x1da0}, {0x1db0, 0x1dd0}, {0x1eb4, 0x1ec0}, {0x1eec, 0x1ef0}, {0x1ef4,
    0x1efc}, {0x1f0c, 0x1f10}, {0x1f50, 0x1fe0}, {0x1fe4, 0x1ff4}, {0x2038, 0x2040}, {0x204c, 0x2050}, {0x2080,
    0x2084}, {0x2258, 0x2270}, {0x22bc, 0x22c0}, {0x2304, 0x2310}
};
// The words whose EE address the game keeps past a frame, and the records it walks by address: kept in EE memory.
constexpr Span kKept[] = {
    {offsetof(Hero, health), offsetof(Hero, health) + 4},          // a camera request keeps its address
    {offsetof(Hero, race_boost), offsetof(Hero, race_boost) + 4},  // (the same)
    {offsetof(Hero, word_1630), offsetof(Hero, word_1630) + 4},    // (the same)
    {offsetof(Hero, word_2048), offsetof(Hero, word_2048) + 4},    // (the same)
    {offsetof(Hero, word_2078), offsetof(Hero, word_2078) + 4},    // (the same)
    {offsetof(Hero, word_22a0), offsetof(Hero, word_22a0) + 4},    // (the same)
    {offsetof(Hero, water_z), offsetof(Hero, water_z) + 4},        // a particle keeps its address
    {0x18f0, 0x1b00},  // three 0xb0-byte bone records the hand code walks by address (hero_equipment_spawn, hero_slots_update)
    {0x17ac, 0x17b0},  // word_17ac, the last word of the trail record +0x1670 .. +0x17b0 handed on by address (retire_children,
                       // trail_update); the rest of the record no field names
};

struct alignas(64) Bytes {
    uint8_t b[kSize];
};
Bytes g_obj{};   // the object
Bytes g_last{};  // the image as the last flush, import, pull, lend or return left it (the check's reference)
uint64_t g_ee[kMaskWords]{};    // the words read and written in EE memory now: the kept ones and the lent ones
uint64_t g_kept[kMaskWords]{};  // the words kept in EE memory always
bool g_check = false;
uint64_t g_flushes = 0, g_imports = 0, g_pulls = 0, g_lends = 0, g_lent_words = 0, g_returns = 0, g_ee_accesses = 0, g_past = 0,
         g_differs = 0, g_lent_differs = 0, g_guard_lent = 0;
uint32_t g_past_first = 0;

bool in_ee(uint32_t w) { return ((g_ee[w >> 6] >> (w & 63)) & 1u) != 0; }
uint8_t* image() { return static_cast<uint8_t*>(ee_ram_ptr(g::PLAYER)); }

// the guard's question (guard.h, BridgeLentFn): every byte of an access at EE `a` (`n` 0: through a pointer, its first byte)
// lies in the block's words read and written in EE memory now (lent or kept)
bool lent_now(uint32_t a, uint32_t n) {
    if (!g_hero_native || a < g::PLAYER) return false;
    const uint32_t b = a - g::PLAYER, e = b + (n != 0 ? n : 1);
    if (e > kSize) return false;
    for (uint32_t w = b / 4; w < (e + 3) / 4; ++w)
        if (!in_ee(w)) return false;
    ++g_guard_lent;
    return true;
}

void keep(uint32_t b, uint32_t e) {
    for (uint32_t w = b / 4; w < (e + 3) / 4 && w < kWords; ++w) g_kept[w >> 6] |= uint64_t{1} << (w & 63);
}

bool setup() {
    for (const Span& s : kUnnamed) keep(s.begin, s.end);
    for (const Span& s : kKept) keep(s.begin, s.end);
    if (const char* v = std::getenv("RAC1_HERO_EE")) {  // testing: more ranges kept in EE memory, "<off>-<end>,..." in hex
        for (const char* p = v; *p != '\0';) {
            char* q = nullptr;
            const unsigned long b = std::strtoul(p, &q, 16);
            if (q == p || *q != '-') break;
            p = q + 1;
            const unsigned long e = std::strtoul(p, &q, 16);
            if (q == p) break;
            keep(static_cast<uint32_t>(b), static_cast<uint32_t>(e));
            p = *q == ',' ? q + 1 : q;
        }
    }
    std::memcpy(g_ee, g_kept, sizeof g_ee);
    g_check = g_hero_native && env_check();
    if (g_hero_native) bridge_guard_lent(&lent_now);  // (the guard's trap lets an access to a lent word pass)
    return true;
}
[[maybe_unused]] const bool g_ready = setup();

// the image of the owned words not in EE memory compared with what the last flush, import, pull or return left in it
void check(const char* when) {
    const uint8_t* img = image();
    for (uint32_t w = 0; w < kWords; ++w) {
        if (in_ee(w)) continue;
        for (uint32_t i = w * 4; i < w * 4 + 4; ++i) {
            if (img[i] == g_last.b[i]) continue;
            if (g_differs++ < 20)
                std::fprintf(stderr, "[hero] differs at %s: +%#x was %02x, now %02x (written outside the view)\n", when, i, g_last.b[i], img[i]);
            g_last.b[i] = img[i];  // (each change reported once)
        }
    }
}

// words [w0, w1) read and written in EE memory from now until the frame's end, their image made current first
void lend_words(uint32_t w0, uint32_t w1) {
    const BridgeScope bridge;
    uint8_t* img = image();
    for (uint32_t w = w0; w < w1 && w < kWords; ++w) {
        if (in_ee(w)) continue;
        std::memcpy(img + w * 4, g_obj.b + w * 4, 4);
        std::memcpy(g_last.b + w * 4, g_obj.b + w * 4, 4);
        g_ee[w >> 6] |= uint64_t{1} << (w & 63);
        ++g_lent_words;
    }
}
}  // namespace
}  // namespace hero_state_detail

uint8_t* hero_state_at(uint32_t off, uint32_t n) {
    using namespace hero_state_detail;
    if (off < kSize && n <= kSize - off) {
        const uint32_t w0 = off >> 2, w1 = (off + n + 3) >> 2;
        bool any = false, all = true;
        for (uint32_t w = w0; w < w1; ++w) {
            const bool e = in_ee(w);
            any = any || e;
            all = all && e;
        }
        if (!any) return g_obj.b + off;
        if (!all) lend_words(w0, w1);  // (a part lent or kept: the rest goes with it)
        ++g_ee_accesses;
    } else if (g_past++ == 0) {
        g_past_first = off;
    }
    const BridgeScope bridge;
    return static_cast<uint8_t*>(ee_ram_ptr(g::PLAYER + off));
}

uint32_t hero_state_lend(uint32_t off, uint32_t n) {
    using namespace hero_state_detail;
    if (n == 0) {  // an array's own address: the whole array
        n = 4;
        for (const Span& s : kArrays)
            if (s.begin == off) n = s.end - s.begin;
    }
    if (off < kSize) {
        const uint32_t end = n <= kSize - off ? off + n : kSize;
        lend_words(off >> 2, (end + 3) >> 2);
        ++g_lends;
    } else if (g_past++ == 0) {
        g_past_first = off;
    }
    return g::PLAYER + off;
}

bool hero_state_overlaps(uint32_t a, uint32_t n) { return a < g::PLAYER + hero_state_detail::kSize && a + n > g::PLAYER; }

void hero_state_flush() {
    using namespace hero_state_detail;
    if (!g_hero_native) return;
    const BridgeScope bridge;
    if (g_check) check("a flush");
    uint8_t* img = image();
    for (uint32_t w = 0; w < kWords; ++w) {
        if (in_ee(w)) continue;
        std::memcpy(img + w * 4, g_obj.b + w * 4, 4);
        std::memcpy(g_last.b + w * 4, g_obj.b + w * 4, 4);
    }
    ++g_flushes;
}

void hero_state_flush_range(uint32_t a, uint32_t n) {
    using namespace hero_state_detail;
    if (!g_hero_native || !hero_state_overlaps(a, n)) return;
    const BridgeScope bridge;
    const uint32_t b = a < g::PLAYER ? 0 : a - g::PLAYER, e = a + n - g::PLAYER > kSize ? kSize : a + n - g::PLAYER;
    uint8_t* img = image();
    for (uint32_t w = b / 4; w < (e + 3) / 4; ++w) {
        if (in_ee(w)) continue;
        std::memcpy(img + w * 4, g_obj.b + w * 4, 4);
        std::memcpy(g_last.b + w * 4, g_obj.b + w * 4, 4);
    }
    ++g_flushes;
}

void hero_state_import() {
    using namespace hero_state_detail;
    if (!g_hero_native) return;
    const BridgeScope bridge;
    std::memcpy(g_obj.b, image(), kSize);
    g_last = g_obj;
    std::memcpy(g_ee, g_kept, sizeof g_ee);
    ++g_imports;
}

void hero_state_ee_written(uint32_t a, uint32_t n) {
    using namespace hero_state_detail;
    if (!g_hero_native || !hero_state_overlaps(a, n)) return;
    const BridgeScope bridge;
    const uint32_t b = a < g::PLAYER ? 0 : a - g::PLAYER, e = a + n - g::PLAYER > kSize ? kSize : a + n - g::PLAYER;
    const uint8_t* img = image();
    for (uint32_t i = b; i < e; ++i) {
        if (in_ee(i >> 2)) continue;
        g_obj.b[i] = img[i];
        g_last.b[i] = img[i];
    }
    ++g_pulls;
}

void hero_state_frame_end() {
    using namespace hero_state_detail;
    if (!g_hero_native) return;
    const BridgeScope bridge;
    if (g_check) check("a frame's end");
    const uint8_t* img = image();
    for (uint32_t k = 0; k < kMaskWords; ++k) {
        for (uint64_t lent = g_ee[k] & ~g_kept[k]; lent != 0; lent &= lent - 1) {
            const uint32_t w = k * 64 + static_cast<uint32_t>(__builtin_ctzll(lent));
            if (g_check && std::memcmp(g_obj.b + w * 4, g_last.b + w * 4, 4) != 0 && g_lent_differs++ < 20)
                std::fprintf(stderr, "[hero] lent: +%#x written in the object while lent (a host reference taken before the lend)\n", w * 4);
            std::memcpy(g_obj.b + w * 4, img + w * 4, 4);
            std::memcpy(g_last.b + w * 4, img + w * 4, 4);
            ++g_returns;
        }
        g_ee[k] = g_kept[k];
    }
}

HeroEeOnly::HeroEeOnly() : was_(g_hero_native) { g_hero_native = false; }
HeroEeOnly::~HeroEeOnly() { g_hero_native = was_; }

void hero_state_report() {
    using namespace hero_state_detail;
    if (!g_hero_native) return;
    if (g_check) {
        const BridgeScope bridge;
        check("the end");
    }
    std::printf("[hero] native: %llu flushes, %llu imports, %llu pulls, %llu lends (%llu words, %llu taken back), %llu accesses in EE memory, "
                "%llu past the block",
                static_cast<unsigned long long>(g_flushes), static_cast<unsigned long long>(g_imports), static_cast<unsigned long long>(g_pulls),
                static_cast<unsigned long long>(g_lends), static_cast<unsigned long long>(g_lent_words), static_cast<unsigned long long>(g_returns),
                static_cast<unsigned long long>(g_ee_accesses), static_cast<unsigned long long>(g_past));
    if (g_past != 0) std::printf(" (the first at +%#x)", g_past_first);
    if (g_guard_lent != 0) std::printf(", %llu guard-seen accesses to lent words", static_cast<unsigned long long>(g_guard_lent));
    if (g_check)
        std::printf("; check: %llu bytes differ, %llu lent words written in the object", static_cast<unsigned long long>(g_differs),
                    static_cast<unsigned long long>(g_lent_differs));
    std::printf("\n");
}

}  // namespace rac1
