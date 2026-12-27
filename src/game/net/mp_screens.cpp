// src/game/net/mp_screens.cpp - see mp_screens.h.
#include "mp_screens.h"

#include "mp_painter.h"
#include "mp_texts.h"
#include "net_play.h"

#if RAC1_SCREEN_SHARE
#include <glad/glad.h>
#include <rac/screen/grab_gl.h>
#include <rac/screen/grab_vk.h>
#include <rac/screen/windows.h>
#include <runtime/vk/vk_context.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>

namespace rac1::mp {

#if RAC1_SCREEN_SHARE
namespace {
using rac::screen::Windows;

uint64_t clock_us() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::mutex g_lock;  // windows, people, sharing, mark
Windows g_windows;
std::vector<ScreenPerson> g_people;
bool g_sharing = false;
int g_watchers = 0, g_mark = -1;
bool g_mouse_near = false;  // the cursor is free and moved lately: the marks are shown
uint64_t g_mouse_at = 0;
std::string g_layout_given;

// the game's thread's own
ScreensNow g_now;

// the drawing thread's own
rac::screen::VkGrab g_vk_grab;
rac::screen::GlGrab g_gl_grab;
HdPainter g_paint;

const ScreenPerson* person(uint8_t member) {
    for (const ScreenPerson& p : g_people)
        if (p.member == member) return &p;
    return nullptr;
}

void take_picture(int x, int y, int vw, int vh) {
    rac::net::ScreenFeed& feed = net_play_screen_feed();
    const uint64_t now = clock_us();
    const auto give = [&](const uint8_t* px, int gw, int gh, int stride, bool bgra) {
        feed.give(px, gw, gh, stride, now, bgra, true, static_cast<float>(vw) / static_cast<float>(vh));  // (both renderers': the first row the bottom one)
    };
    // (due() is asked again a few frames before the last one has come: one at a time)
    static uint64_t last = 0;
    const bool due = feed.due(now) && now - last >= 60'000;
    if (rac1::vk::is_active()) {
        if (due && g_vk_grab.take(rac1::vk::main_color_image(), x, y, vw, vh)) last = now;
        g_vk_grab.read(give);
    } else {
        if (due && g_gl_grab.take(0, x, y, vw, vh)) last = now;
        g_gl_grab.read(give);
    }
}

// a picture as a texture of the 2D's: by its number, so that each is uploaded once
std::shared_ptr<const gs::TexImage> texture(const std::shared_ptr<const rac::net::ScreenPicture>& p) {
    static std::vector<std::pair<uint64_t, std::shared_ptr<const gs::TexImage>>> kept;
    for (const auto& [n, t] : kept)
        if (n == p->number) return t;
    auto t = std::make_shared<gs::TexImage>();
    t->id = (1ull << 60) | (0x5cull << 48) | p->number;  // (1 at the top: the host's own, no mod's; mrp_2d.cpp)
    t->w = p->w, t->h = p->h;
    t->px.resize(static_cast<size_t>(p->w) * p->h);
    for (size_t i = 0; i < t->px.size(); ++i) {
        const uint8_t* q = &p->rgba[i * 4];
        t->px[i] = q[0] | q[1] << 8 | q[2] << 16 | 0x80000000u;
    }
    if (kept.size() >= 8) kept.erase(kept.begin());
    kept.emplace_back(p->number, t);
    return t;
}
int power_of(int v) {
    int n = 0;
    while ((1 << n) < v) ++n;
    return n;
}

void draw_windows() {
    using Box = HdPainter::Box;
    const uint64_t now = clock_us();
    const bool marks = g_mouse_near && now - g_mouse_at < 2'500'000;
    for (const rac::screen::Window& w : g_windows.all()) {
        const Box b{w.x, w.y, w.w, w.h};
        const ScreenPerson* who = person(w.id);
        const auto colour = who != nullptr ? HdPainter::Ink(int(HdPainter::Ink::kPlayer1) + (who->colour & 3)) : HdPainter::Ink::kText;
        g_paint.rect({b.x - 2, b.y - 2, b.w + 4, b.h + 4}, 0x60000000);
        g_paint.rect({b.x - 1, b.y - 1, b.w + 2, b.h + 2}, g_mark == w.id ? 0x806affff : 0x80485f5f);
        g_paint.rect(b, 0x80141010);
        if (const auto picture = net_play_screen_feed().picture(w.id)) {
            // (its own shape kept in the window's: the window follows it at the next game frame)
            g_paint.rect(b, 0x80808080);
            gs::Primitive& p = g_paint.frame.prims.back();
            p.tex = texture(picture);
            p.st.prim = 0x116 | 0x40;
            const int tw = power_of(picture->w), th = power_of(picture->h);
            p.st.tex0 = 1 | (static_cast<uint64_t>(tw) << 26) | (static_cast<uint64_t>(th) << 30);  // (the colours alone: opaque)
            p.st.tex1 = 0x60;
            p.st.clamp = 5;
            p.v[0].u = 0, p.v[0].v = 0;
            p.v[1].u = static_cast<float>(1 << tw), p.v[1].v = static_cast<float>(1 << th);
        } else {
            g_paint.label({b.x + 6, b.y + b.h / 2 - 9, b.w - 12, 18}, txt(Txt::kScreenWaiting), HdPainter::Ink::kMuted, .8f);
        }
        if (who != nullptr) {
            const float tall = std::clamp(b.h * .12f, 11.f, 17.f), wide = std::min(b.w, g_paint.measure(who->name) * tall / 15 + 14);
            g_paint.rect({b.x, b.y + b.h - tall, wide, tall}, 0x60141010);
            g_paint.rect({b.x, b.y + b.h - tall, 2, tall}, 0x80485f5f);
            g_paint.label({b.x + 6, b.y + b.h - tall, wide - 8, tall}, who->name, colour, .9f * tall / 16, false);
        }
        const Windows::Part over = marks ? g_windows.over(w.id) : Windows::Part::kNone;
        if (over != Windows::Part::kNone) {
            float x = 0, y = 0;
            g_windows.cross(w, x, y);
            g_paint.rect({x - 8, y - 8, 16, 16}, over == Windows::Part::kClose ? 0x80404ac8 : 0x70141010);
            g_paint.label({x - 8, y - 8, 16, 16}, "X", HdPainter::Ink::kFocus, .8f);
        }
        if (over != Windows::Part::kNone || g_mark == w.id) {
            float x = 0, y = 0;
            g_windows.corner(w, x, y);
            const float sx = x > w.x + 1 ? -1.f : 1.f, sy = y > w.y + 1 ? -1.f : 1.f;
            const uint32_t c = over == Windows::Part::kCorner || g_mark == w.id ? 0x806affff : 0x80aab4b4;
            g_paint.rect({sx > 0 ? x : x - 12, sy > 0 ? y : y - 2, 12, 2}, c);
            g_paint.rect({sx > 0 ? x : x - 2, sy > 0 ? y : y - 12, 2, 12}, c);
        }
    }
}

// this machine's screen is on others': always said on it, small
void draw_sharing(float width) {
    if (!g_sharing) return;
    char s[96];
    std::snprintf(s, sizeof s, txt(Txt::kScreenSharing), g_watchers);
    const float w = g_paint.measure(s) * .8f + 24;
    const HdPainter::Box b{(width - w) / 2, 430, w, 14};
    g_paint.rect(b, 0x50141010);
    g_paint.rect({b.x + 6, b.y + 5, 5, 5}, g_watchers > 0 ? 0x804040f0 : 0x80808080);
    g_paint.label({b.x + 15, b.y, b.w - 18, b.h}, s, HdPainter::Ink::kText, .66f, false);
}
}  // namespace

const ScreensNow& screens_update(std::vector<ScreenPerson> people, std::vector<std::string>& news) {
    const std::vector<uint8_t> before = g_now.shared;
    g_now = net_play_screens();
    std::lock_guard<std::mutex> lock(g_lock);
    g_people = std::move(people);
    g_sharing = g_now.sharing;
    g_watchers = g_now.watchers;
    const auto in = [](const std::vector<uint8_t>& v, uint8_t m) { return std::find(v.begin(), v.end(), m) != v.end(); };
    for (const uint8_t m : g_now.shared)
        if (!in(before, m))
            if (const ScreenPerson* p = person(m)) news.push_back(p->name);
    uint8_t closed = 0;
    while (g_windows.take_closed(closed)) net_play_screen_watch(closed, false);
    for (const uint8_t m : g_now.watched) {
        if (!g_windows.is_open(m) && net_play_screen_watching(m)) g_windows.open(m);
        if (const auto p = net_play_screen_feed().picture(m)) g_windows.shape(m, p->aspect);
    }
    for (const rac::screen::Window& w : std::vector<rac::screen::Window>(g_windows.all()))
        if (!in(g_now.watched, w.id)) g_windows.close(w.id);  // (its owner stopped, or left)
    if (g_mark >= 0 && !g_windows.is_open(static_cast<uint8_t>(g_mark))) g_mark = -1;
    return g_now;
}
void screens_share(bool on) { net_play_screen_offer(on); }
void screens_watch(uint8_t member, bool on) {
    net_play_screen_watch(member, on);
    std::lock_guard<std::mutex> lock(g_lock);
    if (on && net_play_screen_watching(member)) g_windows.open(member);
    else g_windows.close(member);
}
bool screens_watched(uint8_t m) { return std::find(g_now.watched.begin(), g_now.watched.end(), m) != g_now.watched.end(); }
bool screens_shared_by(uint8_t m) { return std::find(g_now.shared.begin(), g_now.shared.end(), m) != g_now.shared.end(); }
void screens_move(uint8_t m, float dx, float dy) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_windows.move(m, dx, dy);
}
void screens_grow(uint8_t m, float dh) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_windows.grow(m, dh);
}
void screens_corner(uint8_t m) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_windows.next_corner(m);
}
bool screens_low(uint8_t m) {
    std::lock_guard<std::mutex> lock(g_lock);
    for (const rac::screen::Window& w : g_windows.all())
        if (w.id == m) return w.y + w.h / 2 > 224;
    return false;
}
void screens_mark(int m) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_mark = m;
}
std::string screens_layout(bool& changed) {
    std::lock_guard<std::mutex> lock(g_lock);
    std::string s = g_windows.layout();
    changed = s != g_layout_given && !g_windows.holding() && g_mark < 0;
    if (changed) g_layout_given = s;
    return s;
}
void screens_set_layout(const std::string& s) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_windows.set_layout(s);
    g_layout_given = g_windows.layout();
}
bool screens_held() {
    std::lock_guard<std::mutex> lock(g_lock);
    return g_windows.holding();
}
bool screens_any() {
    std::lock_guard<std::mutex> lock(g_lock);
    return !g_windows.all().empty();
}

