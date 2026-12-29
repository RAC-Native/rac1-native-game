#ifndef RAC1_GAME_OVL_COMMON_H
#define RAC1_GAME_OVL_COMMON_H
// Shared includes and tiny EE-memory accessors for the ovl_*.cpp ports.
#include <game/ovl/globals.h>
#include <game/ovl/ovl.h>
#include <game/math/vecmath.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/ee/ps2_fpu.h>

#include <cfloat>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace rac1 {
RAC1_HOT_INLINE uint8_t lbu(uint32_t a) { return ee_read<uint8_t>(a); }
RAC1_HOT_INLINE int16_t lh(uint32_t a) { return ee_read<int16_t>(a); }
RAC1_HOT_INLINE uint16_t lhu(uint32_t a) { return ee_read<uint16_t>(a); }
RAC1_HOT_INLINE int32_t lw(uint32_t a) { return ee_read<int32_t>(a); }
RAC1_HOT_INLINE uint32_t lwu(uint32_t a) { return ee_read<uint32_t>(a); }
RAC1_HOT_INLINE uint64_t ld(uint32_t a) { return ee_read<uint64_t>(a); }
RAC1_HOT_INLINE float lwc1(uint32_t a) { return ee_read<float>(a); }
RAC1_HOT_INLINE void sb(uint32_t a, uint32_t v) { ee_write<uint8_t>(a, static_cast<uint8_t>(v)); }
RAC1_HOT_INLINE void sh(uint32_t a, uint32_t v) { ee_write<uint16_t>(a, static_cast<uint16_t>(v)); }
RAC1_HOT_INLINE void sw(uint32_t a, uint32_t v) { ee_write<uint32_t>(a, v); }
RAC1_HOT_INLINE void sd(uint32_t a, uint64_t v) { ee_write<uint64_t>(a, v); }
RAC1_HOT_INLINE void swc1(uint32_t a, float v) { ee_write<float>(a, v); }
RAC1_HOT_INLINE float u2f(uint32_t u) { return std::bit_cast<float>(u); }
RAC1_HOT_INLINE uint32_t f2u(float f) { return std::bit_cast<uint32_t>(f); }
// Floating point: the ports run with the host FPU rounding toward zero, the EE's mode
// (runtime/ee/ps2_fpu.h: set once by the host and the oracle), so plain float arithmetic and
// fpu_add / fpu_sub / fpu_mul round as the PS2 does; outside the normal range the PS2 rules apply
// (denormal results flush to 0, overflow clamps to +-FLT_MAX, no Inf/NaN). Divisions use fpu_div
// (rounded to nearest, PCSX2's FPUDiv setting), VU code vuc(). Game data stays in range.
// orig: (helper) an EE FPU operand: exponent 255 is an ordinary number (up to 2^129, the PS2
// has no Inf / NaN, game data uses 0x7f800000 as "very large"), denormals read as signed zero.
RAC1_HOT_INLINE double fpu_in(float f) {
    const uint32_t u = f2u(f);
    const uint32_t m = u & 0x7fffffffu;
    if (__builtin_expect(m >= 0x7f800000u || (m - 1u < 0x007fffffu), 0)) {
        if (m >= 0x7f800000u) {
            const double v = std::ldexp(1.0 + static_cast<double>(u & 0x7fffffu) / 8388608.0, 128);
            return (u >> 31) != 0 ? -v : v;
        }
        return (u >> 31) != 0 ? -0.0 : 0.0;
    }
    return static_cast<double>(f);
}
// orig: (helper) an EE FPU result: beyond the range clamps to +-FLT_MAX, denormals flush.
RAC1_HOT_INLINE float fpu_out(double r) {
    if (__builtin_expect(std::fabs(r) > static_cast<double>(FLT_MAX), 0)) return std::signbit(r) ? -FLT_MAX : FLT_MAX;
    const float f = static_cast<float>(r);
    const uint32_t u = f2u(f), m = u & 0x7fffffffu;
    if (__builtin_expect(m >= 0x7f800000u || (m - 1u < 0x007fffffu), 0)) {
        return u2f((u & 0x80000000u) | (m >= 0x7f800000u ? 0x7f7fffffu : 0u));
    }
    return f;
}
// orig: (helper) EE FPU DIV.S (rounded to nearest) — x/0 gives +-FLT_MAX; results clamp to +-FLT_MAX, denormals flush.
inline float fpu_div(float s, float t) {
    const double a = fpu_in(s), b = fpu_in(t);
    if (b == 0.0) return (std::signbit(a) != std::signbit(b)) ? -FLT_MAX : FLT_MAX;
    return fpu_out(ps2fpu::div_nearest(a, b));
}
// orig: (helper) a float's exponent is not 255 (a raw result the PS2 rules would leave as it is: ps2_fpu.h's raw forms)
[[gnu::always_inline]] inline bool raw_ok(float r) { return (f2u(r) & 0x7f800000u) != 0x7f800000u; }
// orig: (host) RAC1_PERF_FPU_RAW=2 / RAC1_PERF_VU0_RAW=2: one op's rule-by-rule result against its raw one (ps2_fpu.h's account)
[[gnu::noinline, gnu::cold]] inline void raw_check(ps2fpu::RawCheck& k, uint32_t kind, float raw, float rules, float x, float y, float c = 0.0f) {
    if (!ps2fpu::thread_chops()) k.off_thread.fetch_add(1, std::memory_order_relaxed);
    if (!raw_ok(raw)) {
        k.by_rules.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    k.compared.fetch_add(1, std::memory_order_relaxed);
    if (f2u(raw) != f2u(rules)) k.differ(kind, 1, f2u(x), f2u(y), f2u(c), f2u(raw), f2u(rules));
}
// orig: (helper) EE FPU MUL.S / ADD.S / SUB.S by the PS2's rules: the operands as doubles (exponent 255 a number, a denormal the
// signed zero), an overflowing result clamped to +-FLT_MAX, a denormal one flushed. Out of line: the forms below reach them
// only for an operand with exponent 255, or with the raw forms off (RAC1_PERF_FPU_RAW=0, =2: compared).
[[gnu::noinline]] inline float fpu_mul_rules(float s, float t) {
    const float r = fpu_out(fpu_in(s) * fpu_in(t));
    if (__builtin_expect(ps2fpu::g_fpu_raw == 2, 0)) raw_check(ps2fpu::g_fpu_raw_check, 2, s * t, r, s, t);
    return r;
}
[[gnu::noinline]] inline float fpu_add_rules(float s, float t) {
    const float r = fpu_out(fpu_in(s) + fpu_in(t));
    if (__builtin_expect(ps2fpu::g_fpu_raw == 2, 0)) raw_check(ps2fpu::g_fpu_raw_check, 0, s + t, r, s, t);
    return r;
}
[[gnu::noinline]] inline float fpu_sub_rules(float s, float t) {
    const float r = fpu_out(fpu_in(s) - fpu_in(t));
    if (__builtin_expect(ps2fpu::g_fpu_raw == 2, 0)) raw_check(ps2fpu::g_fpu_raw_check, 1, s - t, r, s, t);
    return r;
}
// orig: (helper) EE FPU MUL.S — an overflowing product clamps to +-FLT_MAX, denormals flush. The host's own multiply in the
// thread's mode (toward zero, no denormals) gives just that unless an operand's exponent is 255, and then its result's is.
RAC1_HOT_INLINE float fpu_mul(float s, float t) {
    if (__builtin_expect(ps2fpu::g_fpu_raw == 1, 1)) {
        const float r = s * t;
        if (__builtin_expect(raw_ok(r), 1)) return r;
    }
    return fpu_mul_rules(s, t);
}
// orig: (helper) EE FPU ADD.S / SUB.S with the PS2 operand and result rules (the same way).
RAC1_HOT_INLINE float fpu_add(float s, float t) {
    if (__builtin_expect(ps2fpu::g_fpu_raw == 1, 1)) {
        const float r = s + t;
        if (__builtin_expect(raw_ok(r), 1)) return r;
    }
    return fpu_add_rules(s, t);
}
RAC1_HOT_INLINE float fpu_sub(float s, float t) {
    if (__builtin_expect(ps2fpu::g_fpu_raw == 1, 1)) {
        const float r = s - t;
        if (__builtin_expect(raw_ok(r), 1)) return r;
    }
    return fpu_sub_rules(s, t);
}
// orig: (helper) R5900 DIV quotient (LO): x/0 gives -1 (x >= 0) or 1, INT_MIN/-1 gives INT_MIN; no trap.
inline int32_t ee_div(int32_t a, int32_t b) { return b == 0 ? (a >= 0 ? -1 : 1) : (b == -1 ? static_cast<int32_t>(0u - static_cast<uint32_t>(a)) : a / b); }
// orig: (helper) R5900 DIV remainder (HI): x/0 leaves HI = x, INT_MIN/-1 gives 0.
inline int32_t ee_rem(int32_t a, int32_t b) { return b == 0 ? a : (b == -1 ? 0 : a % b); }
// orig: (helper) VU0 float operand/result rule — denormals are signed zero, Inf/NaN are +-max.
RAC1_HOT_INLINE float vuc(float f) {
    const uint32_t u = std::bit_cast<uint32_t>(f);
    const uint32_t m = u & 0x7fffffffu;
    if (__builtin_expect(m >= 0x7f800000u || (m - 1u < 0x007fffffu), 0)) return std::bit_cast<float>((u & 0x80000000u) | (m >= 0x7f800000u ? 0x7f7fffffu : 0u));
    return f;
}
// Views of EE RAM as the math library's vector / matrix types.
RAC1_HOT_INLINE Vec4& V(uint32_t a) { return *static_cast<Vec4*>(ee_ram_ptr(a)); }
RAC1_HOT_INLINE Mat4& M(uint32_t a) { return *static_cast<Mat4*>(ee_ram_ptr(a)); }
// orig: (helper) a float word a callee reads and writes, reached either through its EE address (lwc1 / swc1 / sw there,
// the original's loads and stores) or through a host pointer to its four bytes (a field kept in a host object)
class F32Cell {
public:
    RAC1_HOT_INLINE static F32Cell ee(uint32_t a) { return F32Cell(a, nullptr); }
    RAC1_HOT_INLINE static F32Cell host(void* p) { return F32Cell(0, static_cast<uint8_t*>(p)); }
    // the value (lwc1)
    RAC1_HOT_INLINE float get() const {
        if (host_ == nullptr) return lwc1(ee_);
        float v;
        std::memcpy(&v, host_, 4);
        return v;
    }
    // the value written (swc1)
    RAC1_HOT_INLINE void set(float v) const {
        if (host_ == nullptr) swc1(ee_, v);
        else std::memcpy(host_, &v, 4);
    }
    // a word written (sw)
    RAC1_HOT_INLINE void set_word(uint32_t v) const {
        if (host_ == nullptr) sw(ee_, v);
        else std::memcpy(host_, &v, 4);
    }

    // A native field may be unaligned. Preserve aliasing if the caller uses
    // the same float for the position and the speed.
    template <class Step>
    float with_speed(float& position, const Step& step) const {
        const void* const addr = host_ ? host_ : ee_ram_ptr(ee_);
        if (addr == &position) return step(position);
        float speed = get();
        const float result = step(speed);
        set(speed);
        return result;
    }

private:
    RAC1_HOT_INLINE F32Cell(uint32_t a, uint8_t* p) : ee_(a), host_(p) {}
    uint32_t ee_;
    uint8_t* host_;
};
RAC1_HOT_INLINE void lq_sq(uint32_t dst, uint32_t src) {  // 128-bit aligned copy
    struct Qw { uint64_t lo, hi; };
    ee_write<Qw>(dst & ~15u, ee_read<Qw>(src & ~15u));
}
// the 16 bytes at EE `src & ~15` read at once (lq_sq's read) as a vector value
RAC1_HOT_INLINE Vec4 lq_v(uint32_t src) {
    struct Qw { uint64_t lo, hi; };
    const Qw q = ee_read<Qw>(src & ~15u);
    Vec4 v;
    std::memcpy(&v, &q, 16);
    return v;
}
// a vector value's 16 bytes written at EE `dst & ~15` at once (lq_sq's write)
RAC1_HOT_INLINE void sq_v(uint32_t dst, const Vec4& v) {
    struct Qw { uint64_t lo, hi; };
    Qw q;
    std::memcpy(&q, &v, 16);
    ee_write<Qw>(dst & ~15u, q);
}
// orig: (helper) scratchpad DMA, normal mode, done synchronously: toSPR (ch9, 0x1000d400) copies
// qwc quadwords from RAM madr to the scratchpad at sadr (wrapping in 16 KB); fromSPR (ch8) back.
inline void spr_dma_to(uint32_t sadr, uint32_t madr, uint32_t qwc) {
    for (uint32_t q = 0; q < (qwc & 0xffffu); ++q) lq_sq(0x70000000u + ((sadr + q * 16) & 0x3ff0u), madr + q * 16);
}
inline void spr_dma_from(uint32_t madr, uint32_t sadr, uint32_t qwc) {
    for (uint32_t q = 0; q < (qwc & 0xffffu); ++q) lq_sq(madr + q * 16, 0x70000000u + ((sadr + q * 16) & 0x3ff0u));
}
// orig: (helper) toSPR in source chain mode (CHCR 0x104 / with TIE 0x184): the tags at tadr
// (refe / cnt / next / ref / refs / end) copied on from the scratchpad's sadr
inline void spr_dma_to_chain(uint32_t sadr, uint32_t tadr, uint32_t chcr) {
    for (int guard = 0; guard < 65536; ++guard) {
        const uint64_t tag = ld(tadr);
        const uint32_t qwc = static_cast<uint32_t>(tag & 0xffff), id = static_cast<uint32_t>(tag >> 28) & 7;
        const uint32_t addr = static_cast<uint32_t>(tag >> 32) & 0x7ffffff0u;
        bool end = false;
        uint32_t from = 0;
        switch (id) {
        case 0: from = addr; end = true; break;  // refe
        case 1: from = tadr + 16; tadr += 16 + qwc * 16; break;  // cnt
        case 2: from = tadr + 16; tadr = addr; break;  // next
        case 3: case 4: from = addr; tadr += 16; break;  // ref / refs
        case 7: from = tadr + 16; end = true; break;  // end
        default: return;
        }
        spr_dma_to(sadr, from, qwc);
        sadr = (sadr + qwc * 16) & 0x3ff0u;
        if (end || (((tag >> 31) & 1) != 0 && (chcr & 0x80u) != 0)) return;
    }
}
// orig: (helper) a function's stack frame for the buffers it hands to others by EE address
// (RPC / DMA descriptors, libgraph packets): bytes taken from the top of EE RAM, below the
// original's stack top (32 MB less 64), freed in reverse order.
inline uint32_t& ee_stack_ptr() {
    static uint32_t sp = 0x02000000u - 0x1000u;
    return sp;
}
inline uint32_t ee_stack_alloc(uint32_t n) { return ee_stack_ptr() -= (n + 15u) & ~15u; }
inline void ee_stack_free(uint32_t n) {  // (the bytes cleared: no leftovers for an uninitialised read)
    const uint32_t m = (n + 15u) & ~15u;
    for (uint32_t i = 0; i < m;) {  // (a page's part at a time through one write pointer: the words sw cleared one by one)
        const uint32_t a = ee_stack_ptr() + i, k = std::min(m - i, 0x1000u - (a & 0xfffu));
        std::memset(ee_ram_ptr_write(a, k), 0, k);
        i += k;
    }
    ee_stack_ptr() += m;
}
// enhancement (host): the text a drawing shows in place of the game's string `s` (an address in EE memory), for a game over
// the network in its host's language: this machine's own language's string of the same text (net_play.cpp lang_*). Null,
// the original: the string itself. Only the drawing's primitives ask (text_width, text_draw, text_draw_f, text_box)
extern uint32_t (*g_text_shown_hook)(uint32_t s);
// and at a level's load, after its text table's copy (level_load.cpp): the header with every language's block. Null: nothing
extern void (*g_texts_loaded_hook)(uint32_t header, uint32_t table, int32_t count);
inline uint32_t text_shown(uint32_t s) { return g_text_shown_hook != nullptr ? g_text_shown_hook(s) : s; }

}  // namespace rac1
#endif
