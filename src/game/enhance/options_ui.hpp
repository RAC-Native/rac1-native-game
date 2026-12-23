#pragma once
#include <cstdint>
#include <string>

namespace rac1::options_ui {
bool enabled();  // the new pages (Controls, Display, Graphics, Gameplay, the questions)
bool grid();     // the Options page as a grid (the Grid Menu row), else the game's list
bool asking();
uint32_t screen_answer(uint32_t key, uint32_t affirmative);
void screen_choices(uint32_t key, int y);
void end_answer();
uint32_t answer(uint32_t ms, uint32_t buttons);
struct Box {
    int x, y, w, h;
};
// Native GS coordinates are 512 wide. The host centres this viewport.
constexpr int columns = 3;
// The pause menu's list: the game's and ours, Multiplayer included.
constexpr int max_entries = 15;
// The Aiming byte (0 Original, 1 Modern, 2 Modern Centred, 3 Lock-Strafe) and
// the tabs (Modern, Third Person, Lock-Strafe): Modern's view is a row.
constexpr int style_tab(int aiming) {
    return aiming == 0 ? 1 : aiming == 3 ? 2 : 0;
}
constexpr int style_aiming(int tab) {
    return tab == 0 ? 1 : tab == 1 ? 0 : 3;
}
// The Style page's rows under the tabs: how many, and their step (a line of
// help under them).
constexpr int style_rows(int tab, bool centred = false) {
    return tab == 0 ? (centred ? 4 : 5) : tab == 1 ? 1 : 6;
}
constexpr int style_pitch(int tab) {
    return tab == 0 ? 21 : tab == 1 ? 45 : 19;
}
constexpr Box style_box(int tab, int extra, bool centred = false) {
    const int h = (style_rows(tab, centred) + 1) * style_pitch(tab) + (tab == 2 ? 12 : 15);
    return {48 - extra, tab == 2 ? 139 : tab == 0 ? 285 - h : 167, 416 + 2 * extra, h};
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
// Display and Graphics share the ten native widget slots. Keep their hit areas
// inside the list while the side margins expand on a wide viewport.
constexpr Box value_list(int extra) { return {30 - extra, 72, 452 + 2 * extra, 213}; }
constexpr Box value_help(int extra) { return {30 - extra, 291, 452 + 2 * extra, 55}; }
// The Skins page of the pause menu: its card, and Ratchet beside it.
constexpr Box skin_card(int extra) { return {30 - extra, 72, 246 + extra, 213}; }
constexpr Box skin_model(int extra) { return {282, 72, 200 + extra, 213}; }
constexpr Box value_row(Box list, int i) { return {list.x + 8, list.y + 12 + i * 19, list.w - 16, 19}; }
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
std::string prompt(int row, const char* pad);
std::string binding(int section, int row, int field);
void step(int section, int row, int dir, bool confirm);
bool poll();
}  // namespace rac1::options_ui
