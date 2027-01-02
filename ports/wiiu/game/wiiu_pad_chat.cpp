// See wiiu_pad_chat.h.
//
// Testing, by hand or by a script (RAC1_WIIU_PAD_TAPS="<game frame>:tap:<x>,<y>;<game frame>:type:<text>;...", x and y in the screen's 854 x 480, "|" in a
// text the Send key): the taps go through the same path as the finger's.
#include "wiiu_pad_chat.h"

#include "debug_menu.h"
#include "mrp_2d_gx2.h"

#include <game/net/mp_page.h>
#include <game/net/mp_painter.h>
#include <game/net/mp_texts.h>
#include <rac/net/chat.h>
#include <rac/net/screen_share.h>
#include <rac/ui/mp.h>
#include <runtime/ee/game_thread.h>

#include <gx2/enum.h>
#include <gx2/mem.h>
#include <gx2/utils.h>
#include <coreinit/memdefaultheap.h>
#include <vpad/input.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

bool rac1_wiiu_vpad(VPADStatus* out, bool menu);  // wiiu_input.cpp
void rac1_wiiu_touches_keep(bool on);
int rac1_wiiu_touches(VPADTouchData* out, int max);
bool rac1_wiiu_gamepad_there();
extern "C" unsigned rac1_whb_gfx_acquired;  // whb_gfx.c

