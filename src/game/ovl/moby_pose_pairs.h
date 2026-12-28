// A moby's pose by paired singles (moby_joints.cpp, RAC1_WIIU_FAST_POSE=3, the Wii U's default): the routine 0x250fe0 whole, on the
// record's own data in RAM - no copy to the scratchpad, no VU0 register - with the joints' records and the matrices it leaves on
// the scratchpad as the original's (+0x40 a joint). The other forms work the same numbers out with other roundings: the same matrices to a few
// parts in a million (RAC1_WIIU_FAST_POSE_CHECK compares). Nothing of the simulation reads them: the drawing and its shadows do.
// orig: (host)
#ifndef RAC1_GAME_OVL_MOBY_POSE_PAIRS_H
#define RAC1_GAME_OVL_MOBY_POSE_PAIRS_H

#if defined(__WIIU__)
#include <cstdint>
#include <cstring>

namespace rac1::pose_pairs {

constexpr uint32_t kMax = 112;  // (the joints the scratchpad has room for)

// orig: (host) the pose's two quantized forms while it lives: GQR2 halfwords of 2^-15 (a rotation's), GQR5 halfwords as they are (a
// translation's)
class Quantized {
public:
    Quantized() {
        __asm__ volatile("mfspr %0,898\n\tmfspr %1,901\n\tmtspr 898,%2\n\tmtspr 901,%3" : "=&r"(g2_), "=&r"(g5_) : "r"(0x0f070f07u), "r"(0x00070007u));
    }
    ~Quantized() { __asm__ volatile("mtspr 898,%0\n\tmtspr 901,%1" : : "r"(g2_), "r"(g5_)); }
    Quantized(const Quantized&) = delete;
    Quantized& operator=(const Quantized&) = delete;

private:
    uint32_t g2_, g5_;
};

// a joint's record: its rotation (x y z w), its scale (x y z, the last word 0: none), its translation and its parent's record's address
struct Joint {
    float q[4], s[4], t[3];
    uint32_t parent;
    float pad[4];
};
static_assert(sizeof(Joint) == 64);
struct alignas(32) Mat {
    float r[4][4];
};

alignas(32) inline constexpr float kOne[8] = {1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 0.0f, 0.0f, 0.0f};
alignas(32) inline constexpr Mat kIdentity = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};

// orig: (host) `n` joints from one key at `key` (four halfwords each) and the rest's translations: no scale of their own
inline void one_key(const void* key, const void* rest, uint32_t n, Joint* j) {
    const uint8_t* k = static_cast<const uint8_t*>(key) - 8;
    const uint8_t* r = static_cast<const uint8_t*>(rest) - 16;
    uint8_t* o = reinterpret_cast<uint8_t*>(j) - 64;
    __asm__ volatile(
        "mtctr %[n]\n\t"
        "psq_l 5,0(%[c]),0,0\n\t"   // 1 1
        "psq_l 6,16(%[c]),0,0\n"    // 1 0
        "0:\n\t"
        "psq_lu 0,8(%[k]),0,2\n\t"  // y x
        "psq_l 2,4(%[k]),0,2\n\t"   // w z
        "lfdu 3,16(%[r])\n\t"
        "ps_merge10 0,0,0\n\t"
        "lfd 4,8(%[r])\n\t"
        "ps_merge10 2,2,2\n\t"
        "psq_stu 0,64(%[o]),0,0\n\t"
        "psq_st 2,8(%[o]),0,0\n\t"
        "psq_st 5,16(%[o]),0,0\n\t"
        "psq_st 6,24(%[o]),0,0\n\t"
        "stfd 3,32(%[o])\n\t"
        "stfd 4,40(%[o])\n\t"
        "bdnz 0b"
        : [k] "+b"(k), [r] "+b"(r), [o] "+b"(o)
        : [n] "r"(n), [c] "b"(kOne)
        : "ctr", "fr0", "fr2", "fr3", "fr4", "fr5", "fr6", "memory");
}

