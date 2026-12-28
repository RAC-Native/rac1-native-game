// The collision module (moved from ovl_1e_1f.cpp unchanged): segment_collide 0x1efc70, the nearest hit of a segment with
// the level's collision and the mobys, and its cache of the mobys' collision meshes (RAC1_PERF_COLL_MESH).
#include <game/ovl/moby_fields.h>
#include <game/collision/collide_common.h>
#include <game/collision/collide_hit.h>
#include <game/bridge/guard.h>
#if defined(__WIIU__)
#include <game/collision/collide_fast.h>
#endif
#if defined(__WIIU__)
#include <platform/per_thread.h>
#endif
#include <game/ovl/hit_hook.h>
#include <bit>
#include <cstdio>
#include <vector>

namespace rac1 {
using namespace collide_detail;

namespace {
// (host) RAC1_PERF_COLL_MESH (default off: about 2 us saved a use, a few uses a frame on the PC; 1 on, 2 on and the reuse printed
// every 5000 uses): a moby's collision mesh turned into the world by segment_collide_v (each vertex: the rows scaled, three VU0
// multiply-adds) is a function of the rows', the scale's bits and the vertex words alone: the result kept per moby with those bits
// and a copy of the words, and used again while all of them are the same (most mobys do not move; floor probes and sound lines
// test the same ones every frame) - the same values. The outcodes, which depend on the segment, are still made per call.
struct MeshCacheEntry {
    uint32_t m = 0, vbase = 0, nb = 0;
    uint32_t key[10] = {};
    std::vector<uint32_t> raw;
    std::vector<L3> w;
};
struct MeshCache {
    static constexpr uint32_t kN = 128;
    MeshCacheEntry e[kN];
};
#if defined(__WIIU__)
// (the Wii U's default 1 - 2026-11-01, its game step: the mobys' meshes a measurable part of the collisions -, the PC's 0)
int mesh_cache_mode() {
#if defined(__WIIU__) && !defined(RAC1_VU0_EXACT)
    static const int on = std::getenv("RAC1_PERF_COLL_MESH") != nullptr ? std::atoi(std::getenv("RAC1_PERF_COLL_MESH")) : 1;
#else
    static const int on = std::getenv("RAC1_PERF_COLL_MESH") != nullptr ? std::atoi(std::getenv("RAC1_PERF_COLL_MESH")) : 0;
#endif
    return on;
}
MeshCache& mesh_cache() {
#if defined(__WIIU__)  // (no thread_local on the Wii U: src/platform/per_thread.h)
    static platform::PerThread<MeshCache, 4> c;
    return c.get();
#else
    static thread_local MeshCache c{};
    return c;
#endif
#else
int mesh_cache_mode() {
    static const int on = std::getenv("RAC1_PERF_COLL_MESH") != nullptr ? std::atoi(std::getenv("RAC1_PERF_COLL_MESH")) : 0;
    return on;
}
MeshCache& mesh_cache() {
    static thread_local MeshCache c{};
    return c;
#endif
}
}  // namespace

// Nearest hit of the segment start -> end with the level collision and the mobys (hand-written VU0
// macro code). The 4-unit cells the segment passes are listed in order (per-axis crossings at
// SPR + 0x3000/0x3200/0x3400 merged into (t, packed cell) at SPR + 0x3800, ending with t = 1);
// unless flags & 1 their chunks are fetched (double-buffered) and their triangles hit where the
// segment crosses them (front faces unless flags & 0x10), nearest t kept in vf24. Then the mobys
// of the grid cells along the segment (only those flagged 0x4000 when flags & 9): bounding sphere
// near the segment, triangles as above, primitives (spheres, joint spheres, vertical cylinders,
// joint capsules: the entry point). Writes the hit to 0x173e40 as sphere_collide (no pushed-out
// position) and returns 1; a moby hit flagged 0x4000 also gets a contact record (with `rec`).
// The original's lists (0x70003000 .. 0x70003fff) are kept in a stack image with the same layout (SegLists: the addresses
// below are the original's, read and written in the image), its chunk buffers and vertices on the stack as sphere_collide's
// (stage 5, task C2c); the joint positions moby_pose_matrices leaves at 0x70000000 are still read from the scratchpad, and a
// long segment's lists (126 cells crossed or more) are also written there, as the original leaves them.
// orig: 0x001efc70
int32_t segment_collide_v(const Vec4& start, const Vec4& end, uint32_t flags, uint32_t ignore, const uint32_t* rec) {
    const SprScope spr_scope(SprScopeId::SegmentCollide);  // (RAC1_BRIDGE_GUARD=spr: the scratchpad's data flow, src/game/bridge/guard.h)
    if (__builtin_expect(coll_jointless_on(), false)) coll_jointless_scan_level();
    const uint32_t SPR = 0x70000000u, OUTB = OV(0x00173e40), GRID = OV(0x0019b7e0);
    const int32_t q0 = lw(OUTB + 0x10);
    const L3 s0f = L3{start.x, start.y, start.z}, e0f = L3{end.x, end.y, end.z};
#if defined(__WIIU__)
    const int fast = stepfast::mode();  // (RAC1_WIIU_STEP_FAST: collide_fast.h)
    const bool inside = fast != 0 && seg_inside(start, end);  // (the two tests of that below passed, and no operand for these first operations to clamp)
    L3 mn = s0f, mx = e0f;
    if (!inside) {
        mn = L3{fminv(s0f.x, e0f.x), fminv(s0f.y, e0f.y), fminv(s0f.z, e0f.z)};
        mx = L3{fmaxv(s0f.x, e0f.x), fmaxv(s0f.y, e0f.y), fmaxv(s0f.z, e0f.z)};
    }
    const L3 ps = inside ? cmuls(s0f, 1024.0f) : muls(s0f, 1024.0f), pe = inside ? cmuls(e0f, 1024.0f) : muls(e0f, 1024.0f);
#else
    const L3 mn = L3{fminv(s0f.x, e0f.x), fminv(s0f.y, e0f.y), fminv(s0f.z, e0f.z)};
    const L3 mx = L3{fmaxv(s0f.x, e0f.x), fmaxv(s0f.y, e0f.y), fmaxv(s0f.z, e0f.z)};
    const L3 ps = muls(s0f, 1024.0f), pe = muls(e0f, 1024.0f);   // vf30 / vf31
#endif
    // vf28 / vf29 are the contact registers (g_vu) the other routines store from: this one loads the end points into them
    // (lqc2 at 0x1efc74 / 0x1efc7c) and converts them in place (vftoi0 at 0x1efd08 / 0x1efd20), before its first exits, so
    // every return leaves them so (a later contact that sets only vf25 / vf26 stores these, not an older contact's)
    const int32_t is[3] = {qftoi0(ps.x), qftoi0(ps.y), qftoi0(ps.z)};
    const int32_t ie[3] = {qftoi0(pe.x), qftoi0(pe.y), qftoi0(pe.z)};
    const L3 is_f = L3{u2f(static_cast<uint32_t>(is[0])), u2f(static_cast<uint32_t>(is[1])), u2f(static_cast<uint32_t>(is[2]))};
    const L3 ie_f = L3{u2f(static_cast<uint32_t>(ie[0])), u2f(static_cast<uint32_t>(ie[1])), u2f(static_cast<uint32_t>(ie[2]))};
    g_vu.v28 = s0f;
    g_vu.v29 = e0f;
    if (q0 < 0) return 0;
    const uint32_t query = static_cast<uint32_t>(q0 + 1);
    sw(OUTB + 0x10, query);
    if (__builtin_expect(g_coll_query_hook != nullptr, false)) g_coll_query_hook(3);
    g_vu.v28 = is_f;
#if defined(__WIIU__)
    if (!inside)
#endif
    if (neg(qsub(mn.x, 0.0f)) || neg(qsub(mn.y, 0.0f)) || neg(qsub(mn.z, 0.0f))) return 0;
    const uint32_t tree = lwu(OUTB);
    g_vu.v29 = ie_f;
#if defined(__WIIU__)
    if (!inside)
#endif
    if (!(neg(qsub(mx.x, 1024.0f)) && neg(qsub(mx.y, 1024.0f)) && neg(qsub(mx.z, 1024.0f)))) return 0;
#if defined(__WIIU__)
    const L3 seg = inside ? csub3(pe, ps) : sub3(pe, ps);
#else
    const L3 seg = sub3(pe, ps);   // vf13
#endif
    const L3 zero{0.0f, 0.0f, 0.0f};
    uint32_t s5 = 0, s6 = 0;
    // vf25..vf27 from the previous contact; vf28 / vf29 still hold the end points as integers
    L3 v25 = g_vu.v25, v26 = g_vu.v26, v27 = g_vu.v27;
    L3 v28 = is_f;
    L3 v29 = ie_f;
    float best = 1.0f;   // vf24.x
    const uint32_t c0[3] = {static_cast<uint32_t>(is[0]) >> 12, static_cast<uint32_t>(is[1]) >> 12, static_cast<uint32_t>(is[2]) >> 12};
    const uint32_t c1[3] = {static_cast<uint32_t>(ie[0]) >> 12, static_cast<uint32_t>(ie[1]) >> 12, static_cast<uint32_t>(ie[2]) >> 12};
    uint32_t cellw = (c0[0] & 0xff) | (c0[1] & 0xff) << 8 | (c0[2] & 0xff) << 16;
    SegLists img;            // 0x70003000 .. 0x70003fff
    CollChunkBufs bufs{};    // 0x70000000 / 0x70001000
    CollVerts verts{};       // 0x70002000 (kept across chunks and mobys, as the original's scratchpad words)
    // an axis with more crossings than its 0x200 bytes of room (127 and the terminator: a segment over 508 units along it)
    // ran into the next list in the original, and the merge then read the words there, the posing's at 0x70003600 ..
    // among them: the image starts as the scratchpad's words then, so that the same words are read. With 126 crossings
    // or more in all (which that includes) the lists reach past 0x70003600 / 0x70003c00, words the original leaves in the
    // scratchpad: the image's writes then go there too (SegLists::through)
    uint32_t crossings = 0;
    for (uint32_t ax = 0; ax < 3; ++ax) crossings += static_cast<uint32_t>(std::abs(static_cast<int32_t>(c1[ax]) - static_cast<int32_t>(c0[ax])));
    const bool long_segment = crossings >= 126;
#if defined(__WIIU__)
    // the level's cells one at a time, each looked at where the scene has it (seg_level), in place of the lists and the buffers below
    const CollTreeScene* const plain = inside && (flags & 1) == 0 && !long_segment && seg_cells_on() ? coll_scene_tree_plain(tree) : nullptr;
    const bool lists = plain == nullptr || fast == 2;
    SegNear hit{0, 1.0f, v25, v26, v27, v28, v29};
    uint32_t seen = 0;     // the cells it came to
    bool unmade = false;   // the buffers' words and the vertices of those cells are not there: seg_level_left makes them for who reads them
    if (plain != nullptr) {
        if (crossings == 0 && is[0] == ie[0] && is[1] == ie[1] && is[2] == ie[2]) return 0;
        CellSteps steps(ps, seg, c0, c1, 0, 3);
        seen = seg_level(*plain, steps, ps, pe, seg, flags, hit);
        if (!lists) s6 = hit.what, best = hit.best, v25 = hit.v25, v26 = hit.v26, v27 = hit.v27, v28 = hit.v28, v29 = hit.v29, unmade = true;
    }
#endif
    if (long_segment) img.load_from_spr();
#if defined(__WIIU__)
    CollTreeSrc cells(tree, (flags & 1) == 0 && lists);
    if (lists) {
#endif
    img.sw(SPR + 0x3800, 0);
    img.sw(SPR + 0x3804, cellw);
#if !defined(__WIIU__)
    CollTreeSrc cells(tree, (flags & 1) == 0);  // (the collision scene's or EE memory's: collision_scene.h)
#endif
    if ((flags & 1) == 0) {
        const CollTreeScene::Cell chunk = cells.cell(static_cast<int32_t>(c0[0] & 0xffff), static_cast<int32_t>(c0[1]), static_cast<int32_t>(c0[2]));
        bufs.clear_head(0);
        if (chunk.word != 0) cells.fetch(bufs, 0, chunk);
    }
    uint32_t list = SPR + 0x3800;
    if (c0[0] != c1[0] || c0[1] != c1[1] || c0[2] != c1[2]) {
        // crossings per axis: the t of each cell boundary passed, clamped to [0, 1]
        int32_t total = 0;
        const float sv[3] = {seg.x, seg.y, seg.z}, st[3] = {ps.x, ps.y, ps.z};
        if (!long_segment) img.sw(SPR + 0x3ffc, 0);  // (the step bytes' word: its fourth byte is never written nor read)
        for (uint32_t ax = 0; ax < 3; ++ax) {
            const float q = qdiv(1.0f, sv[ax]);
            int32_t a = static_cast<int32_t>(c0[ax]), b = static_cast<int32_t>(c1[ax]), d = 1;
            if (b - a < 0) {
                ++a;
                ++b;
                d = -1;
            }
            uint32_t out = SPR + 0x3000 + ax * 0x200;
            if (a != b) {
                for (a += d;; a += d) {
                    float t = qsub(static_cast<float>(a << 12), st[ax]);
                    t = qmul(t, q);
                    ++total;
                    int32_t tb = static_cast<int32_t>(fbits(t));
                    tb = std::max(std::min(tb, 0x3f800000), 0);
                    img.sw(out, static_cast<uint32_t>(tb));
                    out += 4;
                    if (a == b) break;
                }
            }
            img.sw(out, 0x50000000u);
            img.sb(SPR + 0x3ffc + ax, static_cast<uint32_t>(d));
        }
        // merged, nearest first: each step moves the packed cell along its axis
        const uint32_t dx = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(img.lbu(SPR + 0x3ffc))));
        const uint32_t dy = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(img.lbu(SPR + 0x3ffd)))) << 8;
        const uint32_t dz = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(img.lbu(SPR + 0x3ffe)))) << 16;
        uint32_t px = SPR + 0x3000, py = SPR + 0x3200, pz = SPR + 0x3400;
        for (; total > 0; --total) {
            const int32_t tx = static_cast<int32_t>(img.lw(px)), ty = static_cast<int32_t>(img.lw(py)), tz = static_cast<int32_t>(img.lw(pz));
            list += 8;
            if (ty - tx < 0) {
                if (tz - ty < 0) {
                    img.sw(list, static_cast<uint32_t>(tz));
                    cellw += dz;
                    pz += 4;
                } else {
                    img.sw(list, static_cast<uint32_t>(ty));
                    cellw += dy;
                    py += 4;
                }
            } else if (tz - tx < 0) {
                img.sw(list, static_cast<uint32_t>(tz));
                cellw += dz;
                pz += 4;
            } else {
                img.sw(list, static_cast<uint32_t>(tx));
                cellw += dx;
                px += 4;
            }
            img.sw(list + 4, cellw);
        }
    } else {
        // one cell: nothing to do when the end points coincide
        const int32_t d0 = is[0] - ie[0], d1 = is[1] - ie[1], d2 = is[2] - ie[2];
        if ((static_cast<uint64_t>(static_cast<uint32_t>(d0 | d1)) | (static_cast<uint64_t>(static_cast<uint32_t>(d1 | d2)) << 32)) == 0) return 0;
    }
    img.sw(list + 8, 0x3f800000u);  // (sd: t = 1, cell 0)
    img.sw(list + 0xc, 0);
    if (!long_segment) img.sw(list + 0x10, 0);  // (the level's look-ahead reads the word past the terminator and drops it: defined in the stack image; when long_segment loaded the scratchpad, w[] is already defined and the original does not write +0x10)
