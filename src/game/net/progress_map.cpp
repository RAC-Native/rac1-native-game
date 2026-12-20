// src/game/net/progress_map.cpp - free mode's progress on rac1: progress_map.h, docs/multiplayer-modes.md 12.
#include <game/net/progress_map.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>

#include <rac/world/facts.h>
#include <rac/world/world_net.h>

#include <game/boot/front_end.h>  // (boot_active)
#include <game/hero/inventory.h>
#include <game/save/save_items.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <runtime/kernel/ee_memory.h>

namespace rac1::mp {

namespace {

using rac::net::Merge;
using rac::net::Progress;
using rac::net::ProgressEvent;

enum Kind : uint16_t {
    kGoldBolts = 0, kVisited = 1, kItems = 2, kGoodies = 3, kSkill = 4, kCheats = 5,
    // (Shared mode, 20 December 2026, Daino: weapons, ammo and bolts are everyone's too, also between planets)
    kWeapons = 6,  // the inventory's owned[item] of the weapons (the ids not in kItemIds), OR
    kGold = 7,     // the gold weapons 0x13e520[item], OR
    kGain = 8,     // a member's counter of what came in: id = member << 6 | slot (0 the bolts, 1.. ammo[slot]), the max
    kSpend = 9,    //   and of what went out
    kFlags = 10,   // the story's and the levels' flags: the save's rows below, a byte each: id = level << 20 | row << 12 | offset, OR
    // the levels' rows kept as rac::world facts (docs/world.md, phase 2): a word each, id = level * the slice's words + word
    kWorld3004 = 11,  // a level's doors and items, kGrow (OR); its working copy 0x15fc88 while it is loaded
    kWorld3005 = 12,  // a level's mobys gone for good, a bit a placement uid, kBits (set and cleared); its working copy 0x1ba4d0
    kWorld3006 = 13,  // a level's group counts, kGrow
    kKinds = 14
};
constexpr uint16_t kWorldKind = kWorld3004;
constexpr uint16_t kWorldRows = 3;
constexpr uint32_t kBoltsAt = 0x0015ed98;
constexpr uint32_t kSlots = 0x25;         // the bolts and ammo[1 .. 0x24]
constexpr uint32_t kCountedMembers = 16;

constexpr uint32_t kGoldBoltsAt = 0x0014bec0;  // [20 levels][4]
constexpr uint32_t kVisitedAt = 0x0013dd40;    // [0x14]
constexpr uint32_t kGoodiesAt = 0x0013d388;
constexpr uint32_t kSkillAt = 0x0013d408;      // [30]
constexpr uint32_t kCheatsAt = 0x0015edc0;     // [12]

// the Gadgets and Items pages' item ids (the Unlocks tab's lists, dev_unlocks.cpp): not the weapons
constexpr uint8_t kItemIds[] = {0x0c, 0x16, 0x1a, 0x1b, 0x1f, 0x20, 0x02, 0x03, 0x04, 0x05, 0x06,
                                0x07, 0x1c, 0x1d, 0x1e, 0x21, 0x22, 0x23};
constexpr uint8_t kGoodieIds[] = {0, 1, 2};

struct Watched {
    uint16_t kind;
    uint32_t id;
};
// kFlags' rows (F0's, 12.1: those seen only set, never cleared): the game's 20, 1004, 1005 and each level's 3001, 4001,
// 4002 (3004, 3005 and 3006 are the world's facts, below). Their places come from the save's lists once a level is in play
// (flags_find)
struct FlagRow {
    bool level;
    uint32_t item;
    uint32_t addr = 0, size = 0;  // (0: not in this disc's lists)
};
// (0: a row now a world fact, 3004 / 3005 / 3006; its place kept, so the others' ids are those of the builds before)
FlagRow g_flag_rows[] = {{false, 20}, {false, 1004}, {false, 1005}, {true, 3001}, {true, 0}, {true, 0}, {true, 0}, {true, 4001}, {true, 4002}};
constexpr uint32_t kFlagRowMax = 0x200;  // (a row larger is not a set of flags)
uint32_t flag_addr(uint32_t id) {
    const uint32_t level = id >> 20, row = (id >> 12) & 0xff, off = id & 0xfff;
    if (row >= std::size(g_flag_rows)) return 0;
    const FlagRow& r = g_flag_rows[row];
    if (r.addr == 0 || off >= r.size) return 0;
    return r.addr + (r.level ? level * r.size : 0) + off;
}
std::vector<Watched>& watched_list() {
    static std::vector<Watched> w = [] {
        std::vector<Watched> v;
        for (uint32_t i = 0; i < 80; ++i) v.push_back({kGoldBolts, i});
        for (uint32_t i = 0; i < 0x14; ++i) v.push_back({kVisited, i});
        for (uint8_t i : kItemIds) v.push_back({kItems, i});
        for (uint8_t i : kGoodieIds) v.push_back({kGoodies, i});
        for (uint32_t i = 0; i < 30; ++i) v.push_back({kSkill, i});
        for (uint32_t i = 0; i < 12; ++i) v.push_back({kCheats, i});
        for (uint32_t i = 1; i < 0x25; ++i) {
            bool item = false;
            for (uint8_t x : kItemIds) item = item || x == i;
            if (!item) v.push_back({kWeapons, i});
            v.push_back({kGold, i});
        }
        return v;
    }();
    return w;
}
const std::vector<Watched>& watched() { return watched_list(); }

// ---- the world's facts (docs/world.md, phase 2): rows 3004, 3005 and 3006 of every level, a word each ----
using rac::world::Fact;
using rac::world::Facts;
using rac::world::Rule;
// EE memory as the facts read it
struct EeWords final : rac::world::Memory {
    static uint32_t at(uint32_t a) {
        return a;  // (the save rows only: see world_make)
    }
    uint32_t load(uint32_t a) const override { return lwu(at(a)); }
    void store(uint32_t a, uint32_t v) override { sw(at(a), v); }
};
EeWords g_mem;
struct World {
    std::unique_ptr<Facts> facts;
    bool based = false;  // the rows taken as they are (a new play, a state taken), and the level entered
    bool given = false;  // this machine's world given to the session (its host), or the session's taken (a guest)
    uint64_t live = 0, recorded = 0, applied = 0;
} g_world;
void world_live(const Fact& f);
void world_make() {
    if (g_world.facts) return;
    struct Want {
        uint32_t item;
        Rule rule;
        uint32_t live, live_size;
    };
    // (no working copy for the store: the game writes every row in its save place at once. 0x15fc88 is 3004's slice as
    // it was when the level loaded (level_setup_body copies it; class 830, the doors, the infobot compare it with the row
    // to tell "done during this visit"), 0x1ba4d0 the 3005 bits set during this visit (cleared at the level's setup, set
    // with the row by moby_drop_bolts, the checkpoints and the floor switches). A fact from elsewhere is written in the row
    // alone, so those readers take it as done during this visit; 3005's bits go to 0x1ba4d0 too, in world_live)
    const Want want[kWorldRows] = {{3004, Rule::kGrow, 0, 0}, {3005, Rule::kBits, 0, 0}, {3006, Rule::kGrow, 0, 0}};
    std::vector<rac::world::Row> rows;
    for (const Want& w : want) {
        save_items::Item it;
        if (!save_items::find(save_items::List::Level, w.item, it) || it.size == 0 || it.size % 4 != 0 || it.size > kFlagRowMax) {
            std::fprintf(stderr, "[free] world: row %u not in this disc's lists: no facts\n", w.item);
            return;
        }
        rac::world::Row r;
        r.name = std::to_string(w.item);
        r.base = it.addr;
        r.stride = it.size;
        r.words = it.size / 4;
        r.levels = static_cast<uint16_t>(save_items::kLevels);
        r.rule = w.rule;
        r.shared = true;
        r.live = w.live != 0 && it.size == w.live_size ? w.live : 0;
        rows.push_back(r);
    }
    g_world.facts = std::make_unique<Facts>(std::move(rows));
    if (!g_world.facts->valid()) {
        std::fprintf(stderr, "[free] world: %s\n", g_world.facts->error().c_str());
        g_world.facts.reset();
        return;
    }
    g_world.facts->on_fact_live = world_live;
    for (const auto& r : g_world.facts->rows())
        std::fprintf(stderr, "[free] world: row %s at %06x, %u words a level, %s, working copy %06x\n", r.name.c_str(), r.base, r.words,
                     r.rule == Rule::kBits ? "kBits" : "kGrow", r.live);
}
uint32_t world_save_address(uint16_t row, uint16_t level, uint32_t word) {
    const auto& r = g_world.facts->rows()[row];
    return r.base + level * r.stride + word * 4;
}

// a fact about the loaded level: the classes that read their row only when they spawn are made to show it (phase 0's list,
// rac1-scratch/flag-readers/phase.txt). Those whose spawn-time reading only retires them do so now: the Veldin finale's
// breakable 885 and Umbris's lava platform 1069 (both: the level's byte 0x14c050[index] 0xff, the index at +0xb0). The
// others read it again at the next visit (docs/multiplayer-modes.md 15.23)
constexpr int16_t kClassBreakable885 = 885, kClassLava1069 = 1069;
void world_live(const Fact& f) {
    ++g_world.live;
    std::fprintf(stderr, "[free] world: fact on the loaded level: row %s level %u word %u %08x -> %08x\n",
                 g_world.facts->rows()[f.row].name.c_str(), f.level, f.word, f.was, f.value);
    if (boot_active()) return;
    if (f.row == 1) {  // (3005: the visit's bits as the game's own writers keep them, set and cleared alike)
        const uint32_t a = OV(0x001ba4d0u) + f.word * 4;
        sw(a, (lwu(a) & ~f.changed()) | (f.value & f.changed()));
        return;
    }
    if (f.row != 0) return;
    const uint32_t first = lwu(OV(0x0015ffd8)), last = lwu(OV(0x0015ffe0));
    if (first == 0 || last < first) return;
    for (uint32_t m = first; m <= last; m += 0x100) {
        if (lbu(m + 0x20) >= 0xfd) continue;
        const int16_t cls = lh(m + 0xa6);
        if (cls != kClassBreakable885 && cls != kClassLava1069) continue;
        const uint32_t index = lbu(m + 0xb0);
        if (index == 0xff || index / 4 != f.word || ((f.changed() >> (8 * (index % 4))) & 0xff) == 0) continue;
        if (lbu(0x0014c050u + (static_cast<uint32_t>(f.level) << 4) + index) != 0xff) continue;
        moby_retire(m);
        std::fprintf(stderr, "[free] world: class %d (moby 0x%08x, index %u) done elsewhere: retired\n", cls, m, index);
    }
}

// the rows as they are become the store's (a new play; a state taken from the host: its rows are no one's new facts here)
void world_base() {
    if (!g_world.facts) return;
    g_world.facts->rebase(g_mem);
    g_world.facts->enter(g_mem, lw(0x0015ed84));
    g_world.based = true;
}

// F3e for the facts: a guest takes the session's words (its own that the session has not are cleared), then they are its rows
void world_take_session(Progress& progress) {
    if (!g_world.facts) return;
    world_base();  // (the rows as they are now: what differs from the session's is written)
    Facts& f = *g_world.facts;
    const int loaded = lw(0x0015ed84);
    uint32_t changed = 0;
    for (uint16_t row = 0; row < f.rows().size(); ++row) {
        const auto& r = f.rows()[row];
        for (uint16_t l = 0; l < r.levels; ++l)
            for (uint32_t w = 0; w < r.words; ++w) {
                const auto want = static_cast<uint32_t>(progress.value(kWorldKind + row, f.id(row, l, w)));
                if (f.value(row, l, w) == want) continue;
                g_mem.store(world_save_address(row, l, w), want);
                if (r.live != 0 && l == loaded) g_mem.store(r.live + w * 4, want);
                ++changed;
            }
    }
    world_base();
    std::fprintf(stderr, "[free] world: the session's facts taken (%u words changed)\n", changed);
}

// this machine's world given to the session: every word it has (the session's host, or a machine joining by union)
void world_give(Progress& progress) {
    if (!g_world.facts) return;
    Facts& f = *g_world.facts;
    uint32_t n = 0;
    for (uint16_t row = 0; row < f.rows().size(); ++row)
        for (uint16_t l = 0; l < f.rows()[row].levels; ++l)
            for (uint32_t w = 0; w < f.rows()[row].words; ++w)
                if (const uint32_t v = f.value(row, l, w); v != 0)
                    n += progress.record(kWorldKind + row, f.id(row, l, w), rac::world::Link::encode(f.rows()[row].rule, 0, v)) ? 1 : 0;
    std::fprintf(stderr, "[free] world: this machine's facts given to the session (%u words)\n", n);
}

// a fact from elsewhere, written as the store's rule says (alone: when polled; in a room: at the room's tick)
bool world_apply(uint16_t kind, uint32_t id, uint64_t value, unsigned long long game_frame, const char* why) {
    if (kind < kWorldKind || kind >= kWorldKind + kWorldRows) return false;
    if (!g_world.facts || !g_world.based) return true;  // (not in play yet: the session's words come with world_take_session)
    uint16_t level = 0;
    uint32_t word = 0;
    const auto row = static_cast<uint16_t>(kind - kWorldKind);
    if (!g_world.facts->split(row, id, level, word)) return true;
    const bool changed = g_world.facts->apply(g_mem, row, level, word, value);
    ++g_world.applied;
    std::fprintf(stderr, "[free] game frame %llu: world fact row %s level %u word %u value %016llx %s (%s)\n", game_frame,
                 g_world.facts->rows()[row].name.c_str(), level, word, static_cast<unsigned long long>(value),
                 changed ? "applied" : "already so or held", why);
    return true;
}

// testing: RAC1_WORLD_POKE=<frame>:<row>:<level>:<n>:<value>[,...] (at the first frame in play from <frame>) writes a row as the game's own code would: 3004 and
// 3006 byte n of the level's slice set to value; 3005 bit n (a placement uid) set (value 1) or cleared (0), in the row and,
// on the loaded level, in the visit's bits 0x1ba4d0 (moby_drop_bolts' and the floor switches' two writes)
void world_poke(unsigned long long game_frame) {
    static const char* pokes = std::getenv("RAC1_WORLD_POKE");
    static uint64_t done = 0;  // (each poke once, at the first frame in play from its frame on)
    int k = 0;
    for (const char* p = pokes; p != nullptr && *p != 0; ++k) {
        unsigned long long at = 0;
        unsigned row = 0, level = 0, n = 0, value = 0;
        if (std::sscanf(p, "%llu:%u:%u:%u:%u", &at, &row, &level, &n, &value) == 5 && game_frame >= at && k < 64 &&
            (done & (1ull << k)) == 0) {
            done |= 1ull << k;
            for (uint16_t i = 0; i < g_world.facts->rows().size(); ++i) {
                const auto& r = g_world.facts->rows()[i];
                if (r.name != std::to_string(row) || level >= r.levels) continue;
                if (row == 3005) {
                    if (n / 32 >= r.words) break;
                    const uint32_t bit = 1u << (n % 32), a = r.base + level * r.stride + n / 32 * 4;
                    sw(a, value != 0 ? lwu(a) | bit : lwu(a) & ~bit);
                    if (static_cast<int>(level) == lw(0x0015ed84)) {
                        const uint32_t v = OV(0x001ba4d0u) + n / 32 * 4;
                        sw(v, value != 0 ? lwu(v) | bit : lwu(v) & ~bit);
                    }
                } else if (n < r.stride) {
                    sb(r.base + level * r.stride + n, static_cast<uint8_t>(value));
                }
                std::fprintf(stderr, "[free] game frame %llu: world poke row %u level %u %s %u = %u (RAC1_WORLD_POKE)\n", game_frame, row,
                             level, row == 3005 ? "bit" : "byte", n, value);
            }
        }
        p = std::strchr(p, ',');
        if (p != nullptr) ++p;
    }
}

// each frame in play: a level changed (its working copies now its own), then this machine's facts recorded (alone, or the
// room's host for the room)
void world_frame(Progress& progress, unsigned long long game_frame, bool record) {
    if (!g_world.facts) return;
    Facts& f = *g_world.facts;
    const int level = lw(0x0015ed84);
    if (!g_world.based) {
        world_base();
    } else if (f.level() != level) {
        f.leave(g_mem, rac::world::Leave::kKeep);  // (the left level's facts stay in its row: the others have them)
        f.enter(g_mem, level);
        std::fprintf(stderr, "[free] game frame %llu: world: level %d entered\n", game_frame, level);
    }
    world_poke(game_frame);
    std::vector<Fact> mine;
    f.harvest(g_mem, mine);
    if (!record) return;
    for (const Fact& x : mine) {
        const auto& r = f.rows()[x.row];
        if (!r.shared) continue;
        if (progress.record(kWorldKind + x.row, f.id(x.row, x.level, x.word), rac::world::Link::encode(r.rule, x.was, x.value))) {
            ++g_world.recorded;
            std::fprintf(stderr, "[free] game frame %llu: world fact recorded: row %s level %u word %u %08x -> %08x\n", game_frame,
                         r.name.c_str(), x.level, x.word, x.was, x.value);
        }
    }
}
// the flags' rows found and added to the watched bytes, once (true: added now)
bool flags_find() {
    static bool done = false;
    if (done) return false;
    save_items::Item it;
    if (!save_items::find(save_items::List::Game, 20, it)) return false;  // (no lists yet)
    done = true;
    uint32_t added = 0;
    for (uint32_t row = 0; row < std::size(g_flag_rows); ++row) {
        FlagRow& r = g_flag_rows[row];
        if (r.item == 0) continue;
        if (!save_items::find(r.level ? save_items::List::Level : save_items::List::Game, r.item, it) || it.size == 0 ||
            it.size > kFlagRowMax) {
            std::fprintf(stderr, "[free] flags: row %u not kept (size %u)\n", r.item, it.size);
            continue;
        }
        r.addr = it.addr, r.size = it.size;
        for (uint32_t level = 0; level < (r.level ? uint32_t(save_items::kLevels) : 1u); ++level)
            for (uint32_t off = 0; off < r.size; ++off) watched_list().push_back({kFlags, level << 20 | row << 12 | off}), ++added;
    }
    std::fprintf(stderr, "[free] flags: %u bytes of the story's and the levels' flags watched\n", added);
    world_make();
    return added != 0;
}
// a level's flag of the level played here waits until this machine leaves it (its live state is written over the row then)
std::map<uint32_t, uint8_t> g_flags_held;
bool flag_here(uint32_t id) {
    const uint32_t row = (id >> 12) & 0xff;
    return row < std::size(g_flag_rows) && g_flag_rows[row].level && (id >> 20) == static_cast<uint32_t>(lw(0x0015ed84));
}

uint8_t read_byte(uint16_t kind, uint32_t id) {
    switch (kind) {
        case kGoldBolts: return static_cast<uint8_t>(lbu(kGoldBoltsAt + id));
        case kVisited: return static_cast<uint8_t>(lbu(kVisitedAt + id));
        case kItems: return static_cast<uint8_t>(inventory_view().owned[static_cast<int>(id)]);
        case kGoodies: return static_cast<uint8_t>(lbu(kGoodiesAt + id));
        case kSkill: return static_cast<uint8_t>(lbu(kSkillAt + id));
        case kCheats: return static_cast<uint8_t>(lbu(kCheatsAt + id));
        case kWeapons: return static_cast<uint8_t>(inventory_view().owned[static_cast<int>(id)]);
        case kGold: return static_cast<uint8_t>(inventory_view().gold[static_cast<int>(id)]);
        case kFlags: {
            const uint32_t a = flag_addr(id);
            return a != 0 ? static_cast<uint8_t>(lbu(a)) : 0;
        }
        default: return 0;
    }
}

bool known(uint16_t kind, uint32_t id) {
    if (kind == kFlags) return flag_addr(id) != 0;
    for (const Watched& w : watched())
        if (w.kind == kind && w.id == id) return true;
    return false;
}

// the game's HUD message (its text and frames) kept around a give: the item's or planet's message is this machine's news
// only where the level's text table has it (item_give_quiet.h's reason); otherwise the message is left as it was
template <typename F>
void quietly(int32_t msg, F&& give) {
    const uint32_t text = OV(0x00179118), timer = OV(0x0015f640);
    uint8_t saved[0x50];
    for (uint32_t i = 0; i < 0x50; ++i) saved[i] = static_cast<uint8_t>(lbu(text + i));
    const uint32_t saved_timer = lwu(timer);
    give();
    if (msg < 0 || sub_00203a68(msg) < 0) {
        for (uint32_t i = 0; i < 0x50; ++i) sb(text + i, saved[i]);
        sw(timer, saved_timer);
    }
}

// F6 (docs/multiplayer-modes.md 9): a gold bolt taken elsewhere leaves this world at once, not at the next load. The
// bolt (class 1134, shared_gold_bolt.cpp) on this level whose index (pvar +0) is the event's, still spinning (state 1:
// not in its own scene here), retired as its update retires a bolt found taken (state 0). Only at a frame boundary
// (every caller is), and alike on every machine of a room (its events at the room's tick, F4d)
constexpr int16_t kGoldBoltClass = 1134;
void gold_bolt_live(uint32_t id) {
    if (boot_active() || id / 4 != lwu(0x0015ed84)) return;
    const uint32_t first = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));
    if (first == 0 || end <= first) return;
    for (uint32_t m = first; m < end; m += 0x100) {
        if (lbu(m + 0x20) != 1 || lh(m + 0xa6) != kGoldBoltClass) continue;
        const uint32_t pv = lwu(m + 0x78);
        if (pv == 0 || lw(pv) != static_cast<int32_t>(id % 4)) continue;
        moby_retire(m);
        std::fprintf(stderr, "[free] gold bolt %u of level %u taken elsewhere: gone from this world (moby 0x%08x)\n", id % 4,
                     id / 4, m);
    }
}

