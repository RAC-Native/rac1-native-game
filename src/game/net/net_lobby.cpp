// src/game/net/net_lobby.cpp - see net_lobby.h.
#include "net_lobby.h"
#include "net_play.h"

#include <game/enhance/advanced.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
bool drop_in_of(const std::vector<uint8_t>& gs) { return gs.size() >= 2 && gs[1] == 1; }

LobbyConfig lobby_config(const char* relay, bool drop_in) {
    LobbyConfig c;
    c.hello.game_id = 1;
    c.hello.build = "rac1-devtools-lobby";
    // (only this page's peers join each other; the game's frames go through Lockstep: net_play.h; free mode's progress
    // through Progress and where everyone is through Presence, docs/multiplayer-modes.md 12)
    c.hello.capabilities = {{"rac1.devplay", 1, true}, {kCapabilityLockstep, 1, true}, {kCapabilityProgress, 1, true},
                            {"progress:rac1-1", 1, true}, {kCapabilityPresence, 1, true}};  // (the kinds of progress_map.h; a change of them: a new version)
    c.default_relay = relay;
    c.drop_in = drop_in;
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

// "Open this game" (U1, the Online tab's button and the pause menu's page): two heroes (or free mode: p.open_free, U5),
// drop-in, up to 4; started alone once hosting (lobby_frame)
void open_this_game(Lobby& p) {
    p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay, true));
    HostOptions o;
    o.local_names = {p.name};
    o.name = p.game_name;
    o.max_players = 4;
    o.lan = p.lan;
    o.relay = p.use_relay && p.relay[0] != 0;
    o.host_can_pause = p.pause;
    // (kFree / kHeroes; Co-op is synced mode: one inventory, the death countdown, S3)
    o.game_settings = settings_of(p.open_free ? (p.open_independent ? kIndependentDriver : 3) : 2, true, !p.open_free);
    net_play_stop();
    p.lobby->host(o, now_us());
    p.ready = false;
    p.rejoin = 0;
    p.open_now = true;
}
// "Join address": the address in p.address
void join_typed_address(Lobby& p) {
    std::string err;
    const Address at = UdpTransport::resolve(p.address, kDefaultHostPort, &err);
    if (at.family == Address::Family::kNone) {
        p.last_event = err.empty() ? "cannot resolve" : err;
    } else {
        net_play_stop();
        p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay, p.drop_in));  // (drop-in as checked)
        p.lobby->join_address(at, {p.name}, now_us());
        p.rejoin = 1;
    }
    p.ready = false;
}
void join_typed_code(Lobby& p) {
    net_play_stop();
    p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay, p.drop_in));
    p.lobby->join_code(p.code, {p.name}, now_us());
    p.ready = false;
    p.rejoin = 2;
}

bool g_lobby_pumped = false;  // (lobby_frame ran since the last game frame: page_pad's check, mp_page.cpp)

void lobby_frame() {
    g_lobby_pumped = true;
    Lobby& p = lobby();
    p.lobby->update(now_us());
    // (U2: refused by a running game for its level, this machine went there: the same join again. The refusal ends the
    // session inside the game's play (net_play leaves it while it drives the session), so the lobby may still say running
    // with its session ended: run u5a, the Multiplayer page's LAN join never joined again)
    const LobbyState ls = p.lobby->state();
    const bool over = ls == LobbyState::kEnded || ls == LobbyState::kIdle ||
                      (ls == LobbyState::kRunning && (p.lobby->session() == nullptr || p.lobby->session()->ended()));
    if (p.rejoin != 0 && over && net_play_travel_done()) {
        net_play_stop();
        p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay, p.drop_in));
        p.ready = false;
        p.last_event = "joining again, on the host's level";
        if (p.rejoin == 2) {
            p.lobby->join_code(p.code, {p.name}, now_us());
        } else {
            std::string err;
            const Address at = UdpTransport::resolve(p.address, kDefaultHostPort, &err);
            if (at.family == Address::Family::kNone) p.last_event = err.empty() ? "cannot resolve" : err;
            else p.lobby->join_address(at, {p.name}, now_us());
        }
    }
    // "Open this game": once hosting, ready and started alone; friends then join the running game (drop-in)
    if (p.open_now && p.lobby->state() == LobbyState::kHosting && p.lobby->is_host()) {
        p.open_now = false;
        p.lobby->set_ready(true);
        if (!p.lobby->start(now_us())) p.last_event = "could not start alone";
    }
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