namespace rac1 {
namespace {
namespace ui = rac::ui::mp;
using ui::Box;
using ui::Ink;
using mp::HdPainter;

constexpr float kW = 854, kH = 480;
constexpr Box kButton{784, 4, 66, 44};
constexpr Box kLines{4, 52, 846, 178};     // the messages
constexpr Box kWritten{4, 234, 846, 38};   // what is being written
constexpr float kKeysY = 276, kKeyH = 51, kKeyW = 85.4f;  // four rows of ten
constexpr float kLineH = 21, kLineScale = 1.18f, kWrittenScale = 1.3f;
constexpr float kMeasure = 1 / .83f;  // (HdPainter::measure's scale taken out)

bool wanted() {
    static const bool on = std::getenv("RAC1_WIIU_PAD_CHAT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_PAD_CHAT")) != 0;
    return on;
}

// ---- the keyboard ----
enum class Act { kType, kShift, kErase, kNumbers, kAccents, kSend };
enum class Page { kLetters, kNumbers, kAccents };
struct Key {
    Box box;
    Act act;
    std::string text;
};
Page g_page = Page::kLetters;
bool g_shift = false;
std::vector<Key> g_keys;

std::vector<std::string> letters_of(const char* s) {  // (UTF-8: a character each)
    std::vector<std::string> out;
    for (std::string_view v = s; !v.empty();) {
        size_t n = 1;
        while (n < v.size() && (static_cast<uint8_t>(v[n]) & 0xc0) == 0x80) ++n;
        out.emplace_back(v.substr(0, n));
        v.remove_prefix(n);
    }
    return out;
}
void keys_make() {
    static constexpr const char* const kRows[3][2][3] = {
        {{"qwertyuiop", "asdfghjkl'", "zxcvbnm"}, {"QWERTYUIOP", "ASDFGHJKL'", "ZXCVBNM"}},
        {{"1234567890", "-/:;()+=\"'", "!?*#%&@"}, {"1234567890", "-/:;()+=\"'", "<>[]_~$"}},
        {{"àèéìòùáíóú", "âêîôûäëïöü", "ÀÈÉÌÒÙÜ"}, {"ÀÈÉÌÒÙÁÍÓÚ", "ÂÊÎÔÛÄËÏÖÜ", "àèéìòùü"}},  // (the letters the game's font draws: no ñ, ç, ß)
    };
    g_keys.clear();
    const auto& rows = kRows[static_cast<int>(g_page)][g_shift ? 1 : 0];
    const auto put = [](int row, float column, float columns, Act act, std::string text) {
        g_keys.push_back({{column * kKeyW, kKeysY + static_cast<float>(row) * kKeyH, columns * kKeyW, kKeyH}, act, std::move(text)});
    };
    for (int r = 0; r < 2; ++r) {
        const auto keys = letters_of(rows[r]);
        for (size_t i = 0; i < keys.size(); ++i) put(r, static_cast<float>(i), 1, Act::kType, keys[i]);
    }
    const auto third = letters_of(rows[2]);
    put(2, 0, 1.5f, Act::kShift, "");
    for (size_t i = 0; i < third.size(); ++i) put(2, 1.5f + static_cast<float>(i), 1, Act::kType, third[i]);
    put(2, 8.5f, 1.5f, Act::kErase, "");
    put(3, 0, 1.2f, Act::kNumbers, g_page == Page::kNumbers ? "abc" : "123");
    put(3, 1.2f, 1.2f, Act::kAccents, g_page == Page::kAccents ? "abc" : "àèì");
    put(3, 2.4f, 1, Act::kType, ",");
    put(3, 3.4f, 2.7f, Act::kType, " ");
    put(3, 6.1f, 1, Act::kType, ".");
    put(3, 7.1f, 1, Act::kType, "?");
    put(3, 8.1f, 1.9f, Act::kSend, "");
}

// ---- what it shows ----
bool g_session = false;      // an online game with a chat is on
bool g_chat = false;         // the chat, not the game's picture (the debug menu, where it is shown, over both)
bool g_menu_before = false;  // the debug menu was shown before the session
// what of the picture is another one since it was drawn: a key under the finger is that key, not the thirty others (the whole picture takes ~10 ms of
// the main thread, a key and the written line well under one)
struct Due {
    bool all = true, lines = false, written = false;
    uint64_t keys = 0;  // (a bit each)
    bool any() const { return all || lines || written || keys != 0; }
};
Due g_due;
void key_due(int k) {
    if (k >= 0) g_due.keys |= 1ull << k;
}
uint32_t g_version = 0;
uint64_t g_said = 0, g_seen = 0;  // the messages there were; those of them that were on the screen
ui::ChatPane g_pane;
std::vector<mp::ChatPlayer> g_players;
std::string g_text;
int g_down = -1;  // the key under the finger (kOnButton, kOnLines, kOnPicture, or none)
constexpr int kOnButton = -2, kOnLines = -3, kOnPicture = -4;
// the shared screen it shows
int g_watch = -1;               // its player's member: -1 none, and nothing is asked for (page_chat_watch)
std::shared_ptr<const rac::net::ScreenPicture> g_picture;  // the last one that came
bool g_watch_due = false;       // it, or what is written over it, is another one
int g_name_frames = 0;          // the host frames its player's name stays over it
constexpr int kNameFrames = 240;

HdPainter& painter() {
    static HdPainter p;
    return p;
}
int key_at(float x, float y) {
    for (size_t i = 0; i < g_keys.size(); ++i) {
        const Box& b = g_keys[i].box;
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) return static_cast<int>(i);
    }
    return -1;
}
// who shares their screen after `member` in the players' order, and round again to itself; -1: nobody
int sharer_after(int member) {
    const size_t n = g_players.size();
    size_t from = 0;
    while (from < n && g_players[from].member != member) ++from;
    for (size_t i = 1; i <= n; ++i)
        if (const mp::ChatPlayer& w = g_players[(from < n ? from + i : i - 1) % n]; w.shares) return w.member;
    return -1;
}
void watch(int member) {
    g_watch = member;
    mp::page_chat_watch(member);
    g_picture = nullptr;
    g_name_frames = kNameFrames;
    g_watch_due = true;
    g_due.all = true;  // (the chat's picture is no longer in the colour buffer)
}
const char* screen_name(PadScreen s) {
    return s == PadScreen::kChat ? "the chat" : s == PadScreen::kWatch ? "a player's screen" : s == PadScreen::kDebug ? "the debug menu" : "the game";
}
void screen_next() {
    const PadScreen now = pad_chat_screen();
    const int shares = now == PadScreen::kChat ? sharer_after(-1) : -1;
    if (g_watch >= 0) watch(-1);
    if (now == PadScreen::kGame) g_chat = true;
    else if (shares >= 0) watch(shares);
    else if (now != PadScreen::kDebug && debug_menu_wanted()) debug_menu_show(true);
    else g_chat = false, debug_menu_show(false);
    g_due.all = true;
    std::printf("[wiiu] pad: the GamePad shows %s\n", screen_name(pad_chat_screen()));
}
void erase_last() {
    while (!g_text.empty() && (static_cast<uint8_t>(g_text.back()) & 0xc0) == 0x80) g_text.pop_back();
    if (!g_text.empty()) g_text.pop_back();
}
void key_pressed(const Key& k) {
    g_due.written = true;
    switch (k.act) {
    case Act::kType:
        if (g_text.size() + k.text.size() <= rac::net::kMaxChatText) g_text += k.text;
        if (g_page != Page::kLetters || !g_shift) return;
        g_shift = false;  // (one capital, as a telephone's)
        break;
    case Act::kErase: erase_last(); return;
    case Act::kShift: g_shift = !g_shift; break;
    case Act::kNumbers: g_page = g_page == Page::kNumbers ? Page::kLetters : Page::kNumbers, g_shift = false; break;
    case Act::kAccents: g_page = g_page == Page::kAccents ? Page::kLetters : Page::kAccents, g_shift = false; break;
    case Act::kSend:
        if (g_text.find_first_not_of(' ') != std::string::npos) mp::page_chat_say(g_text);
        g_text.clear();
        if (g_page == Page::kLetters && !g_shift) return;
        g_page = Page::kLetters, g_shift = false;
        break;
    }
    keys_make();
    g_due.keys = ~0ull;
}

