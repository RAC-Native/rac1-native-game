// Match the uploaded VU0 sets to the native skinning and angle routines.
// Tests can request single instructions instead of batches.
#include <game/ovl/moby_vu0.h>

#include <runtime/vu/vu0.h>

#include <cstdlib>

namespace rac1 {

// orig: (none) the ports' registration with the runtime VU0 (code hashes of the uploaded sets)
void moby_vu0_register() {
    const bool exact = std::getenv("RAC1_VU_EXACT") != nullptr || std::getenv("RAC1_VU0_EXACT") != nullptr;  // testing: the exact step-by-step ports
    vu0::register_program(0x000, 0x148, 0x007ee420f0ef0448ull, exact ? &moby_vu0_skin_step : &moby_vu0_skin_fast, "moby skinning");
    vu0::register_program(0x190, 0x05e, 0x115121753a51f441ull, exact ? &moby_vu0_shadow_step : &moby_vu0_shadow_fast, "drop shadows");
}

}  // namespace rac1
