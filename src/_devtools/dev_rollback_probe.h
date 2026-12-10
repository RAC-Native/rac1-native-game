#pragma once
// src/_devtools/dev_rollback_probe.h - testing, a measurement for online play's rollback (rac-engine docs/online.md 9.16,
// N6). Not used by the game: it answers "what does saving and loading rac1's whole simulation state cost per frame?".
//
// RAC1_ROLLBACK_PROBE=<depth> (1 .. 16; unset: off). After every game frame it takes an incremental save of the game's
// state (EE RAM's 32 MB and the scratchpad, after the host-side state copies are written back as for RAC1_RAMHASH): the
// 4 KB pages that changed since the frame before, found by comparing with a shadow copy, kept as an undo record per frame
// for the last <depth> frames. Every 60 frames it loads the state of <depth> frames ago (the undo records applied newest
// first), checks it against the hash taken then, and puts the present back (checked too): the run itself goes on
// unchanged (its RAC1_RAMHASH is the same as without the probe).
// The probe itself is slow (it hashes the whole state every frame to check itself): a headless run's speed is not the game's.
// Prints `[rollback-probe]` every 600 game frames: pages changed per frame, the costs (finding the changed pages, saving
// them, loading <depth> frames back, a full copy of the state for comparison), and the checks. The design these numbers size:
// docs/rollback-state.md.
namespace rac1::devtools {
// once per game frame, after it (the headless loop and the windowed one)
void dev_rollback_probe(unsigned long long game_frame);
}  // namespace rac1::devtools
