#pragma once
#include <game/collision/collide_common.h>
#include <game/collision/collision.h>
#include <game/collision/collision_scene.h>

#include <cstdint>
#include <memory>

namespace rac1 {

// The parts of the hit block a query writes (the others it leaves as they were): coll_hit_mirror's `parts`.
enum CollHitPart : uint32_t {
    kHitMoby = 1u << 0,    // +0x18
    kHitFlags = 1u << 1,   // +0x1c
    kHitPoint = 1u << 2,   // +0x20 .. +0x2f
    kHitPushed = 1u << 3,  // +0x30 .. +0x3f
    kHitNormal = 1u << 4,  // +0x40 .. +0x4f
    kHitTri = 1u << 5,     // +0x50 .. +0x7f (the three corners)
    kHitAll = 0x3fu,
};

// orig: (host) the hit (collision_state.h's native state: the block 0x173e40's +0x18 .. +0x7f), written from `hit`: the
// parts in `parts` (the others are left as they were), every lane of them (the four lanes of each vector, w included: a
// lane that carries a raw word, as the pushed-out position's w carries a vertex's outcode, keeps its bits, since a Vec4
// lane set with u2f and read with f2u is only ever moved; coll_state_flush() writes them with sw). The only writer of the
// hit in the collision routines.
void coll_hit_mirror(const CollisionHit& hit, uint32_t parts = kHitAll);

// The debug switch RAC1_COLL_JOINTLESS=1 (off by default; docs/env-vars.md). A moby's primitive
// record that names joints (types other than 1 and 3) in a set whose joint count is 0 makes a query read its "joint
// positions" through a pointer that is still the scratchpad: within the query the port gives the same words
// (collision::detail::ChunkBufs::spr_word), across queries it cannot (the words a previous query left there are no longer in the
// scratchpad). No level's data has such a record (task C2c's scan of every class of the 19 levels:
// orch/w5/c2c/jointless_scan.tsv). With the switch on, the first query after a level change scans the level's class table
// and prints every such record ("[jointless] scan ..."), and every such read is printed as it happens ("[jointless] read
// ..."): a check of a mod's or a custom level's classes, and of the play tests.
// orig: (host) the switch is on
bool coll_jointless_on();
// orig: (host) the scan of the loaded level's classes, once per level (called by the queries while the switch is on)
void coll_jointless_scan_level();
// orig: (host) a read through such a record, reported (called by the primitive tests while the switch is on)
void coll_jointless_read(const char* routine, uint32_t m, uint32_t col, int32_t type, int32_t more, uint32_t flags);

namespace collide_detail {

// orig: (host) where one query takes the level collision tree's cells from: the collision scene of the tree pointer
// (collision_scene.h; a scene that holds the tree) or EE memory (no scene: a pointer it cannot hold). In the check
// mode every cell word and fetched word taken from the scene is compared with EE memory; a difference drops the scene and
// parses it again (an edit of the tree's bytes in place: the oracle's test trees), a difference right after that is the
// parse's own error (counted, and the scene's value kept so that the query shows it).
struct CollTreeSrc {
    uint32_t tree;
    std::shared_ptr<const CollTreeScene> scene;
    bool check = false;
    // (`used` false: a query that does not test the level, flags & 1: no scene looked up)
    explicit CollTreeSrc(uint32_t t, bool used = true) : tree(t) {
        if (used) {
            scene = coll_scene_tree(t);
            check = scene != nullptr && coll_scene_check();
        }
    }
    // orig: (host) the cell word at (x, y, z) (coll_tree_cell) and, from a scene, its fetched words
    CollTreeScene::Cell cell(int32_t x, int32_t y, int32_t z) {
        if (scene == nullptr) return CollTreeScene::Cell{coll_tree_cell(tree, x, y, z), nullptr};
        CollTreeScene::Cell c = scene->cell(x, y, z);
        if (check && !same_as_ee(x, y, z, c)) {
            scene = coll_scene_tree_stale(tree, false);
            if (scene == nullptr) return CollTreeScene::Cell{coll_tree_cell(tree, x, y, z), nullptr};
            c = scene->cell(x, y, z);
            if (!same_as_ee(x, y, z, c)) coll_scene_tree_stale(tree, true);
        }
        return c;
    }
private:
    bool same_as_ee(int32_t x, int32_t y, int32_t z, const CollTreeScene::Cell& c) const {
        if (coll_tree_cell(tree, x, y, z) != c.word) return false;
        if (c.word == 0) return true;
        const uint32_t src = ((c.word >> 8) + tree) & ~15u, n = (c.word & 0xffu) * 4;
        for (uint32_t i = 0; i < n; ++i)
            if (lwu(src + i * 4) != c.words[i]) return false;
        return true;
    }
};

}  // namespace collide_detail
}  // namespace rac1
