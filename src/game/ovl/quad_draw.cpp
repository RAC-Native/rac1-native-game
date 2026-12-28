// Ported overlay code: the quad drawer (see quad_draw.h).
#include <bit>
#include <game/ovl/quad_draw.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <game/camera/cameras.h>
#include <game/ovl/ovl_reloc.h>
#include <utility>

#include <game/level/level_read.h>
#include <game/math/vecmath.h>
#include <game/render/mrp_fx.h>
#include <game/ovl/vu0_macro.h>
#if defined(__WIIU__)
#include <cstddef>
#include <game/ovl/quad_fast.h>
#include <game/ovl/step_fast.h>
#endif

namespace rac1 {

using namespace vu0m;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)

void (*g_quad_observer)(uint32_t desc, uint32_t matrix) = nullptr;  // orig: (host)
#endif

// orig: 0x001fd85c
uint32_t packet_direct_begin(uint32_t qwc) {
    const uint32_t at = lwu(OV(0x001611c0));
    const uint32_t tag = 0x10000000u | qwc;
    sd(at, 0);
    sd(at + 8, 0);
    sw(at, tag);
    sw(at + 0xc, tag | 0x40000000u);
    sw(OV(0x001611c0), at + (qwc << 4) + 0x10);
    return at + 0x10;
}

// orig: 0x001fd7dc
void quad_gs_state(uint32_t desc) {
    const uint32_t at = packet_direct_begin(5);
    sd(at + 0x10, ld(desc + 0x70));
    sd(at + 0x18, ld(desc + 0x78));
    sd(at, 0x2400000000000001ull);
    sd(at + 8, 0x68);
    sd(at + 0x30, ld(desc + 0x80));
    sd(at + 0x38, 0x14);
    sd(at + 0x20, 0x2000000000008001ull);
    sd(at + 0x28, 0xee);
    sd(at + 0x40, ld(desc + 0x88));
    sd(at + 0x48, 0x42);
}

namespace {
// orig: (helper) repeated in 0x001fd228 — a vertex's XYZF2 (FTOI4 lanes): x, y low halves, z >> 4,
// the fog byte (w >> 4) clamped to 0..255 over z's top byte
void xyzf2(uint32_t a, const Vf& p) {
    const uint32_t x = f2u(p.v[0]), y = f2u(p.v[1]);
    const int32_t z = static_cast<int32_t>(f2u(p.v[2])) >> 4, w = static_cast<int32_t>(f2u(p.v[3])) >> 4;
    sw(a, (x & 0xffff) | (y << 16));
    sw(a + 4, static_cast<uint32_t>(z));
    sb(a + 7, static_cast<uint32_t>(w < 0 ? 0 : w > 0xff ? 0xff : w));
}
// orig: (helper) repeated in 0x001fd228 — a lane pair as a 64-bit word (sd of a QMFC2 half)
uint64_t pair(float a, float b) { return static_cast<uint64_t>(f2u(a)) | (static_cast<uint64_t>(f2u(b)) << 32); }
// orig: (helper) repeated in 0x001fd228 — FTOI4 / FTOI0 of all four lanes
Vf ftoiv(const Vf& p, float scale) {
    Vf o;
    for (int i = 0; i < 4; ++i) o.v[i] = bits(ftoi(p.v[i], scale));
    return o;
}
}  // namespace


