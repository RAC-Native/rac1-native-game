#include "wiiu_buttons.h"

#include <game/ovl/ovl_common.h>
#include <rac/input/codes.h>
#include <rac/input/host_input.h>
#include <runtime/level/host_layout.h>
#include <ui/atlas.h>

#include <atomic>
#include <cstring>
#include <iterator>
#include <mutex>

namespace rac1::wiiu_buttons {
namespace {
namespace hi = ::rac::host_input;

constexpr int kGlyphs = kEnd - kCross;

// what each character does, and its picture with the default controls (Cross at the bottom, as on every pad: B)
struct Does {
    hi::PadControl control;
    Picture usual;
};
using P = hi::PadControl;
constexpr Does kDoes[kGlyphs] = {{P::kCross, kB},          {P::kCircle, kA},        {P::kTriangle, kX},           {P::kSquare, kY},
                                 {P::kL1, kL},             {P::kR1, kR},            {P::kL2, kZL},                {P::kR2, kZR},
                                 {P::kRightStickLeft, kRightStick}, {P::kLeftStickLeft, kLeftStick}, {P::kStart, kPlus}, {P::kSelect, kMinus},
                                 {P::kL3, kLeftPress},     {P::kR3, kRightPress},   {P::kUp, kDpad}};

std::atomic<int> g_pictures[kGlyphs];  // (each one more than its picture; 0: the usual one)
std::atomic<uint32_t> g_version{1}, g_frame{1}, g_assigned{0};  // (g_assigned: a bit each, a button of the pads does it)

// the button of an input (wiiu_input.cpp has the pads' at the PS2's places), or kPictures: not a pad's
Picture of(const hi::HostInput& in) {
    using namespace hi;
    if (in.kind == InputKind::kPadAxis) {
        switch (in.code) {
            case AXIS_LEFT_X:
            case AXIS_LEFT_Y: return kLeftStick;
            case AXIS_RIGHT_X:
            case AXIS_RIGHT_Y: return kRightStick;
            case AXIS_LEFT_TRIGGER: return kZL;
            case AXIS_RIGHT_TRIGGER: return kZR;
            default: return kPictures;
        }
    }
    if (in.kind != InputKind::kPadButton) return kPictures;
    switch (in.code) {
        case PAD_A: return kB;
        case PAD_B: return kA;
        case PAD_X: return kY;
        case PAD_Y: return kX;
        case PAD_LEFT_BUMPER: return kL;
        case PAD_RIGHT_BUMPER: return kR;
        case PAD_BACK: return kMinus;
        case PAD_START: return kPlus;
        case PAD_LEFT_THUMB: return kLeftPress;
        case PAD_RIGHT_THUMB: return kRightPress;
        case PAD_DPAD_UP:
        case PAD_DPAD_RIGHT:
        case PAD_DPAD_DOWN:
        case PAD_DPAD_LEFT: return kDpad;
        default: return kPictures;
    }
}

// a character's advance: the original's for its ten (18, 25 for the wide ones, 16 for the sticks)
int advance(int glyph) {
    const Picture p = picture(glyph);
    if (width(p) == 24) return 25;
    return p == kLeftStick || p == kRightStick ? 16 : 18;
}

// ---- the game's text functions ----
constexpr uint32_t kTableBytes = 0x3a0, kTableStep = 0x400, kTables = 4;  // (232 characters; the game has three fonts)
constexpr uint32_t kRing = host_layout::WIIU_BUTTONS + kTables * kTableStep, kRingEnd = host_layout::WIIU_BUTTONS + host_layout::WIIU_BUTTONS_SIZE;
constexpr uint32_t kLongest = 0x7ff;

struct Table {
    std::atomic<uint32_t> of{0}, frame{0};
};
Table g_tables[kTables];
std::mutex g_lock;  // (the slow ways: the drawing may run beside the game's thread)
uint32_t g_next = kRing;

// the copy of the glyph table `t` with the pictures' entries, looked at again once a game frame
uint32_t table(uint32_t t) {
    const uint32_t now = g_frame.load(std::memory_order_relaxed);
    for (uint32_t i = 0; i < kTables; ++i)
        if (g_tables[i].of.load(std::memory_order_acquire) == t && g_tables[i].frame.load(std::memory_order_relaxed) == now)
            return host_layout::WIIU_BUTTONS + i * kTableStep;
    const std::lock_guard<std::mutex> hold(g_lock);
    uint32_t at = 0;
    for (uint32_t i = 0; i < kTables; ++i) {
        if (g_tables[i].of == t) {
            at = i;
            break;
        }
        if (now - g_tables[i].frame > now - g_tables[at].frame) at = i;  // (else the one unused the longest: another level's)
    }
    uint32_t words[kTableBytes / 4];
    for (uint32_t k = 0; k < kTableBytes / 4; ++k) words[k] = lwu(t + k * 4);
    for (int g = kCross; g < kEnd; ++g) {
        const Cell c = cell(g);
        words[g] = static_cast<uint32_t>(c.x) | static_cast<uint32_t>(c.y) << 8 | static_cast<uint32_t>(advance(g)) << 24;
    }
    const uint32_t copy = host_layout::WIIU_BUTTONS + at * kTableStep;
    if (g_tables[at].of != t) g_tables[at].of.store(0, std::memory_order_release);
    for (uint32_t k = 0; k < kTableBytes / 4; ++k)
        if (lwu(copy + k * 4) != words[k]) sw(copy + k * 4, words[k]);
    g_tables[at].frame.store(now, std::memory_order_relaxed);
    g_tables[at].of.store(t, std::memory_order_release);
    return copy;
}

bool letter(uint32_t c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

struct Word {
    const char* name;
    uint8_t length, glyph;
};
// (the game writes them in capitals; "Start" and "select" are its words for other things)
constexpr Word kWords[] = {{"SELECT", 6, kSelect}, {"START", 5, kStart}, {"L1", 2, kL1}, {"L2", 2, kL2},
                           {"L3", 2, kL3},         {"R1", 2, kR1},       {"R2", 2, kR2}, {"R3", 2, kR3}};
// the word at `s` (a capital there, no letter before it), nothing after it but the end (`left` characters on) or what is no letter
const Word* word_at(uint32_t s, uint32_t left) {
    const uint32_t c = lbu(s);
    for (const Word& w : kWords) {
        if (static_cast<uint8_t>(w.name[0]) != c || w.length > left) continue;
        uint32_t k = 1;
        while (k < w.length && lbu(s + k) == static_cast<uint8_t>(w.name[k])) ++k;
        if (k == w.length && (k == left || !letter(lbu(s + k)))) return &w;
    }
    return nullptr;
}
// the few whole texts with a button's name in another form: the English title, and Options' quick select by a tap (advanced.cpp's T_TAP)
struct Phrase {
    const char *text, *shown;
};
constexpr Phrase kPhrases[] = {{"Press Start", "Press \x1a"},     {"Tap Triangle", "Tap \x12"},           {"Appui Triangle", "Appui \x12"},
                               {"Dreieck kurz", "\x12 kurz"}, {"Toque Tri\x84ngulo", "Toque \x12"}, {"Tocco Triangolo", "Tocco \x12"}};
const char* phrase(uint32_t s, uint32_t n) {
    const uint32_t c = lbu(s);
    if (c != 'P' && c != 'T' && c != 'A' && c != 'D') return nullptr;
    for (const Phrase& p : kPhrases) {
        uint32_t k = 0;
        while (p.text[k] != 0 && k < n && lbu(s + k) == static_cast<uint8_t>(p.text[k])) ++k;
        if (p.text[k] == 0 && (k == n || lbu(s + k) == 0)) return p.shown;
    }
    return nullptr;
}

// `length` characters put in the ring, their end after them
uint32_t keep(const char* text, uint32_t length) {
    const std::lock_guard<std::mutex> hold(g_lock);
    if (g_next + length + 1 > kRingEnd) g_next = kRing;
    const uint32_t at = g_next;
    for (uint32_t k = 0; k < length; ++k) sb(at + k, static_cast<uint8_t>(text[k]));
    sb(at + length, 0);
    g_next = (at + length + 1 + 15) & ~15u;
    return at;
}

}  // namespace

// orig: (none) -- enhancement (wiiu_buttons.h)
void follow(const hi::Bindings& bindings) {
    g_frame.fetch_add(1, std::memory_order_relaxed);
    bool other = false;
    uint32_t assigned = 0;
    for (int i = 0; i < kGlyphs; ++i) {
        Picture p = kPictures;
        for (const hi::HostInput& in : bindings.map[static_cast<size_t>(kDoes[i].control)])
            if ((p = of(in)) != kPictures) break;
        if (p != kPictures) assigned |= 1u << i;
        else p = kDoes[i].usual;
        other |= picture(kCross + i) != p;
        g_pictures[i].store(p + 1, std::memory_order_relaxed);
    }
    g_assigned.store(assigned, std::memory_order_relaxed);
    if (other) g_version.fetch_add(1, std::memory_order_release);
}
bool assigned(int glyph) { return (g_assigned.load(std::memory_order_relaxed) >> (glyph - kCross) & 1) != 0; }
uint32_t version() { return g_version.load(std::memory_order_acquire); }
Picture picture(int glyph) {
    const int p = g_pictures[glyph - kCross].load(std::memory_order_relaxed);
    return p == 0 ? kDoes[glyph - kCross].usual : static_cast<Picture>(p - 1);
}

// orig: (none) -- enhancement (wiiu_buttons.h)
void entries(uint8_t (*table)[4]) {
    for (int g = kCross; g < kEnd; ++g) {
        const Cell c = cell(g);
        table[g][0] = static_cast<uint8_t>(c.x);
        table[g][1] = static_cast<uint8_t>(c.y);
        table[g][2] = 0;
        table[g][3] = static_cast<uint8_t>(advance(g));
    }
}

// orig: (none) -- enhancement (wiiu_buttons.h)
void text(uint32_t& s, int32_t& n, uint32_t& t) {
    if (!ui_atlas::enabled() || t - host_layout::WIIU_BUTTONS < kTables * kTableStep) return;  // (ours: text_box's own calls, both done)
    t = table(t);
    const uint32_t most = n < 0 ? kLongest : static_cast<uint32_t>(n);
    // (most have none: looked for first)
    uint32_t i = 0;
    const Word* w = nullptr;
    const char* whole = phrase(s, most);
    for (bool before = false; whole == nullptr && i < most; ++i) {
        const uint32_t c = lbu(s + i);
        if (c == 0) return;
        if (!before && (c == 'S' || c == 'L' || c == 'R') && (w = word_at(s + i, most - i)) != nullptr) break;
        before = letter(c);
    }
    if (whole != nullptr) {
        const uint32_t length = static_cast<uint32_t>(std::strlen(whole));
        s = keep(whole, length);
        if (n >= 0) n = static_cast<int32_t>(length);
        return;
    }
    if (w == nullptr) return;
    char out[kLongest + 1];
    uint32_t length = 0;
    for (uint32_t k = 0; k < i; ++k) out[length++] = static_cast<char>(lbu(s + k));
    for (bool before = false; i < most && length < kLongest;) {
        const uint32_t c = lbu(s + i);
        if (c == 0) break;
        if (!before && (c == 'S' || c == 'L' || c == 'R') && (w = word_at(s + i, most - i)) != nullptr) {
            out[length++] = static_cast<char>(w->glyph);
            i += w->length;
            continue;
        }
        before = letter(c);
        out[length++] = static_cast<char>(c);
        ++i;
    }
    s = keep(out, length);
    if (n >= 0) n = static_cast<int32_t>(length);
}

// orig: (none) -- enhancement (wiiu_buttons.h)
std::string names(std::string_view s) {
    if (!ui_atlas::enabled()) return std::string(s);
    struct Name {
        std::string_view name;
        uint8_t glyph;
    };
    static constexpr Name kNames[] = {
        {"Cross", kCross},   {"Croix", kCross},    {"Kreuz", kCross},      {"Equis", kCross},     {"Croce", kCross},      {"X", kCross},
        {"Circle", kCircle}, {"Rond", kCircle},    {"Kreis", kCircle},     {"C\xc3\xadrculo", kCircle}, {"Cerchio", kCircle}, {"O", kCircle},
        {"Square", kSquare}, {"Carr\xc3\xa9", kSquare}, {"Quadrat", kSquare}, {"Cuadrado", kSquare}, {"Quadrato", kSquare},
        {"Triangle", kTriangle}, {"Dreieck", kTriangle}, {"Tri\xc3\xa1ngulo", kTriangle}, {"Triangolo", kTriangle},
        {"L1", kL1},         {"R1", kR1},          {"L2", kL2},            {"R2", kR2},           {"L3", kL3},            {"R3", kR3},
        {"R Stick", kRight}, {"L Stick", kLeft},   {"Select", kSelect},    {"Start", kStart}};
    std::string out;
    bool before = false;  // (in a word)
    while (!s.empty()) {
        const Name* found = nullptr;
        if (!before)
            for (const Name& k : kNames) {
                if (s.substr(0, k.name.size()) != k.name) continue;
                const std::string_view after = s.substr(k.name.size());
                if (!after.empty() && (letter(static_cast<uint8_t>(after[0])) || static_cast<uint8_t>(after[0]) >= 0x80)) continue;
                // ("Start" is also what a race does, in German: the button is followed by its colon)
                if (k.glyph == kStart && after.substr(0, 1) != ":" && after.substr(0, 2) != " :") continue;
                found = &k;
                break;
            }
        if (found != nullptr) {
            out += static_cast<char>(found->glyph);
            s.remove_prefix(found->name.size());
            continue;
        }
        const uint8_t c = static_cast<uint8_t>(s[0]);
        before = letter(c) || c >= 0x80;
        out += s[0];
        s.remove_prefix(1);
    }
    return out;
}

// orig: (none) -- enhancement (wiiu_buttons.h)
const std::shared_ptr<const gs::TexImage>& gamepad(int pixels) {
    constexpr int W = 768, H = 400;
    const auto made = [](int by) {  // (`by` x `by` pixels of the picture in one: its lines stay whole where it is drawn small)
        #include "gamepad_data.h"
        static_assert(std::size(gamepad_pixels) == W * H);
        auto image = std::make_shared<gs::TexImage>();
        image->id = ui_atlas::host_id + 0x10000 + by;
        image->w = W / by;
        image->h = H / by;
        image->px.reserve(static_cast<size_t>(image->w) * image->h);
        for (int y = 0; y < H; y += by)
            for (int x = 0; x < W; x += by) {
                uint32_t r = 0, g = 0, b = 0, a = 0;
                for (int j = 0; j < by; ++j)
                    for (int i = 0; i < by; ++i) {
                        const uint32_t p = gamepad_pixels[(y + j) * W + x + i], w = p >> 24;
                        r += (p & 255) * w;
                        g += (p >> 8 & 255) * w;
                        b += (p >> 16 & 255) * w;
                        a += w;
                    }
                image->px.push_back(a == 0 ? 0 : r / a | g / a << 8 | b / a << 16 | (a + by * by / 2) / (by * by) << 24);
            }
        return std::shared_ptr<const gs::TexImage>(std::move(image));
    };
    if (pixels < W * 2 / 3) {
        static const auto small = made(2);
        return small;
    }
    static const auto whole = made(1);
    return whole;
}

}  // namespace rac1::wiiu_buttons
