// rac/gx2/gpu_gx2_device.cpp: see gpu_gx2_device.h. Built for CafeOS only (src/rac/gx2/CMakeLists.txt).
// (The console's form of the engine's file, v0.1.33's, with the functions of ../../../game/wiiu_world_ready.h: texture arrays and buffers filled by
// another thread; and with read_apart(), until the engine has it. All the rest is the engine's)
#include "../../../game/wiiu_world_ready.h"

#include <rac/gx2/gpu_gx2_device.h>

#include <coreinit/cache.h>
#include <coreinit/memdefaultheap.h>
#include <gfd.h>
#include <gx2/clear.h>
#include <gx2/draw.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/state.h>
#include <gx2/surface.h>
#include <gx2/texture.h>
#include <gx2/utils.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace rac::gx2 {
namespace {

constexpr int kSamplerUnits = 3;  // bindings 8 (the texture array), 9 (the frame), 11 (frame1)
constexpr int kSamplerBinding[kSamplerUnits] = {8, 9, 11};
constexpr int kUnits = 16;  // (a stage's texture units, its samplers')

// How a shader reads a Storage buffer's memory as a texture
enum BufferView { kWords, kFloats, kBytes, kFours, kBufferViews };  // rac_buf_N, rac_buf4f_N, rac_buf8_N, rac_buf4u_N

struct Gx2Buffer final : gpu::Buffer {
    GX2Texture view[kBufferViews]{};  // (Storage)
    std::uint8_t* as_written = nullptr;  // (Storage, Gx2Tuning::cemu) the copy in the CPU's order
    std::uint32_t rows = 0, writes = 0;  // (the same) its rows but the last, which is another after each write
    std::uint8_t* apart = nullptr;  // (Storage) the copy its views read: Gx2Device::read_apart
    bool no_room = false;           // (there was no memory for it)
};
struct Gx2Image final : gpu::Image {
    rac1::pack::Image packed;
    GX2Texture tex{};
};

struct Shader {
    gpu::ShaderId id = 0;
    GX2VertexShader* vs = nullptr;
    GX2PixelShader* ps = nullptr;
    void* program = nullptr;
    int push = -1, draw = -1;  // the blocks Push and RacDraw (their locations)
    std::uint32_t push_size = 0, draw_size = 0;
    int tex[kSamplerUnits] = {-1, -1, -1};  // rac_tex_8 / 9 / 11's units
    struct Read {
        std::uint8_t buffer, view, unit;
    };
    std::vector<Read> reads;  // (a vertex shader's) the buffers it reads as textures
    // its attributes: the elements' stride by buffer (0: none of it), the ones read by instance
    std::uint16_t stride[gpu::kBuffers] = {};
    bool by_instance[gpu::kBuffers] = {};
    std::uint32_t attributes = 0;
    GX2FetchShader fetch{};
    void* fetch_program = nullptr;
};

// RacDraw (gx2_shaders.py): uvec4 rac_draw; uvec4 rac_offs[8]
struct DrawBlock {
    std::uint32_t draw[4];
    std::uint32_t offs[gpu::kBuffers][4];
};
static_assert(sizeof(DrawBlock) == 144);

GX2CompareFunction compare_of(std::uint8_t vk_plus_one) {  // (VkCompareOp and GX2CompareFunction: the same numbers)
    return vk_plus_one == 0 ? GX2_COMPARE_FUNC_ALWAYS : static_cast<GX2CompareFunction>(vk_plus_one - 1);
}
GX2BlendMode blend_of(std::uint8_t f) {  // VkBlendFactor -> GX2BlendMode
    switch (f) {
    case 0: return GX2_BLEND_MODE_ZERO;
    case 1: return GX2_BLEND_MODE_ONE;
    case 2: return GX2_BLEND_MODE_SRC_COLOR;
    case 3: return GX2_BLEND_MODE_INV_SRC_COLOR;
    case 4: return GX2_BLEND_MODE_DST_COLOR;
    case 5: return GX2_BLEND_MODE_INV_DST_COLOR;
    case 6: return GX2_BLEND_MODE_SRC_ALPHA;
    case 7: return GX2_BLEND_MODE_INV_SRC_ALPHA;
    case 8: return GX2_BLEND_MODE_DST_ALPHA;
    case 9: return GX2_BLEND_MODE_INV_DST_ALPHA;
    case 10: return GX2_BLEND_MODE_BLEND_FACTOR;      // (constant colour)
    case 11: return GX2_BLEND_MODE_INV_BLEND_FACTOR;
    case 12: return GX2_BLEND_MODE_BLEND_FACTOR;      // (constant alpha: the same constant in all four)
    case 13: return GX2_BLEND_MODE_INV_BLEND_FACTOR;
    case 14: return GX2_BLEND_MODE_SRC_ALPHA_SAT;
    default: return GX2_BLEND_MODE_ONE;
    }
}
bool constant(std::uint8_t f) { return f >= 10 && f <= 13; }  // (a VkBlendFactor of Bindings::blend_const)
GX2BlendCombineMode combine_of(std::uint8_t op) {  // VkBlendOp -> GX2
    switch (op) {
    case 1: return GX2_BLEND_COMBINE_MODE_SUB;
    case 2: return GX2_BLEND_COMBINE_MODE_REV_SUB;
    case 3: return GX2_BLEND_COMBINE_MODE_MIN;
    case 4: return GX2_BLEND_COMBINE_MODE_MAX;
    default: return GX2_BLEND_COMBINE_MODE_ADD;
    }
}
GX2PrimitiveMode primitive_of(std::uint8_t topology) {
    switch (topology) {
    case 1: return GX2_PRIMITIVE_MODE_TRIANGLE_STRIP;
    case 2: return GX2_PRIMITIVE_MODE_LINES;
    case 3: return GX2_PRIMITIVE_MODE_POINTS;
    default: return GX2_PRIMITIVE_MODE_TRIANGLES;
    }
}
// An attribute's format and the components it leaves out (0, 0, 1), by its variable's type; false: not one of these
bool format_of(GX2ShaderVarType type, bool n16, bool s16, GX2AttribFormat& format, std::uint32_t& mask) {
    constexpr auto kInt = GX2_ATTRIB_FLAG_INTEGER;
    int n = 0;
    switch (type) {
    case GX2_SHADER_VAR_TYPE_FLOAT: format = GX2_ATTRIB_FORMAT_FLOAT_32, n = 1; break;
    case GX2_SHADER_VAR_TYPE_FLOAT2: format = GX2_ATTRIB_FORMAT_FLOAT_32_32, n = 2; break;
    case GX2_SHADER_VAR_TYPE_FLOAT3: format = GX2_ATTRIB_FORMAT_FLOAT_32_32_32, n = 3; break;
    case GX2_SHADER_VAR_TYPE_FLOAT4: format = GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32, n = 4; break;
    case GX2_SHADER_VAR_TYPE_UINT: format = static_cast<GX2AttribFormat>(kInt | GX2_ATTRIB_TYPE_32), n = 1; break;
    case GX2_SHADER_VAR_TYPE_UINT2: format = static_cast<GX2AttribFormat>(kInt | GX2_ATTRIB_TYPE_32_32), n = 2; break;
    case GX2_SHADER_VAR_TYPE_UINT3: format = static_cast<GX2AttribFormat>(kInt | GX2_ATTRIB_TYPE_32_32_32), n = 3; break;
    case GX2_SHADER_VAR_TYPE_UINT4: format = static_cast<GX2AttribFormat>(kInt | GX2_ATTRIB_TYPE_32_32_32_32), n = 4; break;
    default: return false;
    }
    if (n16) {  // (x the low half of the word)
        if (type != GX2_SHADER_VAR_TYPE_FLOAT2) return false;
        format = static_cast<GX2AttribFormat>(GX2_ATTRIB_TYPE_16_16);
    }
    if (s16) {
        if (type != GX2_SHADER_VAR_TYPE_FLOAT2 && type != GX2_SHADER_VAR_TYPE_FLOAT4) return false;
        format = static_cast<GX2AttribFormat>(GX2_ATTRIB_FLAG_SCALED | GX2_ATTRIB_FLAG_SIGNED | (n == 2 ? GX2_ATTRIB_TYPE_16_16 : GX2_ATTRIB_TYPE_16_16_16_16));
    }
    mask = GX2_SEL_MASK(GX2_SQ_SEL_X, n > 1 ? GX2_SQ_SEL_Y : GX2_SQ_SEL_0, n > 2 ? GX2_SQ_SEL_Z : GX2_SQ_SEL_0, n > 3 ? GX2_SQ_SEL_W : GX2_SQ_SEL_1);
    return true;
}

class Gx2Device final : public gpu::Device {
public:
    explicit Gx2Device(const Gx2Host& host) : host_(host), tune_(host.tuning) {}
    ~Gx2Device() override;

