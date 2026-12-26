#pragma once

#include <cstdint>

namespace rac1 {

// Optional room adapter. Offline and other board modes run
// the original code with no callbacks installed.
struct RaceHooks {
    void (*talk)();
    bool (*ready)(uint32_t organiser);
    bool (*may_mount)();
    void (*mounted)(uint32_t board);
    bool (*result)(bool prize);
    bool (*finished)();
    void (*rank)();
    float (*sea)(float swell, bool drawing);
    float (*death_height)(float height);
    bool (*hit)(uint32_t target, uint32_t source);
};
inline const RaceHooks* g_race_hooks = nullptr;

} // namespace rac1
