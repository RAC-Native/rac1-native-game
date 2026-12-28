// The EE's and the VU0's float rules on the Wii U's own FPU (a 750's, with its paired singles), in the thread's mode of
// rac/ps2/ps2_fpu.h enter_ee_rounding: NI = 1, RN = toward zero. Wii U only (and the PC's test of the code that calls them: RAC1_PPCF).
//
// There an add, a subtract or a multiply of two floats is the PS2's already: rounded toward zero, a denormal result the signed zero,
// an overflow the largest float. Two kinds of operand differ. A denormal one is the number it is to this FPU and the signed zero to
// the PS2 (SSE's DAZ, which the PC's raw forms rely on, has no equal here): daz() below multiplies it by one, whose denormal
// product is flushed (the loads keep it, psq_l too; the paired store flushes one). One with exponent 255 (a number to the EE's FPU, +-max to
// the VU0; an infinity or a NaN here) makes the result's exponent 255 as well, through any chain of adds, subtracts and multiplies:
// special() finds it, and the caller's own rule-by-rule form runs instead. So a chain of them needs one test, of its last results.
//
// Checked on the console, bit for bit against the rule-by-rule forms (2026-12-26): every form here on 1.5 million sets of operands,
// zeros, denormals, infinities, NaNs and the range's ends among them; the square roots on every mantissa, both parities.
#ifndef RAC1_GAME_MATH_PPC_FLOAT_H
#define RAC1_GAME_MATH_PPC_FLOAT_H

// RAC1_PPCF: the shared code calls these forms. On the Wii U; and in a PC build configured with RAC1_WIIU_VIEW_PC=ON (testing, off by
// default: the PC's objects as dev's), where they are plain C++ in the same float mode, a lane at a time (the end of this file): the
// callers' own logic then runs under the PC's state hashes (RAC1_RAMHASH), and the asm is the console's to check
#if defined(__WIIU__) || defined(RAC1_WIIU_VIEW_PC)
#define RAC1_PPCF 1

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>

#define RAC1_PPCF_INLINE [[gnu::always_inline]] inline

namespace rac1::ppcf {
enum PsOp { kPsAdd, kPsSub, kPsMul, kPsMadd, kPsMsub };  // (the four lanes' ops, below)
}  // namespace rac1::ppcf