    bool init(const gpu::ShaderTable& shaders, int slots, std::string& error) override;
    const gpu::Caps& caps() const override { return caps_; }
    const char* tag() const override { return "gpu-gx2"; }

    gpu::Buffer* make_buffer(gpu::BufferKind kind, std::uint64_t size) override;
    void destroy(gpu::Buffer* b) override;
    void wrote(gpu::Buffer* b, std::uint64_t off, std::uint64_t size) override;
    gpu::Image* make_image(gpu::ImageKind kind, std::uint32_t w, std::uint32_t h, std::uint32_t layers, std::uint32_t mips) override;
    void destroy(gpu::Image* im) override;
    gpu::Image* wrap_image(gpu::ImageKind, std::uint32_t, std::uint32_t, const void*) override { return refuse_null("wrap_image"); }
    const void* picture(gpu::Image*) override { return refuse_null("picture"); }

    void wait_slot(int slot) override;
    void begin_slot(int slot) override;
    std::uint64_t submit_slot(int slot) override;
    void wait_idle() override;
    void begin_external(const void* native_cmd, int slot, bool fresh) override;
    void end_external() override;

    void upload_image(gpu::Image* im, std::uint32_t layer, std::uint32_t mip, const gpu::Buffer* src, std::uint64_t off) override;
    void upload_rect(gpu::Image*, gpu::Rect, const gpu::Buffer*, std::uint64_t) override { refuse("upload_rect"); }
    void clear_image(gpu::Image*, const float*) override { refuse("clear_image"); }
    void clear_depth(gpu::Image*, float) override { refuse("clear_depth"); }
    void copy_regions(gpu::Image*, gpu::Image*, const gpu::CopyRegion*, std::uint32_t) override { refuse("copy_regions"); }
    void blit_image(gpu::Image*, gpu::Rect, gpu::Image*, gpu::Rect, bool) override { refuse("blit_image"); }
    void read_image(gpu::Image*, gpu::Buffer*, std::uint64_t) override { refuse("read_image"); }
    void read_rect(gpu::Image*, gpu::Rect, gpu::Buffer*, std::uint64_t) override { refuse("read_rect"); }
    void sample(gpu::Image* im) override;
    // (wiiu_world_ready.h)
    void upload_linear(gpu::Image* im, const LinearLayers& how, const void* texels, std::uint32_t first, std::uint32_t layers);
    void written(gpu::Buffer* b, std::uint64_t size);
    void* gpu_memory(std::uint32_t bytes, std::uint32_t align) { return mem(bytes, align); }
    void gpu_memory_free(void* p) { mem_free(p); }

    void dispatch(gpu::ShaderId, const gpu::Bindings&, std::uint32_t, std::uint32_t, std::uint32_t) override { refuse("dispatch"); }
    void barrier_compute_to_draw() override {}

    void begin_rendering(gpu::Image*, gpu::Image*, const float*, const float*) override { refuse("begin_rendering (its own images)"); }
    void end_rendering() override {}
    bool join_rendering(std::uint32_t, std::uint32_t, std::uint32_t) override { return external_; }
    void leave_rendering() override {}
    void set_viewport(float x, float y, float w, float h, float zmin, float zmax) override;
    void set_scissor(gpu::Rect r) override;
    bool draw(const gpu::PipeKey& k, const gpu::Bindings& b, std::uint32_t first, std::uint32_t count) override;
    bool draw_indexed(const gpu::PipeKey& k, const gpu::Bindings& b, const gpu::Buffer* ib, std::uint32_t first, std::uint32_t count,
                      std::int32_t vbase) override;
    bool draw_instanced(const gpu::PipeKey& k, const gpu::Bindings& b, const gpu::Buffer* ib, std::uint32_t first, std::uint32_t count,
                        std::int32_t vbase, std::uint32_t first_inst, std::uint32_t ninst) override;

private:
    struct Slot {
        std::uint8_t* ring = nullptr;
        std::uint32_t used = 0;
        OSTime stamp = 0;          // (GX2's timestamp: the first submission after the slot's work; 0 none)
        std::vector<void*> temps;  // freed once the slot is waited for
    };
    // a block of the slot's ring the last draws were given, used again while the same (each takes 256 bytes at least)
    struct Kept {
        void* at = nullptr;
        std::uint32_t size = 0, bytes = 0;
        bool bound = false;
        alignas(8) std::uint8_t data[sizeof(DrawBlock) > gpu::kPushBytes ? sizeof(DrawBlock) : gpu::kPushBytes] = {};
    };
    struct Bound {  // what a texture unit has
        const GX2Texture* tex = nullptr;
        const GX2Sampler* sampler = nullptr;
    };
    struct Attributes {  // what an attribute buffer has
        const std::uint8_t* at = nullptr;
        std::uint32_t stride = 0;
    };
    void* mem(std::uint32_t size, std::uint32_t align);
    void mem_free(void* p);
    void refuse(const char* what);
    std::nullptr_t refuse_null(const char* what) {
        refuse(what);
        return nullptr;
    }
    bool load_shader(const gpu::ShaderBlob& b, std::string& error);
    bool attributes_of(Shader& sh, const char* what, std::string& error);
    const Shader* shader(gpu::ShaderId id) const;
    void* block(const void* data, std::uint32_t bytes, std::uint32_t size);
    bool keep(Kept& k, const void* data, std::uint32_t bytes, std::uint32_t size);
    void told(const std::uint8_t* at, std::uint64_t size);
    void copy_apart(Gx2Buffer& b, std::uint64_t off, std::uint64_t size);
    void read_apart(const gpu::Buffer* buf);
    void invalidate_written();
    void forget();
    bool bind(const gpu::PipeKey& k, const gpu::Bindings& b, std::int32_t vbase, std::uint32_t first_inst);
    void state(const gpu::PipeKey& k);
    void vertex_texture(const GX2Texture* t, const GX2Sampler* s, std::uint32_t unit);
    void pixel_texture(const GX2Texture* t, const GX2Sampler* s, std::uint32_t unit);
    const GX2Texture* texture_of(const gpu::Image* im, int unit) const;
    bool enough() { return tune_.max_draws != 0 && draws_ >= tune_.max_draws; }
    void drew();

