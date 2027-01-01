// Skins (rac-engine docs/skins.md, step S2): a look a player's hero wears, from the mods' skins/<id>/ folders and the
// game's own (data/skins/<id>/: Anya's three, as recipes), drawn on that player's Ratchet or Clank. The engine's rac::skin reads the skins, makes each texture from its recipe over the
// player's own texture and says who wears what; this is RAC1's side: the textures' hashes (texture_mods' hash, so the
// texture dump names them), the PNGs (stb_image), the GS's alpha, and which moby is whose hero (net/players.h).
//
// The players' choices, one per character and local player, are the Skins page's (game/enhance/skins_menu.h), kept in
// skins.txt beside the other settings; RAC1_SKIN_P<n> and RAC1_CLANK_SKIN_P<n> override saved choices.
// Clank defaults to Original. Ratchet defaults to Automatic: alone, the original; in multiplayer (net/players.h players_on) the original
// is offered for player 1, each skin to its slot_default player first, the rest at random. Over the network (S3) each
// machine's own choice is its player 1's; it travels with the session's table (rac::net SessionPlayer::look) and every
// machine hands the looks out the same way, by session slot, with the session's seed; a player whose skin is not here is
// seen as the original. RAC1_SKINS=0: no skins at all (vanilla), as with the enhancements off. Only the modern renderer
// (RAC1_MRP) draws them; nothing here enters the simulation, so lockstep and the RAM checks are untouched.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rac1::skins {

enum class Character { Ratchet, Clank };
// Slots in the shared GPU catalog. Only Ratchet participates in automatic assignment.
const std::vector<int>& slots(Character character);
bool clank_class(int class_id);
// Peak RGB of a worn Clank skin, if the author chose one.
std::optional<uint32_t> eye_colour(int slot);

// A skin's texture made for the GPU: RGBA with the GS's alpha (0..0x80), its mips down to 1 x 1 (as texture_mods' Image)
struct Texture {
    uint32_t w = 0, h = 0;
    std::vector<std::vector<uint32_t>> mips;
};

// orig: (none) — enhancement: some skin is found, in the mods on or the game's own (reads them at the first call)
bool on();
// orig: (none) — enhancement: how many skins were found (their slots 0..count-1)
int count();
// orig: (none) — enhancement: the slot of the skin player `player` (1..4) wears now, -1 the original's (or none: 0 player)
int worn_slot(int player, Character character);
// orig: (none) — enhancement: the skins' textures in place of one whose level 0 is `px` (w x h, RGBA with the GS's alpha,
// as the renderers make it), one per slot: empty when no skin changes it, null for a skin that leaves it alone. Each made
// once per skin and texture
std::vector<std::shared_ptr<const Texture>> textures(uint32_t w, uint32_t h, const uint32_t* px);
#if defined(__WIIU__)
// ((2027-01-01) the Wii U: a skin's pictures are made when somebody wears it, each at most 512 x 512. Every skin's in every level, one of them 1254 x 1254,
// were 60 MB of the 110 the largest levels leave)
// orig: (none) — enhancement: the skins' files read beside the start, on a thread of core 0 (9 MB, for their stamps)
void read_aside();
// orig: (none) — enhancement: some skin changes the texture with this hash (texture_mods::hash)
bool changes(uint64_t hsh);
// orig: (none) — enhancement: what skin `slot` puts in place of the texture `px` with hash `hsh`, null when it leaves it alone; one picture for two textures it gives the
// same file. Kept until keep()
std::shared_ptr<const Texture> picture(int slot, uint64_t hsh, uint32_t w, uint32_t h, const uint32_t* px);
// orig: (none) — enhancement: the slots (a bit each) worn by the players here, or drawn since the last keep()
uint64_t asked();
// orig: (none) — enhancement: these are drawn now
void ask(uint64_t slots);
// orig: (none) — enhancement: a level is made with these: the other skins' pictures let go (the levels that draw them have their own hold on them)
void keep(uint64_t slots);
#endif
// orig: (none) — enhancement: the player (1..4) whose hero `moby` (EE address, its class) is now, 0 none; a Ratchet that is nobody's
// hero (the actor of a level's cutscene) counts as this machine's own player
int hero_of(uint32_t moby, int class_id);
// orig: (none) — enhancement: the player whose menu is under way (the game's thread): a split screen's own, else this machine's
int menu_hero();

// The choices (the game's thread). Player 1..4 of this machine
// orig: (none) — enhancement: the skin in slot `slot` (0..count-1): its id, name and author as its skin.json has them
struct Info {
    std::string id, name, author;
};
Info info(int slot);
// orig: (none) — enhancement: `player`'s choice: a skin's id, "original", or empty (automatic)
std::string choice(int player, Character character);
// orig: (none) — enhancement: `player` chooses: worn from the next frame, written to skins.txt, told to the network game
void choose(int player, Character character, const std::string& id);
// orig: (none) — enhancement: how many times own_look() has changed (the network game sends it again)
uint32_t own_look_changes();
uint32_t clank_look_changes();

// orig: (none) — enhancement: this machine's own player's look as the session's table carries it: "<stamp, 16 hex digits>:
// <id>" of the skin chosen, ":original" (also a chosen skin that is not here any more), or empty (automatic)
std::string own_look();
// The optional Clank message uses an empty look for Original.
std::string clank_look(int player);
// A network game as the skins see it: each session slot's look, and which slot's player each hero is now (-1: not here).
// In free mode a player is hero 1 at home and another number in a room: the look stays the player's
struct SessionView {
    uint64_t seed = 0;
    std::array<std::string, 4> looks, clank_looks;
    std::array<int, 4> hero_slot{-1, -1, -1, -1};
    bool operator==(const SessionView&) const = default;
};
// orig: (none) — enhancement: the network game's view, from the game's thread at each frame (null: no network game)
void session_frame(const SessionView* view);

}  // namespace rac1::skins