// ---- the finger ----
struct Touch {
    bool on = false;
    float x = 0, y = 0;
};
Touch g_at[2];         // the last two places read: the last one, as the finger leaves the screen, is often wrong
int g_off = 0;         // the samples without the finger since it left
bool g_touching = false;
float g_drag = 0;      // the lines' scroll not done yet
int g_held_frames = 0;  // the host frames the key under the finger has been held

void touch_begin(float x, float y) {
    const auto in = [&](const Box& b) { return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h; };
    g_held_frames = 0;
    g_drag = 0;
    const PadScreen s = pad_chat_screen();
    g_down = in(kButton) ? kOnButton : s == PadScreen::kWatch ? kOnPicture : s != PadScreen::kChat ? -1 : in(kLines) ? kOnLines : key_at(x, y);
    key_due(g_down);
}
void touch_move(float x, float y) {
    if (g_down == kOnLines) {
        g_drag += y - g_at[1].y;
        if (const int n = static_cast<int>(g_drag / kLineH); n != 0) g_pane.scroll(n), g_drag -= static_cast<float>(n) * kLineH, g_due.lines = true;
        return;
    }
    if (g_down < 0) return;
    const int k = key_at(x, y);  // (the finger may slide to the key it meant)
    if (k >= 0 && k != g_down) key_due(g_down), key_due(k), g_down = k, g_held_frames = 0;
}
void touch_end() {
    const int k = g_down;
    g_down = -1;
    key_due(k);
    if (k == kOnButton) screen_next();
    else if (k == kOnPicture && g_watch >= 0) {  // the next player who shares, or the name again
        if (const int next = sharer_after(g_watch); next >= 0 && next != g_watch) watch(next);
        else g_name_frames = kNameFrames, g_watch_due = true;
    }
    else if (k >= 0 && k < static_cast<int>(g_keys.size()) && !(g_keys[static_cast<size_t>(k)].act == Act::kErase && g_held_frames > 24))
        key_pressed(Key(g_keys[static_cast<size_t>(k)]));
}
void touch(const Touch& t) {
    if (t.on) {
        g_off = 0;
        if (!g_touching) g_touching = true, g_at[0] = g_at[1] = t, touch_begin(t.x, t.y);
        else touch_move(g_at[0].x, g_at[0].y), g_at[1] = g_at[0], g_at[0] = t;
    } else if (g_touching && ++g_off >= 3) {  // (a light finger is lost for a sample now and then)
        g_touching = false;
        touch_end();
    }
}

