// Ported overlay code: the particles' draw (see particles_draw.h). Hand-written assembly: its VU0
// macro ops are computed with the VU float rules (operands and results: denormals signed zero,
// Inf / NaN the signed largest float), its scratchpad DMA transfers done at their kick.
//
// The particle record (0x40 bytes, pool *(0x16016c), highest slot *(0x160174)): +0 the type,
// +1 the flags (negative: free; bits 0-1 the shape: 0 a sprite turned by the angle +8, 1 a
// sprite of size +0xc turned in the FPU, 2 a line +0x10 to +0x20, 3 a streak +0x10 to +0x20 of
// width +0x1c; bit 0x20 drawn last frame; bit 0 not drawn closer than its size), +2 the
// texture (TEX0 table 0x1b1a80), +3 written to the packet, +4 the colour (and +0xc the end's,
// shapes 2 / 3), +7 / +0xf the alpha, +8 the angle (256 steps, sine table 0x166880), +9 the
// depth range (high nibble the far end, low the near end), +0xc the size, +0x10 the position.
#include <bit>
#include <game/ovl/particles_draw.h>

#include <game/camera/cameras.h>
#include <game/enhance/packet_rings.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/render/mrp_particles.h>
#if defined(__WIIU__) || defined(RAC1_WIIU_VIEW_PC)
#include <game/ovl/vu0_macro.h>
#endif
#if defined(__WIIU__)
#include <game/ovl/particle_marks.h>
#include <game/ovl/step_fast.h>
#include <game/render/mrp_chain.h>
#include <ports/wiiu/game/wiiu_three.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#endif

namespace rac1 {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)

void (*g_particles_observer)(uint32_t list, uint32_t count) = nullptr;  // orig: (host)
#endif

