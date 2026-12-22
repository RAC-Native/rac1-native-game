// The save system's files (src/game/save/save_system.cpp), without the game: the slots as the virtual card shows them in
// the r1s form, the 0.x import, the .bak / .tmp fallback, a slot stored and deleted.
//
//   save_system_test [--tmp <folder>] [--card <a COPY of the card folder's game directory>]
//
// Always (what ctest runs): synthetic saves. With --card: every save<N>.bin (and save<N>.pc) of that directory imported into
// a saves folder of its own under --tmp, then shown again from the .r1s files: each save<N>.bin byte-identical, each .pc's
// items equal as a set; then stored back from those bytes and shown again: identical. The output gives counts only.
#include <game/save/save_system.h>

#include <formats/save_r1s.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
namespace r1s = rac1::save_r1s;
namespace ss = rac1::save_system;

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

constexpr const char* kNtsc = "BASCUS-97199RATCHET";

std::vector<uint8_t> read_host(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
void write_host(const fs::path& p, const std::vector<uint8_t>& b) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

std::vector<uint8_t> pattern(std::size_t n, uint32_t seed) {
    std::vector<uint8_t> v(n);
    uint32_t x = seed * 2654435761u + 1;
    for (auto& b : v) {
        x = x * 1103515245u + 12345u;
        b = static_cast<uint8_t>(x >> 16);
    }
    return v;
}
r1s::Record record(uint32_t id, std::vector<uint8_t> bytes, std::array<uint8_t, 3> pad = {}) {
    r1s::Record r;
    r.id = id;
    r.bytes = std::move(bytes);
    r.pad = pad;
    return r;
}
std::vector<uint8_t> word(uint32_t v) { return {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)}; }

// A made-up save as the game writes it: the summary's records, one with nonzero padding bytes, 20 level blocks of the
// same records
r1s::Save synthetic(uint32_t seed, bool items) {
    r1s::Save s;
    s.career.push_back(record(0, word(3 + seed % 10)));
    s.career.push_back(record(1, word(1000 * seed + 7)));
    s.career.push_back(record(2, word(seed % 2)));
    s.career.push_back(record(3, word(36000 + seed)));
    s.career.push_back(record(4, {0x00, 0x53, 0x26, 0x09, 0x00, 0x14, 0x03, 0x25}));
    s.career.push_back(record(5, pattern(37, seed), {0x11, 0x22, 0x33}));
    for (int l = 0; l < r1s::kLevels; ++l) {
        s.planets[l].push_back(record(0x100, pattern(12, seed + l)));
        s.planets[l].push_back(record(0x200, pattern(5, seed * 3 + l), {0xaa, 0xbb, 0xcc}));
    }
    if (items) {
        s.settings.push_back({1, {2}});
        s.settings.push_back({37, {1}});
        s.quick_rings.push_back({0x400, pattern(18, seed)});
        s.sessions.push_back({0x201, pattern(40, seed + 9)});
    }
    return s;
}

ss::SlotFiles files_of(const r1s::Save& s) {
    ss::SlotFiles f;
    f.bin = static_cast<bool>(r1s::encode_bin(s, f.bin_bytes));
    if (r1s::has_items(s)) f.pc = static_cast<bool>(r1s::encode_pc(s, f.pc_bytes));
    return f;
}

std::vector<std::pair<uint16_t, std::vector<uint8_t>>> item_set(const std::vector<uint8_t>& pc) {
    r1s::Save s;
    std::vector<std::pair<uint16_t, std::vector<uint8_t>>> v;
    if (!r1s::decode_pc(pc, s, "pc")) return v;
    for (const r1s::Item& it : r1s::all_items(s)) v.emplace_back(it.id, it.bytes);
    std::sort(v.begin(), v.end());
    return v;
}

