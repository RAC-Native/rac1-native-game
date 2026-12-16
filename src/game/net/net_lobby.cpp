// src/game/net/net_lobby.cpp - see net_lobby.h.
#include "net_lobby.h"
#include "net_play.h"
#include "mp_texts.h"
#include "rac1_sim_id.h"  // (made at each build: cmake/sim_id.cmake)

#include <game/boot/front_end.h>  // (boot_active)
#include <game/enhance/advanced.h>
#include <game/ovl/ovl_common.h>
#include <game/render/skins.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace rac1::mp {

using namespace rac::net;

namespace {
// (the default player name without USER: this computer's name, so two machines' players differ; ASCII, 15 letters)
std::string host_name_or(const char* fallback) {
    char h[256] = {};
#if defined(_WIN32)
    const char* c = std::getenv("COMPUTERNAME");
    if (c != nullptr) std::snprintf(h, sizeof h, "%s", c);
#else
    if (gethostname(h, sizeof h - 1) != 0) h[0] = 0;
#endif
    std::string n;
    for (const char* q = h; *q != 0 && n.size() < 15; ++q)
        if (*q > 0x20 && *q < 0x7f && *q != '.') n += *q;
        else if (*q == '.') break;
    return n.empty() ? std::string(fallback) : n;
}
std::string env_or(const char* name, const char* fallback) {
    const char* v = std::getenv(name);
    return v && *v ? v : fallback;
}
}  // namespace

uint64_t now_us() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

// testing: RAC1_NET_DROP_IN=1 on every machine: the sessions offer engine.drop_in, and a host's lobby sets its game
// setting byte 1, so a machine may join the game once it runs (docs/multi-hero-n.md 14)
bool drop_in_env() {
    const char* v = std::getenv("RAC1_NET_DROP_IN");
    return v != nullptr && std::strcmp(v, "0") != 0;
}
// the game settings: byte 0 the driver, byte 1 drop-in (only when on: a host without it sends one byte, as before)
// byte 2: the host's "every enhancement off" (a headless host's), the session's (advanced_net_begin, multiplayer-modes.md 13)
// byte 3: 1 free mode's independent form (multiplayer-modes.md 16; `driver` 4 here: byte 0 then 3, free). A guest of an
// older build reads free mode and plays it alone: the host runs no Progress, so nothing of its campaign reaches it
// byte 4: 1 synced mode's rules for the heroes (one inventory, the death countdown: multiplayer-modes.md 11, S3), the
// menus' Co-op; the scripted runs' heroes keep 0 (RAC1_NET_SYNCED=1: 1) so their switches stay the variables'
std::vector<uint8_t> settings_of(int driver, bool drop_in, bool synced) {
    const bool independent = driver == kIndependentDriver;
    return {static_cast<uint8_t>(independent ? 3 : driver), static_cast<uint8_t>(drop_in ? 1 : 0),
            static_cast<uint8_t>(g_advanced_disabled ? 1 : 0), static_cast<uint8_t>(independent ? 1 : 0),
            static_cast<uint8_t>(synced && driver == 2 ? 1 : 0)};
}
std::vector<uint8_t> settings_of(int driver, bool drop_in) {
    const char* v = std::getenv("RAC1_NET_SYNCED");
    return settings_of(driver, drop_in, v != nullptr && std::strcmp(v, "0") != 0);
}
bool synced_of(const std::vector<uint8_t>& gs) { return gs.size() >= 5 && gs[0] == 2 && gs[4] == 1; }
bool independent_of(const std::vector<uint8_t>& gs) { return gs.size() >= 4 && gs[0] == 3 && gs[3] == 1; }
std::vector<uint8_t> settings_of(int driver) { return settings_of(driver, drop_in_env()); }
// (the lobby before the game) byte 5: 0 not from a lobby, else the level the host's game starts on + 1; byte 6: 1 once the
// host chose Start; byte 7: the level it is on + 1, once it is (the guests go there; 0 not yet)
namespace {
void room_bytes(std::vector<uint8_t>& gs, const Lobby& p, int32_t go) {
    gs.resize(8, 0);
    gs[5] = static_cast<uint8_t>(p.room_level + 1);
    gs[6] = p.starting ? 1 : 0;
    gs[7] = static_cast<uint8_t>(go + 1);
}
}  // namespace
bool room_settings(const Lobby& p, RoomSettings& out) {
    const std::vector<uint8_t> gs = p.lobby->game_settings();
    if (gs.empty()) return false;
    out.driver = gs[0];
    out.independent = independent_of(gs);
    if (gs.size() >= 8) {
        out.level = static_cast<int32_t>(gs[5]) - 1;
        out.starting = gs[6] != 0;
        out.go = static_cast<int32_t>(gs[7]) - 1;
    }
    return true;
}
std::string lan_name(const LanServer& g, uint32_t* tag) {
    const std::string s(g.info.begin(), g.info.end());
    const size_t at = s.find('\0');
    if (tag != nullptr) *tag = at != std::string::npos ? static_cast<uint32_t>(std::strtoul(s.c_str() + at + 1, nullptr, 10)) : 0;
    return s.empty() ? g.address.to_string() : s.substr(0, at);
}
bool drop_in_of(const std::vector<uint8_t>& gs) { return gs.size() >= 2 && gs[1] == 1; }

