// See edit_mode.h.
#include "edit_mode.h"

#include <game/hero/hero.h>
#include <game/render/render_toggles.h>
#include <game/render/render_view.h>
#include <host/level_slots.h>
#include <host/mod_code.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/mods.h>

#if __has_include(<rac/edit/edit_link.h>)
#include <rac/edit/edit_link.h>
#else
#include "../../engine/src/rac/edit/edit_link.h"
#endif
#if __has_include(<rac/edit/edit_overlay.h>)
#include <rac/edit/edit_overlay.h>
#else
#include "../../engine/src/rac/edit/edit_overlay.h"
#endif

#include <json.hpp>  // (nlohmann::json, bundled with TinyGLTF)

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <map>
#include <set>
#include <thread>
#include <utility>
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

// The edit view (docs/editor.md, E2, E3): the editor's camera, owned here. It moves nothing of the game's: `pick` makes
// its ray from it, so a pick asks about any place of the level, seen or not, and while the game is held the picture is
// drawn from it (the renderer's host view, g_view_debug, as the debug menu's free camera: 60 degrees high, the picture's
// aspect); the game's own camera again once it plays.
struct EditView {
    bool set = false;
    float pos[3] = {};
    float yaw = 0.0f, pitch = 0.0f;  // degrees: yaw about +z from +x, pitch up from the horizon
    float fov = 60.0f;               // the vertical field of view, degrees
    float aspect = 16.0f / 9.0f;     // the picture's width over its height
} g_view;
bool g_drew_view = false;  // (the picture drawn from the edit view now: g_view_debug is ours to give back)

// The overlay (E3): what is drawn over the held picture, the entities selected, a screenshot asked for
bool g_overlay_on = true;
std::set<std::string> g_selected;
std::vector<OverlayLine> g_overlay_last;   // (the lines last drawn: the editor's `overlay` sends them)
uint64_t g_overlay_pictures = 0;          // (pictures the overlay was drawn over)
float g_overlay_picture[2] = {0, 0};      // (their framebuffer's size)
std::string g_shot_file;                  // (a screenshot asked for: its file, written with the next picture)
bool g_held = false;                      // (held at the last host frame)

// The live edits (E4): each entity previewed, where it was before its first preview (put back by `revert`; a `reload`
// loads the level again, which puts everything back)
struct Undo {
    float pos[3];
    float yaw;
};
std::map<std::string, Undo> g_undo;
bool g_reload = false;          // (a reload asked for: the level's change at the next game frame)
std::string g_reload_id;        // (its level: a level mod's level_id, or empty)
int g_reload_level = -1;        // (or the game's level number)

// The entity the editor names, as the game has it now; false when the level has none
bool find_entity(const std::string& id, EditEntity& out) {
    std::vector<EditEntity> es;
    mod_code_edit_entities(es);
    for (EditEntity& e : es)
        if (e.key == id) {
            out = std::move(e);
            return true;
        }
    return false;
}

struct Ray {
    double o[3], d[3];  // (d of length 1)
};

// The ray through (x, y) of the edit view: x from -1 (left) to 1 (right), y from -1 (bottom) to 1 (top)
Ray view_ray(double x, double y) {
    const double kDeg = 3.14159265358979323846 / 180.0;
    const double cy = std::cos(g_view.yaw * kDeg), sy = std::sin(g_view.yaw * kDeg);
    const double cp = std::cos(g_view.pitch * kDeg), sp = std::sin(g_view.pitch * kDeg);
    const double f[3] = {cp * cy, cp * sy, sp};           // forward
    const double r[3] = {sy, -cy, 0.0};                   // right (forward x up, z up)
    const double u[3] = {-sp * cy, -sp * sy, cp};         // up (right x forward)
    const double t = std::tan(g_view.fov * 0.5 * kDeg);
    Ray ray;
    double n = 0.0;
    for (int k = 0; k < 3; ++k) {
        ray.o[k] = g_view.pos[k];
        ray.d[k] = f[k] + x * t * g_view.aspect * r[k] + y * t * u[k];
        n += ray.d[k] * ray.d[k];
    }
    n = std::sqrt(n);
    for (double& v : ray.d) v /= n;
    return ray;
}

