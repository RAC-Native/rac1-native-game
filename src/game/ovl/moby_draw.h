// The moby pass (ADR 0007): the hand-written draw loop that culls the level's mobys against the
// view, lights them and writes, per moby, the VIF1 chain for the VU1 moby programs into the
// frame's packet buffer (0x1611c0) and a skinning record through the scratchpad into the ring
// (0x15ffd4) the later joint pass fills the chain's matrices from.
#ifndef RAC1_GAME_OVL_MOBY_DRAW_H
#define RAC1_GAME_OVL_MOBY_DRAW_H

#include <cstdint>

namespace rac1 {

// The draw loop: mobys from `first` (0x100 bytes each, the list ended by +0x20 == -1), records
// into the ring at `ring`; `defer` set: the mobys whose drop shadow is seen (+0x34 & 0xc00) kept
// for a second pass after the first chain's end (0x160000). Returns the ring's next record.
// orig: 0x002559c0
uint32_t moby_draw_loop(uint32_t first, uint32_t ring, int32_t count, uint32_t defer);

#if defined(__WIIU__)
// orig: (host) one VU1 program start (MSCAL) of a moby's chain as the draw loop builds it, given to the observer by the
// MRP-only pass (g_moby_pass_mrp, moby_pass.h) instead of the chain: the MSCAL's address, the model-to-view matrix the part
// uploads itself (VU1 0x129 / 0x28d, 0 none: the parts after the first two reuse the buffers'), the GS state its DIRECT
// sends (the colour fade's ALPHA / FBA / TEST: the GIF packet, `gs_qwc` quadwords)
struct MobyDrawPart {
    uint16_t mscal = 0;
    uint16_t matrix_dest = 0;
    uint32_t matrix[16] = {};  // (the four rows' words, as the chain holds them)
    uint32_t gs_qwc = 0;       // 0: no DIRECT in the part
    uint32_t gs[8] = {};       // the GIF tag and its A+D quadword
};

// orig: (host) what the loop used of its capacities since the last line about them (moby_pass.cpp): the mobys drawn, the bytes of
// their parts' places (the MRP-only pass's room) and of their skinning records, the times the room went round (RAC1_WIIU_MOBY_MORE=0:
// ended the pass), the times the records went on in the second ring, the mobys with a drop shadow past the list's 48 places
struct MobyDrawUse {
    uint32_t mobys, room, records, rooms, rings, no_place;
};
extern MobyDrawUse g_moby_draw_use;
// orig: (host) the end of the skinning ring a record at `ring` is in: the frame's (packet_joint_end) or the second one's
uint32_t moby_ring_end(uint32_t ring);
// orig: (host) where the record after the one that ends at `next` is: there, or where the second ring begins
uint32_t moby_ring_next(uint32_t next);

#endif
// orig: (host) an observer of the draw loop (no effect on it: called once per moby drawn, after
// its chain parts and its skinning record are written): the moby, its chain parts [chain_begin,
// chain_end) in the packet buffer, the record's place in the ring (ring) and in the scratchpad
// (spr_rec, `qwords` quadwords, sent to the ring by the fromSPR just issued), the moby's detail
#if defined(__WIIU__)
// (0 near / 1 far mesh) and whether this is the deferred (drop shadow) pass; with the MRP-only
// pass the parts as the loop built them (`parts`, `nparts`; else null: the chain has them). Used
// by the MRP scene state (render/mrp_scene.h).
using MobyDrawObserver = void (*)(uint32_t moby, uint32_t chain_begin, uint32_t chain_end, uint32_t ring, uint32_t spr_rec, uint32_t qwords, uint32_t far_lod,
                                  uint32_t deferred, const MobyDrawPart* parts, uint32_t nparts);
extern MobyDrawObserver g_moby_draw_observer;
// orig: (host) the LOD slider applied where the draw loop reads a moby's draw distances (+0x32, the far mesh's +0x72), as
// mrp_lod.cpp's patch_moby writes them (the same rule: x scale in double, capped; a class not loaded and a distance <= 0 kept):
// set by the Wii U's real pass (mrp_lod.cpp widen_real) instead of patching every moby and putting it back; 1 off
extern float g_moby_lod_read_scale;
#else
// (0 near / 1 far mesh) and whether this is the deferred (drop shadow) pass. Used by the MRP
// scene state (render/mrp_scene.h).
using MobyDrawObserver = void (*)(uint32_t moby, uint32_t chain_begin, uint32_t chain_end, uint32_t ring, uint32_t spr_rec, uint32_t qwords, uint32_t far_lod,
                                  uint32_t deferred);
extern MobyDrawObserver g_moby_draw_observer;
#endif
// orig: (host) the VU1 program's start the loop chose for the moby it is drawing (its MSCAL: 0xa the clipping program - the
// moby crosses the guard band -, 0xe the other), set where the moby's draw begins (0x255e48)
extern uint32_t g_moby_draw_mscal;
// orig: (host) what the loop decides of that moby from its distances, as it is about to (set at 0x255e48 too): the fade of its
// alpha near its draw distance (0..0x80: the distance less the depth, >> 7; 0x80 none) in bits 0..7, and in bit 8 the low
// detail model (the depth past +0x72 << 10). `vf3_lo` / `vf1_lo`: the low halves of vf3 (y: the draw distance less the depth)
// and vf1 (x: the depth) there, `lod_dist` the moby's +0x72
extern uint32_t g_moby_draw_lod;
inline uint32_t moby_draw_lod_key(uint64_t vf3_lo, uint64_t vf1_lo, uint32_t lod_dist) {
    int32_t fade = static_cast<int32_t>(vf3_lo >> 39);
    if (fade > 0x80) fade = 0x80;
    int32_t depth = static_cast<int32_t>(vf1_lo);
    if (depth > 0x30000) depth = 0x30000;
    if (depth < 0) depth = 0;
    const bool low = static_cast<int32_t>(static_cast<uint32_t>(depth) - (lod_dist << 10)) > 0;
    return (static_cast<uint32_t>(fade) & 0xffu) | (low ? 0x100u : 0u);
}
// orig: (host) what the loop wrote of the moby it is drawing in its chain: the parts of its mesh and, with a shadow mesh
// (+0x73), that mesh's after them - a part per packet of the class, each ended by the VU1 program's start. Of a group: how
// many parts; the tag of its first matrix upload (its first two parts upload the group's matrix, to VU1 0x129 / 0x28d by
// turns: `dest` the first's); the program's start (`mscal`); the tag of the GS state packet sent before its first start
// (0: none - the mesh's own of a faded / alpha-tested moby; the shadow mesh's is the one that put the mesh's back).
// Cleared where the moby's draw begins, read by the observer (the MRP scene's parts: render/mrp_scene.h)
struct MobyDrawParts {
    struct Group {
        uint32_t count, matrix_tag, gs_tag, dest, mscal;
    };
    Group group[2];
    uint32_t groups;
    uint32_t put_back;  // (the tag of the GS state packet after the mesh's last part)
};
extern MobyDrawParts g_moby_draw_parts;
// orig: (host) asked where a moby's draw begins (0x255e48: the moby seen, its program chosen - `mscal` -; `deferred`: in the
// deferred pass, its place in the deferred list taken; `lod`: g_moby_draw_lod): true leaves the moby out - nothing of it is
// written, the loop goes on as after a moby drawn. The MRP's shadow run for the extras alone (render/mrp_lod.h) leaves out
// what the real pass drew the same. Null: no moby left out
using MobyDrawSkip = bool (*)(uint32_t moby, uint32_t mscal, uint32_t deferred, uint32_t lod);
extern MobyDrawSkip g_moby_draw_skip;

}  // namespace rac1

#endif
