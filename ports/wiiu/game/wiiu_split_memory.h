#pragma once
#include "wiiu_split.h"
#include <game/ovl/ovl_reloc.h>
#include <runtime/kernel/ee_memory.h>
#include <algorithm>
#include <cstring>
#include <vector>

namespace rac1 {
// Direct EE stores bypass the PC's page journal. The players' hook already
// isolates the hero and the collision queries. Keep the renderer's working
// state from before the flip until the reader and world have taken their inputs.
// Local play can use the same host packet space as the online room menus
// (room_menu_zones.cpp, host_layout.h). Multiplayer enables 64 MB DMA.
class WiiuSplitMemory {
    struct Range { uint32_t at, size; };
    std::vector<Range> ranges;
    std::vector<uint8_t> image;
    static constexpr uint32_t spr = 0x4000;
public:
    void save() {
        wiiu_split_vu0(true);
        ranges.clear();
        uint32_t bytes = spr;
        auto keep = [&](uint32_t at, uint32_t size) {
            ranges.push_back({at, size});
            bytes += size;
        };
        keep(0x0012f400, 0x400);              // libc workspace used by draw callbacks
        keep(0x0015ebc0, 0x340);              // inventory and options
        keep(OV(0x0015ef40), 0x3000);         // draw counters, cursors, packet pair
        keep(OV(0x0016c838), 0x1000);         // text colour, projection and frustum
        keep(OV(0x0017dc40), 0x900);          // HUD elements
        keep(OV(0x00199e80), 0x1800);         // texture placements and groups
        keep(OV(0x001ac200), 0x600);          // moby pass
        // The original sky pass (Aridia, Blarg and Fleet) culls sprites
        // into their +1 bytes and allocates TEX0s in the asset itself.
        const uint32_t sky = lwu(OV(0x0016051c));
        if (sky && lh(sky + 8) > 0) {
            keep(lwu(sky + 0x1c), lhu(sky + 8) * 0x20);
            if (lh(sky + 0xc) > 0) keep(lwu(sky + 0x10), lhu(sky + 0xc) * 0x10);
        }
        // The overlay's remaining data includes level-specific draw buffers
        // (Novalis water, strip vertices, nanotech). Its end moves per level.
        const uint32_t first = OV(0x001c4050), last = OV(0x001ea880) + 0x120;
        if (last > first) keep(first, last - first);
        const uint32_t shadows = lwu(OV(0x0015f43c));
        if (shadows) keep(shadows, lwu(OV(0x0015f438)) * 0x20);
        const uint32_t hud = lwu(OV(0x0017e4d8) + 0x18);
        if (hud) {
            // Palette and picture tables (hud_tex_upload_set).
            uint32_t pictures = 0;
            for (uint32_t i = 0; i < 8; ++i) pictures = std::max(pictures, lwu(hud + 0x34 + i * 4));
            keep(hud, lwu(hud + 0x10) + pictures * 8);
        }
        image.resize(bytes);
        std::memcpy(image.data(), ee_get_scratchpad_base(), spr);
        auto* p = image.data() + spr;
        for (auto r : ranges) {
            std::memcpy(p, ee_get_ram_base() + r.at, r.size);
            p += r.size;
        }
        // sub_002a0858 flips to this buffer. Leave the first view's chain
        // intact and make room for the wider view's skinning records.
        sw(OV(0x001611b8) + 4 * (1 - lwu(OV(0x001611d0))), 0x03c00000);
        sw(OV(0x001611cc), 0x300000);
        sw(OV(0x0015f578), 0x60000);
    }
    void restore() {
        wiiu_split_vu0(false);
        std::memcpy(ee_get_scratchpad_base(), image.data(), spr);
        const auto* p = image.data() + spr;
        for (auto r : ranges) {
            std::memcpy(ee_get_ram_base() + r.at, p, r.size);
            p += r.size;
        }
    }
};
}