LobbyConfig lobby_config(const char* relay, bool drop_in) {
    LobbyConfig c;
    c.hello.game_id = 1;
    c.hello.build = "rac1-devtools-lobby";
    // (only this page's peers join each other; the game's frames go through Lockstep: net_play.h; free mode's progress
    // through Progress and where everyone is through Presence, docs/multiplayer-modes.md 12)
    c.hello.capabilities = {{"rac1.devplay", 1, true}, {kCapabilityLockstep, 1, true}, {kCapabilityProgress, 1, true},
                            {"progress:rac1-1", 1, true}, {kCapabilityPresence, 1, true},
                            {"sim:" RAC1_SIM_ID, 1, true}};  // (the kinds of progress_map.h; a change of them: a new version)
    c.default_relay = relay;
    c.drop_in = drop_in;
    c.local_looks = {skins::own_look()};  // (this player's skin: skins.h)
    // (RAC1_NET_PUNCH=0: through a relay, no hole punching, every datagram relayed: rac-engine online.md 9.24; for a
    // relay-only run on one PC, where punching finds the direct path at once. Default on: direct when the NATs allow)
    const char* punch = std::getenv("RAC1_NET_PUNCH");
    c.punching = punch == nullptr || std::strcmp(punch, "0") != 0;
    return c;
}
LobbyConfig lobby_config(const char* relay) { return lobby_config(relay, drop_in_env()); }

Lobby& lobby() {
    static Lobby p;
    static bool once = false;
    if (!once) {
        once = true;
        std::snprintf(p.name, sizeof p.name, "%s", env_or("RAC1_NET_NAME", env_or("USER", env_or("USERNAME", host_name_or("Ratchet").c_str()).c_str()).c_str()).c_str());
        std::snprintf(p.relay, sizeof p.relay, "%s", env_or("RAC1_NET_RELAY", "").c_str());
        const char* d = std::getenv("RAC1_NET_DROP_IN");
        p.drop_in = d == nullptr || std::strcmp(d, "0") != 0;  // (the tab: on unless RAC1_NET_DROP_IN=0)
        p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay, p.drop_in));
    }
    return p;
}

