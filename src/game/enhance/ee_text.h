#pragma once
// src/game/enhance/ee_text.h - the menus' C strings in EE memory, written and read as the PS2's bytes on every host. The game's
// text routines read a string byte by byte from EE memory; a big-endian host (the Wii U) keeps that memory as host-order
// 32-bit words (ee_memory.h), so a string copied there as host bytes came out with each four characters reversed ("izpO").
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace rac1 {

// `s` at EE `at` as a C string of at most room - 1 characters, the rest of the room zeroed (strncpy's); `at` returned
inline uint32_t ee_put_text(uint32_t at, const char* s, size_t room) {
    if (room == 0) return at;
    ee_zero(at, room);
    ee_copy_in(at, s, std::min(std::strlen(s), room - 1));
    return at;
}
inline uint32_t ee_put_text(uint32_t at, const std::string& s, size_t room) { return ee_put_text(at, s.c_str(), room); }

// the C string at EE `at` (at most `max` bytes read)
inline std::string ee_get_text(uint32_t at, size_t max = 0x1000) {
    std::string s;
    char b[64];
    for (size_t n = 0; n < max; n += sizeof b) {
        const size_t k = std::min(sizeof b, max - n);
        ee_copy_out(b, at + static_cast<uint32_t>(n), k);
        const void* z = std::memchr(b, 0, k);
        const size_t len = z != nullptr ? static_cast<size_t>(static_cast<const char*>(z) - b) : k;
        s.append(b, len);
        if (z != nullptr) break;
    }
    return s;
}

// a room of EE memory edited as a host char buffer (snprintf, strncpy and the like): its bytes read in at the start, written
// back when it goes out of scope
class EeTextRoom {
public:
    EeTextRoom(uint32_t at, size_t room) : at_(at), buf_(room) {
        if (room != 0) ee_copy_out(buf_.data(), at, room);
    }
    ~EeTextRoom() {
        if (!buf_.empty()) ee_copy_in(at_, buf_.data(), buf_.size());
    }
    EeTextRoom(const EeTextRoom&) = delete;
    EeTextRoom& operator=(const EeTextRoom&) = delete;
    char* data() { return buf_.data(); }
    // the room written now (before the scope's end: a reader of EE memory follows)
    void flush() {
        if (!buf_.empty()) ee_copy_in(at_, buf_.data(), buf_.size());
    }

private:
    uint32_t at_;
    std::vector<char> buf_;
};

}  // namespace rac1
