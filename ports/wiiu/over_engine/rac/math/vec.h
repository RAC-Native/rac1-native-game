#pragma once
// The console's form of the engine's rac/math/vec.h (vu.h, beside it, says why and how): the routines a step calls most, by paired singles
// or with one test at the end of a chain. Each leaves operands with exponent 255 to the engine's own, kept as <name>_rules. The routines
// not named here are the engine's text over the console's vu.h and fpu.h.
#include <rac/math/fpu.h>
#include <rac/math/vu.h>

#include <algorithm>
#include <bit>
#include <cstdint>

#define rows3 rows3_rules
#define rows4 rows4_rules
#define vec3_add vec3_add_rules
#define vec3_sub vec3_sub_rules
#define vec3_mul vec3_mul_rules
#define vec3_scale vec3_scale_rules
#define vec4_add vec4_add_rules
#define vec4_mul vec4_mul_rules
#define vec4_scale vec4_scale_rules
#define vec3_dot vec3_dot_rules
#define vec3_length2 vec3_length2_rules
#define vec3_length vec3_length_rules
#define vec3_distance2 vec3_distance2_rules
#define vec3_distance vec3_distance_rules
#define vec3_set_length vec3_set_length_rules
#define mat3_transform mat3_transform_rules
#define mat4_transform mat4_transform_rules
#define mat3_mul mat3_mul_rules
#define mat4_mul mat4_mul_rules
#define mat4_add mat4_add_rules
#define mat4_scale mat4_scale_rules
#define quat_mul quat_mul_rules
#include_next <rac/math/vec.h>
#undef rows3
#undef rows4
#undef vec3_add
#undef vec3_sub
#undef vec3_mul
#undef vec3_scale
#undef vec4_add
#undef vec4_mul
#undef vec4_scale
#undef vec3_dot
#undef vec3_length2
#undef vec3_length
#undef vec3_distance2
#undef vec3_distance
#undef vec3_set_length
#undef mat3_transform
#undef mat4_transform
#undef mat3_mul
#undef mat4_mul
#undef mat4_add
#undef mat4_scale
#undef quat_mul

