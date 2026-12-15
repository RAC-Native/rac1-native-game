#pragma once
// runtime/vk/vk_context.h — forwarding header: the Vulkan device context (docs/vulkan.md) lives in the shared engine now,
// engine/src/rac/vk/vk_context.{h,cpp} (rac::vk, the target rac::vk; its docs/DESIGN.md section 7 and docs/compat.md), this
// code apart from names, with RAC_KNOB_VK_RAY_TRACING 1 (Water Reflections' RT values), RAC_KNOB_VK_GPU_CHOICE 1 (the GPU row:
// list_gpus, set_gpu_choice, device_name, RAC1_GPU, the [gpu] lines), RAC_KNOB_VK_PERF 0 (none of rac3-native-game's device
// features or frame switches: each switch off unless set to 1) and the profiler's swapchain zone (RAC_PROF_ACQUIRE 1 in
// src/rac_game/profiler_zones.def). Every variable keeps its name (RAC1_VK_FAIL, RAC1_VK_VALIDATION, RAC1_RT ...).
// RAC1's code keeps calling vk::... : rac1::vk stays a namespace of RAC1's own (it holds vk::shaders, the shaders built by
// tools/gen_vk_shaders.py, and the declarations of gs_blend.h, mrp_rt.h, mrp_reflect.h) that shows the engine's names too.
// A build without the shaders calls vk::init_no_shaders in place of vk::init (src/host/orig_main.cpp).
// On macOS the same API is the Metal renderer's, runtime/mtl/vk_on_metal.mm, compiled in the engine's rac::vk in place of
// its vk_context.cpp (RAC_GAME_VK_APPLE_SOURCES, CMakeLists.txt).
#include <rac/vk/vk_context.h>

namespace rac1::vk {
using namespace ::rac::vk;
}  // namespace rac1::vk
