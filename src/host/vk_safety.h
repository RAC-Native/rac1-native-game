#pragma once
// src/host/vk_safety.h — forwarding header: the Vulkan renderer's safety net (docs/vulkan.md#when-vulkan-cannot-start: the
// markers vk_start_pending and vk_failed in the settings' folder that send a start to OpenGL when the last Vulkan run went
// wrong) lives in the shared engine now, engine/src/rac/vk/vk_safety.{h,cpp} (rac::vk_safety, the module rac::vk_safety,
// which has no Vulkan call of its own; its docs/DESIGN.md section 7), this file's code apart from names. RAC1's code keeps
// calling rac1::vk_safety:: through the alias below, and the variables keep their names (RAC1_VK_MARKERS, RAC1_VK_FAIL: the
// engine's RAC_ENV with RAC1's prefix). RAC1 links rac::vk_safety alone: its Vulkan context stays runtime/vk/vk_context.cpp.
#if __has_include(<rac/vk/vk_safety.h>)
#include <rac/vk/vk_safety.h>
#else
#include "../../engine/src/rac/vk/vk_safety.h"
#endif

namespace rac1 {
namespace vk_safety = ::rac::vk_safety;
}  // namespace rac1
