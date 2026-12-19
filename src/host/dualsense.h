#pragma once
// src/host/dualsense.h — forwarding header: the DualSense's output report, written to the pad directly (#10), lives in the
// shared engine now, engine/src/rac/pad/dualsense.{h,cpp} (rac::dualsense, the module rac::pad; its docs/DESIGN.md
// section 8), this file's code apart from names. RAC1's code keeps calling rac1::dualsense:: through the alias below, and
// the variable keeps its name (RAC1_DUALSENSE_OUT: the engine's RAC_ENV with RAC1's prefix, CMakeLists.txt). The report's
// layout and where it goes: the engine's header.
// (The engine's include path is given only to the program and the tests that link rac::pad; elsewhere the header is
// reached by its place in the submodule.)
#if __has_include(<rac/pad/dualsense.h>)
#include <rac/pad/dualsense.h>
#else
#include "../../engine/src/rac/pad/dualsense.h"
#endif

namespace rac::dualsense {
// Windows, a DualSense over Bluetooth that the game reads itself (#191): its GLFW slot (-1 none) and its state, as the
// host's input polled it last (orig_main.cpp, host_state; the main thread's, as GLFW is)
inline int g_read_slot = -1;
inline Input g_read;
// orig: (host) `s`, GLFW's state of slot `j`, replaced with what the game read itself, if it did
template <typename GamepadState>
void read_over(int j, GamepadState& s) {
    if (j != g_read_slot || j < 0) return;
    for (int b = 0; b < 15; ++b) s.buttons[b] = g_read.buttons[b] ? 1 : 0;
    for (int a = 0; a < 6; ++a) s.axes[a] = g_read.axes[a];
}
}  // namespace rac::dualsense

namespace rac1 {
namespace dualsense = ::rac::dualsense;
}  // namespace rac1