// ---- the online list (net_lobby.h) ----
namespace {
std::mutex g_network_mutex;  // (looked at from the game's thread, the game's Join page, and from the host's)
std::unique_ptr<Directory> g_network;
bool g_network_changed = false;
uint64_t g_network_look_until = 0;

const char* server_env() {  // (nullptr: the player's choice)
    if (const char* v = std::getenv("RAC1_NET_SERVER")) return v;
    return std::getenv("RAC1_HEADLESS") != nullptr ? "" : nullptr;  // (a test run reaches no server unless told)
}
bool network_off() {
    const char* v = server_env();
    return v != nullptr && *v == 0;
}
// (the mutex held) the client, made at the first use
Directory* network_locked() {
    if (network_off()) return nullptr;
    if (g_network_changed) g_network.reset(), g_network_changed = false;
    if (!g_network) {
        DirectoryConfig c;
        c.hello = lobby_config("", true).hello;
        c.server = network_server();
        g_network = std::make_unique<Directory>(std::move(c));
        std::printf("[mp] online list: %s\n", network_server().c_str());
        std::fflush(stdout);
    }
    return g_network.get();
}
// the relay for this machine's codes: the player's own, else the online list's server's
std::string relay_of(const Lobby& p) {
    if (p.relay[0] != 0) return p.relay;
    std::lock_guard<std::mutex> lock(g_network_mutex);
    return g_network ? g_network->relay() : std::string();
}
// a relay to ask the server for first? (starts asking)
bool relay_to_wait_for(Lobby& p) {
    if (p.relay[0] != 0) return false;
    std::lock_guard<std::mutex> lock(g_network_mutex);
    const Directory* d = network_locked();
    return d != nullptr && d->state() == Directory::State::kConnecting && d->problem().empty();
}
// this machine's open game on the list, or off it
void network_publish(Lobby& p) {
    LobbyModel& l = *p.lobby;
    const LobbyState st = l.state();
    const bool on = p.listed && p.relay[0] == 0 && l.is_host() && !l.full_code().empty() &&
                    (st == LobbyState::kHosting || (st == LobbyState::kRunning && l.session() != nullptr && !l.session()->ended()));
    if (!on) {
        if (g_network) g_network->unpublish();
        return;
    }
    Directory* d = network_locked();
    if (d == nullptr) return;
    DirectoryEntry e;
    e.name = p.name;
    e.mode = !p.open_free ? "coop" : p.open_independent ? "independent" : "free";
    const int32_t level = p.room ? p.room_level : lw(0x0015ed84);  // (in the lobby: the one the save chosen starts on)
    if (level >= 0 && level < 19) e.map = txt_level(level);
    e.code = l.full_code();
    e.players = static_cast<int>(l.rows().size());
    e.max_players = 4;
    e.playing = st == LobbyState::kRunning;
    e.drop_in = true;
    if (p.tag != 0) e.extra.push_back({"tag", std::to_string(p.tag)});
    d->publish(std::move(e));
}
void network_frame(Lobby& p) {
    const uint64_t now = now_us();
    std::lock_guard<std::mutex> lock(g_network_mutex);
    network_publish(p);
    if (!g_network) return;
    g_network->browse(now < g_network_look_until);
    g_network->update(now);
    static bool s_listed = false;
    static std::string s_problem;
    if (g_network->published() != s_listed) {
        s_listed = g_network->published();
        std::printf("[mp] online list: this game is %s\n", s_listed ? "on it" : "off it");
        std::fflush(stdout);
    }
    const std::string& problem = g_network->publish_problem().empty() ? g_network->problem() : g_network->publish_problem();
    if (problem != s_problem) {
        s_problem = problem;
        std::printf("[mp] online list: %s\n", problem.empty() ? "answering again" : problem.c_str());
        std::fflush(stdout);
    }
}
void open_now(Lobby& p);
void open_wait(Lobby& p);
void join_code_now(Lobby& p);
}  // namespace

std::string network_server() {
    const char* v = server_env();
    if (v != nullptr) return v;
    const Lobby& p = lobby();
    return p.server[0] != 0 ? p.server : kDefaultDirectory;
}
void network_server_changed() {
    std::lock_guard<std::mutex> lock(g_network_mutex);
    g_network_changed = true;
}
NetworkView network_look() {
    NetworkView v;
    std::lock_guard<std::mutex> lock(g_network_mutex);
    const Directory* d = network_locked();
    v.off = d == nullptr;
    if (d == nullptr) return v;
    g_network_look_until = now_us() + 2'000'000;
    v.state = d->state();
    v.name = d->name();
    v.message = d->message();
    v.problem = d->problem();
    v.games = d->games();
    v.published = d->published();
    v.publish_problem = d->publish_problem();
    return v;
}
bool network_join(const std::string& id) {
    Lobby& p = lobby();
    std::string code, address;
    HostKey key{};
    {
        std::lock_guard<std::mutex> lock(g_network_mutex);
        if (!g_network) return false;
        for (const DirectoryGame& g : g_network->games()) {
            if (g.id != id || !g.joinable()) continue;
            if (!g.code.empty()) code = g_network->join_code(g);
            else address = g.address.to_string(), key = g.key;
        }
    }
    if (code.empty() && address.empty()) return false;
    if (code.size() >= sizeof p.code || address.size() >= sizeof p.address) return false;
    if (!code.empty()) {
        std::snprintf(p.code, sizeof p.code, "%s", code.c_str());
        join_typed_code(p);
    } else {
        std::snprintf(p.address, sizeof p.address, "%s", address.c_str());
        join_typed_address(p, key);
    }
    return true;
}

