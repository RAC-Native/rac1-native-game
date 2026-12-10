// The cameras' object and its EE image (cameras_state.h, cameras.h).
#include <game/camera/cameras_state.h>
#include <game/camera/cameras.h>

#include <game/bridge/guard.h>
#include <game/ovl/ovl_reloc.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac1 {

namespace {
bool env_native() {
#if defined(__WIIU__)
    return false;  // (the native storage's byte views are not audited for big endian yet: ports/wiiu/ENGINE_PLAN.md)
#endif
    const char* v = std::getenv("RAC1_CAMERAS");
    return v != nullptr && std::strcmp(v, "native") == 0;
}
bool env_check() {
    const char* v = std::getenv("RAC1_CAMERAS_CHECK");
    return v != nullptr && std::strcmp(v, "0") != 0 && v[0] != '\0';
}
}  // namespace

bool g_cameras_native = env_native();

namespace cameras_state_detail {
namespace {
// The cameras' words, Veldin's addresses [kLo, kHi): the object's index space (the fixed words up to the 48 live flags'
// end).
constexpr uint32_t kLo = 0x166c80, kHi = 0x169950;
constexpr uint32_t kSize = kHi - kLo;
constexpr uint32_t kWords = kSize / 4;
constexpr uint32_t kMaskWords = (kWords + 63) / 64;

struct Span {
    uint32_t base;        // the view's block (its Veldin address: the B of cameras.h's fields), translated as the view does
    uint32_t lo, hi;      // the owned words, Veldin's addresses [lo, hi)
};
// The words the object owns: the blocks the view alone reads and writes (cameras.h's cam_detail::kStored).
constexpr Span kOwned[] = {
    {0x169890, 0x169890, 0x169950},  // the 48 cameras' live flags (a word each)
    {0x166dc0, 0x166dc0, 0x166e00},  // the view's position, Euler angles and shake, the shake's words 0x166df0 / 0x166df8
    {0x166e00, 0x166e00, 0x167020},  // the active and the previous camera .. v_166fc0 (the hero's smoothed position, offsets and headings,
                                     // the springs' velocities f_166e20 / v_166e60, the transition's words), the camera's
                                     // rows, the follow camera's hook, the hero under water, the frame count, the word 0x16701c
    {0x168f50, 0x168f50, 0x168ff0},  // the per-frame copy of the active camera's record (its +0x70: the word 0x168fc0)
    {0x169610, 0x169610, 0x169890},  // the per-frame copy of the active camera's work block
};
constexpr uint32_t kSpans = sizeof kOwned / sizeof kOwned[0];

// the spans are the words the view sends to the storage (cameras.h's cam_detail::stored()): each owned word stored, and
// the words stored() names in each block owned
template <uint32_t B>
constexpr bool spans_match(uint32_t lo, uint32_t hi) {
    for (uint32_t v = lo; v < hi; v += 4) {
        bool in = false;
        for (const Span& s : kOwned) in = in || (v >= s.lo && v < s.hi);
        if (in != cam_detail::stored<B>(v - B, 4)) return false;
    }
    return true;
}
static_assert(spans_match<0x169890>(0x169890, 0x169950));
static_assert(spans_match<0x166dc0>(0x166dc0, 0x166e00));
static_assert(spans_match<0x166e00>(0x166e00, 0x167150));
static_assert(spans_match<0x168f50>(0x168f50, 0x168ff0));
static_assert(spans_match<0x168fc0>(0x168fc0, 0x168fc4));
static_assert(spans_match<0x169610>(0x169610, 0x169890));

struct alignas(64) Bytes {
    uint8_t b[kSize];
};
Bytes g_obj{};   // the object (owned words only)
Bytes g_last{};  // the image as the last flush, import, pull, lend or return left it (the check's reference)
uint64_t g_owned[kMaskWords]{};  // the words the object owns
uint64_t g_lent[kMaskWords]{};   // the owned words lent to EE memory now
uint32_t g_img[kSpans]{};        // each span's base on the overlay at the last import (its image's place)
bool g_imported = false;
bool g_check = false;
uint64_t g_flushes = 0, g_imports = 0, g_pulls = 0, g_lends = 0, g_lent_words = 0, g_returns = 0, g_ee_accesses = 0, g_differs = 0,
         g_guard_lent = 0;

bool bit(const uint64_t* m, uint32_t w) { return ((m[w >> 6] >> (w & 63)) & 1u) != 0; }
void set(uint64_t* m, uint32_t w) { m[w >> 6] |= uint64_t{1} << (w & 63); }
bool owned(uint32_t w) { return bit(g_owned, w); }
bool lent(uint32_t w) { return bit(g_lent, w); }
// the object word w's span (each owned word lies in one)
uint32_t span_of(uint32_t w) {
    const uint32_t v = kLo + w * 4;
    for (uint32_t s = 0; s < kSpans; ++s)
        if (v >= kOwned[s].lo && v < kOwned[s].hi) return s;
    return 0;
}
// the image's host bytes of object word w (its span's place at the last import)
uint8_t* image(uint32_t w) {
    const uint32_t s = span_of(w);
    return static_cast<uint8_t*>(ee_ram_ptr(g_img[s] + (kLo + w * 4 - kOwned[s].base)));
}

// the guard's question (guard.h, BridgeLentFn): every byte of an access at EE `a` (`n` 0: its first byte) lies in owned
// words lent now
bool lent_now(uint32_t a, uint32_t n) {
    if (!g_cameras_native || !g_imported) return false;
    const uint32_t e = a + (n != 0 ? n : 1);
    for (uint32_t s = 0; s < kSpans; ++s) {
        const uint32_t lo = g_img[s] + (kOwned[s].lo - kOwned[s].base), hi = lo + (kOwned[s].hi - kOwned[s].lo);
        if (a < lo || e > hi) continue;
        const uint32_t w0 = (kOwned[s].lo - kLo + (a - lo)) / 4, w1 = (kOwned[s].lo - kLo + (e - lo) + 3) / 4;
        for (uint32_t w = w0; w < w1; ++w)
            if (!lent(w)) return false;
        ++g_guard_lent;
        return true;
    }
    return false;
}

void keep_in_ee(uint32_t lo, uint32_t hi) {  // (testing) owned words given back to EE memory for good
    for (uint32_t v = lo & ~3u; v < hi && v < kHi; v += 4)
        if (v >= kLo) g_owned[(v - kLo) / 4 >> 6] &= ~(uint64_t{1} << ((v - kLo) / 4 & 63));
}

bool setup() {
    for (const Span& s : kOwned)
        for (uint32_t v = s.lo; v < s.hi; v += 4) set(g_owned, (v - kLo) / 4);
    if (const char* v = std::getenv("RAC1_CAMERAS_EE")) {  // testing: "<lo>-<hi>,..." Veldin addresses in hex
        for (const char* p = v; *p != '\0';) {
            char* q = nullptr;
            const unsigned long b = std::strtoul(p, &q, 16);
            if (q == p || *q != '-') break;
            p = q + 1;
            const unsigned long e = std::strtoul(p, &q, 16);
            if (q == p) break;
            keep_in_ee(static_cast<uint32_t>(b), static_cast<uint32_t>(e));
            p = *q == ',' ? q + 1 : q;
        }
    }
    g_check = g_cameras_native && env_check();
    if (g_cameras_native) bridge_guard_lent(&lent_now);  // (the guard's trap lets an access to a lent word pass)
    return true;
}
[[maybe_unused]] const bool g_ready = setup();

void check(const char* when) {
    if (!g_imported) return;
    for (uint32_t w = 0; w < kWords; ++w) {
        if (!owned(w) || lent(w)) continue;
        const uint8_t* img = image(w);
        for (uint32_t i = 0; i < 4; ++i) {
            if (img[i] == g_last.b[w * 4 + i]) continue;
            if (g_differs++ < 20)
                std::fprintf(stderr, "[cameras] differs at %s: %#x was %02x, now %02x (written outside the view)\n", when, kLo + w * 4 + i,
                             g_last.b[w * 4 + i], img[i]);
            g_last.b[w * 4 + i] = img[i];  // (each change reported once)
        }
    }
}

// owned words [w0, w1) read and written in EE memory from now until the frame's end, their image made current first
void lend_words(uint32_t w0, uint32_t w1) {
    const BridgeScope bridge;
    for (uint32_t w = w0; w < w1 && w < kWords; ++w) {
        if (!owned(w) || lent(w)) continue;
        std::memcpy(image(w), g_obj.b + w * 4, 4);
        std::memcpy(g_last.b + w * 4, g_obj.b + w * 4, 4);
        set(g_lent, w);
        ++g_lent_words;
    }
}
}  // namespace
}  // namespace cameras_state_detail