    Gx2Host host_;
    Gx2Tuning tune_;
    gpu::Caps caps_;
    std::vector<std::unique_ptr<Shader>> shaders_;
    std::vector<Slot> slots_;
    int now_ = -1;
    bool external_ = false, uploaded_ = false;
    std::vector<Gx2Image*> copied_;  // (a slot's uploads) the images to be sampled after its copies
    const Gx2Target* target_ = nullptr;
    std::uint32_t target_w_ = 0, target_h_ = 0;
    std::uint32_t draws_ = 0;
    Gx2Image white_, black_;
    GX2Sampler samplers_[2][2][2][2];  // [linear][mip_linear][clamp_u][clamp_v]
    GX2Sampler point_;                 // (the buffers' texels)
    std::set<std::string> said_;
    // the memory the CPU wrote since the GPU's caches were last told
    std::uintptr_t wrote_lo_ = ~std::uintptr_t{0}, wrote_hi_ = 0;
    // what the draws of this recording bound (bound again when it changes)
    const Shader *vs_ = nullptr, *ps_ = nullptr;
    bool state_set_ = false;
    gpu::PipeKey last_state_{};
    Kept push_, block_;
    Bound vertex_bound_[kUnits], pixel_bound_[kUnits];
    Attributes attributes_[gpu::kBuffers];
};

// ---- memory ----
void* Gx2Device::mem(std::uint32_t size, std::uint32_t align) {
    size = std::max<std::uint32_t>(size, 4);
    if (host_.alloc != nullptr) return host_.alloc(size, align, host_.user);
    return MEMAllocFromDefaultHeapEx(size, static_cast<int>(align));
}
void Gx2Device::mem_free(void* p) {
    if (p == nullptr) return;
    if (host_.free != nullptr) host_.free(p, host_.user);
    else MEMFreeToDefaultHeap(p);
}
void Gx2Device::refuse(const char* what) {
    if (said_.insert(what).second) std::fprintf(stderr, "[gpu-gx2] %s: not on this device yet\n", what);
}

Gx2Device::~Gx2Device() {
    if (!slots_.empty()) wait_idle();
    for (Slot& s : slots_) {
        for (void* p : s.temps) mem_free(p);
        mem_free(s.ring);
    }
    for (const auto& sh : shaders_) {
        mem_free(sh->program);
        mem_free(sh->fetch_program);
        ::operator delete(sh->vs);
        ::operator delete(sh->ps);
    }
    mem_free(white_.tex.surface.image);
    mem_free(black_.tex.surface.image);
}

// ---- shaders ----
// (a vertex shader) its attributes by their names, and the fetch shader that reads them. The memory is in the GPU's order already
// (wrote()): nothing swapped, but in the copy (Gx2Tuning::cemu) its words, and two halves of one: the low half is the second there
bool Gx2Device::attributes_of(Shader& sh, const char* what, std::string& error) {
    GX2AttribStream streams[16]{};
    std::uint32_t n = 0;
    for (std::uint32_t i = 0; i < sh.vs->attribVarCount; ++i) {
        const GX2AttribVar& v = sh.vs->attribVars[i];
        char kind = 0, tail[8] = "";
        int buffer = -1, stride = 0, offset = 0;
        if (std::sscanf(v.name, "rac_%c%d_%d_%d_%7s", &kind, &buffer, &stride, &offset, tail) < 4) continue;  // (gl_VertexID and the like)
        const bool by_instance = kind == 'i';
        if ((kind != 'v' && !by_instance) || buffer < 0 || buffer >= gpu::kBuffers || stride <= 0 || offset < 0 || n >= std::size(streams))
            return error = std::string(what) + ": an attribute of no buffer: " + v.name, false;
        if (sh.stride[buffer] != 0 && (sh.stride[buffer] != stride || sh.by_instance[buffer] != by_instance))
            return error = std::string(what) + ": a buffer's attributes of two strides, or by vertex and by instance: " + v.name, false;
        GX2AttribStream& s = streams[n];
        const bool n16 = std::strcmp(tail, "n16") == 0, s16 = std::strcmp(tail, "s16") == 0;
        if (!format_of(v.type, n16, s16, s.format, s.mask)) return error = std::string(what) + ": an attribute of no format of ours: " + v.name, false;
        s.location = v.location;
        s.buffer = static_cast<std::uint32_t>(buffer);
        s.offset = static_cast<std::uint32_t>(offset);
        s.type = by_instance ? GX2_ATTRIB_INDEX_PER_INSTANCE : GX2_ATTRIB_INDEX_PER_VERTEX;
        s.aluDivisor = by_instance ? 1 : 0;
        s.endianSwap = !tune_.cemu ? GX2_ENDIAN_SWAP_NONE : n16 || s16 ? GX2_ENDIAN_SWAP_8_IN_16 : GX2_ENDIAN_SWAP_8_IN_32;
        if (tune_.cemu && s16 && v.type == GX2_SHADER_VAR_TYPE_FLOAT4) s.mask = GX2_SEL_MASK(GX2_SQ_SEL_Y, GX2_SQ_SEL_X, GX2_SQ_SEL_W, GX2_SQ_SEL_Z);
        else if (tune_.cemu && (n16 || s16)) s.mask = GX2_SEL_MASK(GX2_SQ_SEL_Y, GX2_SQ_SEL_X, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
        sh.stride[buffer] = static_cast<std::uint16_t>(stride);
        sh.by_instance[buffer] = by_instance;
        ++n;
    }
    sh.attributes = n;
    const std::uint32_t size = GX2CalcFetchShaderSizeEx(n, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    sh.fetch_program = mem(size, GX2_SHADER_PROGRAM_ALIGNMENT);
    if (sh.fetch_program == nullptr) return error = std::string(what) + ": no memory for its fetch shader", false;
    GX2InitFetchShaderEx(&sh.fetch, static_cast<std::uint8_t*>(sh.fetch_program), n, streams, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, sh.fetch_program, size);
    return true;
}

// A blob's first vertex or pixel shader (its stage's), its program copied into GPU memory, its blocks', samplers' and attributes' places found
bool Gx2Device::load_shader(const gpu::ShaderBlob& b, std::string& error) {
    if (b.stage == gpu::ShaderStage::Compute) {
        refuse("compute shaders");
        return true;  // (not loaded: a dispatch is refused)
    }
    const bool vertex = b.stage == gpu::ShaderStage::Vertex;
    const void* file = b.code;
    char what[64];
    std::snprintf(what, sizeof what, "%s shader %u", vertex ? "vertex" : "pixel", static_cast<unsigned>(b.id));
    if ((vertex ? GFDGetVertexShaderCount(file) : GFDGetPixelShaderCount(file)) < 1) return error = std::string(what) + ": none in its .gsh", false;
    shaders_.push_back(std::make_unique<Shader>());  // (freed by the destructor, whatever follows)
    Shader& sh = *shaders_.back();
    sh.id = b.id;
    const std::uint32_t header = vertex ? GFDGetVertexShaderHeaderSize(0, file) : GFDGetPixelShaderHeaderSize(0, file);
    const std::uint32_t code = vertex ? GFDGetVertexShaderProgramSize(0, file) : GFDGetPixelShaderProgramSize(0, file);
    void* h = ::operator new(header);
    std::memset(h, 0, header);
    if (vertex) sh.vs = static_cast<GX2VertexShader*>(h);
    else sh.ps = static_cast<GX2PixelShader*>(h);
    sh.program = mem(code, GX2_SHADER_PROGRAM_ALIGNMENT);
    if (sh.program == nullptr || !(vertex ? GFDGetVertexShader(sh.vs, sh.program, 0, file) : GFDGetPixelShader(sh.ps, sh.program, 0, file)))
        return error = std::string(what) + ": not read", false;
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, sh.program, code);
    if ((vertex ? sh.vs->mode : sh.ps->mode) != GX2_SHADER_MODE_UNIFORM_BLOCK) return error = std::string(what) + ": not of the uniform blocks' mode", false;

    const GX2UniformBlock* blocks = vertex ? sh.vs->uniformBlocks : sh.ps->uniformBlocks;
    const std::uint32_t n_blocks = vertex ? sh.vs->uniformBlockCount : sh.ps->uniformBlockCount;
    for (std::uint32_t i = 0; i < n_blocks; ++i) {
        if (std::strcmp(blocks[i].name, "Push") == 0) sh.push = static_cast<int>(blocks[i].offset), sh.push_size = blocks[i].size;
        else if (std::strcmp(blocks[i].name, "RacDraw") == 0) sh.draw = static_cast<int>(blocks[i].offset), sh.draw_size = blocks[i].size;
        else return error = std::string(what) + ": a block of no name of ours: " + blocks[i].name, false;
    }
    const GX2SamplerVar* samplers = vertex ? sh.vs->samplerVars : sh.ps->samplerVars;
    const std::uint32_t n_samplers = vertex ? sh.vs->samplerVarCount : sh.ps->samplerVarCount;
    for (std::uint32_t i = 0; i < n_samplers; ++i) {
        const GX2SamplerVar& v = samplers[i];
        constexpr const char* kNames[kBufferViews] = {"rac_buf_%d", "rac_buf4f_%d", "rac_buf8_%d", "rac_buf4u_%d"};
        int n = -1;
        bool ours = false;
        if (v.location >= kUnits) return error = std::string(what) + ": a texture past the units: " + v.name, false;
        for (int view = 0; view < kBufferViews; ++view)
            if (std::sscanf(v.name, kNames[view], &n) == 1 && n >= 0 && n < gpu::kBuffers) {
                if (!vertex) return error = std::string(what) + ": reads a storage buffer (not yet)", false;
                sh.reads.push_back({static_cast<std::uint8_t>(n), static_cast<std::uint8_t>(view), static_cast<std::uint8_t>(v.location)});
                ours = true;
            }
        for (int u = 0; u < kSamplerUnits; ++u)
            if (std::sscanf(v.name, "rac_tex_%d", &n) == 1 && n == kSamplerBinding[u]) sh.tex[u] = static_cast<int>(v.location), ours = true;
        if (!ours) return error = std::string(what) + ": a texture of no name of ours: " + v.name, false;
    }
    if (vertex) return attributes_of(sh, what, error);
    // (CafeGLSL gives every pixel shader LATE_Z, 1 in bits 4 .. 5: every hidden pixel shaded. 0, EARLY_Z_THEN_LATE_Z, holds with discard
    // too: the test before, the write after)
    if (tune_.early_z && ((sh.ps->regs.db_shader_control >> 4) & 3u) == 1u) sh.ps->regs.db_shader_control &= ~0x30u;
    return true;
}
const Shader* Gx2Device::shader(gpu::ShaderId id) const {
    for (const auto& s : shaders_)
        if (s->id == id) return s.get();
    return nullptr;
}

bool Gx2Device::init(const gpu::ShaderTable& shaders, int slots, std::string& error) {
    caps_ = {};
    caps_.indexed = true;
    caps_.instanced = true;
    caps_.max_image = 8192;
    for (std::uint32_t i = 0; i < shaders.count; ++i)
        if (!load_shader(shaders.blobs[i], error)) return false;
    // samplers
    for (int l = 0; l < 2; ++l)
        for (int m = 0; m < 2; ++m)
            for (int u = 0; u < 2; ++u)
                for (int v = 0; v < 2; ++v) {
                    GX2Sampler& s = samplers_[l][m][u][v];
                    GX2InitSampler(&s, GX2_TEX_CLAMP_MODE_WRAP, l ? GX2_TEX_XY_FILTER_MODE_LINEAR : GX2_TEX_XY_FILTER_MODE_POINT);
                    GX2InitSamplerClamping(&s, u ? GX2_TEX_CLAMP_MODE_CLAMP : GX2_TEX_CLAMP_MODE_WRAP, v ? GX2_TEX_CLAMP_MODE_CLAMP : GX2_TEX_CLAMP_MODE_WRAP,
                                           GX2_TEX_CLAMP_MODE_CLAMP);
                    GX2InitSamplerZMFilter(&s, GX2_TEX_Z_FILTER_MODE_POINT, m && tune_.trilinear ? GX2_TEX_MIP_FILTER_MODE_LINEAR : GX2_TEX_MIP_FILTER_MODE_POINT);
                    GX2InitSamplerLOD(&s, 0.0f, 13.0f, 0.0f);
                    if (m && tune_.trilinear && tune_.mip_perf != 0)
                        GX2InitSamplerFilterAdjust(&s, FALSE, static_cast<GX2TexMipPerfMode>(std::min<std::uint32_t>(tune_.mip_perf, 7)), GX2_TEX_Z_PERF_MODE_DISABLED);
                }
    GX2InitSampler(&point_, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_POINT);
    // the white texture array (no texture bound) and the black image (no frame)
    const auto one = [&](Gx2Image& im, std::uint32_t rgba, GX2SurfaceDim dim) {
        GX2Surface& s = im.tex.surface;
        s.dim = dim;
        s.width = s.height = s.depth = s.mipLevels = 1;
        s.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
        s.aa = GX2_AA_MODE1X;
        s.use = GX2_SURFACE_USE_TEXTURE;
        s.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
        GX2CalcSurfaceSizeAndAlignment(&s);
        im.tex.viewNumMips = im.tex.viewNumSlices = 1;
        im.tex.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
        GX2InitTextureRegs(&im.tex);
        s.image = mem(s.imageSize, s.alignment);
        if (s.image == nullptr) return false;
        std::memset(s.image, 0, s.imageSize);
        *static_cast<std::uint32_t*>(s.image) = __builtin_bswap32(rgba);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s.image, s.imageSize);
        im.w = im.h = im.layers = im.mips = 1;
        return true;
    };
    if (!one(white_, 0xffffffffu, GX2_SURFACE_DIM_TEXTURE_2D_ARRAY) || !one(black_, 0xff000000u, GX2_SURFACE_DIM_TEXTURE_2D))
        return error = "no memory for its white and black images", false;
    host_.ring_bytes = (std::max(host_.ring_bytes, 4096u) + GX2_UNIFORM_BLOCK_ALIGNMENT - 1) & ~(GX2_UNIFORM_BLOCK_ALIGNMENT - 1);
    slots_.resize(static_cast<std::size_t>(std::max(slots, 1)));
    for (Slot& s : slots_) {
        s.ring = static_cast<std::uint8_t*>(mem(host_.ring_bytes, GX2_UNIFORM_BLOCK_ALIGNMENT));
        if (s.ring == nullptr) return error = "no memory for its slots' rings", false;
    }
    std::printf("[gpu-gx2] %u shaders, %d slots, %u KB of ring each; early depth %s, vertex GPRs %u, first instance by %s, %s mip%s\n", shaders.count,
                static_cast<int>(slots_.size()), host_.ring_bytes / 1024, tune_.early_z ? "on" : "off", tune_.vs_gprs, tune_.base_instance ? "the draw" : "address",
                !tune_.trilinear ? "the nearest" : tune_.mip_perf != 0 ? "a mixed (perf)" : "a mixed", tune_.pixels_off ? ", 8 x 8 pixels" : "");
    if (tune_.max_draws != 0 || tune_.flush_every != 0)
        std::printf("[gpu-gx2] (testing) at most %u draws, the commands sent every %u\n", tune_.max_draws, tune_.flush_every);
    for (const auto& s : shaders_)
        if (s->vs != nullptr) std::printf("[gpu-gx2] vertex shader %u: %u attributes, %zu buffers read, fetch shader of %u bytes\n", static_cast<unsigned>(s->id), s->attributes, s->reads.size(), s->fetch.size);
    return true;
}

// ---- resources ----
gpu::Buffer* Gx2Device::make_buffer(gpu::BufferKind kind, std::uint64_t size) {
    if (size > 0xfffff000ull) return nullptr;
    auto b = std::make_unique<Gx2Buffer>();
    b->kind = kind;
    b->size = size;
    if (kind != gpu::BufferKind::Storage) {
        b->ptr = static_cast<std::uint8_t*>(mem(static_cast<std::uint32_t>(size), kind == gpu::BufferKind::Index ? GX2_INDEX_BUFFER_ALIGNMENT : GX2_UNIFORM_BLOCK_ALIGNMENT));
        return b->ptr != nullptr ? b.release() : nullptr;
    }
    // the same rows of kBufferRow words, seen four ways
    b->rows = static_cast<std::uint32_t>((std::max<std::uint64_t>((size + 3) / 4, 1) + kBufferRow - 1) / kBufferRow);
    const std::uint32_t rows = b->rows + (tune_.cemu ? 1 : 0);
    if (rows > 8192) {
        std::fprintf(stderr, "[gpu-gx2] a storage buffer of %llu bytes: more than a texture holds\n", static_cast<unsigned long long>(size));
        return nullptr;
    }
    constexpr struct {
        GX2SurfaceFormat format;
        std::uint32_t row;
    } kViews[kBufferViews] = {{GX2_SURFACE_FORMAT_UINT_R32, kBufferRow},
                              {GX2_SURFACE_FORMAT_FLOAT_R32_G32_B32_A32, kBufferRow / 4},
                              {GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, kBufferRow},
                              {GX2_SURFACE_FORMAT_UINT_R32_G32_B32_A32, kBufferRow / 4}};
    std::uint32_t bytes = 0, align = GX2_VERTEX_BUFFER_ALIGNMENT;
    for (int v = 0; v < kBufferViews; ++v) {
        GX2Surface& s = b->view[v].surface;
        s.dim = GX2_SURFACE_DIM_TEXTURE_2D;
        s.width = kViews[v].row;
        s.height = rows;
        s.depth = s.mipLevels = 1;
        s.format = kViews[v].format;
        s.aa = GX2_AA_MODE1X;
        s.use = GX2_SURFACE_USE_TEXTURE;
        s.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
        GX2CalcSurfaceSizeAndAlignment(&s);
        if (s.pitch != kViews[v].row) {  // (the shaders' rows: kBufferRow words)
            std::fprintf(stderr, "[gpu-gx2] a storage buffer's rows: pitch %u, not %u\n", s.pitch, kViews[v].row);
            return nullptr;
        }
        b->view[v].viewNumMips = b->view[v].viewNumSlices = 1;
        b->view[v].compMap = v == kWords ? GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1) : GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
        bytes = std::max(bytes, s.imageSize), align = std::max(align, s.alignment);
    }
    b->ptr = static_cast<std::uint8_t*>(mem(bytes, align));
    if (b->ptr == nullptr) return nullptr;
    if (tune_.cemu) {
        b->as_written = static_cast<std::uint8_t*>(mem(bytes, align));
        if (b->as_written == nullptr) return mem_free(b->ptr), nullptr;
    }
    for (GX2Texture& t : b->view) {
        t.surface.image = b->as_written != nullptr && &t == &b->view[kFours] ? b->as_written : b->ptr;
        GX2InitTextureRegs(&t);
    }
    return b.release();
}
void Gx2Device::destroy(gpu::Buffer* b) {
    if (b == nullptr) return;
    mem_free(b->ptr);
    if (auto* const copy = static_cast<Gx2Buffer*>(b)->as_written; copy != nullptr) mem_free(copy);
    if (auto* const copy = static_cast<Gx2Buffer*>(b)->apart; copy != nullptr) mem_free(copy);
    delete static_cast<Gx2Buffer*>(b);
}
void Gx2Device::wrote(gpu::Buffer* b, std::uint64_t off, std::uint64_t size) {
    if (b == nullptr || size == 0 || off >= b->size) return;
    size = std::min(size, b->size - off);
    if (b->kind == gpu::BufferKind::Storage) {
        const std::uint64_t w0 = off / 4, w1 = (off + size + 3) / 4;
        auto* w = reinterpret_cast<std::uint32_t*>(b->ptr);
        if (auto* const g = static_cast<Gx2Buffer*>(b); g->as_written != nullptr) {
            const std::size_t end = std::size_t{g->rows} * kBufferRow;
            auto* const copy = reinterpret_cast<std::uint32_t*>(g->as_written);
            std::memcpy(copy + w0, w + w0, static_cast<std::size_t>(4 * (w1 - w0)));
            ++g->writes;  // (no two words of the row alike: Cemu's hash of a row of one word is 0 whatever the word)
            for (std::uint32_t i = 0; i < kBufferRow; ++i) copy[end + i] = w[end + i] = g->writes * (i * 0x9e3779b1u | 1u);
            DCFlushRange(copy + w0, static_cast<std::uint32_t>(4 * (end + kBufferRow - w0))), DCFlushRange(w + end, 4 * kBufferRow);
        }
        for (std::uint64_t i = w0; i < w1; ++i) w[i] = __builtin_bswap32(w[i]);
    } else if (b->kind != gpu::BufferKind::Vertex && b->kind != gpu::BufferKind::Index) {
        return;  // (Staging: read by the CPU; the others: not yet)
    }
    DCFlushRange(b->ptr + off, static_cast<std::uint32_t>(size));
    told(b->ptr + off, size);
    if (b->kind == gpu::BufferKind::Storage) copy_apart(*static_cast<Gx2Buffer*>(b), off, size);
}
void Gx2Device::told(const std::uint8_t* at, std::uint64_t size) {
    const auto lo = reinterpret_cast<std::uintptr_t>(at);
    wrote_lo_ = std::min(wrote_lo_, lo), wrote_hi_ = std::max(wrote_hi_, lo + static_cast<std::uintptr_t>(size));
}
void Gx2Device::copy_apart(Gx2Buffer& b, std::uint64_t off, std::uint64_t size) {
    if (b.apart == nullptr) return;
    std::memcpy(b.apart + off, b.ptr + off, static_cast<std::size_t>(size));
    DCFlushRange(b.apart + off, static_cast<std::uint32_t>(size));
    told(b.apart + off, size);
}
// A buffer that one vertex shader reads both as attributes and as a texture (the terrain's vertices, and their parents): the texture's reads
// then get, for some pieces of 128 bytes, what is not there (seen on the console, the same pieces each time; fewer, not none, with both caches
// emptied before each draw). So the texture's reads are given a copy, made at the first such draw
void Gx2Device::read_apart(const gpu::Buffer* buf) {
    auto* const b = static_cast<Gx2Buffer*>(const_cast<gpu::Buffer*>(buf));
    if (b->apart != nullptr || b->no_room || tune_.cemu) return;
    const GX2Surface& s = b->view[kWords].surface;
    b->apart = static_cast<std::uint8_t*>(mem(s.imageSize, s.alignment));
    if (b->apart == nullptr) {
        b->no_room = true;
        std::fprintf(stderr, "[gpu-gx2] no memory for a copy of %llu bytes that textures read: they read the attributes' own\n", static_cast<unsigned long long>(b->size));
        return;
    }
    copy_apart(*b, 0, b->size);
    for (GX2Texture& t : b->view) {
        t.surface.image = b->apart;
        GX2InitTextureRegs(&t);
        for (Bound& now : vertex_bound_)
            if (now.tex == &t) now.tex = nullptr;
    }
}
// (before a draw, in the order of the commands) the GPU's caches told of all that was written since the last time: one command, whose
// range costs nothing
void Gx2Device::invalidate_written() {
    if (wrote_hi_ <= wrote_lo_) return;
    const std::uintptr_t lo = wrote_lo_ & ~std::uintptr_t{255}, hi = (wrote_hi_ + 255) & ~std::uintptr_t{255};
    GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_ATTRIBUTE_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), reinterpret_cast<void*>(lo), static_cast<std::uint32_t>(hi - lo));
    wrote_lo_ = ~std::uintptr_t{0}, wrote_hi_ = 0;
}

