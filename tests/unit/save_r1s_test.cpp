// The saves' file and codecs (src/formats/save_r1s.h): their byte order, their checks, their atomic write and their round
// trips. Synthetic inputs always (written here, never the game's); the hand-built image below was made independently of
// the library (Python's struct and zlib.crc32), so building it and reading it prove the little-endian layout on any host.
//
// Given card folders (the folders of a memory card's saves, as the port keeps them: save<N>.bin, save<N>.pc), every
// save there also goes save<N>.bin + save<N>.pc -> .r1s -> back: the .bin byte for byte, the .pc's items equal as sets;
// and a damaged checksum is refused. The folders are only read: give copies anyway. With no folder that part is skipped.
//
//   save_r1s_test [--tmp <folder for its temporary files: default the system's>] [<card folder>...]
#include <formats/save_r1s.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace sr = rac1::save_r1s;
namespace fs = std::filesystem;

namespace {

int g_checks = 0, g_failed = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        ++g_checks;                                                       \
        if (!(cond)) {                                                    \
            ++g_failed;                                                   \
            std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                 \
    } while (0)

// a result with the status expected (and, for a failure, a reason)
#define CHECK_STATUS(expr, st)                                                                                    \
    do {                                                                                                          \
        const sr::Result r_ = (expr);                                                                             \
        ++g_checks;                                                                                               \
        const bool ok_ = r_.status == (st) && (r_.status == sr::Status::Ok) == r_.why.empty();                    \
        if (!ok_) {                                                                                               \
            ++g_failed;                                                                                           \
            std::printf("  FAIL %s:%d: %s: %s (%s), expected %s\n", __FILE__, __LINE__, #expr,                    \
                        sr::status_name(r_.status), r_.why.c_str(), sr::status_name(st));                         \
        }                                                                                                         \
    } while (0)

// A save file built by hand (Python: struct.pack("<...") and zlib.crc32), 304 bytes: serial "TEST-00001", region 2 (PAL);
// summary level 3, bolts 0x1234, time played 0x100, challenge mode 1, clock 01..08, no level mod, flags 2 (imported);
// chunks CARR (one record: id 0, 4 bytes 03 00 00 00) at 0x80 and PLNT (20 levels, no record) at 0x90
const char* kImageHex =
    "5231535601000000544553542d303030303100000000000002000000030000003412000000010000010000000102030405060708000000"
    "000200000000000000020000003001000000000000d4f417094341525201000000800000000c0000007b672aed504c4e5401000000900000"
    "00a00000003f5703b700000000000000000000000004000000030000000000000000000000000000000100000000000000020000000000"
    "000003000000000000000400000000000000050000000000000006000000000000000700000000000000080000000000000009000000000000"
    "000a000000000000000b000000000000000c000000000000000d000000000000000e000000000000000f0000000000000010000000000000"
    "00110000000000000012000000000000001300000000000000";

std::vector<uint8_t> from_hex(const char* s) {
    std::vector<uint8_t> out;
    for (size_t i = 0; s[i] != 0 && s[i + 1] != 0; i += 2) out.push_back(static_cast<uint8_t>(std::stoi(std::string(s + i, 2), nullptr, 16)));
    return out;
}

std::vector<uint8_t> bytes_of(std::initializer_list<int> l) {
    std::vector<uint8_t> v;
    for (int x : l) v.push_back(static_cast<uint8_t>(x));
    return v;
}

std::vector<uint8_t> le32(uint32_t v) { return {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}; }

bool same_records(const std::vector<sr::Record>& a, const std::vector<sr::Record>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].id != b[i].id || a[i].bytes != b[i].bytes) return false;
        const size_t pad = (4 - a[i].bytes.size() % 4) % 4;
        if (!std::equal(a[i].pad.begin(), a[i].pad.begin() + static_cast<std::ptrdiff_t>(pad), b[i].pad.begin())) return false;
    }
    return true;
}
bool same_items(const std::vector<sr::Item>& a, const std::vector<sr::Item>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].id != b[i].id || a[i].bytes != b[i].bytes) return false;
    return true;
}
// The items as a set (ids and bytes, in no order)
bool same_item_set(std::vector<sr::Item> a, std::vector<sr::Item> b) {
    auto less = [](const sr::Item& x, const sr::Item& y) { return x.id != y.id ? x.id < y.id : x.bytes < y.bytes; };
    std::sort(a.begin(), a.end(), less);
    std::sort(b.begin(), b.end(), less);
    return same_items(a, b);
}
bool same_save(const sr::Save& a, const sr::Save& b) {
    bool ok = a.serial == b.serial && a.region == b.region && same_records(a.career, b.career);
    for (int k = 0; k < sr::kLevels; ++k) ok = ok && same_records(a.planets[k], b.planets[k]);
    const sr::Summary &x = a.summary, &y = b.summary;
    ok = ok && x.level == y.level && x.bolts == y.bolts && x.play_time == y.play_time && x.challenge == y.challenge &&
         x.clock == y.clock && x.level_mod == y.level_mod && x.flags == y.flags;
    ok = ok && same_items(a.settings, b.settings) && same_items(a.level_mods, b.level_mods) && same_items(a.plugins, b.plugins) &&
         same_items(a.sessions, b.sessions) && same_items(a.quick_rings, b.quick_rings);
    ok = ok && a.extra.size() == b.extra.size();
    for (size_t i = 0; ok && i < a.extra.size(); ++i)
        ok = a.extra[i].id == b.extra[i].id && a.extra[i].version == b.extra[i].version && a.extra[i].bytes == b.extra[i].bytes;
    return ok;
}

