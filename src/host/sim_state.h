// The simulation state's parts kept outside EE memory, in one list (docs/rollback-state.md section 3). Host code.
//
// rac1's state is EE RAM and the scratchpad, plus the native modules that keep a copy of their part in host memory while
// they run (the collision's hit list, the sound block, the inventory, the hero, the cameras, the mobys). Each writes its copy to EE
// memory with a flush and takes it back with an import. Every tool that saves or loads the whole state (the debug menu's
// state snapshot, the rollback probe, the rollback itself) goes through this list, so a module added later is added once.
//
// The barrier: a level load writes EE memory through host pointers the memory journal does not see (the level's files,
// the overlay), and rebuilds the level's host tables; rollback history never crosses it. sim_state_epoch() changes at every
// level load and every resize of EE RAM: a save made in another epoch is never loaded.
#ifndef RAC1_HOST_SIM_STATE_H
#define RAC1_HOST_SIM_STATE_H

#include <cstdint>
#include <vector>

namespace rac1::sim_state {

struct Part {
    const char* name;
    void (*flush)();   // the host copy written to its EE words
    void (*import)();  // the host copy taken again from its EE words (after EE memory was written from outside)
};

// orig: (none) — host: the parts, in flush order (imported in the same order)
const std::vector<Part>& parts();

// orig: (none) — host: every part flushed: EE RAM and the scratchpad then hold the whole state (before a save, a hash)
void flush();

// orig: (none) — host: every part imported, then the level registry's native records taken again from EE (after a load)
void import();

// orig: (none) — host: the barrier's counter: level loads plus EE RAM resizes. Two saves of the same epoch may be loaded
// over each other; across epochs, never
uint64_t epoch();

}  // namespace rac1::sim_state

#endif
