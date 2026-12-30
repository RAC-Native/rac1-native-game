#include <game/math/vecmath.h>
#include <rac/math/mem.h>
#include <rac/math/trig.h>

#include <cstdlib>

namespace rac1 {
namespace {
using Trig = math::Trig<math::Programs::First>;
// The frame scale belongs to the core, before the overlay.
constexpr uint32_t kFrameScale = 0x0015ed68;
}  // namespace

// orig: 0x001fef10
float frame_scale_f(float v) { return ee_read<float>(kFrameScale) * v; }
// orig: 0x001fef20
int32_t frame_scale_i(int32_t frames) { return math::frame_scale_i(frames, ee_read<float>(kFrameScale)); }
// orig: 0x001fef68
int32_t timer_tick_i32(int32_t& t) { return math::timer_tick(t); }
// orig: 0x001fef98
int32_t timer_tick_i16(int16_t& t) { return math::timer_tick(t); }
// orig: 0x001feff8
int32_t highest_bit_index(int32_t v) { return math::highest_bit_index(v); }
// orig: 0x001ff018
void spin_delay(int32_t) {  }
// orig: 0x001ff040
void mem_fill32(uint32_t dst, uint32_t value, int32_t n) { math::mem_fill32(dst, value, n); }
// orig: 0x001ff068
void mem_clear128(uint32_t dst, int32_t n) { math::mem_clear128(dst, n); }
// orig: 0x001ff090
void mem_copy(uint32_t dst, uint32_t src, int32_t n) { math::mem_copy_do_while(dst, src, n); }
// orig: 0x001ff128
void mem_copy128(uint32_t dst, uint32_t src, int32_t n) { math::mem_copy128(dst, src, n); }
// orig: 0x001ff150
void mem_or128(uint32_t dst, uint32_t a, uint32_t b, int32_t n) { math::mem_or128(dst, a, b, n); }
// orig: 0x001ff1e0
float sqrt_f(float v) { return math::sqrt_f(v); }
// orig: 0x001ff200
int32_t abs_i(int32_t v) { return v < 0 ? static_cast<int32_t>(0u - static_cast<uint32_t>(v)) : v; }
// orig: 0x001ff218
float abs_f(float v) { return math::fpu::abs(v); }
// orig: 0x001ff220
float max_f(float a, float b) { return math::fpu::max(a, b); }
// orig: 0x001ff228
float min_f(float a, float b) { return math::fpu::min(a, b); }
// orig: 0x001ff240
float clampf(float v, float lo, float hi) { return math::fpu::clamp(v, lo, hi); }
// orig: 0x001ff7b8
int32_t bytes_sum(uint32_t p, int32_t n) { return math::bytes_sum(p, n); }
// orig: 0x001ff818
float asin_f(float v) { return math::asin_f(v); }
// orig: 0x001ff8b0
float atan2_f(float y, float x) { return math::atan2_f(y, x); }
// orig: 0x002000e8
float angle_add(float a, float b) { return math::angle_add(a, b); }
// orig: 0x00200130
float angle_sub(float a, float b) { return math::angle_sub(a, b); }
// orig: 0x002001f0
float angle_dist(float a, float b) { return math::angle_dist(a, b); }
// orig: 0x00200178
float angle_wrap(float a) { return math::angle_wrap_turns(a); }
// orig: 0x00200228
float split_int_frac(float* int_part, float v) { return math::split_int_frac(*int_part, v); }
// orig: 0x00200240
float int_to_float(int32_t v) { return math::fpu::from_int(v); }
// orig: 0x00200250
int32_t float_to_int(float v) { return math::fpu::to_int(v); }
// orig: 0x001ff268
void vec_set_unit_z(Vec4& d) { math::vec_set_unit_z(as_math(d)); }
// orig: 0x001ff2d8
void vec3_lerp(Vec4& d, const Vec4& a, const Vec4& b, float t) { Trig::vec3_lerp(as_math(d), as_math(a), as_math(b), t); }
// orig: 0x001ff330
void vec4_scale(Vec4& d, const Vec4& a, float s) { math::vec4_scale(as_math(d), as_math(a), s); }
// orig: 0x001ff348
void vec3_mul(Vec4& d, const Vec4& a, const Vec4& b) { math::vec3_mul(as_math(d), as_math(a), as_math(b)); }
// orig: 0x001ff360
void vec4_mul(Vec4& d, const Vec4& a, const Vec4& b) { math::vec4_mul(as_math(d), as_math(a), as_math(b)); }
// orig: 0x001ff1b0
int32_t clip_outcode(const Vec4& p) { return math::clip_outcode(as_math(p)); }
// orig: 0x001ff378
void vec3_div(Vec4& d, const Vec4& a, float s) { math::vec3_div(as_math(d), as_math(a), s); }
// orig: 0x001ff660
void vec3_reflect(Vec4& d, const Vec4& v, const Vec4& n) { math::vec3_reflect(as_math(d), as_math(v), as_math(n)); }
// orig: 0x001ff398
float vec3_dot(const Vec4& a, const Vec4& b) { return math::vec3_dot(as_math(a), as_math(b)); }
// orig: 0x001ff3c0
void vec3_cross_ba(Vec4& d, const Vec4& a, const Vec4& b) { math::vec3_cross_ba(as_math(d), as_math(a), as_math(b)); }
// orig: 0x001ff3d8
float vec3_length(const Vec4& a) { return math::vec3_length(as_math(a)); }
// orig: 0x001ff408
float vec2_length(const Vec4& a) { return math::vec2_length(as_math(a)); }
// orig: 0x001ff450
float vec3_distance(const Vec4& a, const Vec4& b) { return math::vec3_distance(as_math(a), as_math(b)); }
// orig: 0x001ff488
float vec2_distance(const Vec4& a, const Vec4& b) { return math::vec2_distance(as_math(a), as_math(b)); }
// orig: 0x001ff500
void vec3_set_length(Vec4& d, const Vec4& a, float len) { math::vec3_set_length(as_math(d), as_math(a), len); }
// orig: 0x001ff550
void vec2_set_length(Vec4& d, const Vec4& a, float len) { math::vec2_set_length(as_math(d), as_math(a), len); }
// orig: 0x001ff600
int32_t vec2_clamp_length(Vec4& d, const Vec4& a, float max_len) { return math::vec2_clamp_length(as_math(d), as_math(a), max_len); }
// orig: 0x001ff768
uint64_t vec4_to_s16x4(const Vec4& a, float scale) { return math::vec4_to_s16x4(as_math(a), scale); }
// orig: 0x001ff728
void rgba_to_vec(Vec4& d, uint32_t c) { math::rgba_to_vec(as_math(d), c); }
// orig: 0x001ff740
uint32_t vec_to_rgba(const Vec4& a) { return math::vec_to_rgba(as_math(a)); }
// orig: 0x00200298
uint32_t rgba_lerp(uint32_t a, uint32_t b, float t) { return math::rgba_lerp(a, b, t); }
// orig: 0x001ff6d0
void mat3_transform(Vec4& d, const Vec4& v, const Mat4& m) { math::mat3_transform(as_math(d), as_math(v), as_math(m)); }
// orig: 0x001ff6f8
void mat4_transform(Vec4& d, const Vec4& v, const Mat4& m) { math::mat4_transform(as_math(d), as_math(v), as_math(m)); }
// orig: 0x001ff9e8
void mat4_identity(Mat4& m) { math::mat4_identity(as_math(m)); }
// orig: 0x001ffcb8
void mat3_copy_affine(Mat4& d, const Mat4& s) { math::mat3_copy_affine(as_math(d), as_math(s)); }
// orig: 0x001ffcd8
void mat3_copy(Mat4& d, const Mat4& s) { math::mat3_copy(as_math(d), as_math(s)); }
// orig: 0x001ffcf8
void mat3_transpose(Mat4& d, const Mat4& s) { Trig::mat3_transpose_affine(as_math(d), as_math(s)); }
// orig: 0x001ffd88
void mat3_mul(Mat4& d, const Mat4& a, const Mat4& b) { math::mat3_mul(as_math(d), as_math(a), as_math(b)); }
// orig: 0x001ffdd8
void mat4_mul(Mat4& d, const Mat4& a, const Mat4& b) { math::mat4_mul(as_math(d), as_math(a), as_math(b)); }
// orig: 0x001ffe68
void quat_mul(Vec4& d, const Vec4& a, const Vec4& b) { math::quat_mul(as_math(d), as_math(a), as_math(b)); }
// orig: 0x001ff7e8
float cos_vu(float a) { return Trig::cos_vu(a); }
// orig: 0x001ff800
float sin_vu(float a) { return Trig::sin_vu(a); }

namespace {
// (host) RAC1_PERF_EULER_CACHE (default off): euler_vu is a function of the three angles' bits alone (its constants, nothing else
// read; a thread's rounding mode does not change once set): its rows kept per angles in a small table per thread, a moby whose
// rotation did not change (most of them, every frame) found there - the same rows.
struct EulerCache {
    static constexpr uint32_t kN = 512;
    uint32_t key[kN][3];
    Vec4 rows[kN][3];
    bool used[kN];
};
bool euler_cache_on() {
    static const bool on = std::getenv("RAC1_PERF_EULER_CACHE") != nullptr && std::atoi(std::getenv("RAC1_PERF_EULER_CACHE")) != 0;
    return on;
}
EulerCache& euler_cache() {
    static thread_local EulerCache c{};
    return c;
}
}  // namespace

// orig: 0x001ffa50
void euler_to_mat3_vu(Mat4& d, const Vec4& angles) {
    if (euler_cache_on()) {
        const uint32_t ax = std::bit_cast<uint32_t>(angles.x), ay = std::bit_cast<uint32_t>(angles.y), az = std::bit_cast<uint32_t>(angles.z);
        const uint32_t i = ((ax * 0x9e3779b1u) ^ (ay * 0x85ebca77u) ^ (az * 0xc2b2ae3du)) >> 23;  // (0 .. 511)
        EulerCache& c = euler_cache();
        if (c.used[i] && c.key[i][0] == ax && c.key[i][1] == ay && c.key[i][2] == az) {
            d.r[0] = c.rows[i][0]; d.r[1] = c.rows[i][1]; d.r[2] = c.rows[i][2];
            return;
        }
        Trig::euler_to_mat3(as_math(d), as_math(angles));
        c.used[i] = true;
        c.key[i][0] = ax, c.key[i][1] = ay, c.key[i][2] = az;
        c.rows[i][0] = d.r[0], c.rows[i][1] = d.r[1], c.rows[i][2] = d.r[2];
    } else {
        Trig::euler_to_mat3(as_math(d), as_math(angles));
    }
}

// orig: 0x001ffa70
void euler_to_mat4_vu(Mat4& d, const Vec4& angles) {
    euler_to_mat3_vu(d, angles);
    d.r[3] = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
}

// orig: 0x001ffa90
void euler_to_mat4_fpu(Mat4& d, const Vec4& angles) { math::euler_to_mat4_fpu(as_math(d), as_math(angles)); }
// orig: 0x001ffea8
void quat_nlerp(Vec4& d, const Vec4& a, const Vec4& b, float t) { math::quat_nlerp(as_math(d), as_math(a), as_math(b), t); }
// orig: 0x001fffe8
void quat_to_mat3(const Vec4& q, Mat4& m) { Trig::quat_to_mat3(as_math(m), as_math(q)); }
// orig: 0x00200060
void quat_to_mat4(const Vec4& q, Mat4& m) { Trig::quat_to_mat4(as_math(m), as_math(q)); }
// orig: 0x001fff28
void quat_from_axis_angle(Vec4& d, int32_t axis, float angle) { Trig::quat_from_axis_angle(as_math(d), axis, angle); }

}  // namespace rac1
