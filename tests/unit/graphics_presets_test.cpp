// graphics_presets_test.cpp: a preferences file from an older version keeps its preset's name when the player changed nothing, and its
// picture when they did (src/game/enhance/graphics_presets.h presets_fill_missing)
#include <game/enhance/graphics_presets.h>
#include <cstdio>
#include <cstring>
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s (preset %d, version %d)\n", __LINE__, #x, p, k); return 1; } } while (false)
int main() {
    using namespace rac1;
    // the versions by the rows their files lack: 0.7.0 to 0.9.0-preview.1, a day's builds with the fur alone, 0.9.0 and 0.9.1, this one
    struct Version { bool pixel, fur, lamps; };
    constexpr Version kVersions[] = {{true, true, true}, {true, false, true}, {false, false, true}, {false, false, false}};
    for (int k = 0; k < 4; ++k) {
        const Version& f = kVersions[k];
        for (int p = 0; p < PRESET_COUNT; ++p) {
            for (int gfx = 0; gfx < 2; ++gfx) {  // (Graphics: Original and Enhanced the same)
                // as graphics.cpp reads the file: the lacking rows at their defaults (the preset High's), Dynamic Shadows 0 or 1
                int v[S_COUNT] = {};
                v[S_GFX] = gfx;
                for (size_t i = 0; i < PRESET_ROW_COUNT; ++i) v[PRESET_ROWS[i]] = PRESETS[p][i];
                if (f.pixel) v[S_PIXEL_LIGHT] = 1;
                if (f.fur) v[S_FUR] = 1;
                if (f.lamps && v[S_DYN_SHADOWS] != 0) v[S_DYN_SHADOWS] = 1;
                int w[S_COUNT];
                std::memcpy(w, v, sizeof w);
                presets_fill_missing(v, f.pixel, f.fur, f.lamps);
                CHECK(preset_of(v) == p);
                CHECK(v[S_GFX] == gfx);
                // a row changed by hand (no preset has this strength): Custom, nothing new turned on, every other row kept
                w[S_SHADOW_STR] = 5;
                int c[S_COUNT];
                std::memcpy(c, w, sizeof c);
                presets_fill_missing(c, f.pixel, f.fur, f.lamps);
                CHECK(preset_of(c) == PRESET_COUNT);
                CHECK(c[S_PIXEL_LIGHT] == (f.pixel ? 0 : w[S_PIXEL_LIGHT]));
                CHECK(c[S_FUR] == (f.fur ? 0 : w[S_FUR]));
                CHECK(c[S_DYN_SHADOWS] == w[S_DYN_SHADOWS]);
                for (int s = 0; s < static_cast<int>(S_COUNT); ++s) CHECK(s == S_PIXEL_LIGHT || s == S_FUR || c[s] == w[s]);
            }
        }
    }
    // Per-Pixel Lighting turned off by hand in 0.9.1's High: still off
    int p = 2, k = 2, v[S_COUNT] = {};
    for (size_t i = 0; i < PRESET_ROW_COUNT; ++i) v[PRESET_ROWS[i]] = PRESETS[p][i];
    v[S_PIXEL_LIGHT] = 0;
    v[S_DYN_SHADOWS] = 1;
    presets_fill_missing(v, false, false, true);
    CHECK(v[S_PIXEL_LIGHT] == 0 && v[S_DYN_SHADOWS] == 1 && preset_of(v) == PRESET_COUNT);
    // Reactive Water is in no preset: on or off, the preset's name stays
    for (p = 0; p < PRESET_COUNT; ++p) {
        int r[S_COUNT] = {};
        for (size_t i = 0; i < PRESET_ROW_COUNT; ++i) r[PRESET_ROWS[i]] = PRESETS[p][i];
        r[S_REACTIVE_WATER] = 1;
        CHECK(preset_of(r) == p);
    }
    return 0;
}