void screens_present(int w, int h, int x, int y, int vw, int vh) {
    if (vw <= 0 || vh <= 0) return;
    take_picture(x, y, vw, vh);
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_windows.all().empty() && !g_sharing) return;
    // the menus' units over the whole window, not its 4:3 middle: a wide screen's sides are the windows' too
    const float width = std::round(448.f * static_cast<float>(w) / static_cast<float>(h));
    g_windows.screen(width, 448);
    if (!g_paint.prepare()) return;
    draw_windows();
    draw_sharing(width);
    gs::Viewport vp;
    vp.x = 0, vp.y = 0, vp.w = w, vp.h = h;
    mrp_2d_draw(g_paint.frame, w, h, static_cast<int>(width), 448, nullptr, &vp);
}

bool screens_mouse(float x, float y, bool down) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_windows.all().empty()) return false;
    static float was_x = 0, was_y = 0;
    if (x != was_x || y != was_y || down) g_mouse_at = clock_us(), g_mouse_near = true;
    was_x = x, was_y = y;
    return g_windows.mouse(x * g_windows.width(), y * g_windows.height(), down);
}
#else   // an engine without it: nothing is offered
const ScreensNow& screens_update(std::vector<ScreenPerson>, std::vector<std::string>&) {
    static const ScreensNow none;
    return none;
}
void screens_share(bool) {}
void screens_watch(uint8_t, bool) {}
bool screens_watched(uint8_t) { return false; }
bool screens_shared_by(uint8_t) { return false; }
void screens_move(uint8_t, float, float) {}
void screens_grow(uint8_t, float) {}
void screens_corner(uint8_t) {}
void screens_mark(int) {}
bool screens_low(uint8_t) { return false; }
std::string screens_layout(bool& changed) { return changed = false, std::string(); }
void screens_set_layout(const std::string&) {}
bool screens_held() { return false; }
bool screens_any() { return false; }
void screens_present(int, int, int, int, int, int) {}
bool screens_mouse(float, float, bool) { return false; }
#endif

}  // namespace rac1::mp
