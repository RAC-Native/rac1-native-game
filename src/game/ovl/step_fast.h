// RAC1_WIIU_STEP_FAST (the Wii U only): the game step's hot functions in forms made for the console's CPU (paired singles, plain
// pointers into the EE's memory, whole cache lines of a packet made before they are written). Each leaves the EE's memory and the
// VU0's registers bit for bit as the form it stands for, which stays beside it: 1 (the default) the console's forms; 0 the forms
// before; 2 (testing) both on the same state, compared bit for bit, with lines "[step-check] <function>: <n> calls, <m> differ" as they
// go. The PC does not see this file's contents.
#ifndef RAC1_GAME_OVL_STEP_FAST_H
#define RAC1_GAME_OVL_STEP_FAST_H
#if defined(__WIIU__)

#include <runtime/kernel/ee_memory.h>
#include <runtime/vu/vu0.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace rac1 {
// orig: (host) whoever looks at a frame's list of particles and at a quad before they are drawn: the native world's effects (its branch's
// particles_draw.h and quad_draw.h). The console's forms ask them where the forms before do; in a tree without that branch the names are
// nothing (weak) and nobody is asked
extern void (*g_particles_observer)(uint32_t list, uint32_t count) __attribute__((weak));
extern void (*g_quad_observer)(uint32_t desc, uint32_t matrix) __attribute__((weak));
}  // namespace rac1

