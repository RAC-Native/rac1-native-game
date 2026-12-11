#pragma once
// src/_devtools/dev_save_map.h - testing, the progress map of the two multiplayer modes (docs/multiplayer-modes.md 3, F0).
// Not used by the game: it answers "which of the save's items change, when, and how?", so that each one can be sorted as
// progress (shared by every player in free mode), the player's own, or neither, from evidence.
//
// RAC1_SAVE_MAP=<path> (`-`: stderr; unset: off). The save's two lists (src/game/save/save_items.h: the game's items, one
// copy; each level's items, one copy per level) are read at the first frame and again after each level load. After each
// game frame every item's bytes are compared with the last frame's; a change is one line:
//   frame F level L mode M: game|level[n] id I (size S): +off old>new ... (the first 12 bytes that differ, n more)
// The header lists every item (list, id, size, address). The memory the game sees is not touched: RAC1_RAMHASH must not
// change. Run across several planets (RAC1_GOTO chain, or windowed play) and note what was done at which frame.
namespace rac1::devtools {
// once per game frame, after it
void dev_save_map(unsigned long long game_frame);
}  // namespace rac1::devtools
