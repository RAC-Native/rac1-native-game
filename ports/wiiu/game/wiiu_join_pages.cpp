// wiiu_join_pages.cpp: a PC's copy of the level's render assets, made here before this machine joins a game that one hosts
//
// A machine that joins sends the hashes of its memory's pages and is sent the pages that differ. A PC also keeps in the EE's address space, above the
// game's 32 MB, its copy of the level's render assets (runtime/level/level_loader.cpp: the level's core unpacked at host_layout::CORE, its textures
// at TEX_HEAP). None of it is the game's state, and a newer host leaves it out (net_play.cpp serve_member); one up to 0.9.2 sends it all to a
// console, which draws from other files and has none there: 5,600 of the 7,100 pages, 15 MB of 17.6. The console's Wi-Fi carries some 0.6 MB a second
// - half a minute, and such a host gives a newcomer up after 32 s (30/12: 33.0 s, out; 30.3 s, in).
// The copy comes from the level's data on the disc alone, by the loader both have: made here from this machine's own, its pages are the host's already.
// RAC1_WIIU_JOIN_PAGES=0: not made.
#include <coreinit/time.h>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <new>
#include <span>
#include <vector>

#include <formats/level_core.h>
#include <platform/platform.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/level/host_layout.h>
#include <runtime/level/level_loader.h>

namespace rac1 {
// orig: (host) `level`'s render assets where a PC has them, above the game's memory; false: left as it is
bool wiiu_join_pages(uint32_t level) {
    static const bool off = std::getenv("RAC1_WIIU_JOIN_PAGES") != nullptr && std::atoi(std::getenv("RAC1_WIIU_JOIN_PAGES")) == 0;
    static uint32_t laid = ~0u;  // (a repair on the planet this machine joined on, 2 s of reading again otherwise: nothing here writes there since)
    if (!off && level == laid) return true;
    if (off || level >= 19 || disc_source() != DiscSource::Files || disc_level_redirected(static_cast<int>(level)) >= 0) return false;
    if (rac::platform::memory_left() < (96ull << 20)) return false;
    const OSTime t0 = OSGetTime();
    char name[40];
    std::snprintf(name, sizeof name, "levels/level%02u/data.wad", static_cast<unsigned>(level));
    try {
        std::vector<std::byte> wad;
        const std::filesystem::path path = std::filesystem::path(disc_files_dir()) / name;
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        std::FILE* f = ec ? nullptr : rac::platform::open_file(path, "rb");
        if (f == nullptr) return false;
        wad.resize(static_cast<size_t>(size));
        const bool read = rac::platform::read_at(f, 0, wad.data(), wad.size()) == static_cast<std::int64_t>(wad.size());
        rac::platform::close_file(f);
        const OSTime t1 = OSGetTime();
        std::vector<uint8_t> index, data;
        if (!read || !extract_core_from_level_wad(wad, index, data)) return false;
        const auto at = static_cast<uint32_t>(host_layout::CORE), n = static_cast<uint32_t>(index.size());
        if (!ee_is_valid_addr(at, index.size() + data.size())) return false;
        const OSTime t2 = OSGetTime();
        laid = ~0u;
        ee_copy_in(at, index.data(), index.size());
        ee_copy_in(at + n, data.data(), data.size());
        LevelLoader::register_level_textures(wad);
        laid = level;
        std::printf("[net] level %u's assets where a PC has them: %zu KB of its core; read %lld ms, unpacked %lld, laid out %lld\n", static_cast<unsigned>(level),
                    (index.size() + data.size()) >> 10, static_cast<long long>(OSTicksToMilliseconds(t1 - t0)), static_cast<long long>(OSTicksToMilliseconds(t2 - t1)),
                    static_cast<long long>(OSTicksToMilliseconds(OSGetTime() - t2)));
        std::fflush(stdout);
        return true;
    } catch (const std::exception& e) {  // (what is laid out so far is as good as nothing there: it is sent)
        std::fprintf(stderr, "[net] level %u's assets not laid out as a PC's: %s\n", static_cast<unsigned>(level), e.what());
        return false;
    }
}
}  // namespace rac1