// ---- the script of a test ----
struct Tap {
    uint64_t frame;
    float x, y;
    std::string text;
};
std::vector<Tap> g_script;
size_t g_script_at = 0, g_script_char = 0;
int g_script_step = 0;
void script_read() {
    const char* s = std::getenv("RAC1_WIIU_PAD_TAPS");
    while (s != nullptr && *s != 0) {
        const char* end = std::strchr(s, ';');
        const std::string item(s, end != nullptr ? static_cast<size_t>(end - s) : std::strlen(s));
        Tap t{};
        char* p = nullptr;
        t.frame = std::strtoull(item.c_str(), &p, 10);
        if (std::strncmp(p, ":tap:", 5) == 0 && std::sscanf(p + 5, "%f,%f", &t.x, &t.y) == 2) g_script.push_back(t);
        else if (std::strncmp(p, ":type:", 6) == 0) t.text = p + 6, g_script.push_back(t);
        s = end != nullptr ? end + 1 : nullptr;
    }
}
// a tap: four frames with the finger, four without
void script_step(uint64_t game_frame) {
    if (g_script_at >= g_script.size() || game_frame < g_script[g_script_at].frame) return;
    const Tap& t = g_script[g_script_at];
    static float x, y;
    if (g_script_step == 0) {
        x = t.x, y = t.y;
        if (!t.text.empty()) {
            const auto all = letters_of(t.text.c_str());
            const std::string& want = all[g_script_char];
            const Key* key = nullptr;
            for (const Key& k : g_keys)
                if (want == "|" ? k.act == Act::kSend : k.act == Act::kType && k.text == want) key = &k;
            if (key == nullptr) {
                if (++g_script_char >= all.size()) ++g_script_at, g_script_char = 0;
                return;
            }
            x = key->box.x + key->box.w / 2, y = key->box.y + key->box.h / 2;
        }
    }
    touch({g_script_step < 4, x, y});
    if (++g_script_step < 8) return;
    g_script_step = 0;
    if (t.text.empty() || ++g_script_char >= letters_of(t.text.c_str()).size()) ++g_script_at, g_script_char = 0;
}

// ---- the picture ----
void bitmap(HdPainter& p, float x, float y, float dot, const uint16_t (&rows)[12], uint32_t colour) {  // (sixteen dots wide, the runs of a row one box)
    for (int j = 0; j < 12; ++j)
        for (int i = 0; i < 16;) {
            if (!(rows[j] & (0x8000 >> i))) {
                ++i;
                continue;
            }
            const int from = i++;
            while (i < 16 && (rows[j] & (0x8000 >> i))) ++i;
            p.rect({x + static_cast<float>(from) * dot, y + static_cast<float>(j) * dot, static_cast<float>(i - from) * dot, dot}, colour);
        }
}
constexpr uint16_t kShiftDots[12] = {0x0180, 0x03c0, 0x07e0, 0x0ff0, 0x1ff8, 0x3ffc, 0x07e0, 0x07e0, 0x07e0, 0x07e0, 0x07e0, 0x0000};
constexpr uint16_t kEraseDots[12] = {0x0000, 0x07ff, 0x0fff, 0x1edf, 0x3f3f, 0x7f3f, 0x3edf, 0x1fff, 0x0fff, 0x07ff, 0x0000, 0x0000};
void key_draw(HdPainter& p, const Key& k, bool down) {
    const Box b{k.box.x + 2, k.box.y + 2, k.box.w - 4, k.box.h - 4};
    const bool on = (k.act == Act::kShift && g_shift) || (k.act == Act::kNumbers && g_page == Page::kNumbers) || (k.act == Act::kAccents && g_page == Page::kAccents);
    p.rect(b, down ? 0x80b8783cu : k.act == Act::kSend ? 0x805a7a24u : on ? 0x80805030u : k.act == Act::kType ? 0x80403028u : 0x802c201au);
    p.rect({b.x, b.y, b.w, 1}, 0x80786454u);
    p.rect({b.x, b.y + b.h - 2, b.w, 2}, 0x80180f0bu);
    if (k.act == Act::kShift) bitmap(p, b.x + b.w / 2 - 16, b.y + b.h / 2 - 11, 2, kShiftDots, 0x80f0f0e8u);
    else if (k.act == Act::kErase) bitmap(p, b.x + b.w / 2 - 16, b.y + b.h / 2 - 12, 2, kEraseDots, 0x80f0f0e8u);
    else if (k.act == Act::kSend) p.label(b, mp::txt(mp::Txt::kPadSend), Ink::kText, 1.45f);
    else if (k.text != " ") p.label(b, k.text, Ink::kText, k.act == Act::kType ? 1.75f : 1.25f);
}
}  // namespace

