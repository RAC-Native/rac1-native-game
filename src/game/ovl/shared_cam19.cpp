// Camera type 19, a scripted fly-through: one port of the copies Orxon (L10), Gemlik (L13), Oltanis (L14) and Quartu (L15)
// carry (the same code relinked; compared with the relocated fields masked; Oltanis's accept calls its own first copy of
// the zone test, the same code as its second). What they name is the engine's (OV: the camera records 0x15ef50, the
// screen fade 0x15f3fc and its flag 0x15f404, the moby table 0x15ffd8, the camera's matrix source 0x166e04 and its
// rotation 0x166fd0, the field of view 0x16caf0, the letterbox speed 0x166ed8, the paths 0x1b04b0) or the base ELF's (bare:
// the hero 0x13f3d0 / 0x13f5e0 and his moby 0x1413d0, the frame time 0x15ed6c). Header shared_cam19.h.
//
// The camera's data (+0x1c of its record): its zone (sphere +8, box +0xc, cylinder +0x10, polygon +0x14; -1 none), the
// camera's path +0x20, the look path +0x24, the looked-at moby +0x28 with an offset +0x2c, its started / done flags +0x38 /
// +0x39, the frames it lasts +0x3a and its speed +0x3c, "ends with the fade" +0x40, the hero's states +0x44 / +0x48 it
// waits for, "the hero stays" +0x4c. The camera's state block (camera+0x70): two springs +0 / +0x20 (rate, damping, a
// vector), the path's leg +0x40 and its fraction +0x44, the two paths' lengths +0x48 / +0x4c, the distance flown +0x50, the
// phase +0x54 (0 fading in, 1 flying, 2 fading out, 3 done), the timer +0x56, the field of view's eight path points
// +0x58 (halves, -1 none) with their angles +0x68, the starting field of view +0x88.
#include <game/hero/hero.h>
#include <game/ovl/shared_cam19.h>

#include <game/math/vecmath.h>
#include <game/ovl/enemy_749.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/level/level_data.h>
#include <game/level/level_read.h>
#include <game/level/level_write.h>
#include <game/camera/cameras.h>

