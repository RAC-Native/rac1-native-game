// See cached_tables.h.
#include <game/ovl/cached_tables.h>

#include <formats/level_cache.h>
#include <game/level/level_cache_load.h>
#include <game/ovl/ovl_reloc.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/ee_memory.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <unordered_map>

namespace rac1::tables {

namespace {

namespace lc = level_cache;
namespace ot = overlay_tables;

// The tables this file holds, in this order
enum Tab : uint8_t { TALK, CLSR, CAMT, HNDL, kTabs };
constexpr uint32_t kIds[kTabs] = {lc::fourcc("TALK"), lc::fourcc("CLSR"), lc::fourcc("CAMT"), lc::fourcc("HNDL")};
constexpr const char* kTabNames[kTabs] = {"TALK", "CLSR", "CAMT", "HNDL"};
// the row size in words of the tables of rows ended by a -1 id (0: not rows)
constexpr uint32_t kRowWords[kTabs] = {0, 3, 5, 2};

constexpr size_t kReaders = static_cast<size_t>(Reader::Count), kWhys = static_cast<size_t>(Why::Count);
constexpr const char* kReaderNames[kReaders] = {"talkers_save", "level_slot_set", "talker_index", "class_update_fn_set",
                                                "type_fn", "camera_type_row", "camera_types_take", "sub_0028df58"};
constexpr Tab kReaderTab[kReaders] = {TALK, TALK, TALK, CLSR, CAMT, CAMT, CAMT, HNDL};
constexpr const char* kWhyNames[kWhys] = {
    "RAC1_CACHE_TABLES=0",
    "RAC1_LEVEL_CACHE=0",
    "no level's overlay with the translation now (the boot module, or the translation changed since the overlay load)",
    "a level mod's build (its own files)",
    "the level's cache file missing, stale or unreadable at the overlay load",
    "the file holds no such table",
    "an index outside the table",
    "a session's copy of the camera types (its heap), not the overlay's table",
};

// One table held: its words (little-endian on the disc, host order here) and, for rows ended by a -1 id, each id's first
// row before that end and the end row's index
struct Held {
    bool has = false;
    std::vector<uint32_t> w;
    std::unordered_map<int32_t, uint32_t> first;
    uint32_t end = 0;
};

struct State {
    bool on = false;            // a level's tables held
    uint32_t gen = 0xffffffffu;  // the translation's generation they are held for (g_ovl_gen)
    int level = -1;
    Why why = Why::NoOverlay;  // (not held: why)
    Held tab[kTabs];
};
State g_s;

// RAC1_CACHE_TABLES (kDefaultMode when not set)
constexpr bool kDefaultMode = true;
bool g_mode = [] {
    const char* e = std::getenv("RAC1_CACHE_TABLES");
    if (e == nullptr || *e == '\0') return kDefaultMode;
    return std::strcmp(e, "0") != 0;
}();
const bool g_mode_asked = std::getenv("RAC1_CACHE_TABLES") != nullptr;
bool g_check = [] {
    const char* e = std::getenv("RAC1_CACHE_TABLES_CHECK");
    return e != nullptr && *e != '\0' && std::strcmp(e, "0") != 0;
}();
bool g_check_seen = g_check;

uint64_t g_answers[kReaders] = {};
uint64_t g_memory[kReaders][kWhys] = {};
uint64_t g_compared = 0, g_differing = 0;
std::set<std::string> g_notes;  // (the overlay loads' fall-backs, once each)

// RAC1_LEVEL_CACHE (level_cache_load.cpp's switch, the same reading)
bool level_cache_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC1_LEVEL_CACHE");
        return e == nullptr || std::strcmp(e, "0") != 0;
    }();
    return on;
}

void note(int level, const std::string& s) {
    char b[24];
    std::snprintf(b, sizeof b, "planet%02d: ", level);
    g_notes.insert(b + s);
}

// orig: (helper) the held table `t` for reader `who` now, or null (the read of the game's memory counted)
const Held* held(Tab t, Reader who) {
    Why why;
    if (!g_mode) why = Why::Off;
    else if (g_s.gen != g_ovl_gen) why = Why::NoOverlay;
    else if (!g_s.on) why = g_s.why;
    else if (!g_s.tab[t].has) why = Why::NoTable;
    else return &g_s.tab[t];
    ++g_memory[static_cast<size_t>(who)][static_cast<size_t>(why)];
    return nullptr;
}

void outside(Reader who) { ++g_memory[static_cast<size_t>(who)][static_cast<size_t>(Why::Outside)]; }

