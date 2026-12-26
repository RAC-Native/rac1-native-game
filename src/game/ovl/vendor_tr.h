// The Vendor's screens (game mode 5): their start 0x29a6b0 (from the Vendor moby 0x2a5d64, or the hero's PDA), their
// per-frame update 0x29c648 and draw 0x2a02b0 (vendor_screens.cpp, vendor_update.cpp, vendor_draw.cpp; the screens'
// own functions in vendor_screens.h).
#ifndef RAC1_GAME_OVL_VENDOR_TR_H
#define RAC1_GAME_OVL_VENDOR_TR_H

#include <cstdint>

#include <game/ovl/novalis_mobys2.h>
#include <runtime/kernel/vu0.h>  // rac1::Vec4

namespace rac1 {

void vendor_screen_start_tr(uint32_t vendor);  // orig: 0x0029a6b0
// enhancement: a play over the network where each player's Vendor is its own (players.cpp vendor_own): asked first when the
// screens would open for the whole world (`pda`: with no Vendor moby); true: they do not, the player's own page does
inline bool (*g_vendor_own_hook)(bool pda) = nullptr;
// enhancement: the screens run on a private copy of the memory for one player (net/room_menu.cpp): placed as the PDA's, the
// Vendor made in front of the camera, with no picture of the world stored (the host draws the live one behind), no voice, no
// weapon's demo; what is bought is told to the hook (`count` rounds, or 1 weapon)
inline bool g_vendor_private = false;
inline bool g_vendor_private_open = false;  // (one is on the screen: the world's HUD is not drawn behind it, hud_draw)
inline void (*g_vendor_bought_hook)(int32_t item, bool ammo, int32_t count) = nullptr;
// what the Vendor `m` offers a hero at `pos` turned `yaw`, in sub-state, state and form: bit 0 its prompt, bit 1 Triangle
// opens it (the test of the Vendor's own update, state 2; reads only)
enum : uint32_t { kVendorPrompt = 1, kVendorOpen = 2 };
uint32_t vendor_reach(uint32_t m, const Vec4& pos, float yaw, uint32_t sub, uint32_t state, uint32_t form);
void vendor_mode_update_tr(uint32_t a0);       // orig: 0x0029c648
void vendor_mode_draw_tr(uint32_t a0);         // orig: 0x002a02b0
// The draw callback the update queues while the screens open and close (the moby the Vendor): the screens' glass.
void vendor_screens_glass_cb(uint32_t vendor);  // orig: 0x0029f990

// The demo scene's stream functions (the gold weapons' scene start calls them, shared_gold_scene.cpp):
// vendor::scene_stream_load and vendor::scene_block_select.
uint32_t ovl_2454c8_tr(uint32_t a0);  // orig: 0x002454c8
uint32_t ovl_2455c0_tr(uint32_t a0);  // orig: 0x002455c0

}  // namespace rac1

#endif
