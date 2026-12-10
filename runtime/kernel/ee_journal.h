// The journal of EE memory (ee_memory.h ee_journal_begin) ended keeping its writes.
#ifndef RAC1_RUNTIME_KERNEL_EE_JOURNAL_H
#define RAC1_RUNTIME_KERNEL_EE_JOURNAL_H

#include <runtime/kernel/ee_memory.h>

#include <vector>

namespace rac1 {

// A run of EE bytes a journaled stretch of code changed: their address, the bytes before and after.
struct EeByteRun {
    u32 addr = 0;
    std::vector<u8> before, after;
};
// Ends the journal begun by ee_journal_begin keeping what was written: the runs of RAM bytes that changed since begin (and the
// scratchpad's, at 0x70000000 + offset) appended to `out`; returns the number of runs.
size_t ee_journal_commit(std::vector<EeByteRun>& out);

// The frame layer (testing, RAC1_ROLLBACK_PROBE: docs/rollback-state.md section 2): a journal on for whole game frames, the
// rollback's incremental save. From start, the first access through ee_ram_ptr to each RAM page (and the page after it) saves
// the page into this frame's record, as the journal above does; cut, between game frames, hands over the record (the pages
// as they were before the frame, and the scratchpad whole) and begins the next frame's. The journal above may begin and end
// inside a frame as before: its pages are saved here too at their first access. While it is on, the inline accessors take
// the slow path for each page's first access in the frame, so a run with it is slower; the memory the game sees is the same.
// Seen only: accesses through ee_ram_ptr / ee_write on the game frames' thread (the one that last cut; another thread's are counted in
// `foreign`, not saved); not seen: writes through pointers taken earlier (ee_get_ram_base ...), the probe's verify mode
// finds those.
struct EeFrameRecord {
    std::vector<u32> pages;   // RAM pages (4 KB), in first-access order
    std::vector<u8> before;   // their bytes before the frame (4 KB each, in that order)
    std::vector<u8> spr_before;  // the scratchpad before the frame
    u64 foreign = 0;          // accesses from another thread to a page not saved yet (left out)
};
void ee_frame_journal_start();                    // not while the journal above is on; on the game frames' thread
bool ee_frame_journal_cut(EeFrameRecord& out);    // false: not on, or the journal above is on
void ee_frame_journal_stop();
bool ee_frame_journal_on();
u64 ee_frame_journal_barriers();  // the RAM resized while on (ee_session_memory): the frame's record restarted, history broken

}  // namespace rac1

#endif
