#pragma once
#include <runtime/kernel/ee_memory.h>
#include <cstring>
#include <vector>

namespace rac1 {
// Direct EE memory has no frame journal. Take the image before the packet
// flip, and return it only once the chain and the world own their inputs.
// Only the extra view runs between these calls.
class WiiuSplitMemory {
    static constexpr size_t ram = 32u << 20;
    static constexpr size_t spr = 0x4000;
    std::vector<uint8_t> image;
public:
    void save() {
        image.resize(ram + spr);
        std::memcpy(image.data(), ee_get_ram_base(), ram);
        std::memcpy(image.data() + ram, ee_get_scratchpad_base(), spr);
    }
    void restore() {
        auto* p = ee_get_ram_base();
        for (size_t i = 0; i < ram; i += 4096) {
            if (std::memcmp(p + i, image.data() + i, 4096) == 0) continue;
            std::memcpy(p + i, image.data() + i, 4096);
        }
        std::memcpy(ee_get_scratchpad_base(), image.data() + ram, spr);
    }
};
}
