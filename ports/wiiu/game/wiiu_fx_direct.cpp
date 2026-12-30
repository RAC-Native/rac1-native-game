// See wiiu_fx_direct.h. The program: src/game/ovl/particles_vu1_body.inc (its registers' names here).
#include <ports/wiiu/game/wiiu_fx_direct.h>

#include <algorithm>
#include <cstring>

namespace rac1 {

namespace {
// orig: (host) the VU1's data memory as the 32-bit words it is made of, and as their floats
const uint32_t* words(const VUState& st, uint32_t qw) { return reinterpret_cast<const uint32_t*>(st.mem.data()) + 4 * qw; }
const float* floats(const VUState& st, uint32_t qw) { return reinterpret_cast<const float*>(st.mem.data()) + 4 * qw; }

// a PACKED GIF tag of one loop with its own PRIM and these registers: its PRIM, else -1
// orig: (host)
int32_t tag_prim(const VUVector& v, uint32_t nreg, uint32_t regs_lo, uint32_t regs_hi, uint32_t type) {
    const uint32_t w0 = v.u[0], w1 = v.u[1];
    if ((w0 & 0x7fffu) != 1u || (w1 >> 26 & 3u) != 0u || (w1 >> 14 & 1u) == 0u || w1 >> 28 != nreg || v.u[2] != regs_lo || v.u[3] != regs_hi) return -1;
    const uint32_t prim = w1 >> 15 & 0x7ffu;
    return (prim & 7u) == type ? static_cast<int32_t>(prim) : -1;
}

// a particle's kind: the halfword of its first quadword's w. 0 a sprite turned on the screen, above it one of turned size in the world,
// -2 a streak, the other negatives a line
int kind_of(const uint32_t* w) { return static_cast<int16_t>(w[3] & 0xffffu); }

#if defined(__WIIU__)
// a cache line about to be written whole: not read from memory first
inline void line_zero(void* p) { __asm__ volatile("dcbz 0,%0" : : "r"(p) : "memory"); }
#else
inline void line_zero(void*) {}
#endif

// orig: (host) R, G, B, A in memory, from the four words of a packed RGBAQ
inline uint32_t rgba_bytes(const uint32_t* w) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return (w[0] & 0xffu) << 24 | (w[1] & 0xffu) << 16 | (w[2] & 0xffu) << 8 | (w[3] & 0xffu);
#else
    return (w[0] & 0xffu) | (w[1] & 0xffu) << 8 | (w[2] & 0xffu) << 16 | (w[3] & 0xffu) << 24;
#endif
}

inline void put(FxV& o, float x, float y, float z, float s, float t, float q, uint32_t rgba) {
    line_zero(&o);
    o.wp[0] = x;
    o.wp[1] = y;
    o.wp[2] = z;
    o.fog = 1.0f;  // (the packets' F: W 1 as FTOI4 leaves it; no particle's PRIM has FGE)
    o.stq[0] = s;
    o.stq[1] = t;
    o.stq[2] = q;
    std::memcpy(o.rgba, &rgba, 4);
}
}  // namespace

