// Ported overlay code: the follow camera, camera type 0 (0x2e4160..0x2e9c20).
//
// The camera's work block *(cam + 0x70) (0x169110 for the active camera) holds: +0x00 the
// position, +0x10.. the mode flags, +0x20 the timers, +0x40 the target (the hero position
// and its offsets +0x50..+0xe0, the hero moby +0x100, the height +0xf0), +0x130 the offset
// from the target and the distances (+0x15c / +0x160), +0x190 / +0x1a8 the springs, +0x1d0
// the collision state, +0x220 the pitch state, +0x240 the previous target.
//
// The camera-volume grid *(0x15ef80) (cam_volume_find, cam0_volume_pass) is read from its host copy with RAC1_LD_GRIDS=native
// (src/game/level/level_grids.h); the records' EE addresses are returned as before.
#include <rac/math/motion.h>
#include <game/hero/hero.h>
#include <game/collision/collision.h>
#include <game/enhance/advanced.h>
#include <game/ovl/kerwan_camera.h>
#include <game/ovl/player_parts.h>
#include <game/ovl/variants_l3.h>
#include <game/ovl/eudora_mobys.h>
#include <game/ovl/rilgar_hooks.h>
#include <game/ovl/blarg_hooks.h>
#include <game/ovl/umbris_hooks.h>
#include <game/ovl/gaspar_hooks.h>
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
#include <game/level/level_data.h>
#include <game/level/level_read.h>
#include <game/level/level_grids.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/port_stubs.h>

#include <exception>
#include <game/camera/cameras.h>
#include <game/camera/cameras_state.h>

namespace rac1 {

namespace {
// orig: (helper) the work block of a camera
uint32_t work(uint32_t cam) { return camera_at(cam).work; }
}  // namespace

// orig: 0x002e4160 — empty in this build.
void cam0_nop_a(uint32_t) {}
// orig: 0x002e4428 — empty in this build.
void cam0_nop_b(uint32_t, uint32_t) {}
// orig: 0x002e5e30 — empty in this build.
void cam0_nop_c(uint32_t) {}
// orig: 0x002e9c20 — the follow camera never asks to take over.
int32_t cam0_accept(uint32_t, uint32_t) { return 0; }
// orig: 0x002e9cb8 — no exit work.
void cam0_exit(uint32_t) {}

// orig: 0x002e4168 — the hero position (0x13f3d0) to out.
void cam0_hero_pos(uint32_t, uint32_t out) { hero_view().pos.copy_to_ee(out); }

// orig: 0x002e42c0 — the point the camera looks at: the hero, or while the hero hangs / swings
// (0x13f65c) the point above it (0x13f62c, at least 30 units: 0.2 along the facing, then a
// segment down to the ground). Returns 1, or 0 / -1 for the ground hit / miss.
int32_t cam0_target_v(Vec4& out, int32_t flag) {
    const uint32_t cam = camera_view().active;
    if (hero_view().half_30c.as<int16_t>() == 0) {
        (void)cam;
        out = hero_view().pos.ref();
        return 1;
    }
    alignas(16) Vec4 a, b, t;
    const Vec4 pos = hero_view().pos.ref();
    const float h = hero_view().float_2dc;
    if (!(30.0f <= h) && flag != 0) {
        vec3_scale(t, camera_view().facing.ref(), -h);
        vec3_add(out, pos, t);
        return 1;
    }
    vec3_scale(t, camera_view().facing.ref(), 0.2f);
    vec3_add(a, pos, t);
    vec3_scale(t, camera_view().facing.ref(), -30.0f);
    vec3_add(b, pos, t);
    if (segment_collide_v(a, b, 0x12, hero_view().moby, nullptr) != 0) {
        out = coll_hit_point();
        return 0;
    }
    out = pos;
    return -1;
}
// orig: 0x002e42c0 (EE-address form)
int32_t cam0_target(uint32_t out, int32_t flag) { return cam0_target_v(V(out), flag); }

// orig: 0x002e4430 — put the target block on the current look-at point: the target +0x40
// (the point with its facing component replaced by the hero's), the look points +0x80 / +0xd0
// (height +0xf0 up the hero's up row), +0x90 (the distance +0x160 up), cleared offsets.
void cam0_reset_target(uint32_t cam) {
    const uint32_t w = work(cam);
    alignas(16) Vec4 p, a, up;
    cam0_target_v(p, 0);
    vec3_scale(a, camera_view().facing.ref(), vec3_dot(p, camera_view().facing.ref()));
    vec3_sub(camera_follow_work_at(w).target.ref(), p, a);
    camera_follow_work_at(w).v_50.ref() = a;
    vec3_add(camera_follow_work_at(w).target.ref(), camera_follow_work_at(w).target.ref(), camera_follow_work_at(w).v_50.ref());
    vec3_scale(up, camera_view().axis.ref(), camera_follow_work_at(w).height);
    vec3_add(camera_follow_work_at(w).v_80.ref(), up, camera_follow_work_at(w).target.ref());
    vec3_add(camera_follow_work_at(w).look_point.ref(), up, camera_follow_work_at(w).target.ref());
    vec_clear(camera_follow_work_at(w).v_e0.ref());
    camera_follow_work_at(w).f_104 = 0;
    camera_follow_work_at(w).f_108 = 1.0f;
    camera_follow_work_at(w).f_105 = 0;
    camera_follow_work_at(w).f_106 = 0;
    camera_follow_work_at(w).v_a0.copy_from_ee(camera_follow_work_at(w).target.ee_addr());
    vec_clear(camera_follow_work_at(w).v_b0.ref());
    vec_clear(camera_follow_work_at(w).v_c0.ref());
    vec3_scale(up, camera_view().axis.ref(), camera_follow_work_at(w).distance_up);
    vec3_add(camera_follow_work_at(w).height_point.ref(), up, camera_follow_work_at(w).target.ref());
}

// orig: 0x002e66b8 — place the active camera behind the target (reset != 0: from the hero's
// matrix, pulled in front of walls; nudged when it ends up on the target line) and aim it.
void cam0_place(int32_t reset) {
    const uint32_t cam = camera_view().active;
    const uint32_t w = work(cam), t = w + 0x40, off = w + 0x130;
    alignas(16) Vec4 s8, s4, s2, look;
    if (reset != 0) {
        uint32_t mask = 0x94;
        const Vec4 local = Vec4{-camera_follow_work_at(off - 0x130).distance, 0.0f, camera_follow_work_at(off - 0x130).distance_up, 0.0f};
        Mat4 hm;
        mat3_copy(hm, hero_view().matrix.ref());
        Vec4 o;
        mat3_transform(o, local, M(camera_follow_work_at(t - 0x40).hero_moby + 0xc0));
        vec3_add(camera_at(cam).position.ref(), camera_follow_work_at(t - 0x40).target.ref(), o);
        vec3_scale(s8, V(camera_follow_work_at(t - 0x40).hero_moby + 0xe0), camera_follow_work_at(t - 0x40).height);
        vec3_add(s4, camera_follow_work_at(t - 0x40).target.ref(), s8);
        if (segment_collide_v(s4, camera_at(cam).position.ref(), 0x94, hero_view().moby, nullptr) != 0) {
            if (vec2_distance(coll_hit_point(), s4) < u2f(0x3a83126fu)) mask = 0x96;
        }
        auto pull = [&](const Vec4& from) {  // to 0.5 short of the hit point
            Vec4 h;
            vec3_sub(h, coll_hit_point(), from);
            const float l = vec3_length(h);
            if (l == 0.0f) {
                camera_at(cam).position.copy_from_ee(camera_follow_work_at(t - 0x40).target.ee_addr());
                return;
            }
            vec3_scale(h, h, fpu_div(l - 0.5f, l));
            vec3_add(camera_at(cam).position.ref(), from, h);
        };
        if (segment_collide_v(s4, camera_at(cam).position.ref(), mask, hero_view().moby, nullptr) != 0) {
            Vec4 h;
            vec3_sub(h, coll_hit_point(), s4);
            const float l = vec3_length(h);
            if (l == 0.0f) {
                camera_at(cam).position.copy_from_ee(camera_follow_work_at(t - 0x40).target.ee_addr());
            } else if (!(l < lwc1(OV(0x00161cc8)))) {
                pull(s4);
            } else {
                // too close to a wall: a free point near the target, then from there
                vec3_scale(s8, V(camera_follow_work_at(t - 0x40).hero_moby + 0xe0), 0.5f);
                vec3_add(s4, camera_follow_work_at(t - 0x40).target.ref(), s8);
                const Vec4 start = s4;
                float r = 0.5f;
                for (int32_t i = 0; i < 3;) {
                    if (sphere_collide_v(s4, r, 4, 0) != 0) {
                        s4 = coll_hit_pushed();
                        ++i;
                        continue;
                    }
                    if (i != 0) break;
                    r = r + 0.25f;
                    ++i;
                }
                Vec4 dd;
                vec3_sub(dd, s4, start);
                const float l2 = vec3_length(dd);
                if (l2 == 0.0f) {
                    camera_at(cam).position.copy_from_ee(camera_follow_work_at(t - 0x40).target.ee_addr());
                } else {
                    vec3_scale(dd, dd, fpu_div(camera_follow_work_at(off - 0x130).distance, l2));
                    vec3_add(camera_at(cam).position.ref(), start, dd);
                    if (segment_collide_v(start, camera_at(cam).position.ref(), mask, hero_view().moby, nullptr) != 0) pull(s4);
                }
            }
        }
        // on the line through the target along the facing: nudge it off
        Vec4 a, b;
        vec3_sub(a, camera_at(cam).position.ref(), camera_follow_work_at(t - 0x40).target.ref());
        vec3_scale(b, camera_view().facing.ref(), vec3_dot(a, camera_view().facing.ref()));
        vec3_sub(a, a, b);
        if (vec3_length(a) < u2f(0x3d4ccccdu)) {
            camera_at(cam).position.x = rand_mod(2) != 0 ? camera_at(cam).position.x + 0.5f : camera_at(cam).position.x - 0.5f;
            camera_at(cam).position.y = rand_mod(2) != 0 ? camera_at(cam).position.y + 0.5f : camera_at(cam).position.y - 0.5f;
            camera_at(cam).position.z = camera_at(cam).position.z + 0.5f;
        }
        (void)hm;
    }
    camera_at(cam).drawn_position[0] = camera_at(cam).position.x;
    camera_at(cam).drawn_position[1] = camera_at(cam).position.y;
    camera_at(cam).drawn_position[2] = camera_at(cam).position.z;
    look = camera_view().facing.ref();
    vec3_set_length(s8, look, camera_follow_work_at(t - 0x40).height);
    vec3_add(s4, s8, camera_follow_work_at(t - 0x40).target.ref());
    vec3_sub(s2, s4, camera_at(cam).position.ref());
    vec3_set_length(camera_at(cam).rows[0].ref(), s2, 1.0f);
    camera_at(cam).rows[2].ref() = look;
    vec3_cross_ba(camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref(), camera_at(cam).rows[2].ref());
    vec3_set_length(camera_at(cam).rows[1].ref(), camera_at(cam).rows[1].ref(), 1.0f);
    vec3_cross_ba(camera_at(cam).rows[2].ref(), camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref());
    camera_at(cam).v_40.copy_from_ee(cam);
}

// orig: 0x002e6bf8 — the target block when the follow camera takes over from a transition
// (type id 0 only): the target on the hero, its offsets along the facing, the look points.
void cam0_from_transition(uint32_t cam) {
    if (camera_at(cam).type != 0) return;
    const uint32_t w = work(cam), t = w + 0x40, off = w + 0x130;
    alignas(16) Vec4 back, a;
    vec3_scale(back, hero_view().up.ref(), -1.0f);
    hero_view().pos.copy_to_ee(camera_follow_work_at(t - 0x40).target.ee_addr());
    camera_follow_work_at(w).v_a0.copy_from_ee(camera_follow_work_at(t - 0x40).target.ee_addr());
    vec3_scale(camera_follow_work_at(w).v_50.ref(), back, vec3_dot(camera_follow_work_at(t - 0x40).target.ref(), back));
    vec_clear(camera_follow_work_at(w).v_b0.ref());
    vec_clear(camera_follow_work_at(w).v_c0.ref());
    vec_clear(camera_follow_work_at(w).v_e0.ref());
    vec3_scale(a, back, camera_follow_work_at(off - 0x130).distance_up);
    vec3_add(camera_follow_work_at(w).height_point.ref(), a, camera_follow_work_at(t - 0x40).target.ref());
    vec3_scale(a, back, camera_follow_work_at(t - 0x40).height);
    vec3_add(camera_follow_work_at(w).look_point.ref(), a, camera_follow_work_at(t - 0x40).target.ref());
    camera_follow_work_at(w).v_80.copy_from_ee(camera_follow_work_at(w).look_point.ee_addr());
    vec3_sub(camera_follow_work_at(off - 0x130).offset.ref(), camera_at(cam).position.ref(), camera_follow_work_at(w).height_point.ref());
    camera_follow_work_at(w).offset_spring.copy_from_ee(camera_follow_work_at(off - 0x130).offset.ee_addr());
    vec3_add(camera_follow_work_at(w).v_1f0.ref(), camera_follow_work_at(w).height_point.ref(), camera_follow_work_at(off - 0x130).offset.ref());
    camera_follow_work_at(w).pitch_state = 0;
}

// orig: 0x002e6d60 — the follow camera's init: the springs and limits of its work block, the
// offset from the target, then either the hand-over from a transition (+0x7d == 2) or a
// fresh placement behind the hero.
void cam0_init(uint32_t cam) {
    const uint32_t w0 = work(cam);
    sw(OV(0x00161d8c), 0);
    sw(OV(0x00161d90), 0);
    const uint32_t t = w0 + 0x40;
    hero_view().pos.copy_to_ee(camera_follow_work_at(t - 0x40).target.ee_addr());
    camera_follow_work_at(t - 0x40).height = 1.5f;
    camera_follow_work_at(t - 0x40).f_104 = 0;
    camera_follow_work_at(t - 0x40).flag_116 = 0;
    camera_follow_work_at(t - 0x40).hero_moby = hero_view().moby;
    const float g = lwc1(OV(0x00161ca0));
    camera_follow_work_at(t - 0x40).spring_rate_2 = 0.2f;
    camera_follow_work_at(t - 0x40).f_124 = g;
    camera_follow_work_at(t - 0x40).spring_rate = g;
    camera_follow_work_at(t - 0x40).f_128 = 0.2f;
    camera_follow_work_at(t - 0x40).look_height_rate = u2f(0x3ba3d70au);
    camera_follow_work_at(t - 0x40).f_106 = 0;
    camera_follow_work_at(t - 0x40).f_118 = 0;
    camera_follow_work_at(t - 0x40).look_height.set_as<uint32_t>(0);
    camera_follow_work_at(t - 0x40).f_11a = 0;
    camera_follow_work_at(t - 0x40).f_fc = 0;
    const uint32_t off = work(cam) + 0x130;
    camera_follow_work_at(off - 0x130).f_184 = u2f(0x3b449ba6u);
    camera_follow_work_at(off - 0x130).distance_up = 2.0f;
    camera_follow_work_at(off - 0x130).f_188 = u2f(0x40947ae1u);
    camera_follow_work_at(off - 0x130).distance = u2f(0x40947ae1u);
    camera_follow_work_at(off - 0x130).f_178 = u2f(0x3b449ba6u);
    for (uint32_t o : {0x34u, 0x38u, 0x28u, 0x20u, 0x24u}) sw(off + o, 0);
    camera_follow_work_at(off - 0x130).f_16c = 0;
    camera_follow_work_at(off - 0x130).f_16e = 0;
    camera_follow_work_at(off - 0x130).f_174 = 0;
    camera_follow_work_at(off - 0x130).f_180 = 0;
    const uint32_t w = work(cam);
    camera_follow_work_at(w).mode = 1;
    camera_follow_work_at(w).f_12 = 0;
    camera_follow_work_at(w).f_14 = 0;
    camera_follow_work_at(w).f_16 = 0;
    swc1(OV(0x0015ef40), 0.75f);
    const uint32_t w8 = work(cam), tm = w8 + 0x20;
    const float h = lwc1(OV(0x0015ef44));
    camera_follow_work_at(w8).blend = 0;
    camera_follow_work_at(tm - 0x20).f_30.set_as<uint32_t>(0);
    camera_follow_work_at(tm - 0x20).f_2c.set_as<uint32_t>(0);
    camera_follow_work_at(tm - 0x20).f_22 = 0;
    camera_follow_work_at(tm - 0x20).f_34.set_as<uint32_t>(0);
    camera_follow_work_at(tm - 0x20).f_38.set_as<uint32_t>(0);
    const uint32_t s1 = work(cam) + 0x190;
    camera_follow_work_at(s1 - 0x190).spring = 0;
    camera_follow_work_at(s1 - 0x190).f_1a4 = u2f(0x4164923au);
    camera_follow_work_at(s1 - 0x190).f_198 = u2f(0x3ba3d70au);
    camera_follow_work_at(s1 - 0x190).f_19c = 0.2f;
    camera_follow_work_at(s1 - 0x190).f_1a0 = u2f(0x3e20d97cu);
    camera_follow_work_at(s1 - 0x190).f_194 = 0;
    const uint32_t s2 = work(cam) + 0x1a8;
    camera_follow_work_at(s2 - 0x1a8).spring_2.set_as<uint32_t>(0);
    camera_follow_work_at(s2 - 0x1a8).turn_speed = h;
    camera_follow_work_at(s2 - 0x1a8).f_1c0 = u2f(0x3f060a92u);
    for (uint32_t o : {0x24u, 8u, 4u, 0xcu, 0x10u, 0x1cu, 0x20u}) sw(s2 + o, 0);
    const uint32_t p = work(cam) + 0x220;
    camera_follow_work_at(p - 0x220).pitch_state = 0;
    camera_follow_work_at(p - 0x220).state = 0;
    camera_follow_work_at(p - 0x220).f_224 = 0;
    camera_follow_work_at(p - 0x220).flag_226 = 0;
    camera_follow_work_at(p - 0x220).f_228 = camera_follow_work_at(off - 0x130).distance;
    camera_follow_work_at(p - 0x220).f_22c = lwc1(OV(0x00161d1c));
    const uint32_t w9 = work(cam);
    const int32_t frames = frame_scale_i(0x7d0);
    const uint32_t col = w9 + 0x1d0;
    camera_follow_work_at(col - 0x1d0).pull_in.set_as<uint32_t>(0);
    camera_follow_work_at(col - 0x1d0).f_20a = 0;
    camera_follow_work_at(col - 0x1d0).f_206 = 0;
    camera_follow_work_at(col - 0x1d0).wall_side = 0;
    camera_follow_work_at(col - 0x1d0).f_21c = 0;
    camera_follow_work_at(col - 0x1d0).f_218 = lwu(OV(0x0015ef60));
    camera_follow_work_at(col - 0x1d0).f_204 = static_cast<uint32_t>(frames);
    camera_follow_work_at(col - 0x1d0).f_214 = lwc1(OV(0x00161cdc));
    camera_follow_work_at(col - 0x1d0).f_20c = lwc1(OV(0x00161ce4));
    camera_follow_work_at(col - 0x1d0).f_210 = lwc1(OV(0x00161ce0));
    vec_clear(camera_follow_work_at(w9).v_1e0.ref());
    const uint32_t wa = work(cam);
    camera_follow_work_at(wa).f_268 = 0;
    camera_follow_work_at(wa).f_264 = 0;
    hero_view().pos.copy_to_ee(camera_follow_work_at(wa).previous_target.ee_addr());
    hero_view().pos.copy_to_ee(camera_follow_work_at(wa).v_250.ee_addr());
    if (camera_at(cam).switch_state == 2) {
        cam0_from_transition(cam);
        camera_at(cam).v_40.copy_from_ee(cam);
        if (camera_view().previous_camera().type == 7 && hero_view().half_30c.as<int16_t>() == 0) camera_follow_work_at(w8).blend = 0;
        else camera_follow_work_at(tm - 0x20).blend = static_cast<uint32_t>(frame_scale_i(lw(OV(0x00161d24))));
    } else {
        cam0_reset_target(cam);
        cam0_place(1);
    }
    vec3_sub(camera_follow_work_at(off - 0x130).offset.ref(), camera_at(cam).position.ref(), camera_follow_work_at(t - 0x40).height_point.ref());
    camera_follow_work_at(off - 0x130).offset_spring.copy_from_ee(camera_follow_work_at(off - 0x130).offset.ee_addr());
    camera_follow_work_at(w).position.copy_from_ee(camera_at(cam).position.ee_addr());
    camera_follow_work_at(col - 0x1d0).v_1f0.copy_from_ee(camera_at(cam).position.ee_addr());
    alignas(16) Vec4 a, b;
    vec3_scale(a, hero_view().up.ref(), vec3_dot(camera_follow_work_at(off - 0x130).offset.ref(), hero_view().up.ref()));
    vec3_sub(b, camera_follow_work_at(off - 0x130).offset.ref(), a);
    const float d = camera_follow_work_at(off - 0x130).distance - vec3_length(b);
    camera_follow_work_at(col - 0x1d0).pull_in = d;
    if (d < u2f(0xbdcccccdu)) camera_follow_work_at(col - 0x1d0).f_20a = 1;
    camera_follow_work_at(tm - 0x20).f_28 = camera_follow_work_at(off - 0x130).distance_up;
    camera_follow_work_at(tm - 0x20).f_24 = camera_follow_work_at(t - 0x40).height;
    camera_at(cam).request = 0;
}

// orig: 0x002e46b8 — carry the camera and its target block along with the hero's motion
// (0x13f490); the height spring follows the hero (0x13f49c) unless on a lift (class 0x22d,
// for 30 frames); while swinging (states 0xb / 0xc) also the across-facing offset.
void cam0_follow_motion(uint32_t cam) {
    const uint32_t w = work(cam), t = w + 0x40;
    const Vec4 dv = hero_view().vec_140.ref();
    vec3_add(camera_at(cam).position.ref(), dv, camera_at(cam).position.ref());
    vec3_add(camera_follow_work_at(w).v_a0.ref(), dv, camera_follow_work_at(w).v_a0.ref());
    vec3_add(camera_follow_work_at(t - 0x40).target.ref(), dv, camera_follow_work_at(t - 0x40).target.ref());
    vec3_add(camera_follow_work_at(w).look_point.ref(), dv, camera_follow_work_at(w).look_point.ref());
    vec3_add(camera_follow_work_at(w).position.ref(), dv, camera_follow_work_at(w).position.ref());
    if (hero_view().half_308 == 0) {
        const uint32_t plat = hero_view().word_2fc.as<uint32_t>();
        if (plat == 0 || lh(plat + 0xa6) != 0x22d || frame_scale_i(0x1e) < camera_view().frames) camera_follow_work_at(work(cam)).f_1c8 = hero_view().vec_140.w;
    }
    if (static_cast<uint32_t>(hero_view().state - 0xb) < 2u) {
        const uint32_t w3 = work(cam);
        alignas(16) Vec4 side, a, b;
        camera_follow_work_at(w3).mode = 0;
        vec3_scale(side, camera_view().v_166e90.ref(), camera_view().f_166eb4);
        vec3_scale(a, camera_view().facing.ref(), vec3_dot(camera_view().facing.ref(), dv));
        vec3_sub(a, dv, a);
        vec3_sub(side, side, a);
        vec3_add(camera_at(cam).position.ref(), side, camera_at(cam).position.ref());
        vec3_add(camera_follow_work_at(t - 0x40).v_a0.ref(), side, camera_follow_work_at(t - 0x40).v_a0.ref());
        vec3_add(camera_follow_work_at(t - 0x40).target.ref(), side, camera_follow_work_at(t - 0x40).target.ref());
        vec3_add(camera_follow_work_at(t - 0x40).look_point.ref(), side, camera_follow_work_at(t - 0x40).look_point.ref());
        vec3_add(camera_follow_work_at(w3).position.ref(), side, camera_follow_work_at(w3).position.ref());
        (void)b;
    }
}

// orig: 0x002e48a0 — the facing component of the point h up from the hero, along 0x166e40.
void cam0_along_facing(Vec4& out, float h) {
    alignas(16) Vec4 p;
    vec3_scale(p, camera_view().axis.ref(), h);
    vec3_add(p, p, hero_view().pos.ref());
    vec3_scale(out, camera_view().facing.ref(), vec3_dot(camera_view().facing.ref(), p));
}

// orig: 0x002e4580 — the angle of the point h above the hero from the camera's x row, in the
// plane of its y row (signed by the z row).
float cam0_hero_angle(uint32_t cam, float h) {
    alignas(16) Vec4 p, a, d, b;
    p = hero_view().pos.ref();
    vec3_scale(a, camera_view().axis.ref(), h);
    vec3_add(a, a, p);
    vec3_sub(d, a, camera_at(cam).position.ref());
    vec3_scale(b, camera_at(cam).rows[1].ref(), vec3_dot(d, camera_at(cam).rows[1].ref()));
    vec3_sub(d, d, b);
    const float dot = vec3_dot(d, camera_at(cam).rows[0].ref());
    const float len = vec3_length(d);
    if (len == 0.0f) return 0.0f;
    float r = u2f(0x3fc90fdbu) - asin_f(fpu_div(dot, len));
    if (vec3_dot(d, camera_at(cam).rows[2].ref()) < 0.0f) r = -r;
    return r;
}

// orig: 0x00257e20 — cubic through p1..p2 (Catmull-Rom style weights) at t.
float cubic_interp(float p0, float p1, float p2, float p3, float t) {
    return math::cubic_interp(p0, p1, p2, p3, t);
}

// The setters the camera modes use on the active follow camera (type id 0 only).
// orig: 0x002e8450 — the distance target +0x170 (and +0x188 when `both`), rate +0x178.
void cam0_set_distance(int32_t both, float d, float rate) {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type != 0) return;
    const uint32_t o = work(cam) + 0x130;
    camera_follow_work_at(o - 0x130).f_16c = 1;
    camera_follow_work_at(o - 0x130).f_178 = rate;
    camera_follow_work_at(o - 0x130).f_170 = d;
    if (both != 0) camera_follow_work_at(o - 0x130).f_188 = d;
}
// orig: 0x002e84b8 — the height target +0x17c, rate +0x184.
void cam0_set_height(float h, float rate) {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type != 0) return;
    const uint32_t o = work(cam) + 0x130;
    camera_follow_work_at(o - 0x130).f_184 = rate;
    camera_follow_work_at(o - 0x130).f_16e = 1;
    camera_follow_work_at(o - 0x130).f_17c = h;
}
// orig: (host) the last frame's copy of the active camera's work block (sub_001eb128's), named by the record copy's
// +0x70 (`pw`): true when `pw` names it and the native storage owns it (its fields are then read through the view;
// otherwise at the EE address `pw` holds, as the original)
static bool snapshot_work_owned(uint32_t pw) {
    return cameras_state_native() && pw == camera_view().snapshot_work.ee_key();
}

