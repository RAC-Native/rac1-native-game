#ifndef RAC1_GAME_SOUND_SOUND_STATE_H
#define RAC1_GAME_SOUND_SOUND_STATE_H
// The sound block's storage (sound_slots.h is its view): RAC1_SOUND_STATE=native keeps it in a host copy, ee (the default)
// in EE memory at 0x13e550 .. 0x13f2df. In native the EE bytes are only an image of the copy:
//   - written whole by sound_state_flush() where something reads or copies EE memory: the RAM hash (RAC1_RAMHASH), the
//     debug menu's state snapshot, a plugin's callback (its inline reads of api->ram) and after the SDK's sfx_play /
//     sfx_stop, the oracle after each compared port run;
//   - read whole into the copy by sound_state_import() where EE memory was written from outside: the main executable's
//     image loaded (the start, a return to the title), a state snapshot loaded, the oracle before each port run;
//   - read in part by sound_state_ee_written() after a write the game's code does not make through the view: the SDK's
//     raw writes api->sw / sh / sb / swf (SoundEeWrite).
// Every one of these runs inside a BridgeScope (the guard counts it apart). In ee each is a no-op.
// RAC1_SOUND_CHECK=1 (with native): at each flush and at the end the image is compared with what the last flush (or import)
// left in it: a byte changed in between was written by something that bypassed the view and was not pulled ("[sound-state]
// differs" lines, the first 20 printed, all counted); the report at the end gives the count.
#include <game/bridge/guard.h>

#include <cstdint>
#include <optional>

namespace rac1 {

// orig: (host) RAC1_SOUND_STATE=native
bool sound_state_native();
// orig: (host) the host copy written to its EE image (native only)
void sound_state_flush();
// orig: (host) the host copy taken from its EE image (native only)
void sound_state_import();
// orig: (host) `n` bytes at EE `a` were written from outside the view: the part inside the block taken into the host copy
void sound_state_ee_written(uint32_t a, uint32_t n);
// orig: (host) a write the view does not make (a plugin's raw store): inside the block (native only) it runs inside a
// BridgeScope, and its bytes are taken into the host copy when it ends; elsewhere, and in ee, nothing
class SoundEeWrite {
public:
    SoundEeWrite(uint32_t a, uint32_t n) : a_(a), n_(n) {
        if (sound_state_native() && a < 0x0013f2e0u && a + n > 0x0013e550u) scope_.emplace();
    }
    ~SoundEeWrite() {
        if (scope_) sound_state_ee_written(a_, n_);
    }
    SoundEeWrite(const SoundEeWrite&) = delete;
    SoundEeWrite& operator=(const SoundEeWrite&) = delete;

private:
    uint32_t a_, n_;
    std::optional<BridgeScope> scope_;
};

// orig: (host) the game's end: the "[sound-state]" summary (native only): flushes, imports, pulls, accesses outside the
// block, the check's differences
void sound_state_report();

}  // namespace rac1

#endif  // RAC1_GAME_SOUND_SOUND_STATE_H
