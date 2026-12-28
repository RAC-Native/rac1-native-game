// The tfrag entries' static lighting (0x295350), written by hand from the routine: the same arithmetic, the same memory read and
// written in the same order, the VU0 registers as a local copy (vu0_local.h) written back at the end; as with the
// transliteration's ops (vu0_nf.h), only the op into vf0 (the point lights' range test) makes flags. The transliteration
// (world_tfrag_lighting_tr, world_lighting.cpp) stays the reference: RAC1_WORLD_LIGHTING_FAST (world_lighting_fast.cpp) picks one
// or checks one against the other.
//
// What the routine does. For each index of the list (halfwords, ended by 0xffff) the tfrag entry (0x40 bytes at *(0x160f4c)) has
// its vertices' colours made again: per vertex (8 bytes at its data + s16 entry[+0x30] + 0x10) a normal from two angle indices
// (+2: two bytes, each the index of a (cos, sin) pair of the table 0x166080, copied to SPR 0x3800 at the start), a base colour
// (+4: 1:5:5:5), and a light set (+6), lit by two directional lights:
//  - one light set for the whole entry when entry[+0x34] >= 0 (its 0x40 bytes at 0x17fec0 + 0x40 * set: colour 1 (w the back
//    factor), direction 1, colour 2, direction 2), two vertices a step;
//  - else a set per vertex: +6's low nibble names one of the 16 sets, or, when its high byte is not 0, two sets blended by its
//    weight (the second nibble the other set, the directions normalised again).
// Each light adds colour * max(n . dir, back * n . dir) to the base colour (the colours as the floats 65536 + byte / 128, so that a
// lane's low byte is the colour byte), clamped to 255 (vf22). The normals go to SPR 0x0000 (a quadword each), the colours (RGBA8)
// to the buffer at SPR 0x1000 / 0x2000 (ping-pong). Then the point lights named by the nibbles of entry[+0x36] (0x1802c0 + 0x20
// each: colour (w the floor factor), position and radius) brighten the colours in the buffer: the vertices' positions (halfwords
// at their data + the halfword at their index list, + the entry's offset) against the light's sphere. The buffer goes to the
// entry's colours (entry[+0x10] + s16 entry[+0x1e], entry[+0x29] quadwords) by fromSPR; entry[+0x35] (relight) is cleared.
// orig: (host)
#include <game/ovl/world_cull_hand.h>
#include <game/ovl/world_lighting.h>
#if defined(__WIIU__)
#include <game/ovl/world_lighting_pairs.h>
#endif
#if defined(__WIIU__)
#include <game/ovl/step_fast.h>
#endif

#include <game/ovl/ovl.h>
#if RAC1_PPCF
#include <cstdlib>
#endif

namespace rac1::world_hand {

namespace {

constexpr uint32_t SPR = 0x70000000u;
// the scratchpad's layout during the routine
constexpr uint32_t NORMALS = SPR + 0x0000;   // the entry's normals as made, a quadword a vertex (read back by the point lights)
constexpr uint32_t SPILL = SPR + 0x0800;     // the caller's s registers (8 doublewords; the routine's own copies are zero)
constexpr uint32_t COLOURS = SPR + 0x1000;   // the colour buffer: 0x1000 and 0x2000 in turn
constexpr uint32_t ANGLES = SPR + 0x3800;    // the (cos, sin) table: 256 pairs of floats

constexpr uint32_t MAGIC = 0x47800000u;      // 65536.0f: + n is the float whose low byte is n (the colours' form)

// the VU0 registers' roles
enum : int {
    N = 1,                      // a vertex's normal (the second vertex of a step: N2)
    COLOUR1 = 27, COLOUR2 = 28,  // the lights' colours (w set to -1)
    DIR1 = 24, DIR2 = 25,        // the lights' directions
    BACK = 31,                   // the lights' back factors (x light 1, y light 2)
    ONES = 21,                   // the sum's broadcast row (0x15fb40)
    TOP = 22,                    // x: the colour's top (255)
    BASE = 30,                   // the vertex's base colour (the second vertex's: BASE2)
    N2 = 6, BASE2 = 23,
    PL_COLOUR = 29, PL_SPHERE = 26,  // a point light (colour, w the floor factor; position, w the radius)
    OFFSET = 20, POS = 10,           // the entry's offset, a vertex's position (floats of the 1/4096 fixed point)
};

struct Lighting {
    vu0l::Vu u;
    Spr spr;