// the byte set as the game's own code sets it (an event from another machine, or the testing poke). `live`: the world
// follows (F6); not for the poke, which stands for this machine's own game setting it (its bolt taken here, through its
// scene), and which in a room is this machine's alone until the room applies the event at its tick (run f6b2 on
// 361100c: the poking guest retired the bolt 22 ticks before the room did, out of sync)
void set_byte(uint16_t kind, uint32_t id, uint8_t value, bool live = true) {
    const uint8_t now = read_byte(kind, id), want = static_cast<uint8_t>(now | value);
    if (want == now) return;
    switch (kind) {
        case kGoldBolts:
            sb(kGoldBoltsAt + id, want);
            if (live) gold_bolt_live(id);
            break;
        case kVisited:
            quietly(-1, [&] { level_mark_visited(static_cast<int32_t>(id)); });
            if (read_byte(kind, id) != want) sb(kVisitedAt + id, want);
            break;
        case kItems: {
            const int32_t msg = lw(OV(0x001b0340) + id * 4);
            quietly(msg, [&] { item_give(static_cast<int32_t>(id), 0); });
            break;
        }
        case kGoodies: sb(kGoodiesAt + id, want); break;
        case kSkill: sb(kSkillAt + id, want); break;
        case kCheats: sb(kCheatsAt + id, want); break;
        case kWeapons:  // (owned and given, not item_give: its ammo comes by the counters, not twice)
            inventory_view().owned[static_cast<int>(id)] = want;
            inventory_view().given[static_cast<int>(id)] = 1;
            break;
        case kGold: inventory_view().gold[static_cast<int>(id)] = want; break;
        case kFlags:
            if (flag_here(id)) {  // (the level played here: when it is left)
                g_flags_held[id] |= value;
            } else if (const uint32_t a = flag_addr(id); a != 0) {
                sb(a, want);
            }
            break;
        default: break;
    }
}