void synthetic_part(const fs::path& tmp) {
    std::printf("synthetic saves\n");
    std::error_code ec;
    fs::remove_all(tmp, ec);
    const fs::path saves = tmp / "saves", card = tmp / "card";

    // the names
    int slot = -1;
    bool items = true;
    CHECK(ss::card_file_slot(kNtsc, std::string(kNtsc) + "/save3.bin", slot, items) && slot == 3 && !items);
    CHECK(ss::card_file_slot(kNtsc, std::string(kNtsc) + "/save0.pc", slot, items) && slot == 0 && items);
    CHECK(!ss::card_file_slot(kNtsc, std::string(kNtsc) + "/save5.bin", slot, items));
    CHECK(!ss::card_file_slot(kNtsc, "BESCES-50916RATCHET/save1.bin", slot, items));
    CHECK(!ss::card_file_slot(kNtsc, std::string(kNtsc) + "/icon.sys", slot, items));
    CHECK(!ss::card_file_slot(kNtsc, std::string(kNtsc) + "/save1.binx", slot, items));
    CHECK(!ss::card_file_slot("", "/save1.bin", slot, items));
    std::string serial;
    uint8_t region = 0;
    CHECK(ss::game_dir_disc(kNtsc, serial, region) && serial == "SCUS-97199" && region == 1);
    CHECK(ss::game_dir_disc("BESCES-50916RATCHET", serial, region) && serial == "SCES-50916" && region == 2);
    CHECK(!ss::game_dir_disc("BXOTHER", serial, region));
    CHECK(ss::slot_path(saves, 2) == saves / "save2.r1s");

    // the import: slot 0 with a .pc, slot 1 without, slot 2 damaged, slot 3 of other ids per level, slot 4 none
    ss::Slots c{}, out{};
    c[0] = files_of(synthetic(1, true));
    c[1] = files_of(synthetic(2, false));
    c[2] = files_of(synthetic(3, false));
    c[2].bin_bytes[100] ^= 0x40;
    r1s::Save odd = synthetic(4, false);
    odd.planets[7][0].id = 0x101;
    c[3] = files_of(odd);
    CHECK(c[0].bin && c[0].pc && c[1].bin && !c[1].pc && c[3].bin);
    ss::LoadReport rep = ss::card_slots(saves, kNtsc, card, c, out);
    CHECK(rep.imported == 2 && rep.refused == 2 && rep.from_r1s == 0 && rep.from_backup == 0 && rep.unreadable == 0);
    CHECK(fs::exists(ss::slot_path(saves, 0)) && fs::exists(ss::slot_path(saves, 1)));
    CHECK(!fs::exists(ss::slot_path(saves, 2)) && !fs::exists(ss::slot_path(saves, 3)) && !fs::exists(ss::slot_path(saves, 4)));
    for (int i = 0; i < 4; ++i) CHECK(out[i].bin && out[i].bin_bytes == c[i].bin_bytes && out[i].pc == c[i].pc && out[i].pc_bytes == c[i].pc_bytes);
    CHECK(!out[4].bin && !out[4].pc);
    r1s::Save got;
    CHECK(r1s::read_file(ss::slot_path(saves, 0), got));
    CHECK(got.serial == "SCUS-97199" && got.region == r1s::Region::NtscU);
    CHECK((got.summary.flags & r1s::Summary::kImported) != 0 && got.summary.bolts == 1007 && got.summary.level == 4);
    CHECK(got.settings.size() == 2 && got.quick_rings.size() == 1 && got.sessions.size() == 1);
    CHECK(got.career[5].pad == (std::array<uint8_t, 3>{0x11, 0x22, 0x33}));

    // shown again: from the .r1s files, the card folder's saves no longer read; the bytes as the game wrote them
    ss::Slots c2{}, out2{};
    c2[0] = files_of(synthetic(50, false));  // (another save on the card folder: ignored, slot 0 has its .r1s)
    rep = ss::card_slots(saves, kNtsc, card, c2, out2);
    CHECK(rep.from_r1s == 2 && rep.imported == 0 && rep.refused == 0);
    CHECK(out2[0].bin_bytes == c[0].bin_bytes && out2[0].pc && item_set(out2[0].pc_bytes) == item_set(c[0].pc_bytes));
    CHECK(out2[1].bin_bytes == c[1].bin_bytes && !out2[1].pc);
    CHECK(!out2[2].bin && !out2[3].bin && !out2[4].bin);

    // a slot stored: the blocks as written (pads kept), the items, the summary, the .bak; an unknown chunk carried over
    r1s::Save s5 = synthetic(5, true);
    s5.career[5].pad = {0xde, 0xad, 0x01};
    ss::SlotFiles f5 = files_of(s5);
    r1s::Save with_extra;
    CHECK(r1s::read_file(ss::slot_path(saves, 1), with_extra));
    with_extra.extra.push_back({r1s::fourcc("XTRA"), 1, {1, 2, 3, 4}});
    CHECK(r1s::write_file(ss::slot_path(saves, 1), with_extra));
    CHECK(ss::slot_store(saves, kNtsc, 1, f5));
    r1s::Save st;
    CHECK(r1s::read_file(ss::slot_path(saves, 1), st));
    CHECK(st.extra.size() == 1 && st.extra[0].bytes == (std::vector<uint8_t>{1, 2, 3, 4}));
    CHECK((st.summary.flags & r1s::Summary::kImported) == 0 && st.summary.bolts == 5007 && st.summary.play_time == 36005);
    CHECK(st.career[5].pad == (std::array<uint8_t, 3>{0xde, 0xad, 0x01}));
    std::vector<uint8_t> back;
    CHECK(r1s::encode_bin(st, back) && back == f5.bin_bytes);
    fs::path bak = ss::slot_path(saves, 1);
    bak += ".bak";
    CHECK(fs::exists(bak));
    // a .bin that is not what the game writes: refused, the file before kept
    const std::vector<uint8_t> before = read_host(ss::slot_path(saves, 1));
    ss::SlotFiles bad = f5;
    bad.bin_bytes.resize(bad.bin_bytes.size() - 4);
    CHECK(!ss::slot_store(saves, kNtsc, 1, bad));
    CHECK(read_host(ss::slot_path(saves, 1)) == before);
    // a slot without items stored: its .r1s holds none
    CHECK(ss::slot_store(saves, kNtsc, 4, files_of(synthetic(6, false))));
    r1s::Save s4;
    CHECK(r1s::read_file(ss::slot_path(saves, 4), s4) && !r1s::has_items(s4));

    // the crash between the writer's two renames: no .r1s, its .bak and .tmp there -> the .bak taken
    const fs::path p1 = ss::slot_path(saves, 1);
    fs::path tmp1 = p1;
    tmp1 += ".tmp";
    const std::vector<uint8_t> bak_bytes = read_host(bak);
    fs::copy_file(p1, tmp1, fs::copy_options::overwrite_existing, ec);
    fs::remove(p1, ec);
    ss::Slots none{}, out3{};
    rep = ss::card_slots(saves, kNtsc, card, none, out3);
    CHECK(rep.from_backup == 1 && rep.from_r1s == 2);
    r1s::Save from_bak;
    CHECK(r1s::parse(bak_bytes, from_bak));
    std::vector<uint8_t> bak_bin;
    CHECK(r1s::encode_bin(from_bak, bak_bin) && out3[1].bin && out3[1].bin_bytes == bak_bin);
    // only the .tmp, whole: taken; a .tmp cut short: not taken, and the card folder's save imported instead
    fs::remove(bak, ec);
    rep = ss::card_slots(saves, kNtsc, card, none, out3);
    CHECK(rep.from_backup == 1 && out3[1].bin && out3[1].bin_bytes == f5.bin_bytes);
    std::vector<uint8_t> cut = read_host(tmp1);
    cut.resize(cut.size() / 2);
    fs::remove(tmp1, ec);
    write_host(tmp1, cut);
    ss::Slots c4{};
    c4[1] = files_of(synthetic(7, false));
    CHECK(ss::slot_marked(saves, 1));  // (stored above: marked; taken away here to try the import)
    fs::remove(ss::slot_marker_path(saves, 1), ec);
    rep = ss::card_slots(saves, kNtsc, card, c4, out3);
    CHECK(rep.from_backup == 0 && rep.imported == 1 && out3[1].bin_bytes == c4[1].bin_bytes);
    // an unreadable .r1s: the slot shows nothing, the card folder's save not imported over it
    std::vector<uint8_t> broken = read_host(ss::slot_path(saves, 4));
    broken[0x60] ^= 1;
    fs::remove(ss::slot_path(saves, 4), ec);
    write_host(ss::slot_path(saves, 4), broken);
    ss::Slots c5{};
    c5[4] = files_of(synthetic(8, false));
    rep = ss::card_slots(saves, kNtsc, card, c5, out3);
    CHECK(rep.unreadable == 1 && !out3[4].bin && read_host(ss::slot_path(saves, 4)) == broken);

    // a slot deleted: its .r1s, .bak and .tmp removed
    CHECK(ss::slot_store(saves, kNtsc, 0, files_of(synthetic(9, true))));
    fs::path bak0 = ss::slot_path(saves, 0), tmp0 = ss::slot_path(saves, 0);
    bak0 += ".bak";
    tmp0 += ".tmp";
    write_host(tmp0, {1, 2, 3});
    CHECK(fs::exists(bak0));
    CHECK(ss::slot_store(saves, kNtsc, 0, ss::SlotFiles{}));
    CHECK(!fs::exists(ss::slot_path(saves, 0)) && !fs::exists(bak0) && !fs::exists(tmp0));
    fs::remove_all(tmp, ec);
}

