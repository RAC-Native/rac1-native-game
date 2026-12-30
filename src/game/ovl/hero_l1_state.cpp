// Novalis's (level 1) variants of the hero's mode / state helpers. Addresses are
// Novalis's; the code is Veldin's minus the features Novalis's build does not have.
#include <game/hero/hero.h>
#include <game/ovl/hero_l1.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

namespace rac1 {

namespace {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
constexpr PlayerHero P{};
#else
constexpr uint32_t P = g::PLAYER;
#endif
}  // namespace

// Enter the special movement mode `mode` (Veldin's 0x210a08), without the mode 2 setup (+0x1630 = 200):
// the held moby released, the slots updated, the hero moby's children retired and its effects reset,
// `moby` becomes the hero moby (+0x2080) and the ridden one (+0xa84, flags 6), +0x22cc the entry state;
// mode 1 swaps the counter +0x22a8 with +0x22ac (saving it to +0x22b0).
// orig: L1:0x00231348 L2:0x0021fd38
void hero_mode_enter_l1(uint32_t mode, uint32_t state, uint32_t moby) {
    hero_hold_release();
    hero_view().byte_20a6 = 1;
    hero_slots_update(hero_view().matrix.ee_addr());
    hero_view().moby = hero_view().rider_moby;
    retire_children(P + 0x1670);
    sw(hero_view().moby + 0x98, 0xffffffffu);
    sub_00232fe8();
    sub_00206c08();
    sub_00205538();
    hero_view().moby = moby;
    hero_view().form = mode;
    hero_view().ridden_moby = moby;
    hero_gait_update();
    hero_view().float_224 = hero_view().float_22c;
    hero_view().float_220 = hero_view().float_228;
    const uint32_t hm = hero_view().moby;
    sh(hm + 0x34, lhu(hm + 0x34) | 6u);
    hero_view().anim_rate = 1.0f;
    hero_view().anim_speed = 1.0f;
    sub_00232628();
    moby_update_light(hero_view().moby);
    sub_00207a58();
    hero_view().entry_state = state;
    if (mode == 1) {
        hero_view().half_22b0 = hero_view().field_at<uint16_t>(offsetof(Hero, health));
        hero_view().health = hero_view().word_22ac;
    }
    hero_set_state(state, 1);
}

// Leave the special movement mode (Veldin's 0x210b30), without the mode 1 / mode 2 cleanups: effects
// reset, the mode cleared, the ridden moby +0xa84 loses flags 1/2, the extra moby +0xa8c is retired,
// the hero moby +0xa88 is restored at the hero's position (+0xa94 = 1) and the hero re-enters state 0
// (not on levels 2 / 6 in state 0x64).
// orig: L1:0x00231450 L2:0x0021fe40
void hero_mode_exit_l1() {
    sub_00205538();
    hero_view().form = 0;
    const uint32_t ride = hero_view().ridden_moby;
    if (ride != 0) sh(ride + 0x34, lhu(ride + 0x34) & 0xfff9u);
    hero_view().ridden_moby = 0;
    if (hero_view().extra_moby != 0) {
        moby_retire(hero_view().extra_moby);
        hero_view().extra_moby = 0;
    }
    sub_00206c08();
    const uint32_t hm = hero_view().rider_moby;
    hero_view().moby = hm;
    V(hm + 0x10) = hero_view().pos.ref();
    sw(hm + 0x98, 0);
    hero_view().anim_rate = 1.0f;
    sub_00232628();
    if (hero_view().state == 0x64) {
        const int32_t lvl = lw(OV(0x0015f5c4));
        if (lvl == 2 || lvl == 6) return;
    }
    hero_set_state(0, 1);
}

}  // namespace rac1
