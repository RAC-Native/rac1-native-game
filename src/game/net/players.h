#pragma once
// src/game/net/players.h - testing, a second Ratchet in the same world (docs/multi-hero.md, M1). Openly invented,
// off unless RAC1_MULTIHERO=2 is set (debug tools). Single player is unchanged without it: nothing here runs.
// RAC1_MULTIHERO=3 or 4 (docs/multi-hero-n.md): players 3 and 4 the same way, each an extra context run after player 2
// (RAC1_MULTIHERO_P3 / _P4 their pads; VIEW, HUD and KILL take 1..4). The network drives player 2 only for now.
//
// The game has one hero at fixed addresses. Player 2 is a context: a copy of every range of the swap list
// (docs/multi-hero.md section 9: the hero block, pad 1, the inventory, the cameras' words and the overlay words the hero's
// and the camera's updates change, from the M0 footprint) plus a second moby. Once per gameplay frame, after the camera's
// update (frame_stages.h, frame_extra_heroes), the context is exchanged with the canonical bytes (and the second moby's
// record with moby 0's), player 2's packet read into the pad, hero_frame_update and camera_update run, and the exchange
// made again: player 1 is back in place, player 2's state kept in the context. An exchange is its own inverse and runs in
// a fixed order, so the game stays deterministic (the lockstep's desync check still applies).
//
// Player 2 starts as a copy of player 1 (hero block, inventory), 1.5 units aside, when gameplay first runs on a level; at
// each level load (lvd::registry_loads) the second moby and the place are made again, the inventory kept.
// Online activity ownership and the live world pass are described in docs/net-player-activities.md.
//
// RAC1_MULTIHERO_P2 says where player 2's pad comes from:
//   idle (the default)  no input: player 2 stands
//   mirror              player 1's packet (both heroes move together)
//   pad[:<n>]           a gamepad, GLFW joystick n (default: the second gamepad present); the host's pad 1 leaves it out
//                       (host_input.h g_pads_reserved; players 3 and 4 the same with _P3/_P4: the third, fourth),
//                       so the keyboard or another pad drives player 1
// RAC1_MULTIHERO_VIEW=2 shows player 2's view: player 1's view is drawn first on every machine (the drawing feeds the
// simulation: it must be the same everywhere), then a second drawing with player 2's cameras exchanged in, under the
// frame layer of the EE journal; its packets are displayed, and its bytes are put back after the display
// (frame_stages.h frame_after_display). The moby updates count player 2's camera as a second place
// (g_extra_view_centre), so the mobys near player 2 live too.
// RAC1_MULTIHERO_ISOLATE=1 (testing, off by default): the seed and the moby records put back after player 1's drawing.
// RAC1_MULTIHERO_HUD=2 draws player 2's HUD (its hero, inventory and bolts exchanged in around hud_update); over the
// network =own (testing) has each machine draw its own player's (the HUD's own counters may then differ: multi-hero.md 14).
// RAC1_MULTIHERO_PLAYER_FILE=<file>: player 2 starts from that player part if it exists, and its part is written there
// every 600 frames (M3).
// Not yet (docs/multi-hero.md M2-M4): its own weapon mobys (the links are shared), enemies targeting
// player 2, deaths, the modern controls' look and aim for player 2.
// Refused with RAC1_HERO / RAC1_INVENTORY / RAC1_CAMERAS native (the exchange is on EE memory).
#include <cstdint>
#include <string>
#include <functional>
#include <vector>