// orig: 0x002e84f0 — the look height +0xf4 (relative to the last frame's when `rel`), rate +0xf8.
void cam0_set_look_height(int32_t rel, float h, float rate) {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type != 0) return;
    const uint32_t t = work(cam) + 0x40;
    camera_follow_work_at(t - 0x40).f_11a = 1;
    camera_follow_work_at(t - 0x40).look_height_rate = rate;
    if (rel == 0) {
        camera_follow_work_at(t - 0x40).look_height = h;
        return;
    }
    const uint32_t pw = camera_view().f_168fc0;
    camera_follow_work_at(t - 0x40).look_height = (snapshot_work_owned(pw) ? static_cast<float>(camera_view().snapshot_work.height) : lwc1(pw + 0xf0)) + h;
}
// orig: 0x002e8568 — the mode flag +0x10.
void cam0_set_mode(int32_t m) {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type != 0) return;
    camera_follow_work_at(work(cam)).mode = static_cast<uint32_t>(m);
}
// orig: 0x002e8590 L16:0x002ee790 — the spring rates +0x11c / +0x120 (0 keeps the old one). (Also run on level 16 for
// cam0_set_124, which that level does not carry: camera_mods.cpp.)
void cam0_set_rates(float a, float b) {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type != 0) return;
    const uint32_t t = work(cam) + 0x40;
    if (a != 0.0f) camera_follow_work_at(t - 0x40).spring_rate = a;
    if (b != 0.0f) camera_follow_work_at(t - 0x40).spring_rate_2 = b;
}
// orig: 0x002e8620 — the flag +0x226.
void cam0_set_flag226() {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type == 0) camera_follow_work_at(work(cam)).flag_226 = 1;
}
// orig: 0x002e8648 — the flag +0x116.
void cam0_set_flag116() {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type == 0) camera_follow_work_at(work(cam)).flag_116 = 1;
}

// orig: 0x002e86b0 — the signed angle between `dir` and the camera's offset around the up
// axis 0x166e30; when within `limit` (or always when 0) it sets the turn rate +0x1c4 from a
// cubic of angle / (pi / 2). Returns the angle (0 for degenerate input).
float cam0_turn_toward(uint32_t cam, const Vec4& dir, float limit) {
    const uint32_t w = work(cam), s = w + 0x1a8, off = w + 0x130;
    alignas(16) Vec4 a, b, c, x;
    vec3_scale(a, camera_view().axis.ref(), vec3_dot(dir, camera_view().axis.ref()));
    vec3_sub(b, dir, a);
    vec3_scale(a, camera_view().axis.ref(), vec3_dot(camera_follow_work_at(off - 0x130).offset.ref(), camera_view().axis.ref()));
    vec3_sub(c, camera_follow_work_at(off - 0x130).offset.ref(), a);
    const float dot = vec3_dot(b, c);
    float l = vec3_length(b);
    if (l == 0.0f) return 0.0f;
    l = l * vec3_length(c);
    if (l == 0.0f) return 0.0f;
    float sgn = -1.0f;
    const float ang = u2f(0x3fc90fdbu) - asin_f(fpu_div(dot, l));
    vec3_cross_ba(x, b, camera_view().axis.ref());
    if (0.0f <= vec3_dot(x, c)) sgn = 1.0f;
    const float r = angle_sub(u2f(0x40490fdbu), ang);
    if (limit != 0.0f && limit < abs_f(r)) return r;
    float k = fpu_div(r, u2f(0x3fc90fdbu));
    if (1.0f < k) k = 1.0f;
    camera_follow_work_at(s - 0x1a8).scripted_yaw = cubic_interp(-1.0f, 0.0f, 1.0f, 0.0f, k) * sgn;
    return r;
}
// orig: 0x002e88c8 — cam0_turn_toward the direction from the target to `pos`.
float cam0_turn_toward_point(uint32_t cam, uint32_t pos, float limit) {
    alignas(16) Vec4 d;
    vec3_sub(d, V(pos), camera_follow_work_at(work(cam)).target.ref());
    return cam0_turn_toward(cam, d, limit);
}
// orig: 0x002e8918 — set the turn speed +0x1bc (unless 0) and turn toward the direction `dir`.
void cam0_turn_dir(uint32_t dir, float speed, float limit) {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type != 0 || speed == 0.0f) return;
    camera_follow_work_at(work(cam)).turn_speed = speed;
    cam0_turn_toward(cam, V(dir), limit);
}
// orig: 0x002e8970 — set the turn speed +0x1bc and turn toward the point `pos`.
void cam0_turn_point(uint32_t pos, float speed, float limit) {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type != 0) return;
    camera_follow_work_at(work(cam)).turn_speed = speed;
    cam0_turn_toward_point(cam, pos, limit);
}
// on a shape's row: cam0_turn_toward_point's read of the point (vec3_sub's V(pos)) through the read API
// orig: 0x002e8970
void cam0_turn_point_shape(uint32_t pos, float speed, float limit) {
    const uint32_t cam = camera_view().active;
    if (camera_at(cam).type != 0) return;
    camera_follow_work_at(work(cam)).turn_speed = speed;
    alignas(16) Vec4 d;
    vec3_sub(d, lvd::shape_row(pos), camera_follow_work_at(work(cam)).target.ref());
    cam0_turn_toward(cam, d, limit);
}
// orig: 0x002e8378 — empty in this build (stack frame only).
void cam0_nop_d(uint32_t) {}

