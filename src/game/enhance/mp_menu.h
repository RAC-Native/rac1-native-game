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

// The main menu's Lobby page (docs/multiplayer-menus.md 11): what it shows now, in this player's language and the menus'
// letters. Rows 0..3 the players, row 4 what this player does (the host's Start, a guest's Ready).
struct MpLobbyView {
    char title[32] = {};
    char rows[5][64] = {};
    char help[160] = {};
    bool go = false;       // Cross on row 4 starts the host's game (a guest's comes by itself)
};

// The main menu's on-screen keyboard (docs/multiplayer-menus.md 11), what it shows now: the keys' rows (empty with a real
// keyboard, which types by itself) with the cursor on them, and the text so far
struct MpKeysView {
    char title[32] = {};
    char text[64] = {};
    char rows[4][16] = {};
    int32_t row = 0, column = 0;
    char help[160] = {};
};

enum class MpSurface { None, Main, Online, Host, Browser, Room, Pause, Game, Local, Split, Settings, Players, Controllers };
bool mp_menu_surface(uint32_t ms);
void mp_menu_pointer(uint32_t action);

struct MpMenuHooks {
    void (*surface)(MpSurface screen, int row, uint32_t owner) = nullptr;
    void (*pointer)(uint32_t action) = nullptr;
    int (*host_mode)(int original) = nullptr;

    MpMenuState (*state)() = nullptr;  // (game thread)
    // the choice made in the page: 0 off (close to friends), 1 open together, 2 open free, 3 leave (a guest); applied by
    // the multiplayer code at its next game frame
    void (*choose)(int32_t choice) = nullptr;
    // the pause page's Reload level (a stuck game, 22/12): this planet loaded again for everyone in the game (the chat's /reload)
    void (*reload)() = nullptr;
    // the main menu's Multiplayer > Online (G2): host (together, free or independent: the game opened to friends at the first frame
    // in play), or join (the Multiplayer page opened on the title: recent, LAN, code, address), bringing the save `slot`'s
    // player (title_save; -1 a new player); title_single: alone, whatever was chosen before
    void (*title_single)() = nullptr;
    void (*title_save)(int32_t slot) = nullptr;
    void (*title_host)(int32_t mode) = nullptr;  // (0 together, 1 free, 2 independent: multiplayer-modes.md 16)
    void (*title_join)() = nullptr;
    // the main menu's Multiplayer > Local (G3): `players` (2..4) on this machine, the split `layout` (0 side by side,
    // 1 top and bottom, 2 a 2x2 grid), from the game about to start
    void (*local_setup)(int32_t players, int32_t layout) = nullptr;
    // the main menu's Join page (G6): the games to join, at most `max`: each one's name in `names` (64 bytes each), its
    // kind in `kinds` (0 a recent game, 1 one on the local network, 2 one of the online list); their count (the local
    // network and the list looked at from the first call). join_pick: the i-th of the last list joined
    int32_t (*join_games)(char (*names)[64], int32_t* kinds, int32_t max) = nullptr;
    void (*join_pick)(int32_t i) = nullptr;
    // the Join page's first row while there is nothing to join: what is being looked for, or why there is nothing (its name
    // in `name`, 64 bytes, its help in `help`, 160); false: no such row
    bool (*join_note)(char* name, char* help) = nullptr;
    // the Lobby page: read at each of its frames (also how the multiplayer code knows that the page is still shown); Cross on
    // row `row`, or -1: this player's own game starts now, the page left for good; -2: square, the code copied;
    // -3: the page about to be left, true when it stays (the host asked first whether to close a lobby with others in it)
    void (*lobby)(MpLobbyView* out) = nullptr;
    // (true: the host's Start is taken, its game starts)
    bool (*lobby_press)(int32_t row) = nullptr;
    // the pause menu's Quit Game confirmed: true when it is a guest's, who leaves the host's game instead
    bool (*quit)() = nullptr;
    // the on-screen keyboard: opened (a code or an address to type); read at each of its frames, after the pad's buttons of
    // that frame (0x10 triangle, 0x40 cross, 0x80 square, 0x800 start, 4 / 8 L1 / R1, 0x1000.. up right down left): 0 it goes
    // on, 1 typed and taken (the Lobby page next, or Settings again), 2 back, 3 refused (a sound)
    // (what it is for: 0 a game to join, 1 this player's name, 2 the online list's server, 3 the relay)
    void (*keys_open)(int32_t what) = nullptr;
    int32_t (*keys_frame)(uint32_t pressed, MpKeysView* out) = nullptr;
    // the Settings page (Online): its title (row -1, `name` alone) and rows 0..2, as keys_open's 1..3, with what each is now
    void (*settings_text)(int32_t row, char* name, char* help) = nullptr;
    // the Settings page's row 3: Allow Joining by Address (rac-engine online.md 9.34). `set` 0 / 1 chooses, -1 only reads
    int32_t (*by_address)(int32_t set) = nullptr;
    // the Online page's last row: a game opened from here is on the online list (1: anyone joins) or not (0: friends, with
    // its code). `set` 0 / 1 chooses, -1 only reads; -1 back: no online list here, no row
    int32_t (*listed)(int32_t set) = nullptr;
    // the pause menu's Controllers page (G6, G3b): the players on this computer (0 when Local is not on); player n's
    // (2..) device: -1 listening for a press, 1 the next free gamepad, 2 the keyboard and mouse, 3 + j gamepad j (its
    // name in `pad`, `size` bytes); and its listening for the next press
    // (together over the network, G4) the pause menu is the world's: the same on every machine, driven by whoever opened
    // it. Its rows are then the same three everywhere (the sim runs them), each machine showing its own role's words;
    // `choose` gets the row and acts only where the Cross was this machine's
    bool (*shared)() = nullptr;
    // the pause menu's Players page (G6): slots 1..4's rows ("P1 name", 12 letters at most; empty: no one) and the game's
    // code ("" when none) in `code` (`size` bytes); and Cross on row `slot` (0..3): the host removes that slot's player
    // (only where the Cross was this machine's, when the menu is the world's)
    void (*net_players)(char (*rows)[64], char* code, int32_t size) = nullptr;
    void (*net_remove)(int32_t slot) = nullptr;
    int32_t (*local_players)() = nullptr;
    int32_t (*device)(int32_t player, char* pad, int32_t size) = nullptr;
    void (*device_listen)(int32_t player) = nullptr;
};

// set once by the multiplayer code at start (mp_page.cpp)
void mp_menu_set_hooks(const MpMenuHooks& h);
bool mp_menu_available();
// a place of 0x80 bytes of EE memory for a text drawn now, kept empty otherwise (mp_page.cpp's messages over the game)
uint32_t mp_menu_overlay_text();
// a game joined is over: the pause menu asks whether to keep its progress at its next showing (12); still to be asked
void mp_menu_left(bool on);
// the game left for the main menu at once, as the pause menu's Quit Game does
void mp_menu_quit_game();
bool mp_menu_left_asking();

}  // namespace rac1
