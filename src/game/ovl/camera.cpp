// Ported overlay code: the camera system (0x1eb188..0x1ee6b8).
//
// 48 cameras at 0x167150 (0xa0 each, live flags 0x169890): rows +0x00/+0x10/+0x20, position
// +0x30, the drawn position +0x64, the work block +0x70, the switch priority +0x7c, the
// switch state +0x7d/+0x7e, the level camera index +0x84, the type id +0x86, the row of the
// type table 0x1ea880 +0x8c (0x14 each: id, then the accept / init / update / exit functions),
// the active flag +0x8e. The active camera *(0x166e00), the previous one *(0x166e04); the view
// the renderer reads: position 0x166dc0, Euler angles 0x166dd0, rows 0x166fd0..0x167000.
#include <game/ovl/frame_stages.h>
#include <game/hero/hero.h>
#include <game/collision/collision.h>
#include <game/ovl/cached_tables.h>
#include <game/ovl/camera_types.h>
#include <game/ovl/kerwan_camera.h>
#include <game/ovl/variants_l3.h>
#include <game/ovl/eudora_mobys.h>
#include <game/ovl/rilgar_hooks.h>
#include <game/ovl/blarg_hooks.h>
#include <game/ovl/umbris_hooks.h>
#include <game/ovl/gaspar_hooks.h>
#include <game/ovl/batalia_hooks.h>
#include <game/ovl/orxon_hooks.h>
#include <game/ovl/pokitaru_hooks.h>
#include <game/ovl/hoven_hooks.h>
#include <game/ovl/gemlik_hooks.h>
#include <game/ovl/oltanis_hooks.h>
#include <game/ovl/quartu_hooks.h>
#include <game/ovl/kalebo_hooks.h>
#include <game/ovl/veldin_orbit_hooks.h>
#include <game/ovl/veldin_finale_hooks.h>
#include <game/ovl/variants_l2.h>
#include <game/ovl/novalis_level_fns.h>
#include <game/ovl/ovl_reloc.h>
#include <game/level/level_data.h>
#include <game/level/level_read.h>
#include <game/ovl/ovl_common.h>
#include <game/port_stubs.h>
#include <bit>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <game/camera/cameras.h>
#include <game/camera/cameras_state.h>

