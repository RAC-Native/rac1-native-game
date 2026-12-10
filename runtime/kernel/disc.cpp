#include "io/host_endian.h"
#include "disc.h"

#include "ee_memory.h"
#include "mods.h"

#include <io/asset_paths.h>
#include <platform/platform.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <vector>

namespace rac1 {

namespace {
constexpr uint64_t kSector = 2048;
std::FILE* g_iso = nullptr;
std::string g_iso_path;
std::mutex g_iso_lock;  // (its opening)
std::atomic<int> g_source{-1};  // -1: not decided yet, 0: the files, 1: the image

// ---- The disc's files (assets/disc/, tools/disc_extract.py) ----
// layout.txt: "<first byte (hex)> <size> <offset in the file> <sha1> <path>" per piece, sorted by the first byte, not
// overlapping; the bytes no piece holds are zero. One place maps the disc's bytes to the host's files (files_find):
// the mods folder in front of assets/disc/ changes only which path a piece's file opens (files_load, mods.h).
constexpr const char* kLayoutMagic = "rac1-native disc layout 1";
#if defined(__WIIU__)
// ((2026-11-02) 16 -> 8: after Veldin's three story movies the 16 kept with the game's other files left no handle for Novalis's overlay
// map - the level kept on Veldin's addresses, an exception at its start)
constexpr size_t kOpenFiles = 8;  // the files kept open at once (the oldest closed past that; the Wii U's file system has few handles)
#else
constexpr size_t kOpenFiles = 64;  // the files kept open at once (the oldest closed past that)
#endif

struct DiscPiece {
    uint64_t first = 0, size = 0, file_offset = 0;
    uint32_t file = 0;
};

struct DiscFiles {
    std::string dir;  // the folder the layout's paths are in (assets/disc, or a data disc's assets/disc-<name>)
    bool ok = false;
    std::string error;
    uint64_t image_bytes = 0;
    std::vector<std::filesystem::path> paths;  // per file: where it is on the host
    std::vector<std::string> names;            // per file: its path in the layout
    std::vector<uint64_t> sizes;               // per file: its size in the layout
    std::vector<DiscPiece> pieces;             // by their first byte
    std::mutex lock;                           // (the handles: the game's thread and the audio thread read at once)
    std::vector<std::shared_ptr<std::FILE>> handles;
    std::deque<uint32_t> opened;               // the files open, oldest first
};

// a file of the layout on the host: <dir>/<path> (assets/disc/<path> for the game's disc); on Windows a long one (past
// the old 260 characters) through the \\?\ prefix, which takes it whatever the system's long path setting
std::filesystem::path files_host_path(const std::string& dir, const std::string& rel) {
#if defined(__WIIU__)
    // (the Wii U: toc/'s 1,581 files in one folder made each open scan it on the SD card's FAT - 140-190 ms, a stream's start stalling
    // the game -; there they are spread in sub-folders by the name's first two hex digits, toc/row_1ac4.vag -> toc/1a/row_1ac4.vag:
    // ports/wiiu/tools/sd_disc_layout.py lays the SD card's copy out so)
    if (rel.size() > 10 && rel.compare(0, 8, "toc/row_") == 0) {
        std::string r = rel;
        r.insert(4, rel.substr(8, 2) + "/");
        return std::filesystem::path(dir) / std::filesystem::path(r);
    }
#endif
    std::filesystem::path p = std::filesystem::path(dir) / std::filesystem::path(rel);
#if defined(_WIN32)
    std::error_code ec;
    std::filesystem::path a = std::filesystem::absolute(p, ec);
    if (!ec && a.native().size() >= 240) {
        a.make_preferred();
        return std::filesystem::path(L"\\\\?\\" + a.native());
    }
#endif
    return p;
}

void files_load(DiscFiles& d) {
    const std::string layout = d.dir + "/layout.txt";
    std::ifstream f(layout);
    std::string line;
    if (!f || !std::getline(f, line) || line != kLayoutMagic) {
        d.error = "the disc's files are missing (" + layout + "): the game reads the files the setup extracts from your disc image";
        return;
    }
    std::string word;
    if (!std::getline(f, line) || !(std::istringstream(line) >> word >> d.image_bytes) || word != "image") {
        d.error = layout + " is damaged";
        return;
    }
    std::vector<std::string> names;
    std::unordered_map<std::string, uint32_t> index;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream in(line);
        DiscPiece p;
        std::string sha, path;
        if (!(in >> std::hex >> p.first >> std::dec >> p.size >> p.file_offset >> sha) || !std::getline(in >> std::ws, path) || path.empty()) {
            d.error = layout + " is damaged";
            return;
        }
        const auto [it, added] = index.try_emplace(path, static_cast<uint32_t>(names.size()));  // (a multi-extent file: pieces)
        p.file = it->second;
        if (added) {
            names.push_back(path);
            d.sizes.push_back(0);
        }
        d.sizes[p.file] = std::max(d.sizes[p.file], p.file_offset + p.size);
        if ((!d.pieces.empty() && p.first < d.pieces.back().first + d.pieces.back().size) || p.first + p.size > d.image_bytes) {
            d.error = layout + " is damaged";
            return;
        }
        d.pieces.push_back(p);
    }
    const bool game_disc = d.dir == disc_files_dir();
    for (size_t i = 0; i < names.size(); ++i) {
        // (the mods on: a mod's file of the same path and size read instead, mods.h; the game's disc only, not a data disc's)
        std::filesystem::path p = game_disc ? mods_disc_file(names[i], d.sizes[i]) : std::filesystem::path();
        d.paths.push_back(p.empty() ? files_host_path(d.dir, names[i]) : p);
    }
#if defined(__WIIU__)
    // (the Wii U: a level's hdr_ files read from its one pack, levels/levelNN/hdr.pack, where levels/hdr_packs.txt lists it -
    // ports/wiiu/tools/sd_level_packs.py; a file a mod replaces, or not of the layout's size, read from its own file still)
    if (game_disc) {
        std::ifstream pf(d.dir + "/levels/hdr_packs.txt");
        std::string pl;
        if (pf && std::getline(pf, pl) && pl == "rac1-native hdr packs 1") {
            std::unordered_map<std::string, uint32_t> packs;  // (by level)
            std::vector<std::pair<uint32_t, uint64_t>> to(names.size(), {~0u, 0});  // (a file's pack and offset in it)
            size_t moved = 0;
            while (std::getline(pf, pl)) {
                std::istringstream in(pl);
                std::string a, b;
                uint64_t x = 0, y = 0;
                if (!(in >> a >> b >> x)) continue;
                if (a == "pack") {
                    const std::string rel = "levels/" + b + "/hdr.pack";
                    packs[b] = static_cast<uint32_t>(names.size());
                    names.push_back(rel);
                    d.sizes.push_back(x);
                    d.paths.push_back(files_host_path(d.dir, rel));
                    continue;
                }
                const auto pk = packs.find(a);
                const auto it = index.find("levels/" + a + "/" + b);
                if (!(in >> y) || pk == packs.end() || it == index.end()) continue;
                const uint32_t i = it->second;
                if (d.sizes[i] != y || d.paths[i] != files_host_path(d.dir, names[i])) continue;
                to[i] = {pk->second, x};
                ++moved;
            }
            for (DiscPiece& p : d.pieces)
                if (p.file < to.size() && to[p.file].first != ~0u) {
                    p.file_offset += to[p.file].second;
                    p.file = to[p.file].first;
                }
            std::printf("[disc] %zu levels' hdr_ files in their packs (%zu files)\n", packs.size(), moved);
        }
    }
#endif
    d.names = names;
    d.handles.resize(d.paths.size());
    d.ok = true;
}

DiscFiles& files() {
    static DiscFiles d;
    static std::once_flag once;
    std::call_once(once, [] {
        d.dir = disc_files_dir();
        files_load(d);
    });
    return d;
}

// file `i` of the layout, opened (kept open, up to kOpenFiles); null when it is missing or not the layout's size
std::shared_ptr<std::FILE> files_handle(DiscFiles& d, uint32_t i) {
    std::scoped_lock lock(d.lock);
    if (d.handles[i]) return d.handles[i];
    std::FILE* raw = platform::open_file(d.paths[i], "rb");
    // (no handle left - the file system's limit, below kOpenFiles on some hosts -: the kept ones closed, once, and the open tried again)
    if (raw == nullptr && !d.opened.empty()) {
        for (uint32_t k : d.opened) d.handles[k].reset();
        d.opened.clear();
        raw = platform::open_file(d.paths[i], "rb");
    }
    std::error_code ec;
    if (raw == nullptr || std::filesystem::file_size(d.paths[i], ec) != d.sizes[i]) {
        if (raw != nullptr) platform::close_file(raw);
        static std::vector<bool> said;
        said.resize(d.paths.size());
        if (!said[i]) {
            said[i] = true;
            std::fprintf(stderr, "[disc] %s is %s: run the setup again (./setup.sh, setup.cmd on Windows)\n", d.paths[i].string().c_str(),
                         raw == nullptr ? "missing" : "damaged (not its size)");
        }
        return nullptr;
    }
    d.handles[i] = std::shared_ptr<std::FILE>(raw, [](std::FILE* h) { platform::close_file(h); });
    d.opened.push_back(i);
    if (d.opened.size() > kOpenFiles) {
        d.handles[d.opened.front()].reset();  // (closed once no read still holds it)
        d.opened.pop_front();
    }
    return d.handles[i];
}

// the pieces holding any of the bytes [offset, offset + n): `fn(piece, first byte, last byte + 1)` for each, in order
template <class Fn>
bool files_find(const DiscFiles& d, uint64_t offset, uint64_t n, Fn&& fn) {
    auto it = std::upper_bound(d.pieces.begin(), d.pieces.end(), offset, [](uint64_t v, const DiscPiece& p) { return v < p.first; });
    if (it != d.pieces.begin()) --it;
    for (; it != d.pieces.end() && it->first < offset + n; ++it) {
        const uint64_t a = std::max(offset, it->first), b = std::min(offset + n, it->first + it->size);
        if (a < b && !fn(*it, a, b)) return false;
    }
    return true;
}

bool read_full(std::FILE* f, uint64_t at, char* dst, size_t n) {
    size_t got = 0;
    while (got < n) {
        const int64_t r = platform::read_at(f, at + got, dst + got, n - got);
        if (r <= 0) return false;
        got += static_cast<size_t>(r);
    }
    return true;
}

#if defined(__WIIU__)
// (the Wii U) a level's first file read: its sound banks and voices (levels/levelNN/hdr_*, 30-60 MB) read into memory then, in the
// load - their first reads in play stalled the game at a landing, after a cutscene (40-650 ms on the SD card); the level before's
// dropped (platform::keep_in_memory)
void level_files_kept(const DiscFiles& d, uint32_t file) {
    const std::string& name = d.names[file];
    if (name.compare(0, 12, "levels/level") != 0) return;
    const size_t slash = name.find('/', 7);
    if (slash == std::string::npos) return;
    static std::mutex m;
    static std::string level;
    std::string now;
    {
        std::scoped_lock lock(m);
        if (name.compare(0, slash + 1, level) == 0) return;
        level = name.substr(0, slash + 1);
        now = level;
    }
    std::vector<std::filesystem::path> keep;
    for (size_t i = 0; i < d.names.size() && keep.empty(); ++i)  // (its pack, if it has one)
        if (d.names[i] == now + "hdr.pack") keep.push_back(d.paths[i]);
    const bool packed = !keep.empty();
    for (size_t i = 0; i < d.names.size() && !packed; ++i)
        if (d.names[i].size() > now.size() + 4 && d.names[i].compare(0, now.size(), now) == 0 && d.names[i].compare(now.size(), 4, "hdr_") == 0)
            keep.push_back(d.paths[i]);
    platform::keep_in_memory(0, keep);
}
#endif

bool files_read(DiscFiles& d, uint64_t offset, size_t n, char* dst) {
    if (!d.ok || offset + n > d.image_bytes) return false;
    uint64_t zeroed = offset;  // (what no piece holds, zeroed: the gaps between the pieces, in order - not the whole buffer first, 17 MB
                               // for a level's data.wad, 0.45 s of a load on the Wii U)
    // (testing, RAC1_DISC_SLOWLOG=<ms>: a read slower than that on the log - its file, its size, the open's share)
    static const double slow = std::getenv("RAC1_DISC_SLOWLOG") != nullptr ? std::atof(std::getenv("RAC1_DISC_SLOWLOG")) : -1.0;
    const auto t0 = std::chrono::steady_clock::now();
    double open_ms = 0.0;
    uint32_t last_file = 0;
    const bool ok = files_find(d, offset, n, [&](const DiscPiece& p, uint64_t a, uint64_t b) {
        if (a > zeroed) std::memset(dst + (zeroed - offset), 0, static_cast<size_t>(a - zeroed));
        zeroed = std::max(zeroed, b);
#if defined(__WIIU__)  // (a file kept in memory: no handle opened for it - its open alone 50-100 ms on the SD card)
        if (&d == &files()) level_files_kept(d, p.file);
        if (platform::read_kept(d.paths[p.file], p.file_offset + (a - p.first), dst + (a - offset), static_cast<size_t>(b - a))) return true;
#endif
        const auto o0 = std::chrono::steady_clock::now();
        const std::shared_ptr<std::FILE> f = files_handle(d, p.file);
        if (slow >= 0.0) open_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - o0).count();
        last_file = p.file;
        return f && read_full(f.get(), p.file_offset + (a - p.first), dst + (a - offset), static_cast<size_t>(b - a));
    });
    if (zeroed < offset + n) std::memset(dst + (zeroed - offset), 0, static_cast<size_t>(offset + n - zeroed));
    if (slow >= 0.0) {
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (ms > slow)
            std::fprintf(stderr, "[disc] slow read: %.1f ms (the open %.1f), %zu bytes of %s\n", ms, open_ms, n,
                         last_file < d.paths.size() ? d.paths[last_file].string().c_str() : "?");
    }
    return ok;
}

