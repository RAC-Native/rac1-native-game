// wiiu_three.cpp: a short piece of the game thread's work done in three parts at once, one on each core.
//
// Made for a room's drawing (players.cpp): every moby's record is copied before it and compared after it, 320 KB on Kerwan. What that waits
// for is the memory (a line outside the caches costs ~134 cycles, read in order), each core asks for its lines by itself, and in a room the
// two other cores have nothing to do for three quarters of the time.
#include "wiiu_three.h"

#include <coreinit/atomic.h>
#include <coreinit/semaphore.h>
#include <coreinit/time.h>
#include <game/render/mrp_chain.h>
#include <platform/pinned_thread.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace {
constexpr int kGameCore = 2;
struct Side {
    rac1::PinnedThread thread;
    OSSemaphore go;
    std::atomic<bool> done{true};
};
Side* g_sides = nullptr;  // (two of them; never destroyed: a thread asleep would be waited for for ever)
bool g_apart = false;     // (both threads run)
bool g_aside = false;     // (their parts begun and not waited for yet)
void (*g_part)(void*, int) = nullptr;
void* g_with = nullptr;
// (the work in pieces: those nobody took yet, the first one's number and, in the high half, the number past the last)
volatile uint32_t g_left = 0;
bool g_in_pieces = false;
void (*g_piece)(void*, int, int) = nullptr;
void* g_piece_with = nullptr;
void take_pieces(void*, int core) {
    for (;;) {
        const uint32_t was = g_left, from = was & 0xffffu, to = was >> 16;
        if (from >= to) return;
        if (OSCompareAndSwapAtomic(&g_left, was, core == 1 ? was - 0x10000u : was + 1u)) g_piece(g_piece_with, static_cast<int>(core == 1 ? to - 1 : from), core);
    }
}

void start() {
    g_sides = new Side[2];
    if (const char* e = std::getenv("RAC1_WIIU_THREE"); e != nullptr && e[0] == '0') return;  // (testing: all of it on this core)
    g_apart = true;
    for (int k = 0; k < 2; ++k) {
        Side& s = g_sides[k];
        OSInitSemaphore(&s.go, 0);
        // (above the other threads of its core, at 16: a part takes a few tenths of a millisecond, and the game waits for it)
        g_apart = s.thread.start((kGameCore + 1 + k) % 3, 12, "rac1 a third", [&s, k] {
            for (;;) {
                OSWaitSemaphore(&s.go);
                if (g_part == nullptr) return;
                g_part(g_with, k + 1);
                s.done.store(true, std::memory_order_release);
            }
        }, 64u * 1024u) && g_apart;
    }
    if (!g_apart) std::printf("[wiiu] no thread for the work in three parts: all of it on this core\n");
}
void begin(void (*part)(void* with, int third), void* with, int sides = 3) {
    g_part = part;
    g_with = with;
    for (int k = 0; k < 2; ++k) {
        if ((sides >> k & 1) == 0) continue;
        g_sides[k].done.store(false, std::memory_order_release);
        OSSignalSemaphore(&g_sides[k].go);
    }
    g_aside = true;
}

// (the stream: the pieces given so far and those taken, from its opening on; a core with none to take waits a moment for the next - the game's thread gives
// them faster than one is done - and then sleeps, its other threads waiting too, until it is woken by who gives)
struct Given {
    void (*piece)(void*, int, int);
    void* with;
    int which;
};
constexpr uint32_t kGiven = 256;  // (past them: done by who gives)
Given g_given[kGiven];
volatile uint32_t g_given_n = 0, g_taken_n = 0;
volatile bool g_giving = false;
bool g_streaming = false;
int g_stream_sides = 0;
volatile uint32_t g_asleep[2] = {0, 0};
bool take_given(int core) {
    for (;;) {
        const uint32_t i = g_taken_n;
        if (i >= __atomic_load_n(&g_given_n, __ATOMIC_ACQUIRE)) return false;
        if (!OSCompareAndSwapAtomic(&g_taken_n, i, i + 1u)) continue;
        const Given& g = g_given[i];
        g.piece(g.with, g.which, core);
        return true;
    }
}
// (the first core reads the frame's chain in the same time, which a picture waits for, and its thread here is above that: nothing taken there meanwhile,
// however the stream began. The second core and the game's thread have those pieces)
bool chain_first(int core) { return core == 1 && rac1::mrp_chain_busy(); }
void stream_part(void*, int core) {
    volatile uint32_t& asleep = g_asleep[core - 1];
    const OSTick moment = static_cast<OSTick>(OSMicrosecondsToTicks(20));
    const auto more = [core] { return g_taken_n < g_given_n && !chain_first(core); };
    for (;;) {
        if (more() && take_given(core)) continue;
        if (!chain_first(core)) {
            const OSTick from = OSGetSystemTick();
            while (g_giving && !more() && OSGetSystemTick() - from < moment) {}
        }
        if (more()) continue;
        if (!g_giving) {
            __sync_synchronize();
            if (more()) continue;
            return;
        }
        asleep = 1;
        __sync_synchronize();
        // (given in between: awake again, unless the one who gave has seen it asleep - then its signal is on the way)
        if ((more() || !g_giving) && OSCompareAndSwapAtomic(&asleep, 1, 0)) continue;
        OSWaitSemaphore(&g_sides[core - 1].go);
    }
}
void wake() {
    __sync_synchronize();
    for (int k = 0; k < 2; ++k) {
        if (g_giving && chain_first(k + 1)) continue;  // (the next piece's giving, or the last's)
        if (g_asleep[k] != 0 && OSCompareAndSwapAtomic(&g_asleep[k], 1, 0)) OSSignalSemaphore(&g_sides[k].go);
    }
}

