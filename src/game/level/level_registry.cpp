// See level_registry.h.
#include <game/level/level_registry.h>

#include <game/enhance/leveldata.h>
#include <game/enhance/sections.h>
#include <game/bridge/guard.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <utility>

namespace rac1::lvd {

int g_ld_verify = 0;
uint32_t g_ld_gen = 0;

namespace {

// ---- the registries ----
std::unique_ptr<LevelRegistry> g_base;
int g_base_ovl = -1000;               // the overlay translation it was built under (ovl_reloc_level)
constexpr int KEYS = 32;              // leveldata.cpp's g_reg[32]
std::unique_ptr<LevelRegistry> g_twin[KEYS];
uint32_t g_twin_block[KEYS] = {};     // the session heap block lay_out filled
uint32_t g_twin_rails[KEYS] = {};     // its rail table pointer as laid out (another one: a section's, ld_rails_put)

// leveldata.cpp's registry block (its Registry, `R_*`): the objects' words at these offsets, as Veldin's tables are
constexpr uint32_t R_PATHS = 0x000, R_VOLUMES = 0x2c0, R_CAMERAS = 0x300, R_RAILS = 0x308;

bool g_env_read = false;
void read_env() {
    if (g_env_read) return;
    g_env_read = true;
    if (const char* e = std::getenv("RAC1_LD_VERIFY"); e != nullptr) g_ld_verify = std::max(0, std::atoi(e));
}

uint32_t le32(const std::vector<uint8_t>& b, uint32_t off) {
    if (off > b.size() || b.size() - off < 4) return 0;
    return static_cast<uint32_t>(b[off]) | static_cast<uint32_t>(b[off + 1]) << 8 | static_cast<uint32_t>(b[off + 2]) << 16 |
           static_cast<uint32_t>(b[off + 3]) << 24;
}

void fill(LevelRegistry& r, GameplayLevelData&& d) {
    r.has_paths = d.has_paths;
    r.has_volumes = d.has_volumes;
    r.has_cameras = d.has_cameras;
    r.has_rails = d.has_rails;
    for (size_t l = 0; l < 3; ++l) {
        r.has_shapes[l] = d.has_shapes[l];
        r.shapes[l] = std::move(d.shapes[l]);
    }
    r.paths = std::move(d.paths);
    r.path_data_size = d.path_data_size;
    r.volumes = std::move(d.volumes);
    r.cameras.clear();
    for (const LdCamera& c : d.cameras) r.cameras.push_back(Camera{c, 0});
    r.rails = std::move(d.rails);
    r.rail_data_size = d.rail_data_size;
    r.cam_volumes.bytes = std::move(d.cam_volumes);
}

// The zone grid at EE `g` copied, its extent walked as zone_grid_cell walks it (overlay_entry.cpp): the rows, then the masks
// up to the highest index a cell names. Bounded: a grid that does not look like one (a row outside the RAM, more than 2^20
// cells) gives none.
void copy_zone_grid(uint32_t g, ZoneGrid& out) {
    out.bytes.clear();
    const uint32_t ram = ee_game_ram_end();
    if (g == 0 || g >= ram - 16) return;
    const uint32_t nz = lhu(g + 6);
    if (nz > 1024) return;
    uint32_t end = g + 8 + 2 * nz;
    int32_t top = -1;
    uint32_t cells = 0;
    for (uint32_t z = 0; z < nz; ++z) {
        const uint32_t zr = lhu(g + 8 + 2 * z);
        if (zr == 0) continue;
        const uint32_t yr = g + zr * 4;
        if (yr >= ram - 4) return;
        const uint32_t ny = lhu(yr + 2);
        if (ny > 1024 || yr + 4 + 2 * ny >= ram) return;
        end = std::max(end, yr + 4 + 2 * ny);
        for (uint32_t y = 0; y < ny; ++y) {
            const uint32_t yo = lhu(yr + 4 + 2 * y);
            if (yo == 0) continue;
            const uint32_t xr = g + yo * 4;
            if (xr >= ram - 4) return;
            const uint32_t nx = lhu(xr + 2);
            if (nx > 1024 || xr + 4 + 2 * nx >= ram || (cells += nx) > (1u << 20)) return;
            end = std::max(end, xr + 4 + 2 * nx);
            for (uint32_t x = 0; x < nx; ++x) {
                const uint32_t e = lhu(xr + 4 + 2 * x);
                if (e != 0xffff) top = std::max(top, static_cast<int32_t>(e));
            }
        }
    }
    if (top >= 0) {
        const uint32_t masks = g + lwu(g);
        if (masks >= ram || static_cast<uint64_t>(masks) + (static_cast<uint64_t>(top) + 1) * 0x80 > ram) return;
        end = std::max(end, masks + (static_cast<uint32_t>(top) + 1) * 0x80);
    }
    // (EE memory is a byte image, as the file it came from: the bytes copied as they are)
#if defined(__WIIU__)
#if defined(RAC1_EE_WORDS_BE)
    out.bytes.resize(end - g);  // (a big-endian host keeps native words: the bytes put back in the PS2's order)
    ee_copy_out(out.bytes.data(), g, end - g);
#else
    const uint8_t* src = ee_get_ram_base() + g;
    out.bytes.assign(src, src + (end - g));
#endif
#else
    const uint8_t* src = ee_get_ram_base() + g;
    out.bytes.assign(src, src + (end - g));
#endif
}

// ---- the comparison ----
// The EE side of a registry: the addresses of the words that hold each object's pointer and count (Veldin's tables through
// OV() for the engine's, a leveldata.cpp block's for a registry of the open engine)
struct View {
    uint32_t path_table = 0, path_count = 0, path_data = 0;
    uint32_t vol = 0, vol_n = 0;
    uint32_t shape[3] = {}, shape_n[3] = {};
    uint32_t cam = 0, cam_n = 0;
    uint32_t rail = 0, rail_n = 0;
    uint32_t cam_volumes = 0;  // the grid pointer's word (0: not in this view)
    uint32_t zones = 0;        // the zone grid pointer's word (0: not in this view)
    enum class Rails { Exact, Prefix, Skip } rails = Rails::Exact;
};

View engine_view() {
    View v;
    v.path_table = OV(0x001b04b0);
    v.path_count = OV(0x00160104);
    v.path_data = OV(0x00160108);
    v.vol = OV(0x001600e4);
    v.vol_n = OV(0x001600e8);
    v.shape[0] = OV(0x001600ec);
    v.shape_n[0] = OV(0x001600f0);
    v.shape[1] = OV(0x001600f4);
    v.shape_n[1] = OV(0x001600f8);
    v.shape[2] = OV(0x001600fc);
    v.shape_n[2] = OV(0x00160100);
    v.cam = OV(0x0015ef50);
    v.cam_n = OV(0x0015ef54);
    v.rail = OV(0x0015f70c);
    v.rail_n = OV(0x0015f710);
    v.cam_volumes = OV(0x0015ef80);
    v.zones = OV(0x0015f600);
    return v;
}

View block_view(uint32_t b) {
    View v;
    v.path_table = b + R_PATHS;
    v.vol = b + R_VOLUMES;
    v.vol_n = b + R_VOLUMES + 4;
    for (uint32_t l = 0; l < 3; ++l) {
        v.shape[l] = b + R_VOLUMES + 8 + 8 * l;
        v.shape_n[l] = b + R_VOLUMES + 12 + 8 * l;
    }
    v.path_count = b + R_VOLUMES + 0x20;
    v.path_data = b + R_VOLUMES + 0x24;
    v.cam = b + R_CAMERAS;
    v.cam_n = b + R_CAMERAS + 4;
    v.rail = b + R_RAILS;
    v.rail_n = b + R_RAILS + 4;
    return v;
}

// The EE address of table word `k` (level_registry.h's TableWord) in the tables of `v`
uint32_t view_word(const View& v, uint32_t k) {
    if (k < TW_PATH_SLOTS) return v.path_table + 4 * k;
    switch (k) {
    case TW_PATH_COUNT: return v.path_count;
    case TW_PATH_DATA: return v.path_data;
    case TW_VOLUMES: return v.vol;
    case TW_VOLUME_COUNT: return v.vol_n;
    case TW_BOXES: return v.shape[0];
    case TW_BOX_COUNT: return v.shape_n[0];
    case TW_SPHERES: return v.shape[1];
    case TW_SPHERE_COUNT: return v.shape_n[1];
    case TW_CYLINDERS: return v.shape[2];
    case TW_CYLINDER_COUNT: return v.shape_n[2];
    case TW_CAMERAS: return v.cam;
    case TW_CAMERA_COUNT: return v.cam_n;
    case TW_RAILS: return v.rail;
    default: return v.rail_n;
    }
}
// the objects with a pointer and a count: (pointer word, count word), in LevelTables::own's order
constexpr uint32_t kTablePtr[6] = {TW_VOLUMES, TW_BOXES, TW_SPHERES, TW_CYLINDERS, TW_CAMERAS, TW_RAILS};

// ---- the records' EE addresses ----
// The addresses of `r`'s records as the tables of `v` name them now (its build: the load or lay_out has just placed them)
void take_addresses(LevelRegistry& r, const View& v) {
    r.path_ee.assign(r.paths.size(), 0);
    for (size_t i = 0; i < r.paths.size() && i < LD_PATH_MAX; ++i) r.path_ee[i] = lwu(v.path_table + 4 * static_cast<uint32_t>(i));
    const auto run = [](std::vector<uint32_t>& out, size_t n, uint32_t base, uint32_t size) {
        out.assign(n, 0);
        if (base != 0)
            for (size_t i = 0; i < n; ++i) out[i] = base + static_cast<uint32_t>(i) * size;
    };
    run(r.volume_ee, r.volumes.size(), lwu(v.vol), 0x90);
    for (uint32_t l = 0; l < 3; ++l) run(r.shape_ee[l], r.shapes[l].size(), lwu(v.shape[l]), 0x80);
    run(r.camera_ee, r.cameras.size(), lwu(v.cam), 0x20);
    run(r.rail_ee, r.rails.size(), lwu(v.rail), 0x20);
    r.spine_ee.assign(r.rails.size(), 0);
    for (size_t i = 0; i < r.rails.size(); ++i)
        if (r.rail_ee[i] != 0) r.spine_ee[i] = lwu(r.rail_ee[i] + 0x10);
}

// A path's bytes in EE: its count word, 12 bytes, its points
uint32_t path_bytes(const PathSpline& p) { return 0x10 + 0x10 * static_cast<uint32_t>(p.points.size()); }

// A path read from EE at `a` with `points` points (the words as they are: floats by their bits)
PathSpline read_path(uint32_t a, size_t points) {
    PathSpline p;
    p.count = lw(a);
    for (uint32_t k = 0; k < 3; ++k) p.head[k] = lwu(a + 4 + 4 * k);
    p.points.resize(points);
    for (size_t k = 0; k < points; ++k) {
        const uint32_t q = a + 0x10 + 0x10 * static_cast<uint32_t>(k);
        p.points[k] = Vec4f{std::bit_cast<float>(lwu(q)), std::bit_cast<float>(lwu(q + 4)), std::bit_cast<float>(lwu(q + 8)), std::bit_cast<float>(lwu(q + 12))};
    }
    return p;
}
// the number of points a path read from EE gets: its count word, within [0, 4096]
size_t points_of(uint32_t a) { return static_cast<size_t>(std::clamp<int32_t>(lw(a), 0, 4096)); }

// ---- the address index ----
struct Entry {
    uint32_t lo, hi;  // the record's bytes [lo, hi)
    int16_t key;
    RecordKind kind;
    uint8_t list;
    int32_t index;
};
std::vector<Entry> g_index;
bool g_index_dirty = true;
void refresh_current();
// (a record may have moved or gone: the index is rebuilt at the next lookup, the read API's resolved views drop theirs; a
// registry may have gone: the current tables found again)
void index_dirty() {
    g_index_dirty = true;
    ++g_ld_gen;
    refresh_current();
}
std::vector<std::pair<Entry, Entry>> g_overlaps;  // (live records whose bytes overlap: an error the verify reports)
bool g_overlaps_said = true;
IndexStats g_stats;

LevelRegistry* reg_of(int key) {
    if (key == KEY_BASE) return g_base.get();
    return key >= 0 && key < KEYS ? g_twin[key].get() : nullptr;
}

// ---- the current registry (level_registry.h): leveldata.cpp's copies of the tables' words, followed ----
constexpr int KEY_NONE = -3;  // (no registry's: the words of a registry dropped while they were the engine's)
int g_cur = KEY_BASE;          // whose words the engine's tables hold
int g_enter_prev = KEY_NONE;   // whose words ld_enter keeps aside (leveldata.cpp's g_saved), while g_in_enter
bool g_in_enter = false;
int g_take_prev = KEY_NONE;    // whose words ld_engine_take keeps aside (g_taken_saved), while g_taken
int g_take_key = KEY_NONE;     // the registry taken
bool g_taken = false;
const LevelTables* g_cur_tables = nullptr;
uint32_t g_cur_ovl_gen = 0xffffffffu;
TableStats g_tstats;

void refresh_current() {
    const LevelRegistry* r = reg_of(g_cur);
    // (the base's words are the engine's only under the overlay translation it was built under)
    if (r != nullptr && g_cur == KEY_BASE && ovl_reloc_level() != g_base_ovl) r = nullptr;
    g_cur_tables = r != nullptr ? &r->tables : nullptr;
    g_cur_ovl_gen = g_ovl_gen;
}

// registry `key`'s words are in the engine's tables or kept aside by a swap (a write into its block is then lost: the swap's end
// copies the engine's or the kept words over it)
bool swapped_in(int key) { return key == g_cur || (g_in_enter && key == g_enter_prev) || (g_taken && key == g_take_prev); }

// registry `key` dropped: nothing names it any more
void tables_forget(int key) {
    if (g_cur == key) g_cur = KEY_NONE;
    if (g_enter_prev == key) g_enter_prev = KEY_NONE;
    if (g_take_prev == key) g_take_prev = KEY_NONE;
    if (g_take_key == key) g_take_key = KEY_NONE;
}

void rehold_all(LevelRegistry& r);
// the engine's words (registry `from`'s) copied into registry `to`'s block by a swap's end: `to`'s from now on
void carry(int from, int to) {
    if (from == to) return;
    LevelRegistry* t = reg_of(to);
    if (t == nullptr) return;
    ++g_tstats.realigned;
    if (const LevelRegistry* f = reg_of(from); f != nullptr) {
        t->tables.word = f->tables.word;
        rehold_all(*t);
    } else {
        t->tables.held_bits = {};  // (the words of a registry gone: not known)
    }
}

// the sound emitter records the count 0x13f2e0 and the pointer 0x13f2e4 name, copied from EE (a BridgeScope: the census counts
// the copy apart from the game's readers)
void take_emitters(LevelRegistry& r) {
    const BridgeScope bridge;
    r.emitters.clear();
    r.emitter_ee.clear();
    const int32_t n = lw(0x0013f2e0);
    const uint32_t p = lwu(0x0013f2e4);
    if (n <= 0 || n > 0x1000 || p == 0 || !ee_is_valid_addr(p, static_cast<uint32_t>(n) * 0x90)) return;
    r.emitters.resize(static_cast<size_t>(n));
    r.emitter_ee.resize(static_cast<size_t>(n));
    for (int32_t i = 0; i < n; ++i) {
        const uint32_t a = p + static_cast<uint32_t>(i) * 0x90;
        r.emitter_ee[static_cast<size_t>(i)] = a;
        std::memcpy(r.emitters[static_cast<size_t>(i)].word, ee_ram_ptr(a), 0x90);
    }
}

void index_add(std::vector<Entry>& out, const LevelRegistry& r) {
    const auto put = [&](uint32_t ee, uint32_t size, RecordKind k, uint32_t list, size_t i) {
        if (ee != 0 && size != 0) out.push_back(Entry{ee, ee + size, static_cast<int16_t>(r.key), k, static_cast<uint8_t>(list), static_cast<int32_t>(i)});
    };
    for (size_t i = 0; i < r.paths.size() && i < r.path_ee.size(); ++i) put(r.path_ee[i], path_bytes(r.paths[i]), RecordKind::PATH, 0, i);
    for (size_t i = 0; i < r.volumes.size() && i < r.volume_ee.size(); ++i) put(r.volume_ee[i], 0x90, RecordKind::VOLUME, 0, i);
    for (uint32_t l = 0; l < 3; ++l)
        for (size_t i = 0; i < r.shapes[l].size() && i < r.shape_ee[l].size(); ++i) put(r.shape_ee[l][i], 0x80, RecordKind::SHAPE, l, i);
    for (size_t i = 0; i < r.cameras.size() && i < r.camera_ee.size(); ++i) put(r.camera_ee[i], 0x20, RecordKind::CAMERA, 0, i);
    for (size_t i = 0; i < r.rails.size() && i < r.rail_ee.size(); ++i) put(r.rail_ee[i], 0x20, RecordKind::RAIL, 0, i);
    for (size_t i = 0; i < r.rails.size() && i < r.spine_ee.size(); ++i) put(r.spine_ee[i], path_bytes(r.rails[i].spine), RecordKind::SPINE, 0, i);
    for (size_t i = 0; i < r.emitters.size() && i < r.emitter_ee.size(); ++i) put(r.emitter_ee[i], 0x90, RecordKind::EMITTER, 0, i);
    for (const LevelRegistry::AddedPath& a : r.added) {
        if (a.ee != 0) out.push_back(Entry{a.ee, a.ee + path_bytes(a.path), static_cast<int16_t>(r.key), RecordKind::ADDED_PATH, 0, a.slot});
    }
}

void index_rebuild() {
    g_index.clear();
    if (g_base != nullptr) index_add(g_index, *g_base);
    for (int k = 0; k < KEYS; ++k)
        if (g_twin[k] != nullptr) index_add(g_index, *g_twin[k]);
    std::sort(g_index.begin(), g_index.end(), [](const Entry& a, const Entry& b) { return a.lo != b.lo ? a.lo < b.lo : a.hi < b.hi; });
    g_overlaps.clear();
    size_t far = 0;
    for (size_t k = 1; k < g_index.size(); ++k) {
        if (g_index[k].lo < g_index[far].hi) g_overlaps.emplace_back(g_index[far], g_index[k]);
        if (g_index[k].hi > g_index[far].hi) far = k;
    }
    g_overlaps_said = g_overlaps.empty();
    g_index_dirty = false;
    ++g_stats.rebuilds;
}

const Entry* index_find(uint32_t a) {
    if (g_index_dirty) index_rebuild();
    const auto it = std::upper_bound(g_index.begin(), g_index.end(), a, [](uint32_t x, const Entry& e) { return x < e.lo; });
    if (it == g_index.begin()) return nullptr;
    const Entry& e = *(it - 1);
    return a < e.hi ? &e : nullptr;
}

// ---- the native slot of a record's word ----
void* path_slot(PathSpline& p, uint32_t o) {
    if (o == 0) return &p.count;
    if (o < 0x10) return &p.head[(o - 4) / 4];
    const size_t k = (o - 0x10) / 0x10;
    if (k >= p.points.size()) return nullptr;
    switch ((o - 0x10) & 0xc) {
    case 0: return &p.points[k].x;
    case 4: return &p.points[k].y;
    case 8: return &p.points[k].z;
    default: return &p.points[k].w;
    }
}
void* shape_slot(Shape& s, uint32_t o) { return o < 0x40 ? static_cast<void*>(&s.matrix[o / 4]) : o < 0x80 ? static_cast<void*>(&s.to_unit[(o - 0x40) / 4]) : nullptr; }

// ---- the tables' words ----
// object j's (LevelTables::own's order) records: in the gameplay file or not, their number, the first one's EE address (0 none)
struct ObjRecords {
    bool has = false;
    size_t n = 0;
    uint32_t first = 0;
};
ObjRecords object_records(const LevelRegistry& r, int j) {
    const auto first = [](const std::vector<uint32_t>& ee) { return ee.empty() ? 0u : ee[0]; };
    switch (j) {
    case 0: return {r.has_volumes, r.volumes.size(), first(r.volume_ee)};
    case 1: case 2: case 3: return {r.has_shapes[static_cast<size_t>(j - 1)], r.shapes[static_cast<size_t>(j - 1)].size(), first(r.shape_ee[static_cast<size_t>(j - 1)])};
    case 4: return {r.has_cameras, r.cameras.size(), first(r.camera_ee)};
    default: return {r.has_rails, r.rails.size(), first(r.rail_ee)};
    }
}

// whether word `k` of `r`'s tables is held (level_registry.h's LevelTables), from its records as they are now
void rehold(LevelRegistry& r, uint32_t k) {
    LevelTables& t = r.tables;
    const uint32_t w = t.word[k];
    if (k < TW_PATH_SLOTS) {
        bool h = w == 0;
        if (!h) {
            const Entry* e = index_find(w);
            h = e != nullptr && e->lo == w && (e->kind == RecordKind::PATH || e->kind == RecordKind::ADDED_PATH);
        }
        t.hold(k, h);
        return;
    }
    if (k == TW_PATH_COUNT) {
        t.hold(k, r.has_paths && static_cast<uint64_t>(w) == r.paths.size());
        return;
    }
    if (k == TW_PATH_DATA) {
        t.hold(k, r.has_paths);
        return;
    }
    const int j = static_cast<int>(k - TW_VOLUMES) / 2;
    const uint32_t pk = kTablePtr[j], p = t.word[pk];
    const ObjRecords o = object_records(r, j);
    const bool ptr = o.has && p == t.own[static_cast<size_t>(j)] && (o.n == 0 || o.first == p);
    t.hold(pk, ptr);
    t.hold(pk + 1, ptr && static_cast<uint64_t>(t.word[pk + 1]) == o.n);
}
void rehold_all(LevelRegistry& r) {
    for (uint32_t k = 0; k <= TW_PATH_DATA; ++k) rehold(r, k);
    for (const uint32_t pk : kTablePtr) rehold(r, pk);
}
// `r`'s tables' words taken from the tables of `v` (its build, the pull); `rails`: its rail table is its own there (else the rails'
// pointer its load wrote is kept: a section's table is in its place)
void take_words(LevelRegistry& r, const View& v, bool rails) {
    LevelTables& t = r.tables;
    for (uint32_t k = 0; k < TW_N; ++k) t.word[k] = lwu(view_word(v, k));
    for (int j = 0; j < 6; ++j) {
        if (j == 5 && !rails) continue;
        t.own[static_cast<size_t>(j)] = object_records(r, j).has ? t.word[kTablePtr[j]] : 0u;
    }
}

// A difference's handler (the comparison only reports: no native slot changes)
using Sink = void (*)(void* ctx, const RegistryDiff& d);

class Comparer {
public:
    Comparer(Sink sink, void* ctx, size_t max) : sink_(sink), ctx_(ctx), max_(max) {}
    size_t found() const { return found_; }
    bool full() const { return found_ >= max_; }

