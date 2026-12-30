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
    Cost cost;
    for (int i = 0; i < 80; ++i) cost.add(1);
    cost.add(81);
    check(cost.hi() < 2, 80);
    for (int i = 0; i < 16; ++i) cost.tick();
    check(!cost.any, 96);
    for (int cap : {2, 3, 4}) {
        Controller c;
        for (int i = 0; i < 360; ++i) {
            int k = c.choose(cap, i == 190 || i < 8);
            check(k > 0 && cap % k == 0, i);
            if (i >= 120) check(k == cap, i);
        }
    }
    Controller c;
    int k = 1, overloaded = 0;
    for (int i = 0; i < 1800; ++i) {
        k = c.choose(4, k > 2);
        overloaded += k > 2;
        check(k >= 2, i);
    }
    check(overloaded <= 54, 1800);
    return errors != 0;
}