// orig: (host) `n` joints between two keys, `t` of the way from the first: the rotations lerped along the shorter arc and made unit
// ones, two joints at a time (an odd count's pair whole, as the original's)
inline void two_keys(const void* key_a, const void* key_b, const void* rest, uint32_t n, float t, Joint* j) {
    const uint8_t* a = static_cast<const uint8_t*>(key_a) - 16;
    const uint8_t* b = static_cast<const uint8_t*>(key_b) - 16;
    const uint8_t* r = static_cast<const uint8_t*>(rest) - 32;
    uint8_t* o = reinterpret_cast<uint8_t*>(j) - 128;
    const float u = 1.0f - t;
    alignas(8) const float k[14] = {u, u, t, t, -t, -t, 0.5f, 0.5f, 1.5f, 1.5f, 1e-20f, 1e-20f, 0.0f, 0.0f};
    __asm__ volatile(
        "mtctr %[n]\n\t"
        "psq_l 5,0(%[c]),0,0\n\t"    // 1 1
        "psq_l 6,16(%[c]),0,0\n\t"   // 1 0
        "psq_l 16,0(%[k]),0,0\n\t"   // 1 - t
        "psq_l 17,8(%[k]),0,0\n\t"   // t
        "psq_l 18,16(%[k]),0,0\n\t"  // -t
        "psq_l 19,24(%[k]),0,0\n\t"  // 1/2
        "psq_l 20,32(%[k]),0,0\n\t"  // 3/2
        "psq_l 21,40(%[k]),0,0\n"    // (a rotation of no length stays none)
        "0:\n\t"
        "psq_lu 0,16(%[a]),0,2\n\t"  // the first joint's: y x
        "psq_l 1,4(%[a]),0,2\n\t"    // w z
        "psq_lu 7,16(%[b]),0,2\n\t"
        "psq_l 8,4(%[b]),0,2\n\t"
        "psq_l 2,8(%[a]),0,2\n\t"    // the second's
        "ps_mul 11,0,7\n\t"
        "psq_l 9,8(%[b]),0,2\n\t"
        "psq_l 3,12(%[a]),0,2\n\t"
        "ps_madd 11,1,8,11\n\t"
        "psq_l 10,12(%[b]),0,2\n\t"
        "ps_mul 12,2,9\n\t"
        "lfdu 22,32(%[r])\n\t"
        "ps_mul 0,0,16\n\t"
        "lfd 23,8(%[r])\n\t"
        "ps_madd 12,3,10,12\n\t"
        "lfd 24,16(%[r])\n\t"
        "ps_mul 1,1,16\n\t"
        "lfd 25,24(%[r])\n\t"
        "ps_mul 2,2,16\n\t"
        "stfd 22,160(%[o])\n\t"
        "ps_merge00 13,11,12\n\t"
        "stfd 23,168(%[o])\n\t"
        "ps_merge11 14,11,12\n\t"
        "stfd 24,224(%[o])\n\t"
        "ps_mul 3,3,16\n\t"
        "stfd 25,232(%[o])\n\t"
        "ps_add 13,13,14\n\t"        // the two arcs' cosines
        "psq_st 5,144(%[o]),0,0\n\t"
        "ps_sel 15,13,17,18\n\t"
        "psq_st 6,152(%[o]),0,0\n\t"
        "ps_madds0 0,7,15,0\n\t"
        "psq_st 5,208(%[o]),0,0\n\t"
        "ps_madds0 1,8,15,1\n\t"
        "psq_st 6,216(%[o]),0,0\n\t"
        "ps_madds1 2,9,15,2\n\t"
        "ps_madds1 3,10,15,3\n\t"
        "ps_mul 11,0,0\n\t"
        "ps_mul 12,2,2\n\t"
        "ps_madd 11,1,1,11\n\t"
        "ps_madd 12,3,3,12\n\t"
        "ps_merge10 0,0,0\n\t"
        "ps_merge10 1,1,1\n\t"
        "ps_merge00 13,11,12\n\t"
        "ps_merge11 14,11,12\n\t"
        "ps_merge10 2,2,2\n\t"
        "ps_add 13,13,14\n\t"
        "ps_merge10 3,3,3\n\t"
        "ps_add 13,13,21\n\t"        // the two lengths squared
        "ps_rsqrte 14,13\n\t"
        "ps_mul 13,13,19\n\t"
        "ps_mul 11,14,14\n\t"
        "ps_nmsub 11,13,11,20\n\t"
        "ps_mul 14,14,11\n\t"
        "ps_mul 11,14,14\n\t"
        "ps_nmsub 11,13,11,20\n\t"
        "ps_mul 14,14,11\n\t"
        "ps_muls0 0,0,14\n\t"
        "ps_muls0 1,1,14\n\t"
        "ps_muls1 2,2,14\n\t"
        "ps_muls1 3,3,14\n\t"
        "psq_stu 0,128(%[o]),0,0\n\t"
        "psq_st 1,8(%[o]),0,0\n\t"
        "psq_st 2,64(%[o]),0,0\n\t"
        "psq_st 3,72(%[o]),0,0\n\t"
        "bdnz 0b"
        : [a] "+b"(a), [b] "+b"(b), [r] "+b"(r), [o] "+b"(o)
        : [n] "r"((n + 1) >> 1), [c] "b"(kOne), [k] "b"(k), "m"(k)
        : "ctr", "fr0", "fr1", "fr2", "fr3", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "fr14", "fr15", "fr16", "fr17", "fr18", "fr19",
          "fr20", "fr21", "fr22", "fr23", "fr24", "fr25", "memory");
}