// "Open this game" (U1, the Online tab's button and the pause menu's page): two heroes (or free mode: p.open_free, U5),
// drop-in, up to 4; started alone once hosting (lobby_frame)
void open_this_game(Lobby& p) {
    p.room = p.starting = false;
    open_wait(p);
}
void open_room(Lobby& p, int32_t level) {
    p.room = true;
    p.starting = false;
    p.room_level = level;
    open_wait(p);
}
namespace {
void open_wait(Lobby& p) {
    if (p.use_relay && relay_to_wait_for(p)) {  // (the code needs the server's relay: opened once it answers, lobby_frame)
        p.wait = Lobby::Wait::kOpen;
        p.wait_until = now_us() + 5'000'000;
        return;
    }
    open_now(p);
}
void open_now(Lobby& p) {
    const std::string relay = relay_of(p);
    p.wait = Lobby::Wait::kNo;
    p.lobby = std::make_unique<LobbyModel>(lobby_config(relay.c_str(), true));
    HostOptions o;
    o.local_names = {p.name};
    // (the local network's list: the name, then the game's tag after a 0)
    p.tag = static_cast<uint32_t>(now_us() * 2654435761u) | 1u;
    o.name = (p.game_name[0] != 0 ? p.game_name : p.name) + std::string(1, '\0') + std::to_string(p.tag);
    o.max_players = 4;
    o.lan = p.lan;
    o.relay = p.use_relay && !relay.empty();
    o.host_can_pause = p.pause;
    // (kFree / kHeroes; Co-op is synced mode: one inventory, the death countdown, S3)
    o.game_settings = settings_of(p.open_free ? (p.open_independent ? kIndependentDriver : 3) : 2, true, !p.open_free);
    if (p.room) room_bytes(o.game_settings, p, -1);
    net_play_stop();
    p.lobby->host(o, now_us());
    p.ready = false;
    p.rejoin = 0;
    p.open_now = !p.room;
}
}  // namespace
// "Join address": the address in p.address
void join_typed_address(Lobby& p, const std::optional<HostKey>& key) {
    p.address_key = key;
    p.wait = Lobby::Wait::kNo;
    std::string err;
    const Address at = UdpTransport::resolve(p.address, kDefaultHostPort, &err);
    if (at.family == Address::Family::kNone) {
        p.last_event = err.empty() ? "cannot resolve" : err;
    } else {
        net_play_stop();
        p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay, p.drop_in));  // (drop-in as checked)
        p.lobby->join_address(at, {p.name}, now_us(), p.address_key);
        p.rejoin = 1;
    }
    p.ready = false;
}
void join_typed_code(Lobby& p) {
    if (std::strchr(p.code, '@') == nullptr && relay_to_wait_for(p)) {  // (a code without its relay: the server's)
        p.wait = Lobby::Wait::kCode;
        p.wait_until = now_us() + 5'000'000;
        return;
    }
    join_code_now(p);
}
namespace {
void join_code_now(Lobby& p) {
    const std::string relay = relay_of(p);
    p.wait = Lobby::Wait::kNo;
    net_play_stop();
    p.lobby = std::make_unique<LobbyModel>(lobby_config(relay.c_str(), p.drop_in));
    p.lobby->join_code(p.code, {p.name}, now_us());
    p.ready = false;
    p.rejoin = 2;
}
}  // namespace

