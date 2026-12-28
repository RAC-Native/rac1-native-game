// A file read whole into a vector of its size (the Wii U).
#ifndef RAC1_IO_READ_WHOLE_H
#define RAC1_IO_READ_WHOLE_H
#include <rac/platform/platform.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace rac1::io {

// A vector filled through an istreambuf_iterator grows by doubling, a byte at a time: a level's file of 18 MB asked for 32 MB in one piece
// with the 16 MB of the step before still there, and after a while of play no piece of that size was free (2026-12-26). Here one block of
// the file's size, read in pieces of 512 KB (rac::platform::read_at: one call into the card at a time, the music's reads between two).
inline bool read_whole(const std::string& path, std::vector<std::uint8_t>& out) {
    std::FILE* f = rac::platform::open_file(path, "rb");
    if (f == nullptr) return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out.clear();
    out.resize(size > 0 ? static_cast<std::size_t>(size) : 0);
    std::size_t at = 0;
    while (at < out.size()) {
        const std::int64_t got = rac::platform::read_at(f, at, out.data() + at, std::min<std::size_t>(512 * 1024, out.size() - at));
        if (got <= 0) break;
        at += static_cast<std::size_t>(got);
    }
    rac::platform::close_file(f);
    return size >= 0 && at == out.size();
}

}  // namespace rac1::io

#endif  // RAC1_IO_READ_WHOLE_H
