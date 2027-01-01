#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace rac1::display {
// The sums used to report cost include hitches. For scheduling, bound a
// single sample's influence and forget a cost we can no longer observe.
struct Cost {
    double mean = 0, dev = 0;
    bool any = false;
    int age = 0;
    void add(double v) {
        age = 0;
        if (!any) {
            mean = std::min(v, 4.0);
            dev = mean * .25;
            any = true;
            return;
        }
        const double change = std::min(v - mean, std::max(1.0, mean));
        dev += .1 * (std::abs(change) - dev);
        mean += .1 * change;
    }
    void tick() {
        if (any && ++age > 15) *this = {};
    }
    double hi() const { return mean + 1.5 * dev; }
};

// The pictures a second the Frame Rate Cap asks for (0: the monitor's own rate), 60 when there is none to add. With V-Sync
// never more than the monitor shows: each picture would wait for a refresh and the game's steps would come late.
constexpr int MOST_PICTURES = 16;  // (a step: 960 a second)
inline int picture_rate(int cap, double display_hz, bool vsync) {
    const int shown = static_cast<int>(std::lround(display_hz));
    int hz = cap == 0 ? shown : cap;
    if (vsync) hz = std::min(hz, shown);
    return std::clamp(hz, 60, 60 * MOST_PICTURES);
}

// Times in ticks of 1 / (60 hz) s: a step of the game is hz ticks, the pictures of a rate of hz are 60 apart. So any rate has its
// pictures at equal distances, and each one's place in its step (ticks / hz) is the moment it is shown at, whatever the rate:
// at 144 a step has two or three, at 75 one or two, and the first of them falls on the step itself only now and then.
struct StepPlan {
    int hz = 60, first = 0, spacing = 60, count = 1;
    int at(int j) const { return first + j * spacing; }
    double fraction(int j) const { return static_cast<double>(at(j)) / hz; }
    int next_first() const { return at(count) - hz; }  // (the next step's first picture, in that step)
};
class Cadence {
    int rate = 0, next = 0;
public:
    StepPlan step(int hz, int spacing) {
        if (rate != hz || spacing == hz || hz % spacing == 0) next = 0;  // (on the step itself)
        rate = hz;
        StepPlan p{hz, next, spacing, 0};
        while (p.at(p.count) < hz) ++p.count;
        next = p.next_first();
        return p;
    }
};

// The distances between pictures the host may fall back to, the closest (all the pictures asked for) first: every second, third...
// refresh, as long as that is more than 60 a second, then the steps' own 60
inline std::vector<int> spacings(int hz) {
    std::vector<int> out;
    const int whole = hz % 60 == 0 ? hz / 60 : 0;
    for (int d = 1; 60 * d < hz; ++d)
        if (whole == 0 || whole == 3 || whole % d == 0) out.push_back(60 * d);
    out.push_back(hz);
    return out;
}

// Judge the GPU by missed deadlines and fence waits. The cost of the
// first few frames at idle clocks is a poor predictor of sustained cost.
// Trials are still subject to the per-picture deadline in the host.
class Controller {
    double last_late = 0;
    std::vector<int> ladder;
    size_t level = 0;
    int limit = 0, elapsed = 0, misses = 0, wait = 0, backoff = 20;
public:
    // A fixed phase offset between the simulation and the host pacer
    // isn't accumulating delay. Re-anchor only after two late presents
    // at normal speed, never in response to a single slow frame.
    bool rephase(double late_ms) {
        const bool stable = late_ms > 3 && last_late > 3 && std::abs(late_ms - last_late) < .5;
        last_late = stable ? 0 : late_ms;
        return stable;
    }

    // the distance between pictures (ticks) for the next step; hz: the pictures a second asked for
    int choose(int hz, bool bad) {
        if (hz != limit) {
            *this = {};
            limit = hz;
            ladder = spacings(hz);
            // (at first the slowest rate over 60 that is not more than 150 a second, else 60)
            level = ladder.size() - 1;
            if (level > 0 && ladder[level - 1] * 5 >= hz * 2) --level;
            return ladder[level];
        }
        ++elapsed;
        misses += bad;
        if (misses >= 6 && level + 1 < ladder.size()) {
            ++level;
            wait = backoff;
            backoff = std::min(600, backoff * 2);
            elapsed = misses = 0;
        } else if (elapsed >= 20) {
            if ((level + 1 == ladder.size() || misses <= 1) && level > 0 && !wait) --level;
            else if (misses <= 1 && level == 0) backoff = 20;
            elapsed = misses = 0;
        }
        if (wait) --wait;
        return ladder[level];
    }
};
} // namespace rac1::display
