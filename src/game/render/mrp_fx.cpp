// orig: (host) The MRP's particles (see mrp_fx.h).
#include <game/render/mrp_fx.h>
#if defined(__WIIU__)
#include <platform/per_thread.h>
#endif
#include <game/camera/cameras.h>
#include <game/render/mrp_particles.h>
#include <game/render/frame_extrap.inc>
#include <profiler/host_profiler.h>

#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/render/mrp_lighting.h>
#include <game/render/mrp_lod.h>
#include <game/render/mrp_moby_renderer.h>
#if defined(__WIIU__)
#include <game/render/mrp_world_backend.inc>
#endif
#include <game/render/mrp_reflect.h>
#include <game/render/mrp_waves.h>
#include <game/render/mrp_rt.h>
#include <game/render/mrp_world_renderer.h>
#include <game/render/render_toggles.h>
#include <game/render/render_view.h>
#include <runtime/gs/gs_blend.h>
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>
#include <runtime/vu/vu1.h>
#ifdef RAC1_HAS_NATIVE_WORLD
#include <native/world_adapter.h>
#endif

#include <glad/glad.h>

#include <GLFW/glfw3.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#if defined(__WIIU__)
#include <coreinit/cache.h>
#include <ports/wiiu/game/wiiu_fx_direct.h>
#endif

#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#if defined(__WIIU__)
#include <new>
#endif
#include <set>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace rac1 {

bool g_mrp_fx = [] {
    const char* e = std::getenv("RAC1_MRP_FX");
    return e == nullptr || std::atoi(e) != 0;
}();

bool g_mrp_seas = [] {
    const char* e = std::getenv("RAC1_MRP_SEAS");
    return e == nullptr || std::atoi(e) != 0;
}();

namespace {

const bool g_env_debug = std::getenv("RAC1_MRP_FX_DEBUG") != nullptr;
// (testing) every drawn vertex taken back to the GS's frame through the particle program's projection and compared with what it kicked
const bool g_env_verify = std::getenv("RAC1_MRP_FX_VERIFY") != nullptr;
const bool g_env_verify_log = std::getenv("RAC1_MRP_FX_VERIFY_LOG") != nullptr;
const bool g_env_hide = std::getenv("RAC1_MRP_FX_HIDE") != nullptr;
const bool g_env_states = std::getenv("RAC1_MRP_FX_STATES") != nullptr;  // (testing: the effects' GS states counted, reported)
std::map<uint64_t, uint64_t> g_states;  // (testing: the MRP's effects not drawn: what they change in the image)

using gs::field;

// ---- the producers' ranges (game thread) ------------------------------------------------------------

// RAC1_MRP_FX_KINDS (testing): the producers the MRP takes (bit 1 << kind)
const uint32_t g_kinds_mask = [] {
    const char* e = std::getenv("RAC1_MRP_FX_KINDS");
    return e != nullptr ? static_cast<uint32_t>(std::strtoul(e, nullptr, 0)) : 0xffffffffu;
}();
const bool g_env_inventory = std::getenv("RAC1_MRP_FX_INVENTORY") != nullptr;

// VU1 program 7's constants as 0x1fc740 put them in the chain: the matrix (4 qwords, the point's world xyz 1 -> clip), the screen offset
// vf30, the Q numerator (the fans' tag's w)
struct Vu7 {
    float m[16] = {};
    float off[3] = {};
    float k = 0;
};
// A producer's range; `vu7` (kMrpFxPrimList) the constants it ran with; `vin` / `vn` the producer's world points (the vertex check)
struct Note {
    uint8_t kind = 0;
    uint32_t first = 0, end = 0;
    int32_t vu7 = -1;
    uint32_t vin = 0, vn = 0;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    uint32_t q0 = 0, q1 = 0;  // (kMrpFxQuad, kMrpFxSparkles) its quads in the engine's list (src/native/world_adapter.h)
#endif
};
struct Notes {
    std::vector<Note> list;
    std::vector<Vu7> vu7;
    std::vector<glm::dvec3> vin;
    // the draw lists' callbacks' ranges [first, end), their moby class and their effect textures' blocks (an index in fx_maps,
    // 0xffffffff none) (kMrpFxVu7)
    std::vector<std::array<uint32_t, 4>> lists;
    // the effect textures given a block in the texture block running now (TBP, effect texture index: mrp_fx_note_effect_tex) and the
    // copies the lists took of it
    std::vector<std::pair<uint16_t, uint16_t>> fx_now;
    std::vector<std::vector<std::pair<uint16_t, uint16_t>>> fx_maps;
    bool fx_new = true;  // (fx_now changed since its last copy)
    int32_t vu7_cur = -1;
    void clear() {
        list.clear();
        vu7.clear();
        vin.clear();
        lists.clear();
        fx_now.clear();
        fx_maps.clear();
        fx_new = true;
        vu7_cur = -1;
    }
};
Notes g_real, g_shadow[kMrpLodSlots];  // (the shadow blocks' by slot, mrp_lod_shadow_slot)
bool g_window = false;
bool g_patched = false;
float g_saved[8] = {};
uint64_t g_covered = 0;  // (the inventory: bytes the notes covered so far)

Notes& notes_now() {
    const int k = mrp_lod_shadow_slot();
    return k >= 0 && k < kMrpLodSlots ? g_shadow[k] : g_real;
}

// A producer's projection of the frame drawn: the GS's (X, Y, Z) = off + (P (pos - base, 1)).xyz x k / w with Z's part x zscale; base the
// camera 0x166dc0 (or 0: VU1 program 7 takes world points)
struct View {
    bool ok = false;
    glm::dmat4 inv{1.0}, fwd{1.0};
    glm::dvec3 off{0.0}, base{0.0};
    double k = 1.0, zscale = 1.0;
};
// the frame's projections by kind (kMrpFxPrimList: per range, g_frame.views[kMrpFxKinds + vu7])
struct FrameNote {
    uint8_t kind = 0;
    uint32_t view = 0;
    uint32_t vin = 0, vn = 0;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    uint32_t q0 = 0, q1 = 0;  // (as Note's)
#endif
};
struct SpriteMotion {
    glm::dvec3 centre, velocity;
    unsigned type;
};
struct Frame {
    std::vector<SpriteMotion> sprites;
    std::vector<View> views;
    std::vector<FrameNote> notes;  // by range id
    std::vector<glm::dvec3> vin;
    std::array<glm::dvec4, 16> slots{};  // (the sparkles' check: the live slots' points, w 1; w 0 none)
    glm::dvec3 cam{0.0};                 // (the check: the camera 0x166dc0)
    // (kMrpFxVu7) the world -> screen matrix 0x1fc740 builds from the frame's view (0x166cc0 x 1024 on the point less the camera,
    // without its Z bias) and its inverse: a batch whose screen matrix is this one takes world points
    glm::dmat4 vu7_g{1.0}, vu7_ginv{1.0};
    glm::dmat4 vu7_ge{1.0}, vu7_geinv{1.0};  // (its x, y, z rows times its Q numerator 0x16cc50: the screen's (X, Y, Z) less the offset, times w)
    bool vu7 = false;
    // the effect textures' blocks of the lists' texture blocks ((TBP, effect texture index) pairs): a batch's tag >> 16, less 1
    std::vector<std::vector<std::pair<uint16_t, uint16_t>>> fx_maps;
} g_frame;
std::array<glm::dvec4, 16> g_slots_real{}, g_slots_shadow{};

// ---- statistics -----------------------------------------------------------------------------------

struct Stats {
    uint64_t frames = 0, prims = 0, tris = 0, lines = 0, sprites = 0, batches = 0, draws = 0, verts = 0, gs_runs = 0;
    uint64_t by_kind[kMrpFxKinds] = {}, notes[kMrpFxKinds] = {}, no_view = 0;
    // (the producers' check, RAC1_MRP_FX_VERIFY) by kind: vertices checked, at a projected input point, on the input's surface only (the
    // clippers' new vertices), neither (verify_vertex); the largest Z difference of those passed
    uint64_t pv_verts[kMrpFxKinds] = {}, pv_at[kMrpFxKinds] = {}, pv_on[kMrpFxKinds] = {}, pv_bad[kMrpFxKinds] = {};
    double pv_max_plane[kMrpFxKinds] = {}, pv_max_rel[kMrpFxKinds] = {};
    uint64_t pv_world[kMrpFxKinds] = {};
    uint64_t tex_new = 0, tex_big = 0, tex_mip = 0, region = 0, fst = 0, fge = 0;
    uint64_t ver_verts = 0, ver_xy_bad = 0, ver_z_bad = 0;
    uint64_t kc_starts = 0, kc_kicks = 0, kc_qw = 0, kc_bad_starts = 0, kc_bad_qw = 0;
    double ver_max_xy = 0, ver_max_z = 0;
    double ms_build = 0, ms_gl = 0;
} g_st;

// ---- GL ---------------------------------------------------------------------------------------------

// One vertex: its world point, the STQ x its GL clip w (the GS's affine S / Q once divided), RGBA, F; flat: the atlas layer, the
// texture's size, the GS state word, FOGCOL
struct FV {
    float wp[4];
    float vu[3];  // the GS's X, Y (pixels), Z as kicked (the VU projection, g_mrp_world_projection 1: the image diff's reference mode)
    float stq[3];
    float fog;
    uint8_t rgba[4];
    uint32_t tex[4];  // layer, w | h << 16, flags, FOGCOL
};
static_assert(sizeof(FV) == 64);

const char* kVs = R"(#version 460 core
layout(location = 0) in vec4 aWorld;
layout(location = 1) in vec3 aStq;
layout(location = 2) in float aFog;
layout(location = 3) in uvec4 aRgba;
layout(location = 4) in uvec4 aTex;
layout(location = 5) in vec3 aVu;
uniform mat4 uVP;
uniform int uMode;    // 0 the world's GL projection (uVP), 1 the GS's frame (the replica's mapping)
uniform vec4 uFrame;  // fb width, fb height, x scale, 0
uniform vec4 uXyOff;  // the frame's centre X, Y (pixels), depth a, depth b
smooth out vec3 vStq;
noperspective out vec4 vColor;
flat out vec4 vFlat;
noperspective out float vFog;
flat out uvec4 vTex;
void main() {
    if (uMode == 0) {
        gl_Position = uVP * aWorld;
    } else {
        float sx = uFrame.z / (uFrame.x * 0.5), sy = 1.0 / (uFrame.y * 0.5);
        gl_Position = vec4((aVu.x - uXyOff.x) * sx, -(aVu.y - uXyOff.y) * sy, 2.0 * (uXyOff.z + uXyOff.w * aVu.z) - 1.0, 1.0);
    }
    vStq = aStq;
    vColor = vec4(aRgba) / 255.0;
    vFlat = vColor;
    vFog = aFog;
    vTex = aTex;
}
)";

// the GS's texture lookup (nearest / bilinear on the texel grid, REPEAT or CLAMP per axis, from the atlas layer), texture function,
// fog and alpha test, as the GS replica's fragment shader (gs_draw.cpp) does them
const char* kFs = R"(#version 460 core
smooth in vec3 vStq;
noperspective in vec4 vColor;
flat in vec4 vFlat;
noperspective in float vFog;
flat in uvec4 vTex;
uniform sampler2DArray uAtlas;
uniform int uShade;
uniform int uPass;  // 0 the colour, 1 the Z of a batch whose alpha test's fail mode writes one of them only (BKey::split)
// (the blending as dual-source factors, so that one draw holds the additive, the alpha-blended and the opaque primitives: blend kind
// 0 Cs, 1 Cs As + Cd, 2 Cs As + Cd (1 - As); 3 the batch's own GL blend state, gs::blend_state)
layout(location = 0, index = 0) out vec4 FragColor;
layout(location = 0, index = 1) out vec4 FragFactor;
ivec2 wrapc(ivec2 c, ivec2 sz, bool rs, bool rt) {
    c.x = rs ? ((c.x % sz.x) + sz.x) % sz.x : clamp(c.x, 0, sz.x - 1);
    c.y = rt ? ((c.y % sz.y) + sz.y) % sz.y : clamp(c.y, 0, sz.y - 1);
    return c;
}
void main() {
    uint fl = vTex.z;
    bool tme = (fl & 1u) != 0u, iip = ((fl >> 4) & 1u) != 0u, fge = ((fl >> 5) & 1u) != 0u, ate = ((fl >> 6) & 1u) != 0u;
    uint tfx = (fl >> 1) & 3u, tcc = (fl >> 3) & 1u, atst = (fl >> 7) & 7u, aref = (fl >> 10) & 0xffu, afail = (fl >> 22) & 3u;
    bool lin = ((fl >> 18) & 1u) != 0u, rs = ((fl >> 19) & 1u) != 0u, rt = ((fl >> 20) & 1u) != 0u;
    vec4 c = iip ? vColor : vFlat;
    vec4 o = c;
    if (tme) {
        ivec2 sz = ivec2(int(vTex.y & 0xffffu), int(vTex.y >> 16));
        vec2 uv = vStq.xy / vStq.z * vec2(sz);
        int layer = int(vTex.x);
        vec4 t;
        if (lin) {
            vec2 p = uv - 0.5;
            ivec2 i0 = ivec2(floor(p));
            vec2 f = p - vec2(i0);
            vec4 t00 = texelFetch(uAtlas, ivec3(wrapc(i0, sz, rs, rt), layer), 0);
            vec4 t10 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(1, 0), sz, rs, rt), layer), 0);
            vec4 t01 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(0, 1), sz, rs, rt), layer), 0);
            vec4 t11 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(1, 1), sz, rs, rt), layer), 0);
            t = mix(mix(t00, t10, f.x), mix(t01, t11, f.x), f.y);
        } else {
            t = texelFetch(uAtlas, ivec3(wrapc(ivec2(floor(uv)), sz, rs, rt), layer), 0);
        }
        if (tfx == 0u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = tcc != 0u ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (tfx == 1u) { o.rgb = t.rgb; o.a = tcc != 0u ? t.a : c.a; }
        else if (tfx == 2u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a : c.a; }
        if (uShade == 2) o.rgb = t.rgb;
    }
    if (uShade == 1) o.rgb = c.rgb;
    o = clamp(o, 0.0, 1.0);
    if (fge) {
        uint fc = vTex.w;
        vec3 fogcol = vec3(float(fc & 0xffu), float((fc >> 8) & 0xffu), float((fc >> 16) & 0xffu)) / 255.0;
        float f = vFog / 255.0;
        o.rgb = o.rgb * f + fogcol * (1.0 - f);
    }
    float a = o.a * 255.0;
    if (ate) {
        bool pass = true;
        if (atst == 0u) pass = false;
        else if (atst == 2u) pass = a < float(aref);
        else if (atst == 3u) pass = a <= float(aref);
        else if (atst == 4u) pass = abs(a - float(aref)) < 0.5;
        else if (atst == 5u) pass = a >= float(aref);
        else if (atst == 6u) pass = a > float(aref);
        else if (atst == 7u) pass = abs(a - float(aref)) >= 0.5;
        // (a failed pixel: AFAIL KEEP / ZB_ONLY no colour, FB_ONLY / RGB_ONLY drawn; only ZB_ONLY writes its Z)
        if (!pass && uPass == 0 && (afail == 0u || afail == 2u)) discard;
        if (!pass && uPass == 1 && afail != 2u) discard;
    }
    float as = min(o.a * (255.0 / 128.0), 1.0);
    uint bk = (fl >> 24) & 3u;
    if (bk == 1u || bk == 2u) {
        FragColor = vec4(o.rgb * as, as);
        FragFactor = vec4(bk == 1u ? 1.0 : 1.0 - as);
    } else {
        FragColor = vec4(o.rgb, as);
        FragFactor = vec4(0.0);
    }
}
)";

GLuint g_prog = 0, g_vao = 0, g_vbo = 0;
GLint g_loc_vp = -1, g_loc_atlas = -1, g_loc_shade = -1, g_loc_mode = -1, g_loc_frame = -1, g_loc_xyoff = -1, g_loc_pass = -1;

struct FxVkPush {
    float uVP[16];
    float uFrame[4];
    float uXyOff[4];
    int32_t uMode;
    int32_t uShade;
    int32_t uPass;
    int32_t _pad = 0;
};
static_assert(sizeof(FxVkPush) == 112);

VkShaderModule g_vk_vs = VK_NULL_HANDLE, g_vk_fs = VK_NULL_HANDLE;
VkDescriptorSetLayout g_vk_set_layout = VK_NULL_HANDLE;
VkPipelineLayout g_vk_pipe_layout = VK_NULL_HANDLE;
VkSampler g_vk_sampler = VK_NULL_HANDLE;

GLuint compile(GLenum type, const char* src) {
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrp-fx] shader: %s\n", log);
    }
    return s;
}

// ---- the resident textures: an atlas of kLayer x kLayer layers, a texture in a layer's corner, by its pixels ------------------------

constexpr int kLayer = 256;
// The atlas is bounded: an effect whose texture the game writes anew every frame (Aridia's sand sea, L2:0x2a4818's texture upload: a
// 64 x 64 texture of new pixels each frame) took a new layer every frame, the atlas doubled without end (2048 layers after ~34 s,
// 4096 after ~68 s), and where the GL's GL_MAX_ARRAY_TEXTURE_LAYERS is 2048 (NVIDIA) the growth to 4096 failed: the array was left
// without storage and every effect drew untextured or black from then on - the glows, trails and smoke, the bolts, the enemies'
// shots, the sand sea itself (issue #19), until the game was restarted. Now the atlas grows up to kAtlasCap layers (or the GL's
// maximum, if lower), then reuses the layer least recently drawn with (never one drawn with this frame: its batches are pending).
constexpr int kAtlasCap = 1024;  // (256 MB at most)
constexpr size_t kIdsPerLayer = 64;  // (the decodes remembered per layer; past it they are found by their pixels' hash again)
struct Atlas {
    GLuint tex = 0;
    int layers = 0, used = 0, cap = 0;
    std::unordered_map<uint64_t, int> by_hash;  // the pixels' hash (and size) -> layer
    std::unordered_map<uint64_t, int> by_id;    // TexImage::id -> layer (the hash not taken again)
    std::vector<uint64_t> hash;                 // per layer: its texture's hash
    std::vector<std::vector<uint64_t>> ids;     // per layer: the decodes in by_id that point to it
    std::vector<uint64_t> last;                 // per layer: the frame it was last drawn with (g_st.frames)
    uint64_t reused = 0, full = 0, grow_failed = 0;
} g_atlas, g_vk_atlas;
vk::GpuImage g_vk_atlas_img;

// The Vulkan pipelines of the batches (vk_draw_batches), made once per state and target: before, one was made for every batch
// of every frame and never destroyed (the driver's memory grew all the time, and each cost a pipeline compile)
struct VkFxPipeKey {
    VkPipelineLayout layout;  // (the program: the effects' or program 7's)
    VkPrimitiveTopology topology;
    bool blend, depth_test, depth_write;
    VkBlendFactor src_c, dst_c, src_a, dst_a;
    VkBlendOp op_c, op_a;
    VkCompareOp depth_compare;
    VkColorComponentFlags mask;
    VkFormat color_format, depth_format;  // (the target's: create_graphics_pipeline takes them from it)
    bool stencil;
    bool operator<(const VkFxPipeKey& o) const {
        return std::tie(layout, topology, blend, depth_test, depth_write, src_c, dst_c, src_a, dst_a, op_c, op_a, depth_compare, mask, color_format,
                        depth_format, stencil) < std::tie(o.layout, o.topology, o.blend, o.depth_test, o.depth_write, o.src_c, o.dst_c, o.src_a, o.dst_a,
                                                          o.op_c, o.op_a, o.depth_compare, o.mask, o.color_format, o.depth_format, o.stencil);
    }
};
std::map<VkFxPipeKey, VkPipeline> g_vk_fx_pipes;

// orig: (host) the cached pipelines destroyed (at the Vulkan shutdown)
void vk_fx_pipes_destroy() {
    VkDevice dev = vk::device();
    if (dev != VK_NULL_HANDLE)
        for (auto& kv : g_vk_fx_pipes)
            if (kv.second != VK_NULL_HANDLE) vkDestroyPipeline(dev, kv.second, nullptr);
    g_vk_fx_pipes.clear();
}

// orig: (host) the pipeline of `desc` on the current target, made the first time
VkPipeline vk_fx_pipeline(const vk::GraphicsPipelineDesc& desc) {
    const vk::RenderTarget& rt = vk::current_target();
    const VkFxPipeKey key{desc.layout, desc.topology, desc.blend_enable, desc.depth_test, desc.depth_write, desc.src_color_blend, desc.dst_color_blend,
                          desc.src_alpha_blend, desc.dst_alpha_blend, desc.color_blend_op, desc.alpha_blend_op, desc.depth_compare, desc.color_write_mask,
                          rt.color_view != VK_NULL_HANDLE ? rt.color_format : VK_FORMAT_UNDEFINED,
                          rt.depth_view != VK_NULL_HANDLE ? rt.depth_format : VK_FORMAT_UNDEFINED, rt.stencil_view != VK_NULL_HANDLE};
    auto it = g_vk_fx_pipes.find(key);
    if (it != g_vk_fx_pipes.end()) return it->second;
    const VkPipeline p = vk::create_graphics_pipeline(desc);
    g_vk_fx_pipes.emplace(key, p);
    return p;
}

void shutdown_vk_fx() {
    vk_fx_pipes_destroy();
    VkDevice dev = vk::device();
    if (dev != VK_NULL_HANDLE) {
        if (g_vk_pipe_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(dev, g_vk_pipe_layout, nullptr);
        if (g_vk_set_layout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(dev, g_vk_set_layout, nullptr);
        if (g_vk_vs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g_vk_vs, nullptr);
        if (g_vk_fs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g_vk_fs, nullptr);
    }
    g_vk_pipe_layout = VK_NULL_HANDLE;
    g_vk_set_layout = VK_NULL_HANDLE;
    g_vk_vs = VK_NULL_HANDLE;
    g_vk_fs = VK_NULL_HANDLE;
    g_vk_sampler = VK_NULL_HANDLE;
    vk::destroy_image_now(g_vk_atlas_img);
    g_vk_atlas = Atlas{};
}

bool init_vk() {
    if (g_vk_pipe_layout != VK_NULL_HANDLE) return true;
    VkDevice dev = vk::device();
    if (dev == VK_NULL_HANDLE) return false;
    g_vk_vs = vk::create_shader_module(vk::shaders::kMrpFxVs, sizeof(vk::shaders::kMrpFxVs));
    g_vk_fs = vk::create_shader_module(vk::shaders::kMrpFxFs, sizeof(vk::shaders::kMrpFxFs));
    if (g_vk_vs == VK_NULL_HANDLE || g_vk_fs == VK_NULL_HANDLE) return false;

    VkDescriptorSetLayoutBinding bind{};
    bind.binding = 0;
    bind.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bind.descriptorCount = 1;
    bind.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo slci{};
    slci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    slci.bindingCount = 1;
    slci.pBindings = &bind;
    if (vkCreateDescriptorSetLayout(dev, &slci, nullptr, &g_vk_set_layout) != VK_SUCCESS) return false;

    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(FxVkPush);

    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &g_vk_set_layout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(dev, &plci, nullptr, &g_vk_pipe_layout) != VK_SUCCESS) return false;

    g_vk_sampler = vk::get_sampler(VK_FILTER_NEAREST, VK_FILTER_NEAREST,
                                   VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
    vk::register_shutdown_callback(shutdown_vk_fx);
    return true;
}

bool init_gl() {
    if (vk::is_active()) return init_vk();
    if (g_prog != 0) return true;
    const GLuint vs = compile(GL_VERTEX_SHADER, kVs), fs = compile(GL_FRAGMENT_SHADER, kFs);
    g_prog = glCreateProgram();
    glAttachShader(g_prog, vs);
    glAttachShader(g_prog, fs);
    glLinkProgram(g_prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(g_prog, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrp-fx] link: %s\n", log);
        glDeleteProgram(g_prog);
        g_prog = 0;
        return false;
    }
    g_loc_vp = glGetUniformLocation(g_prog, "uVP");
    g_loc_atlas = glGetUniformLocation(g_prog, "uAtlas");
    g_loc_shade = glGetUniformLocation(g_prog, "uShade");
    g_loc_mode = glGetUniformLocation(g_prog, "uMode");
    g_loc_pass = glGetUniformLocation(g_prog, "uPass");
    g_loc_frame = glGetUniformLocation(g_prog, "uFrame");
    g_loc_xyoff = glGetUniformLocation(g_prog, "uXyOff");
    glGenVertexArrays(1, &g_vao);
    glGenBuffers(1, &g_vbo);
    rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &g_vbo, "MRP effects");
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
    const GLsizei S = sizeof(FV);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(FV, wp)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(FV, stq)));
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(FV, fog)));
    glVertexAttribIPointer(3, 4, GL_UNSIGNED_BYTE, S, reinterpret_cast<void*>(offsetof(FV, rgba)));
    glVertexAttribIPointer(4, 4, GL_UNSIGNED_INT, S, reinterpret_cast<void*>(offsetof(FV, tex)));
    glVertexAttribPointer(5, 3, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(FV, vu)));
    for (GLuint a = 0; a < 6; ++a) glEnableVertexAttribArray(a);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

uint64_t tex_hash(const gs::TexImage& t) {
    uint64_t h = 1469598103934665603ull ^ (static_cast<uint64_t>(t.w) << 32 | static_cast<uint32_t>(t.h));
    for (uint32_t p : t.px) h = (h ^ p) * 1099511628211ull;
    return h;
}

