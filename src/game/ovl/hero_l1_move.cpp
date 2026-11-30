// Novalis's (level 1) variants of the hero's movement functions: Veldin's code minus
// the features Novalis's build does not have (the +0x20a4 movement modes 1 / 2, the +0x12e2 flag,
// states 0x2d / 0x3f / 0x4c, the lava surface, sub-state 0xf). Addresses are Novalis's.
#include <game/collision/collision.h>
#include <game/enhance/advanced.h>
#include <game/hero/hero.h>
#include <game/ovl/hero_l1.h>
#include <game/lib/libvu0.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

namespace rac1 {

// Pick the hero's gait targets (PLAYER+0x228/0x22c/0x230) from the movement mode +0x20a4 (0 on foot,
// 3; Novalis's build has no modes 1 / 2) and the current state, then ease the live values
// PLAYER+0x220/0x224 towards them and spring the height PLAYER+0x234 (Veldin's 0x211380).
// Aridia's build (L2:0x002203e8) is the same code without the sub-state 0x11 / 0x12 branch (+0x22c / +0x228 cleared).
// orig: L1:0x00231ae0 L2:0x002203e8
// equipped boots/mode PLAYER+0x20a4 and the current state, then ease the live values
// PLAYER+0x220/0x224 towards them and spring the height PLAYER+0x234 (unless the hero is
// standing on a moving platform far from its anchor).
void hero_gait_update_l1() {
    switch (hero_view().form) {
    case 0:
        hero_view().float_228 = u2f(0x3f4ccccdu); hero_view().float_230 = u2f(0x3ee66666u); hero_view().float_22c = u2f(0x3f333333u);
        break;
    case 3:
        hero_view().float_228 = u2f(0x3f4ccccdu); hero_view().float_230 = u2f(0x3ee66666u); hero_view().float_22c = u2f(0x3f19999au);
        break;
    default:
        break;
    }
    const int32_t sub = hero_view().substate;
    if (sub == 4) {
        if (hero_view().word_420 < hero_view().state_frames && hero_view().half_41e == 0) hero_view().float_22c = hero_view().float_434;
    } else {
        const int32_t st = hero_view().state;
        if (st == 6) {
            hero_view().float_22c = 0.5f;
        } else if (st == 4) {
            hero_view().float_228 = u2f(0x3eb33334u);
        } else if (!on_aridia() && static_cast<uint32_t>(sub - 0x11) < 2u) {
            hero_view().float_22c.set_as<uint32_t>(0);
            hero_view().float_228.set_as<uint32_t>(0);
        } else if (hero_view().state == 0x7f) {
            hero_view().float_230 = u2f(0x3f4ccccdu);
        }
    }
    if (hero_view().byte_257 != 0 && hero_view().word_2094 != 0x12 && hero_view().substate != 0x11 && hero_view().byte_12e4 == 0) {
        const float d = vec2_distance(hero_view().vec_210.ref(), hero_view().pos.ref());
        if (!(hero_view().radius * 0.5f < d)) return;
    }
    const float r = u2f(0x3ca3d70au);
    approach_f(hero_view().float_220.ee_addr(), hero_view().float_228, lwc1(0x0015ed60) * r);
    approach_f(hero_view().float_224.ee_addr(), hero_view().float_22c, lwc1(0x0015ed60) * r);
    const float t = lwc1(0x0015ed64);
    spring_to(hero_view().radius.ee_addr(), hero_view().float_238.ee_addr(), hero_view().float_230, t * r, t * u2f(0x3e99999au), lwc1(0x0015ed6c) * 4.0f);
}

// Stick move (hero_stick_move mode 0, scale 1) with the speed PLAYER+0x190 mapped per state (Veldin's
// 0x211be8 without state 0x3f): the walk/run speed of the table 0x17bdb8 (+8 below +0xc, else +0x18)
// times vm, and in state 0x73 max(0.8 x, 2.5 vm).
// Aridia's build (L2:0x00220b80) keeps state 0x3f (the beam) and has no state 0x73 clause.
// orig: L1:0x00232290 L2:0x00220b80
// mapped per state: state 0x3f: max(3.5 vm * stick, 2 vm); otherwise the walk/run speed of the
// table 0x17bdb8 (+8 below +0xc, else +0x18) times vm, and in state 0x73 max(0.8 x, 2.5 vm).
void hero_stick_speed_l1() {
    hero_stick_move(0, 1.0f);
    if (on_aridia() && hero_view().state == 0x3f) {
        const float vm = lwc1(0x0015ed6c);
        const float lo = vm + vm;
        const float v = vm * 3.5f * hero_view().target_speed;
        hero_view().target_speed = v < lo ? lo : v;
        return;
    }
    const float s = hero_view().target_speed;
    if (0.0f < s) {
        constexpr OvConst<0x0017bdb8u> T{};
        const float v = s < lwc1(T + 0xc) ? lwc1(T + 8) : lwc1(T + 0x18);
        hero_view().target_speed = v * lwc1(0x0015ed6c);
    }
    if (on_aridia() || hero_view().state != 0x73) return;
    const float v = hero_view().target_speed * u2f(0x3f4ccccdu);
    const float lo = lwc1(0x0015ed6c) * 2.5f;
    hero_view().target_speed = v < lo ? lo : v;
}

// Veldin's 0x212318 without the movement mode 1 / 2 probe sizes.
// orig: L1:0x00232978 L2:0x00221258
void hero_wall_slide_l1(int32_t facing) {
    if (hero_view().half_308 != 0) return;
    if (sub_002339d0(hero_view().move_vel.ee_addr()) < lwc1(0x0015ed6c) * u2f(0x3dcccccdu)) return;
    float lift = u2f(0x3ebd70a4u), len = 0.5f;
    if (static_cast<uint32_t>(hero_view().substate - 0x11) < 2u) {
        lift = 0.0f;
        len = u2f(0x3f333333u);
    }
    Vec4 s1 = hero_view().pos.ref();
    s1.z = s1.z + lift;
    Vec4 s2 = hero_view().pos.ref();
    s2.z = s2.z + lift * u2f(0x3e99999au);
    Vec4 a{0.0f, 0.0f, 0.0f, 0.0f}, b{0.0f, 0.0f, 0.0f, 0.0f};
    if (facing == 0 && !(vec2_length(hero_view().move_vel.ref()) < u2f(0x3c23d70au))) {
        a = hero_view().move_vel.ref();
        a.z = 0.0f;
        vec3_scale(a, a, fpu_div(len, vec2_length(a)));
        b = a;
        vec3_scale(b, b, u2f(0x3fb33333u));
    } else {
        const float k = u2f(0x3fb33333u);
        a.x = cos_vu(hero_view().rot.z) * len;
        a.y = sin_vu(hero_view().rot.z) * len;
        a.z = 0.0f;
        b.x = cos_vu(hero_view().rot.z) * len * k;
        b.y = sin_vu(hero_view().rot.z) * len * k;
        b.z = 0.0f;
    }
    vec3_add(a, a, s1);
    int32_t surf = -1;
    vec3_add(b, b, s2);
    if (segment_collide_v(s2, b, 4, hero_view().moby, nullptr) != 0 && 0 < coll_hit_flags_signed()) surf = sub_001f35d8();
    float pitch = 0.0f;
    if (segment_collide_v(s1, a, 4, hero_view().moby, nullptr) != 0 && 0 < coll_hit_flags_signed()) {
        pitch = atan2_f(coll_hit_normal().z, vec2_length(coll_hit_normal()));
    }
    if (!(u2f(0x3f5f66f3u) <= pitch) && surf != 8 && surf != 0xc) return;
    coll_hit_clear_normal_z();
    hero_view().word_240 = coll_hit_moby();
    Vec4 n = coll_hit_normal();
    vu0_normalize(n, n);
    coll_hit_set_normal(n);
    const float into = -hero_view().move_vel.x * n.x - hero_view().move_vel.y * n.y;
    if (!(0.0f < into)) return;
    vec3_scale(n, n, into);
    coll_hit_set_normal(n);
    vec3_add(hero_view().move_vel.ref(), hero_view().move_vel.ref(), n);
}

// Veldin's 0x2127b8 without the lava surface (kind 3: +0x2f4) and the deadly-water check of states 0x7c / 0x7d.
// Aridia's build (L2:0x002216a0) has the lava surface's own probe (surface kind 3: the height +0x2f4,
// a type-4 segment below the hit) but still not the deadly-water check.
// orig: L1:0x00232dc0 L2:0x002216a0
void hero_ground_update_l1() {
    hero_view().ground_normal.z = 1.0f;
    hero_view().half_30e = hero_view().half_30e.as<uint16_t>() + 1u;
    hero_view().half_30c = hero_view().half_30c + 1u;
    hero_view().ground_normal.x.set_as<uint32_t>(0);
    hero_view().ground_normal.y.set_as<uint32_t>(0);
    hero_view().float_2e0.set_as<uint32_t>(0);
    hero_view().ground_z.set_as<uint32_t>(0);
    vec_clear(hero_view().ground_point.ref());
    hero_view().half_30a = 0;
    hero_view().float_2dc = 32.0f;
    hero_view().word_2fc = 0;
    if (hero_view().word_2f8 != 0) hero_view().word_2f8 = static_cast<uint32_t>(hero_view().word_2f8 + 1);
    const float ha = hero_view().radius * (hero_view().substate == 2 ? u2f(0x4039999au) : u2f(0x400ccccdu));
    Vec4 a, b;
    sub_002126b8_v(a, b, hero_view().move_mode == 0 ? 0 : 1, ha, -48.0f);
    // returns whether the airborne counter / water flag tail runs
    auto probe = [&]() -> bool {
        if (segment_collide_v(a, b, 2, hero_view().moby, nullptr) == 0) return true;
        const int32_t snd = sub_001f3608();
        hero_view().byte_12ed = static_cast<uint32_t>(snd != -1 ? snd : 3);
        const int32_t t = sub_001f35d8();
        hero_view().half_12e0 = static_cast<uint32_t>(t);
        if ((static_cast<uint32_t>(t) << 16) == 0) {
            const float h = surface_height_at(coll_hit_point(), &hero_view().vec_280.ref());
            hero_view().water_z = h;
            if (hero_view().pos.z < h && hero_view().word_2f8 <= 0) hero_view().word_2f8 = 1;
            if (segment_collide_v(a, b, 0x24, hero_view().moby, nullptr) == 0) return false;
            int32_t k = sub_001f3608();
            const int32_t lvl = lw(0x0015ed84);
            if (lvl == 1 || lvl == 0x12) k = 3;
            hero_view().byte_12ed = static_cast<uint32_t>(k);
        }
        if (hero_view().half_12e0 == 0xd) {
            const float cz = coll_hit_point().z;
            hero_view().water_z = cz;
            a.z = cz - u2f(0x3c23d70au);
            if (segment_collide_v(a, b, 4, hero_view().moby, nullptr) == 0) return false;
        }
        if (on_aridia() && hero_view().half_12e0 == 3) {
            const float cz = coll_hit_point().z;
            hero_view().float_2f4 = cz;
            a.z = cz - u2f(0x3c23d70au);
            if (segment_collide_v(a, b, 4, hero_view().moby, nullptr) == 0) return false;
        }
        if (hero_view().half_12e0 == 0xb) {
            hero_view().float_2f4 = coll_hit_point().z;
            return false;
        }
        const uint32_t hit = coll_hit_moby();
        if (hit != 0) {
            if (moby_in_range_class_500(hit) != 0) hero_view().half_30a = 1;
            const uint32_t pw = moby_pvar_word0(coll_hit_moby());
            if (pw != 0 && (lhu(pw + 0x1e) & 8) != 0) hero_view().half_30a = 1;
        }
        if (coll_hit_flags_signed() <= 0) return true;
        hero_view().ground_point.ref() = coll_hit_point();
        hero_view().ground_z = coll_hit_point().z;
        hero_view().float_2dc = vec3_distance(hero_view().pos.ref(), hero_view().ground_point.ref());
        hero_view().word_2fc = coll_hit_moby();
        vu0_normalize(hero_view().ground_normal.ref(), coll_hit_normal());
        hero_view().float_2e0 = sub_00233d30_v(coll_hit_normal());
        hero_view().float_2ec = atan2_f(coll_hit_normal().x, coll_hit_normal().y);
        Vec4 d;
        vec3_sub(d, hero_view().ground_point.ref(), hero_view().pos.ref());
        if (0.0f < vec3_dot(d, hero_view().ground_normal.ref())) hero_view().float_2dc = -hero_view().float_2dc;
        if (hero_view().float_2dc < u2f(0x3ca3d70au)) {
            hero_view().half_30c = 0;
            if (hero_view().float_2e0 <= u2f(0x3f5f66f3u) || hero_view().move_mode == 1 || hero_view().substate == 0x16) {
                hero_view().half_30e = 0;
                hero_view().word_a80 = coll_hit_moby();
            }
        }
        return true;
    };
    if (probe()) {
        if (hero_view().half_30e != 0) {
            hero_view().word_300 = 0;
        } else {
            hero_view().word_300 = static_cast<uint32_t>(hero_view().word_300 + 1);
            hero_view().vec_2b0.ref() = hero_view().ground_point.ref();
        }
        if (hero_view().water_z < hero_view().pos.z) hero_view().word_2f8 = 0;
    }
    // the down axis of the move mode
    vec_clear(hero_view().up.ref());
    const uint32_t mode = hero_view().move_mode;
    if (mode == 1) {
        hero_view().up.ref() = hero_view().ground_normal.ref();
        vec3_scale(hero_view().up.ref(), hero_view().up.ref(), -1.0f);
    } else if (mode == 0) {
        hero_view().up.z = -1.0f;
    } else if (mode == 2) {
        vec3_sub(hero_view().up.ref(), hero_view().vec_b0.ref(), hero_view().pos.ref());
        vec3_set_length(hero_view().up.ref(), hero_view().up.ref(), 1.0f);
    }
    hero_view().move_pitch.set_as<uint32_t>(0);
    hero_view().float_2e8.set_as<uint32_t>(0);
    hero_view().floats_2d0[0].set_as<uint32_t>(0);
    hero_view().floats_2d0[1].set_as<uint32_t>(0);
    hero_view().floats_2c8[0].set_as<uint32_t>(0);
    hero_view().floats_2c8[1].set_as<uint32_t>(0);
    hero_view().floats_2c0[0].set_as<uint32_t>(0);
    hero_view().floats_2c0[1].set_as<uint32_t>(0);
    const int32_t sub = hero_view().substate;
    if (sub == 0xf || sub == 0x15 || sub == 6 || sub == 4 || sub == 5 || sub == 3) return;
    if (!(hero_view().float_2dc < 0.25f)) return;
    const float q = u2f(0x3f490fdbu);
    float ang[2];
    sub_00216078_v(hero_view().ground_normal.ref(), ang);
    if (-q < ang[1] && ang[1] < q) hero_view().move_pitch = ang[1];
    if (-q < ang[0] && ang[0] < q) hero_view().float_2e8 = ang[0];
    for (uint32_t i = 0; i < 2; ++i) {
        const float side = i == 1 ? -u2f(0x3fc90fdbu) : u2f(0x3fc90fdbu);
        Vec4 s0{0.0f, 0.0f, 0.0f, 0.0f}, s1{0.0f, 0.0f, 0.0f, 0.0f};
        sub_002335c8_v(s0, u2f(0x3e4ccccdu), side, u2f(0x3ee66666u));
        sub_002335c8_v(s1, u2f(0x3e4ccccdu), side, u2f(0xbee66666u));
        if (segment_collide_v(s0, b, 0x22, hero_view().moby, nullptr) == 0) {
            hero_view().floats_2c0[i].set_as<uint32_t>(0);
            hero_view().floats_2c8[i] = hero_view().move_pitch;
            hero_view().floats_2d0[i] = hero_view().float_2e8;
            continue;
        }
        const float dz = coll_hit_point().z - hero_view().ground_z;
        hero_view().floats_2c0[i] = dz;
        if (u2f(0x3ecccccdu) < abs_f(dz)) hero_view().floats_2c0[i].set_as<uint32_t>(0);
        Vec4 n;
        vu0_normalize(n, coll_hit_normal());
        float sa[2];
        sub_00216078_v(n, sa);
        if (-q < sa[1] && sa[1] < q) hero_view().floats_2c8[i] = sa[1];
        if (-q < sa[0] && sa[0] < q) hero_view().floats_2d0[i] = sa[0];
    }
}

// Push the hero out of geometry (Veldin's 0x2133a8) without the sub-state 0xf sphere.
// Aridia's build (L2:0x00222270) is the same code, also without the sub-state 0x11 arm of the loop, and with the
// collision flags 0x324 (0x24 on Novalis's and Veldin's builds).
// orig: L1:0x00233940 L2:0x00222270
int32_t hero_collide_push_l1(int32_t mode) {
    if (hero_view().word_1cc != 0) return 1;
    const Vec4 old = hero_view().pos.ref();
    Vec4 off;
    vec_clear(off);
    if (hero_view().half_22da != 0) {
        hero_path_push_out();
        hero_view().half_22da = 0;
    }
    if (hero_view().substate != 0x11) {
        const uint32_t mm = hero_view().move_mode;
        if (mm == 0 && hero_view().half_1f8 == 0) {
            off.z = hero_view().float_224;
        } else if (mm == 1 || hero_view().half_1f8 != 0) {
            sub_00233810_v(off, off, u2f(0x3f19999au));
        } else {
            sub_002334d0_v(off, off, -hero_view().float_224);
        }
    }
    vec3_add(hero_view().pos.ref(), hero_view().pos.ref(), off);
    const uint32_t flags = hero_view().state == 0x7f ? 0xd24u : (on_aridia() ? 0x324u : 0x24u);
    for (int32_t n = 0; n < 8; ++n) {
        int32_t hit;
        if (hero_view().move_mode != 0) {
            hit = sphere_collide(hero_view().pos.ee_addr(), lwc1(0x0015ed60) * u2f(0x3ecccccdu), flags, hero_view().moby);
        } else if (!on_aridia() && hero_view().substate == 0x11) {
            hit = sphere_collide(hero_view().pos.ee_addr(), u2f(0x3f19999au), flags, hero_view().moby);
        } else {
            float h = hero_view().float_220 - hero_view().float_224;
            if (h < u2f(0x3d4ccccdu)) h = u2f(0x3d4ccccdu);
            const int32_t a = capsule_collide(hero_view().pos.ee_addr(), hero_view().radius, h, flags, hero_view().moby);
            const int32_t b = sphere_mesh_collide(hero_view().pos.ee_addr(), hero_view().radius);
            hit = a | b;
        }
        if (hit == 0) break;
        hero_view().pos.ref() = coll_hit_pushed();
        hero_view().slope_normal.ref() = coll_hit_normal();
        hero_view().vec_210.ref() = coll_hit_point();
        hero_view().word_23c = coll_hit_moby();
        hero_view().byte_257 = 1;
    }
    vec3_sub(hero_view().pos.ref(), hero_view().pos.ref(), off);
    Vec4 d;
    vec3_sub(d, hero_view().pos.ref(), old);
    if (!(hero_view().radius * 1.5f < vec3_length(d))) return 1;
    if (mode != 0xf) return -1;
    auto clamp = [](float& v) {
        if (512.0f < v) {
            v = 512.0f;
        } else if (v < -512.0f) {
            v = -512.0f;
        }
    };
    clamp(d.x);
    clamp(d.y);
    clamp(d.z);
    vec3_set_length(d, d, hero_view().radius);
    vec3_add(hero_view().pos.ref(), old, d);
    return -1;
}

// Veldin's 0x213880 without the sub-state tests (0xd / 0xe / 0xf) of the velocity limit. Aridia's build
// (L2:0x002226d8) has the 0xd / 0xe tests (no velocity limit in those sub-states) but not 0xf.
// orig: L1:0x00233de0 L2:0x002226d8 L3:0x0020bbd8
void hero_move_integrate_l1() {
    const Vec4 old = hero_view().pos.ref();
    hero_platform_ride();
    const float r = hero_view().radius - u2f(0x3ca3d70au);
    const int32_t st = hero_view().state;
    if (st == 0x22 || st == 0x14) {
        if (hero_view().word_1cc == 0 && r < sub_002339d0(hero_view().move_vel.ee_addr())) vec3_set_length(hero_view().move_vel.ref(), hero_view().move_vel.ref(), r);
        float lim = -hero_view().float_2dc;
        if (sub_00233a78(hero_view().move_vel.ee_addr()) < lim) {
            if (0.0f < lim) lim = 0.0f;
            sub_00233b20(hero_view().move_vel.ee_addr(), hero_view().move_vel.ee_addr(), lim);
        }
    } else {
        const int32_t sub = hero_view().substate;
        if (!((on_aridia() || on_kerwan()) && (sub == 0xd || sub == 0xe)) &&
            hero_view().word_1cc == 0 && r < vec3_length(hero_view().move_vel.ref())) vec3_set_length(hero_view().move_vel.ref(), hero_view().move_vel.ref(), r);
    }
    vec3_add(hero_view().pos.ref(), hero_view().pos.ref(), hero_view().move_vel.ref());
    vec3_add(hero_view().pos.ref(), hero_view().pos.ref(), hero_view().stick_vec.ref());
    vec_clear(hero_view().stick_vec.ref());
    hero_view().word_23c = 0;
    hero_view().byte_257 = 0;
    const float eps = u2f(0x38d1b717u);
    if (vec3_length(hero_view().vec_f0.ref()) <= eps) {
        hero_collide_resolve();
        hero_ground_update();
        vec3_sub(hero_view().vel.ref(), hero_view().pos.ref(), old);
        sub_00212ff0();
    } else {
        hero_ground_update();
    }
    auto project = [](uint32_t dst, const Vec4& v) {  // dst (a move) := v's share along it, >= 0
        vec3_set_length(V(dst), V(dst), 1.0f);
        float d = vec3_dot(V(dst), v);
        if (d < 0.0f) d = 0.0f;
        vec3_set_length(V(dst), v, d);
    };
    vec3_sub(hero_view().vec_110.ref(), hero_view().pos.ref(), old);
    hero_view().move_vel_kept.ref() = hero_view().vec_110.ref();
    hero_view().vec_120.ref() = hero_view().vec_110.ref();
    project(hero_view().vec_110.ee_addr(), hero_view().move_vel.ref());
    Vec4 g = hero_view().move_vel.ref();
    sub_002338d0_v(g, g);
    sub_002338d0(hero_view().move_vel_kept.ee_addr(), hero_view().move_vel_kept.ee_addr());
    project(hero_view().move_vel_kept.ee_addr(), g);
    Vec4 h = hero_view().move_vel.ref();
    sub_00233ba0_v(h, h, 0.0f);
    sub_00233ba0(hero_view().vec_120.ee_addr(), hero_view().vec_120.ee_addr(), 0.0f);
    project(hero_view().vec_120.ee_addr(), h);
    hero_view().float_160 = vec3_length(hero_view().vec_110.ref());
    hero_view().float_164 = vec2_length(hero_view().vec_110.ref());
    const Vec4 v110 = hero_view().vec_110.ref();
    const float up = sub_00213350_v(v110);
    hero_view().float_168 = up;
    if (up < 0.0f) hero_view().float_168 = 0.0f;
    const Vec4 before = hero_view().pos.ref();
    if (eps < vec3_length(hero_view().vec_f0.ref())) {
        vec3_add(hero_view().pos.ref(), hero_view().pos.ref(), hero_view().vec_f0.ref());
        const float fc = hero_view().vec_f0.w;
        vec_clear(hero_view().vec_f0.ref());
        hero_view().vec_f0.w = fc;
        hero_collide_resolve();
        hero_ground_update();
        vec3_sub(hero_view().vel.ref(), hero_view().pos.ref(), old);
        sub_00212ff0();
    }
    vec3_sub(hero_view().vec_140.ref(), hero_view().pos.ref(), before);
    const float fc = hero_view().vec_f0.w;
    hero_view().vec_f0.w.set_as<uint32_t>(0);
    hero_view().vec_140.w = fc;
    vec3_sub(hero_view().vel.ref(), hero_view().pos.ref(), old);
    hero_view().float_16c.set_as<uint32_t>(0);
    if (u2f(0x3b83126fu) < hero_view().float_164) {
        const float k = fpu_div(hero_view().vel.z, hero_view().float_164);
        hero_view().float_16c = k;
        if (0.5f < k) {
            hero_view().float_16c = 0.5f;
        } else if (k < -0.5f) {
            hero_view().float_16c = -0.5f;
        }
    }
    const float cap = lwc1(0x0015ed6c) * 52.0f;
    if (cap < hero_view().float_160) {
        vec3_scale(hero_view().vel.ref(), hero_view().vel.ref(), fpu_div(cap, hero_view().float_160));
        hero_view().float_160 = lwc1(0x0015ed6c) * 52.0f;
    }
}

// Accelerate the hero's horizontal velocity 0x13f430 towards the stick target (Veldin's 0x213e68 without
// the copy of the velocity to +0x50).
// orig: L1:0x00234358 L2:0x00222c68
// target (yaw PLAYER+0x180, speed +0x190) by at most dt x (1..3, faster when reversing);
// modes 1/2: approach the speed along the local frame instead.
void sub_00213e68_l1(float dt) {
    const uint32_t mode = hero_view().move_mode;
    if (mode == 0) {
        const float yaw = hero_view().target_yaw;
        float speed = hero_view().target_speed;
        if (hero_view().substate == 4 && hero_view().half_30a == 0 && hero_view().half_4a4 != 0 &&
            hero_view().byte_257 != 0)
            speed = lwc1(0x0015ed6c) * u2f(0x40066666u);
        if (hero_view().half_30a != 0 && hero_view().state == 0xe && lwc1(0x0015ed6c) < speed) speed = lwc1(0x0015ed6c);
        Vec4 d{0.0f, 0.0f, 0.0f, 0.0f};
        d.x = cos_vu(yaw) * speed;
        d.y = sin_vu(yaw) * speed;
        d.z = hero_view().move_vel.z;
        float f = -(hero_view().move_vel.x * d.x + hero_view().move_vel.y * d.y);
        const float ld = vec2_length(d);
        const float lv = vec2_length(hero_view().move_vel.ref());
        if (ld == 0.0f || lv == 0.0f) f = 0.0f;
        else f = fpu_div(fpu_div(f, ld), lv);
        f = (f + 1.0f) * 1.5f;
        const float lim = hero_view().state == 0x81 ? u2f(0x3fd9999au) : 3.0f;
        if (lim < f) f = lim;
        if (f < 1.0f) f = 1.0f;
        vec3_sub(d, d, hero_view().move_vel.ref());
        const float step = dt * f;
        if (step < vec2_length(d)) vec2_set_length(d, d, step);
        vec3_add(hero_view().move_vel.ref(), hero_view().move_vel.ref(), d);
        const Vec4 t = hero_view().stick_vec.ref();
        hero_view().speed = hero_view().float_168 - sub_00213350_v(t);
        return;
    }
    if (!(mode < 3)) return;
    float s = sub_002339d0(hero_view().move_vel.ee_addr());
    approach_f_v(s, hero_view().target_speed, dt);
    sub_00233ba0(hero_view().move_vel.ee_addr(), hero_view().move_vel.ee_addr(), 0.0f);
    sub_00233708(hero_view().move_vel.ee_addr(), hero_view().move_vel.ee_addr(), s);
}

// Hero horizontal velocity PLAYER+0xe0 per state (Veldin's 0x214658, Novalis's build): 0xa (frozen), 0x10
// (gravity ramp, speed +0x3f4), 0x1c (anim-timed dash +0x45c along the facing), 0xb/0xc (wall jump), 0x11
// (dive along +0x470), else ground steering (no state 0x2d, 0x4c, no +0x12e2 / +0x4a8 slope handling).
// Aridia's build (L2:0x00223450) is the same code plus the state 0x2d clause (turn in place).
// orig: L1:0x00234b40 L2:0x00223450 L3:0x0020c950
// (gravity ramp, speed +0x3f4), 0x1c/0x4c (anim-timed dash +0x45c along the facing), 0xb/0xc
// (wall jump: +0x458 along +0x438 plus +0x454 sideways), 0x11 (dive along +0x470), 0x2d
// (turn in place), else ground steering; then velocity damping (+0x150 = +0x920) and drag.
void hero_horizontal_velocity_l1() {
    const int32_t st = hero_view().state;
    if (st == 0xa) {
        sub_002132b8(u2f(0x3f333333u), lwc1(0x0015ed6c) * 0.0f);
        lq_sq(hero_view().push_vel.ee_addr(), hero_view().stick_vec.ee_addr());
        hero_view().speed = hero_view().float_164;
        return;
    }
    if (st == 0x10) {
        if (frame_scale_i(0x36) < hero_view().state_frames) {
            const float k = lwc1(OV(0x00166c00u - 0x7e90));
            approach_f(hero_view().float_4a0.ee_addr(), k * 25.0f, k * 7.0f);
        }
        if (hero_view().state_frames < frame_scale_i(0x37)) {
            hero_view().target_speed = hero_view().float_3f4;
        } else {
            hero_view().target_speed = lwc1(OV(0x00166c00u - 0x7e94)) * 3.5f;
        }
        const float k = lwc1(0x0015ed70);
        sub_00212088(k * 44.0f, k * 45.0f);
        sub_00233ba0(hero_view().move_vel.ee_addr(), hero_view().move_vel.ee_addr(), 0.0f);
        sub_00233708(hero_view().move_vel.ee_addr(), hero_view().move_vel.ee_addr(), hero_view().speed);
        return;
    }
    if (st == 0x1c) {
        const float t = lwc1(0x0015ed64);
        if (frame_scale_i(0x28) < hero_view().state_frames) {
            sub_00211e30(0, t * u2f(0x3d23d70au), t * u2f(0x3e4ccccdu), lwc1(0x0015ed6c) * u2f(0x41702845u));
            sub_00213e68(lwc1(0x0015ed70) * 20.0f);
        }
        const float at = hero_view().anim_pos;
        if (13.0f <= at && at <= 30.0f) {
            const float k = lwc1(OV(0x00166c00u - 0x7e90));
            if (27.0f < at) {
                approach_f(hero_view().float_45c.ee_addr(), 0.0f, k * 8.0f);
            } else {
                const float vm = lwc1(0x0015ed6c);
                approach_f(hero_view().float_45c.ee_addr(), vm + vm, k * 8.0f);
            }
        }
        hero_view().move_vel.x = cos_vu(hero_view().rot.z) * hero_view().float_45c;
        hero_view().move_vel.y = sin_vu(hero_view().rot.z) * hero_view().float_45c;
        return;
    }
    if (static_cast<uint32_t>(st - 0xb) < 2u) {
        const float t = lwc1(OV(0x00166c00u - 0x7e9c));
        const float vm = lwc1(0x0015ed6c);
        hero_view().target_yaw = hero_view().float_43c;
        sub_00211e30(0, t * u2f(0x3d23d70au), t * u2f(0x3e4ccccdu), vm * u2f(0x40df66f3u));
        if (hero_view().word_450 == 3) {
            hero_view().speed.set_as<uint32_t>(0);
        } else {
            hero_view().speed = hero_view().float_454;
        }
        if (advanced_strafe_flip_active()) {  // enhancement: R&C 3's strafe flip speed
            approach_f(hero_view().float_458.ee_addr(), advanced_strafe_flip_speed(), lwc1(0x0015ed70) * 47.0f);
        } else if (hero_view().state == 0xb) {
            if (hero_view().half_41e != 0 && hero_view().word_44c < frame_scale_i(0xc)) {
                approach_f(hero_view().float_458.ee_addr(), 0.0f, lwc1(OV(0x00166c00u - 0x7e90)) * 8.0f);
            } else {
                approach_f(hero_view().float_458.ee_addr(), lwc1(0x0015ed6c) * u2f(0x40866666u), lwc1(0x0015ed70) * 8.0f);
            }
        }
        hero_view().move_vel.x = cos_vu(hero_view().float_438) * hero_view().float_458;
        hero_view().move_vel.y = sin_vu(hero_view().float_438) * hero_view().float_458;
        const float side = hero_view().float_454 * sin_vu(angle_dist(hero_view().float_43c, hero_view().float_438));
        hero_view().move_vel.x = hero_view().move_vel.x + cos_vu(hero_view().float_43c) * side;
        hero_view().move_vel.y = hero_view().move_vel.y + sin_vu(hero_view().float_43c) * side;
        sub_002132b8(u2f(0x3f333333u), lwc1(0x0015ed6c) * 0.0f);
        lq_sq(hero_view().push_vel.ee_addr(), hero_view().stick_vec.ee_addr());
        return;
    }
    if (st == 0x11) {
        hero_view().target_yaw = hero_view().vec_470.w;
        lq_sq(hero_view().move_dir.ee_addr(), hero_view().vec_470.ee_addr());
        const float t = lwc1(OV(0x00166c00u - 0x7e9c));
        if (frame_scale_i(9) < hero_view().state_frames) {
            sub_00211e30(-1, t * u2f(0x3d2c0831u), t * u2f(0x3e4ccccdu), lwc1(0x0015ed6c) * u2f(0x413de44eu));
        }
        if (!(hero_view().state_frames < frame_scale_i(9))) {
            const float k = u2f(0x409ccccdu);
            if (hero_view().half_308 == 0) {
                hero_view().move_vel.x = cos_vu(hero_view().target_yaw) * (lwc1(0x0015ed6c) * k);
                hero_view().move_vel.y = sin_vu(hero_view().target_yaw) * (lwc1(0x0015ed6c) * k);
            } else {
                sub_00233ba0(hero_view().move_vel.ee_addr(), hero_view().move_vel.ee_addr(), 0.0f);
                Vec4 d;
                vec3_set_length(d, hero_view().move_dir.ref(), lwc1(0x0015ed6c) * k);
                vec3_add(hero_view().move_vel.ref(), hero_view().move_vel.ref(), d);
            }
        }
        hero_view().speed = hero_view().float_164;
        return;
    }
    if ((on_aridia() || on_kerwan()) && st == 0x2d) {  // (Aridia's build only: turn in place)
        const float t = lwc1(0x0015ed64);
        const float vm = lwc1(0x0015ed6c);
        float yaw = hero_view().rot.z;
        hero_view().turn_rate = spring_angle_v(yaw, hero_view().yaw_vel.ee_addr(), 0, hero_view().target_yaw, t * u2f(0x3c9374bcu), t * u2f(0x3e4ccccdu), vm * u2f(0x40ea927fu));
        sub_002091d8(0.0f, 0.0f, angle_sub(yaw, hero_view().rot.z));
    } else {
        const float t = lwc1(OV(0x00166c00u - 0x7e9c));
        sub_00211e30(0, t * u2f(0x3d23d70au), t * u2f(0x3e4ccccdu), hero_view().float_414);
    }
    sub_002132b8(u2f(0x3f333333u), lwc1(0x0015ed6c) * 0.0f);
    lq_sq(hero_view().push_vel.ee_addr(), hero_view().stick_vec.ee_addr());
    const float slow = lwc1(OV(0x0017bdd0)) * lwc1(0x0015ed6c) * u2f(0x3e4ccccdu);
    const float k = lwc1(0x0015ed70);
    float drag = k * 20.0f;
    if (hero_view().target_speed < slow) {
        if (hero_view().substate == 2) {
            const float rate = hero_view().float_944;
            float sp = vec2_length(hero_view().move_vel.ref());
            approach_f_v(sp, 0.0f, rate);
            vec2_set_length(hero_view().move_vel.ref(), hero_view().move_vel.ref(), sp);
            return;
        }
        drag = hero_view().half_30a == 0 ? k + k : k * 6.0f;
        if (advanced_rac3_movement()) drag = hero_view().half_30a == 0 ? k * 8.0f : k * 11.0f;  // enhancement: R&C 3's air braking
    }
    sub_00213e68(drag);
}

}  // namespace rac1
