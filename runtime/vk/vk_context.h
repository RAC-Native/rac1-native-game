#pragma once

#include <volk.h>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <chrono>
#include <vector>

struct GLFWwindow;
struct ImDrawData;

// (the API's types in a namespace of their own, brought into rac1::vk below: with two backends' functions beside rac1::vk's,
// argument-dependent lookup on these types must find none of them)
namespace rac1::vk_types {

constexpr uint32_t kFramesInFlight = 2;

struct GpuBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr;
};

struct GpuImage {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkImageView depth_view = VK_NULL_HANDLE;  // (a sampled depth-and-stencil image: its depth alone, for sampling it)
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t layers = 1;
    uint32_t mip_levels = 1;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
};

struct RingAlloc {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    void* ptr = nullptr;
};

struct RenderTarget {
    VkImageView color_view = VK_NULL_HANDLE;
    VkFormat color_format = VK_FORMAT_UNDEFINED;
    VkImageView depth_view = VK_NULL_HANDLE;
    VkFormat depth_format = VK_FORMAT_UNDEFINED;
    VkImageView stencil_view = VK_NULL_HANDLE;
    uint32_t width = 0;
    uint32_t height = 0;
};

struct GraphicsPipelineDesc {
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkShaderModule vs = VK_NULL_HANDLE;
    VkShaderModule fs = VK_NULL_HANDLE;
    VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    std::vector<VkVertexInputBindingDescription> vertex_bindings;
    std::vector<VkVertexInputAttributeDescription> vertex_attribs;
    VkPolygonMode polygon_mode = VK_POLYGON_MODE_FILL;
    VkCullModeFlags cull_mode = VK_CULL_MODE_NONE;
    bool depth_clamp = false;
    bool depth_bias_enable = false;
    float depth_bias_constant = 0.0f;
    float depth_bias_slope = 0.0f;
    bool depth_test = true;
    bool depth_write = true;
    VkCompareOp depth_compare = VK_COMPARE_OP_LESS_OR_EQUAL;
    bool stencil_test = false;
    VkStencilOpState stencil_front{};
    VkStencilOpState stencil_back{};
    bool blend_enable = false;
    VkBlendFactor src_color_blend = VK_BLEND_FACTOR_SRC_ALPHA;
    VkBlendFactor dst_color_blend = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    VkBlendOp color_blend_op = VK_BLEND_OP_ADD;
    VkBlendFactor src_alpha_blend = VK_BLEND_FACTOR_ONE;
    VkBlendFactor dst_alpha_blend = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    VkBlendOp alpha_blend_op = VK_BLEND_OP_ADD;
    VkColorComponentFlags color_write_mask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkFormat color_format = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormat depth_format = VK_FORMAT_UNDEFINED;  // (0 = use depth_stencil_format() when has_depth_attachment is true)
    bool has_depth_attachment = true;
    // (false: made inside a frame, the pipeline takes the formats of the target being drawn into, whatever the fields above
    // say; true: always the fields' - a pipeline made in the middle of a frame for another target, as the occlusion's)
    bool formats_from_desc = false;
    bool has_stencil_attachment = true;
    std::vector<VkDynamicState> extra_dynamic_states;
    uint32_t shading_rate = 1;  // (RAC1_RT_RES=2: 2 = one fragment per 2x2 pixels, when the device can; testing)
};

}  // namespace rac1::vk_types

namespace rac1::vk {

using vk_types::kFramesInFlight;
using vk_types::GpuBuffer;
using vk_types::GpuImage;
using vk_types::RingAlloc;
using vk_types::RenderTarget;
using vk_types::GraphicsPipelineDesc;

// Why init returned false: the kind (the Renderer row's words); see init_failure below
enum class InitFailure { kNone, kNoShaders, kNoDriver, kNoVulkan13, kNoDevice, kMissing, kOther };

// The backend running the API below (docs/d3d12-plan.md): Vulkan, or (Windows) Direct3D 12 by the same calls. Chosen before
// init; where the build has no Direct3D 12 (Linux, macOS) select_backend(kD3D12) is ignored and backend() is kVulkan.
enum class Backend { kVulkan, kD3D12 };
void select_backend(Backend b);
Backend backend();
bool backend_available(Backend b);

#include <runtime/vk/vk_api.inc>

}  // namespace rac1::vk

// With two backends in the game (Windows, RAC1_VK_DISPATCH): each backend's implementation of the same API, in a namespace of
// its own (runtime/vk/vk_context.cpp: native, runtime/d3d12/: d3d12); runtime/vk/vk_dispatch.cpp forwards rac1::vk's calls to
// the one chosen. Declared only for those files (RAC1_VK_IMPL_DECLS).
#if defined(RAC1_VK_DISPATCH) && defined(RAC1_VK_IMPL_DECLS)
namespace rac1::vk::native {
#include <runtime/vk/vk_api.inc>
}  // namespace rac1::vk::native
namespace rac1::vk::d3d12 {
#include <runtime/vk/vk_api.inc>
}  // namespace rac1::vk::d3d12
#endif
