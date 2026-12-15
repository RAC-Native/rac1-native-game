// The Vulkan commands the rendering modules record, on Direct3D 12 (docs/d3d12-plan.md; runtime/d3d12/d3d12_internal.h): volk's
// function pointers set to these. Also the shaders' table, the root signatures, the pipelines' states (made for the target's
// formats when first drawn with), the descriptor tables made at each draw from the bound sets, and the blits.
#include <runtime/d3d12/d3d12_internal.h>
#include <runtime/vk/vk_shaders.h>
#include <d3d12_shaders.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <tuple>

namespace rac1::d3d12 {

// ---- the shaders: the generated table (tools/gen_d3d12_shaders.py) ----
namespace {

#define RAC1_D3D12_SHADER(n, st, push, bi, flat, ...) \
    ShaderInfo{#n, vk::shaders::n, shaders::n, sizeof(shaders::n), st, push, bi, flat, std::vector<ShaderRes> __VA_ARGS__},
std::vector<ShaderInfo>& table() {
    static std::vector<ShaderInfo> t = {
#include <d3d12_shader_table.inc>
    };
    return t;
}
#undef RAC1_D3D12_SHADER

}  // namespace

const ShaderInfo* shader_of(const void* spirv) {
    for (const ShaderInfo& s : table())
        if (s.spirv == spirv) return &s;
    return nullptr;
}
const ShaderInfo* shader_by_name(const char* name) {
    for (const ShaderInfo& s : table())
        if (std::strcmp(s.name, name) == 0) return &s;
    return nullptr;
}

D3D12_COMPARISON_FUNC compare_func(VkCompareOp op) {
    switch (op) {
    case VK_COMPARE_OP_NEVER: return D3D12_COMPARISON_FUNC_NEVER;
    case VK_COMPARE_OP_LESS: return D3D12_COMPARISON_FUNC_LESS;
    case VK_COMPARE_OP_EQUAL: return D3D12_COMPARISON_FUNC_EQUAL;
    case VK_COMPARE_OP_LESS_OR_EQUAL: return D3D12_COMPARISON_FUNC_LESS_EQUAL;
    case VK_COMPARE_OP_GREATER: return D3D12_COMPARISON_FUNC_GREATER;
    case VK_COMPARE_OP_NOT_EQUAL: return D3D12_COMPARISON_FUNC_NOT_EQUAL;
    case VK_COMPARE_OP_GREATER_OR_EQUAL: return D3D12_COMPARISON_FUNC_GREATER_EQUAL;
    default: return D3D12_COMPARISON_FUNC_ALWAYS;
    }
}

namespace {

// ---- root signatures (one per set of shaders' resources; the same resources share it) ----
std::vector<std::pair<std::string, RootSig*>> g_root_sigs;

ID3D12RootSignature* serialize(const D3D12_ROOT_SIGNATURE_DESC& d, const char* what) {
    ID3DBlob* blob = nullptr;
    ID3DBlob* err = nullptr;
    ID3D12RootSignature* rs = nullptr;
    if (FAILED(D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) {
        std::fprintf(stderr, "[d3d12] root signature of %s: %s\n", what, err != nullptr ? static_cast<const char*>(err->GetBufferPointer()) : "?");
    } else if (FAILED(device()->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rs)))) {
        std::fprintf(stderr, "[d3d12] root signature of %s could not be made\n", what);
    }
    if (blob != nullptr) blob->Release();
    if (err != nullptr) err->Release();
    return rs;
}

}  // namespace

RootSig* root_sig_for(const ShaderInfo* a, const ShaderInfo* b) {
    std::vector<ShaderRes> res;
    for (const ShaderInfo* s : {a, b})
        if (s != nullptr)
            for (const ShaderRes& r : s->res) {
                bool dup = false;
                for (const ShaderRes& e : res)
                    if (e.set == r.set && e.binding == r.binding && e.kind == r.kind) dup = true;
                if (!dup) res.push_back(r);
            }
    std::sort(res.begin(), res.end(), [](const ShaderRes& x, const ShaderRes& y) {
        return std::tie(x.set, x.binding, x.kind) < std::tie(y.set, y.binding, y.kind);
    });
    std::string key;
    for (const ShaderRes& r : res)
        key += std::to_string(r.set) + "," + std::to_string(r.binding) + "," + std::to_string(r.kind) + "," + std::to_string(r.view) + "," +
               std::to_string(r.reg) + "," + std::to_string(r.space) + "," + std::to_string(r.count) + ";";
    for (const auto& [k, rs] : g_root_sigs)
        if (k == key) return rs;

    auto* out = new RootSig{};
    std::vector<D3D12_ROOT_PARAMETER> params;
    D3D12_ROOT_PARAMETER push{};
    push.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    push.Constants = {0, 30, 32};
    params.push_back(push);
    D3D12_ROOT_PARAMETER vinfo{};
    vinfo.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    vinfo.Constants = {1, 30, 2};
    params.push_back(vinfo);
    std::vector<std::vector<D3D12_DESCRIPTOR_RANGE>> ranges(8);
    for (uint32_t set = 0; set < 4; ++set) {
        RootSig::Table& t = out->sets[set];
        std::vector<D3D12_DESCRIPTOR_RANGE>& vr = ranges[set * 2];
        std::vector<D3D12_DESCRIPTOR_RANGE>& sr = ranges[set * 2 + 1];
        for (const ShaderRes& r : res) {
            if (r.set != set) continue;
            D3D12_DESCRIPTOR_RANGE dr{};
            dr.NumDescriptors = r.count;
            dr.BaseShaderRegister = r.reg;
            dr.RegisterSpace = r.space;
            if (r.kind == kSampler) {
                dr.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
                dr.OffsetInDescriptorsFromTableStart = t.nsamps;
                t.samps.push_back({r.binding, r.kind, r.view, r.count, t.nsamps});
                t.nsamps += r.count;
                sr.push_back(dr);
            } else {
                dr.RangeType = r.kind == kCbv ? D3D12_DESCRIPTOR_RANGE_TYPE_CBV : r.kind == kUav ? D3D12_DESCRIPTOR_RANGE_TYPE_UAV : D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
                dr.OffsetInDescriptorsFromTableStart = t.nviews;
                t.views.push_back({r.binding, r.kind, r.view, r.count, t.nviews});
                t.nviews += r.count;
                vr.push_back(dr);
            }
        }
        if (!vr.empty()) {
            D3D12_ROOT_PARAMETER p{};
            p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            p.DescriptorTable = {static_cast<UINT>(vr.size()), vr.data()};
            t.view_param = static_cast<int>(params.size());
            params.push_back(p);
        }
        if (!sr.empty()) {
            D3D12_ROOT_PARAMETER p{};
            p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            p.DescriptorTable = {static_cast<UINT>(sr.size()), sr.data()};
            t.samp_param = static_cast<int>(params.size());
            params.push_back(p);
        }
    }
    D3D12_ROOT_SIGNATURE_DESC d{};
    d.NumParameters = static_cast<UINT>(params.size());
    d.pParameters = params.data();
    d.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    out->rs = serialize(d, a != nullptr ? a->name : "?");
    g_root_sigs.emplace_back(key, out);
    return out;
}

// ---- views into a table ----
void write_null(D3D12_CPU_DESCRIPTOR_HANDLE h, Kind kind, ViewKind vkind) {
    if (kind == kCbv) {
        device()->CreateConstantBufferView(nullptr, h);
        return;
    }
    if (kind == kUav) {
        D3D12_UNORDERED_ACCESS_VIEW_DESC u{};
        u.Format = DXGI_FORMAT_R32_TYPELESS;
        u.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        u.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
        device()->CreateUnorderedAccessView(nullptr, nullptr, &u, h);
        return;
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC s{};
    s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    s.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    switch (vkind) {
    case kTex2DArray: s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY; s.Texture2DArray.MipLevels = 1; s.Texture2DArray.ArraySize = 1; break;
    case kTexCube: s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE; s.TextureCube.MipLevels = 1; break;
    case kTexCubeArray: s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY; s.TextureCubeArray.MipLevels = 1; s.TextureCubeArray.NumCubes = 1; break;
    case kRawBuffer:
        s.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        s.Format = DXGI_FORMAT_R32_TYPELESS;
        s.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
        break;
    case kAccel:
        s.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        s.Format = DXGI_FORMAT_R32_TYPELESS;
        s.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
        break;
    default: s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; s.Texture2D.MipLevels = 1; break;
    }
    device()->CreateShaderResourceView(nullptr, &s, h);
}

namespace {
// a view's format for sampling: a depth format's depth (or its stencil)
DXGI_FORMAT srv_format(const View* v) {
    switch (v->res->vkfmt) {
    case VK_FORMAT_D32_SFLOAT: return DXGI_FORMAT_R32_FLOAT;
    case VK_FORMAT_D16_UNORM: return DXGI_FORMAT_R16_UNORM;
    case VK_FORMAT_D32_SFLOAT_S8_UINT:
        return (v->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0 ? DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS : DXGI_FORMAT_X32_TYPELESS_G8X24_UINT;
    case VK_FORMAT_D24_UNORM_S8_UINT:
        return (v->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0 ? DXGI_FORMAT_R24_UNORM_X8_TYPELESS : DXGI_FORMAT_X24_TYPELESS_G8_UINT;
    default: return dxgi_format(v->fmt != VK_FORMAT_UNDEFINED ? v->fmt : v->res->vkfmt);
    }
}
uint32_t view_plane(const View* v) { return v->res->stencil && (v->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) == 0 ? 1 : 0; }
}  // namespace

void write_srv(D3D12_CPU_DESCRIPTOR_HANDLE h, ViewKind vkind, View* v, uint32_t) {
    D3D12_SHADER_RESOURCE_VIEW_DESC s{};
    s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    s.Format = srv_format(v);
    const uint32_t plane = view_plane(v);
    // (a stencil read through a view: Direct3D 12 gives it in G, Vulkan in R - the AO's mask of the mobys' pixels reads .r)
    if (plane == 1) s.Shader4ComponentMapping = D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(1, 1, 1, 1);
    switch (vkind) {
    case kTex2DArray:
        s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        s.Texture2DArray = {v->base_mip, v->mips, v->base_layer, v->layers, plane, 0.0f};
        break;
    case kTexCube:
        s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
        s.TextureCube = {v->base_mip, v->mips, 0.0f};
        break;
    case kTexCubeArray:
        s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
        s.TextureCubeArray = {v->base_mip, v->mips, v->base_layer, std::max(1u, v->layers / 6), 0.0f};
        break;
    default:
        if (v->res->layers > 1) {  // (a 2D view of one layer of an array image)
            s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            s.Texture2DArray = {v->base_mip, v->mips, v->base_layer, 1, plane, 0.0f};
            log_once("srv-2d-of-array", "a 2D view of an array image's layer sampled as Texture2D (shown as its first layer)");
        } else {
            s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            s.Texture2D = {v->base_mip, v->mips, plane, 0.0f};
        }
        break;
    }
    device()->CreateShaderResourceView(v->res->r, &s, h);
}

// ==== the draw state of the list recording ====
namespace {

struct DrawState {
    Pipe* gpipe = nullptr;
    Pipe* cpipe = nullptr;
    DescSet* gsets[4] = {};
    DescSet* csets[4] = {};
    uint8_t push[128] = {};
    bool push_dirty = true;
    // (what is set on the list: re-set when it changes)
    ID3D12RootSignature* g_rs = nullptr;
    ID3D12RootSignature* c_rs = nullptr;
    ID3D12PipelineState* pso = nullptr;
    Res* vb[16] = {};
    uint64_t vb_off[16] = {};
    Res* ib = nullptr;
    uint64_t ib_off = 0;
    VkIndexType ib_type = VK_INDEX_TYPE_UINT16;
    bool uav_written = false;
    uint32_t rate = 1;  // (the shading rate set on the list: RAC1_RT_RES=2's 2x2)
    float bc[4] = {0, 0, 0, 0};  // (vkCmdSetBlendConstants' constants)
    float bc_set[4] = {-1, -1, -1, -1};  // (the blend factor set on the list)
    // a set's tables as last made on this list (the same set, version and root signature table: made again only when one changes)
    struct Bound {
        const void* table = nullptr;
        const DescSet* set = nullptr;
        uint64_t version = 0;
        D3D12_GPU_DESCRIPTOR_HANDLE views{}, samps{};
        std::vector<std::tuple<Res*, D3D12_RESOURCE_STATES, int>> uses;  // (the states its resources need, put in again each time)
        bool valid = false;
    } bound[2][4];
    // the view tables made on this list by what they hold (another set with the same resources: the same table)
    struct Made {
        D3D12_GPU_DESCRIPTOR_HANDLE views{};
        std::vector<std::tuple<Res*, D3D12_RESOURCE_STATES, int>> uses;
    };
    std::unordered_map<std::string, Made> made;
} st;

ID3D12GraphicsCommandList4* L(VkCommandBuffer cb) { return list_of(cb); }

D3D12_BLEND blend(VkBlendFactor f) {
    switch (f) {
    case VK_BLEND_FACTOR_ZERO: return D3D12_BLEND_ZERO;
    case VK_BLEND_FACTOR_ONE: return D3D12_BLEND_ONE;
    case VK_BLEND_FACTOR_SRC_COLOR: return D3D12_BLEND_SRC_COLOR;
    case VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR: return D3D12_BLEND_INV_SRC_COLOR;
    case VK_BLEND_FACTOR_DST_COLOR: return D3D12_BLEND_DEST_COLOR;
    case VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR: return D3D12_BLEND_INV_DEST_COLOR;
    case VK_BLEND_FACTOR_SRC_ALPHA: return D3D12_BLEND_SRC_ALPHA;
    case VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA: return D3D12_BLEND_INV_SRC_ALPHA;
    case VK_BLEND_FACTOR_DST_ALPHA: return D3D12_BLEND_DEST_ALPHA;
    case VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA: return D3D12_BLEND_INV_DEST_ALPHA;
    case VK_BLEND_FACTOR_CONSTANT_COLOR:
    case VK_BLEND_FACTOR_CONSTANT_ALPHA: return D3D12_BLEND_BLEND_FACTOR;
    case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR:
    case VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA: return D3D12_BLEND_INV_BLEND_FACTOR;
    case VK_BLEND_FACTOR_SRC_ALPHA_SATURATE: return D3D12_BLEND_SRC_ALPHA_SAT;
    case VK_BLEND_FACTOR_SRC1_COLOR: return D3D12_BLEND_SRC1_COLOR;
    case VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR: return D3D12_BLEND_INV_SRC1_COLOR;
    case VK_BLEND_FACTOR_SRC1_ALPHA: return D3D12_BLEND_SRC1_ALPHA;
    case VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA: return D3D12_BLEND_INV_SRC1_ALPHA;
    default: return D3D12_BLEND_ONE;
    }
}
// (an alpha factor: D3D12 takes no colour factors for alpha)
D3D12_BLEND blend_alpha(VkBlendFactor f) {
    switch (f) {
    case VK_BLEND_FACTOR_SRC_COLOR: return D3D12_BLEND_SRC_ALPHA;
    case VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR: return D3D12_BLEND_INV_SRC_ALPHA;
    case VK_BLEND_FACTOR_DST_COLOR: return D3D12_BLEND_DEST_ALPHA;
    case VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR: return D3D12_BLEND_INV_DEST_ALPHA;
    case VK_BLEND_FACTOR_SRC1_COLOR: return D3D12_BLEND_SRC1_ALPHA;
    case VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR: return D3D12_BLEND_INV_SRC1_ALPHA;
    default: return blend(f);
    }
}
D3D12_BLEND_OP blend_op(VkBlendOp o) {
    switch (o) {
    case VK_BLEND_OP_SUBTRACT: return D3D12_BLEND_OP_SUBTRACT;
    case VK_BLEND_OP_REVERSE_SUBTRACT: return D3D12_BLEND_OP_REV_SUBTRACT;
    case VK_BLEND_OP_MIN: return D3D12_BLEND_OP_MIN;
    case VK_BLEND_OP_MAX: return D3D12_BLEND_OP_MAX;
    default: return D3D12_BLEND_OP_ADD;
    }
}
D3D12_STENCIL_OP stencil_op(VkStencilOp o) {
    switch (o) {
    case VK_STENCIL_OP_ZERO: return D3D12_STENCIL_OP_ZERO;
    case VK_STENCIL_OP_REPLACE: return D3D12_STENCIL_OP_REPLACE;
    case VK_STENCIL_OP_INCREMENT_AND_CLAMP: return D3D12_STENCIL_OP_INCR_SAT;
    case VK_STENCIL_OP_DECREMENT_AND_CLAMP: return D3D12_STENCIL_OP_DECR_SAT;
    case VK_STENCIL_OP_INVERT: return D3D12_STENCIL_OP_INVERT;
    case VK_STENCIL_OP_INCREMENT_AND_WRAP: return D3D12_STENCIL_OP_INCR;
    case VK_STENCIL_OP_DECREMENT_AND_WRAP: return D3D12_STENCIL_OP_DECR;
    default: return D3D12_STENCIL_OP_KEEP;
    }
}
D3D12_DEPTH_STENCILOP_DESC stencil_face(const VkStencilOpState& s) {
    return {stencil_op(s.failOp), stencil_op(s.depthFailOp), stencil_op(s.passOp), compare_func(s.compareOp)};
}

// the pipeline state for the current target's formats
ID3D12PipelineState* pso_for(Pipe* p, DXGI_FORMAT rtv, DXGI_FORMAT dsv) {
    const uint64_t key = (static_cast<uint64_t>(rtv) << 32) | static_cast<uint64_t>(dsv);
    for (const auto& [k, s] : p->psos)
        if (k == key) return s;
    const vk::GraphicsPipelineDesc& d = p->desc;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature = p->rs->rs;
    if (p->vs != nullptr) pd.VS = {p->vs->dxil, p->vs->dxil_size};
    if (p->fs != nullptr) pd.PS = {p->fs->dxil, p->fs->dxil_size};
    D3D12_RENDER_TARGET_BLEND_DESC& b = pd.BlendState.RenderTarget[0];
    b.BlendEnable = d.blend_enable ? TRUE : FALSE;
    b.SrcBlend = blend(d.src_color_blend);
    b.DestBlend = blend(d.dst_color_blend);
    b.BlendOp = blend_op(d.color_blend_op);
    b.SrcBlendAlpha = blend_alpha(d.src_alpha_blend);
    b.DestBlendAlpha = blend_alpha(d.dst_alpha_blend);
    b.BlendOpAlpha = blend_op(d.alpha_blend_op);
    b.LogicOp = D3D12_LOGIC_OP_NOOP;
    b.RenderTargetWriteMask = static_cast<UINT8>(d.color_write_mask & 0xF);
    pd.SampleMask = 0xFFFFFFFFu;
    D3D12_RASTERIZER_DESC& r = pd.RasterizerState;
    r.FillMode = d.polygon_mode == VK_POLYGON_MODE_LINE ? D3D12_FILL_MODE_WIREFRAME : D3D12_FILL_MODE_SOLID;
    r.CullMode = d.cull_mode == VK_CULL_MODE_BACK_BIT ? D3D12_CULL_MODE_BACK : d.cull_mode == VK_CULL_MODE_FRONT_BIT ? D3D12_CULL_MODE_FRONT : D3D12_CULL_MODE_NONE;
    r.FrontCounterClockwise = TRUE;
    if (d.depth_bias_enable) {
        r.DepthBias = static_cast<INT>(d.depth_bias_constant);
        r.SlopeScaledDepthBias = d.depth_bias_slope;
    }
    r.DepthClipEnable = d.depth_clamp ? FALSE : TRUE;
    D3D12_DEPTH_STENCIL_DESC& ds = pd.DepthStencilState;
    if (dsv != DXGI_FORMAT_UNKNOWN) {
        ds.DepthEnable = (d.depth_test || d.depth_write) ? TRUE : FALSE;
        ds.DepthWriteMask = d.depth_write ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        ds.DepthFunc = d.depth_test ? compare_func(d.depth_compare) : D3D12_COMPARISON_FUNC_ALWAYS;
        const bool stencil_fmt = dsv == DXGI_FORMAT_D32_FLOAT_S8X24_UINT || dsv == DXGI_FORMAT_D24_UNORM_S8_UINT;
        ds.StencilEnable = d.stencil_test && stencil_fmt ? TRUE : FALSE;
        ds.StencilReadMask = static_cast<UINT8>(d.stencil_front.compareMask);
        ds.StencilWriteMask = static_cast<UINT8>(d.stencil_front.writeMask);
        ds.FrontFace = stencil_face(d.stencil_front);
        ds.BackFace = stencil_face(d.stencil_back);
    }
    std::vector<D3D12_INPUT_ELEMENT_DESC> il;
    for (const VkVertexInputAttributeDescription& a : d.vertex_attribs) {
        D3D12_INPUT_ELEMENT_DESC e{};
        e.SemanticName = "TEXCOORD";
        e.SemanticIndex = a.location;
        e.Format = dxgi_format(a.format);
        e.InputSlot = a.binding;
        e.AlignedByteOffset = a.offset;
        bool inst = false;
        for (const VkVertexInputBindingDescription& vb : d.vertex_bindings)
            if (vb.binding == a.binding && vb.inputRate == VK_VERTEX_INPUT_RATE_INSTANCE) inst = true;
        e.InputSlotClass = inst ? D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA : D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA;
        e.InstanceDataStepRate = inst ? 1 : 0;
        il.push_back(e);
    }
    pd.InputLayout = {il.data(), static_cast<UINT>(il.size())};
    pd.PrimitiveTopologyType = d.topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST || d.topology == VK_PRIMITIVE_TOPOLOGY_LINE_STRIP
                                   ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE
                               : d.topology == VK_PRIMITIVE_TOPOLOGY_POINT_LIST ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT
                                                                                : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = rtv != DXGI_FORMAT_UNKNOWN ? 1 : 0;
    pd.RTVFormats[0] = rtv;
    pd.DSVFormat = dsv;
    // testing: with RAC1_D3D12_TRACE's shader, RAC1_D3D12_DBG=1 no depth test, 2 no blending, 3 neither (where its pixels go)
    if (const char* want = std::getenv("RAC1_D3D12_TRACE"); want != nullptr && p->fs != nullptr && std::strcmp(p->fs->name, want) == 0) {
        const int dbg = std::getenv("RAC1_D3D12_DBG") != nullptr ? std::atoi(std::getenv("RAC1_D3D12_DBG")) : 0;
        if (dbg & 1) ds.DepthEnable = FALSE;
        if (dbg & 2) b.BlendEnable = FALSE;
    }
    pd.SampleDesc.Count = 1;
    ID3D12PipelineState* pso = nullptr;
    if (FAILED(device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso))))
        std::fprintf(stderr, "[d3d12] the pipeline of %s / %s (formats %d / %d) could not be made\n", p->vs != nullptr ? p->vs->name : "-",
                     p->fs != nullptr ? p->fs->name : "-", static_cast<int>(rtv), static_cast<int>(dsv));
    p->psos.emplace_back(key, pso);
    return pso;
}

D3D_PRIMITIVE_TOPOLOGY topology(VkPrimitiveTopology t) {
    switch (t) {
    case VK_PRIMITIVE_TOPOLOGY_LINE_LIST: return D3D_PRIMITIVE_TOPOLOGY_LINELIST;
    case VK_PRIMITIVE_TOPOLOGY_LINE_STRIP: return D3D_PRIMITIVE_TOPOLOGY_LINESTRIP;
    case VK_PRIMITIVE_TOPOLOGY_POINT_LIST: return D3D_PRIMITIVE_TOPOLOGY_POINTLIST;
    case VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP: return D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
    default: return D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    }
}

D3D12_RESOURCE_STATES read_state(bool compute) {
    return compute ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE
                   : (D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

// testing: RAC1_D3D12_STATS=1 - the draws' preparation timed, printed every 600 frames
struct Stats {
    bool on = std::getenv("RAC1_D3D12_STATS") != nullptr;
    uint64_t draws = 0, binds = 0, bind_hits = 0, views = 0;
    double t_target = 0, t_pso = 0, t_bind = 0, t_rest = 0, t_draw = 0, t_update = 0;
    uint64_t updates = 0;
    uint64_t last_frame = 0;
} g_stats;
double now_us() {
    LARGE_INTEGER c, f;
    QueryPerformanceCounter(&c);
    QueryPerformanceFrequency(&f);
    return static_cast<double>(c.QuadPart) * 1.0e6 / static_cast<double>(f.QuadPart);
}
void stats_frame() {
    const uint64_t fr = vk::d3d12::frame_number();
    if (!g_stats.on || fr / 600 == g_stats.last_frame / 600) return;
    const double n = static_cast<double>(fr - g_stats.last_frame);
    std::printf("[d3d12 stats] frames %llu..%llu, a frame: %.0f draws, %.0f set binds (%.0f%% cached), %.0f views made; ms: target %.3f, "
                "pso %.3f, sets %.3f, rest %.3f, draw shims in all %.3f, descriptor updates %.3f (%.0f)\n",
                static_cast<unsigned long long>(g_stats.last_frame), static_cast<unsigned long long>(fr), g_stats.draws / n, g_stats.binds / n,
                g_stats.binds > 0 ? 100.0 * static_cast<double>(g_stats.bind_hits) / static_cast<double>(g_stats.binds) : 0.0, g_stats.views / n,
                g_stats.t_target / n / 1000.0, g_stats.t_pso / n / 1000.0, g_stats.t_bind / n / 1000.0, g_stats.t_rest / n / 1000.0,
                g_stats.t_draw / n / 1000.0, g_stats.t_update / n / 1000.0, g_stats.updates / n);
    const bool on = g_stats.on;
    g_stats = Stats{};
    g_stats.on = on;
    g_stats.last_frame = fr;
}

// a set's table made from what the set holds, for the pipeline's root signature; the states its resources need put in
void bind_set(ID3D12GraphicsCommandList4* l, const RootSig::Table& t, DescSet* s, bool compute, int idx) {
    DrawState::Bound& bd = st.bound[compute ? 1 : 0][idx];
    if (g_stats.on) ++g_stats.binds;
    if (bd.valid && bd.table == &t && bd.set == s && (s == nullptr || bd.version == s->version)) {
        if (g_stats.on) ++g_stats.bind_hits;
        for (const auto& [r, state, sub] : bd.uses) {
            use(l, r, state, sub);
            if (state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS) st.uav_written = true;
        }
        if (t.view_param >= 0) {
            if (compute) l->SetComputeRootDescriptorTable(static_cast<UINT>(t.view_param), bd.views);
            else l->SetGraphicsRootDescriptorTable(static_cast<UINT>(t.view_param), bd.views);
        }
        if (t.samp_param >= 0) {
            if (compute) l->SetComputeRootDescriptorTable(static_cast<UINT>(t.samp_param), bd.samps);
            else l->SetGraphicsRootDescriptorTable(static_cast<UINT>(t.samp_param), bd.samps);
        }
        return;
    }
    bd = DrawState::Bound{};
    auto use_r = [&](Res* r, D3D12_RESOURCE_STATES state, int sub) {
        use(l, r, state, sub);
        bd.uses.emplace_back(r, state, sub);
    };
    // the table's key: what each slot holds (by the objects' addresses: a set's contents live as long as the list records)
    std::string key;
    if (t.view_param >= 0) {
        key.reserve(16 + t.views.size() * 40);
        auto put = [&key](const void* p, size_t n) { key.append(static_cast<const char*>(p), n); };
        const void* tp = &t;
        put(&tp, sizeof tp);
        put(&compute, sizeof compute);
        for (const RootSig::Slot& slot : t.views) {
            const Desc* d = nullptr;
            if (s != nullptr) {
                auto it = s->d.find(slot.binding);
                if (it != s->d.end()) d = &it->second;
            }
            if (d == nullptr) {
                key.push_back('-');
                continue;
            }
            put(&d->buf, sizeof d->buf);
            put(&d->off, sizeof d->off);
            put(&d->range, sizeof d->range);
            put(&d->accel, sizeof d->accel);
            for (uint32_t i = 0; i < slot.count; ++i) {
                const View* v = i < d->views.size() ? d->views[i] : nullptr;
                put(&v, sizeof v);
            }
        }
        auto it = st.made.find(key);
        if (it != st.made.end()) {
            for (const auto& [r, state, sub] : it->second.uses) {
                use_r(r, state, sub);
                if (state == D3D12_RESOURCE_STATE_UNORDERED_ACCESS) st.uav_written = true;
            }
            if (compute) l->SetComputeRootDescriptorTable(static_cast<UINT>(t.view_param), it->second.views);
            else l->SetGraphicsRootDescriptorTable(static_cast<UINT>(t.view_param), it->second.views);
            bd.views = it->second.views;
            key.clear();  // (found: not made again)
        }
    }
    if (t.view_param >= 0 && !key.empty()) {
        D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
        D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
        alloc_descriptors(t.nviews, &cpu, &gpu);
        if (g_stats.on) g_stats.views += t.nviews;
        const uint32_t inc = descriptor_size();
        for (const RootSig::Slot& slot : t.views) {
            const Desc* d = nullptr;
            if (s != nullptr) {
                auto it = s->d.find(slot.binding);
                if (it != s->d.end()) d = &it->second;
            }
            for (uint32_t i = 0; i < slot.count; ++i) {
                D3D12_CPU_DESCRIPTOR_HANDLE h{cpu.ptr + static_cast<SIZE_T>(slot.offset + i) * inc};
                if (slot.kind == kCbv && d != nullptr && d->buf != nullptr) {
                    Res* b = d->buf;
                    const uint64_t range = d->range == VK_WHOLE_SIZE ? b->size - d->off : d->range;
                    D3D12_CONSTANT_BUFFER_VIEW_DESC c{b->va + d->off, static_cast<UINT>(std::min<uint64_t>((range + 255) & ~uint64_t{255}, b->size - d->off))};
                    if ((d->off & 255) != 0) log_once("cbv-align", "a uniform buffer at an offset not a multiple of 256 (%llu)", static_cast<unsigned long long>(d->off));
                    device()->CreateConstantBufferView(&c, h);
                    use_r(b, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, -1);
                } else if ((slot.kind == kSrv || slot.kind == kUav) && slot.view == kRawBuffer && d != nullptr && d->buf != nullptr) {
                    Res* b = d->buf;
                    const uint64_t range = d->range == VK_WHOLE_SIZE ? b->size - d->off : d->range;
                    if ((d->off & 15) != 0) log_once("raw-align", "a storage buffer at an offset not a multiple of 16 (%llu)", static_cast<unsigned long long>(d->off));
                    if (slot.kind == kSrv) {
                        D3D12_SHADER_RESOURCE_VIEW_DESC v{};
                        v.Format = DXGI_FORMAT_R32_TYPELESS;
                        v.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                        v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                        v.Buffer.FirstElement = d->off / 4;
                        v.Buffer.NumElements = static_cast<UINT>(range / 4);
                        v.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
                        device()->CreateShaderResourceView(b->r, &v, h);
                        use_r(b, read_state(compute), -1);
                    } else {
                        D3D12_UNORDERED_ACCESS_VIEW_DESC v{};
                        v.Format = DXGI_FORMAT_R32_TYPELESS;
                        v.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                        v.Buffer.FirstElement = d->off / 4;
                        v.Buffer.NumElements = static_cast<UINT>(range / 4);
                        v.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
                        device()->CreateUnorderedAccessView(b->r, nullptr, &v, h);
                        use_r(b, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, -1);
                        st.uav_written = true;
                    }
                } else if (slot.kind == kSrv && slot.view == kAccel && d != nullptr && d->accel != nullptr) {
                    D3D12_SHADER_RESOURCE_VIEW_DESC v{};
                    v.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
                    v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    v.RaytracingAccelerationStructure.Location = d->accel->va();
                    device()->CreateShaderResourceView(nullptr, &v, h);
                } else if (slot.kind == kSrv && d != nullptr && i < d->views.size() && d->views[i] != nullptr) {
                    View* v = d->views[i];
                    write_srv(h, slot.view, v);
                    const D3D12_RESOURCE_STATES rs = read_state(compute) | (v->res->depth ? D3D12_RESOURCE_STATE_DEPTH_READ : D3D12_RESOURCE_STATE_COMMON);
                    if (v->base_mip == 0 && v->mips >= v->res->mips && v->base_layer == 0 && v->layers >= v->res->layers) {
                        use_r(v->res, rs, -1);  // (the whole image: one check, one barrier)
                    } else {
                        for (uint32_t m = 0; m < v->mips; ++m)
                            for (uint32_t a = 0; a < std::max(1u, v->layers); ++a)
                                for (uint32_t p = 0; p < v->res->planes; ++p)
                                    use_r(v->res, rs, static_cast<int>(v->res->sub(v->base_mip + m, v->base_layer + a, p)));
                    }
                } else {
                    write_null(h, slot.kind, slot.view);
                }
            }
        }
        if (compute) l->SetComputeRootDescriptorTable(static_cast<UINT>(t.view_param), gpu);
        else l->SetGraphicsRootDescriptorTable(static_cast<UINT>(t.view_param), gpu);
        bd.views = gpu;
        st.made.emplace(std::move(key), DrawState::Made{gpu, bd.uses});
    }
    if (t.samp_param >= 0) {
        std::vector<Sampler*> samps(t.nsamps, nullptr);
        for (const RootSig::Slot& slot : t.samps) {
            const Desc* d = nullptr;
            if (s != nullptr) {
                auto it = s->d.find(slot.binding);
                if (it != s->d.end()) d = &it->second;
            }
            for (uint32_t i = 0; i < slot.count; ++i)
                samps[slot.offset + i] = d != nullptr && i < d->samps.size() ? d->samps[i] : nullptr;
        }
        const D3D12_GPU_DESCRIPTOR_HANDLE h = sampler_table(samps);
        if (compute) l->SetComputeRootDescriptorTable(static_cast<UINT>(t.samp_param), h);
        else l->SetGraphicsRootDescriptorTable(static_cast<UINT>(t.samp_param), h);
        bd.samps = h;
    }
    bd.table = &t;
    bd.set = s;
    bd.version = s != nullptr ? s->version : 0;
    bd.valid = true;
}

// orig: (host) before a draw: the target set, the pipeline for its formats, the root signature, the sets' tables, the push constants,
// the vertex and index buffers, every state they need
bool prepare_draw(ID3D12GraphicsCommandList4* l, uint32_t first_vertex_base, uint32_t first_instance) {
    Pipe* p = st.gpipe;
    if (p == nullptr || p->rs == nullptr || p->rs->rs == nullptr) return false;
    const double t0 = g_stats.on ? now_us() : 0.0;
    if (g_stats.on) {
        stats_frame();
        ++g_stats.draws;
    }
    vk::d3d12::ensure_rendering();
    const double t1 = g_stats.on ? now_us() : 0.0;
    const RenderTarget& rt = vk::d3d12::current_target();
    const View* cv = rt.color_view != VK_NULL_HANDLE ? reinterpret_cast<const View*>(rt.color_view) : nullptr;
    const View* dv = rt.depth_view != VK_NULL_HANDLE ? reinterpret_cast<const View*>(rt.depth_view)
                     : rt.stencil_view != VK_NULL_HANDLE ? reinterpret_cast<const View*>(rt.stencil_view)
                                                         : nullptr;
    const DXGI_FORMAT rtv = cv != nullptr ? dxgi_format(cv->res->vkfmt) : DXGI_FORMAT_UNKNOWN;
    const DXGI_FORMAT dsv = dv != nullptr ? dxgi_format(dv->res->vkfmt) : DXGI_FORMAT_UNKNOWN;
    ID3D12PipelineState* pso = pso_for(p, rtv, dsv);
    if (pso == nullptr) return false;
    const double t2 = g_stats.on ? now_us() : 0.0;
    if (st.g_rs != p->rs->rs) {
        l->SetGraphicsRootSignature(p->rs->rs);
        st.g_rs = p->rs->rs;
        st.push_dirty = true;
    }
    if (st.pso != pso) {
        l->SetPipelineState(pso);
        st.pso = pso;
        l->IASetPrimitiveTopology(topology(p->desc.topology));
        if (p->desc.stencil_test) l->OMSetStencilRef(p->desc.stencil_front.reference);
    }
    // the blend factor: Vulkan's CONSTANT_ALPHA factors take the constants' alpha for every channel, Direct3D 12's BLEND_FACTOR
    // takes each channel's own: a pipeline whose colour factors are the constant's alpha gets (a, a, a, a)
    {
        const vk::GraphicsPipelineDesc& d = p->desc;
        auto is_ca = [](VkBlendFactor f) { return f == VK_BLEND_FACTOR_CONSTANT_ALPHA || f == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA; };
        const bool alpha_only = d.blend_enable && (is_ca(d.src_color_blend) || is_ca(d.dst_color_blend));
        float f[4] = {st.bc[0], st.bc[1], st.bc[2], st.bc[3]};
        if (alpha_only) f[0] = f[1] = f[2] = st.bc[3];
        if (std::memcmp(f, st.bc_set, sizeof f) != 0) {
            l->OMSetBlendFactor(f);
            std::memcpy(st.bc_set, f, sizeof f);
        }
    }
    const uint32_t rate = p->desc.shading_rate > 1 && vk::d3d12::has_shading_rate() ? 2u : 1u;
    if (rate != st.rate) {  // (Vulkan's per-pipeline fragment shading rate: Direct3D 12's per-draw one)
        ID3D12GraphicsCommandList5* l5 = nullptr;
        if (SUCCEEDED(l->QueryInterface(IID_PPV_ARGS(&l5)))) {
            l5->RSSetShadingRate(rate == 2 ? D3D12_SHADING_RATE_2X2 : D3D12_SHADING_RATE_1X1, nullptr);
            l5->Release();
        }
        st.rate = rate;
    }
    if (st.push_dirty) {
        l->SetGraphicsRoot32BitConstants(0, 32, st.push, 0);
        st.push_dirty = false;
    }
    const uint32_t vinfo[2] = {first_vertex_base, first_instance};
    l->SetGraphicsRoot32BitConstants(1, 2, vinfo, 0);
    const double t3 = g_stats.on ? now_us() : 0.0;
    for (uint32_t s = 0; s < 4; ++s) bind_set(l, p->rs->sets[s], st.gsets[s], false, static_cast<int>(s));
    const double t4 = g_stats.on ? now_us() : 0.0;
    D3D12_VERTEX_BUFFER_VIEW vbv[16]{};
    uint32_t nvb = 0;
    for (uint32_t i = 0; i < 16; ++i) {
        if (st.vb[i] == nullptr || p->strides[i] == 0) continue;
        vbv[i] = {st.vb[i]->va + st.vb_off[i], static_cast<UINT>(st.vb[i]->size - st.vb_off[i]), p->strides[i]};
        use(l, st.vb[i], D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
        nvb = i + 1;
    }
    if (nvb > 0) l->IASetVertexBuffers(0, nvb, vbv);
    // (the target's states again: a set's read of one of its images earlier in this draw's preparation is a feedback the
    // Vulkan code does not make; put back so the draw writes it)
    vk::d3d12::ensure_rendering();
    flush_barriers(l);
    if (g_stats.on) {
        const double t5 = now_us();
        g_stats.t_target += t1 - t0;
        g_stats.t_pso += t2 - t1;
        g_stats.t_bind += t4 - t3;
        g_stats.t_rest += (t3 - t2) + (t5 - t4);
    }
    return true;
}

bool prepare_dispatch(ID3D12GraphicsCommandList4* l) {
    Pipe* p = st.cpipe;
    if (p == nullptr || p->cpso == nullptr) return false;
    if (st.c_rs != p->rs->rs) {
        l->SetComputeRootSignature(p->rs->rs);
        st.c_rs = p->rs->rs;
        st.push_dirty = true;
    }
    l->SetPipelineState(p->cpso);
    st.pso = p->cpso;
    l->SetComputeRoot32BitConstants(0, 32, st.push, 0);
    if (st.uav_written) uav_barrier(l);  // (the work before may have written what this reads)
    st.uav_written = false;
    for (uint32_t s = 0; s < 4; ++s) bind_set(l, p->rs->sets[s], st.csets[s], true, static_cast<int>(s));
    flush_barriers(l);
    st.uav_written = true;
    return true;
}

// ==== the Vulkan commands ====
VKAPI_ATTR void VKAPI_CALL cmd_bind_pipeline(VkCommandBuffer, VkPipelineBindPoint bp, VkPipeline pp) {
    if (bp == VK_PIPELINE_BIND_POINT_COMPUTE) st.cpipe = reinterpret_cast<Pipe*>(pp);
    else st.gpipe = reinterpret_cast<Pipe*>(pp);
}
VKAPI_ATTR void VKAPI_CALL cmd_bind_descriptor_sets(VkCommandBuffer, VkPipelineBindPoint bp, VkPipelineLayout, uint32_t first, uint32_t count,
                                                     const VkDescriptorSet* sets, uint32_t, const uint32_t*) {
    for (uint32_t i = 0; i < count && first + i < 4; ++i) {
        if (bp == VK_PIPELINE_BIND_POINT_COMPUTE) st.csets[first + i] = reinterpret_cast<DescSet*>(sets[i]);
        else st.gsets[first + i] = reinterpret_cast<DescSet*>(sets[i]);
    }
}
VKAPI_ATTR void VKAPI_CALL cmd_push_constants(VkCommandBuffer, VkPipelineLayout, VkShaderStageFlags, uint32_t offset, uint32_t size, const void* data) {
    if (offset + size > sizeof st.push) return;
    std::memcpy(st.push + offset, data, size);
    st.push_dirty = true;
}
// testing: RAC1_D3D12_TRACE=<shader name> prints the draws whose vertex or fragment shader it is (the first 40)
void trace_draw(const char* what, uint32_t n, uint32_t first) {
    static const char* want = std::getenv("RAC1_D3D12_TRACE");
    static int left = 40;
    static const uint64_t from = std::getenv("RAC1_D3D12_TRACE_FROM") != nullptr ? std::strtoull(std::getenv("RAC1_D3D12_TRACE_FROM"), nullptr, 10) : 0;
    if (want == nullptr || left <= 0 || st.gpipe == nullptr || vk::d3d12::frame_number() < from) return;
    const Pipe* p = st.gpipe;
    if (!((p->vs != nullptr && std::strcmp(p->vs->name, want) == 0) || (p->fs != nullptr && std::strcmp(p->fs->name, want) == 0))) return;
    --left;
    int vp[4];
    vk::d3d12::get_viewport(vp);
    const RenderTarget& rt = vk::d3d12::current_target();
    const vk::GraphicsPipelineDesc& d = p->desc;
    std::printf("[d3d12 trace] frame %llu %s n=%u first=%u vp=%d,%d %dx%d target %ux%u c=%p d=%p; depth test %d write %d cmp %d clamp %d; blend %d "
                "%d/%d mask %x; push %08x %08x %08x %08x; main colour %p\n",
                static_cast<unsigned long long>(vk::d3d12::frame_number()), what, n, first, vp[0], vp[1], vp[2], vp[3], rt.width, rt.height,
                reinterpret_cast<void*>(rt.color_view), reinterpret_cast<void*>(rt.depth_view), d.depth_test, d.depth_write, d.depth_compare,
                d.depth_clamp, d.blend_enable, d.src_color_blend, d.dst_color_blend, d.color_write_mask, reinterpret_cast<const uint32_t*>(st.push)[0],
                reinterpret_cast<const uint32_t*>(st.push)[5], reinterpret_cast<const uint32_t*>(st.push)[16], reinterpret_cast<const uint32_t*>(st.push)[17],
                reinterpret_cast<void*>(vk::d3d12::main_color_image().view));
}

VKAPI_ATTR void VKAPI_CALL cmd_draw(VkCommandBuffer cb, uint32_t vc, uint32_t ic, uint32_t fv, uint32_t fi) {
    struct T { double t0 = g_stats.on ? now_us() : 0.0; ~T() { if (g_stats.on) g_stats.t_draw += now_us() - t0; } } timer_;
    ID3D12GraphicsCommandList4* l = L(cb);
    trace_draw("draw", vc, fv);
    if (!prepare_draw(l, 0, fi)) return;
    l->DrawInstanced(vc, ic, fv, fi);
}
VKAPI_ATTR void VKAPI_CALL cmd_draw_indexed(VkCommandBuffer cb, uint32_t n, uint32_t ic, uint32_t first, int32_t vo, uint32_t fi) {
    struct T { double t0 = g_stats.on ? now_us() : 0.0; ~T() { if (g_stats.on) g_stats.t_draw += now_us() - t0; } } timer_;
    ID3D12GraphicsCommandList4* l = L(cb);
    if (st.ib == nullptr || !prepare_draw(l, static_cast<uint32_t>(vo), fi)) return;
    D3D12_INDEX_BUFFER_VIEW ibv{st.ib->va + st.ib_off, static_cast<UINT>(st.ib->size - st.ib_off),
                                st.ib_type == VK_INDEX_TYPE_UINT32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT};
    use(l, st.ib, D3D12_RESOURCE_STATE_INDEX_BUFFER);
    flush_barriers(l);
    l->IASetIndexBuffer(&ibv);
    l->DrawIndexedInstanced(n, ic, first, vo, fi);
}
// The indirect draws: the commands are in a buffer the CPU wrote (the frame's ring); each one is copied into the ring as Direct3D 12's
// ExecuteIndirect arguments with its base vertex and first instance in front, which the command signature writes into the root
// constants SPIRV-Cross reads (SV_VertexID / SV_InstanceID start at 0 where Vulkan's gl_VertexIndex / gl_InstanceIndex do not).
// One ExecuteIndirect for the whole call, as Vulkan's one vkCmdDrawIndexedIndirect.
struct IndirectArgs {
    uint32_t base_vertex, base_instance;
    D3D12_DRAW_INDEXED_ARGUMENTS draw;
};
static_assert(sizeof(IndirectArgs) == 28);

ID3D12CommandSignature* indexed_signature(RootSig* rs) {
    if (rs->indexed_sig != nullptr) return rs->indexed_sig;
    D3D12_INDIRECT_ARGUMENT_DESC a[2]{};
    a[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
    a[0].Constant.RootParameterIndex = 1;
    a[0].Constant.DestOffsetIn32BitValues = 0;
    a[0].Constant.Num32BitValuesToSet = 2;
    a[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
    D3D12_COMMAND_SIGNATURE_DESC d{};
    d.ByteStride = sizeof(IndirectArgs);
    d.NumArgumentDescs = 2;
    d.pArgumentDescs = a;
    if (FAILED(device()->CreateCommandSignature(&d, rs->rs, IID_PPV_ARGS(&rs->indexed_sig)))) {
        log_once("cmdsig", "the indirect draws' command signature could not be made: drawn one by one");
        rs->indexed_sig = nullptr;
    }
    return rs->indexed_sig;
}

VKAPI_ATTR void VKAPI_CALL cmd_draw_indexed_indirect(VkCommandBuffer cb, VkBuffer b, VkDeviceSize off, uint32_t n, uint32_t stride) {
    struct T { double t0 = g_stats.on ? now_us() : 0.0; ~T() { if (g_stats.on) g_stats.t_draw += now_us() - t0; } } timer_;
    Res* r = reinterpret_cast<Res*>(b);
    if (r == nullptr || r->mapped == nullptr) {
        log_once("indirect-gpu", "an indirect draw from a buffer the CPU cannot read: skipped");
        return;
    }
    ID3D12GraphicsCommandList4* l = L(cb);
    if (st.ib == nullptr || n == 0) return;
    const D3D12_INDEX_BUFFER_VIEW ibv{st.ib->va + st.ib_off, static_cast<UINT>(st.ib->size - st.ib_off),
                                      st.ib_type == VK_INDEX_TYPE_UINT32 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT};
    const vk::RingAlloc args = vk::d3d12::alloc_ring(static_cast<VkDeviceSize>(n) * sizeof(IndirectArgs), 16);
    if (args.ptr == nullptr) return;
    auto* out = static_cast<IndirectArgs*>(args.ptr);
    uint32_t count = 0;
    for (uint32_t i = 0; i < n; ++i) {
        VkDrawIndexedIndirectCommand c{};
        std::memcpy(&c, static_cast<const uint8_t*>(r->mapped) + off + static_cast<uint64_t>(i) * stride, sizeof c);
        if (c.indexCount == 0 || c.instanceCount == 0) continue;
        out[count++] = IndirectArgs{static_cast<uint32_t>(c.vertexOffset), c.firstInstance,
                                    {c.indexCount, c.instanceCount, c.firstIndex, c.vertexOffset, c.firstInstance}};
    }
    if (count == 0) return;
    if (!prepare_draw(l, out[0].base_vertex, out[0].base_instance)) return;
    use(l, st.ib, D3D12_RESOURCE_STATE_INDEX_BUFFER);
    Res* ar = reinterpret_cast<Res*>(args.buffer);
    use(l, ar, D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
    flush_barriers(l);
    l->IASetIndexBuffer(&ibv);
    static const bool no_ei = std::getenv("RAC1_D3D12_NO_EI") != nullptr;  // (testing: the commands drawn one by one)
    if (ID3D12CommandSignature* sig = no_ei ? nullptr : indexed_signature(st.gpipe->rs)) {
        l->ExecuteIndirect(sig, count, ar->r, args.offset, nullptr, 0);
        st.push_dirty = true;  // (the root constants the signature wrote: set again at the next draw)
        return;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t vinfo[2] = {out[i].base_vertex, out[i].base_instance};
        l->SetGraphicsRoot32BitConstants(1, 2, vinfo, 0);
        l->DrawIndexedInstanced(out[i].draw.IndexCountPerInstance, out[i].draw.InstanceCount, out[i].draw.StartIndexLocation,
                                out[i].draw.BaseVertexLocation, out[i].draw.StartInstanceLocation);
    }
}
VKAPI_ATTR void VKAPI_CALL cmd_bind_vertex_buffers(VkCommandBuffer, uint32_t first, uint32_t n, const VkBuffer* b, const VkDeviceSize* off) {
    for (uint32_t i = 0; i < n && first + i < 16; ++i) {
        st.vb[first + i] = reinterpret_cast<Res*>(b[i]);
        st.vb_off[first + i] = off[i];
    }
}
VKAPI_ATTR void VKAPI_CALL cmd_bind_index_buffer(VkCommandBuffer, VkBuffer b, VkDeviceSize off, VkIndexType t) {
    st.ib = reinterpret_cast<Res*>(b);
    st.ib_off = off;
    st.ib_type = t;
}
VKAPI_ATTR void VKAPI_CALL cmd_set_blend_constants(VkCommandBuffer, const float bc[4]) { std::memcpy(st.bc, bc, sizeof st.bc); }
VKAPI_ATTR void VKAPI_CALL cmd_set_scissor(VkCommandBuffer cb, uint32_t, uint32_t n, const VkRect2D* r) {
    if (n == 0) return;
    D3D12_RECT rc{r[0].offset.x, r[0].offset.y, static_cast<LONG>(r[0].offset.x + static_cast<int32_t>(r[0].extent.width)),
                  static_cast<LONG>(r[0].offset.y + static_cast<int32_t>(r[0].extent.height))};
    L(cb)->RSSetScissorRects(1, &rc);
}
VKAPI_ATTR void VKAPI_CALL cmd_set_viewport(VkCommandBuffer cb, uint32_t, uint32_t n, const VkViewport* v) {
    if (n == 0) return;
    D3D12_VIEWPORT vp{v[0].x, v[0].y, v[0].width, v[0].height, v[0].minDepth, v[0].maxDepth};
    L(cb)->RSSetViewports(1, &vp);
}
// (a barrier: the layer puts in the transitions itself; what it adds is that UAV writes before are seen after)
VKAPI_ATTR void VKAPI_CALL cmd_pipeline_barrier(VkCommandBuffer cb, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, uint32_t,
                                                const VkMemoryBarrier*, uint32_t, const VkBufferMemoryBarrier*, uint32_t, const VkImageMemoryBarrier*) {
    uav_barrier(L(cb));
}
VKAPI_ATTR void VKAPI_CALL cmd_pipeline_barrier2(VkCommandBuffer cb, const VkDependencyInfo*) { uav_barrier(L(cb)); }

VKAPI_ATTR void VKAPI_CALL cmd_dispatch(VkCommandBuffer cb, uint32_t x, uint32_t y, uint32_t z) {
    ID3D12GraphicsCommandList4* l = L(cb);
    if (!prepare_dispatch(l)) return;
    l->Dispatch(x, y, z);
    vk::d3d12::end_rendering();  // (the graphics state set again at the next draw)
    st.pso = nullptr;
    st.g_rs = nullptr;
}

VKAPI_ATTR void VKAPI_CALL cmd_copy_buffer(VkCommandBuffer cb, VkBuffer src, VkBuffer dst, uint32_t n, const VkBufferCopy* r) {
    ID3D12GraphicsCommandList4* l = L(cb);
    Res* s = reinterpret_cast<Res*>(src);
    Res* d = reinterpret_cast<Res*>(dst);
    use(l, s, D3D12_RESOURCE_STATE_COPY_SOURCE);
    use(l, d, D3D12_RESOURCE_STATE_COPY_DEST);
    flush_barriers(l);
    for (uint32_t i = 0; i < n; ++i) l->CopyBufferRegion(d->r, r[i].dstOffset, s->r, r[i].srcOffset, r[i].size);
}

VKAPI_ATTR void VKAPI_CALL cmd_fill_buffer(VkCommandBuffer cb, VkBuffer b, VkDeviceSize off, VkDeviceSize size, uint32_t data) {
    ID3D12GraphicsCommandList4* l = L(cb);
    Res* r = reinterpret_cast<Res*>(b);
    if (size == VK_WHOLE_SIZE) size = r->size - off;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
    alloc_descriptors(1, &cpu, &gpu);
    D3D12_UNORDERED_ACCESS_VIEW_DESC v{};
    v.Format = DXGI_FORMAT_R32_TYPELESS;
    v.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    v.Buffer.FirstElement = off / 4;
    v.Buffer.NumElements = static_cast<UINT>(size / 4);
    v.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
    device()->CreateUnorderedAccessView(r->r, nullptr, &v, cpu);
    // (ClearUnorderedAccessViewUint wants a CPU handle of a non-shader-visible heap too)
    static ID3D12DescriptorHeap* cpu_heap = nullptr;
    static uint32_t next = 0;
    if (cpu_heap == nullptr) {
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 256, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        device()->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&cpu_heap));
    }
    D3D12_CPU_DESCRIPTOR_HANDLE c = cpu_heap->GetCPUDescriptorHandleForHeapStart();
    c.ptr += static_cast<SIZE_T>(next++ % 256) * descriptor_size();
    device()->CreateUnorderedAccessView(r->r, nullptr, &v, c);
    use(l, r, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    flush_barriers(l);
    const UINT vals[4] = {data, data, data, data};
    l->ClearUnorderedAccessViewUint(gpu, c, r->r, vals, 0, nullptr);
    st.uav_written = true;
}

// a copy of image rows into a buffer: Direct3D 12 wants rows 256-byte aligned; when they are not, through a staging buffer of its
// own, its rows put in place when the GPU is past it (d3d12_context.cpp's fixups)
void add_fixup(Res* stage, uint64_t stage_off, uint32_t pitch, uint32_t row_bytes, uint32_t rows, Res* dst, uint64_t dst_off);

VKAPI_ATTR void VKAPI_CALL cmd_copy_image_to_buffer(VkCommandBuffer cb, VkImage img, VkImageLayout, VkBuffer buf, uint32_t n, const VkBufferImageCopy* r) {
    ID3D12GraphicsCommandList4* l = L(cb);
    Res* im = reinterpret_cast<Res*>(img);
    Res* b = reinterpret_cast<Res*>(buf);
    for (uint32_t i = 0; i < n; ++i) {
        const VkBufferImageCopy& c = r[i];
        const uint32_t plane = (c.imageSubresource.aspectMask & VK_IMAGE_ASPECT_STENCIL_BIT) != 0 ? 1 : 0;
        const uint32_t sub = im->sub(c.imageSubresource.mipLevel, c.imageSubresource.baseArrayLayer, plane);
        DXGI_FORMAT ff = dxgi_format(im->vkfmt);
        uint32_t bpp = format_bytes(im->vkfmt);
        if (im->depth) {
            ff = plane == 1 ? DXGI_FORMAT_R8_TYPELESS : (im->vkfmt == VK_FORMAT_D16_UNORM ? DXGI_FORMAT_R16_TYPELESS : DXGI_FORMAT_R32_TYPELESS);
            bpp = plane == 1 ? 1 : (im->vkfmt == VK_FORMAT_D16_UNORM ? 2 : 4);
        }
        const uint32_t w = c.imageExtent.width, h = c.imageExtent.height;
        const uint32_t row_bytes = w * bpp;
        const uint32_t pitch = (row_bytes + 255) & ~255u;
        Res* target = b;
        uint64_t target_off = c.bufferOffset;
        Res* stage = nullptr;
        if (pitch != row_bytes || (c.bufferOffset & 511) != 0) {
            stage = create_buffer_res(static_cast<uint64_t>(pitch) * h, true, true, "staging, readbacks");
            target = stage;
            target_off = 0;
        }
        use(l, im, D3D12_RESOURCE_STATE_COPY_SOURCE, static_cast<int>(sub));
        use(l, target, D3D12_RESOURCE_STATE_COPY_DEST);
        flush_barriers(l);
        D3D12_TEXTURE_COPY_LOCATION s{im->r, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
        s.SubresourceIndex = sub;
        D3D12_TEXTURE_COPY_LOCATION d{target->r, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
        d.PlacedFootprint.Offset = target_off;
        d.PlacedFootprint.Footprint = {ff, w, h, 1, pitch};
        D3D12_BOX box{static_cast<UINT>(c.imageOffset.x), static_cast<UINT>(c.imageOffset.y), 0, static_cast<UINT>(c.imageOffset.x) + w,
                      static_cast<UINT>(c.imageOffset.y) + h, 1};
        l->CopyTextureRegion(&d, 0, 0, 0, &s, &box);
        if (stage != nullptr) add_fixup(stage, 0, pitch, row_bytes, h, b, c.bufferOffset);
    }
    vk::d3d12::end_rendering();
}

VKAPI_ATTR void VKAPI_CALL cmd_copy_image(VkCommandBuffer cb, VkImage src, VkImageLayout, VkImage dst, VkImageLayout, uint32_t n, const VkImageCopy* r) {
    ID3D12GraphicsCommandList4* l = L(cb);
    Res* s = reinterpret_cast<Res*>(src);
    Res* d = reinterpret_cast<Res*>(dst);
    for (uint32_t i = 0; i < n; ++i) {
        for (uint32_t k = 0; k < std::max(1u, r[i].srcSubresource.layerCount); ++k) {
            const uint32_t ssub = s->sub(r[i].srcSubresource.mipLevel, r[i].srcSubresource.baseArrayLayer + k, 0);
            const uint32_t dsub = d->sub(r[i].dstSubresource.mipLevel, r[i].dstSubresource.baseArrayLayer + k, 0);
            use(l, s, D3D12_RESOURCE_STATE_COPY_SOURCE, static_cast<int>(ssub));
            use(l, d, D3D12_RESOURCE_STATE_COPY_DEST, static_cast<int>(dsub));
            flush_barriers(l);
            D3D12_TEXTURE_COPY_LOCATION a{d->r, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, b{s->r, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
            a.SubresourceIndex = dsub;
            b.SubresourceIndex = ssub;
            if (s->depth) {
                l->CopyTextureRegion(&a, 0, 0, 0, &b, nullptr);
            } else {
                D3D12_BOX box{static_cast<UINT>(r[i].srcOffset.x), static_cast<UINT>(r[i].srcOffset.y), 0,
                              static_cast<UINT>(r[i].srcOffset.x) + r[i].extent.width, static_cast<UINT>(r[i].srcOffset.y) + r[i].extent.height, 1};
                l->CopyTextureRegion(&a, static_cast<UINT>(r[i].dstOffset.x), static_cast<UINT>(r[i].dstOffset.y), 0, &b, &box);
            }
        }
    }
    vk::d3d12::end_rendering();
}

VKAPI_ATTR void VKAPI_CALL cmd_blit_image(VkCommandBuffer cb, VkImage src, VkImageLayout, VkImage dst, VkImageLayout, uint32_t n, const VkImageBlit* r,
                                          VkFilter filter) {
    ID3D12GraphicsCommandList4* l = L(cb);
    Res* s = reinterpret_cast<Res*>(src);
    Res* d = reinterpret_cast<Res*>(dst);
    for (uint32_t i = 0; i < n; ++i) {
        const VkImageBlit& b = r[i];
        for (uint32_t k = 0; k < std::max(1u, b.srcSubresource.layerCount); ++k) {
            const uint32_t dmip = b.dstSubresource.mipLevel, dlayer = b.dstSubresource.baseArrayLayer + k;
            blit(l, s, b.srcSubresource.mipLevel, b.srcSubresource.baseArrayLayer + k, b.srcOffsets[0].x, b.srcOffsets[0].y, b.srcOffsets[1].x,
                 b.srcOffsets[1].y, scratch_rtv(d, dmip, dlayer), dxgi_format(d->vkfmt), false, std::max(1u, d->w >> dmip), std::max(1u, d->h >> dmip),
                 b.dstOffsets[0].x, b.dstOffsets[0].y, b.dstOffsets[1].x, b.dstOffsets[1].y, filter == VK_FILTER_LINEAR);
            // (the destination's subresource as a render target now: blit() moved it)
            use(l, d, D3D12_RESOURCE_STATE_RENDER_TARGET, static_cast<int>(d->sub(dmip, dlayer, 0)));
        }
    }
    vk::d3d12::end_rendering();
}

VKAPI_ATTR void VKAPI_CALL cmd_clear_color_image(VkCommandBuffer cb, VkImage img, VkImageLayout, const VkClearColorValue* c, uint32_t n,
                                                 const VkImageSubresourceRange* ranges) {
    ID3D12GraphicsCommandList4* l = L(cb);
    Res* r = reinterpret_cast<Res*>(img);
    for (uint32_t i = 0; i < std::max(1u, n); ++i) {
        const uint32_t m0 = ranges != nullptr ? ranges[i].baseMipLevel : 0, l0 = ranges != nullptr ? ranges[i].baseArrayLayer : 0;
        const uint32_t mc = ranges != nullptr && ranges[i].levelCount != VK_REMAINING_MIP_LEVELS ? ranges[i].levelCount : r->mips - m0;
        const uint32_t lc = ranges != nullptr && ranges[i].layerCount != VK_REMAINING_ARRAY_LAYERS ? ranges[i].layerCount : r->layers - l0;
        for (uint32_t m = m0; m < m0 + mc; ++m)
            for (uint32_t a = l0; a < l0 + lc; ++a) {
                use(l, r, D3D12_RESOURCE_STATE_RENDER_TARGET, static_cast<int>(r->sub(m, a, 0)));
                flush_barriers(l);
                l->ClearRenderTargetView(scratch_rtv(r, m, a), c->float32, 0, nullptr);
            }
    }
    vk::d3d12::end_rendering();
}

VKAPI_ATTR void VKAPI_CALL cmd_clear_depth_stencil_image(VkCommandBuffer cb, VkImage img, VkImageLayout, const VkClearDepthStencilValue* v, uint32_t n,
                                                         const VkImageSubresourceRange* ranges) {
    ID3D12GraphicsCommandList4* l = L(cb);
    Res* r = reinterpret_cast<Res*>(img);
    for (uint32_t i = 0; i < std::max(1u, n); ++i) {
        const uint32_t l0 = ranges != nullptr ? ranges[i].baseArrayLayer : 0;
        const uint32_t lc = ranges != nullptr && ranges[i].layerCount != VK_REMAINING_ARRAY_LAYERS ? ranges[i].layerCount : r->layers - l0;
        D3D12_CLEAR_FLAGS f = D3D12_CLEAR_FLAG_DEPTH;
        if (r->stencil && (ranges == nullptr || (ranges[i].aspectMask & VK_IMAGE_ASPECT_STENCIL_BIT) != 0)) f |= D3D12_CLEAR_FLAG_STENCIL;
        if (ranges != nullptr && (ranges[i].aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) == 0) f = D3D12_CLEAR_FLAG_STENCIL;
        for (uint32_t a = l0; a < l0 + lc; ++a) {
            for (uint32_t p = 0; p < r->planes; ++p) use(l, r, D3D12_RESOURCE_STATE_DEPTH_WRITE, static_cast<int>(r->sub(0, a, p)));
            flush_barriers(l);
            l->ClearDepthStencilView(scratch_dsv(r, 0, a), f, v->depth, static_cast<UINT8>(v->stencil), 0, nullptr);
        }
    }
    vk::d3d12::end_rendering();
}

// ---- objects ----
VKAPI_ATTR VkResult VKAPI_CALL create_descriptor_set_layout(VkDevice, const VkDescriptorSetLayoutCreateInfo* ci, const VkAllocationCallbacks*,
                                                            VkDescriptorSetLayout* out) {
    auto* l = new SetLayout{};
    for (uint32_t i = 0; i < ci->bindingCount; ++i) l->bindings[ci->pBindings[i].binding] = {ci->pBindings[i].descriptorType, ci->pBindings[i].descriptorCount};
    *out = reinterpret_cast<VkDescriptorSetLayout>(l);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL destroy_descriptor_set_layout(VkDevice, VkDescriptorSetLayout l, const VkAllocationCallbacks*) {
    delete reinterpret_cast<SetLayout*>(l);
}
VKAPI_ATTR VkResult VKAPI_CALL create_pipeline_layout(VkDevice, const VkPipelineLayoutCreateInfo*, const VkAllocationCallbacks*, VkPipelineLayout* out) {
    *out = reinterpret_cast<VkPipelineLayout>(new PipeLayout{});
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL destroy_pipeline_layout(VkDevice, VkPipelineLayout l, const VkAllocationCallbacks*) { delete reinterpret_cast<PipeLayout*>(l); }
VKAPI_ATTR void VKAPI_CALL destroy_shader_module(VkDevice, VkShaderModule, const VkAllocationCallbacks*) {}
VKAPI_ATTR void VKAPI_CALL destroy_pipeline(VkDevice, VkPipeline p, const VkAllocationCallbacks*) {
    if (p != VK_NULL_HANDLE) destroy_pipe(reinterpret_cast<Pipe*>(p));
}
VKAPI_ATTR void VKAPI_CALL update_descriptor_sets(VkDevice, uint32_t n, const VkWriteDescriptorSet* w, uint32_t, const VkCopyDescriptorSet*) {
    struct T { double t0 = g_stats.on ? now_us() : 0.0; ~T() { if (g_stats.on) { g_stats.t_update += now_us() - t0; ++g_stats.updates; } } } timer_;
    for (uint32_t i = 0; i < n; ++i) {
        auto* s = reinterpret_cast<DescSet*>(w[i].dstSet);
        if (s == nullptr) continue;
        ++s->version;
        Desc& d = s->d[w[i].dstBinding];
        d.type = w[i].descriptorType;
        if (w[i].descriptorType == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR) {
            for (const VkBaseInStructure* x = static_cast<const VkBaseInStructure*>(w[i].pNext); x != nullptr; x = x->pNext)
                if (x->sType == VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR) {
                    const auto* a = reinterpret_cast<const VkWriteDescriptorSetAccelerationStructureKHR*>(x);
                    if (a->accelerationStructureCount > 0) d.accel = reinterpret_cast<Accel*>(a->pAccelerationStructures[0]);
                }
        } else if (w[i].pImageInfo != nullptr) {
            uint32_t total = w[i].dstArrayElement + w[i].descriptorCount;
            if (s->layout != nullptr) {
                auto it = s->layout->bindings.find(w[i].dstBinding);
                if (it != s->layout->bindings.end()) total = std::max(total, it->second.count);
            }
            if (d.views.size() < total) {
                d.views.resize(total, nullptr);
                d.samps.resize(total, nullptr);
            }
            for (uint32_t k = 0; k < w[i].descriptorCount; ++k) {
                d.views[w[i].dstArrayElement + k] = reinterpret_cast<View*>(w[i].pImageInfo[k].imageView);
                d.samps[w[i].dstArrayElement + k] = reinterpret_cast<Sampler*>(w[i].pImageInfo[k].sampler);
            }
        } else if (w[i].pBufferInfo != nullptr) {
            d.buf = reinterpret_cast<Res*>(w[i].pBufferInfo[0].buffer);
            d.off = w[i].pBufferInfo[0].offset;
            d.range = w[i].pBufferInfo[0].range;
        }
    }
}
VKAPI_ATTR VkResult VKAPI_CALL create_image_view(VkDevice, const VkImageViewCreateInfo* ci, const VkAllocationCallbacks*, VkImageView* out) {
    auto* v = new View{};
    v->res = reinterpret_cast<Res*>(ci->image);
    v->type = ci->viewType;
    v->fmt = ci->format;
    v->aspect = ci->subresourceRange.aspectMask;
    v->base_mip = ci->subresourceRange.baseMipLevel;
    v->mips = ci->subresourceRange.levelCount == VK_REMAINING_MIP_LEVELS ? v->res->mips - v->base_mip : ci->subresourceRange.levelCount;
    v->base_layer = ci->subresourceRange.baseArrayLayer;
    v->layers = ci->subresourceRange.layerCount == VK_REMAINING_ARRAY_LAYERS ? v->res->layers - v->base_layer : ci->subresourceRange.layerCount;
    *out = reinterpret_cast<VkImageView>(v);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL destroy_image_view(VkDevice, VkImageView v, const VkAllocationCallbacks*) { retire_view(reinterpret_cast<View*>(v)); }
VKAPI_ATTR VkResult VKAPI_CALL create_sampler(VkDevice, const VkSamplerCreateInfo* ci, const VkAllocationCallbacks*, VkSampler* out) {
    *out = vk::d3d12::get_sampler(ci->minFilter, ci->magFilter, ci->addressModeU, ci->addressModeV, ci->compareEnable == VK_TRUE, ci->compareOp,
                                  ci->anisotropyEnable == VK_TRUE ? ci->maxAnisotropy : 1.0f, ci->mipmapMode, ci->maxLod);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL destroy_sampler(VkDevice, VkSampler, const VkAllocationCallbacks*) {}  // (cached, kept)
VKAPI_ATTR VkResult VKAPI_CALL create_descriptor_pool(VkDevice, const VkDescriptorPoolCreateInfo*, const VkAllocationCallbacks*, VkDescriptorPool* out) {
    *out = reinterpret_cast<VkDescriptorPool>(new DescPool{});
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL destroy_descriptor_pool(VkDevice, VkDescriptorPool p, const VkAllocationCallbacks*) {
    auto* pool = reinterpret_cast<DescPool*>(p);
    retire([pool] { delete pool; });
}
VKAPI_ATTR VkResult VKAPI_CALL reset_descriptor_pool(VkDevice, VkDescriptorPool p, VkDescriptorPoolResetFlags) {
    reinterpret_cast<DescPool*>(p)->sets.clear();
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL allocate_descriptor_sets(VkDevice, const VkDescriptorSetAllocateInfo* ai, VkDescriptorSet* out) {
    auto* pool = reinterpret_cast<DescPool*>(ai->descriptorPool);
    for (uint32_t i = 0; i < ai->descriptorSetCount; ++i) {
        auto s = std::make_unique<DescSet>();
        s->layout = reinterpret_cast<const SetLayout*>(ai->pSetLayouts[i]);
        out[i] = reinterpret_cast<VkDescriptorSet>(s.get());
        pool->sets.push_back(std::move(s));
    }
    return VK_SUCCESS;
}

// ---- queries (timestamps; an acceleration structure's compacted size: M4) ----
VKAPI_ATTR VkResult VKAPI_CALL create_query_pool(VkDevice, const VkQueryPoolCreateInfo* ci, const VkAllocationCallbacks*, VkQueryPool* out) {
    auto* q = new QueryPool{};
    q->type = ci->queryType;
    q->count = ci->queryCount;
    if (q->type == VK_QUERY_TYPE_TIMESTAMP) {
        D3D12_QUERY_HEAP_DESC qd{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, ci->queryCount, 0};
        device()->CreateQueryHeap(&qd, IID_PPV_ARGS(&q->heap));
    }
    q->readback = create_buffer_res(8ull * ci->queryCount, true, true, "queries");
    if (q->readback != nullptr) std::memset(q->readback->mapped, 0, 8ull * ci->queryCount);
    *out = reinterpret_cast<VkQueryPool>(q);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL destroy_query_pool(VkDevice, VkQueryPool p, const VkAllocationCallbacks*) {
    auto* q = reinterpret_cast<QueryPool*>(p);
    if (q == nullptr) return;
    retire_res(q->readback);
    ID3D12QueryHeap* h = q->heap;
    retire([h, q] {
        if (h != nullptr) h->Release();
        delete q;
    });
}
VKAPI_ATTR void VKAPI_CALL cmd_reset_query_pool(VkCommandBuffer, VkQueryPool, uint32_t, uint32_t) {}
VKAPI_ATTR void VKAPI_CALL reset_query_pool(VkDevice, VkQueryPool, uint32_t, uint32_t) {}
VKAPI_ATTR void VKAPI_CALL cmd_write_timestamp(VkCommandBuffer cb, VkPipelineStageFlagBits, VkQueryPool p, uint32_t i) {
    auto* q = reinterpret_cast<QueryPool*>(p);
    if (q == nullptr || q->heap == nullptr) return;
    ID3D12GraphicsCommandList4* l = L(cb);
    l->EndQuery(q->heap, D3D12_QUERY_TYPE_TIMESTAMP, i);
    use(l, q->readback, D3D12_RESOURCE_STATE_COPY_DEST);
    flush_barriers(l);
    l->ResolveQueryData(q->heap, D3D12_QUERY_TYPE_TIMESTAMP, i, 1, q->readback->r, 8ull * i);
}
VKAPI_ATTR VkResult VKAPI_CALL get_query_pool_results(VkDevice, VkQueryPool p, uint32_t first, uint32_t n, size_t, void* data, VkDeviceSize stride,
                                                      VkQueryResultFlags flags) {
    auto* q = reinterpret_cast<QueryPool*>(p);
    if (q == nullptr || q->readback == nullptr) return VK_ERROR_UNKNOWN;
    if ((flags & VK_QUERY_RESULT_WAIT_BIT) != 0) vk::d3d12::wait_idle();
    for (uint32_t i = 0; i < n; ++i) {
        const uint64_t v = static_cast<const uint64_t*>(q->readback->mapped)[first + i];
        auto* dst = static_cast<uint8_t*>(data) + static_cast<size_t>(i) * stride;
        if ((flags & VK_QUERY_RESULT_64_BIT) != 0) std::memcpy(dst, &v, 8);
        else {
            const uint32_t v32 = static_cast<uint32_t>(v);
            std::memcpy(dst, &v32, 4);
        }
    }
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL get_physical_device_properties(VkPhysicalDevice, VkPhysicalDeviceProperties* p) {
    *p = VkPhysicalDeviceProperties{};
    UINT64 freq = 1;
    ID3D12CommandQueue* q = nullptr;
    D3D12_COMMAND_QUEUE_DESC qd{};
    if (SUCCEEDED(device()->CreateCommandQueue(&qd, IID_PPV_ARGS(&q)))) {
        q->GetTimestampFrequency(&freq);
        q->Release();
    }
    p->limits.timestampPeriod = static_cast<float>(1.0e9 / static_cast<double>(freq));
    p->limits.timestampComputeAndGraphics = VK_TRUE;
    p->limits.minStorageBufferOffsetAlignment = 16;
    p->limits.minUniformBufferOffsetAlignment = 256;
    p->limits.maxSamplerAnisotropy = 16.0f;
    p->limits.maxPushConstantsSize = 128;
    std::snprintf(p->deviceName, sizeof p->deviceName, "Direct3D 12");
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL get_instance_proc_addr(VkInstance, const char*) { return nullptr; }

}  // namespace

void reset_draw_state() {
    st = DrawState{};
}

// (a target begun: Vulkan's blend constants set to 0, as vk_context.cpp's begin_rendering_internal does)
void blend_constants_reset() {
    std::memset(st.bc, 0, sizeof st.bc);
    for (float& x : st.bc_set) x = -1.0f;
}

void destroy_pipe(Pipe* p) {
    if (p == nullptr) return;
    std::vector<ID3D12PipelineState*> psos;
    for (auto& [k, s] : p->psos)
        if (s != nullptr) psos.push_back(s);
    if (p->cpso != nullptr) psos.push_back(p->cpso);
    if (st.gpipe == p) st.gpipe = nullptr;
    if (st.cpipe == p) st.cpipe = nullptr;
    retire([psos, p] {
        for (auto* s : psos) s->Release();
        delete p;
    });
}

// ---- the blit ----
namespace {
struct BlitPso {
    DXGI_FORMAT fmt;
    bool depth;
    ID3D12PipelineState* pso;
};
ID3D12RootSignature* g_blit_rs = nullptr;
std::vector<BlitPso> g_blit_psos;

ID3D12PipelineState* blit_pso(DXGI_FORMAT fmt, bool depth) {
    for (const BlitPso& b : g_blit_psos)
        if (b.fmt == fmt && b.depth == depth) return b.pso;
    if (g_blit_rs == nullptr) {
        D3D12_DESCRIPTOR_RANGE r{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
        D3D12_ROOT_PARAMETER p[2]{};
        p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        p[0].Constants = {0, 0, 12};
        p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        p[1].DescriptorTable = {1, &r};
        D3D12_STATIC_SAMPLER_DESC s[2]{};
        for (int i = 0; i < 2; ++i) {
            s[i].Filter = i == 0 ? D3D12_FILTER_MIN_MAG_MIP_POINT : D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            s[i].AddressU = s[i].AddressV = s[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            s[i].MaxLOD = 0.0f;
            s[i].ShaderRegister = static_cast<UINT>(i);
            s[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        }
        D3D12_ROOT_SIGNATURE_DESC d{2, p, 2, s, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        g_blit_rs = serialize(d, "the blit");
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature = g_blit_rs;
    pd.VS = {shaders::kD3d12BlitVs, sizeof shaders::kD3d12BlitVs};
    if (depth) pd.PS = {shaders::kD3d12BlitDepthPs, sizeof shaders::kD3d12BlitDepthPs};
    else pd.PS = {shaders::kD3d12BlitPs, sizeof shaders::kD3d12BlitPs};
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask = 0xFFFFFFFFu;
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pd.RasterizerState.DepthClipEnable = TRUE;
    if (depth) {
        pd.DepthStencilState.DepthEnable = TRUE;
        pd.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_ALWAYS;
        pd.DSVFormat = fmt;
    } else {
        pd.NumRenderTargets = 1;
        pd.RTVFormats[0] = fmt;
    }
    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.SampleDesc.Count = 1;
    ID3D12PipelineState* pso = nullptr;
    if (FAILED(device()->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&pso)))) std::fprintf(stderr, "[d3d12] the blit's pipeline (format %d) failed\n", fmt);
    g_blit_psos.push_back({fmt, depth, pso});
    return pso;
}
}  // namespace

void add_fixup_impl(Res* stage, uint64_t stage_off, uint32_t pitch, uint32_t row_bytes, uint32_t rows, Res* dst, uint64_t dst_off);
namespace {
void add_fixup(Res* stage, uint64_t stage_off, uint32_t pitch, uint32_t row_bytes, uint32_t rows, Res* dst, uint64_t dst_off) {
    add_fixup_impl(stage, stage_off, pitch, row_bytes, rows, dst, dst_off);
}
}  // namespace

void blit(ID3D12GraphicsCommandList4* l, Res* src, uint32_t src_mip, uint32_t src_layer, int sx0, int sy0, int sx1, int sy1,
          D3D12_CPU_DESCRIPTOR_HANDLE dst_view, DXGI_FORMAT dst_fmt, bool dst_depth, uint32_t dst_w, uint32_t dst_h, int dx0, int dy0, int dx1,
          int dy1, bool linear) {
    if (src == nullptr || dx0 == dx1 || dy0 == dy1) return;
    const DXGI_FORMAT dsv_fmt = dst_depth ? DXGI_FORMAT_D32_FLOAT_S8X24_UINT : dst_fmt;
    ID3D12PipelineState* pso = blit_pso(dst_depth ? dsv_fmt : dst_fmt, dst_depth);
    if (pso == nullptr) return;
    // the source: one level and layer, as a Texture2DArray of one
    View v{};
    v.res = src;
    v.type = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    v.fmt = src->vkfmt;
    v.aspect = src->depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    v.base_mip = src_mip;
    v.mips = 1;
    v.base_layer = src_layer;
    v.layers = 1;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
    alloc_descriptors(1, &cpu, &gpu);
    write_srv(cpu, kTex2DArray, &v);
    for (uint32_t p = 0; p < src->planes; ++p)
        use(l, src, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, static_cast<int>(src->sub(src_mip, src_layer, p)));
    flush_barriers(l);
    // the destination's rectangle (left, top, right, bottom in its rows) and the source's coordinates at its edges
    const float sw = static_cast<float>(std::max(1u, src->w >> src_mip)), sh = static_cast<float>(std::max(1u, src->h >> src_mip));
    const bool fx = dx0 > dx1, fy = dy0 > dy1;
    const int x0 = std::min(dx0, dx1), x1 = std::max(dx0, dx1), y0 = std::min(dy0, dy1), y1 = std::max(dy0, dy1);
    const float u_left = static_cast<float>(fx ? sx1 : sx0) / sw, u_right = static_cast<float>(fx ? sx0 : sx1) / sw;
    const float v_top = static_cast<float>(fy ? sy1 : sy0) / sh, v_bottom = static_cast<float>(fy ? sy0 : sy1) / sh;
    const float cb[12] = {u_left, v_top, 0, 0, u_right, v_bottom, 0, 0, 0, 0, 0, 0};
    uint32_t cbu[12];
    std::memcpy(cbu, cb, sizeof cb);
    cbu[8] = linear ? 1u : 0u;
    l->SetGraphicsRootSignature(g_blit_rs);
    l->SetPipelineState(pso);
    l->SetGraphicsRoot32BitConstants(0, 12, cbu, 0);
    l->SetGraphicsRootDescriptorTable(1, gpu);
    if (dst_depth) l->OMSetRenderTargets(0, nullptr, FALSE, &dst_view);
    else l->OMSetRenderTargets(1, &dst_view, FALSE, nullptr);
    D3D12_VIEWPORT vp{static_cast<float>(x0), static_cast<float>(y0), static_cast<float>(x1 - x0), static_cast<float>(y1 - y0), 0.0f, 1.0f};
    D3D12_RECT sc{0, 0, static_cast<LONG>(dst_w), static_cast<LONG>(dst_h)};
    l->RSSetViewports(1, &vp);
    l->RSSetScissorRects(1, &sc);
    l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    l->DrawInstanced(4, 1, 0, 0);
    // (the draw state set again at the next draw)
    st.g_rs = nullptr;
    st.pso = nullptr;
    st.push_dirty = true;
    begin_target_on(l);
}

void install_commands() {
    vkCmdBindPipeline = cmd_bind_pipeline;
    vkCmdBindDescriptorSets = cmd_bind_descriptor_sets;
    vkCmdPushConstants = cmd_push_constants;
    vkCmdDraw = cmd_draw;
    vkCmdDrawIndexed = cmd_draw_indexed;
    vkCmdDrawIndexedIndirect = cmd_draw_indexed_indirect;
    vkCmdBindVertexBuffers = cmd_bind_vertex_buffers;
    vkCmdBindIndexBuffer = cmd_bind_index_buffer;
    vkCmdSetBlendConstants = cmd_set_blend_constants;
    vkCmdSetScissor = cmd_set_scissor;
    vkCmdSetViewport = cmd_set_viewport;
    vkCmdPipelineBarrier = cmd_pipeline_barrier;
    vkCmdPipelineBarrier2 = cmd_pipeline_barrier2;
    vkCmdCopyImageToBuffer = cmd_copy_image_to_buffer;
    vkCmdCopyImage = cmd_copy_image;
    vkCmdBlitImage = cmd_blit_image;
    vkCmdFillBuffer = cmd_fill_buffer;
    vkCmdCopyBuffer = cmd_copy_buffer;
    vkCmdDispatch = cmd_dispatch;
    vkCmdClearColorImage = cmd_clear_color_image;
    vkCmdClearDepthStencilImage = cmd_clear_depth_stencil_image;
    vkCreateDescriptorSetLayout = create_descriptor_set_layout;
    vkDestroyDescriptorSetLayout = destroy_descriptor_set_layout;
    vkCreatePipelineLayout = create_pipeline_layout;
    vkDestroyPipelineLayout = destroy_pipeline_layout;
    vkDestroyShaderModule = destroy_shader_module;
    vkDestroyPipeline = destroy_pipeline;
    vkUpdateDescriptorSets = update_descriptor_sets;
    vkCreateImageView = create_image_view;
    vkDestroyImageView = destroy_image_view;
    vkCreateSampler = create_sampler;
    vkDestroySampler = destroy_sampler;
    vkCreateDescriptorPool = create_descriptor_pool;
    vkDestroyDescriptorPool = destroy_descriptor_pool;
    vkResetDescriptorPool = reset_descriptor_pool;
    vkAllocateDescriptorSets = allocate_descriptor_sets;
    vkCreateQueryPool = create_query_pool;
    vkDestroyQueryPool = destroy_query_pool;
    vkCmdResetQueryPool = cmd_reset_query_pool;
    vkResetQueryPool = reset_query_pool;
    vkCmdWriteTimestamp = cmd_write_timestamp;
    vkGetQueryPoolResults = get_query_pool_results;
    vkGetPhysicalDeviceProperties = get_physical_device_properties;
    vkGetInstanceProcAddr = get_instance_proc_addr;
}

}  // namespace rac1::d3d12