gpu::Image* Gx2Device::make_image(gpu::ImageKind kind, std::uint32_t w, std::uint32_t h, std::uint32_t layers, std::uint32_t mips) {
    if (kind != gpu::ImageKind::Texture) return refuse_null("make_image of a kind other than Texture");
    if (w == 0 || h == 0 || w > caps_.max_image || h > caps_.max_image || layers == 0 || mips == 0) return nullptr;
    auto* im = new Gx2Image;
    im->kind = kind, im->w = w, im->h = h, im->layers = layers, im->mips = mips;
    GX2Texture& t = im->tex;
    GX2Surface& s = t.surface;
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D_ARRAY;
    s.width = w;
    s.height = h;
    s.depth = layers;
    s.mipLevels = mips;
    s.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    s.aa = GX2_AA_MODE1X;
    s.use = GX2_SURFACE_USE_TEXTURE;
    s.tileMode = GX2_TILE_MODE_DEFAULT;
    t.viewNumMips = mips;
    t.viewNumSlices = layers;
    t.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
    GX2CalcSurfaceSizeAndAlignment(&s);
    GX2InitTextureRegs(&t);
    s.image = mem(s.imageSize, s.alignment);
    if (s.image != nullptr && s.mipmapSize > 0) s.mipmaps = mem(s.mipmapSize, s.alignment);
    if (s.image == nullptr || (s.mipmapSize > 0 && s.mipmaps == nullptr)) {
        mem_free(s.image);
        delete im;
        return nullptr;
    }
    // (what a core last wrote there may still be in its caches: written back later, it would be over the GPU's copies. Written here
    // first, so that no other core keeps a line of it)
    std::memset(s.image, 0, s.imageSize);
    DCFlushRange(s.image, s.imageSize);
    if (s.mipmaps != nullptr) {
        std::memset(s.mipmaps, 0, s.mipmapSize);
        DCFlushRange(s.mipmaps, s.mipmapSize);
    }
    return im;
}
void Gx2Device::destroy(gpu::Image* im) {
    if (im == nullptr) return;
    auto* g = static_cast<Gx2Image*>(im);
    copied_.erase(std::remove(copied_.begin(), copied_.end(), g), copied_.end());
    if (g->packed) {
        delete g;
        return;
    }
    mem_free(g->tex.surface.image);
    mem_free(g->tex.surface.mipmaps);
    delete g;
}

