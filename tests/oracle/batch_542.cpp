// Oracle batch 542 (stage 5 task K3, #150): the level cache's tables chunk (src/formats/overlay_tables.*,
// src/game/level/level_cache_load.cpp) against the game's memory, on every level. Host checks at the boundary, no
// interpreter (the chunk is not code: what it must equal is the overlay as the level has it):
//  - tables/extract: each table of overlay_tables::table_defs() found in the level's overlay read from the disc, at the
//    place OV()'s translation gives (on the NTSC-U disc all seven are there on every level);
//  - tables/file: the cache file's bytes built in memory (level_cache::Writer), read back through level_cache::Reader (the
//    stamp, the chunk's version, the CRCs, each table's place against the translation), equal to the extraction;
//  - tables/load: each table equals the game's memory right after the overlay load (setup_level);
//  - tables/setup: equal again after the port's level setup and its first gameplay frame (veldin_boot,
//    level_setup_body(1, 0), gameplay_frame: as batch 512's level start), the live words left out (the save lists' read
//    flags);
//  - tables/compare: the comparison itself sees one changed byte of each table (outside its live words) and does not see a
//    changed live word.
//  - tables/accessor_load: the level's cache file held at the overlay load (game/ovl/cached_tables.h: setup_level's
//    overlay_loaded, the switch on);
//  - tables/accessors: each accessor's answers (TALK's words, the rows of every id of CLSR, CAMT and HNDL and of ids they do
//    not hold, every word of CAMT) equal to the game's memory as the readers read it, nothing answered outside a table;
//  - tables/check: the readers (talker_index, class_update_fn_set, camera_type_row, sub_0028df58) in the check mode on each
//    id: every answer compared, none differs;
//  - tables/planted: one word changed in each table's held copy: the check mode sees each.
// No RAM dumps; nothing is written to disk.
// Run: ORACLE_LEVEL=N build/tests/ovl_oracle --batch 542, N = 0 .. 18.

#include "ovl_oracle.h"

#include <formats/level_cache.h>
#include <formats/overlay_tables.h>
#include <game/level/level_cache_load.h>
#include <game/ovl/cached_tables.h>
#include <game/ovl/cutscene.h>
#include <game/ovl/ovl_reloc.h>

#include <algorithm>
#include <string>
#include <vector>

namespace rac1::oracle {

namespace {

namespace ot = overlay_tables;

void report(const char* name, bool ok, const std::string& detail) {
    std::printf("%-26s L%d: %s%s%s\n", name, g_oracle_level, ok ? "PASS" : "FAIL", detail.empty() ? "" : ": ", detail.c_str());
    if (!ok) ++g_fail;
}

std::string summary(const std::vector<ot::Table>& tables) {
    std::string s;
    size_t n = 0;
    for (const ot::Table& t : tables) {
        char b[64];
        std::snprintf(b, sizeof b, "%s%s %08x+%zx", s.empty() ? "" : ", ", level_cache::fourcc_name(t.id).c_str(), t.level_addr, t.bytes.size());
        s += b;
        n += t.bytes.size();
    }
    return std::to_string(tables.size()) + " tables, " + std::to_string(n) + " bytes: " + s;
}

// the ids of a table of rows ended by -1 at `base` (the game's memory), rows of `stride` bytes
std::vector<int32_t> row_ids(uint32_t base, uint32_t stride) {
    std::vector<int32_t> ids;
    for (uint32_t r = 0; r < 512; ++r) {
        const int32_t id = ee_read<int32_t>(base + r * stride);
        if (id == -1) break;
        ids.push_back(id);
    }
    return ids;
}

// the row of `key` in that table as the readers search the game's memory: the first with the id, else the -1 row
uint32_t row_in_memory(uint32_t base, uint32_t stride, int32_t key) {
    uint32_t k = 0;
    for (int32_t c = ee_read<int32_t>(base); c != -1 && c != key; c = ee_read<int32_t>(base + k * stride)) ++k;
    return k;
}

std::string hexs(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%#x", v);
    return b;
}

bool same_tables(const std::vector<ot::Table>& a, const std::vector<ot::Table>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].id != b[i].id || a[i].veldin != b[i].veldin || a[i].level_addr != b[i].level_addr || a[i].stride != b[i].stride ||
            a[i].live != b[i].live || a[i].bytes != b[i].bytes)
            return false;
    return true;
}

}  // namespace

