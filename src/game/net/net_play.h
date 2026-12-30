#pragma once
// src/game/net/net_play.h - testing: rac1 played over the network from the Online tab's lobby (dev_net_lobby.h), with
// rac-engine's rac::net::Lockstep. Openly invented (ADR 0003); only with -DRAC1_NET_LOBBY=ON.
//
// rac1 has one hero. Every machine runs the whole game; only the players' pad records travel, and every machine plays each
// game frame with the same records, so the games stay the same (rac-engine docs/online.md 9.11). Who steers the hero is
// the lobby's choice ("Driver"): the host's pad (slot 0) alone, or every player's together (co-pilot: buttons pressed by
// anyone, each stick the one pushed furthest, the PC actions and the mouse summed). A second hero is game work, later
// (online-n0.md's table).
//
// The start: every machine must be on the same level. The game frames hold; the guest sends the hashes of its EE memory's
// pages, the host sends the pages that differ (with the native modules' state flushed into them: src/host/sim_state.h), the
// guest writes them and imports the modules' state; then both play from the same state. Sounds already playing and the
// renderer's caches are the host's own, as with the debug menu's Load state.
//
// The record (online-n0.md, 15 bytes): the pad's 6-byte packet (buttons as pressed bits, the sticks less 0x7f, so all
// zero is an idle pad: Lockstep's zero records before the first inputs and for a player who left), a flags byte (bit 0
// next item, bit 1 previous item), then look x, look y, aim x, aim y as int16 in 1/4096 rad. While online the game reads
// the quantised values on every machine, the local one included.
//
// Every 60 game frames each machine hashes its state (the game's 32 MB and the scratchpad); the host compares them and a
// mismatch shows in the tab (the tick and the machine). While online the game frames run on the main thread (the debug
// menu's "Game update on its own thread" is turned off) and the game's speed is 1. Close the debug menu while playing:
// with "pause when open" it holds the frames on this machine, and so on every machine.
#include <rac/net/chat.h>
#include <rac/net/screen_share.h>  // (the players' screens)
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rac::net {
class Session;
}

