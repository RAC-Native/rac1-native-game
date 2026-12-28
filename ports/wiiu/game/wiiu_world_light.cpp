// The static lighting of the level's ties (0x297728) and shrubs (0x288908) by paired singles, in place of the transliterations
// (world_lighting.cpp) and their VU0 micro programs, which stay the reference and take what these cannot. The linker gives every caller
// of world_tie_lighting / world_shrub_lighting the __wrap_ ones at the end of this file (CMakeLists.txt).
//
// An instance's vertices (a tie's 64, each a normal and a base colour of 1:5:5:5; a shrub's 24, one base colour for all) are lit by the
// two directional lights of its light set - or of two sets blended - and by the point lights that hold it (the nibbles of its bounds'
// halfword 0x1e) summed into a third, the directions taken into the object's own axes by its matrix. Per vertex i = n . dir, the larger
// of i and its back factor's share, the base + colour * i for each light, at most 243: the low bytes of 65536 + c / 128. A shot or an
// explosion has the instances around it made again every frame, up to 64 of each kind (overlay_entry.cpp relight_flagged), and the four-lane
// forms took some 250 us an instance on the console.
//
// The same operations in the same order, each product rounded on its own (nothing fused), so the same words. What they take as given is
// tested first: no operand a denormal or with exponent 255. An instance with one, or with a lane that went below its form's first float,
// is made by the transliteration in its place. The VU0's registers end as the routines leave them: settle() runs the last instance's last two
// steps on the micro program itself.
//
// RAC1_WIIU_STEP_FAST as for the step's other functions (step_fast.h): 0 the transliterations, 1 these, 2 both, compared.
// orig: (host)
#include <game/math/ppc_float.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/step_fast.h>
#include <game/ovl/vu0_macro.h>
#include <game/ovl/vu0_regs.h>
#include <game/ovl/world_lighting.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>

#include <bit>
#include <cstdint>

extern "C" {
void __real__ZN4rac118world_tie_lightingEj(unsigned int list);
void __real__ZN4rac120world_shrub_lightingEj(unsigned int list);
}