// (inside a slot) a layer's mip from `src`'s texels at `off`: written into a linear surface of the slot's (turned over: the
// staging's words are uint32_t texels, R in the low byte), copied by the GPU into the array's tiles
void Gx2Device::upload_image(gpu::Image* im, std::uint32_t layer, std::uint32_t mip, const gpu::Buffer* src, std::uint64_t off) {
    if (im == nullptr || src == nullptr || now_ < 0 || external_) return refuse("upload_image outside a slot");
    auto* g = static_cast<Gx2Image*>(im);
    if (layer >= g->layers || mip >= g->mips) return;
    GX2Surface lin{};
    lin.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    lin.width = std::max(1u, g->w >> mip);
    lin.height = std::max(1u, g->h >> mip);
    lin.depth = lin.mipLevels = 1;
    lin.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    lin.aa = GX2_AA_MODE1X;
    lin.use = GX2_SURFACE_USE_TEXTURE;
    lin.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    GX2CalcSurfaceSizeAndAlignment(&lin);
    if (off + std::uint64_t{4} * lin.width * lin.height > src->size) return refuse("upload_image past its staging buffer");
    lin.image = mem(lin.imageSize, lin.alignment);
    if (lin.image == nullptr) return refuse("upload_image (no memory for its linear surface)");
    slots_[static_cast<std::size_t>(now_)].temps.push_back(lin.image);
    const auto* from = reinterpret_cast<const std::uint32_t*>(src->ptr + off);
    auto* to = static_cast<std::uint32_t*>(lin.image);
    for (std::uint32_t y = 0; y < lin.height; ++y)
        for (std::uint32_t x = 0; x < lin.width; ++x) to[static_cast<std::size_t>(y) * lin.pitch + x] = __builtin_bswap32(from[static_cast<std::size_t>(y) * lin.width + x]);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, lin.image, lin.imageSize);
    GX2CopySurface(&lin, 0, 0, &g->tex.surface, mip, layer);
    uploaded_ = true;
}
void Gx2Device::sample(gpu::Image* im) {
    if (im == nullptr) return;
    auto* g = static_cast<Gx2Image*>(im);
    if (uploaded_) {  // (once the copies are done: submit_slot)
        copied_.push_back(g);
        return;
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, g->tex.surface.image, g->tex.surface.imageSize);
    if (g->tex.surface.mipmaps != nullptr) GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, g->tex.surface.mipmaps, g->tex.surface.mipmapSize);
}

