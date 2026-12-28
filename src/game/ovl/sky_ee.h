// The sky's EE side: the level's sky variant (0x23d968, picked by the level number through the table at 0x1e8580) and the 35 routines it
// calls, ported by hand at Veldin's addresses (sky.cpp, sky_fast.cpp).
#ifndef RAC1_GAME_OVL_SKY_EE_H
#define RAC1_GAME_OVL_SKY_EE_H

#include <cstdint>

#include <game/ovl/novalis_mobys2.h>

namespace rac1 {

uint32_t ovl_24d678_tr(uint32_t a0, uint32_t a1, uint32_t a2);  // 0x0024d678
void ovl_24d698_tr();  // 0x0024d698
uint32_t ovl_28c14c_tr(uint32_t a0, uint32_t a1, uint32_t a2);  // 0x0028c14c
uint32_t ovl_28c3c0_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);  // 0x0028c3c0
uint32_t ovl_28b8a0_tr(uint32_t a0);  // 0x0028b8a0
uint32_t ovl_28c298_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);  // 0x0028c298
uint32_t ovl_28bae0_tr(uint32_t a0);  // 0x0028bae0
uint32_t ovl_28b848_tr(uint32_t a0);  // 0x0028b848
TrRet ovl_2892d0_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x002892d0
void ovl_288ec0_tr(uint32_t a0, uint32_t a1);  // 0x00288ec0
void ovl_289108_tr();  // 0x00289108
uint32_t ovl_28bd58_tr();  // 0x0028bd58
TrRet ovl_289330_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x00289330
TrRet ovl_289420_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x00289420
TrRet ovl_2895a0_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x002895a0
TrRet ovl_2899a8_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x002899a8
TrRet ovl_289a90_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x00289a90
TrRet ovl_289bd8_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x00289bd8
TrRet ovl_289cb8_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x00289cb8
TrRet ovl_28a208_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028a208
TrRet ovl_28a2f0_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028a2f0
TrRet ovl_28a3a8_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028a3a8
TrRet ovl_28a480_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028a480
TrRet ovl_28a620_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028a620
TrRet ovl_28a7a0_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028a7a0
TrRet ovl_28a920_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028a920
TrRet ovl_28a998_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028a998
TrRet ovl_28aa98_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028aa98
TrRet ovl_28ab08_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028ab08
TrRet ovl_28ac88_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028ac88
TrRet ovl_28b080_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028b080
TrRet ovl_28b1a0_tr(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t t0, uint32_t t1, uint32_t t2, uint32_t t3, float f12, float f13, float f14, float f15);  // 0x0028b1a0
void ovl_28b680_tr();  // 0x0028b680
uint32_t ovl_28b710_tr();  // 0x0028b710
void sky_render_tr(uint32_t a0);  // 0x0023d968

#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// orig: (host) the observer of the sky's passes (the engine draws the sky from the level's asset, src/native/sky_reader.h). All calls are
// optional; the game code does not depend on them
struct SkyObserver {
    void (*begin)() = nullptr;               // a pass starts (0x28b680)
    void (*shell)(uint32_t index) = nullptr;  // a shell drawn (0x28b848), turned by the matrix at 0x1bd7e0
    void (*sprites)() = nullptr;             // the sprites of the sky's list drawn (0x28bd58)
};
extern SkyObserver g_sky_observer;

#endif
}  // namespace rac1

#endif
