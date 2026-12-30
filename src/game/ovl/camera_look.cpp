// Ported overlay code: camera type 1 (id 4), the first-person look. It takes over while the
// hero is in state 4 (or 0x51) for a few frames, from the follow camera or types 0xa / 0xe / 2,
// outside the volumes that forbid it: the view sits at the hero's head (higher on the ladder
// and the swingshot, by the hero's mode +0x20a4) and the sticks (or the pad's buttons) turn it
// with springs: yaw about the hero's up axis, pitch (inverted unless the option 0x15eddc) held
// within 84 degrees, leaning forward when looking down past 64 degrees. On the way out the
// follow camera is turned back toward the hero's facing.
#include <game/hero/hero.h>
#include <game/math/vecmath.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/ovl.h>
#include <game/level/level_data.h>
#include <game/level/level_read.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/player_parts.h>
#include <game/port_stubs.h>
#include <game/camera/cameras.h>

namespace rac1 {

namespace {
constexpr uint32_t PAD = 0x0013c940;
// orig: (helper) the hero's up row *(0x1413d0) + 0xe0, unit length
Vec4 hero_up() {
    Vec4 up;
    vec3_set_length(up, V(hero_view().moby + 0xe0), 1.0f);
    return up;
}
// orig: (helper) repeated in 0x002e9cc0, 0x002e9dd0 — the head height by the hero's mode +0x20a4
float head_height(float walk) {
    const uint32_t mode = hero_view().form;
    if (mode == 2) return 9.5f;
    if (mode == 1) return walk;
    return 1.6f;
}
// orig: (helper) repeated in 0x002ea488, 0x002ea810 — whether `row` has turned 80 degrees or
// more from the hero's facing, both projected off the axis 0x166e40 (-1: a projection is 0).
int32_t turned_from_hero(uint32_t row) {
    const uint32_t h = hero_view().moby + 0xc0;
    Vec4 t, a, b;
    vec3_scale(t, camera_view().facing.ref(), vec3_dot(camera_view().facing.ref(), V(row)));
    vec3_sub(a, V(row), t);
    vec3_scale(t, camera_view().facing.ref(), vec3_dot(camera_view().facing.ref(), V(h)));
    vec3_sub(b, V(h), t);
    float n = vec3_length(b);
    if (n == 0.0f) return -1;
    n = n * vec3_length(a);
    if (n == 0.0f) return -1;
    const float ang = u2f(0x3fc90fdbu) - asin_f(fpu_div(vec3_dot(b, a), n));
    return u2f(0x3fb2b8c2u) <= ang ? 1 : 0;
}
// orig: (helper) repeated in 0x002ea488 — the follow camera turned toward the hero's facing
void turn_to_facing(float speed) {
    const uint32_t dir = ee_stack_alloc(0x10);
    swc1(dir, cos_vu(hero_view().rot.z));
    swc1(dir + 4, sin_vu(hero_view().rot.z));
    sw(dir + 8, 0);
    cam0_turn_dir(dir, speed, lwc1(dir + 8));
    ee_stack_free(0x10);
}
// orig: (helper) repeated in 0x002ea488 — the camera types the look takes over from
bool look_from(int32_t type) { return type == 0 || type == 10 || type == 0xe || type == 2; }
// orig: (helper) repeated in 0x002e9f38 — the stick (+a / +b, or the pad's buttons by bit) as -1 .. 1
float stick(uint32_t a, uint32_t b, uint32_t plus, uint32_t minus) {
    player_parts_need(kPartPad);
    float f = -lwc1(PAD + a);
    if (f == 0.0f) f = -lwc1(PAD + b);
    if (f == 0.0f) f = int_to_float(static_cast<int32_t>((lw(PAD + 0x1a0) >> plus) & 1));
    if (f == 0.0f) f = -int_to_float(static_cast<int32_t>((lw(PAD + 0x1a0) >> minus) & 1));
    return f;
}
}  // namespace

// The view at the hero's head (the hero's position, the up axis times the head height, plus
// the offset +0x140).
// orig: 0x002e9cc0
void cam_look_follow(uint32_t cam) {
    const Vec4 up = hero_up();
    const float k = head_height(lbu(0x0015edb3) != 0 ? u2f(0x3f99999au) : u2f(0x3f666666u));
    Vec4 off;
    vec3_scale(off, up, k);
    vec3_add(camera_at(cam).position.ref(), hero_view().pos.ref(), off);
    vec3_add(camera_at(cam).position.ref(), hero_view().vec_140.ref(), camera_at(cam).position.ref());
}

// The view put at the hero's head, upright, facing across the previous camera's right row.
// orig: 0x002e9dd0
void cam_look_place(uint32_t cam) {
    const Vec4 up = hero_up();
    Vec4 off;
    vec3_scale(off, up, head_height(u2f(0x3f666666u)));
    vec3_add(camera_at(cam).position.ref(), hero_view().pos.ref(), off);
    camera_at(cam).rows[2].ref() = up;
    vec3_cross_ba(camera_at(cam).rows[1].ref(), camera_view().previous_camera().rows[0].ref(), up);
    vec3_set_length(camera_at(cam).rows[1].ref(), camera_at(cam).rows[1].ref(), 1.0f);
    vec3_cross_ba(camera_at(cam).rows[0].ref(), up, camera_at(cam).rows[1].ref());
    camera_at(cam).v_40.ref() = camera_at(cam).rows[0].ref();
}

// The look's springs cleared (+0x70: yaw, pitch, lean and their speeds) and the view placed.
// orig: 0x002e9ef0
void cam_look_reset(uint32_t cam) {
    const uint32_t w = camera_at(cam).work;
    for (uint32_t o = 0; o < 0x1c; o += 4) sw(w + o, 0);
    cam_look_place(cam);
    camera_at(cam).request = 0;
}

// orig: 0x002e9f38
void cam_look_update(uint32_t cam) {
    const uint32_t w = camera_at(cam).work;
    cam_look_follow(cam);
    const Vec4 up = hero_up();
    if (camera_view().transition_mode == 0 && hero_view().byte_20a5 == 0) hero_view().byte_20a5 = 1;
    const float lo = lwc1(OV(0x00166c00u - 0x4e40)), hi = lwc1(OV(0x00166c00u - 0x4e3c));
    // the yaw: about the hero's up axis
    float s = stick(0x108, 0x100, 15, 13);
    float gain = abs_f(camera_look_work_at(w).yaw);
    gain = lo + (hi - lo) * gain;
    const float yaw = camera_spring(camera_look_work_at(w).yaw, s, lwc1(OV(0x00166c00u - 0x4e38)), lwc1(OV(0x00166c00u - 0x4e34)), lwc1(OV(0x00166c00u - 0x4e30)), camera_look_work_at(w).yaw_speed.ee_addr());
    camera_look_work_at(w).yaw = yaw;
    if (yaw != 0.0f) vec_rotate_axis(camera_at(cam).rows[0].ref(), camera_at(cam).rows[0].ref(), up, gain * yaw);
    if (hero_view().vec_140.w != 0.0f && hero_view().half_308 == 0) vec_rotate_axis(camera_at(cam).rows[0].ref(), camera_at(cam).rows[0].ref(), up, hero_view().vec_140.w);
    // the pitch
    s = stick(0x10c, 0x104, 12, 14);
    if (camera_view().transition_mode != 0 && hero_view().prev_state == 2) s = 0.0f;
    if (lw(0x0015eddc) == 0) s = -s;
    gain = abs_f(camera_look_work_at(w).pitch);
    gain = lo + (hi - lo) * gain;
    const float pitch = camera_spring(camera_look_work_at(w).pitch, s, lwc1(OV(0x00166c00u - 0x4e38)), lwc1(OV(0x00166c00u - 0x4e34)), lwc1(OV(0x00166c00u - 0x4e30)), camera_look_work_at(w).pitch_speed.ee_addr());
    camera_look_work_at(w).pitch = pitch;
    if (pitch != 0.0f) {
        Vec4 side;
        vec3_cross_ba(side, camera_at(cam).rows[0].ref(), up);
        const float limit = u2f(0x3f8efa35u);
        float turn = gain * camera_look_work_at(w).pitch;
        float to = abs_f(angle_add(camera_look_work_at(w).tilt, turn));
        if (limit < to && abs_f(camera_look_work_at(w).tilt) < to) turn = turn + (0.0f - turn) * fpu_div(angle_sub(to, limit), u2f(0x3eb2b8c4u));
        // the lean forward when looking down past 64 degrees
        const bool lean = u2f(0x3f8ec104u) <= to && 0.0f < camera_look_work_at(w).tilt;
        camera_look_work_at(w).lean = camera_spring(camera_look_work_at(w).lean, lean ? 0.5f : 0.0f, u2f(0x3ba3d70au), u2f(0x3e4ccccdu), 0.0f, camera_look_work_at(w).lean_speed.ee_addr());
        Vec4 t = {camera_at(cam).rows[0].x, camera_at(cam).rows[0].y, 0.0f, 0.0f};
        vec3_set_length(t, t, camera_look_work_at(w).lean);
        vec3_add(camera_at(cam).position.ref(), camera_at(cam).position.ref(), t);
        if (sphere_collide_v(camera_at(cam).position.ref(), u2f(0x3e99999au), 0x12, hero_view().moby) != 0)
            camera_look_work_at(w).lean = camera_spring(camera_look_work_at(w).lean, 0.0f, u2f(0x3ba3d70au), u2f(0x3e4ccccdu), 0.0f, camera_look_work_at(w).lean_speed.ee_addr());
        const float next = angle_add(camera_look_work_at(w).tilt, turn);
        if (u2f(0x3fbba866u) < abs_f(next)) turn = angle_sub(0.0f < next ? u2f(0x3fbba866u) : u2f(0xbfbba866u), camera_look_work_at(w).tilt);
        vec_rotate_axis(camera_at(cam).rows[0].ref(), camera_at(cam).rows[0].ref(), side, turn);
        camera_look_work_at(w).tilt = angle_add(camera_look_work_at(w).tilt, turn);
    }
    vec3_set_length(camera_at(cam).rows[0].ref(), camera_at(cam).rows[0].ref(), 1.0f);
    vec3_cross_ba(camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref(), up);
    vec3_set_length(camera_at(cam).rows[1].ref(), camera_at(cam).rows[1].ref(), 1.0f);
    vec3_cross_ba(camera_at(cam).rows[2].ref(), camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref());
}

// Takes over (1) once the hero has been in state 4 / 0x51 for 7 frames (the follow camera set
// to priority 5 first), unless a volume at the hero forbids it (flag 1). Out of those states
// it turns the follow camera back toward the hero's facing for 30 frames, or switches to the
// first camera at once when the view was turned 80 degrees or more away.
// orig: 0x002ea488
int32_t cam_look_accept(uint32_t cam, uint32_t other) {
    const uint32_t d = lvd::camera_data_of(lvd::camera(camera_at(cam).level_index));
    const int32_t st = hero_view().word_2284;
    if (st == camera_at(cam).type || st == 0x51) {
        const uint32_t act = camera_view().active;
        if (!look_from(lh(other + 0x86)) || !look_from(camera_at(act).type)) {
            sh(d + 0x20, 0);
            sh(d + 0x22, 0);
        } else {
            const Vec4 at = hero_view().pos.ref();
            const uint32_t vol = cam_volume_find(at, 0.25f);
            if (vol != 0 && (lw(vol + 0x18) & 1) != 0) return 0;
            const uint32_t n = lhu(d + 0x20) + 1;
            sw(d + 0x24, 0);
            sh(d + 0x22, 1);
            sh(d + 0x20, n);
            if (!(static_cast<int16_t>(n) < frame_scale_i(7))) {
                if (camera_at(act).type == 0) camera_at(cam).priority = 5;
                return 1;
            }
            turn_to_facing(u2f(0x3d8efa35u));
        }
    } else {
        const int32_t was = lh(d + 0x22);
        sh(d + 0x20, 0);
        if (was != 0) {
            sh(d + 0x22, 0);
            if (turned_from_hero(camera_view().active) == 1) {
                camera_select_first();
                return 0;
            }
            sw(d + 0x24, static_cast<uint32_t>(frame_scale_i(0x1e)));
        }
    }
    if (lw(d + 0x24) != 0) {
        timer_tick_i32(*static_cast<int32_t*>(ee_ram_ptr(d + 0x24)));
        turn_to_facing(u2f(0x3e0efa35u));
    }
    return 0;
}

// orig: 0x002ea7a0
void cam_look_init(uint32_t cam) {
    camera_view().transition_mode = camera_view().transition_mode != 0 ? 2 : 1;
    camera_view().transition_kind = 0;
    camera_view().f_166f08 = u2f(0x3d4ccccdu);
    camera_view().f_166f14 = u2f(0x3d4ccccdu);
    cam_look_reset(cam);
    if (camera_view().f_166ed4.as<uint32_t>() != 0) moby_sound_start(0, 0, camera_view().f_166ed4.as<uint32_t>());
}

// Leaving the look (unless the hero is still in state 4 / 0x51): blend back (+0x7e = 2), or
// cut (4) when the view was turned 80 degrees or more from the hero's facing.
// orig: 0x002ea810
void cam_look_exit(uint32_t cam) {
    const int32_t st = hero_view().word_2284;
    if (st == 0x51 || st == 4) return;
    if (camera_view().transition_mode != 0 && turned_from_hero(cam) == 1) {
        camera_view().transition_mode = 0;
        camera_at(cam).request = 4;
        return;
    }
    camera_view().transition_kind = 0;
    camera_at(cam).request = 2;
    camera_view().f_166f08 = u2f(0x3c9374bcu);
    camera_view().f_166f14 = u2f(0x3c9374bcu);
}

}  // namespace rac1
