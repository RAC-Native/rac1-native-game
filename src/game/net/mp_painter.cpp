// The menu uses the same sprite renderer as the HUD. No GIF writes, game allocations or EE calls.
#include "mp_painter.h"
#include "profile.h"
#include <ui/atlas.h>
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_buttons.h>
#endif

#include <algorithm>
#if defined(__WIIU__)
#include <bit>
#endif
#include <cmath>
#include <cstring>

namespace rac1::mp {
namespace {
constexpr uint16_t masks[][16] = {
#include <game/enhance/menu_icons.inc>
};
constexpr uint32_t colours[] = {0x80e8eeee, 0x806affff, 0x80b6aaa0, 0x80ffbf89, 0x80ffb67a, 0x808886ff, 0x808fff97, 0x80ef9aff};
uint32_t colour(ui::Ink i) {
    return colours[static_cast<int>(i)];
}

// The game uses several ASCII positions for button pictures. Draw these marks ourselves.
constexpr char marks[] = "#$%@^&*=[\\]`{|}~_";
constexpr uint8_t rows[][7] = {{10, 10, 31, 10, 31, 10, 10},
                               {4, 15, 20, 14, 5, 30, 4},
                               {25, 26, 2, 4, 8, 11, 19},
                               {14, 17, 23, 21, 23, 16, 14},
                               {4, 10, 17},
                               {12, 18, 20, 8, 21, 18, 13},
                               {0, 21, 14, 31, 14, 21},
                               {0, 0, 31, 0, 31},
                               {14, 8, 8, 8, 8, 8, 14},
                               {16, 16, 8, 4, 2, 1, 1},
                               {14, 2, 2, 2, 2, 2, 14},
                               {8, 4},
                               {3, 4, 4, 8, 4, 4, 3},
                               {4, 4, 4, 4, 4, 4, 4},
                               {24, 4, 4, 2, 4, 4, 24},
                               {0, 0, 9, 21, 18},
                               {0, 0, 0, 0, 0, 0, 31}};
static_assert(sizeof(marks) - 1 == std::size(rows));
const uint8_t *mark(uint8_t c) {
    auto p = c ? std::strchr(marks, c) : nullptr;
    return p ? rows[p - marks] : nullptr;
}
std::vector<uint8_t> encode(std::string_view s) {
    std::vector<uint8_t> out;
    while (!s.empty()) {
        uint8_t c = s.front();
        if (c < 128) {
            if (c >= 16) out.push_back(c);
            s.remove_prefix(1);
        } else {
            size_t n = 1;
            while (n < s.size() && (s[n] & 192) == 128)
                ++n;
            int dropped = 0;
            auto bytes = movie_subtitles_to_game(std::string(s.substr(0, n)), dropped);
            if (bytes.empty())
                out.push_back('?');
            else
                out.insert(out.end(), bytes.begin(), bytes.end());
            s.remove_prefix(n);
        }
    }
    return out;
}
} // namespace

bool HdPainter::prepare() {
    frame.prims.clear();
    targets.clear();
    opacity = 1;
#if defined(__WIIU__)
    if (atlas) {
        if (ui_atlas::enabled()) wiiu_buttons::entries(font.glyph);  // (the pads' buttons follow the controls)
        return true;
    }
#else
    if (atlas) return true;
#endif
    if (!read_host_font(font)) return false;
#if defined(__WIIU__)
    if (ui_atlas::enabled()) wiiu_buttons::entries(font.glyph);
#endif
    atlas = std::make_shared<gs::TexImage>();
    atlas->id = 1ull << 61;
    atlas->w = font.tw;
    atlas->h = font.th;
    atlas->px = std::move(font.rgba);
    return true;
}

void HdPainter::sprite(Box b, uint32_t col, const uint8_t *glyph, int texels) {
    auto &p = frame.prims.emplace_back();
    p.type = 6;
    p.st.prim = 6 | 64 | (glyph ? 16 | 256 : 0);
    p.st.alpha = 0x44;
    p.st.scissor = (2047ull << 16) | (2047ull << 48);
    gs::Vertex a;
    a.x = b.x;
    a.y = b.y;
    a.z = 0xfffff0;
    a.r = col & 255;
    a.g = (col >> 8) & 255;
    a.b = (col >> 16) & 255;
    a.a = static_cast<uint8_t>((col >> 24) * opacity);
    auto z = a;
    z.x += b.w;
    z.y += b.h;
    if (glyph) {
        p.tex = atlas;
#if defined(__WIIU__)
        // (whole numbers: a C library's log2 may give 7.99.. for 256, the Wii U's does)
        p.st.tex0 = 1 | (uint64_t(std::bit_width(unsigned(font.tw)) - 1) << 26) | (uint64_t(std::bit_width(unsigned(font.th)) - 1) << 30) | (1ull << 34);
#else
        p.st.tex0 = 1 | (uint64_t(std::log2(font.tw)) << 26) | (uint64_t(std::log2(font.th)) << 30) | (1ull << 34);
#endif
        p.st.tex1 = 32;
        p.st.clamp = 5;
        a.u = glyph[0];
        a.v = glyph[1];
        z.u = a.u + texels;
        z.v = a.v + 16;
    }
    p.v = {a, z};
}
void HdPainter::rect(Box b, uint32_t col) {
    sprite(b, col);
}
void HdPainter::panel(Box b) {
    for (auto col : {0x802b3333u, 0x8082aaabu, 0x80485f5fu, 0x802c3737u, 0x801a1212u}) {
        rect(b, col);
        b = {b.x + 1, b.y + 1, b.w - 2, b.h - 2};
    }
    for (float y = 0; y < b.h - 1; y += 4)
        rect({b.x, b.y + y, b.w, 1}, 0x0fbd9973);
    rect({b.x, b.y, b.w, 1}, 0x60897e64);
}
void HdPainter::highlight(Box b) {
    rect(b, 0x32854e29);
    rect({b.x, b.y, b.w, 1}, 0x529e896e);
    rect({b.x, b.y + b.h - 1, b.w, 1}, 0x639f835f);
    rect({b.x, b.y, 3, b.h}, colour(Ink::kFocus));
}
float HdPainter::advance(uint8_t c) const {
    return mark(c) ? 11 : std::max(1, int(int8_t(font.glyph[c][3])));
}
float HdPainter::measure(std::string_view s) const {
    float w = 0;
    for (auto c : encode(s))
        w += advance(c);
    return w * .83f;
}
void HdPainter::label(Box b, std::string_view s, Ink ink, float scale, bool centre) {
    auto bytes = encode(s);
    float width = 0;
    for (auto c : bytes)
        width += advance(c);
    if (!width || b.w <= 0) return;
    scale = std::min(scale, b.w / width);
    float x = b.x + (centre ? (b.w - width * scale) / 2 : 0);
    float y = b.y + (b.h - 16 * scale) / 2;
    for (auto c : bytes) {
        if (auto bits = mark(c)) {
            for (int j = 0; j < 7; ++j)
                for (int i = 0; i < 5; ++i)
                    if (bits[j] & (16 >> i)) rect({x + i * 2 * scale, y + (1 + j * 2) * scale, 2 * scale, 2 * scale}, colour(ink));
        } else if (c != ' ') {
            auto draw = [&](const uint8_t *g, float dx) {
                sprite({x + dx * scale, y + int8_t(g[2]) * scale, 16 * scale, 16 * scale}, colour(ink), g);
            };
            if (c >= 128 && c < 168) draw(font.glyph[c + 64], int8_t(font.glyph[c + 64][3]));
            if (c < 32) {  // (a controller's button: 24 wide, in its own colours)
                sprite({x, y + int8_t(font.glyph[c][2]) * scale, 24 * scale, 16 * scale}, 0x80808080, font.glyph[c], 24);
            } else {
                draw(font.glyph[c], 0);
            }
        }
        x += scale * advance(c);
    }
}
void HdPainter::text(Box b, std::string_view s, Ink ink) {
    label(b, s, ink, .83f, false);
}
void HdPainter::title(Box b, std::string_view s) {
    label(b, s, Ink::kSystem, 1.34f);
}
void HdPainter::icon(Box b, int id, Ink ink) {
    if (ui_atlas::enabled()) {
        const int cell = id >= 100 ? 22 + (id - 100) % 8 : id % 22;
        sprite(b, colour(ink));
        auto& p = frame.prims.back();
        p.tex = ui_atlas::options();
        p.st.prim = 0x156;
        p.st.tex0 = 1 | (10ull << 26) | (9ull << 30) | (1ull << 34);
        p.st.tex1 = 0x60;
        p.st.clamp = 5;
        p.v[0].u = cell % 8 * 128;
        p.v[0].v = cell / 8 * 128;
        p.v[1].u = p.v[0].u + 128;
        p.v[1].v = p.v[0].v + 128;
        return;
    }
    // Multiplayer pictograms on the same 16 x 16 grid as Options.
    static constexpr uint16_t symbols[][16] = {
        {0, 0x07e0, 0x1818, 0x2204, 0x4382, 0x47c3, 0x8fe5, 0x9ff9, 0x9fe1, 0xa781, 0xc102, 0x4002, 0x2004, 0x1818, 0x07e0, 0},
        {0, 0, 0x1c38, 0x3e7c, 0x3e7c, 0x3e7c, 0x1c38, 0, 0x3e7c, 0x7efe, 0x7efe, 0x7efe, 0x7efe, 0, 0, 0},
        {0, 0, 0, 0x0180, 0x0180, 0x0180, 0x0180, 0x1ff8, 0x1ff8, 0x0180, 0x0180, 0x0180, 0x0180, 0, 0, 0},
        {0, 0x0f80, 0x3040, 0x4020, 0x8010, 0x8010, 0x8010, 0x8010, 0x4020, 0x3070, 0x0fb8, 0x001c, 0x000e, 0x0007, 0x0002, 0},
        {0, 0, 0x0700, 0x0880, 0x1040, 0x2081, 0x4102, 0x8204, 0x4208, 0x2110, 0x1081, 0x0902, 0x0604, 0x0008, 0, 0},
        {0, 0, 0, 0x0e70, 0x1188, 0x2004, 0x4182, 0x4182, 0x4182, 0x4182, 0x2004, 0x1188, 0x0e70, 0, 0, 0},
        {0, 0, 0, 0x1818, 0x2424, 0x4242, 0x8181, 0x8181, 0x8181, 0x8181, 0x4242, 0x2424, 0x1818, 0, 0, 0},
        {0, 0x7ffe, 0x4002, 0x4002, 0x43c2, 0x4002, 0x4002, 0x4002, 0x4ff2, 0x4ff2, 0x4ff2, 0x4ff2, 0x4ff2, 0x4ff2, 0x7ffe, 0}};
    auto &mask = id >= 100 ? symbols[(id - 100) % std::size(symbols)] : masks[static_cast<size_t>(id) % std::size(masks)];
    for (int j = 0; j < 16; ++j)
        for (int i = 0; i < 16;) {
            if (!(mask[j] & (0x8000 >> i))) {
                ++i;
                continue;
            }
            int start = i++;
            while (i < 16 && (mask[j] & (0x8000 >> i)))
                ++i;
            rect({b.x + b.w * start / 16, b.y + b.h * j / 16, b.w * (i - start) / 16, b.h / 16}, colour(ink));
        }
}
void HdPainter::legend(Box b, int key, std::string_view s) {
#if defined(__WIIU__)
    using namespace wiiu_buttons;
    const bool own = ui_atlas::enabled();
    std::string k = key == 0x800 ? (own ? std::string(1, char(kStart)) : "Start") : key == 0x400 ? (own ? std::string(1, char(kR3)) : "R3") : std::string(1, char(key));
#else
    std::string k = key == 0x800 ? "Start" : key == 0x400 ? "R3" : std::string(1, char(key));
#endif
    float w = std::min(b.w * .38f, std::max(16.f, measure(k) + 2));
    label({b.x, b.y, w, b.h}, k, Ink::kFocus, .91f);
    label({b.x + w + 6, b.y, b.w - w - 8, b.h}, s, Ink::kText, .81f, false);
}
} // namespace rac1::mp

