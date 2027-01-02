#pragma once
// src/game/net/mp_page.h - the Multiplayer page (docs/multiplayer-menus.md 2 and 5, U4): a host-drawn overlay over the
// game, in the game's style (a dark rounded box, grey text), the same in both modes (docs/multiplayer-modes.md): it never
// stops the world itself. In the pause menu (game mode 3) Select (or F4) opens it; Select, F4 or Back closes it. While it is
// open the game's pad 1 reads idle, so the menu or the hero behind it does not move.
//
// What it shows, from the lobby (net_lobby.h) and the play (net_play.h):
//   - nobody connected: "Open to friends" (the game opened, two heroes, drop-in: friends join while it runs), and the
//     address to join (typed);
//   - hosting: the code (with a relay) and the LAN port, the players with their ping, Remove for each guest, "Close to
//     friends" (the session ended: the guests go on offline);
//   - a guest: the players, "Leave" (this machine goes on offline);
//   - the play's state line (waiting, going to the host's level, playing, out of sync).
// First form: drawn with Dear ImGui through the debug tools' frame (--debug-tools); the style of the game's own font and
// boxes comes later (multiplayer-menus.md 5, U4).
//
// Testing: RAC1_MP_PAGE_SCRIPT=<game frame>:<action>[,...] presses the page's buttons at game frames (headless too) (PC runs on Wayland
// cannot click): open, close, host (Open to friends), join:<address>, leave, kick:<member>.
// RAC1_SIM_CHAT=<game frame>:<text>[;...]: a line sent at that frame ("_": a space).
#include <cstdint>

#include <host/host_input.h>
#if defined(__WIIU__)
#include <rac/ui/mp.h>

#include <memory>
#include <string>
#include <vector>

namespace rac::net {
struct ScreenPicture;  // screen_share.h
}
#endif

namespace rac1::mp {

// the page shown
bool page_open();
// a page of this machine is open (the Multiplayer page, the room's pause or Vendor page): the host lets the mouse go so
// the page can be clicked (orig_main.cpp: the cursor not captured while true)
bool page_wants_cursor();
// the chat's Multiplayer panel has the mouse in the play (given back to the game when it closes), and the mouse itself, 0 .. 1 across
// and down the window: on the panel, or on the others' screens beside it. true: it was on one of them
bool page_quick_mouse();
bool page_mouse(float x, float y, bool down);
// a multiplayer lobby or game is on here (the lobby neither idle nor ended): with two windows on one PC each reads only the
// gamepads while focused (orig_main.cpp, RAC1_PADS). Updated at each game frame; any thread may read it
bool session_active();
// before each game frame, with the packet built for pad 1 (g_host_pad_packet) and the game mode (0x15f5c4): Select in the
// pause menu opens or closes the page; while it is open the packet is made idle
void page_pad(unsigned long long game_frame, uint8_t packet[6], int32_t game_mode);
// the chat alone, while a blocking loop of the game (a load, a movie) keeps page_pad from running
void page_held(unsigned long long game_frame, uint8_t packet[6], bool boot);
// the window's typed characters and keys (GLFW's callbacks, the main thread), for a text field of the game's menus: true
// while one takes them
bool page_typing();
void page_char(uint32_t codepoint, bool repeat = false);
void page_key(int key, int mods, const char* (*clipboard)());
// the players' chat (rac-engine rac/net/chat.h): its key (Controls > Chat, T) opens a line to write, Enter sends it, Escape
// leaves it. At each game frame, with the window's devices before the game reads them: the keys are the chat's while a line is
// written (the pad and the mouse stay the game's). `may_open` false: the keys are something else's now
void chat_keys(host_input::HostState& devices, bool may_open);
// what is said over the game (who joined, who paused, free mode's pause and Vendor), in the HUD's boxes and letters: called in
// the frame's 2D pass through g_frame_overlay_hook (frame_stages.h)
void page_overlay_draw();
// Composite the immutable host panel after the game picture, before screenshots.
void page_present(int w, int h, int x, int y, int vw, int vh);
// the menus' mouse while the game chat has a part of the window (mp_screens.h): where the menu is in it, x, y, width and height in parts of
// the window, and its canvas's (menu_pointer::view). false: where it always is
bool page_place(float (&view)[4], float& xscale);
bool screens_beside();
#if defined(__WIIU__)
bool page_present_due();  // (whether it has anything to draw)
// ((2026-12-28)) the chat for the GamePad's screen (ports/wiiu/game/wiiu_pad_chat.cpp), called on the thread that draws: what the game's thread gives the
// pages' own pane is kept for it too, and what is written there is said by the game's thread at its next frame
bool page_chat_on();           // a session with a chat is on
uint32_t page_chat_version();  // another number when there is something new to show
struct ChatPlayer {
    std::string name;
    uint8_t member;
    int slot;  // (0 .. 3: the colour)
    bool shares = false;  // their screen, for page_chat_watch
};
std::vector<ChatPlayer> page_chat_players();
std::vector<rac::ui::mp::Message> page_chat_since(uint64_t& said);  // the messages after the `said`th, which is moved past them
void page_chat_say(std::string text);
// one player's screen for the GamePad: asked for while its member is given here, small pictures; -1, as it begins: none, and nothing comes
void page_chat_watch(int member);
int page_chat_watched();
std::shared_ptr<const rac::net::ScreenPicture> page_chat_picture(int member);  // its last one, null while none has come
void page_chat_touch(bool there);  // a GamePad with the chat's button on its screen is there: what the hint of how to write says
#endif
void mix_menu_audio(int16_t* out, float* hp, int channels, int frames);
// inside the host's ImGui frame: the page, when open
void page_draw(bool tests);  // (tests: the debug tools are on, F4 opens it)

}  // namespace rac1::mp