// orig: (helper) jalr to the per-frame camera hook *(0x167010): the levels' own hooks (Aridia's 0x2fa710: the look height from the
// float 0x16760c; Eudora's 0x2f0448, set by 0x2f0410: its camera's look height follows a value)
void cam0_hook_call(uint32_t fn) {
    // Aridia's and Eudora's own copies of the look-height hook: the port of every level's copy (kerwan_camera.cpp)
    if (on_camera_level(ARIDIA) && fn == L2_ADDR(0x002fa710)) {
        cam0_level_hook(0);
        return;
    }
    if (on_camera_level(EUDORA) && fn == L4_ADDR(0x002f0448)) {
        cam0_level_hook(0);
        return;
    }
    if (on_camera_level(ORXON) && orxon_camera_hook_call(fn)) return;  // (level 10's own: 0x2f4b18)
    if (on_camera_level(POKITARU) && pokitaru_camera_hook_call(fn)) return;  // (level 11's own: 0x327a90)
    if (on_camera_level(HOVEN) && hoven_camera_hook_call(fn)) return;  // (level 12's own: 0x3148f0)
    if (on_camera_level(GEMLIK) && gemlik_camera_hook_call(fn)) return;  // (level 13's own: 0x316b48)
    if (on_camera_level(OLTANIS) && oltanis_camera_hook_call(fn)) return;  // (level 14's own: 0x3131e0)
    if (on_camera_level(QUARTU) && quartu_camera_hook_call(fn)) return;  // (level 15's own: 0x2f6980)
    if (on_camera_level(KALEBO) && kalebo_camera_hook_call(fn)) return;  // (level 16's own: 0x2f3a88)
    if (on_camera_level(VELDIN_ORBIT) && veldin_orbit_camera_hook_call(fn)) return;  // (level 17's own: 0x2fff38)
    if (on_camera_level(VELDIN_FINALE) && veldin_finale_camera_hook_call(fn)) return;  // (level 18's own: 0x305318)
    if (on_camera_level(GASPAR) && gaspar_camera_hook_call(fn)) return;  // (level 9's own: 0x314220)
    if (on_camera_level(UMBRIS) && umbris_camera_hook_call(fn)) return;  // (level 7's own: 0x328090)
    if (on_camera_level(BLARG) && blarg_camera_hook_call(fn)) return;  // (level 6's own: 0x3147b0)
    if (on_camera_level(RILGAR) && rilgar_camera_hook_call(fn)) return;  // (Rilgar's own: 0x328f80)
    if (on_camera_level(KERWAN) && fn == L3_ADDR(0x002eb408)) {  // (Kerwan's own: kerwan_camera.cpp)
        cam0_level_hook(0);
        return;
    }
    TODO_PORT(fn, "camera mode hook")();
}

// orig: 0x002e6000 — the follow camera's per-frame mode choices by the hero's state: the
// distance / height / look targets for swinging, ladders, gadgets and vehicles, the turn
// toward a pushed object, the hook *(0x167010), the "something interesting nearby" flag
// +0x230, and the slow-down when the ground keeps changing (0x161d94).
void cam0_modes(uint32_t cam) {
    player_parts_need(kPartPad);
    const uint32_t w = work(cam), p = w + 0x220;
    int32_t ladder = 0;
    if (hero_view().word_2284 == 0xd && camera_follow_work_at(p - 0x220).state != 0x14d) {
        const float a = angle_add(hero_view().float_4e4, u2f(0x40490fdbu));
        alignas(16) float d[4] = {0.0f, 0.0f, 0.0f, 0.0f};  // (w: stack garbage in the original, unused)
        d[0] = cos_vu(a);
        d[1] = sin_vu(a);
        d[2] = 0.0f;
        // 0x2e8918 with the direction on the stack
        const uint32_t c = camera_view().active;
        if (camera_at(c).type == 0 && u2f(0x3e567750u) != 0.0f) {
            camera_follow_work_at(work(c)).turn_speed = u2f(0x3e567750u);
            const Vec4 dv = Vec4{d[0], d[1], d[2], d[3]};
            cam0_turn_toward(c, dv, d[2]);
        }
        cam0_set_flag116();
    }
    if (hero_view().substate == 0x11) {
        camera_follow_work_at(work(cam)).height = 0.25f;
        cam0_set_height(0.5f, u2f(0x3b449ba6u));
    }
    if (hero_view().substate == 5) {
        ladder = 1;
        camera_follow_work_at(work(cam)).height = 0.25f;
        cam0_set_height(hero_view().form == 1 ? 1.5f : 2.5f, u2f(0x3b449ba6u));
    }
    if (hero_view().substate == 0x10) camera_follow_work_at(work(cam)).height = 0.25f;
    if (hero_view().form == 1) {
        if (camera_follow_work_at(p - 0x220).pitch_state == 0) {
            const uint32_t t = work(cam) + 0x40;
            cam0_set_distance(1, 3.0f, u2f(0x3b449ba6u));
            if (ladder == 0) {
                camera_follow_work_at(t - 0x40).height = 1.0f;
                cam0_set_height(1.0f, u2f(0x3b449ba6u));
            }
        }
        camera_follow_work_at(work(cam)).f_20c = u2f(0x3f19999au);
    }
    if (hero_view().form == 2) {
        if (camera_follow_work_at(p - 0x220).state < 2) {
            cam0_set_look_height(0, lwc1(OV(0x00161d98)), u2f(0x3ba3d70au));
            cam0_set_distance(1, lwc1(OV(0x00161d9c)), u2f(0x3b449ba6u));
            cam0_set_height(lwc1(OV(0x00161da0)), u2f(0x3b449ba6u));
        }
        cam0_set_flag226();
        const uint32_t col = work(cam) + 0x1d0;
        camera_follow_work_at(col - 0x1d0).f_20c = lwc1(OV(0x00161da8));
        camera_follow_work_at(col - 0x1d0).f_214 = lwc1(OV(0x00161da4));
    }
    if (hero_view().holds_2 != 0 && hero_view().substate != 0xf) {
        cam0_set_mode(0);
        cam0_set_flag116();
        cam0_set_rates(u2f(0x3d23d70au), u2f(0x3e4ccccdu));
    }
    if (camera_view().follow_hook != 0) cam0_hook_call(camera_view().follow_hook);
    const uint32_t obj = camera_view().f_166edc;
    if (obj == 0 || !(camera_follow_work_at(p - 0x220).state < 2)) {
        camera_follow_work_at(p - 0x220).state = 0;
    } else if (static_cast<int8_t>(lbu(obj + 0x20)) < 0) {
        camera_view().f_166edc = 0;
        camera_follow_work_at(p - 0x220).state = 0;
    } else {
        if (0.3f <= abs_f(lwc1(0x0013ca40)) || u2f(0x3e99999au) <= abs_f(lwc1(0x0013ca44))) camera_view().f_166ee0 = 0;
        camera_view().f_166ee0 = camera_view().f_166ee0.as<uint32_t>() + 1;
        if (frame_scale_i(0x190) < camera_view().f_166ee0) camera_view().f_166ee0 = static_cast<uint32_t>(frame_scale_i(0x190));
        float f = int_to_float(camera_view().f_166ee0);
        f = fpu_div(f, int_to_float(frame_scale_i(0x190)));
        cam0_turn_point(camera_view().f_166edc + 0x10, f * u2f(0x3e567750u), 0.0f);
        camera_follow_work_at(p - 0x220).state = 0;
    }
    const int32_t n = mobys_in_sphere_v(hero_view().pos.ref(), 15.0f, 1, hero_view().moby, nullptr);
    for (int32_t i = 0; i < n; ++i) {
        const uint32_t pv = moby_pvar_word0(coll_hit_list_at(i));
        if (pv == 0) continue;
        if (static_cast<float>(lbu(pv + 0xd)) == 0.0f) continue;
        camera_follow_work_at(p - 0x220).state = 1;
        break;
    }
    if (hero_view().state == 0x81 && (lw(0x0013cae0) & 3) != 0) {
        cam0_set_mode(0);
        cam0_set_flag116();
        cam0_set_rates(u2f(0x3d23d70au), u2f(0x3e4ccccdu));
        const uint32_t w2 = work(cam);
        camera_follow_work_at(w2).f_14 = 0;
        camera_follow_work_at(w2).f_16 = 0;
        camera_follow_work_at(w2).f_12 = 0;
        return;
    }
    if (lw(OV(0x00161d94)) == 0) return;
    const uint32_t w3 = work(cam);
    float sum = 0.0f;
    for (uint32_t i = 0; i < 4; ++i) sum = sum + angle_dist(camera_view().hero_headings[i], camera_view().hero_headings[i + 1]);
    sum = sum * 0.25f;
    float r = sum * 5.0f;
    if (1.0f < r) r = 1.0f;
    r = 1.0f - r;
#if defined(__WIIU__)
    int16_t& slow = ee_ref<int16_t>(camera_follow_work_at(w3).f_12.ee_addr());
    int16_t& rest = ee_ref<int16_t>(camera_follow_work_at(w3).f_14.ee_addr());
#else
    int16_t& slow = *static_cast<int16_t*>(ee_ram_ptr(camera_follow_work_at(w3).f_12.ee_addr()));
    int16_t& rest = *static_cast<int16_t*>(ee_ram_ptr(camera_follow_work_at(w3).f_14.ee_addr()));
#endif
    if (r < lwc1(OV(0x00161d84))) camera_follow_work_at(w3).f_12 = static_cast<uint32_t>(frame_scale_i(0x20));
    if (camera_follow_work_at(w3).f_12 != 0) {
        if (timer_tick_i16(slow) != 0) camera_follow_work_at(w3).f_14 = static_cast<uint32_t>(frame_scale_i(0x2d));
        cam0_set_flag116();
        const int16_t k = static_cast<int16_t>(camera_follow_work_at(w3).f_16.as<uint16_t>() + 1);
        camera_follow_work_at(w3).f_16 = static_cast<uint16_t>(k);
        if (frame_scale_i(0x1e) < k) camera_follow_work_at(w3).f_16 = static_cast<uint32_t>(frame_scale_i(0x1e));
        float f = int_to_float(camera_follow_work_at(w3).f_16);
        f = fpu_div(f, int_to_float(frame_scale_i(0x1e)));
        cam0_set_rates((lwc1(OV(0x00161d88)) - u2f(0x3c75c28fu)) * f + u2f(0x3c75c28fu), u2f(0x3e4ccccdu));
        swc1(OV(0x0015ef40), 0.0f);
        return;
    }
    if (camera_follow_work_at(w3).f_14 == 0) {
        camera_follow_work_at(w3).f_16 = 0;
        swc1(OV(0x0015ef40), 0.75f);
        return;
    }
    timer_tick_i16(rest);
    float f = int_to_float(camera_follow_work_at(w3).f_14);
    f = fpu_div(f, int_to_float(frame_scale_i(0x2d)));
    swc1(OV(0x0015ef40), f * -0.75f + 0.75f);
    camera_follow_work_at(w3).f_16 = 0;
}

