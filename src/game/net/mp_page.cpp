// src/game/net/mp_page.cpp - see mp_page.h.
#include "mp_page.h"
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_buttons.h>
#endif
#include <game/ovl/level_change.h>  // (testing: level_exit_busy, RAC1_MP_PAGE_SCRIPT leave-in-load)
#include <game/save/save_system.h>
#include "mp_painter.h"
#include "mp_screens.h"
#include <game/enhance/options_ui.hpp>
#include <game/enhance/online_labels.h>
#include <host/menu_pointer.h>
#include <game/enhance/ee_text.h>  // (the menus' strings as the PS2's bytes)
#include "net_lobby.h"
#include "net_play.h"
#include "mp_texts.h"
#include "players.h"
#include "duel.h"
#include "race.h"

#include <GLFW/glfw3.h>
#include "free_vendor.h"
#include "room_menu.h"

#include <imgui.h>
#include <platform/platform.h>
#include <host/host_input.h>  // (the device last pressed)
#include <game/ovl/frame_stages.h>
#include <game/render/mrp_lod.h>
#include <game/render/render_view.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/vendor_tr.h>
#include <game/hero/hero.h>
#include <game/ovl/ovl_reloc.h>
#include <game/boot/front_end.h>  // (boot_active: the title's page, U5)
#include <game/enhance/mp_menu.h>    // (the game's own menus: G1-G4)
#include <game/enhance/movie_subtitles.h>  // (the chat over the movies)

#include <rac/net/chat.h>
#include <game/net/chat_commands.h>  // (a typed "/" line is a command; its local answers drawn with the chat)
#include <rac/net/text_pad.h>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <iterator>
#include <cstdio>
#include <atomic>
#include <mutex>
#include <cstdlib>
#include <cstring>
#include <host/level_slots.h>
#include <host/update_check.h>
#include <rac/net/session.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#if defined(__WIIU__)
#include <unistd.h>  // (gethostname: the console's address)
#endif

namespace rac1 {
int32_t game_start_level();  // (graphics.cpp's: the level the game about to start is on)
}

namespace rac1::mp {

using namespace rac::net;

namespace {

void hd_surface(MpSurface, int, uint32_t);
void hd_pointer(uint32_t);
int hd_mode(int);
bool hd_archive();
bool g_open = false;
bool g_select_was = false;  // (Select held at the last frame: an edge opens or closes)
// F5a (docs/multiplayer-modes.md 15): free mode's pause page in a room: the world is everyone's, so Start opens this
// machine's own page instead of the game's pause menu (Start and Select never reach the room's world), and its hero
// stands idle while it is open
bool g_room_pause = false;
bool g_start_was = false;
bool g_circle_was = false;
bool g_triangle_was = false;  // (Triangle at a Vendor in a room: this player's Vendor)
bool g_map_was = false;  // (Select or R3 in a room: this player's own map)
// F5b (15.4): the room's Vendor page: opened by Start at a Vendor; its list made at each game frame boundary (the game's
// thread) and drawn by the host's (a copy under the lock); a purchase asked by the page goes out at the next boundary
bool g_vendor_open = false;
bool g_vendor_pda = false;     // (opened by the PDA: ammo only, at its prices)
int32_t g_vendor_level = 0;    // (the planet it was opened on)
bool g_menu_wanted = false;    // (Start pressed before the room was there: this player's menu as soon as it is)
// the title's Host: the game opened to friends at the first frame in play (game mode 0), with the mode chosen there
bool g_host_on_play = false;
void host_on_play(bool on) {
    g_host_on_play = on;
    std::printf("[mp] the Multiplayer page: Host %s\n", on ? "asked on the title: opened once the game plays" : "cancelled");
    std::fflush(stdout);
}
std::mutex g_vendor_mutex;
VendorList g_vendor_list;
struct VendorAsk {
    bool on = false;
    int32_t item = 0;
    bool ammo = false;
    int32_t count = 0;
} g_vendor_ask;
void vendor_set(bool on, const char* why) {
    if (g_vendor_open == on) return;
    g_vendor_open = on;
    g_vendor_pda = false;
    g_vendor_level = lw(0x0015ed84);
    {
        std::lock_guard<std::mutex> lock(g_vendor_mutex);
        g_vendor_list = {};
        g_vendor_ask = {};
    }
    std::printf("[mp] the room's Vendor page %s (%s)\n", on ? "opened" : "closed", why);
    std::fflush(stdout);
}
void room_pause_set(bool on, const char* why) {
    if (g_room_pause == on) return;
    g_room_pause = on;
    std::printf("[mp] the room's pause page %s (%s)\n", on ? "opened" : "closed", why);
    std::fflush(stdout);
}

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


void recent_add(bool code, const std::string& what);  // (U5, below)

std::atomic<bool> emergency_leave{false};

void do_open() {
    Lobby& p = lobby();
    p.open_this_game();
    std::printf("[mp] the Multiplayer page: Open to friends (%s)\n",
                !p.open_free ? "together" : p.open_independent ? "independent: nothing shared" : "free: each their own game");
    std::fflush(stdout);
}
void do_close_or_leave() {
    Lobby& p = lobby();
    const bool host = p.lobby->is_host();
    net_play_stop();
    p.wait = Lobby::Wait::kNo;
    p.lobby->leave(now_us());
    p.rejoin = 0;
    std::printf("[mp] the Multiplayer page: %s\n", host ? "Close to friends" : "Leave");
    std::fflush(stdout);
}
void do_join(const char* address) {
    g_joined_build.clear();
    Lobby& p = lobby();
    std::snprintf(p.address, sizeof p.address, "%s", address);
    p.join_address();
    recent_add(false, p.address);
    std::printf("[mp] the Multiplayer page: Join %s\n", address);
    std::fflush(stdout);
}
// ---- U5: this machine's multiplayer settings and its recent games (multiplayer-menus.md U5) ----
// <config>/multiplayer.txt (RAC1_MP_FILE instead): "name <name>", "relay <@host[:port]>", "server <the online list's
// address>" (none: the project's), "public 1" / "public 0" (a game opened is on that list, or for friends with its code; no line: public,
// so that two players see each other's games without a code), "by_address 1" / "by_address 0" (Allow Joining by Address,
// net_lobby.h; no line: off), "recent code <code>",
// "recent address <address>" (the last five joined, newest first). RAC1_NET_NAME / RAC1_NET_RELAY still win.
struct Recent {
    bool code = false;  // a code, else an address
    std::string what;
};
std::vector<Recent> g_recent;
bool g_prefs_read = false;

std::filesystem::path prefs_file() {
    if (const char* f = std::getenv("RAC1_MP_FILE")) return f;
    if (const std::filesystem::path d = platform::config_dir(); !d.empty()) return d / "multiplayer.txt";
    return "multiplayer.txt";
}
std::string g_screens_layout;  // the others' screens' places (mp_screens.h), as the file has them
void prefs_write() {
    const Lobby& p = lobby();
    const std::filesystem::path f = prefs_file();
    std::error_code ec;
    if (f.has_parent_path()) std::filesystem::create_directories(f.parent_path(), ec);
    std::ofstream o(f);
    if (!o) return;
    o << "# RAC1 multiplayer: the Multiplayer page's settings and recent games\n";
    o << "name " << p.name << "\n";
    if (p.relay[0] != 0) o << "relay " << p.relay << "\n";
    if (p.server[0] != 0) o << "server " << p.server << "\n";
    o << "public " << (p.listed ? 1 : 0) << "\n";
    o << "by_address " << (g_by_address ? 1 : 0) << "\n";
    if (!g_screens_layout.empty()) o << "screens " << g_screens_layout << "\n";
    o << "game_chat " << game_chat()->settings() << "\n";
    for (const Recent& r : g_recent) o << "recent " << (r.code ? "code " : "address ") << r.what << "\n";
}
void prefs_read() {
    if (g_prefs_read) return;
    g_prefs_read = true;
    Lobby& p = lobby();
    p.listed = true;
    std::ifstream in(prefs_file());
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        const size_t sp = line.find(' ');
        if (sp == std::string::npos) continue;
        const std::string key = line.substr(0, sp), value = line.substr(sp + 1);
        if (key == "name" && std::getenv("RAC1_NET_NAME") == nullptr && !value.empty()) std::snprintf(p.name, sizeof p.name, "%s", value.c_str());
        else if (key == "relay" && std::getenv("RAC1_NET_RELAY") == nullptr) std::snprintf(p.relay, sizeof p.relay, "%s", value.c_str());
        else if (key == "server") std::snprintf(p.server, sizeof p.server, "%s", value.c_str());
        else if (key == "screens") g_screens_layout = value, screens_set_layout(value);
        else if (key == "game_chat") game_chat()->set_settings(value);
        else if (key == "public") p.listed = value == "1";
        else if (key == "by_address") g_by_address = value == "1";
        else if (key == "recent" && g_recent.size() < 5) {
            const size_t sp2 = value.find(' ');
            if (sp2 == std::string::npos) continue;
            const std::string kind = value.substr(0, sp2), what = value.substr(sp2 + 1);
            if ((kind == "code" || kind == "address") && !what.empty()) g_recent.push_back({kind == "code", what});
        }
    }
}
void recent_add(bool code, const std::string& what) {
    if (what.empty()) return;
    g_recent.erase(std::remove_if(g_recent.begin(), g_recent.end(), [&](const Recent& r) { return r.code == code && r.what == what; }),
                   g_recent.end());
    g_recent.insert(g_recent.begin(), {code, what});
    if (g_recent.size() > 5) g_recent.resize(5);
    prefs_write();
}
void do_join_code(const char* code) {
    g_joined_build.clear();  // (no row: the refusal says what the handshake tells)
    Lobby& p = lobby();
    std::snprintf(p.code, sizeof p.code, "%s", code);
    p.join_code();
    recent_add(true, p.code);
    std::printf("[mp] the Multiplayer page: Join code %s\n", p.code);
    std::fflush(stdout);
}
// the n-th game the LAN list shows (joined by its address: a refusal for the level joins it again the same way, U2)
void do_join_lan(size_t n) {
    g_joined_build.clear();  // (no row: the refusal says what the handshake tells)
    Lobby& p = lobby();
    const std::vector<LanServer>& lan = p.lobby->lan();
    if (n >= lan.size() || !lan[n].compatible || lan[n].full()) {
        std::printf("[mp] the Multiplayer page: no LAN game %zu to join (%zu listed)\n", n, lan.size());
        std::fflush(stdout);
        return;
    }
    const std::string at = lan[n].address.to_string();
    std::snprintf(p.address, sizeof p.address, "%s", at.c_str());
    p.join_address();
    recent_add(false, at);
    std::printf("[mp] the Multiplayer page: Join the LAN game %s\n", at.c_str());
    std::fflush(stdout);
}

// a game of the online list joined (not among the recent ones: its code ends with it)
void do_join_network(const std::string& id, const std::string& name) {
    const bool ok = lobby().join_listed(id);
    std::printf("[mp] the Multiplayer page: Join %s of the online list%s\n", name.c_str(), ok ? "" : " (no longer possible)");
    std::fflush(stdout);
}

// "Choose your save" (U5): the player part this machine brings at its join, -1 the new player's (the bytes in place)
int g_save_slot = -1;
bool g_save_joined = false;  // a game joined with that part (its drop waits for it)
std::string g_save_note;
void do_choose_save(int slot) {
    g_save_note.clear();
    g_save_joined = false;
    if (slot < 0) {
        g_save_slot = -1;
        players_set_own_part({});
    } else {
        std::vector<uint8_t> part;
        std::string why;
        if (players_part_of_slot(slot, part, why)) {
            g_save_slot = slot;
            players_set_own_part(part);
        } else {
            g_save_slot = -1;
            players_set_own_part({});
            g_save_note = why;
        }
    }
    std::printf("[mp] the Multiplayer page: you bring %s%s%s\n", g_save_slot < 0 ? "a new player" : ("save slot " + std::to_string(g_save_slot + 1)).c_str(),
                g_save_note.empty() ? "" : " - ", g_save_note.c_str());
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
#if defined(__WIIU__)
int g_script_close = 0;  // (testing: RAC1_MP_PAGE_SCRIPT room-close)
#endif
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
    // ("leave-in-load": from its frame, the leave at the first frame of a level exit, its loading screen up: the session's
    // end in the middle of a planet change, 23/12)
    static bool leave_in_load = false;
    if (leave_in_load && level_exit_busy()) {
        leave_in_load = false;
        std::printf("[mp] game frame %llu: RAC1_MP_PAGE_SCRIPT leave (in the level exit)\n", frames);
        std::fflush(stdout);
        do_close_or_leave();
    }
    for (const Press& pr : presses) {
        if (pr.frame != frames) continue;
        if (pr.action == "leave-in-load") {
            leave_in_load = true;
            continue;
        }
        std::printf("[mp] game frame %llu: RAC1_MP_PAGE_SCRIPT %s\n", frames, pr.action.c_str());
        std::fflush(stdout);
        if (pr.action == "open") g_open = true;
        else if (pr.action == "close") g_open = false;
        else if (pr.action == "room-pause") room_pause_set(true, "script");
        else if (pr.action == "pilot-helmet") {
            // Gaspar incident replay. Use the same slot request and numbered
            // action as a private menu, never inject on the other machine.
            const auto ps = net_play_status();
            if (ps.my_player > 0 && lw(0x15ed84) == 9) {
                const uint64_t value = (uint64_t(ps.my_player) << 32) | 7;
                if (net_play_room_action(kMenuAction, 0x13f350 + 0x20b8 + 8, value))
                    std::printf("[mp] Gaspar helmet requested by hero %d\n", ps.my_player);
            }
        }
        else if (pr.action == "room-menu") room_menu_open(net_play_status().my_player);
        else if (pr.action.rfind("trip:", 0) == 0) {
            const auto ps = net_play_status();
            const auto action = pr.action.substr(5);
            const uint32_t id = uint32_t(ps.my_player) << 16;
            if (action == "yes" || action == "no") net_play_room_action(kTripVote, id | (action == "yes"), ps.trip);
            else if (const auto at = action.find('/'); at != std::string::npos)  // (trip:<base level>/<level mod's number, hexadecimal>)
                net_play_room_action(kTripLevelOffer, id | std::atoi(action.c_str()), lwu(0x15ed84) | uint64_t(std::strtoul(action.c_str() + at + 1, nullptr, 16)) << 32);
            else net_play_room_action(kTripOffer, id | std::atoi(action.c_str()), lwu(0x15ed84));
        }
        else if (pr.action == "pda") vendor_screen_start_tr(0);  // (as the PDA's button, by player 1: while alone)
        else if (pr.action == "hurt") hero_view().health = 1;  // (while alone: this machine's copy only)
#if defined(__WIIU__)
        else if (pr.action == "room-close") g_script_close = 1;
#endif
        else if (pr.action == "room-map") room_menu_open(net_play_status().my_player, 0xa);
#if defined(__WIIU__)
        else if (pr.action == "room-ship") room_menu_open(net_play_status().my_player, kShipMap);
        else if (pr.action == "room-slots") room_menu_open(net_play_status().my_player, kSessionSlots);
        else if (pr.action == "room-vendor") room_menu_open(net_play_status().my_player, kVendorScreens);
        else if (pr.action == "room-pda") room_menu_open(net_play_status().my_player, kVendorPda);
#endif
        else if (pr.action == "room-resume") room_pause_set(false, "script");
        else if (pr.action == "vendor-open") vendor_set(true, "script");
        else if (pr.action == "vendor-close") vendor_set(false, "script");
        else if (pr.action.rfind("buy:", 0) == 0) {  // (buy:<item>:w | buy:<item>:a<count>)
            const char* c = std::strchr(pr.action.c_str() + 4, ':');
            std::lock_guard<std::mutex> lock(g_vendor_mutex);
            g_vendor_ask = {true, std::atoi(pr.action.c_str() + 4), c != nullptr && c[1] == 'a', c != nullptr && c[1] == 'a' ? std::atoi(c + 2) : 1};
        }
        else if (pr.action == "host") lobby().open_free = false, lobby().open_independent = false, do_open();
        else if (pr.action == "host-free") lobby().open_free = true, lobby().open_independent = false, do_open();
        else if (pr.action == "host-independent") lobby().open_free = true, lobby().open_independent = true, do_open();
        else if (pr.action == "host-on-play") host_on_play(true);
        else if (pr.action.rfind("code:", 0) == 0) do_join_code(pr.action.c_str() + 5);
        else if (pr.action.rfind("lan:", 0) == 0) do_join_lan(std::strtoul(pr.action.c_str() + 4, nullptr, 10));
        else if (pr.action.rfind("net:", 0) == 0) {  // (net:<n>: the n-th game of the online list, from 0)
            const NetworkView v = lobby().look();
            const size_t n = std::strtoul(pr.action.c_str() + 4, nullptr, 10);
            if (n < v.games.size()) do_join_network(v.games[n].id, v.games[n].name);
            else std::printf("[mp] online list: no game %zu to join (%zu listed%s%s)\n", n, v.games.size(), v.problem.empty() ? "" : "; ", v.problem.c_str());
        }
        else if (pr.action == "net-look") {
            const NetworkView v = lobby().look();
            std::printf("[mp] online list: %s, %zu games%s%s\n", v.off ? "off" : v.name.empty() ? "no answer yet" : v.name.c_str(), v.games.size(),
                        v.problem.empty() ? "" : "; ", v.problem.c_str());
            for (const DirectoryGame& g : v.games)
                std::printf("[mp]   %s: %s, %s, %d/%d%s\n", g.name.c_str(), g.mode.c_str(), g.map.c_str(), g.players, g.max_players, g.joinable() ? "" : " (not joinable)");
            std::fflush(stdout);
        }
        else if (pr.action == "public") lobby().listed = true;
        else if (pr.action == "private") lobby().listed = false;
        else if (pr.action == "lan-on") lobby().lobby->browse_lan(true);
        else if (pr.action.rfind("save:", 0) == 0) do_choose_save(std::atoi(pr.action.c_str() + 5));
        else if (pr.action == "resume-solo") mp_menu_left(false);
        else if (pr.action == "escape-net") emergency_leave = true;
        else if (pr.action == "leave") do_close_or_leave();
        else if (pr.action.rfind("local:", 0) == 0) {  // (G3: local:<players>[:<layout>], at once: a frame in play)
            const char* c = std::strchr(pr.action.c_str() + 6, ':');
            players_local(std::atoi(pr.action.c_str() + 6), c != nullptr ? std::atoi(c + 1) : 0);
        }
        else if (pr.action.rfind("device:", 0) == 0) {  // (G3b: device:<player>:<kb|auto|pad<j>|listen>)
            const int who = std::atoi(pr.action.c_str() + 7);
            const char* c = std::strchr(pr.action.c_str() + 7, ':');
            const std::string d = c != nullptr ? c + 1 : "";
            if (d == "listen") players_device_listen(who);
            else players_device_set(who, d == "kb" ? 2 : d.rfind("pad", 0) == 0 ? 3 + std::atoi(d.c_str() + 3) : 1);
        }
        else if (pr.action.rfind("join:", 0) == 0) do_join(pr.action.c_str() + 5);
        else if (pr.action.rfind("menu-join:", 0) == 0) {  // (as the main menu's Join page, join_pick: the lobby before the game goes on)
            do_join(pr.action.c_str() + 10);
            lobby().room = true;
            lobby().starting = false;
            lobby().room_until = 0;
        }
        else if (pr.action.rfind("kick:", 0) == 0) do_kick(static_cast<uint8_t>(std::atoi(pr.action.c_str() + 5)));
    }
}

}  // namespace

