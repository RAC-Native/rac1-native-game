#pragma once

#include <rac/net/state_sync.h>
#include <rac/net/transfer.h>
#include <rac/net/wire.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace rac1::mp::membership {
using Bytes = std::vector<uint8_t>;
using namespace rac::net;

// A level number from another machine. The disc's levels are 0..18; a level mod's level goes by its base level's number
// (host/level_slots.h). The game reads the level's sectors through a table with this number, so nothing else gets that far.
inline bool level_exists(int32_t level) { return level >= 0 && level < 19; }

// Five bits in the input record identify one of the next 24 actions.
// Reliable messages and snapshots always use the full, monotonic cursor.
inline uint8_t sequence(uint64_t cursor) { return cursor ? 1 + (cursor - 1) % 31 : 0; }
inline bool target(uint64_t applied, uint8_t seq, uint64_t& end) {
    for (unsigned i = 0; i <= 24; ++i)
        if (sequence(applied + i) == seq) {
            end = applied + i;
            return true;
        }
    return false;
}

template<class Events>
bool actions_ready(const Events& pending, uint64_t cursor, uint8_t seq, uint64_t& end) {
    if (!target(cursor, seq, end)) return false;
    while (cursor != end)
        if (!pending.count(++cursor)) return false;
    return true;
}

struct Offer {
    uint64_t nonce = 0, generation = 0, expiry = 0;
    uint32_t level = 0, binding = 0, load = 0;
    bool accepts(uint64_t id, uint64_t now, uint32_t planet, uint32_t slots) const {
        return generation && generation == id && now <= expiry && level == planet && binding == slots;
    }
};

enum class Decision { pending, commit, abort };
struct Barrier {
    uint64_t id = 0;
    uint32_t tick = 0;
    std::map<uint8_t, uint64_t> expected;
    Decision decision = Decision::pending;
    std::string reason;

    void cancel(std::string why) {
        if (decision != Decision::pending) return;
        decision = Decision::abort;
        reason = std::move(why);
    }
    void ready(uint8_t member, uint64_t attempt, uint32_t at, uint64_t digest) {
        if (decision != Decision::pending || attempt != id || at != tick) return;
        auto it = expected.find(member);
        if (it == expected.end()) return;
        if (digest != it->second) return cancel("participant digest mismatch");
        expected.erase(it);
    }
    Decision decide(bool expired) {
        if (decision != Decision::pending) return decision;
        if (expired) cancel("transfer deadline");
        else if (expected.empty()) decision = Decision::commit;
        return decision;
    }
};

enum Field : uint8_t { Pages = 1, Card, Parts, Heroes, Controls, Sound, Incumbent, Mods };  // (Mods: a level mod's state, only to a member that agreed the rule "mod-state")
struct Manifest {
    uint32_t tick = 0, level = 0, binding = 0, count = 0;
    uint64_t cursor = 0, hash = 0, clock = 0;
    std::vector<Bytes> pages;
    Bytes card, parts, heroes, controls, sound, incumbent, mods;

    Bytes encode() const {
        Bytes out;
        Writer w(out);
        w.u32(1);
        w.u32(tick);
        w.u32(level);
        w.u32(binding);
        w.u32(count);
        w.u64(cursor);
        w.u64(hash);
        w.u64(clock);
        auto field = [&](Field kind, const Bytes& data) {
            if (data.empty()) return;
            w.u8(kind);
            w.u32(static_cast<uint32_t>(data.size()));
            w.bytes(data.data(), data.size());
        };
        for (const auto& page : pages) field(Pages, page);
        field(Card, card);
        field(Parts, parts);
        field(Heroes, heroes);
        field(Controls, controls);
        field(Sound, sound);
        field(Incumbent, incumbent);
        field(Mods, mods);
        return out;
    }
    bool decode(const Bytes& data) {
        Reader r(data.data(), data.size());
        if (r.u32() != 1) return false;
        tick = r.u32();
        level = r.u32();
        binding = r.u32();
        count = r.u32();
        cursor = r.u64();
        hash = r.u64();
        clock = r.u64();
        while (r.ok() && r.left()) {
            const auto tag = r.u8();
            const auto size = r.u32();
            if (!size || size > r.left() || size > (16u << 20)) return false;
            const auto* p = r.take(size);
            if (tag == Pages) {
                if (pages.size() >= 128) return false;
                pages.emplace_back(p, p + size);
                continue;
            }
            Bytes* fields[] = {&card, &parts, &heroes, &controls, &sound, &incumbent, &mods};
            if (tag < Card || tag > Mods || !fields[tag - Card]->empty()) return false;
            fields[tag - Card]->assign(p, p + size);
        }
        if (!r.ok()) return false;
        if (!incumbent.empty())
            return incumbent.size() >= 13 && !count && pages.empty() && card.empty() && parts.empty() &&
                   heroes.empty() && controls.empty() && sound.empty() && mods.empty();
        return !card.empty() && !sound.empty() && (heroes.empty() || controls.empty());
    }
};
inline uint64_t digest(const Bytes& bytes) {
    uint64_t h = kStateHashSeed;
    for (auto v : bytes) h = state_hash_step(h, v);
    return h;
}
}  // namespace rac1::mp::membership
