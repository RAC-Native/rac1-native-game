// Oracle batch 545 (#150 stage 5, task LD4): the level data's typed read API (src/game/level/level_read.h) with
// RAC1_LD_READ=ee against native - a host check at the boundary, no original code run. On the level after its setup
// (level_setup_body; the base registry built by gameplay_load) and again after one gameplay frame:
//  - every record of every kind of the base registry (each path and its points, each rail's spine, each volume, each shape of
//    the three lists, each level camera, each rail): every accessor of its family (the word reads at every word and half,
//    the rows, the named fields: path_n, path_head, path_pt, path_lane(_bits), PathView, shape_row / _centre / _mat /
//    _to_unit, volume_radius, camera_pos / _type / _rot / _data_of, rail_centre / _reach / _spine / _loop, the copy_row forms
//    into the test area) gives the same bits with ee and with native, and native reads no word from EE but a rail's +0x18 /
//    +0x1c (not held: counted as misses, one each);
//  - the check mode: a word of each kind changed in EE by hand (not through level_write.h) is reported by the native read
//    ("[ld-read] differs", counted), which returns the native word; put back;
//  - a miss: a native read at an address no record holds (the test area) returns the EE word and is counted by its accessor;
//  - the pull: EE words of each kind changed by hand, then registry_pull_from_ee: native follows (the new words, no
//    difference); a PathView made before the pull reads the new words too (its generation is gone); put back and pulled;
//  - the cost: a pull's time and a native read's against an ee read's (printed, not checked);
//  - the level-aware form (lvd::of_level): every level's own view with no session is the loaded level's tables, and on its own
//    level each level-own literal it replaces in the game's code names the same words;
//  - the tables' lookups (level_data.h with native: the current registry's tables, level_registry.h): every lookup and count
//    ee against native, misses only at the words the tables do not hold; the check mode on a planted table word; a case's table
//    words pulled (and one the pull cannot hold read from EE); a section's rail table read from EE; the swaps' hooks followed;
//    a lookup's cost (printed).
// Run: ORACLE_LEVEL=N build/tests/ovl_oracle --batch 545, N = 0 .. 18.

#include "ovl_oracle.h"

#include <game/level/level_data.h>
#include <game/level/level_read.h>
#include <game/level/level_registry.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace rac1::oracle {

