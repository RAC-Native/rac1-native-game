// Shared scratchpad, DMA, camera and VU0 helpers for the world and shadow passes.
// orig: (host)
#ifndef RAC1_GAME_OVL_WORLD_CULL_HAND_H
#define RAC1_GAME_OVL_WORLD_CULL_HAND_H

#include <game/camera/cameras.h>
#include <game/camera/cameras_state.h>
#include <game/ovl/ee_regs.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/vu0_local.h>
#include <runtime/kernel/ee_memory.h>

#include <cstdint>
#include <cstring>
#include <functional>

namespace rac1::world_hand {

// orig: (host) a quadword as two doublewords (the templates the culls copy into their packets)
struct Qw {
    uint64_t lo, hi;
};

// orig: (host) the scratchpad (0x70000000, 16 KB) by EE address: words native, bytes and halfwords at their EE byte offset
// (identical on a little-endian host; a big-endian host keeps EE memory as host-order words)
struct Spr {
    uint8_t* const base = ee_detail::g_spr;

    static constexpr uint32_t off(uint32_t a) { return a & 0x3fffu; }
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    static constexpr uint32_t boff(uint32_t a) { return off(a) ^ 3u; }
    static constexpr uint32_t hoff(uint32_t a) { return off(a) ^ 2u; }
#else
    static constexpr uint32_t boff(uint32_t a) { return off(a); }
    static constexpr uint32_t hoff(uint32_t a) { return off(a); }
#endif
    uint8_t u8(uint32_t a) const { return base[boff(a)]; }
    uint16_t u16(uint32_t a) const {
        uint16_t v;
        std::memcpy(&v, base + hoff(a), 2);
        return v;
    }
    uint32_t u32(uint32_t a) const {
        uint32_t v;
        std::memcpy(&v, base + off(a), 4);
        return v;
    }
#if defined(__WIIU__)
    Qw q(uint32_t a) const {  // (a doubleword's low word first, at the lower address, on any host)
        uint32_t w[4];
        std::memcpy(w, base + (off(a) & ~15u), 16);
        return Qw{w[0] | static_cast<uint64_t>(w[1]) << 32, w[2] | static_cast<uint64_t>(w[3]) << 32};
#else
    Qw q(uint32_t a) const {
        Qw v{};
        std::memcpy(&v, base + (off(a) & ~15u), 16);
        return v;
#endif
    }
    void set8(uint32_t a, uint32_t v) const { base[boff(a)] = static_cast<uint8_t>(v); }
    void set16(uint32_t a, uint32_t v) const {
        const uint16_t h = static_cast<uint16_t>(v);
        std::memcpy(base + hoff(a), &h, 2);
    }
    void set32(uint32_t a, uint32_t v) const { std::memcpy(base + off(a), &v, 4); }
#if defined(__WIIU__)
    void set64(uint32_t a, uint64_t v) const {
        const uint32_t w[2] = {static_cast<uint32_t>(v), static_cast<uint32_t>(v >> 32)};
        std::memcpy(base + (off(a) & ~7u), w, 8);
    }
    void setq(uint32_t a, const Qw& v) const {
        const uint32_t w[4] = {static_cast<uint32_t>(v.lo), static_cast<uint32_t>(v.lo >> 32), static_cast<uint32_t>(v.hi), static_cast<uint32_t>(v.hi >> 32)};
        std::memcpy(base + (off(a) & ~15u), w, 16);
    }
#else
    void set64(uint32_t a, uint64_t v) const { std::memcpy(base + (off(a) & ~7u), &v, 8); }
    void setq(uint32_t a, const Qw& v) const { std::memcpy(base + (off(a) & ~15u), &v, 16); }
#endif
    // a VF register's four lanes (LQC2 / SQC2)
    template <class V>
    void load_vf(V& u, int r, uint32_t a) const {
        const Qw v = q(a);
        u.set_words(r, static_cast<uint32_t>(v.lo), static_cast<uint32_t>(v.lo >> 32), static_cast<uint32_t>(v.hi), static_cast<uint32_t>(v.hi >> 32));
    }
    template <class V>
    void store_vf(const V& u, int r, uint32_t a) const { std::memcpy(base + (off(a) & ~15u), &u.vf[r], 16); }
};

// orig: (host) a quadword of EE RAM (LQ / SQ) and a VF register from / to RAM (LQC2 / SQC2)
#if defined(__WIIU__)
// (as its words: EE memory's layout on any host, a doubleword's low word first)
inline Qw ram_q(uint32_t a) {
    const EeQuad q = ee_read<EeQuad>(a & ~15u);
    return Qw{q.w[0] | static_cast<uint64_t>(q.w[1]) << 32, q.w[2] | static_cast<uint64_t>(q.w[3]) << 32};
}
inline void ram_setq(uint32_t a, const Qw& v) {
    ee_write<EeQuad>(a & ~15u, EeQuad{{static_cast<uint32_t>(v.lo), static_cast<uint32_t>(v.lo >> 32), static_cast<uint32_t>(v.hi), static_cast<uint32_t>(v.hi >> 32)}});
}
#else
inline Qw ram_q(uint32_t a) { return ee_read<Qw>(a & ~15u); }
inline void ram_setq(uint32_t a, const Qw& v) { ee_write<Qw>(a & ~15u, v); }
#endif
template <class V>
inline void ram_load_vf(V& u, int r, uint32_t a) {
    const Qw v = ram_q(a);
    u.set_words(r, static_cast<uint32_t>(v.lo), static_cast<uint32_t>(v.lo >> 32), static_cast<uint32_t>(v.hi), static_cast<uint32_t>(v.hi >> 32));
}
// a VF register's four lanes from a quadword given by value (the cameras' view's vectors: cameras.h)
template <class V>
inline void load_vf_q(V& u, int r, const Qw& v) {
    u.set_words(r, static_cast<uint32_t>(v.lo), static_cast<uint32_t>(v.lo >> 32), static_cast<uint32_t>(v.hi), static_cast<uint32_t>(v.hi >> 32));
}
template <class V>
inline void ram_store_vf(const V& u, int r, uint32_t a) {
#if defined(__WIIU__)
    uint32_t w[4];  // (its lanes as words: a memcpy into the two doublewords pairs them up the wrong way round on a big-endian host)
    std::memcpy(w, &u.vf[r], 16);
    ram_setq(a, Qw{w[0] | static_cast<uint64_t>(w[1]) << 32, w[2] | static_cast<uint64_t>(w[3]) << 32});
#else
    Qw v{};
    std::memcpy(&v, &u.vf[r], 16);
    ram_setq(a, v);
#endif
}

// orig: (helper) the scratchpad DMA channels' kicks as the culls write them: the address, count and scratchpad address
// registers, then CHCR with STR (the transfer runs at the kick, eer::hw_sw). toSPR (channel 9, 0x1000d400): `qwc`
// quadwords from RAM `madr` to the scratchpad's `sadr`; fromSPR (channel 8, 0x1000d000): back to RAM. (The culls wait for a
// channel before each kick: here it never runs on, its STR is clear.)
inline void dma_to_spr(uint32_t sadr, uint32_t madr, uint32_t qwc) {
    eer::hw_sw(0x1000d480u, sadr);
    eer::hw_sw(0x1000d410u, madr);
    eer::hw_sw(0x1000d420u, qwc);
    eer::hw_sw(0x1000d400u, 0x100);
}
inline void dma_from_spr(uint32_t madr, uint32_t sadr, uint32_t qwc) {
    eer::hw_sw(0x1000d080u, sadr);
    eer::hw_sw(0x1000d010u, madr);
    eer::hw_sw(0x1000d020u, qwc);
    eer::hw_sw(0x1000d000u, 0x100);
}
// orig: (helper) the culls' packet buffer flush: the part of the scratchpad buffer at `sp` filled so far (`used` = sp & mask)
// out to the frame packet at `pkt` - used, the other half of the double buffer taken (sp ^ `half`). Returns the new sp.
inline uint32_t flush_packets(uint32_t sp, uint32_t pkt, uint32_t used, uint32_t half) {
    dma_from_spr(pkt - used, sp - used, used >> 4);
    return (sp - used) ^ half;
}

// The fallback paths lent the camera position to EE memory for the rest of the frame.
// Keep the same memory image even though these passes can read the view directly.
inline void prepare_view(bool needs_ee_position) {
    if (needs_ee_position && cameras_state_native()) (void)camera_view().position.ee_addr();
}

// Choose once per pass so the vertex loops have no runtime flag-mode test.
template <template <class> class Pass, class Run>
void run_pass(Run run) {
    auto execute = [&]<class Registers>() {
        Pass<Registers> pass;
        pass.u.load();
        run(pass);
        pass.u.store();
    };
#if !defined(RAC1_VU0_EXACT)
    if (vu0nf::detail::g_on) return execute.template operator()<vu0l::Vu>();
#endif
    execute.template operator()<vu0l::VuF>();
}

// orig: (host) a hand-written routine checked against its transliteration (a switch's mode 2, hand_check.cpp): the
// hand-written one runs inside a journal of EE memory, its results (the EE RAM, the scratchpad, the VU0 registers and flags, the
// DMA registers, the world passes' visible lists) are kept, the memory put back, then the transliteration runs and its results
// are compared; the game goes on with the transliteration's. Differences are printed (the first few) and counted; the counts are
// printed at the end of the run (hand_check_report). Slow: two 32 MB copies a call; RAC1_HAND_CHECK_EVERY=n checks about one
// call in n, chosen at random (the others run the transliteration alone), for the routines called many times a frame.
struct HandCheck {
    const char* tag;   // the messages' prefix
    const char* var;   // the switch
    const char* name;  // the routine
    unsigned long long calls = 0, differing = 0;  // (the calls checked)
};
void hand_check(HandCheck& c, const std::function<bool()>& hand, const std::function<void()>& tr);

}  // namespace rac1::world_hand

#endif