// The game's own reading of a slot's summary (0x24d118 on the game block at +8 of a save<N>.bin: the first five records'
// data at +0x10, +0x1c, +0x28, +0x34, +0x40 of the block)
ss::SlotSummary game_summary(const std::vector<uint8_t>& b) {
    auto u32 = [&b](size_t at) { return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24; };
    ss::SlotSummary m;
    m.level = static_cast<int32_t>(u32(8 + 0x10));
    m.bolts = u32(8 + 0x1c);
    m.challenge = u32(8 + 0x28);
    m.play_time = u32(8 + 0x34);
    for (size_t i = 0; i < 8; ++i) m.clock[i] = b[8 + 0x40 + i];
    return m;
}
bool same_summary(const ss::SlotSummary& a, const ss::SlotSummary& b) {
    return a.level == b.level && a.bolts == b.bolts && a.challenge == b.challenge && a.play_time == b.play_time && a.clock == b.clock;
}

// What the owners read and write, per chunk: a fake owner of each chunk (the real ones are the game's code), the item list
// as a save<N>.pc (the card form's file) and as a slot's .r1s, and the apply's order of calls
namespace {
struct Calls {
    std::vector<std::string> log;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> read[ss::kItemChunks];
    bool have_items = false;
} g_calls;

template <int N>
void fake_reset(bool items) {
    g_calls.log.push_back("reset" + std::to_string(N) + (items ? "+" : "-"));
}
template <int N>
void fake_loaded(bool items) {
    g_calls.log.push_back("loaded" + std::to_string(N) + (items ? "+" : "-"));
}
template <uint32_t Id, ss::ItemChunk C>
bool fake_read(uint32_t id, const uint8_t* p, uint32_t size) {
    if (ss::item_chunk(static_cast<uint16_t>(id)) != C || (Id != 0 && id != Id)) return false;
    g_calls.read[static_cast<int>(C)].emplace_back(id, std::vector<uint8_t>(p, p + size));
    return true;
}
// level-mods owner: two items around the sessions owner's one (as the game's level owner calls them)
void fake_write_levels(ss::ItemList& out) {
    const std::vector<uint8_t> a = pattern(9, 1), b = pattern(30, 2), c = {1, 2, 3};
    out.put(ss::ItemChunk::LevelMods, 0x200, a);
    out.put(ss::ItemChunk::Sessions, 0x201, b);
    out.put(ss::ItemChunk::LevelMods, 0x200, c);
}
void fake_write_plugins(ss::ItemList& out) {
    const std::vector<uint8_t> a = pattern(21, 3);
    out.put(ss::ItemChunk::Plugins, 0x300, a);
}
void fake_write_rings(ss::ItemList& out) {
    const std::vector<uint8_t> a = pattern(18, 4);
    out.put(ss::ItemChunk::QuickRings, 0x400, a);
}
void fake_write_settings(ss::ItemList& out) {
    const uint8_t one = 2, mode = 1;
    out.put(ss::ItemChunk::Settings, 1, std::span<const uint8_t>(&one, 1));
    out.put(ss::ItemChunk::Settings, 37, std::span<const uint8_t>(&mode, 1));
}
}  // namespace