namespace rac1 {
namespace {

constexpr uint32_t MAGIC = 0x47800000u;  // 65536.0f: + n is the float whose low byte is n (the colours' form)

// orig: (host) what the loop reads of an instance: pairs of floats, in the order it loads them. A colour's lanes as a colour word's bytes lie
// in memory (w z, y x; w is 0: the routines take the back factors out of it)
struct Look {
    float ax[2], ay[2], az[2];  // the set's two lights along the object's x, y and z
    float pyx[2], pzb[2];       // the point lights' sum: along y and x; along z, and its back factor
    float back[2];              // the two lights' back factors
    float c1wz[2], c1yx[2], c2wz[2], c2yx[2], c3wz[2], c3yx[2];
    float unit[2], top[2];      // 65536; the most a colour may be, 243 / 128
};
static_assert(sizeof(Look) == 14 * 8);

// orig: (host) the loop's two quantized forms while it lives: GQR2 bytes of 1/128 (a colour's), GQR5 halfwords of 1/32768 (a normal's)
class Quantized {
public:
    Quantized() {
        __asm__ volatile("mfspr %0,898\n\tmfspr %1,901\n\tmtspr 898,%2\n\tmtspr 901,%3" : "=&r"(g2_), "=&r"(g5_) : "r"(0x07040704u), "r"(0x0f070f07u));
    }
    ~Quantized() { __asm__ volatile("mtspr 898,%0\n\tmtspr 901,%1" : : "r"(g2_), "r"(g5_)); }
    Quantized(const Quantized&) = delete;
    Quantized& operator=(const Quantized&) = delete;

private:
    uint32_t g2_, g5_;
};

// orig: (host) `twos` times two vertices: normals of four halfwords at `nrm` (as words of the EE's memory: y before x), base colours as RGBA8
// words at `base`, a colour word each at `out`. False: a lane went below its form's first float (its low byte is then no colour's)
inline bool light(const uint32_t* nrm, const uint32_t* base, uint32_t twos, const Look& k, uint32_t* out) {
    float bad;
    __asm__ volatile(
        "mtctr %[n]\n\t"
        "psq_l 14,0(%[k]),0,0\n\t"
        "psq_l 15,8(%[k]),0,0\n\t"
        "psq_l 16,16(%[k]),0,0\n\t"
        "psq_l 17,24(%[k]),0,0\n\t"
        "psq_l 18,32(%[k]),0,0\n\t"
        "psq_l 19,40(%[k]),0,0\n\t"
        "psq_l 20,48(%[k]),0,0\n\t"
        "psq_l 21,56(%[k]),0,0\n\t"
        "psq_l 22,64(%[k]),0,0\n\t"
        "psq_l 23,72(%[k]),0,0\n\t"
        "psq_l 24,80(%[k]),0,0\n\t"
        "psq_l 25,88(%[k]),0,0\n\t"
        "psq_l 26,96(%[k]),0,0\n\t"
        "psq_l 27,104(%[k]),0,0\n\t"
        "ps_sub 28,27,27\n\t"        // (0: no lane below so far; one a vertex of the two)
        "ps_sub 31,27,27\n"
        "0:\n\t"
        "psq_l 0,0(%[r]),0,5\n\t"    // y x
        "psq_l 1,6(%[r]),1,5\n\t"    // z
        "psq_l 8,8(%[r]),0,5\n\t"
        "ps_muls1 2,14,0\n\t"
        "psq_l 9,14(%[r]),1,5\n\t"
        "ps_muls1 10,14,8\n\t"
        "addi %[r],%[r],16\n\t"
        "ps_muls0 3,15,0\n\t"
        "ps_muls0 11,15,8\n\t"
        "ps_muls0 4,16,1\n\t"
        "ps_muls0 12,16,9\n\t"
        "ps_add 2,2,3\n\t"
        "ps_add 10,10,11\n\t"
        "ps_mul 5,17,0\n\t"          // (the third light's y and x products side by side)
        "psq_l 0,0(%[b]),0,2\n\t"    // the base's w z
        "ps_mul 13,17,8\n\t"
        "psq_l 8,4(%[b]),0,2\n\t"
        "ps_muls0 6,18,1\n\t"
        "psq_l 1,2(%[b]),0,2\n\t"    // y x
        "ps_muls0 29,18,9\n\t"
        "psq_l 9,6(%[b]),0,2\n\t"
        "ps_add 2,2,4\n\t"           // i1 i2
        "addi %[b],%[b],8\n\t"
        "ps_add 10,10,12\n\t"
        "ps_sum0 5,5,5,5\n\t"
        "ps_sum0 13,13,13,13\n\t"
        "ps_mul 3,2,19\n\t"
        "ps_mul 11,10,19\n\t"
        "ps_add 5,5,6\n\t"           // i3
        "ps_add 13,13,29\n\t"
        "ps_sub 4,2,3\n\t"
        "ps_sub 12,10,11\n\t"
        "ps_muls1 6,5,18\n\t"
        "ps_muls1 29,13,18\n\t"
        "ps_sel 2,4,2,3\n\t"
        "ps_sel 10,12,10,11\n\t"
        "ps_sub 7,5,6\n\t"
        "ps_sub 30,13,29\n\t"
        "ps_add 0,0,26\n\t"
        "ps_add 8,8,26\n\t"
        "ps_sel 5,7,5,6\n\t"
        "ps_sel 13,30,13,29\n\t"
        "ps_muls0 3,20,2\n\t"
        "ps_muls0 11,20,10\n\t"
        "ps_muls0 4,21,2\n\t"
        "ps_muls0 12,21,10\n\t"
        "ps_add 1,1,26\n\t"
        "ps_add 9,9,26\n\t"
        "ps_add 0,0,3\n\t"
        "ps_add 8,8,11\n\t"
        "ps_add 1,1,4\n\t"
        "ps_add 9,9,12\n\t"
        "ps_muls1 6,22,2\n\t"
        "ps_muls1 29,22,10\n\t"
        "ps_muls1 7,23,2\n\t"
        "ps_muls1 30,23,10\n\t"
        "ps_add 0,0,6\n\t"
        "ps_add 8,8,29\n\t"
        "ps_add 1,1,7\n\t"
        "ps_add 9,9,30\n\t"
        "ps_muls0 3,24,5\n\t"
        "ps_muls0 11,24,13\n\t"
        "ps_muls0 4,25,5\n\t"
        "ps_muls0 12,25,13\n\t"
        "ps_add 0,0,3\n\t"
        "ps_add 8,8,11\n\t"
        "ps_add 1,1,4\n\t"
        "ps_add 9,9,12\n\t"
        "ps_sub 0,0,26\n\t"
        "ps_sub 8,8,26\n\t"
        "ps_sub 1,1,26\n\t"
        "ps_sub 9,9,26\n\t"
        "ps_sub 3,27,0\n\t"
        "ps_sub 11,27,8\n\t"
        "ps_sub 4,27,1\n\t"
        "ps_sub 12,27,9\n\t"
        "ps_sel 0,3,0,27\n\t"
        "ps_sel 8,11,8,27\n\t"
        "ps_sel 1,4,1,27\n\t"
        "ps_sel 9,12,9,27\n\t"
        "ps_sel 5,0,1,0\n\t"         // (below 0 where either pair is)
        "psq_st 0,0(%[o]),0,2\n\t"
        "ps_sel 13,8,9,8\n\t"
        "psq_st 1,2(%[o]),0,2\n\t"
        "ps_sel 28,5,28,26\n\t"
        "psq_st 8,4(%[o]),0,2\n\t"
        "ps_sel 31,13,31,26\n\t"
        "psq_st 9,6(%[o]),0,2\n\t"
        "addi %[o],%[o],8\n\t"
        "bdnz 0b\n\t"
        "ps_add 28,28,31\n\t"
        "ps_sum0 28,28,28,28\n\t"
        "stfs 28,0(%[z])"
        : [r] "+b"(nrm), [b] "+b"(base), [o] "+b"(out)
        : [n] "r"(twos), [k] "b"(&k), [z] "b"(&bad)
        : "ctr", "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "fr14", "fr15", "fr16", "fr17", "fr18", "fr19",
          "fr20", "fr21", "fr22", "fr23", "fr24", "fr25", "fr26", "fr27", "fr28", "fr29", "fr30", "fr31", "memory");
    return bad == 0.0f;
}

// orig: (host) not 0: one of `n` words is a denormal or has exponent 255
[[gnu::always_inline]] inline uint32_t odd(const uint32_t* w, int n) {
    uint32_t f = 0;
    for (int i = 0; i < n; ++i) {
        const uint32_t m = w[i] & 0x7fffffffu;
        f |= (m + 0x00800000u) | (m == 0 ? 0u : m - 0x00800000u);
    }
    return f & 0x80000000u;
}
// orig: (host) `bytes` of the EE's memory at `a` as its words (nullptr: not there whole, or not on a word)
[[gnu::always_inline]] inline const uint32_t* words(uint32_t a, uint32_t bytes) {
    return (a & 3u) == 0 && ee_is_valid_addr(a, bytes) ? static_cast<const uint32_t*>(ee_ram_ptr_read(a)) : nullptr;
}
[[gnu::always_inline]] inline const float* floats(const uint32_t* w) { return reinterpret_cast<const float*>(w); }

// orig: (host) the micro programs the routines call are in the VU0's memory (0xb0 instructions, the ELF's at 0x00100af0)
bool program_in() {
    const auto& mm = vu0::global().micro;
    const uint32_t* const w = words(0x00100af0u, 0xb0 * 8);
    if (w == nullptr || mm.size() < 0xb0) return false;
    uint32_t d = 0;
    for (uint32_t i = 0; i < 0xb0; ++i) d |= (static_cast<uint32_t>(mm[i]) ^ w[2 * i]) | (static_cast<uint32_t>(mm[i] >> 32) ^ w[2 * i + 1]);
    return d == 0;
}

template <bool Shrub>
struct Lighting {
    static constexpr uint32_t kVertices = Shrub ? 24 : 64;