namespace {
// the lobby before the game, each frame (11.2). The host's Start: its game loads; once on its level the guests are told it
// and go there, not ready meanwhile; each says ready again once there, and waits. The host's game waits at its first quiet
// frame for them, saying who is missing, a minute at most (who is missing then is let go: it joins again by itself, as one who comes later), and
// the session starts: the state goes over as at any start. Where each plays his own game (free, independent) nobody waits
constexpr uint64_t kRoomWaitUs = 60'000'000;
void room_over(Lobby& p) {
    p.room = p.starting = false;
    p.room_until = 0;
    p.room_to = -1;
    p.waiting.clear();
    net_play_hold(false);
}
// the game held while somebody is missing, once its picture is there (a level fades in) with the words that say who
constexpr uint32_t kPictureFrames = 90;
void room_wait(Lobby& p, const std::string& who) {
    if (who != p.waiting) {
        p.waiting = who;
        p.waiting_drawn = 0;
        std::printf("[mp] the lobby: waiting for %s\n", who.c_str());
        std::fflush(stdout);
    }
    ++p.waiting_drawn;
    net_play_hold(net_play_quiet_frames() >= kPictureFrames && p.waiting_drawn > 8);
}
void room_say(Lobby& p, int32_t go) {
    std::vector<uint8_t> gs = p.lobby->game_settings();
    room_bytes(gs, p, go);
    p.lobby->set_game_settings(gs);
}
void room_frame(Lobby& p) {
    if (!p.room) return;
    const LobbyState st = p.lobby->state();
    if (st == LobbyState::kEnded) {
        net_play_hold(false);
        p.waiting.clear();
        return;  // (the Lobby page says why; a guest left behind joins again once there: lobby_frame)
    }
    if (st == LobbyState::kRunning) {
        RoomSettings rs;
        // (a game already going on where each is on his own planet, joined from the title: to the host's planet first)
        if (!p.lobby->is_host() && boot_active() && !net_play_travelling() && room_settings(p, rs) && rs.driver == 3) {
            const int32_t level = net_play_host_level();
            if (level < 0) return;  // (its word on its way, or it is between two planets)
            net_play_go(level);
        }
        return room_over(p);
    }
    if (static std::string said; p.lobby->is_host() && !p.lobby->code().empty() && said != p.lobby->code()) {
        said = p.lobby->code();
        std::printf("[mp] the lobby: its code is %s\n", said.c_str());
        std::fflush(stdout);
    }
    if (st == LobbyState::kIdle || !p.starting) {
        if (st != LobbyState::kLobby || p.lobby->is_host()) return;
        RoomSettings rs;
        if (!room_settings(p, rs) || !rs.starting) return;
        p.starting = true;
        if (rs.driver == 2) p.lobby->set_ready(false);  // (ready again once there; free: nobody waits, the host starts without asking again)
        std::printf("[mp] the lobby: the host has started\n");
        std::fflush(stdout);
    }
    if (!p.lobby->is_host()) {
        RoomSettings rs;
        if (!room_settings(p, rs)) return;
        // (at once to the level the host's game starts on, while the host's loads too; elsewhere if it turns out to be another)
        const int32_t to = rs.go >= 0 ? rs.go : rs.level;
        if (to >= 0 && to != p.room_to) {
            p.room_to = to;
            if (p.room_until == 2) p.lobby->set_ready(false);
            p.room_until = 1;
            net_play_hold(false);
            net_play_go(to);
        }
        if (rs.driver != 2 || p.room_to < 0) return;  // (free: nobody waits, the session starts with the host's game)
        if (!net_play_there()) return;
        if (p.room_until != 2 && rs.go == p.room_to) {
            p.room_until = 2;
            std::printf("[mp] the lobby: on the host's level, waiting for the start\n");
            std::fflush(stdout);
            p.lobby->set_ready(true);
        }
        std::string host;
        for (const LobbyRow& r : p.lobby->rows())
            if (r.host) host = r.name;
        return room_wait(p, host);
    }
    if (boot_active()) return;  // (the host's game loading)
    const bool each_own = p.open_free;
    const uint64_t now = now_us();
    const int32_t level = lw(0x0015ed84);
    {
        RoomSettings rs;
        if (!each_own && room_settings(p, rs) && rs.go != level) room_say(p, level);
    }
    if (!each_own) {
        if (!net_play_quiet()) {
            p.waiting.clear();
            return net_play_hold(false);
        }
        const std::vector<LobbyRow> missing = p.lobby->not_ready();
        if (!missing.empty()) {
            if (p.room_until == 0) {
                p.room_until = now + kRoomWaitUs;
                std::printf("[mp] the lobby: the host is there, waiting for %zu\n", missing.size());
                std::fflush(stdout);
            }
            std::string who;
            for (const LobbyRow& r : missing) who += (who.empty() ? "" : ", ") + r.name.substr(0, 12);
            room_wait(p, who);
            if (now < p.room_until) return;
            for (const LobbyRow& r : missing) {
                std::printf("[mp] the lobby: %s is not there after %llu s: starting without\n", r.name.c_str(),
                            static_cast<unsigned long long>(kRoomWaitUs / 1'000'000));
                p.lobby->kick(r.member);
            }
            return;  // (the session starts at the next frame)
        }
    }
    if (!p.lobby->start_now(now)) return;
    std::printf("[mp] the lobby: the game starts with %zu players\n", p.lobby->rows().size());
    std::fflush(stdout);
    net_play_hold_host(each_own ? 0 : 10'000'000);
    room_over(p);
}
}  // namespace
bool room_start(Lobby& p) {
    if (!p.room || p.starting || !p.lobby->is_host() || !p.lobby->not_ready().empty()) return false;
    p.starting = true;
    p.room_until = 0;
    room_say(p, -1);
    return true;
}

