#pragma once
#include <rac/ps2/ps2_fpu.h>

namespace rac1::extrap_pose {
// The numeric part of moby_anim_advance and hero_anim_advance. No event
// cursor, flags or writes to a moby. Only the adjacent key is available.
struct Clock {
    float pos = 0, speed = 0, rate = 0, next_rate = 0, scripted = 0;
    bool hero = false, blend = false, table = false, reset = false, reverse = false;

    bool advance(float fraction, float& value, bool& crossing) const {
        if (!(fraction > 0 && fraction <= 1 && rate > 0 && speed != 0)) return false;
        const float delta = table ? scripted - pos : blend ? rate : speed * rate;
        value = table && fraction == 1 ? scripted : pos + delta * fraction;
        if (hero) {
            if (value > 0.99f && value < 1.01f) value = 1;
            if (value > -.01f && value < .01f) value = 0;
        } else if (value >= 0x1.fep-1f && value <= 0x1.01p0f)
            value = 1;
        crossing = value >= 1 || value < 0;
        if (crossing) {
            if ((value < 0) != reverse || (reverse && hero)) return false;
            if (reset)
                value = 0;
            else if (reverse)
                value = 1.f + ps2fpu::div_nearest(value, rate) * next_rate;
            else
                value = ps2fpu::div_nearest(value - 1, rate) * next_rate;
        }
        return value >= 0 && value < 1;
    }
};
} // namespace rac1::extrap_pose
