// Bug Fixes (main menu > Options > Bug Fixes, beside Advanced; an enhancement; docs/advanced.md "Bug Fixes"): small fixes
// of the original game's own bugs, the ones no later build of the game fixed (those are 1.02 Fixes, fixes102.h). Each
// fix is a row of its own, Off / On, off by default: with every row off the game runs as the original, byte for byte. A
// global setting, kept in the preferences only (advanced_options.txt, one `bugfix_<name> 0|1` line per fix), never with
// a save; changed on the main menu only, so a playthrough sees it from its start.
//
// The page is built as the Mods page (mods_menu.h): a copy of the Camera page with its settings widget in the tall box
// and a copy of the Options help label (each row's help under it). Its EE block BFX (0xf1000..0xf2000) is the Advanced
// block's free second half (advanced.cpp: ADV 0xf0000..0xf1000 used), its text ids 0x7b00.. (below the Exit page's
// 0x7c00..).
//
// The fixes (their numbers for RAC1_BUG_FIXES):
// - 1: Rilgar's hoverboard race: quitting from its results screen (game mode 4, kind 0: cross, screen_update 0x202aa0)
//   brings the planet's music back. The original's code never switches back there (the race organiser, class 918
//   L5:0x316ab8, does it only for the race's other endings, its states 1 and 2), so the race's track kept playing on
//   the planet. The fix makes the call those endings make, the level's music routine L5:0x28f5c8 with (0, 8): the
//   level's track 0 (its music) as the next track, faded over through the track 8.
// - 2: the Hydrodisplacer's faucets (class 0x155) no longer lose Ratchet (#131). In the faucet's states 0x38..0x3a the
//   hero is pulled onto the faucet's origin (the ride, 0x217970 block 0x21969c and the levels' own builds of it); coming
//   from the side away from zero the position, rounded toward zero, lands exactly on that origin, and where an edge of
//   the faucet's collision passes through it (Rilgar's first faucet, Hoven's first) the ground probe misses both
//   triangles: the hero drops 0.06 onto the floor, leaves the ride, and the Hydrodisplacer's hand waits for him on a
//   faucet (0x2df9a0), so the faucet does nothing more until he steps on it again or the item is drawn again (oracle
//   batch 330 shows the original code doing it). The fix keeps the hero one float step short of the origin on the side
//   toward zero, where the pull stops (as it does coming from that side), before the hero's update.
// - 3: a state forced on Ratchet in the Hologuise kept (#193). Taking the disguise off for a state it does not have
//   (hero_set_state 0x2223f8: the mode 3 left, hero_mode3_exit) sets a state of its own over the one asked for, so Rilgar's
//   hoverboard race, started in the Hologuise, has him off the board. The 1.02 build puts the state asked for back
//   (0x222d60): its change, which 1.02 Gameplay's fix 13 made with the rest of its Hologuise changes, is this row's alone.
// - 4: the final boss's music. Veldin's finale has one music zone (the sound emitter 62, type 6, L18:0x306fe0), which starts
//   the level's second song (track 2) as the hero leaves it through its +x side. The North American data have it at
//   (533.6, 630.6, 108.1), across the east edge of the fight's first arena; both PAL discs (1.00 and 2.00) moved it to its
//   south-west edge, (498.2, 607.8, 109.7), turned to face out of the arena: the only change to it, the code is the same.
//   The fix tests the hero against the PAL zone where the data have the North American one.
// - 5: what is seen far away keeps moving (#192). The game updates a moby while its 4:3 picture shows it (+0x31, the draw
//   loop's) or the camera is within its update distance +0x30; its own pictures show nothing else. The widened view and the
//   level of detail's longer draw distances do: there a moby stood still, an enemy hit from afar half way through its death
//   until the camera came near. The fix updates those too (mrp_lod_moby_seen). Not the original's bug: our picture's.
#ifndef RAC1_GAME_ENHANCE_BUG_FIXES_H
#define RAC1_GAME_ENHANCE_BUG_FIXES_H

#include <game/ovl/ovl_common.h>

#include <cstdint>
#include <string>

namespace rac1 {

enum : int { BUG_FIX_RACE_MUSIC = 1, BUG_FIX_FAUCET_RIDE = 2, BUG_FIX_HOLOGUISE_STATE = 3, BUG_FIX_BOSS_MUSIC = 4, BUG_FIX_FAR_MOBYS = 5 };

// orig: (none) — enhancement: fix `fix` on (its row, or RAC1_BUG_FIXES over it; never while every enhancement is off)
bool bug_fix_on(int fix);

// orig: (none) — enhancement: a preferences line of ours read (`bugfix_*`); false for the others
bool bug_fixes_pref_read(const char* name, const char* value);
// orig: (none) — enhancement: our preferences lines
std::string bug_fixes_prefs_text();

// orig: (none) — enhancement: the page (re)built, its parent the Options page `parent`; its address
uint32_t bug_fixes_page_install(uint32_t parent);
// orig: (none) — enhancement: the page's address (0 when it is not built: the pause menu, every enhancement off)
uint32_t bug_fixes_page();
// orig: (none) — enhancement: the id of the page's title (its Options entry)
int32_t bug_fixes_title_text();
// orig: (none) — enhancement: a text of the page's (0x7b00..), 0 for others
uint32_t bug_fixes_text(int32_t id);
// orig: (none) — enhancement: the settings widget (0x27ef00) changed `byte` (cross on a row); true when it was ours
bool bug_fixes_setting_changed(uint32_t byte);
// orig: (none) — enhancement: the settings widget `w`, its selected row `e`: the help label's index mirrored; left /
// right step our rows; true when a row was stepped
bool bug_fixes_settings_dpad(uint32_t w, uint32_t e, uint32_t pressed);

// orig: (none) — enhancement: fix 1, called where the results screen's cross quits (screen_update 0x202aa0, kind 0,
// step 2): on Rilgar, the level's music back
void bug_fixes_race_quit();

// orig: (none) — enhancement: fix 2, called before the hero's update (gameplay_frame 0x297f78): riding a faucet, the hero
// kept off its origin
void bug_fixes_faucet_ride();

// orig: (none) — enhancement: fix 4, the music zone at `at` (emitter_music_box_update L18:0x306fe0): true when it is the
// final boss's North American one and the fix is on, `local` then the hero's place `hero` in the PAL discs' zone
bool bug_fixes_boss_music_zone(const Vec4& at, const Vec4& hero, Vec4& local);

}  // namespace rac1

#endif
