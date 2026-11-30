#include <formats/ps2_card/ecc.h>

#include <cstring>

namespace ps2_card {

namespace {

// The bit count of `b`, modulo 2.
int parity(unsigned b) {
    b ^= b >> 4;
    b ^= b >> 2;
    b ^= b >> 1;
    return static_cast<int>(b & 1u);
}

// A byte's contribution to the column parity: bit k set when the byte's bits selected by kColumnMasks[k] have an odd
// count (the fourth mask selects nothing: bit 3 is always clear).
uint8_t column_bits(uint8_t b) {
    static const uint8_t kColumnMasks[7] = {0x55, 0x33, 0x0f, 0x00, 0xaa, 0xcc, 0xf0};
    uint8_t out = 0;
    for (int k = 0; k < 7; ++k) {
        if (parity(static_cast<unsigned>(b & kColumnMasks[k])) != 0) out = static_cast<uint8_t>(out | (1u << k));
    }
    return out;
}

}  // namespace

void ecc_chunk(const uint8_t* chunk, uint8_t out[3]) {
    unsigned column = 0x77, line0 = 0x7f, line1 = 0x7f;
    for (unsigned i = 0; i < kEccChunkSize; ++i) {
        const uint8_t b = chunk[i];
        column ^= column_bits(b);
        if (parity(b) != 0) {
            line0 ^= ~i;
            line1 ^= i;
        }
    }
    out[0] = static_cast<uint8_t>(column & 0xffu);
    out[1] = static_cast<uint8_t>(line0 & 0x7fu);
    out[2] = static_cast<uint8_t>(line1 & 0x7fu);
}

void ecc_page_spare(const uint8_t* page, uint8_t spare[kEccSpareSize]) {
    std::memset(spare, 0, kEccSpareSize);
    for (std::size_t k = 0; k < kEccPageSize / kEccChunkSize; ++k) ecc_chunk(page + k * kEccChunkSize, spare + k * 3);
}

bool ecc_page_matches(const uint8_t* page, const uint8_t* spare) {
    uint8_t want[kEccSpareSize];
    ecc_page_spare(page, want);
    return std::memcmp(want, spare, kEccSpareSize) == 0;
}

}  // namespace ps2_card