namespace {
// orig: (helper) the colour word's four bytes as floats (PEXTLB / PEXTLH with zero, VITOF0)
Vf colour_floats(uint32_t c) {
    Vf o;
    for (int i = 0; i < 4; ++i) o.v[i] = static_cast<float>((c >> (8 * i)) & 0xff);
    return o;
}
// orig: (helper) FTOI4 lanes back to a colour word: PPACH, PADDH 2, PSRLH 4, PPACB
uint32_t colour_word(const Vf& f) {
    uint32_t w = 0;
    for (int i = 0; i < 4; ++i) {
        const uint32_t h = (ftoi(f.v[i], 16.0f) + 2u) & 0xffffu;
        w |= ((h >> 4) & 0xffu) << (8 * i);
    }
    return w;
}
// orig: (helper) VMINI / VMAX of one lane (the VU's integer compare of float bits)
float fp_min1(float a, float b) {
    const int32_t x = static_cast<int32_t>(f2u(a)), y = static_cast<int32_t>(f2u(b));
    return u2f(static_cast<uint32_t>((x < 0 && y < 0) ? std::max(x, y) : std::min(x, y)));
}
// orig: (helper) VMAX of one lane
float fp_max1(float a, float b) {
    const int32_t x = static_cast<int32_t>(f2u(a)), y = static_cast<int32_t>(f2u(b));
    return u2f(static_cast<uint32_t>((x < 0 && y < 0) ? std::min(x, y) : std::max(x, y)));
}
// orig: (helper) a 64-bit register of two float lanes (lo, hi) as the branch tests see it
bool gtz64(float lo, float hi) { return (f2u(hi) & 0x80000000u) == 0 && (f2u(lo) | f2u(hi)) != 0; }
bool ltz64(float hi) { return (f2u(hi) & 0x80000000u) != 0; }
bool lez64(float lo, float hi) { return !gtz64(lo, hi); }

// The vertex where the edge a -> b crosses the plane `plane` (0 +x, 1 -x, 2 +y, 3 -y, 4 +z,
// 5 -z: coordinate = w), its uv and colour interpolated, at `out` (+0x1c left as it was).
// Vertex records: +0 the position, +0x10 (s, t), +0x18 the colour word.
// orig: 0x001fcf90
void clip_edge_vertex(uint32_t out, uint32_t a, uint32_t b, uint32_t plane) {
    const uint32_t off = (plane >> 1) << 2, sign = plane << 31;
    const float aw = lwc1(a + 0xc), bw = lwc1(b + 0xc);
    const float ac = u2f(lwu(a + off) ^ sign), bc = u2f(lwu(b + off) ^ sign);
    const float as = lwc1(a + 0x10), at = lwc1(a + 0x14);
    const float den = fpu_add(fpu_sub(bw, aw), fpu_sub(ac, bc));
    const float t = fpu_div(fpu_sub(ac, aw), den);
    const Vf ca = colour_floats(lwu(a + 0x18)), cb = colour_floats(lwu(b + 0x18));
    const Vf pa = lqc2(a), pb = lqc2(b);
    Vf col, pos;
    for (int i = 0; i < 4; ++i) {
        col.v[i] = msub(madd(mul(ca.v[i], 1.0f), cb.v[i], t), ca.v[i], t);
        pos.v[i] = msub(madd(mul(pa.v[i], 1.0f), pb.v[i], t), pa.v[i], t);
    }
    swc1(out + 0x10, fpu_add(fpu_mul(fpu_sub(lwc1(b + 0x10), as), t), as));
    swc1(out + 0x14, fpu_add(fpu_mul(fpu_sub(lwc1(b + 0x14), at), t), at));
    sqc2(out, pos);
    sw(out + 0x18, colour_word(col));
}

// The vertex at t along a -> b (position, uv, colour; +0x1c from a) at `out`.
// orig: 0x001fd108
void lerp_vertex(uint32_t out, uint32_t a, uint32_t b, float t) {
    const Vf ca = colour_floats(lwu(a + 0x18)), cb = colour_floats(lwu(b + 0x18));
    const float u = sub(1.0f, t);
    const Vf pa = lqc2(a), pb = lqc2(b);
    Vf col, pos;
    for (int i = 0; i < 4; ++i) {
        col.v[i] = madd(mul(ca.v[i], u), cb.v[i], t);
        pos.v[i] = madd(mul(pa.v[i], u), pb.v[i], t);
    }
    Vf uv = lqc2(a + 0x10);
    const Vf uvb = lqc2(b + 0x10);
    for (int i = 0; i < 2; ++i) uv.v[i] = madd(mul(uv.v[i], u), uvb.v[i], t);
    sqc2(out + 0x10, uv);
    sqc2(out, pos);
    sw(out + 0x18, colour_word(col));
}

// The point of the segment a -> b nearest to c (its parameter clamped to 0..1) at `out`; the
// unclamped parameter returned (also left in vf8.x).
// orig: 0x001fd1c8
float closest_on_segment(uint32_t out, uint32_t a, uint32_t b, uint32_t c) {
    const Vf p1 = lqc2(a), p2 = lqc2(b), p3 = lqc2(c);
    Vf d1, d2;
    for (int i = 0; i < 3; ++i) {
        d1.v[i] = sub(p2.v[i], p1.v[i]);
        d2.v[i] = sub(p3.v[i], p1.v[i]);
    }
    const float l2 = madd(add(mul(d1.v[1], d1.v[1]), mul(d1.v[0], d1.v[0])), 1.0f, mul(d1.v[2], d1.v[2]));
    const float dp = madd(add(mul(d1.v[1], d2.v[1]), mul(d1.v[0], d2.v[0])), 1.0f, mul(d1.v[2], d2.v[2]));
    const float q = div(dp, l2);
    const float t = add(0.0f, q);
    const float tc = fp_max1(fp_min1(t, 1.0f), 0.0f);
    Vf r = p1;
    for (int i = 0; i < 3; ++i) r.v[i] = madd(mul(d1.v[i], tc), p1.v[i], 1.0f);
    sqc2(out, r);
    return t;
}

// orig: (helper) VSQRT
#if RAC1_PPCF
float vsqrt(float x) { return ppcf::sqrt_abs(vuc(x)); }
#else
float vsqrt(float x) { return vuc(std::sqrt(std::fabs(vuc(x)))); }
#endif

// A triangle staged at t8 (three vertex records and the first again) clipped against the six
// planes of the guard band (Sutherland-Hodgman between the two scratchpad buffers t8 / t8_other,
// which swap at each plane); a polygon of more than 3 corners started at the corner nearest
// the quad's first corner `corner` (an extra corner inserted on its edges when the nearest
// point of an edge lies inside it), so the strip fans from it; drawn as a GIF triangle strip
// (REGLIST PRIM 0x7d, then ST, RGBAQ, XYZF2 per corner). The rotations at 0x1fdca4 / 0x1fdcc4
// need the corner found nearest not to be (unreached in the oracle's cases; ported as written,
// including their count register left from the second nearest-point call).
// orig: 0x001fd89c
void tri_clip_draw(uint32_t& t8, uint32_t& t8_other, const Vf& corner) {
    const Vf vf27 = lqc2(OV(0x0016cbd0)), vf28 = lqc2(OV(0x0016cbe0)), vf29 = lqc2(OV(0x0016cbf0)), vf30 = lqc2(OV(0x00160be0)), vf31 = lqc2(OV(0x00160bf0));
    uint32_t n = 3;
    for (int32_t plane = 5;; --plane) {
        uint32_t out = t8_other;
        const uint32_t base = out;
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t a = t8 + (i << 5), b = t8 + ((i + 1) << 5);
            const Vf p1 = lqc2(a), p3 = lqc2(b);
            uint32_t clip = 0;
            clipw(clip, p1, p1.v[3]);
            clipw(clip, p3, p3.v[3]);
            sqc2(out, p1);
            lq_sq(out + 0x10, a + 0x10);
            const uint32_t c = clip >> plane;
            const uint32_t in1 = c & 0x40;
            if (in1 == 0) out += 0x20;
            if (((in1 ^ (c << 6)) & 0x40) != 0) {
                clip_edge_vertex(out, a, b, static_cast<uint32_t>(plane));
                out += 0x20;
            }
        }
        std::swap(t8, t8_other);
        lq_sq(out, t8);
        lq_sq(out + 0x10, t8 + 0x10);
        n = (out - base) >> 5;
        if (n == 0) return;
        if (plane == 0) break;
    }
    if (static_cast<int32_t>(n) - 3 > 0) {
        // the corners scaled by vf29 (kept at 0x70001ea0), the one nearest the quad's corner
        constexpr uint32_t T = 0x70001ea0;
        Vf d[10];
        for (uint32_t k = 1; k <= n; ++k) {
            Vf p = lqc2(t8 + ((k - 1) << 5));
            for (int i = 0; i < 3; ++i) p.v[i] = mul(p.v[i], vf29.v[i]);
            sqc2(T + ((k - 1) << 5), p);
            d[k] = p;
        }
        sqc2(T + (n << 5), d[1]);
        for (uint32_t k = 1; k <= n; ++k) {
            for (int i = 0; i < 3; ++i) {
                d[k].v[i] = sub(d[k].v[i], corner.v[i]);
                d[k].v[i] = mul(d[k].v[i], d[k].v[i]);
            }
            d[k].v[1] = madd(add(d[k].v[1], d[k].v[0]), 1.0f, d[k].v[2]);
        }
        uint32_t best = 0;
        float bestd = d[1].v[1];
        for (uint32_t k = n; k >= 2; --k)
            if ((f2u(sub(d[k].v[1], bestd)) & 0x80000000u) != 0) {
                best = k - 1;
                bestd = d[k].v[1];
            }
        const uint32_t A = T + (best << 5);
        sqc2(T - 0x20, corner);
        const float t1 = closest_on_segment(0x70001fe0, A, A + 0x20, T - 0x20);
        const uint32_t prev = best != 0 ? A - 0x20 : T + ((n - 1) << 5);
        const float t2 = closest_on_segment(0x70001ff0, A, prev, T - 0x20);
        // the distances from the quad's corner to the two nearest edge points
        auto dist = [&corner](uint32_t a) {
            Vf v = lqc2(a);
            for (int i = 0; i < 3; ++i) {
                v.v[i] = sub(v.v[i], corner.v[i]);
                v.v[i] = mul(v.v[i], v.v[i]);
            }
            return madd(add(v.v[0], v.v[1]), 1.0f, v.v[2]);
        };
        const float s1 = dist(0x70001fe0);
        const float d1 = add(0.0f, vsqrt(s1));
        const float s2 = dist(0x70001ff0);
        const float d2 = vsqrt(s2);
        const float e = vf30.v[0];
        const float t4x = sub(t2, e), t4y = sub(t1, e);  // t4
        const float t3x = sub(t2, 1.0f), t3y = sub(t1, 1.0f);  // t3
        const float t5x = s2, t5y = sub(d1, d2);  // t5: vf22 (x its squared sum)
        uint32_t a0 = 0x70001ff0, a1 = A, a2 = prev;
        auto rotate = [&](uint32_t dst, uint32_t start, uint32_t count) {
            uint32_t src = (start << 5) + t8, left = count;
            for (;;) {
                lq_sq(dst, src);
                lq_sq(dst + 0x10, src + 0x10);
                src += 0x20;
                dst += 0x20;
                --left;
                if (left == 0) {
                    std::swap(t8, t8_other);
                    return;
                }
                if (left == start) src = t8;
            }
        };
        bool done = false;
        if (!gtz64(t4x, t4y)) {
            a2 = n;
            a0 = t8_other;
            if (!gtz64(0.0f, t4x)) {
                a1 = best;
                rotate(a0, a1, a2);
                done = true;
            }
        }
        if (!done) {  // 0x1fdc94
            a1 = best + 1;
            bool to_cb4 = gtz64(t5x, t5y);
            if (!to_cb4) {
                a0 = t8_other;
                if (ltz64(t3y)) to_cb4 = true;
                else {
                    a2 = n;
                    if (a1 == n) a1 = 0;
                    rotate(a0, a1, a2);
                    done = true;
                }
            }
            if (!done && to_cb4) {  // 0x1fdcb4
                bool to_cdc = ltz64(t5y);
                if (!to_cdc) {
                    a0 = t8_other;
                    if (ltz64(t3x)) to_cdc = true;
                    else {
                        a1 = best - 1;
                        if (best == 0) {
                            a2 = n;
                            a1 = n - 1;
                        }
                        rotate(a0, a1, a2);
                        done = true;
                    }
                }
                if (!done) {  // 0x1fdcdc
                    a0 = t8_other;
                    bool to_d1c = gtz64(t5x, t5y);
                    a1 = best << 5;
                    if (!to_d1c && lez64(t2, t1)) to_d1c = true;
                    if (!to_d1c) {  // an extra corner on the edge to the next one
                        a1 += t8;
                        lerp_vertex(a0, a1, a1 + 0x20, t1);
                        a0 += 0x20;
                        a1 = best + 1;
                        if (a1 == n) a1 = 0;
                        a2 = n;
                        ++n;
                        rotate(a0, a1, a2);
                        done = true;
                    } else {  // 0x1fdd1c
                        a0 = t8_other;
                        a1 = best << 5;
                        if (!ltz64(t5y) && !lez64(0.0f, t2)) {  // an extra corner on the edge to the previous one
                            a1 += t8;
                            a2 = best != 0 ? a1 - 0x20 : ((n - 1) << 5) + t8;
                            lerp_vertex(a0, a1, a2, t2);
                            ++n;
                            a2 = n - 1;
                            a0 += 0x20;
                            a1 = best;
                            rotate(a0, a1, a2);
                        }
                        done = true;
                    }
                }
            }
        }
    }
    // the strip
    const uint32_t at0 = packet_direct_begin(((n * 3) >> 1) + 3);
    sw(at0 + 4, 0x44000000u);
    sw(at0, 1);
    sd(at0 + 8, 0x4120);
    sd(at0 + 0x10, 0x7d);
    sd(at0 + 0x38, 0x412);
    sw(at0 + 0x34, 0x34000000u);
    sw(at0 + 0x30, (n | 0x8000u) - 1);
    uint32_t at = at0 + 0x18, step = 0x28;
    uint32_t r = t8;
    for (uint32_t left = n; left != 0; --left) {
        Vf p = lqc2(r);
        for (int i = 0; i < 4; ++i) p.v[i] = mul(p.v[i], vf27.v[i]);
        const float q = div(vf31.v[0], p.v[3]);
        Vf uv = lqc2(r + 0x10);
        uv.v[3] = mul(1.0f, 1.0f);
        r += 0x20;
        for (int i = 0; i < 4; ++i) p.v[i] = add(mul(p.v[i], q), vf28.v[i]);
        uv.v[0] = mul(uv.v[0], q);
        uv.v[1] = mul(uv.v[1], q);
        uv.v[3] = mul(uv.v[3], q);
        const Vf sp = ftoiv(p, 16.0f);
        sd(at, pair(uv.v[0], uv.v[1]));
        sd(at + 8, pair(uv.v[2], uv.v[3]));
        xyzf2(at + 0x10, sp);
        at += step;
        step = 0x18;
    }
}
}  // namespace

