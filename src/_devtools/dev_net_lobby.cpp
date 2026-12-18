// src/_devtools/dev_net_lobby.cpp - the debug menu's Online tab (dev_net_lobby.h): rac::net::LobbyModel drawn with ImGui.
#include "dev_net_lobby.h"
#include <game/net/net_lobby.h>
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

#include <rac/net/code.h>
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
                              : st.driver == NetDriver::kFree    ? "free (each machine its own game, progress shared)"
                                                                 : "two heroes (the host player 1, the guest player 2)");
    if (st.driver == NetDriver::kFree)
        ImGui::Text("Progress: %llu sent, %llu applied", static_cast<unsigned long long>(st.progress_recorded),
                    static_cast<unsigned long long>(st.progress_applied));
    if (st.driver == NetDriver::kFree && !st.where.empty()) {  // (where everyone is: the session's presence directory)
        static const char* const kLevel[19] = {"Veldin", "Novalis", "Aridia", "Kerwan", "Eudora", "Rilgar", "Nebula G34",
                                               "Umbris", "Batalia", "Gaspar", "Orxon", "Pokitaru", "Hoven", "Gemlik Base",
                                               "Oltanis", "Quartu", "Kalebo III", "Drek's Fleet", "Veldin (Drek)"};
        ImGui::Text("Where everyone is:");
        for (const NetPlayStatus::Where& w : st.where) {
            const char* level = w.level < 0 ? "loading / title" : w.level < 19 ? kLevel[w.level] : "?";
            const char* mode = w.mode == 0 ? "playing" : w.mode == 2 || w.mode == 6 ? "in a scene" : w.mode == 5 ? "at a vendor" : "in a menu";
            ImGui::BulletText("%s%s: %s, %s", w.name.c_str(), w.me ? " (you)" : "", level, w.level < 0 ? "" : mode);
        }
    }
    ImGui::Text("State transfer: %llu pages", static_cast<unsigned long long>(st.pages_moved));
    if (st.playing)
        ImGui::Text("Tick %u, frames %llu, held %llu", st.tick, static_cast<unsigned long long>(st.frames),
                    static_cast<unsigned long long>(st.stalls));
    if (st.desyncs)
        ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "Out of sync %llu times, last: %s",
                           static_cast<unsigned long long>(st.desyncs), st.last_desync.c_str());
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

// testing, windowed runs without clicks (Wayland: no input tools): the tab's buttons at a host frame, through the same
// code. RAC1_NET_UI_OPEN_AT=<frame> presses "Open this game"; RAC1_NET_UI_JOIN_AT=<frame>:<address> types the address
// and presses "Join address". <frame> counts this machine's host frames (dev_net_lobby_frame's calls)
void ui_script(Lobby& p) {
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
        p.open_this_game();
    }
    if (join_at >= 0 && frames == static_cast<unsigned long long>(join_at)) {
        std::printf("[net] host frame %llu: \"Join address\" %s (RAC1_NET_UI_JOIN_AT)\n", frames, join_address.c_str());
        std::fflush(stdout);
        std::snprintf(p.address, sizeof p.address, "%s", join_address.c_str());
        p.join_address();
    }
}

}  // namespace

void dev_net_lobby_frame() {
    ui_script(lobby());  // (testing: RAC1_NET_UI_OPEN_AT, RAC1_NET_UI_JOIN_AT)
    lobby_frame();
}

namespace {
struct Auto {
    int mode = -1;  // -1 not read; 0 off; 1 host; 2 join an address; 3 join a code; 4 join the code in a file
    uint16_t port = kDefaultHostPort;
    std::string address;
    unsigned long long at = 300;
    size_t players = 2;
    uint8_t driver = 0;
    bool opened = false, started = false, failed = false;
    LobbyState logged = LobbyState::kIdle;
    bool code_told = false, rows_told = false;
    int join_tries = 0;  // (a guest that found no host yet: joins again every second, up to 120 times)
    uint64_t join_again_us = 0;
};
Auto g_auto;

// testing, a code join (multiplayer-menus.md 9): the code in RAC1_NET_AUTO=join:code-file:<path>, as the scripted host
// wrote it (RAC1_NET_CODE_FILE); "" until it is there
std::string code_from_file(const std::string& path) {
    std::string s;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char buf[256];
        const size_t n = std::fread(buf, 1, sizeof buf - 1, f);
        std::fclose(f);
        s.assign(buf, n);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    }
    return s;
}

