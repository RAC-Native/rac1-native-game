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
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/pause_menu.h>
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
} g;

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
void finish() {
    g.video = {};
    g.runs.clear();
    g.pads.clear();
    for (std::any& s : g.states) s.reset();
    g.open = false;
    g.player = 0;
}
void sounds_send() {  // (its commands to the IOP now: a disc read among them lands in the menu's buffers)
    snd_release();
    for (int k = 0; k < 8 && snd_flush() != 0; ++k) {
    }
}
bool start() {
    if (!ee_ram_aside_take() || !ee_ram_aside_swap()) {
        std::printf("[menu] no memory for player %d's menu now\n", g.player);
        g.player = 0;
        return false;
    }
    g.video = gs::local_memory().snapshot();
    players_context_copy(g.player);
    for (uint32_t i = 0; i < 30; ++i) sound_view().slots[i].state = 0;  // (the world's sounds are the world's)
    profile::menu_begin(true);
    if (g.screen == kSessionSlots) {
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
    g.runs = runs_make();
    for (Run& r : g.runs) words_read(r.at, r.size, r.before);
    g.open = true;
    std::printf("[menu] player %d's own %s opened: the world goes on\n", g.player, g.screen == kSessionSlots ? "slot choice" : g.screen == kShipMap ? "ship map" : g.screen == 0xa ? "map" : "pause menu");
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
    menu_update();
    menu_draw_mode3();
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
    gs::memory_join();
    snd989_menu_commands(true);
    if (!g.open) {
        g.starting = true;
        const bool ok = start();
        g.starting = false;
        if (!ok) {
            snd989_menu_commands(false);
            return false;
        }
    } else if (!ee_ram_aside_swap()) {
        snd989_menu_commands(false);
        room_menu_drop("its memory no longer fits the game's");
        return false;
    } else {
        if (!gs::local_memory().exchange_bytes(g.video)) {
            ee_ram_aside_swap();
            snd989_menu_commands(false);
            room_menu_drop("the graphics memory changed size");
            return false;
        }
        states(true);
        profile::menu_begin(false);
    }
    g_menu_room = true;
    g.in = true;
    while (!g.pads.empty() && lw(OV(0x0015f5c4)) == 3 && lw(OV(0x0015f570)) == 0) {
        pass(g.pads.front());
        g.pads.pop_front();
        if (g.screen == kSessionSlots && !save_system::choosing_slot()) break;
    }
    return true;
}
void room_menu_frame_end() {
    if (!g.in) return;
    profile::menu_end();
    const bool quit = lw(OV(0x0015f570)) != 0, over = quit || lw(OV(0x0015f5c4)) != 3 ||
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
        } else if (g.screen != kSessionSlots) changes_send();
    }
    sounds_send();
    states(false);
    g_menu_room = false;
    g.in = false;
    // Leave the latest world textures in place between frames, including
    // on a forced close or a repair while the player is still in the menu.
    gs::memory_join();
    gs::local_memory().exchange_bytes(g.video);
    ee_ram_aside_swap();
    snd989_menu_commands(false);
    if (over) finish();
}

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
