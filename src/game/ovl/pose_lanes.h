#pragma once
// The original blends rotations in pairs. A final unpaired joint also writes
// the following scratchpad slot. Batch 470 exercises the same lane operations.
#include <game/ovl/ovl_common.h>
#include <game/ovl/vu0_regs.h>

namespace rac1::pose_detail {
constexpr uint32_t SPR = 0x70000000u;
using namespace vu0m;

// orig: (helper) a 32-bit op's result as the 64-bit register holds it
inline uint64_t sx(uint32_t v) { return static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(v))); }
// orig: (helper) BLTZ / BGEZ on a 64-bit register
inline bool neg(uint64_t v) { return static_cast<int64_t>(v) < 0; }
// orig: (helper) QMTC2 of four words
inline void set_words(Vf& d, const uint32_t w[4]) {
    for (int i = 0; i < 4; ++i) d.v[i] = u2f(w[i]);
}
// orig: (helper) PEXTLH with zero then PSRLW 13: the four halfwords << 3, unsigned
inline void unpack_u3(Vf& d, uint64_t x) {
    uint32_t w[4];
    for (int i = 0; i < 4; ++i) w[i] = (static_cast<uint32_t>((x >> (16 * i)) & 0xffff) << 16) >> 13;
    set_words(d, w);
}
// orig: (helper) PEXTLH / PEXTUH with zero then PSRAW 16: the four halfwords sign-extended
inline void unpack_s16(Vf& d, uint64_t x) {
    uint32_t w[4];
    for (int i = 0; i < 4; ++i) w[i] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>((x >> (16 * i)) & 0xffff)));
    set_words(d, w);
}
// orig: (helper) VITOFn on the masked lanes
inline void itof_lanes(Vf& d, const Vf& s, int m, float scale) {
    lanes(d, m, [&](int i) { return itof(s.v[i], scale); });
}
// orig: (helper) VMR32.xyzw
inline void mr32(Vf& d, const Vf& s) {
    const Vf t = s;
    d.v[0] = t.v[1];
    d.v[1] = t.v[2];
    d.v[2] = t.v[3];
    d.v[3] = t.v[0];
}
// orig: (helper) the quaternion dot product into y (VADDAx.y / VMADDAz.y / VMADDw.y with vf4 = 1)
inline void dot_y(LocalFlags& fl, Vf& d) {
    Vf* const v = vf();
    addabc(fl, d, d.v[0], Y);
    maddabc(fl, v[4], d.v[2], Y);
    maddbc(fl, d, v[4], d.v[3], Y);
}
// orig: (helper) the four lanes summed into x (VADDAy.x / VMADDAz.x / VMADDw.x with vf4 = 1)
inline void sum_x(LocalFlags& fl, Vf& d) {
    Vf* const v = vf();
    addabc(fl, d, d.v[1], X);
    maddabc(fl, v[4], d.v[2], X);
    maddbc(fl, d, v[4], d.v[3], X);
}
// orig: (helper) the per-op form of lerp_rotations_simd
[[gnu::always_inline]] inline void lerp_rotations_ref(LocalFlags& fl, int32_t n, uint32_t at, uint32_t k2, bool plain, uint32_t dst = SPR) {
    Vf* const v = vf();
    uint32_t p = dst - 0x80;
    for (int32_t c = n; c > 0; c -= 2) {
        const uint64_t qa_lo = ld(at), qa_hi = ld(at + 8), qb_lo = ld(k2), qb_hi = ld(k2 + 8);
        unpack_s16(v[8], qa_lo);
        unpack_s16(v[9], qb_lo);
        unpack_s16(v[10], qa_hi);
        unpack_s16(v[11], qb_hi);
        itof_lanes(v[8], v[8], XYZW, 1.0f / 32768.0f);
        itof_lanes(v[9], v[9], XYZW, 1.0f / 32768.0f);
        itof_lanes(v[10], v[10], XYZW, 1.0f / 32768.0f);
        itof_lanes(v[11], v[11], XYZW, 1.0f / 32768.0f);
        p += 0x80;
        at += 0x10;
        k2 += 0x10;
        if (plain) {
            mulabc(fl, v[8], v[6].v[0], XYZW);
            maddbc(fl, v[8], v[9], v[7].v[0], XYZW);
            mulabc(fl, v[10], v[6].v[0], XYZW);
            maddbc(fl, v[10], v[11], v[7].v[0], XYZW);
        } else {
            mul(fl, v[12], v[8], v[9], XYZW);
            mul(fl, v[13], v[10], v[11], XYZW);
            mulbc(fl, v[14], v[9], v[5].v[0], XYZW);
            mulbc(fl, v[15], v[11], v[5].v[0], XYZW);
            mulabc(fl, v[8], v[6].v[0], XYZW);
            maddbc(fl, v[8], v[9], v[7].v[0], XYZW);
            maddbc(fl, v[9], v[14], v[7].v[0], XYZW);
            dot_y(fl, v[12]);
            dot_y(fl, v[13]);
            mulabc(fl, v[10], v[6].v[0], XYZW);
            const uint64_t da = qlo(v[12]);
            maddbc(fl, v[10], v[11], v[7].v[0], XYZW);
            maddbc(fl, v[11], v[15], v[7].v[0], XYZW);
            const uint64_t db = qlo(v[13]);
            if (!neg(da)) {
                mul(fl, v[9], v[8], v[8], XYZW);
            } else {
                v[8] = v[9];
                mul(fl, v[9], v[9], v[9], XYZW);
            }
            if (!neg(db)) {
                mul(fl, v[11], v[10], v[10], XYZW);
            } else {
                v[10] = v[11];
                mul(fl, v[11], v[11], v[11], XYZW);
            }
            sum_x(fl, v[9]);
            sum_x(fl, v[11]);
            q() = vrsqrt(v[0].v[3], v[9].v[0]);
            mulbc(fl, v[8], v[8], q(), XYZW);
            q() = vrsqrt(v[0].v[3], v[11].v[0]);
            mulbc(fl, v[10], v[10], q(), XYZW);
        }
        sqc2(p, v[8]);
        sqc2(p + 0x40, v[10]);
    }
}

// orig: (helper) the per-op form of lerp_lists_simd (the VU0's registers in its state between ops)
[[gnu::always_inline]] inline void lerp_lists_ref(LocalFlags& fl, uint32_t t5, uint32_t begin = SPR) {
    Vf* const v = vf();
    for (uint32_t p = lwu(t5 - 0x10); p != 0;) {
        if (p < begin) { p = lwu(p + 0xc); continue; }
        v[8] = lqc2(p);
        v[9] = lqc2(p + 0x10);
        mulabc(fl, v[8], v[6].v[0], XYZ);
        maddbc(fl, v[10], v[9], v[7].v[0], XYZ);
        const uint32_t nx = lwu(p + 0xc);
        sqc2(p + 0x10, v[10]);
        p = nx;
    }
    for (uint32_t p = lwu(t5 - 0xc); p != 0;) {
        if (p < begin) { p = lwu(p + 0x3c); continue; }
        v[8] = lqc2(p + 0x20);
        v[9] = lqc2(p + 0x30);
        mulabc(fl, v[8], v[6].v[0], XYZ);
        maddbc(fl, v[10], v[9], v[7].v[0], XYZ);
        const uint32_t keep = lwu(p + 0x2c);
        sqc2(p + 0x20, v[10]);
        sw(p + 0x2c, keep);
        p = lwu(p + 0x3c);
    }
}

}  // namespace rac1::pose_detail
