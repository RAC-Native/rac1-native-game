// memcpy, memmove, memset and memcmp for the Wii U's PowerPC 750 (2026-12-26), instead of newlib's plain word loops: 11% of the
// game's core in Kerwan's samples. Whole cache lines are made in the cache before they are written (dcbz: a line stored to is not
// read from memory first) and moved by the FPU's 8-byte loads and stores (lfd / stfd: bit for bit, whatever the thread's float
// mode); short blocks and those whose two ends differ in their low two bits by words (the 750 loads and stores a word at any
// address). The linker takes these for every call of the program: an object of its own comes before libc.a's members.
//
// Cached memory only (dcbz on uncached memory is an alignment exception), as every buffer of the port is: the GX2 ones in MEM2 and
// MEM1 are cached too, flushed after they are written.
#include <cstddef>
#include <cstdint>

#define RAC1_MEM_FN extern "C" __attribute__((optimize("O2,no-tree-loop-distribute-patterns,no-tree-vectorize"), used))
#define RAC1_MEM_IN [[gnu::always_inline]] static inline

namespace {
using W = uint32_t __attribute__((may_alias, aligned(1)));  // (a word at any address)
RAC1_MEM_IN uint32_t ld(const char* p) { return *reinterpret_cast<const W*>(p); }
RAC1_MEM_IN void st(char* p, uint32_t v) { *reinterpret_cast<W*>(p) = v; }

// 0 .. 32 bytes, all read before any is written
RAC1_MEM_IN void copy_short(char* d, const char* s, size_t n) {
    if (n >= 16) {
        const uint32_t a = ld(s), b = ld(s + 4), c = ld(s + 8), e = ld(s + 12);
        const uint32_t w = ld(s + n - 16), x = ld(s + n - 12), y = ld(s + n - 8), z = ld(s + n - 4);
        st(d, a), st(d + 4, b), st(d + 8, c), st(d + 12, e);
        st(d + n - 16, w), st(d + n - 12, x), st(d + n - 8, y), st(d + n - 4, z);
    } else if (n >= 8) {
        const uint32_t a = ld(s), b = ld(s + 4), y = ld(s + n - 8), z = ld(s + n - 4);
        st(d, a), st(d + 4, b), st(d + n - 8, y), st(d + n - 4, z);
    } else if (n >= 4) {
        const uint32_t a = ld(s), z = ld(s + n - 4);
        st(d, a), st(d + n - 4, z);
    } else if (n != 0) {
        const char a = s[0], b = s[n >> 1], c = s[n - 1];
        d[0] = a, d[n >> 1] = b, d[n - 1] = c;
    }
}

// `lines` whole lines to a line of the cache on, the source a word's address; `zero`: the lines made in the cache
template <bool Zero>
RAC1_MEM_IN void lines_fpu(char*& d, const char*& s, uint32_t lines) {
    d -= 8, s -= 8;
    __asm__ volatile(
        "mtctr %2\n"
        "0:\n\t"
        ".if %3\n\tdcbz %4,%0\n\t.endif\n\t"
        "lfd 0,8(%1)\n\tlfd 11,16(%1)\n\tlfd 12,24(%1)\n\tlfdu 13,32(%1)\n\t"
        "stfd 0,8(%0)\n\tstfd 11,16(%0)\n\tstfd 12,24(%0)\n\tstfdu 13,32(%0)\n\t"
        "bdnz 0b"
        : "+b"(d), "+b"(s) : "r"(lines), "n"(Zero ? 1 : 0), "b"(8) : "ctr", "fr0", "fr11", "fr12", "fr13", "memory");
    d += 8, s += 8;
}
// the same by words, for a source at any address
template <bool Zero>
RAC1_MEM_IN void lines_words(char*& d, const char*& s, uint32_t lines) {
    do {
        if (Zero) __asm__ volatile("dcbz 0,%0" : : "r"(d) : "memory");
        const uint32_t a = ld(s), b = ld(s + 4), c = ld(s + 8), e = ld(s + 12), f = ld(s + 16), g = ld(s + 20), h = ld(s + 24), i = ld(s + 28);
        st(d, a), st(d + 4, b), st(d + 8, c), st(d + 12, e), st(d + 16, f), st(d + 20, g), st(d + 24, h), st(d + 28, i);
        d += 32, s += 32;
    } while (--lines != 0);
}

// more than 32 bytes, ends and length on words: by the FPU, the last 32 bytes read first and written last (they cover what the whole
// steps of 32 leave: no tail to branch on). For blocks that are likely in the cache already: dcbz costs ~8 cycles a line there
RAC1_MEM_IN void copy_mid(char* d, const char* s, size_t n) {
    // (d and s 8 below the blocks: the loop's update form)
    char* const dt = d + 8 + n;
    __asm__ volatile(
        "lfd 4,-32(%2)\n\tlfd 5,-24(%2)\n\tlfd 6,-16(%2)\n\tlfd 7,-8(%2)\n\t"
        "mtctr %4\n"
        "0:\n\t"
        "lfd 0,8(%1)\n\tlfd 11,16(%1)\n\tlfd 12,24(%1)\n\tlfdu 13,32(%1)\n\t"
        "stfd 0,8(%0)\n\tstfd 11,16(%0)\n\tstfd 12,24(%0)\n\tstfdu 13,32(%0)\n\t"
        "bdnz 0b\n\t"
        "stfd 4,-32(%3)\n\tstfd 5,-24(%3)\n\tstfd 6,-16(%3)\n\tstfd 7,-8(%3)"
        : "+b"(d), "+b"(s) : "b"(s + 8 + n), "b"(dt), "r"((n - 1) >> 5) : "ctr", "fr0", "fr4", "fr5", "fr6", "fr7", "fr11", "fr12", "fr13", "memory");
}
// (from this size on the lines are made in the cache)
constexpr size_t kLines = 1024;

// more than 32 bytes, forward; the two blocks apart, or `d` 32 bytes or more below `s` (a line is read before the one written over it)
RAC1_MEM_IN void copy_long(char* d, const char* s, size_t n) {
    // up to the destination's next line (all of the head read before it is written: 32 bytes, then on from the line)
    const uint32_t head = -reinterpret_cast<uintptr_t>(d) & 31u;
    if (head != 0) {
        copy_short(d, s, head);
        d += head, s += head, n -= head;
    }
    const uint32_t lines = n >> 5;
    if (lines != 0) {
        if ((reinterpret_cast<uintptr_t>(s) & 3u) == 0) lines_fpu<true>(d, s, lines);
        else lines_words<true>(d, s, lines);
        n &= 31u;
    }
    copy_short(d, s, n);
}
}  // namespace

