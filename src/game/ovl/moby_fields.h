#ifndef RAC1_GAME_OVL_MOBY_FIELDS_H
#define RAC1_GAME_OVL_MOBY_FIELDS_H
// The moby's words that only the engine's own passes keep (stage 7b: the native moby storage's first ones, mobys_state.h):
// every reader and writer goes through here. No one takes a pointer to them, and no level data sets them. They are in EE
// memory, as the original's, or in the native storage (RAC1_MOBYS=native) for the mobys of the level's array:
//   +0x28  the next moby of the update chain (its head: the word 0x15ffe4), linked again each frame
//   +0x9c  the last collision query that looked at the moby (the query counter, collision.h)
//   +0xa8  the moby's key for the posed-joint cache: the high half its index in the moby array, the low half counted up by
//          each transform
// moby_init and the level's load write a moby's record whole, these words with it (MobysEeWrite).
#include <game/ovl/mobys_state.h>
#include <game/ovl/ovl_common.h>

#include <cstdint>

namespace rac1 {

namespace moby_detail {
// orig: (host) the word +`Off` of the moby at `m`, whose native array is `F`
template <uint32_t Off, uint32_t (MobyPool::*F)[kMobySlots]>
[[gnu::always_inline]] inline uint32_t get(uint32_t m) {
    const uint32_t at = m - g_moby_pool.lo;
    if (at < g_moby_pool.bytes) return (g_moby_pool.*F)[at >> 8];
    return lwu(m + Off);
}
// orig: (host) the same, written
template <uint32_t Off, uint32_t (MobyPool::*F)[kMobySlots]>
[[gnu::always_inline]] inline void set(uint32_t m, uint32_t v) {
    const uint32_t at = m - g_moby_pool.lo;
    if (at < g_moby_pool.bytes) {
        if (__builtin_expect(g_mobys_check, false)) mobys_state_note_write();
        (g_moby_pool.*F)[at >> 8] = v;
        return;
    }
    sw(m + Off, v);
}
}  // namespace moby_detail

// orig: (host) the next moby of the update chain, 0 at its end
[[gnu::always_inline]] inline uint32_t moby_next(uint32_t m) { return moby_detail::get<0x28, &MobyPool::next>(m); }
// orig: (host) the chain linked: `next` after `m`
[[gnu::always_inline]] inline void moby_set_next(uint32_t m, uint32_t next) { moby_detail::set<0x28, &MobyPool::next>(m, next); }

// orig: (host) the last collision query that looked at the moby
[[gnu::always_inline]] inline uint32_t moby_query_stamp(uint32_t m) { return moby_detail::get<0x9c, &MobyPool::stamp>(m); }
// orig: (host) the same, set
[[gnu::always_inline]] inline void moby_set_query_stamp(uint32_t m, uint32_t query) { moby_detail::set<0x9c, &MobyPool::stamp>(m, query); }

// orig: (host) the posed-joint cache's key: index << 16 | transforms counted
[[gnu::always_inline]] inline uint32_t moby_pose_key(uint32_t m) { return moby_detail::get<0xa8, &MobyPool::key>(m); }
// orig: (host) the same, set whole (a new moby's)
[[gnu::always_inline]] inline void moby_set_pose_key(uint32_t m, uint32_t key) { moby_detail::set<0xa8, &MobyPool::key>(m, key); }
// orig: (host) its low half: the transforms counted
[[gnu::always_inline]] inline uint32_t moby_pose_count(uint32_t m) { return moby_pose_key(m) & 0xffffu; }
// orig: (host) the same, set
[[gnu::always_inline]] inline void moby_set_pose_count(uint32_t m, uint32_t count) {
    if (m - g_moby_pool.lo < g_moby_pool.bytes) return moby_set_pose_key(m, (moby_pose_key(m) & 0xffff0000u) | (count & 0xffffu));
    sh(m + 0xa8, count);
}

}  // namespace rac1

#endif  // RAC1_GAME_OVL_MOBY_FIELDS_H
