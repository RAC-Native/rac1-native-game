// src/game/net/players.cpp - see players.h. Host code, no game function.
#include <game/enhance/mod_state.h>
#include <game/boot/front_end.h>
#include "players.h"
#include <game/enhance/session_fix.h>
#include "duel.h"
#include "race.h"
#include <rac/core/player_activity.h>
#include <rac/core/respawn.h>
#include <game/ovl/checkpoint_observer.h>
#include <game/ovl/checkpoint.h>
#include <game/collision/collision.h>
#include <game/ovl/variants_l10.h>
#include <rac/net/coop.h>
#include <game/hero/inventory.h>
#include <game/ovl/arrival.h>
#include <game/ovl/ammo_pickup.h>
#include <game/enhance/online_options.hpp>
#ifdef RAC1_NET_LOBBY
#include "profile.h"
#endif
#include "net_play.h"  // (net_play_active: menu_leave_hook)
#include "progress_map.h"  // (Shared mode's counters in the net state)
#include "wire_le.h"  // (the network's and the part's bytes in one order on every machine)

#if defined(__linux__) || defined(__APPLE__)
#include <dlfcn.h>
#include <execinfo.h>
#define RAC1_QUERY_BACKTRACE 1
#endif

#include <GLFW/glfw3.h>
#include <host/level_slots.h>
#include <host/pad_choose.h>  // (the engine's gamepad chooser, the host's: G3b's choices by GUID, docs/pad-choose.md)
#if __has_include(<rac/pad/pad_lights.h>)
#include <rac/pad/pad_lights.h>
#include <rac/pad/rumble.h>
#define RAC1_PAD_LIGHTS 1
#endif

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cmath>
#include <mutex>
#include <cstdio>
#include <cstdlib>
#include <any>
#include <cstring>
#include <filesystem>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(__linux__) && defined(__x86_64__)
#include <atomic>
#include <csignal>
#include <dlfcn.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
#define RAC1_APART_CHECK 1
#endif

#include <game/camera/cameras_state.h>
#include <game/collision/collide_common.h>
#include <runtime/iop/snd989_iop.h>
#include <runtime/iop/snd989_stream.h>  // (snd989_dialog_gain: F7 part 3)
#include <game/sound/sound_slots.h>
#include <game/sound/sound_state.h>
#include <game/collision/collision_state.h>
#include <game/enhance/advanced.h>
#include <game/hero/hero.h>
#include <game/hero/hero_state.h>
#include <game/hero/inventory_state.h>
#include <game/input/pad_build.h>
#include <game/lib/snd989.h>
#include <game/math/vecmath.h>
#include <game/render/render_view.h>
#include <runtime/ee/ee_thread.h>
#include <game/level/level_registry.h>
#include <game/camera/cameras.h>
#include <game/ovl/pause_menu.h>
#include <game/ovl/cutscene.h>
#include <game/ovl/level_change.h>
#include <game/ovl/frame_stages.h>
#include <game/ovl/ovl.h>
#include <game/ovl/shared_class832.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#if defined(__WIIU__)
#include <game/ovl/drawn_view.h>
#endif
#include <game/ovl/screen_fade.h>
#include <game/level/level_data.h>
#include <game/level/level_read.h>
#include <game/ovl/player_parts.h>
#if defined(__WIIU__)
#include <game/ovl/player_layers.h>
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
#include <game/ovl/player_whole.h>
#endif
#if defined(__WIIU__)
#include <game/ovl/particle_marks.h>
#endif
#if !defined(__WIIU__)
#include <game/bridge/guard.h>
#endif
#include <game/ovl/vendor_tr.h>
#include <game/ovl/veldin_mobys.h>  // (movie_play: the testing switch RAC1_MULTIHERO_MOVIE_AT)
#include <game/lib/movie_player.h>  // (a room's movie shown, 15.19)
#include <runtime/ipu/movie_hw.h>
#include <game/enhance/movie_subtitles.h>
#include <host/dualsense.h>
#include <host/host_input.h>
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_split.h>
rac1::host_input::HostState rac1_wiiu_second_pad();
#endif
#include <host/quick_rings.h>
#include <host/sound_listeners.h>
#include <formats/save_r1s.h>
#include <game/lib/libmc.h>
#include <game/save/save_items.h>
#include <game/save/save_system.h>
#include <runtime/ee/game_thread.h>
#include <runtime/kernel/ee_journal.h>
#include <runtime/level/host_layout.h>
#include <runtime/kernel/ee_memory.h>
#if defined(__WIIU__)
extern "C" {  // (ports/wiiu/game/wiiu_three.h)
void rac1_wiiu_in_three(void (*part)(void* with, int third), void* with);
void rac1_wiiu_aside(void (*part)(void* with, int third), void* with);
void rac1_wiiu_pieces(void (*piece)(void* with, int which, int core), void* with, int pieces);
void rac1_wiiu_aside_wait();
void rac1_wiiu_later(void (*work)(void* with), void* with);
bool rac1_wiiu_later_done();
void rac1_wiiu_later_wait();
}
#endif

namespace rac1 {
extern void (*g_jet_spawn_hook)(uint32_t m);                       // ovl_26_2a.cpp
extern void (*g_draw_callback_hook)(uint32_t arg, bool begin);  // render_passes.cpp
extern bool g_menu_room;        // pause_menu.cpp: the menu under way is a room's player's own (room_menu.h)
extern bool g_menu_other_step;  // pause_menu.cpp: a menu's update that is not the frame's (no sound frame of its own)
extern void (*g_menu_updated_hook)();                         // game_frame.cpp, these three
extern bool g_split_par_ok;
extern int (*g_split_menu_kind_hook)(int view);
extern bool (*g_split_menu_layer_hook)(int view, bool begin);
extern bool (*g_menu_guest_hook)();                                // pause_menu.cpp
extern void (*g_item_class_hook)(uint32_t dst, uint32_t cls);      // ovl_24_25.cpp
void advanced_menu_state(std::any* out, const std::any* in);        // advanced.cpp: what our pages keep outside the EE's memory
void controls_menu_state(std::any* out, const std::any* in);        // (controls.cpp, and so on), as controls_menu_state says
void graphics_menu_state(std::any* out, const std::any* in);
void mods_menu_state(std::any* out, const std::any* in);
void mp_menu_state(std::any* out, const std::any* in);
void level_slots_menu_state(std::any* out, const std::any* in);
void options_ui_menu_state(std::any* out, const std::any* in);  // (options_ui.cpp: the grid menus' state)
void advanced_options_swap(int slot);                              // advanced.cpp, as the next two
int advanced_options_in();
void advanced_options_forget();
void advanced_other_hero_frame();
void advanced_other_vibration();
void vibration_context(int player, bool one_inventory);             // vibration.cpp
uint32_t ovl_xlate_object(uint32_t a, uint32_t size);               // ovl_reloc.cpp
void class167_place(uint32_t m);                                   // veldin_shared_classes.cpp
}  // namespace rac1
namespace rac1::mp {

HostFramesHook g_host_frames = nullptr;

namespace {

// ---- the swap list v1 (docs/multi-hero.md section 9; each range from the M0 footprint run of 2026-12-10, b675011)
struct Range {
    uint32_t lo, size;
    bool overlay;  // an address of Veldin's overlay (translated to the level's), else a fixed address
    const char* what;
    uint8_t part = 0;  // the player part's section (docs/multi-hero.md M3: what a player brings and takes home), 0 none
    bool laid = true;  // laid for the drawing (fx_lay: the ranges the bone nodes and their keys may name)
};
// the level's look camera's counters (its data block's +0x20..+0x27: camera_look.cpp): no fixed address, found by translate()
constexpr uint32_t kLookData = 0;
constexpr uint32_t kOrxonEase = 0x001618a8u;
constexpr uint32_t kCamEffects = 0x00169040u, kCamEffectsSize = 0xd0u;  // (3 of 0x30 each, +0xc0 the count)
constexpr uint32_t kCamRecords = 0x00167150u;  // (the 48 camera records, 0xa0 each)
constexpr uint32_t kPad = 0x0013c940u, kPadSize = 0x350;  // pad 1 (pad_build.cpp: fields up to +0x348)
constexpr uint32_t kHero = 0x0013f350u, kHeroSize = 0x2310;
constexpr uint32_t kHeroPosX = kHero + 0x80;  // (hero.h: pos, +0x80)
constexpr uint32_t kMobySize = 0x100;
constexpr unsigned long long kPressByGame = 1ull << 63;  // (Player::presses: the frame is a game frame, P<n>_PRESS=g<n>:btn)
constexpr uint32_t kAnim = 0x00186d40u, kAnimSize = 0x0018ecc0u - kAnim;  // (the animation layers' keys and pool, as kList)
constexpr uint32_t kItemLoaded = 0x0016000cu, kItemBuffers = 0x00173e10u, kItemBufferSize = 0x18000u;
constexpr Range kList[] = {
    {kPad, kPadSize, false, "pad 1 (its state, history)"},
    {kHero, kHeroSize, false, "the hero block"},
    {0x0013d428u, 0x13d50c - 0x13d428, false, "inventory 1", 1},
    {0x0013dd70u, 0x13df34 - 0x13dd70, false, "inventory 2", 2},
    {0x0013e520u, 0x13e548 - 0x13e520, false, "inventory 3", 3},
    {0x00141ea0u, 0x141ec0 - 0x141ea0, false, "inventory 4", 4},
    {0x0015ed98u, 4, false, "player: the bolts", 5},                              // (sdk.md's table)
    {0x0015eda0u, 4, false, "player: the health's most (nanotech; hero init's)", 6},  // (hero_update.cpp: health from it)
    // (not 0x15f424 / 0x15f428, the counts of the frame's two lists of draw callbacks, though the hero's frame writes them:
    // with a count of its own, what a moby queued while an extra player was in place was never drawn, and that count never
    // emptied: the Tesla Claw's beam, the Swingshot's line, the level's glows near that player)
    {0x00166dc0u, 0x167020 - 0x166dc0, true, "cameras: the view and the fixed words"},
    // (the view block, render_view_setup's: the weapons take their direction from its first matrix (the first-person view,
    // the modern aim), so with one copy player 2's shots left along player 1's view (Daino, 13/12). Not the "camera"
    // ranges: a view's drawing computes its own. An extra player's is computed at the end of its frame)
    {0x00166c80u, 0x166dc0 - 0x166c80, true, "view block: the matrices", 0, false},
    {0x0016ccc0u, 0x40, true, "view block: the rows and the camera", 0, false},
    // (the 48 camera records whole, the active camera's work block and the previous one's copy, and the look camera's
    // counters: with one copy, a player holding L1 never got the first-person view (the other player's camera frame put
    // its frame count back to 0) and the other's camera was turned back each frame; the follow camera's record named the
    // wrong work block once the two players' active cameras differed)
    {kCamRecords, 48 * 0xa0, true, "camera: the records", 0, false},
    {0x00169110u, 2 * 0x280, true, "camera: the work blocks", 0, false},
    // (the effects drawn over the view, the modern aim's reticle among them: their count the last word group, 0x169100)
    {kCamEffects, kCamEffectsSize, true, "camera: the effects", 0, false},
    {kLookData, 8, true, "camera: the look camera's counters", 0, false},
    {0x00173e4cu, 0x8, true, "hero and camera: written each call"},
    {0x00173ec0u, 0x100, true, "camera: the active camera's record"},
    {0x00174708u, 0x48, true, "camera block 0"},
    {0x00174f08u, 0x48, true, "camera block 1"},
    {0x00175708u, 0x48, true, "camera block 2"},
    {0x00175f08u, 0x48, true, "camera block 3"},
    {0x00176708u, 0x48, true, "camera block 4"},
    {0x00176f08u, 0x48, true, "camera block 5"},
    {0x00177708u, 0x48, true, "camera block 6"},
    // (the hero's effect table, 31 entries of 0xb0 (hero_update.cpp's reset): its entries are the pose-override nodes linked
    // from the hero moby's +0x64; the whole table, or the two heroes' lists cross: M2's network run hung in a cyclic list)
    {0x0017a680u, 31 * 0xb0, true, "hero: the effect / pose-override table"},
    // (the animation layers: the 6-node pool 0x18eb40 (0x40 each) the hero's moby's +0x60 list takes its blend channels
    // from (ovl_24_25.cpp sub_0024f028), each node's keys at 0x186d40 + i * 0x1500; the hero block's +0xd00..+0xd10 name
    // its nodes. Only the hero takes them. Shared, the two heroes' lists crossed after a put-back (both owned the same
    // nodes; docs/multi-hero.md 35) and could take 2 x 5 of 6 nodes: each player its own pool)
    {0x00186d40u, 0x18ecc0 - 0x186d40, true, "hero: the animation layers' keys and their pool"},
    {0x00184220u, 0x80, true, "hero: written often"},
    // (0x196cc0..0x196e00 left out: sub_0024f698's 16-slot table of the mobys holding a captured pose (the owner's address)
    // and each slot's word at 0x196d00, the poses at 0x18ecc0 + slot * 0x800 not swapped. Every moby takes those slots,
    // the hero too: swapped with the hero's context, player 2 handed out slots player 1's table had given an enemy, and
    // the two captures shared a pose buffer: the peckbot crash of docs/multi-hero.md 39. Shared, as the poses are)
    {0x00196e00u, 0x196f28 - 0x196e00, true, "hero: written each call"},
    // (the item worn in each slot, just past the hero block, and the last item / wrench / pack words: shared, an item one
    // player took up became the other's too, with the wrong moby and animation layer for it)
    {0x00141660u, 0x10, false, "the worn items", 0, false},
    {0x0015ed8cu, 0xc, false, "the last item, the wrench and the pack", 0, false},
    // The local split layout. Online profile::swap installs all three camera values last.
    {0x0015eddcu, 8, false, "options: the camera's vertical and horizontal", 0, false},
    // (the class of the item in hand: the game keeps one at a time, loaded in turn in two buffers at *0x173e10
    // (item_class_load). Shared, a player's new item was loaded over the one in the other's hand, and its moby drawn with
    // another class's data: Daino's crash of 12/12 from the pause menu. Each player its own pair and its own two words)
    {kItemLoaded, 8, true, "item class: the one loaded and its buffer", 0, false},
    {kItemBuffers, 4, true, "item class: the buffers", 0, false},
    // (the HUD's elements and the quick select: each player its own, updated in its own frame (extra_heroes), so its wheel
    // reads its pad and gives its hero the item. Not the rest of 0x17e4d8..: the HUD's textures and allocator, shared)
    {0x0015f968u, 0xc, true, "hud: the weapon element", 0, false},
    {0x0015fa90u, 0x34, true, "hud: the quick select and the counters", 0, false},
    {0x0015f72cu, 4, true, "hud: the quick select's page", 0, false},
    {0x0015f784u, 4, true, "hud: the quick select's side", 0, false},
    {0x0017dac0u, 0x17e3a0 - 0x17dac0, true, "hud: the quick select's slots and the elements", 0, false},
    {0x0017e4d8u, 8, true, "hud: the requests' serial and the hold", 0, false},
    // (the Tesla Claw's beams: one set, begun again each frame by a claw that does not fire (tesla.cpp), so each player its
    // own; drawn with its owner's in place, draw_callback_hook)
    {0x00161590u, 0xf0, true, "effect: the Tesla Claw's words", 0, false},
    {0x001db5a0u, 0x1dbb60 - 0x1db5a0, true, "effect: the Tesla Claw's beams", 0, false},
    // (the Suck Cannon's cone, the same: its words, its 10 rings of 20 points, its 200 dust particles)
    {0x00161b40u, 0x48, true, "effect: the Suck Cannon's words", 0, false},
    {0x001e5f30u, 0x1e6ca0 - 0x1e5f30, true, "effect: the Suck Cannon's cone", 0, false},
    {0x001e4c80u, 200 * 0x18, true, "effect: the Suck Cannon's dust", 0, false},
    // (what a view is drawn with besides its camera: the Visibomb's screen, the fog, the background's colour and the draw
    // distances, changed while a Visibomb flies (visibomb_2b56d0) and by the fog's camera zones. Shared, one player's rocket
    // turned every view green, and a second one launched meanwhile kept the green as the fog to put back)
    // A held HUD prompt also gates the action (notably a teleporter).
    // Exchange its timer, camera ticket and text together.
    {0x0015f590u, 8, true, "camera: prompt countdown and holder", 0, false},
    {0x00161e04u, 8, true, "camera: prompt request and text ID", 0, false},
    {0x0017e530u, 0x50, true, "camera: prompt text", 0, false},
    {0x0017e508u, 4, true, "hud: gadget request", 0, false},
    {0x0016caf0u, 0x10, true, "camera: FOV and projection scale", 0, false},
    {0x0016cc10u, 0x30, true, "camera: projection ratios", 0, false},
    {0x0016cd00u, 0x40, true, "camera: projected view constants", 0, false},
    {0x0015f608u, 12, true, "camera: zone mode and last cell", 0, false},
    {0x00173d00u, 0x100, true, "camera: visible zones and neighbour union", 0, false},
    {0x0015f458u, 4, true, "camera: gadget fog mode", 0, false},
    {0x0015f30cu, 8, true, "camera's picture: the Visibomb's screen", 0, false},
    {0x0015f444u, 0x14, true, "camera's picture: the fog", 0, false},
    {0x00169ff8u, 4, true, "camera's picture: the sky's switch", 0, false},
    {0x00160f80u, 4, true, "camera's picture: a draw distance", 0, false},
    {0x00160fe0u, 4, true, "camera's picture: a draw distance", 0, false},
    {0x001604a4u, 4, true, "camera's picture: a draw distance", 0, false},
    {0x0015fff0u, 4, true, "camera's picture: a draw distance", 0, false},
    {0x0016017cu, 4, true, "camera's picture: a draw distance", 0, false},
    {0x00152078u, 4, false, "camera's picture: the background's colour", 0, false},
    {kOrxonEase, 4, true, "camera: Orxon pad transition", 0, false},
};
constexpr size_t kCount = sizeof kList / sizeof kList[0];
// The part a range belongs to (player_parts.h; 0: exchanged at every change) ...
constexpr uint32_t kCone = 0x001e5f30u, kDust = 0x001e4c80u, kConeDust = 0x10;
constexpr uint32_t kViewPlace = 0x40, kPadNow = 0x1a0, kPadNowEnd = 0x1c0;
constexpr uint32_t part_of(const Range& r) {
    switch (r.lo) {
    case kPad: return kPartPad;
    case 0x0013dd70u: return kPartAmmoCounts;
    case kAnim:
    case 0x0017a680u: return kPartPose;
    case kCamRecords:
    case 0x00169110u: return kPartCameras;
    case 0x00166dc0u:
    case kCamEffects: return kPartCameraWords;
    case 0x00166c80u:
    case 0x0016cc10u:
    case 0x00173d00u: return kPartView;
    case 0x00173ec0u:
    case 0x00174708u:
    case 0x00174f08u:
    case 0x00175708u:
    case 0x00175f08u:
    case 0x00176708u:
    case 0x00176f08u:
    case 0x00177708u: return kPartJoints;
    case 0x0015f968u:
    case 0x0015fa90u:
    case 0x0015f72cu:
    case 0x0015f784u:
    case 0x0017e530u:
    case 0x0017dac0u: return kPartHud;
    case 0x00161590u:
    case 0x00161b40u:
    case 0x001db5a0u:
    case kCone:
    case kDust: return kPartWeapons;
    default: return 0;
    }
}
// ... and which of its bytes are the part's, one or two runs of them. Not the part's: the 16 bytes the Suck Cannon's cone and dust share (the dust's
// last ones are the cone's first), which go round with every change, in kList's order; the pad's buttons now, and the view's place, angles and shake,
// which a moby's update reads
struct Runs {
    uint32_t a0, a1, b0, b1;  // [a0, a1) and [b0, b1)
};
constexpr Runs part_runs(const Range& r) {
    switch (r.lo) {
    case kPad: return {0, kPadNow, kPadNowEnd, r.size};
    case 0x00166dc0u: return {kViewPlace, r.size, r.size, r.size};
    case kCone: return {kConeDust, r.size, r.size, r.size};
    case kDust: return {0, r.size - kConeDust, r.size, r.size};
    default: return {0, r.size, r.size, r.size};
    }
}
// The pieces of the ranges each part has, after those that every change between two mobys exchanges, all in kList's order
struct Piece {
    uint16_t range, from, to;
};
struct Pieces {
    Piece piece[2 * kCount + 8]{};
    uint16_t first[kPlayerParts + 2]{};  // (every change's: from first[0] up to first[1]; part 1 << k's: from first[k + 1] up to first[k + 2])
};
constexpr Pieces pieces_made() {
    Pieces out;
    uint16_t n = 0;
    auto put = [&](size_t i, uint32_t from, uint32_t to) {
        if (from < to) out.piece[n++] = {static_cast<uint16_t>(i), static_cast<uint16_t>(from), static_cast<uint16_t>(to)};
    };
    for (size_t i = 0; i < kCount; ++i) {
#if defined(__WIIU__)
        if (kList[i].lo == kHero) continue;  // (left where it is: hero_point)
#endif
        const Runs r = part_runs(kList[i]);
        if (part_of(kList[i]) == 0) put(i, 0, kList[i].size);
        else put(i, 0, r.a0), put(i, r.a1, r.b0), put(i, r.b1, kList[i].size);
    }
    for (int k = 0; k < kPlayerParts; ++k) {
        out.first[k + 1] = n;
        for (size_t i = 0; i < kCount; ++i)
            if (part_of(kList[i]) == 1u << k) put(i, part_runs(kList[i]).a0, part_runs(kList[i]).a1), put(i, part_runs(kList[i]).b0, part_runs(kList[i]).b1);
    }
    out.first[kPlayerParts + 1] = n;
    return out;
}
constexpr Pieces kPieces = pieces_made();
static_assert(kDust + 200 * 0x18 == kCone + kConeDust);

enum class Source { kIdle, kMirror, kPad, kNet, kWalk, kKeyboard };
constexpr uint32_t kCamView = 0x00166dc0u;  // (the camera's place, the first words of the view range: moby_visible_queue)

// An extra player (players 2..kMaxPlayers, docs/multi-hero-n.md): its context, its moby and item copies, its pad's
// source and its counters. Player 1 is the game's own hero, in place in EE memory between the extra players' frames.
constexpr int kMaxPlayers = 4;
struct Player {
    int number = 2;               // the player's number (2..kMaxPlayers)
    Source source = Source::kIdle;
    int joystick = -1;            // kPad: the GLFW joystick (-1: the n-th gamepad present, n = number - 1)
    int reserved = -1;            // kPad: the joystick it read last (left out of player 1's pad; -1 none)
    bool chosen = false;          // kPad in the local split screen: its pad is the chooser's (pad_now), not the n-th present
    int pad_now = -1;             // (chosen) the joystick the chooser gives it this frame (-1 none)
    uint8_t packet[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
    std::vector<uint8_t> ctx[kCount];  // the player's bytes of each range (while another is in place)
#if defined(__WIIU__)
    int armed = 0;                // (his frames until the weapons' part is left behind again: FrameLeft)
#endif
    bool inventory_kept = false;  // the player part made (kept across levels)
    std::vector<uint8_t> part_in;  // the player part it starts from (a guest's, or RAC1_MULTIHERO_PLAYER_FILE's)
    std::string part_file;         // RAC1_MULTIHERO_PLAYER_FILE (player 2): read at the start, the part written back
    uint64_t loads = ~0ull;       // the level loads when it was placed (lvd::registry_loads)
    uint32_t moby = 0;            // its moby (0: none on this level)
    unsigned long long equip_at = 0;  // (testing)
    int32_t equip_item = 0;
    std::vector<std::pair<uint32_t, uint32_t>> copies;  // (player 1's item mobys and this player's copies: place)
    bool scene_seen = false;      // a scene (mode 2 / 6) since its last play frame (section 37)
    bool start_down = false;
    unsigned long long pad_frames = 0;  // its game frames since placed, every mode (the menu's too: RAC1_MULTIHERO_P<n>_START)      // its Start held in its last packet (the menus, multi-hero-n.md 12.19)
    // testing, RAC1_MULTIHERO_P<n>_START / _PRESS: (its frame since placed, the buttons held then: the packet's held word,
    // packet[0] the high byte)
    std::vector<std::pair<unsigned long long, uint16_t>> presses;
    unsigned long long press_logged = ~0ull;  // (the game frame of the last press line: one a frame)
    // the network (docs/multi-hero-n.md 11): its machine's records carry a presence bit; seen once, then absent: its
    // machine left (the host's zeros from the tick it chose, the same on every machine). Gone, its mobys are retired at
    // the next play frame and it is not placed again
    bool seen = false, gone = false;
    unsigned long long since_place = 0, logged_at = 0, counted_at = 0;  // (its gameplay frames since it was placed)
    unsigned long long unplaced_frames = 0;  // (game frames since a level load with it not placed yet)
    int32_t placed_level = -1;  // (the level of its last placing)
    // (its last put back beside another, by its gameplay frames since placed, the same on every machine: lost again soon after,
    // the spot 1.5 aside was over a drop, Orxon 22/12, put back and fallen every 150 frames; then the living one's own spot)
    unsigned long long put_back_at = ~0ull, p1_put_back_at = ~0ull;
    bool log_parts = true;      // (the parts lines after this placing: not after a restart of the same level)
    unsigned long long runs = 0, skipped = 0, placed = 0, refused = 0, scene_moves = 0;
    unsigned long long target_count = 0;  // (mobys updated with its context: the nearest player)
    bool placed_now() const { return moby != 0 && ctx[1].size() == kHeroSize; }
};

using SpawnPose = std::array<float, 4>; // x, y, z, yaw
using Trails = std::array<rac::RespawnTrail<SpawnPose>, kMaxPlayers>;

struct State {
    Trails trails{};
    int on = -1;  // -1 not read yet
    uint32_t at[kCount] = {};     // each range's EE address on this level (0: not translatable, left out)
    std::vector<Player> ex;       // the extra players (players 2..), in number order
    int hud_player = 1;            // whose HUD is drawn (RAC1_MULTIHERO_HUD, or the network's local player)
    int net_me = 0;                // over the network: this machine's player (players_net), 0 on one machine
    int menu_player = 0;           // the extra player whose Start opened the menu, which drives it (0: none; 12.19)
    int menu_wait = 0;             // frames left for the menu to open after that Start
    bool menu_open = false;        // the menu (game mode 3) seen open since
    int menu_frames = 0;           // frames the extra player's menu has been open (the host's take-over: players_pad)
    bool p1_start_was = false;     // player 1's Start held at the last frame (its packet: the record, the same everywhere)
    bool scene_objects = false;
    bool scene_play = false;       // Run world updates under scenes in Co-op and Shared.
    // after a scene every player stays where it was (Daino, 19/12: "ok le cutscene condivise, ma poi uno deve rimanere dov'è"):
    // nobody put beside the scene's hero (after_scene, vendor_end_check). RAC1_MULTIHERO_SCENE_GATHER=1 (testing, the same on
    // every machine: it changes the simulation) the old way. A player stuck after a scene has /respawn in the chat
    bool scene_gather = false;
    uint8_t p1_packet[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};  // player 1's own packet this frame (pad 1 may be another's)
    unsigned long long scene_frames = 0;  // F7: the hero frames run in scenes (all players), for the scene's end line
    uint32_t scene_world_from = 0;
    unsigned long long scene_from = 0;    // F7: the game frame the scene in play began (0 none)
    // F7 part 5 (docs/multiplayer-modes.md 15.17): a movie (game mode 1) in a room is its player's. All of these but the
    // counters are the simulation's (from the game mode, the contexts and the frame loop only: the same on every machine) and
    // travel in the players' net state (players_net_state, bits of the moment word)
    int movie_owner = 0;       // the player the movie in play belongs to (0: nobody's: everybody's, as before)
    bool movie_seen = false;   // game mode 1 seen since the movie began: its owner decided (0 or not)
    bool movie_ctx = false;    // (label only) the owner's context was put in place for the movie (vendor_end_check puts it back)
    int movie_origin = 0;      // the context in place when game mode 1 began (noted by the moby pass and the hero frames), 0 none
    int scene_now = 0;         // the player of the scene in play in the world (game mode 2, private_scene), 0 none
    int scene_last = 0;        // the player of the last scene in the world that ended
    uint32_t scene_age = 0xffff;  // game frames since it ended (saturating)
    unsigned long long movie_from = 0, movie_frames = 0, movie_hero_frames = 0;  // (log only: this machine's counts)
    int vendor_player = 0;         // the extra player whose context is in place for the Vendor or scene it started (0: none; 12.22, 12.24)
    bool moment_scene = false;     // that moment a scene (game mode 2 or 6), not the Vendor (5)
    bool moment_live = false;      // (F7: that scene played in the world, private_scene: nobody put beside its hero at its end)
    std::vector<int> split_list;   // the split views' players, view v's at v - 1 (empty: view v is player v; N6, 13.2)
    unsigned long long vendor_at = 0;  // testing: RAC1_MULTIHERO_VENDOR_AT=<n>, the PDA's Vendor opened at player 2's n-th frame
    bool vendor_at_on = false;
    bool hud_own = false;          // RAC1_MULTIHERO_HUD=own: over the network each machine its own player's HUD
    bool apart = false;            // the drawing kept apart from the simulation (the network's two heroes: section 23)
    bool apart_check = false;      // RAC1_MULTIHERO_DRAW_APART=check: who touches the pages put back, outside the game frame (section 25)
    int view = 1;                     // the player whose camera is drawn (RAC1_MULTIHERO_VIEW, or the network's local player)
    FrameStageHook next_hook = nullptr;  // (the stage hook set before this one: the footprint probe's, called on)
    unsigned long long views = 0;
    bool isolate = false;             // the drawing's writes the simulation reads put back after it (the network's two heroes)
    bool one_drawing = false;         // view 2 drawn instead of player 1's, not after it (the network's own view: section 18)
    std::vector<std::vector<uint8_t>> cam_kept;  // (one drawing: the camera ranges' bytes before the drawing, put back after)
    uint32_t seed_at = 0, seed = 0;   // (the random seed before the drawing)
    std::vector<uint8_t> mobys, pvars;  // (the moby records and the spawned pvars before the drawing)
    uint32_t mobys_at = 0, pvars_at = 0;
    uint64_t put_back_moby[kMobySize] = {}, put_back_pvars[0x80] = {};  // (bytes the drawing changed, put back, by offset)
    CollState coll_state{};           // (the collision's native state before the drawing)
    uint32_t parts_at = 0;            // (the particle pool, and each live particle's flags byte +1 before the drawing)
    std::vector<uint8_t> part_flags;
    uint64_t put_back_parts = 0;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> cuts;  // (the leak cuts' ranges before the drawing: kLeakCuts)
    uint64_t put_back_cuts[8] = {};   // (bytes the drawing changed in each, put back)
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> coll;  // (the collision's EE ranges before the drawing: coll_ranges)
    uint64_t put_back_coll[5] = {};   // (bytes the drawing changed in each of coll_ranges' ranges, put back)
    // M4 (docs/multi-hero.md 32): a death puts the dead hero back beside the living one, no level restart
    bool soft_death = true;           // RAC1_MULTIHERO_DEATH=level: the original's restart for player 1, player 2 stays down
    unsigned long long deaths[kMaxPlayers + 1] = {};  // (by player number: put back beside another)
    // synced mode's death countdown (docs/multiplayer-modes.md 8, S2): RAC1_MULTIHERO_COUNTDOWN=<game frames>, 0 (default)
    // today's put back at once
    unsigned long long countdown = 0;
    unsigned long long down_at[kMaxPlayers + 1] = {};  // (the game frame each player went down; 0 not down)
    uint8_t p1_flag = 0;                               // (player 1's respawn flag held back while it is down)
    bool all_down_told = false;
    bool restart_pending = false;
    struct P1Hold {
        bool on = false;
        uint32_t m0 = 0;
        std::vector<uint8_t> hero, anim, moby;
    } p1_hold;                     // (S2: player 1's hero as it lay when down, put back each frame of its countdown)
    bool down_hold = true;         // (RAC1_MULTIHERO_DOWN_HOLD, default on)  // (every player down: player 1's flag given back, waiting for the original's restart)
    // M4's nearest player (docs/multi-hero.md 36): RAC1_MULTIHERO_TARGET=nearest (default) | p1 (every moby with player 1)
    bool target_nearest = true;
    int upd_player = 1;                      // whose context is in place during the moby updates (a number)
    int parts_in[kPlayerParts] = {1, 1, 1, 1, 1, 1, 1, 1, 1};  // (whose player_parts.h parts are: the same outside the moby pass)
    unsigned long long parts_taken[kPlayerParts] = {};  // (times each was asked for while away)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    int hero_in = 1;                         // whose hero block is in the game's memory (player_parts.h: upd_player's outside the moby pass)
#endif
    int boarder = 0;                         // F4c: the player whose context was in place when the ship's boarding was asked
    bool board_was = false;                  //   (0x15f630 set during the moby pass; docs/multiplayer-modes.md 14.5)
    unsigned long long target_swaps = 0;     // (context changes in the pass)
    // docs/multi-hero-n.md 27: a moby whose update put a player's hero in the hold (state 0x72: a scripted scene in the
    // world) runs in that player's context until he is released. In the simulation's bytes and the net state (version 4)
    struct Hold {
        uint32_t moby = 0;
        int player = 0;
        unsigned long long since = 0;  // (the game frame it began: the line's length)
    };
    std::vector<Hold> holds;
    uint64_t holds_loads = 0;        // (the level load they belong to)
    rac::PlayerActivities<uint32_t, kMaxPlayers> activities;
    std::array<uint32_t, kMaxPlayers> outside_zone{};
    uint64_t activity_level = 0;
    uint32_t interaction = 0, fade_before = 0;
    int before_state = 0;
    uint32_t hold_prev = 0;          // (the moby whose update runs, 0 between passes) and the hero in place's state before it
    int32_t hold_pre = 0;
    std::vector<uint8_t> uid5_kept;  // (the scripted camera's moby's pvars +0x80..+0xa0 before a Vendor or scene another player opened)
    int told_lost = 0;                    // (deaths_check's line: which players were lost when last told)
    uint32_t respawn_want = 0;            // /respawn (chat_commands.h): players whose hero is flagged lost in the next frame in play (bit = number - 1)
    int32_t goto_level = -1;              // testing: RAC1_MULTIHERO_GOTO=<level>@<n>, the level change at player 2's n-th frame
    unsigned long long goto_at = 0;
    std::string goto_id;
    int32_t scene_at_id = -1;             // testing: RAC1_MULTIHERO_SCENE_AT=<scene>@<n>, cutscene_start at player 2's n-th frame
    unsigned long long scene_at = 0;
    int movie_at_n = -1;                  // testing: RAC1_MULTIHERO_MOVIE_AT=<movie>@<n>[:2], movie_play(<movie>) at player 2's n-th frame (:2 in its own frame)
    unsigned long long movie_at = 0;
    bool movie_at_p2 = false;
    // a room's movie shown (docs/multiplayer-modes.md 15.19): movie_play's movie in free mode's room does not start game mode 1:
    // the game goes on, its owner's hero waits (its packets idle, its Start skips), the object that asked for it waits
    // (g_moby_held), its owner's machine shows it whole, the others on the object. All but the host's part from the packets
    struct RoomMovie : rac::SceneClock {
        rac::PlayerFocus focus() const {
            return {rac::net::coop_player_id(owner), shared ? rac::Audience::everyone : rac::Audience::owner};
        }
        bool on = false;
        int owner = 0;
        bool shared = false;
        uint32_t continuation = 0;
        uint32_t moby = 0;       // the object that asked for it (0: the testing switch's, shown at the owner's hero)
        uint32_t sector = 0, size = 0, track = 0;
        int32_t n = -1;
        unsigned long long checked = ~0ull;
        // (the host's: this machine's picture of it)
        bool open = false;
        double fps = 0.0;
        uint64_t shown = 0;
        uint64_t audio_drop = 0;  // (who joined mid-movie: its sound's samples before now, let go as they come)
        std::vector<uint8_t> pic;
    } rm;
    uint32_t cur_moby = 0;       // the moby whose update runs (moby_update_hook), 0 between
    int movie_testing = 0;       // (the testing switch's movie_play: a room's movie with no object, this player's)
    bool scene_at_p2 = false;             // (`...@<n>:2`: started in player 2's own frame, its context in place: 12.24)
    unsigned long long parts_from = 0, parts_to = 0;  // RAC1_MULTIHERO_PARTS=<from>-<to>: the parts line every game frame of the range
    int kill_player = 0;              // testing: RAC1_MULTIHERO_KILL=<player>:<n>, that player lost at player 2's n-th frame
    unsigned long long kill_at = 0;   // (since it was placed; local runs: the count is this machine's)
    bool kill_die = false;            // (":die": the game's own death, its animation first; else only the respawn flag)
    unsigned long long game_frame = 0;  // (the last game frame players_frame saw: for the log lines)
} g;

// the extra player numbered `number` (2..), or null
Player* player(int number) {
    const int i = number - 2;
    return i >= 0 && i < static_cast<int>(g.ex.size()) ? &g.ex[static_cast<size_t>(i)] : nullptr;
}
Player* player_of(int number) { return player(number); }  // (for callers with a parameter named player)
// the extra players made up to player `last` (at least player 2), numbered in order
void players_up_to(int last) {
    last = std::max(2, std::min(last, kMaxPlayers));
    while (static_cast<int>(g.ex.size()) < last - 1) {
        g.ex.emplace_back();
        g.ex.back().number = static_cast<int>(g.ex.size()) + 1;
    }
}
// some extra player is placed on this level (has its moby)
bool any_placed() {
    for (const Player& p : g.ex)
        if (p.moby != 0) return true;
    return false;
}

// A level loaded since a player was placed: its moby and its items' went with the old level, and their addresses are other
// mobys' now. They are dropped at once, not at the next placing: that waits for play, and an arrival scene comes before it
// (the drawing's laid words were written over the new level's mobys there, and the first split view after Kerwan's drew
// the old level's player 2: a crash)
void drop_old_level() {
    const uint64_t loads = lvd::registry_loads();
    for (Player& p : g.ex)
        if (p.moby != 0 && p.loads != loads) {
            p.moby = 0;
            p.copies.clear();
        }
    if (g.activity_level != loads) {
        g.activities.clear();
        race::round = {};
        duel::level_loaded();
        g.trails = {};
        g.outside_zone.fill(0);
        g.activity_level = loads;
        g.interaction = 0;
    }
    if (!g.holds.empty() && g.holds_loads != loads) {  // (the holding mobys went with the old level)
        std::fprintf(stderr, "[multihero] game frame %llu: a level load: %zu hold(s) dropped\n", g.game_frame, g.holds.size());
        g.holds.clear();
        g.uid5_kept.clear();
    }
}

// The two heroes' own costs (docs/multi-hero.md 45), summed in ns and printed every 600 game frames as ms per frame:
// player 2's frame (extra_heroes: the swaps, its hero and camera, the deaths' check), the moby pass's context changes
// (moby_update_hook), the drawing's preparation and its undoing (the isolation, player 2's laid context, the parking,
// the own view's cameras), and the drawing itself between them
struct Costs {
    uint64_t p2 = 0, mobys = 0, pre = 0, post = 0, draw = 0, frames = 0, split_keep = 0;  // (split_keep: the split views' journal and put-back)
    std::chrono::steady_clock::time_point draw_from{};
} g_cost;
struct CostScope {
    uint64_t& into;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    explicit CostScope(uint64_t& i) : into(i) {}
    ~CostScope() {
        into += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    }
};

// the bytes of `n` at EE `a` exchanged with `buf` (through the accessors: the journals see the writes)
// (by the page: a pointer from the accessors for each piece within a 4 KB page, so a journal still saves the pages
// written, then memcpy. The byte-by-byte loops before cost about 4 accessor calls a byte, and the moby pass's context
// changes run this over some 85 KB each: docs/multi-hero.md 45)
// (`from`, `to`: those of its bytes alone)
#if defined(__WIIU__)
// the `n` bytes at `a` and at `b` (both on a word) exchanged where they are, a line a turn: a double's load and store move eight bytes as they are
[[gnu::always_inline]] inline void exchange_lines(uint8_t* a, uint8_t* b, size_t n) {
    typedef double Eight __attribute__((may_alias, aligned(4)));
    for (; n >= 32; n -= 32, a += 32, b += 32) {
        Eight *const p = reinterpret_cast<Eight*>(a), *const q = reinterpret_cast<Eight*>(b);
        const double p0 = p[0], q0 = q[0], p1 = p[1], q1 = q[1], p2 = p[2], q2 = q[2], p3 = p[3], q3 = q[3];
        p[0] = q0, q[0] = p0, p[1] = q1, q[1] = p1, p[2] = q2, q[2] = p2, p[3] = q3, q[3] = p3;
    }
    typedef uint32_t Word __attribute__((may_alias));
    for (; n >= 4; n -= 4, a += 4, b += 4) std::swap(*reinterpret_cast<Word*>(a), *reinterpret_cast<Word*>(b));
    for (; n != 0; --n, ++a, ++b) std::swap(*a, *b);
}
#endif
void exchange(uint32_t a, std::vector<uint8_t>& buf, size_t from = 0, size_t to = SIZE_MAX) {
#if !defined(__WIIU__)
    uint8_t tmp[0x1000];
#endif
    to = std::min(to, buf.size());
    for (size_t i = from; i < to;) {
        const uint32_t at = a + static_cast<uint32_t>(i);
        const size_t n = std::min<size_t>(to - i, 0x1000u - (at & 0xfffu));
        auto* p = static_cast<uint8_t*>(ee_ram_ptr_write(at, static_cast<uint32_t>(n)));
        if (p == nullptr) {  // (not plain RAM: the accessors byte by byte)
            for (size_t k = 0; k < n; ++k) {
                const uint8_t v = lbu(ee_host_byte(at + static_cast<uint32_t>(k)));  // (the buffer as the RAM's image: memcpy's layout)
                sb(ee_host_byte(at + static_cast<uint32_t>(k)), buf[i + k]);
                buf[i + k] = v;
            }
        } else {
#if defined(__WIIU__)
            exchange_lines(p, buf.data() + i, n);
#else
            std::memcpy(tmp, p, n);
            std::memcpy(p, buf.data() + i, n);
            std::memcpy(buf.data() + i, tmp, n);
#endif
        }
        i += n;
    }
}
void copy_in(uint32_t a, std::vector<uint8_t>& buf, uint32_t n) {
    buf.resize(n);
    for (size_t i = 0; i < n;) {
        const uint32_t at = a + static_cast<uint32_t>(i);
        const size_t k = std::min<size_t>(n - i, 0x1000u - (at & 0xfffu));
        const auto* p = static_cast<const uint8_t*>(ee_ram_ptr_read(at));
        if (p == nullptr) {
            for (size_t j = 0; j < k; ++j) buf[i + j] = lbu(ee_host_byte(at + static_cast<uint32_t>(j)));  // (memcpy's layout)
        } else {
            std::memcpy(buf.data() + i, p, k);
        }
        i += k;
    }
}
// `buf` written at EE `a` (the accessors' page pointers as exchange does: the journals see the writes)
void copy_out(uint32_t a, const std::vector<uint8_t>& buf) {
    for (size_t i = 0; i < buf.size();) {
        const uint32_t at = a + static_cast<uint32_t>(i);
        const size_t n = std::min<size_t>(buf.size() - i, 0x1000u - (at & 0xfffu));
        auto* p = static_cast<uint8_t*>(ee_ram_ptr_write(at, static_cast<uint32_t>(n)));
        if (p == nullptr) {
            for (size_t k = 0; k < n; ++k) sb(ee_host_byte(at + static_cast<uint32_t>(k)), buf[i + k]);  // (memcpy's layout)
        } else {
            std::memcpy(p, buf.data() + i, n);
        }
        i += n;
    }
}
void moby_exchange(uint32_t a, uint32_t b) {  // two moby records exchanged
#if defined(__WIIU__)
    exchange_lines(static_cast<uint8_t*>(ee_ram_ptr_write(a, kMobySize)), static_cast<uint8_t*>(ee_ram_ptr_write(b, kMobySize)), kMobySize);
#else
    for (uint32_t i = 0; i < kMobySize; i += 4) {
        const uint32_t x = lwu(a + i);
        sw(a + i, lwu(b + i));
        sw(b + i, x);
    }
#endif
}

// synced mode's one inventory (docs/multiplayer-modes.md 8, S1): RAC1_MULTIHERO_SHARED=1 leaves the inventory's
// ammo, owned and gold pieces (parts 1-3) and the bolts (part 5) out of the contexts, so every player uses the game's
// one copy: a pickup by anyone fills it, a weapon bought by anyone is everyone's. Each player keeps its own hero (the
// held weapon is in the hero block), health and quick-select ring (part 4). Over the network every machine must set
// it alike (the lobby's mode setting comes with the menus)
// (S3: also set by players_synced_rules, from the menus' Co-op: local, or the session's setting byte 4; the variable
// wins over it when set)
constexpr unsigned long long kSyncedCountdown = 600;  // (10 s at 60 frames: S3's default, as S2's runs)
bool g_synced_rules = false;  // (Co-op's rules on: players_synced_rules; players_weapon_holder, ammo_caps_update)
int g_items_shared = -1;  // -1 not read yet
bool items_shared() {
    if (g_items_shared < 0) {
        const char* v = std::getenv("RAC1_MULTIHERO_SHARED");
        g_items_shared = v != nullptr && std::atoi(v) != 0 ? 1 : 0;
        if (g_items_shared) std::fprintf(stderr, "[multihero] one inventory and bolts for every player (RAC1_MULTIHERO_SHARED)\n");
    }
    return g_items_shared != 0;
}
bool shared_part(uint8_t part) { return items_shared() && (part == 1 || part == 2 || part == 3 || part == 5); }

// each range's address on this level: a fixed one as it is, an overlay one translated (whole, or left out)
// (On another region's disc two were left out on every level or nearly, their last byte's translation another one: which item class is
// loaded and in which buffer, 0x16000c, and the Suck Cannon's cone. All the players then used the game's one copy. They are whole, the
// words the code names say: g_region_ranges, SessionFix::kRegionRanges)
bool g_region_ranges = true;
#if defined(__WIIU__)
// What a change between two mobys exchanges (kPieces' first run) laid out to be walked: some 130 changes a step with two Ratchets and 200 with three,
// 37 pieces each, most of them a word or two. The way to a piece, through its range and by a call, cost more than the piece
struct EachPiece {
    uint8_t* there;  // (in the game's memory: found with the level's addresses)
    uint16_t range, from, to;
};
EachPiece g_each[kPieces.first[1]];
size_t g_each_count = 0;
constexpr bool each_by_words() {
    for (size_t n = 0; n < kPieces.first[1]; ++n)
        if (const Piece& c = kPieces.piece[n]; ((kList[c.range].lo | c.from | c.to) & 3) != 0) return false;
    return true;
}
static_assert(kPieces.first[0] == 0 && each_by_words());
void each_made() {
    g_each_count = 0;
    for (size_t n = 0; n < kPieces.first[1]; ++n) {
        const Piece& c = kPieces.piece[n];
        if (const uint32_t at = g.at[c.range]; at != 0) g_each[g_each_count++] = {static_cast<uint8_t*>(ee_ram_ptr_write(at + c.from, c.to - c.from)), c.range, c.from, c.to};
    }
}
#endif
void translate() {
    const bool identity = ovl_reloc_identity();
    for (size_t i = 0; i < kCount; ++i) {
        const Range& r = kList[i];
        if (shared_part(r.part)) {  // (S1: the one copy, never exchanged)
            g.at[i] = 0;
            continue;
        }
        if (r.lo == kOrxonEase) {
            g.at[i] = on_orxon() ? L10_ADDR(0x001618a8) : 0;
            continue;
        }
        if (r.lo == kLookData) {
            g.at[i] = 0;
            for (int32_t c = 0; c < lvd::camera_count() && g.at[i] == 0; ++c)
                if (const uint32_t e = lvd::camera(c); lvd::camera_u16(e + 0xc) == 4)
                    if (const uint32_t d = lvd::camera_data_of(e); d != 0) g.at[i] = d + 0x20;
            continue;
        }
        if (!r.overlay || identity) {
            g.at[i] = r.lo;
            continue;
        }
        const uint32_t a = ovl_xlate_data(r.lo), b = ovl_xlate_data(r.lo + r.size - 1);
        g.at[i] = a != 0 && b == a + r.size - 1 ? a : g_region_ranges ? ovl_xlate_object(r.lo, r.size) : 0;
        if (g.at[i] == 0) std::fprintf(stderr, "[multihero] range 0x%08x (%s) not whole on this level: left out\n", r.lo, r.what);
    }
#if defined(__WIIU__)
    each_made();
#endif
}

// ---- the player part (docs/multi-hero.md M3): what a player brings into another's game and takes home ----
// A small file and message of its own, `R1PP` v1: the magic, u16 version, u16 section count, then per section u16 id,
// u32 size and the bytes. Sections: 1 .. 4 the inventory's four pieces, 5 the bolts, 6 the health's most. A reader skips
// the sections it does not know and keeps its own value for one it lacks; the save files are not touched.
constexpr char kPartMagic[4] = {'R', '1', 'P', 'P'};
constexpr uint16_t kPartVersion = 1;

// the part of the bytes `get(i)` gives for each range of the list with a part section
template <typename Get>
std::vector<uint8_t> part_make(Get get) {
    std::vector<uint8_t> out(kPartMagic, kPartMagic + 4);
    auto put = [&](const void* p, size_t n) { out.insert(out.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n); };
    uint16_t count = 0;
    for (size_t i = 0; i < kCount; ++i) count += kList[i].part != 0 ? 1 : 0;
    append_le(out, kPartVersion);
    append_le(out, count);
    for (size_t i = 0; i < kCount; ++i) {
        if (kList[i].part == 0) continue;
        const uint16_t id = kList[i].part;
        const uint32_t n = kList[i].size;
        append_le(out, id);
        append_le(out, n);
        const std::vector<uint8_t> b = get(i);  // (the PS2's bytes: a part is a file too, the same on every machine)
        put(b.data(), n);
    }
    return out;
}
// each known section of `part` handed to `set(i, bytes)`; false: not a part
template <typename Set>
bool part_read(const std::vector<uint8_t>& part, Set set, bool strict = false) {
    if (part.size() < 8 || std::memcmp(part.data(), kPartMagic, 4) != 0) return false;
    const auto count = get_le<uint16_t>(part.data() + 6);
    size_t at = 8;
    for (uint16_t s = 0; s < count; ++s) {
        if (at + 6 > part.size()) return !strict;
        const auto id = get_le<uint16_t>(part.data() + at);
        const auto n = get_le<uint32_t>(part.data() + at + 2);
        at += 6;
        if (n > part.size() - at) return false;
        for (size_t i = 0; i < kCount; ++i)
            if (kList[i].part == id && kList[i].size == n) set(i, part.data() + at);
        at += n;
    }
    return !strict || (at == part.size() && get_le<uint16_t>(part.data() + 4) == kPartVersion);
}
// this machine's own player's part (the bytes in place: player 1's, or a guest's own game before the state transfer)
std::vector<uint8_t> part_of_own() {
    return part_make([](size_t i) {
        std::vector<uint8_t> b(kList[i].size);
        for (uint32_t k = 0; k < kList[i].size; ++k) b[k] = lbu(kList[i].lo + k);
        return b;
    });
}
// (section 7, a joining machine's only: the level it was playing on already and its hero's place there, four floats as
// SpawnPose: arrive(). A build without it skips the section)
constexpr uint16_t kPartPlace = 7;
void part_place_add(std::vector<uint8_t>& part, int32_t level, const std::array<float, 4>& pose) {
    if (part.size() < 8) return;
    const uint16_t count = get_le<uint16_t>(part.data() + 6) + 1;
    put_le(part.data() + 6, count);
    append_le(part, kPartPlace);
    append_le(part, uint32_t{20});
    append_le(part, static_cast<uint32_t>(level));
    for (float f : pose) append_le(part, std::bit_cast<uint32_t>(f));
}
bool part_place(const std::vector<uint8_t>& part, int32_t level, std::array<float, 4>& pose) {
    if (part.size() < 8 || std::memcmp(part.data(), kPartMagic, 4) != 0) return false;
    size_t at = 8;
    for (uint16_t s = 0, count = get_le<uint16_t>(part.data() + 6); s < count && at + 6 <= part.size(); ++s) {
        const auto id = get_le<uint16_t>(part.data() + at);
        const auto n = get_le<uint32_t>(part.data() + at + 2);
        at += 6;
        if (n > part.size() - at) return false;
        if (id == kPartPlace && n == 20) {
            for (size_t i = 0; i < 4; ++i) pose[i] = std::bit_cast<float>(get_le<uint32_t>(part.data() + at + 4 + i * 4));
            return get_le<uint32_t>(part.data() + at) == static_cast<uint32_t>(level);
        }
        at += n;
    }
    return false;
}
// an extra player's part (its context)
std::vector<uint8_t> part_of(const Player& p) {
    return part_make([&p](size_t i) {
        std::vector<uint8_t> b = ee_words_wire_copy(p.ctx[i]);  // (the context: EE memory's words as this machine lays them)
        b.resize(kList[i].size);
        return b;
    });
}
void part_into_ctx(Player& p, const std::vector<uint8_t>& part) {
    part_read(part, [&p](size_t i, const uint8_t* b) {
        if (g.at[i] == 0 && !shared_part(kList[i].part)) {  // (a range this machine leaves out stays empty, whatever the sender had; S1's kept)
            p.ctx[i].clear();
            return;
        }
        p.ctx[i].assign(b, b + kList[i].size);
        ee_words_from_wire(p.ctx[i].data(), p.ctx[i].size());
    });
}
bool file_read(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return false;
    out.clear();
    uint8_t buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) out.insert(out.end(), buf, buf + n);
    std::fclose(f);
    return true;
}
bool file_write(const std::string& path, const std::vector<uint8_t>& data) {  // (through a temporary file renamed over it)
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (f == nullptr) return false;
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    if (std::fclose(f) != 0 || !ok) return false;
    std::remove(path.c_str());
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}
void part_save(const Player& p) {
    if (p.part_file.empty() || !p.inventory_kept) return;
    if (!file_write(p.part_file, part_of(p))) std::fprintf(stderr, "[multihero] cannot write %s\n", p.part_file.c_str());
}
void part_save_all() {
    for (const Player& p : g.ex) part_save(p);
}

// The hero block's words that name mobys the hero owns (hero.h): the seven slots' moby, second moby and glow moby
// (+0x1070 + k * 0x50: +0x20, +0x24, +0x2c), the five links, the Suck Cannon's ten.
std::vector<uint32_t> owned_word_offsets() {
    std::vector<uint32_t> o;
    for (uint32_t k = 0; k < 7; ++k)
        for (uint32_t f : {0x20u, 0x24u, 0x2cu}) o.push_back(0x1070 + k * 0x50 + f);
    for (uint32_t l : {0x964u, 0x994u, 0x15f0u, 0x1620u, 0x2080u}) o.push_back(l);
    for (uint32_t k = 0; k < 10; ++k) o.push_back(0x2050 + k * 4);
    return o;
}

bool is_moby(uint32_t a, uint32_t first, uint32_t end) {
    return a >= first && a < end && (a - first) % kMobySize == 0;
}

// The hero block's words that name its item mobys: the seven slots' moby, second moby and glow moby, and moby_2 (+0x1620).
// They change in play (an item taken in hand, put away, thrown), so whose an item is and which items a player has is read
// from them, never from the pairs made at the placing: after a change of weapon those named nothing any more, and a hero put
// back after a death kept the living one's own wrench (Daino, 13/12)
constexpr size_t kItemWords = 7 * 3 + 1;
#if defined(__WIIU__)
// (a table: they are read for every moby a pass updates, and the division below was a call of its own)
struct ItemWordAt {
    uint32_t at[kItemWords] = {};
    constexpr ItemWordAt() {
        constexpr uint32_t f[3] = {0x20u, 0x24u, 0x2cu};
        for (size_t i = 0; i < 21; ++i) at[i] = 0x1070u + static_cast<uint32_t>(i / 3) * 0x50u + f[i % 3];
        at[21] = 0x1620u;
    }
};
constexpr ItemWordAt kItemWordAt{};
[[gnu::always_inline]] constexpr uint32_t item_word(size_t i) { return kItemWordAt.at[i]; }
#else
constexpr uint32_t item_word(size_t i) {
    constexpr uint32_t f[3] = {0x20u, 0x24u, 0x2cu};
    return i < 21 ? 0x1070u + static_cast<uint32_t>(i / 3) * 0x50u + f[i % 3] : 0x1620u;
}
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
const uint8_t* slot_hero(const Player& p);  // (below: the hero block in p's context slot, wherever it is now)
#endif
bool ctx_item_named(const Player& p, uint32_t m) {  // (named by the hero block in p's context slot)
    if (m == 0 || p.ctx[1].size() != kHeroSize) return false;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    const uint8_t* const h = slot_hero(p);
#endif
    for (size_t i = 0; i < kItemWords; ++i) {
        uint32_t v;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        std::memcpy(&v, h + item_word(i), 4);
#else
        std::memcpy(&v, p.ctx[1].data() + item_word(i), 4);
#endif
        if (v == m) return true;
    }
    return false;
}
bool live_item(uint32_t m, uint32_t m0, uint32_t end) { return m != m0 && is_moby(m, m0, end) && lbu(m + 0x20) < 0xfd; }
std::vector<uint32_t> ctx_items(const Player& p) {  // (the live item mobys of the hero block in p's context slot, each once)
    std::vector<uint32_t> out;
    if (p.ctx[1].size() != kHeroSize) return out;
    const uint32_t m0 = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));
    for (size_t i = 0; i < kItemWords; ++i) {
        uint32_t v;
        std::memcpy(&v, p.ctx[1].data() + item_word(i), 4);
        if (v != p.moby && live_item(v, m0, end) && std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
    }
    return out;
}

// A moby changing animation in the middle of a blend keeps the pose it was in, in one of 16 buffers (0x18ecc0 + slot * 0x800)
// taken in its own address's name (sub_0024f698). A copied record names its source's buffer: it gets its own
void pose_own(uint32_t m) {
    if (lbu(m + 0x52) != 0xff) return;
    const uint32_t from = lbu(m + 0x50);
    const int32_t to = sub_0024f698(m);
    if (from >= 16 || to < 0 || static_cast<uint32_t>(to) == from) return;  // (none free: shared, as before)
    const uint32_t t = static_cast<uint32_t>(to), poses = OV(0x0018ecc0u), words = OV(0x00196d00u);
    for (uint32_t i = 0; i < 0x800; i += 4) sw(poses + t * 0x800 + i, lwu(poses + from * 0x800 + i));
    for (uint32_t i = 0; i < 0x10; i += 4) sw(words + t * 0x10 + i, lwu(words + from * 0x10 + i));
    sb(m + 0x50, t);
    sw(m + 0x68, poses + t * 0x800);
}
// the buffers of the two heroes' mobys, whose records are exchanged: each goes on with its own. Both hero frames run at moby
// 0's address: without it they had one buffer between them, and one player's change of animation put his pose in the other's
// blend (the torso bending by itself: Daino, 13/12)
void poses_exchange(uint32_t a, uint32_t b) {
    if (a == 0 || b == 0) return;
    const uint32_t table = OV(0x00196cc0u);
    for (uint32_t i = 0; i < 16; ++i) {
        const uint32_t m = lwu(table + i * 4);
        if (m == a) sw(table + i * 4, b);
        else if (m == b) sw(table + i * 4, a);
    }
}

// a free moby slot that no moby word of `reserved` names (moby_spawn takes the first free one; a free slot a hero still
// names is the one his own respawn of that item expects: M2's network run placed player 2 there, and player 1's slot 3
// then chained player 2's moby, a cycle): those are marked busy for the call (+0x20 below 0xfe) and given back
uint32_t spawn_avoiding(uint32_t cls, const std::vector<uint32_t>& reserved, uint32_t first, uint32_t end) {
    std::vector<std::pair<uint32_t, uint8_t>> marked;
    for (uint32_t a : reserved) {
        if (!is_moby(a, first, end)) continue;
        const uint8_t st = lbu(a + 0x20);
        if (st >= 0xfe) {
            marked.emplace_back(a, st);
            sb(a + 0x20, 0xfd);
        }
    }
    const uint32_t m = moby_spawn(cls);
    for (auto it = marked.rbegin(); it != marked.rend(); ++it) sb(it->first + 0x20, it->second);
    return m;
}

// `m` made a copy of moby `src`'s record, with its own pvars (a copy of `src`'s)
void moby_copy(uint32_t m, uint32_t src) {
    const uint32_t pv = lwu(m + 0x78), pv_src = lwu(src + 0x78);
    for (uint32_t i = 0; i < kMobySize; i += 4) sw(m + i, lwu(src + i));
    sw(m + 0x78, pv);
    if (pv != 0 && pv_src != 0)
        for (uint32_t i = 0; i < 0x80; i += 4) sw(pv + i, lwu(pv_src + i));
}

// The Thruster-Pack's jets (class 0xa7, two a pack: spawn_moby_a7) are named by no word of the hero: the player they are
// for is kept in their pvars' last word, unused by the class (none: player 1)
constexpr uint32_t kJetOwner = 0x4a450000u;
bool is_jet(uint32_t m) { return lh(m + 0xa6) == 0xa7 && lbu(m + 0x20) < 0xfe && lwu(m + 0x78) != 0; }
int jet_owner(uint32_t m) {
    const uint32_t v = lwu(lwu(m + 0x78) + 0x7c);
    return (v & 0xffff0000u) == kJetOwner ? static_cast<int>(v & 0xffffu) : 1;
}
void jet_own(uint32_t m, int number) { sw(lwu(m + 0x78) + 0x7c, number == 1 ? 0u : kJetOwner | static_cast<uint32_t>(number)); }

// an extra player placed on this level: its moby (a copy of moby 0 in a free slot, its own pvars), its context (player
// 1's bytes; the inventory only the first time), 1.5 units aside per player number; the mobys player 1's hero block names
// (its items in the slots, the links) copied too, so that the player owns its own (each copy's words and its hero block
// that name an original name its copy). The free slots that player 1's or another placed player's hero block names are
// avoided (each one's own respawn of that item expects it)
size_t range_of(uint32_t lo) {
    size_t i = 0;
    while (i < kCount && kList[i].lo != lo) ++i;
    return i;
}
// The record's item class loaded in its own buffers (`base`), after `mobys` (its item mobys) were copied from the ones of
// the player in place: the one drawn from that player's buffer gets the class in its own, each of its words that names a
// byte of the one moved to the same byte of the other. With none, nothing loaded: its next item is
void item_class_own(Player& p, uint32_t base, const std::vector<uint32_t>& mobys) {
    const size_t li = range_of(kItemLoaded), bi = range_of(kItemBuffers);
    if (g.at[li] == 0 || g.at[bi] == 0) return;
    const uint32_t loaded = lwu(g.at[li]), buffer = lwu(g.at[li] + 4), place = lwu(g.at[bi]);
    uint32_t own[2] = {0xffffffffu, 0};
    for (uint32_t m : mobys) {
        const uint32_t from = lwu(m + 0x24), cls = static_cast<uint32_t>(lh(m + 0xa6));
        if (from != place && from != place + kItemBufferSize) continue;
        const uint32_t ci = lbu(OV(0x00197bc0) + cls);
        const uint32_t entry = lwu(OV(0x00197300) + ci * 4), flags = lwu(OV(0x0019a280) + ci * 4);
        sw(g.at[li], 0xffffffffu);
        sw(g.at[bi], base);
        item_class_load(cls, 0);
        own[0] = lwu(g.at[li]);
        own[1] = 0;
        sw(OV(0x00197300) + ci * 4, entry);
        sw(OV(0x0019a280) + ci * 4, flags);
        for (uint32_t i = 0; i < kMobySize; i += 4)
            if (const uint32_t v = lwu(m + i); v - from < kItemBufferSize) sw(m + i, v - from + base);
        break;
    }
    sw(g.at[li], loaded);
    sw(g.at[li] + 4, buffer);
    sw(g.at[bi], place);
    p.ctx[li].resize(8);
    std::memcpy(p.ctx[li].data(), own, 8);
    p.ctx[bi].resize(4);
    std::memcpy(p.ctx[bi].data(), &base, 4);
}
// the word of `p`'s kept camera block naming the camera's marker moby (0x166ed4: camera_marker_update spawns one for the
// follow camera and retires it at a switch to another). One each: with player 1's copied, the first camera to switch
// retired the other's, and that one, at its own switch, retired whatever had been spawned in the slot since (player 1's
// Visibomb at its launch, after player 2's)
uint8_t* camera_marker_word(Player& p) {
    for (size_t i = 0; i < kCount; ++i)
        if (kList[i].lo == 0x00166dc0u && p.ctx[i].size() >= 0x118) return p.ctx[i].data() + (0x166ed4 - 0x166dc0);
    return nullptr;
}
bool place(Player& p) {
    const uint32_t m0 = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));
    if (m0 == 0) return false;
    auto offs = owned_word_offsets();
    // In Clank form these can be two references to the same playable moby.
    if (hero_view().form == 1 && hero_view().ridden_moby == hero_view().moby)
        offs.push_back(offsetof(Hero, ridden_moby));
    std::vector<uint32_t> reserved;
    for (uint32_t o : offs) reserved.push_back(lwu(kHero + o));
    for (const Player& q : g.ex) {
        if (&q == &p || !q.placed_now()) continue;
        for (uint32_t o : offs) {
            uint32_t v;
            std::memcpy(&v, q.ctx[1].data() + o, 4);
            reserved.push_back(v);
        }
    }
    const uint32_t m = spawn_avoiding(0, reserved, m0, end);
    if (m == 0) {
        ++p.refused;
        return false;
    }
    moby_copy(m, m0);
    pose_own(m);
    p.moby = m;
    reserved.push_back(m);
    translate();
    for (size_t i = 0; i < kCount; ++i) {
        // (the player part: kept across levels once made; the first time from the given part, else player 1's copy)
        if (kList[i].part != 0 && p.inventory_kept) continue;
        if (g.at[i] == 0) {
            p.ctx[i].clear();
            continue;
        }
        copy_in(g.at[i], p.ctx[i], kList[i].size);
    }
    if (!p.inventory_kept && !p.part_in.empty()) part_into_ctx(p, p.part_in);
    p.inventory_kept = true;
    if (uint8_t* w = camera_marker_word(p)) std::memset(w, 0, 4);  // (none yet: its camera spawns its own)
    auto& ease = p.ctx[range_of(kOrxonEase)];
    std::fill(ease.begin(), ease.end(), 0);  // joining during someone else's transition
    // player 2's own items: each live moby the hero block names (not moby 0: the exchange gives player 2 its place there)
    std::vector<std::pair<uint32_t, uint32_t>> copies;  // (original, copy)
    for (uint32_t o : offs) {
        const uint32_t a = lwu(kHero + o);
        if (a == m0 || !is_moby(a, m0, end) || lbu(a + 0x20) >= 0xfe) continue;
        bool seen = false;
        for (const auto& c : copies) seen = seen || c.first == a;
        if (seen) continue;
        const uint32_t c = spawn_avoiding(lh(a + 0xa6), reserved, m0, end);
        if (c == 0) {
            ++p.refused;
            continue;
        }
        moby_copy(c, a);
        pose_own(c);
        reserved.push_back(c);
        copies.emplace_back(a, c);
    }
    auto remap = [&](uint32_t v) {
        for (const auto& c : copies)
            if (c.first == v) return c.second;
        return v;
    };
    p.copies = copies;
    // (the Thruster-Pack's jets: player 1's, copied for this player's pack)
    size_t jets = 0;
    for (uint32_t a = m0; a < end && jets < 2; a += kMobySize) {
        if (!is_jet(a) || jet_owner(a) != 1) continue;
        const uint32_t c = spawn_avoiding(0xa7, reserved, m0, end);
        if (c == 0) break;
        moby_copy(c, a);
        jet_own(c, p.number);
        reserved.push_back(c);
        ++jets;
    }
    // (the slots the player took: a crash in another moby's update can be checked against them)
    std::fprintf(stderr, "[multihero] game frame %llu: player %d placed: moby 0x%08x, item copies", g.game_frame, p.number, m);
    for (const auto& c : copies) std::fprintf(stderr, " 0x%08x (of 0x%08x, class %d)", c.second, c.first, lh(c.first + 0xa6));
    std::fprintf(stderr, "\n");
    for (const auto& c : copies)  // (a copy's words naming an original: its copy)
        for (uint32_t i = 0; i < kMobySize; i += 4) {
            const uint32_t v = lwu(c.second + i);
            if (const uint32_t r = remap(v); r != v) sw(c.second + i, r);
        }
    for (uint32_t o : offs) {  // (the player's hero block names its copies)
        uint32_t v;
        std::memcpy(&v, p.ctx[1].data() + o, 4);
        v = remap(v);
        std::memcpy(p.ctx[1].data() + o, &v, 4);
    }
    std::vector<uint32_t> items;
    for (const auto& c : copies) items.push_back(c.second);
    item_class_own(p, host_layout::MULTIHERO_ITEMS + static_cast<uint32_t>(p.number - 2) * host_layout::MULTIHERO_ITEMS_SIZE, items);
    // 1.5 units aside on x per player number (player 2: 1.5): in the context's hero block (its pos), the moby follows at
    // its first update
    float x;
    std::memcpy(&x, p.ctx[1].data() + (kHeroPosX - kHero), 4);
    x += 1.5f * static_cast<float>(p.number - 1);
    std::memcpy(p.ctx[1].data() + (kHeroPosX - kHero), &x, 4);
    ++p.placed;
    p.since_place = 0;
    p.put_back_at = p.p1_put_back_at = ~0ull;
    advanced_hero_reset(p.number);  // (its controls' host state from nothing, as player 1's at a start: 13.3)
    p.pad_frames = 0;
    // (the parts lines after a placing: the first, and each on another level; not after a restart of the same level, S2's
    // runs: docs/multiplayer-modes.md 11)
    const int32_t level = lw(0x0015ed84);
    p.log_parts = p.placed == 1 || level != p.placed_level;
    p.placed_level = level;
    // (a placing after the first on a level follows a level load: a level change, or player 1's death, whose restart is a
    // level setup: overlay_frame_end)
    std::fprintf(stderr, "[multihero] game frame %llu: player %d placed: moby 0x%08x (moby 0 0x%08x), %zu items copied, level %d, "
                         "level loads %llu\n",
                 g.game_frame, p.number, m, m0, copies.size(), lw(0x0015ed84), static_cast<unsigned long long>(p.loads));
    return true;
}

// The gamepads as GLFW has them. GLFW is the main thread's: a game frame on the game thread (beside the drawing) reads them as they
// were just before it started (players_pads_presample)
struct PadsTaken {
    bool is[GLFW_JOYSTICK_LAST + 1] = {}, got[GLFW_JOYSTICK_LAST + 1] = {};
    GLFWgamepadstate state[GLFW_JOYSTICK_LAST + 1] = {};
    std::string guid[GLFW_JOYSTICK_LAST + 1], name[GLFW_JOYSTICK_LAST + 1];
} g_pads_taken;
bool pad_is(int j) { return rac1::game_thread::on_game_thread() ? j >= 0 && j <= GLFW_JOYSTICK_LAST && g_pads_taken.is[j] : glfwJoystickIsGamepad(j) == GLFW_TRUE; }
bool pad_state(int j, GLFWgamepadstate* s) {
    if (!rac1::game_thread::on_game_thread()) {
        if (glfwGetGamepadState(j, s) != GLFW_TRUE) return false;
        rac1::dualsense::read_over(j, *s);
        return true;
    }
    if (j < 0 || j > GLFW_JOYSTICK_LAST || !g_pads_taken.got[j]) return false;
    *s = g_pads_taken.state[j];
    return true;
}
const char* pad_text(int j, bool guid) {
    if (!rac1::game_thread::on_game_thread()) return guid ? glfwGetJoystickGUID(j) : glfwGetGamepadName(j);
    if (j < 0 || j > GLFW_JOYSTICK_LAST) return nullptr;
    const std::string& t = guid ? g_pads_taken.guid[j] : g_pads_taken.name[j];
    return t.empty() ? nullptr : t.c_str();
}

// this machine's other local players over the network (docs/multi-hero-n.md 13, N6): local index i (1..3) as a Player
// numbered i + 1 for its source (RAC1_MULTIHERO_L<i+1>: idle, mirror, walk, pad[:<n>]; by default pad, the (i+1)-th
// gamepad present), read only for its record
std::vector<Player> g_locals;
// G3b (docs/multiplayer-menus.md): each local player's device, chosen from the page (main thread) and taken at the
// next packet's reading (game thread): 0 none asked, 1 the n-th gamepad present (the default), 2 the keyboard and
// mouse, 3 + j GLFW joystick j. g_device_shown: what each player has now, for the page
std::atomic<int> g_device_want[kMaxPlayers + 1] = {};
std::atomic<int> g_device_shown[kMaxPlayers + 1] = {};
int g_lead = 0;         // player 1's device in the local game (2 the keyboard and mouse, 3 + j joystick j; 0 no local game)
int g_lead_chosen = 0;  // (the device that chose Local in the menu, until the game is in play)
std::atomic<int> g_device_listen{0};  // a player (1..) taking the next device pressed
int g_listen_frames = 0;
bool g_keys_were = true;
uint32_t g_pads_were = ~0u;
int g_lit[GLFW_JOYSTICK_LAST + 1] = {};  // the player each joystick shows (0 none)
void pads_reserved_update() {
    uint32_t mask = 0;
    int keyboard = 0;  // (the player who has it)
    int lit[GLFW_JOYSTICK_LAST + 1] = {};
    for (const std::vector<Player>* list : {&g.ex, &g_locals})
        for (const Player& q : *list) {
            if (q.source == Source::kPad && q.reserved >= 0) {
                mask |= 1u << q.reserved;
                if (q.reserved <= GLFW_JOYSTICK_LAST) lit[q.reserved] = q.number;
            }
            if (q.source == Source::kKeyboard) keyboard = q.number;
        }
    host_input::g_pads_reserved = mask;
    host_input::g_keyboard_reserved = keyboard != 0;
    host_input::g_keyboard_player = keyboard;
    // the players' pads lit in their colours (only in the local split screen; a pad let go given back)
    if (rac1::g_split_views < 2) std::fill(std::begin(lit), std::end(lit), 0);
    for (int j = 0; j <= GLFW_JOYSTICK_LAST; ++j) {
        if (lit[j] == g_lit[j]) continue;
        g_lit[j] = lit[j];
#if RAC1_PAD_LIGHTS && !defined(RAC_RUMBLE_PADS)  // (with it the host's rumble lights them: one writer a pad)
        const char* guid = pad_text(j, true);
        if (guid == nullptr) continue;
        int nth = 0;  // (the n-th present with that GUID, as the engine's device_open counts)
        for (int k = 0; k < j; ++k) {
            const char* o = pad_text(k, true);
            if (o != nullptr && std::strcmp(o, guid) == 0) ++nth;
        }
        rac::pad_lights::set(guid, nth, lit[j]);
#endif
    }
}
int device_code(const Player& p) {
    if (p.source == Source::kKeyboard) return 2;
    if (p.source == Source::kPad) return p.joystick >= 0 ? 3 + p.joystick : 1;
    return 0;
}
// (game thread, before the packets) a device asked from the page, or the next one pressed for a listening player
// the gamepads present, in joystick order
std::vector<int> pads_present() {
    std::vector<int> v;
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j)
        if (pad_is(j)) v.push_back(j);
    return v;
}
// the local players' devices at the game's start: player 1's `lead` (0 unknown: a gamepad when there is one for each
// player, else the keyboard), then players 2..n (1: none free, the first connected later)
std::vector<int> devices_deal(int players, int lead, const std::vector<int>& pads) {
    if (lead < 2 || (lead >= 3 && std::find(pads.begin(), pads.end(), lead - 3) == pads.end()))
        lead = static_cast<int>(pads.size()) >= players ? 3 + pads[0] : 2;
    std::vector<int> out{lead};
    for (int j : pads)
        if (static_cast<int>(out.size()) < players && 3 + j != lead) out.push_back(3 + j);
    if (static_cast<int>(out.size()) < players && lead >= 3) out.push_back(2);
    while (static_cast<int>(out.size()) < players) out.push_back(1);
    return out;
}
// (2026-12-15) G3b's device codes kept on the engine's chooser too (rac-engine docs/pad-choose.md): a player's gamepad is
// remembered by its GUID and its place among pads of that model, so it stays the player's when unplugged and plugged back
// (in any slot) and is saved in pads.txt with the Controls page's Controller row, which is the same choice. Code 1 is the
// chooser's Auto (the next free pad, kept), 2 (the keyboard) its None, 3 + j the pad in joystick j. Player 1: 2 is Auto
// (player 1 keeps every pad nobody has), 3 + j that pad.
void choice_sync(int player, int code) {
#if RAC1_PAD_CHOOSE
    host_input::with_chooser([&](rac::pad::Chooser& c) {
        rac::pad::Choice ch;
        if (code == 2) ch.kind = player == 1 ? rac::pad::Choice::Kind::kAuto : rac::pad::Choice::Kind::kNone;
        if (code >= 3) {
            bool found = false;
            for (const rac::pad::Entry& e : c.list())
                if (e.handle == code - 3) {
                    ch.kind = rac::pad::Choice::Kind::kPad;
                    ch.guid = e.guid;
                    ch.nth = e.nth;
                    ch.name = e.name;
                    found = true;
                }
            if (!found) return;  // (not a pad the chooser knows yet: left as it is)
        }
        c.set_choice(player, ch);
    });
#else
    (void)player;
    (void)code;
#endif
}
void device_give(Player& p, int code) {
    p.source = code == 2 ? Source::kKeyboard : Source::kPad;
    p.joystick = code >= 3 ? code - 3 : -1;
    p.reserved = -1;
    choice_sync(p.number, code);
}
std::string device_words(int code) {
    if (code == 2) return "the keyboard and mouse";
    if (code < 3) return "the next gamepad connected";
    const char* name = pad_text(code - 3, false);
    return "joystick " + std::to_string(code - 3) + " (" + (name != nullptr ? name : "?") + ")";
}
void devices_step() {
    if (g_device_listen.load() >= 1) {
        // a press newly made: a key or mouse button, or a gamepad's button (not those held when listening began)
        const bool keys = host_input::g_keys_any;
        uint32_t pads = 0;
        for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j) {
            GLFWgamepadstate st;
            if (!pad_is(j) || !pad_state(j, &st)) continue;
            for (int b = 0; b < 15; ++b)
                if (st.buttons[b] == GLFW_PRESS) pads |= 1u << j;
        }
        int code = 0;
        if (g_listen_frames > 0) {
            if (keys && !g_keys_were) code = 2;
            for (int j = 0; j <= GLFW_JOYSTICK_LAST && code == 0; ++j)
                if ((pads >> j & 1u) && !(g_pads_were >> j & 1u)) code = 3 + j;
        }
        g_keys_were = keys;
        g_pads_were = pads;
        const int who = g_device_listen.load();
        if (code != 0) {
            g_device_want[who].store(code);
            g_device_listen.store(0);
        } else if (++g_listen_frames > 600) {  // (10 s: given up)
            std::fprintf(stderr, "[multihero] player %d: no device pressed in 10 s\n", who);
            g_device_listen.store(0);
        }
        if (g_device_listen.load() == 0) g_listen_frames = 0;
    }
    if (const int want = g_device_want[1].exchange(0); want >= 2 && g_lead != 0 && want != g_lead) {
        for (Player& q : g.ex)  // (another player's: that player takes player 1's old)
            if (device_code(q) == want) device_give(q, g_lead);
        g_lead = want;
        choice_sync(1, want);
        std::fprintf(stderr, "[multihero] player 1's device: %s\n", device_words(want).c_str());
        pads_reserved_update();
    }
    for (Player& p : g.ex) {
        int want = g_device_want[p.number].exchange(0);
        if (want == 0 && g_lead != 0 && p.source == Source::kPad && p.joystick < 0 && !RAC1_PAD_CHOOSE) {  // (none yet: a gamepad nobody has; with the chooser its Auto deals it)
            for (int j : pads_present()) {
                bool had = g_lead == 3 + j;
                for (const Player& q : g.ex) had = had || device_code(q) == 3 + j;
                if (!had) {
                    want = 3 + j;
                    break;
                }
            }
        }
        if (want == 0) continue;
        // a device another player had: that player takes this one's old (a swap; player 1 too, and keeps the rest)
        if (want >= 2 && want == g_lead) {
            g_lead = device_code(p) >= 2 ? device_code(p) : 2;
            choice_sync(1, g_lead);
        }
        const int old = device_code(p);
        if (want >= 2)
            for (Player& q : g.ex)
                if (&q != &p && device_code(q) == want) device_give(q, old >= 1 ? old : 1);
        device_give(p, want);
        std::fprintf(stderr, "[multihero] player %d's device: %s\n", p.number, device_words(want).c_str());
        pads_reserved_update();
    }
#if RAC1_PAD_CHOOSE
    // each extra player's pad this frame, as the chooser deals it (its players: the local split screen's)
    const int local = players_local_count();
    host_input::with_chooser([&](rac::pad::Chooser& c) {
        c.set_players(std::max(1, local));
        for (Player& p : g.ex) {
            p.chosen = local >= 2 && p.source == Source::kPad;
            if (!p.chosen) continue;
            p.pad_now = c.lead(p.number);
            const rac::pad::Choice ch = c.choice(p.number);
            if (ch.kind == rac::pad::Choice::Kind::kPad && p.pad_now >= 0) p.joystick = p.pad_now;  // (its slot now, for the page)
        }
    });
#endif
    g_device_shown[1].store(g_lead);
    for (const Player& p : g.ex) g_device_shown[p.number].store(device_code(p));
}
// (testing) RAC1_MULTIHERO_P<n>_PAD=<f>+<n>:<input>[;...]: player n's gamepad holding an input (controls.txt's names, pad:a,
// pad:-lefty, ...) for n game frames from f, read through that player's controls as a real one's
void sim_pad(int player, host_input::HostState& st) {
    struct Hold {
        unsigned long long from = 0, frames = 0;
        host_input::HostInput in;
    };
    static std::vector<Hold> holds[kMaxPlayers + 1];
    static bool read[kMaxPlayers + 1] = {};
    if (player < 2 || player > kMaxPlayers) return;
    if (!read[player]) {
        read[player] = true;
        const char* e = std::getenv(("RAC1_MULTIHERO_P" + std::to_string(player) + "_PAD").c_str());
        std::stringstream all(e != nullptr ? e : "");
        for (std::string item; std::getline(all, item, ';');) {
            Hold h;
            int used = 0;
            if (std::sscanf(item.c_str(), "%llu+%llu:%n", &h.from, &h.frames, &used) == 2 && used > 0 &&
                host_input::input_from_string(std::string_view(item).substr(static_cast<size_t>(used)), h.in))
                holds[player].push_back(h);
            else std::fprintf(stderr, "[multihero] RAC1_MULTIHERO_P%d_PAD: '%s' not read\n", player, item.c_str());
        }
    }
    if (holds[player].empty()) return;
    st.pad_present = true;
    for (const Hold& h : holds[player]) {
        if (g.game_frame < h.from || g.game_frame >= h.from + h.frames) continue;
        if (h.in.kind == host_input::InputKind::kPadButton) st.pad_buttons[static_cast<size_t>(h.in.code)] = true;
        if (h.in.kind == host_input::InputKind::kPadAxis) st.pad_axes[static_cast<size_t>(h.in.code)] = static_cast<float>(h.in.sign);
    }
}
void room_movie_input(int number, uint8_t packet[6]);  // (15.19, below)
void read_packet(Player& p) {
    switch (p.source) {
        case Source::kIdle: {  // (each frame: the scripted presses below are laid on it, and stayed held for good)
            const uint8_t idle[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
            std::memcpy(p.packet, idle, 6);
            break;
        }
        case Source::kNet: break;  // (kNet: players_net_packet set it before the frame)
        case Source::kMirror: std::memcpy(p.packet, g_host_pad_packet, 6); break;
        case Source::kKeyboard: std::memcpy(p.packet, host_input::g_keyboard_packet, 6); break;  // (G3b: pad_packet made it)
        case Source::kWalk: {  // (testing: the left stick held forward, turned a little per player number: the player walks
                               // away from player 1, so a view that follows it shows; no buttons)
            const uint8_t walk[6] = {0xff, 0xff, 0x7f, 0x7f, static_cast<uint8_t>(0x7f + 0x20 * (p.number - 2)), 0x00};
            std::memcpy(p.packet, walk, 6);
            break;
        }
        case Source::kPad: {
#if defined(__WIIU__)
            host_input::HostState st = rac1_wiiu_second_pad();
#else
            int j = p.chosen ? p.pad_now : p.joystick;  // (the split screen's: the chooser's, devices_step)
            if (j < 0 && !p.chosen) {  // the n-th gamepad present (player 2: the second)
                int n = 0;
                for (int k = GLFW_JOYSTICK_1; k <= GLFW_JOYSTICK_LAST && j < 0; ++k)
                    if (pad_is(k) && n++ == p.number - 1) j = k;
            }
            // (player 1's pad leaves every extra player's own out, multi-hero-n.md 12.25)
            p.reserved = j;
            pads_reserved_update();
            GLFWgamepadstate s;
            host_input::HostState st;
            if (j >= 0 && pad_state(j, &s)) {
                st.pad_present = true;
                for (int b = 0; b < 15; ++b) st.pad_buttons[static_cast<size_t>(b)] = s.buttons[b] == GLFW_PRESS;
                for (int a = 0; a < 6; ++a) st.pad_axes[static_cast<size_t>(a)] = s.axes[a];
            }
#endif
            sim_pad(p.number, st);
            // (its buttons as that player's Controls page says, docs/multi-hero-n.md 20 step 3)
            host_input::to_packet(host_input::compute(host_input::player_bindings(p.number), st), p.packet);
            if (p.number <= host_input::kPlayers) host_input::g_player_state[p.number] = st;
            break;
        }
    }
    if (host_input::g_player_idle == p.number) {  // (a new input awaited on that player's Controls page)
        const uint8_t idle[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
        std::memcpy(p.packet, idle, 6);
    }
    for (const auto& [at, held] : p.presses) {  // (testing: the buttons held two frames at each; active low)
        // (kPressByGame: a game frame, "g<n>"; else the player's frames since placed)
        const bool by_game = (at & kPressByGame) != 0;
        const unsigned long long f = at & ~kPressByGame, now = by_game ? g.game_frame : p.pad_frames;
        if (now == f || now == f + 1) {
            p.packet[0] = static_cast<uint8_t>(p.packet[0] & ~(held >> 8));
            p.packet[1] = static_cast<uint8_t>(p.packet[1] & ~(held & 0xff));
            if (now == f && p.press_logged != g.game_frame && (p.press_logged = g.game_frame, true))
                std::fprintf(stderr, "[multihero] game frame %llu: player %d frame %llu: buttons 0x%04x pressed (RAC1_MULTIHERO_P%d_PRESS)\n",
                             g.game_frame, p.number, p.pad_frames, held, p.number);
        }
    }
    race::input(p.number, p.packet);
    duel::input(p.number, p.packet);
    room_movie_input(p.number, p.packet);  // (a room's movie: its owner's packet idle, its Start noted, 15.19)
}

// an extra player's context in place (or back out): the ranges, then the two mobys' records. Its own inverse: player 1
// is in place between two extra players' turns (player j to k: out with j, in with k)
// the item class of the player in place, its class table entry (0x197300, 0x19a280) pointing at that player's buffer: the
// table is one, and names the last one loaded
void item_class_in_place() {
    const int32_t k = lw(OV(kItemLoaded));
    if (k < 0 || k >= lw(OV(0x00160008))) return;
    const uint32_t at = lwu(OV(kItemBuffers)) + lwu(OV(kItemLoaded) + 4) * kItemBufferSize;
    const uint32_t ci = lbu(OV(0x00197bc0) + lwu(OV(0x001afbc0) + static_cast<uint32_t>(k) * 4));
    if (lwu(OV(0x00197300) + ci * 4) == at) return;
    sw(OV(0x00197300) + ci * 4, at);
    sw(OV(0x0019a280) + ci * 4, lwu(at + 0x2c));
}
// Split screen swaps local preferences. Online uses only confirmed owner input.
void options_swap(const Player& p) {
#ifdef RAC1_NET_LOBBY
    if (online::coupled) return profile::swap(p.number);
#endif
    bool local = players_local_count() >= 2;
    for (const Player& q : g.ex) local = local && q.source != Source::kNet;
    if (local || advanced_options_in() == p.number) advanced_options_swap(p.number);
}
// the sounds following the two heroes' mobys, whose records are exchanged: each goes on with its own. Without it, what an
// extra player's hero started in its frame (its moby then at moby 0's place: the wrench's swing, the steps, the voice)
// followed player 1's hero, and was heard from there (Daino, 13/12)
void sounds_exchange(uint32_t a, uint32_t b) {
    if (a == 0 || b == 0) return;
    for (uint32_t i = 0; i < 30; ++i) {
        const SoundSlotView& e = sound_view().slots[i];
        if (e.state == 0) continue;
        const uint32_t m = e.moby;
        if (m == a) e.moby = b;
        else if (m == b) e.moby = a;
    }
}
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// ---- player_parts.h: the hero's block left where it is in the moby pass ----
// The block of `g.hero_in` is in the game's memory; player 1's, when that is another's, in that player's slot; any other's in his own: as
// after whole changes that stopped at hero_in. An update that wants a slot's has it lent: copied once a pass to a place that has an address of
// the game's (the console: any word of its memory has one), and back when the contexts are made whole
#endif
#if defined(__WIIU__)
alignas(32) uint8_t g_hero_place[kMaxPlayers + 1][(kHeroSize + 31) & ~31u];
uint8_t* hero_lent(int slot) { return g_hero_place[slot]; }
uint32_t hero_lent_at(int slot) { return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_hero_place[slot])) - static_cast<uint32_t>(RAC_PS2_EE_DIRECT_BASE); }
bool g_hero_lent[kMaxPlayers + 1] = {};  // (by the number of the player whose slot it is)
// the block of player `number`, wherever it is now
const uint8_t* hero_bytes(int number) {
    if (number != g.hero_in) {
        const int slot = number == 1 ? g.hero_in : number;
        if (g_hero_lent[slot]) return hero_lent(slot);
        if (const Player* q = player(slot); q != nullptr && q->ctx[1].size() == kHeroSize) return q->ctx[1].data();
    }
    return ee_get_ram_base() + kHero;
}
// what p's slot would hold with the context of `g.upd_player` whole in place: his own, or player 1's when that is him
const uint8_t* slot_hero(const Player& p) { return hero_bytes(p.number == g.upd_player ? 1 : p.number); }
// the game's reads and writes of the block turned to upd_player's
void hero_point() {
    g_player_hero_at = kHero;
    if (g.hero_in == g.upd_player) return;
    const int slot = g.upd_player == 1 ? g.hero_in : g.upd_player;
    if (!g_hero_lent[slot]) {
        std::memcpy(hero_lent(slot), player(slot)->ctx[1].data(), kHeroSize);
        g_hero_lent[slot] = true;
    }
    g_player_hero_at = hero_lent_at(slot);
}
// the slots' blocks back from where they were lent
void hero_return() {
    for (int slot = 0; slot <= kMaxPlayers; ++slot) {
        if (!g_hero_lent[slot]) continue;
        std::memcpy(player(slot)->ctx[1].data(), hero_lent(slot), kHeroSize);
        g_hero_lent[slot] = false;
    }
    g_player_hero_at = kHero;
}
// the block of player `in` made the one in the game's memory
void hero_put(int in) {
    if (g.hero_in != in) {
        hero_return();
        if (Player* q = player(g.hero_in)) exchange(kHero, q->ctx[1]);
        if (Player* q = player(in)) exchange(kHero, q->ctx[1]);
        g.hero_in = in;
    }
    hero_point();
}
#else
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
const uint8_t* slot_hero(const Player& p) { return p.ctx[1].data(); }
void hero_return() {}
void hero_put(int in) { g.hero_in = in; }
#endif
#endif
// ---- player_parts.h: the parts of a context left where they are in the moby pass ----
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// RAC1_MP_PARTS: 1 (the consoles' default) on, 0 (the PC's) every change a whole one, `census` (testing, the PC's with RAC1_BRIDGE_GUARD=census):
// whole changes, and the guard counts the moby pass's accesses alone: which functions have to ask
#else
// RAC1_MP_PARTS: 1 (the default) on, 0 every change a whole one. Testing, with RAC1_BRIDGE_GUARD the same: `trap` on, and the guard lets pass every
// access but those to a part that is away; `census` whole changes, and the guard counts the moby pass's accesses alone: which functions have to ask
enum class PartsMode { kWhole, kOn, kTrap, kCensus };
PartsMode parts_mode() {
    static const PartsMode mode = [] {
#endif
#if defined(__WIIU__)
constexpr int kPartsMode = 1;
#else
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
constexpr int kPartsMode = 0;
#endif
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
int parts_mode() {
    static const int mode = [] {
#endif
        const char* v = std::getenv("RAC1_MP_PARTS");
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        return v == nullptr || *v == 0 ? kPartsMode : std::strcmp(v, "census") == 0 ? 2 : std::atoi(v) != 0 ? 1 : 0;
#else
        const std::string_view s = v != nullptr ? v : "";
        return s == "0" ? PartsMode::kWhole : s == "trap" ? PartsMode::kTrap : s == "census" ? PartsMode::kCensus : PartsMode::kOn;
#endif
    }();
    return mode;
}
#if defined(__WIIU__)
// ---- what another player's own frame (extra_heroes) leaves where it is ----
// A whole change moves 73 KB, twice a frame for each other player. 32 KB of them are the keys of six animation layers, of which a hero has one or
// two (player_layers.h), and 10 KB the beams, the cone and the dust of the Tesla Claw and the Suck Cannon, for the one who uses either. So for
// his frame the keys of the layers his pool does not name stay player 1's, and so does the weapons' part until something asks for it, as in the
// moby pass (then it comes with the rest for his next two seconds). After the frame every context is whole, as ever
constexpr uint32_t kLayers = 6, kLayerSize = 0x1500, kLayerPool = kLayers * kLayerSize;  // (kAnim's range: the keys, then the pool's records of 0x40)
static_assert(kAnim + kLayerPool == 0x0018eb40u && kAnimSize == kLayerPool + kLayers * 0x40);
struct FrameLeft {
    Player* of = nullptr;  // (none: no such frame)
    uint32_t layers = 0;   // (bit i: layer i's keys)
    bool weapons = false;
    bool moving = false;   // (his context on its way in or out: any other change, one inside his frame too, finds all of it in place first)
} g_left;
unsigned long long g_left_frames = 0, g_left_layers = 0, g_left_weapons = 0;  // (counted: the frames, the layers left, the weapons' parts left to the end)
// the layers that are not in use in a player's context kept apart, a bit each
uint32_t layers_unused(const Player& p) {
    const std::vector<uint8_t>& keys = p.ctx[range_of(kAnim)];
    uint32_t bits = 0;
    for (uint32_t k = 0; k < kLayers && keys.size() == kAnimSize; ++k) bits |= keys[ee_host_byte(kLayerPool + k * 0x40 + 4)] == 0 ? 1u << k : 0u;
    return bits;
}
void layer_take(int32_t k) {
    g_player_layers_away &= ~(1u << k);
    if (g_left.of == nullptr || (g_left.layers >> k & 1u) == 0) return;
    g_left.layers &= ~(1u << k);
    const size_t i = range_of(kAnim);
    exchange(g.at[i], g_left.of->ctx[i], static_cast<uint32_t>(k) * kLayerSize, (static_cast<uint32_t>(k) + 1) * kLayerSize);
}
#endif
// kPieces' from first[k] up to first[k + 1], p's and those in place exchanged
void pieces_exchange(Player& p, int k) {
#if defined(__WIIU__)
    if (k == 0) {  // (the same exchanges in the same order, by EachPiece)
        typedef uint32_t Word __attribute__((may_alias));
        for (const EachPiece *e = g_each, *const end = g_each + g_each_count; e != end; ++e) {
            std::vector<uint8_t>& kept = p.ctx[e->range];
            if (kept.size() < e->to) {  // (left out of his context, or shorter)
                if (!kept.empty()) exchange(g.at[e->range], kept, e->from, e->to);
                continue;
            }
            uint32_t n = e->to - e->from;
            if (n >= 32) {
                exchange_lines(e->there, kept.data() + e->from, n);
                continue;
            }
            Word *a = reinterpret_cast<Word*>(e->there), *b = reinterpret_cast<Word*>(kept.data() + e->from);
            do {
                const uint32_t x = *a, y = *b;
                *a++ = y, *b++ = x;
            } while ((n -= 4) != 0);
        }
        return;
    }
#endif
    for (size_t n = kPieces.first[k]; n < kPieces.first[k + 1]; ++n) {
        const Piece& c = kPieces.piece[n];
        if (g.at[c.range] != 0 && !p.ctx[c.range].empty()) exchange(g.at[c.range], p.ctx[c.range], c.from, c.to);
    }
}
#if defined(__WIIU__)
// what a frame left asked for after all: the weapons' part (the 16 bytes its cone and dust share went with the change: part_runs), or all of it
void left_take(uint32_t parts) {
    if ((parts & kPartWeapons) != 0 && g_left.weapons) {
        g_left.weapons = false;
        g_left.of->armed = 120;
        pieces_exchange(*g_left.of, std::countr_zero(static_cast<uint32_t>(kPartWeapons)) + 1);
    }
    for (int32_t k = 0; parts == ~0u && k < static_cast<int32_t>(kLayers); ++k) layer_take(k);
}
#endif
// `parts` made the player's in place (through player 1, as a whole change is)
void parts_take(uint32_t parts) {
    g_player_parts_away &= ~parts;
#if defined(__WIIU__)
    if (g_left.of != nullptr) return left_take(parts);
#endif
    for (int k = 0; k < kPlayerParts; ++k) {
        const uint32_t part = 1u << k;
        if ((parts & part) == 0 || g.parts_in[k] == g.upd_player) continue;
        if (Player* p = player(g.parts_in[k])) pieces_exchange(*p, k + 1);
        if (Player* p = player(g.upd_player)) pieces_exchange(*p, k + 1);
        g.parts_in[k] = g.upd_player;
        ++g.parts_taken[k];
    }
}
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// the context in place whole again, the hero's block apart ...
#else
// the context in place whole again
#endif
void parts_settle() {
#if defined(__WIIU__)
    if (g_left.of != nullptr) parts_take(~0u);
#endif
    if (g_player_parts_away != 0) parts_take(~0u);
}
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// ... and with it
#if defined(__WIIU__)
void hero_settle() {
    hero_return();
    if (g.hero_in != g.upd_player) hero_put(g.upd_player);
}
void whole_settle() {
    parts_settle();
    hero_settle();
}
#else
void whole_settle() {
    parts_settle();
    hero_return();
    if (g.hero_in != g.upd_player) hero_put(g.upd_player);
}
#endif
// (g_player_whole, for PlayerWhole)
int whole_for(int hero_in) {
    const int was = g.hero_in;
    if (hero_in == 0) whole_settle();
    else hero_put(hero_in);
    return was;
}
#else
// (PartsMode::kTrap: what the guard asks at each access to a range of its list)
#endif
#if !defined(__WIIU__)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// (the guard's trap: an access to a part's bytes while they are not away is as it should be)
#endif
bool parts_lent(uint32_t addr, uint32_t size) {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (g_player_hero_at != kHero && addr < kHero + kHeroSize && addr + std::max(size, 1u) > kHero) return false;
#endif
    for (int k = 0; k < kPlayerParts; ++k) {
        for (size_t n = kPieces.first[k + 1]; (g_player_parts_away >> k & 1u) != 0 && n < kPieces.first[k + 2]; ++n) {
            const Piece& c = kPieces.piece[n];
            if (g.at[c.range] != 0 && addr < g.at[c.range] + c.to && addr + std::max(size, 1u) > g.at[c.range] + c.from) return false;
        }
    }
    return true;
}
#if !defined(__WIIU__) && !defined(RAC1_HAS_NATIVE_WORLD)
// (told before main: a level's load writes the parts, with the extra players not on yet)
[[maybe_unused]] const bool g_parts_trap = parts_mode() == PartsMode::kTrap && (rac::verify::guard_lent(parts_lent), true);
#endif
std::optional<rac::verify::BridgeScope> g_parts_scope;  // (the census: everything but the moby pass, counted apart)
void parts_census(bool pass) {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (parts_mode() != 2 || !bridge_guard_on()) return;
#else
    if (parts_mode() != PartsMode::kCensus || !bridge_guard_on()) return;
#endif
    if (pass) g_parts_scope.reset();
    else if (!g_parts_scope) g_parts_scope.emplace();
}
#else
void parts_census(bool) {}
#endif

#if defined(__WIIU__)
// testing: RAC1_WIIU_ROOM_CUTS=<bits>, a room's shorter ways each on or off (all on unless set): 1 the whole changes in three parts, 2 the mobys'
// copy and put-back beside the game, 4 the callbacks' copies, 8 the checksum's hash beside the game, 16 the sounds' stamps kept as they are made, 64 the
// mobys' copy and put-back in pieces, this core's help included, and what touches no moby's record before those that do, 128 the view's cameras lent,
// 256 the posed joints kept as they are written over, 512 the particles' marks left alone by the drawing, 1024 of a moby's record the lines the
// drawing writes alone (kDrawnLines), 2048 another player's frame without what he has no use for (FrameLeft)
int room_cuts() {
    static const int bits = std::getenv("RAC1_WIIU_ROOM_CUTS") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_ROOM_CUTS")) : ~0;
    return bits;
}
// a third of a whole change's ranges. The two other cores have those the hero's frame looks at least: the animation layers' keys, 32 KB, and the
// weapons' effects and the HUD's elements (the Suck Cannon's cone and dust with one core, in kList's order: they share 16 bytes)
void swap_third(Player& p, int third) {
    constexpr size_t kFirst = 0x5f00;  // (of the keys: a third of the whole change, on a line)
    if (g_left.of == &p) {  // (his own frame's: the thirds of what it moves, some 12 KB each. The cone's and the dust's shared bytes in kList's order)
        for (size_t i = 0; i < kCount; ++i) {
            const uint32_t part = part_of(kList[i]);
            if (third != (part == kPartPose ? 1 : part == kPartCameras || part == kPartHud || part == kPartWeapons ? 2 : 0)) continue;
            if (g.at[i] == 0 || p.ctx[i].empty()) continue;
            if (kList[i].lo == kAnim) {
                for (uint32_t k = 0; k < kLayers; ++k)
                    if ((g_left.layers >> k & 1u) == 0) exchange(g.at[i], p.ctx[i], k * kLayerSize, (k + 1) * kLayerSize);
                exchange(g.at[i], p.ctx[i], kLayerPool);
            } else if (part == kPartWeapons && g_left.weapons) {
                if (kList[i].lo == kCone) exchange(g.at[i], p.ctx[i], 0, kConeDust);
                if (kList[i].lo == kDust) exchange(g.at[i], p.ctx[i], kList[i].size - kConeDust);
            } else {
                exchange(g.at[i], p.ctx[i]);
            }
        }
        return;
    }
    for (size_t i = 0; i < kCount; ++i) {
        if (g.at[i] == 0 || p.ctx[i].empty()) continue;
        if (kList[i].lo == kAnim) {
            if (third == 1) exchange(g.at[i], p.ctx[i], 0, kFirst);
            if (third == 2) exchange(g.at[i], p.ctx[i], kFirst);
            continue;
        }
        const uint32_t part = part_of(kList[i]);
        if (third == (part == kPartWeapons || part == kPartHud ? 2 : 0)) exchange(g.at[i], p.ctx[i]);
    }
}
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// (`whole` false: the moby pass's, player_parts.h's parts and the hero's block left as they are)
#else
// (`whole` false: the moby pass's, player_parts.h's parts left as they are)
#endif
void swap_player(Player& p, bool whole = true) {
#if defined(__WIIU__)
    if (whole && !g_left.moving) parts_settle();
    if (whole) hero_settle();
#elif defined(RAC1_HAS_NATIVE_WORLD)
    if (whole) whole_settle();
#else
    if (whole) parts_settle();
#endif
    vibration_context(p.number, items_shared());
#if defined(__WIIU__)
    const bool in_three = whole && (room_cuts() & 1) != 0;
    if (in_three) rac1_wiiu_in_three([](void* with, int third) { swap_third(*static_cast<Player*>(with), third); }, &p);
    for (size_t i = 0; i < kCount && whole && !in_three; ++i) {
#else
    for (size_t i = 0; i < kCount && whole; ++i) {
#endif
        if (g.at[i] == 0 || p.ctx[i].empty()) continue;
        exchange(g.at[i], p.ctx[i]);
    }
    if (!whole) pieces_exchange(p, 0);
    moby_exchange(lwu(OV(0x0015ffd8)), p.moby);
    sounds_exchange(lwu(OV(0x0015ffd8)), p.moby);
    poses_exchange(lwu(OV(0x0015ffd8)), p.moby);
    // (the host state the enhancements keep across a hero's frames, each player's own: docs/multiplayer-modes.md 13.3)
    advanced_hero_swap(p.number);
    quick_rings_hero_swap(p.number);
    options_swap(p);
    item_class_in_place();
}

#if defined(__WIIU__)
// another player's context in place for his own frame, but what that leaves (FrameLeft), and back out
void frame_begin(Player& p) {
    const size_t keys = range_of(kAnim);
    if ((room_cuts() & 2048) != 0 && (room_cuts() & 1) != 0 && parts_mode() == 1 && g.at[keys] != 0 && p.ctx[keys].size() == kAnimSize) {
        whole_settle();
        p.armed = std::max(p.armed - 1, 0);
        g_left = {&p, layers_unused(p), p.armed == 0, true};
    }
    swap_player(p);
    if (g_left.of == nullptr) return;
    g_left.moving = false;
    g_player_layers_away = g_left.layers;
    g_player_parts_away = g_left.weapons ? kPartWeapons : 0;
}
void frame_end(Player& p) {
    if (g_left.of != nullptr) {
        ++g_left_frames, g_left_layers += static_cast<unsigned>(std::popcount(g_left.layers)), g_left_weapons += g_left.weapons ? 1 : 0;
        g_left.moving = true;
        g_player_layers_away = g_player_parts_away = 0;
    }
    swap_player(p);
    g_left = {};
}
// his frame goes on past its end (a Vendor or a scene he opened): all of his context in place
void frame_stays() {
    parts_settle();
    g_left = {};
}
#endif

// the entries player p's frame queued with moby 0 (its place there then: the hero's glows, sub_00207d00) given its moby
void queue_own(const Player& p, const int32_t (&from)[2]) {
    const uint32_t m0 = lwu(OV(0x0015ffd8));
    const uint32_t counts[2] = {OV(0x0015f424u), OV(0x0015f428u)}, args[2] = {OV(0x0016d980u), OV(0x0016db80u)};
    for (int l = 0; l < 2; ++l)
        for (int32_t i = from[l]; i < lw(counts[l]); ++i)
            if (lwu(args[l] + static_cast<uint32_t>(i) * 4) == m0) sw(args[l] + static_cast<uint32_t>(i) * 4, p.moby);
}

bool g_inside = false;

// M4's deaths (docs/multi-hero.md 32). The original restarts the level when the hero is lost (+0x20b1 set by the death's
// end, hero_input.cpp, or by leaving the map, hero_update.cpp): with two heroes that would take the living one back too.
// Instead the lost hero (in player 2's context here) becomes the living one's copy (in place): every range but the pad
// and the player part (inventory, bolts, the health's most), the item links its own mobys, its moby a copy of the living
// one's (as place: the effect table's nodes and the moby's links agree), 1.5 units aside, its health its own most. From
// the simulation's bytes only: the same on every machine.
// `p` the extra player whose context slot is revived: its own (p1_dead false: the lost one is p, player 1 in place), or
// player 1's (p1_dead: player 1 lost, swapped out with p in place): its item links name player 1's originals again
void holds_drop_player(int number, const char* why);  // (the hold, 27: below)
constexpr unsigned long long kPutBackAgain = 600;  // (gameplay frames: lost again sooner, the spot aside is not safe)
void revive_ctx_from_place(Player& p, bool p1_dead) {
    const uint32_t m0 = lwu(OV(0x0015ffd8));
    holds_drop_player(p1_dead ? 1 : p.number, "was placed again");
    const size_t buffers = range_of(kItemBuffers);
    uint32_t base = 0;  // (the lost one's own item buffers, kept)
    if (p.ctx[buffers].size() == 4) std::memcpy(&base, p.ctx[buffers].data(), 4);
    // its items of before retired (but one another player names too), then the living one's copied, as place makes them
    const uint32_t end = lwu(OV(0x0015ffe0));
    std::vector<uint32_t> reserved;
    for (uint32_t o : owned_word_offsets()) {
        reserved.push_back(lwu(kHero + o));
        for (const Player& q : g.ex) {
            if (!q.placed_now()) continue;
            uint32_t v;
            std::memcpy(&v, q.ctx[1].data() + o, 4);
            reserved.push_back(v);
        }
    }
    size_t retired = 0;
    for (uint32_t m : ctx_items(p)) {
        bool other = false;
        for (size_t i = 0; i < kItemWords; ++i) other = other || lwu(kHero + item_word(i)) == m;
        for (const Player& q : g.ex) other = other || (&q != &p && q.placed_now() && ctx_item_named(q, m));
        if (!other) moby_retire(m), ++retired;
    }
    std::vector<std::pair<uint32_t, uint32_t>> pairs;  // (the living one's item, the lost one's copy; 0: no slot free)
    for (size_t i = 0; i < kItemWords; ++i) {
        const uint32_t a = lwu(kHero + item_word(i));
        if (!live_item(a, m0, end)) continue;
        if (std::find_if(pairs.begin(), pairs.end(), [a](const auto& c) { return c.first == a; }) != pairs.end()) continue;
        const uint32_t c = spawn_avoiding(static_cast<uint32_t>(lh(a + 0xa6)), reserved, m0, end);
        pairs.emplace_back(a, c);
        if (c == 0) {
            ++p.refused;
            continue;
        }
        moby_copy(c, a);
        pose_own(c);
        reserved.push_back(c);
    }
    for (size_t i = 0; i < kCount; ++i) {
        if (kList[i].part != 0 || kList[i].lo == kPad || g.at[i] == 0 || p.ctx[i].empty()) continue;
        copy_in(g.at[i], p.ctx[i], kList[i].size);
    }
    auto own = [&pairs](uint32_t v) {
        for (const auto& c : pairs)
            if (c.first == v) return c.second;
        return v;
    };
    for (size_t i = 0; i < kItemWords; ++i) {
        uint32_t v;
        std::memcpy(&v, p.ctx[1].data() + item_word(i), 4);
        v = own(v);
        std::memcpy(p.ctx[1].data() + item_word(i), &v, 4);
    }
    // (its moby out of the collision grid before its record is replaced, and in again at its next update: the record's cells
    // would be the living one's, its own left with its id)
    constexpr uint32_t kGridOut = 0x80807f7fu;
    if (static_cast<int32_t>(lwu(p.moby + 0xa0)) >= 0) moby_grid_move(p.moby, kGridOut);
    moby_copy(p.moby, m0);
    sw(p.moby + 0xa0, kGridOut);
    pose_own(p.moby);
    std::vector<uint32_t> items;
    p.copies.clear();
    for (const auto& c : pairs) {
        if (c.second == 0) continue;
        for (uint32_t i = 0; i < kMobySize; i += 4) {
            const uint32_t v = lwu(c.second + i);
            if (const uint32_t w = own(v); w != v) sw(c.second + i, w);
        }
        items.push_back(c.second);
        p.copies.emplace_back(p1_dead ? c.second : c.first, p1_dead ? c.first : c.second);
    }
    if (base != 0) item_class_own(p, base, items);
    std::fprintf(stderr, "[multihero] game frame %llu: player %d's own items again: %zu retired,", g.game_frame, p1_dead ? 1 : p.number, retired);
    for (const auto& c : pairs) std::fprintf(stderr, " 0x%08x (of 0x%08x, class %d)", c.second, c.first, lh(c.first + 0xa6));
    std::fprintf(stderr, "\n");
    // (1.5 units aside on x, per player number for an extra player put back beside player 1: three or four heroes do not
    // stand in one place; player 2's is 1.5 either way)
    unsigned long long& last = p1_dead ? p.p1_put_back_at : p.put_back_at;
    const unsigned long long after = last != ~0ull && p.since_place >= last ? p.since_place - last : ~0ull;
    const bool again = after < kPutBackAgain;
    last = p.since_place;
    float x;
    std::memcpy(&x, p.ctx[1].data() + (kHeroPosX - kHero), 4);
    if (!again) x += p1_dead ? 1.5f : 1.5f * static_cast<float>(p.number - 1);
    else std::fprintf(stderr, "[multihero] game frame %llu: player %d lost again %llu frames after it was put back: on the living "
                              "one's own spot\n", g.game_frame, p1_dead ? 1 : p.number, after);
    std::memcpy(p.ctx[1].data() + (kHeroPosX - kHero), &x, 4);
    for (size_t i = 0; i < kCount; ++i) {  // (the health: the lost one's own most)
        if (kList[i].part != 6 || p.ctx[i].size() < 4) continue;
        std::memcpy(p.ctx[1].data() + 0x22a8, p.ctx[i].data(), 4);
    }
#if defined(__WIIU__)
    p.ctx[1][ee_host_byte(0x20b1)] = 0;  // (the respawn flag: the living one's is clear)
#else
    p.ctx[1][0x20b1] = 0;  // (the respawn flag: the living one's is clear)
#endif
}
int32_t ctx_health(const Player& p) {
    int32_t h = 0;
    if (p.ctx[1].size() == kHeroSize) std::memcpy(&h, p.ctx[1].data() + 0x22a8, 4);
    return h;
}
#if defined(__WIIU__)
bool ctx_lost(const Player& p) { return p.ctx[1].size() == kHeroSize && p.ctx[1][ee_host_byte(0x20b1)] != 0; }
#else
bool ctx_lost(const Player& p) { return p.ctx[1].size() == kHeroSize && p.ctx[1][0x20b1] != 0; }
#endif
constexpr unsigned kSettle = 10;
bool sane_pose(const SpawnPose& p) {
    for (auto v : p) if (!std::isfinite(v) || std::abs(v) > 100000.f) return false;
    return true;
}
SpawnPose pose_at(uint32_t pos, uint32_t rot) {
    return {lwc1(pos), lwc1(pos+4), lwc1(pos+8), lwc1(rot+8)};
}
SpawnPose current_pose() { return pose_at(hero_view().pos.ee_addr(), hero_view().rot.ee_addr()); }
float separation(const SpawnPose& a, const SpawnPose& b) {
    const auto x = a[0]-b[0], y = a[1]-b[1], z = a[2]-b[2];
    return x*x + y*y + z*z;
}
bool normal_hero(int n) {
    return hero_view().health > 0 && !hero_view().respawn && !hero_view().form &&
           !g.activities.current(rac::net::coop_player_id(n));
}
void remember_ground(int n) {
    if (!g.scene_play) return;
    const auto pose = current_pose();
    const auto h = hero_view();
    // Only standing and running. Rails (0x28), Swingshot (0x2c) and
    // magnetic boots can have a nearby floor without standing on it.
    const bool safe = normal_hero(n) && (h.state == 0 || h.state == 1) &&
                      !h.move_mode && !h.half_308 && !h.swinging && !h.substate && !h.half_30e &&
                      !h.platform_moby && !h.word_2fc && h.ground_normal.z > .85f &&
                      std::abs(pose[2] - h.ground_z) < .1f && sane_pose(pose);
    g.trails[n-1].sample(safe, pose, kSettle, 1.5f, separation);
}

// Check the centre and the footprint again. The level may have changed
// since recording the pose. Never accept a moby, a ledge or a hazard.
bool safe_floor(SpawnPose p) {
    if (p[2] <= lwc1(OV(0x15f638))) return false;
    for (const auto& d : {SpawnPose{}, SpawnPose{.33f}, SpawnPose{-.33f}, SpawnPose{0,.33f}, SpawnPose{0,-.33f}}) {
        Vec4 a{p[0]+d[0], p[1]+d[1], p[2]+.65f, 1.f}, b = a;
        b.z = p[2] - .65f;
        if (!segment_collide_v(a, b, 2, hero_view().moby, nullptr) || coll_hit_moby() ||
            coll_hit_normal().z < .85f || std::abs(coll_hit_point().z - p[2]) > .35f) return false;
        const int surface = sub_001f35d8();
        // -1 with positive flags denotes ordinary untagged ground.
        // Match hero_surface_update's water, beam, lava, skating,
        // quicksand and sinking tags even on an otherwise flat triangle.
        if (coll_hit_flags_signed() <= 0 || surface == 0 || surface == 2 || surface == 3 ||
            surface == 7 || surface == 0xb || surface == 0xd || surface == 0xe) return false;
    }
    Vec4 a{p[0], p[1], p[2]+.15f, 1.f}, b = a;
    b.z += 1.6f;
    return !segment_collide_v(a, b, 2, hero_view().moby, nullptr);
}

void write_pose(uint32_t pos, const SpawnPose& pose) {
    V(pos) = Vec4{pose[0], pose[1], pose[2], 1.f};
    V(pos+16) = Vec4{0.f, 0.f, pose[3], 0.f};
}

// The living player is in place and p holds the lost one, also when the
// caller exchanged the roles to bring back player 1. Never inherit a
// partner's vehicle, magnetic gravity, rail or swingshot state.
bool revive_after_death(Player& p, bool first, int survivor = 1) {
    if (!g.scene_play) {
        revive_ctx_from_place(p, first);
        return true;
    }
    const int n = first ? 1 : p.number;
    const int other = first ? p.number : survivor;
    auto& own = g.trails[n-1];
    const auto& partner = g.trails[other-1];
    const auto target = current_pose();
    auto pose = own.checkpoint;
    const char* source = "checkpoint";
    if (!pose || !safe_floor(*pose)) {
        source = "partner";
        pose = partner.nearest(target, separation, safe_floor);
    }
    if (!pose) {
        source = "own";
        pose = own.nearest(target, separation, safe_floor);
    }
    if (!pose && partner.checkpoint && safe_floor(*partner.checkpoint)) {
        source = "partner-checkpoint";
        pose = partner.checkpoint;
    }
    if (!pose) return false; // retry next tick, never copy an airborne player
    holds_drop_player(n, "respawned");
    swap_player(p);
    if (hero_view().form) hero_mode_exit();
    hero_view().health = lw(0x15eda0);
    hero_view().respawn = 0;
    // The terminal death substate rejects even hero_place's idle state
    // and locks controls until the stock level reload. Release both only
    // for the hero whose countdown has finished.
    if (hero_view().substate == 0x14) hero_view().substate = 0;
    hero_view().byte_20ac = 0;
    hero_view().move_mode = 0;
    hero_view().half_308 = 0;
    hero_view().byte_12e7 = 0;
    hero_view().swinging = 0;
    const auto sp = ee_stack_alloc(32);
    write_pose(sp, *pose);
    hero_place(sp, sp+16, 0, 1);
    ee_stack_free(32);
    std::printf("[respawn] player=%d source=%s at=%.2f,%.2f,%.2f health=%d state=%d\n", n, source,
                (*pose)[0], (*pose)[1], (*pose)[2], int(hero_view().health), int(hero_view().state));
    swap_player(p);
    own.stable = 0;
    return true;
}

// A machine that comes into a game under way (SessionFix::kArrivalStart; Daino, 26/12): place() made its hero a copy of
// player 1's, its place and health included. A hero just come is at the planet's start instead (0x13e090 / 0x13e0a0, where
// the ship lands it: set at the level's start, the same on every machine), and one whose machine was playing on this planet
// already, in a room that ended or alone, stays where it was (the place its part carries). Its health is its own most.
// In p's first play frame here, from the simulation's bytes and the part every machine has: the same on every machine
bool arrive(Player& p) {
    SpawnPose start = pose_at(0x0013e090, 0x0013e0a0);
    const char *source = "start", *beside = "beside the start";
    if (SpawnPose own; part_place(p.part_in, lw(0x0015ed84), own) && sane_pose(own) && safe_floor(own)) {
        start = own;
        source = "own";
        beside = "beside its own";
    }
    SpawnPose pose = start;
    if (!sane_pose(start) || start == SpawnPose{}) {
        source = nullptr;  // (no start known here: beside player 1, as placed)
    } else {
        // (a hero standing there already, as when several come together or a ship just landed: aside, where there is floor)
        const auto taken = [&](const SpawnPose& at) {
            if (separation(at, current_pose()) < 1.f) return true;
            for (const Player& q : g.ex) {
                if (&q == &p || !q.placed_now()) continue;
                SpawnPose there{};
                std::memcpy(there.data(), q.ctx[1].data() + (kHeroPosX - kHero), 12);
                if (separation(at, there) < 1.f) return true;
            }
            return false;
        };
        if (taken(start))
            for (const auto& d : {SpawnPose{1.5f}, SpawnPose{-1.5f}, SpawnPose{0, 1.5f}, SpawnPose{0, -1.5f}}) {
                const SpawnPose at{start[0] + d[0], start[1] + d[1], start[2], start[3]};
                if (taken(at) || !safe_floor(at)) continue;
                pose = at;
                source = beside;
                break;
            }
    }
    const auto partner = current_pose();
    const int partner_health = hero_view().health;
    swap_player(p);
    if (source != nullptr) {
        // What the copy still names of player 1's own (not remapped by place): let go, never retired
        if (hero_view().form != 0) {
            hero_view().word_1624 = 0;
            hero_view().extra_moby = 0;
            hero_view().camera_request = -1;
            if (hero_view().ridden_moby != lwu(OV(0x0015ffd8))) hero_view().ridden_moby = 0;
            hero_mode_exit();
        }
        for (uint32_t o = 0x120; o < 0x138; o += 4) sw(kHero + 0x1670 + o, 0);  // (retire_children's list, and its flag)
        sw(kHero + 0x1670 + 0x13c, 0);
        if (const uint32_t ship = hero_view().ship_moby; ship != 0)  // (the copy place made of what player 1 is aboard)
            for (const auto& c : p.copies)
                if (c.second == ship) moby_retire(ship);
        hero_view().ship_moby = 0;
        hero_view().substate = 0;
        hero_view().byte_20ac = 0;
        hero_view().move_mode = 0;
        hero_view().half_308 = 0;
        hero_view().byte_12e7 = 0;
        hero_view().swinging = 0;
        const auto sp = ee_stack_alloc(32);
        write_pose(sp, pose);
        hero_place(sp, sp + 16, 0, 1);
        ee_stack_free(32);
    }
    hero_view().health = lw(0x0015eda0);
    hero_view().respawn = 0;
    const auto at = current_pose();
    std::printf("[arrival] game frame %llu: player %d source=%s at=%.2f,%.2f,%.2f health=%d/%d partner=%.2f,%.2f,%.2f health=%d\n", g.game_frame,
                p.number, source != nullptr ? source : "player 1", at[0], at[1], at[2], int(hero_view().health), lw(0x0015eda0), partner[0],
                partner[1], partner[2], partner_health);
    std::fflush(stdout);
    swap_player(p);
    return true;
}

bool vendor_own(bool pda);  // (each player's Vendor its own: below)
void deaths_countdown();
void deaths_check() {
    if (!g.soft_death) return;
    if (g.scene_play || g.countdown != 0) return deaths_countdown();
    const bool p1_lost = hero_view().respawn != 0;
    int lost = p1_lost ? 1 : 0;  // (a bit by player number - 1)
    for (const Player& p : g.ex)
        if (ctx_lost(p) && p.moby != 0) lost |= 1 << (p.number - 1);
    if (lost == 0) g.told_lost = 0;
    if (!p1_lost && hero_view().health > 0) {
        for (Player& p : g.ex) {
            if (!ctx_lost(p) || p.moby == 0) continue;  // (not placed, or gone: no moby to put back)
            revive_ctx_from_place(p, false);
            lost &= ~(1 << (p.number - 1));
            ++g.deaths[p.number];
            std::fprintf(stderr, "[multihero] game frame %llu: player %d lost: put back beside player 1 (%llu times)\n", g.game_frame,
                         p.number, g.deaths[p.number]);
        }
    } else if (p1_lost) {
        // (player 1 lost, an extra player living: the same with the roles exchanged, so the level does not restart:
        // overlay_frame_end reads player 1's flag, clear again)
        for (Player& q : g.ex) {
            if (ctx_lost(q) || ctx_health(q) <= 0 || q.moby == 0) continue;
            swap_player(q);
            revive_ctx_from_place(q, true);
            swap_player(q);
            lost &= ~1;
            ++g.deaths[1];
            std::fprintf(stderr, "[multihero] game frame %llu: player 1 lost: put back beside player %d (%llu times)\n", g.game_frame,
                         q.number, g.deaths[1]);
            break;
        }
    }
    if (lost != 0 && g.told_lost != lost) {
        g.told_lost = lost;
        screen_fade(frame_scale_i(0x10));  // (the death's fade, held back while another lived: hero_lost_hook)
        std::string who, health;
        for (int n = 1; n <= kMaxPlayers; ++n) {
            if (lost & (1 << (n - 1))) who += (who.empty() ? "" : ", ") + std::to_string(n);
            const Player* p = player(n);
            if (n == 1 || p != nullptr)
                health += (health.empty() ? "" : ", ") + std::string("player ") + std::to_string(n) + " " +
                          std::to_string(n == 1 ? static_cast<int32_t>(hero_view().health) : ctx_health(*p));
        }
        std::fprintf(stderr, "[multihero] game frame %llu: player %s lost with no living player to join: the level restarts "
                             "(health: %s)\n",
                     g.game_frame, who.c_str(), health.c_str());
    }
}

// S2, synced mode's death countdown (docs/multiplayer-modes.md 8; Deadlocked's co-op): a lost player stays down for
// g.countdown game frames. If a player is still alive when it ends, the lost one is put back beside a living player
// (as deaths_check does at once); if every player is down first, the level restarts as the original's death does
// (player 1's respawn flag, read by overlay_frame_end). Player 1's flag is held back (cleared each frame) while it is down
// and someone lives, so the level does not restart; its hero lies as the death left it. Simulation bytes only: the same
// on every machine.
void deaths_countdown() {
    const uint32_t kRespawn = kHero + 0x20b1;
    const uint8_t flag1 = static_cast<uint8_t>(lbu(kRespawn));
    if (g.restart_pending) {
        // (every player was down: the flag is the game's until its restart clears it and gives player 1 back its health;
        // nothing marked or told meanwhile, the extra players are placed after the restart)
        if (flag1 != 0 || hero_view().health <= 0) return;
        g.restart_pending = false;
        g.all_down_told = false;
        g.p1_flag = 0;
        for (unsigned long long& d : g.down_at) d = 0;
        g.p1_hold.on = false;
        std::fprintf(stderr, "[multihero] game frame %llu: the level restarted: every player's countdown cleared\n", g.game_frame);
        return;
    }
    if (flag1 != 0) g.p1_flag = flag1;
    const bool p1_down = flag1 != 0 || g.down_at[1] != 0;
    auto mark = [](int n) {
        if (g.down_at[n] != 0) return;
        g.down_at[n] = g.game_frame;
        duel::fell(n);
        std::fprintf(stderr, "[multihero] game frame %llu: player %d down: back in %llu frames if another player lives\n", g.game_frame,
                     n, g.countdown);
    };
    bool alive = !p1_down && hero_view().health > 0;
    for (const Player& p : g.ex)
        if (p.moby != 0 && !ctx_lost(p) && ctx_health(p) > 0) alive = true;
    if (alive) {  // (marked only while someone lives: the last one down is the restart's, not a countdown's)
        if (p1_down) mark(1);
        for (const Player& p : g.ex)
            if (p.moby != 0 && ctx_lost(p)) mark(p.number);
    }
    if (!alive) {  // (everyone down: the original's restart, player 1's flag given back)
        g.p1_hold.on = false;
        if (!g.all_down_told) {
            g.all_down_told = true;
            if (p1_down && g.down_at[1] == 0) duel::fell(1);  // (not marked above: the last ones down)
            for (const Player& p : g.ex)
                if (p.moby != 0 && ctx_lost(p) && g.down_at[p.number] == 0) duel::fell(p.number);
            screen_fade(frame_scale_i(0x10));  // (the death's fade, held back while another lived: hero_lost_hook)
            std::fprintf(stderr, "[multihero] game frame %llu: every player down: the level restarts\n", g.game_frame);
        }
        if (p1_down && flag1 == 0) sb(kRespawn, g.p1_flag != 0 ? g.p1_flag : 1);
        if (p1_down) g.restart_pending = true;  // (else player 1 is still dying: its own flag comes, the same branch then)
        return;
    }
    g.all_down_told = false;
    if (p1_down) {
        // (its hero held as it lay when its flag came, the death's end: the death state left to run with its flag cleared
        // each frame stands it up and lays it down again, s2b2. Its hero block, moby record and animation layers put back
        // each frame after the updates: simulation bytes, the same on every machine; RAC1_MULTIHERO_DOWN_HOLD=0 off)
        auto& h = g.p1_hold;
        if (!g.scene_play && g.down_hold && flag1 != 0 && !h.on) {
            h.m0 = lwu(OV(0x0015ffd8));
            copy_in(kHero, h.hero, kHeroSize);
            copy_in(kAnim, h.anim, kAnimSize);
            if (h.m0 != 0) copy_in(h.m0, h.moby, kMobySize);
            h.on = true;
        } else if (h.on && h.m0 == lwu(OV(0x0015ffd8))) {
            // (but the moby's pose-override list, its head +0x64 and the hero block's seven nodes +0xd30 in it, stays as it
            // is: the list's other nodes, the effect table's, go on living, and an old head over them made the list a ring the
            // next node was linked into: the game stood still, 13/12)
            constexpr uint32_t kNodes = kHero + 0xd30;
            static std::vector<uint8_t> s_nodes;
            copy_in(kNodes, s_nodes, 7 * 0x40);
            copy_out(kHero, h.hero);
            copy_out(kNodes, s_nodes);
            copy_out(kAnim, h.anim);
            if (h.m0 != 0) {
                const uint32_t pv = lwu(h.m0 + 0x78), head = lwu(h.m0 + 0x64);
                copy_out(h.m0, h.moby);
                sw(h.m0 + 0x78, pv);
                sw(h.m0 + 0x64, head);
            }
        }
        if (lbu(kRespawn) != 0) sb(kRespawn, 0);  // (held back: no restart while someone lives)
        if (g.game_frame - g.down_at[1] >= g.countdown) {
            for (Player& q : g.ex) {  // (put back beside a living player: roles exchanged, as deaths_check)
                if (q.moby == 0 || ctx_lost(q) || ctx_health(q) <= 0) continue;
                swap_player(q);
                const bool back = revive_after_death(q, true);
                swap_player(q);
                if (!back) continue;
                ++g.deaths[1];
                g.down_at[1] = 0;
                g.p1_hold.on = false;
                std::fprintf(stderr, "[multihero] game frame %llu: player 1 returned with player %d after the countdown (%llu times)\n",
                             g.game_frame, q.number, g.deaths[1]);
                break;
            }
        }
    }
    const bool p1_alive = g.down_at[1] == 0 && lbu(kRespawn) == 0 && hero_view().health > 0;
    for (Player& p : g.ex) {
        if (p.moby == 0 || !ctx_lost(p) || g.game_frame - g.down_at[p.number] < g.countdown) continue;
        bool back = p1_alive && revive_after_death(p, false);
        if (!back && g.scene_play) {
            for (auto& q : g.ex) {
                if (&q == &p || !q.placed_now() || q.gone || ctx_lost(q) || ctx_health(q) <= 0) continue;
                swap_player(q);
                back = revive_after_death(p, false, q.number);
                swap_player(q);
                if (back) break;
            }
        }
        if (!back) continue;
        ++g.deaths[p.number];
        g.down_at[p.number] = 0;
        std::fprintf(stderr, "[multihero] game frame %llu: player %d returned after the countdown (%llu times)\n",
                     g.game_frame, p.number, g.deaths[p.number]);
    }
}

// M4's nearest player (docs/multi-hero.md 36). The original's mobys know one hero: the enemies aim at and hit it, the bolts
// and pickups fly to it and credit it, the crates and doors answer it, each reading the hero's block, moby 0 and the
// inventory during its class update (moby_update_visible). With two heroes each moby's update now runs with the context of
// the player nearest to it in place (its position +0x10 against each hero's +0x80; a lost or dead hero is never the
// nearest; a tie is player 1's): an enemy near player 2 aims at player 2 and its hits take player 2's health, a bolt near
// player 2 is player 2's. Fixed: the two hero mobys (their records exchanged with the contexts: only player 1's in place
// keeps the queue's links right) and player 1's items with player 1, player 2's item copies with player 2. The contexts
// are exchanged only when the next moby wants the other one, and player 1's put back after the pass. From the
// simulation's bytes only: the same on every machine.
// (with N players: each moby's update with the nearest living player's context, ties to the lower number; the hero
// mobys and player 1's items with player 1, each player's item copies with it; a change from player j to k goes
// through player 1: docs/multi-hero-n.md)
bool hero_alive_pos(int number, float p[3]) {
    // (the hero in place reads from EE memory; player 1, when another is in place, from that player's context slot,
    // which holds player 1's bytes then; any other from its own slot)
    const bool in_place = number == g.upd_player;
    uint8_t respawn;
    int32_t health;
    if (in_place) {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        respawn = static_cast<uint8_t>(lbu(kPlayerHero + 0x20b1));
        health = lw(kPlayerHero + 0x22a8);
        for (int k = 0; k < 3; ++k) p[k] = u2f(lwu(kPlayerHero + (kHeroPosX - kHero) + 4u * k));
#else
        respawn = static_cast<uint8_t>(lbu(kHero + 0x20b1));
        health = lw(kHero + 0x22a8);
        for (int k = 0; k < 3; ++k) p[k] = u2f(lwu(kHeroPosX + 4u * k));
#endif
    } else {
        const Player* slot = player(number == 1 ? g.upd_player : number);
        if (slot == nullptr || !slot->placed_now()) return false;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        const uint8_t* const h = slot_hero(*slot);
#else
        const std::vector<uint8_t>& h = slot->ctx[1];
#endif
#if defined(__WIIU__)
        respawn = h[ee_host_byte(0x20b1)];
#else
        respawn = h[0x20b1];
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        std::memcpy(&health, h + 0x22a8, 4);
        std::memcpy(p, h + (kHeroPosX - kHero), 12);
#else
        std::memcpy(&health, h.data() + 0x22a8, 4);
        std::memcpy(p, h.data() + (kHeroPosX - kHero), 12);
#endif
    }
    return respawn == 0 && health > 0;
}

int hero_alive_dist(int number, uint32_t m, float* d2) {
    float p[3];
    if (!hero_alive_pos(number, p)) return 0;
    const float dx = u2f(lwu(m + 0x10)) - p[0], dy = u2f(lwu(m + 0x14)) - p[1], dz = u2f(lwu(m + 0x18)) - p[2];
    *d2 = dx * dx + dy * dy + dz * dz;
    return 1;
}
// The hold (docs/multi-hero-n.md 27). An object of the world that begins a scripted scene without a game mode (Novalis's bomber
// at the bridge, the scripted camera's trigger, the Blarg scientist, the Umbris lifts, the Rilgar water monster..) puts the
// hero in state 0x72 from its update, runs its own timer / script, and gives the release (hero_set_state(0) / hero_enter_idle,
// the scripted camera's end) from its update some frames later. Each of those calls goes to "the hero" of whichever context
// is in place, the nearest player's at that frame: when another player was nearer at the end, the release went to him and the
// held one stayed in 0x72 for good (Daino's online game of 17/12). Nothing in the hero's block names the holder, so it is
// remembered here: the moby whose update turned the in-place hero's state into 0x72 keeps running in that player's context
// until his state leaves 0x72
constexpr int32_t kHeroHeld = 0x72;
constexpr uint32_t kHeroStateAt = offsetof(Hero, state);
// the state of player `number`'s hero by where its bytes are now (-1: not there)
int32_t hero_state_of(int number) {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (number == g.upd_player) return lw(kPlayerHero + kHeroStateAt);
#else
    if (number == g.upd_player) return lw(kHero + kHeroStateAt);
#endif
    const Player* slot = player(number == 1 ? g.upd_player : number);  // (player 1's bytes lie in the slot of the one in place)
    if (slot == nullptr || !slot->placed_now()) return -1;
    int32_t s;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    std::memcpy(&s, slot_hero(*slot) + kHeroStateAt, 4);
#else
    std::memcpy(&s, slot->ctx[1].data() + kHeroStateAt, 4);
#endif
    return s;
}
const State::Hold* hold_of(uint32_t m) {
    for (const State::Hold& h : g.holds)
        if (h.moby == m) return &h;
    return nullptr;
}
// a moby that may hold a hero: not the heroes, their items and jets (those are always with their owner)
bool hold_bindable(uint32_t m) {
    if (m == 0 || m == lwu(OV(0x0015ffd8)) || is_jet(m)) return false;
    for (const Player& p : g.ex)
        if (m == p.moby) return false;
    for (size_t i = 0; i < kItemWords; ++i)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        if (lwu(kPlayerHero + item_word(i)) == m) return false;
#else
        if (lwu(kHero + item_word(i)) == m) return false;
#endif
    for (const Player& p : g.ex)
        if (p.placed_now() && ctx_item_named(p, m)) return false;
    return true;
}
// the holds of player `number` dropped (he left, was placed again, rejoined)
void holds_drop_player(int number, const char* why) {
    g.outside_zone[number - 1] = 0;
    g.activities.release(rac::net::coop_player_id(number));
    for (size_t i = 0; i < g.holds.size();) {
        if (g.holds[i].player != number) {
            ++i;
            continue;
        }
        std::fprintf(stderr, "[multihero] game frame %llu: hold of moby 0x%x dropped: player %d %s\n", g.game_frame, g.holds[i].moby,
                     number, why);
        g.holds.erase(g.holds.begin() + static_cast<std::ptrdiff_t>(i));
    }
}
// called before each moby update, with the context of the previous one still in place: a hold ended by his state, a hold
// begun by the previous moby's update (the in-place hero went into 0x72 during it). From the simulation's bytes only
void hold_note() {
    const uint32_t prev = g.hold_prev;
    g.hold_prev = 0;
    if (g.on != 1) return;
    for (size_t i = 0; i < g.holds.size();) {
        const State::Hold h = g.holds[i];
        const int32_t s = hero_state_of(h.player);
        if (s == kHeroHeld) {
            ++i;
            continue;
        }
        std::fprintf(stderr,
                     "[multihero] game frame %llu: player %d's hold by moby 0x%x (class %d) released after %llu frames (state now 0x%x): "
                     "the moby is the nearest player's again\n",
                     g.game_frame, h.player, h.moby, static_cast<int>(lh(h.moby + 0xa6)), g.game_frame - h.since,
                     static_cast<unsigned>(s));
        g.holds.erase(g.holds.begin() + static_cast<std::ptrdiff_t>(i));
    }
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (prev == 0 || g.hold_pre == kHeroHeld || lw(kPlayerHero + kHeroStateAt) != kHeroHeld || !hold_bindable(prev) || hold_of(prev) != nullptr)
#else
    if (prev == 0 || g.hold_pre == kHeroHeld || lw(kHero + kHeroStateAt) != kHeroHeld || !hold_bindable(prev) || hold_of(prev) != nullptr)
#endif
        return;
    const uint64_t loads = lvd::registry_loads();
    if (g.holds.empty()) g.holds_loads = loads;
    g.holds.push_back({prev, g.upd_player, g.game_frame});
    std::fprintf(stderr,
                 "[multihero] game frame %llu: moby 0x%x (class %d) put player %d's hero in the hold (state 0x72): it runs in that "
                 "player's context until he is released\n",
                 g.game_frame, prev, static_cast<int>(lh(prev + 0xa6)), g.upd_player);
}
// These classes switch to state 2 when the actor commits to boarding or
// teleporting. At this point the ship pointer may still be null for a full
// fade. The player in place is authoritative until the sequence finishes.
bool fighter(int cls) {
    switch (cls) {
    case 1242: return lw(0x15ed84) == 11;
    case 69: return lw(0x15ed84) == 13;
    case 1379: return lw(0x15ed84) == 17;
    default: return false;
    }
}
bool transporter(int cls) { return cls == 1135 || (cls == 318 && lw(0x15ed84) == 11); }

uint32_t activity_fade(uint32_t m) {
    return lwu(m + 0x78) + (lh(m + 0xa6) == 69 ? 0x7cu : 0x130u);
}

void visibomb_zones(uint32_t m) {
    bool draw = false;
    for (int n = 1; n <= kMaxPlayers; ++n) {
        auto& outside = g.outside_zone[n - 1];
        if (!players_placed(n) || hero_state_of(n) != 0x1d) {
            outside = 0;
            continue;
        }
        players_run_as(n, [&] {
            uint32_t bomb = hero_view().word_1fe0;
            if (!is_moby(bomb, lwu(OV(0x15ffd8)), lwu(OV(0x15ffe0))) ||
                lh(bomb + 0xa6) != 0xac || lbu(bomb + 0x20) >= 0xfd) bomb = 0;
            draw |= class832_check(m, bomb, outside);
        });
    }
    sw(lwu(m + 0x78) + 0x140, g.outside_zone[0]);
    if (draw) draw_callback_add(class832_draw_addr(), m);
}

bool transfer_actor(uint32_t from, uint32_t to) {
    const auto actor = rac::net::coop_player_id(g.upd_player);
    if (!g.activities.retarget(actor, from, to)) return false;
    std::printf("[actor] player=%d class=%d arrived\n", g.upd_player, int(lh(from + 0xa6)));
    return true;
}

void interaction_end() {
    const uint32_t m = std::exchange(g.interaction, 0u);
    if (!m) return;
    const auto actor = rac::net::coop_player_id(g.upd_player);
    const int state = lbu(m + 0x20);
    const bool flight = fighter(lh(m + 0xa6));
    if (flight) sw(OV(0x0015f3fc), g.fade_before);
    if (state == 2 && (g.before_state == 1 || g.before_state == 6) &&
        g.activities.start(actor, m, flight ? rac::Audience::owner : rac::Audience::everyone))
        std::printf("[actor] player=%d class=%d started\n", g.upd_player, int(lh(m + 0xa6)));
    if (g.activities.owner(m) != actor) return;
    // The original glow callback wrote the first hero's hidden bit after
    // drawing. Apply its threshold once in the traveller's simulation step.
    if (!flight && (g.before_state == 3 || g.before_state == 4)) {
        const auto radius = lwc1(lwu(m + 0x78) + (lh(m + 0xa6) == 318 ? 0x3c : 0x34));
        hero_view().byte_20a5 = state != 1 && radius < u2f(0x3f266666u);
    }
    if (state == 0 || state >= 0xfd || (!flight && state != 2 && state != 3 && state != 4) ||
        (flight && (state == 1 || state == 9) && !lwu(activity_fade(m)))) {
        std::printf("[actor] player=%d class=%d released state=%d\n", g.upd_player, int(lh(m + 0xa6)), state);
        g.activities.release(actor);
    }
}

int nearest_player(uint32_t m) {
    const uint32_t m0 = lwu(OV(0x0015ffd8));
    if (m == m0) return 1;
    for (const Player& p : g.ex)
        if (m == p.moby) return 1;
    const int cls = lh(m + 0xa6);
    if (const int rider = race::route(m, cls)) return rider;
    if (const int shooter = duel::route(m, cls)) return shooter;  // (a duel's shot stays its shooter's, near another player too)
    if (fighter(cls) || transporter(cls)) {
        if (auto owner = g.activities.owner(m)) return rac::net::coop_player_of(*owner);
        if (transporter(cls)) {
            // A nearby passenger may be closer to the centre than the hero
            // actually standing on the pad.
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            if (lwu(kPlayerHero + 0x2fc) == m) return g.upd_player;
#else
            if (lwu(kHero + 0x2fc) == m) return g.upd_player;
#endif
            for (const Player& p : g.ex) {
                if (!p.placed_now()) continue;
                uint32_t floor;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
                std::memcpy(&floor, slot_hero(p) + 0x2fc, 4);
#else
                std::memcpy(&floor, p.ctx[1].data() + 0x2fc, 4);
#endif
                if (floor == m) return p.number == g.upd_player ? 1 : p.number;
            }
        }
    }
    if (cls == 1451) {  // (Quartu's Giant Clank pad: the hero in Giant Clank first, so it can leave with another hero on the pad)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        if (lbu(kPlayerHero + offsetof(Hero, form)) == 2) return g.upd_player;
#else
        if (lbu(kHero + offsetof(Hero, form)) == 2) return g.upd_player;
#endif
        for (const Player& p : g.ex)
#if defined(__WIIU__)
            if (p.placed_now() && !p.gone && slot_hero(p)[ee_host_byte(offsetof(Hero, form))] == 2) return p.number == g.upd_player ? 1 : p.number;
#else
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            if (p.placed_now() && !p.gone && slot_hero(p)[offsetof(Hero, form)] == 2) return p.number == g.upd_player ? 1 : p.number;
#else
            if (p.placed_now() && !p.gone && p.ctx[1][offsetof(Hero, form)] == 2) return p.number == g.upd_player ? 1 : p.number;
#endif
#endif
    }
    if (const State::Hold* h = hold_of(m)) return h->player;  // (his hold's: its begin, timer and release in one context; hold_note frees it)
    for (size_t i = 0; i < kItemWords; ++i)  // (an item: its hero's, by the hero blocks as they are now)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        if (lwu(kPlayerHero + item_word(i)) == m) return g.upd_player;
#else
        if (lwu(kHero + item_word(i)) == m) return g.upd_player;
#endif
    for (const Player& p : g.ex)
        if (p.placed_now() && ctx_item_named(p, m)) return p.number == g.upd_player ? 1 : p.number;  // (the one in place: player 1's bytes)
    if (is_jet(m)) {
        const Player* p = player(jet_owner(m));
        return p != nullptr && p->placed_now() ? p->number : 1;
    }
    if (lh(m + 0xa6) == 0xac) {  // (a Visibomb in flight: its hero steers it, and names it at +0x1fe0)
        constexpr uint32_t kRocket = offsetof(Hero, word_1fe0);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        if (lwu(kPlayerHero + kRocket) == m) return g.upd_player;
#else
        if (lwu(kHero + kRocket) == m) return g.upd_player;
#endif
        for (const Player& p : g.ex) {
            uint32_t v;
            if (!p.placed_now()) continue;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            std::memcpy(&v, slot_hero(p) + kRocket, 4);
#else
            std::memcpy(&v, p.ctx[1].data() + kRocket, 4);
#endif
            // (the slot of the player in place holds player 1's bytes)
            if (v == m) return p.number == g.upd_player ? 1 : p.number;
        }
    }
    float best = 0.0f;
    int want = hero_alive_dist(1, m, &best) ? 1 : 0;
    for (const Player& p : g.ex) {
        float d = 0.0f;
        if (!p.placed_now() || !hero_alive_dist(p.number, m, &d)) continue;
        if (want == 0 || d < best) want = p.number, best = d;
    }
    return duel::claim(m, cls, want == 0 ? 1 : want);
}
// the context of player `want` in place for the moby pass (through player 1)
void upd_switch_between(int want);
void upd_switch(int want) {
    // (after a pass that left parts where they were: the small change first, or each of them would come to the player in place only to go back)
    if (want != g.upd_player && g_player_parts_away != 0) upd_switch_between(want);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    whole_settle();
#else
    parts_settle();
#endif
    if (want == g.upd_player) return;
    if (Player* p = player(g.upd_player)) swap_player(*p);
    if (Player* p = player(want)) swap_player(*p);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    g.upd_player = g.hero_in = want;
#else
    g.upd_player = want;
#endif
    std::fill(std::begin(g.parts_in), std::end(g.parts_in), want);
}
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// ... between two mobys' updates: player_parts.h's parts stay whose they are until one is asked for, the hero's block for the whole pass
#else
// ... between two mobys' updates: player_parts.h's parts stay whose they are until one is asked for
#endif
void upd_switch_between(int want) {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (parts_mode() != 1) return upd_switch(want);
#else
    if (parts_mode() == PartsMode::kWhole || parts_mode() == PartsMode::kCensus) return upd_switch(want);
#endif
    if (want == g.upd_player) return;
    if (Player* p = player(g.upd_player)) swap_player(*p, false);
    if (Player* p = player(want)) swap_player(*p, false);
    g.upd_player = want;
    uint32_t away = 0;
    for (int k = 0; k < kPlayerParts; ++k) away |= g.parts_in[k] != want ? 1u << k : 0u;
    g_player_parts_away = away;
#if defined(__WIIU__)
    hero_point();
#else
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    g.hero_in = want;
#endif
#endif
}
// S4, the Vendor (docs/multi-hero-n.md 12.22). A Vendor opens from inside a context: the Vendor moby's update (run with
// the nearest player's context in place, 36) when that player presses at it, or a hero's own frame (its PDA). The
// screens' start then reads and writes that context: the item list from its inventory, its hero held, its camera made
// the screens'. So the whole Vendor (game mode 5) runs with the opener's context in place: its bolts pay, its inventory
// gets the weapons, its pad (pad 1 reads its packet, as for the pause menu) moves the cursor. Between frames that
// player's context stays in place (g.upd_player says whose is, as in the moby pass: player 1's bytes in its slot); at the
// first hook back in play player 1's comes back. From the game mode and the contexts only: the same on every machine
// The same for a scene (docs/multi-hero-n.md 12.24, multi-hero.md 37's open case): a trigger the nearest player walked
// into, or a hero's own frame, starts it with that player's context in place, and `cutscene_start` holds that hero and
// makes that camera the scene's. The scene (game mode 2 or 6) then runs in that context: that player is the scene's hero
// (the others parked, 37), pad 1 its packet (Start skips). Back in play, player 1, if more than 8 units from it, is put
// beside it (as after a scene, 37, roles exchanged: player 1 keeps its health), then player 1's context comes back; the
// others follow at their next play frame (after_scene, beside player 1, now beside the scene's hero)
bool moment_mode(int32_t mode) { return mode == 5 || mode == 2 || mode == 6; }
// The scripted camera's moby (uid 5) is one for the whole world, not in a context: its pvars +0x80 (the position) and +0x90 (the
// target) are what a held player's scripted camera follows, and a Vendor writes them every frame for its own screens. While a
// hold is on, they are kept when another player's Vendor or scene begins and put back when it ends (docs/multi-hero-n.md 27.4)
uint32_t scripted_pvars() {
    const uint32_t u = moby_table_find_by_uid(5);
    return u == 0 ? 0 : lwu(u + 0x70);
}
void scripted_keep() {
    g.uid5_kept.clear();
    if (g.holds.empty()) return;
    const uint32_t pv = scripted_pvars();
    if (pv == 0) return;
    g.uid5_kept.resize(0x20);
    for (uint32_t k = 0; k < 0x20; k += 4) {
        const uint32_t v = lwu(pv + 0x80 + k);
        std::memcpy(g.uid5_kept.data() + k, &v, 4);
    }
}
void scripted_put_back() {
    if (g.uid5_kept.size() != 0x20) return;
    const uint32_t pv = scripted_pvars();
    if (pv != 0 && !g.holds.empty()) {
        for (uint32_t k = 0; k < 0x20; k += 4) {
            uint32_t v;
            std::memcpy(&v, g.uid5_kept.data() + k, 4);
            sw(pv + 0x80 + k, v);
        }
        std::fprintf(stderr, "[multihero] game frame %llu: the scripted camera's pvars put back for the held player\n", g.game_frame);
    }
    g.uid5_kept.clear();
}
bool private_scene();  // (below)
void movie_origin_note(int who);  // (F7 part 5, below)
void vendor_begin(int number) {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    whole_settle();
#else
    parts_settle();
#endif
    const int32_t mode = lw(OV(0x0015f5c4));
    g.vendor_player = number;
    g.moment_scene = mode != 5;
    g.moment_live = g.moment_scene && private_scene();
    scripted_keep();
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    g.upd_player = g.hero_in = number;  // (from a hero's own frame: his context is the one in place, whole, and was not said to be)
#else
    g.upd_player = number;
#endif
    std::fill(std::begin(g.parts_in), std::end(g.parts_in), number);
    g.menu_player = number;  // (pad 1 its packet until play again, players_pad)
    g.menu_open = true;
    g.menu_wait = 0;
    std::fprintf(stderr, "[multihero] game frame %llu: player %d %s: its context in place until play again\n", g.game_frame, number,
                 g.moment_scene ? "started a scene" : "opened the Vendor");
}
// the pause menu an extra player's Start opened: run as the Vendor, with that player's context in place until play again.
// With player 1's, an item chosen in it went to player 1's hero (Daino's crash of 12/12). At the menu's first frame,
// before it keeps the worn items and the camera it puts back at its close
void menu_context_in(Player& p) {
    if (g.vendor_player != 0 || g.upd_player != 1 || g_inside || !p.placed_now()) return;
    upd_switch(p.number);
    g.vendor_player = p.number;
    g.moment_scene = false;
    g.moment_live = false;
    if (!race::participating(p.number) && lw(0x00141660) == 0x24) sw(0x00141660, 0);  // (as menu_open does for player 1: the hoverboard)
}
// a choice in the pause menu that leaves the game (g_menu_leave_hook). In local split screen player 1's only (Daino,
// 12/12), and the host's over the network; with player 1's context back first: what is loaded goes in place
bool menu_leave_hook() {
    if (g.on != 1 || g.vendor_player == 0) return true;
    if (players_local_count() >= 2 && g.menu_player != 0) {  // (0: player 1 took the menu over, players_pad)
        std::fprintf(stderr, "[multihero] game frame %llu: player %d's choice leaves the game: player 1's only\n", g.game_frame, g.vendor_player);
        return false;
    }
    // (over the network too, 14/12: the host's game is saved, loaded and left by the host; a guest's Quit Game leaves it for him
    // alone: mp_menu_quit, before this)
#ifdef RAC1_NET_LOBBY  // (a build without the network has no net_play.cpp)
    if (players_local_count() < 2 && net_play_active() && g.vendor_player >= 2) return false;
#endif
    g.vendor_player = 0;
    upd_switch(1);
    constexpr OvConst<0x001b9cf0u> MS{};  // (the menu's state: what it puts back, player 1's)
    for (uint32_t k = 0; k < 4; ++k) sw(MS + 0x30 + k * 4, lwu(0x00141660 + k * 4));
    camera_view().position.copy_to_ee(MS + 0x40);
    camera_view().angles.copy_to_ee(MS + 0x50);
    menu_camera_set();
    return true;
}
// the pause menu driven by a split screen's player other than the first (pause_menu.cpp's g_menu_guest_hook): over the
// network each player's menu is still whole (Daino, 12/12: to be thought about later)
bool menu_guest_hook() { return g_menu_room || (g.on == 1 && g.menu_player != 0 && players_local_count() >= 2 && lw(OV(0x0015f5c4)) == 3); }
void menus_updated();  // (the split screen's menus, below)
int menus_view_kind(int v);
bool menus_view(int v, bool begin);
void menus_end();
void vendor_end_check() {
    if (g.vendor_player == 0 || g_inside) return;
    if (lw(OV(0x0015f5c4)) != 0) return;  // (a weapon's demo scene from the Vendor: still the Vendor's; back to 5 after)
    Player* const p = player(g.vendor_player);
    bool moved = false;
    // (F7, 15.14: a scene played in the world leaves everyone where they are, as the others played on through it)
    if (g.scene_gather && g.moment_scene && !g.moment_live && p != nullptr && p->ctx[1].size() == kHeroSize) {  // (player 1 beside the scene's hero)
        float far2 = 0.0f;
        for (int k = 0; k < 3; ++k) {
            float a;
            std::memcpy(&a, p->ctx[1].data() + (kHeroPosX - kHero) + 4 * k, 4);
            const float d = a - u2f(lwu(kHeroPosX + 4u * k));
            far2 += d * d;
        }
        if (far2 > 8.0f * 8.0f) {
            int32_t health;
            std::memcpy(&health, p->ctx[1].data() + 0x22a8, 4);
            revive_ctx_from_place(*p, true);
            std::memcpy(p->ctx[1].data() + 0x22a8, &health, 4);
            moved = true;
        }
    }
    std::fprintf(stderr, "[multihero] game frame %llu: player %d's %s ended: player 1's context back%s\n", g.game_frame,
                 g.vendor_player, g.moment_scene ? "scene" : g.movie_ctx ? "movie" : "menu or Vendor",
                 moved ? " (player 1 put beside it)" : g.moment_live ? " (in the world: player 1 stays where it is)" : " (player 1 stays where it is)");
    g.vendor_player = 0;
    g.moment_scene = false;
    g.moment_live = false;
    g.movie_ctx = false;
    scripted_put_back();
    upd_switch(1);
}
// testing (RAC1_NET_RING, multi-hero-n.md 14.14-14.16): every collision query (g_coll_query_hook, +1 each) charged by
// tick (the last 128) to (the query's kind, the moby whose update the moby pass runs or -1, the player whose frame or
// context runs, the call chain of 3 frames as offsets in their module); printed with the ring. (The counter 0x173e50 is
// in the player contexts, so differences of it across a context change mean nothing: 14.15.)
uint32_t g_query_tick = ~0u, g_query_moby = 0;
bool g_query_on = false;
struct QuerySite {
    uintptr_t f[3];
    int player;
    int kind;
    int moby;  // (index, -1 outside the moby pass)
    uint32_t count;
};
struct QuerySites {
    uint32_t tick = ~0u;
    std::vector<QuerySite> sites;
};
QuerySites g_sites[128];
int g_vendor_asked = 0;  // (this machine's player's own Vendor asked for in the world: 1 a Vendor's, 2 its PDA's)
int g_frame_player = 0;  // (the extra player whose frame runs, extra_heroes; 0 none)
// The players' bodies (SessionFix::kPlayerBodies; Daino, 26/12). Clank stops at another Clank because his class has a
// collision mesh, which the hero's capsule meets; Ratchet's has none, so two Ratchets walked through each other. A mesh for
// him would be met by every other query too (shots, enemies, cameras), so his body is only this: where the hero's move ends,
// before its walls are resolved, a hero does not end nearer another one than it was, inside their two radii. Who walks into a
// standing player stops, who stands is not moved. Two that overlap already (an arrival, a respawn, a scene's end) drift apart
// by kBodiesEase a frame, on their feet only where there is floor. The walls have the last word. Nothing is hurt
constexpr float kBodiesReach = 0.8f, kBodiesHeight = 1.0f, kBodiesEase = 0.03f;  // (reach: of the two radii together)
#if defined(__WIIU__)
// (a field of a hero's block, read in the RAM or in a context's copy of it: a machine that keeps the RAM's words in its own
// order has a byte or a halfword elsewhere in its word, wire_le.h)
template <typename T>
T block_field(const Hero& h, const T& field) {
    const auto* const block = reinterpret_cast<const uint8_t*>(&h);
    const auto at = static_cast<size_t>(reinterpret_cast<const uint8_t*>(&field) - block);
    T v;
    std::memcpy(&v, block + (kWireSwapWords && sizeof(T) < 4 ? at ^ (4 - sizeof(T)) : at), sizeof v);
    return v;
}
#endif
bool has_body(const Hero& h, int n) {
#if defined(__WIIU__)
    const auto of = [&h](const auto& field) { return block_field(h, field); };
    return h.health > 0 && !of(h.respawn) && of(h.form) < 2 && !of(h.move_mode) && !of(h.half_308) && !of(h.swinging) && !of(h.byte_20ac) &&
           (of(h.form) != 0 || !h.ridden_moby) && h.state != 0x28 && h.state != 0x2c && h.state != 0x1d && h.state != 0x32 &&
           !g.activities.current(rac::net::coop_player_id(n));
#else
    return h.health > 0 && !h.respawn && h.form < 2 && !h.move_mode && !h.half_308 && !h.swinging && !h.byte_20ac && (h.form != 0 || !h.ridden_moby) &&
           h.state != 0x28 && h.state != 0x2c && h.state != 0x1d && h.state != 0x32 && !g.activities.current(rac::net::coop_player_id(n));
#endif
}
void player_bodies() {
    if (g.on == 0 || g.ex.empty() || lw(OV(0x0015f5c4)) != 0 || !session_fix(SessionFix::kPlayerBodies)) return;
    const int me = g_frame_player != 0 ? g_frame_player : g.upd_player;
    const Hero& mine = *static_cast<const Hero*>(ee_ram_ptr(kHero));
    const uint32_t moby = mine.moby;
    if (moby == 0 || !has_body(mine, me)) return;
    for (int n = 1; n <= static_cast<int>(kMaxPlayers); ++n) {
        if (n == me) continue;
        // (player 1's context is in the slot of the one whose frame this is)
        const Player* const slot = player(n == 1 ? me : n);
        if (slot == nullptr || !slot->placed_now() || slot->gone || slot->ctx[1].size() != kHeroSize) continue;
        const Hero& other = *reinterpret_cast<const Hero*>(slot->ctx[1].data());
#if defined(__WIIU__)
        if (!has_body(other, n) || (block_field(mine, mine.form) != 0 && block_field(other, other.form) != 0)) continue;  // (two Clanks: their own meshes)
#else
        if (!has_body(other, n) || (mine.form != 0 && other.form != 0)) continue;  // (two Clanks: their own meshes)
#endif
        const Vec4 pos = hero_view().pos.ref();
        if (!(abs_f(pos.z - other.pos.z) < kBodiesHeight)) continue;
        float dx = pos.x - other.pos.x, dy = pos.y - other.pos.y;
        const float reach = (mine.radius + other.radius) * kBodiesReach;
        const float now = std::sqrt(dx * dx + dy * dy);
        if (!(now < reach)) continue;
        const float bx = lwc1(moby + 0x10) - other.pos.x, by = lwc1(moby + 0x14) - other.pos.y;  // (where its last frame ended)
        const float before = std::sqrt(bx * bx + by * by);
        if (now < 0.01f) dx = me < n ? 1.f : -1.f, dy = 0.f;  // (one on the other exactly: each its own way)
        else dx /= now, dy /= now;
        const auto at = [&](float d) { return Vec4{other.pos.x + dx * d, other.pos.y + dy * d, pos.z, pos.w}; };
        float want = std::min(reach, before);
        const Vec4 eased = at(std::min(reach, before + kBodiesEase));
        Vec4 a{eased.x, eased.y, eased.z + .65f, 1.f}, b{eased.x, eased.y, eased.z - .65f, 1.f};
#if defined(__WIIU__)
        if (block_field(mine, mine.half_30e) || segment_collide_v(a, b, 2, moby, nullptr)) want = std::min(reach, before + kBodiesEase);
#else
        if (mine.half_30e || segment_collide_v(a, b, 2, moby, nullptr)) want = std::min(reach, before + kBodiesEase);
#endif
        if (!(now < want)) continue;
        const Vec4 to = at(want);
        hero_view().pos.x = to.x;
        hero_view().pos.y = to.y;
    }
}
// testing: RAC1_MULTIHERO_BODIES=1: at player 2's frame 60 player 1 is put on open ground of Novalis; once it has walked
// 4 units there (its pad's script), player 2 is put 3 units in front of it; 150 frames later exactly on player 1. Their distance every 5 frames since the first
void bodies_replay() {
    static const bool on = std::getenv("RAC1_MULTIHERO_BODIES") != nullptr;
    if (!on || g.ex.empty() || !g.ex.front().placed_now() || lw(OV(0x0015f5c4)) != 0) return;
    static float from[2] = {}, last[2] = {};
    static unsigned long long met = 0;
    const auto frame = g.ex.front().since_place;
    float a[3] = {}, b[3] = {};
    if (frame < 60 || !hero_alive_pos(1, a) || !hero_alive_pos(2, b)) return;
    if (frame == 60) {
        const int before = g.upd_player;
        upd_switch(1);
        const auto sp = ee_stack_alloc(32);
        write_pose(sp, SpawnPose{166.f, 138.3f, 60.05f, 3.14159f});
        hero_place(sp, sp + 16, -1, 1);
        ee_stack_free(32);
        upd_switch(before);
        from[0] = 166.f, from[1] = 138.3f;
        return;
    }
    if (met == 0 && std::hypot(a[0] - from[0], a[1] - from[1]) > 4.f && std::hypot(a[0] - last[0], a[1] - last[1]) > .08f) met = frame;
    last[0] = a[0], last[1] = a[1];
    if (met == 0) return;
    const auto since = frame - met;
    if (since == 0 || since == 150) {
        const int before = g.upd_player;
        upd_switch(1);
        SpawnPose at = current_pose();
        upd_switch(2);
        if (since == 0) at[0] += 3.f * std::cos(at[3]), at[1] += 3.f * std::sin(at[3]);
        const auto sp = ee_stack_alloc(32);
        write_pose(sp, at);
        hero_place(sp, sp + 16, -1, 1);
        ee_stack_free(32);
        upd_switch(before);
        if (!hero_alive_pos(2, b)) return;
    }
    if (since % 5 == 0 && since < 400)
        std::printf("[bodies] since=%llu distance=%.3f hero1=%.2f,%.2f,%.2f hero2=%.2f,%.2f,%.2f radius=%.3f\n",
                    since, std::hypot(a[0] - b[0], a[1] - b[1]), a[0], a[1], a[2], b[0], b[1], b[2], float(hero_view().radius));
}

void coll_query_hook(int kind) {
    if (g_query_tick == ~0u) return;
    const uint32_t m0 = lwu(OV(0x0015ffd8));
    const int moby = g_query_moby != 0 && g_query_moby >= m0 ? static_cast<int>((g_query_moby - m0) / kMobySize) : -1;
    QuerySite q{{0, 0, 0}, g_frame_player != 0 ? g_frame_player : -g.upd_player, kind, moby, 1};
#ifdef RAC1_QUERY_BACKTRACE
    void* bt[5];
    const int n = backtrace(bt, 5);
    for (int i = 2; i < n && i < 5; ++i) {
        Dl_info di;
        q.f[i - 2] = dladdr(bt[i], &di) != 0 ? reinterpret_cast<uintptr_t>(bt[i]) - reinterpret_cast<uintptr_t>(di.dli_fbase)
                                             : reinterpret_cast<uintptr_t>(bt[i]);
    }
#endif
    QuerySites& t = g_sites[g_query_tick % 128];
    if (t.tick != g_query_tick) t.tick = g_query_tick, t.sites.clear();
    for (QuerySite& x : t.sites)
        if (x.player == q.player && x.kind == q.kind && x.moby == q.moby && x.f[0] == q.f[0] && x.f[1] == q.f[1] &&
            x.f[2] == q.f[2]) {
            ++x.count;
            return;
        }
    t.sites.push_back(q);
}

// (the moby whose update runs next, 0 at the pass's end; a moby that updates others inside its own update is not seen:
// their queries stay charged to it)
void query_charge(uint32_t next) {
    if (g_query_on) g_query_moby = next;
}

// F4c (docs/multiplayer-modes.md 14.5): the ship's boarding (0x15f630, read at the next frame's start, game_frame.cpp) is
// asked by a moby's update; the hook runs before each update and at the pass's end, so the context in place then is the
// one the previous update ran with: its player is the boarder. Simulation bytes only: the same on every machine
void board_note() {
    const bool f = lw(OV(0x0015f630)) != 0;
    if (f && !g.board_was) g.boarder = g.upd_player;
    if (!f) g.boarder = 0;
    g.board_was = f;
}

// RAC1's camera scripts and movies share the same audience rule. Only
// a manually requested conversation outside the prologue and finale is
// private. An automatic event or direct script is visible to the room.
rac::Audience scene_audience() {
    const auto level = lw(0x15ed84);
    if (level == 0 || level == 18) return rac::Audience::everyone;
    const auto talk = OV(0x00179100);
    const auto script = lwu(talk + 0xc);
    if (script && lwu(talk + 8) && !lbu(script + 8)) return rac::Audience::owner;
    return rac::Audience::everyone;
}
rac::PlayerFocus scene_focus() {
    return {rac::net::coop_player_id(g.vendor_player ? g.vendor_player : 1), scene_audience()};
}
void expire_view_requests() {
    // These are one-frame requests. The renderer clears only the view
    // it drew, and its changes are undone. Expire for every hero alike.
    for (size_t i = 0; i < kCount; ++i) {
        if ((kList[i].lo != 0x15f608 && kList[i].lo != 0x15f458) || !g.at[i]) continue;
        sw(g.at[i], 0);
        for (auto& p : g.ex) if (p.ctx[i].size() >= 4) std::fill_n(p.ctx[i].begin(), 4, 0);
    }
}

const char* contact_test() {
    static const char* test = std::getenv("RAC1_MULTIHERO_CONTACT");
    return test;
}

// A replay checks the game's actual hit record or arrival coordinates.
void trace_contact(PlayerContact kind, uint32_t m, int n, int original, uint32_t before) {
    bool applied;
    uint32_t ease = 0;
    if (kind == PlayerContact::Wall) {
        const auto hit = sub_0025a420(hero_view().moby, 0x10001, 1);
        applied = hit && lwu(hit + 0x20) == m;
    } else {
        ease = lwu(L10_ADDR(0x001618a8));
        if (ease <= before) return;  // just ticking down
        const auto dest = lwu(OV(0x15ffd8)) + lwu(lwu(m + 0x78)) * kMobySize;
        applied = hero_view().pos.x == lwc1(dest + 0x10) && hero_view().pos.y == lwc1(dest + 0x14);
    }
    std::printf("[boundary] response player=%d class=%d form=%d scene=%d original=%d applied=%d ease=%u\n",
                n, lh(m + 0xa6), int(hero_view().form), g.scene_objects, original, applied, ease);
}

// Read only from the context holding this hero until every candidate has
// been sampled. A transfer can move the closest hero and change the camera.
bool player_contacts(PlayerContact kind, uint32_t m, uint32_t scratch, ContactResponse respond) {
    if (!g.scene_play || !any_placed() || g_inside || g.on != 1) return false;
    const int original = g.upd_player;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    const int hero_in = g.hero_in;
#endif
    const int actor = g.vendor_player ? g.vendor_player : 1;
    const auto mode = lwu(OV(0x15f5c4));
    if (!g.scene_objects && mode != 0) return false;
    static const size_t ease = range_of(kOrxonEase);
    rac::for_each_contact<kMaxPlayers>([&](rac::PlayerId id) {
        const int n = rac::net::coop_player_of(id);
        if (g.scene_objects && n == actor) return false;
        if (const auto* p = player(n); p && p->gone) return false;
        float pos[3];
        if (!hero_alive_pos(n, pos)) return false;
        const Player* slot = n == original ? nullptr : player(n == 1 ? original : n);
        if (kind == PlayerContact::Wall) {
            if (!slot) return hero_view().word_23c.as<uint32_t>() == m;
            uint32_t wall;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            std::memcpy(&wall, slot_hero(*slot) + offsetof(Hero, word_23c), sizeof wall);
#else
            std::memcpy(&wall, slot->ctx[1].data() + offsetof(Hero, word_23c), sizeof wall);
#endif
            return wall == m;
        }
        // Keep ticking this hero's own camera on every pad update. Otherwise
        // reject distant heroes before swapping. The pad tests the exact radius.
        uint32_t left = 0;
        if (!slot) left = lwu(L10_ADDR(0x001618a8));
        else if (slot->ctx[ease].size() == sizeof left) std::memcpy(&left, slot->ctx[ease].data(), sizeof left);
        return left != 0 || (lw(lwu(m + 0x78)) != -1 &&
                            std::abs(pos[0] - lwc1(m + 0x10)) <= 0.5f && std::abs(pos[1] - lwc1(m + 0x14)) <= 0.5f);
    }, [&](rac::PlayerId id) {
        const int n = rac::net::coop_player_of(id);
        upd_switch(n);
        if (g.scene_objects) sw(OV(0x15f5c4), 0);
        const bool pad = kind == PlayerContact::ClankPad;
        const auto before = pad && contact_test() ? lwu(L10_ADDR(0x001618a8)) : 0;
        respond(m, scratch);
        if (contact_test()) trace_contact(kind, m, n, original, before);
    });
    upd_switch(original);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    hero_put(hero_in);  // (the update that asked has the addresses of its hero's block)
#endif
    if (g.scene_objects) sw(OV(0x15f5c4), mode);
    return true;
}

// Dev replay: put both players at a boundary and leave the farther player
// in contact. The world's normal update owns dispatch and collision effects.
void contact_replay(bool scene) {
    const char* test = contact_test();
    if (!test || g.ex.empty() || !g.ex.front().placed_now()) return;
    const auto since = g.ex.front().since_place;
    static bool pressed[3] = {};  // (each press once: a scene holds since_place, the next frame would press again)
    if (lw(0x15ed84) == 15 && !scene &&
        ((since == 140 && !pressed[0]) || (since == 660 && !pressed[1]) || (since == 1100 && !pressed[2]))) {
        pressed[since == 140 ? 0 : since == 660 ? 1 : 2] = true;  // (1100: the visitor leaves Giant Clank)
        // (the press on the pad: Triangle in that hero's pad flags, its context in place, before the pad's update)
        const int visitor = *test == '1' ? 1 : 2;
        const int before = g.upd_player;
        upd_switch(since < 600 || since >= 1100 ? visitor : 3 - visitor);
        sw(kPad + 0x1a4, lwu(kPad + 0x1a4) | 0x10);
        std::printf("[boundary] press hero=%d mode=%d prompt=%d\n", since < 600 || since >= 1100 ? visitor : 3 - visitor, int(hero_view().form), lw(OV(0x0015f594)));
        upd_switch(before);
        return;
    }
    if (lw(0x15ed84) == 15 && !scene && (since == 80 || since == 600)) {
        // Quartu: Giant Clank's pad (class 1451): at 80 the visitor on it (its machine presses Triangle, the test's
        // RAC1_SIM_EXTRA), at 600 the other (it presses too: refused while the visitor is Giant Clank)
        const int visitor = *test == '1' ? 1 : 2;
        const int who = since == 80 ? visitor : 3 - visitor;
        uint32_t pad = 0;
        for (auto m = lwu(OV(0x15ffd8)); m < lwu(OV(0x15ffdc)) && !pad; m += kMobySize)
            if (lh(m + 0xa6) == 1451 && lwu(m + 0x78) != 0) pad = m;
        std::printf("[boundary] scene=0 level=15 pad=%x state=%d hero=%d\n", pad, pad ? int(lbu(pad + 0x20)) : -1, who);
        if (!pad) return;
        const int before = g.upd_player;
        upd_switch(who);
        hero_place(pad + 0x10, pad + 0x40, -1, 1);
        upd_switch(before);
        return;
    }
    if (scene ? g.scene_from != 0 : since != 80) return;
    const int level = lw(0x15ed84);
    if (level != 6 && level != 10) return;
    const int target = level == 6 ? 1035 : 1301;
    const int visitor = *test == '1' ? 1 : 2;
    const auto first = lwu(OV(0x15ffd8));
    uint32_t gate = 0, clank = 0;
    for (auto m = first; m < lwu(OV(0x15ffdc)); m += kMobySize) {
        const auto cls = lh(m + 0xa6);
        const auto pv = lwu(m + 0x78);
        if (!pv) continue;
        if (cls == 1061 && level == 6 && lw(pv + 0x6c) >= 0) clank = first + lwu(pv + 0x6c) * kMobySize;
        if (cls == target && !gate && lbu(m + 0x20) < 2 && (level == 6 || lw(pv) >= 0)) gate = m;
    }
    std::printf("[boundary] scene=%d level=%d gate=%x clank=%x visitor=%d\n", scene, level, gate, clank, visitor);
    if (!gate) return;
    const int before = g.upd_player;
    for (int n : {1, 2}) {
        upd_switch(n);
        if (n == visitor && !scene && clank && hero_view().form == 0) hero_mode_enter(1, 0x43, clank);
        hero_place(gate + 0x10, gate + 0x40, -1, 1);
        // The wall is solid at the outer edge. On Orxon both players are
        // inside the same source pad before the scene takes control of one.
        if (n == visitor) hero_view().pos.x = hero_view().pos.x + (level == 6 ? 1.5f : 0.25f);
        std::printf("[boundary] hero=%d form=%d moby=%x health=%d\n", n, int(hero_view().form), uint32_t(hero_view().moby), int(hero_view().health));
    }
    upd_switch(before);
}

bool scene_world(bool begin) {
    if (begin && (!g.scene_play || !any_placed())) return false;
    if (begin) {
        contact_replay(true);
        expire_view_requests();
    }
    g.scene_objects = begin;
    g_scene_busy = begin;
    return true;
}

void moby_update_hook(uint32_t m) {
    parts_census(m != 0);
    if (g.scene_objects && lw(OV(0x0015f5c4)) != 2) sw(OV(0x0015f5c4), 2);
    g.cur_moby = m;  // (a room's movie asked for now: its object, 15.19)
    query_charge(m);
    movie_origin_note(g.upd_player);  // (F7 part 5: a movie asked for by the update that ran last: its context is the movie's)
    drop_old_level();
    interaction_end();
    if (g.on == 1) board_note();
    hold_note();  // (before vendor_end_check and any switch: the previous moby's context is still in place)
    vendor_end_check();
    if (g.scene_objects && !m) {
        upd_switch(g.vendor_player ? g.vendor_player : 1);
        return;
    }
    if (m == 0) {  // (the pass's end: player 1's context back; a Vendor opened in another's context: that one stays)
        const CostScope cost(g_cost.mobys);
        if (g.vendor_player == 0 && g.upd_player != 1 && moment_mode(lw(OV(0x0015f5c4)))) vendor_begin(g.upd_player);
        upd_switch(g.vendor_player != 0 ? g.vendor_player : 1);
        return;
    }
    if (g_inside || g.on != 1 || (!g.scene_objects && lw(OV(0x0015f5c4)) != 0)) return;
    bool any = false;
    for (const Player& p : g.ex) any = any || p.placed_now();
    if (!any) return;
    const int actor = g.vendor_player ? g.vendor_player : 1;
    const int want = g.scene_objects && m == lwu(OV(0x00179100) + 8) ? actor : nearest_player(m);
    if (g.scene_objects && want != actor) sw(OV(0x0015f5c4), 0);
    if (Player* p = player(want)) ++p->target_count;
    if (want != g.upd_player) {
        const CostScope cost(g_cost.mobys);
        upd_switch_between(want);
        ++g.target_swaps;
    }
    const int cls = lh(m + 0xa6);
    if (fighter(cls) || transporter(cls)) {
        if (cls == 1242 && !g.ex.empty() && g.ex.front().since_place >= 90 && g.ex.front().since_place < 95 &&
            std::getenv("RAC1_MULTIHERO_POKITARU"))
            std::printf("[actor] fighter context=%d gap=%.2f pilot=%u triangle=%d state=%u\n", g.upd_player,
                        moby_sphere_gap(m, hero_view().moby), unsigned(inventory_view().owned[7]),
                        int(lwu(0x13cae4) & 16), int(lbu(m + 0x20)));
        g.interaction = m;
        g.before_state = lbu(m + 0x20);
        g.fade_before = lwu(OV(0x0015f3fc));
    }
    g.hold_prev = m;  // (hold_note at the next hook: did this update put the hero in place into the hold?)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    g.hold_pre = lw(kPlayerHero + kHeroStateAt);
#else
    g.hold_pre = lw(kHero + kHeroStateAt);
#endif
    if (g.isolate && is_jet(m)) class167_place(m);  // (its drawing's place is put back)
}
void jet_spawn_hook(uint32_t m) { jet_own(m, g_frame_player != 0 ? g_frame_player : 1); }

// Hide extra models in a shared shot only for the draw. Each hero keeps
// its position and runs its own frame even when watching the same shot.
bool private_scene() {
    return g.scene_play && lw(OV(0x0015f5c4)) == 2 && scene_audience() == rac::Audience::owner;
}
bool scene_mode() {
    const int32_t mode = lw(OV(0x0015f5c4));
    return (mode == 2 || mode == 6) && !private_scene();
}
struct Parked {
    std::vector<std::pair<uint32_t, uint16_t>> words;  // (EE address of +0x34, the halfword before)
} g_park;
void park_begin() {
    g_park.words.clear();
    auto hide = [&](uint32_t m) {
        g_park.words.emplace_back(m + 0x34, static_cast<uint16_t>(lhu(m + 0x34)));
        sh(m + 0x34, lhu(m + 0x34) | 1u);
    };
    for (const Player& p : g.ex) {
        if (p.moby == 0) continue;
        hide(p.moby);
        for (uint32_t m : ctx_items(p)) hide(m);
    }
}
void park_end() {
    for (auto it = g_park.words.rbegin(); it != g_park.words.rend(); ++it) sh(it->first, it->second);
    g_park.words.clear();
}
// A player in the first-person view (L1) has its hero and items hidden (+0x34 bit 0: sub_00232fe8, each frame its +0x20a5
// is set): right for its own view only. In every other player's view they are drawn: the bit cleared around that view's
// drawing, as sub_002330d0 clears it, and put back after. Only for the look camera (type 4): what else sets +0x20a5
// (ships, turrets, teleporters) hides the hero for everyone
std::vector<std::pair<uint32_t, uint16_t>> g_aim_words;  // (EE address of +0x34, the halfword before)
#if defined(__WIIU__)
std::vector<uint32_t> g_aim_mobys;  // (the mobys to show, named while the other cores copy their records: shown by aimers_show_named)
// (`name`: only that)
void aimers_show(int viewer, bool name = false) {
    g_aim_mobys.clear();
#else
void aimers_show(int viewer) {
#endif
    g_aim_words.clear();
    const uint32_t m0 = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));
    size_t view_at = kCount, records_at = kCount;
    for (size_t i = 0; i < kCount; ++i) {
        if (kList[i].lo == kCamView) view_at = i;
        if (kList[i].lo == kCamRecords) records_at = i;
    }
    if (view_at == kCount || records_at == kCount || g.at[view_at] == 0 || g.at[records_at] == 0) return;
    for (int n = 1; n <= static_cast<int>(g.ex.size()) + 1; ++n) {
        const Player* p = n == 1 ? nullptr : player(n);
        if (n == viewer || (p != nullptr && (!p->placed_now() || p->gone))) continue;
        // (a word of the player's range i: player 1's in place, another's in its context)
        auto word = [&](size_t i, uint32_t o) -> uint32_t {
            if (p == nullptr) return lwu(g.at[i] + o);
            uint32_t v = 0;
            if (o + 4 <= p->ctx[i].size()) std::memcpy(&v, p->ctx[i].data() + o, 4);
            return v;
        };
        auto hero = [&](uint32_t o) { return word(1, o); };
        auto byte = [&](uint32_t o) { return static_cast<uint8_t>(hero(o & ~3u) >> (8 * (o & 3u))); };
        const uint32_t cam = word(view_at, 0x00166e00u - kCamView) - g.at[records_at];
        if (byte(offsetof(Hero, byte_20a5)) == 0 || cam >= 48 * 0xa0 || (word(records_at, cam + 0x84) >> 16) != 4) continue;
        auto show = [&](uint32_t m) {
            if (m == m0 && p != nullptr) m = p->moby;  // (its context names its own moby by player 1's place)
#if defined(__WIIU__)
            if (name) {
                g_aim_mobys.push_back(m);
                return;
            }
#endif
            if (!is_moby(m, m0, end) || lbu(m + 0x20) >= 0xfe || (lhu(m + 0x34) & 1u) == 0) return;
            g_aim_words.emplace_back(m + 0x34, static_cast<uint16_t>(lhu(m + 0x34)));
            sh(m + 0x34, lhu(m + 0x34) & 0xfffeu);
        };
        show(hero(offsetof(Hero, rider_moby)));
        const bool pack_hidden = (hero(offsetof(Hero, half_22d8) & ~3u) >> (8 * (offsetof(Hero, half_22d8) & 2u)) & 0xffffu) != 0;
        for (uint32_t k = 0; k < 7; ++k) {
            const uint32_t slot = offsetof(Hero, slots) + k * static_cast<uint32_t>(sizeof(HeroSlot));
            if (k == 3 && pack_hidden) continue;
            if (k == 0 && (byte(offsetof(Hero, byte_20af)) != 0 ||
                           (byte(offsetof(Hero, item_hidden)) != 0 && hero(slot + offsetof(HeroSlot, item)) == 8)))
                continue;
            show(hero(slot + offsetof(HeroSlot, moby)));
            show(hero(slot + offsetof(HeroSlot, moby_2)));
            if (k == 3) show(hero(slot + offsetof(HeroSlot, word_2c)));
        }
        if (byte(offsetof(Hero, form)) == 1) show(hero(offsetof(Hero, word_1624)));
    }
}
#if defined(__WIIU__)
void aimers_show_named() {
    const uint32_t m0 = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));
    for (uint32_t m : g_aim_mobys) {
        if (!is_moby(m, m0, end) || lbu(m + 0x20) >= 0xfe || (lhu(m + 0x34) & 1u) == 0) continue;
        g_aim_words.emplace_back(m + 0x34, static_cast<uint16_t>(lhu(m + 0x34)));
        sh(m + 0x34, lhu(m + 0x34) & 0xfffeu);
    }
    g_aim_mobys.clear();
}
#endif
void aimers_put_back() {
    for (auto it = g_aim_words.rbegin(); it != g_aim_words.rend(); ++it) sh(it->first, it->second);
    g_aim_words.clear();
}
// at an extra player's first play frame after a scene (extra_heroes, with player 1's context in place)
void after_scene(Player& p) {
    if (!g.scene_gather) return;  // (everyone stays where it was: g.scene_gather)
    float far2 = 0.0f;
    for (int k = 0; k < 3; ++k) {
        float p2;
        std::memcpy(&p2, p.ctx[1].data() + (kHeroPosX - kHero) + 4 * k, 4);
        const float d = p2 - u2f(lwu(kHeroPosX + 4u * k));
        far2 += d * d;
    }
    if (far2 <= 8.0f * 8.0f) return;
    int32_t health;
    std::memcpy(&health, p.ctx[1].data() + 0x22a8, 4);
    revive_ctx_from_place(p, false);
    std::memcpy(p.ctx[1].data() + 0x22a8, &health, 4);
    ++p.scene_moves;
    std::fprintf(stderr, "[multihero] game frame %llu: after a scene player %d put beside player 1 (%llu times)\n", g.game_frame,
                 p.number, p.scene_moves);
}

// Player 2's bone nodes for the drawing (docs/multi-hero.md 33). The hero's 31 bone nodes (0x17a680, 0xb0 each) are the
// blend channels and additive layers its moby's +0x60 / +0x64 chain through: the pose (moby_joints_pose) reads them while
// the frame is drawn, with player 1's table in place. Player 2's moby chains through player 2's own table (in its
// context): drawn against player 1's, a node player 1 freed or never used gives the pose garbage (M4's first run: player 2
// put back beside player 1, its chain now its own, crashed the pose 150 frames later at "0x7faf0000"). So for the drawing
// player 2's table is laid in the host area (host_layout::MULTIHERO_FX), each word of it and of player 2's moby record that
// names a node of the table moved by the same distance, and player 2's moby's words put back after the drawing.
struct FxShadow {
    bool on = false;
    std::vector<std::pair<uint32_t, uint32_t>> moby_words;  // (EE address, the word before)
} g_fx;
// e229452 laid the bone table alone and moved player 2's moby's words: its run still crashed the same way. The nodes' key
// lists and their joint words also name player 2's other ranges (its hero block), and its item mobys chain through the
// nodes as well. So every range of player 2's context is laid (in kList's order, 16-byte aligned), and each word of them
// and of player 2's moby and its item copies that names a byte of a range is moved to the same byte of its copy
// (each extra player in its own area: player n at MULTIHERO_FX + (n - 2) * MULTIHERO_FX_SIZE, docs/multi-hero-n.md 3)
#if defined(__WIIU__)
// (`turn` 1: the context alone, no moby's record touched; 2: the mobys' words, once it is laid; 0: the one and the other)
bool fx_lay(const Player& p, int turn = 0) {
#else
bool fx_lay(const Player& p) {
#endif
    if (p.moby == 0 || p.number - 2 >= static_cast<int>(host_layout::MULTIHERO_FX_PLAYERS)) return false;
    const uint32_t area = host_layout::MULTIHERO_FX + static_cast<uint32_t>(p.number - 2) * host_layout::MULTIHERO_FX_SIZE;
    uint32_t at_shadow[kCount] = {};
    uint32_t next = area;
    for (size_t i = 0; i < kCount; ++i) {
        if (!kList[i].laid || g.at[i] == 0 || p.ctx[i].size() != kList[i].size) continue;
        if (next + kList[i].size > area + host_layout::MULTIHERO_FX_SIZE) return false;
        at_shadow[i] = next;
        next += (kList[i].size + 15u) & ~15u;
    }
    if (ee_ram_size() < next) return false;
    uint32_t lo_all = 0xffffffffu, hi_all = 0;  // (most words are no address of the context: one test first)
    for (size_t i = 0; i < kCount; ++i)
        if (at_shadow[i] != 0) lo_all = std::min(lo_all, g.at[i]), hi_all = std::max(hi_all, g.at[i] + kList[i].size);
    auto moved = [&](uint32_t v) {
        if (v < lo_all || v >= hi_all) return v;
        for (size_t i = 0; i < kCount; ++i)
            if (at_shadow[i] != 0 && v >= g.at[i] && v < g.at[i] + kList[i].size) return v - g.at[i] + at_shadow[i];
        return v;
    };
    // A node's first word is no address but packed fields: an animation layer's animation (+0, s16) and joint count (+2, u8:
    // sub_0024f028), a bone node's flags. Read as one, a 20-joint layer (0x0014xxxx: the hero block's addresses) was moved,
    // its count became 0x238 and the pose walked past the scratchpad (0x7000400c: player 2 throwing a Bomb Glove bomb)
    auto packed = [&](uint32_t a) {
        constexpr uint32_t kBones = 0x0017a680u, kBoneSize = 0xb0u, kLayers = 0x0018eb40u, kLayerSize = 0x40u;
        const uint32_t b = a - OV(kBones), l = a - OV(kLayers);
        return (b < 31 * kBoneSize && b % kBoneSize == 0) || (l < 6 * kLayerSize && l % kLayerSize == 0);
    };
    for (size_t i = 0; i < kCount; ++i) {
        if (at_shadow[i] == 0) continue;
#if defined(__WIIU__)
        if (turn == 2) break;
#endif
        const uint32_t size = kList[i].size;
        uint32_t o = 0;
#if defined(__WIIU__)
        // ((2026-12-29) 49 KB at each drawing, 0.4 ms word by word: a line of 32 bytes at a time, made empty in the cache first (dcbz: the line it
        // replaces is not read from the memory), its words looked at one by one only when one of them may be an address of the context)
        typedef uint32_t [[gnu::may_alias]] Word;
        const uint32_t span = hi_all - lo_all;
        // (the keys of a layer not in use are read by nobody: left out, a layer at a time)
        const uint32_t unused = kList[i].lo == kAnim && (room_cuts() & 2048) != 0 ? layers_unused(p) : 0;
        uint32_t look = unused != 0 ? 0 : ~0u;  // (where the next layer begins)
        for (; ((at_shadow[i] + o) & 31u) != 0 && o + 4 <= size; o += 4) {  // (up to the start of a line)
            uint32_t v;
            std::memcpy(&v, p.ctx[i].data() + o, 4);
            sw(at_shadow[i] + o, packed(g.at[i] + o) ? v : moved(v));
        }
        for (const uint8_t* const from = p.ctx[i].data(); o + 32 <= size; o += 32) {
            if (o >= look) {
                const uint32_t k = o / kLayerSize;
                look = k < kLayers ? (k + 1) * kLayerSize : ~0u;
                if (const uint32_t lines = k < kLayers && (unused >> k & 1u) != 0 ? (look - o) / 32 : 0; lines != 0) {
                    o += lines * 32 - 32;
                    continue;
                }
            }
            const Word* const s = reinterpret_cast<const Word*>(from + o);
            Word* const d = reinterpret_cast<Word*>(ee_get_ram_base() + at_shadow[i] + o);
            const uint32_t a = s[0], b = s[1], c = s[2], e = s[3], f = s[4], h = s[5], j = s[6], k = s[7];
            __asm__ volatile("dcbz 0,%0" : : "r"(d) : "memory");
            d[0] = a, d[1] = b, d[2] = c, d[3] = e, d[4] = f, d[5] = h, d[6] = j, d[7] = k;
            if (a - lo_all < span || b - lo_all < span || c - lo_all < span || e - lo_all < span || f - lo_all < span || h - lo_all < span || j - lo_all < span || k - lo_all < span)
                for (uint32_t n = 0; n < 8; ++n)
                    if (!packed(g.at[i] + o + 4 * n)) d[n] = moved(d[n]);
        }
#endif
        for (; o + 4 <= size; o += 4) {
            uint32_t v;
            std::memcpy(&v, p.ctx[i].data() + o, 4);
            sw(at_shadow[i] + o, packed(g.at[i] + o) ? v : moved(v));
        }
#if defined(__WIIU__)
        for (; o < size; ++o) sb(at_shadow[i] + o, p.ctx[i][ee_host_byte(o)]);
#else
        for (; o < size; ++o) sb(at_shadow[i] + o, p.ctx[i][o]);
#endif
    }
#if defined(__WIIU__)
    if (turn == 1) return true;
    rac1_wiiu_aside_wait();  // (from here on it is the mobys' records, which the other cores may be copying: isolate_save)
#endif
    auto move_moby = [&](uint32_t m) {
        for (uint32_t o = 0; o < kMobySize; o += 4) {
            const uint32_t v = lwu(m + o);
            if (moved(v) == v) continue;
            g_fx.moby_words.emplace_back(m + o, v);
            sw(m + o, moved(v));
        }
    };
    move_moby(p.moby);
    for (uint32_t m : ctx_items(p)) move_moby(m);
    // A check for the next run: the player's moby's animation layers (+0x60, next at +0x1c) should now name only laid
    // nodes. A node outside the laid area is printed (the first 8), with its keys (+0x10). (+0x64 names a bone node,
    // whose +0x1c is no link: f88d2d6's check printed floats from it)
    static int s_told = 0;
    for (uint32_t head : {0x60u}) {
        uint32_t n = lwu(p.moby + head);
        for (int k = 0; n != 0 && k < 64 && s_told < 8; ++k) {
            const bool laid = n >= area && n < next;
            if (!laid) {
                std::fprintf(stderr, "[multihero] game frame %llu: player %d's moby +0x%x layer list names 0x%x (not laid; keys 0x%x)\n",
                             g.game_frame, p.number, head, n, n + 0x20 <= ee_ram_size() ? lwu(n + 0x10) : 0u);
                ++s_told;
                break;
            }
            n = lwu(n + 0x1c);
        }
    }
    return true;
}
#if defined(__WIIU__)
void fx_shadow_begin(int turn = 0) {  // (fx_lay's turns)
    if (turn != 2) {
        g_fx.on = false;
        g_fx.moby_words.clear();
    }
    for (const Player& p : g.ex)
        if (fx_lay(p, turn)) g_fx.on = true;
}
#else
void fx_shadow_begin() {
    g_fx.on = false;
    g_fx.moby_words.clear();
    for (const Player& p : g.ex)
        if (fx_lay(p)) g_fx.on = true;
}
#endif
void fx_shadow_end() {
    if (!g_fx.on) return;
    for (auto it = g_fx.moby_words.rbegin(); it != g_fx.moby_words.rend(); ++it) sw(it->first, it->second);
    g_fx.moby_words.clear();
    g_fx.on = false;
}

// a gone player's moby and its live item copies retired (moby_retire, as the game retires a moby), at a play frame with
// player 1 in place: the same frame on every machine
// Release using the departing pilot's context. Running the normal return
// handler in the nearest survivor's context would teleport that survivor.
void leave_activity(int number) {
    const auto actor = rac::net::coop_player_id(number);
    const auto* active = g.activities.current(actor);
    if (!active) return;
    const auto m = active->entity;
    g.activities.release(actor);
    if (g.activity_level != lvd::registry_loads() || !is_moby(m, lwu(OV(0x15ffd8)), lwu(OV(0x15ffe0)))) return;
    const auto cls = lh(m + 0xa6);
    const auto state = lbu(m + 0x20);
    if (transporter(cls) && (state == 2 || state == 3)) {
        sb(m + 0x20, 4);
    } else if (fighter(cls) && state >= 2 && state <= 8 && lwu(m + 0x74)) {
        players_run_as(number, [&] {
            const auto before = lwu(OV(0x15f3fc));
            sb(m + 0x20, 5);
            ovl_call_moby_fn(lwu(m + 0x74), m);
            sw(activity_fade(m), 0);
            sw(OV(0x15f3fc), before);
            std::printf("[actor] pilot=%d left class=%d state=%d\n", number, cls, int(lbu(m + 0x20)));
        });
    }
}

void retire(Player& p) {
    const uint32_t m0 = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));
    size_t items = 0;
    for (uint32_t m : ctx_items(p)) moby_retire(m), ++items;
    for (uint32_t a = m0; a < end; a += kMobySize)
        if (is_jet(a) && jet_owner(a) == p.number) moby_retire(a);
    if (is_moby(p.moby, m0, end) && lbu(p.moby + 0x20) < 0xfe) moby_retire(p.moby);
    if (uint8_t* w = camera_marker_word(p)) {
        uint32_t a;
        std::memcpy(&a, w, 4);
        if (is_moby(a, m0, end) && lbu(a + 0x20) < 0xfe) moby_retire(a);
        std::memset(w, 0, 4);
    }
    std::fprintf(stderr, "[multihero] game frame %llu: player %d gone: moby 0x%08x and %zu item copies retired\n", g.game_frame,
                 p.number, p.moby, items);
    p.moby = 0;
    p.copies.clear();
}

// frame_stages.h's extra heroes: after player 1's camera, in the gameplay frame, each extra player in number order
// (placed after a level load, then its frame: its packet, its hero and camera with its context in place), then the deaths'
// check over all of them
// F7: a scene's frame in free mode's room (g_scene_heroes_hook, cutscene_update after the scene's hero): every placed
// player but the one in the hero slot (the scene's) runs its hero frame and its camera in its own context, as in play.
// A scene started in an extra player's frame keeps that player in the slot (vendor_begin) and player 1 in its record:
// that record is driven by player 1's own packet. From the records only: the same on every machine of the room
// the placed players' moby positions, for the scene lines (F7: the f7 runs' proof that the others moved in the scene)
std::string players_at() {
    std::string out;
    char b[96];
    for (const Player& p : g.ex) {
        if (p.moby == 0) continue;
        std::snprintf(b, sizeof b, "%splayer %d's moby at %.2f %.2f %.2f", out.empty() ? "" : ", ", p.number, lwc1(p.moby + 0x10),
                      lwc1(p.moby + 0x14), lwc1(p.moby + 0x18));
        out += b;
    }
    return out;
}
// #202 (Anya, 21/12: "lifts only carry the user in gameplay, if a cutscene disrupts it, they fall off"): a scene that holds
// every other player (scene_play off: alone on a machine, or out of a room) leaves their heroes as they were while the world's
// mobys go on: a hero riding a lift stayed in the air, and at its first play frame the ride (hero_platform_ride, 0x233f80) let
// go of a platform more than 2 away: he fell. So on each scene frame whose mobys moved (the hook runs after them, before the
// next frame's), each held hero on a moving platform gets that frame's ride as the ride's own first case does it
// (sub_00260400: the platform's turn and move of this frame, pvar word 2): once a frame, only the frames he did not run. His
// latched point on the platform (+0x310, the platform's own frame) needs nothing: it goes with the platform already
void held_heroes_ride() {
    for (int n = 1; n <= kMaxPlayers; ++n) {
        if (n == g.upd_player) continue;  // (the one in place: the scene's actor, the scene's own)
        Player* slot = player(n == 1 ? g.upd_player : n);  // (player 1's bytes are in the slot of the one in place)
        if (slot == nullptr || !slot->placed_now() || slot->gone || slot->ctx[1].size() != kHeroSize) continue;
        uint8_t* h = slot->ctx[1].data();
        uint32_t plat;
        std::memcpy(&plat, h + offsetof(Hero, platform_moby), 4);
        if (plat == 0 || plat < lwu(OV(0x0015ffd8)) || plat >= lwu(OV(0x0015ffe0)) || moby_pvar_word2(plat) == 0) continue;
        Vec4 pos, rot, out, ang;
        std::memcpy(&pos, h + offsetof(Hero, pos), sizeof pos);
        std::memcpy(&rot, h + offsetof(Hero, rot), sizeof rot);
        if (sub_00260400_v(0, plat, pos, rot, out, ang) == 0) continue;
        const float d[3] = {out.x - pos.x, out.y - pos.y, out.z - pos.z};
        if (d[0] == 0.0f && d[1] == 0.0f && d[2] == 0.0f && ang.z == rot.z) continue;
        rot.z = ang.z;
        std::memcpy(h + offsetof(Hero, rot), &rot, sizeof rot);
        for (uint32_t off : {uint32_t(offsetof(Hero, pos)), uint32_t(offsetof(Hero, centre)), uint32_t(offsetof(Hero, camera_focus)),
                             uint32_t(offsetof(Hero, matrix) + 0x30), uint32_t(offsetof(Hero, vec_4d0))})
            for (int k = 0; k < 3; ++k) {
                float v;
                std::memcpy(&v, h + off + 4u * k, 4);
                v += d[k];
                std::memcpy(h + off + 4u * k, &v, 4);
            }
        if (slot->moby != 0)
            for (int k = 0; k < 3; ++k) swc1(slot->moby + 0x10 + 4u * k, lwc1(slot->moby + 0x10 + 4u * k) + d[k]);
    }
}
void lift_replay();
void scene_heroes() {
    lift_replay();  // (testing: RAC1_MULTIHERO_LIFT, nothing unless set)
    if (!g_inside && !g.scene_play && g.on != 0 && g_scene_mobys_moved) held_heroes_ride();
    if (g_inside || !g.scene_play || !any_placed()) return;
    const auto focus = scene_focus();
    if (g.scene_from == 0) {
        g.scene_from = g.game_frame;
        g.scene_frames = 0;
        g.scene_world_from = lwu(OV(0x0015f5cc));
        std::fprintf(stderr, "[multihero] game frame %llu: scene actor=%d audience=%s; %s\n", g.game_frame,
                     rac::net::coop_player_of(focus.actor), focus.audience == rac::Audience::owner ? "owner" : "everyone", players_at().c_str());
    }
    const CostScope cost(g_cost.p2);
    g_inside = true;
    g_scene_busy = true;
    for (Player& p : g.ex) {
        if (p.moby == 0 || p.gone || p.ctx[1].size() != kHeroSize) continue;
        uint8_t packet[6];
        // The script's actor occupies the canonical slot. Its extra record
        // now represents player one until the script returns.
        const int number = p.number == g.vendor_player ? 1 : p.number;
        if (focus.watches(rac::net::coop_player_id(number))) {
            const uint8_t idle[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
            std::memcpy(packet, idle, 6);
        } else if (p.number == g.vendor_player) {
            std::memcpy(packet, g.p1_packet, 6);
        } else {
            read_packet(p);
            std::memcpy(packet, p.packet, 6);
        }
        const int32_t queued[2] = {lw(OV(0x0015f424u)), lw(OV(0x0015f428u))};
        swap_player(p);
        g_frame_player = number;
        pad_read_packet(kPad, packet, 6);
        // (in game mode 0 for its frame: the hero's code reads the scene's mode 2 as "hold": no jump nor any move but the walk
        // (its transitions), its items (Clank, the weapon) left where the scene began, so a player in another's scene walked
        // "bare" in place and could do nothing else: Daino, 20/12. The mode put back after it, before the scene's next step)
        const uint32_t mode = lwu(OV(0x0015f5c4u));
        sw(OV(0x0015f5c4u), 0);
        if (hero_view().state != 0x1d && hero_view().state != 0x32) help_hint_update();
        advanced_other_hero_frame();
        hud_update(1);
        sw(OV(0x0015f5c4u), mode);
        render_view_setup();  // (its view block, as its drawing leaves player 1's: the next frame's weapons read it)
        g_frame_player = 0;
        swap_player(p);
        queue_own(p, queued);
        ++g.scene_frames;
    }
    g_scene_busy = false;
    g_inside = false;
}

void movie_room_off();  // (below)
void scene_play_set(bool on) {
    if (g.scene_play != on)
        std::fprintf(stderr, "[multihero] game frame %llu: scenes %s\n", g.game_frame,
                     on ? "in the world: the other players play on (F7)" : "hold every player again");
    if (!on) race::attach(false);
    g.scene_play = on;
    if (on) g.scene_gather = false;
    if (!on) movie_room_off();
}

// F7, fifth part (docs/multiplayer-modes.md 15.17): a movie (game mode 1) in free mode's room is its player's. The movie goes on
// in the simulation as before (decoded and timed inside the lockstep, on every machine); what changes is who it holds. The
// player it belongs to: the one in whose context the game stood when it began (a scene's end or a menu: vendor_player), else
// the one whose scene ended a few frames before (a talk's next record plays the movie after the scene: Novalis' president),
// else the context of the moby update or hero frame that started it, else nobody's (everybody's, as before). Decided at the
// movie's first game frame (players_pad) from the game mode and the contexts only: the same on every machine. The owner's
// context is put in place as a scene it started (vendor_begin's state), so pad 1 is its packet (the movie's skip test reads
// pad 1: only the owner's Start skips) and the others' heroes go on in their records (movie_heroes, the hook of the movie's
// frame); the others' machines neither show its picture nor hear it (players_movie_mine, read by the host)
std::atomic<bool> g_movie_other{false};  // this machine's player is not the movie's (read by the host's audio mix and picture)
constexpr uint32_t kMovieAfterScene = 300;  // a movie within this many game frames of a scene's end is that scene's player's
void movie_audio_set() {
    g_movie_other.store(g.movie_owner != 0 && g.net_me != 0 && g.net_me != g.movie_owner, std::memory_order_relaxed);
}
void movie_room_off() {  // (the room ended, or this machine plays alone: the movie is everybody's again, picture and sound as before)
    if (g.movie_owner != 0 || g.movie_seen)
        std::fprintf(stderr, "[multihero] game frame %llu: the room ended with a movie in play: its picture and sound as before\n", g.game_frame);
    g.movie_owner = 0;
    g.movie_seen = false;
    g.movie_origin = 0;
    g.scene_now = g.scene_last = 0;
    g.scene_age = 0xffff;
    movie_audio_set();
}
void movie_decide() {
    g.movie_seen = true;
    g.movie_owner = 0;
    const int origin = g.movie_origin;
    g.movie_origin = 0;
    g.movie_frames = g.movie_hero_frames = 0;
    movie_audio_set();
    if (!g.scene_play || g.on != 1) return;  // (not a room with F7 on: nothing told, as before)
    // (off unless asked, RAC1_FREE_MOVIES=1 on EVERY machine of the room: it is the simulation's. Until the other players' machines
    // can draw their own view while the movie plays (15.17, not done: they would hold the last picture and play blind), a movie
    // stays everybody's, as before)
    static const bool movies_own = [] {
        const char* v = std::getenv("RAC1_FREE_MOVIES");
        return v != nullptr && std::atoi(v) != 0;
    }();
    if (!movies_own) return;
    const int32_t level = lw(0x0015ed84);
    if (level == 0 || level == 0x12) {  // (Veldin's start and the finale: everyone's, as their scenes are)
        std::fprintf(stderr, "[multihero] game frame %llu: a movie in the room on level %d: shared, everybody's (as before)\n", g.game_frame, level);
        return;
    }
    int owner = 0;
    const char* how = "";
    if (g.vendor_player != 0) {
        owner = g.vendor_player;
        how = "the game stood in its context (the end of its scene, or its menu)";
    } else if (g.scene_last != 0 && g.scene_age <= kMovieAfterScene) {
        owner = g.scene_last;
        how = "its scene ended a few frames before";
    } else if (origin != 0) {
        owner = origin;
        how = "its context was in place where the movie began";
    }
    if (owner == 0) {
        std::fprintf(stderr, "[multihero] game frame %llu: a movie in the room: no player's (nothing says whose), everybody's (as before)\n", g.game_frame);
        return;
    }
    if (owner >= 2) {
        const Player* p = player(owner);
        if (p == nullptr || p->gone || p->moby == 0 || p->ctx[1].size() != kHeroSize) {
            std::fprintf(stderr, "[multihero] game frame %llu: a movie in the room: player %d's, who is not placed: everybody's (as before)\n", g.game_frame, owner);
            return;
        }
        if (g.vendor_player == 0) {  // (its context in place for the movie, as for a scene it started: vendor_begin's state)
            if (g.upd_player != 1 || g_inside) {
                std::fprintf(stderr, "[multihero] game frame %llu: a movie in the room: player %d's but player %d's context is in place: everybody's (as before)\n",
                             g.game_frame, owner, g.upd_player);
                return;
            }
            scripted_keep();
            upd_switch(owner);
            g.vendor_player = owner;
            g.menu_player = owner;  // (pad 1 its packet until play again, players_pad)
            g.menu_open = true;
            g.menu_wait = 0;
            g.moment_scene = false;
            g.moment_live = false;
            g.movie_ctx = true;
        }
    }
    g.movie_owner = owner;
    movie_audio_set();
    std::fprintf(stderr, "[multihero] game frame %llu: a movie in the room is player %d's (%s); pad 1 is its packet, only its Start skips it%s\n",
                 g.game_frame, owner, how, g_movie_other.load() ? "; this machine neither shows it nor hears it" : "");
}
void movie_end() {
    std::fprintf(stderr, "[multihero] game frame %llu: %s ended after %llu frames: %llu other hero frames run (game mode %d)\n", g.game_frame,
                 g.movie_owner != 0 ? ("player " + std::to_string(g.movie_owner) + "'s movie").c_str() : "the movie in the room (everybody's)",
                 g.movie_frames, g.movie_hero_frames, static_cast<int>(lw(OV(0x0015f5c4))));
    g.movie_seen = false;
    g.movie_owner = 0;
    g.movie_origin = 0;
    g.movie_frames = g.movie_hero_frames = 0;
    movie_audio_set();
}
// each game frame's start (players_pad, the mode known): the last scene's player kept for the movie that may follow it, the
// movie's owner decided at its first frame, its end told
void movie_step(int32_t mode) {
    if (g.scene_age < 0xffff) ++g.scene_age;
    if (mode == 2 && g.scene_play) {
        g.scene_now = g.vendor_player != 0 ? g.vendor_player : 1;
    } else if (g.scene_now != 0) {
        g.scene_last = g.scene_now;
        g.scene_age = 0;
        g.scene_now = 0;
    }
    if (mode == 1) {
        if (!g.movie_seen) movie_decide();
    } else if (g.movie_seen) {
        movie_end();
    } else if (mode == 0) {
        g.movie_origin = 0;  // (a context noted for a movie that never reached its first frame)
    }
}
// the context in place when game mode 1 begins: the moby update or the hero's frame that asked for the movie (noted until
// players_pad decides)
void movie_origin_note(int who) {
    if (g.movie_seen || g.movie_origin != 0 || lw(OV(0x0015f5c4)) != 1) return;
    g.movie_origin = who;
}
// The movie's frame (g_movie_heroes_hook, overlay_movie_pass before the movie player's frame): as cutscene_update's after the
// scene's hero: the draw lists emptied, every other player's hero and camera in its own context with its own packet, the
// particles, the frame counters. The world's mobys hold, as the game's mode holds them. From the records only: the same on
// every machine of the room
void movie_heroes() {
    if (g.on != 1 || g_inside || lw(OV(0x0015f5c4)) != 1) return;
    if (!g.movie_seen) movie_decide();  // (a movie that began in this very frame, before players_pad saw it)
    if (g.movie_owner == 0 || !g.scene_play) return;
    if (g.movie_frames++ == 0) {
        g.movie_from = g.game_frame;
        std::fprintf(stderr, "[multihero] game frame %llu: a movie in the room (player %d's): the other players play on; %s\n", g.game_frame,
                     g.movie_owner, players_at().c_str());
    }
    const CostScope cost(g_cost.p2);
    draw_lists_reset();
    g_inside = true;
    for (Player& p : g.ex) {
        if (p.moby == 0 || p.gone || p.ctx[1].size() != kHeroSize) continue;
        uint8_t packet[6];
        if (p.number == g.vendor_player) {  // (player 1's hero is in this record: its own packet)
            std::memcpy(packet, g.p1_packet, 6);
        } else {
            read_packet(p);
            std::memcpy(packet, p.packet, 6);
        }
        const int32_t queued[2] = {lw(OV(0x0015f424u)), lw(OV(0x0015f428u))};
        swap_player(p);
        g_frame_player = p.number == g.vendor_player ? 1 : p.number;
        pad_read_packet(kPad, packet, 6);
        advanced_other_hero_frame();
        render_view_setup();
        g_frame_player = 0;
        swap_player(p);
        queue_own(p, queued);
        ++g.movie_hero_frames;
    }
    g_inside = false;
    particles_update();
    frame_counters_advance();
}

// A room's movie shown (docs/multiplayer-modes.md 15.19). In free mode's room (F7) movie_play's movie (an Infobot's, after its
// scene) does not start game mode 1, which holds the whole world for every player: the game goes on. Its owner (as a movie's of
// 15.17: the player whose scene ended just before, else the one whose context asked for it) waits: its packets are idle and its
// Start skips the movie; the object that asked for it waits too (g_moby_held: no update, as game mode 1 holds it) until its end,
// then goes on as after the game's movie (the Infobot's next scene). Its length is its last time code's, from the disc: the same
// on every machine, as the rest of it, from the packets only. The host's part: every machine decodes its pictures (movie_hw), its
// owner's shows them whole (movie_hw_show: the frame is a movie's), the others' on the object (players_room_screen) with its
// sound by the distance (players_room_movie_gain)
std::mutex g_room_screen_mutex;
struct RoomScreen {
    bool on = false;
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    uint64_t serial = 0;
    float at[3] = {0.0f, 0.0f, 0.0f};
} g_room_screen;
std::atomic<float> g_room_movie_gain{1.0f};
std::atomic<bool> g_room_movie_mine{false};
std::atomic<bool> g_room_movie_on{false};
bool room_movie_mine() { return g.rm.focus().visible(static_cast<rac::ViewId>(g.net_me ? g.net_me - 1 : 0)); }
// a player's hero's position (as hero_alive_dist reads it): false when it has none
bool player_hero_pos(int number, float out[3]) {
    if (number == g.upd_player) {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        for (int k = 0; k < 3; ++k) out[k] = u2f(lwu(kPlayerHero + (kHeroPosX - kHero) + 4u * k));
#else
        for (int k = 0; k < 3; ++k) out[k] = u2f(lwu(kHeroPosX + 4u * k));
#endif
        return true;
    }
    const Player* slot = player(number == 1 ? g.upd_player : number);
    if (slot == nullptr || !slot->placed_now()) return false;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    std::memcpy(out, slot_hero(*slot) + (kHeroPosX - kHero), 12);
#else
    std::memcpy(out, slot->ctx[1].data() + (kHeroPosX - kHero), 12);
#endif
    return true;
}
void room_movie_end(const char* why) {
    if (!g.rm.on) return;
    std::fprintf(stderr, "[multihero] game frame %llu: player %d's movie %d (shown in the room) ended after %u of %u frames: %s (%llu pictures)\n", g.game_frame,
                 g.rm.owner, g.rm.n, g.rm.elapsed, g.rm.frames, why, static_cast<unsigned long long>(g.rm.shown));
    if (g_moby_held == g.rm.moby) g_moby_held = 0;
    if (g.rm.open) movie_player_close();
    {
        const std::lock_guard<std::mutex> lock(g_room_screen_mutex);
        g_room_screen.on = false;
    }
    g_room_movie_on.store(false, std::memory_order_relaxed);
    g_room_movie_mine.store(false, std::memory_order_relaxed);
    g_room_movie_gain.store(1.0f, std::memory_order_relaxed);
    g.rm = State::RoomMovie{};
    g_scene_busy = false;
}
// Only normal completion or an explicit skip advances a suspended dialogue.
// A snapshot replacement and a disconnect are teardown, never a choice.
void room_movie_finish(const char* why) {
    const auto actor = g.rm.owner;
    const auto m = g.rm.moby, t = g.rm.continuation;
    room_movie_end(why);
    if (!m || !t || !players_placed(actor)) return;
    upd_switch(actor);
    talk_step(m, t, 1);
    if (actor != 1 && moment_mode(lw(OV(0x15f5c4)))) vendor_begin(actor);
    else upd_switch(1);
}
// g_movie_play_hook: movie_play's movie in a room
bool room_movie_play(uint32_t sector, uint32_t size, uint32_t track, int32_t n) {
    static const bool on = [] {
        const char* v = std::getenv("RAC1_ROOM_MOVIES");
        return v == nullptr || std::atoi(v) != 0;
    }();
    if (!on || g.on != 1 || !g.scene_play) return false;
    if (g_scene_busy || g.rm.on) return true;
    if (boot_active() || g_menu_room || lw(OV(0x15f5c4)) != 0 || !any_placed()) return false;
    constexpr OvConst<0x00179100u> TK{};
    const uint32_t talker = lwu(TK + 8);
    const uint32_t moby = talker ? talker : (g.movie_testing ? 0 : g.cur_moby);
    int owner = 0;
    const char* how = "";
    if (g.vendor_player != 0) {
        owner = g.vendor_player;
        how = "the game stood in its context";
    } else if (g.scene_last != 0 && g.scene_age <= kMovieAfterScene) {
        owner = g.scene_last;
        how = "its scene ended a few frames before";
    } else if (g.movie_testing != 0) {
        owner = g.movie_testing;
        how = "the testing switch's";
    } else {
        owner = g_frame_player != 0 ? g_frame_player : g.upd_player;
        how = "its context asked for it";
    }
    if (owner >= 2) {
        const Player* p = player(owner);
        if (p == nullptr || p->gone || !p->placed_now()) return false;
    }
    const int32_t tc = movie_hw_last_time_code(sector, size);
    if (tc < 0) return false;
    // (the GOP time code: hours 5, minutes 6, a marker, seconds 6, pictures 6; the last GOP's start, so half a second more for its pictures)
    const double fps = lw(0x0015ed80) != 0 ? 25.0 : 30000.0 / 1001.0;
    const double secs = ((tc >> 19) & 0x1f) * 3600.0 + ((tc >> 13) & 0x3f) * 60.0 + ((tc >> 6) & 0x3f) + (tc & 0x3f) / fps + 0.5;
    g.rm = State::RoomMovie{};
    g.rm.on = true;
    g.rm.owner = owner;
    g.rm.moby = moby;
    g.rm.shared = scene_audience() == rac::Audience::everyone;
    if (talker) {
        g.rm.continuation = lwu(TK + 0xc);
        sw(TK + 8, 0);
        sw(TK + 0xc, 0);
    }
    g_scene_busy = true;
    g.rm.sector = sector;
    g.rm.size = size;
    g.rm.track = track;
    g.rm.n = n;
    g.rm.frames = static_cast<uint32_t>(secs * 60.0 + 0.999);
    g_moby_held = moby;
    // The movie fixture skips the initial level movies, then exercises
    // real decoding for this clip on both peers.
    const bool decoding = movie_hw_enabled();
    if (g.movie_testing && std::getenv("RAC1_MULTIHERO_MOVIE_DECODE")) movie_hw_enable(true);
    g.rm.open = movie_player_open(sector, size, static_cast<int32_t>(track));
    movie_hw_enable(decoding);
    g.rm.fps = g.rm.open && movie_hw_fps() > 0.0 ? movie_hw_fps() : fps;
    g_room_movie_on.store(true, std::memory_order_relaxed);
    g_room_movie_mine.store(room_movie_mine(), std::memory_order_relaxed);
    std::fprintf(stderr, "[multihero] game frame %llu: movie %d is player %d's (%s), shown in the room: %u frames, the game goes on; %s%s\n", g.game_frame,
                 n, owner, how, g.rm.frames,
                 moby != 0 ? ("its object (moby class " + std::to_string(lh(moby + 0xa6)) + ") waits").c_str() : "no object (testing)",
                 room_movie_mine() ? "; shown whole here" : "; shown on its object here");
    return true;
}
// each game frame's start (players_pad): its end, its owner's Start, this machine's picture
void room_movie_step() {
    if (!g.rm.on) return;
    State::RoomMovie& r = g.rm;
    const Player* op = r.owner >= 2 ? player(r.owner) : nullptr;
    if (r.owner >= 2 && (op == nullptr || op->gone || !op->placed_now())) return room_movie_end("its owner left");
    if (r.moby != 0 && (lbu(r.moby + 0x20) >= 0xfd)) return room_movie_end("its object went");
    if (!r.advance()) return room_movie_finish(r.skip ? "its owner's Start" : "its length");
    // (the host's: the pictures due, as movie_player_loop_frame times them)
    if (r.open) {
        const auto want = static_cast<uint64_t>(static_cast<double>(r.elapsed) * r.fps / 60.0) + 1;
        bool got = false;
        while (r.shown < want && movie_hw_next_picture(r.pic)) {
            ++r.shown;
            got = true;
        }
        const bool mine = room_movie_mine();
        float at[3];
        if (r.moby != 0) {
            for (int k = 0; k < 3; ++k) at[k] = u2f(lwu(r.moby + 0x10 + 4u * k));
            at[2] += 1.2f;
        } else if (!player_hero_pos(r.owner, at)) {
            at[0] = at[1] = at[2] = 0.0f;
        } else {
            at[2] += 2.5f;
        }
        if (got && !r.pic.empty()) {
            if (mine) {
                const double time = double(r.shown - 1) / r.fps;
                movie_hw_show(movie_subtitles_picture(r.pic, movie_hw_width(), movie_hw_height(), time),
                              movie_hw_width(), movie_hw_height());
            } else {
                const std::lock_guard<std::mutex> lock(g_room_screen_mutex);
                g_room_screen.rgba = r.pic;
                g_room_screen.w = movie_hw_width();
                g_room_screen.h = movie_hw_height();
                ++g_room_screen.serial;
            }
        }
        {
            const std::lock_guard<std::mutex> lock(g_room_screen_mutex);
            g_room_screen.on = !mine && !g_room_screen.rgba.empty();
            std::memcpy(g_room_screen.at, at, sizeof at);
        }
        while (r.audio_drop > 0 && movie_hw_audio_queued() > 0) {
            int16_t drop[800 * 2];
            const int n = static_cast<int>(std::min<uint64_t>({r.audio_drop, 800, static_cast<uint64_t>(movie_hw_audio_queued())}));
            const int got = movie_hw_audio_take(drop, n);
            if (got <= 0) break;
            r.audio_drop -= static_cast<uint64_t>(got);
        }
        float gain = r.audio_drop > 0 ? 0.0f : 1.0f;
        if (!mine && gain > 0.0f) {  // (its sound by the distance of this machine's hero: whole within 6, nothing past 40)
            float me[3];
            gain = 0.0f;
            if (player_hero_pos(g.net_me != 0 ? g.net_me : 1, me)) {
                const float dx = me[0] - at[0], dy = me[1] - at[1], dz = me[2] - at[2];
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                const float t = std::clamp((d - 6.0f) / 34.0f, 0.0f, 1.0f);
                gain = (1.0f - t) * (1.0f - t);
            }
        }
        g_room_movie_gain.store(gain, std::memory_order_relaxed);
        g_room_movie_mine.store(mine, std::memory_order_relaxed);
    }
}
// a player's packet for its frame: the owner's idle while its movie is shown, its Start (pressed again) noted for the skip
void room_movie_input(int number, uint8_t packet[6]) {
    const auto id = rac::net::coop_player_id(number);
    if (!g.rm.on || !g.rm.focus().watches(id)) return;
    if (g.rm.focus().controls(id) && g.rm.checked != g.game_frame) {
        g.rm.checked = g.game_frame;
        if (g.rm.input(g.rm.focus(), id, (packet[0] & 0x08) == 0))
            std::fprintf(stderr, "[multihero] game frame %llu: player %d's Start skips its movie\n", g.game_frame, number);
    }
    static const uint8_t idle[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
    std::memcpy(packet, idle, 6);
}

// the HUD button (L3, pad bit 0x200): the bolts' and the health's elements asked for 0xb4 frames, as gameplay_frame does
// from player 1's pad
void hud_button() {
    const int32_t hs = hero_view().state;
    if ((lwu(kPad + 0x1a4) & 0x200u) == 0 || hs == 0x1d || hs == 0x32) return;
    const int32_t k = camera_request_7535();
    sub_00235e18(static_cast<uint32_t>(k), frame_scale_i(0xb4));
    const int32_t k2 = camera_request(2, 0x754e, OVF(0x00239cc8), OVF(0x00239d00), OVF(0x00239df8), 0x0015ed98, 0x0098967f);
    sub_00235e18(static_cast<uint32_t>(k2), frame_scale_i(0xb4));
}

// (testing: RAC1_MULTIHERO_KILL's next entry, ';' between them)
const char* g_kill_rest = nullptr;
void kill_next() {
    const char* const v = g_kill_rest;
    if (v == nullptr || *v == 0 || std::strchr(v, ':') == nullptr) return;
    const char* const end = std::strchr(v, ';');
    const std::string one = end != nullptr ? std::string(v, end) : std::string(v);
    g_kill_rest = end != nullptr ? end + 1 : nullptr;
    g.kill_player = std::max(1, std::min(std::atoi(one.c_str()), kMaxPlayers));
    g.kill_at = one.find(':') == std::string::npos ? 0 : std::strtoull(one.c_str() + one.find(':') + 1, nullptr, 10);
    g.kill_die = one.find(":die") != std::string::npos;  // (the game's own death; without, the flag only)
}
// (RAC1_MULTIHERO_ITEMS_CHECK) two heroes naming one live item moby: told when it begins
void items_shared_check() {
    static const bool on = std::getenv("RAC1_MULTIHERO_ITEMS_CHECK") != nullptr;
    if (!on) return;
    static uint32_t s_told = 0;
    const uint32_t m0 = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));
    uint32_t found = 0;
    for (uint32_t k = 0; k < 7 * 3; ++k) {
        const uint32_t o = 0x1070 + k / 3 * 0x50 + (k % 3 == 0 ? 0x20u : k % 3 == 1 ? 0x24u : 0x2cu), m = lwu(kHero + o);
        if (m == m0 || !is_moby(m, m0, end) || lbu(m + 0x20) >= 0xfd) continue;
        for (const Player& p : g.ex)
            for (uint32_t j = 0; j < 7 * 3 && p.placed_now(); ++j) {
                uint32_t v;
                std::memcpy(&v, p.ctx[1].data() + 0x1070 + j / 3 * 0x50 + (j % 3 == 0 ? 0x20u : j % 3 == 1 ? 0x24u : 0x2cu), 4);
                if (v == m) found = m;
            }
    }
    if (found != s_told && found != 0)
        std::fprintf(stderr, "[items] game frame %llu: two players name one item, moby 0x%08x class %d\n", g.game_frame, found, lh(found + 0xa6));
    s_told = found;
}
// (RAC1_MULTIHERO_ANIM_TRACE) each player's animation at each frame of play: the hero's state, its moby's animation words
// (+0x50..+0x5f), and its pose-override nodes by joint with their values: run against run, what one player's input does to another's
void anim_trace() {
    static const bool on = std::getenv("RAC1_MULTIHERO_ANIM_TRACE") != nullptr;
    if (!on || lw(OV(0x0015f5c4)) != 0) return;
    auto one = [](int n, const Player* p, uint32_t m) {
        // (an extra player's bytes: his context's, out of place here; the mobys' are live)
        auto word = [p](uint32_t a) -> uint32_t {
            for (size_t i = 0; p != nullptr && i < kCount; ++i)
                if (g.at[i] != 0 && a >= g.at[i] && a + 4 <= g.at[i] + p->ctx[i].size()) {
                    uint32_t v;
                    std::memcpy(&v, p->ctx[i].data() + (a - g.at[i]), 4);
                    return v;
                }
            return lwu(a);
        };
        std::printf("[anim] %llu p%d state %d anim", g.game_frame, n, static_cast<int32_t>(word(kHero + 0x2084)));
        for (uint32_t i = 0x50; i < 0x60; i += 4) std::printf(" %08x", lwu(m + i));
        int left = 40;  // (a ring ends it)
        for (uint32_t node = lwu(m + 0x64); node != 0 && left > 0; node = word(node + 8), --left) {
            std::printf(" | %u", word(node) & 0xffu);
            for (uint32_t i = 0x10; i < 0x40; i += 4) {
                const uint32_t v = word(node + i);
                float f;
                std::memcpy(&f, &v, 4);
                std::printf(" %.3f", f);
            }
        }
        if (const uint32_t t = word(kHero + 0x2274); t != 0) {  // (what his head turns to: hero_look_at_update)
            float at[3];
            for (uint32_t i = 0; i < 3; ++i) at[i] = lwc1(t + 0x10 + i * 4);
            std::printf(" | look %d at %.2f %.2f %.2f", static_cast<int>(lh(t + 0xa6)), at[0], at[1], at[2]);
        }
        float yaw[2];  // (his facing, his camera's)
        for (int i = 0; i < 2; ++i) {
            const uint32_t v = word(i == 0 ? kHero + 0x98 : kCamView + 0x18);
            std::memcpy(&yaw[i], &v, 4);
        }
        std::printf(" | yaw %.3f cam %.3f", yaw[0], yaw[1]);
        std::printf("%s\n", left == 0 ? " RING" : "");
    };
    one(1, nullptr, lwu(OV(0x0015ffd8)));
    for (const Player& p : g.ex)
        if (p.placed_now()) one(p.number, &p, p.moby);
}
void items_check();  // (below)
void extra_heroes() {
    lift_replay();  // (testing: RAC1_MULTIHERO_LIFT, nothing unless set)
    if (g_item_class_hook != nullptr) items_check();
    items_shared_check();
    anim_trace();
    vendor_end_check();
    movie_origin_note(g.upd_player);  // (F7 part 5: a movie asked for by player 1's hero frame or a trigger: that context's)
    if (g.scene_from != 0 && lw(OV(0x0015f5c4)) != 2) {  // (F7: the scene in play ended)
        std::fprintf(stderr, "[multihero] game frame %llu: the scene in the room ended after %llu frames: %llu other hero frames run; %u world ticks; %s\n",
                     g.game_frame, g.game_frame - g.scene_from, g.scene_frames,
                     lwu(OV(0x0015f5cc)) - g.scene_world_from, players_at().c_str());
        g.scene_from = 0;
    }
    if (g_inside || lw(OV(0x0015f5c4)) != 0) return;  // (play only: game mode 0)
    const CostScope cost(g_cost.p2);
    const uint64_t loads = lvd::registry_loads();
    bool any = false;
    for (Player& p : g.ex) {
        if (p.gone) {  // (its machine left: its moby and item copies retired, once; never placed again)
            if (p.moby != 0 && loads != p.loads) {  // (a level loaded since: its mobys went with the old level)
                p.moby = 0;
                p.copies.clear();
            }
            if (p.moby != 0) {
                leave_activity(p.number);
                race::leave(p.number);
                duel::leave(p.number);
                g.trails[p.number-1] = {};
                holds_drop_player(p.number, "left");
                retire(p);
            }
            continue;
        }
        // (over the network a player is placed once its records carry the presence bit: a slot kept free for a player who
        // may drop in later is not a hero meanwhile, multi-hero-n.md 14)
        if (p.source == Source::kNet && !p.seen) continue;
        if (loads != p.loads) {  // a level loaded: the player placed again
            p.moby = 0;
            g_extra_view_centres = 0;  // (the extra players' cameras: none until they are placed again)
            if (hero_view().health <= 0) continue;  // (not before the hero lives on the level)
            p.loads = loads;
            const bool joins = !p.inventory_kept && g.net_me != 0;  // (its first placing: a level change's place it again)
            if (!place(p)) continue;
            race::placed(p.number);
            if (joins && session_fix(SessionFix::kArrivalStart)) arrive(p);
        }
        if (p.moby == 0) {
            ++p.skipped;
            continue;
        }
        if (p.scene_seen && p.ctx[1].size() == kHeroSize) after_scene(p);
        p.scene_seen = false;
        any = true;
    }
    if (!any) {
        g.respawn_want = 0;  // (a stale request never loses a later hero)
        return;
    }
    remember_ground(1);
    board_note();  // (F4c: a boarding asked in player 1's own hero frame, after the moby pass: player 1's)
    Player& first = g.ex.front();  // (the testing switches count player 2's frames)
    if (g.goto_level >= 0 && first.moby != 0 && first.since_place == g.goto_at) {  // (testing: a level change on every machine at the same frame, 40)
        const int32_t level = g.goto_id.empty() ? g.goto_level : level_slots_choose_id(g.goto_id);
        g.goto_level = -1;  // (once)
        if (level < 0) return;
        std::fprintf(stderr, "[multihero] game frame %llu: the level change to %d asked for (RAC1_MULTIHERO_GOTO)\n", g.game_frame, level);
        level_change_request(0, level);  // (as RAC1_GOTO and the debug menu's Levels tab ask it)
        level_exit_to(level);
        return;
    }
    if (g.scene_at_id >= 0 && !g.scene_at_p2 && first.moby != 0 && first.since_place == g.scene_at) {  // (testing: a scene in play with player 2 placed, section 37)
        std::fprintf(stderr, "[multihero] game frame %llu: scene %d started (RAC1_MULTIHERO_SCENE_AT)\n", g.game_frame, g.scene_at_id);
        const int32_t scene = g.scene_at_id;
        g.scene_at_id = -1;  // (once)
        cutscene_start(scene);
        if (lw(OV(0x0015f5c4)) != 0) return;  // (the scene runs: the extra players wait for play)
    }
    if (g.movie_at_n >= 0 && !g.movie_at_p2 && first.moby != 0 && first.since_place == g.movie_at) {  // (testing: a movie asked for in player 1's context, 15.17)
        std::fprintf(stderr, "[multihero] game frame %llu: movie %d started (RAC1_MULTIHERO_MOVIE_AT)\n", g.game_frame, g.movie_at_n);
        const int32_t n = g.movie_at_n;
        g.movie_at_n = -1;  // (once)
        g.movie_testing = 1;
        movie_play(n);
        g.movie_testing = 0;
        movie_origin_note(g.upd_player);
        if (lw(OV(0x0015f5c4)) != 0) return;  // (the movie runs: the extra players' frames are the movie's hook's)
    }
    g_inside = true;
    for (Player& p : g.ex) {
        if (p.moby == 0) continue;
        read_packet(p);
        if (p.equip_at != 0 && g.game_frame == p.equip_at) {  // (testing: RAC1_MULTIHERO_P<n>_EQUIP)
            const int32_t item = p.equip_item;
            const uint32_t slot = lwu(OV(0x00179ac0) + static_cast<uint32_t>(item) * 0x4c + 8);  // (the item's)
            if (slot < 7) std::memcpy(p.ctx[1].data() + offsetof(Hero, slot_requests) + slot * 4, &item, 4);
        }
        const int32_t queued[2] = {lw(OV(0x0015f424u)), lw(OV(0x0015f428u))};
#if defined(__WIIU__)
        frame_begin(p);
#else
        swap_player(p);
#endif
        g_frame_player = p.number;  // (also whose jets a spawn makes; testing: the queries' callers, 14.15)
        pad_read_packet(kPad, p.packet, 6);  // (the player's pad state, from its packet)
        // Keep polling each wheel and HUD during a shared quick-select pause.
        if (!online::wheel_pause && !(g.scene_play && g.down_at[p.number]) && !race::waiting_at_finish(p.number)) {
            if (hero_view().state != 0x1d && hero_view().state != 0x32) help_hint_update();
            advanced_other_hero_frame();
        }
        render_view_setup();  // (its view block, as its drawing leaves player 1's: the next frame's weapons read it)
        if (lw(OV(0x0015f5c4)) == 0) {  // (its HUD's frame, the quick select in it: as gameplay_frame's for player 1)
            hud_button();
            hud_update(1);
        }
        if (players_local_count() >= 2 || p.number == players_pad_player()) advanced_other_vibration();  // (his pad's, 20.6)
        remember_ground(p.number);
        g_frame_player = 0;
        queue_own(p, queued);
        if (lw(OV(0x0015f630)) != 0 && !g.board_was) {  // (F4c: a boarding asked in this player's hero frame)
            g.boarder = p.number;
            g.board_was = true;
        }
        if (g.vendor_at_on && p.number == 2 && p.since_place == g.vendor_at) {  // (testing: its PDA's Vendor, 12.22)
            g.vendor_at_on = false;
            std::fprintf(stderr, "[multihero] game frame %llu: player 2's PDA Vendor (RAC1_MULTIHERO_VENDOR_AT)\n", g.game_frame);
            g_frame_player = p.number;
            vendor_screen_start_tr(0);
            g_frame_player = 0;
        }
        if (g.scene_at_p2 && g.scene_at_id >= 0 && p.number == 2 && p.since_place == g.scene_at) {  // (testing, 12.24)
            std::fprintf(stderr, "[multihero] game frame %llu: scene %d started in player 2's frame (RAC1_MULTIHERO_SCENE_AT)\n",
                         g.game_frame, g.scene_at_id);
            const int32_t scene = g.scene_at_id;
            g.scene_at_id = -1;  // (once)
            cutscene_start(scene);
        }
        if (g.movie_at_p2 && g.movie_at_n >= 0 && p.number == 2 && p.since_place == g.movie_at) {  // (testing, 15.17)
            std::fprintf(stderr, "[multihero] game frame %llu: movie %d started in player 2's frame (RAC1_MULTIHERO_MOVIE_AT)\n", g.game_frame,
                         g.movie_at_n);
            const int32_t n = g.movie_at_n;
            g.movie_at_n = -1;  // (once)
            g.movie_testing = 2;
            movie_play(n);
            g.movie_testing = 0;
        }
        movie_origin_note(p.number);  // (F7 part 5: a movie asked for in its own frame)
        if (moment_mode(lw(OV(0x0015f5c4)))) {  // (its frame opened the Vendor or started a scene: its context stays, 12.22, 12.24)
#if defined(__WIIU__)
            frame_stays();
#endif
            vendor_begin(p.number);
            g_inside = false;
            return;
        }
#if defined(__WIIU__)
        frame_end(p);
#else
        swap_player(p);
#endif
    }
    if (const Player* k = player(g.kill_player == 1 ? 2 : g.kill_player);  // (testing: as the death's end or leaving the map does)
        g.kill_player != 0 && k != nullptr && k->moby != 0 && k->since_place + 1 == g.kill_at) {
        const int who = g.kill_player;
        g.kill_player = 0;  // (once: since_place starts again at a placing, the count would come round again)
        if (g.kill_die) {
            // (the game's own death, as the debug menu's Kill Ratchet (dev_kill_apply): health 0 and the death state;
            // its animation ends in hero_lost, which sets the respawn flag. Another player's under its context in place)
            Player* q = who == 1 ? nullptr : player(who);
            if (q == nullptr || q->ctx[1].size() == kHeroSize) {
                if (q != nullptr) swap_player(*q);
                const uint32_t sub = static_cast<uint32_t>(lw(kHero + 0x208c));
                const uint8_t form = static_cast<uint8_t>(lbu(kHero + 0x20a4));
                if (lbu(kHero + 0x20b1) == 0) {
                    sw(kHero + 0x22a8, 0);
                    if (sub != 0x14 && form != 2) hero_set_state(form == 1 ? 0x47 : 0x3d, 1);
                }
                if (q != nullptr) swap_player(*q);
            }
        } else if (who == 1) {
            sb(kHero + 0x20b1, 1);
        } else if (Player* q = player(who); q->ctx[1].size() == kHeroSize) {
#if defined(__WIIU__)
            q->ctx[1][ee_host_byte(0x20b1)] = 1;
#else
            q->ctx[1][0x20b1] = 1;
#endif
        }
        std::fprintf(stderr, "[multihero] game frame %llu: player %d made %s (RAC1_MULTIHERO_KILL)\n", g.game_frame, who,
                     g.kill_die ? "die" : "lost");
        kill_next();
    }
    if (g.respawn_want != 0) {  // (/respawn: the lost flag as the death's end sets it; deaths_check / deaths_countdown put the hero back)
        for (int n = 1; n <= kMaxPlayers; ++n) {
            if ((g.respawn_want & (1u << (n - 1))) == 0) continue;
            if (n == 1) {
                if (lbu(kHero + 0x20b1) == 0) sb(kHero + 0x20b1, 1);
#if defined(__WIIU__)
            } else if (Player* q = player(n); q != nullptr && q->moby != 0 && q->ctx[1].size() == kHeroSize && q->ctx[1][ee_host_byte(0x20b1)] == 0) {
                q->ctx[1][ee_host_byte(0x20b1)] = 1;
#else
            } else if (Player* q = player(n); q != nullptr && q->moby != 0 && q->ctx[1].size() == kHeroSize && q->ctx[1][0x20b1] == 0) {
                q->ctx[1][0x20b1] = 1;
#endif
            }
            std::fprintf(stderr, "[multihero] game frame %llu: player %d respawns (chat command)\n", g.game_frame, n);
        }
        g.respawn_want = 0;
    }
    deaths_check();
    g_inside = false;
    // each extra player's camera as a place the moby updates count too (frame_stages.h): the mobys near it are updated
    // even when player 1's camera is far (the same on every machine: the place is in its context, simulated everywhere)
    int centres = 0;
    for (Player& p : g.ex) {
        if (p.moby == 0) continue;
        ++p.runs;
        ++p.since_place;
        for (size_t i = 0; i < kCount; ++i) {
            if (kList[i].lo != kCamView || p.ctx[i].size() < 12 || centres >= kExtraViewCentresMax) continue;
            std::memcpy(g_extra_view_centre[centres], p.ctx[i].data(), 12);
            ++centres;
        }
    }
    g_extra_view_centres = centres;
}

// The drawing writes words the simulation reads (the M2 footprint's Render stage): newlib's random seed (render_frame draws
// random numbers every call) and words of the moby records (+0x31, the "update whatever the distance" flag
// moby_visible_queue reads; +0x20, the state; +0xbc). Two machines drawing different views would then simulate
// differently (the network run of d604d08 parted at player 2's first frame). With isolate on (the network's two heroes)
// the seed, every moby record and the spawned mobys' pvars are saved before the drawing and each byte the drawing changed
// is put back after it, on every machine: the simulation sees no drawing. The bytes put back are counted by offset.
const uint8_t* ram() { return ee_get_ram_base(); }
// The collision queries the drawing runs (the shadows' and the attachments' probes: docs/multi-hero.md 22) change the
// collision's own state, which the simulation's queries then read: the query counter (block +0x10, the stamp a query
// leaves in a moby's +0x9c and compares to skip a moby it already tested), the posed-joint cache (block +0x04 its eight
// 0x800-byte buffers, +0x08 its key ring, +0x0c its next slot: a moby posed by the drawing is found cached, or pushes
// another one out), the contact ring and its next index (+0x14), and the hit and hit list (native: g_coll_state). The
// EE ranges, each read in place (0 size when its pointer is not set):
struct CollRange {
    uint32_t at, size;
};
void coll_ranges(CollRange out[5]) {
    const uint32_t block = ovl_xlate_data(0x00173e40u);
    const uint32_t bufs = lwu(block + 0x04), ring = lwu(block + 0x08);
    out[0] = {block, 0x18};                                     // the head: tree, cache words, counter, ring index
    out[1] = {ovl_xlate_data(0x00177f00u), 0x200};              // the hit list's EE words (a list past 0x80 runs on into the ring)
    out[2] = {ovl_xlate_data(0x00178100u), 64 * 64};            // the contact ring
    out[3] = {bufs, bufs != 0 ? 8u * 0x800u : 0u};              // the posed-joint cache's buffers
    out[4] = {ring, ring != 0 ? 8u * 8u : 0u};                  // its key ring
}
// The leak finder's paths (docs/multi-hero.md 30): bytes the drawing changes that the simulation then reads, each put
// back after the drawing like the moby records. Veldin's addresses (translated on each level) unless `base`.
struct LeakCut {
    uint32_t at, size;
    bool base;  // (an address of the base program's: not translated)
    const char* what;
};
constexpr LeakCut kLeakCuts[] = {
    {0x0016ea40u, 0x200, false, "sparkles"},        // 16 slots: sparkles_draw clears a slot off screen (mem_fill32);
                                                    // spin_timers_update / sparkle_add / bolt_update read them
    {0x00161218u, 0x10, false, "water words"},     // current / previous / shown block, phase (nov_water_grid_update)
    {0x0015f63cu, 4, false, "nanotech master"},    // nanotech_update
    {0x0015f404u, 4, false, "scene flag"},         // low_detail, hud
    {0x00196cc0u, 0x40, false, "register table"},  // sub_0024f698's 16 slots
    {0x001410c0u, 0x20, true, "hero +0x1d70"},      // hero_slot_mobys_update (vec_1d80), the context swap
};
constexpr size_t kLeakCutCount = sizeof kLeakCuts / sizeof kLeakCuts[0];
static_assert(kLeakCutCount <= 8);

#if defined(__WIIU__)
// a third of `n` bytes, by whole lines of 32: from, to. `aside`: the two other cores' shares alone, the first's the smaller (its cache is a
// quarter of the second's, and what it copied has to be there still when it compares it)
struct Third {
    size_t from, to;
    Third(size_t n, int third, bool aside) {
        const size_t each = aside ? (n * 45 / 100 + 31) & ~size_t{31} : (n / 3 + 31) & ~size_t{31};
        if (aside) --third;
        from = third < 0 ? n : std::min(n, each * static_cast<size_t>(third));
        to = third < 0 || third == (aside ? 1 : 2) ? n : std::min(n, from + each);
    }
};
uint64_t g_put_back_thirds[2][2][kMobySize] = {};  // (the counts of the two other cores: the mobys' and the variables', by offset)
// The mobys' records and the spawned ones' variables kept before the drawing. `aside`: by the two other cores alone, the game's going on with
// what touches no moby (isolate_wait before what does)
struct MobysKeep {
    const uint8_t* from[2] = {};
    std::vector<uint8_t>* to[2] = {&g.mobys, &g.pvars};
    size_t n[2] = {};
    bool aside = false;
} g_mobys_keep;
// The lines of 32 bytes of a moby's record the drawing writes: +0x20 (its marks: +0x23, +0x31, +0x32, +0x37), and +0x60 to +0x9f (the effects' list,
// +0x60, and +0x9c). The other five of its eight are neither kept nor compared. What players_frame's report ("the drawing's
// writes put back, by offset") names beyond them with the cut off would be a write the cut leaves in the game
constexpr uint32_t kDrawnLines[2][2] = {{0x20, 0x40}, {0x60, 0xa0}};
bool drawn_lines() { return (room_cuts() & 1024) != 0; }
// a piece of 8 KB of the two ranges, of n[0] and n[1] bytes: which range, and its bytes (rac1_wiiu_pieces)
struct MobysPiece {
    static constexpr size_t kSize = 8192;
    static int count(size_t n) { return static_cast<int>((n + kSize - 1) / kSize); }
    static int count(const size_t (&n)[2]) { return count(n[0]) + count(n[1]); }
    int k;
    size_t from, to;
    MobysPiece(const size_t (&n)[2], int which) : k(which < count(n[0]) ? 0 : 1) {
        from = static_cast<size_t>(k == 0 ? which : which - count(n[0])) * kSize;
        to = std::min(n[k], from + kSize);
    }
};
void mobys_keep(bool aside) {
    MobysKeep& keep = g_mobys_keep;
    const uint32_t first = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0)), spawned = lwu(OV(0x0015ffdc)), pv = lwu(OV(0x0015ffe8));
    keep.n[0] = keep.n[1] = 0;
    keep.aside = aside;
    g.mobys_at = g.pvars_at = 0;
    if (first != 0 && end > first && end - first < 0x01000000u) g.mobys_at = first, keep.from[0] = ram() + (first & 0x01ffffffu), keep.n[0] = end - first;
    if (pv != 0 && spawned != 0 && end > spawned && end - spawned < 0x01000000u)
        g.pvars_at = pv, keep.from[1] = ram() + (pv & 0x01ffffffu), keep.n[1] = (end - spawned) / kMobySize * 0x80;
    for (int k = 0; k < 2; ++k)
        if (keep.to[k]->size() != keep.n[k]) keep.to[k]->resize(keep.n[k]);
    if (aside && (room_cuts() & 64) != 0)
        return rac1_wiiu_pieces([](void* with, int which, int) {
            const MobysKeep& kept = *static_cast<const MobysKeep*>(with);
            const MobysPiece p(kept.n, which);
            uint8_t* const to = kept.to[p.k]->data();
            const uint8_t* const from = kept.from[p.k];
            if (p.k != 0 || !drawn_lines()) {
                std::memcpy(to + p.from, from + p.from, p.to - p.from);
                return;
            }
            for (size_t m = p.from; m < p.to; m += kMobySize) {
                std::memcpy(to + m + kDrawnLines[0][0], from + m + kDrawnLines[0][0], kDrawnLines[0][1] - kDrawnLines[0][0]);
                std::memcpy(to + m + kDrawnLines[1][0], from + m + kDrawnLines[1][0], kDrawnLines[1][1] - kDrawnLines[1][0]);
            }
        }, &keep, MobysPiece::count(keep.n));
    (aside ? rac1_wiiu_aside : rac1_wiiu_in_three)([](void* with, int third) {
        const MobysKeep& kept = *static_cast<const MobysKeep*>(with);
        for (int k = 0; k < 2; ++k)
            if (const Third t(kept.n[k], third, kept.aside); t.to > t.from) std::memcpy(kept.to[k]->data() + t.from, kept.from[k] + t.from, t.to - t.from);
    }, &keep);
}
bool isolate_aside() { return (room_cuts() & 2) != 0 && !g.apart; }
// `size` bytes from EE `at` kept as `kept`'s entry `n`, in the buffer it had
void keep_range(std::vector<std::pair<uint32_t, std::vector<uint8_t>>>& kept, size_t n, uint32_t at, uint32_t size) {
    if (n >= kept.size()) kept.resize(n + 1);
    const uint8_t* const from = ram() + (at & 0x01ffffffu);
    kept[n].first = at;
    kept[n].second.assign(from, from + size);
}
#endif
void isolate_save() {
#if defined(__WIIU__)
    if (isolate_aside()) mobys_keep(true);
#endif
    g.coll_state = g_coll_state;
#if defined(__WIIU__)
    if (g.apart) g.cuts.clear();
    size_t cut = 0;
    if (!g.apart) {
        for (const LeakCut& c : kLeakCuts) {
            const uint32_t at = c.base ? c.at : ovl_xlate_data(c.at);
            keep_range(g.cuts, cut++, (at & 0x01ffffffu) + c.size > 0x02000000u ? 0 : at, (at & 0x01ffffffu) + c.size > 0x02000000u ? 0 : c.size);
        }
    }
#else
    g.cuts.clear();
    if (!g.apart) {
        for (const LeakCut& c : kLeakCuts) {
            const uint32_t at = c.base ? c.at : ovl_xlate_data(c.at);
            if ((at & 0x01ffffffu) + c.size > 0x02000000u) {
                g.cuts.push_back({0, {}});
                continue;
            }
            g.cuts.push_back({at, std::vector<uint8_t>(ram() + (at & 0x01ffffffu), ram() + (at & 0x01ffffffu) + c.size)});
        }
    }
#endif
    // the particles' flags (+1: bit 0x20 "drawn last frame", particles_draw.cpp): the leak finder's runs (section 29) saw
    // particles_update read them after the drawing, and the sim hash's particle part differ from the first tick
    g.parts_at = 0;
    g.part_flags.clear();
    if (!g.apart) {
        const uint32_t base = lwu(OV(0x0016016c));
        const int32_t high = lw(OV(0x00160174));
#if defined(__WIIU__)
        if (base != 0 && high >= -1 && high < 0x800 && (room_cuts() & 512) != 0) {
            g_particle_marks.taken.clear();
            g_particle_marks.end = base + (static_cast<uint32_t>(high) + 1) * 0x40;
        } else
#endif
        if (base != 0 && high >= -1 && high < 0x800) {  // (-1: none yet)
            g.parts_at = base;
            for (int32_t i = 0; i <= high; ++i) g.part_flags.push_back(static_cast<uint8_t>(lbu(base + static_cast<uint32_t>(i) * 0x40 + 1)));
        }
    }
    if (g.apart) {  // (the drawing kept apart puts back every EE byte itself, and keeps the drawing's for the picture:
        g.coll.clear();  // only the native collision state is left to this; section 26)
        g.mobys_at = g.pvars_at = 0;
        g.seed_at = 0;
        return;
    }
    CollRange cr[5];
    coll_ranges(cr);
#if defined(__WIIU__)
    size_t kept = 0;
    const bool joints = (room_cuts() & 256) != 0;
    if (joints) collide_detail::g_joints_kept.begin();
    for (const CollRange& r : cr) {
        const bool none = r.size == 0 || (r.at & 0x01ffffffu) + r.size > 0x02000000u || (joints && &r == &cr[3]);
        keep_range(g.coll, kept++, none ? 0 : r.at, none ? 0 : r.size);
    }
#else
    g.coll.clear();
    for (const CollRange& r : cr) {
        if (r.size == 0 || (r.at & 0x01ffffffu) + r.size > 0x02000000u) {
            g.coll.push_back({0, {}});
            continue;
        }
        g.coll.push_back({r.at, std::vector<uint8_t>(ram() + (r.at & 0x01ffffffu), ram() + (r.at & 0x01ffffffu) + r.size)});
    }
#endif
    g.seed_at = lwu(0x0012f76cu) + 0x58;  // (_impure_ptr's rand seed: libc.cpp)
    g.seed = lwu(g.seed_at);
#if defined(__WIIU__)
    if (!isolate_aside()) mobys_keep(false);
#else
    const uint32_t first = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0)), spawned = lwu(OV(0x0015ffdc)), pv = lwu(OV(0x0015ffe8));
    g.mobys.clear();
    g.pvars.clear();
    g.mobys_at = g.pvars_at = 0;
    if (first != 0 && end > first && end - first < 0x01000000u) {  // (read in place: only the writes back go through the accessors)
        g.mobys_at = first;
        g.mobys.assign(ram() + (first & 0x01ffffffu), ram() + (first & 0x01ffffffu) + (end - first));
    }
    if (pv != 0 && spawned != 0 && end > spawned && end - spawned < 0x01000000u) {
        g.pvars_at = pv;
        const uint32_t n = (end - spawned) / kMobySize * 0x80;
        g.pvars.assign(ram() + (pv & 0x01ffffffu), ram() + (pv & 0x01ffffffu) + n);
    }
#endif
}
// each byte of the RAM's image from EE `at` on that is not `was`'s put back, `changed(i)` told of it; 32 bytes at a time while nothing differs
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// (`from`, `to`: those of its bytes alone)
#endif
template <class Changed>
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
void put_back_bytes(uint32_t at, const std::vector<uint8_t>& was, Changed&& changed, size_t from = 0, size_t to = SIZE_MAX) {
#else
void put_back_bytes(uint32_t at, const std::vector<uint8_t>& was, Changed&& changed) {
#endif
    const uint8_t *const now = ram() + (at & 0x01ffffffu), *const old = was.data();
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    const size_t n = std::min(to, was.size());
    for (size_t i = from; i < n;) {
#else
    const size_t n = was.size();
    for (size_t i = 0; i < n;) {
#endif
        const size_t end = std::min(n, i + 32);
        if (end - i == 32) {
            uint32_t a[8], b[8];
            std::memcpy(a, now + i, 32);
            std::memcpy(b, old + i, 32);
            if (((a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]) | (a[3] ^ b[3]) | (a[4] ^ b[4]) | (a[5] ^ b[5]) | (a[6] ^ b[6]) | (a[7] ^ b[7])) == 0) {
                i = end;
                continue;
            }
        }
        for (; i < end; ++i) {
            if (now[i] == old[i]) continue;
            sb(ee_host_byte(at + static_cast<uint32_t>(i)), old[i]);  // (`was` and `now`: the RAM's image, raw)
            changed(i);
        }
    }
}
#if defined(__WIIU__)
// (begun while the game's core still puts back what the drawing was given: what that writes in a moby's record are the bytes kept here)
void mobys_put_back() {
    if (g.mobys_at == 0 && g.pvars_at == 0) return;
    if (g_mobys_keep.aside && (room_cuts() & 64) != 0)
        return rac1_wiiu_pieces([](void*, int which, int core) {
            const MobysPiece p(g_mobys_keep.n, which);
            const uint32_t stride = p.k == 0 ? kMobySize : 0x80u;
            uint64_t* const by_off = core != 0 ? g_put_back_thirds[core - 1][p.k] : p.k == 0 ? g.put_back_moby : g.put_back_pvars;
            const auto changed = [&](size_t i) { ++by_off[i % stride]; };
            if (p.k != 0 || !drawn_lines()) return put_back_bytes(p.k == 0 ? g.mobys_at : g.pvars_at, p.k == 0 ? g.mobys : g.pvars, changed, p.from, p.to);
            for (size_t m = p.from; m < p.to; m += kMobySize)
                for (const auto& lines : kDrawnLines) put_back_bytes(g.mobys_at, g.mobys, changed, m + lines[0], m + lines[1]);
        }, nullptr, MobysPiece::count(g_mobys_keep.n));
    (g_mobys_keep.aside ? rac1_wiiu_aside : rac1_wiiu_in_three)([](void*, int third) {
        for (int k = 0; k < 2; ++k) {
            const uint32_t at = k == 0 ? g.mobys_at : g.pvars_at, stride = k == 0 ? kMobySize : 0x80u;
            if (at == 0) continue;
            const std::vector<uint8_t>& was = k == 0 ? g.mobys : g.pvars;
            uint64_t* const by_off = third != 0 ? g_put_back_thirds[third - 1][k] : k == 0 ? g.put_back_moby : g.put_back_pvars;
            const Third t(was.size(), third, g_mobys_keep.aside);
            put_back_bytes(at, was, [&](size_t i) { ++by_off[i % stride]; }, t.from, t.to);
        }
    }, nullptr);
}
#endif
// The mark "drawn last time" (+1, bit 0x20) taken off the particles from `from` on: those the drawing itself made past the last there was as
// it began (the sparks of Batalia's banners, class 671, and the Snagglebeast's scorch marks on Umbris, class 1106, are made in their draw
// callbacks). The isolation had kept no mark for them, so each stayed as this machine's view had left it
void drawn_marks_clear(uint32_t from) {
    const int32_t high = lw(OV(0x00160174));
    if (high >= 0x800) return;
    const uint32_t end = lwu(OV(0x0016016c)) + static_cast<uint32_t>(high + 1) * 0x40;
    for (uint32_t p = from; p < end; p += 0x40) {
        const uint32_t now = lbu(p + 1);
        if ((now & 0x20u) == 0) continue;
        sb(p + 1, now & ~0x20u);
        ++g.put_back_parts;
    }
}
void isolate_restore() {
    if (g.seed_at != 0) sw(g.seed_at, g.seed);
#if defined(__WIIU__)
    collide_detail::g_joints_kept.put_back();
    if (g_particle_marks.end != 0) {  // (of the records the drawing took or freed, the mark each had: the first said last)
        for (size_t i = g_particle_marks.taken.size(); i-- > 0;) {
            const uint32_t a = (g_particle_marks.taken[i] & ~1u) + 1;
            const uint32_t now = lbu(a), was = (now & ~0x20u) | (g_particle_marks.taken[i] & 1u) << 5;
            if (now != was) {
                sb(a, was);
                ++g.put_back_parts;
            }
        }
        if (session_fix(SessionFix::kDrawnMarks)) drawn_marks_clear(g_particle_marks.end);
        g_particle_marks.end = 0;
    }
#endif
    for (size_t i = 0; i < g.part_flags.size(); ++i) {
        const uint32_t a = g.parts_at + static_cast<uint32_t>(i) * 0x40 + 1;
        const uint32_t now = lbu(a), was = (now & ~0x20u) | (g.part_flags[i] & 0x20u);  // (bit 0x20 only: a particle the
        if (now != was) {                                                                // drawing freed or took stays so)
            sb(a, was);
            ++g.put_back_parts;
        }
    }
    if (g.parts_at != 0 && session_fix(SessionFix::kDrawnMarks)) drawn_marks_clear(g.parts_at + static_cast<uint32_t>(g.part_flags.size()) * 0x40);
#if defined(__WIIU__)
    if (!isolate_aside()) mobys_put_back();
#else
    auto put_back = [](uint32_t at, const std::vector<uint8_t>& was, uint64_t* by_off, uint32_t stride) {
        put_back_bytes(at, was, [&](size_t i) { ++by_off[i % stride]; });
    };
    if (g.mobys_at != 0) put_back(g.mobys_at, g.mobys, g.put_back_moby, kMobySize);
    if (g.pvars_at != 0) put_back(g.pvars_at, g.pvars, g.put_back_pvars, 0x80);
#endif
    for (size_t k = 0; k < g.coll.size() && k < 5; ++k) {
        const uint32_t at = g.coll[k].first;
        const std::vector<uint8_t>& was = g.coll[k].second;
        if (at == 0) continue;
        put_back_bytes(at, was, [&](size_t) { ++g.put_back_coll[k]; });
    }
    for (size_t k = 0; k < g.cuts.size() && k < kLeakCutCount; ++k) {
        const uint32_t at = g.cuts[k].first;
        const std::vector<uint8_t>& was = g.cuts[k].second;
        if (at == 0) continue;
        put_back_bytes(at, was, [&](size_t) { ++g.put_back_cuts[k]; });
    }
    g_coll_state = g.coll_state;  // (the native hit and list: the EE words past +0x18 are only a flush's copy)
#if defined(__WIIU__)
    rac1_wiiu_aside_wait();
#endif
}

// Player 2's view (docs/multi-hero.md 12). The drawing feeds the simulation (the random seed, the moby records, the
// posed joints the attachments read: M2's runs parted on Novalis whatever was put back), so every machine draws player
// 1's view first, as single player does: the same simulation everywhere. A machine that shows player 2 then draws again
// with player 2's cameras exchanged in, under the EE memory journal's frame layer (ee_journal.h: each page saved at its
// first access; the classic journal stays free for the drawing's own uses); its packets are the ones displayed. At the
// next pass, once they are kicked to the display (frame_after_display), every byte that second drawing changed and that
// nothing changed since is put back: the simulation never sees it. The modern renderer may see both drawings in one frame
// (open).
struct Undo {
    std::vector<uint32_t> pages;
    std::vector<uint8_t> before, after;  // (each page as it was before the second drawing, and after it)
    std::vector<uint8_t> spr_before, spr_after;
    bool pending = false;
} g_undo;
bool g_second = false;
unsigned long long g_undone_bytes = 0, g_second_refused = 0;

// the player whose view this machine draws, when it is an extra player placed on this level (else null)
Player* viewed() {
    Player* p = player(g.view);
    return p != nullptr && p->moby != 0 ? p : nullptr;
}
void cameras_exchange(Player& p) {
    for (size_t i = 0; i < kCount; ++i)
        if (std::strncmp(kList[i].what, "camera", 6) == 0 && g.at[i] != 0 && !p.ctx[i].empty()) exchange(g.at[i], p.ctx[i]);
}

// one drawing per machine (the network's own view, docs/multi-hero.md section 18): player 2's cameras in place for the
// drawing (render_frame) and for the host's picture (prepare / draw, frame_view_swap); the drawing's writes into the
// camera ranges dropped (the same on every machine, whichever view it draws), with the seed and the moby records
// (isolate)
bool one_view_in = false;
// The view block the drawing computes (render_view_setup: the view and projection matrices 0x166c80..0x166dc0, the rows
// and the camera 0x16ccc0..0x16cd00) stays in EE memory after the frame, and the simulation reads it: point_on_screen
// (about forty callers: effects, enemies, pickups) tests points against the last drawn view. So after player 2's drawing
// the block is player 1's again (render_view_setup under player 1's camera: the bytes player 1's drawing leaves on the
// other machines), and player 2's is kept for the host's picture (view_block, exchanged in with the cameras)
constexpr uint32_t kViewBlocks[2][2] = {{0x00166c80u, 0x00166dc0u}, {0x0016ccc0u, 0x0016cd00u}};
std::vector<uint8_t> g_view_block;  // player 2's block while player 1's is in place (and the other way round)
void view_block_exchange() {
    size_t at = 0;
    for (const auto& b : kViewBlocks) at += b[1] - b[0];
    if (g_view_block.size() != at) return;
    at = 0;
    for (const auto& b : kViewBlocks)
        for (uint32_t a = ovl_xlate_data(b[0]), e = a + (b[1] - b[0]); a < e; a += 4, at += 4) {
            const uint32_t v = lwu(a);
            uint32_t w;
            std::memcpy(&w, g_view_block.data() + at, 4);
            if (v != w) sw(a, w);
            std::memcpy(g_view_block.data() + at, &v, 4);
        }
}
void view_block_take() {  // (player 2's block, as its drawing left it)
    size_t at = 0;
    for (const auto& b : kViewBlocks) at += b[1] - b[0];
    g_view_block.resize(at);
    at = 0;
    for (const auto& b : kViewBlocks)
        for (uint32_t a = ovl_xlate_data(b[0]), e = a + (b[1] - b[0]); a < e; a += 4, at += 4) {
            const uint32_t v = lwu(a);
            std::memcpy(g_view_block.data() + at, &v, 4);
        }
}
// the record whose cameras this machine's drawing shows (F7 part 4, 15.13): its own player's, but in a live scene that
// an extra player started (vendor_begin: that player in the hero slot, player 1's context in that player's record) the
// scene's own machine shows the slot (none) and player 1's machine that record
Player* shown() {
    if (private_scene() && g.vendor_player != 0) {
        if (g.view == g.vendor_player) return nullptr;
        if (g.view <= 1) {
            Player* p = player(g.vendor_player);
            return p != nullptr && p->moby != 0 && p->ctx[1].size() == kHeroSize ? p : nullptr;
        }
    }
    return viewed();
}
Player* g_one_view_p = nullptr;  // (the record exchanged in by one_view(true), exchanged back by one_view(false))
void one_view(bool in) {
    Player* p = in ? shown() : g_one_view_p;
    if (!g.one_drawing || p == nullptr || g_inside || in == one_view_in) return;
    one_view_in = in;
    g_one_view_p = in ? p : nullptr;
    cameras_exchange(*p);
}
// the camera ranges' bytes kept in `kept` (restore false) or put back from it (restore true); the bytes put back counted
uint32_t cameras_keep_in(std::vector<std::vector<uint8_t>>& kept, bool restore) {
    uint32_t changed = 0;
    for (size_t i = 0; i < kCount; ++i) {
        if (std::strncmp(kList[i].what, "camera", 6) != 0 || g.at[i] == 0) continue;
        if (kept.size() < kCount) kept.resize(kCount);
        std::vector<uint8_t>& k = kept[i];
        if (!restore) copy_in(g.at[i], k, kList[i].size);
        else if (k.size() == kList[i].size) put_back_bytes(g.at[i], k, [&](size_t) { ++changed; });
    }
    return changed;
}
void cameras_keep(bool restore) { cameras_keep_in(g.cam_kept, restore); }
#if defined(__WIIU__)
// one_view(true) and cameras_keep(false) at once, then cameras_keep(true) and one_view(false): the drawing works on a copy of the shown player's cameras, and
// that player's record holds the game's meanwhile. The same bytes in the same places, before, during and after, with three copies in place of two
// exchanges, a copy and a comparison
bool g_view_lent = false;
bool view_lend() {
    Player* const p = shown();
    if (!g.one_drawing || p == nullptr || g_inside || one_view_in) return false;
    one_view_in = g_view_lent = true;
    g_one_view_p = p;
    if (g.cam_kept.size() < kCount) g.cam_kept.resize(kCount);
    for (size_t i = 0; i < kCount; ++i) {
        if (std::strncmp(kList[i].what, "camera", 6) != 0 || g.at[i] == 0) continue;
        std::vector<uint8_t>&own = g.cam_kept[i], &record = p->ctx[i];
        if (record.empty()) {  // (a range every player shares: kept alone)
            copy_in(g.at[i], own, kList[i].size);
            continue;
        }
        own.swap(record);
        copy_in(g.at[i], record, static_cast<uint32_t>(own.size()));
        copy_out(g.at[i], own);
    }
    return true;
}
void view_take_back() {
    for (size_t i = 0; i < kCount; ++i) {
        if (std::strncmp(kList[i].what, "camera", 6) != 0 || g.at[i] == 0) continue;
        std::vector<uint8_t>&own = g.cam_kept[i], &record = g_one_view_p->ctx[i];
        if (record.empty()) {
            if (own.size() == kList[i].size) put_back_bytes(g.at[i], own, [](size_t) {});
            continue;
        }
        copy_out(g.at[i], record);
        record.swap(own);
    }
    one_view_in = g_view_lent = false;
    g_one_view_p = nullptr;
}
#endif
// F7 part 3 (15.12): on a machine showing its own player in another's scene, the scene's dialogue (volume group 2) heard
// by distance from the scene's hero (the hero slot): whole within 10 units, fading to nothing at 60. Only what this
// machine hears (snd989_dialog_gain: the voices' volume, nothing the game reads); 1 again out of such a scene
void scene_dialog_gain() {
    static float last = 1.0f;
    float gain = 1.0f;
    if (one_view_in && private_scene()) {
        if (const Player* p = g_one_view_p; p != nullptr && p->ctx[1].size() == kHeroSize) {
            float d2 = 0.0f;  // (the shown context's hero, as its record holds it, against the slot's)
            for (uint32_t k = 0; k < 3; ++k) {
                float a;
                std::memcpy(&a, p->ctx[1].data() + (kHeroPosX - kHero) + 4 * k, 4);
                const float d = a - u2f(lwu(kHeroPosX + 4 * k));
                d2 += d * d;
            }
            const float d = std::sqrt(d2);
            gain = d <= 10.0f ? 1.0f : d >= 60.0f ? 0.0f : 1.0f - (d - 10.0f) / 50.0f;
        }
    }
    if (std::fabs(gain - last) < 0.01f && !(gain == 1.0f && last != 1.0f)) return;
    if ((gain == 1.0f) != (last == 1.0f))
        std::fprintf(stderr, "[multihero] game frame %llu: the scene's voices %s\n", g.game_frame,
                     gain == 1.0f ? "heard whole again" : "heard from where this machine's player stands");
    last = gain;
    snd989_dialog_gain(gain);
}
void view_swap_one(bool in);
void apart_exchange(bool in);
void check_protect();
void leak_view_swap();
// The host's pictures (frame_stages.h g_picture_hook): the pipelined frame's draw and this frame's prepare and draw run
// game code outside the game frame. A collision query there moves the query counter (and the stamps of the mobys it tests)
// between two game frames; when that lands before or after a tick's queries depends on how this machine's host frames fall,
// so two machines' stamps part by one (the drop-in runs of eda10ee, docs/multi-hero-n.md 14.12). Over the network the
// collision's state is kept at each picture's start and put back at its end
struct PictureKeep {
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> ranges;
    CollState state{};
    bool on = false;
};
PictureKeep g_picture_keep;
unsigned long long g_picture_coll_put = 0;
void picture_hook(bool begin, int which) {
    PictureKeep& k = g_picture_keep;
    if (begin) {
        CollRange cr[5];
        coll_ranges(cr);
        k.ranges.clear();
        for (const CollRange& r : cr)
            if (r.size != 0) k.ranges.emplace_back(r.at, std::vector<uint8_t>(ram() + (r.at & 0x01ffffffu), ram() + (r.at & 0x01ffffffu) + r.size));
        k.state = g_coll_state;
        k.on = true;
        return;
    }
    if (!k.on) return;
    k.on = false;
    bool changed = std::memcmp(&k.state, &g_coll_state, sizeof k.state) != 0;
    uint32_t counter_before = 0, counter_after = 0;
    for (auto& [at, bytes] : k.ranges) {
        uint8_t* live = ee_get_ram_base() + (at & 0x01ffffffu);
        if (at == ovl_xlate_data(0x00173e40u) && bytes.size() >= 0x14) {
            std::memcpy(&counter_before, bytes.data() + 0x10, 4);
            std::memcpy(&counter_after, live + 0x10, 4);
        }
        if (std::memcmp(live, bytes.data(), bytes.size()) != 0) {
            changed = true;
            std::memcpy(live, bytes.data(), bytes.size());
        }
    }
    g_coll_state = k.state;
    if (changed && ++g_picture_coll_put <= 20)
        std::fprintf(stderr, "[multihero] game frame %llu: the %s changed the collision's state (counter %08x -> %08x): put back (%llu)\n",
                     g.game_frame, which == 0 ? "pipelined frame's draw" : "picture", counter_before, counter_after, g_picture_coll_put);
}

// The sounds' occlusion (frame_stages.h g_sound_queries_hook): sound_frame runs segment queries for the sound slots
// playing, the machine's own playback state (a sound's start and end follow 989snd's timing, reset at a join at
// slightly different moments). Each query takes a number from the counter and stamps the mobys it tests, sets the VU0
// contact registers, maybe the hit: on two machines the next tick's queries then differ by one (the drop-in runs of
// 47be838, multi-hero-n.md 14.16). Over the network all of it is kept at sound_frame's start and put back at its end,
// so the occlusion reads the simulation and changes nothing of it
struct SoundKeep {
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> ranges;
    std::vector<uint32_t> stamps;  // (each moby's +0x9c, from the first record)
    uint32_t m0 = 0;
    CollState state{};
    collide_detail::VuContact vu{};
    bool on = false;
};
SoundKeep g_sound_keep;
unsigned long long g_sound_coll_put = 0;
void sound_queries_hook(bool begin) {
    SoundKeep& k = g_sound_keep;
    if (begin) {
        CollRange cr[5];
        coll_ranges(cr);
#if defined(__WIIU__)
        size_t kept = 0;  // (in the buffers of the step before: five of them asked for and given back at each step cost as much as the copies)
        const bool joints = (room_cuts() & 256) != 0;
        if (joints) collide_detail::g_joints_kept.begin();
        for (const CollRange& r : cr)
            if (r.size != 0 && !(joints && &r == &cr[3])) keep_range(k.ranges, kept++, r.at, r.size);
        k.ranges.resize(kept);
#else
        k.ranges.clear();
        for (const CollRange& r : cr)
            if (r.size != 0) k.ranges.emplace_back(r.at, std::vector<uint8_t>(ram() + (r.at & 0x01ffffffu), ram() + (r.at & 0x01ffffffu) + r.size));
#endif
#if defined(__WIIU__)
        if ((room_cuts() & 16) != 0) {  // (each stamp a query makes is kept as it is made: no walk over every record, twice a step)
            collide_detail::g_stamps_kept.clear();
            collide_detail::g_stamps_kept_on = true;
            k.m0 = 0;
            k.stamps.clear();
            k.state = g_coll_state;
            k.vu = collide_detail::g_vu;
            k.on = true;
            return;
        }
#endif
        k.m0 = lwu(OV(0x0015ffd8));
        const uint32_t end = lwu(OV(0x0015ffe0));
        k.stamps.clear();
        if (k.m0 != 0 && end > k.m0 && end - k.m0 < 0x01000000u)
            for (uint32_t m = k.m0; m < end; m += kMobySize) k.stamps.push_back(lwu(m + 0x9c));
        k.state = g_coll_state;
        k.vu = collide_detail::g_vu;
        k.on = true;
        return;
    }
    if (!k.on) return;
    k.on = false;
#if defined(__WIIU__)
    if (collide_detail::g_stamps_kept_on) {
        collide_detail::g_stamps_kept_on = false;
        for (size_t i = collide_detail::g_stamps_kept.size(); i-- > 0;) moby_set_query_stamp(collide_detail::g_stamps_kept[i].moby, collide_detail::g_stamps_kept[i].was);
    }
#endif
    bool changed = std::memcmp(&k.state, &g_coll_state, sizeof k.state) != 0 || std::memcmp(&k.vu, &collide_detail::g_vu, sizeof k.vu) != 0;
#if defined(__WIIU__)
    if (collide_detail::g_joints_kept.put_back()) changed = true;
#endif
    for (auto& [at, bytes] : k.ranges) {
        uint8_t* live = ee_get_ram_base() + (at & 0x01ffffffu);
        if (std::memcmp(live, bytes.data(), bytes.size()) != 0) {
            changed = true;
            std::memcpy(live, bytes.data(), bytes.size());
        }
    }
    for (size_t i = 0; i < k.stamps.size(); ++i) {
        const uint32_t m = k.m0 + static_cast<uint32_t>(i) * kMobySize;
        if (lwu(m + 0x9c) != k.stamps[i]) changed = true, sw(m + 0x9c, k.stamps[i]);
    }
    g_coll_state = k.state;
    collide_detail::g_vu = k.vu;
    if (changed && ++g_sound_coll_put <= 3)
        std::fprintf(stderr, "[multihero] game frame %llu: the sounds' occlusion changed the collision's state: put back (%llu)\n",
                     g.game_frame, g_sound_coll_put);
}

// the listeners (src/host/sound_listeners.h): the camera in place and each other context's. A local split screen's, and over
// the network every machine's alike (the players' contexts are the session's, the same everywhere: which sounds start and
// stop is the session's), with this machine's own player marked: what it hears (snd_own_next) is from its own camera
int sound_listeners_hook(SoundListener* out, int max) {
    const bool net = g.net_me != 0;
#if defined(__WIIU__)
    // On Wii U all local heroes listen even on one TV view. Each listener
    // consumes random numbers and runs collision queries in sound_frame.
    if (g.on != 1 || lw(OV(0x0015f5c4)) != 0) return 0;
#else
    if (g.on != 1 || lw(OV(0x0015f5c4)) != 0 || (!net && players_local_count() < 2)) return 0;
#endif
    static const size_t view = range_of(kCamView);
    int n = 0;
    out[n] = SoundListener{};
    out[n].pos = camera_view().position.ref();
    out[n].rows = camera_view().rows.ref();
    out[n].under = camera_view().underwater;
    out[n].surface = hero_view().water_z;
    out[n].hero = hero_view().moby;
    out[n].own = net && g.net_me == 1;
    ++n;
    for (const Player& p : g.ex) {
        if (!net && p.source == Source::kNet) return 0;
        if (n >= max || p.moby == 0 || p.gone || view == kCount || p.ctx[view].size() != kList[view].size || p.ctx[1].size() != kHeroSize) continue;
        const uint8_t* c = p.ctx[view].data();
        out[n] = SoundListener{};
        std::memcpy(&out[n].pos, c, 16);
        std::memcpy(&out[n].rows, c + (0x00166fd0u - kCamView), sizeof(Mat4));
        std::memcpy(&out[n].under, c + (0x00167014u - kCamView), 4);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        std::memcpy(&out[n].surface, slot_hero(p) + offsetof(Hero, water_z), 4);
#else
        std::memcpy(&out[n].surface, p.ctx[1].data() + offsetof(Hero, water_z), 4);
#endif
        out[n].hero = p.moby;
        out[n].own = net && g.net_me == p.number;
        ++n;
    }
    return n;
}

// testing (RAC1_MULTIHERO_ITEMS_CHECK=1): which class each item buffer holds, and the mobys drawn from one that holds
// another class (an item shown with another's model): the first frame of each logged
std::vector<std::pair<uint32_t, uint32_t>> g_item_held;  // (buffer, class)
void item_class_hook(uint32_t dst, uint32_t cls) {
    for (auto& [at, c] : g_item_held)
        if (at == dst) {
            c = cls;
            return;
        }
    g_item_held.emplace_back(dst, cls);
}
void items_check() {
    struct Told {
        uint32_t moby, held;
        int frames;
    };
    static std::vector<Told> told;  // (said at the first frame, and once more if it lasts: a frame or two is the game's own)
    if (g_item_held.empty()) return;
    const uint32_t m0 = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));
    for (uint32_t m = m0; m != 0 && m < end; m += kMobySize) {
        if (lbu(m + 0x20) >= 0xfd) continue;
        const uint32_t at = lwu(m + 0x24), cls = static_cast<uint32_t>(lh(m + 0xa6));
        for (const auto& [buf, held] : g_item_held) {
            if (buf != at || held == cls) continue;
            auto t = std::find_if(told.begin(), told.end(), [&](const Told& k) { return k.moby == m && k.held == held; });
            if (t == told.end()) t = told.insert(told.end(), Told{m, held, 0});
            if (++t->frames != 1 && t->frames != 30) continue;
            std::fprintf(stderr, "[items] game frame %llu (frame %d of it): moby 0x%08x class %u drawn from buffer 0x%08x, which holds class %u (mode %d, player %d in place, hidden %x)\n",
                         g.game_frame, t->frames, m, cls, buf, held, lw(OV(0x0015f5c4)), g.upd_player, lhu(m + 0x34) & 0x81u);
        }
    }
}

void view_swap_hook(bool in) {  // (the host's picture: the drawing's bytes, then player 2's cameras and view block)
    if (in) leak_view_swap();  // (RAC1_MULTIHERO_LEAK_FIND: the picture's reads are not the simulation's)
    if (in) apart_exchange(true);
    view_swap_one(in);
    if (!in) {
        apart_exchange(false);
        check_protect();  // (RAC1_MULTIHERO_DRAW_APART=check)
    }
}
// (the picture's swap: in only when the last drawing was player 2's view (g_view_block_ok); out whenever it went in, so
// player 2's cameras and view block never stay in the simulation's memory. 8ccf47c let the in half run with the
// cameras refused (a scene began between the drawing and the picture) and skipped the out half: player 2's view
// block stayed in place for good, and the machines parted, docs/multi-hero.md 43)
// The picture's swap also leaves player 2's context as it found it: its camera ranges are kept at the in half and put
// back before the out half, so a write into them while the picture has them in place (whoever makes it) never reaches
// player 2's context. The run of a3e7c7e parted on p2:166dc0 alone from the level exit to player 2's placing on the
// next level: the guest, which shows player 2's view, froze player 2's camera range one step past the host's (each
// machine otherwise stepping through the same values), docs/multi-hero.md 51. Writes dropped are told (the first 20).
bool g_view_block_ok = false, g_view_swapped = false;
std::vector<std::vector<uint8_t>> g_picture_cams;
unsigned long long g_picture_dropped = 0, g_picture_drops = 0;
void view_swap_one(bool in) {
    if (!in) {
        if (!g_view_swapped) return;
        g_view_swapped = false;
        if (const uint32_t n = cameras_keep_in(g_picture_cams, true); n != 0) {
            g_picture_dropped += n;
            if (++g_picture_drops <= 20)
                std::fprintf(stderr, "[multihero] game frame %llu: the picture changed %u bytes of player 2's cameras (mode %d): dropped\n",
                             g.game_frame, n, static_cast<int32_t>(lw(OV(0x0015f5c4))));
        }
        one_view(false);
        view_block_exchange();
        return;
    }
    if (g_view_swapped || !g_view_block_ok || !g.one_drawing || shown() == nullptr || g_inside || one_view_in ||
        g_view_block.empty())
        return;
    one_view(true);
    cameras_keep_in(g_picture_cams, false);
    view_block_exchange();
    g_view_swapped = true;
}

// Local split screen (docs/multi-hero-n.md 12, S1): the host's hook for each view after the frame's own (frame_stages.h
// g_split_view_hook). `begin`: view v drawn as the one drawing draws a shown player (render_frame with its cameras, the
// isolation, its context laid, player 1's view block computed again after), then its cameras and view block put in place
// for the host's prepare and draw, as the picture's swap does; false when that player has no moby or the game is not in
// play (the host leaves its part dark). The end: the swap undone, the view setting back
// Each view's render_frame gets a packet buffer of its own, as a frame does: the frame's start flips the double-buffered
// packet (sub_002a0858) and puts its first tags (sub_00201040, packet_call_151b60, packet_call_display) before the
// drawing. Without that, 128d803's views appended to the frame's own chain, already drawn: the host walked both
// together (the MRP world worker's particles hung, as the old second drawing did) and with four views the chain ran past
// its buffer (a crash in texture_block_begin), docs/multi-hero-n.md 12.6. The views flip one after the other, from the
// frame's buffer on (view 2 in the other buffer, view 3 in the frame's, view 4 in the other again): 3ff9cdf put the
// frame's words back after each view, so views 3 and 4 were built in the buffer view 2 had just used, and with three or
// more views the MRP world's build hung in particles_vu1 (12.7; two views, one extra buffer use a frame, ran). The frame's
// packet words are put back once, after the last view (the host's (0, false)), so the next frame flips as it would have:
// the buffers the views overwrote held chains already shown (pipelining is off while split)
int g_split_saved_view = 1;
bool g_split_saved_one = false;
bool g_split_packet_kept = false;  // (the frame's packet words kept at its first view, put back after its last)
constexpr uint32_t kPacketWords[] = {0x001611c0u, 0x001611c4u, 0x001611d0u, 0x0015f5f8u, 0x00166c00u - 0x7604};
uint32_t g_split_packet[sizeof kPacketWords / sizeof kPacketWords[0]] = {};
// Each extra view's drawing is put back whole once its picture is drawn (docs/multi-hero-n.md 12.10): its render_frame
// runs under the EE journal's frame layer and, at the view's end, every byte it changed that nothing changed since is
// as it was before it (the scratchpad too), as the second drawing's undo does (after_display). The isolation covers
// the paths the network found, but a split frame draws twice: a337a39's (n1) parted at a scene's start (frame 759,
// mode 2), the frame after a split frame, with the seed and the particles spawned different. With the put-back the
// simulation sees only the frame's own drawing, player 1's, as in single player, whatever the views drew
Undo g_split_undo;
// Each view's own HUD (docs/multi-hero-n.md 12.12, S2): the shown player's HUD words, part and hero block in place for
// hud_draw alone, then back (hud_draw_hook). What the drawing writes in the HUD's words stays out of the player's context:
// the simulation's bytes do not depend on the view. RAC1_MULTIHERO_SPLIT_HUD=0: every view shows player 1's HUD (12.5)
bool g_split_hud = true;
extern Player* g_one_view_p;
Player* g_hud_drawn = nullptr;
std::vector<std::vector<uint8_t>> g_hud_kept;
bool g_hud_p1_kept = false;  // (player 1's HUD words kept for this drawing)
void hud_draw_hook(bool begin) {
    if (begin) {
        g_hud_drawn = g_split_hud && one_view_in ? g_one_view_p : nullptr;
        g_hud_kept.resize(kCount);
    }
    Player* const p = g_hud_drawn;
    if (p == nullptr) {
        // (over the network, player 1's own drawn by the machines that show it and not by the others: what it writes dropped
        // too, or player 1's HUD parts the machines; seen while the Vendor keeps those bytes in an extra player's record)
        if (begin) g_hud_p1_kept = g.on == 1 && !g_inside && !g.ex.empty() && g.ex[0].source == Source::kNet && g.vendor_player == 0 &&
                                   lw(OV(0x0015f5c4)) == 0;
        if (!g_hud_p1_kept) return;
        for (size_t i = 0; i < kCount; ++i) {
            if (std::strncmp(kList[i].what, "hud", 3) != 0 || g.at[i] == 0) continue;
            if (begin) {
                g_hud_kept[i].assign(ram() + g.at[i], ram() + g.at[i] + kList[i].size);
                continue;
            }
            for (uint32_t b = 0; b < kList[i].size; ++b)
                if (lbu(ee_host_byte(g.at[i] + b)) != g_hud_kept[i][b]) sb(ee_host_byte(g.at[i] + b), g_hud_kept[i][b]);  // (the raw image's layout)
        }
        if (!begin) g_hud_p1_kept = false;
        return;
    }
    for (size_t i = 0; i < kCount; ++i) {
        const bool hud = std::strncmp(kList[i].what, "hud", 3) == 0;
        if ((!hud && kList[i].part == 0 && kList[i].lo != kHero) || g.at[i] == 0 || p->ctx[i].empty()) continue;
        if (begin && hud) g_hud_kept[i] = p->ctx[i];
        exchange(g.at[i], p->ctx[i]);
        if (!begin && hud) p->ctx[i] = g_hud_kept[i];
    }
    quick_rings_hero_swap(p->number);  // (its wheel's ring, dots and fade: host state, not in the ranges)
    options_swap(*p);                  // (one ring or three)
    if (!begin) g_hud_drawn = nullptr;
}
// A queued draw callback of an extra player's own moby (an item copy, a jet, or the player's moby for the hero's glows,
// queue_own): drawn with that player's hero and effects in place, as it was updated, whatever the view. What the drawing
// writes stays out of the context, as the HUD's
Player* g_callback_p = nullptr;
std::vector<std::vector<uint8_t>> g_callback_kept;
float vehicle_fade() {
    const auto* active = g.activities.current(rac::net::coop_player_id(g.view));
    if (!active || !fighter(lh(active->entity + 0xa6))) return 0.f;
    return std::clamp(lwc1(activity_fade(active->entity)), 0.f, 1.f);
}

// The three ship callbacks update lock-on, help and timers while drawing.
// Swapping the pilot's camera, hero and pad here keeps those writes identical
// on each machine, including the machine whose own picture is on foot.
bool ship_draw_hook(uint32_t ship, bool begin) {
    const auto owner = g.activities.owner(ship);
    if (!owner) return true;
    const int pilot = rac::net::coop_player_of(*owner);
    const bool visible = g.activities.visible(ship, static_cast<rac::ViewId>(g.view - 1));
    if (begin && !g.ex.empty() && g.ex.front().since_place == 180 && std::getenv("RAC1_MULTIHERO_POKITARU"))
        std::printf("[actor] ship view=%d pilot=%d hud=%d\n", g.view, pilot, visible);
    Player* p = pilot == g.upd_player ? nullptr : player(pilot == 1 ? g.upd_player : pilot);
    auto hero_and_pad = [&] {
        if (p && p->placed_now()) {
            exchange(kPad, p->ctx[0]);
            exchange(kHero, p->ctx[1]);
        }
    };
    if (begin) {
        hero_and_pad();
        if (!visible) {
            if (g_one_view_p) cameras_exchange(*g_one_view_p);
            if (p) cameras_exchange(*p);
            render_view_setup();
        }
    } else {
        if (!visible) {
            if (p) cameras_exchange(*p);
            if (g_one_view_p) cameras_exchange(*g_one_view_p);
            render_view_setup();
        }
        hero_and_pad();
    }
    return visible;
}

void draw_callback_hook(uint32_t arg, bool begin) {
    if (begin) {
        g_callback_p = nullptr;
        if (g.on != 1 || g_inside || g.vendor_player != 0 || g.upd_player != 1) return;
        for (Player& p : g.ex) {
            if (!p.placed_now()) continue;
            bool own = arg == p.moby;
            const uint32_t m0 = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));
            own = own || (is_moby(arg, m0, end) && is_jet(arg) && jet_owner(arg) == p.number);
            // (an item taken in hand since the placing: named by the hero block only)
            for (uint32_t k = 0; k < 7 && !own; ++k)
                for (uint32_t f : {0x20u, 0x24u, 0x2cu}) {
                    uint32_t v;
                    std::memcpy(&v, p.ctx[1].data() + 0x1070 + k * 0x50 + f, 4);
                    own = own || (v != 0 && v == arg && v != m0);
                }
            if (own) {
                g_callback_p = &p;
                break;
            }
        }
        g_callback_kept.resize(kCount);
    }
    Player* const p = g_callback_p;
    if (p == nullptr) return;
    for (size_t i = 0; i < kCount; ++i) {
        const bool fx = std::strncmp(kList[i].what, "effect", 6) == 0;
        if ((!fx && kList[i].lo != kHero) || g.at[i] == 0 || p->ctx[i].empty()) continue;
#if defined(__WIIU__)
        // (the same bytes with half the copies: the game's kept and the player's put over them, then the game's back)
        if ((room_cuts() & 4) != 0) {
            if (begin) copy_in(g.at[i], g_callback_kept[i], static_cast<uint32_t>(p->ctx[i].size())), copy_out(g.at[i], p->ctx[i]);
            else copy_out(g.at[i], g_callback_kept[i]);
            continue;
        }
#endif
        if (begin) g_callback_kept[i] = p->ctx[i];
        exchange(g.at[i], p->ctx[i]);
        if (!begin) p->ctx[i] = g_callback_kept[i];
    }
    if (!begin) g_callback_p = nullptr;
}
unsigned long long g_split_undone = 0, g_split_unjournaled = 0;
void split_undo_put_back() {
    if (!g_split_undo.pending) return;
    const CostScope cs(g_cost.split_keep);
    g_split_undo.pending = false;
    const uint8_t* now = ram();
    for (size_t i = 0; i < g_split_undo.pages.size(); ++i) {
        const uint32_t base = g_split_undo.pages[i] * 4096;
        const uint8_t* b = g_split_undo.before.data() + i * 4096;
        const uint8_t* a = g_split_undo.after.data() + i * 4096;
        for (uint32_t w = 0; w < 4096; w += 64) {  // (most of a page is as it was)
            if (std::memcmp(b + w, a + w, 64) == 0) continue;
            for (uint32_t k = w; k < w + 64; ++k) {
                if (b[k] == a[k] || now[base + k] != a[k]) continue;
#if defined(__WIIU__)
                sb(ee_host_byte(base + k), b[k]);  // (raw images)
#else
                sb(base + k, b[k]);
#endif
                ++g_split_undone;
            }
        }
    }
    const uint8_t* spr_now = ee_get_scratchpad_base();
    for (size_t k = 0; k < g_split_undo.spr_before.size(); ++k) {
        if (g_split_undo.spr_before[k] == g_split_undo.spr_after[k] || spr_now[k] != g_split_undo.spr_after[k]) continue;
#if defined(__WIIU__)
        sb(ee_host_byte(0x70000000u + static_cast<uint32_t>(k)), g_split_undo.spr_before[k]);
#else
        sb(0x70000000u + static_cast<uint32_t>(k), g_split_undo.spr_before[k]);
#endif
        ++g_split_undone;
    }
}
bool split_view_hook(int v, bool begin) {
    if (v == 0) {  // (the frame's views done)
        if (g_split_packet_kept)
            for (size_t i = 0; i < sizeof kPacketWords / sizeof kPacketWords[0]; ++i) sw(ovl_xlate_data(kPacketWords[i]), g_split_packet[i]);
        g_split_packet_kept = false;
        return true;
    }
    if (begin) {
        // (view v's player: v, or over the network this machine's v-th local player, multi-hero-n.md 13.2)
        const int number = v - 1 < static_cast<int>(g.split_list.size()) ? g.split_list[static_cast<size_t>(v - 1)] : v;
        Player* p = player(number);
        if (p == nullptr || p->moby == 0 || g_inside || lw(OV(0x0015f5c4)) != 0) return false;
        // (view 1's picture swap out first: the host puts it in before view 1's prepare and out only after the whole
        // frame's drawing (frame_view_swap), so with view 1 another player's (over the network: the machine's own,
        // 13.2) its cameras and view block were still in place here, and this view's drawing exchanged them with its
        // own player's context: the l5 runs parted from tick 0. Its later out half then finds nothing in: a no-op)
        view_swap_one(false);
        // (a menu or a Vendor that ended this frame: player 1's context back now. The moby pass of the view's drawing did it,
        // and the view's bytes put back then undid it in memory alone: two players' contexts mixed, a crash with three)
        vendor_end_check();
        g_split_saved_view = g.view;
        g_split_saved_one = g.one_drawing;
        g.view = number;
        g.one_drawing = true;
        if (!g_split_packet_kept)
            for (size_t i = 0; i < sizeof kPacketWords / sizeof kPacketWords[0]; ++i) g_split_packet[i] = lwu(ovl_xlate_data(kPacketWords[i]));
        g_split_packet_kept = true;
        sub_002a0858();
        sub_00201040();
        packet_call_151b60();
        packet_call_display();
#if defined(__WIIU__)
        // The host keeps the draw state, including the packet flip.
        g_wiiu_extra_draw = true;
        render_frame();
        g_wiiu_extra_draw = false;
#else
        const bool journal = !ee_frame_journal_on() && !ee_journal_active();
        if (journal) ee_frame_journal_start();
        else ++g_split_unjournaled;
        render_frame();
        if (journal) {
            const CostScope cs(g_cost.split_keep);
            EeFrameRecord rec;
            const bool ok = ee_frame_journal_cut(rec);
            ee_frame_journal_stop();
            if (ok) {
                g_split_undo.pages = std::move(rec.pages);
                g_split_undo.before = std::move(rec.before);
                g_split_undo.after.resize(g_split_undo.pages.size() * 4096);
                for (size_t i = 0; i < g_split_undo.pages.size(); ++i)
                    std::memcpy(g_split_undo.after.data() + i * 4096, ram() + static_cast<size_t>(g_split_undo.pages[i]) * 4096, 4096);
                g_split_undo.spr_before = std::move(rec.spr_before);
                const uint8_t* spr = ee_get_scratchpad_base();
                g_split_undo.spr_after.assign(spr, spr + g_split_undo.spr_before.size());
                g_split_undo.pending = true;
            } else {
                ++g_split_unjournaled;
            }
        }
#endif
        view_swap_one(true);
        return true;
    }
    view_swap_one(false);
    split_undo_put_back();  // (after the swap's out half: the view's cameras and block back first)
    g.view = g_split_saved_view;
    g.one_drawing = g_split_saved_one;
    return true;
}

void second_drawing(Player& p) {
    if (ee_frame_journal_on() || ee_journal_active()) {  // (the rollback probe's layer, or a journal left on: no second view)
        ++g_second_refused;
        return;
    }
    cameras_exchange(p);
    ee_frame_journal_start();
    g_second = true;
    render_frame();
    g_second = false;
    EeFrameRecord rec;
    const bool ok = ee_frame_journal_cut(rec);
    ee_frame_journal_stop();
    cameras_exchange(p);
    if (!ok) return;
    g_undo.pages = std::move(rec.pages);
    g_undo.before = std::move(rec.before);
    g_undo.after.resize(g_undo.pages.size() * 4096);
    for (size_t i = 0; i < g_undo.pages.size(); ++i)
        std::memcpy(g_undo.after.data() + i * 4096, ram() + static_cast<size_t>(g_undo.pages[i]) * 4096, 4096);
    g_undo.spr_before = std::move(rec.spr_before);
    const uint8_t* spr = ee_get_scratchpad_base();
    g_undo.spr_after.assign(spr, spr + g_undo.spr_before.size());
    g_undo.pending = true;
    ++g.views;
}

// the second drawing's bytes put back (those nothing changed since), after its packets went to the display
void after_display() {
    if (!g_undo.pending) return;
    g_undo.pending = false;
    const uint8_t* now = ram();
    for (size_t i = 0; i < g_undo.pages.size(); ++i) {
        const uint32_t base = g_undo.pages[i] * 4096;
        const uint8_t* b = g_undo.before.data() + i * 4096;
        const uint8_t* a = g_undo.after.data() + i * 4096;
        for (uint32_t k = 0; k < 4096; ++k) {
            if (b[k] == a[k] || now[base + k] != a[k]) continue;
#if defined(__WIIU__)
            sb(ee_host_byte(base + k), b[k]);  // (raw images)
#else
            sb(base + k, b[k]);
#endif
            ++g_undone_bytes;
        }
    }
    const uint8_t* spr_now = ee_get_scratchpad_base();
    for (size_t k = 0; k < g_undo.spr_before.size(); ++k) {
        if (g_undo.spr_before[k] == g_undo.spr_after[k] || spr_now[k] != g_undo.spr_after[k]) continue;
#if defined(__WIIU__)
        sb(ee_host_byte(0x70000000u + static_cast<uint32_t>(k)), g_undo.spr_before[k]);
#else
        sb(0x70000000u + static_cast<uint32_t>(k), g_undo.spr_before[k]);
#endif
        ++g_undone_bytes;
    }
}

// The drawing kept apart (docs/multi-hero.md 23). Putting back what the drawing writes, path by path (the seed, the moby
// records, the view block, the collision state), still left paths (e2 runs: the particles' "drawn" flags, lists the
// drawing fills, packet words in the level's data), and each machine draws its own view. So, over the network, the whole
// drawing runs under the EE memory journal's frame layer (ee_journal.h: each page saved at its first access, the
// scratchpad whole) and, right after it, every page it changed is put back as it was before it: the rest of the frame (the
// frame's end, the next frame's simulation) sees no drawing at all, the same on every machine whatever it drew. The
// drawing's bytes are kept and exchanged in only for the host's picture (prepare / draw, frame_view_swap), then out again.
// The drawing then starts each frame from the simulation's memory (a state it keeps for itself from frame to frame, the
// particles' "drawn last frame" flags say, is lost: the picture may differ from single player's there; open).
struct ShadowPage {
    uint32_t page = 0;
    std::vector<uint8_t> draw, sim;  // (4 KB each: the drawing's bytes, and the simulation's as they were put back)
};
struct Apart {
    bool on = false;                   // (the tracking runs for this drawing)
    bool by_journal = false;           // (this drawing tracked by the EE journal's frame layer, not by page protection)
    uint64_t barriers = 0;             // (ee_frame_journal_barriers at the start: a RAM resize inside drops the record)
    // the drawing's shadow (section 27): its own bytes, page by page, carried from drawing to drawing
    std::vector<ShadowPage> shadow;
    std::vector<int32_t> shadow_at;    // page -> index in shadow, -1 none
    // the shadow's bytes laid over the simulation's for this drawing: page index in shadow, offset, the simulation's byte
    struct Laid {
        uint32_t idx;
        uint16_t k;
        uint8_t sim;
    };
    std::vector<Laid> laid;
    std::vector<uint8_t> sim_saved;    // (the simulation's bytes while the picture has the drawing's in: shadow order)
    std::vector<uint8_t> spr_before, spr_after, spr_sim;  // (the scratchpad: before the drawing, after it, the sim's in the picture)
    bool in = false;
    bool journal_only = false;         // (RAC1_MULTIHERO_DRAW_APART=journal: tracked, nothing put back: section 26)
    unsigned long long frames = 0, pages_put = 0, bytes_put = 0, refused = 0, dropped = 0, foreign = 0, laid_bytes = 0;
} g_apart;

ShadowPage* shadow_of(uint32_t page, bool make) {
    if (g_apart.shadow_at.size() <= page) g_apart.shadow_at.resize(static_cast<size_t>(page) + 1, -1);
    int32_t& at = g_apart.shadow_at[page];
    if (at < 0) {
        if (!make) return nullptr;
        at = static_cast<int32_t>(g_apart.shadow.size());
        g_apart.shadow.push_back({page, std::vector<uint8_t>(4096), std::vector<uint8_t>(4096)});
    }
    return &g_apart.shadow[static_cast<size_t>(at)];
}

// The page tracker (Linux x86-64; section 27): the EE RAM block write-protected for the drawing; the first write to a page
// faults, the handler copies the page as it was into a pool set aside beforehand, opens the page and returns. Only the
// game thread's writes are the drawing's; a page another thread writes meanwhile is noted foreign (left as it is: not
// put back). Cheaper than the journal (which saves every page the drawing reads too, on the accessors' slow path), and it
// sees writes through any pointer.
#ifdef RAC1_APART_CHECK
constexpr uint32_t kPoolPages = 4096;  // (16 MB set aside: a drawing writes some 250 pages)
struct Track {
    std::atomic<bool> active{false};
    uint8_t* base = nullptr;
    uint64_t size = 0;
    long game_tid = 0;
    std::vector<uint8_t> state;   // per page: 0 protected, 1 saved, 2 foreign (written by another thread)
    std::vector<uint8_t> pool;    // the saved pages' bytes
    std::vector<uint32_t> pages;  // the saved pages, in pool order
    std::atomic<uint32_t> used{0};
    std::atomic<bool> overflow{false};
    std::atomic<uint64_t> foreign{0};
} g_track;
#endif

// The check (RAC1_MULTIHERO_DRAW_APART=check, Linux x86-64; docs/multi-hero.md 25): from the end of the picture's view
// swap to the start of the next game frame, the pages put back are protected (PROT_NONE). Any access to one meanwhile
// (a renderer's thread, the host's main loop after prepare / draw) faults: the handler notes the page, the thread, the
// instruction and whether it wrote, opens the page again and returns, so the access completes. The next game frame
// opens them all and logs what was noted (each instruction once).
#ifdef RAC1_APART_CHECK
constexpr int kCheckNotes = 256;
struct CheckNote {
    uint32_t page;
    uint32_t write;
    long tid;
    uintptr_t pc;
};
CheckNote g_check_notes[kCheckNotes];
std::atomic<int> g_check_count{0};
std::vector<uint32_t> g_check_pages;  // (protected now)
uint8_t* g_check_mem = nullptr;
uint64_t g_check_size = 0;
long g_check_main_tid = 0;
struct sigaction g_check_prev {};
bool g_check_installed = false;

// The leak finder (RAC1_MULTIHERO_LEAK_FIND=1, Linux x86-64; docs/multi-hero.md 28): which code outside the drawing
// touches the bytes the drawing changed. The drawing's written pages are found by the page tracker; the pages whose bytes
// it changed are then protected (PROT_NONE) whenever code other than the drawing runs on the game's memory: from the
// drawing's end to the picture's view swap, and from the next game frame's start to the next drawing. The first access to
// such a page in each stretch faults: the handler notes address, instruction, thread and kind, opens the page and returns.
// A note whose bytes (16 from its address) include one the drawing changed names a path from the drawing into the
// simulation (or, written, an overwrite); each instruction is logged once with its counts.
constexpr int kLeakNotes = 8192;
thread_local int64_t t_leak_pending = -1;  // (the page opened for one instruction on this thread: SIGTRAP closes it)
struct LeakNote {
    uint32_t addr;
    uint32_t write;
    long tid;
    uintptr_t pc;
    uintptr_t ret;  // (the word at the stack's top: a leaf's return address, e.g. memcpy's caller; a guess otherwise)
};
LeakNote g_leak_notes[kLeakNotes];
std::atomic<int> g_leak_count{0};
std::atomic<bool> g_leak_armed{false};
uint8_t* g_leak_base = nullptr;
uint64_t g_leak_size = 0;
std::vector<uint8_t> g_leak_state;      // per page: 1 protected now
std::vector<uint32_t> g_leak_pages;     // the pages the last drawing changed
std::vector<int32_t> g_leak_mask_at;    // page -> index in g_leak_masks, -1
std::vector<std::vector<uint8_t>> g_leak_masks;  // (4096 bytes each: 1 where the drawing changed the byte)

void check_on_signal(int sig, siginfo_t* info, void* ctx) {
    const uintptr_t a = reinterpret_cast<uintptr_t>(info->si_addr);
    // the page tracker's write faults
    if (g_track.active.load(std::memory_order_acquire)) {
        const uintptr_t tb = reinterpret_cast<uintptr_t>(g_track.base);
        if (a >= tb && a < tb + g_track.size) {
            const uint32_t page = static_cast<uint32_t>((a - tb) >> 12);
            uint8_t* p = g_track.base + static_cast<uint64_t>(page) * 4096;
            if (g_track.state[page] == 0) {
                if (static_cast<long>(syscall(SYS_gettid)) == g_track.game_tid) {
                    const uint32_t n = g_track.used.fetch_add(1);
                    if (n < kPoolPages) {
                        std::memcpy(g_track.pool.data() + static_cast<size_t>(n) * 4096, p, 4096);
                        g_track.pages[n] = page;
                    } else {
                        g_track.overflow.store(true);
                    }
                    g_track.state[page] = 1;
                } else {
                    g_track.state[page] = 2;
                    g_track.foreign.fetch_add(1);
                }
            }
            mprotect(p, 4096, PROT_READ | PROT_WRITE);
            return;
        }
    }
    if (g_leak_armed.load(std::memory_order_acquire)) {
        const uintptr_t lb = reinterpret_cast<uintptr_t>(g_leak_base);
        if (a >= lb && a < lb + g_leak_size) {
            const uint32_t page = static_cast<uint32_t>((a - lb) >> 12);
            if (page < g_leak_state.size() && g_leak_state[page] != 0) {
                ucontext_t* uc = static_cast<ucontext_t*>(ctx);
                const uint32_t addr = static_cast<uint32_t>(a - lb);
                bool changed = false;  // (the 16 bytes from the address: one the drawing changed?)
                for (uint32_t b = 0; b < 16 && !changed; ++b) {
                    const uint32_t x = addr + b, pg = x >> 12;
                    if (pg < g_leak_mask_at.size() && g_leak_mask_at[pg] >= 0)
                        changed = g_leak_masks[static_cast<size_t>(g_leak_mask_at[pg])][x & 4095] != 0;
                }
                if (changed) {
                    const int n = g_leak_count.fetch_add(1);
                    if (n < kLeakNotes)
                        g_leak_notes[n] = {addr, static_cast<uint32_t>((uc->uc_mcontext.gregs[REG_ERR] >> 1) & 1),
                                           static_cast<long>(syscall(SYS_gettid)), static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_RIP]),
                                           *reinterpret_cast<const uintptr_t*>(uc->uc_mcontext.gregs[REG_RSP])};
                }
                // (the page opened for this one instruction: the trap flag stops right after it, and SIGTRAP protects the
                // page again, so every access is seen, not only each page's first)
                mprotect(g_leak_base + static_cast<uint64_t>(page) * 4096, 4096, PROT_READ | PROT_WRITE);
                t_leak_pending = static_cast<int64_t>(page);
                uc->uc_mcontext.gregs[REG_EFL] |= 0x100;
                return;
            }
        }
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(g_check_mem);
    if (g_check_mem != nullptr && a >= base && a < base + g_check_size) {
        const uint32_t page = static_cast<uint32_t>((a - base) >> 12);
        const ucontext_t* uc = static_cast<const ucontext_t*>(ctx);
        const int n = g_check_count.fetch_add(1);
        if (n < kCheckNotes)
            g_check_notes[n] = {page, static_cast<uint32_t>((uc->uc_mcontext.gregs[REG_ERR] >> 1) & 1),
                                static_cast<long>(syscall(SYS_gettid)), static_cast<uintptr_t>(uc->uc_mcontext.gregs[REG_RIP])};
        mprotect(g_check_mem + static_cast<uint64_t>(page) * 4096, 4096, PROT_READ | PROT_WRITE);
        return;
    }
    // (not ours: the handler before, or the default)
    if (g_check_prev.sa_flags & SA_SIGINFO) {
        if (g_check_prev.sa_sigaction != nullptr) return g_check_prev.sa_sigaction(sig, info, ctx);
    } else if (g_check_prev.sa_handler != SIG_DFL && g_check_prev.sa_handler != SIG_IGN && g_check_prev.sa_handler != nullptr) {
        return g_check_prev.sa_handler(sig);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

struct sigaction g_trap_prev {};
void leak_on_trap(int sig, siginfo_t* info, void* ctx) {
    if (t_leak_pending >= 0) {
        const int64_t page = t_leak_pending;
        t_leak_pending = -1;
        ucontext_t* uc = static_cast<ucontext_t*>(ctx);
        uc->uc_mcontext.gregs[REG_EFL] &= ~0x100LL;
        if (g_leak_armed.load(std::memory_order_acquire) && static_cast<size_t>(page) < g_leak_state.size() && g_leak_state[static_cast<size_t>(page)] != 0)
            mprotect(g_leak_base + static_cast<uint64_t>(page) * 4096, 4096, PROT_NONE);
        return;
    }
    if (g_trap_prev.sa_flags & SA_SIGINFO) {
        if (g_trap_prev.sa_sigaction != nullptr) return g_trap_prev.sa_sigaction(sig, info, ctx);
    } else if (g_trap_prev.sa_handler != SIG_DFL && g_trap_prev.sa_handler != SIG_IGN && g_trap_prev.sa_handler != nullptr) {
        return g_trap_prev.sa_handler(sig);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

void handler_install() {
    if (g_check_installed) return;
    {
        struct sigaction st {};
        st.sa_sigaction = leak_on_trap;
        st.sa_flags = SA_SIGINFO | SA_NODEFER;
        sigemptyset(&st.sa_mask);
        sigaction(SIGTRAP, &st, &g_trap_prev);
    }
    g_check_installed = true;
    g_check_main_tid = static_cast<long>(syscall(SYS_gettid));
    struct sigaction sa {};
    sa.sa_sigaction = check_on_signal;
    sa.sa_flags = SA_SIGINFO | SA_NODEFER;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, &g_check_prev);
}

void check_open_all() {
    for (uint32_t p : g_check_pages) mprotect(g_check_mem + static_cast<uint64_t>(p) * 4096, 4096, PROT_READ | PROT_WRITE);
    g_check_pages.clear();
}

void check_protect() {
    if (!g.apart_check) return;
    uint8_t* mem = ee_get_ram_base();
    if ((reinterpret_cast<uintptr_t>(mem) & 4095) != 0) return;  // (the RAM block not page-aligned: no check)
    if (!g_check_installed)
        std::fprintf(stderr, "[multihero] apart check on: the pages put back are protected from the picture's end to the next game frame\n");
    handler_install();
    g_check_mem = mem;
    g_check_size = ee_ram_size();
    check_open_all();
    for (const ShadowPage& s : g_apart.shadow) {
        if (static_cast<uint64_t>(s.page + 1) * 4096 > g_check_size) continue;
        if (mprotect(mem + static_cast<uint64_t>(s.page) * 4096, 4096, PROT_NONE) == 0) g_check_pages.push_back(s.page);
    }
}

// the next game frame: every page open again, the notes logged (each instruction and kind once per run)
void check_frame_begin() {
    if (!g.apart_check) return;
    check_open_all();
    const int n = std::min(g_check_count.exchange(0), kCheckNotes);
    static std::vector<std::pair<uintptr_t, uint32_t>> seen;
    static unsigned long long total = 0;
    total += static_cast<unsigned long long>(n);
    for (int i = 0; i < n; ++i) {
        const CheckNote& c = g_check_notes[i];
        const std::pair<uintptr_t, uint32_t> key{c.pc, c.write};
        if (std::find(seen.begin(), seen.end(), key) != seen.end() || seen.size() >= 512) continue;
        seen.push_back(key);
        Dl_info di{};
        uintptr_t off = c.pc;
        const char* obj = "?";
        const char* sym = "?";
        if (dladdr(reinterpret_cast<void*>(c.pc), &di) != 0) {
            off = c.pc - reinterpret_cast<uintptr_t>(di.dli_fbase);
            if (di.dli_fname != nullptr) obj = di.dli_fname;
            if (di.dli_sname != nullptr) sym = di.dli_sname;
        }
        std::fprintf(stderr, "[multihero] apart check: page 0x%07x %s by thread %ld%s at %s+0x%lx (%s) (game frame %llu, %llu so far)\n",
                     c.page * 4096u, c.write ? "written" : "read", c.tid, c.tid == g_check_main_tid ? " (main)" : "", obj,
                     static_cast<unsigned long>(off), sym, g.game_frame, total);
    }
}

bool track_begin() {
    uint8_t* mem = ee_get_ram_base();
    const uint64_t size = ee_ram_size();
    if ((reinterpret_cast<uintptr_t>(mem) & 4095) != 0 || (size & 4095) != 0) return false;
    handler_install();
    check_open_all();
    if (g_track.pool.empty()) {
        g_track.pool.resize(static_cast<size_t>(kPoolPages) * 4096);
        g_track.pages.resize(kPoolPages);
    }
    g_track.base = mem;
    g_track.size = size;
    g_track.state.assign(size / 4096, 0);
    g_track.used.store(0);
    g_track.overflow.store(false);
    g_track.foreign.store(0);
    g_track.game_tid = static_cast<long>(syscall(SYS_gettid));
    g_track.active.store(true, std::memory_order_release);
    if (mprotect(mem, size, PROT_READ) != 0) {
        g_track.active.store(false);
        return false;
    }
    return true;
}
// the pages the drawing wrote with their bytes before it (false: the pool ran out, or the RAM changed meanwhile)
bool track_end(std::vector<uint32_t>& pages, std::vector<uint8_t>& before) {
    mprotect(g_track.base, g_track.size, PROT_READ | PROT_WRITE);
    g_track.active.store(false, std::memory_order_release);
    g_apart.foreign += g_track.foreign.load();
    if (g_track.overflow.load() || ee_get_ram_base() != g_track.base || ee_ram_size() != g_track.size) return false;
    const uint32_t n = g_track.used.load();
    pages.assign(g_track.pages.begin(), g_track.pages.begin() + n);
    before.assign(g_track.pool.begin(), g_track.pool.begin() + static_cast<size_t>(n) * 4096);
    // (a page another thread also wrote: its bytes left as they are, the drawing's and the other thread's alike)
    size_t w = 0;
    for (size_t i = 0; i < pages.size(); ++i) {
        if (g_track.state[pages[i]] == 2) continue;
        if (w != i) {
            pages[w] = pages[i];
            std::memcpy(before.data() + w * 4096, before.data() + i * 4096, 4096);
        }
        ++w;
    }
    pages.resize(w);
    before.resize(w * 4096);
    return true;
}
// (the leak finder's stretches: armed = the changed pages protected; disarmed = all open, the notes read)
void leak_arm() {
    if (g_leak_pages.empty() || g_leak_armed.load()) return;
    g_leak_state.assign(g_leak_size / 4096, 0);
    for (uint32_t p : g_leak_pages)
        if (mprotect(g_leak_base + static_cast<uint64_t>(p) * 4096, 4096, PROT_NONE) == 0) g_leak_state[p] = 1;
    g_leak_armed.store(true, std::memory_order_release);
}
void leak_disarm() {
    if (!g_leak_armed.load()) return;
    for (uint32_t p : g_leak_pages)
        if (p < g_leak_state.size() && g_leak_state[p] != 0) mprotect(g_leak_base + static_cast<uint64_t>(p) * 4096, 4096, PROT_READ | PROT_WRITE);
    g_leak_armed.store(false, std::memory_order_release);
    const int n = std::min(g_leak_count.exchange(0), kLeakNotes);
    struct Seen {
        uintptr_t pc, ret;
        uint32_t write;
        unsigned long long hits, changed, near;
    };
    static std::vector<Seen> seen;
    static uintptr_t exe_base = 0;  // (an instruction outside the executable, a library's memcpy: told apart by its caller too)
    if (exe_base == 0) {
        Dl_info self{};
        if (dladdr(reinterpret_cast<void*>(&leak_disarm), &self) != 0) exe_base = reinterpret_cast<uintptr_t>(self.dli_fbase);
    }
    for (int i = 0; i < n; ++i) {
        const LeakNote& c = g_leak_notes[i];
        Dl_info own{};
        const bool in_exe = dladdr(reinterpret_cast<void*>(c.pc), &own) != 0 && reinterpret_cast<uintptr_t>(own.dli_fbase) == exe_base;
        const uintptr_t key_ret = in_exe ? 0 : c.ret;
        // (which of the 16 bytes from the address the drawing changed: one of the first 4, the access's own bytes for every
        // accessor up to a word, is "at"; only further ones, a neighbour's bytes or a quadword's, "near")
        uint32_t mask = 0;
        for (uint32_t b = 0; b < 16; ++b) {
            const uint32_t a = c.addr + b, page = a >> 12;
            if (page < g_leak_mask_at.size() && g_leak_mask_at[page] >= 0 &&
                g_leak_masks[static_cast<size_t>(g_leak_mask_at[page])][a & 4095] != 0)
                mask |= 1u << b;
        }
        const bool at = (mask & 0xfu) != 0;
        Seen* f = nullptr;
        for (Seen& x : seen)
            if (x.pc == c.pc && x.ret == key_ret && x.write == c.write) f = &x;
        if (f == nullptr) {
            if (seen.size() >= 4096) continue;
            seen.push_back({c.pc, key_ret, c.write, 0, 0, 0});
            f = &seen.back();
        }
        ++f->hits;
        if (mask == 0) continue;
        if (at ? f->changed++ != 0 : (f->changed != 0 || f->near++ != 0)) continue;
        Dl_info di{};
        uintptr_t off = c.pc;
        const char* obj = "?";
        const char* sym = "?";
        if (dladdr(reinterpret_cast<void*>(c.pc), &di) != 0) {
            off = c.pc - reinterpret_cast<uintptr_t>(di.dli_fbase);
            if (di.dli_fname != nullptr) obj = di.dli_fname;
            if (di.dli_sname != nullptr) sym = di.dli_sname;
        }
        Dl_info dr{};
        uintptr_t roff = c.ret;
        const char* robj = "?";
        if (dladdr(reinterpret_cast<void*>(c.ret), &dr) != 0) {
            roff = c.ret - reinterpret_cast<uintptr_t>(dr.dli_fbase);
            if (dr.dli_fname != nullptr) robj = dr.dli_fname;
        }
        const uint32_t veldin = ovl_data_to_veldin(c.addr);  // (0: the level's own data, or outside the overlay)
        std::fprintf(stderr, "[multihero] leak: 0x%07x (Veldin 0x%07x) %s by thread %ld%s at %s+0x%lx (%s), stack top %s+0x%lx: "
                             "%s byte the drawing changed (changed mask 0x%04x from the address; game frame %llu)\n",
                     c.addr, veldin, c.write ? "written" : "read", c.tid, c.tid == g_check_main_tid ? " (main)" : "", obj,
                     static_cast<unsigned long>(off), sym, robj, static_cast<unsigned long>(roff), at ? "at a" : "near a", mask,
                     g.game_frame);
    }
}
// after the drawing: the pages it wrote (page tracker) and the bytes it changed in them
void leak_drawn(const std::vector<uint32_t>& pages, const std::vector<uint8_t>& before) {
    g_leak_pages.clear();
    g_leak_masks.clear();
    std::fill(g_leak_mask_at.begin(), g_leak_mask_at.end(), -1);
    const uint8_t* mem = g_leak_base;
    for (size_t i = 0; i < pages.size(); ++i) {
        const uint8_t* b = before.data() + i * 4096;
        const uint8_t* m = mem + static_cast<uint64_t>(pages[i]) * 4096;
        if (std::memcmp(b, m, 4096) == 0) continue;
        std::vector<uint8_t> mask(4096);
        for (uint32_t k = 0; k < 4096; ++k) mask[k] = b[k] != m[k];
        if (g_leak_mask_at.size() <= pages[i]) g_leak_mask_at.resize(static_cast<size_t>(pages[i]) + 1, -1);
        g_leak_mask_at[pages[i]] = static_cast<int32_t>(g_leak_masks.size());
        g_leak_masks.push_back(std::move(mask));
        g_leak_pages.push_back(pages[i]);
    }
}
bool g_leak_on = false;
bool g_leak_tracking = false;
void leak_render(bool after) {
    if (!after) {
        leak_disarm();
        g_leak_tracking = track_begin();
        if (g_leak_tracking) {
            g_leak_base = g_track.base;
            g_leak_size = g_track.size;
        }
        return;
    }
    if (!g_leak_tracking) return;
    g_leak_tracking = false;
    std::vector<uint32_t> pages;
    std::vector<uint8_t> before;
    if (track_end(pages, before)) leak_drawn(pages, before);
    else g_leak_pages.clear();
    leak_arm();
}
void leak_frame_begin() {
    if (g_leak_on) leak_arm();
}
void leak_view_swap() {
    if (g_leak_on) leak_disarm();
}
#else
void check_protect() {}
void check_frame_begin() {}
bool g_leak_on = false;
void leak_render(bool) {}
void leak_frame_begin() {}
void leak_view_swap() {}
#endif

// the shadow laid over the simulation's bytes before a drawing: each byte the drawing left whose simulation's byte is
// still the one put back (a byte the simulation changed since is the simulation's, and leaves the shadow)
void shadow_lay() {
    g_apart.laid.clear();
    uint8_t* const mem = ee_get_ram_base();
    const uint64_t size = ee_ram_size();
    for (size_t i = 0; i < g_apart.shadow.size(); ++i) {
        ShadowPage& s = g_apart.shadow[i];
        if (static_cast<uint64_t>(s.page + 1) * 4096 > size) continue;
        uint8_t* m = mem + static_cast<uint64_t>(s.page) * 4096;
        for (uint32_t k = 0; k < 4096; ++k) {
            if (s.draw[k] == s.sim[k]) continue;
            if (m[k] != s.sim[k]) {
                s.draw[k] = s.sim[k] = m[k];
                continue;
            }
            g_apart.laid.push_back({static_cast<uint32_t>(i), static_cast<uint16_t>(k), m[k]});
            m[k] = s.draw[k];
        }
    }
    g_apart.laid_bytes += g_apart.laid.size();
}

void apart_begin() {
    if (ee_frame_journal_on() || ee_journal_active()) {  // (the rollback probe's layer, or a journal left on)
        ++g_apart.refused;
        return;
    }
    if (!g_apart.journal_only) shadow_lay();
    const uint8_t* spr = ee_get_scratchpad_base();
    g_apart.spr_before.assign(spr, spr + 0x4000);
    g_apart.by_journal = true;
#ifdef RAC1_APART_CHECK
    static const bool use_journal = [] {
        const char* e = std::getenv("RAC1_MULTIHERO_APART_TRACK");
        return e != nullptr && std::strcmp(e, "journal") == 0;
    }();
    if (!use_journal && track_begin()) g_apart.by_journal = false;
#endif
    if (g_apart.by_journal) {
        g_apart.barriers = ee_frame_journal_barriers();
        ee_frame_journal_start();
    }
    g_apart.on = true;
}
void apart_end() {
    if (!g_apart.on) return;
    g_apart.on = false;
    std::vector<uint32_t> pages;
    std::vector<uint8_t> before;
    bool ok = false;
    if (g_apart.by_journal) {
        EeFrameRecord rec;
        ok = ee_frame_journal_cut(rec);
        ee_frame_journal_stop();
        ok = ok && ee_frame_journal_barriers() == g_apart.barriers && rec.before.size() == rec.pages.size() * 4096;
        pages = std::move(rec.pages);
        before = std::move(rec.before);
    } else {
#ifdef RAC1_APART_CHECK
        ok = track_end(pages, before);
#endif
    }
    uint8_t* const mem = ee_get_ram_base();
    const uint64_t size = ee_ram_size();
    auto unlay_rest = [&](const std::vector<uint8_t>& done) {  // (the laid bytes of pages the drawing did not write: back to the sim's)
        for (const Apart::Laid& l : g_apart.laid) {
            const ShadowPage& s = g_apart.shadow[l.idx];
            if (s.page < done.size() && done[s.page]) continue;
            if (static_cast<uint64_t>(s.page + 1) * 4096 <= size) mem[static_cast<uint64_t>(s.page) * 4096 + l.k] = l.sim;
        }
        g_apart.laid.clear();
    };
    if (!ok) {
        ++g_apart.dropped;
        unlay_rest({});
        return;
    }
    if (g_apart.journal_only) {  // (diagnostic: the tracking's own effect on the drawing, nothing put back)
        ++g_apart.frames;
        return;
    }
    // each page the drawing wrote: the simulation's version is the page before the drawing with the laid bytes back to the
    // simulation's; the drawing's version (the page now) becomes the page's shadow
    std::vector<uint8_t> done(size / 4096, 0);
    std::vector<uint8_t> sim(4096);
    std::vector<std::vector<std::pair<uint16_t, uint8_t>>> laid_of;  // (by page: its laid bytes)
    std::vector<int32_t> laid_at;
    for (const Apart::Laid& l : g_apart.laid) {
        const uint32_t page = g_apart.shadow[l.idx].page;
        if (laid_at.size() <= page) laid_at.resize(static_cast<size_t>(page) + 1, -1);
        if (laid_at[page] < 0) {
            laid_at[page] = static_cast<int32_t>(laid_of.size());
            laid_of.emplace_back();
        }
        laid_of[static_cast<size_t>(laid_at[page])].push_back({l.k, l.sim});
    }
    for (size_t i = 0; i < pages.size(); ++i) {
        const uint32_t page = pages[i];
        const uint64_t base = static_cast<uint64_t>(page) * 4096;
        if (base + 4096 > size || done[page]) continue;
        done[page] = 1;
        std::memcpy(sim.data(), before.data() + i * 4096, 4096);
        if (page < laid_at.size() && laid_at[page] >= 0)
            for (const auto& [k, v] : laid_of[static_cast<size_t>(laid_at[page])]) sim[k] = v;
        uint8_t* m = mem + base;
        if (std::memcmp(m, sim.data(), 4096) == 0) {
            if (ShadowPage* s = shadow_of(page, false)) s->draw = s->sim = sim;
            continue;
        }
        for (uint32_t k = 0; k < 4096; ++k) g_apart.bytes_put += m[k] != sim[k];
        ShadowPage* s = shadow_of(page, true);
        s->draw.assign(m, m + 4096);
        s->sim = sim;
        std::memcpy(m, sim.data(), 4096);
        ++g_apart.pages_put;
    }
    unlay_rest(done);
    uint8_t* spr = ee_get_scratchpad_base();
    g_apart.spr_after.assign(spr, spr + g_apart.spr_before.size());
    std::memcpy(spr, g_apart.spr_before.data(), g_apart.spr_before.size());
    ++g_apart.frames;
}

// the drawing's bytes (the shadow) in place for the host's picture (in), the simulation's back (out)
void apart_exchange(bool in) {
#ifdef RAC1_APART_CHECK
    if (in) check_open_all();  // (a host frame with no game frame: the same picture again)
#endif
    if (g_apart.shadow.empty() || in == g_apart.in) return;
    g_apart.in = in;
    if (!g_apart.spr_after.empty()) {
        uint8_t* spr = ee_get_scratchpad_base();
        const size_t n = g_apart.spr_after.size();
        if (in) {
            g_apart.spr_sim.assign(spr, spr + n);
            std::memcpy(spr, g_apart.spr_after.data(), n);
        } else if (g_apart.spr_sim.size() == n) {
            std::memcpy(spr, g_apart.spr_sim.data(), n);
        }
    }
    uint8_t* const mem = ee_get_ram_base();
    const uint64_t size = ee_ram_size();
    if (in) g_apart.sim_saved.resize(g_apart.shadow.size() * 4096);
    for (size_t i = 0; i < g_apart.shadow.size(); ++i) {
        const ShadowPage& s = g_apart.shadow[i];
        if (static_cast<uint64_t>(s.page + 1) * 4096 > size) continue;
        uint8_t* m = mem + static_cast<uint64_t>(s.page) * 4096;
        uint8_t* sv = g_apart.sim_saved.data() + i * 4096;
        for (uint32_t k = 0; k < 4096; ++k) {
            if (s.draw[k] == s.sim[k]) continue;
            if (in) {
                sv[k] = m[k];
                m[k] = s.draw[k];
            } else {
                m[k] = sv[k];
            }
        }
    }
}

void stage_hook_body(FrameStage stage, bool after);
void stage_hook(FrameStage stage, bool after) {
    if (!after) drop_old_level();
    // (testing: each player's hero update draws its random numbers from a seed of his own and the frame's, so that what
    // another player does, whose shots and idle movements draw from the same one, does not change them: multi-hero-n.md 23.4)
    static const bool own_random = std::getenv("RAC1_MULTIHERO_OWN_RANDOM") != nullptr;
    if (own_random && stage == FrameStage::Hero) {
        static uint32_t s_shared = 0;
        const uint32_t at = lwu(0x0012f76cu) + 0x58;  // (_impure_ptr's rand seed: libc.cpp)
        if (after) sw(at, s_shared);
        else s_shared = lwu(at), sw(at, (static_cast<uint32_t>(g.game_frame) * 8u + static_cast<uint32_t>(g_frame_player)) * 2654435761u);
    }
    if (stage != FrameStage::Render) return stage_hook_body(stage, after);
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    if (after) g_cost.draw += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(t0 - g_cost.draw_from).count());
    stage_hook_body(stage, after);
    const auto t1 = clock::now();
    (after ? g_cost.post : g_cost.pre) += static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
    if (!after) g_cost.draw_from = t1;
}
// The projection block (0x16ca40..: the fog line, the clip matrices, the far clip) is made at the end of each drawing
// (render_frame's fog_setup) from the fog of the view drawn, and the next frame's view blocks (render_view_setup) are made
// from it. Each player has a fog of his own, so after a drawing the block held the fog of whichever view this machine
// showed: in a fog zone with one player in it, two machines' blocks parted, and the simulation reads them
// (point_on_screen; docs/multi-hero-n.md 24). Made again here, before the frame's update, with player 1's on every machine
unsigned long long g_fog_made_again = 0;  // (the frames where the drawing had left another fog)
void projection_of_player_1() {
    if (g.on != 1 || g_inside || g_second || !any_placed()) return;
    const uint32_t fog = OV(0x0016cc58);  // (+0x218: near, far, the two intensities among them, the colour)
    uint32_t was[9];
    for (uint32_t i = 0; i < 9; ++i) was[i] = lwu(fog + 4 * i);
    fog_setup();
    render_view_setup();
    for (uint32_t i = 0; i < 9; ++i)
        if (lwu(fog + 4 * i) != was[i]) {
            ++g_fog_made_again;
            break;
        }
}
// The fog of the player in place (under water the water's) into the projection block, for a drawing and after it: the block
// alone kept player 1's, so another player's screen went under water with him (Daino, 14/12; 24's fix had made it
// so). Not 0x15f458, the Visibomb's word, which fog_setup clears: the level's objects read it, on every machine alike
// (after the drawing, `put`: nor the far clip, each player's own and already put back)
void fog_of_view(bool put) {
    const uint32_t word = OV(0x0015f458u), was = lwu(word), clip = OV(0x0016017cu), clip_was = lwu(clip);
    fog_setup();
    sw(word, was);
    if (put) sw(clip, clip_was);
}
// Deterministic two-process replay. Both machines place the actors on the
// same simulation frames. The original objects handle boarding and travel.
void pokitaru_replay() {
    static const char* test = std::getenv("RAC1_MULTIHERO_POKITARU");
    if (!test || g.ex.empty() || !g.ex.front().placed_now() || lw(0x15ed84) != 11) return;
    const auto at = g.ex.front().since_place;
    const int pilot = *test == '1' ? 1 : 2;
    const bool jet = at >= 90 && at <= 94;
    const bool pad = at == 200 || at == 225;
    if (jet || pad) {
        const int actor = jet ? pilot : 3 - pilot;
        const int cls = jet ? 1242 : 318;
        for (auto m = lwu(OV(0x15ffd8)); m < lwu(OV(0x15ffdc)); m += kMobySize) {
            if (lh(m + 0xa6) != cls || lbu(m + 0x20) != 1) continue;
            const auto pv = lwu(m + 0x78);
            if (!jet && (lw(pv) < 0 || (lhu(m + 0x34) & 1))) continue;
            players_run_as(actor, [&] {
                if (jet || at == 200) {
                    if (jet) inventory_view().owned[7] = 1;
                    hero_place(m + 0x10, m + 0x40, -1, 1);
                    hero_view().pos.z = hero_view().pos.z + 0.2f;
                    // Boarding compares fixed-point collision bounds. A warp
                    // immediately before the pass must refresh them as well.
                    if (jet) moby_update_transform_kept(hero_view().moby);
                }
                if (at != 200) sw(0x13cae4, lwu(0x13cae4) | 0x10);
                std::printf("[actor] replay frame=%llu player=%d class=%d state=%u contact=%d\n",
                            at, actor, cls, lbu(m + 0x20), lwu(kHero + 0x2fc) == m);
            });
            break;
        }
    }
    if (at >= 90 && at <= 650 && at % 60 == 0) {
        std::printf("[actor] replay frame=%llu view=%d states=%d,%d hidden=%d,%d\n", at, g.view, hero_state_of(1), hero_state_of(2),
#if defined(__WIIU__)
                    int(lbu(kHero + 0x20a5)), int(g.ex.front().ctx[1][ee_host_byte(0x20a5)]));
#else
                    int(lbu(kHero + 0x20a5)), int(g.ex.front().ctx[1][0x20a5]));
#endif
    }
}

void respawn_replay() {
    static const char* test = std::getenv("RAC1_MULTIHERO_CHECKPOINT");
    if (!test || g.ex.empty() || !g.ex.front().placed_now()) return;
    const auto at = g.ex.front().since_place;
    const int actor = *test == '1' ? 1 : 2;
    const int before = g.upd_player;
    if (at == 80 || at == 120) {
        const int n = at == 80 ? actor : 3-actor;
        upd_switch(n);
        checkpoint_save(hero_view().pos.ee_addr(), hero_view().rot.ee_addr());
        const auto pos = current_pose();
        std::printf("[respawn] record=%d at=%.2f,%.2f,%.2f\n", n,pos[0],pos[1],pos[2]);
    }
    if (at == 160 || at == 280) {
        if (at == 280) g.trails[actor-1].checkpoint.reset();
        g.respawn_want |= 1u << (actor-1);
    }
    if (at == 305) {
        // Put the living partner well above the landing spot during the
        // respawn tick. Never copy their altitude or their surface state.
        upd_switch(3-actor);
        hero_view().pos.z = hero_view().pos.z + 7.f;
        hero_view().swinging = 1;
    }
    if (at == 306) {
        upd_switch(3-actor);
        hero_view().swinging = 0;
    }
    if (at == 230 || at == 360 || at == 685) {
        upd_switch(actor);
        std::printf("[respawn] settled=%d alive=%d grounded=%d input=%d\n", actor, normal_hero(actor),
                    int(!hero_view().half_30e), int(!hero_view().byte_20ac));
    }
    upd_switch(before);
}

// testing: RAC1_MULTIHERO_LIFT=<n> (Kerwan, #202): hero n put on the lift by the ship (class 726 at 336.9 240) at player 2's
// frame 250, before player 2's scene (RAC1_MULTIHERO_SCENE_AT=0@300:2); every 10 game frames for 3600 the lift's height and
// each hero's (does the rider ride it through the scene, once, and the other stay where it is?)
void lift_replay() {
    static const char* env = std::getenv("RAC1_MULTIHERO_LIFT");
    if (env == nullptr || g.ex.empty() || lw(0x15ed84) != 3) return;
    static unsigned long long from = 0;
    uint32_t lift = 0;
    for (auto m = lwu(OV(0x15ffd8)); m < lwu(OV(0x15ffdc)) && !lift; m += kMobySize)
        if (lh(m + 0xa6) == 726 && std::fabs(lwc1(m + 0x10) - 336.9f) < 3.0f && std::fabs(lwc1(m + 0x14) - 240.0f) < 3.0f) lift = m;
    if (lift == 0) return;
    const Player& first = g.ex.front();
    if (from == 0 && first.placed_now() && first.since_place == 250 && lw(OV(0x0015f5c4)) == 0) {
        from = g.game_frame;
        const int before = g.upd_player;
        upd_switch(std::atoi(env));
        hero_place(lift + 0x10, lift + 0x40, -1, 1);
        upd_switch(before);
        std::printf("[lift] game frame %llu: hero %d put on the lift 0x%x at %.2f\n", g.game_frame, std::atoi(env), lift, lwc1(lift + 0x18));
        return;
    }
    static unsigned long long told = 0;  // (once a frame: called from the moby stage and extra_heroes, which runs in scenes too)
    if (from == 0 || g.game_frame > from + 3600 || g.game_frame % 10 != 0 || told == g.game_frame) return;
    told = g.game_frame;
    float a[3] = {}, b[3] = {}, c[3] = {};
    hero_alive_pos(1, a);
    hero_alive_pos(2, b);
    const bool third = hero_alive_pos(3, c);
    std::printf("[lift] game frame %llu mode %d lift %.2f hero1 %.2f %.2f %.2f hero2 %.2f %.2f %.2f", g.game_frame, lw(OV(0x0015f5c4)),
                lwc1(lift + 0x18), a[0], a[1], a[2], b[0], b[1], b[2]);
    if (third) std::printf(" hero3 %.2f %.2f %.2f", c[0], c[1], c[2]);
    std::printf("\n");
}

void stage_hook_body(FrameStage stage, bool after) {
    vendor_end_check();
    if (stage == FrameStage::Mobys && !after) {
        projection_of_player_1();
        pokitaru_replay();
        contact_replay(false);
        bodies_replay();
        lift_replay();
        if (static const char* sw_env = std::getenv("RAC1_MULTIHERO_SAME_WEAPON"); sw_env != nullptr && !g.ex.empty() &&
            g.ex.front().placed_now() && ((g.ex.front().since_place >= 120 && g.ex.front().since_place < 124) || g.ex.front().since_place % 60 == 0)) {
            // testing: at 120 both heroes ask for the same weapon on one tick (the same on every machine); then each one's hand
            const int item = std::atoi(sw_env);
            const int before = g.upd_player;
            for (int n : {1, 2}) {
                upd_switch(n);
                if (g.ex.front().since_place >= 120 && g.ex.front().since_place < 124) {  // (the quick select's choice: its item and flag)
                    sw(0x00141660, static_cast<uint32_t>(item));
                    sw(0x0013c940 + 0x1a4, lwu(0x0013c940 + 0x1a4) | 0x20);
                }
                std::printf("[weapon] since=%llu hero=%d hand=%d asked=%d\n", g.ex.front().since_place, n,
                            int(hero_view().slots[0].item), int(hero_view().slot_kinds[0]));
            }
            upd_switch(before);
        }
        if (contact_test() && lw(0x15ed84) == 15 && !g.ex.empty() && g.ex.front().placed_now() &&
            g.game_frame % 120 == 0) {  // (the Quartu replay: each hero's form and place)
            const int before = g.upd_player;
            for (auto m = lwu(OV(0x15ffd8)); m < lwu(OV(0x15ffdc)); m += kMobySize)
                if (lh(m + 0xa6) == 1451 && lwu(m + 0x78) != 0)
                    std::printf("[giant] pad %x state=%d at=%.1f,%.1f,%.1f\n", m, int(lbu(m + 0x20)), lwc1(m + 0x10), lwc1(m + 0x14), lwc1(m + 0x18));
            for (int n : {1, 2}) {
                upd_switch(n);
                std::printf("[giant] since=%d hero=%d form=%d at=%.1f,%.1f,%.1f health=%d\n", int(g.ex.front().since_place), n,
                            int(hero_view().form), float(hero_view().pos.x), float(hero_view().pos.y), float(hero_view().pos.z), int(hero_view().health));
            }
            upd_switch(before);
        }
        respawn_replay();
        race::attach(g.scene_play && (race::round.organiser || any_placed()));
        if (g.scene_play) {
            race::advance();
            if (!g.ex.empty()) race::replay(g.ex.front().since_place);
        }
        if (lw(OV(0x0015f5c4)) == 0) {
            if (!g.ex.empty()) duel::replay(g.ex.front().since_place);
            duel::advance();
        }
        expire_view_requests();
    }
    if (stage == FrameStage::Mobys && after && g.upd_player == 1 && lw(OV(0x0015f5c4)) == 0) duel::deliver();
    const bool iso = stage == FrameStage::Render && g.isolate && !g_inside && !g_second;
    const bool one = stage == FrameStage::Render && g.one_drawing && !g_inside;
    const bool apart = stage == FrameStage::Render && g.apart && !g_inside && !g_second;
    if (apart && !after) apart_begin();
    const bool leak = stage == FrameStage::Render && g_leak_on && !g.apart && !g_inside && !g_second;
    if (leak && !after) leak_render(false);
    if (iso && !after) isolate_save();
    // (player 2's bone nodes for the drawing: after the isolation's save, put back before its put-back)
    const bool fx = stage == FrameStage::Render && g.on == 1 && any_placed() && !g_inside && !g_second;
#if defined(__WIIU__)
    // (the two other cores are copying the mobys' records: what touches none of them comes first, the mobys' turn once they are copied)
    const bool beside = fx && iso && !after && isolate_aside() && (room_cuts() & 64) != 0 && !scene_mode();
    if (fx && !after) fx_shadow_begin(beside ? 1 : 0);
    if (iso && !after && !beside) rac1_wiiu_aside_wait();
#else
    if (fx && !after) fx_shadow_begin();
#endif
    // (player 2 parked in the scenes: its moby and item copies not drawn, put back after the drawing; section 37)
    const bool park = fx && scene_mode();
    if (park && !after) park_begin();
    const bool aim = fx && !park && lw(OV(0x0015f5c4)) == 0;
#if defined(__WIIU__)
    if (aim && !after) aimers_show(g.one_drawing ? g.view : 1, beside);
#else
    if (aim && !after) aimers_show(g.one_drawing ? g.view : 1);
#endif
    if (one && !after) {
        // (player 2's cameras in, on a machine showing its view; then every machine keeps the bytes. Only in play, game mode
        // 0: in a scene (2, 6), a menu or the Vendor every machine draws player 1's view, the scene's camera or the one
        // behind the menu: player 2's cameras hold no scene, docs/multi-hero.md 42 and 46)
#if defined(__WIIU__)
        if ((lw(OV(0x0015f5c4)) == 0 || private_scene()) && !((room_cuts() & 128) != 0 && view_lend())) one_view(true);
#else
        if (lw(OV(0x0015f5c4)) == 0 || private_scene()) one_view(true);  // (F7: own view in another's scene; shown() picks the record)
#endif
        g_draw_as_play = one_view_in && private_scene();  // (F7 part 2: its HUD as in play, no bars nor subtitles, 15.10)
        if (lw(OV(0x0015f5c4)) == 0) {  // (in play: the bars a world's sequence put up are its held player's only)
            const int32_t s = hero_state_of(g.view);
            g_bars_not_mine = s != kHeroHeld && s != 0x64;
        }
        scene_dialog_gain();  // (F7 part 3: the scene's voices from where this machine's player stands, 15.12)
#if defined(__WIIU__)
        if (!g_view_lent) cameras_keep(false);
#else
        cameras_keep(false);
#endif
        if (one_view_in) fog_of_view(false);
    }
#if defined(__WIIU__)
    if (beside) {
        rac1_wiiu_aside_wait();
        fx_shadow_begin(2);
        aimers_show_named();
    }
#endif
    if (g.next_hook != nullptr) g.next_hook(stage, after);
#if defined(__WIIU__)
    if (iso && after && isolate_aside()) mobys_put_back();  // (waited for in isolate_restore)
#endif
    if (one && after) {
        g_draw_as_play = false;
        g_bars_not_mine = false;
#if defined(__WIIU__)
        if (one_view_in) {  // (this view's fog, for the engine's world: drawn_view.h)
            for (uint32_t i = 0; i < 7; ++i) g_drawn_view.fog[i] = lwu(OV(0x0016cc60u) + 4 * i);
            g_drawn_view.fog_on = true;
        }
#endif
#if defined(__WIIU__)
        if (!g_view_lent) cameras_keep(true);
#else
        cameras_keep(true);
#endif
        const bool was_in = one_view_in;
        if (was_in) ++g.views;  // (the shown extra player's view drawn: one drawing)
#if defined(__WIIU__)
        if (g_view_lent) view_take_back();
#endif
        one_view(false);
        if (was_in) view_block_take();  // (player 2's view block kept for the picture)
        if (was_in) fog_of_view(true);  // (player 1's again, before his block below)
        // (player 1's view drawn (a scene): the picture shows it as drawn; the block is kept, not cleared, as a swap may be in)
        if (!g_view_swapped) g_view_block_ok = was_in;
        // (player 1's block computed afresh on every machine, whichever view it drew: the same function on the same
        // bytes, so the block the simulation reads is the same everywhere)
        if (any_placed()) render_view_setup();
    }
    if (fx && after) aimers_put_back();
    if (park && after) park_end();
    if (fx && after) fx_shadow_end();
    if (iso && after) isolate_restore();
    if (leak && after) leak_render(true);  // (after the isolation's put-backs: they are the drawing's, not a leak)
    if (apart && after) {
        apart_end();
        // (the view block the simulation reads, player 1's, computed again over the bytes put back: section 19)
        if (any_placed()) render_view_setup();
    }
    if (stage == FrameStage::Render && after && !g.one_drawing && viewed() != nullptr && !g_inside && !g_second)
        second_drawing(*viewed());
}

// the hero lost with several heroes (frame_stages.h HeroLostHook, docs/multiplayer-modes.md 13.5). Run a3 (3b95163):
// player 1 lost in Aridia's sand (0x68: under the sand by 1.2) was held down by the countdown, its hero block put back
// as it lay each frame, so the state's lost test fired again every frame: hero_lost counted and faded each frame (1026
// fades), the screen dark and the update time doubled until the countdown put it back. Now a hero already down is only
// flagged (2), and a hero lost while another lives is not faded (1): the screen is the living one's too. The fade comes
// when every player is down (the level's restart, deaths_countdown / deaths_check)
int hero_lost_hook() {
    if (g.on != 1 || !g.soft_death) return 0;
    const int who = g_frame_player != 0 ? g_frame_player : 1;
    if (g.countdown != 0 && who >= 1 && who <= kMaxPlayers && g.down_at[who] != 0) return 2;
    if (who == 1) {
        for (const Player& p : g.ex)
            if (p.moby != 0 && !ctx_lost(p) && ctx_health(p) > 0) return 1;
        return 0;
    }
    // (an extra player's frame: player 1's hero block is in that player's slot meanwhile, swap_player)
    const Player* p = player(who);
    return p != nullptr && !ctx_lost(*p) && ctx_health(*p) > 0 ? 1 : 0;
}
void turn_on(const char* how) {
    if (hero_state_native() || inventory_state_native() || cameras_state_native()) {
        std::fprintf(stderr, "[multihero] refused: RAC1_HERO / RAC1_INVENTORY / RAC1_CAMERAS native are on (the exchange is on EE memory)\n");
        g.on = 0;
        return;
    }
    g.on = 1;
    g_extra_heroes_hook = extra_heroes;
    g_scene_world_hook = scene_world;
    g_primary_down = [] { return (g.scene_play && g.down_at[1] && !g.restart_pending) || race::waiting_at_finish(1); };
    g_player_checkpoint = [](uint32_t c) {
        const int n = g_frame_player ? g_frame_player : g.upd_player;
        if (!g.scene_play || !any_placed() || !normal_hero(n)) return;
        const auto pose = pose_at(c+16, c+32);
        if (sane_pose(pose)) g.trails[n-1].checkpoint = pose;
    };
    g_player_contacts = player_contacts;
    g_vendor_own_hook = [](bool pda) { return vendor_own(pda); };
    g_player_bodies_hook = player_bodies;
    g_scene_heroes_hook = scene_heroes;
    g_movie_heroes_hook = movie_heroes;
    g_movie_play_hook = room_movie_play;
    g_hud_draw_hook = hud_draw_hook;
    g_jet_spawn_hook = jet_spawn_hook;
    g_draw_callback_hook = draw_callback_hook;
    g_visibomb_zones = visibomb_zones;
    g_visibomb_noise = [] { return g.outside_zone[g.view - 1]; };
    g_transfer_actor = transfer_actor;
    g_ship_draw_hook = ship_draw_hook;
    g_vehicle_fade_hook = vehicle_fade;
    g_menu_leave_hook = menu_leave_hook;
    g_menu_guest_hook = menu_guest_hook;
    g_menu_updated_hook = menus_updated;
    g_split_menu_kind_hook = menus_view_kind;
    g_split_menu_layer_hook = menus_view;
    g_sound_listeners_hook = sound_listeners_hook;
    if (const char* v = std::getenv("RAC1_MULTIHERO_ITEMS_CHECK"); v != nullptr && *v == '1') g_item_class_hook = item_class_hook;
    ee_host_area_classes(true);  // (the extra players' items in hand)
    g_after_display_hook = after_display;
    if (g.target_nearest) g_moby_update_hook = moby_update_hook;
    g_player_parts_take = parts_take;
#if defined(__WIIU__)
    g_player_layer_take = layer_take;
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    g_player_whole = whole_for;
#endif
#if !defined(__WIIU__)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (bridge_guard_on()) rac::verify::guard_lent(parts_lent);
#endif
#endif
    parts_census(false);
    g_hero_lost_hook = hero_lost_hook;
    if (g_frame_stage_hook != stage_hook) {
        g.next_hook = g_frame_stage_hook;
        g_frame_stage_hook = stage_hook;
    }
    std::fprintf(stderr, "[multihero] on: %zu extra player%s (%s), player %d's view drawn\n", g.ex.size(), g.ex.size() == 1 ? "" : "s",
                 how, g.view);
}

}  // namespace

// The hold line (docs/multiplayer-modes.md 13.4, run a3: player 1 held in state 0x68 on Aridia's sand with a second hero,
// not alone): every 30 game frames while player 1 is in a sinking state (0x68 / 0x69 / 0x7b) or its respawn flag is set,
// and once when it leaves them: what the sinking's rules read (the frames in the state against the lost timer's 170, the
// bounces, the height +0x2f4, the velocities), the flag, whose context is in place, and how many times hero_lost and the
// screen fade ran meanwhile (a fade each frame is the frame-time rise the run saw). Host lines only: no simulation byte.
static void hold_line(unsigned long long game_frame) {
    static bool was = false;
    static unsigned long long lost0 = 0, fades0 = 0;
    if (g.upd_player != 1) return;  // (another's context in place: its Vendor or scene; player 1's bytes are in a slot)
    const uint32_t st = hero_view().state.as<uint32_t>();
    const bool now = st == 0x68 || st == 0x69 || st == 0x7b || hero_view().respawn != 0;
    if (!now && !was) return;
    if (now && was && game_frame % 30 != 0) return;
    if (!was) {
        lost0 = g_hero_lost_calls;
        fades0 = g_screen_fades;
    }
    std::fprintf(stderr, "[multihero] game frame %llu: player 1 hold: state 0x%x (prev 0x%x) for %d frames, bounces %d, z %.3f, "
                         "sand height %.3f, vel z %.3f, move z %.3f, respawn %u, health %d, quicksand %u lava %u; hero_lost %llu, "
                         "fades %llu since; deaths of player 1 %llu\n",
                 game_frame, st, static_cast<uint32_t>(hero_view().prev_state.as<int32_t>()),
                 static_cast<int32_t>(hero_view().state_frames), static_cast<int32_t>(hero_view().bounces),
                 static_cast<float>(hero_view().pos.z), static_cast<float>(hero_view().float_2f4),
                 static_cast<float>(hero_view().vel.z), static_cast<float>(hero_view().move_vel.z),
                 static_cast<unsigned>(hero_view().respawn), static_cast<int32_t>(hero_view().health),
                 static_cast<unsigned>(hero_view().quicksand), static_cast<unsigned>(hero_view().lava),
                 g_hero_lost_calls - lost0, g_screen_fades - fades0, g.deaths[1]);
    was = now;
}

// Shared mode's ammo (Anya's idea, Daino 22/12): each weapon's maximum (the weapon table 0x1c40b0, 0x18 a row, +0xe) times
// the heroes in this world (this machine's and the placed others': the same on every machine of a room, in step), the
// game's own value again with one hero or out of Shared. The table is the overlay's: a level load writes it again, seen
// here as a value other than the one set (then the level's value is the new base). Saves never keep more than the base:
// players_ammo_save_clamp. Single player: nothing written
int g_alone_pending = -1;  // (players_go_alone asked during a level exit: done at the next play frame)
uint16_t g_cap_base[kInventoryItems] = {}, g_cap_set[kInventoryItems] = {};
int g_cap_mult = 1;
void ammo_caps_update() {
    int mult = 1;
    if (g.on == 1 && !g_synced_rules && items_shared())
        for (const Player& p : g.ex) mult += p.placed_now() && !p.gone ? 1 : 0;
    for (int i = 1; i < kInventoryItems; ++i) {
        const uint32_t row = OV(0x001c40b0) + static_cast<uint32_t>(i) * 0x18;
        const uint16_t now = static_cast<uint16_t>(lhu(row + 0xe));
        if (now != g_cap_set[i] || g_cap_set[i] == 0) g_cap_base[i] = now;  // (first seen, or the table written again)
        const uint16_t want = static_cast<uint16_t>(std::min<uint32_t>(0xffffu, uint32_t(g_cap_base[i]) * uint32_t(mult)));
        if (want != now) sh(row + 0xe, want);
        g_cap_set[i] = want;
    }
    if (mult != g_cap_mult)
        std::fprintf(stderr, "[multihero] game frame %llu: ammo maximum x%d (Shared: the heroes in this world)\n", g.game_frame, mult);
    g_cap_mult = mult;
}

void players_frame(unsigned long long game_frame) {
    if (g_alone_pending >= 0 && !level_exit_busy()) players_go_alone(g_alone_pending);
    ammo_caps_update();
    if (g.on < 0) {
        // (the switches the network's two heroes use too, read whether or not RAC1_MULTIHERO turns player 2 on here)
        if (const char* v = std::getenv("RAC1_MULTIHERO_ISOLATE")) g.isolate = std::atoi(v) != 0;
        if (const char* v = std::getenv("RAC1_MULTIHERO_DEATH")) g.soft_death = std::strcmp(v, "level") != 0;
        if (const char* v = std::getenv("RAC1_MULTIHERO_COUNTDOWN")) g.countdown = std::strtoull(v, nullptr, 10);
        if (const char* v = std::getenv("RAC1_MULTIHERO_DOWN_HOLD")) g.down_hold = std::atoi(v) != 0;
        if (const char* v = std::getenv("RAC1_MULTIHERO_SCENE_GATHER")) g.scene_gather = std::atoi(v) != 0;
        if (const char* v = std::getenv("RAC1_MULTIHERO_TARGET")) g.target_nearest = std::strcmp(v, "p1") != 0;
        if (const char* v = std::getenv("RAC1_MULTIHERO_GOTO"); v != nullptr && std::strchr(v, '@') != nullptr) {
            g.goto_id = *v >= '0' && *v <= '9' ? std::string() : std::string(v, static_cast<std::size_t>(std::strchr(v, '@') - v));  // (a level mod's level.id)
            g.goto_level = std::atoi(v);
            g.goto_at = std::strtoull(std::strchr(v, '@') + 1, nullptr, 10);
        }
        if (const char* v = std::getenv("RAC1_MULTIHERO_PARTS"); v != nullptr && std::strchr(v, '-') != nullptr) {
            g.parts_from = std::strtoull(v, nullptr, 10);
            g.parts_to = std::strtoull(std::strchr(v, '-') + 1, nullptr, 10);
        }
        if (const char* v = std::getenv("RAC1_MULTIHERO_VENDOR_AT")) {  // (testing: player 2 opens its PDA's Vendor, 12.22)
            g.vendor_at = std::strtoull(v, nullptr, 10);
            g.vendor_at_on = true;
        }
        if (const char* v = std::getenv("RAC1_MULTIHERO_MOVIE_AT"); v != nullptr && std::strchr(v, '@') != nullptr) {  // (testing, 15.17)
            g.movie_at_n = std::atoi(v);
            g.movie_at = std::strtoull(std::strchr(v, '@') + 1, nullptr, 10);
            if (const char* c = std::strchr(v, ':')) g.movie_at_p2 = std::atoi(c + 1) == 2;
        }
        if (const char* v = std::getenv("RAC1_MULTIHERO_SCENE_AT"); v != nullptr && std::strchr(v, '@') != nullptr) {
            g.scene_at_id = std::atoi(v);
            g.scene_at = std::strtoull(std::strchr(v, '@') + 1, nullptr, 10);
            if (const char* c = std::strchr(v, ':')) g.scene_at_p2 = std::atoi(c + 1) == 2;
        }
        // (the players: RAC1_MULTIHERO=<n>, 2..4; the network makes player 2 alone for now)
        const char* e = std::getenv("RAC1_MULTIHERO");
#if defined(__WIIU__)
        if (!e) {
            const char* split = std::getenv("RAC1_MULTIHERO_SPLIT");
            if (split && std::atoi(split) == 2) e = split;
        }
#endif
        const int count = e != nullptr ? std::atoi(e) : 0;
        players_up_to(count >= 2 && count <= kMaxPlayers ? count : 2);
        auto number = [](const char* v) {
            const int n = std::atoi(v);
            return n >= 1 && n <= kMaxPlayers ? n : 1;
        };
        if (const char* v = std::getenv("RAC1_MULTIHERO_KILL"); v != nullptr && std::strchr(v, ':') != nullptr) {
            g_kill_rest = v;
            kill_next();
        }
        if (const char* v = std::getenv("RAC1_MULTIHERO_HUD")) {
            g.hud_own = std::strcmp(v, "own") == 0;
            g.hud_player = number(v);
        }
        if (const char* v = std::getenv("RAC1_MULTIHERO_PLAYER_FILE"); v != nullptr && *v != 0) {
            Player& p2 = g.ex.front();
            p2.part_file = v;
            if (file_read(p2.part_file, p2.part_in))
                std::fprintf(stderr, "[multihero] player 2 starts from %s (%zu bytes)\n", v, p2.part_in.size());
        }
        if (count < 2 || count > kMaxPlayers) {
            if (g.on < 0) g.on = 0;  // (the network may still turn it on: players_net)
        } else {
            if (const char* v = std::getenv("RAC1_MULTIHERO_VIEW")) g.view = std::min(number(v), count);
            // (an extra player's view locally as over the network: one drawing, with that player's cameras, isolated, and
            // the picture's swap. The second drawing of section 12 (player 1's view first, then the shown one under the
            // frame journal) hangs the modern renderer's world worker in particles_vu1 (section 13; 27299a1's VIEW=3
            // windowed run, docs/multi-hero-n.md 9): RAC1_MULTIHERO_SECOND=1 keeps it, for the old checks)
            // RAC1_MULTIHERO_SPLIT=<views> (2..4, testing): local split screen, players 1..views each in a part of the
            // window (the host composes them: orig_main.cpp SplitCompose), docs/multi-hero-n.md 12
            if (const char* sp = std::getenv("RAC1_MULTIHERO_SPLIT"); sp != nullptr && std::atoi(sp) >= 2) {
                rac1::g_split_views = std::min(std::atoi(sp), count);
                if (const char* la = std::getenv("RAC1_MULTIHERO_SPLIT_LAYOUT")) rac1::g_split_layout = std::atoi(la);  // (testing: 0 side by side, 1 top and bottom, 2 quarters)
                rac1::g_split_view_hook = split_view_hook;
                rac1::g_frame_draw_at_once = true;  // (no pipelined frame: every view drawn at once)
                rac1::g_split_par_ok = true;
                if (std::getenv("RAC1_MULTIHERO_ISOLATE") == nullptr) g.isolate = true;
                if (const char* sh = std::getenv("RAC1_MULTIHERO_SPLIT_HUD")) g_split_hud = std::atoi(sh) != 0;
                g.view = 1;
            }
            const char* sd = std::getenv("RAC1_MULTIHERO_SECOND");
            if (g.view >= 2 && (sd == nullptr || std::atoi(sd) == 0)) {
                g.one_drawing = true;
                if (std::getenv("RAC1_MULTIHERO_ISOLATE") == nullptr) g.isolate = true;
                g_view_swap_hook = view_swap_hook;
            }
            std::string how;
            for (Player& p : g.ex) {
                // RAC1_MULTIHERO_P<n>: where player n's pad comes from (idle, mirror, pad[:<joystick>])
                const std::string var = "RAC1_MULTIHERO_P" + std::to_string(p.number);
                const char* v = std::getenv(var.c_str());
#if defined(__WIIU__)
                const std::string src = v ? v : (rac1::g_split_views == 2 ? "pad" : "idle");
#else
                const std::string src = v != nullptr ? v : "idle";
#endif
                p.source = Source::kIdle;
                if (src == "mirror") p.source = Source::kMirror;
                else if (src == "walk") p.source = Source::kWalk;
                else if (src.rfind("pad", 0) == 0) {
                    p.source = Source::kPad;
                    if (src.size() > 4 && src[3] == ':') p.joystick = std::atoi(src.c_str() + 4);
                } else if (src != "idle") std::fprintf(stderr, "[multihero] unknown %s '%s': idle\n", var.c_str(), src.c_str());
                how += (how.empty() ? "" : ", ") + std::string("player ") + std::to_string(p.number) + " from " + src;
                // RAC1_MULTIHERO_P<n>_START=<f>[,<f>...] (testing): Start held at those frames of the player's (since placed);
                // RAC1_MULTIHERO_P<n>_PRESS=[g]<f>:<button>[,...] (g: a game frame): any button (st sel l3 r3 up down left right l1 r1 l2 r2 tri o x sq)
                if (const char* st = std::getenv((var + "_START").c_str()))
                    for (const char* q = st; *q != 0;) {
                        char* e;
                        const unsigned long long f = std::strtoull(q, &e, 10);
                        if (e == q) break;
                        p.presses.emplace_back(f, 0x0800);
                        q = *e == ',' ? e + 1 : e;
                    }
                if (const char* eq = std::getenv((var + "_EQUIP").c_str())) {  // (testing: <item>@<game frame>, asked in hand)
                    int item = 0;
                    if (std::sscanf(eq, "%i@%llu", &item, &p.equip_at) == 2) p.equip_item = item;
                }
                if (const char* pr = std::getenv((var + "_PRESS").c_str())) {
                    static const std::pair<const char*, uint16_t> kNames[] = {
                        {"st", 0x0800}, {"sel", 0x0100}, {"l3", 0x0200}, {"r3", 0x0400}, {"up", 0x1000}, {"right", 0x2000},
                        {"down", 0x4000}, {"left", 0x8000}, {"l2", 0x0001}, {"r2", 0x0002}, {"l1", 0x0004}, {"r1", 0x0008},
                        {"tri", 0x0010}, {"o", 0x0020}, {"x", 0x0040}, {"sq", 0x0080}};
                    const std::string all = pr;
                    for (size_t a = 0; a < all.size();) {
                        size_t b = all.find(',', a);
                        if (b == std::string::npos) b = all.size();
                        const std::string item = all.substr(a, b - a);
                        const size_t colon = item.find(':');
                        uint16_t held = 0;
                        if (colon != std::string::npos)
                            for (const auto& [name, bit] : kNames)
                                if (item.compare(colon + 1, std::string::npos, name) == 0) held = bit;
                        const bool by_game = !item.empty() && item[0] == 'g';  // (g<n>: at game frame n)
                        const unsigned long long f = std::strtoull(item.c_str() + (by_game ? 1 : 0), nullptr, 10);
                        if (held != 0) p.presses.emplace_back(by_game ? (f | kPressByGame) : f, held);
                        else std::fprintf(stderr, "[multihero] %s_PRESS: '%s' not understood\n", var.c_str(), item.c_str());
                        a = b + 1;
                    }
                }
            }
            turn_on(how.c_str());
        }
    }
    g.game_frame = game_frame;  // (also while off: the network may turn player 2 on, and its lines name the frame)
    if (g.on == 0) return;
    hold_line(game_frame);
    for (Player& p : g.ex) {
        if (p.moby != 0 && scene_mode()) p.scene_seen = true;
        // (after a level load the player waits to be placed again: if that takes long, why; the network's run of 530a591
        // placed it on no machine after a change to level 2, section 41)
        if (p.placed != 0 && lvd::registry_loads() != p.loads) {
            if (++p.unplaced_frames % 600 == 0)  // (every 600 frames: what the game waits on; the headless s4n run, 12.20)
                std::fprintf(stderr, "[multihero] game frame %llu: player %d not placed for %llu frames after a load: game mode %d, "
                                     "level %d, player 1 health %d, spawns refused %llu, dialog 0x%08x 0x%08x\n",
                             game_frame, p.number, static_cast<unsigned long long>(p.unplaced_frames), lw(OV(0x0015f5c4)),
                             lw(0x0015ed84), static_cast<int32_t>(hero_view().health), p.refused, lw(OV(0x00151720)),
                             lw(OV(0x001516ec)));
        } else {
            p.unplaced_frames = 0;
        }
        // the M4 counters by the player's frames since its placing (the same frames on every machine: comparable over the
        // network)
        if (p.moby != 0 && p.since_place != 0 && p.since_place % 600 == 0 && p.since_place != p.counted_at) {
            p.counted_at = p.since_place;
            int32_t bolts = 0;
            for (size_t i = 0; i < kCount; ++i)
                if (kList[i].part == 5 && p.ctx[i].size() == 4) std::memcpy(&bolts, p.ctx[i].data(), 4);
            int32_t bolts1 = lw(0x0015ed98), health = ctx_health(p), health1 = static_cast<int32_t>(hero_view().health);
            if (items_shared()) {  // (S1: the one copy, the game's)
                bolts = lw(0x0015ed98);
            } else if (g.upd_player == p.number) {  // (its context in place, player 1's in its slot: its Vendor, 12.23)
                std::swap(bolts, bolts1);
            }
            if (g.upd_player == p.number) std::swap(health, health1);
            std::fprintf(stderr, "[multihero] player %d frame %llu: mobys updated with player %d %llu, context changes %llu; bolts "
                                 "player %d %d, player 1 %d; health player %d %d, player 1 %d; after-scene moves %llu; at %.2f %.2f %.2f\n",
                         p.number, p.since_place, p.number, p.target_count, g.target_swaps, p.number, bolts, bolts1, p.number,
                         health, health1, p.scene_moves, lwc1(p.moby + 0x10), lwc1(p.moby + 0x14), lwc1(p.moby + 0x18));
        }
    }
    // the sim hash's parts, keyed by player 2's frames since its placing (the same on every machine, whatever the game
    // frame numbers): its first 30 frames, then every 60 to 600 (to find what parts first, run against run)
#if defined(__WIIU__)
    // (27 ms a line there, thirty steps one after the other: only when asked for, RAC1_MULTIHERO_LOG_PARTS=1)
    static const bool lines = std::getenv("RAC1_MULTIHERO_LOG_PARTS") != nullptr;
    if (Player& p = g.ex.front(); lines && p.moby != 0 && p.log_parts && p.since_place != 0 && p.since_place != p.logged_at &&
                                  (p.since_place <= 30 || (p.since_place <= 600 && p.since_place % 60 == 0))) {
#else
    if (Player& p = g.ex.front(); p.moby != 0 && p.log_parts && p.since_place != 0 && p.since_place != p.logged_at &&
                                  (p.since_place <= 30 || (p.since_place <= 600 && p.since_place % 60 == 0))) {
#endif
        p.logged_at = p.since_place;
        char why[48];
        std::snprintf(why, sizeof why, "player 2 frame %llu", p.since_place);
        players_log_parts(why, game_frame);
    }
    // (testing: RAC1_MULTIHERO_PARTS=<from>-<to>, every game frame of the range, run against run: where a parting starts
    // when it falls between the lines above, docs/multi-hero-n.md 12.9)
    if (g.parts_to != 0 && game_frame >= g.parts_from && game_frame <= g.parts_to) players_log_parts("frame", game_frame);
    if (game_frame % 600 == 0) {
        // (the costs of section 45 over the last 600 game frames, ms per frame)
        const double k = 1e-6 / 600.0;
        std::fprintf(stderr, "[multihero] frame %llu costs, ms per frame: the extra players' frames %.3f, moby pass context changes %.3f, "
                             "drawing prepared %.3f, drawing %.3f, drawing undone %.3f\n",
                     game_frame, g_cost.p2 * k, g_cost.mobys * k, g_cost.pre * k, g_cost.draw * k, g_cost.post * k);
        if (rac1::g_split_views >= 2)
            std::fprintf(stderr, "[multihero] frame %llu split: views' journal and put-back %.3f ms per frame, %llu bytes put back, %llu views not journaled\n",
                         game_frame, g_cost.split_keep * k, g_split_undone, g_split_unjournaled);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        {
            // (player_parts.h: how often a moby pass had each part brought, over the same frames)
            std::string line;
            static const char* const kNames[kPlayerParts] = {"pose", "cameras", "hud", "weapons", "pad", "view", "ammo", "joints", "camera words"};
            for (int part = 0; part < kPlayerParts; ++part) line += std::string(" ") + kNames[part] + " " + std::to_string(g.parts_taken[part]), g.parts_taken[part] = 0;
            std::fprintf(stderr, "[multihero] frame %llu parts asked for while away:%s\n", game_frame, line.c_str());
        }
#endif
#if defined(__WIIU__)
        if (g_left_frames != 0)
            std::fprintf(stderr, "[multihero] frame %llu: %llu frames of other players, %.2f layers' keys of 6 left at each, the weapons' part at %llu\n",
                         game_frame, g_left_frames, static_cast<double>(g_left_layers) / static_cast<double>(g_left_frames), g_left_weapons);
        g_left_frames = g_left_layers = g_left_weapons = 0;
#endif
        g_cost = Costs{};
        part_save_all();  // (RAC1_MULTIHERO_PLAYER_FILE: player 2's part, what it takes home)
        // (an extra player's runs count gameplay frames: one game frame can run two, the extra update of a frame that ran
        // long, overlay_frame_end, so the runs can pass the game frames)
        for (const Player& p : g.ex) {
            int32_t state = 0, bolts = 0;
            uint8_t respawn = 0;
            for (size_t i = 0; i < kCount; ++i)
                if (kList[i].part == 5 && p.ctx[i].size() == 4) std::memcpy(&bolts, p.ctx[i].data(), 4);
            if (g.upd_player == p.number || items_shared()) bolts = lw(0x0015ed98);  // (its context in place: its Vendor,
                                                                                     // 12.23; or S1's one copy)
            if (p.ctx[1].size() == kHeroSize) {
                std::memcpy(&state, p.ctx[1].data() + 0x2084, 4);
#if defined(__WIIU__)
                respawn = p.ctx[1][ee_host_byte(0x20b1)];
#else
                respawn = p.ctx[1][0x20b1];
#endif
            }
            std::fprintf(stderr, "[multihero] frame %llu: player %d ran %llu gameplay frames, waited %llu, placed %llu times, spawn "
                                 "refused %llu; health %d state 0x%x respawn %u; mobys updated with it %llu; bolts %d\n",
                         game_frame, p.number, p.runs, p.skipped, p.placed, p.refused,
                         g.upd_player == p.number ? static_cast<int32_t>(hero_view().health) : ctx_health(p), state, respawn,
                         p.target_count, bolts);
        }
        int32_t health1 = static_cast<int32_t>(hero_view().health), bolts1 = lw(0x0015ed98);
        if (const Player* in = player(g.upd_player)) {  // (another's context in place: player 1's in its slot, 12.23)
            health1 = ctx_health(*in);
            for (size_t i = 0; i < kCount && !items_shared(); ++i)
                if (kList[i].part == 5 && in->ctx[i].size() == 4) std::memcpy(&bolts1, in->ctx[i].data(), 4);
        }
        std::fprintf(stderr, "[multihero] frame %llu: player 1 health %d bolts %d; view %d drawn %llu times (second drawing refused "
                             "%llu, bytes undone %llu); sim hash %016llx; moby pass context changes %llu; "
                             "player 1's fog put back %llu\n",
                     game_frame, health1, bolts1, g.view, g.views, g_second_refused,
#if defined(__WIIU__)
                     g_undone_bytes, g_net_session ? 0ull : static_cast<unsigned long long>(players_sim_hash()), g.target_swaps, g_fog_made_again);  // (as above)
#else
                     g_undone_bytes, static_cast<unsigned long long>(players_sim_hash()), g.target_swaps, g_fog_made_again);
#endif
        if (g.isolate) {
#if defined(__WIIU__)
            for (auto& core : g_put_back_thirds)
                for (uint32_t o = 0; o < kMobySize; ++o) {
                    g.put_back_moby[o] += std::exchange(core[0][o], 0);
                    if (o < 0x80) g.put_back_pvars[o] += std::exchange(core[1][o], 0);
                }
#endif
            std::fprintf(stderr, "[multihero] the drawing's writes put back, by offset: mobys");
            for (uint32_t o = 0; o < kMobySize; ++o)
                if (g.put_back_moby[o]) std::fprintf(stderr, " +0x%02x:%llu", o, static_cast<unsigned long long>(g.put_back_moby[o]));
            std::fprintf(stderr, "; pvars");
            for (uint32_t o = 0; o < 0x80; ++o)
                if (g.put_back_pvars[o]) std::fprintf(stderr, " +0x%02x:%llu", o, static_cast<unsigned long long>(g.put_back_pvars[o]));
            std::fprintf(stderr, "; particle flags %llu", static_cast<unsigned long long>(g.put_back_parts));
            for (size_t k = 0; k < kLeakCutCount; ++k)
                std::fprintf(stderr, "; %s %llu", kLeakCuts[k].what, static_cast<unsigned long long>(g.put_back_cuts[k]));
            std::fprintf(stderr, "; collision head %llu, hit list %llu, contact ring %llu, joint cache %llu, its keys %llu\n",
                         static_cast<unsigned long long>(g.put_back_coll[0]), static_cast<unsigned long long>(g.put_back_coll[1]),
                         static_cast<unsigned long long>(g.put_back_coll[2]), static_cast<unsigned long long>(g.put_back_coll[3]),
                         static_cast<unsigned long long>(g.put_back_coll[4]));
            std::fprintf(stderr, "[multihero] the drawing kept apart: %s (%s), %llu drawings, %llu pages and %llu bytes put back, "
                                 "%llu shadow bytes laid, %zu shadow pages, refused %llu, dropped %llu, foreign pages %llu\n",
                         g.apart ? "on" : "off", g_apart.by_journal ? "journal" : "page protection", g_apart.frames,
                         g_apart.pages_put, g_apart.bytes_put, g_apart.laid_bytes, g_apart.shadow.size(), g_apart.refused,
                         g_apart.dropped, g_apart.foreign);
        }
    }
}

void players_net(int local_player, int players, bool own) {
    // (the session's players, exactly: a machine's own RAC1_MULTIHERO count must not add players the others lack)
    players = std::max(2, std::min(players, kMaxPlayers));
    players_up_to(players);
    if (static_cast<int>(g.ex.size()) > players - 1) g.ex.resize(static_cast<size_t>(players - 1));
    local_player = std::max(1, std::min(local_player, players));
    // each machine its own player's view only with RAC1_MULTIHERO_NET_VIEW=own (testing): the second drawing it needs
    // still parts the machines and hangs the modern renderer's world worker (docs/multi-hero.md 13); by default every
    // machine shows player 1's view
    // each machine its own player's HUD only with RAC1_MULTIHERO_HUD=own (testing): hud_update keeps its own counters
    // (0x15fab8, the table at 0x17dc58: docs/multi-hero.md 9), which would then differ between the machines; whether the
    // simulation reads them is the census's question (section 13), so by default every machine shows player 1's HUD
    // `own` (a drop-in game, the menus' way: docs/multiplayer-menus.md 5): both are each machine's own by default, as
    // confirmed in N3's and drop-in's runs; the switches still choose (RAC1_MULTIHERO_NET_VIEW=1, RAC1_MULTIHERO_HUD=1:
    // player 1's)
    const char* hv = std::getenv("RAC1_MULTIHERO_HUD");
    const bool hud_own = hv != nullptr ? g.hud_own || std::strcmp(hv, "own") == 0 : own;
    g.hud_own = hud_own;
    g.hud_player = hud_own ? local_player : 1;
    g.net_me = local_player;
    const char* nv = std::getenv("RAC1_MULTIHERO_NET_VIEW");
    g.view = (nv != nullptr ? std::strcmp(nv, "own") == 0 : own) ? local_player : 1;
    // (one drawing per machine, and on every machine the same isolation of what the drawing writes, whichever view it
    // draws: a machine does not know which view the others show, so the isolation is always on over the network)
    g.one_drawing = true;
    g.isolate = true;
    const char* ap = std::getenv("RAC1_MULTIHERO_DRAW_APART");
    // (off by default since d9ea858's runs: its picture hangs the renderer and crashes headless; section 28)
    g.apart = ap != nullptr && (std::atoi(ap) != 0 || std::strcmp(ap, "check") == 0 || std::strcmp(ap, "journal") == 0);
    const char* lf = std::getenv("RAC1_MULTIHERO_LEAK_FIND");
    g_leak_on = lf != nullptr && std::atoi(lf) != 0 && !g.apart;
    g.apart_check = ap != nullptr && std::strcmp(ap, "check") == 0;
    g_apart.journal_only = ap != nullptr && std::strcmp(ap, "journal") == 0;
    // (the picture drawn inside the view swap, never pipelined: the drawing's bytes are in EE memory only between the
    // swaps, and a pipelined frame is drawn after the next update from live memory: section 24)
    g_frame_draw_at_once = g.apart;
    g_view_swap_hook = view_swap_hook;
    g_picture_hook = picture_hook;  // (the pictures' collision queries kept out of the simulation, multi-hero-n.md 14.12)
    g_sound_queries_hook = sound_queries_hook;  // (the sounds' occlusion kept out of the simulation, multi-hero-n.md 14.17)
    for (Player& p : g.ex) p.source = Source::kNet;
    if (g.on != 1) turn_on("the network (the guest's record)");
    std::fprintf(stderr, "[multihero] the network drives players 2..%d; this machine is player %d, draws player %d's view (%s), "
                         "player %d's HUD\n",
                 players, local_player, g.view, g.one_drawing ? "one drawing" : "player 1's drawing", g.hud_player);
}

void players_local_packet(int local_index, uint8_t packet[6]) {
    if (local_index < 1 || local_index >= kMaxPlayers) return;
    while (static_cast<int>(g_locals.size()) < local_index) {
        Player p;
        p.number = static_cast<int>(g_locals.size()) + 2;
        const std::string var = "RAC1_MULTIHERO_L" + std::to_string(p.number);
        const char* v = std::getenv(var.c_str());
        const std::string src = v != nullptr ? v : "pad";
        p.source = Source::kPad;
        if (src == "idle") p.source = Source::kIdle;
        else if (src == "mirror") p.source = Source::kMirror;
        else if (src == "walk") p.source = Source::kWalk;
        else if (src.rfind("pad", 0) == 0) {
            if (src.size() > 4 && src[3] == ':') p.joystick = std::atoi(src.c_str() + 4);
        } else std::fprintf(stderr, "[multihero] unknown %s '%s': pad\n", var.c_str(), src.c_str());
        std::fprintf(stderr, "[multihero] this machine's local player number %d (local index %d; its game player is its slot's) from %s\n",
                     p.number, p.number - 1, src.c_str());
        g_locals.push_back(std::move(p));
    }
    Player& p = g_locals[static_cast<size_t>(local_index - 1)];
    ++p.pad_frames;
    read_packet(p);
    std::memcpy(packet, p.packet, 6);
}

void players_local(int players, int layout) {
    players = std::max(2, std::min(players, kMaxPlayers));
    players_up_to(players);
    advanced_options_forget();
    vibration_context(0, false);
    if (static_cast<int>(g.ex.size()) > players - 1) g.ex.resize(static_cast<size_t>(players - 1));
    rac1::g_split_layout = players > 2 ? 2 : std::max(0, std::min(layout, 2));
    rac1::g_split_views = players;
    rac1::g_split_view_hook = split_view_hook;
    rac1::g_frame_draw_at_once = true;  // (no pipelined frame: every view drawn at once)
    rac1::g_split_par_ok = true;
    g.isolate = true;
    g_split_hud = true;
    g.view = 1;
    g.hud_player = 1;
#if defined(__WIIU__)
    const std::vector<int> dealt(players, 1);  // Automatic, assigned by wiiu_input.cpp
#else
    const std::vector<int> dealt = devices_deal(players, g_lead_chosen, pads_present());
#endif
    g_lead_chosen = 0;
    g_lead = dealt[0];
    if (g_lead >= 3) choice_sync(1, g_lead);  // (a keyboard lead keeps player 1's own choice: its pads are the rest)
    g_device_shown[1].store(g_lead);
    std::fprintf(stderr, "[multihero] player 1's device: %s\n", device_words(g_lead).c_str());
    for (Player& p : g.ex) {
        device_give(p, dealt[static_cast<size_t>(p.number - 1)]);
        g_device_shown[p.number].store(device_code(p));
        std::fprintf(stderr, "[multihero] player %d's device: %s\n", p.number, device_words(device_code(p)).c_str());
    }
    if (g.on != 1) turn_on("the main menu's Local");
    players_synced_rules(true, "the main menu's Local");  // (S3: Local is synced mode: one inventory, the death countdown)
    static constexpr const char* kLayouts[] = {"side by side", "top and bottom", "grid"};
    std::fprintf(stderr, "[multihero] the main menu's Local: %d players on this machine, split %s\n", players,
                 kLayouts[rac1::g_split_layout]);
}

void players_scene_play(bool on) { scene_play_set(on); }
bool players_movie_mine() { return !g_movie_other.load(std::memory_order_relaxed); }  // (F7 part 5, 15.17)  // (F7: the definition in the unnamed namespace)
bool players_room_screen(std::vector<uint8_t>& rgba, int& w, int& h, float at[3], uint64_t& serial) {  // (15.19)
    const std::lock_guard<std::mutex> lock(g_room_screen_mutex);
    if (!g_room_screen.on) return false;
    if (serial != g_room_screen.serial) {
        rgba = g_room_screen.rgba;
        serial = g_room_screen.serial;
    }
    w = g_room_screen.w;
    h = g_room_screen.h;
    std::memcpy(at, g_room_screen.at, 3 * sizeof(float));
    return true;
}
bool players_room_movie(float& gain, bool& mine) {  // (15.19)
    if (!g_room_movie_on.load(std::memory_order_relaxed)) return false;
    gain = g_room_movie_gain.load(std::memory_order_relaxed);
    mine = g_room_movie_mine.load(std::memory_order_relaxed);
    return true;
}

void players_items_shared(bool on, const char* why) {  // (Shared mode: one inventory and bolts in a room, as Co-op's)
    if (std::getenv("RAC1_MULTIHERO_SHARED") != nullptr) return;
    g_items_shared = on ? 1 : 0;
    std::fprintf(stderr, "[multihero] one inventory and bolts %s (%s)\n", on ? "on" : "off", why);
}
void players_synced_rules(bool on, const char* why) {
    g_synced_rules = on;
    // (the variables, when set, win: a run's own choice; S3, docs/multiplayer-modes.md 11. Off: the variables' again, so
    // a session after a Co-op one does not keep its rules)
    if (std::getenv("RAC1_MULTIHERO_SHARED") == nullptr) g_items_shared = on ? 1 : 0;
    if (const char* v = std::getenv("RAC1_MULTIHERO_COUNTDOWN"); v == nullptr) g.countdown = on ? kSyncedCountdown : 0;
    if (!on && !items_shared() && g.countdown == 0) return;  // (nothing to tell)
    std::fprintf(stderr, "[multihero] synced mode's rules (%s): one inventory and bolts %s, death countdown %llu frames\n", why,
                 items_shared() ? "on" : "off", g.countdown);
}

int players_down_left(int player) {
    if (player < 1 || player > kMaxPlayers || g.countdown == 0 || g.down_at[player] == 0) return -1;
    const unsigned long long since = g.game_frame - g.down_at[player];
    return since >= g.countdown ? 0 : static_cast<int>(g.countdown - since);
}

int players_local_count() { return g.on == 1 && rac1::g_split_views >= 2 ? static_cast<int>(g.ex.size()) + 1 : 0; }
void players_device_set(int player, int device) {
    if (player >= 1 && player <= kMaxPlayers && device >= 1) g_device_want[player].store(device);
}
void players_device_listen(int player) {
    // (a press newly made after this: what is held now, such as the Cross that chose it, is not one)
    g_keys_were = true;
    g_pads_were = ~0u;
    g_listen_frames = 0;
    g_device_listen.store(player >= 1 && player <= kMaxPlayers ? player : 0);
}
int players_device_listening() { return g_device_listen.load(); }
int players_view_drawn() { return g.on == 1 && g.one_drawing ? g.view : 1; }
void players_local_chosen() { g_lead_chosen = host_input::g_last_device; }
// the player whose vibration the pad in use gets when the machine has one player: over the network its own
int players_pad_player() {
    if (g.net_me != 0) return g.net_me;
    return g.on == 1 && players_local_count() < 2 && g.view >= 2 ? g.view : 1;
}
int players_device(int player) { return player >= 1 && player <= kMaxPlayers ? g_device_shown[player].load() : 0; }

void players_net_split(const std::vector<int>& players) {
    // N6 L2 (docs/multi-hero-n.md 13.2): a machine with two or more local players shows them in split screen, view 1 its
    // first (the machine's own view, as N3), view v its v-th; RAC1_MULTIHERO_SPLIT=0 keeps one view. Every machine draws
    // isolated already (players_net), and the extra views are journaled and put back whole (12.10): the simulation is
    // the same whatever a machine shows
    const char* sp = std::getenv("RAC1_MULTIHERO_SPLIT");
    // (headless: no window to show it; the l6 run of 12ae110 hung both machines with it, 13.3)
    if (players.size() < 2 || (sp != nullptr && std::atoi(sp) == 0) || std::getenv("RAC1_HEADLESS") != nullptr) return;
    g.split_list = players;
    if (g.split_list.size() > 4) g.split_list.resize(4);
    g.view = g.split_list[0];
    g.hud_player = g.split_list[0];  // (each view its own player's HUD: view 1's here, the others' in the split hook)
    rac1::g_split_views = static_cast<int>(g.split_list.size());
    rac1::g_split_view_hook = split_view_hook;
    rac1::g_frame_draw_at_once = true;
    rac1::g_split_par_ok = false;
    if (g_host_frames) g_host_frames(false);
    g_split_hud = true;
    if (const char* sh = std::getenv("RAC1_MULTIHERO_SPLIT_HUD")) g_split_hud = std::atoi(sh) != 0;
    std::string list;
    for (int n : g.split_list) list += (list.empty() ? "" : ", ") + std::to_string(n);
    std::fprintf(stderr, "[multihero] this machine's %zu local players in split screen: players %s\n", g.split_list.size(), list.c_str());
}

int race::view() { return g.view; }
int race::actor() { return g_frame_player ? g_frame_player : g.upd_player; }
bool race::available(int n) {
    if (!players_placed(n) || g.down_at[n]) return false;
    bool ok = false;
    players_run_as(n, [&] { ok = normal_hero(n) && hero_view().substate != 0x16; });
    return ok;
}
uint32_t race::copy_board(uint32_t source) {
    std::vector<uint32_t> reserved;
    for (auto offset : owned_word_offsets()) {
        reserved.push_back(lwu(kHero + offset));
        for (const Player& p : g.ex) {
            if (!p.placed_now()) continue;
            uint32_t m;
            std::memcpy(&m, p.ctx[1].data() + offset, 4);
            reserved.push_back(m);
        }
    }
    auto m = spawn_avoiding(439, reserved, lwu(OV(0x15ffd8)), lwu(OV(0x15ffe0)));
    if (!m) return 0;
    moby_copy(m, source);
    pose_own(m);
    sw(m+0xa0, 0x80807f7f);
    return m;
}

void players_net_packet(int player, const uint8_t packet[6]) {
    if (Player* p = player_of(player)) std::memcpy(p->packet, packet, 6);
}

void players_net_present(int player, bool present) {
    Player* p = player_of(player);
    if (p == nullptr || p->gone) return;
    if (present) {
        p->seen = true;
    } else if (p->seen) {
        p->gone = true;
        std::fprintf(stderr, "[multihero] game frame %llu: player %d's machine left: its hero leaves at the next play frame\n",
                     g.game_frame, player);
    }
}

void players_frame_begin() {
    check_frame_begin();
    leak_frame_begin();
}

bool players_on() { return g.on == 1; }

bool players_quick_open() {
    // At this point the extra heroes have their current network packets
    // but pad_read_packet has only run for hero one. Read Triangle directly.
    constexpr auto offset = 0x17dc50 - 0x17dac0 + 3 * 0x90 + 0x14;
    for (const Player& p : g.ex) {
        if (!p.placed_now() || p.gone || (p.packet[1] & 0x10)) continue;
        for (size_t i = 0; i < kCount; ++i) {
            if (kList[i].lo != 0x17dac0 || p.ctx[i].size() < offset + 4) continue;
            uint32_t update;
            std::memcpy(&update, p.ctx[i].data() + offset, 4);
            if (update == OVF(0x00237ba0) || update == OVF(0x00238b80)) return true;
        }
    }
    return false;
}
// orig: (none) — enhancement (players.h)
int players_in_place() { return g.on == 1 ? g.upd_player : 1; }
int players_weapon_holder(int item, bool lower_in_hand) {
    if (g.on != 1 || !g_synced_rules || !items_shared() || item == 8 || item <= 0 || item >= 0x24) return 0;
    static constexpr uint8_t kNotWeapons[] = {0x0c, 0x16, 0x1a, 0x1b, 0x1f, 0x20, 0x02, 0x03, 0x04, 0x05, 0x06,
                                              0x07, 0x1c, 0x1d, 0x1e, 0x21, 0x22, 0x23};  // (progress_map.cpp's kItemIds)
    for (uint8_t id : kNotWeapons)
        if (item == id) return 0;
    constexpr size_t kHand = offsetof(Hero, slots) + 0x48;  // (slot 0's item kind: the item in hand)
    constexpr size_t kAsked = offsetof(Hero, slot_kinds);
    for (int n = 1; n <= kMaxPlayers; ++n) {
        if (n == g.upd_player) continue;
        const Player* slot = player(n == 1 ? g.upd_player : n);
        if (slot == nullptr || !slot->placed_now() || slot->gone) continue;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        const uint8_t* const h = slot_hero(*slot);
#else
        const std::vector<uint8_t>& h = slot->ctx[1];
#endif
        int32_t hand, asked, health;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        std::memcpy(&hand, h + kHand, 4);
        std::memcpy(&asked, h + kAsked, 4);
        std::memcpy(&health, h + 0x22a8, 4);
#else
        std::memcpy(&hand, h.data() + kHand, 4);
        std::memcpy(&asked, h.data() + kAsked, 4);
        std::memcpy(&health, h.data() + 0x22a8, 4);
#endif
#if defined(__WIIU__)
        if (h[ee_host_byte(offsetof(Hero, form))] != 0) continue;  // (as Clank or Giant Clank Ratchet's weapons are no one's)
#else
        if (h[offsetof(Hero, form)] != 0) continue;  // (as Clank or Giant Clank Ratchet's weapons are no one's)
#endif
        if (lower_in_hand ? n < g.upd_player && hand == item : hand == item || asked == item)
#if defined(__WIIU__)
            if (health > 0 && h[ee_host_byte(0x20b1)] == 0) return n;
#else
            if (health > 0 && h[0x20b1] == 0) return n;
#endif
    }
    return 0;
}

void players_ammo_save_clamp(uint32_t ee, uint32_t size, uint8_t* bytes) {
    if (g_cap_mult <= 1) return;
    constexpr uint32_t kAmmo = 0x0013d428;  // (inventory.h: ammo[item], int32 each)
    for (int i = 1; i < kInventoryItems; ++i) {
        const uint32_t at = kAmmo + 4u * static_cast<uint32_t>(i);
        if (at < ee || at + 4 > ee + size || g_cap_base[i] == 0) continue;
        int32_t v;
        std::memcpy(&v, bytes + (at - ee), 4);
#if defined(__WIIU__)
        v = static_cast<int32_t>(__builtin_bswap32(static_cast<uint32_t>(v)));  // (the save's bytes: the PS2's order)
#endif
        if (v > int32_t(g_cap_base[i])) {
            v = g_cap_base[i];
#if defined(__WIIU__)
            v = static_cast<int32_t>(__builtin_bswap32(static_cast<uint32_t>(v)));
#endif
            std::memcpy(bytes + (at - ee), &v, 4);
        }
    }
}

int players_other_in_form(int form) {
    if (g.on != 1) return 0;
    // (as hero_alive_pos: player 1, when another is in place, in that player's context slot)
    for (int n = 1; n <= kMaxPlayers; ++n) {
        if (n == g.upd_player) continue;
        const Player* slot = player(n == 1 ? g.upd_player : n);
        if (slot == nullptr || !slot->placed_now() || slot->gone) continue;
#if defined(__WIIU__)
        if (slot_hero(*slot)[ee_host_byte(offsetof(Hero, form))] == form) return n;
#else
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        if (slot_hero(*slot)[offsetof(Hero, form)] == form) return n;
#else
        if (slot->ctx[1][offsetof(Hero, form)] == form) return n;
#endif
#endif
    }
    return 0;
}
uint32_t players_extra_moby(int number) {
    const Player* p = player(number);
    return p != nullptr && p->placed_now() && !p->gone ? p->moby : 0;
}
int players_hero_in_context(uint32_t moby) {
    const int in = g_frame_player != 0 ? g_frame_player : g.upd_player;
    if (moby == 0) return 0;
    if (moby == lwu(OV(0x0015ffd8))) return in;
    for (const Player& p : g.ex)
        if (p.moby == moby) return p.number == in ? 1 : p.number;  // (the slot of the player in place holds player 1's record)
    return 0;
}

#if defined(__WIIU__)
// orig: (host) the mobys players_hero_number has a player for, and that player, at most 23 for each: how many. (The Wii U's moby renderer asks once
// a frame, not moby by moby)
int players_hero_mobys(uint32_t (&out)[92], uint8_t (&whose)[92]) {
    static_assert(kMaxPlayers * (kItemWords + 1) == 92);
    int n = 0;
    const auto add = [&](uint32_t m, int number) {
        for (int i = 0; i < n; ++i)
            if (out[i] == m) return;  // (the first that names it, in the order players_hero_number asks in)
        if (m != 0) out[n] = m, whose[n++] = static_cast<uint8_t>(number);
    };
    add(lwu(OV(0x0015ffd8)), 1);
    for (size_t i = 0; i < kItemWords; ++i) add(lwu(kPlayerHero + item_word(i)), 1);
    if (g.on != 1) return n;
    for (const Player& p : g.ex) {
        add(p.moby, p.number);
        if (p.ctx[1].size() != kHeroSize) continue;
        const uint8_t* const h = slot_hero(p);
        for (size_t i = 0; i < kItemWords; ++i) {
            uint32_t m;
            std::memcpy(&m, h + item_word(i), 4);
            add(m, p.number);
        }
    }
    return n;
}
#endif
int players_active_hero(uint32_t moby) {
    if (!moby) return 0;
    if (hero_view().moby == moby) return players_in_place();
    if (g.on == 1) {
        for (const Player& p : g.ex) {
            if (!p.placed_now() || p.gone || p.ctx[1].size() != kHeroSize) continue;
            uint32_t active;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            std::memcpy(&active, slot_hero(p) + offsetof(Hero, moby), sizeof active);
#else
            std::memcpy(&active, p.ctx[1].data() + offsetof(Hero, moby), sizeof active);
#endif
            if (active == moby) return p.number == g.upd_player ? 1 : p.number;
        }
    }
    return 0;
}

int players_hero_number(uint32_t moby) {
    if (moby == 0) return 0;
    if (moby == lwu(OV(0x0015ffd8))) return 1;
    // the items the hero in place wears or holds (its block's item words: the slots' mobys and moby_2, the helmet among them),
    // player 1's outside the exchanges (the drawing's time)
    for (size_t i = 0; i < kItemWords; ++i)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        if (lwu(kPlayerHero + item_word(i)) == moby) return 1;
#else
        if (lwu(kHero + item_word(i)) == moby) return 1;
#endif
    if (g.on != 1) return 0;
    for (const Player& p : g.ex)
        if (p.moby == moby || ctx_item_named(p, moby)) return p.number;
    return 0;
}

namespace {
// the sim hash's parts (players_sim_hash): each part's hash, in the order of `names`
struct Parts {
    std::vector<std::string> names;
    std::vector<uint64_t> hash;
    std::vector<bool> logged_only;  // (a part shown on the parts line and left out of players_sim_hash's total)
};
#if defined(__WIIU__)
// The bytes the hash is made of, taken at the tick (the parts' pieces, copied in three parts), and the hash made of them beside the game: 480 KB a
// byte at a time are 27 ms of the game's core, every 60th tick
struct SimBytes {
    struct Piece {
        const uint8_t* from;  // (null: at `at` of `loose`)
        uint32_t loose, at, size;
        uint32_t part;
        bool words;
    };
    std::vector<Piece> pieces;
    std::vector<uint8_t> loose, bytes;  // (what lies in no memory that stays; all of them)
    uint32_t size = 0, tick = 0;
    Parts parts;
    uint64_t total = 0;
    bool begun = false;
    void add(const uint8_t* b, size_t n, bool words) {
        const uint32_t at = size;
        size += (static_cast<uint32_t>(n) + 7u) & ~7u;
        pieces.push_back({words ? b : nullptr, static_cast<uint32_t>(loose.size()), at, static_cast<uint32_t>(n), static_cast<uint32_t>(parts.hash.size() - 1), words});
        if (!words) loose.insert(loose.end(), b, b + n);
    }
    void copy(int third) {
        const Third t(size, third, false);
        for (const Piece& p : pieces) {
            const size_t from = std::max<size_t>(t.from, p.at), to = std::min<size_t>(t.to, p.at + ((p.size + 3u) & ~3u));
            if (from < to) std::memcpy(bytes.data() + from, (p.from != nullptr ? p.from : loose.data() + p.loose) + (from - p.at), to - from);
        }
    }
    void make() {
        constexpr uint64_t kPrime = 1099511628211ull;
        for (const Piece& p : pieces) {
            uint64_t h = parts.hash[p.part];
            const uint8_t* const b = bytes.data() + p.at;
            size_t i = 0;
            if (p.words)
                for (; i + 4 <= p.size; i += 4) {  // (a word's bytes as the PS2 has them)
                    uint32_t w;
                    std::memcpy(&w, b + i, 4);
                    h = (h ^ (w & 0xffu)) * kPrime;
                    h = (h ^ (w >> 8 & 0xffu)) * kPrime;
                    h = (h ^ (w >> 16 & 0xffu)) * kPrime;
                    h = (h ^ (w >> 24)) * kPrime;
                }
            for (; i < p.size; ++i) h = (h ^ b[p.words ? (i ^ 3) : i]) * kPrime;
            parts.hash[p.part] = h;
        }
        total = 0xcbf29ce484222325ull;
        for (size_t i = 0; i < parts.hash.size(); ++i)
            if (!parts.logged_only[i]) total = (total ^ parts.hash[i]) * kPrime;
    }
} g_sim_bytes;
#endif
#if defined(__WIIU__)
Parts sim_parts(uint32_t moby_groups, SimBytes* take = nullptr) {
#else
Parts sim_parts(uint32_t moby_groups) {
#endif
    Parts p;
    auto add = [&](const std::string& name, bool logged_only = false) {
#if defined(__WIIU__)
        if (take != nullptr) {
            take->parts.hash.push_back(0xcbf29ce484222325ull);
            take->parts.logged_only.push_back(logged_only);
            return;
        }
#endif
        p.names.push_back(name);
        p.hash.push_back(0xcbf29ce484222325ull);
        p.logged_only.push_back(logged_only);
    };
    // (testing: RAC1_MULTIHERO_PARTS_RANGES=1, each part's EE ranges once on stderr, for a dump's differences)
    static bool ranges_said = false;
    const bool say_ranges = !ranges_said && moby_groups == 0 && std::getenv("RAC1_MULTIHERO_PARTS_RANGES") != nullptr && lw(OV(0x0015f5c4)) == 0 &&
                            lwu(OV(0x0015ffd8)) != 0;
    auto feed = [&](const uint8_t* b, size_t n) {
#if defined(__WIIU__)
        if (take != nullptr) return take->add(b, n, true);
#endif
        if (say_ranges && b >= ram() && b < ram() + 0x02000000u)
            std::fprintf(stderr, "[multihero] part range %s %06x %zx\n", p.names.back().c_str(), static_cast<unsigned>(b - ram()), n);
        uint64_t& h = p.hash.back();
        // (EE memory's words as the PS2 has them: the same hash on a machine that keeps them in its own order)
        for (size_t i = 0; i < n; ++i) h = (h ^ b[kWireSwapWords ? (i ^ 3) : i]) * 1099511628211ull;
    };
    // (bytes already in one order on every machine, not EE words: the IOP's description, the controls' little-endian blob)
    auto feed_bytes = [&](const uint8_t* b, size_t n) {
#if defined(__WIIU__)
        if (take != nullptr) return take->add(b, n, false);
#endif
        uint64_t& h = p.hash.back();
        for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    };
    auto rd = [](uint32_t a) {
        uint32_t v;
        std::memcpy(&v, ram() + (a & 0x01ffffffu), 4);
        return v;
    };
    for (size_t i = 0; i < kCount; ++i) {
#if defined(__WIIU__)
        char n[48] = "";  // (nor any name made when the bytes alone are taken)
        const auto name = [&](int number) { if (take == nullptr) std::snprintf(n, sizeof n, "p%d:%06x", number, kList[i].lo); };
        if (!kList[i].overlay) {
            name(1);
            add(n);
#else
        char n[48];
        if (!kList[i].overlay) {
            std::snprintf(n, sizeof n, "p1:%06x", kList[i].lo);
            add(n);
#endif
            feed(ram() + kList[i].lo, kList[i].size);
        }
        // (the visible zones: the drawing's, left out once the session agrees: session_fix.h, kZonesLocal)
        const bool drawn_only = kList[i].lo == 0x00173d00u && session_fix(SessionFix::kZonesLocal);
        for (const Player& q : g.ex) {  // (player 2's part keeps its name: two players hash as before)
#if defined(__WIIU__)
            name(q.number);
#else
            std::snprintf(n, sizeof n, "p%d:%06x", q.number, kList[i].lo);
#endif
            add(n);
            if (!drawn_only) feed(q.ctx[i].data(), q.ctx[i].size());
        }
    }
    add("seed");
    feed(ram() + ((rd(0x0012f76cu) + 0x58) & 0x01ffffffu), 4);
    const uint32_t first = rd(OV(0x0015ffd8)), end = rd(OV(0x0015ffe0)), spawned = rd(OV(0x0015ffdc)), pv = rd(OV(0x0015ffe8));
    if (first != 0 && end > first && end - first < 0x01000000u) {
        const uint32_t count = (end - first) / kMobySize,
                       per = moby_groups == 0 ? count : moby_groups >= count ? 1 : (count + moby_groups - 1) / moby_groups;
        for (uint32_t k = 0; k < count; k += per) {
            const uint32_t n = std::min(per, count - k);
            add(moby_groups == 0 ? "mobys" : "mobys " + std::to_string(k) + "+" + std::to_string(n));
            feed(ram() + ((first + k * kMobySize) & 0x01ffffffu), static_cast<size_t>(n) * kMobySize);
        }
    }
    // the collision's own state (coll_ranges, the joint cache's buffers left out: they follow its keys) and the native hit
    // and list: a drawing's query that leaks shows here at once, before the moby stamps it changes part the moby records
    add("coll");
    {
        CollRange cr[5];
        coll_ranges(cr);
        for (int k : {0, 2, 4})
            if (cr[k].size != 0) feed(ram() + (cr[k].at & 0x01ffffffu), cr[k].size);
        feed(reinterpret_cast<const uint8_t*>(&g_coll_state.hit), sizeof g_coll_state.hit);
        feed(reinterpret_cast<const uint8_t*>(g_coll_state.list), sizeof g_coll_state.list);
    }
    // the particles (pool *0x16016c, 0x40-byte records up to the highest slot *0x160174; the busy map 0x1b1880): the
    // drawing marks each particle it draws (+1 bit 0x20, particles_draw.cpp), so a drawing that leaks shows here first
    add("particles");
    {
        const uint32_t base = rd(OV(0x0016016c));
        const int32_t high = static_cast<int32_t>(rd(OV(0x00160174)));
        if (base != 0 && high >= 0 && high < 0x800) feed(ram() + (base & 0x01ffffffu), static_cast<size_t>(high + 1) * 0x40);
        feed(ram() + (OV(0x001b1880) & 0x01ffffffu), 0x200);
    }
    add("pvars");
    if (pv != 0 && spawned != 0 && end > spawned && end - spawned < 0x01000000u)
        feed(ram() + (pv & 0x01ffffffu), (end - spawned) / kMobySize * 0x80);
    // the sound block (the listener, the 30 slots: which sound each plays for which moby, its IOP handle, its state) and
    // the game's IOP (its sounds playing): their replies reach the simulation (a moby's +0x7d slot), multi-hero-n.md 14.18
    add("sound");
    sound_state_flush();  // (RAC1_SOUND_STATE=native: the host copy to its EE bytes first; nothing in ee)
    feed(ram() + 0x0013e550u, 0xd90);
    add("iop");  // (its clock, handlers with their sound ids, voices: 14.20)
    {
        const std::string d = snd989_iop_describe();
        feed_bytes(reinterpret_cast<const uint8_t*>(d.data()), d.size());
    }
    // the controls state the simulation reads and EE memory does not hold (advanced.cpp's heroes' aim, release, shoulder, mouse pitch,
    // lock frame, kept run frames, weapon keys' edge; quick_rings.cpp's per-player buttons and rings): the canonical bytes of what a
    // joining machine is given (players_net_state), as they lie (upd_player's context in the globals). LOGGED ONLY: not in
    // players_sim_hash's total yet, so that a wrong classification of one of its fields cannot make a false out-of-sync report.
    // To fold in (drop the flag) once two-machine runs, before and after a join, show it equal on both machines
    add("controls", true);
    {
        std::vector<uint8_t> c;
        advanced_heroes_state(c);
        quick_rings_heroes_state(c);
        feed_bytes(c.data(), c.size());
    }
#ifdef RAC1_NET_LOBBY
    if (online::coupled) {
        add("hero_profiles");
        const auto profiles = profile::confirmed();
        feed_bytes(profiles.data(), profiles.size());
    }
#endif
    // a level mod's running state (mod_state.h), once the session's machines agreed to give it to each other
    if (g_net_session && session_fix(SessionFix::kModState) && mod_state_active() && g_mod_state_shared) {
        add("mods");
        const uint64_t d = mod_state_hash();
#if defined(__WIIU__)
        uint8_t le[8];  // (the PC's byte order: the machines compare it)
        for (int k = 0; k < 8; ++k) le[k] = static_cast<uint8_t>(d >> (8 * k));
        feed_bytes(le, sizeof le);
#else
        feed_bytes(reinterpret_cast<const uint8_t*>(&d), sizeof d);
#endif
    }
    if (say_ranges) ranges_said = true;
    return p;
}
}  // namespace

void players_query_tick(uint32_t tick) {
    g_coll_query_hook = coll_query_hook;
    g_query_on = true;
    g_query_tick = tick;
    g_query_moby = 0;
}

void players_print_queries(uint32_t from, uint32_t to) {
    // by moby: each tick's total, then (moby index:queries/class) in pass order, "-" for the queries outside the pass
    std::printf("[multihero] queries by moby (index:count/class) ticks %u..%u:", from, to);
    const uint32_t m0 = lwu(OV(0x0015ffd8));
    for (uint32_t t = from; t <= to; ++t) {
        const QuerySites& q = g_sites[t % 128];
        if (q.tick != t) continue;
        std::vector<std::pair<int, uint32_t>> by;
        uint32_t total = 0;
        for (const QuerySite& x : q.sites) {
            total += x.count;
            auto it = std::find_if(by.begin(), by.end(), [&](const auto& e) { return e.first == x.moby; });
            if (it == by.end()) by.emplace_back(x.moby, x.count);
            else it->second += x.count;
        }
        std::printf(" |%u (%u)", t, total);
        for (auto [i, n] : by)
            if (i < 0) std::printf(" -:%u", n);
            else std::printf(" %d:%u/c%u", i, n, static_cast<unsigned>(lhu(m0 + static_cast<uint32_t>(i) * kMobySize + 0xa6)));
    }
    std::printf("\n");
    // by caller: count@player(p<n> player n's frame, else c<n> the context in place)/kind(m mobys, s sphere, c capsule,
    // g segment)/moby(- outside the pass):the chain's offsets for addr2line -e <binary>
    std::printf("[multihero] queries by caller (count@player/kind/moby:frames) ticks %u..%u:", from, to);
    for (uint32_t t = from; t <= to; ++t) {
        const QuerySites& q = g_sites[t % 128];
        if (q.tick != t) continue;
        std::printf(" |%u", t);
        for (const QuerySite& x : q.sites) {
            std::printf(" %u@%c%d/%c/", x.count, x.player > 0 ? 'p' : 'c', x.player > 0 ? x.player : -x.player,
                        "mscg"[x.kind & 3]);
            if (x.moby < 0) std::printf("-");
            else std::printf("%d", x.moby);
            std::printf(":%lx,%lx,%lx", static_cast<unsigned long>(x.f[0]), static_cast<unsigned long>(x.f[1]),
                        static_cast<unsigned long>(x.f[2]));
        }
    }
    std::printf("\n");
}

std::vector<uint8_t> players_moby_bytes(uint32_t& first) {
    first = lwu(OV(0x0015ffd8));
    const uint32_t end = lwu(OV(0x0015ffe0));
    if (first == 0 || end <= first || end - first >= 0x01000000u) return {};
    const uint8_t* b = ram() + (first & 0x01ffffffu);
    return std::vector<uint8_t>(b, b + (end - first));
}

// testing: RAC1_NET_RANGE_DUMP=<prefix>,<lo hex>,<from tick>,<to tick>: each player's bytes of the range at `lo` at each
// checksum tick in [from, to], to <prefix><tick>.p<n> (player 1's from the RAM, the others' from their contexts)
void players_range_dump(unsigned long long tick) {
    static const char* e = std::getenv("RAC1_NET_RANGE_DUMP");
    if (e == nullptr || g.on != 1) return;
    char prefix[256] = {};
    unsigned lo = 0, from = 0, to = 0;
    if (std::sscanf(e, "%255[^,],%x,%u,%u", prefix, &lo, &from, &to) != 4 || tick < from || tick > to) return;
    for (size_t i = 0; i < kCount; ++i) {
        if (kList[i].lo != lo) continue;
        auto out = [&](int n, const uint8_t* b, size_t size) {
            const std::string path = std::string(prefix) + std::to_string(tick) + ".p" + std::to_string(n);
            if (FILE* f = std::fopen(path.c_str(), "wb")) { std::fwrite(b, 1, size, f); std::fclose(f); }
        };
        std::vector<uint8_t> mine(kList[i].size);
        for (uint32_t k = 0; k < kList[i].size; ++k) mine[k] = lbu(ovl_xlate_data(lo) + k);
        out(g.upd_player, mine.data(), mine.size());
        for (const Player& p : g.ex)
            if (p.number != g.upd_player && p.ctx[i].size() == kList[i].size) out(p.number, p.ctx[i].data(), p.ctx[i].size());
    }
}
#if defined(__WIIU__)
bool players_sim_hash_later() { return (room_cuts() & 8) != 0; }
void players_sim_hash_begin(uint32_t tick) {
    SimBytes& b = g_sim_bytes;
    rac1_wiiu_later_wait();  // (the one before it, whose hash nobody asked for)
    b.pieces.clear();
    b.loose.clear();
    b.parts.hash.clear();
    b.parts.logged_only.clear();
    b.size = 0;
    b.tick = tick;
    sim_parts(0, &b);
    if (b.bytes.size() < b.size) b.bytes.resize(b.size + 0x8000);
    rac1_wiiu_in_three([](void* with, int third) { static_cast<SimBytes*>(with)->copy(third); }, &b);
    b.begun = true;
    rac1_wiiu_later([](void* with) { static_cast<SimBytes*>(with)->make(); }, &b);
}
bool players_sim_hash_take(bool wait, uint32_t& tick, uint64_t& hash, std::vector<uint64_t>& parts) {
    SimBytes& b = g_sim_bytes;
    if (!b.begun || (!wait && !rac1_wiiu_later_done())) return false;
    rac1_wiiu_later_wait();
    b.begun = false;
    tick = b.tick;
    hash = b.total;
    parts = b.parts.hash;
    return true;
}
void players_sim_hash_drop() { g_sim_bytes.begun = false; }
#endif
uint64_t players_sim_hash(std::vector<uint64_t>* parts) {
    const Parts p = sim_parts(0);
    if (parts != nullptr) *parts = p.hash;
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < p.hash.size(); ++i)
        if (!p.logged_only[i]) h = (h ^ p.hash[i]) * 1099511628211ull;  // (the logged-only parts left out)
    return h;
}

std::vector<std::string> players_sim_part_names() { return sim_parts(0).names; }

// RAC1_MULTIHERO_PARTS_GROUPS=<n>: the parts line's moby records in n groups (default 32; `each`: one part a moby, the
// part's name its index + 1), multi-hero-n.md 14.9
uint32_t parts_groups() {
    static const uint32_t n = [] {
        const char* v = std::getenv("RAC1_MULTIHERO_PARTS_GROUPS");
        if (v == nullptr) return 32u;
        if (std::strcmp(v, "each") == 0) return 0xffffffffu;
        const int k = std::atoi(v);
        return k > 0 ? static_cast<uint32_t>(k) : 32u;
    }();
    return n;
}

void players_log_parts(const char* why, unsigned long long frame) {
    const Parts p = sim_parts(parts_groups());
#if defined(__WIIU__)
    // (the console's log is packets of at most 1024 bytes, and some are lost: lines that each fit one, all with the frame they are of. One line put
    // together from two frames' packets read as a difference that was not there)
    for (size_t i = 0; i < p.names.size();) {
        std::string line;
        for (; i < p.names.size() && line.size() < 760; ++i) {
            char part[96];
            std::snprintf(part, sizeof part, " %s=%016llx", p.names[i].c_str(), static_cast<unsigned long long>(p.hash[i]));
            line += part;
        }
        std::fprintf(stderr, "[multihero] parts (%s, frame %llu; mobys %06x..%06x spawned %06x pvars %06x, particles %06x high %d, mode %d, level %d):%s\n", why, frame,
                     lwu(OV(0x0015ffd8)), lwu(OV(0x0015ffe0)), lwu(OV(0x0015ffdc)), lwu(OV(0x0015ffe8)), lwu(OV(0x0016016c)), lw(OV(0x00160174)),
                     lw(OV(0x0015f5c4)), lw(0x0015ed84), line.c_str());
    }
#else
    std::fprintf(stderr, "[multihero] parts (%s, frame %llu; mobys %06x..%06x spawned %06x pvars %06x, particles %06x high %d, mode %d, level %d):",
                 why, frame, lwu(OV(0x0015ffd8)), lwu(OV(0x0015ffe0)), lwu(OV(0x0015ffdc)), lwu(OV(0x0015ffe8)),
                 lwu(OV(0x0016016c)), lw(OV(0x00160174)), lw(OV(0x0015f5c4)), lw(0x0015ed84));
    for (size_t i = 0; i < p.names.size(); ++i) std::fprintf(stderr, " %s=%016llx", p.names[i].c_str(), static_cast<unsigned long long>(p.hash[i]));
    std::fprintf(stderr, "\n");
#endif
}

namespace {
// The pause menus of a local split screen, one for each player (Daino, 13/12, as Deadlocked's; docs/multi-hero-n.md 21.4).
// The game has one menu: its state, its pages' widgets, its mobys and the textures' buffers are one set of bytes. Here the EE
// memory as it was when the first Start opened the menu, before the menu's own start, is kept (`base`), and each open menu
// is what it changed of it: a layer of pages. One menu, the first, is in memory as the game has it (so one player's pause
// is the game's own, to the byte); the others' are put in place for their update and their drawing, then out again. Live in
// every menu, never a layer's (`live`): the players' contexts (each in its own slot), the heroes' moby records, the sounds,
// the frame counter, what a save keeps, the settings. So a menu that closes while another is open is dropped: what its
// player chose is already in his context, and the last one closes as the game's does. Never over the network
constexpr void (*kMenuStates[7])(std::any*, const std::any*) = {advanced_menu_state, controls_menu_state, graphics_menu_state,
                                                                mods_menu_state, mp_menu_state, level_slots_menu_state,
                                                                options_ui_menu_state};
struct MenuLayer {
    int player = 1;
    std::vector<uint32_t> pages;       // (sorted)
    std::vector<uint8_t> data, spr;    // (the pages' bytes while out)
    std::any host[std::size(kMenuStates)];                  // (what our own pages keep of it outside the EE's memory: kMenuStates)
    bool fresh = true;                 // (not drawn since its update)
    uint32_t packet[sizeof kPacketWords / sizeof kPacketWords[0]] = {};  // (the packet's words after its update)
};
struct Menus {
    bool on = false;                   // a base is kept: a menu is open
    std::vector<uint8_t> base, spr;
    std::vector<std::pair<uint32_t, uint32_t>> live;  // (from, to; sorted, joined)
    MenuLayer first;                   // the one in memory
    std::vector<MenuLayer> others;
    bool tracked = false;              // `first.pages` complete but for what the journal has
    bool unsure = false;               // a screen ran that writes memory from the host (the card's): compare, do not trust it
    uint64_t barriers = 0;
    bool down[kMaxPlayers + 1] = {};   // (Start, at the last frame)
    std::vector<uint32_t> retired;     // the world's mobys the menus already closed took out of play (menus_retired_note)
    unsigned long long scans = 0, steps = 0;
} g_menus;
bool menus_local() {
    if (players_local_count() < 2) return false;
    for (const Player& p : g.ex)
        if (p.source == Source::kNet) return false;
    static const bool off = [] {
        const char* e = std::getenv("RAC1_MULTIHERO_MENUS");  // (testing: one, the one menu of before in every view)
        return e != nullptr && std::strcmp(e, "one") == 0;
    }();
    return !off;
}
void menus_live_ranges() {
    auto& l = g_menus.live;
    l.clear();
    auto add = [&](uint32_t a, uint32_t n) {
        if (a != 0 && n != 0) l.emplace_back(a, a + n);
    };
    for (size_t i = 0; i < kCount; ++i) add(g.at[i], kList[i].size);
    add(lwu(OV(0x0015ffd8)), kMobySize);
    for (const Player& p : g.ex) add(p.moby, kMobySize);
    // (the item classes' two buffers, each player its own: a menu loads the weapon it shows and leaves the hero's there)
    const size_t bi = range_of(kItemBuffers);
    if (g.at[bi] != 0) add(lwu(g.at[bi]), 2 * kItemBufferSize);
    for (const Player& p : g.ex) {
        uint32_t own = 0;
        if (p.ctx[bi].size() == 4) std::memcpy(&own, p.ctx[bi].data(), 4);
        add(own, 2 * kItemBufferSize);
    }
    add(0x0013e550u, 0xd90);           // the sounds
    add(OV(0x0015f3f8), 4);            // the frame counter
    add(0x0015ee24u, 4);               // the time played
    add(0x0015ed40u, 0x18);            // the clocks
    add(0x001516d0u, 0x90);            // the streams and their disc read (music_streams.cpp): one drive, one music
    add(0x0015ebc0u, 0x180);           // 989snd's queue to the IOP, with the SIF's words
    add(0x00133000u, 0x4b20);
    add(0x0012f4d8u, 4);
    add(0x000f0000u, 0x200);           // the enhancements' settings (advanced.cpp SETTINGS)
    for (const save_items::Item& it : save_items::items(save_items::List::Game)) add(it.addr, it.size);
    std::sort(l.begin(), l.end());
    size_t n = 0;
    for (size_t i = 1; i < l.size(); ++i) {
        if (l[i].first <= l[n].second) l[n].second = std::max(l[n].second, l[i].second);
        else l[++n] = l[i];
    }
    if (!l.empty()) l.resize(n + 1);
}
// f(offset, size) for each stretch of `page` that is not live
template <class F>
void menus_stretches(uint32_t page, const F& f) {
    const uint32_t lo = page * 4096, hi = lo + 4096;
    uint32_t at = lo;
    auto it = std::upper_bound(g_menus.live.begin(), g_menus.live.end(), std::make_pair(lo, 0u),
                               [](const auto& a, const auto& b) { return a.first < b.second; });
    for (; it != g_menus.live.end() && it->first < hi; ++it) {
        if (it->first > at) f(at - lo, it->first - at);
        at = std::max(at, it->second);
    }
    if (at < hi) f(at - lo, hi - at);
}
void menus_pages_add(MenuLayer& m, const std::vector<uint32_t>& pages) {
    const uint32_t end = static_cast<uint32_t>(g_menus.base.size() / 4096);
    m.pages.push_back(OV(0x00197300) / 4096);  // (the class table's pages and its second words': written too as a player is put
    m.pages.push_back(OV(0x0019a280) / 4096);  // in place, item_class_in_place, outside what the journal follows)
    m.pages.push_back(OV(0x00197300) / 4096 - 1);
    m.pages.push_back(OV(0x00197300) / 4096 + 1);
    for (uint32_t p : pages)
        if (p < end) m.pages.push_back(p);
    std::sort(m.pages.begin(), m.pages.end());
    m.pages.erase(std::unique(m.pages.begin(), m.pages.end()), m.pages.end());
}
// every page that is not the base's, found by comparing (at a second menu's opening, and where the journal could not tell)
void menus_scan(MenuLayer& m) {
    std::vector<uint32_t> found;
    const uint8_t* now = ram();
    for (size_t p = 0; p < g_menus.base.size() / 4096; ++p)
        if (std::memcmp(now + p * 4096, g_menus.base.data() + p * 4096, 4096) != 0) found.push_back(static_cast<uint32_t>(p));
    menus_pages_add(m, found);
    ++g_menus.scans;
}
void menus_track() {
    g_menus.barriers = ee_frame_journal_barriers();
    ee_frame_journal_start();
    g_menus.tracked = ee_frame_journal_on();
}
// what was written since menus_track, into the menu's pages
void menus_tracked_into(MenuLayer& m) {
    EeFrameRecord rec;
    const bool ok = g_menus.tracked && ee_frame_journal_cut(rec);
    if (g_menus.tracked) ee_frame_journal_stop();
    const bool whole = ok && !g_menus.unsure && rec.foreign == 0 && ee_frame_journal_barriers() == g_menus.barriers;
    g_menus.tracked = g_menus.unsure = false;
    if (ok) menus_pages_add(m, rec.pages);
    if (!whole) menus_scan(m);
    static const bool check = std::getenv("RAC1_MULTIHERO_MENUS_CHECK") != nullptr;  // (testing: the journal against the whole memory)
    if (check && whole) {
        MenuLayer all;
        menus_scan(all);
        for (uint32_t p : all.pages) {
            if (std::binary_search(m.pages.begin(), m.pages.end(), p)) continue;
            bool priv = false;
            menus_stretches(p, [&](uint32_t o, uint32_t n) {
                priv = priv || std::memcmp(ram() + p * 4096 + o, g_menus.base.data() + p * 4096 + o, n) != 0;
            });
            if (priv) std::fprintf(stderr, "[menus] check: game frame %llu: page %07x written unseen, in player %d's menu\n", g.game_frame, p * 4096, m.player);
        }
    }
}
void menus_player_set(int player) {  // whose menu is in memory, as the one menu's code says it
    g.menu_player = player == 1 ? 0 : player;
    g.vendor_player = player == 1 ? 0 : player;
    g.moment_scene = g.moment_live = false;
    g.menu_open = player != 1;
    g.menu_wait = 0;
}
// a menu out of memory: the base and the players' live bytes are left, player 1's context in place
void menus_out(MenuLayer& m, bool keep) {
    uint8_t* const mem = ee_get_ram_base();
    if (keep) m.data.resize(m.pages.size() * 4096);
    for (size_t i = 0; i < m.pages.size(); ++i) {
        const size_t at = static_cast<size_t>(m.pages[i]) * 4096;
        if (keep) std::memcpy(m.data.data() + i * 4096, mem + at, 4096);
        menus_stretches(m.pages[i], [&](uint32_t o, uint32_t n) { std::memcpy(mem + at + o, g_menus.base.data() + at + o, n); });
    }
    uint8_t* const spr = ee_get_scratchpad_base();
    if (keep) m.spr.assign(spr, spr + g_menus.spr.size());
    std::memcpy(spr, g_menus.spr.data(), g_menus.spr.size());
    for (size_t i = 0; i < std::size(kMenuStates); ++i) kMenuStates[i](keep ? &m.host[i] : nullptr, nullptr);
    upd_switch(1);
}
// a menu into memory, over the base
void menus_in(MenuLayer& m) {
    upd_switch(m.player);
    menus_player_set(m.player);
    uint8_t* const mem = ee_get_ram_base();
    if (m.data.size() == m.pages.size() * 4096)
        for (size_t i = 0; i < m.pages.size(); ++i) {
            const size_t at = static_cast<size_t>(m.pages[i]) * 4096;
            menus_stretches(m.pages[i], [&](uint32_t o, uint32_t n) { std::memcpy(mem + at + o, m.data.data() + i * 4096 + o, n); });
        }
    if (m.spr.size() == g_menus.spr.size()) std::memcpy(ee_get_scratchpad_base(), m.spr.data(), m.spr.size());
    for (size_t i = 0; i < std::size(kMenuStates); ++i) kMenuStates[i](nullptr, &m.host[i]);
}
void menus_frame_start() {  // (a frame's packet begun, as overlay_frame's start)
    sub_002a0858();
    sub_00201040();
    packet_call_151b60();
    packet_call_display();
}
MenuLayer* menus_other(int player) {
    for (MenuLayer& m : g_menus.others)
        if (m.player == player) return &m;
    return nullptr;
}
void menus_held_sound() {  // (a menu's close gives the world's sounds back: held again while another menu is open)
    snd_cmd_16(0x1d);
    sub_00265828(0);
    snd_flush();
}
// A weapon equipped in a menu closes the hero's slot: the moby it held is retired, in the world's array and its grid, both
// a layer's. A menu that closes while another is open is dropped, so what it retired is noted here (the menu in memory)
// and retired again once play is back (menus_retire): else the old weapon's moby lived on, with the new one's class
void menus_retired_note() {
    const auto word = [](uint32_t a) {
        uint32_t v;
        std::memcpy(&v, g_menus.base.data() + a, 4);
        return v;
    };
    const uint32_t end = word(OV(0x0015ffe0));
    for (uint32_t m = word(OV(0x0015ffd8)); m != 0 && m < end; m += kMobySize)
#if defined(__WIIU__)
        if (g_menus.base[ee_host_byte(m + 0x20)] < 0xfd && lbu(m + 0x20) >= 0xfd) g_menus.retired.push_back(m);  // (a raw image)
#else
        if (g_menus.base[m + 0x20] < 0xfd && lbu(m + 0x20) >= 0xfd) g_menus.retired.push_back(m);
#endif
}
void menus_retire() {
    for (uint32_t m : g_menus.retired)
        if (lbu(m + 0x20) < 0xfd) moby_retire(m);
    g_menus.retired.clear();
}
void menus_end() {
    if (g_menus.tracked) ee_frame_journal_stop();
    g_menus.retired.clear();
    g_menus.tracked = false;
    g_menus.others.clear();
    g_menus.first = {};
    g_menus.on = false;
}
// the bytes a menu changed that its close leaves changed (testing, RAC1_MULTIHERO_MENUS_CHECK: what is not live is lost)
void menus_left_log(const MenuLayer& m) {
    if (std::getenv("RAC1_MULTIHERO_MENUS_CHECK") == nullptr) return;
    uint32_t lo = 0, hi = 0;
    auto put = [&] {
        if (hi != 0) std::fprintf(stderr, "[menus] player %d's menu leaves %07x..%07x\n", m.player, lo, hi);
    };
    for (uint32_t p : m.pages)
        menus_stretches(p, [&](uint32_t o, uint32_t n) {
            for (uint32_t k = o; k < o + n; ++k) {
                const uint32_t at = p * 4096 + k;
                if (ram()[at] == g_menus.base[at]) continue;
                if (hi == 0 || at > hi + 64) put(), lo = at;
                hi = at + 1;
            }
        });
    put();
}
// each frame with a menu open, before the game's own: the Starts of the players with none, the others' updates
void menus_step(const uint8_t packet1[6]) {
    const int32_t mode = lw(OV(0x0015f5c4));
    bool pressed[kMaxPlayers + 1] = {};
    auto edge = [&](int n, const uint8_t* pk) {
        const bool d = (pk[0] & 0x08) == 0;
        pressed[n] = d && !g_menus.down[n];
        g_menus.down[n] = d;
    };
    edge(1, packet1);
    for (Player& p : g.ex) {
        if (g_menus.on && mode == 3) read_packet(p);
        edge(p.number, p.packet);
    }
    if (!menus_local() || ee_thread_suspended() || g_inside) return;
    if (mode == 0 || mode == 1 || mode == 2 || mode == 5 || mode == 6) {  // (the last menu closed, or it left the game)
        if (g_menus.on && mode == 0) menus_retire();
        if (g_menus.on) menus_end();
        return;
    }
    if (mode != 3) {  // (a screen of player 1's menu, the card's: the others wait)
        g_menus.unsure = true;
        return;
    }
    render_view_projection_undo();
    if (!g_menus.on) {  // (the first menu's first frame: before its start)
        if (g.upd_player != 1) return;
        g_menus.base.assign(ram(), ram() + ee_ram_size());
        const uint8_t* spr = ee_get_scratchpad_base();
        g_menus.spr.assign(spr, spr + 0x4000);
        menus_live_ranges();
        g_menus.first = {};
        g_menus.first.player = g.menu_player != 0 ? g.menu_player : 1;
        g_menus.others.clear();
        g_menus.on = true;
        return;
    }
    std::vector<int> opens;
    for (int n = 1; n <= kMaxPlayers; ++n) {
        if (!pressed[n] || n == g_menus.first.player || menus_other(n) != nullptr) continue;
        const Player* p = n == 1 ? nullptr : player(n);
        if (n != 1 && (p == nullptr || p->gone || !p->placed_now())) continue;
        opens.push_back(n);
    }
    if (opens.empty() && g_menus.others.empty()) return;
    if (g_menus.others.empty()) menus_scan(g_menus.first);  // (the first time: not followed until now)
    else menus_tracked_into(g_menus.first);
    menus_out(g_menus.first, true);
    for (int n : opens) {
        std::fprintf(stderr, "[multihero] game frame %llu: player %d's Start: that player's own pause menu, beside player %d's\n", g.game_frame, n,
                     g_menus.first.player);
        MenuLayer m;
        m.player = n;
        g_menus.others.push_back(std::move(m));
        if (n == 1) {  // (player 1's is the game's own: its screens, its leaving)
            std::swap(g_menus.first, g_menus.others.back());
            if (!race::participating(1) && lw(0x00141660) == 0x24) sw(0x00141660, 0);  // (as menu_open: the hoverboard)
        }
    }
    for (size_t i = 0; i < g_menus.others.size();) {
        MenuLayer& m = g_menus.others[i];
        Player* const p = player(m.player);
        bool over = p == nullptr || p->gone;
        if (!over) {
            menus_in(m);
            menus_track();
            if (m.pages.empty() && !race::participating(m.player) && lw(0x00141660) == 0x24) sw(0x00141660, 0);  // (as menu_open: the hoverboard)
            sw(OV(0x0015f5d8), 0);
            menus_frame_start();
            pad_read_packet(0x0013c940, p->packet, 6);
            g_menu_other_step = true;
            menu_update();
            g_menu_other_step = false;
            sw(OV(0x0015f5c8), lwu(OV(0x0015f5c8)) + 1);
            // (its commands to the IOP sent now, as sound_frame does at a frame's end: a disc read among them lands in the buffers
            // of the menu in memory)
            snd_release();
            for (int k = 0; k < 8 && snd_flush() != 0; ++k) {
            }
            snd_hold();
            over = lw(OV(0x0015f5c4)) != 3;
            for (size_t k = 0; k < sizeof kPacketWords / sizeof kPacketWords[0]; ++k) m.packet[k] = lwu(ovl_xlate_data(kPacketWords[k]));
            menus_tracked_into(m);
            m.fresh = true;
            if (over) menus_retired_note(), menus_left_log(m);
            menus_out(m, !over);
            ++g_menus.steps;
        }
        if (!over) {
            ++i;
            continue;
        }
        std::fprintf(stderr, "[multihero] game frame %llu: player %d's pause menu closed; player %d's still open\n", g.game_frame, m.player,
                     g_menus.first.player);
        g_menus.others.erase(g_menus.others.begin() + static_cast<std::ptrdiff_t>(i));
        menus_held_sound();
    }
    menus_in(g_menus.first);
    if (!g_menus.others.empty()) menus_track();
}
// after the frame's menu update (g_menu_updated_hook): the menu in memory closed with another open, the next one takes its
// place and the game stays paused; one that leaves the game (a level, a game loaded) ends them all
void menus_updated() {
    // (the last one closed: the world is drawn this same frame, the views' pictures too)
    if (g_menus.on && g_menus.others.empty() && lw(OV(0x0015f5c4)) == 0) menus_retire();
    if (!g_menus.on || g_menus.others.empty() || lw(OV(0x0015f5c4)) == 3 || lw(OV(0x0015f5c4)) == 4) return;
    constexpr OvConst<0x001b9cf0u> MS{};
    if (lw(OV(0x0015f5c4)) != 0 || lw(MS + 0xc) != 1 || lw(OV(0x0015f570)) != 0) {
        std::fprintf(stderr, "[multihero] game frame %llu: player %d's choice leaves the game: every menu closed\n", g.game_frame, g_menus.first.player);
        menus_end();
        return;
    }
    menus_tracked_into(g_menus.first);
    menus_retired_note();
    menus_left_log(g_menus.first);
    std::fprintf(stderr, "[multihero] game frame %llu: player %d's pause menu closed; player %d's still open\n", g.game_frame, g_menus.first.player,
                 g_menus.others.front().player);
    menus_out(g_menus.first, false);
    g_menus.first = std::move(g_menus.others.front());
    g_menus.others.erase(g_menus.others.begin());
    menus_in(g_menus.first);
    menus_held_sound();
    if (!g_menus.others.empty()) menus_track();
    sw(OV(0x0015f5d8), 0);
    menus_frame_start();  // (this frame's drawing is the menu's now in memory)
}
// what view v shows while a menu is open: 0 its picture alone, 1 the menu in memory, 2 its player's own (the hook below)
int menus_view_kind(int v) {
    if (!g_menus.on || !menus_local()) return 1;
    const int n = v - 1 < static_cast<int>(g.split_list.size()) ? g.split_list[static_cast<size_t>(v - 1)] : v;
    return n == g_menus.first.player ? 1 : menus_other(n) != nullptr ? 2 : 0;
}
// view v's own menu in place and drawn (its chain), for the host's picture; then out
bool menus_view(int v, bool begin) {
    const int n = v - 1 < static_cast<int>(g.split_list.size()) ? g.split_list[static_cast<size_t>(v - 1)] : v;
    MenuLayer* const m = menus_other(n);
    if (m == nullptr) return false;
    if (begin) {
        menus_tracked_into(g_menus.first);
        menus_out(g_menus.first, true);
        menus_in(*m);
        menus_track();
        for (size_t k = 0; k < sizeof kPacketWords / sizeof kPacketWords[0]; ++k) sw(ovl_xlate_data(kPacketWords[k]), m->packet[k]);
        menu_draw_mode3();
        return true;
    }
    if (m->fresh) {  // (what the first drawing of its frame leaves goes on, as the game's; another drawing's is dropped)
        m->fresh = false;
        menus_tracked_into(*m);
        menus_out(*m, true);
    } else {
        MenuLayer drawn;
        drawn.player = m->player;
        drawn.pages = m->pages;
        menus_tracked_into(drawn);
        menus_out(drawn, false);
    }
    menus_in(g_menus.first);
    menus_track();
    return true;
}
}  // namespace

// S4, the menus (docs/multi-hero-n.md 12.19). The game reads its pause menu's buttons from pad 1 only, and Start in play
// from pad 1 only: an extra player's Start did nothing. Now, in play (game mode 0), an extra player's Start (pressed in this
// packet, not in its last) is given to pad 1, and from then on pad 1 reads that player's packet: the game opens its pause
// menu and that player drives it, whatever player 1 presses meanwhile. Once the menu has been open and the game is back
// in play, pad 1 is player 1's again (if the menu does not open within 30 frames: given up). From the packets only (the
// network's records on every machine): the same everywhere. The Vendor (opened by a hero standing at it) is left (open)
void players_pads_presample() {
    for (int j = 0; j <= GLFW_JOYSTICK_LAST; ++j) {
        g_pads_taken.is[j] = glfwJoystickIsGamepad(j) == GLFW_TRUE;
        g_pads_taken.got[j] = g_pads_taken.is[j] && glfwGetGamepadState(j, &g_pads_taken.state[j]) == GLFW_TRUE;
        if (g_pads_taken.got[j]) rac1::dualsense::read_over(j, g_pads_taken.state[j]);
        const char* guid = glfwGetJoystickGUID(j);
        const char* name = g_pads_taken.is[j] ? glfwGetGamepadName(j) : nullptr;
        g_pads_taken.guid[j] = guid != nullptr ? guid : "";
        g_pads_taken.name[j] = name != nullptr ? name : "";
    }
}

void players_pad(uint8_t packet[6]) {
    // (an extra player's effects over the view: the game empties the list as it draws it, but what a drawing writes in these
    // ranges is dropped: emptied here, before the frame that fills it again)
    if (g.on == 1 && lw(OV(0x0015f5c4)) == 0)
        for (Player& p : g.ex)
            if (std::vector<uint8_t>& c = p.ctx[range_of(kCamEffects)]; c.size() == kCamEffectsSize) std::memset(c.data() + 0xc0, 0, 4);
    // (player 1's too, in place, with one drawing a machine (the network): cameras_keep puts every camera range back after the
    // drawing, so the drawing's emptying never stayed. The list filled up (3) with the frames' first effects and stayed so: the
    // modern aim's reticle left on the view after the aim, seen by the other machine when it drew player 1's view, and the
    // other effects (the lock-ons' rings) refused, playtest of 19.12. In every game mode, as the keeping is)
    if (g.on == 1 && g.one_drawing)
        if (const uint32_t at = g.at[range_of(kCamEffects)]; at != 0) sw(at + 0xc0, 0);
    if (g.on != 1) return;
    room_movie_step();  // (a room's movie: its end, its picture, 15.19)
    race::input(1, packet);
    duel::input(1, packet);
    room_movie_input(1, packet);
    std::memcpy(g.p1_packet, packet, 6);  // (F7: player 1's own, for its hero when another player's scene holds pad 1)
    vendor_end_check();
    devices_step();  // (G3b: a device chosen for a local player, before its packet is read)
    menus_step(packet);  // (a local split screen's pause menus)
    const int32_t mode = lw(OV(0x0015f5c4));
    movie_step(mode);  // (F7 part 5, 15.17: the last scene's player kept, the movie's owner decided: pad 1 its packet below)
    for (Player& p : g.ex)
        if (p.moby != 0) ++p.pad_frames;
    if (g.menu_player == 0 && mode == 0) {
        for (Player& p : g.ex) {
            const bool down = (p.packet[0] & 0x08) == 0;  // (Start, active low)
            const bool pressed = down && !p.start_down;
            p.start_down = down;
            if (pressed && !g.rm.on && p.moby != 0 && g.menu_player == 0) {
                g.menu_player = p.number;
                g.menu_wait = 30;
                g.menu_open = false;
                std::fprintf(stderr, "[multihero] game frame %llu: player %d's Start: the pause menu is that player's\n", g.game_frame, p.number);
            }
        }
    } else {
        for (Player& p : g.ex) p.start_down = (p.packet[0] & 0x08) == 0;
    }
    if (g.menu_player == 0) return;
    Player* const mp = player(g.menu_player);
    if (mp == nullptr || mp->gone) {  // (its machine left with the menu open: player 1's pad drives it again, G4b)
        if (mp != nullptr)
            std::fprintf(stderr, "[multihero] game frame %llu: player %d left with its menu open: pad 1 is player 1's again\n",
                         g.game_frame, g.menu_player);
        g.menu_player = 0;
        return;
    }
    if (mode != 0) {
        if (!g.menu_open) g.menu_frames = 0;
        if (!g.menu_open && mode == 3) menu_context_in(*mp);
        g.menu_open = true;
        ++g.menu_frames;
        read_packet(*mp);  // (out of play the extra heroes' frames do not run, nor their packets' reading: the menu's own, 12.20)
        // (G4b: an extra player's pause left open locks everyone out: after 5 s player 1's Start takes the menu over, pad
        // 1 player 1's again, so the host can close it. From the packets only: the same on every machine)
        const bool p1_start = (packet[0] & 0x08) == 0;
        const bool p1_pressed = p1_start && !g.p1_start_was;
        g.p1_start_was = p1_start;
        if (mode == 3 && p1_pressed && g.menu_frames > 300 && !g_menus.on) {
            std::fprintf(stderr, "[multihero] game frame %llu: player 1 takes over player %d's pause menu (open %d frames)\n", g.game_frame,
                         g.menu_player, g.menu_frames);
            g.menu_player = 0;
            return;  // (this frame's pad 1 player 1's own: its Start closes the menu as the game's own Start does)
        }
    } else {
        g.p1_start_was = (packet[0] & 0x08) == 0;
    }
    if (mode == 0 && (g.menu_open || --g.menu_wait < 0)) {  // (back in play, or never opened)
        std::fprintf(stderr, "[multihero] game frame %llu: player %d's menu %s: pad 1 is player 1's again\n", g.game_frame, g.menu_player,
                     g.menu_open ? "closed" : "did not open");
        g.menu_player = 0;
        return;
    }
    std::memcpy(packet, mp->packet, 6);
}

namespace {
std::vector<uint8_t> g_own_part;  // (U5: the save chosen on the Multiplayer page; empty: the bytes in place)

// a slot's save as this machine keeps it (the save system's form): false with `why` when none can be read
bool slot_save(int slot, save_r1s::Save& out, std::string& why) {
    namespace fs = std::filesystem;
    if (save_system::format() == save_system::Format::R1s) {
        const save_r1s::Result r = save_r1s::read_file(save_system::slot_path(save_system::saves_dir(), slot), out);
        if (!r) why = r.why;
        return static_cast<bool>(r);
    }
    // (the card form: <card>/<the game's directory>/save<N>.bin; the directory named for the disc, e.g. BASCUS-97199RATCHET)
    std::error_code ec;
    const fs::path card = mc_default_card_dir();
    for (const fs::directory_entry& d : fs::directory_iterator(card, ec)) {
        std::string serial;
        uint8_t region = 0;
        if (!d.is_directory(ec) || !save_system::game_dir_disc(d.path().filename().string(), serial, region)) continue;
        const fs::path f = d.path() / ("save" + std::to_string(slot) + ".bin");
        std::vector<uint8_t> bytes;
        if (!file_read(f.string(), bytes)) continue;
        const save_r1s::Result r = save_r1s::decode_bin(bytes, out, f.string());
        if (r) return true;
        why = r.why;
        return false;
    }
    why = "slot " + std::to_string(slot) + ": no save in " + card.string();
    return false;
}
}  // namespace

std::vector<uint8_t> players_own_part() { return g_own_part.empty() ? part_of_own() : g_own_part; }

void players_set_own_part(const std::vector<uint8_t>& part) { g_own_part = part; }

std::vector<uint8_t> players_own_part_joining(bool stay) {
    auto part = players_own_part();
    if (stay && lw(OV(0x0015f5c4)) == 0 && normal_hero(1)) part_place_add(part, lw(0x0015ed84), current_pose());
    return part;
}

void players_go_alone(int keep) {
    if (g.on != 1) return;
    // (not in a level exit: its cards and loading screen run over many host frames, the session's end comes between two of
    // them, and the swap and the retirements under the exit's own drawing crashed the machine that left, four players on the
    // 23/12: the leaver's ship_sequence_draw on a bad pointer. Done at the next level's first play frame)
    if (level_exit_busy()) {
        if (g_alone_pending < 0)
            std::fprintf(stderr, "[multihero] game frame %llu: alone again after the level exit (player %d kept)\n", g.game_frame, keep);
        g_alone_pending = keep;
        return;
    }
    g_alone_pending = -1;
    if (g.upd_player != 1) upd_switch(1);
    race::close();
    duel::close();
    race::attach(false);
    if (keep != 1) leave_activity(1);
    for (const Player& p : g.ex)
        if (p.number != keep && p.moby) leave_activity(p.number);
    g.activities.clear();
    if (Player* p = keep >= 2 ? player(keep) : nullptr; p != nullptr && p->moby != 0 && !p->gone) {
        // (its context in place for good: the old player 1's is then in p's slots, its moby record in p's moby, and the
        // hero block names p's item copies; the originals, now the old player 1's, are what is retired below)
        swap_player(*p);
        for (auto& c : p->copies) std::swap(c.first, c.second);
        const uint32_t m0 = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));
        for (uint32_t a = m0; a < end; a += kMobySize)
            if (is_jet(a) && (jet_owner(a) == 1 || jet_owner(a) == keep)) jet_own(a, jet_owner(a) == 1 ? keep : 1);
        std::fprintf(stderr, "[multihero] game frame %llu: player %d takes player 1's place (alone again)\n", g.game_frame, keep);
    } else if (p != nullptr && !p->gone) {
        // (alone after a level exit, its hero not placed on the new level yet: no moby record to take, but what the player
        // brings and takes home (the player part's ranges: its inventory, bolts, health's most) and this machine's own
        // settings of it (the enhancements', the quick select's, its options) are its own, not player 1's, the host's.
        // Before, the leaver went on with the host's (0.9.0's known issue). The hero block, the camera and the rest are the
        // new level's, as player 1's start made them)
        vibration_context(p->number, items_shared());
        for (size_t i = 0; i < kCount; ++i)
            if (kList[i].part != 0 && g.at[i] != 0 && p->ctx[i].size() == kList[i].size) exchange(g.at[i], p->ctx[i]);
        advanced_hero_swap(p->number);
        quick_rings_hero_swap(p->number);
        options_swap(*p);
        item_class_in_place();
        std::fprintf(stderr, "[multihero] game frame %llu: player %d's own part and settings in place (alone again after a level exit)\n",
                     g.game_frame, keep);
    }
    for (Player& p : g.ex)
        if (p.moby != 0 && !p.gone) retire(p);
    // Carry only the keeper's pose into the stock checkpoint. The shared
    // world (objects, story, inventory) stays at its current progress.
    if (keep >= 1 && keep <= kMaxPlayers && g.activity_level == lvd::registry_loads()) {
        const auto& cp = g.trails[keep-1].checkpoint;
        const auto c = OV(0x1bb230);
        if (cp && lw(c) && safe_floor(*cp)) {
            write_pose(c+16, *cp);
            sw(c+0x44, 0);
            sw(c+0x48, hero_view().moby);
        }
    }
    g.ex.clear();
    g.on = 0;
    vibration_context(0, false);
    g.view = 1;
    g.hud_player = 1;
    g.hud_own = false;
    g.net_me = 0;
    g.menu_player = 0;
    g.split_list.clear();
    g.one_drawing = false;
    g.isolate = false;
    g.apart = false;
    g_extra_heroes_hook = nullptr;
    g_scene_world_hook = nullptr;
    g_primary_down = nullptr;
    g_player_checkpoint = nullptr;
    g_player_contacts = nullptr;
    g_vendor_own_hook = nullptr;
    g_player_bodies_hook = nullptr;
    g_vendor_asked = 0;
    g_scene_busy = false;
    g_scene_heroes_hook = nullptr;
    g_movie_heroes_hook = nullptr;
    movie_room_off();
    g_movie_play_hook = nullptr;
    room_movie_end("the room ended");
    g_hud_draw_hook = nullptr;
    g_menu_leave_hook = nullptr;
    g_menu_guest_hook = nullptr;
    g_menu_updated_hook = nullptr;
    g_split_menu_kind_hook = nullptr;
    g_split_menu_layer_hook = nullptr;
    menus_end();
    g_sound_listeners_hook = nullptr;
    g_item_class_hook = nullptr;
    ee_host_area_classes(false);
    g_after_display_hook = nullptr;
    g_moby_update_hook = nullptr;
    g_jet_spawn_hook = nullptr;
    g_draw_callback_hook = nullptr;
    g_visibomb_zones = nullptr;
    g_visibomb_noise = nullptr;
    g.trails = {};
    g.outside_zone.fill(0);
    g_transfer_actor = nullptr;
    g_ship_draw_hook = nullptr;
    g_vehicle_fade_hook = nullptr;
    g_hero_lost_hook = nullptr;
    if (g_frame_stage_hook == stage_hook) g_frame_stage_hook = g.next_hook;
    g_view_swap_hook = nullptr;
    g_picture_hook = nullptr;
    g_sound_queries_hook = nullptr;
    g_frame_draw_at_once = false;
    std::fprintf(stderr, "[multihero] game frame %llu: off, this machine plays alone\n", g.game_frame);
}

void players_local_end() {
    if (players_local_count() < 2) return;
    for (Player& p : g.ex) {  // (on the title: their mobys went with the level)
        p.moby = 0;
        p.copies.clear();
    }
    players_go_alone(1);
    rac1::g_split_views = 0;
    rac1::g_split_view_hook = nullptr;
    players_synced_rules(false, "the local session ended");
}

// /respawn (chat_commands.h): player `number`'s hero lost as the death's end loses it, at a frame boundary, at the same tick on every
// machine. One hero in play: the original's flag (the restart at the checkpoint, overlay_frame_end). Several: asked of extra_heroes, which
// flags it in the frame before deaths_check, so the existing rules put it back beside a living hero (or restart if none lives)
void players_respawn(int number) {
    if (number < 1 || number > kMaxPlayers) return;
    bool extras = false;
    for (const Player& p : g.ex) extras = extras || (p.moby != 0 && !p.gone);
    if (!extras) {
        if (number == 1 && lbu(kHero + 0x20b1) == 0) sb(kHero + 0x20b1, 1);
        return;
    }
    g.respawn_want |= 1u << (number - 1);
}

void players_run_as(int number, const std::function<void()>& f) {
    Player* p = number == g.upd_player ? nullptr : player(number == 1 ? g.upd_player : number);
    if (p == nullptr || p->ctx[1].size() != kHeroSize || p->moby == 0) {
        if (number == g.upd_player) f();  // (in place already; a player without a context: nothing)
        return;
    }
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    const int hero_in = g.hero_in;
#endif
    swap_player(*p);
    f();
    swap_player(*p);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    hero_put(hero_in);  // (as player_contacts)
#endif
}

bool players_placed(int number) {
    if (number == 1) return true;
    const Player* p = player(number);
    return p != nullptr && p->moby != 0 && !p->gone && p->ctx[1].size() == kHeroSize;
}

bool players_private_menu_allowed(int number, int mode) {
    if (mode == 0) return true;
    return mode == 2 && g.scene_play && !scene_focus().watches(rac::net::coop_player_id(number));
}

#if defined(__WIIU__)
bool players_context_ready(int number) {
    if (number == g.upd_player) return true;
    const Player* p = player(number == 1 ? g.upd_player : number);
    return p != nullptr && p->moby != 0;
}
#endif
void players_context_copy(int number) {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    whole_settle();
#else
    parts_settle();
#endif
    const Player* p = number == g.upd_player ? nullptr : player(number == 1 ? g.upd_player : number);
    if (p == nullptr || p->moby == 0) return;
    for (size_t i = 0; i < kCount; ++i)
        if (g.at[i] != 0 && !p->ctx[i].empty())
#if defined(__WIIU__)
            for (size_t k = 0; k < p->ctx[i].size(); ++k) sb(g.at[i] + static_cast<uint32_t>(k), p->ctx[i][ee_host_byte(static_cast<uint32_t>(k))]);
#else
            for (size_t k = 0; k < p->ctx[i].size(); ++k) sb(g.at[i] + static_cast<uint32_t>(k), p->ctx[i][k]);
#endif
    for (uint32_t k = 0; k < kMobySize; k += 4) sw(lwu(OV(0x0015ffd8)) + k, lwu(p->moby + k));
    item_class_in_place();
#if defined(__WIIU__)
}

void players_context_zones(int number, const std::function<void(uint32_t at, uint32_t size)>& f) {
    const bool in_place = number == g.upd_player;
    for (size_t i = 0; i < kCount; ++i)
        if (!in_place && g.at[i] != 0) f(g.at[i], kList[i].size);
        else if (in_place && !kList[i].overlay) f(kList[i].lo, kList[i].size);
    if (in_place) return;
    f(lwu(OV(0x0015ffd8)), kMobySize);
    f(OV(0x00197300), 0x400);  // (item_class_in_place's two tables)
    f(OV(0x0019a280), 0x400);
#endif
}

uint32_t players_word(int number, uint32_t at) {
    for (size_t i = 0; g_player_parts_away != 0 && i < kCount; ++i)
        if (part_of(kList[i]) != 0 && g.at[i] != 0 && at + 4 > g.at[i] && at < g.at[i] + kList[i].size) parts_settle();
    const Player* const p = number == g.upd_player ? nullptr : player(number == 1 ? g.upd_player : number);
#if defined(__WIIU__)
    if (g.hero_in != g.upd_player && at - kHero <= kHeroSize - 4) {
        uint32_t v;
        std::memcpy(&v, (p != nullptr ? slot_hero(*p) : hero_bytes(g.upd_player)) + (at - kHero), 4);
        return v;
    }
#endif
    for (size_t i = 0; p != nullptr && i < kCount; ++i) {
        if (g.at[i] == 0 || at < g.at[i] || at + 4 > g.at[i] + p->ctx[i].size()) continue;
        uint32_t v;
        std::memcpy(&v, p->ctx[i].data() + (at - g.at[i]), 4);
        return v;
    }
    return lwu(at);
}

bool players_hero_at_vendor(int number) {
    if (number < 1 || !players_placed(number)) return false;
    const auto word = [&](uint32_t o) { return players_word(number, kHero + o); };
    const auto real = [&](uint32_t o) { return std::bit_cast<float>(word(o)); };
    const Vec4 pos{real(offsetof(Hero, pos)), real(offsetof(Hero, pos) + 4), real(offsetof(Hero, pos) + 8), 1.0f};
    const float yaw = real(offsetof(Hero, rot) + 8);
    const uint32_t form = word(offsetof(Hero, form) & ~3u) >> (offsetof(Hero, form) & 3) * 8 & (sizeof(Hero::form) == 1 ? 0xffu : ~0u);
    const uint32_t m0 = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));
    if (m0 == 0) return false;
    for (uint32_t m = m0; m < end; m += kMobySize)
        if (lh(m + 0xa6) == 0xb && lbu(m + 0x20) == 2 &&
            (vendor_reach(m, pos, yaw, word(offsetof(Hero, substate)), word(offsetof(Hero, state)), form) & kVendorOpen) != 0)
            return true;
    return false;
}

namespace {
// The world's Vendor screens (game mode 5) stop everybody and show on every machine: over the network they open for nobody,
// and the machine of the player that asked opens its own page (mp_page.cpp). The same answer on every machine of the play
bool vendor_own(bool pda) {
    if (g.on != 1 || g.net_me == 0 || !g_net_session || !session_fix(SessionFix::kOwnVendor)) return false;
    const int who = g_frame_player != 0 ? g_frame_player : g.upd_player;
    if (who == g.net_me) g_vendor_asked = pda ? 2 : 1;
    std::printf("[vendor] game frame %llu: player %d's own%s, the world goes on\n", g.game_frame, who, pda ? " (PDA)" : "");
    std::fflush(stdout);
    return true;
}
}  // namespace
int players_vendor_asked() { return std::exchange(g_vendor_asked, 0); }

int players_boarder() { return g.on == 1 && lw(OV(0x0015f630)) != 0 ? (g.boarder != 0 ? g.boarder : 1) : 0; }

int players_menu_player() { return g.menu_player != 0 ? g.menu_player : 1; }

bool players_part_of_slot(int slot, std::vector<uint8_t>& out, std::string& why) {
    if (slot < 0 || slot >= save_system::kSlots) {
        why = "no such slot";
        return false;
    }
    save_r1s::Save s;
    if (!slot_save(slot, s, why)) return false;
    const std::vector<save_items::Item> items = save_items::items(save_items::List::Game);
    int found = 0, sections = 0;
    auto hex32 = [](uint32_t v) {
        char t[12];
        std::snprintf(t, sizeof t, "%x", v);
        return std::string(t);
    };
    std::string values;   // (the bolts and the health's most taken)
    std::string skipped;  // (run u5d on 038e4d0: "4 of its sections"; which ones and why, each named)
    out = part_make([&](size_t i) {
        const uint32_t lo = kList[i].lo, n = kList[i].size;
        ++sections;
        std::vector<uint8_t> b(n);
        for (uint32_t k = 0; k < n; ++k) b[k] = lbu(lo + k);  // (the bytes in place, unless the save has the section)
        // (a section may span several of the save's items: inventory 1 is the ammo 0x13d428, the owned flags 0x13d4c0
        // and the "given once" flags 0x13d4e8, each its own record; run u5d on d76574d: inventories 1 and 2 were kept
        // from the bytes in place because no one item held them. Each item's overlap is taken from its record)
        uint32_t from_save = 0;
        std::string lacks;
        for (const save_items::Item& it : items) {
            const uint32_t a0 = std::max(lo, it.addr), a1 = std::min(lo + n, it.addr + it.size);
            if (a0 >= a1) continue;
            const save_r1s::Record* rec = nullptr;
            for (const save_r1s::Record& r : s.career)
                if (r.id == it.id) {
                    rec = &r;
                    break;
                }
            if (rec == nullptr || rec->bytes.size() < a1 - it.addr) {
                lacks += " item " + std::to_string(it.id) + (rec == nullptr ? " (no record)" : " (record short)");
                continue;
            }
            std::memcpy(b.data() + (a0 - lo), rec->bytes.data() + (a0 - it.addr), a1 - a0);
            from_save += a1 - a0;
        }
        std::string miss;
        if (from_save == n || (from_save != 0 && lacks.empty())) ++found;  // (the rest in no item: no save holds it)
        if (from_save != n)
            miss = std::to_string(from_save) + " of 0x" + hex32(lo) + "+" + std::to_string(n) + " bytes from the save" +
                   (lacks.empty() ? std::string(" (the rest in no item of the game's save list)") : ";" + lacks);
        if (!miss.empty()) skipped += std::string("; ") + kList[i].what + ": " + miss + " (the bytes in place kept for the rest)";
        if (kList[i].part == 5 || kList[i].part == 6) {  // (the bolts and the health's most, as the part carries them)
            const auto v = get_le<int32_t>(b.data());
            values += std::string(kList[i].part == 5 ? " bolts " : " health most ") + std::to_string(v);
        }
        return b;
    });
    std::fprintf(stderr, "[multihero] slot %d's player part: %d of its %d sections from the save (game list: %zu items;%s)%s\n", slot,
                 found, sections, items.size(), values.c_str(), skipped.c_str());
    if (found == 0) {
        why = "slot " + std::to_string(slot) + ": the save has none of the player part's records";
        return false;
    }
    return true;
}

bool players_part_valid(const std::vector<uint8_t>& part) {
    return part_read(part, [](size_t, const uint8_t*) {}, true);
}
void players_set_part(int player, const std::vector<uint8_t>& part) {
    if (player < 2 || player > kMaxPlayers) return;
    players_up_to(player);
    player_of(player)->part_in = part;
    int32_t bolts = -1, most = -1;  // (what it carries: u5d's check that a save's part is the one given)
    part_read(part, [&](size_t i, const uint8_t* b) {
        if (kList[i].part == 5) bolts = get_le<int32_t>(b);
        if (kList[i].part == 6) most = get_le<int32_t>(b);
    });
    std::fprintf(stderr, "[multihero] player %d will start from its machine's own part (%zu bytes; bolts %d, health most %d)\n", player,
                 part.size(), bolts, most);
}

// drop-in (docs/multi-hero-n.md 14): what of the extra players the simulation reads and EE memory does not hold, as it is
// between two game frames, for a machine joining at that frame. The level loads a player was placed at are this
// machine's count: sent as "placed on the current level or not"
namespace {
void put_u64(std::vector<uint8_t>& b, uint64_t v) { append_le(b, v); }
void put_bytes(std::vector<uint8_t>& b, const std::vector<uint8_t>& v) {
    put_u64(b, v.size());
    b.insert(b.end(), v.begin(), v.end());
}
struct Take {
    const std::vector<uint8_t>& b;
    size_t at = 0;
    bool ok = true;
    uint64_t u64() {
        if (at + 8 > b.size()) return ok = false, 0;
        const auto v = get_le<uint64_t>(b.data() + at);
        at += 8;
        return v;
    }
    std::vector<uint8_t> bytes() {
        const uint64_t n = u64();
        if (!ok || n > b.size() - at) return ok = false, std::vector<uint8_t>{};
        std::vector<uint8_t> v(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
        return v;
    }
};
// v8 added profiles, v9 vehicle and teleporter owners, v10 missile timers, v11 Orxon pad cameras.
constexpr uint64_t kNetStateVersion = 14; // v12 personal checkpoints and safe ground, v13 races, v14 Shared's ammo bases
// (the same with a duel's state after the race's: written only while there is one, so that without it 0.9.2 reads the state)
constexpr uint64_t kNetStateDuel = 15;
bool take_trails(Take& t, Trails& trails) {
    auto read = [&](SpawnPose& p) {
        for (auto& f : p) {
            auto v = t.u64();
            if (v > UINT32_MAX) return false;
            f = u2f(uint32_t(v));
        }
        return t.ok && sane_pose(p);
    };
    for (auto& a : trails) {
        const auto cp = t.u64(), count = t.u64(), stable = t.u64();
        if (cp > 1 || count > a.ground.size() || stable > kSettle) return false;
        a = {};
        a.stable = uint32_t(stable);
        a.count = size_t(count);
        if (cp && !read(a.checkpoint.emplace())) return false;
        for (size_t j = 0; j < count; ++j) if (!read(a.ground[j])) return false;
    }
    return t.ok;
}
}  // namespace

std::vector<uint8_t> players_net_state([[maybe_unused]] bool include_profiles) {
    std::vector<uint8_t> b;
    const uint64_t loads = lvd::registry_loads();
    put_u64(b, duel::on() ? kNetStateDuel : kNetStateVersion);
    for (int64_t v : {int64_t(g.menu_player), int64_t(g.menu_wait), int64_t(g.menu_open), int64_t(g.vendor_player),
                      int64_t(g.moment_scene) | (g.moment_live ? 2 : 0) | (g.movie_seen ? 4 : 0) | (int64_t(g.movie_owner) << 4) |
                          (int64_t(g.scene_last) << 8) | (int64_t(g.scene_now) << 12) | (int64_t(g.scene_age) << 16) |
                          (int64_t(g.movie_origin) << 32), int64_t(g.upd_player), int64_t(g_extra_view_centres)})
        put_u64(b, static_cast<uint64_t>(v));
    std::vector<uint8_t> centres(sizeof g_extra_view_centre);
    std::memcpy(centres.data(), g_extra_view_centre, centres.size());
    put_bytes(b, ee_words_wire_copy(centres));  // (floats: as EE words)
    put_u64(b, g.ex.size());
    for (const Player& p : g.ex) {
        put_u64(b, static_cast<uint64_t>(p.number));
        put_bytes(b, std::vector<uint8_t>(p.packet, p.packet + 6));
        for (size_t i = 0; i < kCount; ++i) put_bytes(b, ee_words_wire_copy(p.ctx[i]));
        put_bytes(b, p.part_in);
        std::vector<uint8_t> copies;
        for (const auto& c : p.copies) {
            append_le(copies, c.first);
            append_le(copies, c.second);
        }
        put_bytes(b, copies);
        for (uint64_t v : {uint64_t(p.inventory_kept), uint64_t(p.loads == loads), uint64_t(p.moby), uint64_t(p.scene_seen),
                           uint64_t(p.start_down), uint64_t(p.pad_frames), uint64_t(p.seen), uint64_t(p.gone), uint64_t(p.since_place),
                           uint64_t(p.placed)})
            put_u64(b, v);
    }
    // (the deaths' countdown: the frames since each went down, as the machines count their game frames apart)
    for (unsigned long long d : g.down_at) put_u64(b, d == 0 ? 0 : g.game_frame - d + 1);
    for (int64_t v : {int64_t(g.p1_flag), int64_t(g.all_down_told), int64_t(g.restart_pending), int64_t(g.p1_hold.on), int64_t(g.p1_hold.m0),
                      int64_t(g.boarder), int64_t(g.board_was), int64_t(g.p1_start_was), int64_t(g.menu_frames), int64_t(g.told_lost)})
        put_u64(b, static_cast<uint64_t>(v));
    put_bytes(b, ee_words_wire_copy(g.p1_hold.hero));
    put_bytes(b, ee_words_wire_copy(g.p1_hold.anim));
    put_bytes(b, ee_words_wire_copy(g.p1_hold.moby));
    // (4: the holds: a machine that joins or is resynced mid-hold makes the same choice for the holding moby)
    put_u64(b, g.holds.size());
    for (const State::Hold& h : g.holds) {
        put_u64(b, h.moby);
        put_u64(b, static_cast<uint64_t>(h.player));
        put_u64(b, h.since == 0 ? 0 : g.game_frame - h.since + 1);  // (the frames since, as the machines count their game frames apart)
    }
    for (unsigned i = 0; i < 4; ++i) {
        const auto* active = g.activities.current(static_cast<rac::PlayerId>(i));
        put_u64(b, active ? active->entity : 0);
    }
    for (auto outside : g.outside_zone) put_u64(b, outside);
    put_bytes(b, race::save());
    if (duel::on()) put_bytes(b, duel::save());
    for (const auto& a : g.trails) {
        put_u64(b, a.checkpoint.has_value());
        put_u64(b, a.count);
        put_u64(b, a.stable);
        if (a.checkpoint) for (auto v : *a.checkpoint) put_u64(b, f2u(v));
        for (size_t j = 0; j < a.count; ++j) for (auto v : a.ground[j]) put_u64(b, f2u(v));
    }
    put_bytes(b, ee_words_wire_copy(g.uid5_kept));
    // (5: the controls state, as it lies: the hero in place's statics are in the globals, every slot's in its slot, with another
    // player in place (g.upd_player above) player 1's in his slot; the receiver sets the same arrangement. Docs 13.3)
    std::vector<uint8_t> controls;
    advanced_heroes_state(controls);
    put_bytes(b, controls);
    controls.clear();
    quick_rings_heroes_state(controls);
    put_bytes(b, controls);
#ifdef RAC1_NET_LOBBY
    put_bytes(b, include_profiles ? profile::confirmed() : std::vector<uint8_t>{});
#endif
    // (6: a room's movie shown, 15.19: who joins mid-movie holds its object and its owner as the others do, and sees it from there)
    const State::RoomMovie& r = g.rm;
    for (uint64_t v : {uint64_t(r.on), uint64_t(r.owner), uint64_t(r.moby), uint64_t(r.sector), uint64_t(r.size), uint64_t(r.track),
                       uint64_t(int64_t(r.n)), uint64_t(r.frames), uint64_t(r.elapsed), uint64_t(r.start_was), uint64_t(r.skip),
                       uint64_t(r.shared), uint64_t(r.continuation)})
        put_u64(b, v);
    put_bytes(b, progress_map_state());  // (7: Shared mode's counters, alike on every machine of a room)
    // (8: Shared's ammo maximums, ammo_caps_update: the bases and the values set travel with the table they multiplied. A
    // newcomer that took the table it got as its base multiplied it again: player 2's HUD ammo maximum 160 on two machines and
    // 320 on two, four players on the 23/12, tick 2040)
    std::vector<uint8_t> caps;
    for (int i = 0; i < kInventoryItems; ++i) { append_le(caps, g_cap_base[i]); append_le(caps, g_cap_set[i]); }
    append_le(caps, static_cast<uint32_t>(g_cap_mult));
    put_bytes(b, caps);
    // (9: testing, the one-shot switches still armed (RAC1_MULTIHERO_SCENE_AT, _VENDOR_AT, _GOTO): a newcomer's own stayed armed
    // and fired on its machine alone at its own count, a rejoiner's scene on Kerwan, four players on the 23/12, tick 4740)
    std::vector<uint8_t> armed;
    append_le(armed, static_cast<uint32_t>(g.scene_at_id >= 0));
    append_le(armed, static_cast<uint32_t>(g.vendor_at_on));
    append_le(armed, static_cast<uint32_t>(g.goto_level >= 0));
    put_bytes(b, armed);
    return b;
}

// Walk the complete native snapshot before changing the live player list.
// In particular an invalid player index must never reach players_up_to.
bool players_validate_net_state(const std::vector<uint8_t>& b) {
    Take t{b};
    auto words = [&](size_t n) { while (n--) t.u64(); };
    const uint64_t version = t.u64();
    if (version != kNetStateVersion && version != kNetStateDuel) return false;
    words(7);
    if (t.bytes().size() != sizeof g_extra_view_centre) return false;
    const auto count = t.u64();
    if (count >= kMaxPlayers) return false;
    for (size_t i = 0; i < count; ++i) {
        if (t.u64() != i + 2 || t.bytes().size() != 6) return false;
        for (size_t k = 0; k < kCount; ++k) t.bytes();
        t.bytes();
        if (t.bytes().size() % 8) return false;
        words(10);
    }
    words(std::size(g.down_at) + 10);
    for (int i = 0; i < 3; ++i) t.bytes();
    const auto holds = t.u64();
    if (holds > 64) return false;
    words(3 * holds);
    for (unsigned i = 0; i < 4; ++i) {
        const auto m = t.u64();
        if (m && (i > count || m >= 0x02000000 || (m & 15))) return false;
    }
    for (int i = 0; i < kMaxPlayers; ++i) if (t.u64() > UINT32_MAX) return false;
    if (!race::read(t.bytes(), false) || (version == kNetStateDuel && !duel::read(t.bytes(), false))) return false;
    Trails trails;
    if (!take_trails(t, trails)) return false;
    for (int i = 0; i < 3; ++i) t.bytes();
#ifdef RAC1_NET_LOBBY
    const auto profiles = t.bytes();
    if (!profiles.empty()) {
        if (profiles.size() != 4 * online::kBytes) return false;
        online::Hero hero;
        for (int i = 0; i < 4; ++i)
            if (!profile::decode(profiles.data() + i * online::kBytes, hero)) return false;
    }
#endif
    words(13);
    t.bytes();
    if (t.bytes().size() != kInventoryItems * 4 + 4) return false;
    if (t.bytes().size() != 12) return false;
    return t.ok && t.at == b.size();
}

bool players_set_net_state(const std::vector<uint8_t>& b) {
    Take t{b};
    const uint64_t version = t.u64();
    if (version != kNetStateVersion && version != kNetStateDuel) return false;
    int64_t v[7];
    for (int64_t& x : v) x = static_cast<int64_t>(t.u64());
    std::vector<uint8_t> centres = t.bytes();
    ee_words_from_wire(centres.data(), centres.size());
    const uint64_t n = t.u64();
    if (!t.ok || centres.size() != sizeof g_extra_view_centre || n > kMaxPlayers) return false;
    g.menu_player = static_cast<int>(v[0]);
    g.menu_wait = static_cast<int>(v[1]);
    g.menu_open = v[2] != 0;
    g.vendor_player = static_cast<int>(v[3]);
    g.moment_scene = (v[4] & 1) != 0;
    g.moment_live = (v[4] & 2) != 0;  // (F7, 15.14: bit 1, older hosts send 0)
    // (F7 part 5, 15.17: the movie's owner and the last scene's player in the same word; an older host sends 0: no movie's owner)
    g.movie_seen = (v[4] & 4) != 0;
    g.movie_owner = static_cast<int>((v[4] >> 4) & 15);
    g.scene_last = static_cast<int>((v[4] >> 8) & 15);
    g.scene_now = static_cast<int>((v[4] >> 12) & 15);
    g.scene_age = static_cast<uint32_t>((v[4] >> 16) & 0xffff);
    g.movie_origin = static_cast<int>((v[4] >> 32) & 15);
    movie_audio_set();
    g.upd_player = static_cast<int>(v[5]);
    std::fill(std::begin(g.parts_in), std::end(g.parts_in), g.upd_player);
    g_player_parts_away = 0;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    g.hero_in = g.upd_player;
#endif
#if defined(__WIIU__)
    std::fill(std::begin(g_hero_lent), std::end(g_hero_lent), false);
    hero_point();
#endif
    g_extra_view_centres = static_cast<int>(v[6]);
    std::memcpy(g_extra_view_centre, centres.data(), centres.size());
    const uint64_t loads = lvd::registry_loads();
    // (the ranges' addresses on this level: a machine that places no player itself before the others' frames would swap
    // nothing, every extra player's frame then running on player 1's bytes; place() makes them on the host)
    translate();
    for (uint64_t k = 0; k < n && t.ok; ++k) {
        const int number = static_cast<int>(t.u64());
        players_up_to(number);
        Player* p = player(number);
        if (p == nullptr) return false;
        const std::vector<uint8_t> pk = t.bytes();
        if (pk.size() == 6) std::memcpy(p->packet, pk.data(), 6);
        for (size_t i = 0; i < kCount; ++i) {
            p->ctx[i] = t.bytes();
            if (g.at[i] == 0 && !shared_part(kList[i].part)) p->ctx[i].clear();  // (left out on this level here: empty, as part_into_ctx keeps it)
            ee_words_from_wire(p->ctx[i].data(), p->ctx[i].size());
        }
        p->part_in = t.bytes();
        const std::vector<uint8_t> copies = t.bytes();
        p->copies.clear();
        for (size_t at = 0; at + 8 <= copies.size(); at += 8) {
            p->copies.emplace_back(get_le<uint32_t>(copies.data() + at), get_le<uint32_t>(copies.data() + at + 4));
        }
        uint64_t f[10];
        for (uint64_t& x : f) x = t.u64();
        p->inventory_kept = f[0] != 0;
        p->loads = f[1] != 0 ? loads : loads - 1;
        p->moby = static_cast<uint32_t>(f[2]);
        p->scene_seen = f[3] != 0;
        p->start_down = f[4] != 0;
        p->pad_frames = f[5];
        p->seen = f[6] != 0;
        p->gone = f[7] != 0;
        p->since_place = f[8];
        p->placed = f[9];
    }
    for (unsigned long long& d : g.down_at) {
        const uint64_t since = t.u64();
        d = since == 0 ? 0 : g.game_frame + 1 > since ? g.game_frame + 1 - since : 1;
    }
    int64_t w[10];
    for (int64_t& x : w) x = static_cast<int64_t>(t.u64());
    g.p1_flag = static_cast<uint8_t>(w[0]);
    g.all_down_told = w[1] != 0;
    g.restart_pending = w[2] != 0;
    g.p1_hold.on = w[3] != 0;
    g.p1_hold.m0 = static_cast<uint32_t>(w[4]);
    g.boarder = static_cast<int>(w[5]);
    g.board_was = w[6] != 0;
    g.p1_start_was = w[7] != 0;
    g.menu_frames = static_cast<int>(w[8]);
    g.told_lost = static_cast<int>(w[9]);
    g.p1_hold.hero = t.bytes();
    g.p1_hold.anim = t.bytes();
    g.p1_hold.moby = t.bytes();
    for (std::vector<uint8_t>* v : {&g.p1_hold.hero, &g.p1_hold.anim, &g.p1_hold.moby}) ee_words_from_wire(v->data(), v->size());
    const uint64_t nh = t.u64();
    if (!t.ok || nh > 64) return false;
    g.holds.clear();
    for (uint64_t k = 0; k < nh && t.ok; ++k) {
        State::Hold h;
        h.moby = static_cast<uint32_t>(t.u64());
        h.player = static_cast<int>(t.u64());
        const uint64_t since = t.u64();
        h.since = since == 0 ? 0 : g.game_frame + 1 > since ? g.game_frame + 1 - since : 1;
        g.holds.push_back(h);
    }
    g.holds_loads = loads;
    g.activities.clear();
    g.activity_level = loads;
    for (unsigned i = 0; i < 4; ++i) {
        const auto entity = t.u64();
        if (!entity) continue;
        if (entity > UINT32_MAX || !is_moby(uint32_t(entity), lwu(OV(0x15ffd8)), lwu(OV(0x15ffe0)))) return false;
        const int cls = lh(uint32_t(entity) + 0xa6);
        if ((!fighter(cls) && !transporter(cls)) ||
            !g.activities.start(static_cast<rac::PlayerId>(i), uint32_t(entity),
                                fighter(cls) ? rac::Audience::owner : rac::Audience::everyone)) return false;
    }
    for (auto& outside : g.outside_zone) outside = uint32_t(t.u64());
    if (version != kNetStateDuel) duel::close();
    if (!race::read(t.bytes(), true) || (version == kNetStateDuel && !duel::read(t.bytes(), true)) || !take_trails(t, g.trails)) return false;
    g.uid5_kept = t.bytes();
    ee_words_from_wire(g.uid5_kept.data(), g.uid5_kept.size());
    const std::vector<uint8_t> adv = t.bytes(), rings = t.bytes();
#ifdef RAC1_NET_LOBBY
    const auto profiles = t.bytes();
#endif
    uint64_t rv[13];
    for (uint64_t& x : rv) x = t.u64();
    const std::vector<uint8_t> counters = t.bytes();
    if (!t.ok || !progress_map_set_state(counters)) return false;
    if (const std::vector<uint8_t> caps = t.bytes(); caps.size() == kInventoryItems * 4 + 4) {
        for (int i = 0; i < kInventoryItems; ++i) {
            get_le_into(g_cap_base[i], caps.data() + i * 4);
            get_le_into(g_cap_set[i], caps.data() + i * 4 + 2);
        }
        uint32_t m = 1;
        get_le_into(m, caps.data() + kInventoryItems * 4);
        g_cap_mult = static_cast<int>(m);
    }
    if (const std::vector<uint8_t> armed = t.bytes(); armed.size() == 12) {  // (testing: what fired at the host fires no more here)
        uint32_t w[3] = {};
        for (int i = 0; i < 3; ++i) get_le_into(w[i], armed.data() + i * 4);
        if (!w[0]) g.scene_at_id = -1;
        if (!w[1]) g.vendor_at_on = false;
        if (!w[2]) g.goto_level = -1;
    }
    room_movie_end("the host's state taken");
    if (rv[0] != 0) {  // (a room's movie in play at the host: held here as there, its picture and sound from where it is, 15.19)
        State::RoomMovie& r = g.rm;
        r.on = true;
        r.owner = static_cast<int>(rv[1]);
        r.moby = static_cast<uint32_t>(rv[2]);
        r.sector = static_cast<uint32_t>(rv[3]);
        r.size = static_cast<uint32_t>(rv[4]);
        r.track = static_cast<uint32_t>(rv[5]);
        r.n = static_cast<int32_t>(static_cast<int64_t>(rv[6]));
        r.frames = static_cast<uint32_t>(rv[7]);
        r.elapsed = static_cast<uint32_t>(rv[8]);
        r.start_was = rv[9] != 0;
        r.skip = rv[10] != 0;
        r.shared = rv[11] != 0;
        r.continuation = uint32_t(rv[12]);
        if (r.owner < 1 || r.owner > kMaxPlayers || rv[12] >= 0x02000000u) return false;
        g_scene_busy = true;
        g_moby_held = r.moby;
        r.open = movie_player_open(r.sector, r.size, static_cast<int32_t>(r.track));
        r.fps = r.open && movie_hw_fps() > 0.0 ? movie_hw_fps() : (lw(0x0015ed80) != 0 ? 25.0 : 30000.0 / 1001.0);
        r.audio_drop = static_cast<uint64_t>(r.elapsed) * 800;  // (its sound up to now let go as it is decoded: 800 samples a game frame)
        g_room_movie_on.store(true, std::memory_order_relaxed);
        g_room_movie_mine.store(room_movie_mine(), std::memory_order_relaxed);
        std::fprintf(stderr, "[multihero] joined mid-movie: player %d's movie %d shown in the room, %u of %u frames gone\n", r.owner, r.n,
                     r.elapsed, r.frames);
    }
    if (!advanced_heroes_set_state(adv.data(), adv.size()) || !quick_rings_heroes_set_state(rings.data(), rings.size())) {
        std::fprintf(stderr, "[multihero] the host's controls state is not one this build reads (%zu + %zu bytes): refused\n", adv.size(), rings.size());
        return false;
    }
#ifdef RAC1_NET_LOBBY
    if (!profiles.empty() && !profile::restore(profiles)) return false;
#endif
    std::fprintf(stderr, "[multihero] the extra players' state taken from the host (%zu bytes, %llu players)\n", b.size(),
                 static_cast<unsigned long long>(n));
    return true;
}

void players_region_ranges(bool on, bool playing) {
    if (on == g_region_ranges) return;
    g_region_ranges = on;
    if (!playing || g.ex.empty()) return;  // (place() translates)
    translate();
    for (Player& p : g.ex)
        for (size_t i = 0; i < kCount; ++i)
            if (g.at[i] == 0 && !shared_part(kList[i].part)) p.ctx[i].clear();  // (as players_set_net_state leaves them on a machine without it)
    // (which class is loaded, and in which of the two buffers, is one for all again: the buffers it speaks of are too. With each player's
    // own kept, one player's class was looked for in the other's buffers, where another one is)
    const size_t bi = range_of(kItemBuffers);
    if (g.at[range_of(kItemLoaded)] == 0 && g.at[bi] != 0)
        for (Player& p : g.ex)
            if (p.ctx[bi].size() == kList[bi].size) copy_in(g.at[bi], p.ctx[bi], kList[bi].size);
}

void players_net_rejoin(int number) {
    Player* p = player(number);
    if (p == nullptr) return;
    if (p->gone) {  // (a slot whose machine left, taken by a newcomer: a new player there, from its own part)
        p->gone = false;
        p->moby = 0;
        p->copies.clear();
        p->inventory_kept = false;
        p->loads = ~0ull;
        // (the gone player's bytes dropped: a freed slot is as a fresh one until place() makes its context; a late guest
        // into a freed slot hung in the drawing with them, multi-hero-n.md 14.4)
        for (std::vector<uint8_t>& c : p->ctx) c.clear();
        p->since_place = 0;
    }
    race::leave(number);
    duel::leave(number);
    g.trails[number-1] = {};
    holds_drop_player(number, "rejoined");
    p->seen = false;
    // (the ranges' addresses on this level, as the newcomer has them from the state it was given: without them the host's own drawing went on
    // writing the cameras' cells into the game until it placed the player, whose context is a copy of those bytes)
    translate();
    std::fprintf(stderr, "[multihero] game frame %llu: player %d joins the running game\n", g.game_frame, number);
}
#if defined(__WIIU__)
// orig: (none) -- enhancement (players.h). A step made up beside another is not drawn (RAC1_DRAW_LAST_STEP), but a few draw callbacks do a part of the
// game's work: the sparks of Batalia's banners and the Snagglebeast's scorch marks are made in them, and a ship fight's HUD picks the target the
// missiles take. A PC draws every step, so with another machine in the room every step is drawn here too (1/1/2027: console and PC parted on Batalia).
// Only on those callbacks' levels - Umbris, Batalia, Pokitaru, Gemlik, the fleet -: elsewhere a drawing leaves nothing in the game, and it is a third of
// a step with two Ratchets (a room's menu open, the world under it drawn for nothing: 50 steps a second for everybody)
constexpr uint32_t kDrawingWorks = 1u << 7 | 1u << 8 | 1u << 11 | 1u << 13 | 1u << 17;
bool players_draw_every_step() {
    if (g.on != 1 || (kDrawingWorks >> (lwu(0x0015ed84) & 31u) & 1u) == 0) return false;
    for (const Player& p : g.ex)
        if (!p.gone && p.seen && (g_net_session || !(p.placed_now() && p.loads == lvd::registry_loads()))) return true;
    return false;
}

// orig: (none) -- enhancement (players.h)
bool players_view_in_place() { return g_view_swapped; }
#endif

void players_set_part_file(const std::string& path) {
    players_up_to(2);
    g.ex.front().part_file = path;
}

void players_save_part() { part_save_all(); }

void players_part_apply(unsigned long long game_frame) {
    static int state = -1;  // -1 not read, 0 nothing to do, 1 waiting for play
    static std::string path;
    if (state < 0) {
        const char* v = std::getenv("RAC1_PLAYER_PART_APPLY");
        state = v != nullptr && *v != 0 ? 1 : 0;
        if (state) path = v;
    }
    if (state != 1 || lw(OV(0x0015f5c4)) != 0 || hero_view().health <= 0) return;  // (in play, the hero alive)
    state = 0;
    std::vector<uint8_t> part;
    if (!file_read(path, part)) {
        std::fprintf(stderr, "[player-part] cannot read %s\n", path.c_str());
        return;
    }
    size_t n = 0;
    const bool ok = part_read(part, [&n](size_t i, const uint8_t* b) {
        for (uint32_t k = 0; k < kList[i].size; ++k) sb(kList[i].lo + k, b[k]);
        ++n;
    });
    std::fprintf(stderr, "[player-part] game frame %llu: %s %s (%zu sections): the next save keeps it\n", game_frame,
                 ok ? "applied" : "not a player part:", path.c_str(), n);
}

}  // namespace rac1::mp
