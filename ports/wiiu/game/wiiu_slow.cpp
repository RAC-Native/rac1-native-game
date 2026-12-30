// 2026-12-29, a game joined from the console: from one moment to the next each step took half a second and more, until the program's end. The
// game had no more to do than before. What its thread waits for in a step - a lock, another core's share of the work - comes within
// millionths of a second; from then on the thread had its core back only at the next multiple of 1,000,000 ticks of the clock (16.09 ms),
// twenty to seventy times a step. So had every other thread of core 2, those that only sleep too; the two other cores were as ever.
//
// A thread of that core sleeps a quarter of a second at a time and looks at how late it wakes: a few hundredths of a millisecond, whatever the
// game does (it is above the others). Late three times running, what may help is tried, one thing at a time, until it wakes in time again; and
// all of it is told in slow.txt, beside the game on the SD card. It costs four wakes a second.
// (Seen once; the cause is not known: NETWORK.md, Open.)
#include "wiiu_slow.h"

#include "wiiu_exit_guard.h"

#include <game/net/net_play.h>
#include <game/ovl/ovl_common.h>

#include <coreinit/interrupts.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <vpad/input.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

bool rac1_wiiu_last_vpad(VPADStatus* out);  // wiiu_input.cpp: the GamePad's last sample, without a read
bool wiiu_gfx_is_foreground();              // wiiu_gfx.cpp
std::uint32_t wiiu_gfx_frames();            // (the frames drawn so far)

