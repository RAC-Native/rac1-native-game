// src/profiler/host_profiler.h — forwarding header: the host's frame profiler (the debug menu's Profiler tab,
// src/_devtools/dev_profiler.cpp; RAC1_PROFILER_DUMP, RAC1_PROFILER_CSV, RAC1_PROFILER_TRACE, docs/env-vars.md) lives in the
// shared engine now, engine/src/rac/profiler/ (rac::prof, the target rac::profiler; its docs/DESIGN.md section 7), this code
// apart from names. R&C1's stages, workers, parts and options are src/rac_game/profiler_zones.def (CMakeLists.txt's
// RAC_GAME_PROFILER_ZONES); every variable keeps its RAC1_ name. RAC1's code keeps calling rac1::prof:: through the alias below
// and RAC1_PROF_ZONE. src/profiler/perf_switch.h stays here.
//
// The engine's header reads the zones through <rac/profiler/zones.def>: a unit that includes this file has the engine's src/
// on its include path (rac1_profiler links rac::profiler), the one difference in the game's units' flags.
#pragma once

#include <rac/profiler/host_profiler.h>

namespace rac1 {
namespace prof = ::rac::prof;
}  // namespace rac1

#define RAC1_PROF_ZONE(stage) RAC_PROF_ZONE(stage)