namespace {

bool fail(const char* what, const std::string& why) {
    std::printf("%-26s FAIL: %s\n", what, why.c_str());
    ++g_fail;
    return false;
}

void level_setup() {
    veldin_boot();
    level_setup_body(1, 0);
}

// a record of the base registry: its kind's name, its EE address, its size
struct Rec {
    const char* kind;
    int fam;  // 0 path, 1 shape, 2 volume, 3 camera, 4 rail
    uint32_t ee, size;
    int32_t points;  // a path's parsed points
};

std::vector<Rec> records() {
    std::vector<Rec> v;
    const lvd::LevelRegistry* r = lvd::registry_base();
    if (r == nullptr) return v;
    for (size_t i = 0; i < r->paths.size() && i < r->path_ee.size(); ++i)
        if (r->path_ee[i] != 0) v.push_back({"path", 0, r->path_ee[i], 0x10 + 0x10 * static_cast<uint32_t>(r->paths[i].points.size()), static_cast<int32_t>(r->paths[i].points.size())});
    for (size_t i = 0; i < r->rails.size() && i < r->spine_ee.size(); ++i)
        if (r->spine_ee[i] != 0)
            v.push_back({"rail spine", 0, r->spine_ee[i], 0x10 + 0x10 * static_cast<uint32_t>(r->rails[i].spine.points.size()), static_cast<int32_t>(r->rails[i].spine.points.size())});
    for (size_t i = 0; i < r->volumes.size() && i < r->volume_ee.size(); ++i) v.push_back({"volume", 2, r->volume_ee[i], 0x90, 0});
    for (int l = 0; l < 3; ++l)
        for (size_t i = 0; i < r->shapes[l].size() && i < r->shape_ee[l].size(); ++i) v.push_back({l == 0 ? "box" : l == 1 ? "sphere" : "cylinder", 1, r->shape_ee[l][i], 0x80, 0});
    for (size_t i = 0; i < r->cameras.size() && i < r->camera_ee.size(); ++i) v.push_back({"camera", 3, r->camera_ee[i], 0x20, 0});
    for (size_t i = 0; i < r->rails.size() && i < r->rail_ee.size(); ++i) v.push_back({"rail", 4, r->rail_ee[i], 0x20, 0});
    return v;
}

void put_bits(std::vector<uint32_t>& out, const Vec4& v) {
    uint32_t w[4];
    std::memcpy(w, &v, 16);
    out.insert(out.end(), w, w + 4);
}
void put_mat(std::vector<uint32_t>& out, const Mat4& m) {
    uint32_t w[16];
    std::memcpy(w, &m, 64);
    out.insert(out.end(), w, w + 16);
}

// every accessor's value for record `r`, in the current mode (bits, in a fixed order)
std::vector<uint32_t> values(const Rec& r) {
    std::vector<uint32_t> o;
    using U = uint32_t (*)(uint32_t);
    using S = int32_t (*)(uint32_t);
    using F = float (*)(uint32_t);
    using H = uint16_t (*)(uint32_t);
    using HS = int16_t (*)(uint32_t);
    using R = Vec4 (*)(uint32_t);
    using C = void (*)(uint32_t, uint32_t);
    static const U u[5] = {lvd::path_u32, lvd::shape_u32, lvd::volume_u32, lvd::camera_u32, lvd::rail_u32};
    static const S s[5] = {lvd::path_s32, lvd::shape_s32, lvd::volume_s32, lvd::camera_s32, lvd::rail_s32};
    static const F f[5] = {lvd::path_f32, lvd::shape_f32, lvd::volume_f32, lvd::camera_f32, lvd::rail_f32};
    static const H h[5] = {lvd::path_u16, lvd::shape_u16, lvd::volume_u16, lvd::camera_u16, lvd::rail_u16};
    static const HS hs[5] = {lvd::path_s16, lvd::shape_s16, lvd::volume_s16, lvd::camera_s16, lvd::rail_s16};
    static const R row[5] = {lvd::path_row, lvd::shape_row, lvd::volume_row, lvd::camera_row, lvd::rail_row};
    static const C cp[5] = {lvd::path_copy_row, lvd::shape_copy_row, lvd::volume_copy_row, lvd::camera_copy_row, lvd::rail_copy_row};
    const int k = r.fam;
    const uint32_t words = r.fam == 4 ? 0x18 : r.size;  // (a rail's +0x18 / +0x1c: the misses' check)
    for (uint32_t off = 0; off < words; off += 4) {
        const uint32_t a = r.ee + off;
        o.push_back(u[k](a));
        o.push_back(static_cast<uint32_t>(s[k](a)));
        o.push_back(std::bit_cast<uint32_t>(f[k](a)));
        o.push_back(h[k](a));
        o.push_back(h[k](a + 2));
        o.push_back(static_cast<uint32_t>(static_cast<int32_t>(hs[k](a + 2))));
    }
    for (uint32_t off = 0; off + 16 <= words; off += 16) {
        put_bits(o, row[k](r.ee + off));
        cp[k](OUT, r.ee + off);
        for (uint32_t i = 0; i < 4; ++i) o.push_back(lwu(OUT + 4 * i));
    }
    switch (r.fam) {
    case 0: {
        o.push_back(static_cast<uint32_t>(lvd::path_n(r.ee)));
        for (int32_t i = 0; i < 3; ++i) o.push_back(lvd::path_head(r.ee, i));
        const lvd::PathView pv(r.ee);
        o.push_back(static_cast<uint32_t>(pv.n()));
        for (int32_t p = 0; p < r.points; ++p) {
            put_bits(o, lvd::path_pt(r.ee, p));
            put_bits(o, pv.row(lvd::path_pt_addr(r.ee, p)));
            for (int32_t l = 0; l < 4; ++l) {
                o.push_back(lvd::path_lane_bits(r.ee, p, l));
                o.push_back(std::bit_cast<uint32_t>(lvd::path_lane(r.ee, p, l)));
                o.push_back(pv.u32(lvd::path_pt_addr(r.ee, p) + 4 * static_cast<uint32_t>(l)));
                o.push_back(std::bit_cast<uint32_t>(pv.f32(lvd::path_pt_addr(r.ee, p) + 4 * static_cast<uint32_t>(l))));
            }
        }
        for (uint32_t off = 0; off < 0x10; off += 4) o.push_back(pv.u32(r.ee + off));
        break;
    }
    case 1:
        for (int32_t i = 0; i < 8; ++i) put_bits(o, lvd::shape_row(r.ee, i));
        put_bits(o, lvd::shape_centre(r.ee));
        put_mat(o, lvd::shape_mat(r.ee));
        put_mat(o, lvd::shape_to_unit(r.ee));
        break;
    case 2:
        for (int32_t i = 0; i < 9; ++i) put_bits(o, lvd::volume_row(r.ee, i));
        put_bits(o, lvd::volume_centre(r.ee));
        put_mat(o, lvd::volume_mat(r.ee));
        put_mat(o, lvd::volume_to_unit(r.ee));
        o.push_back(std::bit_cast<uint32_t>(lvd::volume_radius(r.ee)));
        // (a volume's first 0x80 bytes through the shapes' accessors: the same layout)
        put_bits(o, lvd::shape_centre(r.ee));
        break;
    case 3:
        put_bits(o, lvd::camera_pos(r.ee));
        o.push_back(static_cast<uint32_t>(lvd::camera_type(r.ee)));
        put_bits(o, lvd::camera_rot(r.ee));
        o.push_back(lvd::camera_data_of(r.ee));
        break;
    default: {
        put_bits(o, lvd::rail_centre(r.ee));
        o.push_back(std::bit_cast<uint32_t>(lvd::rail_reach(r.ee)));
        o.push_back(lvd::rail_spine(r.ee));
        o.push_back(static_cast<uint32_t>(lvd::rail_loop(r.ee)));
        break;
    }
    }
    return o;
}

struct ModeScope {
    const lvd::ReadMode mode = lvd::read_mode();
    const bool check = lvd::read_check();
    ~ModeScope() {
        lvd::set_read_mode(mode);
        lvd::set_read_check(check);
    }
};

// every record's accessors: ee against native (the check mode on and off), and the misses only where expected
bool check_equal(const char* name) {
    const ModeScope keep;
    const std::vector<Rec> recs = records();
    if (recs.empty()) return fail(name, "no record");
    size_t values_n = 0, kinds[5] = {};
    for (int pass = 0; pass < 2; ++pass) {
        lvd::set_read_check(pass == 1);
        const lvd::ReadStats before = lvd::read_stats_total();
        for (const Rec& r : recs) {
            lvd::set_read_mode(lvd::ReadMode::EE);
            const std::vector<uint32_t> e = values(r);
            lvd::set_read_mode(lvd::ReadMode::NATIVE);
            const std::vector<uint32_t> n = values(r);
            if (e.size() != n.size()) return fail(name, "value counts differ");
            for (size_t i = 0; i < e.size(); ++i)
                if (e[i] != n[i]) {
                    char b[160];
                    std::snprintf(b, sizeof b, "%s at %08x: value %zu: ee %08x, native %08x (check %s)", r.kind, r.ee, i, e[i], n[i], pass ? "on" : "off");
                    return fail(name, b);
                }
            if (pass == 0) {
                values_n += e.size();
                ++kinds[r.fam];
            }
        }
        lvd::set_read_mode(lvd::ReadMode::NATIVE);
        // the rails' +0x18 / +0x1c: not held, a miss each (rail_u32)
        size_t rails = 0;
        for (const Rec& r : recs)
            if (r.fam == 4) {
                if (lvd::rail_u32(r.ee + 0x18) != lwu(r.ee + 0x18) || lvd::rail_u32(r.ee + 0x1c) != lwu(r.ee + 0x1c)) return fail(name, "a rail's +0x18 / +0x1c");
                ++rails;
            }
        const lvd::ReadStats after = lvd::read_stats_total();
        if (after.misses - before.misses != 2 * rails) {
            char b[120];
            std::snprintf(b, sizeof b, "%llu misses, %zu expected (the rails' unheld words)", static_cast<unsigned long long>(after.misses - before.misses), 2 * rails);
            return fail(name, b);
        }
        if (after.differs != before.differs) return fail(name, "the check mode found a difference");
    }
    std::printf("%-26s ok: %zu records (%zu paths and spines, %zu shapes, %zu volumes, %zu cameras, %zu rails), %zu values alike with ee and native\n", name,
                recs.size(), kinds[0], kinds[1], kinds[2], kinds[3], kinds[4], values_n);
    return true;
}

// a word of each kind changed in EE by hand: the check mode reports it, the native read gives the native word; a miss
bool check_mode(const char* name) {
    const ModeScope keep;
    const std::vector<Rec> recs = records();
    lvd::set_read_mode(lvd::ReadMode::NATIVE);
    lvd::set_read_check(true);
    int planted = 0, found = 0;
    for (int fam = 0; fam < 5; ++fam) {
        const Rec* r = nullptr;
        for (const Rec& x : recs)
            if (x.fam == fam && (fam != 0 || x.points > 0)) {
                r = &x;
                break;
            }
        if (r == nullptr) continue;
        const uint32_t a = fam == 0 ? r->ee + 0x18 : fam == 4 ? r->ee + 0xc : fam == 3 ? r->ee + 0x10 : r->ee + 0x30;
        const uint32_t keep_w = lwu(a);
        w32(a, keep_w ^ 0x00400000u);
        ++planted;
        const uint64_t d0 = lvd::read_stats_total().differs;
        uint32_t got = 0;
        switch (fam) {
        case 0: got = lvd::path_lane_bits(r->ee, 0, 2); break;
        case 1: got = lvd::shape_u32(a); break;
        case 2: got = std::bit_cast<uint32_t>(lvd::volume_centre(r->ee).x); break;
        case 3: got = lvd::camera_u32(a); break;
        default: got = std::bit_cast<uint32_t>(lvd::rail_reach(r->ee)); break;
        }
        if (lvd::read_stats_total().differs == d0 + 1 && got == keep_w) ++found;
        w32(a, keep_w);
    }
    // a miss: the test area holds no record
    w32(T4, 0x12345678u);
    const uint64_t m0 = lvd::read_stats(lvd::ReadAcc::PATH_U32).misses;
    const bool miss_ok = lvd::path_u32(T4) == 0x12345678u && lvd::read_stats(lvd::ReadAcc::PATH_U32).misses == m0 + 1;
    if (planted == 0) return fail(name, "no record");
    if (found != planted) return fail(name, std::to_string(found) + " of " + std::to_string(planted) + " planted differences reported");
    if (!miss_ok) return fail(name, "a miss not read from EE or not counted");
    std::printf("%-26s ok: %d planted differences reported (the native word returned), a miss read from EE and counted\n", name, planted);
    return true;
}

// EE words of each kind changed by hand, then the pull: native follows; a PathView made before reads the new words
bool check_pull(const char* name) {
    const ModeScope keep;
    const std::vector<Rec> recs = records();
    lvd::set_read_mode(lvd::ReadMode::NATIVE);
    lvd::set_read_check(true);
    std::vector<std::pair<uint32_t, uint32_t>> at;  // (address, the word it had)
    uint32_t path = 0;
    for (int fam = 0; fam < 5; ++fam)
        for (const Rec& x : recs)
            if (x.fam == fam && (fam != 0 || x.points > 1)) {
                const uint32_t a = fam == 0 ? x.ee + 0x24 : fam >= 3 ? x.ee + 0x4 : x.ee + 0x34;
                if (fam == 0 && path == 0) path = x.ee;
                at.emplace_back(a, lwu(a));
                break;
            }
    if (at.empty()) return fail(name, "no record");
    const lvd::PathView view(path != 0 ? path : at[0].first);
    for (auto& [a, w] : at) w32(a, w ^ 0x00010000u);
    const uint64_t d0 = lvd::read_stats_total().differs;
    lvd::registry_pull_from_ee();
    bool ok = true;
    for (auto& [a, w] : at) {
        const lvd::RecordRef r = lvd::record_at(a);
        uint32_t n = 0;
        switch (r.kind) {
        case lvd::RecordKind::PATH: case lvd::RecordKind::SPINE: case lvd::RecordKind::ADDED_PATH: n = lvd::path_u32(a); break;
        case lvd::RecordKind::SHAPE: n = lvd::shape_u32(a); break;
        case lvd::RecordKind::VOLUME: n = lvd::volume_u32(a); break;
        case lvd::RecordKind::CAMERA: n = lvd::camera_u32(a); break;
        case lvd::RecordKind::RAIL: n = lvd::rail_u32(a); break;
        default: ok = false;
        }
        if (n != (w ^ 0x00010000u)) ok = false;
    }
    if (path != 0 && view.u32(path + 0x24) != lwu(path + 0x24)) ok = false;
    for (auto& [a, w] : at) w32(a, w);
    lvd::registry_pull_from_ee();
    for (auto& [a, w] : at)
        if (lvd::record_at(a).kind == lvd::RecordKind::PATH && lvd::path_u32(a) != w) ok = false;
    if (lvd::read_stats_total().differs != d0) ok = false;
    if (!ok) return fail(name, "native does not follow the pulled EE words");
    std::printf("%-26s ok: %zu words changed in EE, pulled: native follows (a view made before too); put back, pulled\n", name, at.size());
    return true;
}

// the path table's slots past the count (printed only: a reader handed such a slot's address reads EE, a miss)
void report_table(const char* name) {
    const int32_t n = lvd::path_count();
    int past = 0, held = 0;
    std::string first;
    for (int32_t i = std::max(n, 0); i < 176; ++i) {
        const uint32_t a = lvd::path(i);
        if (a == 0) continue;
        ++past;
        if (lvd::record_at(a)) ++held;
        if (past <= 4) {
            char b[24];
            std::snprintf(b, sizeof b, " %d:%08x", i, a);
            first += b;
        }
    }
    std::printf("%-26s ok: %d paths; %d slots past the count non-zero (%d of them inside a record)%s\n", name, n, past, held, first.c_str());
}

// the cost of a pull and of a read (printed only)
void report_cost(const char* name) {
    const ModeScope keep;
    lvd::set_read_check(false);
    const std::vector<Rec> recs = records();
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 50; ++i) lvd::registry_pull_from_ee();
    const double pull_us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 50.0;
    double ns[2] = {};
    uint64_t words = 0;
    uint32_t sink = 0;
    for (int m = 0; m < 2; ++m) {
        lvd::set_read_mode(m == 0 ? lvd::ReadMode::EE : lvd::ReadMode::NATIVE);
        words = 0;
        const auto t1 = std::chrono::steady_clock::now();
        for (int pass = 0; pass < 20; ++pass)
            for (const Rec& r : recs)
                if (r.fam == 0)
                    for (uint32_t off = 0; off < r.size; off += 4, ++words) sink += lvd::path_u32(r.ee + off);
        ns[m] = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t1).count() / static_cast<double>(words ? words : 1);
    }
    std::printf("%-26s ok: a pull %.1f us (%zu records); a path word read %.1f ns ee, %.1f ns native (%llu words a pass; %08x)\n", name, pull_us, recs.size(),
                ns[0], ns[1], static_cast<unsigned long long>(words / 20), sink & 0u);
}

