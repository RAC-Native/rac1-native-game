// What the GamePad's screen shows while an online game with a chat is on (2026-12-28): the chat - its lines, and a keyboard for the finger -, the game's
// picture, the screen of a player who shares theirs, or the debug menu. A small button in the screen's corner goes from one to the next; the chat comes
// first where the debug menu was shown. A shared screen is asked for when it is gone to, and no longer when it is left: until then nothing of it comes.
// Without a session the GamePad is as it was. Host code, on the thread that draws. RAC1_WIIU_PAD_CHAT=0: off.
//
// The chat's picture is drawn when something in it changes, a shared screen when its next picture has come, not every frame: between two of them the
// GamePad's colour buffer holds it.
#ifndef RAC1_WIIU_PAD_CHAT_H
#define RAC1_WIIU_PAD_CHAT_H

#include <gx2/texture.h>

#include <cstdint>

namespace rac1 {

enum class PadScreen { kGame, kChat, kWatch, kDebug };
// each host frame, before the GamePad's picture: its touches read; false: no online game with a chat
bool pad_chat_input(uint64_t game_frame);
PadScreen pad_chat_screen();
bool pad_chat_due();    // something in the chat's picture is another one, or a shared screen's next picture has come
bool pad_chat_whole();  // all of it: the colour buffer to be cleared first
void pad_chat_draw();   // that, on the GamePad's colour buffer (bound; the rest of the picture stays as it is there)
// kWatch: the shared screen's last picture, to go under pad_chat_draw's (null: none yet), and its corners for wiiu_gfx.cpp's quad_draw, its shape kept
const GX2Texture* pad_chat_picture(float (&corners)[16]);
// the button over the picture there: its texture (null: no memory for it) and its corners for wiiu_gfx.cpp's quad_draw
const GX2Texture* pad_chat_button(float (&corners)[16]);
void pad_chat_shutdown();  // its textures freed, the GPU idle

}  // namespace rac1

#endif
