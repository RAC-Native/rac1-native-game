// The ray tracing's acceleration structures on Direct3D 12 (DXR 1.1; docs/d3d12-plan.md §6): the VK_KHR_acceleration_structure
// calls mrp_rt.cpp makes, done with ID3D12GraphicsCommandList4's. A VkAccelerationStructureKHR is an Accel: a part of a buffer
// (its storage, kept in RAYTRACING_ACCELERATION_STRUCTURE state). The instances are the same 64 bytes in both APIs
// (VkAccelerationStructureInstanceKHR, D3D12_RAYTRACING_INSTANCE_DESC: the 3x4 transform, the 24-bit id and the mask, the
// offset and the flags, the bottom level's address), so mrp_rt.cpp's instance buffers are read as they are.
#include <runtime/d3d12/d3d12_internal.h>

#include <cstdio>
#include <cstring>
#include <vector>

namespace rac1::d3d12 {

bool rt_supported(ID3D12Device5* dev) {
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5{};
    D3D12_FEATURE_DATA_D3D12_OPTIONS o{};
    if (FAILED(dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof o5))) return false;
    dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &o, sizeof o);
    return o5.RaytracingTier >= D3D12_RAYTRACING_TIER_1_1 && o.ResourceBindingTier >= D3D12_RESOURCE_BINDING_TIER_3;
}