// orig: (host) the array grown to `n` layers, the used ones copied; false: the GL refused it (the old array kept)
bool atlas_grow(Atlas& A, int n) {
    if (vk::is_active()) {
        vk::GpuImage nt{};
        if (!vk::create_image(kLayer, kLayer, VK_FORMAT_R8G8B8A8_UNORM,
                              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                              VK_IMAGE_ASPECT_COLOR_BIT, nt, static_cast<uint32_t>(n), 0, VK_IMAGE_VIEW_TYPE_2D_ARRAY, 1)) {
            if (A.grow_failed++ == 0) std::fprintf(stderr, "[mrp-fx] the effects' texture atlas could not grow to %d layers: kept at %d\n", n, A.layers);
            return false;
        }
        auto copy_layers = [&](VkCommandBuffer cb) {
            vk::transition_image(cb, nt, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            if (g_vk_atlas_img.image != VK_NULL_HANDLE && A.used > 0) {
                vk::transition_image(cb, g_vk_atlas_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                VkImageCopy region{};
                region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, static_cast<uint32_t>(A.used)};
                region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, static_cast<uint32_t>(A.used)};
                region.extent = {static_cast<uint32_t>(kLayer), static_cast<uint32_t>(kLayer), 1};
                vkCmdCopyImage(cb, g_vk_atlas_img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               nt.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                vk::transition_image(cb, g_vk_atlas_img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
            vk::transition_image(cb, nt, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        };
        if (vk::cmd() != VK_NULL_HANDLE) {
            vk::end_rendering();
            copy_layers(vk::cmd());
        } else {
            vk::submit_immediate(copy_layers);
        }
        vk::destroy_image(g_vk_atlas_img);
        g_vk_atlas_img = nt;
        A.tex = 1;
        A.layers = n;
        return true;
    }
    while (glGetError() != GL_NO_ERROR) {
    }
    GLuint nt = 0;
    glGenTextures(1, &nt);
    rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &nt, "MRP effects");
    glBindTexture(GL_TEXTURE_2D_ARRAY, nt);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, kLayer, kLayer, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    if (glGetError() != GL_NO_ERROR) {
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        glDeleteTextures(1, &nt);
        if (A.grow_failed++ == 0) std::fprintf(stderr, "[mrp-fx] the effects' texture atlas could not grow to %d layers: kept at %d\n", n, A.layers);
        return false;
    }
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    if (A.tex != 0) {
        using PfnCopy = void(APIENTRYP)(GLuint, GLenum, GLint, GLint, GLint, GLint, GLuint, GLenum, GLint, GLint, GLint, GLint, GLsizei, GLsizei, GLsizei);
        static const PfnCopy copy = reinterpret_cast<PfnCopy>(glfwGetProcAddress("glCopyImageSubData"));
        if (copy != nullptr && A.used > 0) {
            copy(A.tex, GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, nt, GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, kLayer, kLayer, A.used);
        } else if (copy == nullptr) {  // (no copy: the textures uploaded again as they come)
            A.by_hash.clear();
            A.by_id.clear();
            A.hash.clear();
            A.ids.clear();
            A.last.clear();
            A.used = 0;
        }
        glDeleteTextures(1, &A.tex);
    }
    A.tex = nt;
    A.layers = n;
    return true;
}

// orig: (host) layer `l` emptied for another texture: its hash and decodes forgotten
void atlas_evict(Atlas& A, int l) {
    if (auto it = A.by_hash.find(A.hash[static_cast<size_t>(l)]); it != A.by_hash.end() && it->second == l) A.by_hash.erase(it);
    for (uint64_t id : A.ids[static_cast<size_t>(l)]) A.by_id.erase(id);
    A.ids[static_cast<size_t>(l)].clear();
    ++A.reused;
}

// orig: (host) decode `id` of layer `l` remembered (a few per layer: a texture decoded again every frame finds its layer by its hash)
void atlas_note_id(Atlas& A, int l, uint64_t id) {
    std::vector<uint64_t>& ids = A.ids[static_cast<size_t>(l)];
    if (ids.size() >= kIdsPerLayer) {
        for (uint64_t old : ids) A.by_id.erase(old);
        ids.clear();
    }
    ids.push_back(id);
    A.by_id[id] = l;
}

#ifdef RAC1_HAS_NATIVE_WORLD
std::unordered_map<int, const gs::TexImage*> g_layer_tex;  // (mrp_fx_draw's: the textures of the layers it draws with)
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
int atlas_layer_of(const gs::TexImage& t);
// orig: (host) the layer holding texture `t`, noted
int atlas_layer(const gs::TexImage& t) {
    const int l = atlas_layer_of(t);
#endif
#ifdef RAC1_HAS_NATIVE_WORLD
    if (l >= 0) g_layer_tex[l] = &t;
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    return l;
}
#endif
// orig: (host) the layer holding texture `t` (uploaded at its first use; the atlas grown, its layers copied, up to its cap; then the
// least recently drawn layer reused); -1: too big, or every layer drawn with this frame
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
int atlas_layer_of(const gs::TexImage& t) {
#else
int atlas_layer(const gs::TexImage& t) {
#endif
    const bool use_vk = vk::is_active();
    Atlas& A = use_vk ? g_vk_atlas : g_atlas;
    const uint64_t now = g_st.frames;
    if (auto it = A.by_id.find(t.id); it != A.by_id.end()) {
        A.last[static_cast<size_t>(it->second)] = now;
        return it->second;
    }
    if (t.w > kLayer || t.h > kLayer || t.w <= 0 || t.h <= 0 || t.px.size() < static_cast<size_t>(t.w) * static_cast<size_t>(t.h)) {
        ++g_st.tex_big;
        return -1;
    }
    const uint64_t h = tex_hash(t);
    if (auto it = A.by_hash.find(h); it != A.by_hash.end()) {
        atlas_note_id(A, it->second, t.id);
        A.last[static_cast<size_t>(it->second)] = now;
        return it->second;
    }
    if (A.cap == 0) {
        if (use_vk) {
            A.cap = kAtlasCap;
        } else {
            GLint max_layers = 0;
            glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &max_layers);
            A.cap = std::max(32, std::min(kAtlasCap, static_cast<int>(max_layers)));
        }
        if (const char* e = std::getenv("RAC1_MRP_FX_ATLAS_CAP"); e != nullptr && std::atoi(e) > 0) A.cap = std::atoi(e);  // (testing: a smaller cap)
    }
    int layer = -1;
    if (A.used == A.layers && A.layers < A.cap && !atlas_grow(A, std::min(A.cap, std::max(32, A.layers * 2)))) A.cap = A.layers;  // (refused: kept)
    if (A.used < A.layers) {
        layer = A.used++;
        A.hash.resize(static_cast<size_t>(A.used), 0);
        A.ids.resize(static_cast<size_t>(A.used));
        A.last.resize(static_cast<size_t>(A.used), 0);
    } else {  // full: the layer least recently drawn with, not this frame
        uint64_t oldest = now;
        for (int l = 0; l < A.used; ++l)
            if (A.last[static_cast<size_t>(l)] < oldest) {
                oldest = A.last[static_cast<size_t>(l)];
                layer = l;
            }
        if (layer < 0) {
            ++A.full;
            return -1;
        }
        atlas_evict(A, layer);
    }
    if (use_vk) {
        vk::upload_image_2d(g_vk_atlas_img, t.px.data(), static_cast<size_t>(t.w) * t.h * 4, 0, 0, t.w, t.h, 0,
                            static_cast<uint32_t>(layer), 0);
    } else {
        glBindTexture(GL_TEXTURE_2D_ARRAY, A.tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, layer, t.w, t.h, 1, GL_RGBA, GL_UNSIGNED_BYTE, t.px.data());
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    }
    A.by_hash[h] = layer;
    A.hash[static_cast<size_t>(layer)] = h;
    atlas_note_id(A, layer, t.id);
    A.last[static_cast<size_t>(layer)] = now;
    ++g_st.tex_new;
    return layer;
}

// ---- the frame's primitives to vertices / batches --------------------------------------------------

// the GL state of a run of primitives
struct BKey {
    bool lines = false, blend = false, ztest = false, zwrite = false;
    bool dual = false;  // (the blend kinds 0..2 of the fragment shader: one GL state)
    // Z written and the alpha test's fail mode FB_ONLY / RGB_ONLY / ZB_ONLY: the GS writes the colour and the Z of different
    // pixels (every effect seen: TEST 0x5380b, alpha GEQUAL 0x80 failing RGB_ONLY, ZMSK 0: only the opaque texels write Z); drawn in two
    // passes, the colour without Z writes, then the Z alone (uPass)
    bool split = false;
    uint32_t ztst = 0;
    uint64_t alpha = 0;
    bool operator==(const BKey&) const = default;
};
struct Batch {
    BKey key;
    uint32_t first = 0, count = 0;
};
std::vector<FV> g_v;
std::vector<Batch> g_batches;

// orig: (host) the world point a producer's projection `V` puts at the GS's (X, Y, Z) (pixels, Z units)
glm::dvec4 world_of(const View& V, double X, double Y, double Z) {
    const double zs = V.off.z + (Z - V.off.z) / V.zscale;
    const glm::dvec4 h = V.inv * glm::dvec4(X - V.off.x, Y - V.off.y, zs - V.off.z, V.k);
    if (!(std::fabs(h.w) > 1e-30)) return glm::dvec4(V.base, 1.0);
    return glm::dvec4(glm::dvec3(h) / h.w + V.base, 1.0);
}
// orig: (host) a world point on the GS's frame by a producer's projection (its formula, in double)
glm::dvec3 screen_of(const View& V, const glm::dvec3& wp) {
    const glm::dvec4 hp = V.fwd * glm::dvec4(wp - V.base, 1.0);
    glm::dvec3 s = glm::dvec3(hp) * (V.k / hp.w);
    s.z *= V.zscale;
    return s + V.off;
}

// orig: (host) a View from its forward matrix
View make_view(const glm::dmat4& P, const glm::dvec3& off, double k, double zscale, const glm::dvec3& base) {
    View V;
    if (!(std::fabs(glm::determinant(P)) > 1e-30) || k == 0.0) return V;
    V.fwd = P;
    V.inv = glm::inverse(P);
    V.off = off;
    V.k = k;
    V.zscale = zscale;
    V.base = base;
    V.ok = true;
    return V;
}

// orig: (host) the view rows 0x166cc0 as a matrix on the camera-relative point x `s` (rows 0..2 x s, the last as is)
glm::dmat4 rows_matrix(double s) {
    glm::dmat4 P;
    for (int c = 0; c < 4; ++c) {
        const double k = c < 3 ? s : 1.0;
        const uint32_t a = OV(0x00166cc0u) + 0x10 * static_cast<uint32_t>(c);
        P[c] = glm::dvec4(lwc1(a) * k, lwc1(a + 4) * k, lwc1(a + 8) * k, lwc1(a + 12) * k);
    }
    return P;
}

#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
// orig: (host) the quads the engine has noted of the pass running now
uint32_t quads_noted() {
#endif
#ifdef RAC1_HAS_NATIVE_WORLD
    return native_world::effects_noted();
#else
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    return 0;
#endif
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
}

#endif
// orig: (host) the producer's input as world points, for the vertex check (RAC1_MRP_FX_VERIFY)
void note_inputs(Notes& N, Note& n, uint32_t a, uint32_t b) {
    n.vin = static_cast<uint32_t>(N.vin.size());
    if (n.kind == kMrpFxQuad) {  // 0x1fd228: the descriptor's four points (through the matrix a1 when given)
        for (uint32_t c = 0; c < 4; ++c) {
            const glm::dvec4 p(lwc1(a + 0x10 * c), lwc1(a + 0x10 * c + 4), lwc1(a + 0x10 * c + 8), lwc1(a + 0x10 * c + 12));
            glm::dvec3 w(p);
            if (b != 0) {
                glm::dvec4 o(0.0);
                for (uint32_t r = 0; r < 4; ++r) o += glm::dvec4(lwc1(b + 0x10 * r), lwc1(b + 0x10 * r + 4), lwc1(b + 0x10 * r + 8), lwc1(b + 0x10 * r + 12)) * p[static_cast<int>(r)];
                w = glm::dvec3(o);
            }
            N.vin.push_back(w);
        }
    } else if (n.kind == kMrpFxPrimList) {  // 0x1fde98: the n positions (12 bytes each)
        for (uint32_t i = 0; i < b && i < 4096; ++i) N.vin.push_back(glm::dvec3(lwc1(a + 12 * i), lwc1(a + 12 * i + 4), lwc1(a + 12 * i + 8)));
    }
    n.vn = static_cast<uint32_t>(N.vin.size()) - n.vin;
}

}  // namespace

// orig: (host) see mrp_fx.h
void mrp_fx_frame_begin() {
#ifdef RAC1_HAS_NATIVE_WORLD
    native_world::effects_frame_begin();
#endif
    g_real.clear();
    for (Notes& N : g_shadow) N.clear();
    g_window = false;
}

// orig: (host) see mrp_fx.h
void mrp_fx_window(bool on) { g_window = on; }

// orig: (host) see mrp_fx.h
void mrp_fx_note(uint8_t kind, uint32_t first, uint32_t end) {
    if (!g_window || end <= first || kind == 0 || kind >= kMrpFxKinds) return;
    Notes& N = notes_now();
    if (kind == kMrpFxPrimList && N.vu7_cur < 0) return;  // (no 0x1fc740 seen: its projection unknown, not an effects range)
    g_covered += end - first;
    // (the quads of one effect follow each other in the chain: one range)
    if (!g_env_verify && !N.list.empty() && N.list.back().kind == kind && N.list.back().end == first && (kind != kMrpFxPrimList || N.list.back().vu7 == N.vu7_cur)) {
        N.list.back().end = end;
        return;
    }
    Note n;
    n.kind = kind;
    n.first = first;
    n.end = end;
    n.vu7 = kind == kMrpFxPrimList ? N.vu7_cur : -1;
    N.list.push_back(n);
}

// orig: (host) see mrp_fx.h
void mrp_fx_note_list(uint32_t first, uint32_t end, uint32_t cls) {
    if (!g_window || end <= first || !g_mrp_seas) return;
    Notes& N = notes_now();
    if (N.fx_new && !N.fx_now.empty()) {
        N.fx_maps.push_back(N.fx_now);
        N.fx_new = false;
    }
    const uint32_t map = N.fx_now.empty() ? 0xffffffffu : static_cast<uint32_t>(N.fx_maps.size() - 1);
    if (!N.lists.empty() && N.lists.back()[1] == first && N.lists.back()[2] == cls && N.lists.back()[3] == map) N.lists.back()[1] = end;
    else N.lists.push_back({first, end, cls, map});
}

// orig: (host) see mrp_fx.h
void mrp_fx_note_effect_tex(int32_t index, uint32_t tbp) {
    if (!g_mrp_seas || index < 0 || index > 0xffff) return;
    Notes& N = notes_now();
    const uint16_t t = static_cast<uint16_t>(tbp & 0x3fffu);
    for (auto& e : N.fx_now)
        if (e.first == t) {
            if (e.second != index) N.fx_new = true;
            e.second = static_cast<uint16_t>(index);
            return;
        }
    N.fx_now.emplace_back(t, static_cast<uint16_t>(index));
    N.fx_new = true;
}

// orig: (host) see mrp_fx.h
void mrp_fx_texture_block() {
    Notes& N = notes_now();
    if (!N.fx_now.empty()) N.fx_new = true;
    N.fx_now.clear();
}

// orig: (host) see mrp_fx.h
void mrp_fx_note_vu7(uint32_t qw) {
    if (!g_window) return;
    Notes& N = notes_now();
    Vu7 v;
    for (uint32_t i = 0; i < 16; ++i) v.m[i] = lwc1(qw + 4 * i);
    for (uint32_t i = 0; i < 3; ++i) v.off[i] = lwc1(qw + 0xa0 + 4 * i);  // vf30 (0x16cbe0's copy)
    v.k = lwc1(qw + 0x8c);                                                  // the fans' tag's w (0x16cc50.x's copy)
    N.vu7.push_back(v);
    N.vu7_cur = static_cast<int32_t>(N.vu7.size()) - 1;
}

// orig: (host) see mrp_fx.h
MrpFxScope::MrpFxScope(uint8_t kind, uint32_t a, uint32_t b) : kind_(kind), first_(0), on_(g_window) {
    if (!on_) return;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    quads_ = quads_noted();
#endif
    first_ = lwu(OV(0x001611c0u));
    if (g_env_verify) {  // (the producer's input, read before it runs)
        Notes& N = notes_now();
        if (kind == kMrpFxSparkles) {
            auto& slots = mrp_lod_in_effects_shadow() ? g_slots_shadow : g_slots_real;
            for (uint32_t i = 0; i < 16; ++i) {
                const uint32_t e = OV(0x0016ea40u) + i * 0x20;
                slots[i] = lh(e + 0x10) > 0 ? glm::dvec4(lwc1(e), lwc1(e + 4), lwc1(e + 8), 1.0) : glm::dvec4(0.0);
            }
        } else {
            Note n;
            n.kind = kind;
            note_inputs(N, n, a, b);
            pending_vin_ = n.vin;
            pending_vn_ = n.vn;
        }
    }
}
// orig: (host) see mrp_fx.h
MrpFxScope::~MrpFxScope() {
    if (!on_) return;
    const uint32_t end = lwu(OV(0x001611c0u));
    Notes& N = notes_now();
    const size_t before = N.list.size();
    mrp_fx_note(kind_, first_, end);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (end > first_ && !N.list.empty() && N.list.back().end == end) {
        if (N.list.size() > before) N.list.back().q0 = quads_;
        N.list.back().q1 = quads_noted();
    }
#endif
    if (g_env_verify && N.list.size() > before) {
        N.list.back().vin = pending_vin_;
        N.list.back().vn = pending_vn_;
    }
}

namespace {
struct Inventory {
    uint64_t calls = 0, bytes = 0, uncovered = 0;
};
std::map<uint32_t, Inventory> g_inventory;
}  // namespace

// orig: (host) see mrp_fx.h
void mrp_fx_list_call(uint32_t fn, uint32_t first, uint32_t end) {
    static uint64_t covered_at = 0;
    if (!g_env_inventory || mrp_lod_shadow_slot() >= 0) return;
    if (first == 0 && end == 0) {  // (a call's start)
        covered_at = g_covered;
        return;
    }
    Inventory& I = g_inventory[fn];
    ++I.calls;
    I.bytes += end - first;
    const uint64_t cov = g_covered - covered_at;
    I.uncovered += (end - first) > cov ? (end - first) - cov : 0;
}

// orig: (host) see mrp_fx.h. The tests as 0x267c98 makes them (particles_draw.cpp), in double, each with a margin `m` (2 % of the
// compared terms): a test is "sure" when it passes by more than the margin, "possible" when it fails by less. A particle needs the
// widened run when the widened test is possible and the game's own is not sure.
bool mrp_fx_particles_widen_needed(float widen) {
    const uint32_t pool = lwu(OV(0x0016016cu));
    const int32_t last = lw(OV(0x00160174u));
    if (pool == 0 || last < 0) return false;
    const glm::dvec3 cam(static_cast<float>(camera_view().position.x), static_cast<float>(camera_view().position.y), static_cast<float>(camera_view().position.z));
    glm::dvec3 rot[3];
    for (uint32_t r = 0; r < 3; ++r) rot[r] = glm::dvec3(lwc1(OV(0x00166c80u) + 0x10 * r), lwc1(OV(0x00166c84u) + 0x10 * r), lwc1(OV(0x00166c88u) + 0x10 * r));
    glm::dvec4 proj[4];
    for (uint32_t r = 0; r < 4; ++r) {
        const double k = r < 3 ? 1024.0 : 1.0;
        const uint32_t a = OV(0x00166d40u) + 0x10 * r;
        proj[r] = glm::dvec4(lwc1(a) * k, lwc1(a + 4) * k, lwc1(a + 8) * k, lwc1(a + 12) * k);
    }
    const double tx = lwc1(OV(0x0016caf0u)), ty = lwc1(OV(0x0016caf4u)), rx = lwc1(OV(0x0016cc20u)), ry = lwc1(OV(0x0016cc24u));
    const double twx = tx * widen, rwx = std::sqrt(1.0 + twx * twx);  // (patch_cull)
    const double scx = lwc1(OV(0x0016cc00u)) * 0.9375, scy = lwc1(OV(0x0016cc04u)) * 0.9375;
    const double szk = lwc1(OV(0x001607e0u));
    constexpr double m = 0.02;
    for (int32_t i = 0; i <= last && i < 0x4000; ++i) {
        const uint32_t rec = pool + static_cast<uint32_t>(i) * 0x40;
        const int8_t fl = static_cast<int8_t>(lbu(rec + 1));
        if (fl < 0) continue;
        const glm::dvec3 d = glm::dvec3(lwc1(rec + 0x10), lwc1(rec + 0x14), lwc1(rec + 0x18)) - cam;
        if ((fl & 2) == 0) {  // a sprite / line: the centre against the sides, widened by its size
            const glm::dvec3 v = rot[0] * d.x + rot[1] * d.y + rot[2] * d.z;
            const double sx = szk * static_cast<double>(lwc1(rec + 0xc));
            const double ey = ty * v.z - (std::fabs(v.y) - ry * sx);
            if (ey < -m * (std::fabs(ty * v.z) + std::fabs(v.y) + 1e-3)) continue;  // (the y test fails either way)
            const double en = tx * v.z - (std::fabs(v.x) - rx * sx), ew = twx * v.z - (std::fabs(v.x) - rwx * sx);
            const double mx = m * (std::fabs(twx * v.z) + std::fabs(v.x) + 1e-3);
            if (ew >= -mx && !(en > mx)) return true;
        } else {  // a streak: both ends through the clip rows, inside |x|, |y|, |z| <= w; then not both past one side of the screen band
            const glm::dvec3 e = glm::dvec3(lwc1(rec + 0x20), lwc1(rec + 0x24), lwc1(rec + 0x28)) - cam;
            const glm::dvec4 c1 = proj[0] * d.x + proj[1] * d.y + proj[2] * d.z + proj[3], c2 = proj[0] * e.x + proj[1] * e.y + proj[2] * e.z + proj[3];
            bool possible = true, sure = true;
            for (const glm::dvec4& c : {c1, c2}) {
                const double w = c.w, mw = m * (std::fabs(w) + 1e-3);
                if (!(w > -mw)) {  // (behind the eye: out in both)
                    possible = sure = false;
                    break;
                }
                if (std::fabs(c.y) > w + mw || std::fabs(c.z) > w + mw || std::fabs(c.x) > w * widen + mw * widen) possible = false;
                if (std::fabs(c.y) > w - mw || std::fabs(c.z) > w - mw || std::fabs(c.x) > w - mw) sure = false;
                if (std::fabs(c.x * scx) > w - mw || std::fabs(c.y * scy) > w - mw) sure = false;  // (the screen band: kept sure only well inside)
            }
            if (possible && !sure) return true;
        }
    }
    return false;
}

// orig: (host) see mrp_fx.h. The streak test of 0x267c98: both ends through the clip rows 0x166d40 (x 1024) inside |x|, |y| <= w, then
// both ends past one side of the screen (x, y x 0x16cc00 x 0.9375) culls it. In the effects shadow (the sphere test widened by w,
// patch_cull) the clip rows' and the screen scale's x shrunk by w: the same tests over the widened frustum.
void mrp_fx_particles_patch(bool begin) {
    static const bool off = std::getenv("RAC1_MRP_FX_STREAKS") != nullptr && std::atoi(std::getenv("RAC1_MRP_FX_STREAKS")) == 0;  // (testing: the earlier streak-free output)
    if (off || !mrp_lod_in_effects_shadow()) return;
    const float w = mrp_lod_effects_widen();
    if (begin) {
        if (!(w > 1.0f)) return;
        for (uint32_t r = 0; r < 4; ++r) g_saved[r] = lwc1(OV(0x00166d40u) + 0x10 * r);
        g_saved[4] = lwc1(OV(0x0016cc00u));
        for (uint32_t r = 0; r < 4; ++r) swc1(OV(0x00166d40u) + 0x10 * r, g_saved[r] / w);
        swc1(OV(0x0016cc00u), g_saved[4] / w);
        g_patched = true;
    } else if (g_patched) {  // (the shadow's journal puts them back too; the rest of the block sees them as before)
        for (uint32_t r = 0; r < 4; ++r) swc1(OV(0x00166d40u) + 0x10 * r, g_saved[r]);
        swc1(OV(0x0016cc00u), g_saved[4]);
        g_patched = false;
    }
}
#if defined(__WIIU__)
namespace {
// ((2026-12-26) the effects' short way, ports/wiiu/game/wiiu_fx_direct.h) the frame's particles' projection in their program's terms
FxParticleView g_fx_direct_view;
bool g_fx_direct_view_ok = false;
// orig: (host) from `V` (not made: the particles go the long way this frame)
void fx_direct_view_make(const View& V) {
    g_fx_direct_view_ok = false;
    if (!V.ok || V.zscale != 1.0) return;
    FxParticleView& P = g_fx_direct_view;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) P.m[4 * c + r] = static_cast<float>(V.fwd[c][r]);
    P.k = static_cast<float>(V.k);
    for (int i = 0; i < 3; ++i) {
        P.off[i] = static_cast<float>(V.off[i]);
        P.cam[i] = static_cast<float>(V.base[i]);
    }
    for (int i = 0; i < 2; ++i) {  // a step across the screen, the point's depth kept: a move in the world that changes nothing else
        const glm::dvec4 h = V.fwd * glm::dvec4(glm::dvec3(V.inv[i]), 0.0);
        if (!(std::fabs(h.x - (i == 0 ? 1.0 : 0.0)) < 1e-5 && std::fabs(h.y - (i == 1 ? 1.0 : 0.0)) < 1e-5 && std::fabs(h.w) * 4096.0 < 1e-4 * std::fabs(V.k))) return;
        float* const o = i == 0 ? P.ix : P.iy;
        for (int l = 0; l < 3; ++l) o[l] = static_cast<float>(V.inv[i][l] / V.k);
    }
    g_fx_direct_view_ok = true;
}
}  // namespace
#endif

// particles.cpp updates these sprite types by adding the stored
// velocity once per step. No callbacks, random numbers or pool links
// survive prepare. Match against the step's projection before moving
// any vertices. Lines and streaks have different endpoint layouts.
static void capture_sprites(Frame& f) {
    auto& sprites = f.sprites;
    sprites.clear();
    if (!g_frame_extrap) return;
    const auto pool = lwu(OV(0x0016016c));
    const auto last = lw(OV(0x00160174));
    if (!pool || last < 0 || last >= 0x4000 || pool >= ee_ram_size() || (last + 1u) * 64 > ee_ram_size() - pool) return;
    auto vector = [](uint32_t a) { return glm::dvec3(lwc1(a), lwc1(a + 4), lwc1(a + 8)); };
    for (int i = 0; i <= last; ++i) {
        const auto p = pool + i * 64;
        if (lbu(p + 1) & 0x82) continue;
        const unsigned type = lbu(p);
        glm::dvec3 v(0);
        switch (type) {
            case 4: case 0xb: case 0xf: case 0x10: case 0x15: case 0x16: case 0x19:
            case 0x23: case 0x2d: case 0x2e: case 0x2f: case 0x40: case 0x42:
                v = vector(p + 0x20);
                break;
            case 0x17: case 0x1c:
                v = vector(p + 0x30);
                break;
            default: continue;
        }
        const auto c = screen_of(f.views[kMrpFxParticles], vector(p + 16));
        if (glm::dot(v, v) > 0 && glm::dot(v, v) < 16 && std::isfinite(c.z)) sprites.push_back({c, v, type});
    }
    std::sort(sprites.begin(), sprites.end(), [](const auto& a, const auto& b) { return a.centre.z < b.centre.z; });
}

// orig: (host) see mrp_fx.h
bool mrp_fx_chain_ranges(bool active, const std::vector<int>& subs, std::vector<MrpChainInput::Fx>& ranges, std::vector<MrpChainInput::Vu7>& vu7) {
    mrp_particles_fx_capture();  // (the game's rain / snow textures this frame, for the drawing: nothing unless the ambient particles are on)
    ranges.clear();
    vu7.clear();
    Frame& F = g_frame;
    F.notes.clear();
    F.vin.clear();
    F.vu7 = false;
    bool any = !g_real.list.empty() || !g_real.lists.empty();
    for (int k : subs) any = any || (k >= 0 && k < kMrpLodSlots && (!g_shadow[k].list.empty() || !g_shadow[k].lists.empty()));
#if defined(__WIIU__)
    if (!g_mrp_fx || !active || !any) return false;
#else
    if (!g_mrp_fx || !g_world_mrp || !active || !any) return false;
#endif
    if (g_mrp_seas && (g_kinds_mask >> kMrpFxVu7 & 1u) != 0) {  // (VU1 program 7's batches in the draw lists' callbacks)
        // (the tag: the moby class, and above it the list's effect textures' blocks, F.fx_maps' index + 1)
        F.fx_maps.clear();
        auto add_lists = [&](const Notes& N, uint8_t sub) {
            const uint32_t base = static_cast<uint32_t>(F.fx_maps.size());
            F.fx_maps.insert(F.fx_maps.end(), N.fx_maps.begin(), N.fx_maps.end());
            for (const auto& l : N.lists)
                vu7.push_back(MrpChainInput::Vu7{l[0], l[1] - 1, sub, (l[2] & 0xffffu) | (l[3] == 0xffffffffu ? 0u : (base + l[3] + 1) << 16)});
        };
        add_lists(g_real, 0);
        for (size_t i = 0; i < subs.size(); ++i)
            if (subs[i] >= 0 && subs[i] < kMrpLodSlots) add_lists(g_shadow[subs[i]], static_cast<uint8_t>(i + 1));
        // (the ranges must not overlap: a substitute's are its own, sub k)
        std::sort(vu7.begin(), vu7.end(), [](const MrpChainInput::Vu7& a, const MrpChainInput::Vu7& b) { return a.sub != b.sub ? a.sub < b.sub : a.first < b.first; });
        std::vector<MrpChainInput::Vu7> merged;
        for (const auto& r : vu7) {
            if (!merged.empty() && merged.back().sub == r.sub && r.first <= merged.back().last + 1 && r.tag == merged.back().tag)
                merged.back().last = std::max(merged.back().last, r.last);
            else if (!merged.empty() && merged.back().sub == r.sub && r.first <= merged.back().last)  // (overlapping: never seen; the first kept)
                continue;
            else merged.push_back(r);
        }
        vu7.swap(merged);
        const glm::dvec3 cam(static_cast<float>(camera_view().position.x), static_cast<float>(camera_view().position.y), static_cast<float>(camera_view().position.z));
        F.vu7_g = rows_matrix(1024.0) * glm::translate(glm::dmat4(1.0), -cam);
        F.vu7_ginv = glm::inverse(F.vu7_g);
        F.vu7_ge = F.vu7_g;
        const double kf = lwc1(OV(0x0016cc50u));
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 3; ++r) F.vu7_ge[c][r] *= kf;
        F.vu7_geinv = glm::inverse(F.vu7_ge);
        F.vu7 = !vu7.empty();
    }
    // the frame's projections
    F.views.assign(kMrpFxKinds, View{});
    const glm::dvec3 cam(static_cast<float>(camera_view().position.x), static_cast<float>(camera_view().position.y), static_cast<float>(camera_view().position.z));
    const glm::dvec3 off(lwc1(OV(0x0016cbe0u)), lwc1(OV(0x0016cbe4u)), lwc1(OV(0x0016cbe8u)));
    F.views[kMrpFxParticles] = make_view(rows_matrix(1024.0), off, lwc1(OV(0x0016cc50u)), 1.0, cam);
#if defined(__WIIU__)
    fx_direct_view_make(F.views[kMrpFxParticles]);
#endif
    capture_sprites(F);
    F.views[kMrpFxQuad] = make_view(rows_matrix(lwc1(OV(0x00160be8u))), off, lwc1(OV(0x00160bf0u)), 1.0, cam);  // (vf30.z, vf31.x)
    // (0x1fead8: X / Y + 0x8000 / 16, Z x 0x3f7fec57 + 0x16cbe8)
    F.views[kMrpFxSparkles] = make_view(rows_matrix(1024.0), glm::dvec3(2048.0, 2048.0, off.z), lwc1(OV(0x0016cc50u)), static_cast<double>(u2f(0x3f7fec57u)), cam);
    auto add = [&](const Notes& N, uint8_t sub) {
        const uint32_t vu7_base = static_cast<uint32_t>(F.views.size());
        for (const Vu7& v : N.vu7) {
            glm::dmat4 P;
            for (int c = 0; c < 4; ++c) P[c] = glm::dvec4(v.m[4 * c], v.m[4 * c + 1], v.m[4 * c + 2], v.m[4 * c + 3]);
            F.views.push_back(make_view(P, glm::dvec3(v.off[0], v.off[1], v.off[2]), v.k, 1.0, glm::dvec3(0.0)));
        }
        const uint32_t vin_base = static_cast<uint32_t>(F.vin.size());
        F.vin.insert(F.vin.end(), N.vin.begin(), N.vin.end());
        for (const Note& n : N.list) {
            if ((g_kinds_mask >> n.kind & 1u) == 0) continue;
            const uint32_t view = n.kind == kMrpFxPrimList ? vu7_base + static_cast<uint32_t>(n.vu7) : n.kind;
            if (!F.views[view].ok) {
                ++g_st.no_view;
                continue;
            }
            MrpChainInput::Fx r;
            r.first = n.first;
            r.last = n.end - 1;
            r.sub = sub;
            r.kind = n.kind;
            r.id = static_cast<uint32_t>(F.notes.size());
            ranges.push_back(r);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            F.notes.push_back(FrameNote{n.kind, view, vin_base + n.vin, n.vn, n.q0, n.q1});
#else
            F.notes.push_back(FrameNote{n.kind, view, vin_base + n.vin, n.vn});
#endif
            ++g_st.notes[n.kind];
        }
    };
    add(g_real, 0);
    bool fx_sub = false;
    for (size_t i = 0; i < subs.size(); ++i) {
        if (subs[i] < 0 || subs[i] >= kMrpLodSlots) continue;
        add(g_shadow[subs[i]], static_cast<uint8_t>(i + 1));
        fx_sub = fx_sub || subs[i] == kMrpLodSlotEffects;
    }
    F.slots = fx_sub ? g_slots_shadow : g_slots_real;
    F.cam = cam;
#ifdef RAC1_HAS_NATIVE_WORLD
    // the particles the engine draws from their records: their program not run (RAC1_FX_VU_RUN=1: run all the same). As
    // engine_effects will ask: one pass of them (and its stand-in for a wider view), none hidden for the host's own
    static const bool runs = std::getenv("RAC1_FX_VU_RUN") != nullptr && std::atoi(std::getenv("RAC1_FX_VU_RUN")) != 0;
    if (!runs && mrp_world_lean() && native_world::particles_certain() && (!mrp_lighting_active() || native_world::lights()) && g_ambient_particles == 0 && g_render_shade == 0 &&
        vk::is_active() && !g_env_verify) {
        const auto passes = [&](bool widened) {
            return std::count_if(ranges.begin(), ranges.end(), [&](const MrpChainInput::Fx& r) { return r.kind == kMrpFxParticles && (r.sub != 0) == widened; });
        };
        if (passes(false) <= 1 && passes(true) <= 1)
            for (MrpChainInput::Fx& r : ranges) r.engine = r.kind == kMrpFxParticles;
    }
#endif
    return !ranges.empty() || !vu7.empty();
}

