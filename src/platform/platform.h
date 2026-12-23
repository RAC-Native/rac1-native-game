#pragma once
// src/platform/platform.h — forwarding header: the host's operating system behind one small interface (docs/platforms.md:
// the coroutine, files, the player's folders, processes, threads, the process's resources) lives in the shared engine now,
// engine/src/rac/platform/ (rac::platform: platform.h, platform_posix.cpp, platform_win32.cpp, the coroutine's ctx_switch.h
// and coroutine_*.S; its docs/DESIGN.md section 7), this code apart from names, with rac3-native-game's additions beside it
// (set_thread_name, place_thread, placement_report: RAC1 calls none of them). RAC1's code keeps calling rac1::platform::
// through the alias below; every variable keeps its name (RAC1_COROUTINE, RAC1_PYTHON ...: the engine's RAC_ENV with RAC1's
// prefix) and the folders theirs (rac1-native: CMakeLists.txt's description). The coroutine stays the hand-written switch
// (RAC_KNOB_COROUTINE 1; RAC1_UCONTEXT=ON compiles the ucontext one). src/platform/gpu_select.h (the GPU row) stays here.
//
// The engine's include path is given only to the program (rac::platform linked PRIVATE): the game's units (rac1_game,
// rac1_runtime, the formats, the setup's library, the tests) keep their flags and reach the engine's header by its place in
// the submodule. (With -DRAC_ENGINE_DIR those stay the submodule's.)
#if __has_include(<rac/platform/platform.h>)
#include <rac/platform/platform.h>
#else
#include "../../engine/src/rac/platform/platform.h"
#endif

namespace rac1 {
namespace platform = ::rac::platform;
}  // namespace rac1
