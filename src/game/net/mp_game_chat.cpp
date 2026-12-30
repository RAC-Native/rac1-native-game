// src/game/net/mp_game_chat.cpp - see mp_game_chat.h.
#include "mp_game_chat.h"
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_buttons.h>
#endif

#include "mp_texts.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rac1::mp {
namespace {
using rac::net::ScreenQuality;
using rac::ui::mp::ChatLayout;
using rac::ui::mp::ChatSide;
using rac::ui::mp::ChatTile;
using rac::ui::mp::ChatView;
using Box = HdPainter::Box;
using Ink = HdPainter::Ink;

constexpr uint32_t kDark = 0x80141010, kEdge = 0x80485f5f, kChosen = 0x806affff, kLive = 0x804040f0;
constexpr uint32_t kPlayers[] = {0x80ffb67a, 0x808886ff, 0x808fff97, 0x80ef9aff};

Ink ink_of(int colour) { return Ink(int(Ink::kPlayer1) + (colour & 3)); }
uint32_t faded(uint32_t c, float by) { return (c & 0xffffff) | static_cast<uint32_t>(static_cast<float>(c >> 24) * std::clamp(by, 0.f, 1.f)) << 24; }

void frame(HdPainter& paint, const Box& b, uint32_t colour, float t) {
    paint.rect({b.x - t, b.y - t, b.w + 2 * t, t}, colour);
    paint.rect({b.x - t, b.y + b.h, b.w + 2 * t, t}, colour);
    paint.rect({b.x - t, b.y, t, b.h}, colour);
    paint.rect({b.x + b.w, b.y, t, b.h}, colour);
}

int power_of(int v) {
    int n = 0;
    while ((1 << n) < v) ++n;
    return n;
}
void image(HdPainter& paint, const Box& b, const std::shared_ptr<const gs::TexImage>& t, int w, int h) {
    paint.rect(b, 0x80808080);
    gs::Primitive& p = paint.frame.prims.back();
    p.tex = t;
    p.st.prim = 0x116 | 0x40;
    const int tw = power_of(w), th = power_of(h);
    p.st.tex0 = 1 | (static_cast<uint64_t>(tw) << 26) | (static_cast<uint64_t>(th) << 30);  // (the colours alone: opaque)
    p.st.tex1 = 0x60;
    p.st.clamp = 5;
    p.v[0].u = 0, p.v[0].v = 0;
    p.v[1].u = static_cast<float>(1 << tw), p.v[1].v = static_cast<float>(1 << th);
}

Txt quality_text(ScreenQuality q) {
    constexpr Txt names[] = {Txt::kGcAuto, Txt::kGcSaver, Txt::kGcLow, Txt::kGcMedium, Txt::kGcHigh, Txt::kGcBest};
    return names[static_cast<int>(q)];
}
Txt act_text(ChatAct a, const ChatTile* t) {
    switch (a) {
    case ChatAct::kShare: return Txt::kGcShare;
    case ChatAct::kShareQuality: return Txt::kGcShareQuality;
    case ChatAct::kShareSmooth: return Txt::kGcSmooth;
    case ChatAct::kWatchQuality: return Txt::kGcWatchQuality;
    case ChatAct::kWatchAll: return Txt::kGcWatchAll;
    case ChatAct::kLayout: return Txt::kGcLayout;
    case ChatAct::kSide: return Txt::kGcSide;
    case ChatAct::kText: return Txt::kGcText;
    case ChatAct::kWatch: return t != nullptr && t->watched ? Txt::kScreenClose : Txt::kScreenWatch;
    case ChatAct::kLarge: return t != nullptr && t->large ? Txt::kGcSmall : Txt::kGcLarge;
    case ChatAct::kQuality: return Txt::kGcQuality;
    case ChatAct::kPlace: return Txt::kScreenPlace;
    case ChatAct::kRemove: return Txt::kRemove;
    case ChatAct::kNone: break;
    }
    return Txt::kCount;
}
// a choice's value, none: it is an action
Txt value_text(const GameChat& chat, ChatAct a, const ChatTile* t) {
    const GameChat::Settings& s = chat.settings_now();
    constexpr Txt layouts[] = {Txt::kGcBeside, Txt::kGcOver, Txt::kGcHidden}, sides[] = {Txt::kGcBottom, Txt::kGcRight, Txt::kGcLeft};
    const auto yes = [](bool on) { return on ? Txt::kHdOn : Txt::kHdOff; };
    switch (a) {
    case ChatAct::kShare: return yes(!chat.view().tiles.empty() && chat.view().tiles.front().shares);
    case ChatAct::kShareQuality: return quality_text(s.share);
    case ChatAct::kShareSmooth: return yes(s.smooth);
    case ChatAct::kWatchQuality: return quality_text(s.watch);
    case ChatAct::kWatchAll: return yes(s.watch_all);
    case ChatAct::kLayout: return layouts[static_cast<int>(s.layout)];
    case ChatAct::kSide: return sides[static_cast<int>(s.side)];
    case ChatAct::kQuality: return t != nullptr && t->takes ? quality_text(*t->takes) : Txt::kGcAsOthers;
    default: return Txt::kCount;
    }
}
Txt help_text(ChatAct a) {
    switch (a) {
    case ChatAct::kShare: return Txt::kGcHelpShare;
    case ChatAct::kShareQuality: return Txt::kGcHelpShareQuality;
    case ChatAct::kShareSmooth: return Txt::kGcHelpSmooth;
    case ChatAct::kWatchQuality:
    case ChatAct::kQuality: return Txt::kGcHelpWatchQuality;
    case ChatAct::kWatchAll: return Txt::kGcHelpWatchAll;
    case ChatAct::kLayout: return Txt::kGcHelpLayout;
    default: return Txt::kCount;
    }
}

void tile(HdPainter& paint, const GameChatPicture& p, const ChatTile& t) {
    const ChatView& v = p.chat.view();
    const Box& b = t.box;
    const bool focus = v.open && v.focus.member == t.who.member;
    if (!t.game) {  // (the game's picture is in it: nothing over that)
        paint.rect(b, kDark);
        int w = 0, h = 0;
        const auto picture = t.watched && p.picture ? p.picture(t.who.member, w, h) : nullptr;
        if (picture != nullptr) {
            image(paint, t.picture, picture, w, h);
        } else {
            char s[96];
            const char* what = txt(t.watched ? Txt::kScreenWaiting : t.shares ? Txt::kGcShares : Txt::kGcNotShared);
            if (t.who.self && t.shares) std::snprintf(s, sizeof s, txt(Txt::kScreenWatching), t.watchers), what = s;
            paint.label({b.x + 6, b.y + b.h / 2 - 12, b.w - 12, 18}, what, t.shares ? Ink::kText : Ink::kMuted, .8f);
        }
    }
    frame(paint, b, focus ? kChosen : t.shares ? kLive : kEdge, focus ? 2.f : 1.f);
    // the name, and how they are reached
    const float tall = std::clamp(b.h * .16f, 12.f, 18.f), scale = .85f * tall / 16;
    paint.rect({b.x, b.y + b.h - tall, b.w, tall}, 0x68141010);
    paint.rect({b.x, b.y + b.h - tall, 3, tall}, kPlayers[t.who.colour & 3]);
    std::string about = t.who.self ? txt(Txt::kGcYou) : t.who.relay ? txt(Txt::kRelay) : "";
    if (t.who.ping_ms) about += (about.empty() ? "" : " ") + std::to_string(*t.who.ping_ms) + " ms";
    const float right = about.empty() ? 0 : std::min(b.w * .4f, paint.measure(about) * scale + 4);
    paint.label({b.x + 8, b.y + b.h - tall, b.w - right - 14, tall}, t.who.name, ink_of(t.who.colour), scale, false);
    if (right > 0) paint.label({b.x + b.w - right - 4, b.y + b.h - tall, right, tall}, about, Ink::kMuted, scale);
    // what goes or comes, while the menu is open
    if (v.open && t.flow.w > 0) {
        char s[96];
        std::snprintf(s, sizeof s, "%dx%d  %d/s  %.1f Mbit/s", t.flow.w, t.flow.h, t.flow.per_second, t.flow.kbps / 1000.0);
        paint.rect({b.x, b.y, b.w, 12}, 0x50141010);
        paint.label({b.x + 4, b.y, b.w - 8, 12}, s, Ink::kText, .6f, false);
    }
    if (!t.said.empty() && t.said_opacity > 0) {
        const float was = paint.opacity;
        paint.opacity = was * t.said_opacity;
        paint.rect({b.x, b.y + b.h - tall - 15, b.w, 15}, 0x70352a22);
        paint.label({b.x + 5, b.y + b.h - tall - 15, b.w - 10, 15}, t.said, Ink::kText, .7f, false);
        paint.opacity = was;
    }
    if (v.open && !p.chat.choices(t.who.member).empty()) paint.hit(b, chat_action({ChatAct::kNone, t.who.member}));
}

// a window over the game (ChatLayout::kOver)
void window(HdPainter& paint, const GameChatPicture& p, const rac::screen::Window& w) {
    using Windows = rac::screen::Windows;
    const Windows& windows = p.chat.windows();
    for (const ChatTile& t : p.chat.view().tiles)
        if (t.who.member == w.id) tile(paint, p, t);
    if (p.say.place == w.id) frame(paint, {w.x, w.y, w.w, w.h}, kChosen, 2);
    const Windows::Part over = p.marks ? windows.over(w.id) : Windows::Part::kNone;
    if (over != Windows::Part::kNone) {
        float x = 0, y = 0;
        windows.cross(w, x, y);
        paint.rect({x - 8, y - 8, 16, 16}, over == Windows::Part::kClose ? 0x80404ac8 : 0x70141010);
        paint.label({x - 8, y - 8, 16, 16}, "X", Ink::kFocus, .8f);
    }
    if (over != Windows::Part::kNone || p.say.place == w.id) {
        float x = 0, y = 0;
        windows.corner(w, x, y);
        const float sx = x > w.x + 1 ? -1.f : 1.f, sy = y > w.y + 1 ? -1.f : 1.f;
        const uint32_t c = over == Windows::Part::kCorner || p.say.place == w.id ? kChosen : 0x80aab4b4;
        paint.rect({sx > 0 ? x : x - 12, sy > 0 ? y : y - 2, 12, 2}, c);
        paint.rect({sx > 0 ? x : x - 2, sy > 0 ? y : y - 12, 2, 12}, c);
    }
}

void choice(HdPainter& paint, const GameChatPicture& p, const Box& b, ChatItem item, const ChatTile* t) {
    const bool on = p.chat.view().focus == item;
    paint.rect(b, on ? 0x80503a22 : 0x60352a22);
    if (on) frame(paint, b, kChosen, 1);
    const Txt value = value_text(p.chat, item.act, t);
    const char* name = txt(act_text(item.act, t));
    if (value == Txt::kCount) {
        paint.label({b.x + 4, b.y, b.w - 8, b.h}, name, on ? Ink::kFocus : Ink::kText, .8f);
    } else {
        paint.label({b.x + 4, b.y + 2, b.w - 8, b.h * .45f}, name, on ? Ink::kFocus : Ink::kMuted, .62f);
        paint.label({b.x + 4, b.y + b.h * .45f, b.w - 8, b.h * .5f}, txt(value), on ? Ink::kFocus : Ink::kText, .8f);
    }
    paint.hit(b, chat_action(item));
}

// the menu: this player's own choices, those of the tile it is on, and a line about the one it is on
void menu(HdPainter& paint, const GameChatPicture& p) {
    const ChatView& v = p.chat.view();
    const float w = std::min(v.page.w - 16, 600.f), h = 142;
    const Box b{v.page.x + (v.page.w - w) / 2, v.page.y + v.page.h - h - 8, w, h};
    paint.rect({b.x - 1, b.y - 1, b.w + 2, b.h + 2}, kEdge);
    paint.rect(b, 0x781a1212);
    paint.label({b.x + 10, b.y + 5, b.w * .6f, 18}, p.say.about, Ink::kSystem, .85f, false);
    if (!p.say.code.empty()) {
#if defined(__WIIU__)
        const std::string code = wiiu_buttons::names(p.say.keyboard ? "C  " : "Square  ") + txt(Txt::kHdCopy) + "  " + p.say.code;
#else
        const std::string code = std::string(p.say.keyboard ? "C  " : "Square  ") + txt(Txt::kHdCopy) + "  " + p.say.code;
#endif
        paint.label({b.x + b.w * .6f, b.y + 5, b.w * .4f - 10, 18}, code, Ink::kFocus, .8f);
    }
    const auto row = [&](const std::vector<ChatItem>& items, float y, float tall, const ChatTile* t) {
        if (items.empty()) return;
        const float each = std::min((b.w - 20 + 4) / static_cast<float>(items.size()), 118.f);
        float x = b.x + 10;
        for (const ChatItem& i : items) choice(paint, p, {x, y, each - 4, tall}, i, t), x += each;
    };
    row(p.chat.bar(), b.y + 27, 34, nullptr);
    const ChatTile* on = nullptr;
    for (const ChatTile& t : v.tiles)
        if (t.who.member == v.focus.member) on = &t;
    if (on != nullptr) row(p.chat.choices(on->who.member), b.y + 65, 32, on);
    else if (!v.available) paint.label({b.x + 10, b.y + 70, b.w - 20, 18}, txt(p.say.host_lacks ? Txt::kScreenHostLacks : Txt::kScreenNone), Ink::kMuted, .8f);
    if (const Txt help = help_text(v.focus.act); help != Txt::kCount) paint.label({b.x + 10, b.y + 100, b.w - 20, 17}, txt(help), Ink::kText, .75f, false);
    const std::string keys = p.say.keyboard ? std::string("Enter  ") + txt(Txt::kHdSelect) + "     Tab  " + txt(Txt::kHdChat) + "     Esc  " + txt(Txt::kBack)
#if defined(__WIIU__)
                                            : wiiu_buttons::names("X  ") + txt(Txt::kHdSelect) + wiiu_buttons::names("     Select  ") + txt(Txt::kHdChat) + wiiu_buttons::names("     Triangle  ") + txt(Txt::kBack);
#else
                                            : std::string("X  ") + txt(Txt::kHdSelect) + "     Select  " + txt(Txt::kHdChat) + "     Triangle  " + txt(Txt::kBack);
#endif
    paint.label({b.x + 10, b.y + 120, b.w - 20, 17}, keys, Ink::kSystem, .75f, false);
}
}  // namespace

