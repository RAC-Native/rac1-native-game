// (Here, not in src/game: the code is src/game/enhance/level_slots.cpp.)
// Host level slots (docs/mods.md, "Level mods"): a level mod's level is a level of its own to the player and to the host,
// on host slot S (19, 20, ...: runtime/kernel/mods.h), and runs on a base level B of the game (its code, its address map:
// format 1, Veldin, level 0). While S is current the game's level number (0x15ed84) is B: the game's own code is B's,
// unchanged; everything of the host that is per level asks level_slot(), which is S.
//
// - Its files: the level's build (assets/generated/mods/<folder>/) through the disc layer's window for S
//   (runtime/kernel/disc.h): B's level header read, its data and gameplay ranges pointed into the window, its music
//   table the build's choice (another level's tracks, none, or the build's VAG files in the window).
// - The ship's planet list: a row per level mod on after the unlocked planets (their planet B, which the list never shows;
//   which row is selected is ours to know: level_slots_list_select). Choosing one flies to B with S chosen;
//   RAC1_GOTO=<level.id>@<frame> chooses it too (testing).
// - Its own state: the save's per-level records (the list 0x1848c0, per level) of B are S's while S is played; B's are
//   kept in host memory and swapped back when another level loads. A memory card save always gets B's real records:
//   the card's saves are byte for byte the game's (the current level in them B, as the game wrote it).
// - Its progress: in save<N>.pc (advanced.h) as our item 0x200, one per level: its level.id, whether the save was made on
//   it, the level flown from, its records. Items of levels whose mod is off or missing are carried over (written back
//   as they were read).
// - A save made on a level whose mod is off or missing: the player lands on the level flown from, and the ship's planet
//   map opens there (the save's unlocked planets, that one first): the planet prompt. Leaving the map for that level
//   (choosing it, or triangle / start) loads it again (Ratchet is not in his ship).
// - The Save and Load pages show a slot's planet from its save<N>.pc: the level's name, region and picture (map.img) when
//   the save was made on it and its mod is on, else the level it was flown from (the card's summary has the base level).
// With no level mod on (headless, RAC1_MODS=0, no mods: the reference checks) nothing here does anything, except the
// .pc items' carry-over and the prompt, which need a save that has our items.
#ifndef RAC1_HOST_LEVEL_SLOTS_H
#define RAC1_HOST_LEVEL_SLOTS_H

#include <cstdint>
#include <string>
#include <vector>

