#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

// The font and icon strip are compiled into the executable. Include in one TU.
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <imstb_truetype.h>
#include "oozla_layout.h"
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_buttons.h>
#endif

namespace ui_assets {
#include "face.h"
#include "playstation_data.h"

#if defined(__WIIU__)
// (the strip is the Wii U pads' buttons, ports/wiiu/icons: wiiu_buttons.h has their order)
constexpr int StickR = rac1::wiiu_buttons::kPictures - 1;
#else
enum Button { Cross, Circle, Triangle, Square, L1, R1, L2, R2, StickL, StickR };
#endif
struct Icon { int width; const uint32_t* pixels; };
constexpr int density = 8;
constexpr auto icons = [] {
    std::array<Icon, StickR + 1> result{};
    auto data = buttons;
    for (int i = 0; i <= StickR; ++i) {
#if defined(__WIIU__)
        const int width = rac1::wiiu_buttons::width(i);
#else
        const int width = i >= L1 && i <= R2 ? 24 : 16;
#endif
        result[i] = {width, data};
        data += width * 16 * density * density;
    }
    return result;
}();
static_assert(icons.back().pixels + 16 * 16 * density * density == buttons + std::size(buttons));

// Area filter at the actual display density. Intersect source and target
// footprints in integer units, including at non-divisor scales like 1080p.
// Weight RGB by coverage so transparent neighbours cannot darken the rim.
void draw_icon(const Icon& icon, uint32_t* dest, int stride, int scale) {
    auto overlap = [scale](int pos, int i) {
        return std::min(pos + density, (i + 1) * scale) - std::max(pos, i * scale);
    };
    for (int y = 0; y < 16 * scale; ++y) {
        const int top = y * density;
        for (int x = 0; x < icon.width * scale; ++x) {
            const int left = x * density;
            unsigned r = 0, g = 0, b = 0, a = 0;
            for (int j = top / scale; j * scale < top + density; ++j) {
                for (int i = left / scale; i * scale < left + density; ++i) {
                    const auto p = icon.pixels[j * icon.width * density + i];
                    const auto weight = (p >> 24) * overlap(top, j) * overlap(left, i);
                    a += weight;
                    r += (p & 255) * weight;
                    g += (p >> 8 & 255) * weight;
                    b += (p >> 16 & 255) * weight;
                }
            }
            constexpr int n = density * density;
            dest[x] = a ? (r / a) | (g / a << 8) | (b / a << 16) | ((a + n / 2) / n << 24) : 0;
        }
        dest += stride;
    }
}

// Only punctuation and separate accent marks use the bitmap bounds.
class Face {
    stbtt_fontinfo info{};
    std::vector<unsigned char> mask;
public:
    Face() { stbtt_InitFont(&info, face, 0); }
    void letter(oozla::Style style, char32_t cp, bool accented_i, uint32_t* dest, int stride, int scale) {
        const int cell = 16 * scale;
        mask.resize(cell * cell);
        if (!oozla::draw(info, style, cp, accented_i, mask.data(), scale)) return;
        for (int y = 0; y < cell; ++y) {
            // Shade by line position, including on the offset descenders.
            const float light = 1.f - .26f * std::clamp((float(y) / scale + oozla::offset(style, cp) - 2) / 12, 0.f, 1.f);
            for (int x = 0; x < cell; ++x)
                dest[y * stride + x] = 0x00808080u | (uint32_t(mask[y * cell + x] * light * .5f + .5f) << 24);
        }
    }
    bool glyph(char32_t cp, uint32_t* dest, int stride, int w, int h, float inset, float horizontal) {
        int x0, y0, x1, y1;
        const int id = stbtt_FindGlyphIndex(&info, cp);
        if (!id || !stbtt_GetGlyphBox(&info, id, &x0, &y0, &x1, &y1) || x1 <= x0 || y1 <= y0) return false;
        const float dx = std::min(horizontal, w * .23f), dy = std::min(inset, h * .18f);
        const float sx = (w - 2 * dx) / (x1 - x0), sy = (h - 2 * dy) / (y1 - y0);
        mask.assign(w * h, 0);
        // stb anchors its bitmap at floor(min), so add the integral part of the inset here.
        const int ix = int(dx), iy = int(dy);
        stbtt_MakeGlyphBitmapSubpixel(&info, mask.data() + iy * w + ix, w - ix, h - iy, w,
                                      sx, sy, dx - x0 * sx, dy + y1 * sy, id);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                dest[y * stride + x] = 0x00808080u | (uint32_t((mask[y * w + x] + 1) / 2) << 24);
        return true;
    }
};
} // namespace ui_assets
