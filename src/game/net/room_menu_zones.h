#pragma once
#include <cstdint>

// The EE memory of a player's own menu over the network (room_menu.cpp), where the machine cannot hold a second whole memory aside and
// exchange the two twice a frame (ee_ram_aside_*: a pointer's exchange on a PC, 0.8 s of copying on the Wii U). The places a menu writes are few:
// they are listed (kMenuWrites), kept twice, and only they change places. The menu's own chain, its texts' pages and the picture it draws over go
// to buffers that are nobody else's, not to the world's two chain buffers.
//
// RAC1_ROOM_MENU_ZONES=1 is this way on a PC (testing), RAC1_ROOM_MENU_CHECK=1 compares the whole memory before each visit of the menu
// with the memory after it and names what the list lacks.
namespace rac1::mp {

bool room_zones();                 // is it this machine's way?
bool room_zones_take(int player);  // the menu's bytes: the world's as they are now, in place from here on
void room_zones_begin(bool vendor);           // (after the player's context is in place)
bool room_zones_swap();            // the menu's and the world's exchanged; false: another level's memory
void room_zones_drop();
bool room_zones_own(uint32_t at);  // is it in the menu's own buffers? (no part of the world's state: net_play.cpp)

}  // namespace rac1::mp

namespace rac1 {
// the mobys moved now are not the world's: its grid is left alone (ovl_24_25.cpp moby_grid_move64)
extern bool g_moby_grid_apart;
}  // namespace rac1
