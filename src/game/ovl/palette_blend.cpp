// orig: (host) see palette_blend.h
#include <game/ovl/palette_blend.h>

#include <game/ovl/ee_regs.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/vu0_macro.h>
#include <game/ovl/vu0_regs.h>

#include <cstdlib>
#if defined(__WIIU__)
#include <algorithm>
#include <cstdint>
#endif

namespace rac1 {

namespace {
// orig: (host) RAC1_PERF_PALETTE_BLEND=0: the loop as transliterated (A/B)
bool enabled() {
    static const bool on = [] {
        const char* e = std::getenv("RAC1_PERF_PALETTE_BLEND");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
#if defined(__WIIU__)
}
// RAC1_PALETTE_BLEND_DIRECT (default 1; 0 for A/B): the texels read and written through one host pointer each, without the
// clamps, when they cannot change anything (direct_ok)
bool direct_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC1_PALETTE_BLEND_DIRECT");
        return e == nullptr || std::atoi(e) != 0;
    }();
    return on;
}
// the three streams in RAM (the PS2's 32 MB), word aligned, the texels written not over the indices (the loop reads a group's
// indices before writing it: an overlap would need that order)
bool direct_ok(uint32_t a0, uint32_t a1, uint32_t a3, uint32_t groups) {
    constexpr uint32_t kTop = 0x02000000u;
    const uint32_t nw = groups * 16, ni = groups * 4;
    if (((a0 | a1 | a3) & 3u) != 0 || groups > (kTop >> 4)) return false;
    if (a0 == 0 || a1 == 0 || a3 == 0 || a0 > kTop - nw || a1 > kTop - ni || a3 > kTop - ni) return false;
    const auto apart = [](uint32_t x, uint32_t nx, uint32_t y, uint32_t ny) { return x + nx <= y || y + ny <= x; };
    return apart(a0, nw, a1, ni) && apart(a0, nw, a3, ni);
}
// a palette's products (VMULbc, the VU's rules) into `m`; back: the largest one's bits as an unsigned word (a negative one: above
// every positive one)
uint32_t products(float (*m)[4], const float* p, float c) {
    uint32_t top = 0;
    for (int i = 0; i < 256; ++i) {
        if (!ppcf::lanes_bc<ppcf::kPsMul, 15>(m[i], p + i * 4, c, nullptr))
            for (int l = 0; l < 4; ++l) m[i][l] = vuc(vuc(p[i * 4 + l]) * c);
        for (int l = 0; l < 4; ++l) top = std::max(top, f2u(m[i][l]));
    }
    return top;
}
// the texels by paired singles, every sum known to be in 0 .. < 256: its truncation is then the byte store's own conversion (GQR2:
// u8). (Host-order words: the index byte of the PS2's address a1 + t is the word's bits 8t .. 8t + 7, the texel's lane l its byte l.)
// A line of texels is made in the cache, not read from memory first
void blend_paired(uint32_t* out, const uint32_t* xa, const uint32_t* xb, uint32_t groups, const float (*ma)[4], const float (*mb)[4]) {
    uint32_t gqr;
    __asm__ volatile("mfspr %0,898\n\tmtspr 898,%1" : "=&r"(gqr) : "r"(0x00040004u));
    const char* const ta = reinterpret_cast<const char*>(ma);
    const char* const tb = reinterpret_cast<const char*>(mb);
    const auto texel = [&](uint32_t* o, uint32_t ra, uint32_t rb) __attribute__((always_inline)) {
        __asm__ volatile(
            "psq_l 0,0(%1),0,0\n\tpsq_l 11,0(%2),0,0\n\tpsq_l 12,8(%1),0,0\n\tpsq_l 13,8(%2),0,0\n\t"
            "ps_add 0,0,11\n\tps_add 12,12,13\n\tps_merge10 0,0,0\n\tps_merge10 12,12,12\n\t"
            "psq_st 12,0(%0),0,2\n\tpsq_st 0,2(%0),0,2"
            : : "b"(o), "b"(ta + ra), "b"(tb + rb) : "fr0", "fr11", "fr12", "fr13", "memory");
    };
    for (uint32_t g = 0; g < groups; ++g, out += 4) {
        const uint32_t a = xa[g], b = xb[g];
        if ((reinterpret_cast<uintptr_t>(out) & 31u) == 0 && g + 1 < groups) __asm__ volatile("dcbz 0,%0" : : "r"(out) : "memory");
        texel(out, (a << 4) & 0xff0u, (b << 4) & 0xff0u);
        texel(out + 1, (a >> 4) & 0xff0u, (b >> 4) & 0xff0u);
        texel(out + 2, (a >> 12) & 0xff0u, (b >> 12) & 0xff0u);
        texel(out + 3, (a >> 20) & 0xff0u, (b >> 20) & 0xff0u);
    }
    __asm__ volatile("mtspr 898,%0" : : "r"(gqr));
#endif
}
}  // namespace