// the level-aware form (lvd::of_level): with no session (the oracle's), every level's own view is the loaded level's tables;
// on its own level each level-own literal of the game's code (L<n>_ADDR of the path table, a shape list's pointer) names the
// same words as the form that replaces it
bool check_of_level(const char* name) {
    int words = 0, sites = 0;
    std::string bad;
    for (int l = 0; l < 19 && bad.empty(); ++l) {
        const lvd::LevelView v = lvd::of_level(l);
        if (lvd::level_own_table(l, lvd::LevelTable::PATHS) != 0 || lvd::level_own_table(l, lvd::LevelTable::BOXES) != 0) bad = "a level's own table without a session";
        for (int32_t i = 0; i < 176 && bad.empty(); ++i, ++words)
            if (v.path(i) != lvd::path(i)) bad = "of_level(" + std::to_string(l) + ").path(" + std::to_string(i) + ")";
        for (int k = 0; k < 3 && bad.empty(); ++k, ++words) {
            const lvd::BoxList list = static_cast<lvd::BoxList>(k);
            if (v.box_list(list) != lvd::box_list(list) || v.box(list, 3) != lvd::box(list, 3)) bad = "of_level(" + std::to_string(l) + ").box_list";
        }
    }
    const auto paths = [&](int l, uint32_t table) {
        for (int32_t i = 0; i < 176 && bad.empty(); ++i, ++words)
            if (lwu(table + static_cast<uint32_t>(i) * 4) != lvd::of_level(l).path(i)) bad = "the level's literal path table, entry " + std::to_string(i);
        ++sites;
    };
    const auto list = [&](int l, uint32_t word, lvd::BoxList k) {
        if (lwu(word) != lvd::of_level(l).box_list(k)) bad = "the level's literal shape list";
        ++words;
        ++sites;
    };
    switch (g_oracle_level) {
    case 1: paths(1, LVL_ADDR(1, 0x001b0930u)); list(1, LVL_ADDR(1, 0x001600ecu), lvd::BOXES); break;
    case 2: list(2, LVL_ADDR(2, 0x001600fcu), lvd::CYLINDERS); break;
    case 5: paths(5, LVL_ADDR(5, 0x001b0930u)); break;
    case 7: list(7, LVL_ADDR(7, 0x001600ecu), lvd::BOXES); break;
    case 16: paths(16, LVL_ADDR(16, 0x001b0930u)); break;
    default: break;
    }
    if (!bad.empty()) return fail(name, bad);
    std::printf("%-26s ok: 19 levels' own views are the loaded tables (no session); %d level-own literal sites equal; %d words\n", name, sites, words);
    return true;
}