uint8_t* cameras_state_at(uint32_t base, uint32_t off, uint32_t n) {
    using namespace cameras_state_detail;
    const uint32_t v = base + off;
    if (g_imported && v >= kLo && v < kHi && n <= kHi - v) {
        const uint32_t w0 = (v - kLo) / 4, w1 = (v - kLo + n + 3) / 4;
        bool all = true, any = false;
        for (uint32_t w = w0; w < w1; ++w) {
            const bool o = owned(w) && !lent(w);
            all = all && o;
            any = any || o;
        }
        if (all) return g_obj.b + (v - kLo);
        if (any) lend_words(w0, w1);  // (a part owned and a part in EE memory: the owned part goes to EE memory too)
    }
    ++g_ee_accesses;
    return static_cast<uint8_t*>(ee_ram_ptr(ovl_xlate_data(base) + off));
}

uint32_t cameras_state_lend(uint32_t base, uint32_t off, uint32_t n) {
    using namespace cameras_state_detail;
    const uint32_t v = base + off;
    if (g_imported && v >= kLo && v < kHi) {
        const uint32_t end = n <= kHi - v ? v + n : kHi, w0 = (v - kLo) / 4, w1 = (end - kLo + 3) / 4;
        bool any = false;
        for (uint32_t w = w0; w < w1; ++w) any = any || owned(w);
        lend_words(w0, w1);
        if (any) ++g_lends;  // (a lend counts when owned words are among the bytes)
    }
    return ovl_xlate_data(base) + off;
}