// ---- what another thread made (wiiu_world_ready.h) ----
// (a mip's linear surface, as upload_image's)
GX2Surface linear_surface(std::uint32_t w, std::uint32_t h) {
    GX2Surface lin{};
    lin.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    lin.width = std::max(1u, w);
    lin.height = std::max(1u, h);
    lin.depth = lin.mipLevels = 1;
    lin.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    lin.aa = GX2_AA_MODE1X;
    lin.use = GX2_SURFACE_USE_TEXTURE;
    lin.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    GX2CalcSurfaceSizeAndAlignment(&lin);
    return lin;
}
void Gx2Device::upload_linear(gpu::Image* im, const LinearLayers& how, const void* texels, std::uint32_t first, std::uint32_t layers) {
    if (im == nullptr || texels == nullptr || now_ < 0 || external_) return refuse("upload_linear outside a slot");
    auto* g = static_cast<Gx2Image*>(im);
    if (first >= g->layers || layers == 0) return;
    layers = std::min(layers, g->layers - first);
    auto* const at = static_cast<std::uint8_t*>(const_cast<void*>(texels));
    GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, at, how.layer * layers);
    for (std::uint32_t mip = 0; mip < std::min(g->mips, how.mips); ++mip) {
        GX2Surface lin = linear_surface(g->w >> mip, g->h >> mip);
        for (std::uint32_t l = 0; l < layers; ++l) {
            lin.image = at + std::size_t{how.layer} * l + how.at[mip];
            GX2CopySurface(&lin, 0, 0, &g->tex.surface, mip, first + l);
        }
    }
    uploaded_ = true;
}
void Gx2Device::written(gpu::Buffer* b, std::uint64_t size) {
    if (b == nullptr || size == 0) return;
    size = std::min(size, b->size);
    if (b->kind == gpu::BufferKind::Storage && static_cast<Gx2Buffer*>(b)->as_written != nullptr) {  // (Cemu's copy is of the CPU's words)
        auto* const w = reinterpret_cast<std::uint32_t*>(b->ptr);
        for (std::uint64_t i = 0; i < (size + 3) / 4; ++i) w[i] = __builtin_bswap32(w[i]);
        return wrote(b, 0, size);
    }
    told(b->ptr, size);
    if (b->kind == gpu::BufferKind::Storage) copy_apart(*static_cast<Gx2Buffer*>(b), 0, size);
}

// ---- slots ----
void Gx2Device::wait_slot(int slot) {
    if (slot < 0 || static_cast<std::size_t>(slot) >= slots_.size()) return;
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    if (s.stamp != 0) {
        if (s.stamp > GX2GetLastSubmittedTimeStamp()) GX2Flush();  // (not sent yet: it would wait for ever)
        GX2WaitTimeStamp(s.stamp);
    }
    s.stamp = 0;
    for (void* p : s.temps) mem_free(p);
    s.temps.clear();
    s.used = 0;
}
void Gx2Device::begin_slot(int slot) {
    if (slot < 0 || static_cast<std::size_t>(slot) >= slots_.size()) return refuse("begin_slot of no slot");
    wait_slot(slot);
    now_ = slot;
    external_ = false, uploaded_ = false;
    copied_.clear();
    forget();
}
std::uint64_t Gx2Device::submit_slot(int slot) {
    if (slot < 0 || static_cast<std::size_t>(slot) >= slots_.size()) return 0;
    Slot& s = slots_[static_cast<std::size_t>(slot)];
    now_ = -1;
    if (uploaded_) {
        // (waited for here, as the games' own uploads are: a copy leaves its pixels in the colour's caches until the GPU is done, and the
        // GPU's state is not the context's any more)
        GX2DrawDone();
        uploaded_ = false;
        s.stamp = 0;
        for (Gx2Image* im : copied_) sample(im);
        copied_.clear();
        if (host_.restore != nullptr) host_.restore(host_.user);
        return 0;
    }
    GX2Flush();
    s.stamp = GX2GetLastSubmittedTimeStamp();
    return 0;
}
void Gx2Device::wait_idle() {
    GX2DrawDone();
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        slots_[i].stamp = 0;
        wait_slot(static_cast<int>(i));
    }
}
void Gx2Device::forget() {
    vs_ = ps_ = nullptr;
    state_set_ = false;
    push_.at = block_.at = nullptr;
    std::fill(std::begin(vertex_bound_), std::end(vertex_bound_), Bound{});
    std::fill(std::begin(pixel_bound_), std::end(pixel_bound_), Bound{});
    std::fill(std::begin(attributes_), std::end(attributes_), Attributes{});
}
void Gx2Device::begin_external(const void* native_cmd, int slot, bool fresh) {
    target_ = static_cast<const Gx2Target*>(native_cmd);
    if (target_ == nullptr || target_->colour == nullptr || slot < 0 || static_cast<std::size_t>(slot) >= slots_.size()) {
        refuse("begin_external without a Gx2Target");
        target_ = nullptr;
        return;
    }
    if (fresh) {
        wait_slot(slot);
        draws_ = 0;
        GX2Invalidate(GX2_INVALIDATE_MODE_UNIFORM_BLOCK, slots_[static_cast<std::size_t>(slot)].ring, host_.ring_bytes);  // (what the slot's last frame left in the caches)
    }
    now_ = slot;
    external_ = true;
    forget();
    target_w_ = target_->colour->surface.width, target_h_ = target_->colour->surface.height;
    GX2SetColorBuffer(target_->colour, GX2_RENDER_TARGET_0);
    if (target_->depth != nullptr) GX2SetDepthBuffer(target_->depth);
    if (tune_.vs_gprs >= 48 && tune_.vs_gprs <= 184) GX2SetShaderModeEx(GX2_SHADER_MODE_UNIFORM_BLOCK, tune_.vs_gprs, 0x40, 0, 0, 248 - tune_.vs_gprs, 0xc0);
    else GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_BLOCK);
    GX2SetRasterizerClipControlEx(TRUE, TRUE, FALSE);  // (z -w .. w)
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
    GX2SetViewport(0.0f, 0.0f, static_cast<float>(target_w_), static_cast<float>(target_h_), 0.0f, 1.0f);
    set_scissor({0, 0, target_w_, target_h_});
}
void Gx2Device::end_external() {
    if (!external_) return;
    // (its draws go with the next submission: its timestamp, one past the last submitted now)
    slots_[static_cast<std::size_t>(now_)].stamp = GX2GetLastSubmittedTimeStamp() + 1;
    if (target_ != nullptr && target_->after != nullptr) target_->after(target_->user);
    external_ = false;
    target_ = nullptr;
    now_ = -1;
}