// orig: 0x002e4930 — the target kind T+0xc4 (previous one +0xc5) by the hero's state:
// 1 hang / swing, 2 / 4 ledges, 3 / 5 / 6 / 8 swimming and wall states, 9 / 10 the grind;
// each change starts its blend (frames T+0xc6, step T+0xc8) and, for some, a lead along
// the facing (T+0xd0, T+0x30).
void cam0_target_kind(uint32_t cam) {
    const uint32_t w = work(cam), t = w + 0x40;
    const int32_t st = hero_view().substate;
    auto blend = [&](int32_t frames) {  // 0x2e4fa8
        camera_follow_work_at(t - 0x40).f_106 = static_cast<uint32_t>(frames);
        camera_follow_work_at(t - 0x40).f_108 = fpu_div(1.0f, int_to_float(static_cast<int16_t>(frames)));
    };
    auto blend_fs = [&](uint32_t gp_word) { blend(frame_scale_i(lw(gp_word))); };
    auto set = [&](uint32_t from, uint32_t to) {
        camera_follow_work_at(t - 0x40).f_105 = from;
        camera_follow_work_at(t - 0x40).f_104 = to;
    };
    auto lead = [&](float f) {  // 0x2e4be4 / 0x2e4d58
        cam0_along_facing(camera_follow_work_at(t - 0x40).v_70.ref(), f);
        camera_follow_work_at(t - 0x40).v_60.copy_from_ee(camera_follow_work_at(t - 0x40).v_50.ee_addr());
    };
    auto lead_kind = [&](uint32_t lead_frames_gp, uint32_t lead_gp) {  // kinds 3 / 5 / 6
        const int32_t v = frame_scale_i(lw(lead_frames_gp));
        camera_follow_work_at(t - 0x40).f_114 = static_cast<uint32_t>(v);
        camera_follow_work_at(t - 0x40).f_10c = fpu_div(1.0f, int_to_float(static_cast<int16_t>(v)));
        const uint16_t v2 = lhu(lead_gp == OV(0x00161d68) ? OV(0x00161d60u) : OV(0x00161d50u));
        camera_follow_work_at(t - 0x40).f_106 = v2;
        const float s = fpu_div(1.0f, int_to_float(static_cast<int16_t>(v2)));
        camera_follow_work_at(t - 0x40).f_117 = 0;
        camera_follow_work_at(t - 0x40).f_110 = lwc1(lead_gp);
        camera_follow_work_at(t - 0x40).f_108 = s;
        lead(lwc1(lead_gp));
    };
    const uint32_t k = camera_follow_work_at(t - 0x40).f_104;
    if (k == 0) {
        if (st == 2) {
            set(0, 1);
            blend(lhu(OV(0x00161d3c)));
            return;
        }
        const int32_t hs = hero_view().state;
        const bool still = camera_view().f_166eec.as<float>() == 0.0f;
        if (hs == 0xf && still) {
            set(0, 3);
            lead_kind(OV(0x00161d4c), OV(0x00161d58));
            return;
        }
        if (hs == 0xc && still) {
            set(camera_follow_work_at(t - 0x40).f_104, 8);
            blend(lhu(OV(0x00161d60)));
            return;
        }
        if (hs == 0xb && still) {
            set(camera_follow_work_at(t - 0x40).f_104, 6);
            lead_kind(OV(0x00161d40), OV(0x00161d48));
            return;
        }
        if (static_cast<uint32_t>(hs - 0xd) < 2u && still) {
            set(camera_follow_work_at(t - 0x40).f_104, 5);
            lead_kind(OV(0x00161d5c), OV(0x00161d68));
            return;
        }
        if (st == 4 && still) {
            set(camera_follow_work_at(t - 0x40).f_104, 2);
            blend(lhu(OV(0x00161d38)));
        }
        return;
    }
    const int32_t hs = hero_view().state;
    if (k != 9 && k != 1 && hs == 0x14) {
        set(k, 9);
        const int32_t v = frame_scale_i(lw(OV(0x00161d6c)));
        camera_follow_work_at(t - 0x40).f_114 = static_cast<uint32_t>(v);
        const float s = fpu_div(1.0f, int_to_float(static_cast<int16_t>(v)));
        camera_follow_work_at(t - 0x40).f_117 = 0;
        camera_follow_work_at(t - 0x40).f_106 = 0;
        camera_follow_work_at(t - 0x40).f_108 = 1.0f;
        camera_follow_work_at(t - 0x40).f_110 = lwc1(OV(0x00161d7c));
        camera_follow_work_at(t - 0x40).f_10c = s;
        lead(lwc1(OV(0x00161d7c)));
        return;
    }
    if (k - 1 < 2u && st != 4 && st != 2) {
        camera_follow_work_at(t - 0x40).f_104 = 0;
        camera_follow_work_at(t - 0x40).f_108 = 1.0f;
        camera_follow_work_at(t - 0x40).f_106 = 0;
        return;
    }
    if (k == 7) {
        if (hero_view().half_41e == 0) {
            set(k, 6);
            lead_kind(OV(0x00161d40), OV(0x00161d48));
            return;
        }
        if (st == 2) {
            set(k, 1);
            blend_fs(OV(0x00161d54));
            return;
        }
    }
    if (k == 4 && st != 4) {
        set(4, st == 2 ? 1u : 0u);
        blend_fs(OV(0x00161d54));
        return;
    }
    if (k == 3 && hs == 0xb) {
        set(k, 6);
        lead_kind(OV(0x00161d40), OV(0x00161d48));
        return;
    }
    if (k == 5 && hs == 0xc) {
        set(k, 8);
        blend(lhu(OV(0x00161d60)));
        return;
    }
    if (k == 8 && hs != 0xc) {
        set(k, 0);
        blend_fs(OV(0x00161d64));
        return;
    }
    if (k == 6 && hs != 0xb) {
        set(k, 0);
        blend_fs(OV(0x00161d54));
        return;
    }
    if ((k == 3 || k == 5) && st != 4) {
        set(k, 0);
        blend_fs(OV(0x00161d54));
        return;
    }
    auto to_hang = [&] {  // 0x2e4eb8
        set(camera_follow_work_at(t - 0x40).f_104, 1);
        const int32_t v = frame_scale_i(lw(OV(0x00161d54)));
        camera_follow_work_at(t - 0x40).f_106 = static_cast<uint32_t>(v);
        camera_follow_work_at(t - 0x40).f_108 = fpu_div(1.0f, int_to_float(static_cast<int16_t>(v)));
        camera_follow_work_at(work(cam)).blend = static_cast<uint32_t>(frame_scale_i(lw(OV(0x00161d24))));
        camera_at(cam).v_40.copy_from_ee(cam);
    };
    const uint32_t k2 = camera_follow_work_at(t - 0x40).f_104;
    if (k2 == 9) {
        if (st == 2 || !(hero_view().half_30c.as<int16_t>() < frame_scale_i(0x37))) {
            to_hang();
            return;
        }
    }
    if (k2 == 9 || camera_follow_work_at(t - 0x40).f_104 == 0xa) {
        if (camera_follow_work_at(t - 0x40).f_104 == 0xa && (st == 2 || !(hero_view().half_30c.as<int16_t>() < frame_scale_i(0x37)))) {
            to_hang();
            return;
        }
    }
    const uint32_t k3 = camera_follow_work_at(t - 0x40).f_104;
    if (k3 == 9 && hs != 0x14) {
        set(k3, 0xa);
        blend(lhu(OV(0x00161d78)));
        return;
    }
    if (camera_follow_work_at(t - 0x40).f_104 == 0xa) {
#if defined(__WIIU__)
        if (timer_tick_i16(ee_ref<int16_t>(camera_follow_work_at(t - 0x40).f_114.ee_addr())) != 0) {
#else
        if (timer_tick_i16(*static_cast<int16_t*>(ee_ram_ptr(camera_follow_work_at(t - 0x40).f_114.ee_addr()))) != 0) {
#endif
            set(camera_follow_work_at(t - 0x40).f_104, 0);
            blend_fs(OV(0x00161d54));
            return;
        }
    }
    const uint32_t k4 = camera_follow_work_at(t - 0x40).f_104;
    if (k4 == 5 && hs == 0x10) {
        set(k4, 0);
        blend_fs(OV(0x00161d64));
    }
}

// orig: 0x002e4fe8 — the target T (the hero position less its facing component) and the
// facing offset `out` by the target kind: plain, hang (from the point above the hero),
// the blended leads of kinds 3 / 5..7 (ending in 4 / 7 / 10), ledges, and the grind.
void cam0_target_offset(uint32_t cam, Vec4& out) {
    const uint32_t w = work(cam), t = w + 0x40;
    const Vec4 hero = hero_view().pos.ref();
    const Vec4& f = camera_view().facing.ref();
    alignas(16) Vec4 a;
    auto plain = [&] {  // 0x2e555c
        vec3_scale(out, f, vec3_dot(hero, f));
        vec3_sub(camera_follow_work_at(t - 0x40).target.ref(), hero, out);
    };
    if (hero_view().state == 0x77) {
        vec3_scale(out, f, vec3_dot(camera_follow_work_at(t - 0x40).target.ref(), f));
        vec3_sub(camera_follow_work_at(t - 0x40).target.ref(), camera_follow_work_at(t - 0x40).target.ref(), out);
        vec3_scale(out, f, vec3_dot(f, camera_follow_work_at(w).v_a0.ref()));
        camera_follow_work_at(w).v_50.ref() = out;
        if (camera_follow_work_at(t - 0x40).f_104 != 0xb) {
            camera_follow_work_at(t - 0x40).f_104 = 0xb;
            camera_at(cam).v_40.copy_from_ee(cam);
            camera_follow_work_at(work(cam)).blend = static_cast<uint32_t>(frame_scale_i(lw(OV(0x00161d24))));
        }
        return;
    }
    const uint32_t kind = camera_follow_work_at(t - 0x40).f_104;
    switch (kind) {
    case 2: {
        bool to_hang = false;
        if (hero_view().state == 0x11) {
            to_hang = true;
        } else if (hero_view().half_41e != 0 && u2f(0x3e4ccccdu) < hero_view().float_2dc) {
            const float r = cam0_hero_angle(cam, camera_follow_work_at(t - 0x40).height);
            if (r < lwc1(OV(0x00161d10)) || lwc1(OV(0x00161d0c)) < r) to_hang = true;
        }
        if (to_hang) {
            camera_follow_work_at(t - 0x40).f_104 = 1;
            const uint16_t v = lhu(OV(0x00161d3c));
            camera_follow_work_at(t - 0x40).f_106 = v;
            camera_follow_work_at(t - 0x40).f_108 = fpu_div(1.0f, int_to_float(static_cast<int16_t>(v)));
        }
        int32_t keep = 0;
        bool call = true;
        if (hero_view().half_30c.as<int16_t>() != 0 && camera_view().f_166eec.as<float>() == 0.0f) {
            if (hero_view().half_41e == 0 || !(hero_view().word_44c < 0x10)) {
                keep = 1;
                call = false;
            }
        }
        alignas(16) Vec4 p;
        if (call) {
            if (cam0_target_v(p, 1) != 1) keep = 1;
            else if (vec3_dot(p, f) < vec3_length(camera_follow_work_at(t - 0x40).v_50.ref())) keep = 1;
        }
        if (keep == 0) {
            cam0_target_v(p, 1);
            vec3_scale(out, f, vec3_dot(p, f));
            vec3_sub(camera_follow_work_at(t - 0x40).target.ref(), p, out);
            return;
        }
        const float eps = u2f(0x3a83126fu);
        const bool turned = eps < abs_f(camera_view().facing.x - camera_view().v_166e50.x) || eps < abs_f(camera_view().facing.y - camera_view().v_166e50.y) ||
                            eps < abs_f(camera_view().facing.z - camera_view().v_166e50.z);
        if (turned) {
            vec3_scale(out, f, vec3_dot(hero, f));
            vec3_sub(camera_follow_work_at(t - 0x40).target.ref(), hero, out);
        } else {
            out = camera_follow_work_at(t - 0x40).v_50.ref();
            vec3_scale(a, f, vec3_dot(hero, f));
            vec3_sub(camera_follow_work_at(t - 0x40).target.ref(), hero, a);
        }
        return;
    }
    case 3:
    case 5:
    case 6:
    case 7: {
        vec3_lerp(camera_follow_work_at(t - 0x40).v_50.ref(), camera_follow_work_at(t - 0x40).v_70.ref(), camera_follow_work_at(t - 0x40).v_60.ref(), static_cast<float>(camera_follow_work_at(t - 0x40).f_114) * camera_follow_work_at(t - 0x40).f_10c);
        if (camera_follow_work_at(t - 0x40).f_117 == 0 && sphere_collide(camera_at(cam).position.ee_addr(), u2f(0x3e4ccccdu), 0x12, 0) != 0) {
            camera_follow_work_at(t - 0x40).v_70.copy_from_ee(camera_follow_work_at(t - 0x40).v_50.ee_addr());
            camera_follow_work_at(t - 0x40).f_117 = 1;
        }
        out = camera_follow_work_at(t - 0x40).v_50.ref();
        vec3_scale(a, f, vec3_dot(hero, f));
        vec3_sub(camera_follow_work_at(t - 0x40).target.ref(), hero, a);
#if defined(__WIIU__)
        if (timer_tick_i16(ee_ref<int16_t>(camera_follow_work_at(t - 0x40).f_114.ee_addr())) == 0) return;
#else
        if (timer_tick_i16(*static_cast<int16_t*>(ee_ram_ptr(camera_follow_work_at(t - 0x40).f_114.ee_addr()))) == 0) return;
#endif
        const uint32_t k = camera_follow_work_at(t - 0x40).f_104;
        if (k == 9) {
            camera_follow_work_at(t - 0x40).f_104 = 0xa;
            camera_follow_work_at(t - 0x40).f_114 = static_cast<uint32_t>(frame_scale_i(lw(OV(0x00161d6c))));
            camera_follow_work_at(t - 0x40).v_60.copy_from_ee(camera_follow_work_at(t - 0x40).v_50.ee_addr());
            vec3_scale(a, f, camera_follow_work_at(t - 0x40).f_110);
            vec3_sub(camera_follow_work_at(t - 0x40).v_70.ref(), camera_follow_work_at(t - 0x40).v_60.ref(), a);
        } else if (k == 6) {
            camera_follow_work_at(t - 0x40).f_104 = 7;
            camera_follow_work_at(t - 0x40).f_114 = static_cast<uint32_t>(frame_scale_i(lw(OV(0x00161d40))));
            camera_follow_work_at(t - 0x40).v_70.copy_from_ee(camera_follow_work_at(t - 0x40).v_60.ee_addr());
            camera_follow_work_at(t - 0x40).v_60.copy_from_ee(camera_follow_work_at(t - 0x40).v_50.ee_addr());
        } else {
            camera_follow_work_at(t - 0x40).f_104 = 4;
            const uint16_t v = lhu(OV(0x00161d54));
            camera_follow_work_at(t - 0x40).f_106 = v;
            camera_follow_work_at(t - 0x40).f_108 = fpu_div(1.0f, int_to_float(static_cast<int16_t>(v)));
        }
        return;
    }
    case 8:
        out = camera_follow_work_at(t - 0x40).v_50.ref();
        vec3_scale(a, f, vec3_dot(hero, f));
        vec3_sub(camera_follow_work_at(t - 0x40).target.ref(), hero, a);
        return;
    case 9:
    case 10:
        vec3_scale(out, f, vec3_dot(hero, f));
        vec3_sub(camera_follow_work_at(t - 0x40).target.ref(), hero, out);
        vec3_lerp(out, out, camera_follow_work_at(t - 0x40).v_60.ref(), lwc1(OV(0x00161d80)));
        return;
    default:
        plain();
        return;
    }
}

// orig: 0x002e55b8 — spring the vector at `cur` toward `target` (velocities W+0xe0..).
void cam0_spring_vec(uint32_t cam, uint32_t cur, const Vec4& target, float k, float d, float max) {
    const uint32_t w = work(cam);
    swc1(cur, camera_spring(lwc1(cur), target.x, k, d, max, camera_follow_work_at(w).v_e0.ee_addr()));
    swc1(cur + 4, camera_spring(lwc1(cur + 4), target.y, k, d, max, camera_follow_work_at(w).v_e0.y.ee_addr()));
    swc1(cur + 8, camera_spring(lwc1(cur + 8), target.z, k, d, max, camera_follow_work_at(w).v_e0.z.ee_addr()));
}

// orig: 0x002e5678 — the look point for target kind `kind`: `add` plus the hero (kind 1) or
// the target T; returns 0 for kinds 3..7.
int32_t cam0_look_point(uint32_t cam, const Vec4& add, Vec4& out, uint32_t kind) {
    const uint32_t t = work(cam) + 0x40;
    const uint32_t k = kind - 1;
    if (k == 0) {
        vec3_add(out, add, hero_view().pos.ref());
        return 1;
    }
    vec3_add(out, add, camera_follow_work_at(t - 0x40).target.ref());
    return (k < 7 && k >= 2) ? 0 : 1;
}

// orig: 0x002e5730 — spring the look point T+0x90 toward the kind's look point, with the
// rates blended from the previous kind's (0x161d30 / 0x161d34) to the new (0x161d28 / 0x161d2c).
void cam0_look_update(uint32_t cam, const Vec4& add) {
    const uint32_t t = work(cam) + 0x40;
#if defined(__WIIU__)
    if (timer_tick_i16(ee_ref<int16_t>(camera_follow_work_at(work(cam)).f_106.ee_addr())) != 0) camera_follow_work_at(t - 0x40).f_105 = camera_follow_work_at(t - 0x40).f_104;
#else
    if (timer_tick_i16(*static_cast<int16_t*>(ee_ram_ptr(camera_follow_work_at(work(cam)).f_106.ee_addr()))) != 0) camera_follow_work_at(t - 0x40).f_105 = camera_follow_work_at(t - 0x40).f_104;
#endif
    const float b = static_cast<float>(camera_follow_work_at(t - 0x40).f_106) * camera_follow_work_at(t - 0x40).f_108;
    alignas(16) Vec4 p;
    cam0_look_point(cam, add, p, camera_follow_work_at(t - 0x40).f_104);
    const uint32_t k = camera_follow_work_at(t - 0x40).f_104;
    float rk, rd;
    if (k == 3 || k == 5 || k == 6 || k == 7 || k == 1) {
        const float k0 = lwc1(OV(0x00161d30)), d0 = lwc1(OV(0x00161d34));
        rk = k0 + (lwc1(OV(0x00161d28)) - k0) * b;
        rd = d0 + (lwc1(OV(0x00161d2c)) - d0) * b;
    } else {
        rk = lwc1(OV(0x00161d28));
        rd = lwc1(OV(0x00161d2c));
    }
    cam0_spring_vec(cam, camera_follow_work_at(t - 0x40).look_point.ee_addr(), p, rk, rd, 0.0f);
}

// orig: 0x002e5830 — the target block per frame: the target and its facing offset, springs
// for the offset +0xa0 (rates T+0xe4 / T+0xe8 along the facing, T+0xdc / T+0xe0 across),
// the look point, and the height point +0x90 kept clear of floors and ceilings.
void cam0_target_update(uint32_t cam) {
    const uint32_t w = work(cam), t = w + 0x40, off = w + 0x130;
    alignas(16) Vec4 hero, o, f, across, up, p, top, bot, d, m;
    hero = hero_view().pos.ref();
    cam0_target_kind(cam);
    cam0_target_offset(cam, o);
    camera_follow_work_at(w).v_50.ref() = o;
    const Vec4 old = camera_follow_work_at(t - 0x40).target.ref();
    (void)old;
    vec3_scale(f, camera_view().facing.ref(), vec3_dot(camera_view().facing.ref(), camera_follow_work_at(w).v_a0.ref()));
    vec3_sub(across, camera_follow_work_at(w).v_a0.ref(), f);
    f.x = camera_spring(f.x, camera_follow_work_at(t - 0x40).v_50.x, camera_follow_work_at(t - 0x40).f_124, camera_follow_work_at(t - 0x40).f_128, 0.0f, camera_follow_work_at(w).v_c0.ee_addr());
    f.y = camera_spring(f.y, camera_follow_work_at(t - 0x40).v_50.y, camera_follow_work_at(t - 0x40).f_124, camera_follow_work_at(t - 0x40).f_128, 0.0f, camera_follow_work_at(w).v_c0.y.ee_addr());
    f.z = camera_spring(f.z, camera_follow_work_at(t - 0x40).v_50.z, camera_follow_work_at(t - 0x40).f_124, camera_follow_work_at(t - 0x40).f_128, 0.0f, camera_follow_work_at(w).v_c0.z.ee_addr());
    across.x = camera_spring(across.x, camera_follow_work_at(w).target.x, camera_follow_work_at(t - 0x40).spring_rate, camera_follow_work_at(t - 0x40).spring_rate_2, 0.0f, camera_follow_work_at(w).v_b0.ee_addr());
    across.y = camera_spring(across.y, camera_follow_work_at(t - 0x40).target.y, camera_follow_work_at(t - 0x40).spring_rate, camera_follow_work_at(t - 0x40).spring_rate_2, 0.0f, camera_follow_work_at(w).v_b0.y.ee_addr());
    across.z = camera_spring(across.z, camera_follow_work_at(t - 0x40).target.z, camera_follow_work_at(t - 0x40).spring_rate, camera_follow_work_at(t - 0x40).spring_rate_2, 0.0f, camera_follow_work_at(w).v_b0.z.ee_addr());
    vec3_add(camera_follow_work_at(t - 0x40).target.ref(), camera_follow_work_at(t - 0x40).target.ref(), camera_follow_work_at(w).v_50.ref());
    vec3_add(camera_follow_work_at(w).v_a0.ref(), across, f);
    vec3_scale(up, camera_view().axis.ref(), camera_follow_work_at(t - 0x40).height);
#if defined(__WIIU__)
    int16_t& n = ee_ref<int16_t>(camera_follow_work_at(t - 0x40).f_118.ee_addr());
#else
    int16_t& n = *static_cast<int16_t*>(ee_ram_ptr(camera_follow_work_at(t - 0x40).f_118.ee_addr()));
#endif
    if (camera_follow_work_at(t - 0x40).flag_116 != 0) {
        const int16_t v = static_cast<int16_t>(camera_follow_work_at(t - 0x40).f_118.as<uint16_t>() + 1);
        camera_follow_work_at(t - 0x40).f_118 = static_cast<uint16_t>(v);
        if (frame_scale_i(lw(OV(0x00161d20))) < v) camera_follow_work_at(t - 0x40).f_118 = static_cast<uint32_t>(frame_scale_i(lw(OV(0x00161d20))));
    } else {
        timer_tick_i16(n);
        if (camera_follow_work_at(t - 0x40).f_118 < 0) camera_follow_work_at(t - 0x40).f_118 = 0;
    }
    {
        const float fr = int_to_float(frame_scale_i(lw(OV(0x00161d20))));
        vec3_lerp(m, camera_follow_work_at(t - 0x40).target.ref(), camera_follow_work_at(w).v_a0.ref(), fpu_div(static_cast<float>(camera_follow_work_at(t - 0x40).f_118), fr));
        vec3_add(camera_follow_work_at(w).v_80.ref(), up, m);
    }
    cam0_look_update(cam, up);
    const uint32_t mode = hero_view().form;
    vec3_scale(up, camera_view().axis.ref(), mode == 2 ? 3.0f : (mode == 1 ? u2f(0x3ecccccdu) : 0.5f));
    vec3_add(p, hero, up);
    vec3_scale(up, camera_view().axis.ref(), camera_follow_work_at(off - 0x130).distance_up);
    vec3_add(camera_follow_work_at(t - 0x40).height_point.ref(), up, camera_follow_work_at(t - 0x40).target.ref());
    const uint32_t aw = work(camera_view().active);
    const float half = lwc1(OV(0x00161cd8)) + (lwc1(aw + 0x214) * lwc1(aw + 0x20c)) * (lwc1(aw + 0x210) - 1.0f);
    vec3_scale(top, camera_view().axis.ref(), 20.0f);
    vec3_add(top, p, top);
    if (segment_collide_v(p, top, lwu(OV(0x0015ef58)), hero_view().moby, nullptr) != 0) top = coll_hit_point();
    vec3_scale(bot, camera_view().axis.ref(), 20.0f);
    vec3_sub(bot, p, bot);
    if (segment_collide_v(p, bot, lwu(OV(0x0015ef58)), hero_view().moby, nullptr) != 0) bot = coll_hit_point();
    vec3_sub(d, bot, top);
    alignas(16) Vec4 h;
    if (vec3_length(d) < half + half) {
        vec3_add(h, top, bot);
        vec3_scale(h, h, 0.5f);
    } else {
        vec3_sub(d, top, camera_follow_work_at(t - 0x40).target.ref());
        const float room = camera_follow_work_at(off - 0x130).distance_up;
        if (!(vec3_length(d) <= room + half)) {
            if (vec3_dot(bot, camera_view().facing.ref()) < vec3_dot(camera_follow_work_at(t - 0x40).target.ref(), camera_view().facing.ref())) bot = camera_follow_work_at(t - 0x40).target.ref();
            vec3_scale(up, camera_view().axis.ref(), room);
            vec3_add(camera_follow_work_at(t - 0x40).height_point.ref(), up, bot);
            return;
        }
        vec3_scale(h, camera_view().axis.ref(), half);
        vec3_sub(h, top, h);
    }
    camera_follow_work_at(t - 0x40).height_point.ref() = h;
    vec3_sub(d, h, camera_follow_work_at(t - 0x40).target.ref());
    cam0_set_height(vec3_dot(d, camera_view().axis.ref()), u2f(0x3b449ba6u));
}

// orig: 0x001ee318 — is pos inside the camera volume `rec` (+0x10 type, +0x14 index)? 3: box
// (0x1600ec), 5: sphere grown by r (0x1600f4), 6: cylinder (0x1600fc), 7: capsule (0x1600e4).
// orig: (host) the test for a record of type `type`, `idx()` its +0x14 (the EE word or the grid copy's)
template <class Idx>
static int32_t cam_volume_test(const Vec4& pos, int32_t type, Idx idx, float r) {
    const Vec4 p = pos;
    alignas(16) Vec4 d, l;
    if (type == 5) {
        const uint32_t s = lvd::box(lvd::SPHERES, idx());
        const float rad = vec3_length(lvd::shape_row(s)) + r;
        return vec3_distance(p, lvd::shape_row(s + 0x30)) < rad ? 1 : 0;
    }
    if (type == 3) {
        const uint32_t s = lvd::box(lvd::BOXES, idx());
        vec3_sub(d, p, lvd::shape_row(s + 0x30));
        d.w = 0.0f;
        mat3_transform(l, d, lvd::shape_mat(s + 0x40));
        if (!(-1.0f <= l.x) || !(l.x <= 1.0f)) return 0;
        if (!(-1.0f <= l.y) || !(l.y <= 1.0f)) return 0;
        if (!(-1.0f <= l.z)) return 0;
        return l.z <= 1.0f ? 1 : 0;
    }
    if (type == 6) {
        const uint32_t s = lvd::box(lvd::CYLINDERS, idx());
        vec3_sub(d, p, lvd::shape_row(s + 0x30));
        d.w = 0.0f;
        mat3_transform(l, d, lvd::shape_mat(s + 0x40));
        if (!(vec2_length(l) < 1.0f)) return 0;
        if (!(-1.0f <= l.z)) return 0;
        return l.z <= 1.0f ? 1 : 0;
    }
    if (type == 7) {
        const uint32_t s = lvd::volume(idx());
        vec3_sub(d, p, lvd::volume_row(s + 0x30));
        d.w = 0.0f;
        mat3_transform(l, d, lvd::volume_mat(s + 0x40));
        if (vec2_length(l) < 1.0f && -1.0f <= l.z && l.z <= 1.0f) return 1;
        alignas(16) Vec4 c, q;
        Vec4 e = Vec4{0.0f, 0.0f, 1.0f, 1.0f};
        mat3_transform(c, e, lvd::volume_mat(s));
        vec3_add(c, c, lvd::volume_row(s + 0x30));
        vec3_sub(q, p, c);
        if (vec3_length(q) < lvd::volume_f32(s + 0x80)) return 1;
        e = Vec4{0.0f, 0.0f, -1.0f, 1.0f};
        mat3_transform(c, e, lvd::volume_mat(s));
        vec3_add(c, c, lvd::volume_row(s + 0x30));
        vec3_sub(q, p, c);
        return vec3_length(q) < lvd::volume_f32(s + 0x80) ? 1 : 0;
    }
    return 0;
}

int32_t cam_volume_contains(const Vec4& pos, uint32_t rec, float r) {
    return cam_volume_test(pos, lw(rec + 0x10), [rec] { return lw(rec + 0x14); }, r);
}

// orig: (host) 0x1ee1b0's walk of the grid on EE memory for the cell (x, y) (its bounds tested by the caller)
static uint32_t cam_volume_walk_ee(const Vec4& p, float r, int32_t x, int32_t y) {
    const uint32_t tab = lvd::cam_volume_grid();
    const uint32_t off = lwu(tab + static_cast<uint32_t>(y * 64 + x) * 4);
    if (off == 0) return 0;
    const uint32_t list = off + tab;
    for (int32_t i = 0; i < lw(list); ++i) {
        const uint32_t e = list + 0x10 + static_cast<uint32_t>(i) * 0x30;
        alignas(16) Vec4 d;
        vec3_sub(d, V(e), p);
        const float rad = lwc1(e + 0xc);
        d.w = 1.0f;
        if (vec2_length(d) < rad + r && cam_volume_contains(p, e, r) != 0) return e;
    }
    return 0;
}

// The original's bound is x and y below 0x41, so x = 64 or y = 64 passes it: for y = 64 (and x = 64, y = 63) the cell index
// is past the 64 x 64 table and its word is one of the bytes that follow the table, taken as a list's offset. The original
// walks whatever lies there as records: a count of up to two billion from those bytes, records through RAM's mirrors,
// shape indices of no shape. Where that walk reaches an address with no memory the interpreter reads 0 and walks on; the port's read
// throws and the game would stop. The port answers 0 (no record) there; every walk that ends without such a read gives the
// same answer as before. The copy's walk sends these cells here too (it never holds them).
static uint32_t cam_volume_find_ee(const Vec4& p, float r, int32_t x, int32_t y) {
    if (y * 64 + x < 64 * 64) return cam_volume_walk_ee(p, r, x, y);
    try {
        return cam_volume_walk_ee(p, r, x, y);
    } catch (const std::exception&) {  // (an EE read the port cannot resolve: an unmapped address, or 0)
        return 0;
    }
}

// orig: (host) 0x1ee1b0's walk on the grid's copy: the same records in the same order, the same tests (the record's centre
// and radius as their bits); a cell the copy does not hold: EE memory. `Check`: each value compared with EE
// memory, `*bad` set on a difference
template <bool Check>
static uint32_t cam_volume_find_copy(const CamGridCopy& c, const Vec4& p, float r, int32_t x, int32_t y, bool* bad) {
    const uint32_t tab = c.grid();
    const int32_t cell = y * 64 + x;
    auto chk = [&](uint32_t a, uint32_t v) {
        if constexpr (Check) {
            const uint32_t e = lwu(a);
            if (e != v) {
                ld_grids_differs("camera-volume grid", tab, a, v, e);
                *bad = true;
            }
        }
    };
    chk(tab + static_cast<uint32_t>(cell) * 4, c.word(cell));
    if (c.word(cell) == 0) return 0;
    const int32_t li = c.list_of(cell);
    if (li < 0) return cam_volume_find_ee(p, r, x, y);
    const CamGridCopy::List& L = c.list(li);
    chk(L.ee, static_cast<uint32_t>(L.count));
    for (int32_t i = 0; i < L.count; ++i) {
        const uint32_t e = L.ee + 0x10 + static_cast<uint32_t>(i) * 0x30;
        const CamGridCopy::Record& R = c.record(L, i);
        if constexpr (Check) {
            for (uint32_t k = 0; k < 4; ++k) chk(e + k * 4, R.w[k]);
            chk(e + 0x10, static_cast<uint32_t>(R.type));
            chk(e + 0x14, static_cast<uint32_t>(R.index));
        }
        const Vec4 rv{u2f(R.w[0]), u2f(R.w[1]), u2f(R.w[2]), u2f(R.w[3])};
        alignas(16) Vec4 d;
        vec3_sub(d, rv, p);
        const float rad = u2f(R.w[3]);
        d.w = 1.0f;
        if (vec2_length(d) < rad + r && cam_volume_test(p, R.type, [&R] { return R.index; }, r) != 0) return e;
    }
    return 0;
}

// orig: 0x001ee1b0 — the camera volume record (0x30 each, in the 64 x 64 grid of 16-unit
// cells at *(0x15ef80)) that contains pos (grown by r), or 0.
uint32_t cam_volume_find(const Vec4& pos, float r) {
    const Vec4 p = pos;
    const int32_t x = float_to_int(p.x * 0.0625f);
    const int32_t y = float_to_int(p.y * 0.0625f);
    if (x < 0 || y < 0 || !(x < 0x41) || !(y < 0x41)) {
        debug_printf_stub();
        return 0;
    }
    if (!ld_grids_native()) return cam_volume_find_ee(p, r, x, y);
    const uint32_t tab = lvd::cam_volume_grid();
    std::shared_ptr<const CamGridCopy> c = ld_grids_cam(tab);
    if (c == nullptr) return cam_volume_find_ee(p, r, x, y);
    if (!ld_grids_check()) return cam_volume_find_copy<false>(*c, p, r, x, y, nullptr);
    bool bad = false;
    uint32_t e = cam_volume_find_copy<true>(*c, p, r, x, y, &bad);
    if (bad) {  // (a copy that differs from EE memory: parsed again and walked again; a second difference is the parse's error)
        c = ld_grids_cam_stale(tab, false);
        if (c == nullptr) return cam_volume_find_ee(p, r, x, y);
        bad = false;
        e = cam_volume_find_copy<true>(*c, p, r, x, y, &bad);
        if (bad) ld_grids_cam_stale(tab, true);
    }
    return e;
}

// orig: 0x002e4290 — is pos inside a camera volume?
int32_t cam0_in_volume(const Vec4& pos) { return cam_volume_find(pos, 0.0f) != 0 ? 1 : 0; }

// orig: 0x002e4180 — push pos out of the sphere volume around it (r larger): 0x173e70 the
// pushed-out point, 0x173e60 the surface point. Returns 1 when inside one.
int32_t cam0_volume_push(const Vec4& pos, float r) {
    const Vec4 p = pos;
    const uint32_t e = cam_volume_find(p, r);
    if (e == 0) return 0;
    const uint32_t s = lvd::box(lvd::SPHERES, lw(e + 0x14));
    alignas(16) Vec4 d;
    vec3_sub(d, pos, lvd::shape_row(s + 0x30));
    const float rad = vec3_length(lvd::shape_row(s));
    const float k = fpu_div(1.0f, vec3_length(d));
    Vec4 pushed = coll_hit_pushed(), point = coll_hit_point();
    vec3_scale(pushed, d, (rad + r) * k);
    vec3_scale(point, d, rad * k);
    vec3_add(pushed, pushed, lvd::shape_row(s + 0x30));
    vec3_add(point, point, lvd::shape_row(s + 0x30));
    coll_hit_set_pushed(pushed);
    coll_hit_set_point(point);
    return 1;
}

namespace {
// orig: (helper) the collision half-size of the active camera: 0x161cd8 + its zoom terms
float cam_radius() {
    const uint32_t aw = work(camera_view().active);
    return lwc1(OV(0x00161cd8)) + (lwc1(aw + 0x214) * lwc1(aw + 0x20c)) * (lwc1(aw + 0x210) - 1.0f);
}
}  // namespace

// orig: 0x002e7138 — the camera offset W+0x130 toward the collision-free point `pos`; the
// pull-in W+0x200 follows (kept at least 0x161cc8 out). `hit_volume` / `hit_wall` from the
// probe; returns 1 when the camera had to come in.
int32_t cam0_apply_probe(uint32_t cam, const Vec4& pos, int32_t hit_volume, int32_t hit_wall) {
    player_parts_need(kPartPad);
    const uint32_t w = work(cam), off = w + 0x130, col = w + 0x1d0, t = w + 0x40;
    const float before = vec3_length(camera_follow_work_at(off - 0x130).offset.ref());
    vec3_sub(camera_follow_work_at(off - 0x130).offset.ref(), pos, camera_follow_work_at(w).height_point.ref());
    if (camera_follow_work_at(col - 0x1d0).wall_side != 0) {
        vec3_set_length(camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).distance - camera_follow_work_at(col - 0x1d0).pull_in);
        return hit_wall;
    }
    float len = vec3_length(camera_follow_work_at(off - 0x130).offset.ref());
    if (hero_view().form != 2 && u2f(0x3d4ccccdu) < abs_f(lwc1(0x0013ca40)) && hit_wall != 0) {
        const float s = lwc1(OV(0x00161cb8)) * lwc1(0x0015ed60);
        len = len - s;
        camera_follow_work_at(col - 0x1d0).f_204 = static_cast<uint32_t>(frame_scale_i(0x884));
    }
    const float min = lwc1(OV(0x00161cc8));
    if (hit_volume == 0 && hero_view().substate != 2 && before < len) {
        vec3_scale(camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).offset.ref(), fpu_div(before, len));
        camera_follow_work_at(col - 0x1d0).pull_in = camera_follow_work_at(off - 0x130).distance - before;
        return hit_wall;
    }
    if (len < min) {
        if (len <= u2f(0x38d1b717u)) vec3_set_length(camera_follow_work_at(off - 0x130).offset.ref(), V(camera_follow_work_at(t - 0x40).hero_moby + 0xc0), -min);
        else vec3_scale(camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).offset.ref(), fpu_div(min, len));
        len = lwc1(OV(0x00161cc8));
    }
    camera_follow_work_at(col - 0x1d0).pull_in = camera_follow_work_at(off - 0x130).distance - len;
    return 1;
}

