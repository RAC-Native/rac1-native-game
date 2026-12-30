// Aridia's (level 2) own variants of the small hero-controller functions: the same
// source as Veldin's, built with other features, so the code differs. Addresses are Aridia's.
// Veldin-equivalent globals go through OV (the level's own address); the player block is in the
// base ELF (the same on every overlay).
#include <game/hero/hero.h>
#include <game/hero/hero_state.h>
#include <game/enhance/fixes102.h>
#include <game/ovl/hero_l2.h>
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

// the hero's feet within 1 of the height h (0.25 above them) and below it, coming down
// orig: (helper) the hazard tests of hero_surface_update (L2 blocks 0x21b864 / 0x21b8fc / 0x21b9cc)
bool sinking_into(float h) {
    if (!(abs_f(h - (hero_view().pos.z + 0.25f)) < 1.0f)) return false;
    return 0.0f < h - hero_view().pos.z;
}
}  // namespace

// The surface under the hero (Veldin's 0x20b960), Aridia's build: the flags (+0x12e0 consumed and reset
// to -1; +0x12ed kept) of kind 2 (deep water: +0x12e7; the 0xad moby +0x10e0 sets +0x308), 3 (lava:
// +0x12e6), 0xb (+0x12eb), 0xd (+0x12ec), 8 / 0xc (+0x12ea), 9 (+0x12ee), and on level 0xd a type-0xb wall
// at the gait centre sinks the hero (0x7b). Not in this build: the wading kinds 0xe / 0 (+0x12e4, the
// depth +0x22a4), the slippery kind 4 (+0x12e3, state 0x31), 7 (+0x12e2) and the deadly water 1
// (+0x12e5, states 0x7d / 0x3c / 0x7c). Then the states the flags force: 0x7f for +0x12ec once sunk in
// and coming down, the lava's 0x68 / 0x7b and the quicksand's 0x7b.
// orig: L2:0x0021b698
void hero_surface_update_l2() {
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
    if (kind == 3) hero_view().lava = 1;
    if (lw(0x0015ed84) == 0xd && hero_view().state != 0x7b) {
        const float r = hero_view().radius + u2f(0x3cf5c28fu);
        if (sphere_collide_v(hero_view().centre.ref(), r, 2, 0) != 0 && sub_001f35d8() == 0xb) {
            hero_set_state(0x7b, 1);
            return;
        }
    }
    if (kind == 0xb) hero_view().quicksand = 1;
    if (kind == 2) hero_view().byte_12e7 = 1;
    if (kind == 0xd) hero_view().byte_12ec = 1;
    if (kind == 8) hero_view().byte_12ea = 1;
    if (kind == 9) hero_view().byte_12ee = 1;
    if (kind == 0xc) hero_view().byte_12ea = 1;
    if (hero_view().byte_12ec != 0 && hero_view().state != 0x7f && sinking_into(hero_view().water_z) && hero_view().vel.z < 0.0f) {
        hero_mode3_exit();
        hero_set_state(0x7f, 1);
        return;
    }
    if (hero_view().lava != 0 && hero_view().state != 0x68 && hero_view().state != 0x7b && sinking_into(hero_view().float_2f4)) {  // lava
        const bool falling = hero_view().state != 0x69 || hero_view().half_41e != 0;
        if (falling && hero_view().vel.z < 0.0f) {
            hero_mode3_exit();
            hero_set_state(hero_view().health != 0 ? 0x68u : 0x7bu, 1);
            return;
        }
    }
    if (hero_view().quicksand == 0 || hero_view().state == 0x7b) return;  // quicksand
    if (!sinking_into(hero_view().float_2f4) || !(hero_view().vel.z < 0.0f)) return;
    if (gameplay102_quicksand_lost()) return;  // (1.02 Gameplay, fix 9: the 1.02 build's Aridia, 0x21c048)
    hero_mode3_exit();
    hero_set_state(0x7b, 1);
}

}  // namespace rac1