// a byte written to exactly `value` (F3e's replace: bits cleared too); planets and items through their own stores
void put_byte(uint16_t kind, uint32_t id, uint8_t value) {
    switch (kind) {
        case kGoldBolts: sb(kGoldBoltsAt + id, value); break;
        case kVisited: sb(kVisitedAt + id, value); break;
        case kItems: inventory_view().owned[static_cast<int>(id)] = value; break;
        case kGoodies: sb(kGoodiesAt + id, value); break;
        case kSkill: sb(kSkillAt + id, value); break;
        case kCheats: sb(kCheatsAt + id, value); break;
        case kWeapons: inventory_view().owned[static_cast<int>(id)] = value; break;
        case kGold: inventory_view().gold[static_cast<int>(id)] = value; break;
        case kFlags:
            if (const uint32_t a = flag_addr(id); a != 0 && !flag_here(id)) sb(a, value);
            break;
        default: break;
    }
}

struct State {
    bool replace = false;   // F3e: this machine's first look takes the session's campaign (a guest)
    bool replaced = false;  //   done
    std::vector<uint8_t> shadow;  // by watched(): the bytes as last seen (0 until the first look)
    ProgressMapStats stats;
    bool poke_read = false;
    unsigned long long poke_at = 0;
    uint16_t poke_kind = 0;
    uint32_t poke_id = 0;
    uint8_t poke_value = 0;
    // the counters (kGain, kSpend): on in Shared mode; this machine's member; its own counts; what this machine has applied
    // of every member's (the same on every machine of a room: it travels with a room's state); the slots as last seen
    bool counting = false;
    uint8_t me = 0;
    uint64_t own[2][kSlots] = {};
    std::map<uint32_t, uint64_t> table[2];
    int64_t expected[kSlots] = {};
    bool expected_ok = false, counters_begun = false;
} g;

