// Ported overlay code: the hero's per-frame update root (0x2070d0) and its direct helpers.
#include <game/ovl/player_parts.h>
#include <game/ovl/frame_stages.h>
#include <game/hero/hero.h>
#include <game/hero/hero_state.h>
#include <game/hero/inventory.h>
#include <game/enhance/fixes102.h>
#include <game/enhance/level_mod_hero.h>
#include <game/enhance/session_runtime.h>
#include <game/ovl/hero_l1.h>
#include <game/ovl/hero_l2.h>
#include <game/ovl/hero_move_mode.h>
#include <game/ovl/variants_l10.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/screen_fade.h>
#include <game/port_stubs.h>

namespace rac1 {

namespace {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
constexpr PlayerHero P{};
#else
constexpr uint32_t P = g::PLAYER;
#endif
constexpr uint32_t PAD = 0x0013c940;

int32_t& i32_at(uint32_t a) { return *static_cast<int32_t*>(ee_ram_ptr(a)); }  // orig: (helper) EE word

// orig: (helper) enter a state, forced (mode 1)
void set_state_forced(uint32_t st) { hero_set_state(st, 1); }

// the C remainder of a ring index by the 32-entry history length
// orig: (helper) the (i < 0 ? i + 31 : i) >> 5 idiom
int32_t ring32(int32_t i) { return i - ((i < 0 ? i + 31 : i) >> 5) * 32; }
}  // namespace

// The hero's per-frame timers and bookkeeping: the tilt (unless +0x20ad); the state / sub-state
// frame counters +0x198..+0x1a4; the countdown timers +0x1b0..+0x1f8; +0x1ec cleared without L1 /
// L2, +0x1bc counting the frames with an item in hand, +0x1a8 / +0x1ac the frames without / with
// +0x1d4 on the pad; the 0x53 set's countdown +0x22de: when it runs out with air left (and no
// cutscene 0x15f5c4) the mode 3 ends (the swing still queued on square), else the moby 0x27a is
// spawned at the hero and ridden in mode 3, state 0x53; mode 2's +0x1636; the 5 idle-event timers
// (0x1798f0, stride 0x70); +0x22b8 reset to 9999; +0x1e2 counts the airborne-and-rising frames whose
// average step over the last 8 positions (+0x1b00 ring) is under fs6c; the gait / camera offsets
// (+0xd0, +0x2288 / +0x228c) by mode; the camera focus +0xc0 (the feet + 0.5 when within 4 of the
// ground, else +0xd0); lost below z 1.
// orig: 0x002215c8
void hero_timers_update() {
    player_parts_need(kPartPad);
    if (on_l1_family() || on_rilgar()) return hero_timers_update_l1();
    if (hero_view().byte_20ad == 0) hero_tilt_update();
    hero_view().state_frames = hero_view().state_frames.as<uint32_t>() + 1;
    hero_view().word_19c = hero_view().word_19c.as<uint32_t>() + 1;
    hero_view().word_1a0 = hero_view().word_1a0.as<uint32_t>() + 1;
    hero_view().anim_timer = hero_view().anim_timer.as<uint32_t>() + 1;
    timer_tick_i32(hero_view().word_1c4.ref());
    timer_tick_i32(hero_view().word_1c0.ref());
    timer_tick_i16(hero_view().half_1b2.ref());
    timer_tick_i32(hero_view().word_1b8.ref());
    timer_tick_i16(hero_view().half_1d8.ref());
    timer_tick_i16(hero_view().half_1de.ref());
    timer_tick_i32(hero_view().word_1b4.ref());
    for (uint32_t a : {offsetof(Hero, half_1f0), offsetof(Hero, half_1b0), offsetof(Hero, half_1c8), offsetof(Hero, half_1ca), offsetof(Hero, half_1e4), offsetof(Hero, half_1e6)}) timer_tick_i16(hero_view().field_at<int16_t>(a).ref());
    for (uint32_t a : {offsetof(Hero, word_1cc), offsetof(Hero, word_1d0), offsetof(Hero, word_1d4)}) timer_tick_i32(hero_view().field_at<int32_t>(a).ref());
    for (uint32_t a : {offsetof(Hero, half_1e8), offsetof(Hero, half_1e0), offsetof(Hero, half_1ee), offsetof(Hero, push_timer), offsetof(Hero, half_1f4), offsetof(Hero, half_1f2), offsetof(Hero, half_1dc), offsetof(Hero, half_1f6), offsetof(Hero, half_1da), offsetof(Hero, half_1f8)}) timer_tick_i16(hero_view().field_at<int16_t>(a).ref());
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
    if (hero_view().half_22de != 0 && timer_tick_i16(hero_view().half_22de.ref()) != 0 && hero_view().health != 0 && lw(OV(0x0015f5c4)) == 0) {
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
    if (hero_has_giant_clank() && hero_view().form == 2) timer_tick_i16(hero_view().half_1636.ref());
    for (uint32_t e = OV(0x001798f0); e < OV(0x001798f0) + 0x230; e += 0x70) timer_tick_i32(i32_at(e));
    hero_view().float_22b8 = u2f(0x461c3c00u);
    bool rising = false;
    if (hero_view().half_30e != 0 && sub_00233a78_v(hero_view().move_vel.ref()) < 0.0f) {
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
    if (hero_has_clank() && mode == 1) {
        sub_00233660_v(hero_view().centre.ref(), 0.0f, 0.0f, u2f(0x3ecccccdu));
        hero_view().float_2288 = 2.125f;
        hero_view().float_228c = 1.25f;
    } else if (hero_has_giant_clank() && mode == 2) {
        sub_00233660_v(hero_view().centre.ref(), 0.0f, 0.0f, 4.0f);
        hero_view().float_2288 = 15.0f;
        hero_view().float_228c = 3.0f;
    } else {
        sub_00233660_v(hero_view().centre.ref(), 0.0f, 0.0f, u2f(0x3f333333u));
        if (inventory_view().owned[0x22] != 0) {
            hero_view().float_2288 = 12.0f;
            hero_view().float_228c = 4.5f;
        } else {
            hero_view().float_2288 = 3.0f;
            hero_view().float_228c = 1.75f;
        }
    }
    if (hero_view().pos.z - hero_view().ground_z < 4.0f) {
        hero_view().camera_focus.ref() = hero_view().pos.ref();
        hero_view().camera_focus.z = hero_view().ground_z + 0.5f;
    } else {
        hero_view().camera_focus.ref() = hero_view().centre.ref();
    }
    if (hero_view().pos.z < 1.0f) hero_lost();
}

// The hero's control tick: the ground mode (+0x20b3), the stick tilt (+0x229c), the move input
// +0x1d20 (the left stick; the d-pad when the stick is under 0.25), the state update, the heading
// ring (+0x2128, 32 entries) and position ring (+0x1b00), the rotation matrix (+0x00) from the angles
// +0x90 and its transpose (+0x40), then the gait, the motion and the per-frame timers.
// orig: 0x00211670
void hero_tick() {
    player_parts_need(kPartPad);
    const int32_t mode = sub_00233440();
    hero_view().move_mode = static_cast<uint32_t>(mode);
    const float tilt = sub_00211830();
    hero_view().stick_tilt = tilt;
    hero_view().word_240 = 0;
    hero_view().stick_move.x = lwc1(PAD + 0x108);
    hero_view().stick_move.y = lwc1(PAD + 0x10c);
    if (vec2_length(hero_view().stick_move.ref()) < 0.25f) {  // the d-pad: right - left, down - up
        const uint32_t b = lwu(PAD + 0x1b0);
        const int32_t x = static_cast<int32_t>((b >> 13) & 1) - static_cast<int32_t>((b >> 15) & 1);
        const int32_t y = static_cast<int32_t>((b >> 14) & 1) - static_cast<int32_t>((b >> 12) & 1);
        hero_view().stick_move.x = static_cast<float>(x);
        hero_view().stick_move.y = static_cast<float>(y);
    }
    hero_state_update();
    hero_view().ring[static_cast<uint32_t>(hero_view().ring_index)] = hero_view().rot.z;
    hero_view().ring_index = static_cast<uint32_t>(ring32(hero_view().ring_index + 1));
    hero_view().ring_count = static_cast<uint32_t>(hero_view().ring_count + 1 < 0x21 ? hero_view().ring_count + 1 : 0x20);
    hero_view().pos_ring[static_cast<uint32_t>(hero_view().word_21b0)].ref() = hero_view().pos.ref();
    hero_view().word_21b0 = static_cast<uint32_t>(ring32(hero_view().word_21b0 + 1));
    hero_view().word_21b4 = static_cast<uint32_t>(hero_view().word_21b4 + 1 < 0x21 ? hero_view().word_21b4 + 1 : 0x20);
    euler_to_mat4_vu(hero_view().matrix.ref(), hero_view().rot.ref());
    mat4_identity(hero_view().move_matrix.ref());
    mat3_transpose(hero_view().move_matrix.ref(), hero_view().matrix.ref());
    hero_gait_update();
    hero_motion_update();
    hero_timers_update();
}

namespace {
// the hero's feet within 1 of the height h (0.25 above them) and below it, coming down
// orig: (helper) the hazard tests of hero_surface_update (blocks 0x20bcc8 / 0x20bd68 / 0x20be30)
bool sinking_into(float h) {
    if (!(abs_f(h - (hero_view().pos.z + 0.25f)) < 1.0f)) return false;
    return 0.0f < h - hero_view().pos.z;
}
}  // namespace

// The surface under the hero (+0x12e0, consumed and reset to -1 here; +0x12e1.. the flags it sets,
// +0x12ed kept): 2 deep water (+0x12e7; the 0xad moby +0x10e0 sets +0x308), 0xe shallow water
// (+0x12e4 at 0.2), 0 water (+0x12e4, the depth +0x22a4, +0x20a9 wading at 0.25..0.85), 3 lava
// (+0x12e6), 0xb quicksand (+0x12eb), 4 slippery (+0x12e3), 7 (+0x12e2), 0xd (+0x12ec), 1 deadly
// water (+0x12e5), 8 / 0xc (+0x12ea), 9 (+0x12ee); on level 0xd a type-0xb wall at the gait centre
// sinks the hero (0x7b). Then the states they force: 0x31 sliding on slippery ground (not sub-states
// 0x10 / 0x14 / 7), the deadly water's 0x7d (on the ship) or drowning 0x3c / 0x7c, 0x7f, the lava's
// 0x68 / 0x7b and the quicksand's 0x7b once sunk in and coming down.
// orig: 0x0020b960
void hero_surface_update() {
    if (on_novalis() || on_kerwan()) return hero_surface_update_l1();
    if (on_aridia()) return hero_surface_update_l2();
    const uint32_t keep = hero_view().byte_12ed;
    const int32_t kind = hero_view().half_12e0;
    {
        const HeroEeWrite w(P + 0x12e0, 0x10);  // (the raw write goes past the view: hero_state.h)
        mem_clear128(P + 0x12e0, 0x10);
    }
    hero_view().byte_12ed = keep;
    hero_view().half_12e0 = 0xffff;
    hero_view().byte_20a9 = 0;
    hero_view().half_308 = 0;
    if (kind == -1) return;
    if (kind == 2 && (hero_view().half_30c.as<int16_t>() == 0 || hero_view().float_2dc < u2f(0x3e99999au))) {
        hero_view().byte_12e7 = 1;
        if (hero_view().form == 0) {
            const uint32_t m = hero_view().slots[1].moby;
            if (m != 0 && lh(m + 0xa6) == 0xad) hero_view().half_308 = 1;
        }
    }
    if (hero_has_water() && kind == 0xe) {
        hero_view().byte_12e4 = 1;
        hero_view().float_22a4 = u2f(0x3e4ccccdu);
        hero_view().water_z = hero_view().ground_z + u2f(0x3e4ccccdu);
    }
    if (hero_has_water() && kind == 0) {
        const float d = hero_view().water_z - hero_view().ground_z;
        hero_view().float_22a4 = d;
        if (d < u2f(0x3f59999au) && 0.25f < d) hero_view().byte_20a9 = 1;
        hero_view().byte_12e4 = 1;
    }
    if (hero_has_lava() && kind == 3) hero_view().lava = 1;
    if (hero_has_quicksand() && lw(0x0015ed84) == 0xd && hero_view().state != 0x7b) {
        const float r = hero_view().radius + u2f(0x3cf5c28fu);
        if (sphere_collide_v(hero_view().centre.ref(), r, 2, 0) != 0 && sub_001f35d8() == 0xb) {
            set_state_forced(0x7b);
            return;
        }
    }
    if (hero_has_quicksand() && kind == 0xb) hero_view().quicksand = 1;
    if (hero_has_hoverboard() && kind == 5) hero_view().byte_12e8 = 1;
    if (hero_has_hoverboard() && kind == 6) hero_view().byte_12e9 = 1;
    if (hero_has_beam() && kind == 2) hero_view().byte_12e7 = 1;
    if (hero_has_ice_slide() && kind == 4) hero_view().byte_12e3 = 1;
    if (hero_has_skate() && kind == 7) hero_view().swinging = 1;
    if (hero_has_sink_7f() && kind == 0xd) hero_view().byte_12ec = 1;
    if (hero_has_state_7c() && kind == 1) hero_view().byte_12e5 = 1;
    if (kind == 8) hero_view().byte_12ea = 1;
    if (kind == 9) hero_view().byte_12ee = 1;
    if (kind == 0xc) hero_view().byte_12ea = 1;
    if (on_kalebo() && level_mod_kalebo_surface(kind)) return;
    if (hero_has_ice_slide() && hero_view().byte_12e3 != 0 && hero_view().word_300 != 0) {  // sliding
        const uint32_t sub = hero_view().substate.as<uint32_t>();
        if (sub != 0x10 && sub != 0x14 && sub != 7) {
            set_state_forced(0x31);
            return;
        }
    }
    if (hero_has_state_7c() && hero_view().byte_12e5 != 0) {  // deadly water
        if (hero_has_clank() && hero_view().word_300 != 0 && hero_view().form == 1) {
            if (hero_view().state != 0x7d) {
                set_state_forced(0x7d);
                return;
            }
        }
        if (hero_view().byte_12e5 != 0 && hero_view().word_300 != 0 && !(hero_view().state == 0x3c && hero_view().half_41e == 0)) {
            hero_mode3_exit();
            set_state_forced(hero_view().health != 0 ? 0x3cu : 0x7cu);
            return;
        }
    }
    if (hero_has_sink_7f() && hero_view().byte_12ec != 0 && hero_view().state != 0x7f && sinking_into(hero_view().water_z) && hero_view().vel.z < 0.0f) {
        hero_mode3_exit();
        set_state_forced(0x7f);
        return;
    }
    if (hero_has_lava() && hero_view().lava != 0 && hero_view().state != 0x68 && hero_view().state != 0x7b && sinking_into(hero_view().float_2f4)) {  // lava
        const bool falling = hero_view().state != 0x69 || hero_view().half_41e != 0;
        if (falling && hero_view().vel.z < 0.0f) {
            hero_mode3_exit();
            set_state_forced(hero_view().health != 0 ? 0x68u : 0x7bu);
            return;
        }
    }
    if (!hero_has_lava() || hero_view().quicksand == 0 || hero_view().state == 0x7b) return;  // quicksand
    if (!sinking_into(hero_view().float_2f4) || !(hero_view().vel.z < 0.0f)) return;
    if (gameplay102_quicksand_lost()) return;  // (1.02 Gameplay, fix 9: the 1.02 build, 0x20c514)
    hero_mode3_exit();
    set_state_forced(0x7b);
}

namespace {
constexpr OvConst<0x00179ac0u> ITEMS{};  // the item table, 0x4c per item (+8 slot, +0x10 / +0x14 moby classes, +0x18 hand)

// a freshly spawned hand moby: drawn (+0x32 0x20, +0x31 1), lit like the hero moby (+0x38), +0x73
// 0x18 when its class has +6
// orig: (helper) the spawn tail repeated in hero_equipment_spawn
void item_moby_init(uint32_t m, bool depth) {
    sh(m + 0x32, 0x20);
    sb(m + 0x31, 1);
    const uint32_t cls = lwu(m + 0x24);
    sd(m + 0x38, ld(hero_view().moby + 0x38));
    if (depth && lbu(cls + 6) != 0) sb(m + 0x73, 0x18);
}
}  // namespace

// Spawns the hero's equipment mobys that are missing: the item in hand (slot by the item table's
// +8; the item +0x20d4, else 8 on 0x15ed90, else the last item 0x141660, else 8 the wrench; its
// textures uploaded and the three hand-bone blocks 0x140c40 cleared; the wrench starts animation 1
// and is held by square 0x80, others by circle 0x20), only within the item budget 0x15f3f8 and with
// no override +0x20b8 (but 0x24); the pack +0x1180 (+0x20e0, else 0x14166c, else 3 / 2 by
// 0x15ed94; the hidden flags with +0x22d8; the helipack's two rotors 0xa7) and its second part
// +0x1184; the helmet +0x1130 (+0x20dc or 0x141668); the boots +0x10e0 / +0x10e4 (0x141664); and
// the three gadget extras +0x11d0 / +0x11d4 / +0x1220 (items 0x21..0x23) when owned (0x13d4e1..3).
// orig: 0x0020ea80
void hero_equipment_spawn() {
    if (hero_view().slots[0].moby == 0 && hero_view().slots[0].delay < lw(OV(0x0015f3f8)) && (hero_view().slot_requests[0] == 0 || hero_view().slot_requests[0] == 0x24)) {
        uint32_t item = hero_view().slot_kinds[0].as<uint32_t>();
        if (item == 0) {
            if (lw(0x0015ed90) != 0) {
                item = 8;
            } else {
                item = lwu(0x00141660);
                if (item == 0) item = 8;
            }
        }
        item_class_load(lwu(ITEMS + item * 0x4c + 0x10), -1);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        for (uint32_t b = P + 0x18f0, end = b + 0x210; b < end; b += 0xb0) {
#else
        for (uint32_t b = 0x00140c40; b < 0x00140c40 + 0x210; b += 0xb0) {
#endif
            mem_fill32(b, 0, 0xb0);
            sh(b + 0xa0, 0xffff);
        }
        hero_view().slots[0].item = item;
        const uint32_t slot = lwu(ITEMS + item * 0x4c + 8);
        const uint32_t m = moby_spawn(lwu(ITEMS + hero_view().slots[slot].item.as<uint32_t>() * 0x4c + 0x10));
        if (m != 0) {
            item_moby_init(m, true);
            hero_view().slots[slot].moby = m;
            hero_view().slots[slot].state = 2;
            if (item == 8) {
                hero_view().slots[slot].button = 0x80;
                moby_anim_set(m, 1, 0, 1);
            } else {
                hero_view().slots[slot].button = 0x20;
            }
            hero_view().byte_20ab = lbu(ITEMS + hero_view().slots[slot].item.as<uint32_t>() * 0x4c + 0x18);
        }
    }
    if (hero_view().slots[3].moby == 0) {  // the pack
        uint32_t pack = hero_view().slot_kinds[3].as<uint32_t>();
        if (pack == 0) {
            pack = lwu(0x0014166c);
            if (pack == 0) pack = lw(0x0015ed94) != 0 ? 3u : 2u;
        }
        hero_view().slots[3].item = pack;
        const uint32_t m = moby_spawn(lwu(ITEMS + pack * 0x4c + 0x10));
        if (m != 0) {
            item_moby_init(m, true);
            hero_view().slots[3].state = 2;
            hero_view().slots[3].moby = m;
            if (hero_view().half_22d8 != 0) {
                sh(m + 0x34, lhu(m + 0x34) | 0x41u);
            } else if (hero_view().slots[3].item == 3) {
                spawn_moby_a7(0);
                spawn_moby_a7(1);
            }
        }
    }
    if (hero_view().slots[3].moby_2 == 0) {  // the pack's second part
        const uint32_t m = moby_spawn(lwu(OV(0x00179b1c)));
        if (m != 0) {
            item_moby_init(m, true);
            hero_view().slots[3].state = 2;
            hero_view().slots[3].moby_2 = m;
            if (hero_view().half_22d8 != 0) sh(m + 0x34, lhu(m + 0x34) | 0x41u);
        }
    }
    if (hero_view().slots[2].moby == 0 && (lwu(0x00141668) != 0 || hero_view().slot_kinds[2].as<uint32_t>() != 0)) {  // the helmet
        hero_view().slots[2].item = hero_view().slot_kinds[2].as<uint32_t>() != 0 ? hero_view().slot_kinds[2].as<uint32_t>() : lwu(0x00141668);
        const uint32_t m = moby_spawn(lwu(ITEMS + hero_view().slots[2].item.as<uint32_t>() * 0x4c + 0x10));
        if (m != 0) {
            sh(m + 0x32, 0x20);
            sb(m + 0x31, 1);
            const uint32_t f = lhu(m + 0x34) | 2u;
            const uint32_t cls = lwu(m + 0x24);
            const uint64_t lit = ld(hero_view().moby + 0x38);
            sh(m + 0x34, f);
            sd(m + 0x38, lit);
            sw(m + 0x74, 0);
            if (lbu(cls + 6) != 0) sb(m + 0x73, 0x18);
            sh(m + 0x34, lhu(m + 0x34) | 0x800u);
            hero_view().slots[2].state = 2;
            hero_view().slots[2].moby = m;
        }
    }
    if (hero_view().slots[1].moby == 0 && lwu(0x00141664) != 0) {  // the boots
        const uint32_t boots = lwu(0x00141664);
        hero_view().slots[1].item = boots;
        const uint32_t m = moby_spawn(lwu(ITEMS + boots * 0x4c + 0x10));
        if (m != 0) {
            item_moby_init(m, true);
            hero_view().slots[1].moby = m;
            hero_view().slots[1].state = 2;
        }
        const uint32_t m2 = moby_spawn(lwu(ITEMS + lwu(0x00141664) * 0x4c + 0x14));
        if (m2 != 0) {
            item_moby_init(m2, true);
            hero_view().slots[1].moby_2 = m2;
            hero_view().slots[1].state = 2;
        }
    }
    if (hero_view().slots[4].moby == 0 && inventory_view().owned[0x21] != 0) {
        const uint32_t m = moby_spawn(lwu(OV(0x0017a49c)));
        hero_view().slots[4].item = 0x21;
        if (m != 0) {
            item_moby_init(m, true);
            hero_view().slots[4].moby = m;
            hero_view().slots[4].state = 2;
        }
    }
    if (hero_view().slots[4].moby_2 == 0 && inventory_view().owned[0x22] != 0) {
        const uint32_t m = moby_spawn(lwu(OV(0x0017a4e8)));
        hero_view().slots[4].item = 0x22;
        if (m != 0) {
            item_moby_init(m, false);
            hero_view().slots[4].state = 2;
            hero_view().slots[4].moby_2 = m;
        }
    }
    if (hero_view().slots[5].moby != 0 || inventory_view().owned[0x23] == 0) return;
    const uint32_t m = moby_spawn(lwu(OV(0x0017a534)));
    hero_view().slots[5].item = 0x23;
    if (m == 0) return;
    item_moby_init(m, false);
    hero_view().slots[5].state = 2;
    hero_view().slots[5].moby = m;
}

// The hero's item mobys each frame: +0x20ac / +0x20a7 (hands busy) on a 0xad-moby ride (+0x308 1), in
// sub-states 0x15 / 0x16 or while sub_0020d568 holds; +0x20ae (item hidden) likewise, or in
// sub-state 3 or state 0x12; then the missing equipment spawned, the slot mobys and gadgets
// updated and the slots stepped.
// orig: 0x00210928
void hero_items_update() {
    const bool riding = hero_view().half_308 == 1 || hero_view().substate.as<uint32_t>() - 0x15u < 2u || sub_0020d568() != 0;
    if (riding) {
        hero_view().byte_20ac = 1;
        hero_view().byte_20a7 = 1;
    }
    if (sub_0020d568() != 0) {
        hero_view().item_hidden = 1;
    } else {
        const uint32_t sub = hero_view().substate.as<uint32_t>();
        const bool hide = sub == 0x15 || sub == 0x16 || sub == 3 || hero_view().state == 0x12;
        hero_view().item_hidden = hide ? 1u : 0u;
    }
    hero_equipment_spawn();
    hero_slot_mobys_update();
    sub_00234808();
    hero_gadget_glow();
    hero_slots_update(0x00140000);  // (the caller hero_update's $s1, handed through)
}

// The hero's per-frame update: off the map (x or y outside 2..1022) the screen fades and the hero
// is flagged lost (+0x20b1); in a movement mode (+0x20a4) the mode's own update; otherwise the
// animation, the control tick, the surface, the ledge / rail checks and the state transitions, then
// (still on foot) sounds, look and head motion, bones, the hero moby, items, layers, camera 7,
// footsteps and cheats; the map revealed around the hero (not in sub-state 0x16 / state 0x32), the
// hero moby's lighting, the clank glow and the shadow.
// orig: 0x002070d0
void hero_frame_update() {
    const FrameStageScope stage_scope(FrameStage::Hero);  // (host: the testing hook, frame_stages.h; nothing unless set)
    const SessionHeroFrame hero_frame;  // (enhancement: a session: the mobys spawned meanwhile are the hero's, session_runtime.h)
    if (on_l1_family() || on_rilgar()) return hero_frame_update_l1();
    const float x = hero_view().pos.x;
    const float y = hero_view().pos.y;
    if (x < 2.0f || y < 2.0f || 1022.0f < x || 1022.0f < y) {
        screen_fade(frame_scale_i(0x10));
        hero_view().respawn = 1;
        return;
    }
    hero_view().queued_once = 0;
    hero_view().queue_count = 0;
    if (hero_view().form != 0) {
        hero_move_mode();
        return;
    }
    hero_anim_advance();
    hero_tick();
    hero_surface_update();
    hero_ledge_grab_check();
    if (hero_has_grind()) hero_rail_land_check();
    if (hero_has_state_74()) hero_rail_grab_check();
    hero_input_update();
    if (hero_view().form != 0) return;
    hero_delayed_sounds();
    hero_look_fx();
    hero_wall_lean();
    hero_head_motion();
    hero_look_at_update();
    sub_0020a9e8();
    hero_head_look();
    clank_glow_blink();
    hero_aim_bones();
    bone_nodes_update();
    hero_moby_update();
    hero_chain_world(0);
    hero_items_update();
    hero_layers_tick();
    sub_00207c48();
    sub_00207a58();
    sub_00206cf8();
    hero_camera_7_update();
    hero_footsteps_update();
    cheat_input();
    sub_001f6c20();  // (empty; the original hands it the hero moby)
    if (hero_view().substate != 0x16 && hero_view().state != 0x32) map_reveal(hero_view().pos.ee_addr());
    moby_update_light(hero_view().moby);
    sub_002076a8();
    hero_shadow_update();
}

// The hero at the level start: the player block cleared, the hero moby (the first moby of class 0
// in 0x15ffd8..0x15ffdc) dropped onto the floor below it (0.5 up), taken as the hero moby (+0x2080,
// +0xa88, flag 2) with its position and facing, the ground and the hero moby updated, the respawn
// point 0x13e090 set (unless 0x160540); the last item 0x141660 defaults to 10; the 31 bone nodes
// (0x17a680) reset; the 8 slot targets +0x2218.. set to -1; the health +0x22a8 from 0x15eda0 (and
// its saved copies), the camera offsets +0x2288 / +0x228c, the idle-event timer +0x1010 (180..300
// frames), +0xd20 / +0x1014 / +0x1018.
// orig: 0x00204c60
void hero_init() {
    player_parts_need(kPartPose);
    {
        const HeroEeWrite w(P, 0x2310);  // (the raw clear goes past the view: hero_state.h)
        mem_fill32(P, 0, 0x2310);
    }
    const uint32_t start = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffdc));
    for (uint32_t m = start; m < end; m += 0x100) {
        if (lh(m + 0xa6) != 0) continue;
        hero_view().moby = m;
        const float z = floor_probe(0.5f, m + 0x10, 0);
        if (0.0f < z) swc1(hero_view().moby + 0x18, z);
        const uint32_t hm = hero_view().moby;
        sh(hm + 0x34, lhu(hm + 0x34) | 2u);
        hero_view().rider_moby = hm;
        hero_view().rot.z = lwc1(hm + 0x48);
        hero_view().pos.ref() = V(hm + 0x10);
        hero_ground_update();
        hero_moby_update();
        if (lw(OV(0x00160540)) == 0) {
            V(0x0013e090) = hero_view().pos.ref();
            V(0x0013e0a0) = hero_view().rot.ref();
        }
        break;
    }
    if (lw(0x00141660) == 0) sw(0x00141660, 10);
    for (uint32_t b = OV(0x0017a680); b < OV(0x0017a680) + 31 * 0xb0; b += 0xb0) {
        sb(b + 1, 0);
        for (uint32_t o : {0x60u, 0x40u, 0x50u, 0x90u, 0x70u, 0x80u}) vec_clear(V(b + o));
    }
    for (uint32_t k = 0; k < 8; ++k) hero_view().held_slots[k] = 0xffffffffu;
    hero_view().health = lwu(0x0015eda0);
    hero_view().float_2288 = 2.125f;
    hero_view().float_228c = 1.25f;
    hero_view().word_22ac = 4;
    hero_view().half_22b0 = hero_view().field_at<uint16_t>(offsetof(Hero, health));
    const int32_t lo = frame_scale_i(0xb4);
    const int32_t hi = frame_scale_i(0x12c);
    hero_view().word_1010 = static_cast<uint32_t>(rand_range(lo, hi));
    hero_view().float_d20 = u2f(0x3f7851ecu);
    hero_view().float_1014 = u2f(0x3be56042u);
    hero_view().float_1018 = u2f(0x3e99999au);
}

}  // namespace rac1