Side* g_later = nullptr;  // (one; the same)
bool g_later_runs = false;
void (*g_work)(void*) = nullptr;
void* g_work_with = nullptr;
}  // namespace

extern "C" void rac1_wiiu_aside_wait() {
    if (!g_aside) return;
    if (g_streaming) {
        rac1_wiiu_given_all();
        while (take_given(0)) {}
        g_streaming = false;
    }
    if (g_in_pieces) take_pieces(nullptr, 0);  // (what the two others have not come to yet)
    g_in_pieces = false;
    for (int k = 0; k < 2; ++k)
        while (!g_sides[k].done.load(std::memory_order_acquire)) {}
    g_aside = false;
}

extern "C" void rac1_wiiu_pieces(void (*piece)(void* with, int which, int core), void* with, int pieces) { rac1_wiiu_pieces_on(piece, with, pieces, 3); }

extern "C" void rac1_wiiu_pieces_on(void (*piece)(void* with, int which, int core), void* with, int pieces, int sides) {
    if (g_sides == nullptr) start();
    rac1_wiiu_aside_wait();
    g_piece = piece;
    g_piece_with = with;
    g_left = static_cast<uint32_t>(pieces) << 16;
    if (!g_apart) return take_pieces(nullptr, 0);
    g_in_pieces = true;
    begin(take_pieces, nullptr, sides);
}

extern "C" void rac1_wiiu_stream(int sides) {
    if (g_sides == nullptr) start();
    if (!g_streaming) {
        rac1_wiiu_aside_wait();
        g_given_n = g_taken_n = 0;
        g_giving = true;
        g_streaming = true;
        g_stream_sides = 0;
    }
    const int more = sides & ~g_stream_sides;
    g_stream_sides |= more;
    if (g_apart && more != 0) begin(stream_part, nullptr, more);
}
extern "C" void rac1_wiiu_give(void (*piece)(void* with, int which, int core), void* with, int which, int count) {
    if (!g_streaming) rac1_wiiu_stream(g_stream_sides);
    if (!g_apart || g_given_n + static_cast<uint32_t>(count) > kGiven) {
        for (int i = 0; i < count; ++i) piece(with, which + i, 0);
        return;
    }
    const uint32_t n = g_given_n;
    for (int i = 0; i < count; ++i) g_given[n + static_cast<uint32_t>(i)] = {piece, with, which + i};
    __atomic_store_n(&g_given_n, n + static_cast<uint32_t>(count), __ATOMIC_RELEASE);
    wake();
}
extern "C" void rac1_wiiu_given_all() {
    if (!g_streaming || !g_giving) return;
    g_giving = false;
    if (g_apart) wake();
}

extern "C" void rac1_wiiu_aside(void (*part)(void* with, int third), void* with) {
    if (g_sides == nullptr) start();
    rac1_wiiu_aside_wait();
    if (g_apart) return begin(part, with);
    part(with, 1);
    part(with, 2);
}

extern "C" void rac1_wiiu_in_three(void (*part)(void* with, int third), void* with) {
    if (g_sides == nullptr) start();
    rac1_wiiu_aside_wait();
    if (g_apart) begin(part, with);
    part(with, 0);
    if (g_apart) return rac1_wiiu_aside_wait();
    part(with, 1);
    part(with, 2);
}

extern "C" bool rac1_wiiu_later_done() { return g_later == nullptr || g_later->done.load(std::memory_order_acquire); }

extern "C" void rac1_wiiu_later_wait() {
    while (!rac1_wiiu_later_done()) OSSleepTicks(OSMicrosecondsToTicks(100));
}

extern "C" void rac1_wiiu_later(void (*work)(void* with), void* with) {
    if (g_later == nullptr) {
        g_later = new Side;
        OSInitSemaphore(&g_later->go, 0);
        g_later_runs = g_later->thread.start(0, 24, "rac1 later", [] {
            for (;;) {
                OSWaitSemaphore(&g_later->go);
                if (g_work == nullptr) return;
                g_work(g_work_with);
                g_later->done.store(true, std::memory_order_release);
            }
        }, 64u * 1024u);
        if (!g_later_runs) std::printf("[wiiu] no thread for the work beside the game: done at once\n");
    }
    if (!g_later_runs) return work(with);
    rac1_wiiu_later_wait();
    g_work = work;
    g_work_with = with;
    g_later->done.store(false, std::memory_order_release);
    OSSignalSemaphore(&g_later->go);
}

void rac1_wiiu_in_three_end() {
    if (g_later != nullptr && g_later->thread.joinable()) {
        rac1_wiiu_later_wait();
        g_work = nullptr;
        OSSignalSemaphore(&g_later->go);
        g_later->thread.join();
        g_later_runs = false;
    }
    if (g_sides == nullptr) return;
    rac1_wiiu_aside_wait();
    g_part = nullptr;
    for (int k = 0; k < 2; ++k)
        if (g_sides[k].thread.joinable()) {
            OSSignalSemaphore(&g_sides[k].go);
            g_sides[k].thread.join();
        }
    g_apart = false;
}