// Where the ray enters a sphere (its distance along the ray), < 0 none; -2 the origin inside it (a large object round the
// camera: taken only when the ray meets nothing from outside)
double hit_sphere(const Ray& r, const float s[4]) {
    if (!(s[3] > 0.0f)) return -1.0;
    double oc[3], b = 0.0, c = 0.0;
    for (int k = 0; k < 3; ++k) oc[k] = r.o[k] - s[k], b += oc[k] * r.d[k], c += oc[k] * oc[k];
    c -= static_cast<double>(s[3]) * s[3];
    if (c <= 0.0) return -2.0;
    const double disc = b * b - c;
    if (disc < 0.0 || b > 0.0) return -1.0;
    return -b - std::sqrt(disc);
}

// Where the ray enters a box lo..hi (the slabs), < 0 none
double hit_box(const Ray& r, const float lo[3], const float hi[3]) {
    double t0 = 0.0, t1 = 1e30;
    for (int k = 0; k < 3; ++k) {
        const double a = std::fmin(lo[k], hi[k]), b = std::fmax(lo[k], hi[k]);
        if (std::fabs(r.d[k]) < 1e-12) {
            if (r.o[k] < a || r.o[k] > b) return -1.0;
            continue;
        }
        double ta = (a - r.o[k]) / r.d[k], tb = (b - r.o[k]) / r.d[k];
        if (ta > tb) std::swap(ta, tb);
        t0 = std::fmax(t0, ta);
        t1 = std::fmin(t1, tb);
        if (t0 > t1) return -1.0;
    }
    return t0;
}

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
        a["pick"] = "camera {pos, yaw, pitch, fov, aspect}, then pick {x, y} in -1..1";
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
            list.push_back({{"kind", "hero"}, {"id", "hero"}, {"pos", pos_json(hp)}, {"sphere", json::array({hp[0], hp[1], hp[2] + 0.7f, 1.0f})}});
        }
        std::vector<EditEntity> es;
        mod_code_edit_entities(es);
        for (const EditEntity& e : es) {
            json j{{"kind", e.kind}, {"id", e.key}, {"class", e.cls}, {"pos", pos_json(e.pos)}};
            if (e.box) j["hi"] = pos_json(e.hi);
            if (!e.points.empty()) {
                json pts = json::array();
                for (const auto& p : e.points) pts.push_back(json::array({p[0], p[1], p[2]}));
                j["points"] = std::move(pts);
            }
            if (e.sphere[3] > 0.0f) j["sphere"] = json::array({e.sphere[0], e.sphere[1], e.sphere[2], e.sphere[3]});
            if (std::strcmp(e.kind, "object") == 0) j["section"] = e.section, j["placed"] = e.placed;
            if (std::strcmp(e.kind, "moby") == 0) j["uid"] = e.uid, j["state"] = e.state;
            if (e.moby != 0) j["yaw"] = e.yaw;
            list.push_back(std::move(j));
        }
        a["entities"] = std::move(list);
    } else if (cmd == "camera") {
        // {"pos": [x, y, z], "yaw": deg, "pitch": deg[, "fov": deg][, "aspect": w / h]}: the edit view
        if (!q.contains("pos") || !q["pos"].is_array() || q["pos"].size() != 3) return err("camera: pos [x, y, z], yaw, pitch");
        for (int k = 0; k < 3; ++k) g_view.pos[k] = q["pos"][static_cast<size_t>(k)].get<float>();
        g_view.yaw = q.value("yaw", 0.0f);
        g_view.pitch = q.value("pitch", 0.0f);
        g_view.fov = q.value("fov", 60.0f);
        g_view.aspect = q.value("aspect", g_render_aspect > 0.0f ? g_render_aspect : 16.0f / 9.0f);
        if (!(g_view.fov > 1.0f && g_view.fov < 179.0f) || !(g_view.aspect > 0.0f)) return err("camera: fov 1..179, aspect > 0");
        g_view.set = true;
        // (the picture's own view: a pick matches what is drawn when the edit view's fov and aspect are these)
        a["picture"] = {{"fov", 60.0}, {"aspect", g_render_aspect}};
    } else if (cmd == "pick") {
        // {"x": -1..1, "y": -1..1}: the nearest entity the edit view's ray through that point meets (a moby's or an object's
        // bounding sphere, a trigger's box, a path's first point, the hero), its distance along the ray and the point
        if (!g_view.set) return err("pick: set the edit view first (camera)");
        if (!g_clock.paused() || g_clock.pending() != 0) return err("pause first: the game's memory is read while it is held");
        const Ray ray = view_ray(q.value("x", 0.0), q.value("y", 0.0));
        std::vector<EditEntity> es;
        mod_code_edit_entities(es);
        EditEntity hero;
        hero.kind = "hero";
        hero.key = "hero";
        hero.sphere[0] = hero_view().pos.x, hero.sphere[1] = hero_view().pos.y, hero.sphere[2] = hero_view().pos.z + 0.7f;
        hero.sphere[3] = 1.0f;
        es.push_back(hero);
        // Of the shapes the ray meets, the one the cursor is most on: its centre's distance from the ray over its size (a
        // small crate under the cursor rather than the large mesh whose sphere holds it), the nearest along the ray between
        // equals. Spheres round the camera only when it meets nothing from outside.
        double best = 1e30, best_score = 1e30, around_r = 1e30;
        const EditEntity* got = nullptr;
        const EditEntity* around = nullptr;  // (the smallest sphere round the camera)
        for (const EditEntity& e : es) {
            if (std::strcmp(e.kind, "moby") == 0 && e.state < 0) continue;  // (not in play)
            const double t = e.box ? hit_box(ray, e.pos, e.hi) : hit_sphere(ray, e.sphere);
            if (t == -2.0 && e.sphere[3] < around_r) around_r = e.sphere[3], around = &e;
            if (t < 0.0) continue;
            double c[3], size = 0.0;
            for (int k = 0; k < 3; ++k) {
                c[k] = e.box ? (e.pos[k] + e.hi[k]) * 0.5 : e.sphere[k];
                if (e.box) size += (e.hi[k] - e.pos[k]) * (e.hi[k] - e.pos[k]) * 0.25;
            }
            size = e.box ? std::sqrt(size) : e.sphere[3];
            double along = 0.0, off = 0.0;
            for (int k = 0; k < 3; ++k) along += (c[k] - ray.o[k]) * ray.d[k];
            for (int k = 0; k < 3; ++k) {
                const double v = c[k] - ray.o[k] - along * ray.d[k];
                off += v * v;
            }
            const double score = std::sqrt(off) / std::fmax(size, 1e-3);
            if (score < best_score - 1e-6 || (score <= best_score + 1e-6 && t < best)) best = t, best_score = score, got = &e;
        }
        if (got == nullptr && around != nullptr) got = around, best = 0.0, best_score = 0.0;
        a["ray"] = {{"from", json::array({ray.o[0], ray.o[1], ray.o[2]})}, {"dir", json::array({ray.d[0], ray.d[1], ray.d[2]})}};
        if (got == nullptr) {
            a["id"] = nullptr;
        } else {
            a["id"] = got->key;
            a["kind"] = got->kind;
            a["t"] = best;
            a["score"] = best_score;
            a["point"] = json::array({ray.o[0] + best * ray.d[0], ray.o[1] + best * ray.d[1], ray.o[2] + best * ray.d[2]});
        }
    } else if (cmd == "preview") {
        // {"id": ..., "pos": [x, y, z][, "yaw": radians]}: the entity moved in the game's memory only (a trigger: its low
        // corner); undone by `revert` or a `reload`. A moby's or an object's through the plugins' journaled writes.
        if (!g_clock.paused() || g_clock.pending() != 0) return err("pause first: a live edit is made while the game is held");
        if (!q.contains("id") || !q["id"].is_string()) return err("preview: id");
        EditEntity e;
        if (!find_entity(q["id"].get<std::string>(), e)) return err("preview: no entity " + q["id"].get<std::string>());
        if (e.moby == 0 && e.trigger < 0) return err(std::string("preview: a ") + e.kind + " is not moved live (at the cook)");
        float pos[3] = {e.pos[0], e.pos[1], e.pos[2]};
        if (q.contains("pos")) {
            if (!q["pos"].is_array() || q["pos"].size() != 3) return err("preview: pos [x, y, z]");
            for (int k = 0; k < 3; ++k) pos[k] = q["pos"][static_cast<size_t>(k)].get<float>();
        }
        const bool has_yaw = q.contains("yaw") && q["yaw"].is_number();
        const float yaw = has_yaw ? q["yaw"].get<float>() : e.yaw;
        if (g_undo.count(e.key) == 0) g_undo[e.key] = Undo{{e.pos[0], e.pos[1], e.pos[2]}, e.yaw};
        if (!mod_code_edit_place(e, pos, has_yaw ? &yaw : nullptr)) return err("preview: it cannot be moved now");
        find_entity(e.key, e);
        a["id"] = e.key;
        a["pos"] = pos_json(e.pos);
        a["yaw"] = e.yaw;
        a["previewed"] = g_undo.size();
    } else if (cmd == "revert") {
        // every live edit undone: each entity previewed back where it was before its first preview
        if (!g_clock.paused() || g_clock.pending() != 0) return err("pause first: a live edit is made while the game is held");
        json back = json::array(), gone = json::array();
        for (const auto& [id, u] : g_undo) {
            EditEntity e;
            if (find_entity(id, e) && mod_code_edit_place(e, u.pos, e.moby != 0 ? &u.yaw : nullptr)) back.push_back(id);
            else gone.push_back(id);
        }
        g_undo.clear();
        a["reverted"] = std::move(back);
        a["gone"] = std::move(gone);
    } else if (cmd == "reload") {
        // the level loaded again (the game's own level change to the same level: a level mod's from its build, as it is
        // on the disk now), then held at the first frame after its start: level_loaded, then paused. The live edits gone.
        if (lw(0x0015ed84) < 0) return err("reload: no level");
        const json lv = level_json();
        g_reload = true;
        g_reload_id = lv["level_id"].get<std::string>();
        g_reload_level = lv["level"].get<int32_t>();
        g_undo.clear();
        g_clock.play();
        g_until_level = true;
        g_until_id = g_reload_id.empty() ? std::to_string(g_reload_level) : g_reload_id;
        a["level"] = g_reload_level;
        a["level_id"] = g_reload_id;
    } else if (cmd == "select") {
        // {"ids": [...]}: the entities drawn selected (their outline and the move gizmo); ids the level has not: "unknown"
        if (!q.contains("ids") || !q["ids"].is_array()) return err("select: ids [...]");
        if (!g_clock.paused() || g_clock.pending() != 0) return err("pause first: the game's memory is read while it is held");
        std::vector<EditEntity> es;
        mod_code_edit_entities(es);
        std::set<std::string> known{"hero"};
        for (const EditEntity& e : es) known.insert(e.key);
        g_selected.clear();
        json unknown = json::array();
        for (const json& id : q["ids"]) {
            if (!id.is_string()) return err("select: ids are strings");
            if (known.count(id.get<std::string>()) != 0) g_selected.insert(id.get<std::string>());
            else unknown.push_back(id);
        }
        a["selected"] = json(std::vector<std::string>(g_selected.begin(), g_selected.end()));
        a["unknown"] = std::move(unknown);
    } else if (cmd == "overlay") {
        // [{"on": bool}]: the overlay drawn over the held picture or not; the answer: its lines last drawn, in the
        // framebuffer's pixels (y down) as [x0, y0, x1, y1, width, colour 0xAABBGGRR]
        if (q.contains("on")) {
            if (!q["on"].is_boolean()) return err("overlay: on true or false");
            g_overlay_on = q["on"].get<bool>();
        }
        a["on"] = g_overlay_on;
#ifdef RAC1_DEVTOOLS
        a["drawn"] = true;
#else
        a["drawn"] = false;  // (no ImGui in this build: nothing is drawn)
#endif
        a["pictures"] = g_overlay_pictures;
        a["picture"] = json::array({g_overlay_picture[0], g_overlay_picture[1]});
        json lines = json::array();
        for (const OverlayLine& l : g_overlay_last) lines.push_back(json::array({l.x0, l.y0, l.x1, l.y1, l.width, l.rgba}));
        a["lines"] = std::move(lines);
    } else if (cmd == "shot") {
        // {"file": path}: the next picture drawn saved there (a PPM); {"event": "shot", "file", "size"} once written
        if (!q.contains("file") || !q["file"].is_string() || q["file"].get<std::string>().empty()) return err("shot: file");
        g_shot_file = q["file"].get<std::string>();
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

bool overlay_wanted() { return g_on && g_overlay_on && g_held; }

void overlay_build(const float view_proj[16], const float rect[4], float w, float h, std::vector<OverlayLine>& out) {
    out.clear();
    if (!overlay_wanted()) return;
    namespace col = rac::edit::colour;
    rac::edit::Overlay o;
    o.begin(view_proj, rect, w, h);
    std::vector<EditEntity> es;
    mod_code_edit_entities(es);
    EditEntity hero;
    hero.kind = "hero";
    hero.key = "hero";
    hero.pos[0] = hero_view().pos.x, hero.pos[1] = hero_view().pos.y, hero.pos[2] = hero_view().pos.z;
    hero.sphere[0] = hero.pos[0], hero.sphere[1] = hero.pos[1], hero.sphere[2] = hero.pos[2] + 0.7f, hero.sphere[3] = 1.0f;
    es.push_back(hero);
    // the triggers' boxes and the paths always; the selection white, its gizmo at its place (a box's: its centre)
    for (const EditEntity& e : es) {
        const bool sel = g_selected.count(e.key) != 0;
        if (e.box) o.box(e.pos, e.hi, sel ? col::kSelected : col::kTrigger, sel ? 3.0f : 2.0f);
        else if (!e.points.empty()) o.path(e.points, sel ? col::kSelected : col::kPath, sel ? 3.0f : 2.0f);
        if (!sel) continue;
        if (!e.box && e.sphere[3] > 0.0f && e.points.empty()) o.sphere(e.sphere, e.sphere[3], col::kSelected, 2.0f);
        float at[3];
        for (int k = 0; k < 3; ++k) at[k] = e.box ? (e.pos[k] + e.hi[k]) * 0.5f : e.pos[k];
        const float d = o.depth(at);
        if (d > 0.0f) o.gizmo(at, d * 0.12f);  // (about the same size on the picture however far)
    }
    for (const rac::edit::Segment& s : o.segments()) out.push_back({s.x0, s.y0, s.x1, s.y1, s.rgba, s.width});
    g_overlay_last = out;
    ++g_overlay_pictures;
    g_overlay_picture[0] = w, g_overlay_picture[1] = h;
}

bool reload_wanted(std::string& level_id, int& level) {
    if (!g_on || !g_reload) return false;
    g_reload = false;
    level_id = g_reload_id;
    level = g_reload_level;
    return true;
}

const char* shot_wanted() { return g_on && !g_shot_file.empty() ? g_shot_file.c_str() : nullptr; }
void shot_done(int w, int h) {
    g_link.broadcast(json{{"event", "shot"}, {"file", g_shot_file}, {"size", json::array({w, h})}, {"frame", g_last_frame},
                          {"overlay", overlay_wanted()}}.dump());
    g_shot_file.clear();
}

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
    // held: the picture drawn from the edit view (once it is set); the game's own camera given back when it runs
    g_held = steps == 0 && g_clock.paused();
    if (g_held && g_view.set) {
        const double kDeg = 3.14159265358979323846 / 180.0;
        const double cy = std::cos(g_view.yaw * kDeg), sy = std::sin(g_view.yaw * kDeg);
        const double cp = std::cos(g_view.pitch * kDeg), sp = std::sin(g_view.pitch * kDeg);
        g_view_debug = true;
        g_view_debug_eye = glm::vec3(g_view.pos[0], g_view.pos[1], g_view.pos[2]);
        g_view_debug_at = g_view_debug_eye + glm::vec3(static_cast<float>(cp * cy), static_cast<float>(cp * sy), static_cast<float>(sp));
        g_drew_view = true;
    } else if (g_drew_view && !g_held) {
        g_view_debug = false;
        g_drew_view = false;
    }
    if (steps == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));  // (held: the host frame's loop does not spin)
    return steps;
}

}  // namespace rac1::edit_mode
