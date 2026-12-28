// src/_devtools/dev_hero_footprint.cpp - see dev_hero_footprint.h. Host code, no game function.
#include "dev_hero_footprint.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include <game/camera/cameras_state.h>
#include <game/hero/hero_state.h>
#include <game/hero/inventory_state.h>
#include <game/ovl/frame_stages.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <runtime/kernel/ee_journal.h>
#include <runtime/kernel/ee_memory.h>

namespace rac1::devtools {

namespace {

// the places a byte is counted under (dev_hero_footprint.h): the key's high word
enum Tag : uint32_t {
    kMain = 0,     // an address below the overlay, as it is
    kOverlay = 1,  // an engine object's address in the overlay, as Veldin's
    kLevel = 2,    // any other address; the key's high word also holds the level (kLevel | level << 8)
    kMoby0 = 3,    // moby 0 (the hero's moby), the offset in its record
    kLink = 4,     // kLink + i: the moby the hero block's link i points to, the offset in its record
};
constexpr uint32_t kHero = 0x0013f350u, kHeroEnd = 0x00141660u;
constexpr std::array<uint32_t, 5> kLinks = {0x964, 0x994, 0x15f0, 0x1620, 0x2080};  // (hero_state.h's five moby links)
constexpr uint32_t kPad = 0x0013c940u, kPadEnd = 0x0013cc90u;  // (pad 1: pad_build.cpp's fields reach +0x348)
constexpr uint32_t kOverlayLo = 0x0015ef00u, kOverlayHi = 0x001ea300u;  // (the overlay's data sections, Veldin's)
constexpr uint32_t kCamLo = 0x00166dc0u, kCamHi = 0x00167020u;  // (the view and the cameras' fixed words, Veldin's)
constexpr uint32_t kStackLo = 0x01f00000u, kStackHi = 0x02000000u;
constexpr uint32_t kSpr = 0x70000000u;
constexpr uint32_t kMobySize = 0x100;
constexpr uint32_t kChunk = 4096;
constexpr const char* kStageName[kFrameStageCount] = {"mobys (moby_updates)", "hero (hero_frame_update)",
                                                       "camera (camera_update)", "hud (hud_update)",
                                                       "render (render_frame)"};

struct Stage {
    std::map<uint64_t, std::vector<uint32_t>> chunks;  // (key / 4096) -> each byte's count
    uint64_t calls = 0, skipped = 0, runs = 0;
    uint64_t other_moby = 0, stack = 0, spr = 0;  // bytes changed, summed over the calls
    std::map<int32_t, uint64_t> by_mode;
    uint64_t moby_off[0x100] = {};  // the other mobys' bytes changed, by offset in their record
    uint64_t pvars_off[0x80] = {};  // the spawned mobys' pvars bytes changed, by offset (0x15ffe8's table, 0x80 each)  // calls by game mode (0x15f5c4: 0 gameplay, 2 cutscene, 5 Vendor, 6 ship...)
    int depth = 0;  // (calls of this stage open now: one inside another is part of the outer's)
};

struct State {
    int on = -1;  // -1 not read yet
    std::string path;
    Stage st[kFrameStageCount];
    int opener = -1, opener_depth = 0;  // (the stage that began the journal, at which depth)
    int16_t link_class[kLinks.size() + 1] = {};  // (the last class seen at moby 0 and each link)
    std::vector<EeByteRun> runs;
    unsigned long long frames = 0;
} g;

void count(Stage& s, uint64_t key) {
    static Stage* last_stage = nullptr;  // (the last chunk: a run's bytes are mostly in one)
    static uint64_t last_chunk = ~0ull;
    static uint32_t* last = nullptr;
    if (&s != last_stage || key / kChunk != last_chunk) {
        std::vector<uint32_t>& c = s.chunks[key / kChunk];
        if (c.empty()) c.assign(kChunk, 0);
        last_stage = &s;
        last_chunk = key / kChunk;
        last = c.data();
    }
    ++last[key % kChunk];
}

// a moby's record the address `a` falls in: its index among the hero's (0 moby 0, 1 + i link i), -1 another moby's, -2 none
int moby_of(uint32_t a, uint32_t first, uint32_t end, const std::array<uint32_t, kLinks.size()>& link) {
    if (first == 0 || a < first || a >= end) return -2;
    const uint32_t m = first + (a - first) / kMobySize * kMobySize;
    if (m == first) return 0;
    for (size_t i = 0; i < link.size(); ++i)
        if (link[i] == m) return static_cast<int>(1 + i);
    return -1;
}

void commit(FrameStage which) {
    Stage& s = g.st[static_cast<int>(which)];
    g.runs.clear();
    ee_journal_commit(g.runs);
    ++s.calls;
    ++s.by_mode[lw(OV(0x0015f5c4))];
    s.runs += g.runs.size();
    const uint32_t first = lwu(OV(0x0015ffd8)), end = lwu(OV(0x0015ffe0));  // (the moby array: lighting.md)
    // (the pvars of the spawned mobys: 0x80 each from *0x15ffe8, by index from *0x15ffdc: moby_spawn)
    const uint32_t pv_lo = lwu(OV(0x0015ffe8)), spawned = lwu(OV(0x0015ffdc));
    const uint32_t pv_hi = spawned != 0 && end > spawned ? pv_lo + (end - spawned) / kMobySize * 0x80 : pv_lo;
    std::array<uint32_t, kLinks.size()> link{};
    for (size_t i = 0; i < kLinks.size(); ++i) link[i] = lwu(kHero + kLinks[i]);
    const uint32_t level = static_cast<uint32_t>(lw(0x0015ed84)) & 0xff;
    const bool identity = ovl_reloc_identity();
    for (const EeByteRun& r : g.runs) {
        for (uint32_t k = 0; k < r.after.size(); ++k) {
            const uint32_t a = r.addr + k;
            if (a >= kSpr) {
                ++s.spr;
                continue;
            }
            if (a >= kStackLo && a < kStackHi) {
                ++s.stack;
                continue;
            }
            const int m = moby_of(a, first, end, link);
            if (m == -1) {
                ++s.other_moby;
                ++s.moby_off[(a - first) % kMobySize];
                continue;
            }
            if (pv_lo != 0 && a >= pv_lo && a < pv_hi) ++s.pvars_off[(a - pv_lo) % 0x80];
            uint64_t key;
            if (m >= 0) {
                const uint32_t base = m == 0 ? first : link[m - 1];
                key = (static_cast<uint64_t>(m == 0 ? kMoby0 : kLink + (m - 1)) << 32) | (a - base);
                g.link_class[m] = static_cast<int16_t>(lh(base + 0xa6));
            } else if (a < kOverlayLo) {
                key = (static_cast<uint64_t>(kMain) << 32) | a;
            } else {
                const uint32_t v = identity ? a : ovl_data_to_veldin(a);
                if (v >= kOverlayLo && v < kOverlayHi)
                    key = (static_cast<uint64_t>(kOverlay) << 32) | v;
                else
                    key = (static_cast<uint64_t>(kLevel | level << 8) << 32) | a;
            }
            count(s, key);
        }
    }
}

void hook(FrameStage which, bool after) {
    const int i = static_cast<int>(which);
    Stage& s = g.st[i];
    if (!after) {
        ++s.depth;
        if (ee_journal_active()) {  // (the oracle's journal, or a stage that calls this one: counted in the outer stage)
            ++s.skipped;
            return;
        }
        ee_journal_begin();
#if defined(__WIIU__)
#if defined(RAC_PS2_EE_DIRECT) && RAC_PS2_EE_DIRECT
        ee_journal_note_all();
#endif
#endif
        g.opener = i;
        g.opener_depth = s.depth;
        return;
    }
    if (g.opener == i && g.opener_depth == s.depth) {
        g.opener = -1;
        commit(which);
    }
    --s.depth;
}

std::string label(uint64_t key) {
    const uint32_t tag = static_cast<uint32_t>(key >> 32), a = static_cast<uint32_t>(key);
    char b[96];
    if (tag == kMain) {
        // (no offset in the label: a range is merged while its label stays the same; its first offset is printed apart)
        if (a >= kHero && a < kHeroEnd) std::snprintf(b, sizeof b, "hero block");
        else if (a >= kPad && a < kPadEnd) std::snprintf(b, sizeof b, "pad 1");
        else if ((a >= 0x13d428 && a < 0x13d50c) || (a >= 0x13dd70 && a < 0x13df34) || (a >= 0x13e520 && a < 0x13e548) ||
                 (a >= 0x141ea0 && a < 0x141ec0))
            std::snprintf(b, sizeof b, "inventory");
        else std::snprintf(b, sizeof b, "main data");
    } else if (tag == kOverlay) {
        std::snprintf(b, sizeof b, a >= kCamLo && a < kCamHi ? "overlay: cameras' view / fixed words" : "overlay data");
    } else if ((tag & 0xff) == kLevel) {
        std::snprintf(b, sizeof b, "level %u data", tag >> 8);
    } else if (tag == kMoby0) {
        std::snprintf(b, sizeof b, "moby 0 (class %d)", g.link_class[0]);
    } else {
        const uint32_t i = tag - kLink;
        std::snprintf(b, sizeof b, "hero link +0x%x's moby (class %d)", i < kLinks.size() ? kLinks[i] : 0,
                      i < kLinks.size() ? g.link_class[1 + i] : -1);
    }
    return b;
}

void report(unsigned long long game_frame) {
    FILE* f = g.path == "-" ? stderr : std::fopen(g.path.c_str(), "w");
    if (f == nullptr) {
        std::fprintf(stderr, "[hero-footprint] cannot write %s\n", g.path.c_str());
        return;
    }
    std::fprintf(f, "# hero footprint (docs/multi-hero.md M0), game frame %llu, %llu frames seen\n", game_frame, g.frames);
    std::fprintf(f, "# per stage: <key range> <bytes> <most calls changed> <label>; key = place:address (main / ov: Veldin's /"
                    " lvN / moby0 / link+off: offset in the record)\n");
    for (int i = 0; i < kFrameStageCount; ++i) {
        const Stage& s = g.st[i];
        std::fprintf(f, "\n## %s: %llu calls (%llu skipped), %llu runs; other mobys %llu bytes, stack %llu, scratchpad %llu\n",
                     kStageName[i], static_cast<unsigned long long>(s.calls), static_cast<unsigned long long>(s.skipped),
                     static_cast<unsigned long long>(s.runs), static_cast<unsigned long long>(s.other_moby),
                     static_cast<unsigned long long>(s.stack), static_cast<unsigned long long>(s.spr));
        std::fprintf(f, "other mobys' bytes by offset (offset: bytes):");
        for (uint32_t o = 0; o < 0x100; ++o)
            if (s.moby_off[o]) std::fprintf(f, " +0x%02x: %llu", o, static_cast<unsigned long long>(s.moby_off[o]));
        std::fprintf(f, "\npvars bytes by offset (also in the ranges below):");
        for (uint32_t o = 0; o < 0x80; ++o)
            if (s.pvars_off[o]) std::fprintf(f, " +0x%02x: %llu", o, static_cast<unsigned long long>(s.pvars_off[o]));
        std::fprintf(f, "\ncalls by game mode:");
        for (const auto& [mode, n] : s.by_mode) std::fprintf(f, " %d: %llu", mode, static_cast<unsigned long long>(n));
        std::fprintf(f, "\n");
        // the ranges: bytes with a count, merged while adjacent and under one label
        uint64_t lo = 0, prev = 0;
        uint32_t most = 0;
        std::string lab;
        bool have = false;
        size_t lines = 0;
        auto flush = [&] {
            if (!have) return;
            if (lines++ < 20000) {
                const uint32_t tag = static_cast<uint32_t>(lo >> 32);
                const char* place = tag == kMain        ? "main"
                                    : tag == kOverlay   ? "ov"
                                    : tag == kMoby0     ? "moby0"
                                    : (tag & 0xff) == kLevel ? "lv"
                                                        : "link";
                const uint32_t a = static_cast<uint32_t>(lo);
                char off[24] = "";
                if (tag == kMain && a >= kHero && a < kHeroEnd) std::snprintf(off, sizeof off, " +0x%x", a - kHero);
                else if (tag == kMain && a >= kPad && a < kPadEnd) std::snprintf(off, sizeof off, " +0x%x", a - kPad);
                std::fprintf(f, "%s:0x%08x..0x%08x %6llu %7u  %s%s\n", place, a, static_cast<uint32_t>(prev) + 1,
                             static_cast<unsigned long long>(prev + 1 - lo), most, lab.c_str(), off);
            }
            have = false;
        };
        for (const auto& [chunk, c] : s.chunks) {
            for (uint32_t k = 0; k < kChunk; ++k) {
                if (c[k] == 0) continue;
                const uint64_t key = chunk * kChunk + k;
                std::string l = label(key);
                if (have && key == prev + 1 && l == lab) {
                    prev = key;
                    most = std::max(most, c[k]);
                    continue;
                }
                flush();
                lo = prev = key;
                most = c[k];
                lab = std::move(l);
                have = true;
            }
        }
        flush();
        if (lines > 20000) std::fprintf(f, "(%zu more ranges not printed)\n", lines - 20000);
    }
    if (f != stderr) std::fclose(f);
    std::fprintf(stderr, "[hero-footprint] frame %llu: report written (%s)\n", game_frame, g.path.c_str());
}

}  // namespace

void dev_hero_footprint(unsigned long long game_frame) {
    if (g.on < 0) {
        const char* e = std::getenv("RAC1_HERO_FOOTPRINT");
        g.on = e != nullptr && *e != '\0';
        if (!g.on) return;
        g.path = e;
        if (hero_state_native() || inventory_state_native() || cameras_state_native())
            std::fprintf(stderr, "[hero-footprint] a native module is on (RAC1_HERO / RAC1_INVENTORY / RAC1_CAMERAS): its writes "
                                 "go to its host object and are not seen\n");
        g_frame_stage_hook = hook;
        std::fprintf(stderr, "[hero-footprint] on: the report every 600 game frames to %s\n", g.path.c_str());
    }
    if (g.on == 0) return;
    if (g.frames++ % 600 == 0) report(game_frame);
}

}  // namespace rac1::devtools