    // one word: the native slot (a float, a signed or unsigned word) against the EE word at `a`
    template <class T>
    void word(const char* obj, int32_t idx, uint32_t off, const T& slot, uint32_t a) {
        const uint32_t ee = lwu(a);
        const uint32_t nat = std::bit_cast<uint32_t>(slot);
        if (nat != ee) diff(obj, idx, off, nat, ee, a);
    }
    void value(const char* obj, int32_t idx, uint32_t off, uint32_t nat, uint32_t ee) {
        if (nat != ee) diff(obj, idx, off, nat, ee);
    }
    // a little-endian byte image (a grid) against EE from `a`
    void bytes(const char* obj, const std::vector<uint8_t>& b, uint32_t a) {
        const uint32_t n = static_cast<uint32_t>(b.size());
        for (uint32_t off = 0; off + 4 <= n && !full(); off += 4) {
            const uint32_t ee = lwu(a + off), nat = le32(b, off);
            if (nat != ee) diff(obj, -1, off, nat, ee);
        }
        for (uint32_t off = n & ~3u; off < n && !full(); ++off) {
            const uint32_t ee = lbu(a + off);
            if (b[off] != ee) diff(obj, -1, off, b[off], ee);
        }
    }
    void path(const char* obj, int32_t idx, PathSpline& p, uint32_t a) {
        word(obj, idx, 0, p.count, a);
        for (uint32_t k = 0; k < 3; ++k) word(obj, idx, 4 + 4 * k, p.head[k], a + 4 + 4 * k);
        for (size_t k = 0; k < p.points.size() && !full(); ++k) {
            const uint32_t q = a + 0x10 + 0x10 * static_cast<uint32_t>(k), o = 0x10 + 0x10 * static_cast<uint32_t>(k);
            word(obj, idx, o, p.points[k].x, q);
            word(obj, idx, o + 4, p.points[k].y, q + 4);
            word(obj, idx, o + 8, p.points[k].z, q + 8);
            word(obj, idx, o + 0xc, p.points[k].w, q + 0xc);
        }
    }
    void shape(const char* obj, int32_t idx, Shape& s, uint32_t a) {
        for (uint32_t k = 0; k < 16; ++k) word(obj, idx, 4 * k, s.matrix[k], a + 4 * k);
        for (uint32_t k = 0; k < 16; ++k) word(obj, idx, 0x40 + 4 * k, s.to_unit[k], a + 0x40 + 4 * k);
    }
    // a table's word `a` (a path's entry, a list's pointer, a rail's spine word): it must name the first byte of a live record
    // of kind `k` (or `k2`) in the index; none: a difference (native the record found or 0, EE the word), counted unresolved
    void resolve(const char* obj, int32_t idx, uint32_t off, uint32_t a, RecordKind k, RecordKind k2 = RecordKind::NONE) {
        if (a == 0) return;
        ++resolved_;
        const RecordRef rr = record_at(a);
        if (rr && rr.offset == 0 && (rr.kind == k || rr.kind == k2)) return;
        ++unresolved_;
        diff(obj, idx, off, rr ? rr.ee : 0u, a);
    }
    uint64_t resolved() const { return resolved_; }
    uint64_t unresolved() const { return unresolved_; }

private:
    void diff(const char* obj, int32_t idx, uint32_t off, uint32_t nat, uint32_t ee, uint32_t addr = 0) {
        const RegistryDiff d{obj, idx, off, nat, ee, addr};
        if (sink_ != nullptr) sink_(ctx_, d);
        ++found_;
    }
    Sink sink_;
    void* ctx_;
    size_t max_;
    size_t found_ = 0;
    uint64_t resolved_ = 0, unresolved_ = 0;
};

// The registry `r` against the EE tables of `v`: its counts against the tables' count words, each table word against the index
// (it names a live record at that address), each record against EE at its own address, the added paths against their table
// slots and EE
void compare_view(LevelRegistry& r, const View& v, Comparer& c) {
    const auto at = [](const std::vector<uint32_t>& ee, size_t i) { return i < ee.size() ? ee[i] : 0u; };
    if (r.has_paths) {
        const uint32_t n = static_cast<uint32_t>(r.paths.size());
        c.value("path count", -1, 0, n, lwu(v.path_count));
        const uint32_t data = lwu(v.path_data);
        for (uint32_t i = 0; i < n && i < LD_PATH_MAX && !c.full(); ++i) {
            const uint32_t a = lwu(v.path_table + 4 * i);
            c.value("path table", static_cast<int32_t>(i), 0, r.paths[i].offset, a - data);
            c.resolve("path table (no record)", static_cast<int32_t>(i), 0, a, RecordKind::PATH, RecordKind::ADDED_PATH);
            if (const uint32_t e = at(r.path_ee, i); e != 0) c.path("path", static_cast<int32_t>(i), r.paths[i], e);
        }
    }
    for (LevelRegistry::AddedPath& a : r.added) {
        if (c.full()) break;
        if (a.slot >= 0 && a.slot < static_cast<int32_t>(LD_PATH_MAX)) c.value("added path table", a.slot, 0, a.ee, lwu(v.path_table + 4 * static_cast<uint32_t>(a.slot)));
        c.path("added path", a.slot, a.path, a.ee);
    }
    if (r.has_volumes) {
        c.value("volume count", -1, 0, static_cast<uint32_t>(r.volumes.size()), lwu(v.vol_n));
        if (!r.volumes.empty()) c.resolve("volume table (no record)", -1, 0, lwu(v.vol), RecordKind::VOLUME);
        for (size_t i = 0; i < r.volumes.size() && !c.full(); ++i) {
            const uint32_t a = at(r.volume_ee, i);
            if (a == 0) continue;
            c.shape("volume", static_cast<int32_t>(i), r.volumes[i].shape, a);
            for (uint32_t k = 0; k < 4; ++k) c.word("volume", static_cast<int32_t>(i), 0x80 + 4 * k, r.volumes[i].tail[k], a + 0x80 + 4 * k);
        }
    }
    static const char* const kShape[3] = {"box", "sphere", "cylinder"};
    static const char* const kShapeN[3] = {"box count", "sphere count", "cylinder count"};
    static const char* const kShapeT[3] = {"box table (no record)", "sphere table (no record)", "cylinder table (no record)"};
    for (size_t l = 0; l < 3; ++l) {
        if (!r.has_shapes[l]) continue;
        c.value(kShapeN[l], -1, 0, static_cast<uint32_t>(r.shapes[l].size()), lwu(v.shape_n[l]));
        if (!r.shapes[l].empty()) c.resolve(kShapeT[l], -1, 0, lwu(v.shape[l]), RecordKind::SHAPE);
        for (size_t i = 0; i < r.shapes[l].size() && !c.full(); ++i)
            if (const uint32_t a = at(r.shape_ee[l], i); a != 0) c.shape(kShape[l], static_cast<int32_t>(i), r.shapes[l][i], a);
    }
    if (r.has_cameras) {
        c.value("camera count", -1, 0, static_cast<uint32_t>(r.cameras.size()), lwu(v.cam_n));
        if (!r.cameras.empty()) c.resolve("camera table (no record)", -1, 0, lwu(v.cam), RecordKind::CAMERA);
        for (size_t i = 0; i < r.cameras.size() && !c.full(); ++i) {
            const uint32_t a = at(r.camera_ee, i);
            if (a == 0) continue;
            const int32_t idx = static_cast<int32_t>(i);
            LdCamera& p = r.cameras[i].placement;
            for (uint32_t k = 0; k < 3; ++k) c.word("camera", idx, 4 * k, p.position[k], a + 4 * k);
            c.word("camera", idx, 0xc, p.type, a + 0xc);
            for (uint32_t k = 0; k < 3; ++k) c.word("camera", idx, 0x10 + 4 * k, p.rotation[k], a + 0x10 + 4 * k);
            c.word("camera", idx, 0x1c, r.cameras[i].pvars, a + 0x1c);
        }
    }
    if (r.has_rails) {
        const uint32_t n = static_cast<uint32_t>(r.rails.size()), ee_n = lwu(v.rail_n);
        // (the counts and the table's pointer: a section's table is its own, Prefix holds the level's rails first, as copies)
        if (v.rails == View::Rails::Exact || (v.rails == View::Rails::Prefix && ee_n < n)) c.value("rail count", -1, 0, n, ee_n);
        if (v.rails == View::Rails::Exact && n != 0) c.resolve("rail table (no record)", -1, 0, lwu(v.rail), RecordKind::RAIL);
        for (uint32_t i = 0; i < n && !c.full(); ++i) {
            const uint32_t a = at(r.rail_ee, i);
            if (a == 0) continue;
            const int32_t idx = static_cast<int32_t>(i);
            Rail& rl = r.rails[i];
            for (uint32_t k = 0; k < 3; ++k) c.word("rail", idx, 4 * k, rl.centre[k], a + 4 * k);
            c.word("rail", idx, 0xc, rl.radius, a + 0xc);
            c.word("rail", idx, 0x14, rl.loop, a + 0x14);
            const uint32_t s = lwu(a + 0x10);
            c.value("rail spine word", idx, 0x10, at(r.spine_ee, i), s);
            c.resolve("rail spine word (no record)", idx, 0x10, s, RecordKind::SPINE);
            if (const uint32_t e = at(r.spine_ee, i); e != 0) c.path("rail spine", idx, rl.spine, e);
        }
    }
    if (v.cam_volumes != 0 && !r.cam_volumes.empty() && !c.full()) {
        if (const uint32_t g = lwu(v.cam_volumes); g != 0) c.bytes("camera-volume grid", r.cam_volumes.bytes, g);
    }
    if (v.zones != 0 && !r.zones.empty() && !c.full()) {
        if (const uint32_t g = lwu(v.zones); g != 0) c.bytes("zone grid", r.zones.bytes, g);
    }
    // the tables' words (what the facade's lookups answer with RAC1_LD_READ=native), held or not, against their EE words (the
    // rails' pair only where the rail table is the registry's own view's)
    for (uint32_t k = 0; k < TW_N && !c.full(); ++k) {
        if ((k == TW_RAILS || k == TW_RAIL_COUNT) && v.rails != View::Rails::Exact) continue;
        c.word("table word", static_cast<int32_t>(k), 0, r.tables.word[k], view_word(v, k));
    }
}

// ---- the verify's log ----
struct Log {
    std::set<std::string> said;        // (object, index) whose first difference was logged
    uint64_t passes = 0, diffs = 0;
    uint64_t resolved = 0, unresolved = 0;  // table words looked up in the index, those naming no record
    bool as_engine = false;  // (a world's: compared as the engine's tables once)
};
Log g_log[KEYS + 1];  // [KEYS] the base's
uint64_t g_frame = 0;
bool g_at_build = false;  // (the comparison at a registry's build, not a frame's)

std::string when() {
    return g_at_build ? std::string("at its build") : "frame " + std::to_string(g_frame);
}

const char* key_name(int key, char* buf, size_t n) {
    if (key == KEY_BASE) return "base";
    std::snprintf(buf, n, "open-engine registry %d", key);
    return buf;
}

struct SinkCtx {
    int key;
    int level;
    Log* log;
};

std::string hex8(uint32_t a) {
    char b[12];
    std::snprintf(b, sizeof b, "%08x", a);
    return b;
}

void verify_sink(void* p, const RegistryDiff& d) {
    SinkCtx& s = *static_cast<SinkCtx*>(p);
    char kb[32];
    ++s.log->diffs;
    const std::string id = d.object + " " + std::to_string(d.index);
    if (s.log->said.insert(id).second)
        std::printf("[ld-verify] DIFFERENCE level %d %s: %s%s (%s)\n", s.level, key_name(s.key, kb, sizeof kb), d.text().c_str(),
                    d.addr != 0 ? (" at " + hex8(d.addr)).c_str() : "", when().c_str());
}

void verify(LevelRegistry& r, const View& v, int key, bool at_build) {
    Log& log = g_log[key == KEY_BASE ? KEYS : key];
    g_at_build = at_build;
    SinkCtx ctx{key, r.level, &log};
    Comparer c(verify_sink, &ctx, 1u << 30);
    compare_view(r, v, c);
    ++log.passes;
    log.resolved += c.resolved();
    log.unresolved += c.unresolved();
    // (two live records over the same bytes: reported once per rebuild of the index)
    if (!g_overlaps_said) {
        g_overlaps_said = true;
        for (size_t k = 0; k < g_overlaps.size(); ++k) {
            ++log.diffs;
            const Entry &a = g_overlaps[k].first, &b = g_overlaps[k].second;
            if (k < 16)
                std::printf("[ld-verify] DIFFERENCE level %d: overlapping records: %s %d of registry %d [%08x, %08x) and %s %d of registry %d [%08x, %08x) (%s)\n", r.level,
                            record_kind_name(a.kind, a.list), a.index, a.key, a.lo, a.hi, record_kind_name(b.kind, b.list), b.index, b.key, b.lo, b.hi, when().c_str());
        }
    }
}

void summary(int key, const LevelRegistry& r) {
    Log& log = g_log[key == KEY_BASE ? KEYS : key];
    if (log.passes != 0) {
        if (g_index_dirty) index_rebuild();
        char kb[32];
        size_t own = 0;
        for (const Entry& e : g_index) own += e.key == key ? 1u : 0u;
        std::printf("[ld-verify] level %d %s: %llu comparisons, %llu differing words; index: %zu records here, %zu in all, "
                    "%zu overlapping pairs, %llu table words looked up, %llu naming no record; all lookups %llu, misses %llu; the write facade %llu words, %llu with no "
                    "record, %llu not held\n",
                    r.level, key_name(key, kb, sizeof kb), static_cast<unsigned long long>(log.passes), static_cast<unsigned long long>(log.diffs), own, g_index.size(),
                    g_overlaps.size(), static_cast<unsigned long long>(log.resolved),
                    static_cast<unsigned long long>(log.unresolved), static_cast<unsigned long long>(g_stats.lookups), static_cast<unsigned long long>(g_stats.misses),
                    static_cast<unsigned long long>(g_stats.writes), static_cast<unsigned long long>(g_stats.write_misses), static_cast<unsigned long long>(g_stats.write_unheld));
    }
    log = Log{};
}

void report_build(const LevelRegistry& r, int key, double us, const std::string& error) {
    if (g_ld_verify <= 0 && std::getenv("RAC1_LOAD_PROF") == nullptr) return;
    char kb[32];
    std::printf("[ld] level %d's native registry (%s): %zu paths, %zu volumes, %zu / %zu / %zu shapes, %zu cameras, %zu rails, grids %zu + %zu bytes; %zu KB of host "
                "memory, built in %.0f us%s%s\n",
                r.level, key_name(key, kb, sizeof kb), r.paths.size(), r.volumes.size(), r.shapes[0].size(), r.shapes[1].size(), r.shapes[2].size(), r.cameras.size(),
                r.rails.size(), r.cam_volumes.bytes.size(), r.zones.bytes.size(), r.host_bytes() >> 10, us, error.empty() ? "" : "; ", error.c_str());
}

// the base's tables are the engine's now: its level's overlay, its level
bool base_current() { return g_base != nullptr && ovl_reloc_level() == g_base_ovl && lw(0x0015ed84) == g_base->level; }

void drop_gone_twins() {
    for (int k = 0; k < KEYS; ++k)
        if (g_twin[k] != nullptr && !ld_registry_has(k)) {
            summary(k, *g_twin[k]);
            g_twin[k].reset();
            g_twin_block[k] = 0;
            tables_forget(k);
            index_dirty();
        }
}

}  // namespace

// ---- the grids' lookups ----
// orig: (host) see level_registry.h
uint32_t CamVolumeGrid::word(uint32_t off) const { return le32(bytes, off); }
// orig: (host) see level_registry.h
float CamVolumeGrid::f32(uint32_t off) const { return std::bit_cast<float>(word(off)); }
// orig: (host) see level_registry.h
uint32_t ZoneGrid::half(uint32_t off) const {
    if (off > bytes.size() || bytes.size() - off < 2) return 0;
    return static_cast<uint32_t>(bytes[off]) | static_cast<uint32_t>(bytes[off + 1]) << 8;
}
// orig: (host) see level_registry.h
uint32_t ZoneGrid::word(uint32_t off) const { return le32(bytes, off); }
// orig: (host) see level_registry.h (zone_grid_cell 0x1f7278's walk)
uint32_t ZoneGrid::cell_mask(int32_t x, int32_t y, int32_t z) const {
    if (bytes.empty()) return 0;
    z -= static_cast<int32_t>(half(4));
    if (z < 0 || !(z < static_cast<int32_t>(half(6)))) return 0;
    const uint32_t zr = half(8 + static_cast<uint32_t>(z) * 2);
    if (zr == 0) return 0;
    const uint32_t yr = zr * 4;
    y -= static_cast<int32_t>(half(yr));
    if (y < 0 || !(y < static_cast<int32_t>(half(yr + 2)))) return 0;
    const uint32_t yo = half(yr + 4 + static_cast<uint32_t>(y) * 2);
    if (yo == 0) return 0;
    const uint32_t xr = yo * 4;
    x -= static_cast<int32_t>(half(xr));
    if (x < 0 || !(x < static_cast<int32_t>(half(xr + 2)))) return 0;
    const uint32_t e = half(xr + 4 + static_cast<uint32_t>(x) * 2);
    return e == 0xffff ? 0u : word(0) + e * 0x80;
}

// orig: (host) see level_registry.h
size_t LevelRegistry::host_bytes() const {
    size_t n = sizeof *this;
    const auto path = [](const PathSpline& p) { return p.points.capacity() * sizeof(Vec4f); };
    n += paths.capacity() * sizeof(PathSpline);
    for (const PathSpline& p : paths) n += path(p);
    n += volumes.capacity() * sizeof(Volume);
    for (const auto& l : shapes) n += l.capacity() * sizeof(Shape);
    n += cameras.capacity() * sizeof(Camera);
    n += rails.capacity() * sizeof(Rail);
    for (const Rail& r : rails) n += path(r.spine);
    n += cam_volumes.bytes.capacity() + zones.bytes.capacity();
    n += emitters.capacity() * sizeof(Emitter) + emitter_ee.capacity() * sizeof(uint32_t);
    return n;
}

// orig: (host) see level_registry.h
std::string RegistryDiff::text() const {
    char b[160];
    std::snprintf(b, sizeof b, "%s %d +0x%x: native %08x, EE %08x", object.c_str(), index, offset, native, ee);
    return b;
}

// orig: (host) see level_registry.h
const LevelRegistry* registry_base() { return g_base.get(); }

// orig: (host) see level_registry.h
const LevelRegistry* registry_of(int key) { return key >= 0 && key < KEYS ? g_twin[key].get() : nullptr; }

// ---- the current registry ----
// orig: (host) see level_registry.h
const LevelTables* registry_tables_current() {
    if (g_cur_ovl_gen != g_ovl_gen) refresh_current();
    return g_cur_tables;
}
// orig: (host) see level_registry.h
const LevelTables* registry_tables_of(int key) {
    const LevelRegistry* r = reg_of(key);
    return r != nullptr ? &r->tables : nullptr;
}
// orig: (host) see level_registry.h
const LevelTables* registry_tables_at(int level, uint32_t a, uint32_t k) {
    if (k >= TW_N) return nullptr;
    if (const LevelRegistry* r = reg_of(level); r != nullptr && level >= 0 && level < KEYS && g_twin_block[level] != 0 && a == view_word(block_view(g_twin_block[level]), k))
        return &r->tables;
    if (a == view_word(engine_view(), k)) return registry_tables_current();
    return nullptr;
}
// orig: (host) see level_registry.h
void registry_tables_enter(int key) {
    g_enter_prev = g_cur;
    g_in_enter = true;
    g_cur = key;
    ++g_tstats.enters;
    refresh_current();
}
// orig: (host) see level_registry.h
void registry_tables_leave(int key) {
    carry(g_cur, key);  // (the engine's copied into its block)
    g_cur = g_enter_prev;
    g_enter_prev = KEY_NONE;
    g_in_enter = false;
    ++g_tstats.leaves;
    refresh_current();
}
// orig: (host) see level_registry.h
void registry_tables_base_enter() {
    g_enter_prev = g_cur;
    g_in_enter = true;
    g_cur = g_take_prev;
    ++g_tstats.base_enters;
    refresh_current();
}
// orig: (host) see level_registry.h
void registry_tables_base_leave() {
    carry(g_cur, g_take_prev);  // (the engine's copied where ld_engine_take keeps the base's)
    g_cur = g_enter_prev;
    g_enter_prev = KEY_NONE;
    g_in_enter = false;
    ++g_tstats.base_leaves;
    refresh_current();
}
// orig: (host) see level_registry.h
void registry_tables_take(int key) {
    g_take_prev = g_cur;
    g_take_key = key;
    g_taken = true;
    g_cur = key;
    ++g_tstats.takes;
    refresh_current();
}
// orig: (host) see level_registry.h
void registry_tables_restore(bool has) {
    if (has) carry(g_cur, g_take_key);  // (the engine's copied into the taken registry's block)
    g_cur = g_take_prev;
    g_take_prev = KEY_NONE;
    g_take_key = KEY_NONE;
    g_taken = false;
    ++g_tstats.restores;
    refresh_current();
}
// orig: (host) see level_registry.h
void registry_table_written(int key, uint32_t k, uint32_t value) {
    if (k >= TW_N) return;
    LevelRegistry* r = nullptr;
    if (key == KEY_ENGINE) {
        r = reg_of(g_cur);
    } else if (swapped_in(key)) {
        ++g_tstats.written_lost;  // (its block's word: overwritten when the swap ends, as in EE)
        return;
    } else {
        r = reg_of(key);
    }
    if (r == nullptr) return;
    r->tables.word[k] = value;
    rehold(*r, k);
    ++g_tstats.written;
}
// orig: (host) see level_registry.h
TableStats table_stats() { return g_tstats; }

// orig: (host) see level_registry.h
bool registry_parse(std::span<const uint8_t> file, int level, LevelRegistry& out, std::string* error) {
    out = LevelRegistry{};
    out.level = level;
    GameplayLevelData d;
    if (!parse_gameplay_level_data(file, d, error)) return false;
    fill(out, std::move(d));
    return true;
}

#if defined(__WIIU__)
#if defined(RAC1_EE_WORDS_BE)
namespace {
uint32_t g_gameplay_bytes = 0;
}  // namespace
// orig: (host) see level_registry.h
void registry_gameplay_bytes(uint32_t n) { g_gameplay_bytes = n; }
#endif
#endif
static uint32_t g_level_loads = 0;  // (registry_loads)

// orig: (host) see level_registry.h
uint32_t registry_loads() { return g_level_loads; }

// orig: (host) see level_registry.h
void registry_level_loaded(uint32_t gameplay) {
    ++g_level_loads;
    read_env();
    const auto t0 = std::chrono::steady_clock::now();
    if (g_base != nullptr) summary(KEY_BASE, *g_base);
    drop_gone_twins();
    // (the base's added paths live until ld_base_reset or their release: kept across the load)
    std::vector<LevelRegistry::AddedPath> added;
    if (g_base != nullptr) added = std::move(g_base->added);
    g_base.reset();
    // (the load has written the engine's tables: the new base's words; a swap still open keeps no registry's words any more)
    g_cur = KEY_BASE;
    g_in_enter = false;
    g_enter_prev = KEY_NONE;
    if (g_taken) g_take_prev = KEY_NONE;
    index_dirty();
    const uint32_t ram = ee_ram_size();
    if (gameplay == 0 || gameplay >= ram) return;
    // (the file the load has just unpacked: the bytes it lays out, read in place; a byte image, as on the disc)
#if defined(__WIIU__)
#if defined(RAC1_EE_WORDS_BE)
    // (a big-endian host keeps native words: a copy in the PS2's byte order, freed once parsed; the file's own size when
    // gameplay_load gave it, else all of EE memory above it)
    const uint32_t n_copy = g_gameplay_bytes != 0 && g_gameplay_bytes < ram - gameplay ? g_gameplay_bytes : ram - gameplay;
    g_gameplay_bytes = 0;
    std::vector<uint8_t> file_bytes(n_copy);
    ee_copy_out(file_bytes.data(), gameplay, file_bytes.size());
    const std::span<const uint8_t> file(file_bytes);
#else
    const std::span<const uint8_t> file(ee_get_ram_base() + gameplay, ram - gameplay);
#endif
#else
    const std::span<const uint8_t> file(ee_get_ram_base() + gameplay, ram - gameplay);
#endif
    auto r = std::make_unique<LevelRegistry>();
    std::string error;
    if (!registry_parse(file, lw(0x0015ed84), *r, &error)) {
        std::fprintf(stderr, "[ld] level %d: its gameplay file at %08x cannot be read: %s\n", lw(0x0015ed84), gameplay, error.c_str());
        return;
    }
    r->key = KEY_BASE;
    // (from the laid-out tables: the cameras' pvar blocks, the zone grid)
    if (r->has_cameras && lwu(OV(0x0015ef54)) == r->cameras.size())
        for (size_t k = 0; k < r->cameras.size(); ++k) r->cameras[k].pvars = lwu(lwu(OV(0x0015ef50)) + static_cast<uint32_t>(k) * 0x20 + 0x1c);
    copy_zone_grid(lwu(OV(0x0015f600)), r->zones);
    take_addresses(*r, engine_view());
    take_words(*r, engine_view(), true);
    take_emitters(*r);
    r->added = std::move(added);
    g_base = std::move(r);
    g_base_ovl = ovl_reloc_level();
    rehold_all(*g_base);
    refresh_current();
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    report_build(*g_base, KEY_BASE, us, error);
    if (g_ld_verify > 0) {
        View v = engine_view();
        verify(*g_base, v, KEY_BASE, true);
    }
}

// orig: (host) see level_registry.h
void registry_context_made(int key, int level, const std::vector<uint8_t>& gameplay, uint32_t block) {
    read_env();
    if (key < 0 || key >= KEYS) return;
    const auto t0 = std::chrono::steady_clock::now();
    if (g_twin[key] != nullptr) summary(key, *g_twin[key]);
    g_twin[key].reset();
    index_dirty();
    auto r = std::make_unique<LevelRegistry>();
    std::string error;
    if (gameplay.empty() || !registry_parse(gameplay, level, *r, &error)) return;  // (no level data: leveldata.cpp's registry is empty too)
    r->key = key;
    // (lay_out caps the paths at the table's 176)
    if (r->paths.size() > LD_PATH_MAX) r->paths.resize(LD_PATH_MAX);
    // (from the laid-out block: the cameras' pvar blocks)
    const uint32_t cams = lwu(block + R_CAMERAS);
    if (r->has_cameras && cams != 0 && lwu(block + R_CAMERAS + 4) == r->cameras.size())
        for (size_t k = 0; k < r->cameras.size(); ++k) r->cameras[k].pvars = lwu(cams + static_cast<uint32_t>(k) * 0x20 + 0x1c);
    take_addresses(*r, block_view(block));
    take_words(*r, block_view(block), true);
    g_twin[key] = std::move(r);
    g_twin_block[key] = block;
    g_twin_rails[key] = lwu(block + R_RAILS);
    rehold_all(*g_twin[key]);
    refresh_current();
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    report_build(*g_twin[key], key, us, error);
    if (g_ld_verify > 0) verify(*g_twin[key], block_view(block), key, true);
}

// orig: (host) see level_registry.h
const char* record_kind_name(RecordKind k, int list) {
    switch (k) {
    case RecordKind::PATH: return "path";
    case RecordKind::SPINE: return "rail spine";
    case RecordKind::VOLUME: return "volume";
    case RecordKind::SHAPE: return list == 0 ? "box" : list == 1 ? "sphere" : "cylinder";
    case RecordKind::CAMERA: return "camera";
    case RecordKind::RAIL: return "rail";
    case RecordKind::ADDED_PATH: return "added path";
    case RecordKind::EMITTER: return "sound emitter";
    default: return "none";
    }
}

// orig: (host) see level_registry.h
RecordRef record_at(uint32_t ee) {
    ++g_stats.lookups;
    const Entry* e = index_find(ee);
    if (e == nullptr) {
        ++g_stats.misses;
        return RecordRef{};
    }
    RecordRef r;
    r.kind = e->kind;
    r.key = e->key;
    r.list = e->list;
    r.index = e->index;
    r.offset = ee - e->lo;
    r.ee = e->lo;
    r.size = e->hi - e->lo;
    return r;
}

// orig: (host) see level_registry.h
IndexStats index_stats() {
    if (g_index_dirty) index_rebuild();
    IndexStats s = g_stats;
    s.records = g_index.size();
    s.overlaps = g_overlaps.size();
    return s;
}

// orig: (host) see level_registry.h
void* record_slot(const RecordRef& r) {
    LevelRegistry* g = reg_of(r.key);
    if (g == nullptr || !r) return nullptr;
    const uint32_t o = r.offset & ~3u;
    const size_t i = static_cast<size_t>(r.index);
    switch (r.kind) {
    case RecordKind::PATH: return i < g->paths.size() ? path_slot(g->paths[i], o) : nullptr;
    case RecordKind::SPINE: return i < g->rails.size() ? path_slot(g->rails[i].spine, o) : nullptr;
    case RecordKind::ADDED_PATH:
        for (LevelRegistry::AddedPath& a : g->added)
            if (a.slot == r.index) return path_slot(a.path, o);
        return nullptr;
    case RecordKind::VOLUME:
        if (i >= g->volumes.size()) return nullptr;
        return o < 0x80 ? shape_slot(g->volumes[i].shape, o) : static_cast<void*>(&g->volumes[i].tail[(o - 0x80) / 4]);
    case RecordKind::SHAPE: return i < g->shapes[r.list].size() ? shape_slot(g->shapes[r.list][i], o) : nullptr;
    case RecordKind::CAMERA: {
        if (i >= g->cameras.size()) return nullptr;
        Camera& c = g->cameras[i];
        if (o < 0xc) return &c.placement.position[o / 4];
        if (o == 0xc) return &c.placement.type;
        if (o < 0x1c) return &c.placement.rotation[(o - 0x10) / 4];
        return &c.pvars;
    }
    case RecordKind::RAIL: {
        if (i >= g->rails.size()) return nullptr;
        Rail& rl = g->rails[i];
        if (o < 0xc) return &rl.centre[o / 4];
        if (o == 0xc) return &rl.radius;
        if (o == 0x10) return i < g->spine_ee.size() ? &g->spine_ee[i] : nullptr;
        if (o == 0x14) return &rl.loop;
        return nullptr;  // (+0x18 / +0x1c: not held)
    }
    case RecordKind::EMITTER: return i < g->emitters.size() && o < 0x90 ? &g->emitters[i].word[o / 4] : nullptr;
    default: return nullptr;
    }
}

// orig: (host) see level_registry.h
const PathSpline* record_path(const RecordRef& r) {
    LevelRegistry* g = reg_of(r.key);
    if (g == nullptr) return nullptr;
    const size_t i = static_cast<size_t>(r.index);
    switch (r.kind) {
    case RecordKind::PATH: return i < g->paths.size() ? &g->paths[i] : nullptr;
    case RecordKind::SPINE: return i < g->rails.size() ? &g->rails[i].spine : nullptr;
    case RecordKind::ADDED_PATH:
        for (const LevelRegistry::AddedPath& a : g->added)
            if (a.slot == r.index) return &a.path;
        return nullptr;
    default: return nullptr;
    }
}

// orig: (host) see level_registry.h
void record_written(uint32_t a, const uint32_t* w, uint32_t n) {
    for (uint32_t k = 0; k < n; ++k) {
        ++g_stats.writes;
        const RecordRef r = record_at(a + 4 * k);
        if (!r) {
            if (g_ld_verify > 0 && g_stats.write_misses < 8) std::printf("[ld-verify] the write facade: no record holds %08x (its EE word alone written)\n", a + 4 * k);
            ++g_stats.write_misses;
            continue;
        }
        void* slot = record_slot(r);
        if (slot == nullptr) {
            ++g_stats.write_unheld;
            continue;
        }
        std::memcpy(slot, &w[k], 4);
    }
}

// orig: (host) see level_registry.h
void registry_context_dropped(int key) {
    if (key < 0 || key >= KEYS || g_twin[key] == nullptr) return;
    summary(key, *g_twin[key]);
    g_twin[key].reset();
    g_twin_block[key] = 0;
    tables_forget(key);
    index_dirty();
}

// orig: (host) see level_registry.h
void registry_path_added(int key, int32_t slot, uint32_t mem, uint32_t size) {
    LevelRegistry* g = reg_of(key);
    if (g == nullptr || mem == 0 || size < 0x10) return;
    std::erase_if(g->added, [&](const LevelRegistry::AddedPath& a) { return a.slot == slot; });
    g->added.push_back(LevelRegistry::AddedPath{slot, mem, read_path(mem, (size - 0x10) / 0x10)});
    index_dirty();
}

// orig: (host) see level_registry.h
void registry_path_released(int key, int32_t slot) {
    LevelRegistry* g = reg_of(key);
    if (g == nullptr) return;
    if (std::erase_if(g->added, [&](const LevelRegistry::AddedPath& a) { return a.slot == slot; }) != 0) index_dirty();
}

// orig: (host) see level_registry.h
void registry_base_added_reset() {
    if (g_base == nullptr || g_base->added.empty()) return;
    g_base->added.clear();
    index_dirty();
}

// orig: (host) see level_registry.h
void registry_paths_taken(int key, uint32_t table, uint32_t n) {
    LevelRegistry* g = reg_of(key);
    if (g == nullptr || key == KEY_BASE) return;
    g->added.clear();  // (ld_paths_take frees them)
    const uint32_t data = lwu(g_twin_block[key] + R_VOLUMES + 0x24);
    g->has_paths = true;
    g->paths.assign(n, PathSpline{});
    g->path_ee.assign(n, 0);
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t a = lwu(table + 4 * k);
        if (a != 0) g->paths[k] = read_path(a, points_of(a));
        g->paths[k].offset = a - data;
        g->path_ee[k] = a;
    }
    index_dirty();
    // (the block's path table and count: the table's paths, 0 past them; lost when its words are swapped in, as the block's)
    if (!swapped_in(key)) {
        for (uint32_t k = 0; k < TW_PATH_SLOTS; ++k) g->tables.word[TW_PATH + k] = k < n ? lwu(table + 4 * k) : 0u;
        g->tables.word[TW_PATH_COUNT] = n;
        ++g_tstats.written;
    } else {
        ++g_tstats.written_lost;
    }
    rehold_all(*g);
}