RAC1_MEM_FN void* memmove(void* dst, const void* src, size_t n) {
    char* d = static_cast<char*>(dst);
    const char* s = static_cast<const char*>(src);
    if (n <= 32) {
        copy_short(d, s, n);
        return dst;
    }
    const uintptr_t up = reinterpret_cast<uintptr_t>(d) - reinterpret_cast<uintptr_t>(s);  // (d above s by)
    if (up >= n && -up >= 64) {  // (apart, or d well below s)
        if (n < kLines && ((reinterpret_cast<uintptr_t>(d) | reinterpret_cast<uintptr_t>(s) | n) & 3u) == 0) copy_mid(d - 8, s - 8, n);
        else copy_long(d, s, n);
        return dst;
    }
    if (up == 0) return dst;
    if (up >= n) {  // (d just below s: forward by blocks of 16, each read before it is written)
        do {
            const uint32_t a = ld(s), b = ld(s + 4), c = ld(s + 8), e = ld(s + 12);
            st(d, a), st(d + 4, b), st(d + 8, c), st(d + 12, e);
            d += 16, s += 16, n -= 16;
        } while (n >= 16);
        while (n != 0) *d++ = *s++, --n;
        return dst;
    }
    // d inside the source: from the end down, blocks of 16
    d += n, s += n;
    do {
        d -= 16, s -= 16, n -= 16;
        const uint32_t a = ld(s), b = ld(s + 4), c = ld(s + 8), e = ld(s + 12);
        st(d + 12, e), st(d + 8, c), st(d + 4, b), st(d, a);
    } while (n >= 16);
    while (n != 0) *--d = *--s, --n;
    return dst;
}

