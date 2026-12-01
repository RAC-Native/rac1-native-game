// The hoverboard races' camera (camera type 8 of Rilgar and Kalebo III), one port of both levels' copies: see
// shared_race_camera.h for the records. Every address is the engine's (OV) or the base ELF's, but the follow's lean scale, the
// level's own word (Rilgar's 0x1621a8, Kalebo III's 0x162198).
#include <game/ovl/shared_race_camera.h>

#include <game/collision/collision.h>
#include <game/enhance/level_mod_hero.h>
#include <game/math/vecmath.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/variants_l16.h>
#include <game/ovl/variants_l5.h>
#include <game/level/level_data.h>
#include <game/level/level_read.h>
#include <game/camera/cameras.h>

namespace rac1 {

namespace {
constexpr uint32_t HERO = 0x0013f350u;       // the hero (its matrix +0, flags +0x88d / +0x88e, speed +0x2dc, boost +0x30e)
constexpr uint32_t HERO_POS = 0x0013f3d0u;
constexpr uint32_t HERO_AXIS = 0x0013f5e0u;  // the hero's up axis
constexpr uint32_t HERO_MOBY = 0x001413d0u;

// the camera's entry parameters (the level's camera table *(0x15ef50), the entry +0x84, its +0x1c)
uint32_t entry_params(uint32_t cam) {
    return lvd::camera_data_of(lvd::camera(camera_at(cam).level_index));
}

// `cur` stepped by `step` toward `target`, `target` itself when within the step
float step_toward(float cur, float target, float step) {
    if (abs_f(fpu_sub(cur, target)) < step) return target;
    return cur < target ? fpu_add(cur, step) : fpu_sub(cur, step);
}

// pi/2 - asin(dot / len): the angle of a direction off a plane (len 0 taken as 1e-4)
float angle_off(float dot, float len) {
    if (len == 0.0f) len = u2f(0x38d1b717u);
    return fpu_sub(u2f(0x3fc90fdbu), asin_f(fpu_div(dot, len)));
}

// the level's own lean scale word
uint32_t lean_scale() { return on_level(RILGAR) ? L5_ADDR(0x001621a8) : L16_ADDR(0x00162198); }
}  // namespace

// orig: L5:0x003294c0 L16:0x002f3fc8
void race_cam_params(float dist, float height, float lift, float boost_dist, float boost_height, float boost_lift, float k,
                     float damp) {
    const uint32_t c = camera_view().active;
    const uint32_t d = camera_at(c).work;
    camera_race_work_at(d).boost_lift = boost_lift;
    camera_race_work_at(d).distance_target = dist;
    camera_race_work_at(d).height_target = height;
    camera_race_work_at(d).lift_target = lift;
    camera_race_work_at(d).boost_distance = boost_dist;
    camera_race_work_at(d).boost_height = boost_height;
    const uint32_t d2 = camera_at(c).work;  // (read again after the stores)
    camera_race_work_at(d2).tuning_k = k < 0.0f ? u2f(0x3c23d70au) : k;
    camera_race_work_at(d2).tuning_damp = damp < 0.0f ? u2f(0x3e4ccccdu) : damp;
}

// orig: L5:0x00329358 L16:0x002f3e60
void race_cam_anchor(uint32_t cam) {
    const uint32_t d = camera_at(cam).work;
    const uint32_t point = d + 0x80;
    Vec4 up_off{};
    mat4_transform(up_off, Vec4{0.0f, 0.0f, u2f(0x3f333333u), 0.0f}, M(HERO));
    vec3_add(camera_race_work_at(point - 0x80).board_point.ref(), V(HERO_POS), up_off);
    camera_race_work_at(d).next_point.copy_from_ee(camera_race_work_at(point - 0x80).board_point.ee_addr());
    // the tracks' floors: Rilgar's near (286.16, 447.82) 62.4 within 48, else 67.2; Kalebo III's 77.5
    const uint32_t planet = level_mod_camera_planet(lwu(0x0015ed84));  // (enhancement: the race camera in a world's section)
    float floor = 0.0f;
    bool floored = false;
    if (planet == 5) {
        const Vec4 centre{u2f(0x438f147bu), u2f(0x43dfe8f6u), u2f(0x427d7ae1u), 1.0f};
        floor = vec2_distance(centre, camera_race_work_at(point - 0x80).board_point.ref()) < 48.0f ? u2f(0x4279999au) : u2f(0x42866666u);
        floored = true;
    } else if (planet == 0x10) {
        floor = 77.5f;
        floored = true;
    }
    if (floored && camera_race_work_at(point - 0x80).board_point.z < floor) camera_race_work_at(point - 0x80).board_point.z = floor;
    vec3_set_length(camera_race_work_at(point - 0x80).up.ref(), V(HERO_AXIS), -1.0f);
}

// orig: L5:0x00329540 L16:0x002f4048
void race_cam_basis(uint32_t cam) {
    const uint32_t d = camera_at(cam).work;
    race_cam_anchor(cam);
    const uint32_t point = d + 0x80;
    Vec4 back{}, up{}, lift{}, at{}, dir{};
    vec3_set_length(back, V(lwu(HERO_MOBY) + 0xc0), 1.0f);  // (the board's facing, at the distance behind the point)
    vec3_set_length(back, back, camera_race_work_at(d).distance);
    vec3_sub(camera_at(cam).position.ref(), camera_race_work_at(point - 0x80).board_point.ref(), back);
    vec3_set_length(up, V(HERO_AXIS), -1.0f);
    vec3_set_length(back, up, camera_race_work_at(d).height);  // (the height)
    vec3_add(camera_at(cam).position.ref(), camera_at(cam).position.ref(), back);
    vec3_set_length(lift, up, camera_race_work_at(point - 0x80).lift);
    vec3_add(at, lift, camera_race_work_at(point - 0x80).board_point.ref());
    vec3_sub(dir, at, camera_at(cam).position.ref());
    vec3_set_length(camera_at(cam).rows[0].ref(), dir, 1.0f);
    vec3_cross_ba(camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref(), up);
    vec3_cross_ba(camera_at(cam).rows[2].ref(), camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref());
    vec3_set_length(camera_at(cam).rows[1].ref(), camera_at(cam).rows[1].ref(), 1.0f);
    vec3_set_length(camera_at(cam).rows[2].ref(), camera_at(cam).rows[2].ref(), 1.0f);
    camera_at(cam).v_40.copy_from_ee(cam);
}

// orig: L5:0x003296e0 L16:0x002f41e8
void race_cam_setup(uint32_t cam) {
    const uint32_t par = entry_params(cam);
    sw(par + 0x48, 0);
    const uint32_t d = camera_at(cam).work;
    camera_race_work_at(d).distance_target = lwc1(par + 0x28);
    camera_race_work_at(d).height_target = lwc1(par + 0x2c);
    camera_race_work_at(d).lift_target = lwc1(par + 0x30);
    camera_race_work_at(d).boost_distance = lwc1(par + 0x34);
    camera_race_work_at(d).boost_height = lwc1(par + 0x38);
    camera_race_work_at(d).boost_lift = lwc1(par + 0x3c);
    vec_clear(camera_race_work_at(d).drift.ref());
    vec_clear(camera_race_work_at(d).drift_speeds.ref());
    {
        const uint32_t point = camera_at(cam).work + 0x80;
        camera_race_work_at(point - 0x80).f_c0 = 5;
        camera_race_work_at(point - 0x80).f_c4 = lwu(HERO_MOBY);
        camera_race_work_at(point - 0x80).f_c8 = u2f(0x3e567750u);
        camera_race_work_at(point - 0x80).f_d8 = u2f(0x3ae4c388u);
        camera_race_work_at(point - 0x80).f_dc = u2f(0xbb8efa35u);
        camera_race_work_at(point - 0x80).lift = camera_race_work_at(d).lift_target;
    }
    {
        const uint32_t b = camera_at(cam).work;
        camera_race_work_at(b).distance = camera_race_work_at(d).distance_target;
        camera_race_work_at(b).f_e4 = 0.5f;
        camera_race_work_at(b).height = camera_race_work_at(d).height_target;
    }
    {
        const uint32_t b = camera_at(cam).work;
        camera_race_work_at(b).tuning_k = u2f(0x3c23d70au);
        camera_race_work_at(b).tuning_damp = u2f(0x3e4ccccdu);
        camera_race_work_at(b).f_18.set_as<uint32_t>(0);
        camera_race_work_at(b).orbit_flag = 0;
        vec_clear(camera_race_work_at(b).spring_speeds.ref());
    }
    {
        const uint32_t lean = camera_at(cam).work + 0x100;
        vec_clear(camera_race_work_at(lean - 0x100).v_100.ref());
        vec_clear(camera_race_work_at(lean - 0x100).lean_spring.ref());
        camera_race_work_at(lean - 0x100).lean.set_as<uint32_t>(0);
        camera_race_work_at(lean - 0x100).f_110 = lwc1(par + 0x0);
        camera_race_work_at(lean - 0x100).f_134 = lwc1(par + 0x20);
        camera_race_work_at(lean - 0x100).f_13c.set_as<uint32_t>(0);
        camera_race_work_at(lean - 0x100).f_138 = lwc1(par + 0x24);
    }
    {
        const uint32_t b = camera_at(cam).work + 0x30;
        camera_race_work_at(b - 0x30).f_50 = u2f(0x3f4ccccdu);
        camera_race_work_at(b - 0x30).f_54 = u2f(0x3e99999au);
        camera_race_work_at(b - 0x30).f_70 = u2f(0x3faaaaabu);
        camera_race_work_at(b - 0x30).f_58 = 0;
        camera_race_work_at(b - 0x30).f_5c = 0;
        vec_clear(camera_race_work_at(b - 0x30).v_30.ref());
    }
    race_cam_params(lwc1(par + 0x28), lwc1(par + 0x2c), lwc1(par + 0x30), lwc1(par + 0x34), lwc1(par + 0x38), lwc1(par + 0x3c),
                    lwc1(par + 0x40), lwc1(par + 0x44));
    race_cam_basis(cam);
    camera_at(cam).request = 0;
}

// orig: L5:0x0032a6e0 L16:0x002f51e8
void race_cam_init(uint32_t cam) {
    const uint32_t from = camera_view().previous;
    camera_at(cam).position.copy_from_ee(camera_at(from).position.ee_addr());
    camera_at(cam).rows[0].copy_from_ee(from);
    camera_at(cam).rows[1].copy_from_ee(camera_at(from).rows[1].ee_addr());
    camera_at(cam).rows[2].copy_from_ee(camera_at(from).rows[2].ee_addr());
    mat_to_quat_at(camera_at(cam).v_40.ee_addr(), cam);
    race_cam_setup(cam);
}

// orig: L5:0x003298d8 L16:0x002f43e0
void race_cam_orbit(uint32_t cam) {
    const uint32_t d = camera_at(cam).work;
    const uint32_t point = d + 0x80, springs = d + 0x150;
    Vec4 up{};
    vec3_set_length(up, V(HERO_AXIS), -1.0f);
    if (camera_race_work_at(d).orbit_flag == 0 && lbu(HERO + 0x88e) != 0) {
        // the orbit starts: its angles about the way up and the side, and its distance, measured from where the camera is
        camera_race_work_at(d).orbit_flag = 1;
        Vec4 side{}, ahead{}, rel{}, along{}, flat{}, unit{}, turned{};
        vec3_cross_ba(side, V(lwu(HERO_MOBY) + 0xe0), up);
        vec3_set_length(side, side, 1.0f);
        vec3_cross_ba(ahead, up, side);
        vec3_set_length(ahead, ahead, 1.0f);
        vec3_sub(rel, camera_at(cam).position.ref(), camera_race_work_at(point - 0x80).board_point.ref());
        vec3_set_length(along, up, vec3_dot(rel, up));
        vec3_sub(flat, rel, along);
        float yaw = angle_off(vec3_dot(ahead, flat), vec3_length(flat));
        vec3_set_length(unit, flat, 1.0f);
        if (vec3_dot(side, unit) < 0.0f) yaw = -yaw;
        camera_at(cam).f_50 = yaw;
        vec_rotate_axis(turned, ahead, up, yaw);
        const float pitch = angle_off(vec3_dot(turned, rel), vec3_length(rel));
        vec3_set_length(unit, rel, 1.0f);
        camera_at(cam).f_54 = vec3_dot(up, unit) < 0.0f ? pitch : -pitch;
        camera_at(cam).f_58 = vec3_length(rel);
        camera_race_work_at(d).orbit_axis.ref() = ahead;
        // the springs' rests (pi, -1.536, 5), speeds 0, tuning 0.005 / 0.2
        camera_race_work_at(springs - 0x150).orbit_springs = u2f(0x40490fdbu);
        camera_race_work_at(springs - 0x150).f_154 = u2f(0xbfc49809u);
        camera_race_work_at(springs - 0x150).f_158 = 5.0f;
        camera_race_work_at(springs - 0x150).f_164 = 0.0f;
        camera_race_work_at(springs - 0x150).f_170 = u2f(0x3ba3d70au);
        camera_race_work_at(springs - 0x150).f_17c = u2f(0x3e4ccccdu);
        camera_race_work_at(springs - 0x150).f_15c = 0.0f;
        camera_race_work_at(springs - 0x150).f_160 = 0.0f;
        camera_race_work_at(springs - 0x150).f_168 = u2f(0x3ba3d70au);
        camera_race_work_at(springs - 0x150).f_174 = u2f(0x3e4ccccdu);
        camera_race_work_at(springs - 0x150).f_16c = u2f(0x3ba3d70au);
        camera_race_work_at(springs - 0x150).f_178 = u2f(0x3e4ccccdu);
    }
    if (camera_race_work_at(d).orbit_flag != 1) return;
    // the position from the angles and the distance, then the three sprung toward their rests
    Vec4 back{}, turned{}, axis{}, off{};
    vec3_set_length(back, camera_race_work_at(point - 0x80).orbit_axis.ref(), camera_at(cam).f_58);
    vec_rotate_axis(turned, back, up, camera_at(cam).f_50);
    vec3_cross_ba(axis, turned, up);
    vec3_set_length(axis, axis, 1.0f);
    vec_rotate_axis(off, turned, axis, camera_at(cam).f_54);
    vec3_add(camera_at(cam).position.ref(), camera_race_work_at(point - 0x80).board_point.ref(), off);
    camera_at(cam).f_50 = camera_angle_spring(camera_at(cam).f_50, camera_race_work_at(springs - 0x150).orbit_springs, camera_race_work_at(springs - 0x150).f_168, camera_race_work_at(springs - 0x150).f_174, 0.0f, camera_race_work_at(springs - 0x150).f_15c.ee_addr());
    camera_at(cam).f_54 = camera_angle_spring(camera_at(cam).f_54, camera_race_work_at(springs - 0x150).f_154, camera_race_work_at(springs - 0x150).f_16c, camera_race_work_at(springs - 0x150).f_178, 0.0f, camera_race_work_at(springs - 0x150).f_160.ee_addr());
    camera_at(cam).f_58 = camera_spring(camera_at(cam).f_58, camera_race_work_at(springs - 0x150).f_158, camera_race_work_at(springs - 0x150).f_170, camera_race_work_at(springs - 0x150).f_17c, 0.0f, camera_race_work_at(springs - 0x150).f_164.ee_addr());
    if (lbu(HERO + 0x88e) == 0) {  // (the orbit over: the position springs' speeds turned back)
        camera_race_work_at(d).orbit_flag = 0;
        vec3_scale(camera_race_work_at(d).spring_speeds.ref(), camera_race_work_at(d).spring_speeds.ref(), -1.0f);
    }
}

// orig: L5:0x00329ce8 L16:0x002f47f0
void race_cam_follow(uint32_t cam) {
    const uint32_t d = camera_at(cam).work;
    const float rest_lift = camera_race_work_at(d).lift_target;
    const uint32_t lean = d + 0x100;
    const uint32_t par = entry_params(cam);
    const uint32_t point = d + 0x80, dist = d + 0xe0, lift = point + 0x4c;
    Vec4 up{};
    vec3_set_length(up, V(HERO_AXIS), -1.0f);
    Vec4 anchor = camera_race_work_at(point - 0x80).board_point.ref();
    bool followed = false;
    if (camera_race_work_at(d).orbit_flag == 0) {
        // the place behind the point: the camera's offset off the way up kept at the distance, the height along it, the drift
        Vec4 rel{}, along{}, flat{}, place{}, ahead{};
        vec3_sub(rel, camera_at(cam).position.ref(), anchor);
        vec3_set_length(along, camera_race_work_at(d).up.ref(), vec3_dot(rel, camera_race_work_at(d).up.ref()));
        vec3_sub(flat, rel, along);
        vec3_set_length(flat, flat, camera_race_work_at(dist - 0xe0).distance);
        vec3_add(place, anchor, flat);
        vec3_set_length(along, camera_race_work_at(d).up.ref(), camera_race_work_at(dist - 0xe0).height);
        vec3_add(ahead, place, along);
        vec3_add(ahead, ahead, camera_race_work_at(d).drift.ref());
        camera_at(cam).position.x = camera_spring(camera_at(cam).position.x, ahead.x, camera_race_work_at(d).tuning_k, camera_race_work_at(d).tuning_damp, camera_race_work_at(d).f_18, d + 0x0);
        camera_at(cam).position.y = camera_spring(camera_at(cam).position.y, ahead.y, camera_race_work_at(d).tuning_k, camera_race_work_at(d).tuning_damp, camera_race_work_at(d).f_18, camera_race_work_at(d).spring_speeds.y.ee_addr());
        camera_at(cam).position.z = camera_spring(camera_at(cam).position.z, ahead.z, camera_race_work_at(d).tuning_k, camera_race_work_at(d).tuning_damp, camera_race_work_at(d).f_18, camera_race_work_at(d).spring_speeds.z.ee_addr());
        // the way from where the camera was (+0x64) in six steps: the first point the ground holds lifts the height
        Vec4 probe{camera_at(cam).drawn_position[0], camera_at(cam).drawn_position[1], camera_at(cam).drawn_position[2], 0.0f}, step{};
        vec3_sub(step, camera_at(cam).position.ref(), probe);
        vec3_scale(step, step, u2f(0x3e2aaaabu));
        int32_t i = 0;
        for (; i < 6; ++i) {
            if (sphere_collide_v(probe, 0.5f, 0x12, 0) != 0) {
                const float rise = fpu_sub(coll_hit_pushed().z, anchor.z);
                camera_race_work_at(dist - 0xe0).height = camera_spring(camera_race_work_at(dist - 0xe0).height, rise, u2f(0x3d4ccccdu), u2f(0x3e4ccccdu), 0.0f, par + 0x48);
                break;
            }
            vec3_add(probe, probe, step);
        }
        if (i == 6) {  // (nothing in the way: the drift and the height back to theirs)
            for (uint32_t k = 0; k < 3; ++k)
                swc1(d + 0x1b0 + k * 4, camera_spring(lwc1(d + 0x1b0 + k * 4), 0.0f, u2f(0x3ca3d70au), u2f(0x3e4ccccdu), u2f(0x3d4ccccdu),
                                                      d + 0x1c0 + k * 4));
            camera_race_work_at(dist - 0xe0).height = camera_spring(camera_race_work_at(dist - 0xe0).height, camera_race_work_at(d).height_target, u2f(0x3ba3d70au), u2f(0x3e4ccccdu), 0.0f, par + 0x48);
        }
        // the distances toward their targets: the boost's while the board goes fast (+0x30e, speed above 2)
        if (lh(HERO + 0x30e) != 0 && 2.0f < lwc1(HERO + 0x2dc)) {
            camera_race_work_at(dist - 0xe0).distance = step_toward(camera_race_work_at(dist - 0xe0).distance, camera_race_work_at(d).boost_distance, u2f(0x3c75c28fu));
            if (i == 6) camera_race_work_at(dist - 0xe0).height = step_toward(camera_race_work_at(dist - 0xe0).height, camera_race_work_at(d).boost_height, u2f(0x3d4ccccdu));
            camera_race_work_at(lift - 0xcc).lift = step_toward(camera_race_work_at(lift - 0xcc).lift, camera_race_work_at(d).boost_lift, u2f(0x3ca3d70au));
        } else {
            camera_race_work_at(dist - 0xe0).distance = step_toward(camera_race_work_at(dist - 0xe0).distance, camera_race_work_at(d).distance_target, u2f(0x3cf5c28fu));
            camera_race_work_at(dist - 0xe0).height = step_toward(camera_race_work_at(dist - 0xe0).height, camera_race_work_at(d).height_target, u2f(0x3dcccccdu));
            camera_race_work_at(lift - 0xcc).lift = step_toward(camera_race_work_at(lift - 0xcc).lift, rest_lift, u2f(0x3d23d70au));
        }
        followed = true;
    } else {
        // the orbit: the board's facing kept, the distances eased back
        camera_race_work_at(d).v_1a0.copy_from_ee(lwu(HERO_MOBY) + 0xe0);
        camera_race_work_at(dist - 0xe0).distance = step_toward(camera_race_work_at(dist - 0xe0).distance, camera_race_work_at(d).distance_target, u2f(0x3c75c28fu));
        camera_race_work_at(dist - 0xe0).height = step_toward(camera_race_work_at(dist - 0xe0).height, camera_race_work_at(d).height_target, u2f(0x3d4ccccdu));
        camera_race_work_at(lift - 0xcc).lift = step_toward(camera_race_work_at(lift - 0xcc).lift, rest_lift, u2f(0x3ca3d70au));
    }

    race_cam_orbit(cam);
    camera_race_work_at(point - 0x80).board_point.copy_from_ee(camera_race_work_at(d).next_point.ee_addr());
    anchor = camera_race_work_at(point - 0x80).board_point.ref();
    // the basis toward the point lifted; then the lean (sideways, by the board's tilt while it follows and faces the way)
    Vec4 lifted{}, target{}, dir{};
    vec3_set_length(lifted, camera_race_work_at(d).up.ref(), camera_race_work_at(lift - 0xcc).lift);
    vec3_add(target, anchor, lifted);
    vec3_sub(dir, target, camera_at(cam).position.ref());
    vec3_set_length(dir, dir, 1.0f);
    const float facing = vec3_dot(camera_at(cam).rows[0].ref(), dir);
    vec3_cross_ba(camera_at(cam).rows[1].ref(), dir, up);
    vec3_set_length(camera_at(cam).rows[1].ref(), camera_at(cam).rows[1].ref(), 1.0f);
    vec3_cross_ba(camera_at(cam).rows[2].ref(), camera_at(cam).rows[1].ref(), dir);
    float tilt = 0.0f;
    if (followed && !(abs_f(facing) < 0.5f) && lbu(HERO + 0x88d) == 0) {
        Vec4 board{}, part{};
        vec3_set_length(board, V(lwu(HERO_MOBY) + 0xc0), 1.0f);
        vec3_set_length(part, camera_at(cam).rows[2].ref(), vec3_dot(board, camera_at(cam).rows[2].ref()));
        vec3_sub(board, board, part);
        tilt = fpu_mul(vec3_dot(board, camera_at(cam).rows[1].ref()), lwc1(lean_scale()));
    }
    camera_race_work_at(lean - 0x100).lean = camera_spring(camera_race_work_at(lean - 0x100).lean, tilt, camera_race_work_at(lean - 0x100).f_134, camera_race_work_at(lean - 0x100).f_138, camera_race_work_at(lean - 0x100).f_13c, camera_race_work_at(lean - 0x100).lean_spring.ee_addr());
    if (u2f(0x3727c5acu) < abs_f(camera_race_work_at(lean - 0x100).lean)) {
        Vec4 shift{};
        vec3_set_length(shift, camera_at(cam).rows[1].ref(), camera_race_work_at(lean - 0x100).lean);
        vec3_add(target, target, shift);
    }
    vec3_sub(dir, target, camera_at(cam).position.ref());
    vec3_set_length(camera_at(cam).rows[0].ref(), dir, 1.0f);
    vec3_cross_ba(camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref(), up);
    vec3_set_length(camera_at(cam).rows[1].ref(), camera_at(cam).rows[1].ref(), 1.0f);
    vec3_cross_ba(camera_at(cam).rows[2].ref(), camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref());
}

// orig: L5:0x0032a758 L16:0x002f5260
void race_cam_update(uint32_t cam) {
    race_cam_anchor(cam);
    race_cam_follow(cam);
}

}  // namespace rac1
