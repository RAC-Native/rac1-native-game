#ifndef RAC1_GAME_OVL_MOBYS_STATE_H
#define RAC1_GAME_OVL_MOBYS_STATE_H
// The mobys' native storage (stage 7b; moby_fields.h is its view): RAC1_MOBYS=native keeps the words moby_fields.h names, of
// every moby of the level's array, in host arrays by slot (slot = the moby's place in the array); ee (the default) keeps them
// in EE memory, in the moby's record. In native the EE bytes of those words are only an image:
//   - the array's place is the level's: from *(0x15ffd8) to *(0x15ffe0), both included, 0x100 bytes a moby, taken at each
//     import. A moby outside it (none open, a menu's own) is read and written in EE memory;
//   - open from the end of the level's load (mobys_state_import(), gameplay_load) to where the level is left
//     (mobys_state_close(): the level's exit, an overlay or boot module load, the next load's start): the loading writes
//     the array's memory from everywhere, and in between every word is in EE memory;
//   - written by mobys_state_flush() where something reads or copies EE memory (the RAM hash, the debug menu's state snapshot,
//     a plugin's callback, the oracle after each compared port run), one record by MobysEeRead where the host copies a
//     moby's record whole;
//   - read back by mobys_state_import() where EE memory was written from outside (a state snapshot loaded, the oracle before
//     each run), in part by MobysEeWrite around a write that does not go through the view (a record cleared or put back
//     whole, a plugin's raw store).
// No function hands out the address of one of these words, so none is ever lent.
// Every copy runs inside a BridgeScope. RAC1_MOBYS_CHECK=1 (with native): at each flush, close, game frame's end and at the
// end the image is compared with what the last copy left in it ("[mobys] differs": something wrote a word past the view),
// the frames whose current list is another one (the pause menu's own, kept in EE memory) and the view's writes inside an EE memory journal are counted (the
// journal would not take them back).
#include <game/bridge/guard.h>

#include <cstdint>
#include <optional>

namespace rac1 {

// orig: (host) the most mobys a level's array may have to be kept natively (a longer one stays in EE memory, said once)
inline constexpr uint32_t kMobySlots = 4096;

// orig: (host) the words of a moby's record the storage owns (moby_fields.h), in MobyPool's order
inline constexpr uint32_t kMobyNativeWords[] = {0x28, 0x9c, 0xa8};

// orig: (host) the native words, by slot; `bytes` 0: none open, every access in EE memory
struct MobyPool {
    uint32_t lo = 0, bytes = 0;  // the array's place (EE address) and size
    uint32_t next[kMobySlots];   // +0x28
    uint32_t stamp[kMobySlots];  // +0x9c
    uint32_t key[kMobySlots];    // +0xa8
};
extern MobyPool g_moby_pool;
extern bool g_mobys_check;

// orig: (host) the view's write noted (RAC1_MOBYS_CHECK=1): counted when a journal of EE memory is open
void mobys_state_note_write();

// orig: (host) the native words written to their image (nothing when none are open)
void mobys_state_flush();
// orig: (host) the native words taken from EE memory, at the array's place now (native only)
void mobys_state_import();
// orig: (host) the native words written to their image and given back to EE memory
void mobys_state_close();
// orig: (host) the game frame ended: the check made (RAC1_MOBYS_CHECK=1)
void mobys_state_frame_end();
// orig: (host) the game's end: the "[mobys]" summary (native only)
void mobys_state_report();

// orig: (host) the records overlapping `n` bytes at EE `a`: their native words written to the image / taken from it
void mobys_state_flush_range(uint32_t a, uint32_t n);
void mobys_state_ee_written(uint32_t a, uint32_t n);
// orig: (host) `n` bytes at EE `a` overlap the open array
[[gnu::always_inline]] inline bool mobys_state_overlaps(uint32_t a, uint32_t n) {
    const uint32_t size = g_moby_pool.bytes, lo = g_moby_pool.lo;
    return size != 0 && a < lo + size && a + n > lo;
}

// orig: (host) a write of mobys' bytes past the view (a record whole, a plugin's raw store): over the open array it runs in a
// BridgeScope on a current image, and its records are taken back when it ends
class MobysEeWrite {
public:
    MobysEeWrite(uint32_t a, uint32_t n) : a_(a), n_(n) {
        if (__builtin_expect(mobys_state_overlaps(a, n), false)) {
            scope_.emplace();
            mobys_state_flush_range(a, n);
        }
    }
    ~MobysEeWrite() {
        if (scope_) mobys_state_ee_written(a_, n_);
    }
    MobysEeWrite(const MobysEeWrite&) = delete;
    MobysEeWrite& operator=(const MobysEeWrite&) = delete;

private:
    uint32_t a_, n_;
    std::optional<BridgeScope> scope_;
};

// orig: (host) a read of mobys' records whole: over the open array it runs in a BridgeScope on a current image
class MobysEeRead {
public:
    MobysEeRead(uint32_t a, uint32_t n) {
        if (__builtin_expect(mobys_state_overlaps(a, n), false)) {
            scope_.emplace();
            mobys_state_flush_range(a, n);
        }
    }
    MobysEeRead(const MobysEeRead&) = delete;
    MobysEeRead& operator=(const MobysEeRead&) = delete;

private:
    std::optional<BridgeScope> scope_;
};

// orig: (host) the oracle's original side: while one is alive every word is read and written in EE memory (the native ones
// are not written back: an import follows), and an import does nothing
class MobysEeOnly {
public:
    MobysEeOnly();
    ~MobysEeOnly();
    MobysEeOnly(const MobysEeOnly&) = delete;
    MobysEeOnly& operator=(const MobysEeOnly&) = delete;

private:
    uint32_t bytes_;
};

}  // namespace rac1

#endif  // RAC1_GAME_OVL_MOBYS_STATE_H
