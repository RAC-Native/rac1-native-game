// graphics_presets.h: the Graphics and Display pages' settings and the presets' values, with no game or renderer behind them (the unit
// test tests/unit/graphics_presets_test.cpp includes this alone). The pages: graphics.cpp
#pragma once

#include <cstddef>
#include <cstdint>

namespace rac1 {
// The settings
// (S_GFX: Graphics, 0 Original, 1 Enhanced; S_PRESET: no value of its own, the rows' match with PRESETS; S_LIGHTING: 0 Low,
// S_GPU: the GPU row, the choice kept by name and UUID (State::gpu_name), never in the EE bytes (after S_PRESET: the RAM hashes);
// 1 Medium, 2 High, 3 Original (LIGHTING_ORIGINAL, #138: the original's lighting under the effects) - until the switch, 0 was
// Original and 1..3 Low..High)
enum Setting : uint32_t { S_DISPLAY, S_MONITOR, S_WINDOW, S_SCALE, S_ASPECT, S_FIT, S_LOD, S_FOV, S_VSYNC, S_CAP, S_LIGHTING, S_DYN_SHADOWS, S_SEC_LIGHTS, S_SHADOW_DIST, S_AO, S_MIPS, S_SHADOW_STR, S_SUN_RAYS, S_AO_STR, S_HUD, S_RENDERER, S_SURFACE, S_PARTICLES, S_GRASS, S_WREFL, S_GFX, S_PRESET, S_GPU, S_DETAIL_LAYERS, S_GRID_MENUS, S_FUR, S_PIXEL_LIGHT, S_FOCUS_PAUSE, S_GAME_SPEED, S_REACTIVE_WATER, S_FXAA, S_COUNT };
static_assert(S_GFX <= 0x20, "the settings' values in the EE's memory (those before S_GFX) end where the step bytes begin");

// The presets: the rows under Graphics they set (by index into each row's values), Low, Medium, High. Chosen for their cost at
// 5120 x 1440 (docs/settings.md#presets): Low the sun's shadows at 1024 with cheap materials, no occlusion or rays; Medium the maps
// at 2048, all the lights, GTAO at half resolution, Low rays; High the maps at 4096, dynamic shadows, MXAO, Low rays (High's were
// too strong: Daino, 2026-11-02 - stronger by hand), High materials, grass and particles. Water Reflections: Low the cube map, Medium
// and High the planar view (its cost: docs/materials.md#water-reflections)
constexpr Setting PRESET_ROWS[] = {S_LIGHTING, S_SHADOW_STR, S_SHADOW_DIST, S_DYN_SHADOWS, S_SEC_LIGHTS, S_AO, S_AO_STR, S_SUN_RAYS, S_SURFACE, S_GRASS, S_PARTICLES, S_WREFL, S_PIXEL_LIGHT, S_FUR};
constexpr int PRESET_COUNT = 3;  // (and Custom, 3: the rows match none)
constexpr int PRESETS[PRESET_COUNT][sizeof(PRESET_ROWS) / sizeof(Setting)] = {
    // light  strength  distance       dynamic  secondary   AO           AO int.  rays     surface  grass  particles  reflections  per pixel  fur
    {0,       2,        1,  /* 80 */   0,       1,          0,           2,       0,       1,       0,     1,         0,           0,         0},  // Low
    {1,       2,        2,  /* 140 */  0,       2,          5,  /* GTAO 1/2 */ 2, 1,     1,       1,     2,         1,           1,         1},  // Medium
    {2,       2,        3,  /* max */  2,       2,          9,  /* MXAO */     2, 1,     2,       2,     2,         1,           1,         1},  // High
};
constexpr int PRESET_DEFAULT = 2;  // (the rows' values before any choice: High, what Graphics: Enhanced first shows)

constexpr size_t PRESET_ROW_COUNT = sizeof(PRESET_ROWS) / sizeof(Setting);
// orig: (none) — enhancement: the preset the rows `v` match (PRESET_COUNT: none of them, Custom)
inline int preset_of(const int* v) {
    for (int p = 0; p < PRESET_COUNT; ++p) {
        bool same = true;
        for (size_t i = 0; i < PRESET_ROW_COUNT && same; ++i) same = v[PRESET_ROWS[i]] == PRESETS[p][i];
        if (same) return p;
    }
    return PRESET_COUNT;
}

// orig: (none) — enhancement: the preset rows a preferences file does not hold, written by a version before they joined the presets
// (Per-Pixel Lighting, Ratchet's Fur; `lamps`: Dynamic Shadows known only as Off or On, before Full), whatever `v` has there. The rows
// it does hold are a preset's: the player changed nothing, the preset is kept by name and gives the missing ones. Else they were
// changed by hand: the picture is kept as it was, the missing ones off and Dynamic Shadows On
inline void presets_fill_missing(int* v, bool pixel, bool fur, bool lamps) {
    if (!pixel && !fur && !lamps) return;
    auto missing = [=](Setting s) { return (s == S_PIXEL_LIGHT && pixel) || (s == S_FUR && fur); };
    int kept = PRESET_COUNT;
    for (int p = 0; p < PRESET_COUNT && kept == PRESET_COUNT; ++p) {
        bool same = true;
        for (size_t i = 0; i < PRESET_ROW_COUNT && same; ++i) {
            const Setting s = PRESET_ROWS[i];
            if (missing(s)) continue;
            same = s == S_DYN_SHADOWS && lamps ? (v[s] != 0) == (PRESETS[p][i] != 0) : v[s] == PRESETS[p][i];
        }
        if (same) kept = p;
    }
    if (kept < PRESET_COUNT) {
        for (size_t i = 0; i < PRESET_ROW_COUNT; ++i) v[PRESET_ROWS[i]] = PRESETS[kept][i];
        return;
    }
    if (pixel) v[S_PIXEL_LIGHT] = 0;
    if (fur) v[S_FUR] = 0;
    if (lamps && v[S_DYN_SHADOWS] != 0) v[S_DYN_SHADOWS] = 1;
}
}  // namespace rac1
