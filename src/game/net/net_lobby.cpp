// src/game/net/net_lobby.cpp - see net_lobby.h.
#include "net_lobby.h"
#include "net_play.h"
#include "mp_texts.h"
#include "rac1_sim_id.h"  // (made at each build: cmake/sim_id.cmake)
#include <rac1_version.h>   // (made at each build: cmake/version.cmake)

#include <game/boot/front_end.h>  // (boot_active)
#include <game/enhance/advanced.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/region_core.h>  // (region_core_moved: the PAL disc 2.00)
#include <game/render/skins.h>
#include "clank_look.h"

#include <runtime/kernel/disc.h>
#include <runtime/kernel/mods.h>

#if defined(__WIIU__)
#include <atomic>
#endif
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#if defined(__WIIU__)
#include <platform/pinned_thread.h>
#include <thread>
#endif

namespace rac1::mp {

using namespace rac::net;

namespace {
std::string env_or(const char* name, const std::string& fallback) {
    const char* v = std::getenv(name);
    return v && *v ? v : fallback;
}
bool env_on(const char* name, bool unset) {
    const char* v = std::getenv(name);
    return v == nullptr ? unset : std::strcmp(v, "0") != 0;
}
}  // namespace

uint64_t now_us() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

bool drop_in_env() { return env_on("RAC1_NET_DROP_IN", false); }

std::vector<uint8_t> settings_of(int driver, bool drop_in) {
    GameSettings s;
    s.independent = driver == kIndependentDriver;
    s.driver = static_cast<uint8_t>(s.independent ? 3 : driver);
    s.drop_in = drop_in;
    s.enhancements_off = g_advanced_disabled;
    s.synced = env_on("RAC1_NET_SYNCED", false);
    return s.bytes();
}
// testing: RAC1_NET_DROP_IN=1 on every machine: the sessions offer engine.drop_in, and a host's lobby sets its game
// setting byte 1, so a machine may join the game once it runs (docs/multi-hero-n.md 14)
std::vector<uint8_t> settings_of(int driver) { return settings_of(driver, drop_in_env()); }

// What else must be the same on every machine of a game, beside the build (sim:): each a required capability, so a
// machine that differs is refused at the handshake with the id, before the host's state is sent (a game of two
// simulations froze the guest: IT against EN, 19/12). The ids start with "x." so they sort after "sim:" (negotiate
// names the smallest missing id: a different build is still called a different build, txt_end in mp_texts.cpp names the rest).
//   x.lang:<n>  the game's language (0x15ed88): the texts, subtitles and the HUD's tables live in EE memory
//   x.disc:<r>  the disc's region (the PAL disc's overlays run through the region's maps: another memory)
//   x.mods:<h>  the mods on in this run, in their load order (folder and version), "none" without mods
// In free mode's independent form (Separate, 16) nothing of the game's memory goes over the network: the host offers both
// regions' ids, neither required, so a machine of any region (0.9.0's too, which requires its own) joins it (24/12).
static std::string mods_id() {
    const std::vector<const ModInfo*> on = mods_active();
    if (on.empty()) return "none";
    uint64_t h = 1469598103934665603ull;  // (FNV-1a)
    auto eat = [&h](const std::string& t) {
        for (unsigned char ch : t) h = (h ^ ch) * 1099511628211ull;
        h = (h ^ 0xffu) * 1099511628211ull;
    };
    for (const ModInfo* m : on) {
        eat(m->folder);
        eat(m->version);
    }
    char id[20];
    std::snprintf(id, sizeof id, "%016llx", static_cast<unsigned long long>(h));
    return id;
}
static std::vector<Capability> join_check_capabilities(bool separate) {
    const std::string mods = "x.mods:" + mods_id();
    if (separate) return {{"x.disc:ntsc-u", 1, false}, {"x.disc:other", 1, false}, {mods, 1, true}};
    const char* disc = disc_other_region() ? "x.disc:other" : "x.disc:ntsc-u";
    return {{disc, 1, true}, {mods, 1, true}};
}

// orig: (host) see net_lobby.h
std::string disc_label() {
    const std::string& e = disc_boot_elf();
    if (e.rfind("SCUS", 0) == 0) return "NTSC-U";
    if (e.rfind("SCES", 0) == 0) return region_core_moved() ? "PAL 2.00" : "PAL 1.00";
    if (e.rfind("SCPS", 0) == 0 || e.rfind("SCAJ", 0) == 0) return "NTSC-J";
    return e;
}

// The build string every machine shows of itself (the online list's and the local network's `build`, 64 characters at
// most): "rac1/1/<version>/<disc>/<mods>", so a list row says what a game is before anyone joins it. 0.9.0's is
// "rac1-devtools-lobby": not this form, shown as not known (BuildInfo::known)
static std::string build_string() {
    return std::string("rac1/1/") + RAC1_VERSION + "/" + disc_label() + "/" + mods_id();
}
BuildInfo parse_build(const std::string& b) {
    BuildInfo i;
    if (b.rfind("rac1/1/", 0) != 0) return i;
    std::vector<std::string> f;
    size_t at = 7;
    for (size_t k = b.find('/', at); k != std::string::npos; k = b.find('/', at)) f.push_back(b.substr(at, k - at)), at = k + 1;
    f.push_back(b.substr(at));
    if (f.size() < 3) return i;
    i.known = true;
    i.version = f[0];
    i.disc = f[1];
    i.mods = f[2];
    return i;
}
BuildInfo own_build() { return parse_build(build_string()); }
bool disc_class_other(const std::string& disc) { return disc != "NTSC-U"; }
std::string g_joined_build;
bool row_other_disc(const std::string& mode, const std::string& build) {
    const BuildInfo h = parse_build(build);
    return h.known && mode != "independent" && disc_class_other(h.disc) != disc_class_other(disc_label());
}
std::string row_build_text(const std::string& build) {
    const BuildInfo h = parse_build(build);
    if (!h.known) return txt(Txt::kVersionOld);
    return h.version + "  " + h.disc + "  " + txt(h.mods == "none" ? Txt::kNoMods : Txt::kWithMods);
}

// The finer disc check (engine's vet, both sides of a handshake that negotiated): two builds that name their discs
// (build_string) and share the disc class of the handshake (x.disc: PAL 1.00 and PAL 2.00 are both "other") but not the
// disc play apart outside Separate: the levels' data differ (docs/multiplayer-versions.md). A 0.9.0 machine names no disc:
// let through as 0.9.0 itself does. Separate: this machine hosts it, or the host offers both discs (join_check_capabilities).
static std::string disc_vet(const Hello& theirs, bool separate_here) {
    const BuildInfo o = parse_build(theirs.build), me = own_build();
    if (!o.known || o.disc == me.disc || disc_class_other(o.disc) != disc_class_other(me.disc)) return {};
    int offered = 0;
    for (const Capability& x : theirs.capabilities)
        if ((x.id == "x.disc:ntsc-u" || x.id == "x.disc:other") && !x.required) ++offered;
    if (separate_here || offered == 2) return {};
    const bool hosting = lobby().lobby != nullptr && lobby().lobby->is_host();
    return "x.disc=" + (hosting ? me.disc : o.disc) + "/" + (hosting ? o.disc : me.disc);
}

bool g_by_address = false;
void set_by_address(bool on) {
    g_by_address = on;
    Lobby& l = lobby();
    if (l.lobby != nullptr) l.lobby->set_by_address(on);  // (the game being hosted too: who is in stays in)
    std::printf("[net] Allow Joining by Address: %s\n", on ? "on" : "off");
}

LobbyConfig lobby_config(const char* relay, bool drop_in) {
    LobbyConfig c;
    if (const char* value = std::getenv("RAC1_NET_TEST_PORT"); value && std::getenv("RAC1_HEADLESS")) {
        const int port = std::atoi(value);
        if (port > 0 && port <= 65535) c.host_port = static_cast<uint16_t>(port);
    }
    c.hello.game_id = 1;
    c.hello.build = build_string();
    // (only this page's peers join each other; the game's frames go through Lockstep: net_play.h; free mode's progress
    // through Progress and where everyone is through Presence, docs/multiplayer-modes.md 12)
    c.hello.capabilities = {{"rac1.devplay", 3, true}, {"rac1.atomic2", 1, true}, {kCapabilityLockstep, 1, true}, {kCapabilityProgress, 1, true},
                            {"progress:rac1-1", 1, true}, {kCapabilityPresence, 1, true}, {kCapabilityChat, 1, false},
                            {"sim:" RAC1_SIM_BASE, 1, true}};  // (the kinds of progress_map.h; a change of them: a new version)
    // (RAC1_SIM_BASE: this build's simulation id, or the release's it was proved to play the same game as, cmake/sim_compat.txt:
    // two builds that compute every frame alike play together, a fix outside the simulation keeps the players together)
    const Lobby& l = lobby();
    const bool separate = l.open_free && l.open_independent && !l.room;
    c.hello.capabilities.push_back({kCapabilityScreen, 1, false});  // (the players' screens, mp_screens.h: a peer without it plays on)
    c.hello.capabilities.push_back({clank_look::capability, 1, false});
    for (const Capability& x : join_check_capabilities(separate)) c.hello.capabilities.push_back(x);
    c.vet = [separate](const Hello& theirs) { return disc_vet(theirs, separate); };
    std::printf("[net] manifest port=%u punching=%d relay=%d", c.host_port, env_on("RAC1_NET_PUNCH", true), *relay != 0);
    for (const auto& cap : c.hello.capabilities) if (cap.required) std::printf(" %s/%u", cap.id.c_str(), cap.version);
    std::printf("\n");
    c.default_relay = relay;
    c.drop_in = drop_in;
    c.local_looks = {skins::own_look()};  // (this player's skin: skins.h)
    // (RAC1_NET_PUNCH=0: through a relay, no hole punching, every datagram relayed: rac-engine online.md 9.24; for a
    // relay-only run on one PC, where punching finds the direct path at once. Default on: direct when the NATs allow)
    c.punching = env_on("RAC1_NET_PUNCH", true);
    // (who may join from the internet by this host's address, without a code: the player's choice, off until chosen;
    // the relay's players and the home network always. RAC1_NET_BY_ADDRESS=1 / 0 for the tests)
    c.by_address = env_on("RAC1_NET_BY_ADDRESS", g_by_address);
    return c;
}
LobbyConfig lobby_config(const char* relay) { return lobby_config(relay, drop_in_env()); }

namespace {
GameLobbyHooks hooks() {
    GameLobbyHooks h;
    h.config = [](const std::string& relay, bool drop_in) { return lobby_config(relay.c_str(), drop_in); };
    h.settings = [](GameSettings& s) { s.enhancements_off = g_advanced_disabled; };
    h.on_title = [] { return boot_active(); };
    h.level = [] { return lw(0x0015ed84); };
    h.level_name = [](int32_t level) { return level >= 0 && level < 19 ? std::string(txt_level(level)) : std::string(); };
    h.server_override = []() -> std::optional<std::string> {
        if (const char* v = std::getenv("RAC1_NET_SERVER")) return v;
#if !defined(__WIIU__)  // (the Wii U's game always runs headless, without the desktop's window: the player's server there too)
        if (std::getenv("RAC1_HEADLESS") != nullptr) return "";  // (a test run reaches no server unless told)
#endif
        return std::nullopt;
    };
    h.log = [](const std::string& line) {
        std::printf("[mp] %s\n", line.c_str());
        std::fflush(stdout);
    };
    h.play_start = [](Session& session, const GameSettings& s) {
        net_play_start(session, net_driver_of(s.driver), s.drop_in, s.independent, s.synced);
    };
    h.play_stop = net_play_stop;
    h.play_active = net_play_active;
    h.play_pump = net_play_pump;
    h.hold_host = net_play_hold_host;
    h.hold = net_play_hold;
    h.quiet = net_play_quiet;
    h.quiet_frames = net_play_quiet_frames;
    h.go = net_play_go;
    h.there = net_play_there;
    h.travelling = net_play_travelling;
    h.travel_done = net_play_travel_done;
    h.host_level = net_play_host_level;
    return h;
}
}  // namespace

#if defined(__WIIU__)
// (made once and ended by lobby_end: the Wii U's main returns, so the program's own end would destroy it after the sockets' library is closed)
static Lobby* g_made = nullptr;
static PinnedThread g_aside;  // (core 0, as net_play.cpp's keepalive)
static std::atomic<bool> g_aside_stop{false};
void lobby_aside(bool on) {
    if (g_aside.joinable()) {
        g_aside_stop.store(true);
        g_aside.join();
    }
    if (!on || g_made == nullptr || g_made->lobby == nullptr || net_play_active()) return;  // (a game's session: net_play.cpp's keepalive_loop)
    if (const LobbyState st = g_made->lobby->state(); st == LobbyState::kIdle || st == LobbyState::kEnded) return;
    g_aside_stop.store(false);
    g_aside.start(0, 14, "rac1 lobby keepalive", [] {
        LobbyModel& m = *g_made->lobby;
        const uint64_t from = now_us();
        unsigned passes = 0;
        while (!g_aside_stop.load()) {
            const uint64_t t = now_us();
            m.update(t);
            // (started meanwhile: the session is the game's from then on, which takes its events when it is back)
            if (m.state() == LobbyState::kRunning && m.session() != nullptr) m.session()->update(t);
            ++passes;
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        std::printf("[mp] the lobby kept alive for %llu ms beside a level's reading (%u passes)\n",
                    static_cast<unsigned long long>((now_us() - from) / 1000), passes);
    });
}
void lobby_end() {
    lobby_aside(false);
    if (g_made == nullptr) return;
    net_play_chat_session(nullptr, nullptr, nullptr);  // (the chat reads the lobby's session)
    net_play_stop();
    if (g_made->lobby != nullptr) g_made->lobby->reset();  // (its members told, its sockets closed)
    delete g_made;  // (the online list's thread too)
    g_made = nullptr;
    std::printf("[mp] the lobby ended with the program\n");
}
#endif
Lobby& lobby() {
#if defined(__WIIU__)
    static Lobby* const made = g_made = new Lobby(hooks());
    Lobby& p = *made;
#else
    static Lobby p(hooks());
#endif
    static bool once = false;
    if (!once) {
        once = true;
#if defined(__WIIU__)  // (its host name is its address)
        const std::string name = env_or("RAC1_NET_NAME", "Wii U");
#else
        const std::string name = env_or("RAC1_NET_NAME", env_or("USER", env_or("USERNAME", computer_name("Ratchet"))));
#endif
        std::snprintf(p.name, sizeof p.name, "%s", name.c_str());
        std::snprintf(p.relay, sizeof p.relay, "%s", env_or("RAC1_NET_RELAY", "").c_str());
        p.drop_in = env_on("RAC1_NET_DROP_IN", true);  // (the tab: on unless RAC1_NET_DROP_IN=0)
        p.reset();
    }
    return p;
}

bool g_lobby_pumped = false;  // (lobby_frame ran since the last game frame: page_pad's check, mp_page.cpp)

// ---- the chat before the play (19 December 2026) ----
// The chat lives as long as the lobby's session (net_play_chat_session). Until the play starts nobody else reads the session's
// events but LobbyModel::update, which keeps the ones it does not consume in a list that GameLobby::frame drains and drops, so
// a line said in the lobby was lost and a guest's request for the earlier lines never went out. Here, before frame(), the lobby's
// own update runs and its events are taken: the chat's go to it, the others are handled as frame() would have (last_event). Once
// the play runs (or the lobby says running, the play about to start) the play's pump polls the session: never both.
namespace {
Session* chat_probe() {
    LobbyModel* m = lobby().lobby.get();
    return m != nullptr ? m->session() : nullptr;
}
// the lobby's session when it is alive: hosting, in the lobby, connecting or running
Session* chat_session_of(LobbyModel* m) {
    if (m == nullptr) return nullptr;
    const LobbyState st = m->state();
    if (st == LobbyState::kIdle || st == LobbyState::kEnded || st == LobbyState::kFinding) return nullptr;
    Session* s = m->session();
    return s != nullptr && !s->ended() ? s : nullptr;
}
void lobby_chat_frame(Lobby& l, bool poll) {
    LobbyModel* m = l.lobby.get();
    const bool feed = net_play_chat_session(chat_session_of(m), m, chat_probe);
    if (!poll || !feed || m->state() == LobbyState::kRunning) return;
    m->update(now_us());
    SessionEvent e;
    while (m->poll(e)) {
        if (net_play_chat_event(e)) continue;
        switch (e.kind) {  // (what GameLobby::frame does with the others)
            case SessionEvent::Kind::kMemberLeft: l.last_event = "member " + std::to_string(e.member) + " left"; break;
            case SessionEvent::Kind::kStarted: l.last_event = "started, seed " + std::to_string(e.seed); break;
            default: break;
        }
    }
    // (the update may have ended the session: the chat is dropped by the sync below, its update only while it lives)
    if (chat_session_of(m) != nullptr) net_play_chat_update(now_us());
}
}  // namespace

void lobby_frame() {
    g_lobby_pumped = true;
    Lobby& l = lobby();
    lobby_chat_frame(l, true);
    if (std::getenv("RAC1_HEADLESS") != nullptr && l.lobby != nullptr) {  // (testing: the code a headless host gets, for a guest's code:)
        static std::string said;
        if (const std::string c = l.lobby->code(); c != said) said = c, std::printf("[mp] the game's code: %s\n", c.c_str()), std::fflush(stdout);
    }
    l.frame();
    {  // (the end's reason logged once, with the words the player reads: the join check's test reads it)
        static bool told = false;
        LobbyModel* m = l.lobby.get();
        const bool ended = m != nullptr && m->state() == LobbyState::kEnded;
        if (ended && !told) {
            const char* why = txt_end(m->end());
            std::printf("[mp] the lobby ended (%s%s%s): %s\n", reason_name(m->end().reason), m->end().detail.empty() ? "" : ": ",
                        m->end().detail.c_str(), why != nullptr ? why : "-");
            std::fflush(stdout);
        }
        told = ended;
    }
    lobby_chat_frame(l, false);  // (the session may be another now: a join again, a stopped play)
}

}  // namespace rac1::mp
