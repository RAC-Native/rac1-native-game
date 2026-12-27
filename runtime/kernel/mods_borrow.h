// What the mods borrow from the player's other games (docs/mods.md, "Borrowing from another game"; the engine's
// docs/other-games.md): a mod.json's "borrows" names textures of another game's disc, and its "textures" says which of this
// game's they replace:
//   "borrows":  { "crate": { "from": ["rac2:5:texture:moby.12"], "is": "<its print>", "required": true } },
//   "textures": { "<hash>": "crate" }
// They are read from that game's own disc image on this computer and kept in the data folder (borrowed/): never in the mod.
// Without a mod that borrows nothing here runs, and no other game is looked for.
#pragma once

#include "mods.h"

namespace rac1 {

// orig: (none) — enhancement: `text`, a mod.json: whether it borrows (m.borrows), and what is wrong with how it says so (m.error);
// false when something is
bool mods_borrow_manifest(const std::string& text, ModInfo& m);
// orig: (none) — enhancement: what the mods of `mods` that are on borrow, found and read (m.borrowed); one that lacks what it says it
// needs goes off, with why (m.borrow_wait). `cache`: the folder it is kept in
void mods_borrow(std::vector<ModInfo>& mods, const std::filesystem::path& cache);

}  // namespace rac1