#if defined(__WIIU__)
    }
#endif
    // triangles [tri, tend) (tri_word(t): the word of bytes a, b, c, flags) over `verts` (relative to org; the segment
    // relative: a, b)
    auto tri_scan = [&](uint32_t tri, uint32_t tend, auto&& tri_word, const L3& a, const L3& b, const L3& org, uint32_t obj) {
        for (; tri != tend;) {
            const uint32_t tw = tri_word(tri);
            const CollVerts::Vert& c0 = verts[tw & 0xff];
            const CollVerts::Vert& c1 = verts[(tw >> 8) & 0xff];
            const CollVerts::Vert& c2 = verts[(tw >> 16) & 0xff];
            const uint32_t tf = tw >> 24;
            tri += 4;
            if ((c0.oc & c1.oc & c2.oc) != 0) continue;
            if ((flags & 0x80 & tf) != 0) continue;
            // (RAC1_PERF_VU_CLAMP: the vertices clamped once as they are read; seg, a, b, best are VU results, org a cell's integer
            // coordinates: every operand below clean)
            const L3 v1 = cl3v(c0.p);
            const L3 e2 = csub3(cl3v(c1.p), v1), e3 = csub3(cl3v(c2.p), v1);
            if ((flags & 0x20) != 0 && (((flags >> 8) ^ tf) & 0x1f) == 0) continue;
            const L3 n = copm(e3, e2);
            const float sn = chsum(cmul3(seg, n));
            const float ds = chsum(cmul3(csub3(v1, a), n)), de = chsum(cmul3(csub3(v1, b), n));
            const float q = qdiv(ds, sn);
            if ((flags & 0x10) == 0 && (!neg(ds) || static_cast<int32_t>(fbits(de)) <= 0)) continue;
            if (!neg(u2f(fbits(ds) ^ fbits(de)))) continue;
            const L3 hp = cmadds(cmuls(csub3(a, v1), 1.0f), seg, q);
            const L3 wv1 = cadd3(v1, org);
            const float s7 = chsum(cmul3(copm(hp, e2), n)), s8 = chsum(cmul3(copm(e3, hp), n));
            const float s9 = chsum(cmul3(copm(csub3(hp, e2), csub3(e3, e2)), n));
            const float gain = csub(best, q);
            if (neg(s7) || neg(s8) || neg(s9) || static_cast<int32_t>(fbits(gain)) <= 0) continue;
            s6 = tf + 0x1000;
            s5 = obj;
            best = qadd(0.0f, q);
            v25 = add3(hp, wv1);
            v26 = add3(n, zero);
            v27 = add3(zero, wv1);
            v28 = add3(e2, wv1);
            v29 = add3(e3, wv1);
        }
    };