namespace {
template <bool kShape>
void quad_draw_body(uint32_t desc, uint32_t matrix) {
    const MrpFxScope fx(kMrpFxQuad, desc, matrix);  // (host: its packets drawn by the MRP, mrp_fx.h)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (g_quad_observer != nullptr) g_quad_observer(desc, matrix);  // (host)
#endif
    Vf q[4] = {lqc2(desc), lqc2(desc + 0x10), lqc2(desc + 0x20), lqc2(desc + 0x30)};
    const Vf cam = std::bit_cast<Vf>(camera_view().position.value());
    const Vf vf30 = lqc2(OV(0x00160be0));
    if (matrix != 0) {
        // (kShape, the shape form: the matrix's four rows through the level data's read API, lqc2's addresses)
        const auto row = [](uint32_t a) {
            if constexpr (kShape) {
                const Vec4 r = lvd::shape_row(a);
                Vf v;
                std::memcpy(&v, &r, 16);
                return v;
            } else {
                return lqc2(a);
            }
        };
        const Vf m[4] = {row(matrix), row(matrix + 0x10), row(matrix + 0x20), row(matrix + 0x30)};
        for (Vf& p : q) p = transform(m, p.v[0], p.v[1], p.v[2], p.v[3]);
    }
    for (Vf& p : q)
        for (int i = 0; i < 3; ++i) p.v[i] = mul(sub(p.v[i], cam.v[i]), vf30.v[2]);
    const Vf rows[4] = {lqc2(OV(0x00166cc0)), lqc2(OV(0x00166cd0)), lqc2(OV(0x00166ce0)), lqc2(OV(0x00166cf0))};
    const Vf vf26 = lqc2(OV(0x0016cbc0));
    Vf c[4];
    for (int k = 3; k >= 0; --k) c[k] = transform(rows, q[k].v[0], q[k].v[1], q[k].v[2], 1.0f);
    const Vf vf19 = {{mul(vf26.v[0], vf30.v[1]), mul(vf26.v[1], vf30.v[1]), vf26.v[2], vf26.v[3]}};
    Vf g[4];
    for (int k = 0; k < 4; ++k)
        for (int i = 0; i < 4; ++i) g[k].v[i] = mul(c[k].v[i], vf19.v[i]);
    uint32_t clip = 0;
    for (int k = 3; k >= 0; --k) clipw(clip, g[k], g[k].v[3]);
    // trivially rejected: all four out of one side (a corner behind the eye counts as out
    // left / right and up / down when it has no such bit; the first corner's test is a no-op)
    {
        uint32_t t9 = clip;
        uint32_t t7 = t9 & 0x3f;
        t9 >>= 6;
        bool draw = t7 == 0;
        for (int k = 1; k < 4 && !draw; ++k) {
            if ((f2u(g[k].v[3]) & 0x80000000u) != 0) {
                if ((t9 & 3) == 0) t9 |= 3;
                if ((t9 & 0xc) == 0) t9 |= 0xc;
            }
            t7 &= t9;
            t9 >>= 6;
            draw = t7 == 0;
        }
        if (!draw) return;
    }
    Vf s[4];
    for (int i = 0; i < 4; ++i) s[0].v[i] = mul(c[0].v[i], vf26.v[i]);
    Vf vf1 = rows[0];
    vf1.v[2] = madd(madd(add(s[0].v[2], g[1].v[2]), g[2].v[2], 1.0f), g[3].v[2], 1.0f);
    for (int k = 1; k < 4; ++k)
        for (int i = 0; i < 4; ++i) s[k].v[i] = mul(c[k].v[i], vf26.v[i]);
    vf1 = ftoiv(vf1, 1.0f);
    clip = 0;
    for (int k = 0; k < 4; ++k) clipw(clip, s[k], s[k].v[3]);
    const Vf vf31 = lqc2(OV(0x00160bf0));
    const Vf vf28 = lqc2(OV(0x0016cbe0));
    if (clip != 0) {  // partly off screen: the two triangles through the clipper
        const Vf vf29 = lqc2(OV(0x0016cbf0));
        quad_gs_state(desc);  // (its $s1 test reads the register 0x1fd2cc cleared: always first)
        uint32_t t8 = 0x70001c40, t8_other = 0x70001c40 + 0x120;
        const uint64_t rgba01 = ld(desc + 0x40), rgba23 = ld(desc + 0x48);
        const uint64_t uv0 = ld(desc + 0x50), uv1 = ld(desc + 0x58), uv2 = ld(desc + 0x60), uv3 = ld(desc + 0x68);
        const uint64_t c0 = rgba01 & 0xffffffffu, c1 = rgba01 >> 32, c2 = rgba23 & 0xffffffffu, c3 = rgba23 >> 32;
        auto vert = [](uint32_t a, const Vf& p, uint64_t uv, uint64_t col) {
            sqc2(a, p);
            sd(a + 0x10, uv);
            sd(a + 0x18, col);
        };
        vert(t8, s[0], uv0, c0);
        vert(t8 + 0x60, s[0], uv0, c0);
        vert(t8 + 0x20, s[1], uv1, c1);
        vert(t8 + 0x40, s[2], uv2, c2);
        Vf corner;
        for (int i = 0; i < 4; ++i) corner.v[i] = mul(s[0].v[i], vf29.v[i]);
        tri_clip_draw(t8, t8_other, corner);
        vert(t8, s[1], uv1, c1);
        vert(t8 + 0x60, s[1], uv1, c1);
        vert(t8 + 0x20, s[2], uv2, c2);
        vert(t8 + 0x40, s[3], uv3, c3);
        for (int i = 0; i < 4; ++i) corner.v[i] = mul(s[1].v[i], vf29.v[i]);
        tri_clip_draw(t8, t8_other, corner);
        return;
    }
    // on screen: A+D TEX1 / ALPHA, then a REGLIST of CLAMP, TEX0, PRIM 0x7c and per corner ST,
    // RGBAQ, XYZF2
    const uint32_t at = packet_direct_begin(0xc);
    Vf vf14 = lqc2(desc + 0x50);
    float Q = div(vf31.v[0], c[0].v[3]);
    Vf p[4];
    float qs[4];
    for (int k = 0; k < 4; ++k) {  // screen = vf28 + clip x Q, FTOI4
        if (k > 0) Q = div(vf31.v[0], c[k].v[3]);
        qs[k] = mul(1.0f, Q);
        for (int i = 0; i < 4; ++i) p[k].v[i] = madd(mul(vf28.v[i], 1.0f), c[k].v[i], Q);
        p[k] = ftoiv(p[k], 16.0f);
        if (k == 0) {
            vf14.v[0] = mul(vf14.v[0], Q);
            vf14.v[1] = mul(vf14.v[1], Q);
        } else if (k == 1) {
            vf14.v[2] = mul(vf14.v[2], Q);
            vf14.v[3] = mul(vf14.v[3], Q);
        }
    }
    Vf vf15 = lqc2(desc + 0x60);
    vf15.v[0] = mul(vf15.v[0], qs[2]);
    vf15.v[1] = mul(vf15.v[1], qs[2]);
    vf15.v[2] = mul(vf15.v[2], qs[3]);
    vf15.v[3] = mul(vf15.v[3], qs[3]);
    sd(at + 0x00, 0x2000000000000001ull);
    sd(at + 0x08, 0xee);
    sd(at + 0x10, ld(desc + 0x80));
    sd(at + 0x18, 0x14);
    sd(at + 0x20, ld(desc + 0x88));
    sd(at + 0x28, 0x42);
    sd(at + 0x30, 0xf400000000008001ull);
    sd(at + 0x38, 0x0412412412412068ull);
    sd(at + 0x40, ld(desc + 0x70));
    sd(at + 0x48, ld(desc + 0x78));
    sd(at + 0x50, 0x7c);
    sd(at + 0x58, pair(vf14.v[0], vf14.v[1]));
    sd(at + 0x70, pair(vf14.v[2], vf14.v[3]));
    sd(at + 0x88, pair(vf15.v[0], vf15.v[1]));
    sd(at + 0xa0, pair(vf15.v[2], vf15.v[3]));
    xyzf2(at + 0x68, p[0]);
    xyzf2(at + 0x80, p[1]);
    xyzf2(at + 0x98, p[2]);
    xyzf2(at + 0xb0, p[3]);
    sd(at + 0xb8, 0);
    for (uint32_t k = 0; k < 4; ++k)
        sd(at + 0x60 + 0x18 * k, static_cast<uint64_t>(lwu(desc + 0x40 + 4 * k)) | (static_cast<uint64_t>(f2u(qs[k])) << 32));
}
}  // namespace