// ---- The data discs (assets/data-discs.txt, written by the setup's --data-iso) ----
// Each line "<folder> <serial> <region> <version> <boot executable>": another release's disc, extracted into its own
// folder with its own layout.txt (the same tool, the same format). Read at the sectors of its window (disc.h).
struct DataDiscFiles {
    DataDisc disc;
    std::unique_ptr<DiscFiles> files;
};

std::vector<DataDiscFiles>& data_discs() {
    static std::vector<DataDiscFiles> discs;
    static std::once_flag once;
    std::call_once(once, [] {
        std::ifstream f(disc_data_discs_file());
        std::string line;
        while (f && std::getline(f, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            DataDiscFiles e;
            std::istringstream in(line);
            if (!(in >> e.disc.dir >> e.disc.serial >> e.disc.region >> e.disc.version >> e.disc.boot)) {
                std::fprintf(stderr, "[disc] %s: a line not understood: %s\n", disc_data_discs_file(), line.c_str());
                continue;
            }
            e.disc.base = kDataDiscWindow * static_cast<uint32_t>(discs.size() + 1);
            e.files = std::make_unique<DiscFiles>();
            if (e.disc.dir.rfind("assets/", 0) == 0) e.disc.dir = io::asset_path(e.disc.dir.c_str() + 7);  // (the data's root: the setup writes "assets/<folder>")
            e.files->dir = e.disc.dir;
            files_load(*e.files);
            e.disc.ok = e.files->ok && e.files->image_bytes <= uint64_t{kDataDiscWindow} * kSector;
            if (!e.disc.ok)
                std::fprintf(stderr, "[disc] the data disc %s (%s) cannot be read: %s; run the setup again\n", e.disc.serial.c_str(),
                             e.disc.dir.c_str(), e.files->ok ? "too large" : e.files->error.c_str());
            else
                std::printf("[disc] data disc %s (%s %s), sectors from %#x: %s\n", e.disc.serial.c_str(), e.disc.region.c_str(),
                            e.disc.version.c_str(), e.disc.base, e.disc.dir.c_str());
            discs.push_back(std::move(e));
            if (discs.size() + 1 >= (kLevelWindowTop - 15u * kDataDiscWindow) / kDataDiscWindow) break;  // (the windows fill the sector space up to the level windows)
        }
    });
    return discs;
}

// the data disc whose window holds `lba` (past the game's disc), else null; `local` its own sector
DataDiscFiles* data_disc_at(uint32_t lba, uint32_t& local) {
    if (lba < kDataDiscWindow) return nullptr;
    std::vector<DataDiscFiles>& discs = data_discs();
    const size_t k = lba / kDataDiscWindow - 1;
    if (k >= discs.size() || !discs[k].disc.ok) return nullptr;
    local = lba % kDataDiscWindow;
    return &discs[k];
}

// ---- The level windows (disc.h) ----
struct LevelWindow {
    int slot = -1;
    uint32_t base = 0;                         // its sector 0
    std::vector<std::filesystem::path> path;  // the data file, the gameplay file, then the others (its music)
    std::vector<uint32_t> first, sectors;      // their sectors in the window
    std::vector<uint64_t> size;
    std::vector<std::shared_ptr<std::FILE>> handle;
};
std::mutex g_win_lock;
std::vector<LevelWindow> g_windows;
std::atomic<int> g_redirect[19] = {};  // per level: the slot its files are redirected to, + 1 (0: none)

uint32_t level_window_base(int slot) { return kLevelWindowTop - static_cast<uint32_t>(slot - kFirstLevelSlot) * kDataDiscWindow; }

// a level window's sectors [lba, lba + sectors) read (false: none holds them)
bool level_window_read(uint32_t lba, uint32_t sectors, char* dst, bool& found) {
    std::scoped_lock lock(g_win_lock);
    found = false;
    for (LevelWindow& w : g_windows) {
        if (lba < w.base || lba - w.base >= kDataDiscWindow) continue;  // (the top window ends at 2^32: no sum)
        found = true;
        const uint64_t at = uint64_t{lba - w.base} * kSector, n = uint64_t{sectors} * kSector;
        std::memset(dst, 0, static_cast<size_t>(n));
        for (size_t f = 0; f < w.path.size(); ++f) {
            const uint64_t a = uint64_t{w.first[f]} * kSector, b = a + w.size[f];
            const uint64_t lo = std::max(at, a), hi = std::min(at + n, b);
            if (lo >= hi) continue;
            auto& h = w.handle[f];
            if (!h) {
                std::FILE* raw = platform::open_file(w.path[f], "rb");
                if (raw == nullptr) return false;
                h = std::shared_ptr<std::FILE>(raw, [](std::FILE* x) { std::fclose(x); });
            }
            if (!read_full(h.get(), lo - a, dst + (lo - at), static_cast<size_t>(hi - lo))) return false;
        }
        return true;
    }
    return false;
}

// ---- The image ----
bool image_open(const std::string& path) {
    std::scoped_lock lock(g_iso_lock);
    if (g_iso != nullptr) return true;
    g_iso_path = path.empty() ? disc_path() : path;
    g_iso = platform::open_file(g_iso_path, "rb");  // (the Wii U reads it through several handles: platform_wiiu.cpp)
    return g_iso != nullptr;
}

struct DiscLevel {
    int state = 0;  // 0: unknown, 1: valid, -1: missing
    std::array<std::pair<uint32_t, uint32_t>, 4> ranges{};  // (lba, sectors): data, gameplay NTSC, gameplay PAL, occlusion
};
std::mutex g_toc_lock;
std::vector<uint8_t> g_toc;
std::array<DiscLevel, 19> g_levels{};

bool parse_level_header(uint32_t lsn, int want_level, DiscLevel& out) {
    if (lsn == 0) return false;
    uint8_t h[2048];
    if (!disc_read(lsn, 1, h)) return false;
    int32_t lid = 0, hsize = 0;
    lid = le32s(h);
    hsize = le32s(h + 4);
    if (lid != want_level || hsize != 0x2434) return false;
    for (int k = 0; k < 4; ++k) {
        uint32_t o = 0, n = 0;
        o = le32(h + 8 + 8 * k);
        n = le32(h + 12 + 8 * k);
        out.ranges[k] = {o, n};
    }
    out.state = 1;
    return true;
}

DiscLevel g_window_level[4];  // (a redirected level's ranges, per call site's copy: see get_disc_level)

const DiscLevel* get_disc_level(int level) {
    if (level < 0 || level >= 19) return nullptr;
    if (const int slot = g_redirect[static_cast<size_t>(level)].load() - 1; slot >= 0) {  // (a level mod's slot: its window, disc.h)
        uint32_t dl = 0, dn = 0, gl = 0, gn = 0;
        if (!disc_level_window_ranges(slot, dl, dn, gl, gn)) return nullptr;
        static std::atomic<unsigned> next{0};
        DiscLevel& w = g_window_level[next.fetch_add(1) % 4];
        w.state = 1;
        w.ranges = {std::pair<uint32_t, uint32_t>{dl, dn}, {gl, gn}, {gl, gn}, {0u, 0u}};
        return &w;
    }
    std::scoped_lock lock(g_toc_lock);
    DiscLevel& dl = g_levels[static_cast<size_t>(level)];
    if (dl.state != 0) return dl.state > 0 ? &dl : nullptr;
    if (g_toc.empty()) {
        g_toc.resize(6 * 2048);
        int32_t magic = 0, toc_size = 0;
        if (!disc_read(1500, 6, g_toc.data())) {
            g_toc.clear();
            return nullptr;
        }
        magic = le32s(g_toc.data());
        toc_size = le32s(g_toc.data() + 4);
        if (magic != 1 || toc_size < 8 || static_cast<size_t>(toc_size) > g_toc.size()) {
            g_toc.clear();
            dl.state = -1;
            return nullptr;
        }
        g_toc.resize(static_cast<size_t>(toc_size));
    }
    // 0x13a448 - 0x137b80 = 0x28c8: the level table in the disc's table of contents (level_read.cpp)
    const size_t std_ofs = 0x28c8 + static_cast<size_t>(level) * 8;
    if (std_ofs + 4 <= g_toc.size()) {
        uint32_t lsn = 0;
        lsn = le32(g_toc.data() + std_ofs);
        if (parse_level_header(lsn, level, dl)) return &dl;
    }
    for (size_t ofs = 8; ofs + 8 <= g_toc.size(); ofs += 8) {
        uint32_t lsn = 0;
        lsn = le32(g_toc.data() + ofs);
        if (parse_level_header(lsn, level, dl)) return &dl;
    }
    dl.state = -1;
    return nullptr;
}
}  // namespace

