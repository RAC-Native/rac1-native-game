#ifndef RAC1_GAME_HERO_HERO_STATE_H
#define RAC1_GAME_HERO_HERO_STATE_H
// The hero block's storage (hero.h is its view): RAC1_HERO=native keeps its fields in a host object, ee (the default)
// in EE memory at 0x13f350 .. 0x141660. In native the EE bytes of the fields the object owns are only an image of it:
//   - written whole by hero_state_flush() where something reads or copies EE memory: the RAM hash (RAC1_RAMHASH), the debug
//     menu's state snapshot, a plugin's callback (its inline reads of api->ram), the oracle after each compared port run;
//   - read whole into the object by hero_state_import() where EE memory was written from outside: the main executable's
//     image loaded (the start, a return to the title), a state snapshot loaded, the oracle before each port run;
//   - read in part by hero_state_ee_written() after a write the view does not make: the SDK's raw writes api->sw / sh / sb /
//     swf and the hand code's raw writes and clears over the block, each inside a HeroEeWrite; the hand code's raw reads run
//     inside a HeroEeRead (the image made current first);
//   - lent: when the view hands out a field's EE address (ee_addr()), the field's bytes are written to the image and the
//     view reads and writes them in EE memory until the game frame ends (hero_state_frame_end()), when they are taken back
//     into the object; a view access that covers a lent word and an owned one lends the rest too.
// Kept in EE memory in both modes (the view reads and writes them there): the five moby links (+0x964, +0x994, +0x15f0,
// +0x1620, +0x2080), the posed joints the posing writes (+0xac0 .. +0xcff), the records the game walks by address (the
// trail record's live word +0x17ac, the three bone records +0x18f0 .. +0x1b00, the light node +0x1d90 .. +0x1dd0) and the
// words no field of the layout names. A field whose EE address a HUD element or a particle keeps past a frame (health,
// race_boost, word_1630, word_2048, word_2078, word_22a0, water_z) is the object's: the request hands out the address as a
// key (ee_key(), no lend) and the reader reads the field back through HeroView::at (hero.h).
// RAC1_HERO_EE=<off>-<end>,... (hex offsets) keeps more (testing).
// Every flush, import, pull, lend and return runs inside a BridgeScope (the guard counts it apart), and so does the view's
// access to a word kept in EE (hero_state_at). In ee each is a no-op.
// With the bridge guard's trap (RAC1_BRIDGE_GUARD=trap) on the words the object owns, an access to a word lent now passes
// (bridge_guard_lent, guard.h): the trap stops on an access to a word while the object owns it.
// RAC1_HERO_CHECK=1 (with native): at each flush, at each game frame's end and at the end the image of the owned words is
// compared with what the last flush (import, pull, return) left in it: a byte changed in between was written by something
// that bypassed the view and was not pulled ("[hero] differs" lines, the first 20 printed, all counted); a lent word whose
// object bytes changed while it was lent was written through a host reference taken before the lend ("[hero] lent" lines).
// The report at the end gives the counts.
#include <game/bridge/guard.h>

#include <cstdint>
#include <optional>

namespace rac1 {

// orig: (host) RAC1_HERO=native (hero_state.cpp)
extern bool g_hero_native;
// orig: (host) RAC1_HERO=native
[[gnu::always_inline]] inline bool hero_state_native() { return g_hero_native; }
// orig: (host) the object written to its EE image (native only)
void hero_state_flush();
// orig: (host) the object's words inside `n` bytes at EE `a` written to their EE image (native only)
void hero_state_flush_range(uint32_t a, uint32_t n);
// orig: (host) the object taken from its EE image (native only)
void hero_state_import();
// orig: (host) `n` bytes at EE `a` were written from outside the view: the part inside the block taken into the object
// (native only)
void hero_state_ee_written(uint32_t a, uint32_t n);
// orig: (host) the game frame ended: the lent words taken back into the object, the check made (native only)
void hero_state_frame_end();
// orig: (host) `n` bytes at EE `a` overlap the block
bool hero_state_overlaps(uint32_t a, uint32_t n);

// orig: (host) before a read the view does not make: the object's words there written to their image (native only; ee:
// nothing). Without a scope: the guard's trap stops on the read that follows; the hand code's raw reads use HeroEeRead.
[[gnu::always_inline]] inline void hero_ee_read(uint32_t a, uint32_t n) {
    if (__builtin_expect(g_hero_native, false)) hero_state_flush_range(a, n);
}
// orig: (host) after a write the view does not make: its bytes taken into the object (native only; ee: nothing). Without
// a scope: the guard's trap stops on the write before it; the hand code's raw writes use HeroEeWrite.
[[gnu::always_inline]] inline void hero_ee_written(uint32_t a, uint32_t n) {
    if (__builtin_expect(g_hero_native, false)) hero_state_ee_written(a, n);
}

// orig: (host) a write the view does not make (a plugin's raw store, the hand code's raw write over the block): inside the
// block (native only) it runs inside a BridgeScope, and its bytes are taken into the object when it ends; elsewhere, and in
// ee, nothing
class HeroEeWrite {
public:
    HeroEeWrite(uint32_t a, uint32_t n) : a_(a), n_(n) {
        if (__builtin_expect(g_hero_native, false) && hero_state_overlaps(a, n)) scope_.emplace();
    }
    ~HeroEeWrite() {
        if (scope_) hero_state_ee_written(a_, n_);
    }
    HeroEeWrite(const HeroEeWrite&) = delete;
    HeroEeWrite& operator=(const HeroEeWrite&) = delete;

private:
    uint32_t a_, n_;
    std::optional<BridgeScope> scope_;
};

// orig: (host) a read the view does not make (the hand code's raw read over the block): inside the block (native only) its
// EE image is made current first and the read runs inside a BridgeScope; elsewhere, and in ee, nothing
class HeroEeRead {
public:
    HeroEeRead(uint32_t a, uint32_t n) {
        if (__builtin_expect(g_hero_native, false) && hero_state_overlaps(a, n)) {
            scope_.emplace();
            hero_state_flush_range(a, n);
        }
    }
    HeroEeRead(const HeroEeRead&) = delete;
    HeroEeRead& operator=(const HeroEeRead&) = delete;

private:
    std::optional<BridgeScope> scope_;
};

// orig: (host) the oracle's original side: while one is alive the view reads and writes EE memory in both modes (the
// interpreter runs the original's code on EE memory; a host hook it calls must see the same bytes)
class HeroEeOnly {
public:
    HeroEeOnly();
    ~HeroEeOnly();
    HeroEeOnly(const HeroEeOnly&) = delete;
    HeroEeOnly& operator=(const HeroEeOnly&) = delete;

private:
    bool was_;
};

// orig: (host) the game's end: the "[hero]" summary (native only): flushes, imports, pulls, lends, accesses in EE memory,
// the check's differences
void hero_state_report();

}  // namespace rac1

#endif  // RAC1_GAME_HERO_HERO_STATE_H
