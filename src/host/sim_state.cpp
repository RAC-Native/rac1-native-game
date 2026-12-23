// The simulation state's host-side parts (sim_state.h).
#include "sim_state.h"

#include <game/camera/cameras_state.h>
#include <game/collision/collision_state.h>
#include <game/hero/hero_state.h>
#include <game/hero/inventory_state.h>
#include <game/level/level_registry.h>
#include <game/ovl/mobys_state.h>
#include <game/sound/sound_state.h>
#include <runtime/kernel/ee_journal.h>

namespace rac1::sim_state {

// orig: (none) — host: see sim_state.h. (The order is the debug menu's state snapshot's, as it was before this list.)
const std::vector<Part>& parts() {
    static const std::vector<Part> list = {
        {"collision", coll_state_ee_sync, coll_state_import},       // the hit and the hit list (collision_state.h)
        {"sound", sound_state_flush, sound_state_import},           // the sound block's host copy (sound_state.h)
        {"inventory", inventory_state_flush, inventory_state_import},  // RAC1_INVENTORY=native only (inventory_state.h)
        {"hero", hero_state_flush, hero_state_import},              // RAC1_HERO=native only (hero_state.h)
        {"cameras", cameras_state_flush, cameras_state_import},     // RAC1_CAMERAS=native only (cameras_state.h)
        {"mobys", mobys_state_flush, mobys_state_import},           // RAC1_MOBYS=native only (mobys_state.h)
    };
    return list;
}

// orig: (none) — host: see sim_state.h
void flush() {
    for (const Part& p : parts()) p.flush();
}

// orig: (none) — host: see sim_state.h
void import() {
    for (const Part& p : parts()) p.import();
    // (the level registry's native records: taken again from EE's tables and records, as the oracle's import does; the
    // collision scene's and the grids' kept copies are keyed on their EE bytes' hash, unchanged within a level)
    lvd::registry_pull_from_ee();
}

// orig: (none) — host: see sim_state.h
uint64_t epoch() { return static_cast<uint64_t>(lvd::registry_loads()) + ee_frame_journal_barriers(); }

}  // namespace rac1::sim_state