namespace rac1 {

namespace {

uint32_t cam_data(uint32_t cam) { return lvd::camera_data_of(lvd::camera(camera_at(cam).level_index)); }
uint32_t level_path(int32_t idx) { return lvd::path(idx); }

// the field of view from its angle in degrees (the projection's tan of the half angle)
void set_view_angle(float half) {
    swc1(OV(0x0016caf0), fpu_div(sin_vu(half), cos_vu(half)));
    projection_setup();
}

// the leg lengths of `path` into its points' w (the last's back to the first), their sum but the last into `total`
void measure_path(uint32_t path, uint32_t total) {
    for (int32_t k = 0; k < lvd::path_n(path); ++k) {
        const int32_t next = ee_rem(k + 1, lvd::path_n(path));
        const float len = vec3_distance(lvd::path_row(path + (static_cast<uint32_t>(k) << 4) + 0x10), lvd::path_row(path + (static_cast<uint32_t>(next) << 4) + 0x10));
        lvd::set_path_f32(path + (static_cast<uint32_t>(k) << 4) + 0x1c, len);
        if (k < lvd::path_n(path) - 1) swc1(total, fpu_add(lwc1(total), len));
    }
}

// the camera's rows from its look direction `dir`: forward, side (with the up `up`), up
void aim(uint32_t cam, uint32_t dir, uint32_t up) {
    vec3_scale(V(up), hero_view().up.ref(), -1.0f);
    vec3_set_length(camera_at(cam).rows[0].ref(), V(dir), 1.0f);
    vec3_cross_ba(camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref(), V(up));
    vec3_set_length(camera_at(cam).rows[1].ref(), camera_at(cam).rows[1].ref(), 1.0f);
    vec3_cross_ba(camera_at(cam).rows[2].ref(), camera_at(cam).rows[1].ref(), camera_at(cam).rows[0].ref());
}

// the looked-at moby's point (its position plus the offset turned by the camera's rotation) into `at`, through `off`
void moby_point(uint32_t data, uint32_t off, uint32_t at) {
    const uint32_t mob = lwu(OV(0x0015ffd8)) + (lwu(data + 0x28) << 8);
    swc1(off, lwc1(data + 0x2c));
    swc1(off + 4, lwc1(data + 0x30));
    sw(off + 0xc, 0);
    swc1(off + 8, lwc1(data + 0x34));
    mat3_transform(V(off), V(off), camera_view().rows.ref());
    vec3_add(V(at), V(mob + 0x10), V(off));
}
}  // namespace

// orig: L10:0x002f5a78 L13:0x00316f80 L14:0x003141c8 L14:0x00314e20 L15:0x002f7958
int32_t cam_type19_zone(uint32_t cam) {
    const uint32_t d = cam_data(cam);
    int32_t in;
    if (lw(d + 0xc) >= 0) in = point_in_box_ref(hero_view().pos, lw(d + 0xc));
    else if (lw(d + 0x10) >= 0) in = point_in_cylinder(hero_view().pos.ee_addr(), lw(d + 0x10));
    else if (lw(d + 8) >= 0) in = point_in_sphere(hero_view().pos.ee_addr(), lw(d + 8));
    else if (lw(d + 0x14) >= 0) {
        const uint32_t poly = level_path(lw(d + 0x14));
        in = point_in_polygon_v(hero_view().pos.ref(), poly + 0x10, lvd::path_n(poly));
    } else {
        return lbu(d + 0x38) != 0 && lbu(d + 0x39) == 0 ? 1 : 0;
    }
    return in != 0 ? 1 : 0;
}

// Never once done (+0x39); while started (+0x38) only from a camera of type 0x13; not from a camera of a higher priority
// (+0x7c) that is not ending (+0x7e); then the hero in the zone and in the states it waits for (his moby's +0xc / +4).
// orig: L10:0x002f65f8 L13:0x00317b00 L14:0x00314d48 L15:0x002f84d8
int32_t cam_type19_accept(uint32_t cam, uint32_t other) {
    const uint32_t d = cam_data(cam);
    if (lbu(d + 0x39) != 0) return -1;
    if (lbu(d + 0x38) != 0 && camera_at(other).type != 0x13) return 1;
    if (other != 0 && camera_at(other).request == 0 && !(camera_at(other).priority < camera_at(cam).priority)) return 0;
    if (cam_type19_zone(cam) == 0) return 0;
    if (lw(d + 0x48) >= 0 && hero_view().substate != lw(d + 0x48)) return 0;
    if (lw(d + 0x44) >= 0 && hero_view().state != lw(d + 0x44)) return 0;
    return 1;
}

// Started: the state block cleared, the timer from +0x3a, the field of view's points from the camera path's points whose
// w (an angle in degrees, 0..180; above: the starting view) is set, the paths' leg lengths and totals (the speed +0x3c
// from the frames), the springs, the camera's matrix from the current one; the hero stopped (state 0x72) unless he stays.
// orig: L10:0x002f5b58 L13:0x00317060 L14:0x003142a8 L15:0x002f7a38
void cam_type19_init(uint32_t cam) {
    const uint32_t d = cam_data(cam);
    sb(d + 0x38, 1);
    const uint32_t st = camera_at(cam).work;
    const uint32_t blk = st + 0x40, points = st + 0x58;
    for (uint32_t o = 0; o < 0x14; o += 4) sw(blk + o, 0);
    camera_fly_work_at(blk - 0x40).phase = 0;
    camera_fly_work_at(blk - 0x40).timer = static_cast<uint32_t>(frame_scale_i(lh(d + 0x3a)));
    for (uint32_t k = 0; k < 8; ++k) {
        camera_fly_work_at(st).fov_angles[k].set_as<uint32_t>(0);
        camera_fly_work_at(st).fov_points[k] = 0xffff;
    }
    const float half_view = atan2_f(1.0f, lwc1(OV(0x0016caf0)));
    camera_fly_work_at(points - 0x58).start_fov = fpu_add(half_view, half_view);
    if (lw(d + 0x20) >= 0) {
        const uint32_t path = level_path(lw(d + 0x20));
        uint32_t slot = 0;
        for (int32_t k = 0; k < lvd::path_n(path); ++k) {
            const uint32_t pt = path + (static_cast<uint32_t>(k) << 4);
            const float deg = lvd::path_f32(pt + 0x1c);
            if (0.0f < deg) {
                // (the angle stored first, then, above 180, the starting view's in its place, read after that store: a ninth
                // view point's angle lands on the starting view +0x30, which it then reads)
                camera_fly_work_at(st).fov_angles[slot] = deg;
                if (180.0f < deg) camera_fly_work_at(st).fov_angles[slot] = fpu_mul(camera_fly_work_at(points - 0x58).start_fov, u2f(0x42652ee0u));
                camera_fly_work_at(st).fov_points[slot] = static_cast<uint32_t>(k);
                ++slot;
            }
            const int32_t next = ee_rem(k + 1, lvd::path_n(path));
            const float len = vec3_distance(lvd::path_row(pt + 0x10), lvd::path_row(path + (static_cast<uint32_t>(next) << 4) + 0x10));
            lvd::set_path_f32(pt + 0x1c, len);
            if (k < lvd::path_n(path) - 1) camera_fly_work_at(blk - 0x40).path_length = fpu_add(camera_fly_work_at(blk - 0x40).path_length, len);
        }
    }
    if (lh(d + 0x3a) > 0)
        swc1(d + 0x3c, fpu_mul(fpu_div(camera_fly_work_at(blk - 0x40).path_length, int_to_float(frame_scale_i(lh(d + 0x3a)))), 60.0f));
    if (lw(d + 0x24) >= 0) measure_path(level_path(lw(d + 0x24)), camera_fly_work_at(blk - 0x40).look_path_length.ee_addr());
    for (const uint32_t spring : {st, st + 0x20}) {
        swc1(spring, u2f(0x3cf5c28fu));
        swc1(spring + 4, 0.2f);
        vec_clear(V(spring + 0x10));
    }
    const uint32_t src = camera_view().previous;
    camera_at(cam).position.copy_from_ee(camera_at(src).position.ee_addr());
    camera_at(cam).rows[0].copy_from_ee(src);
    camera_at(cam).rows[1].copy_from_ee(camera_at(src).rows[1].ee_addr());
    camera_at(cam).rows[2].copy_from_ee(camera_at(src).rows[2].ee_addr());
    if (lw(d + 0x4c) == 0) hero_set_state(0x72, 1);
}

// Phase 0 fades the screen in (0.05 a frame); faded, the camera goes to its path's first point looking at the moby or
// the look path's first point (phase 1). Phase 1 / others fade back out and fly: along the camera path at its speed, the
// field of view eased between the path's view points by the distance along the legs, the look point the moby's or as far
// along the look path as the camera along its own; at the path's end, when the timer runs out (or nears 20 frames with
// "ends with the fade"), or once done, phase 2. Phase 2 fades in again, then ends (phase 3: the starting view back, done
// +0x39, the letterbox opening, the camera ending +0x7e 4, the hero free unless he stays) and, with "ends with the fade",
// keeps flying meanwhile.
// orig: L10:0x002f5f18 L13:0x00317420 L14:0x00314668 L15:0x002f7df8
void cam_type19_update(uint32_t cam) {
    const uint32_t st = camera_at(cam).work;
    const uint32_t points = st + 0x58, blk = st + 0x40;
    const uint32_t d = cam_data(cam);
    const uint32_t fade = OV(0x0015f3fc);
    const uint32_t sp = ee_stack_alloc(0x120);
    const uint32_t was = sp, dir = sp + 0x10, up = sp + 0x20, at = sp + 0x30;
    const int32_t phase = camera_fly_work_at(blk - 0x40).phase;
    if (phase == 0) {
        const float f = fpu_add(lwc1(fade), 0.05f);
        swc1(fade, f);
        if (1.0f <= f) {
            const uint32_t path = level_path(lw(d + 0x20));
            const uint32_t look = level_path(lw(d + 0x24));
            swc1(fade, 1.0f);
            sw(OV(0x0015f404), 1);
            camera_fly_work_at(blk - 0x40).phase = 1;
            lvd::path_copy_row(camera_at(cam).position.ee_addr(), path + 0x10);
            // (here the direction is sp+0 and the up sp+0x10)
            if (lw(d + 0x28) >= 0) {
                moby_point(d, dir, up);
                vec3_sub(V(sp), V(up), camera_at(cam).position.ref());
            } else {
                vec3_sub(V(sp), lvd::path_row(look + 0x10), camera_at(cam).position.ref());
            }
            aim(cam, sp, dir);
        }
        ee_stack_free(0x120);
        return;
    }
    if (phase == 3) {
        ee_stack_free(0x120);
        return;
    }
    bool fly;
    if (phase == 2) {
        const float f = fpu_add(lwc1(fade), 0.05f);
        swc1(fade, f);
        if (1.0f <= f) {
            camera_fly_work_at(blk - 0x40).phase = 3;
            swc1(fade, 1.0f);
            set_view_angle(fpu_mul(camera_fly_work_at(points - 0x58).start_fov, 0.5f));
            sb(d + 0x39, 1);
            camera_view().f_166ed8 = 0.05f;
            camera_at(cam).request = 4;
            sw(OV(0x0015f404), 0);
            if (lw(d + 0x4c) == 0) hero_set_state(0, 1);
        }
        fly = lw(d + 0x40) != 0;
    } else {
        const float f = fpu_sub(lwc1(fade), 0.05f);
        swc1(fade, f);
        if (f < 0.0f) swc1(fade, 0.0f);
        fly = true;
    }
    if (!fly) {
        ee_stack_free(0x120);
        return;
    }

    const uint32_t path = level_path(lw(d + 0x20));
    const uint32_t pos = cam + 0x30;
    lq_sq(was, camera_at(cam).position.ee_addr());
    int32_t ended;
    {
        int32_t leg = camera_fly_work_at(blk - 0x40).leg;
        float frac = camera_fly_work_at(blk - 0x40).leg_fraction;
        ended = path_advance_v(path, camera_at(pos - 0x30).position.ref(), &leg, &frac, 0, fpu_mul(lwc1(d + 0x3c), lwc1(0x0015ed6c)));
        camera_fly_work_at(blk - 0x40).leg = static_cast<uint32_t>(leg);
        camera_fly_work_at(blk - 0x40).leg_fraction = frac;
    }
    bool done = ended != 0;
    if (camera_fly_work_at(blk - 0x40).timer != 0) {
#if defined(__WIIU__)
        if (timer_tick_i16(ee_ref<int16_t>(camera_fly_work_at(blk - 0x40).timer.ee_addr())) != 0) done = true;
#else
        if (timer_tick_i16(*static_cast<int16_t*>(ee_ram_ptr(camera_fly_work_at(blk - 0x40).timer.ee_addr()))) != 0) done = true;
#endif
        else if (lw(d + 0x40) != 0 && camera_fly_work_at(blk - 0x40).timer < frame_scale_i(float_to_int(20.0f))) done = true;
    }
    if (lbu(d + 0x39) != 0) done = true;
    if (done) {
        camera_fly_work_at(blk - 0x40).phase = 2;
        if (lw(d + 0x40) == 0) {
            ee_stack_free(0x120);
            return;
        }
    }

    // the field of view: between the view points around the camera's leg
    if (camera_fly_work_at(points - 0x58).fov_points[0] >= 0 && camera_fly_work_at(points - 0x58).fov_points[1] >= 0) {
        int32_t i = 0;
        for (;;) {
            const int32_t leg = camera_fly_work_at(blk - 0x40).leg;
            const int32_t a = camera_fly_work_at(st).fov_points[i];
            const int32_t next = i + 1;
            if (!(leg < a)) {
                const int32_t b = camera_fly_work_at(st).fov_points[next];
                if (leg < b) {
                    float from_a = 0.0f;
                    for (int32_t k = a; k < leg; ++k) from_a = fpu_add(from_a, lvd::path_f32(path + (static_cast<uint32_t>(k) << 4) + 0x1c));
                    float span = from_a;
                    from_a = fpu_add(from_a, camera_fly_work_at(blk - 0x40).leg_fraction);
                    for (int32_t k = leg; k < b; ++k) span = fpu_add(span, lvd::path_f32(path + (static_cast<uint32_t>(k) << 4) + 0x1c));
                    const float deg = cos_ease(camera_fly_work_at(st).fov_angles[i], camera_fly_work_at(st).fov_angles[next],
                                               fpu_div(from_a, span));
                    set_view_angle(fpu_mul(fpu_mul(deg, u2f(0x3c8efa35u)), 0.5f));
                }
            }
            if (!(next < 7) || camera_fly_work_at(st).fov_points[next] < 0 || camera_fly_work_at(st).fov_points[next + 1] < 0) break;
            i = next;
        }
    }

    const float flown = fpu_add(camera_fly_work_at(blk - 0x40).distance, vec3_distance(V(was), camera_at(pos - 0x30).position.ref()));
    camera_fly_work_at(blk - 0x40).distance = flown;
    if (lw(d + 0x28) >= 0) {
        moby_point(d, up, at);
        vec3_sub(V(dir), V(at), camera_at(pos - 0x30).position.ref());
    } else {
        const float along = fpu_mul(fpu_div(flown, camera_fly_work_at(blk - 0x40).path_length), camera_fly_work_at(blk - 0x40).look_path_length);
        sw(sp + 0x40, 0);
        sw(sp + 0x44, 0);
        const uint32_t look = level_path(lw(d + 0x24));
        int32_t leg = lw(sp + 0x40);
        float frac = lwc1(sp + 0x44);
        path_advance_v(look, V(up), &leg, &frac, 0, along);
        sw(sp + 0x40, static_cast<uint32_t>(leg));
        swc1(sp + 0x44, frac);
        sub_001f6c30(up, 0.2f);
        debug_stub_1f6c28();
        vec3_sub(V(dir), V(up), camera_at(pos - 0x30).position.ref());
    }
    aim(cam, dir, up);
    ee_stack_free(0x120);
}

}  // namespace rac1