    // the tables, read once a list
    uint32_t bounds = lwu(Shrub ? OV(0x00160494u) : OV(0x00160fc0u));       // 0x20 bytes an instance
    uint32_t data = lwu(Shrub ? OV(0x0016049cu) : OV(0x00160fc8u));         // 0x40 bytes (its matrix), a tie's with its colours: 0x1c0
    uint32_t colours = Shrub ? lwu(OV(0x001604a0u)) : 0;                    // 0x60 bytes, a shrub's
    uint32_t classes = Shrub ? OV(0x001bc030u) : OV(0x001c5800u);
    uint32_t sets = OV(0x0017fec0u), points = OV(0x001802c0u);

    // the instance made last, for settle()
    Look k;
    float q = vu0::global().st.q;
    uint32_t inst = 0, normals = 0, packed = 0;
    bool made = false;

    // orig: (helper) two directions' lengths, their quotients: d *= 1 / sqrt(|d|^2), the root and the quotient chopped as the VU's
    [[gnu::always_inline]] bool unit(float (&d)[3]) {
        const float s = (d[0] * d[0] + d[1] * d[1]) + d[2] * d[2];
        if (s == 0.0f) return false;
        q = vu0m::vrsqrt(1.0f, s);
        d[0] *= q, d[1] *= q, d[2] *= q;
        return true;
    }

