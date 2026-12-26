// Exercise the embedded Oozla face without a disc, window or GPU.
#include <ui/atlas.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

int main() {
    for (int scale : {2, 3, 4, 6, 8}) {
        for (int first : {1, 2, 3}) {
            std::vector<uint32_t> source(256 * 128);
            source[first * 256 + 5] = 0x80808080; // A identifies the sheet
            // A noisy halo in I's old bitmap must not become a wide stem.
            std::fill_n(source.begin() + 8 * 256 + 128, 9, 0x60808080);
            const auto page = rac1::ui_atlas::render_font(source, scale);
            const int cell = scale * 16;
            auto ink = [&](int row, int col, int y) {
                unsigned sum = 0;
                for (int x = 0; x < cell; ++x)
                    sum += page[(row * cell + y) * 256 * scale + col * cell + x] >> 24;
                return sum;
            };
            auto top = [&](int row, int col) {
                for (int y = 0; y < cell; ++y)
                    if (ink(row, col, y) > 16) return y;
                return -1;
            };
            const int cap = top(0, 7), y = cap + 2 * scale;
            const int stems = ink(0, 7, y), bar = ink(0, 8, y);
            const int offset = first == 1 ? 3 : first == 2 ? 2 : 0;
            if (cap < 0 || top(0, 8) != cap || top(0, 12) != cap || top(2, 11) != cap ||
                !bar || std::abs(stems - 2 * bar) > stems / 10 ||
                top(2, 0) != top(2, 6) + offset * scale || top(3, 1) != top(2, 0)) {
                std::fprintf(stderr, "Misaligned Oozla at %dx, sheet %d\n", scale, first);
                return 1;
            }
        }
    }
}