bool page_open() { return g_open; }
namespace {
unsigned long long g_page_frame = 0;  // (page_pad's game frame)
// ---- G6: the main menu's Join page (src/game/enhance/mp_menu.cpp): the games to join, the local network's first ----
// (the game's font: plain ASCII, anything else a '?')
void ascii_copy(char* out, size_t size, const std::string& in) {
    size_t n = 0;
    for (size_t i = 0; i < in.size() && n + 1 < size; ++i) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        if (c >= 0x80 && (c & 0xc0) == 0x80) continue;  // (a UTF-8 character's tail)
        out[n++] = c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '?';
    }
    out[n] = 0;
}
bool g_close_on_play = false;  // (a join from the game's Join page: this page closed once the game plays together)
struct JoinGame {
    bool lan;
    std::string what;  // (the LAN game's address, the recent code / address, or the online list's id)
    bool code;
    bool net = false;
    std::string name = {};
    std::string build = {};  // (the row's build string: what a refusal says of the host, net_lobby.h g_joined_build)
};
std::vector<JoinGame> g_join_games;  // (the last list given to the page)
// (a text of ours in the game's letters: the accents off, then plain ASCII)
std::string menu_ascii(const std::string& in) {
    static constexpr const char* const kBase = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";  // (U+00C0..U+00FF)
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        if (c < 0x80) out += static_cast<char>(c);
        else if (c == 0xc3 && i + 1 < in.size()) out += kBase[static_cast<unsigned char>(in[++i]) & 0x3f];
        else if (c == 0xc2 && i + 1 < in.size()) ++i;  // (the opening ? and ! of Spanish)
        else if (c >= 0xc0) out += '?';
    }
    return out;
}
int32_t join_games(char (*names)[64], int32_t* kinds, int32_t max) {
    Lobby& p = lobby();
    // The existing Join transition only needs one target. The host owns the
    // browser's live rows and freezes the chosen destination on confirmation.
    if (max > 0) {
        ascii_copy(names[0], 64, menu_ascii(txt(Txt::kJoin)));
        kinds[0] = 2;
        return 1;
    }
    static bool browsing = false;
    if (!browsing) {
        p.lobby->browse_lan(true);
        browsing = true;
    }
    if (!g_prefs_read) prefs_read();
    g_join_games.clear();
    std::vector<std::string> lan_tags;
    for (const LanServer& g : p.lobby->lan()) {
        if (static_cast<int32_t>(g_join_games.size()) >= max) break;
        if (!g.compatible || g.full()) continue;
        uint32_t tag = 0;
        const std::string name = lan_game_name(g, &tag);
        // (its players: its connections, the host itself not one of them)
        const unsigned players = std::min<unsigned>(g.players + 1u, g.max_players);
        if (tag != 0) lan_tags.push_back(std::to_string(tag));
        // (the menu's box holds about 12 letters: the name's first 8, then the players)
        char line[64];
        std::snprintf(line, sizeof line, "%.8s %u/%u", name.c_str(), players, static_cast<unsigned>(g.max_players));
        ascii_copy(names[g_join_games.size()], 64, line);
        kinds[g_join_games.size()] = 1;
        g_join_games.push_back({true, g.address.to_string(), false});
    }
    for (const DirectoryGame& g : lobby().look().games) {  // (the online list's)
        if (static_cast<int32_t>(g_join_games.size()) >= max) break;
        if (!g.joinable() || row_other_disc(g.mode, g.build)) continue;
        bool lan = false;  // (a game of the local network, already on the list)
        for (const auto& [key, value] : g.extra) lan = lan || (key == "tag" && std::find(lan_tags.begin(), lan_tags.end(), value) != lan_tags.end());
        if (lan) continue;
        char line[64];
        std::snprintf(line, sizeof line, "%.8s %d/%d", g.name.c_str(), g.players, g.max_players);
        ascii_copy(names[g_join_games.size()], 64, line);
        kinds[g_join_games.size()] = 2;
        g_join_games.push_back({false, g.id, false, true, g.name, g.build});
    }
    for (const Recent& r : g_recent) {
        if (static_cast<int32_t>(g_join_games.size()) >= max) break;
        bool listed = false;  // (a recent address already on the local network's list)
        for (const JoinGame& j : g_join_games) listed = listed || (j.lan && !r.code && j.what == r.what);
        if (listed) continue;
        // (an address without its port, its last 12 letters: the box is narrow)
        std::string shown = r.what;
        if (!r.code) {
            const size_t colon = shown.rfind(':');
            if (colon != std::string::npos && shown.find(':') == colon) shown.resize(colon);
            if (shown.size() > 12) shown = shown.substr(shown.size() - 12);
        }
        ascii_copy(names[g_join_games.size()], 64, shown);
        kinds[g_join_games.size()] = 0;
        g_join_games.push_back({false, r.what, r.code});
    }
    return static_cast<int32_t>(g_join_games.size());
}
void join_pick(int32_t i) {
    if (i < 0 || static_cast<size_t>(i) >= g_join_games.size()) return;
    const JoinGame j = g_join_games[static_cast<size_t>(i)];
    if (j.net) g_joined_build = j.build, do_join_network(j.what, j.name);
    else if (j.code) do_join_code(j.what.c_str());
    else {
        do_join(j.what.c_str());
        if (j.lan) recent_add(false, j.what);
    }
    lobby().room = true;  // (the Lobby page shows the join's progress)
    lobby().starting = false;
    lobby().room_until = 0;
}
// why the Join page has no game to show: still asking, none open, or the server does not answer
bool join_note(char* name, char* help) {
    const NetworkView v = lobby().look();
    Txt word = Txt::kListNone;
    std::string why = txt(Txt::kOnlineNone);
    if (v.off) why = txt(Txt::kLanLooking), word = Txt::kListSearch;
    else if (!v.problem.empty()) {
        word = Txt::kListProblem;
        char line[256];
        std::snprintf(line, sizeof line, txt(Txt::kOnlineProblem), lobby().server_address().c_str());
        why = line;  // (the transport's own words go to the log)
    } else if (v.name.empty()) why = txt(Txt::kOnlineAsking), word = Txt::kListSearch;
    // (games there are, none to join: said, rather than an empty list. Two builds of the game do not see each other's otherwise)
    bool other = false, full = false, playing = false;
    for (const DirectoryGame& g : v.games) other = other || !g.compatible, full = full || (g.compatible && g.full()), playing = playing || (g.compatible && !g.full() && !g.joinable());
    for (const LanServer& g : lobby().lobby->lan()) other = other || !g.compatible, full = full || (g.compatible && g.full());
    if (playing || full) word = playing ? Txt::kListNone : Txt::kFull, why = txt(playing ? Txt::kListPlaying : Txt::kListFull);
    else if (other) word = Txt::kListNone, why = txt(Txt::kListOther);
    ascii_copy(name, 64, menu_ascii(txt(word)));
    ascii_copy(help, 160, menu_ascii(why));
    return true;
}

