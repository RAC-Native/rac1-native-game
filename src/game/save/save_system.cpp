// The saves: where they live and in which form (save_system.h).
#include <game/save/save_system.h>

#include <formats/save_r1s.h>
#include <platform/platform.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <utility>

namespace rac1::save_system {

namespace {
namespace fs = std::filesystem;
namespace r1s = save_r1s;

// orig: (host) a file's last write as the card shows it
std::time_t file_time(const fs::path& p) {
    std::error_code ec;
    const auto t = fs::last_write_time(p, ec);
    if (ec) return std::time(nullptr);
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    return std::chrono::system_clock::to_time_t(sys);
}

// orig: (host) a path for the log
std::string text(const fs::path& p) { return p.generic_string(); }

// orig: (host) the record ids as the game writes them: each once in the game block, and every level block with the ids and
// sizes of the first
bool ids_ok(const r1s::Save& s, std::string& why) {
    std::set<uint32_t> seen;
    for (const r1s::Record& r : s.career)
        if (!seen.insert(r.id).second) {
            why = "the game block holds the record id " + std::to_string(r.id) + " twice";
            return false;
        }
    const std::vector<r1s::Record>& first = s.planets[0];
    std::set<uint32_t> level_ids;
    for (const r1s::Record& r : first)
        if (!level_ids.insert(r.id).second) {
            why = "the level block 0 holds the record id " + std::to_string(r.id) + " twice";
            return false;
        }
    for (int lv = 1; lv < r1s::kLevels; ++lv) {
        const std::vector<r1s::Record>& b = s.planets[static_cast<size_t>(lv)];
        bool same = b.size() == first.size();
        for (size_t i = 0; same && i < b.size(); ++i) same = b[i].id == first[i].id && b[i].bytes.size() == first[i].bytes.size();
        if (!same) {
            why = "the level block " + std::to_string(lv) + " holds other records than the level block 0";
            return false;
        }
    }
    return true;
}

// orig: (host) a slot's files as the card shows them, from a save
bool fill(SlotFiles& f, const r1s::Save& s, std::time_t t, std::string& why) {
    f = SlotFiles{};
    r1s::Result r = r1s::encode_bin(s, f.bin_bytes);
    if (r && r1s::has_items(s)) {
        r = r1s::encode_pc(s, f.pc_bytes);
        f.pc = static_cast<bool>(r);
    }
    if (!r) {
        why = r.why;
        f = SlotFiles{};
        return false;
    }
    f.bin = true;
    f.time = t;
    return true;
}

// orig: (host) a save read from `p` into the slot's files; false (and why) when it cannot be read
bool load_file(const fs::path& p, SlotFiles& f, std::string& why) {
    r1s::Save s;
    const r1s::Result r = r1s::read_file(p, s);
    if (!r) {
        why = r.why;
        return false;
    }
    return fill(f, s, file_time(p), why);
}

// orig: (host) the disc fields of a save made for `game_dir`
void stamp(r1s::Save& s, const std::string& game_dir) {
    std::string serial;
    uint8_t region = 0;
    if (game_dir_disc(game_dir, serial, region)) {
        s.serial = serial;
        s.region = static_cast<r1s::Region>(region);
    }
}

// orig: (host) the card folder's save of a slot imported into `p`; false (and why) when refused
bool import_slot(const fs::path& p, const std::string& game_dir, int slot, const SlotFiles& c, size_t& items, std::string& why) {
    const std::string base = game_dir + "/save" + std::to_string(slot);
    r1s::Save s;
    r1s::Result r = r1s::decode_bin(c.bin_bytes, s, base + ".bin");
    if (!r) {
        why = r.why;
        return false;
    }
    if (!ids_ok(s, why)) {
        why = base + ".bin: " + why;
        return false;
    }
    if (c.pc) {
        r = r1s::decode_pc(c.pc_bytes, s, base + ".pc");
        if (!r) {
            why = r.why;
            return false;
        }
    }
    stamp(s, game_dir);
    r1s::summary_update(s);
    s.summary.flags |= r1s::Summary::kImported;
    r = r1s::write_file(p, s);
    if (!r) {
        why = r.why;
        return false;
    }
    items = r1s::all_items(s).size();
    return true;
}
}  // namespace

// orig: (host) see save_system.h
Format format() {
    static const Format f = [] {
        const char* e = std::getenv("RAC1_SAVE_FORMAT");
        if (e == nullptr || *e == 0 || std::strcmp(e, "card") == 0) return Format::Card;
        if (std::strcmp(e, "r1s") == 0) return Format::R1s;
        std::fprintf(stderr, "[saves] RAC1_SAVE_FORMAT=%s is not a form of the saves (card, r1s): the card kept\n", e);
        return Format::Card;
    }();
    return f;
}

// orig: (host) see save_system.h
fs::path saves_dir() {
    if (const char* d = std::getenv("RAC1_SAVES_DIR"); d != nullptr && *d != 0) return fs::path(d);
    const fs::path data = platform::data_dir();
    return data.empty() ? fs::path("saves") : data / "saves";
}

// orig: (host) see save_system.h
fs::path slot_path(const fs::path& saves, int slot) { return saves / ("save" + std::to_string(slot) + ".r1s"); }

// orig: (host) see save_system.h
bool game_dir_disc(const std::string& game_dir, std::string& serial, uint8_t& region) {
    if (game_dir.size() < 12 || game_dir[0] != 'B' || game_dir[6] != '-') return false;
    switch (game_dir[1]) {
        case 'A': region = static_cast<uint8_t>(r1s::Region::NtscU); break;
        case 'E': region = static_cast<uint8_t>(r1s::Region::Pal); break;
        case 'I': region = static_cast<uint8_t>(r1s::Region::NtscJ); break;
        default: return false;
    }
    serial = game_dir.substr(2, 10);
    return true;
}

// orig: (host) see save_system.h
bool card_file_slot(const std::string& game_dir, const std::string& path, int& slot, bool& items) {
    const std::string head = game_dir + "/save";
    if (game_dir.empty() || (path.size() != head.size() + 5 && path.size() != head.size() + 4)) return false;
    if (path.compare(0, head.size(), head) != 0) return false;
    const char d = path[head.size()];
    if (d < '0' || d >= '0' + kSlots) return false;
    const std::string ext = path.substr(head.size() + 1);
    if (ext != ".bin" && ext != ".pc") return false;
    slot = d - '0';
    items = ext == ".pc";
    return true;
}

// orig: (host) see save_system.h
LoadReport card_slots(const fs::path& saves, const std::string& game_dir, const fs::path& card_dir, const Slots& card, Slots& out) {
    LoadReport rep;
    for (int slot = 0; slot < kSlots; ++slot) {
        SlotFiles& o = out[static_cast<size_t>(slot)];
        o = SlotFiles{};
        const fs::path p = slot_path(saves, slot);
        std::string why;
        std::error_code ec;
        fs::path bak = p, tmp = p;
        bak += ".bak";
        tmp += ".tmp";
        if (fs::exists(p, ec)) {
            if (load_file(p, o, why)) {
                ++rep.from_r1s;
                continue;
            }
            std::string w;
            if (fs::exists(bak, ec) && load_file(bak, o, w)) {
                ++rep.from_backup;
                std::printf("[saves] save %d: %s unreadable (%s), %s taken\n", slot, text(p.filename()).c_str(), why.c_str(), text(bak).c_str());
                continue;
            }
            ++rep.unreadable;
            std::printf("[saves] save %d unreadable, the slot shows no save: %s\n", slot, why.c_str());
            continue;
        }
        // (a write stopped between its two renames: the save before as .bak, the new one as .tmp)
        bool taken = false;
        for (const fs::path& b : {bak, tmp}) {
            if (!fs::exists(b, ec)) continue;
            std::string w;
            if (load_file(b, o, w)) {
                std::printf("[saves] save %d: %s missing, %s taken\n", slot, text(p.filename()).c_str(), text(b).c_str());
                ++rep.from_backup;
                taken = true;
                break;
            }
            std::printf("[saves] save %d: %s missing, %s unreadable: %s\n", slot, text(p.filename()).c_str(), text(b).c_str(), w.c_str());
        }
        if (taken) continue;
        const SlotFiles& c = card[static_cast<size_t>(slot)];
        if (!c.bin) continue;
        const fs::path from = card_dir / game_dir / ("save" + std::to_string(slot) + ".bin");
        if (slot_marked(saves, slot)) continue;  // (the slot held a save of this folder: one deleted stays deleted)
        size_t items = 0;
        if (import_slot(p, game_dir, slot, c, items, why)) {
            ++rep.imported;
            slot_mark(saves, slot, "imported from " + text(from));
            std::printf("[saves] save %d imported from %s%s (%zu items) into %s\n", slot, text(from).c_str(), c.pc ? " and its .pc" : "", items, text(p).c_str());
        } else {
            ++rep.refused;
            std::printf("[saves] save %d not imported from %s: %s\n", slot, text(from).c_str(), why.c_str());
        }
        o = c;  // (the card folder's bytes: what the game reads in the card form)
    }
    return rep;
}

// orig: (host) see save_system.h
bool slot_store(const fs::path& saves, const std::string& game_dir, int slot, const SlotFiles& files) {
    const fs::path p = slot_path(saves, slot);
    std::error_code ec;
    if (!files.bin) {
        fs::path bak = p, tmp = p;
        bak += ".bak";
        tmp += ".tmp";
        for (const fs::path& f : {p, bak, tmp}) fs::remove(f, ec);
        std::printf("[saves] save %d deleted (%s)\n", slot, text(p).c_str());
        return true;
    }
    const std::string base = game_dir + "/save" + std::to_string(slot);
    r1s::Save s;
    r1s::Result r = r1s::decode_bin(files.bin_bytes, s, base + ".bin");
    if (!r) {
        std::printf("[saves] save %d not stored (%s kept as it was): %s\n", slot, text(p).c_str(), r.why.c_str());
        return false;
    }
    if (files.pc) {
        r = r1s::decode_pc(files.pc_bytes, s, base + ".pc");
        if (!r) {
            std::printf("[saves] save %d stored without the port's items: %s\n", slot, r.why.c_str());
            s.settings.clear();
            s.level_mods.clear();
            s.plugins.clear();
            s.sessions.clear();
            s.quick_rings.clear();
        }
    }
    stamp(s, game_dir);
    r1s::Save before;
    if (r1s::read_file(p, before)) s.extra = std::move(before.extra);  // (the chunks this build does not know)
    r1s::summary_update(s);
    // The order of a store: the marker first (an existing one needs no write, only a look), then the file (its .tmp, the file before
    // kept as .bak, the .tmp renamed into place). A marker that cannot be written fails the store before the file is touched, so the
    // slot keeps the save it had. A marker this store made is taken away again when the file then fails to be written: the slot
    // does not look used when it was not before.
    const fs::path marker = slot_marker_path(saves, slot);
    const bool had_marker = fs::is_regular_file(marker, ec);
    if (!had_marker && !slot_mark(saves, slot, "saved")) {
        std::printf("[saves] save %d not stored (%s kept as it was): its marker %s cannot be written\n", slot, text(p).c_str(),
                    text(marker).c_str());
        return false;
    }
    r = r1s::write_file(p, s);
    if (!r) {
        if (!had_marker) fs::remove(marker, ec);
        std::printf("[saves] save %d not stored: %s\n", slot, r.why.c_str());
        return false;
    }
    std::printf("[saves] save %d stored in %s\n", slot, text(p).c_str());
    return true;
}

// orig: (host) see save_system.h
fs::path slot_marker_path(const fs::path& saves, int slot) { return saves / ("save" + std::to_string(slot) + ".used"); }

// orig: (host) see save_system.h
bool slot_marked(const fs::path& saves, int slot) {
    std::error_code ec;
    return fs::exists(slot_marker_path(saves, slot), ec);
}

// orig: (host) see save_system.h
bool slot_mark(const fs::path& saves, int slot, const std::string& why) {
    const fs::path m = slot_marker_path(saves, slot);
    std::error_code ec;
    if (fs::is_regular_file(m, ec)) return true;
    fs::create_directories(saves, ec);
    fs::path tmp = m;
    tmp += ".tmp";
    {
        std::FILE* f = platform::open_file(tmp, "wb");
        if (f == nullptr) return false;
        const std::string line = "save " + std::to_string(slot) + " held a save of this folder (" + why +
                                 "): an older version's save is never imported into it again\n";
        const bool ok = std::fwrite(line.data(), 1, line.size(), f) == line.size();
        if (std::fclose(f) != 0 || !ok) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    fs::rename(tmp, m, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

// orig: (host) see save_system.h
SlotSummary slot_summary(const SlotFiles& files) {
    SlotSummary s;
    if (!files.bin) return s;
    r1s::Save save;
    if (r1s::decode_bin(files.bin_bytes, save, "save")) {
        r1s::summary_update(save);
        s.level = save.summary.level;
        s.bolts = save.summary.bolts;
        s.challenge = save.summary.challenge;
        s.play_time = save.summary.play_time;
        s.clock = save.summary.clock;
        return s;
    }
    // (as 0x24d118 reads the game block at +8: the first five records' data at +0x10, +0x1c, +0x28, +0x34, +0x40)
    const std::vector<uint8_t>& b = files.bin_bytes;
    auto u32 = [&b](size_t at) -> uint32_t {
        return at + 4 <= b.size() ? static_cast<uint32_t>(b[at] | (b[at + 1] << 8) | (b[at + 2] << 16) | (static_cast<uint32_t>(b[at + 3]) << 24)) : 0u;
    };
    constexpr size_t g = 8;
    s.level = static_cast<int32_t>(u32(g + 0x10));
    s.bolts = u32(g + 0x1c);
    s.challenge = u32(g + 0x28);
    s.play_time = u32(g + 0x34);
    for (size_t i = 0; i < 8; ++i) s.clock[i] = g + 0x40 + i < b.size() ? b[g + 0x40 + i] : 0;
    const uint32_t len = u32(g), sum = u32(g + 4);
    const bool whole = g + 8 + static_cast<size_t>(len) <= b.size();
    s.bad = sum == 0 || !whole || r1s::block_checksum(std::span<const uint8_t>(b.data() + g + 8, whole ? len : 0)) != sum;
    return s;
}

// ---- The port's items, by owner ----

// orig: (host) see save_system.h
ItemChunk item_chunk(uint16_t id) {
    switch (id) {
        case save_r1s::kItemLevelMod: return ItemChunk::LevelMods;
        case save_r1s::kItemSession: return ItemChunk::Sessions;
        case save_r1s::kItemPlugin: return ItemChunk::Plugins;
        case save_r1s::kItemQuickRings: return ItemChunk::QuickRings;
        default: return ItemChunk::Settings;
    }
}

// orig: (host) see save_system.h
const char* item_chunk_name(ItemChunk chunk) {
    switch (chunk) {
        case ItemChunk::Settings: return "SETT";
        case ItemChunk::LevelMods: return "LMOD";
        case ItemChunk::Sessions: return "SESS";
        case ItemChunk::Plugins: return "PLUG";
        case ItemChunk::QuickRings: return "QRNG";
    }
    return "?";
}

// orig: (host) see save_system.h
bool ItemList::put(ItemChunk c, uint16_t id, std::span<const uint8_t> bytes) {
    if (item_chunk(id) != c || bytes.size() > 0xffff) return false;
    Entry e;
    e.chunk = c;
    e.item.id = id;
    e.item.bytes.assign(bytes.begin(), bytes.end());
    entries.push_back(std::move(e));
    return true;
}

// orig: (host) see save_system.h
std::vector<r1s::Item> ItemList::chunk(ItemChunk c) const {
    std::vector<r1s::Item> out;
    for (const Entry& e : entries)
        if (e.chunk == c) out.push_back(e.item);
    return out;
}

// orig: (host) see save_system.h
uint32_t ItemList::append_items(std::vector<uint8_t>& d) const {
    for (const Entry& e : entries) {
        const size_t n = e.item.bytes.size();
        d.push_back(static_cast<uint8_t>(e.item.id));
        d.push_back(static_cast<uint8_t>(e.item.id >> 8));
        d.push_back(static_cast<uint8_t>(n));
        d.push_back(static_cast<uint8_t>(n >> 8));
        d.insert(d.end(), e.item.bytes.begin(), e.item.bytes.end());
    }
    return static_cast<uint32_t>(entries.size());
}

// orig: (host) see save_system.h
std::vector<uint8_t> ItemList::pc_bytes() const {
    std::vector<uint8_t> d = {'R', '1', 'P', 'C'};
    const size_t n = entries.size();
    d.push_back(1);  // (the file's version: 1)
    d.push_back(0);
    d.push_back(static_cast<uint8_t>(n));
    d.push_back(static_cast<uint8_t>(n >> 8));
    append_items(d);
    return d;
}

// orig: (host) see save_system.h
bool ItemList::from_pc(std::span<const uint8_t> b, ItemList& out) {
    out.entries.clear();
    if (b.size() < 8 || b[0] != 'R' || b[1] != '1' || b[2] != 'P' || b[3] != 'C') return false;
    const uint32_t count = static_cast<uint32_t>(b[6] | (b[7] << 8));
    size_t at = 8;
    for (uint32_t i = 0; i < count && at + 4 <= b.size(); ++i) {
        const uint16_t id = static_cast<uint16_t>(b[at] | (b[at + 1] << 8));
        const size_t size = static_cast<size_t>(b[at + 2] | (b[at + 3] << 8));
        at += 4;
        if (at + size > b.size()) break;
        Entry e;
        e.chunk = item_chunk(id);
        e.item.id = id;
        e.item.bytes.assign(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + size));
        out.entries.push_back(std::move(e));
        at += size;
    }
    return true;
}

namespace {
// orig: (host) the owners, kept in order (the list is made on first use: owners add themselves while the program starts)
std::vector<ItemOwner>& owners() {
    static std::vector<ItemOwner> list;
    return list;
}
}  // namespace

// orig: (host) see save_system.h
const PlayersItem::Player* PlayersItem::find(int number) const {
    for (const Player& p : players)
        if (p.number == number) return &p;
    return nullptr;
}

// orig: (host) see save_system.h
void PlayersItem::set(int number, uint16_t id, uint8_t value) {
    later.clear();
    Player* p = const_cast<Player*>(find(number));
    if (p == nullptr) p = &players.emplace_back(Player{static_cast<uint8_t>(number), {}});
    for (auto& row : p->rows)
        if (row.first == id) {
            row.second = value;
            return;
        }
    p->rows.emplace_back(id, value);
}

// orig: (host) see save_system.h
std::vector<uint8_t> PlayersItem::bytes() const {
    if (players.empty()) return later;
    std::vector<uint8_t> d = {VERSION, static_cast<uint8_t>(players.size())};
    for (const Player& p : players) {
        d.push_back(p.number);
        d.push_back(static_cast<uint8_t>(p.rows.size()));
        for (const auto& [id, v] : p.rows) {
            d.push_back(static_cast<uint8_t>(id));
            d.push_back(static_cast<uint8_t>(id >> 8));
            d.push_back(v);
        }
    }
    return d;
}

// orig: (host) see save_system.h
void PlayersItem::read(std::span<const uint8_t> d) {
    players.clear();
    later.clear();
    if (d.size() < 2) return;
    if (d[0] != VERSION) {
        later.assign(d.begin(), d.end());
        return;
    }
    size_t at = 2;
    for (uint32_t k = 0; k < d[1] && at + 2 <= d.size(); ++k) {
        Player p;
        p.number = d[at];
        const size_t rows = d[at + 1];
        at += 2;
        if (at + rows * 3 > d.size()) break;
        for (size_t i = 0; i < rows; ++i, at += 3)
            p.rows.emplace_back(static_cast<uint16_t>(d[at] | (d[at + 1] << 8)), d[at + 2]);
        if (find(p.number) == nullptr) players.push_back(std::move(p));
    }
}

// orig: (host) see save_system.h
void item_owner_add(const ItemOwner& owner) {
    std::vector<ItemOwner>& l = owners();
    auto at = l.begin();
    while (at != l.end() && at->order <= owner.order) ++at;
    l.insert(at, owner);
}

// orig: (host) see save_system.h
int item_owner_count() { return static_cast<int>(owners().size()); }

// orig: (host) see save_system.h
ItemList items_make() {
    ItemList out;
    if (owners().empty()) std::printf("[saves] no owner of the port's items is registered: the save has none\n");
    for (const ItemOwner& o : owners())
        if (o.write != nullptr) o.write(out);
    return out;
}

// orig: (host) see save_system.h
Applied items_apply(const std::vector<uint8_t>* pc) {
    ItemList items;
    const bool valid = pc != nullptr && ItemList::from_pc(*pc, items);
    const std::vector<ItemOwner> list = owners();  // (a copy: an owner's call never changes the list read)
    if (list.empty()) std::printf("[saves] no owner of the port's items is registered: the save's items are not read\n");
    for (const ItemOwner& o : list)
        if (o.reset != nullptr) o.reset(valid);
    if (pc != nullptr && !valid) return Applied::Invalid;
    static const uint8_t none = 0;  // (the address of an item with no bytes)
    for (const ItemList::Entry& e : items.entries) {
        const uint8_t* p = e.item.bytes.empty() ? &none : e.item.bytes.data();
        const uint32_t size = static_cast<uint32_t>(e.item.bytes.size());
        for (const ItemOwner& o : list)
            if (o.read != nullptr && o.read(e.item.id, p, size)) break;
    }
    for (const ItemOwner& o : list)
        if (o.loaded != nullptr) o.loaded(valid);
    return valid ? Applied::Ok : Applied::None;
}

}  // namespace rac1::save_system