void auto_read() {
    g_auto.mode = 0;
    const char* e = std::getenv("RAC1_NET_AUTO");
    if (e == nullptr || *e == 0) return;
    const std::string v = e;
    if (v.rfind("host", 0) == 0) {
        g_auto.mode = 1;
        if (v.size() > 5 && v[4] == ':') g_auto.port = static_cast<uint16_t>(std::atoi(v.c_str() + 5));
    } else if (v.rfind("join:code-file:", 0) == 0) {
        g_auto.mode = 4;
        g_auto.address = v.substr(15);
    } else if (v.rfind("join:", 0) == 0) {
        // (a code, "K7QM-2XA" or "K7QM-2XA@relay[:port]", joins through that relay, or RAC1_NET_RELAY's; else an address)
        g_auto.address = v.substr(5);
        if (g_auto.address.rfind("code:", 0) == 0) g_auto.address = g_auto.address.substr(5);
        SessionCode sc;
        g_auto.mode = parse_code(g_auto.address, sc) ? 3 : 2;
    } else {
        std::printf("[net] RAC1_NET_AUTO=%s: not host[:port], join:<address>[:port], join:<code>[@relay] nor "
                    "join:code-file:<path>; off\n", e);
        return;
    }
    if (const char* a = std::getenv("RAC1_NET_AUTO_AT")) g_auto.at = std::strtoull(a, nullptr, 10);
    if (const char* n = std::getenv("RAC1_NET_AUTO_PLAYERS")) g_auto.players = static_cast<size_t>(std::max(1, std::atoi(n)));
    if (const char* d = std::getenv("RAC1_NET_AUTO_DRIVER"))
        g_auto.driver = std::strcmp(d, "copilot") == 0 ? 1 : std::strcmp(d, "heroes") == 0 ? 2 : std::strcmp(d, "free") == 0 ? 3
                       : std::strcmp(d, "independent") == 0 ? kIndependentDriver : 0;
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
    Lobby& p = lobby();
    if (!g_auto.opened && now_us() < g_auto.join_again_us) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return false;
    }
    if (!g_auto.opened) {
        g_auto.opened = true;
        const std::string name = g_auto.mode == 1 ? "host" : "guest";
        std::snprintf(p.name, sizeof p.name, "%s", name.c_str());
        LobbyConfig c = lobby_config(p.relay);  // (RAC1_NET_RELAY: a host gets a code there, a code joins through it)
        c.host_port = g_auto.port;
        p.lobby = std::make_unique<LobbyModel>(c);
        if (g_auto.mode == 1) {
            HostOptions o;
            o.local_names = auto_names(name);
            o.name = "rac1 auto";
            o.max_players = static_cast<uint8_t>(std::max<size_t>(g_auto.players, drop_in_env() ? 4 : 2));
            o.relay = p.relay[0] != 0;  // (a code too when RAC1_NET_RELAY names a relay: multiplayer-menus.md 9)
            o.game_settings = settings_of(g_auto.driver);
            p.lobby->host(o, now_us());
        } else if (g_auto.mode >= 3) {
            const std::string code = g_auto.mode == 4 ? code_from_file(g_auto.address) : g_auto.address;
            if (code.empty()) {  // (the host has not written it yet: asked again next frame)
                g_auto.opened = false;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                return false;
            }
            std::snprintf(p.code, sizeof p.code, "%s", code.c_str());
            if (!p.lobby->join_code(code, auto_names(name), now_us())) {
                std::printf("[net] the code %s cannot be joined (no relay: RAC1_NET_RELAY or code@relay); offline\n", code.c_str());
                g_auto.failed = true;
                return true;
            }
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
        std::printf("[net] game frame %llu: %s%s%s\n", game_frame, g_auto.mode == 1 ? "hosting" : "joining",
                    g_auto.mode >= 3 ? " with the code " : "", g_auto.mode >= 3 ? p.code : "");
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
    // (the host's code, once the relay gave it: printed, and written to RAC1_NET_CODE_FILE for a scripted guest's
    // join:code-file:; a relay that failed is said, the LAN still works)
    if (g_auto.mode == 1 && !g_auto.code_told && (!l.code().empty() || !l.relay_problem().empty())) {
        g_auto.code_told = true;
        if (!l.code().empty()) {
            std::printf("[net] the code: %s (relay %s, punching %s)\n", l.code().c_str(), p.relay, std::getenv("RAC1_NET_PUNCH") && std::strcmp(std::getenv("RAC1_NET_PUNCH"), "0") == 0 ? "off" : "on");
            if (const char* f = std::getenv("RAC1_NET_CODE_FILE")) {
                const std::string tmp = std::string(f) + ".tmp";
                if (FILE* out = std::fopen(tmp.c_str(), "wb")) {
                    std::fprintf(out, "%s\n", l.code().c_str());
                    std::fclose(out);
                    std::rename(tmp.c_str(), f);
                }
            }
        } else {
            std::printf("[net] the relay %s failed: %s (the LAN only)\n", p.relay, l.relay_problem().c_str());
        }
        std::fflush(stdout);
    }
    switch (l.state()) {
        case LobbyState::kEnded:
            // (a guest started before its host, or the host not listening yet: the join again in a second)
            if (g_auto.mode >= 2 && ++g_auto.join_tries <= 120 && l.end().why != LobbyEnd::Why::kNoRelay) {
                std::printf("[net] game frame %llu: no host yet (%s %s), joining again in a second (%d)\n", game_frame,
                            why_name(l.end().why), l.end().detail.c_str(), g_auto.join_tries);
                std::fflush(stdout);
                g_auto.opened = false;
                g_auto.logged = LobbyState::kIdle;
                g_auto.join_again_us = now_us() + 1'000'000;
                return false;
            }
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
                    for (const LobbyRow& r : l.rows())  // (each player's path: direct, or through the relay)
                        if (!r.local) std::printf("[net] player %s: %s, ping %u ms\n", r.name.c_str(), r.direct ? "direct" : "relayed", r.ping_ms);
                    std::fflush(stdout);
                }
            }
            break;
        }
        default: break;
    }
    if (l.state() == LobbyState::kRunning && l.session()) {
        // (the host's driver its own; a guest's the host's setting)
        net_play_start(*l.session(), g_auto.driver != 0 ? net_driver_of(static_cast<uint8_t>(g_auto.driver == kIndependentDriver ? 3 : g_auto.driver))
                                     : l.game_settings().empty() ? NetDriver::kHost : net_driver_of(l.game_settings()[0]),
                       GameSettings::of(l.game_settings()).drop_in, GameSettings::of(l.game_settings()).independent,
                       GameSettings::of(l.game_settings()).synced);
        g_auto.started = true;
        return true;  // (the play's own hook holds the frame from here: the state transfer first)
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));  // (a headless run holds here: the frames wait for the lobby)
    return false;
}

void tab_online() {
    Lobby& p = lobby();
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
                p.open_this_game();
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
                p.join_code();
                return;
            }
            ImGui::InputText("Address", p.address, sizeof p.address);
            ImGui::SameLine();
            if (ImGui::Button("Join address")) p.join_address();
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
        int driver = gs.empty() || gs[0] > 3 ? 0 : gs[0];  // (two heroes, 2, and free, 3, shown too)
        if (l.is_host() && st != LobbyState::kRunning) {
            if (ImGui::Combo("Driver##lobby", &driver, "The host's pad\0Co-pilot (every pad)\0Two heroes\0Free (own games)\0"))
                l.set_game_settings(settings_of(driver, GameSettings::of(gs).drop_in));
        } else {
            ImGui::Text("Driver: %s", driver == 1   ? "co-pilot (every pad)"
                                      : driver == 2 ? "two heroes"
                                      : driver == 3 ? "free (own games)"
                                                    : "the host's pad");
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
