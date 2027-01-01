#pragma once
// src/game/ovl/player_layers.h - (host) the Wii U's: the keys of a hero's animation layers, while another player's frame runs.
//
// A hero takes his layers from a pool of six (0x18eb40), each with 5 KB of keys (0x186d40 + i * 0x1500), and has one or two of them at a time.
// A player's whole context comes in for his own frame and goes back after it (game/net/players.cpp, extra_heroes). The keys of the layers he
// has not taken stay where they are, 21 to 27 KB less each way; the one who takes a layer asks for its keys first.
#include <cstdint>

namespace rac1 {

// orig: (host) bit i: layer i's keys in the game's memory are not those of the player in place
inline uint32_t g_player_layers_away = 0;
// orig: (host) layer i's keys exchanged for his (players.cpp)
inline void (*g_player_layer_take)(int32_t i) = nullptr;
// orig: (host) layer `i` of the pool (6: none free, as the original has it) about to be taken
[[gnu::always_inline]] inline void player_layer_need(int32_t i) {
    if (__builtin_expect((g_player_layers_away >> i & 1u) != 0, false)) g_player_layer_take(i);
}

}  // namespace rac1