void items_part(const fs::path& tmp) {
    std::printf("the items by owner\n");
    std::error_code ec;
    fs::remove_all(tmp, ec);

    // the chunks, and what an owner may put
    CHECK(ss::item_chunk(1) == ss::ItemChunk::Settings && ss::item_chunk(37) == ss::ItemChunk::Settings);
    CHECK(ss::item_chunk(0x200) == ss::ItemChunk::LevelMods && ss::item_chunk(0x201) == ss::ItemChunk::Sessions);
    CHECK(ss::item_chunk(0x300) == ss::ItemChunk::Plugins && ss::item_chunk(0x400) == ss::ItemChunk::QuickRings);
    CHECK(ss::item_chunk(0x555) == ss::ItemChunk::Settings);  // (as the .r1s sorts an id nobody takes)
    CHECK(std::string(ss::item_chunk_name(ss::ItemChunk::Plugins)) == "PLUG" && std::string(ss::item_chunk_name(ss::ItemChunk::QuickRings)) == "QRNG");
    ss::ItemList l;
    const std::vector<uint8_t> five = pattern(5, 7), big(0x10000, 1), edge(0xffff, 2);
    CHECK(!l.put(ss::ItemChunk::Plugins, 0x200, five));      // (not the plugins' id)
    CHECK(!l.put(ss::ItemChunk::LevelMods, 0x200, big));     // (over 0xffff bytes)
    CHECK(l.put(ss::ItemChunk::LevelMods, 0x200, edge));     // (the most one item holds)
    CHECK(l.put(ss::ItemChunk::Settings, 5, std::span<const uint8_t>()));  // (an item with no bytes)
    CHECK(l.entries.size() == 2);

    // the owners, in order (added out of order); the pc as the card form writes it, in the order put
    ss::item_owner_add({"rings", 30, fake_write_rings, fake_reset<3>, fake_read<0x400, ss::ItemChunk::QuickRings>, fake_loaded<3>});
    ss::item_owner_add({"levels", 10, fake_write_levels, fake_reset<1>, fake_read<0, ss::ItemChunk::LevelMods>, fake_loaded<1>});
    ss::item_owner_add({"settings", 0, fake_write_settings, fake_reset<0>, fake_read<0, ss::ItemChunk::Settings>, nullptr});
    ss::item_owner_add({"plugins", 20, fake_write_plugins, fake_reset<2>, fake_read<0x300, ss::ItemChunk::Plugins>, fake_loaded<2>});
    ss::item_owner_add({"sessions", 11, nullptr, nullptr, fake_read<0x201, ss::ItemChunk::Sessions>, nullptr});
    CHECK(ss::item_owner_count() == 5);
    const ss::ItemList made = ss::items_make();
    CHECK(made.entries.size() == 7);
    const std::vector<uint8_t> pc = made.pc_bytes();
    CHECK(pc.size() > 8 && std::memcmp(pc.data(), "R1PC", 4) == 0 && pc[4] == 1 && pc[5] == 0 && pc[6] == 7 && pc[7] == 0);
    int order[7];
    for (size_t i = 0; i < 7; ++i) order[i] = static_cast<int>(made.entries[i].item.id);
    CHECK(order[0] == 1 && order[1] == 37 && order[2] == 0x200 && order[3] == 0x201 && order[4] == 0x200 && order[5] == 0x300 && order[6] == 0x400);
    // the per-chunk views
    CHECK(made.chunk(ss::ItemChunk::LevelMods).size() == 2 && made.chunk(ss::ItemChunk::Sessions).size() == 1);
    CHECK(made.chunk(ss::ItemChunk::Settings).size() == 2 && made.chunk(ss::ItemChunk::Plugins).size() == 1 && made.chunk(ss::ItemChunk::QuickRings).size() == 1);
    // the bytes appended as items: the same as the pc without its header
    std::vector<uint8_t> raw;
    CHECK(made.append_items(raw) == 7 && raw.size() + 8 == pc.size() && std::equal(raw.begin(), raw.end(), pc.begin() + 8));

    // read back: the list, tolerant of a cut item
    ss::ItemList back;
    CHECK(ss::ItemList::from_pc(pc, back) && back.entries.size() == 7);
    for (size_t i = 0; i < 7; ++i) CHECK(back.entries[i].chunk == made.entries[i].chunk && back.entries[i].item.id == made.entries[i].item.id && back.entries[i].item.bytes == made.entries[i].item.bytes);
    std::vector<uint8_t> cut(pc.begin(), pc.end() - 5);  // (the last item runs past the end: the six before it kept)
    CHECK(ss::ItemList::from_pc(cut, back) && back.entries.size() == 6);
    std::vector<uint8_t> bad = pc;
    bad[1] = 'X';
    CHECK(!ss::ItemList::from_pc(bad, back) && back.entries.empty());
    CHECK(!ss::ItemList::from_pc(std::vector<uint8_t>(pc.begin(), pc.begin() + 7), back));

    // the card form: the pc is the slot's save<N>.pc as it is; the r1s form: the same bytes stored with a save, each chunk's items
    // as the owners put them (the items regrouped by chunk, in order within each)
    ss::SlotFiles f = files_of(synthetic(5, false));
    f.pc = true;
    f.pc_bytes = pc;
    CHECK(ss::slot_store(tmp / "saves", kNtsc, 1, f));
    r1s::Save st;
    CHECK(static_cast<bool>(r1s::read_file(ss::slot_path(tmp / "saves", 1), st)));
    CHECK(st.settings.size() == 2 && st.level_mods.size() == 2 && st.sessions.size() == 1 && st.plugins.size() == 1 && st.quick_rings.size() == 1);
    CHECK(st.level_mods[0].bytes == made.entries[2].item.bytes && st.level_mods[1].bytes == made.entries[4].item.bytes);
    CHECK(st.sessions[0].bytes == made.entries[3].item.bytes && st.plugins[0].bytes == made.entries[5].item.bytes && st.quick_rings[0].bytes == made.entries[6].item.bytes);
    ss::Slots card{}, shown{};
    ss::card_slots(tmp / "saves", kNtsc, tmp / "nocard", card, shown);
    ss::ItemList slot_items;
    CHECK(shown[1].pc && ss::ItemList::from_pc(shown[1].pc_bytes, slot_items) && slot_items.entries.size() == 7);
    for (int c = 0; c < ss::kItemChunks; ++c) {
        const std::vector<r1s::Item> a = made.chunk(static_cast<ss::ItemChunk>(c)), b = slot_items.chunk(static_cast<ss::ItemChunk>(c));
        bool same = a.size() == b.size();
        for (size_t i = 0; same && i < a.size(); ++i) same = a[i].id == b[i].id && a[i].bytes == b[i].bytes;
        CHECK(same);
    }
    // (the card form's order is the order put; the r1s form's pc is encode_pc's: the settings, level mods, sessions, plugins, rings)
    CHECK(slot_items.entries[2].item.id == 0x200 && slot_items.entries[3].item.id == 0x200 && slot_items.entries[4].item.id == 0x201);

    // the apply: every owner reset, each item to the first owner that has it, every owner told
    g_calls = Calls{};
    CHECK(ss::items_apply(&pc) == ss::Applied::Ok);
    const std::vector<std::string> want_ok = {"reset0+", "reset1+", "reset2+", "reset3+", "loaded1+", "loaded2+", "loaded3+"};
    CHECK(g_calls.log == want_ok);
    CHECK(g_calls.read[static_cast<int>(ss::ItemChunk::LevelMods)].size() == 2 && g_calls.read[static_cast<int>(ss::ItemChunk::Sessions)].size() == 1);
    CHECK(g_calls.read[static_cast<int>(ss::ItemChunk::Settings)].size() == 2 && g_calls.read[static_cast<int>(ss::ItemChunk::Plugins)].size() == 1);
    CHECK(g_calls.read[static_cast<int>(ss::ItemChunk::QuickRings)].size() == 1);
    CHECK(g_calls.read[static_cast<int>(ss::ItemChunk::LevelMods)][1].second == made.entries[4].item.bytes);
    g_calls = Calls{};
    CHECK(ss::items_apply(nullptr) == ss::Applied::None);  // (an older save: reset and loaded with no items)
    CHECK((g_calls.log == std::vector<std::string>{"reset0-", "reset1-", "reset2-", "reset3-", "loaded1-", "loaded2-", "loaded3-"}));
    g_calls = Calls{};
    CHECK(ss::items_apply(&bad) == ss::Applied::Invalid);  // (not a .pc: reset only, nothing read)
    CHECK((g_calls.log == std::vector<std::string>{"reset0-", "reset1-", "reset2-", "reset3-"}));
    CHECK(g_calls.read[0].empty() && g_calls.read[1].empty());
    // an item nobody claims by id (a newer build's) goes to the settings' owner, which takes the settings' chunk
    ss::ItemList odd;
    odd.entries.push_back({ss::ItemChunk::Settings, {0x555, {9}}});
    g_calls = Calls{};
    const std::vector<uint8_t> odd_pc = odd.pc_bytes();
    CHECK(ss::items_apply(&odd_pc) == ss::Applied::Ok && g_calls.read[static_cast<int>(ss::ItemChunk::Settings)].size() == 1);
}

