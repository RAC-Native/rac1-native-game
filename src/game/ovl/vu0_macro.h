// VU0 macro-mode operations as the hand-written overlay routines use them (COP2 from the EE),
// computed with the VU float rules (operands and results: denormals signed zero, Inf / NaN the
// signed largest float), on a register held as four lanes.
#ifndef RAC1_GAME_OVL_VU0_MACRO_H
#define RAC1_GAME_OVL_VU0_MACRO_H

#include <game/ovl/ovl_common.h>
#include <runtime/vu/vu0.h>

#include <climits>
#include <cmath>
#include <cstdint>
#if defined(__WIIU__)

namespace rac1 {
RAC1_EE_WORDS_ONLY(VUVector);  // (four 32-bit lanes: laid out as EE memory)
}  // namespace rac1
#endif

namespace rac1::vu0m {

// orig: (helper) a VF register's four lanes (the hardware register's type)
using Vf = VUVector;
// orig: (helper) LQC2 / SQC2
RAC1_HOT_INLINE Vf lqc2(uint32_t a) {
#if !defined(RAC_PS2_EE_DIRECT)  // (the direct form: no page to look at, each float straight into its register)
    if (__builtin_expect((a & 0xfffu) <= 0xff0u, 1)) return ee_read<Vf>(a);
#endif
    Vf r;
    for (int i = 0; i < 4; ++i) r.v[i] = lwc1(a + 4 * static_cast<uint32_t>(i));
    return r;
}
// orig: (helper) SQC2
RAC1_HOT_INLINE void sqc2(uint32_t a, const Vf& r) {
#if !defined(RAC_PS2_EE_DIRECT)
    if (__builtin_expect((a & 0xfffu) <= 0xff0u, 1)) {
        ee_write<Vf>(a, r);
        return;
    }
#endif
    for (int i = 0; i < 4; ++i) swc1(a + 4 * static_cast<uint32_t>(i), r.v[i]);
}
// orig: (helper) the lane ops by the VU rules, rule by rule: the operands clamped (vuc), the op, the result clamped. Out of line:
// the lane ops below reach them only for an operand with exponent 255, or with the raw forms off (RAC1_PERF_VU0_RAW=0, =2:
// compared; runtime/ee/ps2_fpu.h)
[[gnu::noinline]] inline float mul_rules(float a, float b) {
    const float r = vuc(vuc(a) * vuc(b));
    if (__builtin_expect(ps2fpu::g_vu0_raw == 2, 0)) raw_check(ps2fpu::g_vu0_raw_check, 2, a * b, r, a, b);
    return r;
}
[[gnu::noinline]] inline float add_rules(float a, float b) {
    const float r = vuc(vuc(a) + vuc(b));
    if (__builtin_expect(ps2fpu::g_vu0_raw == 2, 0)) raw_check(ps2fpu::g_vu0_raw_check, 0, a + b, r, a, b);
    return r;
}
[[gnu::noinline]] inline float sub_rules(float a, float b) {
    const float r = vuc(vuc(a) - vuc(b));
    if (__builtin_expect(ps2fpu::g_vu0_raw == 2, 0)) raw_check(ps2fpu::g_vu0_raw_check, 1, a - b, r, a, b);
    return r;
}
[[gnu::noinline]] inline float madd_rules(float acc, float a, float b) {
    const float r = vuc(vuc(acc) + vuc(a) * vuc(b));
    if (__builtin_expect(ps2fpu::g_vu0_raw == 2, 0)) raw_check(ps2fpu::g_vu0_raw_check, 3, acc + a * b, r, a, b, acc);
    return r;
}
[[gnu::noinline]] inline float msub_rules(float acc, float a, float b) {
    const float r = vuc(vuc(acc) - vuc(a) * vuc(b));
    if (__builtin_expect(ps2fpu::g_vu0_raw == 2, 0)) raw_check(ps2fpu::g_vu0_raw_check, 4, acc - a * b, r, a, b, acc);
    return r;
}
// orig: (helper) the lane ops: a op b by the VU rules. The host's own op in the thread's mode (toward zero, no denormals) gives
// just that unless an operand's exponent is 255, and then its result's is: the rules' form then
RAC1_HOT_INLINE float mul(float a, float b) {
#if RAC1_PPCF
    // (the Wii U: as ovl_common.h's fpu_mul)
    const float r = ppcf::daz(a) * ppcf::daz(b);
    if (!ppcf::special(r)) return r;
#else
    if (__builtin_expect(ps2fpu::g_vu0_raw == 1, 1)) {
        const float r = a * b;
        if (__builtin_expect(raw_ok(r), 1)) return r;
    }
#endif
    return mul_rules(a, b);
}
// orig: (helper) VADD lane
RAC1_HOT_INLINE float add(float a, float b) {
#if RAC1_PPCF
    const float r = ppcf::daz(a) + ppcf::daz(b);
    if (!ppcf::special(r)) return r;
#else
    if (__builtin_expect(ps2fpu::g_vu0_raw == 1, 1)) {
        const float r = a + b;
        if (__builtin_expect(raw_ok(r), 1)) return r;
    }
#endif
    return add_rules(a, b);
}
// orig: (helper) VSUB lane
RAC1_HOT_INLINE float sub(float a, float b) {
#if RAC1_PPCF
    const float r = ppcf::daz(a) - ppcf::daz(b);
    if (!ppcf::special(r)) return r;
#else
    if (__builtin_expect(ps2fpu::g_vu0_raw == 1, 1)) {
        const float r = a - b;
        if (__builtin_expect(raw_ok(r), 1)) return r;
    }
#endif
    return sub_rules(a, b);
}
// orig: (helper) VMADD lane: acc + a * b (the product rounded on its own, then the sum)
RAC1_HOT_INLINE float madd(float acc, float a, float b) {
#if RAC1_PPCF
    const float r = ppcf::daz(acc) + ppcf::daz(a) * ppcf::daz(b);
    if (!ppcf::special(r)) return r;
#else
    if (__builtin_expect(ps2fpu::g_vu0_raw == 1, 1)) {
        const float r = acc + a * b;
        if (__builtin_expect(raw_ok(r), 1)) return r;
    }
#endif
    return madd_rules(acc, a, b);
}
// orig: (helper) VMSUB lane: acc - a * b
RAC1_HOT_INLINE float msub(float acc, float a, float b) {
#if RAC1_PPCF
    const float r = ppcf::daz(acc) - ppcf::daz(a) * ppcf::daz(b);
    if (!ppcf::special(r)) return r;
#else
    if (__builtin_expect(ps2fpu::g_vu0_raw == 1, 1)) {
        const float r = acc - a * b;
        if (__builtin_expect(raw_ok(r), 1)) return r;
    }
#endif
    return msub_rules(acc, a, b);
}
// orig: (helper) VFTOIn: x 2^n truncated, saturating (the operand not clamped)
RAC1_HOT_INLINE uint32_t ftoi(float f, float scale) {
    f *= scale;
    const uint32_t u = f2u(f);
    if ((u & 0x7f800000u) >= 0x4f000000u) return (u & 0x80000000u) != 0 ? 0x80000000u : 0x7fffffffu;
    return static_cast<uint32_t>(static_cast<int32_t>(f));
}
// orig: (helper) a lane holding an integer (VFTOI results) as its bits
RAC1_HOT_INLINE float bits(uint32_t u) { return u2f(u); }
// orig: (helper) VCLIPW.xyz: the six outside bits of p against |w| shifted into the clip flags
RAC1_HOT_INLINE void clipw(uint32_t& clip, const Vf& p, float w) {
    const uint32_t wu = f2u(w);
    const int32_t lim = (wu & 0x7f800000u) != 0 ? static_cast<int32_t>(wu & 0x7fffffffu) : 0x007fffff;
    clip <<= 6;
    for (int i = 0; i < 3; ++i) {
        const uint32_t u = f2u(p.v[i]);
        if (static_cast<int32_t>(u) > lim) clip |= 1u << (2 * i);
        if (static_cast<int32_t>(u ^ 0x80000000u) > lim) clip |= 2u << (2 * i);
    }
    clip &= 0xffffff;
}
// orig: (helper) VDIV Q = s / t (by zero: the signed largest float)
RAC1_HOT_INLINE float div(float s, float t) {
    const float a = vuc(s), b = vuc(t);
    if (b == 0.0f) return u2f(((f2u(s) ^ f2u(t)) & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu);
#if RAC1_PPCF
    return a / b;  // (the operands clamped and the quotient chopped: never past the range, a denormal flushed)
#else
    return vuc(a / b);
#endif
}
// orig: (helper) a row-vector transform: r0 x + r1 y + r2 z + r3 w (VMULAx / VMADDAy / VMADDAz / VMADDw)
inline Vf transform(const Vf r[4], float x, float y, float z, float w) {
    Vf o;
#if RAC1_PPCF
    Vf p, acc;
    p.v[0] = x, p.v[1] = y, p.v[2] = z, p.v[3] = 0.0f;
    if (ppcf::transform<15>(o.v, acc.v, r[0].v, r[1].v, r[2].v, r[3].v, p.v, w)) return o;
#endif
    for (int i = 0; i < 4; ++i) o.v[i] = madd(madd(madd(mul(r[0].v[i], x), r[1].v[i], y), r[2].v[i], z), r[3].v[i], w);
    return o;
}

// orig: (host) the VU0 registers -- the hardware's (runtime/vu/vu0.h), shared with its micro
// programs: a routine reading a lane it did not write sees the last writer's value
using Regs = VUState;
RAC1_HOT_INLINE Regs& regs() { return vu0::global().st; }

}  // namespace rac1::vu0m

#endif