// ---- the main menu's text field: a game's code or address (mp_menu.cpp; the engine's keyboard model) ----
// With a pad: the keys on the screen. With a keyboard (the device last pressed): no keys, what is typed or pasted; its keys
// mapped to the pad do nothing meanwhile
std::mutex g_typed_mutex;
std::vector<std::string> g_typed;         // (main thread to game thread: a character, or "\x08", "\r", "\x1b", or "\x16" + the clipboard)
std::atomic<uint64_t> g_typing_until{0};  // (the field asked in the last second, by the steady clock's ms)
constexpr size_t kTypedMax = 120;         // (a full code or an address)
TextPad g_pad{TextPad::Kind::kCode, "", kTypedMax};
bool g_pad_code = true;
int32_t g_pad_what = 0;  // (0 a game to join, 1 this player's name, 2 the online list's server, 3 the relay)
uint64_t steady_ms() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
void pad_kind(bool code) {
    // (what is typed stays where it can: a code's letters are an address's too)
    std::string text = code ? std::string() : g_pad.text();
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    g_pad = TextPad(code ? TextPad::Kind::kCode : TextPad::Kind::kAddress, std::move(text), kTypedMax);
    g_pad_code = code;
}
void keys_open(int32_t what) {
    const Lobby& p = lobby();
    g_pad_what = what;
    g_pad_code = false;
    if (what == 0) pad_kind(true);
    else if (what == 1) g_pad = TextPad(TextPad::Kind::kName, p.name, sizeof p.name - 1);
    else if (what == 2) g_pad = TextPad(TextPad::Kind::kAddress, p.server, sizeof p.server - 1);
    else g_pad = TextPad(TextPad::Kind::kAddress, p.relay[0] == '@' ? p.relay + 1 : p.relay, sizeof p.relay - 2);  // (its @ put by itself)
    std::lock_guard<std::mutex> lock(g_typed_mutex);
    g_typed.clear();
}
bool keys_take() {
    const std::string text = g_pad.text();
    if (!g_pad.complete() && (g_pad_what < 2 || !text.empty())) return false;
    if (g_pad_what != 0) {
        Lobby& p = lobby();
        if (g_pad_what == 1) std::snprintf(p.name, sizeof p.name, "%s", text.c_str());
        if (g_pad_what == 2) std::snprintf(p.server, sizeof p.server, "%s", text.c_str());
        if (g_pad_what == 3) std::snprintf(p.relay, sizeof p.relay, "%s%s", text.empty() || text[0] == '@' ? "" : "@", text.c_str());
        prefs_write();
        if (g_pad_what == 2) lobby().server_changed();
        return true;
    }
    SessionCode c;
    if (parse_code(text, c)) do_join_code(text.c_str());
    else do_join(text.c_str());
    lobby().room = true;
    lobby().starting = false;
    lobby().room_until = 0;
    return true;
}
int32_t keys_frame(uint32_t pressed, MpKeysView* out) {
    g_typing_until = steady_ms() + 1000;
    int32_t result = 0;
    std::vector<std::string> typed;
    {
        std::lock_guard<std::mutex> lock(g_typed_mutex);
        typed.swap(g_typed);
    }
    const bool keyboard = host_input::g_last_device == 2;
    if (keyboard) {
        if (g_pad_what == 0 && g_pad_code) pad_kind(false);  // (one field for both: which one it is, seen when it is taken)
        for (const std::string& t : typed) {
            if (result != 0) break;
            if (t == "\x08") g_pad.erase();
            else if (t == "\r") result = keys_take() ? 1 : 3;
            else if (t == "\x1b") result = 2;
            else if (t[0] == '\x16') g_pad.paste(std::string_view(t).substr(1));
            else g_pad.type(t[0]);
        }
    } else if (pressed != 0) {
        if ((pressed & 0x1000) != 0) g_pad.move(TextPad::Move::kUp);
        if ((pressed & 0x4000) != 0) g_pad.move(TextPad::Move::kDown);
        if ((pressed & 0x8000) != 0) g_pad.move(TextPad::Move::kLeft);
        if ((pressed & 0x2000) != 0) g_pad.move(TextPad::Move::kRight);
        if ((pressed & 0xc) != 0) g_pad_what == 0 ? pad_kind(!g_pad_code) : g_pad.shift();
        else if ((pressed & 0x10) != 0) result = 2;
        else if ((pressed & 0x800) != 0) result = keys_take() ? 1 : 3;
        else if ((pressed & 0x80) != 0) g_pad.erase();
        else if ((pressed & 0x40) != 0 && !g_pad.press()) result = 3;
    }
    *out = MpKeysView{};
    ascii_copy(out->title, sizeof out->title, menu_ascii(txt(g_pad_what == 1 ? Txt::kYourName : g_pad_what == 2 ? Txt::kServer : g_pad_what == 3 ? Txt::kRelay
                                                                       : g_pad_code ? Txt::kKeysCode : Txt::kKeysAddress)));
    std::string shown = g_pad.text() + "_";  // (its end: the box holds about 14)
    if (shown.size() > 14) shown = ".." + shown.substr(shown.size() - 12);
    ascii_copy(out->text, sizeof out->text, shown);
    if (!keyboard) {
        const std::vector<std::string>& k = g_pad.keys();
        for (size_t r = 0; r < k.size() && r < 4; ++r) {
            std::string row = k[r];
            for (char& c : row)
                if (c == ' ') c = '=';  // (the space's key, to be seen)
            ascii_copy(out->rows[r], sizeof out->rows[r], row);
        }
        out->row = static_cast<int32_t>(g_pad.row());
        out->column = static_cast<int32_t>(g_pad.column());
    }
    ascii_copy(out->help, sizeof out->help, menu_ascii(txt(keyboard ? (g_pad_what == 0 ? Txt::kKeysTyped : Txt::kKeysEnter)
                                                              : g_pad_what == 0 ? Txt::kKeysPad : g_pad_what == 1 ? Txt::kKeysName : Txt::kKeysField)));
    return result;
}
// the Settings page: what each is now, then what it is for
void settings_text(int32_t row, char* name, char* help) {
    const Lobby& p = lobby();
    if (row < 0) return ascii_copy(name, 64, menu_ascii(txt(Txt::kSettings)));
    if (row == 3) {  // (Allow Joining by Address: on or off, then what it does)
        ascii_copy(name, 64, menu_ascii(std::string(txt(Txt::kByAddress)) + ": " + txt(g_by_address ? Txt::kHdOn : Txt::kHdOff)));
        ascii_copy(help, 160, menu_ascii(txt(Txt::kByAddressHelp)));
        return;
    }
    const std::string now = row == 0 ? p.name : row == 1 ? p.server : p.relay;
    ascii_copy(name, 64, menu_ascii(txt(row == 0 ? Txt::kYourName : row == 1 ? Txt::kServer : Txt::kRelay)));
    ascii_copy(help, 160, menu_ascii((now.empty() ? std::string() : now.substr(0, 40) + ". ") +
                                     txt(row == 0 ? Txt::kNameHelp : row == 1 ? Txt::kServerHelp : Txt::kRelayHelp)));
}
std::atomic<bool> g_copy_code{false};  // (the Lobby page's square: copied at the next page_pad, the main thread's)

// ---- the main menu's Lobby page (mp_menu.cpp; docs/multiplayer-menus.md 11) ----
unsigned long long g_lobby_seen = 0;  // (the game frame the page last asked)
std::chrono::steady_clock::time_point g_lobby_close_until{};  // (until then the host's second press closes a lobby with others in it)
bool lobby_close_asked() { return std::chrono::steady_clock::now() < g_lobby_close_until; }
bool lobby_others(const LobbyModel& l) {
    for (const LobbyRow& r : l.rows())
        if (!r.local) return true;
    return false;
}
// the chat's copy on the server (the host's choice, off by default): turned on or off with the server of this machine's settings
void chat_archive_set(bool on) {
    const Lobby& p = lobby();
    const NetPlayStatus ps = net_play_status();
    const char* mode = ps.active ? (ps.free_mode ? (ps.independent ? "independent" : "shared") : "coop") : "lobby";
    const std::string server = p.server_address();
    net_play_chat_archive_want(on, server, std::string("RAC1: ") + p.name,
                               update_check::version_text(), mode);
}
void lobby_view(MpLobbyView* out) {
    g_lobby_seen = g_page_frame;
    Lobby& p = lobby();
    LobbyModel& l = *p.lobby;
    *out = MpLobbyView{};
    auto put = [](char* to, size_t size, const std::string& text) { ascii_copy(to, size, menu_ascii(text)); };
    put(out->title, sizeof out->title, txt(Txt::kLobby));
    const LobbyState st = l.state();
    const bool host = l.is_host() || p.wait == Lobby::Wait::kOpen;
    bool me_ready = false;
    int rows = 0;
    for (const LobbyRow& r : l.rows()) {
        if (r.local && !r.host) me_ready = r.ready;
        if (rows >= 4) continue;
        char line[64];
        std::snprintf(line, sizeof line, "%.8s %s", r.name.c_str(), r.ready || r.host ? "OK" : "...");
        put(out->rows[rows++], sizeof out->rows[0], line);
    }
    char line[256];
    std::string help;
    auto add = [&](const std::string& t) { help += (help.empty() ? "" : " ") + t; };
    if (st == LobbyState::kEnded) {
        const char* why = txt_end(l.end());
        add(why != nullptr ? why : txt(Txt::kEnded));
    } else if (p.wait != Lobby::Wait::kNo) {
        add(txt(Txt::kOnlineAsking));
    } else if (host) {
        const bool closing = lobby_close_asked() && lobby_others(l);
        out->go = l.not_ready().empty() && (st == LobbyState::kHosting || st == LobbyState::kOpening);
        // (testing: RAC1_MP_LOBBY_WAIT=<n>: no Start before n players are in, for a run whose keys cannot see the page)
        if (static const char* want = std::getenv("RAC1_MP_LOBBY_WAIT"); want != nullptr && rows < std::atoi(want)) out->go = false;
        put(out->rows[4], sizeof out->rows[4], txt(Txt::kLobbyStart));
        if (closing) add(txt(Txt::kLobbyClosing));
        else if (!l.code().empty()) std::snprintf(line, sizeof line, txt(Txt::kCode), l.code().c_str()), add(std::string(line) + ". " + txt(Txt::kCodeSquare));
#if defined(__WIIU__)
        if (!closing) add("LAN.");
#else
        if (p.listed && !closing) add(std::string(txt(Txt::kPublic)) + ".");
#endif
        if (net_play_chat_archive_offered() && !closing) {
            add(txt(net_play_chat_archive_wanted() ? Txt::kChatArchiveOn : Txt::kChatArchiveOffer));
        }
        if (!l.relay_problem().empty()) std::snprintf(line, sizeof line, txt(Txt::kRelayProblem), l.relay_problem().c_str()), add(line);
        if (closing) {  // (only the question)
        } else if (!out->go && !l.not_ready().empty()) {
            std::string who;
            for (const LobbyRow& r : l.not_ready()) who += (who.empty() ? "" : ", ") + r.name.substr(0, 12);
            std::snprintf(line, sizeof line, txt(Txt::kLobbyMissing), who.c_str());
            add(line);
        } else if (rows <= 1) {
            add(txt(Txt::kLobbyAlone));
        }
    } else if (st == LobbyState::kLobby) {
        RoomSettings rs;
        if (p.settings(rs)) {
            add(std::string(txt(rs.driver == 3 ? (rs.independent ? Txt::kIndependentShort : Txt::kFreeShort) : Txt::kTogether)) +
                (rs.level >= 0 ? std::string(", ") + txt_level(rs.level) : std::string()) + ".");
        }
        put(out->rows[4], sizeof out->rows[4], txt(me_ready ? Txt::kLobbyNotReady : Txt::kLobbyReady));
        add(txt(rs.starting ? Txt::kLobbyStarting : me_ready ? Txt::kLobbyWait : Txt::kLobbyPress));
    } else if (st == LobbyState::kRunning) {
        add(txt(Txt::kLobbyStarting));
    } else {
        add(txt_state(st));
    }
    put(out->help, sizeof out->help, help);
}
bool lobby_press(int32_t row) {
    Lobby& p = lobby();
    LobbyModel& l = *p.lobby;
    if (row == -2) {
        g_copy_code = l.is_host() && !l.code().empty();
        return false;
    }
    if (row == -4) {  // (R1: the chat's copy on the server, the host's)
        if (l.is_host() && net_play_chat_archive_offered()) chat_archive_set(!net_play_chat_archive_wanted());
        return false;
    }
    if (row == -3) {
        const bool ask = l.is_host() && l.state() == LobbyState::kHosting && lobby_others(l) && !lobby_close_asked();
        g_lobby_close_until = ask ? std::chrono::steady_clock::now() + std::chrono::seconds(6) : std::chrono::steady_clock::time_point{};
        if (ask) std::printf("[mp] the lobby: others are in it, closing asked first\n"), std::fflush(stdout);
        return ask;
    }
    if (row == 4) {
        bool started = false;
        if (l.is_host()) {
            // (only from a row that leads into the game: the menus act on the same answer)
            MpLobbyView v;
            lobby_view(&v);
            const bool ok = started = v.go && p.start_room();
            std::printf("[mp] the lobby: Start%s\n", ok ? "" : " refused");
        } else if (l.state() == LobbyState::kLobby) {
            bool ready = false;
            for (const LobbyRow& r : l.rows()) ready = ready || (r.local && r.ready);
            l.set_ready(!ready);
            std::printf("[mp] the lobby: %s\n", ready ? "not ready" : "ready");
        }
        std::fflush(stdout);
        return started;
    }
    if (!l.is_host() || row < 0 || static_cast<size_t>(row) >= l.rows().size()) return false;
    const LobbyRow r = l.rows()[static_cast<size_t>(row)];  // (a copy: the rows are made again by the removal)
    if (!r.host && !r.local) do_kick(r.member);
    return false;
}

