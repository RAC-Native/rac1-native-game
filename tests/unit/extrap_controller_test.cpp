#include <host/extrap_controller.h>
#include <cstdio>

int main() {
    using namespace rac1::display;
    int errors = 0;
    auto check = [&](bool ok, int step) {
        if (!ok) {
            ++errors;
            std::fprintf(stderr, "controller failure at step %d\n", step);
        }
    };
    Cadence schedule;
    for (int hz : {75, 120, 144, 165, 180, 240, 360, 480, 540, 960}) {
        int pictures = 0;
        for (int step = 1; step <= 60; ++step) {
            const int n = schedule.pictures(hz);
            pictures += n;
            check(n >= 1 && n <= (hz + 59) / 60 && pictures == hz * step / 60, step);
        }
    }
    check(picture_rate(60, 240, true) == 60 && picture_rate(30, 240, false) == 60, 2);  // as without
    check(picture_rate(120, 240, true) == 120 && picture_rate(240, 144, true) == 144 && picture_rate(240, 144, false) == 240, 3);
    check(picture_rate(0, 360, true) == 360 && picture_rate(0, 59.94, false) == 60 && picture_rate(120, 60, true) == 60, 4);
    check(picture_rate(0, 1000, false) == 60 * MOST_PICTURES, 5);
    Cost cost;
    for (int i = 0; i < 80; ++i) cost.add(1);
    cost.add(81);
    check(cost.hi() < 2, 80);
    for (int i = 0; i < 16; ++i) cost.tick();
    check(!cost.any, 96);
    for (int cap : {2, 3, 4, 6, 8, 16}) {
        Controller c;
        for (int i = 0; i < 360; ++i) {
            int k = c.choose(cap, i == 190 || i < 8);
            check(k > 0 && k <= cap && (cap == 3 || cap % k == 0), i);
            if (i >= 120) check(k == cap, i);
        }
    }
    Controller c;
    check(!c.rephase(3.2) && c.rephase(3.1), 0);
    check(!c.rephase(4) && !c.rephase(6), 1);
    Controller delayed;
    int probes = 0;
    for (int i = 0; i < 120; ++i)
        if (delayed.choose(2, true) > 1) ++probes;
    check(probes > 6 && probes < 30, 120);
    int k = 1, overloaded = 0;
    for (int i = 0; i < 1800; ++i) {
        k = c.choose(4, k > 2);
        overloaded += k > 2;
        check(k >= 2, i);
    }
    check(overloaded <= 54, 1800);
    return errors != 0;
}
