#pragma once
// src/game/net/mp_game_chat.h - how the game chat looks in RAC1: the tiles, the screens in them, the windows over the game and the menu.
// It only draws, on the drawing thread, from what it is given, on a canvas 448 high and as wide as the window's shape makes it. What
// each thing does is the engine's (rac/ui/game_chat.h): a box the mouse may press is given with hit(), and nothing else is decided here.
#include "mp_painter.h"
#include "mp_screens.h"

#include <functional>

namespace rac1::mp {

struct GameChatPicture {
    const GameChat& chat;    // view(), bar(), choices(member), settings_now(), windows()
    const ScreensSay& say;
    bool marks = false;      // the mouse is about: a window shows its cross and its corner
    // a member's screen as a texture, w x h pixels of it used; none yet: null
    std::function<std::shared_ptr<const gs::TexImage>(uint8_t member, int& w, int& h)> picture;
};
void game_chat_draw(HdPainter& paint, const GameChatPicture& p);

// a box the mouse may press, and what it does (HdPainter's targets hold a number)
int chat_action(ChatItem item);
ChatItem chat_item(int action);

}  // namespace rac1::mp