// orig: (host) see level_registry.h
void registry_path_set(uint32_t mem, const float (*pts)[3], int n) {
    const RecordRef r = record_at(mem);
    const uint32_t words = 1 + 4 * static_cast<uint32_t>(std::max(n, 0));
    g_stats.writes += words;
    PathSpline* p = nullptr;
    if (r && r.offset == 0) {
        LevelRegistry* g = reg_of(r.key);
        if (r.kind == RecordKind::ADDED_PATH) {
            for (LevelRegistry::AddedPath& a : g->added)
                if (a.slot == r.index) p = &a.path;
        } else if (r.kind == RecordKind::PATH) {
            p = &g->paths[static_cast<size_t>(r.index)];
        }
    }
    if (p == nullptr) {
        g_stats.write_misses += words;
        return;
    }
    p->count = n;
    for (int k = 0; k < n; ++k) {
        if (static_cast<size_t>(k) >= p->points.size()) {
            g_stats.write_unheld += 4;
            continue;
        }
        p->points[static_cast<size_t>(k)] = Vec4f{pts[k][0], pts[k][1], pts[k][2], 0.0f};
    }
}

namespace {

// The pull's guard: the bytes [a, a + n) resolve in EE memory as ee_ram_ptr resolves them (RAM, its kseg / uncached
// mirrors, the scratchpad), so the pull may read them. A pointer or a count word a case's generator scrambled (a float where
// a record's address is) leaves it: that record is not held (its address 0 in the registry: no index entry), and the reads
// of its words miss and read EE, counted, as at any address no record holds.
bool in_ram(uint32_t a, uint32_t n) {
    if (ee_is_valid_addr(a, n)) return true;
    const uint32_t p = (a >> 28) == 0x7 ? 0xffffffffu : ee_mirror_phys(a);
    return p != 0xffffffffu && ee_is_valid_addr(p, n);
}
// A path read again at `a` for the pull with at least `keep` points (read_path(a, max(keep, points_of(a)))); false, `out`
// left as it is, when its first 16 bytes or its points leave EE memory
bool pull_path(PathSpline& out, uint32_t a, size_t keep) {
    if (!in_ram(a, 0x10)) return false;
    const size_t n = std::max(keep, points_of(a));
    if (!in_ram(a, static_cast<uint32_t>(0x10 + 0x10 * n))) return false;
    out = read_path(a, n);
    return true;
}

// A record's contents read again from EE at its own address
void refresh(LevelRegistry& r) {
    const auto at = [](const std::vector<uint32_t>& ee, size_t i) { return i < ee.size() ? ee[i] : 0u; };
    const auto f = [](uint32_t a) { return std::bit_cast<float>(lwu(a)); };
    const auto shape = [&](Shape& s, uint32_t a) {
        for (uint32_t k = 0; k < 16; ++k) s.matrix[k] = f(a + 4 * k);
        for (uint32_t k = 0; k < 16; ++k) s.to_unit[k] = f(a + 0x40 + 4 * k);
    };
    // (a record whose words leave EE memory: not held - the pull's guard, in_ram above)
    const auto held = [](std::vector<uint32_t>& ee, size_t i, uint32_t n) {
        if (i >= ee.size() || ee[i] == 0) return false;
        if (in_ram(ee[i], n)) return true;
        ee[i] = 0;
        return false;
    };
    for (size_t i = 0; i < r.paths.size(); ++i)
        if (const uint32_t a = at(r.path_ee, i); a != 0) {
            const uint32_t off = r.paths[i].offset;
            if (!pull_path(r.paths[i], a, r.paths[i].points.size())) {
                r.paths[i] = PathSpline{};
                r.path_ee[i] = 0;
            }
            r.paths[i].offset = off;
        }
    for (LevelRegistry::AddedPath& p : r.added) {
        if (p.ee != 0 && !in_ram(p.ee, path_bytes(p.path))) {
            p.ee = 0;
            continue;
        }
        p.path = read_path(p.ee, p.path.points.size());
    }
    for (size_t i = 0; i < r.volumes.size(); ++i)
        if (held(r.volume_ee, i, 0x90)) {
            const uint32_t a = r.volume_ee[i];
            shape(r.volumes[i].shape, a);
            for (uint32_t k = 0; k < 4; ++k) r.volumes[i].tail[k] = f(a + 0x80 + 4 * k);
        }
    for (uint32_t l = 0; l < 3; ++l)
        for (size_t i = 0; i < r.shapes[l].size(); ++i)
            if (held(r.shape_ee[l], i, 0x80)) shape(r.shapes[l][i], r.shape_ee[l][i]);
    for (size_t i = 0; i < r.cameras.size(); ++i)
        if (const uint32_t a = held(r.camera_ee, i, 0x20) ? r.camera_ee[i] : 0u; a != 0) {
            LdCamera& p = r.cameras[i].placement;
            for (uint32_t k = 0; k < 3; ++k) p.position[k] = f(a + 4 * k);
            p.type = lw(a + 0xc);
            for (uint32_t k = 0; k < 3; ++k) p.rotation[k] = f(a + 0x10 + 4 * k);
            r.cameras[i].pvars = lwu(a + 0x1c);
        }
    for (size_t i = 0; i < r.rails.size(); ++i)
        if (const uint32_t a = held(r.rail_ee, i, 0x20) ? r.rail_ee[i] : 0u; a != 0) {
            Rail& rl = r.rails[i];
            for (uint32_t k = 0; k < 3; ++k) rl.centre[k] = f(a + 4 * k);
            rl.radius = f(a + 0xc);
            rl.loop = lw(a + 0x14);
            const uint32_t s = lwu(a + 0x10);
            if (i < r.spine_ee.size()) {
                const size_t keep = s == r.spine_ee[i] ? rl.spine.points.size() : 0;
                r.spine_ee[i] = s;
                if (s != 0) {
                    const uint32_t off = rl.spine.offset;
                    if (!pull_path(rl.spine, s, keep)) {
                        rl.spine = PathSpline{};
                        r.spine_ee[i] = 0;
                    }
                    rl.spine.offset = off;
                }
            }
        }
}

// The records' addresses and counts taken again from the tables of `v` (`rails`: the rail table's too), then their contents
void pull_view(LevelRegistry& r, const View& v, bool rails) {
    const uint32_t data = lwu(v.path_data);
    if (r.has_paths) {
        const uint32_t n = static_cast<uint32_t>(std::clamp<int32_t>(lw(v.path_count), 0, static_cast<int32_t>(LD_PATH_MAX)));
        std::vector<PathSpline> paths(n);
        std::vector<uint32_t> ee(n, 0);
        for (uint32_t i = 0; i < n; ++i) {
            ee[i] = lwu(v.path_table + 4 * i);
            // (the points a record at the same address had: a mover may have lowered its count word)
            if (i < r.paths.size() && i < r.path_ee.size() && r.path_ee[i] == ee[i]) paths[i].points.resize(r.paths[i].points.size());
            paths[i].offset = ee[i] - data;
        }
        for (uint32_t i = 0; i < n; ++i)
            if (ee[i] != 0) {
                const uint32_t off = paths[i].offset;
                if (!pull_path(paths[i], ee[i], paths[i].points.size())) {
                    paths[i] = PathSpline{};
                    ee[i] = 0;
                }
                paths[i].offset = off;
            }
        r.paths = std::move(paths);
        r.path_ee = std::move(ee);
    }
    const auto run = [](std::vector<uint32_t>& out, uint32_t n, uint32_t base, uint32_t size) {
        out.assign(n, 0);
        if (base != 0)
            for (uint32_t i = 0; i < n; ++i)
                if (in_ram(base + i * size, size)) out[i] = base + i * size;  // (else not held: the pull's guard)
    };
    const auto count = [](uint32_t a) { return static_cast<uint32_t>(std::clamp<int32_t>(lw(a), 0, 0x10000)); };
    if (r.has_volumes) {
        r.volumes.resize(count(v.vol_n));
        run(r.volume_ee, static_cast<uint32_t>(r.volumes.size()), lwu(v.vol), 0x90);
    }
    for (uint32_t l = 0; l < 3; ++l)
        if (r.has_shapes[l]) {
            r.shapes[l].resize(count(v.shape_n[l]));
            run(r.shape_ee[l], static_cast<uint32_t>(r.shapes[l].size()), lwu(v.shape[l]), 0x80);
        }
    if (r.has_cameras) {
        r.cameras.resize(count(v.cam_n));
        run(r.camera_ee, static_cast<uint32_t>(r.cameras.size()), lwu(v.cam), 0x20);
    }
    if (r.has_rails && rails) {
        const uint32_t n = count(v.rail_n);
        std::vector<uint32_t> old = r.spine_ee;
        r.rails.resize(n);
        run(r.rail_ee, n, lwu(v.rail), 0x20);
        old.resize(n, 0);
        r.spine_ee = std::move(old);
    }
    refresh(r);
}

}  // namespace

