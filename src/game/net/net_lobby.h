#pragma once
// src/game/net/net_lobby.h - the multiplayer's lobby, the one this machine has: hosting, joining, opening the running
// game to friends (drop-in), joining again after a refusal for the level (U2), and starting the play over the network
// once the lobby runs (net_play.h). Over rac-engine's rac::net::LobbyModel (docs/online-ui.md). Moved out of the debug
// tools' Online tab so the game's Multiplayer pages use the same lobby (docs/multiplayer-menus.md 5, U4). Openly
// invented (ADR 0003); only with -DRAC1_NET_LOBBY=ON.
// The lobby itself is the engine's (rac/net/game_lobby.h, its docs/net-game.md): here is what RAC1 gives it, and its old names.
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <rac/net/game_lobby.h>

namespace rac1::mp {

// The online list (docs/multiplayer-menus.md 10): the games of this game open to everyone, kept by a RAC Native Network
// server (rac::net::Directory), and that server's relay for the codes. Asked only while the list is looked at, a game is
// opened or a code joined: nothing goes out before. RAC1_NET_SERVER=<address> chooses the server over the player's; empty,
// or a headless run without it: none.
using NetworkView = rac::net::DirectoryView;
using Lobby = rac::net::GameLobby;
using RoomSettings = rac::net::GameSettings;

// the lobby (made at the first call: the player's name from RAC1_NET_NAME or the OS user, the relay from RAC1_NET_RELAY)
Lobby& lobby();

// once per host frame, on the main thread: the lobby's update, the start alone of an opened game, the join again after a
// refusal for the level, and the play over the network once running (net_play_start, net_play_pump)
void lobby_frame();
// (set by lobby_frame; a game frame with none, as headless where no debug menu calls it, pumps it itself: mp_page.cpp)
extern bool g_lobby_pumped;

// the pieces the debug tools' tab and its scripted lobby also use
uint64_t now_us();
bool drop_in_env();  // (RAC1_NET_DROP_IN set and not 0)
// settings_of's `driver` for free mode's independent form (byte 0 3, byte 3 1: multiplayer-modes.md 16)
constexpr int kIndependentDriver = 4;
// the game settings' bytes (rac::net::GameSettings); without `drop_in`: RAC1_NET_DROP_IN set and not 0. The scripted runs'
// heroes keep synced 0 (RAC1_NET_SYNCED=1: 1) so their switches stay the variables'
std::vector<uint8_t> settings_of(int driver, bool drop_in);
std::vector<uint8_t> settings_of(int driver);
rac::net::LobbyConfig lobby_config(const char* relay, bool drop_in);
rac::net::LobbyConfig lobby_config(const char* relay);

}  // namespace rac1::mp
