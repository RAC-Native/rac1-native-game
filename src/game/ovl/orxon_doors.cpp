// Orxon's own moby classes (level 10): the doors and their floor switches. Class 353, a gate that sinks into the floor
// once its one-shot flag is set; class 1015, a door that closes (sinks) when told and opens (rises) again while anything
// stands under it, or when told; class 1031, the floor switch of Clank's part that opens its door (pvar +0) while a moby
// or the hero presses it; classes 1421 (a flap) and 1424 (a sliding door) that open for good once the hero stands in
// their box with the item 0x13dd4c. Headers orxon_mobys.h / orxon_classes.h, registered in orxon_mobys.cpp; level 10's
// own addresses (`orig: L10:`).
#include <game/hero/hero.h>
#include <game/collision/collision.h>
#include <game/math/vecmath.h>
#include <game/ovl/orxon_classes.h>
#include <game/ovl/orxon_common.h>
#include <game/ovl/orxon_mobys.h>
#include <game/ovl/shared_little.h>
#include <game/port_stubs.h>
#include <game/camera/cameras.h>

namespace rac1 {

using namespace orxon;

// Class 353: state 0 notes its position (pvar +0) and goes to 1 when its flag is set; 1 sinks by the frame time down to
// 3.75 below it, then notes the sinking in the level's tables (the byte of its index: its +0xb0 plus 2) and holds (2):
// on level 10 also the game's byte 0x13d3d8. State 2 keeps it 3.75 below its place.
// orig: L10:0x002befe8
void orx_class353_update_l10(uint32_t m) {
    const uint32_t pv = lwu(m + 0x78);
    switch (lbu(m + 0x20)) {
    case 0:
        lq_sq(pv, m + 0x10);
        if (flag_set(m)) sb(m + 0x20, 1);
        break;
    case 1: {
        const float y = fpu_add(lwc1(m + 0x14), -dt());
        swc1(m + 0x14, y);
        if (!(y <= fpu_add(lwc1(pv + 4), -3.75f))) break;
        const int32_t idx = lh(m + 0xb2);
        sb(OV(0x001ba5d0) + static_cast<uint32_t>(idx) + 0x454, lbu(m + 0xb0) + 2u);
        const uint32_t uid = lbu(m + 0xb0);
        // (the second byte too unless the moby's byte of the level's row is set and not gone for good)
        if (uid == 0xff || (lbu(OV(0x0015fc88) + uid) != 0xff && gone_byte(m) == 0xff))
            sb(OV(0x001bb230) + static_cast<uint32_t>(idx) + 0x454, uid + 2u);
        sb(m + 0x20, 2);
        if (level_number() == 10) sb(0x0013d3d8, 1);
        break;
    }
    case 2:
        swc1(m + 0x14, fpu_add(lwc1(pv + 4), -3.75f));
        break;
    default:
        break;
    }
}

// Whether `p` lies inside the door's footprint: in the moby's own frame within the level's half-width (x) and
// half-depth (y).
// orig: L10:0x002d9000
bool orx_2d9000_l10(uint32_t m, const Vec4& p) {
    Mat4 to_local;
    mat3_transpose(to_local, M(m + 0xc0));
    Vec4 local;
    vec3_sub(local, p, V(m + 0x10));
    mat4_transform(local, local, to_local);
    if (!(abs_f(local.x) < lwc1(L10_ADDR(0x00161c10)))) return false;
    return abs_f(local.y) < lwc1(L10_ADDR(0x00161c0c));
}

// Class 1015: state 0 notes its place (pvar +0) and holds open (2); 1 closes: it sinks by 4 over 20 frames to its place
// (then 2), and while a moby of its group (pvar +0x10), the camera or the hero is in its footprint it opens again (3);
// 3 rises 4 above its place, then holds (4) and sets the game's byte 0x13d3d4 + its pvar +0x14 (-1: none).
// orig: L10:0x002d90a8
void orx_class1015_update_l10(uint32_t m) {
    const uint32_t pv = lwu(m + 0x78);
    if (pv == 0) {  // (the original prints the class and index of a moby without pvars)
        debug_printf_stub();
        moby_retire(m);
        return;
    }
    auto step = [] { return fpu_div(4.0f, frame_scale_f(20.0f)); };
    switch (lbu(m + 0x20)) {  // (the table at L10:0x001dd1b0)
    case 0:  // (0x002d9114)
        lq_sq(pv, m + 0x10);
        sb(m + 0x20, 2);
        break;
    case 1: {  // closing (0x002d9130)
        const float z = fpu_sub(lwc1(m + 0x18), step());
        swc1(m + 0x18, z);
        if (z <= lwc1(pv + 8)) {
            swc1(m + 0x18, lwc1(pv + 8));
            sb(m + 0x20, 2);
        }
        bool blocked = false;
        const int32_t group = lw(pv + 0x10);
        if (group != -1) {
            const uint32_t cur = ee_stack_alloc(0x10);  // (the group's walk: its current moby)
            for (int32_t more = group_first(cur, group, 0, 0); more != 0; more = group_next(cur, lwu(cur), 0, 0)) {
                if (orx_2d9000_l10(m, V(lwu(cur) + 0x10))) {
                    blocked = true;
                    break;
                }
            }
            ee_stack_free(0x10);
        }
        if (!blocked) blocked = orx_2d9000_l10(m, camera_view().position.ref()) || orx_2d9000_l10(m, hero_view().pos.ref());  // (the camera, the hero)
        if (blocked) sb(m + 0x20, 3);
        break;
    }
    case 3: {  // opening (0x002d9238)
        const float z = fpu_add(lwc1(m + 0x18), step());
        swc1(m + 0x18, z);
        const float top = fpu_add(lwc1(pv + 8), 4.0f);
        if (top <= z) {
            swc1(m + 0x18, top);
            sb(m + 0x20, 4);
            const int32_t note = lw(pv + 0x14);
            if (note != -1) sb(0x0013d388 + static_cast<uint32_t>(note) + 0x4c, 1);
        }
        break;
    }
    default:  // 2, 4: held (0x002d92a0)
        break;
    }
}

// Class 1031: a floor switch for its door (pvar +0: the door's index; -1 none: dark). Pressed while a moby other than
// class 1007 stands on it (its floor 0.1 or less away from the moby's feet), while it is gone for good, or while another
// switch holds it (pvar +0xc, set by a switch whose pvar +4 names this one); a pressed switch holds the switch of its
// pvar +4. Pressed: a closed or closing door (state 1 / 2) opens (3), lit; released: an open door (4) closes (1), dark.
// The two sounds start at most every 30 frames (pvar +0x10).
// orig: L10:0x002d92b8
void orx_class1031_update_l10(uint32_t m) {
    const uint32_t pv = lwu(m + 0x78);
    if (lw(pv) == -1) {
        moby_set_color_hi(m, 8, 8, 8);
        return;
    }
    const uint32_t door = moby_at(lw(pv));
    bool pressed = false;
    const int32_t n = mobys_in_sphere(m + 0x10, 1.0f, 0, m, 0);
    for (int32_t k = 0; k < n; ++k) {
        const uint32_t other = coll_hit_list_at(k);
        const float floor = floor_probe_v(0.5f, V(other + 0x10), 0);
        if (coll_hit_moby() != m) continue;
        if (!(abs_f(fpu_sub(floor, lwc1(coll_hit_list_at(k) + 0x18))) < u2f(0x3dcccccdu))) continue;
        if (lh(coll_hit_list_at(k) + 0xa6) != 0x3ef) pressed = true;
    }
    tick32(pv + 0x10);
    if (gone_byte(m) == 0xff) pressed = true;
    bool open = pressed;
    if (pressed) {
        const int32_t other = lw(pv + 4);
        if (other != -1) sw(lwu(moby_at(other) + 0x78) + 0xc, 1);
        else sw(pv + 0xc, 0);
    } else if (lw(pv + 0xc) != 0) {
        sw(pv + 0xc, 0);
        open = true;
    }
    if (open) {
        if (lbu(door + 0x20) - 1u < 2u) {
            sb(door + 0x20, 3);
            if (lw(pv + 0x10) == 0) {
                moby_sound_start(0, 0, door);
                moby_sound_start(0, 0, m);
                sw(pv + 0x10, static_cast<uint32_t>(frame_scale_i(0x1e)));
            }
        }
        moby_set_color_hi(m, 0x7f, 0x7f, 0x7f);
        return;
    }
    if (lbu(door + 0x20) == 4) {
        sb(door + 0x20, 1);
        if (lw(pv + 0x10) == 0) {
            moby_sound_start(1, 0, door);
            moby_sound_start(0, 0, m);
            sw(pv + 0x10, static_cast<uint32_t>(frame_scale_i(0x1e)));
        }
    }
    moby_set_color_hi(m, 8, 8, 8);
}

// Class 1421: a flap (its tilt +0x44). 0 notes its tilt (pvars +4; 1), or, its one-shot flag set or the hero not Ratchet,
// opens it at once (80 degrees down, 3). 1: the hero in box pvars +0xc (or the item 0x13dd4c had) with pvars +0 and
// +0x10 set: its flag set (the level's bits), the camera entry pvars +0x10 marked while he is in the box, and it opens
// over 90 frames (2, its countdown pvars +8; then 3); the flag set or Clank: open at once. 3: closed again (0) when the
// flag is clear and the hero is Ratchet.
// orig: L10:0x002e9648
void orx_class1421_update_l10(uint32_t m) {
    const uint32_t pv = lwu(m + 0x78);
    const float open = u2f(0xbfb2b8c2u);  // (-80 degrees)
    auto open_now = [&] {
        swc1(m + 0x44, angle_add(lwc1(m + 0x44), open));
        sb(m + 0x20, 3);
    };
    switch (lbu(m + 0x20)) {
    case 0:
        sb(m + 0x30, 0xff);
        if (hero_view().form != 0 || flag_set(m)) {
            open_now();
            break;
        }
        swc1(pv + 4, lwc1(m + 0x44));
        sb(m + 0x20, 1);
        break;
    case 1: {
        if (hero_view().form != 0 || flag_set(m)) {
            open_now();
            break;
        }
        if (point_in_box(hero_view().pos.ee_addr(), lw(pv + 0xc)) == 0 && lbu(0x0013dd4c) == 0) break;
        if (lw(pv) <= 0 || lw(pv + 0x10) <= 0) break;
        flag_mark(m);
        if (point_in_box(hero_view().pos.ee_addr(), lw(pv + 0xc)) != 0) cam_entry_mark(lw(pv + 0x10));
        sw(pv + 8, static_cast<uint32_t>(float_to_int(frame_scale_f(90.0f))));
        sb(m + 0x20, 2);
        break;
    }
    case 2: {  // opening
        const float step = fpu_div(open, frame_scale_f(90.0f));
        swc1(m + 0x44, angle_add(lwc1(m + 0x44), step));
        if (tick32(pv + 8) != 0) sb(m + 0x20, 3);
        break;
    }
    case 3:
        if (hero_view().form != 0 || flag_set(m)) break;
        swc1(m + 0x44, angle_add(lwc1(m + 0x44), u2f(0x3fb2b8c2u)));
        sb(m + 0x20, 0);
        break;
    default:
        break;
    }
}

// Class 1424: a door that slides 1.5 back along its heading. 0 notes its place (pvars +0; 1, the moby pvars +0x1c made
// solid, flag 2), or, its one-shot flag set or the hero not Ratchet, opens at once (3). 1: the item 0x13dd4c had: the moby
// +0x1c freed, its flag set, the camera entry pvars +0x10 marked, and it slides open over 90 frames (2, its countdown pvars
// +0x14; then 3); the flag set or Clank: open at once (the moby freed). 3: closed again (0) when the flag is clear and the
// hero is Ratchet.
// orig: L10:0x002e9990
void orx_class1424_update_l10(uint32_t m) {
    const uint32_t pv = lwu(m + 0x78);
    const float half_turn = u2f(0x40490fdbu);
    auto blocker = [&](bool solid) {
        const int32_t i = lw(pv + 0x1c);
        if (i <= 0) return;
        const uint32_t o = moby_at(i);
        sh(o + 0x34, solid ? (lhu(o + 0x34) | 2u) : (lhu(o + 0x34) & 0xfffdu));
    };
    const uint32_t frame = ee_stack_alloc(0x20);
    switch (lbu(m + 0x20)) {
    case 0:
        sb(m + 0x30, 0xff);
        lq_sq(pv, m + 0x10);
        if (hero_view().form != 0 || flag_set(m)) {  // open at once: 1.5 back along its heading
            swc1(frame, fpu_mul(cos_vu(angle_add(lwc1(m + 0x48), half_turn)), 1.5f));
            swc1(frame + 4, fpu_mul(sin_vu(angle_add(lwc1(m + 0x48), half_turn)), 1.5f));
            sw(frame + 8, 0);
            vec3_add(V(frame + 0x10), V(pv), V(frame));
            sb(m + 0x20, 3);
            lq_sq(m + 0x10, frame + 0x10);
            break;
        }
        blocker(true);
        sb(m + 0x20, 1);
        break;
    case 1:
        if (hero_view().form != 0 || flag_set(m)) {
            sb(m + 0x20, 3);
            lq_sq(m + 0x10, pv);
            blocker(false);
            break;
        }
        if (lbu(0x0013dd4c) == 0) break;
        blocker(false);
        flag_mark(m);
        if (lw(pv + 0x10) > 0) cam_entry_mark(lw(pv + 0x10));
        sw(pv + 0x14, static_cast<uint32_t>(float_to_int(frame_scale_f(90.0f))));
        sb(m + 0x20, 2);
        break;
    case 2: {  // sliding open: the part of 90 frames gone by
        const float c = cos_vu(angle_add(lwc1(m + 0x48), half_turn));
        const float t = int_to_float(float_to_int(frame_scale_f(90.0f)) - lw(pv + 0x14));
        swc1(frame, fpu_div(fpu_mul(fpu_mul(c, 1.5f), t), frame_scale_f(90.0f)));
        const float s = sin_vu(angle_add(lwc1(m + 0x48), half_turn));
        const float t2 = int_to_float(float_to_int(frame_scale_f(90.0f)) - lw(pv + 0x14));
        const float y = fpu_div(fpu_mul(fpu_mul(s, 1.5f), t2), frame_scale_f(90.0f));
        sw(frame + 8, 0);
        swc1(frame + 4, y);
        vec3_add(V(frame + 0x10), V(pv), V(frame));
        lq_sq(m + 0x10, frame + 0x10);
        if (tick32(pv + 0x14) != 0) sb(m + 0x20, 3);
        break;
    }
    case 3:
        if (hero_view().form != 0 || flag_set(m)) break;
        lq_sq(m + 0x10, pv);
        sb(m + 0x20, 0);
        break;
    default:
        break;
    }
    ee_stack_free(0x20);
}

}  // namespace rac1