std::string disc_path() {
    const char* env = std::getenv("RAC1_ISO");
    if (env != nullptr) return env;
    // the setup's link to the player's image, one name per region (the PAL disc's when it is the one
    // there); where links cannot be made (Windows without the privilege), the image's path written in a
    // text file beside it instead
    const std::string link = io::asset_path("iso/rac1-ntsc-u.iso"), pal_link = io::asset_path("iso/rac1-pal.iso");
    std::error_code ec;
    if (std::filesystem::exists(link, ec) && std::filesystem::exists(pal_link, ec)) {
        // (both discs kept in assets/iso/: the one the disc's files were extracted from, by the image's size that
        // layout.txt records)
        std::ifstream lf(std::string(disc_files_dir()) + "/layout.txt");
        std::string line;
        for (int i = 0; i < 4 && std::getline(lf, line); ++i) {
            if (line.rfind("image ", 0) != 0) continue;
            const auto size = std::strtoull(line.c_str() + 6, nullptr, 10);
            if (size != 0 && std::filesystem::file_size(pal_link, ec) == size) return pal_link;
            break;
        }
        return link;
    }
    if (std::filesystem::exists(link, ec)) return link;
    if (std::filesystem::exists(pal_link, ec)) return pal_link;
    std::ifstream f(disc_path_file());
    std::string p;
    if (f && std::getline(f, p)) {
        while (!p.empty() && (p.back() == '\r' || p.back() == '\n')) p.pop_back();
        if (!p.empty()) return p;
    }
    return link;
}

