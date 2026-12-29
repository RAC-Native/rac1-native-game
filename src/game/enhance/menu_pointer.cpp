// The mouse in the game's own menus: see src/host/menu_pointer.h and docs/menu-mouse.md. Not a port.
#include <game/ovl/player_parts.h>
#include <game/enhance/mp_menu.h>
#include <host/menu_pointer.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/ovl/pause_menu.h>
#include <game/ovl/vendor_screens.h>
#include <rac/ui/menu.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace rac1 {
extern bool g_menu_room;  // pause_menu.cpp: the menu under way is a room's player's own (room_menu.h)
namespace mp {
bool players_on();
}
namespace options_ui {  // (options_ui.cpp: its grids are no widgets of the game's)
bool pointer_chosen(uint32_t ms, uint32_t& owner, int32_t& index);
void pointer_choose(uint32_t ms, uint32_t owner, int32_t index);
void pointer_style(uint32_t ms, int tab);
}  // namespace options_ui
}  // namespace rac1

namespace rac1::menu_pointer {
namespace {
using rac::ui::Choice;
using rac::ui::Item;
using rac::ui::Rect;
constexpr uint32_t PAD = 0x0013c940;
constexpr uint32_t CROSS = 0x40, CIRCLE = 0x20, TRIANGLE = 0x10, UP = 0x1000, RIGHT = 0x2000, DOWN = 0x4000, LEFT = 0x8000, L1 = 4, R1 = 8;
constexpr uint32_t SLOT_CHOSEN = 0x0015ee34;  // the save slot last chosen (save_menus.cpp)
constexpr uint32_t VENDOR_OWNER = 1;
// the widgets' updates, as Veldin's
constexpr uint32_t W_LIST = 0x00278840, W_SETTINGS = 0x0027ef00, W_SWITCHES = 0x0027ea70, W_SOUND = 0x0027a778, W_GRID = 0x002794a0,
                   W_ICONS = 0x00277a58, W_SAVE = 0x00280bd0, W_LOAD = 0x00280f20, W_NEW = 0x00281200, W_PLANET = 0x00279aa8,
                   W_SKETCHBOOK = 0x0027f9b0, W_EPILOGUE = 0x0027fa98;

rac::ui::Pointer g_pointer;
std::atomic<int64_t> g_seen{-1000000};  // when a menu last ran (ms)
std::atomic<bool> g_over{false};
std::mutex g_view_lock;
struct View {
    float x = 0.0f, y = 0.0f, w = 1.0f, h = 1.0f, xscale = 1.0f, lines = 416.0f;
} g_view;

rac::ui::Menu g_menu;
uint32_t g_page = 0;
uint32_t g_was_w = 0;
int32_t g_was = 0;
uint32_t g_drag_w = 0;
int32_t g_drag_row = 0;
float g_drag = -1.0f;
int32_t g_vendor_to = -1, g_vendor_dir = 0, g_vendor_left = 0;  // an entry of the Vendor's list on its way to the cursor

int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
bool log_on() {
    static const bool on = std::getenv("RAC1_POINTER_LOG") != nullptr;
    return on;
}

// (testing) RAC1_SIM_POINTER=<n>:<x>,<y>[l|r|u|d|p|o];...: at the menus' n-th frame (frame() counted) the pointer is at x, y of the
// frame (512 wide), or with @<k> / #<k> at the middle of the page's k-th item / button, and l clicks, r right-clicks, u / d turn the wheel, p presses the left button and o lets it go
void simulate() {
    static const char* s = std::getenv("RAC1_SIM_POINTER");
    if (s == nullptr) return;
    static int n = 0;
    static bool held = false;
    ++n;
    rac::ui::Mapping m;
    m.view = {0.0f, 0.0f, 512.0f, static_cast<float>(lw(0x0013e504))};
    m.canvas_h = m.view.h;
    g_pointer.set_mapping(m);
    g_pointer.set_active(true);
    for (const char* p = s; p != nullptr && *p != 0; p = std::strchr(p, ';'), p = p != nullptr ? p + 1 : p) {
        int at = 0, used = 0, k = 0;
        float x = 0.0f, y = 0.0f;
        if (std::sscanf(p, "%d:", &at) < 1 || at != n) continue;
        char of[2] = {};
        if (std::sscanf(p, "%d:%1[@#]%d%n", &at, of, &k, &used) == 3) {
            const Item* to = nullptr;
            for (const Item& i : g_menu.items())
                if ((i.kind == Item::Kind::kButton) == (of[0] == '#') && k-- == 0) to = &i;
            if (to == nullptr) {
                std::printf("[pointer] menu frame %d: no such item\n", n);
                continue;
            }
            x = to->box.x + to->box.w * 0.5f, y = to->box.y + to->box.h * 0.5f;
        } else if (std::sscanf(p, "%d:%f,%f%n", &at, &x, &y, &used) < 3) {
            continue;
        }
        const char what = p[used];
        g_pointer.sample(0.0, 0.0, held, false, true);  // (so that the first place is a movement)
        g_pointer.sample(x, y, held, false, true);
        if (what == 'l' || what == 'p') g_pointer.sample(x, y, held = true, false, true);
        if (what == 'l' || what == 'o') g_pointer.sample(x, y, held = false, false, true);
        if (what == 'r') g_pointer.sample(x, y, false, true, true), g_pointer.sample(x, y, false, false, true);
        if (what == 'u') g_pointer.wheel(1.0);
        if (what == 'd') g_pointer.wheel(-1.0);
        std::printf("[pointer] menu frame %d: %.0f, %.0f %c\n", n, x, y, what > ' ' ? what : '.');
    }
}

// Off with several players (as the Options grid): their menus are pages of their own, already for the mouse (mp_page.cpp). But the
// game's own pause menu, map and Vendor that a player opens alone online (room_menu.cpp) are this window's: they run on this
// machine's copy of the memory, so what the mouse presses there never reaches the world the players share
bool menus_on() { return !mp::players_on() || g_menu_room; }

rac::ui::PointerFrame take() {
    g_seen.store(now_ms(), std::memory_order_relaxed);
    simulate();
    return g_pointer.take();
}

void press(uint32_t bits) {
    player_parts_need(kPartPad);
    if (bits == 0) return;
    if (log_on()) std::printf("[pointer] press %x\n", bits);
    for (const uint32_t o : {0x1a4u, 0x1b4u, 0x1c4u}) sw(PAD + o, lwu(PAD + o) | bits);
}

uint32_t kind(uint32_t w) { return w != 0 ? ovl_code_to_veldin(lwu(w)) : 0u; }

// where a widget keeps its selection, 0 none
uint32_t selection(uint32_t w) {
    switch (kind(w)) {
        case W_LIST:
        case W_SOUND: return w + 0x40;
        case W_SETTINGS:
        case W_SWITCHES: return w + 0x38;
        case W_GRID:
        case W_ICONS: return w + 0x3c;
        case W_SAVE:
        case W_LOAD:
        case W_NEW: return SLOT_CHOSEN;
        default: return 0;
    }
}

// the widgets the pad can go to from `from`, by their links (the lists' above and below, the grids' four)
bool reachable(uint32_t from, uint32_t to) {
    uint32_t seen[14] = {from};
    int n = 1;
    for (int i = 0; i < n; ++i) {
        if (seen[i] == to) return true;
        const uint32_t k = kind(seen[i]);
        const uint32_t first = k == W_LIST ? 0x38u : 0x4cu, last = k == W_LIST ? 0x3cu : k == W_GRID ? 0x58u : 0u;
        for (uint32_t o = first; o <= last; o += 4) {
            const uint32_t next = lwu(seen[i] + o);
            bool known = next == 0;
            for (int j = 0; j < n; ++j) known = known || seen[j] == next;
            if (!known && n < 14) seen[n++] = next;
        }
    }
    return false;
}

void choose(uint32_t page, uint32_t focused, const Item& i) {
    const uint32_t at = selection(i.owner);
    if (at == 0) return;
    if (i.owner != focused) {
        if (lwu(page + 0x80) != 0 || !reachable(focused, i.owner)) return;
        sw(page + 0x80, i.owner);  // (the game's own change of focus, at the end of this update)
        sw(at, static_cast<uint32_t>(i.index));
        return;
    }
    g_was_w = i.owner;
    g_was = lw(at);
    sw(at, static_cast<uint32_t>(i.index));
}

void add(Item::Kind kind, uint32_t owner, int32_t index, Rect box, uint32_t action, Rect track = {}) {
    Item i;
    i.kind = kind;
    i.owner = owner;
    i.index = index;
    i.box = box;
    i.action = action;
    i.track = track;
    g_menu.add(i);
}
// a box in widget w's own pixels, on the frame and cut to the widget
Rect on_frame(uint32_t w, float x, float y, float bw, float bh) {
    const float wx = static_cast<float>(lw(w + 0x18)), wy = static_cast<float>(lw(w + 0x1c));
    const float ww = static_cast<float>(lw(w + 0x20)), wh = static_cast<float>(lw(w + 0x24));
    const float x0 = std::max(x, 0.0f), y0 = std::max(y, 0.0f), x1 = std::min(x + bw, ww), y1 = std::min(y + bh, wh);
    return {wx + x0, wy + y0, x1 - x0, y1 - y0};
}
void log_items(uint32_t page) {
    static uint32_t shown = 0;
    static size_t shown_n = 0;
    if (!log_on() || (page == shown && g_menu.items().size() == shown_n) || g_menu.items().empty()) return;
    shown = page;
    shown_n = g_menu.items().size();
    std::printf("[pointer] page %x:\n", page);
    for (const Item& i : g_menu.items())
        std::printf("[pointer]   %x #%d kind %d action %x: %.0f %.0f %.0f x %.0f\n", i.owner, i.index, static_cast<int>(i.kind), i.action, i.box.x, i.box.y, i.box.w, i.box.h);
}
}  // namespace

// --- the host's thread ---

rac::ui::Pointer& pointer() { return g_pointer; }
bool open() { return g_pointer.enabled() && now_ms() - g_seen.load(std::memory_order_relaxed) < 200; }
bool over_item() { return g_over.load(std::memory_order_relaxed); }
void view(float x, float y, float w, float h, float xscale, float lines) {
    std::lock_guard<std::mutex> lock(g_view_lock);
    g_view = {x, y, w, h, xscale, lines};
}
rac::ui::Mapping mapping(float window_w, float window_h) {
    std::lock_guard<std::mutex> lock(g_view_lock);
    rac::ui::Mapping m;
    m.view = {g_view.x * window_w, g_view.y * window_h, g_view.w * window_w, g_view.h * window_h};
    m.canvas_h = g_view.lines;
    m.xscale = g_view.xscale;
    return m;
}

// --- the game's thread ---

void begin() { g_menu.clear(); }
void item(uint32_t w, int32_t index, float x, float y, float bw, float bh, uint32_t action) {
    add(Item::Kind::kChoice, w, index, on_frame(w, x, y, bw, bh), action);
}
void button(uint32_t w, float x, float y, float bw, float bh, uint32_t action) {
    add(Item::Kind::kButton, w, 0, on_frame(w, x, y, bw, bh), action);
}
void legend(uint32_t w, uint32_t text, float x, float y, float bw, float bh) {
    uint32_t c = lbu(text);
    while (c == ' ') c = lbu(++text);
    if (log_on()) {
        static uint32_t seen[64];
        static int n = 0;
        if (std::find(seen, seen + n, text) == seen + n && n < 64) {
            seen[n++] = text;
            std::printf("[pointer] legend %x: <%02x>", w, c);
            for (int i = 1; i < 40 && lbu(text + static_cast<uint32_t>(i)) != 0; ++i) std::putchar(std::isprint(static_cast<int>(lbu(text + static_cast<uint32_t>(i)))) != 0 ? static_cast<int>(lbu(text + static_cast<uint32_t>(i))) : '?');
            std::putchar('\n');
        }
    }
    const uint32_t action = c == 0x10 ? CROSS : c == 0x11 ? CIRCLE : c == 0x12 ? TRIANGLE : 0u;
    if (action != 0) button(w, x, y, bw, bh, action);
}
void slider(uint32_t w, int32_t index, float x, float y, float bw, float bh, float track_x, float track_w) {
    add(Item::Kind::kSlider, w, index, on_frame(w, x, y, bw, bh), 0, on_frame(w, track_x, y, track_w, bh));
}
void item_at(uint32_t owner, int32_t index, float x, float y, float bw, float bh, uint32_t action) {
    add(Item::Kind::kChoice, owner, index, {x, y, bw, bh}, action);
}
void button_at(uint32_t owner, float x, float y, float bw, float bh, uint32_t action) {
    add(Item::Kind::kButton, owner, 0, {x, y, bw, bh}, action);
}
int32_t was(uint32_t w, int32_t now) { return g_was_w == w ? g_was : now; }
float dragged(uint32_t w, int32_t index) { return g_drag_w == w && g_drag_row == index ? g_drag : -1.0f; }

void frame(uint32_t ms) {
    g_was_w = g_drag_w = 0;
    if (!menus_on()) return;
    const rac::ui::PointerFrame p = take();
    const uint32_t page = lwu(ms + 4), focused = page != 0 ? lwu(page + 0x40) : 0u;
    // (not over a page change, nor while the card works: M+0x128)
    if (page != g_page || focused == 0 || lw(ms) == 1 || lwu(ms + 8) != 0 || lw(ms + 0x128) != 0) {
        g_page = page;
        g_menu.cancel();
        g_over.store(false, std::memory_order_relaxed);
        return;
    }
    log_items(page);
    Choice now;
    const bool ours = options_ui::pointer_chosen(ms, now.owner, now.index);
    if (!ours) {
        now.owner = focused;
        const uint32_t at = selection(focused);
        now.index = at != 0 ? lw(at) : -1;
    }
    const uint32_t k = ours ? 0u : kind(focused);
    const rac::ui::Step s = g_menu.step(p, now, k == W_PLANET);
    g_over.store(g_menu.over_item(), std::memory_order_relaxed);
    if (s.drag) {
        g_drag_w = s.item.owner;
        g_drag_row = s.item.index;
        g_drag = s.level;
    }
    if (s.choose) {
        if (log_on()) std::printf("[pointer] choose %x #%d\n", s.item.owner, s.item.index);
        if (ours) options_ui::pointer_choose(ms, s.item.owner, s.item.index);
        else choose(page, focused, s.item);
    }
    uint32_t bits = 0;
    if (s.back) bits |= TRIANGLE;
    if (s.scroll != 0) {
        const bool up = s.scroll < 0;
        if (k == W_PLANET) bits |= up ? L1 : R1;
        else if (k == W_SKETCHBOOK || k == W_EPILOGUE) bits |= up ? CIRCLE : CROSS;
        else bits |= up ? UP : DOWN;
    }
    if (s.confirm) {
        const uint32_t a = s.item.action;
        if ((a & kOwn) == 0) {
            bits |= a != 0 ? a : CROSS;
        } else if ((a & 0xffff0000u) == kRing) {
            sw(s.item.owner + 0x50, a & 7u);
            moby_sound_start(1, 0x11, lwu(s.item.owner + 0x14));
        } else if ((a & 0xffff0000u) == kMultiplayer) {
            mp_menu_pointer(a & 0xffffu);
        } else if ((a & 0xffff0000u) == kStyle) {
            options_ui::pointer_style(ms, static_cast<int>(a & 3u));
        }
    }
    press(bits);
}

// The Vendor's screens: a click on an entry brings it to the cursor (the list's own Left / Right, a press every other
// frame: the wheel of 8 entries and more turns), a click on the one there buys it; the wheel is Left / Right.
void vendor_frame() {
    using namespace vendor;
    if (!menus_on()) return;
    const rac::ui::PointerFrame p = take();
    if (lw(VS + STATE) != 1 || lw(CLOSING) != 0 || lw(OPENING) != 0) {
        g_menu.cancel();
        g_vendor_to = -1;
        g_over.store(false, std::memory_order_relaxed);
        return;
    }
    log_items(VENDOR_OWNER);
    const int32_t step = lw(VS + STEP), cursor = lw(VS + CURSOR);
    const rac::ui::Step s = g_menu.step(p, {VENDOR_OWNER, cursor});
    g_over.store(g_menu.over_item(), std::memory_order_relaxed);
    uint32_t bits = 0;
    if (s.back) bits |= TRIANGLE;
    if (s.scroll != 0) bits |= (s.scroll < 0) == (step != 0) ? RIGHT : LEFT;  // (the list: down is the next; a quantity: up is more)
    if (s.confirm) {
        const uint32_t a = s.item.action;
        if ((a & kOwn) == 0) {
            bits |= a;
        } else if (step == 0) {
            const int32_t to = static_cast<int32_t>(a & 0xffu), n = lw(VS + COUNT);
            if (to == cursor) {
                bits |= CROSS;
            } else if (n > 0) {
                g_vendor_to = to;
                g_vendor_left = 120;
                const int32_t ahead = (to - cursor + n) % n;
                g_vendor_dir = n < 8 ? (to > cursor ? 1 : -1) : ahead * 2 <= n ? 1 : -1;
            }
        }
    }
    if (bits != 0 || step != 0 || (lwu(PAD + 0x1c4) & (LEFT | RIGHT | CROSS | TRIANGLE)) != 0) g_vendor_to = -1;
    if (g_vendor_to >= 0) {
        if (cursor == g_vendor_to || --g_vendor_left <= 0) g_vendor_to = -1;
        else if ((g_vendor_left & 1) == 0) bits |= g_vendor_dir > 0 ? RIGHT : LEFT;
    }
    press(bits);
}

void answer_frame(uint32_t owner, bool& yes) {
    if (!menus_on()) return;
    auto step = g_menu.step(take(), {owner, yes ? 0 : 1});
    g_over.store(g_menu.over_item(), std::memory_order_relaxed);
    if (step.back) press(TRIANGLE);
    else if (step.item.owner == owner) {
        if (step.choose || step.confirm) yes = step.item.index == 0;
        if (step.confirm) press(CROSS);
    }
}

void screen_frame(uint32_t accept) {
    if (!menus_on()) return;
    const rac::ui::PointerFrame p = take();
    g_menu.clear();
    const rac::ui::Step s = g_menu.step(p, {}, true);
    g_over.store(false, std::memory_order_relaxed);
    press((s.back ? TRIANGLE : 0u) | (s.confirm ? accept : 0u));
}

}  // namespace rac1::menu_pointer
