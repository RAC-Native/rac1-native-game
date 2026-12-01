// Ported overlay code: camera types 2 / 3 / 4 of the type table 0x1ea880 (ids 5 / 6 / 7), their
// init / update / exit functions and the helpers under them (the cosine eases 0x257ef0..0x258050,
// the polar point 0x1ed580, the collision sweep of the view 0x1ed6a8).
//
// Type 2 (id 5), the scripted camera: the mode +0x88 (set by 0x2eaaa0 and its siblings, not
// ported here) picks the motion: 1 snaps to the target position w+0x80 / angles w+0x90, 2
// cosine-eases there over the timer w+0xe0 (length w+0xe4), 3 swings round the hero (yaw /
// pitch / distance w+0xfc.. eased toward those of the target, the centre w+0x110 toward the
// hero), anything else follows the target with springs (position w+0x00.., angles w+0x30..).
// Type 3 (id 6), the orbit: yaw / pitch / distance / two offsets at cam+0x50.. sprung toward
// w+0x14.. about the centre w+0xb0 (sprung toward w+0x80 unless w+0x9c).
// Type 4 (id 7): the hero states 0x24..0x26 (the moby *(P+0x964)) and 0x2c (the moby
// *(P+0x994)): a yaw w+0xb8 sprung behind the hero (or toward the nearest moby of class 0x323
// / 0x2f6 listed for the ridden moby), the view pulled in by the level collision and pitched
// toward the hero.
#include <game/hero/hero.h>
#include <game/ovl/camera_types.h>

#include <game/collision/collision.h>
#include <game/ovl/ovl_reloc.h>
#include <game/math/vecmath.h>
#include <game/ovl/ovl.h>
#include <game/level/level_data.h>
#include <game/ovl/ovl_common.h>
#include <game/camera/cameras.h>