    // one instance; false: nothing but its colours written, the transliteration has to make it
    bool instance(uint32_t index) {
        const uint32_t e = bounds + (index << 5);
        const uint32_t* const b = words(e, 0x20);
        if (b == nullptr || odd(b, 3) != 0) return false;
        const float q0 = q;
        const uint32_t set = b[7] & 0xffffu, holds = b[7] >> 16;

        // the light set, or two blended (a shrub's back factors, its colours' w, only added up)
        float c1[4], d1[3], c2[4], d2[3];
        {
            const uint32_t* const sa = words(sets + ((set & 0xfu) << 6), 0x40);
            if (sa == nullptr || odd(sa, 16) != 0) return false;
            const float* const a = floats(sa);
            if ((set & 0xff00u) == 0) {
                for (int i = 0; i < 4; ++i) c1[i] = a[i], c2[i] = a[8 + i];
                for (int i = 0; i < 3; ++i) d1[i] = a[4 + i], d2[i] = a[12 + i];
            } else {
                const uint32_t* const sb = words(sets + (((set >> 4) & 0xfu) << 6), 0x40);
                if (sb == nullptr || odd(sb, 16) != 0) return false;
                const float* const o = floats(sb);
                const float x = static_cast<float>(static_cast<int32_t>(set >> 8)) * (1.0f / 256.0f), y = 1.0f - x;
                for (int i = 0; i < 3; ++i) {
                    c1[i] = a[i] * y + o[i] * x, d1[i] = a[4 + i] * y + o[4 + i] * x;
                    c2[i] = a[8 + i] * y + o[8 + i] * x, d2[i] = a[12 + i] * y + o[12 + i] * x;
                }
                if constexpr (Shrub) c1[3] = a[3] + o[3], c2[3] = a[11] + o[11];
                else c1[3] = a[3] * y + o[3] * x, c2[3] = a[11] * y + o[11] * x;
                if (!unit(d1) || !unit(d2)) return q = q0, false;
            }
        }

        // the point lights that hold it: each one's colour by its falloff at the instance's centre, their directions added up (and made a unit
        // when there are two or more)
        float p[3] = {0.0f, 0.0f, 0.0f}, c3[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        if (holds != 0xffffu) {
            const float* const c = floats(b);
            int n = 0;
            for (uint32_t m = holds | 0xf0000u; (m & 0xfu) != 0xfu; m >>= 4) {
                const uint32_t* const lw = words(points + ((m & 0xfu) << 5), 0x20);
                if (lw == nullptr || odd(lw, 8) != 0) return q = q0, false;
                const float* const l = floats(lw);
                const float v[3] = {c[0] - l[4], c[1] - l[5], c[2] - l[6]};
                const float d2l = (v[0] * v[0] + v[1] * v[1]) + v[2] * v[2], r2 = l[7] * l[7];
                const float in = r2 - d2l;
                if (in == 0.0f || d2l == 0.0f || l[7] == 0.0f) return q = q0, false;
                const float d = vu0m::vsqrt(d2l);
                q = d;
                if (in < 0.0f) continue;
                const float f = 1.0f - vu0m::div(1.0f, l[7]) * d;
                q = vu0m::div(1.0f, d);
                for (int i = 0; i < 3; ++i) p[i] = v[i] * q + p[i];
                for (int i = 0; i < 4; ++i) c3[i] = c3[i] + l[i] * f;
                ++n;
            }
            if (n >= 2 && !unit(p)) return q = q0, false;
        }

        // the matrix's rows (a tie's by their fourth word, a shrub's made units), the directions into the object's axes
        const uint32_t at = data + index * (Shrub ? 0x40u : 0x1c0u);
        const uint32_t* const mw = words(at, Shrub ? 0x40u : 0x1c0u);
        if (mw == nullptr || odd(mw, 3) != 0 || odd(mw + 4, 3) != 0 || odd(mw + 8, 3) != 0) return q = q0, false;
        if (!Shrub && (odd(mw + 3, 1) != 0 || odd(mw + 7, 1) != 0 || odd(mw + 11, 1) != 0)) return q = q0, false;
        float ax[3][3];  // (an axis's share of light 1, light 2, the third)
        for (int r = 0; r < 3; ++r) {
            const float* const m = floats(mw) + 4 * r;
            float s = m[3];
            if constexpr (Shrub) {
                const float n = (m[0] * m[0] + m[1] * m[1]) + m[2] * m[2];
                if (n == 0.0f) return q = q0, false;
                s = q = vu0m::vrsqrt(1.0f, n);
            }
            const float x = 0.0f - m[0] * s, y = 0.0f - m[1] * s, z = 0.0f - m[2] * s;
            ax[r][0] = 0.0f + ((x * d1[0] + y * d1[1]) + z * d1[2]);
            ax[r][1] = 0.0f + ((x * d2[0] + y * d2[1]) + z * d2[2]);
            ax[r][2] = 0.0f + ((x * p[0] + y * p[1]) + z * p[2]);
        }
        k.ax[0] = ax[0][0], k.ax[1] = ax[0][1];
        k.ay[0] = ax[1][0], k.ay[1] = ax[1][1];
        k.az[0] = ax[2][0], k.az[1] = ax[2][1];
        k.pyx[0] = ax[1][2], k.pyx[1] = ax[0][2];
        k.pzb[0] = ax[2][2], k.pzb[1] = 0.0f + c3[3];
        k.back[0] = 0.0f + c1[3], k.back[1] = 0.0f + c2[3];
        k.c1wz[0] = 0.0f, k.c1wz[1] = c1[2], k.c1yx[0] = c1[1], k.c1yx[1] = c1[0];
        k.c2wz[0] = 0.0f, k.c2wz[1] = c2[2], k.c2yx[0] = c2[1], k.c2yx[1] = c2[0];
        k.c3wz[0] = 0.0f, k.c3wz[1] = c3[2], k.c3yx[0] = c3[1], k.c3yx[1] = c3[0];
        k.unit[0] = k.unit[1] = 65536.0f;
        k.top[0] = k.top[1] = 243.0f / 128.0f;

        // its class's normals, its base colours
        const uint32_t cls = lwu(classes + (((b[6] >> 16) & 0xffu) << 2));
        const uint32_t nrm = lwu(cls + (Shrub ? 0x2cu : 0xcu));
        const uint32_t* const nw = words(nrm, kVertices * 8);
        const uint32_t to = Shrub ? colours + index * 0x60u : at + 0x40u;
        if (nw == nullptr || words(to, kVertices * 4) == nullptr) return q = q0, false;
        uint32_t base[kVertices];
        if constexpr (Shrub) {
            packed = mw[3];
            if (packed >> 24 > 243u) return q = q0, false;  // (the routine bounds x, y and z only)
            for (uint32_t& w : base) w = packed;
        } else {
            const uint32_t* const h = mw + 0x140 / 4;
            for (uint32_t i = 0; i < kVertices / 2; ++i) {  // (two halfwords a word, the first the low one)
                const uint32_t v = h[i];
                base[2 * i] = (v & 0x1fu) << 3 | (v & 0x3e0u) << 6 | (v & 0x7c00u) << 9 | (v & 0x8000u) << 16;
                base[2 * i + 1] = ((v >> 13) & 0xf8u) | ((v >> 10) & 0xf800u) | ((v >> 7) & 0xf80000u) | (v & 0x80000000u);
            }
        }
        if (!light(nw, base, kVertices / 2, k, static_cast<uint32_t*>(ee_ram_ptr_write(to, kVertices * 4)))) return q = q0, false;
        if ((b[6] >> 24) != 0) sb(e + 0x1b, 0);
        inst = at, normals = nrm, made = true;
        return true;
    }

    // orig: (helper) a VF register's lanes: four floats; a normal's four halfwords; a base colour's four floats
    static void lanes(int r, float x, float y, float z, float w) {
        VUVector& v = vu0::global().st.vf[static_cast<size_t>(r)];
        v.u[0] = std::bit_cast<uint32_t>(x), v.u[1] = std::bit_cast<uint32_t>(y), v.u[2] = std::bit_cast<uint32_t>(z), v.u[3] = std::bit_cast<uint32_t>(w);
    }
    static void normal(int r, uint32_t a) {
        VUVector& v = vu0::global().st.vf[static_cast<size_t>(r)];
        for (uint32_t i = 0; i < 4; ++i) v.u[i] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(lhu(a + 2 * i))));
    }
    static void base5(int r, uint32_t a) {
        const uint32_t c = lhu(a);
        VUVector& v = vu0::global().st.vf[static_cast<size_t>(r)];
        v.u[0] = MAGIC + ((c & 0x1fu) << 3), v.u[1] = MAGIC + (((c >> 5) & 0x1fu) << 3), v.u[2] = MAGIC + (((c >> 10) & 0x1fu) << 3);
        v.u[3] = MAGIC + ((c & 0x8000u) != 0 ? 0x80u : 0u);
    }