int64_t slot_read(uint32_t slot) { return slot == 0 ? lw(kBoltsAt) : static_cast<int32_t>(inventory_view().ammo[static_cast<int>(slot)]); }
void slot_write(uint32_t slot, int64_t v) {
    v = std::max<int64_t>(0, std::min<int64_t>(v, 0x7fffffff));
    if (slot == 0) sw(kBoltsAt, static_cast<uint32_t>(v));
    else inventory_view().ammo[static_cast<int>(slot)] = static_cast<int32_t>(v);
}
void expected_take() {
    for (uint32_t s = 0; s < kSlots; ++s) g.expected[s] = slot_read(s);
    g.expected_ok = true;
}
bool counter_kind(uint16_t kind) { return kind == kGain || kind == kSpend; }
// another member's count grown: the difference applied to the slot (also below zero none: the game's own floor)
bool counter_apply(uint16_t kind, uint32_t id, uint64_t value) {
    if (!g.counting || !counter_kind(kind) || (id & 63) >= kSlots) return false;
    uint64_t& seen = g.table[kind - kGain][id];
    if (value <= seen) return false;
    const int64_t d = static_cast<int64_t>(value - seen);
    seen = value;
    const uint32_t slot = id & 63;
    slot_write(slot, slot_read(slot) + (kind == kGain ? d : -d));
    if (g.expected_ok) g.expected[slot] = slot_read(slot);
    return true;
}

