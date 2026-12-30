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

// Judge the GPU by missed deadlines and fence waits. The cost of the
// first few frames at idle clocks is a poor predictor of sustained cost.
// Trials are still subject to the per-picture deadline in the host.
class Controller {
    int limit = 0, k = 1, elapsed = 0, misses = 0, wait = 0, backoff = 20;
public:
    int choose(int requested, bool bad) {
        if (requested != limit) {
            *this = {};
            limit = requested;
            k = limit % 2 == 0 ? 2 : 1;
            return k;
        }
        ++elapsed;
        misses += bad;
        if (misses >= 6 && k > 1) {
            do { --k; } while (limit % k);
            wait = backoff;
            backoff = std::min(600, backoff * 2);
            elapsed = misses = 0;
        } else if (elapsed >= 20) {
            if (misses <= 1 && k < limit && !wait) {
                do { ++k; } while (limit % k);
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