#if defined(__WIIU__)
namespace rac1::ppcf {

// orig: (host) an operand as the PS2 reads it: a denormal the signed zero, any other word itself
RAC1_PPCF_INLINE float daz(float x) {
    if (__builtin_constant_p(x)) {
        const uint32_t u = std::bit_cast<uint32_t>(x);
        return (u & 0x7f800000u) == 0 ? std::bit_cast<float>(u & 0x80000000u) : x;
    }
    float r;
    __asm__("fmuls %0,%1,%2" : "=f"(r) : "f"(x), "f"(1.0f));
    return r;
}
// orig: (host) a result whose exponent is 255 (its difference with itself is a NaN)
RAC1_PPCF_INLINE bool special(float r) {
    const float t = r - r;
    return __builtin_expect(__builtin_isunordered(t, t), 0);
}
// orig: (host) the forms that need no test of their results (plain operands, no overflow) are taken: always here (the PC's twins:
// RAC1_PPCF_TWIN)
constexpr bool on() { return true; }
// orig: (host) any of three or four results
RAC1_PPCF_INLINE bool special3(float a, float b, float c) {
    const float t = (a - a) + (b - b) + (c - c);
    return __builtin_expect(__builtin_isunordered(t, t), 0);
}
RAC1_PPCF_INLINE bool special4(float a, float b, float c, float d) {
    const float t = ((a - a) + (b - b)) + ((c - c) + (d - d));
    return __builtin_expect(__builtin_isunordered(t, t), 0);
}
// orig: (host) t >= 0 ? a : b (b for a NaN)
RAC1_PPCF_INLINE float sel(float t, float a, float b) {
    float r;
    __asm__("fsel %0,%1,%2,%3" : "=f"(r) : "f"(t), "f"(a), "f"(b));
    return r;
}
// orig: (host) a / b rounded to nearest (DIV.S's rounding), the thread's own mode put back; operands already read by daz, b not zero
RAC1_PPCF_INLINE float div_near(float a, float b) {
    float q;
    __asm__("mtfsb0 31\n\tfdivs %0,%1,%2\n\tmtfsb1 31" : "=&f"(q) : "f"(a), "f"(b));
    return q;
}
// orig: (host) the square root of a positive normal number, rounded to nearest (Near) or toward zero: 1 / sqrt from the FPU's
// estimate (one part in 32), three Newton steps in double (2^-35), the product corrected by its residual (past 52 bits) and rounded once.
// sqrt(a) lies at least 2^-49 of itself from a float and from a midpoint of two, unless it is one, and `r` is within 2^-51 of it: so
// to nearest it rounds as the root does, and toward zero 2^-50 more puts an exact root at or past its float, no other past the next
template <bool Near>
RAC1_PPCF_INLINE float sqrt_pos(float a) {
    const double x = a;
    double y;
    __asm__("frsqrte %0,%1" : "=f"(y) : "f"(x));
    const double h = 0.5 * x;
    double t, e;
#pragma GCC unroll 3
    for (int i = 0; i < 3; ++i) {  // y += y (1/2 - h y^2)
        t = y * y;
        __asm__("fnmsub %0,%1,%2,%3" : "=f"(e) : "f"(h), "f"(t), "f"(0.5));
        __asm__("fmadd %0,%1,%2,%3" : "=f"(y) : "f"(y), "f"(e), "f"(y));
    }
    double r = x * y;
    __asm__("fnmsub %0,%1,%1,%2" : "=f"(e) : "f"(r), "f"(x));  // x - r^2
    __asm__("fmadd %0,%1,%2,%3" : "=f"(r) : "f"(e), "f"(0.5 * y), "f"(r));
    float f;
    if constexpr (Near) {
        __asm__("mtfsb0 31\n\tfrsp %0,%1\n\tmtfsb1 31" : "=&f"(f) : "f"(r));
    } else {
        __asm__("fmadd %0,%1,%2,%1" : "=f"(r) : "f"(r), "f"(0x1p-50));
        __asm__("frsp %0,%1" : "=f"(f) : "f"(r));
    }
    return f;
}
// orig: (host) std::sqrt(std::fabs(v)) in the thread's mode (toward zero, a denormal read as zero), as the PC's sqrtss there
RAC1_PPCF_INLINE float sqrt_abs(float v) {
    const float x = daz(__builtin_fabsf(v));
    if (__builtin_expect(!(x > 0.0f), 0)) return x;  // (zero; a NaN itself)
    const float r = sqrt_pos<false>(x);
    if (special(r)) return std::sqrt(x);  // (infinity)
    return r;
}

// ---- four lanes at once, by paired singles -------------------------------------------------------------------------------------------
// Each op is one asm block, memory to memory: its operands loaded and times one, the lanes computed, their exponents tested
// together, then the masked lanes written - or, a lane's exponent 255, nothing written and the block left for the caller's
// rule-by-rule form (false). A lane's word that is no float (a w an integer sits in) is never moved through these.
namespace ps_text {
// orig: (host) an asm block's text, made at compile time. Registers: f0 .. f13 but f1, the calls' first float argument, left to the
// operands (11 in its place); f10 holds one in its second lane
struct Text {
    char s[2560] = {};
    std::size_t n = 0;
    int pend[4] = {};
    int np = 0;
    consteval void put(const char* t) {
        while (*t != 0) s[n++] = *t++;
    }
    consteval void num(int v) {
        if (v >= 10) num(v / 10);
        s[n++] = static_cast<char>('0' + v % 10);
    }
    consteval void reg(int f) { num(f == 1 ? 11 : f); }
    // an instruction, each '#' of `t` the next register
    consteval void op(const char* t, int a = -1, int b = -1, int c = -1, int d = -1) {
        const int k[4] = {a, b, c, d};
        int i = 0;
        for (; *t != 0; ++t) {
            if (*t == '#') reg(k[i++]);
            else s[n++] = *t;
        }
        put("\n\t");
    }
    consteval void mem(const char* ins, int f, int off, int ptr, bool one) {
        put(ins);
        reg(f);
        put(",");
        num(off);
        put("(%");
        num(ptr);
        put(one ? "),1,0\n\t" : "),0,0\n\t");
    }
    // one, in f10's second lane: the load of one float (W = 1) puts it there
    consteval void one(int ptr) { mem("psq_l ", 10, 0, ptr, true); }
    consteval void flush() {
        op("ps_muls1 #,#,10", pend[0], pend[0]);
        for (int i = 1; i < np; ++i) pend[i - 1] = pend[i];
        --np;
    }
    consteval void drain() {
        while (np > 0) flush();
    }
    // the pair at byte `off` of the pointer operand `ptr` into the register f, its denormals flushed (times one) two loads later. Always
    // the pair: a lane out of the mask is computed too, and left out of the test and of the store
    consteval void load(int f, int off, int ptr) {
        mem("psq_l ", f, off, ptr, false);
        pend[np++] = f;
        if (np > 2) flush();
    }
    // the lanes `h` (1 the even, 2 the odd, 3 both) of f to the pair at byte `off` of `ptr`; of a lane alone, the register's first
    consteval void store(int f, int h, int off, int ptr) {
        if (h != 0) mem("psq_st ", f, off + (h == 2 ? 4 : 0), ptr, h != 3);
    }
    // the odd lane alone to the register's first
    consteval void odd(int f, int h) {
        if (h == 2) op("ps_merge11 #,#,#", f, f, f);
    }
    // leave for the label operand `label` when a lane in use (the masks m0 of r0, m1 of r1; a lane alone the register's first) has
    // exponent 255
    consteval void test(int r0, int m0, int r1, int m1, int label) {
        if (m0 != 0) op("ps_sub 12,#,#", r0, r0);
        if (m1 != 0) op("ps_sub 13,#,#", r1, r1);
        const int t = m0 != 0 ? 12 : 13;
        if (m0 == 3 && m1 == 3) {
            op("ps_add 12,12,13");
            op("ps_sum0 12,12,12,12");
        } else {
            if (m0 == 3) op("ps_sum0 12,12,12,12");
            if (m1 == 3) op("ps_sum0 13,13,13,13");
            if (m0 != 0 && m1 != 0) op("fadds 12,12,13");
        }
        op("fcmpu 0,#,#", t, t);
#if defined(RAC1_PPCF_FAR)  // (a file with a function past the 32 KB a conditional branch reaches)
        put("bnu+ 0,.+8\n\tb %l");
#else
        put("bun- 0,%l");
#endif
        num(label);
        put("\n\t");
    }
    constexpr const char* data() const { return s; }
    constexpr std::size_t size() const { return n; }
};
// orig: (host) d = a op b / a op b.bc / c + a b / c - a b (the product rounded on its own) on the lanes M: operands %0 d, %1 a, %2 b (a
// pointer, or the broadcast's register), %3 c; %l4 the way out
template <int O, bool Bc, int M>
consteval Text lanes() {
    Text t;
    const int m[2] = {M & 3, M >> 2};
    t.one(1);
    for (int h = 0; h < 2; ++h)
        if (m[h] != 0) t.load(h, 8 * h, 1);
    if (Bc) {
        t.put("frsp 2,%2\n\t");
        if (O == kPsAdd || O == kPsSub) t.op("ps_merge00 2,2,2");
    } else {
        for (int h = 0; h < 2; ++h)
            if (m[h] != 0) t.load(2 + h, 8 * h, 2);
    }
    if (O == kPsMadd || O == kPsMsub)
        for (int h = 0; h < 2; ++h)
            if (m[h] != 0) t.load(6 + h, 8 * h, 3);
    t.drain();
    for (int h = 0; h < 2; ++h) {
        if (m[h] == 0) continue;
        const int b = Bc ? 2 : 2 + h;
        if (O == kPsAdd) t.op("ps_add #,#,#", 4 + h, h, b);
        else if (O == kPsSub) t.op("ps_sub #,#,#", 4 + h, h, b);
        else t.op(Bc ? "ps_muls0 #,#,#" : "ps_mul #,#,#", 4 + h, h, b);
    }
    if (O == kPsMadd || O == kPsMsub)
        for (int h = 0; h < 2; ++h)
            if (m[h] != 0) t.op(O == kPsMadd ? "ps_add #,#,#" : "ps_sub #,#,#", 4 + h, 6 + h, 4 + h);
    for (int h = 0; h < 2; ++h) t.odd(4 + h, m[h]);
    t.test(4, m[0], 5, m[1], 4);
    for (int h = 0; h < 2; ++h) t.store(4 + h, m[h], 8 * h, 0);
    return t;
}
// orig: (host) acc = r0 p.x + r1 p.y (+ r2 p.z), d = acc + r2 p.z (or + r3 w) on the lanes M, one op after the other as the VMULAx /
// VMADDAy / VMADDAz / VMADDw write them: %0 d, %1 acc, %2 .. %5 the rows, %6 p, %7 w; %l8 the way out. `Acc`: acc written
template <int Rows, int M, bool Acc>
consteval Text chain() {
    Text t;
    const int m[2] = {M & 3, M >> 2};
    t.one(6);
    t.load(0, 0, 6);  // p.x p.y
    t.load(1, 8, 6);  // p.z
    if (Rows == 4) t.put("frsp 2,%7\n\t");
    // f4 / f5 the sum, f8 / f9 the last one (f4 / f5 then ACC); a row and its products in f6 / f7 or f12 / f13, the next row's loads
    // ahead of a row's sum
    auto row = [&](int k) consteval {
        for (int h = 0; h < 2; ++h)
            if (m[h] != 0) t.load((k & 1 ? 12 : 6) + h, 8 * h, 2 + k);
    };
    row(0);
    for (int k = 0; k < Rows; ++k) {
        const int r = k & 1 ? 12 : 6;
        const char* const mul = k == 1 ? "ps_muls1 #,#,#" : "ps_muls0 #,#,#";
        const int c = k < 2 ? 0 : k == 2 ? 1 : 2;
        t.drain();
        for (int h = 0; h < 2; ++h)
            if (m[h] != 0) t.op(mul, k == 0 ? 4 + h : r + h, r + h, c);
        if (k + 1 < Rows) row(k + 1);
        if (k == 0) continue;
        const int d = k == Rows - 1 ? 8 : 4;
        for (int h = 0; h < 2; ++h)
            if (m[h] != 0) t.op("ps_add #,#,#", d + h, 4 + h, r + h);
    }
    for (int h = 0; h < 2; ++h) t.odd(8 + h, m[h]);
    t.test(8, m[0], 9, m[1], 8);
    if (Acc)
        for (int h = 0; h < 2; ++h) {
            t.odd(4 + h, m[h]);
            t.store(4 + h, m[h], 8 * h, 1);
        }
    for (int h = 0; h < 2; ++h) t.store(8 + h, m[h], 8 * h, 0);
    return t;
}
// orig: (host) d.xyz = a op b (.xyz) or a op b.bc, d.w = a.w word for word: %0 d, %1 a, %2 b; %l3 the way out
template <int O, bool Bc>
consteval Text three() {
    Text t;
    t.one(1);
    t.load(0, 0, 1);
    t.load(1, 8, 1);
    if (Bc) {
        t.put("frsp 2,%2\n\t");
        if (O != kPsMul) t.op("ps_merge00 2,2,2");
    } else {
        t.load(2, 0, 2);
        t.load(3, 8, 2);
    }
    t.put("lwz 0,12(%1)\n\t");
    t.drain();
    for (int h = 0; h < 2; ++h) {
        const int b = Bc ? 2 : 2 + h;
        if (O == kPsAdd) t.op("ps_add #,#,#", 4 + h, h, b);
        else if (O == kPsSub) t.op("ps_sub #,#,#", 4 + h, h, b);
        else t.op(Bc ? "ps_muls0 #,#,#" : "ps_mul #,#,#", 4 + h, h, b);
    }
    t.test(4, 3, 5, 1, 3);
    t.store(4, 3, 0, 0);
    t.store(5, 1, 8, 0);
    t.put("stw 0,12(%0)\n\t");
    return t;
}
}  // namespace ps_text

#define RAC1_PPCF_CLOBBERS "fr0", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "cr0", "memory"

// orig: (host) the masked lanes of d = a op b (c + a b, c - a b); false, nothing written, when one has exponent 255
template <int O, int M>
RAC1_PPCF_INLINE bool lanes(float* d, const float* a, const float* b, const float* c) {
    [[maybe_unused]] static constexpr ps_text::Text kText = ps_text::lanes<O, false, M>();
    __asm__ goto((kText) : : "b"(d), "b"(a), "b"(b), "b"(c) : RAC1_PPCF_CLOBBERS : rare);
    return true;
rare:
    return false;
}
// orig: (host) the same with one float for every lane of b
template <int O, int M>
RAC1_PPCF_INLINE bool lanes_bc(float* d, const float* a, float b, const float* c) {
    [[maybe_unused]] static constexpr ps_text::Text kText = ps_text::lanes<O, true, M>();
    __asm__ goto((kText) : : "b"(d), "b"(a), "f"(b), "b"(c) : RAC1_PPCF_CLOBBERS : rare);
    return true;
rare:
    return false;
}
// orig: (host) three rows by p.xyz: acc = r0 p.x + r1 p.y, d = acc + r2 p.z, the lanes M
template <int M, bool Acc = true>
RAC1_PPCF_INLINE bool rotate(float* d, float* acc, const float* r0, const float* r1, const float* r2, const float* p) {
    [[maybe_unused]] static constexpr ps_text::Text kText = ps_text::chain<3, M, Acc>();
    __asm__ goto((kText) : : "b"(d), "b"(acc), "b"(r0), "b"(r1), "b"(r2), "b"(r2), "b"(p), "b"(p) : RAC1_PPCF_CLOBBERS : rare);
    return true;
rare:
    return false;
}
// orig: (host) four rows by p.xyz and w: acc = r0 p.x + r1 p.y + r2 p.z, d = acc + r3 w, the lanes M
template <int M, bool Acc = true>
RAC1_PPCF_INLINE bool transform(float* d, float* acc, const float* r0, const float* r1, const float* r2, const float* r3, const float* p, float w) {
    [[maybe_unused]] static constexpr ps_text::Text kText = ps_text::chain<4, M, Acc>();
    __asm__ goto((kText) : : "b"(d), "b"(acc), "b"(r0), "b"(r1), "b"(r2), "b"(r3), "b"(p), "f"(w) : RAC1_PPCF_CLOBBERS : rare);
    return true;
rare:
    return false;
}
// orig: (host) d.xyz = a op b, d.w = a.w
template <int O>
RAC1_PPCF_INLINE bool three(float* d, const float* a, const float* b) {
    [[maybe_unused]] static constexpr ps_text::Text kText = ps_text::three<O, false>();
    __asm__ goto((kText) : : "b"(d), "b"(a), "b"(b) : "r0", RAC1_PPCF_CLOBBERS : rare);
    return true;
rare:
    return false;
}
template <int O>
RAC1_PPCF_INLINE bool three_bc(float* d, const float* a, float b) {
    [[maybe_unused]] static constexpr ps_text::Text kText = ps_text::three<O, true>();
    __asm__ goto((kText) : : "b"(d), "b"(a), "f"(b) : "r0", RAC1_PPCF_CLOBBERS : rare);
    return true;
rare:
    return false;
}
// orig: (host) (a.x b.x + a.y b.y) + a.z b.z, a denormal operand read as zero (a result with exponent 255 as the FPU leaves it). Both
// are read as four words
RAC1_PPCF_INLINE float dot3(const float* a, const float* b) {
    float r;
    __asm__("psq_l 10,0(%1),1,0\n\tpsq_l 0,0(%1),0,0\n\tpsq_l 2,0(%2),0,0\n\tpsq_l 11,8(%1),0,0\n\tps_muls1 0,0,10\n\tpsq_l 3,8(%2),0,0\n\t"
            "ps_muls1 2,2,10\n\tps_muls1 11,11,10\n\tps_muls1 3,3,10\n\tps_mul 0,0,2\n\tps_mul 11,11,3\n\tps_sum0 0,0,0,0\n\tfadds %0,0,11"
            : "=f"(r)
            : "b"(a), "b"(b), "m"(*reinterpret_cast<const float(*)[4]>(a)), "m"(*reinterpret_cast<const float(*)[4]>(b))
            : "fr0", "fr2", "fr3", "fr10", "fr11");
    return r;
}
#undef RAC1_PPCF_CLOBBERS

}  // namespace rac1::ppcf