bool in_play() { return !boot_active() && ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) == 0; }

}  // namespace

void progress_map_apply(uint16_t kind, uint32_t id, uint64_t value, unsigned long long game_frame, const char* why) {
    if (world_apply(kind, id, value, game_frame, why)) return;
    if (counter_kind(kind)) {
        if (counter_apply(kind, id, value))
            std::fprintf(stderr, "[free] game frame %llu: member %u's %s %u now %llu: slot %u is %lld (%s)\n", game_frame, id >> 6,
                         kind == kGain ? "gain" : "spend", id & 63, static_cast<unsigned long long>(value), id & 63,
                         static_cast<long long>(slot_read(id & 63)), why);
        return;
    }
    if (!known(kind, id)) return;
    if (g.shadow.size() != watched().size()) progress_map_reset();
    set_byte(kind, id, static_cast<uint8_t>(value), false);
    // (F6 here, once, also when the byte was set already when the byte was set already: a room's own poke set it on one machine only, and the world follows at
    // the room's tick on every machine alike; a bolt already gone is not found again)
    if (kind == kGoldBolts && value != 0) gold_bolt_live(id);
    ++g.stats.applied;
    std::fprintf(stderr, "[free] game frame %llu: applied kind %u id %u value %llu (%s)\n", game_frame, kind, id,
                 static_cast<unsigned long long>(value), why);
    const auto& w = watched();
    for (size_t i = 0; i < w.size(); ++i)
        if (w[i].kind == kind && w[i].id == id) g.shadow[i] = read_byte(kind, id);
}