// The slots' markers (a deleted save not imported again), the .bak taken for an unreadable .r1s, the summaries
void marker_part(const fs::path& tmp) {
    std::printf("the markers, the .bak of an unreadable file, the summaries\n");
    std::error_code ec;
    fs::remove_all(tmp, ec);
    const fs::path saves = tmp / "saves", card = tmp / "card";
    ss::Slots c{}, out{};
    c[0] = files_of(synthetic(11, true));
    c[2] = files_of(synthetic(12, false));
    ss::LoadReport rep = ss::card_slots(saves, kNtsc, card, c, out);
    CHECK(rep.imported == 2 && ss::slot_marked(saves, 0) && ss::slot_marked(saves, 2) && !ss::slot_marked(saves, 1));
    CHECK(fs::file_size(ss::slot_marker_path(saves, 0), ec) > 10 && fs::file_size(ss::slot_marker_path(saves, 0), ec) < 300);
    // deleted: the .r1s gone, the marker kept, the card folder's save not imported again
    CHECK(ss::slot_store(saves, kNtsc, 0, ss::SlotFiles{}));
    CHECK(!fs::exists(ss::slot_path(saves, 0)) && ss::slot_marked(saves, 0));
    rep = ss::card_slots(saves, kNtsc, card, c, out);
    CHECK(rep.imported == 0 && rep.from_r1s == 1 && !out[0].bin && out[2].bin);
    // a slot first written by a store: marked; deleted, a card folder's save in that slot is not imported
    CHECK(ss::slot_store(saves, kNtsc, 3, files_of(synthetic(13, false))) && ss::slot_marked(saves, 3));
    CHECK(ss::slot_store(saves, kNtsc, 3, ss::SlotFiles{}));
    ss::Slots c3{};
    c3[3] = files_of(synthetic(14, false));
    rep = ss::card_slots(saves, kNtsc, card, c3, out);
    CHECK(rep.imported == 0 && !out[3].bin);
    // a marker that cannot be made: false (its folder a file)
    write_host(tmp / "a_file", {1});
    CHECK(!ss::slot_mark(tmp / "a_file" / "saves", 0, "test"));
    // an unreadable .r1s with its .bak: the .bak's save, both files left
    const ss::SlotFiles first = files_of(synthetic(15, true)), second = files_of(synthetic(16, true));
    CHECK(ss::slot_store(saves, kNtsc, 4, first) && ss::slot_store(saves, kNtsc, 4, second));
    std::vector<uint8_t> broken = read_host(ss::slot_path(saves, 4));
    broken[0x60] ^= 1;
    fs::remove(ss::slot_path(saves, 4), ec);
    write_host(ss::slot_path(saves, 4), broken);
    rep = ss::card_slots(saves, kNtsc, card, ss::Slots{}, out);
    CHECK(rep.from_backup == 1 && rep.unreadable == 0 && out[4].bin && out[4].bin_bytes == first.bin_bytes && out[4].pc_bytes == first.pc_bytes);
    CHECK(read_host(ss::slot_path(saves, 4)) == broken);
    // unreadable, no .bak: no save
    fs::path bak = ss::slot_path(saves, 4);
    bak += ".bak";
    fs::remove(bak, ec);
    rep = ss::card_slots(saves, kNtsc, card, ss::Slots{}, out);
    CHECK(rep.unreadable == 1 && !out[4].bin);
    // the summaries: the header's equal the game's own reading; a bad checksum read as the game reads it, flagged
    int same = 0;
    for (uint32_t seed = 20; seed < 30; ++seed) {
        const ss::SlotFiles f = files_of(synthetic(seed, seed % 2 == 0));
        const ss::SlotSummary m = ss::slot_summary(f);
        if (same_summary(m, game_summary(f.bin_bytes)) && !m.bad) ++same;
    }
    CHECK(same == 10);
    ss::SlotFiles damaged = files_of(synthetic(31, false));
    damaged.bin_bytes[8 + 0x50] ^= 0x40;
    const ss::SlotSummary md = ss::slot_summary(damaged);
    CHECK(md.bad && same_summary(md, game_summary(damaged.bin_bytes)));
    CHECK(ss::slot_summary(ss::SlotFiles{}).level == -1);
    fs::remove_all(tmp, ec);
}

// The card folder's game directory (a copy): every save imported, shown again, stored back and shown again
void card_part(const fs::path& dir, const fs::path& tmp) {
    std::printf("the saves of a card folder's directory (a copy)\n");
    std::error_code ec;
    const fs::path saves = tmp / "card_saves";
    fs::remove_all(saves, ec);
    const std::string game = dir.filename().string();
    ss::Slots c{}, out{};
    int bins = 0, pcs = 0;
    for (int i = 0; i < ss::kSlots; ++i) {
        const fs::path b = dir / ("save" + std::to_string(i) + ".bin"), p = dir / ("save" + std::to_string(i) + ".pc");
        if (fs::exists(b)) c[i].bin = true, c[i].bin_bytes = read_host(b), ++bins;
        if (fs::exists(p)) c[i].pc = true, c[i].pc_bytes = read_host(p), ++pcs;
    }
    ss::LoadReport rep = ss::card_slots(saves, game, dir.parent_path(), c, out);
    std::printf("  %d saves, %d with a .pc: %d imported, %d refused\n", bins, pcs, rep.imported, rep.refused);
    CHECK(rep.imported == bins && rep.refused == 0);
    ss::Slots again{};
    rep = ss::card_slots(saves, game, dir.parent_path(), ss::Slots{}, again);
    CHECK(rep.from_r1s == bins);
    int same_bin = 0, same_items = 0, same_sum = 0;
    for (int i = 0; i < ss::kSlots; ++i) {
        if (!c[i].bin) continue;
        if (same_summary(ss::slot_summary(again[i]), game_summary(c[i].bin_bytes)) && !ss::slot_summary(again[i]).bad) ++same_sum;
        if (again[i].bin_bytes == c[i].bin_bytes) ++same_bin;
        if (again[i].pc == c[i].pc && (!c[i].pc || item_set(again[i].pc_bytes) == item_set(c[i].pc_bytes))) ++same_items;
        CHECK(ss::slot_store(saves, game, i, again[i]));
    }
    std::printf("  shown from the .r1s files: %d save<N>.bin byte-identical, %d with equal items\n", same_bin, same_items);
    CHECK(same_bin == bins && same_items == bins);
    std::printf("  summaries from the .r1s equal to the game's own reading of the card's save<N>.bin: %d\n", same_sum);
    CHECK(same_sum == bins);
    ss::Slots third{};
    rep = ss::card_slots(saves, game, dir.parent_path(), ss::Slots{}, third);
    int same3 = 0;
    for (int i = 0; i < ss::kSlots; ++i)
        if (c[i].bin && third[i].bin_bytes == again[i].bin_bytes && third[i].pc_bytes == again[i].pc_bytes) ++same3;
    std::printf("  stored back and shown again: %d identical\n", same3);
    CHECK(same3 == bins);
    fs::remove_all(saves, ec);
}

// What the level mods' owner and the quick rings' owner do with a save's items, as plain functions (the real owners are the
// game's code): a level item of a mod that is not on is kept as read and put again with its "made on it" word cleared; the rings'
// item is kept as read. A save made of such items goes through both forms and is made again.
namespace {
struct Carry {
    std::vector<std::vector<uint8_t>> levels;  // the level mods' items read, in order
    std::vector<uint8_t> rings;
};
void carry_read(const ss::ItemList& items, Carry& c) {
    c = Carry{};
    for (const ss::ItemList::Entry& e : items.entries) {
        if (e.item.id == 0x200) c.levels.push_back(e.item.bytes);
        else if (e.item.id == 0x400) c.rings = e.item.bytes;
    }
}
ss::ItemList carry_write(const Carry& c) {
    ss::ItemList out;
    for (std::vector<uint8_t> raw : c.levels) {
        if (raw.size() >= 8) std::fill(raw.begin() + 4, raw.begin() + 8, uint8_t{0});
        out.put(ss::ItemChunk::LevelMods, 0x200, raw);
    }
    if (!c.rings.empty()) out.put(ss::ItemChunk::QuickRings, 0x400, c.rings);
    return out;
}
// a level mod's item as level_slots writes it: version 1, on, from, the level.id, the records
std::vector<uint8_t> level_item(const std::string& id, uint32_t on, int32_t from, const std::vector<uint8_t>& records) {
    std::vector<uint8_t> it;
    for (uint32_t v : {1u, on, static_cast<uint32_t>(from), static_cast<uint32_t>(id.size())}) {
        const std::vector<uint8_t> w = word(v);
        it.insert(it.end(), w.begin(), w.end());
    }
    it.insert(it.end(), id.begin(), id.end());
    const std::vector<uint8_t> n = word(static_cast<uint32_t>(records.size()));
    it.insert(it.end(), n.begin(), n.end());
    it.insert(it.end(), records.begin(), records.end());
    return it;
}
}  // namespace