bool pad_chat_input(uint64_t game_frame) {
    mp::page_chat_touch(wanted() && rac1_wiiu_gamepad_there());
    const bool on = wanted() && mp::page_chat_on();
    if (on != g_session) {
        g_session = on;
        rac1_wiiu_touches_keep(on);
        g_touching = false, g_off = 0, g_down = -1;
        if (on) {
            static const bool once = (script_read(), true);
            (void)once;
            g_pane = {};
            g_pane.open(true);
            g_said = g_seen = 0;
            g_text.clear();
            g_page = Page::kLetters, g_shift = false;
            keys_make();
            g_menu_before = debug_menu_wanted() && debug_menu_shown();
            if (g_menu_before) debug_menu_show(false), g_chat = true;
            g_due.all = true;
        } else {
            if (g_watch >= 0) watch(-1);
            if (g_menu_before) debug_menu_show(true);
        }
        std::printf("[wiiu] pad: the online game's chat %s, the GamePad shows %s\n", on ? "is on" : "is over", screen_name(pad_chat_screen()));
    }
    if (!on) return false;
    if (const uint32_t v = mp::page_chat_version(); v != g_version) {
        g_version = v;
        for (ui::Message& m : mp::page_chat_since(g_said)) g_pane.append(std::move(m));
        g_due.lines = true;
        std::vector<mp::ChatPlayer> now = mp::page_chat_players();
        if (!std::ranges::equal(now, g_players, [](const auto& a, const auto& b) { return a.member == b.member && a.slot == b.slot && a.name == b.name; })) g_due.all = true;
        g_players = std::move(now);
        if (g_watch >= 0 && std::ranges::none_of(g_players, [](const auto& w) { return w.member == g_watch && w.shares; })) {  // (no longer shared, or gone)
            watch(-1);
            std::printf("[wiiu] pad: it is no longer shared, the GamePad shows %s\n", screen_name(pad_chat_screen()));
        }
    }
    if (static unsigned acquired = 0; acquired != rac1_whb_gfx_acquired) acquired = rac1_whb_gfx_acquired, g_due.all = g_watch_due = true;  // (the colour buffer is a new one)
    if (g_watch >= 0) {
        if (auto last = mp::page_chat_picture(g_watch); last != nullptr && last != g_picture) g_picture = std::move(last), g_watch_due = true;
        if (g_name_frames > 0 && --g_name_frames == 0) g_watch_due = true;
    }
    if (!debug_menu_wanted() && !game_thread::running()) {  // (the debug menu's read, where there is none: a screen of the game that reads no pad)
        VPADStatus v{};
        rac1_wiiu_vpad(&v, true);
    }
    VPADTouchData in[64];
    const int n = rac1_wiiu_touches(in, 64);
    for (int i = 0; i < n; ++i) {
        VPADTouchData t{};
        VPADGetTPCalibratedPoint(VPAD_CHAN_0, &t, &in[i]);  // (in 1280 x 720)
        if (!g_script.empty() || (in[i].touched != 0 && in[i].validity != 0)) continue;  // (a script's finger is the only one)
        touch({in[i].touched != 0, static_cast<float>(t.x) * kW / 1280, static_cast<float>(t.y) * kH / 720});
    }
    script_step(game_frame);
    if (g_down >= 0 && g_keys[static_cast<size_t>(g_down)].act == Act::kErase && ++g_held_frames > 24 && g_held_frames % 4 == 0) erase_last(), g_due.written = true;
    return true;
}
PadScreen pad_chat_screen() {
    return debug_menu_wanted() && debug_menu_shown() ? PadScreen::kDebug : g_watch >= 0 ? PadScreen::kWatch : g_chat ? PadScreen::kChat : PadScreen::kGame;
}
bool pad_chat_due() { return g_watch >= 0 ? g_watch_due : g_due.any(); }
bool pad_chat_whole() { return g_watch >= 0 || g_due.all; }

