// malloc's memory in two parts (wiiu_heap.cpp): what is in use and what is left of it
#pragma once
#include <cstdint>

struct WiiuHeap {
    std::uint32_t arena_peak;  // largest small heap extent plus simultaneous large allocations
    std::uint32_t small_used, small_free;  // the small blocks' heap: the bytes in use, and those free between its blocks
    std::uint32_t small_end;               // its end (malloc's break)
    std::uint32_t big_used, big_blocks;    // the large blocks: their bytes and number,
    std::uint32_t big_most;                // the most bytes they ever were,
    std::uint32_t big_free, big_largest;   // the bytes free between them and the largest piece of those
    std::uint32_t gap;                     // the bytes between the two parts, whoever's comes first
    std::uint32_t left() const { return small_free + big_free + gap; }
};
WiiuHeap wiiu_heap();
// (testing, RAC1_WIIU_MEM_PROBE=1) its count of the small blocks against malloc's own walk through them, on the log: the walk holds the
// interrupts off for milliseconds
void wiiu_heap_verify();
// The thread of this name, made and not begun yet, keeps the small blocks it frees for itself: the game's (wiiu_stacks.cpp). `name` stays there
void wiiu_heap_own(const char* name);
// The same in a line of text (for the logs and the screen of a failed allocation)
void wiiu_heap_line(char* out, std::uint32_t size);
// (testing, RAC1_WIIU_HEAP_LOG=1) every block by its size, on the log
void wiiu_heap_log();
// (testing, RAC1_WIIU_HEAP_CHECK=1; 2: new blocks filled with 0xcd too) a tail behind every block from here on, freed ones filled with 0xdd;
// then, once a frame, all of them looked at: what was written past a block's end or after it was freed, with who asked for the block
void wiiu_heap_check_start(int mode);
void wiiu_heap_check(const char* where);
// (testing, with the check on) every block in use by who asked for it - six return addresses -, the most bytes first (tools/heap_who.py names them)
void wiiu_heap_who(const char* where);
// True when malloc's memory leaves [from, to) alone (the EE's RAM at its fixed place, wiiu_ee_map.cpp)
bool wiiu_heap_leaves(std::uint32_t from, std::uint32_t to);