#if defined(__WIIU__)
    const auto make_left = [&] {
        CollTreeSrc src(tree);
        seg_level_left(src, CellSteps(ps, seg, c0, c1, 0, 3), ps, seg, seen, bufs, verts);
        unmade = false;
    };
    // the same scan over words in the host's memory, by operations on results alone (seg, a, b, best, the vertices): each made when it is
    // first asked for, the quotient after the two ends' sides
    auto tris_crossed = [&](const uint32_t* tri, const uint32_t* tend, const L3& a, const L3& b, const L3& org, uint32_t obj) {
        const L3 A = a, B = b, D = seg;
        const uint32_t fl = flags;
        for (; tri != tend; ++tri) {
            const uint32_t tw = *tri, tf = tw >> 24;
            if (__builtin_expect(unmade, 1) && __builtin_expect((tw & 0xff) >= verts.n || ((tw >> 8) & 0xff) >= verts.n || ((tw >> 16) & 0xff) >= verts.n, 0)) make_left();
            const CollVerts::Vert &c0 = verts[tw & 0xff], &c1 = verts[(tw >> 8) & 0xff], &c2 = verts[(tw >> 16) & 0xff];
            if ((c0.oc & c1.oc & c2.oc) != 0 || (fl & 0x80 & tf) != 0) continue;
            if ((fl & 0x20) != 0 && (((fl >> 8) ^ tf) & 0x1f) == 0) continue;
            const L3 v1 = c0.p;
            const L3 e2 = csub3(c1.p, v1), e3 = csub3(c2.p, v1);
            const L3 n = copm(e3, e2);
            const float de = chsum(cmul3(csub3(v1, B), n));
            if ((fl & 0x10) == 0 && !(de > 0.0f)) continue;
            const float ds = chsum(cmul3(csub3(v1, A), n));
            if ((fl & 0x10) == 0 ? !below(ds) : below(ds) == below(de)) continue;
            const float q = cdiv(ds, chsum(cmul3(D, n)));
            if (!(best - q > 0.0f)) continue;
            const L3 hp = cmadds(csub3(A, v1), D, q);
            if (below(chsum(cmul3(copm(hp, e2), n))) || below(chsum(cmul3(copm(e3, hp), n))) || below(chsum(cmul3(copm(csub3(hp, e2), csub3(e3, e2)), n)))) continue;
            const L3 wv1 = cadd3(v1, org);
            s6 = tf + 0x1000;
            s5 = obj;
            best = cadd(0.0f, q);
            v25 = cadd3(hp, wv1);
            v26 = cadd3(n, zero);
            v27 = cadd3(zero, wv1);
            v28 = cadd3(e2, wv1);
            v29 = cadd3(e3, wv1);
        }
    };
    // =2: that scan against the one before it, on the same state
    auto tris_both = [&](const uint32_t* tri, const uint32_t* tend, uint32_t t0, auto&& word, const L3& a, const L3& b, const L3& org, uint32_t obj) {
        struct Near {
            uint32_t s5, s6;
            float best;
            L3 v25, v26, v27, v28, v29;
        };
        const Near was{s5, s6, best, v25, v26, v27, v28, v29};
        tris_crossed(tri, tend, a, b, org, obj);
        const Near now{s5, s6, best, v25, v26, v27, v28, v29};
        s5 = was.s5, s6 = was.s6, best = was.best, v25 = was.v25, v26 = was.v26, v27 = was.v27, v28 = was.v28, v29 = was.v29;
        tri_scan(t0, t0 + static_cast<uint32_t>(tend - tri) * 4, word, a, b, org, obj);
        const Near then{s5, s6, best, v25, v26, v27, v28, v29};
        g_tris_check.note(std::memcmp(&now, &then, sizeof now) == 0);
    };
    if (!lists) {
    } else if (fast != 0 && (flags & 1) == 0 && !long_segment) {  // (a long one's lists may hold words that are no result)
        // the walk below, by operations on results alone, the words of a chunk read in its buffer
        uint32_t buf = 1;
        for (uint32_t e = SPR + 0x3800;; e += 8) {
            const uint32_t t = img.lw(e), tnext = img.lw(e + 8), cw = img.lw(e + 4);
            if (t == 0x3f800000u) break;
            if (s6 != 0 && !(static_cast<int64_t>(static_cast<uint64_t>(fbits(best)) << 32) - static_cast<int64_t>(static_cast<uint64_t>(t) << 32) > 0)) break;
            const uint32_t ncw = img.lw(e + 0xc);
            buf ^= 1;
            if (tnext != 0x3f800000u) {
                const CollTreeScene::Cell chunk = cells.cell(static_cast<int32_t>(ncw & 0xff), static_cast<int32_t>((ncw >> 8) & 0xff), static_cast<int32_t>(ncw >> 16));
                const uint32_t other = buf ^ 1;
                bufs.clear_head(other);
                if (chunk.word != 0) cells.fetch(bufs, other, chunk);
            }
            const uint32_t* const w = bufs.w[buf];
            const uint32_t head = w[0], nt = head & 0xffu, nv = (head >> 16) & 0xffu, nq = head >> 24;
            if (nv == 0) continue;
            const float ta = stepfast::daz(u2f(t)), tb = stepfast::daz(u2f(tnext));  // (a crossing's t: 0 .. 1)
            const L3 pin = cadd3(cmuls(seg, ta), ps), pout = cadd3(cmuls(seg, tb), ps);
            const int32_t ci[3] = {static_cast<int32_t>(((cw & 0xff) << 12) + 0x800), static_cast<int32_t>((((cw >> 8) & 0xff) << 12) + 0x800), static_cast<int32_t>((((cw >> 16) & 0xff) << 12) + 0x800)};
            const L3 org = L3{static_cast<float>(ci[0]), static_cast<float>(ci[1]), static_cast<float>(ci[2])};
            const int32_t ri[3] = {qftoi0(pin.x) - ci[0], qftoi0(pin.y) - ci[1], qftoi0(pin.z) - ci[2]};
            const int32_t ro[3] = {qftoi0(pout.x) - ci[0], qftoi0(pout.y) - ci[1], qftoi0(pout.z) - ci[2]};
            int16_t blo[3], bhi[3];
            for (uint32_t k = 0; k < 3; ++k) {
                blo[k] = h16(std::min(ri[k], ro[k]) - 1);
                bhi[k] = h16(std::max(ri[k], ro[k]) + 1);
            }
            const L3 a = csub3(ps, org), b = csub3(pe, org);
            coll_chunk_vertices(bufs, buf, blo, bhi, verts);
            auto word = [&bufs, buf](uint32_t tt) { return bufs.word(buf, tt); };
            const uint32_t* const tris = w + 1 + nv;
            const uint32_t t0 = 4 + nv * 4;
            if (fast == 2) tris_both(tris, tris + nt, t0, word, a, b, org, tree);
            else tris_crossed(tris, tris + nt, a, b, org, tree);
            if (nq == 0) continue;
            coll_chunk_quads(bufs, buf, t0, t0 + nt * 4, nq);
            if (fast == 2) tris_both(tris, tris + nq, t0, word, a, b, org, tree);
            else tris_crossed(tris, tris + nq, a, b, org, tree);
        }
    } else
