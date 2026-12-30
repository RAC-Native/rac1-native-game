#pragma once
// src/game/enhance/held_thing.h - a throwing glove lets go of the thing in its hand when that thing is no longer its own.
//
// The Bomb Glove, the Mine Glove and the Glove of Doom name the thing they are about to throw in their pvars +0x50 and
// write its throw's speed (its own pvars +0) and its place every frame. They drop the word only when they find the thing
// retired (+0x20 0xfd or 0xfe). For one hero that is enough: his glove runs every frame, and a retired moby's slot stays
// empty for two. With more heroes in the level it is not:
//   - a glove that did not run for a while comes back to a thing retired meanwhile, its slot since taken by another moby,
//     and the speed lands in that one's pvars. Over the network on Kerwan (30/12), four frames after a player came back to
//     life: a puff behind a taxi, whose first word names its taxi, got a bomb's speed there (0x33111110), and every machine
//     of the session fell at the puff's next update;
//   - a glove copied from another hero's (players.cpp: a hero placed, or put back beside a living one) names that hero's
//     thing: two hands hold one bomb, and whoever throws first throws the other's.
// Such a thing is let go as a retired one is, and the glove makes its own when its hero has the ammunition.
//
// It changes what a frame computes: over the network only where every machine has it (SessionFix::kHeldThing). With one
// hero the test never finds anything.
#include <cstdint>

#include <game/enhance/session_fix.h>
#include <game/ovl/ovl.h>

namespace rac1 {

// what the glove `glove` holds, `thing` (its pvars +0x50, not 0), is not one of its things any more: a moby of class `cls`
// that names it as its glove at its pvars +`glove_at`
inline bool held_thing_lost(uint32_t glove, uint32_t thing, int32_t cls, uint32_t glove_at) {
    if (lh(thing + 0xa6) == cls && lwu(lwu(thing + 0x78) + glove_at) == glove) return false;
    return session_fix(SessionFix::kHeldThing);
}

}  // namespace rac1