    // the registers as the routine leaves them after the last instance: its lights, then its last two steps of four vertices (the second past
    // its last vertex, what lies there read as the routine reads it), each by the micro program
    void settle() {
        VUState& s = vu0::global().st;
        for (int i = 0; i < 4; ++i) s.vf[21].u[i] = lwu(OV(0x0015fb40u) + 4 * i);
        lanes(24, k.ax[0], k.ax[1], k.pyx[1], 0.0f);
        lanes(25, k.ay[0], k.ay[1], k.pyx[0], 0.0f);
        lanes(26, k.az[0], k.az[1], k.pzb[0], 0.0f);
        lanes(27, k.c1yx[1], k.c1yx[0], k.c1wz[1], 0.0f);
        lanes(28, k.c2yx[1], k.c2yx[0], k.c2wz[1], 0.0f);
        lanes(29, k.c3yx[1], k.c3yx[0], k.c3wz[1], 0.0f);
        s.vf[30].u[0] = std::bit_cast<uint32_t>(k.back[0]), s.vf[30].u[1] = std::bit_cast<uint32_t>(k.back[1]), s.vf[30].u[2] = std::bit_cast<uint32_t>(k.pzb[1]);
        s.q = q;
        if constexpr (Shrub)
            for (int i = 0; i < 4; ++i) s.vf[31].u[i] = MAGIC + ((packed >> (8 * i)) & 0xffu);
        for (int step = 0; step < 2; ++step) {
            const uint32_t v = kVertices - 4 + 4 * static_cast<uint32_t>(step);
            const int to = step == 0 ? 5 : 1;
            for (uint32_t i = 0; i < 4; ++i) {
                normal(to + static_cast<int>(i), normals + 8 * (v + i));
                if constexpr (!Shrub) base5(to + 8 + static_cast<int>(i), inst + 0x140u + 2 * (v + i));
            }
            vu0::call(Shrub ? (step == 0 ? 0x2c : 0x00) : (step == 0 ? 0x84 : 0x58));
        }
    }

