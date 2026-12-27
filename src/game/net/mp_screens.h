#pragma once
// src/game/net/mp_screens.h - the players' screens shown to each other (docs/multiplayer-screens.md): this machine's picture given to
// those who watch it, and the others' in windows over the game. The engine does the work (rac/net/screen_share.h, rac/screen); here are
// the choices, the windows' drawing and the mouse on them. Off until the player shares; nothing of it reaches the simulation.
//
// Threads: the game's (screens_update and the choices, from page_pad) and the one that draws and reads the window's mouse
// (screens_present, screens_mouse): a lock of this file's own between them.
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace rac1::mp {

struct ScreensNow {  // as of the last game frame
    bool offered = false;    // this build and the host have it, and a session is on
    bool host_lacks = false; // a session is on and its host has not
    bool sharing = false;
    int watchers = 0;        // of this machine's screen
    std::vector<uint8_t> shared;   // members that share
    std::vector<uint8_t> watched;  // those this machine watches
};

// each game frame: the session's state, `names` by member and player colour (0 .. 3), the windows opened and closed with it.
// A member that begins to share since the last one is put in `news`
struct ScreenPerson {
    uint8_t member = 0;
    int colour = 0;
    std::string name;
};
const ScreensNow& screens_update(std::vector<ScreenPerson> people, std::vector<std::string>& news);
void screens_share(bool on);
void screens_watch(uint8_t member, bool on);
bool screens_watched(uint8_t member);
bool screens_shared_by(uint8_t member);
// the windows by the pad or the keyboard: moved and sized in the menus' units (448 the window's height)
void screens_move(uint8_t member, float dx, float dy);
void screens_grow(uint8_t member, float dh);
void screens_corner(uint8_t member);
bool screens_low(uint8_t member);  // its window is in the lower half
void screens_mark(int member);  // the window being placed (-1: none), drawn with its marks
// the windows' places, for multiplayer.txt; `changed`: since the last call, and nobody holds one now
std::string screens_layout(bool& changed);
void screens_set_layout(const std::string& s);

// the drawing thread, after the game's picture and before the pages: the picture given to who watches (it has no chat and no
// windows on it), then the windows. The window's size and the game's picture in it
void screens_present(int w, int h, int x, int y, int vw, int vh);
// the window's mouse, 0 .. 1 across and down, while the cursor is free. true: it is a window's
bool screens_mouse(float x, float y, bool down);
bool screens_held();  // the mouse is moving or sizing one
bool screens_any();  // a window is open

}  // namespace rac1::mp
