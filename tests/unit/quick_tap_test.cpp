#include <game/enhance/quick_tap.hpp>
#include <cstdio>
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (false)
int main() {
    using rac1::QuickTap;
    QuickTap q;
    auto all = [](unsigned){ return true; };
    for (int n = 1; n <= 16; ++n) {
        for (int i = 0; i < n; ++i)
            CHECK(q.update(i == 0, true, false, 9) == (i == 8 ? QuickTap::Wheel : QuickTap::Wait));
        CHECK(q.update(false, false, true, 9) == (n < 9 ? QuickTap::Tap : QuickTap::Wait));
    }
    q.update(true, true, false, 9);
    CHECK(q.update(false, false, false, 9) == QuickTap::Wait);
    CHECK(q.update(false, false, true, 9) == QuickTap::Wait);
    q.observe(1);
    CHECK(!q.choose(3, all));
    q.observe(2);
    q.observe(3);
    for (unsigned i : {2,1,3,2,1,3}) {
        CHECK(q.choose(3, all) == i);
        q.observe(i);
    }
    for (unsigned i : {2,3,2,3}) {
        CHECK(q.choose(2, all) == i);
        q.observe(i);
    }
    CHECK(q.choose(3, [](unsigned i){ return i != 2; }) == 1);
    q.observe(1);
    CHECK(q.choose(3, all) == 3);
    q.observe(4);
    CHECK(q.choose(3, all) == 1);
    CHECK(!q.choose(3, [](unsigned){ return false; }));
}
