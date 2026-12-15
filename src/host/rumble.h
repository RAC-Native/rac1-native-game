#pragma once
// src/host/rumble.h — forwarding header: the gamepad's vibration motors, and a DualSense's adaptive triggers and light bar
// (#10), live in the shared engine now, engine/src/rac/pad/rumble.{h,cpp} (rac::rumble, the module rac::pad; its
// docs/DESIGN.md section 8), this file's code apart from names. The game's side stays src/game/enhance/vibration.h; RAC1's
// code keeps calling rac1::rumble:: through the alias below. How each system's pad is driven: the engine's header.
#if __has_include(<rac/pad/rumble.h>)
#include <rac/pad/rumble.h>
#else
#include "../../engine/src/rac/pad/rumble.h"
#endif

namespace rac1 {
namespace rumble = ::rac::rumble;
}  // namespace rac1
