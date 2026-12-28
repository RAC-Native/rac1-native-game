// Ported VU1 microcode: the shadow-mesh program (see shadows_vu1.h), instruction by instruction
// (the micro addresses in the comments; "|" joins an instruction's upper and lower halves, which
// read the registers as before it: no pair here writes what its partner reads). Its state lives
// in the VU1 registers and memory as on the hardware. Float ops follow the VU rules (operands and
// results: denormals signed zero, Inf / NaN the signed largest float). Every MULq / MULAq here
// reads the Q of the last DIV, issued at least 7 instructions before (checked on every path), so
// Q is set at the DIV. The clip flags are read by FCAND / FCOR at least 4 instructions after the
// CLIPs they test. MAC / status flags are not modelled (not read).
//
// Data memory: two input buffers (BASE 0, OFFSET 0x1d2) of a batch: +0 the GIF tag (NLOOP the
// vertex count; a triangle strip), then per vertex ST (q 1), RGBA (integers), XYZ (w 1); 0x3a4..
// 0x3af the start-up's constants (vf18..21 the screen matrix, vf22..25 the clip matrix, 0x3ac the
// clipped fans' GIF tag, w the screen scale k, 0x3ad / 0x3ae vf29 / vf30 the screen scale /
// offset, 0x3af vf7 (fog min, max)); 0x3b3 the clipper's saved vi6 / vi7 / vi15 / Q, 0x3b4 /
// 0x3cd its two polygon buffers, 0x3e6 its GIF packet (the fan's tag, then its vertices).
#if defined(__WIIU__) || defined(RAC1_WIIU_VIEW_PC)
#include <game/render/wiiu_view.h>
#endif
#if RAC1_WIIU_VIEW
//
// (host, 2026-10-31) The program's instructions are in shadows_vu1_body.inc, compiled twice: with the exact lane rules (`exact`, the
// port as it always ran) and with the same rules decided on the FPU (`fast`, vu1_fast.inc: the Wii U's default, RAC1_VU1_FAST); both
// leave the same registers, flags, memory and kicks, bit for bit (RAC1_VU1_FAST=2 compares them at every start).
#endif
#include <game/ovl/shadows_vu1.h>

#include <game/ovl/ovl_common.h>
#include <runtime/vu/vu1.h>
#if RAC1_WIIU_VIEW
#if RAC1_WIIU_VIEW
#include <platform/per_thread.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
#endif

