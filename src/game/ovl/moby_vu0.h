// Native skinning and shadow programs for VU0.
#ifndef RAC1_GAME_OVL_MOBY_VU0_H
#define RAC1_GAME_OVL_MOBY_VU0_H

#include <runtime/vu/vu_interpreter.h>

namespace rac1 {

// orig: 0x00100090
bool moby_vu0_skin_step(VUState& s, VuPipe& p);
// orig: 0x0010e4d0
bool moby_vu0_shadow_step(VUState& s, VuPipe& p);
// orig: 0x00100090 / 0x0010e4d0 (the same programs in batches bounded by the runner's issue limit)
bool moby_vu0_skin_fast(VUState& s, VuPipe& p);
bool moby_vu0_shadow_fast(VUState& s, VuPipe& p);
// orig: (none) registers them with the runtime VU0
void moby_vu0_register();

}  // namespace rac1

#endif
