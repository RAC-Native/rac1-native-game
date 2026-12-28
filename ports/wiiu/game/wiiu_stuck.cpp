// No frame for RAC1_WIIU_STUCK seconds: every thread of the program on the log, once - its state, its registers, what it waits for and the
// return addresses up its stack - and how far the GPU is. A console that stops says nothing else: twice a frozen game (Daino's Arena, the
// pause menu and the vendor open) left a log that just ended. It costs one wake a second.
#include "wiiu_stuck.h"

#include "wiiu_exit_guard.h"

#include <coreinit/debug.h>
#include <coreinit/fastmutex.h>
#include <coreinit/memorymap.h>
#include <coreinit/mutex.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <gx2/event.h>
#include <whb/log.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

std::uint32_t wiiu_gfx_frames();       // wiiu_gfx.cpp: the frames drawn so far
bool wiiu_gfx_is_foreground();

namespace {
OSThread g_thread __attribute__((aligned(16)));
alignas(16) unsigned char g_stack[32 * 1024];
std::atomic<bool> g_over{false};

bool valid(std::uint32_t a) {
    static const bool asks = OSIsAddressValid(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(g_stack)));  // (Cemu has not that call: no to every address)
    return asks ? OSIsAddressValid(a) : a < 0x50000000u;
}
bool good(std::uint32_t a, std::uint32_t bytes) {
    // (Aroma's plugins and their stacks, from 0x80000000, are among the valid ones: its memory module answers for them)
    return (a & 3u) == 0 && a >= 0x01000000u && valid(a) && valid(a + bytes - 1u);
}
std::uint32_t addr(const void* p) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p)); }
void out_log(const char* s) {
    OSReport("%s\n", s);
    WHBLogPrint(s);
}
void (*g_out)(const char*) = out_log;
void out(const char* s) { g_out(s); }

// a thread not running now, or suspended: its context is the one it stopped with
void tell(const OSThread* t) {
    char line[640];
    const std::uint32_t sp = t->context.gpr[1];
    int n = std::snprintf(line, sizeof line, "[stuck] %08x %s: state %u, suspended %d, priority %d (%d), cores %u, pc %08x lr %08x sp %08x (%08x-%08x)",
                          addr(t), good(addr(t->name) & ~3u, 4u) ? t->name : "?", static_cast<unsigned>(t->state), static_cast<int>(t->suspendCounter), static_cast<int>(t->priority),
                          static_cast<int>(t->basePriority), static_cast<unsigned>(t->attr) & 7u, t->context.srr0, t->context.lr, sp, addr(t->stackEnd), addr(t->stackStart));
    const auto more = [&](const char* f, std::uint32_t a, std::uint32_t b) {
        if (n < static_cast<int>(sizeof line) - 48) n += std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n), f, a, b);
    };
    if (good(addr(t->mutex), sizeof(OSMutex))) more(", waits for the mutex %08x of %08x", addr(t->mutex), addr(t->mutex->owner));
    if (good(addr(t->fastMutex), sizeof(OSFastMutex)))  // (the word at 0x1c: its owner, the lowest bit set when others wait)
        more(", waits for the fast mutex %08x of %08x", addr(t->fastMutex), reinterpret_cast<const std::uint32_t*>(t->fastMutex)[7]);
    if (good(addr(t->joinQueue.head), sizeof(OSThread))) more(", %08x waits for its end", addr(t->joinQueue.head), 0);
    more("; from", 0, 0);
    std::uint32_t fp = sp;
    for (int i = 0; i < 24 && good(fp, 8u); ++i) {
        const std::uint32_t* f = reinterpret_cast<const std::uint32_t*>(fp);
        if (i != 0) more(" %08x", f[1], 0);
        if (f[0] <= fp) break;
        fp = f[0];
    }
    out(line);
}

// the functions a thread is in, by the system's names (its libraries', the plugins' and the program's own)
void tell_names(const OSThread* t) {
    char line[640], name[96];
    int n = std::snprintf(line, sizeof line, "[stuck] %08x %s is in", addr(t), good(addr(t->name) & ~3u, 4u) ? t->name : "?");
    const auto more = [&](std::uint32_t a) {
        if (a < 0x00800000u || n >= static_cast<int>(sizeof line) - 120) return;
        name[0] = 0;
        const std::uint32_t from = OSGetSymbolName(a, name, sizeof name);
        name[sizeof name - 1] = 0;
        n += std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n), " %s+%x", name[0] != 0 ? name : "?", from != 0 ? a - from : a);
    };
    more(t->context.srr0);
    more(t->context.lr);
    std::uint32_t fp = t->context.gpr[1];
    for (int i = 0; i < 12 && good(fp, 8u); ++i) {
        const std::uint32_t* f = reinterpret_cast<const std::uint32_t*>(fp);
        if (i != 0) more(f[1]);
        if (f[0] <= fp) break;
        fp = f[0];
    }
    out(line);
}

