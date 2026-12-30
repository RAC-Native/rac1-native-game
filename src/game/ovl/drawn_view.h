#pragma once
#include <cstdint>
#include <cstdlib>
// orig: (host) the Wii U: what the game's last drawing saw of the memory that is put back after it in a game of several players. There the
// drawing's writes into the camera ranges are dropped, so that every machine's memory stays the same whichever view it draws (players.cpp
// cameras_keep), the zones seen from the camera among them, and the fog is player 1's again. The passes read them inside the drawing; the
// engine's world on the Wii U is made after it, and with the memory's own zones - those of before the game - its ground was missing
namespace rac1 {
struct DrawnView {
    uint8_t zones[0x80] = {};  // 0x173d00, as zones_update left them
    uint32_t fog[7] = {};      // 0x16cc60: the line's four words, the colour's three
    bool zones_on = false;
    bool fog_on = false;       // (another player's view drawn: in one's own the memory's is right)
};
inline DrawnView g_drawn_view;
// RAC1_WIIU_ROOM_PICTURE without its bit 2 (testing): the memory's, as before
inline bool drawn_view_used() {
    static const bool on = std::getenv("RAC1_WIIU_ROOM_PICTURE") == nullptr || (std::atoi(std::getenv("RAC1_WIIU_ROOM_PICTURE")) & 4) != 0;
    return on;
}
}  // namespace rac1