// ---- G4: the pause menu's Multiplayer page (src/game/enhance/mp_menu.cpp) ----
// its state, read by the menu at the game thread; its choice applied at the next page_pad
std::atomic<int32_t> g_menu_choice{-1};
int32_t g_local_players = 0, g_local_layout = 0;  // (G3: the main menu's Local, waiting for the first frame in play)
bool g_menu_reopen = false;  // (a change of mode while open: closed this frame, opened again at the next)
// (together, docs/multiplayer-menus.md G4: the pause menu is the world's, on every machine alike, held by the player whose
// Start opened it: its entries are that player's role's, the same everywhere, and only that player's machine acts on its
// choice; 0 when the menu is this machine's own)
int shared_menu_opener() {
    const NetPlayStatus ps = net_play_status();
    if (!ps.playing || ps.driver != NetDriver::kHeroes || ps.free_mode || ps.my_player == 0) return 0;
    return players_menu_player();
}
// (shared: this machine's own Cross, pressed on its own pad, at this game frame: the choice of a shared pause menu is
// this machine's when its Cross came shortly before, the record's delay included)
unsigned long long g_local_cross_frame = 0;
bool g_local_cross_was = false;
bool menu_shared() { return shared_menu_opener() != 0; }
MpMenuState menu_state() {
    Lobby& p = lobby();
    const LobbyState st = p.lobby->state();
    if (st == LobbyState::kIdle || st == LobbyState::kEnded) return MpMenuState::kOff;
    if (!p.lobby->is_host()) return MpMenuState::kGuest;
    return p.open_free ? MpMenuState::kFree : MpMenuState::kTogether;
}
void menu_choose(int32_t c) {
    if (c >= 0x100) {  // (a shared pause menu's row: the action this machine's role gives it, if the Cross was its own)
        const int32_t row = c - 0x100;
        const bool mine = g_local_cross_frame != 0 && g_page_frame - g_local_cross_frame <= 30;
        const MpMenuState st = menu_state();
        int32_t act = -1;
        if (st == MpMenuState::kGuest) act = row == 0 ? 3 : -1;
        else act = row >= 0 && row <= 2 ? row : -1;
        std::printf("[mp] pause menu (shared): row %d, %s's Cross: %s\n", row, mine ? "this machine" : "another machine",
                    mine && act >= 0 ? "acted on" : "nothing here");
        std::fflush(stdout);
        if (mine && act >= 0) g_menu_choice.store(act, std::memory_order_relaxed);
        return;
    }
    g_menu_choice.store(c, std::memory_order_relaxed);
}
const bool g_menu_hooks_set = [] {
    MpMenuHooks h;
    h.surface = hd_surface;
    h.pointer = hd_pointer;
    h.host_mode = hd_mode;
    h.state = menu_state;
    h.choose = menu_choose;
    h.title_host = [](int32_t mode) {  // (G2: Multiplayer > Online > Host: as the title page's Host; 0 co-op, 1 free, 2 independent)
        g_local_players = 0;
        players_local_end();
        lobby().open_free = mode >= 1;
        lobby().open_independent = mode == 2;
        if (g_host_on_play) host_on_play(false);
        lobby().open_room(game_start_level());
        if (net_play_chat_archive_offered()) chat_archive_set(hd_archive());  // (the Lobby page: the players come in, then Start)
    };
    h.title_join = [] { g_open = true; };  // (G2: Join: this page, on the title)
#if !defined(__WIIU__)  // (the console draws one view: no split screen, no Local in the menu)
    h.local_setup = [](int32_t players, int32_t layout) {  // (G3: Local, from the first frame in play)
        if (g_host_on_play) host_on_play(false);
        players_local_end();
        g_local_players = players;
        players_local_chosen();
        g_local_layout = layout;
    };
#endif
    h.title_single = [] {  // (Single player: what an earlier choice left, dropped)
        if (g_host_on_play) host_on_play(false);
        g_local_players = 0;
        players_local_end();
    };
    h.title_save = [](int32_t slot) {  // (Join: the save chosen brings its player)
        if (g_host_on_play) host_on_play(false);
        g_local_players = 0;
        players_local_end();
        do_choose_save(slot);
    };
    h.join_games = join_games;
    h.join_pick = join_pick;
    h.join_note = join_note;
    h.lobby = lobby_view;
    h.keys_open = keys_open;
    h.keys_frame = keys_frame;
    h.settings_text = settings_text;
    h.lobby_press = lobby_press;
    h.quit = [] {  // (the same answer on every machine when the menu is the world's; only its player's machine leaves)
        const int opener = shared_menu_opener();
        if (opener == 1 || (opener == 0 && menu_state() != MpMenuState::kGuest)) return false;
        if (opener == 0 || opener == net_play_status().my_player) g_menu_choice.store(3, std::memory_order_relaxed);
        return true;
    };
    h.listed = [](int32_t set) -> int32_t {
        prefs_read();
        if (lobby().server_address().empty()) return -1;
        Lobby& p = lobby();
        if (set >= 0 && p.listed != (set != 0)) p.listed = set != 0, prefs_write();
        return p.listed ? 1 : 0;
    };
    h.by_address = [](int32_t set) -> int32_t {
        prefs_read();
        if (set >= 0 && g_by_address != (set != 0)) set_by_address(set != 0), prefs_write();
        return g_by_address ? 1 : 0;
    };
    h.shared = menu_shared;
    h.net_players = [](char (*rows)[64], char* code, int32_t size) {  // (G6: the pause menu's Players page)
        LobbyModel& l = *lobby().lobby;
        for (int i = 0; i < 4; ++i) rows[i][0] = 0;
        for (const LobbyRow& r : l.rows()) {
            if (r.slot >= 4) continue;
            char line[64];
            std::snprintf(line, sizeof line, "P%u %.9s", static_cast<unsigned>(r.slot + 1), r.name.c_str());  // (12 letters: the box)
            ascii_copy(rows[r.slot], 64, line);
        }
        if (size > 0) ascii_copy(code, static_cast<size_t>(size), l.is_host() ? l.code() : std::string());
    };
    h.reload = [] {
        const bool mine = g_local_cross_frame != 0 && g_page_frame - g_local_cross_frame <= 30;
        if (menu_shared() && !mine) return;  // (the world's menu: only where the Cross was)
        std::printf("[mp] pause menu: Reload level: the chat's /reload\n");
        std::fflush(stdout);
        net_play_chat_command("/reload");
    };
    h.net_remove = [](int32_t slot) {
        LobbyModel& l = *lobby().lobby;
        const bool mine = g_local_cross_frame != 0 && g_page_frame - g_local_cross_frame <= 30;
        if (!l.is_host() || (menu_shared() && !mine)) return;  // (the host's Cross only)
        for (const LobbyRow& r : l.rows())
            if (r.slot == slot && !r.host && !r.local && r.member != kNoMember) {
                do_kick(r.member);
                return;
            }
    };
    h.local_players = [] { return static_cast<int32_t>(players_local_count()); };
    h.device = [](int32_t player, char* pad, int32_t size) -> int32_t {  // (G6: the Controllers page)
        if (players_device_listening() == player) return -1;
        const int d = players_device(player);
        if (d >= 3 && size > 0) {
            const char* name = glfwGetGamepadName(d - 3);
            ascii_copy(pad, static_cast<size_t>(size), name != nullptr ? name : "?");
        }
        return d >= 1 ? d : 1;
    };
    h.device_listen = [](int32_t player) { players_device_listen(player); };
    mp_menu_set_hooks(h);
    g_frame_overlay_hook = page_overlay_draw;
    return true;
}();
// orig: (none) — the choice made in the pause menu: off closes this game to friends, together / free open it (closed
// first when open in the other mode), a guest's leave leaves
// (G4b: a change of mode while guests play: they are told first (they join again), the session closed a little later so
// the word reaches them, the game opened again at the frame after)
int g_mode_close_in = 0;
unsigned long long g_rejoin_at = 0;  // (a guest: the frame it joins the host again after its change of mode; 0 none)
bool g_rejoin_seen = false;
void menu_choice_apply() {
    if (g_mode_close_in > 0 && --g_mode_close_in == 0) {
        do_close_or_leave();
        g_menu_reopen = true;
        return;
    }
    if (g_menu_reopen) {
        g_menu_reopen = false;
        do_open();
        return;
    }
    {  // (a guest told of the host's change of mode: once its session ended, the same game joined again, 3 s later)
        const NetPlayStatus ps = net_play_status();
        const bool told = ps.word == NetWord::kModeChanged;
        if (told && !g_rejoin_seen) g_rejoin_at = g_page_frame + 180;
        g_rejoin_seen = told;
        if (g_rejoin_at != 0 && g_page_frame >= g_rejoin_at) {
            g_rejoin_at = 0;
            if (!g_recent.empty()) {
                const Recent r = g_recent.front();
                std::printf("[mp] the host changed its game's mode: joining %s again\n", r.what.c_str());
                std::fflush(stdout);
                if (r.code) do_join_code(r.what.c_str());
                else do_join(r.what.c_str());
            }
        }
    }
    const int32_t c = g_menu_choice.exchange(-1, std::memory_order_relaxed);
    if (c < 0) return;
    const MpMenuState st = menu_state();
    if (c == 0 || c == 3) {
        if (st != MpMenuState::kOff && (c == 3) == (st == MpMenuState::kGuest)) do_close_or_leave();
        return;
    }
    if (st == MpMenuState::kGuest) return;  // (only the host opens: a guest's page offers no such entry)
    const bool free_mode = c == 2;
    if (st != MpMenuState::kOff) {
        if ((st == MpMenuState::kFree) == free_mode && !lobby().open_independent) return;  // (already so; independent -> free: a change)
        const bool was_separate = lobby().open_independent;
        lobby().open_free = free_mode;
        lobby().open_independent = false;  // (the pause menu offers co-op and free: independent from the Online page)
        // (from Separate the game opens again, never told: its handshake took any region's disc, net_lobby.cpp, and the
        // guests of another region must be asked again)
        if (!was_separate && net_play_mode_notice(free_mode)) {  // (guests told: they join again)
            std::printf("[mp] the Multiplayer page: the guests told of the change to %s mode\n", free_mode ? "free" : "together");
            std::fflush(stdout);
            g_mode_close_in = 30;
            return;
        }
        do_close_or_leave();
        g_menu_reopen = true;
        return;
    }
    lobby().open_free = free_mode;
    lobby().open_independent = false;
    do_open();
}
std::atomic<bool> g_cursor_wanted{false}, g_session_on{false};
std::atomic<bool> g_quick_mouse{false};  // (the chat's Multiplayer panel, or others' screens while writing: mp_hd.inc)
}  // namespace
bool page_wants_cursor() { return g_cursor_wanted.load(std::memory_order_relaxed) || g_quick_mouse.load(std::memory_order_relaxed); }
bool session_active() { return g_session_on.load(std::memory_order_relaxed); }

