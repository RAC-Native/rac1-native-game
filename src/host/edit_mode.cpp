// See edit_mode.h.
#include "edit_mode.h"

#include <game/hero/hero.h>
#include <host/level_slots.h>
#include <host/mod_code.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/mods.h>

#if __has_include(<rac/edit/edit_link.h>)
#include <rac/edit/edit_link.h>
#else
#include "../../engine/src/rac/edit/edit_link.h"
#endif

#include <json.hpp>  // (nlohmann::json, bundled with TinyGLTF)

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace rac1::edit_mode {

namespace {

bool g_on = false;
bool g_quit = false;
rac::edit::Link g_link;
rac::edit::Clock g_clock(true);
uint64_t g_last_frame = 0;
bool g_until_level = false;
std::string g_until_id;  // (play until a level: its level_id, or its number; empty: any)
uint64_t g_starts_seen = 0;   // (the plugins' level starts seen, mod_code_level_starts)
bool g_level_pending = false;  // (a level started, its level_loaded not sent yet)
int g_level_started = -1;      // (that level's number)
int g_clients_seen = 0;        // (the editor's clients at the last host frame: the link lost, the game held)
// (a headless game with no editor for so long quits: a driver that died leaves no game behind)
constexpr auto kHeadlessAlone = std::chrono::seconds(120);
std::chrono::steady_clock::time_point g_alone_since = std::chrono::steady_clock::now();

using nlohmann::json;

json level_json() {
    json j;
    j["level"] = static_cast<int32_t>(lw(0x0015ed84));
    const int slot = level_slot();
    j["slot"] = slot;
    const ModInfo* lm = slot >= kFirstLevelSlot ? mods_level_at_slot(slot) : nullptr;
    j["mod"] = lm != nullptr ? lm->folder : "";
    j["level_id"] = lm != nullptr ? lm->level_id : "";
    return j;
}

json pos_json(const float p[3]) { return json::array({p[0], p[1], p[2]}); }

std::string err(const std::string& why) { return json{{"ok", false}, {"error", why}}.dump(); }

std::string answer(const std::string& line, uint64_t frame) {
    const json q = json::parse(line, nullptr, false);
    if (q.is_discarded() || !q.is_object() || !q.contains("cmd") || !q["cmd"].is_string()) return err("not a request: {\"cmd\": ...}");
    const std::string cmd = q["cmd"];
    json a{{"ok", true}, {"frame", frame}};
    if (cmd == "hello") {
        a["game"] = "rac1";
        a["protocol"] = 1;
        a.update(level_json());
        a["paused"] = g_clock.paused() && g_clock.pending() == 0;
        a["kinds"] = json::array({"hero", "object", "trigger", "path", "moby"});
    } else if (cmd == "pause") {
        g_clock.pause();
        g_until_level = false;
    } else if (cmd == "play") {
        g_until_level = false;
        if (!q.contains("until")) {
            g_clock.play();
        } else if (q["until"].is_string() && q["until"] == "level") {
            g_clock.play();
            g_until_level = true;
            g_until_id = q.contains("id") && q["id"].is_string() ? q["id"].get<std::string>()
                         : q.contains("id") && q["id"].is_number_integer() ? std::to_string(q["id"].get<int>()) : "";
        } else if (q["until"].is_number_unsigned()) {
            g_clock.play_until(q["until"].get<uint64_t>());
        } else {
            return err("until: a frame, or \"level\"");
        }
    } else if (cmd == "step") {
        const uint64_t n = q.contains("n") && q["n"].is_number_unsigned() ? q["n"].get<uint64_t>() : 1;
        g_clock.step(n);
        g_until_level = false;
    } else if (cmd == "entities") {
        if (!g_clock.paused() || g_clock.pending() != 0) return err("pause first: the game's memory is read while it is held");
        a.update(level_json());
        json list = json::array();
        {
            float hp[3] = {hero_view().pos.x, hero_view().pos.y, hero_view().pos.z};
            list.push_back({{"kind", "hero"}, {"id", "hero"}, {"pos", pos_json(hp)}});
        }
        std::vector<EditEntity> es;
        mod_code_edit_entities(es);
        for (const EditEntity& e : es) {
            json j{{"kind", e.kind}, {"id", e.key}, {"class", e.cls}, {"pos", pos_json(e.pos)}};
            if (e.box) j["hi"] = pos_json(e.hi);
            if (std::strcmp(e.kind, "object") == 0) j["section"] = e.section, j["placed"] = e.placed;
            if (std::strcmp(e.kind, "moby") == 0) j["uid"] = e.uid, j["state"] = e.state;
            list.push_back(std::move(j));
        }
        a["entities"] = std::move(list);
    } else if (cmd == "quit") {
        g_quit = true;
    } else {
        return err("unknown cmd: " + cmd);
    }
    return a.dump();
}

}  // namespace

bool wanted(int argc, char** argv, int& port) {
    for (int i = 1; argv != nullptr && i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--edit") {
            port = i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9' ? std::atoi(argv[i + 1]) : 0;
            return true;
        }
        if (a.rfind("--edit=", 0) == 0) {
            port = std::atoi(a.c_str() + 7);
            return true;
        }
    }
    return false;
}