namespace rac1 {

namespace {
// orig: (helper) a 32-bit EE word as the int32_t& the timer helpers take
int32_t& ref32(uint32_t a) { return *static_cast<int32_t*>(ee_ram_ptr(a)); }
// orig: (helper) repeated in 0x002ead60, 0x002eae20, 0x002eb278, 0x002eb480 — the rows from the
// Euler angles at cam+0x40 (built on the stack, rows 0..2 copied)
void rows_from_angles(uint32_t cam) {
    Mat4 m;
    euler_to_mat4_vu(m, camera_at(cam).v_40.ref());
    mat3_copy(camera_at(cam).matrix.ref(), m);
}
// orig: (helper) repeated in 0x002eb278, 0x002eb480 — the angles +0x40 from the orbit angles
// +0x50: pitch + pitch offset, pi + yaw + roll offset (the last write wins over the first)
void orbit_angles(uint32_t cam) {
    camera_at(cam).v_40.y = angle_add(camera_at(cam).f_54, camera_at(cam).f_5c);
    const float f = angle_add(u2f(0x40490fdbu), camera_at(cam).f_50);
    camera_at(cam).v_40.z = f;
    const float g = angle_add(f, camera_at(cam).f_60);
    camera_at(cam).v_40.w.set_as<uint32_t>(0);
    camera_at(cam).v_40.z = g;
}
}  // namespace

// The five words of a spring block cleared.
// orig: 0x001eb0b0
void cam_springs_clear(uint32_t p) {
    sw(p + 0x10, 0);
    sw(p, 0);
    sw(p + 4, 0);
    sw(p + 8, 0);
    sw(p + 0xc, 0);
}

// d = s with its first angle turned by `yaw` (the four floats after it copied).
// orig: 0x001eb0c8
void cam_angles_copy_turned(uint32_t d, uint32_t s, float yaw) {
    swc1(d, angle_add(lwc1(s), yaw));
    swc1(d + 4, lwc1(s + 4));
    swc1(d + 8, lwc1(s + 8));
    swc1(d + 0xc, lwc1(s + 0xc));
    swc1(d + 0x10, lwc1(s + 0x10));
}

// out = base + the point at {yaw, pitch, distance} (ang +0 / +4 / +8); out.w = 0.
// orig: 0x001ed580
void camera_polar_point(uint32_t out, uint32_t ang, uint32_t base) {
    float c = cos_vu(lwc1(ang + 4));
    swc1(out, lwc1(ang + 8) * c * cos_vu(lwc1(ang)));
    c = cos_vu(lwc1(ang + 4));
    swc1(out + 4, lwc1(ang + 8) * c * sin_vu(lwc1(ang)));
    const float s = sin_vu(lwc1(ang + 4));
    sw(out + 0xc, 0);
    swc1(out + 8, lwc1(ang + 8) * s);
    vec3_add(V(out), V(out), V(base));
}

// The view moved from the active camera's drawn position (+0x64) to `pos` in steps under
// 0.9 radius, each step pushed out of the collision (up to six tries, the active camera's +0x89
// set when it was); then the view position 0x166dc0 (unless 0x16c06c). With the active camera's
// +0x8a set, `pos` is taken as it is (and +0x8a cleared).
// orig: 0x001ed6a8
void camera_collide_sweep(uint32_t pos, float radius) {
    const uint32_t a = camera_view().active;
    const Vec4 start = {camera_at(a).drawn_position[0], camera_at(a).drawn_position[1], camera_at(a).drawn_position[2], 0.0f};
    if (camera_at(a).f_8a != 0) {
        if (lw(OV(0x0016c06c)) == 0) camera_view().position.copy_from_ee(pos);
        camera_at(a).f_8a = 0;
        return;
    }
    Vec4 step;
    vec3_sub(step, V(pos), start);
    const float len = vec3_length(step);
    const int32_t n = float_to_int(fpu_div(len, radius * u2f(0x3f666666u))) + 1;
    vec3_div(step, step, int_to_float(n));
    V(pos) = start;
    for (int32_t i = 0; i < n; ++i) {
        vec3_add(V(pos), V(pos), step);
        for (int32_t k = 0; k < 6; ++k) {
            if (sphere_collide(pos, radius, lwu(OV(0x0015ef5c)), hero_view().moby) == 0) break;
            coll_vec_store(pos, coll_hit_pushed());
            const uint32_t c = camera_view().active;
            if (camera_at(c).f_89 == 0) camera_at(c).f_89 = 1;
        }
    }
    if (lw(OV(0x0016c06c)) == 0) camera_view().position.copy_from_ee(pos);
}

// x, y, z cleared (w kept).
// orig: 0x001ff250
void vec3_clear_xyz(uint32_t p) {
    sd(p, 0);
    sw(p + 8, 0);
}

// The angle from a toward b (the short way) at t (0..1) on a cosine ease.
// orig: 0x00257ef0
float angle_cos_ease(float a, float b, float t) {
    const float d = angle_sub(b, a);
    const float c = cos_vu(fpu_mul(t, u2f(0x40490fdbu)));
    return angle_add(a, fpu_mul(d, (1.0f - c) * 0.5f));
}

// out = a + (b - a) at t (0..1) on a cosine ease (a at 0, b at 1, whole quadwords).
// orig: 0x00257f70
void vec3_cos_ease(uint32_t out, uint32_t a, uint32_t b, float t) {
    if (t == 0.0f) {
        lq_sq(out, a);
        return;
    }
    if (t == 1.0f) {
        lq_sq(out, b);
        return;
    }
    const float c = cos_vu(fpu_mul(t, u2f(0x40490fdbu)));
    const float s = (1.0f - c) * 0.5f;
    Vec4 d;
    vec3_sub(d, V(b), V(a));
    vec3_scale(d, d, s);
    vec3_add(V(out), V(a), d);
}

// The three angles from a toward b (each the short way) at t on a cosine ease.
// orig: 0x00258050
void angles_cos_ease(uint32_t out, uint32_t a, uint32_t b, float t) {
    const float c = cos_vu(fpu_mul(t, u2f(0x40490fdbu)));
    const float s = (1.0f - c) * 0.5f;
    for (uint32_t o = 0; o < 0xc; o += 4) {
        const float d = angle_sub(lwc1(b + o), lwc1(a + o));
        swc1(out + o, angle_add(lwc1(a + o), fpu_mul(d, s)));
    }
}

// ---- type 2 (id 5) ------------------------------------------------------------------------

// The springs: position k 0.3 / damping 0.3 / max 1 (+0x10.., on +0x1c), angles 0.05 / 0.3 / 1
// (+0x50.., on +0x5c), their speeds cleared; the rows from the angles.
// orig: 0x002ead60
void cam5_init(uint32_t cam) {
    camera_scripted_work_at(camera_at(cam).work).f_c0 = 4;
    const uint32_t a = camera_at(cam).work + 0x30;
    camera_scripted_work_at(a - 0x30).angles_k = u2f(0x3d4ccccdu);
    camera_scripted_work_at(a - 0x30).angles_damping = u2f(0x3e99999au);
    camera_scripted_work_at(a - 0x30).angles_max = 1.0f;
    camera_scripted_work_at(a - 0x30).angles_on = 1;
    vec_clear(camera_scripted_work_at(a - 0x30).angles_speed.ref());
    const uint32_t w = camera_at(cam).work;
    camera_scripted_work_at(w).position_damping = u2f(0x3e99999au);
    camera_scripted_work_at(w).position_max = 1.0f;
    camera_scripted_work_at(w).position_on = 1;
    camera_scripted_work_at(w).position_k = u2f(0x3e99999au);
    vec_clear(camera_scripted_work_at(w).position_speed.ref());
    rows_from_angles(cam);
    camera_at(cam).request = 0;
}

// orig: 0x002eae20
void cam5_step(uint32_t cam) {
    const uint32_t w = camera_at(cam).work;
    const uint32_t tgt = w + 0x80, t = w + 0xe0;
    const uint32_t mode = camera_at(cam).f_88;
    auto snap = [&] {
        camera_at(cam).position.copy_from_ee(camera_scripted_work_at(tgt - 0x80).target_position.ee_addr());
        camera_at(cam).v_40.copy_from_ee(camera_scripted_work_at(w).target_angles.ee_addr());
    };
    if (mode == 1) {
        snap();
    } else if (mode == 2) {
        timer_tick_i32(ref32(camera_scripted_work_at(t - 0xe0).timer.ee_addr()));
        const float n = int_to_float(camera_scripted_work_at(t - 0xe0).timer_length);
        const float f = fpu_div(static_cast<float>(camera_scripted_work_at(t - 0xe0).timer_length - camera_scripted_work_at(w).timer), n);
        vec3_cos_ease(camera_at(cam).position.ee_addr(), camera_at(cam).position.ee_addr(), camera_scripted_work_at(tgt - 0x80).target_position.ee_addr(), f);
        angles_cos_ease(camera_at(cam).v_40.ee_addr(), camera_at(cam).v_40.ee_addr(), camera_scripted_work_at(w).target_angles.ee_addr(), f);
    } else if (mode == 3) {
        if (timer_tick_i32(ref32(camera_scripted_work_at(t - 0xe0).timer.ee_addr())) != 0) {
            snap();
        } else {
            const float n = int_to_float(camera_scripted_work_at(t - 0xe0).timer_length);
            const float f = fpu_div(static_cast<float>(camera_scripted_work_at(t - 0xe0).timer_length - camera_scripted_work_at(w).timer), n);
            sub_001ed630(camera_scripted_work_at(t - 0xe0).f_e8.ee_addr(), camera_scripted_work_at(tgt - 0x80).target_position.ee_addr(), hero_view().pos.ee_addr());
            const float dyaw = angle_sub(camera_scripted_work_at(t - 0xe0).f_e8, camera_scripted_work_at(t - 0xe0).swing[0]);
            const float vyaw = angle_sub(camera_scripted_work_at(tgt - 0x80).target_angles.z, camera_view().angles.z);
            const float c = u2f(0x3eb2b8c2u);
            bool cross = false;  // the swing the other way round (both turns over 20 degrees, opposite)
            if (c < dyaw && vyaw < -c) cross = true;
            else if (dyaw < -c && c < vyaw) cross = true;
            if (cross) {
                float d = camera_scripted_work_at(t - 0xe0).f_e8 - camera_scripted_work_at(t - 0xe0).swing[0];
                if (d < 0.0f) {
                    if (0.0f < vyaw) d = -d;
                } else if (0.0f < d) {
                    if (vyaw < 0.0f) d = -d;
                }
                camera_scripted_work_at(t - 0xe0).swing[0] = camera_scripted_work_at(t - 0xe0).swing[0] + cos_ease(0.0f, d, f);
            } else {
                camera_scripted_work_at(t - 0xe0).swing[0] = angle_cos_ease(camera_scripted_work_at(t - 0xe0).swing[0], camera_scripted_work_at(t - 0xe0).f_e8, f);
            }
            const float e = cubic_interp(camera_scripted_work_at(t - 0xe0).f_124, 0.0f, 1.0f, camera_scripted_work_at(t - 0xe0).f_128, f);
            const float d0 = camera_scripted_work_at(t - 0xe0).swing[2];
            camera_scripted_work_at(t - 0xe0).swing[2] = d0 + (camera_scripted_work_at(t - 0xe0).f_f0 - d0) * e;
            camera_scripted_work_at(t - 0xe0).swing[1] = angle_cos_ease(camera_scripted_work_at(t - 0xe0).swing[1], camera_scripted_work_at(t - 0xe0).f_ec, f);
            vec3_cos_ease(camera_scripted_work_at(t - 0xe0).swing_centre.ee_addr(), camera_scripted_work_at(t - 0xe0).swing_centre.ee_addr(), hero_view().pos.ee_addr(), f);
            camera_polar_point(camera_at(cam).position.ee_addr(), camera_scripted_work_at(t - 0xe0).swing[0].ee_addr(), camera_scripted_work_at(t - 0xe0).swing_centre.ee_addr());
            angles_cos_ease(camera_at(cam).v_40.ee_addr(), camera_at(cam).v_40.ee_addr(), camera_scripted_work_at(w).target_angles.ee_addr(), f);
        }
    } else {
        if (camera_scripted_work_at(w).position_on == 1) {
            camera_at(cam).position.x = camera_spring(camera_at(cam).position.x, camera_scripted_work_at(w).target_position.x, camera_scripted_work_at(w).position_k, camera_scripted_work_at(w).position_damping, camera_scripted_work_at(w).position_max, w);
            camera_at(cam).position.y = camera_spring(camera_at(cam).position.y, camera_scripted_work_at(tgt - 0x80).target_position.y, camera_scripted_work_at(w).position_k, camera_scripted_work_at(w).position_damping, camera_scripted_work_at(w).position_max, camera_scripted_work_at(w).position_speed.y.ee_addr());
            camera_at(cam).position.z = camera_spring(camera_at(cam).position.z, camera_scripted_work_at(tgt - 0x80).target_position.z, camera_scripted_work_at(w).position_k, camera_scripted_work_at(w).position_damping, camera_scripted_work_at(w).position_max, camera_scripted_work_at(w).position_speed.z.ee_addr());
        }
        const uint32_t a = w + 0x30;
        if (camera_scripted_work_at(a - 0x30).angles_on == 1) {
            camera_at(cam).v_40.x = camera_angle_spring(camera_at(cam).v_40.x, camera_scripted_work_at(tgt - 0x80).target_angles.x, camera_scripted_work_at(a - 0x30).angles_k, camera_scripted_work_at(a - 0x30).angles_damping, camera_scripted_work_at(a - 0x30).angles_max, camera_scripted_work_at(a - 0x30).angles_speed.ee_addr());
            camera_at(cam).v_40.y = camera_angle_spring(camera_at(cam).v_40.y, camera_scripted_work_at(tgt - 0x80).target_angles.y, camera_scripted_work_at(a - 0x30).angles_k, camera_scripted_work_at(a - 0x30).angles_damping, camera_scripted_work_at(a - 0x30).angles_max, camera_scripted_work_at(w).angles_speed.y.ee_addr());
            camera_at(cam).v_40.z = camera_angle_spring(camera_at(cam).v_40.z, camera_scripted_work_at(tgt - 0x80).target_angles.z, camera_scripted_work_at(a - 0x30).angles_k, camera_scripted_work_at(a - 0x30).angles_damping, camera_scripted_work_at(a - 0x30).angles_max, camera_scripted_work_at(w).angles_speed.z.ee_addr());
        }
    }
    rows_from_angles(cam);
}

// The step, then (with w+0x120 set) the view pushed out of the collision (radius 0.5).
// orig: 0x002eb218
void cam5_update(uint32_t cam) {
    const uint32_t t = camera_at(cam).work + 0xe0;
    cam5_step(cam);
    if (camera_scripted_work_at(t - 0xe0).collide != 0) {
        camera_at(cam).f_89 = 0;
        camera_collide_sweep(camera_at(cam).position.ee_addr(), 0.5f);
    }
}

// ---- type 3 (id 6) ------------------------------------------------------------------------

// The position from the orbit angles about the centre w+0xb0 (the yaw turned by w+0xc8 first),
// then the angles and the rows.
// orig: 0x002eb278
void cam6_place(uint32_t cam) {
    const uint32_t c = camera_at(cam).work + 0xb0;
    camera_polar_point(camera_at(cam).position.ee_addr(), camera_at(cam).f_50.ee_addr(), camera_orbit_work_at(c - 0xb0).centre.ee_addr());
    const float yaw = angle_add(camera_at(cam).f_50, camera_orbit_work_at(c - 0xb0).hero_row.z);
    camera_at(cam).v_40.x.set_as<uint32_t>(0);
    camera_at(cam).f_50 = yaw;
    orbit_angles(cam);
    rows_from_angles(cam);
}

// The orbit's spring constants, the speeds cleared, the view placed.
// orig: 0x002eb3b0
void cam6_reset(uint32_t cam) {
    const float k4 = u2f(0x3d23d70au), k7 = u2f(0x3d8f5c29u), k3 = u2f(0x3e99999au), k99 = u2f(0x3f7d70a4u);
    camera_orbit_work_at(camera_at(cam).work).f_f0 = 0;
    const uint32_t w = camera_at(cam).work;
    camera_orbit_work_at(w).centre_snap = 0;
    camera_orbit_work_at(w).f_a8.set_as<uint32_t>(0);
    camera_orbit_work_at(w).f_ac.set_as<uint32_t>(0);
    camera_orbit_work_at(w).f_a4 = k3;
    camera_orbit_work_at(w).f_48 = k99;
    camera_orbit_work_at(w).f_4c = k4;
    camera_orbit_work_at(w).f_34 = 1.0f;
    camera_orbit_work_at(w).f_38 = k7;
    camera_orbit_work_at(w).f_a0 = k3;
    camera_orbit_work_at(w).f_3c = k4;
    camera_orbit_work_at(w).f_40 = k4;
    camera_orbit_work_at(w).f_44 = k4;
    camera_orbit_work_at(w).f_28 = k7;
    camera_orbit_work_at(w).f_2c = 1.0f;
    camera_orbit_work_at(w).f_30 = k7;
    cam_springs_clear(camera_orbit_work_at(w).f_50.ee_addr());
    cam_springs_clear(w);
    vec3_clear_xyz(camera_orbit_work_at(w).f_90.ee_addr());
    cam6_place(cam);
    camera_at(cam).request = 0;
}

// The orbit angles sprung toward w+0x14.. (the yaw turned by w+0xc8), the centre toward w+0x80
// (or put there with w+0x9c), the position and rows from them.
// orig: 0x002eb480
void cam6_step(uint32_t cam) {
    const uint32_t w = camera_at(cam).work;
    const uint32_t c = w + 0xb0;
    const float yaw = angle_add(camera_orbit_work_at(c - 0xb0).hero_row.z, camera_orbit_work_at(w).targets[0]);
    camera_at(cam).f_50 = camera_angle_spring(camera_at(cam).f_50, yaw, camera_orbit_work_at(w).f_28, camera_orbit_work_at(w).f_3c, camera_orbit_work_at(w).f_50, w);
    camera_at(cam).f_54 = camera_angle_spring(camera_at(cam).f_54, camera_orbit_work_at(w).targets[1], camera_orbit_work_at(w).f_2c, camera_orbit_work_at(w).f_40, camera_orbit_work_at(w).f_54, camera_orbit_work_at(w).f_04.ee_addr());
    camera_at(cam).f_58 = camera_spring(camera_at(cam).f_58, camera_orbit_work_at(w).targets[2], camera_orbit_work_at(w).f_30, camera_orbit_work_at(w).f_44, camera_orbit_work_at(w).f_58, camera_orbit_work_at(w).f_08.ee_addr());
    camera_at(cam).f_5c = camera_angle_spring(camera_at(cam).f_5c, camera_orbit_work_at(w).targets[3], camera_orbit_work_at(w).f_34, camera_orbit_work_at(w).f_48, camera_orbit_work_at(w).f_5c, camera_orbit_work_at(w).f_0c.ee_addr());
    camera_at(cam).f_60 = camera_angle_spring(camera_at(cam).f_60, camera_orbit_work_at(w).targets[4], camera_orbit_work_at(w).f_38, camera_orbit_work_at(w).f_4c, camera_orbit_work_at(w).f_60, camera_orbit_work_at(w).f_10.ee_addr());
    if (camera_orbit_work_at(w).centre_snap == 0) {
        camera_orbit_work_at(w).centre.x = camera_spring(camera_orbit_work_at(w).centre.x, camera_orbit_work_at(w).centre_target.x, camera_orbit_work_at(w).f_a0, camera_orbit_work_at(w).f_a4, camera_orbit_work_at(w).f_a8, camera_orbit_work_at(w).f_90.ee_addr());
        camera_orbit_work_at(c - 0xb0).centre.y = camera_spring(camera_orbit_work_at(c - 0xb0).centre.y, camera_orbit_work_at(w).centre_target.y, camera_orbit_work_at(w).f_a0, camera_orbit_work_at(w).f_a4, camera_orbit_work_at(w).f_a8, camera_orbit_work_at(w).f_94.ee_addr());
        camera_orbit_work_at(c - 0xb0).centre.z = camera_spring(camera_orbit_work_at(c - 0xb0).centre.z, camera_orbit_work_at(w).centre_target.z, camera_orbit_work_at(w).f_a0, camera_orbit_work_at(w).f_a4, camera_orbit_work_at(w).f_a8, camera_orbit_work_at(w).f_98.ee_addr());
    } else {
        camera_orbit_work_at(c - 0xb0).centre.copy_from_ee(camera_orbit_work_at(w).centre_target.ee_addr());
    }
    camera_polar_point(camera_at(cam).position.ee_addr(), camera_at(cam).f_50.ee_addr(), camera_orbit_work_at(c - 0xb0).centre.ee_addr());
    camera_at(cam).v_40.x = camera_orbit_work_at(w).f_ac;
    orbit_angles(cam);
    rows_from_angles(cam);
}

// The centre 2 above the hero (w+0xc0: the hero's +0x10 row), the target there, the orbit
// targets cleared but the distance 4.64, the orbit angles from them, then the reset.
// orig: 0x002ebb00
void cam6_init(uint32_t cam) {
    const uint32_t w0 = camera_at(cam).work;
    const uint32_t c = w0 + 0xb0;
    camera_orbit_work_at(c - 0xb0).centre.copy_from_ee(hero_view().pos.ee_addr());
    camera_orbit_work_at(c - 0xb0).centre.z = camera_orbit_work_at(c - 0xb0).centre.z + 2.0f;
    camera_orbit_work_at(w0).hero_row.copy_from_ee(hero_view().rot.ee_addr());
    const uint32_t w = camera_at(cam).work;
    camera_orbit_work_at(w).centre_target.copy_from_ee(camera_orbit_work_at(c - 0xb0).centre.ee_addr());
    cam_springs_clear(camera_orbit_work_at(w).targets[0].ee_addr());
    camera_orbit_work_at(w).targets[2] = u2f(0x40947ae1u);
    cam_angles_copy_turned(camera_at(cam).f_50.ee_addr(), camera_orbit_work_at(w).targets[0].ee_addr(), 0.0f);
    cam6_reset(cam);
}

// orig: 0x002ebbb0
void cam6_update(uint32_t cam) { cam6_step(cam); }

// ---- type 4 (id 7) ------------------------------------------------------------------------

// orig: 0x002ebbd8
void cam7_init(uint32_t cam) {
    const int32_t level = lw(0x0015ed84);
    const uint32_t s = camera_at(cam).work + 0x40;
    float h = 1.5f;
    camera_ride_work_at(s - 0x40).f_80 = 0;
    if (level == 0xe && static_cast<uint32_t>(hero_view().state - 0x2c) < 2u) h = 2.0f;
    camera_ride_work_at(s - 0x40).aim_height = h;
    camera_ride_work_at(s - 0x40).f_88 = u2f(0x3e567750u);
    camera_ride_work_at(s - 0x40).f_98 = u2f(0x3ae4c388u);
    camera_ride_work_at(s - 0x40).f_9c = u2f(0xbb8efa35u);
    camera_ride_work_at(s - 0x40).f_84 = hero_view().moby;
    const uint32_t d = camera_at(cam).work + 0xa0;
    camera_ride_work_at(d - 0xa0).f_a0 = u2f(0x40947ae1u);
    camera_ride_work_at(d - 0xa0).f_b4 = u2f(0x3d4ccccdu);
    camera_ride_work_at(d - 0xa0).f_a4 = 0.5f;
    camera_ride_work_at(d - 0xa0).f_b0 = 2.0f;
    const uint32_t w = camera_at(cam).work;
    camera_ride_work_at(w).f_18 = 0;
    camera_ride_work_at(w).f_10 = u2f(0x3c23d70au);
    camera_ride_work_at(w).f_14 = u2f(0x3e99999au);
    const int32_t n = frame_scale_i(0x78);
    camera_ride_work_at(w).f_1c = 0;
    camera_ride_work_at(w).f_1e = static_cast<uint32_t>(n);
    vec_clear(camera_ride_work_at(w).v_00.ref());
    const uint32_t v = camera_at(cam).work;
    camera_ride_work_at(v).f_34 = u2f(0x3ca3d70au);
    camera_ride_work_at(v).f_38 = u2f(0x3e4ccccdu);
    camera_ride_work_at(v).f_3c = 0;
    camera_ride_work_at(v).ramp.set_as<uint32_t>(0);
    const uint32_t w3 = camera_at(cam).work;
    const uint32_t yaw = w3 + 0xb8;
    camera_ride_work_at(yaw - 0xb8).f_bc = 0;
    const uint32_t prev = camera_view().previous;
    camera_at(cam).position.copy_from_ee(camera_at(prev).position.ee_addr());
    camera_at(cam).rows[0].copy_from_ee(prev);
    camera_at(cam).rows[1].copy_from_ee(camera_at(prev).rows[1].ee_addr());
    camera_at(cam).rows[2].copy_from_ee(camera_at(prev).rows[2].ee_addr());
    camera_at(cam).v_40.copy_from_ee(cam);
    camera_at(cam).request = 0;
    uint32_t moby;
    if (static_cast<uint32_t>(hero_view().state - 0x2c) < 2u) {
        camera_ride_work_at(s - 0x40).v_70.x = cos_vu(hero_view().float_9ac);
        camera_ride_work_at(s - 0x40).v_70.y = sin_vu(hero_view().float_9ac);
        camera_ride_work_at(s - 0x40).v_70.z.set_as<uint32_t>(0);
        camera_ride_work_at(w3).yaw = hero_view().float_9ac;
        moby = hero_view().riding_moby_2;
    } else {
        vec3_sub(camera_ride_work_at(s - 0x40).v_70.ref(), V(hero_view().riding_moby + 0x10), camera_at(cam).position.ref());
        camera_ride_work_at(s - 0x40).v_70.z.set_as<uint32_t>(0);
        camera_ride_work_at(s - 0x40).v_70.w.set_as<uint32_t>(0);
        vec3_set_length(camera_ride_work_at(s - 0x40).v_70.ref(), camera_ride_work_at(s - 0x40).v_70.ref(), 1.0f);
        camera_ride_work_at(w3).yaw = atan2_f(camera_ride_work_at(s - 0x40).v_70.x, camera_ride_work_at(s - 0x40).v_70.y);
        moby = hero_view().riding_moby;
    }
    camera_ride_work_at(yaw - 0xb8).ridden_moby = moby;
    camera_view().transition_mode = 1;
    camera_view().transition_kind = 2;
    camera_view().f_166f74 = static_cast<uint32_t>(frame_scale_i(0x3c));
}

// The distances eased (by the frame step 0x15ed6c), the yaw w+0xb8 sprung, the view put
// behind the hero along it and pulled in by the level collision.
// orig: 0x002ebe70
void cam7_track(uint32_t cam) {
    const uint32_t w = camera_at(cam).work;
    const uint32_t yaw = w + 0xb8, s6 = w + 0x40, dist = w + 0xa0;
    const uint32_t ride = hero_view().riding_moby_2;
    float far, h;
    if (ride != 0 && hero_view().state == 0x2c) {
        float f = lwc1(ride + 0x18) - hero_view().pos.z;
        const float top = hero_view().swing_rope_rest;
        if (top < f) f = top;
        else if (f < 0.0f) f = 0.0f;
        f = fpu_div(f, hero_view().swing_rope_rest);
        far = f + u2f(0x4069999au);
        h = f + f;
    } else {
        far = u2f(0x40947ae1u);
        h = 2.0f;
    }
    approach_f(camera_ride_work_at(camera_view().active_camera().work).f_a0.ee_addr(), far, lwc1(0x0015ed6c) * 8.0f);
    approach_f(camera_ride_work_at(camera_view().active_camera().work).f_b0.ee_addr(), h, lwc1(0x0015ed6c) * 4.0f);
    if (lw(0x0015ed84) == 0xe && hero_view().state == 0x2c)
        approach_f(camera_ride_work_at(camera_view().active_camera().work).aim_height.ee_addr(), h + 0.25f, lwc1(0x0015ed6c) * 8.0f);
    else
        approach_f(camera_ride_work_at(camera_view().active_camera().work).aim_height.ee_addr(), h - 0.5f, lwc1(0x0015ed6c) * 8.0f);
    const uint32_t pos = cam + 0x30;
    const int32_t st = hero_view().state;
    bool spring = true;
    float target = 0.0f, k = u2f(0x3aa3d70au);
    // the yaw target: behind the hero (+0x98), the angle of the moby +0x84 (when +0x80 is 1), or
    // the nearest moby of class 0x323 / 0x2f6 in front, from the list 0x1ab840 of the ridden moby
    auto own = [&] { target = camera_ride_work_at(s6 - 0x40).f_80 == 1 ? lwc1(camera_ride_work_at(s6 - 0x40).f_84 + 0x48) : hero_view().rot.z; };
    if (st == 0x2c) {
        const int32_t level = lw(0x0015ed84);
        bool list = false;
        if (level == 0xe || level == 7 || level == 9) {
            const uint32_t r = hero_view().riding_moby_2;
            list = r == 0 || lbu(r + 0x21) != 0xff;
        }
        if (!list) {
            target = hero_view().rot.z;
        } else {
            const uint32_t r = hero_view().riding_moby_2;
            uint32_t best = 0;
            float bd = u2f(0x447a0000u);
            uint32_t e = lvd::group(lbu(r + 0x21));
            if (e != 0) {
                int16_t v;
                do {
                    const uint32_t m = lwu(OV(0x0015ffd8)) + ((lhu(e) & 0x7fffu) << 8);
                    if (m != r && (lh(m + 0xa6) == 0x323 || lh(m + 0xa6) == 0x2f6)) {
                        Vec4 d, n;
                        vec3_sub(d, V(m + 0x10), V(r + 0x10));
                        vec3_set_length(n, d, 1.0f);
                        const Vec4 f = {cos_vu(hero_view().rot.z), sin_vu(hero_view().rot.z), 0.0f, 0.0f};
                        const float dot = vec3_dot(n, f);
                        if (0.0f < dot) {
                            const float l = vec3_length(d) - dot * 10.0f;
                            if (l < bd) {
                                best = m;
                                bd = l;
                            }
                        }
                    }
                    v = lh(e);
                    e += 2;
                } while (v >= 0);
            }
            if (best != 0) {
                Vec4 d;
                vec3_sub(d, V(best + 0x10), V(r + 0x10));
                target = atan2_f(d.x, d.y);
            } else {
                own();
            }
        }
    } else if (st == 0x25) {
        own();
        k = lwc1(OV(0x00161dd8));
    } else {
        spring = false;
    }
    if (spring) camera_ride_work_at(yaw - 0xb8).yaw = camera_angle_spring(camera_ride_work_at(yaw - 0xb8).yaw, target, k, u2f(0x3e333333u), 0.0f, camera_ride_work_at(yaw - 0xb8).f_bc.ee_addr());
    camera_ride_work_at(s6 - 0x40).v_70.x = cos_vu(camera_ride_work_at(yaw - 0xb8).yaw);
    camera_ride_work_at(s6 - 0x40).v_70.y = sin_vu(camera_ride_work_at(yaw - 0xb8).yaw);
    camera_ride_work_at(s6 - 0x40).v_70.z.set_as<uint32_t>(0);
    camera_ride_work_at(s6 - 0x40).v_70.w = camera_ride_work_at(s6 - 0x40).v_70.z;
    Vec4 at;
    vec3_set_length(at, camera_ride_work_at(s6 - 0x40).v_70.ref(), -camera_ride_work_at(dist - 0xa0).f_a0);
    at.z = at.z + camera_ride_work_at(dist - 0xa0).f_b0;
    vec3_add(at, at, hero_view().pos.ref());
    if (segment_collide_v(camera_at(pos - 0x30).position.ref(), at, 0x12, 0, nullptr) == 0) {
        camera_at(pos - 0x30).position.ref() = at;
        return;
    }
    Vec4 d;
    vec3_sub(d, coll_hit_point(), camera_at(pos - 0x30).position.ref());
    const float l = vec3_length(d);
    if (0.5f < l) {
        vec3_scale(d, d, fpu_div(l - 0.5f, l));
        vec3_add(at, camera_at(pos - 0x30).position.ref(), d);
        for (int32_t i = 0; i < 5; ++i) {
            if (sphere_collide_v(at, 0.75f, 0, 0) == 0) break;
            at = coll_hit_pushed();
        }
    }
    camera_at(pos - 0x30).position.ref() = at;
    vec3_sub(d, hero_view().pos.ref(), camera_at(pos - 0x30).position.ref());
    camera_ride_work_at(yaw - 0xb8).yaw = atan2_f(d.x, d.y);
    camera_ride_work_at(yaw - 0xb8).f_bc = 0;
}

// The view turned toward the hero (+w+0x8c above): the pitch it is off by, sprung (or in hero
// state 0x25 taken in a ramp w+0x30 up to 1); the rows rebuilt with up 0x166e30.
// orig: 0x002ec4a8
void cam7_aim(uint32_t cam) {
    const uint32_t w = camera_at(cam).work;
    Vec4 at = hero_view().pos.ref();
    at.z = at.z + camera_ride_work_at(w).aim_height;
    Vec4 dir;
    vec3_sub(dir, at, camera_at(cam).position.ref());
    vec3_set_length(dir, dir, 1.0f);
    const float off = u2f(0x3fc90fdbu) - asin_f(vec3_dot(dir, camera_at(cam).rows[0].ref()));
    float turn;
    if (hero_view().state == 0x25) {
        const float r = camera_ride_work_at(w).ramp + u2f(0x3c8b4396u);
        camera_ride_work_at(w).ramp = r;
        if (1.0f < r) camera_ride_work_at(w).ramp = 1.0f;
        turn = off * camera_ride_work_at(w).ramp;
    } else {
        turn = camera_angle_spring(0.0f, off, u2f(0x3ca3d70au), u2f(0x3e333333u), 0.0f, camera_ride_work_at(w).ramp.ee_addr());
    }
    Vec4 axis;
    vec3_cross_ba(axis, dir, camera_at(cam).v_40.ref());
    vec_rotate_axis(camera_at(cam).rows[0].ref(), camera_at(cam).v_40.ref(), axis, turn);
    vec3_set_length(camera_at(cam).v_40.ref(), camera_at(cam).rows[0].ref(), 1.0f);
    camera_at(cam).rows[0].copy_from_ee(camera_at(cam).v_40.ee_addr());
    vec3_cross_ba(camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref(), camera_view().axis.ref());
    vec3_set_length(camera_at(cam).rows[1].ref(), camera_at(cam).rows[1].ref(), 1.0f);
    vec3_cross_ba(camera_at(cam).rows[2].ref(), camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref());
}

// orig: 0x002ec678
void cam7_step(uint32_t cam) {
    cam7_track(cam);
    cam7_aim(cam);
}

// When the hero's moby (+0x994 in state 0x2c, +0x964 in 0x24..0x26) is not the one w+0xc0
// was set up for: the previous camera takes this view, the camera starts again (the view
// timer 0x166f74 set to 45 frames). Then the step and the view pushed out of the collision.
// orig: 0x002ec6c0
void cam7_update(uint32_t cam) {
    const uint32_t yaw = camera_at(cam).work + 0xb8;
    const int32_t st = hero_view().state;
    bool check = true;
    uint32_t moby = 0;
    if (st == 0x2c) moby = hero_view().riding_moby_2;
    else if (static_cast<uint32_t>(st - 0x24) < 3u) moby = hero_view().riding_moby;
    else check = false;
    if (check && camera_ride_work_at(yaw - 0xb8).ridden_moby != moby) {
        const uint32_t prev = camera_view().previous;
        camera_at(prev).position.copy_from_ee(camera_at(cam).position.ee_addr());
        camera_at(prev).rows[0].copy_from_ee(cam);
        camera_at(prev).rows[1].copy_from_ee(camera_at(cam).rows[1].ee_addr());
        camera_at(prev).rows[2].copy_from_ee(camera_at(cam).rows[2].ee_addr());
        cam7_init(cam);
        camera_view().f_166f74 = static_cast<uint32_t>(frame_scale_i(0x2d));
    }
    cam7_step(cam);
    camera_collide_sweep(camera_at(cam).position.ee_addr(), 0.5f);
    camera_ride_work_at(camera_at(cam).work).f_80 = 0;
}

// Leaving (unless the hero is still in the camera's state, or in state 6 by +0x2084): blend
// back (+0x7e = 3).
// orig: 0x002ec7b0
void cam7_exit(uint32_t cam) {
    if (hero_view().word_2284 == camera_at(cam).type) return;
    if (hero_view().state == 6) return;
    camera_at(cam).switch_state = 0;
    camera_at(cam).request = 3;
}

}  // namespace rac1
