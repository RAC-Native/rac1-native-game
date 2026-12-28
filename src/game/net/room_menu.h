#ifndef RAC1_GAME_NET_ROOM_MENU_H
#define RAC1_GAME_NET_ROOM_MENU_H
// src/game/net/room_menu.h - free mode: the game's own pause menu in a room, for the player who opens it alone, the world
// going on (docs/multiplayer-modes.md 15.16). The menu runs on a copy of the game's memory made as it opens, on this machine
// only; what it changes of the game goes to the room's host and is done on every machine at one tick.
#include <cstdint>

namespace rac1::mp {

constexpr uint16_t kTripOffer = 0x107, kTripVote = 0x108;
// a flight to a level mod's level, or from one to its base level: the planet's number alone does not name these. id as kTripOffer's
// (the hero << 16 | the base level); value: the planet left (8 bits), then the voters (24 bits, the lead's), then the level's number
// (level_slots_current_key, 0 the game's own). In Co-op only while every machine has the rule "mod-state" (session_fix.h)
constexpr uint16_t kTripLevelOffer = 0x109;
constexpr int kSessionSlots = -1;
constexpr int kShipMap = 0xe;
constexpr int kVendorScreens = -2, kVendorPda = -3;  // the Vendor's screens (game mode 5): a Vendor's, the PDA's
constexpr uint16_t kMenuAction = 0x103;  // (0x100 .. 0x102 are free_vendor.h's and net_play.cpp's; net_play_room_action's kind: a word the menu changed; room_menu_apply)

// The menu of player `player` (this machine's) asked for; opened by the next room_menu_frame. False: not here (no such mode).
// `screen`: the game's menu_open screen, 0 the pause menu, 0xa the planet map (Select / R3)
bool room_menu_open(int player, int32_t screen = 0);
// asked for or open
bool room_menu_on();
bool room_menu_ready();  // open, or its first pad is here: the next room_menu_frame runs it
bool room_menu_in();     // its copy of the memory in place now (between room_menu_frame and _frame_end)
bool room_vendor_in();   // the same, and it is the Vendor's screens: the frame is theirs, not a menu's
// a kVendorAction of player `player` was done at the room's tick: the open Vendor shows the game's values again
void room_vendor_answer(int player);
// dropped, what it changed with it (a scene, the room's end)
void room_menu_drop(const char* why);
// this machine's pad for the menu, once a game frame (before the packet is made idle for the world)
void room_menu_pad(const uint8_t packet[6]);
// The main thread, before a host frame is prepared, the game's thread idle: the menu's updates, one a pad given. True: its
// memory is in place and the frame is the menu's, until room_menu_frame_end (after the frame is drawn)
bool room_menu_frame();
void room_menu_frame_end();
#if defined(__WIIU__)
bool room_menu_shown();        // open: the picture is the menu's, the world's steps are not drawn
bool room_menu_vendor();       // asked for or open, and it is the Vendor's screens
void room_menu_world_video();  // the world's code is about to use the GS's local memory: the world's in place
#endif
// Quit Game chosen by the room's host in the menu: once (the caller closes the room)
bool room_menu_quit_taken();
// a kMenuAction at the room's tick, on every machine alike
void room_menu_apply(uint32_t id, uint64_t value, unsigned long long game_frame);

}  // namespace rac1::mp

#endif