bool read_all(const fs::path& p, std::vector<uint8_t>& out) {
    std::FILE* f = std::fopen(p.string().c_str(), "rb");
    if (f == nullptr) return false;
    out.clear();
    uint8_t buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.insert(out.end(), buf, buf + n);
    std::fclose(f);
    return true;
}

// The CRC of the header and table set again after a test changed them
void reseal(std::vector<uint8_t>& img) {
    const uint32_t n = rac1::level_cache::rd_le32(&img[0x40]);
    const uint32_t crc = rac1::level_cache::crc32(rac1::level_cache::crc32(0, img.data(), 0x4c), img.data() + 0x50, 20 * n);
    rac1::level_cache::wr_le32(&img[0x4c], crc);
}

// A synthetic save: records of odd sizes with their padding bytes, items of every kind
sr::Save synthetic() {
    sr::Save s;
    s.serial = "TEST-00002";
    s.region = sr::Region::NtscU;
    auto rec = [](uint32_t id, std::vector<uint8_t> b, std::array<uint8_t, 3> pad = {}) {
        sr::Record r;
        r.id = id;
        r.bytes = std::move(b);
        r.pad = pad;
        return r;
    };
    s.career.push_back(rec(sr::kRecordLevel, le32(5)));
    s.career.push_back(rec(sr::kRecordBolts, le32(123456)));
    s.career.push_back(rec(sr::kRecordChallenge, le32(2)));
    s.career.push_back(rec(sr::kRecordPlayTime, le32(0x00abcdef)));
    s.career.push_back(rec(sr::kRecordClock, bytes_of({0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88})));
    s.career.push_back(rec(10, bytes_of({1, 2, 3, 4, 5}), {0xde, 0xad, 0xbe}));  // (padding bytes the block had)
    s.career.push_back(rec(28, bytes_of({9}), {0x01, 0x02, 0x03}));
    s.career.push_back(rec(1010, std::vector<uint8_t>(0x96, 0x5a), {0x7f, 0x80, 0}));
    s.career.push_back(rec(77, {}));  // (an empty record)
    for (int k = 0; k < sr::kLevels; ++k) {
        s.planets[k].push_back(rec(3001, bytes_of({k}), {uint8_t(k), 0, 0xff}));
        s.planets[k].push_back(rec(3002, std::vector<uint8_t>(0x40, uint8_t(k * 3))));
        s.planets[k].push_back(rec(4000, le32(uint32_t(k) * 7)));
    }
    s.settings.push_back({1, bytes_of({2})});
    s.settings.push_back({37, bytes_of({1})});
    s.settings.push_back({0x150, bytes_of({4, 5})});  // (an id no chunk names: kept with the settings)
    // a level mods' item: version 1, made on it, flown from 3, "arena", 4 bytes of records
    std::vector<uint8_t> lm = le32(1);
    for (uint32_t w : {1u, 3u, 5u}) {
        const std::vector<uint8_t> x = le32(w);
        lm.insert(lm.end(), x.begin(), x.end());
    }
    for (char c : std::string("arena")) lm.push_back(static_cast<uint8_t>(c));
    for (uint32_t w : {4u, 0x01020304u}) {
        const std::vector<uint8_t> x = le32(w);
        lm.insert(lm.end(), x.begin(), x.end());
    }
    s.level_mods.push_back({sr::kItemLevelMod, lm});
    // a plugin's item: version 1, "my-plugin", 3 bytes; and one of another layout
    std::vector<uint8_t> pl = le32(1);
    const std::vector<uint8_t> nl = le32(9);
    pl.insert(pl.end(), nl.begin(), nl.end());
    for (char c : std::string("my-plugin")) pl.push_back(static_cast<uint8_t>(c));
    pl.push_back(7), pl.push_back(8), pl.push_back(9);
    s.plugins.push_back({sr::kItemPlugin, pl});
    s.plugins.push_back({sr::kItemPlugin, bytes_of({0xff})});
    s.sessions.push_back({sr::kItemSession, std::vector<uint8_t>(13, 0x33)});
    s.quick_rings.push_back({sr::kItemQuickRings, std::vector<uint8_t>(18, 0x44)});
    s.summary.flags = sr::Summary::kImported;
    sr::summary_update(s);
    return s;
}

