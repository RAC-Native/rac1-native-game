#pragma once

namespace rac1 {
// Prepared on the main thread. Each view consumes a GX2 ring slot. Only the
// last submits the composite to the displays. Coordinates here start at bottom left.
struct WiiuView {
    int slot = 0, count = 1, layout = 0;
    bool first = true, last = true;

    static float stacked_width(float base) {
        return base > 1.0f ? 8.0f / 3.0f : base;
    }

    float widen(float base) const {
        if (count != 2 || layout == 2) return base;
        // Hold the vertical field of view. A portrait half is narrower than 4:3.
        return layout == 0 ? 2.0f / 3.0f : stacked_width(base);
    }

    void rect(int& x, int& y, int& w, int& h) const {
        if (count < 2) return;
        if (layout != 1) w /= 2, x = (slot & 1) * w;
        if (layout != 0) h /= 2, y = (1 - (layout == 1 ? slot : slot / 2)) * h;
    }
};
inline WiiuView g_wiiu_view;
// Game thread only. It can build view two while GX2 still reads view one.
inline bool g_wiiu_extra_draw = false;
void wiiu_split_vu0(bool begin);  // mrp_lod.cpp
}
void wiiu_gfx_frame();