namespace {
// ---- what is said and chosen over the game while it plays, in the HUD's own boxes and letters (docs/multiplayer-menus.md 8) ----
// Who came in or left, who paused, who is down, who plays with what, and free mode's pause and Vendor in a room. Made at each
// page_pad (the main thread) from this machine's state, drawn at the end of the frame's 2D pass (page_overlay_draw, the game's
// thread), and nothing of it is left in the game's memory: the room's world, compared between the machines, never sees it
struct OverText {
    int32_t x = 0x100, y = 0;
    int8_t align = 0;   // 0 centred on x, -1 from x, 1 up to x
    bool big = true;    // the HUD's message letters, else the menus' small ones
    bool box = false;   // in a box made to its width (the HUD's message)
    uint32_t colour = 0x80f0f0f0u;
    int32_t view = 0;   // 0 every view, else this player's alone (split screen)
    std::string text;   // (the game's letters)
};
struct OverBox {
    int32_t x = 0, y = 0, w = 0, h = 0;
};
struct Overlay {
    std::vector<OverBox> boxes;
    std::vector<OverText> texts;
};
std::mutex g_over_mutex;
Overlay g_over;                          // (under the lock)
std::atomic<bool> g_over_any{false};
constexpr uint32_t kOverChosen = 0x8020ffffu, kOverPlain = 0x80f0f0f0u, kOverDim = 0x80606060u;
void over_say(Overlay& o, int32_t y, const std::string& text, uint32_t colour = kOverPlain, int32_t view = 0) {
    OverText t;
    t.y = y;
    t.box = true;
    t.colour = colour;
    t.view = view;
    t.text = text.substr(0, 44);
    o.texts.push_back(std::move(t));
}

// a duel over the game (duel.h): the question, the countdown, the score and the time, the result
void duel_say(Overlay& o, int me) {
    const duel::Rules& d = duel::rules;
    const std::string title = online::local_text("Duel", "Duel", "Duell", "Duelo", "Duello");
    auto name = [](int n) {
        for (const LobbyRow& r : lobby().lobby->rows())
            if (r.slot + 1 == n && !r.name.empty()) return menu_ascii(r.name.substr(0, 12));
        return "P" + std::to_string(n);
    };
    auto seconds = [](uint32_t ticks) { return std::to_string((ticks + 59) / 60); };
    if (d.asked(me)) {
        over_say(o, 56, title + "  " + seconds(d.invite.remaining), kOverChosen);
#if defined(__WIIU__)
        over_say(o, 76, wiiu_buttons::names(online::local_text("Select + X  Fight   /   Select + O  Decline", "Select + X  Combattre   /   Select + O  Refuser",
#else
        over_say(o, 76, online::local_text("Select + X  Fight   /   Select + O  Decline", "Select + X  Combattre   /   Select + O  Refuser",
#endif
            "Select + X  Kampf   /   Select + O  Ablehnen", "Select + X  Luchar   /   Select + O  Rechazar",
#if defined(__WIIU__)
            "Select + X  Combatti   /   Select + O  Rifiuta")));
#else
            "Select + X  Combatti   /   Select + O  Rifiuta"));
#endif
        return;
    }
    if (!d.fights(me)) return;
    if (d.phase == duel::Phase::kAsking) {
        over_say(o, 56, title + "  " + online::local_text("waiting for the others", "en attente des autres", "warten auf die anderen",
            "esperando a los otros", "in attesa degli altri") + "  " + seconds(d.invite.remaining), kOverChosen);
    } else if (d.phase == duel::Phase::kReady) {
        over_say(o, 56, title + "  " + seconds(d.left), kOverChosen);
    } else {
        std::string line;
        for (int n = 1; n <= duel::kMax; ++n)
            if (d.fights(n)) line += (line.empty() ? "" : "   ") + name(n) + " " + std::to_string(d.score[n - 1]);
        if (d.phase == duel::Phase::kFight) {
            const uint32_t s = (d.left + 59) / 60;
            line += "   " + std::to_string(s / 60) + (s % 60 < 10 ? ":0" : ":") + std::to_string(s % 60);
            over_say(o, 56, line, kOverChosen);
        } else {
            over_say(o, 56, d.winner == 0 ? title + ": " + online::local_text("a draw", "égalité", "unentschieden", "empate", "pareggio")
                : online::local_text("Winner: ", "Vainqueur : ", "Sieger: ", "Ganador: ", "Vince ") + name(int(d.winner)), kOverChosen);
            over_say(o, 76, line);
        }
    }
}
void over_line(Overlay& o, int32_t x, int32_t y, int8_t align, const std::string& text, uint32_t colour, bool big = false) {
    OverText t;
    t.x = x;
    t.y = y;
    t.align = align;
    t.big = big;
    t.colour = colour;
    t.text = text;
    o.texts.push_back(std::move(t));
}

// U6: "<name> joined" / "<name> left": the lobby's rows compared from frame to frame while a game is open or joined (not at
// this machine's own join or leave), each shown 4 s
struct Banner {
    std::string text;
    uint64_t until = 0;
};
std::vector<Banner> g_banners;
std::vector<std::string> g_known;  // the rows' names last seen (empty: none yet, the next rows are taken without banners)
bool g_known_valid = false;
void banners_step(const LobbyModel& l) {
    const LobbyState st = l.state();
    const bool in = st == LobbyState::kHosting || st == LobbyState::kLobby || st == LobbyState::kRunning;
    if (!in) {
        g_known.clear();
        g_known_valid = false;
        return;
    }
    std::vector<std::string> now;
    for (const LobbyRow& r : l.rows())
        if (!r.local) now.push_back(r.name);
    std::sort(now.begin(), now.end());
    if (g_known_valid && now != g_known) {
        auto add = [&](Txt id, const std::string& name) {
            char b[128];
            std::snprintf(b, sizeof b, txt(id), name.c_str());
            std::printf("[mp] banner: %s\n", b);
            std::fflush(stdout);
            g_banners.push_back({b, steady_ms() + 4000});
        };
        std::vector<std::string> came, went;
        std::set_difference(now.begin(), now.end(), g_known.begin(), g_known.end(), std::back_inserter(came));
        std::set_difference(g_known.begin(), g_known.end(), now.begin(), now.end(), std::back_inserter(went));
        for (const std::string& n : came) add(Txt::kBannerJoined, n);
        for (const std::string& n : went) add(Txt::kBannerLeft, n);
    }
    g_known = std::move(now);
    g_known_valid = true;
}
void log_once(bool& logged, const char* b) {  // (once a run: a test's proof)
    if (logged) return;
    logged = true;
    std::printf("[mp] banner: %s\n", b);
    std::fflush(stdout);
}
// the messages at the top, one under the other
void over_messages(Overlay& o, const NetPlayStatus& ps) {
    int32_t y = 0x28;
    char b[160];
    if (const Lobby& p = lobby(); p.room && p.starting && !p.waiting.empty()) {  // (the start: who is not there yet, 12)
        std::snprintf(b, sizeof b, txt(Txt::kWaitingFor), p.waiting.c_str());
        over_say(o, y, menu_ascii(b), 0x8040d0f0u);
        y += 0x22;
    }
    const uint64_t now = steady_ms();
    g_banners.erase(std::remove_if(g_banners.begin(), g_banners.end(), [now](const Banner& n) { return n.until <= now; }), g_banners.end());
    if (duel::rules.phase != duel::Phase::kOff) y = std::max(y, 96);  // (under the duel's two lines: duel_say)
    for (int p = 1; p <= 4; ++p) {  // S3: synced mode's countdown, a line per player down
        const int left = players_down_left(p);
        if (left < 0) continue;
        const int sec = (left + 59) / 60;
        if (const std::string n = net_play_hero_name(p); !n.empty()) std::snprintf(b, sizeof b, txt(Txt::kDownName), n.c_str(), sec);
        else std::snprintf(b, sizeof b, txt(Txt::kDownPlayer), p, sec);
        over_say(o, y, menu_ascii(b), 0x806080f0u);
        y += 0x22;
    }
    if (ps.end_waiting) {  // F8 part 2: the end menu here waits for the player who finished the game
        if (!ps.end_chooser.empty()) std::snprintf(b, sizeof b, txt(Txt::kChoosingName), ps.end_chooser.c_str());
        else std::snprintf(b, sizeof b, "%s", txt(Txt::kChoosingPlayer));
        static bool logged = false;
        log_once(logged, b);
        over_say(o, 0x168, menu_ascii(b));
    }
}
// a local player's device as the page and the labels name it
void device_name(int player, char* out, size_t size) {
    const int d = players_device(player);
    if (players_device_listening() == player) std::snprintf(out, size, "%s", txt(Txt::kPressDevice));
    else if (d == 2) std::snprintf(out, size, "%s", txt(Txt::kDevKeyboard));
    else if (d >= 3) {
        const char* pn = glfwGetGamepadName(d - 3);
        std::snprintf(out, size, txt(Txt::kDevPad), pn != nullptr ? pn : "?");
    } else std::snprintf(out, size, "%s", txt(Txt::kDevAuto));
}
// Local split screen: who plays with what, at the top of each player's own view, for 8 s from the first split frame and again
// whenever a device changes
void over_labels(Overlay& o) {
    static int shown[5] = {};
    static uint64_t until = 0;
    const int local = players_local_count();
    if (local < 2) {
        std::fill(std::begin(shown), std::end(shown), 0);
        return;
    }
    bool changed = false;
    for (int n = 1; n <= local && n <= 4; ++n) {
        const int d = players_device(n);
        changed = changed || d != shown[n];
        shown[n] = d;
    }
    if (changed) until = steady_ms() + 8000;
    if (steady_ms() >= until) return;
    for (int n = 1; n <= local && n <= 4; ++n) {
        char who[64], dev[128];
        std::snprintf(who, sizeof who, txt(Txt::kPlayerN), n);
        device_name(n, dev, sizeof dev);
        over_say(o, 0x28, menu_ascii(who), kOverPlain, n);
        over_say(o, 0x4a, menu_ascii(dev), kOverPlain, n);
    }
}

// free mode in a room: its pause (the world goes on) and its Vendor, worked with the pad
int32_t g_room_sel = 0, g_vendor_sel = 0;
uint32_t g_room_held = 0;    // (the buttons at the last frame, the stick's up and down among them)
int32_t g_room_repeat = 0;
bool g_room_eat = false;     // (the Cross that closed the page is not the hero's until it is let go)
// this frame's presses on the room's page (up 1, down 2, cross 4; up and down repeated while held)
uint32_t room_keys(const uint8_t packet[6]) {
    uint32_t held = 0;
    if ((packet[0] & 0x10) == 0 || packet[5] < 0x40) held |= 1;
    if ((packet[0] & 0x40) == 0 || packet[5] > 0xc0) held |= 2;
    if ((packet[1] & 0x40) == 0) held |= 4;
    if ((packet[1] & 0x20) == 0) held |= 8;
    uint32_t pressed = held & ~g_room_held;
    if ((held & 3) != 0 && (held & 3) == (g_room_held & 3)) {
        if (++g_room_repeat >= 24 && (g_room_repeat - 24) % 6 == 0) pressed |= held & 3;
    } else {
        g_room_repeat = 0;
    }
    g_room_held = held;
    return pressed;
}
void over_wrapped(Overlay& o, int32_t& y, const std::string& text, size_t width) {
    size_t at = 0;
    while (at < text.size()) {
        size_t n = text.size() - at;
        if (n > width) {
            const size_t sp = text.rfind(' ', at + width);
            n = sp != std::string::npos && sp > at ? sp - at : width;
        }
        over_line(o, 0x100, y, 0, text.substr(at, n), kOverPlain);
        y += 0x10;
        at += n;
        while (at < text.size() && text[at] == ' ') ++at;
    }
}
// Host-side, before packet submission. Neither the cursor nor the chosen
// slot travels with the simulation or a repair snapshot.
void scripted_destination() {
    if (!save_system::choosing_slot()) return;
    if (std::getenv("RAC1_MP_PAGE_SCRIPT")) {
        const char* slot = std::getenv("RAC1_TEST_SESSION_SLOT");
        if (slot && !std::strcmp(slot, "-1") && save_system::choose_slot(-1)) return;
        if (slot && slot[0] >= '0' && slot[0] <= '4' && !slot[1] && save_system::choose_slot(slot[0] - '0')) return;
    }
}

void room_pause_page(Overlay& o, const NetPlayStatus& ps, uint32_t pressed) {
    if ((pressed & 3) != 0) g_room_sel ^= 1;
    const bool host = lobby().lobby->is_host();
    if ((pressed & 4) != 0) {
        g_room_eat = true;
        if (g_room_sel == 0) return room_pause_set(false, "Resume");
        room_pause_set(false, host ? "Close" : "Leave");
        return do_close_or_leave();
    }
    int32_t y = 0x78;
    over_line(o, 0x100, y, 0, menu_ascii(txt(Txt::kRoomPaused)), kOverPlain, true);
    y += 0x1c;
    over_wrapped(o, y, menu_ascii(txt(Txt::kRoomPausedHelp)), 40);
    y += 8;
    for (const NetPlayStatus::Where& w : ps.where) {
        over_line(o, 0x60, y, -1, menu_ascii(w.name).substr(0, 18), w.me ? kOverChosen : kOverPlain);
        over_line(o, 0x1a0, y, 1, w.level >= 0 ? menu_ascii(txt_level(w.level)) : "-", kOverPlain);
        y += 0x12;
    }
    y += 0xc;
    over_line(o, 0x100, y, 0, menu_ascii(txt(Txt::kResume)), g_room_sel == 0 ? kOverChosen : kOverPlain, true);
    over_line(o, 0x100, y + 0x18, 0, menu_ascii(txt(host ? Txt::kClose : Txt::kLeave)), g_room_sel == 1 ? kOverChosen : kOverPlain, true);
    o.boxes.push_back({0x40, 0x68, 0x180, y + 0x38 - 0x68});
}
void room_vendor_page(Overlay& o, uint32_t pressed) {
    constexpr int32_t kRows = 10;
    std::lock_guard<std::mutex> lock(g_vendor_mutex);
    const VendorList& v = g_vendor_list;
    if (v.player == 0) return;  // (opened this frame: its list comes at the next boundary)
    const int32_t n = static_cast<int32_t>(v.rows.size());
    if ((pressed & 1) != 0) --g_vendor_sel;
    if ((pressed & 2) != 0) ++g_vendor_sel;
    g_vendor_sel = n == 0 ? 0 : (g_vendor_sel + n) % n;
    over_line(o, 0x60, 0x58, -1, menu_ascii(txt(Txt::kVendor)), kOverPlain, true);
    char b[96];
    std::snprintf(b, sizeof b, txt(Txt::kBolts), v.bolts);
    over_line(o, 0x1a0, 0x5a, 1, menu_ascii(b), kOverPlain);
    const int32_t first = std::clamp(g_vendor_sel - kRows / 2, 0, std::max(0, n - kRows));
    int32_t y = 0x78;
    for (int32_t i = first; i < n && i < first + kRows; ++i, y += 0x12) {
        const VendorRow& r = v.rows[static_cast<size_t>(i)];
        const int32_t room = std::max(0, r.most - r.have);
        const int32_t can = !r.ammo ? (v.bolts >= r.price ? 1 : 0) : r.price > 0 ? std::min(room, v.bolts / r.price) : room;
        const uint32_t colour = i == g_vendor_sel ? kOverChosen : can > 0 ? kOverPlain : kOverDim;
        over_line(o, 0x60, y, -1, (r.label.empty() ? "#" + std::to_string(r.item) : r.label).substr(0, 20), colour);
        if (r.ammo) {
            std::snprintf(b, sizeof b, "%d/%d", r.have, r.most);
            over_line(o, 0x148, y, 1, b, colour);
        }
        // (ammo: what Cross buys; none affordable: what filling it up costs)
        if (r.ammo && room == 0) std::snprintf(b, sizeof b, "-");
        else std::snprintf(b, sizeof b, "%d", r.ammo ? r.price * (can > 0 ? can : room) : r.price);
        over_line(o, 0x1a0, y, 1, b, colour);
        if (i == g_vendor_sel && (pressed & 4) != 0 && can > 0) g_vendor_ask = {true, r.item, r.ammo, can};
    }
    over_line(o, 0x100, 0x78 + kRows * 0x12 + 6, 0, menu_ascii(txt(Txt::kVendorKeys)), kOverPlain);
    o.boxes.push_back({0x40, 0x48, 0x180, kRows * 0x12 + 0x50});
}
}  // namespace

namespace {
}  // namespace

// orig: (none) - enhancement: the overlay drawn, at the end of the frame's 2D pass (overlay_entry.cpp, inside its texture
// block), or over the pause menu (pause_menu_draw.cpp)
void page_overlay_draw() {
    if (!g_over_any.load(std::memory_order_relaxed)) return;
    Overlay o;
    {
        std::lock_guard<std::mutex> lock(g_over_mutex);
        o = g_over;
    }
    const int32_t view = players_view_drawn();
    const uint32_t at = mp_menu_overlay_text();  // (the text's place, 0x80 bytes: empty before and after)
    const uint32_t depth = OV(0x0017e4e4u);      // (the HUD's sprites' depth)
    const uint32_t depth_was = lwu(depth), colour_was = lwu(OV(0x0016c838u));
    sw(depth, 0xfffff0);
    for (const OverBox& b : o.boxes) hud_box(b.x, b.y, b.w, b.h, 0x60);
    for (const OverText& t : o.texts) {
        if (t.text.empty() || (t.view != 0 && t.view != view)) continue;
        ee_put_text(at, t.text, 0x80);
        const uint32_t font = t.big ? static_cast<uint32_t>(OV(0x001c3890u)) : static_cast<uint32_t>(OV(0x001c3150u));
        const int32_t w = text_width(at, -1, font);
        const int32_t x = t.align < 0 ? t.x : t.align > 0 ? t.x - w : t.x - (w >> 1);
        if (t.box) hud_box(x - 0x20, t.y - 8, w + 0x40, 0x20, 0x50);
        const uint64_t tex = effect_tex0(t.big ? 3 : 1);
        text_draw(x + 1, t.y + 1, 0x80000000ull, at, -1, tex, font);
        text_draw(x, t.y, t.colour, at, -1, tex, font);
    }
    std::memset(ee_ram_ptr(at), 0, 0x80);
    sw(depth, depth_was);
    sw(OV(0x0016c838u), colour_was);
}

// ---- the players' chat (the engine's Chat; drawn and written in mp_hd.inc whatever the menus' style) ----
namespace {
uint32_t g_chat_seen = 0;   // (the last line's number shown)
uint32_t g_reply_seen = 0;  // (the last local line, a command's answer, shown: chat_commands.h)
bool g_chat_was_on = false;
std::string g_chat_hint;    // (the key, said when this machine plays with the others)
bool g_chat_hint_armed = false;  // (the hint waits for the play: a Co-op machine is held by the state transfer for seconds after the session starts)
size_t g_chat_peers = 0;         // (the other machines in the lobby, when the hint was last armed)
bool g_chat_in_play = false;     // (the play has started: its "on" line is said)
bool g_chat_lobby_hinted = false;  // (the lobby's hint is shown once a session)
// the Lobby page is on the screen (lobby_view asks each frame it is shown)
bool lobby_page_shown() { return g_lobby_seen != 0 && g_page_frame <= g_lobby_seen + 3; }
void chat_send(const std::string& text) {
    if (text.empty()) return;
    if (net_play_chat_command(text)) {  // (a line that starts with "/": a command, not said to the others; its answers come back as local lines)
        std::printf("[mp] chat: a command typed, %zu bytes\n", text.size());
        std::fflush(stdout);
        return;
    }
    if (net_play_chat_say(text)) std::printf("[mp] chat: a line sent, %zu bytes\n", text.size());
    else std::printf("[mp] chat: a line not sent (no session, or the engine refused it), %zu bytes\n", text.size());
    std::fflush(stdout);
}
// (this machine is in the play, the picture is back: Co-op is "playing" after the state transfer, Shared and Separate are "free"
// from the start; a guest on its way to the host's level, or waiting for a quiet frame, is not there yet)
bool chat_visible_play(const NetPlayStatus& ps) {
    if (!ps.active || boot_active()) return false;
    if (ps.playing && ps.phase == "playing") return true;  // (the lockstep runs: the word may still be a wait's, it is not cleared on the host)
    if (ps.word == NetWord::kGoingToHost || ps.word == NetWord::kGoThereFirst) return false;
    return ps.free_mode;
}
// testing: RAC1_SIM_CHAT (mp_page.h)
void chat_script(unsigned long long frame) {
    static const char* const script = std::getenv("RAC1_SIM_CHAT");
    static unsigned long long last = ~0ull;
    if (script == nullptr || frame == last) return;
    last = frame;
    for (const char* p = script; p != nullptr && *p != 0;) {
        char* text = nullptr;
        const unsigned long long at = std::strtoull(p, &text, 10);
        const char* const end = std::strchr(p, ';');
        if (text != nullptr && *text == ':') {
            const char* const from = text + 1;
            std::string line(from, end != nullptr ? static_cast<size_t>(end - from) : std::strlen(from));
            std::replace(line.begin(), line.end(), '_', ' ');
            if (frame == at) chat_send(line);
        }
        p = end != nullptr ? end + 1 : nullptr;
    }
}
#if defined(__WIIU__)
void pad_chat_send();
bool pad_chat_touch();
#endif
void chat_step(unsigned long long game_frame) {
    const bool on = net_play_chat_on();
    size_t peers = 0;  // (the other machines in the lobby)
    for (const LobbyRow& r : lobby().lobby->rows())
        if (!r.local) ++peers;
    if (!on) {
        g_chat_seen = 0;
        g_reply_seen = 0;
        chat_replies_clear();
        g_chat_hint.clear();
        g_chat_hint_armed = false;
        g_chat_peers = 0;
        g_chat_in_play = false;
        g_chat_lobby_hinted = false;
    } else {
        const NetPlayStatus ps = net_play_status();
        // (the chat exists from the lobby's session, hosting or joined: T opens it on the Lobby page; the play adopts it. Its
        // play hint waits for the play)
        if (!g_chat_was_on && !ps.active) {
            std::printf("[mp] chat: on (lobby, %s)\n", lobby().lobby->is_host() ? "host" : "guest");
            std::fflush(stdout);
            g_chat_peers = peers;
        }
        const bool play_start = ps.active && !g_chat_in_play;
        g_chat_in_play = ps.active;
        if (play_start) {
            std::printf("[mp] chat: on (%s, %s)\n", ps.free_mode ? (ps.independent ? "separate" : "shared") : ps.driver == NetDriver::kHeroes ? "co-op" : "pad",
                        lobby().lobby->is_host() ? "host" : "guest");
            std::fflush(stdout);
            g_chat_hint_armed = true;
            g_chat_peers = peers;
        } else if (peers > g_chat_peers) {  // (a player came in: the hint again, while nobody has written)
            if (g_chat_seen == 0) g_chat_hint_armed = true;
            g_chat_peers = peers;
        } else {
            g_chat_peers = peers;
        }
        const auto hint = [&](const char* where) {
#if defined(__WIIU__)
            g_chat_hint = txt(pad_chat_touch() ? Txt::kPadTouchHint : Txt::kPadHint);  // (no keyboard on the console)
            std::printf("[mp] chat: hint shown (%s)\n", where);
            std::fflush(stdout);
            return;
#endif
            const host_input::Bindings& b = host_input::player_bindings(1);
            if (host_input::device_inputs(b, host_input::PadControl::kChat, host_input::Device::kKeyboardMouse).empty()) return;
            char t[96];
            std::snprintf(t, sizeof t, txt(Txt::kChatHint),
                          host_input::row_label(b, host_input::kChatRow, host_input::Device::kKeyboardMouse, host_input::PadStyle::kGeneric).c_str());
            g_chat_hint = t;
            std::printf("[mp] chat: hint shown (%s, %s)\n", g_chat_hint.c_str(), where);
            std::fflush(stdout);
        };
        if (g_chat_hint_armed && chat_visible_play(ps)) {
            g_chat_hint_armed = false;
            hint(("phase '" + ps.phase + "'").c_str());
        }
#if !defined(__WIIU__)  // (there the room's page says it at its foot: R3)
        // (the lobby: when its page is shown with another machine in it, once a session)
        if (!ps.active && !g_chat_lobby_hinted && peers > 0 && lobby_page_shown()) {
            g_chat_lobby_hinted = true;
            hint("lobby");
        }
#endif
    }
    g_chat_was_on = on;
    if (on) chat_script(game_frame);
#if defined(__WIIU__)
    if (on) pad_chat_send();  // (what was written on the GamePad: mp_page.h's page_chat_say)
#endif
    const std::vector<ChatLine> lines = on ? net_play_chat() : std::vector<ChatLine>{};  // (an ended session's are over)
    if (!lines.empty() && lines.back().number != g_chat_seen) {
        g_chat_seen = lines.back().number;
        g_chat_hint.clear();
        std::printf("[mp] chat: line %u, of member %u, %zu bytes\n", g_chat_seen, static_cast<unsigned>(lines.back().member), lines.back().text.size());
        std::fflush(stdout);
    }
    // (a command's answers, in this pane only: shown after the chat line that was the last when they came)
    const std::vector<LocalLine> replies = on ? chat_replies(lines.empty() ? 0u : lines.back().number) : std::vector<LocalLine>{};
    if (!replies.empty() && replies.back().id != g_reply_seen) {
        g_reply_seen = replies.back().id;
        g_chat_hint.clear();
    }
}
}  // namespace
#include "mp_hd.inc"

