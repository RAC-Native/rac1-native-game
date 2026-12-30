#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace rac1::skins {

// clank_glow_blink and clank_ship_update pulse blue up to 100. Red follows
// eight below blue, plus 80 at one health and up to 112 more after a hit.
constexpr std::array<float, 3> clank_eyes(uint32_t eyes, float r, float g, float b, bool preview = false) {
    const float pulse = preview ? 1.0f : std::clamp(b / 100.0f, 0.0f, 1.0f);
    const float warning = preview ? 0.0f : std::clamp((r - b + 8.0f) / 112.0f, 0.0f, 1.0f);
    const auto mix = [&](uint32_t channel, float original) {
        return (channel & 255u) * pulse * (1.0f - warning) + original * warning;
    };
    return {mix(eyes >> 16, r), mix(eyes >> 8, g), mix(eyes, b)};
}

}  // namespace rac1::skins
