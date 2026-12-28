// (the Wii U only: RAC1_WIIU_STEP_FAST, game/ovl/step_fast.h) The parts of the collision queries that take their time, in forms made for
// the console's CPU: the bounding spheres of a grid cell's mobys, a moby's vertices turned into the world with their outcodes, and the
// walk over the level's cells. Each gives bit for bit what the forms beside it in the routines' files give. Everything but the words
// read from the EE's memory is a VU0 result already (no denormal, no exponent of 255), and of such numbers the thread's own operation
// is the VU0's (collide_common.h's c* forms); a sphere's words are made so here (x 1: a denormal the signed zero), and one with exponent
// 255 is left to the forms before.
#ifndef RAC1_GAME_COLLISION_COLLIDE_FAST_H
#define RAC1_GAME_COLLISION_COLLIDE_FAST_H
#if defined(__WIIU__)
#include <game/collision/collide_hit.h>
#include <game/ovl/step_fast.h>

#include <cstdint>

namespace rac1 {
namespace collide_detail {

// orig: (host) a pair for the FPU, of one number twice or of two
struct alignas(8) Two {
    float a, b;
    Two(float x) : a(x), b(x) {}
    Two(float x, float y) : a(x), b(y) {}
};

// orig: (host) a >= 0 ? c : b on the FPU (either zero is >= 0)
RAC1_COLL_OP float pick(double a, float c, float b) {
    float r;
    __asm__("fsel %0,%1,%2,%3" : "=f"(r) : "f"(a), "f"(c), "f"(b));
    return r;
}

// Where a query's mobys are: the grid's id lists and the moby array in the host's memory
struct MobyWalk {
    uintptr_t ids;         // + (an id's EE address ^ 2): the id
    const uint8_t* mobys;  // the array: a record each 0x100 bytes, its sphere first
    bool ok;               // every id's record is memory (an id is 16 bits)
    MobyWalk(uint32_t grid, uint32_t array)
        : ids(reinterpret_cast<uintptr_t>(stepfast::rd<uint8_t>(grid)) - grid), mobys(stepfast::rd<uint8_t>(array)), ok((array & 3u) == 0 && array - 1u + 0x1000000u < ee_detail::g_read_last && array != 0) {}
    const uint8_t* at(uint32_t id) const { return mobys + (static_cast<uint32_t>(*reinterpret_cast<const uint16_t*>(ids + (id ^ 2u))) << 8); }
};

// The segment of segment_collide as its test of a moby's sphere takes it: the start, 0 + the start, the end less the start, that / its
// length squared (all of them results already)
struct SegReach {
    Two px, py, pz, fx, fy, fz, dxy, dzs, sxy, one{1.0f}, zero{0.0f}, big{0x1p64f};
    SegReach(const L3& p, const L3& from, const L3& seg, const L3& dir)
        : px(p.x), py(p.y), pz(p.z), fx(from.x), fy(from.y), fz(from.z), dxy(dir.x, dir.y), dzs(dir.z, seg.z), sxy(seg.x, seg.y) {}
};
// orig: (host) the first id of [id, end) whose moby the segment, up to the best hit, may touch: the test of its bounding sphere in
// segment_collide_v's walk of a grid cell, two mobys a turn, the ones it rejects passed over (nothing is written there before the test
// is passed); `end` when there is none. `sure` false: that moby is to be tested by the form before (an exponent of 255 on the way).
//   t = ((x - px) dx + (y - py) dy) + (z - pz) dz; t = min(max(t, 0), best) (either on the FPU's select: t and best are +0 or more, their
//   difference taken 2^64 times as large, so that none is lost); n = (from + seg t) - x; ov = ((nx nx - r r) + ny ny) + nz nz; ov > 0: passed over
[[maybe_unused, gnu::noinline]] static uint32_t seg_next(const MobyWalk& w, const SegReach& k, uint32_t id, uint32_t end, float best, bool& sure) {
    sure = false;
    if (id == end) return end;
    uint32_t i = id;
    const uint8_t *a = w.at(id), *b = w.at(id + 2);  // (an odd count's last turn has the word after the list as its second id: nothing is kept of it)
    Two odd(0.0f);
    __asm__ volatile(
        "mtctr %[n]\n\t"
        "psq_l 23,0(%[k]),0,0\n\tpsq_l 22,8(%[k]),0,0\n\tpsq_l 21,16(%[k]),0,0\n\tpsq_l 20,24(%[k]),0,0\n\tpsq_l 19,32(%[k]),0,0\n\tpsq_l 18,40(%[k]),0,0\n\t"
        "psq_l 17,48(%[k]),0,0\n\tpsq_l 16,56(%[k]),0,0\n\tpsq_l 15,64(%[k]),0,0\n\tpsq_l 14,72(%[k]),0,0\n\tpsq_l 13,80(%[k]),0,0\n\tpsq_l 10,88(%[k]),0,0\n\t"
        "ps_merge00 12,%[best],%[best]\n\tps_merge00 11,%[bestk],%[bestk]\n\tps_mr 1,13\n"
        "1:\n\t"
        "psq_l 2,8(%[b]),0,0\n\tpsq_l 3,0(%[b]),0,0\n\tpsq_l 4,0(%[a]),0,0\n\tpsq_l 5,8(%[a]),0,0\n\tps_merge11 6,4,3\n\tps_merge00 7,4,3\n\t"
        "ps_merge00 8,5,2\n\tps_mul 9,6,14\n\tps_mul 4,7,14\n\tps_mul 3,8,14\n\tps_sub 6,9,22\n\tps_sub 7,4,23\n\taddi %[i],%[i],4\n\tps_sub 8,3,21\n\t"
        "xori 0,%[i],2\n\tps_muls1 6,6,17\n\tps_muls0 7,7,17\n\tps_muls0 8,8,16\n\tps_add 6,7,6\n\tps_add 7,6,8\n\tps_merge11 8,5,2\n\tps_neg 6,7\n\t"
        "lhzx 9,%[ids],0\n\trlwinm 10,9,8,8,23\n\tps_sel 2,6,13,7\n\tps_nmsub 5,2,10,11\n\tps_sel 6,5,2,12\n\tadd %[a],%[m],10\n\taddi 11,%[i],2\n\t"
        "xori 12,11,2\n\tps_muls0 7,6,15\n\tps_muls1 2,6,15\n\tps_mul 5,8,8\n\tps_add 8,20,7\n\tps_muls1 7,6,16\n\tps_add 6,19,2\n\tlhzx 0,%[ids],12\n\t"
        "rlwinm 9,0,8,8,23\n\tps_sub 2,8,4\n\tdcbt 0,%[a]\n\tps_add 4,18,7\n\tps_sub 8,6,9\n\tps_mul 7,2,2\n\tps_sub 9,4,3\n\tadd %[b],%[m],9\n\t"
        "ps_mul 6,8,8\n\tps_sub 2,7,5\n\tps_mul 4,9,9\n\tps_add 3,2,6\n\tps_add 0,3,4\n\tdcbt 0,%[b]\n\tps_madd 1,0,13,1\n\t"
        "ps_cmpo0 0,0,13\n\tps_cmpu1 1,0,13\n\tbng- 0,2f\n\tbng- 1,3f\n\tbdnz+ 1b\n\t"
        "mr %[i],%[end]\n\tb 4f\n"
        "2:\n\taddi %[i],%[i],-4\n\tb 4f\n"
        "3:\n\taddi %[i],%[i],-2\n"
        "4:\n\tpsq_st 1,0(%[odd]),0,0"
        : [i] "+b"(i), [a] "+b"(a), [b] "+b"(b)
        : [n] "r"((end - id + 2u) >> 2), [k] "b"(&k), [ids] "b"(w.ids), [m] "b"(w.mobys), [end] "r"(end), [odd] "b"(&odd), [best] "f"(best), [bestk] "f"(best * 0x1p64f)
        : "r0", "r9", "r10", "r11", "r12", "ctr", "cr0", "cr1", "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "fr14",
          "fr15", "fr16", "fr17", "fr18", "fr19", "fr20", "fr21", "fr22", "fr23", "memory");
    if (!stepfast::plain(odd.a + odd.b)) return id;
    sure = true;
    return i < end ? i : end;
}

// The sphere (p, r) of sphere_collide and mobys_in_sphere as their test of a moby's takes it
struct BallReach {
    Two px, py, pz, r, one{1.0f}, zero{0.0f};
    BallReach(const L3& p, float rad) : px(p.x), py(p.y), pz(p.z), r(rad) {}
};
// orig: (host) the same for a sphere: s = r + the moby's radius, ov = ((dx dx - s s) + dy dy) + dz dz; ov > 0: passed over
[[maybe_unused, gnu::noinline]] static uint32_t ball_next(const MobyWalk& w, const BallReach& k, uint32_t id, uint32_t end, bool& sure) {
    sure = false;
    if (id == end) return end;
    uint32_t i = id;
    const uint8_t *a = w.at(id), *b = w.at(id + 2);
    Two odd(0.0f);
    __asm__ volatile(
        "mtctr %[n]\n\t"
        "psq_l 2,0(%[k]),0,0\n\tpsq_l 3,8(%[k]),0,0\n\tpsq_l 4,16(%[k]),0,0\n\tpsq_l 5,24(%[k]),0,0\n\tpsq_l 6,32(%[k]),0,0\n\tpsq_l 7,40(%[k]),0,0\n\tps_mr 1,7\n"
        "1:\n\t"
        "psq_l 8,0(%[b]),0,0\n\tpsq_l 9,8(%[a]),0,0\n\tpsq_l 10,0(%[a]),0,0\n\tpsq_l 11,8(%[b]),0,0\n\tps_merge11 12,10,8\n\tps_merge11 13,9,11\n\t"
        "addi %[i],%[i],4\n\tps_merge00 8,10,8\n\tps_merge00 10,9,11\n\taddi 0,%[i],2\n\txori 9,%[i],2\n\tps_mul 9,13,6\n\tps_mul 11,12,6\n\txori 10,0,2\n\t"
        "ps_mul 13,8,6\n\tlhzx 11,%[ids],9\n\tps_mul 12,10,6\n\tps_add 8,5,9\n\tlhzx 12,%[ids],10\n\tps_sub 10,13,2\n\trlwinm 0,12,8,8,23\n\tps_sub 9,11,3\n\t"
        "add %[b],%[m],0\n\tps_mul 13,8,8\n\tps_mul 11,10,10\n\tps_sub 8,12,4\n\tps_mul 10,9,9\n\tdcbt 0,%[b]\n\trlwinm 9,11,8,8,23\n\tadd %[a],%[m],9\n\t"
        "ps_sub 12,11,13\n\tdcbt 0,%[a]\n\tps_mul 9,8,8\n\tps_add 11,12,10\n\tps_add 0,11,9\n\tps_madd 1,0,7,1\n\t"
        "ps_cmpo0 0,0,7\n\tps_cmpu1 1,0,7\n\tbng- 0,2f\n\tbng- 1,3f\n\tbdnz+ 1b\n\t"
        "mr %[i],%[end]\n\tb 4f\n"
        "2:\n\taddi %[i],%[i],-4\n\tb 4f\n"
        "3:\n\taddi %[i],%[i],-2\n"
        "4:\n\tpsq_st 1,0(%[odd]),0,0"
        : [i] "+b"(i), [a] "+b"(a), [b] "+b"(b)
        : [n] "r"((end - id + 2u) >> 2), [k] "b"(&k), [ids] "b"(w.ids), [m] "b"(w.mobys), [end] "r"(end), [odd] "b"(&odd)
        : "r0", "r9", "r10", "r11", "r12", "ctr", "cr0", "cr1", "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "memory");
    if (!stepfast::plain(odd.a + odd.b)) return id;
    sure = true;
    return i < end ? i : end;
}

// orig: (host) how many vertices the loop over `bytes` bytes of a moby's vertices (8 each, two a turn, the last turn whole) makes, when
// verts_turned may make them: the words in the host's memory one by one, room for all; else 0
RAC1_COLL_OP uint32_t verts_count(uint32_t at, uint32_t bytes) {
    const uint32_t n = ((bytes + 15u) >> 4) * 2;
    return static_cast<int32_t>(bytes) > 0 && n <= CollVerts::kCount && (at & 3u) == 0 ? n : 0;
}
// orig: (host) n vertices (two or more, an even count) of three s16 each (and one more, not used) at `v`: (S0 x + S1 y) + S2 z, and the outcode
// against lo .. hi (the signs of the vertex - lo and hi - the vertex: bits 0 / 8 / 16 and 1 / 9 / 17), into o[0 ..]. Two vertices a turn;
// a turn's signs are made outcodes in the next one
[[maybe_unused, gnu::noinline]] static void verts_turned(CollVerts::Vert* o, const uint32_t* v, uint32_t n, const L3& S0, const L3& S1, const L3& S2, const L3& lo, const L3& hi) {
    const Two k[11] = {{S0.x, S0.y}, {S0.z, S1.x}, {S1.y, S1.z}, {S2.x, S2.y}, {S2.z}, {lo.x}, {lo.y}, {lo.z}, {hi.x}, {hi.y}, {hi.z}};
    alignas(8) uint32_t s[12];     // the last turn's signs
    CollVerts::Vert none[2], *q = none;  // where the turn before's vertices are (before the first turn: nowhere)
    uint32_t turns = n >> 1;
    __asm__ volatile(
        "mtspr 901,%[gqr]\n\tmtctr %[n]\n\t"
        "psq_l 21,0(%[k]),0,0\n\tpsq_l 20,8(%[k]),0,0\n\tpsq_l 19,16(%[k]),0,0\n\tpsq_l 18,24(%[k]),0,0\n\tpsq_l 17,32(%[k]),0,0\n\tpsq_l 16,40(%[k]),0,0\n\t"
        "psq_l 15,48(%[k]),0,0\n\tpsq_l 14,56(%[k]),0,0\n\tpsq_l 13,64(%[k]),0,0\n\tpsq_l 12,72(%[k]),0,0\n\tpsq_l 11,80(%[k]),0,0\n"
        "1:\n\t"
        "psq_l 0,8(%[v]),0,5\n\tpsq_l 1,0(%[v]),0,5\n\tpsq_l 2,12(%[v]),0,5\n\tpsq_l 3,4(%[v]),0,5\n\tps_merge00 4,1,0\n\tlwz 0,40(%[s])\n\tlwz 5,32(%[s])\n\t"
        "ps_merge11 5,1,0\n\tps_merge11 6,3,2\n\tlwz 6,20(%[s])\n\tps_muls1 7,4,19\n\tlwz 7,4(%[s])\n\tps_muls1 8,5,21\n\tlwz 8,8(%[s])\n\tlwz 9,16(%[s])\n\t"
        "ps_muls0 9,5,20\n\tps_muls0 10,5,21\n\trlwinm 10,7,1,31,31\n\tlwz 11,44(%[s])\n\tps_muls1 0,4,20\n\tps_muls0 1,4,19\n\tlwz 12,12(%[s])\n\t"
        "ps_muls0 3,6,17\n\tlwz 7,0(%[s])\n\trlwimi 10,12,2,30,30\n\tps_muls1 2,6,18\n\tps_add 5,8,1\n\tlwz 12,36(%[s])\n\trlwimi 10,6,9,23,23\n\t"
        "ps_add 4,10,0\n\tps_muls0 1,6,18\n\trlwinm 6,7,1,31,31\n\tps_add 8,5,2\n\tlwz 7,28(%[s])\n\trlwimi 10,7,10,22,22\n\tps_add 10,9,7\n\tps_add 0,4,1\n\t"
        "lwz 7,24(%[s])\n\trlwimi 6,8,2,30,30\n\tps_sub 6,8,15\n\tps_add 2,10,3\n\trlwimi 10,12,17,15,15\n\trlwimi 6,9,9,23,23\n\tps_sub 5,0,16\n\t"
        "ps_sub 9,13,0\n\tpsq_st 2,8(%[o]),0,0\n\tps_merge11 7,0,8\n\trlwimi 10,11,18,14,14\n\tps_merge11 4,2,2\n\tpsq_st 5,0(%[s]),0,0\n\tps_merge00 1,0,8\n\t"
        "psq_st 9,8(%[s]),0,0\n\tpsq_st 6,16(%[s]),0,0\n\tpsq_st 7,16(%[o]),0,0\n\trlwimi 6,7,10,22,22\n\tpsq_st 1,0(%[o]),0,0\n\tps_sub 3,12,8\n\t"
        "rlwimi 6,5,17,15,15\n\tps_sub 10,2,14\n\tstw 10,28(%[q])\n\trlwimi 6,0,18,14,14\n\tpsq_st 4,24(%[o]),0,0\n\tps_sub 5,11,2\n\tstw 6,12(%[q])\n\t"
        "mr %[q],%[o]\n\tpsq_st 3,24(%[s]),0,0\n\taddi %[v],%[v],16\n\tpsq_st 10,32(%[s]),0,0\n\tpsq_st 5,40(%[s]),0,0\n\taddi %[o],%[o],32\n\t"
        "bdnz+ 1b"
        : [o] "+b"(o), [v] "+b"(v), [q] "+b"(q)
        : [n] "r"(turns), [k] "b"(k), [s] "b"(s), [gqr] "r"(0x00070007u)
        : "r0", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12", "ctr", "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13",
          "fr14", "fr15", "fr16", "fr17", "fr18", "fr19", "fr20", "fr21", "memory");
    for (uint32_t i = 0; i < 2; ++i)
        q[i].oc = s[i] >> 31 | (s[2 + i] >> 31) << 1 | (s[4 + i] >> 31) << 8 | (s[6 + i] >> 31) << 9 | (s[8 + i] >> 31) << 16 | (s[10 + i] >> 31) << 17;
}

// ---- the forms before, for what the ones above leave to them, and RAC1_WIIU_STEP_FAST=2's comparisons ----
// orig: (host) segment_collide_v's test of the sphere of the moby at `m` (its lines there): true when the segment may touch it
[[maybe_unused, gnu::noinline]] static bool seg_reaches(uint32_t m, const L3& ps, const L3& seg, const L3& sdir, float best) {
    const L3 zero{0.0f, 0.0f, 0.0f};
    const L3 cm = l3(m);
    const float rr = qmul(lwc1(m + 0xc), lwc1(m + 0xc));
    float t = hsum(mul3(sub3(cm, ps), sdir));
    t = fminv(fmaxv(t, 0.0f), best);
    const L3 np = sub3(madds(add3(zero, ps), seg, t), cm);
    const L3 nq = mul3(np, np);
    const float ov = qmadd(qmadd(qsub(nq.x, rr), 1.0f, nq.y), 1.0f, nq.z);
    return static_cast<int32_t>(fbits(ov)) <= 0;
}
// orig: (host) sphere_collide_v's and mobys_in_sphere_v's: true when the sphere (p, r) may touch it
[[maybe_unused, gnu::noinline]] static bool ball_reaches(uint32_t m, const L3& p, float r) {
    const L3 c = l3(m);
    const float sr = qadd(r, lwc1(m + 0xc));
    const L3 d = mul3(sub3(c, p), sub3(c, p));
    const float ov = qmadd(qmadd(qsub(d.x, qmul(sr, sr)), 1.0f, d.y), 1.0f, d.z);
    return static_cast<int32_t>(fbits(ov)) <= 0;
}
// orig: (host) a vertex by the loops there
[[maybe_unused]] static CollVerts::Vert vert_turned(uint32_t va, const L3& S0, const L3& S1, const L3& S2, const L3& vlo, const L3& vhi) {
    const L3 v = L3{static_cast<float>(lh(va)), static_cast<float>(lh(va + 2)), static_cast<float>(lh(va + 4))};
    const L3 w = madds(madds(muls(S0, v.x), S1, v.y), S2, v.z);
    const L3 below = sub3(w, vlo), above = sub3(vhi, w);
    uint32_t oc = 0;
    if (neg(below.x)) oc |= 1u;
    if (neg(above.x)) oc |= 2u;
    if (neg(below.y)) oc |= 1u << 8;
    if (neg(above.y)) oc |= 2u << 8;
    if (neg(below.z)) oc |= 1u << 16;
    if (neg(above.z)) oc |= 2u << 16;
    return CollVerts::Vert{w, oc};
}
inline stepfast::Check g_reach_check("a moby's sphere"), g_verts_check("a moby's vertices"), g_tris_check("a triangle scan");
// orig: (host) =2: what the walks above say of a cell's mobys against the form before's answers, one id after the other: a walk is asked
// where the one before it stopped, and again after a moby in reach (what is looked for may change then)
struct ReachTold {
    uint32_t next = 0;
    bool sure = false;
};
template <typename Ask>
[[gnu::noinline]] static void reach_check(ReachTold& told, uint32_t id, bool before, Ask&& ask) {
    if (id >= told.next) told.next = ask(told.sure);
    if (!told.sure) ++g_reach_check.other;
    g_reach_check.note(!told.sure || (told.next == id) == before);
    if (before || !told.sure) told.next = 0;
}
[[maybe_unused, gnu::noinline]] static void verts_check(const CollVerts& verts, uint32_t vbase, uint32_t n, const L3& S0, const L3& S1, const L3& S2, const L3& vlo, const L3& vhi) {
    bool same = true;
    for (uint32_t i = 0; i < n; ++i) {
        const CollVerts::Vert v = vert_turned(vbase + i * 8, S0, S1, S2, vlo, vhi);
        same = same && std::memcmp(&v, &verts.v[i], sizeof v) == 0;
    }
    g_verts_check.note(same);
}

// ---- triangles: every number in them a result already ----
// orig: (host) neg(x), asked of the FPU first: its sign bit (a zero's by its bits)
RAC1_COLL_OP bool below(float x) { return x < 0.0f || (x == 0.0f && neg(x)); }
// orig: (host) qdiv for two results
RAC1_COLL_OP float cdiv(float a, float b) {
    if (__builtin_expect(b == 0.0f, 0)) return u2f(((fbits(a) ^ fbits(b)) & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu);
    return a / b;
}
// What a triangle's test against a sphere leaves: its first corner, the two edges from it, its normal, the nearest point from that corner
// and the square of its distance from the sphere's centre
struct BallTri {
    L3 v1, e2, e3, n, rp;
    float d2;
};
// orig: (host) the triangle of sphere_collide_v's and mobys_in_sphere_v's scans (after its outcodes and flags) against the sphere about
// `rel` with the square of the radius r2: their operations on results alone, each made when it is first asked for (the quotient after the
// front face's test, an edge's side after the one before it), n q taken once ((0 - n) q is its negative, and 0 + rp is never -0: the same sum);
// neg(r2 - d2) is r2 < d2 (neither below +0). *a3: what the original's register holds then
RAC1_COLL_OP bool ball_tri(BallTri& t, const CollVerts::Vert& c0, const CollVerts::Vert& c1, const CollVerts::Vert& c2, const L3& rel, float r2, bool both, uint32_t* a3) {
    const L3 zero{0.0f, 0.0f, 0.0f};
    const L3 v1 = c0.p;
    const L3 e2 = csub3(c1.p, v1), e3 = csub3(c2.p, v1), r0 = csub3(rel, v1);
    const L3 n = copm(e3, e2);
    const float dn = chsum(cmul3(r0, n));
    *a3 = 0;
    if (!both && below(dn)) return false;
    const L3 back = cmuls(n, cdiv(dn, chsum(cmul3(n, n))));
    float d2 = chsum(cmul3(back, back));
    if (r2 < d2) return false;
    L3 rp = csub3(cadd3(zero, r0), back);
    const L3 m7 = cmul3(copm(rp, e2), n);
    std::memcpy(a3, &m7.x, 4);
    L3 ea = zero, eb = zero;
    bool edge = true;
    if (below(chsum(m7))) eb = cadd3(e2, zero);
    else if (below(chsum(cmul3(copm(e3, rp), n)))) ea = cadd3(e3, zero);
    else if (below(chsum(cmul3(copm(csub3(rp, e2), csub3(e3, e2)), n)))) ea = cadd3(e2, zero), eb = cadd3(e3, zero);
    else edge = false;
    if (edge) {
        const L3 dd = csub3(rp, ea);
        eb = csub3(eb, ea);
        const float f = clamp01(cadd(0.0f, cdiv(chsum(cmul3(dd, eb)), chsum(cmul3(eb, eb)))));
        rp = cmadds(cadd3(zero, ea), eb, f);
        const L3 off = csub3(rp, r0);
        d2 = chsum(cmul3(off, off));
        if (r2 < d2) return false;
    }
    t.v1 = v1, t.e2 = e2, t.e3 = e3, t.n = n, t.rp = rp, t.d2 = d2;
    return true;
}

// ---- the level's cells ----
// orig: (host) p put into [corner, corner + 4096] (no -0 among them: a query's sphere lies past the world's 0)
RAC1_COLL_OP float cell_near(float corner, float p) {
    const float far = corner + 4096.0f, m = pick(static_cast<double>(corner) - static_cast<double>(p), corner, p);
    return pick(static_cast<double>(far) - static_cast<double>(m), m, far);
}
// orig: (host) coll_tree_chunks, by operations on results alone, a row's and a layer's part of the distance taken once
template <typename Fn>
[[gnu::always_inline]] inline void tree_chunks(CollTreeSrc& tree, const L3& p, float nr2, const int32_t c0[3], const int32_t c1[3], CollChunkBufs& bufs, Fn&& fn) {
    const L3 base = L3{static_cast<float>(c0[0] << 12), static_cast<float>(c0[1] << 12), static_cast<float>(c0[2] << 12)};
    L3 corner = base;
    uint32_t k = 0;
    for (int32_t cz = c0[2];; ++cz) {
        const float dz = cell_near(corner.z, p.z) - p.z, qz = dz * dz;
        corner.y = base.y;
        for (int32_t cy = c0[1];; ++cy) {
            const float dy = cell_near(corner.y, p.y) - p.y, qy = dy * dy;
            corner.x = base.x;
            for (int32_t cx = c0[0];; ++cx) {
                const float dx = cell_near(corner.x, p.x) - p.x;
                const float gap = ((nr2 + dx * dx) + qy) + qz;
                if (below(gap)) {
                    const CollTreeScene::Cell chunk = tree.cell(cx, cy, cz);
                    if (chunk.word != 0) {
                        const uint32_t b = k & 1;
                        bufs.clear_head(b);
                        tree.fetch(bufs, b, chunk);
                        fn(L3{corner.x + 2048.0f, corner.y + 2048.0f, corner.z + 2048.0f}, b);
                        ++k;
                    }
                }
                corner.x = corner.x + 4096.0f;
                if (cx == c1[0]) break;
            }
            corner.y = corner.y + 4096.0f;
            if (cy == c1[1]) break;
        }
        corner.z = corner.z + 4096.0f;
        if (cz == c1[2]) break;
    }
}

// ---- the level's cells along a segment ----
// orig: (host) RAC1_WIIU_SEG_CELLS (1): segment_collide's cells of the level asked for one at a time, each looked at where the collision scene has
// it (seg_level below); 0: its lists of all of them first and its buffers, as before
inline int g_seg_cells = -1;
[[gnu::noinline]] inline int read_seg_cells() {
    const char* e = std::getenv("RAC1_WIIU_SEG_CELLS");
    g_seg_cells = e == nullptr || *e == '\0' ? 1 : std::atoi(e);
    if (e != nullptr) std::printf("[step] RAC1_WIIU_SEG_CELLS=%d\n", g_seg_cells);
    return g_seg_cells;
}
[[gnu::always_inline]] inline bool seg_cells_on() { return (__builtin_expect(g_seg_cells < 0, 0) ? read_seg_cells() : g_seg_cells) != 0; }

// orig: (host) both ends within the world, every coordinate a normal number above 0 and below 1024: what segment_collide asks of them before
// anything else, and none that its first operations would have to clamp
RAC1_COLL_OP bool seg_inside(const Vec4& a, const Vec4& b) {
    const auto out = [](const float& f) { return fbits(f) - 0x00800000u >= 0x44000000u; };
    return !(out(a.x) || out(a.y) || out(a.z) || out(b.x) || out(b.y) || out(b.z));
}

// The cells that a segment passes (or the blocks of 2^shift of them), nearest first, one at a time. segment_collide's lists hold them all before
// the first is looked at: each axis's crossings of the cells' sides as parts of the segment, kept within 0 .. 1, and the three made one (at equal
// parts x before y before z). A look for the floor goes down to the world's bottom, and its first cell or two decide it. The same parts by the same
// operations, of results alone, so the same cells in the same order; the first part of 1 ends them, as it ends the lists' walk.
struct CellSteps {
    static constexpr float kNone = 0x1p33f;  // (the lists' terminator: no more of this axis)
    float t[3], at[3], step[3], q[3], st[3];
    int32_t left[3];
    uint32_t dw[3], cellw;  // (a cell's word, or a block's: x, y, z a byte each)
    CellSteps(const L3& ps, const L3& seg, const uint32_t c0[3], const uint32_t c1[3], uint32_t shift, uint32_t axes)
        : cellw(c0[0] >> shift | (c0[1] >> shift) << 8 | (c0[2] >> shift) << 16) {
        const float d[3] = {seg.x, seg.y, seg.z}, p[3] = {ps.x, ps.y, ps.z};
        for (uint32_t ax = 0; ax < 3; ++ax) {
            const int32_t n = static_cast<int32_t>(c1[ax] >> shift) - static_cast<int32_t>(c0[ax] >> shift);
            t[ax] = kNone;
            if (n == 0 || ax >= axes) continue;
            const uint32_t in = (1u << shift) - 1u;
            left[ax] = n > 0 ? n : -n;
            at[ax] = static_cast<float>(static_cast<int32_t>((n > 0 ? (c0[ax] | in) + 1u : c0[ax] & ~in) << 12));
            step[ax] = static_cast<float>(n > 0 ? 4096 << shift : -(4096 << shift));
            dw[ax] = n > 0 ? 1u << (8 * ax) : 0u - (1u << (8 * ax));
            st[ax] = p[ax];
            q[ax] = cdiv(1.0f, d[ax]);
            t[ax] = part(ax);
        }
    }
    [[gnu::always_inline]] float part(uint32_t ax) const {
        const float v = cmul(csub(at[ax], st[ax]), q[ax]), low = pick(v, v, 0.0f);
        return pick(1.0f - low, low, 1.0f);
    }
    // the part at which the next cell is entered, `cellw` that cell from now on; 1: there is none
    [[gnu::always_inline]] float next() {
        const uint32_t ax = t[1] < t[0] ? (t[2] < t[1] ? 2u : 1u) : (t[2] < t[0] ? 2u : 0u);
        const float r = t[ax];
        if (r > 1.0f) return 1.0f;
        cellw += dw[ax];
        if (--left[ax] != 0) at[ax] += step[ax], t[ax] = part(ax);
        else t[ax] = kNone;
        return r;
    }
};

// orig: (host) the box about the segment's part ta .. tb, from the middle of the cell `cw`, one more each way: 16 bits each, as the original has them
struct CellBox {
    int16_t lo[3], hi[3];
};
RAC1_COLL_OP CellBox cell_box(const L3& ps, const L3& seg, float ta, float tb, const int32_t ci[3]) {
    const L3 pin = cadd3(cmuls(seg, ta), ps), pout = cadd3(cmuls(seg, tb), ps);
    const int32_t ri[3] = {static_cast<int32_t>(pin.x) - ci[0], static_cast<int32_t>(pin.y) - ci[1], static_cast<int32_t>(pin.z) - ci[2]};
    const int32_t ro[3] = {static_cast<int32_t>(pout.x) - ci[0], static_cast<int32_t>(pout.y) - ci[1], static_cast<int32_t>(pout.z) - ci[2]};
    CellBox b;
    for (uint32_t k = 0; k < 3; ++k) b.lo[k] = h16(std::min(ri[k], ro[k]) - 1), b.hi[k] = h16(std::max(ri[k], ro[k]) + 1);
    return b;
}
RAC1_COLL_OP void cell_middle(uint32_t cw, int32_t ci[3]) {
    ci[0] = static_cast<int32_t>((cw & 0xffu) << 12 | 0x800u), ci[1] = static_cast<int32_t>((cw << 4 & 0xff000u) | 0x800u), ci[2] = static_cast<int32_t>((cw >> 4 & 0xff000u) | 0x800u);
}

// What the walk over the cells leaves of the nearest contact: s6, best and vf25 .. vf29
struct SegNear {
    uint32_t what;
    float best;
    L3 v25, v26, v27, v28, v29;
};
// A cell's triangles as seg_tri takes one: the packed vertices, the segment's ends from the cell's middle, the segment, the middle
struct CellTris {
    const uint32_t* v;
    L3 a, b, d, org;
    uint32_t flags;
    SegNear* h;
};
// orig: (host) a packed vertex (x, y 10 bits << 6, z 12 bits << 4) as floats; GQR5 is s16
RAC1_COLL_OP L3 chunk_vert(uint32_t pv) {
    alignas(8) uint32_t q[2] = {(pv << 22) | (pv >> 4 & 0xffc0u), pv & 0xfff00000u};
    L3 r;
    __asm__("psq_l %0,0(%3),0,5\n\tpsq_l %2,4(%3),1,5\n\tps_merge11 %1,%0,%0" : "=&f"(r.x), "=f"(r.y), "=f"(r.z) : "b"(q), "m"(q));
    return r;
}
// orig: (host) one triangle that the box about the segment's part may touch: segment_collide_v's test of it (its tris_crossed), the same operations
[[maybe_unused, gnu::noinline]] static void seg_tri(const CellTris& k, uint32_t tw) {
    const uint32_t fl = k.flags, tf = tw >> 24;
    if ((fl & 0x80 & tf) != 0 || ((fl & 0x20) != 0 && (((fl >> 8) ^ tf) & 0x1f) == 0)) return;
    const L3 v1 = chunk_vert(k.v[tw & 0xffu]);
    const L3 e2 = csub3(chunk_vert(k.v[tw >> 8 & 0xffu]), v1), e3 = csub3(chunk_vert(k.v[tw >> 16 & 0xffu]), v1);
    const L3 n = copm(e3, e2);
    const float de = chsum(cmul3(csub3(v1, k.b), n));
    if ((fl & 0x10) == 0 && !(de > 0.0f)) return;
    const float ds = chsum(cmul3(csub3(v1, k.a), n));
    if ((fl & 0x10) == 0 ? !below(ds) : below(ds) == below(de)) return;
    SegNear& h = *k.h;
    const float q = cdiv(ds, chsum(cmul3(k.d, n)));
    if (!(h.best - q > 0.0f)) return;
    const L3 hp = cmadds(csub3(k.a, v1), k.d, q);
    if (below(chsum(cmul3(copm(hp, e2), n))) || below(chsum(cmul3(copm(e3, hp), n))) || below(chsum(cmul3(copm(csub3(hp, e2), csub3(e3, e2)), n)))) return;
    const L3 zero{0.0f, 0.0f, 0.0f}, wv1 = cadd3(v1, k.org);
    h.what = tf + 0x1000;
    h.best = cadd(0.0f, q);
    h.v25 = cadd3(hp, wv1);
    h.v26 = cadd3(n, zero);
    h.v27 = cadd3(zero, wv1);
    h.v28 = cadd3(e2, wv1);
    h.v29 = cadd3(e3, wv1);
}
// orig: (host) segment_collide_v's walk over the level's cells (flags & 1 clear), on a scene whose cells are all plain: each cell asked for when the
// one before it left the segment open, its words where the scene has them, a vertex made floats only for a triangle that the box may touch. How
// many cells it came to, those without a chunk among them.
//   A vertex's outcode: each of its three numbers against the box's, all in one subtraction, a field each (the fields' top bits set or clear
//   beforehand, so that none borrows from the next). (X << 6) - lo is negative in 16 bits where X - ceil(lo / 64) is in the field's 10, and
//   hi - (X << 6) where floor(hi / 64) - X is; z the same with 4 and 12
[[maybe_unused, gnu::noinline]] static uint32_t seg_level(const CollTreeScene& scene, CellSteps& cells, const L3& ps, const L3& pe, const L3& seg, uint32_t flags, SegNear& h) {
    constexpr uint32_t kTop = 1u << 9 | 1u << 19 | 1u << 31;
    uint32_t oc[256], visits = 0;
    CellTris k;
    k.d = seg, k.flags = flags, k.h = &h;
    __asm__ volatile("mtspr 901,%0" : : "r"(0x00070007u));  // (GQR5: s16, as the other forms here have it)
    for (float t = 0.0f; t != 1.0f;) {
        if (h.what != 0 && !(h.best > t)) break;
        ++visits;
        const uint32_t cw = cells.cellw;
        const float tn = cells.next(), ta = t;
        t = tn;
        const CollTreeScene::Cell c = scene.cell(static_cast<int32_t>(cw & 0xffu), static_cast<int32_t>(cw >> 8 & 0xffu), static_cast<int32_t>(cw >> 16));
        if (c.word == 0) continue;
        const uint32_t *const v = c.words + 1, head = c.words[0], nt = head & 0xffu, nv = head >> 16 & 0xffu, nq = head >> 24;
        if (nv == 0) continue;
        int32_t ci[3];
        cell_middle(cw, ci);
        const CellBox b = cell_box(ps, seg, ta, tn, ci);
        const uint32_t lo = (static_cast<uint32_t>((b.lo[0] + 63) >> 6) & 0x3ffu) | (static_cast<uint32_t>((b.lo[1] + 63) >> 6) & 0x3ffu) << 10 | static_cast<uint32_t>((b.lo[2] + 15) >> 4) << 20;
        const uint32_t hi = (static_cast<uint32_t>(b.hi[0] >> 6) & 0x3ffu) | (static_cast<uint32_t>(b.hi[1] >> 6) & 0x3ffu) << 10 | static_cast<uint32_t>(b.hi[2] >> 4) << 20;
        const uint32_t lom = lo & ~kTop, him = hi | kTop;
        for (uint32_t i = 0; i < nv; ++i) {
            const uint32_t p = v[i];
            const uint32_t under = ~(((p | kTop) - lom) ^ p ^ lo), over = ~((him - (p & ~kTop)) ^ p ^ hi);
            oc[i] = (under & kTop) | (over & kTop) >> 1;
        }
        const L3 org{static_cast<float>(ci[0]), static_cast<float>(ci[1]), static_cast<float>(ci[2])};
        k.v = v, k.org = org, k.a = csub3(ps, org), k.b = csub3(pe, org);
        const uint32_t *const tri = v + nv, *const x = tri + nt;
        for (uint32_t i = 0; i < nt; ++i) {
            const uint32_t tw = tri[i];
            if ((oc[tw & 0xffu] & oc[tw >> 8 & 0xffu] & oc[tw >> 16 & 0xffu]) == 0) seg_tri(k, tw);
        }
        for (uint32_t i = 0; i < nq; ++i) {  // (a quad's second half: its triangle's first and third corners, and one of the bytes behind the triangles)
            const uint32_t w = tri[i], tw = (w & 0xff0000ffu) | (w >> 8 & 0xff00u) | (x[i >> 2] >> ((i & 3u) * 8) & 0xffu) << 16;
            if ((oc[tw & 0xffu] & oc[tw >> 8 & 0xffu] & oc[tw >> 16 & 0xffu]) == 0) seg_tri(k, tw);
        }
    }
    return visits;
}
// orig: (host) what the walk by the original's buffers would have left in them and in its vertices over seg_level's `visits` cells, for the few that read them
// afterwards (a moby's record that names joints it does not have, its triangle that names a vertex it does not have): the vertices after those that
// the mobys have written since
[[maybe_unused, gnu::noinline, gnu::cold]] static void seg_level_left(CollTreeSrc& src, CellSteps cells, const L3& ps, const L3& seg, uint32_t visits, CollChunkBufs& bufs, CollVerts& verts) {
    const auto fetch = [&](uint32_t b, uint32_t cw) {
        const CollTreeScene::Cell c = src.cell(static_cast<int32_t>(cw & 0xffu), static_cast<int32_t>(cw >> 8 & 0xffu), static_cast<int32_t>(cw >> 16));
        bufs.clear_head(b);
        if (c.word != 0) src.fetch(bufs, b, c);
    };
    CollVerts left{};
    fetch(0, cells.cellw);
    uint32_t b = 1;
    for (float t = 0.0f; visits != 0; --visits) {
        const uint32_t cw = cells.cellw;
        const float tn = cells.next();
        b ^= 1;
        if (tn != 1.0f) fetch(b ^ 1, cells.cellw);
        const uint32_t head = bufs.w[b][0], nv = head >> 16 & 0xffu;
        if (nv != 0) {
            int32_t ci[3];
            cell_middle(cw, ci);
            const CellBox box = cell_box(ps, seg, t, tn, ci);
            coll_chunk_vertices(bufs, b, box.lo, box.hi, left);
            if (head >> 24 != 0) coll_chunk_quads(bufs, b, 4 + nv * 4, 4 + nv * 4 + (head & 0xffu) * 4, head >> 24);
        }
        t = tn;
    }
    const uint32_t have = verts.n;
    if (left.n > have) {
        verts.room(left.n);
        std::memcpy(static_cast<void*>(&verts.v[have]), &left.v[have], (left.n - have) * sizeof(CollVerts::Vert));
    }
}
inline stepfast::Check g_level_check("a segment's cells");

}  // namespace collide_detail
}  // namespace rac1
#endif  // __WIIU__
#endif