void test_checksum() {
    std::printf("the game's block checksum\n");
    const char* digits = "123456789";
    CHECK(sr::block_checksum(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(digits), 9)) == 0xd989);  // (Python)
    CHECK(sr::block_checksum({}) == 0x8320);
    const std::vector<uint8_t> big(0x1801, 0);
    CHECK(sr::block_checksum(big) == 0);  // (longer than the game checks)
    CHECK(sr::block_checksum(std::span<const uint8_t>(big).first(0x1800)) != 0);
}

void test_summary() {
    std::printf("the summary\n");
    const sr::Save s = synthetic();
    CHECK(s.summary.level == 5);
    CHECK(s.summary.bolts == 123456);
    CHECK(s.summary.challenge == 2);
    CHECK(s.summary.play_time == 0x00abcdef);
    CHECK(s.summary.clock[0] == 0x11 && s.summary.clock[7] == 0x88);
    CHECK(s.summary.level_mod == sr::level_mod_hash("arena") && s.summary.level_mod != 0);
    CHECK(s.summary.flags == (sr::Summary::kLevelMod | sr::Summary::kImported));
    CHECK(sr::plugin_name(s.plugins[0]) == "my-plugin");
    CHECK(sr::plugin_name(s.plugins[1]).empty());
    sr::Save none;
    sr::summary_update(none);
    CHECK(none.summary.level == -1 && none.summary.flags == 0 && none.summary.level_mod == 0);
}

