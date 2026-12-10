#pragma once
// src/_devtools/dev_rollback_probe.h - testing, a measurement for online play's rollback (rac-engine docs/online.md 9.16,
// N6). Not used by the game: it answers "what does saving and loading rac1's whole simulation state cost per frame?".
//
// RAC1_ROLLBACK_PROBE=<depth>[,<mode>] (depth 1 .. 16; unset: off). The modes: compare (the default, below), journal and
// verify (after this paragraph).
// compare: After every game frame it takes an incremental save of the game's
// state (EE RAM's 32 MB and the scratchpad, after the host-side state copies are written back as for RAC1_RAMHASH): the
// 4 KB pages that changed since the frame before, found by comparing with a shadow copy, kept as an undo record per frame
// for the last <depth> frames. Every 60 frames it loads the state of <depth> frames ago (the undo records applied newest
// first), checks it against the hash taken then, and puts the present back (checked too): the run itself goes on
// unchanged (its RAC1_RAMHASH is the same as without the probe).
// The probe itself is slow (it hashes the whole state every frame to check itself): a headless run's speed is not the game's.
// Prints `[rollback-probe]` every 600 game frames: pages changed per frame, the costs (finding the changed pages, saving
// them, loading <depth> frames back, a full copy of the state for comparison), and the checks. The design these numbers size:
// docs/rollback-state.md.
// journal: the save is the EE memory journal's frame layer instead (runtime/kernel/ee_journal.h, ee_frame_journal_*;
// docs/rollback-state.md section 2): each page saved at its first access in the frame, no comparison. The same loads and
// checks every 60 frames; a load that does not match its hash means a write the journal did not see. Also printed: pages
// the layer saved a frame (and how many above the game's 32 MB), the cut's cost, other threads' accesses, barriers.
// verify: journal, plus the comparison beside it every frame: the pages that changed but were not saved (a writer the
// journal cannot see: its addresses, the 16 most frequent), and the pages saved but unchanged (accesses that only read).
// The memory the game sees is the same in every mode: RAC1_RAMHASH must not change.
namespace rac1::devtools {
// once per game frame, after it (the headless loop and the windowed one)
void dev_rollback_probe(unsigned long long game_frame);
}  // namespace rac1::devtools