bool cameras_state_overlaps(uint32_t a, uint32_t n) {
    using namespace cameras_state_detail;
    if (!g_imported) return false;
    for (uint32_t s = 0; s < kSpans; ++s) {
        const uint32_t lo = g_img[s] + (kOwned[s].lo - kOwned[s].base), hi = lo + (kOwned[s].hi - kOwned[s].lo);
        if (a < hi && a + n > lo) return true;
    }
    return false;
}

void cameras_state_flush() {
    using namespace cameras_state_detail;
    if (!g_cameras_native || !g_imported) return;
    const BridgeScope bridge;
    if (g_check) check("a flush");
    for (uint32_t w = 0; w < kWords; ++w) {
        if (!owned(w) || lent(w)) continue;
        std::memcpy(image(w), g_obj.b + w * 4, 4);
        std::memcpy(g_last.b + w * 4, g_obj.b + w * 4, 4);
    }
    ++g_flushes;
}

void cameras_state_import() {
    using namespace cameras_state_detail;
    if (!g_cameras_native) return;
    const BridgeScope bridge;
    for (uint32_t s = 0; s < kSpans; ++s) g_img[s] = ovl_xlate_data(kOwned[s].base);
    std::memset(g_lent, 0, sizeof g_lent);
    g_imported = true;
    for (uint32_t w = 0; w < kWords; ++w) {
        if (!owned(w)) continue;
        std::memcpy(g_obj.b + w * 4, image(w), 4);
        std::memcpy(g_last.b + w * 4, image(w), 4);
    }
    ++g_imports;
}

void cameras_state_ee_written(uint32_t a, uint32_t n) {
    using namespace cameras_state_detail;
    if (!g_cameras_native || !g_imported) return;
    const BridgeScope bridge;
    bool any = false;
    for (uint32_t w = 0; w < kWords; ++w) {
        if (!owned(w) || lent(w)) continue;
        const uint32_t s = span_of(w), e = g_img[s] + (kLo + w * 4 - kOwned[s].base);
        if (e + 4 <= a || e >= a + n) continue;
        std::memcpy(g_obj.b + w * 4, image(w), 4);
        std::memcpy(g_last.b + w * 4, image(w), 4);
        any = true;
    }
    if (any) ++g_pulls;
}

void cameras_state_frame_end() {
    using namespace cameras_state_detail;
    if (!g_cameras_native || !g_imported) return;
    const BridgeScope bridge;
    if (g_check) check("a frame's end");
    for (uint32_t k = 0; k < kMaskWords; ++k) {
        for (uint64_t l = g_lent[k]; l != 0; l &= l - 1) {
            const uint32_t w = k * 64 + static_cast<uint32_t>(__builtin_ctzll(l));
            std::memcpy(g_obj.b + w * 4, image(w), 4);
            std::memcpy(g_last.b + w * 4, image(w), 4);
            ++g_returns;
        }
        g_lent[k] = 0;
    }
}

CamerasEeOnly::CamerasEeOnly() : was_(g_cameras_native) { g_cameras_native = false; }
CamerasEeOnly::~CamerasEeOnly() { g_cameras_native = was_; }

void cameras_state_report() {
    using namespace cameras_state_detail;
    if (!g_cameras_native) return;
    if (g_check) {
        const BridgeScope bridge;
        check("the end");
    }
    uint32_t words = 0;
    for (uint32_t w = 0; w < kWords; ++w) words += owned(w) ? 1 : 0;
    std::printf("[cameras] native: %u words owned, %llu flushes, %llu imports, %llu pulls, %llu lends (%llu words, %llu taken back), "
                "%llu accesses in EE memory",
                words, static_cast<unsigned long long>(g_flushes), static_cast<unsigned long long>(g_imports),
                static_cast<unsigned long long>(g_pulls), static_cast<unsigned long long>(g_lends), static_cast<unsigned long long>(g_lent_words),
                static_cast<unsigned long long>(g_returns), static_cast<unsigned long long>(g_ee_accesses));
    if (g_guard_lent != 0) std::printf(", %llu guard-seen accesses to lent words", static_cast<unsigned long long>(g_guard_lent));
    if (g_check) std::printf("; check: %llu bytes differ", static_cast<unsigned long long>(g_differs));
    std::printf("\n");
}

}  // namespace rac1