// orig: 0x002e7318 — probe the camera position (target point + offset) out of volumes and
// walls, up to three times; the side the wall is on goes to W+0x208 (1 / -1 / 0).
int32_t cam0_probe(uint32_t cam) {
    const uint32_t w = work(cam), col = w + 0x1d0, off = w + 0x130, t = w + 0x40;
    int32_t hit_volume = 0, hit_wall = 0;
    alignas(16) Vec4 p, d;
    vec3_add(p, camera_follow_work_at(w).height_point.ref(), camera_follow_work_at(off - 0x130).offset.ref());
    camera_follow_work_at(col - 0x1d0).wall_side = 2;
    const uint32_t mask = camera_follow_work_at(col - 0x1d0).f_218;
    const float r = cam_radius();
    for (int32_t i = 0; i < 3; ++i) {
        if (cam0_volume_push(p, r) != 0) {
            hit_volume = 1;
        } else if (sphere_collide_v(p, r, mask, camera_view().f_166ed4.as<uint32_t>()) != 0) {
            hit_wall = 1;
        } else {
            break;
        }
        if (camera_follow_work_at(col - 0x1d0).wall_side != 0) {
            vec3_sub(d, coll_hit_point(), p);
            vec3_set_length(d, d, 1.0f);
            const float f = vec3_dot(camera_view().facing.ref(), d);
            if (0.75f < f) camera_follow_work_at(col - 0x1d0).wall_side = 1;
            else if (f < -0.75f) camera_follow_work_at(col - 0x1d0).wall_side = 0xffff;
            else camera_follow_work_at(col - 0x1d0).wall_side = 0;
        }
        p = coll_hit_pushed();
    }
    const int32_t r2 = cam0_apply_probe(cam, p, hit_volume, hit_wall);
    vec3_add(camera_follow_work_at(col - 0x1d0).v_1f0.ref(), camera_follow_work_at(t - 0x40).height_point.ref(), camera_follow_work_at(off - 0x130).offset.ref());
    if (camera_follow_work_at(col - 0x1d0).wall_side == 2) camera_follow_work_at(col - 0x1d0).wall_side = 0;
    return r2;
}

