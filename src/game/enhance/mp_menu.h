#pragma once
// src/game/enhance/mp_menu.h - multiplayer in the game's own menus (docs/multiplayer-menus.md 6, G1-G4). Not a port: the
// buttons and pages are built from the game's menu data, as the Exit button and New Game's windows are (exit_menu.cpp,
// graphics.cpp). What they do is the multiplayer code's (src/game/net, built with RAC1_NET_LOBBY): it gives its functions
// through MpMenuHooks; without them (a build without multiplayer) nothing is added and the menus are as before.
#include <cstdint>

namespace rac1 {

// The pause menu's Multiplayer page (G4): this machine's state and the host's choice.
enum class MpMenuState : int32_t {
    kOff = 0,       // no session
    kTogether = 1,  // hosting, synced (two heroes)
    kFree = 2,      // hosting, free mode
    kGuest = 3,     // joined someone else's game: no choice, Leave only
};

struct MpMenuHooks {
    MpMenuState (*state)() = nullptr;  // (game thread)
    // the choice made in the page: 0 off (close to friends), 1 open together, 2 open free, 3 leave (a guest); applied by
    // the multiplayer code at its next game frame
    void (*choose)(int32_t choice) = nullptr;
};

// set once by the multiplayer code at start (mp_page.cpp)
void mp_menu_set_hooks(const MpMenuHooks& h);
bool mp_menu_available();

}  // namespace rac1
