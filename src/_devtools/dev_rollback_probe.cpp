// src/_devtools/dev_rollback_probe.cpp - see dev_rollback_probe.h. Host code, no game function.
#include "dev_rollback_probe.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>

#include <host/sim_state.h>
#include <runtime/kernel/ee_journal.h>
#include <runtime/kernel/ee_memory.h>

namespace rac1::devtools {

namespace {

constexpr size_t kPage = 4096;
constexpr uint32_t kRamPages = 8192;  // the game's 32 MB (what RAC1_RAMHASH hashes)
constexpr uint32_t kSprPages = 4;     // the scratchpad's 16 KB
constexpr uint32_t kPages = kRamPages + kSprPages;

using Clock = std::chrono::steady_clock;
double us_since(Clock::time_point t) { return std::chrono::duration<double, std::micro>(Clock::now() - t).count(); }

// (through the bases, not ee_ram_ptr: the frame layer must not see the probe's own reads)
uint8_t* page(uint32_t p) {
    if (p < kRamPages) return ee_get_ram_base() + static_cast<size_t>(p) * kPage;
    return ee_get_scratchpad_base() + static_cast<size_t>(p - kRamPages) * kPage;
}
// a RAM page of the frame layer's (any page of the RAM, the host's areas above 32 MB too)
uint8_t* ram_page(uint32_t p) { return ee_get_ram_base() + static_cast<size_t>(p) * kPage; }

uint64_t hash_page(const uint8_t* p) {  // (RAC1_RAMHASH's)
    uint64_t a = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < kPage; i += 8) {
        uint64_t w;
        std::memcpy(&w, p + i, 8);
        a = (a ^ w) * 0x100000001b3ull;
        a ^= a >> 29;
    }
    return a;
}

uint64_t state_hash() {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t p = 0; p < kPages; ++p) h = (h ^ hash_page(page(p))) * 1099511628211ull;
    return h;
}

struct Undo {                         // one frame: the pages it changed, as they were before it
    std::vector<uint32_t> pages;      // compare mode: of page()'s numbering; journal mode: RAM pages (ram_page), spr below
    std::vector<uint8_t> before;      // pages.size() * kPage
    std::vector<uint8_t> spr_before;  // journal mode: the scratchpad before the frame
    uint64_t hash_before = 0;         // the state's hash before the frame (checked when loading back to it)
};

struct Stat {
    double sum = 0, max = 0;
    uint64_t n = 0;
    void add(double v) {
        sum += v;
        max = std::max(max, v);
        ++n;
    }
    double avg() const { return n ? sum / static_cast<double>(n) : 0; }
};

enum class Mode { kCompare, kJournal, kVerify };

struct Probe {
    int depth = -1;  // -1: not read yet; 0: off
    Mode mode = Mode::kCompare;
    // journal / verify
    Stat journaled, above32, cut_us;
    uint64_t foreign = 0, barriers = 0;
    // verify: pages changed (by comparison) that the frame layer did not save, and pages it saved that did not change
    uint64_t missed = 0, unchanged = 0;
    std::map<uint32_t, uint64_t> missed_pages;  // page -> frames
    uint64_t missed_since[6] = {};              // misses by frames since the last barrier: 0, 1, 2, 3, 4 .. 7, 8 and more
    // the barrier (sim_state::epoch: a level load, a RAM resize): history dropped
    uint64_t epoch = 0, epochs = 0, since = 0;
    std::vector<uint8_t> shadow;  // the state as of the last save
    std::deque<Undo> undo;        // newest last
    uint64_t hash_now = 0;
    unsigned long long last_frame = ~0ull;
    Stat dirty, diff_us, save_us, load_us, full_us;
    uint64_t frames = 0, loads = 0, bad_loads = 0, bad_restores = 0;
};
Probe g;