#if defined(__WIIU__)
namespace stepfast {
// orig: (host) see quad_fast.h
bool points4(const float* m, const float* p, float* o) {
    alignas(8) static constexpr float k[2] = {1.0f, 0.0f};
    register float odd __asm__("fr1");
    __asm__ volatile(
        "psq_l 2,48(%[m]),0,0\n\tpsq_l 3,0(%[q]),0,0\n\tlfs 0,0(%[k])\n\tpsq_l 4,8(%[q]),0,0\n\tpsq_l 5,0(%[m]),0,0\n\tps_mul 6,4,0\n\tpsq_l 7,8(%[m]),0,0\n\t"
        "psq_l 8,24(%[m]),0,0\n\tps_mul 9,5,0\n\tpsq_l 10,16(%[m]),0,0\n\tps_mul 11,2,0\n\tps_mul 12,3,0\n\tps_mul 13,8,0\n\tpsq_l 14,32(%[m]),0,0\n\t"
        "ps_mul 15,7,0\n\tps_muls0 16,9,12\n\tps_muls1 17,11,6\n\tps_mul 4,14,0\n\tpsq_l 5,16(%[q]),0,0\n\tps_mul 2,10,0\n\tpsq_l 3,40(%[m]),0,0\n\t"
        "ps_muls0 8,15,12\n\tps_muls0 7,4,6\n\tps_muls1 14,2,12\n\tps_mul 10,3,0\n\tps_muls1 3,13,12\n\tps_add 12,16,14\n\tps_muls0 16,10,6\n\t"
        "lfs 1,4(%[k])\n\tps_add 14,8,3\n\tpsq_l 3,56(%[m]),0,0\n\tps_add 8,12,7\n\tps_mul 12,3,0\n\tps_mul 7,5,0\n\tps_add 3,14,16\n\tpsq_l 5,24(%[q]),0,0\n\t"
        "ps_muls1 14,12,6\n\tps_muls0 16,15,7\n\tps_muls1 6,13,7\n\tps_add 14,3,14\n\tps_mul 3,5,0\n\tps_add 5,16,6\n\tps_muls1 16,2,7\n\tps_muls0 6,9,7\n\t"
        "ps_muls0 7,4,3\n\tps_add 17,8,17\n\tps_muls0 8,10,3\n\tpsq_st 17,0(%[o]),0,0\n\tps_add 6,6,16\n\tps_muls1 16,12,3\n\tps_add 8,5,8\n\t"
        "ps_muls1 5,11,3\n\tps_add 3,6,7\n\tpsq_l 7,32(%[q]),0,0\n\tps_mul 6,14,1\n\tps_mul 7,7,0\n\tps_add 16,8,16\n\tps_add 8,3,5\n\tpsq_l 3,56(%[q]),0,0\n\t"
        "ps_muls0 5,9,7\n\tps_mul 17,17,1\n\tpsq_st 16,24(%[o]),0,0\n\tpsq_st 14,8(%[o]),0,0\n\tps_mul 14,3,0\n\tpsq_l 3,48(%[q]),0,0\n\tps_madd 6,16,1,6\n\t"
        "ps_muls0 16,15,7\n\tpsq_st 8,16(%[o]),0,0\n\tps_madd 8,8,1,17\n\tps_mul 17,3,0\n\tps_muls1 3,2,7\n\tps_muls1 7,13,7\n\tps_muls1 13,13,17\n\t"
        "ps_muls1 2,2,17\n\tps_add 16,16,7\n\tpsq_l 7,40(%[q]),0,0\n\tps_muls0 9,9,17\n\tps_mul 7,7,0\n\tps_add 3,5,3\n\tps_muls0 5,15,17\n\t"
        "ps_muls1 15,12,7\n\tps_add 17,9,2\n\tps_muls0 2,4,14\n\tps_muls0 9,10,7\n\tps_muls0 4,4,7\n\tps_add 13,5,13\n\tps_muls1 5,11,7\n\tps_add 7,16,9\n\t"
        "ps_add 16,3,4\n\tps_muls0 9,10,14\n\tps_muls1 4,11,14\n\tps_add 3,16,5\n\tps_add 10,17,2\n\tpsq_st 3,32(%[o]),0,0\n\tps_add 11,13,9\n\t"
        "ps_madd 16,3,1,8\n\tps_add 5,7,15\n\tps_muls1 17,12,14\n\tps_add 2,10,4\n\tpsq_st 5,40(%[o]),0,0\n\tps_madd 9,5,1,6\n\tps_add 13,11,17\n\t"
        "psq_st 13,56(%[o]),0,0\n\tps_madd 8,2,1,16\n\tps_madd 3,13,1,9\n\tps_add 7,8,3\n\tpsq_st 2,48(%[o]),0,0\n\tps_sum0 %[odd],7,7,7\n\t"
        : [odd] "=f"(odd)
        : [k] "b"(k), [m] "b"(m), [q] "b"(p), [o] "b"(o)
        : "fr0", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "fr14", "fr15", "fr16", "fr17", "memory");
    return plain(odd);
}
}  // namespace stepfast