void test_bin() {
    std::printf("save<N>.bin\n");
    const sr::Save s = synthetic();
    std::vector<uint8_t> bin;
    CHECK_STATUS(sr::encode_bin(s, bin), sr::Status::Ok);
    const uint32_t g = sr::block_size(s.career), l = sr::block_size(s.planets[0]);
    CHECK(bin.size() == 8 + g + 20u * l);
    CHECK(rac1::level_cache::rd_le32(&bin[0]) == g && rac1::level_cache::rd_le32(&bin[4]) == l);
    // the padding bytes where the block has them, the end record, the block's length and checksum
    CHECK(bin[16 + 4 * 12 + 16 + 8 + 5] == 0xde);  // (the four words, the clock, record 10's 5 bytes, its padding)
    CHECK(rac1::level_cache::rd_le32(&bin[8]) == g - 8);
    CHECK(rac1::level_cache::rd_le32(&bin[8 + g - 8]) == 0xffffffffu && rac1::level_cache::rd_le32(&bin[8 + g - 4]) == 0);
    CHECK(rac1::level_cache::rd_le32(&bin[12]) == sr::block_checksum(std::span<const uint8_t>(bin).subspan(16, g - 8)));
    sr::Save back;
    CHECK_STATUS(sr::decode_bin(bin, back, "synthetic"), sr::Status::Ok);
    CHECK(same_records(back.career, s.career));
    for (int k = 0; k < sr::kLevels; ++k) CHECK(same_records(back.planets[k], s.planets[k]));
    std::vector<uint8_t> again;
    CHECK_STATUS(sr::encode_bin(back, again), sr::Status::Ok);
    CHECK(again == bin);

    // refused as the game refuses them
    std::vector<uint8_t> d = bin;
    d[20] ^= 0x01;
    CHECK_STATUS(sr::decode_bin(d, back, "damaged"), sr::Status::BadChecksum);
    d = bin;
    d[8 + g + 100] ^= 0x80;  // (level block 0)
    CHECK_STATUS(sr::decode_bin(d, back, "damaged"), sr::Status::BadChecksum);
    d = bin;
    rac1::level_cache::wr_le32(&d[12], 0);
    CHECK_STATUS(sr::decode_bin(d, back, "no checksum"), sr::Status::BadChecksum);
    d = bin;
    rac1::level_cache::wr_le32(&d[0], g + 4);
    CHECK_STATUS(sr::decode_bin(d, back, "sizes"), sr::Status::BadBlock);
    d = bin;
    d.resize(d.size() - 1);
    CHECK_STATUS(sr::decode_bin(d, back, "cut"), sr::Status::Truncated);
    d = bin;
    d.push_back(0);
    CHECK_STATUS(sr::decode_bin(d, back, "longer"), sr::Status::BadBlock);
    CHECK_STATUS(sr::decode_bin(d, back, "in sectors", false), sr::Status::Ok);
    CHECK_STATUS(sr::decode_bin(std::span<const uint8_t>(bin).first(4), back, "tiny"), sr::Status::Truncated);
    // a record running into the end record: its size word made larger, the checksum made right again
    d = bin;
    rac1::level_cache::wr_le32(&d[16 + 4], 0x1000);
    rac1::level_cache::wr_le32(&d[12], sr::block_checksum(std::span<const uint8_t>(d).subspan(16, g - 8)));
    CHECK_STATUS(sr::decode_bin(d, back, "record"), sr::Status::BadBlock);

    // the level blocks must be of one size
    sr::Save odd = s;
    odd.planets[7].pop_back();
    CHECK_STATUS(sr::encode_bin(odd, bin), sr::Status::BadArgument);
}

void test_pc() {
    std::printf("save<N>.pc\n");
    const sr::Save s = synthetic();
    std::vector<uint8_t> pc;
    CHECK_STATUS(sr::encode_pc(s, pc), sr::Status::Ok);
    CHECK(pc[0] == 'R' && pc[1] == '1' && pc[2] == 'P' && pc[3] == 'C' && pc[4] == 1 && pc[5] == 0);
    CHECK(rac1::level_cache::rd_le16(&pc[6]) == 8);
    CHECK(rac1::level_cache::rd_le16(&pc[8]) == 1 && rac1::level_cache::rd_le16(&pc[10]) == 1 && pc[12] == 2);  // (the first item)
    sr::Save back;
    CHECK_STATUS(sr::decode_pc(pc, back, "synthetic.pc"), sr::Status::Ok);
    CHECK(same_items(back.settings, s.settings) && same_items(back.level_mods, s.level_mods) && same_items(back.plugins, s.plugins) &&
          same_items(back.sessions, s.sessions) && same_items(back.quick_rings, s.quick_rings));
    CHECK(sr::has_items(back));
    std::vector<uint8_t> again;
    CHECK_STATUS(sr::encode_pc(back, again), sr::Status::Ok);
    CHECK(again == pc);
    std::vector<uint8_t> d = pc;
    d.push_back(0);
    CHECK_STATUS(sr::decode_pc(d, back, "longer"), sr::Status::BadBlock);
    d = pc;
    d.resize(d.size() - 1);
    CHECK_STATUS(sr::decode_pc(d, back, "cut"), sr::Status::Truncated);
    d = pc;
    d[0] = 'X';
    CHECK_STATUS(sr::decode_pc(d, back, "magic"), sr::Status::BadMagic);
    d = pc;
    d[4] = 2;
    CHECK_STATUS(sr::decode_pc(d, back, "version"), sr::Status::NewerVersion);
    sr::Save big;
    big.settings.push_back({1, std::vector<uint8_t>(0x10000, 0)});
    CHECK_STATUS(sr::encode_pc(big, d), sr::Status::BadArgument);
    CHECK(!sr::has_items(sr::Save{}));
}

