// src/game/net/mp_screens.cpp - see mp_screens.h.
#include "mp_screens.h"

#include "mp_game_chat.h"
#include "mp_painter.h"
#if defined(__WIIU__)
#include "mp_page.h"

#include <cstdio>
#include <cstdlib>
#endif
#include "net_play.h"

#include <glad/glad.h>
#include <rac/screen/grab_gl.h>
#include <rac/screen/grab_vk.h>
#include <rac/screen/place_gl.h>
#include <rac/screen/place_vk.h>
#include <runtime/vk/vk_context.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

namespace rac1::mp {
namespace {
uint64_t clock_us() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::mutex g_lock;  // everything here but the drawing thread's own
GameChat g_chat;
ScreensSay g_say;
int g_window_w = 0, g_window_h = 0;  // as last drawn
float g_aspect = 16.0f / 9;
uint64_t g_mouse_at = 0;  // the cursor is free and moved then
std::string g_layout_given;
std::vector<HdPainter::Target> g_targets;  // of the last picture
ChatItem g_clicked;
std::atomic<bool> g_beside{false};

// the drawing thread's own
rac::screen::VkGrab g_vk_grab;
rac::screen::GlGrab g_gl_grab;
rac::screen::VkPlace g_vk_place;
rac::screen::GlPlace g_gl_place;
HdPainter g_paint;

float canvas_width() { return g_window_h > 0 ? std::round(448.f * static_cast<float>(g_window_w) / static_cast<float>(g_window_h)) : 448.f * 16 / 9; }

void take_picture(int x, int y, int vw, int vh) {
    rac::net::ScreenFeed& feed = net_play_screen_feed();
    const uint64_t now = clock_us();
    const auto give = [&](const uint8_t* px, int gw, int gh, int stride, bool bgra) {
        feed.give(px, gw, gh, stride, now, bgra, true, static_cast<float>(vw) / static_cast<float>(vh));  // (both renderers': the first row the bottom one)
    };
    int tw = 0, th = 0;
    const auto one = [&](auto& grab, auto&& source) {
        if (feed.size(vw, vh, tw, th) && grab.free_slot() && feed.claim(now)) grab.take(source(), x, y, vw, vh, tw, th);
        grab.read(give);
    };
    if (rac1::vk::is_active()) one(g_vk_grab, []() -> auto& { return rac1::vk::main_color_image(); });
    else one(g_gl_grab, [] { return GLuint{0}; });
}

// the game's picture to its place, the rest of the window dark
void place_picture(int w, int h, int x, int y, int vw, int vh, const rac::ui::mp::ChatView& v) {
    const float s = static_cast<float>(h) / v.canvas.h;
    const int tw = std::min(static_cast<int>(std::lround(v.game.w * s)), vw), th = std::min(static_cast<int>(std::lround(v.game.h * s)), vh);
    const int tx = std::clamp(static_cast<int>(std::lround(v.game.x * s)), 0, w - tw), ty = std::clamp(h - static_cast<int>(std::lround(v.game.y * s)) - th, 0, h - th);
    if (rac1::vk::is_active()) g_vk_place.put(rac1::vk::main_color_image(), x, y, vw, vh, tx, ty, tw, th, .02f, .025f, .035f);
    else g_gl_place.put(0, x, y, vw, vh, tx, ty, tw, th, .02f, .025f, .035f);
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

ScreensPlace part(const rac::ui::mp::Box& b) {
    const rac::ui::mp::Box& all = g_chat.view().canvas;
    if (!(all.w > 0) || !(b.w > 0)) return {};
    return {b.x / all.w, b.y / all.h, b.w / all.w, b.h / all.h};
}
}  // namespace

#if defined(__WIIU__)
// The one screen the GamePad shows (page_chat_watch), asked for while it is there and no longer: nothing else is watched on the console, and nothing of
// its own is ever sent. Small pictures (320 x 180, 15 a second: 4 ms each of a core that has the time; RAC1_WIIU_WATCH=low, medium: larger ones)
static void watch_for_pad(rac::net::ScreenShare& share) {
    static const rac::net::ScreenQuality quality = [] {
        const char* const e = std::getenv("RAC1_WIIU_WATCH");
        return e != nullptr ? rac::net::screen_quality_from(e) : rac::net::ScreenQuality::kSaver;
    }();
    static uint64_t told = 0;
    const int want = page_chat_watched();
    for (const rac::ui::mp::ChatTile& t : g_chat.view().tiles) {
        const uint8_t m = t.who.member;
        const bool on = !t.who.self && m == want && t.shares;
        if (on != share.watching(m)) {
            if (on) share.watch_as(m, quality);
            share.watch(m, on);
            told = clock_us();
            std::printf("[mp] screen: member %d's %s\n", m, on ? "asked for" : "no longer");
        } else if (on && clock_us() - told > 10'000'000) {
            told = clock_us();
            const rac::net::ScreenFlow f = share.coming(m);
            std::printf("[mp] screen: member %d's, %d x %d, %d a second, %d kbit/s, %d%% lost, %.1f ms a picture\n", m, f.w, f.h, f.per_second, f.kbps, f.loss, f.ms);
        }
    }
}
#endif

ChatHold::ChatHold() : lock_(g_lock) {}
GameChat* ChatHold::operator->() const { return &g_chat; }
GameChat& ChatHold::operator*() const { return g_chat; }

void screens_update(const std::vector<ChatPerson>& people, ScreensSay say, std::vector<std::string>& news) {
    net_play_with_screens([&](rac::net::ScreenShare* share, bool host_lacks) {
        std::lock_guard<std::mutex> lock(g_lock);
        g_say = std::move(say);
        g_say.host_lacks = host_lacks;
        g_chat.update(people, share, clock_us());
        g_chat.lay(canvas_width(), 448, std::max(g_window_h, 1), g_aspect, &net_play_screen_feed());
        g_beside = g_chat.view().game.w < g_chat.view().canvas.w - .5f || g_chat.view().game.h < g_chat.view().canvas.h - .5f;
#if defined(__WIIU__)
        g_beside = false;  // (no tiles over the television's picture)
        if (share != nullptr) watch_for_pad(*share);
#endif
        std::string name;
        while (g_chat.take_news(name)) news.push_back(name);
    });
}
bool screens_clicked(ChatItem& item) {
    std::lock_guard<std::mutex> lock(g_lock);
    item = g_clicked;
    g_clicked = {};
    return item.act != ChatAct::kNone;
}
bool screens_low(uint8_t m) {
    std::lock_guard<std::mutex> lock(g_lock);
    const rac::screen::Window* w = g_chat.windows().find(m);
    return w != nullptr && w->y + w->h / 2 > 224;
}
std::string screens_layout(bool& changed) {
    std::lock_guard<std::mutex> lock(g_lock);
    std::string s = g_chat.windows().layout();
    changed = s != g_layout_given && !g_chat.windows().holding() && g_say.place < 0;
    if (changed) g_layout_given = s;
    return s;
}
void screens_set_layout(const std::string& s) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_chat.windows().set_layout(s);
    g_layout_given = g_chat.windows().layout();
}
bool screens_held() {
    std::lock_guard<std::mutex> lock(g_lock);
    return g_chat.windows().holding();
}
bool screens_any() {
    std::lock_guard<std::mutex> lock(g_lock);
    return !g_chat.windows().all().empty();
}
bool screens_beside() { return g_beside.load(std::memory_order_relaxed); }
ScreensPlace screens_game() {
    std::lock_guard<std::mutex> lock(g_lock);
    return part(g_chat.view().game);
}
ScreensPlace screens_page() {
    std::lock_guard<std::mutex> lock(g_lock);
    return part(g_chat.view().page);
}

void screens_present(int w, int h, int x, int y, int vw, int vh) {
    if (vw <= 0 || vh <= 0) return;
    take_picture(x, y, vw, vh);
    std::lock_guard<std::mutex> lock(g_lock);
    g_window_w = w, g_window_h = h, g_aspect = static_cast<float>(vw) / static_cast<float>(vh);
    g_targets.clear();
    const rac::ui::mp::ChatView& v = g_chat.view();
    const bool sharing = !v.tiles.empty() && v.tiles.front().shares;
    if (!v.session || (v.strip.w <= 0 && g_chat.windows().all().empty() && !sharing)) return;
    if (screens_beside()) place_picture(w, h, x, y, vw, vh, v);
    if (!g_paint.prepare()) return;
    game_chat_draw(g_paint, {g_chat, g_say, clock_us() - g_mouse_at < 2'500'000, [](uint8_t member, int& pw, int& ph) -> std::shared_ptr<const gs::TexImage> {
                                 const auto p = net_play_screen_feed().picture(member);
                                 if (p == nullptr) return nullptr;
                                 pw = p->w, ph = p->h;
                                 return texture(p);
                             }});
    g_targets = std::move(g_paint.targets);
    g_paint.targets.clear();
    gs::Viewport vp;
    vp.x = 0, vp.y = 0, vp.w = w, vp.h = h;
    // (over the whole window, not the pages' 4:3: a wide screen's sides are the tiles' too)
    mrp_2d_draw(g_paint.frame, w, h, static_cast<int>(v.canvas.w), 448, nullptr, &vp);
}

bool screens_mouse(float x, float y, bool down) {
    std::lock_guard<std::mutex> lock(g_lock);
    static float was_x = 0, was_y = 0;
    static bool was_down = false;
    const bool moved = x != was_x || y != was_y, pressed = down && !was_down;
    was_x = x, was_y = y, was_down = down;
    const rac::ui::mp::ChatView& v = g_chat.view();
    if (!v.session) return false;
    if (moved || down) g_mouse_at = clock_us();
    const float cx = x * v.canvas.w, cy = y * v.canvas.h;
    const auto in = [&](const HdPainter::Box& b) { return cx >= b.x && cx < b.x + b.w && cy >= b.y && cy < b.y + b.h; };
    if (!v.open) return g_chat.windows().mouse(cx, cy, down) || (v.strip.w > 0 && in(v.strip));
    // (the last one drawn is on top)
    for (size_t i = g_targets.size(); i-- > 0;) {
        if (!in(g_targets[i].box)) continue;
        ChatItem item = chat_item(g_targets[i].action);
        if (item.act == ChatAct::kNone) {  // (a tile itself: on its choices, none of them pressed)
            if (const auto of = g_chat.choices(item.member); pressed && !of.empty()) g_chat.focus(of.front());
            return true;
        }
        if (moved || pressed) g_chat.focus(item);
        if (pressed) g_clicked = item;
        return true;
    }
    return in(v.strip);
}

}  // namespace rac1::mp