namespace {

D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS build_flags(VkBuildAccelerationStructureFlagsKHR f, bool update) {
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS o = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
    if (f & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR) o |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
    if (f & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR) o |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION;
    if (f & VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR) o |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
    if (f & VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR) o |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
    if (f & VK_BUILD_ACCELERATION_STRUCTURE_LOW_MEMORY_BIT_KHR) o |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_MINIMIZE_MEMORY;
    if (update) o |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
    return o;
}

// A Vulkan build's inputs as Direct3D 12's: `counts` the primitives (the ranges' counts, or the maximum ones for the sizes);
// `ranges` (a build's) moves the data by their offsets
D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs_of(const VkAccelerationStructureBuildGeometryInfoKHR& b, const uint32_t* counts,
                                                               const VkAccelerationStructureBuildRangeInfoKHR* ranges,
                                                               std::vector<D3D12_RAYTRACING_GEOMETRY_DESC>& geos) {
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in{};
    in.Flags = build_flags(b.flags, b.mode == VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR);
    in.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    if (b.type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR) {
        in.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
        in.NumDescs = counts[0];
        const VkAccelerationStructureGeometryKHR& g = b.pGeometries != nullptr ? b.pGeometries[0] : *b.ppGeometries[0];
        in.InstanceDescs = g.geometry.instances.data.deviceAddress + (ranges != nullptr ? ranges[0].primitiveOffset : 0);
        return in;
    }
    in.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    geos.resize(b.geometryCount);
    for (uint32_t i = 0; i < b.geometryCount; ++i) {
        const VkAccelerationStructureGeometryKHR& g = b.pGeometries != nullptr ? b.pGeometries[i] : *b.ppGeometries[i];
        const auto& t = g.geometry.triangles;
        D3D12_RAYTRACING_GEOMETRY_DESC& d = geos[i];
        d = D3D12_RAYTRACING_GEOMETRY_DESC{};
        d.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
        d.Flags = (g.flags & VK_GEOMETRY_OPAQUE_BIT_KHR) ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
        if (g.flags & VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR) d.Flags |= D3D12_RAYTRACING_GEOMETRY_FLAG_NO_DUPLICATE_ANYHIT_INVOCATION;
        const uint32_t isz = t.indexType == VK_INDEX_TYPE_UINT16 ? 2 : 4;
        d.Triangles.IndexFormat = t.indexType == VK_INDEX_TYPE_NONE_KHR ? DXGI_FORMAT_UNKNOWN : t.indexType == VK_INDEX_TYPE_UINT16 ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;
        d.Triangles.VertexFormat = dxgi_format(t.vertexFormat);
        const uint32_t n = counts[i];
        d.Triangles.IndexCount = t.indexType == VK_INDEX_TYPE_NONE_KHR ? 0 : n * 3;
        d.Triangles.VertexCount = t.indexType == VK_INDEX_TYPE_NONE_KHR ? n * 3 : t.maxVertex + 1;
        const uint64_t first_vertex = ranges != nullptr ? static_cast<uint64_t>(ranges[i].firstVertex) * t.vertexStride : 0;
        const uint64_t prim_off = ranges != nullptr ? ranges[i].primitiveOffset : 0;
        if (t.indexType == VK_INDEX_TYPE_NONE_KHR) {
            d.Triangles.VertexBuffer.StartAddress = t.vertexData.deviceAddress + prim_off + first_vertex;
        } else {
            d.Triangles.IndexBuffer = t.indexData.deviceAddress + prim_off;
            d.Triangles.VertexBuffer.StartAddress = t.vertexData.deviceAddress + first_vertex;
            (void)isz;
        }
        d.Triangles.VertexBuffer.StrideInBytes = t.vertexStride;
        if (t.transformData.deviceAddress != 0) d.Triangles.Transform3x4 = t.transformData.deviceAddress + (ranges != nullptr ? ranges[i].transformOffset : 0);
    }
    in.NumDescs = b.geometryCount;
    in.pGeometryDescs = geos.data();
    return in;
}

Accel* accel_of(VkAccelerationStructureKHR a) { return reinterpret_cast<Accel*>(a); }

VKAPI_ATTR VkResult VKAPI_CALL create_accel(VkDevice, const VkAccelerationStructureCreateInfoKHR* ci, const VkAllocationCallbacks*,
                                            VkAccelerationStructureKHR* out) {
    auto* a = new Accel{reinterpret_cast<Res*>(ci->buffer), ci->offset, ci->size};
    *out = reinterpret_cast<VkAccelerationStructureKHR>(a);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL destroy_accel(VkDevice, VkAccelerationStructureKHR a, const VkAllocationCallbacks*) {
    Accel* p = accel_of(a);
    if (p != nullptr) retire([p] { delete p; });  // (its storage is the buffer's, freed with it)
}
VKAPI_ATTR VkDeviceAddress VKAPI_CALL accel_address(VkDevice, const VkAccelerationStructureDeviceAddressInfoKHR* ai) {
    const Accel* a = accel_of(ai->accelerationStructure);
    return a != nullptr ? a->va() : 0;
}
VKAPI_ATTR void VKAPI_CALL build_sizes(VkDevice, VkAccelerationStructureBuildTypeKHR, const VkAccelerationStructureBuildGeometryInfoKHR* b,
                                       const uint32_t* max_counts, VkAccelerationStructureBuildSizesInfoKHR* out) {
    std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geos;
    const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in = inputs_of(*b, max_counts, nullptr, geos);
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pi{};
    device()->GetRaytracingAccelerationStructurePrebuildInfo(&in, &pi);
    out->accelerationStructureSize = pi.ResultDataMaxSizeInBytes;
    out->buildScratchSize = pi.ScratchDataSizeInBytes;
    out->updateScratchSize = pi.UpdateScratchDataSizeInBytes;
}

// the states a build's buffers need: its inputs read, its scratch written
void input_state(ID3D12GraphicsCommandList4* l, uint64_t va) {
    if (va == 0) return;
    if (Res* r = buffer_at(va)) use(l, r, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
}

VKAPI_ATTR void VKAPI_CALL cmd_build(VkCommandBuffer cb, uint32_t n, const VkAccelerationStructureBuildGeometryInfoKHR* infos,
                                     const VkAccelerationStructureBuildRangeInfoKHR* const* ranges) {
    ID3D12GraphicsCommandList4* l = list_of(cb);
    for (uint32_t k = 0; k < n; ++k) {
        const VkAccelerationStructureBuildGeometryInfoKHR& b = infos[k];
        std::vector<uint32_t> counts(std::max(1u, b.geometryCount));
        for (uint32_t i = 0; i < b.geometryCount; ++i) counts[i] = ranges[k][i].primitiveCount;
        std::vector<D3D12_RAYTRACING_GEOMETRY_DESC> geos;
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC d{};
        d.Inputs = inputs_of(b, counts.data(), ranges[k], geos);
        const Accel* dst = accel_of(b.dstAccelerationStructure);
        const Accel* src = accel_of(b.srcAccelerationStructure);
        if (dst == nullptr) continue;
        d.DestAccelerationStructureData = dst->va();
        d.SourceAccelerationStructureData = b.mode == VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR && src != nullptr ? src->va() : 0;
        d.ScratchAccelerationStructureData = b.scratchData.deviceAddress;
        if (d.Inputs.Type == D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL) {
            input_state(l, d.Inputs.InstanceDescs);
        } else {
            for (const D3D12_RAYTRACING_GEOMETRY_DESC& g : geos) {
                input_state(l, g.Triangles.VertexBuffer.StartAddress);
                input_state(l, g.Triangles.IndexBuffer);
            }
        }
        if (Res* s = buffer_at(b.scratchData.deviceAddress)) use(l, s, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        flush_barriers(l);
        l->BuildRaytracingAccelerationStructure(&d, 0, nullptr);
    }
    uav_barrier(l);  // (a build's results, or its scratch, used by what follows)
}

VKAPI_ATTR void VKAPI_CALL cmd_copy_accel(VkCommandBuffer cb, const VkCopyAccelerationStructureInfoKHR* ci) {
    ID3D12GraphicsCommandList4* l = list_of(cb);
    const Accel* s = accel_of(ci->src);
    const Accel* d = accel_of(ci->dst);
    if (s == nullptr || d == nullptr) return;
    l->CopyRaytracingAccelerationStructure(d->va(), s->va(), ci->mode == VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR
                                                                 ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT
                                                                 : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_CLONE);
}

// the compacted sizes: written by the GPU into a buffer of the layer's (a UAV), copied into the query pool's readback
VKAPI_ATTR void VKAPI_CALL cmd_write_props(VkCommandBuffer cb, uint32_t n, const VkAccelerationStructureKHR* as, VkQueryType type, VkQueryPool pool,
                                           uint32_t first) {
    ID3D12GraphicsCommandList4* l = list_of(cb);
    auto* q = reinterpret_cast<QueryPool*>(pool);
    if (q == nullptr || q->readback == nullptr || type != VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR || n == 0) return;
    Res* post = create_buffer_res(8ull * n, false, false, "ray tracing: compacted sizes");
    if (post == nullptr) return;
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> src(n);
    for (uint32_t i = 0; i < n; ++i) src[i] = accel_of(as[i]) != nullptr ? accel_of(as[i])->va() : 0;
    use(l, post, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    flush_barriers(l);
    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC pd{post->va, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE};
    l->EmitRaytracingAccelerationStructurePostbuildInfo(&pd, n, src.data());
    uav_barrier(l);
    use(l, post, D3D12_RESOURCE_STATE_COPY_SOURCE);
    use(l, q->readback, D3D12_RESOURCE_STATE_COPY_DEST);
    flush_barriers(l);
    l->CopyBufferRegion(q->readback->r, 8ull * first, post->r, 0, 8ull * n);
    retire_res(post);
}

}  // namespace

void install_rt_commands() {
    vkCreateAccelerationStructureKHR = create_accel;
    vkDestroyAccelerationStructureKHR = destroy_accel;
    vkGetAccelerationStructureDeviceAddressKHR = accel_address;
    vkGetAccelerationStructureBuildSizesKHR = build_sizes;
    vkCmdBuildAccelerationStructuresKHR = cmd_build;
    vkCmdCopyAccelerationStructureKHR = cmd_copy_accel;
    vkCmdWriteAccelerationStructuresPropertiesKHR = cmd_write_props;
}

}  // namespace rac1::d3d12