RAC1_MEM_FN void* memcpy(void* dst, const void* src, size_t n) {
    char* d = static_cast<char*>(dst);
    const char* s = static_cast<const char*>(src);
    if (n <= 32) {
        copy_short(d, s, n);
        return dst;
    }
    // (blocks that overlap are the caller's error, but newlib's loops went forward: as memmove)
    const uintptr_t up = reinterpret_cast<uintptr_t>(d) - reinterpret_cast<uintptr_t>(s);
    if (__builtin_expect(up < n || -up < 64, 0)) return memmove(dst, src, n);
    if (n < kLines && ((reinterpret_cast<uintptr_t>(d) | reinterpret_cast<uintptr_t>(s) | n) & 3u) == 0) copy_mid(d - 8, s - 8, n);
    else copy_long(d, s, n);
    return dst;
}

RAC1_MEM_FN void* memset(void* dst, int c, size_t n) {
    char* d = static_cast<char*>(dst);
    const uint32_t b = static_cast<uint8_t>(c), v = b * 0x01010101u;
    if (n >= 16) {
        if (n >= 64) {
            // up to the line, the lines, the rest
            const uint32_t head = -reinterpret_cast<uintptr_t>(d) & 31u;
            if (head != 0) {
                char* p = d;
                st(d, v);
                p += 4 - (reinterpret_cast<uintptr_t>(d) & 3u);
                d += head, n -= head;
                for (; p < d; p += 4) st(p, v);
            }
            uint32_t lines = n >> 5;
            n &= 31u;
            if (v == 0) {
                __asm__ volatile("mtctr %1\n0:\n\tdcbz 0,%0\n\taddi %0,%0,32\n\tbdnz 0b" : "+b"(d) : "r"(lines) : "ctr", "memory");
            } else {
                do {
                    __asm__ volatile("dcbz 0,%0" : : "r"(d) : "memory");
                    st(d, v), st(d + 4, v), st(d + 8, v), st(d + 12, v), st(d + 16, v), st(d + 20, v), st(d + 24, v), st(d + 28, v);
                    d += 32;
                } while (--lines != 0);
            }
            if (n == 0) return dst;
            // (the last bytes: words to the end, the last one over what is written)
            char* const e = d + n;
            for (; d + 4 <= e; d += 4) st(d, v);
            if (d != e) st(e - 4, v);
            return dst;
        }
        char* const e = d + n;
        do {
            st(d, v), st(d + 4, v), st(d + 8, v), st(d + 12, v);
            d += 16;
        } while (d + 16 <= e);
        st(e - 16, v), st(e - 12, v), st(e - 8, v), st(e - 4, v);
        return dst;
    }
    if (n >= 8) {
        st(d, v), st(d + 4, v), st(d + n - 8, v), st(d + n - 4, v);
    } else if (n >= 4) {
        st(d, v), st(d + n - 4, v);
    } else if (n != 0) {
        const char x = static_cast<char>(b);
        d[0] = x, d[n >> 1] = x, d[n - 1] = x;
    }
    return dst;
}

RAC1_MEM_FN int memcmp(const void* pa, const void* pb, size_t n) {
    const char* a = static_cast<const char*>(pa);
    const char* b = static_cast<const char*>(pb);
    // (big-endian: the first word that differs orders the blocks as its first byte that differs)
    while (n >= 16) {
        const uint32_t a0 = ld(a), b0 = ld(b), a1 = ld(a + 4), b1 = ld(b + 4), a2 = ld(a + 8), b2 = ld(b + 8), a3 = ld(a + 12), b3 = ld(b + 12);
        if (((a0 ^ b0) | (a1 ^ b1) | (a2 ^ b2) | (a3 ^ b3)) != 0) {
            if (a0 != b0) return a0 < b0 ? -1 : 1;
            if (a1 != b1) return a1 < b1 ? -1 : 1;
            if (a2 != b2) return a2 < b2 ? -1 : 1;
            return a3 < b3 ? -1 : 1;
        }
        a += 16, b += 16, n -= 16;
    }
    while (n >= 4) {
        const uint32_t x = ld(a), y = ld(b);
        if (x != y) return x < y ? -1 : 1;
        a += 4, b += 4, n -= 4;
    }
    while (n != 0) {
        const int x = static_cast<uint8_t>(*a++) - static_cast<uint8_t>(*b++);
        if (x != 0) return x;
        --n;
    }
    return 0;
}
