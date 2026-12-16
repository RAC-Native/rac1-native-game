#pragma once
#include <algorithm>
#include <cstdint>

namespace rac1 {
// orig: (none) — draw in the element's own GS range. The existing HUD
// controller supplies the anchors, slide, pulse and fades for each frame.
bool hud_accents_enabled();

namespace hud_accents {
constexpr uint32_t ice = 0xffd789, gold = 0x62ccff, danger = 0x4365ff;
constexpr int remaining(int length, int value, int capacity) {
    if (capacity <= 0 || value <= 0 || length <= 0) return 0;
    return static_cast<int>((int64_t(length) * std::min(value, capacity) + capacity - 1) / capacity);
}
template<class Rect>
void gauge(Rect draw, int x, int y, int width, int value, int capacity, int alpha) {
    if (width < 12 || capacity <= 0 || alpha < 1) return;
    const int amount = remaining(width, value, capacity);
    const auto color = int64_t(value) * 5 <= capacity ? danger : ice;
    draw(x - 1, y - 1, width + 2, 4, 0x151309, alpha * 3 / 4);
    draw(x, y, width, 2, 0x524733, alpha);
    if (amount) draw(x, y, amount, 2, color, alpha);
    else draw(x, y, width, 1, danger, alpha);
    for (int i = 1; i < 4; ++i) draw(x + width * i / 4, y, 1, 2, 0x151309, alpha);
}
template<class Rect>
void focus(Rect draw, int x, int y, int alpha) {
    if (alpha < 1) return;
    for (int i : {-1, 1}) {
        for (int j : {-1, 1}) {
            draw(x + i * 18 - (i > 0 ? 5 : 0), y + j * 18, 6, 1, ice, alpha);
            draw(x + i * 18, y + j * 18 - (j > 0 ? 5 : -1), 1, 5, ice, alpha);
        }
    }
}
void rect(int x, int y, int width, int height, uint32_t rgb, int alpha);
}
}