// orig: 0x002e7520 — returns 0 in this build.
int32_t cam0_probe_none(uint32_t) { return 0; }

// orig: 0x002e7530 — move `a` by `dist` along (a - b), then out = (the point `back` from the
// look point W+0x90 toward it) - c.
void cam0_slide_step(uint32_t cam, Vec4& out, Vec4& a, const Vec4& b, const Vec4& c, float dist, float back) {
    const uint32_t w = work(cam);
    alignas(16) Vec4 d, e, f;
    vec3_sub(d, a, b);
    vec3_set_length(e, d, dist);
    vec3_add(a, a, e);
    vec3_sub(f, a, camera_follow_work_at(w).height_point.ref());
    vec3_set_length(f, f, back);
    alignas(16) Vec4 g;
    vec3_add(g, camera_follow_work_at(w).height_point.ref(), f);
    vec3_sub(out, g, c);
}

// orig: 0x002e7618 — slide the probe point pos around the hit (up to three steps) while the
// segment from the look point stays too close to it; returns 1 when it slid.
int32_t cam0_slide(uint32_t cam, Vec4& pos, float back, float r) {
    const uint32_t w = work(cam), off = w + 0x130, col = w + 0x1d0;
    const float rr = cam_radius();
    int32_t slid = 0;
    alignas(16) Vec4 acc, start, hit, push, end, near, step;
    vec_clear(acc);
    start = pos;
    hit = coll_hit_point();
    push = coll_hit_pushed();
    vec3_add(end, camera_follow_work_at(w).height_point.ref(), camera_follow_work_at(off - 0x130).offset.ref());
    auto need = [&](float& gap) {  // the clearance the camera needs at the nearest point
        const float dn = closest_point_on_segment_r(near, hit, camera_follow_work_at(w).height_point.ref(), end, 0.0f);
        const float dl = vec3_distance(camera_follow_work_at(w).height_point.ref(), near);
        const float c0 = lwc1(OV(0x00161cd8));
        const float k = fpu_div(dl, camera_follow_work_at(off - 0x130).distance - camera_follow_work_at(col - 0x1d0).pull_in);
        const float want = (c0 + (rr - c0) * k) * 0.75f;
        gap = want - dn;
        return dn < want;
    };
    float gap;
    if (need(gap)) {
        slid = 1;
        cam0_slide_step(cam, acc, near, hit, start, gap, back);
        pos = push;
        if (sphere_collide_v(pos, r, lwu(OV(0x0015ef5c)), hero_view().moby) != 0) {
            for (int32_t i = 0; i < 2; ++i) {
                vec3_sub(step, start, pos);
                vec3_add(hit, coll_hit_point(), step);
                if (!need(gap)) break;
                cam0_slide_step(cam, step, near, hit, start, gap, back);
                vec3_add(acc, acc, step);
                if (i == 1) break;
                pos = coll_hit_pushed();
                if (sphere_collide_v(pos, r, lwu(OV(0x0015ef5c)), hero_view().moby) == 0) break;
            }
        }
    }
    vec3_add(pos, start, acc);
    return slid;
}

// orig: 0x002e79c8 — for the first probe step: is the hit point (0x173e60) behind the camera
// offset as seen from `pos`?
int32_t cam0_hit_behind(uint32_t cam, int32_t step, const Vec4& pos) {
    if (step != 1) return 0;
    alignas(16) Vec4 d;
    vec3_sub(d, coll_hit_point(), pos);
    return vec3_dot(d, camera_follow_work_at(work(cam)).offset.ref()) < 0.0f ? 1 : 0;
}

// orig: 0x002e7a30 — walk the probe from the look point along the offset in growing steps
// (count from W+0x210); where a wall is hit, slide around it and shorten the offset (and,
// while the stick turns the camera, pull in by 0x161cb8). Returns 1 when it slid.
int32_t cam0_walk_probe(uint32_t cam) {
    player_parts_need(kPartPad);
    const uint32_t w = work(cam), off = w + 0x130, col = w + 0x1d0, t = w + 0x40;
    int32_t slid = 0;
    alignas(16) Vec4 dir, p, s;
    const Vec4 o = camera_follow_work_at(off - 0x130).offset.ref();
    p = camera_follow_work_at(w).height_point.ref();
    float travelled = 0.0f;
    vec3_set_length(dir, o, 1.0f);
    float r = lwc1(OV(0x00161cd8));
    for (int32_t i = 0; i < float_to_int(camera_follow_work_at(col - 0x1d0).f_210 - 1.0f); ++i) {
        if (i > 0 && cam0_in_volume(p) == 0 && sphere_collide_v(p, r, lwu(OV(0x0015ef5c)), hero_view().moby) != 0 &&
            cam0_hit_behind(cam, i, p) == 0) {
            const Vec4 hit = coll_hit_point(), from = p;
            if (cam0_slide(cam, p, travelled, r) != 0) {
                slid = 1;
                if (hero_view().form != 2 && u2f(0x3d4ccccdu) < abs_f(lwc1(0x0013ca40))) {
                    alignas(16) Vec4 d;
                    vec3_sub(d, hit, from);
                    vec3_set_length(d, d, 1.0f);
                    if (abs_f(vec3_dot(camera_view().facing.ref(), d)) < 0.75f) {
                        const int32_t f = frame_scale_i(0x884);
                        const float pull = camera_follow_work_at(col - 0x1d0).pull_in + lwc1(OV(0x00161cb8)) * lwc1(0x0015ed60);
                        const float min = lwc1(OV(0x00161cc8));
                        camera_follow_work_at(col - 0x1d0).f_204 = static_cast<uint32_t>(f);
                        camera_follow_work_at(col - 0x1d0).pull_in = pull;
                        const float len = camera_follow_work_at(off - 0x130).distance;
                        if (len - pull < min) camera_follow_work_at(col - 0x1d0).pull_in = len - min;
                    }
                }
                alignas(16) Vec4 d;
                vec3_sub(d, p, camera_follow_work_at(t - 0x40).height_point.ref());
                vec3_set_length(camera_follow_work_at(off - 0x130).offset.ref(), d, camera_follow_work_at(off - 0x130).distance - camera_follow_work_at(col - 0x1d0).pull_in);
                vec3_set_length(dir, camera_follow_work_at(off - 0x130).offset.ref(), 1.0f);
            }
        }
        const float len = camera_follow_work_at(off - 0x130).distance;
        float k = len - camera_follow_work_at(col - 0x1d0).pull_in;
        const float g = camera_follow_work_at(col - 0x1d0).f_214 * camera_follow_work_at(col - 0x1d0).f_20c;
        k = fpu_div(k, len);
        r = r + g;
        travelled = travelled + r;
        vec3_scale(s, dir, r * k);
        vec3_add(p, p, s);
    }
    return slid;
}

// orig: 0x002e7d20 — keep the camera clear: mobys between the look point and the camera
// lose their collision for this frame (the "push" classes turn the offset aside instead),
// the probes run, the pull-in W+0x200 eases back over 0x7d0 frames when free, and a moby
// standing between the camera and the hero is pushed away (30 such frames reset the camera).
void cam0_collide(uint32_t cam) {
    player_parts_need(kPartPad);
    const uint32_t w = work(cam), off = w + 0x130, col = w + 0x1d0;
    int32_t blocked = 0, count = 0, coll_too = 0;
    const float reach = (camera_follow_work_at(off - 0x130).distance - camera_follow_work_at(col - 0x1d0).pull_in) + 1.5f;
    if (lw(0x0015ed84) == 0xf) coll_too = hero_view().form == 2 ? 1 : 0;
    const uint32_t look = w + 0x90;
    alignas(16) Vec4 mid;
    vec3_lerp(mid, camera_follow_work_at(look - 0x90).height_point.ref(), camera_view().position.ref(), 0.5f);
    const int32_t n = mobys_in_sphere_v(mid, reach * 0.5f, 1, hero_view().moby, nullptr);
    uint32_t outp = OV(0x001e75c0);
    for (int32_t i = 0; i < n; ++i) {
        const uint32_t m = coll_hit_list_at(i);
        if (lwu(m + 0x94) == 0) continue;
        if (moby_coll_flag8(m) != 0 && coll_too == 0) continue;
        const int32_t cls = lh(m + 0xa6);
        if (cls != 0x72 && cls != 0xb && cls != 0x2c && cls != 0x9a && cls != 0xff && cls != 0x392 && cls != 0x452 && cls != 0x353) {
            sw(outp, m);
            outp += 4;
            ++count;
            sw(m + 0x94, 0);
            continue;
        }
        alignas(16) Vec4 d, a, side, x;
        vec3_sub(d, V(m + 0x10), camera_follow_work_at(look - 0x90).height_point.ref());
        vec3_scale(a, camera_view().facing.ref(), vec3_dot(camera_view().facing.ref(), d));
        vec3_sub(side, d, a);
        vec3_set_length(side, side, 1.0f);
        const float c = vec3_dot(side, camera_follow_work_at(off - 0x130).offset.ref());
        const float ang = abs_f(u2f(0x3fc90fdbu) - asin_f(fpu_div(c, camera_follow_work_at(off - 0x130).distance - camera_follow_work_at(col - 0x1d0).pull_in)));
        if (!(ang < u2f(0x3edf66f3u))) continue;
        vec3_cross_ba(x, camera_follow_work_at(off - 0x130).offset.ref(), camera_view().facing.ref());
        vec3_set_length(x, x, 1.0f);
        vec_rotate_axis(camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).offset.ref(), camera_view().axis.ref(), 0.0f < vec3_dot(x, d) ? u2f(0xbc8efa35u) : u2f(0x3c8efa35u));
    }
    const int32_t hs = hero_view().state;
    if (hs != 0x7f && !(lw(0x0015ed84) == 0xd && hs == 0x7b)) blocked = cam0_walk_probe(cam) != 0 ? 1 : 0;
    if (cam0_probe_none(cam) != 0) blocked = 1;
    if (cam0_probe(cam) != 0) blocked = 1;
    const float len = camera_follow_work_at(off - 0x130).distance;
    if (len - camera_follow_work_at(col - 0x1d0).pull_in < lwc1(OV(0x00161cd0))) {
        camera_follow_work_at(col - 0x1d0).pull_in = len - lwc1(OV(0x00161cd0));
        camera_follow_work_at(col - 0x1d0).f_204 = static_cast<uint32_t>(frame_scale_i(0x7d0));
    }
#if defined(__WIIU__)
    int16_t& timer = ee_ref<int16_t>(camera_follow_work_at(col - 0x1d0).f_204.ee_addr());
#else
    int16_t& timer = *static_cast<int16_t*>(ee_ram_ptr(camera_follow_work_at(col - 0x1d0).f_204.ee_addr()));
#endif
    bool ease = false;
    if (camera_follow_work_at(col - 0x1d0).f_20a != 0) {
        ease = true;
    } else if (blocked == 0) {
        if (camera_follow_work_at(col - 0x1d0).f_204 < frame_scale_i(0x7d0) && camera_follow_work_at(col - 0x1d0).f_204 > 0) ease = true;
        else if (lwc1(0x0013ca40) < 0.3f && lwc1(0x0013ca44) < 0.3f) ease = true;
    }
    if (ease) {
        if (timer_tick_i16(timer) != 0) camera_follow_work_at(col - 0x1d0).f_20a = 0;
        if (camera_follow_work_at(col - 0x1d0).f_20a != 0 && timer_tick_i16(timer) != 0) camera_follow_work_at(col - 0x1d0).f_20a = 0;
        const float f = fpu_div(int_to_float(camera_follow_work_at(col - 0x1d0).f_204), int_to_float(frame_scale_i(0x7d0)));
        camera_follow_work_at(col - 0x1d0).pull_in = cos_ease(0.0f, camera_follow_work_at(col - 0x1d0).pull_in, f);
    } else if (frame_scale_i(0x7d0) < camera_follow_work_at(col - 0x1d0).f_204) {
        timer_tick_i16(timer);
    } else {
        camera_follow_work_at(col - 0x1d0).f_204 = static_cast<uint32_t>(frame_scale_i(0x7d0));
    }
    vec3_set_length(camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).distance - camera_follow_work_at(col - 0x1d0).pull_in);
    alignas(16) Vec4 campos;
    vec3_add(campos, camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(look - 0x90).height_point.ref());
    bool clear = true;
    if (hs != 0x7f && !(lw(0x0015ed84) == 0xd && hs == 0x7b) &&
        segment_collide_v(camera_follow_work_at(look - 0x90).height_point.ref(), campos, lwu(OV(0x0015ef58)), hero_view().moby, nullptr) != 0 && cam0_in_volume(coll_hit_point()) == 0) {
        clear = false;
        const uint32_t m = coll_hit_moby();
        if (m != 0 && moby_in_range_class_500(m) != 0) {
            alignas(16) Vec4 d;
            vec3_sub(d, V(m + 0x10), camera_view().position.ref());
            d.z = 0.0f;
            vec3_set_length(d, d, 1.0f);
            d.w = u2f(0x45afdf66u);
            alignas(16) uint8_t rec[0x30] = {};
            std::memcpy(rec, &d, 16);
            const uint32_t a = hero_view().moby, b = 0x800000;
            const float strength = 20.0f;
            const uint32_t one = 1;
            std::memcpy(rec + 0x10, &a, 4);
            std::memcpy(rec + 0x14, &b, 4);
            std::memcpy(rec + 0x1c, &strength, 4);
            std::memcpy(rec + 0x20, &one, 4);
#if defined(__WIIU__)
            // ((2026-12-30) rec laid out as EE memory, moby_hit_record_v: written in place the two bytes landed in the class's half, and a machine that
            // hosts or joins a PC had another contact there: "coll" out of sync, and whatever the moby hit then does with them)
            rec[ee_byte_addr(0x19)] = 3;
            rec[ee_byte_addr(0x18)] = 3;
            const uint16_t cls = lhu(hero_view().moby + 0xa6);
            std::memcpy(rec + ee_half_addr(0x1a), &cls, 2);
#else
            rec[0x19] = 3;
            rec[0x18] = 3;
            const uint16_t cls = lhu(hero_view().moby + 0xa6);
            std::memcpy(rec + 0x1a, &cls, 2);
#endif
            moby_hit_record_v(coll_hit_moby(), rec);
        }
        camera_follow_work_at(col - 0x1d0).f_21c = camera_follow_work_at(col - 0x1d0).f_21c.as<uint32_t>() + 1;
        if (!(camera_follow_work_at(col - 0x1d0).f_21c < frame_scale_i(0x1e))) camera_select_first();
    }
    if (clear) camera_follow_work_at(col - 0x1d0).f_21c = 0;
    for (int32_t i = 0; i < count; ++i) {
        const uint32_t m = lwu(OV(0x001e75c0) + static_cast<uint32_t>(i) * 4);
        sw(m + 0x94, lwu(lwu(m + 0x24) + 0x10));
    }
}