// ---- the tables' lookups (level_data.h with RAC1_LD_READ=native: the current registry's tables) ----

// one lookup: its name, its table word (TW_N: none), its value in the current mode
struct Look {
    std::string name;
    uint32_t k;
    uint32_t v;
};
// every lookup and count of the facade on the loaded level, in the current mode
std::vector<Look> lookups() {
    std::vector<Look> o;
    for (int32_t i = -1; i < 178; ++i) o.push_back({"path(" + std::to_string(i) + ")", static_cast<uint32_t>(i) < 176 ? lvd::TW_PATH + static_cast<uint32_t>(i) : static_cast<uint32_t>(lvd::TW_N), lvd::path(i)});
    o.push_back({"path_count", lvd::TW_PATH_COUNT, static_cast<uint32_t>(lvd::path_count())});
    o.push_back({"path_data", lvd::TW_PATH_DATA, lvd::path_data()});
    o.push_back({"volume_count", lvd::TW_VOLUME_COUNT, static_cast<uint32_t>(lvd::volume_count())});
    o.push_back({"volume(0)", lvd::TW_VOLUMES, lvd::volume(0)});
    o.push_back({"volume(5)", lvd::TW_VOLUMES, lvd::volume(5)});
    for (int l = 0; l < 3; ++l) {
        const lvd::BoxList list = static_cast<lvd::BoxList>(l);
        const uint32_t pk = lvd::TW_BOXES + 2 * static_cast<uint32_t>(l);
        o.push_back({"box_count(" + std::to_string(l) + ")", pk + 1, static_cast<uint32_t>(lvd::box_count(list))});
        o.push_back({"box_list(" + std::to_string(l) + ")", pk, lvd::box_list(list)});
        o.push_back({"box(" + std::to_string(l) + ", 3)", pk, lvd::box(list, 3)});
    }
    o.push_back({"camera_count", lvd::TW_CAMERA_COUNT, static_cast<uint32_t>(lvd::camera_count())});
    o.push_back({"rail_count", lvd::TW_RAIL_COUNT, static_cast<uint32_t>(lvd::rail_count())});
    const int32_t cams = std::clamp(lvd::camera_count(), 0, 64), rails = std::clamp(lvd::rail_count(), 0, 64);
    for (int32_t i = 0; i < cams; ++i) o.push_back({"camera(" + std::to_string(i) + ")", lvd::TW_CAMERAS, lvd::camera(i)});
    for (int32_t i = 0; i < rails; ++i) o.push_back({"rail(" + std::to_string(i) + ")", lvd::TW_RAILS, lvd::rail(i)});
    return o;
}
// the table words a lookup of the list reads (a count's pointer, for the count's word held)
uint32_t expected_misses(const std::vector<Look>& v) {
    const lvd::LevelTables* t = lvd::registry_tables_current();
    uint32_t n = 0;
    for (const Look& x : v) n += t == nullptr || !t->held(x.k) ? 1u : 0u;
    return n;
}
const char* const kTableObj[7] = {"paths", "volumes", "boxes", "spheres", "cylinders", "cameras", "rails"};