bool g_lobby_pumped = false;  // (lobby_frame ran since the last game frame: page_pad's check, mp_page.cpp)

void lobby_frame() {
    g_lobby_pumped = true;
    Lobby& p = lobby();
    if (p.wait != Lobby::Wait::kNo && (!relay_to_wait_for(p) || now_us() >= p.wait_until)) {  // (answered, or not in time)
        if (p.wait == Lobby::Wait::kOpen) open_now(p);
        else join_code_now(p);
    }
    p.lobby->update(now_us());
    network_frame(p);
    // (U2: refused by a running game for its level, this machine went there: the same join again. The refusal ends the
    // session inside the game's play (net_play leaves it while it drives the session), so the lobby may still say running
    // with its session ended: run u5a, the Multiplayer page's LAN join never joined again)
    const LobbyState ls = p.lobby->state();
    const bool over = ls == LobbyState::kEnded || ls == LobbyState::kIdle ||
                      (ls == LobbyState::kRunning && (p.lobby->session() == nullptr || p.lobby->session()->ended()));
    if (p.rejoin != 0 && over && net_play_travel_done()) {
        net_play_stop();
        p.lobby = std::make_unique<LobbyModel>(lobby_config(relay_of(p).c_str(), p.drop_in));
        p.ready = false;
        p.last_event = "joining again, on the host's level";
        if (p.room) p.starting = false, p.room_until = 0, p.room_to = -1;  // (the lobby before the game, left behind: in again)
        if (p.rejoin == 2) {
            p.lobby->join_code(p.code, {p.name}, now_us());
        } else {
            std::string err;
            const Address at = UdpTransport::resolve(p.address, kDefaultHostPort, &err);
            if (at.family == Address::Family::kNone) p.last_event = err.empty() ? "cannot resolve" : err;
            else p.lobby->join_address(at, {p.name}, now_us(), p.address_key);
        }
    }
    // "Open this game": once hosting, ready and started alone; friends then join the running game (drop-in)
    if (p.open_now && p.lobby->state() == LobbyState::kHosting && p.lobby->is_host()) {
        p.open_now = false;
        p.lobby->set_ready(true);
        if (!p.lobby->start(now_us())) p.last_event = "could not start alone";
    }
    room_frame(p);
    SessionEvent e;
    while (p.lobby->poll(e)) {
        switch (e.kind) {
            case SessionEvent::Kind::kMemberLeft: p.last_event = "member " + std::to_string(e.member) + " left"; break;
            case SessionEvent::Kind::kStarted: p.last_event = "started, seed " + std::to_string(e.seed); break;
            default: break;
        }
    }
    // once running the game drives the session: net_play.h (its Lockstep pumps it)
    if (p.lobby->state() == LobbyState::kRunning && p.lobby->session()) {
        if (!net_play_active()) {
            const std::vector<uint8_t> gs = p.lobby->game_settings();
            net_play_start(*p.lobby->session(), gs.empty() ? NetDriver::kHost : net_driver_of(gs[0]), drop_in_of(gs), independent_of(gs), synced_of(gs));
        }
        net_play_pump();
    } else if (net_play_active()) {
        net_play_stop();
    }
}

}  // namespace rac1::mp
