// The inventory's host copy and its EE image (inventory_state.h, inventory.h).
#include <game/hero/inventory_state.h>
#include <game/hero/inventory.h>

#include <game/bridge/guard.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace rac1 {

namespace inventory_detail {
namespace {
bool env_native() {
#if defined(__WIIU__)
    return false;  // (the native storage's byte views are not audited for big endian yet: ports/wiiu/ENGINE_PLAN.md)
#endif
    const char* v = std::getenv("RAC1_INVENTORY");
    return v != nullptr && std::strcmp(v, "native") == 0;
}
bool env_check() {
    const char* v = std::getenv("RAC1_INVENTORY_CHECK");
    return v != nullptr && std::strcmp(v, "0") != 0 && v[0] != '\0';
}
}  // namespace

bool g_native = env_native();
Image g_image{};

namespace {
bool g_check = g_native && env_check();
Image g_last{};  // the image as the last flush, import or pull left it (the check's reference)
uint64_t g_fallbacks = 0, g_flushes = 0, g_imports = 0, g_pulls = 0, g_differs = 0;
uint32_t g_fallback_first = 0;
}  // namespace

void fallback(uint32_t ee) {
    if (g_fallbacks++ == 0) g_fallback_first = ee;
}

namespace {
uint8_t* ee_piece(const Piece& p) { return static_cast<uint8_t*>(ee_ram_ptr(p.ee)); }

// the image compared with what the last flush, import or pull left in it
void check(const char* when) {
    for (const Piece& p : kPieces) {
        const uint8_t* img = ee_piece(p);
        for (uint32_t i = 0; i < p.size; ++i) {
            if (img[i] == g_last.bytes[p.off + i]) continue;
            if (g_differs++ < 20)
                std::fprintf(stderr, "[inventory] differs at %s: EE %#x was %02x, now %02x (written outside the view)\n", when, p.ee + i,
                             g_last.bytes[p.off + i], img[i]);
        }
    }
}
}  // namespace
}  // namespace inventory_detail

bool inventory_state_native() { return inventory_detail::g_native; }

bool inventory_state_overlaps(uint32_t a, uint32_t n) {
    for (const inventory_detail::Piece& p : inventory_detail::kPieces)
        if (a < p.ee + p.size && a + n > p.ee) return true;
    return false;
}

void inventory_state_flush() {
    using namespace inventory_detail;
    if (!g_native) return;
    const BridgeScope bridge;
    if (g_check) check("a flush");
    for (const Piece& p : kPieces) std::memcpy(ee_piece(p), g_image.bytes + p.off, p.size);
    g_last = g_image;
    ++g_flushes;
}

void inventory_state_import() {
    using namespace inventory_detail;
    if (!g_native) return;
    const BridgeScope bridge;
    for (const Piece& p : kPieces) std::memcpy(g_image.bytes + p.off, ee_piece(p), p.size);
    g_last = g_image;
    ++g_imports;
}

void inventory_state_ee_written(uint32_t a, uint32_t n) {
    using namespace inventory_detail;
    if (!g_native) return;
    bool any = false;
    for (const Piece& p : kPieces) {
        const uint32_t b = a < p.ee ? p.ee : a, e = a + n > p.ee + p.size ? p.ee + p.size : a + n;
        if (b >= e) continue;
        const BridgeScope bridge;
        const uint8_t* src = ee_piece(p) + (b - p.ee);
        std::memcpy(g_image.bytes + p.off + (b - p.ee), src, e - b);
        std::memcpy(g_last.bytes + p.off + (b - p.ee), src, e - b);
        any = true;
    }
    if (any) ++g_pulls;
}

InventoryEeOnly::InventoryEeOnly() : was_(inventory_detail::g_native) { inventory_detail::g_native = false; }
InventoryEeOnly::~InventoryEeOnly() { inventory_detail::g_native = was_; }

void inventory_state_report() {
    using namespace inventory_detail;
    if (!g_native) return;
    if (g_check) {
        const BridgeScope bridge;
        check("the end");
    }
    std::printf("[inventory] native: %llu flushes, %llu imports, %llu pulls, %llu accesses outside the pieces",
                static_cast<unsigned long long>(g_flushes), static_cast<unsigned long long>(g_imports), static_cast<unsigned long long>(g_pulls),
                static_cast<unsigned long long>(g_fallbacks));
    if (g_fallbacks != 0) std::printf(" (the first at EE %#x)", g_fallback_first);
    if (g_check) std::printf("; check: %llu bytes differ", static_cast<unsigned long long>(g_differs));
    std::printf("\n");
}

}  // namespace rac1