namespace {
void head_draw(HdPainter& p) {  // the title and who is there
    p.label({14, 6, 110, 40}, mp::txt(mp::Txt::kHdChat), Ink::kSystem, 1.75f, false);
    float x = 124;
    for (const mp::ChatPlayer& w : g_players) {
        const float wide = std::min(p.measure(w.name) * kMeasure * 1.2f, 200.f);
        if (x + wide > kButton.x - 8) break;
        p.label({x, 8, wide + 1, 38}, w.name, Ink(static_cast<int>(Ink::kPlayer1) + (w.slot & 3)), 1.2f, false);
        x += wide + 24;
    }
}
void lines_draw(HdPainter& p) {
    p.panel(kLines);
    const int rows = static_cast<int>((kLines.h - 8) / kLineH);
    const auto lines = g_pane.lines(kLines.w - 28, 16, rows, [&](std::string_view s) { return p.measure(s) * kMeasure * kLineScale; });
    if (lines.empty()) p.label({kLines.x + 14, kLines.y, kLines.w - 28, kLines.h}, mp::txt(mp::Txt::kPadEmpty), Ink::kMuted, 1.3f);
    float y = kLines.y + 5 + static_cast<float>(rows - static_cast<int>(lines.size())) * kLineH;
    for (const ui::Line& l : lines) {
        Ink ink = Ink::kSystem;
        if (l.channel == ui::Channel::kPlayer) {
            ink = Ink::kText;
            for (const mp::ChatPlayer& w : g_players)
                if (w.member == l.member) ink = Ink(static_cast<int>(Ink::kPlayer1) + (w.slot & 3));
        }
        const float in = l.continuation ? 16.f : 0.f;
        p.label({kLines.x + 14 + in, y, kLines.w - 28 - in, kLineH}, l.text, ink, kLineScale, false);
        y += kLineH;
    }
}
void written_draw(HdPainter& p) {  // what is being written: its end, where it is longer than the box
    p.panel(kWritten);
    const float room = kWritten.w - 40;
    const auto wide = [&](std::string_view s) { return p.measure(s) * kMeasure * kWrittenScale; };
    std::string_view shown = g_text;
    while (!shown.empty() && wide(shown) > room) {
        shown.remove_prefix(1);
        while (!shown.empty() && (static_cast<uint8_t>(shown.front()) & 0xc0) == 0x80) shown.remove_prefix(1);
    }
    p.label({kWritten.x + 14, kWritten.y, room + 2, kWritten.h}, shown, Ink::kFocus, kWrittenScale, false);
    p.rect({kWritten.x + 16 + wide(shown), kWritten.y + 8, 3, kWritten.h - 16}, 0x806affffu);
}
void watch_draw(HdPainter& p) {  // over a shared screen: whose it is, for some seconds, and that it is on its way
    g_watch_due = false;
    if (g_picture == nullptr) p.label({0, 0, kW, kH}, mp::txt(mp::Txt::kScreenWaiting), Ink::kSystem, 1.6f);
    if (g_name_frames == 0 && g_picture != nullptr) return;
    for (const mp::ChatPlayer& w : g_players) {
        if (w.member != g_watch) continue;
        const Box b{10, kH - 46, std::min(p.measure(w.name) * kMeasure * 1.4f, 400.f) + 28, 36};
        p.rect(b, 0x80120b08u);
        p.label({b.x + 14, b.y, b.w - 26, b.h}, w.name, Ink(static_cast<int>(Ink::kPlayer1) + (w.slot & 3)), 1.4f, false);
        break;
    }
}
}  // namespace

void pad_chat_draw() {
    HdPainter& p = painter();
    if (!p.prepare()) return;  // (the game's letters not read yet: tried again)
    if (g_watch >= 0) {
        watch_draw(p);
        mrp_2d_gx2_pad(p.frame, kW, kH);
        return;
    }
    const Due due = g_due;
    g_due = {false};
    g_seen = g_said;
    const auto ground = [&](const Box& b, float edge) { p.rect({b.x - edge, b.y - edge, b.w + 2 * edge, b.h + 2 * edge}, 0x80120b08u); };
    if (due.all) ground({0, 0, kW, kH}, 0), head_draw(p);
    if (due.all || due.lines) ground(kLines, 2), lines_draw(p);
    if (due.all || due.written) ground(kWritten, 2), written_draw(p);
    for (size_t i = 0; i < g_keys.size(); ++i)
        if (due.all || (due.keys >> i & 1) != 0) ground(g_keys[i].box, 0), key_draw(p, g_keys[i], static_cast<int>(i) == g_down);
    mrp_2d_gx2_pad(p.frame, kW, kH);
}