bool start(int port) {
    std::string why;
    if (port < 0 || port > 65535 || !g_link.open(static_cast<uint16_t>(port), why)) {
        std::fprintf(stderr, "[edit] the edit mode cannot start: %s\n", why.empty() ? "a port is 0..65535" : why.c_str());
        return false;
    }
    g_on = true;
    g_alone_since = std::chrono::steady_clock::now();
    std::printf("[edit] listening on 127.0.0.1:%u (held before the first game frame)\n", static_cast<unsigned>(g_link.port()));
    std::fflush(stdout);
    return true;
}

bool on() { return g_on; }
void level_started(int level) {
    if (!g_on) return;
    g_level_pending = true;
    g_level_started = level;
    g_starts_seen = mod_code_level_starts();
}
bool quit_asked() { return g_quit; }

int host_frame(int wanted, uint64_t frame) {
    const int ran = static_cast<int>(frame - g_last_frame);
    g_last_frame = frame;
    bool stopped = g_clock.ran(ran, frame);
    // (a level mod's level is loaded once its objects are placed: the plugins' level_start, the frame after the game's)
    const bool objects_due = g_mod_code_any && level_slot() >= kFirstLevelSlot;
    if (ran > 0 && g_level_pending && (!objects_due || mod_code_level_starts() != g_starts_seen)) {
        g_level_pending = false;
        g_starts_seen = mod_code_level_starts();
        json ev{{"event", "level_loaded"}, {"frame", frame}};
        ev.update(level_json());
        ev["level"] = g_level_started;  // (the level the game started: its number, as the game's log says it)
        g_link.broadcast(ev.dump());
        const bool match = g_until_id.empty() || ev["level_id"] == g_until_id || std::to_string(g_level_started) == g_until_id;
        std::printf("[edit] level_loaded at frame %llu: level %d \"%s\"%s\n", static_cast<unsigned long long>(frame), g_level_started,
                    ev["level_id"].get<std::string>().c_str(), g_until_level && match ? ", held" : "");
        if (g_until_level && match) {
            g_until_level = false;
            g_clock.pause();
            stopped = true;
        }
    }
    if (stopped) g_link.broadcast(json{{"event", "paused"}, {"frame", frame}}.dump());
    g_link.poll([frame](int, const std::string& line) { return answer(line, frame); });
    if (g_link.clients() < g_clients_seen && g_link.clients() == 0 && !g_clock.paused()) {
        g_clock.pause();  // (the editor gone while the game played: held, not running on alone)
        g_until_level = false;
        std::printf("[edit] the editor's link closed: held at frame %llu\n", static_cast<unsigned long long>(frame));
    }
    g_clients_seen = g_link.clients();
    if (g_clients_seen > 0) {
        g_alone_since = std::chrono::steady_clock::now();
    } else if (std::getenv("RAC1_HEADLESS") != nullptr && std::chrono::steady_clock::now() - g_alone_since > kHeadlessAlone) {
        std::printf("[edit] no editor for %lld s in a headless run: quitting\n", static_cast<long long>(kHeadlessAlone.count()));
        g_quit = true;
    }
    const int steps = g_clock.steps(wanted, frame);
    if (steps == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));  // (held: the host frame's loop does not spin)
    return steps;
}

}  // namespace rac1::edit_mode
