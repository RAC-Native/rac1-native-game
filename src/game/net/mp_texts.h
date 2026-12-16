#pragma once
// src/game/net/mp_texts.h - the Multiplayer page's texts in the game's five languages (docs/multiplayer-menus.md U6).
//
// The language is the game's text language (0x15ed88: 0 English, 2 French, 3 German, 4 Spanish, 5 Italian; the
// Language page writes it), read each time; RAC1_MP_LANGUAGE=en|fr|de|es|it chooses one (testing). UTF-8, drawn by the
// page's font (Latin-1 covers the five). Openly invented (ADR 0003); only with -DRAC1_NET_LOBBY=ON.
#include <rac/net/lobby.h>

namespace rac1::mp {

// one id per text (mp_texts.cpp's table holds the five languages of each)
enum class Txt : int {
#define RAC1_MP_TXT(id, en, fr, de, es, it) id,
#include "mp_texts.inc"
#undef RAC1_MP_TXT
    kCount
};

// the text in the language now
const char* txt(Txt id);
// the language now: 0 English, 1 French, 2 German, 3 Spanish, 4 Italian
int txt_language();
// a lobby state's line (Not connected, Connecting ...)
const char* txt_state(rac::net::LobbyState s);
// a level's name (the planets keep their names in every language); the title screen's, -1 or past the last
const char* txt_level(int32_t level);
// why a lobby ended, for the player (online-ui.md 3's messages); nullptr when it needs no word (this machine left)
const char* txt_end(const rac::net::LobbyEnd& e);

}  // namespace rac1::mp
