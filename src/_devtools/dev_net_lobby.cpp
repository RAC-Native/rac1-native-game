// src/_devtools/dev_net_lobby.cpp - the debug menu's Online tab (dev_net_lobby.h): rac::net::LobbyModel drawn with ImGui.
#include "dev_net_lobby.h"
#include <game/net/net_play.h>

#include <imgui.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include <thread>
#include <algorithm>

#include <rac/net/lobby.h>

namespace rac1::devtools {

using namespace rac1::mp;  // (the play over the network: src/game/net/net_play.h)

namespace {

using namespace rac::net;

// the play's lines under the lobby's (net_play_status)
void net_play_draw() {
    const NetPlayStatus st = net_play_status();
    if (!st.active) return;
    ImGui::Separator();
    ImGui::Text("Online play: %s", st.phase.c_str());
    if (!st.message.empty()) ImGui::TextWrapped("%s", st.message.c_str());
    ImGui::Text("Driver: %s", st.driver == NetDriver::kHost      ? "the host's pad"
                              : st.driver == NetDriver::kCopilot ? "co-pilot (every pad)"
                                                                 : "two heroes (the host player 1, the guest player 2)");
    ImGui::Text("State transfer: %llu pages", static_cast<unsigned long long>(st.pages_moved));
    if (st.playing)
        ImGui::Text("Tick %u, frames %llu, held %llu", st.tick, static_cast<unsigned long long>(st.frames),
                    static_cast<unsigned long long>(st.stalls));
    if (st.desyncs)
        ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "Out of sync %llu times, last: %s",
                           static_cast<unsigned long long>(st.desyncs), st.last_desync.c_str());
}

uint64_t now_us() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

std::string env_or(const char* name, const char* fallback) {
    const char* v = std::getenv(name);
    return v && *v ? v : fallback;
}

struct Page {
    std::unique_ptr<LobbyModel> lobby;
    char name[kMaxNameSize + 1] = {};
    char guest2[kMaxNameSize + 1] = "Player 2";
    char game_name[64] = "rac1 test";
    char relay[128] = {};
    char code[64] = {};
    char address[128] = {};
    int max_players = 4;
    bool lan = true, use_relay = true, pause = true, ready = false;
    bool drop_in = true;    // the sessions offer drop-in (a joiner may join a running game; RAC1_NET_DROP_IN=0: off)
    bool open_now = false;  // "Open this game": the host starts alone at once, friends drop in (multiplayer-menus.md U1)
    int rejoin = 0;         // how this machine last joined (1 the address, 2 the code): joined again the same way once on
                            // the host's level, after a refusal for its level (multiplayer-menus.md U2)
    int driver = 0;  // the game's setting byte 0: 0 the host's pad steers, 1 co-pilot, 2 two heroes (net_play.h)
    std::string last_event;
};

// testing: RAC1_NET_DROP_IN=1 on every machine: the sessions offer engine.drop_in, and a host's lobby sets its game
// setting byte 1, so a machine may join the game once it runs (docs/multi-hero-n.md 14)
bool drop_in_env() {
    const char* v = std::getenv("RAC1_NET_DROP_IN");
    return v != nullptr && std::strcmp(v, "0") != 0;
}
// the game settings: byte 0 the driver, byte 1 drop-in (only when on: a host without it sends one byte, as before)
std::vector<uint8_t> settings_of(int driver, bool drop_in) {
    std::vector<uint8_t> s{static_cast<uint8_t>(driver)};
    if (drop_in) s.push_back(1);
    return s;
}
std::vector<uint8_t> settings_of(int driver) { return settings_of(driver, drop_in_env()); }
bool drop_in_of(const std::vector<uint8_t>& gs) { return gs.size() >= 2 && gs[1] == 1; }

LobbyConfig lobby_config(const char* relay, bool drop_in) {
    LobbyConfig c;
    c.hello.game_id = 1;
    c.hello.build = "rac1-devtools-lobby";
    // (only this page's peers join each other; the game's frames go through Lockstep: net_play.h)
    c.hello.capabilities = {{"rac1.devplay", 1, true}, {kCapabilityLockstep, 1, true}};
    c.default_relay = relay;
    c.drop_in = drop_in;
    return c;
}
LobbyConfig lobby_config(const char* relay) { return lobby_config(relay, drop_in_env()); }

Page& page() {
    static Page p;
    static bool once = false;
    if (!once) {
        once = true;
        std::snprintf(p.name, sizeof p.name, "%s", env_or("RAC1_NET_NAME", env_or("USER", env_or("USERNAME", "Ratchet").c_str()).c_str()).c_str());
        std::snprintf(p.relay, sizeof p.relay, "%s", env_or("RAC1_NET_RELAY", "").c_str());
        const char* d = std::getenv("RAC1_NET_DROP_IN");
        p.drop_in = d == nullptr || std::strcmp(d, "0") != 0;  // (the tab: on unless RAC1_NET_DROP_IN=0)
        p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay, p.drop_in));
    }
    return p;
}

