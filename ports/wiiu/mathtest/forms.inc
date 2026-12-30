// (compiled twice, in two namespaces and with two sets of headers: forms.h, CMakeLists.txt)
#include <rac/math/motion.h>
#include <rac/math/trig.h>
#include <rac/ps2/ps2_fpu.h>

#include <bit>
#include <cstring>

#include "forms.h"

namespace RAC_PS2_NS::math::listed {
using T = Trig<Programs::First>;
using M = Motion<1>;
struct In {
    const uint32_t* w;
    float f(int i) const { return std::bit_cast<float>(w[i]); }
    float c(int i) const { return vu::clamp(f(i)); }  // (as a routine's own result would be)
    Vec4 v(int i) const {
        Vec4 r;
        std::memcpy(&r, w + 4 * i, sizeof r);
        return r;
    }
    vu::L3 l(int i) const { return vu::L3{f(3 * i), f(3 * i + 1), f(3 * i + 2)}; }
    vu::L3 k(int i) const { return vu::L3{c(3 * i), c(3 * i + 1), c(3 * i + 2)}; }
    Mat4 m(int i) const {
        Mat4 r;
        std::memcpy(&r, w + 4 * i, sizeof r);
        return r;
    }
};
struct Out {
    uint32_t* w;
    int n = 0;
    void operator()(float f) { w[n++] = std::bit_cast<uint32_t>(f); }
    void operator()(int32_t v) { w[n++] = static_cast<uint32_t>(v); }
    void operator()(uint32_t v) { w[n++] = v; }
    void operator()(const Vec4& v) { std::memcpy(w + n, &v, sizeof v), n += 4; }
    void operator()(const vu::L3& v) { (*this)(v.x), (*this)(v.y), (*this)(v.z); }
    void rows(const Mat4& m, int k) { std::memcpy(w + n, &m, 16u * k), n += 4 * k; }
    void operator()(const Mat4& m) { rows(m, 4); }
};
#define FORM(name, wild, ...) {name, [](const uint32_t* words, uint32_t* results) { const In i{words}; Out o{results}; __VA_ARGS__ }, wild},
constexpr mathtest::Form kForms[] = {
    FORM("clamp", true, o(vu::clamp(i.f(0)));)
    FORM("qadd", true, o(vu::qadd(i.f(0), i.f(1)));)
    FORM("qsub", true, o(vu::qsub(i.f(0), i.f(1)));)
    FORM("qmul", true, o(vu::qmul(i.f(0), i.f(1)));)
    FORM("qmadd", true, o(vu::qmadd(i.f(0), i.f(1), i.f(2)));)
    FORM("qmsub", true, o(vu::qmsub(i.f(0), i.f(1), i.f(2)));)
    FORM("cadd", true, o(vu::cadd(i.c(0), i.c(1)));)
    FORM("csub", true, o(vu::csub(i.c(0), i.c(1)));)
    FORM("cmul", true, o(vu::cmul(i.c(0), i.c(1)));)
    FORM("cmadd", true, o(vu::cmadd(i.c(0), i.c(1), i.c(2)));)
    FORM("cmsub", true, o(vu::cmsub(i.c(0), i.c(1), i.c(2)));)
    FORM("qdiv", true, o(vu::qdiv(i.f(0), i.f(1)));)
    FORM("qrsqrt", true, o(vu::qrsqrt(i.f(0), i.f(1)));)
    FORM("qsqrt", true, o(vu::qsqrt(i.f(0)));)
    FORM("ftoi0", true, o(vu::ftoi0(i.f(0)));)
    FORM("vmax", true, o(vu::vmax(i.f(0), i.f(1)));)
    FORM("vmin", true, o(vu::vmin(i.f(0), i.f(1)));)
    FORM("clamp01", true, o(vu::clamp01(i.f(0)));)
    FORM("neg positive", true, o(static_cast<int32_t>(vu::neg(i.f(0)))); o(static_cast<int32_t>(vu::positive(i.f(0))));)
    FORM("add3", true, o(vu::add3(i.l(0), i.l(1)));)
    FORM("sub3", true, o(vu::sub3(i.l(0), i.l(1)));)
    FORM("mul3", true, o(vu::mul3(i.l(0), i.l(1)));)
    FORM("muls", true, o(vu::muls(i.l(0), i.f(6)));)
    FORM("madds", true, o(vu::madds(i.l(0), i.l(1), i.f(6)));)
    FORM("opm", true, o(vu::opm(i.l(0), i.l(1)));)
    FORM("hsum hsum_y", true, o(vu::hsum(i.l(0))); o(vu::hsum_y(i.l(1)));)
    FORM("copm cadd3 csub3", true, o(vu::copm(i.k(0), i.k(1))); o(vu::cadd3(i.k(0), i.k(1))); o(vu::csub3(i.k(0), i.k(1)));)
    FORM("cmul3 cmuls cmadds chsum", true, o(vu::cmul3(i.k(0), i.k(1))); o(vu::cmuls(i.k(0), i.c(6))); o(vu::cmadds(i.k(0), i.k(1), i.c(6))); o(vu::chsum(i.k(2)));)

    FORM("fpu add", true, o(fpu::add(i.f(0), i.f(1)));)
    FORM("fpu sub", true, o(fpu::sub(i.f(0), i.f(1)));)
    FORM("fpu mul", true, o(fpu::mul(i.f(0), i.f(1)));)
    FORM("fpu madd", true, o(fpu::madd(i.f(0), i.f(1), i.f(2)));)
    FORM("fpu div", true, o(fpu::div(i.f(0), i.f(1)));)
    FORM("fpu sqrt", true, o(fpu::sqrt(i.f(0)));)
    FORM("fpu neg abs to_int", true, o(fpu::neg(i.f(0))); o(fpu::abs(i.f(1))); o(fpu::to_int(i.f(2)));)
    FORM("fpu max min clamp", true, o(fpu::max(i.f(0), i.f(1))); o(fpu::min(i.f(0), i.f(1))); o(fpu::clamp(i.f(0), i.f(1), i.f(2)));)

    FORM("vec3_add", true, Vec4 d; vec3_add(d, i.v(0), i.v(1)); o(d);)
    FORM("vec3_sub", true, Vec4 d; vec3_sub(d, i.v(0), i.v(1)); o(d);)
    FORM("vec3_mul", true, Vec4 d; vec3_mul(d, i.v(0), i.v(1)); o(d);)
    FORM("vec3_scale", true, Vec4 d; vec3_scale(d, i.v(0), i.f(4)); o(d);)
    FORM("vec3_scale, in place", true, Vec4 d = i.v(0); vec3_scale(d, d, i.f(4)); o(d);)
    FORM("vec3_div", true, Vec4 d; vec3_div(d, i.v(0), i.f(4)); o(d);)
    FORM("vec4_add", true, Vec4 d; vec4_add(d, i.v(0), i.v(1)); o(d);)
    FORM("vec4_mul", true, Vec4 d; vec4_mul(d, i.v(0), i.v(1)); o(d);)
    FORM("vec4_scale", true, Vec4 d; vec4_scale(d, i.v(0), i.f(4)); o(d);)
    FORM("vec3_cross_ba", true, Vec4 d; vec3_cross_ba(d, i.v(0), i.v(1)); o(d);)
    FORM("vec3_dot", true, o(vec3_dot(i.v(0), i.v(1)));)
    FORM("vec3_length2", true, o(vec3_length2(i.v(0)));)
    FORM("vec3_length", true, o(vec3_length(i.v(0)));)
    FORM("vec3_distance2", true, o(vec3_distance2(i.v(0), i.v(1)));)
    FORM("vec3_distance", true, o(vec3_distance(i.v(0), i.v(1)));)
    FORM("vec2_distance vec2_length", true, o(vec2_distance(i.v(0), i.v(1))); o(vec2_length(i.v(0)));)
    FORM("vec3_set_length", true, Vec4 d; vec3_set_length(d, i.v(0), i.f(4)); o(d);)
    FORM("vec2_set_length", true, Vec4 d; vec2_set_length(d, i.v(0), i.f(4)); o(d);)
    FORM("vec3_clamp_length", true, Vec4 d = i.v(1); o(vec3_clamp_length(d, i.v(0), i.f(8))); o(d);)
    FORM("vec3_reflect", true, Vec4 d; vec3_reflect(d, i.v(0), i.v(1)); o(d);)
    FORM("spheres, planes", true, o(spheres_overlap(i.v(0), i.v(1))); o(point_in_sphere(i.v(0), i.v(1))); o(in_front_of(i.v(0), i.v(1), i.v(2))); o(clip_outcode(i.v(0)));)
    FORM("mat3_transform", true, Vec4 d; mat3_transform(d, i.v(4), i.m(0)); o(d);)
    FORM("mat4_transform", true, Vec4 d; mat4_transform(d, i.v(4), i.m(0)); o(d);)
    FORM("mat4_transform, in place", true, Vec4 d = i.v(4); mat4_transform(d, d, i.m(0)); o(d);)
    FORM("mat3_mul", true, Mat4 d = i.m(1); mat3_mul(d, i.m(0), i.m(2)); o(d);)
    FORM("mat3_mul on the first", true, Mat4 d = i.m(0); mat3_mul(d, d, i.m(2)); o(d);)
    FORM("mat3_mul on the second", true, Mat4 d = i.m(2); mat3_mul(d, i.m(0), d); o(d);)
    FORM("mat4_mul", true, Mat4 d; mat4_mul(d, i.m(0), i.m(2)); o(d);)
    FORM("mat4_mul on the first", true, Mat4 d = i.m(0); mat4_mul(d, d, i.m(2)); o(d);)
    FORM("mat4_mul on the second", true, Mat4 d = i.m(2); mat4_mul(d, i.m(0), d); o(d);)
    FORM("mat4_mul by itself", true, Mat4 d = i.m(0); mat4_mul(d, d, d); o(d);)
    FORM("mat4_add", true, Mat4 d; mat4_add(d, i.m(0), i.m(2)); o(d);)
    FORM("mat4_scale", true, Mat4 d; mat4_scale(d, i.m(0), i.f(16)); o(d);)
    FORM("quat_mul", true, Vec4 d; quat_mul(d, i.v(0), i.v(1)); o(d);)
    FORM("quat_mul on the first", true, Vec4 d = i.v(0); quat_mul(d, d, i.v(1)); o(d);)
    FORM("quat_nlerp", true, Vec4 d; quat_nlerp(d, i.v(0), i.v(1), i.f(8)); o(d);)
    FORM("rgba_lerp vec_to_rgba", true, o(rgba_lerp(words[0], words[1], i.f(2))); o(vec_to_rgba(i.v(1)));)
    FORM("vec4_to_s16x4", true, const uint64_t s = vec4_to_s16x4(i.v(0), i.f(4)); o(static_cast<uint32_t>(s)); o(static_cast<uint32_t>(s >> 32));)
    FORM("pose_lerp", true, Pose d; pose_lerp(d, Pose{i.v(0), i.v(1), i.v(2)}, Pose{i.v(3), i.v(4), i.v(5)}, i.f(3)); o(d.rotation); o(d.scale); o(d.position);)

    FORM("asin_f", true, o(asin_f(i.f(0)));)
    FORM("atan2_f", true, o(atan2_f(i.f(0), i.f(1)));)
    FORM("angle_add _sub _dist", true, o(angle_add(i.f(0), i.f(1))); o(angle_sub(i.f(0), i.f(1))); o(angle_dist(i.f(0), i.f(1)));)
    FORM("angle_wrap", true, o(angle_wrap(i.f(0)));)
    FORM("angle_wrap_turns", false, o(angle_wrap_turns(i.f(0)));)
    FORM("split_int_frac fmod_f", true, float n; o(split_int_frac(n, i.f(0))); o(n); o(fmod_f(i.f(0), i.f(1)));)
    FORM("euler_to_mat4_fpu", true, Mat4 d; euler_to_mat4_fpu(d, i.v(0)); o(d);)
    FORM("quat_rotate", true, Vec4 d; quat_rotate(d, i.v(0), i.v(1)); o(d);)
    FORM("quat_scale_to_mat4", true, Mat4 d; quat_scale_to_mat4(d, i.v(0), i.v(1), i.v(2)); o(d);)
    FORM("mat_to_quat", true, Vec4 d = i.v(4); mat_to_quat(d, i.m(0)); o(d);)
    FORM("quat_from_axis_sin", true, Vec4 d; quat_from_axis_sin(d, i.v(0), i.f(4)); o(d);)
    FORM("quat_rotate_product", true, Vec4 d; quat_rotate_product(d, i.v(0), i.v(1)); o(d);)
    FORM("sin_vu", true, o(T::sin_vu(i.f(0)));)
    FORM("cos_vu", true, o(T::cos_vu(i.f(0)));)
    FORM("euler_to_mat3", true, Mat4 d; T::euler_to_mat4(d, i.v(0)); o(d);)
    FORM("quat_to_mat3", true, Mat4 d; T::quat_to_mat4(d, i.v(0)); o(d);)
    FORM("quat_from_axis_angle", true, Vec4 d; T::quat_from_axis_angle(d, 0, i.f(0)); o(d); T::quat_from_axis_angle(d, 1, i.f(1)); o(d); T::quat_from_axis_angle(d, 2, i.f(2)); o(d);)
    FORM("vec3_lerp", true, Vec4 d; T::vec3_lerp(d, i.v(0), i.v(1), i.f(8)); o(d);)
    FORM("mat3_transpose", true, Mat4 d; T::mat3_transpose_affine(d, i.m(0)); o(d);)
    FORM("quat_axis_angle", true, Vec4 d; T::quat_axis_angle(d, i.v(0), i.f(4)); o(d);)
    FORM("vec_rotate_axis", true, Vec4 d; T::vec_rotate_axis(d, i.v(0), i.v(1), i.f(8)); o(d);)

    FORM("cubic_interp", true, Vec4 d; vec3_cubic_interp(d, i.v(0), i.v(1), i.v(2), i.v(3), i.f(16)); o(d);)
    FORM("approach_f", true, float v = i.f(0); o(approach_f(v, i.f(1), i.f(2))); o(v);)
    FORM("point_in_polygon", true, const Mat4 p = i.m(1); o(point_in_polygon(i.v(0), p.r, 4));)
    FORM("closest_on_segment", true, Vec4 d; o(closest_on_segment(d, i.v(0), i.v(1), i.v(2))); o(d);)
    FORM("mat3_normalize_columns", true, Mat4 d = i.m(0); mat3_normalize_columns(d); o(d);)
    FORM("local_offset_coord", true, for (int k = 0; k < 4; ++k) o(local_offset_coord(i.v(0), i.m(1), i.v(5), k));)
    FORM("vec_damp_along", true, Vec4 d; vec_damp_along(d, i.v(0), i.v(1), i.f(8)); o(d);)
    FORM("rgba_pack", true, o(rgba_pack(i.f(0), i.f(1), i.f(2), i.f(3)));)
    FORM("rand_range_f", true, uint32_t s = words[0]; o(M::rand_range_f(s, i.f(1), i.f(2))); o(s);)
    FORM("rand_range_signed_f", true, uint32_t s = words[0]; o(M::rand_range_signed_f(s, i.f(1), i.f(2))); o(s);)
    FORM("rand_angle", true, uint32_t s = words[0]; o(M::rand_angle(s)); o(s);)
    FORM("rand_dir_scaled", true, uint32_t s = words[0]; Vec4 d = i.v(1); M::rand_dir_scaled(s, d, i.f(1), i.f(2)); o(d); o(s);)
    FORM("rand_sphere_point", true, uint32_t s = words[0]; Vec4 d = i.v(1); M::rand_sphere_point(s, d, i.f(1), i.f(2)); o(d); o(s);)
    FORM("vec_from_spherical", true, Vec4 d = i.v(1); M::vec_from_spherical(d, i.f(0), i.f(1), i.f(2)); o(d);)
    FORM("quat_from_euler", true, Vec4 d; M::quat_from_euler(d, i.v(0)); o(d);)
    FORM("cos_ease angle_cos_ease", true, o(M::cos_ease(i.f(0), i.f(1), i.f(2))); o(M::angle_cos_ease(i.f(0), i.f(1), i.f(2)));)
    FORM("vec3_cos_ease", true, Vec4 d; M::vec3_cos_ease(d, i.v(0), i.v(1), i.f(8)); o(d);)
    FORM("solve_quadratic", true, float hi = 0.0f; float lo = 0.0f; o(M::solve_quadratic(hi, lo, i.f(0), i.f(1), i.f(2))); o(hi); o(lo);)
    FORM("turn_diff turn_towards", true, const int32_t dir = static_cast<int32_t>(words[3] % 3u) - 1; float a = i.f(0); o(M::turn_diff(dir, i.f(0), i.f(1))); o(M::turn_towards(a, dir, i.f(1), i.f(2))); o(a);)
    FORM("spring_step_bound", true, float s = i.f(0); o(M::spring_step_bound(s, i.f(1), i.f(2), i.f(3), i.f(4))); o(s);)
    FORM("spring_to", true, float v = i.f(0); float s = i.f(1); o(M::spring_to(v, s, i.f(2), i.f(3), i.f(4), i.f(5))); o(v); o(s);)
    FORM("spring_angle", true, float v = i.f(0); float s = i.f(1); o(M::spring_angle(v, s, static_cast<int32_t>(words[6] % 4u) - 1, i.f(2), i.f(3), i.f(4), i.f(5))); o(v); o(s);)
    FORM("spring_vec", true, Vec4 p = i.v(0); float s = i.f(8); o(M::spring_vec(p, i.v(1), s, i.f(9), i.f(10), i.f(11))); o(p); o(s);)
    FORM("angle_seek_rate", true, float s = i.f(0); o(M::angle_seek_rate(s, i.f(1), i.f(2), i.f(3), i.f(4), i.f(5))); o(s);)
    FORM("seek_1d", true, float v = i.f(0); float s = i.f(1); o(M::seek_1d(v, s, i.f(2), i.f(3), i.f(4), i.f(5))); o(v); o(s);)
    FORM("yaw_seek", true, float v = i.f(0); float s = i.f(1); o(M::yaw_seek(v, s, 0, i.f(2), i.f(3), i.f(4), i.f(5))); o(v); o(s);)
};
#undef FORM
}  // namespace RAC_PS2_NS::math::listed

namespace mathtest {
Forms MATHTEST_FORMS() {
    using RAC_PS2_NS::math::listed::kForms;
    return Forms{kForms, static_cast<int>(sizeof kForms / sizeof kForms[0]), &RAC_PS2_NS::ps2fpu::enter_ee_rounding};
}
}  // namespace mathtest