void test_r1s_layout() {
    std::printf("the .r1s layout (the hand-built image)\n");
    const std::vector<uint8_t> image = from_hex(kImageHex);
    CHECK(image.size() == 304);
    sr::Save s;
    s.serial = "TEST-00001";
    s.region = sr::Region::Pal;
    s.career.push_back({0, le32(3), {}});
    s.summary.flags = sr::Summary::kImported;
    sr::summary_update(s);
    s.summary.bolts = 0x1234;  // (no records of theirs: set by hand)
    s.summary.play_time = 0x100;
    s.summary.challenge = 1;
    s.summary.clock = {1, 2, 3, 4, 5, 6, 7, 8};
    std::vector<uint8_t> built;
    CHECK_STATUS(sr::build(s, built), sr::Status::Ok);
    CHECK(built == image);
    sr::Save back;
    CHECK_STATUS(sr::parse(image, back, "hand-built"), sr::Status::Ok);
    CHECK(same_save(back, s));
    CHECK(back.summary.level == 3 && back.summary.bolts == 0x1234 && back.summary.clock[2] == 3);
}

void test_r1s() {
    std::printf("the .r1s file\n");
    const sr::Save s = synthetic();
    std::vector<uint8_t> img;
    CHECK_STATUS(sr::build(s, img), sr::Status::Ok);
    sr::Save back;
    CHECK_STATUS(sr::parse(img, back, "synthetic"), sr::Status::Ok);
    CHECK(same_save(back, s));
    std::vector<uint8_t> again;
    CHECK_STATUS(sr::build(back, again), sr::Status::Ok);
    CHECK(again == img);
    CHECK(rac1::level_cache::rd_le32(&img[0x40]) == 7);  // (CARR, PLNT and the five item chunks)

    // a chunk this build does not know, and a known one of another version: kept, written again as they were
    sr::Save ext = s;
    ext.extra.push_back({sr::fourcc("ZZZZ"), 3, bytes_of({1, 2, 3})});
    ext.extra.push_back({sr::fourcc("YYYY"), 1, {}});
    CHECK_STATUS(sr::build(ext, img), sr::Status::Ok);
    CHECK_STATUS(sr::parse(img, back, "extra"), sr::Status::Ok);
    CHECK(same_save(back, ext));
    CHECK_STATUS(sr::build(back, again), sr::Status::Ok);
    CHECK(again == img);
    sr::Save dup = s;
    dup.extra.push_back({sr::kSettings, 1, {}});
    CHECK_STATUS(sr::build(dup, again), sr::Status::BadArgument);

    // SETT of version 2 (made by a newer build): kept as it is, its items not read
    CHECK_STATUS(sr::build(s, img), sr::Status::Ok);
    size_t sett = 0;
    for (size_t i = 0; i < 7; ++i)
        if (rac1::level_cache::rd_le32(&img[0x50 + 20 * i]) == sr::kSettings) sett = 0x50 + 20 * i;
    CHECK(sett != 0);
    std::vector<uint8_t> d = img;
    d[sett + 4] = 2;
    reseal(d);
    CHECK_STATUS(sr::parse(d, back, "SETT 2"), sr::Status::Ok);
    CHECK(back.settings.empty() && back.extra.size() == 1 && back.extra[0].id == sr::kSettings && back.extra[0].version == 2);
    CHECK_STATUS(sr::build(back, again), sr::Status::Ok);  // (the kept chunk now after the known ones)
    sr::Save back2;
    CHECK_STATUS(sr::parse(again, back2, "SETT 2 again"), sr::Status::Ok);
    CHECK(same_save(back2, back));

    // refused, with the reason
    d = img;
    d[0x10] ^= 1;
    CHECK_STATUS(sr::parse(d, back, "header"), sr::Status::HeaderCrc);
    d = img;
    d[d.size() - 1] ^= 1;
    CHECK_STATUS(sr::parse(d, back, "chunk"), sr::Status::ChunkCrc);
    d = img;
    d[4] = 2;
    CHECK_STATUS(sr::parse(d, back, "newer"), sr::Status::NewerVersion);
    d = img;
    d[4] = 0;
    CHECK_STATUS(sr::parse(d, back, "older"), sr::Status::OldVersion);
    d = img;
    d[6] = 1;
    CHECK_STATUS(sr::parse(d, back, "flags"), sr::Status::UnknownFlags);
    d = img;
    d[0] = 'X';
    CHECK_STATUS(sr::parse(d, back, "magic"), sr::Status::BadMagic);
    d = img;
    d.resize(d.size() - 1);
    CHECK_STATUS(sr::parse(d, back, "cut"), sr::Status::Truncated);
    d = img;
    d.push_back(0);
    CHECK_STATUS(sr::parse(d, back, "longer"), sr::Status::BadTable);
    d = img;
    d[0x50 + 4] = 2;  // (CARR of version 2)
    reseal(d);
    CHECK_STATUS(sr::parse(d, back, "CARR 2"), sr::Status::ChunkVersion);
    d = img;
    d[0x50] = 'X';  // (no CARR)
    reseal(d);
    CHECK_STATUS(sr::parse(d, back, "no CARR"), sr::Status::NoChunk);
    d = img;
    d[0x50 + 20] = 'C', d[0x50 + 21] = 'A', d[0x50 + 22] = 'R', d[0x50 + 23] = 'R';  // (CARR twice)
    reseal(d);
    CHECK_STATUS(sr::parse(d, back, "twice"), sr::Status::BadTable);
    d = img;
    d[0x50 + 8] = 0x44;  // (CARR's offset not a multiple of 16)
    reseal(d);
    CHECK_STATUS(sr::parse(d, back, "offset"), sr::Status::BadTable);
    d = img;
    d[0x1c + 0x20] = 1;  // (the summary's reserved word)
    reseal(d);
    CHECK_STATUS(sr::parse(d, back, "reserved"), sr::Status::BadTable);
    sr::Save longer = s;
    longer.serial = "ABCDEFGHIJKLMNOPQ";
    CHECK_STATUS(sr::build(longer, img), sr::Status::BadArgument);
}