// <depth> frames back, checked, then the present again, checked
void load_back_and_forward() {
    // the present of every page the undo records touch (to put it back after)
    const bool jm = g.mode != Mode::kCompare;
    uint8_t* (*at)(uint32_t) = jm ? ram_page : page;
    std::vector<uint32_t> touched;
    for (const Undo& u : g.undo) touched.insert(touched.end(), u.pages.begin(), u.pages.end());
    std::sort(touched.begin(), touched.end());
    touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
    std::vector<uint8_t> present(touched.size() * kPage);
    for (size_t i = 0; i < touched.size(); ++i) std::memcpy(present.data() + i * kPage, at(touched[i]), kPage);
    std::vector<uint8_t> spr_present(page(kRamPages), page(kRamPages) + kSprPages * kPage);
    const auto t_load = Clock::now();
    for (auto it = g.undo.rbegin(); it != g.undo.rend(); ++it) {
        for (size_t i = 0; i < it->pages.size(); ++i) std::memcpy(at(it->pages[i]), it->before.data() + i * kPage, kPage);
        if (jm) std::memcpy(page(kRamPages), it->spr_before.data(), kSprPages * kPage);
    }
    g.load_us.add(us_since(t_load));
    ++g.loads;
    if (state_hash() != g.undo.front().hash_before) ++g.bad_loads;
    for (size_t i = 0; i < touched.size(); ++i) std::memcpy(at(touched[i]), present.data() + i * kPage, kPage);
    std::memcpy(page(kRamPages), spr_present.data(), spr_present.size());
    if (state_hash() != g.hash_now) ++g.bad_restores;
}

void report(unsigned long long frame) {
    if (g.mode != Mode::kCompare) {
        std::printf("[rollback-probe] frame %llu, depth %d, %s: load %d back %.0f us avg, %.0f max; loads %llu, bad %llu, bad "
                    "restores %llu%s",
                    frame, g.depth, g.mode == Mode::kVerify ? "verify" : "journal", g.depth, g.load_us.avg(), g.load_us.max,
                    static_cast<unsigned long long>(g.loads), static_cast<unsigned long long>(g.bad_loads),
                    static_cast<unsigned long long>(g.bad_restores), g.mode == Mode::kVerify ? "" : "\n");
        if (g.mode == Mode::kVerify) std::printf("; pages changed a frame %.0f avg, %.0f max (of %u)\n", g.dirty.avg(), g.dirty.max, kPages);
    } else {
        std::printf("[rollback-probe] frame %llu, depth %d: pages changed a frame %.0f avg, %.0f max (of %u); find %.0f us avg; "
                    "save %.0f us avg, %.0f max; load %d back %.0f us avg, %.0f max; full copy %.0f us; loads %llu, bad %llu, "
                    "bad restores %llu\n",
                    frame, g.depth, g.dirty.avg(), g.dirty.max, kPages, g.diff_us.avg(), g.save_us.avg(), g.save_us.max, g.depth,
                    g.load_us.avg(), g.load_us.max, g.full_us.avg(), static_cast<unsigned long long>(g.loads),
                    static_cast<unsigned long long>(g.bad_loads), static_cast<unsigned long long>(g.bad_restores));
    }
    if (g.mode != Mode::kCompare) {
        std::printf("[rollback-probe] frame layer: pages saved a frame %.0f avg, %.0f max (above 32 MB %.0f avg); cut %.0f us avg; "
                    "other threads' accesses %llu; RAM resizes %llu; level loads seen %llu\n",
                    g.journaled.avg(), g.journaled.max, g.above32.avg(), g.cut_us.avg(), static_cast<unsigned long long>(g.foreign),
                    static_cast<unsigned long long>(g.barriers), static_cast<unsigned long long>(g.epochs));
    }
    if (g.mode == Mode::kVerify) {
        std::printf("[rollback-probe] verify: pages changed but not saved %llu (%zu pages), saved but unchanged %llu\n",
                    static_cast<unsigned long long>(g.missed), g.missed_pages.size(), static_cast<unsigned long long>(g.unchanged));
        std::printf("[rollback-probe]   missed by frames since a level load: 0: %llu, 1: %llu, 2: %llu, 3: %llu, 4-7: %llu, 8+: %llu\n",
                    static_cast<unsigned long long>(g.missed_since[0]), static_cast<unsigned long long>(g.missed_since[1]),
                    static_cast<unsigned long long>(g.missed_since[2]), static_cast<unsigned long long>(g.missed_since[3]),
                    static_cast<unsigned long long>(g.missed_since[4]), static_cast<unsigned long long>(g.missed_since[5]));
        // the missed pages as runs of consecutive pages (the first 32 runs)
        int runs = 0;
        for (auto it = g.missed_pages.begin(); it != g.missed_pages.end() && runs < 32; ++runs) {
            const uint32_t first = it->first;
            uint32_t last = first;
            uint64_t most = it->second;
            for (++it; it != g.missed_pages.end() && it->first == last + 1; ++it) {
                last = it->first;
                most = std::max(most, it->second);
            }
            std::printf("[rollback-probe]   missed 0x%08x .. 0x%08x (%u pages, up to %llu frames)\n", first * 4096u,
                        (last + 1) * 4096u, last - first + 1, static_cast<unsigned long long>(most));
        }
    }
    std::fflush(stdout);
}

