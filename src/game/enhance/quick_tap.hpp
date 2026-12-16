#pragma once
#include <array>
#include <cstdint>

namespace rac1 {
// orig: (none) — one per hero. A tap rotates the list, a manual equip
// promotes the chosen item. Promoting every tap would bounce between two.
struct QuickTap {
    std::array<uint32_t, 3> recent{};
    uint32_t observed = 0, pending = 0;
    bool triple = false;
    int ticks = 0;

    void observe(uint32_t item) {
        if (!item || item == observed) return;
        observed = item;
        if (item == pending) {
            if (item == recent[2]) recent = {item, recent[0], recent[1]};
            else if (triple && recent[2]) recent = {item, recent[2], recent[0]};
            else recent = {item, recent[0], recent[2]};
        } else {
            recent = {item, recent[0], item == recent[1] ? recent[2] : recent[1]};
        }
        pending = 0;
    }

    template<class Allowed>
    uint32_t choose(int slots, Allowed allowed) {
        triple = slots == 3;
        pending = 0;
        for (int i = 1; i < slots && i < 3; ++i)
            if (recent[i] && allowed(recent[i])) return pending = recent[i];
        return 0;
    }

    enum Action { Wait, Tap, Wheel };
    Action update(bool press, bool held, bool release, int threshold) {
        if (press) ticks = 0;
        if (!press && !ticks) return Wait;
        if (!held) {
            ticks = 0;
            return release ? Tap : Wait;
        }
        if (++ticks < threshold) return Wait;
        ticks = 0;
        return Wheel;
    }
};

struct SelectDecision {
    bool open;
    bool classic;
};
SelectDecision quick_tap_decide(bool press);
}