namespace rac1::stepfast {

// orig: (host) the mode, read at the first call that asks (not in a static constructor: run.cfg's settings are there by then)
inline int g_mode = -1;
[[gnu::noinline]] inline int read_mode() {
    const char* e = std::getenv("RAC1_WIIU_STEP_FAST");
    g_mode = e == nullptr || *e == '\0' ? 1 : std::atoi(e);
    if (g_mode != 1) std::printf("[step] RAC1_WIIU_STEP_FAST=%d\n", g_mode);
    return g_mode;
}
[[gnu::always_inline]] inline int mode() { return __builtin_expect(g_mode < 0, 0) ? read_mode() : g_mode; }

// orig: (host) RAC1_WIIU_STEP_AHEAD, for a measurement: the passes over records that ask for their lines ahead (the sum of 1: the mobys'
// queue and the draw loop's scan, 2: the update pass, 4: the particles' walk, 8: their culling). None of them by default: in the
// console's memory a load that misses brings two lines, 64 bytes, in the 230 cycles that a dcbt takes for one, and one request is under
// way at a time; a record's lines are wanted by pairs
inline int g_asks = -1;
[[gnu::noinline]] inline int read_asks() {
    const char* e = std::getenv("RAC1_WIIU_STEP_AHEAD");
    g_asks = e == nullptr || *e == '\0' ? 0 : std::atoi(e) & 15;
    if (e != nullptr) std::printf("[step] RAC1_WIIU_STEP_AHEAD=%d\n", g_asks);
    return g_asks;
}
[[gnu::always_inline]] inline bool asks(int which) { return ((__builtin_expect(g_asks < 0, 0) ? read_asks() : g_asks) & which) != 0; }

// orig: (host) an EE address's place in the host's memory, for a block whose words are read or written in place (the EE's words are the
// host's own here: a float, a word, a quadword as they are; a byte at p[i ^ 3], a halfword at p[i ^ 1])
template <class T = uint32_t>
[[gnu::always_inline]] inline const T* rd(uint32_t a) { return static_cast<const T*>(ee_ram_ptr_read(a)); }
template <class T = uint32_t>
[[gnu::always_inline]] inline T* wr(uint32_t a, uint32_t bytes) {
    if (bytes > 0x1000u) return static_cast<T*>(ee_ram_ptr_range(a, bytes, true));  // (more than two pages: a journal keeps every one of them)
    return static_cast<T*>(ee_ram_ptr_write(a, bytes));
}

// orig: (host) the cache lines that lie wholly in [p, p + n) made zero in the cache, not read from memory, before all of them is written
[[gnu::always_inline]] inline void lines_new(void* p, uint32_t n) {
    const uintptr_t b = reinterpret_cast<uintptr_t>(p), e = b + n;
    for (uintptr_t a = (b + 31u) & ~uintptr_t{31}; a + 32u <= e; a += 32u) __asm__ volatile("dcbz 0,%0" : : "r"(a) : "memory");
}
// orig: (host) the line at p asked for ahead (nothing done when it is there, or p is no memory)
[[gnu::always_inline]] inline void ahead(const void* p) { __asm__ volatile("dcbt 0,%0" : : "r"(p)); }

// orig: (host) an operand as the PS2 reads it (ppc_float.h's daz): a denormal the signed zero
[[gnu::always_inline]] inline float daz(float x) {
    float r;
    __asm__("fmuls %0,%1,%2" : "=f"(r) : "f"(x), "f"(1.0f));
    return r;
}
// orig: (host) a sum of differences of numbers with themselves: false when one of them had exponent 255
[[gnu::always_inline]] inline bool plain(float odd) { return __builtin_expect(!__builtin_isunordered(odd, odd), 1); }

// orig: (host) ((1 - t) a + t b) of each byte of two colours, truncated, the low 8 bits kept: vecmath's rgba_lerp op by op, two bytes at a
// time (a byte put under 2^23's exponent is 2^23 and the byte). Fade: both colours' top bytes times `k` first (a product chopped on its own)
template <bool Fade = false>
[[gnu::always_inline]] inline uint32_t lerp_rgba(uint32_t a, uint32_t b, float t, float k = 1.0f) {
    const float inv = 1.0f - t;
    alignas(8) uint32_t w[8];
    uint32_t c[4];
    constexpr uint32_t kBig = 0x4b000000u;
    w[0] = kBig | (a & 0xffu), w[1] = kBig | ((a >> 8) & 0xffu), w[2] = kBig | ((a >> 16) & 0xffu), w[3] = kBig | (a >> 24);
    w[4] = kBig | (b & 0xffu), w[5] = kBig | ((b >> 8) & 0xffu), w[6] = kBig | ((b >> 16) & 0xffu), w[7] = kBig | (b >> 24);
    if constexpr (Fade) {
        __asm__ volatile(
            "ps_merge00 0,%[big],%[big]\n\t"
            "psq_l 2,0(%[w]),0,0\n\t"
            "psq_l 3,8(%[w]),0,0\n\t"
            "ps_merge00 6,%[one],%[k]\n\t"
            "psq_l 4,16(%[w]),0,0\n\t"
            "ps_sub 2,2,0\n\t"
            "psq_l 5,24(%[w]),0,0\n\t"
            "ps_sub 3,3,0\n\t"
            "ps_sub 4,4,0\n\t"
            "ps_sub 5,5,0\n\t"
            "ps_mul 3,3,6\n\t"
            "ps_muls0 2,2,%[inv]\n\t"
            "ps_mul 5,5,6\n\t"
            "ps_muls0 3,3,%[inv]\n\t"
            "ps_muls0 4,4,%[t]\n\t"
            "ps_muls0 5,5,%[t]\n\t"
            "ps_add 2,2,4\n\t"
            "ps_add 3,3,5\n\t"
            "ps_merge11 4,2,2\n\t"
            "fctiwz 2,2\n\t"
            "ps_merge11 5,3,3\n\t"
            "fctiwz 3,3\n\t"
            "stfiwx 2,0,%[c0]\n\t"
            "fctiwz 4,4\n\t"
            "stfiwx 3,0,%[c2]\n\t"
            "fctiwz 5,5\n\t"
            "stfiwx 4,0,%[c1]\n\t"
            "stfiwx 5,0,%[c3]"
            :
            : [w] "b"(w), [c0] "r"(&c[0]), [c1] "r"(&c[1]), [c2] "r"(&c[2]), [c3] "r"(&c[3]), [big] "f"(8388608.0f), [one] "f"(1.0f), [inv] "f"(inv), [t] "f"(t), [k] "f"(k)
            : "fr0", "fr2", "fr3", "fr4", "fr5", "fr6", "memory");
    } else {
        __asm__ volatile(
            "ps_merge00 0,%[big],%[big]\n\t"
            "psq_l 2,0(%[w]),0,0\n\t"
            "psq_l 3,8(%[w]),0,0\n\t"
            "psq_l 4,16(%[w]),0,0\n\t"
            "ps_sub 2,2,0\n\t"
            "psq_l 5,24(%[w]),0,0\n\t"
            "ps_sub 3,3,0\n\t"
            "ps_sub 4,4,0\n\t"
            "ps_sub 5,5,0\n\t"
            "ps_muls0 2,2,%[inv]\n\t"
            "ps_muls0 3,3,%[inv]\n\t"
            "ps_muls0 4,4,%[t]\n\t"
            "ps_muls0 5,5,%[t]\n\t"
            "ps_add 2,2,4\n\t"
            "ps_add 3,3,5\n\t"
            "ps_merge11 4,2,2\n\t"
            "fctiwz 2,2\n\t"
            "ps_merge11 5,3,3\n\t"
            "fctiwz 3,3\n\t"
            "stfiwx 2,0,%[c0]\n\t"
            "fctiwz 4,4\n\t"
            "stfiwx 3,0,%[c2]\n\t"
            "fctiwz 5,5\n\t"
            "stfiwx 4,0,%[c1]\n\t"
            "stfiwx 5,0,%[c3]"
            :
            : [w] "b"(w), [c0] "r"(&c[0]), [c1] "r"(&c[1]), [c2] "r"(&c[2]), [c3] "r"(&c[3]), [big] "f"(8388608.0f), [inv] "f"(inv), [t] "f"(t)
            : "fr0", "fr2", "fr3", "fr4", "fr5", "memory");
    }
    return (c[0] & 0xffu) | (c[1] & 0xffu) << 8 | (c[2] & 0xffu) << 16 | c[3] << 24;
}
// orig: (host) two whole numbers of 16 bits (signed) as floats
struct TwoInts {
    float a, b;
};
[[gnu::always_inline]] inline TwoInts two_ints(int32_t a, int32_t b) {
    alignas(8) uint32_t n[2] = {0x4b400000u + static_cast<uint32_t>(a), 0x4b400000u + static_cast<uint32_t>(b)};  // (3 x 2^22 and the number)
    __asm__ volatile("" : : "r"(n) : "memory");
    const float* const f = reinterpret_cast<const float*>(n);
    return {f[0] - 12582912.0f, f[1] - 12582912.0f};
}
// orig: (host) a / c and b / c, each rounded to nearest (DIV.S's rounding), the thread's own mode put back; c not zero, no operand a denormal
struct TwoQuotients {
    float a, b;
};
[[gnu::always_inline]] inline TwoQuotients two_near(float a, float b, float c) {
    TwoQuotients q;
    __asm__(
        "ps_merge00 0,%[a],%[b]\n\t"
        "ps_merge00 2,%[c],%[c]\n\t"
        "mtfsb0 31\n\t"
        "ps_div %[qa],0,2\n\t"
        "mtfsb1 31\n\t"
        "ps_merge11 %[qb],%[qa],%[qa]"
        : [qa] "=&f"(q.a), [qb] "=f"(q.b)
        : [a] "f"(a), [b] "f"(b), [c] "f"(c)
        : "fr0", "fr2");
    return q;
}

// orig: (host) RAC1_WIIU_STEP_FAST=2: the account of one function's comparisons
struct Check {
    const char* name;
    uint32_t calls = 0, differ = 0, other = 0, shown = 0;  // (other: the calls the new form left to the old one)
    Check* next = nullptr;
    static inline Check* first = nullptr;  // (every account with a call, for a test that prints them itself)
    explicit constexpr Check(const char* n) : name(n) {}
    void line() const {
        std::printf("[step-check] %s: %u calls, %u differ%s", name, static_cast<unsigned>(calls), static_cast<unsigned>(differ), other != 0 ? "" : "\n");
        if (other != 0) std::printf(" (%u left to the old form)\n", static_cast<unsigned>(other));
    }
    void note(bool same) {
        if (calls++ == 0) next = first, first = this;
        if (!same) ++differ;
        if ((!same && shown++ < 8) || (calls & (calls - 1)) == 0 || calls % 20000 == 0) line();
    }
};

// orig: (host) =2: what a function may write, kept: the ranges of the EE's memory and the VU0's registers. begin(), then the old form,
// then swap() (its results kept, everything put back as begin() found it), then the new form, then same()
struct State {
    struct Range {
        uint32_t at, n;
        std::vector<uint32_t> before, after;
    };
    struct Regs {
        std::array<VUVector, 32> vf;
        std::array<int16_t, 16> vi;
        VUVector acc;
        float q, i, r, p;
        uint32_t mac, status, clip;
    };
    std::vector<Range> ranges;
    Regs r0, r1;
    bool regs = true;
    static void get(Regs& r) {
        const VUState& s = vu0::global().st;
        r.vf = s.vf, r.vi = s.vi, r.acc = s.acc, r.q = s.q, r.i = s.i, r.r = s.r, r.p = s.p;
        r.mac = s.macflag, r.status = s.statusflag, r.clip = s.clipflag;
    }
    static void put(const Regs& r) {
        VUState& s = vu0::global().st;
        s.vf = r.vf, s.vi = r.vi, s.acc = r.acc, s.q = r.q, s.i = r.i, s.r = r.r, s.p = r.p;
        s.macflag = r.mac, s.statusflag = r.status, s.clipflag = r.clip;
    }
    static void copy(std::vector<uint32_t>& d, uint32_t at, uint32_t n) {
        d.resize(n / 4);
        for (uint32_t i = 0; i < n / 4; ++i) d[i] = ee_read<uint32_t>(at + 4 * i);
    }
    void add(uint32_t at, uint32_t bytes) {  // (whole words)
        Range x;
        x.at = at & ~3u, x.n = (bytes + (at & 3u) + 3u) & ~3u;
        copy(x.before, x.at, x.n);
        ranges.push_back(std::move(x));
    }
    void begin() { get(r0); }
    void swap() {
        get(r1);
        put(r0);
        for (Range& x : ranges) {
            copy(x.after, x.at, x.n);
            for (uint32_t i = 0; i < x.n / 4; ++i) ee_write<uint32_t>(x.at + 4 * i, x.before[i]);
        }
    }
    // the new form's results against the old one's; the first difference told (`say`: up to a few times)
    bool same(const Check& c) {
        bool ok = true;
        const bool say = c.shown < 4;
        for (Range& x : ranges)
            for (uint32_t i = 0; i < x.n / 4; ++i) {
                const uint32_t v = ee_read<uint32_t>(x.at + 4 * i);
                if (v == x.after[i]) continue;
                if (ok && say)
                    std::printf("[step-check] %s: %08x is %08x, not %08x\n", c.name, static_cast<unsigned>(x.at + 4 * i), static_cast<unsigned>(v), static_cast<unsigned>(x.after[i]));
                ok = false;
            }
        if (regs) {
            Regs n;
            get(n);
            for (int i = 0; i < 32; ++i)
                for (int k = 0; k < 4; ++k)
                    if (n.vf[static_cast<size_t>(i)].u[k] != r1.vf[static_cast<size_t>(i)].u[k]) {
                        if (ok && say)
                            std::printf("[step-check] %s: vf%d lane %d is %08x, not %08x\n", c.name, i, k, static_cast<unsigned>(n.vf[static_cast<size_t>(i)].u[k]),
                                        static_cast<unsigned>(r1.vf[static_cast<size_t>(i)].u[k]));
                        ok = false;
                    }
            const auto word = [&](const char* what, uint32_t a, uint32_t b) {
                if (a == b) return;
                if (ok && say) std::printf("[step-check] %s: %s is %08x, not %08x\n", c.name, what, static_cast<unsigned>(a), static_cast<unsigned>(b));
                ok = false;
            };
            const auto bits = [](float f) {
                uint32_t u;
                std::memcpy(&u, &f, 4);
                return u;
            };
            for (int k = 0; k < 4; ++k) word("acc", n.acc.u[k], r1.acc.u[k]);
            for (size_t k = 0; k < 16; ++k) word("vi", static_cast<uint16_t>(n.vi[k]), static_cast<uint16_t>(r1.vi[k]));
            word("q", bits(n.q), bits(r1.q)), word("i", bits(n.i), bits(r1.i)), word("r", bits(n.r), bits(r1.r)), word("p", bits(n.p), bits(r1.p));
            word("mac", n.mac, r1.mac), word("status", n.status, r1.status), word("clip", n.clip, r1.clip);
        }
        return ok;
    }
};
// orig: (host) =2, the whole of it: `state`'s ranges are added by the caller; `before` the old form, `now` the new one
template <class F, class G>
inline void compare(Check& c, State& s, F before, G now) {
    s.begin();
    before();
    s.swap();
    now();
    c.note(s.same(c));
}

}  // namespace rac1::stepfast

#endif  // __WIIU__
#endif