// ---- the button: the picture of the screen it goes to, small textures painted once ----
namespace {
constexpr int kBw = static_cast<int>(kButton.w), kBh = static_cast<int>(kButton.h);
enum : int { kToChat = 0, kToChatNew, kToGame, kToWatch, kToDebug, kButtons };
GX2Texture g_button[kButtons];
bool g_button_made = false;
GX2Texture g_screen[2];  // a shared screen's last two pictures: the GPU may still draw the one before
int g_screen_at = 0;
std::shared_ptr<const rac::net::ScreenPicture> g_screen_of;  // the one in g_screen[g_screen_at]

bool texture_make(GX2Texture& t, int w, int h) {  // RGBA, its rows for the processor to write
    t = GX2Texture{};
    GX2Surface& s = t.surface;
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    s.width = static_cast<uint32_t>(w);
    s.height = static_cast<uint32_t>(h);
    s.depth = 1;
    s.mipLevels = 1;
    s.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    s.aa = GX2_AA_MODE1X;
    s.use = GX2_SURFACE_USE_TEXTURE;
    s.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    t.viewNumMips = 1;
    t.viewNumSlices = 1;
    t.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
    GX2CalcSurfaceSizeAndAlignment(&s);
    GX2InitTextureRegs(&t);
    s.image = MEMAllocFromDefaultHeapEx(s.imageSize, static_cast<int32_t>(s.alignment));
    return s.image != nullptr;
}
void texture_free(GX2Texture& t) {
    if (t.surface.image != nullptr) MEMFreeToDefaultHeap(t.surface.image);
    t.surface.image = nullptr;
}

float round_box(float x, float y, float cx, float cy, float hw, float hh, float r) {  // (the distance from a box with round corners: < 0 inside)
    const float dx = std::fabs(x - cx) - hw + r, dy = std::fabs(y - cy) - hh + r;
    return std::hypot(std::max(dx, 0.f), std::max(dy, 0.f)) + std::min(std::max(dx, dy), 0.f) - r;
}
// the picture's part of a point: 0 the ground, 1 the lines, 2 the new message's mark
int button_part(int which, float x, float y) {
    const float cx = static_cast<float>(kBw) / 2, cy = static_cast<float>(kBh) / 2;
    if (which == kToChatNew && std::hypot(x - (cx + 17), y - (cy - 11)) < 6.5f) return 2;
    if (which == kToChatNew && std::hypot(x - (cx + 17), y - (cy - 11)) < 8.5f) return 0;
    if (which == kToChat || which == kToChatNew) {  // a bubble with three dots
        const float d = round_box(x, y, cx, cy - 3, 17, 11, 6);
        const bool tail = y > cy + 7 && y < cy + 15 && x > cx - 10 && x < cx - 10 + (cy + 15 - y);
        if (d < 0 || tail) return std::hypot(x - cx + 8, y - cy + 3) < 2.3f || std::hypot(x - cx, y - cy + 3) < 2.3f || std::hypot(x - cx - 8, y - cy + 3) < 2.3f ? 0 : 1;
        return 0;
    }
    if (which == kToGame || which == kToWatch) {  // a screen with a game's arrow, or with somebody in it
        const float d = round_box(x, y, cx, cy - 2, 18, 12, 3);
        if (d < 0 && d > -2.4f) return 1;
        if (y > cy + 12 && y < cy + 14.5f && std::fabs(x - cx) < 9) return 1;
        if (which == kToWatch) return std::hypot(x - cx, y - (cy - 6)) < 3.8f || (y < cy + 8 && std::hypot((x - cx) / 1.3f, y - (cy + 7)) < 6.6f) ? 1 : 0;
        return x > cx - 5 && x < cx + 7 && std::fabs(y - cy + 2) < (cx + 7 - x) * .58f ? 1 : 0;
    }
    const float r = std::hypot(x - cx, y - cy), a = std::atan2(y - cy, x - cx);  // a cog
    return r > 5 && r < (std::cos(a * 8) > 0 ? 15.f : 11.f) ? 1 : 0;
}
bool button_make() {
    if (g_button_made) return g_button[0].surface.image != nullptr;
    g_button_made = true;
    for (int b = 0; b < kButtons; ++b) {
        if (!texture_make(g_button[b], kBw, kBh)) return false;
        GX2Surface& s = g_button[b].surface;
        constexpr float kColour[3][3] = {{16, 22, 34}, {214, 232, 236}, {255, 150, 40}};
        for (int y = 0; y < kBh; ++y) {
            uint8_t* row = static_cast<uint8_t*>(s.image) + static_cast<size_t>(y) * s.pitch * 4;
            for (int x = 0; x < kBw; ++x) {
                const bool edge = x == 0 || y == 0 || x == kBw - 1 || y == kBh - 1;
                float c[3] = {};
                for (int k = 0; k < 16; ++k) {
                    const float* p = kColour[button_part(b, static_cast<float>(x) + (static_cast<float>(k & 3) + .5f) / 4, static_cast<float>(y) + (static_cast<float>(k >> 2) + .5f) / 4)];
                    for (int i = 0; i < 3; ++i) c[i] += p[i] / 16;
                }
                for (int i = 0; i < 3; ++i) row[4 * x + i] = static_cast<uint8_t>(edge ? (i == 0 ? 96 : 130) : c[i]);
                row[4 * x + 3] = 255;
            }
        }
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s.image, s.imageSize);
    }
    return true;
}
}  // namespace