    // the list, an instance after the other; `before` the transliteration
    void list(uint32_t l, void (*before)(unsigned int), stepfast::Check& c) {
        // the caller's s registers' places in the scratchpad (the transliteration's own copies are zero)
        for (uint32_t a = Shrub ? 0x70003fe0u : 0x70003fd8u; a < 0x70004000u; a += 4) sw(a, 0);
        const Quantized gqr;
        for (; lhu(l) != 0xffffu; l += 2) {
            // (the sticky flags a step sets are any of zero and sign: the last two alone could miss one that is not there yet)
            if ((vu0::global().st.statusflag & 0xc0u) == 0xc0u && instance(lhu(l))) continue;
            vu0::global().st.q = q;
            const uint32_t next = lhu(l + 2);
            sh(l + 2, 0xffff);
            before(l);
            sh(l + 2, next);
            q = vu0::global().st.q;
            made = false;
            ++c.other;
        }
        if (made) settle();
    }
};

stepfast::Check g_ties{"the ties' lighting"}, g_shrubs{"the shrubs' lighting"};

template <bool Shrub>
void run(uint32_t list, void (*before)(unsigned int), stepfast::Check& c) {
    const int m = stepfast::mode();
    if (m == 0 || (list & 1u) != 0 || lhu(list) == 0xffffu || vu0::running() || ee_journal_active() || lwu(OV(0x0015fb40u)) != 0x3f800000u || !program_in())
        return before(list);
    const auto now = [&] {
        Lighting<Shrub> l;
        l.list(list, before, c);
    };
    if (m != 2) return now();
    stepfast::State s;
    const Lighting<Shrub> t{};
    for (uint32_t l = list; lhu(l) != 0xffffu; l += 2) {
        const uint32_t i = lhu(l);
        s.add(Shrub ? t.colours + i * 0x60u : t.data + i * 0x1c0u + 0x40u, Shrub ? 0x60u : 0x100u);
        s.add(t.bounds + (i << 5) + 0x18u, 8);
    }
    s.add(0x70003fd0u, 0x30u);
    stepfast::compare(c, s, [&] { before(list); }, now);
}

}  // namespace
}  // namespace rac1

// orig: 0x00297728, 0x00288908 (their transliterations: world_lighting.cpp)
extern "C" void __wrap__ZN4rac118world_tie_lightingEj(unsigned int list) { rac1::run<false>(list, __real__ZN4rac118world_tie_lightingEj, rac1::g_ties); }
extern "C" void __wrap__ZN4rac120world_shrub_lightingEj(unsigned int list) { rac1::run<true>(list, __real__ZN4rac120world_shrub_lightingEj, rac1::g_shrubs); }
