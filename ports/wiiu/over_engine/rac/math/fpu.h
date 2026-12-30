#pragma once
// The console's form of the engine's rac/math/fpu.h (vu.h, beside it, says why and how): the same functions, a result with exponent 255 found
// by the FPU and worked out again by the engine's own, fpu_rules.
#include <rac/math/vu.h>
#include <rac/ps2/ps2_fpu.h>

#include <cfloat>
#include <cmath>
#include <cstdint>

#define fpu fpu_rules
#include_next <rac/math/fpu.h>
#undef fpu

namespace RAC_PS2_NS::math::fpu {

using fpu_rules::bits;
using fpu_rules::clamp;
using fpu_rules::flt;
using fpu_rules::from_int;
using fpu_rules::in;
using fpu_rules::max;
using fpu_rules::min;
using fpu_rules::out;

RAC_WIIU_FORM bool beyond(float f) { return vu::special(f); }
RAC_WIIU_FORM float add(float a, float b) {
    const float r = a + b;
    return beyond(r) ? fpu_rules::add(a, b) : r;
}
RAC_WIIU_FORM float sub(float a, float b) {
    const float r = a - b;
    return beyond(r) ? fpu_rules::sub(a, b) : r;
}
RAC_WIIU_FORM float mul(float a, float b) {
    const float r = a * b;
    return beyond(r) ? fpu_rules::mul(a, b) : r;
}
RAC_WIIU_FORM float madd(float acc, float a, float b) {  // (MADD.S: the product rounded first)
    const float p = a * b, r = acc + p;
    return beyond(r) ? fpu_rules::madd(acc, a, b) : r;
}
inline float div(float a, float b) {
    const float x = vu::daz(a), y = vu::daz(b);
    if (y == 0.0f || beyond(y)) return fpu_rules::div(a, b);
    const float r = vu::ppcf::div_near(x, y);
    return beyond(r) ? fpu_rules::div(a, b) : r;
}
inline float sqrt(float a) {  // of |a|
    const float x = vu::daz(__builtin_fabsf(a));
    if (x == 0.0f || beyond(x)) return fpu_rules::sqrt(a);
    return vu::ppcf::sqrt_pos<true>(x);
}
RAC_WIIU_FORM float neg(float a) { return -a; }
RAC_WIIU_FORM float abs(float a) { return __builtin_fabsf(a); }
RAC_WIIU_FORM int32_t to_int(float f) { return vu::ftoi0(f); }  // CVT.W.S: toward zero, saturated

}  // namespace RAC_PS2_NS::math::fpu
