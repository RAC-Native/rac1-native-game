#pragma once
// src/game/net/mp_screens.h - the game chat in RAC1 (docs/multiplayer-screens.md): the players as tiles beside the game with their screens in
// them. The engine has what it does (rac/ui/game_chat.h, rac/net/screen_share.h); here are its threads, the game's picture given to who
// watches and put beside the tiles, and the mouse. How it looks is mp_game_chat.cpp. Nothing of it reaches the simulation.
//
// Threads: the game's (screens_update and the choices) and the one that draws and reads the window's mouse (screens_present,
// screens_mouse), with a lock between them. The session's lock is only ever taken before it, never inside it.
#include <rac/ui/game_chat.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace rac1::mp {
using rac::ui::mp::ChatAct;
using rac::ui::mp::ChatItem;
using rac::ui::mp::ChatPerson;
using rac::ui::mp::GameChat;

// The game chat, held while the value lives: game_chat()->move(1, 0). (No net_play call while it is)
class ChatHold {
public:
    ChatHold();
    GameChat* operator->() const;
    GameChat& operator*() const;

private:
    std::unique_lock<std::mutex> lock_;
};
inline ChatHold game_chat() { return {}; }

struct ScreensSay {  // what is written beside the tiles, the game's thread's
    std::string about;        // the mode and the planet
    std::string code;         // the game's, for a host
    bool host_lacks = false;  // (screens_update's own) its version has no screens
    bool keyboard = false;    // the prompts: keys, or the pad's
    int place = -1;           // the member whose window is being placed
};
// each game frame: who is in the session, none: no session. A player who begins to share since the last one is put in `news`
void screens_update(const std::vector<ChatPerson>& people, ScreensSay say, std::vector<std::string>& news);
bool screens_clicked(ChatItem& item);  // what the mouse pressed (once): for GameChat::act
bool screens_low(uint8_t member);      // its window is in the lower half
// the windows' places, for multiplayer.txt; `changed`: since the last call, and nobody holds one now
std::string screens_layout(bool& changed);
void screens_set_layout(const std::string& s);

// the drawing thread, after the game's picture and before the pages: the picture given to who watches (it has no chat and no
// tiles on it), then put beside the tiles, then these. The window's size and the game's picture in it
void screens_present(int w, int h, int x, int y, int vw, int vh);
bool screens_beside();  // the game's picture is in a part of the window (any thread)
// where a part of the window's picture is now that the tiles have their room, in parts of the window: the game's own, or the pages'
struct ScreensPlace {
    float x = 0, y = 0, w = 1, h = 1;
};
ScreensPlace screens_game();
ScreensPlace screens_page();
// the window's mouse, 0 .. 1 across and down, while the cursor is free. true: it is over a tile, a window or the menu
bool screens_mouse(float x, float y, bool down);
bool screens_held();  // the mouse is moving or sizing a window
bool screens_any();   // a window is open over the game

}  // namespace rac1::mp