// orig: (host) see palette_blend.h
bool palette_blend_loop(uint32_t a0, uint32_t a1, uint32_t a3, uint32_t t1, uint32_t* v0) {
    const uint32_t groups = t1 >> 2;
    if (!enabled() || groups == 0) return false;
    eer::vmacro();
    vu0m::Vf* vf = vu0m::vf();
    // the two palettes' products (VMULbc: the operands and the product clamped by the VU rules), once per entry: the texels'
    // indices pick them (a byte: 256 entries each)
    const float wa = vf[31].v[3], wb = vf[31].v[0];
    const float* pa = static_cast<const float*>(ee_ram_ptr_read(0x70000000u));
    const float* pb = static_cast<const float*>(ee_ram_ptr_read(0x70002000u));
    thread_local float ma[256][4], mb[256][4];
    const float ca = vuc(wa), cb = vuc(wb);
#if defined(__WIIU__)
    const uint32_t ta = products(ma, pa, ca), tb = products(mb, pb, cb);
    bool direct = direct_on() && direct_ok(a0, a1, a3, groups) && ta < 0x43800000u && tb < 0x43800000u && u2f(ta) + u2f(tb) < 256.0f;
#else
    for (int i = 0; i < 256; ++i)
        for (int l = 0; l < 4; ++l) {
            ma[i][l] = vuc(vuc(pa[i * 4 + l]) * ca);
            mb[i][l] = vuc(vuc(pb[i * 4 + l]) * cb);
        }
#endif
    uint32_t w[4] = {};
    int ia[4] = {}, ib[4] = {};
    float s[4][4] = {};
#if defined(__WIIU__)
    if (direct) {
        const uint32_t* const xa = static_cast<const uint32_t*>(ee_ram_ptr_read(a1));
        const uint32_t* const xb = static_cast<const uint32_t*>(ee_ram_ptr_read(a3));
        uint32_t* const out = static_cast<uint32_t*>(ee_ram_ptr_write(a0, groups * 16));
        blend_paired(out, xa, xb, groups, ma, mb);
        // the last group again for the registers below
        const uint32_t wa4 = xa[groups - 1], wb4 = xb[groups - 1];
        for (int t = 0; t < 4; ++t) {
            ia[t] = static_cast<int>((wa4 >> (8 * t)) & 0xffu);
            ib[t] = static_cast<int>((wb4 >> (8 * t)) & 0xffu);
            for (int l = 0; l < 4; ++l) s[t][l] = vuc(ma[ia[t]][l] + mb[ib[t]][l]);
        }
        w[0] = out[(groups - 1) * 4];
    }
    for (uint32_t g = 0; g < groups && !direct; ++g) {
#else
    for (uint32_t g = 0; g < groups; ++g) {
#endif
        // (a group's eight indices read before its four words are written, as the loop does)
        for (int t = 0; t < 4; ++t) {
            ia[t] = static_cast<int>(lbu(a1 + static_cast<uint32_t>(t)));
            ib[t] = static_cast<int>(lbu(a3 + static_cast<uint32_t>(t)));
        }
        for (int t = 0; t < 4; ++t) {
            uint32_t word = 0;
            for (int l = 0; l < 4; ++l) {
                s[t][l] = vuc(ma[ia[t]][l] + mb[ib[t]][l]);
                word |= (vu0m::ftoi(s[t][l], 1.0f) & 0xffu) << (8 * l);
            }
            w[t] = word;
        }
        for (int t = 0; t < 4; ++t) sw(a0 + static_cast<uint32_t>(t) * 4, w[t]);
        a0 += 0x10;
        a1 += 4;
        a3 += 4;
    }
    // the VU0 registers as the loop leaves them: vf2 / vf4 / vf6 / vf8 the last group's integers, vf3 / vf5 / vf7 / vf9 its
    // second palette's products
    for (int t = 0; t < 4; ++t)
        for (int l = 0; l < 4; ++l) {
            vf[2 + 2 * t].v[l] = vu0m::bits(vu0m::ftoi(s[t][l], 1.0f));
            vf[3 + 2 * t].v[l] = mb[ib[t]][l];
        }
    *v0 = w[0];
    return true;
}

}  // namespace rac1