#endif
    if ((flags & 1) == 0) {
        uint32_t buf = 1;  // the entry's chunk buffer (0x70000000 + buf * 0x1000 in the original): the first entry's is 0
        for (uint32_t e = SPR + 0x3800;; e += 8) {
            const uint32_t t = img.lw(e), tnext = img.lw(e + 8), cw = img.lw(e + 4);
            if (t == 0x3f800000u) break;
            if (s6 != 0 && !(static_cast<int64_t>(static_cast<uint64_t>(fbits(best)) << 32) - static_cast<int64_t>(static_cast<uint64_t>(t) << 32) > 0)) break;
            const uint32_t ncw = img.lw(e + 0xc);
            buf ^= 1;
            if (tnext != 0x3f800000u) {
                const CollTreeScene::Cell chunk = cells.cell(static_cast<int32_t>(ncw & 0xff), static_cast<int32_t>((ncw >> 8) & 0xff), static_cast<int32_t>(ncw >> 16));
                const uint32_t other = buf ^ 1;
                bufs.clear_head(other);
                if (chunk.word != 0) cells.fetch(bufs, other, chunk);
            }
            const uint32_t nv = bufs.byte(buf, 2);
            const L3 pin = madds(muls(seg, u2f(t)), ps, 1.0f), pout = madds(muls(seg, u2f(tnext)), ps, 1.0f);
            if (nv == 0) continue;
            const int32_t ci[3] = {static_cast<int32_t>(((cw & 0xff) << 12) + 0x800), static_cast<int32_t>((((cw >> 8) & 0xff) << 12) + 0x800), static_cast<int32_t>((((cw >> 16) & 0xff) << 12) + 0x800)};
            const L3 org = L3{static_cast<float>(ci[0]), static_cast<float>(ci[1]), static_cast<float>(ci[2])};
            const int32_t ri[3] = {qftoi0(pin.x) - ci[0], qftoi0(pin.y) - ci[1], qftoi0(pin.z) - ci[2]};
            const int32_t ro[3] = {qftoi0(pout.x) - ci[0], qftoi0(pout.y) - ci[1], qftoi0(pout.z) - ci[2]};
            int16_t blo[3], bhi[3];
            for (uint32_t k = 0; k < 3; ++k) {
                blo[k] = h16(std::min(ri[k], ro[k]) - 1);
                bhi[k] = h16(std::max(ri[k], ro[k]) + 1);
            }
            const L3 a = sub3(ps, org), b = sub3(pe, org);
            coll_chunk_vertices(bufs, buf, blo, bhi, verts);
            auto word = [&bufs, buf](uint32_t tt) { return bufs.word(buf, tt); };
            const uint32_t t0 = 4 + nv * 4;
            const uint32_t tend = t0 + bufs.byte(buf, 0) * 4;
            tri_scan(t0, tend, word, a, b, org, tree);
            const uint32_t nq = bufs.byte(buf, 3);
            if (nq == 0) continue;
            coll_chunk_quads(bufs, buf, t0, tend, nq);
            tri_scan(t0, t0 + nq * 4, word, a, b, org, tree);
        }
    }