namespace {

// The producers' arithmetic is single precision: their GS Z is a sum at 2^23 (0x16cbe8 = 8388112 on Veldin) where a float's ulp is 1, of
// madd / FTOI4 steps each truncating (ADR 0011), so a kicked Z may stand a few units from the exact value; X / Y within a 1/16 px step.
// VU1 program 7 takes world points (~1e2) through a matrix holding -1024 x the camera (~1e5): its clip coordinates carry a relative error
// of a few 1e-6, i.e. Z up to ~5e-6 of Z - 0x16cbe8 (tens of units for far meshes), X / Y still within the 1/16 px step.
constexpr double kVerifyXy = 0.1;
double verify_ztol(const View& V, double Z) { return 4.0 + 5e-6 * std::fabs(Z - V.off.z); }

// Both triangles of a particle billboard share the same diagonal.
// Its midpoint identifies the original centre to GS rounding accuracy.
// Require a unique match, including depth, to avoid moving neighbours.
const SpriteMotion* sprite_motion(const std::vector<gs::Primitive>& prims, size_t index, const View& view, double ox, double oy) {
    const auto& p = prims[index];
    if (p.type != 3 || p.v[0].z != p.v[1].z || p.v[1].z != p.v[2].z) return nullptr;
    const auto& list = g_frame.sprites;
    const double z = p.v[0].z, tol = verify_ztol(view, z);
    auto it = std::lower_bound(list.begin(), list.end(), z - tol, [](const auto& m, double value) { return m.centre.z < value; });
    if (it == list.end() || it->centre.z > z + tol) return nullptr;
    double longest = -1;
    int edge = 0;
    glm::dvec2 centre(0);
    for (int i = 0; i < 3; ++i) {
        const auto& a = p.v[i];
        const auto& b = p.v[(i + 1) % 3];
        const glm::dvec2 d(a.x - b.x, a.y - b.y);
        if (glm::dot(d, d) > longest) {
            edge = i;
            longest = glm::dot(d, d);
            centre = glm::dvec2(ox + (a.x + b.x) * .5, oy + (a.y + b.y) * .5);
        }
    }
    auto shared = [&](const gs::Primitive& other) {
        if (other.fx != p.fx || other.type != 3 || other.fx_id != p.fx_id) return false;
        auto contains = [&](const auto& a) {
            for (int j = 0; j < 3; ++j) {
                const auto& b = other.v[j];
                if (a.x == b.x && a.y == b.y && a.z == b.z) return true;
            }
            return false;
        };
        return contains(p.v[edge]) && contains(p.v[(edge + 1) % 3]);
    };
    if (!(index && shared(prims[index - 1])) && !(index + 1 < prims.size() && shared(prims[index + 1]))) return nullptr;
    const SpriteMotion* found = nullptr;
    for (; it != list.end() && it->centre.z <= z + tol; ++it) {
        if (glm::length(glm::dvec2(it->centre) - centre) > kVerifyXy) continue;
        if (found) return nullptr;
        found = &*it;
    }
    return found;
}

// orig: (host) testing (RAC1_MRP_FX_VERIFY): a drawn vertex against its producer - at one of its input points projected by the
// producer's formula (kVerifyXy px, verify_ztol), else on its input's surface (the clippers' new vertices: the screen ray through (X, Y) meets
// a triangle of consecutive inputs at the kicked Z), else counted bad
void verify_vertex(const FrameNote& fn, const View& V, double X, double Y, double Z) {
    const int k = fn.kind;
    ++g_st.pv_verts[k];
    const Frame& F = g_frame;
    if (k == kMrpFxSparkles) {  // a corner at its live slot's Z, within 64 px of its centre
        for (const glm::dvec4& s : F.slots) {
            if (s.w == 0.0) continue;
            const glm::dvec3 sc = screen_of(V, glm::dvec3(s));
            if (std::fabs(sc.z - Z) <= verify_ztol(V, Z) && std::fabs(sc.x - X) <= 64.0 && std::fabs(sc.y - Y) <= 64.0) {
                ++g_st.pv_at[k];
                g_st.pv_max_plane[k] = std::max(g_st.pv_max_plane[k], std::fabs(sc.z - Z));
                return;
            }
        }
        ++g_st.pv_bad[k];
        static int shown = 0;
        if (g_env_verify_log && shown++ < 10) {
            std::printf("[mrp-fx] verify sparkle bad: X %.2f Y %.2f Z %.0f;", X, Y, Z);
            for (const glm::dvec4& s : F.slots)
                if (s.w != 0.0) {
                    const glm::dvec3 sc = screen_of(V, glm::dvec3(s));
                    std::printf(" slot (%.2f %.2f %.0f)", sc.x, sc.y, sc.z);
                }
            std::printf("\n");
        }
        return;
    }
    if (fn.vn == 0) {
        ++g_st.pv_bad[k];
        return;
    }
    for (uint32_t i = 0; i < fn.vn; ++i) {
        const glm::dvec3 sc = screen_of(V, F.vin[fn.vin + i]);
        if (std::fabs(sc.x - X) <= kVerifyXy && std::fabs(sc.y - Y) <= kVerifyXy && std::fabs(sc.z - Z) <= verify_ztol(V, Z)) {
            ++g_st.pv_at[k];
            g_st.pv_max_plane[k] = std::max(g_st.pv_max_plane[k], std::fabs(sc.z - Z));
            return;
        }
    }
    // on the surface: the screen ray through (X, Y) against each triangle of consecutive inputs (a quad's two, a strip's)
    const glm::dvec3 p1(world_of(V, X, Y, Z)), p2(world_of(V, X, Y, Z + 4096.0));
    double best = 1e30;
    for (uint32_t i = 0; i + 2 < fn.vn; ++i) {
        const glm::dvec3 &a = F.vin[fn.vin + i], &b = F.vin[fn.vin + i + 1], &c = F.vin[fn.vin + i + 2];
        const glm::dvec3 n = glm::cross(b - a, c - a);
        const double den = glm::dot(p2 - p1, n);
        if (!(std::fabs(den) > 1e-30)) continue;
        const glm::dvec3 h = p1 + (p2 - p1) * (glm::dot(a - p1, n) / den);
        // inside the triangle (barycentric, a little slack for the clipper's rounding)
        const double nn = glm::dot(n, n);
        const double u = glm::dot(glm::cross(c - b, h - b), n) / nn, v = glm::dot(glm::cross(a - c, h - c), n) / nn, w = 1.0 - u - v;
        if (u < -1e-3 || v < -1e-3 || w < -1e-3) continue;
        best = std::min(best, std::fabs(screen_of(V, h).z - Z));
    }
    // (the clipper's vertices: its cut point t = (a - aw) / den and the lerps in float on clip coordinates of the size of Z - 0x16cbe8,
    // ~8M on Veldin: up to ~2e-6 of that more)
    if (best <= verify_ztol(V, Z)) {
        ++g_st.pv_on[k];
        g_st.pv_max_plane[k] = std::max(g_st.pv_max_plane[k], best);
        return;
    }
    // in world space, relative to the distance from the camera: VU1 program 7 multiplies world points (~1e2) by a matrix holding
    // -1024 x the camera (~1e5) in float, so its kicked vertices carry an error of ~1e-5..1e-4 of the distance, more than the screen
    // tolerances above for far, small meshes (the orbs at a distance); the kicked vertex within 2e-4 of the distance of the input's
    // surface (an input point or a triangle of consecutive inputs) passes, counted apart
    {
        const glm::dvec3 w(world_of(V, X, Y, Z));
        double rel = 1e30;
        auto seg = [](const glm::dvec3& p, const glm::dvec3& a, const glm::dvec3& b) {
            const glm::dvec3 d = b - a;
            const double l = glm::dot(d, d);
            const double t = l > 0.0 ? std::clamp(glm::dot(p - a, d) / l, 0.0, 1.0) : 0.0;
            return glm::length(p - (a + d * t));
        };
        for (uint32_t i = 0; i < fn.vn; ++i) {
            const glm::dvec3& a = F.vin[fn.vin + i];
            const double dist = std::max(1e-6, glm::length(a - F.cam));
            double e = glm::length(w - a);
            if (i + 1 < fn.vn) e = std::min(e, seg(w, a, F.vin[fn.vin + i + 1]));
            if (i + 2 < fn.vn) {  // the triangle's interior
                const glm::dvec3 &b = F.vin[fn.vin + i + 1], &c = F.vin[fn.vin + i + 2];
                const glm::dvec3 n = glm::cross(b - a, c - a);
                const double nn = glm::dot(n, n);
                if (nn > 0.0) {
                    const glm::dvec3 h = w - n * (glm::dot(w - a, n) / nn);
                    const double u = glm::dot(glm::cross(c - b, h - b), n) / nn, v = glm::dot(glm::cross(a - c, h - c), n) / nn;
                    if (u >= 0.0 && v >= 0.0 && u + v <= 1.0) e = std::min(e, glm::length(w - h));
                    e = std::min(e, seg(w, b, c));
                }
            }
            rel = std::min(rel, e / dist);
        }
        if (rel <= 2e-4) {
            ++g_st.pv_world[k];
            g_st.pv_max_rel[k] = std::max(g_st.pv_max_rel[k], rel);
            return;
        }
    }
    ++g_st.pv_bad[k];
    static int shown = 0;
    if (g_env_verify_log && shown++ < 20) {
        std::printf("[mrp-fx] verify kind %d bad: X %.3f Y %.3f Z %.0f (nearest surface Z off by %.1f); inputs:", k, X, Y, Z, best);
        for (uint32_t i = 0; i < fn.vn && i < 6; ++i) {
            const glm::dvec3 sc = screen_of(V, F.vin[fn.vin + i]);
            const glm::dvec3 sp = screen_of(F.views[kMrpFxParticles], F.vin[fn.vin + i]);
            std::printf(" (%.4f %.4f %.4f -> %.3f %.3f %.0f | %.3f %.3f %.0f)", F.vin[fn.vin + i].x, F.vin[fn.vin + i].y, F.vin[fn.vin + i].z, sc.x, sc.y, sc.z, sp.x, sp.y, sp.z);
        }
        // the nearest input on the screen
        double bd = 1e30;
        uint32_t bi = 0;
        for (uint32_t i = 0; i < fn.vn; ++i) {
            const glm::dvec3 sc = screen_of(V, F.vin[fn.vin + i]);
            const double d = std::hypot(sc.x - X, sc.y - Y);
            if (d < bd) {
                bd = d;
                bi = i;
            }
        }
        std::printf(" | nearest input %u of %u at %.3f px", bi, fn.vn, bd);
        std::printf("\n");
    }
}

// the frame's work in the primitives' order: a run of the 2D's (gs_draw from..to: mrp_2d), of the MRP's effects' batches, or of
// VU1 program 7's surfaces' batches (kMrpFxVu7)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
enum : int { kStepGs = 0, kStepFx = 1, kStepVu7 = 2, kStepEngine = 3, kStepSurfaces = 4 };  // (the last two: drawn by the engine)
#else
enum : int { kStepGs = 0, kStepFx = 1, kStepVu7 = 2 };
#endif
struct Step {
    int kind = kStepGs;
    size_t from = 0, to = 0;  // primitives (gs) or batches (MRP)
};
std::vector<Step> g_steps;

// orig: (host) the GL state of a primitive's GS state (BKey) and its fragment shader's flags word
void key_and_flags(const gs::DrawState& st, bool lines, BKey& k, uint32_t& flags) {
    const bool tme = field(st.prim, 4, 1) != 0, fge = field(st.prim, 5, 1) != 0;
    const uint32_t ztst = field(st.test, 17, 2);
    k = BKey{};
    k.lines = lines;
    k.blend = field(st.prim, 6, 1) != 0;
    k.alpha = k.blend ? st.alpha : 0;
    // the GS's Cv = (A - B) C + D as dual-source factors: none (0), additive 0x48 (1), alpha 0x44 (2); else the batch's own state (3)
    uint32_t bkind = 3;
    if (!k.blend) bkind = 0;
    else if ((st.alpha & 0xff) == 0x48) bkind = 1;
    else if ((st.alpha & 0xff) == 0x44) bkind = 2;
    if (bkind != 3) {
        k.dual = true;
        k.blend = false;
        k.alpha = 0;
    }
    k.ztest = field(st.test, 16, 1) != 0 && ztst != 1;
    k.ztst = ztst;
    k.zwrite = k.ztest && field(st.zbuf, 32, 1) == 0;
    k.split = k.zwrite && field(st.test, 0, 1) != 0 && field(st.test, 1, 3) != 1 && field(st.test, 12, 2) != 0;
    flags = (tme ? 1u : 0u) | (field(st.tex0, 35, 2) << 1) | (field(st.tex0, 34, 1) << 3) | (field(st.prim, 3, 1) << 4) | ((fge ? 1u : 0u) << 5) |
            (field(st.test, 0, 1) << 6) | (field(st.test, 1, 3) << 7) | (field(st.test, 4, 8) << 10) | (field(st.tex1, 5, 1) << 18) |
            ((field(st.clamp, 0, 2) == 0 ? 1u : 0u) << 19) | ((field(st.clamp, 2, 2) == 0 ? 1u : 0u) << 20) | (field(st.test, 12, 2) << 22) | (bkind << 24);
}

// ---- VU1 program 7's surfaces (kMrpFxVu7) ----------------------------------------------------------------------------

// One vertex of a batch: its world point, S T Q as the batch holds them, the fog's term before its clamp (the screen matrix's w plus
// vf30.w), RGBA; flat: the atlas layer, the texture's size, the flags word, FOGCOL; the fog's clamp
struct V7 {
    float wp[3];
    float stq[3];
    float fogw;
    uint8_t rgba[4];
    uint32_t tex[4];
    float fogc[2];
    uint32_t emis;
    float depth;  // the GS's Z as the replica maps it to the depth buffer, in NDC (x the clip w in the vertex shader)
};
static_assert(sizeof(V7) == 64);
std::vector<V7> g_v7;
std::vector<Batch> g_b7;

struct Vu7Stats {
    uint64_t batches = 0, tris = 0, world = 0, general = 0, no_tex = 0, mip = 0, bad_type = 0, clip_path = 0;
} g_s7;

// the emissive surfaces of kind 4 ("surface", mrp_lighting.h): (the callback's moby class, TEX0's TBP) -> the shader's slot
struct Vu7Emissive {
    uint32_t gen = 0;
    std::unordered_map<uint64_t, uint32_t> slot;
    std::set<uint64_t> seen;  // (RAC1_LIGHTS_TRACE: the surfaces drawn, listed once)
    bool on = false;
    bool still = false;  // (Surface Detail's water drawn still: the emissive surfaces on and Surface Detail not Off)
    // the slots whose material is `water` (their seas drawn still, build_vu7) and the classes that have one
    std::vector<uint8_t> water_slot = std::vector<uint8_t>(kEmissivePreviewSlot + 1, 0);
    std::set<uint32_t> water_cls;
    // (the heights the water has been seen at since the level started (mrp_fx_clear_caches), drawn at the middle - build_vu7: a
    // sea that is not flat, per point (z_key(cls, x, y)). Not emptied with the slots: they are made again whenever
    // the level's list changes, every few seconds on Pokitaru, and the water drawn at the height of that frame then jumped)
    std::mutex z_m;
    std::unordered_map<uint64_t, std::pair<float, float>> z_range;
    // (Reactive Water: each class's tagged seas' layers drawn since the level started, one or several)
    std::mutex layers_m;
    std::unordered_map<uint32_t, std::set<uint64_t>> layers;
} g_e7;
uint64_t e7_key(uint32_t cls, uint32_t tbp) { return static_cast<uint64_t>(cls) << 32 | tbp; }
// orig: (host) the key of a point of a class's sea that is not flat in z_range (its place to a 16th of a unit)
uint64_t z_key(uint32_t cls, float x, float y) {
    const auto q = [](float v) { return static_cast<uint64_t>(static_cast<int64_t>(std::lround(v * 16.0f)) & 0xffffff); };
    return static_cast<uint64_t>(cls) << 48 | q(x) << 24 | q(y);
}
// the debug menu's pick (mrp_fx_surface_pick): the ray asked for, the frame's nearest hit, the last answer; the surfaces the level drew
struct Vu7Pick {
    std::mutex m;
    bool want = false;
    glm::vec3 o{0.0f}, d{0.0f, 0.0f, 1.0f};
    float max_t = 0.0f;
    FxSurfacePick cur, last;  // (this frame's best; the answer)
    std::set<uint64_t> level;  // (the surfaces drawn since the level started: mrp_fx_clear_caches empties it)
} g_p7;
// orig: (host) the table brought up to date (once a frame)
void vu7_emissive_refresh() {
    std::vector<EmissiveSurface> list;
    EmissiveSurface pv;
    bool has_pv = false;
    const uint32_t gen = mrp_emissive_snapshot(list, &pv, &has_pv);
    g_e7.on = mrp_lighting_active() && g_emissive != 0;
    g_e7.still = g_e7.on && g_surface_detail > 0;
    if (gen == g_e7.gen) return;
    g_e7.gen = gen;
    g_e7.slot.clear();
    std::fill(g_e7.water_slot.begin(), g_e7.water_slot.end(), 0);
    g_e7.water_cls.clear();
    for (size_t i = 0; i < list.size() && i < static_cast<size_t>(kEmissiveSlots); ++i)
        if (list[i].kind == 4) {
            g_e7.slot[e7_key(static_cast<uint32_t>(list[i].o_class), static_cast<uint32_t>(list[i].tex))] = static_cast<uint32_t>(i + 1);
            if (list[i].type == MAT_WATER) {
                g_e7.water_slot[i + 1] = 1;
                g_e7.water_cls.insert(static_cast<uint32_t>(list[i].o_class));
            }
        }
    if (has_pv && pv.kind == 4) g_e7.slot[e7_key(static_cast<uint32_t>(pv.o_class), static_cast<uint32_t>(pv.tex))] = static_cast<uint32_t>(kEmissivePreviewSlot);
}

// orig: (host) a texture's average colour (RGBA8, as its texels), for Surface Detail's water drawn opaque where nothing lies under it
// or far away (kV7Fs, sm_material): what the sea is put over there instead of what the game draws behind it. `alpha`: the texture's
// alpha is its blend's (TCC 1): the colour weighted by it - blended over what is under it, the mean of the colour times its alpha is
// what shows, its opaque texels, the light crests, counting more than its see-through ones. Else the plain mean (a texture with no
// alpha, weighted by its alpha of 0, was black: Rilgar's harbour, Daino's playtest of 2026-11-02). Kept per decoded texture
uint32_t tex_average(const gs::TexImage& t, bool alpha) {
#if defined(__WIIU__)  // (thread_local is defined away there: a bare one would be a local of each call)
    static platform::PerThread<std::unordered_map<uint64_t, uint32_t>> cache_per_thread;
    std::unordered_map<uint64_t, uint32_t>& cache = cache_per_thread.get();
#else
    thread_local std::unordered_map<uint64_t, uint32_t> cache;
#endif
    const uint64_t key = t.id << 1 | (alpha ? 1u : 0u);
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    if (cache.size() > 256) cache.clear();
    uint64_t sum[3] = {0, 0, 0}, plain[3] = {0, 0, 0}, sa = 0;
    const size_t n = std::min(t.px.size(), static_cast<size_t>(std::max(t.w, 0)) * static_cast<size_t>(std::max(t.h, 0)));
    for (size_t i = 0; i < n; ++i) {
        const uint32_t a = t.px[i] >> 24;
        sa += a;
        for (int c = 0; c < 3; ++c) {
            const uint32_t v = (t.px[i] >> (8 * c)) & 0xffu;
            sum[c] += v * a;
            plain[c] += v;
        }
    }
    uint32_t avg = 0;
    if (n > 0) {
        const bool w = alpha && sa > 0;
        for (int c = 0; c < 3; ++c) avg |= static_cast<uint32_t>(w ? (sum[c] + sa / 2) / sa : (plain[c] + n / 2) / n) << (8 * c);
        avg |= static_cast<uint32_t>((sa + n / 2) / n) << 24;
    }
    cache[key] = avg;
    return avg;
}

// The program's own vertex (shadows_vu1.cpp, 0x010..): X Y Z = (M p).xyz x Q + vf30.xyz, Q = vf31.w / w, F = clamp(w + vf30.w,
// vf7.x, vf7.y) (FTOI4: its integer part), STQ = (S, T, Q') x Q, the colour as it is. The MRP draws the same strip from the points p
// themselves - in the world when M is the frame's 0x1fc740 matrix (less its Z bias), else taken there through it - with the world's
// projection: the GL clips what the program clipped at the guard band (and the triangles its side test dropped).
// orig: (host) the batch of type-9 primitive `p` into g_v7 / g_b7 (false: not drawn)
// the host's map of the GS's Z onto the depth buffer (render_gs_depth: window depth = a + b Z), for the surfaces' depth
bool g_v7_depth = false;
double g_v7_da = 0.0, g_v7_db = 0.0;
#if defined(__WIIU__)
void wiiu_vu7_check(const MrpChainFrame& gs);
#endif
bool build_vu7(const MrpChainFrame& gs, const gs::Primitive& p) {
    const auto& bs = gs.vu7_batches;
    if (p.fx_id >= bs.size()) return false;
    const gs::Vu7Batch& b = bs[p.fx_id];
    const int type = static_cast<int>(field(b.st.prim, 0, 3));
    if (type != 3 && type != 4 && type != 5) {
        ++g_s7.bad_type;
        return false;
    }
    // the two GS states a batch draws with: its own (the strip), and on the clipping path the fans' (the triangles it clips)
    struct State {
        const gs::DrawState* st = nullptr;
        bool ok = false, fst = false;
        int layer = 0, tw = 1, th = 1;
        BKey k;
        uint32_t flags = 0, emis = 0, avg = 0, fix = 0;
        uint64_t key = 0;
        bool still = false;
    };
    const bool waves = mrp_waves_wants_water();
    auto state = [&](const gs::DrawState& st, const std::shared_ptr<const gs::TexImage>& tex) {
        State S;
        S.st = &st;
        const bool tme = field(st.prim, 4, 1) != 0;
        S.fst = field(st.prim, 8, 1) != 0;
        if (tme) {
            if (tex == nullptr) {
                ++g_s7.no_tex;
                return S;
            }
            S.layer = atlas_layer(*tex);
            if (S.layer < 0) return S;
            S.tw = tex->w;
            S.th = tex->h;
            // (an emissive surface or a material: the callback's class and its effect texture - the index, the texture's block when it
            // is not one -; a line naming the block, as the first ones did, still found by it)
            const uint32_t cls = b.tag & 0xffffu, tbp = field(st.tex0, 0, 14);
            int fx = -1;
            if (const uint32_t mi = b.tag >> 16; mi != 0 && mi - 1 < g_frame.fx_maps.size())
                for (const auto& e : g_frame.fx_maps[mi - 1])
                    if (e.first == tbp) fx = e.second;
            const uint64_t key = e7_key(cls, fx >= 0 ? static_cast<uint32_t>(fx) : tbp);
            S.key = key;
            if (g_e7.on) {
                if (auto it = g_e7.slot.find(key); it != g_e7.slot.end()) S.emis = it->second;
                else if (fx >= 0)
                    if (auto it2 = g_e7.slot.find(e7_key(cls, tbp)); it2 != g_e7.slot.end()) S.emis = it2->second;
            }
            static const bool trace = std::getenv("RAC1_LIGHTS_TRACE") != nullptr;
            if (trace && g_e7.seen.insert(key).second)
                std::printf("[lights] program 7 surface: class %u tex %u (%s, TBP %u, TEX0 %016llx, %d x %d) near %.1f %.1f %.1f, ABE %u ALPHA %02x ZWRITE %u: \"emissive surface %u tex %u\"\n",
                            cls, static_cast<uint32_t>(key & 0xffffffffu), fx >= 0 ? "effect texture" : "not an effect texture: its GS block", tbp,
                            static_cast<unsigned long long>(st.tex0), S.tw, S.th, b.n > 0 ? gs.vu7_verts[b.first].xyz[0] : 0.0f,
                            b.n > 0 ? gs.vu7_verts[b.first].xyz[1] : 0.0f, b.n > 0 ? gs.vu7_verts[b.first].xyz[2] : 0.0f, field(st.prim, 6, 1), static_cast<unsigned>(st.alpha & 0xff),
                            field(st.zbuf, 32, 1) == 0 ? 1u : 0u, cls, static_cast<uint32_t>(key & 0xffffffffu));
        }
        key_and_flags(st, false, S.k, S.flags);
        if (tme && g_e7.still) {
            // (Surface Detail's water: a sea tagged `water`, and the game's other blended layers of its class, untagged - Pokitaru's
            // additive highlights (textures 40 and 41 of class 1111), Novalis's tiles' second layers (40 and 42 of 751) -, drawn still
            // (below). A tagged sea the GS blends with its texture's alpha (0x44: Pokitaru's) also carries that texture's average colour,
            // flag 27 (packed with the layer and the size, kV7Fs): where nothing lies under it, or far away, it is drawn opaque over that
            // colour - not over what the game draws behind the sea: Pokitaru's clear trapezoids where its islands' skirts of sand end)
            const uint32_t cls = static_cast<uint32_t>(S.key >> 32);
            const bool sea = S.emis != 0 && g_e7.water_slot[S.emis] != 0;
            S.still = sea || (S.emis == 0 && field(st.prim, 6, 1) != 0 && g_e7.water_cls.count(cls) != 0);
            if (sea && ((S.flags >> 24) & 3u) == 2u && S.tw <= 256 && S.th <= 256) {
                S.flags |= 1u << 27;
                S.avg = tex_average(*tex, field(st.tex0, 34, 1) != 0);
            }
            if (sea && waves) {
                // (Reactive Water: the waves show on every tagged sea, however the GS blends it. The oceans and the rivers - Rilgar's harbour
                // and canals, Novalis's, Hoven's - are ALPHA 0x64, by a fixed alpha: composed in the shader as the 0x44 ones are, the
                // same picture. Any other blend is left to the GS's state, without waves)
                const bool fixed = S.k.blend && (st.alpha & 0xff) == 0x64;
                if (fixed) {
                    S.k.dual = true;
                    S.k.blend = false;
                    S.k.alpha = 0;
                    S.flags = (S.flags & ~(3u << 24)) | 2u << 24 | 1u << 29;
                    S.fix = static_cast<uint32_t>(field(st.alpha, 32, 8));
                }
                if (((S.flags >> 24) & 3u) != 3u) S.flags |= 1u << 28;
                const std::lock_guard<std::mutex> lg(g_e7.layers_m);
                std::set<uint64_t>& l = g_e7.layers[cls];
                l.insert(S.key);
                if (l.size() > 1) S.flags |= 1u << 30;
            }
        }
        S.ok = true;
        return S;
    };
    const State strip = state(b.st, b.tex);
    const bool clip_path = b.start == 0xe;
    const State fan = clip_path ? state(b.st_fan, b.tex_fan) : State{};
    if (b.mip) ++g_s7.mip;
    glm::dmat4 M, C;
    for (int c = 0; c < 4; ++c) {
        M[c] = glm::dvec4(b.m[4 * c], b.m[4 * c + 1], b.m[4 * c + 2], b.m[4 * c + 3]);
        C[c] = glm::dvec4(b.clip[4 * c], b.clip[4 * c + 1], b.clip[4 * c + 2], b.clip[4 * c + 3]);
    }
    // The point's place on the screen is the matrix's x, y, z times Q = k / w: a matrix and its k scaled together (the w row and k: a
    // callback's own fog density, Kerwan's class 994) draw the same. So the matrices are compared with their x, y, z rows times their k,
    // each scaled by its w row's size: the frame's 0x1fc740 matrix (element by element to the float's precision of its row: its
    // translation's z is ~1e11 on Gaspar, where the Z bias the level's shadow meshes add, 0x15f308 = -0.04, is below a float's step: no
    // bias reaches the GS there either) takes world points; any other is taken back to the world through the frame's.
    glm::dmat4 Me = M;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 3; ++r) Me[c][r] *= static_cast<double>(b.k);
    const glm::dmat4& Ge = g_frame.vu7_ge;
    auto wsize = [](const glm::dmat4& A) { return std::max({std::fabs(A[0][3]), std::fabs(A[1][3]), std::fabs(A[2][3]), std::fabs(A[3][3]), 1e-30}); };
    const double sm = wsize(Me), sg = wsize(Ge);
    bool same = std::isfinite(sm) && b.k != 0.0f;
    for (int r = 0; r < 4 && same; ++r) {
        const double row = std::max({std::fabs(Ge[0][r]), std::fabs(Ge[1][r]), std::fabs(Ge[2][r]), std::fabs(Ge[3][r])}) / sg;
        for (int c = 0; c < 4 && same; ++c)
            if (std::fabs(Me[c][r] / sm - Ge[c][r] / sg) > 1e-5 * std::max(row, 1e-12)) same = false;
    }
    if (!same && std::isfinite(sm) && b.k != 0.0f) {
        // The batch's x, y, z rows are the frame's times one common factor (the callback's Q numerator k against the frame's 0x16cc50 as
        // it stands when the chain is walked: after the camera's zoom or the cave's camera eased a step, they differ by a hair, up to a
        // thousandth, for dozens of frames) and its w row the frame's: the same picture, so its points are the world's. Not "the same"
        // to the 1e-5 per element above, the batch went through the general path's inverse of the frame's matrix, whose z row's
        // ~1e7 translation turns a hair of difference into world points tens of thousands of units away: Gaspar's lava sea torn
        // across the sky and the cave's openings (#144)
        double num = 0.0, den = 0.0, wmax = 0.0, rmax = 0.0;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 3; ++r) {
                num += Me[c][r] / sm * Ge[c][r] / sg;
                den += Ge[c][r] / sg * Ge[c][r] / sg;
            }
        const double f = den > 0.0 ? num / den : 0.0;
        for (int c = 0; c < 4; ++c) wmax = std::max(wmax, std::fabs(Me[c][3] / sm - Ge[c][3] / sg));
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 3; ++r) rmax = std::max(rmax, std::fabs(Me[c][r] / sm - f * Ge[c][r] / sg) / std::max(std::fabs(Ge[c][r] / sg), 1e-3 * std::fabs(Ge[3][r] / sg)));
        same = f > 0.01 && f < 100.0 && wmax < 1e-5 && rmax < 1e-4;
    }
    ++(same ? g_s7.world : g_s7.general);
    ++g_s7.batches;
    ++g_st.by_kind[kMrpFxVu7];  // (the report's "by producer": batches)
    if (clip_path) ++g_s7.clip_path;
    const auto& vin = gs.vu7_verts;
    // (host) a vertex's world point, fog and depth made once per vertex (vu7_pre) instead of once per corner of each triangle using it
    // (a strip's vertex is three corners): the same doubles. RAC1_PERF_VU7=0: made per corner, as before
    static const bool pre_on = std::getenv("RAC1_PERF_VU7") == nullptr || std::atoi(std::getenv("RAC1_PERF_VU7")) != 0;
    struct Pre {
        double cw = 0, Z = 0;  // the clip w, the GS depth's Z
        float wp[3] = {};
    };
