// The threads' stacks on the Wii U: see wiiu_stacks.h.
#include "wiiu_stacks.h"

#include "wiiu_heap.h"

#include <coreinit/core.h>
#include <coreinit/kernel.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/thread.h>

#include <rac/platform/platform.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

// void wiiu_call_on_stack(void (*fn)(void*) /* r3 */, void* arg /* r4 */, void* top /* r5: 16-byte aligned */)
// fn's frames below `top`; the back chain goes on into the caller's own stack
__asm__(
    "    .text\n"
    "    .p2align 2\n"
    "    .globl wiiu_call_on_stack\n"
    "    .type wiiu_call_on_stack, @function\n"
    "wiiu_call_on_stack:\n"
    "    mflr 0\n"
    "    stw 0, 4(1)\n"
    "    stwu 1, -32(5)\n"
    "    mr 1, 5\n"
    "    mtctr 3\n"
    "    mr 3, 4\n"
    "    bctrl\n"
    "    lwz 1, 0(1)\n"
    "    lwz 0, 4(1)\n"
    "    mtlr 0\n"
    "    blr\n"
    "    .size wiiu_call_on_stack, .-wiiu_call_on_stack\n");
extern "C" void wiiu_call_on_stack(void (*fn)(void*), void* arg, void* top);

namespace {
constexpr std::uint32_t kPaint = 0xfeedbeefu;
struct Watch {
    const char* name = nullptr;
    std::uint32_t* low = nullptr;
    std::uint32_t words = 0;
    std::uint32_t deepest = 0;  // (words)
};
Watch g_watch[16];
std::mutex g_m;
bool on() {
    static const bool v = std::getenv("RAC1_WIIU_STACKS") != nullptr && std::atoi(std::getenv("RAC1_WIIU_STACKS")) != 0;
    return v;
}
std::uint32_t depth(const Watch& w) {
    std::uint32_t i = 0;
    while (i < w.words && *static_cast<const volatile std::uint32_t*>(w.low + i) == kPaint) ++i;
    return w.words - i;
}
std::uint32_t addr(const void* p) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p)); }
}  // namespace

void wiiu_stack_watch(const char* name, void* low, std::uint32_t bytes) {
    if (std::strcmp(name, "rac1 game thread") == 0) wiiu_heap_own(name);  // (runtime/ee/game_thread.cpp, about to begin it)
    if (!on() || low == nullptr) return;
    const std::uint32_t sp = addr(__builtin_frame_address(0));
    std::uint32_t* const from = reinterpret_cast<std::uint32_t*>((addr(low) + 3u) & ~3u);
    std::uint32_t to = (addr(low) + bytes) & ~3u;
    if (sp > addr(from) && sp <= to) to = (sp - 1024u) & ~3u;
    for (volatile std::uint32_t* p = from; addr(const_cast<std::uint32_t*>(p)) < to; ++p) *p = kPaint;
    std::lock_guard<std::mutex> lg(g_m);
    for (Watch& w : g_watch)
        if (w.low == nullptr || w.low == from) {
            w = {name, from, (addr(low) + bytes - addr(from)) / 4u, 0u};
            return;
        }
}

void wiiu_stack_unwatch(const void* low) {
    if (!on() || low == nullptr) return;
    std::lock_guard<std::mutex> lg(g_m);
    for (Watch& w : g_watch)
        if (w.low != nullptr && addr(w.low) == ((addr(low) + 3u) & ~3u)) {
            std::printf("[stacks] %s ended: %.1f KB of its %.0f used\n", w.name, static_cast<double>(depth(w)) / 256.0, static_cast<double>(w.words) / 256.0);
            w = {};
        }
}

// The game's own frames: the coroutine rac1::ee_thread_run (the engine's rac/ps2/ee_thread.cpp) makes for the PS2 program's main loop. The engine
// asks for 64 MB, addresses alone where a page costs memory once it is touched; here it was 64 MB of the console's memory, a tenth of what
// the game has, and Novalis' last movie found none left (2026-12-29). RAC1_WIIU_GAME_STACK_KB of it (2048), its lowest words marked and looked
// at with the log's lines; how deep it goes: RAC1_WIIU_STACKS=1. (The other threads' code, the renderers', runs on their own.)
constexpr std::uint32_t kEnd = 0xdeadbabeu;  // (as the system marks a stack's end)
extern "C" bool __real__ZN3rac8platform16coroutine_createEj(std::uint32_t bytes);
extern "C" bool __wrap__ZN3rac8platform16coroutine_createEj(std::uint32_t bytes) {
    std::uintptr_t lo = 0, hi = 0;
    if (rac::platform::coroutine_stack(lo, hi)) return true;
    const char* const e = std::getenv("RAC1_WIIU_GAME_STACK_KB");
    const std::uint32_t kb = e != nullptr ? static_cast<std::uint32_t>(std::clamp(std::atoi(e), 256, 65536)) : 2048u;
    if (!__real__ZN3rac8platform16coroutine_createEj(std::min(bytes, kb * 1024u))) return false;
    if (rac::platform::coroutine_stack(lo, hi)) {
        for (std::uint32_t i = 0; i < 64; ++i) reinterpret_cast<std::uint32_t*>(lo)[i] = kEnd;
        wiiu_stack_watch("the game's steps", reinterpret_cast<std::uint32_t*>(lo) + 64, static_cast<std::uint32_t>(hi - lo) - 256u);
    }
    return true;
}