namespace {
using u32 = std::uint32_t;
constexpr u32 kMs = 62156;      // ticks
constexpr double kLate = 3.0;   // ms (in play: 0.01 to 0.3)
OSThread g_clock __attribute__((aligned(16))), g_awake __attribute__((aligned(16)));
alignas(16) unsigned char g_clock_stack[32 * 1024], g_awake_stack[8 * 1024];
OSTime g_start = 0;
std::atomic<bool> g_over{false}, g_hold{false};
int g_fake = 0, g_tried = 0;  // (testing, RAC1_WIIU_SLOW_FAKE=<seconds>:<what puts it right, 1 to 3; 4: nothing>)

u32 tb() { return static_cast<u32>(OSGetSystemTick()); }
double late(u32 ms) {  // how late a sleep of so many milliseconds ends
    const u32 t0 = tb();
    OSSleepTicks(static_cast<OSTime>(ms) * kMs);
    return static_cast<double>(tb() - t0) / kMs - ms + (g_fake != 0 && g_tried != g_fake ? 9.0 : 0.0);
}
double lates() {
    double sum = 0.0;
    for (int i = 0; i < 8; ++i) sum += late(1);
    return sum / 8.0;
}
void note(const char* format, ...) {
    char s[400];
    va_list a;
    va_start(a, format);
    std::vsnprintf(s, sizeof s, format, a);
    va_end(a);
    std::printf("[slow] %s\n", s);
    if (std::FILE* f = std::fopen("slow.txt", "a"); f != nullptr) {
        std::fseek(f, 0, SEEK_END);
        if (std::ftell(f) < 64 * 1024) std::fprintf(f, "%s\n", s);
        std::fclose(f);
    }
}

// ---- what may help
int awake_main(int, const char**) {
    while (g_hold.load(std::memory_order_relaxed) && !g_over.load(std::memory_order_relaxed)) {
        if (!wiiu_gfx_is_foreground()) OSSleepTicks(16 * kMs);  // (the HOME menu's turn)
        else
            for (int i = 0; i < 256; ++i) __asm__ volatile("nop");
    }
    return 0;
}
bool awake(bool on) {  // 1: under all its other threads one that never rests: the core is never without work
    if (!on) {
        g_hold = false;
        int rc = 0;
        OSJoinThread(&g_awake, &rc);
        return true;
    }
    g_hold = true;
    if (!OSCreateThread(&g_awake, awake_main, 0, nullptr, g_awake_stack + sizeof g_awake_stack, sizeof g_awake_stack, 31, OS_THREAD_ATTRIB_AFFINITY_CPU2)) return g_hold = false;
    OSSetThreadName(&g_awake, "rac1 awake");
    OSResumeThread(&g_awake);
    return true;
}
bool ints(bool on) {  // 2
    if (on) OSEnableInterrupts();
    return true;
}
OSThread* game_thread() {
    const auto is = [](const OSThread* t) {
        const auto a = reinterpret_cast<std::uintptr_t>(t);
        return (a & 3u) == 0 && a >= 0x01000000u && a < 0xf0000000u && t->tag == OS_THREAD_TAG;
    };
    const auto named = [](const OSThread* t) { return t->name != nullptr && std::strcmp(t->name, "rac1 game thread") == 0; };
    OSThread* const self = OSGetCurrentThread();
    int n = 0;
    for (OSThread* t = self->activeLink.prev; n < 48 && is(t); t = t->activeLink.prev, ++n)
        if (named(t)) return t;
    for (OSThread* t = self->activeLink.next; n < 96 && is(t); t = t->activeLink.next, ++n)
        if (named(t)) return t;
    return nullptr;
}
bool elsewhere(bool on) {  // 3
    OSThread* const t = game_thread();
    return t != nullptr && OSSetThreadAffinity(t, on ? OS_THREAD_ATTRIB_AFFINITY_CPU0 : OS_THREAD_ATTRIB_AFFINITY_CPU2);
}
struct Way {
    const char* what;
    bool (*set)(bool on);
};
constexpr Way kWays[] = {{"a thread that never rests on core 2", awake}, {"core 2's interrupts let in again", ints}, {"the game's thread on core 0", elsewhere}};
constexpr int kWayN = static_cast<int>(sizeof kWays / sizeof kWays[0]);
bool g_on[kWayN] = {};

// RAC1_WIIU_AWAKE: the first way before there is a need of it, 1 from the start to the end, 2 while in an online game
int g_first = 0;
bool g_chosen = false;  // (on by this choice)
void choose() {
    if (g_first == 0 || (g_on[0] && !g_chosen)) return;
    const bool want = g_first == 1 || rac1::mp::net_play_active();
    if (want == g_on[0]) return;
    g_on[0] = g_chosen = awake(want) && want;
    std::printf("[slow] a thread that never rests on core 2: %s\n", g_on[0] ? "on" : "off");
}

void put_right() {
    OSCalendarTime c{};
    OSTicksToCalendarTime(OSGetTime(), &c);
    VPADStatus v{};
    const bool pad = rac1_wiiu_last_vpad(&v);
    note("%04d-%02d-%02d %02d:%02d:%02d, level %u, %u s after the start: core 2 wakes its threads %.1f ms late; the GamePad %s, its battery %02x", c.tm_year, c.tm_mon + 1, c.tm_mday, c.tm_hour, c.tm_min, c.tm_sec,
         rac1::lwu(0x0015ed84), static_cast<unsigned>(OSTicksToSeconds(OSGetSystemTime() - g_start)), lates(), pad ? "there" : "not there", v.battery);
    for (int i = 0; i < kWayN; ++i) {
        if (g_on[i]) continue;
        g_tried = i + 1;
        const u32 f0 = wiiu_gfx_frames();
        if (!kWays[i].set(true)) {
            note("  %s: not to be had", kWays[i].what);
            continue;
        }
        OSSleepTicks((kWays[i].set == elsewhere ? 2000 : 50) * kMs);
        bool right;
        if (kWays[i].set == elsewhere) {  // (core 2 as it was: the game no more on it)
            const u32 frames = wiiu_gfx_frames() - f0;
            right = frames > 30;
            note("  %s: %u pictures in 2 s%s", kWays[i].what, frames, right ? ": put right" : "");
        } else {
            const double now = lates();
            right = now < kLate;
            note("  %s: %.1f ms late%s", kWays[i].what, now, right ? ": put right" : "");
        }
        if (right) {
            g_on[i] = true;
            return;
        }
        kWays[i].set(false);
    }
    note("  nothing helped");
    if (std::getenv("RAC1_WIIU_SLOW_RESTART") != nullptr) wiiu_restart("core 2 slow, and nothing helped");  // (a test run nobody is there for)
}

bool g_watch = true;
int clock_main(int fake_at, const char**) {
    g_start = OSGetSystemTime();
    int running = 0, told = 0;
    while (!g_over.load(std::memory_order_relaxed) && !g_on[kWayN - 1]) {  // (the game on another core: this one's lateness no more its)
        if (fake_at > 0 && OSGetSystemTime() - g_start > static_cast<OSTime>(fake_at) * 1000 * kMs) fake_at = 0, g_fake = std::atoi(std::strchr(std::getenv("RAC1_WIIU_SLOW_FAKE"), ':') + 1);
        choose();
        const double l = late(250);
        running = g_watch && l > kLate && wiiu_gfx_is_foreground() ? running + 1 : 0;
        if (running < 3 || told == 3) continue;
        running = 0;
        ++told;
        put_right();
    }
    return 0;
}
}  // namespace

void wiiu_slow_start() {
    const char* const first = std::getenv("RAC1_WIIU_AWAKE");
    if (first != nullptr) g_first = std::atoi(first);
    const char* const e = std::getenv("RAC1_WIIU_SLOW");
    const char* const fake = std::getenv("RAC1_WIIU_SLOW_FAKE");
    g_watch = e != nullptr ? e[0] != '0' : fake != nullptr || std::getenv("RAC1_WIIU_CEMU") == nullptr;  // (Cemu's sleeps end when they can)
    if (!g_watch && g_first == 0) return;
    // (above every other thread of the core: late is the core, never one of ours before it)
    if (!OSCreateThread(&g_clock, clock_main, fake != nullptr && std::strchr(fake, ':') != nullptr ? std::atoi(fake) : 0, nullptr, g_clock_stack + sizeof g_clock_stack, sizeof g_clock_stack, 3,
                        OS_THREAD_ATTRIB_AFFINITY_CPU2))
        return;
    OSSetThreadName(&g_clock, "rac1 core 2's clock");
    OSResumeThread(&g_clock);
}
void wiiu_slow_stop() { g_over = true; }
