#pragma once
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <rac/collision/collide.h>

namespace rac1::collide_detail {
// The same 15 floats are saved by the host and the game.
using VuContact = collision::detail::Contact;
extern VuContact g_vu;
inline uint32_t coll_tree_cell(uint32_t tree, int32_t x, int32_t y, int32_t z) {
    return collision::detail::tree_cell(tree, x, y, z);
}
}  // namespace rac1::collide_detail
