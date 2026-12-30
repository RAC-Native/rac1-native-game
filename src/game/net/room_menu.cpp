#if defined(__WIIU__)
#include <game/render/mrp_chain.h>
#include <runtime/ee/game_thread.h>
#endif
#include <game/net/room_menu.h>
#include <game/save/save_system.h>

#include <algorithm>
#include <any>
#include <cstdio>
#include <cstring>
#include <deque>
#include <utility>
#include <vector>

#include <game/hero/hero.h>
#include <game/hero/inventory_state.h>
#include <game/input/pad_build.h>
#include <game/lib/snd989.h>
#include <game/net/net_play.h>
#include <game/net/players.h>
#if defined(__WIIU__)
#include <game/net/room_menu_zones.h>
#endif
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/pause_menu.h>
#include <game/ovl/vendor_screens.h>
#include <game/ovl/vendor_tr.h>
#include <game/enhance/vendor_buy_all.h>
#include <game/hero/inventory.h>
#include <game/net/free_vendor.h>
#include <host/menu_pointer.h>  // (enhancement: the mouse in the menus)
#include "profile.h"
#include <game/sound/sound_slots.h>
#include <host/level_slots.h>
#include <runtime/gs/gs_memory.h>
#include <runtime/iop/snd989_iop.h>
#include <runtime/kernel/ee_memory.h>
#include "wire_le.h"

namespace rac1 {
extern bool g_menu_room;  // pause_menu.cpp: the menu under way is a room's player's own
// what our own pages keep of a menu outside the EE's memory (players.cpp's kMenuStates)
void advanced_menu_state(std::any* out, const std::any* in);
void controls_menu_state(std::any* out, const std::any* in);
void graphics_menu_state(std::any* out, const std::any* in);
void mods_menu_state(std::any* out, const std::any* in);
void mp_menu_state(std::any* out, const std::any* in);
void level_slots_menu_state(std::any* out, const std::any* in);
void options_ui_menu_state(std::any* out, const std::any* in);  // (options_ui.cpp: the grid menus' state)
}  // namespace rac1