const char* disc_path_file() {
    static const std::string path = io::asset_path("iso/disc-path.txt");
    return path.c_str();
}

namespace {
// SYSTEM.CNF's BOOT2 file name, read through the ISO9660 root directory ("" when it cannot be read)
std::string read_boot2() {
    auto rd = [](uint32_t lba, uint32_t n) {
        std::vector<uint8_t> b(static_cast<size_t>((n + kSector - 1) / kSector) * kSector);
        if (!disc_read(lba, static_cast<uint32_t>(b.size() / kSector), b.data())) b.clear();
        b.resize(std::min<size_t>(b.size(), n));
        return b;
    };
    std::string out;
    const std::vector<uint8_t> pvd = rd(16, 2048);
    if (pvd.size() == 2048 && std::memcmp(&pvd[1], "CD001", 5) == 0) {
        uint32_t lba = 0, size = 0;
        lba = le32(&pvd[156 + 2]);  // (ISO 9660: both byte orders; the little-endian half)
        size = le32(&pvd[156 + 10]);
        const std::vector<uint8_t> dir = size < 0x10000 ? rd(lba, size) : std::vector<uint8_t>{};
        for (size_t o = 0; o < dir.size();) {
            const uint8_t len = dir[o];
            if (len == 0) {
                o = (o / 2048 + 1) * 2048;
                continue;
            }
            if (o + len > dir.size() || len < 34) break;
            const std::string name(reinterpret_cast<const char*>(&dir[o + 33]), dir[o + 32]);
            if (name.rfind("SYSTEM.CNF", 0) == 0) {
                uint32_t flba = 0, fsize = 0;
                flba = le32(&dir[o + 2]);
                fsize = le32(&dir[o + 10]);
                const std::vector<uint8_t> cnf = fsize < 2048 ? rd(flba, fsize) : std::vector<uint8_t>{};
                const std::string txt(cnf.begin(), cnf.end());
                const size_t b = txt.find("cdrom0:\\");
                if (b != std::string::npos) {
                    const size_t e = txt.find_first_of(";\r\n", b + 8);
                    out = txt.substr(b + 8, e == std::string::npos ? std::string::npos : e - (b + 8));
                }
                break;
            }
            o += len;
        }
    }
    return out;
}
}  // namespace