#else  // the PC's twins (RAC1_WIIU_VIEW_PC)
#include <cstdlib>
#include <xmmintrin.h>
namespace rac1::ppcf {
// orig: (host) RAC1_PPCF_TWIN=0 (testing): every form finds a "special" result, so that every caller takes its rule-by-rule form - the
// reference to compare the default's state hashes with, in the same program
inline const bool g_twin = [] {
    const char* e = std::getenv("RAC1_PPCF_TWIN");
    return e == nullptr || std::atoi(e) != 0;
}();
RAC1_PPCF_INLINE float daz(float x) {
    const uint32_t u = std::bit_cast<uint32_t>(x);
    return (u & 0x7f800000u) == 0 ? std::bit_cast<float>(u & 0x80000000u) : x;
}
RAC1_PPCF_INLINE bool special(float r) { return !g_twin || (std::bit_cast<uint32_t>(r) & 0x7f800000u) == 0x7f800000u; }
inline bool on() { return g_twin; }
RAC1_PPCF_INLINE bool special3(float a, float b, float c) { return special(a) || special(b) || special(c); }
RAC1_PPCF_INLINE bool special4(float a, float b, float c, float d) { return special(a) || special(b) || special(c) || special(d); }
RAC1_PPCF_INLINE float sel(float t, float a, float b) { return t >= 0.0f ? a : b; }
RAC1_PPCF_INLINE float div_near(float a, float b) {
    const unsigned csr = _mm_getcsr();
    __m128 q = _mm_set_ss(a);
    _mm_setcsr(csr & ~0x6000u);
    __asm__ volatile("divss %1,%0" : "+x"(q) : "x"(b));
    _mm_setcsr(csr);
    return _mm_cvtss_f32(q);
}
template <bool Near>
RAC1_PPCF_INLINE float sqrt_pos(float a) {
    const unsigned csr = _mm_getcsr();
    float r;
    if (Near) _mm_setcsr(csr & ~0x6000u);
    __asm__ volatile("sqrtss %1,%0" : "=x"(r) : "x"(a));
    if (Near) _mm_setcsr(csr);
    return r;
}
RAC1_PPCF_INLINE float sqrt_abs(float v) {
    const float x = daz(__builtin_fabsf(v));
    return x > 0.0f ? sqrt_pos<false>(x) : x;
}
template <int O>
RAC1_PPCF_INLINE float lane(float a, float b, float c) {
    a = daz(a), b = daz(b);
    if constexpr (O == kPsAdd) return a + b;
    else if constexpr (O == kPsSub) return a - b;
    else if constexpr (O == kPsMul) return a * b;
    else if constexpr (O == kPsMadd) return daz(c) + a * b;
    else return daz(c) - a * b;
}
template <int O, int M>
RAC1_PPCF_INLINE bool lanes(float* d, const float* a, const float* b, const float* c) {
    float r[4];
    for (int i = 0; i < 4; ++i)
        if ((M >> i & 1) != 0) {
            r[i] = lane<O>(a[i], b[i], O >= kPsMadd ? c[i] : 0.0f);
            if (special(r[i])) return false;
        }
    for (int i = 0; i < 4; ++i)
        if ((M >> i & 1) != 0) d[i] = r[i];
    return true;
}
template <int O, int M>
RAC1_PPCF_INLINE bool lanes_bc(float* d, const float* a, float b, const float* c) {
    const float bv[4] = {b, b, b, b};
    return lanes<O, M>(d, a, bv, c);
}
template <int Rows, int M, bool Acc>
RAC1_PPCF_INLINE bool chain(float* d, float* acc, const float* const (&r)[4], const float (&k)[4]) {
    float s[4], l[4];
    for (int i = 0; i < 4; ++i)
        if ((M >> i & 1) != 0) {
            l[i] = daz(r[0][i]) * daz(k[0]);
            for (int j = 1; j < Rows; ++j) {
                s[i] = l[i];
                l[i] = l[i] + daz(r[j][i]) * daz(k[j]);
            }
            if (special(l[i])) return false;
        }
    for (int i = 0; i < 4; ++i)
        if (Acc && (M >> i & 1) != 0) acc[i] = s[i];
    for (int i = 0; i < 4; ++i)
        if ((M >> i & 1) != 0) d[i] = l[i];
    return true;
}
template <int M, bool Acc = true>
RAC1_PPCF_INLINE bool rotate(float* d, float* acc, const float* r0, const float* r1, const float* r2, const float* p) {
    return chain<3, M, Acc>(d, acc, {r0, r1, r2, nullptr}, {p[0], p[1], p[2], 0.0f});
}
template <int M, bool Acc = true>
RAC1_PPCF_INLINE bool transform(float* d, float* acc, const float* r0, const float* r1, const float* r2, const float* r3, const float* p, float w) {
    return chain<4, M, Acc>(d, acc, {r0, r1, r2, r3}, {p[0], p[1], p[2], w});
}
template <int O>
RAC1_PPCF_INLINE bool three(float* d, const float* a, const float* b) {
    const uint32_t w = std::bit_cast<uint32_t>(a[3]);
    if (!lanes<O, 7>(d, a, b, nullptr)) return false;
    d[3] = std::bit_cast<float>(w);
    return true;
}
template <int O>
RAC1_PPCF_INLINE bool three_bc(float* d, const float* a, float b) {
    const float bv[4] = {b, b, b, b};
    return three<O>(d, a, bv);
}
RAC1_PPCF_INLINE float dot3(const float* a, const float* b) {
    return (daz(a[0]) * daz(b[0]) + daz(a[1]) * daz(b[1])) + daz(a[2]) * daz(b[2]);
}
}  // namespace rac1::ppcf
#endif

#endif  // RAC1_PPCF
#endif
