// Display > HD Menus. Original silhouettes, in item order.
// Tint on first use. The normal sprite still supplies position, fade, pulse and clipping.
#include <game/render/equipment_icons.h>

#include <game/enhance/options_ui.hpp>
#include <runtime/gs/gs_types.h>
#include <runtime/kernel/ee_memory.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <memory>
#include <utility>

namespace rac1::equipment_icons {
namespace {
std::vector<Note> notes;
constexpr int size = 128, icons = 46;
constexpr uint16_t runs[] = {
#include "equipment_masks.inc"
};

constexpr uint32_t colour(int r, int g, int b) {
    return 0x80000000u | static_cast<uint32_t>(r | g << 8 | b << 16);
}
constexpr uint32_t mix(uint32_t a, uint32_t b, int weight) {
    auto channel = [&](int shift) {
        return (int((a >> shift) & 255) * (255 - weight) + int((b >> shift) & 255) * weight + 127) / 255;
    };
    return colour(channel(0), channel(8), channel(16));
}
constexpr uint32_t tint(int id) {
    if (id >= 33 || id == 30) return colour(176, 198, 255);  // items
    if (id <= 4) return colour(255, 227, 116);               // packs
    if (id <= 7) return colour(120, 215, 251);               // headgear
    if (id == 28 || id == 29) return colour(255, 137, 134);  // boots
    if (id == 12 || id == 22 || id >= 26) return colour(120, 231, 147);
    return colour(148, 157, 250);
}

constexpr bool supported(unsigned id) {
    return (id >= 2 && id <= 35 && id != 8) || (id >= 40 && id <= 45 && id != 43);
}

// Unused IDs have no runs. Check each drawing fills exactly one mask.
constexpr bool valid_masks() {
    size_t i = 0;
    for (unsigned id = 0; id < icons; ++id) {
        if (!supported(id)) continue;
        int n = 0;
        while (n < size * size && i < std::size(runs)) n += runs[i++] >> 8;
        if (n != size * size) return false;
    }
    return i == std::size(runs);
}
static_assert(valid_masks());

using Mask = std::array<uint8_t, size * size>;
const Mask& mask_for(unsigned id) {
    static const auto masks = [] {
        std::array<Mask, icons> out{};
        size_t i = 0;
        for (unsigned k = 0; k < icons; ++k) {
            if (!supported(k)) continue;
            for (auto p = out[k].begin(); p != out[k].end();) {
                const auto run = runs[i++];
                p = std::fill_n(p, run >> 8, static_cast<uint8_t>(run));
            }
        }
        return out;
    }();
    return masks[id];
}

void paint(gs::TexImage& tile, const Note& note, const Mask& mask) {
    constexpr uint32_t yellow = colour(255, 246, 51), gold = colour(248, 183, 64);
    const auto base = note.gold ? gold : tint(note.icon);
    const auto ink = note.focused ? yellow : base;
    tile.w = tile.h = size;
    tile.px.resize(size * size);
    for (int y = 0; y < size; ++y) {
        const int fade = std::abs(y - size / 2) * 255 / (size / 2);
        auto bg = mix(colour(37, 40, 58), colour(18, 21, 33), fade);
        bg = mix(bg, ink, fade * (y < size / 2 ? 50 : 19) / 255);
        for (int x = 0; x < size; ++x) {
            uint32_t pixel = bg;
            const int edge = std::min({x, y, size - 1 - x, size - 1 - y});
            if (edge < 4) pixel = note.gold ? gold : mix(colour(10, 13, 26), base, 100);
            else if (y < 9 && x >= 8 && x < size - 8) pixel = mix(bg, ink, 128);
            auto alpha = [&](int row) { return mask[row * size + x]; };
            if (y >= 6) pixel = mix(pixel, colour(2, 5, 22), alpha(y - 6));
            pixel = mix(pixel, ink, alpha(y));
            if (note.equipped) {
                const int dx = x - 105, dy = y - 105;
                if (dx * dx + dy * dy < 22 * 22) {
                    const bool check = dx >= -13 && dx <= 13 && std::abs(dy - 7 + std::abs(dx + 4)) <= 4;
                    pixel = check ? colour(140, 255, 169) : colour(14, 32, 33);
                }
            }
            tile.px[y * size + x] = pixel;
        }
    }
}
}  // namespace

void begin() { notes.clear(); }

void item(uint32_t address, unsigned id, bool focused, bool equipped, bool gold) {
    if (!options_ui::enabled() || id > 35 || !supported(id)) return;
    notes.push_back({address & ee_dma_addr_mask(), static_cast<uint8_t>(id), focused, equipped, gold});
}

void goodie(uint32_t address, unsigned id, bool focused) {
    if (!options_ui::enabled() || id > 5 || !supported(40 + id)) return;
    notes.push_back({address & ee_dma_addr_mask(), static_cast<uint8_t>(40 + id), focused, false, false});
}

std::vector<Note> take() {
    std::sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.address < b.address; });
    return std::exchange(notes, {});
}

// Only called on the chain reader, before the GS primitive passes to the drawing thread.
void apply(const Note& note, gs::Primitive& sprite) {
    static std::array<std::shared_ptr<const gs::TexImage>, icons * 8> tiles;
    const unsigned key = note.icon * 8 + note.focused + 2 * note.equipped + 4 * note.gold;
    auto& tile = tiles[key];
    if (!tile) {
        auto image = std::make_shared<gs::TexImage>();
        image->id = (1ull << 62) + key;
        paint(*image, note, mask_for(note.icon));
        tile = std::move(image);
    }
    sprite.tex = tile;
}
}  // namespace rac1::equipment_icons