namespace rac1::mp {

namespace {
constexpr void (*kStates[7])(std::any*, const std::any*) = {advanced_menu_state, controls_menu_state, graphics_menu_state,
                                                            mods_menu_state, mp_menu_state, level_slots_menu_state,
                                                            options_ui_menu_state};
constexpr uint32_t kRequests = 0x0013f350u + 0x20b8u;                 // the hero's slots' requests: what a menu equips
struct Run {
    uint32_t at, size;
    bool player;  // (the player's own: changed in its context)
    std::vector<uint8_t> before;
};
struct Menu {
    int player = 0;          // asked for or open, 0 not
    int32_t screen = 0;      // (menu_open's: 0 the pause menu, 0xa the map)
    bool open = false, in = false, quit = false, starting = false;
    std::deque<std::vector<uint8_t>> pads;
    gs::LocalMemory::Snapshot video;
    std::vector<Run> runs;
    std::any states[std::size(kStates)];
    int asked = 0, waited = 0;  // (the Vendor's: purchases sent and not yet done by the room, the updates since)
    bool vendor() const { return screen == kVendorScreens || screen == kVendorPda; }
    int32_t mode() const { return vendor() ? 5 : 3; }  // (the game mode it runs in)
} g;

// --- the Vendor's screens: what the player has in the game now, read before the copy is put in place
constexpr uint32_t kForSale = 0x0015edd0;  // (12 bytes: free_vendor.cpp)
constexpr int32_t kItems = 0x25;
struct Has {
    uint32_t bolts = 0, sale[3] = {};
    int32_t ammo[kItems] = {};
    uint8_t owned[kItems] = {};
};
Has has_now(int player) {
    Has h;
    h.bolts = players_word(player, vendor::BOLTS);
    for (uint32_t i = 0; i < 3; ++i) h.sale[i] = players_word(player, kForSale + i * 4);
    for (int32_t i = 0; i < kItems; ++i) {
        h.ammo[i] = static_cast<int32_t>(players_word(player, inventory_view().ammo[i].ee_addr()));
        const uint32_t a = inventory_view().owned[i].ee_addr();
        h.owned[i] = static_cast<uint8_t>(players_word(player, a & ~3u) >> (a & 3u) * 8);
    }
    return h;
}
// The same put in the copy: a partner's purchase from the shared bolts, a refused one given back
void has_put(const Has& h) {
    using namespace vendor;
    if (lw(VS + STATE) != 1 || lw(VS + STEP) != 0 || lw(CLOSING) != 0) return;
    if (g.asked > 0 && ++g.waited < 180) return;
    g.asked = g.waited = 0;
    bool list = false;
    sw(BOLTS, h.bolts);
    for (uint32_t i = 0; i < 3; ++i) {
        list = list || lwu(kForSale + i * 4) != h.sale[i];
        sw(kForSale + i * 4, h.sale[i]);
    }
    for (int32_t i = 0; i < kItems; ++i) {
        if (inventory_view().ammo[i] != h.ammo[i]) inventory_view().ammo[i] = static_cast<uint32_t>(h.ammo[i]);
        if (inventory_view().owned[i] == h.owned[i]) continue;
        inventory_view().owned[i] = h.owned[i];
        list = true;
    }
    if (!list) return;
    item_list_build(lw(VS + PDA) > 0 ? 1 : 0);
    if (const int32_t last = lw(VS + COUNT) - 1; last < lw(VS + CURSOR)) sw(VS + CURSOR, static_cast<uint32_t>(last < 0 ? 0 : last));
    if (lw(VS + DRAW_MODE) == 1) sw(CURSOR_MOVED, 1);  // (the hologram made again)
}
void bought(int32_t item, bool ammo, int32_t count) {
    const uint32_t id = static_cast<uint32_t>(g.player) << 16 | static_cast<uint32_t>(item & 0xff) << 8 |
                        (lw(vendor::VS + vendor::PDA) != 0 ? 2u : 0u) | (ammo ? 1u : 0u);
    const bool sent = net_play_room_action(kVendorAction, id, static_cast<uint64_t>(count));
    if (sent) ++g.asked, g.waited = 0;
    std::printf("[menu] player %d's Vendor: item %d %s x%d asked%s\n", g.player, item, ammo ? "ammo" : "weapon", count,
                sent ? "" : " (not sent: not in a room)");
    std::fflush(stdout);
}

// Only equipment requests and the primary inventory ring use numbered actions.
std::vector<Run> runs_make() {
    std::vector<Run> r = {{kRequests, 16, true, {}}, {0x00141ea0u, 0x20, true, {}}};
    // Camera, Advanced and device values are captured from this private menu by
    // profile::menu_end. A packed EE word can contain several different owners.
    return r;
}
void words_read(uint32_t at, uint32_t size, std::vector<uint8_t>& out) {
    out.resize(size);
    const InventoryEeRead inv(at, size);
    for (uint32_t i = 0; i < size; ++i) out[i] = lbu(at + i);
}
// what the menu changed, to the room's tick
void changes_send() {
    int n = 0, lost = 0;
    for (Run& r : g.runs) {
        std::vector<uint8_t> now;
        words_read(r.at, r.size, now);
        for (uint32_t o = 0; o < r.size; o += 4) {
            if (std::memcmp(&now[o], &r.before[o], 4) == 0) continue;
            const auto v = get_le<uint32_t>(&now[o]);  // (the PS2's bytes, lbu's)
            std::printf("[menu] player %d's menu: %07x = %08x\n", g.player, r.at + o, v);
            const uint64_t value = static_cast<uint64_t>(v) | static_cast<uint64_t>(r.player ? g.player : 0) << 32;
            if (net_play_room_action(kMenuAction, r.at + o, value)) ++n;
            else ++lost;
        }
    }
    std::printf("[menu] player %d's menu closed: %d words changed%s\n", g.player, n, lost != 0 ? " (some not sent: the room ended)" : "");
    std::fflush(stdout);
}
void states(bool in) {
    for (size_t i = 0; i < std::size(kStates); ++i) kStates[i](in ? nullptr : &g.states[i], in ? &g.states[i] : nullptr);
}
#if defined(__WIIU__)
// The menu's EE memory beside the world's: the whole of it where that is a pointer's exchange, the places it writes elsewhere
bool memory_take() { return room_zones() ? room_zones_take(g.player) : ee_ram_aside_take() && ee_ram_aside_swap(); }
bool memory_swap() { return room_zones() ? room_zones_swap() : ee_ram_aside_swap(); }
#endif
#if defined(__WIIU__)
// The GS's local memory: two exchanges a frame would be 40 ms here. While the menu is open the picture is its alone, no chain of the world's is read, so
// its textures stay in place until it closes or the world's code sends or reads a picture itself (room_menu_world_video: libgraph.cpp)
bool g_video_menu = false;
bool video_to(bool menu) {
    if (menu == g_video_menu) return true;
    game_thread::wait_draw();
    gs::memory_join();
    mrp_chain_memory_settle();
    if (!gs::local_memory().exchange_bytes(g.video)) return false;
    g_video_menu = menu;
    return true;
}
#endif
void finish() {
#if defined(__WIIU__)
    room_zones_drop();
#endif
#if defined(__WIIU__)
    video_to(false);
    g_video_menu = false;
#endif
    g.video = {};
    g.runs.clear();
    g.pads.clear();
    for (std::any& s : g.states) s.reset();
    g.open = false;
    g.player = 0;
    g.asked = g.waited = 0;
    g_vendor_private_open = false;
}
void sounds_send() {  // (its commands to the IOP now: a disc read among them lands in the menu's buffers)
    snd_release();
    for (int k = 0; k < 8 && snd_flush() != 0; ++k) {
    }
}
bool start() {
#if defined(__WIIU__)
    if (!memory_take()) {
#else
    if (!ee_ram_aside_take() || !ee_ram_aside_swap()) {
#endif
        std::printf("[menu] no memory for player %d's menu now\n", g.player);
        g.player = 0;
        return false;
    }
    g.video = gs::local_memory().snapshot();
#if defined(__WIIU__)
    g_video_menu = true;
#endif
    players_context_copy(g.player);
#if defined(__WIIU__)
    if (room_zones()) room_zones_begin(g.vendor());
#endif
    for (uint32_t i = 0; i < 30; ++i) sound_view().slots[i].state = 0;  // (the world's sounds are the world's)
    profile::menu_begin(true);
    if (g.vendor()) {
        sh(vendor::STREAM_BUSY, 0);  // (a read of the world's under way ends in the world's memory)
        g_vendor_private = true;
        vendor_screen_start_tr(g.screen == kVendorPda ? 0u : 1u);
        g_vendor_private = false;
        g_vendor_private_open = true;
    } else if (g.screen == kSessionSlots) {
        // Use the stock Options list's Save Game destination and the same
        // return-to-page route the game uses after a movie.
        const auto ms = OV(0x1b9cf0);
        const auto options = OV(0x1b4af8);
        uint32_t page = 0;
        for (uint32_t e = lwu(options + 0x34), i = 0; e && i < 24 && lh(e); e += 12, ++i)
            if (lh(e + 2) == 4) { page = lwu(e + 4); break; }
        menu_open(0);
        save_system::session_slot_summaries();
        sw(ms + 0xf0, page);
        sw(ms + 0xf4, 2);
        std::printf("[menu] personal Save Game page=%x player=%d\n", page, g.player);
    } else menu_open(g.screen);
    if (!g.vendor()) g.runs = runs_make();
    for (Run& r : g.runs) words_read(r.at, r.size, r.before);
    g.open = true;
    std::printf("[menu] player %d's own %s opened: the world goes on\n", g.player, g.vendor() ? (g.screen == kVendorPda ? "PDA" : "Vendor") : g.screen == kSessionSlots ? "slot choice" : g.screen == kShipMap ? "ship map" : g.screen == 0xa ? "map" : "pause menu");
    std::fflush(stdout);
    return true;
}
void pass(const std::vector<uint8_t>& pad) {
    sw(OV(0x0015f5d8), 0);
    sub_002a0858();
    sub_00201040();
    packet_call_151b60();
    packet_call_display();
    pad_read_packet(0x0013c940, pad.data(), 6);
    if (g.vendor()) {
        g_vendor_private = true;
        g_vendor_bought_hook = bought;
        menu_pointer::vendor_frame();
        vendor_buy_all_input();
        vendor_mode_update_tr(0);
        vendor_mode_draw_tr(0);
        g_vendor_bought_hook = nullptr;
        g_vendor_private = false;
    } else {
        menu_update();
        menu_draw_mode3();
    }
    sw(OV(0x0015f5c8), lwu(OV(0x0015f5c8)) + 1);
    sw(OV(0x0015f3f8), lwu(OV(0x0015f3f8)) + 1);
    sounds_send();
}
}  // namespace

bool room_menu_open(int player, int32_t screen) {
    if (player <= 0 || g.player != 0) return g.player != 0;
    g.player = player;
    g.screen = screen;
    g.pads.clear();
    return true;
}
bool room_menu_on() { return g.player != 0; }
bool room_menu_ready() { return g.player != 0 && !g.in && (g.open || !g.pads.empty()); }
bool room_menu_in() { return g.in || g.starting; }
bool room_vendor_in() { return g.in && g.vendor(); }
void room_vendor_answer(int player) {
    if (player == g.player && g.asked > 0) --g.asked;
}
bool room_menu_quit_taken() { return std::exchange(g.quit, false); }

void room_menu_drop(const char* why) {
    if (g.player == 0) return;
    std::printf("[menu] player %d's menu dropped: %s\n", g.player, why);
    std::fflush(stdout);
    finish();
}
void room_menu_pad(const uint8_t packet[6]) {
    if (g.player == 0) return;
    g.pads.emplace_back(packet, packet + 6);
    while (g.pads.size() > 4) g.pads.pop_front();
}

bool room_menu_frame() {
    if (g.player == 0 || g.in || (!g.open && g.pads.empty())) return false;
#if defined(__WIIU__)
    // (opened as the play starts, before its hero is placed, what it writes in the hero's block would stay in the first player's: out of step)
    if (!g.open && !players_context_ready(g.player)) return false;
#endif
    gs::memory_join();
#if defined(__WIIU__)
    // (as it opens alone, for the copy start() takes: from then on that memory is the menu's, and the uploads still to write stay so as in play - a
    // frame's written pixel by pixel here and at its end were 14 ms of the menu's every picture)
    if (!g.open) mrp_chain_memory_settle();
#endif
    Has has;
    if (g.vendor()) has = has_now(g.player);
    snd989_menu_commands(true);
    if (!g.open) {
        g.starting = true;
        const bool ok = start();
        g.starting = false;
        if (!ok) {
            snd989_menu_commands(false);
            return false;
        }
#if defined(__WIIU__)
    } else if (!memory_swap()) {
#else
    } else if (!ee_ram_aside_swap()) {
#endif
        snd989_menu_commands(false);
        room_menu_drop("its memory no longer fits the game's");
        return false;
    } else {
#if defined(__WIIU__)
        if (!video_to(true)) {
#else
        if (!gs::local_memory().exchange_bytes(g.video)) {
#endif
#if defined(__WIIU__)
            memory_swap();
#else
            ee_ram_aside_swap();
#endif
            snd989_menu_commands(false);
            room_menu_drop("the graphics memory changed size");
            return false;
        }
        states(true);
        profile::menu_begin(false);
    }
    g_menu_room = true;
    g.in = true;
    if (g.vendor()) has_put(has);
    while (!g.pads.empty() && lw(OV(0x0015f5c4)) == g.mode() && lw(OV(0x0015f570)) == 0) {
        pass(g.pads.front());
        g.pads.pop_front();
        if (g.screen == kSessionSlots && !save_system::choosing_slot()) break;
    }
    return true;
}
void room_menu_frame_end() {
    if (!g.in) return;
    profile::menu_end();
    const bool quit = lw(OV(0x0015f570)) != 0, over = quit || lw(OV(0x0015f5c4)) != g.mode() ||
        (g.screen == kSessionSlots && !save_system::choosing_slot());
    if (over) {
        g.quit = quit;
        if (g.screen == kShipMap) {
            const int to = lw(OV(0x00184414));
            const uint32_t mod = level_slots_list_take(), here = level_slots_current_key();
            if (!quit && lw(OV(0x001b9cf0) + 0xc) == 2 && (to != lw(0x15ed84) || mod != here) && to >= (mod != 0 ? 0 : 1) && to < 19) {
                const uint32_t id = (uint32_t(g.player) << 16) | uint32_t(to);
                if (mod == 0 && here == 0) net_play_room_action(kTripOffer, id, lwu(0x15ed84));
                else net_play_room_action(kTripLevelOffer, id, lwu(0x15ed84) | uint64_t(mod) << 32);
            }
        } else if (g.vendor()) {
            std::printf("[menu] player %d's Vendor closed\n", g.player);
            std::fflush(stdout);
        } else if (g.screen != kSessionSlots) changes_send();
    }
    sounds_send();
    states(false);
    g_menu_room = false;
    g.in = false;
    // Leave the latest world textures in place between frames, including
    // on a forced close or a repair while the player is still in the menu.
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    gs::memory_join();  // (its chain read where it lies: over before the world's bytes come back)
#else
    gs::memory_join();
#endif
#if !defined(__WIIU__)
    gs::local_memory().exchange_bytes(g.video);
#endif
#if defined(__WIIU__)
    memory_swap();
#else
    ee_ram_aside_swap();
#endif
    snd989_menu_commands(false);
    if (over) finish();
}
#if defined(__WIIU__)
bool room_menu_shown() { return g.open; }
bool room_menu_vendor() { return g.player != 0 && g.vendor(); }
void room_menu_world_video() {
    if (!g.in && !g.starting) video_to(false);
}
#endif

void room_menu_apply(uint32_t id, uint64_t value, unsigned long long game_frame) {
    const int player = static_cast<int>(value >> 32);
    const uint32_t v = static_cast<uint32_t>(value);
    bool known = false;  // (another machine's word: only where a menu writes)
    for (const Run& r : runs_make()) known = known || (id >= r.at && id <= r.at + r.size - 4 && (id & 3) == 0 && r.player == (player != 0));
    if (known) {
        const auto write = [&] {
            const InventoryEeWrite inv(id, 4);
            sw(id, v);
        };
        if (player != 0) players_run_as(player, write);
        else write();
    }
    std::printf("[free] game frame %llu: player %d's menu: %07x = %08x%s\n", game_frame, player, id, v, known ? "" : " (not a menu's: refused)");
    std::fflush(stdout);
}

}  // namespace rac1::mp
