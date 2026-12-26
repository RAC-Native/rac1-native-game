// The cores' hardware counters over the timeline's zones (RAC1_WIIU_PMC=1, with RAC1_WIIU_TIMING=1): where a core's cycles go - the
// instructions completed, the cycles spent waiting for the instruction and the data caches, the page tables' searches, the branches -
// for the game's steps, the chain's reader, the world's two halves, the effects' prepare and the main thread's drawing.
//
// Each core has four counters (Espresso's PMC1..4, set through coreinit's OSSetPerformanceMonitor, read in user mode); what they count
// goes round a few groups, one every kHold cycles. A zone's deltas are kept only when its core's counters were not set again inside it.
// The counters are the core's: a thread that preempts a zone's counts in it. Printed every kPrint cycles ("[pmc]" lines), the run's sums.
#include <platform/core_timeline.h>

#include <coreinit/core.h>
#include <coreinit/performancemonitor.h>
#include <coreinit/time.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace rac1::ctl {
bool g_pmc_on = false;

namespace {
struct Group {
    uint32_t mmcr0, mmcr1;
};
constexpr Group kGroups[] = {
    {OS_PM_MMCR0_PMC1_CPU_CYCLES | OS_PM_MMCR0_PMC2_INSTRUCTIONS_COMPLETED, OS_PM_MMCR1_PMC3_L1_LOAD_MISS_CYCLES | OS_PM_MMCR1_PMC4_BRANCHES_MISPREDICTED},
    {OS_PM_MMCR0_PMC1_ITLB_SEARCH_CYCLES | OS_PM_MMCR0_PMC2_L1_INSTRUCTION_MISS_CYCLES, OS_PM_MMCR1_PMC3_L1_DCACHE_MISSES | OS_PM_MMCR1_PMC4_DTLB_SEARCH_CYCLES},
    {OS_PM_MMCR0_PMC1_L2_HITS | OS_PM_MMCR0_PMC2_L1_ICACHE_MISSES, OS_PM_MMCR1_PMC3_L2_DATA_MISSES | OS_PM_MMCR1_PMC4_CPU_CYCLES},
    {OS_PM_MMCR0_PMC1_UNRESOLVED_STALL_CYCLES | OS_PM_MMCR0_PMC2_L2_INSTRUCTION_MISSES, OS_PM_MMCR1_PMC3_BPU_STALL_LR_CR_CYCLES | OS_PM_MMCR1_PMC4_BPU_STALL_TWO_BRANCHES_CYCLES},
    {OS_PM_MMCR0_PMC1_CPU_CYCLES | OS_PM_MMCR0_PMC2_LOADS_AND_STORES, OS_PM_MMCR1_PMC3_FPU_INSTRUCTIONS_COMPLETED | OS_PM_MMCR1_PMC4_INTEGER_OPERATIONS},
    {OS_PM_MMCR0_PMC1_SLOW_L1_MISSES | OS_PM_MMCR0_PMC2_ITLB_MISSES, OS_PM_MMCR1_PMC3_DTLB_MISSES | OS_PM_MMCR1_PMC4_L2_CASTOUTS},
};
constexpr int kGroupN = static_cast<int>(sizeof kGroups / sizeof kGroups[0]);
constexpr uint32_t kHold = 5, kPrint = 300;

struct ZoneDef {
    Ev from, to;
    const char* name;
};
constexpr ZoneDef kZones[] = {
    {kGt0, kGt1, "game steps"},         {kChain0, kChain1, "chain reader"}, {kPrep0, kHead1, "world, first half"}, {kTail0, kPrep1, "world, second half"},
    {kSide0, kSide1, "effects' prepare"}, {kGfx, kFrame1, "main, drawing"},   {kDJoin1, kDraw1, "main, TV's draws"},
};
constexpr int kZoneN = static_cast<int>(sizeof kZones / sizeof kZones[0]);
struct Zone {
    uint32_t at[4] = {};
    uint64_t t = 0;
    uint32_t epoch = 0;
    int core = -1, group = -1;
    double sum[kGroupN][4] = {};
    double ticks[kGroupN] = {};
    uint32_t n[kGroupN] = {};
};
Zone g_z[kZoneN];
std::atomic<int> g_want{0};
struct Core {
    int group = -1;
    uint32_t epoch = 0;
};
Core g_core[3];

inline void read4(uint32_t (&v)[4]) {
    asm volatile("isync\n mfspr %0,937\n mfspr %1,938\n mfspr %2,941\n mfspr %3,942" : "=r"(v[0]), "=r"(v[1]), "=r"(v[2]), "=r"(v[3]));
}
void print_all() {
    for (int i = 0; i < kZoneN; ++i) {
        const Zone& z = g_z[i];
        if (z.n[0] == 0) continue;
        // (a counter a run, in thousands)
        auto k = [&](int g, int c) { return z.n[g] != 0 ? z.sum[g][c] / z.n[g] / 1000.0 : 0.0; };
        double tk = 0.0;
        uint32_t n = 0;
        for (int g = 0; g < kGroupN; ++g) tk += z.ticks[g], n += z.n[g];
        const double cyc = k(0, 0), ins = k(0, 1);
        std::printf("[pmc] %s: %u runs, %.2f ms each | thousands a run: cycles %.0f, instructions %.0f (%.2f a cycle), waits: L1I miss %.0f, L1D load miss %.0f, "
                    "ITLB search %.0f, DTLB search %.0f, unresolved branch %.0f, LR/CR %.0f, two branches %.0f\n",
                    kZones[i].name, n, tk / (n != 0 ? n : 1) * 1000.0 / static_cast<double>(OSTimerClockSpeed), cyc, ins, cyc > 0.0 ? ins / cyc : 0.0, k(1, 1), k(0, 2), k(1, 0),
                    k(1, 3), k(3, 0), k(3, 2), k(3, 3));
        std::printf("[pmc] %s: misses: L1I %.1f, L1D %.1f, L2 hits %.1f, L2 instruction %.2f, L2 data %.2f, ITLB %.2f, DTLB %.2f, slow L1 %.1f, L2 castouts %.2f; mispredicted "
                    "%.1f; loads+stores %.0f, FPU %.0f, integer %.0f\n",
                    kZones[i].name, k(2, 1), k(1, 2), k(2, 0), k(3, 1), k(2, 2), k(5, 1), k(5, 2), k(5, 0), k(5, 3), k(0, 3), k(4, 1), k(4, 2), k(4, 3));
    }
}
}  // namespace