// orig: (helper) the row of `key` in a held table of rows ended by -1: the first with that id, else the end row
uint32_t row_of(const Held& h, int32_t key) {
    const auto it = h.first.find(key);
    return it != h.first.end() ? it->second : h.end;
}

bool same_stamp(const lc::Stamp& a, const lc::Stamp& b) {
    return a.serial == b.serial && a.region == b.region && a.fingerprint == b.fingerprint;
}

}  // namespace

// orig: (host) see cached_tables.h
void drop() {
    g_s.on = false;
    g_s.why = Why::NoOverlay;
    for (Held& h : g_s.tab) h = Held{};
}

// orig: (host) see cached_tables.h
bool hold(int level, const std::vector<ot::Table>& tables) {
    drop();
    g_s.gen = g_ovl_gen;
    g_s.level = level;
    for (const ot::Table& t : tables) {
        if (ovl_xlate_data(t.veldin) != t.level_addr) {
            drop();
            return false;
        }
        for (int k = 0; k < kTabs; ++k) {
            if (t.id != kIds[k]) continue;
            Held h;
            h.w.resize(t.bytes.size() / 4);
            for (size_t i = 0; i < h.w.size(); ++i) h.w[i] = lc::rd_le32(&t.bytes[4 * i]);
            bool ok = true;
            if (const uint32_t rw = kRowWords[k]; rw != 0) {
                ok = false;
                for (uint32_t r = 0; (r + 1) * rw <= h.w.size(); ++r) {
                    const int32_t id = static_cast<int32_t>(h.w[r * rw]);
                    if (id == -1) {
                        h.end = r;
                        ok = true;
                        break;
                    }
                    h.first.emplace(id, r);  // (the first row of an id: emplace keeps it)
                }
            }
            h.has = ok;
            g_s.tab[k] = std::move(h);
        }
    }
    g_s.on = true;
    return true;
}

// orig: (host) see cached_tables.h
void overlay_loaded(int level) {
    drop();
    g_s.gen = g_ovl_gen;
    g_s.level = level;
    if (!g_mode) {
        g_s.why = Why::Off;
        return;
    }
    if (!level_cache_on()) {
        g_s.why = Why::CacheOff;
        return;
    }
    if (level < 0 || level > 18 || ovl_reloc_level() != level) {
        g_s.why = Why::NoOverlay;
        return;
    }
    if (disc_level_redirected(level) >= 0) {
        g_s.why = Why::LevelMod;
        note(level, "a level mod's build is played: its tables read from the game's memory");
        return;
    }
    // (a file read once per level and disc: kept while its stamp holds)
    struct Memo {
        lc::Stamp stamp;
        std::vector<ot::Table> tables;
    };
    static std::map<int, Memo> memo;
    lc::Stamp stamp;
    std::string why;
    if (!level_cache_stamp(level, stamp, why)) {
        g_s.why = Why::NoFile;
        note(level, why);
        return;
    }
    auto it = memo.find(level);
    if (it == memo.end() || !same_stamp(it->second.stamp, stamp)) {
        std::vector<ot::Table> t;
        if (!level_cache_read(lc::file_path(level_cache_dir(), level).string(), {}, level, stamp, t, why)) {
            g_s.why = Why::NoFile;
            note(level, why);
            return;
        }
        it = memo.insert_or_assign(level, Memo{stamp, std::move(t)}).first;
    }
    if (!hold(level, it->second.tables)) {
        g_s.gen = g_ovl_gen;
        g_s.why = Why::NoFile;
        note(level, "a table is not where the translation places it");
    }
}

// orig: (host) see cached_tables.h
bool mode() { return g_mode; }
void set_mode(bool on) { g_mode = on; }
bool check_on() { return g_check; }
void set_check(bool on) {
    g_check = on;
    g_check_seen = g_check_seen || on;
}

// orig: (host) see cached_tables.h
bool talker_first(uint32_t i, int32_t& out, Reader who) {
    const Held* h = held(TALK, who);
    if (h == nullptr) return false;
    if (i >= h->w.size()) {
        outside(who);
        return false;
    }
    out = static_cast<int32_t>(h->w[i]);
    ++g_answers[static_cast<size_t>(who)];
    return true;
}