#if defined(__WIIU__)  // (thread_local is defined away there: a bare one would be a local of each call)
    static platform::PerThread<std::vector<Pre>> pre_per_thread;
    std::vector<Pre>& pre = pre_per_thread.get();
#else
    thread_local std::vector<Pre> pre;
#endif
    auto vert_pre = [&](uint32_t i, Pre& o) {
        const gs::Vu7Vertex& s = vin[b.first + i];
        const glm::dvec4 pt(s.xyz[0], s.xyz[1], s.xyz[2], 1.0);
        const glm::dvec4 clip = M * pt;
        glm::dvec3 w(pt);
        if (!same) {
            const glm::dvec4 h = g_frame.vu7_geinv * (Me * pt);
            w = std::fabs(h.w) > 1e-30 ? glm::dvec3(h) / h.w : glm::dvec3(pt);
        }
        o.wp[0] = static_cast<float>(w.x);
        o.wp[1] = static_cast<float>(w.y);
        o.wp[2] = static_cast<float>(w.z);
        o.cw = clip.w;
        const double q = static_cast<double>(b.k) / clip.w;
        o.Z = std::floor(clip.z * q + static_cast<double>(b.off[2]));
    };
    if (pre_on) {
        pre.resize(b.n);
        for (uint32_t i = 0; i < b.n; ++i) vert_pre(i, pre[i]);
    }
    // Surface Detail's water drawn without the GS's depth, whose integer steps are a tenth of a unit and more far away: with it the
    // waterline on the shores moved in steps (Daino's "flashing"), as the game moves Pokitaru's and Rilgar's seas up and down half a
    // unit (a sine of 6 seconds) and the rivers' points with its waves. A flat sea (its points at one height) keeps the game's height,
    // with the view's depth: it rises and falls smoothly, and what floats on it - Ratchet, his wake, the rings - stays on it. Another
    // sea is held still point by point, at the middle of the heights the point has been seen at, with the GS's depth of its still
    // points (vert); a point seen over more than a unit keeps the game's height (Novalis's tiles, a waterfall's foot and top). The
    // picture only
    bool still = false, still_flat = false;
#if defined(__WIIU__)  // (thread_local is defined away there: a bare one would be a local of each call)
    static platform::PerThread<std::vector<float>> still_z_per_thread;
    std::vector<float>& still_z = still_z_per_thread.get();
#else
    thread_local std::vector<float> still_z;
#endif
    if (pre_on && b.n > 0 && strip.still) {
        const uint32_t cls = b.tag & 0xffffu;
        const float z0 = pre[0].wp[2];
        bool level = true;
        for (uint32_t i = 0; i < b.n && level; ++i) level = std::isfinite(pre[i].wp[2]) && std::fabs(pre[i].wp[2] - z0) < 1e-3f;
        still_z.resize(b.n);
        if (level) {
            std::fill(still_z.begin(), still_z.end(), z0);
        } else {
            std::lock_guard<std::mutex> lg(g_e7.z_m);
            if (g_e7.z_range.size() > 500000) g_e7.z_range.clear();  // (a sea whose points wander: not kept for ever)
            const auto mid = [](std::pair<float, float>& r, float z) {
                r.first = std::min(r.first, z);
                r.second = std::max(r.second, z);
                return r.second - r.first < 1.0f ? 0.5f * (r.first + r.second) : z;
            };
            for (uint32_t i = 0; i < b.n; ++i) {
                const float z = pre[i].wp[2];
                if (!std::isfinite(z)) {
                    still_z[i] = z;
                    continue;
                }
                const uint64_t k = z_key(cls, pre[i].wp[0], pre[i].wp[1]);
                still_z[i] = mid(g_e7.z_range.try_emplace(k, z, z).first->second, z);
            }
        }
        still = true;
        still_flat = level;
    }
    auto vert = [&](uint32_t i, const State& S, bool gs_z) {
        const gs::Vu7Vertex& s = vin[b.first + i];
        Pre own;
        if (!pre_on) vert_pre(i, own);
        const Pre& P = pre_on ? pre[i] : own;
        V7 v{};
        v.wp[0] = P.wp[0];
        v.wp[1] = P.wp[1];
        v.wp[2] = still ? still_z[i] : P.wp[2];
        if (S.fst) {  // (UV in texels: with FST the GS reads the UV register, not kicked here)
            v.stq[0] = s.st[0] / static_cast<float>(S.tw);
            v.stq[1] = s.st[1] / static_cast<float>(S.th);
            v.stq[2] = 1.0f;
        } else {
            v.stq[0] = s.st[0];
            v.stq[1] = s.st[1];
            v.stq[2] = s.st[2] != 0.0f ? s.st[2] : 1.0f;
        }
        // (the fog per vertex as the program makes it - clamped, its integer part - and interpolated over the screen as the GS does)
        const float fw = std::min(std::max(static_cast<float>(P.cw) + b.off[3], b.fog[0]), b.fog[1]);
        v.fogw = std::isfinite(fw) ? std::floor(fw) : 0.0f;
        for (int l = 0; l < 4; ++l) v.rgba[l] = s.rgba[l];
        if ((S.flags >> 27) & 1u) {  // (Surface Detail's water over its average: the texture's average colour packed with its layer and size, kV7Fs)
            v.tex[0] = static_cast<uint32_t>(S.layer) | (S.avg & 0xffu) << 16 | ((S.avg >> 8) & 0xffu) << 24;
            v.tex[1] = static_cast<uint32_t>(S.tw - 1) | static_cast<uint32_t>(S.th - 1) << 8 | ((S.avg >> 16) & 0xffu) << 16 | (S.avg >> 24) << 24;
        } else {
            v.tex[0] = static_cast<uint32_t>(S.layer);
            v.tex[1] = static_cast<uint32_t>(S.tw) | static_cast<uint32_t>(S.th) << 16;
        }
        v.tex[2] = S.flags;
        v.tex[3] = static_cast<uint32_t>(S.st->fogcol & 0xffffff) | S.fix << 24;
        v.fogc[0] = b.fog[0];
        v.fogc[1] = b.fog[1];
        v.emis = S.emis;
        {  // the depth: the program's Z (its integer part, FTOI4) through the replica's map (render_gs_depth)
            double Z = P.Z;
            if (still && !still_flat && std::isfinite(still_z[i]) && still_z[i] != P.wp[2]) {
                // (the still water, a sea held point by point - a river -: the GS's depth of the still point, so that it meets the
                // shore and the bed where the game's does - with the view's depth the thin film over Novalis's stream bed came through
                // it - without moving with the game's waves)
                const glm::dvec4 c = M * glm::dvec4(s.xyz[0], s.xyz[1], static_cast<double>(s.xyz[2]) + (still_z[i] - P.wp[2]), 1.0);
                Z = std::floor(c.z * (static_cast<double>(b.k) / c.w) + static_cast<double>(b.off[2]));
            }
            // (a flat sea - Pokitaru's, Rilgar's harbour -: the view's depth; the GS's integer steps are a tenth of a unit of
            // height and more far away)
            v.depth = g_v7_depth && gs_z && !still_flat ? static_cast<float>(2.0 * (g_v7_da + g_v7_db * Z) - 1.0) : 2.0f;
        }
        g_v7.push_back(v);
    };
    // (host) the batch's lists in vectors kept by the thread (RAC1_PERF_VU7), not allocated for each batch
#if defined(__WIIU__)  // (thread_local is defined away there: a bare one would be a local of each call)
    static platform::PerThread<std::vector<std::array<uint32_t, 3>>> tris_per_thread;
    std::vector<std::array<uint32_t, 3>>& tris = tris_per_thread.get();
#else
    thread_local std::vector<std::array<uint32_t, 3>> tris;
#endif
    tris.clear();
    if (type == 3) {
        for (uint32_t i = 0; i + 2 < b.n; i += 3) tris.push_back({i, i + 1, i + 2});
    } else {
        for (uint32_t i = 0; i + 2 < b.n; ++i) tris.push_back(type == 4 ? std::array<uint32_t, 3>{i, i + 1, i + 2} : std::array<uint32_t, 3>{0, i + 1, i + 2});
    }
    // Which triangles the GS drew, and how. The program's own decision is taken from its kick (the strip's ADC flags): a triangle it
    // kicked whole is the strip's - unless a point of it lies behind the camera (Q = k / w not of k's sign): the program's near test
    // (z < -w of the clip matrix, whose z row is its w row but for a hair) lets such points through by its rounding, and the GS
    // draws the triangle mirrored through the eye, off the screen - so the MRP leaves it out too (drawn rightly, Gaspar's lava glow
    // covered the lava far away where the PS2 shows none). A triangle it did not kick whole was clipped - drawn as a fan of the fans'
    // state - unless all three points lie past one plane of the guard band (not drawn).
    if (still && strip.emis != 0 && g_e7.water_slot[strip.emis] != 0) {
        // (Water Reflections, mrp_reflect.h: a tagged sea's height - flat, or its mean - and its share of the view, the clip square's
        // area its triangles in front of the eye cover, for the next frame's planar view)
        float m[16];
        mrp_world_view_proj(m);
        double area = 0.0, zsum = 0.0;
        float box[4] = {2.0f, 2.0f, -2.0f, -2.0f};  // (the clip square's rectangle its triangles cover, cut at the eye's plane)
        auto widen = [&](double x, double y) {
            box[0] = std::min(box[0], static_cast<float>(std::clamp(x, -1.5, 1.5)));
            box[1] = std::min(box[1], static_cast<float>(std::clamp(y, -1.5, 1.5)));
            box[2] = std::max(box[2], static_cast<float>(std::clamp(x, -1.5, 1.5)));
            box[3] = std::max(box[3], static_cast<float>(std::clamp(y, -1.5, 1.5)));
        };
        for (const auto& T : tris) {
            glm::dvec2 q[3];
            glm::dvec3 c[3];  // (clip x, y, w)
            int nfront = 0;
            for (int k = 0; k < 3; ++k) {
                const uint32_t i = T[static_cast<size_t>(k)];
                const double x = pre[i].wp[0], y = pre[i].wp[1], z = std::isfinite(still_z[i]) ? still_z[i] : pre[i].wp[2];
                c[k] = glm::dvec3(m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13], m[3] * x + m[7] * y + m[11] * z + m[15]);
                if (c[k].z > 0.1) {
                    q[k] = glm::clamp(glm::dvec2(c[k].x / c[k].z, c[k].y / c[k].z), glm::dvec2(-1.5), glm::dvec2(1.5));
                    ++nfront;
                }
            }
            if (nfront == 0) continue;
            for (int k = 0; k < 3; ++k) {  // (the rectangle: the points in front, and where the edges cross w = 0.1)
                const glm::dvec3 &A = c[k], &B = c[(k + 1) % 3];
                if (A.z > 0.1) widen(A.x / A.z, A.y / A.z);
                if ((A.z > 0.1) != (B.z > 0.1)) {
                    const double t = (0.1 - A.z) / (B.z - A.z);
                    const glm::dvec3 P = A + (B - A) * t;
                    widen(P.x / 0.1, P.y / 0.1);
                }
            }
            if (nfront < 3) continue;  // (the share of the view: the triangles wholly in front, as before)
            area += 0.5 * std::fabs((q[1].x - q[0].x) * (q[2].y - q[0].y) - (q[2].x - q[0].x) * (q[1].y - q[0].y));
        }
        for (uint32_t i = 0; i < b.n; ++i) zsum += std::isfinite(still_z[i]) ? still_z[i] : pre[i].wp[2];
        if (mrp_waves_wants_water()) {  // (Reactive Water, mrp_waves.h: where the water stands, for what moves in it)
            thread_local std::vector<float> xyz;
            xyz.clear();
            for (const auto& T : tris)
                for (const uint32_t i : T) xyz.insert(xyz.end(), {pre[i].wp[0], pre[i].wp[1], std::isfinite(still_z[i]) ? still_z[i] : pre[i].wp[2]});
            mrp_waves_note_water(b.tag & 0xffffu, xyz.data(), tris.size());
        }
        mrp_reflect_note_water(still_flat ? still_z[0] : static_cast<float>(zsum / std::max<uint32_t>(b.n, 1u)), static_cast<float>(area), still_flat, box);
    }
    enum : uint8_t { kNone = 0, kStrip = 1, kFan = 2 };
#if defined(__WIIU__)  // (thread_local is defined away there: a bare one would be a local of each call)
    static platform::PerThread<std::vector<uint8_t>> how_per_thread;
    std::vector<uint8_t>& how = how_per_thread.get();
#else
    thread_local std::vector<uint8_t> how;
#endif
    how.assign(tris.size(), kStrip);
    // A clipped triangle reaching behind the eye or past the GS's Z range has no GS depth there (Q of the wrong sign: its Z is
    // nonsense). Drawn whole for the GPU to clip, with the depth clamp (which turns the near plane's clipping off), it came out in
    // some frames and not others as the camera moved by a hair - OpenGL on radeonsi; Vulkan was right: Pokitaru with the camera at
    // the water, the near sea white with the original lighting, dark with the modern one, the posts under it gone, every few frames.
    // Such a triangle is cut at the view's near plane here (emit) and drawn with the view's own depth (in front of the eye the two
    // depths are the same map)
#if defined(__WIIU__)
#if defined(__WIIU__)  // (thread_local is defined away there: a bare one would be a local of each call)
    static platform::PerThread<std::vector<uint8_t>> gs_z_per_thread;
    std::vector<uint8_t>& gs_z = gs_z_per_thread.get();
#else
    thread_local std::vector<uint8_t> gs_z;
#endif
    gs_z.assign(tris.size(), 1);
    {
#if defined(__WIIU__)  // (thread_local is defined away there: a bare one would be a local of each call)
        static platform::PerThread<std::vector<uint8_t>> flags_per_thread;
        std::vector<uint8_t>& flags = flags_per_thread.get();
        static platform::PerThread<std::vector<uint8_t>> behind_per_thread;
        std::vector<uint8_t>& behind = behind_per_thread.get();
        static platform::PerThread<std::vector<uint8_t>> zbad_per_thread;
        std::vector<uint8_t>& zbad = zbad_per_thread.get();
#else
        thread_local std::vector<uint8_t> flags, behind, zbad;
#endif
#else
    thread_local std::vector<uint8_t> gs_z;
    gs_z.assign(tris.size(), 1);
    {
        thread_local std::vector<uint8_t> flags, behind, zbad;
#endif
        flags.assign(b.n, 0);
        behind.assign(b.n, 0);
        zbad.assign(b.n, 0);
        for (uint32_t i = 0; i < b.n; ++i) {
            const gs::Vu7Vertex& s = vin[b.first + i];
            const glm::dvec4 pt(s.xyz[0], s.xyz[1], s.xyz[2], 1.0);
            const glm::dvec4 c = C * pt;
            const double aw = std::fabs(c.w);
            flags[i] = static_cast<uint8_t>((c.x > aw ? 1 : 0) | (c.x < -aw ? 2 : 0) | (c.y > aw ? 4 : 0) | (c.y < -aw ? 8 : 0) | (c.z < -aw ? 16 : 0));
            // (behind the camera, or past the GS's coordinate range: X, Y are 12.4 fixed point in 16 bits, the program's FTOI4 keeps
            // their low bits, so a point beyond 0..4096 pixels lands elsewhere - a whole triangle of the unclipped path reaching that far,
            // a big one near the camera, is drawn torn across the screen or off it: Gaspar's lava glow near the camera)
            const glm::dvec4 h = M * pt;
            const double q = static_cast<double>(b.k) / h.w;
            const double X = h.x * q + b.off[0], Y = h.y * q + b.off[1], Z = h.z * q + b.off[2];
            behind[i] = !(q > 0.0) || !(X >= 0.0 && X < 4096.0 && Y >= 0.0 && Y < 4096.0) || !(Z >= 0.0 && Z < 16777216.0) ? 1 : 0;
            zbad[i] = !(q > 0.0) || !(Z >= 0.0 && Z < 16777216.0) ? 1 : 0;
        }
        const bool have = b.kicked.size() == b.n && type == 4;
        for (size_t t = 0; t < tris.size(); ++t) {
            const auto& T = tris[t];
            const bool any_out = (flags[T[0]] | flags[T[1]] | flags[T[2]]) != 0;
            const bool all_one = (flags[T[0]] & flags[T[1]] & flags[T[2]]) != 0;
            const bool whole = have ? b.kicked[T[2]] != 0 : !(clip_path && any_out);
            if (whole) how[t] = (behind[T[0]] | behind[T[1]] | behind[T[2]]) != 0 ? kNone : kStrip;
            else how[t] = all_one || !clip_path ? kNone : kFan;
            gs_z[t] = (zbad[T[0]] | zbad[T[1]] | zbad[T[2]]) == 0 ? 1 : 0;
        }
    }
    bool have_vp = false;
    float wrow[4] = {};
    auto emit = [&](const State& S, uint8_t want) {  // (the program kicks the clipped fans as it goes, the strip at its end)
        if (!S.ok) return;
        const size_t at = g_v7.size();
        for (size_t t = 0; t < tris.size(); ++t) {
            if (how[t] != want) continue;
            if (gs_z[t] != 0) {
                for (uint32_t i : tris[t]) vert(i, S, true);
                continue;
            }
            // (no GS depth: the triangle cut at the view's near plane here, its part in front of it drawn with the view's depth)
            if (!have_vp) {
                float m[16];
                mrp_world_view_proj(m);
                for (int k = 0; k < 4; ++k) wrow[k] = m[k * 4 + 3];  // (column-major: the clip w's row)
                have_vp = true;
            }
            V7 in[3];
            for (int k = 0; k < 3; ++k) {
                vert(tris[t][static_cast<size_t>(k)], S, false);
                in[k] = g_v7.back();
                g_v7.pop_back();
            }
            auto dist = [&](const V7& v) { return wrow[0] * v.wp[0] + wrow[1] * v.wp[1] + wrow[2] * v.wp[2] + wrow[3] - kRenderNear * 1.5f; };
            V7 poly[4];
            int np = 0;
            for (int k = 0; k < 3; ++k) {
                const V7 &a = in[k], &c = in[(k + 1) % 3];
                const float da = dist(a), dc = dist(c);
                if (da >= 0.0f) poly[np++] = a;
                if ((da >= 0.0f) != (dc >= 0.0f)) {
                    const float f = da / (da - dc);
                    V7 v = a;
                    for (int l = 0; l < 3; ++l) {
                        v.wp[l] = a.wp[l] + (c.wp[l] - a.wp[l]) * f;
                        v.stq[l] = a.stq[l] + (c.stq[l] - a.stq[l]) * f;
                    }
                    v.fogw = a.fogw + (c.fogw - a.fogw) * f;
                    for (int l = 0; l < 4; ++l)
                        v.rgba[l] = static_cast<uint8_t>(std::lround(static_cast<float>(a.rgba[l]) + (static_cast<float>(c.rgba[l]) - static_cast<float>(a.rgba[l])) * f));
                    poly[np++] = v;
                }
            }
            for (int k = 1; k + 1 < np; ++k) g_v7.insert(g_v7.end(), {poly[0], poly[k], poly[k + 1]});
        }
        const uint32_t n = static_cast<uint32_t>(g_v7.size() - at);
        g_s7.tris += n / 3;
        if (n == 0) return;
        if (S.key != 0) {  // (the debug menu: the surfaces drawn, the ray's nearest triangle - Moeller-Trumbore, either side)
            std::lock_guard<std::mutex> lg(g_p7.m);
            g_p7.level.insert(S.key);
            if (g_p7.want)
                for (size_t q = at; q + 2 < g_v7.size(); q += 3) {
                    const glm::vec3 a(g_v7[q].wp[0], g_v7[q].wp[1], g_v7[q].wp[2]), e1 = glm::vec3(g_v7[q + 1].wp[0], g_v7[q + 1].wp[1], g_v7[q + 1].wp[2]) - a,
                                    e2 = glm::vec3(g_v7[q + 2].wp[0], g_v7[q + 2].wp[1], g_v7[q + 2].wp[2]) - a;
                    const glm::vec3 pv = glm::cross(g_p7.d, e2);
                    const float det = glm::dot(e1, pv);
                    if (std::fabs(det) < 1e-9f) continue;
                    const glm::vec3 tv = g_p7.o - a;
                    const float u = glm::dot(tv, pv) / det;
                    if (u < 0.0f || u > 1.0f) continue;
                    const glm::vec3 qv = glm::cross(tv, e1);
                    const float v = glm::dot(g_p7.d, qv) / det;
                    if (v < 0.0f || u + v > 1.0f) continue;
                    const float t = glm::dot(e2, qv) / det;
                    if (t <= 0.0f || t > g_p7.max_t || (g_p7.cur.hit && t >= g_p7.cur.t)) continue;
                    FxSurfacePick& c = g_p7.cur;
                    c.hit = true;
                    c.t = t;
                    c.o_class = static_cast<int>(S.key >> 32);
                    c.tex = static_cast<int>(S.key & 0xffffffffu);
                    const glm::vec3 nn = glm::cross(e1, e2);
                    const float l = glm::length(nn);
                    for (int k = 0; k < 3; ++k) c.normal[k] = l > 0.0f ? nn[k] / l : (k == 2 ? 1.0f : 0.0f);
                }
        }
        if (g_b7.empty() || g_b7.back().count == 0) {
            if (g_b7.empty()) g_b7.push_back(Batch{});
            g_b7.back().key = S.k;
            g_b7.back().first = static_cast<uint32_t>(at);
        } else if (!(g_b7.back().key == S.k)) {
            g_b7.push_back(Batch{S.k, static_cast<uint32_t>(at), 0});
        }
        g_b7.back().count += n;
    };
    if (clip_path) emit(fan, kFan);
    emit(strip, kStrip);
    return true;
}

const char* kV7Vs = R"(#version 460 core
layout(location = 0) in vec3 aWorld;
layout(location = 1) in vec3 aStq;
layout(location = 2) in float aFogW;
layout(location = 3) in uvec4 aRgba;
layout(location = 4) in uvec4 aTex;
layout(location = 5) in vec2 aFogC;
layout(location = 6) in uint aEmis;
layout(location = 7) in float aDepth;
uniform mat4 uVP;
)" RAC1_SHADOW_VS R"(
smooth out vec3 vStq;
noperspective out vec4 vColor;
flat out vec4 vFlat;
noperspective out float vFogW;
flat out vec2 vFogC;
flat out uvec4 vTex;
flat out uint vEmis;
void main() {
    gl_Position = sh_clip(uVP * vec4(aWorld, 1.0));
    // the depth the GS gave it (its Z through the replica's map, linear on the screen as the GS's): the surfaces meet the world as
    // in the original (a lava glow lying on the ground hidden by it far away, as the GS's Z steps decided)
    if (aDepth < 1.5) gl_Position.z = aDepth * gl_Position.w;
    vStq = aStq;
    vColor = vec4(aRgba) / 255.0;
    vFlat = vColor;
    vFogW = aFogW;
    vFogC = aFogC;
    vTex = aTex;
    vEmis = aEmis;
}
)";