void pmc_mark(Ev e) {
    const uint32_t core = OSGetCoreId();
    if (core > 2) return;
    Core& c = g_core[core];
    for (int i = 0; i < kZoneN; ++i) {
        Zone& z = g_z[i];
        if (kZones[i].to == e && z.group >= 0) {
            uint32_t v[4];
            read4(v);
            if (z.core == static_cast<int>(core) && z.epoch == c.epoch) {
                for (int j = 0; j < 4; ++j) z.sum[z.group][j] += static_cast<double>(v[j] - z.at[j]);
                z.ticks[z.group] += static_cast<double>(static_cast<uint64_t>(OSGetTime()) - z.t);
                ++z.n[z.group];
            }
            z.group = -1;
        }
    }
    for (int i = 0; i < kZoneN; ++i) {
        Zone& z = g_z[i];
        if (kZones[i].from != e) continue;
        const int want = g_want.load(std::memory_order_relaxed);
        if (want != c.group) {
            OSSetPerformanceMonitor(OS_PM_ARG_MMCR0 | OS_PM_ARG_MMCR1 | OS_PM_ARG_PMC1 | OS_PM_ARG_PMC2 | OS_PM_ARG_PMC3 | OS_PM_ARG_PMC4, kGroups[want].mmcr0, kGroups[want].mmcr1, 0, 0,
                                    0, 0);
            c.group = want;
            ++c.epoch;
        }
        z.core = static_cast<int>(core);
        z.epoch = c.epoch;
        z.group = c.group;
        z.t = static_cast<uint64_t>(OSGetTime());
        read4(z.at);
    }
}

// (the main thread, once a cycle: rac1_wiiu_cycle)
void pmc_cycle() {
    static uint32_t n = 0;
    static const bool ask = std::getenv("RAC1_WIIU_PMC") != nullptr && std::atoi(std::getenv("RAC1_WIIU_PMC")) != 0;
    g_pmc_on = ask;
    if (!ask) return;
    ++n;
    g_want.store(static_cast<int>(n / kHold % kGroupN), std::memory_order_relaxed);
    if (n % kPrint == 0) print_all();
}
}  // namespace rac1::ctl
