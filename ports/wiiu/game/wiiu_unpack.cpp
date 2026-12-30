// wiiu_unpack.cpp: a level's data from its file into the game's memory
//
// Three things the arrival on a planet did on the main thread, the picture still ((2026-12-30), Novalis and Kerwan):
// - the sectors of the disc written into the EE's memory a byte at a time: 360 ms for a level's data, 17 MB, in two of the flight's frames. Here by the
//   word, 256 KB at a time (__wrap__ZN4rac112disc_read_eeEjjj: the engine's is a loop over bytes, the same for all its ports);
// - the level's core unpacked (22 MB, 340-370 ms): done during the flight, from the file read ahead, on the thread that has read it (wiiu_ahead.cpp), and
//   copied to its place when the game asks for it (level_setup.cpp's wad_decompress: the bytes, the size and the scratchpad it leaves are the same);
// - RAC1_WIIU_AHEAD's bit 64: the second one; RAC1_WIIU_DISC_WORDS=0: the first one off.
#include "wiiu_ahead.h"

#include <coreinit/time.h>

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <vector>

#include <formats/level_core.h>
#include <formats/level_file.h>
#include <formats/scene_wad.h>
#include <game/render/mrp_chain.h>
#include <platform/platform.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/kernel/load_prof.h>

namespace rac1 {
namespace {
using Word = std::uint32_t __attribute__((may_alias));
using Pair = double __attribute__((may_alias));  // (two words moved by one register, their bits as they are)

// (a line of the cache made this core's own without reading it: all of it is written next)
inline void claim(void* line) { __asm__ volatile("dcbz 0,%0" : : "b"(line) : "memory"); }

// `words` little-endian words of a file as the words of the EE's memory
void turned(Word* to, const Word* from, std::size_t words) {
    for (; words != 0 && (reinterpret_cast<std::uintptr_t>(to) & 31) != 0; --words) *to++ = __builtin_bswap32(*from++);
    for (; words >= 8; words -= 8, to += 8, from += 8) {
        claim(to);
        for (int k = 0; k < 8; ++k) to[k] = __builtin_bswap32(from[k]);
    }
    for (; words != 0; --words) *to++ = __builtin_bswap32(*from++);
}
// `words` of them already turned
void moved(Word* to, const Word* from, std::size_t words) {
    for (; words != 0 && (reinterpret_cast<std::uintptr_t>(to) & 31) != 0; --words) *to++ = *from++;
    if ((reinterpret_cast<std::uintptr_t>(from) & 7) == 0)
        for (; words >= 8; words -= 8, to += 8, from += 8) {
            claim(to);
            auto* const d = reinterpret_cast<Pair*>(to);
            const auto* const s = reinterpret_cast<const Pair*>(from);
            const double a = s[0], b = s[1], c = s[2], e = s[3];
            d[0] = a, d[1] = b, d[2] = c, d[3] = e;
        }
    for (; words != 0; --words) *to++ = *from++;
}

struct Core {
    std::mutex m;
    std::condition_variable over;
    bool making = false;
    std::unique_ptr<std::uint32_t[]> words;  // (the bytes unpacked, as the EE's words)
    std::size_t size = 0;                    // (in bytes)
    std::uint32_t packed = 0;                // (its block's size, from the block's header)
    std::vector<std::uint32_t> marks;        // (one word of the block in every kilobyte: which block it was)
} g_core;
constexpr std::size_t kMark = 1024;
}  // namespace

// orig: (host) the core of the level whose file is `path` unpacked, on this thread
void wiiu_unpack_ahead(const std::string& path, const std::atomic<bool>& stop) {
    std::size_t n = 0;
    const std::shared_ptr<const std::uint8_t> file = rac::platform::ahead_bytes(path, n);
    if (file == nullptr || stop.load()) return;
    const OSTime t0 = OSGetTime();
    {
        std::scoped_lock lock(g_core.m);
        g_core.words.reset();
        g_core.making = true;
    }
    std::unique_ptr<std::uint32_t[]> words;
    std::vector<std::uint32_t> marks;
    std::size_t size = 0;
    std::uint32_t packed = 0;
    try {
        const std::span<const std::byte> body = level_file_body({reinterpret_cast<const std::byte*>(file.get()), n});
        LevelFileHeader fh;
        if (body.size() >= sizeof fh) {
            std::memcpy(&fh, body.data(), sizeof fh);
            le_fix(fh);
            const auto at = static_cast<std::size_t>(fh.asset_data.offset), k = static_cast<std::size_t>(fh.asset_data.size);
            std::vector<std::uint8_t> bytes;
            if (fh.asset_data.offset >= 0 && fh.asset_data.size > 16 && (at & 3) == 0 && at + k <= body.size() && decompress_wad(body.subspan(at, k), bytes) && !bytes.empty()) {
                const auto* const src = reinterpret_cast<const std::uint8_t*>(body.data()) + at;
                packed = static_cast<std::uint32_t>(src[3]) | static_cast<std::uint32_t>(src[4]) << 8 | static_cast<std::uint32_t>(src[5]) << 16 | static_cast<std::uint32_t>(src[6]) << 24;
                for (std::size_t i = 0; i + 4 <= std::min<std::size_t>(packed, k); i += kMark) {
                    std::uint32_t w;
                    std::memcpy(&w, src + i, 4);
                    marks.push_back(__builtin_bswap32(w));
                }
                size = bytes.size();
                words.reset(new std::uint32_t[(size + 3) / 4]);
                words[(size + 3) / 4 - 1] = 0;
                turned(words.get(), reinterpret_cast<const Word*>(bytes.data()), size / 4);
                std::memcpy(reinterpret_cast<std::uint8_t*>(words.get()) + (size & ~std::size_t{3}), bytes.data() + (size & ~std::size_t{3}), size & 3);  // (the last ones as bytes)
            }
        }
    } catch (const std::exception& e) {  // (no memory: unpacked when it is asked for)
        std::fprintf(stderr, "[load] %s: its core not unpacked ahead: %s\n", path.c_str(), e.what());
        words.reset();
    }
    {
        std::scoped_lock lock(g_core.m);
        g_core.making = false;
        g_core.words = std::move(words), g_core.size = size, g_core.packed = packed, g_core.marks = std::move(marks);
    }
    g_core.over.notify_all();
    if (load_prof_on()) std::printf("[load] %s: %zu KB unpacked ahead in %.0f ms\n", path.c_str(), size >> 10, static_cast<double>(OSTicksToMicroseconds(OSGetTime() - t0)) / 1000.0);
}

// orig: (host) the block at `src` of the EE's memory unpacked to `dst` if it is the one unpacked ahead: its size; -1: it is not
std::int32_t wiiu_unpacked(std::uint32_t src, std::uint32_t dst) {
    std::unique_ptr<std::uint32_t[]> words;
    std::size_t size;
    std::uint32_t packed;
    const OSTime t0 = OSGetTime();
    {
        std::unique_lock lock(g_core.m);
        if (g_core.making) {
            wiiu_ahead_hurry();
            while (g_core.making) g_core.over.wait(lock);
        }
        if (g_core.words == nullptr || (dst & 3) != 0 || (src & 3) != 0) return -1;
        packed = static_cast<std::uint32_t>(ee_read<std::uint8_t>(src + 3)) | static_cast<std::uint32_t>(ee_read<std::uint8_t>(src + 4)) << 8 |
                 static_cast<std::uint32_t>(ee_read<std::uint8_t>(src + 5)) << 16 | static_cast<std::uint32_t>(ee_read<std::uint8_t>(src + 6)) << 24;
        if (packed != g_core.packed || packed < 0x10) return -1;
        for (std::size_t i = 0; i < g_core.marks.size(); ++i)
            if (ee_read<std::uint32_t>(src + static_cast<std::uint32_t>(i * kMark)) != g_core.marks[i]) return -1;
        words = std::move(g_core.words), size = g_core.size;
        g_core.marks.clear();
    }
    void* const to = ee_ram_ptr_range(dst, size, true);
    if (to == nullptr) return -1;
    moved(static_cast<Word*>(to), reinterpret_cast<const Word*>(words.get()), size / 4);
    if ((size & 3) != 0) ee_copy_in(dst + static_cast<std::uint32_t>(size & ~std::size_t{3}), reinterpret_cast<const std::uint8_t*>(words.get()) + (size & ~std::size_t{3}), size & 3);
    // (the scratchpad as the game's own way of reading leaves it: the block goes through its two halves in pieces of 0x2000 bytes, the first two at once, then
    // another each time one is done with)
    const std::uint32_t done = (packed - 0x10) / 0x2000;
    for (std::uint32_t c = done; c < done + 2; ++c)
        for (std::uint32_t q = 0; q < 0x2000; q += 16) ee_write<EeQuad>(0x70000000u + (c & 1) * 0x2000 + q, ee_read<EeQuad>((src + 0x10 + c * 0x2000 + q) & ~15u));
    if (load_prof_on()) std::printf("[load] the level's core, unpacked ahead: %zu KB copied in %.0f ms\n", size >> 10, static_cast<double>(OSTicksToMicroseconds(OSGetTime() - t0)) / 1000.0);
    return static_cast<std::int32_t>(size);
}
}  // namespace rac1

