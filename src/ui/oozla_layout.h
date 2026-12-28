#pragma once
#include <algorithm>
#include <cmath>

// Include after stb_truetype. The three 16x16 sheets use the same outlines
// but different pen advances and offsets. Keep the line's baseline fixed
// even when the sprite for a descender starts several units lower.
namespace oozla {
enum class Style { Label, Shaded, Heavy };

inline bool letter(char32_t c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
           c == '/' || c == '!' || c == '?' || c == U'¡' || c == U'¿' ||
           c == U'ı' || c == U'œ' || c == U'Ñ' || c == U'ñ' || c == U'Ç' || c == U'ç' || c == U'ß';
}

// The label advances in the TTF include one extra unit of tracking.
// The other two sheets have their own spacing, notably a four-unit I.
inline int advance(Style style, char32_t c, int label) {
    if (style == Style::Label) return label;
    const bool big = style == Style::Heavy;
    static constexpr int upper[][26] = {
        {14,13,13,14,12,12,14,14,4,9,13,11,16,13,16,14,16,14,14,13,14,14,16,13,13,13},
        {15,15,14,15,13,13,16,15,4,10,15,13,16,15,17,15,16,15,14,14,16,15,16,14,14,14}
    };
    static constexpr int lower[][26] = {
        {10,11,9,10,11,8,10,10,4,6,9,4,15,10,11,11,10,7,9,8,10,10,15,10,11,9},
        {12,12,10,12,12,9,12,12,4,6,10,4,16,11,13,12,12,8,11,9,12,12,16,11,11,10}
    };
    if (c >= 'A' && c <= 'Z') return upper[big][c - 'A'];
    if (c >= 'a' && c <= 'z') return lower[big][c - 'a'];
    if (c >= '0' && c <= '9') return big ? 16 : 13;
    if (c == '/') return big ? 8 : 7; // HUD fractions
    if (c == '!' || c == U'¡') return 7;
    if (c == '?' || c == U'¿') return 11;
    if (c == U'ı') return 6;
    if (c == U'œ') return big ? 16 : 15;
    if (c == U'Ñ') return big ? 15 : 13;
    if (c == U'ñ') return big ? 11 : 10;
    if (c == U'Ç') return big ? 14 : 13;
    if (c == U'ç') return big ? 10 : 9;
    return big ? 14 : 12; // sharp s
}

inline int offset(Style style, char32_t c) {
    const bool big = style == Style::Heavy;
    switch (c) {
        case U'Ñ': case U'ß': return big ? -1 : -2;
        case U'Ç': return big ? 1 : 2;
        case U'ç': return 3;
        default: break;
    }
    if (style == Style::Label) return 0;
    switch (c) {
        case 'Q': return 1;
        case 'g': case 'p': case 'q': return big ? 3 : 2;
        case 'j': return big ? 1 : 2;
        case 'y': return 3;
        default: return 0;
    }
}

// One scale per face. Only constrain outlines that exceed the space
// between adjacent pens. In particular a thin stem never fills its cell.
inline bool draw(const stbtt_fontinfo& font, Style style, char32_t c, bool accented_i,
                 unsigned char* pixels, int scale) {
    const int id = stbtt_FindGlyphIndex(&font, c);
    int x0, y0, x1, y1, width;
    if (!id || !stbtt_GetGlyphBox(&font, id, &x0, &y0, &x1, &y1) || x1 <= x0) return false;
    stbtt_GetGlyphHMetrics(&font, id, &width, nullptr);
    const bool big = style == Style::Heavy, label = style == Style::Label;
    const float pen = accented_i ? (big ? 6.f : 5.f) : float(advance(style, c, width / 91 - 1));
    const float cap = label ? 10.f : big ? 12.5f : 11.f;
    const float baseline = (label ? 13.f : big ? 14.25f : 13.5f) - offset(style, c);
    const float span = std::min(pen - 1.25f, 15.5f);
    const float sx = std::min(cap / 910.f, span / (x1 - x0));
    const float sy = cap / 1000.f;
    const float left = std::min((pen - (x1 - x0) * sx) * .5f, 15.75f - (x1 - x0) * sx);
    stbtt_vertex* path = nullptr;
    const int count = stbtt_GetGlyphShape(&font, id, &path);
    if (!count) return false;
    // Fit only the parts outside [baseline, cap], e.g. j's tail or Ñ's
    // accent. Moving the entire glyph would shift the stem off the line.
    auto fit = [&](int y) {
        if (y < 0 && y0 < 0 && baseline - y0 * sy > 15.75f)
            return int(std::round(y * (15.75f - baseline) / (-y0 * sy)));
        if (y > 1000 && y1 > 1000 && baseline - y1 * sy < .25f)
            return 1000 + int(std::round((y - 1000) * (baseline - cap - .25f) / ((y1 - 1000) * sy)));
        return y;
    };
    for (int i = 0; i < count; ++i) {
        auto& v = path[i];
        v.y = fit(v.y);
        if (v.type == STBTT_vcurve) v.cy = fit(v.cy);
    }
    const int cell = 16 * scale;
    std::fill_n(pixels, cell * cell, 0);
    stbtt__bitmap target{cell, cell, cell, pixels};
    stbtt_Rasterize(&target, .35f, path, count, sx * scale, sy * scale,
                    (left - x0 * sx) * scale, baseline * scale, 0, 0, 1, font.userdata);
    stbtt_FreeShape(&font, path);
    return true;
}
} // namespace oozla