bool fx_particles_chunk(const VUState& st, const FxParticleView* V, FxChunk& c) {
    const auto& vf = st.vf;
    if (static_cast<uint16_t>(st.vi[14]) != 0x3ffu) return false;  // (the constants not loaded: start 0 sets it)
    c = FxChunk{};
    c.from = (static_cast<uint32_t>(static_cast<uint16_t>(st.vi[15])) + 0x200u) & 0x3ffu;
    if (c.from > 0x380u) return false;
    c.count = words(st, c.from + 2)[3] & 0xffffu;
    if (c.count < 4 || c.count > 0x80u) return false;
    const uint32_t* const W = words(st, c.from);
    uint32_t p = 0;
    bool streaks = false;
    while (p < c.count) {
        const int t = kind_of(W + 4 * p);
        if (t == -2) {
            p += 6;
            ++c.quads;
            streaks = true;
        } else if (t < 0) {
            p += 4;
            ++c.lines;
        } else {
            p += 4;
            ++c.quads;
        }
    }
    if (p != c.count) return false;  // (the program would run past its chunk: its own guard deals with it)
    // the packets' tags: A+D (ALPHA_1), A+D (TEX0_1), RGBAQ, then ST, XYZF2 four times; the streaks' RGBAQ again before the third; the
    // lines' A+D (ALPHA_1), RGBAQ, XYZF2, RGBAQ, XYZF2
    const int32_t pq = tag_prim(vf[16], 11, 0x242421eeu, 0x00000424u, 4), pl = tag_prim(vf[17], 5, 0x0004141eu, 0u, 1),
                  ps = tag_prim(vf[18], 12, 0x142421eeu, 0x00004242u, 4);
    if ((c.quads != 0 && pq < 0) || (c.lines != 0 && pl < 0) || (streaks && ps < 0)) return false;
    if ((vf[19].u[2] & 0xffu) != 0x42u || (c.quads != 0 && (vf[20].u[2] & 0xffu) != 0x06u)) return false;
    c.prim_quad = static_cast<uint32_t>(pq);
    c.prim_line = static_cast<uint32_t>(pl);
    c.prim_streak = static_cast<uint32_t>(ps);
    if (((c.quads != 0 ? c.prim_quad : 0u) | (c.lines != 0 ? c.prim_line : 0u) | (streaks ? c.prim_streak : 0u)) & 0x320u) return false;  // (FGE, FST, CTXT)
    if (V == nullptr) return true;
    for (uint32_t i = 0; i < 16; ++i)
        if (vf[28 + i / 4].f[i % 4] != V->m[i]) return false;
    return vf[25].f[0] == V->k && vf[26].f[0] == V->off[0] && vf[26].f[1] == V->off[1] && vf[26].f[2] == V->off[2];
}

FxCorners g_fx_corners;
int mrp_fx_direct_mode();     // (src/game/render/mrp_fx.h: RAC1_WIIU_FX_PARTICLES)
bool mrp_world_gx2_fx_cut();  // (mrp_world_gx2.h)