const std::string& disc_boot_elf() {
    static const std::string name = [] {
        const std::string b = read_boot2();
        if (b.empty()) return std::string("SCUS_971.99");
        if (b != "SCUS_971.99") std::fprintf(stderr, "[disc] the disc boots %s: another region's build\n", b.c_str());
        return b;
    }();
    return name;
}

std::string disc_boot_elf_path() { return io::asset_path("dumps/" + disc_boot_elf()); }

bool disc_other_region() { return disc_boot_elf() != "SCUS_971.99"; }

const char* disc_files_dir() {
#if defined(__WIIU__)  // (the Wii U: a copy on the console's USB storage, ports/wiiu/game/wiiu_usb.cpp)
    static const std::string dir = std::getenv("RAC1_WIIU_DISC_DIR") != nullptr ? std::string(std::getenv("RAC1_WIIU_DISC_DIR")) : io::asset_path("disc");
#else
    static const std::string dir = io::asset_path("disc");
#endif
    return dir.c_str();
}

DiscSource disc_source() {
    int s = g_source.load();
    if (s < 0) {
        // debugging: RAC1_READ_ISO=1 reads the image itself (disc_path()), to compare with the extracted files
        const char* e = std::getenv("RAC1_READ_ISO");
        s = e != nullptr && std::atoi(e) != 0 ? 1 : 0;
        int unset = -1;
        if (!g_source.compare_exchange_strong(unset, s)) s = unset;
    }
    return s != 0 ? DiscSource::Image : DiscSource::Files;
}