void batch_542() {
    if (g_only_batch != 542) return;
    g_batch = 542;
    const int level = g_oracle_level;

    // extract
    std::vector<ot::Table> tables;
    std::vector<std::string> notes;
    std::string why;
    const bool got = level_cache_extract(level, tables, notes, why);
    for (const std::string& n : notes) std::printf("  note: %s\n", n.c_str());
    report("tables/extract", got && notes.empty() && tables.size() == ot::table_defs().size(), got ? summary(tables) : why);
    if (!got) return;
    for (const ot::Table& t : tables)
        if (ovl_xlate_data(t.veldin) != t.level_addr) report("tables/extract", false, level_cache::fourcc_name(t.id) + " not where OV() says");

    // shape: each table's extent as its definition says (a table cut short would still equal memory)
    {
        std::string bad_shape;
        for (const ot::Table& t : tables) {
            const ot::TableDef* d = ot::table_def(t.id);
            const uint32_t n = static_cast<uint32_t>(t.bytes.size());
            auto word = [&t](uint32_t o) { return level_cache::rd_le32(&t.bytes[o]); };
            bool ok = d != nullptr && t.stride == d->stride && t.live == d->live && n % 4 == 0;
            if (ok && d->extent == ot::Extent::Fixed) ok = n == d->size;
            if (ok && d->extent == ot::Extent::RowsToZero) {  // (the first row whose address is 0 is the last)
                ok = n >= d->stride && n % d->stride == 0 && word(n - d->stride) == 0;
                for (uint32_t o = 0; ok && o + d->stride < n; o += d->stride) ok = word(o) != 0;
            }
            if (ok && d->extent == ot::Extent::Section) {  // (a -1 key row; the section's end: the next word is not the overlay's)
                bool end = false;
                for (uint32_t o = 0; o + 4 <= n && !end; o += d->stride) end = word(o) == 0xffffffffu;
                ok = end && n % d->stride == 0;
            }
            if (!ok && bad_shape.empty()) bad_shape = level_cache::fourcc_name(t.id) + " has " + std::to_string(n) + " bytes";
        }
        report("tables/shape", bad_shape.empty(), bad_shape);
    }

    // file: built, read back
    {
        level_cache::Stamp stamp;
        std::vector<uint8_t> file;
        std::vector<ot::Table> back;
        bool ok = level_cache_stamp(level, stamp, why) && level_cache_file_bytes(level, stamp, tables, file, why) &&
                  level_cache_read("(batch 542)", file, level, stamp, back, why);
        if (ok && !same_tables(tables, back)) {
            ok = false;
            why = "the tables read back differ from those written";
        }
        // and a file of another disc's sources is refused
        if (ok) {
            level_cache::Stamp other = stamp;
            other.fingerprint[0] ^= 1;
            std::string why2;
            if (level_cache_read("(batch 542)", file, level, other, back, why2)) {
                ok = false;
                why = "a file made from other sources was not refused";
            }
        }
        report("tables/file", ok, ok ? std::to_string(file.size()) + " bytes" : why);
    }

    // load: the overlay as setup_level loaded it
    std::string first;
    int bad = level_cache_compare(tables, first);
    report("tables/load", bad == 0, first);

    // setup: the port's level start and its first frame
    veldin_boot();
    level_setup_body(1, 0);
    w32(OV(0x0016c060), 0xf);
    w32(0x0013f2e8, 0xffffffffu);
    if (level == 14) w8(0x0013d3f0, 1);  // (Oltanis: the arrival scene seen, as batch 221's)
    gameplay_frame();
    bad = level_cache_compare(tables, first);
    report("tables/setup", bad == 0, first);

    // compare: the comparison sees a changed byte, not a changed live word
    {
        int seen = 0, live_seen = 0, lives = 0;
        for (size_t i = 0; i < tables.size(); ++i) {
            std::vector<ot::Table> one{tables[i]};
            ot::Table& t = one[0];
            if (level_cache_compare(one, first) != 0) continue;  // (reported above)
            uint32_t at = static_cast<uint32_t>(t.bytes.size() / 2) & ~3u;
            while (at < t.bytes.size() && ot::is_live(t, at)) at += 4;
            if (at >= t.bytes.size()) continue;
            t.bytes[at + 1] ^= 0x10;
            seen += level_cache_compare(one, first) == 1 ? 1 : 0;
            t.bytes[at + 1] ^= 0x10;
            for (uint32_t o = 0; o < t.bytes.size(); o += 4)
                if (ot::is_live(t, o)) {
                    ++lives;
                    t.bytes[o] ^= 0x5a;
                    live_seen += level_cache_compare(one, first) != 0 ? 1 : 0;
                    t.bytes[o] ^= 0x5a;
                    break;
                }
        }
        report("tables/compare", seen == static_cast<int>(tables.size()) && live_seen == 0,
               std::to_string(seen) + " of " + std::to_string(tables.size()) + " changed bytes seen, " + std::to_string(live_seen) + " of " +
                   std::to_string(lives) + " changed live words seen");
    }

    // the accessors (game/ovl/cached_tables.h) on the level's cache, the switch on
    {
        namespace tb = rac1::tables;
        using R = tb::Reader;
        const bool was_mode = tb::mode(), was_check = tb::check_on();
        tb::set_mode(true);
        tb::set_check(false);
        tb::overlay_loaded(level);  // (as setup_level: the file of assets/generated/level_cache)
        int32_t probe = 0;
        const bool loaded = tb::talker_first(0, probe, R::TalkerIndex);
        report("tables/accessor_load", loaded, loaded ? "" : "the level's cache file is not held (missing or stale: ./setup.sh --step cache)");
        tb::hold(level, tables);  // (the extraction's: equal to the file's, tables/file)

        const uint32_t TALK = OV(0x001c44b8), CLSR = OV(0x001ea300), CAMT = OV(0x001ea880), HNDL = OV(0x001ea980);
        const std::vector<int32_t> cls_ids = row_ids(CLSR, 0xc), cam_ids = row_ids(CAMT, 0x14), hnd_ids = row_ids(HNDL, 8);
        auto with_absent = [](std::vector<int32_t> ids) {
            for (const int32_t a : {-1, -2, 0x7fff, 0x7ffffff, 0x1234567}) ids.push_back(a);
            return ids;
        };
        std::string bad;
        int n = 0;
        auto want = [&](bool ok, const std::string& what) {
            ++n;
            if (!ok && bad.empty()) bad = what;
        };
        for (uint32_t i = 0; i <= 0x14; ++i) {
            int32_t v = 0;
            const bool got = tb::talker_first(i, v, R::TalkerIndex);
            want(i == 0x14 ? !got : got && v == ee_read<int32_t>(TALK + 4 * i), "TALK word " + hexs(i));
        }
        for (const int32_t id : with_absent(cls_ids)) {
            tb::ClassRow r;
            const uint32_t k = row_in_memory(CLSR, 0xc, id);
            want(tb::class_row(id, r) && r.k == k && r.fn == ee_read<uint32_t>(CLSR + k * 0xc + 4) && r.word == ee_read<uint32_t>(CLSR + k * 0xc + 8),
                 "CLSR class " + hexs(static_cast<uint32_t>(id)));
        }
        for (const int32_t id : with_absent(cam_ids)) {
            int32_t k = -1;
            want(tb::camera_type_index(id, k, R::CameraTypeRow) && k == static_cast<int32_t>(row_in_memory(CAMT, 0x14, id)), "CAMT type " + hexs(static_cast<uint32_t>(id)));
        }
        int32_t cam_size = 0;
        for (const ot::Table& x : tables)
            if (level_cache::fourcc_name(x.id) == "CAMT") cam_size = static_cast<int32_t>(x.bytes.size());
        for (int32_t off = -4; off <= cam_size + 4; off += 4) {
            uint32_t v = 0;
            const bool got = tb::camera_type_word(off, v, R::TypeFn);
            const bool inside = off >= 0 && off < cam_size;
            want(inside ? got && v == ee_read<uint32_t>(CAMT + static_cast<uint32_t>(off)) : !got, "CAMT word " + hexs(static_cast<uint32_t>(off)));
        }
        for (const int32_t id : with_absent(hnd_ids)) {
            const int16_t id16 = static_cast<int16_t>(id);
            w16(T, static_cast<uint16_t>(id16));
            tb::HandlerRow h;
            const uint32_t k = row_in_memory(HNDL, 8, id16);
            want(tb::handler_row(T, h) && h.k == k && h.fn == ee_read<uint32_t>(HNDL + k * 8 + 4), "HNDL id " + hexs(static_cast<uint32_t>(id)));
        }
        report("tables/accessors", bad.empty(),
               bad.empty() ? std::to_string(n) + " answers equal (CLSR " + std::to_string(cls_ids.size()) + " ids, CAMT " + std::to_string(cam_ids.size()) + ", HNDL " +
                                 std::to_string(hnd_ids.size()) + ")"
                           : bad + " differs from the game's memory");

        // the readers in the check mode, each id: compared, no difference
        uint32_t talker = 0;  // (a moby, any: talker_index's answer does not matter, its range's reads do)
        auto readers = [&](bool all) {
            talker_index(talker);
            for (const int32_t id : with_absent(cam_ids)) {
                camera_type_row(id);
                if (!all) break;
            }
            const uint32_t idx = ee_read<uint32_t>(OV(0x0015ffc0)), slot = OV(0x00197680) + idx * 4, hdr = ee_read<uint32_t>(OV(0x00197300) + idx * 4);
            const uint32_t s0 = ee_read<uint32_t>(slot), h0 = hdr != 0 ? ee_read<uint32_t>(hdr + 0x2c) : 0;
            for (const int32_t id : with_absent(cls_ids)) {
                class_update_fn_set(id);
                if (!all) break;
            }
            w32(slot, s0);
            if (hdr != 0) w32(hdr + 0x2c, h0);
            for (const int32_t id : with_absent(hnd_ids)) {
                w16(T, static_cast<uint16_t>(id));
                sub_0028df58(T);
                if (!all) break;
            }
        };
        tb::set_check(true);
        const tb::Stats c0 = tb::stats();
        readers(true);
        const tb::Stats c1 = tb::stats();
        report("tables/check", c1.compared > c0.compared && c1.differing == c0.differing,
               std::to_string(c1.compared - c0.compared) + " answers compared, " + std::to_string(c1.differing - c0.differing) + " differ");

        // one word changed in each table's held copy (TALK: the level's first talker; CLSR: row 0's function; CAMT: row 0's
        // id; HNDL: row 0's function): each seen
        int seen = 0;
        const char* names[] = {"TALK", "CLSR", "CAMT", "HNDL"};
        const uint32_t offs[] = {4u * std::min<uint32_t>(ee_read<uint32_t>(0x0015ed84), 0x12), 4, 0, 4};  // (talker_index's level)
        std::string missed;
        for (int t = 0; t < 4; ++t) {
            std::vector<ot::Table> planted = tables;
            for (ot::Table& x : planted)
                if (level_cache::fourcc_name(x.id) == names[t]) x.bytes[offs[t] + 1] ^= 0x01;
            tb::hold(level, planted);
            const uint64_t d0 = tb::stats().differing;
            readers(false);
            if (tb::stats().differing > d0) ++seen;
            else if (missed.empty()) missed = std::string(" (") + names[t] + " not seen)";
        }
        report("tables/planted", seen == 4, std::to_string(seen) + " of 4 planted differences seen" + missed);
        tb::hold(level, tables);
        tb::set_check(was_check);
        tb::set_mode(was_mode);
    }
}

}  // namespace rac1::oracle