// the effects' fragment shader (the GS's texture lookup, texture function, fog, alpha test, blending) with the program's fog - its
// clamp per pixel - and, with the modern lighting, the sun's shadows, the point lights and the emissive surfaces
const std::string kV7FsText = R"(#version 460 core
#define SH_SPLIT 1
#define RAC_LOOK_WAVES 1
smooth in vec3 vStq;
noperspective in vec4 vColor;
flat in vec4 vFlat;
noperspective in float vFogW;
flat in vec2 vFogC;
flat in uvec4 vTex;
flat in uint vEmis;
uniform sampler2DArray uAtlas;
uniform int uShade;
uniform int uPass;
)" + mrp_shadow_fs() + R"(
layout(location = 0, index = 0) out vec4 FragColor;
layout(location = 0, index = 1) out vec4 FragFactor;
ivec2 wrapc(ivec2 c, ivec2 sz, bool rs, bool rt) {
    c.x = rs ? ((c.x % sz.x) + sz.x) % sz.x : clamp(c.x, 0, sz.x - 1);
    c.y = rt ? ((c.y % sz.y) + sz.y) % sz.y : clamp(c.y, 0, sz.y - 1);
    return c;
}
void main() {
    sh_prepare();
    uint fl = vTex.z;
    bool tme = (fl & 1u) != 0u, iip = ((fl >> 4) & 1u) != 0u, fge = ((fl >> 5) & 1u) != 0u, ate = ((fl >> 6) & 1u) != 0u;
    uint tfx = (fl >> 1) & 3u, tcc = (fl >> 3) & 1u, atst = (fl >> 7) & 7u, aref = (fl >> 10) & 0xffu, afail = (fl >> 22) & 3u;
    bool lin = ((fl >> 18) & 1u) != 0u, rs = ((fl >> 19) & 1u) != 0u, rt = ((fl >> 20) & 1u) != 0u;
    vec4 c = iip ? vColor : vFlat;
    vec3 c_game = c.rgb;
    // (the modern lighting: the sun's share of the surface's colour - taken as 55 %, our choice: the game's colour holds no light term
    // to take apart - hidden where the shadow maps say so, and the point lights added; nothing with the original lighting)
    c.rgb = sh_points(sh_apply_split(c.rgb, c.rgb * 0.45));
    vec4 o = c;
    // (flag 27: Surface Detail's water put over its texture's average colour where it stands for what lies under it - the average and
    // the texture's size packed with the layer; dav the change of the colour with the average for the texel)
    bool wat = ((fl >> 27) & 1u) != 0u;
    vec3 dav = vec3(0.0);
    if (tme) {
        ivec2 sz = wat ? ivec2(int(vTex.y & 0xffu) + 1, int((vTex.y >> 8) & 0xffu) + 1) : ivec2(int(vTex.y & 0xffffu), int(vTex.y >> 16));
        vec2 uv = sh_mat_uv(vStq.xy / vStq.z, vEmis) * vec2(sz);  // (lava, mud, quicksand: the materials' slow flow)
        int layer = wat ? int(vTex.x & 0xffffu) : int(vTex.x);
        vec4 t;
        if (lin) {
            vec2 p = uv - 0.5;
            ivec2 i0 = ivec2(floor(p));
            vec2 f = p - vec2(i0);
            vec4 t00 = texelFetch(uAtlas, ivec3(wrapc(i0, sz, rs, rt), layer), 0);
            vec4 t10 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(1, 0), sz, rs, rt), layer), 0);
            vec4 t01 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(0, 1), sz, rs, rt), layer), 0);
            vec4 t11 = texelFetch(uAtlas, ivec3(wrapc(i0 + ivec2(1, 1), sz, rs, rt), layer), 0);
            t = mix(mix(t00, t10, f.x), mix(t01, t11, f.x), f.y);
        } else {
            t = texelFetch(uAtlas, ivec3(wrapc(ivec2(floor(uv)), sz, rs, rt), layer), 0);
        }
        if (tfx == 0u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = tcc != 0u ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (tfx == 1u) { o.rgb = t.rgb; o.a = tcc != 0u ? t.a : c.a; }
        else if (tfx == 2u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a : c.a; }
        o.rgb = sh_emissive(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, vEmis);
        o.rgb = sh_material(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, tfx == 1u ? vec3(1.0) : c.rgb * (255.0 / 128.0), vEmis);
        if (wat) dav = (vec3(float((vTex.x >> 16) & 0xffu), float(vTex.x >> 24), float((vTex.y >> 16) & 0xffu)) / 255.0 - t.rgb) * (tfx == 1u ? vec3(1.0) : c.rgb * (255.0 / 128.0));
        if (uShade == 2) o.rgb = t.rgb;
    }
    if (uShade == 1) o.rgb = c.rgb;
    o = clamp(o, 0.0, 1.0);
    if (fge) {  // F: the integer part of clamp(w + vf30.w, vf7.x, vf7.y), its low byte (FTOI4, XYZF2's F)
        uint fc = vTex.w;
        vec3 fogcol = vec3(float(fc & 0xffu), float((fc >> 8) & 0xffu), float((fc >> 16) & 0xffu)) / 255.0;
        float fw = min(max(vFogW, vFogC.x), vFogC.y);
        float f = float(uint(max(fw, 0.0)) & 0xffu) / 255.0;
        o.rgb = o.rgb * f + fogcol * (1.0 - f);
        dav *= f;
    }
    float a = o.a * 255.0;
    if (ate) {
        bool pass = true;
        if (atst == 0u) pass = false;
        else if (atst == 2u) pass = a < float(aref);
        else if (atst == 3u) pass = a <= float(aref);
        else if (atst == 4u) pass = abs(a - float(aref)) < 0.5;
        else if (atst == 5u) pass = a >= float(aref);
        else if (atst == 6u) pass = a > float(aref);
        else if (atst == 7u) pass = abs(a - float(aref)) >= 0.5;
        if (!pass && uPass == 0 && (afail == 0u || afail == 2u)) discard;
        if (!pass && uPass == 1 && afail != 2u) discard;
    }
    float as = min(o.a * (255.0 / 128.0), 1.0), aw = as;
    uint bk = (fl >> 24) & 3u;
    // (Reactive Water, mrp_waves.h: flag 28 a sea that shows the waves, 29 one the GS blends by a fixed alpha - FOGCOL's top byte - and
    // not its texture's, 30 one of its class's several layers)
    bool wave = ((fl >> 28) & 1u) != 0u, fixa = ((fl >> 29) & 1u) != 0u;
    if (fixa) as = min(float(vTex.w >> 24) / 128.0, 1.0);
    if (wave && ((fl >> 30) & 1u) != 0u) wv_layer();
    if (bk == 1u || bk == 2u) {
        vec3 pm = o.rgb * as;
        if (bk == 2u && wat && sm_w_open > 0.0) {  /* (Surface Detail's water standing for what lies under it: over its own average) */
            pm += clamp(o.rgb + dav, 0.0, 1.0) * ((1.0 - as) * sm_w_open);
            as += (1.0 - as) * sm_w_open;
        }
        float whole = 1.0;
        if (wave && bk == 2u) wv_over(pm, as);  /* (what lies under less at a flat angle, and bent; the waves' own light) */
        else if (wave) wv_over(pm, whole);      /* (added to the picture: the light alone) */
        FragColor = vec4(pm, fixa ? aw : as);
        FragFactor = vec4(bk == 1u ? 1.0 : 1.0 - as);
    } else {
        float whole = 1.0;
        if (wave) wv_over(o.rgb, whole);
        FragColor = vec4(o.rgb, as);
        FragFactor = vec4(0.0);
    }
}
)";
const char* const kV7Fs = kV7FsText.c_str();

GLuint g7_prog = 0, g7_vao = 0, g7_vbo = 0;
GLint g7_loc_vp = -1, g7_loc_atlas = -1, g7_loc_shade = -1, g7_loc_pass = -1;
ShadowLocs g7_sh;
bool g7_failed = false;

// orig: (host) the surfaces' GL program and vertex array (false: not made)
bool init_gl_vu7() {
    if (g7_prog != 0) return true;
    if (g7_failed) return false;
    const GLuint vs = compile(GL_VERTEX_SHADER, kV7Vs), fs = compile(GL_FRAGMENT_SHADER, kV7Fs);
    g7_prog = glCreateProgram();
    glAttachShader(g7_prog, vs);
    glAttachShader(g7_prog, fs);
    glLinkProgram(g7_prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(g7_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(g7_prog, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrp-fx] program 7 surfaces: link: %s\n", log);
        glDeleteProgram(g7_prog);
        g7_prog = 0;
        g7_failed = true;
        return false;
    }
    g7_loc_vp = glGetUniformLocation(g7_prog, "uVP");
    g7_loc_atlas = glGetUniformLocation(g7_prog, "uAtlas");
    g7_loc_shade = glGetUniformLocation(g7_prog, "uShade");
    g7_loc_pass = glGetUniformLocation(g7_prog, "uPass");
    g7_sh = mrp_lighting_locs(g7_prog);
    glGenVertexArrays(1, &g7_vao);
    glGenBuffers(1, &g7_vbo);
    rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &g7_vbo, "MRP program 7 surfaces");
    glBindVertexArray(g7_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g7_vbo);
    const GLsizei S = sizeof(V7);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(V7, wp)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(V7, stq)));
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(V7, fogw)));
    glVertexAttribIPointer(3, 4, GL_UNSIGNED_BYTE, S, reinterpret_cast<void*>(offsetof(V7, rgba)));
    glVertexAttribIPointer(4, 4, GL_UNSIGNED_INT, S, reinterpret_cast<void*>(offsetof(V7, tex)));
    glVertexAttribPointer(5, 2, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(V7, fogc)));
    glVertexAttribIPointer(6, 1, GL_UNSIGNED_INT, S, reinterpret_cast<void*>(offsetof(V7, emis)));
    glVertexAttribPointer(7, 1, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(V7, depth)));
    for (GLuint a = 0; a < 8; ++a) glEnableVertexAttribArray(a);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

struct V7VkPush {
    float uVP[16];
    int32_t uShade;
    int32_t uPass;
    int32_t uRtMode;  // (RAC1_RT: the ray-traced variant's mode, mrp_rt.h)
    int32_t _pad;
};
static_assert(sizeof(V7VkPush) == 80);
VkShaderModule g7_vk_vs = VK_NULL_HANDLE, g7_vk_fs = VK_NULL_HANDLE;
VkPipelineLayout g7_vk_layout = VK_NULL_HANDLE;
// (RAC1_RT, testing: the ray-traced variant - its fragment shader, its layout with set 2 the top level, mrp_rt.h)
VkShaderModule g7_vk_fs_rt = VK_NULL_HANDLE, g7_vk_fs_rt_half = VK_NULL_HANDLE, g7_vk_fs_rt_up = VK_NULL_HANDLE;  // (the half-resolution trace's: early depth tests; the seas reading it)
VkPipelineLayout g7_vk_layout_rt = VK_NULL_HANDLE;

void shutdown_vk_vu7() {
    vk_fx_pipes_destroy();
    VkDevice dev = vk::device();
    if (dev != VK_NULL_HANDLE) {
        if (g7_vk_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(dev, g7_vk_layout, nullptr);
        if (g7_vk_layout_rt != VK_NULL_HANDLE) vkDestroyPipelineLayout(dev, g7_vk_layout_rt, nullptr);
        if (g7_vk_vs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g7_vk_vs, nullptr);
        if (g7_vk_fs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g7_vk_fs, nullptr);
        if (g7_vk_fs_rt != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g7_vk_fs_rt, nullptr);
        if (g7_vk_fs_rt_half != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g7_vk_fs_rt_half, nullptr);
        if (g7_vk_fs_rt_up != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g7_vk_fs_rt_up, nullptr);
    }
    g7_vk_layout = g7_vk_layout_rt = VK_NULL_HANDLE;
    g7_vk_vs = g7_vk_fs = g7_vk_fs_rt = g7_vk_fs_rt_half = g7_vk_fs_rt_up = VK_NULL_HANDLE;
}

// orig: (host) the surfaces' Vulkan shaders and pipeline layout (set 0 the effects' atlas, set 1 the lighting's)
bool init_vk_vu7() {
    if (g7_vk_layout != VK_NULL_HANDLE) return true;
    if (!init_vk()) return false;
    VkDevice dev = vk::device();
    g7_vk_vs = vk::create_shader_module(vk::shaders::kMrpVu7Vs, sizeof(vk::shaders::kMrpVu7Vs));
    g7_vk_fs = vk::create_shader_module(vk::shaders::kMrpVu7Fs, sizeof(vk::shaders::kMrpVu7Fs));
    if (g7_vk_vs == VK_NULL_HANDLE || g7_vk_fs == VK_NULL_HANDLE) return false;
    VkDescriptorSetLayout sets[2] = {g_vk_set_layout, reinterpret_cast<VkDescriptorSetLayout>(mrp_lighting_vk_set_layout())};
    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(V7VkPush);
    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 2;
    plci.pSetLayouts = sets;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(dev, &plci, nullptr, &g7_vk_layout) != VK_SUCCESS) return false;
    if (mrp_rt_supported()) {  // (Water Reflections (RT): the ray-traced variant, set 2 the top level)
        VkDescriptorSetLayout sets_rt[3] = {sets[0], sets[1], reinterpret_cast<VkDescriptorSetLayout>(mrp_rt_vk_set_layout())};
        g7_vk_fs_rt = vk::create_shader_module(vk::shaders::kMrpVu7FsRt, sizeof(vk::shaders::kMrpVu7FsRt));
        g7_vk_fs_rt_half = vk::create_shader_module(vk::shaders::kMrpVu7FsRtHalf, sizeof(vk::shaders::kMrpVu7FsRtHalf));
        g7_vk_fs_rt_up = vk::create_shader_module(vk::shaders::kMrpVu7FsRtUp, sizeof(vk::shaders::kMrpVu7FsRtUp));
        plci.setLayoutCount = 3;
        plci.pSetLayouts = sets_rt;
        if (g7_vk_fs_rt == VK_NULL_HANDLE || sets_rt[2] == VK_NULL_HANDLE || vkCreatePipelineLayout(dev, &plci, nullptr, &g7_vk_layout_rt) != VK_SUCCESS)
            g7_vk_layout_rt = VK_NULL_HANDLE;
    }
    vk::register_shutdown_callback(shutdown_vk_vu7);
    return true;
}

// orig: (host) the batches [from, to) of `bs` drawn with the bound GL program and vertex array (the GS state as GL state: blending,
// the depth test and writes, the alpha test's split passes; `loc_pass` the program's uPass)
void gl_draw_batches(const std::vector<Batch>& bs, size_t from, size_t to, GLint loc_pass) {
    bool have = false;
    BKey cur;
    for (size_t bi = from; bi < to; ++bi) {
        const Batch& b = bs[bi];
        if (b.count == 0) continue;
        const BKey& k = b.key;
        if (!have || k.blend != cur.blend || k.alpha != cur.alpha || k.dual != cur.dual) {
            if (k.dual) {
                glEnable(GL_BLEND);
                glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
                glBlendFuncSeparate(GL_ONE, GL_SRC1_COLOR, GL_ONE, GL_ZERO);  // (the alpha written is the source's, as gs::blend_state)
            } else {
                gs::DrawState ds{};
                ds.prim = k.blend ? (1ull << 6) : 0;
                ds.alpha = k.alpha;
                gs::blend_state(ds);
            }
        }
        if (!have || k.ztest != cur.ztest || k.ztst != cur.ztst) {
            if (k.ztest) {  // the GS's GEQUAL / GREATER on the host's depth: LEQUAL / LESS
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(k.ztst == 0 ? GL_NEVER : k.ztst == 2 ? GL_LEQUAL : GL_LESS);
            } else {
                glDisable(GL_DEPTH_TEST);
            }
        }
        glDepthMask(k.zwrite ? GL_TRUE : GL_FALSE);
        if (k.split) {  // the Z of the pixels the GS writes it for first, then the colour against it with LEQUAL
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glUniform1i(loc_pass, 1);
            glDrawArrays(k.lines ? GL_LINES : GL_TRIANGLES, static_cast<GLint>(b.first), static_cast<GLsizei>(b.count));
            glUniform1i(loc_pass, 0);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDepthMask(GL_FALSE);
            if (k.ztst != 0) glDepthFunc(GL_LEQUAL);
            ++g_st.draws;
        }
        glDrawArrays(k.lines ? GL_LINES : GL_TRIANGLES, static_cast<GLint>(b.first), static_cast<GLsizei>(b.count));
        if (k.split) {
            glDepthMask(GL_TRUE);
            glDepthFunc(k.ztst == 0 ? GL_NEVER : k.ztst == 2 ? GL_LEQUAL : GL_LESS);
        }
        ++g_st.draws;
        ++g_st.batches;
        cur = k;
        have = true;
    }
}

// orig: (host) the batches [from, to) of `bs` drawn on Vulkan: `base` the pipeline (shaders, layout, vertex input), `push` the push
// constants of `push_size` bytes whose int at `pass_at` is uPass
void vk_draw_batches(const std::vector<Batch>& bs, size_t from, size_t to, const vk::GraphicsPipelineDesc& base, VkPipelineLayout layout, void* push,
                     uint32_t push_size, size_t pass_at, int trace) {
    VkCommandBuffer cb = vk::cmd();
    auto set_pass = [&](int32_t v) {
        std::memcpy(static_cast<uint8_t*>(push) + pass_at, &v, 4);
        vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, push_size, push);
    };
    for (size_t bi = from; bi < to; ++bi) {
        const Batch& b = bs[bi];
        if (b.count == 0) continue;
        const BKey& k = b.key;
        vk::GraphicsPipelineDesc desc = base;
        desc.topology = k.lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        float fix = 0.0f;
        if (k.dual) {
            desc.blend_enable = true;
            desc.src_color_blend = VK_BLEND_FACTOR_ONE;
            desc.dst_color_blend = VK_BLEND_FACTOR_SRC1_COLOR;
            desc.color_blend_op = VK_BLEND_OP_ADD;
            desc.src_alpha_blend = VK_BLEND_FACTOR_ONE;
            desc.dst_alpha_blend = VK_BLEND_FACTOR_ZERO;
            desc.alpha_blend_op = VK_BLEND_OP_ADD;
        } else {
            gs::DrawState ds_blend{};
            ds_blend.prim = k.blend ? (1ull << 6) : 0;
            ds_blend.alpha = k.alpha;
            gs::vk_blend_state(ds_blend, false, desc, fix);
        }
        const float bc[4] = {0.0f, 0.0f, 0.0f, fix};
        vkCmdSetBlendConstants(cb, bc);
        if (trace != 0) {  // (RAC1_RT's half-resolution trace: 1 its depth pass - the seas' nearest surface -, 2 that surface traced; no
                           // blending, the GS's tests left out)
            desc.blend_enable = false;
            desc.depth_test = true;
            desc.depth_compare = trace == 1 ? VK_COMPARE_OP_LESS : VK_COMPARE_OP_EQUAL;
            desc.depth_write = trace == 1;
            desc.color_write_mask = trace == 1 ? 0 : VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_fx_pipeline(desc));
            set_pass(0);
            vkCmdDraw(cb, b.count, 1, b.first, 0);
            ++g_st.draws;
            continue;
        }
        desc.depth_test = k.ztest;
        desc.depth_compare = k.ztst == 0 ? VK_COMPARE_OP_NEVER : k.ztst == 2 ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS;
        if (k.split) {
            desc.depth_write = true;
            desc.color_write_mask = 0;
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_fx_pipeline(desc));
            set_pass(1);
            vkCmdDraw(cb, b.count, 1, b.first, 0);
            ++g_st.draws;
            desc.depth_write = false;
            desc.color_write_mask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            if (k.ztst != 0) desc.depth_compare = VK_COMPARE_OP_LESS_OR_EQUAL;
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_fx_pipeline(desc));
            set_pass(0);
            vkCmdDraw(cb, b.count, 1, b.first, 0);
        } else {
            desc.depth_write = k.zwrite;
            desc.color_write_mask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_fx_pipeline(desc));
            set_pass(0);
            vkCmdDraw(cb, b.count, 1, b.first, 0);
        }
        ++g_st.draws;
        ++g_st.batches;
    }
}

}  // namespace

// orig: (host) see mrp_fx.h
size_t mrp_fx_clear_caches() {
    {
        std::lock_guard<std::mutex> lg(g_p7.m);
        g_p7.level.clear();
    }
    {
        std::lock_guard<std::mutex> lg(g_e7.z_m);
        g_e7.z_range.clear();
    }
    mrp_reflect_level_reset();  // (Water Reflections: the cube map made again)
    mrp_waves_level_reset();    // (Reactive Water: flat)
    {
        const std::lock_guard<std::mutex> lg(g_e7.layers_m);
        g_e7.layers.clear();
    }
    const size_t n = static_cast<size_t>(g_atlas.used + g_vk_atlas.used);
    if (g_atlas.tex != 0) glDeleteTextures(1, &g_atlas.tex);
    g_atlas = Atlas{};
    vk::destroy_image(g_vk_atlas_img);  // (destroyed once the frames that drew with it are done)
    g_vk_atlas = Atlas{};
    return n;
}

// orig: (host) see mrp_fx.h
void mrp_fx_surface_pick(const float o[3], const float d[3], float max_t) {
    std::lock_guard<std::mutex> lg(g_p7.m);
    const glm::vec3 no(o[0], o[1], o[2]), nd(d[0], d[1], d[2]);
    if (glm::length(no - g_p7.o) > 0.25f || glm::length(nd - g_p7.d) > 0.01f || (max_t > 0.0f) != g_p7.want) {  // (a new ray, not the same one a little moved: no answer yet)
        const uint32_t seq = g_p7.last.seq;
        g_p7.last = FxSurfacePick{};
        g_p7.last.seq = seq;
    }
    g_p7.want = max_t > 0.0f;
    g_p7.o = glm::vec3(o[0], o[1], o[2]);
    g_p7.d = glm::vec3(d[0], d[1], d[2]);
    g_p7.max_t = max_t;
}
// orig: (host) see mrp_fx.h
FxSurfacePick mrp_fx_surface_pick_result() {
    std::lock_guard<std::mutex> lg(g_p7.m);
    return g_p7.last;
}
// orig: (host) see mrp_fx.h
std::vector<std::pair<int, int>> mrp_fx_surfaces_seen() {
    std::lock_guard<std::mutex> lg(g_p7.m);
    std::vector<std::pair<int, int>> out;
    for (uint64_t k : g_p7.level) out.emplace_back(static_cast<int>(k >> 32), static_cast<int>(k & 0xffffffffu));
    return out;
}

namespace {
// mrp_fx_draw's pass: 0 everything, 1 only program 7's surfaces that write Z (mrp_fx_draw_surfaces), 2 everything but those
int g_pass = 0;
// a program-7 batch's primitive (type 9) whose surface writes Z: the levels' seas, lava, sand (drawn before the ambient particles)
bool z_surface(const gs::Primitive& p) { return p.type == 9 && field(p.st.test, 16, 1) != 0 && field(p.st.zbuf, 32, 1) == 0; }
#ifdef RAC1_HAS_NATIVE_WORLD
// What of the frame's effects can be the engine's to draw (src/native/world_adapter.h)
struct EngineEffects {
    bool any = false, particles = false;
};
// orig: (host) `plain`: a picture the engine can draw. Not its to draw: particles of two passes, or some hidden (our rain and snow for them)
EngineEffects engine_effects(const std::vector<gs::Primitive>& prims, size_t from, size_t to, bool plain) {
    EngineEffects e;
    if (!plain || g_pass == 1 || !vk::is_active() || !native_world::drawing() || (mrp_lighting_active() && !native_world::lights())) return e;
    e.any = true;
    const gs::Primitive* first = nullptr;
    for (size_t pi = from; pi < to; ++pi) {
        const gs::Primitive& p = prims[pi];
        if (p.fx != kMrpFxParticles || p.sub == 2 || p.fx_id >= g_frame.notes.size() || (p.type != 3 && p.type != 6 && p.type != 1 && p.type != 10)) continue;
        if (first == nullptr) first = &p;
        else if (p.fx_id != first->fx_id || p.sub != first->sub) return e;
        if (g_ambient_particles > 0 && mrp_particles_hide_fx(kMrpFxParticles, p.st.tex0, p.type)) return e;
    }
    e.particles = true;
    return e;
}
// orig: (host) the steps drawn as triangles in the world given to the engine, those whose states it has (src/native/world_adapter.h)
template <class Vertex>
void give_surfaces(Step& step, const std::vector<Batch>& batches, const std::vector<Vertex>& from) {
    static std::vector<native_world::SurfacePoint> points;
    static std::vector<native_world::SurfaceRun> runs;
    points.clear(), runs.clear();
    for (size_t i = step.from; i < step.to; ++i) {
        const Batch& b = batches[i];
        if (b.count == 0) continue;
        if (b.key.lines) return;
        for (uint32_t k = b.first; k + 2 < b.first + b.count; k += 3) {
            const Vertex& a = from[k];
            float least = 0, most = 255;
            if constexpr (std::is_same_v<Vertex, V7>) least = a.fogc[0], most = a.fogc[1];
            if (runs.empty() || k == b.first || std::memcmp(a.tex, from[k - 3].tex, sizeof a.tex) != 0 || least != runs.back().fog_least || most != runs.back().fog_most) {
                native_world::SurfaceRun r;
                r.first = static_cast<uint32_t>(points.size());
                r.flags = a.tex[2], r.fog_colour = a.tex[3], r.fog_least = least, r.fog_most = most, r.alpha = b.key.alpha;
                r.tests_depth = b.key.ztest && b.key.ztst >= 2, r.writes_depth = b.key.zwrite;
                if ((r.flags & 1) != 0) {
                    const int layer = static_cast<int>(a.tex[0]);
                    const auto it = g_layer_tex.find(layer);
                    if (it == g_layer_tex.end()) return;
                    r.texels = &it->second->px, r.w = static_cast<uint32_t>(it->second->w), r.h = static_cast<uint32_t>(it->second->h);
                    r.texture = g_vk_atlas.hash[static_cast<size_t>(layer)];
                }
                runs.push_back(r);
            }
            float q[3];
            for (uint32_t c = 0; c < 3; ++c) {
                const Vertex& v = from[k + c];
                native_world::SurfacePoint p;
                float w = 1;
                if constexpr (std::is_same_v<Vertex, FV>) w = v.wp[3], p.fog = v.fog;
                else p.fog = v.fogw;
                if (!(std::fabs(w) > 1.0e-30f)) return;
                for (int l = 0; l < 3; ++l) p.at[l] = v.wp[l] / w;
                q[c] = v.stq[2];
                p.uv[0] = v.stq[0] / q[c], p.uv[1] = v.stq[1] / q[c];
                std::memcpy(p.rgba, v.rgba, 4);
                points.push_back(p);
            }
            // (program 7's are in the world before its division: one Q for a triangle, or its texture is bent on purpose)
            if constexpr (std::is_same_v<Vertex, V7>)
                if ((a.tex[2] & 1) != 0 && std::max(std::fabs(q[1] - q[0]), std::fabs(q[2] - q[0])) > 1.0e-3f * std::fabs(q[0])) return;
            runs.back().count += 3;
        }
    }
    native_world::EffectRange r;
    if (!runs.empty() && native_world::add_surfaces(points, runs, r)) step = Step{kStepSurfaces, r.first, r.first + r.count};
}
// orig: (host) an effect's primitive for the check
native_world::EffectPrim checked_effect(const gs::Primitive& p, const View& V) {
    native_world::EffectPrim o;
    const gs::DrawState& st = p.st;
    const double ox = static_cast<double>(field(st.xyoffset, 0, 16)) / 16.0, oy = static_cast<double>(field(st.xyoffset, 32, 16)) / 16.0;
    o.corners = p.type == 3 ? 3 : 2;
    for (int i = 0; i < o.corners; ++i) {
        const gs::Vertex& a = p.v[static_cast<size_t>(i)];
        const glm::dvec4 w = world_of(V, static_cast<double>(a.x) + ox, static_cast<double>(a.y) + oy, static_cast<double>(a.z));
        for (int l = 0; l < 3; ++l) o.at[i][l] = static_cast<float>(w[l] / w.w);
        const float q = a.q != 0.0f ? a.q : 1.0f;
        o.uv[i][0] = a.s / q, o.uv[i][1] = a.t / q;
        if (field(st.prim, 8, 1) != 0 && p.tex != nullptr) o.uv[i][0] = a.u / static_cast<float>(p.tex->w), o.uv[i][1] = a.v / static_cast<float>(p.tex->h);
        o.rgba[i][0] = a.r, o.rgba[i][1] = a.g, o.rgba[i][2] = a.b, o.rgba[i][3] = a.a;
    }
    o.alpha = static_cast<uint32_t>(st.alpha), o.test = static_cast<uint32_t>(st.test), o.prim = static_cast<uint32_t>(st.prim), o.clamp = static_cast<uint32_t>(st.clamp);
    o.writes_z = field(st.zbuf, 32, 1) == 0;
    o.fog = p.v[0].fog;
    o.texels = p.tex != nullptr ? &p.tex->px : nullptr;
    return o;
}
#endif
}  // namespace

// orig: (host) see mrp_fx.h
void mrp_fx_draw_surfaces(const MrpChainFrame& f, int win_w, int win_h, const gs::Viewport* vp, size_t from) {
    g_pass = 1;
    mrp_fx_draw(f, win_w, win_h, vp, nullptr, from);
    g_pass = 0;
}

// orig: (host) see mrp_fx.h
void mrp_fx_draw(const MrpChainFrame& gs, int win_w, int win_h, const gs::Viewport* vp, const std::function<void(size_t, size_t)>& gs_draw, size_t from,
                 size_t to, bool skip_surfaces) {
    struct Pass {
        int before;
        explicit Pass(bool skip) : before(g_pass) {
            if (skip && g_pass == 0) g_pass = 2;
        }
        ~Pass() { g_pass = before; }
    } pass{skip_surfaces};
    const std::vector<gs::Primitive>& prims = gs.prims;
    to = std::min(to, prims.size());
    if (from >= to) return;
    if (!gs.fx_external || (g_frame.notes.empty() && gs.vu7_batches.empty()) || !init_gl()) {
        if (gs_draw) gs_draw(from, to);
        return;
    }
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    if (from == 0 && g_pass != 1) {  // (once a frame)
        ++g_st.frames;
        std::lock_guard<std::mutex> lg(g_p7.m);  // (the debug menu's pick: the last frame's answer kept, this frame's searched afresh)
        if (g_p7.want) {
            const uint32_t seq = g_p7.last.seq + 1;
            g_p7.last = g_p7.cur;
            g_p7.last.seq = seq;
        }
        g_p7.cur = FxSurfacePick{};
    }
#if defined(__WIIU__)
    static const bool wiiu_check = std::getenv("RAC1_MRP_FX_WIIU_CHECK") != nullptr;  // (testing: see wiiu_vu7_check)
    if (wiiu_check && from == 0 && g_pass == 0) wiiu_vu7_check(gs);
#endif
    g_v.clear();
    g_batches.clear();
    g_steps.clear();
    g_v7.clear();
    g_b7.clear();
#ifdef RAC1_HAS_NATIVE_WORLD
    g_layer_tex.clear();
#endif
    if (from == 0 || g_e7.gen == 0) vu7_emissive_refresh();
    float vpm[16];
    mrp_world_view_proj(vpm);
    glm::dmat4 VP;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) VP[c][r] = vpm[c * 4 + r];
    double ahead = 0;
    const bool moving = render_view_extrap_active(nullptr, &ahead);
    const bool vu_mode = g_mrp_world_projection != 0;
    g_v7_depth = render_gs_depth(g_v7_da, g_v7_db);
    uint64_t env_xyoff = 0;