const char* state_name(LobbyState s) {
    switch (s) {
        case LobbyState::kIdle: return "idle";
        case LobbyState::kOpening: return "hosting (waiting for the relay's code)";
        case LobbyState::kHosting: return "hosting";
        case LobbyState::kFinding: return "asking the relay for the code";
        case LobbyState::kConnecting: return "connecting";
        case LobbyState::kLobby: return "in the lobby";
        case LobbyState::kRunning: return "running";
        case LobbyState::kEnded: return "ended";
    }
    return "?";
}

const char* why_name(LobbyEnd::Why w) {
    switch (w) {
        case LobbyEnd::Why::kNone: return "";
        case LobbyEnd::Why::kLeft: return "you left";
        case LobbyEnd::Why::kSession: return "the session ended";
        case LobbyEnd::Why::kBadCode: return "not a code";
        case LobbyEnd::Why::kNewerCode: return "a code from a newer build: update the game";
        case LobbyEnd::Why::kNoRelay: return "no relay set (RAC1_NET_RELAY or the field above)";
        case LobbyEnd::Why::kRelayUnreachable: return "could not reach the relay";
        case LobbyEnd::Why::kNoSuchCode: return "no game with this code (it may have ended)";
        case LobbyEnd::Why::kCannotOpen: return "could not open the port (another copy running?)";
    }
    return "?";
}

std::string lan_name(const LanServer& s) {
    std::string n(s.info.begin(), s.info.end());
    return n.empty() ? s.address.to_string() : n;
}

// the Online tab's "Open this game" (U1): two heroes, drop-in, up to 4; started alone once hosting (dev_net_lobby_frame)
void open_this_game(Page& p) {
    p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay, true));
    HostOptions o;
    o.local_names = {p.name};
    o.name = p.game_name;
    o.max_players = 4;
    o.lan = p.lan;
    o.relay = p.use_relay && p.relay[0] != 0;
    o.host_can_pause = p.pause;
    o.game_settings = settings_of(2, true);
    net_play_stop();
    p.lobby->host(o, now_us());
    p.ready = false;
    p.rejoin = 0;
    p.open_now = true;
}
// the tab's "Join address": the address typed in p.address
void join_typed_address(Page& p) {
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

// testing, windowed runs without clicks (Wayland: no input tools): the tab's buttons at a host frame, through the same
// code. RAC1_NET_UI_OPEN_AT=<frame> presses "Open this game"; RAC1_NET_UI_JOIN_AT=<frame>:<address> types the address
// and presses "Join address". <frame> counts this machine's host frames (dev_net_lobby_frame's calls)
void ui_script(Page& p) {
    static unsigned long long frames = 0;
    static long long open_at = -2, join_at = -1;
    static std::string join_address;
    if (open_at == -2) {
        open_at = -1;
        if (const char* v = std::getenv("RAC1_NET_UI_OPEN_AT")) open_at = std::atoll(v);
        if (const char* v = std::getenv("RAC1_NET_UI_JOIN_AT"); v != nullptr && std::strchr(v, ':') != nullptr) {
            join_at = std::atoll(v);
            join_address = std::strchr(v, ':') + 1;
        }
    }
    ++frames;
    if (open_at >= 0 && frames == static_cast<unsigned long long>(open_at)) {
        std::printf("[net] host frame %llu: \"Open this game\" (RAC1_NET_UI_OPEN_AT)\n", frames);
        std::fflush(stdout);
        open_this_game(p);
    }
    if (join_at >= 0 && frames == static_cast<unsigned long long>(join_at)) {
        std::printf("[net] host frame %llu: \"Join address\" %s (RAC1_NET_UI_JOIN_AT)\n", frames, join_address.c_str());
        std::fflush(stdout);
        std::snprintf(p.address, sizeof p.address, "%s", join_address.c_str());
        join_typed_address(p);
    }
}

}  // namespace