namespace rac1 {

// (see ovl.h: none until a session's hero context makes one)
uint32_t g_camera_types_table = 0;

namespace {
constexpr OvConst<0x001ea880u> TYPES{};
// orig: (helper) a 32-bit EE word as the int32_t& the timer helpers take
int32_t& ref32(uint32_t a) { return *static_cast<int32_t*>(ee_ram_ptr(a)); }
// orig: (helper) the type table: the overlay's, or (enhancement: a session's hero context, hero_modes.cpp) a larger copy in the
// session heap with that level's own camera types added
uint32_t types_base() { return g_camera_types_table != 0 ? g_camera_types_table : static_cast<uint32_t>(TYPES); }
// orig: (helper) the type-table function `col` (4 accept, 8 init, 0xc update, 0x10 exit) of a camera: the overlay's table
// from the level cache (cached_tables.h), else (a session's copy, or no cache) the game's memory
uint32_t type_fn(uint32_t cam, uint32_t col) {
    const int32_t off = camera_at(cam).type_row * 0x14 + static_cast<int32_t>(col);
    if (g_camera_types_table != 0) {
        tables::note_memory_read(tables::Reader::TypeFn, tables::Why::SessionCopy);
    } else if (uint32_t v = 0; tables::camera_type_word(off, v, tables::Reader::TypeFn)) {
        if (tables::check_on()) tables::compare(tables::Reader::TypeFn, "camera type word", static_cast<uint32_t>(off), v, lwu(TYPES + static_cast<uint32_t>(off)));
        return v;
    }
    return lwu(types_base() + static_cast<uint32_t>(off));
}
// orig: (helper) the level camera entry (0x20 each at *(0x15ef50)) of a camera
uint32_t level_entry(uint32_t cam) { return lvd::camera(camera_at(cam).level_index); }
// orig: (helper) the three unit rows of the hero's matrix *(0x1413d0) + 0xc0
void hero_rows(Vec4& r0, Vec4& r1, Vec4& r2) {
    vec3_set_length(r0, V(hero_view().moby + 0xc0), 1.0f);
    vec3_set_length(r1, V(hero_view().moby + 0xd0), 1.0f);
    vec3_set_length(r2, V(hero_view().moby + 0xe0), 1.0f);
}
// orig: (host) RAC1_CAM_TRACE=1 (testing): every camera switch on stderr
void cam_trace(const char* what, uint32_t old, uint32_t cam) {
    static const bool on = std::getenv("RAC1_CAM_TRACE") != nullptr;
    if (!on) return;
    auto idx = [](uint32_t c) { return c == 0 ? -1 : static_cast<int>((c - camera_view().cameras[0].ee_addr()) / 0xa0); };
    std::fprintf(stderr, "[cam] %s f%u: cam %d (type %d, trig %u, prio %u, req %d) -> cam %d (type %d, trig %u, prio %u, kind %d) hero %.2f %.2f %.2f\n", what,
                 camera_view().frames.as<uint32_t>(), idx(old), old ? static_cast<int16_t>(camera_at(old).type) : -1, old ? static_cast<uint32_t>(camera_at(old).trigger) : 0u, old ? static_cast<uint8_t>(camera_at(old).priority) : 0u,
                 old ? static_cast<int16_t>(camera_at(old).request) : 0, idx(cam), static_cast<int16_t>(camera_at(cam).type), static_cast<uint32_t>(camera_at(cam).trigger), static_cast<uint8_t>(camera_at(cam).priority),
                 lvd::camera_data_of(level_entry(cam)) ? static_cast<int>(lbu(lvd::camera_data_of(level_entry(cam)) + 0x1d)) : -1,
                 static_cast<double>(hero_view().pos.x), static_cast<double>(hero_view().pos.y), static_cast<double>(hero_view().pos.z));
}
// orig: (host) RAC1_CAM_TRACE=1: a change of the hero's camera request 0x1415d4 or of the active camera's request +0x7e
void cam_trace_frame(uint32_t cur) {
    static const bool on = std::getenv("RAC1_CAM_TRACE") != nullptr;
    if (!on) return;
    static int32_t last_req = -999, last_7e = -999;
    static uint32_t last_cur = 0;
    const int32_t req = hero_view().word_2284, r7e = cur ? static_cast<int16_t>(camera_at(cur).request) : -1;
    if (req != last_req || r7e != last_7e || cur != last_cur || camera_view().frames.as<uint32_t>() % 30 == 0)
        std::fprintf(stderr, "[cam] f%u: active cam %d (type %d) +0x7e %d, hero camera request 0x1415d4 = %d, hero %.2f %.2f %.2f\n", camera_view().frames.as<uint32_t>(),
                     cur ? static_cast<int>((cur - camera_view().cameras[0].ee_addr()) / 0xa0) : -1, cur ? static_cast<int16_t>(camera_at(cur).type) : -1, r7e, req, static_cast<double>(hero_view().pos.x),
                     static_cast<double>(hero_view().pos.y), static_cast<double>(hero_view().pos.z));
    last_req = req;
    last_7e = r7e;
    last_cur = cur;
}
// orig: (host) RAC1_CAM_TRACE=1: the level's cameras at the level start
void cam_trace_list() {
    static const bool on = std::getenv("RAC1_CAM_TRACE") != nullptr;
    if (!on) return;
    std::fprintf(stderr, "[cam] slots: follow-camera hook %08x, callback queue %08x\n", camera_view().follow_hook.ee_addr(), camera_view().callbacks[0].ee_addr());
    for (int32_t i = 0; i < lvd::camera_count(); ++i) {
        const uint32_t cam = camera_view().cameras[i].ee_addr();
        const uint32_t e = level_entry(cam), data = lvd::camera_data_of(e);
        std::fprintf(stderr, "[cam] level cam %d: type %d row %d (fns %08x %08x %08x %08x) trig %u prio %u kind %u pos %.1f %.1f %.1f data %08x box %08x\n", i,
                     static_cast<int16_t>(camera_at(cam).type), static_cast<int16_t>(camera_at(cam).type_row), type_fn(cam, 4), type_fn(cam, 8), type_fn(cam, 0xc), type_fn(cam, 0x10), static_cast<uint32_t>(camera_at(cam).trigger),
                     static_cast<uint8_t>(camera_at(cam).priority), lbu(data + 0x1d), static_cast<double>(lvd::camera_f32(e)), static_cast<double>(lvd::camera_f32(e + 4)), static_cast<double>(lvd::camera_f32(e + 8)), data,
                     lwu(data + 0xc));
        if (lw(data + 0xc) >= 0) {  // (its box, 0x80 each at *(0x1600ec): the centre +0x30)
            const uint32_t box = lvd::box(lvd::BOXES, lw(data + 0xc));
            std::fprintf(stderr, "[cam]   box %d at %.1f %.1f %.1f\n", lw(data + 0xc), static_cast<double>(lvd::shape_f32(box + 0x30)), static_cast<double>(lvd::shape_f32(box + 0x34)),
                         static_cast<double>(lvd::shape_f32(box + 0x38)));
        }
        std::fprintf(stderr, "[cam]   data:");
        for (uint32_t k = 0; k < 0x40; k += 4) std::fprintf(stderr, " %08x", lwu(data + k));
        std::fprintf(stderr, "\n");
        if (camera_at(cam).type == 3 && lw(data + 0x24) >= 0) {
            const uint32_t t = lvd::rail(lw(data + 0x24));
            std::fprintf(stderr, "[cam]   0x15f70c[%d]:", lw(data + 0x24));
            for (uint32_t k = 0; k < 0x20; k += 4) std::fprintf(stderr, " %08x", k < 0x18 ? lvd::rail_u32(t + k) : lwu(t + k));  // (+0x18 / +0x1c: no record holds them)
            std::fprintf(stderr, "\n");
        }
        if (camera_at(cam).type == 3 && on_novalis() && lw(data + 0x20) >= 0) {  // (Novalis's type 3: its path, *(0x1b0930)[data +0x20])
            const uint32_t path = lvd::of_level(1).path(lw(data + 0x20));
            std::fprintf(stderr, "[cam]   path %d (%d points):", lw(data + 0x20), lvd::path_n(path));
            for (int32_t k = 0; k < lvd::path_n(path) && k < 64; ++k)
                std::fprintf(stderr, " (%.1f %.1f %.1f)", static_cast<double>(lvd::path_f32(path + 0x10 + static_cast<uint32_t>(k) * 0x10)),
                             static_cast<double>(lvd::path_f32(path + 0x14 + static_cast<uint32_t>(k) * 0x10)), static_cast<double>(lvd::path_f32(path + 0x18 + static_cast<uint32_t>(k) * 0x10)));
            std::fprintf(stderr, "\n");
        }
    }
}
}  // namespace

// The camera type functions of the table at 0x1ea880, called through their EE addresses.
// orig: (helper) jalr to a camera type function: accept (cam, current) returns -1 / 0 / 1
int32_t camera_type_call(uint32_t fn, uint32_t cam, uint32_t other) {
    if (on_camera_level(BATALIA)) {  // level 8's own camera types (3 and 0x12: accept / init / update / exit at its own addresses)
        int32_t r = 0;
        if (batalia_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(OLTANIS)) {  // level 14's own camera types (0x13, 0x14, 0x15: accept / init / update / exit at its own addresses)
        int32_t r = 0;
        if (oltanis_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(GEMLIK)) {  // level 13's own camera type (0x13: accept / init / update at its own addresses)
        int32_t r = 0;
        if (gemlik_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(QUARTU)) {  // level 15's own camera types (0x13 and 0x16: accept / init / update / exit at its own addresses)
        int32_t r = 0;
        if (quartu_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(KALEBO)) {  // level 16's own camera types (3 and 8: accept / init / update (/ exit) at its own addresses)
        int32_t r = 0;
        if (kalebo_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(ORXON)) {  // level 10's own camera type (0x13: accept / init / update / exit at its own addresses)
        int32_t r = 0;
        if (orxon_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(VELDIN_ORBIT)) {  // level 17's own camera type (3: accept / init / update / exit at its own addresses)
        int32_t r = 0;
        if (veldin_orbit_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(VELDIN_FINALE)) {  // level 18's own camera type 0x12's accept (its init / update / exit are Veldin's)
        int32_t r = 0;
        if (veldin_finale_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(UMBRIS)) {  // level 7's own camera type (0x12: accept / init / update / exit at its own addresses)
        int32_t r = 0;
        if (umbris_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(BLARG)) {  // level 6's own camera type (0x12: accept / init / update / exit at its own addresses)
        int32_t r = 0;
        if (blarg_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(RILGAR)) {  // Rilgar's own camera types (3 and 8: accept / init / update / exit at its own addresses)
        int32_t r = 0;
        if (rilgar_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(HOVEN)) {  // level 12's own camera type function (type 0x12's accept; its init / update / exit are Veldin's)
        int32_t r = 0;
        if (hoven_camera_type_call(fn, cam, other, &r)) return r;
    }
    if (on_camera_level(EUDORA)) {  // Eudora's own camera type (1: accept / init / update / exit at its own addresses, no Veldin
                                    // equivalent; the port of Kerwan's and Eudora's copies, kerwan_camera.cpp)
        switch (lvl_key(fn)) {
        case L4_CASE(0x002ed850): return cam_type1_accept(cam, other);
        case L4_CASE(0x002ed920): cam_type1_init(cam); return 0;
        case L4_CASE(0x002ed940): cam_type1_update(cam); return 0;
        case L4_CASE(0x002ed960): cam_type1_exit(cam); return 0;
        default: break;
        }
    }
    switch (ovl_code_to_veldin(fn)) {  // (the level's code address as Veldin's: the ports' cases)
    case 0x002e9c20: return cam0_accept(cam, other);
    case 0x002e6d60: cam0_init(cam); return 0;
    case 0x002e9c28: cam0_update(cam); return 0;
    case 0x002e9cb8: cam0_exit(cam); return 0;
    case 0x002ea488: return cam_look_accept(cam, other);
    case 0x002ea7a0: cam_look_init(cam); return 0;
    case 0x002e9f38: cam_look_update(cam); return 0;
    case 0x002ea810: cam_look_exit(cam); return 0;
    case 0x002ead60: cam5_init(cam); return 0;
    case 0x002eb218: cam5_update(cam); return 0;
    case 0x002ebb00: cam6_init(cam); return 0;
    case 0x002ebbb0: cam6_update(cam); return 0;
    case 0x002ebbd8: cam7_init(cam); return 0;
    case 0x002ec6c0: cam7_update(cam); return 0;
    case 0x002ec7b0: cam7_exit(cam); return 0;
    case 0x002ed230: return cam_mod5_accept(cam);
    case 0x002ed8b0: return cam_mod6_accept(cam);
    case 0x002ed330: case 0x002ed338: case 0x002ed340:  // the modifiers' init / update / exit: empty
    case 0x002ed938: case 0x002ed940: case 0x002ed948: return 0;
    case 0x002eb210: case 0x002ebaf8: case 0x002ec6b8: return 0;  // types 2 / 3 / 4's accept: v0 = 0
    case 0x002eb270: case 0x002ebbd0: return 0;                   // types 2 / 3's exit: empty
    default:
        // Aridia's own type 0x12 (its accept function: the modifier 6's, forked): the port of every level's copy (kerwan_camera.cpp)
        if (on_camera_level(ARIDIA) && fn == L2_ADDR(0x002fc298)) return cam_type18_accept(cam, other);
        if (int32_t r = 0; level_camera_type_call(fn, cam, other, r)) return r;  // (a level's own camera type)
        TODO_PORT(fn, "camera type function")(cam, other);
        return 0;
    }
}

// orig: (helper) jalr to one of the end-of-update callbacks queued at 0x168ff0
void camera_callback_call(uint32_t fn) {
    // Aridia's and Eudora's own copies of the look-height callback (queued by their camera hooks 0x2fa710 / 0x2f0448): the
    // port of every level's copy (kerwan_camera.cpp)
    if (on_camera_level(ARIDIA) && fn == L2_ADDR(0x002fa770)) {
        cam0_level_callback(0);
        return;
    }
    if (on_camera_level(EUDORA) && fn == L4_ADDR(0x002f04a8)) {
        cam0_level_callback(0);
        return;
    }
    if (on_camera_level(ORXON) && orxon_camera_callback_call(fn)) return;  // (level 10's own: 0x2f4b78, queued by the camera hook 0x2f4b18)
    if (on_camera_level(POKITARU) && pokitaru_camera_callback_call(fn)) return;  // (level 11's own: 0x327af0, queued by the camera hook 0x327a90)
    if (on_camera_level(HOVEN) && hoven_camera_callback_call(fn)) return;  // (level 12's own: 0x314950, queued by the camera hook 0x3148f0)
    if (on_camera_level(GEMLIK) && gemlik_camera_callback_call(fn)) return;  // (level 13's own: 0x316ba8, queued by the camera hook 0x316b48)
    if (on_camera_level(OLTANIS) && oltanis_camera_callback_call(fn)) return;  // (level 14's own: 0x313240, queued by the camera hook 0x3131e0)
    if (on_camera_level(QUARTU) && quartu_camera_callback_call(fn)) return;  // (level 15's own: 0x2f69e0, queued by the camera hook 0x2f6980)
    if (on_camera_level(KALEBO) && kalebo_camera_callback_call(fn)) return;  // (level 16's own: 0x2f3ae8, queued by the camera hook 0x2f3a88)
    if (on_camera_level(VELDIN_ORBIT) && veldin_orbit_camera_callback_call(fn)) return;  // (level 17's own: 0x2fff98, queued by the camera hook 0x2fff38)
    if (on_camera_level(VELDIN_FINALE) && veldin_finale_camera_callback_call(fn)) return;  // (level 18's own: 0x305378, queued by the camera hook 0x305318)
    if (on_camera_level(GASPAR) && gaspar_camera_callback_call(fn)) return;  // (level 9's own: 0x314280, queued by the camera hook 0x314220)
    if (on_camera_level(UMBRIS) && umbris_camera_callback_call(fn)) return;  // (level 7's own: 0x3280f0, queued by the camera hook 0x328090)
    if (on_camera_level(BLARG) && blarg_camera_callback_call(fn)) return;  // (level 6's own: 0x314810, queued by the camera hook 0x3147b0)
    if (on_camera_level(RILGAR) && rilgar_camera_callback_call(fn)) return;  // (Rilgar's own: 0x328fe0, queued by the camera hook 0x328f80)
    if (on_camera_level(KERWAN) && fn == L3_ADDR(0x002eb468)) {  // (Kerwan's own, queued by the camera hook 0x2eb408: kerwan_camera.cpp)
        cam0_level_callback(0);
        return;
    }
    switch (ovl_code_to_veldin(fn)) {  // (the level's code address as Veldin's: the ports' cases)
    default:
        TODO_PORT(fn, "camera end-of-update callback")();
        return;
    }
}

namespace {
// the spring's velocity read and written: an EE word (lwc1 / swc1) or a float cell (ovl_common.h)
[[gnu::always_inline]] inline float vel_get(uint32_t a) { return lwc1(a); }
[[gnu::always_inline]] inline void vel_set(uint32_t a, float v) { swc1(a, v); }
[[gnu::always_inline]] inline float vel_get(const F32Cell& c) { return c.get(); }
[[gnu::always_inline]] inline void vel_set(const F32Cell& c, float v) { c.set(v); }

// camera_spring's body over the velocity `vel` (an EE word's address or a float cell)
template <typename Vel>
[[gnu::always_inline]] inline float camera_spring_body(float cur, float target, float k, float d, float max, const Vel& vel) {
    const float diff = target - cur;
    float v = vel_get(vel);
    v = v + (k * diff - d * v);
    vel_set(vel, v);
    if (max != 0.0f) {
        if (max < v) vel_set(vel, max);
        else if (v < -max) vel_set(vel, -max);
    }
    if (abs_f(diff) < vel_get(vel)) {
        vel_set(vel, abs_f(diff));
    } else {
        const float n = -abs_f(diff);
        if (vel_get(vel) < n) vel_set(vel, -abs_f(diff));
    }
    return cur + vel_get(vel);
}
}  // namespace

// orig: 0x001eb240 — move `cur` toward `target` with the velocity *vel (spring k, damping d,
// |vel| clamped to max when max != 0, never past the target).
float camera_spring(float cur, float target, float k, float d, float max, uint32_t vel) { return camera_spring_body(cur, target, k, d, max, vel); }
// orig: 0x001eb240 (cell form: the velocity a view's field, where its storage keeps it)
float camera_spring_cell(float cur, float target, float k, float d, float max, F32Cell vel) { return camera_spring_body(cur, target, k, d, max, vel); }

// orig: 0x001eb188 — run and clear the callbacks queued at 0x168ff0 (count 0x15ef4c).
void camera_callbacks_run() {
    for (int32_t i = 0; i < lw(OV(0x0015ef4c)); ++i) camera_callback_call(camera_view().callbacks[i]);
    sw(OV(0x0015ef4c), 0);
}

// orig: 0x001eb468 — the camera marker moby (0x166ed4): spawned for the type-0 camera, retired otherwise.
void camera_marker_update(uint32_t cam) {
    if (camera_at(cam).type == 0) {
        if (camera_view().f_166ed4 == 0) camera_view().f_166ed4 = camera_marker_spawn_v(camera_view().position.value());
    } else if (camera_view().f_166ed4 != 0) {
        moby_retire(camera_view().f_166ed4.as<uint32_t>());
        camera_view().f_166ed4 = 0;
    }
}

// orig: 0x001eb4c8 — the type's init function.
void camera_type_init(uint32_t cam) {
    const uint32_t fn = type_fn(cam, 8);
    if (fn != 0) camera_type_call(fn, cam, 0);
}

// orig: 0x001eb9d8 — the type's exit / pre-update function.
void camera_type_exit(uint32_t cam) {
    const uint32_t fn = type_fn(cam, 0x10);
    if (fn != 0) camera_type_call(fn, cam, 0);
}

// orig: 0x001eb510 — make `cam` the active camera, with the transition the old one asks for.
void camera_switch(uint32_t cam) {
    int32_t kind = 0;
    const uint32_t old = camera_view().active;
    cam_trace("switch", old, cam);
    const uint32_t data = lvd::camera_data_of(level_entry(cam));
    const int32_t req = camera_at(old).request;
    if (data != 0) kind = lbu(data + 0x1d);
    auto speed = [&](bool pal_slow) {  // the blend speed of the new camera (+0x78, default 0.018)
        const float f = camera_at(cam).blend_speed;
        camera_view().transition_kind = 0;
        if (0.0f < f) {
            camera_view().f_166f08 = f;
            camera_view().f_166f14 = f;
        } else {
            camera_view().f_166f08 = u2f(0x3c9374bcu);
            camera_view().f_166f14 = u2f(0x3c9374bcu);
            if (pal_slow && lw(0x0015ed84) == 1) {
                camera_view().f_166f08 = u2f(0x3c23d70au);
                camera_view().f_166f14 = u2f(0x3c23d70au);
            }
        }
    };
    auto mode = [&] { camera_view().transition_mode = camera_view().transition_mode == 0 ? 1u : 2u; };
    if (req == 4) {
        camera_at(cam).active = 1;
    } else if (req == 2 || kind == 1 || kind == 5) {
        if (kind == 1) {
            speed(false);
        } else if (kind == 5) {
            camera_view().transition_kind = 2;
            const float f = camera_at(cam).blend_speed;
            camera_view().f_166f74 = 0.0f < f ? static_cast<uint32_t>(float_to_int(f)) : 0x28u;
        }
        mode();
    } else if (req == 3 || req == 5 || kind == 3 || kind == 6) {
        camera_at(cam).position.copy_from_ee(camera_at(old).position.ee_addr());
        camera_at(cam).rows[0].copy_from_ee(old);
        camera_at(cam).rows[1].copy_from_ee(camera_at(old).rows[1].ee_addr());
        camera_at(cam).rows[2].copy_from_ee(camera_at(old).rows[2].ee_addr());
        camera_at(cam).switch_state = 2;
        if (camera_at(old).request == 5 || kind == 6) {
            speed(true);
            mode();
        }
    } else {
        camera_at(cam).active = 1;
    }
    camera_at(old).request = 0;
    camera_at(old).switch_state = 0;
    camera_at(old).active = 0;
    camera_view().previous = old;
    mem_copy128(camera_view().work_copy.ee_addr(), camera_view().work.ee_addr(), 0x280);
    camera_view().previous_camera().work = camera_view().work_copy.ee_addr();
    camera_view().active = cam;
    camera_at(cam).work = camera_view().work.ee_addr();
    camera_view().frames = 0;
    camera_type_init(cam);
    sub_001eb128();
    if (lw(OV(0x0016c06c)) == 0) camera_view().position.copy_from_ee(camera_at(cam).position.ee_addr());
    camera_at(cam).drawn_position[0] = camera_at(cam).position.x;
    camera_at(cam).drawn_position[1] = camera_at(cam).position.y;
    camera_at(cam).drawn_position[2] = camera_at(cam).position.z;
}

// orig: 0x001eb810 — may camera `cam` take over from `cur`? (by its type's accept function,
// then by its trigger kind +0x74: 0 always, 1 / 2 when armed, 4 inside its box, 7 by the
// hero's state; a higher priority +0x7c than the current camera unless that one asks out)
int32_t camera_accept(uint32_t cam, uint32_t cur) {
    if (camera_at(cam).priority == 0) return 0;
    const uint32_t fn = type_fn(cam, 4);
    if (fn != 0) {
        const int32_t r = camera_type_call(fn, cam, cur);
        if (r == -1) return 0;
        if (r == 1) return 1;
    }
    const uint32_t trig = camera_at(cam).trigger;
    auto higher = [&] { return camera_at(cur).priority < camera_at(cam).priority; };
    switch (trig) {
    case 1:
    case 2:
        if (camera_at(cam).switch_state == 0) return 0;
        [[fallthrough]];
    case 0:
        if (cur == 0) return 1;
        if (camera_at(cur).request != 0) return 1;
        return higher() ? 1 : 0;
    case 4: {
        const uint32_t data = lvd::camera_data_of(level_entry(cam));
        if (cur != 0 && camera_at(cur).request == 0 && !higher()) return 0;
        return point_in_box_ref(hero_view().pos, lw(data + 0xc)) != 0 ? 1 : 0;
    }
    case 7: {
        const int32_t id = camera_at(cam).type;
        if (id != hero_view().word_2284) return 0;
        if (camera_at(cur).request == 0 && !higher()) return 0;
        if (id != 3) return 1;
        const int32_t k = lw(lvd::camera_data_of(level_entry(cam)) + 0x24);
        if (k < 0) return 1;
        if (hero_view().word_560 != lvd::rail_s32(lvd::rail(k) + 0x10)) return 0;
        return hero_view().word_570 == 0 ? 1 : 0;
    }
    default:
        return 0;
    }
}

// orig: 0x001eba20 — pick the camera for this frame (switching when a live one accepts) and
// run its type update; the drawn position +0x64 follows +0x30.
int32_t camera_select() {
    uint32_t cur = camera_view().active;
    bool switched = false;
    cam_trace_frame(cur);
    camera_type_exit(cur);
    uint32_t c = camera_view().cameras[0].ee_addr();
    for (int32_t i = 0; i < 48; ++i, c += 0xa0) {
        if (camera_view().live[i] == 0 || c == cur) continue;
        if (camera_accept(c, cur) != 0) {
            cur = c;
            switched = true;
        }
    }
    if (switched) camera_switch(cur);
    const uint32_t fn = type_fn(cur, 0xc);
    camera_marker_update(cur);
    if (fn != 0) camera_type_call(fn, cur, 0);
    swc1(cur + 0x64, lwc1(cur + 0x30));
    swc1(cur + 0x68, lwc1(cur + 0x34));
    swc1(cur + 0x6c, lwc1(cur + 0x38));
    camera_callbacks_run();
    return -1;
}

// orig: 0x001ebb30 — the two angles and distance of a - b in the frame (x, y, z): out = {yaw
// about z from x (signed by y), pitch from the z axis plane, distance}.
void camera_angles_v(float* out, const Vec4& a, const Vec4& b, const Vec4& x, const Vec4& y, const Vec4& z) {
    Vec4 d, pz, flat, unit, rot;
    vec3_sub(d, a, b);
    vec3_set_length(pz, z, vec3_dot(d, z));
    vec3_sub(flat, d, pz);
    float dot = vec3_dot(x, flat);
    float len = vec3_length(flat);
    if (len == 0.0f) len = u2f(0x38d1b717u);
    float yaw = u2f(0x3fc90fdbu) - asin_f(fpu_div(dot, len));
    vec3_set_length(unit, flat, 1.0f);
    if (vec3_dot(y, unit) < 0.0f) yaw = -yaw;
    out[0] = yaw;
    vec_rotate_axis(rot, x, z, yaw);
    dot = vec3_dot(rot, d);
    len = vec3_length(d);
    if (len == 0.0f) len = u2f(0x38d1b717u);
    const float p = u2f(0x3fc90fdbu) - asin_f(fpu_div(dot, len));
    vec3_set_length(unit, d, 1.0f);
    out[1] = vec3_dot(z, unit) < 0.0f ? p : -p;
    out[2] = vec3_length(d);
}
// orig: 0x001ebb30 (EE-address form)
void camera_angles(uint32_t out, const Vec4& a, const Vec4& b, const Vec4& x, const Vec4& y, const Vec4& z) {
    camera_angles_v(static_cast<float*>(ee_ram_ptr(out)), a, b, x, y, z);
}

// The transition's words (camera_blend's 0x60 bytes from 0x166f00, camera_orbit's 0x70 from 0x166f60) as the bodies
// below read and write them: at an EE address through the EE accessors (TransEe), or as host bytes where the cameras'
// storage keeps them (TransHost).
namespace {
// the quaternion of the view's rows into q, the rows by their host reference (mat_to_quat_at_v's body on them)
void quat_of_rows(Vec4& q) {
    Mat4& m = camera_view().rows.ref();
    Mat4 t;
    mat3_copy_affine(t, m);
    mat_to_quat(q, t);
    mat3_copy(m, t);
}
struct TransEe {
    uint32_t a;
    float f(uint32_t o) const { return lwc1(a + o); }
    void set_f(uint32_t o, float v) const { swc1(a + o, v); }
    int32_t i(uint32_t o) const { return lw(a + o); }
    int32_t& i_ref(uint32_t o) const { return ref32(a + o); }
    Vec4& v(uint32_t o) const { return V(a + o); }
    // the view's position from the vector at +o (lq_sq)
    void to_position(uint32_t o) const { camera_view().position.copy_from_ee(a + o); }
    // the quaternion of the view's rows into the vector at +o (their EE address handed on; where the cameras' storage keeps
    // the rows, their host reference)
    void quat_from_rows(uint32_t o) const {
        if (cameras_state_native()) quat_of_rows(V(a + o));
        else mat_to_quat_at(a + o, camera_view().rows.r0.ee_addr());
    }
};
struct TransHost {
    uint8_t* p;
    float f(uint32_t o) const {
        float v;
        std::memcpy(&v, p + o, 4);
        return v;
    }
    void set_f(uint32_t o, float v) const { std::memcpy(p + o, &v, 4); }
    int32_t i(uint32_t o) const {
        int32_t v;
        std::memcpy(&v, p + o, 4);
        return v;
    }
    int32_t& i_ref(uint32_t o) const { return *reinterpret_cast<int32_t*>(p + o); }
    Vec4& v(uint32_t o) const { return *reinterpret_cast<Vec4*>(p + o); }
    void to_position(uint32_t o) const { camera_view().position.set(v(o)); }
    void quat_from_rows(uint32_t o) const { quat_of_rows(v(o)); }
};
}  // namespace

// orig: 0x001ebd10 — the hero-relative angles of the transition end (0x166fb0) into 0x166f60.
void camera_trans_hero_angles() {
    Vec4 r0, r1, r2;
    hero_rows(r0, r1, r2);
    camera_view().v_166f80.ref() = r0;
    camera_view().v_166f90.ref() = r2;
    camera_angles_v(reinterpret_cast<float*>(camera_view().f_166f60.bytes(12)), camera_view().v_166fb0.ref(), hero_view().pos.ref(), r0, r1, r2);
    camera_view().v_166fa0.copy_from(camera_view().v_166fc0);
}

// orig: 0x001ebdf0 — the transition end from the blend start (moved with the hero for kind 2).
void camera_trans_end_from_start() {
    if (camera_view().transition_state != 0) return;
    camera_view().v_166fb0.copy_from(camera_view().v_166f40);
    if (camera_view().transition_kind == 2) vec3_add(camera_view().v_166fb0.ref(), hero_view().vec_140.ref(), camera_view().v_166fb0.ref());
    camera_view().v_166fc0.copy_from(camera_view().v_166f50);
}

// orig: 0x001ebe68 — the blend start from the transition end (state 1 / 2 restarts).
void camera_trans_start_from_end() {
    if (camera_view().transition_state == 0) return;
    camera_view().v_166f40.copy_from(camera_view().v_166fb0);
    camera_view().v_166f50.copy_from(camera_view().v_166fc0);
}

// orig: 0x001ebea0 — start a transition from camera `old` (mode 1: fresh, 2: interrupted).
void camera_trans_begin(uint32_t old) {
    if (camera_view().transition_mode == 1) {
        const int32_t kind = camera_view().transition_kind;
        if (kind == 0) {
            camera_view().v_166f40.copy_from_ee(camera_at(old).position.ee_addr());
            mat_to_quat_at_v(camera_view().v_166f50.ref(), old);
        } else if (kind == 2) {
            camera_view().v_166fb0.copy_from_ee(camera_at(old).position.ee_addr());
            mat_to_quat_at_v(camera_view().v_166fc0.ref(), old);
            camera_trans_hero_angles();
        } else {
            Vec4 r0, r1, r2;
            hero_rows(r0, r1, r2);
            camera_angles_v(reinterpret_cast<float*>(camera_view().f_166f60.bytes(12)), camera_at(old).position.ref(), camera_view().active_camera().position.ref(), r0, r1, r2);
            mat_to_quat_at_v(camera_view().v_166fa0.ref(), old);
            camera_view().v_166fc0.copy_from(camera_view().v_166fa0);
        }
    } else {
        const int32_t kind = camera_view().transition_kind;
        if (kind == 2) {
            camera_trans_end_from_start();
            camera_trans_hero_angles();
        } else if (kind == 1) {
            camera_trans_end_from_start();
            camera_view().v_166fa0.copy_from(camera_view().v_166fc0);
        } else if (kind == 0) {
            camera_trans_start_from_end();
        }
    }
    const uint32_t kind = camera_view().transition_kind;
    camera_view().transition_mode = 3;
    camera_view().transition_state = kind;
    if (kind == 0) {
        camera_view().f_166f0c = 0;
        camera_view().f_166f10 = camera_view().f_166f14;
        camera_view().v_166f30.copy_from(camera_view().v_166f40);
        camera_view().f_166f00 = 0;
        camera_view().f_166f04 = camera_view().f_166f08;
        camera_view().v_166f20.copy_from(camera_view().v_166f50);
        return;
    }
    const int32_t n = camera_view().f_166f74 + 1;
    camera_view().f_166f74 = static_cast<uint32_t>(n);
    const int32_t frames = frame_scale_i(n);
    camera_view().f_166f6c = static_cast<uint32_t>(frames);
    camera_view().f_166f70 = fpu_div(1.0f, int_to_float(frames));
}

namespace {
// camera_blend's body over the transition's words `t` (TransEe: at an EE address; TransHost: host bytes)
template <typename Win>
[[gnu::always_inline]] inline int32_t camera_blend_body(uint32_t cam, const Win& t) {
    if (t.f(0xc) == 1.0f && t.f(0) == 1.0f) return 1;
    const float k = cos_ease(0.0f, 1.0f, t.f(0xc));
    vec3_add(t.v(0x30), hero_view().vec_140.ref(), t.v(0x30));
    for (uint32_t o = 0; o < 0xc; o += 4) {
        const float a = t.f(0x30 + o);
        t.set_f(0x40 + o, a + (lwc1(cam + 0x30 + o) - a) * k);
    }
    if (lw(OV(0x0016c06c)) == 0) t.to_position(0x40);
    Vec4 q;
    Mat4 m;
    {
        Mat4 c;
        mat3_copy_affine(c, camera_at(cam).matrix.ref());
        mat_to_quat(q, c);
        mat3_copy(camera_at(cam).matrix.ref(), c);
    }
    quat_nlerp(t.v(0x50), t.v(0x20), q, cos_ease(0.0f, 1.0f, t.f(0)));
    quat_to_mat4(t.v(0x50), m);
    if (lw(OV(0x0016c06c)) == 0) mat3_copy(camera_view().rows.ref(), m);
    float c = t.f(0xc) + t.f(0x10) * lwc1(0x0015ed60);
    t.set_f(0xc, c);
    if (1.0f < c) t.set_f(0xc, 1.0f);
    c = t.f(0) + t.f(4) * lwc1(0x0015ed60);
    t.set_f(0, c);
    if (1.0f < c) t.set_f(0, 1.0f);
    return 0;
}
}  // namespace

// orig: 0x001ec0f8 — one frame of the position / rotation blend (kind 0): returns 1 once both
// parameters reached 1.
int32_t camera_blend(uint32_t cam, uint32_t t) { return camera_blend_body(cam, TransEe{t}); }
// orig: 0x001ec0f8 (view form: the window 0x166f00 through the view, where the cameras' storage keeps it)
int32_t camera_blend_view(uint32_t cam) {
    if (cameras_state_native()) return camera_blend_body(cam, TransHost{camera_view().f_166f00.bytes(0x60)});
    return camera_blend(cam, camera_view().f_166f00.ee_addr(0x60));
}

namespace {
// camera_orbit's body over the transition's words `t` (TransEe / TransHost)
template <typename Win>
[[gnu::always_inline]] inline int32_t camera_orbit_body(uint32_t cam, const Win& t) {
    const int32_t n = t.i(0xc);
    if (n <= 0) return 1;
    const float e = cos_ease(1.0f, static_cast<float>(t.i(0x14)), static_cast<float>(n) * t.f(0x10));
    const float k = fpu_div(1.0f, e);
    alignas(16) float ang[4];
    Vec4 centre, r0, r2, r1;
    if (camera_view().transition_state == 2) {
        centre = hero_view().pos.ref();
        r0 = t.v(0x20);
        r2 = t.v(0x30);
        vec3_cross_ba(r1, r0, r2);
        camera_angles_v(ang, camera_at(cam).position.ref(), centre, r0, r1, r2);
    } else {
        centre = camera_at(cam).position.ref();
        vec3_set_length(r0, V(hero_view().moby + 0xc0), 1.0f);
        vec3_set_length(r2, V(hero_view().moby + 0xe0), 1.0f);
        ang[0] = u2f(0x40490fdbu);
        ang[1] = 0.0f;
        ang[2] = 0.0f;
    }
    const float dyaw = angle_sub(ang[0], t.f(0));
    t.set_f(0, angle_add(t.f(0), dyaw * k));
    t.set_f(4, angle_add(t.f(4), angle_sub(ang[1], t.f(4)) * k));
    const float d = t.f(8);
    t.set_f(8, d + (ang[2] - d) * k);
    Vec4 off, side;
    vec3_set_length(off, r0, t.f(8));
    vec_rotate_axis(off, off, r2, t.f(0));
    vec3_cross_ba(side, off, r2);
    vec3_set_length(side, side, 1.0f);
    vec_rotate_axis(off, off, side, t.f(4));
    vec3_add(t.v(0x50), centre, off);
    if (lw(OV(0x0016c06c)) == 0) t.to_position(0x50);
    // the current rotation's rows; how far the new camera's x row is turned about row 2
    Mat4 m;
    quat_to_mat3(t.v(0x40), m);
    Vec4 proj, rest;
    vec3_scale(proj, m.r[2], vec3_dot(m.r[2], camera_at(cam).rows[0].ref()));
    vec3_sub(rest, camera_at(cam).rows[0].ref(), proj);
    const float dt = vec3_dot(m.r[0], rest);
    float yaw = u2f(0x3fc90fdbu) - asin_f(fpu_div(dt, vec3_length(rest)));
    const float sgn = (0.0f <= vec3_dot(rest, m.r[1])) ? 1.0f : -1.0f;
    yaw = yaw * sgn;
    float step;
    const bool far = u2f(0x3fc90fdbu) < abs_f(dyaw);
    if (far && ((0.0f <= dyaw && sgn < 0.0f) || (dyaw < 0.0f && 0.0f <= sgn))) {
        if (yaw < 0.0f) yaw = yaw + u2f(0x40c90fdbu);
        else yaw = yaw - u2f(0x40c90fdbu);
    }
    step = yaw * k;
    Vec4 x, y, q, xr;
    if (abs_f(step) < u2f(0x3727c5acu)) {
        x = m.r[0];
        y = m.r[1];
    } else {
        quat_axis_angle(q, m.r[2], step);
        quat_rotate(x, m.r[0], q);
        quat_rotate(y, m.r[1], q);
    }
    if (abs_f(yaw) < u2f(0x3727c5acu)) {
        xr = m.r[0];
    } else {
        Vec4 q2;
        quat_axis_angle(q2, m.r[2], yaw);
        quat_rotate(xr, m.r[0], q2);
    }
    float tilt = u2f(0x3fc90fdbu) - asin_f(vec3_dot(xr, camera_at(cam).rows[0].ref()));
    tilt = (0.0f <= vec3_dot(xr, camera_at(cam).rows[2].ref())) ? tilt * 1.0f : tilt * -1.0f;
    vec_rotate_axis(x, x, y, tilt * k);
    vec3_set_length(camera_view().rows.r0.ref(), x, 1.0f);
    vec3_cross_ba(camera_view().rows.r1.ref(), camera_view().rows.r0.ref(), hero_view().up.ref());
    vec3_set_length(camera_view().rows.r1.ref(), camera_view().rows.r1.ref(), -1.0f);
    vec3_cross_ba(camera_view().rows.r2.ref(), camera_view().rows.r1.ref(), camera_view().rows.r0.ref());
    t.quat_from_rows(0x60);
    t.quat_from_rows(0x40);
    timer_tick_i32(t.i_ref(0xc));
    return 0;
}
}  // namespace

// orig: 0x001ec2d8 — one frame of the orbiting transition (kinds 1 / 2): yaw, pitch and
// distance around the target ease toward the new camera's, the view rows turn with them.
// Returns 1 when the frame count +0xc ran out.
int32_t camera_orbit(uint32_t cam, uint32_t t) { return camera_orbit_body(cam, TransEe{t}); }
// orig: 0x001ec2d8 (view form: the window 0x166f60 through the view, where the cameras' storage keeps it)
int32_t camera_orbit_view(uint32_t cam) {
    if (cameras_state_native()) return camera_orbit_body(cam, TransHost{camera_view().f_166f60.bytes(0x70)});
    return camera_orbit(cam, camera_view().f_166f60.ee_addr(0x70));
}

// orig: 0x001ec8b0 — run the transition (blend or orbit); when it ends the view takes the
// camera's rows and position and the transition mode returns to 0.
void camera_trans_step(uint32_t cam) {
    const int32_t done = camera_view().transition_state == 0 ? camera_blend_view(cam) : camera_orbit_view(cam);
    if (done == 0) return;
    if (lw(OV(0x0016c06c)) == 0) {
        camera_view().rows.r0.copy_from_ee(cam);
        camera_view().rows.r1.copy_from_ee(camera_at(cam).rows[1].ee_addr());
        camera_view().rows.r2.copy_from_ee(camera_at(cam).rows[2].ee_addr());
        camera_view().position.copy_from_ee(camera_at(cam).position.ee_addr());
    }
    camera_view().transition_state = 0;
    camera_view().transition_mode = 0;
}

// orig: 0x001ec960 — one camera shake (amplitude +0, offset +4, frames left +8, of +0xc):
// a decaying cosine along the view's z row (axis 0) or x row (axis 1) added to 0x166dc0.
void camera_shake(uint32_t s, int32_t axis) { camera_shake_at(static_cast<uint8_t*>(ee_ram_ptr(s)), axis); }
// orig: (host) camera_shake on the 16 bytes at `s` in place: the view's shakes (cameras.h's shake, f_166df0) wherever they live
void camera_shake_at(uint8_t* s, int32_t axis) {
    const auto rd = [s](uint32_t o) { int32_t v; std::memcpy(&v, s + o, 4); return v; };
    const auto wr = [s](uint32_t o, int32_t v) { std::memcpy(s + o, &v, 4); };
    const uint32_t cam = camera_view().active;
    if (cam != 0 && camera_at(cam).type == 6) {
        wr(0xc, 0);
        wr(8, 0);
        return;
    }
    const int32_t left = rd(8);
    if (left == 0) {
        wr(0xc, 0);
        return;
    }
    if (rd(0xc) < left) wr(0xc, left);
    timer_tick_i32(*reinterpret_cast<int32_t*>(s + 8));
    float f = int_to_float(rd(8));
    f = fpu_div(f, int_to_float(rd(0xc)));
    const float a = int_to_float(rd(8));
    const float c = cos_vu(angle_wrap(a + a));
    const float off = ((std::bit_cast<float>(rd(0)) * c) * f) * f;
    wr(4, std::bit_cast<int32_t>(off));
    Vec4 v;
    vec3_set_length(v, axis == 0 ? camera_view().rows.r2.ref() : camera_view().rows.r0.ref(), off);
    vec3_add(camera_view().position.ref(), camera_view().position.ref(), v);
}

// orig: 0x001eca70 — the targets the camera types follow: the smoothed hero facing 0x166e30,
// the hero offset 0x166e80 (length 0x166eb0, along the facing 0x166eb8 / 0x166ea0, across
// 0x166e90 / 0x166eb4), the smoothed hero position 0x166e10, the last five ground heights
// 0x166ebc.., and the platform the hero stands on 0x166ee4 (its height change 0x166eec).
void camera_track() {
    alignas(16) Vec4 dir;
    vec3_set_length(dir, hero_view().up.ref(), -1.0f);
    camera_view().v_166e50.copy_from(camera_view().facing);
    camera_view().facing.ref() = dir;
    if (vec3_dot(camera_view().axis.ref(), dir) < u2f(0xbf7ae148u)) {
        dir.x = dir.x + u2f(0x3e4ccccdu);
        dir.y = dir.y + u2f(0x3e4ccccdu);
        dir.z = dir.z + u2f(0x3e4ccccdu);
    }
    const float k = u2f(0x3c75c28fu), d = u2f(0x3e4ccccdu);
    camera_view().axis.x = camera_spring_cell(camera_view().axis.x, dir.x, k, d, 0.0f, camera_view().v_166e60.x.cell());
    camera_view().axis.y = camera_spring_cell(camera_view().axis.y, dir.y, k, d, 0.0f, camera_view().v_166e60.y.cell());
    camera_view().axis.z = camera_spring_cell(camera_view().axis.z, dir.z, k, d, 0.0f, camera_view().v_166e60.z.cell());
    vec3_set_length(camera_view().axis.ref(), camera_view().axis.ref(), 1.0f);
    vec3_sub(camera_view().v_166e80.ref(), hero_view().pos.ref(), camera_view().v_166e70.ref());
    camera_view().f_166eb0 = vec3_length(camera_view().v_166e80.ref());
    const float along = vec3_dot(camera_view().v_166e80.ref(), dir);
    camera_view().f_166eb8 = along;
    Vec4 a;
    vec3_set_length(a, dir, along);
    camera_view().v_166ea0.ref() = a;
    vec3_sub(camera_view().v_166e90.ref(), camera_view().v_166e80.ref(), a);
    const float across = vec3_length(camera_view().v_166e90.ref());
    camera_view().f_166eb4 = across;
    vec3_scale(camera_view().v_166e90.ref(), camera_view().v_166e90.ref(), fpu_div(1.0f, across));
    camera_view().v_166e70.set(hero_view().pos.value());
    if (hero_view().word_2284 == 0x50 && hero_view().state != 0x11) {
        camera_view().hero_smoothed.x = hero_view().pos.x;
        camera_view().hero_smoothed.y = hero_view().pos.y;
    } else {
        const float x = hero_view().pos.x, y = hero_view().pos.y;
        camera_view().hero_smoothed.x = x;
        camera_view().hero_smoothed.y = y;
        camera_view().hero_smoothed.z = camera_spring_cell(camera_view().hero_smoothed.z, hero_view().pos.z, u2f(0x3bf5c28fu), u2f(0x3e333333u), 0.0f, camera_view().f_166e20.cell());
        camera_view().hero_smoothed.w = hero_view().pos.z;
    }
    for (uint32_t i = 0; i < 4; ++i) camera_view().hero_headings[i].set_as<uint32_t>(camera_view().hero_headings[i + 1].as<uint32_t>());
    camera_view().hero_headings[4] = hero_view().rot.z;
    const uint32_t plat = hero_view().word_2fc.as<uint32_t>();
    if (plat == 0 || lh(plat + 0xa6) == 0x4ba || lh(plat + 0xa6) == 0x336) {
        camera_view().f_166eec = 0;
        camera_view().hero_platform = 0;
        camera_view().f_166ee8 = hero_view().pos.z;
    } else if (plat != camera_view().hero_platform) {
        camera_view().hero_platform = plat;
        camera_view().f_166eec = 0;
        camera_view().f_166ee8 = lwc1(plat + 0x18);
    } else {
        const float dz = lwc1(plat + 0x18) - camera_view().f_166ee8;
        camera_view().f_166eec.set_as<float>(dz);
        if (abs_f(dz) < u2f(0x3a83126fu)) camera_view().f_166eec = 0;
        camera_view().f_166ee8 = lwc1(camera_view().hero_platform + 0x18);
    }
}

// orig: 0x001ecdf0 — is the camera close above the ground under it? Up to six segment tests
// from 0.75 above to 0.75 below the view position; 0x167014 = 1 when the hit ground is
// within 0.04 under the camera.
void camera_ground_check() {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type == 6 || lw(OV(0x0015f5c4)) != 0) {
        camera_view().underwater = 0;
        return;
    }
    alignas(16) Vec4 a = camera_view().position.ref(), b = camera_view().position.ref();
    a.z = a.z + 0.75f;
    b.z = b.z - 0.75f;
    for (int32_t i = 0; i < 6; ++i) {
        if (segment_collide_v(a, b, 0x12, 0, nullptr) == 0) return;
        if (sub_001f35d8() == 0) {
            const float h = surface_height_at(coll_hit_point(), nullptr);
            camera_view().underwater = camera_view().position.z < h + u2f(0x3d23d70au) ? 1u : 0u;
            return;
        }
        a = coll_hit_point();
        a.z = a.z - u2f(0x3c23d70au);
    }
}

// orig: 0x001ecf40 — the collision masks the camera uses this frame (0x15ef5c / 0x15ef60,
// 0x15ef58) by the hero's state and what the hero carries.
void camera_masks() {
    sw(OV(0x0015ef5c), 0x14);
    if (static_cast<uint32_t>(hero_view().substate - 0x11) < 2u || hero_view().state == 0x73) sw(OV(0x0015ef5c), 0x34);
    if (hero_view().substate != 0x11 && hero_view().water_z < camera_view().position.z) sw(OV(0x0015ef5c), 0x14);
    const uint32_t m = lwu(OV(0x0015ef5c));
    sw(OV(0x0015ef60), m);
    sw(OV(0x0015ef5c), m | 0x80);
    sw(OV(0x0015ef58), 0xb4);
    uint32_t v, w;
    if (hero_view().byte_12e5 != 0) { v = 0x100; w = 0x1b4; }
    else if (hero_view().quicksand != 0) { v = 0xb00; w = 0xbb4; }
    else if (hero_view().lava != 0) { v = 0x300; w = 0x3b4; }
    else if (hero_view().byte_12ec != 0) { v = 0xd00; w = 0xdb4; }
    else {
        if (hero_view().byte_12e4 != 0) {
            camera_view().f_166ed0 = 0;
            sw(OV(0x0015ef58), 0xb4);
        } else {
            sw(OV(0x0015ef58), camera_view().f_166ed0 | 0xb4);
        }
        return;
    }
    camera_view().f_166ed0 = v;
    sw(OV(0x0015ef58), w);
}

// orig: 0x001ed060 — count down the timer 0x15f3fc by the step 0x166ed8 (both cleared at 0).
void camera_timer_tick() {
    const float step = camera_view().f_166ed8;
    if (step == 0.0f) return;
    const float t = lwc1(OV(0x0015f3fc)) - step;
    swc1(OV(0x0015f3fc), t);
    if (t <= 0.0f) {
        camera_view().f_166ed8 = 0.0f;
        swc1(OV(0x0015f3fc), 0.0f);
    }
}

// orig: 0x001ed0a8 — the camera update of a gameplay frame: targets, the camera choice and
// its type update, the transition, the view rows and angles, the shakes, the ground check
// and the fog region.
void camera_update() {
    const FrameStageScope stage_scope(FrameStage::Camera);  // (host: the testing hook, frame_stages.h; nothing unless set)
    if (lw(OV(0x0015f5c4)) == 5) {
        if (lw(OV(0x001ca500)) != 0) return;
        camera_view().transition_mode = 0;
        camera_view().transition_state = 0;
    }
    camera_view().frames = camera_view().frames.as<uint32_t>() + 1;
    camera_timer_tick();
    camera_masks();
    camera_track();
    camera_select();
    const uint32_t cam = camera_view().active;
    if (static_cast<uint32_t>(camera_view().transition_mode.as<uint16_t>() - 1) < 2u) camera_trans_begin(camera_view().previous);
    bool view = true;
    if (camera_view().transition_mode == 3) {
        camera_trans_step(cam);
    } else if (lw(OV(0x0016c06c)) != 0) {
        view = false;
    } else {
        camera_view().position.copy_from_ee(camera_at(cam).position.ee_addr());
        camera_view().rows.r0.copy_from_ee(cam);
        camera_view().rows.r1.copy_from_ee(camera_at(cam).rows[1].ee_addr());
        camera_view().rows.r2.copy_from_ee(camera_at(cam).rows[2].ee_addr());
    }
    if (view && lw(OV(0x0016c06c)) == 0) {
        Mat4 m;
        mat3_copy_affine(m, camera_view().rows.ref());
        mat_to_euler_r(m, camera_view().angles.ref());
    }
    camera_shake_at(camera_view().shake.x.bytes(16), 0);
    camera_shake_at(camera_view().f_166df0.bytes(16), 1);
    camera_ground_check();
    camera_fog_v(camera_view().position.value());
    if (lbu(0x0015edb4) != 0) vec3_cross_ba(camera_view().rows.r1.ref(), camera_view().rows.r2.ref(), camera_view().rows.r0.ref());
}

// orig: 0x001ed230 — the row of the type table 0x1ea880 with id `type` (the end row if none).
int32_t camera_type_row(int32_t type) {
    // (the game memory's table: the overlay's, or a session's copy)
    auto memory = [type] {
        int32_t i = 0;
        int32_t v = lw(types_base());
        if (v == -1 || v == type) return i;
        uint32_t p = types_base() + 0x14;
        do {
            v = lw(p);
            ++i;
            if (v == -1) return i;
            p += 0x14;
        } while (v != type);
        return i;
    };
    // the overlay's table from the level cache (cached_tables.h); else the game's memory
    if (g_camera_types_table != 0) {
        tables::note_memory_read(tables::Reader::CameraTypeRow, tables::Why::SessionCopy);
    } else if (int32_t k = 0; tables::camera_type_index(type, k, tables::Reader::CameraTypeRow)) {
        if (tables::check_on()) tables::compare(tables::Reader::CameraTypeRow, "camera type's row", static_cast<uint32_t>(type), static_cast<uint32_t>(k), static_cast<uint32_t>(memory()));
        return k;
    }
    return memory();
}

// orig: 0x001ed280 — make the camera of type 0 the active one, with the view on it.
void camera_select_first() {
    const uint32_t old = camera_view().active;
    if (old != 0) {
        camera_at(old).active = 0;
        camera_view().active_camera().switch_state = 0;
        camera_view().active_camera().request = 0;
    }
    const uint32_t cam = moby_table_find_by_uid(0);
    camera_view().active = cam;
    sh(cam + 0x8e, 1);
    camera_view().active_camera().work = camera_view().work.ee_addr();
    camera_view().transition_mode = 0;
    camera_track();
    camera_type_init(camera_view().active);
    sub_001eb128();
    const uint32_t c = camera_view().active;
    camera_view().position.copy_from_ee(camera_at(c).position.ee_addr());
    camera_at(c).drawn_position[0] = camera_view().position.x;
    camera_at(c).drawn_position[1] = camera_view().position.y;
    camera_at(c).drawn_position[2] = camera_view().position.z;
    camera_view().hero_smoothed.x = hero_view().pos.x;
    camera_view().hero_smoothed.z = hero_view().pos.z;
    camera_view().hero_smoothed.y = hero_view().pos.y;
}

// orig: 0x001ed358 — the camera system at a level start: the targets on the hero, one camera
// per level camera entry (0x15ef50, count 0x15ef54), then the type-0 camera.
void camera_init() {
    camera_view().frames = 0;
    swc1(OV(0x0015ef40), 0.75f);
    camera_view().underwater = 0;
    sw(OV(0x0015ef4c), 0);
    for (uint32_t i = 0; i < 48; ++i) {
        camera_view().cameras[i].active = 0;
        camera_view().live[i] = 0;
    }
    camera_view().previous = 0;
    camera_view().transition_mode = 0;
    vec3_set_length(camera_view().axis.ref(), V(hero_view().moby + 0xe0), 1.0f);
    camera_view().facing.copy_from(camera_view().axis);
    camera_view().v_166e50.copy_from(camera_view().axis);
    vec_clear(camera_view().v_166e60.ref());
    camera_view().v_166e70.set(hero_view().pos.value());
    const float z = hero_view().pos.z, g = hero_view().rot.z;
    camera_view().f_166ee8 = z;
    camera_view().hero_headings[0] = g;
    camera_view().f_166ed4 = 0;
    camera_view().f_166edc = 0;
    camera_view().f_166ed0 = 0;
    camera_view().f_166ed8.set_as<uint32_t>(0);
    camera_view().f_166ee0 = 0;
    camera_view().hero_headings[4] = g;
    camera_view().hero_headings[3] = g;
    camera_view().hero_headings[2] = g;
    camera_view().hero_headings[1] = g;
    camera_view().hero_platform = 0;
    camera_view().f_166eec = 0;
    for (int32_t i = 0; i < lvd::camera_count(); ++i) {
        const uint32_t cam = camera_view().cameras[i].ee_addr();
        const uint32_t e = lvd::camera(i);
        const uint32_t data = lvd::camera_data_of(e);
        camera_at(cam).level_index = static_cast<uint32_t>(i);
        sw(data + 4, cam);
        camera_at(cam).active = 0;
        camera_at(cam).f_89 = 0;
        camera_at(cam).f_8a = 0;
        camera_at(cam).f_82 = 0xffff;
        camera_at(cam).f_80 = 0xffff;
        camera_at(cam).switch_state = 0;
        camera_at(cam).request = 0;
        camera_at(cam).blend_speed = -1.0f;
        camera_at(cam).priority = lbu(data + 0x1c);
        camera_at(cam).trigger = lbu(data + 0x1f);
        const uint16_t type = lvd::camera_u16(e + 0xc);
        camera_view().live[i] = 1;
        camera_at(cam).type = type;
        camera_at(cam).type_row = static_cast<uint32_t>(camera_type_row(static_cast<int16_t>(type)));
    }
    camera_select_first();
    cam_trace_list();
    camera_view().transition_mode = 0;
    camera_view().rows.r3.x.set_as<uint32_t>(0);
    camera_view().follow_hook = 0;
    camera_view().rows.r3.w.set_as<uint32_t>(0);
    camera_view().rows.r3.y.set_as<uint32_t>(0);
}

// orig: 0x001ee6b8 — the fog of the fog region around pos (0x17eec0, 0x80 each; flag 2): the
// colour 0x15f444.. and the near / far values 0x15f448.. blended by the region's weight.
void camera_fog(uint32_t pos) { camera_fog_v(V(pos)); }
// orig: (host) camera_fog of the position `pos` (the view's, read at once)
void camera_fog_v(const Vec4& pos) {
    float t;
    int32_t idx;
    if (sub_00256de0_v(pos, &t, &idx) == 0) return;
    const uint32_t r = OV(0x0017eec0) + static_cast<uint32_t>(idx) * 0x80;
    if ((lw(r + 0x50) & 2) == 0) return;
    const int32_t a = float_to_int(t * 255.0f);
    const int32_t b = 0xff - a;
    const float inv = 1.0f - t;
    const int32_t c1 = lw(r + 0x58), c0 = lw(r + 0x54);
    const float f2 = (lwc1(r + 0x78) * t + lwc1(r + 0x68) * inv) * 255.0f;
    const float f5 = (lwc1(r + 0x70) * t + lwc1(r + 0x60) * inv) * 255.0f;
    const float f6 = (lwc1(r + 0x6c) * t + lwc1(r + 0x5c) * inv) * 1024.0f;
    const float f3 = (lwc1(r + 0x74) * t + lwc1(r + 0x64) * inv) * 1024.0f;
    sb(OV(0x0015f446), static_cast<uint32_t>((((c1 >> 16) & 0xff) * a + ((c0 >> 16) & 0xff) * b) >> 8));
    sb(OV(0x0015f444), static_cast<uint32_t>(((c1 & 0xff) * a + (c0 & 0xff) * b) >> 8));
    sb(OV(0x0015f445), static_cast<uint32_t>((((c1 >> 8) & 0xff) * a + ((c0 >> 8) & 0xff) * b) >> 8));
    swc1(OV(0x0015f448), f6);
    swc1(OV(0x0015f44c), f3);
    swc1(OV(0x0015f450), 255.0f - f5);
    swc1(OV(0x0015f454), 255.0f - f2);
}

}  // namespace rac1