#ifdef RAC1_HAS_NATIVE_WORLD
    const EngineEffects engine = engine_effects(prims, from, to, vp != nullptr && !vu_mode && g_render_shade == 0);
#endif
    // the run in progress: kStepGs from gs_from, or an MRP step (its batches from g_steps.back().from)
    int run = kStepGs;
    size_t gs_from = from;
    auto switch_to = [&](int kind, size_t pi) {
        if (kind == run) return;
        if (run == kStepGs) {
            if (pi > gs_from) g_steps.push_back(Step{kStepGs, gs_from, pi});
        } else {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            if (run != kStepEngine) g_steps.back().to = run == kStepFx ? g_batches.size() : g_b7.size();
#else
            g_steps.back().to = run == kStepFx ? g_batches.size() : g_b7.size();
#endif
        }
        run = kind;
        if (kind == kStepGs) {
            gs_from = pi;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        } else if (kind == kStepEngine) {
            g_steps.push_back(Step{kStepEngine, 0, 0});
#endif
        } else if (kind == kStepFx) {
            g_steps.push_back(Step{kStepFx, g_batches.size(), g_batches.size()});
            g_batches.push_back(Batch{});  // (a new step starts a new batch)
            g_batches.back().first = static_cast<uint32_t>(g_v.size());
            g_batches.back().count = 0;
        } else {
            g_steps.push_back(Step{kStepVu7, g_b7.size(), g_b7.size()});
            g_b7.push_back(Batch{});
            g_b7.back().first = static_cast<uint32_t>(g_v7.size());
            g_b7.back().count = 0;
        }
    };
#ifdef RAC1_HAS_NATIVE_WORLD
    struct Checked {
        native_world::EffectKind kind;
        native_world::EffectRange range;
        std::vector<native_world::EffectPrim> prims;
    };
    std::map<uint32_t, Checked> checked;
    uint32_t engine_id = ~0u;  // the note last asked about; whether it is the engine's
    bool engine_has = false;
    // whether the engine draws a primitive's note: all of it in its first one's place
    const auto engines = [&](const gs::Primitive& p, const FrameNote& fn, size_t pi) {
        if (fn.kind != kMrpFxParticles && fn.kind != kMrpFxQuad && fn.kind != kMrpFxSparkles) return false;
        if (p.fx_id != engine_id) {
            engine_id = p.fx_id;
            const auto kind = fn.kind == kMrpFxParticles ? native_world::EffectKind::Particles : native_world::EffectKind::Quads;
            native_world::EffectRange r;
            engine_has = engine.any && (fn.kind != kMrpFxParticles || engine.particles) && native_world::effects_range(p.sub == 1, kind, fn.q0, fn.q1, r);
            if (engine_has && native_world::effects_are_the_games()) {
                if (native_world::checking_effects()) checked[p.fx_id] = Checked{kind, r, {}};
                engine_has = false;
            }
            if (engine_has) {
                switch_to(kStepEngine, pi);
                Step& s = g_steps.back();
                if (s.from == s.to) s.from = r.first, s.to = r.first + r.count;
                else if (s.to == r.first) s.to += r.count;
                else g_steps.push_back(Step{kStepEngine, r.first, r.first + r.count});
            }
        }
        if (!engine_has && !checked.empty())
            if (const auto it = checked.find(p.fx_id); it != checked.end()) it->second.prims.push_back(checked_effect(p, g_frame.views[fn.view]));
        return engine_has;
    };
#endif
    for (size_t pi = from; pi < to; ++pi) {
        const gs::Primitive& p = prims[pi];
        // the MRP's: fx, not the real block's while the effects shadow's stands in for it (as gs::draw: those are dropped)
        if (p.fx == 0) {
            if (g_pass != 1) switch_to(kStepGs, pi);
            continue;
        }
        if (p.sub == 2) continue;
        if (g_pass == 1 && !(p.fx == kMrpFxVu7 && z_surface(p))) continue;
        if (g_pass == 2 && p.fx == kMrpFxVu7 && z_surface(p)) continue;
        if (p.fx == kMrpFxVu7) {  // (program 7's batches: drawn from their input; their kicks are not drawn)
            if (p.type != 9) continue;
            if (g_render_fx) {
                switch_to(kStepVu7, pi);
                build_vu7(gs, p);
            }
            continue;
        }
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        if (p.type != 3 && p.type != 6 && p.type != 1 && p.type != 10) continue;
#else
        if (p.type != 3 && p.type != 6 && p.type != 1) continue;
#endif
        if (p.fx_id >= g_frame.notes.size()) continue;
        const FrameNote& fn = g_frame.notes[p.fx_id];
#ifdef RAC1_HAS_NATIVE_WORLD
        if (p.type == 10) {  // (particles whose program did not run: the engine's, or not drawn this once)
            if (!engines(p, fn, pi)) mrp_world_lean_missed("the particles");
            continue;
        }
#endif
        const View& V = g_frame.views[fn.view];
        const gs::DrawState& st = p.st;
        // (the game's rain / snow, where our ambient particles replace it: not drawn - the game made it as ever)
        if (g_ambient_particles > 0 && mrp_particles_hide_fx(fn.kind, st.tex0, p.type)) continue;
        const bool tme = field(st.prim, 4, 1) != 0, fst = field(st.prim, 8, 1) != 0;
#ifdef RAC1_HAS_NATIVE_WORLD
        if (engines(p, fn, pi)) continue;
#endif
        int layer = 0, tw = 1, th = 1;
        if (tme) {
            if (p.tex == nullptr) continue;
            layer = atlas_layer(*p.tex);
            if (layer < 0) continue;
            tw = p.tex->w;
            th = p.tex->h;
            if (p.mip_n > 0) ++g_st.tex_mip;  // (the base level only: the effects' TEX1 have none)
        }
        switch_to(kStepFx, pi);
        if (field(st.clamp, 0, 2) >= 2 || field(st.clamp, 2, 2) >= 2) ++g_st.region;
        if (fst) ++g_st.fst;
        const bool fge = field(st.prim, 5, 1) != 0;
        if (fge) ++g_st.fge;
        if (g_env_states) {  // (testing: the GS states the effects are drawn with)
            const uint64_t key = (static_cast<uint64_t>(fn.kind) << 60) ^ (st.test & 0xffffff) ^ (static_cast<uint64_t>(field(st.zbuf, 32, 1)) << 24) ^
                                 (static_cast<uint64_t>(field(st.frame, 0, 9)) << 25) ^ ((st.alpha & 0xff) << 34) ^ (static_cast<uint64_t>(field(st.prim, 6, 1)) << 42) ^
                                 (static_cast<uint64_t>(field(st.frame, 32, 32) != 0) << 43);
            ++g_states[key];
        }
        BKey k;
        uint32_t flags = 0;
        key_and_flags(st, p.type == 1, k, flags);
        const double ox = static_cast<double>(field(st.xyoffset, 0, 16)) / 16.0, oy = static_cast<double>(field(st.xyoffset, 32, 16)) / 16.0;
        env_xyoff = st.xyoffset;
        const auto* motion = moving && fn.kind == kMrpFxParticles && !vu_mode ? sprite_motion(prims, pi, V, ox, oy) : nullptr;
        if (motion && g_extrap_check) {
            static unsigned counts[256]{};
            if (++counts[motion->type] == 1) std::printf("[extrap-fx] sprite type=%x\n", motion->type);
        }
        // a vertex of the GS's (its pixel x / y, Z, S, T, Q, colour, F) as the MRP's
        auto mk = [&](float x, float y, uint32_t z, float s, float t, float q, const gs::Vertex& col) {
            const double X = static_cast<double>(x) + ox, Y = static_cast<double>(y) + oy;
            glm::dvec4 wp = world_of(V, X, Y, static_cast<double>(z));
            if (g_env_verify) {  // (testing: the producer's own formula back from the world point, and its input)
                const glm::dvec3 sc = screen_of(V, glm::dvec3(wp));
                const double exy = std::max(std::fabs(sc.x - X), std::fabs(sc.y - Y)), ez = std::fabs(sc.z - static_cast<double>(z));
                ++g_st.ver_verts;
                if (exy * 16.0 >= 0.5) ++g_st.ver_xy_bad;
                if (ez >= 0.5) ++g_st.ver_z_bad;
                g_st.ver_max_xy = std::max(g_st.ver_max_xy, exy * 16.0);
                g_st.ver_max_z = std::max(g_st.ver_max_z, ez);
                if (fn.kind != kMrpFxParticles) verify_vertex(fn, V, X, Y, static_cast<double>(z));
            }
            if (motion) wp += glm::dvec4(motion->velocity * ahead, 0);
            FV v{};
            for (int l = 0; l < 4; ++l) v.wp[l] = static_cast<float>(wp[l]);
            v.vu[0] = static_cast<float>(X);
            v.vu[1] = static_cast<float>(Y);
            v.vu[2] = static_cast<float>(z);
            // (host) the w row alone, in glm's order for a matrix times a vector ((m0 x + m1 y) + (m2 z + m3 w)): the same double
            // (RAC1_PERF_VU7=0: the whole product)
            static const bool w_row = std::getenv("RAC1_PERF_VU7") == nullptr || std::atoi(std::getenv("RAC1_PERF_VU7")) != 0;
            double w = vu_mode ? 1.0 : w_row ? (VP[0][3] * wp.x + VP[1][3] * wp.y) + (VP[2][3] * wp.z + VP[3][3] * wp.w) : (VP * wp).w;
            if (!(w > 1e-9)) w = 1e-9;
            if (fst) {  // (UV in texels)
                v.stq[0] = static_cast<float>(static_cast<double>(s) / tw * w);
                v.stq[1] = static_cast<float>(static_cast<double>(t) / th * w);
                v.stq[2] = static_cast<float>(w);
            } else {
                v.stq[0] = static_cast<float>(static_cast<double>(s) * w);
                v.stq[1] = static_cast<float>(static_cast<double>(t) * w);
                v.stq[2] = static_cast<float>(static_cast<double>(q != 0.0f ? q : 1.0f) * w);
            }
            v.fog = static_cast<float>(col.fog);
            v.rgba[0] = col.r;
            v.rgba[1] = col.g;
            v.rgba[2] = col.b;
            v.rgba[3] = col.a;
            v.tex[0] = static_cast<uint32_t>(layer);
            v.tex[1] = static_cast<uint32_t>(tw) | static_cast<uint32_t>(th) << 16;
            v.tex[2] = flags;
            v.tex[3] = static_cast<uint32_t>(st.fogcol & 0xffffff);
            return v;
        };
        auto st_of = [fst](const gs::Vertex& a) { return fst ? std::array<float, 2>{a.u, a.v} : std::array<float, 2>{a.s, a.t}; };
        const size_t at = g_v.size();
        if (p.type == 6) {  // a sprite: two triangles, the corners' S / T from the two vertices' (at the second's Q), its colour, Z, F
            const gs::Vertex &a = p.v[0], &b = p.v[1];
            const auto sa = st_of(a), sb = st_of(b);
            const float qa = a.q != 0.0f ? a.q : 1.0f;
            const float as = fst ? sa[0] : sa[0] / qa * b.q, at_ = fst ? sa[1] : sa[1] / qa * b.q;
            const FV c0 = mk(a.x, a.y, b.z, as, at_, b.q, b), c1 = mk(b.x, a.y, b.z, sb[0], at_, b.q, b), c2 = mk(a.x, b.y, b.z, as, sb[1], b.q, b),
                     c3 = mk(b.x, b.y, b.z, sb[0], sb[1], b.q, b);
            g_v.insert(g_v.end(), {c0, c1, c2, c1, c3, c2});
            ++g_st.sprites;
        } else {
            const int nv = p.type == 3 ? 3 : 2;
            for (int i = 0; i < nv; ++i) {
                const gs::Vertex& pv = p.v[static_cast<size_t>(i)];
                const auto s2 = st_of(pv);
                g_v.push_back(mk(pv.x, pv.y, pv.z, s2[0], s2[1], pv.q, pv));
            }
            ++(p.type == 3 ? g_st.tris : g_st.lines);
        }
        ++g_st.prims;
        ++g_st.by_kind[fn.kind];
        const uint32_t n = static_cast<uint32_t>(g_v.size() - at);
        Batch& last = g_batches.back();
        if (last.count != 0 && !(last.key == k)) g_batches.push_back(Batch{k, static_cast<uint32_t>(at), 0});
        else if (last.count == 0) last.key = k;
        g_batches.back().count += n;
    }
    switch_to(kStepGs, to);  // (the run in progress closed)
    if (gs_from < to) g_steps.push_back(Step{kStepGs, gs_from, to});
#ifdef RAC1_HAS_NATIVE_WORLD
    for (const auto& [id, c] : checked) native_world::check_effects(c.kind, c.range, c.prims);
    if (native_world::surfaces_wanted() && vp != nullptr && !vu_mode && g_render_shade == 0 && vk::is_active() && native_world::drawing())
        for (Step& s : g_steps) {
            if (s.kind == kStepVu7) {
                if (!mrp_lighting_active()) give_surfaces(s, g_b7, g_v7);  // (else lit, shadowed and mirroring: the game's)
            } else if (s.kind == kStepFx) give_surfaces(s, g_batches, g_v);
        }
#endif
    const auto t1 = clock::now();
    g_st.ms_build += std::chrono::duration<double, std::milli>(t1 - t0).count();
    if (g_env_debug && g_st.frames % 60 == 1)
        std::printf("[mrp-fx] frame %llu: %zu vertices, %zu batches, %zu steps, atlas %d layers, %zu program 7 vertices\n", static_cast<unsigned long long>(g_st.frames),
                    g_v.size(), g_batches.size(), g_steps.size(), g_atlas.used, g_v7.size());
    g_st.verts += g_v.size();
    double ms_gs = 0.0;
    bool uploaded = false, uploaded7 = false;
    vk::RingAlloc vk_vbo_alloc{}, vk_vbo7_alloc{};
    VkDescriptorSet vk_ds = VK_NULL_HANDLE;
    float fb_w = static_cast<float>(lhu(0x001518d0)), fb_h = static_cast<float>(lhu(0x001518d2));
    if (fb_w <= 0.0f) fb_w = 512.0f;
    if (fb_h <= 0.0f) fb_h = 416.0f;
    auto vk_atlas_set = [&] {  // (the atlas's descriptor set, once a frame)
        if (vk_ds != VK_NULL_HANDLE) return;
        if (g_vk_atlas_img.image == VK_NULL_HANDLE) atlas_grow(g_vk_atlas, 32);
        vk_ds = vk::alloc_descriptor_set(g_vk_set_layout);
        VkDescriptorImageInfo dii{};
        dii.sampler = g_vk_sampler;
        dii.imageView = g_vk_atlas_img.view != VK_NULL_HANDLE ? g_vk_atlas_img.view : vk::white_texture_array().view;
        dii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet wds{};
        wds.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wds.dstSet = vk_ds;
        wds.dstBinding = 0;
        wds.descriptorCount = 1;
        wds.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wds.pImageInfo = &dii;
        vkUpdateDescriptorSets(vk::device(), 1, &wds, 0, nullptr);
    };
    for (const Step& sp : g_steps) {
        if (!g_render_fx) break;  // (the debug menu's effects layer hidden)
        if (sp.kind == kStepGs) {  // the 2D's run (mrp_2d: its own GL state)
            if (gs_draw) {
                const auto g0 = clock::now();
                gs_draw(sp.from, sp.to);
                ms_gs += std::chrono::duration<double, std::milli>(clock::now() - g0).count();
                ++g_st.gs_runs;
            }
            continue;
        }
        if (g_env_hide) continue;  // (testing)
#ifdef RAC1_HAS_NATIVE_WORLD
        if (sp.kind == kStepEngine) {
            native_world::draw_effects({static_cast<uint32_t>(sp.from), static_cast<uint32_t>(sp.to - sp.from)}, vp->x, vp->y, vp->w, vp->h);
            continue;
        }
#endif
#ifdef RAC1_HAS_NATIVE_WORLD
        if (sp.kind == kStepSurfaces) {
            native_world::draw_surfaces({static_cast<uint32_t>(sp.from), static_cast<uint32_t>(sp.to - sp.from)}, vp->x, vp->y, vp->w, vp->h);
            continue;
        }
#endif
        if (sp.kind == kStepVu7) {  // program 7's surfaces
            if (g_v7.empty() || sp.from >= sp.to) continue;
            RAC1_PROF_ZONE(kSeas);
            if (vk::is_active()) {
                if (!init_vk_vu7()) continue;
                if (!uploaded7) {
                    vk_vbo7_alloc = vk::alloc_ring(g_v7.size() * sizeof(V7), 16);
                    std::memcpy(vk_vbo7_alloc.ptr, g_v7.data(), g_v7.size() * sizeof(V7));
                    uploaded7 = true;
                }
                vk_atlas_set();
                vk::ensure_rendering();
                if (vp != nullptr) vk::set_viewport(vp->x, vp->y, vp->w, vp->h);
                else vk::set_viewport(0, 0, win_w, win_h);
                vk::set_scissor(false);
                VkCommandBuffer cb = vk::cmd();
                vkCmdBindVertexBuffers(cb, 0, 1, &vk_vbo7_alloc.buffer, &vk_vbo7_alloc.offset);
                // (RAC1_RT: the ray-traced variant when this frame's top level is built and the lighting is on)
                const VkDescriptorSet rt_set = g7_vk_layout_rt != VK_NULL_HANDLE && mrp_lighting_active() ? reinterpret_cast<VkDescriptorSet>(mrp_rt_vk_set())
                                                                                                         : VK_NULL_HANDLE;
                const VkPipelineLayout lay = rt_set != VK_NULL_HANDLE ? g7_vk_layout_rt : g7_vk_layout;
                // (RAC1_RT_RES=0: the reflection traced at half resolution first, into its own target - made before any set is bound)
                vk::GpuImage *half = nullptr, *half_depth = nullptr;
                VkDescriptorSet trace_set = VK_NULL_HANDLE;
                if (rt_set != VK_NULL_HANDLE && mrp_rt_res() == 0) {
                    if (g7_vk_fs_rt_half != VK_NULL_HANDLE && g7_vk_fs_rt_up != VK_NULL_HANDLE) half = mrp_rt_half_target(vk::current_target_width(), vk::current_target_height(), &half_depth);
                    trace_set = reinterpret_cast<VkDescriptorSet>(mrp_rt_vk_set_trace());
                    if (half == nullptr || trace_set == VK_NULL_HANDLE) half = nullptr;
                }
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, lay, 0, 1, &vk_ds, 0, nullptr);
                const uint64_t pl = reinterpret_cast<uint64_t>(lay);
                if (mrp_lighting_active()) mrp_lighting_vk_bind_receiver(pl, false, true);
                else mrp_lighting_vk_bind_off(pl);
                if (rt_set != VK_NULL_HANDLE) vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, lay, 2, 1, &rt_set, 0, nullptr);
                V7VkPush pc{};
                std::memcpy(pc.uVP, vpm, sizeof(pc.uVP));
                pc.uShade = g_render_shade;
                pc.uRtMode = rt_set != VK_NULL_HANDLE ? mrp_rt_shader_mode() : 0;
                vk::GraphicsPipelineDesc base{};
                base.layout = lay;
                base.vs = g7_vk_vs;
                base.fs = rt_set != VK_NULL_HANDLE ? g7_vk_fs_rt : g7_vk_fs;
                base.shading_rate = rt_set != VK_NULL_HANDLE ? mrp_rt_shading_rate() : 1;
                base.vertex_bindings = {{0, sizeof(V7), VK_VERTEX_INPUT_RATE_VERTEX}};
                base.vertex_attribs = {
                    {0, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(V7, wp))},
                    {1, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(V7, stq))},
                    {2, 0, VK_FORMAT_R32_SFLOAT, static_cast<uint32_t>(offsetof(V7, fogw))},
                    {3, 0, VK_FORMAT_R8G8B8A8_UINT, static_cast<uint32_t>(offsetof(V7, rgba))},
                    {4, 0, VK_FORMAT_R32G32B32A32_UINT, static_cast<uint32_t>(offsetof(V7, tex))},
                    {5, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(V7, fogc))},
                    {6, 0, VK_FORMAT_R32_UINT, static_cast<uint32_t>(offsetof(V7, emis))},
                    {7, 0, VK_FORMAT_R32_SFLOAT, static_cast<uint32_t>(offsetof(V7, depth))},
                };
                base.cull_mode = VK_CULL_MODE_NONE;
                base.depth_clamp = true;  // (as the OpenGL path)
                if (half != nullptr) {  // the half-resolution trace (its colour and distance), then the seas reading it
                    RAC1_PROF_ZONE(kRtTrace);
                    int vpm_[4];
                    vk::get_viewport(vpm_);
                    vk::transition_image(cb, *half, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                    vk::transition_image(cb, *half_depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
                    vk::RenderTarget rt{};
                    rt.color_view = half->view;
                    rt.color_format = half->format;
                    rt.depth_view = half_depth->view;
                    rt.depth_format = half_depth->format;
                    rt.stencil_view = half_depth->view;
                    rt.width = half->width;
                    rt.height = half->height;
                    const float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    vk::push_target(rt, true, clear, true, 1.0f, true, 0);
                    vk::set_viewport(vpm_[0] / 2, vpm_[1] / 2, (vpm_[2] + 1) / 2, (vpm_[3] + 1) / 2);
                    vk::set_scissor(false);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, lay, 2, 1, &trace_set, 0, nullptr);
                    vk::GraphicsPipelineDesc td = base;
                    td.color_format = half->format;
                    td.depth_format = half_depth->format;
                    td.shading_rate = 1;
                    td.fs = g7_vk_fs_rt_half;
                    pc.uRtMode = mrp_rt_shader_mode(1) | 3 << 6;
                    vk_draw_batches(g_b7, sp.from, sp.to, td, lay, &pc, sizeof(pc), offsetof(V7VkPush, uPass), 1);
                    pc.uRtMode = mrp_rt_shader_mode(1);
                    vk_draw_batches(g_b7, sp.from, sp.to, td, lay, &pc, sizeof(pc), offsetof(V7VkPush, uPass), 2);
                    vk::pop_target();
                    vk::transition_image(cb, *half, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    vk::ensure_rendering();
                    vk::set_viewport(vpm_[0], vpm_[1], vpm_[2], vpm_[3]);
                    vk::set_scissor(false);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, lay, 2, 1, &rt_set, 0, nullptr);
                    pc.uRtMode = mrp_rt_shader_mode(2);
                    base.fs = g7_vk_fs_rt_up;
                }
                vk_draw_batches(g_b7, sp.from, sp.to, base, lay, &pc, sizeof(pc), offsetof(V7VkPush, uPass), 0);
                continue;
            }
            if (!init_gl_vu7()) continue;
            if (vp != nullptr) glViewport(vp->x, vp->y, vp->w, vp->h);
            else glViewport(0, 0, win_w, win_h);
            glUseProgram(g7_prog);
            glUniformMatrix4fv(g7_loc_vp, 1, GL_FALSE, vpm);
            glUniform1i(g7_loc_atlas, 0);
            glUniform1i(g7_loc_shade, g_render_shade);
            glUniform1i(g7_loc_pass, 0);
            if (mrp_lighting_active()) mrp_lighting_bind_receiver(g7_sh);
            else mrp_lighting_bind_off(g7_sh);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D_ARRAY, g_atlas.tex);
            glBindSampler(0, 0);
            glBindVertexArray(g7_vao);
            glBindBuffer(GL_ARRAY_BUFFER, g7_vbo);
            if (!uploaded7) {
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(g_v7.size() * sizeof(V7)), g_v7.data(), GL_STREAM_DRAW);
                uploaded7 = true;
            }
            glDisable(GL_CULL_FACE);
            glDisable(GL_SCISSOR_TEST);
            glEnable(GL_DEPTH_CLAMP);  // (the replica clamps the mapped depth to the buffer's range)
            gl_draw_batches(g_b7, sp.from, sp.to, g7_loc_pass);
            glDisable(GL_DEPTH_CLAMP);
            mrp_lighting_bind_off(g7_sh);
            glBindVertexArray(0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
            glUseProgram(0);
            glDisable(GL_BLEND);
            glDepthMask(GL_TRUE);
            glDepthFunc(GL_LEQUAL);
            glDisable(GL_DEPTH_TEST);
            continue;
        }
        if (vk::is_active()) {
            if (!uploaded && !g_v.empty()) {
                vk_vbo_alloc = vk::alloc_ring(g_v.size() * sizeof(FV), 16);
                std::memcpy(vk_vbo_alloc.ptr, g_v.data(), g_v.size() * sizeof(FV));
                uploaded = true;
            }
            if (g_v.empty()) continue;
            vk_atlas_set();
            vk::ensure_rendering();
            if (vp != nullptr) vk::set_viewport(vp->x, vp->y, vp->w, vp->h);
            else vk::set_viewport(0, 0, win_w, win_h);
            vk::set_scissor(false);
            VkCommandBuffer cb = vk::cmd();
            vkCmdBindVertexBuffers(cb, 0, 1, &vk_vbo_alloc.buffer, &vk_vbo_alloc.offset);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vk_pipe_layout, 0, 1, &vk_ds, 0, nullptr);

            FxVkPush pc{};
            std::memcpy(pc.uVP, vpm, sizeof(pc.uVP));
            pc.uFrame[0] = fb_w;
            pc.uFrame[1] = fb_h;
            pc.uFrame[2] = vp != nullptr ? vp->xscale_3d : 1.0f;
            pc.uFrame[3] = 0.0f;
            double da = 0.0, db = 0.0;
            const bool has = render_gs_depth(da, db);
            pc.uXyOff[0] = static_cast<float>(field(env_xyoff, 0, 16)) / 16.0f + fb_w * 0.5f;
            pc.uXyOff[1] = static_cast<float>(field(env_xyoff, 32, 16)) / 16.0f + fb_h * 0.5f;
            pc.uXyOff[2] = has ? static_cast<float>(da) : 0.5f;
            pc.uXyOff[3] = has ? static_cast<float>(db) : 0.0f;
            pc.uMode = vu_mode ? 1 : 0;
            pc.uShade = g_render_shade;
            pc.uPass = 0;

            vk::GraphicsPipelineDesc base_desc{};
            base_desc.layout = g_vk_pipe_layout;
            base_desc.vs = g_vk_vs;
            base_desc.fs = g_vk_fs;
            base_desc.vertex_bindings = {{0, sizeof(FV), VK_VERTEX_INPUT_RATE_VERTEX}};
            base_desc.vertex_attribs = {
                {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<uint32_t>(offsetof(FV, wp))},
                {1, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(FV, stq))},
                {2, 0, VK_FORMAT_R32_SFLOAT, static_cast<uint32_t>(offsetof(FV, fog))},
                {3, 0, VK_FORMAT_R8G8B8A8_UINT, static_cast<uint32_t>(offsetof(FV, rgba))},
                {4, 0, VK_FORMAT_R32G32B32A32_UINT, static_cast<uint32_t>(offsetof(FV, tex))},
                {5, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(FV, vu))},
            };
            base_desc.cull_mode = VK_CULL_MODE_NONE;
            vk_draw_batches(g_batches, sp.from, sp.to, base_desc, g_vk_pipe_layout, &pc, sizeof(pc), offsetof(FxVkPush, uPass), 0);
            continue;
        }
        // the GL state
        if (vp != nullptr) glViewport(vp->x, vp->y, vp->w, vp->h);
        else glViewport(0, 0, win_w, win_h);
        glUseProgram(g_prog);
        glUniformMatrix4fv(g_loc_vp, 1, GL_FALSE, vpm);
        glUniform1i(g_loc_atlas, 0);
        glUniform1i(g_loc_shade, g_render_shade);
        glUniform1i(g_loc_mode, vu_mode ? 1 : 0);
        glUniform1i(g_loc_pass, 0);
        {  // (the VU projection: the frame's centre in GS pixels - XYOFFSET plus half the frame -, the depth map of the replica)
            glUniform4f(g_loc_frame, fb_w, fb_h, vp != nullptr ? vp->xscale_3d : 1.0f, 0.0f);
            double da = 0.0, db = 0.0;
            const bool has = render_gs_depth(da, db);
            glUniform4f(g_loc_xyoff, static_cast<float>(field(env_xyoff, 0, 16)) / 16.0f + fb_w * 0.5f, static_cast<float>(field(env_xyoff, 32, 16)) / 16.0f + fb_h * 0.5f,
                        has ? static_cast<float>(da) : 0.5f, has ? static_cast<float>(db) : 0.0f);
        }
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D_ARRAY, g_atlas.tex);
        glBindSampler(0, 0);
        glBindVertexArray(g_vao);
        glBindBuffer(GL_ARRAY_BUFFER, g_vbo);
        if (!uploaded) {
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(g_v.size() * sizeof(FV)), g_v.data(), GL_STREAM_DRAW);
            uploaded = true;
        }
        glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST);
        gl_draw_batches(g_batches, sp.from, sp.to, g_loc_pass);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        glUseProgram(0);
        glDisable(GL_BLEND);
        glDepthMask(GL_TRUE);
        glDepthFunc(GL_LEQUAL);
        glDisable(GL_DEPTH_TEST);
    }
    g_st.ms_gl += std::chrono::duration<double, std::milli>(clock::now() - t1).count() - ms_gs;
}

