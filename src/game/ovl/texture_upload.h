// Build the GS texture chain shared by mobys and the three world passes.
#pragma once

#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>

#include <cstdint>

namespace rac1::texture_upload {

// Each texture has a pair of block addresses, one per mip. Tfrags clear the entire
// scratch table before the scan. Other passes clear only the slots they visit.
enum class Slots { Cleared, ClearOnVisit };

#if defined(__WIIU__)
template <bool Packets = true>  // (false: the slots and the positions alone, for a pass whose packets nobody draws)
#endif
inline uint32_t upload(uint32_t vram, uint32_t packet, uint32_t count, uint32_t flags, uint32_t descriptors,
                       uint32_t slots, Slots policy) {
    // Capture the five packet templates once, before writing any texture references.
    uint64_t header[10];
    for (uint32_t i = 0; i < 10; ++i) header[i] = ld(OV(0x00160820u) + 8 * i);
    uint32_t block = vram >> 8;

    auto emit = [&](uint32_t exponent, uint32_t pixels, uint32_t slot) {
        const uint32_t side = 1u << (exponent & 31);
        const uint32_t qwc = (side * side) >> 4;
#if defined(__WIIU__)
        if constexpr (!Packets) {
            sh(slot, block);
            block += qwc >> 4;
            if (static_cast<int32_t>(block - 0x3ffb) > 0) return false;
            packet += 0x70;
            return true;
        }
#endif
        // The template supplies BITBLTBUF, TRXPOS and TRXREG. Fill the transfer dimensions,
        // select host-to-local TRXDIR, then point the IMAGE transfer at the pixels by REF.
        for (uint32_t i = 0; i < 8; ++i) sd(packet + 8 * i, header[i]);
        sh(packet + 0x24, block);
        if (static_cast<int32_t>(exponent) > 6) sb(packet + 0x26, side >> 6);
        sw(packet + 0x30, side);
        sw(packet + 0x34, side);
        sd(packet + 0x40, 0);
        sd(packet + 0x48, 0x53);
        sd(packet + 0x50, header[8]);
        sd(packet + 0x58, header[9]);
        sw(packet + 0x50, 0x8000u + qwc);
        sw(packet + 0x60, 0x30000000u + qwc);
        sw(packet + 0x64, pixels);
        sw(packet + 0x68, 0);
        sw(packet + 0x6c, 0x50000000u + qwc);
        sh(slot, block);
        block += qwc >> 4;
        // The white texture marks the end of usable space (boot_start.cpp). On overflow
        // the bytes and allocation stay written, but the chain ends before this packet.
        if (static_cast<int32_t>(block - 0x3ffb) > 0) return false;
        packet += 0x70;
        return true;
    };

    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t mask = lbu(flags + i);
        const uint32_t descriptor = lwu(descriptors + 4 * i);
        const uint32_t slot = slots + 4 * i;
        if (policy == Slots::ClearOnVisit) sw(slot, 0);
        if (mask == 0) continue;
        const uint32_t exponent = descriptor >> 28;
        const uint32_t pixels = descriptor & 0x0fffffffu;
        if ((mask & 2) && !emit(exponent, pixels, slot)) break;
        const uint32_t small = exponent - 1;
        const uint32_t half_side = 1u << (small & 31);
        if (!emit(small, pixels + 4 * half_side * half_side, slot + 2)) break;
    }
    sw(OV(0x001611c0u), packet);
    return block << 8;
}

}  // namespace rac1::texture_upload