Mode parse_mode(const char* e) {
    const char* comma = std::strchr(e, ',');
    if (!comma) return Mode::kCompare;
    const std::string m(comma + 1);
    if (m == "journal") return Mode::kJournal;
    if (m == "verify") return Mode::kVerify;
    std::fprintf(stderr, "[rollback-probe] unknown mode '%s' (compare, journal, verify): compare\n", m.c_str());
    return Mode::kCompare;
}

// journal and verify: the frame's undo record from the frame layer (and, verify, the comparison beside it)
void journal_frame(unsigned long long game_frame) {
    if (ee_frame_journal_barriers() != g.barriers) {  // (the RAM resized: the history no longer applies)
        g.barriers = ee_frame_journal_barriers();
        g.undo.clear();
    }
    EeFrameRecord rec;
    const auto t0 = Clock::now();
    if (!ee_frame_journal_cut(rec)) return;
    g.cut_us.add(us_since(t0));
    Undo u;
    u.hash_before = g.hash_now;
    u.pages = std::move(rec.pages);
    u.before = std::move(rec.before);
    u.spr_before = std::move(rec.spr_before);
    g.foreign += rec.foreign;
    g.journaled.add(static_cast<double>(u.pages.size()));
    g.above32.add(static_cast<double>(std::count_if(u.pages.begin(), u.pages.end(), [](uint32_t p) { return p >= kRamPages; })));
    if (g.mode == Mode::kVerify) {
        // the comparison: every page of the 32 MB and the scratchpad that differs from the shadow
        std::vector<uint8_t> saved(kRamPages, 0);
        for (uint32_t p : u.pages)
            if (p < kRamPages) saved[p] = 1;
        uint64_t changed = 0;
        for (uint32_t p = 0; p < kPages; ++p) {
            uint8_t* sh = g.shadow.data() + static_cast<size_t>(p) * kPage;
            const bool diff = std::memcmp(page(p), sh, kPage) != 0;
            if (diff) {
                ++changed;
                std::memcpy(sh, page(p), kPage);
            }
            if (p >= kRamPages) continue;  // (the scratchpad: saved whole every frame)
            if (diff && !saved[p]) {
                ++g.missed;
                ++g.missed_pages[p];
                ++g.missed_since[g.since < 4 ? g.since : g.since < 8 ? 4 : 5];
            }
            if (!diff && saved[p]) ++g.unchanged;
        }
        g.dirty.add(static_cast<double>(changed));
    }
    g.undo.push_back(std::move(u));
    while (g.undo.size() > static_cast<size_t>(g.depth)) g.undo.pop_front();
    g.hash_now = state_hash();
    ++g.frames;
    if (g.frames % 60 == 0 && g.undo.size() == static_cast<size_t>(g.depth)) load_back_and_forward();
    if (g.frames % 600 == 0) report(game_frame);
}

}  // namespace

