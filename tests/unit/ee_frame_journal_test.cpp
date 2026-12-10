// tests/unit/ee_frame_journal_test.cpp - the EE memory journal's frame layer (runtime/kernel/ee_journal.h,
// ee_frame_journal_*; docs/rollback-state.md section 2): what a frame's record holds, with the renderer's journal begun
// and ended inside a frame, reads, another thread, and the inline paths after it stops. No disc, no game code.
#include <runtime/kernel/ee_journal.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

using namespace rac1;

// (rac1_runtime's bridge guard names the game's overlay translation; it is off here, RAC1_BRIDGE_GUARD unset, and never
// calls them: these stand in for the game's library, which this test does not link)
namespace rac1 {
uint32_t g_ovl_gen = 0;
int ovl_reloc_level() { return 0; }
uint32_t ovl_xlate_data(uint32_t veldin) { return veldin; }
}  // namespace rac1

namespace {
int g_failures = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); \
            ++g_failures;                                                     \
        }                                                                     \
    } while (0)

bool has(const EeFrameRecord& r, u32 addr) { return std::find(r.pages.begin(), r.pages.end(), addr >> 12) != r.pages.end(); }

// the record's saved word at addr (its bytes before the frame)
u32 before(const EeFrameRecord& r, u32 addr) {
    const auto it = std::find(r.pages.begin(), r.pages.end(), addr >> 12);
    if (it == r.pages.end()) return 0xdeadbeefu;
    u32 v;
    std::memcpy(&v, r.before.data() + static_cast<size_t>(it - r.pages.begin()) * 4096 + (addr & 0xfff), 4);
    return v;
}
}  // namespace

int main() {
    init_memory();
    constexpr u32 A = 0x00400010u, B = 0x00500020u, C = 0x00600000u, D = 0x00700000u, R = 0x00800000u;
    ee_write<u32>(A, 1);
    ee_write<u32>(B, 2);
    ee_write<u32>(C, 3);
    ee_write<u32>(D, 4);
    ee_write<u32>(0x70000100u, 0x55);

    // a frame: a write, a read, a write through a pointer, the renderer's journal inside it
    ee_frame_journal_start();
    CHECK(ee_frame_journal_on());
    ee_write<u32>(A, 10);
    CHECK(ee_read<u32>(R) == 0);  // (a read: not saved)
    *static_cast<u32*>(ee_ram_ptr(D)) = 40;
    ee_write<u32>(0x70000100u, 0x66);
    ee_journal_begin();  // (the renderer's shadow run: its writes put back at its end)
    ee_write<u32>(A, 11);
    ee_write<u32>(B, 20);
    CHECK(ee_journal_restore() >= 2);
    CHECK(ee_read<u32>(A) == 10 && ee_read<u32>(B) == 2);  // (the shadow run's writes gone)
    ee_write<u32>(C, 30);  // (after it: the frame layer still on)
    EeFrameRecord r;
    CHECK(ee_frame_journal_cut(r));
    CHECK(has(r, A) && before(r, A) == 1);
    CHECK(has(r, B) && before(r, B) == 2);  // (saved at the shadow run's first access: as before the frame)
    CHECK(has(r, C) && before(r, C) == 3);
    CHECK(has(r, D) && before(r, D) == 4);
    CHECK(has(r, D + 0x1000));  // (a pointer may run on: the page after it too)
    CHECK(!has(r, R));
    CHECK(r.before.size() == r.pages.size() * 4096);
    u32 spr;
    std::memcpy(&spr, r.spr_before.data() + 0x100, 4);
    CHECK(r.spr_before.size() == 0x4000 && spr == 0x55);
    CHECK(r.foreign == 0);

    // the record puts the frame back
    for (size_t i = 0; i < r.pages.size(); ++i)
        std::memcpy(ee_get_ram_base() + static_cast<size_t>(r.pages[i]) * 4096, r.before.data() + i * 4096, 4096);
    std::memcpy(ee_get_scratchpad_base(), r.spr_before.data(), r.spr_before.size());
    CHECK(ee_read<u32>(A) == 1 && ee_read<u32>(B) == 2 && ee_read<u32>(C) == 3 && ee_read<u32>(D) == 4);
    CHECK(ee_read<u32>(0x70000100u) == 0x55);

    // the next frame: a new record, from the memory as it is now (the load above wrote around the journal: as it was)
    ee_write<u32>(A, 100);
    std::thread([] { ee_write<u32>(B, 200); }).join();  // (another thread: counted, not saved)
    EeFrameRecord r2;
    CHECK(ee_frame_journal_cut(r2));
    CHECK(has(r2, A) && before(r2, A) == 1 && !has(r2, C));
    CHECK(!has(r2, B) && r2.foreign >= 1);

    // not while the renderer's journal is on
    ee_journal_begin();
    EeFrameRecord r3;
    CHECK(!ee_frame_journal_cut(r3));
    ee_journal_restore();

    // stopped: no record, the inline paths as before
    ee_frame_journal_stop();
    CHECK(!ee_frame_journal_on());
    ee_write<u32>(C, 7);
    CHECK(ee_read<u32>(C) == 7);
    CHECK(!ee_frame_journal_cut(r3));

    shutdown_memory();
    if (g_failures == 0) std::printf("ee_frame_journal_test: ok\n");
    return g_failures == 0 ? 0 : 1;
}
