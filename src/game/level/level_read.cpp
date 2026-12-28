// The level data's typed read API's native side (stage 5, task LD4): see level_read.h. A native read finds the record behind an
// EE address through the address index (level_registry.cpp: a binary search), checks that the record is of the accessor's
// family, and copies the word at the same byte offset from the record's host container; anything else is a miss, read from EE
// and counted. The check mode compares each native word with the EE word.
#include <game/level/level_read.h>

#include <game/enhance/context.h>
#include <game/enhance/leveldata.h>
#include <game/level/level_data.h>
#include <game/ovl/ovl_reloc.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_MSC_VER)
#include <intrin.h>
#define RAC1_LD_CALLER _ReturnAddress()
#else
#define RAC1_LD_CALLER __builtin_return_address(0)
#endif

namespace rac1::lvd {

namespace {

// native unless RAC1_LD_READ=ee
ReadMode mode_from_env() {
    const char* e = std::getenv("RAC1_LD_READ");
#if defined(__WIIU__)
    // (the Wii U: ee unless RAC1_LD_READ=native - the same words, one load each: the search and the record's checks cost some 90 cycles
    // a word on the game's thread, 4.8 ms of a Quartu step, its doors testing every moby against their boxes, 2026-12-26)
    return e != nullptr && std::strcmp(e, "native") == 0 ? ReadMode::NATIVE : ReadMode::EE;
#else
    return e != nullptr && std::strcmp(e, "ee") == 0 ? ReadMode::EE : ReadMode::NATIVE;
#endif
}
bool check_from_env() {
    const char* e = std::getenv("RAC1_LD_READ_CHECK");
    return e != nullptr && std::atoi(e) != 0;
}
// the report at the end is asked for by setting RAC1_LD_READ (any value) or by the check mode (RAC1_LD_READ_CHECK, or
// set_read_check(true) at any time): a run with neither prints nothing of the read API
bool report_from_env() { return std::getenv("RAC1_LD_READ") != nullptr || check_from_env(); }

constexpr size_t N_ACC = static_cast<size_t>(ReadAcc::COUNT);
constexpr size_t MISS_KEPT = 4;    // the first addresses kept per accessor
constexpr uint64_t DIFFS_SAID = 50;  // the differences printed

const char* const kNames[N_ACC] = {
    "path_u32", "path_s32", "path_f32", "path_u16", "path_s16", "path_row", "path_copy_row", "path_n", "path_pt", "path_lane", "path_head", "path_view",
    "shape_u32", "shape_s32", "shape_f32", "shape_u16", "shape_s16", "shape_row", "shape_copy_row", "shape_centre", "shape_mat",
    "volume_u32", "volume_s32", "volume_f32", "volume_u16", "volume_s16", "volume_row", "volume_copy_row", "volume_centre", "volume_mat", "volume_radius",
    "camera_u32", "camera_s32", "camera_f32", "camera_u16", "camera_s16", "camera_row", "camera_copy_row", "camera_pos", "camera_type", "camera_rot", "camera_data_of",
    "rail_u32", "rail_s32", "rail_f32", "rail_u16", "rail_s16", "rail_row", "rail_copy_row", "rail_centre", "rail_reach", "rail_spine", "rail_loop",
    "emitter_u32", "emitter_s32", "emitter_f32", "emitter_u16", "emitter_s16", "emitter_row", "emitter_copy_row", "emitter_mat",
    "path", "path_count", "path_data", "volume", "volume_count", "box", "box_list", "box_count",
    "camera", "camera_count", "rail", "rail_count", "of_level_path", "of_level_box_list",
};
static_assert(sizeof(kNames) / sizeof(kNames[0]) == N_ACC);

enum class Family : uint8_t { PATH, SHAPE, VOLUME, CAMERA, RAIL, EMITTER, TABLE };
Family family_of(ReadAcc acc) {
    const auto a = static_cast<uint8_t>(acc);
    if (a < static_cast<uint8_t>(ReadAcc::SHAPE_U32)) return Family::PATH;
    if (a < static_cast<uint8_t>(ReadAcc::VOLUME_U32)) return Family::SHAPE;
    if (a < static_cast<uint8_t>(ReadAcc::CAMERA_U32)) return Family::VOLUME;
    if (a < static_cast<uint8_t>(ReadAcc::RAIL_U32)) return Family::CAMERA;
    if (a < static_cast<uint8_t>(ReadAcc::EMITTER_U32)) return Family::RAIL;
    if (a < static_cast<uint8_t>(ReadAcc::TABLE_PATH)) return Family::EMITTER;
    return Family::TABLE;
}
// a record of this kind serves this accessor (a shape accessor also reads a volume's first 0x80 bytes: the same layout)
bool kind_serves(RecordKind k, Family f) {
    switch (f) {
    case Family::PATH: return k == RecordKind::PATH || k == RecordKind::SPINE || k == RecordKind::ADDED_PATH;
    case Family::SHAPE: return k == RecordKind::SHAPE || k == RecordKind::VOLUME;
    case Family::VOLUME: return k == RecordKind::VOLUME;
    case Family::CAMERA: return k == RecordKind::CAMERA;
    case Family::RAIL: return k == RecordKind::RAIL;
    case Family::EMITTER: return k == RecordKind::EMITTER;
    default: return false;  // (a table's word: no record's)
    }
}

struct Counter {
    uint64_t reads = 0, misses = 0, differs = 0;
    std::array<uint32_t, MISS_KEPT> first{};
    std::array<uint8_t, MISS_KEPT> why{};  // 0 no record, 1 another kind, 2 a word the record (or the table) does not hold, 3 no table
    std::array<const void*, MISS_KEPT> from{};  // the reader's code address (the accessor is inlined into it)
};
std::array<Counter, N_ACC> g_count;
uint64_t g_differs_said = 0;
bool g_native_seen = false;
bool g_report_asked = report_from_env();
const char* const kWhy[4] = {"no record", "another kind", "not held", "no table"};

void miss(Counter& c, uint32_t a, uint8_t why, const void* from) {
    if (c.misses < MISS_KEPT) {
        c.first[c.misses] = a;
        c.why[c.misses] = why;
        c.from[c.misses] = from;
    }
    ++c.misses;
}

void differs(ReadAcc acc, Counter& c, uint32_t a, uint32_t nat, uint32_t ee) {
    ++c.differs;
    if (g_differs_said++ < DIFFS_SAID)
        std::printf("[ld-read] differs: %s at %08x: native %08x, EE %08x\n", kNames[static_cast<size_t>(acc)], a, nat, ee);
}

// the native word at the word-aligned EE address `w`, with `r` the record holding it (looked up by the caller); false: a miss
bool word_of(const RecordRef& r, uint32_t w, Family f, Counter& c, uint32_t& out, const void* from) {
    if (!r) {
        miss(c, w, 0, from);
        return false;
    }
    if (!kind_serves(r.kind, f)) {
        miss(c, w, 1, from);
        return false;
    }
    RecordRef at = r;
    at.offset = w - r.ee;
    const void* slot = record_slot(at);
    if (slot == nullptr) {
        miss(c, w, 2, from);
        return false;
    }
    std::memcpy(&out, slot, 4);
    return true;
}

}  // namespace

ReadMode g_ld_read = mode_from_env();

// orig: (host) see level_read.h
bool emitter_row_held(uint32_t a, Vec4& out) {
    const uint32_t w = a & ~15u;
    const RecordRef r = record_at(w);
    if (r.kind != RecordKind::EMITTER || w + 16 > r.ee + r.size) return false;
    uint32_t v[4];
    read_native_words(w, v, 4, ReadAcc::EMITTER_ROW);
    out = read_detail::row_of(v);
    return true;
}
bool g_ld_read_check = check_from_env();

void set_read_mode(ReadMode m) {
    g_ld_read = m;
    if (m == ReadMode::NATIVE) g_native_seen = true;
}
void set_read_check(bool on) {
    g_ld_read_check = on;
    if (on) g_report_asked = true;
}

const char* read_acc_name(ReadAcc acc) { return static_cast<size_t>(acc) < N_ACC ? kNames[static_cast<size_t>(acc)] : "?"; }

// orig: (host) see level_read.h
uint32_t read_native_word(uint32_t a, ReadAcc acc) {
    g_native_seen = true;
    Counter& c = g_count[static_cast<size_t>(acc)];
    ++c.reads;
    const uint32_t w = a & ~3u;
    uint32_t v;
    if (!word_of(record_at(w), w, family_of(acc), c, v, RAC1_LD_CALLER)) return lwu(w);
    if (g_ld_read_check) {
        const uint32_t e = lwu(w);
        if (e != v) differs(acc, c, w, v, e);
    }
    return v;
}

namespace {
void words_from(uint32_t a, uint32_t* out, uint32_t n, ReadAcc acc, const void* from) {
    g_native_seen = true;
    Counter& c = g_count[static_cast<size_t>(acc)];
    const Family f = family_of(acc);
    RecordRef r;
    for (uint32_t k = 0; k < n; ++k) {
        ++c.reads;
        const uint32_t w = (a & ~3u) + 4 * k;
        if (!r || w < r.ee || w - r.ee >= r.size) r = record_at(w);
        if (!word_of(r, w, f, c, out[k], from)) {
            out[k] = lwu(w);
            continue;
        }
        if (g_ld_read_check) {
            const uint32_t e = lwu(w);
            if (e != out[k]) differs(acc, c, w, out[k], e);
        }
    }
}
}  // namespace

// orig: (host) see level_read.h
void read_native_words(uint32_t a, uint32_t* out, uint32_t n, ReadAcc acc) { words_from(a, out, n, acc, RAC1_LD_CALLER); }

// orig: (host) see level_read.h
void read_native_copy_row(uint32_t dst, uint32_t a, ReadAcc acc) {
    uint32_t w[4];
    words_from(a & ~15u, w, 4, acc, RAC1_LD_CALLER);
    const uint32_t d = dst & ~15u;
    for (uint32_t k = 0; k < 4; ++k) sw(d + 4 * k, w[k]);
}

namespace {
uint32_t table_word(const LevelTables* t, uint32_t k, uint32_t a, ReadAcc acc, const void* from) {
    g_native_seen = true;
    Counter& c = g_count[static_cast<size_t>(acc)];
    ++c.reads;
    if (t == nullptr || !t->held(k)) {
        miss(c, a, t == nullptr ? 3 : 2, from);
        return lwu(a);
    }
    const uint32_t v = t->word[k];
    if (g_ld_read_check) {
        const uint32_t e = lwu(a);
        if (e != v) differs(acc, c, a, v, e);
    }
    return v;
}
}  // namespace

// orig: (host) see level_read.h
uint32_t read_table_word(uint32_t k, uint32_t a, ReadAcc acc) { return table_word(registry_tables_current(), k, a, acc, RAC1_LD_CALLER); }

// orig: (host) see level_read.h
uint32_t read_level_table_word(int level, uint32_t k, uint32_t a, ReadAcc acc) {
    return table_word(registry_tables_at(level, a, k), k, a, acc, RAC1_LD_CALLER);
}

// orig: (host) see level_read.h (PathView's lookup, once)
void PathView::resolve(uint32_t a) {
    const RecordRef r = record_at(a);
    if (!r || !kind_serves(r.kind, Family::PATH)) return;
    rec_ = record_path(r);
    if (rec_ == nullptr) return;
    ee_ = r.ee;
    size_ = r.size;
    gen_ = g_ld_gen;
}

ReadStats read_stats(ReadAcc acc) {
    const Counter& c = g_count[static_cast<size_t>(acc)];
    return ReadStats{c.reads, c.misses, c.differs};
}
ReadStats read_stats_total() {
    ReadStats s;
    for (const Counter& c : g_count) {
        s.reads += c.reads;
        s.misses += c.misses;
        s.differs += c.differs;
    }
    return s;
}
void read_stats_reset() {
    g_count = {};
    g_differs_said = 0;
}

// orig: (host) see level_read.h
void read_report() {
    if (!g_native_seen || !g_report_asked) return;
    const ReadStats t = read_stats_total();
    std::printf("[ld-read] mode %s, check %s: %llu native reads (words), %llu misses read from EE, %llu differing\n",
                g_ld_read == ReadMode::NATIVE ? "native" : "ee", g_ld_read_check ? "on" : "off", static_cast<unsigned long long>(t.reads),
                static_cast<unsigned long long>(t.misses), static_cast<unsigned long long>(t.differs));
    for (size_t k = 0; k < N_ACC; ++k) {
        const Counter& c = g_count[k];
        if (c.misses == 0) continue;
        std::printf("[ld-read] miss: %s: %llu of %llu reads (first", kNames[k], static_cast<unsigned long long>(c.misses), static_cast<unsigned long long>(c.reads));
        for (size_t i = 0; i < MISS_KEPT && i < c.misses; ++i)
        {
            const long long d = static_cast<long long>(reinterpret_cast<uintptr_t>(c.from[i]) - reinterpret_cast<uintptr_t>(&read_report));
            std::printf(" %08x %s @%c%llx", c.first[i], kWhy[c.why[i]], d < 0 ? '-' : '+', static_cast<unsigned long long>(d < 0 ? -d : d));
        }
        std::printf(")\n");
    }
    if (t.misses != 0)
        std::printf("[ld-read] (a miss's @offset: its reader's code address from read_report's; addr2line -f at read_report's symbol + offset)\n");
    if (t.differs > DIFFS_SAID) std::printf("[ld-read] differs: %llu in all (the first %llu printed)\n", static_cast<unsigned long long>(t.differs), static_cast<unsigned long long>(DIFFS_SAID));
    {
        uint64_t looks = 0, missed = 0;
        for (size_t k = static_cast<size_t>(ReadAcc::TABLE_PATH); k < N_ACC; ++k) {
            looks += g_count[k].reads;
            missed += g_count[k].misses;
        }
        const TableStats s = table_stats();
        std::printf("[ld-read] tables: %llu lookups, %llu misses; ld_enter %llu / ld_leave %llu, a base enemy in a world %llu / %llu, ld_engine_take %llu / "
                    "ld_engine_restore %llu; words written %llu (%llu into a block swapped in: lost there too), carried over %llu\n",
                    static_cast<unsigned long long>(looks), static_cast<unsigned long long>(missed), static_cast<unsigned long long>(s.enters),
                    static_cast<unsigned long long>(s.leaves), static_cast<unsigned long long>(s.base_enters), static_cast<unsigned long long>(s.base_leaves),
                    static_cast<unsigned long long>(s.takes), static_cast<unsigned long long>(s.restores), static_cast<unsigned long long>(s.written),
                    static_cast<unsigned long long>(s.written_lost), static_cast<unsigned long long>(s.realigned));
        if (looks != 0) {
            std::printf("[ld-read] tables' lookups by accessor:");
            for (size_t k = static_cast<size_t>(ReadAcc::TABLE_PATH); k < N_ACC; ++k)
                if (g_count[k].reads != 0) std::printf(" %s %llu", kNames[k], static_cast<unsigned long long>(g_count[k].reads));
            std::printf("\n");
        }
    }
    std::fflush(stdout);
}

// orig: (host) see level_data.h. A level's own address site translates through its context when one exists and the level is
// not the loaded one (ovl_reloc.cpp's region_site_xlate), else as the loaded level's own; here Veldin's object is placed in the
// level's own addresses through the context's extents (ctx_level_addr: what the level's own literal is) and classified as the
// site's translation classifies it (the view of the level's registry: its copy; no view: the session's object). No context, or
// the loaded level: 0, the loaded level's tables (on its own level a site's literal is the loaded level's table: the same word)
uint32_t level_own_table(int level, LevelTable t) {
    if (level < 0 || level >= 32 || level == ovl_reloc_level() || !ctx_exists(level)) return 0;
    uint32_t veldin = LD_PATH_TABLE;
    switch (t) {
    case LevelTable::PATHS: veldin = LD_PATH_TABLE; break;
    case LevelTable::BOXES: veldin = LD_VOLUMES + 0x8; break;
    case LevelTable::SPHERES: veldin = LD_VOLUMES + 0x10; break;
    case LevelTable::CYLINDERS: veldin = LD_VOLUMES + 0x18; break;
    }
    const uint32_t a = ctx_level_addr(level, veldin);
    if (a == 0) return 0;
    uint32_t to = a;
    ctx_classify(level, a, &to);
    return to;
}

}  // namespace rac1::lvd
