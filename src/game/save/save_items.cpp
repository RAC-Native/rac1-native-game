// See save_items.h (the save's items).
#include <game/net/players.h>
#include <game/save/save_items.h>

#include <formats/level_cache.h>
#include <formats/overlay_tables.h>
#include <game/hero/inventory_state.h>
#include <game/level/level_cache_load.h>
#include <game/ovl/cached_tables.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <host/level_slots.h>
#include <runtime/kernel/disc.h>

#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

namespace rac1::save_items {

namespace {

namespace lc = level_cache;
namespace ot = overlay_tables;

constexpr uint32_t kRow = 0x10;  // a row: the data's address, its size, its id, the read flag (game state: not used here)

// RAC1_LEVEL_CACHE (level_cache_load.cpp's switch, the same reading)
bool level_cache_on() {
    static const bool on = [] {
        const char* e = std::getenv("RAC1_LEVEL_CACHE");
        return e == nullptr || std::strcmp(e, "0") != 0;
    }();
    return on;
}

bool same_stamp(const lc::Stamp& a, const lc::Stamp& b) {
    return a.serial == b.serial && a.region == b.region && a.fingerprint == b.fingerprint;
}

// The cache file's table `id` for the overlay in the game's memory, placed where the translation places it: null when
// there is none (the switches off, no level's overlay, a level mod's build, no file, not there)
const ot::Table* cached(uint32_t id) {
    if (!tables::mode() || !level_cache_on()) return nullptr;
    const int level = ovl_reloc_level();
    if (level < 0 || level > 18 || disc_level_redirected(level) >= 0) return nullptr;
    // (a file read once per level and disc: kept while its stamp holds)
    struct Memo {
        lc::Stamp stamp;
        std::vector<ot::Table> tables;
    };
    static std::map<int, Memo> memo;
    lc::Stamp stamp;
    std::string why;
    if (!level_cache_stamp(level, stamp, why)) return nullptr;
    auto it = memo.find(level);
    if (it == memo.end() || !same_stamp(it->second.stamp, stamp)) {
        std::vector<ot::Table> t;
        if (!level_cache_read(lc::file_path(level_cache_dir(), level).string(), {}, level, stamp, t, why)) return nullptr;
        it = memo.insert_or_assign(level, Memo{stamp, std::move(t)}).first;
    }
    for (const ot::Table& t : it->second.tables)
        if (t.id == id) return ovl_xlate_data(t.veldin) == t.level_addr && t.stride == kRow ? &t : nullptr;
    return nullptr;
}

// The list's address in the game's memory (the save code's: the translated address of Veldin's)
uint32_t list_addr(List list) { return list == List::Game ? OV(0x001845c0) : OV(0x001848c0); }

bool level_ok(List list, int level) { return list == List::Game ? level == 0 : level >= 0 && level < kLevels; }

}  // namespace

// orig: (host) see save_items.h
std::vector<Item> items(List list, Source* from) {
    std::vector<Item> out;
    const uint32_t base = list_addr(list);
    if (const ot::Table* t = cached(list == List::Game ? lc::fourcc("SAVG") : lc::fourcc("SAVL"))) {
        for (size_t at = 0; at + kRow <= t->bytes.size(); at += kRow) {
            const uint8_t* r = &t->bytes[at];
            const uint32_t addr = lc::rd_le32(r);
            if (addr == 0) break;
            out.push_back(Item{list, lc::rd_le32(r + 8), lc::rd_le32(r + 4), addr, base + static_cast<uint32_t>(at)});
        }
        if (from != nullptr) *from = Source::Cache;
        return out;
    }
    for (uint32_t e = base; lw(e) != 0; e += kRow) out.push_back(Item{list, lwu(e + 8), lwu(e + 4), lwu(e), e});
    if (from != nullptr) *from = Source::Memory;
    return out;
}

// orig: (host) see save_items.h
bool find(List list, uint32_t id, Item& out) {
    for (const Item& it : items(list))
        if (it.id == id) {
            out = it;
            return true;
        }
    return false;
}

namespace {

// The bytes of `it` at `level` as save_block_write copies them
void read_item(const Item& it, int level, std::vector<uint8_t>& out) {
    out.resize(it.size);
    if (it.list == List::Level) {
        // the level mods' code writes the base level's own records itself while a level mod's are in the game's memory:
        // asked here into a scratch area of the game's stack (cleared again when freed)
        const uint32_t scratch = ee_stack_alloc(it.size);
        const bool kept = level_slots_save_record(list_addr(List::Level), level, it.entry, scratch);
        if (kept)
            for (uint32_t i = 0; i < it.size; ++i) out[i] = lbu(scratch + i);
        ee_stack_free(it.size);
        if (kept) return;
    }
    const uint32_t src = it.addr + static_cast<uint32_t>(level) * it.size;
    const InventoryEeRead inv(src, it.size);  // (an item of the inventory: its EE image made current first, inventory_state.h)
    for (uint32_t i = 0; i < it.size; ++i) out[i] = lbu(src + i);
    mp::players_ammo_save_clamp(src, it.size, out.data());  // (enhancement: Shared mode's raised ammo maximum never saved)
}

}  // namespace

// orig: (host) see save_items.h
bool read(List list, uint32_t id, int level, std::vector<uint8_t>& out) {
    Item it;
    if (!level_ok(list, level) || !find(list, id, it)) return false;
    read_item(it, level, out);
    return true;
}

// orig: (host) see save_items.h
bool write(List list, uint32_t id, int level, std::span<const uint8_t> bytes) {
    Item it;
    if (!level_ok(list, level) || !find(list, id, it)) return false;
    const uint32_t dst = it.addr + static_cast<uint32_t>(level) * it.size;
    const size_t n = std::min<size_t>(it.size, bytes.size());
    const InventoryEeWrite inv(dst, static_cast<uint32_t>(n));  // (an item of the inventory: taken into its host copy, inventory_state.h)
    for (size_t i = 0; i < n; ++i) sb(dst + static_cast<uint32_t>(i), bytes[i]);
    return true;
}

// orig: (host) see save_items.h
std::vector<save_r1s::Record> block(List list, int level) {
    std::vector<save_r1s::Record> out;
    if (!level_ok(list, level)) return out;
    for (const Item& it : items(list)) {
        save_r1s::Record r;
        r.id = it.id;
        read_item(it, level, r.bytes);
        out.push_back(std::move(r));
    }
    return out;
}

}  // namespace rac1::save_items