// orig: (host) see mrp_fx.h
bool mrp_fx_vu1_check(void* vu_p, uint32_t start, uint64_t hash, void (*fn)(VUState&, uint32_t, const std::function<void(uint32_t)>&),
                      const std::function<void(uint32_t)>& kick) {
    static const bool on = std::getenv("RAC1_MRP_FX_KICKCHECK") != nullptr;
    if (!on || hash != 0x901435981696d0d3ull) return false;
    vu1::Vu1& vu = *static_cast<vu1::Vu1*>(vu_p);
    // the original microcode the chain uploaded, on the VU interpreter, from the same state; then the port, as always
    vu1::Vu1 ref = vu;
    const vu1::Vu1 pre = vu;
    std::vector<std::vector<uint8_t>> want, got;
    auto grab = [](const vu1::Vu1& v, uint32_t addr, std::vector<std::vector<uint8_t>>& out) {
        const uint32_t qwc = vu1::gif_packet_qwc(v.st, addr);
        std::vector<uint8_t> b(static_cast<size_t>(qwc) * 16);
        for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&b[q * 16], &v.st.mem[((addr + q) & 0x3ff) << 4], 16);
        out.push_back(std::move(b));
    };
    vu1::run_interpreter(ref, start, [&](uint32_t addr) { grab(ref, addr, want); });
    fn(vu.st, start, [&](uint32_t addr) {
        grab(vu, addr, got);
        kick(addr);
    });
    ++g_st.kc_starts;
    bool bad = want.size() != got.size();
    for (size_t i = 0; i < std::min(want.size(), got.size()); ++i) {
        ++g_st.kc_kicks;
        const size_t n = std::max(want[i].size(), got[i].size()) / 16;
        g_st.kc_qw += n;
        for (size_t q = 0; q < n; ++q)
            if (q * 16 + 16 > want[i].size() || q * 16 + 16 > got[i].size() || std::memcmp(&want[i][q * 16], &got[i][q * 16], 16) != 0) {
                ++g_st.kc_bad_qw;
                bad = true;
                static int shown = 0;
                if (shown++ < 12 && q * 16 + 16 <= want[i].size() && q * 16 + 16 <= got[i].size()) {
                    uint32_t a[4], b[4];
                    std::memcpy(a, &want[i][q * 16], 16);
                    std::memcpy(b, &got[i][q * 16], 16);
                    std::printf("[mrp-fx] kick check: start %03x kick %zu qword %zu: interpreter %08x %08x %08x %08x port %08x %08x %08x %08x\n", start, i, q, a[0], a[1], a[2], a[3],
                                b[0], b[1], b[2], b[3]);
                }
            }
    }
    if (ref.st.mem != vu.st.mem) bad = true;  // (the data memory after: the same)
    if (bad) {
        ++g_st.kc_bad_starts;
        static int dumped = 0;
        if (const char* dir = std::getenv("RAC1_MRP_FX_KICKCHECK_DUMP"); dir != nullptr && dumped++ < 4) {  // (testing: the start's state, vu1.cpp's capture format)
            char path[512];
            std::snprintf(path, sizeof path, "%s/fx_bad_%03x_%d.bin", dir, start, dumped);
            if (FILE* f = std::fopen(path, "wb")) {
                const VUState& st = pre.st;
                const uint32_t hdr[4] = {0x31555676u, start, st.xtop, 0};
                std::fwrite(hdr, 4, 4, f);
                std::fwrite(st.vf.data(), sizeof(VUVector), 32, f);
                std::fwrite(st.vi.data(), 2, 16, f);
                std::fwrite(&st.acc, sizeof(VUVector), 1, f);
                const float fr[4] = {st.q, st.i, st.r, st.p};
                std::fwrite(fr, 4, 4, f);
                const uint32_t fl[4] = {st.macflag, st.statusflag, st.clipflag, 0};
                std::fwrite(fl, 4, 4, f);
                std::fwrite(st.mem.data(), 1, st.mem.size(), f);
                std::fwrite(pre.micro.data(), 8, pre.micro.size(), f);
                std::fclose(f);
            }
        }
    }
    return true;
}

// orig: (host) see mrp_fx.h
void mrp_fx_report() {
    for (const auto& [k, n] : g_states)
        std::printf("[mrp-fx] state: kind %llu TEST %06llx (ZTE %llu ZTST %llu ATE %llu ATST %llu AREF %02llx AFAIL %llu) ZMSK %llu FBP %llu ALPHA %02llx ABE %llu FBMSK %llu: %llu primitives\n",
                    static_cast<unsigned long long>(k >> 60), static_cast<unsigned long long>(k & 0xffffff), static_cast<unsigned long long>((k >> 16) & 1),
                    static_cast<unsigned long long>((k >> 17) & 3), static_cast<unsigned long long>(k & 1), static_cast<unsigned long long>((k >> 1) & 7),
                    static_cast<unsigned long long>((k >> 4) & 0xff), static_cast<unsigned long long>((k >> 12) & 3), static_cast<unsigned long long>((k >> 24) & 1),
                    static_cast<unsigned long long>((k >> 25) & 0x1ff), static_cast<unsigned long long>((k >> 34) & 0xff), static_cast<unsigned long long>((k >> 42) & 1),
                    static_cast<unsigned long long>((k >> 43) & 1), static_cast<unsigned long long>(n));
    if (g_st.frames == 0 && g_inventory.empty()) return;
    if (g_st.frames == 0) g_st.frames = 1;
    const double f = static_cast<double>(g_st.frames);
    const Atlas& A = vk::is_active() ? g_vk_atlas : g_atlas;
    std::printf("[mrp-fx] %llu frames: %llu primitives (%llu sprites, %llu triangles, %llu lines), %.1f vertices / %.2f batches / %.2f draws a frame; "
                "atlas %d textures (%llu too big, %llu with mips, %llu region clamps, %llu UV, %llu fogged); build %.3f ms, GL %.3f ms a frame\n",
                static_cast<unsigned long long>(g_st.frames), static_cast<unsigned long long>(g_st.prims), static_cast<unsigned long long>(g_st.sprites),
                static_cast<unsigned long long>(g_st.tris), static_cast<unsigned long long>(g_st.lines), static_cast<double>(g_st.verts) / f,
                static_cast<double>(g_st.batches) / f, static_cast<double>(g_st.draws) / f, A.used, static_cast<unsigned long long>(g_st.tex_big),
                static_cast<unsigned long long>(g_st.tex_mip), static_cast<unsigned long long>(g_st.region), static_cast<unsigned long long>(g_st.fst),
                static_cast<unsigned long long>(g_st.fge), g_st.ms_build / f, g_st.ms_gl / f);
    std::printf("[mrp-fx] atlas: %d of %d layers (cap %d), %llu reused, %llu textures not drawn (every layer in use)\n", A.used, A.layers, A.cap,
                static_cast<unsigned long long>(A.reused), static_cast<unsigned long long>(A.full));
    if (g_s7.batches != 0)
        std::printf("[mrp-fx] program 7 surfaces: %llu batches (%llu on the clipping path), %llu triangles drawn from their input; %llu in the world as they are, "
                    "%llu through their own matrix; %llu without a texture, %llu with mip levels (the base drawn), %llu not triangles\n",
                    static_cast<unsigned long long>(g_s7.batches), static_cast<unsigned long long>(g_s7.clip_path), static_cast<unsigned long long>(g_s7.tris),
                    static_cast<unsigned long long>(g_s7.world), static_cast<unsigned long long>(g_s7.general), static_cast<unsigned long long>(g_s7.no_tex),
                    static_cast<unsigned long long>(g_s7.mip), static_cast<unsigned long long>(g_s7.bad_type));
    if (g_st.kc_starts != 0)
        std::printf("[mrp-fx] kick check: %llu particle program starts, %llu kicks, %llu quadwords against the VU interpreter on the uploaded microcode: "
                    "%llu starts and %llu quadwords differ\n",
                    static_cast<unsigned long long>(g_st.kc_starts), static_cast<unsigned long long>(g_st.kc_kicks), static_cast<unsigned long long>(g_st.kc_qw),
                    static_cast<unsigned long long>(g_st.kc_bad_starts), static_cast<unsigned long long>(g_st.kc_bad_qw));
    if (g_env_verify)
        std::printf("[mrp-fx] verify: %llu vertices back on the GS's frame: X / Y off by >= 1/32 px %llu (max %.4f / 16 px), Z off by >= 0.5 %llu (max %.4f)\n",
                    static_cast<unsigned long long>(g_st.ver_verts), static_cast<unsigned long long>(g_st.ver_xy_bad), g_st.ver_max_xy,
                    static_cast<unsigned long long>(g_st.ver_z_bad), g_st.ver_max_z);
    {  // by producer
        static const char* names[kMrpFxKinds] = {"", "particles", "quads", "sparkles", "prim lists", "program 7 surfaces"};
        std::printf("[mrp-fx] by producer (ranges / primitives drawn):");
        for (int k = 1; k < kMrpFxKinds; ++k)
            std::printf(" %s %llu / %llu", names[k], static_cast<unsigned long long>(g_st.notes[k]), static_cast<unsigned long long>(g_st.by_kind[k]));
        std::printf("; GS replica runs between them %.2f a frame; ranges without a projection %llu\n", static_cast<double>(g_st.gs_runs) / f,
                    static_cast<unsigned long long>(g_st.no_view));
        if (g_env_verify)
            for (int k = 2; k < kMrpFxKinds; ++k)
                if (g_st.pv_verts[k] != 0)
                    std::printf("[mrp-fx] verify %s: %llu vertices against the producer's input: %llu at an input point projected (0.1 px, Z 4 + 5e-6 of Z - 0x16cbe8), %llu on its surface "
                                "(the clipper's), %llu on it in world space only (within 2e-4 of the distance; largest %.1e), %llu neither; largest Z difference %.1f\n",
                                names[k], static_cast<unsigned long long>(g_st.pv_verts[k]), static_cast<unsigned long long>(g_st.pv_at[k]),
                                static_cast<unsigned long long>(g_st.pv_on[k]), static_cast<unsigned long long>(g_st.pv_world[k]), g_st.pv_max_rel[k],
                                static_cast<unsigned long long>(g_st.pv_bad[k]), g_st.pv_max_plane[k]);
        if (g_env_inventory)
            for (const auto& [fn, I] : g_inventory)
                std::printf("[mrp-fx] inventory: draw list callback %08x: %llu calls, %llu chain bytes, %llu not in a producer's range%s\n", fn,
                            static_cast<unsigned long long>(I.calls), static_cast<unsigned long long>(I.bytes), static_cast<unsigned long long>(I.uncovered),
                            I.uncovered != 0 ? " (the GS replica draws these)" : "");
    }
}

#if defined(__WIIU__)
namespace {
uint64_t g_wiiu_fx_serial = 0;
// ((2026-10-31) RAC1_WIIU_FX_DIRECT, on by default on the Wii U: the GPU reads the effects' vertices where the prepare writes them - no copy
// into the geometry ring at the draw -: two vectors, 64-byte aligned (GX2's attribute buffers), the prepare writing the one the frame before
// last drew (the main thread waited for that frame's GPU work before this frame's prepare) and flushing it from the data cache on the core
// that wrote it - the effects' worker, RAC1_WIIU_FX_WORKER)
template <class T>
struct FxVertAlloc {
    using value_type = T;
    FxVertAlloc() = default;
    template <class U>
    FxVertAlloc(const FxVertAlloc<U>&) noexcept {}
    T* allocate(size_t n) { return static_cast<T*>(::operator new(n * sizeof(T), std::align_val_t{64})); }
    void deallocate(T* p, size_t) noexcept { ::operator delete(p, std::align_val_t{64}); }
    template <class U>
    bool operator==(const FxVertAlloc<U>&) const noexcept { return true; }
    template <class U>
    bool operator!=(const FxVertAlloc<U>&) const noexcept { return false; }
};
using FxVerts = std::vector<mrpwb::GpuV, FxVertAlloc<mrpwb::GpuV>>;
// ((2026-11-01) RAC1_WIIU_FRAMES_IN_FLIGHT=2, wiiu_gfx.cpp: the main thread waits only for the frame before last - three vectors, the
// prepare writing the one the frame two before drew)
FxVerts g_wiiu_fx_vb[3];
int g_wiiu_fx_cur = 0;
int wiiu_fx_vectors() {
#if defined(__WIIU__)
    static const int n = std::getenv("RAC1_WIIU_FRAMES_IN_FLIGHT") != nullptr && std::atoi(std::getenv("RAC1_WIIU_FRAMES_IN_FLIGHT")) >= 2 ? 3 : 2;
    return n;
#else
    return 2;
#endif
}
bool wiiu_fx_direct_on() {
#if defined(__WIIU__)
    static const bool on = std::getenv("RAC1_WIIU_FX_DIRECT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_FX_DIRECT")) != 0;
    return on;
#else
    return false;
#endif
}
std::vector<MrpFxWiiuBatch> g_wiiu_fx_batches;

void wiiu_fx_state(const gs::DrawState& st, const std::shared_ptr<const gs::TexImage>& tex, MrpFxWiiuBatch& b, uint32_t& word, uint32_t& dflags) {
    const bool tme = field(st.prim, 4, 1) != 0 && tex != nullptr;
    const bool iip = field(st.prim, 3, 1) != 0;
    const bool fge = field(st.prim, 5, 1) != 0;
    const uint32_t atst = static_cast<uint32_t>(field(st.test, 1, 3));
    const uint32_t aref = static_cast<uint32_t>(field(st.test, 4, 8));
    const uint32_t afail = static_cast<uint32_t>(field(st.test, 12, 2));
    const uint32_t ztst = static_cast<uint32_t>(field(st.test, 17, 2));
    const bool ztest = field(st.test, 16, 1) != 0 && ztst != 1;
    const bool zwrite = ztest && field(st.zbuf, 32, 1) == 0;
    // (the test on; not where its failing pixels keep their colour - AFAIL FB_ONLY, RGB_ONLY - and no Z is written: it changes nothing)
    const bool ate = field(st.test, 0, 1) != 0 && atst != 1 && !(atst == 5 && aref == 0) && (zwrite || (afail & 1u) == 0);
    const uint32_t pass2 = (ate && zwrite) ? afail : 0u;
    const uint32_t wms = static_cast<uint32_t>(field(st.clamp, 0, 2));
    const uint32_t wmt = static_cast<uint32_t>(field(st.clamp, 2, 2));
    const uint32_t mmag = static_cast<uint32_t>(field(st.tex1, 5, 1));
    const uint32_t mmin = static_cast<uint32_t>(field(st.tex1, 6, 3));
    const uint32_t sampler = (mmag != 0 ? 1u : 0u) | (mmin != 0 ? 2u : 0u) | ((wms & 1u) == 0 ? 4u : 0u) | ((wmt & 1u) == 0 ? 8u : 0u);
    word = tme ? ((static_cast<uint32_t>(field(st.tex0, 35, 2)) << 1) | (static_cast<uint32_t>(field(st.tex0, 34, 1)) << 3)) : 1u;
    dflags = (tme ? 1u : 0u) | (iip ? 2u : 0u) | (fge ? 4u : 0u) | (ate ? 8u : 0u) | (atst << 4) | (aref << 8);
    b.prim = st.prim;
    b.test = st.test;
    b.alpha = st.alpha;
    b.zbuf = st.zbuf;
    b.fogcol = static_cast<uint32_t>(st.fogcol & 0xffffff);
    b.pass2 = pass2;
    b.sampler = sampler;
    b.ztst = ztst;
    b.ztest = ztest;
    b.zwrite = zwrite;
    b.ate = ate;
    b.fge = fge;
    b.tex = tme ? tex : nullptr;
}

bool wiiu_fx_same_batch(const MrpFxWiiuBatch& a, const MrpFxWiiuBatch& b) {
    const bool ab = (a.prim & (1ull << 6)) != 0, bb = (b.prim & (1ull << 6)) != 0;
    if (ab != bb) return false;
    if (ab && (a.alpha & 0xff000000ffull) != (b.alpha & 0xff000000ffull)) return false;
    // (one record for all its vertices; the prepare's have theirs each, and a batch still one: the effects' own shaders' block)
    if (a.direct != b.direct || a.word != b.word || a.dflags != b.dflags || (a.direct != 0 && a.base != b.base)) return false;
    return a.ztest == b.ztest && a.ztst == b.ztst && a.zwrite == b.zwrite && a.ate == b.ate && a.fge == b.fge && a.pass2 == b.pass2 && a.pre == b.pre &&
           a.sampler == b.sampler && (!a.fge || a.fogcol == b.fogcol) &&
           ((a.tex == nullptr && b.tex == nullptr) || (a.tex != nullptr && b.tex != nullptr && a.tex->id == b.tex->id));
}

void wiiu_fx_append_batch(const MrpFxWiiuBatch& cur, uint32_t first, uint32_t count) {
    if (count == 0) return;
    if (!g_wiiu_fx_batches.empty() && wiiu_fx_same_batch(g_wiiu_fx_batches.back(), cur) &&
        g_wiiu_fx_batches.back().first + g_wiiu_fx_batches.back().count == first) {
        g_wiiu_fx_batches.back().count += count;
        g_wiiu_fx_batches.back().amax = std::max(g_wiiu_fx_batches.back().amax, cur.amax);
        return;
    }
    MrpFxWiiuBatch b = cur;
    b.first = first;
    b.count = count;
    g_wiiu_fx_batches.push_back(std::move(b));
}
}  // namespace

namespace {
// ((2026-12-26) the effects' short way, ports/wiiu/game/wiiu_fx_direct.h) the frames' direct vertices, written by the chain reader: as many
// buffers as the prepare's above; the next one taken only once the last was handed to a picture, so that the one taken is never one of
// the pictures the GPU may still be drawing
struct FxDirectBuf {
    FxV* p = nullptr;
    uint32_t cap = 0, n = 0;
    uint16_t* ix = nullptr;  // (the surfaces' indices)
    uint32_t ixcap = 0, nix = 0, ixat = 0;  // (ixat: where the last room given starts)
};
FxDirectBuf g_fx_direct[3];
int g_fx_direct_cur = 0;     // the reader's
int g_fx_direct_shown = -1;  // the prepared batches' (-1: none of theirs direct)
bool g_fx_direct_used = false;
uint32_t g_fx_direct_want = 8192, g_fx_index_want = 16384;
uint32_t g_fx_direct_need = 0, g_fx_index_need = 0;
}  // namespace

int mrp_fx_direct_mode() {
    static const int mode = std::getenv("RAC1_WIIU_FX_PARTICLES") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_FX_PARTICLES")) : 1;
    return mode;
}

int mrp_fx_surfaces_mode() {
    static const int mode = std::getenv("RAC1_WIIU_FX_SURFACES") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_FX_SURFACES")) : 1;
    return mode;
}

int mrp_fx_kicks_mode() {
    static const int mode = std::getenv("RAC1_WIIU_FX_KICKS") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_FX_KICKS")) : 1;
    return mode;
}

bool mrp_fx_kick_view(uint32_t id, FxKickView& K) {
    if (id >= g_frame.notes.size()) return false;
    const View& V = g_frame.views[g_frame.notes[id].view];
    if (!V.ok || V.zscale == 0.0) return false;
    // (world_of in one step: V.inv (X - off.x, Y - off.y, (Z - off.z) / zscale, k))
    for (int l = 0; l < 4; ++l) {
        K.a[l] = V.inv[0][l];
        K.b[l] = V.inv[1][l];
        K.c[l] = V.inv[2][l] / V.zscale;
        K.d[l] = V.inv[3][l] * V.k - V.inv[0][l] * V.off.x - V.inv[1][l] * V.off.y - K.c[l] * V.off.z;
        if (!std::isfinite(K.a[l]) || !std::isfinite(K.b[l]) || !std::isfinite(K.c[l]) || !std::isfinite(K.d[l])) return false;
    }
    for (int l = 0; l < 3; ++l) K.base[l] = V.base[l];
    return true;
}

void mrp_fx_direct_begin() {
    if (g_fx_direct_used) g_fx_direct_cur = (g_fx_direct_cur + 1) % wiiu_fx_vectors();
    g_fx_direct_used = false;
    FxDirectBuf& b = g_fx_direct[g_fx_direct_cur];
    g_fx_direct_want = std::max(g_fx_direct_want, g_fx_direct_need + g_fx_direct_need / 2);
    g_fx_direct_need = 0;
    if (b.cap < g_fx_direct_want) {
        ::operator delete(b.p, std::align_val_t{64});
        b.p = static_cast<FxV*>(::operator new(static_cast<size_t>(g_fx_direct_want) * sizeof(FxV), std::align_val_t{64}, std::nothrow));
        b.cap = b.p != nullptr ? g_fx_direct_want : 0;
    }
    b.n = 0;
    if (mrp_fx_surfaces_mode() == 0 && mrp_fx_kicks_mode() == 0) return;
    g_fx_index_want = std::max(g_fx_index_want, g_fx_index_need + g_fx_index_need / 2);
    g_fx_index_need = 0;
    if (b.ixcap < g_fx_index_want) {
        ::operator delete(b.ix, std::align_val_t{64});
        b.ix = static_cast<uint16_t*>(::operator new(static_cast<size_t>(g_fx_index_want) * sizeof(uint16_t), std::align_val_t{64}, std::nothrow));
        b.ixcap = b.ix != nullptr ? g_fx_index_want : 0;
    }
    b.nix = 0;
}

const FxParticleView* mrp_fx_direct_view(uint32_t id) {
    return g_fx_direct_view_ok && id < g_frame.notes.size() && g_frame.notes[id].view == kMrpFxParticles ? &g_fx_direct_view : nullptr;
}

FxV* mrp_fx_direct_room(uint32_t n, uint32_t& first) {
    FxDirectBuf& b = g_fx_direct[g_fx_direct_cur];
    n = (n + 1) & ~1u;  // (each chunk on a 64-byte boundary)
    g_fx_direct_need += n;
    if (b.p == nullptr || b.n + n > b.cap) {
        g_fx_direct_need = std::max(g_fx_direct_need, b.cap + n);
        return nullptr;
    }
    first = b.n;
    b.n += n;
    return b.p + first;
}

void mrp_fx_direct_done(const FxV* v, uint32_t n) { DCFlushRangeNoSync(const_cast<FxV*>(v), n * static_cast<uint32_t>(sizeof(FxV))); }

uint16_t* mrp_fx_direct_index_room(uint32_t n, bool join, uint32_t& first) {
    FxDirectBuf& b = g_fx_direct[g_fx_direct_cur];
    const uint32_t at = join ? b.nix : (b.nix + 15u) & ~15u;  // (a draw's first index on a cache line)
    g_fx_index_need += n + 16;
    if (b.ix == nullptr || at + n > b.ixcap) {
        g_fx_index_need = std::max(g_fx_index_need, b.ixcap + n + 16);
        return nullptr;
    }
    b.ixat = at;  // (`nix` only once they are written: a room not used leaves the last draw's end where a join looks for it)
    first = at;
    return b.ix + at;
}

void mrp_fx_direct_index_done(uint32_t n) {
    FxDirectBuf& b = g_fx_direct[g_fx_direct_cur];
    b.nix = b.ixat + n;
}
const uint16_t* mrp_fx_direct_index(uint32_t at) { return g_fx_direct[g_fx_direct_cur].ix + at; }

void mrp_fx_direct_end() {
    const FxDirectBuf& b = g_fx_direct[g_fx_direct_cur];
    if (b.nix != 0) DCFlushRange(b.ix, b.nix * static_cast<uint32_t>(sizeof(uint16_t)));
    else if (b.n != 0) DCFlushRange(b.p, 32);  // (its sync: the vertices' lines, mrp_fx_direct_done's, written)
}

bool mrp_fx_surface_view(const float key[21], bool world, FxSurfaceView& V) {
    if (V.key != key) std::memcpy(V.key, key, sizeof V.key);
    V.ok = false;
    const double k = key[16];
    if (k == 0.0 || !std::isfinite(k)) return false;
    for (int i = 0; i < 20; ++i)
        if (!std::isfinite(key[i])) return false;
    // (k and a point's w have one sign in front of the eye, the game's a minus: turned, that the frame's tests see a positive w there)
    const double sign = k < 0.0 ? -1.0 : 1.0;
    V.sign = static_cast<float>(sign);
    for (int c = 0; c < 4; ++c) {
        const double w = key[4 * c + 3];
        V.x[c] = static_cast<float>(sign * (k * key[4 * c] + static_cast<double>(key[17]) * w));
        V.y[c] = static_cast<float>(sign * (k * key[4 * c + 1] + static_cast<double>(key[18]) * w));
        V.z[c] = static_cast<float>(sign * (k * key[4 * c + 2] + static_cast<double>(key[19]) * w));
        V.w[c] = static_cast<float>(sign * w);
    }
    V.same = world;
    V.affine = false;
    if (!world) {  // (the test and the way back of the long way's batches, mrp_fx_wiiu_prepare)
        glm::dmat4 Me;
        for (int c = 0; c < 4; ++c) Me[c] = glm::dvec4(key[4 * c] * k, key[4 * c + 1] * k, key[4 * c + 2] * k, key[4 * c + 3]);
        const glm::dmat4& Ge = g_frame.vu7_ge;
        auto wsize = [](const glm::dmat4& A) { return std::max({std::fabs(A[0][3]), std::fabs(A[1][3]), std::fabs(A[2][3]), std::fabs(A[3][3]), 1e-30}); };
        const double sm = wsize(Me), sg = wsize(Ge);
        bool same = true;
        for (int r = 0; r < 4 && same; ++r) {
            const double row = std::max({std::fabs(Ge[0][r]), std::fabs(Ge[1][r]), std::fabs(Ge[2][r]), std::fabs(Ge[3][r])}) / sg;
            for (int c = 0; c < 4 && same; ++c)
                if (std::fabs(Me[c][r] / sm - Ge[c][r] / sg) > 1e-5 * std::max(row, 1e-12)) same = false;
        }
        V.same = same;
        if (!same) {
            const glm::dmat4 U = g_frame.vu7_geinv * Me;
            const double u = U[3][3];
            V.affine = std::fabs(u) > 1e-30 && (std::fabs(U[0][3]) + std::fabs(U[1][3]) + std::fabs(U[2][3])) * 4096.0 < 1e-7 * std::fabs(u);
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c) {
                    V.u[r][c] = V.affine ? U[c][r] / u : U[c][r];
                    if (!std::isfinite(V.u[r][c])) return false;
                }
        }
    }
    V.ok = true;
    return true;
}

bool mrp_fx_direct_screen(uint32_t id, const float wp[3], double s[4]) {
    if (id >= g_frame.notes.size()) return false;
    const View& V = g_frame.views[g_frame.notes[id].view];
    const glm::dvec3 p(wp[0], wp[1], wp[2]);
    if (!((V.fwd * glm::dvec4(p - V.base, 1.0)).w * V.k > 0.0)) return false;
    const glm::dvec3 q = screen_of(V, p);
    for (int l = 0; l < 3; ++l) s[l] = q[l];
    s[3] = V.off.z;
    return true;
}