void fx_particles_write(const VUState& st, const FxParticleView& V, const FxChunk& c, FxV* out, uint32_t first, std::vector<FxRun>& runs) {
    const auto& vf = st.vf;
    const float m03 = V.m[3], m13 = V.m[7], m23 = V.m[11], m33 = V.m[15];
    const float ax = vf[27].f[0], ay = vf[27].f[1];
    const float cx = V.cam[0], cy = V.cam[1], cz = V.cam[2];
    const float ix0 = V.ix[0], ix1 = V.ix[1], ix2 = V.ix[2], iy0 = V.iy[0], iy1 = V.iy[1], iy2 = V.iy[2];
    const float s0 = vf[21].f[0], t0 = vf[21].f[1], q0 = vf[21].f[2], s1 = vf[22].f[0], t1 = vf[22].f[1], q1 = vf[22].f[2];
    const float s2 = vf[23].f[0], t2 = vf[23].f[1], q2 = vf[23].f[2], s3 = vf[24].f[0], t3 = vf[24].f[1], q3 = vf[24].f[2];
    const uint64_t alpha_hi = static_cast<uint64_t>(vf[19].u[1]) << 32;
    const float* f = floats(st, c.from);
    const uint32_t* w = words(st, c.from);
    const uint32_t* const end = w + 4 * c.count;
    {  // (FxCorners: written when they change, that is once)
        FxCorners& k = g_fx_corners;
        if (k.s[0] != s0 || k.s[1] != s1 || k.s[2] != s2 || k.s[3] != s3 || k.t[0] != t0 || k.t[1] != t1 || k.t[2] != t2 || k.t[3] != t3 || !k.square) {
            k = FxCorners{{s0, s1, s2, s3}, {t0, t1, t2, t3}, false};
            k.square = q0 == 1.0f && q1 == 1.0f && q2 == 1.0f && q3 == 1.0f && __builtin_fabsf(s3 - (s1 + (s2 - s0))) < 1e-5f && __builtin_fabsf(t3 - (t1 + (t2 - t0))) < 1e-5f;
        }
    }
    // (the marks: a turned square of the screen's or the world's, none of whose corners `away` moved. Both ways compared, RAC1_WIIU_FX_PARTICLES=2,
    // the runs keep their packets' PRIM)
    const bool marks = mrp_fx_direct_mode() == 1 && mrp_world_gx2_fx_cut();
    const bool square = marks && g_fx_corners.square;
    const uint32_t whole = marks ? c.prim_quad & ~kFxPrimIip : c.prim_quad, cut = square ? c.prim_quad | kFxPrimIip : whole;
    // (a corner's S, T, Q times its clip w: the GS interpolates them straight across the screen)
    auto away = [](float x) { return x > 1e-9f ? x : 1e-9f; };
    uint32_t at = first;
    size_t cur = SIZE_MAX;  // the run being made
    auto run = [&](uint8_t kind, uint32_t prim, uint64_t tex0, uint32_t alpha, uint32_t n, uint32_t top) {  // (`top`: its colours' greatest alpha)
        const uint64_t a = alpha_hi | alpha;
        if (cur == SIZE_MAX || runs[cur].tex0 != tex0 || runs[cur].alpha != a || runs[cur].prim != prim) {
            cur = runs.size();
            runs.push_back(FxRun{kind, prim, tex0, a, at, 0, 0});
        }
        runs[cur].count += n;
        if (top > runs[cur].amax) runs[cur].amax = static_cast<uint8_t>(top);
        at += n;
    };
    while (w != end) {
        const int kind = kind_of(w);
        const float x = f[0], y = f[1], z = f[2];
        if (kind == 0) {  // its corners a turned square on the screen, all at the centre's depth
            const float cw = m03 * x + m13 * y + m23 * z + m33;
            const float sn = f[8], cs = f[9];
            const float dx = cw * (ax * sn), dy = cw * (ay * cs), ex = -(cw * cs), ey = cw * (ay * sn);
            const float a0 = dx * ix0 + dy * iy0, a1 = dx * ix1 + dy * iy1, a2 = dx * ix2 + dy * iy2;
            const float b0 = ex * ix0 + ey * iy0, b1 = ex * ix1 + ey * iy1, b2 = ex * ix2 + ey * iy2;
            const float px = cx + x, py = cy + y, pz = cz + z;
            const uint32_t rgba = rgba_bytes(w + 4);
            put(out[0], px + a0, py + a1, pz + a2, s0, t0, q0, rgba);
            put(out[1], px + b0, py + b1, pz + b2, s1, t1, q1, rgba);
            put(out[2], px - b0, py - b1, pz - b2, s2, t2, q2, rgba);
            put(out[3], px - a0, py - a1, pz - a2, s3, t3, q3, rgba);
            run(kFxvQuads, cut, w[12] | static_cast<uint64_t>(w[13]) << 32, static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(w[10] & 0xffffu))), 4,
                w[7] & 0xffu);
            out += 4;
            w += 16;
            f += 16;
        } else if (kind > 0) {  // a turned square flat in the world
            const float cw = m03 * x + m13 * y + m23 * z + m33;
            const float ox = f[8], oy = f[9];
            const float wa = m03 * ox + m13 * oy, wb = m13 * ox - m03 * oy;  // (what the corners' offsets add to the clip w)
            const float px = cx + x, py = cy + y, pz = cz + z;
            const float w0 = away(cw + wa), w1 = away(cw + wb), w2 = away(cw - wb), w3 = away(cw - wa);
            const uint32_t rgba = rgba_bytes(w + 4);
            put(out[0], px + ox, py + oy, pz, s0 * w0, t0 * w0, q0 * w0, rgba);
            put(out[1], px - oy, py + ox, pz, s1 * w1, t1 * w1, q1 * w1, rgba);
            put(out[2], px + oy, py - ox, pz, s2 * w2, t2 * w2, q2 * w2, rgba);
            put(out[3], px - ox, py - oy, pz, s3 * w3, t3 * w3, q3 * w3, rgba);
            const bool front = cw - __builtin_fabsf(wa) > 1e-9f && cw - __builtin_fabsf(wb) > 1e-9f;
            run(kFxvQuads, front ? cut : whole, w[12] | static_cast<uint64_t>(w[13]) << 32, static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(w[10] & 0xffffu))), 4,
                w[7] & 0xffu);
            out += 4;
            w += 16;
            f += 16;
        } else if (kind == -2) {  // a streak: two ends, its width across them, the far one's scaled
            const float ex = f[4], ey = f[5], ez = f[6], es = f[7];
            const float vx = f[8], vy = f[9], vz = f[10];
            const float ux = vx * es, uy = vy * es, uz = vz * es;
            const float wp = m03 * x + m13 * y + m23 * z + m33, we = m03 * ex + m13 * ey + m23 * ez + m33;
            const float wv = m03 * vx + m13 * vy + m23 * vz, wu = wv * es;
            const float px = cx + x, py = cy + y, pz = cz + z, gx = cx + ex, gy = cy + ey, gz = cz + ez;
            const float w0 = away(wp + wv), w1 = away(wp - wv), w2 = away(we + wu), w3 = away(we - wu);
            const uint32_t far = rgba_bytes(w + 16), near = (c.prim_streak & 8u) != 0 ? rgba_bytes(w + 12) : far;  // (IIP 0: its triangles' last corner's)
            put(out[0], px + vx, py + vy, pz + vz, s0 * w0, t0 * w0, q0 * w0, near);
            put(out[1], px - vx, py - vy, pz - vz, s1 * w1, t1 * w1, q1 * w1, near);
            put(out[2], gx + ux, gy + uy, gz + uz, s2 * w2, t2 * w2, q2 * w2, far);
            put(out[3], gx - ux, gy - uy, gz - uz, s3 * w3, t3 * w3, q3 * w3, far);
            run(kFxvQuads, marks ? c.prim_streak & ~kFxPrimIip : c.prim_streak, w[20] | static_cast<uint64_t>(w[21]) << 32, static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(w[22] & 0xffffu))), 4,
                std::max(w[15] & 0xffu, w[19] & 0xffu));
            out += 4;
            w += 24;
            f += 24;
        } else {  // a line, untextured: its two ends
            put(out[0], cx + x, cy + y, cz + z, 0.0f, 0.0f, 1.0f, rgba_bytes(w + 4));
            put(out[1], cx + f[8], cy + f[9], cz + f[10], 0.0f, 0.0f, 1.0f, rgba_bytes(w + 12));
            run(kFxvLines, c.prim_line, 0, 0x44u, 2, std::max(w[7] & 0xffu, w[15] & 0xffu));
            out += 2;
            w += 16;
            f += 16;
        }
    }
}