// bool rac1::disc_read_ee(uint32_t ee_dst, uint32_t lba, uint32_t sectors) (--wrap)
extern "C" bool __real__ZN4rac112disc_read_eeEjjj(std::uint32_t ee_dst, std::uint32_t lba, std::uint32_t sectors);
extern "C" bool __wrap__ZN4rac112disc_read_eeEjjj(std::uint32_t ee_dst, std::uint32_t lba, std::uint32_t sectors) {
    using namespace rac1;
    mrp_chain_let_go();  // (what it writes over may be what the last frame's chain names, still being read)
    static const bool on = std::getenv("RAC1_WIIU_DISC_WORDS") == nullptr || std::atoi(std::getenv("RAC1_WIIU_DISC_WORDS")) != 0;
    const std::size_t n = static_cast<std::size_t>(sectors) * 2048;
    if (!on || n == 0 || (ee_dst & 3) != 0 || !ee_is_valid_addr(ee_dst, n)) return __real__ZN4rac112disc_read_eeEjjj(ee_dst, lba, sectors);
    auto* const to = static_cast<std::uint8_t*>(ee_ram_ptr_range(ee_dst, n, true));
    constexpr std::uint32_t kSectors = 128;  // (256 KB: as much as stays in a core's second cache)
    const std::unique_ptr<std::uint32_t[]> some(new std::uint32_t[std::min(sectors, kSectors) * 512]);
    for (std::uint32_t s = 0; s < sectors; s += kSectors) {
        const std::uint32_t k = std::min(kSectors, sectors - s);
        if (!disc_read(lba + s, k, some.get())) return false;
        turned(reinterpret_cast<Word*>(to + static_cast<std::size_t>(s) * 2048), reinterpret_cast<const Word*>(some.get()), static_cast<std::size_t>(k) * 512);
    }
    return true;
}
