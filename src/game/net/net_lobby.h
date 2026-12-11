#pragma once
// src/game/net/net_lobby.h - the multiplayer's lobby, the one this machine has: hosting, joining, opening the running
// game to friends (drop-in), joining again after a refusal for the level (U2), and starting the play over the network
// once the lobby runs (net_play.h). Over rac-engine's rac::net::LobbyModel (docs/online-ui.md). Moved out of the debug
// tools' Online tab so the game's Multiplayer pages use the same lobby (docs/multiplayer-menus.md 5, U4). Openly
// invented (ADR 0003); only with -DRAC1_NET_LOBBY=ON.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <rac/net/lobby.h>

namespace rac1::mp {

// this machine's lobby and what its pages edit (the names, the relay, the code and address typed, the host's options)
struct Lobby {
    std::unique_ptr<rac::net::LobbyModel> lobby;
    char name[rac::net::kMaxNameSize + 1] = {};
    char guest2[rac::net::kMaxNameSize + 1] = "Player 2";
    char game_name[64] = "rac1 test";
    char relay[128] = {};
    char code[64] = {};
    char address[128] = {};
    int max_players = 4;
    bool lan = true, use_relay = true, pause = true, ready = false;
    bool drop_in = true;    // the sessions offer drop-in (a joiner may join a running game; RAC1_NET_DROP_IN=0: off)
    bool open_now = false;  // "Open this game": the host starts alone at once, friends drop in (multiplayer-menus.md U1)
    bool open_free = false; // "Open to friends" in free mode (each their own game, progress shared: driver 3) instead of
                            // together (two heroes, driver 2) (multiplayer-menus.md U5)
    bool open_independent = false;  // with open_free: the independent form, nothing shared (multiplayer-modes.md 16)
    int rejoin = 0;         // how this machine last joined (1 the address, 2 the code): joined again the same way once on
                            // the host's level, after a refusal for its level (multiplayer-menus.md U2)
    int driver = 0;  // the game's setting byte 0: 0 the host's pad steers, 1 co-pilot, 2 two heroes (net_play.h)
    std::string last_event;
};

// the lobby (made at the first call: the player's name from RAC1_NET_NAME or the OS user, the relay from RAC1_NET_RELAY)
Lobby& lobby();
// once per host frame, on the main thread: the lobby's update, the start alone of an opened game, the join again after a
// refusal for the level, and the play over the network once running (net_play_start, net_play_pump)
void lobby_frame();
// (set by lobby_frame; a game frame with none, as headless where no debug menu calls it, pumps it itself: mp_page.cpp)
extern bool g_lobby_pumped;
// "Open this game": hosting with two heroes, drop-in, up to 4, started alone at once (friends join the running game)
void open_this_game(Lobby& p);
// "Join address": the address in p.address joined (drop-in as p.drop_in)
void join_typed_address(Lobby& p);
// "Join code": the code in p.code joined
void join_typed_code(Lobby& p);

// the pieces the debug tools' tab and its scripted lobby also use
uint64_t now_us();
bool drop_in_env();                                               // RAC1_NET_DROP_IN set and not 0
std::vector<uint8_t> settings_of(int driver, bool drop_in);      // the game settings: byte 0 the driver, byte 1 drop-in, byte 2 enhancements off
std::vector<uint8_t> settings_of(int driver);                    // (drop-in from RAC1_NET_DROP_IN)
bool drop_in_of(const std::vector<uint8_t>& gs);
// settings_of's `driver` for free mode's independent form (byte 0 3, byte 3 1: multiplayer-modes.md 16)
constexpr int kIndependentDriver = 4;
bool independent_of(const std::vector<uint8_t>& gs);
std::vector<uint8_t> settings_of(int driver, bool drop_in, bool synced);  // (byte 4: synced mode's rules, S3)
bool synced_of(const std::vector<uint8_t>& gs);
rac::net::LobbyConfig lobby_config(const char* relay, bool drop_in);
rac::net::LobbyConfig lobby_config(const char* relay);

}  // namespace rac1::mp