// every lookup and count ee against native (check off and on): the same words; the misses those of the words the registry's
// tables do not hold, and those only: a slot outside the table's 176, a slot past the count that holds a word, an object the
// level's gameplay file does not have (its words are what the memory held); camera_data(i) the entry's +0x1c in both modes
bool check_tables_equal(const char* name) {
    const ModeScope keep;
    const lvd::LevelRegistry* r = lvd::registry_base();
    const lvd::LevelTables* t = lvd::registry_tables_current();
    if (r == nullptr || t != &r->tables) return fail(name, "the current tables are not the base registry's");
    // what must be held: the slots below the count, the 0 slots past it, every word of an object the file has
    std::string why;
    const int32_t n = lw(OV(0x00160104));
    for (int32_t i = 0; i < 176 && why.empty(); ++i)
        if (r->has_paths && (i < n || lwu(OV(0x001b04b0) + 4 * static_cast<uint32_t>(i)) == 0) && !t->held(lvd::TW_PATH + static_cast<uint32_t>(i))) why = "path slot " + std::to_string(i) + " not held";
    if (why.empty() && r->has_paths && (!t->held(lvd::TW_PATH_COUNT) || !t->held(lvd::TW_PATH_DATA) || t->word[lvd::TW_PATH_COUNT] != r->paths.size())) why = "the path count";
    const bool has[6] = {r->has_volumes, r->has_shapes[0], r->has_shapes[1], r->has_shapes[2], r->has_cameras, r->has_rails};
    const size_t count[6] = {r->volumes.size(), r->shapes[0].size(), r->shapes[1].size(), r->shapes[2].size(), r->cameras.size(), r->rails.size()};
    const uint32_t ptr[6] = {lvd::TW_VOLUMES, lvd::TW_BOXES, lvd::TW_SPHERES, lvd::TW_CYLINDERS, lvd::TW_CAMERAS, lvd::TW_RAILS};
    std::string unheld;
    for (int j = 0; j < 6 && why.empty(); ++j) {
        if (has[j] && (!t->held(ptr[j]) || !t->held(ptr[j] + 1) || t->word[ptr[j] + 1] != count[j])) why = std::string(kTableObj[j + 1]) + "' words not held";
        if (!has[j]) unheld += std::string(unheld.empty() ? "" : ", ") + kTableObj[j + 1];
    }
    if (!r->has_paths) unheld += std::string(unheld.empty() ? "" : ", ") + "paths";
    if (!why.empty()) return fail(name, why);
    size_t looks = 0;
    uint32_t misses = 0;
    for (int pass = 0; pass < 2; ++pass) {
        lvd::set_read_check(pass == 1);
        lvd::set_read_mode(lvd::ReadMode::EE);
        const std::vector<Look> e = lookups();
        const lvd::ReadStats b = lvd::read_stats_total();
        lvd::set_read_mode(lvd::ReadMode::NATIVE);
        const std::vector<Look> v = lookups();
        const lvd::ReadStats a = lvd::read_stats_total();
        if (e.size() != v.size()) return fail(name, "the lookups' counts differ");
        for (size_t i = 0; i < e.size(); ++i)
            if (e[i].v != v[i].v) {
                char b2[160];
                std::snprintf(b2, sizeof b2, "%s: ee %08x, native %08x (check %s)", e[i].name.c_str(), e[i].v, v[i].v, pass ? "on" : "off");
                return fail(name, b2);
            }
        const uint32_t want = expected_misses(v);
        // (camera_count and rail_count read once more each for the loops' bounds)
        const uint32_t extra = (t->held(lvd::TW_CAMERA_COUNT) ? 0u : 1u) + (t->held(lvd::TW_RAIL_COUNT) ? 0u : 1u);
        if (a.misses - b.misses != want + extra) {
            char b2[120];
            std::snprintf(b2, sizeof b2, "%llu misses, %u expected", static_cast<unsigned long long>(a.misses - b.misses), want + extra);
            return fail(name, b2);
        }
        if (a.differs != b.differs) return fail(name, "the check mode found a difference");
        looks = v.size();
        misses = want + extra;
        // camera_data(i): its entry's +0x1c through the read API, in both modes
        for (int32_t i = 0; r->has_cameras && i < std::clamp(lw(OV(0x0015ef54)), 0, 64); ++i) {
            lvd::set_read_mode(lvd::ReadMode::EE);
            const uint32_t x = lvd::camera_data(i), raw = lwu(lwu(OV(0x0015ef50)) + 0x20 * static_cast<uint32_t>(i) + 0x1c);
            lvd::set_read_mode(lvd::ReadMode::NATIVE);
            if (x != raw || lvd::camera_data(i) != raw) return fail(name, "camera_data(" + std::to_string(i) + ")");
        }
        // a level's own view (no session: the loaded level's tables) answers as the facade
        for (int l = 0; l < 19; ++l)
            for (int32_t i = 0; i < 176; i += 7)
                if (lvd::of_level(l).path(i) != lvd::path(i) || lvd::of_level(l).box_list(lvd::BOXES) != lvd::box_list(lvd::BOXES)) return fail(name, "of_level(" + std::to_string(l) + ")");
    }
    std::printf("%-26s ok: %zu lookups and counts alike with ee and native (check off and on), %u misses (the slots outside the table%s%s), camera_data through the read API\n", name,
                looks, misses, unheld.empty() ? "" : "; not in the gameplay file: ", unheld.c_str());
    return true;
}