void carry_part(const fs::path& tmp) {
    std::printf("level items of a mod that is not installed, and the quick rings, through both forms\n");
    std::error_code ec;
    fs::remove_all(tmp, ec);
    const fs::path saves = tmp / "saves";
    // a save made on a mod's level (two level mods' items, the first one "on", and the rings' item)
    const std::vector<uint8_t> ring_item = {1, 2, 3, 0, 5, 0, 7, 0, 9, 0, 11, 12, 0, 0, 15, 0, 0, 18};
    ss::ItemList made;
    made.put(ss::ItemChunk::Settings, 1, std::vector<uint8_t>{2});
    made.put(ss::ItemChunk::LevelMods, 0x200, level_item("ghost-mod", 1, 4, pattern(40, 5)));
    made.put(ss::ItemChunk::LevelMods, 0x200, level_item("other-mod", 0, -1, pattern(9, 6)));
    made.put(ss::ItemChunk::QuickRings, 0x400, ring_item);
    ss::SlotFiles f = files_of(synthetic(31, false));
    f.pc = true;
    f.pc_bytes = made.pc_bytes();

    // the card form: the bytes of the .pc as they are; the owners read them (the two level items and the rings), write them again:
    // the same items but for the "made on it" word of the first, and the order of the card form's .pc (put order)
    ss::ItemList card_items;
    CHECK(ss::ItemList::from_pc(f.pc_bytes, card_items));
    Carry c;
    carry_read(card_items, c);
    CHECK(c.levels.size() == 2 && c.rings == ring_item);
    const ss::ItemList again = carry_write(c);
    CHECK(again.chunk(ss::ItemChunk::LevelMods).size() == 2 && again.chunk(ss::ItemChunk::QuickRings).size() == 1);
    CHECK(again.chunk(ss::ItemChunk::QuickRings)[0].bytes == ring_item);
    std::vector<uint8_t> first_cleared = made.chunk(ss::ItemChunk::LevelMods)[0].bytes;
    std::fill(first_cleared.begin() + 4, first_cleared.begin() + 8, uint8_t{0});
    CHECK(again.chunk(ss::ItemChunk::LevelMods)[0].bytes == first_cleared);
    CHECK(again.chunk(ss::ItemChunk::LevelMods)[1].bytes == made.chunk(ss::ItemChunk::LevelMods)[1].bytes);  // (not on: unchanged)

    // the r1s form: stored, shown again (the slot's items read), the owners' read and write, stored in another slot: the chunks
    // LMOD and QRNG hold the same items
    CHECK(ss::slot_store(saves, kNtsc, 1, f));
    ss::Slots card{}, shown{};
    ss::card_slots(saves, kNtsc, tmp / "nocard", card, shown);
    ss::ItemList slot_items;
    CHECK(shown[1].pc && ss::ItemList::from_pc(shown[1].pc_bytes, slot_items));
    CHECK(slot_items.chunk(ss::ItemChunk::LevelMods).size() == 2 && slot_items.chunk(ss::ItemChunk::QuickRings).size() == 1);
    Carry c2;
    carry_read(slot_items, c2);
    CHECK(c2.levels == c.levels && c2.rings == c.rings);
    ss::SlotFiles g = files_of(synthetic(32, false));
    g.pc = true;
    g.pc_bytes = carry_write(c2).pc_bytes();
    CHECK(ss::slot_store(saves, kNtsc, 2, g));
    ss::Slots shown2{};
    ss::card_slots(saves, kNtsc, tmp / "nocard", card, shown2);
    ss::ItemList slot2_items;
    CHECK(shown2[2].pc && ss::ItemList::from_pc(shown2[2].pc_bytes, slot2_items));
    CHECK(slot2_items.chunk(ss::ItemChunk::LevelMods).size() == 2 && slot2_items.chunk(ss::ItemChunk::LevelMods)[0].bytes == first_cleared);
    CHECK(slot2_items.chunk(ss::ItemChunk::LevelMods)[1].bytes == made.chunk(ss::ItemChunk::LevelMods)[1].bytes);
    CHECK(slot2_items.chunk(ss::ItemChunk::QuickRings)[0].bytes == ring_item);
    // (an item of a newer version, its bytes unknown: kept as they are in both forms)
    ss::ItemList newer;
    newer.put(ss::ItemChunk::LevelMods, 0x200, std::vector<uint8_t>{9, 0, 0, 0, 1, 0, 0, 0, 0xde, 0xad});
    ss::SlotFiles h = files_of(synthetic(33, false));
    h.pc = true;
    h.pc_bytes = newer.pc_bytes();
    CHECK(ss::slot_store(saves, kNtsc, 3, h));
    ss::Slots shown3{};
    ss::card_slots(saves, kNtsc, tmp / "nocard", card, shown3);
    ss::ItemList slot3_items;
    CHECK(shown3[3].pc && ss::ItemList::from_pc(shown3[3].pc_bytes, slot3_items) && slot3_items.chunk(ss::ItemChunk::LevelMods).size() == 1);
    CHECK(slot3_items.chunk(ss::ItemChunk::LevelMods)[0].bytes == newer.chunk(ss::ItemChunk::LevelMods)[0].bytes);
    fs::remove_all(tmp, ec);
}

