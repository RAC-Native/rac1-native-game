#pragma once
// src/_devtools/dev_hero_footprint.h - testing, the measurement behind two heroes in one world (docs/multi-hero.md, M0).
// Not used by the game: it answers "which bytes of EE memory does each stage of the gameplay frame change?", so that a
// player's context (what a second hero needs its own copy of) is built from evidence and not guessed.
//
// RAC1_HERO_FOOTPRINT=<path> (`-`: stderr; unset: off). Around four updates of a game frame (the moby updates, the
// hero's update, the camera's, the HUD's: src/game/ovl/frame_stages.h) the probe begins the EE memory journal and commits
// it (runtime/kernel/ee_journal.h): the runs of bytes the stage changed. Each changed byte is counted (the stage's calls
// that changed it) under a place that stays the same from level to level:
//   - main data: an address below the level overlay (0x15ef00), as it is (the hero block, the pad, the inventory...);
//   - overlay data: an engine object's address in the level's overlay, as Veldin's (ovl_data_to_veldin);
//   - level data: any other address (the level's own data, the heaps), with the level's number;
//   - moby 0 (the hero's moby) and the mobys the hero block links (+0x964, +0x994, +0x15f0, +0x1620, +0x2080), by offset
//     in the 0x100-byte record; the other mobys' bytes only summed up;
//   - the stack (the top MB of the 32) and the scratchpad, only summed up.
// A stage called inside another (the journal already on) is part of the outer stage's bytes, counted as skipped. The calls
// are counted by game mode too (0x15f5c4): the updates run in the gameplay frame and also in a cutscene's, the arrival's,
// the Vendor's (each function calls the hook itself, whoever calls it).
// Every 600 game frames (and at the first) the report is rewritten: per stage, the merged ranges, their size, the most
// calls any of their bytes changed in, and a label. The memory the game sees is the same (the journal only copies pages):
// RAC1_RAMHASH must not change. Seen: what changed (not a write of the same value), through the accessors, on the game
// frames' thread, in EE memory (run with RAC1_HERO / RAC1_INVENTORY / RAC1_CAMERAS at their default, ee). Not with the
// oracle (its journal is on: the stage is skipped).
namespace rac1::devtools {
// once per game frame, after it (the headless loop and the windowed one): turns the probe on at the first call, writes
// the report every 600 frames
void dev_hero_footprint(unsigned long long game_frame);
}  // namespace rac1::devtools