    // orig: (helper) a halfword / byte of EE RAM, sign-extended (LH / LB)
    static uint32_t s16(uint32_t a) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(ee_read<uint16_t>(a)))); }
    static uint32_t s8(uint32_t a) { return static_cast<uint32_t>(static_cast<int32_t>(static_cast<int8_t>(ee_read<uint8_t>(a)))); }

    // orig: (helper) a vertex's normal from its angle halfword `h`: two bytes, each the index of a (cos, sin) pair (PEXTLB /
    // PEXTLH / PSLLW into the table's addresses, two LDs, PCPYLD into the register), then n.xy *= n.z, n.z = n.w, n = -n (xyz)
    void normal(int d, uint32_t h) {
        const uint32_t a = ANGLES | (h & 0xffu) << 3, b = ANGLES | ((h >> 8) & 0xffu) << 3;
        u.set_words(d, spr.u32(a), spr.u32(a + 4), spr.u32(b), spr.u32(b + 4));
        u.mulbc(d, d, u.lane(d, 2), vu0l::XY);
        u.addbc(d, 0, u.lane(d, 3), vu0l::Z);
        u.sub(d, 0, d, vu0l::XYZ);
    }
    // orig: (helper) a 1:5:5:5 colour as the four colour floats (PEXT5 / PEXTLB / PEXTLH / PADDUW with MAGIC)
    void colour5(int d, uint32_t c) {
        u.set_words(d, MAGIC + ((c & 0x1fu) << 3), MAGIC + (((c >> 5) & 0x1fu) << 3), MAGIC + (((c >> 10) & 0x1fu) << 3),
                    MAGIC + ((c & 0x8000u) != 0 ? 0x80u : 0u));
    }
    // orig: (helper) an RGBA8 word as the four colour floats (PEXTLB / PEXTLH / PADDUW)
    void colour8(int d, uint32_t c) {
        u.set_words(d, MAGIC + (c & 0xffu), MAGIC + ((c >> 8) & 0xffu), MAGIC + ((c >> 16) & 0xffu), MAGIC + (c >> 24));
    }
    // orig: (helper) the colour floats back to RGBA8: each lane's low byte (QMFC2 / PPACH / PPACB)
    uint32_t pack(int r) const {
        return (u.word(r, 0) & 0xffu) | (u.word(r, 1) & 0xffu) << 8 | (u.word(r, 2) & 0xffu) << 16 | (u.word(r, 3) & 0xffu) << 24;
    }
    // orig: (helper) LQC2 from RAM
    void load(int r, uint32_t a) { ram_load_vf(u, r, a); }

    // orig: (helper) the back factors out of the colours' w (BACK.x / .y), the colours' w set to -1
    void take_back_factors() {
        u.addbc(BACK, 0, u.lane(COLOUR1, 3), vu0l::X);
        u.addbc(BACK, 0, u.lane(COLOUR2, 3), vu0l::Y);
        u.subbc(COLOUR1, 0, u.lane(0, 3), vu0l::W);
        u.subbc(COLOUR2, 0, u.lane(0, 3), vu0l::W);
    }

    // one light set for the entry (loaded by the caller): two vertices a step, `steps` steps
    void one_set(uint32_t& vtx, uint32_t& out, uint32_t& nrm, int32_t steps) {
        using namespace vu0l;
        take_back_factors();
        do {
            const uint32_t na = s16(vtx + 0x2), ca = s16(vtx + 0x4), nb = s16(vtx + 0xa), cb = s16(vtx + 0xc);
            vtx += 0x10;
            // (both normals' table words read before the first is stored, as the routine orders them)
            normal(N, na);
            normal(N2, nb);
            colour5(BASE, ca);
            colour5(BASE2, cb);
            spr.store_vf(u, N, nrm);
            spr.store_vf(u, N2, nrm + 0x10);
            // n . dir for both lights (vf2 / vf1, vf7 / vf6: the products, then x + y + z into vf5 / vf4, vf9 / vf8)
            u.mul(2, N, DIR2, XYZ);
            u.mul(1, N, DIR1, XYZ);
            u.mul(7, N2, DIR2, XYZ);
            u.mul(6, N2, DIR1, XYZ);
            u.addabc(2, u.lane(2, 1), X);
            u.maddbc(5, ONES, u.lane(2, 2), X);
            u.addabc(1, u.lane(1, 1), X);
            u.maddbc(4, ONES, u.lane(1, 2), X);
            u.addabc(7, u.lane(7, 1), X);
            u.maddbc(9, ONES, u.lane(7, 2), X);
            u.addabc(6, u.lane(6, 1), X);
            u.maddbc(8, ONES, u.lane(6, 2), X);
            // the back faces' share, the larger kept
            u.mulbc(1, 4, u.lane(BACK, 0), X);
            u.mulbc(2, 5, u.lane(BACK, 1), X);
            u.mulbc(6, 8, u.lane(BACK, 0), X);
            u.mulbc(7, 9, u.lane(BACK, 1), X);
            u.max_lane(4, 0, u.lane(4, 0), u.lane(1, 0));
            u.max_lane(5, 0, u.lane(5, 0), u.lane(2, 0));
            u.max_lane(8, 0, u.lane(8, 0), u.lane(6, 0));
            u.max_lane(9, 0, u.lane(9, 0), u.lane(7, 0));
            // base + colour 1 * i1 + colour 2 * i2, clamped to the top
            u.mulabc(BASE, u.lane(0, 3), XYZW);
            u.maddabc(COLOUR1, u.lane(4, 0), XYZW);
            u.maddbc(N, COLOUR2, u.lane(5, 0), XYZW);
            u.mulabc(BASE2, u.lane(0, 3), XYZW);
            u.maddabc(COLOUR1, u.lane(8, 0), XYZW);
            u.maddbc(N2, COLOUR2, u.lane(9, 0), XYZW);
            clamp_top(N);
            clamp_top(N2);
            nrm += 0x20;
            spr.set32(out, pack(N));
            spr.set32(out + 4, pack(N2));
            out += 8;
        } while (--steps != 0);
    }

    // orig: (helper) VMINIx.xyz with TOP
    void clamp_top(int r) {
        const float top = u.lane(TOP, 0);
        for (int i = 0; i < 3; ++i) u.mini_lane(r, i, u.lane(r, i), top);
    }

    // a light set per vertex (the 16 sets at `sets`): one, or two blended by the vertex's weight
    void set_per_vertex(uint32_t sets, uint32_t& vtx, uint32_t& out, uint32_t& nrm, int32_t count) {
        using namespace vu0l;
        do {
            const uint32_t w = s16(vtx + 0x6);
            const uint32_t first = ((w & 0xfu) << 6) + sets;
            if ((w & 0xff00u) == 0) {
                load(COLOUR1, first);
                load(DIR1, first + 0x10);
                load(COLOUR2, first + 0x20);
                load(DIR2, first + 0x30);
            } else {
                // the weight (QMTC2 of a word: x the weight << 4, y its sign; z / w what the register's high half held, which
                // nothing reads: vf1 is written whole below before z is read, w first), x as 1/4096 fixed point, w = 1 - x
                u.vf[1].v[0] = u2f((w >> 4) & 0xff0u);
                u.vf[1].v[1] = 0.0f;
                u.itof(1, 1, X, 1.0f / 4096.0f);
                u.subbc(1, 0, u.lane(1, 0), W);
                const uint32_t second = (((w >> 4) & 0xfu) << 6) + sets;
                load(2, first);
                load(3, first + 0x10);
                load(4, first + 0x20);
                load(5, first + 0x30);
                load(6, second);
                u.mulbc(2, 2, u.lane(1, 3), XYZW);
                load(7, second + 0x10);
                u.mulbc(3, 3, u.lane(1, 3), XYZ);
                load(8, second + 0x20);
                u.mulbc(4, 4, u.lane(1, 3), XYZW);
                load(9, second + 0x30);
                u.mulbc(5, 5, u.lane(1, 3), XYZ);
                u.mulbc(7, 7, u.lane(1, 0), XYZ);
                u.mulbc(9, 9, u.lane(1, 0), XYZ);
                u.mulbc(6, 6, u.lane(1, 0), XYZW);
                u.mulbc(8, 8, u.lane(1, 0), XYZW);
                u.add(DIR1, 3, 7, XYZW);
                u.add(DIR2, 5, 9, XYZW);
                u.add(COLOUR1, 2, 6, XYZW);
                u.add(COLOUR2, 4, 8, XYZW);
                // the blended directions normalised (|d|^2 = x + y + z of d * d, Q = 1 / sqrt)
                u.mul(1, DIR1, DIR1, XYZW);
                u.addabc(1, u.lane(1, 1), X);
                u.maddbc(1, ONES, u.lane(1, 2), X);
                u.rsqrt(u.lane(0, 3), u.lane(1, 0));
                u.mul(1, DIR2, DIR2, XYZW);
                u.addabc(1, u.lane(1, 1), X);
                u.maddbc(1, ONES, u.lane(1, 2), X);
                u.mulbc(DIR1, DIR1, u.q, XYZ);
                u.rsqrt(u.lane(0, 3), u.lane(1, 0));
                u.mulbc(DIR2, DIR2, u.q, XYZ);
            }
            take_back_factors();
            normal(N, s16(vtx + 0x2));
            spr.store_vf(u, N, nrm);
            colour5(BASE, s16(vtx + 0x4));
            u.mul(2, N, DIR2, XYZ);
            u.mul(1, N, DIR1, XYZ);
            u.addabc(1, u.lane(1, 1), X);
            u.maddbc(4, ONES, u.lane(1, 2), X);
            u.addabc(2, u.lane(2, 1), X);
            u.maddbc(5, ONES, u.lane(2, 2), X);
            u.mulbc(1, 4, u.lane(BACK, 0), X);
            u.mulbc(2, 5, u.lane(BACK, 1), X);
            u.max_lane(4, 0, u.lane(4, 0), u.lane(1, 0));
            u.max_lane(5, 0, u.lane(5, 0), u.lane(2, 0));
            u.mulabc(BASE, u.lane(0, 3), XYZW);
            u.maddabc(COLOUR1, u.lane(4, 0), XYZW);
            u.maddbc(N, COLOUR2, u.lane(5, 0), XYZW);
            clamp_top(N);
            spr.set32(out, pack(N));
            nrm += 0x10;
            out += 4;
            vtx += 8;
        } while (--count != 0);
    }

    // one point light (PL_SPHERE / PL_COLOUR loaded by the caller) over the entry's vertices: the colours in the buffer at `out`
    // brightened where the vertex is inside the light's sphere. `index` the vertices' index list, `data` the entry's data.