// A store that fails: what is left on the disk, the slot's file as it was, the next store working once the folder is back
void failure_part(const fs::path& tmp) {
    std::printf("stores that fail\n");
    std::error_code ec;
    fs::remove_all(tmp, ec);
    ss::SlotFiles f = files_of(synthetic(41, true)), g = files_of(synthetic(42, true));
    auto names = [](const fs::path& dir) {
        std::vector<std::string> v;
        std::error_code e;
        for (const auto& it : fs::directory_iterator(dir, e)) v.push_back(it.path().filename().string());
        std::sort(v.begin(), v.end());
        return v;
    };

    // a file in the saves folder's place: nothing stored, nothing made, the file left as it is; the slots read show nothing
    const fs::path blocked = tmp / "blocked" / "saves";
    write_host(blocked, {1, 2, 3});
    CHECK(!ss::slot_store(blocked, kNtsc, 1, f));
    CHECK(fs::is_regular_file(blocked) && read_host(blocked) == std::vector<uint8_t>({1, 2, 3}) && !ss::slot_marked(blocked, 1));
    ss::Slots card{}, shown{};
    const ss::LoadReport rep = ss::card_slots(blocked, kNtsc, tmp / "nocard", card, shown);
    CHECK(rep.from_r1s == 0 && rep.imported == 0 && !shown[1].bin);
    // the folder back (the file taken away): the next store works, with its marker, and no .tmp / .bak is left
    fs::remove(blocked, ec);
    CHECK(ss::slot_store(blocked, kNtsc, 1, f));
    CHECK(names(blocked) == std::vector<std::string>({"save1.r1s", "save1.used"}));

    // a store over a file already there, failing at its first step (the .tmp's name is a folder): the file and the folder stay, the
    // file's bytes as they were; once the folder is gone the next store works and keeps the one before as .bak
    const fs::path saves = tmp / "saves";
    CHECK(ss::slot_store(saves, kNtsc, 2, f));
    const std::vector<uint8_t> before = read_host(ss::slot_path(saves, 2));
    fs::path tmpname = ss::slot_path(saves, 2);
    tmpname += ".tmp";
    fs::create_directories(tmpname / "inside");
    CHECK(!ss::slot_store(saves, kNtsc, 2, g));
    CHECK(read_host(ss::slot_path(saves, 2)) == before && fs::is_directory(tmpname));
    CHECK(names(saves) == std::vector<std::string>({"save2.r1s", "save2.r1s.tmp", "save2.used"}));
    fs::remove_all(tmpname, ec);
    CHECK(ss::slot_store(saves, kNtsc, 2, g));
    fs::path bakname = ss::slot_path(saves, 2);
    bakname += ".bak";
    CHECK(read_host(bakname) == before && read_host(ss::slot_path(saves, 2)) != before);
    CHECK(names(saves) == std::vector<std::string>({"save2.r1s", "save2.r1s.bak", "save2.used"}));

    // the file before cannot be kept as .bak (its name is a folder with something in it): the new file is not put in place, its
    // .tmp is removed, the file stays as it was
    const std::vector<uint8_t> now = read_host(ss::slot_path(saves, 2));
    fs::remove(bakname, ec);
    fs::create_directories(bakname / "inside");
    write_host(bakname / "inside" / "x", {7});
    CHECK(!ss::slot_store(saves, kNtsc, 2, f));
    CHECK(read_host(ss::slot_path(saves, 2)) == now && fs::is_directory(bakname));
    CHECK(names(saves) == std::vector<std::string>({"save2.r1s", "save2.r1s.bak", "save2.used"}));
    fs::remove_all(bakname, ec);
    CHECK(ss::slot_store(saves, kNtsc, 2, f) && read_host(bakname) == now);

    // a folder that cannot be written (permissions): skipped where the folder stays writable (the account is not restricted, or
    // the platform has no such permissions)
    const fs::path ro = tmp / "ro";
    CHECK(ss::slot_store(ro, kNtsc, 3, f));
    const std::vector<uint8_t> ro_before = read_host(ss::slot_path(ro, 3));
    fs::permissions(ro, fs::perms::owner_read | fs::perms::owner_exec, fs::perm_options::replace, ec);
    bool writable = false;
    {
        std::ofstream probe(ro / "probe");
        writable = static_cast<bool>(probe);
    }
    if (writable) {
        fs::remove(ro / "probe", ec);
        std::printf("  (the folder stays writable here: the permission case skipped)\n");
    } else {
        CHECK(!ss::slot_store(ro, kNtsc, 3, g));
        CHECK(read_host(ss::slot_path(ro, 3)) == ro_before);
        CHECK(names(ro) == std::vector<std::string>({"save3.r1s", "save3.used"}));
        fs::permissions(ro, fs::perms::owner_all, fs::perm_options::replace, ec);
        CHECK(ss::slot_store(ro, kNtsc, 3, g) && read_host(ss::slot_path(ro, 3)) != ro_before);
    }
    fs::permissions(ro, fs::perms::owner_all, fs::perm_options::replace, ec);

    // a marker that cannot be written fails the store, before the file is touched. A slot that holds a save but has no marker (the
    // marker taken away here): the marker's .tmp is a folder, so the marker cannot be made: not stored, the file as it was, loadable
    // as before, nothing made but what stood there; the obstacle taken away: the next store works and makes the marker
    const fs::path mk = tmp / "marker";
    CHECK(ss::slot_store(mk, kNtsc, 4, f));
    const std::vector<uint8_t> mk_before = read_host(ss::slot_path(mk, 4));
    fs::remove(ss::slot_marker_path(mk, 4), ec);
    ss::Slots mk_shown{}, mk_after{};
    const ss::LoadReport mk_rep = ss::card_slots(mk, kNtsc, tmp / "nocard", card, mk_shown);
    CHECK(mk_rep.from_r1s == 1 && mk_shown[4].bin && mk_shown[4].bin_bytes == f.bin_bytes);
    fs::path mtmp = ss::slot_marker_path(mk, 4);
    mtmp += ".tmp";
    fs::create_directories(mtmp / "inside");
    CHECK(!ss::slot_store(mk, kNtsc, 4, g));
    CHECK(read_host(ss::slot_path(mk, 4)) == mk_before && fs::is_directory(mtmp) && !ss::slot_marked(mk, 4));
    CHECK(names(mk) == std::vector<std::string>({"save4.r1s", "save4.used.tmp"}));
    const ss::LoadReport mk_rep2 = ss::card_slots(mk, kNtsc, tmp / "nocard", card, mk_after);
    CHECK(mk_rep2.from_r1s == 1 && mk_after[4].bin && mk_after[4].bin_bytes == mk_shown[4].bin_bytes);
    // the marker made, then the file failing (its .tmp's name is a folder): the marker made by that store is taken away again, so the
    // slot does not look used when it was not
    fs::remove_all(mtmp, ec);
    fs::path ftmp = ss::slot_path(mk, 4);
    ftmp += ".tmp";
    fs::create_directories(ftmp / "inside");
    CHECK(!ss::slot_store(mk, kNtsc, 4, g));
    CHECK(read_host(ss::slot_path(mk, 4)) == mk_before && !ss::slot_marked(mk, 4));
    CHECK(names(mk) == std::vector<std::string>({"save4.r1s", "save4.r1s.tmp"}));
    fs::remove_all(ftmp, ec);
    CHECK(ss::slot_store(mk, kNtsc, 4, g) && ss::slot_marked(mk, 4) && read_host(ss::slot_path(mk, 4)) != mk_before);
    CHECK(names(mk) == std::vector<std::string>({"save4.r1s", "save4.r1s.bak", "save4.used"}));
    // a marker already there needs no write: with its .tmp's name a folder the store still works
    fs::create_directories(mtmp / "inside");
    CHECK(ss::slot_store(mk, kNtsc, 4, f));
    CHECK(names(mk) == std::vector<std::string>({"save4.r1s", "save4.r1s.bak", "save4.used", "save4.used.tmp"}));
    // a slot with no save and a marker whose own name is a folder: not stored, nothing made, the folder left; once it is gone the
    // next store works and leaves the file and the marker only
    const fs::path mk2 = tmp / "marker2";
    const fs::path m3 = ss::slot_marker_path(mk2, 3);
    fs::create_directories(m3 / "inside");
    CHECK(!ss::slot_store(mk2, kNtsc, 3, f));
    CHECK(fs::is_directory(m3) && !fs::exists(ss::slot_path(mk2, 3)));
    CHECK(names(mk2) == std::vector<std::string>({"save3.used"}));
    ss::Slots mk2_shown{};
    const ss::LoadReport mk2_rep = ss::card_slots(mk2, kNtsc, tmp / "nocard", card, mk2_shown);
    CHECK(mk2_rep.from_r1s == 0 && mk2_rep.imported == 0 && !mk2_shown[3].bin);
    fs::remove_all(m3, ec);
    CHECK(ss::slot_store(mk2, kNtsc, 3, f));
    CHECK(names(mk2) == std::vector<std::string>({"save3.r1s", "save3.used"}));
    // the same with the marker's .tmp a folder on a slot with no save and no marker
    const fs::path mk3 = tmp / "marker3";
    fs::path m2tmp = ss::slot_marker_path(mk3, 2);
    m2tmp += ".tmp";
    fs::create_directories(m2tmp / "inside");
    CHECK(!ss::slot_store(mk3, kNtsc, 2, f));
    CHECK(names(mk3) == std::vector<std::string>({"save2.used.tmp"}) && !ss::slot_marked(mk3, 2));
    fs::remove_all(m2tmp, ec);
    CHECK(ss::slot_store(mk3, kNtsc, 2, f));
    CHECK(names(mk3) == std::vector<std::string>({"save2.r1s", "save2.used"}));

    // a slot's file cut short, with its .bak: the .bak's save is shown (a line said), the cut file left; with no .bak the slot is empty
    // (the .tmp, .bak and file cases are in marker_part)
    fs::remove_all(tmp, ec);
}