// orig: (host) see level_registry.h
void registry_pull_from_ee() {
    if (g_base != nullptr) {
        take_emitters(*g_base);
        index_dirty();
    }
    int taken = -1;
    if (g_ld_world) {
        const int w = sections_world();
        taken = w >= 0 ? ld_world_key(w) : -2;
    }
    if (g_base != nullptr) {
        if (taken == -1 && base_current()) pull_view(*g_base, engine_view(), sections_current() <= 0);
        else refresh(*g_base);
    }
    for (int k = 0; k < KEYS; ++k) {
        if (g_twin[k] == nullptr) continue;
        if (k == taken) {
            pull_view(*g_twin[k], engine_view(), false);
        } else {
            const View bv = block_view(g_twin_block[k]);
            pull_view(*g_twin[k], bv, lwu(bv.rail) == g_twin_rails[k]);
        }
    }
    // the tables' words where they are now: the current registry's the engine's (the base's: while its overlay translation is
    // the current one, whatever the level word holds), a registry not swapped in its block's (the words kept aside by a swap: as
    // they are)
    if (g_base != nullptr && g_cur == KEY_BASE && ovl_reloc_level() == g_base_ovl) take_words(*g_base, engine_view(), sections_current() <= 0);
    for (int k = 0; k < KEYS; ++k) {
        if (g_twin[k] == nullptr) continue;
        if (k == g_cur) {
            take_words(*g_twin[k], engine_view(), false);
        } else if (!swapped_in(k)) {
            const View bv = block_view(g_twin_block[k]);
            take_words(*g_twin[k], bv, lwu(bv.rail) == g_twin_rails[k]);
        }
    }
    index_dirty();
    if (g_base != nullptr) rehold_all(*g_base);
    for (int k = 0; k < KEYS; ++k)
        if (g_twin[k] != nullptr) rehold_all(*g_twin[k]);
}

