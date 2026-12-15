// The rac1::vk API with two backends in the game (Windows; docs/d3d12-plan.md): Vulkan (runtime/vk/vk_context.cpp, its API in
// rac1::vk::native) and Direct3D 12 (runtime/d3d12/, rac1::vk::d3d12, which also points volk's function pointers at its own
// versions of the Vulkan commands the rendering modules record). select_backend picks one before init; every call is forwarded to
// it. Built only where both are (RAC1_VK_DISPATCH).
#define RAC1_VK_IMPL_DECLS
#include <runtime/vk/vk_context.h>

namespace rac1::vk {

namespace {
bool g_d3d12 = false;
}  // namespace

// orig: (host)
void select_backend(Backend b) {
    if (!is_active()) g_d3d12 = b == Backend::kD3D12;
}
// orig: (host)
Backend backend() { return g_d3d12 ? Backend::kD3D12 : Backend::kVulkan; }
// orig: (host)
bool backend_available(Backend) { return true; }

#define RAC1_FWD(ret, name, params, args) \
    ret name params { return g_d3d12 ? d3d12::name args : native::name args; }

RAC1_FWD(bool, init, (GLFWwindow* window, bool vsync, bool headless), (window, vsync, headless))
RAC1_FWD(InitFailure, init_failure, (), ())
RAC1_FWD(const std::string&, init_failure_text, (), ())
RAC1_FWD(void, set_device_lost_hook, (void (*fn)(const char* where)), (fn))
RAC1_FWD(void, shutdown, (), ())
RAC1_FWD(bool, is_active, (), ())
RAC1_FWD(void, wait_idle, (), ())
RAC1_FWD(void, set_vsync, (bool vsync), (vsync))
RAC1_FWD(void, set_frame_timing, (bool on), (on))
RAC1_FWD(double, last_frame_gpu_ms, (uint64_t* frame), (frame))
RAC1_FWD(double, last_fence_wait_ms, (), ())
RAC1_FWD(void, set_force_fifo, (bool on), (on))
RAC1_FWD(bool, present_feedback_supported, (), ())
RAC1_FWD(void, set_present_feedback, (bool on), (on))
RAC1_FWD(void, poll_presents, (), ())
RAC1_FWD(void, take_present_times, (std::vector<std::chrono::steady_clock::time_point>& out), (out))
RAC1_FWD(void, begin_frame, (int win_w, int win_h, float r, float g, float b, float a), (win_w, win_h, r, g, b, a))
RAC1_FWD(void, render_imgui, (ImDrawData* draw_data), (draw_data))
RAC1_FWD(void, end_frame, (), ())
RAC1_FWD(void, flush_cmd, (), ())
RAC1_FWD(void, submit_immediate, (const std::function<void(VkCommandBuffer)>& fn), (fn))
RAC1_FWD(double, timed_submit, (const std::function<void(VkCommandBuffer)>& record), (record))
RAC1_FWD(bool, has_float64, (), ())
RAC1_FWD(bool, float64_slow, (), ())
RAC1_FWD(bool, rt_enabled, (), ())
RAC1_FWD(bool, has_shading_rate, (), ())
RAC1_FWD(uint32_t, as_scratch_alignment, (), ())
RAC1_FWD(VkDeviceAddress, buffer_address, (VkBuffer b), (b))
RAC1_FWD(VkInstance, instance, (), ())
RAC1_FWD(VkPhysicalDevice, physical_device, (), ())
RAC1_FWD(VkDevice, device, (), ())
RAC1_FWD(uint32_t, graphics_queue_family, (), ())
RAC1_FWD(VkQueue, graphics_queue, (), ())
RAC1_FWD(VkCommandBuffer, cmd, (), ())
RAC1_FWD(VkDescriptorPool, imgui_descriptor_pool, (), ())
RAC1_FWD(VkFormat, color_format, (), ())
RAC1_FWD(VkFormat, swapchain_format, (), ())
RAC1_FWD(VkFormat, depth_stencil_format, (), ())
RAC1_FWD(uint32_t, frame_index, (), ())
RAC1_FWD(uint64_t, frame_number, (), ())
RAC1_FWD(int, main_width, (), ())
RAC1_FWD(int, main_height, (), ())
RAC1_FWD(int, current_target_width, (), ())
RAC1_FWD(int, current_target_height, (), ())
RAC1_FWD(const RenderTarget&, current_target, (), ())
RAC1_FWD(GpuImage&, main_color_image, (), ())
RAC1_FWD(GpuImage&, main_depth_image, (), ())
RAC1_FWD(GpuImage&, active_color_image, (), ())
RAC1_FWD(GpuImage&, active_depth_image, (), ())
RAC1_FWD(void, scaled_scene_begin, (int win_w, int win_h, int bw, int bh), (win_w, win_h, bw, bh))
RAC1_FWD(void, scaled_scene_end, (int win_w, int win_h), (win_w, win_h))
RAC1_FWD(bool, scaled_scene_active, (), ())
RAC1_FWD(void, push_target,
         (const RenderTarget& rt, bool clear_color, const float rgba[4], bool clear_depth, float depth_val, bool clear_stencil,
          uint32_t stencil_val),
         (rt, clear_color, rgba, clear_depth, depth_val, clear_stencil, stencil_val))
RAC1_FWD(void, pop_target, (), ())
RAC1_FWD(void, ensure_rendering, (), ())
RAC1_FWD(void, end_rendering, (), ())
RAC1_FWD(void, set_viewport, (int x, int y, int w, int h, float min_depth, float max_depth), (x, y, w, h, min_depth, max_depth))
RAC1_FWD(void, get_viewport, (int out_vp[4]), (out_vp))
RAC1_FWD(void, set_scissor, (bool enable, int x, int y, int w, int h), (enable, x, y, w, h))
RAC1_FWD(void, clear_attachments, (bool color, const float rgba[4], bool depth, float depth_val, bool stencil, uint32_t stencil_val),
         (color, rgba, depth, depth_val, stencil, stencil_val))
RAC1_FWD(uint32_t, find_memory_type, (uint32_t type_bits, VkMemoryPropertyFlags props), (type_bits, props))
RAC1_FWD(VkMemoryPropertyFlags, readback_memory_flags, (), ())
RAC1_FWD(bool, create_buffer, (VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, GpuBuffer& out, bool map),
         (size, usage, props, out, map))
RAC1_FWD(void, destroy_buffer, (GpuBuffer& buf), (buf))
RAC1_FWD(void, destroy_buffer_now, (GpuBuffer& buf), (buf))
RAC1_FWD(bool, upload_buffer, (GpuBuffer& dst, const void* data, VkDeviceSize size, VkBufferUsageFlags usage), (dst, data, size, usage))
RAC1_FWD(RingAlloc, alloc_ring, (VkDeviceSize size, VkDeviceSize alignment), (size, alignment))
RAC1_FWD(bool, create_image,
         (uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect, GpuImage& out, uint32_t layers,
          VkImageCreateFlags flags, VkImageViewType view_type, uint32_t mip_levels),
         (w, h, format, usage, aspect, out, layers, flags, view_type, mip_levels))
RAC1_FWD(void, destroy_image, (GpuImage& img), (img))
RAC1_FWD(void, destroy_image_now, (GpuImage& img), (img))
RAC1_FWD(void, transition_image, (VkCommandBuffer cb, GpuImage& img, VkImageLayout new_layout), (cb, img, new_layout))
RAC1_FWD(void, upload_image_2d,
         (GpuImage& img, const void* data, size_t byte_size, int x, int y, int w, int h, int row_length, uint32_t layer, uint32_t mip_level),
         (img, data, byte_size, x, y, w, h, row_length, layer, mip_level))
RAC1_FWD(void, blit_image,
         (GpuImage& src, int sx0, int sy0, int sx1, int sy1, GpuImage& dst, int dx0, int dy0, int dx1, int dy1, VkFilter filter,
          VkImageAspectFlags aspect, VkImageLayout dst_final_layout),
         (src, sx0, sy0, sx1, sy1, dst, dx0, dy0, dx1, dy1, filter, aspect, dst_final_layout))
RAC1_FWD(void, read_image_rgba, (GpuImage& src, int w, int h, void* out_rgba), (src, w, h, out_rgba))
RAC1_FWD(void, copy_image,
         (GpuImage& src, int sx, int sy, GpuImage& dst, int dx, int dy, int w, int h, VkImageAspectFlags aspect, VkImageLayout src_final,
          VkImageLayout dst_final),
         (src, sx, sy, dst, dx, dy, w, h, aspect, src_final, dst_final))
RAC1_FWD(void, save_ppm, (const char* path, int w, int h), (path, w, h))
RAC1_FWD(VkSampler, get_sampler,
         (VkFilter min_filter, VkFilter mag_filter, VkSamplerAddressMode wrap_s, VkSamplerAddressMode wrap_t, bool compare,
          VkCompareOp compare_op, float max_anisotropy, VkSamplerMipmapMode mipmap_mode, float max_lod),
         (min_filter, mag_filter, wrap_s, wrap_t, compare, compare_op, max_anisotropy, mipmap_mode, max_lod))
RAC1_FWD(VkDescriptorSet, alloc_descriptor_set, (VkDescriptorSetLayout layout), (layout))
RAC1_FWD(VkShaderModule, create_shader_module, (const uint32_t* code, size_t size_in_bytes), (code, size_in_bytes))
RAC1_FWD(VkPipeline, create_graphics_pipeline, (const GraphicsPipelineDesc& desc), (desc))
RAC1_FWD(VkPipeline, create_compute_pipeline, (VkPipelineLayout layout, VkShaderModule cs), (layout, cs))
RAC1_FWD(const GpuImage&, white_texture, (), ())
RAC1_FWD(const GpuImage&, white_texture_array, (), ())
RAC1_FWD(const GpuImage&, black_uint_texture, (), ())
RAC1_FWD(const GpuImage&, dummy_depth_2d, (), ())
RAC1_FWD(const GpuImage&, dummy_depth_array, (), ())
RAC1_FWD(const GpuImage&, dummy_depth_cube_array, (), ())
RAC1_FWD(void, register_shutdown_callback, (void (*fn)()), (fn))

#undef RAC1_FWD

}  // namespace rac1::vk