bool disc_ready(std::string& why) {
    if (disc_source() == DiscSource::Image) {
        if (image_open("")) return true;
        why = "your disc image was not found (" + disc_path() + "; RAC1_READ_ISO=1 reads the image, not the disc's files).";
        return false;
    }
    const DiscFiles& d = files();
    if (!d.ok) why = d.error + ".";
    return d.ok;
}

bool disc_open(const std::string& path) {
    const bool ok = image_open(path);
    if (ok) g_source.store(1);
    return ok;
}

bool disc_is_open() {
    if (disc_source() == DiscSource::Image) return g_iso != nullptr;
    return files().ok;
}

uint64_t disc_size(DiscSource src) {
    if (src == DiscSource::Files) return files().ok ? files().image_bytes : 0;
    if (!image_open("")) return 0;
    std::error_code ec;
    const uint64_t n = std::filesystem::file_size(g_iso_path, ec);
    return ec ? 0 : n;
}

// a positional read (pread; ReadFile at an offset on Windows), no shared position: the game's thread and the host's
// audio thread (the IOP mirror's stream reader, ADR 0013) read at the same time
bool disc_read_from(DiscSource src, uint32_t lba, uint32_t sectors, void* dst) {
    const size_t n = static_cast<size_t>(sectors) * kSector;
    if (lba >= kLevelWindowTop - 15u * kDataDiscWindow) {  // (a level mod's window: disc.h)
        bool found = false;
        const bool ok = level_window_read(lba, sectors, static_cast<char*>(dst), found);
        if (found && !ok) std::fprintf(stderr, "[disc] a level window's sectors %#x + %u cannot be read\n", lba, sectors);
        if (found) return ok;
    }
    if (lba >= kDataDiscWindow) {  // (a data disc's window: its files, whatever the game's disc is read from)
        uint32_t local = 0;
        DataDiscFiles* dd = data_disc_at(lba, local);
        if (dd == nullptr || uint64_t{local} + sectors > kDataDiscWindow) return false;
        return files_read(*dd->files, uint64_t{local} * kSector, n, static_cast<char*>(dst));
    }
    if (src == DiscSource::Files) return files_read(files(), uint64_t{lba} * kSector, n, static_cast<char*>(dst));
    if (g_iso == nullptr && !image_open("")) return false;
    return read_full(g_iso, uint64_t{lba} * kSector, static_cast<char*>(dst), n);
}