void fx_particles_end(const VUState& st, const FxChunk& c, FxEnd& end) {
    end = FxEnd{};
    const uint32_t* w = words(st, c.from);
    const uint32_t* const stop = w + 4 * c.count;
    const uint32_t *last = w, *last_quad = nullptr;
    while (w != stop) {
        last = w;
        const int k = kind_of(w);
        if (k >= 0 || k == -2) last_quad = w;
        w += k == -2 ? 24 : 16;
    }
    const uint64_t alpha_hi = static_cast<uint64_t>(st.vf[19].u[1]) << 32;
    auto half = [](uint32_t v) { return static_cast<uint64_t>(static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v & 0xffffu)))); };
    const int k = kind_of(last);
    const uint32_t* col = last + 4;
    if (k == -2) {
        end.prim = c.prim_streak;
        end.alpha = alpha_hi | half(last[22]);
        col = last + 16;
    } else if (k < 0) {
        end.prim = c.prim_line;
        end.alpha = alpha_hi | 0x44u;
        col = last + 12;
    } else {
        end.prim = c.prim_quad;
        end.alpha = alpha_hi | half(last[10]);
    }
    for (int l = 0; l < 4; ++l) end.rgba[l] = static_cast<uint8_t>(col[l]);
    if (last_quad != nullptr) {
        const uint32_t* t = kind_of(last_quad) == -2 ? last_quad + 20 : last_quad + 12;
        end.tex0 = t[0] | static_cast<uint64_t>(t[1]) << 32;
        for (int l = 0; l < 3; ++l) end.stq[l] = st.vf[24].f[l];
        end.quads = true;
    }
}