void tell_threads(int parts) {
    char line[160];
    // the active threads, a list both ways from this one (not locked: a stopped game makes and ends none)
    const OSThread* const self = OSGetCurrentThread();
    const OSThread* all[48];
    int n = 0;
    const auto is = [](const OSThread* t) { return good(addr(t), sizeof(OSThread)) && t->tag == OS_THREAD_TAG; };
    for (const OSThread* t = self->activeLink.prev; n < 24 && is(t); t = t->activeLink.prev) all[n++] = t;
    for (const OSThread* t = self->activeLink.next; n < 48 && is(t); t = t->activeLink.next) all[n++] = t;
    if ((parts & kStuckStopped) != 0)
        for (int i = 0; i < n; ++i)
            if (all[i]->state != OS_THREAD_STATE_RUNNING) tell(all[i]);
    // those on a core now: stopped for the look (last: one that cannot be stopped keeps this thread, and the rest is told)
    for (int i = 0; (parts & kStuckRunning) != 0 && i < n; ++i)
        if (all[i]->state == OS_THREAD_STATE_RUNNING) {
            std::snprintf(line, sizeof line, "[stuck] %08x runs (%s)", addr(all[i]), good(addr(all[i]->name) & ~3u, 4u) ? all[i]->name : "?");
            out(line);
            OSThread* const t = const_cast<OSThread*>(all[i]);
            OSSuspendThread(t);
            tell(t);
            OSResumeThread(t);
        }
    if ((parts & kStuckNames) != 0)
        for (int i = 0; i < n; ++i) tell_names(all[i]);
}
void tell_all(unsigned seconds) {
    char line[160];
    std::snprintf(line, sizeof line, "[stuck] no frame for %u s (the last: %u); the GPU: %llu submitted, %llu done", seconds, wiiu_gfx_frames(),
                  static_cast<unsigned long long>(GX2GetLastSubmittedTimeStamp()), static_cast<unsigned long long>(GX2GetRetiredTimeStamp()));
    out(line);
    tell_threads(kStuckStopped | kStuckRunning);
    out("[stuck] all told");
}

int stuck_main(int limit, const char**) {
    std::uint32_t last = 0, still = 0, told = 0;
    for (;;) {
        OSSleepTicks(OSSecondsToTicks(1));
        if (g_over.load(std::memory_order_relaxed)) return 0;
        const std::uint32_t f = wiiu_gfx_frames();
        if (f != last || !wiiu_gfx_is_foreground()) {
            if (told != 0 && f != last) {
                char line[96];
                std::snprintf(line, sizeof line, "[stuck] frames again, after %u s", still);
                out(line);
            }
            last = f;
            still = told = 0;
            continue;
        }
        ++still;
        static const int restart = std::getenv("RAC1_WIIU_STUCK_RESTART") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_STUCK_RESTART")) : 0;
        if (restart > 0 && still == static_cast<std::uint32_t>(restart)) wiiu_restart("no frame for too long: the console restarted");  // (a test run nobody is there for)
        if (still == static_cast<std::uint32_t>(limit) || still == static_cast<std::uint32_t>(limit) + 12u) {
            told = 1;
            tell_all(still);
        }
    }
}
}  // namespace

void wiiu_stuck_start() {
    const char* e = std::getenv("RAC1_WIIU_STUCK");
    const int limit = e != nullptr ? std::atoi(e) : 6;
    if (limit <= 0) return;
    // (above every thread of the program, on any core: one that spins does not keep it from running)
    if (!OSCreateThread(&g_thread, stuck_main, limit, nullptr, g_stack + sizeof g_stack, sizeof g_stack, 3, OS_THREAD_ATTRIB_AFFINITY_ANY)) return;
    OSSetThreadName(&g_thread, "rac1 stuck");
    OSResumeThread(&g_thread);
}
void wiiu_stuck_tell(void (*to)(const char*), int parts) {
    g_out = to;
    tell_threads(parts);
    g_out = out_log;
}
void wiiu_stuck_stop() { g_over.store(true, std::memory_order_relaxed); }
