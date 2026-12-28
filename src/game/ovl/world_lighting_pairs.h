// The tfrag lighting's loops by paired singles (world_lighting_tfrag.cpp, RAC1_PPCF: the Wii U, and plain C++ twins in the PC's view
// build): a whole run of vertices in the FPU's registers, where the routine's own form is some thirty four-lane ops a vertex through
// memory. The same operations in the same order, each product rounded on its own, so the same bytes; what they take as given is the
// caller's to check: no operand denormal or with exponent 255 (then no result is either, ppc_float.h), and what light() says itself.
// orig: (host)
#ifndef RAC1_GAME_OVL_WORLD_LIGHTING_PAIRS_H
#define RAC1_GAME_OVL_WORLD_LIGHTING_PAIRS_H

#include <game/math/ppc_float.h>

#if RAC1_PPCF
#include <bit>
#include <cstdint>

namespace rac1::world_hand::pairs {

// orig: (host) a light set as light() takes it: the two lights side by side, the colours in the order of a colour word's bytes in
// memory (w z y x: w is 0, the routine takes the back factors out of it)
struct Lights {
    float dx[2], dy[2], dz[2];  // the directions
    float back[2];              // the back factors
    float c1wz[2], c1yx[2], c2wz[2], c2yx[2];
};
constexpr float kUnit = 65536.0f;  // (the colour floats: 65536 + byte / 128)

#if defined(__WIIU__)
// orig: (host) the loops' two quantized forms while it lives: GQR2 bytes of 1/128 (a colour's), GQR5 halfwords of 1/1024 (a position's)
class Quantized {
public:
    Quantized() {
        __asm__ volatile("mfspr %0,898\n\tmfspr %1,901\n\tmtspr 898,%2\n\tmtspr 901,%3" : "=&r"(g2_), "=&r"(g5_) : "r"(0x07040704u), "r"(0x0a070a07u));
    }
    ~Quantized() { __asm__ volatile("mtspr 898,%0\n\tmtspr 901,%1" : : "r"(g2_), "r"(g5_)); }
    Quantized(const Quantized&) = delete;
    Quantized& operator=(const Quantized&) = delete;

private:
    uint32_t g2_, g5_;
};
#else
struct Quantized {
    Quantized() {}
    ~Quantized() {}
};
#endif

// orig: (host) `n` vertices from `v` (8 bytes each: +2 the normal's two angle bytes, +4 the colour, 1:5:5:5): the normals at `nrm` (a
// quadword each: -(xy of one pair of the table times x of the other), -y of the other, and that y as it is) and the colours as RGBA8 words
// at `base`. Back: the vertices' first words ORed (their low halves the positions' offsets)
inline uint32_t vertices(const uint32_t* v, uint32_t n, const float* angles, float* nrm, uint32_t* base) {
    uint32_t any = 0;
#if defined(__WIIU__)
    uint32_t w, c, a, b, e;
    v -= 2, nrm -= 4, base -= 1;
    __asm__ volatile(
        "mtctr %[n]\n\t"
        "ps_merge00 4,%[zero],%[zero]\n"
        "0:\n\t"
        "lwzu %[w],8(%[v])\n\t"
        "lwz %[c],4(%[v])\n\t"
        "rlwinm %[a],%[w],19,21,28\n\t"
        "rlwinm %[b],%[w],11,21,28\n\t"
        "psq_lx 0,%[t],%[a],0,0\n\t"
        "rlwinm %[e],%[c],3,24,28\n\t"
        "psq_lx 2,%[t],%[b],0,0\n\t"
        "rlwimi %[e],%[c],6,16,20\n\t"
        "or %[any],%[any],%[w]\n\t"
        "rlwimi %[e],%[c],9,8,12\n\t"
        "ps_muls0 0,0,2\n\t"
        "rlwimi %[e],%[c],16,0,0\n\t"
        "ps_sub 3,4,2\n\t"
        "stwu %[e],4(%[o])\n\t"
        "ps_sub 0,4,0\n\t"
        "ps_merge11 3,3,2\n\t"
        "psq_stu 0,16(%[r]),0,0\n\t"
        "psq_st 3,8(%[r]),0,0\n\t"
        "bdnz 0b"
        : [w] "=&r"(w), [c] "=&r"(c), [a] "=&r"(a), [b] "=&r"(b), [e] "=&r"(e), [any] "+r"(any), [v] "+b"(v), [r] "+b"(nrm), [o] "+b"(base)
        : [n] "r"(n), [t] "b"(angles), [zero] "f"(0.0f)
        : "ctr", "fr0", "fr2", "fr3", "fr4", "memory");
#else
    for (uint32_t i = 0; i < n; ++i, v += 2, nrm += 4) {
        const float* const p = angles + ((v[0] >> 16) & 0xffu) * 2;
        const float* const q = angles + (v[0] >> 24) * 2;
        const float x = p[0] * q[0], y = p[1] * q[0], w = q[1];
        nrm[0] = 0.0f - x, nrm[1] = 0.0f - y, nrm[2] = 0.0f - w, nrm[3] = w;
        const uint32_t c = v[1];
        base[i] = (c & 0x1fu) << 3 | (c & 0x3e0u) << 6 | (c & 0x7c00u) << 9 | (c & 0x8000u) << 16;
        any |= v[0];
    }
#endif
    return any;
}

// orig: (host) `n` vertices lit by one set: i = n . dir for both lights ((x + y) + z), the larger of i and its back factor's share, base
// + colour 1 * i1 + colour 2 * i2, at most 255, a colour word each at `out`. False: a lane went below its form's first float (its low byte
// is then no colour's): the words are the caller's to make again
inline bool light(const float* nrm, const uint32_t* base, uint32_t n, const Lights& k, uint32_t* out) {
#if defined(__WIIU__)
    float bad;
    base -= 1, out -= 1;
    __asm__ volatile(
        "mtctr %[n]\n\t"
        "psq_l 14,0(%[k]),0,0\n\t"   // dx
        "psq_l 15,8(%[k]),0,0\n\t"   // dy
        "psq_l 16,16(%[k]),0,0\n\t"  // dz
        "psq_l 17,24(%[k]),0,0\n\t"  // back
        "psq_l 18,32(%[k]),0,0\n\t"  // c1wz
        "psq_l 19,40(%[k]),0,0\n\t"  // c1yx
        "psq_l 20,48(%[k]),0,0\n\t"  // c2wz
        "psq_l 21,56(%[k]),0,0\n\t"  // c2yx
        "ps_merge00 22,%[unit],%[unit]\n\t"
        "ps_merge00 24,%[one],%[one]\n\t"
        "ps_sub 23,24,24\n"          // (0: no lane below so far)
        "0:\n\t"
        "psq_l 0,0(%[r]),0,0\n\t"
        "psq_l 6,4(%[b]),0,2\n\t"    // w z
        "ps_muls0 2,14,0\n\t"
        "psq_l 7,6(%[b]),0,2\n\t"    // y x
        "ps_muls1 3,15,0\n\t"
        "psq_l 4,8(%[r]),0,0\n\t"
        "ps_add 6,6,22\n\t"
        "addi %[r],%[r],16\n\t"
        "ps_muls0 4,16,4\n\t"
        "addi %[b],%[b],4\n\t"
        "ps_add 2,2,3\n\t"
        "ps_add 7,7,22\n\t"
        "ps_add 2,2,4\n\t"           // i1 i2
        "ps_mul 3,2,17\n\t"
        "ps_sub 5,2,3\n\t"
        "ps_sel 2,5,2,3\n\t"
        "ps_muls0 8,18,2\n\t"
        "ps_muls0 9,19,2\n\t"
        "ps_muls1 10,20,2\n\t"
        "ps_muls1 11,21,2\n\t"
        "ps_add 6,6,8\n\t"
        "ps_add 7,7,9\n\t"
        "ps_add 6,6,10\n\t"
        "ps_add 7,7,11\n\t"
        "ps_sub 6,6,22\n\t"
        "ps_sub 7,7,22\n\t"
        "ps_sel 23,6,23,24\n\t"
        "psq_stu 6,4(%[o]),0,2\n\t"
        "ps_sel 23,7,23,24\n\t"
        "psq_st 7,2(%[o]),0,2\n\t"
        "bdnz 0b\n\t"
        "ps_sum0 %[bad],23,23,23"
        : [bad] "=f"(bad), [r] "+b"(nrm), [b] "+b"(base), [o] "+b"(out)
        : [n] "r"(n), [k] "b"(&k), [unit] "f"(kUnit), [one] "f"(1.0f)
        : "ctr", "fr0", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr14", "fr15", "fr16", "fr17", "fr18", "fr19", "fr20", "fr21",
          "fr22", "fr23", "fr24", "memory");
    return bad == 0.0f;
#else
    bool ok = true;
    for (uint32_t i = 0; i < n; ++i, nrm += 4) {
        float s[2];
        for (int l = 0; l < 2; ++l) {
            const float d = (k.dx[l] * nrm[0] + k.dy[l] * nrm[1]) + k.dz[l] * nrm[2];
            const float b = d * k.back[l];
            s[l] = ppcf::sel(d - b, d, b);
        }
        const float* const c1[2] = {k.c1wz, k.c1yx};
        const float* const c2[2] = {k.c2wz, k.c2yx};
        uint32_t w = 0;
        for (int j = 0; j < 4; ++j) {  // (w z y x, from the word's top byte)
            const float o = static_cast<float>((base[i] >> (24 - 8 * j)) & 0xffu) * (1.0f / 128.0f);
            const float r = ((o + kUnit) + c1[j >> 1][j & 1] * s[0]) + c2[j >> 1][j & 1] * s[1];
            const float u = (r - kUnit) * 128.0f;
            if (!(u >= 0.0f)) ok = false;
            w = w << 8 | (u >= 255.0f ? 255u : u >= 0.0f ? static_cast<uint32_t>(u) : 0u);  // (the quantized store: saturated)
        }
        out[i] = w;
    }
    return ok;
#endif
}

// orig: (host) `n` vertices against a point light's sphere: each one's position (three halfwords of 1/1024 at `data` + the low half of its first
// word, a multiple of 4) + `offset` - `centre` as y, x, z and the square of its length, four floats a vertex at `d`
inline void distances(const uint32_t* v, uint32_t n, const uint32_t* data, const float (&offset)[3], const float (&centre)[3], float* d) {
#if defined(__WIIU__)
    uint32_t w;
    const float oyx[2] = {offset[1], offset[0]}, cyx[2] = {centre[1], centre[0]};
    v -= 2, d -= 4;
    __asm__ volatile(
        "mtctr %[n]\n\t"
        "psq_l 8,0(%[oyx]),0,0\n\t"
        "psq_l 9,0(%[cyx]),0,0\n"
        "0:\n\t"
        "lwzu %[w],8(%[v])\n\t"
        "clrlwi %[w],%[w],16\n\t"
        "psq_lx 0,%[p],%[w],0,5\n\t"  // y x
        "psq_lx 2,%[q],%[w],1,5\n\t"  // z
        "ps_add 0,0,8\n\t"
        "fadds 2,2,%[oz]\n\t"
        "ps_sub 0,0,9\n\t"
        "fsubs 2,2,%[cz]\n\t"
        "ps_mul 3,0,0\n\t"
        "fmuls 4,2,2\n\t"
        "psq_stu 0,16(%[d]),0,0\n\t"
        "ps_sum0 3,3,3,3\n\t"
        "stfs 2,8(%[d])\n\t"
        "fadds 3,3,4\n\t"
        "stfs 3,12(%[d])\n\t"
        "bdnz 0b"
        : [w] "=&b"(w), [v] "+b"(v), [d] "+b"(d)
        : [n] "r"(n), [p] "b"(data), [q] "b"(reinterpret_cast<const uint8_t*>(data) + 6), [oyx] "b"(oyx), [cyx] "b"(cyx), [oz] "f"(offset[2]),
          [cz] "f"(centre[2]), "m"(oyx), "m"(cyx)
        : "ctr", "fr0", "fr2", "fr3", "fr4", "fr8", "fr9", "memory");
#else
    for (uint32_t i = 0; i < n; ++i, v += 2, d += 4) {
        const uint32_t* const p = data + ((v[0] & 0xffffu) >> 2);
        const int16_t h[3] = {static_cast<int16_t>(p[0]), static_cast<int16_t>(p[0] >> 16), static_cast<int16_t>(p[1])};
        float r[3];
        for (int l = 0; l < 3; ++l) r[l] = (static_cast<float>(h[l]) * (1.0f / 1024.0f) + offset[l]) - centre[l];
        d[0] = r[1], d[1] = r[0], d[2] = r[2];
        d[3] = (r[0] * r[0] + r[1] * r[1]) + r[2] * r[2];
    }
#endif
}

#if defined(__WIIU__)
// orig: (host) the same with the positions at any even offset (three halfwords each, packed: every other one starts in the middle of a
// word): each halfword loaded alone, from its place in the EE's words
inline void distances_packed(const uint32_t* v, uint32_t n, const uint32_t* data, const float (&offset)[3], const float (&centre)[3], float* d) {
    uint32_t w, x, y, z;
    const float oyx[2] = {offset[1], offset[0]}, cyx[2] = {centre[1], centre[0]};
    v -= 2, d -= 4;
    __asm__ volatile(
        "mtctr %[n]\n\t"
        "psq_l 8,0(%[oyx]),0,0\n\t"
        "psq_l 9,0(%[cyx]),0,0\n"
        "0:\n\t"
        "lwzu %[w],8(%[v])\n\t"
        "clrlwi %[w],%[w],16\n\t"
        "addi %[y],%[w],2\n\t"
        "xori %[x],%[w],2\n\t"
        "addi %[z],%[w],4\n\t"
        "xori %[y],%[y],2\n\t"
        "psq_lx 3,%[p],%[x],1,5\n\t"  // x
        "xori %[z],%[z],2\n\t"
        "psq_lx 0,%[p],%[y],1,5\n\t"  // y
        "psq_lx 2,%[p],%[z],1,5\n\t"  // z
        "ps_merge00 0,0,3\n\t"
        "fadds 2,2,%[oz]\n\t"
        "ps_add 0,0,8\n\t"
        "fsubs 2,2,%[cz]\n\t"
        "ps_sub 0,0,9\n\t"
        "fmuls 4,2,2\n\t"
        "stfs 2,24(%[d])\n\t"
        "ps_mul 3,0,0\n\t"
        "psq_stu 0,16(%[d]),0,0\n\t"
        "ps_sum0 3,3,3,3\n\t"
        "fadds 3,3,4\n\t"
        "stfs 3,12(%[d])\n\t"
        "bdnz 0b"
        : [w] "=&b"(w), [x] "=&b"(x), [y] "=&b"(y), [z] "=&b"(z), [v] "+b"(v), [d] "+b"(d)
        : [n] "r"(n), [p] "b"(data), [oyx] "b"(oyx), [cyx] "b"(cyx), [oz] "f"(offset[2]), [cz] "f"(centre[2]), "m"(oyx), "m"(cyx)
        : "ctr", "fr0", "fr2", "fr3", "fr4", "fr8", "fr9", "memory");
}
#endif

// orig: (host) a word of memory as an operand of these loops: a denormal the signed zero; `bad`'s sign bit set by one with exponent 255
RAC1_PPCF_INLINE float plain(uint32_t w, uint32_t& bad) {
    const uint32_t e = w & 0x7f800000u;
    bad |= e + 0x00800000u;
    return std::bit_cast<float>(e == 0 ? w & 0x80000000u : w);
}

// orig: (host) a light set (16 words: colour 1 with its back factor, direction 1, colour 2, direction 2) as light() takes it; false: a word
// with exponent 255
inline bool make(Lights& k, const uint32_t* s) {
    uint32_t bad = 0;
    k.dx[0] = plain(s[4], bad), k.dy[0] = plain(s[5], bad), k.dz[0] = plain(s[6], bad);
    k.dx[1] = plain(s[12], bad), k.dy[1] = plain(s[13], bad), k.dz[1] = plain(s[14], bad);
    k.back[0] = 0.0f + plain(s[3], bad), k.back[1] = 0.0f + plain(s[11], bad);
    k.c1wz[0] = 0.0f, k.c1wz[1] = plain(s[2], bad), k.c1yx[0] = plain(s[1], bad), k.c1yx[1] = plain(s[0], bad);
    k.c2wz[0] = 0.0f, k.c2wz[1] = plain(s[10], bad), k.c2yx[0] = plain(s[9], bad), k.c2yx[1] = plain(s[8], bad);
    return (bad & 0x80000000u) == 0;
}

// orig: (host) two sets blended, `x` (0 .. 1, in 256ths) of `b` and the rest of `a`, the directions normalised again: d * (1 / sqrt(|d|^2)),
// the root and the quotient chopped as the VU's; false: a direction of no length
inline bool blend(Lights& k, const Lights& a, const Lights& b, float x) {
    const float y = 1.0f - x;
    const float* const p = a.dx;
    const float* const q = b.dx;
    float* const r = k.dx;
    static_assert(sizeof(Lights) == 16 * sizeof(float));
    for (int i = 0; i < 16; ++i) r[i] = p[i] * y + q[i] * x;
    for (int l = 0; l < 2; ++l) {
        const float s = (k.dx[l] * k.dx[l] + k.dy[l] * k.dy[l]) + k.dz[l] * k.dz[l];
        if (s == 0.0f) return false;
        const float t = 1.0f / ppcf::sqrt_pos<false>(s);
        k.dx[l] *= t, k.dy[l] *= t, k.dz[l] *= t;
    }
    k.back[0] = 0.0f + k.back[0], k.back[1] = 0.0f + k.back[1];
    return true;
}

}  // namespace rac1::world_hand::pairs

#endif  // RAC1_PPCF
#endif