void chat_keys(host_input::HostState& devices, bool may_open) {
    const bool held = host_input::control_held(host_input::player_bindings(1), host_input::PadControl::kChat, devices);
    // (in the play, or on the title's Lobby page: not on another page, nor while the Multiplayer pages' field is typed)
    hd_keys(devices, held, may_open);
}

bool page_typing() { return hd.keys.has_value() || steady_ms() < g_typing_until; }
void page_char(uint32_t c, bool repeat) {
    if (hd.keys) return hd_char(c, repeat);
    if (!page_typing() || c < ' ' || c >= 0x7f) return;
    std::lock_guard<std::mutex> lock(g_typed_mutex);
    g_typed.emplace_back(1, static_cast<char>(c));
}
void page_key(int key, int mods, const char* (*clipboard)()) {
    if (key == GLFW_KEY_F12 && (mods & GLFW_MOD_CONTROL) && (mods & GLFW_MOD_SHIFT)) {
        emergency_leave = true;
        return;
    }
    if (hd.keys) return hd_key(key, mods, clipboard);
    if (!page_typing()) return;
    std::string t;
    if (key == GLFW_KEY_BACKSPACE) t = "\x08";
    else if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) t = "\r";
    else if (key == GLFW_KEY_ESCAPE) t = "\x1b";
    else if (key == GLFW_KEY_V && (mods & (GLFW_MOD_CONTROL | GLFW_MOD_SUPER)) != 0) {
        const char* text = clipboard();
        if (text == nullptr) return;
        t = std::string("\x16") + text;
    } else {
        return;
    }
    std::lock_guard<std::mutex> lock(g_typed_mutex);
    g_typed.push_back(std::move(t));
}
// Read before menu ownership or lockstep. Held game frames still sample the pad.
static bool escape_network(const uint8_t packet[6]) {
    const bool chord = (packet[0] & 0x09) == 0 && (packet[1] & 0x0c) == 0;  // Start+Select+L1+R1
    const bool timeout = net_play_abort_pending();
    if (!emergency_leave.exchange(false) && !chord && !timeout) return false;
    Lobby& p = lobby();
    if (!timeout && !net_play_active() && !p.rejoin && p.wait == Lobby::Wait::kNo && !net_play_travelling() &&
        p.lobby->state() == LobbyState::kIdle) return false;
    g_rejoin_at = 0;
    net_play_go_cancel();
    net_play_hold(false);
    do_close_or_leave();
    std::printf("[mp] emergency disconnect\n");
    return true;
}

