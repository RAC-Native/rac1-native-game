// Novalis's (level 1) hero_set_state: Veldin's 0x2223f8 in Novalis's build (L1:0x0023cf98),
// without the states and features Novalis does not have. Addresses in the block comments are
// Novalis's.
#include <game/enhance/advanced.h>
#include <game/enhance/fixes102.h>
#include <game/hero/hero.h>
#include <game/hero/hero_state.h>
#include <game/ovl/hero_l1.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/port_stubs.h>

namespace rac1 {

namespace {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
constexpr PlayerHero P{};
#else
constexpr uint32_t P = g::PLAYER;
#endif

// the default animation for idle-like states: the "stand" set of the current item
// (sub_00205000), blended over 18 frames when that set is 0x54, else with the set's default
// orig: L1:0x0023cf98 (shared tail)
void idle_anim() {
    if (sub_00205000(0) == 0x54) {
        const uint32_t set = sub_00205000(0);
        hero_anim_set(set, 0, static_cast<float>(frame_scale_i(0x12)));
        return;
    }
    hero_anim_set(sub_00205000(0), 0, -1.0f);
}

void copy_vel_150() { hero_view().push_vel.ref() = hero_view().vec_110.ref(); }
void copy_vel_150_from_100() { hero_view().push_vel.ref() = hero_view().vel.ref(); }

// the stop animation (set 6, or 5 for the mid-length jump of item kind 4 with +0xaa8 in (3, 16)),
// kept-pose blend over 9 frames
// orig: L1:0x0023cf98 (states 3 / 0x66)
void stop_anim(uint32_t kind) {
    const float t = hero_view().anim_pos;
    uint32_t set = 6;
    if (sub_002050b8(kind) == 4 && 3.0f < t && t < 16.0f) set = 5;
    hero_anim_set(set, 4, static_cast<float>(frame_scale_i(9)));
}

// play `set` (mode 3) and start the hero moby's scripted rate from table 0x17bdf0 (row +0xaa0,
// step +0xaa4, advanced)
// orig: L1:0x0023cf98 (shared tail 0x2400f0)
void scripted_anim(uint32_t set, float blend) {
    hero_anim_set(set, 3, blend);
    const uint32_t row = hero_view().scripted_rate_row * 100u, k = hero_view().scripted_rate_step;
    swc1(hero_view().moby + 0x54, lwc1(OV(0x0017bdf0) + (k << 2) + row));
    hero_view().scripted_rate_step = k + 1;
}

// re-enter a different state instead (the entry of this one is abandoned: returns 0)
// orig: L1:0x0023cf98 (the `jal 0x23cf98; li v0, 0` exits)
int32_t redirect(uint32_t state) {
    hero_set_state(state, 1);
    return 0;
}
// the arc parameters shared by the jump family: rise height +0x430 (= +0x488), peak +0x48c,
// rise time +0x420, the +0x434 / +0x440 / +0x444 / +0x448 shape terms and the +0x498 timer
// orig: L1:0x0023cf98 (block 0x23e7e8)
void jump_arc(float h, float peak, int32_t t420, float a434, float a440, float a444, float a448, int32_t t498) {
    hero_view().float_430 = h;
    hero_view().word_420 = static_cast<uint32_t>(frame_scale_i(t420));
    hero_view().float_434 = a434;
    hero_view().float_440 = a440;
    hero_view().float_444 = a444;
    hero_view().float_448 = a448;
    hero_view().float_48c = peak;
    hero_view().float_488 = h;
    hero_view().half_498 = static_cast<uint32_t>(frame_scale_i(t498));
}

// hero_anim_set with a frame-scaled blend
// orig: L1:0x0023cf98 (the `jal 0x23cf98; cvt.s.w f12` / `jal 0x24059c` tails)
void anim_fs(uint32_t set, uint32_t how, int32_t frames) {
    hero_anim_set(set, how, static_cast<float>(frame_scale_i(frames)));
}

// The jump family (states 7, 9..0x12, 0x1c, 0x29, 0x2a, 0x3c, 0x49, 0x4c, 0x5e, 0x69): the
// take-off parameters at +0x3d0..+0x4af, then the take-off animation. Same return convention as
// enter_state.
// orig: L1:0x0023cf98 (block 0x23e7e8)
int32_t enter_jump(uint32_t state, int32_t mode, uint32_t hm_old, uint32_t old_2088) {
    if (hero_view().half_1f2 != 0) {
        hero_view().state = hero_view().prev_state.as<uint32_t>();
        hero_view().state_frames = hero_view().word_2098.as<uint32_t>();
        hero_view().word_2088 = old_2088;
        return 0;
    }
    hero_view().substate = 4;
    hero_view().word_2284 = state - 0x29u < 2u ? 3u : 0x50u;
    hero_view().move_vel.ref() = hero_view().vec_110.ref();
    if (hero_view().state != 0x12 && hero_view().byte_12e4 != 0 && hero_view().pos.z < hero_view().water_z + 0.5f) {
        hero_land_fx(3, 0x10, 0);
    }
    if (on_aridia() && hero_view().state == 0x69) hero_sound_start(10, 0);  // (Aridia's build only)
    {
        const float fs70 = lwc1(0x0015ed70);
        hero_view().apex_z = hero_view().pos.z;
        hero_view().float_4a0 = fs70 * u2f(0x41ed999au);
        hero_view().word_3e8 = 0xffffffffu;
        hero_view().float_480 = fs70 * 20.0f;
        hero_view().float_484 = fs70 * 11.0f;
        hero_view().half_4a8 = hero_view().swinging;
        hero_view().half_41e = 0;
        hero_view().word_418 = 0;
        hero_view().float_428.set_as<uint32_t>(0);
        hero_view().float_42c.set_as<uint32_t>(0);
        hero_view().half_41c = 0;
        hero_view().float_490 = 2.5f;
        hero_view().half_4a4 = 0;
        hero_view().half_4ac = 0;
        hero_view().byte_4ae = 0;
        hero_view().byte_4af = 0;
        hero_view().half_49a = static_cast<uint32_t>(frame_scale_i(0x50));
        hero_view().half_4aa = static_cast<uint32_t>(frame_scale_i(0x46));
        const float fs6c = lwc1(0x0015ed6c);
        hero_view().float_494 = 0.5f;
        hero_view().float_424 = fs6c * u2f(0x40b66666u);
        hero_view().float_414 = fs6c * u2f(0x41702845u);
        hero_view().half_4a6 = 0;
        hero_view().float_3f8.set_as<uint32_t>(0);
        hero_view().word_22b4 = 0;
    }
    const float fs70 = lwc1(0x0015ed70);
    const float fs6c = lwc1(0x0015ed6c);
    const float k06 = u2f(0x3f19999au), k08 = u2f(0x3f4ccccdu), k085 = u2f(0x3f59999au);
    const uint32_t st = hero_view().state.as<uint32_t>();
    switch (st) {
    case 0x07:
        jump_arc(u2f(0x3fbc28f6u), u2f(0x4027ae14u), 5, k06, 18.0f, 30.0f, 12.0f, 15);
        hero_view().byte_4af = 1;
        hero_view().half_4ac = 1;
        hero_view().byte_4ae = 1;
        hero_view().float_3f8 = hero_view().float_4a0 * u2f(0x3f95c28fu);
        break;
    case 0x69: {  // (Aridia's build only, L2:0x0022ce44)
        if (!on_aridia()) break;
        hero_view().substate = 0x19;
        const float y = hero_view().pos.z, top = hero_view().float_2f4;
        const float d = y < top ? top - y : hero_view().float_3f8;
        const float h = d + u2f(0x3fd9999au);
        jump_arc(h, d + 1.75f, 5, k06, 18.0f, 30.0f, 12.0f, 0x13);
        break;
    }
    case 0x12:
        if (on_aridia()) break;  // (not in Aridia's build)
        jump_arc(u2f(0x3dcccccdu), u2f(0x3e4ccccdu), 2, k06, 18.0f, 28.0f, 14.0f, 10);
        if (hero_view().float_22a4 < 1.25f) {
            hero_view().word_420 = static_cast<uint32_t>(frame_scale_i(15));
            hero_view().float_430 = u2f(0x3ff9999au);
            hero_view().float_48c = u2f(0x3ffd70a4u);
            hero_view().float_488 = u2f(0x3ff9999au);
        } else {
            sub_00233b20_v(hero_view().move_vel.ref(), hero_view().move_vel.ref(), 0.0f);
            hero_view().half_41c = 1;
            hero_view().word_3d0 = static_cast<uint32_t>(frame_scale_i(2));
            hero_view().word_3d4 = static_cast<uint32_t>(frame_scale_i(0x23)) + hero_view().word_3d0.as<uint32_t>();
            hero_view().float_3d8 = 0.0f;
            hero_view().float_3dc = 18.0f;
            hero_view().word_3e0 = static_cast<uint32_t>(frame_scale_i(0x28));
            hero_view().word_3e4 = OV(0x0017bf60u);
        }
        hero_view().byte_20a7 = 1;
        break;
    case 0x09:
        jump_arc(1.0f, u2f(0x402ccccdu), 5, k06, 18.0f, 29.0f, 11.0f, 15);
        hero_view().byte_4af = 1;
        hero_view().half_4ac = 1;
        hero_view().byte_4ae = 1;
        hero_view().float_424 = fs6c * u2f(0x40b66666u);
        break;
    case 0x0a:
        jump_arc(u2f(0x3ff33333u), u2f(0x3ff9999au), 5, k06, 18.0f, 29.0f, 10.0f, 0xe);
        hero_view().byte_4ae = 1;
        hero_view().float_4a0 = fs70 * 11.0f;
        hero_view().half_49a = static_cast<uint32_t>(frame_scale_i(0x78));
        hero_view().half_4aa = static_cast<uint32_t>(frame_scale_i(0x5a));
        hero_view().half_4a6 = static_cast<uint32_t>(frame_scale_i(0x46));
        break;
    case 0x10: {
        jump_arc(1.5f, u2f(0x3fc66666u), 5, k08, 18.0f, 30.0f, 11.0f, 1);
        hero_view().float_488 = u2f(0x3ecccccdu);
        hero_view().float_48c = u2f(0x3f666666u);
        hero_view().float_430 = u2f(0x3ecccccdu);
        const uint32_t list = P + 0x1670;
        sub_00262500(hero_view().moby, list);
        sub_00262528(list, 0x28, 2);
        sub_00262528(list, 0x14, 4);
        sub_00262528(list, 0xa, 6);
        hero_view().byte_4ae = 1;
        hero_view().float_3f4 = fs6c * 11.5f;
        if (u2f(0x3fb33333u) < hero_view().float_2dc) hero_view().float_3f4 = fs6c * u2f(0x40b66666u);
        hero_view().float_4a0 = fs70 * 8.5f;
        hero_view().float_480 = fs70 * 44.0f;
        hero_view().float_484 = fs70 * 50.0f;
        break;
    }
    case 0x1c:
        jump_arc(2.0f, u2f(0x40033333u), 10, k085, 20.0f, 29.0f, 19.0f, 1);
        hero_view().byte_4ae = 1;
        hero_view().float_494 = 1.0f;
        hero_view().float_4a0 = fs70 * 25.0f;
        hero_view().float_45c.set_as<uint32_t>(0);
        hero_view().byte_20a7 = 1;
        break;
    case 0x11:
        jump_arc(u2f(0x40533333u), u2f(0x40566666u), 9, k06, 12.0f, 20.0f, 10.0f, 0xc);
        hero_view().half_4aa = static_cast<uint32_t>(frame_scale_i(0x50));
        hero_view().float_4a0 = fs70 * 29.0f;
        hero_view().vec_470.ref() = hero_view().vec_460.ref();
        hero_view().half_4ac = 1;
        hero_view().word_22b4 = 1;
        hero_view().byte_20a7 = 1;
        break;
    case 0x0d: {
        jump_arc(u2f(0x3dcccccdu), u2f(0x3e4ccccdu), 9, k06, 26.0f, 38.0f, 18.0f, 0xe);
        hero_view().float_490 = 4.5f;
        hero_view().half_49a = static_cast<uint32_t>(frame_scale_i(0x78));
        hero_view().float_424 = fs6c * u2f(0x3ff33333u);
        const uint32_t list = P + 0x1670;
        sub_00262500(hero_view().moby, list);
        sub_00262528(list, 0x28, 3);
        sub_00262528(list, 0x14, 5);
        hero_view().half_41c = 1;
        hero_view().word_3d0 = static_cast<uint32_t>(frame_scale_i(9));
        hero_view().word_3d4 = static_cast<uint32_t>(frame_scale_i(0x23)) + hero_view().word_3d0.as<uint32_t>();
        hero_view().float_3dc = 26.0f;
        hero_view().float_3d8.set_as<uint32_t>(0);
        hero_view().word_3e0 = static_cast<uint32_t>(frame_scale_i(0x2d));
        hero_view().byte_4ae = 1;
        hero_view().word_3e4 = OV(0x0017bf20u);
        break;
    }
    case 0x0f:
        jump_arc(u2f(0x3ff33333u), u2f(0x3ff9999au), 9, k06, 50.0f, 64.0f, 28.0f, 5);
        hero_view().float_490 = 4.5f;
        hero_view().half_49a = static_cast<uint32_t>(frame_scale_i(0x82));
        hero_view().float_424 = fs6c * u2f(0x40533333u);
        hero_view().half_4a6 = static_cast<uint32_t>(frame_scale_i(0x55));
        hero_view().half_1b0 = static_cast<uint32_t>(frame_scale_i(0x46));
        hero_view().half_41c = 1;
        hero_view().word_3d0 = static_cast<uint32_t>(frame_scale_i(lw(0x0015ed80) != 0 ? 0x22 : 0x23));
        hero_view().word_3d4 = static_cast<uint32_t>(frame_scale_i(0x24)) + hero_view().word_3d0.as<uint32_t>();
        hero_view().float_3d8 = 29.0f;
        hero_view().float_3dc = 50.0f;
        hero_view().word_3e0 = static_cast<uint32_t>(frame_scale_i(0x56));
        hero_view().byte_4ae = 1;
        hero_view().word_3e4 = OV(0x00166c00u - 0x7518);
        break;
    case 0x0e: {
        const float s = hero_view().float_2dc;
        float h = u2f(0x3f333333u);
        if (s < 2.0f) h = (2.5f - s) * 0.5f + h;
        jump_arc(h, h + u2f(0x3d4ccccdu), 0, k06, 32.0f, 43.0f, 19.0f, 0xe);
        hero_view().word_420 = 0xffffffffu;
        hero_view().float_494 = 1.0f;
        hero_view().float_424 = fs6c * 3.5f;
        hero_view().half_4a6 = static_cast<uint32_t>(frame_scale_i(0x1e));
        break;
    }
    case 0x0b:
        jump_arc(u2f(0x404ccccdu), 3.25f, 5, k06, 18.0f, 31.0f, 24.0f, 0xe);
        hero_view().float_490 = 4.5f;
        hero_view().half_4aa = static_cast<uint32_t>(frame_scale_i(0x32));
        hero_view().float_494 = 1.0f;
        hero_view().float_43c = sub_0020d658(frame_scale_i(10));
        hero_view().word_450 = static_cast<uint32_t>(hero_stick_quadrant());
        hero_view().float_438 = hero_view().target_yaw;
        if (fs6c * 1.5f < hero_view().float_164) {
            hero_view().float_454 = hero_view().float_164;
        } else {
            hero_view().float_454.set_as<uint32_t>(0);
        }
        hero_view().byte_4ae = 1;
        hero_view().float_458.set_as<uint32_t>(0);
        hero_view().half_4ac = 1;
        break;
    default:
        break;
    }
    advanced_rac3_jump();  // enhancement: R&C 3's take-off, heights and air speed
    if (hero_view().float_490 == 0.0f) hero_view().float_490 = hero_view().float_430 * 1.5f;
    if (mode == 0) return 1;
    switch (hero_view().state) {
    case 0x07: anim_fs(7, 0, 5); break;
    case 0x12:
        if (!on_aridia()) hero_anim_set(0x72, 1, -1.0f);
        break;
    case 0x69:  // (Aridia's build only)
        if (on_aridia()) anim_fs(7, 0, 5);
        break;
    case 0x09: {
        const int32_t i = float_to_int(hero_view().anim_pos);
        uint32_t set = 8;
        if (sub_002050b8(lbu(hm_old + 0x52)) == 4) set = lbu(OV(0x0017bdd8) + static_cast<uint32_t>(i));
        anim_fs(set, 0, 5);
        break;
    }
    case 0x0a: anim_fs(0x12, 0, 5); break;
    case 0x10:
        if (hero_view().word_2094 == 4 || (hero_view().prev_state == 4 && hero_view().state_frames < frame_scale_i(7))) {
            anim_fs(0x26, 0, 8);
            hero_view().word_420 = hero_view().word_420.as<uint32_t>() + static_cast<uint32_t>(frame_scale_i(3));
        } else {
            anim_fs(0x26, 0, 5);
        }
        break;
    case 0x1c: anim_fs(0x22, 0, 4); break;
    case 0x11: anim_fs(0x23, 2, 7); break;
    case 0x0d: anim_fs(0x11, 0, 5); break;
    case 0x0e:
        anim_fs(0x16, 3, 7);
        hero_view().anim_speed = lwc1(0x0015ed60) * u2f(0x3f4ccccdu);
        break;
    case 0x0f: anim_fs(0x15, 0, 5); break;
    case 0x0b: {
        if (hero_view().word_450 == 2) hero_view().word_450 = 0;
        uint32_t set = hero_view().word_450.as<uint32_t>() + 0x1c;
        if (lbu(0x0015edb5) != 0) {
            if (set == 0x1c) set = 0x1d;
            else if (set == 0x1d) set = 0x1c;
        }
        if (hero_view().word_2094 == 4) {
            anim_fs(set, 1, 4);
            hero_view().word_420 = static_cast<uint32_t>(frame_scale_i(1));
        } else {
            anim_fs(set, 0, 5);
        }
        break;
    }
    default:
        break;
    }
    return 1;
}


// The wrench attack family (states 0x13, 0x14, 0x15, 0x20, 0x23, 0x51). Same return convention
// as enter_state. The combo table 0x17bc28 (0x2c-byte steps: +0 end flag, +4 next step,
// +8 last frame of the window) picks the next swing of a chained 0x13 / 0x51.
// orig: L1:0x0023cf98 (block 0x23f698)
int32_t enter_attack(int32_t mode) {
    hero_view().float_a6c = 1.0f;
    hero_view().substate = 6;
    hero_view().word_2284 = 0;
    hero_view().word_a58 = 0;
    hero_view().word_a54 = 0;
    hero_view().swing_hit = 0;
    constexpr OvConst<0x0017bc28u> COMBO{};
    switch (hero_view().state) {
    case 0x14: {
        hero_stat_use(0x00141848);
        hero_view().word_2284 = 0x50;
        hero_view().word_a60 = 4;
        hero_view().slot_words_20f0[0] = 0;
        hero_lock_heading(8.0f, u2f(0x3f860a92u), -1.0f);
        hero_view().float_a70.set_as<uint32_t>(0);
        hero_view().slots[0].timer_38 = 10;
        if (mode == 0) return 1;
        int32_t n = frame_scale_i(0xb);
        if (hero_view().prev_state == 0xb && hero_view().word_2098 < frame_scale_i(0x2a)) n = frame_scale_i(0x11);
        hero_anim_set(0x2b, 4, static_cast<float>(n));
        const uint32_t w = sub_0020d460(0);
        if (moby_is_class_0x47(w) != 0) moby_anim_set(w, 10, 4, n + 2);
        return 1;
    }
    case 0x15: {
        hero_stat_use(0x00141848 + 8);
        hero_stat_use(0x00141680 + 0x128);
        hero_view().word_a60 = 3;
        hero_view().slot_words_20f0[0] = 0;
        hero_lock_heading(14.0f, u2f(0x3f060a92u), -1.0f);
        hero_view().word_a7c = hero_view().word_a7c == 0 ? 1u : 0u;
        if (mode == 0) return 1;
        int32_t n = frame_scale_i(10);
        if (lbu(hero_view().moby + 0x53) == 0x1a) n = frame_scale_i(3);
        if (hero_view().prev_state == 1) n = frame_scale_i(0x11);  // (s6, reused as the bit 1 above)
        hero_anim_set(0x1a, 0, static_cast<float>(n));
        sub_002325e0(6, 0x15);
        return 1;
    }
    case 0x20: {
        if (hero_view().slots[0].moby == 0) return 1;
        if (mode != 0) {
            hero_anim_set(0x67, 4, -1.0f);
            moby_anim_set(hero_view().slots[0].moby, 3, 4, -1);
        }
        hero_lock_heading(11.0f, u2f(0x3f5f66f3u), -1.0f);
        return 1;
    }
    case 0x13: {
        hero_stat_use(0x00141680 + 0x40);
        const uint32_t e = hero_view().word_a60.as<uint32_t>() * 0x2c + COMBO;
        int32_t step = 0;
        hero_view().slot_words_20f0[0] = 0;
        if (hero_view().word_2094 == 6 && lw(e) == 0 && hero_view().anim_pos < static_cast<float>(lw(e + 8))) step = (lw(e + 4) + 1) % 3;
        hero_view().word_a60 = static_cast<uint32_t>(step);
        hero_lock_heading(5.0f, u2f(0x3f490fdbu), u2f(0x3f490fdbu));
        if (mode == 0) return 1;
        const int32_t how = step == 0 ? 0 : step == 1 ? 2 : 4;
        int32_t n = frame_scale_i(step == 0 ? 5 : 7);
        if (hero_view().word_a58 != 0 && step < 2) n += float_to_int(angle_dist(hero_view().float_a5c, hero_view().rot.z) * 1.5f);
        hero_anim_set(static_cast<uint32_t>(step + 0x17), static_cast<uint32_t>(how / 2), static_cast<float>(n));
        const uint32_t w = sub_0020d460(0);
        if (moby_is_class_0x47(w) != 0) moby_anim_set(w, static_cast<uint32_t>(step + 3), how / 2, n);
        return 1;
    }
    case 0x23: {
        if (mode != 0) hero_anim_set(0x2c, 7, static_cast<float>(frame_scale_i(9)));
        if (hero_view().slots[0].item != 10) return 1;
        const uint32_t t = hero_view().word_a50;
        if (t == 0) return 1;
        hero_view().word_a58 = 1;
        hero_view().float_a5c = atan2_f(lwc1(t + 0x10) - hero_view().pos.x, lwc1(t + 0x14) - hero_view().pos.y);
        return 1;
    }
    default:
        return 1;
    }
}

// Aridia's build (L2:0x0022b728, jump table 0x1f8930): the states it enters differently from
// Novalis's, Veldin's blocks (the same code there) or the Novalis block with the changes; the states
// Novalis's has and Aridia's has not (0x31, 0x33..0x37, 0x3b, 0x6a, 0x75, 0x76) are the table's common
// end. -1: the state is Novalis's (shared) block.
// orig: L2:0x0022b728
int32_t enter_state_aridia(uint32_t state, int32_t mode, uint32_t hm_old, uint32_t old_2088) {
    (void)hm_old;
    (void)old_2088;
    switch (state) {
    case 0x31: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37: case 0x3b: case 0x6a: case 0x75: case 0x76:
        return 1;  // (only the common tail)
    case 0x02: case 0x3f: case 0x73: {  // (L2:0x0022bd58: no sliding-run / dust test; the beam 0x3f instead)
        hero_view().substate = 1;
        hero_view().word_2284 = 0;
        if (hero_view().word_2094 != 4 && hero_view().word_20a0 != 4) hero_view().speed = vec2_length(hero_view().vec_110.ref());
        const float vmax = lwc1(0x0015ed6c) * 7.0f;
        if (vmax < hero_view().speed) hero_view().speed = vmax;
        hero_view().half_3be = 0;
        hero_stick_move(0, 1.0f);
        if (u2f(0x3fc90fdbu) < angle_dist(hero_view().rot.z, hero_view().target_yaw)) {
            if (hero_view().word_2094 == 7 || hero_view().prev_state == 3 || hero_view().word_209c == 3) hero_view().speed.set_as<uint32_t>(0);
        }
        hero_view().event_range = 0x68;
        if (hero_view().byte_12ea != 0 && hero_view().half_30c.as<int16_t>() == 0) return redirect(0x79);
        if (hero_view().half_308 == 1 || hero_view().state == 0x3f) {
            hero_view().state = 0x3f;
            hero_anim_set(0x5b, 0, static_cast<float>(frame_scale_i(8)));
            return 1;
        }
        hero_view().word_2088 = 0;
        hero_view().half_3b8 = 0;
        hero_view().half_3bc = 0;
        int32_t blend = frame_scale_i(8);
        if (hero_view().health == 1) blend = frame_scale_i(0xc);
        if (hero_view().word_209c == 0x23) blend = frame_scale_i(0xf);
        if (hero_view().word_209c == 6 || hero_view().word_209c == 0x2d) blend = frame_scale_i(0x12);
        if (hero_view().word_20a0 == 4 && frame_scale_i(5) < hero_view().word_418) blend = frame_scale_i(0xd);
        if (mode == 0) return 1;
        const uint32_t g = hero_view().word_2088.as<uint32_t>();
        hero_anim_set(g + 3, lwu(OV(0x0015f6d8) + (g << 2)), static_cast<float>(blend));
        return 1;
    }
    case 0x24: {
        constexpr uint32_t S = 0x00141680;
        hero_view().substate = 0xd;
        hero_view().word_2284 = 7;
        const uint32_t c = lhu(S + 0x60);
        if (!(0xfffeu < c)) sh(S + 0x60, c + 1);
        if (static_cast<int32_t>(lhu(S + 0x62)) < frame_scale_i(lw(0x0015eea4)) / 600) sh(S + 0x62, static_cast<uint32_t>(frame_scale_i(lw(0x0015eea4)) / 600));
        sw(S + 0x64, lwu(S + 0x64) | (1u << (lwu(0x0015ed84) & 31)) | 0x80000000u);
        const uint32_t t = hero_view().riding_moby;
        hero_view().target_yaw = atan2_f(lwc1(t + 0x10) - hero_view().pos.x, lwc1(t + 0x14) - hero_view().pos.y);
        if (mode == 0) return 1;
        hero_anim_set(0x2f, 2, static_cast<float>(frame_scale_i(5)));
        sub_002325e0(0xa, 0xe);
        return 1;
    }
    case 0x25:
    case 0x26:
        hero_view().byte_20ac = 1;
        hero_view().substate = 0xd;
        hero_view().word_2284 = 7;
        hero_view().reel_speed.set_as<uint32_t>(0);
        hero_view().word_974 = 0;
        if (state == 0x26) hero_view().rope_len = vec3_distance(hero_view().pos.ref(), V(hero_view().riding_moby + 0x10));
        if (mode != 0) hero_anim_set(0x30, 1, static_cast<float>(frame_scale_i(state == 0x25 ? 0xa : 5)));
        return 1;
    case 0x2c: {  // swing from the target picked by hero_pick_target_323 (+0x990)
        constexpr uint32_t S = 0x00141680;
        hero_view().substate = 0xe;
        hero_view().word_2284 = 7;
        const uint32_t c = lhu(S + 0x60);
        if (!(0xfffeu < c)) sh(S + 0x60, c + 1);
        if (static_cast<int32_t>(lhu(S + 0x62)) < frame_scale_i(lw(0x0015eea4)) / 600) sh(S + 0x62, static_cast<uint32_t>(frame_scale_i(lw(0x0015eea4)) / 600));
        hero_view().half_9be = 1;
        sw(S + 0x64, lwu(S + 0x64) | (1u << (lwu(0x0015ed84) & 31)) | 0x80000000u);
        const uint32_t t = hero_view().word_990;
        hero_view().float_9a8.set_as<uint32_t>(0);
        hero_view().byte_20ac = 1;
        hero_view().riding_moby_2 = t;
        hero_view().half_99c = 0;
        hero_view().half_9bc = 0;
        hero_view().swing_push.set_as<uint32_t>(0);
        hero_view().float_9b8.set_as<uint32_t>(0);
        const uint32_t pv = lwu(t + 0x78);
        hero_view().swing_rope_rest = lwc1(pv + 4);
        swc1(pv + 0x14, lwc1(pv + 0x10) == hero_view().float_9a8 ? lwc1(pv + 0xc) : lwc1(pv + 0x10));
        const float fs = lwc1(0x0015ed64);
        hero_view().float_9c4 = fs * u2f(0x3ccccccdu);
        hero_view().float_9c8 = fs * u2f(0x3ea8f5c3u);
        hero_view().float_9cc = lwc1(0x0015ed6c) * 11.0f;
        {
            const HeroEeWrite w(P + 0xa0, 16);  // (the raw write goes past the view: hero_state.h)
            vec_clear(V(P + 0xa0));
        }
        hero_view().half_1e6 = static_cast<uint32_t>(frame_scale_i(0x28));
        if (lwc1(pv + 0x24) != 0.0f) hero_view().float_9c4 = lwc1(pv + 0x24);
        if (lwc1(pv + 0x28) != 0.0f) hero_view().float_9c8 = lwc1(pv + 0x28);
        if (lwc1(pv + 0x2c) != 0.0f) hero_view().float_9cc = lwc1(pv + 0x2c);
        const uint32_t m = hero_view().riding_moby_2;
        hero_view().float_9ac = atan2_f(lwc1(m + 0x10) - hero_view().pos.x, lwc1(m + 0x14) - hero_view().pos.y);
        hero_view().swing_rope_len = vec3_distance(hero_view().pos.ref(), V(hero_view().riding_moby_2 + 0x10));
        hero_view().float_9b0 = lwc1(0x0015ed70) * 27.0f;
        if (hero_view().word_2094 == 4) {
            hero_view().float_9b0 = hero_view().float_4a0;
        } else if (hero_view().word_2094 == 2) {
            hero_view().float_9b0 = hero_view().float_940;
        }
        if (mode == 0) return 1;
        hero_anim_set(0x34, 0, static_cast<float>(frame_scale_i(0xb)));
        hero_view().anim_speed = u2f(0x3f333333u);
        return 1;
    }
    case 0x2d:
        hero_view().word_2284 = 7;
        hero_view().substate = 2;
        {
            const HeroEeWrite w(P + 0xa0, 16);  // (the raw write goes past the view: hero_state.h)
            vec_clear(V(P + 0xa0));
        }
        hero_view().move_vel.ref() = hero_view().vec_110.ref();
        if (mode != 0) hero_anim_set(0xb, 0, static_cast<float>(frame_scale_i(0xf)));
        return 1;
    case 0x70: {  // wrench throw / combo finisher: step 5, or 6 chained from a step-4 end
        constexpr OvConst<0x0017bc28u> COMBO{};
        hero_view().substate = 6;
        hero_view().swing_hit = 0;
        if (hero_view().prev_state == 0x70) {
            hero_view().word_a60 = lw(COMBO + hero_view().word_a60.as<uint32_t>() * 0x2c + 4) == 0 ? 6u : 5u;
        } else {
            hero_view().word_a60 = 5;
        }
        const int32_t k = lw(COMBO + hero_view().word_a60.as<uint32_t>() * 0x2c + 4);
        if (mode == 0) return 1;
        const uint32_t how = k == 0 ? 1u : 0u;
        const int32_t n = frame_scale_i(5);
        hero_anim_set(static_cast<uint32_t>(k + 0x5c), how, static_cast<float>(n));
        const uint32_t w = sub_0020d460(0);
        if (moby_is_class_0x47(w) != 0) moby_anim_set(w, static_cast<uint32_t>(k + 0xc), static_cast<int32_t>(how), n);
        return 1;
    }
    case 0x71:
        hero_view().substate = 1;
        hero_view().word_2284 = 0;
        if (mode == 0) return 1;
        if (hero_view().prev_state == 4) {
            hero_anim_set(0x5e, 2, static_cast<float>(frame_scale_i(5)));
        } else {
            hero_anim_set(0x5e, 1, static_cast<float>(frame_scale_i(8)));
        }
        return 1;
    case 0x68: {  // (+0x1660 counts consecutive bounces off 0x69)
        const int32_t prev = hero_view().prev_state;
        if (prev == 0x69 || (hero_view().word_209c == 0x69 && hero_view().word_2094 != 0 && prev != 7)) {
            hero_view().bounces = hero_view().bounces.as<uint32_t>() + 1;
        } else {
            hero_view().bounces = 0;
        }
        hero_view().substate = 0x19;
        hero_view().word_2284 = 0;
        hero_sound_start(9, 0);
        hero_view().speed.set_as<uint32_t>(0);
        hero_view().event_range = 0x68;
        hero_view().target_speed.set_as<uint32_t>(0);
        if (mode != 0) anim_fs(0x71, 0, 8);
        return 1;
    }
    case 0x7b:
        hero_view().substate = 0x19;
        hero_view().word_2284 = 0;
        if (lw(0x0015ed84) == 0xf) sub_00217450();
        hero_view().word_1cc = 10000;
        hero_sound_start(9, 0);
        hero_view().event_range = 0x68;
        if (mode != 0) anim_fs(0x71, 0, 8);
        return 1;
    default:
        return -1;
    }
}

// The per-state entry actions (the 131-way switch of 0x2223f8). Returns 0 when the entry was
// abandoned for another state, 2 to return 1 at once, 1 to run the common tail.
// orig: L1:0x0023cf98 (jump table 0x209090)
int32_t enter_state(uint32_t state, int32_t mode, uint32_t hm_old, uint32_t old_2088) {
    if (on_kerwan()) {  // (Kerwan's build: Novalis's plus the swingshot states, which are Aridia's blocks, and the rail 0x74)
        switch (state) {
        case 0x24: case 0x25: case 0x26: case 0x2c: case 0x2d:
            return enter_state_aridia(state, mode, hm_old, old_2088);
        case 0x74: {  // on a rail: the path +0x5f0.. (Veldin's block 0x28 / 0x74, the 0x74 half; L3:0x00217ecc)
            hero_view().word_2284 = 3;
            hero_view().substate = 0x1a;
            hero_view().byte_20a7 = 1;
            hero_view().event_range = 0x68;
            hero_view().path_leave_frames = 0;
            hero_view().path_spring_speed.set_as<uint32_t>(0);
            int32_t idx = hero_view().word_5f4;
            float frac = hero_view().float_5f8;
            Vec4 pt;
            path_advance_v(hero_view().word_5f0.as<uint32_t>(), pt, &idx, &frac, hero_view().word_60c, 1.0f);
            Vec4 d;
            vec3_sub(d, pt, hero_view().pos.ref());
            if (u2f(0x3a83126fu) < vec3_length(d)) {
                vec3_set_length(d, d, 1.0f);
                hero_view().path_speed = vec3_dot(hero_view().vel.ref(), d);
            }
            const float v = hero_view().path_speed * 0.5f;
            hero_view().path_speed = v;
            if (v < 0.0f) hero_view().path_speed.set_as<uint32_t>(0);
            hero_anim_set(0x73, 0, static_cast<float>(frame_scale_i(8)));
            return 1;
        }
        default:
            break;
        }
    }
    if (on_aridia()) {
        const int32_t r = enter_state_aridia(state, mode, hm_old, old_2088);
        if (r != -1) return r;
    }
    switch (state) {
    case 0x00: {
        hero_view().substate = 0;
        hero_view().word_2284 = 0;
        const int32_t lo = frame_scale_i(0x32);
        hero_view().word_1010 = static_cast<uint32_t>(rand_range(lo, frame_scale_i(0x64)));
        sub_0020a500();
        if (hero_view().form != 0) {
            hero_enter_idle();
            return 2;
        }
        copy_vel_150();
        if (hero_view().byte_12ea != 0 && hero_view().half_30c.as<int16_t>() == 0) return redirect(0x79);
        hero_view().event_range = 0x68;
        if (mode != 0) idle_anim();
        return 1;
    }
    case 0x67:
        hero_view().substate = 0;
        hero_view().word_2284 = 0;
        vec_clear(hero_view().push_vel.ref());
        hero_view().event_range = 0x68;
        if (mode != 0) idle_anim();
        return 1;
    case 0x41: {
        const int32_t n = frame_scale_i(9);
        hero_anim_set(sub_00205000(0), 0, static_cast<float>(n));
        if (hero_view().word_1614 != 0) moby_anim_set(hero_view().word_1614, 0, 0, n);
        return 1;
    }
    case 0x3d:
        hero_view().substate = 0x14;
        hero_view().word_2284 = 0;
        copy_vel_150();
        if (mode != 0) hero_anim_set(0x45, 0, static_cast<float>(frame_scale_i(0xc)));
        return 1;
    case 0x80:
        hero_view().substate = 0x14;
        hero_view().word_2284 = 0;
        hero_view().health = 0;
        copy_vel_150();
        vec3_clamp_length(hero_view().push_vel.ee_addr(), lwc1(0x0015ed6c) * 3.5f);
        if (mode != 0) hero_anim_set(0x7c, 0, static_cast<float>(frame_scale_i(0xc)));
        return 1;
    case 0x7f: {
        const float vz = hero_view().vel.z * u2f(0x3e4ccccdu);
        const float lim = lwc1(0x0015ed6c) * -7.0f;
        hero_view().substate = 0x14;
        hero_view().word_2284 = 0;
        hero_view().health = 0;
        hero_view().float_694 = vz;
        hero_view().float_69c = hero_view().water_z - u2f(0x3ebd70a4u);
        if (vz < lim) hero_view().float_694 = lim;
        hero_view().byte_20a7 = 1;
        hero_view().word_6a0 = 0;
        hero_view().float_690 = hero_view().pos.z - hero_view().float_69c;
        if (mode != 0) hero_anim_set(0x74, 0, static_cast<float>(frame_scale_i(0xb)));
        return 1;
    }
    case 0x33: {
        hero_view().substate = 0x11;
        hero_view().word_2284 = 0xb;
        hero_view().byte_20a7 = 1;
        hero_view().sink_speed.set_as<uint32_t>(0);
        if (hero_view().word_2094 == 0x12) {
            hero_sound_start(3, 0);
            hero_view().word_2088 = 1;
        } else {
            hero_view().word_8f4 = static_cast<uint32_t>(frame_scale_i(0x2d));
        }
        hero_view().event_range = 0x68;
        hero_view().word_8e0 = 0;
        const int32_t t = frame_scale_i(0xc);
        if (mode != 0) hero_anim_set(0x3b, 0, static_cast<float>(t));
        return 1;
    }
    case 0x35: {
        hero_view().word_2284 = 0xb;
        hero_view().substate = 0x11;
        hero_view().byte_20a7 = 1;
        hero_view().word_8f4 = static_cast<uint32_t>(frame_scale_i(0x3c));
        if (hero_view().word_2094 == 0x12) {
            hero_sound_start(3, 0);
            hero_view().word_2088 = 1;
        }
        hero_view().word_8e0 = 0;
        hero_view().event_range = 0x68;
        int32_t t = frame_scale_i(0xb);
        if (hero_view().prev_state == 0x33) t = frame_scale_i(0xf);
        if (mode != 0) hero_anim_set(0x3d, 0, static_cast<float>(t));
        return 1;
    }
    case 0x34: {
        hero_view().substate = 0x11;
        hero_view().word_2284 = 0xb;
        hero_view().byte_20a7 = 1;
        copy_vel_150();
        hero_view().event_range = 0x68;
        const int32_t t = frame_scale_i(0x23);
        const int32_t b = hero_view().prev_state != 0x35 ? t : -2;
        if (mode != 0) hero_anim_set(0x3c, 0, static_cast<float>(b));
        return 1;
    }
    case 0x37: {
        const int32_t old = hero_view().word_2094;
        hero_view().substate = 0x12;
        hero_view().byte_20a7 = 1;
        hero_view().word_2284 = 0;
        hero_view().half_90a = 0;
        if (old == 0x11) {
            hero_land_fx(3, 10, 0);
            if (lwu(OV(0x001612d0)) != 0) region_height_splash(lwu(OV(0x001612d0)), lw(OV(0x001612d8)), 0, hero_view().pos.x, hero_view().pos.y, u2f(0x3ecccccdu), u2f(0x3e99999au));
        } else if (hero_view().vel.z < lwc1(0x0015ed6c) * -0.5f) {
            const int32_t n = float_to_int(abs_f(hero_view().vel.z) * 300.0f);
            hero_land_fx(3, n < 0x29 ? n : 0x28, 1);
            if (lwu(OV(0x001612d0)) != 0) region_height_splash(lwu(OV(0x001612d0)), lw(OV(0x001612d8)), 0, hero_view().pos.x, hero_view().pos.y, 0.5f, u2f(0xbecccccdu));
            hero_view().half_90a = static_cast<uint32_t>(frame_scale_i(0x4b));
        }
        hero_view().stroke_timer = 0;
        // the landing rumble by the charge PLAYER+0x22a0 (two copies with different lengths)
        for (int32_t pass = 0; pass < 2; ++pass) {
            if (hero_view().word_2094 != 0x11) break;
            const float c = static_cast<float>(hero_view().word_22a0);
            if (c < 2500.0f) {
                sub_00216ec0(8, static_cast<int16_t>(frame_scale_i(0x1e)), 0);
            } else if (c < 7500.0f) {
                sub_00216ec0(7, static_cast<int16_t>(frame_scale_i(pass == 0 ? 0x1b : 0x28)), 0);
            }
        }
        const float vz = hero_view().vel.z * u2f(0x3ebd70a4u);
        const float lim = lwc1(0x0015ed6c) * -7.0f;
        hero_view().float_694 = vz;
        if (vz < lim) hero_view().float_694 = lim;
        const float g = hero_view().water_z;
        hero_view().float_69c = g;
        hero_view().word_6a0 = 0;
        hero_view().float_690 = (hero_view().pos.z - g) - u2f(0xbdf5c28fu);
        copy_vel_150();
        hero_view().push_vel.z.set_as<uint32_t>(0);
        vec3_clamp_length(hero_view().push_vel.ee_addr(), lwc1(0x0015ed6c) * 5.5f);
        hero_view().event_range = 0x68;
        if (mode != 0) hero_anim_set(0x3a, 0, static_cast<float>(frame_scale_i(0x16)));
        return 1;
    }
    case 0x75: case 0x76: {
        hero_view().substate = 7;
        hero_view().word_2284 = 0;
        sub_00213de8(0.5f);
        hero_view().byte_20a7 = 1;
        hero_view().move_vel.ref() = hero_view().vel.ref();
        const uint32_t r = sub_0025a420(hero_view().moby, 1, 0);
        hero_counter_use(r != 0 ? float_to_int(lwc1(r + 0x2c)) : 1);
        hero_view().word_1c0 = static_cast<uint32_t>(frame_scale_i(0x4d));
        if (mode == 0) return 1;
        scripted_anim(hero_view().state == 0x75 ? 0x70 : 0x6f, -3.0f);
        return 1;
    }
    case 0x36:
        hero_view().byte_20a7 = 1;
        hero_view().substate = 0x12;
        hero_view().word_2284 = 0;
        hero_view().sink_speed.set_as<uint32_t>(0);
        hero_view().stroke_timer = static_cast<uint32_t>(frame_scale_i(0x2d));
        hero_view().event_range = 0x68;
        if (mode != 0) hero_anim_set(0x65, 0, static_cast<float>(frame_scale_i(0x11)));
        return 1;
    case 0x6a: {
        constexpr uint32_t S = 0x00141848;  // the game statistics block
        const int32_t charge = hero_view().half_90e;
        hero_view().substate = 0x14;
        hero_view().byte_20a7 = 1;
        hero_view().word_2284 = 0;
        hero_view().health = 0;
        auto bump = [](uint32_t a) {
            const uint32_t c = lhu(a);
            if (!(0xfffeu < c)) sh(a, c + 1);
        };
        auto at_least = [](uint32_t a) {
            const int32_t q = frame_scale_i(lw(0x0015eea4)) / 600;
            if (static_cast<int32_t>(lhu(a)) < q) sh(a, static_cast<uint32_t>(frame_scale_i(lw(0x0015eea4)) / 600));
        };
        if (frame_scale_i(0x32) < charge) bump(S + 0x60);
        at_least(S + 0x62);
        sw(S + 0x64, lwu(S + 0x64) | (1u << (lwu(0x0015ed84) & 31)) | 0x80000000u);
        if (!(hero_view().word_910 < 3)) bump(S + 0xe8);
        at_least(S + 0xea);
        sw(S + 0xec, lwu(S + 0xec) | (1u << (lwu(0x0015ed84) & 31)) | 0x80000000u);
        copy_vel_150();
        if (mode != 0) hero_anim_set(0x5f, 0, static_cast<float>(frame_scale_i(0xa)));
        return 1;
    }
    case 0x82:
        hero_view().byte_20a7 = 1;
        hero_view().substate = 0x14;
        hero_view().word_2284 = 0;
        hero_view().health = 0;
        copy_vel_150();
        if (mode != 0) hero_anim_set(0x80, 0, static_cast<float>(frame_scale_i(0xa)));
        return 1;
    case 0x01: {
        hero_view().word_2284 = 4;
        hero_view().substate = 0;
        sw(OV(0x0015f688), static_cast<uint32_t>(frame_scale_i(0x3c)));
        if (hero_view().holds_2 != 0) return 1;
        const uint32_t set = sub_00205000(1);
        if (lbu(hero_view().moby + 0x53) == set) return 1;
        if (mode == 0) return 1;
        hero_anim_set(set, 0, static_cast<float>(frame_scale_i(0x12)));
        return 1;
    }
    case 0x17: case 0x30: {
        hero_view().substate = 8;
        hero_view().word_2284 = 0;
        copy_vel_150_from_100();
        const uint32_t set = sub_00205000(0);
        hero_anim_set(set, 0, static_cast<float>(frame_scale_i(state == 0x17 ? 0xa : 5)));
        hero_view().word_1d0 = static_cast<uint32_t>(frame_scale_i(7));
        return 1;
    }
    case 0x2e:
        hero_view().substate = 1;
        hero_view().word_2284 = 0;
        hero_view().speed = vec2_length(hero_view().vel.ref());
        hero_view().half_3bc = 0;
        hero_view().word_2088 = 0;
        hero_view().half_3b8 = 0;
        hero_anim_set(0x2e, 0, static_cast<float>(frame_scale_i(5)));
        return 1;
    case 0x02: case 0x3f: case 0x73: {
        hero_view().substate = 1;
        hero_view().word_2284 = 0;
        if (hero_view().word_2094 != 4 && hero_view().word_20a0 != 4) hero_view().speed = vec2_length(hero_view().vec_110.ref());
        const float vmax = lwc1(0x0015ed6c) * 7.0f;
        if (vmax < hero_view().speed) hero_view().speed = vmax;
        hero_view().half_3be = 0;
        hero_stick_move(0, 1.0f);
        if (u2f(0x3fc90fdbu) < angle_dist(hero_view().rot.z, hero_view().target_yaw)) {
            if (hero_view().word_2094 == 7 || hero_view().prev_state == 3 || hero_view().word_209c == 3) hero_view().speed.set_as<uint32_t>(0);
        }
        hero_view().event_range = 0x68;
        if (hero_view().byte_12ea != 0 && hero_view().half_30c.as<int16_t>() == 0) return redirect(0x79);
        if (hero_view().byte_20a9 != 0 || hero_view().state == 0x73) {  // (the state read again: a mode 3 exit above may have changed it)
            hero_view().state = 0x73;
            hero_anim_set(0x60, 0, static_cast<float>(frame_scale_i(8)));
            return 1;
        }
        hero_view().word_2088 = 0;
        hero_view().half_3b8 = 0;
        hero_view().half_3bc = 0;
        int32_t blend = frame_scale_i(8);
        if (hero_view().health == 1) blend = frame_scale_i(0xc);
        if (hero_view().word_209c == 0x23) blend = frame_scale_i(0xf);
        if (hero_view().word_209c == 6 || hero_view().word_209c == 0x2d) blend = frame_scale_i(0x12);
        if (hero_view().word_20a0 == 4 && frame_scale_i(5) < hero_view().word_418) blend = frame_scale_i(0xd);
        if (mode == 0) return 1;
        const uint32_t g = hero_view().word_2088.as<uint32_t>();
        hero_anim_set(g + 3, lwu(OV(0x0015f6d8) + (g << 2)), static_cast<float>(blend));
        return 1;
    }
    case 0x65: {
        hero_view().substate = 1;
        hero_view().word_2284 = 0;
        hero_view().speed = vec2_length(hero_view().vec_110.ref());
        hero_view().byte_20ac = 1;
        if (hero_view().form == 0) hero_hold_release();
        if (mode == 0) return 1;
        const uint32_t m = hero_view().form;
        if (m == 3) {
            hero_anim_set(1, 0, static_cast<float>(frame_scale_i(8)));
        } else if (m == 1) {
            hero_anim_set(2, 0, static_cast<float>(frame_scale_i(8)));
        } else if (m == 0) {
            const uint32_t g = hero_view().word_2088.as<uint32_t>();
            const int32_t b = frame_scale_i(8);
            hero_anim_set(g + 3, lwu(OV(0x0015f6d8) + (g << 2)), static_cast<float>(b));
        }
        return 1;
    }
    case 0x31:
        hero_view().byte_20a7 = 1;
        hero_view().word_2284 = 3;
        hero_view().substate = 0x10;
        {
            const HeroEeWrite w(P + 0x9d0, 0x20);  // (the raw write goes past the view: hero_state.h)
            mem_fill32(P + 0x9d0, 0, 0x20);
        }
        copy_vel_150_from_100();
        if (mode != 0) hero_anim_set(0x64, 0, static_cast<float>(frame_scale_i(0xf)));
        return 1;
    case 0x03: {
        hero_view().substate = 1;
        hero_view().word_2284 = 0;
        copy_vel_150();
        if (hero_view().byte_12ea != 0 && hero_view().half_30c.as<int16_t>() == 0) return redirect(0x79);
        if (hero_item_idle() != 0) return 0;
        if (sub_00205000(0) == 0x54) {
            if (hero_set_state(0, 0) == 0) return 0;
            const uint32_t set = sub_00205000(0);
            hero_anim_set(set, 0, static_cast<float>(frame_scale_i(0x12)));
            return 0;
        }
        if (mode == 0) return 1;
        stop_anim(lbu(hm_old + 0x52));
        return 1;
    }
    case 0x66:
        hero_view().substate = 1;
        hero_view().word_2284 = 0;
        hero_view().speed = sub_002339d0_v(hero_view().vec_110.ref());
        copy_vel_150();
        if (mode == 0) return 1;
        stop_anim(lbu(hm_old + 0x52));
        return 1;
    case 0x04: {
        hero_view().substate = 0xc;
        hero_view().word_2284 = 0;
        const float v = vec2_length(hero_view().vec_110.ref());
        const float lim = lwc1(0x0015ed6c) * 7.0f;
        hero_view().speed = v;
        if (lim < v) hero_view().speed = lim;
        if (hero_view().byte_12ea != 0 && hero_view().half_30c.as<int16_t>() == 0) return redirect(0x79);
        hero_view().event_range = 0x68;
        copy_vel_150();
        vec3_clamp_length(hero_view().push_vel.ee_addr(), lwc1(0x0015ed6c) * 7.0f);
        if (lwc1(0x0015ed6c) * 3.5f < hero_view().float_168) hero_sound_start(0xc, 0);
        if (mode == 0) return 1;
        const uint32_t cur = lbu(hero_view().moby + 0x52);
        hero_anim_set(0xd, 2, static_cast<float>(frame_scale_i(cur == sub_00205000(0) ? 9 : 0xe)));
        sub_002325e0(3, 0x12);
        return 1;
    }
    case 0x22: {
        const float v = lwc1(0x0015ed70) * 100.0f;
        hero_view().substate = 0xb;
        hero_view().float_4c0 = 39.0f;
        hero_view().word_2284 = 0x50;
        hero_view().comet_gravity = v;
        hero_view().comet_dive.set_as<uint32_t>(0);
        hero_view().word_4c4 = 0;
        if (mode != 0) hero_anim_set(0x2a, 0, static_cast<float>(frame_scale_i(6)));
        return 1;
    }
    case 0x18: {
        const float v = lwc1(0x0015ed70) * 24.0f;
        const float z = hero_view().pos.z;
        hero_view().substate = 3;
        hero_view().word_2284 = 0xd;
        hero_view().float_4ec = v;
        hero_view().float_4f0 = z;
        if (hero_view().word_2094 == 4) {
            hero_view().float_4ec = hero_view().float_4a0;
            hero_view().float_4f0 = hero_view().apex_z;
        }
        hero_view().byte_20a7 = 1;
        if (mode == 0) return 1;
        if (lwc1(0x0015ed6c) * 3.5f < hero_view().float_164) {
            hero_anim_set(0x20, 0, static_cast<float>(frame_scale_i(9)));
        } else {
            hero_anim_set(0x20, 1, static_cast<float>(frame_scale_i(9) + 2));
        }
        return 1;
    }
    case 0x19:
        hero_view().substate = 3;
        hero_view().event_range = 0x68;
        hero_view().word_2284 = 0xd;
        hero_view().byte_20a7 = 1;
        if (mode != 0) hero_anim_set(0x21, 0, static_cast<float>(frame_scale_i(6)));
        return 1;
    case 0x1a: case 0x1b:
        hero_view().byte_20a7 = 1;
        hero_view().substate = 3;
        hero_view().word_2284 = 0xd;
        if (mode != 0) hero_anim_set(state == 0x1a ? 0x24 : 0x25, 0, static_cast<float>(frame_scale_i(6)));
        return 1;
    case 0x79:
        hero_view().substate = 2;
        hero_view().word_2284 = 0;
        hero_view().move_vel.ref() = hero_view().vec_110.ref();
        if (mode != 0) hero_anim_set(0xb, 0, static_cast<float>(frame_scale_i(0xc)));
        return 1;
    case 0x06: case 0x77: {
        const float f = lwc1(0x0015ed70);
        hero_view().substate = 2;
        hero_view().word_2284 = 0;
        hero_view().float_940 = f * 24.0f;
        hero_view().float_944 = f * 7.0f;
        if (hero_view().state == 0x77) {
            if (hero_view().form == 0) hero_view().half_22b2 = static_cast<uint32_t>(hero_sound_start(0x17, 0x20));
            const float lo = u2f(0x40490fdbu), hi = u2f(0x408ba058u);
            const float a = lwc1(0x0015ed6c);
            hero_view().tilt_target_0 = rand_range_signed_f(a * lo, a * hi);
            const float b = lwc1(0x0015ed6c);
            hero_view().tilt_target_1 = rand_range_signed_f(b * lo, b * hi);
        }
        hero_view().event_range = 0x68;
        hero_view().word_2088 = 0;
        hero_view().move_vel.ref() = hero_view().vec_110.ref();
        if (mode == 0) return 1;
        const uint32_t m = hero_view().form;
        if (m == 3) {
            hero_anim_set(6, 0, static_cast<float>(frame_scale_i(8)));
            return 2;
        }
        if (1.75f < hero_view().float_2dc) {
            hero_anim_set(0xb, 0, static_cast<float>(frame_scale_i(0xc)));
            hero_view().word_2088 = 1;
        } else {
            hero_anim_set(0xa, 0, static_cast<float>(frame_scale_i(0xa)));
        }
        return 1;
    }
    case 0x81: case 0x08: {
        const float lim = lwc1(0x0015ed6c) * 4.5f;
        const float sp = hero_view().float_160;
        if (state == 0x81) {
            hero_view().byte_22ca = 1;
            hero_view().event_range = 0x68;
            hero_view().substate = 1;
        } else {
            hero_view().substate = 5;
            hero_view().event_range = 0x68;
        }
        hero_view().word_2284 = 0;
        if (lim < sp) sub_00213de8(fpu_div(lim, sp));
        hero_view().move_vel.ref() = state == 0x81 ? hero_view().vec_110.ref() : hero_view().vel.ref();
        if (mode != 0) hero_anim_set(0x13, 0, -2.0f);
        return 1;
    }
    case 0x07: case 0x09: case 0x0a: case 0x0b: case 0x0c: case 0x0d: case 0x0e: case 0x0f:
    case 0x10: case 0x11: case 0x12: case 0x1c: case 0x29: case 0x2a: case 0x3c: case 0x49:
    case 0x4c: case 0x5e: case 0x69:
        return enter_jump(state, mode, hm_old, old_2088);
    case 0x13: case 0x14: case 0x15: case 0x20: case 0x23: case 0x51:
        return enter_attack(mode);
    case 0x21: {
        hero_view().substate = 0xa;
        hero_view().word_2284 = 0;
        hero_view().speed = lwc1(0x0015ed6c) * 9.0f;
        if (mode == 0) return 1;
        const uint32_t e = OV(0x0017bc28) + hero_view().word_a60.as<uint32_t>() * 0x2c;
        int32_t k = lw(e + 4);
        if (lw(e) == 1) k = 2;
        const int32_t n = frame_scale_i(5);
        hero_anim_set(static_cast<uint32_t>(k + 0x27), 5, static_cast<float>(n));
        const uint32_t w = sub_0020d460(0);
        if (moby_is_class_0x47(w) != 0) moby_anim_set(w, static_cast<uint32_t>(k + 7), 5, n);
        return 1;
    }
    case 0x7a:
        hero_view().substate = 0xa;
        hero_view().word_2284 = 0;
        hero_view().hop_heading = angle_add(hero_view().rot.z, u2f(0x40490fdbu));
        hero_view().speed = lwc1(0x0015ed6c) * 9.0f;
        if (mode != 0) hero_anim_set(0x29, 5, static_cast<float>(frame_scale_i(8)));
        return 1;
    case 0x16: {
        hero_view().substate = 7;
        hero_view().word_2284 = 0;
        sub_00213de8(0.5f);
        hero_view().half_1ee = static_cast<uint32_t>(frame_scale_i(0x2d));
        hero_view().move_vel.ref() = hero_view().vec_110.ref();
        vec3_clamp_length_v(hero_view().move_vel.ref(), lwc1(0x0015ed6c) * 7.0f);
        const uint32_t r = sub_0025a420(hero_view().moby, 1, 0);
        hero_counter_use(r != 0 ? float_to_int(lwc1(r + 0x2c)) : 1);
        hero_view().word_1c0 = static_cast<uint32_t>(frame_scale_i(0x4d));
        if (mode == 0) return 1;
        scripted_anim(0x10, -3.0f);
        return 1;
    }
    case 0x53:
        if (gameplay102_deadly_landing(0)) return 0;  // (1.02 Gameplay, fix 9: the 1.02 build's Novalis)
        hero_view().word_2284 = 0;
        hero_view().substate = 0;
        if (mode != 0) anim_fs(0, 0, state == 0x5a ? 0xf : 0xe);
        return 1;
    case 0x59:
        hero_view().word_2284 = 0;
        hero_view().substate = 0;
        if (mode == 0) return 1;
        anim_fs(4, 0, 7);
        sub_002325e0(0xe, 0x22);
        return 1;
    case 0x58:
        hero_view().substate = 2;
        hero_view().word_2284 = 0;
        hero_view().move_vel.ref() = hero_view().vec_110.ref();
        if (mode != 0) anim_fs(6, 0, 0xc);
        return 1;
    case 0x55:
        hero_view().substate = 2;
        hero_view().word_2284 = 0;
        hero_view().float_940 = lwc1(0x0015ed70) * 24.0f;
        hero_view().float_944 = lwc1(0x0015ed70) * 7.0f;
        hero_view().move_vel.ref() = hero_view().vec_110.ref();
        if (mode != 0) anim_fs(6, 0, 7);
        return 1;
    case 0x54: {
        if (gameplay102_deadly_landing(1)) return 0;  // (1.02 Gameplay, fix 9: the 1.02 build's Novalis)
        hero_view().substate = 1;
        hero_view().word_2284 = 0;
        const float v = vec2_length(hero_view().vec_110.ref()), cap = lwc1(0x0015ed6c) * 1.5f;
        hero_view().speed = v;
        if (cap < v) hero_view().speed = cap;
        hero_view().half_3b8 = 0;
        if (mode != 0) anim_fs(1, 0, 8);
        return 1;
    }
    case 0x57:
        hero_view().substate = 0x14;
        hero_view().word_2284 = 0;
        hero_view().push_vel.ref() = hero_view().vec_110.ref();
        if (mode != 0) anim_fs(3, 0, 0xc);
        return 1;
    case 0x56:
        hero_view().substate = 7;
        hero_view().word_2284 = 0;
        sub_00213de8(0.5f);
        hero_view().move_vel.ref() = hero_view().vec_110.ref();
        vec3_clamp_length_v(hero_view().move_vel.ref(), lwc1(0x0015ed6c) * 5.0f);
        hero_counter_use(1);
        hero_view().word_1c0 = static_cast<uint32_t>(frame_scale_i(0x4d));
        if (mode != 0) scripted_anim(2, -3.0f);
        return 1;
    case 0x42: {  // (rail: +0x5b0 speed capped at 2.5)
        hero_view().substate = 0xf;
        hero_view().word_2284 = 0;
        if (hero_view().word_570 == 0) hero_counter_use(1);
        hero_view().word_1c0 = static_cast<uint32_t>(frame_scale_i(0x4d));
        const float cap = lwc1(0x0015ed6c) * 2.5f;
        hero_view().float_5cc = cap;
        if (cap < hero_view().rail_base_speed) hero_view().rail_base_speed = cap;
        hero_view().float_5ac.set_as<uint32_t>(0);
        vec_clear(hero_view().move_vel.ref());
        vec_clear(hero_view().vel.ref());
        hero_view().move_vel.z = lwc1(0x0015ed6c) * 10.0f;
        if (mode != 0) hero_anim_set(0x10, 2, -3.0f);
        return 1;
    }
    // (0x1d, 0x1e, 0x1f, 0x72, 0x27 and 0x3b play their animation in every mode)
    case 0x1d: case 0x1f: case 0x72: case 0x27: {
        if (state == 0x1d || state == 0x72) hero_view().byte_20ac = 1;
        hero_view().substate = state == 0x27 ? 8u : 9u;
        hero_view().word_2284 = 0;
        if (state == 0x72) hero_hold_release();
        const uint32_t set = sub_00205000(0);
        anim_fs(set, 0, 10);
        return 1;
    }
    case 0x1e: {
        hero_view().word_2284 = 0x51;
        hero_view().substate = 0;
        if (sub_002050b8(lbu(hero_view().moby + 0x53)) == sub_00205000(1)) return 1;
        const uint32_t set = sub_00205000(1);
        anim_fs(set, 0, 5);
        return 1;
    }
    case 0x32:
        hero_view().byte_20ac = 1;
        hero_view().substate = 9;
        hero_view().word_2284 = 0;
        hero_view().byte_20a7 = 1;
        hero_view().byte_20ad = 1;
        if (mode != 0) hero_anim_set(sub_00205000(0), 0, -1.0f);
        return 1;
    case 0x78:
        hero_view().byte_20ac = 1;
        hero_view().substate = 9;
        hero_view().word_2284 = 0;
        hero_view().byte_20a7 = 1;
        vec_clear(hero_view().move_vel.ref());
        if (mode != 0) hero_anim_set(0xb, 0, -1.0f);
        return 1;
    case 0x3b: {
        hero_view().byte_20ad = 1;
        hero_view().byte_20a7 = 1;
        hero_view().substate = 9;
        const int32_t n = frame_scale_i(8);
        hero_anim_set(0x44, 2, static_cast<float>(n));
        const uint32_t w = hero_view().slots[0].moby;
        if (moby_is_class_0x47(w) != 0) moby_anim_set(w, 0xb, 2, n + frame_scale_i(5));
        return 1;
    }
    case 0x63: case 0x64:
        hero_view().substate = 0x18;
        hero_view().byte_20ac = 1;
        hero_hold_release();
        if (mode != 0) hero_anim_set(sub_00205000(0), 0, -1.0f);
        return 1;
    default:  // 5, 0x3e, 0x40, 0x48, 0x50, 0x6b..0x6f, 0x7e: only the common tail
        return 1;
    }
}
}  // namespace

// Enter hero state `state` (PLAYER+0x2084; previous one in +0x2090, previous substate +0x2094,
// +0x209c / +0x20a0 the ones before, +0x2098 the old state time +0x198). Refused (0) while in
// substate 0x14 unless (100, 2), on levels 2 / 6 unless mode 2, and in substates 2 / 7 with
// +0x22a8 clear except for a few states. Leaving mode 0 clears the per-state flags and retires
// the hero's child mobys; mode 3 is left for the states outside 0..1, 0x53..0x59, 0x65..0x67.
// The entry actions of the state follow (with mode != 0 its animation); the common tail then
// flags the jump-ready edges +0x210c / +0x2110, handles the substate change and resets the
// state timers. Returns 1 when entered.
// orig: L1:0x0023cf98 L2:0x0022b728 L3:0x00216648
int32_t hero_set_state_l1(uint32_t state, int32_t mode) {
    if (hero_view().substate == 0x14) {
        if (state != 100) return 0;
        if (mode != 2) return 0;
    }
    const int32_t lvl = lw(OV(0x0015f5c4));
    if ((lvl == 2 || lvl == 6) && mode != 2) return 0;
    if (hero_view().health == 0) {
        const int32_t sub = hero_view().substate;
        if (sub == 2 || sub == 7) {
            static const uint32_t ok[] = {6, 0x3d, 0x47, 0x57, 0x62, 0x77, 0x7b, 0x7c, 0x7f, 0x6a, 0x80, 0x82};
            bool found = false;
            for (uint32_t s : ok) found = found || s == state;
            if (!found) return 0;
        }
    }
    const uint32_t old_20a7 = hero_view().byte_20a7;
    const uint32_t hm = hero_view().moby;
    const uint32_t t198 = hero_view().state_frames.as<uint32_t>(), s2090 = hero_view().prev_state.as<uint32_t>(), s2094 = hero_view().word_2094.as<uint32_t>();
    const uint32_t s2084 = hero_view().state.as<uint32_t>(), s208c = hero_view().substate.as<uint32_t>();
    const uint32_t mode20a4 = hero_view().form;
    const uint32_t old_2088 = hero_view().word_2088.as<uint32_t>();
    hero_view().word_209c = s2090;
    hero_view().word_20a0 = s2094;
    hero_view().word_2098 = t198;
    hero_view().prev_state = s2084;
    hero_view().word_2094 = s208c;
    hero_view().state = state;
    hero_view().word_2088 = 0;
    hero_view().byte_20a5 = 0;
    hero_view().byte_20ac = 0;
    if (mode20a4 == 0) {
        sw(hm + 0x98, 0);
        hero_view().byte_20ad = 0;
        hero_view().byte_20a7 = 0;
        hero_view().byte_20b2 = 0;
        hero_view().byte_20af = 0;
        hero_view().half_22e0 = 0;
        retire_children(P + 0x1670);
    }
    if (hero_view().form == 3) {
        const uint32_t st = hero_view().state.as<uint32_t>();
        if (!(st - 0x53u < 7u) && !(st - 0x65u < 3u) && st != 0 && st != 1) {
            hero_mode3_exit();
            gameplay102_mode3_left(state);  // (1.02 Gameplay, fix 13: the 1.02 build's Novalis)
        }
    }
    hero_layers_start(hero_view().prev_state, hero_view().state);
    hero_view().event_range = 0;
    if (state < (on_aridia() ? 0x82u : 0x83u)) {
        const int32_t r = enter_state(state, mode, hm, old_2088);
        if (r == 0) return 0;
        if (r == 2) return 1;
    }
    if (old_20a7 != 0 && hero_view().byte_20a7 == 0) hero_view().slot_words_210c[0] = 1;
    if (hero_view().half_308 == 0 && hero_view().slots[1].item == 0x1c && hero_view().slot_words_20f0[1] != 0) hero_view().slot_words_210c[1] = 1;
    if (hero_view().substate != 0xf && hero_view().slots[1].item == 0x1d && hero_view().slot_words_20f0[1] != 0) hero_view().slot_words_210c[1] = 1;
    if (sub_0020d568() == 0 && hero_view().slots[1].item == 0 && hero_view().slot_words_20f0[1] != 0) hero_view().slot_words_210c[1] = 1;
    if (hero_view().substate == 0x14) {
        hero_hold_release();
        hero_view().byte_20ac = 1;
    }
    if (hero_view().substate != hero_view().word_2094) sub_00206c08();
    hero_view().state_frames = 0;
    hero_view().word_1a0 = 0;
    if (hero_view().substate != hero_view().word_2094) hero_view().word_19c = 0;
    hero_view().anim_timer = 0;
    return 1;
}

}  // namespace rac1