void test_files(const fs::path& tmp) {
    std::printf("the atomic write (%s)\n", tmp.string().c_str());
    std::error_code ec;
    fs::remove_all(tmp, ec);
    const fs::path p = tmp / "saves" / "save0.r1s";
    sr::Save s = synthetic(), back;
    CHECK_STATUS(sr::read_file(p, back), sr::Status::Missing);
    CHECK_STATUS(sr::write_file(p, s), sr::Status::Ok);
    CHECK(fs::exists(p) && !fs::exists(fs::path(p.string() + ".tmp")) && !fs::exists(fs::path(p.string() + ".bak")));
    CHECK_STATUS(sr::read_file(p, back), sr::Status::Ok);
    CHECK(same_save(back, s));
    sr::Save second = s;
    second.career[1].bytes = le32(42);
    sr::summary_update(second);
    CHECK_STATUS(sr::write_file(p, second), sr::Status::Ok);
    CHECK_STATUS(sr::read_file(p, back), sr::Status::Ok);
    CHECK(same_save(back, second) && back.summary.bolts == 42);
    CHECK_STATUS(sr::read_file(fs::path(p.string() + ".bak"), back), sr::Status::Ok);  // (the file before)
    CHECK(same_save(back, s));
    CHECK(!fs::exists(fs::path(p.string() + ".tmp")));
    CHECK_STATUS(sr::write_file(p, second), sr::Status::Ok);  // (a third: the .bak before it replaced)
    CHECK_STATUS(sr::read_file(fs::path(p.string() + ".bak"), back), sr::Status::Ok);
    CHECK(same_save(back, second));
    fs::remove_all(tmp, ec);
}

// The serial and region of a card folder's name ("BASCUS-97199RATCHET": region letter A, E or I, then the serial)
void serial_of(const std::string& dir, sr::Save& s) {
    s.serial = dir.size() >= 12 ? dir.substr(2, 10) : std::string();
    const char r = dir.size() >= 2 ? dir[1] : '?';
    s.region = r == 'A' ? sr::Region::NtscU : r == 'E' ? sr::Region::Pal : r == 'I' ? sr::Region::NtscJ : sr::Region::Unknown;
}