// the check mode on a planted word (a held path slot, a count, a list's pointer changed in EE by hand): reported, the native
// word returned; a miss (a slot outside the table) read from EE and counted
bool check_tables_mode(const char* name) {
    const ModeScope keep;
    const lvd::LevelTables* t = lvd::registry_tables_current();
    if (t == nullptr) return fail(name, "no current tables");
    lvd::set_read_mode(lvd::ReadMode::NATIVE);
    lvd::set_read_check(true);
    struct Plant {
        uint32_t a, k;
        std::function<uint32_t()> look;
    };
    const Plant plants[] = {{OV(0x001b04b0), lvd::TW_PATH, [] { return lvd::path(0); }},
                            {OV(0x0015ef54), lvd::TW_CAMERA_COUNT, [] { return static_cast<uint32_t>(lvd::camera_count()); }},
                            {OV(0x001600ec), lvd::TW_BOXES, [] { return lvd::box_list(lvd::BOXES); }},
                            {OV(0x0015f70c), lvd::TW_RAILS, [] { return lvd::rail(0); }}};
    int planted = 0, found = 0;
    for (const Plant& p : plants) {
        if (!t->held(p.k)) continue;
        const uint32_t w = lwu(p.a);
        w32(p.a, w ^ 0x00000010u);
        ++planted;
        const uint64_t d0 = lvd::read_stats_total().differs;
        if (p.look() == t->word[p.k] && lvd::read_stats_total().differs == d0 + 1) ++found;
        w32(p.a, w);
    }
    const uint64_t m0 = lvd::read_stats(lvd::ReadAcc::TABLE_PATH).misses;
    const bool miss_ok = lvd::path(176) == lwu(OV(0x001b04b0) + 176 * 4) && lvd::read_stats(lvd::ReadAcc::TABLE_PATH).misses == m0 + 1;
    if (planted == 0) return fail(name, "no held word");
    if (found != planted) return fail(name, std::to_string(found) + " of " + std::to_string(planted) + " planted differences reported");
    if (!miss_ok) return fail(name, "a miss not read from EE or not counted");
    std::printf("%-26s ok: %d planted table words reported (the native word returned), a miss read from EE and counted\n", name, planted);
    return true;
}