// orig: (host) see level_registry.h
void registry_verify_end() {
    if (g_ld_verify <= 0) return;
    if (g_base != nullptr) summary(KEY_BASE, *g_base);
    for (int k = 0; k < KEYS; ++k)
        if (g_twin[k] != nullptr) summary(k, *g_twin[k]);
    std::fflush(stdout);
}

// orig: (host) see level_registry.h
void registry_verify_frame_slow(uint64_t frame) {
    if (frame % static_cast<uint64_t>(g_ld_verify) != 0) return;
    g_frame = frame;
    drop_gone_twins();
    // a world section is current: its registry's objects are the engine's (ld_engine_take), the base's put aside
    int taken = -1;
    if (g_ld_world) {
        const int w = sections_world();
        taken = w >= 0 ? ld_world_key(w) : -2;
    }
    View ev = engine_view();
    const int cur = sections_current();
    if (taken == -1) {
        if (base_current()) {
            // (a section of the mod's own: its rail table the engine's, not the level's)
            if (cur > 0) ev.rails = View::Rails::Skip;
            verify(*g_base, ev, KEY_BASE, false);
        }
    } else if (taken >= 0 && taken < KEYS && g_twin[taken] != nullptr) {
        ev.zones = 0;  // (the world's zone grid is its core data's: not in a registry made from its gameplay file)
        ev.rails = View::Rails::Prefix;  // (the section's table: its level's rails first, then the mod's own)
        if (g_log[taken].passes == 0 || !g_log[taken].as_engine) {
            char kb[32];
            std::printf("[ld-verify] level %d %s: compared as the engine's tables now (its world section is current, frame %llu)\n", g_twin[taken]->level,
                        key_name(taken, kb, sizeof kb), static_cast<unsigned long long>(frame));
            g_log[taken].as_engine = true;
        }
        verify(*g_twin[taken], ev, taken, false);
    }
    for (int k = 0; k < KEYS; ++k) {
        if (g_twin[k] == nullptr || k == taken) continue;
        View bv = block_view(g_twin_block[k]);
        if (lwu(bv.rail) != g_twin_rails[k]) bv.rails = View::Rails::Prefix;  // (ld_rails_put: a world section's table)
        verify(*g_twin[k], bv, k, false);
    }
}