void dev_net_lobby_frame() {
    Page& p = page();
    ui_script(p);  // (testing: RAC1_NET_UI_OPEN_AT, RAC1_NET_UI_JOIN_AT)
    p.lobby->update(now_us());
    // (U2: refused by a running game for its level, this machine went there: the same join again)
    if (p.rejoin != 0 && (p.lobby->state() == LobbyState::kEnded || p.lobby->state() == LobbyState::kIdle) && net_play_travel_done()) {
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
            net_play_start(*p.lobby->session(), gs.empty() ? NetDriver::kHost : net_driver_of(gs[0]), drop_in_of(gs));
        }
        net_play_pump();
    } else if (net_play_active()) {
        net_play_stop();
    }
}

namespace {
struct Auto {
    int mode = -1;  // -1 not read; 0 off; 1 host; 2 join
    uint16_t port = kDefaultHostPort;
    std::string address;
    unsigned long long at = 300;
    size_t players = 2;
    uint8_t driver = 0;
    bool opened = false, started = false, failed = false;
    LobbyState logged = LobbyState::kIdle;
};
Auto g_auto;

void auto_read() {
    g_auto.mode = 0;
    const char* e = std::getenv("RAC1_NET_AUTO");
    if (e == nullptr || *e == 0) return;
    const std::string v = e;
    if (v.rfind("host", 0) == 0) {
        g_auto.mode = 1;
        if (v.size() > 5 && v[4] == ':') g_auto.port = static_cast<uint16_t>(std::atoi(v.c_str() + 5));
    } else if (v.rfind("join:", 0) == 0) {
        g_auto.mode = 2;
        g_auto.address = v.substr(5);
    } else {
        std::printf("[net] RAC1_NET_AUTO=%s: not host[:port] nor join:<address>[:port]; off\n", e);
        return;
    }
    if (const char* a = std::getenv("RAC1_NET_AUTO_AT")) g_auto.at = std::strtoull(a, nullptr, 10);
    if (const char* n = std::getenv("RAC1_NET_AUTO_PLAYERS")) g_auto.players = static_cast<size_t>(std::max(1, std::atoi(n)));
    if (const char* d = std::getenv("RAC1_NET_AUTO_DRIVER"))
        g_auto.driver = std::strcmp(d, "copilot") == 0 ? 1 : std::strcmp(d, "heroes") == 0 ? 2 : 0;
}
}  // namespace

// testing: RAC1_NET_AUTO_LOCAL=<k> (1..4) local players on this machine (heroes: docs/multi-hero-n.md 13), named
// "<name>", "<name>2", ...
std::vector<std::string> auto_names(const std::string& name) {
    int k = 1;
    if (const char* v = std::getenv("RAC1_NET_AUTO_LOCAL")) k = std::max(1, std::min(4, std::atoi(v)));
    std::vector<std::string> names{name};
    for (int i = 2; i <= k; ++i) names.push_back(name + std::to_string(i));
    return names;
}