void test_folder(const fs::path& dir, const fs::path& tmp, int& saves) {
    std::printf("the saves of %s\n", dir.filename().string().c_str());
    for (int n = 0; n < 16; ++n) {
        const fs::path bin = dir / ("save" + std::to_string(n) + ".bin"), pc = dir / ("save" + std::to_string(n) + ".pc");
        if (!fs::exists(bin)) continue;
        ++saves;
        std::vector<uint8_t> b, p;
        CHECK(read_all(bin, b));
        const bool has_pc = fs::exists(pc);
        if (has_pc) CHECK(read_all(pc, p));
        sr::Save s;
        serial_of(dir.filename().string(), s);
        const std::string what = dir.filename().string() + "/save" + std::to_string(n);
        CHECK_STATUS(sr::decode_bin(b, s, what + ".bin"), sr::Status::Ok);
        if (has_pc) CHECK_STATUS(sr::decode_pc(p, s, what + ".pc"), sr::Status::Ok);
        s.summary.flags = sr::Summary::kImported;
        sr::summary_update(s);
        const fs::path out = tmp / dir.filename() / ("save" + std::to_string(n) + ".r1s");
        CHECK_STATUS(sr::write_file(out, s), sr::Status::Ok);
        sr::Save back;
        CHECK_STATUS(sr::read_file(out, back), sr::Status::Ok);
        CHECK(same_save(back, s));
        std::vector<uint8_t> b2, p2;
        CHECK_STATUS(sr::encode_bin(back, b2), sr::Status::Ok);
        const bool bin_same = b2 == b;
        CHECK(bin_same);
        bool pc_set = !sr::has_items(back), pc_bytes = !has_pc;
        if (has_pc) {
            CHECK_STATUS(sr::encode_pc(back, p2), sr::Status::Ok);
            sr::Save orig;
            CHECK_STATUS(sr::decode_pc(p, orig, what + ".pc"), sr::Status::Ok);
            pc_set = same_item_set(sr::all_items(orig), sr::all_items(back));
            pc_bytes = p2 == p;
        }
        CHECK(pc_set);
        // a damaged checksum (one byte of the game block, then of the last level block) refused
        std::vector<uint8_t> d = b;
        d[16 + (n * 37) % 64] ^= 0x10;
        sr::Save x;
        CHECK_STATUS(sr::decode_bin(d, x, what + ".bin (damaged)"), sr::Status::BadChecksum);
        d = b;
        d[d.size() - 12] ^= 0x01;
        CHECK_STATUS(sr::decode_bin(d, x, what + ".bin (damaged)"), sr::Status::BadChecksum);
        std::printf("  save%d: .bin %zu B -> .r1s %llu B -> .bin %s; .pc %s (%zu items) -> %s%s; %zu + %zu records\n", n, b.size(),
                    static_cast<unsigned long long>(fs::file_size(out)), bin_same ? "byte-identical" : "DIFFERENT",
                    has_pc ? (std::to_string(p.size()) + " B").c_str() : "none", sr::all_items(back).size(),
                    pc_set ? "same item set" : "DIFFERENT items", has_pc ? (pc_bytes ? ", byte-identical" : ", other order") : "",
                    back.career.size(), back.planets[0].size());
    }
}

}  // namespace

int main(int argc, char** argv) {
    fs::path tmp;
    std::vector<fs::path> folders;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--tmp") == 0 && i + 1 < argc) tmp = argv[++i];
        else folders.emplace_back(argv[i]);
    }
    if (tmp.empty()) {
        std::error_code ec;
        tmp = fs::temp_directory_path(ec);
    }
    tmp /= "save_r1s_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());

    test_checksum();
    test_summary();
    test_bin();
    test_pc();
    test_r1s_layout();
    test_r1s();
    test_files(tmp / "files");
    if (folders.empty()) {
        std::printf("the card folders: none given, skipped (save_r1s_test [--tmp <folder>] <card folder>...)\n");
    } else {
        int saves = 0;
        for (const fs::path& f : folders) test_folder(f, tmp / "cards", saves);
        std::printf("the card folders: %d saves\n", saves);
        CHECK(saves > 0);
    }
    std::error_code ec;
    fs::remove_all(tmp, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
