#ifndef RAC1_HOST_SOUND_LISTENERS_H
#define RAC1_HOST_SOUND_LISTENERS_H
// Who hears the world's sounds in a local split screen and over the network (docs/multi-hero-n.md 21.2). The game has one listener, its camera:
// with several players on one machine a sound far from player 1 was silent even beside player 2. Each sound is now heard
// from the nearest player's camera (distance, pan, Doppler, occlusion). The hook gives the cameras, player 1's (the one in
// place) first; null, or fewer than two: the original's one listener, in every path.
#include <game/math/vecmath.h>

#include <cstdint>

namespace rac1 {
constexpr int kSoundListenersMax = 4;
struct SoundListener {
    Vec4 pos{};
    Mat4 rows{};           // the camera's rows (0x166fd0)
    int32_t under = 0;     // its hero under water, and the water's height
    float surface = 0.0f;
    uint32_t hero = 0;     // its hero's moby
    bool own = false;      // over the network: this machine's player (what it hears is from here)
};
extern int (*g_sound_listeners_hook)(SoundListener* out, int max);  // sound.cpp
// the nearest listener to `p`: its index and distance; -1 with the original's one listener
int sound_nearest_listener(const Vec4& p, float* distance);
}  // namespace rac1
#endif
