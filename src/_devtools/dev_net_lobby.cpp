// src/_devtools/dev_net_lobby.cpp - the debug menu's Online tab (dev_net_lobby.h): rac::net::LobbyModel drawn with ImGui.
#include "dev_net_lobby.h"
#include "dev_net_play.h"

#include <imgui.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <rac/net/lobby.h>

namespace rac1::devtools {

namespace {

using namespace rac::net;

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
    int driver = 0;  // the game's setting byte 0: 0 the host's pad steers, 1 co-pilot (dev_net_play.h)
    std::string last_event;
};

LobbyConfig lobby_config(const char* relay) {
    LobbyConfig c;
    c.hello.game_id = 1;
    c.hello.build = "rac1-devtools-lobby";
    // (only this page's peers join each other; the game's frames go through Lockstep: dev_net_play.h)
    c.hello.capabilities = {{"rac1.devplay", 1, true}, {kCapabilityLockstep, 1, true}};
    c.default_relay = relay;
    return c;
}

Page& page() {
    static Page p;
    static bool once = false;
    if (!once) {
        once = true;
        std::snprintf(p.name, sizeof p.name, "%s", env_or("RAC1_NET_NAME", env_or("USER", env_or("USERNAME", "Ratchet").c_str()).c_str()).c_str());
        std::snprintf(p.relay, sizeof p.relay, "%s", env_or("RAC1_NET_RELAY", "").c_str());
        p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay));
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

}  // namespace

void dev_net_lobby_frame() {
    Page& p = page();
    p.lobby->update(now_us());
    SessionEvent e;
    while (p.lobby->poll(e)) {
        switch (e.kind) {
            case SessionEvent::Kind::kMemberLeft: p.last_event = "member " + std::to_string(e.member) + " left"; break;
            case SessionEvent::Kind::kStarted: p.last_event = "started, seed " + std::to_string(e.seed); break;
            default: break;
        }
    }
    // once running the game drives the session: dev_net_play.h (its Lockstep pumps it)
    if (p.lobby->state() == LobbyState::kRunning && p.lobby->session()) {
        if (!net_play_active()) {
            const std::vector<uint8_t> gs = p.lobby->game_settings();
            net_play_start(*p.lobby->session(), !gs.empty() && gs[0] == 1 ? NetDriver::kCopilot : NetDriver::kHost);
        }
        net_play_pump();
    } else if (net_play_active()) {
        net_play_stop();
    }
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
            ImGui::Combo("Driver", &p.driver, "The host's pad\0Co-pilot (every pad)\0");
            if (ImGui::Button("Host")) {
                p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay));  // (the relay field may have changed)
                HostOptions o;
                o.local_names = {p.name};
                o.name = p.game_name;
                o.max_players = static_cast<uint8_t>(p.max_players);
                o.lan = p.lan;
                o.relay = p.use_relay && p.relay[0] != 0;
                o.host_can_pause = p.pause;
                o.game_settings = {static_cast<uint8_t>(p.driver)};
                net_play_stop();
                p.lobby->host(o, now_us());
                p.ready = false;
                return;
            }
        }
        if (ImGui::CollapsingHeader("Join", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::InputText("Code", p.code, sizeof p.code);
            ImGui::SameLine();
            if (ImGui::Button("Join code")) {
                net_play_stop();
                p.lobby = std::make_unique<LobbyModel>(lobby_config(p.relay));
                p.lobby->join_code(p.code, {p.name}, now_us());
                p.ready = false;
                return;
            }
            ImGui::InputText("Address", p.address, sizeof p.address);
            ImGui::SameLine();
            if (ImGui::Button("Join address")) {
                std::string err;
                const Address at = UdpTransport::resolve(p.address, kDefaultHostPort, &err);
                if (at.family == Address::Family::kNone) p.last_event = err.empty() ? "cannot resolve" : err;
                else l.join_address(at, {p.name}, now_us());
                p.ready = false;
            }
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
        int driver = !gs.empty() && gs[0] == 1 ? 1 : 0;
        if (l.is_host() && st != LobbyState::kRunning) {
            if (ImGui::Combo("Driver##lobby", &driver, "The host's pad\0Co-pilot (every pad)\0"))
                l.set_game_settings({static_cast<uint8_t>(driver)});
        } else {
            ImGui::Text("Driver: %s", driver == 1 ? "co-pilot (every pad)" : "the host's pad");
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

}  // namespace rac1::devtools