// the pull: a case's table words (a slot naming another path, the count lowered, a shape list's pointer moved to the test area
// with its records there, a count past what the registry can hold) written in EE by hand, then registry_pull_from_ee: the
// tables follow (no difference), the word it cannot hold misses (EE); put back, pulled. And a table built by hand (the rails'
// words of a section, sections.cpp): its lookups miss to EE until the level's own are put back
bool check_tables_pull(const char* name) {
    const ModeScope keep;
    lvd::set_read_mode(lvd::ReadMode::NATIVE);
    lvd::set_read_check(true);
    const uint32_t slot1 = OV(0x001b04b0) + 4, cnt = OV(0x00160104), boxes = OV(0x001600ec), boxes_n = OV(0x001600f0), cams_n = OV(0x0015ef54);
    const uint32_t keep_w[5] = {lwu(slot1), lwu(cnt), lwu(boxes), lwu(boxes_n), lwu(cams_n)};
    const uint64_t d0 = lvd::read_stats_total().differs;
    std::string why;
    // (the test area: one box, a copy of the level's first or zeros)
    for (uint32_t k = 0; k < 0x80; k += 4) w32(T4 + k, keep_w[3] != 0 ? lwu(keep_w[2] + k) : 0u);
    w32(slot1, lwu(OV(0x001b04b0)));
    w32(cnt, keep_w[1] > 0 ? keep_w[1] - 1 : 0);
    w32(boxes, T4);
    w32(boxes_n, 1);
    w32(cams_n, 0xfffffffbu);  // (a count the pull cannot hold, below 0: not held, read from EE)
    lvd::registry_pull_from_ee();
    const uint64_t m0 = lvd::read_stats(lvd::ReadAcc::TABLE_CAMERA_COUNT).misses;
    if (lvd::path(1) != lwu(slot1) || lvd::path_count() != lw(cnt) || lvd::box_list(lvd::BOXES) != T4 || lvd::box_count(lvd::BOXES) != 1) why = "the tables do not follow the pull";
    if (why.empty() && lvd::shape_u32(lvd::box(lvd::BOXES, 0) + 0x30) != lwu(T4 + 0x30)) why = "the moved list's record";
    if (why.empty() && (lvd::camera_count() != -5 || lvd::read_stats(lvd::ReadAcc::TABLE_CAMERA_COUNT).misses != m0 + 1)) why = "a count the pull cannot hold not read from EE";
    w32(slot1, keep_w[0]);
    w32(cnt, keep_w[1]);
    w32(boxes, keep_w[2]);
    w32(boxes_n, keep_w[3]);
    w32(cams_n, keep_w[4]);
    lvd::registry_pull_from_ee();
    std::vector<lvd::RegistryDiff> d;
    if (why.empty() && lvd::registry_compare_base(d, 4) != 0) why = "the registry differs after putting back: " + d[0].text();
    // a section's rail table (sections.cpp: the engine's words and the hook beside them)
    const uint32_t rails = OV(0x0015f70c), rails_n = OV(0x0015f710), keep_r = lwu(rails), keep_rn = lwu(rails_n);
    const lvd::LevelTables* t = lvd::registry_tables_current();
    const bool held_before = t != nullptr && t->held(lvd::TW_RAILS);
    w32(rails, T4);
    w32(rails_n, 1);
    lvd::registry_table_written(lvd::KEY_ENGINE, lvd::TW_RAILS, T4);
    lvd::registry_table_written(lvd::KEY_ENGINE, lvd::TW_RAIL_COUNT, 1);
    const uint64_t m1 = lvd::read_stats(lvd::ReadAcc::TABLE_RAIL).misses;
    if (why.empty() && (lvd::rail(0) != T4 || lvd::rail_count() != 1 || lvd::read_stats(lvd::ReadAcc::TABLE_RAIL).misses != m1 + 1)) why = "a section's rail table not read from EE";
    w32(rails, keep_r);
    w32(rails_n, keep_rn);
    lvd::registry_table_written(lvd::KEY_ENGINE, lvd::TW_RAILS, keep_r);
    lvd::registry_table_written(lvd::KEY_ENGINE, lvd::TW_RAIL_COUNT, keep_rn);
    if (why.empty() && (t == nullptr || t->held(lvd::TW_RAILS) != held_before || lvd::rail(0) != keep_r)) why = "the level's own rail table not held again";
    if (why.empty() && lvd::read_stats_total().differs != d0) why = "the check mode found a difference";
    if (!why.empty()) return fail(name, why);
    std::printf("%-26s ok: 5 table words changed in EE, pulled: the tables follow, a count past them read from EE; put back, pulled; a section's rail table read from EE\n", name);
    return true;
}