#if defined(__WIIU__)
// (2026-12-29) In a room, with no page, message or menu on and no button of theirs held, the lobby, the chat and what is written over the
// game are looked at on one step of four (half a millisecond a step on the console, most of it waiting for the drawing's and the network's
// locks): 50 ms later at most, a held step's turns counted too. The pad is read, and the room's own rules run, at every step as before.
// RAC1_WIIU_ROOM_CUTS bit 32
static bool quiet_step(unsigned long long game_frame, const uint8_t packet[6], int32_t game_mode) {
    static const bool on = std::getenv("RAC1_WIIU_ROOM_CUTS") == nullptr || (std::atoi(std::getenv("RAC1_WIIU_ROOM_CUTS")) & 32) != 0;
    static int row = 0;
    const bool quiet = on && row < 3 && game_frame % 4 != 0 && game_mode == 0 && net_play_stepping() && (packet[0] & 0x0d) == 0x0d &&  // (Select, R3, Start)
                       !g_open && !g_room_pause && !g_vendor_open && !g_over_any.load(std::memory_order_relaxed) && !room_menu_on() &&
                       !save_system::choosing_slot() && hd_quiet(packet);
    row = quiet ? row + 1 : 0;
    return quiet;
}
#endif
void page_pad(unsigned long long game_frame, uint8_t packet[6], int32_t game_mode) {
#if defined(__WIIU__)
    const bool quiet = quiet_step(game_frame, packet, game_mode);
    if (quiet) g_lobby_pumped = true;  // (not this step)
#else
#if defined(__WIIU__)
    constexpr bool quiet = false;
#endif
#endif
    // (the lobby pumped here when nothing else does: a headless run has no debug menu to call lobby_frame each host frame;
    // not with the scripted lobby, RAC1_NET_AUTO, which drives the same lobby its own way)
    static const bool auto_lobby = std::getenv("RAC1_NET_AUTO") != nullptr;
    if (!g_lobby_pumped && !auto_lobby) lobby_frame();
    g_lobby_pumped = false;
    prefs_read();
    script_step(game_frame);
    if (escape_network(packet)) return;
    scripted_destination();
    const bool choosing = save_system::choosing_slot();
#if defined(__WIIU__)
    if (!quiet) hd_frame(game_frame, packet, game_mode);
#else
    hd_frame(game_frame, packet, game_mode);
#endif
    {  // (this machine's own pad's Cross, before the network's records: a shared pause menu's choice is this machine's then)
        g_page_frame = game_frame;
        const bool cross = (packet[1] & 0x40) == 0;  // (active low)
        if (cross && !g_local_cross_was) g_local_cross_frame = game_frame;
        g_local_cross_was = cross;
    }
    menu_choice_apply();
    {  // The card owner has already restored this machine's destination.
        if (net_play_left()) {
            mp_menu_left(false);  // Destination already decided, including no saving.
            if (const int r = net_play_end_reason(); r >= 0 && g_rejoin_at == 0) {  // (not by this machine's Leave: why, and the lobby let go,
                // whose ended session would be played again)
                const Reason why = static_cast<Reason>(r);
                g_banners.push_back({txt(why == Reason::kSessionClosed ? Txt::kEndClosed
                                         : why == Reason::kKicked  ? Txt::kEndKicked
                                         : why == Reason::kTimeout  ? Txt::kEndTimeout
                                                                    : Txt::kEndOther),
                                     steady_ms() + 6000});
                Lobby& p = lobby();
                p.lobby->leave(now_us());
                p.rejoin = 0;
            }
            std::printf("[mp] game frame %llu: the game joined is over: this machine goes on alone\n", game_frame);
            std::fflush(stdout);
        }
        if (mp_menu_left_asking()) {
            if (boot_active() || net_play_active()) mp_menu_left(false);
            else if (game_mode == 0 && net_play_quiet() && game_frame % 40 == 0) packet[0] &= static_cast<uint8_t>(~0x08);
        }
    }
    if (g_copy_code.exchange(false)) {
        glfwSetClipboardString(nullptr, lobby().lobby->full_code().c_str());
        std::printf("[mp] the lobby: the full code copied\n");
        std::fflush(stdout);
    }
    {  // (the Lobby page left on the title, by any button: the lobby with it. Not once its game is starting)
        Lobby& p = lobby();
        if (p.room && !p.starting && game_mode == -1 && g_lobby_seen != 0 && game_frame > g_lobby_seen + 60) {
            std::printf("[mp] the lobby: its page left\n");
            p.room = false;
            if (p.lobby->state() != LobbyState::kRunning) do_close_or_leave();
            g_lobby_seen = 0;
        }
    }
    if (g_close_on_play) {  // (G6: the join from the game's Join page done, or given up)
        const NetPlayStatus ps = net_play_status();
        if (ps.playing && ps.phase == "playing") g_open = false, g_close_on_play = false;
        else if (ps.word == NetWord::kFailed || ps.word == NetWord::kSessionEnded) g_close_on_play = false;
    }
    {  // (the save chosen on the title is for the join it was made for: dropped once back offline in a game, not while U2
       // travels to the host's planet)
        // Only once that join was made: a scripted guest (RAC1_NET_AUTO) on its way to the host's planet is offline in a
        // game before it joins, and lost its save there (run u5d on 5507ab7: player 2 a new player's, bolts 0, health 4)
        Lobby& p = lobby();
        const LobbyState st = p.lobby->state();
        if (g_save_slot >= 0 && !g_save_joined && net_play_status().playing) g_save_joined = true;
        if (g_save_slot >= 0 && g_save_joined && game_mode != -1 && p.rejoin == 0 &&
            (st == LobbyState::kIdle || st == LobbyState::kEnded) && !net_play_active()) {
            std::printf("[mp] game frame %llu: save slot %d's part dropped (its join done, offline again)\n", game_frame, g_save_slot + 1);
            std::fflush(stdout);
            g_save_slot = -1;
            g_save_joined = false;
            players_set_own_part({});
        }
    }
    // (the packet's buttons are pressed-low: byte 0 bit 0 is Select)
    const bool select = (packet[0] & 0x01) == 0;
    if (select && !g_select_was && g_open) {  // (opened with F4 only, for tests: everything in it is in the game's menus, 11)
        g_open = false;
        std::printf("[mp] the Multiplayer page %s\n", g_open ? "opened" : "closed");
        std::fflush(stdout);
    }
    g_select_was = select;
    {  // F5a: in a room, Start is this machine's pause page; Start and Select (the map) never reach the room's world
        const bool start = (packet[0] & 0x08) == 0;
        const NetPlayStatus ps = net_play_status();
        const bool in_room = (ps.free_mode && ps.room != 0) || ps.coop_own;  // (Co-op over the network: the session is one room)
        {  // The original's pause menu open since before the session: it holds this machine's world, and nobody could come in.
           // Closed as its Start closes it; the player that hosts finds its own menu open instead, with the world going on
            static bool was_online = false, closing = false;
            const bool online = ps.active && !ps.independent && (ps.free_mode || ps.coop_own);
            if (online && !was_online && game_mode == 3) closing = true;
            was_online = online;
            if (closing && (!online || game_mode != 3)) {
                closing = false;
                g_menu_wanted = online && lobby().lobby->is_host();
                std::printf("[mp] game frame %llu: the pause menu from before the session closed\n", game_frame);
                std::fflush(stdout);
            }
            if (closing) {
                packet[0] = packet[1] = 0xff;
                if (game_frame % 20 < 2) packet[0] &= static_cast<uint8_t>(~0x08);
            }
        }
        // (Circle backs out of the room's page on top, read from this machine's pad as Start is: also with no window,
        // where the ImGui page reads no pad, run g7 on b94fdd6)
        const bool circle = (packet[1] & 0x20) == 0;
        const bool circle_pressed = circle && !g_circle_was;
        g_circle_was = circle;
        if (room_menu_quit_taken()) {  // (a guest: the Save? page follows; the host, whose game it was: to the main menu)
            const bool host = lobby().lobby->is_host();
            do_close_or_leave();
            if (host) mp_menu_quit_game();
        }
        float movie_gain = 1.f;
        bool watching = false;
        const bool movie = in_room && players_room_movie(movie_gain, watching) && watching;
        // Shared can start on separate planets, before either player has
        // a room number. The local campaign is in the first hero slot then.
        const bool own_card = choosing && ps.free_mode && !ps.room && !boot_active() && game_mode == 0;
        const bool allow_menu = own_card || (in_room && !movie && players_private_menu_allowed(ps.my_player, game_mode));
#if defined(__WIIU__)
        // (under the page stays the picture on the screen: a few of the world's own steps first - not the loop's turns, which go on while a step
        // waits for the others -, for the pictures drawn as the host's state is taken have no sky)
        static unsigned long long since = 0;
        const bool ready = choosing && allow_menu && (own_card || players_context_ready(ps.my_player));
        if (!ready) since = 0;
        else if (since == 0) since = game_frame;
        if (ready && game_frame > since + 8 && !room_menu_on()) room_menu_open(own_card ? 1 : ps.my_player, kSessionSlots);
#else
        if (choosing && allow_menu && !room_menu_on()) room_menu_open(own_card ? 1 : ps.my_player, kSessionSlots);
#endif
        if (room_menu_on() && !allow_menu) room_menu_drop(in_room ? "the world is in a scene or a menu" : "not in a room");
        const int asked = players_vendor_asked();  // (a PDA, or a Triangle that reached the world: this player's page)
        if (asked != 0 && allow_menu && !g_vendor_open && !g_room_pause && !room_menu_on()) {
            g_room_held = ~0u;
            room_menu_open(ps.my_player, asked == 2 ? kVendorPda : kVendorScreens);
        }
        if (g_vendor_open && g_vendor_level != lw(0x0015ed84)) vendor_set(false, "another planet");
        if (g_menu_wanted && allow_menu && ps.my_player != 0 && !room_menu_on() && !g_vendor_open && !g_room_pause) {
            g_menu_wanted = false;
            room_menu_open(ps.my_player);
        } else if (!ps.active) {
            g_menu_wanted = false;
        }
#if defined(__WIIU__)
        if (g_script_close != 0 && !room_menu_on()) g_script_close = 0;
#endif
        if (room_menu_on()) {  // (15.16: the game's own pause menu, this machine's; the world gets an idle pad)
#if defined(__WIIU__)
            if (g_script_close != 0) {  // (testing, the script's room-close: Triangle and Start in turn until it closes itself)
                uint8_t own[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
                const int k = g_script_close++ % 48;
                if (k < 3) own[1] &= static_cast<uint8_t>(~0x10u);
                else if (k >= 24 && k < 27) own[0] &= static_cast<uint8_t>(~0x08u);
                room_menu_pad(own);
            } else {
                room_menu_pad(packet);
            }
#else
            room_menu_pad(packet);
#endif
            packet[0] = packet[1] = 0xff;
            packet[2] = packet[3] = packet[4] = packet[5] = 0x7f;
        } else if (allow_menu) {
            if (circle_pressed && (g_vendor_open || g_room_pause)) {
                if (g_vendor_open) vendor_set(false, "Circle");
                else room_pause_set(false, "Circle");
                packet[1] |= 0x20;  // (the back press is the page's, not the hero's)
            }
            if (start && !g_start_was) {
                g_room_held = ~0u;  // (what is held when a page opens does nothing on it)
                if (g_vendor_open) vendor_set(false, "Start");
                else if (ps.free_mode && ps.my_player == 0) g_menu_wanted = true;  // (coming into the room: once it is in)
                else if (g_room_pause || !room_menu_open(ps.my_player)) room_pause_set(!g_room_pause, "Start");
            }
            // (Triangle at a Vendor, the game's own way to open it, opens this player's Vendor too: the world's (game mode 5)
            // would hold the whole room)
            const bool triangle = (packet[1] & 0x10) == 0;
            if (triangle && !g_triangle_was && !g_vendor_open && !g_room_pause && ps.my_player != 0 &&
                players_hero_at_vendor(ps.my_player)) {
                g_room_held = ~0u;
                room_menu_open(ps.my_player, kVendorScreens);
            }
            if (triangle && (g_vendor_open || players_hero_at_vendor(ps.my_player))) packet[1] |= 0x10;  // (never the world's Vendor)
            g_triangle_was = triangle;
            // (Select or R3, the game's map: this player's own, as its pause menu, while the world goes on. Daino, 20/12: R3
            // reached the room's world, whose map stopped everyone; and Select's map is the player's too, not only nothing)
            // Keep Select in the submitted record for a race answer.
            // Suppress a held chord until release after the answer, too.
            const bool raced = race::invited(ps.my_player), invitation = raced || duel::rules.asked(ps.my_player);
            if (raced) race::replay_packet(packet);
            static bool race_held = false;
            if (packet[0] & 1) race_held = false;
            else if (invitation) race_held = true;
            if (!invitation && race_held) {
                packet[0] |= 1;
                packet[1] |= 0x60;
            }
            const bool map = !ps.trip && !invitation && (packet[0] & 0x05) != 0x05;
            if (map && !g_map_was && !g_vendor_open && !g_room_pause && ps.my_player != 0) {
                g_room_held = ~0u;
                room_menu_open(ps.my_player, 0xa);
            }
            g_map_was = map;
            packet[0] |= (ps.trip || invitation) ? 0x0c : 0x0d;  // (Start, Select and R3 never reach the room's world)
        } else if (!in_room) {
            if (ps.arriving && game_mode == 0) {  // (its room comes in a moment: nothing that would stop the game until then)
                if (start && !g_start_was) g_menu_wanted = true;
                packet[0] |= 0x0d;
                if ((packet[1] & 0x10) == 0 && players_hero_at_vendor(1)) packet[1] |= 0x10;
            }
            room_pause_set(false, "not in a room");
            vendor_set(false, "not in a room");
        }
        g_start_was = start;
        if (g_vendor_open && ps.my_player != 0) {  // (F5b: the list now, and a purchase asked: to the room's tick)
            VendorList v = free_vendor_list(ps.my_player, g_vendor_pda);
            std::lock_guard<std::mutex> lock(g_vendor_mutex);
            g_vendor_list = std::move(v);
            if (g_vendor_ask.on) {
                g_vendor_ask.on = false;
                const uint32_t id = static_cast<uint32_t>(ps.my_player) << 16 | static_cast<uint32_t>(g_vendor_ask.item & 0xff) << 8 |
                                    (g_vendor_pda ? 2u : 0u) | (g_vendor_ask.ammo ? 1u : 0u);
                const bool sent = net_play_room_action(kVendorAction, id, static_cast<uint64_t>(g_vendor_ask.count));
                std::printf("[mp] game frame %llu: Vendor purchase asked: item %d %s x%d%s\n", game_frame, g_vendor_ask.item,
                            g_vendor_ask.ammo ? "ammo" : "weapon", g_vendor_ask.count, sent ? "" : " (not sent: not in a room)");
                std::fflush(stdout);
            }
        }
    }
    if (g_local_players >= 2 && game_mode == 0 && !boot_active()) {  // (G3: the main menu's Local: now in play)
        players_local(g_local_players, g_local_layout);
        g_local_players = 0;
    }
    if (g_host_on_play && game_mode == 0 && !boot_active()) {  // (the title's Host: now in play)
        g_host_on_play = false;
        do_open();
    }
    prefs_read();
    g_cursor_wanted.store(g_open, std::memory_order_relaxed);
    {
        const LobbyState ls = lobby().lobby->state();
        g_session_on.store(ls != LobbyState::kIdle && ls != LobbyState::kEnded, std::memory_order_relaxed);
        static LobbyState last = LobbyState::kIdle;  // (the log: why a lobby ended, as the page says it; tests read it)
        if (ls == LobbyState::kEnded && last != LobbyState::kEnded) {
            const LobbyModel& m = *lobby().lobby;
            const char* why = txt_end(m.end());
            std::printf("[mp] the lobby ended: reason %d, detail \"%s\": %s\n", static_cast<int>(m.end().reason), m.end().detail.c_str(),
                        why != nullptr ? why : txt(Txt::kEnded));
            std::fflush(stdout);
        }
        last = ls;
    }
#if defined(__WIIU__)
    if (!quiet) chat_step(game_frame);
    if (quiet) {  // (nothing said over the game a step before, no page open: only the Cross that closed one is still kept from the hero)
        if ((packet[1] & 0x40) != 0) g_room_eat = false;
        if (g_room_eat) packet[1] |= 0x40;
    } else {  // what is said over the game, and the room's pages with this frame's buttons
#else
    chat_step(game_frame);
    {  // what is said over the game, and the room's pages with this frame's buttons
#endif
        const NetPlayStatus ps = net_play_status();
        banners_step(*lobby().lobby);
        {  // (out of sync, and the host's state given again: said, as everyone may see things jump)
            static uint32_t seen = 0;
            const uint32_t now = net_play_status().resyncs;
            if (now > seen) g_banners.push_back({txt(Txt::kBannerResync), steady_ms() + 4000});
            seen = now;
        }
        Overlay o;
        const bool page = (g_room_pause || g_vendor_open) && !g_open;
        const bool idle = g_room_pause || g_vendor_open;
        const uint32_t pressed = page ? room_keys(packet) : 0;
        if (page && g_vendor_open) room_vendor_page(o, pressed);
        else if (page) room_pause_page(o, ps, pressed);
        else if (!choosing) over_messages(o, ps), over_labels(o);
        if (race::invited(ps.my_player) && !choosing && !page && !room_menu_on()) {
            over_say(o, 56, online::local_text("Hoverboard race", "Course d'hoverboard", "Hoverboard-Rennen",
                "Carrera de hoverboard", "Gara di hoverboard") + std::string("  ") +
                std::to_string((race::round.invite.remaining + 59) / 60), kOverChosen);
#if defined(__WIIU__)
            over_say(o, 76, wiiu_buttons::names(online::local_text("Select + X  Race   /   Select + O  Skip",
#else
            over_say(o, 76, online::local_text("Select + X  Race   /   Select + O  Skip",
#endif
                "Select + X  Courir   /   Select + O  Passer", "Select + X  Start   /   Select + O  Auslassen",
#if defined(__WIIU__)
                "Select + X  Competir   /   Select + O  Pasar", "Select + X  Partecipa   /   Select + O  Salta")));
#else
                "Select + X  Competir   /   Select + O  Pasar", "Select + X  Partecipa   /   Select + O  Salta"));
#endif
        } else if (race::waiting_at_finish(ps.my_player) && !choosing && !page && !room_menu_on()) {
            over_say(o, 56, online::local_text("Waiting for the other racers", "En attente des autres pilotes",
                "Warten auf die anderen Fahrer", "Esperando a los pilotos", "In attesa degli altri piloti") +
                std::string("  ") + std::to_string((race::round.grace + 59) / 60), kOverChosen);
        } else if (duel::rules.phase != duel::Phase::kOff && !choosing && !page && !room_menu_on()) {
            duel_say(o, ps.my_player);
        } else if (ps.trip && !choosing && !page && !room_menu_on()) {
            const std::string mod = level_slots_name_of_key(ps.destination_mod);
            const std::string destination = menu_ascii(!mod.empty() ? mod.c_str() : txt_level(ps.destination));
            over_say(o, 56, destination + "  " + std::to_string(ps.accepted) + "/" + std::to_string(ps.voters), kOverChosen);
#if defined(__WIIU__)
            over_say(o, 76, wiiu_buttons::names(online::local_text("Select + X  Travel   /   Select + O  Stay",
#else
            over_say(o, 76, online::local_text("Select + X  Travel   /   Select + O  Stay",
#endif
                "Select + X  Partir   /   Select + O  Rester", "Select + X  Reisen   /   Select + O  Bleiben",
#if defined(__WIIU__)
                "Select + X  Viajar   /   Select + O  Quedarse", "Select + X  Parti   /   Select + O  Resta")));
#else
                "Select + X  Viajar   /   Select + O  Quedarse", "Select + X  Parti   /   Select + O  Resta"));
#endif
        }
        if ((packet[1] & 0x40) != 0) g_room_eat = false;
        if (g_room_eat) packet[1] |= 0x40;
        if (idle && !g_room_pause && !g_vendor_open) packet[0] = packet[1] = 0xff;  // (closed by this frame's button)
        g_over_any.store(!o.texts.empty(), std::memory_order_relaxed);
        std::lock_guard<std::mutex> lock(g_over_mutex);
        g_over = std::move(o);
    }
    if (g_open || g_room_pause || g_vendor_open) {  // (the game sees an idle pad while the page is open)
        packet[0] = packet[1] = 0xff;
        packet[2] = packet[3] = packet[4] = packet[5] = 0x7f;
    }
}

// The chat while the game runs a blocking loop (a level's load, a movie of the disc): page_pad is not called then
void page_held(unsigned long long game_frame, uint8_t packet[6], bool boot) {
    if (escape_network(packet)) return;
    hd_frame(game_frame, packet, boot ? -1 : 0);
    chat_step(game_frame);
}

void page_draw(bool tests) {
    prefs_read();
    if (tests && ImGui::IsKeyPressed(ImGuiKey_F4, false)) g_open = !g_open;  // (a player has the game's own menus)
    // (Circle, Triangle (the game's own back) or Escape backs out of the page on top: no mouse needed, docs/multiplayer-menus.md 7; not while typing)
    if (!ImGui::GetIO().WantTextInput &&
        (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false) ||
         ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
        if (g_open) {
            g_open = false;
            std::printf("[mp] the Multiplayer page closed (Circle)\n");
        }
        std::fflush(stdout);
    }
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
    ImGui::TextUnformatted(txt(Txt::kTitle));
    ImGui::SetWindowFontScale(1.15f);
    ImGui::Separator();
    ImGui::Text("%s", txt_state(p.wait == Lobby::Wait::kOpen ? LobbyState::kOpening : p.wait == Lobby::Wait::kCode ? LobbyState::kFinding : st));
    if (st == LobbyState::kEnded) {  // (why, in the player's words; the engine's detail under it, for a report)
        if (const char* why = txt_end(l.end())) ImGui::TextWrapped("%s", why);
        if (!l.end().detail.empty()) ImGui::TextDisabled("%s", l.end().detail.c_str());
    }
    const NetPlayStatus ps = net_play_status();
    if (ps.active && ps.word != NetWord::kNone) {  // (the play's word in the player's language; the English line under it)
        char b[256];
        switch (ps.word) {
            case NetWord::kGoingToHost: std::snprintf(b, sizeof b, txt(Txt::kWordGoingToHost), txt_level(ps.word_arg)); break;
            case NetWord::kGoThereFirst: std::snprintf(b, sizeof b, txt(Txt::kWordGoThereFirst), txt_level(ps.word_arg)); break;
            case NetWord::kWaitingQuiet: std::snprintf(b, sizeof b, "%s", txt(Txt::kWordWaitingQuiet)); break;
            case NetWord::kRemovedAtStart: std::snprintf(b, sizeof b, "%s", txt(Txt::kWordRemovedAtStart)); break;
            case NetWord::kSessionEnded: std::snprintf(b, sizeof b, "%s", txt(Txt::kWordSessionEnded)); break;
            case NetWord::kRemovedPlayer: std::snprintf(b, sizeof b, txt(Txt::kWordRemovedPlayer), txt_level(ps.word_arg)); break;
            case NetWord::kRemovedVersion: std::snprintf(b, sizeof b, "%s", txt(Txt::kWordRemovedVersion)); break;
            case NetWord::kModeChanged: std::snprintf(b, sizeof b, "%s", txt(ps.word_arg == 2 ? Txt::kWordModeFree : Txt::kWordModeTogether)); break;
            default: std::snprintf(b, sizeof b, "%s", txt(Txt::kWordFailed)); break;
        }
        ImGui::TextWrapped("%s", b);
        if (!ps.message.empty() && ps.word == NetWord::kFailed) ImGui::TextDisabled("%s", ps.message.c_str());
    } else if (ps.active && !ps.message.empty()) {
        ImGui::TextDisabled("%s", ps.message.c_str());
    }
    if (ps.desyncs) ImGui::TextColored(ImVec4(1, 0.45f, 0.35f, 1), txt(Txt::kOutOfSync), static_cast<unsigned long long>(ps.desyncs));
    ImGui::Spacing();

    const float w = ImGui::GetContentRegionAvail().x;
    const bool idle = st == LobbyState::kIdle || st == LobbyState::kEnded;
    l.browse_lan(idle);  // (the LAN list while nothing is joined, U5)
    if (idle) {
        const bool title = boot_active();
        if (title) {  // (on the title: hosting asked now, the game opened once play starts; the same-PC test, 2026-12-11)
            int mode = p.open_free ? (p.open_independent ? 2 : 1) : 0;
            ImGui::RadioButton(txt(Txt::kTogether), &mode, 0);
            ImGui::SameLine();
            ImGui::RadioButton(txt(Txt::kFree), &mode, 1);
            ImGui::RadioButton(txt(Txt::kIndependent), &mode, 2);  // (multiplayer-modes.md 16)
            p.open_free = mode >= 1;
            p.open_independent = mode == 2;
            if (!g_host_on_play) {
                if (ImGui::Button((std::string(txt(Txt::kHostTitle)) + "##hosttitle").c_str(), ImVec2(w, 0))) host_on_play(true);
                ImGui::TextWrapped("%s", txt(Txt::kHostTitleHelp));
            } else {
                ImGui::TextWrapped("%s", txt(Txt::kHostPending));
                if (ImGui::SmallButton((std::string(txt(Txt::kBack)) + "##hostcancel").c_str())) host_on_play(false);
            }
            ImGui::Spacing();
        }
        if (!title) {  // (opening needs a game running: the pause menu's page)
            int mode = p.open_free ? (p.open_independent ? 2 : 1) : 0;
            ImGui::RadioButton(txt(Txt::kTogether), &mode, 0);
            ImGui::SameLine();
            ImGui::RadioButton(txt(Txt::kFree), &mode, 1);
            ImGui::RadioButton(txt(Txt::kIndependent), &mode, 2);  // (multiplayer-modes.md 16)
            p.open_free = mode >= 1;
            p.open_independent = mode == 2;
            if (ImGui::Button((std::string(txt(Txt::kOpen)) + "##open").c_str(), ImVec2(w, 0))) do_open();
            ImGui::TextWrapped("%s", txt(p.open_independent && p.open_free ? Txt::kOpenIndependentHelp
                                         : p.open_free                      ? Txt::kOpenFreeHelp
                                                                            : Txt::kOpenHelp));
            ImGui::Spacing();
        }
        const NetworkView net = lobby().look();  // (the online list: asked while this page is open and nothing joined)
        if (!net.off) {
            if (ImGui::Checkbox((std::string(txt(Txt::kPublic)) + "##public").c_str(), &p.listed)) prefs_write();
            ImGui::TextWrapped("%s", txt(p.listed ? Txt::kPublicHelp : Txt::kFriendsOnlyHelp));
            if (p.listed && p.relay[0] != 0) ImGui::TextWrapped("%s", txt(Txt::kPublicNoRelay));
            ImGui::Spacing();
            ImGui::TextUnformatted(txt(Txt::kOnlineGames));
            if (!net.name.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("%s", net.name.c_str());
            }
            if (!net.message.empty()) ImGui::TextWrapped("%s", net.message.c_str());
            if (!net.problem.empty()) {  // (in the player's words; the engine's detail under it, for a report)
                ImGui::TextWrapped(txt(Txt::kOnlineProblem), lobby().server_address().substr(0, lobby().server_address().find('#')).c_str());
                ImGui::TextDisabled("%s", net.problem.c_str());
            } else if (net.games.empty()) {
                ImGui::TextDisabled("%s", txt(net.state == Directory::State::kConnecting ? Txt::kOnlineAsking : Txt::kOnlineNone));
            }
            size_t shown = 0;
            for (const DirectoryGame& g : net.games) {
                if (++shown > 8) break;
                ImGui::PushID(g.id.c_str());
                const char* mode = g.mode == "coop" ? txt(Txt::kTogether) : g.mode == "free" ? txt(Txt::kFreeShort) : g.mode == "independent" ? txt(Txt::kIndependentShort) : g.mode.c_str();
                const char* why = !g.compatible ? txt(Txt::kAnotherVersion) : row_other_disc(g.mode, g.build) ? txt(Txt::kOtherDisc) : g.full() ? txt(Txt::kFull) : !g.joinable() ? txt(Txt::kPlaying) : nullptr;
                const std::string about = row_build_text(g.build);
                if (why) ImGui::TextDisabled("%s  %s  %s  %d / %d  %s  (%s)", g.name.c_str(), mode, g.map.c_str(), g.players, g.max_players, about.c_str(), why);
                else ImGui::Text("%s  %s  %s  %d / %d  %s", g.name.c_str(), mode, g.map.c_str(), g.players, g.max_players, about.c_str());
                if (!why) {
                    ImGui::SameLine(w - 60);
                    if (ImGui::SmallButton((std::string(txt(Txt::kJoin)) + "##net").c_str())) g_joined_build = g.build, do_join_network(g.id, g.name);
                }
                ImGui::PopID();
            }
            ImGui::Spacing();
        }
        // join with a code (a relay's game) or an address
        ImGui::TextUnformatted(txt(Txt::kJoinWithCode));
        ImGui::SetNextItemWidth(w * 0.65f);
        ImGui::InputTextWithHint("##mp_code", "K7QM-2XA", p.code, sizeof p.code);  // (not made upper case: a full code's key has both)
        ImGui::SameLine();
        if (ImGui::Button((std::string(txt(Txt::kJoin)) + "##code").c_str(), ImVec2(-1, 0)) && p.code[0] != 0) do_join_code(p.code);
        ImGui::SetNextItemWidth(w * 0.65f);
        ImGui::InputTextWithHint("##mp_address", txt(Txt::kAddressHint), p.address, sizeof p.address);
        ImGui::SameLine();
        if (ImGui::Button((std::string(txt(Txt::kJoinAddress)) + "##address").c_str(), ImVec2(-1, 0)) && p.address[0] != 0) do_join(p.address);
        // the LAN's games (LanBrowser): a running game is not greyed (drop-in joins it)
        ImGui::Spacing();
        ImGui::TextUnformatted(txt(Txt::kLanGames));
        const std::vector<LanServer>& lan = l.lan();
        if (lan.empty()) ImGui::TextDisabled("%s", txt(Txt::kLanLooking));
        for (size_t i = 0; i < lan.size(); ++i) {
            const LanServer& g = lan[i];
            ImGui::PushID(static_cast<int>(1000 + i));
            const std::string name = lan_game_name(g);
            const char* why = !g.compatible ? txt(Txt::kAnotherVersion) : g.full() ? txt(Txt::kFull) : nullptr;
            if (why) ImGui::TextDisabled("%s  %u / %u  (%s)", name.c_str(), g.players, g.max_players, why);
            else ImGui::Text("%s  %u / %u  %llu ms", name.c_str(), g.players, g.max_players, static_cast<unsigned long long>(g.rtt_us / 1000));
            if (!why) {
                ImGui::SameLine(w - 60);
                if (ImGui::SmallButton((std::string(txt(Txt::kJoin)) + "##lan").c_str())) do_join_lan(i);
            }
            ImGui::PopID();
        }
        if (!g_recent.empty()) {
            ImGui::Spacing();
            ImGui::TextUnformatted(txt(Txt::kRecent));
            for (size_t i = 0; i < g_recent.size(); ++i) {
                ImGui::PushID(static_cast<int>(2000 + i));
                const Recent r = g_recent[i];  // (a copy: joining reorders the list)
                ImGui::Text("%s  %s", txt(r.code ? Txt::kRecentCode : Txt::kRecentAddress), r.what.c_str());
                ImGui::SameLine(w - 60);
                if (ImGui::SmallButton((std::string(txt(Txt::kJoin)) + "##recent").c_str())) {
                    if (r.code) do_join_code(r.what.c_str());
                    else do_join(r.what.c_str());
                }
                ImGui::PopID();
            }
        }
        ImGui::Spacing();
        if (ImGui::CollapsingHeader((std::string(txt(Txt::kSettings)) + "##settings").c_str())) {
            ImGui::SetNextItemWidth(w * 0.6f);
            if (ImGui::InputText((std::string(txt(Txt::kYourName)) + "##name").c_str(), p.name, sizeof p.name, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit())
                prefs_write();
            ImGui::SetNextItemWidth(w * 0.6f);
            if (ImGui::InputTextWithHint((std::string(txt(Txt::kRelay)) + "##relay").c_str(), txt(Txt::kRelayHint), p.relay, sizeof p.relay,
                                         ImGuiInputTextFlags_EnterReturnsTrue) ||
                ImGui::IsItemDeactivatedAfterEdit())
                prefs_write();
            ImGui::SetNextItemWidth(w * 0.6f);  // (the online list's server: the project's unless another is written)
            if (ImGui::InputTextWithHint((std::string(txt(Txt::kServer)) + "##server").c_str(), kDefaultDirectory, p.server, sizeof p.server,
                                         ImGuiInputTextFlags_EnterReturnsTrue) ||
                ImGui::IsItemDeactivatedAfterEdit()) {
                prefs_write();
                lobby().server_changed();
            }
            ImGui::TextWrapped("%s", txt(Txt::kServerHelp));
            bool by_address = g_by_address;  // (who may join by this host's address over the internet: online.md 9.34)
            if (ImGui::Checkbox((std::string(txt(Txt::kByAddress)) + "##byaddress").c_str(), &by_address)) set_by_address(by_address), prefs_write();
            ImGui::TextWrapped("%s", txt(Txt::kByAddressHelp));
        }
        // what this machine's player brings (multi-hero.md M3): weapons, ammo, bolts and health; on the title a save's,
        // read from its slot without loading it ("Choose your save", U5); in a game, the game's own
        if (title) {
            ImGui::Spacing();
            ImGui::TextUnformatted(txt(Txt::kYourPlayer));
            char slots[5][48];
            const char* choices[6] = {txt(Txt::kNewPlayer), slots[0], slots[1], slots[2], slots[3], slots[4]};
            for (int i = 0; i < 5; ++i) std::snprintf(slots[i], sizeof slots[i], txt(Txt::kSaveSlot), i + 1);
            int choice = g_save_slot + 1;
            ImGui::SetNextItemWidth(w * 0.6f);
            if (ImGui::Combo("##mp_save", &choice, choices, 6)) do_choose_save(choice - 1);
            if (!g_save_note.empty()) ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), "%s", g_save_note.c_str());
            ImGui::TextWrapped("%s", txt(g_save_slot < 0 ? Txt::kNewPlayerHelp : Txt::kSaveHelp));
        } else {
            ImGui::TextWrapped("%s", txt(g_save_slot < 0 ? Txt::kBringGame : Txt::kBringTitleSave));
        }
    } else {
        if (l.is_host()) {
            const std::string code = l.code();
            if (!code.empty()) {
                ImGui::Text(txt(Txt::kCode), code.c_str());
                // (the full code, with the relay and this host's key: whoever joins with it reaches this host and no other)
                if (ImGui::SmallButton((std::string(txt(Txt::kCopyCode)) + "##copy").c_str())) ImGui::SetClipboardText(l.full_code().c_str());
                ImGui::TextWrapped("%s", txt(Txt::kCopyCodeHelp));
            }
            else if (p.lan) ImGui::Text(txt(Txt::kOnLan), static_cast<unsigned>(kDefaultHostPort));
            if (p.listed) {
                const NetworkView net = lobby().look();
                if (net.published) ImGui::TextUnformatted(txt(Txt::kPublished));
                else if (!net.off) ImGui::TextDisabled("%s %s", txt(Txt::kNotPublished), (net.publish_problem.empty() ? net.problem : net.publish_problem).c_str());
            }
            if (!l.relay_problem().empty()) ImGui::TextDisabled(txt(Txt::kRelayProblem), l.relay_problem().c_str());
        }
        ImGui::Spacing();
        ImGui::TextUnformatted(txt(Txt::kPlayers));
        for (const LobbyRow& r : l.rows()) {
            ImGui::PushID(r.member * 8 + r.slot);
            ImGui::Text("P%u  %s%s%s", static_cast<unsigned>(r.slot + 1), r.name.c_str(), r.host ? txt(Txt::kHostMark) : "", r.local ? txt(Txt::kYouMark) : "");
            if (r.ping_ms) {
                ImGui::SameLine();
                ImGui::TextDisabled("%u ms", r.ping_ms);
            }
            if (l.is_host() && !r.local && !r.host) {
                ImGui::SameLine(w - 90);
                if (ImGui::SmallButton((std::string(txt(Txt::kRemove)) + "##remove").c_str())) do_kick(r.member);
            }
            ImGui::PopID();
        }
        if (l.is_host() && net_play_chat_archive_offered()) {  // (the chat's copy on the server, off by default)
            ImGui::Spacing();
            bool on = net_play_chat_archive_wanted();
            if (ImGui::Checkbox("##chatarchive", &on)) chat_archive_set(on);
            ImGui::SameLine();
            const char* label = txt(Txt::kChatArchiveOffer);  // (its words without "R1: ")
            if (const char* colon = std::strchr(label, ':'); colon != nullptr) label = colon + (colon[1] == ' ' ? 2 : 1);
            ImGui::TextUnformatted(label);
            if (const std::string st = net_play_chat_archive_state(); !st.empty()) ImGui::TextDisabled("%s", st.c_str());
        }
        ImGui::Spacing();
        if (ImGui::Button((std::string(txt(l.is_host() ? Txt::kClose : Txt::kLeave)) + "##leave").c_str(), ImVec2(w, 0))) do_close_or_leave();
    }
    if (const int local = players_local_count(); local >= 2) {  // (G3b: each local player's device, chosen by a press)
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::TextUnformatted(txt(Txt::kControllers));
        ImGui::TextWrapped("%s", txt(Txt::kControllersHelp));
        for (int n = 1; n <= local; ++n) {
            ImGui::PushID(3000 + n);
            ImGui::Text(txt(Txt::kPlayerN), n);
            ImGui::SameLine(w * 0.3f);
            char name[128];
            device_name(n, name, sizeof name);
            ImGui::TextUnformatted(name);
            ImGui::SameLine(w - 90);
            if (ImGui::SmallButton((std::string(txt(Txt::kAssign)) + "##assign").c_str())) players_device_listen(n);
            ImGui::PopID();
        }
    }
    ImGui::Spacing();
    if (ImGui::Button((std::string(txt(Txt::kBack)) + "##back").c_str(), ImVec2(w, 0))) g_open = false;
    ImGui::TextDisabled("%s", txt(Txt::kSelectClose));
    ImGui::End();
    style_pop();
}

}  // namespace rac1::mp