namespace rac1::mp {

// what this code asks of the host's settings (the debug menu's today; docs/multiplayer-menus.md 5, U3): the game frames
// on the main thread ("Game update on its own thread" off), and with `speed_one` the game's speed 1. Online play and the
// extra views' drawings need them. Set by the debug tools (dev_menu.cpp); null: nothing changed
using HostFramesHook = void (*)(bool speed_one);
extern HostFramesHook g_host_frames;
// once per game frame, after it: reads the switches at the first call, prints the "[multihero]" lines
void players_frame(unsigned long long game_frame);
// the network's heroes (net_play.h, the Driver "two heroes"): players 2..`players` on (one per session slot after
// the host's, at most 4: docs/multi-hero-n.md N3), each driven by players_net_packet;
// `local_player` (1 the host, the guests 2..: its slot + 1) the view this machine draws. Call before the first played
// frame, on every machine, so that the extra players are placed at the same frame everywhere.
// `own`: each machine draws its own player's view and HUD unless RAC1_MULTIHERO_NET_VIEW / RAC1_MULTIHERO_HUD say
// otherwise (a drop-in game, docs/multiplayer-menus.md 5); false: player 1's unless they say "own"
void players_net(int local_player, int players = 2, bool own = false);
// synced mode's rules (docs/multiplayer-modes.md 11, S3): one inventory and bolts (S1) and the death countdown (S2, 600
// frames), unless RAC1_MULTIHERO_SHARED / RAC1_MULTIHERO_COUNTDOWN say otherwise. Every machine of a session alike:
// from the session's setting byte 4 (net_play_start), and the main menu's Local. Before the players are placed
// Shared mode (20 December 2026): one inventory and bolts for every player of a room, the countdown not
void players_items_shared(bool on, const char* why);
void players_synced_rules(bool on, const char* why);
// Run the world during online scenes. A story shot is shared, a manual
// conversation is personal. Only the script actor receives scripted movement.
void players_scene_play(bool on);
// F7, fifth part (docs/multiplayer-modes.md 15.17): false while a movie (game mode 1) in a room belongs to another player than
// this machine's: the host then does not show the movie's picture (the last world picture stays) nor mix its sound in. True
// otherwise (alone, a movie nobody's or this machine's player's). Readable from any thread
bool players_movie_mine();
// a room's movie shown (docs/multiplayer-modes.md 15.19): another player's movie shown on its object here: its latest picture
// (rgba, w x h; copied only when `serial` differs, which it then takes) and the point it is shown at (the world's). False: none
bool players_room_screen(std::vector<uint8_t>& rgba, int& w, int& h, float at[3], uint64_t& serial);
// a room's movie playing: its sound's gain here (1 this machine's player's own, else by the distance) and whether it is this
// machine's player's (shown whole). False: none. Readable from any thread
bool players_room_movie(float& gain, bool& mine);
// a player down in the countdown: the game frames until it is back (0: at the next check), -1 not down or no countdown
int players_down_left(int player);
// player `player`'s packet (2..) for the next gameplay frame (the 6 bytes of g_host_pad_packet's form)
void players_net_packet(int player, const uint8_t packet[6]);
// this machine's local player `local_index` (1..3; 0 is the host's own pad) over the network: its packet now, from its
// source RAC1_MULTIHERO_L<local_index + 1> (idle, mirror, walk, pad[:<n>]; default pad, the (local_index + 1)-th
// gamepad present, left out of pad 1), for its record (docs/multi-hero-n.md 13, N6)
void players_local_packet(int local_index, uint8_t packet[6]);
// after players_net: this machine's local players (game player numbers, its first first); two or more are shown
// in split screen (docs/multi-hero-n.md 13.2, N6 L2; RAC1_MULTIHERO_SPLIT=0: one view)
void players_net_split(const std::vector<int>& players);
// the main menu's Local (docs/multiplayer-menus.md 6, G3): `players` (2..4) on this machine from now on, in split screen
// (`layout`: 0 side by side, 1 top and bottom, 2 a 2x2 grid; three or four players always the grid), players 2..n each
// from the n-th gamepad present (G3b: chosen per player)
void players_local(int players, int layout);
// the main menu's Local chosen: the device that chose it is player 1's (players_local then gives the others the rest)
void players_local_chosen();
// the main menu: an earlier local split screen session ended (its players, the split, its rules), before the next game
void players_local_end();
// G3b (docs/multiplayer-menus.md): the local players on now (0 when the main menu's Local is not on), and each extra
// player's device (`player` 2..4): 1 the n-th gamepad present (the default), 2 the keyboard and mouse (left out of
// player 1's then), 3 + j GLFW joystick j (left out of player 1's). Set from any thread, taken at the next frame; a device
// another player had is swapped with it. players_device_listen: `player` takes the next device pressed (a key or mouse
// button, or a gamepad button; 10 s, 0 stops). Each extra player's gamepad lit in its colour where it can (DualSense /
// DualShock 4, rac::pad_lights)
// Player 1 has a device too: the one that chose Local in the menu. Players 2..n get the other gamepads in order, then the
// keyboard when player 1 plays with a gamepad; a player with none takes the first gamepad connected later. A gamepad
// stays its player's whatever else is connected. Player 1 also keeps what nobody has (a fifth pad, the keyboard).
int players_local_count();
int players_pad_player();
void players_device_set(int player, int device);
void players_device_listen(int player);
int players_device_listening();
int players_device(int player);
// drop-in (docs/multi-hero-n.md 14): the extra players' state the simulation reads outside EE memory, between two game
// frames (the host's, for a machine joining at that frame), and its taking on the newcomer (false: not understood)
std::vector<uint8_t> players_net_state(bool include_profiles = true);
bool players_validate_net_state(const std::vector<uint8_t>& state);
bool players_set_net_state(const std::vector<uint8_t>& state);
#if defined(__WIIU__)
// SessionFix::kRegionRanges as the play has it from the coming frame on: before a newcomer's state is taken and read, and before each
// tick's inputs. Going off (a machine without it joins), the ranges it brought back leave the contexts, as they are not in that machine's
// (`playing` false: the play over, from the next player placed)
void players_region_ranges(bool on, bool playing = true);
#endif
// every machine, at the join's tick: player `number` a newcomer's (a slot whose machine left starts over)
void players_net_rejoin(int number);
#if defined(__WIIU__)
// a player of the room without its hero on this level yet: until it has, the drawing's own bytes are the game's too, so none is left out here
bool players_draw_every_step();
// the picture's swap (frame_stages.h frame_view_swap) has another player's cameras and view block in place now
bool players_view_in_place();
#endif
// player `player`'s presence this tick (its record's presence bit, docs/multi-hero-n.md 11): absent after it was present,
// its machine left: its hero is retired at the next play frame, on every machine
void players_net_present(int player, bool present);
// before each game frame, once its packets are known (after net_game_frame): player 1's packet `packet` (the 6 bytes
// the game reads into pad 1) given to another player's menu (docs/multi-hero-n.md 12.19, S4): an extra player's Start in
// play opens the pause menu, which that player then drives until it is closed. Nothing unless extra heroes are on
void players_pad(uint8_t packet[6]);
// the gamepads read for game frames that run on the game thread (the main thread, before they start)
void players_pads_presample();
// player 2 is on
bool players_on();
bool players_quick_open();
// the player (1..4) whose hero `moby` (EE address) is now: moby 0 player 1's (in single player too), each extra
// player's own moby its number, and the items each hero's block names (its slots' mobys, moby_2: what it wears or
// holds) that hero's; 0 for any other (the skins, game/render/skins.h)
int players_hero_number(uint32_t moby);
// Drawing only. In special forms the active hero can be a level moby.
int players_active_hero(uint32_t moby);
// the player whose hero's record is at `moby` now, inside a hero's frame or the moby pass too, where another player's context may
// be in place (each exchange swaps moby 0's record with that player's); 0: not a hero
int players_hero_in_context(uint32_t moby);
uint32_t players_extra_moby(int number);  // player 2..4's own moby record's address (it holds player 1's while that player is in place); 0: not placed
// the player (1..4) whose context is in place now (g.upd_player: 1 between frames, in play; another's in a Vendor or scene it
// started, and in the moby pass); 1 when only one hero plays. With player N in place, moby 0 is N's hero (players_hero_number
// names moby 0 player 1's)
int players_in_place();
// another placed player (1..4, not the one in place) whose hero is in that form (Hero::form: 1 Clank alone, 2 Giant Clank),
// 0 for none; 0 when only one hero plays. Quartu's Giant Clank is one moby: a second hero must not board it
int players_other_in_form(int form);
// Co-op (one inventory, RAC1_MULTIHERO_SHARED / the synced rules): the weapon `item` (not the wrench, not a gadget or an
// item: the Gadgets and Items pages' ids) in another placed player's hand or asked for by it: the player (1..4), else 0.
// As in Deadlocked's co-op a weapon is one player's at a time; free again when that player changes weapon, dies or leaves.
// 0 when only one hero plays (single player unchanged) and in Shared mode (everyone picks freely)
// lower_in_hand: only a lower-numbered player with it in hand (two heroes holding one weapon, after a join, a respawn
// or two asks on one tick: the lower number keeps it, the other goes back to the wrench)
int players_weapon_holder(int item, bool lower_in_hand = false);
// Shared mode's raised ammo maximum (players.cpp, ammo_caps_update) never reaches a save: in `bytes` (the copy of `size`
// EE bytes from `ee`) each weapon's ammo above the game's own maximum is put back to it. Nothing with the game's maximum
void players_ammo_save_clamp(uint32_t ee, uint32_t size, uint8_t* bytes);
// before each game frame (net_game_frame): RAC1_MULTIHERO_DRAW_APART=check's pages opened again and its notes logged
void players_frame_begin();
// the desync check's hash while two heroes play over the network (net_play): the simulation's state only, without what
// the drawing writes (each machine draws its own view): the swap list's fixed ranges, player 2's context, the random seed,
// the moby records and the spawned mobys' pvars. Blind to the overlay's and the levels' other data (docs/multi-hero.md 12).
void players_range_dump(unsigned long long tick);  // (testing: RAC1_NET_RANGE_DUMP)
uint64_t players_sim_hash(std::vector<uint64_t>* parts = nullptr);  // (`parts`: each part's own hash too)
std::vector<std::string> players_sim_part_names();
// the moby records as they are now (`first` their EE address; empty: none), for RAC1_NET_DUMP_ON_DESYNC
std::vector<uint8_t> players_moby_bytes(uint32_t& first);
// testing (RAC1_NET_RING): the moby pass's collision queries charged to each moby's update, by tick (the next game frame is
// tick `tick`), and their printing for ticks from..to (index:count/class)
void players_query_tick(uint32_t tick);
void players_print_queries(uint32_t from, uint32_t to);
// the sim hash's parts printed ("[multihero] parts" line: each swap range of player 1 and 2, the seed, the mobys in 32
// groups, the pvars), so that two machines' logs show which part parted first
void players_log_parts(const char* why, unsigned long long frame);

// ---- the player part (docs/multi-hero.md M3): what a player brings into another's game and takes home ----
// (an `R1PP` file or message: the inventory's four pieces, the bolts, the health's most)
// this machine's own player's part, from the bytes in place (a guest calls it before the state transfer: its own game),
// or the one players_set_own_part chose
std::vector<uint8_t> players_own_part();
// U5 (docs/multiplayer-menus.md, "Choose your save"): the part save slot `slot` (0 .. 4) holds, read from this machine's
// saves (the card folder's save<N>.bin, or the r1s form's save<N>.r1s) without loading it: each section's bytes from the
// game list's record that holds its addresses (save_items.h); a section no record holds keeps the bytes in place. False,
// with `why`, when the slot has no readable save or no section was found
bool players_part_of_slot(int slot, std::vector<uint8_t>& out, std::string& why);
// the part this machine brings at its next join instead of the bytes in place (empty: the bytes in place again)
void players_set_own_part(const std::vector<uint8_t>& part);
// players_own_part() as a joining machine gives it: with `stay` (it was playing on this planet already in this session) its
// hero's place too, so that it is not taken to the planet's start (players.cpp arrive())
std::vector<uint8_t> players_own_part_joining(bool stay);
// free mode's rooms (docs/multiplayer-modes.md 14, F4b/F4c): this machine leaves a room and plays alone again, at a game
// frame boundary with player 1 in place. `keep` is this machine's own hero: 1 (the room's host) keeps player 1; an extra
// player's number takes player 1's place for good (its context and moby record exchanged in, as swap_player does, and
// left there). Every other hero (the old player 1's among them) is retired, the extra players dropped and the hooks off:
// the game is single player again, its own hero as the original's
void players_go_alone(int keep);
// whose Start opened the pause menu or the Vendor now: an extra player's number, else 1 (player 1's, the original's own)
int players_menu_player();
// F4c: the player that asked the ship's boarding this frame (0x15f630 set: the player whose context the asking moby update
// ran with), 0 when none; docs/multiplayer-modes.md 14.5
int players_boarder();
// F5b (docs/multiplayer-modes.md 15.3): `f` run with player `number`'s context in place (1: player 1's, as it is), at a
// frame boundary; the context put back after. The simulation's bytes only: the same on every machine that runs it alike
void players_run_as(int number, const std::function<void()>& f);
// player `number` (1..4) is placed and has its context (player 1 always)
bool players_placed(int number);
// a room's own menu (room_menu.h), in its copy of the memory: player `number`'s context (and its hero's moby record) written over
// player 1's, the players' own state as it is
void players_context_copy(int number);
#if defined(__WIIU__)
// where it writes, a place at a time: `f(at, size)`; for the player in place already, only what a menu changes of a player
void players_context_zones(int number, const std::function<void(uint32_t at, uint32_t size)>& f);
#endif
#if defined(__WIIU__)
// its hero is on this level: until then the block in place is another player's, and none of the places above is known
bool players_context_ready(int number);
#endif
bool players_private_menu_allowed(int number, int mode);
// F5b: Triangle would open a Vendor for player `number`'s hero now (vendor_reach, the Vendor's own test), read from its
// context (player 1's from memory), nothing written
bool players_hero_at_vendor(int number);
// the EE word at `at` as player `number` has it: its context's when the address is one of its own ranges, else the memory's.
// Between game frames; reads only
uint32_t players_word(int number, uint32_t at);
// this machine's player asked for a Vendor in the world since the last call: 1 at a Vendor, 2 with its PDA, 0 no
int players_vendor_asked();
bool players_part_valid(const std::vector<uint8_t>& part);
// player `player` (2..) starts from `part` (the network: on every machine, before the first played frame)
void players_set_part(int player, const std::vector<uint8_t>& part);
// where player 2's part is written (every 600 frames and on players_save_part)
void players_set_part_file(const std::string& path);
void players_save_part();
// RAC1_PLAYER_PART_APPLY=<file>: once in play, the part written over this machine's own player (the earnings taken home:
// the game's next save keeps them). Called once per game frame (dev tools); nothing when unset.
void players_part_apply(unsigned long long game_frame);
// whose view the drawing under way shows (split screen: each in turn; over the network this machine's; 1 otherwise)
int players_view_drawn();
}  // namespace rac1::mp