// orig: 0x002e8f40 — while the mode flag W+0x10 is set, ease the offset toward the camera's
// last position by 0x15ef40; its length is capped at +0x15c and kept at least the pulled-in one.
void cam0_ease_offset(uint32_t cam) {
    const uint32_t w = work(cam), off = w + 0x130, col = w + 0x1d0;
    if (camera_follow_work_at(w).mode <= 0) return;
    alignas(16) Vec4 d;
    vec3_sub(d, camera_follow_work_at(w).position.ref(), camera_follow_work_at(w).height_point.ref());
    vec3_lerp(camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).offset.ref(), d, lwc1(OV(0x0015ef40)));
    float len = vec3_length(camera_follow_work_at(off - 0x130).offset.ref());
    const float max = camera_follow_work_at(off - 0x130).distance;
    if (max < len) {
        len = max;
        vec3_set_length(camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).offset.ref(), len);
        camera_follow_work_at(col - 0x1d0).pull_in = camera_follow_work_at(off - 0x130).distance - len;
        return;
    }
    const float m2 = max - camera_follow_work_at(col - 0x1d0).pull_in;
    if (len < m2) {
        len = m2;
        vec3_set_length(camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).offset.ref(), len);
    }
    camera_follow_work_at(col - 0x1d0).pull_in = camera_follow_work_at(off - 0x130).distance - len;
}

// orig: 0x002e9aa0 — walk the 64 x 64 camera volume grid and hand every sphere volume to
// 0x1f6c30 (empty in this build).
// With RAC1_LD_GRIDS=native the grid's copy gives the type-5 records' sphere indices in the same order (the shapes' table
// stays EE); the cells the copy does not hold, and the check mode, walk cell by cell.
static void cam0_volume_pass_ee() {
    for (int32_t y = 0; y < 0x40; ++y) {
        for (int32_t x = 0; x < 0x40; ++x) {
            const uint32_t tab = lvd::cam_volume_grid();
            const uint32_t off = lwu(tab + static_cast<uint32_t>(y * 64 + x) * 4);
            if (off == 0) continue;
            const uint32_t list = off + tab;
            for (int32_t i = 0; i < lw(list); ++i) {
                const uint32_t e = list + 0x10 + static_cast<uint32_t>(i) * 0x30;
                if (lw(e + 0x10) != 5) continue;
                const uint32_t s = lvd::box(lvd::SPHERES, lw(e + 0x14));
                sub_001f6c30(s + 0x30, vec3_length(lvd::shape_row(s)));
            }
        }
    }
}

void cam0_volume_pass() {
    if (!ld_grids_native()) return cam0_volume_pass_ee();
    const uint32_t tab = lvd::cam_volume_grid();
    std::shared_ptr<const CamGridCopy> c = ld_grids_cam(tab);
    if (c == nullptr) return cam0_volume_pass_ee();
    if (ld_grids_check()) {  // (each value the pass takes compared with EE memory first: a difference parses the copy again)
        bool bad = false;
        for (int pass = 0; pass < 2; ++pass) {
            bad = false;
            for (int32_t cell = 0; cell < 64 * 64; ++cell) {
                const uint32_t a = tab + static_cast<uint32_t>(cell) * 4;
                if (lwu(a) != c->word(cell)) {
                    ld_grids_differs("camera-volume grid", tab, a, c->word(cell), lwu(a));
                    bad = true;
                }
                const int32_t li = c->list_of(cell);
                if (li < 0) continue;
                const CamGridCopy::List& L = c->list(li);
                if (lw(L.ee) != L.count) {
                    ld_grids_differs("camera-volume grid", tab, L.ee, static_cast<uint32_t>(L.count), lwu(L.ee));
                    bad = true;
                    continue;
                }
                for (int32_t i = 0; i < L.count; ++i) {
                    const uint32_t e = L.ee + 0x10 + static_cast<uint32_t>(i) * 0x30;
                    const CamGridCopy::Record& R = c->record(L, i);
                    for (uint32_t k = 0x10; k <= 0x14; k += 4) {
                        const uint32_t v = static_cast<uint32_t>(k == 0x10 ? R.type : R.index);
                        if (lwu(e + k) != v) {
                            ld_grids_differs("camera-volume grid", tab, e + k, v, lwu(e + k));
                            bad = true;
                        }
                    }
                }
            }
            if (!bad) break;
            c = ld_grids_cam_stale(tab, pass == 1);
            if (c == nullptr) return cam0_volume_pass_ee();
            if (pass == 1) break;
        }
    }
    if (!c->all_held()) {  // (a cell's list the copy does not hold: the cells walked one by one, those from EE memory)
        for (int32_t cell = 0; cell < 64 * 64; ++cell) {
            const int32_t li = c->list_of(cell);
            if (li == -1) continue;
            if (li == -2) {
                const uint32_t list = c->word(cell) + tab;
                for (int32_t i = 0; i < lw(list); ++i) {
                    const uint32_t e = list + 0x10 + static_cast<uint32_t>(i) * 0x30;
                    if (lw(e + 0x10) != 5) continue;
                    const uint32_t s = lvd::box(lvd::SPHERES, lw(e + 0x14));
                    sub_001f6c30(s + 0x30, vec3_length(lvd::shape_row(s)));
                }
                continue;
            }
            const CamGridCopy::List& L = c->list(li);
            for (int32_t i = 0; i < L.count; ++i) {
                if (c->record(L, i).type != 5) continue;
                const uint32_t s = lvd::box(lvd::SPHERES, c->record(L, i).index);
                sub_001f6c30(s + 0x30, vec3_length(lvd::shape_row(s)));
            }
        }
        return;
    }
    for (const int32_t idx : c->pass_spheres()) {
        const uint32_t s = lvd::box(lvd::SPHERES, idx);
        sub_001f6c30(s + 0x30, vec3_length(lvd::shape_row(s)));
    }
}

// orig: 0x001eb328 — camera_spring for an angle: the shortest way round, result wrapped.
float camera_angle_spring(float cur, float target, float k, float d, float max, uint32_t vel) {
    const float diff = angle_sub(target, cur);
    float v = lwc1(vel);
    v = v + (k * diff - d * v);
    swc1(vel, v);
    if (max != 0.0f) {
        if (max < v) swc1(vel, max);
        else if (v < -max) swc1(vel, -max);
    }
    if (abs_f(diff) < lwc1(vel)) {
        swc1(vel, abs_f(diff));
    } else {
        const float n = -abs_f(diff);
        if (lwc1(vel) < n) swc1(vel, -abs_f(diff));
    }
    return angle_add(cur, lwc1(vel));
}

// orig: 0x002e9518 — when the hero runs toward the camera (or sideways, 0x166eb4), pull the
// camera back (distance +0x228 up to 4 / +0x22c) and give the distance spring its rates.
void cam0_backoff(uint32_t cam, float& k, float& d) {
    const uint32_t w = work(cam), p = w + 0x220, off = w + 0x130;
    bool start = false;
    if (camera_follow_work_at(p - 0x220).flag_226 == 0) {
        if (camera_follow_work_at(p - 0x220).f_224 != 0 && camera_view().f_166eb4 == 0.0f && vec3_dot(V(hero_view().moby + 0xc0), camera_at(cam).rows[0].ref()) <= u2f(0xbe99999au)) start = true;
        else if (u2f(0x38d1b717u) < abs_f(camera_view().f_166eb4) && vec3_dot(camera_view().v_166e90.ref(), camera_at(cam).rows[0].ref()) <= u2f(0xbe99999au)) start = true;
    }
    if (start) {
        camera_follow_work_at(p - 0x220).f_224 = static_cast<uint32_t>(frame_scale_i(0x78));
        float f = camera_view().f_166eb4 * u2f(0x4164923au);
        if (1.0f < f) f = 1.0f;
        float far = 4.0f;
        if (hero_view().form != 1) far = camera_follow_work_at(p - 0x220).f_22c;
        const float base = camera_follow_work_at(off - 0x130).f_188;
        const float v = base + (far - base) * f;
        if (camera_follow_work_at(p - 0x220).f_228 < v) camera_follow_work_at(p - 0x220).f_228 = v;
        cam0_set_distance(0, camera_follow_work_at(p - 0x220).f_228, u2f(0x3b449ba6u));
        k = lwc1(OV(0x00161cec)) + (lwc1(OV(0x00161d14)) - lwc1(OV(0x00161cec))) * f;
        d = lwc1(OV(0x00161cf0)) + (lwc1(OV(0x00161d18)) - lwc1(OV(0x00161cf0))) * f;
        return;
    }
    if (camera_follow_work_at(p - 0x220).f_224 != 0) {
        camera_follow_work_at(p - 0x220).f_224 = 0;
        camera_follow_work_at(p - 0x220).f_228 = camera_follow_work_at(off - 0x130).f_188;
    }
    k = lwc1(OV(0x00161cec));
    d = lwc1(OV(0x00161cf0));
}

// orig: 0x002e9720 — the camera position: the offset W+0x140 springs toward W+0x130 in
// length (W+0x158), pitch (W+0x154) and yaw (W+0x150), keeps 15 degrees off the facing
// axis, and the camera sits at the look point + height + offset.
void cam0_position(uint32_t cam) {
    const uint32_t w = work(cam), off = w + 0x130, col = w + 0x1d0, cur = w + 0x140;
    const Vec4& up = camera_view().axis.ref();
    vec3_add(camera_follow_work_at(w).position.ref(), camera_follow_work_at(w).height_point.ref(), camera_follow_work_at(off - 0x130).offset.ref());
    float target = camera_follow_work_at(off - 0x130).distance - camera_follow_work_at(col - 0x1d0).pull_in;
    float len = vec3_length(camera_follow_work_at(cur - 0x140).offset_spring.ref());
    float k, d;
    cam0_backoff(cam, k, d);
    len = camera_spring(len, target, k, d, 0.0f, camera_follow_work_at(w).f_158.ee_addr());
    const float h_t = vec3_dot(camera_follow_work_at(off - 0x130).offset.ref(), up);
    const float pitch_t = asin_f(fpu_div(h_t, target));
    const float h_c = vec3_dot(camera_follow_work_at(cur - 0x140).offset_spring.ref(), up);
    const float pitch = camera_angle_spring(asin_f(fpu_div(h_c, len)), pitch_t, lwc1(OV(0x00161cfc)), lwc1(OV(0x00161d00)), 0.0f, camera_follow_work_at(w).f_154.ee_addr());
    alignas(16) Vec4 a, ft, fc, x, r, ax;
    vec3_scale(a, up, h_t);
    vec3_sub(ft, camera_follow_work_at(off - 0x130).offset.ref(), a);
    vec3_scale(a, up, h_c);
    vec3_sub(fc, camera_follow_work_at(cur - 0x140).offset_spring.ref(), a);
    const float dt = vec3_dot(ft, fc);
    const float l = vec3_length(ft) * vec3_length(fc);
    const float yaw = camera_angle_spring(0.0f, u2f(0x3fc90fdbu) - asin_f(fpu_div(dt, l)), lwc1(OV(0x00161cf4)), lwc1(OV(0x00161cf8)), 0.0f, camera_follow_work_at(w).f_150.ee_addr());
    vec3_cross_ba(x, fc, up);
    const float turn = (0.0f <= vec3_dot(x, ft)) ? yaw * 1.0f : yaw * -1.0f;
    vec_rotate_axis(r, fc, up, turn);
    vec3_cross_ba(ax, up, r);
    vec_rotate_axis(r, r, ax, pitch);
    vec3_set_length(camera_follow_work_at(cur - 0x140).offset_spring.ref(), r, len);
    alignas(16) Vec4 hgt, base;
    vec3_scale(hgt, up, camera_follow_work_at(off - 0x130).distance_up);
    vec3_add(base, hgt, camera_follow_work_at(w).v_a0.ref());
    const float df = vec3_dot(camera_follow_work_at(cur - 0x140).offset_spring.ref(), camera_view().facing.ref());
    const float lc = vec3_length(camera_follow_work_at(cur - 0x140).offset_spring.ref());
    if (lc != 0.0f) {
        const float ang = u2f(0x3fc90fdbu) - asin_f(fpu_div(df, lc));
        const float lim = u2f(0x3e860a92u);
        if (abs_f(ang) < lim) {
            alignas(16) Vec4 s;
            vec3_cross_ba(s, camera_follow_work_at(cur - 0x140).offset_spring.ref(), camera_view().facing.ref());
            vec_rotate_axis(camera_follow_work_at(cur - 0x140).offset_spring.ref(), camera_follow_work_at(cur - 0x140).offset_spring.ref(), s, angle_sub(lim, abs_f(ang)));
            camera_follow_work_at(off - 0x130).f_154 = 0.0f;
            camera_follow_work_at(off - 0x130).f_158 = 0.0f;
            camera_follow_work_at(off - 0x130).f_150 = 0.0f;
        }
    }
    vec3_add(camera_at(cam).position.ref(), base, camera_follow_work_at(cur - 0x140).offset_spring.ref());
}

// orig: 0x002e89b0 — the player's camera stick input (0x13ca40 / 0x13ca44, inverted by the
// options 0x15ede0 / 0x15eddc): yaw `a` (or the scripted +0x1c4) and pitch `b` (or +0x1cc).
// Turning the camera by hand for 60 frames also counts toward the per-level statistic at
// 0x141888 (uses / time) and its level bit 0x14188c.
void cam0_stick(uint32_t cam, float& a, float& b) {
    player_parts_need(kPartPad);
    const uint32_t s = work(cam) + 0x1a8;
    if ((camera_follow_work_at(s - 0x1a8).flags & 1) != 0) {
        a = 0.0f;
    } else {
        a = lwc1(0x0013ca40);
        if (lw(0x0015ede0) == 0) a = -a;
    }
    if (a == 0.0f) {
        sw(OV(0x00161d8c), 0);
        sw(OV(0x00161d90), 0);
        if (camera_follow_work_at(s - 0x1a8).scripted_yaw != 0.0f) a = camera_follow_work_at(s - 0x1a8).scripted_yaw;
    } else {
        camera_follow_work_at(s - 0x1a8).turn_speed = lwc1(OV(0x0015ef44));
        constexpr uint32_t ST = 0x00141848;
        if (lhu(ST + 0x40) < 3) {
            sw(OV(0x00161d8c), lwu(OV(0x00161d8c)) + 1);
            if (lw(OV(0x00161d90)) == 0 && frame_scale_i(0x3c) < lw(OV(0x00161d8c))) {
                if (!(0xfffeu < lhu(ST + 0x40))) sh(ST + 0x40, lhu(ST + 0x40) + 1u);
                const int32_t q = ee_div(frame_scale_i(lw(0x0015eea4)), 0x258);
                if (lhu(ST + 0x42) < q) sh(ST + 0x42, static_cast<uint32_t>(ee_div(frame_scale_i(lw(0x0015eea4)), 0x258)));
                sw(ST + 0x44, lwu(ST + 0x44) | (1u << (lwu(0x0015ed84) & 31)) | 0x80000000u);
                sw(OV(0x00161d90), 1);
            }
        }
    }
    if ((camera_follow_work_at(s - 0x1a8).flags & 2) != 0) {
        b = fpu_div(camera_follow_work_at(s - 0x1a8).scripted_pitch, u2f(0x3f32b8c2u));
        return;
    }
    const float y = lwc1(0x0013ca44);
    b = lw(0x0015eddc) == 0 ? y : -y;
    if (b == 0.0f) b = fpu_div(camera_follow_work_at(s - 0x1a8).scripted_pitch, u2f(0x3f32b8c2u));
}