// the current registry through the swaps' hooks (leveldata.cpp's ld_enter / ld_leave / ld_engine_take / ld_engine_restore and
// the base enemy's case), with the base alone (no session in the oracle: a key with no registry names no tables, and the
// lookups read EE): each step's current tables, and the base's again at the end
bool check_tables_swaps(const char* name) {
    const ModeScope keep;
    lvd::set_read_mode(lvd::ReadMode::NATIVE);
    lvd::set_read_check(true);
    const lvd::LevelTables* base = lvd::registry_tables_current();
    const lvd::TableStats s0 = lvd::table_stats();
    std::string why;
    const auto expect = [&](const lvd::LevelTables* want, const char* step) {
        if (!why.empty()) return;
        if (lvd::registry_tables_current() != want) why = std::string("the current tables after ") + step;
        else if (lvd::path(0) != lwu(OV(0x001b04b0)) || lvd::rail_count() != lw(OV(0x0015f710))) why = std::string("a lookup after ") + step;
    };
    const int free_key = 9;  // (no registry in the oracle)
    lvd::registry_tables_enter(free_key);
    expect(nullptr, "ld_enter");
    lvd::registry_tables_leave(free_key);
    expect(base, "ld_leave");
    lvd::registry_tables_take(free_key);
    expect(nullptr, "ld_engine_take");
    lvd::registry_tables_base_enter();
    expect(base, "a base enemy's ld_enter in the world");
    lvd::registry_tables_base_leave();
    expect(nullptr, "its ld_leave");
    lvd::registry_tables_enter(free_key + 1);
    expect(nullptr, "ld_enter in the world");
    lvd::registry_tables_leave(free_key + 1);
    expect(nullptr, "its ld_leave");
    lvd::registry_tables_restore(false);
    expect(base, "ld_engine_restore");
    const lvd::TableStats s1 = lvd::table_stats();
    if (why.empty() && (s1.enters - s0.enters != 2 || s1.leaves - s0.leaves != 2 || s1.takes - s0.takes != 1 || s1.restores - s0.restores != 1 || s1.base_enters - s0.base_enters != 1))
        why = "the counters";
    if (!why.empty()) return fail(name, why);
    std::printf("%-26s ok: ld_enter / ld_leave, ld_engine_take / ld_engine_restore and a base enemy's ld_enter inside a world followed; the base's tables current again\n", name);
    return true;
}

// a native lookup's cost against an ee one (printed only)
void report_tables_cost(const char* name) {
    const ModeScope keep;
    lvd::set_read_check(false);
    double ns[2] = {};
    uint32_t sink = 0;
    constexpr int kPasses = 200;
    for (int m = 0; m < 2; ++m) {
        lvd::set_read_mode(m == 0 ? lvd::ReadMode::EE : lvd::ReadMode::NATIVE);
        const auto t0 = std::chrono::steady_clock::now();
        for (int pass = 0; pass < kPasses; ++pass) {
            for (int32_t i = 0; i < 176; ++i) sink += lvd::path(i);
            sink += static_cast<uint32_t>(lvd::camera_count() + lvd::rail_count() + lvd::volume_count()) + lvd::camera(1) + lvd::rail(1) + lvd::box(lvd::SPHERES, 2);
        }
        ns[m] = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (kPasses * 182.0);
    }
    std::printf("%-26s ok: a lookup %.1f ns ee, %.1f ns native (182 a pass; %08x)\n", name, ns[0], ns[1], sink & 0u);
}

}  // namespace

void batch_545() {
    if (g_only_batch != 545) return;
    g_batch = 545;
    std::printf("batch 545: the level data's read API (ee against native) on level %d\n", g_oracle_level);
    level_setup();
    if (lvd::registry_base() == nullptr) {
        fail("registry_base", "no registry after the level's setup");
        return;
    }
    check_equal("ld_read_equal");
    check_mode("ld_read_check");
    check_pull("ld_read_pull");
    report_cost("ld_read_cost");
    report_table("ld_read_table");
    check_of_level("ld_of_level");
    check_tables_equal("ld_table_equal");
    check_tables_mode("ld_table_check");
    check_tables_pull("ld_table_pull");
    check_tables_swaps("ld_table_swaps");
    report_tables_cost("ld_table_cost");
    // after a gameplay frame (the mobys' first updates: the writers write both, the readers read either)
    w32(OV(0x0016c060), 0xf);
    w32(0x0013f2e8, 0xffffffffu);
    if (g_oracle_level == 14) w8(0x0013d3f0, 1);
    gameplay_frame();
    check_equal("ld_read_equal_frame");
    check_tables_equal("ld_table_equal_frame");
}

}  // namespace rac1::oracle
