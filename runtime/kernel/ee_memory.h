// runtime/kernel/ee_memory.h: forwarding header. This part of the PS2 runtime lives in the shared engine now, engine/src/rac/ps2/ee_memory.h
// (rac::ps2, stage A5; rac1's form through its knobs in CMakeLists.txt), in namespace rac1 (RAC_PS2_NS).
#pragma once

#include <runtime/kernel/hot_inline.h>  // (RAC1_HOT_INLINE for rac1's code that reaches it through this header)
#include <rac/ps2/ee_memory.h>