void wiiu_game_stack_check() {
    static bool said = false;
    std::uintptr_t lo = 0, hi = 0;
    if (said || !rac::platform::coroutine_stack(lo, hi)) return;
    for (std::uint32_t i = 0; i < 64 && !said; ++i) said = reinterpret_cast<const volatile std::uint32_t*>(lo)[i] != kEnd;
    if (said) std::printf("[stacks] THE GAME'S STEPS WENT PAST THE END OF THEIR STACK (%u KB): RAC1_WIIU_GAME_STACK_KB\n", static_cast<unsigned>((hi - lo) >> 10));
}

void wiiu_stacks_log() {
    if (!on()) return;
    char line[400];
    int n = 0, k = 0;
    const std::uint32_t sp = addr(__builtin_frame_address(0));
    std::lock_guard<std::mutex> lg(g_m);
    for (Watch& w : g_watch) {
        if (w.low == nullptr) continue;
        const std::uint32_t d = depth(w);
        w.deepest = std::max(w.deepest, d);
        n += std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n), " %s %.1f of %.0f%s;", w.name, static_cast<double>(w.deepest) / 256.0,
                           static_cast<double>(w.words) / 256.0, w.deepest == w.words ? " (ALL)" : "");
        if (sp > addr(w.low) && sp < addr(w.low + w.words)) {  // (this thread's own: painted again, so that the next line's is what was reached since)
            n += std::snprintf(line + n, sizeof line - static_cast<std::size_t>(n) , " since the last line %.1f;", static_cast<double>(d) / 256.0);
            for (volatile std::uint32_t* p = w.low; addr(const_cast<std::uint32_t*>(p)) < sp - 4096u; ++p) *p = kPaint;
        }
        if (++k % 4 == 0) {  // (the console's log cuts a longer line)
            std::printf("[stacks] the deepest so far, KB of each one's:%s\n", line);
            n = 0;
        }
    }
    if (n != 0) std::printf("[stacks] the deepest so far, KB of each one's:%s\n", line);
}

void wiiu_run_on_large_stack(void (*fn)(void*), void* arg) {
    OSThread* const t = OSGetCurrentThread();
    const char* e = std::getenv("RAC1_WIIU_MAIN_STACK_KB");
    const std::uint32_t kb = e != nullptr ? static_cast<std::uint32_t>(std::clamp(std::atoi(e), 0, 8192)) : 1024u;
    const std::uint32_t bytes = kb * 1024u;
    void* const start = t->stackStart;
    void* const end = t->stackEnd;
    std::uint32_t* const mem = bytes >= 128u * 1024u ? static_cast<std::uint32_t*>(MEMAllocFromDefaultHeapEx(bytes, 64)) : nullptr;
    if (on()) {
        KernelInfo0 k = {};
        __KernelGetInfo0(&k, OSGetCoreId());
        std::printf("[stacks] the system's: %08x-%08x, %08x-%08x, %08x-%08x; its exceptions' %08x-%08x, %08x-%08x, %08x-%08x; the data %08x-%08x\n",
                    addr(k.stackEnd0), addr(k.stackBase0), addr(k.stackEnd1), addr(k.stackBase1), addr(k.stackEnd2), addr(k.stackBase2),
                    addr(k.exceptionStackEnd0), addr(k.exceptionStackBase0), addr(k.exceptionStackEnd1), addr(k.exceptionStackBase1),
                    addr(k.exceptionStackEnd2), addr(k.exceptionStackBase2), addr(k.dataAreaStart), addr(k.dataAreaEnd));
        std::printf("[stacks] the main thread's own: %08x-%08x (%u KB), now at %08x; its frames from here on %s, %u KB at %08x\n", addr(end), addr(start),
                    (addr(start) - addr(end)) >> 10, addr(__builtin_frame_address(0)), mem != nullptr ? "on a stack of their own" : "there", kb, addr(mem));
        wiiu_stack_watch("the system's main", static_cast<std::uint32_t*>(end) + 1, addr(start) - addr(end) - 4u);
    }
    if (mem == nullptr) {
        if (bytes != 0) std::printf("[wiiu] no %u KB for the main thread's stack: on the system's, %u KB\n", kb, (addr(start) - addr(end)) >> 10);
        fn(arg);
        return;
    }
    wiiu_stack_watch("main", mem + 1, bytes - 4u);
    mem[0] = 0xdeadbabeu;  // (as the system marks a stack's end)
    t->stackStart = reinterpret_cast<std::uint8_t*>(mem) + bytes;
    t->stackEnd = mem;
    wiiu_call_on_stack(fn, arg, reinterpret_cast<std::uint8_t*>(mem) + bytes);
    t->stackStart = start;
    t->stackEnd = end;
}