#if defined(__WIIU__)
    void point_light(uint32_t data, uint32_t index, uint32_t out, int32_t count, uint32_t nrm = NORMALS) {
#else
    void point_light(uint32_t data, uint32_t index, uint32_t out, int32_t count) {
#endif
        using namespace vu0l;
#if !defined(__WIIU__)
        uint32_t nrm = NORMALS;
#endif
        do {
            colour8(BASE, spr.u32(out));
            {
                const uint32_t v = data + ee_read<uint16_t>(index);
                const uint32_t x = s16(v), y = s16(v + 2), z = s16(v + 4);
                // (PEXTLW / PCPYLD: w the sign word of z)
                u.set_words(POS, x << 2, y << 2, z << 2, (static_cast<int32_t>(z) < 0 ? 0xffffffffu : 0u) << 2);
                u.itof(POS, POS, XYZ, 1.0f / 4096.0f);
            }
            u.add(POS, POS, OFFSET, XYZ);
            u.div(u.lane(0, 3), u.lane(PL_SPHERE, 3));
            u.sub(2, POS, PL_SPHERE, XYZ);          // the light to the vertex
            u.mul(4, 2, 2, XYZ);
            u.mul(4, PL_SPHERE, PL_SPHERE, W);      // radius^2
            u.addabc(4, u.lane(4, 1), X);
            u.maddbc(4, ONES, u.lane(4, 2), X);     // distance^2
            u.mulbc(11, 0, u.q, W);                 // 1 / radius
            u.subbc(0, 4, u.lane(4, 0), W);         // radius^2 - distance^2: its sign (the MAC flags' w sign bit)
            const uint32_t mac = u.mac;              // (CFC2 17)
            u.sqrt(u.lane(4, 0));
            if ((mac & 0x10u) == 0) {
                u.mulbc(11, 11, u.q, W);            // distance / radius
                u.mulbc(4, 0, u.q, W);
                u.subbc(11, 0, u.lane(11, 3), W);   // 1 - that: the falloff
                u.div(u.lane(0, 3), u.lane(4, 3));
                u.mulbc(11, 11, u.q, W);
                u.mulbc(2, 2, u.lane(11, 3), XYZ);
                spr.load_vf(u, 1, nrm);             // the vertex's normal, as made above
                u.mul(1, 1, 2, XYZ);
                u.addabc(1, u.lane(1, 1), X);
                u.maddbc(4, ONES, u.lane(1, 2), X);
                u.mulbc(1, 4, u.lane(PL_COLOUR, 3), X);
                u.max_lane(4, 0, u.lane(4, 0), u.lane(1, 0));
                u.mulabc(BASE, u.lane(0, 3), XYZW);
                u.maddbc(1, PL_COLOUR, u.lane(4, 0), XYZW);
                clamp_top(1);
                spr.set32(out, pack(1));
            }
            nrm += 0x10;
            out += 4;
            index += 8;
        } while (--count != 0);
    }

#if defined(__WIIU__)
    // orig: (helper) a light set for the entry, a point light and the entry's offset, into their registers
    void load_set(uint32_t s) {
        load(COLOUR1, s);
        load(COLOUR2, s + 0x20);
        load(DIR1, s + 0x10);
        load(DIR2, s + 0x30);
    }
    void load_light(uint32_t l, uint32_t offs) {
        load(PL_SPHERE, l + 0x10);
        load(PL_COLOUR, l);
        const Qw o = ram_q(offs);
        u.set_words(OFFSET, static_cast<uint32_t>(o.lo) << 2, static_cast<uint32_t>(o.lo >> 32) << 2, static_cast<uint32_t>(o.hi) << 2,
                    static_cast<uint32_t>(o.hi >> 32) << 2);
        u.itof(OFFSET, OFFSET, vu0l::XYZ, 1.0f / 4096.0f);
    }
#endif
#if RAC1_PPCF
    // ---- the same by paired singles (world_lighting_pairs.h) ----
    // The vertices of an entry through those loops where their inputs allow it (else by the routines above, the whole entry or the whole
    // light): the same words in the same places. The registers are left alone meanwhile; what the routine leaves in them is made at the
    // end by running the last step of each kind again, in order (each kind writes the same lanes at every step): settle().
    // RAC1_WORLD_LIGHTING_PAIRS=0: off (A/B)
    static constexpr int32_t kMost = 128;  // (an entry's vertices: their normals end where the spill starts)
    enum Kind { kOneSet, kOwnSet, kBlended, kOutside, kInside, kKinds };
    struct Step {
        uint32_t seq = 0;  // (its place in the order; 0: none)
        uint32_t vtx = 0, set = 0;                               // (its vertices; kOneSet: the set's address)
        uint32_t data = 0, light = 0, offs = 0, colour = 0;      // (a point light's: colour the word it found in the buffer)
        Qw normal{};
    };
    Step last_[kKinds];
    uint32_t seq_ = 0;
    int32_t lit_ = 0;      // (the entry's vertices made by the loops: base_ and any_ are theirs)
    uint32_t any_ = 0;     // (their first words ORed)
    uint32_t base_[kMost];
    float from_[kMost][4];
    pairs::Lights one_[16], two_[32];
    uint32_t one_key_[16], two_key_[32];  // (what each holds; ~0: nothing)

    bool pairs_ready() {
        static const bool on = std::getenv("RAC1_WORLD_LIGHTING_PAIRS") == nullptr || std::atoi(std::getenv("RAC1_WORLD_LIGHTING_PAIRS")) != 0;
        if (!on || !ppcf::on() || u.word(ONES, 0) != 0x3f800000u) return false;
        const uint32_t* const t = reinterpret_cast<const uint32_t*>(spr.base + Spr::off(ANGLES));
        uint32_t bad = 0;
        for (int i = 0; i < 512; ++i) {
            const uint32_t m = t[i] & 0x7fffffffu;
            bad |= (m + 0x00800000u) | (m == 0 ? 0u : m - 0x00800000u);  // (exponent 255, a denormal: the sign bit)
        }
        for (uint32_t& k : one_key_) k = ~0u;
        for (uint32_t& k : two_key_) k = ~0u;
        return (bad & 0x80000000u) == 0;
    }
    // orig: (host) the set at `s` as the loops take it (nullptr: an exponent of 255 in it)
    const pairs::Lights* set_at(uint32_t s) {
        const uint32_t i = (s >> 6) & 15u;
        if (one_key_[i] != s) {
            uint32_t w[16];
            for (uint32_t q = 0; q < 4; ++q) {
                const Qw v = ram_q(s + 0x10 * q);
                w[4 * q] = static_cast<uint32_t>(v.lo), w[4 * q + 1] = static_cast<uint32_t>(v.lo >> 32);
                w[4 * q + 2] = static_cast<uint32_t>(v.hi), w[4 * q + 3] = static_cast<uint32_t>(v.hi >> 32);
            }
            one_key_[i] = ~0u;
            if (!pairs::make(one_[i], w)) return nullptr;
            one_key_[i] = s;
        }
        return &one_[i];
    }
    // orig: (host) a vertex's own set, by its halfword +6: one of the 16, or two blended by its high byte
    const pairs::Lights* set_of(uint32_t sets, uint32_t w) {
        const uint32_t first = ((w & 0xfu) << 6) + sets;
        if ((w & 0xff00u) == 0) return set_at(first);
        const uint32_t i = (w ^ w >> 5 ^ w >> 10) & 31u;
        if (two_key_[i] != w) {
            const pairs::Lights* const a = set_at(first);
            if (a == nullptr) return nullptr;
            const pairs::Lights a_copy = *a;  // (both may want one place)
            const pairs::Lights* const b = set_at((((w >> 4) & 0xfu) << 6) + sets);
            two_key_[i] = ~0u;
            if (b == nullptr || !pairs::blend(two_[i], a_copy, *b, static_cast<float>((w >> 8) & 0xffu) * (1.0f / 256.0f))) return nullptr;
            two_key_[i] = w;
        }
        return &two_[i];
    }
    // orig: (host) the entry's vertices lit by its set (`set` >= 0) or each by its own; false: not here
    bool light_pairs(int32_t set, uint32_t sets, uint32_t vtx, uint32_t buffer, int32_t count) {
        if (count <= 0 || count > kMost || (vtx & 3u) != 0) return false;
        const uint32_t n = static_cast<uint32_t>(count);
        if (!ee_is_valid_addr(vtx, 8 * n)) return false;
        const uint32_t* const v = static_cast<const uint32_t*>(ee_ram_ptr_read(vtx));
        float* const nrm = reinterpret_cast<float*>(spr.base + Spr::off(NORMALS));
        uint32_t* const out = reinterpret_cast<uint32_t*>(spr.base + Spr::off(buffer));
        any_ = pairs::vertices(v, n, reinterpret_cast<const float*>(spr.base + Spr::off(ANGLES)), nrm, base_);
        lit_ = count;
        if (set >= 0) {
            const uint32_t s = sets + (static_cast<uint32_t>(set) << 6);
            const pairs::Lights* const k = set_at(s);
            if (k == nullptr || !pairs::light(nrm, base_, n, *k, out)) return false;
            Step& t = last_[kOneSet];
            t.seq = ++seq_, t.vtx = vtx + 8 * (n - 2), t.set = s;
            return true;
        }
        uint32_t own = ~0u, blended = ~0u;  // (the last vertex of each kind)
        for (uint32_t i = 0; i < n;) {
            const uint32_t w = v[2 * i + 1] >> 16;
            uint32_t j = i + 1;
            while (j < n && v[2 * j + 1] >> 16 == w) ++j;
            const pairs::Lights* const k = set_of(sets, w);
            if (k == nullptr || !pairs::light(nrm + 4 * i, base_ + i, j - i, *k, out + i)) return false;
            ((w & 0xff00u) == 0 ? own : blended) = j - 1;
            i = j;
        }
        // (the earlier of the two first: `own + 1` and `blended + 1` are 0 for none)
        const bool own_first = own + 1 < blended + 1;
        for (int k = 0; k < 2; ++k) {
            const bool o = (k == 0) == own_first;
            const uint32_t at = o ? own : blended;
            if (at == ~0u) continue;
            Step& t = last_[o ? kOwnSet : kBlended];
            t.seq = ++seq_, t.vtx = vtx + 8 * at;
        }
        return true;
    }
    // orig: (host) a point light over the entry's vertices; false: not here
    bool point_pairs(uint32_t l, uint32_t data, uint32_t offs, uint32_t buffer, int32_t count) {
#if defined(__WIIU__)
        // (the positions are three halfwords each, one after the other: RAC1_WIIU_STEP_FAST takes them at any even offset, where the test
        // before let none of a level's entries through)
        const bool packed = stepfast::mode() != 0 && ((any_ | data) & 3u) != 0;
        if (count <= 0 || count > lit_ || ((any_ | data) & (packed ? 1u : 3u)) != 0 || (data & 3u) != 0 || !ee_is_valid_addr(data, 0x10008u)) return false;
#else
        if (count <= 0 || count > lit_ || ((any_ | data) & 3u) != 0 || !ee_is_valid_addr(data, 0x10008u)) return false;
#endif
        const uint32_t n = static_cast<uint32_t>(count), vtx = offs + 0x10;
        const Qw ps = ram_q(l + 0x10), pc = ram_q(l), po = ram_q(offs);
        const auto word = [](const Qw& q, int i) { return static_cast<uint32_t>((i < 2 ? q.lo : q.hi) >> (32 * (i & 1))); };
        uint32_t bad = 0;
        const float centre[3] = {pairs::plain(word(ps, 0), bad), pairs::plain(word(ps, 1), bad), pairs::plain(word(ps, 2), bad)};
        const float radius = pairs::plain(word(ps, 3), bad);
        const float colour[4] = {pairs::plain(word(pc, 0), bad), pairs::plain(word(pc, 1), bad), pairs::plain(word(pc, 2), bad), pairs::plain(word(pc, 3), bad)};
#if defined(__WIIU__)
        // (a light of no radius, one that is off, has no vertex in its sphere: `scale` is not used)
        if ((bad & 0x80000000u) != 0 || (radius == 0.0f && stepfast::mode() == 0)) return false;
#else
        if ((bad & 0x80000000u) != 0 || radius == 0.0f) return false;
#endif
        const auto fixed = [](uint32_t w) { return static_cast<float>(static_cast<int32_t>(w << 2)) * (1.0f / 4096.0f); };
        const float offset[3] = {fixed(word(po, 0)), fixed(word(po, 1)), fixed(word(po, 2))};
        const uint32_t* const v = static_cast<const uint32_t*>(ee_ram_ptr_read(vtx));
#if defined(__WIIU__)
        // the whole entry out of the light's sphere, its vertices not read: a position is within 32 of the entry's offset on each axis (a
        // halfword of 1/1024), and what the additions chop off is far under the last term
        const auto apart = [&](int i) {
            const float o = __builtin_fabsf(offset[i]), c = __builtin_fabsf(centre[i]), r = __builtin_fabsf(radius);
            return __builtin_fabsf(offset[i] - centre[i]) > (r + 33.0f) + ((o + c) + r) * 0x1p-18f;
        };
        if (stepfast::mode() != 0 && (apart(0) || apart(1) || apart(2))) {
            Step& t = last_[kOutside];
            const uint32_t at = n - 1;
            t.seq = ++seq_, t.vtx = vtx + 8 * at, t.data = data, t.light = l, t.offs = offs;
            t.colour = reinterpret_cast<const uint32_t*>(spr.base + Spr::off(buffer))[at], t.normal = spr.q(NORMALS + 0x10 * at);
            return true;
        }
        if (packed) pairs::distances_packed(v, n, static_cast<const uint32_t*>(ee_ram_ptr_read(data)), offset, centre, from_[0]);
        else
#endif
        pairs::distances(v, n, static_cast<const uint32_t*>(ee_ram_ptr_read(data)), offset, centre, from_[0]);
        const float near = radius * radius, scale = vu0m::div(1.0f, radius);
        const float* const nrm = reinterpret_cast<const float*>(spr.base + Spr::off(NORMALS));
        uint32_t* const out = reinterpret_cast<uint32_t*>(spr.base + Spr::off(buffer));
        const float top = u2f(MAGIC | 0xffu);
        uint32_t outside = ~0u, inside = ~0u, before = 0;  // (the last vertex of each kind; the colour the last one inside had)
        const auto note = [&] {
            const bool out_first = outside + 1 < inside + 1;
            for (int k = 0; k < 2; ++k) {
                const bool o = (k == 0) == out_first;
                const uint32_t at = o ? outside : inside;
                if (at == ~0u) continue;
                Step& t = last_[o ? kOutside : kInside];
                t.seq = ++seq_, t.vtx = vtx + 8 * at, t.data = data, t.light = l, t.offs = offs, t.colour = o ? out[at] : before;
                t.normal = spr.q(NORMALS + 0x10 * at);
            }
            outside = inside = ~0u;
        };
        for (uint32_t i = 0; i < n; ++i) {
            const float* const d = from_[i];
            const float room = near - d[3];
            if (room < 0.0f) {
                outside = i;
                continue;
            }
            float r[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            bool plain = room > 0.0f;
            if (plain) {
                const float dist = ppcf::sqrt_abs(d[3]);
                const float fall = (1.0f - scale * dist) * vu0m::div(1.0f, dist);  // (the falloff over the distance)
                const float* const m = nrm + 4 * i;
                const float s = (m[0] * (d[1] * fall) + m[1] * (d[0] * fall)) + m[2] * (d[2] * fall);
                const float b = s * colour[3];
                const float k = ppcf::sel(s - b, s, b);
                for (int c = 0; c < 4; ++c) r[c] = u2f(MAGIC + ((out[i] >> (8 * c)) & 0xffu)) + colour[c] * k;
                plain = !ppcf::special4(r[0], r[1], r[2], r[3]);
            }
            if (!plain) {  // (on the sphere itself: the flags of a difference of zero; a sum past the range)
                note();
                settle(OV(0x0017fec0u));
                load_light(l, offs);
                point_light(data, vtx + 8 * i, buffer + 4 * i, 1, NORMALS + 0x10 * i);
                continue;
            }
            inside = i, before = out[i];
            for (int c = 0; c < 3; ++c) r[c] = ppcf::sel(top - r[c], r[c], top);
            out[i] = (f2u(r[0]) & 0xffu) | (f2u(r[1]) & 0xffu) << 8 | (f2u(r[2]) & 0xffu) << 16 | (f2u(r[3]) & 0xffu) << 24;
        }
        note();
        return true;
    }
    // orig: (host) the registers as the steps the loops made would have left them: the last of each kind again, by the routines above, in the
    // scratchpad's first places (put back after)
    void settle(uint32_t sets) {
        if (seq_ == 0) return;
        uint32_t normals[8], colours[2];
        std::memcpy(normals, spr.base + Spr::off(NORMALS), sizeof(normals));
        std::memcpy(colours, spr.base + Spr::off(COLOURS), sizeof(colours));
        for (;;) {
            int k = -1;
            for (int i = 0; i < kKinds; ++i)
                if (last_[i].seq != 0 && (k < 0 || last_[i].seq < last_[k].seq)) k = i;
            if (k < 0) break;
            const Step t = last_[k];
            last_[k].seq = 0;
            uint32_t vtx = t.vtx, out = COLOURS, nrm = NORMALS;
            if (k == kOneSet) {
                load_set(t.set);
                one_set(vtx, out, nrm, 1);
            } else if (k == kOwnSet || k == kBlended) {
                set_per_vertex(sets, vtx, out, nrm, 1);
            } else {
                load_light(t.light, t.offs);
                spr.setq(NORMALS, t.normal);
                spr.set32(COLOURS, t.colour);
                point_light(t.data, t.vtx, COLOURS, 1);
            }
        }
        std::memcpy(spr.base + Spr::off(NORMALS), normals, sizeof(normals));
        std::memcpy(spr.base + Spr::off(COLOURS), colours, sizeof(colours));
        seq_ = 0;
    }
#endif
    void run(uint32_t list) {
        using namespace vu0l;
        for (uint32_t k = 0; k < 8; ++k) spr.set64(SPILL + 8 * k, 0);
        const uint32_t table = lwu(OV(0x00160f4cu));
        const uint32_t sets = OV(0x0017fec0u), lights = OV(0x001802c0u);
        load(ONES, OV(0x0015fb40u));
        u.set_words(TOP, MAGIC | 0xffu, 0, 0, 0);
        dma_to_spr(ANGLES & 0x3fffu, OV(0x00166080u), 0x80);
#if RAC1_PPCF
        const bool pairs_on = pairs_ready();
        const pairs::Quantized quantized;
#endif
        uint32_t buffer = COLOURS;
        for (uint32_t at = list;; at += 2) {
            const uint32_t idx = ee_read<uint16_t>(at);
            if (idx == 0xffffu) break;
            const uint32_t e = table + (idx << 6);
            const uint32_t data = lwu(e + 0x10);
            uint32_t vtx = data + s16(e + 0x30) + 0x10;
            uint32_t out = buffer, nrm = NORMALS;
            const uint32_t set = s8(e + 0x34);
#if RAC1_PPCF
            const int32_t vertices = static_cast<int32_t>(static_cast<int32_t>(set) >= 0 ? s8(e + 0x29) << 2 : s8(e + 0x3c));
            if (pairs_on && light_pairs(static_cast<int32_t>(set), sets, vtx, buffer, vertices)) goto lit;
            lit_ = 0;
            settle(sets);
#endif
            if (static_cast<int32_t>(set) >= 0) {
#if !defined(__WIIU__)
                const uint32_t s = sets + (set << 6);
#endif
                const int32_t steps = static_cast<int32_t>(s8(e + 0x29) << 1);
#if defined(__WIIU__)
                load_set(sets + (set << 6));
#else
                load(COLOUR1, s);
                load(COLOUR2, s + 0x20);
                load(DIR1, s + 0x10);
                load(DIR2, s + 0x30);
#endif
                one_set(vtx, out, nrm, steps);
            } else {
                set_per_vertex(sets, vtx, out, nrm, static_cast<int32_t>(s8(e + 0x3c)));
            }
#if RAC1_PPCF
        lit:
#endif
            // the point lights: the nibbles of entry[+0x36] (0xf ends)
            if (s8(e + 0x35) != 0) ee_write<uint8_t>(e + 0x35, 0);
            int32_t named = static_cast<int32_t>(ee_read<uint16_t>(e + 0x36) | 0xf0000u);
            for (;;) {
                const uint32_t n = static_cast<uint32_t>(named) & 0xfu;
                named >>= 4;
                if (n == 0xfu) break;
                const uint32_t l = (n << 5) + lights;
#if !defined(__WIIU__)
                load(PL_SPHERE, l + 0x10);
                load(PL_COLOUR, l);
#endif
                const uint32_t offs = data + s16(e + 0x30);
#if RAC1_PPCF
                if (point_pairs(l, data, offs, buffer, static_cast<int32_t>(s8(e + 0x3c)))) continue;
                settle(sets);
#endif
#if defined(__WIIU__)
                load_light(l, offs);
#else
                {
                    const Qw o = ram_q(offs);
                    u.set_words(OFFSET, static_cast<uint32_t>(o.lo) << 2, static_cast<uint32_t>(o.lo >> 32) << 2, static_cast<uint32_t>(o.hi) << 2,
                                static_cast<uint32_t>(o.hi >> 32) << 2);
                    u.itof(OFFSET, OFFSET, XYZ, 1.0f / 4096.0f);
                }
#endif
                point_light(data, offs + 0x10, buffer, static_cast<int32_t>(s8(e + 0x3c)));
            }
            // the colours to the entry (fromSPR), the other buffer next
            dma_from_spr(lwu(e + 0x10) + s16(e + 0x1e), buffer & 0xffffu, s8(e + 0x29));
            buffer = SPR | ((0x2000u - (buffer & 0xffffu)) + 0x1000u);
        }
#if RAC1_PPCF
        settle(sets);
#endif
    }
};

}  // namespace

// orig: 0x00295350 -- see world_lighting.cpp's world_tfrag_lighting_tr
bool tfrag_lighting(uint32_t list) {
#if defined(RAC1_VU0_EXACT)
    (void)list;
    return false;  // (every op of the transliteration makes its flags in this build: it runs)
#else
    if (!vu0l::usable()) return false;
    Lighting l;
    l.u.load();
    l.run(list);
    l.u.store();
    return true;
#endif
}

}  // namespace rac1::world_hand
