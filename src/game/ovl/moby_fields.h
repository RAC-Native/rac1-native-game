#ifndef RAC1_GAME_OVL_MOBY_FIELDS_H
#define RAC1_GAME_OVL_MOBY_FIELDS_H
// The moby's words that only the engine's own passes keep (stage 7b: the first ones the native moby storage will own): every
// reader and writer goes through here. No one takes a pointer to them, and no level data sets them. Today they are EE
// memory, as the original's:
//   +0x28  the next moby of the update chain (its head: the word 0x15ffe4), linked again each frame
//   +0x9c  the last collision query that looked at the moby (the query counter, collision.h)
//   +0xa8  the moby's key for the posed-joint cache: the high half its index in the moby array, the low half counted up by
//          each transform
// moby_init, moby_spawn and the level's load write a moby's record whole, these words with it.
#include <game/ovl/ovl_common.h>

#include <cstdint>

namespace rac1 {

// orig: (host) the next moby of the update chain, 0 at its end
[[gnu::always_inline]] inline uint32_t moby_next(uint32_t m) { return lwu(m + 0x28); }
// orig: (host) the chain linked: `next` after `m`
[[gnu::always_inline]] inline void moby_set_next(uint32_t m, uint32_t next) { sw(m + 0x28, next); }

// orig: (host) the last collision query that looked at the moby
[[gnu::always_inline]] inline uint32_t moby_query_stamp(uint32_t m) { return lwu(m + 0x9c); }
// orig: (host) the same, set
[[gnu::always_inline]] inline void moby_set_query_stamp(uint32_t m, uint32_t query) { sw(m + 0x9c, query); }

// orig: (host) the posed-joint cache's key: index << 16 | transforms counted
[[gnu::always_inline]] inline uint32_t moby_pose_key(uint32_t m) { return lwu(m + 0xa8); }
// orig: (host) the same, set whole (a new moby's)
[[gnu::always_inline]] inline void moby_set_pose_key(uint32_t m, uint32_t key) { sw(m + 0xa8, key); }
// orig: (host) its low half: the transforms counted
[[gnu::always_inline]] inline uint32_t moby_pose_count(uint32_t m) { return lhu(m + 0xa8); }
// orig: (host) the same, set
[[gnu::always_inline]] inline void moby_set_pose_count(uint32_t m, uint32_t count) { sh(m + 0xa8, count); }

}  // namespace rac1

#endif  // RAC1_GAME_OVL_MOBY_FIELDS_H