// A normal menu activation already plays its own cue. For a host-only action
// decode the same four sounds from the player's title bank (class 0x472).
// A separate 989snd player on its own thread keeps both the game's random
// stream and its sound handles untouched. Only PCM reaches the output mix.
#include <game/ovl/ovl_common.h>
#include <runtime/kernel/disc.h>
#include <runtime/iop/snd989_iop.h>
#include <rac/ps2/snd989_bank.h>
#include <game/sound/989snd/player.h>
#include <atomic>
#include <future>

namespace rac1::mp {
namespace {
std::array<std::vector<snd::s16Output>, 4> clips;
std::atomic<int> request{-1};
std::atomic<bool> decoded{false};

void decode_cues(std::vector<uint8_t> data) {
    constexpr int sound[] = {1, 0, 6, 7}; // move, enter, back, invalid
    for (size_t i = 0; i < clips.size(); ++i) {
        auto player = std::make_unique<snd::Player>();
        auto bank = player->LoadBank(data);
        if (!bank || !player->PlaySound(bank, sound[i], 0x400, 0, 0, 0)) continue;
        auto &pcm = clips[i];
        pcm.resize(24000);
        player->Tick(pcm.data(), int(pcm.size()));
    }
    decoded.store(true);
}
void prepare_cues() {
    // Same TOC row as front_end.cpp's title_bank_and_load. Never read a
    // level's transient bank or take a slot in the simulation's IOP.
    constexpr uint32_t entry = 0x137b80 + 0x14e0;
    uint32_t lsn = lwu(entry), sectors = lwu(entry + 4);
    if (!lsn || !sectors || sectors > rac::ps2::kSnd989BankMax / 2048) return;
    std::vector<uint8_t> data(sectors * 2048);
    if (!disc_read(lsn, sectors, data.data())) return;
    auto end = rac::ps2::snd989_bank_end([&](uint32_t at) {
        uint32_t word;
        std::memcpy(&word, data.data() + at, sizeof word);
#if defined(__WIIU__)
        word = __builtin_bswap32(word);  // (the disc's bytes: the PS2's order)
#endif
        return word;
    });
    if (!end || end > data.size()) return;
    data.resize(end);
    static auto worker = std::async(std::launch::async, decode_cues, std::move(data));
}
} // namespace

void HdPainter::sound(ui::Cue cue) {
    if (!snd989_mirror_enabled()) return;
    static const bool loaded = (prepare_cues(), true);
    (void)loaded;
    request.store(std::clamp(online::coupled ? int(profile::effects()) : lw(0x15edf0), 0, 1024) * 4 + int(cue));
}

void mix_menu_audio(int16_t *out, float *hp, int channels, int frames) {
    if (!decoded.load()) return;
    static int playing = -1;
    static size_t pos = 0;
    int next = request.exchange(-1);
    if (next >= 0) playing = next, pos = 0;
    if (playing < 0) return;
    const auto &pcm = clips[playing % 4];
    for (int i = 0; i < frames && pos < pcm.size(); ++i, ++pos) {
        for (int side = 0; side < 2; ++side) {
            int v = (side ? pcm[pos].right : pcm[pos].left) * (playing / 4) / 1024;
            int k = i * channels + side;
            if (hp)
                hp[k] += v / 32768.f;
            else
                out[k] = int16_t(std::clamp(out[k] + v, -32768, 32767));
        }
    }
    if (pos >= pcm.size()) playing = -1;
}
} // namespace rac1::mp
