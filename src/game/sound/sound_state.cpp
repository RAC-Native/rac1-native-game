// The sound block's host copy and its EE image (sound_state.h, sound_slots.h).
#include <game/sound/sound_state.h>
#include <game/sound/sound_slots.h>

#include <game/bridge/guard.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac1 {

namespace sound_detail {
namespace {
bool env_native() {
#if defined(__WIIU__)
    return false;  // (the native storage's byte views are not audited for big endian yet: ports/wiiu/ENGINE_PLAN.md)
#endif
    const char* v = std::getenv("RAC1_SOUND_STATE");
    return v != nullptr && std::strcmp(v, "native") == 0;
}
bool env_check() {
    const char* v = std::getenv("RAC1_SOUND_CHECK");
    return v != nullptr && std::strcmp(v, "0") != 0 && v[0] != '\0';
}
}  // namespace

bool g_native = env_native();
Image g_image{};

namespace {
bool g_check = g_native && env_check();
Image g_last{};  // the image as the last flush or import left it (the check's reference)
uint64_t g_fallbacks = 0, g_flushes = 0, g_imports = 0, g_pulls = 0, g_differs = 0;
uint32_t g_fallback_first = 0;
}  // namespace

void fallback(uint32_t off) {
    if (g_fallbacks++ == 0) g_fallback_first = off;
}

namespace {
uint8_t* ee_image() { return static_cast<uint8_t*>(ee_ram_ptr(ee_base())); }

// the image compared with what the last flush or import left in it
void check(const char* when) {
    const uint8_t* img = ee_image();
    for (uint32_t i = 0; i < kSize; ++i) {
        if (img[i] == g_last.bytes[i]) continue;
        if (g_differs++ < 20)
            std::fprintf(stderr, "[sound-state] differs at %s: EE %#x was %02x, now %02x (written outside the view)\n", when,
                         ee_base() + i, g_last.bytes[i], img[i]);
    }
}
}  // namespace
}  // namespace sound_detail

bool sound_state_native() { return sound_detail::g_native; }

void sound_state_flush() {
    using namespace sound_detail;
    if (!g_native) return;
    const BridgeScope bridge;
    if (g_check) check("a flush");
    std::memcpy(ee_image(), g_image.bytes, kSize);
    g_last = g_image;
    ++g_flushes;
}

void sound_state_import() {
    using namespace sound_detail;
    if (!g_native) return;
    const BridgeScope bridge;
    std::memcpy(g_image.bytes, ee_image(), kSize);
    g_last = g_image;
    ++g_imports;
}

void sound_state_ee_written(uint32_t a, uint32_t n) {
    using namespace sound_detail;
    if (!g_native) return;
    const uint32_t lo = ee_base(), hi = ee_base() + kSize;
    const uint32_t b = a < lo ? lo : a, e = a + n > hi ? hi : a + n;
    if (b >= e) return;
    const BridgeScope bridge;
    std::memcpy(g_image.bytes + (b - lo), ee_image() + (b - lo), e - b);
    std::memcpy(g_last.bytes + (b - lo), ee_image() + (b - lo), e - b);
    ++g_pulls;
}

void sound_state_report() {
    using namespace sound_detail;
    if (!g_native) return;
    if (g_check) {
        const BridgeScope bridge;
        check("the end");
    }
    std::printf("[sound-state] native: %llu flushes, %llu imports, %llu pulls, %llu accesses outside the block", static_cast<unsigned long long>(g_flushes),
                static_cast<unsigned long long>(g_imports), static_cast<unsigned long long>(g_pulls), static_cast<unsigned long long>(g_fallbacks));
    if (g_fallbacks != 0) std::printf(" (the first at block offset %#x)", g_fallback_first);
    if (g_check) std::printf("; check: %llu bytes differ", static_cast<unsigned long long>(g_differs));
    std::printf("\n");
}

}  // namespace rac1