namespace {

constexpr uint32_t SPR = 0x70000000u;

// orig: (helper) a VU float register (the four lanes as the VU sees them)
struct Vf {
    float v[4];
};
// orig: (helper) LQC2
Vf ldv(uint32_t a) {
    Vf r;
    for (int i = 0; i < 4; ++i) r.v[i] = lwc1(a + 4 * static_cast<uint32_t>(i));
    return r;
}
// orig: (helper) SQC2
void stv(uint32_t a, const Vf& r) {
    for (int i = 0; i < 4; ++i) swc1(a + 4 * static_cast<uint32_t>(i), r.v[i]);
}
// orig: (helper) the VU0 float ops (operands and results by the VU rules)
#if RAC1_PPCF
RAC1_HOT_INLINE float vmul(float a, float b) { return vu0m::mul(a, b); }  // (one test each: ppc_float.h)
RAC1_HOT_INLINE float vadd(float a, float b) { return vu0m::add(a, b); }
RAC1_HOT_INLINE float vsub(float a, float b) { return vu0m::sub(a, b); }
RAC1_HOT_INLINE float vmadd(float acc, float a, float b) { return vu0m::madd(acc, a, b); }
RAC1_HOT_INLINE float vmsub(float acc, float a, float b) { return vu0m::msub(acc, a, b); }
#else
float vmul(float a, float b) { return vuc(vuc(a) * vuc(b)); }
float vadd(float a, float b) { return vuc(vuc(a) + vuc(b)); }
float vsub(float a, float b) { return vuc(vuc(a) - vuc(b)); }
float vmadd(float acc, float a, float b) { return vuc(vuc(acc) + vuc(a) * vuc(b)); }
float vmsub(float acc, float a, float b) { return vuc(vuc(acc) - vuc(a) * vuc(b)); }
#endif
// orig: (helper) VFTOI12: x 4096 truncated, saturating
int32_t ftoi12(float f) {
    f *= 4096.0f;
    const uint32_t u = f2u(f);
    if ((u & 0x7f800000u) >= 0x4f000000u) return (u & 0x80000000u) != 0 ? INT32_MIN : INT32_MAX;
    return static_cast<int32_t>(f);
}
// orig: (helper) VCLIPW.xyz: the six outside bits of `p` against |w| shifted into the clip flags
void clipw(uint32_t& clip, const Vf& p, float w) {
    const uint32_t wu = f2u(w);
    const int32_t lim = (wu & 0x7f800000u) != 0 ? static_cast<int32_t>(wu & 0x7fffffffu) : 0x007fffff;
    clip <<= 6;
    for (int i = 0; i < 3; ++i) {
        const uint32_t u = f2u(p.v[i]);
        if (static_cast<int32_t>(u) > lim) clip |= 1u << (2 * i);
        if (static_cast<int32_t>(u ^ 0x80000000u) > lim) clip |= 2u << (2 * i);
    }
    clip &= 0xffffff;
}
// orig: (helper) VDIV / VRSQRT Q (by zero: the signed largest float, 0 / 0 for the root a signed 0)
float vdiv(float s, float t) {
    const float a = vuc(s), b = vuc(t);
    if (b == 0.0f) return u2f(((f2u(s) ^ f2u(t)) & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu);
    return vuc(a / b);
}
// orig: (helper) VRSQRT Q = s / sqrt(|t|)
float vrsqrt(float s, float t) {
    const float a = vuc(s), b = vuc(t);
    if (b == 0.0f) {
        const bool neg = ((f2u(s) ^ f2u(t)) & 0x80000000u) != 0;
        if (a != 0.0f) return u2f(neg ? 0xff7fffffu : 0x7f7fffffu);
        return u2f(neg ? 0x80000000u : 0u);
    }
#if RAC1_PPCF
    return a / ppcf::sqrt_pos<false>(__builtin_fabsf(b));
#else
    return vuc(a / std::sqrt(std::fabs(b)));
#endif
}
// orig: (helper) the view rotation rows vf29..vf31 applied to xyz (VMULAx / VMADDAy / VMADDz)
Vf rotate(const Vf r[3], const Vf& p, float w) {
    Vf o;
#if RAC1_PPCF
    float acc[4];
    if (ppcf::rotate<7, false>(o.v, acc, r[0].v, r[1].v, r[2].v, p.v)) {
        o.v[3] = w;
        return o;
    }
#endif
    for (int i = 0; i < 3; ++i) o.v[i] = vmadd(vmadd(vmul(r[0].v[i], p.v[0]), r[1].v[i], p.v[1]), r[2].v[i], p.v[2]);
    o.v[3] = w;
    return o;
}
// orig: (helper) the projection rows vf20..vf23: xyzw = row0 x + row1 y + row2 z + row3
Vf project(const Vf r[4], const Vf& p) {
    Vf o;
    for (int i = 0; i < 4; ++i) o.v[i] = vmadd(vmadd(vmadd(vmul(r[0].v[i], p.v[0]), r[1].v[i], p.v[1]), r[2].v[i], p.v[2]), r[3].v[i], 1.0f);
    return o;
}
// orig: (helper) PEXTLB + PEXTLH with zero: the colour's four bytes as four words
void colour_words(uint32_t a, uint32_t rgba) {
    for (uint32_t i = 0; i < 4; ++i) sw(a + 4 * i, (rgba >> (8 * i)) & 0xff);
}
int32_t min32(int32_t a, int32_t b) { return a < b ? a : b; }  // PMINW on sign-extended words

// The scratchpad's TEX0 entry of an unresolved texture (bit 63 clear) given its place in the
// GS memory: an upload record at 0x16cd80 (+0 the image >> 4, +4 its low nibble, +6 / +0xe the
// GS blocks of the palette and the image, +8 the high word >> 4, +0xc 0x505), the GS memory
// pointer 0x15ee74 (s0) advanced past palette and image, the TEX0 built on the template vf20.
// orig: 0x0026888c
void particle_texture_alloc(uint64_t& t0, uint64_t& t0_hi, uint32_t t1, uint32_t& s0, uint32_t& s1, uint32_t& s2, uint64_t vf20_lo,
                            uint64_t vf20_hi) {
    uint32_t a2 = static_cast<uint32_t>(t0) >> 4;
    uint32_t a3 = static_cast<uint32_t>(t0) & 0xf;
    uint64_t a1 = t0 >> 36;
    sw(s2, a2);
    t0 = vf20_lo;
    t0_hi = vf20_hi;
    sw(s2 + 8, static_cast<uint32_t>(a1));
    sh(s2 + 0xc, 0x505);
    sh(s2 + 4, a3);
    a3 <<= 8;
    const uint32_t step = 0x400 - a3;
    a2 = s0 >> 8;
    sh(s2 + 6, a2);
    const uint64_t cpsm = static_cast<uint64_t>(a3) << 43;
    s0 += step;
    t0 |= static_cast<uint64_t>(a2) << 37;
    a2 = s0 >> 8;
    t0 |= a2;
    sh(s2 + 0xe, a2);
    s2 += 0x10;
    s1 += 1;
    s0 += 0x400;
    t0 |= cpsm;
    sd(t1 + 0x3000, t0);
}

}  // namespace

// orig: 0x00267c98
#if defined(__WIIU__)
static void particles_draw_vu0() {  // (the form before the console's own, below: particles_draw)
#else
void particles_draw() {
#endif
    mrp_particles_note_begin();
    uint32_t t8 = lwu(OV(0x0016016c));
    int32_t t9 = lw(OV(0x00160174));
    const int32_t s3 = lw(OV(0x0016017c));
    const Vf cam = std::bit_cast<Vf>(camera_view().position.value());
    const Vf rot[3] = {ldv(OV(0x00166c80)), ldv(OV(0x00166c90)), ldv(OV(0x00166ca0))};
    Vf proj[4] = {ldv(OV(0x00166d40)), ldv(OV(0x00166d50)), ldv(OV(0x00166d60)), ldv(OV(0x00166d70))};
    Vf scr = ldv(OV(0x0016cc00));         // vf24
    const Vf vf26 = ldv(OV(0x0016caf0));  // vf26
    const Vf vf27 = ldv(OV(0x0016cc20));  // vf27
    const Vf vf25 = ldv(OV(0x001607e0));  // vf25
    for (int r = 0; r < 3; ++r)
        for (float& f : proj[r].v) f = vmul(f, 1024.0f);
    scr.v[0] = vmul(scr.v[0], 0.9375f);
    scr.v[1] = vmul(scr.v[1], 0.9375f);
    t9 += 1;
    if (t9 == 0) return;
    uint32_t t2 = SPR + 0x3800, t3 = SPR + 0x1000;
    const uint32_t t4 = SPR + 0x3000;
    uint32_t t5 = SPR + 0x0800;
    uint32_t clip = 0;
    // phase 1: the first 32 records in, the depth buckets cleared
    spr_dma_to(0, t8, 0x80);
    t8 += 0x800;
    for (uint32_t a = t4; a < t4 + 0x800; a += 0x10) {
        sd(a, 0);
        sd(a + 8, 0);
    }
    while (t9 != 0) {
        const uint32_t v0 = t5 & ~0x7ffu;
        int32_t t6 = t9 - 0x20;
        if (t6 < 0) t6 = 0;
        t5 = v0 ^ 0x800;
        if (t6 != 0) {  // the next 32 into the other half while this one is culled
            spr_dma_to(v0, t8, 0x80);
            t8 += 0x800;
        }
        t5 -= 0x40;
        while (t9 != t6) {
            const Vf pos = ldv(t5 + 0x50);
            const uint32_t size = lwu(t5 + 0x4c);
            t5 += 0x40;
            const int32_t t1 = static_cast<int8_t>(lbu(t5 + 1));
            t9 -= 1;
            if (t1 < 0) continue;
            Vf vf2 = {{vsub(pos.v[0], cam.v[0]), vsub(pos.v[1], cam.v[1]), vsub(pos.v[2], cam.v[2]), 0.0f}};
            const int32_t t0 = t1 & 0xdf;
            bool drawn = false;
            int32_t z12 = 0;
            if ((t1 & 2) == 0) {
                // a sprite or a line: the centre, inside the view widened by the size
                const float sx = vmul(vf25.v[0], u2f(size));
                vf2 = rotate(rot, vf2, vf2.v[3]);
                const uint32_t a2 = lbu(t5 + 9);
                const float w4x = vmul(vf27.v[0], sx), w4y = vmul(vf27.v[1], sx);
                const int32_t far = min32(static_cast<int32_t>((a2 & 0xf0) << 13), s3);
                const int32_t r12 = ftoi12(sx);
                const int32_t near = static_cast<int32_t>((a2 & 0xf) << 10);
                z12 = ftoi12(vf2.v[2]);
                float ax = u2f(f2u(vf2.v[0]) & 0x7fffffffu), ay = u2f(f2u(vf2.v[1]) & 0x7fffffffu);
                const float e5x = vmul(vf26.v[0], vf2.v[2]), e5y = vmul(vf26.v[1], vf2.v[2]);
                ax = vsub(ax, w4x);
                ay = vsub(ay, w4y);
                ax = vsub(e5x, ax);
                ay = vsub(e5y, ay);
                const int64_t z = z12;
                if (z - near > 0 && z - far < 0 && !((z - r12 < 0x100) && (t1 & 1) != 0) &&
                    (f2u(ay) & 0x80000000u) == 0 && (f2u(ax) & 0x80000000u) == 0)
                    drawn = true;
            } else {
                // a streak: both ends inside the frustum, the middle's depth
                Vf vf4 = ldv(t5 + 0x20);
                const uint32_t a0b = lbu(t5 + 9);
                for (int i = 0; i < 3; ++i) vf4.v[i] = vsub(vf4.v[i], cam.v[i]);
                const Vf vf1 = project(proj, vf2);
                const Vf vf3 = project(proj, vf4);
                Vf mid;
                for (int i = 0; i < 4; ++i) mid.v[i] = vmadd(vmul(vf2.v[i], vf25.v[2]), vf4.v[i], vf25.v[2]);
                clipw(clip, vf1, vf1.v[3]);
                clipw(clip, vf3, vf3.v[3]);
                Vf s1 = vf1, s3v = vf3;
                for (int i = 0; i < 2; ++i) {
                    s1.v[i] = vmul(vf1.v[i], scr.v[i]);
                    s3v.v[i] = vmul(vf3.v[i], scr.v[i]);
                }
                mid = rotate(rot, mid, mid.v[3]);
                const uint32_t first = clip;
                clipw(clip, s1, s1.v[3]);
                clipw(clip, s3v, s3v.v[3]);
                if ((first & 0xfff) == 0) {
                    z12 = ftoi12(mid.v[2]);
                    const int32_t far = min32(static_cast<int32_t>((a0b & 0xf0) << 13), s3);
                    const int32_t near = static_cast<int32_t>((a0b & 0xf) << 10);
                    const uint32_t both = (clip & 0x3f) & (clip >> 6);
                    if (both == 0 && z12 - near > 0 && z12 - far < 0) drawn = true;
                }
            }
            if (drawn) {  // into the bucket of its depth (z >> 10, at most 0x3ff)
                const uint32_t b = t4 + (static_cast<uint32_t>(min32(z12 >> 10, 0x3ff)) << 1);
                const uint32_t head = lhu(b);
                sh(b, t3);
                sh(t3, static_cast<uint32_t>(t9));
                sh(t3 + 2, head);
                t3 += 4;
            } else if (t0 != t1 && (t2 & 0x4000) == 0) {  // not drawn now: its "drawn" flag cleared
                sh(t2, static_cast<uint32_t>(t9));
                sh(t2 + 2, static_cast<uint32_t>(t0));
                t2 += 4;
            }
        }
    }
    // phase 2: the flags cleared, the buckets far to near into a list of indices
    const uint32_t pool = lwu(OV(0x0016016c));
    const int32_t last = lw(OV(0x00160174));
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    for (uint32_t k = SPR + 0x3800; k != t2; k += 4) {
#else
    for (uint32_t k = SPR + 0x3800; k != t2; k += 4)
#endif
#if defined(__WIIU__)
        if (static_cast<uint32_t>((last - lhu(k)) << 6) + pool < g_particle_marks.end) continue;  // (not this drawing's to change: particle_marks.h)
#endif
        sb(static_cast<uint32_t>((last - lhu(k)) << 6) + pool + 1, lhu(k + 2));
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    }
#endif
    uint32_t list = SPR;
    for (uint32_t b = SPR + 0x37fe;;) {  // (bucket 0 is read but not drawn)
        const uint32_t head = lhu(b);
        b -= 2;
        if (b == SPR + 0x2ffe) break;
        if (head == 0) continue;
        for (uint32_t n = head | SPR; n != SPR;) {
            const uint32_t idx = lhu(n);
            n = lhu(n + 2) + SPR;
            sh(list, static_cast<uint32_t>(last - static_cast<int32_t>(idx)));
            list += 2;
        }
    }
    sh(list, 0);
    const uint32_t end = list;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (g_particles_observer != nullptr) g_particles_observer(SPR, (end - SPR) / 2);  // (host)
#endif
    uint32_t t6 = SPR;
    t8 = SPR + 0x1000;
    if (t6 == end) return;
    // phase 3: the packets, 0x800-byte chunks through the scratchpad to the packet buffer
    uint32_t ring = lwu(OV(0x001611c0));
    const uint32_t base = lwu(OV(0x0016016c));
    uint32_t s1 = lwu(OV(0x0015f418)), s0 = lwu(0x0015ee74);
    uint32_t s2 = OV(0x0016cd80) + (s1 << 4);
    const uint32_t vf17 = OV(0x001607a0), vf18 = OV(0x001607b0), vf19 = OV(0x001607c0);
    const uint64_t vf20_lo = ld(OV(0x001607d0)), vf20_hi = ld(OV(0x001607d8));
    const float f4 = vf25.v[0];
    spr_dma_to(0x3000, OV(0x001b1a80), 0x40);  // the TEX0 of the particle textures
    spr_dma_to(0x3400, OV(0x00166880), 0x40);  // the sine table
    // the chunk of the VU1 program (REF to it), its constants (the view, the screen) and its tags
    sd(t8, 0);
    sd(t8 + 8, 0);
    sw(t8 + 4, 0x00101080);
    sw(t8, 0x30000000);
    ring += 0x10;
    sh(t8, lwu(0x00101070));
    t8 += 0x10;
    lq_sq(t8, OV(0x00160780));
    lq_sq(t8 + 0x70, OV(0x00160790));
    lq_sq(t8 + 0x50, OV(0x0016cc50));
    lq_sq(t8 + 0x60, OV(0x0016cbe0));
    for (uint32_t r = 0; r < 4; ++r) {
        Vf m = ldv(OV(0x00166cc0) + 0x10 * r);
        if (r < 3)
            for (float& f : m.v) f = vmul(f, 1024.0f);
        stv(t8 + 0x10 + 0x10 * r, m);
    }
    t8 += 0x80;
    ring += 0x80;
    auto flush = [&ring, &t8] {  // the chunk out (fromSPR), the other half next
        const uint32_t used = t8 & 0x7ff;
        t8 -= used;
        spr_dma_from(ring - used, t8, used >> 4);
        t8 ^= 0x800;
    };
    flush();
    t8 += 0x10;
    ring += 0x10;
    uint32_t verts = 0;
    uint32_t t5n = (static_cast<uint32_t>(lhu(t6)) << 6) + base;
    for (;;) {
        const uint32_t v0 = lbu(t5n + 1);
        if (t6 == end) break;
        if (static_cast<int32_t>(lwu(OV(0x0015f5f8)) - ring) < 0x6000) break;  // (host: a particle less when the buffer is nearly full, never a write past its end)
        const uint32_t p = t5n;
        Vf vf1 = ldv(p + 0x10);
        t6 += 2;
        const uint32_t shape = v0 & 3;
        t5n = (static_cast<uint32_t>(lhu(t6)) << 6) + base;
        for (int i = 0; i < 3; ++i) vf1.v[i] = vsub(vf1.v[i], cam.v[i]);
        auto mark = [p, v0] {
#if defined(__WIIU__)
            if (p < g_particle_marks.end) return;
#endif
            if (v0 != (v0 | 0x20)) sb(p + 1, v0 | 0x20);
        };
        // the fade by the depth range: min((far - z) >> 4, z - near, 0x1000)
        auto fade = [s3](uint32_t a9, int32_t z) {
            const int32_t near = static_cast<int32_t>((a9 & 0xf) << 10);
            const int32_t far = min32(static_cast<int32_t>((a9 & 0xf0) << 13), s3);
            int32_t f = static_cast<int32_t>(static_cast<uint32_t>(far - z) >> 4);
            f = min32(f, z - near);
            return min32(f, 0x1000);
        };
        auto texture = [&](uint32_t tex, uint64_t& hi) {
            const uint32_t t1 = (tex << 3) + SPR;
            uint64_t t0 = ld(t1 + 0x3000);
            hi = 0;
            if (static_cast<int64_t>(t0) >= 0) particle_texture_alloc(t0, hi, t1, s0, s1, s2, vf20_lo, vf20_hi);
            mrp_particles_note_tex(tex, t0);  // (host: the texture's GS address this frame, for the ambient particles; no state)
            return t0;
        };
        uint32_t step = 0x40, nverts = 4;
        if (shape == 0) {
            const uint32_t tex = lbu(p + 2), ang = lbu(p + 8) << 2;
            const uint32_t rgba = lwu(p + 4);
            Vf vf3 = ldv(p);
            const uint32_t a9 = lbu(p + 9);
            Vf vf2 = rotate(rot, vf1, 0.0f);
            vf3.v[3] = vmul(vf3.v[3], vf25.v[3]);
            const int32_t z = ftoi12(vf2.v[2]);
            vf2.v[2] = vadd(vf2.v[2], vf25.v[2]);
            const float cs = lwc1(SPR + 0x3400 + ((ang + 0x300) & 0x3ff)), sn = lwc1(SPR + 0x3400 + ang);
            const float q = vdiv(vf3.v[3], vf2.v[2]);
            mark();
            stv(t8, vf1);
            colour_words(t8 + 0x10, rgba);
            sw(t8 + 0xc, 0);
            const int32_t f = fade(a9, z);
            const int64_t prod = static_cast<int64_t>(f) * static_cast<int64_t>(lbu(p + 7));
            uint64_t hi = 0;
            const uint64_t t0 = texture(tex, hi);
            sd(t8 + 0x30, t0);
            sd(t8 + 0x38, hi);
            swc1(t8 + 0x20, vmul(sn, q));
            swc1(t8 + 0x24, vmul(cs, q));
            sd(t8 + 0x28, lbu(p + 3));
            sw(t8 + 0x1c, static_cast<uint32_t>(prod) >> 12);
        } else if (shape == 1) {
            const uint32_t tex = lbu(p + 2), ang = lbu(p + 8) << 2;
            const uint32_t rgba = lwu(p + 4);
            const float size = fpu_mul(lwc1(p + 0xc), f4);
            Vf vf2 = rotate(rot, vf1, 0.0f);
            const uint32_t a9 = lbu(p + 9);
            const int32_t z = ftoi12(vf2.v[2]);
            const float sn = lwc1(SPR + 0x3400 + ang), cs = lwc1(SPR + 0x3400 + ((ang + 0x300) & 0x3ff));
            stv(t8, vf1);
            colour_words(t8 + 0x10, rgba);
            mark();
            swc1(t8 + 0x20, fpu_mul(sn, size));
            const int32_t f = fade(a9, z);
            swc1(t8 + 0x24, fpu_mul(cs, size));
            sw(t8 + 0xc, 1);
            const int64_t prod = static_cast<int64_t>(f) * static_cast<int64_t>(lbu(p + 7));
            uint64_t hi = 0;
            const uint64_t t0 = texture(tex, hi);
            sd(t8 + 0x30, t0);
            sd(t8 + 0x38, hi);
            sd(t8 + 0x28, lbu(p + 3));
            sw(t8 + 0x1c, static_cast<uint32_t>(prod) >> 12);
        } else if (shape == 2) {  // a line, untextured: the two ends and their colours
            const uint32_t rgba = lwu(p + 4), rgba2 = lwu(p + 0xc);
            Vf vf2 = ldv(p + 0x20);
            for (int i = 0; i < 3; ++i) vf2.v[i] = vsub(vf2.v[i], cam.v[i]);
            stv(t8, vf1);
            colour_words(t8 + 0x10, rgba);
            colour_words(t8 + 0x30, rgba2);
            stv(t8 + 0x20, vf2);
            sw(t8 + 0xc, 0xffffffffu);
            mark();
            sw(t8 + 0x2c, 0);
        } else {  // a streak: the ends, the width across the view (dir x middle) / |dir x middle|
            const uint32_t rgba = lwu(p + 4), rgba2 = lwu(p + 0xc);
            Vf vf2 = ldv(p + 0x20);
            for (int i = 0; i < 3; ++i) vf2.v[i] = vsub(vf2.v[i], cam.v[i]);
            const uint32_t tex = lbu(p + 2), al = lbu(p + 7), al2 = lbu(p + 0xf), a9 = lbu(p + 9);
            Vf mid, dir, cr;
            for (int i = 0; i < 3; ++i) {
                mid.v[i] = vmadd(vmul(vf1.v[i], vf25.v[2]), vf2.v[i], vf25.v[2]);
                dir.v[i] = vsub(vf2.v[i], vf1.v[i]);
            }
            cr.v[0] = vmsub(vmul(dir.v[1], mid.v[2]), mid.v[1], dir.v[2]);
            cr.v[1] = vmsub(vmul(dir.v[2], mid.v[0]), mid.v[2], dir.v[0]);
            cr.v[2] = vmsub(vmul(dir.v[0], mid.v[1]), mid.v[0], dir.v[1]);
            const Vf vm = rotate(rot, mid, 0.0f);
            float l2 = vadd(vmul(cr.v[0], cr.v[0]), vmul(cr.v[1], cr.v[1]));
            l2 = vmadd(l2, 1.0f, vmul(cr.v[2], cr.v[2]));
            const int32_t z = ftoi12(vm.v[2]);
            colour_words(t8 + 0x30, rgba);
            colour_words(t8 + 0x40, rgba2);
            const float q = vrsqrt(vf1.v[3], l2);
            stv(t8, vf1);
            stv(t8 + 0x10, vf2);
            mark();
            const int32_t f = fade(a9, z);
            sw(t8 + 0xc, 0xfffffffeu);
            sd(t8 + 0x58, lbu(p + 3));
            uint64_t hi = 0;
            const uint64_t t0 = texture(tex, hi);
            sd(t8 + 0x50, t0);
            sw(t8 + 0x20, f2u(vmul(cr.v[0], q)));
            sw(t8 + 0x24, f2u(vmul(cr.v[1], q)));
            sw(t8 + 0x28, f2u(vmul(cr.v[2], q)));
            sw(t8 + 0x3c, static_cast<uint32_t>(f) * al >> 12);
            sw(t8 + 0x4c, static_cast<uint32_t>(f) * al2 >> 12);
            sw(t8 + 0x2c, 0);
            step = 0x60;
            nverts = 6;
        }
        const uint32_t at = t8 & 0x700;
        ring += step;
        t8 += step;
        verts += nverts;
        if (at != 0x700) continue;
        // the chunk full: MSCALF at its end, its CNT tag + UNPACK and the vertex count in front
        lq_sq(t8, vf18);
        t8 += 0x10;
        ring += 0x10;
        const uint32_t used = t8 & 0x7ff;
        const uint32_t head = t8 - used;
        lq_sq(head, vf17);
        sh(head, (used >> 4) - 1);
        sb(head + 0xe, (used >> 4) - 2);
        sw(head + 0x3c, verts);
        verts = 0;
        flush();
        t8 += 0x10;
        ring += 0x10;
    }
    if (verts != 0) {
        const uint32_t used = t8 & 0x7ff;
        lq_sq(t8, vf18);
        const uint32_t head = t8 - used;
        t8 += 0x10;
        ring += 0x10;
        sw(head + 0x3c, verts);
        lq_sq(head, vf17);
        sh(head, used >> 4);
        sb(head + 0xe, (used >> 4) - 1);
        t8 += 0x10;
        ring += 0x10;
    }
    lq_sq(t8 - 0x10, vf19);
    flush();
    sw(0x0015ee74, s0);
    sw(OV(0x0015f418), s1);
    sw(OV(0x001611c0), ring);
}

#if defined(__WIIU__)
// The same draw in the console's own terms (step_fast.h): the records read where they are, not through the scratchpad, whose two last
// blocks are copied at the end as the original leaves them; plain floats in the thread's mode, one test of all the values read (an exponent
// of 255 anywhere: nothing written yet, the form above); the packets written through pointers, in the scratchpad's halves as the original
// writes them, and copied out into cache lines made there.
namespace {

// orig: (host) what the cull and the packets read once a frame, denormals already zero
struct DrawK {
    float cam[3];
    float rot[3][3];  // (the rows' x, y, z)
    float proj[4][4];
    float scr[2];
    float k25[4], k26[2], k27[2];
};
// orig: (host) x 4096 truncated, saturating (the FPU's own conversion saturates as VFTOI12 does)
[[gnu::always_inline]] inline int32_t to12(float f) {
    double t;
    int32_t v;
    __asm__("fctiwz %0,%1" : "=f"(t) : "f"(f * 4096.0f));
    __asm__("stfiwx %1,0,%2" : "=m"(v) : "f"(t), "r"(&v));
    return v;
}
// orig: (host) a float's sign bit is set (a negative number or -0)
[[gnu::always_inline]] inline bool minus(float f) { return f < 0.0f || (f == 0.0f && std::signbit(f)); }

// orig: (host) a streak's cull: its middle's depth (x 4096), or 0 when it is not in the view (no depth drawn is 0: the near end is not below it)
[[gnu::noinline]] int32_t streak_depth(const DrawK& k, const float* f, float& odd) {
    using ppcf::daz;
    const float x = daz(f[4]) - k.cam[0], y = daz(f[5]) - k.cam[1], z = daz(f[6]) - k.cam[2];
    const float ex = daz(f[8]) - k.cam[0], ey = daz(f[9]) - k.cam[1], ez = daz(f[10]) - k.cam[2];
    const float aw = __builtin_fabsf(((k.proj[0][3] * x + k.proj[1][3] * y) + k.proj[2][3] * z) + k.proj[3][3]);
    const float bw = __builtin_fabsf(((k.proj[0][3] * ex + k.proj[1][3] * ey) + k.proj[2][3] * ez) + k.proj[3][3]);
    const float ax = ((k.proj[0][0] * x + k.proj[1][0] * y) + k.proj[2][0] * z) + k.proj[3][0];
    const float bx = ((k.proj[0][0] * ex + k.proj[1][0] * ey) + k.proj[2][0] * ez) + k.proj[3][0];
    odd += (ax - ax) + (bx - bx);
    if (!(__builtin_fabsf(ax) <= aw && __builtin_fabsf(bx) <= bw)) return 0;
    const float ay = ((k.proj[0][1] * x + k.proj[1][1] * y) + k.proj[2][1] * z) + k.proj[3][1];
    const float by = ((k.proj[0][1] * ex + k.proj[1][1] * ey) + k.proj[2][1] * ez) + k.proj[3][1];
    if (!(__builtin_fabsf(ay) <= aw && __builtin_fabsf(by) <= bw)) return 0;
    const float az = ((k.proj[0][2] * x + k.proj[1][2] * y) + k.proj[2][2] * z) + k.proj[3][2];
    const float bz = ((k.proj[0][2] * ex + k.proj[1][2] * ey) + k.proj[2][2] * ez) + k.proj[3][2];
    if (!(__builtin_fabsf(az) <= aw && __builtin_fabsf(bz) <= bw)) return 0;
    // (the screen's own edges: both ends past the same one)
    const float asx = ax * k.scr[0], asy = ay * k.scr[1], bsx = bx * k.scr[0], bsy = by * k.scr[1];
    if ((asx > aw && bsx > bw) || (-asx > aw && -bsx > bw) || (asy > aw && bsy > bw) || (-asy > aw && -bsy > bw)) return 0;
    const float h = k.k25[2];
    const float mx = x * h + ex * h, my = y * h + ey * h, mz = z * h + ez * h;
    return to12((k.rot[0][2] * mx + k.rot[1][2] * my) + k.rot[2][2] * mz);
}

// orig: (host) n quadwords, both ends on 16 bytes, into lines that are not read first
[[gnu::always_inline]] inline void quads_out(uint32_t* d, const uint32_t* s, uint32_t n) {
    stepfast::lines_new(d, n * 16);
    uint32_t* o = d - 2;
    const uint32_t* i = s - 2;
    __asm__ volatile("mtctr %2\n0:\n\tlfd 0,8(%1)\n\tlfdu 13,16(%1)\n\tstfd 0,8(%0)\n\tstfdu 13,16(%0)\n\tbdnz 0b" : "+b"(o), "+b"(i) : "r"(n) : "ctr", "fr0", "fr13", "memory");
}

// orig: (host) the view as the cull and the packets read it; `odd`: a NaN once a value with exponent 255 was read
void view_k(DrawK& k, float& odd) {
    const auto take = [&odd](float v) {
        const float r = ppcf::daz(v);
        odd += r - r;
        return r;
    };
    const Vf cam = std::bit_cast<Vf>(camera_view().position.value());
    const Vf k25 = ldv(OV(0x001607e0)), k26 = ldv(OV(0x0016caf0)), k27 = ldv(OV(0x0016cc20)), scr = ldv(OV(0x0016cc00));
    for (uint32_t i = 0; i < 3; ++i) {
        const Vf r = ldv(OV(0x00166c80) + 16 * i);
        k.cam[i] = take(cam.v[i]);
        for (uint32_t j = 0; j < 3; ++j) k.rot[i][j] = take(r.v[j]);
    }
    for (uint32_t i = 0; i < 4; ++i) {
        const Vf r = ldv(OV(0x00166d40) + 16 * i);
        k.k25[i] = take(k25.v[i]);
        for (uint32_t j = 0; j < 4; ++j) k.proj[i][j] = i < 3 ? take(r.v[j]) * 1024.0f : take(r.v[j]);
    }
    for (uint32_t i = 0; i < 2; ++i) k.k26[i] = take(k26.v[i]), k.k27[i] = take(k27.v[i]), k.scr[i] = take(scr.v[i]) * 0.9375f;
}
// orig: (host) the records [from, to) culled, in the pool's order: (records still to come, bucket) of the drawn, (the same, flags) of those no longer,
// at most `most` of them
struct Culled {
    uint32_t *drawn, *hidden;
    uint32_t nd = 0, nh = 0, most;
    float odd = 0.0f;
};
[[gnu::noinline]] void cull(const DrawK& k, const uint32_t* rec, int32_t last, int32_t s3, uint32_t from, uint32_t to, Culled& out) {
    using ppcf::daz;
    const float cx = k.cam[0], cy = k.cam[1], cz = k.cam[2];
    const float r00 = k.rot[0][0], r01 = k.rot[0][1], r02 = k.rot[0][2], r10 = k.rot[1][0], r11 = k.rot[1][1], r12 = k.rot[1][2];
    const float r20 = k.rot[2][0], r21 = k.rot[2][1], r22 = k.rot[2][2];
    const float k25x = k.k25[0], k26x = k.k26[0], k26y = k.k26[1], k27x = k.k27[0], k27y = k.k27[1];
    uint32_t *const drawn = out.drawn, *const hidden = out.hidden;
    uint32_t nd = 0, nh = 0;
    float odd = 0.0f;
    const uint32_t* r = rec + 16 * from;
    const bool ahead = stepfast::asks(8);
    const int32_t stop = last - static_cast<int32_t>(to);
    for (int32_t t9 = last - static_cast<int32_t>(from); t9 > stop; --t9, r += 16) {
        if (ahead) stepfast::ahead(r + 0x100 / 4);
        const uint32_t w = r[0];
        if ((w & 0x8000u) != 0) continue;  // (free)
        const float* const f = reinterpret_cast<const float*>(r);
        const uint32_t a9 = (r[2] >> 8) & 0xffu;
        const int32_t far = min32(static_cast<int32_t>((a9 & 0xf0u) << 13), s3), near = static_cast<int32_t>((a9 & 0xfu) << 10);
        int32_t z12;
        bool in;
        if ((w & 0x200u) == 0) {
            const float x = daz(f[4]) - cx, y = daz(f[5]) - cy, z = daz(f[6]) - cz;
            const float sx = k25x * daz(f[3]);
            const float vx = (r00 * x + r10 * y) + r20 * z, vy = (r01 * x + r11 * y) + r21 * z, vz = (r02 * x + r12 * y) + r22 * z;
            const float ax = k26x * vz - (__builtin_fabsf(vx) - k27x * sx), ay = k26y * vz - (__builtin_fabsf(vy) - k27y * sx);
            odd += ax - ax;
            z12 = to12(vz);
            in = z12 > near && z12 < far && !minus(ax) && !minus(ay) && ((w & 0x100u) == 0 || static_cast<int64_t>(z12) - to12(sx) >= 0x100);
        } else {
            if ((w & 0x100u) != 0) odd += f[7] - f[7];  // (the width, below)
            z12 = streak_depth(k, f, odd);
            in = z12 > near && z12 < far;
        }
        if (in) drawn[nd++] = static_cast<uint32_t>(t9) | static_cast<uint32_t>(min32(z12 >> 10, 0x3ff)) << 16;
        else if ((w & 0x2000u) != 0 && nh < out.most) hidden[nh++] = static_cast<uint32_t>(t9) | ((w >> 8) & 0x5fu) << 16;
    }
    out.nd = nd, out.nh = nh, out.odd = odd;
}

// ---- the cull beside the game ((2026-12-30) RAC1_WIIU_CULL_ASIDE, default 1) ---------------------------------------------------------------
// Each record is a line of the memory the game's thread waits for: 0.5 ms of a drawn step with the second Veldin's sparks, more than a thousand of
// them. The cull reads the records and the view alone, and both are already what the particles' draw will find when the mobys' begins: the other
// cores take it then, 128 records at a time. Taken at the draw if the view, the pool and the particles are still those it was made for (none
// given or taken back since: g_particle_turns), made there otherwise. =0: always made there; =2 (testing): there too, and compared
constexpr uint32_t kCullPiece = 128;
struct CullAhead {
    DrawK k;
    float odd = 0.0f;
    const uint32_t* rec = nullptr;
    uint32_t pool = 0, turns = 0;
    int32_t last = 0, s3 = 0;
    double rules = 0.0;  // the game's thread's float rules
    uint32_t pieces = 0, done = 0;  // (0: none begun)
    uint32_t begun = 0, taken = 0, compared = 0, differ = 0;
    struct alignas(32) Piece {
        uint32_t drawn[kCullPiece], hidden[kCullPiece];
        uint32_t nd, nh;
        float odd;
    } piece[2048 / kCullPiece];
} g_cull;
int cull_aside() {
    static const int m = std::getenv("RAC1_WIIU_CULL_ASIDE") == nullptr ? 1 : std::atoi(std::getenv("RAC1_WIIU_CULL_ASIDE"));
    return m;
}
void cull_piece(void*, int which, int) {
    double was;
    __asm__ volatile("mffs %0" : "=f"(was) : : "memory");
    __asm__ volatile("mtfsf 0xff, %0" : : "f"(g_cull.rules) : "memory");
    CullAhead::Piece& p = g_cull.piece[which];
    Culled c{p.drawn, p.hidden, 0, 0, kCullPiece};
    const uint32_t from = static_cast<uint32_t>(which) * kCullPiece;
    cull(g_cull.k, g_cull.rec, g_cull.last, g_cull.s3, from, std::min(from + kCullPiece, static_cast<uint32_t>(g_cull.last) + 1u), c);
    p.nd = c.nd, p.nh = c.nh, p.odd = c.odd;
    __asm__ volatile("mtfsf 0xff, %0" : : "f"(was) : "memory");
    __atomic_fetch_add(&g_cull.done, 1u, __ATOMIC_RELEASE);
}
// orig: (host) the cull begun beside the game is over: waited for, when it is still under way
void cull_wait() {
    if (g_cull.pieces != 0 && __atomic_load_n(&g_cull.done, __ATOMIC_ACQUIRE) != g_cull.pieces) rac1_wiiu_aside_wait();
}
// orig: (host) ... and is it this draw's? Its lists put together then, as one cull's
bool cull_taken(const DrawK& k, uint32_t pool, int32_t last, int32_t s3, Culled& out) {
    CullAhead& a = g_cull;
    if (a.pieces == 0) return false;
    cull_wait();
    const uint32_t pieces = a.pieces;
    a.pieces = 0;
    if (a.pool != pool || a.last != last || a.s3 != s3 || a.turns != g_particle_turns || std::memcmp(&a.k, &k, sizeof k) != 0) return false;
    for (uint32_t i = 0; i < pieces; ++i) {
        const CullAhead::Piece& p = a.piece[i];
        std::memcpy(out.drawn + out.nd, p.drawn, p.nd * 4);
        out.nd += p.nd;
        const uint32_t nh = std::min(p.nh, out.most - out.nh);
        std::memcpy(out.hidden + out.nh, p.hidden, nh * 4);
        out.nh += nh;
        out.odd += p.odd;
    }
    ++a.taken;
    return true;
}

bool particles_draw_ps() {
    using ppcf::daz;
    const uint32_t pool = lwu(OV(0x0016016c));
    const int32_t last = lw(OV(0x00160174)), s3 = lw(OV(0x0016017c));
    const uint32_t count = static_cast<uint32_t>(last) + 1u, copies = (count + 31u) >> 5;
    uint32_t ring = lwu(OV(0x001611c0));
    // (2048 records: the pool's size, and the room of the list at 0x70001000)
    if (count - 1u >= 2048u || (pool & 0x3fu) != 0 || (ring & 15u) != 0 || !ee_is_valid_addr(pool, copies << 11)) return false;
    uint32_t* const rec = stepfast::wr(pool, copies << 11);
    uint32_t* const spr = stepfast::wr(SPR, 0x4000);
    if ((reinterpret_cast<uintptr_t>(spr) & 31u) != 0) return false;
    DrawK k;
    float odd = 0.0f;  // (a NaN once a value with exponent 255 was read)
    view_k(k, odd);
    // phase 1: the records culled, in the pool's order: (records still to come, bucket) of the drawn, (the same, flags) of those no longer
    alignas(32) uint32_t drawn[2048], hidden[512];
    Culled c{drawn, hidden, 0, 0, 512};
    if (!cull_taken(k, pool, last, s3, c)) {
        cull(k, rec, last, s3, 0, count, c);
    } else if (cull_aside() == 2) {
        alignas(32) static uint32_t d[2048], h[512];
        Culled again{d, h, 0, 0, 512};
        cull(k, rec, last, s3, 0, count, again);
        ++g_cull.compared;
        if (again.nd != c.nd || again.nh != c.nh || std::memcmp(d, drawn, c.nd * 4) != 0 || std::memcmp(h, hidden, c.nh * 4) != 0) ++g_cull.differ;
    }
    const uint32_t nd = c.nd, nh = c.nh;
    odd += c.odd;
    if (__builtin_isunordered(odd, odd)) return false;
    mrp_particles_note_begin();
    // the scratchpad as the original has it here: the last block of 32 records of each parity, the buckets, the lists
    for (uint32_t c = copies > 2 ? copies - 2 : 0; c < copies; ++c) quads_out(spr + (c & 1) * 0x200, rec + c * 0x200, 0x80);
    uint32_t* const buckets = spr + 0x3000 / 4;
    stepfast::lines_new(buckets, 0x800);
    {
        uint16_t* const b = reinterpret_cast<uint16_t*>(buckets);
        uint32_t* const nodes = spr + 0x1000 / 4;
        for (uint32_t i = 0; i < nd; ++i) {
            uint16_t& head = b[(drawn[i] >> 16) ^ 1u];
            nodes[i] = (drawn[i] & 0xffffu) | static_cast<uint32_t>(head) << 16;
            head = static_cast<uint16_t>(0x1000u + 4 * i);
        }
    }
    // phase 2: the flags cleared, the buckets far to near into a list of indices
    const uint32_t* const marked = rec + (g_particle_marks.end > pool ? (g_particle_marks.end - pool) / 4 : 0);  // (the first record whose mark is this drawing's to change)
    for (uint32_t i = 0; i < nh; ++i) {
        spr[0x3800 / 4 + i] = hidden[i];
        uint32_t* const r = rec + 16 * (static_cast<uint32_t>(last) - (hidden[i] & 0xffffu));
        if (r >= marked) reinterpret_cast<uint8_t*>(r)[1 ^ 3] = static_cast<uint8_t>(hidden[i] >> 16);
    }
    uint16_t* const list = reinterpret_cast<uint16_t*>(spr);
    uint32_t n = 0;
    const auto walk = [&](uint32_t head) {
        do {
            const uint32_t node = spr[head >> 2];
            list[n++ ^ 1u] = static_cast<uint16_t>(static_cast<uint32_t>(last) - (node & 0xffffu));
            head = node >> 16;
        } while (head != 0);
    };
    for (uint32_t b = 0x200; b-- != 0;) {
        const uint32_t two = buckets[b];
        if (two == 0) continue;
        if ((two >> 16) != 0) walk(two >> 16);
        if ((two & 0xffffu) != 0 && b != 0) walk(two & 0xffffu);  // (bucket 0 is read but not drawn)
    }
    list[n ^ 1u] = 0;
    if (&g_particles_observer != nullptr && g_particles_observer != nullptr) g_particles_observer(SPR, n);
    if (n == 0) return true;
    // phase 3: the packets, 0x800-byte chunks through the scratchpad to the packet buffer
    uint32_t s1 = lwu(OV(0x0015f418)), s0 = lwu(0x0015ee74);
    uint32_t s2 = OV(0x0016cd80) + (s1 << 4);
    const uint32_t vf17 = OV(0x001607a0), vf18 = OV(0x001607b0), vf19 = OV(0x001607c0);
    const uint64_t vf20_lo = ld(OV(0x001607d0)), vf20_hi = ld(OV(0x001607d8));
    spr_dma_to(0x3000, OV(0x001b1a80), 0x40);  // the TEX0 of the particle textures
    spr_dma_to(0x3400, OV(0x00166880), 0x40);  // the sine table
    // the chunk of the VU1 program (REF to it), its constants (the view, the screen) and its tags (as above)
    uint32_t t8 = SPR + 0x1000;
    sd(t8, 0);
    sd(t8 + 8, 0);
    sw(t8 + 4, 0x00101080);
    sw(t8, 0x30000000);
    ring += 0x10;
    sh(t8, lwu(0x00101070));
    t8 += 0x10;
    lq_sq(t8, OV(0x00160780));
    lq_sq(t8 + 0x70, OV(0x00160790));
    lq_sq(t8 + 0x50, OV(0x0016cc50));
    lq_sq(t8 + 0x60, OV(0x0016cbe0));
    for (uint32_t r = 0; r < 4; ++r) {
        Vf m = ldv(OV(0x00166cc0) + 0x10 * r);
        if (r < 3)
            for (float& f : m.v) f = vmul(f, 1024.0f);
        stv(t8 + 0x10 + 0x10 * r, m);
    }
    ring += 0x80;
    quads_out(stepfast::wr(ring - 0x90, 0x90), spr + 0x1000 / 4, 9);
    uint32_t* half = spr + 0x1800 / 4;  // the half being filled, and where in it
    uint32_t* o = half + 4;
    ring += 0x10;
    const auto quad = [](uint32_t* d, const uint32_t* s) { d[0] = s[0], d[1] = s[1], d[2] = s[2], d[3] = s[3]; };
    const uint32_t *const q17 = stepfast::rd(vf17), *const q18 = stepfast::rd(vf18), *const q19 = stepfast::rd(vf19);
    const auto flush = [&] {  // the chunk out, the other half next
        const uint32_t used = static_cast<uint32_t>(o - half) * 4;
        quads_out(stepfast::wr(ring - used, used), half, used >> 4);
        half = spr + (half == spr + 0x1000 / 4 ? 0x1800 : 0x1000) / 4;
        o = half;
    };
    const uint32_t* const tex0 = spr + 0x3000 / 4;
    const float* const sines = reinterpret_cast<const float*>(spr + 0x3400 / 4);
    const uint32_t limit = lwu(OV(0x0015f5f8));
    const float cx = k.cam[0], cy = k.cam[1], cz = k.cam[2], r02 = k.rot[0][2], r12 = k.rot[1][2], r22 = k.rot[2][2];
    const float k25x = k.k25[0], k25y = k.k25[2], k25z = k.k25[2], k25w = k.k25[3];
    (void)k25y;
    const bool noted = g_ambient_particles > 0;
    uint32_t verts = 0;
    for (uint32_t i = 0; i < n; ++i) {
        if (static_cast<int32_t>(limit - ring) < 0x6000) break;  // (host: a particle less when the buffer is nearly full, never a write past its end)
        stepfast::ahead(rec + 16 * list[(i + 3) ^ 1u]);  // (past the list's end: some record)
        uint32_t* const r = rec + 16 * list[i ^ 1u];
        const float* const f = reinterpret_cast<const float*>(r);
        const uint32_t w = r[0], rgba = r[1], r2 = r[2];
        const float x = daz(f[4]) - cx, y = daz(f[5]) - cy, z = daz(f[6]) - cz;
        float* const of = reinterpret_cast<float*>(o);
        of[0] = x, of[1] = y, of[2] = z;
        if ((w & 0x2000u) == 0 && r >= marked) reinterpret_cast<uint8_t*>(r)[1 ^ 3] = static_cast<uint8_t>((w >> 8) | 0x20u);
        // the fade by the depth range: min((far - z) >> 4, z - near, 0x1000)
        const auto fade = [s3, r2](int32_t z12) {
            const uint32_t a9 = (r2 >> 8) & 0xffu;
            const int32_t near = static_cast<int32_t>((a9 & 0xfu) << 10), far = min32(static_cast<int32_t>((a9 & 0xf0u) << 13), s3);
            const int32_t v = min32(static_cast<int32_t>(static_cast<uint32_t>(far - z12) >> 4), static_cast<int32_t>(static_cast<uint32_t>(z12) - static_cast<uint32_t>(near)));
            return static_cast<uint32_t>(min32(v, 0x1000));
        };
        const auto texture = [&](uint32_t* d) {  // the texture's TEX0 at d, given its place first when it has none; its second half
            const uint32_t tex = (w >> 16) & 0xffu;
            uint64_t hi = 0;
            if (__builtin_expect(static_cast<int32_t>(tex0[2 * tex + 1]) >= 0, 0)) {
                const uint32_t t1 = (tex << 3) + SPR;
                uint64_t t0 = ld(t1 + 0x3000);
                particle_texture_alloc(t0, hi, t1, s0, s1, s2, vf20_lo, vf20_hi);
            }
            d[0] = tex0[2 * tex], d[1] = tex0[2 * tex + 1];
            if (__builtin_expect(noted, 0)) mrp_particles_note_tex(tex, static_cast<uint64_t>(d[1]) << 32 | d[0]);
            return hi;
        };
        uint32_t step = 0x40, nverts = 4;
        const uint32_t shape = w & 0x300u;
        if (shape < 0x200u) {  // a sprite: its size and angle by the depth, or as they are
            const uint32_t ang = r2 & 0xffu;
            const float vz = (r02 * x + r12 * y) + r22 * z;
            const float sn = daz(sines[ang]), cs = daz(sines[(ang + 0xc0u) & 0xffu]);
            float q;
            if (shape == 0) {
                const float s = daz(f[3]) * k25w, t = vz + k25z;
                q = __builtin_expect(t == 0.0f, 0) ? vdiv(s, t) : s / t;
            } else {
                q = daz(f[3]) * k25x;
            }
            const uint32_t a = fade(to12(vz)) * (rgba >> 24);
            o[3] = shape >> 8;
            o[4] = rgba & 0xffu, o[5] = (rgba >> 8) & 0xffu, o[6] = (rgba >> 16) & 0xffu, o[7] = a >> 12;
            of[8] = sn * q, of[9] = cs * q;
            o[10] = w >> 24, o[11] = 0;
            const uint64_t hi = texture(o + 12);
            o[14] = static_cast<uint32_t>(hi), o[15] = static_cast<uint32_t>(hi >> 32);
        } else {
            const uint32_t rgba2 = r[3];
            const float ex = daz(f[8]) - cx, ey = daz(f[9]) - cy, ez = daz(f[10]) - cz;
            if (shape == 0x200u) {  // a line, untextured: the two ends and their colours
                o[3] = 0xffffffffu;
                o[4] = rgba & 0xffu, o[5] = (rgba >> 8) & 0xffu, o[6] = (rgba >> 16) & 0xffu, o[7] = rgba >> 24;
                of[8] = ex, of[9] = ey, of[10] = ez, o[11] = 0;
                o[12] = rgba2 & 0xffu, o[13] = (rgba2 >> 8) & 0xffu, o[14] = (rgba2 >> 16) & 0xffu, o[15] = rgba2 >> 24;
            } else {  // a streak: the ends, the width across the view (dir x middle) / |dir x middle|
                const float mx = x * k25z + ex * k25z, my = y * k25z + ey * k25z, mz = z * k25z + ez * k25z;
                const float dx = ex - x, dy = ey - y, dz = ez - z;
                const float c0 = dy * mz - my * dz, c1 = dz * mx - mz * dx, c2 = dx * my - mx * dy;
                const float l2 = (c0 * c0 + c1 * c1) + c2 * c2;
                const float width = daz(f[7]);
                const float q = __builtin_expect(l2 > 0.0f, 1) ? width / ppcf::sqrt_pos<false>(l2) : vrsqrt(f[7], l2);
                const uint32_t a = fade(to12((r02 * mx + r12 * my) + r22 * mz));
                o[3] = 0xfffffffeu;
                of[4] = ex, of[5] = ey, of[6] = ez, o[7] = r[11];
                of[8] = c0 * q, of[9] = c1 * q, of[10] = c2 * q, o[11] = 0;
                o[12] = rgba & 0xffu, o[13] = (rgba >> 8) & 0xffu, o[14] = (rgba >> 16) & 0xffu, o[15] = a * (rgba >> 24) >> 12;
                o[16] = rgba2 & 0xffu, o[17] = (rgba2 >> 8) & 0xffu, o[18] = (rgba2 >> 16) & 0xffu, o[19] = a * (rgba2 >> 24) >> 12;
                (void)texture(o + 20);
                o[22] = w >> 24, o[23] = 0;
                step = 0x60;
                nverts = 6;
            }
        }
        const uint32_t at = static_cast<uint32_t>(o - half) * 4;
        ring += step;
        o += step / 4;
        verts += nverts;
        if (at < 0x700u) continue;
        // the chunk full: MSCALF at its end, its CNT tag + UNPACK and the vertex count in front
        quad(o, q18);
        o += 4;
        ring += 0x10;
        const uint32_t used = static_cast<uint32_t>(o - half) >> 2;
        half[0] = (q17[0] & 0xffff0000u) | (used - 1), half[1] = q17[1], half[2] = q17[2], half[3] = (q17[3] & 0xff00ffffu) | ((used - 2) & 0xffu) << 16;
        half[15] = verts;
        verts = 0;
        flush();
        o += 4;
        ring += 0x10;
    }
    if (verts != 0) {
        const uint32_t used = static_cast<uint32_t>(o - half) >> 2;
        quad(o, q18);
        half[15] = verts;
        half[0] = (q17[0] & 0xffff0000u) | used, half[1] = q17[1], half[2] = q17[2], half[3] = (q17[3] & 0xff00ffffu) | ((used - 1) & 0xffu) << 16;
        o += 8;
        ring += 0x20;
    }
    quad(o - 4, q19);
    flush();
    sw(0x0015ee74, s0);
    sw(OV(0x0015f418), s1);
    sw(OV(0x001611c0), ring);
    return true;
}
stepfast::Check g_draw_check("particles_draw");
}  // namespace

// orig: (host) see particles_draw.h
void particles_cull_ahead() {
    CullAhead& a = g_cull;
    rac1_wiiu_aside_wait();
    a.pieces = 0;
    if (cull_aside() == 0 || stepfast::mode() == 0) return;
    const int32_t last = lw(OV(0x00160174));
    const uint32_t pool = lwu(OV(0x0016016c)), count = static_cast<uint32_t>(last) + 1u;
    if (count - 1u >= 2048u || count < 2 * kCullPiece || (pool & 0x3fu) != 0 || !ee_is_valid_addr(pool, count << 6)) return;  // (few: sooner done than shared out)
    float odd = 0.0f;
    view_k(a.k, odd);
    a.rec = static_cast<const uint32_t*>(ee_ram_ptr_range(pool, count << 6, false));
    a.pool = pool, a.last = last, a.s3 = lw(OV(0x0016017c)), a.turns = g_particle_turns;
    __asm__ volatile("mffs %0" : "=f"(a.rules) : : "memory");
    a.done = 0;
    a.pieces = (count + kCullPiece - 1u) / kCullPiece;
    // (the first core left alone while the frame's chain is read there, as for the poses: mrp_scene.cpp)
    // The first pieces of a stream: the poses of the pass that begins now come after them (mrp_scene.cpp)
    rac1_wiiu_stream(mrp_chain_reading() ? 2 : 3);
    rac1_wiiu_give(cull_piece, nullptr, 0, static_cast<int>(a.pieces));
    if (++a.begun % 600 != 0) return;
    static const bool log = cull_aside() == 2 || (std::getenv("RAC1_WIIU_TIMING") != nullptr && std::atoi(std::getenv("RAC1_WIIU_TIMING")) != 0);
    if (log) std::printf("[particles] the cull beside the game: %u begun, %u taken; %u compared, %u differ\n", a.begun, a.taken, a.compared, a.differ);
}
void particles_cull_end() {
    if (g_cull.begun == 0) return;
    rac1_wiiu_aside_wait();  // (the stream closed, whatever came after the cull in it)
    g_cull.pieces = 0;
}

// orig: 0x00267c98
void particles_draw() {
    const int mode = stepfast::mode();
    if (mode == 1) {
        if (!particles_draw_ps()) particles_draw_vu0();
        return;
    }
    if (mode == 0) return particles_draw_vu0();
    stepfast::State s;
    s.regs = false;
    const uint32_t pool = lwu(OV(0x0016016c)), ring = lwu(OV(0x001611c0)), count = lwu(OV(0x00160174)) + 1u;
    if (count == 0 || count > 2048u) return particles_draw_vu0();
    s.add(SPR, 0x4000);
    s.add(pool, count << 6);
    s.add(ring, std::min(count * 0x70u + 0x400u, std::max(lwu(OV(0x0015f5f8)) - ring, 0x100u)));
    s.add(0x0015ee74, 4), s.add(OV(0x0015f418), 4), s.add(OV(0x001611c0), 4);
    s.add(OV(0x0016cd80) + (lwu(OV(0x0015f418)) << 4), 0x400);
    stepfast::compare(g_draw_check, s, [] { particles_draw_vu0(); }, [] { if (!particles_draw_ps()) ++g_draw_check.other, particles_draw_vu0(); });
}
#endif
}  // namespace rac1
