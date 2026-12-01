// Novalis's (level 1) variants of the hero's timers, idle entry, landing and item use:
// Veldin's code minus the features Novalis's build does not have (movement modes 1 / 2, the
// swingshot, the hoverboard landing). Addresses are Novalis's.
#include <game/hero/hero.h>
#include <game/hero/inventory.h>
#include <game/enhance/advanced.h>
#include <game/ovl/hero_l1.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/vendor_tr.h>
#include <game/port_stubs.h>

namespace rac1 {

namespace {
constexpr uint32_t PAD = 0x0013c940;

float fs6c() { return lwc1(0x0015ed6c); }
uint32_t buttons() { return lwu(PAD + 0x1a0); }
int32_t& i32_at(uint32_t a) { return *static_cast<int32_t*>(ee_ram_ptr(a)); }  // orig: (helper) EE word
int16_t& i16_at(uint32_t a) { return *static_cast<int16_t*>(ee_ram_ptr(a)); }  // orig: (helper) EE halfword
// the C remainder of a ring index by the 32-entry history length
// orig: (helper) the (i < 0 ? i + 31 : i) >> 5 idiom
int32_t ring32(int32_t i) { return i - ((i < 0 ? i + 31 : i) >> 5) * 32; }
// the item's button pressed within `back` frames (pad history), 0 when not
// orig: (helper) a call of pad_button_history (0x266d60 on Veldin, 0x27b940 on Novalis)
uint32_t item_pressed(uint32_t mask, int32_t back) { return pad_button_history(mask, back, nullptr); }
}  // namespace

// The hero's per-frame timers and bookkeeping (Veldin's 0x2215c8) in Novalis's build: without the ship
// mode's +0x1636 countdown and the camera offsets of the movement modes 1 / 2.
// orig: L1:0x0023c710 L2:0x0022a988
void hero_timers_update_l1() {
    if (hero_view().byte_20ad == 0) hero_tilt_update();
    hero_view().state_frames = hero_view().state_frames.as<uint32_t>() + 1;
    hero_view().word_19c = hero_view().word_19c.as<uint32_t>() + 1;
    hero_view().word_1a0 = hero_view().word_1a0.as<uint32_t>() + 1;
    hero_view().anim_timer = hero_view().anim_timer.as<uint32_t>() + 1;
    timer_tick_i32(i32_at(hero_view().word_1c4.ee_addr()));
    timer_tick_i32(i32_at(hero_view().word_1c0.ee_addr()));
    timer_tick_i16(i16_at(hero_view().half_1b2.ee_addr()));
    timer_tick_i32(i32_at(hero_view().word_1b8.ee_addr()));
    timer_tick_i16(i16_at(hero_view().half_1d8.ee_addr()));
    timer_tick_i16(i16_at(hero_view().half_1de.ee_addr()));
    timer_tick_i32(i32_at(hero_view().word_1b4.ee_addr()));
    for (uint32_t a : {hero_view().half_1f0.ee_addr(), hero_view().half_1b0.ee_addr(), hero_view().half_1c8.ee_addr(), hero_view().half_1ca.ee_addr(), hero_view().half_1e4.ee_addr(), hero_view().half_1e6.ee_addr()}) timer_tick_i16(i16_at(a));
    for (uint32_t a : {hero_view().word_1cc.ee_addr(), hero_view().word_1d0.ee_addr(), hero_view().word_1d4.ee_addr()}) timer_tick_i32(i32_at(a));
    for (uint32_t a : {hero_view().half_1e8.ee_addr(), hero_view().half_1e0.ee_addr(), hero_view().half_1ee.ee_addr(), hero_view().push_timer.ee_addr(), hero_view().half_1f4.ee_addr(), hero_view().half_1f2.ee_addr(), hero_view().half_1dc.ee_addr(), hero_view().half_1f6.ee_addr(), hero_view().half_1da.ee_addr(), hero_view().half_1f8.ee_addr()}) timer_tick_i16(i16_at(a));
    if ((lwu(PAD + 0x1a0) & 5) == 0) hero_view().half_1ec = 0;
    if (hero_view().holds == 0) {
        hero_view().item_frames = 0;
    } else {
        hero_view().item_frames = hero_view().item_frames + 1;
    }
    if (lw(PAD + 0x1d4) != 0) {
        hero_view().word_1a8 = 0;
        hero_view().word_1ac = hero_view().word_1ac.as<uint32_t>() + 1;
    } else {
        hero_view().word_1ac = 0;
        hero_view().word_1a8 = hero_view().word_1a8 + 1;
    }
    if (hero_view().half_22de != 0 && timer_tick_i16(i16_at(hero_view().half_22de.ee_addr())) != 0 && hero_view().health != 0 && lw(OV(0x0015f5c4)) == 0) {
        if (hero_view().form == 3) {
            hero_mode_exit();
            if (pad_button_history(0x80, frame_scale_i(0x12), nullptr) != 0) hero_view().byte_20a6 = 1;
        } else {
            const uint32_t m = moby_spawn(0x27a);
            hero_view().extra_moby = m;
            if (m != 0) {
                V(m + 0x10) = hero_view().pos.ref();
                V(m + 0x40) = hero_view().rot.ref();
                sh(m + 0x32, 0x40);
                sb(hero_view().extra_moby + 0x31, 1);
                sw(hero_view().extra_moby + 0x90, 0);
                const uint32_t hm = hero_view().moby;
                sd(hero_view().extra_moby + 0x38, ld(hm + 0x38));
                moby_update_transform(hero_view().extra_moby);
                hero_mode_enter(3, 0x53, hero_view().extra_moby);
            }
        }
    }
    for (uint32_t e = OV(0x001798f0); e < OV(0x001798f0) + 0x230; e += 0x70) timer_tick_i32(i32_at(e));
    hero_view().float_22b8 = u2f(0x461c3c00u);
    bool rising = false;
    if (hero_view().half_30e != 0 && sub_00233a78(hero_view().move_vel.ee_addr()) < 0.0f) {
        if (hero_view().word_21b4 != 0x20) {
            rising = true;  // (the count is left as it is)
        } else {
            Vec4 sum;
            vec_clear(sum);
            for (int32_t i = 0; i < 8; ++i) {
                const int32_t v = hero_view().word_21b0 - i;
                Vec4 d;
                vec3_sub(d, hero_view().pos_ring[static_cast<uint32_t>(ring32(v + 0x1f))].ref(), hero_view().pos_ring[static_cast<uint32_t>(ring32(v + 0x1e))].ref());
                vec3_add(sum, sum, d);
            }
            vec3_scale(sum, sum, 1.0f / 8.0f);
            if (vec3_length(sum) < lwc1(0x0015ed6c)) {
                hero_view().half_1e2 = hero_view().half_1e2.as<uint16_t>() + 1;
                rising = true;
            }
        }
    }
    if (!rising) hero_view().half_1e2 = 0;
    sub_00221b68();
    const uint32_t mode = hero_view().form;
    (void)mode;
    sub_00233660(hero_view().centre.ee_addr(), 0.0f, 0.0f, u2f(0x3f333333u));
    if (inventory_view().owned[0x22] != 0) {
        hero_view().float_2288 = 12.0f;
        hero_view().float_228c = 4.5f;
    } else {
        hero_view().float_2288 = 3.0f;
        hero_view().float_228c = 1.75f;
    }
    if (hero_view().pos.z - hero_view().ground_z < 4.0f) {
        hero_view().camera_focus.ref() = hero_view().pos.ref();
        hero_view().camera_focus.z = hero_view().ground_z + 0.5f;
    } else {
        hero_view().camera_focus.ref() = hero_view().centre.ref();
    }
    if (hero_view().pos.z < 1.0f) hero_lost();
}

// Enter the idle state of the movement mode PLAYER+0x20a4 (Veldin's 0x227638; Novalis has modes 0: 0 and 3: 0x53).
// orig: L1:0x002405a0 L2:0x0022ea90
// 2: 0x5a, 3: 0x53).
void hero_enter_idle_l1() {
    const uint32_t m = hero_view().form;
    if (m == 0) {
        hero_set_state(0, 1);
    } else if (m == 3) {
        hero_set_state(0x53, 1);
    }
}

// Landing (Veldin's 0x2293a8) without the hoverboard surface case (+0x12e2: state 0x2f): with R1 / L1
// the crouch 4; with the stick the run 2 (or a landing roll into it); fast or after a long fall the hard
// landing 3; else standing 0 (after a long jump, with the item's landing animation).
// orig: L1:0x00242198 L2:0x002301f0
// 0x2f; with R1 / L1 the crouch 4; with the stick the run 2 (or a landing roll into it); fast
// or after a long fall the hard landing 3; else standing 0 (after a long jump, with the item's
// landing animation).
void hero_land_l1() {
    hero_view().word_2284 = 0;
    hero_stick_move(0, 1.0f);
    if ((buttons() & 0xa) != 0) {
        hero_set_state(4, 0);
        hero_anim_set(0xd, 2, -2.0f);
        sub_002325e0(3, 0x12);
        return;
    }
    if (u2f(0x3e99999au) < hero_view().stick_tilt && hero_view().word_1c4 == 0) {
        if (hero_view().swinging != 0 || hero_view().byte_20a9 != 0) {
            hero_set_state(2, 1);
            return;
        }
        if (hero_set_state(2, 0) == 0) return;
        hero_view().word_2088 = 1;
        int32_t blend = frame_scale_i(8);
        if (frame_scale_i(5) < hero_view().word_418) blend = frame_scale_i(0xe);
        hero_anim_set(4, lwu(OV(0x0015f6dc)), static_cast<float>(blend));
        hero_view().half_3bc = 1;
        return;
    }
    const bool hard = (fs6c() * 3.0f < hero_view().float_168 && frame_scale_i(3) < hero_view().word_418) || hero_view().state == 0x10;
    if (hard) {
        if (hero_set_state(3, 0) == 0) return;
        hero_anim_set(5, 0, -1.0f);
        vec3_clamp_length(hero_view().push_vel.ee_addr(), fs6c() * 5.0f);
        return;
    }
    if (!(frame_scale_i(0xc) < hero_view().word_418) && (hero_view().anim_flags & 2) == 0) return;
    if (hero_set_state(0, 0) == 0) return;
    if (sub_00205000(0) == 0x54) {
        const uint32_t set = sub_00205000(0);
        hero_anim_set(set, 0, static_cast<float>(frame_scale_i(0xf)));
    } else if ((hero_view().anim_flags & 2) != 0) {
        hero_anim_set(sub_00205000(0), 0, -2.0f);
    }
}

// The wrench (item 8) in Novalis's build: as Veldin's, the slam 0x14 without the +0x5fc test.
// orig: (helper) L1:0x00240ed8 case 8, the wrench)
void item_wrench_l1(uint32_t mask) {
    const uint32_t mode = hero_view().substate.as<uint32_t>();
    const bool ground = mode < 2 || (mode == 4 && hero_view().word_418 != 0);
    if (ground) {
        if (hero_view().byte_12ea != 0) return;
        int32_t ago = 0;
        if (pad_button_history(mask, frame_scale_i(7), &ago) == 0) return;
        const uint32_t held = hero_view().slots[0].moby;
        if (held == 0 || moby_is_class_0x47(held) == 0 || lbu(held + 0x20) != 0) return;
        const uint32_t st = hero_view().state.as<uint32_t>();
        if ((st == 1 || st == 0x1e) && frame_scale_i(0x14) < hero_view().state_frames) {
            hero_hold_moby_start();
            return;
        }
        if ((buttons() & 0xa) != 0) {
            hero_set_state(0x15, 1);
        } else {
            hero_set_state(hero_view().half_308 != 1 ? 0x13u : 0x70u, 1);
        }
        return;
    }
    const uint32_t st = hero_view().state.as<uint32_t>();
    bool air = st == 7 || st == 9 || st == 8 || st == 6 || st == 0x2d || st == 0x11;
    if (st == 0xe && 32.0f < hero_view().anim_pos) air = true;
    if (st == 0xb) {
        if (hero_view().word_450 == 3) {
            if (20.0f < hero_view().anim_pos) air = true;
        } else if (18.0f < hero_view().anim_pos) {
            air = true;
        }
    }
    if (air && frame_scale_i(0xa) < hero_view().state_frames) {
        int32_t back = frame_scale_i(0xa);
        if (hero_view().state == 0xb || hero_view().state == 0xe) back = frame_scale_i(0x12);
        if (item_pressed(mask, back) == 0) return;
        const float high = hero_view().half_41e != 0 ? u2f(0x3f11eb85u) : u2f(0x3dcccccdu);
        const bool slam = high < hero_view().float_2dc || (hero_view().state == 8 && u2f(0x3f11eb85u) < hero_view().float_2dc);
        if (slam) {
            hero_set_state(0x14, 1);
        } else if (hero_view().byte_12ea == 0) {
            hero_set_state(0x13, 1);
        }
        return;
    }
    if (hero_view().substate != 6) return;
    const uint32_t step = OV(0x0017bc28) + hero_view().word_a60.as<uint32_t>() * 0x2c;  // the combo table
    if (hero_view().state == 0x15 && frame_scale_i(0x1e) < hero_view().state_frames) {
        if (hero_view().word_a9c != 0) return;
        if (static_cast<float>(lw(step + 0x10)) <= hero_view().anim_pos && (buttons() & 0xa) != 0 &&
            item_pressed(mask, frame_scale_i(0xf)) != 0) {
            hero_set_state(0x15, 1);
            return;
        }
    }
    const int32_t chained = hero_view().word_a9c;
    if (chained != 0) return;
    if (!(static_cast<float>(lw(step + 0x10)) <= hero_view().anim_pos)) return;
    int32_t back = (float_to_int(hero_view().anim_pos) - lw(step + 0xc)) * 2;
    if (!(chained < back)) back = 1;
    if (frame_scale_i(0xf) < back) back = frame_scale_i(0xf);
    if (hero_view().byte_12ea != 0) return;
    if (item_pressed(mask, back) == 0) return;
    if ((buttons() & 0xa) != 0) {
        hero_set_state(0x15, 1);
    } else {
        hero_set_state(hero_view().half_308 == 1 ? 0x70u : 0x13u, 1);
    }
}

// A throwable / placeable item: the same code as Veldin's.
// orig: (helper) L1:0x00240ed8 cases 0xa, 0x11, 0x14, 0x18, 0x19)
void item_throw_l1(uint32_t mask) {
    const uint32_t mode = hero_view().substate.as<uint32_t>();
    bool go;
    if (mode == 0) {
        go = hero_view().state != 0x1e;
        if (!go) return;
    } else if (mode == 1 || mode == 0xc || mode == 5 || mode == 0xf || (mode == 4 && hero_view().half_4ac != 0)) {
        go = true;
    } else {
        if (hero_view().state != 0x23) return;
        if (!(25.0f < hero_view().anim_pos)) return;
    }
    if (hero_view().holds != 0) return;
    const int32_t hold = hero_view().slots[0].word_40;
    const int32_t f7 = frame_scale_i(7);
    int32_t ago = 0;
    if (pad_button_history(mask, hold < f7 ? hold : f7, &ago) == 0) {
        if ((buttons() & 0x20) == 0) return;
        if (!(frame_scale_i(8) < hold)) return;
        if (!(hold < frame_scale_i(0x11))) return;
    }
    if (sub_00233e98(-1) != 0) {
        const uint32_t m = hero_view().substate.as<uint32_t>();
        if (m == 0xc || m == 0 || hero_view().state == 3 || (m == 1 && hero_view().stick_tilt < u2f(0x3f333333u))) {
            hero_set_state(0x23, 1);
        } else {
            hero_hold_start();
        }
        return;
    }
    if (hero_view().slots[0].moby != 0) moby_sound_start(0, 0, hero_view().slots[0].moby);
}

// The item in hand (+0x10b8, its moby +0x1090, button mask +0x10a0) used from the input (Veldin's
// 0x227fa0) without the swingshot (item 0xc); Aridia's build (L2:0x0022ee00) has it (Veldin's case 0xc).
// orig: L1:0x00240ed8 L2:0x0022ee00
int32_t hero_item_use_l1() {
    if (hero_view().byte_20ac != 0 && (hero_view().slots[0].item != 8 || hero_view().half_308 != 1)) return 0;
    if (hero_view().form != 0) return 0;
    if (hero_view().slots[0].moby.as<int32_t>() == 0) return 0;
    if (advanced_rac3_wrench_out()) return 0;  // enhancement: R&C 3 takes no item input while the thrown wrench is out
    if (hero_view().slots[0].state != 2) return 0;
    const int32_t t0 = hero_view().state_frames;
    const uint32_t mask = hero_view().slots[0].button;
    switch (hero_view().slots[0].item.as<uint32_t>()) {
    case 8:
        item_wrench_l1(mask);
        break;
    case 0xc:
        if (on_aridia()) hero_item_swingshot(mask);
        break;
    case 0xa: case 0x11: case 0x14: case 0x18: case 0x19:
        item_throw_l1(mask);
        break;
    case 0xf: {  // a hold-to-use gadget
        const uint32_t mode = hero_view().substate.as<uint32_t>();
        if (!(mode < 2 || mode == 0xc || mode == 2 || mode == 4 || mode == 5 || mode == 0xf || hero_view().state == 0x1e)) break;
        if (hero_view().slots[0].moby.as<int32_t>() == 0) break;
        const uint32_t pv = lwu(hero_view().slots[0].moby + 0x78);
        bool start = ((buttons() & mask) != 0 && frame_scale_i(5) < hero_view().slots[0].word_40) || (lwu(PAD + 0x1a4) & mask) != 0;
        if (start && sub_00233e98(-1) != 0) {
            if (hero_view().holds == 0) hero_hold_start();
            break;
        }
        if ((buttons() & mask) == 0 || sub_00233e98(-1) != 0) break;
        if (sub_0028d8c0(hero_view().slots[0].moby, lw(pv + 0xc)) != 0) break;
        sw(pv + 0xc, static_cast<uint32_t>(moby_sound_start(0, 0, hero_view().slots[0].moby)));
        break;
    }
    case 0x12: {  // the thruster
        const uint32_t mode = hero_view().substate.as<uint32_t>();
        if (!(mode < 2 || (mode == 4 && hero_view().word_418 != 0))) break;
        if (hero_view().state == 1) break;
        const int32_t hold = hero_view().slots[0].word_40, f = frame_scale_i(0xa);
        int32_t ago = 0;
        if (pad_button_history(mask, hold < f ? hold : f, &ago) == 0) break;
        if (hero_view().slots[0].moby.as<int32_t>() == 0) break;
        hero_set_state(0x20, 1);
        if (hero_view().slots[0].moby != 0) moby_sound_start(0, 0, hero_view().slots[0].moby);
        break;
    }
    case 0x15:
        if (hero_view().slots[0].moby.as<int32_t>() != 0 && (lwu(PAD + 0x1a4) & mask) != 0) hero_hold_start();
        break;
    case 0x1f:
        if (hero_view().form != 0 || sub_0020fe30() == 0) break;
        if (item_pressed(mask, frame_scale_i(7)) == 0) break;
        if (lw(0x00141660) != 0x1f || lh(hero_view().slots[0].moby + 0xa6) != 0x1e3 || hero_view().half_22de != 0) break;
        hero_sound_start(0x18, 0);
        hero_view().scale_index = 1;
        hero_view().half_22de = 0x12;
        break;
    case 0x20: {
        const uint32_t mode = hero_view().substate.as<uint32_t>();
        if ((mode < 3 || mode == 4 || mode == 5) && item_pressed(mask, frame_scale_i(8)) != 0) {
            vendor_screen_start_tr(0);  // (0x29a6b0: the vendor screens with no Vendor moby)
        }
        break;
    }
    default:
        break;
    }
    if (hero_view().state_frames == t0) {  // no state change: crouch on R1 over a low ceiling
        constexpr OvConst<0x0015f674u> TIMER{};
        const bool can = sub_0020d498(3) == 3 && hero_view().state != 0x81 && (hero_view().half_308 == 0 || inventory_view().owned[0x1c] == 0) &&
                         hero_view().half_22d8 == 0;
        if (can) {
            timer_tick_i32(*static_cast<int32_t*>(ee_ram_ptr(TIMER)));
            if (lw(TIMER) != 0) {
                const uint32_t mode = hero_view().substate.as<uint32_t>();
                const bool stand = mode < 2 || mode == 0xc || ((mode == 2 || mode == 4) && hero_view().word_300 != 0);
                constexpr uint64_t BOTH = 0x0000000800000008ull;  // R1 held and pressed
                if (stand && (ld(PAD + 0x1a0) & BOTH) == BOTH) hero_set_state(0x81, 1);
            }
            if ((lwu(PAD + 0x1a4) & 8) != 0 && hero_view().state != 0x81) sw(TIMER, static_cast<uint32_t>(frame_scale_i(0x1e)));
        } else {
            const uint32_t st = hero_view().state.as<uint32_t>();
            if (st != 0x13 && st != 0x81 && st != 0x15 && st != 0x16) hero_view().byte_22ca = 0;
        }
    }
    return hero_view().state_frames < t0 ? 1 : 0;
}

}  // namespace rac1
