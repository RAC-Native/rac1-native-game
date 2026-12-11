// src/game/net/mp_page.cpp - see mp_page.h.
#include "mp_page.h"
#include "net_lobby.h"
#include "net_play.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace rac1::mp {

using namespace rac::net;

namespace {

bool g_open = false;
bool g_select_was = false;  // (Select held at the last frame: an edge opens or closes)

// the game's look: a dark box with rounded corners, grey text, a pale highlight
void style_push() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 18));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10, 10));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.03f, 0.05f, 0.10f, 0.82f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.55f, 0.65f, 0.80f, 0.60f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.80f, 0.82f, 0.86f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.12f, 0.18f, 0.30f, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.25f, 0.38f, 0.60f, 0.95f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.35f, 0.50f, 0.75f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_NavHighlight, ImVec4(0.95f, 0.80f, 0.25f, 1.0f));
}
void style_pop() {
    ImGui::PopStyleColor(7);
    ImGui::PopStyleVar(4);
}

const char* state_text(LobbyState s) {
    switch (s) {
        case LobbyState::kIdle: return "Not connected";
        case LobbyState::kOpening: return "Opening (asking the relay for a code)";
        case LobbyState::kHosting: return "Open to friends";
        case LobbyState::kFinding: return "Looking for the game";
        case LobbyState::kConnecting: return "Connecting";
        case LobbyState::kLobby: return "In the lobby";
        case LobbyState::kRunning: return "Playing together";
        case LobbyState::kEnded: return "Ended";
    }
    return "";
}

void do_open() {
    Lobby& p = lobby();
    open_this_game(p);
    std::printf("[mp] the Multiplayer page: Open to friends\n");
    std::fflush(stdout);
}
void do_close_or_leave() {
    Lobby& p = lobby();
    const bool host = p.lobby->is_host();
    net_play_stop();
    p.lobby->leave(now_us());
    p.rejoin = 0;
    std::printf("[mp] the Multiplayer page: %s\n", host ? "Close to friends" : "Leave");
    std::fflush(stdout);
}
void do_join(const char* address) {
    Lobby& p = lobby();
    std::snprintf(p.address, sizeof p.address, "%s", address);
    join_typed_address(p);
    std::printf("[mp] the Multiplayer page: Join %s\n", address);
    std::fflush(stdout);
}
void do_kick(uint8_t member) {
    Lobby& p = lobby();
    const bool ok = p.lobby->kick(member);
    std::printf("[mp] the Multiplayer page: Remove member %u%s\n", static_cast<unsigned>(member), ok ? "" : " (refused)");
    std::fflush(stdout);
}

// testing: RAC1_MP_PAGE_SCRIPT=<host frame>:<action>,... (mp_page.h)
struct Press {
    unsigned long long frame = 0;
    std::string action;
};
void script_step(unsigned long long frames) {
    static bool read = false;
    static std::vector<Press> presses;
    static unsigned long long last = ~0ull;  // (a frame held over the network comes again: its presses once)
    if (frames == last) return;
    last = frames;
    if (!read) {
        read = true;
        if (const char* v = std::getenv("RAC1_MP_PAGE_SCRIPT")) {
            std::string s = v;
            size_t at = 0;
            while (at < s.size()) {
                size_t end = s.find(',', at);
                if (end == std::string::npos) end = s.size();
                const std::string item = s.substr(at, end - at);
                const size_t colon = item.find(':');
                if (colon != std::string::npos) presses.push_back({std::strtoull(item.c_str(), nullptr, 10), item.substr(colon + 1)});
                at = end + 1;
            }
        }
    }
    for (const Press& pr : presses) {
        if (pr.frame != frames) continue;
        std::printf("[mp] game frame %llu: RAC1_MP_PAGE_SCRIPT %s\n", frames, pr.action.c_str());
        std::fflush(stdout);
        if (pr.action == "open") g_open = true;
        else if (pr.action == "close") g_open = false;
        else if (pr.action == "host") do_open();
        else if (pr.action == "leave") do_close_or_leave();
        else if (pr.action.rfind("join:", 0) == 0) do_join(pr.action.c_str() + 5);
        else if (pr.action.rfind("kick:", 0) == 0) do_kick(static_cast<uint8_t>(std::atoi(pr.action.c_str() + 5)));
    }
}

}  // namespace

bool page_open() { return g_open; }