namespace RAC_PS2_NS::math {

namespace detail {
RAC_WIIU_FORM Vec4 rows3(const Vec4& r0, const Vec4& r1, const Vec4& r2, const Vec4& v) {
    Vec4 d;
    if (!ppcf::rotate<15, false>(&d.x, &d.x, &r0.x, &r1.x, &r2.x, &v.x)) d = rows3_rules(r0, r1, r2, v);
    return d;
}
RAC_WIIU_FORM Vec4 rows4(const Vec4& r0, const Vec4& r1, const Vec4& r2, const Vec4& r3, const Vec4& v) {
    Vec4 d;
    if (!ppcf::transform<15, false>(&d.x, &d.x, &r0.x, &r1.x, &r2.x, &r3.x, &v.x, v.w)) d = rows4_rules(r0, r1, r2, r3, v);
    return d;
}
// a matrix's rows, from a copy when the result lies over them
struct Rows {
    const Vec4* r;
    Mat4 kept;
    RAC_WIIU_FORM Rows(const Mat4& a, const Mat4& d) : r(a.r) {
        if (reinterpret_cast<uintptr_t>(&a) - reinterpret_cast<uintptr_t>(&d) + 63u < 127u) kept = a, r = kept.r;
    }
};
}  // namespace detail

// (all of an operation's operands are read before its result is written: d may be one of them)
RAC_WIIU_FORM void vec3_add(Vec4& d, const Vec4& a, const Vec4& b) {
    if (!vu::ppcf::three<vu::ppcf::kPsAdd>(&d.x, &a.x, &b.x)) vec3_add_rules(d, a, b);
}
RAC_WIIU_FORM void vec3_sub(Vec4& d, const Vec4& a, const Vec4& b) {
    if (!vu::ppcf::three<vu::ppcf::kPsSub>(&d.x, &a.x, &b.x)) vec3_sub_rules(d, a, b);
}
RAC_WIIU_FORM void vec3_mul(Vec4& d, const Vec4& a, const Vec4& b) {
    if (!vu::ppcf::three<vu::ppcf::kPsMul>(&d.x, &a.x, &b.x)) vec3_mul_rules(d, a, b);
}
RAC_WIIU_FORM void vec3_scale(Vec4& d, const Vec4& a, float s) {
    if (!vu::ppcf::three_bc<vu::ppcf::kPsMul>(&d.x, &a.x, s)) vec3_scale_rules(d, a, s);
}
RAC_WIIU_FORM void vec4_add(Vec4& d, const Vec4& a, const Vec4& b) {
    if (!vu::ppcf::lanes<vu::ppcf::kPsAdd, 15>(&d.x, &a.x, &b.x, &a.x)) vec4_add_rules(d, a, b);
}
RAC_WIIU_FORM void vec4_mul(Vec4& d, const Vec4& a, const Vec4& b) {
    if (!vu::ppcf::lanes<vu::ppcf::kPsMul, 15>(&d.x, &a.x, &b.x, &a.x)) vec4_mul_rules(d, a, b);
}
RAC_WIIU_FORM void vec4_scale(Vec4& d, const Vec4& a, float s) {
    if (!vu::ppcf::lanes_bc<vu::ppcf::kPsMul, 15>(&d.x, &a.x, s, &a.x)) vec4_scale_rules(d, a, s);
}

RAC_WIIU_FORM float vec3_dot(const Vec4& a, const Vec4& b) {
    const float r = vu::ppcf::dot3(&a.x, &b.x);
    return vu::special(r) ? vec3_dot_rules(a, b) : r;
}
RAC_WIIU_FORM float vec3_length2(const Vec4& a) {
    const float x = vu::daz(a.x), y = vu::daz(a.y), z = vu::daz(a.z), xx = x * x, yy = y * y, zz = z * z;
    const float r = (xx + yy) + zz;
    return vu::special(r) ? vec3_length2_rules(a) : r;
}
inline float vec3_length(const Vec4& a) { return sqrt_f(vec3_length2(a)); }
RAC_WIIU_FORM float vec3_distance2(const Vec4& a, const Vec4& b) {
    const float x = vu::daz(a.x) - vu::daz(b.x), y = vu::daz(a.y) - vu::daz(b.y), z = vu::daz(a.z) - vu::daz(b.z), xx = x * x, yy = y * y, zz = z * z;
    const float r = (xx + yy) + zz;
    return vu::special(r) ? vec3_distance2_rules(a, b) : r;
}
inline float vec3_distance(const Vec4& a, const Vec4& b) { return sqrt_f(vec3_distance2(a, b)); }
inline void vec3_set_length(Vec4& d, const Vec4& a, float len) {
    const float l2 = vec3_length2(a);
    if (l2 > 0.0f) vec3_scale(d, a, vu::qrsqrt(len, l2));
    else vec3_set_length_rules(d, a, len);
}

RAC_WIIU_FORM void mat3_transform(Vec4& d, const Vec4& v, const Mat4& m) {
    if (!vu::ppcf::transform<15, false>(&d.x, &d.x, &m.r[0].x, &m.r[1].x, &m.r[2].x, &detail::kUnitW.x, &v.x, v.w)) mat3_transform_rules(d, v, m);
}
RAC_WIIU_FORM void mat4_transform(Vec4& d, const Vec4& v, const Mat4& m) {
    if (!vu::ppcf::transform<15, false>(&d.x, &d.x, &m.r[0].x, &m.r[1].x, &m.r[2].x, &m.r[3].x, &v.x, v.w)) mat4_transform_rules(d, v, m);
}
inline void mat3_mul(Mat4& d, const Mat4& a, const Mat4& b) {
    const detail::Rows m(a, d), v(b, d);
    for (int i = 0; i < 3; ++i)
        if (!vu::ppcf::rotate<15, false>(&d.r[i].x, &d.r[i].x, &m.r[0].x, &m.r[1].x, &m.r[2].x, &v.r[i].x)) d.r[i] = detail::rows3_rules(m.r[0], m.r[1], m.r[2], v.r[i]);
}
inline void mat4_mul(Mat4& d, const Mat4& a, const Mat4& b) {
    const detail::Rows m(a, d);
    for (int i = 0; i < 4; ++i) {  // (a row read, then a row written, as the original)
        const float* const v = &b.r[i].x;
        if (!vu::ppcf::transform<15, false>(&d.r[i].x, &d.r[i].x, &m.r[0].x, &m.r[1].x, &m.r[2].x, &m.r[3].x, v, v[3]))
            d.r[i] = detail::rows4_rules(m.r[0], m.r[1], m.r[2], m.r[3], b.r[i]);
    }
}
inline void mat4_add(Mat4& d, const Mat4& a, const Mat4& b) {
    for (int i = 0; i < 4; ++i) vec4_add(d.r[i], a.r[i], b.r[i]);
}
inline void mat4_scale(Mat4& d, const Mat4& a, float s) {
    for (int i = 0; i < 4; ++i) vec4_scale(d.r[i], a.r[i], s);
}

// (every operand is in w: one of exponent 255 shows there)
inline void quat_mul(Vec4& d, const Vec4& a, const Vec4& b) {
    using vu::daz;
    const float ax = daz(a.x), ay = daz(a.y), az = daz(a.z), aw = daz(a.w), bx = daz(b.x), by = daz(b.y), bz = daz(b.z), bw = daz(b.w);
    const float xx = bx * ax, yy = by * ay, zz = bz * az, ww = bw * aw;
    const float w = ww - ((xx + yy) + zz);
    if (vu::special(w)) {
        quat_mul_rules(d, a, b);
        return;
    }
    const float x0 = bx * aw, x1 = ax * bw, x2 = ay * bz, x3 = by * az;
    const float y0 = by * aw, y1 = ay * bw, y2 = az * bx, y3 = bz * ax;
    const float z0 = bz * aw, z1 = az * bw, z2 = ax * by, z3 = bx * ay;
    d = Vec4{(x0 + x1) + (x2 - x3), (y0 + y1) + (y2 - y3), (z0 + z1) + (z2 - z3), w};
}

}  // namespace RAC_PS2_NS::math