// A game directory that has some of the slot files only (a card copy with a slot's files taken away): the slots there are shown, the
// one missing is empty, nothing refused or written
void missing_part(const fs::path& tmp) {
    std::printf("a game directory with a slot's files missing\n");
    std::error_code ec;
    fs::remove_all(tmp, ec);
    ss::Slots c{}, out{};
    c[0] = files_of(synthetic(51, true));
    c[1] = files_of(synthetic(52, false));
    c[2] = files_of(synthetic(53, true));
    c[3] = files_of(synthetic(54, false));  // (slot 4's files missing)
    const ss::LoadReport rep = ss::card_slots(tmp / "saves", kNtsc, tmp / "card", c, out);
    CHECK(rep.imported == 4 && rep.refused == 0 && rep.unreadable == 0);
    CHECK(out[0].bin && out[1].bin && out[2].bin && out[3].bin && !out[4].bin && !out[4].pc);
    CHECK(ss::slot_summary(out[4]).level == -1 && !ss::slot_marked(tmp / "saves", 4));
    // (slot 1's file missing but its .pc there: no save in the slot, the .pc not shown)
    ss::Slots d{}, out2{};
    d[1].pc = true;
    d[1].pc_bytes = ss::ItemList{}.pc_bytes();
    ss::card_slots(tmp / "saves2", kNtsc, tmp / "card", d, out2);
    CHECK(!out2[1].bin && !out2[1].pc);
    fs::remove_all(tmp, ec);
}

// No owner added: a save has no items and a load reads none (the order of this part before any owner is added)
void no_owner_part() {
    std::printf("no owner of the port's items added\n");
    CHECK(ss::item_owner_count() == 0);
    CHECK(ss::items_make().entries.empty());
    ss::ItemList l;
    l.put(ss::ItemChunk::Settings, 1, std::vector<uint8_t>{1});
    const std::vector<uint8_t> pc = l.pc_bytes();
    CHECK(ss::items_apply(&pc) == ss::Applied::Ok);
    CHECK(ss::items_apply(nullptr) == ss::Applied::None);
}

// the split screen's players' options (PlayersItem): read, written back, what is not known kept
void players_item_part() {
    ss::PlayersItem a;
    CHECK(a.bytes().empty());  // (nobody with options of his own: no item)
    a.set(2, 0x01, 1);
    a.set(2, 0x50, 1);
    a.set(3, 0x01, 0);
    a.set(2, 0x01, 0);  // (set again: the same row)
    const std::vector<uint8_t> want = {1, 2, 2, 2, 0x01, 0, 0, 0x50, 0, 1, 3, 1, 0x01, 0, 0};
    CHECK(a.bytes() == want);
    ss::PlayersItem b;
    b.read(want);
    CHECK(b.players.size() == 2 && b.bytes() == want && b.find(2) != nullptr && b.find(4) == nullptr);
    // a row and a player not known: kept through a change of another row
    const std::vector<uint8_t> odd = {1, 2, 2, 2, 0xee, 0x7f, 9, 0x01, 0, 1, 9, 1, 0x01, 0, 1};
    b.read(odd);
    b.set(2, 0x01, 0);
    std::vector<uint8_t> odd2 = odd;
    odd2[9] = 0;
    CHECK(b.bytes() == odd2);
    // a later version: unread and written back whole, until a value is set
    const std::vector<uint8_t> later = {2, 7, 1, 2, 3, 4};
    b.read(later);
    CHECK(b.players.empty() && b.bytes() == later);
    b.set(2, 0x01, 1);
    CHECK((b.bytes() == std::vector<uint8_t>{1, 1, 2, 1, 0x01, 0, 1}));
    // cut short at every length: never past the end, the players before the cut kept
    for (size_t n = 0; n < want.size(); ++n) {
        b.read(std::span<const uint8_t>(want.data(), n));
        CHECK(b.players.size() == (n >= 10 ? 1u : 0u));
    }
    // the id is the settings' chunk's, so an owner of before leaves it alone
    CHECK(ss::item_chunk(0x40) == ss::ItemChunk::Settings);
}

}  // namespace

int main(int argc, char** argv) {
    fs::path tmp = fs::temp_directory_path() / "rac1_save_system_test";
    fs::path card;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--tmp") == 0 && i + 1 < argc) tmp = argv[++i];
        else if (std::strcmp(argv[i], "--card") == 0 && i + 1 < argc) card = argv[++i];
        else {
            std::printf("usage: save_system_test [--tmp <folder>] [--card <a copy of the card folder's game directory>]\n");
            return 2;
        }
    }
    no_owner_part();
    players_item_part();
    synthetic_part(tmp / "synthetic");
    marker_part(tmp / "marker");
    items_part(tmp / "items");
    carry_part(tmp / "carry");
    failure_part(tmp / "failure");
    missing_part(tmp / "missing");
    if (!card.empty()) card_part(card, tmp);
    else std::printf("the card folder: none given, skipped\n");
    std::printf("save_system_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