namespace {
// orig: (host) testing (RAC1_WIIU_FX_SURFACES=2): the batch `id` of program 7 as the short way made it (its vertices and indices in the frame's
// buffer) against the vertices the long way just did, [from, mid) its fans' and [mid, end) its strip's: the same triangles in the same order,
// their points, S / T / Q, colours and fog. A line every 2,000 batches ("[fx-direct] surfaces")
void wiiu_surface_check(const MrpChainFrame& gs, uint32_t id, const FxVerts& v, uint32_t from, uint32_t mid) {
    static uint64_t batches = 0, verts = 0, count_bad = 0, wp_bad = 0, st_bad = 0, colour_bad = 0, fog_bad = 0, fans = 0;
    static double wp_max = 0.0, fog_max = 0.0;
    const auto it = std::lower_bound(gs.fx_check.begin(), gs.fx_check.end(), id, [](const MrpChainFrame::FxCheck& c, uint32_t b) { return c.batch < b; });
    if (it == gs.fx_check.end() || it->batch != id) return;
    const FxDirectBuf& buf = g_fx_direct[g_fx_direct_cur];
    ++batches;
    for (int part = 0; part < 2; ++part) {
        const MrpChainFrame::FxDirect& d = part == 0 ? it->fans : it->whole;
        const uint32_t a = part == 0 ? from : mid, n = (part == 0 ? mid : static_cast<uint32_t>(v.size())) - a;
        if (part == 0) fans += n / 3;
        if (n != d.count) {
            if (++count_bad <= 8)
                std::printf("[fx-direct] surfaces: a batch of %u vertices, start %x: %u %s corners the long way, %u the short one\n", gs.vu7_batches[id].n, gs.vu7_batches[id].start, n,
                            part == 0 ? "fans'" : "strip's", d.count);
            continue;
        }
        for (uint32_t i = 0; i < n; ++i) {
            const mrpwb::GpuV& x = v[a + i];
            const FxV& y = buf.p[d.base + buf.ix[d.first + i]];
            ++verts;
            double e = 0.0;
            for (int l = 0; l < 3; ++l) e = std::max(e, std::fabs(static_cast<double>(x.wp[l]) - y.wp[l]) / std::max(1.0, std::fabs(static_cast<double>(x.wp[l]))));
            wp_max = std::max(wp_max, e);
            if (!(e <= 2e-7)) ++wp_bad;
            if (x.stq[0] != y.stq[0] || x.stq[1] != y.stq[1] || x.stq[2] != y.stq[2]) ++st_bad;
            if (std::memcmp(x.rgba, y.rgba, 4) != 0) ++colour_bad;
            const double f = (gs.vu7_batches[id].st.prim >> 5 & 1u) != 0 ? std::fabs(static_cast<double>(x.fog) - y.fog) : 0.0;
            fog_max = std::max(fog_max, f);
            if (f != 0.0) ++fog_bad;
        }
    }
    if (batches % 2000 == 0)
        std::printf("[fx-direct] surfaces: %llu batches compared, %llu corners (%llu cut triangles): counts %llu, points %llu (largest %.2g, relative), S / T / Q %llu, "
                    "colours %llu, fog %llu (%.0f)\n",
                    static_cast<unsigned long long>(batches), static_cast<unsigned long long>(verts), static_cast<unsigned long long>(fans),
                    static_cast<unsigned long long>(count_bad), static_cast<unsigned long long>(wp_bad), wp_max, static_cast<unsigned long long>(st_bad),
                    static_cast<unsigned long long>(colour_bad), static_cast<unsigned long long>(fog_bad), fog_max);
}

// orig: (host) testing (RAC1_WIIU_FX_KICKS=2): the primitive `prim` as the short way made it (indices into the frame's buffer) against the
// vertices the long way just did from `from`: the same corners in the same order, their points, S / Q and T / Q, colours and fog. A line
// every 20,000 primitives ("[fx-direct] kicks")
void wiiu_kick_check(const MrpChainFrame& gs, size_t prim, const FxVerts& v, uint32_t from) {
    static uint64_t prims = 0, verts = 0, count_bad = 0, wp_bad = 0, st_bad = 0, colour_bad = 0, fog_bad = 0;
    static double wp_max = 0.0, st_max = 0.0;
    const auto it = std::lower_bound(gs.kick_check.begin(), gs.kick_check.end(), prim, [](const MrpChainFrame::KickCheck& c, size_t p) { return c.prim < p; });
    if (it == gs.kick_check.end() || it->prim != prim) return;
    const FxDirectBuf& buf = g_fx_direct[g_fx_direct_cur];
    const uint32_t n = static_cast<uint32_t>(v.size()) - from;
    ++prims;
    if (n != it->run.count) ++count_bad;
    for (uint32_t i = 0; i < std::min(n, it->run.count); ++i) {
        const mrpwb::GpuV& x = v[from + i];
        const FxV& y = buf.p[it->run.base + buf.ix[it->run.first + i]];
        ++verts;
        double e = 0.0, s = 0.0;
        for (int l = 0; l < 3; ++l) e = std::max(e, std::fabs(static_cast<double>(x.wp[l]) - y.wp[l]) / std::max(1.0, std::fabs(static_cast<double>(x.wp[l]))));
        for (int l = 0; l < 2; ++l) {
            const double a = static_cast<double>(x.stq[l]) / x.stq[2], b = static_cast<double>(y.stq[l]) / y.stq[2];
            s = std::max(s, std::fabs(a - b) / std::max(1.0, std::fabs(a)));
        }
        wp_max = std::max(wp_max, e);
        if (!(e <= 2e-7)) ++wp_bad;
        if (field(gs.prims[prim].st.prim, 4, 1) != 0) {
            st_max = std::max(st_max, s);
            if (!(s <= 1e-6)) ++st_bad;
        }
        if (std::memcmp(x.rgba, y.rgba, 4) != 0) ++colour_bad;
        if (x.fog != y.fog) ++fog_bad;
    }
    if (prims % 20000 == 0)
        std::printf("[fx-direct] kicks: %llu primitives compared, %llu corners: counts %llu, points %llu (largest %.2g, relative), S / Q and T / Q %llu (%.2g), "
                    "colours %llu, fog %llu\n",
                    static_cast<unsigned long long>(prims), static_cast<unsigned long long>(verts), static_cast<unsigned long long>(count_bad),
                    static_cast<unsigned long long>(wp_bad), wp_max, static_cast<unsigned long long>(st_bad), st_max, static_cast<unsigned long long>(colour_bad),
                    static_cast<unsigned long long>(fog_bad));
}
// orig: (host) testing (RAC1_WIIU_FX_STATS=1): what the prepares had to make, a line every 60 ("[fx-prep]"): the primitives by kind and way
void wiiu_prepare_note(const MrpChainFrame& gs, size_t verts, size_t batches) {
    static const bool on = std::getenv("RAC1_WIIU_FX_STATS") != nullptr && std::atoi(std::getenv("RAC1_WIIU_FX_STATS")) != 0;
    if (!on) return;
    static uint32_t calls = 0;
    static uint64_t by[kMrpFxKinds][5] = {}, nv = 0, nb = 0, nd = 0, ni = 0;
    for (const gs::Primitive& p : gs.prims)
        if (p.fx != 0 && p.fx < kMrpFxKinds) ++by[p.fx][p.type == 10 ? 0 : p.type == 9 ? 1 : p.type == 6 ? 2 : p.type == 3 ? 3 : 4];
    nv += verts;
    nb += batches;
    nd += g_fx_direct[g_fx_direct_cur].n;
    ni += g_fx_direct[g_fx_direct_cur].nix;
    if (++calls < 60) return;
    static const char* const kName[kMrpFxKinds] = {"", "particles", "quads", "sparkles", "lists", "surfaces"};
    std::printf("[fx-prep] a frame (of %u):", calls);
    for (int k = 1; k < kMrpFxKinds; ++k) {
        if (by[k][0] + by[k][1] + by[k][2] + by[k][3] + by[k][4] == 0) continue;
        std::printf(" %s: %.1f runs made by the reader, %.1f batches, %.1f sprites, %.1f triangles, %.1f others;", kName[k], static_cast<double>(by[k][0]) / calls,
                    static_cast<double>(by[k][1]) / calls, static_cast<double>(by[k][2]) / calls, static_cast<double>(by[k][3]) / calls, static_cast<double>(by[k][4]) / calls);
    }
    std::printf(" vertices %.0f here, %.0f by the reader (%.0f indices); %.1f batches\n", static_cast<double>(nv) / calls, static_cast<double>(nd) / calls,
                static_cast<double>(ni) / calls, static_cast<double>(nb) / calls);
    std::memset(by, 0, sizeof by);
    nv = nb = nd = ni = 0;
    calls = 0;
}
}  // namespace

void mrp_fx_wiiu_prepare(const MrpChainFrame& gs, const float* vpm_opt) {
    if (wiiu_fx_direct_on()) g_wiiu_fx_cur = (g_wiiu_fx_cur + 1) % wiiu_fx_vectors();  // (the frame before last's vectors: RAC1_WIIU_FX_DIRECT)
    FxVerts& g_wiiu_fx_verts = g_wiiu_fx_vb[g_wiiu_fx_cur];
    struct Flush {  // (RAC1_WIIU_FX_DIRECT: the vertices out of this core's data cache for the GPU, at every return)
        const FxVerts& v;
        ~Flush() {
#if defined(__WIIU__)
            if (wiiu_fx_direct_on() && !v.empty()) DCFlushRange(const_cast<mrpwb::GpuV*>(v.data()), static_cast<uint32_t>(v.size() * sizeof(mrpwb::GpuV)));
#endif
        }
    } flush{g_wiiu_fx_verts};
    g_wiiu_fx_verts.clear();
    g_wiiu_fx_batches.clear();
    ++g_wiiu_fx_serial;
    g_fx_direct_shown = -1;
    if (!g_render_fx || !gs.fx_external || (g_frame.notes.empty() && gs.vu7_batches.empty() && gs.fx_direct.empty())) return;
    float vpm[16];
    if (vpm_opt != nullptr) std::memcpy(vpm, vpm_opt, sizeof(vpm));
    else mrp_world_view_proj(vpm);
    const double vpw0 = vpm[3], vpw1 = vpm[7], vpw2 = vpm[11], vpw3 = vpm[15];
    const auto& prims = gs.prims;
    if (g_wiiu_fx_verts.capacity() < prims.size() * 4) g_wiiu_fx_verts.reserve(prims.size() * 4);
    static std::vector<std::array<uint32_t, 3>> tris;
    static std::vector<uint8_t> how, flags, behind;
    static std::vector<float> v_fog;
    static std::vector<std::array<float, 3>> v_wp;
    for (size_t pi = 0; pi < prims.size(); ++pi) {
        const gs::Primitive& p = prims[pi];
        if (p.fx == 0 || p.sub == 2) continue;
        const bool pre = gs.moby_mark != SIZE_MAX && pi < gs.moby_mark;
        if (p.type == 10) {  // (vertices the reader made: wiiu_fx_direct.h)
            if (p.fx_id >= gs.fx_direct.size() || (field(p.st.prim, 4, 1) != 0 && p.tex == nullptr)) continue;
            const MrpChainFrame::FxDirect& d = gs.fx_direct[p.fx_id];
            MrpFxWiiuBatch wb;
            wb.pre = pre;
            wiiu_fx_state(p.st, p.tex, wb, wb.word, wb.dflags);
            wb.direct = d.kind;
            wb.base = d.base;
            wb.amax = d.amax;
            wiiu_fx_append_batch(wb, d.first, d.count);
            g_fx_direct_shown = g_fx_direct_cur;
            g_fx_direct_used = true;
            continue;
        }
        if (p.fx == kMrpFxVu7) {
            if (p.type != 9 || p.fx_id >= gs.vu7_batches.size()) continue;
            const gs::Vu7Batch& b = gs.vu7_batches[p.fx_id];
            const int type = static_cast<int>(field(b.st.prim, 0, 3));
            if (type != 3 && type != 4 && type != 5) continue;
            glm::dmat4 Me;
            for (int c = 0; c < 4; ++c) {
                Me[c] = glm::dvec4(b.m[4 * c], b.m[4 * c + 1], b.m[4 * c + 2], b.m[4 * c + 3]);
                for (int r = 0; r < 3; ++r) Me[c][r] *= static_cast<double>(b.k);
            }
            const glm::dmat4& Ge = g_frame.vu7_ge;
            auto wsize = [](const glm::dmat4& A) { return std::max({std::fabs(A[0][3]), std::fabs(A[1][3]), std::fabs(A[2][3]), std::fabs(A[3][3]), 1e-30}); };
            const double sm = wsize(Me), sg = wsize(Ge);
            bool same = std::isfinite(sm) && b.k != 0.0f;
            for (int r = 0; r < 4 && same; ++r) {
                const double row = std::max({std::fabs(Ge[0][r]), std::fabs(Ge[1][r]), std::fabs(Ge[2][r]), std::fabs(Ge[3][r])}) / sg;
                for (int c = 0; c < 4 && same; ++c)
                    if (std::fabs(Me[c][r] / sm - Ge[c][r] / sg) > 1e-5 * std::max(row, 1e-12)) same = false;
            }
            tris.clear();
            if (type == 3) {
                for (uint32_t i = 0; i + 2 < b.n; i += 3) tris.push_back({i, i + 1, i + 2});
            } else {
                for (uint32_t i = 0; i + 2 < b.n; ++i)
                    tris.push_back(type == 4 ? std::array<uint32_t, 3>{i, i + 1, i + 2} : std::array<uint32_t, 3>{0, i + 1, i + 2});
            }
            enum : uint8_t { kNone = 0, kStrip = 1, kFan = 2 };
            how.assign(tris.size(), kStrip);
            const auto& vin = gs.vu7_verts;
            bool any_fan = false, any_strip = false;
            {
                flags.resize(b.n);
                behind.resize(b.n);
                v_fog.resize(b.n);
                v_wp.resize(b.n);
                const glm::dmat4 U = same ? glm::dmat4(1.0) : (g_frame.vu7_geinv * Me);
                const float* const bm = b.m;
                const float* const bc = b.clip;
                for (uint32_t i = 0; i < b.n; ++i) {
                    const gs::Vu7Vertex& s = vin[b.first + i];
                    const float px = s.xyz[0], py = s.xyz[1], pz = s.xyz[2];
                    const float cx = bc[0] * px + bc[4] * py + bc[8] * pz + bc[12];
                    const float cy = bc[1] * px + bc[5] * py + bc[9] * pz + bc[13];
                    const float cz = bc[2] * px + bc[6] * py + bc[10] * pz + bc[14];
                    const float cw = bc[3] * px + bc[7] * py + bc[11] * pz + bc[15];
                    const float aw = std::fabs(cw);
                    flags[i] = static_cast<uint8_t>((cx > aw ? 1 : 0) | (cx < -aw ? 2 : 0) | (cy > aw ? 4 : 0) | (cy < -aw ? 8 : 0) | (cz < -aw ? 16 : 0));
                    const float hx = bm[0] * px + bm[4] * py + bm[8] * pz + bm[12];
                    const float hy = bm[1] * px + bm[5] * py + bm[9] * pz + bm[13];
                    const float hz = bm[2] * px + bm[6] * py + bm[10] * pz + bm[14];
                    const float hw = bm[3] * px + bm[7] * py + bm[11] * pz + bm[15];
                    const double q = static_cast<double>(b.k) / static_cast<double>(hw);
                    const double X = static_cast<double>(hx) * q + b.off[0], Y = static_cast<double>(hy) * q + b.off[1], Z = static_cast<double>(hz) * q + b.off[2];
                    behind[i] = !(q > 0.0) || !(X >= 0.0 && X < 4096.0 && Y >= 0.0 && Y < 4096.0) || !(Z >= 0.0 && Z < 16777216.0) ? 1 : 0;
                    const float fw = std::min(std::max(hw + b.off[3], b.fog[0]), b.fog[1]);
                    v_fog[i] = std::isfinite(fw) ? static_cast<float>(static_cast<uint32_t>(std::max(fw, 0.0f)) & 0xffu) : 255.0f;
                    if (same) {
                        v_wp[i] = {px, py, pz};
                    } else {
                        const glm::dvec4 uh = U * glm::dvec4(px, py, pz, 1.0);
                        if (std::fabs(uh.w) > 1e-30) {
                            const double inv_w = 1.0 / uh.w;
                            v_wp[i] = {static_cast<float>(uh.x * inv_w), static_cast<float>(uh.y * inv_w), static_cast<float>(uh.z * inv_w)};
                        } else {
                            v_wp[i] = {px, py, pz};
                        }
                    }
                }
                const bool clip_path = b.start == 0xe;
                const bool have = b.kicked.size() == b.n && type == 4;
                for (size_t t = 0; t < tris.size(); ++t) {
                    const auto& T = tris[t];
                    const bool any_out = (flags[T[0]] | flags[T[1]] | flags[T[2]]) != 0;
                    const bool all_one = (flags[T[0]] & flags[T[1]] & flags[T[2]]) != 0;
                    const bool whole = have ? b.kicked[T[2]] != 0 : !(clip_path && any_out);
                    if (whole) how[t] = (behind[T[0]] | behind[T[1]] | behind[T[2]]) != 0 ? kNone : kStrip;
                    else how[t] = all_one || !clip_path ? kNone : kFan;
                    if (how[t] == kStrip) any_strip = true;
                    else if (how[t] == kFan) any_fan = true;
                }
            }
            auto emit_vu7 = [&](const gs::DrawState& st, const std::shared_ptr<const gs::TexImage>& tex, uint8_t want) {
                const bool tme = field(st.prim, 4, 1) != 0;
                if (tme && tex == nullptr) return;
                const bool fst = field(st.prim, 8, 1) != 0;
                const float inv_tw = tex != nullptr && tex->w > 0 ? 1.0f / static_cast<float>(tex->w) : 1.0f;
                const float inv_th = tex != nullptr && tex->h > 0 ? 1.0f / static_cast<float>(tex->h) : 1.0f;
                MrpFxWiiuBatch wb;
                wb.pre = pre;
                uint32_t word = 1u, dflags = 0u;
                wiiu_fx_state(st, tex, wb, word, dflags);
                wb.word = word, wb.dflags = dflags;
                const bool flat = (dflags & 2u) == 0;  // (IIP 0: the last vertex's colour the triangle's, written in all three: the same interpolated)
                const uint32_t first = static_cast<uint32_t>(g_wiiu_fx_verts.size());
                for (size_t t = 0; t < tris.size(); ++t) {
                    if (how[t] != want) continue;
                    for (uint32_t i : tris[t]) {
                        const gs::Vu7Vertex& s = vin[b.first + i];
                        const auto& w = v_wp[i];
                        mrpwb::GpuV gv{};
                        gv.wp[0] = w[0];
                        gv.wp[1] = w[1];
                        gv.wp[2] = w[2];
                        gv.wp[3] = 1.0f;
                        if (fst) {
                            gv.stq[0] = s.st[0] * inv_tw;
                            gv.stq[1] = s.st[1] * inv_th;
                            gv.stq[2] = 1.0f;
                        } else {
                            gv.stq[0] = s.st[0];
                            gv.stq[1] = s.st[1];
                            gv.stq[2] = s.st[2] != 0.0f ? s.st[2] : 1.0f;
                        }
                        gv.lodq = 1.0f;
                        const gs::Vu7Vertex& sc = flat ? vin[b.first + tris[t][2]] : s;
                        for (int l = 0; l < 4; ++l) gv.rgba[l] = sc.rgba[l];
                        gv.fog = v_fog[i];
                        gv.word = word;
                        gv.layer = 0;
                        gv.state[0] = dflags;
                        gv.state[1] = wb.fogcol;
                        g_wiiu_fx_verts.push_back(gv);
                    }
                }
                const uint32_t count = static_cast<uint32_t>(g_wiiu_fx_verts.size()) - first;
                wiiu_fx_append_batch(wb, first, count);
            };
            const uint32_t check_from = static_cast<uint32_t>(g_wiiu_fx_verts.size());
            if (b.start == 0xe && any_fan) emit_vu7(b.st_fan, b.tex_fan, kFan);
            const uint32_t check_mid = static_cast<uint32_t>(g_wiiu_fx_verts.size());
            if (any_strip) emit_vu7(b.st, b.tex, kStrip);
            if (!gs.fx_check.empty()) wiiu_surface_check(gs, p.fx_id, g_wiiu_fx_verts, check_from, check_mid);
            continue;
        }
        if ((p.type != 3 && p.type != 6) || p.fx_id >= g_frame.notes.size()) continue;
        const FrameNote& fn = g_frame.notes[p.fx_id];
        const View& V = g_frame.views[fn.view];
        const gs::DrawState& st = p.st;
        const bool tme = field(st.prim, 4, 1) != 0, fst = field(st.prim, 8, 1) != 0;
        if (tme && p.tex == nullptr) continue;
        const double inv_tw = tme && p.tex->w > 0 ? 1.0 / static_cast<double>(p.tex->w) : 1.0;
        const double inv_th = tme && p.tex->h > 0 ? 1.0 / static_cast<double>(p.tex->h) : 1.0;
        MrpFxWiiuBatch wb;
        wb.pre = pre;
        uint32_t word = 1u, dflags = 0u;
        wiiu_fx_state(st, p.tex, wb, word, dflags);
        wb.word = word, wb.dflags = dflags;
        const double ox = static_cast<double>(field(st.xyoffset, 0, 16)) / 16.0, oy = static_cast<double>(field(st.xyoffset, 32, 16)) / 16.0;
        auto mk_from_wp = [&](const glm::dvec4& wp, double X, double Y, uint32_t z, float s, float t, float q, const gs::Vertex& col) {
            mrpwb::GpuV gv{};
            gv.wp[0] = static_cast<float>(wp[0]);
            gv.wp[1] = static_cast<float>(wp[1]);
            gv.wp[2] = static_cast<float>(wp[2]);
            gv.wp[3] = 1.0f;
            gv.vu[0] = static_cast<float>(X);
            gv.vu[1] = static_cast<float>(Y);
            gv.vu[2] = static_cast<float>(z);
            gv.vu[3] = 1.0f;
            double w = vpw0 * wp[0] + vpw1 * wp[1] + vpw2 * wp[2] + vpw3;
            if (!(w > 1e-9)) w = 1e-9;
            if (fst) {
                gv.stq[0] = static_cast<float>(static_cast<double>(s) * inv_tw * w);
                gv.stq[1] = static_cast<float>(static_cast<double>(t) * inv_th * w);
                gv.stq[2] = static_cast<float>(w);
            } else {
                gv.stq[0] = static_cast<float>(static_cast<double>(s) * w);
                gv.stq[1] = static_cast<float>(static_cast<double>(t) * w);
                gv.stq[2] = static_cast<float>(static_cast<double>(q != 0.0f ? q : 1.0f) * w);
            }
            gv.lodq = 1.0f;
            gv.rgba[0] = col.r;
            gv.rgba[1] = col.g;
            gv.rgba[2] = col.b;
            gv.rgba[3] = col.a;
            gv.fog = static_cast<float>(col.fog);
            gv.word = word;
            gv.layer = 0;
            gv.state[0] = dflags;
            gv.state[1] = wb.fogcol;
            return gv;
        };
        auto st_of = [fst](const gs::Vertex& a) { return fst ? std::array<float, 2>{a.u, a.v} : std::array<float, 2>{a.s, a.t}; };
        const uint32_t first = static_cast<uint32_t>(g_wiiu_fx_verts.size());
        if (p.type == 6) {
            const gs::Vertex &a = p.v[0], &b = p.v[1];
            const auto sa = st_of(a), sb = st_of(b);
            const float qa = a.q != 0.0f ? a.q : 1.0f;
            const float as = fst ? sa[0] : sa[0] / qa * b.q, at_ = fst ? sa[1] : sa[1] / qa * b.q;
            const double X0 = static_cast<double>(a.x) + ox, X1 = static_cast<double>(b.x) + ox;
            const double Y0 = static_cast<double>(a.y) + oy, Y1 = static_cast<double>(b.y) + oy;
            const double dz = (static_cast<double>(b.z) - V.off.z) / V.zscale;
            const glm::dvec4 hz = V.inv[2] * dz + V.inv[3] * V.k;
            const glm::dvec4 hx0 = V.inv[0] * (X0 - V.off.x) + hz, hx1 = V.inv[0] * (X1 - V.off.x) + hz;
            const glm::dvec4 hy0 = V.inv[1] * (Y0 - V.off.y), hy1 = V.inv[1] * (Y1 - V.off.y);
            auto wp_of_h = [&](const glm::dvec4& h) {
                if (!(std::fabs(h.w) > 1e-30)) return glm::dvec4(V.base, 1.0);
                return glm::dvec4(glm::dvec3(h) / h.w + V.base, 1.0);
            };
            const mrpwb::GpuV c0 = mk_from_wp(wp_of_h(hx0 + hy0), X0, Y0, b.z, as, at_, b.q, b),
                              c1 = mk_from_wp(wp_of_h(hx1 + hy0), X1, Y0, b.z, sb[0], at_, b.q, b),
                              c2 = mk_from_wp(wp_of_h(hx0 + hy1), X0, Y1, b.z, as, sb[1], b.q, b),
                              c3 = mk_from_wp(wp_of_h(hx1 + hy1), X1, Y1, b.z, sb[0], sb[1], b.q, b);
            g_wiiu_fx_verts.insert(g_wiiu_fx_verts.end(), {c0, c1, c2, c1, c3, c2});
        } else {
            for (int i = 0; i < 3; ++i) {
                const gs::Vertex& pv = p.v[static_cast<size_t>(i)];
                const auto s2 = st_of(pv);
                const double X = static_cast<double>(pv.x) + ox, Y = static_cast<double>(pv.y) + oy;
                g_wiiu_fx_verts.push_back(mk_from_wp(world_of(V, X, Y, static_cast<double>(pv.z)), X, Y, pv.z, s2[0], s2[1], pv.q, pv));
            }
            if ((dflags & 2u) == 0)  // (IIP 0: the last vertex's colour in all three)
                for (size_t at = g_wiiu_fx_verts.size() - 3; at < g_wiiu_fx_verts.size() - 1; ++at) std::memcpy(g_wiiu_fx_verts[at].rgba, g_wiiu_fx_verts.back().rgba, 4);
        }
        const uint32_t count = static_cast<uint32_t>(g_wiiu_fx_verts.size()) - first;
        if (!gs.kick_check.empty()) wiiu_kick_check(gs, pi, g_wiiu_fx_verts, first);
        wiiu_fx_append_batch(wb, first, count);
    }
    wiiu_prepare_note(gs, g_wiiu_fx_verts.size(), g_wiiu_fx_batches.size());
}

namespace {
// (2026-10-31) testing (RAC1_MRP_FX_WIIU_CHECK=1, the PC): the Wii U's program 7 surfaces (mrp_fx_wiiu_prepare's batches path, the Wii U's
// default since RAC1_WIIU_SEAS_BATCH) against the PC's own (build_vu7) on the same frame: the same triangles in the same order, their
// world points, S / T / Q, colours and fog. Run at the first mrp_fx_draw of a frame; the counts every 300 frames ("[mrp-fx] wiiu check").
// orig: (host)
void wiiu_vu7_check(const MrpChainFrame& gs) {
    static uint64_t frames = 0, verts = 0, count_bad = 0, rgba_bad = 0, fog_bad = 0, wp_bad = 0, stq_bad = 0;
    static double wp_max = 0.0, stq_max = 0.0;
    std::vector<V7> keep = std::move(g_v7);
    std::vector<Batch> keep_b = std::move(g_b7);
    g_v7.clear();
    g_b7.clear();
    for (const gs::Primitive& p : gs.prims)
        if (p.fx == kMrpFxVu7 && p.type == 9 && p.sub != 2) {
            if (g_b7.empty()) g_b7.push_back(Batch{});
            build_vu7(gs, p);
        }
    std::vector<V7> pc = std::move(g_v7);
    g_v7 = std::move(keep);
    g_b7 = std::move(keep_b);
    mrp_fx_wiiu_prepare(gs, nullptr);
    std::vector<const mrpwb::GpuV*> wu;  // (its program 7 vertices: no GS position - vu w 0 - the kicks' have w 1)
    for (const mrpwb::GpuV& v : g_wiiu_fx_vb[g_wiiu_fx_cur])
        if (v.vu[3] == 0.0f) wu.push_back(&v);
    ++frames;
    if (wu.size() != pc.size()) ++count_bad;
    for (size_t i = 0; i < std::min(wu.size(), pc.size()); ++i) {
        const mrpwb::GpuV& a = *wu[i];
        const V7& b = pc[i];
        ++verts;
        for (int l = 0; l < 3; ++l) {
            const double d = std::fabs(static_cast<double>(a.wp[l]) - b.wp[l]) / std::max(1.0, std::fabs(static_cast<double>(b.wp[l])));
            wp_max = std::max(wp_max, d);
            if (d > 1e-5) ++wp_bad;
            const double e = std::fabs(static_cast<double>(a.stq[l]) - b.stq[l]) / std::max(1.0, std::fabs(static_cast<double>(b.stq[l])));
            stq_max = std::max(stq_max, e);
            if (e > 1e-5) ++stq_bad;
        }
        if (std::memcmp(a.rgba, b.rgba, 4) != 0) ++rgba_bad;
        if (std::fabs(a.fog - b.fogw) > 1.0f) ++fog_bad;
    }
    if (frames % 300 == 0 || (count_bad != 0 && count_bad < 4 && wu.size() != pc.size()))
        std::printf("[mrp-fx] wiiu check: %llu frames, %llu program 7 vertices compared; frames whose counts differ %llu (this one: Wii U %zu, PC %zu); world points "
                    "differing %llu (largest %.2g, relative), S / T / Q %llu (%.2g), colours %llu, fog by more than 1 %llu\n",
                    static_cast<unsigned long long>(frames), static_cast<unsigned long long>(verts), static_cast<unsigned long long>(count_bad), wu.size(), pc.size(),
                    static_cast<unsigned long long>(wp_bad), wp_max, static_cast<unsigned long long>(stq_bad), stq_max, static_cast<unsigned long long>(rgba_bad),
                    static_cast<unsigned long long>(fog_bad));
}
}  // namespace

bool mrp_fx_wiiu_view(MrpFxWiiuView& out) {
    out.serial = g_wiiu_fx_serial;
    const FxVerts& g_wiiu_fx_verts = g_wiiu_fx_vb[g_wiiu_fx_cur];
    out.verts = g_wiiu_fx_verts.data();
    out.nverts = g_wiiu_fx_verts.size();
    out.direct = g_fx_direct_shown >= 0 ? g_fx_direct[g_fx_direct_shown].p : nullptr;
    out.ndirect = g_fx_direct_shown >= 0 ? g_fx_direct[g_fx_direct_shown].n : 0;
    out.index = g_fx_direct_shown >= 0 ? g_fx_direct[g_fx_direct_shown].ix : nullptr;
    out.nindex = g_fx_direct_shown >= 0 ? g_fx_direct[g_fx_direct_shown].nix : 0;
    out.batches = &g_wiiu_fx_batches;
    return (!g_wiiu_fx_verts.empty() || out.ndirect != 0) && !g_wiiu_fx_batches.empty();
}

#endif
}  // namespace rac1