bool fx_surface_batch(const VUState& st, uint32_t start, FxSurface& s) {
    s = FxSurface{};
    s.x = st.xtop & 0x3ffu;
    s.start = start;
    const uint32_t* const t = words(st, s.x);
    const uint32_t w0 = t[0], w1 = t[1];
    s.n = w0 & 0x7fffu;
    if (s.n < 3 || s.n > 0x150u || s.x + 1 + 3 * s.n > 0x400u) return false;
    // one packet: EOP, PRE, PACKED, ST RGBAQ XYZF2
    if ((w0 >> 15 & 1u) == 0u || (w1 >> 14 & 1u) == 0u || (w1 >> 26 & 3u) != 0u || w1 >> 28 != 3u || (t[2] & 0xfffu) != 0x412u) return false;
    s.prim = w1 >> 15 & 0x7ffu;
    s.type = s.prim & 7u;
    return s.type >= 3 && s.type <= 5 && (s.prim & 0x100u) == 0u;  // (UV coordinates: never seen)
}

void fx_surface_view_key(const VUState& st, float key[21]) {
    std::memcpy(key, &st.vf[18], 64);
    key[16] = st.vf[31].f[3];
    std::memcpy(key + 17, &st.vf[30], 16);
}

bool fx_surface_view_is(const VUState& st, const FxSurfaceView& V) {
    float key[21];
    fx_surface_view_key(st, key);
    return std::memcmp(key, V.key, sizeof key) == 0;
}

uint8_t fx_surface_write(const VUState& st, const FxSurface& s, const FxSurfaceView& V, bool fog, FxV* out, uint8_t* sides, uint8_t& amax) {
    const auto& vf = st.vf;
    const float x0 = V.x[0], x1 = V.x[1], x2 = V.x[2], x3 = V.x[3], y0 = V.y[0], y1 = V.y[1], y2 = V.y[2], y3 = V.y[3];
    const float z0 = V.z[0], z1 = V.z[1], z2 = V.z[2], z3 = V.z[3], w0 = V.w[0], w1 = V.w[1], w2 = V.w[2], w3 = V.w[3];
    const float off3 = vf[30].f[3], fog0 = vf[7].f[0], fog1 = vf[7].f[1];
    const float *const c0 = vf[22].f, *const c1 = vf[23].f, *const c2 = vf[24].f, *const c3 = vf[25].f;
    const bool clip = s.start == 0xe;
    const float* f = floats(st, s.x + 1);
    const uint32_t* w = words(st, s.x + 1);
    uint32_t all = 0, top = 0;
    for (uint32_t i = 0; i < s.n; ++i, f += 12, w += 12, ++out) {
        const float px = f[8], py = f[9], pz = f[10];
        const float hw = w0 * px + w1 * py + w2 * pz + w3;
        const float hx = x0 * px + x1 * py + x2 * pz + x3, hy = y0 * px + y1 * py + y2 * pz + y3, hz = z0 * px + z1 * py + z2 * pz + z3;
        const float lim = 4096.0f * hw;
        uint32_t o = hw > 0.0f && hx >= 0.0f && hx < lim && hy >= 0.0f && hy < lim && hz >= 0.0f && hz < 16777216.0f * hw ? 0u : kFxOutFrame;
        if (clip) {
            const float cx = c0[0] * px + c1[0] * py + c2[0] * pz + c3[0], cy = c0[1] * px + c1[1] * py + c2[1] * pz + c3[1];
            const float cz = c0[2] * px + c1[2] * py + c2[2] * pz + c3[2], cw = c0[3] * px + c1[3] * py + c2[3] * pz + c3[3];
            const float aw = __builtin_fabsf(cw), nw = -aw;
            if (cx > aw) o |= 1u;
            if (cx < nw) o |= 2u;
            if (cy > aw) o |= 4u;
            if (cy < nw) o |= 8u;
            if (cz < nw) o |= 16u;
        }
        sides[i] = static_cast<uint8_t>(o);
        all |= o;
        float fw = 1.0f;
        if (fog) {  // (the packet's F: the integer part, eight bits)
            fw = V.sign * hw + off3;
            fw = fw > fog0 ? fw : fog0;
            fw = fw < fog1 ? fw : fog1;
            fw = fw > 0.0f ? static_cast<float>(static_cast<int32_t>(fw) & 0xff) : 0.0f;
        }
        float gx = px, gy = py, gz = pz;
        if (!V.same) {
            const double dx = px, dy = py, dz = pz;
            double ux = V.u[0][0] * dx + V.u[0][1] * dy + V.u[0][2] * dz + V.u[0][3], uy = V.u[1][0] * dx + V.u[1][1] * dy + V.u[1][2] * dz + V.u[1][3];
            double uz = V.u[2][0] * dx + V.u[2][1] * dy + V.u[2][2] * dz + V.u[2][3];
            if (!V.affine) {
                const double uw = V.u[3][0] * dx + V.u[3][1] * dy + V.u[3][2] * dz + V.u[3][3];
                const double iw = __builtin_fabs(uw) > 1e-30 ? 1.0 / uw : 1.0;
                ux *= iw;
                uy *= iw;
                uz *= iw;
            }
            gx = static_cast<float>(ux);
            gy = static_cast<float>(uy);
            gz = static_cast<float>(uz);
        }
        const float q = f[2];
        const uint32_t rgba = rgba_bytes(w + 4);
        put(*out, gx, gy, gz, f[0], f[1], q != 0.0f ? q : 1.0f, rgba);
        out->fog = fw;
        top = std::max(top, w[7] & 0xffu);
    }
    amax = static_cast<uint8_t>(top);
    return static_cast<uint8_t>(all);
}