bool dev_net_auto_frame(unsigned long long game_frame) {
    if (g_auto.mode < 0) auto_read();
    if (g_auto.mode == 2 && g_auto.started && net_play_travel_done()) {  // (U2: refused for its level, now there: again)
        net_play_stop();
        g_auto.started = g_auto.opened = false;
        g_auto.at = 0;
    }
    if (g_auto.mode == 0 || g_auto.started || g_auto.failed || game_frame < g_auto.at) return true;
    Page& p = page();
    if (!g_auto.opened) {
        g_auto.opened = true;
        const std::string name = g_auto.mode == 1 ? "host" : "guest";
        std::snprintf(p.name, sizeof p.name, "%s", name.c_str());
        LobbyConfig c = lobby_config("");
        c.host_port = g_auto.port;
        p.lobby = std::make_unique<LobbyModel>(c);
        if (g_auto.mode == 1) {
            HostOptions o;
            o.local_names = auto_names(name);
            o.name = "rac1 auto";
            o.max_players = static_cast<uint8_t>(std::max<size_t>(g_auto.players, drop_in_env() ? 4 : 2));
            o.relay = false;
            o.game_settings = settings_of(g_auto.driver);
            p.lobby->host(o, now_us());
        } else {
            std::string err;
            const Address at = UdpTransport::resolve(g_auto.address, kDefaultHostPort, &err);
            if (at.family == Address::Family::kNone) {
                std::printf("[net] cannot resolve %s: %s; offline\n", g_auto.address.c_str(), err.c_str());
                g_auto.failed = true;
                return true;
            }
            p.lobby->join_address(at, auto_names(name), now_us());
        }
        std::printf("[net] game frame %llu: %s\n", game_frame, g_auto.mode == 1 ? "hosting" : "joining");
    }
    LobbyModel& l = *p.lobby;
    l.update(now_us());
    SessionEvent e;
    while (l.poll(e)) {
    }
    if (l.state() != g_auto.logged) {
        g_auto.logged = l.state();
        std::printf("[net] lobby: %s\n", state_name(l.state()));
        std::fflush(stdout);
    }
    switch (l.state()) {
        case LobbyState::kEnded:
            std::printf("[net] lobby ended: %s %s; offline\n", why_name(l.end().why), l.end().detail.c_str());
            std::fflush(stdout);
            g_auto.failed = true;
            return true;
        case LobbyState::kHosting:
        case LobbyState::kLobby: {
            if (!p.ready) {
                p.ready = true;
                l.set_ready(true);
            }
            if (l.is_host()) {
                size_t ready = 0;
                for (const LobbyRow& r : l.rows()) ready += r.ready ? 1 : 0;
                if (l.rows().size() >= g_auto.players && ready == l.rows().size() && l.start(now_us())) {
                    std::printf("[net] game frame %llu: started with %zu players\n", game_frame, l.rows().size());
                    std::fflush(stdout);
                }
            }
            break;
        }
        default: break;
    }
    if (l.state() == LobbyState::kRunning && l.session()) {
        // (the host's driver its own; a guest's the host's setting)
        net_play_start(*l.session(), g_auto.driver != 0 ? net_driver_of(static_cast<uint8_t>(g_auto.driver))
                                     : l.game_settings().empty() ? NetDriver::kHost : net_driver_of(l.game_settings()[0]),
                       drop_in_of(l.game_settings()));
        g_auto.started = true;
        return true;  // (the play's own hook holds the frame from here: the state transfer first)
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));  // (a headless run holds here: the frames wait for the lobby)
    return false;
}

