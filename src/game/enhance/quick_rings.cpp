// Three quick select rings (see src/host/quick_rings.h). Not a port: everything here is new, on top of the game's quick
// select (quick_select.cpp: its slots 0x17dac0, 0x1c bytes each, +0 the icon's animation, +0x18 the item) and the pause
// menu's Quick Select page (pause_menu_quick.cpp: its items at w+0x30).
#include <game/hero/hero.h>
#include <game/hero/inventory.h>
#include <host/quick_rings.h>
#include <game/enhance/advanced.h>
#include "online_options.hpp"
#include <host/mod_code.h>

#include <game/math/vecmath.h>
#include <game/ovl/player_parts.h>
#include <game/enhance/voice_language.h>  // (pages_language)
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/pause_menu.h>
#include <game/ovl/pause_menu_pages.h>
#include <game/save/save_system.h>

#include <cstdio>
#include <cstring>
#include <utility>
#include <utility>

namespace rac1 {

namespace {
constexpr uint32_t PAD = 0x0013c940;    // pad 1's state (pad_build)
constexpr uint32_t ITEMS = 0x25;        // the item ids
constexpr uint32_t PC_ITEM = 0x400;     // our item in save<N>.pc (advanced.cpp's ids are below 0x100, the level mods' 0x200,
                                        // the mods' code's 0x300)
constexpr uint8_t PC_VERSION = 1;
// the pad's shoulder buttons (the low byte: L2 1, R2 2, L1 4, R1 8), triangle 0x10
constexpr uint32_t L2 = 1, R2 = 2, L1 = 4, R1 = 8, SHOULDERS = 0xf, TRIANGLE = 0x10;
// Our texts' strings, made at each lookup: the block 0xfa100..0xfa200 (in the PS2 kernel's first megabyte, as the Advanced
// block's: after the Vendor's 0xfa000..0xfa100, before the Language page's 0xfa200): "Ring N" +0, the button names +0x80
constexpr uint32_t QRG = 0x000fa100u;
constexpr int32_t TEXT_FIRST = 0x7a00;  // "Ring 1".."Ring 3" (0x7a00..0x7a02)
constexpr uint32_t LABEL = QRG, BUTTONS = QRG + 0x80;  // (the buttons: 4 strings of 4 bytes, L1 R1 L2 R2)

uint8_t g_rings[2][8] = {};  // rings 2 and 3 (0 an empty place)
int g_current = 0;           // the ring shown / last used (0..2)
int g_switch = 0;            // a ring switch asked for by the pad (-1 left, 1 right; summed)
uint32_t g_prev_raw = 0;     // pad 1's held buttons at its last build
uint32_t g_taken = 0;        // the shoulder buttons pressed with the quick select open: the game does not see them until let go
int g_fade = 0;              // frames since the last ring switch (the icons fade in)
bool g_closed = false;      // the closing noted (the log)
int g_menu_ring = 0;         // the ring the pause menu's page edits
uint8_t g_kept[2][8] = {};   // the rings over the challenge mode's new game
int g_kept_current = 0;

// orig: (none) — enhancement: the ring `r` wrapped to 0..2
int ring_wrap(int r) { return ((r % 3) + 3) % 3; }

// orig: (none) — enhancement: the quick select open (slot 3 of the HUD's elements, its update 0x237ba0), in gameplay
bool quick_select_open() { player_parts_need(kPartHud); return lw(OV(0x0015f5c4)) == 0 && lwu(OV(0x0017dc50) + 3 * 0x90 + 0x14) == OVF(0x00237ba0); }

// orig: (none) — enhancement: the quick select's slots made from the ring shown, as quick_select_start makes them from ring 1
// (an item a plugin's weapon_allow disallows: the place shown empty)
void slots_fill() {
    player_parts_need(kPartHud);
    for (uint32_t i = 0; i < 8; ++i) {
        uint32_t item = quick_rings_item(g_current, static_cast<int>(i));
        if (!mod_code_weapon_allowed(item) || !quick_rings_item_valid(item)) item = 0;
        sw(OV(0x0017dac0) + i * 0x1c + 0x18, item);
        sw(OV(0x0017dac0) + i * 0x1c, lhu(item * 0x4c + OV(0x00179ac0) + 0x38));
    }
}

// orig: (none) — enhancement: the fade's length (the quick select's own, 0x15f780), at least 1
int fade_frames() {
    const int n = lw(OV(0x0015f780));
    return n < 1 ? 1 : n;
}

// orig: (none) — enhancement: a button's glyph as an EE string (the small font's characters 0x14..0x17: L1 R1 L2 R2, as the
// pause page's own L1 / R1 texts 0x160398 / 0x1603a0 are written)
uint32_t button_text(uint32_t glyph) {
    const uint32_t s = BUTTONS + (glyph & 3) * 4;
    sw(s, glyph);
    return s;
}

// orig: (none) — enhancement: three dots centred on (cx, y), the ring `lit` lit: colour `col`, the others grey, alpha `alpha`
void ring_dots(int32_t cx, int32_t y, int lit, uint64_t col, int32_t alpha) {
    const uint64_t a = static_cast<uint64_t>(alpha) << 24;
    for (int k = 0; k < 3; ++k) {
        const int32_t dx = cx + (k - 1) * 0x10;
        gs_flat_rect(dx - 3, y - 3, dx + 5, y + 5, a, 0);  // (the shadow)
        gs_flat_rect(dx - 4, y - 4, dx + 4, y + 4, k == lit ? col : a | 0x605848u, 0);
    }
}

// orig: (none) — enhancement: the items of ring `r` written from the 8 words at `src`
void ring_write(int r, uint32_t src) {
    for (uint32_t i = 0; i < 8; ++i) {
        const uint32_t item = lwu(src + i * 4);
        if (r == 0) inventory_view().ring[i] = item;
        else g_rings[r - 1][i] = static_cast<uint8_t>(item < ITEMS ? item : 0);
    }
}
}  // namespace

// orig: (none) — enhancement (quick_rings.h)
int quick_rings_shown() { return quick_rings_count() > 1 ? g_current : 0; }

// orig: (none) — robustness (#178, quick_rings.h)
bool quick_rings_item_valid(uint32_t item) {
    if (item == 0) return true;
    return item < ITEMS && lw(OV(0x00179ac0) + item * 0x4c + 8) == 0;
}

// orig: (none) — enhancement (#178, quick_rings.h)
bool quick_rings_equip_ok(uint32_t item) { return g_advanced_disabled || quick_rings_item_valid(item); }

// orig: (none) — robustness (#178, quick_rings.h)
void quick_rings_sanitize() {
    for (uint32_t i = 0; i < 8; ++i) {
        const uint32_t item = inventory_view().ring[i];
        if (quick_rings_item_valid(item)) continue;
        std::printf("[quick rings] ring 1 place %u held item 0x%x, which is not a held item: emptied\n", i + 1, item);
        inventory_view().ring[i] = 0;
    }
    for (int r = 0; r < 2; ++r)
        for (uint32_t i = 0; i < 8; ++i) {
            const uint32_t item = g_rings[r][i];
            if (quick_rings_item_valid(item)) continue;
            std::printf("[quick rings] ring %d place %u held item 0x%x, which is not a held item: emptied\n", r + 2, i + 1, item);
            g_rings[r][i] = 0;
        }
}

// orig: (none) — enhancement (quick_rings.h)
uint32_t quick_rings_item(int ring, int place) {
    if (place < 0 || place >= 8) return 0;
    const uint32_t item = ring <= 0 || ring > 2 ? static_cast<uint32_t>(inventory_view().ring[static_cast<uint32_t>(place)]) : g_rings[ring - 1][place];
    return g_advanced_disabled || quick_rings_item_valid(item) ? item : 0;  // (enhancements on: an item that cannot be held, the place shown empty)
}

// orig: (none) — enhancement (quick_rings.h)
uint32_t quick_rings_shown_item(int32_t place) {
    if (quick_rings_shown() == 0) return inventory_view().ring[static_cast<uint32_t>(place)];  // (the game's read, as it was)
    return quick_rings_item(g_current, place);
}

// orig: (none) — enhancement (quick_rings.h)
uint32_t quick_rings_pad(uint32_t pad, uint32_t held) {
    if (pad != PAD) return held;
    const uint32_t pressed = held & ~g_prev_raw;
    g_prev_raw = held;
    if (quick_rings_count() < 3) {
        g_taken = 0;
        g_switch = 0;
        return held;
    }
    if (quick_select_open()) {
        g_taken |= pressed & SHOULDERS;
        if ((pressed & SHOULDERS) != 0) std::printf("[quick rings] shoulder buttons 0x%x kept from the game\n", pressed & SHOULDERS);
        if ((held & TRIANGLE) != 0) {
            if ((pressed & (L1 | L2)) != 0) --g_switch;
            if ((pressed & (R1 | R2)) != 0) ++g_switch;
        }
    }
    g_taken &= held;  // (let go: the game sees the button again from its next press)
    return held & ~g_taken;
}

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_start(uint32_t) {
    g_switch = 0;
    g_closed = false;
    g_fade = fade_frames();
    if (quick_rings_count() < 3) return;
    std::printf("[quick rings] opened on ring %d (in hand 0x%x)\n", g_current + 1, hero_view().slots[0].item.as<uint32_t>());
    if (g_current != 0) slots_fill();
}

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_update(uint32_t e) {
    player_parts_need(kPartHud | kPartPad);
    if (quick_rings_count() < 3) return;
    if (g_fade < fade_frames()) ++g_fade;
    const int d = g_switch;
    g_switch = 0;
    if ((lwu(PAD + 0x1c0) & TRIANGLE) == 0) {  // (Triangle let go: the ring is closing)
        if (!g_closed) {
            const int32_t sel = lw(e + 0x74);
            std::printf("[quick rings] closed on ring %d, place %d, item 0x%x\n", g_current + 1, sel,
                        sel >= 0 && sel < 8 ? lwu(OV(0x0017dac0) + static_cast<uint32_t>(sel) * 0x1c + 0x18) : 0u);
        }
        g_closed = true;
        return;
    }
    g_closed = false;
    if (d == 0) return;
    g_current = ring_wrap(g_current + d);
    std::printf("[quick rings] ring %d shown\n", g_current + 1);
    slots_fill();
    // the selection kept on its place when the new ring has an item there, else none (the stick or the d-pad picks one)
    const int32_t sel = lw(e + 0x74);
    if (sel >= 0 && sel < 8 && lw(OV(0x0017dac0) + static_cast<uint32_t>(sel) * 0x1c) == 0) sw(e + 0x74, 0xffffffffu);
    sb(e + 0x71, 0);  // (the choice's name fades in, as when the selection moves)
    g_fade = 0;
}

// orig: (none) — enhancement (quick_rings.h)
int32_t quick_rings_icon_alpha(int32_t a) {
    if (quick_rings_count() < 3) return a;
    const int n = fade_frames();
    return g_fade >= n ? a : a * g_fade / n;
}

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_draw(uint32_t, int32_t x, int32_t y, int32_t alpha) {
    if (quick_rings_count() < 3) return;
    const int32_t w = lw(OV(0x0015f718));
    const uint64_t a = static_cast<uint64_t>(static_cast<int64_t>(alpha));
    const int32_t top = y - 0x16;  // a line above the box
    // the arrows (the pause page's frame 0xe99e, smaller: the left one as its L1's, the right one mirrored), the L1 / R1
    // glyphs beside them, the three dots between
    const int32_t arrow = hud_frame(0xe99e, 0);
    hud_sprite(arrow, x + 2, top + 0x14, 0x14, -0x14, a);
    hud_sprite(arrow, x + w - 2, top + 0x14, -0x14, -0x14, a);
    const uint64_t col = (static_cast<uint64_t>(alpha) << 24) | 0xffa888u;
    text_centered_small(x + 0x22, top + 2, col, button_text(0x14), -1);
    text_centered_small(x + w - 0x22, top + 2, col, button_text(0x15), -1);
    ring_dots(x + lw(OV(0x0015f720)), top + 0xa, g_current, col, alpha);
}

// orig: (none) — enhancement (quick_rings.h)
uint32_t quick_rings_menu_item(uint32_t, int place) {
    if (place == 0) g_menu_ring = quick_rings_shown();  // (the page opens on the ring the quick select shows)
    return quick_rings_item(g_menu_ring, place);
}

// orig: (none) — enhancement (quick_rings.h)
bool quick_rings_menu_focus_out(uint32_t w) {
    if (quick_rings_count() < 3 || g_menu_ring == 0) return false;
    ring_write(g_menu_ring, w + 0x30);
    return true;
}

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_menu_update(uint32_t w) {
    if (quick_rings_count() < 3) return;
    const uint32_t pressed = lwu(PAD + 0x1c4);
    const int d = ((pressed & R2) != 0 ? 1 : 0) - ((pressed & L2) != 0 ? 1 : 0);
    if (d == 0) return;
    ring_write(g_menu_ring, w + 0x30);
    g_menu_ring = ring_wrap(g_menu_ring + d);
    for (uint32_t i = 0; i < 8; ++i) sw(w + 0x30 + i * 4, quick_rings_item(g_menu_ring, static_cast<int>(i)));
    moby_sound_start(1, 0x11, lwu(w + 0x14));
}

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_menu_draw(uint32_t w) {
    if (quick_rings_count() < 3) return;
    const int32_t wd = lw(w + 0x20), h = lw(w + 0x24);
    const uint64_t col = 0x80ffa888ull;
    // the L2 / R2 arrows in the bottom corners (the L1 / R1 ones of 0x27e768 are in the top corners: arrow y 0x27, glyph
    // y 0xf), the arrows the other way up; the ring edited in the wheel's centre (empty on this page), its dots under it
    const int32_t arrow = hud_frame(0xe99e, 0);
    hud_sprite(arrow, 8, h - 0x27, 0x20, 0x20, 0x80);
    hud_sprite(arrow, wd - 10, h - 0x27, -0x20, 0x20, 0x80);
    text_small(0x28, h - 0x1b, col, button_text(0x16), -1);
    text_small(wd - 0x3c, h - 0x1b, col, button_text(0x17), -1);
    const uint32_t label = quick_rings_text(TEXT_FIRST + g_menu_ring);
    text_small((wd - text_width_small(label, -1)) / 2, h / 2 - 0xe, col, label, -1);
    ring_dots(wd / 2, h / 2 + 8, g_menu_ring, col, 0x80);
}

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_give(uint32_t id) {
    if (quick_rings_count() < 3 || id == 0 || id >= ITEMS || !quick_rings_item_valid(id)) return;
    for (auto& ring : g_rings)
        for (uint8_t& place : ring)
            if (place == 0) {
                place = static_cast<uint8_t>(id);
                // Only the owner can publish this new assignment. Other machines
                // see it with the next confirmed profile from that player.
                if (online::coupled && online::local_hero == online::in_place) {
                    for (auto& item : online::owner.rings)
                        if (item == 0) {
                            item = place;
                            break;
                        }
                }
                return;
            }
}

namespace {
// orig: (none) — enhancement: rings 2 and 3 and the ring last used put into a save's item list, when there is something to keep
void rings_items_put(save_system::ItemList& out) {
    bool any = g_current != 0;
    for (const auto& ring : g_rings)
        for (uint8_t place : ring) any = any || place != 0;
    if (!any) return;
    std::vector<uint8_t> item = {PC_VERSION, static_cast<uint8_t>(g_current)};
    for (const auto& ring : g_rings) item.insert(item.end(), ring, ring + 8);
    out.put(save_system::ItemChunk::QuickRings, static_cast<uint16_t>(PC_ITEM), item);
}
}  // namespace

// orig: (none) — enhancement (quick_rings.h)
uint32_t quick_rings_pc_items(std::vector<uint8_t>& d) {
    save_system::ItemList l;
    rings_items_put(l);
    return l.append_items(d);
}

// orig: (none) — enhancement (quick_rings.h)
bool quick_rings_pc_item(uint32_t id, const uint8_t* p, uint32_t size) {
    if (id != PC_ITEM) return false;
    if (size < 18 || p[0] < 1) return true;  // (not readable: the rings left empty)
    g_current = p[1] <= 2 ? p[1] : 0;
    for (uint32_t r = 0; r < 2; ++r)
        for (uint32_t i = 0; i < 8; ++i) {
            const uint8_t item = p[2 + r * 8 + i];
            g_rings[r][i] = item < ITEMS ? item : 0;
        }
    std::printf("[quick rings] rings 2 and 3 loaded with the save (ring %d last used)\n", g_current + 1);
    return true;
}

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_pc_reset() {
    std::memset(g_rings, 0, sizeof g_rings);
    g_current = 0;
}

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_new_game() { quick_rings_pc_reset(); }

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_challenge_keep() {
    std::memcpy(g_kept, g_rings, sizeof g_kept);
    g_kept_current = g_current;
}

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_challenge_restore() {
    for (uint32_t r = 0; r < 2; ++r)
        for (uint32_t i = 0; i < 8; ++i) {
            const uint8_t item = g_kept[r][i];
            g_rings[r][i] = item != 0 && inventory_view().owned[item] != 0 ? item : 0;
        }
    g_current = g_kept_current;
}

// orig: (none) — enhancement (quick_rings.h)
uint32_t quick_rings_text(int32_t id) {
    if (id < TEXT_FIRST || id >= TEXT_FIRST + 3) return 0;
    // per language (0x15ed88: 0 English, 2 French, 3 German, 4 Spanish, 5 Italian)
    static const char* const WORD[6] = {"Ring", "Ring", "Anneau", "Ring", "Anillo", "Anello"};
    uint32_t lang = pages_language();
    if (lang >= 6) lang = 0;
    char s[0x20];
    std::snprintf(s, sizeof s, "%s %d", WORD[lang], id - TEXT_FIRST + 1);
#if defined(__WIIU__)
    ee_copy_in(LABEL, s, sizeof s);  // (the PS2's bytes: a big-endian host's words hold them swizzled, ee_memory.h)
#else
    std::memcpy(ee_ram_ptr(LABEL), s, sizeof s);
#endif
    return LABEL;
}

// orig: (none) — enhancement (src/host/quick_rings.h): this owner added to the save system's list
void quick_rings_items_owner_add() {
    save_system::ItemOwner o;
    o.name = "quick rings";
    o.order = 30;
    o.write = rings_items_put;
    o.reset = [](bool) { quick_rings_pc_reset(); };
    o.read = quick_rings_pc_item;
    save_system::item_owner_add(o);
}

namespace {
// each player's own, by its number (quick_rings_hero_swap exchanges them with the globals; file scope so that the state over the
// network can write them, quick_rings_heroes_state)
uint32_t g_slot_prev_raw[8] = {}, g_slot_taken[8] = {};
// (the wheel's own: each player opens, switches and closes its own)
int g_slot_current[8] = {}, g_slot_switch[8] = {}, g_slot_fade[8] = {};
bool g_slot_closed[8] = {};
}  // namespace

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_hero_swap(int slot) {
    if (slot < 0 || slot >= 8) return;
    std::swap(g_prev_raw, g_slot_prev_raw[slot]);
    std::swap(g_taken, g_slot_taken[slot]);
    std::swap(g_current, g_slot_current[slot]);
    std::swap(g_switch, g_slot_switch[slot]);
    std::swap(g_fade, g_slot_fade[slot]);
    std::swap(g_closed, g_slot_closed[slot]);
}

// The rings' state over the network (docs/multiplayer-modes.md 13.3, 18 December 2026): the words the simulation reads, little
// endian 32-bit, a version word and the counts first (as advanced_heroes_state). Per player (the one in place, then slots 0..7 as they
// lie: with another player in place, his slot holds player 1's): the last held buttons, the shoulder buttons kept, the ring
// shown, the switch asked for. Not in it: g_fade (the icons' alpha) and g_closed (a log's guard): drawing only. Then the globals
// no slot holds: rings 2 and 3 (16 words), the ring the pause menu's page edits, the rings kept over a challenge new game
// (16 words) and the ring kept with them. All of these are set from the pad records or the pause menu's widgets, which the records drive
namespace {
constexpr uint32_t kRingsVersion = 1;
constexpr uint32_t kRingsPlayerWords = 4;
constexpr uint32_t kRingsGlobalWords = 16 + 1 + 16 + 1;
constexpr uint32_t kRingsSlots = 8;
void ring_word(std::vector<uint8_t>& out, uint32_t v) {
    for (int k = 0; k < 4; ++k) out.push_back(static_cast<uint8_t>(v >> (8 * k)));
}
uint32_t ring_take(const uint8_t* p, size_t& at) {
    const uint32_t v = static_cast<uint32_t>(p[at]) | static_cast<uint32_t>(p[at + 1]) << 8 | static_cast<uint32_t>(p[at + 2]) << 16 |
                       static_cast<uint32_t>(p[at + 3]) << 24;
    at += 4;
    return v;
}
}  // namespace

// orig: (none) — enhancement (quick_rings.h)
void quick_rings_heroes_state(std::vector<uint8_t>& out) {
    ring_word(out, kRingsVersion);
    ring_word(out, kRingsPlayerWords);
    ring_word(out, kRingsSlots);
    ring_word(out, kRingsGlobalWords);
    ring_word(out, g_prev_raw);
    ring_word(out, g_taken);
    ring_word(out, static_cast<uint32_t>(g_current));
    ring_word(out, static_cast<uint32_t>(g_switch));
    for (uint32_t k = 0; k < kRingsSlots; ++k) {
        ring_word(out, g_slot_prev_raw[k]);
        ring_word(out, g_slot_taken[k]);
        ring_word(out, static_cast<uint32_t>(g_slot_current[k]));
        ring_word(out, static_cast<uint32_t>(g_slot_switch[k]));
    }
    for (const auto& ring : g_rings)
        for (uint8_t item : ring) ring_word(out, item);
    ring_word(out, static_cast<uint32_t>(g_menu_ring));
    for (const auto& ring : g_kept)
        for (uint8_t item : ring) ring_word(out, item);
    ring_word(out, static_cast<uint32_t>(g_kept_current));
}

// orig: (none) — enhancement (quick_rings.h)
bool quick_rings_heroes_set_state(const uint8_t* p, size_t n) {
    if (n != 4 * (4 + kRingsPlayerWords * (1 + kRingsSlots) + kRingsGlobalWords)) return false;
    size_t at = 0;
    if (ring_take(p, at) != kRingsVersion || ring_take(p, at) != kRingsPlayerWords || ring_take(p, at) != kRingsSlots ||
        ring_take(p, at) != kRingsGlobalWords)
        return false;
    uint32_t cur[kRingsPlayerWords], slots[kRingsSlots][kRingsPlayerWords];
    for (uint32_t& v : cur) v = ring_take(p, at);
    for (auto& s : slots)
        for (uint32_t& v : s) v = ring_take(p, at);
    uint32_t rings[2][8], kept[2][8];
    for (auto& ring : rings)
        for (uint32_t& v : ring) v = ring_take(p, at);
    const uint32_t menu_ring = ring_take(p, at);
    for (auto& ring : kept)
        for (uint32_t& v : ring) v = ring_take(p, at);
    const uint32_t kept_current = ring_take(p, at);
    // (a ring number outside 0..2, an item outside the ids: refused, as a form this build does not write)
    auto ring_ok = [](uint32_t r) { return r <= 2; };
    bool ok = ring_ok(cur[2]) && ring_ok(menu_ring) && ring_ok(kept_current);
    for (const auto& s : slots) ok = ok && ring_ok(s[2]);
    for (int r = 0; r < 2; ++r)
        for (int i = 0; i < 8; ++i) ok = ok && rings[r][i] < ITEMS && kept[r][i] < ITEMS;
    if (!ok) return false;
    g_prev_raw = cur[0], g_taken = cur[1], g_current = static_cast<int>(cur[2]), g_switch = static_cast<int>(cur[3]);
    for (uint32_t k = 0; k < kRingsSlots; ++k) {
        g_slot_prev_raw[k] = slots[k][0], g_slot_taken[k] = slots[k][1];
        g_slot_current[k] = static_cast<int>(slots[k][2]), g_slot_switch[k] = static_cast<int>(slots[k][3]);
    }
    for (int r = 0; r < 2; ++r)
        for (int i = 0; i < 8; ++i) {
            g_rings[r][i] = static_cast<uint8_t>(rings[r][i]);
            g_kept[r][i] = static_cast<uint8_t>(kept[r][i]);
        }
    g_menu_ring = static_cast<int>(menu_ring);
    g_kept_current = static_cast<int>(kept_current);
    return true;
}

}  // namespace rac1

namespace rac1::online {
Rings read_rings() {
    Rings r;
    static_assert(sizeof g_rings == r.size());
    std::memcpy(r.data(), g_rings, r.size());
    return r;
}
void write_rings(const Rings& r) { std::memcpy(g_rings, r.data(), r.size()); }
int menu_ring(int ring) { return std::exchange(g_menu_ring, ring); }
}  // namespace rac1::online