// ---- drawing ----
// (the picture turned over: y from the target's bottom)
void Gx2Device::set_viewport(float x, float y, float w, float h, float zmin, float zmax) {
    GX2SetViewport(x, static_cast<float>(target_h_) - y - h, w, h, zmin, zmax);
}
void Gx2Device::set_scissor(gpu::Rect r) {
    if (tune_.pixels_off) return GX2SetScissor(target_w_ / 2, target_h_ / 2, 8, 8);
    const int w = static_cast<int>(target_w_), h = static_cast<int>(target_h_);
    const int x0 = std::clamp(r.x, 0, w), x1 = std::clamp(r.x + static_cast<int>(r.w), x0, w);
    const int y0 = std::clamp(h - r.y - static_cast<int>(r.h), 0, h), y1 = std::clamp(h - r.y, y0, h);
    GX2SetScissor(static_cast<std::uint32_t>(x0), static_cast<std::uint32_t>(y0), static_cast<std::uint32_t>(x1 - x0), static_cast<std::uint32_t>(y1 - y0));
}

// `bytes` of `data` in a block of the slot's ring of `size` (16-byte rows), each word turned over; null: the ring is full
void* Gx2Device::block(const void* data, std::uint32_t bytes, std::uint32_t size) {
    Slot& s = slots_[static_cast<std::size_t>(now_)];
    const std::uint32_t takes = (std::max(size, bytes) + GX2_UNIFORM_BLOCK_ALIGNMENT - 1) & ~(GX2_UNIFORM_BLOCK_ALIGNMENT - 1);
    if (s.used + takes > host_.ring_bytes) {
        refuse("a slot's ring full (Gx2Host::ring_bytes)");
        return nullptr;
    }
    auto* p = s.ring + s.used;
    s.used += takes;
    auto* to = reinterpret_cast<std::uint32_t*>(p);
    const auto* from = static_cast<const std::uint8_t*>(data);
    std::uint32_t i = 0;
    for (; i + 4 <= bytes; i += 4) {
        std::uint32_t w;
        std::memcpy(&w, from + i, 4);
        *to++ = __builtin_bswap32(w);
    }
    for (; i < takes; i += 4) *to++ = 0;
    DCFlushRange(p, takes);
    return p;
}
bool Gx2Device::keep(Kept& k, const void* data, std::uint32_t bytes, std::uint32_t size) {
    bytes = std::min<std::uint32_t>(bytes, sizeof k.data);
    if (k.at != nullptr && k.size == size && k.bytes == bytes && std::memcmp(k.data, data, bytes) == 0) return true;
    k.at = block(data, bytes, size);
    k.size = size, k.bytes = bytes;
    k.bound = false;
    std::memcpy(k.data, data, bytes);
    return k.at != nullptr;
}

void Gx2Device::state(const gpu::PipeKey& k) {
    if (state_set_ && std::memcmp(&k.blend, &last_state_.blend, offsetof(gpu::PipeKey, variant) - offsetof(gpu::PipeKey, blend)) == 0 &&
        k.stencil == last_state_.stencil)
        return;
    state_set_ = true;
    last_state_ = k;
    GX2SetDepthOnlyControl(k.depth_test != 0, k.depth_write != 0, compare_of(k.depth_test));
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CW, k.cull == 2, k.cull == 1);  // (the picture turned over: Vulkan's counter-clockwise)
    if (k.blend != 0) {
        const std::uint8_t aop = k.alpha_op != 0 ? static_cast<std::uint8_t>(k.alpha_op - 1) : k.blend_op;
        GX2SetBlendControl(GX2_RENDER_TARGET_0, blend_of(k.src), blend_of(k.dst), combine_of(k.blend_op), TRUE, blend_of(k.src_a), blend_of(k.dst_a), combine_of(aop));
        GX2SetColorControl(GX2_LOGIC_OP_COPY, 0x01, FALSE, k.write_mask != 0);
    } else {
        GX2SetColorControl(GX2_LOGIC_OP_COPY, 0x00, FALSE, k.write_mask != 0);
    }
    GX2SetTargetChannelMasks(static_cast<GX2ChannelMask>(k.write_mask & 0xf), static_cast<GX2ChannelMask>(0), static_cast<GX2ChannelMask>(0), static_cast<GX2ChannelMask>(0),
                             static_cast<GX2ChannelMask>(0), static_cast<GX2ChannelMask>(0), static_cast<GX2ChannelMask>(0), static_cast<GX2ChannelMask>(0));
    if (k.stencil != 0) refuse("PipeKey::stencil");
    if (k.bias != 0) refuse("PipeKey::bias");
}

const GX2Texture* Gx2Device::texture_of(const gpu::Image* im, int unit) const {
    if (im == nullptr) return unit == 0 ? &white_.tex : &black_.tex;
    return &static_cast<const Gx2Image*>(im)->tex;
}
void Gx2Device::vertex_texture(const GX2Texture* t, const GX2Sampler* s, std::uint32_t unit) {
    Bound& b = vertex_bound_[unit];
    if (b.tex != t) GX2SetVertexTexture(t, unit), b.tex = t;
    if (b.sampler != s) GX2SetVertexSampler(s, unit), b.sampler = s;
}
void Gx2Device::pixel_texture(const GX2Texture* t, const GX2Sampler* s, std::uint32_t unit) {
    Bound& b = pixel_bound_[unit];
    if (b.tex != t) GX2SetPixelTexture(t, unit), b.tex = t;
    if (b.sampler != s) GX2SetPixelSampler(s, unit), b.sampler = s;
}

