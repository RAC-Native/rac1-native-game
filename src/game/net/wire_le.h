#pragma once
// src/game/net/wire_le.h - the multiplayer's bytes in one order on every machine: little-endian, the PS2's and a PC's. A
// message's numbers are written and read with put_le / get_le (a little-endian host: a plain copy, the same bytes as before);
// a copy of EE memory (a hero's context, a moby record, a block of 32-bit words) goes as the PS2's bytes with
// ee_words_to_wire / ee_words_from_wire. A big-endian host (the Wii U) keeps EE memory as host-native 32-bit words: there
// each word's bytes are reversed on the way out and back in (docs/online.md 9.32 of the engine for the pages' same rule).
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include <type_traits>

namespace rac1::mp {

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
inline constexpr bool kWireSwapWords = true;
#else
inline constexpr bool kWireSwapWords = false;
#endif

// the EE address of the byte at host offset `a` of EE memory's image (a big-endian host keeps the EE's 32-bit words as its
// own words, each word's bytes reversed): for a byte copied raw from that image and written back with sb, or read with lbu
// into such a copy
inline constexpr uint32_t ee_host_byte(uint32_t a) { return kWireSwapWords ? a ^ 3u : a; }

// `v` as sizeof(T) little-endian bytes at q (a little-endian host: the plain copy it always was)
template <typename T>
inline void put_le(void* q, T v) {
    static_assert(std::is_integral_v<T>, "put_le: an integer");
    if constexpr (!kWireSwapWords) {
        std::memcpy(q, &v, sizeof(T));
    } else {
        auto* p = static_cast<uint8_t*>(q);
        const auto u = static_cast<std::make_unsigned_t<T>>(v);
        for (size_t i = 0; i < sizeof(T); ++i) p[i] = static_cast<uint8_t>(static_cast<uint64_t>(u) >> (8 * i));
    }
}
// sizeof(T) little-endian bytes at q
template <typename T>
inline T get_le(const void* q) {
    static_assert(std::is_integral_v<T>, "get_le: an integer");
    if constexpr (!kWireSwapWords) {
        T v;
        std::memcpy(&v, q, sizeof(T));
        return v;
    } else {
        const auto* p = static_cast<const uint8_t*>(q);
        uint64_t u = 0;
        for (size_t i = sizeof(T); i-- > 0;) u = (u << 8) | p[i];
        return static_cast<T>(u);
    }
}
// `v` appended to `out` as its little-endian bytes
template <typename T>
inline void append_le(std::vector<uint8_t>& out, T v) {
    if constexpr (!kWireSwapWords) {
        out.insert(out.end(), reinterpret_cast<const uint8_t*>(&v), reinterpret_cast<const uint8_t*>(&v) + sizeof(T));
    } else {
        out.resize(out.size() + sizeof(T));
        put_le(out.data() + out.size() - sizeof(T), v);
    }
}
// the same, into a variable (its own type's size)
template <typename T>
inline void get_le_into(T& v, const void* q) {
    v = get_le<T>(q);
}

// n bytes of EE memory (a whole number of 32-bit words, as EE memory lays them out here) as the PS2's bytes, in place
inline void ee_words_to_wire(uint8_t* p, size_t n) {
    if constexpr (kWireSwapWords) {
        for (size_t i = 0; i + 4 <= n; i += 4) {
            const uint8_t a = p[i], b = p[i + 1];
            p[i] = p[i + 3];
            p[i + 1] = p[i + 2];
            p[i + 2] = b;
            p[i + 3] = a;
        }
    } else {
        (void)p;
        (void)n;
    }
}
// ... and back (the same swap)
inline void ee_words_from_wire(uint8_t* p, size_t n) { ee_words_to_wire(p, n); }
// a copy of `b` (host-order 32-bit words) as the PS2's bytes
inline std::vector<uint8_t> ee_words_wire_copy(const std::vector<uint8_t>& b) {
    if constexpr (!kWireSwapWords) {
        return b;
    } else {
        std::vector<uint8_t> c = b;
        ee_words_to_wire(c.data(), c.size());
        return c;
    }
}

}  // namespace rac1::mp