namespace rac1 {

namespace {

constexpr int X = 1, Y = 2, Z = 4, W = 8, XY = X | Y, XYZ = X | Y | Z, ZW = Z | W, XW = X | W, YW = Y | W, YZW = Y | Z | W, XYZW = 15;

#if RAC1_WIIU_VIEW
#include <game/ovl/vu1_fast.inc>

namespace exact {

#endif
// orig: (helper) a VU float operand / result by the VU rules
float op(const VUVector& v, int l) { return vuc(u2f(v.u[l])); }
float opf(float f) { return vuc(f); }
void put(VUVector& d, int l, float r) { d.u[l] = f2u(vuc(r)); }
#if RAC1_WIIU_VIEW
#else
// orig: (helper) ADD / SUB (vectors), ADDbc / SUBbc / MULbc (a broadcast operand)
void add(VUVector& d, const VUVector& a, const VUVector& b, int m) {
    const VUVector A = a, B = b;
    for (int l = 0; l < 4; ++l) if (m & (1 << l)) put(d, l, op(A, l) + op(B, l));
}
void sub(VUVector& d, const VUVector& a, const VUVector& b, int m) {
    const VUVector A = a, B = b;
    for (int l = 0; l < 4; ++l) if (m & (1 << l)) put(d, l, op(A, l) - op(B, l));
}
// orig: (helper)
void addbc(VUVector& d, const VUVector& a, float b, int m) {
    const VUVector A = a;
    for (int l = 0; l < 4; ++l) if (m & (1 << l)) put(d, l, op(A, l) + opf(b));
}
// orig: (helper)
void subbc(VUVector& d, const VUVector& a, float b, int m) {
    const VUVector A = a;
    for (int l = 0; l < 4; ++l) if (m & (1 << l)) put(d, l, op(A, l) - opf(b));
}
// orig: (helper)
void mulbc(VUVector& d, const VUVector& a, float b, int m) {
    const VUVector A = a;
    for (int l = 0; l < 4; ++l) if (m & (1 << l)) put(d, l, op(A, l) * opf(b));
}
// orig: (helper) MULA (vectors) / MULAbc / MADDAbc into ACC, MADDbc from ACC into d (xyzw)
void mula(VUState& s, const VUVector& a, const VUVector& b) {
    const VUVector A = a, B = b;
    for (int l = 0; l < 4; ++l) put(s.acc, l, op(A, l) * op(B, l));
}
void mulabc(VUState& s, const VUVector& a, float b) {
    const VUVector A = a;
    for (int l = 0; l < 4; ++l) put(s.acc, l, op(A, l) * opf(b));
}
// orig: (helper)
void maddabc(VUState& s, const VUVector& a, float b) {
    const VUVector A = a;
    for (int l = 0; l < 4; ++l) put(s.acc, l, op(s.acc, l) + op(A, l) * opf(b));
}
// orig: (helper)
void maddbc(VUState& s, VUVector& d, const VUVector& a, float b) {
    const VUVector A = a, C = s.acc;
    for (int l = 0; l < 4; ++l) put(d, l, op(C, l) + op(A, l) * opf(b));
}
#endif
// orig: (helper) MAXbc / MINIbc: compared as signed integers (both negative: reversed)
uint32_t fmax(uint32_t a, uint32_t b) {
    const int32_t x = static_cast<int32_t>(a), y = static_cast<int32_t>(b);
    return static_cast<uint32_t>((x < 0 && y < 0) ? std::min(x, y) : std::max(x, y));
}
uint32_t fmin(uint32_t a, uint32_t b) {
    const int32_t x = static_cast<int32_t>(a), y = static_cast<int32_t>(b);
    return static_cast<uint32_t>((x < 0 && y < 0) ? std::max(x, y) : std::min(x, y));
}
#if RAC1_WIIU_VIEW
// orig: (helper) a w lane's max / min with a broadcast lane (b's lane l)
void maxw(VUVector& d, const VUVector& b, int l) { d.u[3] = fmax(d.u[3], b.u[l]); }
void miniw(VUVector& d, const VUVector& b, int l) { d.u[3] = fmin(d.u[3], b.u[l]); }
// orig: (helper) FTOI4 / FTOI0 (truncated, saturating) of all four lanes
#else
// orig: (helper) FTOI4 / FTOI0 (truncated, saturating) and ITOF0 of all four lanes
#endif
void ftoi(VUVector& d, float scale) {
    for (int l = 0; l < 4; ++l) {
        const float f = u2f(d.u[l]) * scale;
        const uint32_t u = f2u(f);
        d.u[l] = (u & 0x7f800000u) >= 0x4f000000u ? ((u & 0x80000000u) != 0 ? 0x80000000u : 0x7fffffffu) : static_cast<uint32_t>(static_cast<int32_t>(f));
    }
#if RAC1_WIIU_VIEW
#else
}
// orig: (helper)
void itof0(VUVector& d) {
    for (int l = 0; l < 4; ++l) d.f[l] = static_cast<float>(static_cast<int32_t>(d.u[l]));
#endif
}
// orig: (helper) CLIPw.xyz v, v.w: six outside bits shifted into the clip flags
void clipw(VUState& s, const VUVector& v) {
    const uint32_t w = v.u[3];
    const int32_t lim = (w & 0x7f800000u) != 0 ? static_cast<int32_t>(w & 0x7fffffffu) : 0x007fffff;
    uint32_t c = s.clipflag << 6;
    for (int i = 0; i < 3; ++i) {
        if (static_cast<int32_t>(v.u[i]) > lim) c |= 1u << (2 * i);
        if (static_cast<int32_t>(v.u[i] ^ 0x80000000u) > lim) c |= 2u << (2 * i);
    }
    s.clipflag = c & 0xffffff;
}
#if RAC1_WIIU_VIEW
// orig: (helper) DIV Q, a.la / b.lb (by zero: the signed largest float)
void divq(VUState& s, const VUVector& av, int la, const VUVector& bv, int lb) {
    const uint32_t a = av.u[la], b = bv.u[lb];
#else
// orig: (helper) FCAND / FCOR vi1
int16_t fcand(const VUState& s, uint32_t m) { return (s.clipflag & m) != 0 ? 1 : 0; }
int16_t fcor(const VUState& s, uint32_t m) { return ((s.clipflag | m) & 0xffffff) == 0xffffff ? 1 : 0; }
// orig: (helper) DIV Q, a / b (by zero: the signed largest float)
void divq(VUState& s, uint32_t a, uint32_t b) {
#endif
    const float x = vuc(u2f(a)), y = vuc(u2f(b));
    if (y == 0.0f) s.q = u2f(((a ^ b) & 0x80000000u) != 0 ? 0xff7fffffu : 0x7f7fffffu);
    else s.q = vuc(x / y);
}
#if RAC1_WIIU_VIEW
// orig: (helper) the w lane copied (a result of the ops: a zero or a normal number)
void cpw(VUVector& d, const VUVector& s) { d.u[3] = s.u[3]; }

#include <game/ovl/shadows_vu1_body.inc>

}  // namespace exact

namespace fast {

// orig: (helper) the same rules on the FPU (vu1_fast.inc)
float op(const VUVector& v, int l) { return fvuc(v.f[l]); }
float opf(float f) { return fvuc(f); }
void put(VUVector& d, int l, float r) { d.f[l] = fvuc(r); }
// orig: (helper) MAX / MINI on the bits: for zeros and normal numbers, not both zeros, the bits' order is the values' (both negative
// reversed: the larger value); the rest as the exact one
void maxw(VUVector& d, const VUVector& b, int l) {
    const float x = d.f[3], y = b.f[l];
    if (__builtin_expect(fnorm(x) && fnorm(y) && !(x == 0.0f && y == 0.0f), 1)) {
        if (y > x) d.f[3] = y;
        return;
    }
    exact::maxw(d, b, l);
}
void miniw(VUVector& d, const VUVector& b, int l) {
    const float x = d.f[3], y = b.f[l];
    if (__builtin_expect(fnorm(x) && fnorm(y) && !(x == 0.0f && y == 0.0f), 1)) {
        if (y < x) d.f[3] = y;
        return;
    }
    exact::miniw(d, b, l);
}
// orig: (helper) FTOI: below 2^31 in size the conversion (truncated); 2^31 and past it, infinities and NaNs saturate by the sign
void ftoi(VUVector& d, float scale) {
    for (int l = 0; l < 4; ++l) {
        const float f = d.f[l] * scale;
        if (__builtin_expect(__builtin_fabsf(f) < 2147483648.0f, 1)) d.s[l] = static_cast<int32_t>(f);
        else d.u[l] = (f2u(f) & 0x80000000u) != 0 ? 0x80000000u : 0x7fffffffu;
    }
}
// orig: (helper) CLIP: for zeros and normal numbers (every lane) the bits' compares are the values' (|x| > |w|; a zero w: any
// non-zero x); the rest as the exact one
void clipw(VUState& s, const VUVector& v) {
    const float x = v.f[0], y = v.f[1], z = v.f[2], w = v.f[3];
    if (__builtin_expect(fnorm(x) && fnorm(y) && fnorm(z) && fnorm(w), 1)) {
        const float aw = __builtin_fabsf(w);
        uint32_t c = s.clipflag << 6;
        if (x > aw) c |= 1u;
        if (-x > aw) c |= 2u;
        if (y > aw) c |= 4u;
        if (-y > aw) c |= 8u;
        if (z > aw) c |= 16u;
        if (-z > aw) c |= 32u;
        s.clipflag = c & 0xffffff;
        return;
    }
    exact::clipw(s, v);
}
// orig: (helper) DIV: by zero as the exact one
void divq(VUState& s, const VUVector& av, int la, const VUVector& bv, int lb) {
    const float x = fvuc(av.f[la]), y = fvuc(bv.f[lb]);
    if (__builtin_expect(y != 0.0f, 1)) {
        s.q = fvuc(x / y);
        return;
    }
    exact::divq(s, av, la, bv, lb);
}
// orig: (helper)
void cpw(VUVector& d, const VUVector& s) { d.f[3] = s.f[3]; }

#include <game/ovl/shadows_vu1_body.inc>

}  // namespace fast

}  // namespace

#if RAC1_WIIU_VIEW
namespace {
#if defined(__WIIU__)
platform::PerThread<Vu7HostRequest*> g_vu7_req;
Vu7HostRequest*& vu7_slot() { return g_vu7_req.get(); }
#else
// (the PC's view, RAC1_WIIU_VIEW_PC: thread_local as the PC has it)
thread_local Vu7HostRequest* g_vu7_req = nullptr;
Vu7HostRequest*& vu7_slot() { return g_vu7_req; }
#endif
// (host) the request's start, 0xc / 0xe with the fast rules (shadows_vu1.h); true: the program ran on the last vertices only
bool host_start(VUState& s, uint32_t start, const std::function<void(uint32_t)>& kick) {
    Vu7HostRequest*& slot = vu7_slot();
    Vu7HostRequest* r = slot;
    slot = nullptr;
    if (r == nullptr || r->mode == 0) return false;
    const uint32_t x = s.xtop & 0x3ffu;
    uint32_t lo[2];
    std::memcpy(lo, &s.mem[x << 4], 8);
    const uint32_t n = lo[0] & 0x7fffu;  // (the tag's NLOOP, its low word on either host: EE memory's words are native)
    // the fog's clamp [vf7.x, vf7.y] within [0, 2048): ADC is bit 15 of the vertex's w x 16, set by the 2048 0xe adds alone
    const float fmin = s.vf[7].f[0], fmax = s.vf[7].f[1];
    // the vertices the program still runs on: 0xe the last three; 0xc the last four or five, the parity of the whole batch's count (its
    // loop counts n - 3 down to zero, two vertices a turn: at n = 3 it would run 65,536 turns over the whole data memory, and it ends on
    // another path for an even n than for an odd one)
    const uint32_t m = start == 0xe ? 3 : 4 + (n & 1);
    if (n <= m || n > 0x150 || !(fmin >= 0.0f && fmax >= 0.0f && fmin < 2048.0f && fmax < 2048.0f)) return false;
    r->done = true;
    r->flags.assign(n, 1);
    uint8_t c[0x151];
    const uint32_t clip0 = s.clipflag;
    if (start == 0xe) fast::strip_flags_e(s, x, n, r->flags.data(), c);
    if (r->mode != 1) {
        s.clipflag = clip0;  // (check: the program runs from the state it would have had)
        return false;
    }
    // the last m vertices as a batch of their own, its tag over vertex n - m - 1's XYZ (put back after): the same strip ends, its
    // kicks the GS state of the whole batch's, the clip flags it reads the ones the whole run would have there
    const uint32_t x2 = (x + 3 * (n - m)) & 0x3ffu;
    uint8_t saved[16];
    std::memcpy(saved, &s.mem[x2 << 4], 16);
    std::memcpy(&s.mem[x2 << 4], &s.mem[x << 4], 16);
    uint32_t t0;
    std::memcpy(&t0, &s.mem[x2 << 4], 4);
    t0 = (t0 & ~0x7fffu) | m;
    std::memcpy(&s.mem[x2 << 4], &t0, 4);
    if (start == 0xe) s.clipflag = c[n - 4];
    else s.clipflag = clip0;
    const uint32_t xtop0 = s.xtop;
    s.xtop = x2;
    fast::program(s, start, kick);
    s.xtop = xtop0;
    std::memcpy(&s.mem[x2 << 4], saved, 16);
    r->replaced = true;
    r->tail = m;
    return true;
}
}  // namespace

// orig: (host) see shadows_vu1.h
void shadows_vu1_host_request(Vu7HostRequest* r) { vu7_slot() = r; }
#endif

// orig: 0x0010e818 (exact or fast: RAC1_VU1_FAST, vu1_fast.inc)
void shadows_vu1(VUState& s, uint32_t start, const std::function<void(uint32_t)>& kick) {
#if RAC1_WIIU_VIEW
    if ((start == 0xc || start == 0xe) && vu1_fast_mode() == 1 && host_start(s, start, kick)) return;
#endif
    switch (vu1_fast_mode()) {
    case 0: exact::program(s, start, kick); return;
    case 2: vu1_fast_check("shadows (program 7)", s, start, kick, exact::program, fast::program); return;
    default: fast::program(s, start, kick); return;
    }
#else
// orig: (helper) LQ / SQ / LQI / SQI / ILW / ISW on the 16 KB memory (qword addresses wrap)
uint8_t* qw(VUState& s, int32_t a) { return &s.mem[(static_cast<uint32_t>(a) & 0x3ff) << 4]; }
void lq(VUState& s, VUVector& d, int32_t a, int m = XYZW) {
    uint32_t q[4];
    std::memcpy(q, qw(s, a), 16);
    for (int l = 0; l < 4; ++l) if (m & (1 << l)) d.u[l] = q[l];
}
void sq(VUState& s, const VUVector& v, int32_t a, int m = XYZW) {
    uint32_t q[4];
    std::memcpy(q, qw(s, a), 16);
    for (int l = 0; l < 4; ++l) if (m & (1 << l)) q[l] = v.u[l];
    std::memcpy(qw(s, a), q, 16);
}
// orig: (helper)
void lqi(VUState& s, VUVector& d, int16_t& a) {
    lq(s, d, a);
    a = static_cast<int16_t>(a + 1);
}
// orig: (helper)
void sqi(VUState& s, const VUVector& v, int16_t& a) {
    sq(s, v, a);
    a = static_cast<int16_t>(a + 1);
}
// orig: (helper)
int16_t ilw(VUState& s, int32_t a, int lane) {
    uint32_t w;
    std::memcpy(&w, qw(s, a) + 4 * lane, 4);
    return static_cast<int16_t>(w & 0xffff);
}
// orig: (helper)
void isw(VUState& s, int16_t v, int32_t a, int lane) {
    const uint32_t w = static_cast<uint16_t>(v);
    std::memcpy(qw(s, a) + 4 * lane, &w, 4);
}
int16_t i16(int32_t v) { return static_cast<int16_t>(v); }
// orig: (helper) the vertex transform: ACC = r3 w, + r0 x, + r1 y, d = ACC + r2 z
void xform(VUState& s, VUVector& d, int r) {
    const VUVector v = d;
    mulabc(s, s.vf[r + 3], op(s.vf[0], 3));
    maddabc(s, s.vf[r], op(v, 0));
    maddabc(s, s.vf[r + 1], op(v, 1));
    maddbc(s, d, s.vf[r + 2], op(v, 2));
}
// orig: (helper) a lane's max / min with a broadcast bit pattern
void maxw(VUVector& d, uint32_t b) { d.u[3] = fmax(d.u[3], b); }
void miniw(VUVector& d, uint32_t b) { d.u[3] = fmin(d.u[3], b); }

// The clipper's polygon emits (subroutines returning by JR vi10): the edge from vf3 (previous
// vertex: vf14 ST, vf15 colour) to vf10 (current: vf16, vf17) cut at Q along it.
// orig: (helper) 0x22b: entering — the cut point, then the current vertex
void clip_in(VUState& s) {
    auto& vf = s.vf;
    auto& vi = s.vi;
    sub(vf[11], vf[10], vf[3], XYZW);
    mulabc(s, vf[11], s.q);
    maddbc(s, vf[11], vf[3], op(vf[0], 3));
    sqi(s, vf[11], vi[8]);
    sub(vf[11], vf[16], vf[14], XYZW);
    mulabc(s, vf[11], s.q);
    maddbc(s, vf[11], vf[14], op(vf[0], 3));
    sqi(s, vf[11], vi[8]);
    sub(vf[11], vf[17], vf[15], XYZW);
    mulabc(s, vf[11], s.q);
    maddbc(s, vf[11], vf[15], op(vf[0], 3));
    sqi(s, vf[11], vi[8]);
    sqi(s, vf[10], vi[8]);
    sqi(s, vf[16], vi[8]);
    sqi(s, vf[17], vi[8]);
    vi[9] = i16(vi[9] + 2);  // 0x23b (JR's delay slot)
}
// orig: (helper) 0x23c: leaving — the cut point only
void clip_out(VUState& s) {
    auto& vf = s.vf;
    auto& vi = s.vi;
    sub(vf[10], vf[10], vf[3], XYZW);
    vi[9] = i16(vi[9] + 1);
    sub(vf[16], vf[16], vf[14], XYZW);
    sub(vf[17], vf[17], vf[15], XYZW);
    mulabc(s, vf[10], s.q);
    maddbc(s, vf[10], vf[3], op(vf[0], 3));
    mulabc(s, vf[16], s.q);
    maddbc(s, vf[16], vf[14], op(vf[0], 3));
    mulabc(s, vf[17], s.q);
    sqi(s, vf[10], vi[8]);
    maddbc(s, vf[17], vf[15], op(vf[0], 3));
    sqi(s, vf[16], vi[8]);
    sqi(s, vf[17], vi[8]);  // 0x246 (JR's delay slot)
}
// orig: (helper) 0x247: both inside — the current vertex
void clip_keep(VUState& s) {
    auto& vf = s.vf;
    auto& vi = s.vi;
    sqi(s, vf[10], vi[8]);
    sqi(s, vf[16], vi[8]);
    sqi(s, vf[17], vi[8]);
    vi[9] = i16(vi[9] + 1);  // 0x24b
}

// One clipping plane over the polygon at vi15 (vi7 vertices) into vi8: per edge (vi11 the
// previous vertex, vi12 the current) the cut factor and the emit chosen by the two clip results.
// `c` the lane (0 x, 1 y, 2 z), `neg` the side (true: c < -w, the A form; false: c > w), `ret` the
// address loaded into vi10, `both` / `prev` / `cur` the FCOR masks (both outside, previous only,
// current only).
// orig: (helper) the planes at 0x13e (z, -w), 0x166 (x, -w), 0x18e (x, +w), 0x1b7 (y, -w),
// 0x1df (y, +w)
void clip_plane(VUState& s, int c, bool neg, int16_t ret, uint32_t both, uint32_t prev, uint32_t cur) {
    auto& vf = s.vf;
    auto& vi = s.vi;
    const int C = 1 << c;
    vi[12] = i16(vi[7] - 1);
    vi[11] = i16(vi[12] + vi[12]);
    vi[11] = i16(vi[11] + vi[12]);
    vi[11] = i16(vi[11] + vi[15]);
    vi[12] = vi[15];
    for (;;) {
        lq(s, vf[3], vi[11]);
        lq(s, vf[10], vi[12]);
        lq(s, vf[14], vi[11] + 1);
        lq(s, vf[15], vi[11] + 2);
        clipw(s, vf[3]);
        lq(s, vf[16], vi[12] + 1);
        if (neg) {
            sub(vf[11], vf[10], vf[3], C | W);
            lq(s, vf[17], vi[12] + 2);
            addbc(vf[11], vf[11], op(vf[11], c), W);
            subbc(vf[11], vf[0], op(vf[3], 3), C);
            subbc(vf[11], vf[11], op(vf[3], c), C);
        } else {
            sub(vf[11], vf[10], vf[3], C);
            lq(s, vf[17], vi[12] + 2);
            sub(vf[11], vf[3], vf[10], W);
            addbc(vf[11], vf[11], op(vf[11], c), W);
            addbc(vf[11], vf[0], op(vf[3], 3), C);
            subbc(vf[11], vf[11], op(vf[3], c), C);
        }
        clipw(s, vf[10]);
        divq(s, vf[11].u[c], vf[11].u[3]);
        vi[10] = ret;
        vi[1] = fcor(s, both);
        const bool skip = vi[1] != 0;
        vi[1] = fcor(s, prev);  // (IBNE's delay slot)
        if (!skip) {
            const bool in = vi[1] != 0;
            vi[1] = fcor(s, cur);  // (IBNE's delay slot)
            if (in) clip_in(s);
            else if (vi[1] != 0) clip_out(s);
            else clip_keep(s);
        }
        // the return address: vi10
        vi[7] = i16(vi[7] - 1);
        vi[11] = vi[12];
        vi[12] = i16(vi[12] + 3);
        if (vi[7] == 0) break;
    }
}

}  // namespace

// orig: 0x0010e818
void shadows_vu1(VUState& s, uint32_t start, const std::function<void(uint32_t)>& kick) {
    auto& vf = s.vf;
    auto& vi = s.vi;
    const float one = op(vf[0], 3);
    if (start == 0) {  // 0x000..0x00b: the constants (0x00b the E bit's delay slot)
        static const int regs[12] = {18, 19, 20, 21, 22, 23, 24, 25, 31, 29, 30, 7};
        for (int k = 0; k < 12; ++k) lq(s, vf[regs[k]], 0x3a4 + k);
        return;
    }
    if (start == 0xc) {
        vi[15] = static_cast<int16_t>(s.xtop);  // 0x00d XTOP (B's delay slot)
        // 0x010
        vi[1] = 0x7fff;
        vi[12] = ilw(s, vi[15], 0);
        vi[12] = i16(vi[12] & vi[1]);
        vi[6] = i16(vi[15] + 1);
        vi[7] = i16(vi[15] + 1);
        lq(s, vf[8], vi[6] + 2);
        lq(s, vf[12], vi[6]);
        vi[6] = i16(vi[6] + 3);
        xform(s, vf[8], 18);  // 0x018..0x01b
        lq(s, vf[1], vi[6] + 2);
        lq(s, vf[5], vi[6]);
        divq(s, vf[31].u[3], vf[8].u[3]);
        vi[6] = i16(vi[6] + 3);
        xform(s, vf[1], 18);  // 0x023..0x026
        vf[9].u[3] = vf[8].u[3];
        mulbc(vf[9], vf[8], s.q, XYZ);
        mulbc(vf[13], vf[12], s.q, XYZ);
        lq(s, vf[8], vi[6] + 2);
        lq(s, vf[12], vi[6]);
        divq(s, vf[31].u[3], vf[1].u[3]);
        vi[6] = i16(vi[6] + 3);
        add(vf[9], vf[9], vf[30], XYZW);  // 0x02e
        mulabc(s, vf[21], one);
        maddabc(s, vf[18], op(vf[8], 0));
        maddabc(s, vf[19], op(vf[8], 1));
        maxw(vf[9], vf[7].u[0]);
        vf[2].u[3] = vf[1].u[3];
        { const VUVector v = vf[8]; maddbc(s, vf[8], vf[20], op(v, 2)); }
        miniw(vf[9], vf[7].u[1]);
        mulbc(vf[2], vf[1], s.q, XYZ);
        mulbc(vf[6], vf[5], s.q, XYZ);
        vi[12] = i16(vi[12] - 3);
        for (;;) {
            // 0x037
            lq(s, vf[1], vi[6] + 2);
            divq(s, vf[31].u[3], vf[8].u[3]);
            ftoi(vf[9], 16.0f);
            lq(s, vf[5], vi[6]);
            add(vf[2], vf[2], vf[30], XYZW);
            vi[6] = i16(vi[6] + 3);
            mulabc(s, vf[21], one);
            maddabc(s, vf[18], op(vf[1], 0));
            vi[12] = i16(vi[12] - 1);
            maddabc(s, vf[19], op(vf[1], 1));
            sq(s, vf[13], vi[7]);
            maxw(vf[2], vf[7].u[0]);
            sq(s, vf[9], vi[7] + 2);
            { const VUVector v = vf[1]; maddbc(s, vf[1], vf[20], op(v, 2)); }
            vf[9].u[3] = vf[8].u[3];
            miniw(vf[2], vf[7].u[1]);
            mulbc(vf[9], vf[8], s.q, XYZ);  // 0x041 | IBEQ vi12, vi0 -> 0x071
            const bool done = vi[12] == 0;
            mulbc(vf[13], vf[12], s.q, XYZ);
            vi[7] = i16(vi[7] + 3);
            if (done) {
                // 0x071
                lq(s, vf[8], vi[6] + 2);
                divq(s, vf[29].u[3], vf[1].u[3]);
                lq(s, vf[12], vi[6]);
                ftoi(vf[2], 16.0f);
                add(vf[9], vf[9], vf[30], XYZW);
                mulabc(s, vf[21], one);
                maddabc(s, vf[18], op(vf[8], 0));
                sq(s, vf[6], vi[7]);
                maddabc(s, vf[19], op(vf[8], 1));
                sq(s, vf[2], vi[7] + 2);
                maxw(vf[9], vf[7].u[0]);
                vf[2].u[3] = vf[1].u[3];
                { const VUVector v = vf[8]; maddbc(s, vf[8], vf[20], op(v, 2)); }
                miniw(vf[9], vf[7].u[1]);
                mulbc(vf[2], vf[1], s.q, XYZ);
                mulbc(vf[6], vf[5], s.q, XYZ);
                vi[7] = i16(vi[7] + 3);
                divq(s, vf[29].u[3], vf[8].u[3]);  // 0x07f
                ftoi(vf[9], 16.0f);
                add(vf[2], vf[2], vf[30], XYZW);
                sq(s, vf[13], vi[7]);
                sq(s, vf[9], vi[7] + 2);
                maxw(vf[2], vf[7].u[0]);
                vf[9].u[3] = vf[8].u[3];
                miniw(vf[2], vf[7].u[1]);
                mulbc(vf[9], vf[8], s.q, XYZ);
                mulbc(vf[13], vf[12], s.q, XYZ);
                vi[7] = i16(vi[7] + 3);
                ftoi(vf[2], 16.0f);
                sq(s, vf[6], vi[7]);
                sq(s, vf[2], vi[7] + 2);
                kick(static_cast<uint16_t>(vi[15]));  // 0x091 XGKICK; 0x092 [E]
                lq(s, vf[31], 0x3ac);                 // 0x093 (the E bit's delay slot)
                return;
            }
            // 0x043
            lq(s, vf[8], vi[6] + 2);
            divq(s, vf[31].u[3], vf[1].u[3]);
            ftoi(vf[2], 16.0f);
            lq(s, vf[12], vi[6]);
            add(vf[9], vf[9], vf[30], XYZW);
            vi[6] = i16(vi[6] + 3);
            mulabc(s, vf[21], one);
            maddabc(s, vf[18], op(vf[8], 0));
            vi[12] = i16(vi[12] - 1);
            maddabc(s, vf[19], op(vf[8], 1));
            sq(s, vf[6], vi[7]);
            maxw(vf[9], vf[7].u[0]);
            sq(s, vf[2], vi[7] + 2);
            { const VUVector v = vf[8]; maddbc(s, vf[8], vf[20], op(v, 2)); }
            vf[2].u[3] = vf[1].u[3];
            miniw(vf[9], vf[7].u[1]);
            mulbc(vf[2], vf[1], s.q, XYZ);  // 0x04d | IBNE vi12, vi0 -> 0x037
            const bool more = vi[12] != 0;
            mulbc(vf[6], vf[5], s.q, XYZ);
            vi[7] = i16(vi[7] + 3);
            if (more) continue;
            // 0x04f
            lq(s, vf[1], vi[6] + 2);
            divq(s, vf[31].u[3], vf[8].u[3]);
            lq(s, vf[5], vi[6]);
            ftoi(vf[9], 16.0f);
            add(vf[2], vf[2], vf[30], XYZW);
            mulabc(s, vf[21], one);
            maddabc(s, vf[18], op(vf[1], 0));
            sq(s, vf[13], vi[7]);
            maddabc(s, vf[19], op(vf[1], 1));
            sq(s, vf[9], vi[7] + 2);
            maxw(vf[2], vf[7].u[0]);
            vf[9].u[3] = vf[8].u[3];
            { const VUVector v = vf[1]; maddbc(s, vf[1], vf[20], op(v, 2)); }
            miniw(vf[2], vf[7].u[1]);
            mulbc(vf[9], vf[8], s.q, XYZ);
            mulbc(vf[13], vf[12], s.q, XYZ);
            vi[7] = i16(vi[7] + 3);
            divq(s, vf[29].u[3], vf[1].u[3]);  // 0x05d
            ftoi(vf[2], 16.0f);
            add(vf[9], vf[9], vf[30], XYZW);
            sq(s, vf[6], vi[7]);
            sq(s, vf[2], vi[7] + 2);
            maxw(vf[9], vf[7].u[0]);
            vf[2].u[3] = vf[1].u[3];
            miniw(vf[9], vf[7].u[1]);
            mulbc(vf[2], vf[1], s.q, XYZ);
            mulbc(vf[6], vf[5], s.q, XYZ);
            vi[7] = i16(vi[7] + 3);
            ftoi(vf[9], 16.0f);
            sq(s, vf[13], vi[7]);
            sq(s, vf[9], vi[7] + 2);
            kick(static_cast<uint16_t>(vi[15]));  // 0x06f XGKICK; 0x070 [E]
            lq(s, vf[8], vi[6] + 2);              // 0x071 (the E bit's delay slot)
            return;
        }
    }
    // start 0xe: 0x00f XTOP (B's delay slot), the clipped batch from 0x093
    vi[15] = static_cast<int16_t>(s.xtop);
    lq(s, vf[31], 0x3ac);
    vi[1] = 0x7fff;
    vi[13] = ilw(s, vi[15], 0);
    vi[13] = i16(vi[13] & vi[1]);
    vi[6] = i16(vi[15] + 1);
    vi[7] = i16(vi[15] + 1);
    lq(s, vf[8], vi[6] + 2);
    lq(s, vf[12], vi[6]);
    vi[6] = i16(vi[6] + 3);
    mulabc(s, vf[25], one);  // 0x09c | LOI 2048
    s.i = 2048.0f;
    {
        const VUVector v = vf[8];
        maddabc(s, vf[22], op(v, 0));
        maddabc(s, vf[23], op(v, 1));
        maddbc(s, vf[8], vf[24], op(v, 2));
    }
    put(vf[4], 3, one * opf(s.i));  // 0x0a0 MULi.w vf4, vf0, I
    lq(s, vf[1], vi[6] + 2);
    lq(s, vf[5], vi[6]);
    divq(s, vf[0].u[3], vf[8].u[3]);
    vi[6] = i16(vi[6] + 3);
    xform(s, vf[1], 22);  // 0x0a7..0x0aa
    vf[9].u[3] = vf[8].u[3];
    mulbc(vf[9], vf[8], s.q, XYZ);
    mulbc(vf[13], vf[12], s.q, XYZ);
    clipw(s, vf[8]);  // 0x0ad
    vf[28] = vf[27];
    vf[27] = vf[26];
    vf[26] = vf[8];
    lq(s, vf[8], vi[6] + 2);
    lq(s, vf[12], vi[6]);
    divq(s, vf[0].u[3], vf[1].u[3]);
    vi[6] = i16(vi[6] + 3);
    mula(s, vf[9], vf[29]);  // 0x0b4
    maddbc(s, vf[9], vf[30], one);
    xform(s, vf[8], 22);  // 0x0b6..0x0b9
    vf[2].u[3] = vf[1].u[3];
    miniw(vf[9], vf[7].u[1]);
    mulbc(vf[2], vf[1], s.q, XYZ);
    vi[2] = 0;
    mulbc(vf[6], vf[5], s.q, XYZ);
    vi[3] = 0;
    maxw(vf[9], vf[7].u[0]);
    // the strip, a vertex pair per pass; 'at' the place resumed after the clipper (JR vi14)
    enum { AT_0BE, AT_0CC, AT_0DC } at = AT_0BE;
    for (;;) {
        bool clip = false;  // to the classification at 0x0e2 / 0x0ef
        if (at == AT_0BE) {
            clipw(s, vf[1]);  // 0x0be
            vf[28] = vf[27];
            vf[27] = vf[26];
            vf[26] = vf[1];
            ftoi(vf[9], 16.0f);
            lq(s, vf[1], vi[6] + 2);
            mula(s, vf[2], vf[29]);  // 0x0c2
            divq(s, vf[0].u[3], vf[8].u[3]);
            maddbc(s, vf[2], vf[30], one);
            lq(s, vf[5], vi[6]);
            mulabc(s, vf[25], one);
            vi[6] = i16(vi[6] + 3);
            vi[1] = fcand(s, 0x02fbef);  // 0x0c5
            vi[13] = i16(vi[13] - 1);
            maxw(vf[2], vf[7].u[0]);
            vi[3] = vi[1];
            maddabc(s, vf[22], op(vf[1], 0));
            sq(s, vf[13], vi[7]);
            maddabc(s, vf[23], op(vf[1], 1));
            sq(s, vf[9], vi[7] + 2);
            { const VUVector v = vf[1]; maddbc(s, vf[1], vf[24], op(v, 2)); }  // 0x0ca | IBNE vi1 -> 0x0e2
            clip = vi[1] != 0;
            miniw(vf[2], vf[7].u[1]);
            vf[9].u[3] = vf[8].u[3];
            if (clip) {
                // 0x0e2: all three outside one plane -> just disabled (ADC), else clipped
                vi[1] = fcor(s, 0xfdf7df);
                addbc(vf[2], vf[2], op(vf[4], 3), W);
                bool out = vi[1] != 0;
                vi[1] = fcor(s, 0xff7df7);
                if (!out) { out = vi[1] != 0; vi[1] = fcor(s, 0xffbefb); }
                if (!out) { out = vi[1] != 0; vi[1] = fcor(s, 0xffdf7d); }
                if (!out) { out = vi[1] != 0; vi[1] = fcor(s, 0xffefbe); }
                if (!out) out = vi[1] != 0;
                if (!out) vi[14] = 0xcc;
                at = AT_0CC;
                clip = !out;
            } else {
                at = AT_0CC;
            }
        }
        if (!clip && at == AT_0CC) {
            mulbc(vf[9], vf[8], s.q, XYZ);  // 0x0cc | IBEQ vi13, vi0 -> 0x0de
            const bool done = vi[13] == 0;
            mulbc(vf[13], vf[12], s.q, XYZ);
            vi[7] = i16(vi[7] + 3);
            if (done) break;
            clipw(s, vf[8]);  // 0x0ce
            vf[28] = vf[27];
            vf[27] = vf[26];
            vf[26] = vf[8];
            ftoi(vf[2], 16.0f);
            lq(s, vf[8], vi[6] + 2);
            mula(s, vf[9], vf[29]);  // 0x0d2
            divq(s, vf[0].u[3], vf[1].u[3]);
            maddbc(s, vf[9], vf[30], one);
            lq(s, vf[12], vi[6]);
            mulabc(s, vf[25], one);
            vi[6] = i16(vi[6] + 3);
            vi[1] = fcand(s, 0x02fbef);  // 0x0d5
            vi[13] = i16(vi[13] - 1);
            maxw(vf[9], vf[7].u[0]);
            vi[2] = vi[1];
            maddabc(s, vf[22], op(vf[8], 0));
            sq(s, vf[6], vi[7]);
            maddabc(s, vf[23], op(vf[8], 1));
            sq(s, vf[2], vi[7] + 2);
            { const VUVector v = vf[8]; maddbc(s, vf[8], vf[24], op(v, 2)); }  // 0x0da | IBNE vi1 -> 0x0ef
            clip = vi[1] != 0;
            miniw(vf[9], vf[7].u[1]);
            vf[2].u[3] = vf[1].u[3];
            if (clip) {
                // 0x0ef
                vi[1] = fcor(s, 0xfdf7df);
                addbc(vf[9], vf[9], op(vf[4], 3), W);
                bool out = vi[1] != 0;
                vi[1] = fcor(s, 0xff7df7);
                if (!out) { out = vi[1] != 0; vi[1] = fcor(s, 0xffbefb); }
                if (!out) { out = vi[1] != 0; vi[1] = fcor(s, 0xffdf7d); }
                if (!out) { out = vi[1] != 0; vi[1] = fcor(s, 0xffefbe); }
                if (!out) out = vi[1] != 0;
                if (!out) vi[14] = 0xdc;
                clip = !out;
            }
            at = AT_0DC;
        }
        if (!clip && at == AT_0DC) {
            mulbc(vf[2], vf[1], s.q, XYZ);  // 0x0dc | IBNE vi13, vi0 -> 0x0be
            const bool more = vi[13] != 0;
            mulbc(vf[6], vf[5], s.q, XYZ);
            vi[7] = i16(vi[7] + 3);
            if (!more) break;
            at = AT_0BE;
            continue;
        }
        if (!clip) continue;
        // 0x0fc: the clipper, unless no vertex is left or fewer than two are stored
        const auto resume = [&] { at = vi[14] == 0xcc ? AT_0CC : AT_0DC; };  // JR vi14
        if (!(vi[13] > 0)) { resume(); continue; }
        vi[1] = i16(vi[7] - vi[15]);  // 0x100
        vi[1] = i16(vi[1] - 3);
        if (!(vi[1] > 0)) { resume(); continue; }
        // 0x107: the triangle (vf28, vf27, vf26) saved and tested against the sides x 3
        put(vf[3], 3, one * opf(s.q));
        s.i = 3.0f;
        // (host) the test drops a triangle wholly past one side of a third of the clip matrix's guard band: past 4 / 3 of the 4:3
        // frame's half width (the guard band 0x166d40 is 4 times it). A wider window (16:9, 32:9) shows past that: in a widened view
        // the factor divided by the view's widening (vu1::g_side_widen, the replica's walk), the sides of the view the window shows
        // (Aridia's sand sea near the camera at the far left of a 32:9 view: its clipped cells' triangles there dropped). The
        // clipping that follows stays at the game's guard band. The game's own view: 3 x 1, as the program.
        const float kx = s.i / vu1::g_side_widen[0], ky = s.i / vu1::g_side_widen[1];
        vf[14].u[2] = vf[28].u[2];
        vf[14].u[3] = vf[28].u[3];
        mulbc(vf[14], vf[28], kx, X);
        mulbc(vf[14], vf[28], ky, Y);
        vf[15].u[2] = vf[27].u[2];
        vf[15].u[3] = vf[27].u[3];
        mulbc(vf[15], vf[27], kx, X);
        mulbc(vf[15], vf[27], ky, Y);
        vf[16].u[2] = vf[26].u[2];
        vf[16].u[3] = vf[26].u[3];
        mulbc(vf[16], vf[26], kx, X);
        mulbc(vf[16], vf[26], ky, Y);
        isw(s, vi[6], 0x3b3, 0);
        isw(s, vi[7], 0x3b3, 1);
        clipw(s, vf[14]);
        isw(s, vi[15], 0x3b3, 2);
        clipw(s, vf[15]);
        sq(s, vf[3], 0x3b3, W);
        clipw(s, vf[16]);
        vi[15] = 0x3b4;
        vi[1] = fcor(s, 0xff7df7);  // 0x113
        bool gone = vi[1] != 0;
        vi[1] = fcor(s, 0xffbefb);
        if (!gone) { gone = vi[1] != 0; vi[1] = fcor(s, 0xffdf7d); }
        if (!gone) { gone = vi[1] != 0; vi[1] = fcor(s, 0xffefbe); }
        if (!gone) gone = vi[1] != 0;
        if (!gone) {
            // 0x11c: the polygon (clip position, ST / q, colour) at 0x3b4
            vi[7] = i16(vi[7] - 3);
            sq(s, vf[28], vi[15]);
            lq(s, vf[10], vi[7]);
            divq(s, vf[0].u[3], vf[10].u[2]);
            mulbc(vf[10], vf[10], s.q, XYZ);
            sq(s, vf[10], vi[15] + 1);
            lq(s, vf[3], vi[7] + 1);
            itof0(vf[3]);
            sq(s, vf[3], vi[15] + 2);
            sq(s, vf[27], vi[15] + 3);
            lq(s, vf[10], vi[7] + 3);
            divq(s, vf[0].u[3], vf[10].u[2]);
            mulbc(vf[10], vf[10], s.q, XYZ);
            sq(s, vf[10], vi[15] + 4);
            lq(s, vf[3], vi[7] + 4);
            itof0(vf[3]);
            sq(s, vf[3], vi[15] + 5);
            sq(s, vf[26], vi[15] + 6);
            lq(s, vf[10], vi[7] + 6);
            sq(s, vf[10], vi[15] + 7);
            lq(s, vf[3], vi[7] + 7);
            itof0(vf[3]);
            sq(s, vf[3], vi[15] + 8);
            vi[7] = 3;
            vi[9] = 0;
            vi[8] = i16(vi[15] + 0x19);
            vi[5] = vi[8];
            struct Plane {
                int c;
                bool neg;
                int16_t ret;
                uint32_t both, prev, cur;
            };
            static const Plane planes[5] = {{2, true, 0x155, 0xfff7df, 0xfff7ff, 0xffffdf}, {0, true, 0x17d, 0xffff7d, 0xffff7f, 0xfffffd},
                                            {0, false, 0x1a6, 0xffffbe, 0xffffbf, 0xfffffe}, {1, true, 0x1ce, 0xfffdf7, 0xfffdff, 0xfffff7},
                                            {1, false, 0x1f7, 0xfffefb, 0xfffeff, 0xfffffb}};
            bool empty = false;
            for (const Plane& p : planes) {
                clip_plane(s, p.c, p.neg, p.ret, p.both, p.prev, p.cur);
                // the output becomes the input (0x15a..0x160 and the like)
                vi[10] = i16(vi[9] - 3);
                vi[8] = vi[15];
                vi[15] = vi[5];  // (IBLTZ's delay slot)
                if (vi[10] < 0) { empty = true; break; }
                vi[5] = vi[8];
                vi[7] = vi[9];
                vi[9] = 0;
            }
            if (!empty) {
                // 0x203: the fan's GIF packet at 0x3e6
                vi[8] = 0x3e6;
                vi[11] = vi[8];
                sqi(s, vf[31], vi[8]);
                kick(static_cast<uint16_t>(vi[11]));  // 0x206 XGKICK (the tag: the PRIM)
                vi[11] = vi[8];
                vf[3].u[1] = vf[31].u[1];
                vf[3].u[2] = vf[31].u[2];
                vf[3].u[3] = vf[31].u[3];
                vi[10] = static_cast<int16_t>(vf[31].u[0] & 0xffff);
                vi[10] = i16(vi[10] + vi[7]);
                vf[3].u[0] = static_cast<uint32_t>(static_cast<int32_t>(vi[10]));
                sqi(s, vf[3], vi[8]);
                do {
                    lqi(s, vf[3], vi[15]);  // 0x20d
                    lqi(s, vf[14], vi[15]);
                    lqi(s, vf[15], vi[15]);
                    divq(s, vf[0].u[3], vf[3].u[3]);
                    mulbc(vf[3], vf[3], s.q, XYZ);
                    mulbc(vf[14], vf[14], s.q, XYZ);
                    ftoi(vf[15], 1.0f);
                    mula(s, vf[3], vf[29]);
                    maddbc(s, vf[3], vf[30], one);
                    vi[7] = i16(vi[7] - 1);
                    miniw(vf[3], vf[7].u[1]);
                    maxw(vf[3], vf[7].u[0]);
                    ftoi(vf[3], 16.0f);
                    sqi(s, vf[14], vi[8]);
                    sqi(s, vf[15], vi[8]);
                    sqi(s, vf[3], vi[8]);  // (IBNE's delay slot)
                } while (vi[7] != 0);
                kick(static_cast<uint16_t>(vi[11]));  // 0x21d XGKICK
            }
        }
        // 0x21e: the clip flags and registers restored
        clipw(s, vf[28]);
        lq(s, vf[3], 0x3b3, W);
        clipw(s, vf[27]);
        divq(s, vf[3].u[3], vf[0].u[3]);
        clipw(s, vf[26]);
        vi[6] = ilw(s, 0x3b3, 0);
        vi[7] = ilw(s, 0x3b3, 1);
        vi[15] = ilw(s, 0x3b3, 2);
        resume();
    }
    kick(static_cast<uint16_t>(vi[15]));  // 0x0de XGKICK; 0x0df [E], 0x0e0 nop
#endif
}

// orig: (none) the port's registration with the VU1 backend: the program's 588 instructions at
// micro address 0 hash (fnv1a64) to 0x3dc739c28ad6ece5
void shadows_vu1_register() {
    vu1::register_program(0, 0x24c, 0x3dc739c28ad6ece5ull, &shadows_vu1, "shadows");
}

}  // namespace rac1
