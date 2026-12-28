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
#if defined(__WIIU__)
void lobby_end();  // (the program's end: the game's threads are over, nothing asks for the lobby after it)
// A level read by the game's thread, which pumps nothing meanwhile: up to 9 s here, and after 5 s without a word both ends of a waiting room give it
// up. Between on and off a thread keeps the room's session going; what it is told stays in the lobby for the next lobby_frame
void lobby_aside(bool on);
#endif

// once per host frame, on the main thread: the lobby's update, the start alone of an opened game, the join again after a
// refusal for the level, and the play over the network once running (net_play_start, net_play_pump)
void lobby_frame();
// (set by lobby_frame; a game frame with none, as headless where no debug menu calls it, pumps it itself: mp_page.cpp)
extern bool g_lobby_pumped;
// the online settings' Allow Joining by Address (rac-engine online.md 9.34, LobbyConfig::by_address): off by default, the
// Multiplayer page's file keeps it; set_by_address puts it in the lobby being hosted too
extern bool g_by_address;
void set_by_address(bool on);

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

// What a machine says of itself in its build string (net_lobby.cpp build_string): shown on the list's rows before joining.
struct BuildInfo {
    bool known = false;  // false: a build before 0.9.1 ("rac1-devtools-lobby"), nothing of this known
    std::string version, disc, mods;  // "0.9.1"; "NTSC-U", "PAL 1.00", "PAL 2.00", "NTSC-J"; "none" or the mods' hash
};
BuildInfo parse_build(const std::string& build);
BuildInfo own_build();
std::string disc_label();                         // this run's disc, as above
bool disc_class_other(const std::string& disc);   // the handshake's x.disc:other (any disc but NTSC-U)
// the build string of the game this machine last joined from a list's row (mp_page.cpp join_pick), empty for a code or an
// address: what a refusal says of the host
extern std::string g_joined_build;
// a row of the online list this machine cannot play with, beyond what the engine sees (the same simulation): another
// region's disc outside Separate. 0.9.0's rows (no BuildInfo) are left to the handshake
bool row_other_disc(const std::string& mode, const std::string& build);
// a row's second line: "0.9.1  PAL 2.00  no mods", or what it lacks
std::string row_build_text(const std::string& build);

}  // namespace rac1::mp