#if defined(__WIIU__)
    if (plain != nullptr && lists) {  // (=2: that walk against this one, and what it would leave against what this one left)
        const SegNear was{s6, best, v25, v26, v27, v28, v29};
        CollChunkBufs b2{};
        CollVerts v2{};
        CollTreeSrc src(tree);
        seg_level_left(src, CellSteps(ps, seg, c0, c1, 0, 3), ps, seg, seen, b2, v2);
        bool same = std::memcmp(&was, &hit, sizeof was) == 0 && v2.n == verts.n && std::memcmp(v2.v, verts.v, v2.n * sizeof v2.v[0]) == 0;
        for (uint32_t b = 0; b < 2; ++b) same = same && b2.used[b] == bufs.used[b] && std::memcmp(b2.w[b], bufs.w[b], b2.used[b] * 4) == 0;
        g_level_check.note(same);
    }
#endif
    // the mobys: grid cells (16 units) along the segment, from the cells list
    s5 = 0;
    const float len2 = hsum(mul3(seg, seg));
    const float inv2 = qdiv(1.0f, len2);
#if defined(__WIIU__)
    if (lists)
#endif
    {
        auto gcell = [](uint32_t cw) {
            const uint32_t x = (cw & 0xff) >> 2, y = ((cw >> 8) & 0xff) >> 2;
            return x | y << 16;
        };
        uint32_t cur = gcell(img.lhu(SPR + 0x3804));
        img.sw(SPR + 0x3800, cur);
        uint32_t out = SPR + 0x3804;
        for (uint32_t e = SPR + 0x3808; img.lw(e) != 0x3f800000u; e += 8) {
            const uint32_t g = gcell(img.lhu(e + 4));
            if (g == cur) continue;
            img.sw(out, g);
            cur = g;
            out += 4;
        }
        img.sw(out, 0xffffffffu);
    }
#if defined(__WIIU__)
    if (plain != nullptr) {  // (the same cells, from their own crossings: every fourth side of those of x and y)
        CellSteps steps(ps, seg, c0, c1, 2, 2);
        uint32_t at = (0x3800u - 0x3000u) / 4;
        bool same = true;
        for (float t = 0.0f; t != 1.0f; t = steps.next(), ++at) {
            const uint32_t g = (steps.cellw & 0xffu) | (steps.cellw >> 8 & 0xffu) << 16;
            if (lists) same = same && img.w[at] == g;
            else img.w[at] = g;
        }
        if (lists) g_level_check.note(same && img.w[at] == 0xffffffffu);
        else img.w[at] = 0xffffffffu;
    }
#endif
    const L3 sdir = muls(seg, inv2);   // vf21
    const uint32_t mobys = lwu(OV(0x00166c00u - 0x6c28));
    uint32_t s0 = SPR;
#if defined(__WIIU__)
    const MobyWalk walk(GRID, mobys);
    const SegReach reach(ps, add3(zero, ps), seg, sdir);
#endif
    // the joint positions a primitive record reads through s0: while s0 is still the scratchpad and no moby_pose_matrices of
    // this query ran (a moby without joints in the selected set), the original reads the chunk buffers' words there
    bool posed = false;
    const uint32_t heroes = rec != nullptr || (flags & ~0x10u) == 0 ? g_hit_heroes.count : 0;
#if defined(__WIIU__)
    auto jword = [&](uint32_t a) {
        if (!posed && unmade) make_left();
        return !posed ? bufs.spr_word(a) : lwu(a);
    };
#else
    auto jword = [&](uint32_t a) { return !posed ? bufs.spr_word(a) : lwu(a); };
#endif
    auto jl3 = [&](uint32_t a) { return L3{u2f(jword(a)), u2f(jword(a + 4)), u2f(jword(a + 8))}; };
    for (uint32_t ce = SPR + 0x3800;; ce += 4) {
        const uint32_t gv = img.lw(ce);
        if (static_cast<int32_t>(gv) < 0) break;
        const uint32_t c = GRID + (gv >> 8) + ((gv & 0xffff) << 2);
        uint32_t id = (static_cast<uint32_t>(lhu(c)) << 5) + GRID + 0x4000;
        const uint32_t cend = id + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(lbu(c + 2))) * 2);
        img.sw(ce, cend);