// orig: 0x002e8bb8 — turn the camera offset by the stick: yaw spring S+0 (rates 0x161cac /
// 0x161cb0) times S+0x14, pitch spring S+8 outside a 0.3 dead zone (limit 0x161cc0 / 0x161cbc),
// the pitch limited to +-0x161cc4 around the current elevation.
void cam0_turn(uint32_t cam, float a, float b) {
    const uint32_t w = work(cam), s = w + 0x1a8, off = w + 0x130;
    const Vec4& up = camera_view().axis.ref();
    const float yaw = camera_spring(camera_follow_work_at(s - 0x1a8).spring_2, a, lwc1(OV(0x00161cac)), lwc1(OV(0x00161cb0)), 0.0f, camera_follow_work_at(s - 0x1a8).f_1ac.ee_addr());
    camera_follow_work_at(s - 0x1a8).spring_2 = yaw;
    camera_follow_work_at(off - 0x130).f_164 = camera_follow_work_at(s - 0x1a8).turn_speed * yaw;
    float p;
    if (b < u2f(0xbe99999au)) p = (b + 0.3f) * u2f(0x3fb6db6eu);
    else if (0.3f < b) p = (b - 0.3f) * u2f(0x3fb6db6eu);
    else p = 0.0f;
    float lim = lwc1(OV(0x00161cc0));
    if (p != 0.0f) {
        lim = lwc1(OV(0x00161cbc));
        if (abs_f(p) < abs_f(camera_follow_work_at(s - 0x1a8).f_1b0)) {
            if ((0.0f < p && 0.0f < camera_follow_work_at(s - 0x1a8).f_1b0) || (p < 0.0f && camera_follow_work_at(s - 0x1a8).f_1b0 < 0.0f)) lim = lwc1(OV(0x00161cc0));
        }
    }
    const float ps = camera_spring(camera_follow_work_at(s - 0x1a8).f_1b0, p, lwc1(OV(0x00161cac)), lwc1(OV(0x00161cb0)), lim, camera_follow_work_at(s - 0x1a8).f_1b4.ee_addr());
    camera_follow_work_at(s - 0x1a8).f_1b0 = ps;
    const float want = ps * u2f(0x3f32b8c2u);
    vec_rotate_axis(camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).offset.ref(), up, a == 0.0f ? camera_follow_work_at(s - 0x1a8).f_1c8 : camera_follow_work_at(off - 0x130).f_164);
    const float h = vec3_dot(camera_follow_work_at(off - 0x130).offset.ref(), up);
    const float l = vec3_length(camera_follow_work_at(off - 0x130).offset.ref());
    alignas(16) Vec4 side;
    vec3_cross_ba(side, up, camera_follow_work_at(off - 0x130).offset.ref());
    vec3_set_length(side, side, 1.0f);
    const float el = atan2_f(l, h);
    if (abs_f(el) < abs_f(want) && lim == lwc1(OV(0x00161cc0))) camera_follow_work_at(s - 0x1a8).f_1b0 = fpu_div(el, u2f(0x3f32b8c2u));
    const float c = lwc1(OV(0x00161cc4));
    if (el < want) {
        if (want < angle_add(el, c)) camera_follow_work_at(off - 0x130).f_168 = angle_sub(want, el);
        else camera_follow_work_at(off - 0x130).f_168 = c;
    } else if (want < el) {
        if (camera_follow_work_at(work(cam)).wall_side < 0) camera_follow_work_at(off - 0x130).f_168.set_as<uint32_t>(0);
        else if (angle_add(el, -c) < want) camera_follow_work_at(off - 0x130).f_168 = angle_sub(want, el);
        else camera_follow_work_at(off - 0x130).f_168 = -lwc1(OV(0x00161cc4));
    } else {
        camera_follow_work_at(off - 0x130).f_168.set_as<uint32_t>(0);
    }
    if (want < 0.0f) camera_follow_work_at(work(cam)).f_22 = 1;
    vec_rotate_axis(camera_follow_work_at(off - 0x130).offset.ref(), camera_follow_work_at(off - 0x130).offset.ref(), side, camera_follow_work_at(off - 0x130).f_168);
}

// orig: 0x002e9010 — aim the camera: x row toward the look point (flat), pitched toward the
// height points by a spring (W+0x34) plus a tilt from the offset's elevation, limited to
// +-70 degrees; grinding (kind 0xb) looks straight at the hero. A hand-over blend (W+0x20)
// eases from the old rows (cam+0x40).
void cam0_aim(uint32_t cam) {
    const uint32_t w = work(cam), t = w + 0x40, tm = w + 0x20, off = w + 0x130;
    const Vec4& up = camera_view().axis.ref();
    if (camera_follow_work_at(t - 0x40).f_104 == 0xb) {
        vec3_sub(camera_at(cam).rows[0].ref(), hero_view().pos.ref(), camera_at(cam).position.ref());
        vec3_set_length(camera_at(cam).rows[0].ref(), camera_at(cam).rows[0].ref(), 1.0f);
#if defined(__WIIU__)
        timer_tick_i16(ee_ref<int16_t>(camera_follow_work_at(tm - 0x20).blend.ee_addr()));
#else
        timer_tick_i16(*static_cast<int16_t*>(ee_ram_ptr(camera_follow_work_at(tm - 0x20).blend.ee_addr())));
#endif
    } else {
        alignas(16) Vec4 a, look, here, d, b, c;
        vec3_scale(a, up, vec3_dot(camera_follow_work_at(w).v_80.ref(), up));
        vec3_sub(look, camera_follow_work_at(w).v_80.ref(), a);
        vec3_scale(a, up, vec3_dot(camera_at(cam).position.ref(), up));
        vec3_sub(here, camera_at(cam).position.ref(), a);
        vec3_sub(d, look, here);
        const float dl = vec3_length(d);
        if (0.05f <= dl) vec3_scale(camera_at(cam).rows[0].ref(), d, fpu_div(1.0f, dl));
        vec3_cross_ba(camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref(), up);
        vec3_set_length(camera_at(cam).rows[1].ref(), camera_at(cam).rows[1].ref(), 1.0f);
        camera_follow_work_at(tm - 0x20).f_28 = camera_spring(camera_follow_work_at(tm - 0x20).f_28, camera_follow_work_at(off - 0x130).distance_up, u2f(0x3b83126fu), 0.2f, 0.0f, camera_follow_work_at(w).f_30.ee_addr());
        const float h4 = camera_spring(camera_follow_work_at(tm - 0x20).f_24, camera_follow_work_at(t - 0x40).height, u2f(0x3b83126fu), 0.2f, 0.0f, camera_follow_work_at(w).f_2c.ee_addr());
        camera_follow_work_at(tm - 0x20).f_24 = h4;
        const float dh = camera_follow_work_at(tm - 0x20).f_28 - h4;
        vec3_scale(b, up, -vec3_dot(camera_follow_work_at(w).offset_spring.ref(), up));
        vec3_sub(b, b, d);
        vec3_sub(c, camera_at(cam).position.ref(), b);
        vec3_scale(b, up, -dh);
        vec3_sub(c, c, b);
        vec3_sub(d, c, camera_at(cam).position.ref());
        const float l = vec3_length(d);
        if (l != 0.0f) {
            float pitch = u2f(0x3fc90fdbu) - asin_f(fpu_div(vec3_dot(camera_at(cam).rows[0].ref(), d), l));
            vec3_cross_ba(camera_at(cam).rows[2].ref(), camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref());
            if (vec3_dot(camera_at(cam).rows[2].ref(), d) < 0.0f) pitch = -pitch;
            const float el = atan2_f(vec3_length(camera_follow_work_at(off - 0x130).offset.ref()), vec3_dot(camera_follow_work_at(off - 0x130).offset.ref(), up));
            float f = fpu_div(el, u2f(0x3f32b8c2u));
            float tilt = 0.0f;
            if (f < u2f(0xbdcccccdu)) {
                f = -f;
                if (0.5f < f) f = 1.0f - f;
                f = f + f;
                tilt = f * u2f(0x3e860a92u) + 0.0f;
            }
            const float tl = camera_angle_spring(camera_follow_work_at(tm - 0x20).f_34, tilt, u2f(0x3ba3d70au), 0.2f, 0.0f, camera_follow_work_at(tm - 0x20).f_38.ee_addr());
            camera_follow_work_at(tm - 0x20).f_34 = tl;
            float r = angle_sub(pitch, tl);
            if (u2f(0x3f9c61aau) < r) r = u2f(0x3f9c61aau);
            else if (r < u2f(0xbf9c61aau)) r = u2f(0xbf9c61aau);
            vec_rotate_axis(camera_at(cam).rows[0].ref(), camera_at(cam).rows[0].ref(), camera_at(cam).rows[1].ref(), r);
            vec3_set_length(camera_at(cam).rows[0].ref(), camera_at(cam).rows[0].ref(), 1.0f);
        }
    }
    if (camera_follow_work_at(tm - 0x20).blend != 0) {
#if defined(__WIIU__)
        timer_tick_i16(ee_ref<int16_t>(camera_follow_work_at(tm - 0x20).blend.ee_addr()));
#else
        timer_tick_i16(*static_cast<int16_t*>(ee_ram_ptr(camera_follow_work_at(tm - 0x20).blend.ee_addr())));
#endif
        const float f = fpu_div(int_to_float(camera_follow_work_at(tm - 0x20).blend), int_to_float(frame_scale_i(lw(OV(0x00161d24)))));
        vec3_lerp(camera_at(cam).rows[0].ref(), camera_at(cam).rows[0].ref(), camera_at(cam).v_40.ref(), f);
        vec3_set_length(camera_at(cam).rows[0].ref(), camera_at(cam).rows[0].ref(), 1.0f);
    }
    vec3_cross_ba(camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref(), up);
    vec3_set_length(camera_at(cam).rows[1].ref(), camera_at(cam).rows[1].ref(), 1.0f);
    vec3_cross_ba(camera_at(cam).rows[2].ref(), camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref());
}

// orig: 0x002e9bb0 — the follow camera's position and aim for this frame.
void cam0_place_frame(uint32_t cam) {
    cam0_volume_pass();
    cam0_ease_offset(cam);
    float a, b;
    cam0_stick(cam, a, b);
    advanced_mouse_camera(cam, b);  // orig: (none) — enhancement: the Direct mouse (#117)
    cam0_turn(cam, a, b);
    cam0_collide(cam);
    cam0_position(cam);
    cam0_nop_d(cam);
    cam0_aim(cam);
}

// orig: 0x002e5e38 — end of frame: the distance / height / look-height springs toward the
// targets set this frame (or the last frame's values), then the per-frame targets reset.
void cam0_frame_end(uint32_t cam) {
    const uint32_t w = work(cam), s = w + 0x1a8, off = w + 0x130, t = w + 0x40;
    camera_follow_work_at(s - 0x1a8).turn_speed = lwc1(OV(0x0015ef44));
    camera_follow_work_at(s - 0x1a8).scripted_yaw.set_as<uint32_t>(0);
    camera_follow_work_at(s - 0x1a8).f_1c8.set_as<uint32_t>(0);
    camera_follow_work_at(s - 0x1a8).flags = 0;
    camera_follow_work_at(s - 0x1a8).scripted_pitch.set_as<uint32_t>(0);
    const uint32_t pw = camera_view().f_168fc0, pt = pw + 0x40, poff = pw + 0x130;
    const bool snap = snapshot_work_owned(pw);  // (the last frame's copy: through the view when the storage owns it)
    swc1(off + 0x2c, camera_spring(lwc1(off + 0x2c), lh(off + 0x3c) != 0 ? lwc1(off + 0x40) : snap ? static_cast<float>(camera_view().snapshot_work.distance) : lwc1(poff + 0x2c), lwc1(off + 0x48),
                                   lwc1(OV(0x00161d04)), camera_follow_work_at(s - 0x1a8).scripted_yaw, w + 0x174));
    swc1(off + 0x30, camera_spring(lwc1(off + 0x30), lh(off + 0x3e) != 0 ? lwc1(off + 0x4c) : snap ? static_cast<float>(camera_view().snapshot_work.distance_up) : lwc1(poff + 0x30), lwc1(off + 0x54),
                                   lwc1(OV(0x00161d08)), 0.0f, off + 0x50));
    camera_follow_work_at(t - 0x40).height = camera_spring(camera_follow_work_at(t - 0x40).height, camera_follow_work_at(t - 0x40).f_11a != 0 ? camera_follow_work_at(t - 0x40).look_height : snap ? static_cast<float>(camera_view().snapshot_work.height) : lwc1(pt + 0xb0), camera_follow_work_at(t - 0x40).look_height_rate, 0.2f, 0.0f, camera_follow_work_at(t - 0x40).f_fc.ee_addr());
    camera_follow_work_at(off - 0x130).f_16c = 0;
    camera_follow_work_at(off - 0x130).f_16e = 0;
    camera_follow_work_at(off - 0x130).f_170.set_as<uint32_t>(0);
    camera_follow_work_at(off - 0x130).f_17c.set_as<uint32_t>(0);
    const float g = lwc1(OV(0x00161ca0));
    camera_follow_work_at(off - 0x130).f_188 = snap ? static_cast<float>(camera_view().snapshot_work.distance) : lwc1(poff + 0x2c);
    camera_follow_work_at(t - 0x40).f_11a = 0;
    camera_follow_work_at(t - 0x40).look_height.set_as<uint32_t>(0);
    camera_follow_work_at(work(cam)).mode = 1;
    camera_follow_work_at(work(cam)).f_22 = 0;
    camera_follow_work_at(t - 0x40).flag_116 = 0;
    camera_follow_work_at(t - 0x40).f_124 = g;
    camera_follow_work_at(t - 0x40).f_128 = 0.2f;
    camera_follow_work_at(t - 0x40).spring_rate = g;
    camera_follow_work_at(t - 0x40).spring_rate_2 = 0.2f;
    const uint32_t col = work(cam) + 0x1d0;
    camera_follow_work_at(col - 0x1d0).f_214 = lwc1(OV(0x00161cdc));
    camera_follow_work_at(col - 0x1d0).f_218 = lwu(OV(0x0015ef60));
    camera_follow_work_at(col - 0x1d0).f_20c = lwc1(OV(0x00161ce4));
    camera_follow_work_at(col - 0x1d0).f_210 = lwc1(OV(0x00161ce0));
    const uint32_t p = work(cam) + 0x220;
    camera_follow_work_at(p - 0x220).f_22c = lwc1(OV(0x00161d1c));
    camera_follow_work_at(p - 0x220).flag_226 = 0;
}

// orig: 0x002e9c28 — the follow camera's update.
void cam0_update(uint32_t cam) {
    const uint32_t look = work(cam) + 0x1d0;
    swc1(OV(0x0015ef44), lwc1(OV(0x00161db0) + lwu(0x0015ede4) * 4));
    cam0_follow_motion(cam);
    cam0_modes(cam);
    cam0_nop_a(cam);
    cam0_target_update(cam);
    cam0_nop_b(cam, camera_follow_work_at(look - 0x1d0).collision.ee_addr());
    cam0_place_frame(cam);
    cam0_nop_c(cam);
    cam0_frame_end(cam);
}

}  // namespace rac1
