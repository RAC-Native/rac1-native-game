// src/game/net/progress_map.cpp - free mode's progress on rac1: progress_map.h, docs/multiplayer-modes.md 12.
#include <game/net/progress_map.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <game/boot/front_end.h>  // (boot_active)
#include <game/hero/inventory.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <runtime/kernel/ee_memory.h>

namespace rac1::mp {

namespace {

using rac::net::Merge;
using rac::net::Progress;
using rac::net::ProgressEvent;

enum Kind : uint16_t { kGoldBolts = 0, kVisited = 1, kItems = 2, kGoodies = 3, kSkill = 4, kCheats = 5, kKinds = 6 };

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
// every byte watched, in a fixed order
const std::vector<Watched>& watched() {
    static const std::vector<Watched> w = [] {
        std::vector<Watched> v;
        for (uint32_t i = 0; i < 80; ++i) v.push_back({kGoldBolts, i});
        for (uint32_t i = 0; i < 0x14; ++i) v.push_back({kVisited, i});
        for (uint8_t i : kItemIds) v.push_back({kItems, i});
        for (uint8_t i : kGoodieIds) v.push_back({kGoodies, i});
        for (uint32_t i = 0; i < 30; ++i) v.push_back({kSkill, i});
        for (uint32_t i = 0; i < 12; ++i) v.push_back({kCheats, i});
        return v;
    }();
    return w;
}

uint8_t read_byte(uint16_t kind, uint32_t id) {
    switch (kind) {
        case kGoldBolts: return static_cast<uint8_t>(lbu(kGoldBoltsAt + id));
        case kVisited: return static_cast<uint8_t>(lbu(kVisitedAt + id));
        case kItems: return static_cast<uint8_t>(inventory_view().owned[static_cast<int>(id)]);
        case kGoodies: return static_cast<uint8_t>(lbu(kGoodiesAt + id));
        case kSkill: return static_cast<uint8_t>(lbu(kSkillAt + id));
        case kCheats: return static_cast<uint8_t>(lbu(kCheatsAt + id));
        default: return 0;
    }
}

bool known(uint16_t kind, uint32_t id) {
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
} g;

bool in_play() { return !boot_active() && ee_read<int32_t>(ovl_xlate_data(0x0015f570u)) == 0; }

}  // namespace

void progress_map_apply(uint16_t kind, uint32_t id, uint64_t value, unsigned long long game_frame, const char* why) {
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

std::vector<Merge> progress_kinds() { return std::vector<Merge>(kKinds, Merge::kOr); }

void progress_map_reset() {
    g.shadow.assign(watched().size(), 0);
    g.stats = {};
    g.replaced = false;
}

void progress_map_set_replace(bool replace) {
    const char* v = std::getenv("RAC1_PROGRESS_JOIN");
    g.replace = replace && !(v != nullptr && std::strcmp(v, "union") == 0);
    g.replaced = false;
}

ProgressMapStats progress_map_stats() { return g.stats; }

void progress_map_frame(Progress& progress, unsigned long long game_frame, bool apply) {
    if (!g.poke_read) {
        g.poke_read = true;
        // RAC1_PROGRESS_POKE=<frame>:<kind>:<id>:<value> (testing: a gold bolt without a hand: 1200:0:4:1)
        if (const char* v = std::getenv("RAC1_PROGRESS_POKE")) {
            unsigned long long f = 0;
            unsigned k = 0, id = 0, val = 0;
            if (std::sscanf(v, "%llu:%u:%u:%u", &f, &k, &id, &val) == 4 && known(static_cast<uint16_t>(k), id) && val != 0) {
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
        if (!known(ev.kind, ev.id)) continue;
        set_byte(ev.kind, ev.id, static_cast<uint8_t>(ev.value));
        ++g.stats.applied;
        std::fprintf(stderr, "[free] game frame %llu: applied kind %u id %u value %llu (from another machine)\n", game_frame,
                     ev.kind, ev.id, static_cast<unsigned long long>(ev.value));
        for (size_t i = 0; i < w.size(); ++i)
            if (w[i].kind == ev.kind && w[i].id == ev.id) g.shadow[i] = read_byte(ev.kind, ev.id);
    }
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
