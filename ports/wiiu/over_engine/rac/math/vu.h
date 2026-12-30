#pragma once
// The console's form of the engine's rac/math/vu.h, found before it (ports/wiiu/game/CMakeLists.txt): the same functions, by the FPU alone.
// The engine's reads each number's word to clamp it, and on this processor a float reaches an integer register through memory only: the
// clamps cost several times the sum they were for. On a thread in the EE's float mode a sum or a product of two floats is the VU's already
// but for two kinds of operand (game/math/ppc_float.h): a denormal one, read as zero by a multiply by one, and one with exponent 255, which
// leaves its exponent in the result; then the engine's own function, kept here as vu_rules, works it out again. So the results are the
// engine's, bit for bit: ports/wiiu/mathtest compares them on the console.
#include <rac/ps2/ee_memory.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

#define vu vu_rules
#include_next <rac/math/vu.h>
#undef vu

#include "../../../../../src/game/math/ppc_float.h"

#define RAC_WIIU_FORM [[gnu::always_inline]] inline

namespace RAC_PS2_NS::math::vu {

namespace ppcf = ::rac1::ppcf;
using ppcf::daz;
using ppcf::special;
using ppcf::special3;
using vu_rules::bits;
using vu_rules::flt;
using vu_rules::max_bits;
using vu_rules::min_bits;
using vu_rules::neg;
using vu_rules::positive;

RAC_WIIU_FORM float clamp(float f) {
    const float r = daz(f);
    return special(r) ? vu_rules::clamp(f) : r;
}
RAC_WIIU_FORM float qadd(float a, float b) {
    const float r = daz(a) + daz(b);
    return special(r) ? vu_rules::qadd(a, b) : r;
}
RAC_WIIU_FORM float qsub(float a, float b) {
    const float r = daz(a) - daz(b);
    return special(r) ? vu_rules::qsub(a, b) : r;
}
RAC_WIIU_FORM float qmul(float a, float b) {
    const float r = daz(a) * daz(b);
    return special(r) ? vu_rules::qmul(a, b) : r;
}
RAC_WIIU_FORM float qmadd(float acc, float a, float b) {
    const float p = daz(a) * daz(b), r = daz(acc) + p;
    return special(r) ? vu_rules::qmadd(acc, a, b) : r;
}
RAC_WIIU_FORM float qmsub(float acc, float a, float b) {
    const float p = daz(a) * daz(b), r = daz(acc) - p;
    return special(r) ? vu_rules::qmsub(acc, a, b) : r;
}
// operands known to be clamped: the FPU's own operation
RAC_WIIU_FORM float cadd(float a, float b) { return a + b; }
RAC_WIIU_FORM float csub(float a, float b) { return a - b; }
RAC_WIIU_FORM float cmul(float a, float b) { return a * b; }
RAC_WIIU_FORM float cmadd(float acc, float a, float b) {
    const float p = a * b;
    return acc + p;
}
RAC_WIIU_FORM float cmsub(float acc, float a, float b) {
    const float p = a * b;
    return acc - p;
}

inline float qdiv(float s, float t) {
    const float a = daz(s), b = daz(t);
    if (b == 0.0f || special(b)) return vu_rules::qdiv(s, t);
    const float r = a / b;
    return special(r) ? vu_rules::qdiv(s, t) : r;
}
inline float qrsqrt(float s, float t) {
    const float a = daz(s), b = daz(__builtin_fabsf(t));
    if (b == 0.0f || special(b)) return vu_rules::qrsqrt(s, t);
    const float r = a / ppcf::sqrt_pos<false>(b);
    return special(r) ? vu_rules::qrsqrt(s, t) : r;
}
inline float qsqrt(float x) {
    const float b = daz(__builtin_fabsf(x));
    if (b == 0.0f || special(b)) return vu_rules::qsqrt(x);
    return ppcf::sqrt_pos<false>(b);
}
// (the FPU's conversion saturates by the sign as FTOI0 does, but for a NaN)
RAC_WIIU_FORM int32_t ftoi0(float f) {
    if (__builtin_expect(__builtin_isunordered(f, f), 0)) return vu_rules::ftoi0(f);
    double w;
    int32_t v;
    __asm__("fctiwz %0,%1" : "=f"(w) : "f"(f));
    __asm__("stfiwx %1,0,%2" : "=m"(v) : "f"(w), "r"(&v));
    return v;
}
// (two different numbers are in the order of their words; equal ones have one word, but for the two zeros)
RAC_WIIU_FORM float vmax(float a, float b) {
    if (a > b) return a;
    if (a < b) return b;
    return vu_rules::vmax(a, b);
}
RAC_WIIU_FORM float vmin(float a, float b) {
    if (a < b) return a;
    if (a > b) return b;
    return vu_rules::vmin(a, b);
}
RAC_WIIU_FORM float clamp01(float t) { return vmin(vmax(t, 0.0f), 1.0f); }

struct L3 {
    float x, y, z;
};
inline constexpr L3 kZero{0.0f, 0.0f, 0.0f};
RAC_WIIU_FORM L3 add3(const L3& a, const L3& b) {
    const L3 r{daz(a.x) + daz(b.x), daz(a.y) + daz(b.y), daz(a.z) + daz(b.z)};
    if (!special3(r.x, r.y, r.z)) return r;
    return L3{vu_rules::qadd(a.x, b.x), vu_rules::qadd(a.y, b.y), vu_rules::qadd(a.z, b.z)};
}
RAC_WIIU_FORM L3 sub3(const L3& a, const L3& b) {
    const L3 r{daz(a.x) - daz(b.x), daz(a.y) - daz(b.y), daz(a.z) - daz(b.z)};
    if (!special3(r.x, r.y, r.z)) return r;
    return L3{vu_rules::qsub(a.x, b.x), vu_rules::qsub(a.y, b.y), vu_rules::qsub(a.z, b.z)};
}
RAC_WIIU_FORM L3 mul3(const L3& a, const L3& b) {
    const L3 r{daz(a.x) * daz(b.x), daz(a.y) * daz(b.y), daz(a.z) * daz(b.z)};
    if (!special3(r.x, r.y, r.z)) return r;
    return L3{vu_rules::qmul(a.x, b.x), vu_rules::qmul(a.y, b.y), vu_rules::qmul(a.z, b.z)};
}
RAC_WIIU_FORM L3 muls(const L3& a, float s) {
    const float k = daz(s);
    const L3 r{daz(a.x) * k, daz(a.y) * k, daz(a.z) * k};
    if (!special3(r.x, r.y, r.z)) return r;
    return L3{vu_rules::qmul(a.x, s), vu_rules::qmul(a.y, s), vu_rules::qmul(a.z, s)};
}
RAC_WIIU_FORM L3 madds(const L3& acc, const L3& a, float s) {
    const float k = daz(s), x = daz(a.x) * k, y = daz(a.y) * k, z = daz(a.z) * k;
    const L3 r{daz(acc.x) + x, daz(acc.y) + y, daz(acc.z) + z};
    if (!special3(r.x, r.y, r.z)) return r;
    return L3{vu_rules::qmadd(acc.x, a.x, s), vu_rules::qmadd(acc.y, a.y, s), vu_rules::qmadd(acc.z, a.z, s)};
}
// the outer product as the code makes it: vopmula ACC, a, b ; vopmsub d, b, a
RAC_WIIU_FORM L3 opm(const L3& a, const L3& b) {
    const float ax = daz(a.x), ay = daz(a.y), az = daz(a.z), bx = daz(b.x), by = daz(b.y), bz = daz(b.z);
    const float x0 = ay * bz, x1 = by * az, y0 = az * bx, y1 = bz * ax, z0 = ax * by, z1 = bx * ay;
    const L3 r{x0 - x1, y0 - y1, z0 - z1};
    if (!special3(r.x, r.y, r.z)) return r;
    return L3{vu_rules::qmsub(vu_rules::qmul(a.y, b.z), b.y, a.z), vu_rules::qmsub(vu_rules::qmul(a.z, b.x), b.z, a.x),
              vu_rules::qmsub(vu_rules::qmul(a.x, b.y), b.x, a.y)};
}
RAC_WIIU_FORM float hsum(const L3& v) {  // vadday.x + vmaddz.x
    const float s = daz(v.x) + daz(v.y), r = s + daz(v.z);
    return special(r) ? vu_rules::qmadd(vu_rules::qadd(v.x, v.y), 1.0f, v.z) : r;
}
RAC_WIIU_FORM float hsum_y(const L3& v) { return hsum(v); }  // vaddax.y + vmaddz.y: the first sum's operands the other way round
RAC_WIIU_FORM L3 cadd3(const L3& a, const L3& b) { return L3{cadd(a.x, b.x), cadd(a.y, b.y), cadd(a.z, b.z)}; }
RAC_WIIU_FORM L3 csub3(const L3& a, const L3& b) { return L3{csub(a.x, b.x), csub(a.y, b.y), csub(a.z, b.z)}; }
RAC_WIIU_FORM L3 cmul3(const L3& a, const L3& b) { return L3{cmul(a.x, b.x), cmul(a.y, b.y), cmul(a.z, b.z)}; }
RAC_WIIU_FORM L3 cmuls(const L3& a, float s) { return L3{cmul(a.x, s), cmul(a.y, s), cmul(a.z, s)}; }
RAC_WIIU_FORM L3 cmadds(const L3& acc, const L3& a, float s) { return L3{cmadd(acc.x, a.x, s), cmadd(acc.y, a.y, s), cmadd(acc.z, a.z, s)}; }
RAC_WIIU_FORM L3 copm(const L3& a, const L3& b) {
    return L3{cmsub(cmul(a.y, b.z), b.y, a.z), cmsub(cmul(a.z, b.x), b.z, a.x), cmsub(cmul(a.x, b.y), b.x, a.y)};
}
RAC_WIIU_FORM float chsum(const L3& v) { return cadd(cadd(v.x, v.y), v.z); }

}  // namespace RAC_PS2_NS::math::vu
