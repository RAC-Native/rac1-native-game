#pragma once
// src/_devtools/dev_multi_hero.h - testing, a second Ratchet in the same world (docs/multi-hero.md, M1). Openly invented,
// off unless RAC1_MULTIHERO=2 is set (debug tools). Single player is unchanged without it: nothing here runs.
//
// The game has one hero at fixed addresses. Player 2 is a context: a copy of every range of the swap list
// (docs/multi-hero.md section 9: the hero block, pad 1, the inventory, the cameras' words and the overlay words the hero's
// and the camera's updates change, from the M0 footprint) plus a second moby. Once per gameplay frame, after the camera's
// update (frame_stages.h, frame_extra_heroes), the context is exchanged with the canonical bytes (and the second moby's
// record with moby 0's), player 2's packet read into the pad, hero_frame_update and camera_update run, and the exchange
// made again: player 1 is back in place, player 2's state kept in the context. An exchange is its own inverse and runs in
// a fixed order, so the game stays deterministic (the lockstep's desync check still applies).
//
// Player 2 starts as a copy of player 1 (hero block, inventory), 1.5 units aside, when gameplay first runs on a level; at
// each level load (lvd::registry_loads) the second moby and the place are made again, the inventory kept.
// Only in game mode 0 (play): in a cutscene, the Vendor or the ship player 2 waits.
//
// RAC1_MULTIHERO_P2 says where player 2's pad comes from:
//   idle (the default)  no input: player 2 stands
//   mirror              player 1's packet (both heroes move together)
//   pad[:<n>]           a gamepad, GLFW joystick n (default: the second gamepad present); the host's pad 1 leaves it out
//                       (host_input.h g_pad_reserved), so the keyboard or another pad drives player 1
// Not yet (docs/multi-hero.md M2-M4): drawing player 2's view, the HUD of player 2, its own weapon mobys (the links are shared), enemies targeting
// player 2, deaths, the modern controls' look and aim for player 2, the network.
// Refused with RAC1_HERO / RAC1_INVENTORY / RAC1_CAMERAS native (the exchange is on EE memory).
namespace rac1::devtools {
// once per game frame, after it: reads the switches at the first call, prints the "[multihero]" lines
void dev_multi_hero(unsigned long long game_frame);
}  // namespace rac1::devtools