void tab_online() {
    Page& p = page();
    LobbyModel& l = *p.lobby;
    const LobbyState st = l.state();
    ImGui::TextWrapped("Testing page for online play (rac-engine LobbyModel): hosting, codes, the LAN list and the lobby "
                       "between two PCs; once started, the game itself in lockstep (every machine on the host's level first).");
    ImGui::Text("State: %s", state_name(st));
    if (st == LobbyState::kEnded) {
        ImGui::Text("Why: %s %s %s", why_name(l.end().why), l.end().reason != Reason::kNone ? reason_name(l.end().reason) : "",
                    l.end().detail.c_str());
        if (ImGui::Button("Back")) l.reset();
    }
    if (!p.last_event.empty()) ImGui::Text("Last: %s", p.last_event.c_str());
    ImGui::Separator();

    if (st == LobbyState::kIdle || st == LobbyState::kEnded) {
        ImGui::InputText("Your name", p.name, sizeof p.name);
        ImGui::InputText("Relay (host[:port])", p.relay, sizeof p.relay);
        ImGui::TextDisabled("(empty: none; rac-net-server --relay runs one)");
        if (ImGui::CollapsingHeader("Host", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::InputText("Game name (LAN list)", p.game_name, sizeof p.game_name);
            ImGui::SliderInt("Max players", &p.max_players, 2, 8);
            ImGui::Checkbox("On the LAN", &p.lan);
            ImGui::SameLine();
            ImGui::Checkbox("With a code (relay)", &p.use_relay);
            ImGui::Checkbox("Host can pause", &p.pause);
            ImGui::Combo("Driver", &p.driver, "The host's pad\0Co-pilot (every pad)\0Two heroes\0");
            if (ImGui::Checkbox("Drop-in (join a running game)", &p.drop_in)) {
                p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay, p.drop_in));  // (idle: joins and the LAN list use it)
                return;
            }
            // (docs/multiplayer-menus.md U1: the campaign's way, the host plays and opens its game; two heroes, drop-in)
            if (ImGui::Button("Open this game")) {
                open_this_game(p);
                return;
            }
            ImGui::SameLine();
            ImGui::TextDisabled("(start now with two heroes; friends join while it runs)");
            if (ImGui::Button("Host")) {
                p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay, p.drop_in));  // (the relay field may have changed)
                HostOptions o;
                o.local_names = {p.name};
                o.name = p.game_name;
                o.max_players = static_cast<uint8_t>(p.max_players);
                o.lan = p.lan;
                o.relay = p.use_relay && p.relay[0] != 0;
                o.host_can_pause = p.pause;
                o.game_settings = settings_of(p.driver, p.drop_in);
                net_play_stop();
                p.lobby->host(o, now_us());
                p.ready = false;
                p.rejoin = 0;
                return;
            }
        }
        if (ImGui::CollapsingHeader("Join", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::InputText("Code", p.code, sizeof p.code);
            ImGui::SameLine();
            if (ImGui::Button("Join code")) {
                net_play_stop();
                p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay, p.drop_in));
                p.lobby->join_code(p.code, {p.name}, now_us());
                p.ready = false;
                p.rejoin = 2;
                return;
            }
            ImGui::InputText("Address", p.address, sizeof p.address);
            ImGui::SameLine();
            if (ImGui::Button("Join address")) join_typed_address(p);
            l.browse_lan(true);  // (the list fills while this tab is open)
            ImGui::Text("On the LAN:");
            int i = 0;
            for (const LanServer& s : l.lan()) {
                ImGui::PushID(i++);
                ImGui::Text("%-24s %u/%u  %llu ms%s%s", lan_name(s).c_str(), s.players, s.max_players,
                            static_cast<unsigned long long>(s.rtt_us / 1000), s.compatible ? "" : "  (other version)",
                            s.full() ? "  (full)" : "");
                ImGui::SameLine();
                if (s.compatible && !s.full() && ImGui::SmallButton("Join")) {
                    l.join_lan(s, {p.name}, now_us());
                    p.ready = false;
                }
                ImGui::PopID();
            }
            if (l.lan().empty()) ImGui::TextDisabled("(none found yet)");
        }
        return;
    }
    l.browse_lan(false);

    // in a lobby, hosting or running
    const std::string code = l.code();
    if (l.is_host()) {
        if (!code.empty()) {
            ImGui::Text("Code: %s", code.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Copy")) ImGui::SetClipboardText(code.c_str());
        } else if (st == LobbyState::kOpening) {
            ImGui::Text("Code: (asking the relay)");
        }
        if (!l.relay_problem().empty()) ImGui::TextColored(ImVec4(1, 0.6f, 0.3f, 1), "Relay: %s (the LAN still works)", l.relay_problem().c_str());
    }
    ImGui::Text("Host can pause: %s", l.host_can_pause() ? "yes" : "no");
    if (l.is_host() && st != LobbyState::kRunning) {
        bool pause = l.host_can_pause();
        ImGui::SameLine();
        if (ImGui::Checkbox("##pause", &pause)) l.set_host_can_pause(pause);
    }
    {
        const std::vector<uint8_t> gs = l.game_settings();
        int driver = gs.empty() || gs[0] > 2 ? 0 : gs[0];  // (two heroes, 2, shown too)
        if (l.is_host() && st != LobbyState::kRunning) {
            if (ImGui::Combo("Driver##lobby", &driver, "The host's pad\0Co-pilot (every pad)\0Two heroes\0"))
                l.set_game_settings(settings_of(driver, drop_in_of(gs)));
        } else {
            ImGui::Text("Driver: %s", driver == 1 ? "co-pilot (every pad)" : driver == 2 ? "two heroes" : "the host's pad");
        }
    }
    ImGui::Separator();
    if (ImGui::BeginTable("rows", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Slot");
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Ready");
        ImGui::TableSetupColumn("Ping");
        ImGui::TableSetupColumn("Path");
        ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (const LobbyRow& r : l.rows()) {
            ImGui::PushID(r.slot);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%u", r.slot);
            ImGui::TableNextColumn();
            ImGui::Text("%s%s%s", r.name.c_str(), r.host ? "  (host)" : "", r.local ? "  (here)" : "");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.ready ? "yes" : "-");
            ImGui::TableNextColumn();
            if (r.ping_ms) ImGui::Text("%u ms", r.ping_ms);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(r.local ? "" : r.direct ? "direct" : "relay");
            ImGui::TableNextColumn();
            if (l.is_host() && !r.local && st != LobbyState::kRunning && ImGui::SmallButton("Kick")) l.kick(r.member);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (st == LobbyState::kRunning) {
        net_play_draw();
        if (ImGui::Button("Leave")) {
            net_play_stop();
            l.leave(now_us());
        }
        return;
    }

    // this machine's players (another pad pressing Start, in a real menu)
    if (l.can_change_local_players()) {
        std::vector<std::string> mine = l.local_players();
        ImGui::InputText("##guest2", p.guest2, sizeof p.guest2);
        ImGui::SameLine();
        if (ImGui::Button("Add a local player")) {
            mine.push_back(p.guest2);
            if (!l.set_local_players(mine)) p.last_event = "no room for another player";
            p.ready = false;
        }
        if (mine.size() > 1) {
            ImGui::SameLine();
            if (ImGui::Button("Remove the last")) {
                mine.pop_back();
                l.set_local_players(mine);
                p.ready = false;
            }
        }
    }
    if (ImGui::Checkbox("Ready", &p.ready)) l.set_ready(p.ready);
    if (l.is_host()) {
        ImGui::SameLine();
        if (ImGui::Button("Start")) {
            if (!l.start(now_us())) p.last_event = "not everyone is ready";
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Leave")) {
        net_play_stop();
        l.leave(now_us());
    }
}

// (the play's hook before each game frame: the scripted lobby, set once at start; net_play.h)
const bool g_auto_hook_set = (rac1::mp::g_auto_frame = dev_net_auto_frame, true);

}  // namespace rac1::devtools