#if defined(__WIIU__)
        ReachTold told;
        for (uint32_t next = id, other = 0;; id = next) {
            bool near = false;  // (the sphere tested, and in reach: the ones out of it passed over)
            if (fast == 1 && walk.ok) id = seg_next(walk, reach, id, cend, best, near);
            uint32_t m;
            if (id != cend) {
                m = (static_cast<uint32_t>(lhu(id)) << 8) + mobys;
                next = id + 2;
            } else if (other != heroes) {
                m = g_hit_heroes.moby[other++];  // (a duel's: hit_hook.h)
                next = id;
                near = false;
            } else {
                break;
            }
            if (m == ignore) continue;
            if (!near) {
                near = seg_reaches(m, ps, seg, sdir, best);
                if (fast == 2 && walk.ok && id != cend) reach_check(told, id, near, [&](bool& sure) { return seg_next(walk, reach, id, cend, best, sure); });
            }
            if (!near || ((flags & 9) != 0 && (lhu(m + 0x34) & 0x4000) == 0)) continue;
            const uint32_t col = lwu(m + 0x94);
            if (col == 0) continue;
#else
        for (uint32_t other = 0; id != cend || other != heroes;) {
            uint32_t m;
            if (id != cend) m = (static_cast<uint32_t>(lhu(id)) << 8) + mobys, id += 2;
            else m = g_hit_heroes.moby[other++];  // (a duel's: hit_hook.h)
            if (m == ignore) continue;
            const L3 cm = l3(m);
            const float rr = qmul(lwc1(m + 0xc), lwc1(m + 0xc));
            const uint32_t col = lwu(m + 0x94);
            if ((flags & 9) != 0 && (lhu(m + 0x34) & 0x4000) == 0) continue;
            // nearest point of the segment (up to the best hit) to the bounding sphere
            float t = hsum(mul3(sub3(cm, ps), sdir));
            t = fminv(fmaxv(t, 0.0f), best);
            const L3 np = sub3(madds(add3(zero, ps), seg, t), cm);
            const L3 nq = mul3(np, np);
            const float ov = qmadd(qmadd(qsub(nq.x, rr), 1.0f, nq.y), 1.0f, nq.z);
            if (col == 0) continue;
            if (static_cast<int32_t>(fbits(ov)) > 0) continue;
#endif
            const uint32_t prev = moby_query_stamp(m);
            moby_set_query_stamp(m, query);
            if (prev == query) continue;
            const uint32_t nj = lhu(col + ((flags & 4) == 0 ? 2u : 0u));
            const uint32_t vbytes = lwu(col + 0xc);
            if (nj != 0) {
                if (((flags & 2) == 0 ? 1u : 0u) == vbytes) continue;
                const uint32_t key = moby_pose_key(m);
                const uint32_t ring = lwu(OUTB + 8);
                const uint32_t bufs = lwu(OUTB + 4);
                bool cached = false;
                for (uint32_t i = 0; i < 8; ++i) {
                    if (lwu(ring + i * 8) == key) {
                        cached = true;
                        s0 = bufs + i * 0x800;
                        break;
                    }
                }
                if (!cached) {
                    const uint32_t slot = lwu(OUTB + 0xc);
                    sw(OUTB + 0xc, (slot + 1) & 7);
                    sw(ring + slot * 8, key);
                    sw(ring + slot * 8 + 4, query);
                    moby_pose_matrices(m, static_cast<int32_t>(nj), static_cast<int32_t>(lwu(OUTB + 4) + (slot << 11)), m, ce);
                    s0 = SPR;
                    posed = true;
                }
            }
            const L3 mp = muls(l3(m + 0x10), 1024.0f);
            const L3 R0 = l3(m + 0xc0), R1 = l3(m + 0xd0), R2 = l3(m + 0xe0);
            const float sc = lwc1(m + 0x2c);
            if (vbytes != 0) {
                const L3 a = sub3(ps, mp), b = sub3(pe, mp);
                const L3 S0 = muls(R0, sc), S1 = muls(R1, sc), S2 = muls(R2, sc);
                const L3 vlo = L3{fminv(a.x, b.x), fminv(a.y, b.y), fminv(a.z, b.z)};
                const L3 vhi = L3{fmaxv(a.x, b.x), fmaxv(a.y, b.y), fmaxv(a.z, b.z)};
                const uint32_t vbase = col + lwu(col + 4) + 0x10;
                int32_t k = 0;
#if defined(__WIIU__)
                const uint32_t tb = lwu(col + 8);
                if (const uint32_t n = fast != 0 && ((vbytes | tb) & 3u) == 0 ? verts_count(vbase, vbytes) : 0; n != 0) {
                    verts_turned(verts.room(n), stepfast::rd(vbase), n, S0, S1, S2, vlo, vhi);  // (less than the cache below asks for a look)
                    if (fast == 2) verts_check(verts, vbase, n, S0, S1, S2, vlo, vhi);
                    const uint32_t t0 = vbase + vbytes;
                    const uint32_t* const tris = stepfast::rd(t0);
                    if (fast == 2) tris_both(tris, tris + (tb >> 2), t0, coll_tri_word_ee, a, b, mp, m);
                    else tris_crossed(tris, tris + (tb >> 2), a, b, mp, m);
                } else {
#endif
                const uint32_t nb = (vbytes + 0xf) & ~0xfu;   // the bytes the loop below reads (vbytes as a count > 0)
                const MeshCacheEntry* ce = nullptr;
                if (mesh_cache_mode() != 0 && static_cast<int32_t>(vbytes) > 0 && nb <= 0x1000 && (vbase & 3) == 0) {
                    const uint32_t key[10] = {fbits(R0.x), fbits(R0.y), fbits(R0.z), fbits(R1.x), fbits(R1.y), fbits(R1.z),
                                              fbits(R2.x), fbits(R2.y), fbits(R2.z), fbits(sc)};
                    const void* rp = ee_ram_ptr_read(vbase);
                    MeshCacheEntry& e = mesh_cache().e[(m >> 8) & (MeshCache::kN - 1)];
                    static const bool stats = mesh_cache_mode() == 2;
                    static thread_local uint32_t n_call = 0, n_miss = 0;
                    if (stats && ++n_call % 5000 == 0) std::fprintf(stderr, "[meshcache] %u uses, %u made\n", n_call, n_miss);
                    if (!(e.m == m && e.vbase == vbase && e.nb == nb && std::memcmp(e.key, key, sizeof key) == 0 &&
                          std::memcmp(e.raw.data(), rp, nb) == 0)) {
                        ++n_miss;
                        e.m = m;
                        e.vbase = vbase;
                        e.nb = nb;
                        std::memcpy(e.key, key, sizeof key);
                        e.raw.resize(nb / 4);
                        std::memcpy(e.raw.data(), rp, nb);
                        e.w.resize(nb / 8);
                        for (uint32_t i = 0; i < nb / 8; ++i) {
                            const uint32_t va = vbase + i * 8;
                            const L3 v = L3{static_cast<float>(lh(va)), static_cast<float>(lh(va + 2)), static_cast<float>(lh(va + 4))};
                            e.w[i] = madds(madds(muls(S0, v.x), S1, v.y), S2, v.z);
                        }
                    }
                    ce = &e;
                }
                if (ce != nullptr) {
                    for (uint32_t i = 0; i < nb / 8; ++i) {
                        const L3& w = ce->w[i];
                        const L3 bl = sub3(w, vlo), ab = sub3(vhi, w);
                        uint32_t oc = 0;
                        if (neg(bl.x)) oc |= 1u;
                        if (neg(ab.x)) oc |= 2u;
                        if (neg(bl.y)) oc |= 1u << 8;
                        if (neg(ab.y)) oc |= 2u << 8;
                        if (neg(bl.z)) oc |= 1u << 16;
                        if (neg(ab.z)) oc |= 2u << 16;
                        verts.put(i, w, oc);
                    }
                } else
                for (int32_t left = static_cast<int32_t>(vbytes); left > 0; left -= 0x10, ++k) {
                    for (uint32_t hh = 0; hh < 2; ++hh) {
                        const uint32_t va = vbase + static_cast<uint32_t>(k) * 0x10 + hh * 8;
                        const L3 v = L3{static_cast<float>(lh(va)), static_cast<float>(lh(va + 2)), static_cast<float>(lh(va + 4))};
                        const L3 w = madds(madds(muls(S0, v.x), S1, v.y), S2, v.z);
                        const L3 bl = sub3(w, vlo), ab = sub3(vhi, w);
                        uint32_t oc = 0;
                        if (neg(bl.x)) oc |= 1u;
                        if (neg(ab.x)) oc |= 2u;
                        if (neg(bl.y)) oc |= 1u << 8;
                        if (neg(ab.y)) oc |= 2u << 8;
                        if (neg(bl.z)) oc |= 1u << 16;
                        if (neg(ab.z)) oc |= 2u << 16;
                        verts.put(static_cast<uint32_t>(k) * 2 + hh, w, oc);
                    }
                }
                const uint32_t t0 = vbase + vbytes;
#if defined(__WIIU__)
                if (unmade) make_left();
#endif
                tri_scan(t0, t0 + lwu(col + 8), coll_tri_word_ee, a, b, mp, m);
#if defined(__WIIU__)
                }
#endif
            }
            if ((flags & 2) != 0 || lwu(col + 4) == 0) continue;
            auto rot = [&](const L3& v) { return madds(madds(muls(R0, v.x), R1, v.y), R2, v.z); };
            const int32_t want = (flags & 4) == 0 ? 2 : 1;
            uint32_t mask = lwu(m + 0x98);
            int32_t more = 0;
            for (uint32_t pr = col + 0x10; more >= 0; pr += 0x20) {
                const uint32_t off = mask & 1;
                mask >>= 1;
                more = lh(pr + 2);
                const int32_t type = static_cast<int8_t>(lbu(pr));
                if (off != 0 || (want & more) == 0) continue;
                if (__builtin_expect(coll_jointless_on(), false) && s0 == SPR && !posed && type != 1 && type != 3) coll_jointless_read("segment_collide", m, col, type, more, flags);
                L3 pc;
                float pw;
                if (type == 1) {
                    pc = add3(rot(muls(l3(pr + 0x10), sc)), mp);
                    pw = qmul(lwc1(pr + 0x1c), sc);
                } else if (type == 2) {
                    const uint32_t j = s0 + (lwu(pr + 4) << 4);
                    pc = add3(rot(muls(add3(jl3(j), l3(pr + 0x10)), sc)), mp);
                    pw = qmul(lwc1(pr + 0xc), sc);
                } else if (type == 3) {
                    // vertical cylinder: the segment's entry (in xy) clamps the centre's height
                    pc = add3(rot(muls(l3(pr + 0x10), sc)), mp);
                    pw = qmul(lwc1(pr + 0x1c), sc);
                    const L3 d = seg, cs = sub3(pc, ps);
                    float a2 = qadd(qmul(d.x, d.x), qmul(d.y, d.y));
                    float b2 = qadd(qmul(cs.x, d.x), qmul(cs.y, d.y));
                    float c2 = qadd(qmul(cs.x, cs.x), qmul(cs.y, cs.y));
                    a2 = fmaxv(a2, u2f(0x3c800000u));
                    const float rr2 = qmul(pw, pw);
                    float tt = clamp01(qadd(0.0f, qdiv(b2, a2)));
                    const float nx = qsub(qmadd(qadd(0.0f, ps.x), d.x, tt), pc.x), ny = qsub(qmadd(qadd(0.0f, ps.y), d.y, tt), pc.y);
                    const float ovc = qmadd(qsub(qmul(nx, nx), rr2), 1.0f, qmul(ny, ny));
                    if (static_cast<int32_t>(fbits(ovc)) > 0) continue;
                    b2 = qadd(b2, b2);
                    c2 = qsub(c2, rr2);
                    float disc = qsub(qmul(b2, b2), qmul(qmul(4.0f, a2), c2));
                    disc = fmaxv(disc, 0.0f);
                    const float sq = qsqrt(disc);
                    b2 = qsub(0.0f, b2);
                    a2 = qadd(a2, a2);
                    const float h = qmul(lwc1(pr + 4), sc);
                    b2 = qadd(b2, sq);
                    tt = clamp01(qsub(0.0f, qdiv(b2, a2)));
                    const L3 ent = madds(add3(zero, ps), d, tt);
                    const float top = qadd(pc.z, h);
                    pc.z = fminv(fmaxv(pc.z, ent.z), top);
                } else {
                    // capsule between two joints: its axis point nearest to the segment's entry
                    const L3 a = rot(muls(jl3(s0 + (static_cast<uint32_t>(lh(pr + 4)) << 4)), sc));
                    L3 ax = sub3(rot(muls(jl3(s0 + (static_cast<uint32_t>(lh(pr + 6)) << 4)), sc)), a);
                    pw = qmul(lwc1(pr + 0xc), sc);
                    const float rr2 = qmul(qadd(0.0f, pw), qadd(0.0f, pw));
                    const L3 wa = add3(a, mp);
                    const L3 cr = opm(ax, seg), crn = opm(seg, ax);
                    const L3 c2 = mul3(cr, cr);
                    const L3 m7 = opm(seg, cr), m8 = opm(ax, crn);
                    L3 ent = ps;
                    const L3 par = sub3(c2, L3{1.0f, 1.0f, 1.0f});
                    if (!(neg(par.x) && neg(par.y) && neg(par.z))) {
                        const float cc = hsum(c2);
                        const float k7 = hsum(mul3(m7, sub3(ps, wa))), k8 = hsum(mul3(m8, sub3(wa, ps)));
                        const L3 on_ax = madds(add3(zero, wa), ax, qdiv(k7, cc));
                        const L3 on_seg = madds(add3(zero, ps), seg, qdiv(k8, cc));
                        const float al = hsum(mul3(ax, ax)), sl = hsum(mul3(seg, seg));
                        const L3 dd = sub3(on_seg, on_ax);
                        const L3 dq = mul3(dd, dd);
                        const float gap = qmadd(qmadd(qadd(qsub(0.0f, rr2), dq.x), 1.0f, dq.y), 1.0f, dq.z);
                        if (!neg(gap)) continue;
                        const L3 ah = muls(ax, qrsqrt(1.0f, al));
                        L3 sh = muls(seg, qrsqrt(1.0f, sl));
                        float cs = hsum(mul3(ah, sh));
                        cs = qmul(cs, cs);
                        cs = qsub(1.0f, cs);
                        float back = qadd(0.0f, qdiv(qsub(0.0f, gap), cs));
                        back = fmaxv(back, 0.0f);
                        sh = muls(sh, qsqrt(back));
                        ent = sub3(on_seg, sh);
                        if (neg(hsum(mul3(sub3(ent, ps), seg)))) ent = ps;
                    }
                    const L3 rel = sub3(ent, wa);
                    const float tt = clamp01(qadd(0.0f, qdiv(hsum(mul3(rel, ax)), hsum(mul3(ax, ax)))));
                    ax = muls(ax, tt);
                    pc = add3(wa, ax);
                }
                // sphere (pc, pw) against the segment: the entry t
                const L3 d = seg, cs = sub3(pc, ps);
                float a2 = hsum(mul3(d, d)), b2 = hsum(mul3(cs, d)), c2 = hsum(mul3(cs, cs));
                const float rr2 = qmul(pw, pw);
                float tt = clamp01(qadd(0.0f, qdiv(b2, a2)));
                const L3 nn = sub3(madds(add3(zero, ps), d, tt), pc);
                const L3 nq2 = mul3(nn, nn);
                const float ovs = qmadd(qmadd(qsub(nq2.x, rr2), 1.0f, nq2.y), 1.0f, nq2.z);
                if (static_cast<int32_t>(fbits(ovs)) > 0) continue;
                b2 = qadd(b2, b2);
                c2 = qsub(c2, rr2);
                float disc = qsub(qmul(b2, b2), qmul(qmul(4.0f, a2), c2));
                disc = fmaxv(disc, 0.0f);
                const float sq = qsqrt(disc);
                b2 = qsub(0.0f, b2);
                a2 = qadd(a2, a2);
                b2 = qadd(b2, sq);
                tt = clamp01(qsub(0.0f, qdiv(b2, a2)));
                const L3 hit = madds(add3(zero, ps), d, tt);
                const L3 nrm = sub3(hit, pc);
                if (static_cast<int32_t>(fbits(qsub(best, tt))) <= 0) continue;
                s5 = m;
                s6 = 0u - pr;
                best = qadd(0.0f, tt);
                v25 = add3(zero, hit);
                v26 = add3(zero, nrm);
            }
        }
    }
    if (s6 == 0) {
        g_vu = VuContact{v25, v26, v27, v28, v29};  // (no contact: vf25..vf29 as the scan left them)
        return 0;
    }
    // Known leftovers (#145, batch 530's notes): the original stores vf25 .. vf29 whole (sqc2), so the w lanes of +0x20,
    // +0x40 and +0x50 (and +0xc of the contact record below) are whatever VU0 code last left there, and on a moby's
    // primitive hit (no triangle hit in this call) +0x50 .. +0x58 is vf27 as earlier VU0 code left it; the port has 0 / its
    // own last contact. Only the rockets (Veldin's 0x2b03a0 and its level copies, class 256) read +0x50 / +0x60, and only
    // after a world hit, a triangle's vertices on both sides; these words are left out of the family checks for that.
    const float k = u2f(0x3a800000u);
    v25 = muls(v25, k);
    v27 = muls(v27, k);
    v28 = muls(v28, k);
    v29 = muls(v29, k);
    CollisionHit out{};
    out.moby = s5;
    out.flags = s6;
    out.point = hit_vec(v25, 0);
    out.normal = hit_vec(v26, 0);
    out.tri[0] = hit_vec(v27, 0);
    out.tri[1] = hit_vec(v28, 0);
    out.tri[2] = hit_vec(v29, 0);
    coll_hit_mirror(out, kHitMoby | kHitFlags | kHitPoint | kHitNormal | kHitTri);  // (+0x30 as it was: segment_collide leaves it)
    g_vu = VuContact{v25, v26, v27, v28, v29};
    if (s5 == 0 || rec == nullptr || (lhu(s5 + 0x34) & 0x4000) == 0) return 1;
    if (g_hit_hook && g_hit_hook(s5, rec[5], std::bit_cast<float>(rec[7]))) return 1;
    const uint32_t next = lwu(OUTB + 0x14);
    const int32_t old = static_cast<int8_t>(lbu(s5 + 0xa4));
    if (old >= 0) {
        const uint32_t o = OV(0x00178100) + static_cast<uint32_t>(old) * 64;
        if (lwu(o + 0x34) == s5 && static_cast<int32_t>(lwu(o + 0x2c) - rec[7]) > 0) return 1;
    }
    sw(OUTB + 0x14, (next + 1) & 0x3f);
    sb(s5 + 0xa4, next);
    const uint32_t c = OV(0x00178100) + next * 64;
    uint32_t rw[9];
    for (uint32_t w = 0; w < 9; ++w) rw[w] = rec[w];
    sq3(c, v25, 0);
    for (uint32_t w = 0; w < 9; ++w) sw(c + 0x10 + w * 4, rw[w]);
    sw(c + 0x34, s5);
    const uint32_t col = lwu(s5 + 0x94);
    const int32_t at = static_cast<int32_t>(s6) >= 0 ? -0x20 : static_cast<int32_t>((0u - s6) - col);
    sw(c + 0x38, static_cast<uint32_t>(at >> 5));
    return 1;
}
// orig: 0x001efc70 (EE-address form)
int32_t segment_collide(uint32_t start, uint32_t end, uint32_t flags, uint32_t ignore, uint32_t rec) {
    return segment_collide_v(V(start), V(end), flags, ignore, rec != 0 ? static_cast<const uint32_t*>(ee_ram_ptr(rec)) : nullptr);
}

}  // namespace rac1