bool disc_read(uint32_t lba, uint32_t sectors, void* dst) {
    // (testing, RAC1_DISC_DELAY_MS=<ms>: each read waits that long first - a slow medium, the Wii U's SD card, on any host)
    static const int delay = std::getenv("RAC1_DISC_DELAY_MS") != nullptr ? std::atoi(std::getenv("RAC1_DISC_DELAY_MS")) : 0;
    if (delay > 0) std::this_thread::sleep_for(std::chrono::milliseconds(delay));
    return disc_read_from(disc_source(), lba, sectors, dst);
}

void disc_close_kept() {
    if (disc_source() != DiscSource::Files) return;
    DiscFiles& d = files();
    std::scoped_lock lock(d.lock);
    for (uint32_t k : d.opened) d.handles[k].reset();
    d.opened.clear();
}

void disc_will_need(uint32_t lba, uint32_t sectors) {
    if (lba >= kDataDiscWindow) return;  // (a data disc's: read when asked)
    const uint64_t offset = uint64_t{lba} * kSector, n = uint64_t{sectors} * kSector;
    if (disc_source() == DiscSource::Image) {
        if (g_iso == nullptr && !image_open("")) return;
        platform::will_need(g_iso, offset, n);
        return;
    }
    DiscFiles& d = files();
    if (!d.ok) return;
    files_find(d, offset, n, [&](const DiscPiece& p, uint64_t a, uint64_t b) {
        if (const std::shared_ptr<std::FILE> f = files_handle(d, p.file)) platform::will_need(f.get(), p.file_offset + (a - p.first), b - a);
        return true;
    });
}

bool disc_read_ee(uint32_t ee_dst, uint32_t lba, uint32_t sectors) {
    std::vector<uint8_t> buf(static_cast<size_t>(sectors) * 2048);
    if (!disc_read(lba, sectors, buf.data())) return false;
    for (size_t i = 0; i < buf.size(); ++i) ee_write<uint8_t>(ee_dst + static_cast<uint32_t>(i), buf[i]);
    return true;
}

const char* disc_data_discs_file() {
    static const std::string path = io::asset_path("data-discs.txt");
    return path.c_str();
}

std::vector<DataDisc> disc_data_discs() {
    std::vector<DataDisc> out;
    for (const DataDiscFiles& e : data_discs()) out.push_back(e.disc);
    return out;
}

const DataDisc* disc_data_disc(const std::string& region) {
    for (const DataDiscFiles& e : data_discs())
        if (e.disc.ok && e.disc.region == region) return &e.disc;
    return nullptr;
}

bool disc_has_level(int level) { return get_disc_level(level) != nullptr; }

bool disc_read_level_wad(int level, std::vector<std::byte>& out) {
    const DiscLevel* lv = get_disc_level(level);
    if (lv == nullptr) return false;
    uint32_t low = UINT32_MAX, high = 0;
    for (const auto& r : lv->ranges) {
        if (r.second == 0) continue;
        low = std::min(low, r.first);
        high = std::max(high, r.first + r.second);
    }
    if (low == UINT32_MAX || high <= low || low == 0) return false;
    const uint32_t adjust = low - 1;  // one header sector in front
    const size_t total_sectors = high - adjust;
    out.assign(total_sectors * 2048, std::byte{0});
    if (!disc_read(low, high - low, out.data() + 2048)) {
        out.clear();
        return false;
    }
    const int32_t hdr_prefix[4] = {0x30, 0, level, 0};
    for (int k = 0; k < 4; ++k) le_store(out.data() + 4 * k, hdr_prefix[k]);
    for (int k = 0; k < 4; ++k) {
        const uint32_t rel_o = lv->ranges[k].second != 0 ? lv->ranges[k].first - adjust : 0;
        const uint32_t rel_n = lv->ranges[k].second;
        le_store(out.data() + 16 + 8 * k, rel_o);
        le_store(out.data() + 20 + 8 * k, rel_n);
    }
    return true;
}

