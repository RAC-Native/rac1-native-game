#pragma once

#include <algorithm>
#include <cmath>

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

// Every step gets its own picture at the usual time. Distribute the
// remaining pictures over 60 steps with less than one picture of error.
// The carried slots divide their own step evenly.
class Cadence {
    int remainder = 0, rate = 0;
public:
    int pictures(int hz) {
        if (rate != hz) {
            rate = hz;
            remainder = 0;
        }
        remainder += hz;
        const int n = remainder / 60;
        remainder %= 60;
        return n;
    }
};

// Judge the GPU by missed deadlines and fence waits. The cost of the
// first few frames at idle clocks is a poor predictor of sustained cost.
// Trials are still subject to the per-picture deadline in the host.
class Controller {
    double last_late = 0;
    int limit = 0, k = 1, elapsed = 0, misses = 0, wait = 0, backoff = 20;
public:
    // A fixed phase offset between the simulation and the host pacer
    // isn't accumulating delay. Re-anchor only after two late presents
    // at normal speed, never in response to a single slow frame.
    bool rephase(double late_ms) {
        const bool stable = late_ms > 3 && last_late > 3 && std::abs(late_ms - last_late) < .5;
        last_late = stable ? 0 : late_ms;
        return stable;
    }

    int choose(int requested, bool bad) {
        if (requested != limit) {
            *this = {};
            limit = requested;
            k = limit == 3 || limit % 2 == 0 ? 2 : 1;
            return k;
        }
        ++elapsed;
        misses += bad;
        if (misses >= 6 && k > 1) {
            do { --k; } while (limit != 3 && limit % k);
            wait = backoff;
            backoff = std::min(600, backoff * 2);
            elapsed = misses = 0;
        } else if (elapsed >= 20) {
            if ((k == 1 || misses <= 1) && k < limit && !wait) {
                do { ++k; } while (limit != 3 && limit % k);
            } else if (misses <= 1 && k == limit) {
                backoff = 20;
            }
            elapsed = misses = 0;
        }
        if (wait) --wait;
        return k;
    }
};
} // namespace rac1::display
