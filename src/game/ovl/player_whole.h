#pragma once
// A player's context all where the game has it, for code that goes by the game's addresses on its own (a mod's, through api->ram). In a moby's
// update parts of it and the hero's block may be elsewhere (player_parts.h).
#include <cstdint>

#include <game/ovl/player_parts.h>

namespace rac1 {

// orig: (host) 0: has all of the context of the player in place there, and says whose block was; that number: puts the block back as it was
// (players.cpp)
inline int (*g_player_whole)(int) = nullptr;
// orig: (host) it is there while this lives; then the update that called has its hero's block where it had it
struct PlayerWhole {
    PlayerWhole() : was(g_player_parts_away != 0 || g_player_hero_at != 0x0013f350u ? g_player_whole(0) : 0) {}
    ~PlayerWhole() { if (was != 0) g_player_whole(was); }
    PlayerWhole(const PlayerWhole&) = delete;
    PlayerWhole& operator=(const PlayerWhole&) = delete;
    const int was;
};

}  // namespace rac1
