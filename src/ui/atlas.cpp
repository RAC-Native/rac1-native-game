#include <ui/atlas.h>
#include <ui/ui_assets.h>
#include <string_view>

namespace rac1::ui_atlas {
using namespace ui_assets;
const std::shared_ptr<const gs::TexImage>& options(int size) {
    static const std::shared_ptr<const gs::TexImage> image = [] {
        #include "options_data.h"
        static_assert(std::size(mask) * 4 == 1024 * 512);
        auto tex = std::make_shared<gs::TexImage>();
        tex->id = host_id;
        tex->w = 1024;
        tex->h = 512;
        tex->px.reserve(1024 * 512);
        for (auto block : mask)
            for (int i = 24; i >= 0; i -= 8)
                tex->px.push_back(0x808080 | ((block >> i) << 24));
        return tex;
    }();
    // A small tile may occupy only 24 screen pixels. Downsample its alpha
    // before bilinear sampling to avoid skipping the edges of thin strokes.
    auto reduce = [](int divisor, uint64_t id) -> std::shared_ptr<const gs::TexImage> {
        auto tex = std::make_shared<gs::TexImage>();
        tex->id = id;
        tex->w = image->w / divisor;
        tex->h = image->h / divisor;
        tex->px.reserve(tex->w * tex->h);
        for (int y = 0; y < image->h; y += divisor)
            for (int x = 0; x < image->w; x += divisor) {
                unsigned sum = 0;
                for (int j = 0; j < divisor; ++j)
                    for (int i = 0; i < divisor; ++i)
                        sum += image->px[(y + j) * image->w + x + i] >> 24;
                const int n = divisor * divisor;
                tex->px.push_back(0x808080 | (((sum + n / 2) / n) << 24));
            }
        return tex;
    };
    if (size <= 42) {
        static const auto small = reduce(4, host_id + 1);
        return small;
    }
    if (size <= 88) {
        static const auto medium = reduce(2, host_id + 2);
        return medium;
    }
    return image;
}

bool font_sheet(const std::vector<uint32_t>& pixels) {
    // The faces relocate between levels. Check the neutral ink and
    // the coloured controller strip before using the 24-pixel pitch.
    if (pixels.size() != 256 * 128) return false;
    int ink = 0, colour = 0;
    for (unsigned i = 0; i < pixels.size(); ++i) {
        const auto p = pixels[i];
        if (i / 4096 == 6) colour += (p & 0xffffff) != 0x808080;
        else {
            if ((p & 0xffffff) != 0x808080 || (p >> 24) > 128) return false;
            ink += (p >> 24) != 0;
        }
    }
    return colour > 1000 && ink > 3000 && ink < 10000;
}

#if defined(__WIIU__)
// orig: (none) -- enhancement (atlas.h)
void render_buttons(std::vector<uint32_t>& sheet, int scale) {
    using namespace rac1::wiiu_buttons;
    const int stride = 256 * scale;
    for (int g = kCross; g < kEnd; ++g) {
        const Cell c = cell(g);
        const auto& icon = icons[picture(g)];
        uint32_t* const at = sheet.data() + (c.y * stride + c.x) * scale;
        for (int y = 0; y < 16 * scale; ++y) std::fill_n(at + y * stride, 24 * scale, 0x00808080u);
        draw_icon(icon, at + (24 - icon.width) / 2 * scale, stride, scale);
    }
}
#endif
std::vector<uint32_t> render_font(const std::vector<uint32_t>& pixels, int scale) {
    // RAC1 and RAC2 share the arched A and round counters. RAC1's faces
    // have different ink boxes, vertical offsets and a shaded lower half.
    constexpr std::u32string_view rows[] = {
        U"ABCDEFGHIJKLM", U"NOPQRSTUVWXYZ", U"abcdefghijklm", U"nopqrstuvwxyz",
        U"0123456789/™-", U".,?!'-():;+><¿¡\"", U"            œ", U"´`ˆ¨´`ˆ¨ÑñÇçIıß…"
    };
    // Identify each face once, from the height of A. The individual
    // characters' outlines must not depend on palette or baked shadows.
    auto ink = [&](int y) {
        for (int x = 0; x < 16; ++x)
            if ((pixels[y * 256 + x] >> 24) > 40) return true;
        return false;
    };
    const auto style = ink(1) ? oozla::Style::Heavy : ink(2) ? oozla::Style::Shaded : oozla::Style::Label;
    Face face;
    const int stride = 256 * scale;
    std::vector<uint32_t> out(stride * 128 * scale, 0x00808080);
    for (int row = 0; row < 8; ++row) {
        for (int col = 0; col < int(rows[row].size()); ++col) {
            const auto code = rows[row][col];
            if (code == ' ') continue;
            const int u = col * 16, v = row * 16;
            if (oozla::letter(code)) {
                face.letter(style, code, row == 7 && col == 12, out.data() + (v * stride + u) * scale, stride, scale);
                continue;
            }
            int x0 = 16, y0 = 16, x1 = 0, y1 = 0;
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x) {
                    if ((pixels[(v + y) * 256 + u + x] >> 24) <= 16) continue;
                    y0 = std::min(y0, y);
                    y1 = std::max(y1, y + 1);
                    if ((pixels[(v + y) * 256 + u + x] >> 24) > 40) {
                        x0 = std::min(x0, x);
                        x1 = std::max(x1, x + 1);
                    }
                }
            if (x1 <= x0 || y1 <= y0) continue;
            auto dest = out.data() + ((v + y0) * stride + u + x0) * scale;
            const int w = (x1 - x0) * scale, h = (y1 - y0) * scale;
            face.glyph(code, dest, stride, w, h, .42f * scale, .5f * scale);
            // Retain a gentle fade in the shaded faces without the stepped
            // palette or the baked low-resolution edges of the original.
            if (row < 6 && y1 - y0 > 6) {
                for (int y = 0; y < h; ++y) {
                    const float light = 1.f - .26f * y / h;
                    for (int x = 0; x < w; ++x) {
                        auto& p = dest[y * stride + x];
                        p = 0x808080 | (uint32_t((p >> 24) * light + .5f) << 24);
                    }
                }
            }
        }
    }
#if defined(__WIIU__)
    render_buttons(out, scale);
#else
    constexpr Button prompts[] = {Cross, Square, Triangle, Circle, L1, L2, R1, R2, StickR, StickL};  // (the disc's sheet has the right stick first)
    for (int i = 0; i < 10; ++i) {
        const auto& icon = icons[prompts[i]];
        const int x = (i < 8 ? i * 24 : 208 + (i - 8) * 24) + (24 - icon.width) / 2;
        draw_icon(icon, out.data() + (96 * stride + x) * scale, stride, scale);
    }
#endif
    return out;
}
} // namespace rac1::ui_atlas
