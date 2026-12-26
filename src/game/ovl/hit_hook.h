#pragma once
// orig: (host) the multiplayer's duel (src/game/net/duel.h) told of every hit record as the game makes it: the object hit, the
// record's kinds (its +0x14 word) and its strength. True: the duel takes the hit and no record is written (a weapon's record on a
// hero hurts nobody, and would take the place of the hurt the duel gives him). Null (single player, and online without a duel):
// one test of a null pointer.

#include <cstdint>

namespace rac1 {
using HitHook = bool (*)(uint32_t target, uint32_t kinds, float strength);
inline HitHook g_hit_hook = nullptr;
// The heroes a duel's weapons may find beside the one in place. Every hero's record carries the first hero's number (+0xac: a
// copy), so the collision grid names only the hero in place and a query never met another: the attacks' queries (spheres, and
// segments with a hit record or against everything) try these mobys too. None (no duel): one test of a zero.
struct HitHeroes {
    uint32_t moby[3] = {};
    uint32_t count = 0;
};
inline HitHeroes g_hit_heroes;
}  // namespace rac1