bool Gx2Device::bind(const gpu::PipeKey& k, const gpu::Bindings& b, std::int32_t vbase, std::uint32_t first_inst) {
    if (now_ < 0) return refuse("a draw outside a slot or a joined rendering"), false;
    if (k.vertex_layout != 0) return refuse("PipeKey::vertex_layout (the shaders' names say what they read here)"), false;
    if (k.reads_target != 0) return refuse("PipeKey::reads_target"), false;
    if (b.inline_size != 0) return refuse("Bindings::inline_data"), false;
    if (vs_ == nullptr || vs_->id != k.vs) {
        const Shader* s = shader(k.vs);
        if (s == nullptr || s->vs == nullptr) return refuse("a draw whose vertex shader is not loaded"), false;
        vs_ = s;
        push_.bound = block_.bound = false;
        GX2SetFetchShader(&s->fetch);
        GX2SetVertexShader(s->vs);
    }
    if (ps_ == nullptr || ps_->id != k.fs) {
        const Shader* s = shader(k.fs);
        if (s == nullptr || s->ps == nullptr) return refuse("a draw whose pixel shader is not loaded"), false;
        ps_ = s;
        push_.bound = false;
        GX2SetPixelShader(s->ps);
    }
    const Shader &V = *vs_, &P = *ps_;
    for (const Shader::Read& r : V.reads)
        if (const gpu::Buffer* buf = b.buffers[r.buffer]; V.stride[r.buffer] != 0 && buf != nullptr && buf->kind == gpu::BufferKind::Storage) read_apart(buf);
    invalidate_written();
    state(k);
    // the blocks
    if (V.push >= 0 || P.push >= 0) {
        const std::uint32_t size = std::max({V.push_size, P.push_size, b.push_size});
        if (!keep(push_, b.push, b.push_size, size)) return false;
        if (!push_.bound) {
            if (V.push >= 0) GX2SetVertexUniformBlock(static_cast<std::uint32_t>(V.push), size, push_.at);
            if (P.push >= 0) GX2SetPixelUniformBlock(static_cast<std::uint32_t>(P.push), size, push_.at);
            push_.bound = true;
        }
    }
    if (V.draw >= 0) {
        DrawBlock d{};
        d.draw[0] = static_cast<std::uint32_t>(vbase);
        d.draw[1] = first_inst;
        for (int i = 0; i < gpu::kBuffers; ++i) d.offs[i][0] = static_cast<std::uint32_t>(b.offsets[i] / 4);
        const std::uint32_t size = std::max<std::uint32_t>(V.draw_size, sizeof d);
        if (!keep(block_, &d, sizeof d, size)) return false;
        if (!block_.bound) GX2SetVertexUniformBlock(static_cast<std::uint32_t>(V.draw), size, block_.at), block_.bound = true;
    }
    // the buffers its attributes are in, and the ones it reads as textures
    if (V.attributes != 0)
        for (int i = 0; i < gpu::kBuffers; ++i) {
            const std::uint32_t stride = V.stride[i];
            if (stride == 0) continue;
            const gpu::Buffer* buf = b.buffers[i];
            if (buf == nullptr) return refuse("a draw without a buffer its attributes are in"), false;
            std::uint64_t from = b.offsets[i];
            if (V.by_instance[i] && !tune_.base_instance) from += std::uint64_t{first_inst} * stride;
            if (from >= buf->size) return refuse("a draw whose attributes are past their buffer"), false;
            const std::uint8_t* const copy = buf->kind == gpu::BufferKind::Storage ? static_cast<const Gx2Buffer*>(buf)->as_written : nullptr;
            const std::uint8_t* at = (copy != nullptr ? copy : buf->ptr) + from;
            Attributes& now = attributes_[i];
            if (now.at == at && now.stride == stride) continue;
            now.at = at, now.stride = stride;
            GX2SetAttribBuffer(static_cast<std::uint32_t>(i), static_cast<std::uint32_t>(buf->size - from), stride, at);
        }
    for (const Shader::Read& r : V.reads) {
        const gpu::Buffer* buf = b.buffers[r.buffer];
        if (buf == nullptr || buf->kind != gpu::BufferKind::Storage) return refuse("a draw without a storage buffer its vertex shader reads"), false;
        if (b.offsets[r.buffer] != 0 && (V.draw < 0 || b.offsets[r.buffer] % 4 != 0)) return refuse("a storage buffer read at an offset its shader is not told"), false;
        vertex_texture(&static_cast<const Gx2Buffer*>(buf)->view[r.view], &point_, r.unit);
    }
    // the images
    const gpu::Image* const images[kSamplerUnits] = {b.texture, b.frame, b.frame1};
    const gpu::Sampler* const sampling[kSamplerUnits] = {&b.sampler, &b.frame_sampler, &b.frame1_sampler};
    for (int u = 0; u < kSamplerUnits; ++u) {
        if (P.tex[u] < 0 && V.tex[u] < 0) continue;
        const gpu::Sampler& s = *sampling[u];
        const GX2Sampler* g = &samplers_[s.linear != 0][s.mip_linear != 0][s.clamp_u != 0][s.clamp_v != 0];
        if (P.tex[u] >= 0) pixel_texture(texture_of(images[u], u), g, static_cast<std::uint32_t>(P.tex[u]));
        if (V.tex[u] >= 0) vertex_texture(texture_of(images[u], u), g, static_cast<std::uint32_t>(V.tex[u]));
    }
    if (k.blend != 0 && (constant(k.src) || constant(k.dst) || constant(k.src_a) || constant(k.dst_a)))
        GX2SetBlendConstantColor(b.blend_const, b.blend_const, b.blend_const, b.blend_const);
    return true;
}
void Gx2Device::drew() {
    ++draws_;
    if (tune_.flush_every != 0 && draws_ % tune_.flush_every == 0) GX2Flush();
}

bool Gx2Device::draw(const gpu::PipeKey& k, const gpu::Bindings& b, std::uint32_t first, std::uint32_t count) {
    if (count == 0 || enough()) return true;
    if (!bind(k, b, static_cast<std::int32_t>(first), 0)) return false;
    GX2DrawEx(primitive_of(k.topology), count, vs_->draw >= 0 ? 0 : first, 1);  // (RacDraw: gl_VertexID from 0, the first vertex is the block's)
    drew();
    return true;
}
bool Gx2Device::draw_indexed(const gpu::PipeKey& k, const gpu::Bindings& b, const gpu::Buffer* ib, std::uint32_t first, std::uint32_t count, std::int32_t vbase) {
    return draw_instanced(k, b, ib, first, count, vbase, 0, 1);
}
bool Gx2Device::draw_instanced(const gpu::PipeKey& k, const gpu::Bindings& b, const gpu::Buffer* ib, std::uint32_t first, std::uint32_t count, std::int32_t vbase,
                               std::uint32_t first_inst, std::uint32_t ninst) {
    if (count == 0 || ninst == 0 || enough()) return true;
    if (ib == nullptr || ib->kind != gpu::BufferKind::Index || (std::uint64_t{first} + count) * 4 > ib->size) return refuse("an indexed draw past its index buffer"), false;
    if (!bind(k, b, vbase, first_inst)) return false;
    const bool told = vs_->draw >= 0;  // (RacDraw says both)
    GX2DrawIndexedEx2(primitive_of(k.topology), count, GX2_INDEX_TYPE_U32, reinterpret_cast<const std::uint32_t*>(ib->ptr) + first, told ? 0 : static_cast<std::uint32_t>(vbase), ninst,
                      told || !tune_.base_instance ? 0 : first_inst);
    drew();
    return true;
}

}  // namespace

std::unique_ptr<gpu::Device> create_gpu_device(const Gx2Host& host) { return std::make_unique<Gx2Device>(host); }


// (wiiu_world_ready.h)
LinearLayers linear_layers(std::uint32_t w, std::uint32_t h, std::uint32_t mips) {
    LinearLayers a;
    a.mips = std::min(mips, LinearLayers::kMips);
    const auto up = [](std::uint32_t n, std::uint32_t to) { return (n + to - 1) / to * to; };
    for (std::uint32_t l = 0; l < a.mips; ++l) {
        const GX2Surface lin = linear_surface(w >> l, h >> l);
        a.at[l] = up(a.layer, std::max(lin.alignment, 1u)), a.row[l] = lin.pitch;
        a.layer = a.at[l] + lin.imageSize, a.align = std::max(a.align, lin.alignment);
    }
    a.layer = up(a.layer, a.align);
    return a;
}
void* gpu_memory(gpu::Device& d, std::uint32_t bytes, std::uint32_t align) { return static_cast<Gx2Device&>(d).gpu_memory(bytes, align); }
void gpu_memory_free(gpu::Device& d, void* p) { static_cast<Gx2Device&>(d).gpu_memory_free(p); }
void upload_linear(gpu::Device& d, gpu::Image* im, const LinearLayers& how, const void* texels, std::uint32_t first, std::uint32_t layers) {
    static_cast<Gx2Device&>(d).upload_linear(im, how, texels, first, layers);
}
void written(gpu::Device& d, gpu::Buffer* b, std::uint64_t size) { static_cast<Gx2Device&>(d).written(b, size); }

gpu::Image* packed_image(const rac1::pack::Image& image) {
    auto* im = new Gx2Image;
    im->packed = image;
    im->tex = image->bind();
    const auto& s = im->tex.surface;
    im->kind = gpu::ImageKind::Texture;
    im->w = s.width;
    im->h = s.height;
    im->layers = s.depth;
    im->mips = s.mipLevels;
    return im;
}
}  // namespace rac::gx2