namespace rac1 {

// orig: (none) — enhancement: a level mod is on in this run (one test, every hook's gate)
bool level_slots_on();

// orig: (none) — enhancement: the level the host's per-level data is for: S while slot S's level is current, else the game's
// level 0x15ed84
int level_slot();

// orig: (none) — enhancement: level_slot() for the game's level `level` as a frame's copy of EE memory has it (the renderer's
// threads: draw_lw(0x15ed84))
int level_slot_of(int level);

// orig: (none) — enhancement: the slot whose level is current (-1: none)
int level_slot_current();

// orig: (none) — enhancement: slot `slot`'s base level (-1: no such slot)
int level_slot_base(int slot);

// orig: (none) — enhancement: the level whose sky slot `slot`'s build has (its level.txt's sky line), -1 the base level's (or no
// such slot)
int level_slot_sky(int slot);

// orig: (none) — enhancement: slot `slot`'s build folder ("" when none) and its mod's folder (its level/ files)
std::string level_slot_build_dir(int slot);
std::string level_slot_mod_dir(int slot);

// orig: (none) — enhancement: the ship's planet list (galmap_list_focus_in): our row added at entry `n` of the list `list` (0xc
// bytes an entry); the count of entries after it (n or n + 1)
uint32_t level_slots_list_rows(uint32_t list, uint32_t n);

// orig: (none) — enhancement: the ship's planet list's selection when it opens (galmap_list_focus_in, `n` its rows): our row
// while its level is current (as the game selects the current planet's), the first in the planet prompt (the level flown
// from), else -1 (the game's choice)
int32_t level_slots_list_focus(uint32_t n);

// orig: (none) — enhancement: a list's selection moved (menu_button_update, `items` its entries, `sel` the row): on the ship's
// planet list, the planet the map shows (our rows' base level) and the row's slot
void level_slots_list_select(uint32_t items, int32_t sel);

// orig: (none) — enhancement: the ship's map left for the current planet (triangle, start: the landing there again)
void level_slots_list_back();

// orig: (none) — enhancement: the planet chosen on the ship's map (planet_travel): true when it is our row and the current level
// is its base, so that the travel must load it again (no landing)
bool level_slots_travel(int32_t planet);

// orig: (none) — enhancement: testing: as the row of the level `id` (level.id) was chosen (RAC1_GOTO=<id>@F); the base level to
// change to, -1 when no level mod on has that id
int32_t level_slots_choose_id(const std::string& id);

// orig: (none) — enhancement: online: the game's own level chosen for the next level change. The chosen slot stays chosen (a death
// loads it again): without this a level mod's level left for its own base level would load again
void level_slots_choose_own();

// orig: (none) — enhancement: online: which level mod's level is current, by a number every machine makes alike from its
// level.id (0: the game's own level), and the level mod on with that number ("" none). A level mod's level has its base
// level's number in the game's memory, so the number alone does not tell the two apart
uint32_t level_slots_current_key();
std::string level_slots_id_of_key(uint32_t key);

// orig: (none) — enhancement: online: the ship's map of one player closed with a planet chosen: the number (as above) of the level
// mod's level whose row it was, 0 a planet of the game's. The row is forgotten: the flight is not the game's own (planet_travel)
uint32_t level_slots_list_take();

// orig: (none) — enhancement: online: the level mod with number `key` is on here and its base level is `base`; its level's name
// in the text's language ("" when it is not on)
bool level_slots_key_on(uint32_t key, int32_t base);
std::string level_slots_name_of_key(uint32_t key);

// orig: (none) — enhancement: level_header_read wrote `level`'s header (0x13a4e0): a slot's, its ranges pointed into its window
void level_slots_header_read(int32_t level);

// orig: (none) — enhancement: `level`'s gameplay load starts (gameplay_load, before its mobys spawn): the per-level records swapped
// in (entering a slot's level) or back (leaving it)
void level_slots_level_start(int32_t level);

// orig: (none) — enhancement: whether the level exit's story cards and movies of the base level are left out: the travel is to /
// from a slot's level
bool level_slots_skip_story();

// orig: (none) — enhancement: the travel is to a slot's level whose base level is `next`: the base level's story cards and
// movies of the first flight there (Eudora, Gemlik Base, Kalebo III) are left out
bool level_slots_story_to(int32_t next);

// orig: (none) — enhancement: a slot's level is the level the game loads or plays (its row chosen, its save loaded): the
// game's tests of Veldin (level 0) as the first level (no landing, the loading screen's "to Veldin" flight, the flight's
// sound, the ship hidden, no trails) treat it as any planet. False with no level mod on
bool level_slots_planet_arrival();

// orig: (none) — enhancement: a slot's level is current: the base level's progress is left alone (its visits, its stats,
// its gadget in the quick select, its visited flag)
bool level_slots_keep_base_progress();

// orig: (none) — enhancement: the loading screen's pictures (loading_screen_setup, before their uploads: `pics` the
// transition file's picture table in EE memory, `lang` its language row): for a slot's level, the build's picture.img and
// banner[.<lang>].img (the mod's, or made from its name by the composer) written over the base level's entries
void level_slots_loading_pictures(uint32_t pics, int32_t lang);

// orig: (none) — enhancement: the ship's map shows one of our rows (its planet page: no missions, no gold bolts, no movie)
bool level_slots_map_row();

// orig: (none) — enhancement: the galaxy page's planet picture (mission_picture_update of the picture of the map's planet,
// its widget `w`): true when it is ours to show (one of our rows: the build's map.img uploaded instead of the disc's
// picture, or none)
bool level_slots_map_picture(uint32_t w);

// orig: (none) — enhancement: the planet page's planet (planet_map_update on the ship's map's planet page): for one of our
// rows the level's picture.img uploaded as the planet's picture (the map's +0x258; +0x228 0x100 + its slot), not the base
// planet's
void level_slots_map_planet_upload();

// orig: (none) — enhancement: the planet page's planet is our row's picture (planet_picture_draw draws it, still)
bool level_slots_map_planet_shown();

// orig: (none) — testing: the landing's end (ship_sequence_update, before the scene's mobys go; `hero` the scene's Ratchet):
// with RAC1_LEVEL_TRACE, where the scene leaves him and where the hero is put, in the ship's frame (any level)
void level_slots_landing_end(uint32_t hero);

// orig: (none) — enhancement: the text of our ids (0x7dc0..), 0 for the others (the text lookup 0x203ad8)
uint32_t level_slots_text(int32_t id);

// orig: (none) — enhancement: save_block_write's entry `e` of the list `list` for level `index`: true when it wrote the record's
// bytes at `out` itself (the base level's real records while a slot's are in EE memory)
bool level_slots_save_record(uint32_t list, int32_t index, uint32_t e, uint32_t out);

// orig: (none) — enhancement: save_block_read read level `index`'s block of `list` into the game: EE memory holds the save's records
void level_slots_block_read(uint32_t list, int32_t index);

// orig: (none) — enhancement: a new game (the disc's default save): no level's progress, none carried over
void level_slots_new_game();

// orig: (none) — enhancement: our items for save<N>.pc (advanced.cpp's save_file_make): appended to `d`, their count returned
uint32_t level_slots_pc_items(std::vector<uint8_t>& d);

// orig: (none) — enhancement: save<N>.pc's item `id` (`size` bytes at `p`) read: true when it is ours
bool level_slots_pc_item(uint32_t id, const uint8_t* p, uint32_t size);

// orig: (none) — enhancement: a save's .pc read (advanced_save_loaded; before: level_slots_pc_reset): back on its level, or the
// planet prompt when that level's mod is not on
void level_slots_pc_reset();
void level_slots_save_loaded();
// orig: (none) — enhancement: the level mods' (and the sessions') items added to the save system's owners (save_system::item_owners_init)
void level_slots_items_owner_add();

// orig: (none) — enhancement: the Save and Load pages' planet of save slot `slot` (save_slot_planet_draw; `level` the slot's
// summary's level, the base level for a save made on a level mod's level): made on a level mod's level that is on, the text
// ids of its region and name in `ids` (true); made on one whose mod is off or missing, `level` set to the level it was flown
// from (where loading it lands, the planet prompt there)
bool level_slots_save_planet(int32_t slot, int32_t& level, int32_t ids[2]);
// orig: (none) — enhancement: the Save and Load pages' picture of save slot `slot` (menu_picture_update's slot picture; `img`
// the slot's summary's level): made on a level mod's level that is on, `img` set to a picture of ours (0x100 + its level
// slot: its build's map.img); made on one whose mod is off or missing, to the level it was flown from (that planet's)
void level_slots_save_picture(int32_t slot, int32_t& img);
// orig: (none) — enhancement: `img` is one of those pictures (the picture table has no entry for it)
bool level_slots_picture_id(int32_t img);
// orig: (none) — enhancement: the menu picture read (picture_read): when `img` is ours, its map.img made in `buf` (true)
bool level_slots_picture_read(int32_t img, uint32_t buf);
// orig: (none) — enhancement: `buf` holds one of ours (not packed: not to be unpacked); once
bool level_slots_picture_take(uint32_t buf);
// orig: (none) — enhancement: save<slot>.pc's bytes (src/game/enhance/advanced.cpp: the card's file next to save<slot>.bin),
// false when there is none
bool advanced_save_file_read(int32_t slot, std::vector<uint8_t>& out);

// orig: (none) — enhancement: once a frame of play (game_frame): the planet prompt opened when it waits
void level_slots_frame();

// orig: (none) — enhancement: testing: once per game frame (the host's frame loop): RAC1_LEVEL_SAVE_IMAGE's save images,
// RAC1_LEVEL_MAP_AT's ship's map
void level_slots_test_frame(uint64_t frame);

// (a session's sections, src/game/enhance/sections.h) the level's music table (its header's 15 words at +0x148: the sectors of
// the tracks the level's code plays): the current one read, another written, a game level's read from its header on the disc
// orig: (none) — enhancement
void level_music_words_get(uint32_t w[15]);
void level_music_words_put(const uint32_t w[15]);
bool level_music_words_of(int level, uint32_t w[15]);
// (the plugins' music_track, src/game/enhance/music_track.h) the current level mod's music_track `name` as a music table (its
// intro at 0, its loop at 1, as the mod's own music): false when the level is no level mod's or it has no such track
bool level_music_track_words(const char* name, uint32_t w[15]);

}  // namespace rac1

#endif
