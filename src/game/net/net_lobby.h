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

#include <rac/net/directory.h>
#include <rac/net/lobby.h>
#include <optional>

namespace rac1::mp {

// The online list (docs/multiplayer-menus.md 10): the games of this game open to everyone, kept by a RAC Native Network
// server (rac::net::Directory), and that server's relay for the codes. Asked only while the list is looked at, a game is
// opened or a code joined: nothing goes out before. RAC1_NET_SERVER=<address> chooses the server over the player's; empty,
// or a headless run without it: none.
struct NetworkView {
    bool off = false;             // (RAC1_NET_SERVER empty)
    rac::net::Directory::State state = rac::net::Directory::State::kConnecting;
    std::string name, message, problem;
    std::vector<rac::net::DirectoryGame> games;
    bool published = false;       // this machine's game is on the list
    std::string publish_problem;  // why it is not, when the server refused it
};
NetworkView network_look();              // the list as it is now, and looked at: asked again every few seconds meanwhile
bool network_join(const std::string& id);  // the list's game `id` joined; false: no longer there, or full, or another build's
void network_server_changed();           // p.server edited: the next look asks the new one
std::string network_server();            // the server in use, for the page

// this machine's lobby and what its pages edit (the names, the relay, the code and address typed, the host's options)
struct Lobby {
    std::unique_ptr<rac::net::LobbyModel> lobby;
    char name[rac::net::kMaxNameSize + 1] = {};
    char guest2[rac::net::kMaxNameSize + 1] = "Player 2";
    char game_name[64] = {};  // (the local network's list's; empty: the player's name)
    char relay[128] = {};
    char code[192] = {};    // (a game of the online list: its code with its relay, "K7QM-2XA@host:port")
    char server[256] = {};  // the online list's server, as typed; empty: the project's (rac::net::kDefaultDirectory)
    bool listed = false;    // this machine's open game is on the online list, for anyone to join; else friends with its code
    char address[128] = {};
    std::optional<rac::net::HostKey> address_key;  // the host's at that address, when the online list gave it: nobody else is accepted
    int max_players = 4;
    bool lan = true, use_relay = true, pause = true, ready = false;
    bool drop_in = true;    // the sessions offer drop-in (a joiner may join a running game; RAC1_NET_DROP_IN=0: off)
    bool open_now = false;  // "Open this game": the host starts alone at once, friends drop in (multiplayer-menus.md U1)
    bool open_free = false; // "Open to friends" in free mode (each their own game, progress shared: driver 3) instead of
                            // together (two heroes, driver 2) (multiplayer-menus.md U5)
    bool open_independent = false;  // with open_free: the independent form, nothing shared (multiplayer-modes.md 16)
    int rejoin = 0;         // how this machine last joined (1 the address, 2 the code): joined again the same way once on
                            // the host's level, after a refusal for its level (multiplayer-menus.md U2)
    // (the server's relay not known yet: a game to open or a code to join waits for its answer, a few seconds at most)
    enum class Wait { kNo, kOpen, kCode } wait = Wait::kNo;
    uint64_t wait_until = 0;
    // the lobby before the game (the main menu's Lobby page, docs/multiplayer-menus.md 11): hosted or joined from there and
    // not playing yet; its Start chosen (the host), or seen (a guest: going to the host's level); the level the host's
    // game starts on; when a host in play stops waiting for who is not there
    bool room = false, starting = false;
    int32_t room_level = 0;
    uint64_t room_until = 0;
    int32_t room_to = -1;         // (a guest: the level it is going to)
    std::string waiting;          // who the start waits for, said over the picture (empty: nobody)
    uint32_t waiting_drawn = 0;   // (lobby frames since those words last changed: the picture held has them in)
    uint32_t tag = 0;  // this machine's open game, the same on the local network and on the online list (one row for both)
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
// the Lobby page's host: the same, the game not started: the players come in first. room_start: its Start, the host's game
// loading from now on (false: a guest is not ready); the play starts in lobby_frame once everybody is there
void open_room(Lobby& p, int32_t level);
bool room_start(Lobby& p);
// the guest's: what the host's game is (false: no word yet); its `level` starts on, whether it has chosen Start
struct RoomSettings {
    int driver = 2;
    bool independent = false, starting = false;
    int32_t level = -1;  // (the level it starts on, -1 not said)
    int32_t go = -1;     // (the level it is on now: the guests go there; -1 not yet)
};
bool room_settings(const Lobby& p, RoomSettings& out);
// a game of the local network's list: its name, and its tag ("" / 0 none)
std::string lan_name(const rac::net::LanServer& g, uint32_t* tag = nullptr);
// "Join address": the address in p.address joined (drop-in as p.drop_in)
void join_typed_address(Lobby& p, const std::optional<rac::net::HostKey>& key = std::nullopt);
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
