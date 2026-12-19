// runtime/kernel/ee_memory.h: forwarding header. This part of the PS2 runtime lives in the shared engine now, engine/src/rac/ps2/ee_memory.h
// (rac::ps2, stage A5; rac1's form through its knobs in CMakeLists.txt), in namespace rac1 (RAC_PS2_NS).
#pragma once

#include <runtime/kernel/hot_inline.h>  // (RAC1_HOT_INLINE for rac1's code that reaches it through this header)
#include <rac/ps2/ee_memory.h>
#if defined(__WIIU__)

// (the Wii U port's names for the engine's big-endian layer, RAC_KNOB_EE_WORDS_BE: ports/wiiu/ENGINE_PLAN.md)
#if defined(RAC_PS2_EE_WORDS_BE) && RAC_PS2_EE_WORDS_BE
#define RAC1_EE_WORDS_BE 1
#endif
#define RAC1_EE_WORDS_ONLY(T) RAC_PS2_EE_WORDS_ONLY(T)

#include <runtime/kernel/vu0.h>
namespace rac1 {
RAC1_EE_WORDS_ONLY(Vec4);  // (a VF register's four floats: laid out as EE memory)
}  // namespace rac1
#endif