namespace rac1::mp {

// testing: before each game frame, the scripted lobby (RAC1_NET_AUTO, src/_devtools/dev_net_lobby.h): false holds the
// frame (the lobby not started yet). Set by the debug tools; null: none
using AutoFrameHook = bool (*)(unsigned long long game_frame);
extern AutoFrameHook g_auto_frame;

// who steers: the host's pad, every pad together (co-pilot), or two heroes (the host's pad player 1, the guest's player 2:
// docs/multi-hero.md, players.h). The lobby's game setting byte 0 carries it.
// free (docs/multiplayer-modes.md 12, F3): no lockstep; every machine plays its own game alone, the campaign's progress shared
// by events (rac::net::Progress, progress_map.h)
enum class NetDriver : uint8_t { kHost = 0, kCopilot = 1, kHeroes = 2, kFree = 3 };
// the lobby's setting byte as a driver (an unknown value: the host's pad)
inline NetDriver net_driver_of(uint8_t v) {
    return v == 1 ? NetDriver::kCopilot : v == 2 ? NetDriver::kHeroes : v == 3 ? NetDriver::kFree : NetDriver::kHost;
}

// the lobby started: play over `session` (owned by the lobby, alive until net_play_stop). `drop_in`: the host's lobby
// setting byte 1 (its sessions made with LobbyConfig::drop_in): a machine may join the running game (docs/multi-hero-n.md
// 14), every machine keeps four slots from the start
// `independent` (free only, the setting byte 3, docs/multiplayer-modes.md 16): each machine its own campaign, nothing
// shared (no Progress, no rooms): the players see each other in the lobby and the directory only
// `synced` (heroes only, the setting byte 4): synced mode's rules (players_synced_rules: one inventory, the countdown)
void net_play_start(rac::net::Session& session, NetDriver driver, bool drop_in = false, bool independent = false,
                    bool synced = false);
void net_play_stop();
bool net_play_active();
// this machine's game frames go with other machines' (lockstep: co-op, or a free game's room): a change of the game's memory
// that does not come from the players' inputs parts the worlds
bool net_play_lockstep();
// ... and is in its steps now (not a newcomer waiting for the state, nor a host waiting for its first guest)
bool net_play_stepping();
#if defined(__WIIU__)
// The game's memory was just taken from the host and no game frame has run on it here: the frame packets its words name are the host's, their bytes
// this machine's older ones. Nothing is read or drawn of it until net_play_state_ran (a game frame begins)
bool net_play_state_taken();
void net_play_state_ran();
// A step of the room held for another machine's inputs (net_game_frame gave false for `game_frame`): asked for again until they come, `ms` at most.
// true: here, the step's to run now
bool net_play_wait_inputs(unsigned long long game_frame, int ms);
// every machine's inputs for the tick after the one being run are here already, and nothing known holds it
bool net_play_next_here();
// how long the room's steps waited for the others' inputs since this was last asked (us)
uint64_t net_play_waited_take();
// how late this machine's steps are beside the others', in ticks, as its last one began: 0 or -1 in step with them; at -3 their inputs are only just
// here in time; from 2 on it is this machine's that they are about to wait for
int net_play_late();
// what the host's loop did about it (orig_main.cpp, RAC1_WIIU_ROOM_PACE), and the time the Multiplayer pages took: for the log's line
struct RoomPace {
    uint64_t caught_up = 0, let_go = 0;
};
extern RoomPace g_room_pace;
void net_play_page_time(uint64_t us);
#endif
// such a change asked by a debug tool (docs/multi-hero-n.md 25): made by the host at a tick where every guest is then given
// its state again; a guest's is refused. false: no such play, the caller makes it itself. `f` runs on the game's thread
bool net_play_change(std::function<void()> f);
// docs/multiplayer-menus.md U2: a guest whose host is on another level goes there by itself (RAC1_NET_TRAVEL=0: off, it
// is told to go there first). At the start the host asks it to try again and it asks once there; a drop-in newcomer is
// refused (the running game is not held for its load): it leaves the session, goes there, and the lobby joins again.
// travelling: on its way after such a refusal. travel_done: there and quiet, true once (the lobby then joins again)
bool net_play_travelling();
bool net_play_travel_done();
// the lobby before the game (docs/multiplayer-menus.md 11), no play yet: this machine goes to the host's level (as for a
// refusal: if the host leaves it behind meanwhile, the lobby joins again once there); there and quiet; given up; the game
// frames held while the others get ready; this machine's game in play and quiet; and, the play started, how long the host
// holds its game for the guests' requests (they are all there) instead of playing on alone
void net_play_go(int32_t level);
bool net_play_there();
void net_play_go_cancel();
void net_play_hold(bool on);
bool net_play_quiet();
void net_play_hold_host(uint64_t us);
// how many game frames in a row this machine's game has been in play and quiet (0 not now): the picture is there after a few
uint32_t net_play_quiet_frames();
// true once when a game joined is over here (left, or the host is gone) and this machine's game goes on alone with what it has
bool net_play_left();
bool net_play_abort_pending();
// why the last session ended by itself (rac::net::Reason), once; -1: it did not (this machine left)
int net_play_end_reason();
// free, joined: the level the host plays on, -1 not known (no word yet, or it is loading)
int32_t net_play_host_level();
// once per host frame, on the main thread: the network (while the game frames hold, nothing else pumps it)
void net_play_pump();
// the process ends (orig_main.cpp, before its std::_Exit, which runs no atexit handler): the session left, its members
// told at once (else they time out 5 s later); a line says so. Safe to call twice
void net_play_at_exit();
// before each game frame, after its pad packet is made (orig_main.cpp): false holds the frame (the state transfer, or a
// record not here yet); true: the packet and the PC actions are now every machine's same record for this frame
bool net_game_frame(unsigned long long game_frame);
// what the Online tab shows (dev_net_lobby.cpp draws it)
// what the play says to the player, as a kind and a number (the Multiplayer page words it in the player's language,
// mp_texts.h; NetPlayStatus::message keeps the English line for the logs and the debug tools)
enum class NetWord : uint8_t {
    kNone = 0,
    kGoingToHost,     // arg: the host's level; this machine travels there, then joins (U2)
    kGoThereFirst,    // arg: the host's level; this machine cannot travel there by itself
    kWaitingQuiet,    // waiting for a quiet moment (in play, no dialog) to join
    kRemovedAtStart,  // the host removed this machine at the start (not on its level)
    kSessionEnded,    // the session ended; the game goes on offline
    kRemovedPlayer,   // the host: a joining player removed (arg: its level)
    kRemovedVersion,  // the host, on a level mod's level: a player removed, its version cannot play there
    kFailed,          // joining failed (message: the detail)
    kModeChanged,     // the host opens its game again in another mode (arg: 1 together, 2 free); this machine joins again
};
struct NetPlayStatus {
    bool active = false;       // a play started (any phase but off)
    uint32_t resyncs = 0;      // the times the host's state was given again (this machine's worlds had parted, or a tool's change)
    std::string phase;         // its phase's name
    std::string message;       // the last word for the player (a wait, a refusal, a failure)
    NetWord word = NetWord::kNone;  // the same, for the page's own words (NetWord)
    int32_t word_arg = 0;
    int paused_by = 0;              // heroes: the player whose pause menu holds every machine now (1 player 1), 0 none
    int my_player = 0;              // heroes: this machine's (first) player
    bool end_waiting = false;       // free, F8 part 2: the end menu here waits for another player's answer
    std::string end_chooser;        //   that player's name (empty: not known)
    NetDriver driver = NetDriver::kHost;
    bool free_mode = false;    // free mode (docs/multiplayer-modes.md 12)
    bool independent = false;  // its independent form (16): nothing shared, no rooms
    uint8_t room = 0;          // free: this machine's room (14), 0 alone
    uint64_t trip = 0;
    int destination = 0, accepted = 0, voters = 0;
    uint32_t destination_mod = 0;  // (the level mod's level there: level_slots.h; 0 the game's own)
    bool coop_own = false;     // Co-op over the network: each player's pause menu and Vendor its own (the session as a room)
    uint64_t pages_moved = 0;  // the state transfer's pages
    bool arriving = false;     // Shared, alone on a planet it has just come to: its room is made in a moment (room_step)
    bool playing = false;      // the lockstep made (tick valid)
    uint32_t tick = 0;
    uint64_t frames = 0, stalls = 0, desyncs = 0;
    std::string last_desync;
    uint64_t progress_recorded = 0, progress_applied = 0;  // free: this machine's events sent, others' applied
    // free: where everyone is (the session's presence directory, docs/multiplayer-modes.md 12.5), one row per member
    struct Where {
        std::string name;    // its players' names
        int32_t level = -1;  // -1: none (the title, a load)
        uint32_t mode = 0;   // its game mode (0 playing, 2 a scene, 5 the Vendor ...)
        bool me = false;
    };
    std::vector<Where> where;
};
NetPlayStatus net_play_status();
// the name of hero `hero`'s player as the session's roster has it ("" offline or unknown): the banners' words
std::string net_play_hero_name(int hero);
// the players' chat (rac/net/chat.h) while a play over the network is on: a line said (false: not sent), and the last lines
bool net_play_chat_say(const std::string& text);
std::vector<rac::net::ChatLine> net_play_chat();
bool net_play_chat_on();  // (true from the moment the lobby's session exists, not only in the play: 19 December 2026)
// the chat's copy on the network server (engine rac/net/chat_archive.h), the host's choice, off by default: offered only with an
// engine that has it. Turned on, the host says the notice line (kChatArchiveMark + the server) and the lines after it are copied
// to `server` (empty: the default); off, it says kChatArchiveEndMark and the copy ends. state: "" none, "opening", "on", "off: why"
inline constexpr const char* kChatArchiveMark = "[chat saved on server] ";
inline constexpr const char* kChatArchiveEndMark = "[chat no longer saved on server]";
bool net_play_chat_archive_offered();
void net_play_chat_archive_want(bool on, const std::string& server, const std::string& title, const std::string& build, const std::string& mode);
bool net_play_chat_archive_wanted();
std::string net_play_chat_archive_state();
// the chat before the play, the lobby's (net_lobby.cpp, once per host frame, main thread): the Chat lives as long as the lobby's
// session. `session`: that session while it is alive (null: none, or ended: the chat is dropped); `owner`: the lobby's model (a
// session replaced at the same address is still told); `probe`: the lobby's session as it is now (the chat's calls check it
// before they touch the session). True: no play has started, so the lobby polls the session's events and gives them to the
// chat (net_play_chat_event, net_play_chat_update); false: the play's pump polls them
bool net_play_chat_session(rac::net::Session* session, const void* owner, rac::net::Session* (*probe)());
bool net_play_chat_event(const rac::net::SessionEvent& e);  // true: it was the chat's own
void net_play_chat_update(uint64_t now_us);
// the players' screens (mp_screens.h; engine rac/net/screen_share.h): as long as the chat, with its session. `with`: called at once under
// the session's lock, with none when there is no session or its host has not got them (`host_lacks`: that one)
void net_play_with_screens(const std::function<void(rac::net::ScreenShare* share, bool host_lacks)>& with);
rac::net::ScreenFeed& net_play_screen_feed();  // (any thread; it stays from session to session)
// a typed chat line that starts with "/" (chat_commands.h): run as a command here and, for the lockstep ones, on every machine of this
// machine's world at one tick. True: it was a command (answered or done: not said to the others). Main thread, no lock held
bool net_play_chat_command(const std::string& text);
// free mode, in a room (docs/multiplayer-modes.md 15.4, F5b): an action of this machine's player (kind 0x100 and up:
// free_vendor.h's kVendorAction) sent to the room's host, which numbers it with the progress events: every machine runs it
// at the same tick. false: not in a room playing
bool net_play_room_action(uint16_t kind, uint32_t id, uint64_t value);
// the host (G4b): its guests told it closes the session to open its game again in the other mode (they join again,
// mp_page); false when not hosting
bool net_play_mode_notice(bool free_mode);

}  // namespace rac1::mp
