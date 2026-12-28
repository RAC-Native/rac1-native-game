// The sharp fonts' sheets made at a level's start. ((2026-12-27) a sheet's sharp form, ui/atlas.h's render_font, is 36 ms of this machine: made
// when the HUD wrote its first word, it was a late frame in the middle of the game)
#include "mrp_2d_gx2.h"

#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/render/mrp_2d.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

namespace rac1 {

// orig: (none) -- enhancement (mrp_2d_gx2.h). The sheets are the effect textures 1 to 3 (hud.cpp's effect_tex0: 0x16d180, 16 bytes each, their
// texels and palettes in quadwords from *0x15f420), read where the game keeps them, as the GS will have them
void wiiu_fonts_ahead(int height) {
    constexpr uint32_t kFirst = 1, kLast = 3;
    static uint32_t seen[5] = {};
    static int wait = 0, tries = 0;
    const uint32_t base = lwu(OV(0x0015f420)), table = OV(0x0016d180);
    const uint32_t key[5] = {lwu(0x0015ed84), base, lwu(table + 0x18), lwu(table + 0x28), lwu(table + 0x38)};
    if (base == 0 || height <= 0 || std::memcmp(key, seen, sizeof key) == 0) return;
    if (wait > 0) {
        --wait;
        return;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const int scale = std::clamp((height + 359) / 360, 2, 8);  // (mrp_2d.cpp's build)
    uint32_t found = 0;
    for (uint32_t i = kFirst; i <= kLast; ++i) {
        const uint32_t e = table + i * 0x10;
        if (lh(e + 0xc) != 8 || lh(e + 0xe) != 7) continue;  // (256 x 128)
        const uint32_t texels = base + lhu(e + 8) * 0x10, palette = base + lhu(e + 0xa) * 0x10;
        if (texels + 0x8000 > 0x02000000 || palette + 0x400 > 0x02000000) continue;
        uint32_t clut[256];
        for (uint32_t c = 0; c < 256; ++c) clut[c] = lwu(palette + ((c & ~0x18u) | (c & 8) << 1 | (c & 0x10) >> 1) * 4);  // (CSM1's order)
        std::vector<uint32_t> sheet(256 * 128);
        for (uint32_t k = 0; k < sheet.size(); ++k) sheet[k] = clut[lbu(texels + k)];
        found += mrp_2d_font_ahead(std::move(sheet), scale) ? 1u : 0u;
    }
    // (the level not there yet, or one without the three: a few more looks)
    if (found < kLast - kFirst + 1 && ++tries < 10) {
        wait = 30;
        return;
    }
    std::printf("[wiiu] fonts: %u sheets of level %d ready, %.1f ms\n", found, static_cast<int>(key[0]),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    std::memcpy(seen, key, sizeof key);
    tries = 0;
}

}  // namespace rac1