const GX2Texture* pad_chat_button(float (&c)[16]) {
    if (!button_make()) return nullptr;
    const float x0 = kButton.x / kW * 2 - 1, x1 = (kButton.x + kButton.w) / kW * 2 - 1, y0 = 1 - kButton.y / kH * 2, y1 = 1 - (kButton.y + kButton.h) / kH * 2;
    const float corners[16] = {x0, y0, 0, 0, x1, y0, 1, 0, x0, y1, 0, 1, x1, y1, 1, 1};
    std::memcpy(c, corners, sizeof corners);
    switch (pad_chat_screen()) {
    case PadScreen::kChat: return &g_button[sharer_after(-1) >= 0 ? kToWatch : debug_menu_wanted() ? kToDebug : kToGame];
    case PadScreen::kWatch: return &g_button[debug_menu_wanted() ? kToDebug : kToGame];
    case PadScreen::kDebug: return &g_button[kToGame];
    default: return &g_button[g_said != g_seen ? kToChatNew : kToChat];
    }
}
const GX2Texture* pad_chat_picture(float (&c)[16]) {
    if (g_picture == nullptr) return nullptr;
    const rac::net::ScreenPicture& p = *g_picture;
    if (g_screen_of != g_picture) {
        g_screen_at ^= 1;
        GX2Texture& t = g_screen[g_screen_at];
        if (t.surface.image == nullptr || static_cast<int>(t.surface.width) != p.w || static_cast<int>(t.surface.height) != p.h) {
            texture_free(t);
            if (!texture_make(t, p.w, p.h)) return nullptr;
        }
        const size_t row = static_cast<size_t>(p.w) * 4;
        for (int y = 0; y < p.h; ++y)
            std::memcpy(static_cast<uint8_t*>(t.surface.image) + static_cast<size_t>(y) * t.surface.pitch * 4, p.rgba.data() + static_cast<size_t>(y) * row, row);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, t.surface.image, t.surface.imageSize);
        g_screen_of = g_picture;
    }
    const float wide = p.aspect > 0 ? p.aspect : static_cast<float>(p.w) / static_cast<float>(p.h), whole = kW / kH;
    const float x = std::min(1.f, wide / whole), y = std::min(1.f, whole / wide);
    const float corners[16] = {-x, y, 0, 0, x, y, 1, 0, -x, -y, 0, 1, x, -y, 1, 1};
    std::memcpy(c, corners, sizeof corners);
    return &g_screen[g_screen_at];
}
void pad_chat_shutdown() {
    for (GX2Texture& t : g_button) texture_free(t);
    for (GX2Texture& t : g_screen) texture_free(t);
    g_button_made = false;
    g_screen_of = g_picture = nullptr;
}

}  // namespace rac1
