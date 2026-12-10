// src/_devtools/dev_rollback_probe.cpp - see dev_rollback_probe.h. Host code, no game function.
#include "dev_rollback_probe.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>

#include <game/camera/cameras_state.h>
#include <game/collision/collision_state.h>
#include <game/hero/hero_state.h>
#include <game/hero/inventory_state.h>
#include <game/sound/sound_state.h>
#include <runtime/kernel/ee_memory.h>

namespace rac1::devtools {

namespace {

constexpr size_t kPage = 4096;
constexpr uint32_t kRamPages = 8192;  // the game's 32 MB (what RAC1_RAMHASH hashes)
constexpr uint32_t kSprPages = 4;     // the scratchpad's 16 KB
constexpr uint32_t kPages = kRamPages + kSprPages;

using Clock = std::chrono::steady_clock;
double us_since(Clock::time_point t) { return std::chrono::duration<double, std::micro>(Clock::now() - t).count(); }

uint8_t* page(uint32_t p) {
    if (p < kRamPages) return static_cast<uint8_t*>(ee_ram_ptr(0x100000u)) - 0x100000 + static_cast<size_t>(p) * kPage;
    return static_cast<uint8_t*>(ee_ram_ptr(0x70000000u)) + static_cast<size_t>(p - kRamPages) * kPage;
}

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
    std::vector<uint32_t> pages;
    std::vector<uint8_t> before;      // pages.size() * kPage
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

struct Probe {
    int depth = -1;  // -1: not read yet; 0: off
    std::vector<uint8_t> shadow;  // the state as of the last save
    std::deque<Undo> undo;        // newest last
    uint64_t hash_now = 0;
    unsigned long long last_frame = ~0ull;
    Stat dirty, diff_us, save_us, load_us, full_us;
    uint64_t frames = 0, loads = 0, bad_loads = 0, bad_restores = 0;
};
Probe g;

void flush_host_state() {  // (the host-side copies of the state written back to the EE image, as RAC1_RAMHASH does)
    coll_state_ee_sync();
    sound_state_flush();
    inventory_state_flush();
    hero_state_flush();
    cameras_state_flush();
}

// <depth> frames back, checked, then the present again, checked
void load_back_and_forward() {
    // the present of every page the undo records touch (to put it back after)
    std::vector<uint32_t> touched;
    for (const Undo& u : g.undo) touched.insert(touched.end(), u.pages.begin(), u.pages.end());
    std::sort(touched.begin(), touched.end());
    touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
    std::vector<uint8_t> present(touched.size() * kPage);
    for (size_t i = 0; i < touched.size(); ++i) std::memcpy(present.data() + i * kPage, page(touched[i]), kPage);
    const auto t_load = Clock::now();
    for (auto it = g.undo.rbegin(); it != g.undo.rend(); ++it)
        for (size_t i = 0; i < it->pages.size(); ++i) std::memcpy(page(it->pages[i]), it->before.data() + i * kPage, kPage);
    g.load_us.add(us_since(t_load));
    ++g.loads;
    if (state_hash() != g.undo.front().hash_before) ++g.bad_loads;
    for (size_t i = 0; i < touched.size(); ++i) std::memcpy(page(touched[i]), present.data() + i * kPage, kPage);
    if (state_hash() != g.hash_now) ++g.bad_restores;
}

void report(unsigned long long frame) {
    std::printf("[rollback-probe] frame %llu, depth %d: pages changed a frame %.0f avg, %.0f max (of %u); find %.0f us avg; "
                "save %.0f us avg, %.0f max; load %d back %.0f us avg, %.0f max; full copy %.0f us; loads %llu, bad %llu, "
                "bad restores %llu\n",
                frame, g.depth, g.dirty.avg(), g.dirty.max, kPages, g.diff_us.avg(), g.save_us.avg(), g.save_us.max, g.depth,
                g.load_us.avg(), g.load_us.max, g.full_us.avg(), static_cast<unsigned long long>(g.loads),
                static_cast<unsigned long long>(g.bad_loads), static_cast<unsigned long long>(g.bad_restores));
    std::fflush(stdout);
}

}  // namespace

void dev_rollback_probe(unsigned long long game_frame) {
    if (g.depth < 0) {
        const char* e = std::getenv("RAC1_ROLLBACK_PROBE");
        g.depth = e ? std::clamp(std::atoi(e), 0, 16) : 0;
    }
    if (g.depth == 0 || game_frame == g.last_frame) return;
    g.last_frame = game_frame;
    flush_host_state();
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