void dev_rollback_probe(unsigned long long game_frame) {
    if (g.depth < 0) {
        const char* e = std::getenv("RAC1_ROLLBACK_PROBE");
        g.depth = e ? std::clamp(std::atoi(e), 0, 16) : 0;
        if (e) g.mode = parse_mode(e);
    }
    if (g.depth == 0 || game_frame == g.last_frame) return;
    g.last_frame = game_frame;
    sim_state::flush();  // (the native modules' host copies written to EE first, as for RAC1_RAMHASH)
    // the barrier: a level load (or a RAM resize) since the last frame drops the history (sim_state.h); the frame that
    // carried it is frame 0 after it
    if (const uint64_t e = sim_state::epoch(); e != g.epoch) {
        if (g.frames != 0 || g.epoch != 0) ++g.epochs;
        g.epoch = e;
        g.since = 0;
        g.undo.clear();
    } else {
        ++g.since;
    }
    if (g.mode != Mode::kCompare) {
        if (!ee_frame_journal_on()) {  // the first frame: the frame layer starts (and, verify, the shadow copy)
            if (g.mode == Mode::kVerify) {
                g.shadow.resize(static_cast<size_t>(kPages) * kPage);
                for (uint32_t p = 0; p < kPages; ++p) std::memcpy(g.shadow.data() + static_cast<size_t>(p) * kPage, page(p), kPage);
            }
            g.hash_now = state_hash();
            g.barriers = ee_frame_journal_barriers();
            ee_frame_journal_start();
            return;
        }
        journal_frame(game_frame);
        return;
    }
    if (g.shadow.empty()) {  // the first frame: the shadow copy and the hash
        g.shadow.resize(static_cast<size_t>(kPages) * kPage);
        for (uint32_t p = 0; p < kPages; ++p) std::memcpy(g.shadow.data() + static_cast<size_t>(p) * kPage, page(p), kPage);
        g.hash_now = state_hash();
        return;
    }
    // the incremental save: the pages that differ from the shadow, kept as they were (the undo), the shadow brought up to date
    Undo u;
    u.hash_before = g.hash_now;
    const auto t0 = Clock::now();
    for (uint32_t p = 0; p < kPages; ++p)
        if (std::memcmp(page(p), g.shadow.data() + static_cast<size_t>(p) * kPage, kPage) != 0) u.pages.push_back(p);
    const double find = us_since(t0);
    const auto t1 = Clock::now();
    u.before.resize(u.pages.size() * kPage);
    for (size_t i = 0; i < u.pages.size(); ++i) {
        uint8_t* s = g.shadow.data() + static_cast<size_t>(u.pages[i]) * kPage;
        std::memcpy(u.before.data() + i * kPage, s, kPage);
        std::memcpy(s, page(u.pages[i]), kPage);
    }
    g.save_us.add(us_since(t1));
    g.diff_us.add(find);
    g.dirty.add(static_cast<double>(u.pages.size()));
    g.undo.push_back(std::move(u));
    while (g.undo.size() > static_cast<size_t>(g.depth)) g.undo.pop_front();
    g.hash_now = state_hash();  // (the probe's own check value; the game never sees it)
    ++g.frames;
    if (g.frames % 60 == 0 && g.undo.size() == static_cast<size_t>(g.depth)) load_back_and_forward();
    if (g.frames % 600 == 0) {
        std::vector<uint8_t> copy(static_cast<size_t>(kPages) * kPage);
        const auto t2 = Clock::now();
        for (uint32_t p = 0; p < kPages; ++p) std::memcpy(copy.data() + static_cast<size_t>(p) * kPage, page(p), kPage);
        g.full_us.add(us_since(t2));
        report(game_frame);
    }
}

}  // namespace rac1::devtools
