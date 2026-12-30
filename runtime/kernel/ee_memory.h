// runtime/kernel/ee_memory.h: forwarding header. This part of the PS2 runtime lives in the shared engine now, engine/src/rac/ps2/ee_memory.h
// (rac::ps2, stage A5; rac1's form through its knobs in CMakeLists.txt), in namespace rac1 (RAC_PS2_NS).
#pragma once

#if defined(__WIIU__)
#include <array>
#include <rac/math/vec.h>
#endif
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
struct VUVector;
RAC1_EE_WORDS_ONLY(VUVector);  // (four 32-bit lanes: the same)
// (what the engine's moby and crate code and the game's classes on it read and write whole: a vector, an array of words)
RAC1_EE_WORDS_ONLY(math::Vec4);
template <size_t N>
struct ee_words_only<std::array<float, N>> : std::true_type {};
template <size_t N>
struct ee_words_only<std::array<uint32_t, N>> : std::true_type {};
}  // namespace rac1
#endif
