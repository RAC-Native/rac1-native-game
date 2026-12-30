#pragma once
#include <runtime/gs/gs_types.h>
#include <bit>
#include <cstdlib>

namespace rac1::ui_atlas {
inline bool enabled() {
    static const char* const setting = std::getenv("RAC1_HD_TEXT");
    static const bool on = !setting || *setting != '0';
    return on;
}

// Q is unused by a flat GS sprite. Keep the low-resolution runs for the
// reference renderer. The modern reader draws one textured quad at the
// first run's position, adjusted by that run's offset in the 16x16 mask.
constexpr uint32_t tag = 0x46550000, continuation = tag | 0xffff;
constexpr uint32_t first(int id, int x, int y) { return tag | (id << 8) | (y << 4) | x; }
constexpr uint64_t ink(uint32_t colour, uint32_t note) { return colour | (uint64_t(note) << 32); }
constexpr uint64_t host_id = 1ull << 60;
const std::shared_ptr<const gs::TexImage>& options(int size = 128);
bool font_sheet(const std::vector<uint32_t>& pixels);
std::vector<uint32_t> render_font(const std::vector<uint32_t>& pixels, int scale);
#if defined(__WIIU__)
// (the sheet's button pictures alone, drawn again when the controls change: ports/wiiu/game/wiiu_buttons.h)
void render_buttons(std::vector<uint32_t>& sheet, int scale);
#endif
} // namespace rac1::ui_atlas