namespace {
// 1, 0, 16; then the packet's fixed doublewords: the DIRECT's tag, the A+D list's GIF tag, the numbers of TEX1 and ALPHA, the REGLIST's GIF tag
// (CLAMP, TEX0, PRIM, then ST, RGBAQ, XYZF2 a corner), PRIM, the last quadword's second half
alignas(32) constexpr uint32_t kQuad[24] = {0x3f800000u, 0, 0x41800000u, 0,           0x1000000cu, 0,           0,           0x5000000cu,
                                            0x00000001u, 0x20000000u, 0xeeu, 0,       0x14u,       0,           0x42u,       0,
                                            0x00008001u, 0xf4000000u, 0x12412068u, 0x04124124u, 0x7cu, 0,       0,           0};
struct alignas(8) QuadWork {
    float c[4][4];        // the corners in clip space
    uint32_t side[4][8];  // how far each is inside the picture's sides, the floats' words: +x, +y, -x, -y, +z, _, -z, _ (then the packet's own room)
    float scale[4];       // vf26, its denormals zero
};
static_assert(offsetof(QuadWork, side) == 64 && offsetof(QuadWork, scale) == 192);

// The four corners in clip space, (p - the camera) vf30.z through the view's rows `r`, and their distances from the six sides: |w| less and more
// x, y and z by vf26, x and y widened by vf30.y. The distances' words or'ed: its sign says a corner is past a side (|w| - x is under zero, or a
// zero with its sign, just when x > |w|: VCLIP's compare). `odd`: not a number when an operand had exponent 255
// orig: (host) quad_draw_body's transform and its first VCLIPs
[[gnu::always_inline]] inline uint32_t quad_sides(QuadWork& w, const float* q, const float* v, const float* c, const float* r, const float* f, float& odd) {
    uint32_t any;
    register float x __asm__("fr1");
    __asm__ volatile(
        "psq_l 2,0(%[q]),0,0\n\tlfs 0,0(%[k])\n\tpsq_l 3,0(%[c]),0,0\n\tlfs 4,8(%[c])\n\tps_mul 5,2,0\n\tpsq_l 6,24(%[r]),0,0\n\tps_mul 7,3,0\n\t"
        "lfs 8,24(%[q])\n\tps_mul 9,4,0\n\tpsq_l 10,4(%[v]),0,0\n\tps_mul 11,6,0\n\tlfs 12,8(%[q])\n\tps_sub 13,5,7\n\tpsq_l 14,16(%[r]),0,0\n\t"
        "ps_mul 15,10,0\n\tps_merge00 16,12,8\n\tpsq_l 17,16(%[q]),0,0\n\tps_mul 18,14,0\n\tpsq_l 19,8(%[r]),0,0\n\tpsq_l 20,40(%[r]),0,0\n\t"
        "ps_muls1 21,13,15\n\tlfs 2,56(%[q])\n\tps_mul 3,16,0\n\tpsq_l 4,0(%[r]),0,0\n\tps_mul 6,19,0\n\tps_muls1 5,18,21\n\tps_sub 10,3,9\n\t"
        "lfs 12,40(%[q])\n\tps_mul 8,4,0\n\tpsq_l 14,56(%[r]),0,0\n\tps_muls1 13,11,21\n\tpsq_l 16,32(%[r]),0,0\n\tpsq_l 19,0(%[f]),0,0\n\tps_muls0 3,6,21\n\t"
        "lfs 1,4(%[k])\n\tps_mul 4,17,0\n\tps_muls0 17,8,21\n\tps_mul 21,20,0\n\tps_merge00 20,12,2\n\tps_muls1 2,10,15\n\tpsq_l 12,8(%[f]),0,0\n\t"
        "ps_mul 10,14,0\n\tps_add 14,3,13\n\tps_muls0 3,21,2\n\tps_sub 13,4,7\n\tps_mul 4,19,0\n\tps_mul 19,16,0\n\tps_add 16,14,3\n\tpsq_l 14,48(%[r]),0,0\n\t"
        "ps_add 3,17,5\n\tps_muls0 5,19,2\n\tps_mul 17,20,0\n\tps_add 20,16,10\n\tps_mul 16,12,0\n\tpsq_st 20,8(%[o]),0,0\n\tps_add 12,3,5\n\tps_mul 5,14,0\n\t"
        "psq_st 4,192(%[o]),0,0\n\tps_mul 3,20,16\n\tps_muls0 14,4,15\n\tps_add 20,12,5\n\tps_merge11 4,3,3\n\tps_muls1 12,13,15\n\tpsq_st 20,0(%[o]),0,0\n\t"
        "ps_mul 13,20,14\n\tps_abs 20,4\n\tps_sub 4,17,9\n\tps_muls0 17,8,12\n\tps_sub 9,20,13\n\tps_add 13,20,13\n\tpsq_st 9,64(%[o]),0,0\n\t"
        "psq_st 13,72(%[o]),0,0\n\tps_add 13,20,3\n\tps_sub 20,20,3\n\tps_muls1 3,18,12\n\tpsq_st 20,80(%[o]),0,0\n\tpsq_st 13,88(%[o]),0,0\n\t"
        "ps_muls0 13,6,12\n\tps_muls1 12,11,12\n\tps_add 17,17,3\n\tps_muls1 3,21,2\n\tps_add 13,13,12\n\tlwz 0,80(%[o])\n\tlwz 9,68(%[o])\n\t"
        "psq_l 12,32(%[q]),0,0\n\tps_muls1 2,19,2\n\tps_add 3,13,3\n\tlwz 10,76(%[o])\n\tps_mul 13,20,1\n\tlwz 11,72(%[o])\n\tps_add 20,17,2\n\t"
        "lwz 12,64(%[o])\n\tps_add 2,3,10\n\tps_mul 17,12,0\n\tor 12,12,9\n\tpsq_st 2,24(%[o]),0,0\n\tps_add 3,20,5\n\tpsq_st 3,16(%[o]),0,0\n\t"
        "ps_mul 12,2,16\n\tps_sub 20,17,7\n\tps_mul 2,3,14\n\tps_merge11 17,12,12\n\tps_mul 3,9,1\n\tps_muls1 9,20,15\n\tlwz 9,88(%[o])\n\tps_abs 20,17\n\t"
        "ps_muls1 17,4,15\n\tps_sub 4,20,2\n\tor 12,12,11\n\tpsq_st 4,96(%[o]),0,0\n\tps_add 2,20,2\n\tpsq_st 2,104(%[o]),0,0\n\tps_sub 2,20,12\n\t"
        "ps_add 12,20,12\n\tps_muls0 20,8,9\n\tps_madd 4,4,1,3\n\tpsq_st 2,112(%[o]),0,0\n\tps_muls0 3,6,9\n\tor 11,12,10\n\tpsq_st 12,120(%[o]),0,0\n\t"
        "ps_madd 12,2,1,13\n\tps_muls1 2,11,9\n\tlwz 10,104(%[o])\n\tlwz 12,108(%[o])\n\tps_muls1 13,18,9\n\tps_muls0 9,21,17\n\tps_add 2,3,2\n\t"
        "psq_l 3,48(%[q]),0,0\n\tor 11,11,0\n\tlwz 0,120(%[o])\n\tps_add 20,20,13\n\tps_muls0 13,19,17\n\tor 9,11,9\n\tps_add 2,2,9\n\tps_mul 9,3,0\n\t"
        "ps_muls1 3,19,17\n\tpsq_st 16,200(%[o]),0,0\n\tps_add 19,2,10\n\tps_add 2,20,13\n\tps_sub 20,9,7\n\tpsq_st 19,40(%[o]),0,0\n\tlwz 11,96(%[o])\n\t"
        "ps_mul 13,19,16\n\tps_add 9,2,5\n\tps_muls1 7,20,15\n\tps_merge11 19,13,13\n\tps_mul 2,9,14\n\tps_muls1 15,11,7\n\tor 11,9,11\n\tps_abs 20,19\n\t"
        "lwz 9,100(%[o])\n\tps_muls0 11,6,7\n\tpsq_st 9,32(%[o]),0,0\n\tps_muls1 19,21,17\n\tps_sub 6,20,2\n\tps_add 9,11,15\n\tor 11,11,9\n\tor 9,11,10\n\t"
        "ps_muls1 21,18,7\n\tps_sub 17,20,13\n\tpsq_st 6,128(%[o]),0,0\n\tps_add 11,9,19\n\tlwz 10,112(%[o])\n\tps_muls0 15,8,7\n\tor 11,9,12\n\t"
        "or 12,11,10\n\tps_add 18,20,2\n\tpsq_st 18,136(%[o]),0,0\n\tps_add 19,11,10\n\tps_add 9,15,21\n\tps_add 7,20,13\n\tpsq_st 17,144(%[o]),0,0\n\t"
        "psq_st 19,56(%[o]),0,0\n\tps_mul 8,19,16\n\tor 9,12,0\n\tps_add 2,9,3\n\tpsq_st 7,152(%[o]),0,0\n\tps_madd 18,6,1,4\n\tps_merge11 10,8,8\n\t"
        "lwz 10,132(%[o])\n\tlwz 11,128(%[o])\n\tps_add 11,2,5\n\tlwz 12,136(%[o])\n\tps_madd 21,17,1,12\n\tlwz 0,140(%[o])\n\tps_abs 15,10\n\tor 11,9,11\n\t"
        "ps_mul 20,11,14\n\tlwz 9,144(%[o])\n\tpsq_st 11,48(%[o]),0,0\n\tor 11,11,10\n\tps_sub 13,15,8\n\tps_sub 16,15,20\n\tlwz 10,152(%[o])\n\t"
        "ps_add 19,15,20\n\tpsq_st 16,160(%[o]),0,0\n\tor 11,11,12\n\tps_madd 9,13,1,21\n\tpsq_st 19,168(%[o]),0,0\n\tps_add 3,15,8\n\t"
        "psq_st 13,176(%[o]),0,0\n\tps_madd 7,16,1,18\n\tpsq_st 3,184(%[o]),0,0\n\tor 12,11,0\n\tor 0,12,9\n\tlwz 11,160(%[o])\n\tor 12,0,10\n\tor 9,12,11\n\t"
        "ps_add 4,7,9\n\tlwz 10,172(%[o])\n\tlwz 0,164(%[o])\n\tlwz 12,168(%[o])\n\tor 11,9,0\n\tor 9,11,12\n\tlwz 0,176(%[o])\n\tlwz 12,184(%[o])\n\t"
        "ps_sum0 %[odd],4,4,4\n\tor 11,9,10\n\tor 10,11,0\n\tor %[any],10,12\n\t"
        : [any] "=&r"(any), [odd] "=f"(x)
        : [k] "b"(kQuad), [v] "b"(v), [c] "b"(c), [r] "b"(r), [f] "b"(f), [q] "b"(q), [o] "b"(&w)
        : "fr0", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "fr14", "fr15", "fr16", "fr17", "fr18", "fr19", "fr20", "fr21", "r0", "r9", "r10", "r11", "r12", "memory");
    odd = x;
    return any;
}
// The packet of a quad on screen, all of its 0xd0 bytes: Q = vf31.x / w, the corners vf28 + clip Q as FTOI4 makes them (x and y 12.4, z's top byte
// the fog: w cut to 0 .. 255 by the paired store's own byte form, GQR2 as the SDK leaves it), (s, t) Q, the colours. The answer: not a number when
// an operand had exponent 255 or a corner's w is zero
// orig: (host) quad_draw_body's end
[[gnu::always_inline]] inline float quad_packet(uint32_t* p, const float* d, QuadWork& w, const float* x, const float* y) {
    register float odd __asm__("fr1");
    __asm__ volatile(
        "lis 0,4\n\tori 0,0,4\n\tmtspr 898,0\n\t"
        "lfs 3,0(%[x])\n\tlfs 0,0(%[k])\n\tpsq_l 4,8(%[y]),0,0\n\tlfs 5,12(%[c])\n\tlfs 6,28(%[c])\n\tps_mul 7,3,0\n\tlfd 8,48(%[k])\n\tps_mul 9,4,0\n\t"
        "lfd 10,32(%[k])\n\tps_merge00 11,5,6\n\tlwz 0,68(%[d])\n\tlfd 12,16(%[k])\n\tlfd 13,72(%[k])\n\tpsq_l 14,80(%[d]),0,0\n\tpsq_l 15,0(%[y]),0,0\n\t"
        "stfd 12,0(%[p])\n\tps_div 16,7,11\n\tlfd 17,88(%[k])\n\tpsq_l 18,16(%[c]),0,0\n\tlfs 19,44(%[c])\n\tlfs 3,60(%[c])\n\tstfd 10,16(%[p])\n\t"
        "psq_l 4,24(%[c]),0,0\n\tps_merge11 5,16,16\n\tps_merge00 6,19,3\n\tpsq_l 12,8(%[c]),0,0\n\tps_mul 11,15,0\n\tpsq_l 10,0(%[c]),0,0\n\t"
        "lfd 3,120(%[d])\n\tstfd 13,72(%[p])\n\tlwz 9,76(%[d])\n\tps_div 19,7,6\n\tstfd 8,40(%[p])\n\tlfd 15,24(%[k])\n\tstfs 5,140(%[p])\n\t"
        "stw 0,136(%[p])\n\tstfs 16,116(%[p])\n\tps_muls1 13,4,16\n\tlfs 1,4(%[k])\n\tlfd 7,64(%[k])\n\tps_muls0 6,10,16\n\tps_muls0 8,12,16\n\t"
        "psq_l 5,32(%[c]),0,0\n\tlfd 4,80(%[k])\n\tps_muls1 10,18,16\n\tlfd 12,112(%[d])\n\tps_add 18,9,13\n\tps_add 13,11,6\n\tlfs 2,8(%[k])\n\t"
        "ps_mul 6,14,0\n\tstfd 4,96(%[p])\n\tstfd 15,8(%[p])\n\tps_mul 14,11,1\n\tps_mul 4,13,2\n\tstfd 17,200(%[p])\n\tps_add 15,9,8\n\tlfd 13,40(%[k])\n\t"
        "lwz 10,64(%[d])\n\tps_add 17,11,10\n\tps_merge11 8,4,4\n\tpsq_l 10,48(%[c]),0,0\n\tfctiwz 4,4\n\tstfd 12,80(%[p])\n\tstfd 3,88(%[p])\n\t"
        "ps_mul 12,15,2\n\tfctiwz 3,8\n\tlwz 11,72(%[d])\n\tstfd 4,64(%[c])\n\tps_mul 8,18,2\n\tpsq_l 4,56(%[c]),0,0\n\tps_muls0 5,5,19\n\tstw 11,160(%[p])\n\t"
        "fctiwz 12,12\n\tps_madd 14,16,1,14\n\tstfd 7,64(%[p])\n\tstfd 3,72(%[c])\n\tps_muls1 7,10,19\n\tps_mul 3,17,2\n\tlfd 10,56(%[k])\n\t"
        "ps_muls0 17,6,16\n\tstfd 13,24(%[p])\n\tpsq_l 13,40(%[c]),0,0\n\tps_add 5,11,5\n\tstfd 10,56(%[p])\n\tfctiwz 10,3\n\tps_merge11 3,3,3\n\t"
        "stw 9,184(%[p])\n\tpsq_st 17,104(%[p]),0,0\n\tps_mul 17,9,1\n\tstfd 10,88(%[c])\n\tps_mul 10,5,2\n\tstfs 19,164(%[p])\n\tfctiwz 5,3\n\t"
        "lfd 3,128(%[d])\n\tps_muls1 4,4,19\n\tstfd 12,80(%[c])\n\tps_madd 12,6,1,14\n\tps_merge11 14,15,15\n\tstw 10,112(%[p])\n\tps_muls0 6,13,19\n\t"
        "stfd 3,32(%[p])\n\tfctiwz 15,10\n\tlwz 12,84(%[c])\n\tlfd 13,136(%[d])\n\tps_merge11 3,10,10\n\tpsq_l 10,88(%[d]),0,0\n\tps_add 11,11,7\n\t"
        "psq_l 7,96(%[d]),0,0\n\tps_add 6,9,6\n\tlwz 0,76(%[c])\n\tfctiwz 8,8\n\tfctiwz 3,3\n\tstfd 15,112(%[c])\n\tstfd 5,96(%[c])\n\tsrawi 11,12,4\n\t"
        "stfd 13,48(%[p])\n\tps_mul 15,7,0\n\tstfd 8,104(%[c])\n\tps_mul 5,6,2\n\tstfd 3,120(%[c])\n\tps_mul 13,11,2\n\tlwz 9,108(%[c])\n\tps_mul 7,10,0\n\t"
        "lwz 10,92(%[c])\n\tsrawi 12,9,4\n\tstw 11,124(%[p])\n\tps_merge11 8,13,13\n\tlwz 9,68(%[c])\n\tfctiwz 3,5\n\tps_add 11,9,4\n\t"
        "psq_l 10,104(%[d]),0,0\n\tfctiwz 5,13\n\tpsq_st 14,124(%[p]),1,2\n\tps_merge11 4,18,18\n\tlwz 11,100(%[c])\n\tstfd 3,128(%[c])\n\tps_mul 9,11,2\n\t"
        "stfd 5,136(%[c])\n\trlwimi 10,11,16,0,15\n\tlwz 11,132(%[c])\n\tstw 10,144(%[p])\n\tfctiwz 13,9\n\trlwimi 9,0,16,0,15\n\tfctiwz 14,8\n\t"
        "lwz 10,116(%[c])\n\tps_muls1 18,7,16\n\tlwz 0,124(%[c])\n\tps_merge11 3,11,11\n\tstw 12,148(%[p])\n\tpsq_st 4,148(%[p]),1,2\n\tsrawi 12,11,4\n\t"
        "ps_madd 5,15,1,12\n\tstfd 14,144(%[c])\n\tps_merge11 9,19,19\n\tstfd 13,152(%[c])\n\tps_madd 8,19,1,17\n\tlwz 11,156(%[c])\n\tsrawi 11,11,4\n\t"
        "psq_st 18,128(%[p]),0,0\n\tps_mul 16,10,0\n\tstfs 9,188(%[p])\n\tstw 12,172(%[p])\n\tps_madd 11,7,1,8\n\tstw 11,196(%[p])\n\tps_muls0 4,15,19\n\t"
        "lwz 12,140(%[c])\n\tps_muls1 12,16,19\n\tlwz 11,148(%[c])\n\tstw 9,120(%[p])\n\tpsq_st 12,176(%[p]),0,0\n\trlwimi 12,11,16,0,15\n\t"
        "psq_st 4,152(%[p]),0,0\n\trlwimi 10,0,16,0,15\n\tps_madd 14,16,1,11\n\tstw 10,168(%[p])\n\tstw 12,192(%[p])\n\tps_merge11 13,6,6\n\t"
        "psq_st 3,196(%[p]),1,2\n\tps_add 17,5,14\n\tps_sum0 %[odd],17,17,17\n\tpsq_st 13,172(%[p]),1,2\n\t"
        : [odd] "=f"(odd)
        : [k] "b"(kQuad), [c] "b"(&w), [y] "b"(y), [x] "b"(x), [d] "b"(d), [p] "b"(p)
        : "fr0", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "fr14", "fr15", "fr16", "fr17", "fr18", "fr19", "r0", "r9", "r10", "r11", "r12", "memory");
    return odd;
}
// orig: (host) the quad shown to whoever looks (step_fast.h), in the scope of its packets when it has some, as the form before does
[[gnu::always_inline]] inline void quad_seen(uint32_t desc, uint32_t matrix) {
    if (&g_quad_observer != nullptr && g_quad_observer != nullptr) g_quad_observer(desc, matrix);
}
// A quad partly past the guard band, its corners scaled by vf26 in `s`: its two triangles through the clipper
// orig: (host) quad_draw_body from its second VCLIPs on
[[gnu::noinline]] void quad_clipped(uint32_t desc, uint32_t matrix, const Vf* s) {
    const MrpFxScope fx(kMrpFxQuad, desc, matrix);
    quad_seen(desc, matrix);
    const Vf vf29 = lqc2(OV(0x0016cbf0));
    quad_gs_state(desc);
    uint32_t t8 = 0x70001c40, t8_other = 0x70001c40 + 0x120;
    const uint64_t rgba01 = ld(desc + 0x40), rgba23 = ld(desc + 0x48);
    const uint64_t uv0 = ld(desc + 0x50), uv1 = ld(desc + 0x58), uv2 = ld(desc + 0x60), uv3 = ld(desc + 0x68);
    const uint64_t c0 = rgba01 & 0xffffffffu, c1 = rgba01 >> 32, c2 = rgba23 & 0xffffffffu, c3 = rgba23 >> 32;
    const auto vert = [](uint32_t a, const Vf& p, uint64_t uv, uint64_t col) {
        sqc2(a, p);
        sd(a + 0x10, uv);
        sd(a + 0x18, col);
    };
    vert(t8, s[0], uv0, c0);
    vert(t8 + 0x60, s[0], uv0, c0);
    vert(t8 + 0x20, s[1], uv1, c1);
    vert(t8 + 0x40, s[2], uv2, c2);
    Vf corner;
    for (int i = 0; i < 4; ++i) corner.v[i] = mul(s[0].v[i], vf29.v[i]);
    tri_clip_draw(t8, t8_other, corner);
    vert(t8, s[1], uv1, c1);
    vert(t8 + 0x60, s[1], uv1, c1);
    vert(t8 + 0x20, s[2], uv2, c2);
    vert(t8 + 0x40, s[3], uv3, c3);
    for (int i = 0; i < 4; ++i) corner.v[i] = mul(s[1].v[i], vf29.v[i]);
    tri_clip_draw(t8, t8_other, corner);
}
// quad_draw_body on the console's own FPU, two floats at a time, its reads and writes in place. With every corner inside all six sides (most quads
// that are seen) nothing else is asked: the guard band's sides are vf26 alone, wider than the picture's by vf30.y (1.5; looked at), so the second
// test passes there too. Otherwise the reject and the guard band's test as the form before makes them, from the distances' signs. False, nothing
// that counts written, for what the console's FPU does not do as the VU0 (an operand with exponent 255, a corner with w zero) and for addresses
// the game never has: that form then
// orig: (host) 0x001fd228
template <bool kShape>
bool quad_draw_ps(uint32_t desc, uint32_t matrix) {
    const uint32_t cur = OV(0x001611c0), at = lwu(cur);
    if (__builtin_expect(((desc | matrix | at) & 15u) != 0, 0)) return false;
    QuadWork w;
    const float* const d = stepfast::rd<float>(desc);
    const float* q = d;
    alignas(8) float moved[16];
    if (matrix != 0) {
        bool ok;
        if constexpr (kShape) {
            Vec4 m[4];
            for (uint32_t r = 0; r < 4; ++r) m[r] = lvd::shape_row(matrix + 0x10 * r);
            ok = stepfast::points4(&m[0].x, d, moved);
        } else {
            ok = stepfast::points4(stepfast::rd<float>(matrix), d, moved);
        }
        if (!ok) return false;
        q = moved;
    }
    const float* const view = stepfast::rd<float>(OV(0x00160be0));
    float odd;
    const uint32_t any =
        quad_sides(w, q, view, &camera_view().position.ref().x, stepfast::rd<float>(OV(0x00166cc0)), stepfast::rd<float>(OV(0x0016cbc0)), odd);
    if (!stepfast::plain(odd)) return false;
    if (static_cast<int32_t>(any) < 0 || !(view[1] >= 1.0f)) {
        // (a corner's bits as VCLIP's: +x, -x, +y, -y, +z, -z)
        const auto past = [&w](int k) {
            const uint32_t* const s = w.side[k];
            return s[0] >> 31 | (s[2] >> 31) << 1 | (s[1] >> 31) << 2 | (s[3] >> 31) << 3 | (s[4] >> 31) << 4 | (s[6] >> 31) << 5;
        };
        uint32_t all = past(0);
        for (int k = 1; k < 4 && all != 0; ++k) {
            uint32_t b = past(k);
            if (static_cast<int32_t>(f2u(w.c[k][3]) ^ f2u(w.scale[3])) < 0) {  // (behind the eye: past both of a pair it has no bit of)
                if ((b & 3u) == 0) b |= 3u;
                if ((b & 0xcu) == 0) b |= 0xcu;
            }
            all &= b;
        }
        if (all != 0) {  // (all four past one side: nothing drawn)
            quad_seen(desc, matrix);
            return true;
        }
        Vf s[4];
        bool cut = false;
        for (int k = 0; k < 4; ++k) {
            for (int i = 0; i < 4; ++i) s[k].v[i] = w.c[k][i] * w.scale[i];
            const float lim = __builtin_fabsf(s[k].v[3]);
            cut |= __builtin_fabsf(s[k].v[0]) > lim || __builtin_fabsf(s[k].v[1]) > lim || __builtin_fabsf(s[k].v[2]) > lim;
        }
        if (cut) {
            quad_clipped(desc, matrix, s);
            return true;
        }
    }
    const MrpFxScope fx(kMrpFxQuad, desc, matrix);
    uint32_t* const p = stepfast::wr(at, 0xd0);
    stepfast::lines_new(p, 0xd0);
    // (not plain: the form before writes these same bytes again)
    if (!stepfast::plain(quad_packet(p, d, w, stepfast::rd<float>(OV(0x00160bf0)), stepfast::rd<float>(OV(0x0016cbe0))))) return false;
    quad_seen(desc, matrix);
    sw(cur, at + 0xd0);
    return true;
}
template <bool kShape>
[[gnu::noinline]] void quad_draw_other(uint32_t desc, uint32_t matrix) {
    quad_draw_body<kShape>(desc, matrix);
}
// orig: (host) RAC1_WIIU_STEP_FAST=2 (step_fast.h): both on the same quad: the packets' room, their pointer, the clipper's room in the scratchpad
template <bool kShape>
[[gnu::noinline]] void quad_draw_check(uint32_t desc, uint32_t matrix) {
    static stepfast::Check check("quad_draw");
    stepfast::State s;
    s.add(OV(0x001611c0), 4);
    s.add(lwu(OV(0x001611c0)), 0x2c0);
    s.add(0x70001c40u, 0x3c0);
    stepfast::compare(
        check, s, [&] { quad_draw_other<kShape>(desc, matrix); },
        [&] {
            if (quad_draw_ps<kShape>(desc, matrix)) return;
            ++check.other;
            quad_draw_other<kShape>(desc, matrix);
        });
}
template <bool kShape>
[[gnu::always_inline]] inline void quad_draw_any(uint32_t desc, uint32_t matrix) {
    const int mode = stepfast::mode();
    if (mode == 2) return quad_draw_check<kShape>(desc, matrix);
    if (mode == 1 && quad_draw_ps<kShape>(desc, matrix)) return;
    quad_draw_other<kShape>(desc, matrix);
}
}  // namespace

