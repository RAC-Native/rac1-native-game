// wiiu_world_ready.h: a level's world made ready for the GPU by another thread while the level before it is still played, as the engine's world
// renderer and its GX2 device take it. Theirs are ports/wiiu/over_engine/rac/scene/world_renderer.cpp and rac/gx2/gpu_gx2_device.cpp: the engine's own
// files with what is declared here added. Made by src/native/world_adapter_wiiu.inc.
#pragma once

#include "wiiu_pack.h"
#include <rac/facade/gpu_device.h>
#include <rac/scene/world_renderer.h>

#include <cstdint>
#include <vector>

namespace rac::gx2 {
gpu::Image* packed_image(const rac1::pack::Image& image);

// How a texture array's texels lie for the GPU to copy them into it: each mip of a layer in a linear surface of its own, a layer after another
struct LinearLayers {
    static constexpr std::uint32_t kMips = 14;
    std::uint32_t mips = 0;
    std::uint32_t at[kMips] = {}, row[kMips] = {};  // by mip: its first byte in the layer; its rows' length in texels
    std::uint32_t layer = 0;                        // a layer's bytes
    std::uint32_t align = 4;
};
LinearLayers linear_layers(std::uint32_t w, std::uint32_t h, std::uint32_t mips);

// (on any thread) memory the GPU reads
void* gpu_memory(gpu::Device& d, std::uint32_t bytes, std::uint32_t align);
void gpu_memory_free(gpu::Device& d, void* p);
// (inside a slot) `layers` layers of `im`, from its layer `first` on, copied from `texels`: R, G, B, A in memory, written back from the caches of the
// core that wrote them. To be kept until the slot is waited for
void upload_linear(gpu::Device& d, gpu::Image* im, const LinearLayers& how, const void* texels, std::uint32_t first, std::uint32_t layers);
// A buffer's first `size` bytes, in the GPU's order and in memory already (Device::wrote() turns a Storage buffer's words over): its caches told
void written(gpu::Device& d, gpu::Buffer* b, std::uint64_t size);

}  // namespace rac::gx2

namespace rac::scene {

// The buffers WorldRenderer::load() makes of a level's WorldMeshes, made before it. A Storage buffer may be longer than what is in it
struct ReadyBuffers {
    gpu::Buffer *vertices = nullptr, *terrain = nullptr, *indices = nullptr;
    gpu::Buffer *still_vertices = nullptr, *still_indices = nullptr;  // (null: load() makes them)
    std::vector<IndexRange> still_ranges;
};
extern ReadyBuffers* g_ready_buffers;  // the next load()'s, which takes them; null: it makes its own

}  // namespace rac::scene