// orig: (host) see level_registry.h
int registry_compare_base(std::vector<RegistryDiff>& out, size_t max) {
    out.clear();
    if (g_base == nullptr) return -1;
    struct Ctx {
        std::vector<RegistryDiff>* out;
        size_t max;
    } ctx{&out, max};
    const Sink collect = [](void* p, const RegistryDiff& d) {
        Ctx& c = *static_cast<Ctx*>(p);
        if (c.out->size() < c.max) c.out->push_back(d);
    };
    Comparer c(collect, &ctx, 1u << 30);
    compare_view(*g_base, engine_view(), c);
    return static_cast<int>(c.found());
}

// orig: (host) see level_registry.h
int registry_compare(const LevelRegistry& a, const LevelRegistry& b, std::vector<RegistryDiff>& out, size_t max) {
    out.clear();
    int n = 0;
    auto add = [&](const char* obj, int32_t idx, uint32_t off, uint32_t x, uint32_t y) {
        if (x == y) return;
        ++n;
        if (out.size() < max) out.push_back(RegistryDiff{obj, idx, off, x, y});
    };
    auto f = [](float v) { return std::bit_cast<uint32_t>(v); };
    auto path = [&](const char* obj, int32_t idx, const PathSpline& p, const PathSpline& q) {
        add(obj, idx, 0, static_cast<uint32_t>(p.count), static_cast<uint32_t>(q.count));
        for (uint32_t k = 0; k < 3; ++k) add(obj, idx, 4 + 4 * k, p.head[k], q.head[k]);
        add(obj, idx, 0x10, static_cast<uint32_t>(p.points.size()), static_cast<uint32_t>(q.points.size()));
        for (size_t k = 0; k < std::min(p.points.size(), q.points.size()); ++k) {
            const uint32_t o = 0x10 + 0x10 * static_cast<uint32_t>(k);
            add(obj, idx, o, f(p.points[k].x), f(q.points[k].x));
            add(obj, idx, o + 4, f(p.points[k].y), f(q.points[k].y));
            add(obj, idx, o + 8, f(p.points[k].z), f(q.points[k].z));
            add(obj, idx, o + 0xc, f(p.points[k].w), f(q.points[k].w));
        }
    };
    auto shape = [&](const char* obj, int32_t idx, const Shape& p, const Shape& q) {
        for (uint32_t k = 0; k < 16; ++k) add(obj, idx, 4 * k, f(p.matrix[k]), f(q.matrix[k]));
        for (uint32_t k = 0; k < 16; ++k) add(obj, idx, 0x40 + 4 * k, f(p.to_unit[k]), f(q.to_unit[k]));
    };
    add("paths present", -1, 0, a.has_paths, b.has_paths);
    add("path count", -1, 0, static_cast<uint32_t>(a.paths.size()), static_cast<uint32_t>(b.paths.size()));
    add("path data size", -1, 0, a.path_data_size, b.path_data_size);
    for (size_t i = 0; i < std::min(a.paths.size(), b.paths.size()); ++i) {
        add("path table", static_cast<int32_t>(i), 0, a.paths[i].offset, b.paths[i].offset);
        path("path", static_cast<int32_t>(i), a.paths[i], b.paths[i]);
    }
    add("volume count", -1, 0, static_cast<uint32_t>(a.volumes.size()), static_cast<uint32_t>(b.volumes.size()));
    for (size_t i = 0; i < std::min(a.volumes.size(), b.volumes.size()); ++i) {
        shape("volume", static_cast<int32_t>(i), a.volumes[i].shape, b.volumes[i].shape);
        for (uint32_t k = 0; k < 4; ++k) add("volume", static_cast<int32_t>(i), 0x80 + 4 * k, f(a.volumes[i].tail[k]), f(b.volumes[i].tail[k]));
    }
    for (size_t l = 0; l < 3; ++l) {
        add("shape count", static_cast<int32_t>(l), 0, static_cast<uint32_t>(a.shapes[l].size()), static_cast<uint32_t>(b.shapes[l].size()));
        for (size_t i = 0; i < std::min(a.shapes[l].size(), b.shapes[l].size()); ++i) shape("shape", static_cast<int32_t>(l * 0x10000 + i), a.shapes[l][i], b.shapes[l][i]);
    }
    add("camera count", -1, 0, static_cast<uint32_t>(a.cameras.size()), static_cast<uint32_t>(b.cameras.size()));
    for (size_t i = 0; i < std::min(a.cameras.size(), b.cameras.size()); ++i) {
        const LdCamera &p = a.cameras[i].placement, &q = b.cameras[i].placement;
        const int32_t idx = static_cast<int32_t>(i);
        add("camera", idx, 0, static_cast<uint32_t>(p.type), static_cast<uint32_t>(q.type));
        for (uint32_t k = 0; k < 3; ++k) add("camera", idx, 4 + 4 * k, f(p.position[k]), f(q.position[k]));
        for (uint32_t k = 0; k < 3; ++k) add("camera", idx, 0x10 + 4 * k, f(p.rotation[k]), f(q.rotation[k]));
        add("camera", idx, 0x1c, static_cast<uint32_t>(p.pvar_index), static_cast<uint32_t>(q.pvar_index));
    }
    add("rail count", -1, 0, static_cast<uint32_t>(a.rails.size()), static_cast<uint32_t>(b.rails.size()));
    for (size_t i = 0; i < std::min(a.rails.size(), b.rails.size()); ++i) {
        const Rail &p = a.rails[i], &q = b.rails[i];
        const int32_t idx = static_cast<int32_t>(i);
        for (uint32_t k = 0; k < 3; ++k) add("rail", idx, 4 * k, f(p.centre[k]), f(q.centre[k]));
        add("rail", idx, 0xc, f(p.radius), f(q.radius));
        add("rail", idx, 0x14, static_cast<uint32_t>(p.loop), static_cast<uint32_t>(q.loop));
        add("rail", idx, 0x10, p.spine.offset, q.spine.offset);
        path("rail spine", idx, p.spine, q.spine);
    }
    add("camera-volume grid size", -1, 0, static_cast<uint32_t>(a.cam_volumes.bytes.size()), static_cast<uint32_t>(b.cam_volumes.bytes.size()));
    for (uint32_t o = 0; o + 4 <= std::min(a.cam_volumes.bytes.size(), b.cam_volumes.bytes.size()); o += 4)
        add("camera-volume grid", -1, o, a.cam_volumes.word(o), b.cam_volumes.word(o));
    return n;
}

}  // namespace rac1::lvd
