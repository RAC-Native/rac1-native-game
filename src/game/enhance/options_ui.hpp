#pragma once
#include <cstdint>
#include <string>

namespace rac1::options_ui {
bool enabled();
struct Box {
    int x, y, w, h;
};
// Native GS coordinates are 512 wide. The host centres this viewport.
constexpr int columns = 3;
// The pause menu's list: the game's and ours, Multiplayer included.
constexpr int max_entries = 15;
// Both permutations are the same: save order Original/Modern/No Zoom,
// tab order Modern/Third Person/Lock-Strafe.
constexpr int style_index(int i) {
    return i == 0 ? 1 : i == 1 ? 0 : 2;
}
constexpr int move(int index, int count, uint32_t pad) {
    if ((pad & 0x1000) && index >= columns) return index - columns;
    if ((pad & 0x4000) && (index / columns + 1) * columns < count) return index + columns < count ? index + columns : count - 1;
    if ((pad & 0x8000) && index % columns) return index - 1;
    if ((pad & 0x2000) && index % columns != 2 && index + 1 < count) return index + 1;
    return index;
}
constexpr int spread(int w, int h) {
    if (h <= 0 || w * 3 <= h * 4) return 0;
    int extra = (w * 3 - h * 4) * 6 / h;
    return extra > 14 ? 14 : extra;
}
constexpr Box tile(int i, int n, int extra) {
    int cols = n < 3 ? n : 3;
    int rows = (n + 2) / 3, pitch = rows > 4 ? 56 : rows > 3 ? 66 : 86;
    int last = n - i / 3 * 3, across = last < cols ? last : cols;
    int stride = 150 + extra;
    return {256 - across * stride / 2 + (i % 3) * stride + 3, 210 - rows * pitch / 2 + i / 3 * pitch + 3, stride - 6, pitch - 6};
}
constexpr uint32_t gameplay_page = 0x000f0800;
constexpr uint32_t gameplay_widget = gameplay_page + 0x100;
int32_t gameplay_text();
int32_t updates_text();
void resize(int w, int h);
void reset();
void begin_projection(uint32_t ms);
void remember(uint32_t ms, int x, int y, int w, int h);
void surface(int x, int y, int w, int h, uint32_t d, int pulse);
bool update(uint32_t ms);
bool active(uint32_t ms);
bool draw(uint32_t ms);
int setting(int id, int delta = 0);
std::string value(int id);
std::string binding(int section, int row, int field);
void step(int section, int row, int dir, bool confirm);
bool poll();
}  // namespace rac1::options_ui