namespace {
// orig: (host) the triangles in their order: want(a, b, c) the ones taken
template <class W>
inline uint32_t surface_pick(const FxSurface& s, uint32_t at, uint16_t* ix, W want) {
    uint16_t* const from = ix;
    const uint32_t step = s.type == 3 ? 3 : 1;
    for (uint32_t i = 0; i + 2 < s.n; i += step) {
        const uint32_t a = s.type == 5 ? 0 : i;
        if (!want(a, i + 1, i + 2)) continue;
        ix[0] = static_cast<uint16_t>(at + a);
        ix[1] = static_cast<uint16_t>(at + i + 1);
        ix[2] = static_cast<uint16_t>(at + i + 2);
        ix += 3;
    }
    return static_cast<uint32_t>(ix - from);
}
}  // namespace

uint32_t fx_surface_fans(const FxSurface& s, const uint8_t* sides, uint32_t at, uint16_t* ix) {
    return surface_pick(s, at, ix, [sides](uint32_t a, uint32_t b, uint32_t c) {
        return ((sides[a] | sides[b] | sides[c]) & kFxOutBand) != 0 && (sides[a] & sides[b] & sides[c] & kFxOutBand) == 0;  // (not wholly past one side)
    });
}

uint32_t fx_surface_whole(const FxSurface& s, uint8_t all, const uint8_t* sides, uint32_t at, uint16_t* ix) {
    if (all == 0) return surface_pick(s, at, ix, [](uint32_t, uint32_t, uint32_t) { return true; });
    return surface_pick(s, at, ix, [sides](uint32_t a, uint32_t b, uint32_t c) { return (sides[a] | sides[b] | sides[c]) == 0; });
}

// orig: (host) see wiiu_fx_direct.h
void fx_kick_vertex(const FxKickView& V, double X, double Y, uint32_t z, double s, double t, double q, uint32_t rgba, float fog, FxV* o) {
    const double Z = z;
    const double hw = V.a[3] * X + V.b[3] * Y + V.c[3] * Z + V.d[3];
    const double hx = V.a[0] * X + V.b[0] * Y + V.c[0] * Z + V.d[0], hy = V.a[1] * X + V.b[1] * Y + V.c[1] * Z + V.d[1];
    const double hz = V.a[2] * X + V.b[2] * Y + V.c[2] * Z + V.d[2];
    const double r = __builtin_fabs(hw) > 1e-30 ? 1.0 / hw : 0.0, w = r > 1e-9 ? r : 1e-9;
    put(*o, static_cast<float>(hx * r + V.base[0]), static_cast<float>(hy * r + V.base[1]), static_cast<float>(hz * r + V.base[2]), static_cast<float>(s * w),
        static_cast<float>(t * w), static_cast<float>(q * w), rgba);
    o->fog = fog;
#if defined(__WIIU__)
    __asm__ volatile("dcbf 0,%0" : : "r"(o) : "memory");
#endif
}

}  // namespace rac1
