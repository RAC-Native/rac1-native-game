// No disc, game state or renderer needed. Exercise every menu size, including
// the optional Mods entry, and the partial last row in both directions.
#include <game/enhance/options_ui.hpp>
#include <array>
#include <cstdio>

using namespace rac1::options_ui;
constexpr bool overlap(Box a, Box b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}
static bool check(int n, int extra) {
    if (n > max_entries) return false;
    bool seen[max_entries] = {true};
    for (int pass = 0; pass < n; ++pass) {
        for (int i = 0; i < n; ++i) {
            if (!seen[i]) continue;
            for (auto key : {0x1000, 0x2000, 0x4000, 0x8000}) {
                int next = move(i, n, key);
                if (next < 0 || next >= n) return false;
                if ((key & 0xa000) && i / 3 != next / 3) return false;
                seen[next] = true;
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        auto box = tile(i, n, extra);
        if (!seen[i] || box.x < 10 || box.x + box.w > 502 || box.y <= 64 || box.y + box.h >= 352) return false;
        if (box.w < 144 || box.h < (n > 12 ? 50 : 60)) return false;
        for (int j = 0; j < i; ++j)
            if (overlap(box, tile(j, n, extra))) return false;
        int home = i;
        for (int k = 0; k < n; ++k) home = move(move(home, n, 0x1000), n, 0x8000);
        if (home != 0) return false;
    }
    return true;
}
int main() {
    // (every tab keeps its aiming value; both of Modern's views are its tab)
    static_assert(style_tab(style_aiming(0)) == 0 && style_tab(style_aiming(1)) == 1 && style_tab(style_aiming(2)) == 2);
    static_assert(style_tab(2) == 0 && style_aiming(1) == 0 && style_aiming(2) == 3);
    static_assert(style_box(0, 0).y + style_box(0, 0).h <= 287 && style_box(1, 0).y + style_box(1, 0).h <= 287 &&
                  style_box(2, 0).y >= 132 && style_box(2, 0).y + style_box(2, 0).h <= 297);
    // (Modern's rows, centred without the Side Offset, between the tabs and the legend)
    static_assert(style_rows(0) == 5 && style_rows(0, true) == 4);
    static_assert(style_box(0, 0).y >= 132 && style_box(0, 0, true).y > style_box(0, 0).y && style_box(0, 0, true).y + style_box(0, 0, true).h <= 287);
    static_assert(spread(640, 480) == 0 && spread(1920, 1080) == 8);
    static_assert(spread(2560, 1080) == 14 && spread(3840, 1080) == 14);
    static_assert(spread(0, 0) == 0 && spread(480, 640) == 0);
    for (int extra = 0; extra <= 14; ++extra) {
        const auto list = value_list(extra), help = value_help(extra);
        if (list.x < 10 || 2 * list.x + list.w != 512 || list.y <= 64 || overlap(list, help) ||
            help.x != list.x || help.w != list.w || help.y + help.h >= 352) return 1;
        for (int i = 0; i < 10; ++i) {
            const auto row = value_row(list, i);
            if (row.x <= list.x || row.x + row.w >= list.x + list.w || row.y <= list.y ||
                row.y + row.h >= list.y + list.h || (i && overlap(row, value_row(list, i - 1)))) return 1;
        }
    }
    for (int n = 1; n <= max_entries; ++n)
        for (int extra = 0; extra <= 14; ++extra) {
            if (!check(n, extra)) {
                std::fprintf(stderr, "Options layout failed for %d entries at margin %d\n", n, extra);
                return 1;
            }
        }
}
