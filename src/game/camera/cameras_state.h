#ifndef RAC1_GAME_CAMERA_CAMERAS_STATE_H
#define RAC1_GAME_CAMERA_CAMERAS_STATE_H
// The cameras' storage (cameras.h is their view): RAC1_CAMERAS=native keeps the words listed in cameras_state.cpp's kOwned
// (the cameras' live flags; the view's position, angles and shake 0x166dc0..0x166e00 and the fixed words 0x166e00..0x167020
// that only the view reads and writes, the active camera's
// pointer and the camera's rows among them; the per-frame copy of the
// active camera's record and work block) in a host object, ee (the default) in EE memory, in the level overlay's copy of
// the cameras' objects. In native the EE bytes of the owned words are only an image of the object:
//   - the image's address is the overlay's: each owned block's Veldin address translated as the view translates it, taken
//     at each import (the overlay's place of the words when the object was filled);
//   - written by cameras_state_flush() where something reads or copies EE memory: the RAM hash (RAC1_RAMHASH), the debug
//     menu's state snapshot, a plugin's callback (its inline reads of api->ram), the oracle after each compared port run;
//   - read whole into the object by cameras_state_import() where EE memory was written from outside: every overlay load
//     (a level's, the boot module's: their images carry the words), a state snapshot loaded, the oracle before each run;
//   - read in part by cameras_state_ee_written() after a write the view does not make (a plugin's raw store, the clear of
//     the fixed words when a level or the title loads: CamerasEeWrite);
//   - lent: when the view hands out an owned field's EE address (ee_addr()), its words are written to the image and the
//     view reads and writes them in EE memory until the game frame ends (cameras_state_frame_end()), when they are taken
//     back into the object.
// Every other word of the cameras (the records, the work blocks, the view matrices the drawing passes read) stays in EE memory
// in both modes.
// RAC1_CAMERAS_EE=<veldin lo>-<veldin hi>,... (hex) keeps owned words in EE memory (testing).
// Every flush, import, pull, lend and return runs inside a BridgeScope (the guard counts it apart). In ee each is a no-op.
// With the bridge guard's trap (RAC1_BRIDGE_GUARD=trap) on the owned words, an access to a word lent now passes
// (bridge_guard_lent, guard.h): the trap stops on an access to a word while the object owns it.
// RAC1_CAMERAS_CHECK=1 (with native): at each flush, at each game frame's end and at the end the image of the owned words
// is compared with what the last flush (import, pull, return) left in it: a byte changed in between was written by
// something that bypassed the view ("[cameras] differs" lines, the first 20 printed, all counted). The report at the end
// gives the counts.
#include <game/bridge/guard.h>

#include <cstdint>
#include <optional>

namespace rac1 {

// orig: (host) RAC1_CAMERAS=native (cameras_state.cpp)
extern bool g_cameras_native;
// orig: (host) RAC1_CAMERAS=native
[[gnu::always_inline]] inline bool cameras_state_native() { return g_cameras_native; }
// orig: (host) the object written to its EE image (native only)
void cameras_state_flush();
// orig: (host) the object taken from its EE image, at the overlay's place now (native only)
void cameras_state_import();
// orig: (host) `n` bytes at EE `a` were written from outside the view: the owned words there taken into the object
// (native only)
void cameras_state_ee_written(uint32_t a, uint32_t n);
// orig: (host) the game frame ended: the lent words taken back into the object, the check made (native only)
void cameras_state_frame_end();

// orig: (host) `n` bytes at EE `a` overlap the owned words' image (native only)
bool cameras_state_overlaps(uint32_t a, uint32_t n);

// orig: (host) a write the view does not make (a plugin's raw store): over the owned words' image (native only) it runs
// inside a BridgeScope, and its bytes are taken into the object when it ends; elsewhere, and in ee, nothing
class CamerasEeWrite {
public:
    CamerasEeWrite(uint32_t a, uint32_t n) : a_(a), n_(n) {
        if (__builtin_expect(g_cameras_native, false) && cameras_state_overlaps(a, n)) scope_.emplace();
    }
    ~CamerasEeWrite() {
        if (scope_) cameras_state_ee_written(a_, n_);
    }
    CamerasEeWrite(const CamerasEeWrite&) = delete;
    CamerasEeWrite& operator=(const CamerasEeWrite&) = delete;

private:
    uint32_t a_, n_;
    std::optional<BridgeScope> scope_;
};

// orig: (host) the oracle's original side: while one is alive the view reads and writes EE memory in both modes (the
// interpreter runs the original's code on EE memory; a host hook it calls must see the same bytes)
class CamerasEeOnly {
public:
    CamerasEeOnly();
    ~CamerasEeOnly();
    CamerasEeOnly(const CamerasEeOnly&) = delete;
    CamerasEeOnly& operator=(const CamerasEeOnly&) = delete;

private:
    bool was_;
};

// orig: (host) the game's end: the "[cameras]" summary (native only): flushes, imports, pulls, lends, the check's
// differences
void cameras_state_report();

}  // namespace rac1

#endif  // RAC1_GAME_CAMERA_CAMERAS_STATE_H