// orig: (host) see cached_tables.h
bool class_row(int32_t cls, ClassRow& out) {
    const Held* h = held(CLSR, Reader::ClassUpdateFnSet);
    if (h == nullptr) return false;
    const uint32_t k = row_of(*h, cls);
    out.k = k;
    out.fn = h->w[k * 3 + 1];
    out.word = h->w[k * 3 + 2];
    ++g_answers[static_cast<size_t>(Reader::ClassUpdateFnSet)];
    return true;
}

// orig: (host) see cached_tables.h
bool camera_type_index(int32_t type, int32_t& out, Reader who) {
    const Held* h = held(CAMT, who);
    if (h == nullptr) return false;
    out = static_cast<int32_t>(row_of(*h, type));
    ++g_answers[static_cast<size_t>(who)];
    return true;
}

// orig: (host) see cached_tables.h
bool camera_type_word(int32_t off, uint32_t& out, Reader who) {
    const Held* h = held(CAMT, who);
    if (h == nullptr) return false;
    if (off < 0 || (off & 3) != 0 || static_cast<size_t>(off / 4) >= h->w.size()) {
        outside(who);
        return false;
    }
    out = h->w[static_cast<size_t>(off / 4)];
    ++g_answers[static_cast<size_t>(who)];
    return true;
}

// orig: (host) see cached_tables.h
bool handler_row(uint32_t record, HandlerRow& out) {
    const Held* h = held(HNDL, Reader::HandlerSet);
    if (h == nullptr) return false;
    // (the original reads the record's id only when the first row's id is not -1: row 0 then, row_of's end row)
    const uint32_t k = h->end == 0 ? 0u : row_of(*h, ee_read<int16_t>(record));
    out.k = k;
    out.fn = h->w[k * 2 + 1];
    ++g_answers[static_cast<size_t>(Reader::HandlerSet)];
    return true;
}

// orig: (host) see cached_tables.h
void note_memory_read(Reader who, Why why) { ++g_memory[static_cast<size_t>(who)][static_cast<size_t>(why)]; }

// orig: (host) see cached_tables.h
bool compare(Reader who, const char* what, uint32_t arg, uint32_t cache, uint32_t memory) {
    ++g_compared;
    if (cache == memory) return true;
    if (++g_differing <= 50)
        std::printf("[cache-tables] differs: %s %s (%s %#x) on level %d: the cache %08x, memory %08x\n", kTabNames[kReaderTab[static_cast<size_t>(who)]],
                    kReaderNames[static_cast<size_t>(who)], what, arg, g_s.level, cache, memory);
    return false;
}

// orig: (host) see cached_tables.h
Stats stats() {
    Stats s;
    for (size_t r = 0; r < kReaders; ++r) {
        s.answers += g_answers[r];
        for (size_t w = 0; w < kWhys; ++w) s.memory += g_memory[r][w];
    }
    s.compared = g_compared;
    s.differing = g_differing;
    return s;
}
uint64_t memory_reads(Reader who, Why why) { return g_memory[static_cast<size_t>(who)][static_cast<size_t>(why)]; }
void stats_reset() {
    std::memset(g_answers, 0, sizeof g_answers);
    std::memset(g_memory, 0, sizeof g_memory);
    g_compared = g_differing = 0;
}

// orig: (host) see cached_tables.h
void report() {
    if (!g_mode_asked && !g_check_seen) return;
    const Stats s = stats();
    std::printf("[cache-tables] mode %d, check %s: %llu answers from the cache, %llu reads of the game's memory, %llu compared, %llu differing\n",
                g_mode ? 1 : 0, g_check ? "on" : "off", static_cast<unsigned long long>(s.answers), static_cast<unsigned long long>(s.memory),
                static_cast<unsigned long long>(s.compared), static_cast<unsigned long long>(s.differing));
    for (size_t r = 0; r < kReaders; ++r) {
        if (g_answers[r] != 0)
            std::printf("[cache-tables] cache: %s %s: %llu\n", kTabNames[kReaderTab[r]], kReaderNames[r], static_cast<unsigned long long>(g_answers[r]));
        for (size_t w = 0; w < kWhys; ++w)
            if (g_memory[r][w] != 0)
                std::printf("[cache-tables] memory: %s %s: %llu (%s)\n", kTabNames[kReaderTab[r]], kReaderNames[r], static_cast<unsigned long long>(g_memory[r][w]),
                            kWhyNames[w]);
    }
    for (const std::string& n : g_notes) std::printf("[cache-tables] note: %s\n", n.c_str());
    if (s.differing > 50) std::printf("[cache-tables] (%llu more differences not listed)\n", static_cast<unsigned long long>(s.differing - 50));
}

}  // namespace rac1::tables
