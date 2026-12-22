// The error-correcting code a PS2 memory card keeps in each page's spare bytes.
//
// A page holds 512 data bytes and 16 spare bytes. The data is coded as four 128-byte chunks; each chunk's code is three
// bytes (a column parity over the bits of every byte, then two 7-bit line parities over the byte indices of the bytes
// with an odd bit count). The spare bytes are the four chunks' codes in order (12 bytes), then 4 zero bytes. An erased
// page has 0xff in all 528 bytes: its spare bytes are not a code.
#ifndef RAC1_FORMATS_PS2_CARD_ECC_H
#define RAC1_FORMATS_PS2_CARD_ECC_H

#include <cstddef>
#include <cstdint>

namespace ps2_card {

constexpr std::size_t kEccChunkSize = 128;
constexpr std::size_t kEccPageSize = 512;
constexpr std::size_t kEccSpareSize = 16;

// The three code bytes of one 128-byte chunk.
void ecc_chunk(const uint8_t* chunk, uint8_t out[3]);
// The 16 spare bytes of one 512-byte page: the four chunks' codes, then 4 zero bytes.
void ecc_page_spare(const uint8_t* page, uint8_t spare[kEccSpareSize]);
// True when `spare` equals the spare bytes ecc_page_spare makes for `page`.
bool ecc_page_matches(const uint8_t* page, const uint8_t* spare);

}  // namespace ps2_card

#endif
