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
    // pictures at equal distances at any rate, each one's place in its step the time it is shown at, all of them in a second
    for (int hz : {61, 75, 90, 100, 120, 144, 165, 180, 240, 360, 480, 540, 960})
        for (int spacing : spacings(hz)) {
            Cadence schedule;
            int pictures = 0, last = -spacing;
            for (int step = 0; step < 600; ++step) {
                const StepPlan p = schedule.step(hz, spacing);
                check(p.count >= 1 && p.first >= 0 && p.first < hz && p.next_first() >= 0 && p.fraction(p.count - 1) < 1, step);
                if (hz % 60 == 0 && hz % spacing == 0) check(p.first == 0 && p.count == hz / spacing, step);
                for (int j = 0; j < p.count; ++j, ++pictures) {
                    const int t = step * hz + p.at(j);
                    check(t - last == spacing, step);
                    last = t;
                }
            }
            check(pictures == (600 * hz + spacing - 1) / spacing, hz);
        }
    check(spacings(240) == std::vector<int>{60, 120, 240} && spacings(144) == std::vector<int>{60, 120, 144} && spacings(75) == std::vector<int>{60, 75}, 1);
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
    for (int hz : {75, 120, 144, 165, 180, 240, 360, 480, 960}) {
        Controller c;
        for (int i = 0; i < 360; ++i) {
            const int s = c.choose(hz, i == 190 || i < 8);
            check(s >= 60 && s <= hz, i);
            if (i >= 200) check(s == 60, i);
        }
    }
    Controller c;
    check(!c.rephase(3.2) && c.rephase(3.1), 0);
    check(!c.rephase(4) && !c.rephase(6), 1);
    Controller delayed;
    int probes = 0;
    for (int i = 0; i < 120; ++i)
        if (delayed.choose(120, true) < 120) ++probes;
    check(probes > 6 && probes < 30, 120);
    int s = 240, overloaded = 0;
    for (int i = 0; i < 1800; ++i) {
        s = c.choose(240, s < 120);
        overloaded += s < 120;
        check(s <= 120, i);
    }
    check(overloaded <= 54, 1800);
    return errors != 0;
}
