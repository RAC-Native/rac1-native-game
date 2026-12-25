#pragma once
// orig: (host) the multiplayer's duel (src/game/net/duel.h) told of every hit record as the game makes it: the object hit, the
// record's kinds (its +0x14 word) and its strength. Told only: the record is written as the original writes it. Null (single
// player, and online without a duel): one test of a null pointer.

#include <cstdint>

namespace rac1 {
using HitHook = void (*)(uint32_t target, uint32_t kinds, float strength);
inline HitHook g_hit_hook = nullptr;
}  // namespace rac1