void page_pad(unsigned long long game_frame, uint8_t packet[6], int32_t game_mode) {
    // (the lobby pumped here when nothing else does: a headless run has no debug menu to call lobby_frame each host frame;
    // not with the scripted lobby, RAC1_NET_AUTO, which drives the same lobby its own way)
    static const bool auto_lobby = std::getenv("RAC1_NET_AUTO") != nullptr;
    if (!g_lobby_pumped && !auto_lobby) lobby_frame();
    g_lobby_pumped = false;
    script_step(game_frame);
    // (the packet's buttons are pressed-low: byte 0 bit 0 is Select)
    const bool select = (packet[0] & 0x01) == 0;
    if (select && !g_select_was && (game_mode == 3 || g_open)) {
        g_open = !g_open;
        std::printf("[mp] the Multiplayer page %s\n", g_open ? "opened" : "closed");
        std::fflush(stdout);
    }
    g_select_was = select;
    if (g_open) {  // (the game sees an idle pad while the page is open)
        packet[0] = packet[1] = 0xff;
        packet[2] = packet[3] = packet[4] = packet[5] = 0x7f;
    }
}

void page_draw() {
    if (ImGui::IsKeyPressed(ImGuiKey_F4, false)) g_open = !g_open;
    if (!g_open) return;
    Lobby& p = lobby();
    LobbyModel& l = *p.lobby;
    const LobbyState st = l.state();
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(560.0f, io.DisplaySize.x - 40), 0), ImGuiCond_Always);
    style_push();
    ImGui::SetNextWindowFocus();
    ImGui::Begin("Multiplayer##mp_page", nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::SetWindowFontScale(1.4f);
    ImGui::TextUnformatted("MULTIPLAYER");
    ImGui::SetWindowFontScale(1.15f);
    ImGui::Separator();
    ImGui::Text("%s", state_text(st));
    if (st == LobbyState::kEnded && !l.end().detail.empty()) ImGui::TextWrapped("%s", l.end().detail.c_str());
    const NetPlayStatus ps = net_play_status();
    if (ps.active && !ps.message.empty()) ImGui::TextWrapped("%s", ps.message.c_str());
    if (ps.desyncs) ImGui::TextColored(ImVec4(1, 0.45f, 0.35f, 1), "Out of sync (%llu)", static_cast<unsigned long long>(ps.desyncs));
    ImGui::Spacing();

    const float w = ImGui::GetContentRegionAvail().x;
    if (st == LobbyState::kIdle || st == LobbyState::kEnded) {
        if (ImGui::Button("Open to friends", ImVec2(w, 0))) do_open();
        ImGui::TextDisabled("Friends join while you play (up to 4 players).");
        ImGui::Spacing();
        ImGui::SetNextItemWidth(w * 0.65f);
        ImGui::InputText("##mp_address", p.address, sizeof p.address);
        ImGui::SameLine();
        if (ImGui::Button("Join address", ImVec2(-1, 0))) do_join(p.address);
    } else {
        if (l.is_host()) {
            const std::string code = l.code();
            if (!code.empty()) ImGui::Text("Code: %s", code.c_str());
            else if (p.lan) ImGui::Text("On the LAN (port %u)", static_cast<unsigned>(kDefaultHostPort));
            if (!l.relay_problem().empty()) ImGui::TextDisabled("Relay: %s", l.relay_problem().c_str());
        }
        ImGui::Spacing();
        ImGui::TextUnformatted("Players");
        for (const LobbyRow& r : l.rows()) {
            ImGui::PushID(r.member * 8 + r.slot);
            ImGui::Text("P%u  %s%s%s", static_cast<unsigned>(r.slot + 1), r.name.c_str(), r.host ? "  (host)" : "", r.local ? "  (you)" : "");
            if (r.ping_ms) {
                ImGui::SameLine();
                ImGui::TextDisabled("%u ms", r.ping_ms);
            }
            if (l.is_host() && !r.local && !r.host) {
                ImGui::SameLine(w - 90);
                if (ImGui::SmallButton("Remove")) do_kick(r.member);
            }
            ImGui::PopID();
        }
        ImGui::Spacing();
        if (ImGui::Button(l.is_host() ? "Close to friends" : "Leave", ImVec2(w, 0))) do_close_or_leave();
    }
    ImGui::Spacing();
    if (ImGui::Button("Back", ImVec2(w, 0))) g_open = false;
    ImGui::TextDisabled("Select: close");
    ImGui::End();
    style_pop();
}

}  // namespace rac1::mp