std::vector<Merge> progress_kinds() {
    std::vector<Merge> k(kKinds, Merge::kOr);
    k[kGain] = k[kSpend] = Merge::kMax;
    k[kWorld3005] = Merge::kBits;  // (the rows' rules, docs/world.md: 3004 and 3006 only grow, 3005's bits go back too)
    return k;
}

void progress_map_counting(bool on, uint8_t me) {
    g.counting = on;
    g.me = me;
    std::memset(g.own, 0, sizeof g.own);
    g.table[0].clear(), g.table[1].clear();
    g.expected_ok = g.counters_begun = false;
}

std::vector<uint8_t> progress_map_state() {
    std::vector<uint8_t> b;
    auto put = [&b](uint64_t v) {
        for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    put(g.counting ? 1 : 0);
    put(g.expected_ok ? 1 : 0);
    for (int64_t e : g.expected) put(static_cast<uint64_t>(e));
    for (const auto& t : g.table) {
        put(t.size());
        for (const auto& [id, v] : t) put(id), put(v);
    }
    return b;
}
bool progress_map_set_state(const std::vector<uint8_t>& b) {
    size_t at = 0;
    bool ok = true;
    auto get = [&]() -> uint64_t {
        if (at + 8 > b.size()) return ok = false, 0;
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(b[at + i]) << (8 * i);
        at += 8;
        return v;
    };
    if (b.empty()) return true;  // (nothing counted where it came from)
    const bool counting = get() != 0;
    const bool expected_ok = get() != 0;
    int64_t expected[kSlots];
    for (int64_t& e : expected) e = static_cast<int64_t>(get());
    std::map<uint32_t, uint64_t> table[2];
    for (auto& t : table) {
        const uint64_t n = get();
        for (uint64_t i = 0; i < n && ok; ++i) {
            const auto id = static_cast<uint32_t>(get());
            t[id] = get();
        }
    }
    if (!ok) return false;
    if (!counting || !g.counting) return true;
    g.expected_ok = expected_ok;
    std::memcpy(g.expected, expected, sizeof expected);
    g.table[0] = std::move(table[0]), g.table[1] = std::move(table[1]);
    g.counters_begun = true;
    return true;
}

void progress_map_reset() {
    g.shadow.assign(watched().size(), 0);
    g_world.based = g_world.given = false;
    g.stats = {};
    g.replaced = false;
}

void progress_map_set_replace(bool replace) {
    const char* v = std::getenv("RAC1_PROGRESS_JOIN");
    g.replace = replace && !(v != nullptr && std::strcmp(v, "union") == 0);
    g.replaced = false;
}

ProgressMapStats progress_map_stats() { return g.stats; }

namespace {
// the counters each frame (Shared mode): begun once (the session's, or this machine's own as the first), then each slot's
// change since the last look counted: in a room only the room's host records it (every member sees the same change and
// keeps the same table), alone this machine itself
void counters_frame(Progress& progress, unsigned long long game_frame, bool alone, int room_lead) {
    if (!g.counting) return;
    if (!g.counters_begun) {
        if (g.replace) {  // (a guest: the session's bolts and ammo, as its campaign)
            if (!g.replaced) return;
            for (uint32_t m = 0; m < kCountedMembers; ++m)
                for (uint32_t s = 0; s < kSlots; ++s)
                    for (int k = 0; k < 2; ++k)
                        if (const uint64_t v = progress.value(static_cast<uint16_t>(kGain + k), m << 6 | s); v != 0) g.table[k][m << 6 | s] = v;
            for (uint32_t s = 0; s < kSlots; ++s) {
                for (int k = 0; k < 2; ++k) g.own[k][s] = progress.value(static_cast<uint16_t>(kGain + k), uint32_t(g.me) << 6 | s);
                int64_t sum = 0;
                for (uint32_t m = 0; m < kCountedMembers; ++m) {
                    auto gi = g.table[0].find(m << 6 | s), sp = g.table[1].find(m << 6 | s);
                    sum += static_cast<int64_t>(gi == g.table[0].end() ? 0 : gi->second) - static_cast<int64_t>(sp == g.table[1].end() ? 0 : sp->second);
                }
                slot_write(s, sum);
            }
            std::fprintf(stderr, "[free] game frame %llu: the session's bolts (%d) and ammo taken\n", game_frame, lw(kBoltsAt));
        } else {  // (the session's first: what it has is the session's)
            for (uint32_t s = 0; s < kSlots; ++s) {
                const int64_t v = slot_read(s);
                if (v <= 0) continue;
                const uint32_t id = uint32_t(g.me) << 6 | s;
                g.own[0][s] = static_cast<uint64_t>(v);
                g.table[0][id] = g.own[0][s];
                progress.record(kGain, id, g.own[0][s]);
            }
            std::fprintf(stderr, "[free] game frame %llu: this machine's bolts (%d) and ammo are the session's\n", game_frame, lw(kBoltsAt));
        }
        g.counters_begun = true;
        expected_take();
        return;
    }
    if (!g.expected_ok) {
        expected_take();
        return;
    }
    if (game_frame % 300 == 0)
        std::fprintf(stderr, "[free] game frame %llu: shared bolts %d, ammo of item 9 %d\n", game_frame, lw(kBoltsAt),
                     static_cast<int32_t>(inventory_view().ammo[9]));
    const bool mine = alone || room_lead == g.me;
    const uint32_t whose = alone ? g.me : static_cast<uint32_t>(std::max(0, room_lead));
    for (uint32_t s = 0; s < kSlots; ++s) {
        const int64_t now = slot_read(s), d = now - g.expected[s];
        g.expected[s] = now;
        if (d == 0) continue;
        const int k = d > 0 ? 0 : 1;
        const auto n = static_cast<uint64_t>(d > 0 ? d : -d);
        const uint32_t id = whose << 6 | s;
        g.table[k][id] += n;
        if (!mine) continue;
        g.own[k][s] += n;
        progress.record(static_cast<uint16_t>(kGain + k), id, g.own[k][s]);
        if (s == 0)
            std::fprintf(stderr, "[free] game frame %llu: bolts %+lld here (now %lld), counted as member %u's\n", game_frame,
                         static_cast<long long>(d), static_cast<long long>(now), whose);
    }
}
}  // namespace

void progress_map_state_taken() {
    // (what came with the state rather than as an event: said, for a player's log and the tests)
    const auto& w = watched();
    int said = 0;
    for (size_t i = 0; i < w.size() && i < g.shadow.size() && said < 16; ++i) {
        const uint8_t now = read_byte(w[i].kind, w[i].id);
        if ((now & ~g.shadow[i]) == 0) continue;
        std::fprintf(stderr, "[free] kind %u id %u value %u came with the state\n", w[i].kind, w[i].id, now);
        ++said;
    }
    if (g_world.based) world_base();
}

void progress_map_frame(Progress& progress, unsigned long long game_frame, bool apply, int room_lead, int me) {
    if (!g.poke_read) {
        g.poke_read = true;
        // RAC1_PROGRESS_POKE=<frame>:<kind>:<id>:<value> (testing: a gold bolt without a hand: 1200:0:4:1)
        if (const char* v = std::getenv("RAC1_PROGRESS_POKE")) {
            unsigned long long f = 0;
            unsigned k = 0, id = 0, val = 0;
            if (std::sscanf(v, "%llu:%u:%u:%u", &f, &k, &id, &val) == 4 && (k == kFlags || known(static_cast<uint16_t>(k), id)) && val != 0) {
                g.poke_at = f;
                g.poke_kind = static_cast<uint16_t>(k);
                g.poke_id = id;
                g.poke_value = static_cast<uint8_t>(val);
            } else {
                std::fprintf(stderr, "[free] RAC1_PROGRESS_POKE '%s' not understood (frame:kind:id:value, a watched byte)\n", v);
            }
        }
    }
    if (g.shadow.size() != watched().size()) progress_map_reset();
    if (!in_play()) return;
    if (flags_find()) g.shadow.resize(watched().size(), 0);  // (the flags' bytes from now: what is set here is recorded as new)
    if (g_world.facts && !g.replace && !g_world.given) {  // (the session's host: its facts are the session's)
        world_base();
        world_give(progress);
        g_world.given = true;
    }
    if (!g_flags_held.empty()) {  // (the flags of a level left since: on its row now)
        for (auto it = g_flags_held.begin(); it != g_flags_held.end();) {
            if (flag_here(it->first)) {
                ++it;
                continue;
            }
            set_byte(kFlags, it->first, it->second);
            std::fprintf(stderr, "[free] game frame %llu: flag %08x of a level left applied now\n", game_frame, it->first);
            it = g_flags_held.erase(it);
        }
    }
    const auto& w = watched();
    if (g.replace && !g.replaced) {  // (F3e: a guest takes the session's campaign once Progress has it; nothing recorded first)
        if (!progress.synced()) return;
        g.replaced = true;
        uint32_t changed = 0;
        for (size_t i = 0; i < w.size(); ++i) {
            const auto want = static_cast<uint8_t>(progress.value(w[i].kind, w[i].id));
            const uint8_t now = read_byte(w[i].kind, w[i].id);
            if (now != want) {
                // (its own bits out; but the planet it stands on stays visited: the ship's map and the level's own state need it)
                const bool here = w[i].kind == kVisited && static_cast<int32_t>(w[i].id) == lw(0x0015ed84);
                if ((now & ~want) != 0 && !here) put_byte(w[i].kind, w[i].id, static_cast<uint8_t>(now & want));
                if ((want & ~read_byte(w[i].kind, w[i].id)) != 0) set_byte(w[i].kind, w[i].id, want);   // (the session's in, as the game sets them)
                ++changed;
            }
            g.shadow[i] = read_byte(w[i].kind, w[i].id);
        }
        world_take_session(progress);
        ProgressEvent drop;
        while (apply && progress.poll(drop)) {}  // (what the state already held, polled: applied above)
        std::fprintf(stderr, "[free] game frame %llu: this machine took the session's campaign (%u bytes changed)\n", game_frame,
                     changed);
    }
    // others' events: applied, and the shadow taken from the bytes after (so they are not sent back)
    // (`apply` false: in a room, where every machine must change its world at the same tick: the polled events wait in
    // Progress until this machine is alone again, or until F4d carries them at a tick)
    ProgressEvent ev;
    while (apply && progress.poll(ev)) {
        if (world_apply(ev.kind, ev.id, ev.value, game_frame, "from another machine")) continue;
        if (counter_kind(ev.kind)) {
            if (counter_apply(ev.kind, ev.id, ev.value) && (ev.id & 63) == 0)
                std::fprintf(stderr, "[free] game frame %llu: member %u's bolts %s now %llu: bolts here %d (from another machine)\n", game_frame,
                             ev.id >> 6, ev.kind == kGain ? "in" : "out", static_cast<unsigned long long>(ev.value), lw(kBoltsAt));
            continue;
        }
        if (!known(ev.kind, ev.id)) continue;
        set_byte(ev.kind, ev.id, static_cast<uint8_t>(ev.value));
        ++g.stats.applied;
        std::fprintf(stderr, "[free] game frame %llu: applied kind %u id %u value %llu (from another machine)\n", game_frame,
                     ev.kind, ev.id, static_cast<unsigned long long>(ev.value));
        for (size_t i = 0; i < w.size(); ++i)
            if (w[i].kind == ev.kind && w[i].id == ev.id) g.shadow[i] = read_byte(ev.kind, ev.id);
    }
    {  // (testing: RAC1_BOLTS_POKE=<frame>:<delta>,...: the bolts changed here as a pickup or a purchase would)
        static const char* pokes = std::getenv("RAC1_BOLTS_POKE");
        for (const char* p = pokes; p != nullptr && *p != 0;) {
            unsigned long long f = 0;
            long long d = 0;
            if (std::sscanf(p, "%llu:%lld", &f, &d) == 2 && f == game_frame) {
                sw(kBoltsAt, static_cast<uint32_t>(std::max<long long>(0, lw(kBoltsAt) + d)));
                std::fprintf(stderr, "[free] game frame %llu: bolts poke %+lld (RAC1_BOLTS_POKE)\n", game_frame, d);
            }
            p = std::strchr(p, ',');
            if (p != nullptr) ++p;
        }
    }
    counters_frame(progress, game_frame, apply, room_lead);
    world_frame(progress, game_frame, apply || (room_lead >= 0 && room_lead == me));
    // this machine's growth since the last look
    for (size_t i = 0; i < w.size(); ++i) {
        uint8_t now = read_byte(w[i].kind, w[i].id);
        // a byte without some of the campaign's bits (a save loaded: the slot's own older progress; a level's load that
        // wrote its rows) gets them back, as an event from another machine would give them (multiplayer-modes.md 12.6). Only
        // when the byte changed since the last look: one try (a give the game refuses here is not tried each frame)
        const auto merged = static_cast<uint8_t>(progress.value(w[i].kind, w[i].id));
        if (apply && progress.synced() && now != g.shadow[i] && (now & merged) != merged) {
            set_byte(w[i].kind, w[i].id, merged);
            ++g.stats.reapplied;
            std::fprintf(stderr, "[free] game frame %llu: re-applied kind %u id %u value %u (the byte had %u: a save loaded)\n",
                         game_frame, w[i].kind, w[i].id, merged, now);
            now = read_byte(w[i].kind, w[i].id);
        }
        const uint8_t grown = static_cast<uint8_t>(now & ~g.shadow[i]);
        g.shadow[i] = now;
        if (grown == 0) continue;
        if (progress.record(w[i].kind, w[i].id, now)) {
            ++g.stats.recorded;
            std::fprintf(stderr, "[free] game frame %llu: recorded kind %u id %u value %u\n", game_frame, w[i].kind, w[i].id, now);
        }
    }
    if (g.poke_value != 0 && game_frame >= g.poke_at) {
        std::fprintf(stderr, "[free] game frame %llu: poke kind %u id %u value %u (RAC1_PROGRESS_POKE)\n", game_frame, g.poke_kind,
                     g.poke_id, g.poke_value);
        set_byte(g.poke_kind, g.poke_id, g.poke_value, false);
        g.poke_value = 0;  // (once; the next look records it)
    }
}

}  // namespace rac1::mp
