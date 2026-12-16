#include <game/enhance/hud_accents.hpp>
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (false)

int main() {
    using namespace rac1::hud_accents;
    for (int cap : {1, 5, 40, 100, 999, 65535}) {
        for (int width = 0; width < 128; ++width) {
            CHECK(remaining(width, 0, cap) == 0);
            CHECK(remaining(width, cap, cap) == width);
            CHECK(remaining(width, cap + 1, cap) == width);
            int last = 0;
            for (int ammo = 0; ammo <= cap; ammo += 1 + cap / 500) {
                const int amount = remaining(width, ammo, cap);
                CHECK(amount >= last && amount <= width);
                last = amount;
            }
        }
    }
    for (int alpha : {0, 1, 32, 128}) {
        int count = 0;
        bool valid = true;
        focus([&](int x, int y, int w, int h, uint32_t, int a) {
            valid &= a == alpha && x >= -18 && x + w <= 19 && y >= -18 && y + h <= 19;
            ++count;
        }, 0, 0, alpha);
        CHECK(valid && count == (alpha ? 8 : 0));
        count = 0;
        gauge([&](int x, int y, int w, int h, uint32_t, int a) {
            valid &= a <= alpha && x >= -1 && x + w <= 65 && y >= -1 && y + h <= 3;
            ++count;
        }, 0, 0, 64, 25, 100, alpha);
        CHECK(valid && count == (alpha ? 6 : 0));
    }
}
