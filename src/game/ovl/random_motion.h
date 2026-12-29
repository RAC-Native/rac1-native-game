#pragma once
#include <rac/math/motion.h>
#include <rac/ps2/ee_memory.h>

namespace rac1 {
using Motion = math::Motion<1>;

// 0x257b50 .. 0x257d78 all advance the seed of the current
// reentrancy record (0x1160d8), including the vector forms.
inline uint32_t& random_seed() {
    return ee_ref<uint32_t>(ee_read<uint32_t>(0x0012f76c) + 0x58);
}
}  // namespace rac1