// orig: 0x001fd228 (the work in quad_draw_ps above, or in the form before)
void quad_draw(uint32_t desc, uint32_t matrix) { quad_draw_any<false>(desc, matrix); }
// orig: 0x001fd228
void quad_draw_shape(uint32_t desc, uint32_t matrix) { quad_draw_any<true>(desc, matrix); }
#else
// orig: 0x001fd228
void quad_draw(uint32_t desc, uint32_t matrix) { quad_draw_body<false>(desc, matrix); }

// `matrix` a shape's (or a volume's) matrix
// orig: 0x001fd228
void quad_draw_shape(uint32_t desc, uint32_t matrix) { quad_draw_body<true>(desc, matrix); }
#endif

// orig: 0x001f9660
void decals_draw() {
    const uint32_t d = ee_stack_alloc(0x90);
    const uint64_t tex0 = effect_tex0(0);
    sd(d + 0x78, tex0);
    sd(d + 0x80, 0x0000ff9000000260ull);
    sd(d + 0x70, 5);
    sd(d + 0x88, 0x8000000044ull);
    for (uint32_t k = 0; k < 4; ++k) {
        swc1(d + 0x50 + 8 * k, lwc1(OV(0x0016c7e0) + 0x10 * k + 8));
        swc1(d + 0x54 + 8 * k, lwc1(OV(0x0016c7e0) + 0x10 * k + 0xc));
        sw(d + 0x40 + 4 * k, 0x40808080);
    }
    int32_t i = 0;
    if (lw(OV(0x0015f434)) > 0) {
        do {
            Vec4 n = V(OV(0x0016e090) + static_cast<uint32_t>(i) * 0x20);
            vec3_set_length(n, n, 1.0f);
            ++i;
            const uint32_t e = OV(0x0016e080) + static_cast<uint32_t>(i - 1) * 0x20;
            const float size = lwc1(e + 0xc);
            for (uint32_t k = 0; k < 4; ++k) {  // the corner moved along the plane: (o - n (o . n)) x size
                const float ox = lwc1(OV(0x0016c7e0) + 0x10 * k), oy = lwc1(OV(0x0016c7e0) + 0x10 * k + 4);
                const float dn = fpu_add(fpu_mul(ox, n.x), fpu_mul(oy, n.y));
                const uint32_t c = d + 0x10 * k;
                lq_sq(c, e);
                swc1(c, fpu_add(lwc1(c), fpu_mul(fpu_sub(ox, fpu_mul(n.x, dn)), size)));
                swc1(c + 4, fpu_add(lwc1(c + 4), fpu_mul(fpu_sub(oy, fpu_mul(n.y, dn)), size)));
                swc1(c + 8, fpu_sub(lwc1(c + 8), fpu_mul(fpu_mul(n.z, dn), size)));
            }
            quad_draw(d, 0);
        } while (i < lw(OV(0x0015f434)));
    }
    ee_stack_free(0x90);
}

}  // namespace rac1
