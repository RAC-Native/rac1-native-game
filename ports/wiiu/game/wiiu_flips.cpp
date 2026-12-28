#include "wiiu_flips.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <string>

#include <coreinit/time.h>
#include <gx2/event.h>

namespace {
constexpr int kModes = 9, kLong = 16;  // (mode -1, the title and the start: the last)
constexpr uint32_t kLate = 4000;
struct Late {
    uint32_t frame;
    int16_t mode, vsyncs;
};
struct {
    std::atomic<bool> on{false};
    std::atomic<int> mode{kModes - 1};
    std::atomic<uint32_t> frame{0};
    // (the callback's alone until the report)
    OSTime last = 0;
    uint32_t shown[kModes][kLong] = {};
    uint32_t late_n = 0;
    Late late[kLate];
} g;

void on_flip(GX2EventType, void*) {
    if (!g.on.load(std::memory_order_acquire)) return;
    const OSTime now = OSGetSystemTime(), last = g.last;
    g.last = now;
    if (last == 0) return;
    const auto vsync = static_cast<OSTime>(OSTimerClockSpeed) * 1001 / 60000;  // (59.94 a second)
    const auto n = static_cast<int>(std::clamp<OSTime>((now - last + vsync / 2) / vsync, 1, 30000));
    const int mode = g.mode.load(std::memory_order_relaxed);
    ++g.shown[mode][std::min(n, kLong) - 1];
    if (n > 1 && g.late_n < kLate) g.late[g.late_n++] = {g.frame.load(std::memory_order_relaxed), static_cast<int16_t>(mode), static_cast<int16_t>(n)};
}
}  // namespace

void wiiu_flips_start() {
    const char* e = std::getenv("RAC1_WIIU_FLIPS");
    if (e == nullptr || std::atoi(e) == 0) return;
    GX2SetEventCallback(GX2_EVENT_TYPE_FLIP, on_flip, nullptr);
    g.on.store(true, std::memory_order_release);
}

void wiiu_flips_note(int mode, uint64_t game_frame) {
    g.mode.store(mode >= 0 && mode < kModes - 1 ? mode : kModes - 1, std::memory_order_relaxed);
    g.frame.store(static_cast<uint32_t>(game_frame), std::memory_order_relaxed);
}

void wiiu_flips_report() {
    if (!g.on.exchange(false)) return;
    for (int m = 0; m < kModes; ++m) {
        uint32_t frames = 0, one = g.shown[m][0];
        std::string late;
        for (int k = 0; k < kLong; ++k) {
            frames += g.shown[m][k];
            if (k > 0 && g.shown[m][k] != 0)
                late += (late.empty() ? "" : ", ") + std::to_string(k + 1) + (k == kLong - 1 ? "+ vsyncs: " : " vsyncs: ") + std::to_string(g.shown[m][k]);
        }
        if (frames != 0)
            std::printf("[flips] mode %d: %u frames shown, %u of them one vsync%s%s\n", m == kModes - 1 ? -1 : m, frames, one, late.empty() ? "" : "; ", late.c_str());
    }
    std::string line;
    for (uint32_t i = 0; i < g.late_n; ++i) {
        line += " " + std::to_string(g.late[i].frame) + "/" + std::to_string(g.late[i].mode == kModes - 1 ? -1 : g.late[i].mode) + ":" + std::to_string(g.late[i].vsyncs);
        if (line.size() > 180 || i + 1 == g.late_n) std::printf("[flips] late, game frame/mode:vsyncs%s\n", line.c_str()), line.clear();
    }
}
