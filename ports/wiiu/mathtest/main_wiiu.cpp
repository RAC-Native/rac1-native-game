// The console's forms of the engine's maths (../over_engine/rac/math) against the engine's own, on the console: the same operands to both,
// the results compared word for word, and what a call costs. Prints over UDP (port 4405) and goes back to the menu.
#include "forms.h"

#include <coreinit/time.h>
#include <coreinit/thread.h>
#include <sysapp/launch.h>
#include <whb/log.h>
#include <whb/log_module.h>
#include <whb/log_udp.h>
#include <whb/proc.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {
using namespace mathtest;
constexpr int kIn = 24, kOut = 16, kSets = 64;

void say(const char* line) {
    WHBLogPrintf("mathtest: %s", line);
    OSSleepTicks(OSMillisecondsToTicks(4));  // (a burst of UDP lines loses some)
}

struct Rng {  // xorshift32
    uint32_t s = 0x12345678u;
    uint32_t next() { return s ^= s << 13, s ^= s >> 17, s ^= s << 5; }
};
uint32_t of_exponent(Rng& r, uint32_t lo, uint32_t n) { return (r.next() & 0x807fffffu) | ((lo + r.next() % n) << 23); }
// an operand: `wild` any kind the machine has, else a number of the sizes a game's are (2^-10 .. 2^12, and zero, one, whole numbers)
uint32_t operand(Rng& r, bool wild) {
    const uint32_t k = wild ? r.next() % 32 : 18 + r.next() % 14;
    if (wild) {
        static constexpr uint32_t kEnds[] = {0x00000000u, 0x80000000u, 0x00000001u, 0x807fffffu, 0x00800000u, 0x80800000u, 0x7f7fffffu, 0xff7fffffu,
                                             0x7f800000u, 0xff800000u, 0x7fc00000u, 0xffffffffu, 0x3f800000u, 0xbf800000u, 0x4f000000u, 0xcf000000u};
        if (k < 3) return kEnds[r.next() % 16];
        if (k < 5) return r.next() & 0x807fffffu;                 // a denormal
        if (k < 6) return (r.next() & 0x807fffffu) | 0x7f800000u;  // exponent 255
        if (k < 11) return r.next();
        if (k < 14) return of_exponent(r, 1, 254);
        if (k < 17) return of_exponent(r, 120, 14);
    }
    if (k < 19) return 0;
    if (k < 20) return 0x3f800000u;
    if (k < 23) {
        const float f = static_cast<float>(static_cast<int32_t>(r.next() % 401u) - 200);
        uint32_t u;
        std::memcpy(&u, &f, 4);
        return u;
    }
    if (k < 28) return of_exponent(r, 122, 8);  // an angle, a direction
    return of_exponent(r, 117, 22);
}

alignas(32) uint32_t g_in[kSets][kIn];
volatile uint32_t g_sink;

// the timer's ticks for `turns` turns of the sets, the call through its pointer in both
uint32_t timed(void (*call)(const uint32_t*, uint32_t*), int turns) {
    alignas(32) uint32_t out[kOut] = {};
    const OSTick t = OSGetSystemTick();
    for (int k = 0; k < turns; ++k)
        for (int s = 0; s < kSets; ++s) call(g_in[s], out);
    g_sink = out[0];
    return static_cast<uint32_t>(OSGetSystemTick() - t);
}

void run() {
    const Forms a = engine_forms(), b = console_forms();
    a.enter(), b.enter();
    char line[400];
    Rng r;
    int wrong = 0;
    for (int f = 0; f < a.count; ++f) {
        const Form &x = a.list[f], &y = b.list[f];
        uint32_t sets = 0, differ = 0;
        for (int wild = x.wild ? 1 : 0; wild >= 0; --wild) {
            for (int turn = 0; turn < (wild ? 1200 : 400); ++turn) {
                for (auto& set : g_in)
                    for (uint32_t& w : set) w = operand(r, wild != 0);
                for (const auto& set : g_in) {
                    alignas(32) uint32_t p[kOut] = {}, q[kOut] = {};
                    x.call(set, p), y.call(set, q);
                    ++sets;
                    if (std::memcmp(p, q, sizeof p) == 0) continue;
                    if (differ++ >= 3) continue;
                    int at = 0;
                    while (p[at] == q[at]) ++at;
                    int n = std::snprintf(line, sizeof line, "  %s: word %d is %08x, not %08x; of", y.name, at, static_cast<unsigned>(q[at]), static_cast<unsigned>(p[at]));
                    for (int i = 0; i < kIn; ++i) n += std::snprintf(line + n, sizeof line - n, " %08x", static_cast<unsigned>(set[i]));
                    say(line);
                }
            }
        }
        // (the last operands are of a game's sizes: what they cost, warm, the least of three)
        uint32_t ta = ~0u, tb = ~0u;
        for (int k = 0; k < 3; ++k) {
            const uint32_t p = timed(x.call, 30), q = timed(y.call, 30);
            ta = p < ta ? p : ta, tb = q < tb ? q : tb;
        }
        const auto cycles = [](uint32_t ticks) { return static_cast<unsigned>(static_cast<uint64_t>(ticks) * 1243125u / 62156u / (30 * kSets)); };
        std::snprintf(line, sizeof line, "%-28s %6u sets, %u differ; cycles %u -> %u", x.name, static_cast<unsigned>(sets), static_cast<unsigned>(differ), cycles(ta), cycles(tb));
        say(line);
        wrong += differ != 0 ? 1 : 0;
    }
    std::snprintf(line, sizeof line, "%d routines, %d with a difference", a.count, wrong);
    say(line);
}
}  // namespace

int main() {
    WHBProcInit();
    WHBLogModuleInit();
    WHBLogUdpInit();
    say("start");
    run();
    SYSLaunchMenu();
    while (WHBProcIsRunning()) OSSleepTicks(OSMillisecondsToTicks(16));
    say("exit");
    WHBLogUdpDeinit();
    WHBLogModuleDeinit();
    WHBProcShutdown();
    return 0;
}