bool disc_read_level_overlay(int level, std::vector<std::byte>& out) {
    const DiscLevel* lv = get_disc_level(level);
    if (lv == nullptr || lv->ranges[0].second == 0) return false;
    const uint32_t data_lba = lv->ranges[0].first, data_sectors = lv->ranges[0].second;
    std::byte head[2048];
    if (!disc_read(data_lba, 1, head)) return false;
    int32_t ovl_off = 0, ovl_size = 0;
    ovl_off = le32s(head);
    ovl_size = le32s(head + 4);
    if (ovl_off < 0 || ovl_size <= 0) return false;
    const uint64_t end = static_cast<uint64_t>(ovl_off) + static_cast<uint64_t>(ovl_size);
    const uint64_t need_sectors = (end + 2047) / 2048;
    if (need_sectors > data_sectors) return false;
    out.resize(static_cast<size_t>(need_sectors) * 2048);
    std::memcpy(out.data(), head, 2048);
    if (need_sectors > 1 && !disc_read(data_lba + 1, static_cast<uint32_t>(need_sectors - 1), out.data() + 2048)) {
        out.clear();
        return false;
    }
    return true;
}

// orig: (none) — enhancement (disc.h)
bool disc_level_window_set(int slot, const std::vector<std::string>& files) {
    if (slot < kFirstLevelSlot || slot >= kFirstLevelSlot + kLevelSlots || files.size() < 2) return false;
    LevelWindow w;
    w.slot = slot;
    w.base = level_window_base(slot);
    uint64_t at = 0;
    for (const std::string& file : files) {
        const std::filesystem::path p(file);
        std::error_code ec;
        const uint64_t size = std::filesystem::file_size(p, ec);
        const uint64_t sectors = (size + kSector - 1) / kSector;
        if (ec || size == 0 || at + sectors > kDataDiscWindow) {
            std::fprintf(stderr, "[disc] level slot %d: %s cannot be read\n", slot, p.string().c_str());
            return false;
        }
        w.path.push_back(p);
        w.size.push_back(size);
        w.first.push_back(static_cast<uint32_t>(at));
        w.sectors.push_back(static_cast<uint32_t>(sectors));
        w.handle.emplace_back();
        at += (sectors + 15) / 16 * 16;
    }
    std::scoped_lock lock(g_win_lock);
    std::erase_if(g_windows, [slot](const LevelWindow& x) { return x.slot == slot; });
    g_windows.push_back(std::move(w));
    std::printf("[disc] level slot %d: its files in the window at sector %#x (data %u sectors, gameplay %u, %zu more files)\n", slot,
                g_windows.back().base, g_windows.back().sectors[0], g_windows.back().sectors[1], g_windows.back().path.size() - 2);
    return true;
}

// orig: (none) — enhancement (disc.h)
bool disc_level_window_file(int slot, size_t file, uint32_t& lba, uint32_t& sectors) {
    std::scoped_lock lock(g_win_lock);
    for (const LevelWindow& w : g_windows) {
        if (w.slot != slot || file >= w.path.size()) continue;
        lba = w.base + w.first[file];
        sectors = w.sectors[file];
        return true;
    }
    return false;
}

// orig: (none) — enhancement (disc.h)
bool disc_level_window_ranges(int slot, uint32_t& data_lba, uint32_t& data_n, uint32_t& gp_lba, uint32_t& gp_n) {
    std::scoped_lock lock(g_win_lock);
    for (const LevelWindow& w : g_windows) {
        if (w.slot != slot) continue;
        data_lba = w.base + w.first[0];
        data_n = w.sectors[0];
        gp_lba = w.base + w.first[1];
        gp_n = w.sectors[1];
        return true;
    }
    return false;
}

// orig: (none) — enhancement (disc.h)
void disc_level_redirect(int level, int slot) {
    if (level < 0 || level >= 19) return;
    if (g_redirect[static_cast<size_t>(level)].exchange(slot + 1) != slot + 1)
        std::printf("[disc] level %d's files: %s\n", level, slot >= 0 ? ("level slot " + std::to_string(slot) + "'s window").c_str() : "the disc's");
}

// orig: (none) — enhancement (disc.h)
int disc_level_redirected(int level) { return level >= 0 && level < 19 ? g_redirect[static_cast<size_t>(level)].load() - 1 : -1; }

}  // namespace rac1