int chat_action(ChatItem item) { return 1 + static_cast<int>(item.act) * 256 + item.member; }
ChatItem chat_item(int action) { return {static_cast<ChatAct>((action - 1) / 256), static_cast<uint8_t>((action - 1) & 255)}; }

void game_chat_draw(HdPainter& paint, const GameChatPicture& p) {
    const ChatView& v = p.chat.view();
    if (v.strip.w > 0 && v.over && !v.windows) paint.rect(v.strip, faded(0x60100c0c, v.shown));
    for (const bool large : {false, true})
        for (const ChatTile& t : v.tiles)
            if (t.box.w > 0 && t.large == large && !(v.windows && p.chat.windows().is_open(t.who.member))) tile(paint, p, t);
    if (v.windows)
        for (const rac::screen::Window& w : p.chat.windows().all()) window(paint, p, w);
    if (v.open) return menu(paint, p);
    if (p.say.place >= 0) {  // a window being placed: only what the buttons do, out of its way
        const rac::screen::Window* w = p.chat.windows().find(static_cast<uint8_t>(p.say.place));
        const bool low = w != nullptr && w->y + w->h / 2 > 224;
        const Box b{v.canvas.w / 2 - 185, low ? 20.f : 384.f, 370, 44};
        paint.rect(b, 0x781a1212);
#if defined(__WIIU__)
        paint.label({b.x + 9, b.y + 3, 352, 19}, std::string(txt(Txt::kScreenMove)) + "       " + (p.say.keyboard ? "PgUp / PgDn  " : wiiu_buttons::names("L1 / R1  ")) + txt(Txt::kScreenSize),
#else
        paint.label({b.x + 9, b.y + 3, 352, 19}, std::string(txt(Txt::kScreenMove)) + "       " + (p.say.keyboard ? "PgUp / PgDn  " : "L1 / R1  ") + txt(Txt::kScreenSize),
#endif
                    Ink::kSystem, .8f);
        paint.label({b.x + 9, b.y + 22, 352, 19},
#if defined(__WIIU__)
                    wiiu_buttons::names(p.say.keyboard ? "Space  " : "Square  ") + txt(Txt::kScreenCorner) + "       " + wiiu_buttons::names(p.say.keyboard ? "Enter  " : "X  ") + txt(Txt::kHdOK),
#else
                    std::string(p.say.keyboard ? "Space  " : "Square  ") + txt(Txt::kScreenCorner) + "       " + (p.say.keyboard ? "Enter  " : "X  ") + txt(Txt::kHdOK),
#endif
                    Ink::kSystem, .8f);
    }
    // this machine's screen is on others': always said on it, small
    if (!v.tiles.empty() && v.tiles.front().shares && v.strip.w <= 0) {
        char s[96];
        std::snprintf(s, sizeof s, txt(Txt::kScreenSharing), v.tiles.front().watchers);
        const float w = paint.measure(s) * .8f + 24;
        const Box b{(v.canvas.w - w) / 2, 430, w, 14};
        paint.rect(b, 0x50141010);
        paint.rect({b.x + 6, b.y + 5, 5, 5}, v.tiles.front().watchers > 0 ? kLive : 0x80808080);
        paint.label({b.x + 15, b.y, b.w - 18, b.h}, s, Ink::kText, .66f, false);
    }
}

}  // namespace rac1::mp