// orig: (host) two_keys for two keys one after the other in their animation (the record's flag 0x400: most of a level's), whose rotations are lerped
// and no more: no arc to choose, no length to make 1
inline void two_keys_near(const void* key_a, const void* key_b, const void* rest, uint32_t n, float t, Joint* j) {
    const uint8_t* a = static_cast<const uint8_t*>(key_a) - 16;
    const uint8_t* b = static_cast<const uint8_t*>(key_b) - 16;
    const uint8_t* r = static_cast<const uint8_t*>(rest) - 32;
    uint8_t* o = reinterpret_cast<uint8_t*>(j) - 128;
    const float u = 1.0f - t;
    alignas(8) const float k[4] = {u, u, t, t};
    __asm__ volatile(
        "mtctr %[n]\n\t"
        "psq_l 5,0(%[c]),0,0\n\t"    // 1 1
        "psq_l 6,16(%[c]),0,0\n\t"   // 1 0
        "psq_l 12,0(%[k]),0,0\n\t"   // 1 - t
        "psq_l 13,8(%[k]),0,0\n"     // t
        "0:\n\t"
        "psq_lu 0,16(%[a]),0,2\n\t"  // the first joint's: y x
        "psq_l 1,4(%[a]),0,2\n\t"    // w z
        "psq_l 2,8(%[a]),0,2\n\t"    // the second's
        "ps_mul 0,0,12\n\t"
        "psq_l 3,12(%[a]),0,2\n\t"
        "ps_mul 1,1,12\n\t"
        "psq_lu 7,16(%[b]),0,2\n\t"
        "ps_mul 2,2,12\n\t"
        "psq_l 8,4(%[b]),0,2\n\t"
        "ps_mul 3,3,12\n\t"
        "psq_l 9,8(%[b]),0,2\n\t"
        "ps_madd 0,7,13,0\n\t"
        "psq_l 10,12(%[b]),0,2\n\t"
        "ps_madd 1,8,13,1\n\t"
        "lfdu 7,32(%[r])\n\t"
        "ps_madd 2,9,13,2\n\t"
        "lfd 8,8(%[r])\n\t"
        "ps_madd 3,10,13,3\n\t"
        "lfd 9,16(%[r])\n\t"
        "ps_merge10 0,0,0\n\t"
        "lfd 10,24(%[r])\n\t"
        "ps_merge10 1,1,1\n\t"
        "psq_stu 0,128(%[o]),0,0\n\t"
        "ps_merge10 2,2,2\n\t"
        "psq_st 1,8(%[o]),0,0\n\t"
        "ps_merge10 3,3,3\n\t"
        "psq_st 5,16(%[o]),0,0\n\t"
        "psq_st 6,24(%[o]),0,0\n\t"
        "stfd 7,32(%[o])\n\t"
        "stfd 8,40(%[o])\n\t"
        "psq_st 2,64(%[o]),0,0\n\t"
        "psq_st 3,72(%[o]),0,0\n\t"
        "psq_st 5,80(%[o]),0,0\n\t"
        "psq_st 6,88(%[o]),0,0\n\t"
        "stfd 9,96(%[o])\n\t"
        "stfd 10,104(%[o])\n\t"
        "bdnz 0b"
        : [a] "+b"(a), [b] "+b"(b), [r] "+b"(r), [o] "+b"(o)
        : [n] "r"((n + 1) >> 1), [c] "b"(kOne), [k] "b"(k), "m"(k)
        : "ctr", "fr0", "fr1", "fr2", "fr3", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr12", "fr13", "memory");
}

// orig: (host) a translation's entry (three halfwords and the joint's number): its x y z at `o` (the fourth word is not touched)
inline void entry_t(const uint32_t* e, float* o) {
    __asm__ volatile(
        "psq_l 0,0(%[e]),0,5\n\t"  // y x
        "psq_l 2,6(%[e]),1,5\n\t"  // z
        "ps_merge10 0,0,0\n\t"
        "psq_st 2,8(%[o]),1,0\n\t"
        "psq_st 0,0(%[o]),0,0"
        :
        : [e] "b"(e), [o] "b"(o)
        : "fr0", "fr2", "memory");
}
// orig: (host) a scale's entry (three halfwords of 1/4096, the joint's number and whose it is)
inline float u12f(uint32_t h) {
    const uint32_t u = 0x4b000000u | (h & 0xffffu);
    float f;
    std::memcpy(&f, &u, 4);
    return (f - 8388608.0f) * (1.0f / 4096.0f);
}
inline void entry_s(const uint32_t* e, float* o) {
    o[0] = u12f(e[0]);
    o[1] = u12f(e[0] >> 16);
    o[2] = u12f(e[1]);
}

// a set of joints
struct Set {
    uint32_t w[4] = {};
    uint32_t twice = 0;  // (not 0: a joint put again)
    void put(uint32_t j) {
        uint32_t& r = w[(j >> 5) & 3];
        const uint32_t m = 0x80000000u >> (j & 31);
        twice |= r & m;
        r |= m;
    }
    bool has(uint32_t j) const { return (w[(j >> 5) & 3] << (j & 31) & 0x80000000u) != 0; }
    template <class F>
    static void each(const Set& a, const Set& b, F&& f) {
        for (uint32_t i = 0; i < 4; ++i)
            for (uint32_t m = a.w[i] | b.w[i]; m != 0;) {
                const uint32_t k = static_cast<uint32_t>(__builtin_clz(m));
                m &= ~(0x80000000u >> k);
                f(32 * i + k);
            }
    }
};

// orig: (host) a blend channel's joint (`c`: rotation, scale and its mark, translation and the joint's record's address) by the weight `w`
// into the joint's own, by `u` = 1 - w: the rotation along the shorter arc and a unit one again
inline void blend(const float* c, Joint* j, const float* k) {
    __asm__ volatile(
        "psq_l 0,0(%[j]),0,0\n\t"
        "psq_l 1,8(%[j]),0,0\n\t"
        "psq_l 7,0(%[c]),0,0\n\t"
        "psq_l 8,8(%[c]),0,0\n\t"
        "psq_l 16,0(%[k]),0,0\n\t"   // 1 - w
        "psq_l 17,8(%[k]),0,0\n\t"   // w
        "ps_mul 0,0,16\n\t"
        "psq_l 18,16(%[k]),0,0\n\t"  // -w
        "ps_mul 1,1,16\n\t"
        "psq_l 2,16(%[j]),0,0\n\t"
        "psq_l 3,24(%[j]),1,0\n\t"
        "ps_mul 11,0,7\n\t"
        "psq_l 4,32(%[j]),0,0\n\t"
        "psq_l 5,40(%[j]),1,0\n\t"
        "ps_madd 11,1,8,11\n\t"
        "psq_l 9,16(%[c]),0,0\n\t"
        "ps_mul 2,2,16\n\t"
        "psq_l 10,24(%[c]),1,0\n\t"
        "ps_mul 3,3,16\n\t"
        "ps_sum0 11,11,11,11\n\t"
        "psq_l 12,32(%[c]),0,0\n\t"
        "ps_mul 4,4,16\n\t"
        "psq_l 13,40(%[c]),1,0\n\t"
        "ps_mul 5,5,16\n\t"
        "ps_sel 15,11,17,18\n\t"
        "ps_madd 2,9,17,2\n\t"
        "ps_madd 3,10,17,3\n\t"
        "ps_madds0 0,7,15,0\n\t"
        "ps_madds0 1,8,15,1\n\t"
        "ps_madd 4,12,17,4\n\t"
        "ps_madd 5,13,17,5\n\t"
        "psq_st 2,16(%[j]),0,0\n\t"
        "ps_mul 11,0,0\n\t"
        "psq_st 3,24(%[j]),1,0\n\t"
        "psq_l 21,40(%[k]),0,0\n\t"
        "ps_madd 11,1,1,11\n\t"
        "psq_l 19,24(%[k]),0,0\n\t"
        "psq_st 4,32(%[j]),0,0\n\t"
        "psq_l 20,32(%[k]),0,0\n\t"
        "ps_sum0 11,11,11,11\n\t"
        "psq_st 5,40(%[j]),1,0\n\t"
        "ps_add 11,11,21\n\t"
        "ps_rsqrte 14,11\n\t"
        "ps_mul 11,11,19\n\t"
        "ps_mul 13,14,14\n\t"
        "ps_nmsub 13,11,13,20\n\t"
        "ps_mul 14,14,13\n\t"
        "ps_mul 13,14,14\n\t"
        "ps_nmsub 13,11,13,20\n\t"
        "ps_mul 14,14,13\n\t"
        "ps_muls0 0,0,14\n\t"
        "ps_muls0 1,1,14\n\t"
        "psq_st 0,0(%[j]),0,0\n\t"
        "psq_st 1,8(%[j]),0,0"
        :
        : [c] "b"(c), [j] "b"(j), [k] "b"(k)
        : "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "fr14", "fr15", "fr16", "fr17", "fr18", "fr19", "fr20",
          "fr21", "memory");
}

// orig: (host) the joints' matrices: each one's rotation (from the unit quaternion), scaled when it has a scale of its own, and translation, under its
// parent's matrix (none: as it is), kept at `m`; and times its bind matrix (`bind`, 0x40 a joint) in the joint's record's place
inline void matrices(Joint* j, const void* bind, uint32_t n, Mat* m) {
    const uint8_t* b = static_cast<const uint8_t*>(bind) - 64;
    uint8_t* o = reinterpret_cast<uint8_t*>(j) - 64;
    uint8_t* w = reinterpret_cast<uint8_t*>(m) - 64;
    uint32_t p, s;
    __asm__ volatile(
        "mtctr %[n]\n\t"
        "psq_l 14,0(%[c]),0,0\n\t"  // 1 1
        "psq_l 15,8(%[c]),0,0\n"    // -1 -1
        "0:\n\t"
        "psq_lu 0,64(%[o]),0,0\n\t"  // x y
        "lwz %[p],44(%[o])\n\t"
        "psq_l 1,8(%[o]),0,0\n\t"    // z w
        "ps_add 2,0,0\n\t"
        "lwz %[s],28(%[o])\n\t"
        "cmpwi 0,%[p],0\n\t"
        "ps_add 3,1,1\n\t"
        "rlwinm %[p],%[p],0,18,25\n\t"
        "cmpwi 1,%[s],0\n\t"
        "ps_mul 4,2,0\n\t"           // 2xx 2yy
        "add %[p],%[p],%[m]\n\t"
        "ps_muls0 5,3,1\n\t"         // 2zz 2wz
        "ps_muls0 6,2,1\n\t"         // 2xz 2yz
        "bne+ 0,1f\n\t"
        "mr %[p],%[i]\n"
        "1:\n\t"
        "psq_l 16,0(%[p]),0,0\n\t"
        "ps_muls1 7,2,1\n\t"         // 2xw 2yw
        "psq_l 17,8(%[p]),0,0\n\t"
        "ps_muls1 8,2,0\n\t"         // 2xy
        "psq_l 18,16(%[p]),0,0\n\t"
        "ps_sub 10,14,4\n\t"         // 1-xx 1-yy
        "psq_l 19,24(%[p]),0,0\n\t"
        "ps_merge11 3,5,5\n\t"       // wz
        "psq_l 20,32(%[p]),0,0\n\t"
        "ps_merge10 7,7,7\n\t"       // yw xw
        "psq_l 21,40(%[p]),0,0\n\t"
        "ps_madds0 4,15,5,10\n\t"    // 1-xx-zz 1-yy-zz
        "psq_l 22,48(%[p]),0,0\n\t"
        "ps_sum0 13,10,10,10\n\t"    // 2-xx-yy
        "psq_l 23,56(%[p]),0,0\n\t"
        "ps_sub 9,8,3\n\t"           // xy-wz
        "psq_l 0,32(%[o]),0,0\n\t"   // (the translation)
        "ps_add 10,8,3\n\t"          // xy+wz
        "psq_l 1,40(%[o]),1,0\n\t"
        "ps_add 2,6,7\n\t"           // xz+yw yz+xw
        "ps_sub 3,6,7\n\t"           // xz-yw yz-xw
        "ps_merge10 9,4,9\n\t"       // the first row's x y
        "ps_merge00 10,10,4\n\t"     // the second's
        "ps_sub 13,13,14\n\t"        // the third's z
        "ps_merge01 11,3,2\n\t"      // its x y
        "ps_merge01 12,2,3\n\t"      // the first's and the second's z
        "beq+ 1,2f\n\t"
        "psq_l 2,16(%[o]),0,0\n\t"
        "psq_l 3,24(%[o]),1,0\n\t"
        "ps_muls0 9,9,2\n\t"
        "ps_muls1 10,10,2\n\t"
        "ps_mul 12,12,2\n\t"
        "ps_muls0 11,11,3\n\t"
        "ps_muls0 13,13,3\n"
        "2:\n\t"
        "ps_muls0 24,16,9\n\t"
        "ps_muls0 25,17,9\n\t"
        "ps_muls0 26,16,10\n\t"
        "ps_muls0 27,17,10\n\t"
        "ps_muls0 28,16,11\n\t"
        "ps_muls0 29,17,11\n\t"
        "ps_madds0 30,16,0,22\n\t"
        "ps_madds0 31,17,0,23\n\t"
        "ps_madds1 24,18,9,24\n\t"
        "ps_madds1 25,19,9,25\n\t"
        "ps_madds1 26,18,10,26\n\t"
        "ps_madds1 27,19,10,27\n\t"
        "ps_madds1 28,18,11,28\n\t"
        "ps_madds1 29,19,11,29\n\t"
        "ps_madds1 30,18,0,30\n\t"
        "ps_madds1 31,19,0,31\n\t"
        "psq_lu 0,64(%[b]),0,0\n\t"
        "ps_madds0 24,20,12,24\n\t"
        "psq_l 2,16(%[b]),0,0\n\t"
        "ps_madds0 25,21,12,25\n\t"
        "psq_l 3,24(%[b]),1,0\n\t"
        "ps_madds1 26,20,12,26\n\t"
        "psq_l 4,32(%[b]),0,0\n\t"
        "ps_madds1 27,21,12,27\n\t"
        "psq_l 5,40(%[b]),1,0\n\t"
        "ps_madds0 28,20,13,28\n\t"
        "psq_l 6,48(%[b]),0,0\n\t"
        "ps_madds0 29,21,13,29\n\t"
        "psq_l 7,56(%[b]),1,0\n\t"
        "ps_madds0 30,20,1,30\n\t"
        "psq_stu 24,64(%[w]),0,0\n\t"
        "ps_madds0 31,21,1,31\n\t"
        "psq_l 1,8(%[b]),1,0\n\t"
        "ps_muls0 8,24,0\n\t"
        "psq_st 25,8(%[w]),0,0\n\t"
        "ps_muls0 9,25,0\n\t"
        "psq_st 26,16(%[w]),0,0\n\t"
        "ps_muls0 10,24,2\n\t"
        "psq_st 27,24(%[w]),0,0\n\t"
        "ps_muls0 11,25,2\n\t"
        "psq_st 28,32(%[w]),0,0\n\t"
        "ps_muls0 12,24,4\n\t"
        "psq_st 29,40(%[w]),0,0\n\t"
        "ps_muls0 13,25,4\n\t"
        "psq_st 30,48(%[w]),0,0\n\t"
        "ps_madds0 16,24,6,30\n\t"
        "psq_st 31,56(%[w]),0,0\n\t"
        "ps_madds0 17,25,6,31\n\t"
        "ps_madds1 8,26,0,8\n\t"
        "ps_madds1 9,27,0,9\n\t"
        "ps_madds1 10,26,2,10\n\t"
        "ps_madds1 11,27,2,11\n\t"
        "ps_madds1 12,26,4,12\n\t"
        "ps_madds1 13,27,4,13\n\t"
        "ps_madds1 16,26,6,16\n\t"
        "ps_madds1 17,27,6,17\n\t"
        "ps_madds0 8,28,1,8\n\t"
        "ps_madds0 9,29,1,9\n\t"
        "ps_madds0 10,28,3,10\n\t"
        "ps_madds0 11,29,3,11\n\t"
        "psq_st 8,0(%[o]),0,0\n\t"
        "ps_madds0 12,28,5,12\n\t"
        "psq_st 9,8(%[o]),0,0\n\t"
        "ps_madds0 13,29,5,13\n\t"
        "psq_st 10,16(%[o]),0,0\n\t"
        "ps_madds0 16,28,7,16\n\t"
        "psq_st 11,24(%[o]),0,0\n\t"
        "ps_madds0 17,29,7,17\n\t"
        "psq_st 12,32(%[o]),0,0\n\t"
        "psq_st 13,40(%[o]),0,0\n\t"
        "psq_st 16,48(%[o]),0,0\n\t"
        "psq_st 17,56(%[o]),0,0\n\t"
        "bdnz 0b"
        : [b] "+b"(b), [o] "+b"(o), [w] "+b"(w), [p] "=&b"(p), [s] "=&r"(s)
        : [n] "r"(n), [c] "b"(kOne), [i] "b"(&kIdentity), [m] "b"(m)
        : "ctr", "cr0", "cr1", "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "fr14", "fr15", "fr16",
          "fr17", "fr18", "fr19", "fr20", "fr21", "fr22", "fr23", "fr24", "fr25", "fr26", "fr27", "fr28", "fr29", "fr30", "fr31", "memory");
}

// orig: (host) one joint's matrix `m` with its rows scaled by `s` (a scale its children do not have) times its bind matrix, at `o`
inline void rebind(const Mat& m, const float* s, const float* bind, float* o) {
    for (int i = 0; i < 4; ++i) {
        const float x = bind[4 * i] * s[0], y = bind[4 * i + 1] * s[1], z = bind[4 * i + 2] * s[2];
        for (int l = 0; l < 3; ++l) {
            const float f = x * m.r[0][l] + y * m.r[1][l] + z * m.r[2][l];
            o[4 * i + l] = i == 3 ? f + m.r[3][l] : f;
        }
    }
}

}  // namespace rac1::pose_pairs
#endif  // __WIIU__
#endif
