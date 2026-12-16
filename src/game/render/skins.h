// Skins (rac-engine docs/skins.md, step S2): a look a player's hero wears, from the mods' skins/<id>/ folders, drawn on
// that player's Ratchet only. The engine's rac::skin reads the skins, makes each texture from its recipe over the
// player's own texture and says who wears what; this is RAC1's side: the textures' hashes (texture_mods' hash, so the
// texture dump names them), the PNGs (stb_image), the GS's alpha, and which moby is whose hero (net/players.h).
//
// The player's choice: RAC1_SKIN_P<n>=<id> (n 1..4; "original": the game's own look); a menu comes later (S6). Single
// player: an unchosen player 1 wears the original. Multiplayer (net/players.h players_on): the original is offered for
// player 1, each skin to its slot_default player first, the rest at random (seed 0). Over the network (S3) each machine's
// own choice is its RAC1_SKIN_P1; it travels with the session's table (rac::net SessionPlayer::look) and every machine
// hands the looks out the same way, by session slot, with the session's seed. RAC1_SKINS=0: no skins at all (vanilla). Only the modern renderer (RAC1_MRP) draws them; nothing here enters the
// simulation, so lockstep and the RAM checks are untouched.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace rac1::skins {

// A skin's texture made for the GPU: RGBA with the GS's alpha (0..0x80), its mips down to 1 x 1 (as texture_mods' Image)
struct Texture {
    uint32_t w = 0, h = 0;
    std::vector<std::vector<uint32_t>> mips;
};

// orig: (none) — enhancement: some skin is found in the mods on (reads them at the first call)
bool on();
// orig: (none) — enhancement: how many skins were found (their slots 0..count-1)
int count();
// orig: (none) — enhancement: the slot of the skin player `player` (1..4) wears now, -1 the original's (or none: 0 player)
int worn_slot(int player);
// orig: (none) — enhancement: the skin in slot `slot` in place of a texture whose level 0 is `px` (w x h, RGBA with the
// GS's alpha, as the renderers make it): null when that skin leaves it alone. Made once per skin and texture
std::shared_ptr<const Texture> texture(int slot, uint32_t w, uint32_t h, const uint32_t* px);
// orig: (none) — enhancement: the player (1..4) whose hero `moby` (EE address) is now, 0 none
int hero_of(uint32_t moby);


// orig: (none) — enhancement: this machine's own player's look as the session's table carries it: "<stamp, 16 hex digits>:
// <id>" of the skin chosen (RAC1_SKIN_P1), ":original", or empty (not chosen, or no such skin here)
std::string own_look();
// A network game as the skins see it: each session slot's look, and which slot's player each hero is now (-1: not here).
// In free mode a player is hero 1 at home and another number in a room: the look stays the player's
struct SessionView {
    uint64_t seed = 0;
    std::array<std::string, 4> looks;
    std::array<int, 4> hero_slot{-1, -1, -1, -1};
    bool operator==(const SessionView&) const = default;
};
// orig: (none) — enhancement: the network game's view, from the game's thread at each frame (null: no network game)
void session_frame(const SessionView* view);

}  // namespace rac1::skins
