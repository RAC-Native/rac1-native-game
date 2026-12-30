#pragma once
// src/game/ovl/player_parts.h - (host) the parts of a player's context that a moby's update rarely reads.
//
// With several players in one world each moby is updated with the context of the player nearest to it in place (game/net/players.cpp), so
// in one pass the context changes about a hundred times, some 73 KB each way: the hero block, the view and a few words are what the updates
// read. The parts below are all the rest, some 63 KB. In the moby pass they stay the last user's, and are exchanged when something asks for them: a
// function of the game that reads or writes one calls player_parts_need first, whoever called it. Everywhere else a context is whole, and
// with one player nothing is ever away: the call is the test of a word.
//
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// Checked on the PC: RAC1_BRIDGE_GUARD=trap with tools/bridge/player_parts.txt stops at the first access to a part that is away.
#else
// Checked by RAC1_MP_PARTS=trap RAC1_BRIDGE_GUARD=trap RAC1_BRIDGE_RANGES=tools/bridge/player_parts.txt, which stops at the first access to a part
// that is away.
#endif
#include <cstdint>

namespace rac1 {

enum PlayerPart : uint32_t {
    kPartPose = 1,     // the hero's animation layers (0x186d40..0x18ecc0), his effects' table (0x17a680, 31 of 0xb0)
    kPartCameras = 2,  // the 48 camera records (0x167150), the active camera's work block and the previous one's (0x169110)
    kPartHud = 4,      // the quick select's slots, the HUD's elements (0x17dac0..0x17e3a0), their words and the prompt's text
    kPartWeapons = 8,  // the Tesla Claw's words and beams (0x161590, 0x1db5a0), the Suck Cannon's words, cone and dust (0x161b40, 0x1e4c80..0x1e6ca0)
    kPartPad = 16,     // pad 1 (0x13c940..0x13cc90) but its buttons now (0x13cae0..0x13cb00), which are always in place
    kPartView = 32,    // the view's matrices and ratios (0x166c80, 0x16cc10) and the zones seen (0x173d00); not its place and rows
    kPartAmmoCounts = 64,  // each item's ammo bought, gained and spent (0x13dd70..0x13df34); not the ammo
    kPartJoints = 128,  // the collisions' cache of posed joints: its keys and what the ranges have of its buffers (0x173ec0..0x177750)
    kPartCameraWords = 256,  // the cameras' fixed words (0x166e00..0x167020) and the effects over the view (0x169040)
};
constexpr int kPlayerParts = 9;

// orig: (host) the parts in place now that are another player's than the rest of the context (0 outside the moby pass)
inline uint32_t g_player_parts_away = 0;
// orig: (host) has `parts` exchanged for the player's in place (players.cpp)
inline void (*g_player_parts_take)(uint32_t parts) = nullptr;
// orig: (host) `parts` (PlayerPart) about to be read or written
[[gnu::always_inline]] inline void player_parts_need(uint32_t parts) {
    if (__builtin_expect((g_player_parts_away & parts) != 0, false)) g_player_parts_take(parts);
}

#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// The hero's block (0x13f350, 0x2310 bytes) is the most of what is left, and an update reads a few words of it. In the moby pass it does not
// move either: it stays in the game's memory for the player it was there for, any other player's is read and written where his copy is, and
// g_player_hero_at is the game's address of the block of the player in place. hero_view() goes by it. What has an address of its own says:
//   kPlayerHero + off     the place now of the block's byte `off`: for a use at once, or within one function
//   player_hero_addr(a)   the place now of the game's address `a`, in the block or not
// An address the game keeps (an animation node in a moby's list, a HUD element's key) is always the original's, 0x13f350 + off, and is turned
// into the place at each use: every machine's memory has the same words, whoever is in place.
#endif
#if defined(__WIIU__)
inline uint32_t g_player_hero_at = 0x0013f350u;
#else
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
inline constexpr uint32_t g_player_hero_at = 0x0013f350u;
#endif
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
struct PlayerHero {
    [[gnu::always_inline]] operator uint32_t() const { return g_player_hero_at; }
};
inline constexpr PlayerHero kPlayerHero{};
[[gnu::always_inline]] inline uint32_t player_hero_addr(uint32_t a) { return a - 0x0013f350u < 0x2310u ? a - 0x0013f350u + g_player_hero_at : a; }

#endif
}  // namespace rac1
