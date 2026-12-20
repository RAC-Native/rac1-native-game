#include <game/net/room_menu.h>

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
#include <game/save/save_items.h>
#include <game/sound/sound_slots.h>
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
constexpr uint32_t kVolFx = 0x0015edf0u, kVolMusic = 0x0015edecu;     // Options > Sound
constexpr int kGroups = 6;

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
    std::vector<uint8_t> vram;
    std::vector<Run> runs;
    std::any states[std::size(kStates)];
    uint32_t world_volume[kGroups] = {};
    bool own_volume = false;  // (this machine's volumes differ from the session's: kept from menu to menu)
    uint32_t vol_fx = 0, vol_music = 0;
} g;

// what a menu may change of the game, in 4-byte words: its player's slots and quick select, and the options the save keeps.
// Not the rest the save keeps (the progress, the inventory), nor the language and the volumes, which stay each machine's
std::vector<Run> runs_make() {
    std::vector<Run> r = {{kRequests, 16, true, {}}, {0x00141ea0u, 0x20, true, {}}};
    // (mono / stereo, the session's; and Options > Camera's vertical and horizontal, 0x15eddc / 0x15ede0, its player's own
    // (players.cpp's swap list): a menu that set them Reversed had them put back when it closed, the menu running on memory
    // aside, and then they were everyone's: Daino, 19/12)
    r.push_back({0x0015ede8u, 4, false, {}});
    for (const uint32_t a : {0x0015eddcu, 0x0015ede0u})
        r.push_back({a, 4, true, {}});
    for (const save_items::Item& it : save_items::items(save_items::List::Game)) {
        // (the options' words of the save: 0x15ede0 .. 0x15ee20; 0x15ed88 the language, 0x15ee24 the time played)
        if (it.addr < 0x0015ede0u || it.addr + it.size > 0x0015ee20u || (it.addr & 3) != 0 || (it.size & 3) != 0) continue;
        if (it.addr == kVolFx || it.addr == kVolMusic || it.addr == 0x0015ede8u ||
            (it.addr < 0x0015ede4u && it.addr + it.size > 0x0015eddcu))  // (the camera's two: the player's, above)
            continue;
        r.push_back({it.addr, it.size, false, {}});
    }
    r.push_back({0x000f0000u, 0x200, false, {}});  // (the enhancements' settings: the session's, the same for every hero)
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
// the volumes of this machine: the mirror's groups as a part of the session's
void volumes_own() {
    for (int i = 0; i < kGroups; ++i) {
        const uint32_t own = static_cast<uint32_t>(static_cast<int32_t>(sound_view().group_volume[i]));
        if (g.world_volume[i] != 0) snd989_own_volume(static_cast<uint32_t>(i), static_cast<float>(own) / static_cast<float>(g.world_volume[i]));
    }
    const uint32_t fx = lwu(kVolFx), music = lwu(kVolMusic);
    if (fx != g.vol_fx || music != g.vol_music) g.own_volume = true;
    g.vol_fx = fx;
    g.vol_music = music;
}
void states(bool in) {
    for (size_t i = 0; i < std::size(kStates); ++i) kStates[i](in ? nullptr : &g.states[i], in ? &g.states[i] : nullptr);
}
void finish() {
    if (g.open) gs::local_memory().set_bytes(g.vram);
    g.vram.clear();
    g.vram.shrink_to_fit();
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
    gs::memory_join();
    if (!ee_ram_aside_take() || !ee_ram_aside_swap()) {
        std::printf("[menu] no memory for player %d's menu now\n", g.player);
        g.player = 0;
        return false;
    }
    g.vram = gs::local_memory().bytes();
    players_context_copy(g.player);
    for (uint32_t i = 0; i < 30; ++i) sound_view().slots[i].state = 0;  // (the world's sounds are the world's)
    for (int i = 0; i < kGroups; ++i) g.world_volume[i] = static_cast<uint32_t>(static_cast<int32_t>(sound_view().group_volume[i]));
    if (g.own_volume) {
        sw(kVolFx, g.vol_fx);
        sw(kVolMusic, g.vol_music);
    } else {
        g.vol_fx = lwu(kVolFx);
        g.vol_music = lwu(kVolMusic);
    }
    menu_open(g.screen);
    g.runs = runs_make();
    for (Run& r : g.runs) words_read(r.at, r.size, r.before);
    g.open = true;
    std::printf("[menu] player %d's own %s opened: the world goes on\n", g.player, g.screen == 0xa ? "map" : "pause menu");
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
        states(true);
    }
    g_menu_room = true;
    g.in = true;
    while (!g.pads.empty() && lw(OV(0x0015f5c4)) == 3 && lw(OV(0x0015f570)) == 0) {
        pass(g.pads.front());
        g.pads.pop_front();
    }
    return true;
}
void room_menu_frame_end() {
    if (!g.in) return;
    volumes_own();
    const bool quit = lw(OV(0x0015f570)) != 0, over = quit || lw(OV(0x0015f5c4)) != 3;
    if (over) {
        g.quit = quit;
        changes_send();
    }
    sounds_send();
    states(false);
    g_menu_room = false;
    g.in = false;
    ee_ram_aside_swap();
    snd989_menu_commands(false);
    if (over) finish();
}

void room_menu_apply(uint32_t id, uint64_t value, unsigned long long game_frame) {
    const int player = static_cast<int>(value >> 32);
    const uint32_t v = static_cast<uint32_t>(value);
    bool known = false;  // (another machine's word: only where a menu writes)
    for (const Run& r : runs_make()) known = known || (id >= r.at && id + 4 <= r.at + r.size && (id & 3) == 0 && r.player == (player != 0));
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
