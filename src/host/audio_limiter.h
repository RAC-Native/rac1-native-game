#pragma once
// src/host/audio_limiter.h — forwarding header: the high-precision mix's end (Options > Sound's Mix: High Precision), a
// look-ahead peak limiter on the float output (-0.2 dBFS, 1 ms of look-ahead, the channels together), lives in the shared
// engine now, engine/src/rac/audio/limiter.h (rac::audio::AudioLimiter, header-only, the module rac::audio; its
// docs/DESIGN.md section 7), this file's code apart from the namespace. RAC1's code keeps the name rac1::AudioLimiter
// through the using-declaration below. Host only; it sees only the output samples, never anything the game reads.
#if __has_include(<rac/audio/limiter.h>)
#include <rac/audio/limiter.h>
#else
#include "../../engine/src/rac/audio/limiter.h"
#endif

namespace rac1 {
using ::rac::audio::AudioLimiter;
}  // namespace rac1
