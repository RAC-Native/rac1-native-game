// wiiu: release previous level GX2 buffers before alloc
// The MRP's mobys drawn with GX2 on the Wii U (MRP_LITE.md phase 2; how a caller uses it: mrp_moby_gx2.h). A port of
// mrp_moby_renderer.cpp's GL draw (draw_batches) over the same CPU preparation, read through mrp_moby_backend.inc:
//
// - the level: its GPU vertices (40 bytes, built by the PPC: big-endian) and u32 indices (big-endian: GX2_INDEX_TYPE_U32, not
//   _LE) copied into MEM2 buffers, appended as the frames meet new classes; its texture buckets as GX2 2D-array textures with
//   their mips (each layer's level written into a linear surface and copied into the tiled array by GX2CopySurface; RGBA bytes
//   in memory order: the identity component map);
// - per draw (no storage buffers, no indirect draws, no gl_BaseInstance): a uniform block with the draw's part (PartGpu, 18
//   vec4) and its record (part, texture word, layer), one GX2DrawIndexedEx per draw command; per moby a uniform block of its
//   joints (at most kMaxJoints: four vec4 each, 8 KB); per call the frame's plain uniforms (the GL backend's, as MobyVkPush) and
//   the normal table (128 vec4); per batch the pixel shader's block (TME, the alpha test, AFAIL, FGE, FOGCOL, the mip mode). All
//   written into a MEM2 ring as 32-bit big-endian words (what the PPC writes is what GX2 reads), aligned to 0x100;
// - the GPU state per batch as the GL backend sets it: the texture array and the sampler (TEX1's filters, CLAMP's wraps), the
//   GS's blending (gs::set_blend_gx2, as the 2D's), the depth test (the GS's GEQUAL / GREATER as LEQUAL / LESS on the host's
//   depth, Z written unless ZMSK; no test: no writes, as GL), the alpha test's fail modes with the GL backend's split (a Z pass,
//   colour masked, then the colour with LEQUAL and no Z writes);
// - ((2026-12-26, the GPU's vertices) RAC1_WIIU_MOBY_CTX=1) the draws of the world's projection a second way, the same picture: the classes'
//   second form (mrp_moby_backend.inc), one block of 256 bytes a moby and one of its meshes' matrices, blended here once, the draws that
//   follow one another in a moby made one (mrp_moby_ctx.vert / .frag; what they cannot draw as above, in its place in the order);
// - the world's projection (g_mrp_moby_projection 0, the PC's default: the parts' clip matrices), the world's ties / shrubs' too
//   (mrp_world_gx2.cpp, drawn before into the same depth). (testing: RAC1_WIIU_MRP_PROJ=vu the game's own VU1 projection onto its
//   4:3 frame, the depth a + b Z the host's GS depth mapping gives, the GL backend's depth clamp as the z clipping off)
//
// The menus' item models (Key::rt) go into the 2D's render targets: mrp_moby_gx2_draw_target, called by mrp_2d_gx2.cpp in the 2D's order.
// Not drawn (phase 2): the modern lighting (none of its hooks), the casters' cache; the deferred mobys are drawn after the others - (2026-10-30) the drop shadows between them (`part`, wiiu_gfx.cpp,
// RAC1_WIIU_SHADOWS_GPU). Host code.
#include <ports/wiiu/game/wiiu_pack.h>
#include "mrp_moby_gx2.h"

#include "gs_draw_gx2.h"
#include "mrp_world_gx2.h"

#include <game/ovl/ovl_common.h>
#include <game/render/mrp_chain.h>
#include <game/render/mrp_moby_backend.inc>
#include <game/render/mrp_moby_renderer.h>
#include <game/render/render_toggles.h>
#include <game/render/render_view.h>
#include <runtime/gs/gs_emu.h>

#include <coreinit/atomic.h>
#include <coreinit/cache.h>
#include <coreinit/memdefaultheap.h>
#include <gx2/clear.h>
#include <gx2/displaylist.h>
#include <gx2/draw.h>
#include <gx2/enum.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/context.h>
#include <gx2/surface.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <whb/gfx.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "gx2_counters.h"  // (after every GX2 header: the frame's GX2 work counted)

namespace rac1 {

namespace {

constexpr uint32_t kMaxJoints = 128;  // (mrp_moby.vert's MobyJoints: J[512])

// The vertex shader's blocks (mrp_moby.vert, std140)
struct alignas(16) FrameBlock {
    float offset[4];
    float frame[4];     // fb width, fb height, x scale, 1 a render target
    float xyoff[4];     // XYOFFSET x, y (1/16 px), depth a, depth b
    float proj_fog[4];  // B+292 x, B+291 x
    int32_t mode[4];
};
static_assert(sizeof(FrameBlock) == 80);
struct alignas(16) DrawBlock {
    mrpm::PartGpu part;
    uint32_t cmd[4];
};
static_assert(sizeof(DrawBlock) == 304);
// The pixel shader's (mrp_moby.frag's MobyPixel)
struct alignas(16) PixelBlock {
    float fog_col[4];
    int32_t a[4];  // TME, ATE, ATST, AREF
    int32_t b[4];  // AFAIL, the mip mode, the shade debug, FGE
    int32_t c[4];  // the pass; (the fast pair's, 2026-11-01) the bound array's width / height as float bits, 1 the failing pixels discarded
    bool operator==(const PixelBlock& o) const { return std::memcmp(this, &o, sizeof *this) == 0; }
};
static_assert(sizeof(PixelBlock) == 64);

bool g_ready = false;
WHBGfxShaderGroup g_sh{};
// (testing, RAC1_WIIU_MRP_DEBUG bit 128: the attributes fetched as SCALED - the integers converted to floats - instead of
// INTEGER; its fetch shader only: the shaders are g_sh's)
WHBGfxShaderGroup g_sh_scaled{};  // (its fetch program kept until the app ends)
bool g_scaled_ok = false;
// (2026-10-28, the GPU's time) the pixel shader's build without the alpha test (shaders/mrp_moby_noat.gsh, RAC1_NO_ALPHA_TEST: no
// discard - the depth tested and written before the shader), for the batches whose test is off or ALWAYS while Gx2Perf::nokill
WHBGfxShaderGroup g_sh_noat{};
const GX2PixelShader* g_ps_noat = nullptr;
// ((2026-11-01, the GPU's pixels) RAC1_WIIU_MOBY_FAST, default 1 since 2026-10-31: mobys 7.2 -> 4.7 ms on Veldin, the shots of Veldin and Novalis the same
// but for a few pixels of the animation's run-to-run noise; =0 the main pair) the fast pairs
// (shaders/mrp_moby_fast.gsh and mrp_moby_fast_noat.gsh: mrp_moby.vert built RAC1_FAST + mrp_moby_fast.frag - the texture word and the
// batch's flags decoded per vertex, the pixel's work straight arithmetic), for the batches drawn without the shade debug nor the grey test;
// [0] with the alpha test, [1] without
WHBGfxShaderGroup g_fast[2]{};
bool g_fast_ok[2] = {};
bool moby_fast_on() {
    static const bool on = std::getenv("RAC1_WIIU_MOBY_FAST") == nullptr || std::atoi(std::getenv("RAC1_WIIU_MOBY_FAST")) != 0;
    return on;
}
// ((2026-11-01) RAC1_WIIU_MOBY_UTERMS, default 0 - measured 2026-10-31: no gain, the mobys 3.46 -> 3.45 ms; with RAC1_WIIU_MOBY_FAST) the fast pairs built
// RAC1_UNIFORM_TERMS (shaders/mrp_moby_fast_ut.gsh, mrp_moby_fast_noat_ut.gsh): the draw's terms from a block of their own (MobyTerms,
// moby_terms_cpu - one a draw command, kept for the frame as its DrawBlock) instead of five flat inputs, three inputs a pixel instead of
// eight (the sky's shells drew ~1.5x faster so: PERFORMANCE.md)
WHBGfxShaderGroup g_fast_ut[2]{};
bool g_fast_ut_ok[2] = {};
uint32_t g_terms_loc[2] = {};
bool moby_uterms_on() {
    static const bool on = std::getenv("RAC1_WIIU_MOBY_UTERMS") != nullptr && std::atoi(std::getenv("RAC1_WIIU_MOBY_UTERMS")) != 0;
    return on;
}
// orig: (host) mrp_moby.vert's moby_fast_terms for a draw's texture word `w`, layer and its batch's flags `fl`: vLod, vFnA, vFnB, vScl,
// vAt (std140 vec4s) - the same float values (small integers, an integer / 16, constants)
struct alignas(16) MobyTermsBlock {
    float v[5][4];
};
MobyTermsBlock moby_terms_cpu(uint32_t w, uint32_t layer, uint32_t fl) {
    MobyTermsBlock t{};
    const int mips = static_cast<int>((w >> 22) & 7u) + 1;
    const int mxl = static_cast<int>((w >> 4) & 7u), lcm = static_cast<int>((w >> 7) & 1u), L = static_cast<int>((w >> 8) & 3u);
    const float K = static_cast<float>(static_cast<int32_t>((w >> 10) << 20) >> 20) / 16.0f;
    const float lod[4] = {lcm != 0 ? 0.0f : static_cast<float>(1 << L), K, static_cast<float>(std::min(mxl, mips - 1)) + 0.5f, static_cast<float>(layer)};
    const float k2 = 255.0f / 128.0f;
    const uint32_t tfx = (w >> 1) & 3u, tcc = (w >> 3) & 1u;
    float rgb[3] = {0.0f, 0.0f, 0.0f}, a[3] = {0.0f, 0.0f, 1.0f}, sc[2] = {1.0f, 1.0f};
    float tm = (w & 1u) != 0u ? 0.0f : 1.0f, ta = (w & 1u) != 0u ? 128.0f / 255.0f : 0.0f;
    auto set3 = [](float* d, float x, float y, float z) { d[0] = x, d[1] = y, d[2] = z; };
    if ((fl & 1u) == 0u) {
        set3(rgb, 0.0f, 1.0f, 0.0f);
        set3(a, 0.0f, 1.0f, 0.0f);
        tm = 0.0f;
        ta = 1.0f;
    } else if (tfx == 0u) {
        set3(rgb, 0.0f, 1.0f, 0.0f);
        sc[0] = k2;
        if (tcc != 0u) {
            set3(a, 0.0f, 1.0f, 0.0f);
            sc[1] = k2;
        }
    } else if (tfx == 1u) {
        set3(rgb, 1.0f, 0.0f, 0.0f);
        if (tcc != 0u) set3(a, 1.0f, 0.0f, 0.0f);
    } else if (tfx == 2u) {
        set3(rgb, 0.0f, 1.0f, 1.0f);
        sc[0] = k2;
        if (tcc != 0u) set3(a, 1.0f, 0.0f, 1.0f);
    } else {
        set3(rgb, 0.0f, 1.0f, 1.0f);
        sc[0] = k2;
        if (tcc != 0u) set3(a, 1.0f, 0.0f, 0.0f);
    }
    const uint32_t atst = (fl >> 4) & 7u;
    const float aref = static_cast<float>((fl >> 8) & 0xffu);
    float at[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    auto set4 = [&](float x, float y, float z, float q) { at[0] = x, at[1] = y, at[2] = z, at[3] = q; };
    if (atst == 0u) set4(0.0f, 0.0f, 0.0f, 1.0f);
    else if (atst == 2u) set4(aref, -1.0f, 0.0f, 1e-30f);
    else if (atst == 3u) set4(aref, -1.0f, 0.0f, 0.0f);
    else if (atst == 4u) set4(aref, 0.0f, -1.0f, -0.49999997f);
    else if (atst == 5u) set4(aref, 1.0f, 0.0f, 0.0f);
    else if (atst == 6u) set4(aref, 1.0f, 0.0f, 1e-30f);
    else if (atst == 7u) set4(aref, 0.0f, 1.0f, 0.5f);
    const float fa[4] = {rgb[0], rgb[1], rgb[2], tm}, fb[4] = {a[0], a[1], a[2], ta}, scl[4] = {sc[0], sc[1], static_cast<float>(mips - 1), 0.0f};
    std::memcpy(t.v[0], lod, sizeof lod);
    std::memcpy(t.v[1], fa, sizeof fa);
    std::memcpy(t.v[2], fb, sizeof fb);
    std::memcpy(t.v[3], scl, sizeof scl);
    std::memcpy(t.v[4], at, sizeof at);
    return t;
}
// the blocks' locations and sizes (the compiler's: at least the structs')
struct BlockLoc {
    uint32_t loc = 0, size = 0;
    bool found = false;
};

// ((2026-12-26, the GPU's vertices) RAC1_WIIU_MOBY_CTX, default 0) the mobys' second form (mrp_moby_backend.inc, mrp_moby_ctx.vert / .frag): its
// shaders [0] with the alpha test, [1] without (one vertex shader), the places of its blocks - none of the first form's: both stay bound
using mrpm::CtxBlock;
struct alignas(16) CtxPixelBlock {  // mrp_moby_ctx.frag's MobyCtxPixel
    float fog_col[4];
    float fl[4];
    MobyTermsBlock terms;
};
static_assert(sizeof(CtxPixelBlock) == 112);
constexpr uint32_t kCtxRowBytes = 16;  // (a matrix: three rows)
WHBGfxShaderGroup g_ctx_sh{}, g_ctx_more[4]{};
const GX2PixelShader* g_ctx_ps[2][2] = {};  // [mip mode][no pixel fails the alpha test]
// ((2026-12-27) RAC1_WIIU_MOBY_MOD, default 1) of the last (every mip, no pixel fails), the texture times the colour alone: most of what a moby shows
const GX2PixelShader* g_ctx_mod = nullptr;
bool ctx_modulates(uint32_t word) { return (word & 0xfu) == 0x8u; }  // (a texture; TFX MODULATE; TCC RGBA)
bool g_ctx_ok = false;
bool g_ctx_be = false;  // (its matrices' block written as the CPU has it: ctx_big_endian)
uint32_t g_ctx_loc = 0, g_ctx_mats_loc = 0, g_ctx_pixel_loc = 0;
using mrpm::kCtxYes, mrpm::kCtxTintRow, mrpm::kCtxLightSign, mrpm::kCtxLightSum, mrpm::kCtxSub, mrpm::kCtxMesh;
uint64_t g_ctx_no[mrpm::kCtxNoN] = {};  // (counted, on the log every 120 calls)
uint64_t g_ctx_draws = 0, g_ctx_runs = 0, g_ctx_old = 0, g_ctx_turns = 0, g_ctx_parts = 0, g_ctx_meshes = 0, g_ctx_mat_n = 0, g_ctx_q2_n = 0, g_ctx_px = 0, g_ctx_mobys = 0, g_ctx_steps = 0, g_ctx_mod_tris = 0;
}  // namespace

// orig: (host) see mrp_moby_backend.inc
__attribute__((noinline)) int mrpm::ctx_fill(const float* clip, const float* rows, const float* light, const float* sub, bool clipping, const CtxProj& p, CtxBlock& c) {
    uint32_t tint[4];
    std::memcpy(tint, light + 28, sizeof tint);
    if (((tint[0] ^ 0x47800000u) | (tint[1] ^ 0x47800000u) | (tint[2] ^ 0x47800000u) | (tint[3] ^ 0x47800000u)) & 0xffffff00u) return kCtxTintRow;
    float reach[3];  // (each direction's largest, the record's row 6 with it)
    for (int i = 0; i < 3; ++i) {
        const float k = __builtin_fabsf(light[24 + i]);
        reach[i] = (__builtin_fabsf(light[i]) + __builtin_fabsf(light[4 + i]) + __builtin_fabsf(light[8 + i])) * (k > 1.0f ? k : 1.0f);
        c.light[6][i] = -k;
    }
    c.light[6][3] = 0.0f;
    for (int l = 0; l < 3; ++l) {
        const float a = light[12 + l], b = light[16 + l], d = light[20 + l];
        if (!(a >= 0.0f && b >= 0.0f && d >= 0.0f)) return kCtxLightSign;
        if (!(reach[0] * a + reach[1] * b + reach[2] * d < 250.0f)) return kCtxLightSum;
    }
    if (!(light[15] == 0.0f && light[19] == 0.0f && light[23] == 0.0f)) return kCtxLightSign;  // (the alpha: the row 7's alone)
    uint32_t to255;
    float k255 = 0.0f;
    to255 = 0x3b808081u;  // 1 / 255 as the shaders have it (the compiler's constant: to the nearest)
    std::memcpy(&k255, &to255, 4);
    for (int l = 0; l < 4; ++l) {
        c.add[l] = 0.0f;
        if (sub == nullptr) continue;
        if (!(sub[l] >= 0.0f && sub[l] < 256.0f)) return kCtxSub;
        c.add[l] = static_cast<float>(static_cast<int32_t>(sub[l])) * k255;
    }
    std::memcpy(c.clip, clip, sizeof c.clip);
    for (int r = 0; r < 4; ++r) c.w[r] = rows[4 * r + 3];
    std::memcpy(c.light, light, 6 * sizeof c.light[0]);
    const uint32_t one = 1, two = 2;  // (integers: the matrix's other rows)
    std::memcpy(&c.light[0][3], &one, 4);
    std::memcpy(&c.light[1][3], &two, 4);
    std::memcpy(c.tint, light + 28, 3 * sizeof(float));
    c.tint[3] = static_cast<float>(tint[3] & 0xffu) * (1.0f / 128.0f);
    c.misc[0] = p.proj;
    c.misc[1] = clipping ? 1.0f : 0.0f;  // (the fog of each vertex's own w; else the moby's)
    c.misc[2] = clipping ? p.offset_w : rows[15] + p.offset_w;
    c.misc[3] = p.fog_min;
    c.misc2[0] = p.proj * (1.0f / 4096.0f);
    c.misc2[1] = sub != nullptr ? 0.0f : k255;
    c.misc2[2] = 65536.0f;
    c.misc2[3] = 0.0f;
    return kCtxYes;
}

namespace {

// orig: (host) a mesh's matrices from its moby's joints (`count` of them), three rows of four each as mrp_moby_ctx.vert reads them: a joint's,
// or mrp_moby.vert's blend - by paired singles, the products and the sums one by one, each rounded (between a GpuFloats' two ends). `lines`:
// `out` begins a line of the cache and has room for an even number of matrices: each line is zeroed in the cache before it is written, not
// read from memory
// `ones`: the joints of those of one, a byte each (0xff: none); null: `m`'s
__attribute__((noinline)) void ctx_mats_fill(const mrpm::CtxMat* m, const mrpm::CtxMesh& mesh, const MrpMat4* joints, uint32_t count, float* out, bool lines, const uint8_t* ones = nullptr) {
    alignas(32) static constexpr MrpMat4 kNone{};  // (a joint the moby has not)
    static_assert(offsetof(mrpm::CtxMat, weight) == 4 && sizeof(mrpm::CtxMat) == 16);
// f0 .. f3: the x y of the four rows; f4, f5: their z, two and two. One joint's; the first two's by their weights; the third's added
#define CTX_MAT_ONE             \
    "psq_l 0,0(%[a]),0,0\n\t"   \
    "psq_l 4,8(%[a]),0,0\n\t"   \
    "psq_l 1,16(%[a]),0,0\n\t"  \
    "psq_l 5,24(%[a]),0,0\n\t"  \
    "psq_l 2,32(%[a]),0,0\n\t"  \
    "psq_l 6,40(%[a]),0,0\n\t"  \
    "ps_merge00 4,4,5\n\t"      \
    "psq_l 3,48(%[a]),0,0\n\t"  \
    "psq_l 7,56(%[a]),0,0\n\t"  \
    "ps_merge00 5,6,7\n\t"
#define CTX_MAT_TWO             \
    "psq_l 8,4(%[m]),0,0\n\t"   \
    "psq_l 0,0(%[a]),0,0\n\t"   \
    "psq_l 1,16(%[a]),0,0\n\t"  \
    "psq_l 2,32(%[a]),0,0\n\t"  \
    "ps_muls0 0,0,8\n\t"        \
    "psq_l 3,48(%[a]),0,0\n\t"  \
    "ps_muls0 1,1,8\n\t"        \
    "psq_l 4,8(%[a]),0,0\n\t"   \
    "ps_muls0 2,2,8\n\t"        \
    "psq_l 5,24(%[a]),0,0\n\t"  \
    "ps_muls0 3,3,8\n\t"        \
    "psq_l 6,40(%[a]),0,0\n\t"  \
    "ps_merge00 4,4,5\n\t"      \
    "psq_l 7,56(%[a]),0,0\n\t"  \
    "psq_l 9,0(%[b]),0,0\n\t"   \
    "ps_muls0 4,4,8\n\t"        \
    "psq_l 10,16(%[b]),0,0\n\t" \
    "ps_merge00 5,6,7\n\t"      \
    "psq_l 11,32(%[b]),0,0\n\t" \
    "ps_muls1 9,9,8\n\t"        \
    "psq_l 12,48(%[b]),0,0\n\t" \
    "ps_muls1 10,10,8\n\t"      \
    "psq_l 6,8(%[b]),0,0\n\t"   \
    "ps_muls1 11,11,8\n\t"      \
    "psq_l 7,24(%[b]),0,0\n\t"  \
    "ps_add 0,0,9\n\t"          \
    "psq_l 13,40(%[b]),0,0\n\t" \
    "ps_add 1,1,10\n\t"         \
    "psq_l 9,56(%[b]),0,0\n\t"  \
    "ps_add 2,2,11\n\t"         \
    "ps_merge00 6,6,7\n\t"      \
    "ps_muls1 12,12,8\n\t"      \
    "ps_merge00 7,13,9\n\t"     \
    "ps_muls0 5,5,8\n\t"        \
    "ps_muls1 6,6,8\n\t"        \
    "ps_muls1 7,7,8\n\t"        \
    "ps_add 3,3,12\n\t"         \
    "ps_add 4,4,6\n\t"          \
    "ps_add 5,5,7\n\t"
#define CTX_MAT_THIRD           \
    "psq_l 8,12(%[m]),1,0\n\t"  \
    "psq_l 9,0(%[c]),0,0\n\t"   \
    "psq_l 10,16(%[c]),0,0\n\t" \
    "psq_l 11,32(%[c]),0,0\n\t" \
    "ps_muls0 9,9,8\n\t"        \
    "psq_l 12,48(%[c]),0,0\n\t" \
    "ps_muls0 10,10,8\n\t"      \
    "psq_l 6,8(%[c]),0,0\n\t"   \
    "ps_muls0 11,11,8\n\t"      \
    "psq_l 7,24(%[c]),0,0\n\t"  \
    "ps_add 0,0,9\n\t"          \
    "psq_l 13,40(%[c]),0,0\n\t" \
    "ps_add 1,1,10\n\t"         \
    "psq_l 9,56(%[c]),0,0\n\t"  \
    "ps_add 2,2,11\n\t"         \
    "ps_merge00 6,6,7\n\t"      \
    "ps_muls0 12,12,8\n\t"      \
    "ps_merge00 7,13,9\n\t"     \
    "ps_muls0 6,6,8\n\t"        \
    "ps_muls0 7,7,8\n\t"        \
    "ps_add 3,3,12\n\t"         \
    "ps_add 4,4,6\n\t"          \
    "ps_add 5,5,7\n\t"
// ... written: (R0, Tx), (R1, Ty), (R2, Tz)
#define CTX_MAT_OUT             \
    "psq_st 0,0(%[o]),0,0\n\t"  \
    "ps_merge00 6,4,3\n\t"      \
    "psq_st 1,16(%[o]),0,0\n\t" \
    "ps_merge11 7,4,3\n\t"      \
    "psq_st 6,8(%[o]),0,0\n\t"  \
    "psq_st 7,24(%[o]),0,0\n\t" \
    "psq_st 2,32(%[o]),0,0\n\t" \
    "psq_st 5,40(%[o]),0,0"
#define CTX_MAT_REGS "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "fr12", "fr13", "memory"
    const auto at = [&](uint32_t j) { return j < count ? joints + j : &kNone; };
    const auto line = [&](uint32_t k) {  // (two matrices: three lines)
        if (!lines || (k & 1u) != 0) return;
        for (uint32_t o = 0; o < 96; o += 32) __asm__ volatile("dcbz %0,%1" : : "b"(o), "r"(out) : "memory");
    };
    uint32_t k = 0;
    for (; k < mesh.ones; ++k, ++m, out += 12) {
        line(k);
        __asm__ volatile(CTX_MAT_ONE CTX_MAT_OUT : : [a] "b"(ones != nullptr ? at(ones[k]) : m->n != 0 ? at(m->joint[0]) : &kNone), [o] "b"(out) : CTX_MAT_REGS);
    }
    for (; k < mesh.ones + mesh.twos; ++k, ++m, out += 12) {
        line(k);
        __asm__ volatile(CTX_MAT_TWO CTX_MAT_OUT : : [a] "b"(at(m->joint[0])), [b] "b"(at(m->joint[1])), [m] "b"(m), [o] "b"(out) : CTX_MAT_REGS);
    }
    for (; k < mesh.mats; ++k, ++m, out += 12) {
        line(k);
        __asm__ volatile(CTX_MAT_TWO CTX_MAT_THIRD CTX_MAT_OUT
                         : : [a] "b"(at(m->joint[0])), [b] "b"(at(m->joint[1])), [c] "b"(at(m->joint[2])), [m] "b"(m), [o] "b"(out) : CTX_MAT_REGS);
    }
#undef CTX_MAT_ONE
#undef CTX_MAT_TWO
#undef CTX_MAT_THIRD
#undef CTX_MAT_OUT
#undef CTX_MAT_REGS
}
// orig: (host) the rows after a mesh's matrices (`out`: theirs, made): per mrpm::CtxQ2 the Q of its slot - mrp_moby.vert's: the position by its
// matrix, truncated, its low 16 bits, their w by the VU1 rows' (`w`) - times the vertex's own B+292 x, and that / 4096; then the row of the
// vertices without one. Between a GpuFloats' two ends. `lines`: as for the matrices, from the last of their lines on
__attribute__((noinline)) void ctx_q2_fill(const mrpm::CtxQ2* q, const mrpm::CtxMesh& mesh, const float* w, float proj, float* out, bool lines) {
    float* o = out + 12 * mesh.mats;
    const float* zeroed = out + 12 * ((mesh.mats + 1u) & ~1u);
    const float k = 1.0f / 4096.0f;
    for (uint32_t i = 0; i <= mesh.q2s; ++i, ++q, o += 4) {
        if (lines && o >= zeroed) {
            __asm__ volatile("dcbz 0,%0" : : "r"(o) : "memory");
            zeroed = o + 8;
        }
        float f = proj;
        if (i < mesh.q2s) {
            const float* const m = out + 12 * q->mat;
            float w2 = w[3];
            for (int c = 0; c < 3; ++c) {
                float a = m[c] * q->pos[0];
                a = a + m[4 + c] * q->pos[1];
                a = a + m[8 + c] * q->pos[2];
                a = a + m[4 * c + 3];
                w2 = w2 + w[c] * static_cast<float>(static_cast<int16_t>(static_cast<int32_t>(a)));
            }
            f = proj * (proj * (1.0f / w2));
        }
        o[0] = f;
        o[1] = f * k;
        if (!lines) o[2] = o[3] = 0.0f;
    }
}

// ((2026-12-27) RAC1_WIIU_POSE_HERE) the ring the poses' blocks are made in, by the game's thread and those that share its poses, a scene after another. A scene is drawn by
// the host frame after its own and read by the GPU up to two frames later; none has more than a fifth of the ring: it comes round to a block
// four scenes later at the soonest. (A scene's part 2.4 MB: the second Veldin's first place wants 1.7, and found no room for a third of its
// mobys in the 1.2 it had)
constexpr uint32_t kPoseRing = 12u << 20, kPoseScene = kPoseRing / 5;
uint8_t* g_pose_ring = nullptr;
// (in the GPU's steps of 256 bytes: the place the next block goes to in the high half, what this scene has had in the low one)
volatile uint32_t g_pose_at = 0;
static_assert(kPoseRing / GX2_UNIFORM_BLOCK_ALIGNMENT <= 0xffffu);
uint64_t g_pose_full = 0, g_pose_cmp = 0, g_pose_diff = 0;
uint32_t g_ctx_here = 0;  // (the matrices drawn so, of g_ctx_mat_n)
uint32_t pose_rows(const mrpm::CtxMesh& M) { return (std::max(M.rows() * kCtxRowBytes, ((M.mats + 1u) & ~1u) * 3u * kCtxRowBytes) + 31u) & ~31u; }  // (bytes, the joints after them)
uint8_t* pose_room(uint32_t bytes) {  // (null: this scene has had its part)
    constexpr uint32_t kStep = GX2_UNIFORM_BLOCK_ALIGNMENT, kRing = kPoseRing / kStep, kScene = kPoseScene / kStep;
    const uint32_t room = (bytes + kStep - 1u) / kStep;
    while (g_pose_ring != nullptr) {
        const uint32_t was = g_pose_at, off = was >> 16, had = was & 0xffffu;
        const bool round = off + room > kRing;
        const uint32_t skip = round ? kRing - off : 0u, at = round ? 0u : off;  // (what is left before the ring's end: none, when a block ended there)
        if (had + skip + room > kScene) break;
        if (OSCompareAndSwapAtomic(&g_pose_at, was, (at + room) << 16 | (had + skip + room))) return g_pose_ring + at * kStep;
    }
    ++g_pose_full;
    return nullptr;
}
// out of the cache line by line; that they are in memory is waited for once, at the scene's end
inline void pose_out(const void* p, uint32_t bytes) {
    for (uint32_t o = 0; o < bytes; o += 32) __asm__ volatile("dcbf %0,%1" : : "b"(o), "r"(p) : "memory");
}
void words_turn(float* p, uint32_t bytes) {
    auto* const w = reinterpret_cast<uint32_t*>(p);
    for (uint32_t i = 0; i < bytes / 4; ++i) w[i] = __builtin_bswap32(w[i]);
}
}  // namespace

// orig: (host) see mrp_moby_backend.inc
bool mrpm::pose_ready() { return g_pose_ring != nullptr && g_ctx_ok; }
uint64_t mrpm::pose_without_room() { return g_pose_full; }
void mrpm::pose_frame() { g_pose_at = g_pose_at & 0xffff0000u; }
void mrpm::pose_frame_end() {
    if ((g_pose_at & 0xffffu) != 0) __asm__ volatile("sync" : : : "memory");
}
uint32_t mrpm::pose_bytes(const CtxMesh& mesh) { return pose_rows(mesh) + ((mesh.rests + 1u) & ~1u) * 3u * kCtxRowBytes; }
float* mrpm::pose_place(const CtxMesh& mesh) { return reinterpret_cast<float*>(pose_room(pose_rows(mesh) + ((mesh.rests + 1u) & ~1u) * 3u * kCtxRowBytes)); }
void mrpm::pose_fill(const CtxMesh& mesh, const CtxMat* mats, const CtxQ2* q2s, const uint8_t* order, const MrpMat4* joints, uint32_t count, const float* w, float proj, float* p) {
    const uint32_t rows = pose_rows(mesh), bytes = rows + ((mesh.rests + 1u) & ~1u) * 3u * kCtxRowBytes;
    {
        const GpuFloats rules;
        ctx_mats_fill(mats, mesh, joints, count, p, true, order);
        ctx_q2_fill(q2s, mesh, w, proj, p, true);
        if (mesh.rests != 0) {
            CtxMesh rest;
            rest.ones = rest.mats = mesh.rests;
            ctx_mats_fill(mats, rest, joints, count, p + rows / 4, true, order + mesh.ones);
        }
    }
    if (!g_ctx_be) words_turn(p, bytes);
    pose_out(p, bytes);
}
const void* mrpm::pose_block(const CtxBlock& c) {
    static_assert(sizeof(CtxBlock) % 32 == 0);
    auto* const p = reinterpret_cast<uint32_t*>(pose_room(sizeof(CtxBlock)));
    if (p == nullptr) return nullptr;
    const auto* const w = reinterpret_cast<const uint32_t*>(&c);
    for (uint32_t i = 0; i < sizeof(CtxBlock) / 4; i += 8) {
        __asm__ volatile("dcbz 0,%0" : : "r"(p + i) : "memory");
        for (uint32_t k = i; k < i + 8; ++k) p[k] = __builtin_bswap32(w[k]);
    }
    pose_out(p, sizeof(CtxBlock));
    return p;
}
void mrpm::pose_block_clip(const void* block, const float* clip) {
    static_assert(offsetof(CtxBlock, clip) == 0 && sizeof(CtxBlock::clip) == 64);
    auto* const p = static_cast<uint32_t*>(const_cast<void*>(block));
    uint32_t w[16];
    std::memcpy(w, clip, sizeof w);
    for (uint32_t i = 0; i < 16; i += 8) {
        __asm__ volatile("dcbz 0,%0" : : "r"(p + i) : "memory");
        for (uint32_t k = i; k < i + 8; ++k) p[k] = __builtin_bswap32(w[k]);
    }
    pose_out(p, sizeof w);
}
void mrpm::pose_clips_end() { __asm__ volatile("sync" : : : "memory"); }
bool mrpm::pose_block_same(const void* block, const CtxBlock& c) {
    const auto *const p = static_cast<const uint32_t*>(block), *const w = reinterpret_cast<const uint32_t*>(&c);
    for (uint32_t i = 0; i < sizeof(CtxBlock) / 4; ++i)
        if (__builtin_bswap32(p[i]) != w[i]) return false;
    return true;
}
void mrpm::pose_joint(const float* block, const CtxMesh& mesh, uint32_t k, MrpMat4& out) {
    float r[12];
    std::memcpy(r, k < mesh.ones ? block + 12 * k : block + pose_rows(mesh) / 4 + 12 * (k - mesh.ones), sizeof r);
    if (!g_ctx_be) words_turn(r, sizeof r);
    out.r[0] = MrpVec4{r[0], r[1], r[2], 0.0f};
    out.r[1] = MrpVec4{r[4], r[5], r[6], 0.0f};
    out.r[2] = MrpVec4{r[8], r[9], r[10], 0.0f};
    out.r[3] = MrpVec4{r[3], r[7], r[11], 1.0f};
}

namespace {
// what a draw of the second form reads of its texture's word and of its batch
struct CtxPixelKey {
    uint32_t word = 0, fl = 0;
    int32_t layer = -2;  // -1: the vertices'
    uint32_t fog = 0;    // 1 FGE
    int32_t w = 0, h = 0;  // the bound array's size (mip mode 1, every mip by the derivatives; mode 0, the GS's own level: 0)
    bool operator==(const CtxPixelKey& o) const { return word == o.word && fl == o.fl && layer == o.layer && fog == o.fog && w == o.w && h == o.h; }
};
constexpr uint32_t kCtxWordAuto = ~0x003ffff0u;  // (what mip mode 1 reads of the word: not MXL, LCM, L, K)
// orig: (host) its MobyCtxPixel (`all`: no pixel fails the alpha test or goes with it) (between a GpuFloats' two ends)
__attribute__((noinline)) void ctx_pixel_fill(const CtxPixelKey& k, bool all, const float* fog_col, CtxPixelBlock& c) {
    std::memcpy(c.fog_col, fog_col, sizeof c.fog_col);
    const uint32_t to255 = 0x3b808081u;
    if (k.fog != 0) std::memcpy(&c.fl[0], &to255, 4);
    else c.fl[0] = 0.0f;
    c.fl[1] = k.fog != 0 ? 0.0f : 1.0f;
    c.fl[2] = k.layer < 0 ? 1.0f : 0.0f;
    c.fl[3] = k.layer < 0 ? 0.0f : static_cast<float>(k.layer);
    c.terms = moby_terms_cpu(k.word, 0, k.fl);
    if (k.w != 0) {  // (RAC1_EVERY_MIP's vLod)
        c.terms.v[0][0] = static_cast<float>(k.w);
        c.terms.v[0][1] = static_cast<float>(k.h);
        c.terms.v[0][2] = c.terms.v[3][2];
        c.terms.v[0][3] = 0.0f;
    }
    if (all)
        for (float& x : c.terms.v[4]) x = 0.0f;
}
BlockLoc g_frame_loc, g_normals_loc, g_joints_loc, g_draw_loc, g_pixel_loc;
uint32_t g_sampler_loc = 0;
bool g_sampler_ok = false;
GX2Sampler g_samplers[2][16];  // [mip mode][TEX1 / CLAMP bits: 0 MMAG linear, 1 MMIN linear, 2 wrap s, 3 wrap t]
GX2Sampler g_mod_samplers[8][16];  // (g_ctx_mod's) [the texture's levels - 1][...]: mip mode 1's, no level past the texture's own

// The uniform blocks, appended to a ring in MEM2 (gs_draw_gx2.cpp's): before the ring wraps over what the GPU may still read
// the CPU waits for it (GX2DrawDone) only if the current frame's allocations exceed half the ring.
const bool g_ring_nowait = std::getenv("RAC1_WIIU_RING_NOWAIT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_RING_NOWAIT")) != 0;
constexpr uint32_t kRingBytes = 32u << 20;  // ((2026-11-10) 16 -> 32 MB: a display list may take a quarter - Kalebo's ~2,400 draws and their joints were past 4 MB and drawn without one)
uint8_t* g_ring = nullptr;
uint32_t g_ring_off = 0;
Gx2RingUse g_ring_use;  // (Gx2RingUse: this host frame's bytes and the frame before's)
uint64_t g_ring_wraps = 0;
bool g_ring_stale = false;  // (Gx2Perf::ub_bulk: the ring wrapped since its GPU caches were last invalidated)
// ((2026-11-02) RAC1_WIIU_MOBY_DL) the draws being recorded into a display list: a wrap that must wait for the GPU gives no block
// instead (GX2DrawDone would write its flush into the list and wait for a list nothing has sent: the console hangs)
bool g_recording = false;
uint64_t g_rec_nowrap = 0;  // (blocks refused so)
void* ring_alloc(uint32_t bytes) {
    uint32_t off = (g_ring_off + GX2_UNIFORM_BLOCK_ALIGNMENT - 1) & ~(GX2_UNIFORM_BLOCK_ALIGNMENT - 1);
    if (bytes > kRingBytes) return nullptr;
    if (off + bytes > kRingBytes) {
        if (g_recording && (!g_ring_nowait || g_ring_use.must_wait(kRingBytes) ||
                            g_ring_use.cur + (kRingBytes - g_ring_off) + bytes + (g_gx2_in_flight > 1 ? g_ring_use.prev : 0u) > (kRingBytes >> 1))) {
            ++g_rec_nowrap;
            return nullptr;
        }
        g_ring_use.cur += (kRingBytes - g_ring_off) + bytes;
        if (!g_ring_nowait || g_ring_use.must_wait(kRingBytes)) {
            GX2DrawDone();
            g_ring_use.waited(bytes);
        }
        off = 0;
        ++g_ring_wraps;
        g_ring_stale = true;
    } else {
        g_ring_use.cur += (off - g_ring_off) + bytes;
    }
    g_ring_off = off + bytes;
    return g_ring + off;
}
// ((2026-10-28) Gx2Perf::ub_bulk, as mrp_world_gx2.cpp's) the whole ring's GPU caches invalidated once a call (before its first draw) and
// after a wrap, in place of a GX2Invalidate per block (two a draw command: its joints' and its own)
void ring_gpu_invalidate() {
    if (!g_gx2_perf.ub_bulk || g_ring == nullptr) return;
    GX2Invalidate(GX2_INVALIDATE_MODE_UNIFORM_BLOCK, g_ring, kRingBytes);
    if (g_pose_ring != nullptr) GX2Invalidate(GX2_INVALIDATE_MODE_UNIFORM_BLOCK, g_pose_ring, kPoseRing);
    g_ring_stale = false;
}
// a block written in the ring out of the CPU's cache
void block_out(void* p, uint32_t size) {
    if (g_gx2_perf.ub_bulk) {  // (... alone; the GPU's emptied by the call: ring_gpu_invalidate)
        DCFlushRange(p, size);
        if (g_ring_stale) ring_gpu_invalidate();
    } else {
        GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_UNIFORM_BLOCK), p, size);
    }
}
// a block of `size` bytes holding `data` (`bytes` of it; the rest left as it is: never read), written out of the CPU's cache.
// The shaders' blocks are read by the GPU as little-endian words: written with each 32-bit word swapped (`vertex`: any block; testing:
// RAC1_WIIU_MRP_PSWAP=0 the pixel shader's block as the PPC writes it)
void* block_of(const void* data, uint32_t bytes, uint32_t size, bool vertex) {
    void* p = ring_alloc(size);
    if (p == nullptr) return nullptr;
    const uint32_t n = std::min(bytes, size);
    // ((2026-11-09) the whole lines written zeroed in the cache first (dcbz; the ring's blocks 256-byte aligned): not read from memory before
    // being overwritten - ~2,300 draw blocks of ~300 bytes a frame on Kerwan, block_of ~3 ms of the main thread)
    for (uint32_t o = 0; o + 32 <= n; o += 32) __asm__ volatile("dcbz 0,%0" : : "r"(static_cast<uint8_t*>(p) + o) : "memory");
    if (vertex) {
        const auto* src = static_cast<const uint8_t*>(data);
        auto* dst = static_cast<uint32_t*>(p);
        for (uint32_t i = 0; i + 4 <= n; i += 4) {
            uint32_t w;
            std::memcpy(&w, src + i, 4);
            dst[i / 4] = __builtin_bswap32(w);
        }
    } else {
        std::memcpy(p, data, n);
    }
    block_out(p, size);
    return p;
}

void* mem_alloc(uint32_t bytes, uint32_t align) { return MEMAllocFromDefaultHeapEx(std::max<uint32_t>(bytes, 4), static_cast<int32_t>(align)); }
void mem_free(void*& p) {
    if (p != nullptr) MEMFreeToDefaultHeap(p);
    p = nullptr;
}

// ---- the level's data on the GPU ----------------------------------------------------------------------------------------

// its vertices and indices: what was copied (a prefix of the level's, which the frames append to), the buffers' room
struct Geometry {
    uint64_t loads = ~0ull, table_hash = 0;
    void* vb = nullptr;
    void* ib = nullptr;
    size_t v_cap = 0, i_cap = 0;  // (elements)
    size_t v_count = 0, i_count = 0;
    // (RAC1_WIIU_MOBY_CTX) the second form's; `ctx_off`: no memory for them, the level drawn in the first
    void* cvb = nullptr;
    void* cib = nullptr;
    size_t cv_cap = 0, ci_cap = 0;
    size_t cv_count = 0, ci_count = 0;
    bool ctx_off = false;
} g_geo;

// the level's vertices / indices from `from` on copied (the buffers made larger first when they must: the GPU waited for)
// (`room`: what it may grow to)
bool geo_copy(void*& buf, size_t& cap, size_t from, size_t count, const void* src, size_t elem, uint32_t align, size_t room) {
    if (count > cap) {
        size_t ncap = room >= count ? room : std::max<size_t>(count + count / 2, 4096);
        if (from == 0 && buf != nullptr) {
            // Free the old buffer before allocating the new one when no prefix needs to be preserved,
            // avoiding holding both buffers in MEM2 simultaneously across a level change.
            GX2DrawDone();
            mem_free(buf);
            cap = 0;
        }
        void* nb = mem_alloc(static_cast<uint32_t>(ncap * elem), align);
        if (nb == nullptr) return false;
        if (buf != nullptr) {
            GX2DrawDone();  // (the old buffer may still be read)
            if (from > 0) std::memcpy(nb, buf, from * elem);
            mem_free(buf);
        }
        buf = nb;
        cap = ncap;
        if (from > 0) GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, buf, static_cast<uint32_t>(from * elem));
    }
    if (count > from) {
        uint8_t* dst = static_cast<uint8_t*>(buf) + from * elem;
        std::memcpy(dst, static_cast<const uint8_t*>(src) + from * elem, (count - from) * elem);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, dst, static_cast<uint32_t>((count - from) * elem));
    }
    return true;
}
void geo_sync(const mrpm::LevelView& L) {
    const std::vector<mrpm::GpuVertex>& v = *L.verts;
    const std::vector<uint32_t>& ix = *L.indices;
    bool fresh = L.loads != g_geo.loads || L.table_hash != g_geo.table_hash || v.size() < g_geo.v_count || ix.size() < g_geo.i_count ||
                 L.ctx_verts->size() < g_geo.cv_count || L.ctx_indices->size() < g_geo.ci_count;
    if (fresh) {  // (dropped and built again: everything copied anew, once the GPU is done with the frames drawn from it)
        GX2DrawDone();
        g_geo.loads = L.loads;
        g_geo.table_hash = L.table_hash;
        g_geo.v_count = g_geo.i_count = 0;
        g_geo.cv_count = g_geo.ci_count = 0;
        g_geo.ctx_off = false;
    }
    if (v.size() == g_geo.v_count && ix.size() == g_geo.i_count) return;
    if (g_ctx_ok && !g_geo.ctx_off && (L.ctx_verts->size() != g_geo.cv_count || L.ctx_indices->size() != g_geo.ci_count)) {
        if (geo_copy(g_geo.cvb, g_geo.cv_cap, g_geo.cv_count, L.ctx_verts->size(), L.ctx_verts->data(), sizeof(mrpm::CtxVertex), GX2_VERTEX_BUFFER_ALIGNMENT, L.room_verts) &&
            geo_copy(g_geo.cib, g_geo.ci_cap, g_geo.ci_count, L.ctx_indices->size(), L.ctx_indices->data(), sizeof(uint16_t), GX2_INDEX_BUFFER_ALIGNMENT, L.room_indices)) {
            g_geo.cv_count = L.ctx_verts->size();
            g_geo.ci_count = L.ctx_indices->size();
            static uint64_t said = ~0ull;
            if (said != L.loads) {
                said = L.loads;
                std::printf("[wiiu] mrp_moby_gx2: the second form, level %d so far: %zu meshes, %zu vertices (the first's %zu), %zu indices (%zu), %zu matrices, %zu second factors, "
                            "%zu steps of %zu textures\n", L.id,
                            L.ctx_meshes->size(), L.ctx_verts->size(), v.size(), L.ctx_indices->size(), ix.size(), L.ctx_mats->size(), L.ctx_q2s->size(), L.ctx_steps->size(), L.ctx_looks->size());
            }
        } else {
            std::printf("[wiiu] mrp_moby_gx2: no memory for the second form's %zu vertices / %zu indices: drawn in the first\n", L.ctx_verts->size(), L.ctx_indices->size());
            g_geo.ctx_off = true;
        }
    }
    // (indices first refer to vertices appended with them: both copied before a draw reads them)
    if (!geo_copy(g_geo.vb, g_geo.v_cap, g_geo.v_count, v.size(), v.data(), sizeof(mrpm::GpuVertex), GX2_VERTEX_BUFFER_ALIGNMENT, L.room_verts) ||
        !geo_copy(g_geo.ib, g_geo.i_cap, g_geo.i_count, ix.size(), ix.data(), sizeof(uint32_t), GX2_INDEX_BUFFER_ALIGNMENT, L.room_indices)) {
        std::printf("[wiiu] mrp_moby_gx2: no memory for the level's %zu vertices / %zu indices\n", v.size(), ix.size());
        g_geo.v_count = g_geo.i_count = 0;
        g_geo.loads = ~0ull;
        return;
    }
    g_geo.v_count = v.size();
    g_geo.i_count = ix.size();
}
void geo_free() {
    mem_free(g_geo.vb);
    mem_free(g_geo.ib);
    mem_free(g_geo.cvb);
    mem_free(g_geo.cib);
    g_geo = Geometry{};
}

// its texture arrays (one per bucket), made at the level's first draw
struct Textures {
    uint64_t loads = ~0ull;
    std::vector<pack::Image> owners;
    std::vector<GX2Texture> arrays;
    std::vector<std::vector<uint8_t>> least, most;  // (per array and layer: the least and the most alpha of its texels, every level's - RAC1_WIIU_MOBY_ONCE)
} g_tex;
GX2Texture g_white{};  // a 1 x 1 array of one white layer (a batch without an array: the shader's white texture or none)

void tex_free_one(GX2Texture& t) {
    mem_free(t.surface.image);
    mem_free(t.surface.mipmaps);
    t = GX2Texture{};
}
void tex_free() {
    for (size_t i = 0; i < g_tex.arrays.size(); ++i)
        if (i >= g_tex.owners.size() || !g_tex.owners[i]) tex_free_one(g_tex.arrays[i]);
    g_tex.owners.clear();
    g_tex.arrays.clear();
    g_tex.least.clear();
    g_tex.most.clear();
    g_tex.loads = ~0ull;
}

// a w x h x layers RGBA8 array texture of `levels` mips (tiled as GX2 chooses), its memory allocated (nothing written)
bool tex_make(GX2Texture& t, uint32_t w, uint32_t h, uint32_t layers, uint32_t levels, GX2TileMode tile) {
    t = GX2Texture{};
    GX2Surface& s = t.surface;
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D_ARRAY;
    s.width = w;
    s.height = h;
    s.depth = layers;
    s.mipLevels = levels;
    s.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    s.aa = GX2_AA_MODE1X;
    s.use = GX2_SURFACE_USE_TEXTURE;
    s.tileMode = tile;
    s.swizzle = 0;
    t.viewFirstMip = 0;
    t.viewNumMips = levels;
    t.viewFirstSlice = 0;
    t.viewNumSlices = layers;
    // (the texels' bytes R, G, B, A in memory: what the GPU's R8_G8_B8_A8 reads as R ... A; RAC1_WIIU_MRP_TEXSWAP=1 (testing) reverses
    // them, should GX2CopySurface or the format read the words the other way)
    static const bool swap = std::getenv("RAC1_WIIU_MRP_TEXSWAP") != nullptr && std::getenv("RAC1_WIIU_MRP_TEXSWAP")[0] == '1';
    t.compMap = swap ? GX2_COMP_MAP(GX2_SQ_SEL_A, GX2_SQ_SEL_B, GX2_SQ_SEL_G, GX2_SQ_SEL_R) : GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
    GX2CalcSurfaceSizeAndAlignment(&s);
    GX2InitTextureRegs(&t);
    s.image = mem_alloc(s.imageSize, s.alignment);
    if (s.image == nullptr) return false;
    if (s.mipmapSize > 0) {
        s.mipmaps = mem_alloc(s.mipmapSize, s.alignment);
        if (s.mipmaps == nullptr) {
            mem_free(s.image);
            return false;
        }
    }
    // (the GPU writes it: what this memory's last owner left in a core's caches must not be written back later, over the texels - a few 8 x 8
    // blocks of a floor of the Arena's had another texture's in them, in one run or another. Zeroed, that no core keeps a line of it, and out)
    // (testing: RAC1_WIIU_TEX_FILL=255 - an emulator that takes a texture from this memory again, where its own GPU never wrote it, shows it white)
    static const int fill = std::getenv("RAC1_WIIU_TEX_FILL") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_TEX_FILL")) : 0;
    std::memset(s.image, fill, s.imageSize);
    DCFlushRange(s.image, s.imageSize);
    if (s.mipmapSize > 0) {
        std::memset(s.mipmaps, fill, s.mipmapSize);
        DCFlushRange(s.mipmaps, s.mipmapSize);
    }
    return true;
}

// orig: (host) the least and the most alpha of a texture level's texels (R, G, B, A in memory), taken into `least` and `most`
void alpha_bounds(const std::vector<uint32_t>& px, uint8_t& least, uint8_t& most) {
    uint32_t lo = px.empty() ? 0u : least, hi = px.empty() ? 0xffu : most;
    const auto* const b = reinterpret_cast<const uint8_t*>(px.data());
    for (size_t k = 0; k < px.size(); ++k) {
        const uint32_t a = b[4 * k + 3];
        lo = std::min(lo, a);
        hi = std::max(hi, a);
    }
    least = static_cast<uint8_t>(lo);
    most = static_cast<uint8_t>(hi);
}

// (arrays to be made: a new level's, or those added to this one's during play, an import's or a skin's)
bool tex_due(const mrpm::LevelView& L) { return L.loads != g_tex.loads || L.buckets > g_tex.arrays.size(); }

// the level's buckets made: each layer's level decoded (mrpm::bucket_texels) into a linear surface, copied into the array's
// level and slice by the GPU (GX2CopySurface: the tiling and the mips' places are GX2's), the GPU waited for after each array
// (the linear surfaces freed). Changes the GPU's state (the caller sets its context again).
void tex_sync(const mrpm::LevelView& L) {
    if (!tex_due(L)) return;
    GX2DrawDone();  // (the old arrays may still be sampled)
    if (L.loads != g_tex.loads) tex_free();
    g_tex.loads = L.loads;
    const size_t before = g_tex.arrays.size();  // (0: a new level's)
    const auto t0 = std::chrono::steady_clock::now();
    size_t bytes = 0, failed = 0;
    std::vector<uint32_t> px;
    std::vector<void*> temps;
    g_tex.arrays.resize(L.buckets);
    g_tex.least.resize(L.buckets);
    g_tex.most.resize(L.buckets);
    for (size_t bi = before; bi < L.buckets; ++bi) {
        const mrpm::BucketInfo bk = mrpm::bucket_info(bi);
        g_tex.least[bi].assign(bk.layers, 0xff);
        g_tex.most[bi].assign(bk.layers, 0);
        GX2Texture& t = g_tex.arrays[bi];
        if (auto image = mrpm::packed(bi)) {
            t = image->bind();
            g_tex.owners.resize(L.buckets);
            g_tex.least[bi] = image->least;
            g_tex.most[bi] = image->most;
            g_tex.owners[bi] = std::move(image);
            continue;
        }
        if (bk.layers == 0 || bk.levels == 0 || !tex_make(t, bk.w, bk.h, bk.layers, bk.levels, GX2_TILE_MODE_DEFAULT)) {
            tex_free_one(t);
            mrpm::bucket_lost(bi);
            ++failed;
            continue;
        }
        bytes += t.surface.imageSize + t.surface.mipmapSize;
        std::printf("[wiiu] mrp_moby_gx2: array %zu: %ux%u, %u layers, %u levels, %u + %u bytes\n", bi, bk.w, bk.h, bk.layers, bk.levels, t.surface.imageSize,
                    t.surface.mipmapSize);
        std::fflush(stdout);
        for (uint32_t layer = 0; layer < bk.layers; ++layer)
            for (uint32_t l = 0; l < bk.levels; ++l) {
                GX2Surface lin{};
                lin.dim = GX2_SURFACE_DIM_TEXTURE_2D;
                lin.width = std::max(1u, bk.w >> l);
                lin.height = std::max(1u, bk.h >> l);
                lin.depth = 1;
                lin.mipLevels = 1;
                lin.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
                lin.aa = GX2_AA_MODE1X;
                lin.use = GX2_SURFACE_USE_TEXTURE;
                lin.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
                GX2CalcSurfaceSizeAndAlignment(&lin);
                lin.image = mem_alloc(lin.imageSize, lin.alignment);
                if (lin.image == nullptr) {
                    ++failed;
                    continue;
                }
                temps.push_back(lin.image);
                mrpm::bucket_texels(bi, layer, l, px);
                alpha_bounds(px, g_tex.least[bi][layer], g_tex.most[bi][layer]);
                auto* dst = static_cast<uint32_t*>(lin.image);
                for (uint32_t y = 0; y < lin.height && static_cast<size_t>(y + 1) * lin.width <= px.size(); ++y)
                    std::memcpy(dst + static_cast<size_t>(y) * lin.pitch, px.data() + static_cast<size_t>(y) * lin.width, lin.width * 4u);
                GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, lin.image, lin.imageSize);
                GX2CopySurface(&lin, 0, 0, &t.surface, l, layer);
            }
        GX2DrawDone();
        for (void*& p : temps) mem_free(p);
        temps.clear();
        GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, t.surface.image, t.surface.imageSize);
        if (t.surface.mipmaps != nullptr) GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, t.surface.mipmaps, t.surface.mipmapSize);
    }
    std::printf("[wiiu] mrp_moby_gx2: level %d: %zu texture arrays%s, %zu KB (%zu not made) in %.0f ms\n", L.id, g_tex.arrays.size() - before, before != 0 ? " more" : "", bytes / 1024, failed,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    std::fflush(stdout);
}

// ---- the per-call caches ----------------------------------------------------------------------------------------------
// The blocks written for a frame (the TV's call) reused by its next call (the GamePad's): valid while the frame and the ring's
// wraps are the same (a wrap: the GPU waited for and the ring written again from its start)
struct Cache {
    uint64_t serial = ~0ull, wraps = ~0ull;
    std::vector<void*> draws;                      // per draw command: its DrawBlock
    std::vector<void*> terms;                      // ((2026-11-01) RAC1_WIIU_MOBY_UTERMS) per draw command: its MobyTerms block
    std::unordered_map<uint64_t, void*> joints;    // per (first joint, count): the moby's joints block
    void* frame = nullptr;
    void* frame_own = nullptr;                     // (the title menu's boxes: the 4:3 projection whatever the frame's)
    void* normals = nullptr;
    // (RAC1_WIIU_MOBY_CTX) per part: its MobyCtx block; per (first joint, mesh): the mesh's matrices and the VU1 rows' w their second
    // factors are of. kNo: that moby in the first form
    struct Mats {
        const void* p = nullptr;
        float w[4] = {};
    };
    std::vector<const void*> ctx;
    std::unordered_map<uint64_t, Mats> mats;
    // (RAC1_WIIU_MOBY_STEPS) per moby drawn by its mesh's steps (FrameView::mobys): its two contexts, its matrices
    struct Moby {
        const void *ctx = nullptr, *sub = nullptr, *mats = nullptr;
    };
    std::vector<Moby> mobys;
    // ... per state of a batch's pixels: a block for each look (LevelView::ctx_looks) met with it
    struct Pixels {
        uint32_t fl = 0, fog = 0;
        int mm = 0;
        bool all = false;
        std::vector<const void*> of;
    };
    std::vector<Pixels> pixels;  // (its first `pixels_n`)
    size_t pixels_n = 0;
} g_cache;
void cache_reset(uint64_t serial, size_t draws, size_t parts, size_t mobys) {
    g_cache.serial = serial;
    g_cache.wraps = g_ring_wraps;
    g_cache.draws.assign(draws, nullptr);
    g_cache.terms.assign(draws, nullptr);
    g_cache.joints.clear();
    g_cache.frame = g_cache.frame_own = g_cache.normals = nullptr;
    g_cache.ctx.assign(g_ctx_ok ? parts : 0, nullptr);
    g_cache.mats.clear();
    g_cache.mobys.assign(mobys, Cache::Moby{});
    g_cache.pixels_n = 0;
}
void cache_reset(const mrpm::FrameView& F) { cache_reset(F.serial, F.draws->size(), F.parts->size(), F.mobys->size()); }
bool cache_holds(const mrpm::FrameView& F) {
    return F.serial == g_cache.serial && g_ring_wraps == g_cache.wraps && g_cache.draws.size() == F.draws->size() && (!g_ctx_ok || g_cache.ctx.size() == F.parts->size()) &&
           g_cache.mobys.size() == F.mobys->size();
}
const uint32_t kNo = 0;  // (its address: see Cache)

// ---- the second form's blocks (RAC1_WIIU_MOBY_CTX) ----------------------------------------------------------------------

int g_debug = 0;  // (RAC1_WIIU_MRP_DEBUG's mode for this frame: mrp_moby_gx2.h)

// orig: (host) the second form can be drawn with: the pixel shader of the mip mode there, no testing mode (every batch would have the fast pair
// without MobyTerms: what the list's room is counted by), no buffer of its refused
bool ctx_usable() {
    static const bool testing = std::getenv("RAC1_WIIU_MRP_STAGE") != nullptr && std::atoi(std::getenv("RAC1_WIIU_MRP_STAGE")) < 4;
    return g_ctx_ok && !g_geo.ctx_off && !testing && g_debug == 0 && g_ctx_ps[g_gx2_view.moby_mip != 0 ? 1 : 0][0] != nullptr && g_fast_ok[0] && g_render_shade == 0 && !moby_uterms_on();
}
// ... and by the frame's draws: the world's projection, its buffers there
uint64_t g_ctx_off_serial = ~0ull;  // (a frame of too many turns between the forms for its list: the first form's)
bool ctx_frame(const mrpm::FrameView& F) {
    return ctx_usable() && g_ctx_off_serial != F.serial && g_geo.cvb != nullptr && g_geo.cib != nullptr && F.ctx != nullptr && F.mode == 0;
}
bool ctx_key(const mrpm::Key& k) { return !k.caster_only && k.rt == 0 && !k.own_view; }

// orig: (host) a mesh's block from its moby's joints (`count` from `first`): the matrices, the second factors (`w`: the VU1 rows'); null: no room in
// the ring
const void* ctx_mats_make(const mrpm::FrameView& F, const mrpm::LevelView& L, const mrpm::CtxMesh& M, uint32_t first, uint32_t count, const float* w) {
    const size_t all = F.joints->size();
    count = first < all ? static_cast<uint32_t>(std::min<size_t>(count, all - first)) : 0u;
    const MrpMat4* const joints = count != 0 ? F.joints->data() + first : nullptr;
    const mrpm::CtxMat* const mats = L.ctx_mats->data() + M.first_mat;
    const mrpm::CtxQ2* const q2 = L.ctx_q2s->data() + M.first_q2;
    const uint32_t bytes = M.rows() * kCtxRowBytes;
    ++g_ctx_meshes;
    g_ctx_mat_n += M.mats;
    g_ctx_q2_n += M.q2s;
    if (g_ctx_be) {  // (made where it stays, as the CPU has it: the shader turns its bytes, ctx_big_endian)
        void* const p = ring_alloc(std::max(bytes, (M.mats + 1u & ~1u) * 3 * kCtxRowBytes) + 31u & ~31u);
        if (p == nullptr) return nullptr;
        {
            const mrpm::GpuFloats rules;
            ctx_mats_fill(mats, M, joints, count, static_cast<float*>(p), true);
            ctx_q2_fill(q2, M, w, F.proj, static_cast<float*>(p), true);
        }
        block_out(p, bytes);
        return p;
    }
    alignas(32) static float rows[mrpm::kCtxRows * 4];
    {
        const mrpm::GpuFloats rules;
        ctx_mats_fill(mats, M, joints, count, rows, false);
        ctx_q2_fill(q2, M, w, F.proj, rows, false);
    }
    return block_of(rows, bytes, bytes, true);
}

// orig: (host) the two blocks of part `pi` with mesh `mesh`, made at their first use in the frame: false, the first form's (or no room in
// the ring: the caller's first form has none either)
bool ctx_blocks(const mrpm::FrameView& F, const mrpm::LevelView& L, uint32_t pi, int32_t mesh, const void*& ctx, const void*& mats) {
    if (mesh < 0 || static_cast<size_t>(mesh) >= L.ctx_meshes->size() || pi >= g_cache.ctx.size()) {
        ++g_ctx_no[kCtxMesh];
        return false;
    }
    const mrpm::PartGpu& P = (*F.parts)[pi];
    const void*& c = g_cache.ctx[pi];
    if (c == nullptr) {
        static CtxBlock b;
        int why;
        {
            const mrpm::GpuFloats rules;
            why = mrpm::ctx_fill(P.clip, P.rows, P.light, (P.info[2] & 1) != 0 ? P.sub : nullptr, (P.info[3] & 1) != 0, {F.proj, F.offset[3], F.fog_min}, b);
        }
        if (why != kCtxYes) {
            ++g_ctx_no[why];
            c = &kNo;
        } else {
            c = block_of(&b, sizeof b, sizeof b, true);
            ++g_ctx_parts;
        }
    }
    if (c == nullptr || c == &kNo) return false;
    const uint32_t jf = static_cast<uint32_t>(std::max(0, P.info[0]));
    Cache::Mats& m = g_cache.mats[static_cast<uint64_t>(jf) | static_cast<uint64_t>(static_cast<uint32_t>(mesh)) << 32];
    const float w[4] = {P.rows[3], P.rows[7], P.rows[11], P.rows[15]};
    if (m.p == nullptr || std::memcmp(m.w, w, sizeof w) != 0) {
        m.p = ctx_mats_make(F, L, (*L.ctx_meshes)[static_cast<size_t>(mesh)], jf, static_cast<uint32_t>(std::max(0, P.info[1])), w);
        std::memcpy(m.w, w, sizeof w);
    }
    if (m.p == nullptr) return false;
    ctx = c;
    mats = m.p;
    return true;
}

// orig: (host) (RAC1_WIIU_MOBY_STEPS) the blocks of the frame's moby `i`, made at their first use in the frame; null: no room in the ring
const Cache::Moby* ctx_moby_blocks(const mrpm::FrameView& F, const mrpm::LevelView& L, uint32_t i) {
    Cache::Moby& b = g_cache.mobys[i];
    if (b.mats == nullptr) {
        const mrpm::CtxMoby& x = (*F.mobys)[i];
        const CtxBlock* const c = F.blocks->data();
        if (x.ctx != nullptr) {  // (MrpMobyShort: made where the moby was drawn)
            b.ctx = x.ctx;
            b.sub = x.sub;
            g_ctx_parts += x.sub == x.ctx ? 1 : 2;
            if (!g_gx2_perf.ub_bulk)
                for (const void* p : {x.ctx, x.sub}) GX2Invalidate(GX2_INVALIDATE_MODE_UNIFORM_BLOCK, const_cast<void*>(p), sizeof(CtxBlock));
        } else {
            b.ctx = block_of(&c[x.block], sizeof(CtxBlock), sizeof(CtxBlock), true);
            b.sub = x.block_sub == x.block ? b.ctx : block_of(&c[x.block_sub], sizeof(CtxBlock), sizeof(CtxBlock), true);
            g_ctx_parts += x.block_sub == x.block ? 1 : 2;
        }
        const mrpm::CtxMesh& M = (*L.ctx_meshes)[x.mesh];
        if (b.ctx == nullptr || b.sub == nullptr) return nullptr;
        if (x.mats == nullptr || mrpm::pose_checking()) {
            float w[4];
            if (x.ctx == nullptr) {
                std::memcpy(w, c[x.block].w, sizeof w);
            } else {
                std::memcpy(w, static_cast<const uint8_t*>(x.ctx) + offsetof(CtxBlock, w), sizeof w);
                words_turn(w, sizeof w);
            }
            b.mats = ctx_mats_make(F, L, M, x.joint_first, x.joint_count, w);
        }
        if (x.mats != nullptr) {  // (RAC1_WIIU_POSE_HERE: made with its pose)
            g_ctx_here += M.mats;
            if (mrpm::pose_checking()) {
                ++g_pose_cmp;
                const auto *a = static_cast<const uint32_t*>(b.mats), *p = reinterpret_cast<const uint32_t*>(x.mats);
                bool same = a != nullptr && std::memcmp(a, p, M.mats * 3 * kCtxRowBytes) == 0;
                for (uint32_t q = 3 * M.mats; same && q < M.rows(); ++q) same = a[4 * q] == p[4 * q] && a[4 * q + 1] == p[4 * q + 1];
                if (!same && g_pose_diff++ < 8) std::printf("[wiiu] mrp_moby_gx2: a pose's block DIFFERS from the draw's: mesh %u, %u matrices, %u joints\n", x.mesh, M.mats, x.joint_count);
            } else {
                ++g_ctx_meshes;
                g_ctx_mat_n += M.mats;
                g_ctx_q2_n += M.q2s;
            }
            if (!g_gx2_perf.ub_bulk) GX2Invalidate(GX2_INVALIDATE_MODE_UNIFORM_BLOCK, const_cast<float*>(x.mats), M.rows() * kCtxRowBytes);
            b.mats = x.mats;
        }
    }
    return b.mats != nullptr ? &b : nullptr;
}

// ---- which steps of a mesh are opaque (RAC1_WIIU_MOBY_ONCE) --------------------------------------------------------------
// ((2026-12-27) The mobys' TEST_1 (0x5360b: alpha >= 0x60, AFAIL RGB_ONLY) draws each of them twice: its Z - of the pixels that pass -, then its
// colour against that Z. The vertices' work twice, the larger part of the GPU's time where a level is full of mobys: Rilgar 141,000 triangles,
// 282,000 drawn. What it is for is a texture with holes. A step without any - its texture's least alpha, of every level, times its vertices' at
// least 0x80: no pixel fails the test, none shows what is behind it - writes its Z with its colour. The steps with holes keep both, their
// Z before the moby's colours. The picture is the same: what is drawn now and was not before lies behind an opaque pixel of the same moby
// that is drawn after it and covers it whole. The other end, RAC1_WIIU_MOBY_GLASS (0: as before): a step whose pixels all fail - glass, a
// force field, a moby that fades: its texture's most alpha times its vertices' under 0x60 - has no Z to write, its colour alone is drawn)
struct StepAlpha {
    uint16_t need = 256;  // the vertices' least alpha (0 .. 255, tinted) with which the step is opaque; 256: none is
    int16_t none = -1;    // the vertices' most alpha with which no pixel of it is at 0x60; -1: one may be
    uint8_t least = 0;    // the least alpha among its vertices, before the tint
    uint8_t most = 0xff;  // the most
};
struct Solid {
    uint64_t loads = ~0ull, table_hash = 0;
    std::vector<StepAlpha> step, mesh;  // (as LevelView::ctx_steps; a mesh's: its steps' together)
} g_solid;
uint64_t g_once_mobys = 0, g_once_cut = 0, g_once_tris = 0, g_once_cut_tris = 0, g_once_glass = 0, g_once_glass_tris = 0;

uint16_t alpha_need(uint32_t word, uint32_t least) {
    const MobyTermsBlock t = moby_terms_cpu(word, 0, 1);
    const double at = static_cast<double>(least) / 255.0 * t.v[1][3] + t.v[2][3];
    for (uint32_t a = 0; a < 256; ++a) {
        const double c = static_cast<double>(a) / 255.0;  // (mrp_moby_ctx.frag's o.a)
        if ((at * (t.v[2][0] + t.v[2][1] * c) * t.v[3][1] + t.v[2][2] * c) * 255.0 >= 128.0 - 1e-3) return static_cast<uint16_t>(a);
    }
    return 256;
}
int16_t alpha_none(uint32_t word, uint32_t most) {
    const MobyTermsBlock t = moby_terms_cpu(word, 0, 1);
    const double at = static_cast<double>(most) / 255.0 * t.v[1][3] + t.v[2][3];
    int16_t none = -1;
    for (int16_t a = 0; a < 256; ++a) {
        const double c = static_cast<double>(a) / 255.0;
        if (!((at * (t.v[2][0] + t.v[2][1] * c) * t.v[3][1] + t.v[2][2] * c) * 255.0 < 95.0)) break;  // (one under the test's 0x60)
        none = a;
    }
    return none;
}
void solid_sync(const mrpm::LevelView& L) {
    Solid& s = g_solid;
    if (L.loads != s.loads || L.table_hash != s.table_hash || L.ctx_steps->size() < s.step.size() || L.ctx_meshes->size() < s.mesh.size()) {
        s.loads = L.loads;
        s.table_hash = L.table_hash;
        s.step.clear();
        s.mesh.clear();
    }
    if (s.mesh.size() == L.ctx_meshes->size()) return;
    s.step.resize(L.ctx_steps->size());
    for (size_t m = s.mesh.size(); m < L.ctx_meshes->size(); ++m) {
        const mrpm::CtxMesh& M = (*L.ctx_meshes)[m];
        StepAlpha all{0, 0xff, 0xff, 0};
        for (uint32_t k = M.first_step; k < M.first_step + M.steps; ++k) {
            const mrpm::CtxStep& st = (*L.ctx_steps)[k];
            StepAlpha& a = s.step[k];
            if (st.before == 0) {  // (a texture of another moby's: not known here)
                const mrpm::CtxLook& t = (*L.ctx_looks)[st.look];
                const bool white = (t.word & 1u) != 0, there = !white && t.bucket >= 0 && static_cast<size_t>(t.bucket) < g_tex.least.size() &&
                                                                g_tex.arrays[static_cast<size_t>(t.bucket)].surface.image != nullptr;
                const std::vector<uint8_t>* const least = there ? &g_tex.least[static_cast<size_t>(t.bucket)] : nullptr;
                const std::vector<uint8_t>* const most = there ? &g_tex.most[static_cast<size_t>(t.bucket)] : nullptr;
                const auto of = [&](int layer) -> uint32_t { return layer >= 0 && static_cast<size_t>(layer) < least->size() ? (*least)[static_cast<size_t>(layer)] : 0u; };
                const auto of_most = [&](int layer) -> uint32_t { return layer >= 0 && static_cast<size_t>(layer) < most->size() ? (*most)[static_cast<size_t>(layer)] : 0xffu; };
                uint32_t v_least = 0xff, t_least = white ? 0u : there ? (t.layer >= 0 ? of(t.layer) : 0xffu) : 0u;
                uint32_t v_most = 0, t_most = !there ? 0xffu : t.layer >= 0 ? of_most(t.layer) : 0u;
                for (uint32_t i = st.first; i < st.first + st.count; ++i) {
                    const mrpm::CtxVertex& v = (*L.ctx_verts)[M.first_vertex + (*L.ctx_indices)[i]];
                    v_least = std::min<uint32_t>(v_least, v.rgba[3]);
                    v_most = std::max<uint32_t>(v_most, v.rgba[3]);
                    if (there && t.layer < 0) {
                        t_least = std::min(t_least, of(v.layer));
                        t_most = std::max(t_most, of_most(v.layer));
                    }
                }
                a.least = static_cast<uint8_t>(v_least);
                a.most = static_cast<uint8_t>(v_most);
                a.need = white || there ? alpha_need(t.word, t_least) : uint16_t{256};
                a.none = white || there ? alpha_none(t.word, t_most) : int16_t{-1};
            }
            all.need = std::max(all.need, a.need);
            all.least = std::min(all.least, a.least);
            all.none = std::min(all.none, a.none);
            all.most = std::max(all.most, a.most);
        }
        s.mesh.push_back(all);
    }
}
// orig: (host) the least alpha mrp_moby_ctx.vert makes of a moby's vertices with `least` theirs: the tint's byte times it, or the sub-mesh colour's
// (`k`: by its first context, by the other)
uint32_t tinted_alpha(const mrpm::CtxMoby& x, uint32_t k, uint32_t least) {
    const float a = (x.added >> k & 1u) == 0 ? x.alpha[k] * static_cast<float>(least) : x.alpha[k] * 255.0f + 0.01f;
    return a >= 255.0f ? 255u : a > 0.0f ? static_cast<uint32_t>(a) : 0u;
}
inline bool no_pixel(const mrpm::CtxMoby& x, uint32_t k, const StepAlpha& a) { return static_cast<int>(tinted_alpha(x, k, a.most)) <= a.none; }
bool moby_glass_on() {
    static const bool on = std::getenv("RAC1_WIIU_MOBY_GLASS") == nullptr || std::atoi(std::getenv("RAC1_WIIU_MOBY_GLASS")) != 0;
    return on;
}
bool moby_once_on() {
    static const bool on = std::getenv("RAC1_WIIU_MOBY_ONCE") == nullptr || std::atoi(std::getenv("RAC1_WIIU_MOBY_ONCE")) != 0;
    return on;
}


uint64_t g_tris = 0;
uint32_t g_draws_this_call = 0;
uint64_t g_calls = 0, g_draws = 0, g_batches = 0, g_refused = 0, g_skipped_rt = 0, g_joint_clamps = 0;
double g_cpu_ms = 0.0;

// orig: (host) the second form's shaders loaded (RAC1_WIIU_MOBY_CTX; g_ctx_ok when they can be drawn with): the vertex of mrpm::CtxVertex from
// attribute buffer 1 (the first form's stays in 0), the blocks where the shaders ask for them, the texture where mrp_moby.frag's is
void ctx_free() {
    for (WHBGfxShaderGroup& g : g_ctx_more) {
        if (g.vertexShader != nullptr) WHBGfxFreeShaderGroup(&g);
        g = WHBGfxShaderGroup{};
    }
    if (g_ctx_sh.vertexShader != nullptr) WHBGfxFreeShaderGroup(&g_ctx_sh);
    g_ctx_sh = WHBGfxShaderGroup{};
    for (auto& mode : g_ctx_ps) mode[0] = mode[1] = nullptr;
    g_ctx_mod = nullptr;
    g_ctx_ok = false;
}
// orig: (host) the vertex shader's four reads of its matrices' block (MobyMats, block `loc`) made to turn each word's bytes themselves: the fetch
// takes its format and its byte order from the instruction (USE_CONST_FIELDS off, ENDIAN_SWAP 8IN32), not from the block's, which the CPU
// had to write little-endian - 580 KB a frame turned word by word where Kerwan's crowd is. The compiler's words, looked for whole but for
// the register and the parts of it they fill: not exactly four, the program is left as it is. (RAC1_WIIU_CTX_BE=0: off; not on Cemu, whose
// shaders do not look at the instruction's)
bool ctx_big_endian(const GX2VertexShader* vs, uint32_t loc) {
    static const bool off = (std::getenv("RAC1_WIIU_CTX_BE") != nullptr && std::atoi(std::getenv("RAC1_WIIU_CTX_BE")) == 0) || std::getenv("RAC1_WIIU_CEMU") != nullptr;
    if (off || vs->program == nullptr) return false;
    auto* const w = static_cast<uint32_t*>(vs->program);
    std::vector<uint32_t> at;
    for (uint32_t i = 0; i + 4 <= vs->size / 4; i += 4) {  // (a fetch: 16 bytes, at a multiple of them)
        const uint32_t w0 = __builtin_bswap32(w[i]), w1 = __builtin_bswap32(w[i + 1]), w2 = __builtin_bswap32(w[i + 2]);
        if ((w0 & 0x1fu) == 0 && (w0 >> 8 & 0xffu) == 0x80u + loc && (w1 & ~0x001ffe7fu) == 0x68e00000u && w2 == 0x00080000u && w[i + 3] == 0) at.push_back(i);
    }
    if (at.size() != 4) {
        std::printf("[wiiu] mrp_moby_gx2: %zu reads of the matrices found in the vertex shader, not 4: its blocks turned by the CPU\n", at.size());
        return false;
    }
    for (const uint32_t i : at) {
        w[i + 1] = __builtin_bswap32(__builtin_bswap32(w[i + 1]) & ~(1u << 21));
        w[i + 2] = __builtin_bswap32(__builtin_bswap32(w[i + 2]) | 2u << 16);
    }
    GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_SHADER), vs->program, vs->size);
    return true;
}
void ctx_load() {
    static const char* const kFile = "shaders/mrp_moby_ctx.gsh";
    std::vector<uint8_t> gsh;
    if (std::FILE* f = std::fopen(kFile, "rb")) {
        std::fseek(f, 0, SEEK_END);
        gsh.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(gsh.data(), 1, gsh.size(), f) != gsh.size()) gsh.clear();
        std::fclose(f);
    }
    if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&g_ctx_sh, 0, gsh.data())) {
        std::printf("[wiiu] mrp_moby_gx2: %s not loaded\n", kFile);
        g_ctx_sh = WHBGfxShaderGroup{};
        return;
    }
    const GX2VertexShader* vs = g_ctx_sh.vertexShader;
    const GX2PixelShader* ps = g_ctx_sh.pixelShader;
    if (vs == nullptr || ps == nullptr) {
        ctx_free();
        return;
    }
    struct A {
        const char* name;
        uint32_t offset;
        uint32_t format;
        GX2EndianSwapMode swap;
        bool two;
    };
    const A attrs[] = {
        {"aPos", offsetof(mrpm::CtxVertex, pos), GX2_ATTRIB_FLAG_SIGNED | GX2_ATTRIB_FLAG_SCALED | GX2_ATTRIB_TYPE_16_16_16_16, GX2_ENDIAN_SWAP_8_IN_16, false},
        {"aRgba", offsetof(mrpm::CtxVertex, rgba), GX2_ATTRIB_FLAG_SCALED | GX2_ATTRIB_TYPE_8_8_8_8, GX2_ENDIAN_SWAP_NONE, false},
        {"aUv", offsetof(mrpm::CtxVertex, uv), GX2_ATTRIB_FLAG_SIGNED | GX2_ATTRIB_FLAG_SCALED | GX2_ATTRIB_TYPE_16_16, GX2_ENDIAN_SWAP_8_IN_16, true},
        {"aNorm", offsetof(mrpm::CtxVertex, n), GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32, GX2_ENDIAN_SWAP_8_IN_32, false},
    };
    g_ctx_sh.numAttributes = 0;
    for (const A& a : attrs)
        for (uint32_t i = 0; i < vs->attribVarCount; ++i) {
            if (std::strcmp(vs->attribVars[i].name, a.name) != 0) continue;
            GX2AttribStream& s = g_ctx_sh.attributes[g_ctx_sh.numAttributes++];
            s = GX2AttribStream{};
            s.location = vs->attribVars[i].location;
            s.buffer = 1;
            s.offset = a.offset;
            s.format = static_cast<GX2AttribFormat>(a.format);
            s.type = GX2_ATTRIB_INDEX_PER_VERTEX;
            s.aluDivisor = 0;
            s.mask = a.two ? GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_0, GX2_SQ_SEL_1) : GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W);
            s.endianSwap = a.swap;
        }
    auto block = [](const GX2UniformBlock* b, uint32_t n, const char* name, uint32_t size, uint32_t& loc) {
        for (uint32_t i = 0; i < n; ++i)
            if (std::strcmp(b[i].name, name) == 0) {
                loc = b[i].offset;
                return b[i].size == size;
            }
        return false;
    };
    bool tex = false;
    for (uint32_t i = 0; i < ps->samplerVarCount; ++i)
        if (std::strcmp(ps->samplerVars[i].name, "uTex") == 0) tex = ps->samplerVars[i].location == g_sampler_loc;
    const bool blocks = block(vs->uniformBlocks, vs->uniformBlockCount, "MobyCtx", sizeof(CtxBlock), g_ctx_loc) &&
                        block(vs->uniformBlocks, vs->uniformBlockCount, "MobyMats", mrpm::kCtxRows * kCtxRowBytes, g_ctx_mats_loc) &&
                        block(ps->uniformBlocks, ps->uniformBlockCount, "MobyCtxPixel", sizeof(CtxPixelBlock), g_ctx_pixel_loc);
    const auto taken = [](uint32_t loc) { return loc == g_frame_loc.loc || loc == g_normals_loc.loc || loc == g_joints_loc.loc || loc == g_draw_loc.loc; };
    if (!tex || !blocks || g_ctx_sh.numAttributes != 4 || taken(g_ctx_loc) || taken(g_ctx_mats_loc) || g_ctx_pixel_loc == g_pixel_loc.loc || vs->mode != g_sh.vertexShader->mode ||
        !WHBGfxInitFetchShader(&g_ctx_sh)) {
        std::printf("[wiiu] mrp_moby_gx2: %s refused: texture %d, blocks %d (%u %u, pixel %u), %u attributes, mode %d\n", kFile, tex, blocks, g_ctx_loc, g_ctx_mats_loc,
                    g_ctx_pixel_loc, g_ctx_sh.numAttributes, static_cast<int>(vs->mode));
        ctx_free();
        return;
    }
    static const char* const kMore[3] = {"shaders/mrp_moby_ctx_noat.gsh", "shaders/mrp_moby_ctx_mip.gsh", "shaders/mrp_moby_ctx_mip_noat.gsh"};
    g_ctx_ps[0][0] = ps;
    gx2_ps_early_z(ps, kFile);
    for (int i = 1; i < 4; ++i) {
        const GX2PixelShader* const p = gx2_ps_variant(kMore[i - 1], g_ctx_sh, g_ctx_more[i - 1]);
        g_ctx_ps[i >> 1][i & 1] = p;
        gx2_ps_early_z(p, kMore[i - 1]);
    }
    if (std::getenv("RAC1_WIIU_MOBY_MOD") == nullptr || std::atoi(std::getenv("RAC1_WIIU_MOBY_MOD")) != 0) {
        static const char* const kMod = "shaders/mrp_moby_ctx_mod.gsh";
        g_ctx_mod = gx2_ps_variant(kMod, g_ctx_sh, g_ctx_more[3]);
        gx2_ps_early_z(g_ctx_mod, kMod);
    }
    g_ctx_be = ctx_big_endian(vs, g_ctx_mats_loc);
    g_ctx_ok = true;
    if (std::getenv("RAC1_WIIU_POSE_HERE") == nullptr || std::atoi(std::getenv("RAC1_WIIU_POSE_HERE")) != 0)
        g_pose_ring = static_cast<uint8_t*>(MEMAllocFromDefaultHeapEx(kPoseRing, GX2_UNIFORM_BLOCK_ALIGNMENT));
}

}  // namespace

bool mrp_moby_gx2_ready() { return g_ready; }
bool mrp_moby_gx2_steps_ready() {
    static const bool benching = std::getenv("RAC1_WIIU_MOBY_BENCH") != nullptr;
    return g_ready && !benching && ctx_usable();
}

void mrp_moby_gx2_debug_frame(uint64_t game_frame) {
    g_ring_use.frame_start();
    static const char* list = std::getenv("RAC1_WIIU_MRP_DEBUG");
    static const uint64_t at = std::getenv("RAC1_WIIU_MRP_DEBUG_AT") != nullptr ? std::strtoull(std::getenv("RAC1_WIIU_MRP_DEBUG_AT"), nullptr, 10) : 125;
    int mode = 0;
    if (list != nullptr && game_frame >= at) {
        uint64_t band = (game_frame - at) / 50;
        const char* q = list;  // (past the list's end its last mode stays)
        for (const char* n = std::strchr(q, ','); band > 0 && n != nullptr; --band, n = std::strchr(q, ',')) q = n + 1;
        mode = std::atoi(q);
    }
    if (mode != g_debug) {
        std::printf("[wiiu] mrp_moby_gx2: debug mode %d from game frame %llu\n", mode, static_cast<unsigned long long>(game_frame));
        std::fflush(stdout);
        g_cache.serial = ~0ull;  // (the frame's blocks written again: the mode is in them)
    }
    g_debug = mode;
}

bool mrp_moby_gx2_init() {
    if (g_ready) return true;
    std::vector<uint8_t> gsh;
    // (testing, RAC1_WIIU_MRP_GSH=<file>: another build of the shaders - a reduced one: the blocks and the sampler it lacks
    // are not bound)
    const char* gsh_env = std::getenv("RAC1_WIIU_MRP_GSH");
    const bool variant = gsh_env != nullptr && gsh_env[0] != 0;
    if (std::FILE* f = std::fopen(variant ? gsh_env : "shaders/mrp_moby.gsh", "rb")) {
        std::fseek(f, 0, SEEK_END);
        gsh.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(gsh.data(), 1, gsh.size(), f) != gsh.size()) gsh.clear();
        std::fclose(f);
    }
    if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&g_sh, 0, gsh.data())) {
        std::printf("[wiiu] mrp_moby_gx2: shaders/mrp_moby.gsh not loaded\n");
        return false;
    }
    // The vertex's attributes (mrpm::GpuVertex, 40 bytes, written by the PPC: big-endian). The shader reads them as integers
    // (ivec4 / uvec4): the fetch shader's integer formats (GX2_ATTRIB_FLAG_INTEGER: the values as integers in the registers,
    // not converted to floats; _SIGNED: sign-extended), the 16-bit ones swapped within each 16 bits (8_IN_16: the PPC's
    // big-endian s16 / u16 read as their values, the normal's u16 included), the 8-bit ones not swapped (byte 0 is X)
    const auto s16x4 = static_cast<GX2AttribFormat>(GX2_ATTRIB_FLAG_SIGNED | GX2_ATTRIB_FLAG_INTEGER | GX2_ATTRIB_TYPE_16_16_16_16);
    const auto s16x2 = static_cast<GX2AttribFormat>(GX2_ATTRIB_FLAG_SIGNED | GX2_ATTRIB_FLAG_INTEGER | GX2_ATTRIB_TYPE_16_16);
    const auto u8x4 = GX2_ATTRIB_FORMAT_UINT_8_8_8_8;
    struct A {
        const char* name;
        uint32_t offset;
        GX2AttribFormat format;
        bool two;  // two components (z 0, w 1)
    };
    const A attrs[] = {
        {"aPosN", offsetof(mrpm::GpuVertex, pos), s16x4, false},        {"aJoint", offsetof(mrpm::GpuVertex, joint), u8x4, false},
        {"aWeight", offsetof(mrpm::GpuVertex, weight), u8x4, false},    {"aRgba", offsetof(mrpm::GpuVertex, rgba), u8x4, false},
        {"aUv", offsetof(mrpm::GpuVertex, uv), s16x2, true},            {"aQ2Pos", offsetof(mrpm::GpuVertex, q2pos), s16x4, false},
        {"aQ2Joint", offsetof(mrpm::GpuVertex, q2joint), u8x4, false}, {"aQ2Weight", offsetof(mrpm::GpuVertex, q2weight), u8x4, false},
    };
    g_sh.numAttributes = 0;
    const GX2VertexShader* vs = g_sh.vertexShader;
    for (const A& a : attrs) {
        const GX2AttribVar* var = nullptr;
        for (uint32_t i = 0; i < vs->attribVarCount; ++i)
            if (std::strcmp(vs->attribVars[i].name, a.name) == 0) var = &vs->attribVars[i];
        if (var == nullptr) continue;  // (one the compiler dropped: not read)
        GX2AttribStream& s = g_sh.attributes[g_sh.numAttributes++];
        s = GX2AttribStream{};
        s.location = var->location;
        s.buffer = 0;
        s.offset = a.offset;
        s.format = a.format;
        s.type = GX2_ATTRIB_INDEX_PER_VERTEX;
        s.aluDivisor = 0;
        s.mask = a.two ? GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_0, GX2_SQ_SEL_1) : GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W);
        s.endianSwap = a.format == u8x4 ? GX2_ENDIAN_SWAP_NONE : GX2_ENDIAN_SWAP_8_IN_16;
    }
    g_sh_scaled = g_sh;
    for (uint32_t i = 0; i < g_sh_scaled.numAttributes; ++i) {
        GX2AttribStream& a = g_sh_scaled.attributes[i];
        a.format = static_cast<GX2AttribFormat>((static_cast<uint32_t>(a.format) & ~static_cast<uint32_t>(GX2_ATTRIB_FLAG_INTEGER)) | GX2_ATTRIB_FLAG_SCALED);
    }
    g_sh_scaled.fetchShader = GX2FetchShader{};
    g_sh_scaled.fetchShaderProgram = nullptr;
    g_scaled_ok = WHBGfxInitFetchShader(&g_sh_scaled);
    std::printf("[wiiu] mrp_moby_gx2: %u attributes:", g_sh.numAttributes);
    for (uint32_t i = 0; i < g_sh.numAttributes; ++i) std::printf(" loc %u off %u fmt %#x", g_sh.attributes[i].location, g_sh.attributes[i].offset, g_sh.attributes[i].format);
    std::printf("\n");
    if (!WHBGfxInitFetchShader(&g_sh)) {
        std::printf("[wiiu] mrp_moby_gx2: fetch shader not made\n");
        WHBGfxFreeShaderGroup(&g_sh);
        return false;
    }
    auto find = [](const GX2UniformBlock* blocks, uint32_t n, const char* name, uint32_t min_size, BlockLoc& out) {
        for (uint32_t i = 0; i < n; ++i)
            if (std::strcmp(blocks[i].name, name) == 0) {
                out.loc = blocks[i].offset;
                out.size = (std::max(blocks[i].size, min_size) + 15u) & ~15u;
                out.found = true;
            }
    };
    find(vs->uniformBlocks, vs->uniformBlockCount, "MobyFrame", sizeof(FrameBlock), g_frame_loc);
    find(vs->uniformBlocks, vs->uniformBlockCount, "MobyNormals", 0x200 * 4, g_normals_loc);
    find(vs->uniformBlocks, vs->uniformBlockCount, "MobyJoints", kMaxJoints * 64, g_joints_loc);
    find(vs->uniformBlocks, vs->uniformBlockCount, "MobyDraw", sizeof(DrawBlock), g_draw_loc);
    const GX2PixelShader* ps = g_sh.pixelShader;
    find(ps->uniformBlocks, ps->uniformBlockCount, "MobyPixel", sizeof(PixelBlock), g_pixel_loc);
    bool sampler = false;
    for (uint32_t i = 0; i < ps->samplerVarCount; ++i)
        if (std::strcmp(ps->samplerVars[i].name, "uTex") == 0) {
            g_sampler_loc = ps->samplerVars[i].location;
            sampler = true;
        }
    g_sampler_ok = sampler;
    g_ring = static_cast<uint8_t*>(mem_alloc(kRingBytes, GX2_UNIFORM_BLOCK_ALIGNMENT));
    const bool white = g_ring != nullptr && tex_make(g_white, 1, 1, 1, 1, GX2_TILE_MODE_LINEAR_ALIGNED);
    if (variant)
        std::printf("[wiiu] mrp_moby_gx2: %s: blocks frame %d normals %d joints %d draw %d pixel %d, sampler %d\n", gsh_env, g_frame_loc.found, g_normals_loc.found,
                    g_joints_loc.found, g_draw_loc.found, g_pixel_loc.found, sampler);
    if ((!variant && (!g_frame_loc.found || !g_normals_loc.found || !g_joints_loc.found || !g_draw_loc.found || !g_pixel_loc.found || !sampler)) || !white) {
        std::printf("[wiiu] mrp_moby_gx2: blocks frame %d normals %d joints %d draw %d pixel %d, sampler %d, memory %d\n", g_frame_loc.found,
                    g_normals_loc.found, g_joints_loc.found, g_draw_loc.found, g_pixel_loc.found, sampler, white);
        tex_free_one(g_white);
        if (g_ring != nullptr) MEMFreeToDefaultHeap(g_ring);
        g_ring = nullptr;
        WHBGfxFreeShaderGroup(&g_sh);
        g_sh = WHBGfxShaderGroup{};
        return false;
    }
    std::memset(g_white.surface.image, 0xff, g_white.surface.imageSize);  // (white in any tiling)
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, g_white.surface.image, g_white.surface.imageSize);
    // the samplers (mrp_moby_renderer.cpp's init_gl): mip mode 0 (the GS's level, chosen in the shader: textureLod) nearest
    // between levels, mode 1 linear; the filters from TEX1's MMAG / MMIN, the wraps from CLAMP's WMS / WMT; no anisotropy
    for (int mm = 0; mm < 2; ++mm)
        for (uint32_t s = 0; s < 16; ++s) {
            GX2Sampler& smp = g_samplers[mm][s];
            GX2InitSampler(&smp, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_POINT);
            const GX2TexXYFilterMode mag = (s & 1) != 0 ? GX2_TEX_XY_FILTER_MODE_LINEAR : GX2_TEX_XY_FILTER_MODE_POINT;
            const GX2TexXYFilterMode mn = mm != 0 || (s & 2) != 0 ? GX2_TEX_XY_FILTER_MODE_LINEAR : GX2_TEX_XY_FILTER_MODE_POINT;
            GX2InitSamplerXYFilter(&smp, mag, mn, GX2_TEX_ANISO_RATIO_NONE);
            GX2InitSamplerZMFilter(&smp, GX2_TEX_Z_FILTER_MODE_POINT, mm == 0 ? GX2_TEX_MIP_FILTER_MODE_POINT : GX2_TEX_MIP_FILTER_MODE_LINEAR);
            GX2InitSamplerClamping(&smp, (s & 4) != 0 ? GX2_TEX_CLAMP_MODE_WRAP : GX2_TEX_CLAMP_MODE_CLAMP, (s & 8) != 0 ? GX2_TEX_CLAMP_MODE_WRAP : GX2_TEX_CLAMP_MODE_CLAMP,
                                   GX2_TEX_CLAMP_MODE_CLAMP);
            GX2InitSamplerLOD(&smp, 0.0f, 13.0f, 0.0f);
            for (int l = 0; mm != 0 && l < 8; ++l) {
                g_mod_samplers[l][s] = smp;
                GX2InitSamplerLOD(&g_mod_samplers[l][s], 0.0f, static_cast<float>(l), 0.0f);
            }
        }
    g_ring_off = 0;
    // the world's projection (the world's ties / shrubs are drawn in it too, mrp_world_gx2.cpp). (testing: RAC1_WIIU_MRP_PROJ=vu the
    // game's own VU1 projection onto its 4:3 frame)
    const char* pj = std::getenv("RAC1_WIIU_MRP_PROJ");
    g_mrp_moby_projection = pj != nullptr && std::strcmp(pj, "vu") == 0 ? 1 : 0;
    g_ready = true;
    gx2_perf_init();
    if (!variant) g_ps_noat = gx2_ps_variant("shaders/mrp_moby_noat.gsh", g_sh, g_sh_noat);
    gx2_ps_early_z(g_sh.pixelShader, "mrp_moby");
    gx2_ps_early_z(g_ps_noat, "mrp_moby (no alpha test)");
    if (!variant && moby_fast_on()) {  // ((2026-11-01) RAC1_WIIU_MOBY_FAST: the fast pairs)
        static const char* const kFast[2] = {"shaders/mrp_moby_fast.gsh", "shaders/mrp_moby_fast_noat.gsh"};
        // ((2026-12-26, the GPU's vertices) RAC1_WIIU_PACKED bit 4: the same pairs, mrp_moby.vert built RAC1_NO_BRANCH)
        static const char* const kFastNb[2] = {"shaders/mrp_moby_fast_nb.gsh", "shaders/mrp_moby_fast_noat_nb.gsh"};
        for (int k = 0; k < 2; ++k) {
            const char* file = kFastNb[k];
            g_fast_ok[k] = (gx2_packed() & 4) != 0 && gx2_pair_variant(file, g_sh, g_fast[k]);
            if (!g_fast_ok[k]) {
                file = kFast[k];
                g_fast_ok[k] = gx2_pair_variant(file, g_sh, g_fast[k]);
            }
            if (g_fast_ok[k]) gx2_ps_early_z(g_fast[k].pixelShader, file);
        }
        if (moby_uterms_on()) {  // ((2026-11-01) RAC1_WIIU_MOBY_UTERMS: the pairs taking the terms from MobyTerms)
            static const char* const kUt[2] = {"shaders/mrp_moby_fast_ut.gsh", "shaders/mrp_moby_fast_noat_ut.gsh"};
            for (int k = 0; k < 2; ++k) {
                g_fast_ut_ok[k] = g_fast_ok[k] && gx2_pair_variant(kUt[k], g_sh, g_fast_ut[k]);
                bool found = false;
                if (g_fast_ut_ok[k])
                    for (uint32_t i = 0; i < g_fast_ut[k].pixelShader->uniformBlockCount; ++i)
                        if (std::strcmp(g_fast_ut[k].pixelShader->uniformBlocks[i].name, "MobyTerms") == 0) {
                            g_terms_loc[k] = g_fast_ut[k].pixelShader->uniformBlocks[i].offset;
                            found = true;
                        }
                if (g_fast_ut_ok[k] && !found) {
                    WHBGfxFreeShaderGroup(&g_fast_ut[k]);
                    g_fast_ut[k] = WHBGfxShaderGroup{};
                    g_fast_ut_ok[k] = false;
                }
                if (g_fast_ut_ok[k]) gx2_ps_early_z(g_fast_ut[k].pixelShader, kUt[k]);
            }
            std::printf("[wiiu] mrp_moby_gx2: the fast pairs' terms from a block %s (RAC1_WIIU_MOBY_UTERMS)\n", g_fast_ut_ok[0] ? "on" : "NOT loaded");
        }
        std::printf("[wiiu] mrp_moby_gx2: the fast pairs %s (RAC1_WIIU_MOBY_FAST)\n", g_fast_ok[0] ? (g_fast_ok[1] ? "loaded" : "loaded (with the alpha test only)") : "NOT loaded");
    }
    if (!variant && mrpm::mobys_ctx_on()) {
        ctx_load();
        std::printf("[wiiu] mrp_moby_gx2: one context a moby %s (RAC1_WIIU_MOBY_CTX)\n", !g_ctx_ok ? "NOT loaded" : g_ctx_ps[1][0] == nullptr ? "on (the GS's mip level only)" : "on");
    }
    std::printf("[wiiu] mrp_moby_gx2: up (blocks: frame %u normals %u joints %u draw %u pixel %u bytes)\n", g_frame_loc.size, g_normals_loc.size,
                g_joints_loc.size, g_draw_loc.size, g_pixel_loc.size);
    return true;
}

void mrp_moby_gx2_shutdown() {
    if (!g_ready) return;
    GX2DrawDone();
    tex_free();
    geo_free();
    tex_free_one(g_white);
    MEMFreeToDefaultHeap(g_ring);
    g_ring = nullptr;
    if (g_pose_ring != nullptr) MEMFreeToDefaultHeap(g_pose_ring);
    g_pose_ring = nullptr;
    g_cache = Cache{};
    if (g_ps_noat != nullptr) WHBGfxFreeShaderGroup(&g_sh_noat);
    g_sh_noat = WHBGfxShaderGroup{};
    g_ps_noat = nullptr;
    for (int k = 0; k < 2; ++k) {
        if (g_fast_ok[k]) WHBGfxFreeShaderGroup(&g_fast[k]);
        g_fast[k] = WHBGfxShaderGroup{};
        g_fast_ok[k] = false;
        if (g_fast_ut_ok[k]) WHBGfxFreeShaderGroup(&g_fast_ut[k]);
        g_fast_ut[k] = WHBGfxShaderGroup{};
        g_fast_ut_ok[k] = false;
    }
    ctx_free();
    WHBGfxFreeShaderGroup(&g_sh);
    g_sh = WHBGfxShaderGroup{};
    g_ready = false;
}

namespace {
// set while mrp_moby_gx2_draw_target draws: the moby and the target's view in place of the frame's (mrp_moby_renderer.cpp's RtDraw)
struct Target {
    uint32_t moby = 0;
    float proj = 0, offset[4] = {}, fog_min = 0;
    float w = 0, h = 0, xo = 0, yo = 0, da = 0, db = 0;
    int y0 = 0, y1 = 0;  // the rows drawn in
};
const Target* g_target = nullptr;
uint64_t g_target_draws = 0;
}  // namespace

bool mrp_moby_gx2_draw_target(uint32_t moby, uint64_t xyoffset, uint64_t zbuf, int w, int h, const GX2ColorBuffer* cb, GX2DepthBuffer* db, int y0, int y1) {
    if (!g_ready || cb == nullptr || moby == 0) return false;
    mrpm::FrameView F;
    if (!mrpm::frame_view(F)) return false;
    Target t;
    if (!mrpm::frame_rt_view(moby, t.proj, t.offset, t.fog_min)) return false;
    t.moby = moby;
    t.w = static_cast<float>(w);
    t.h = static_cast<float>(h);
    t.xo = static_cast<float>(xyoffset & 0xffff);
    t.yo = static_cast<float>((xyoffset >> 32) & 0xffff);
    // (the GS's Z in the target's depth buffer: window depth = 1 - Z / 2^bits of ZBUF's format, as mrp_moby_draw_target)
    const uint32_t psm = gs::field(zbuf, 24, 4);
    t.da = 1.0f;
    t.db = static_cast<float>(-1.0 / std::ldexp(1.0, psm == 0 ? 32 : psm == 1 ? 24 : 16));
    gs::Viewport vp;
    vp.x = vp.y = 0;
    vp.w = static_cast<int>(cb->surface.width);
    vp.h = static_cast<int>(cb->surface.height);
    t.y0 = std::clamp(y0, 0, vp.h - 1);
    t.y1 = std::clamp(y1, t.y0 + 1, vp.h);
    const uint64_t draws = g_draws;
    g_target = &t;
    mrp_moby_gx2_draw(cb, db, vp, 0);
    g_target = nullptr;
    if (g_draws != draws && g_target_draws++ == 0)
        std::printf("[wiiu] mrp_moby_gx2: the first item model drawn into a target: moby %08x, %d x %d (%u x %u)\n", moby, w, h, cb->surface.width, cb->surface.height);
    return g_draws != draws;
}

namespace {
// (testing, RAC1_WIIU_MOBY_STATS=1: what a frame's draws are made of, on the log every 120 calls: how often the moby, the packet and their
// rows change from a draw to the next, the index ranges that follow one another, the vertices by their kind, a 16-entry reuse cache's misses)
void moby_stats(const mrpm::FrameView& F, const mrpm::LevelView& L, int part) {
    const auto& draws = *F.draws;
    const auto& cmds = *F.cmds;
    const auto& parts = *F.parts;
    const auto& verts = *L.verts;
    const auto& ix = *L.indices;
    uint64_t nd = 0, nb = 0, mobys = 0, packets = 0, rows = 0, lights = 0, flags = 0, words = 0, layers = 0, joined = 0, tris = 0, miss = 0, waves = 0, miss_j = 0, waves_j = 0;
    uint64_t kind[4] = {}, q2 = 0, white = 0;
    for (const mrpm::Batch& b : *F.batches) {
        if (b.key.mobys || b.key.caster_only || b.key.rt != 0 || (part == 1 && b.key.deferred) || (part == 2 && !b.key.deferred)) continue;
        ++nb;
        const mrpm::PartGpu* was = nullptr;
        const uint32_t* wc = nullptr;
        uint32_t next = ~0u;
        uint32_t fifo[16], at = 0, held = 0;  // (the joined draws')
        std::memset(fifo, 0xff, sizeof fifo);
        for (uint32_t i = b.first; i < b.first + b.count; ++i) {
            const mrpm::DrawCmd& c = draws[i];
            const uint32_t* cm = &cmds[4 * c.base_instance];
            const mrpm::PartGpu& P = parts[cm[0]];
            ++nd;
            const bool moby = was == nullptr || was->info[0] != P.info[0];
            const bool other = moby || std::memcmp(was->rows, P.rows, sizeof P.rows) != 0 || std::memcmp(was->light, P.light, sizeof P.light) != 0 ||
                               was->info[2] != P.info[2] || was->info[3] != P.info[3];
            mobys += moby;
            packets += was != &P;
            if (!moby) {
                rows += std::memcmp(was->rows, P.rows, sizeof P.rows) != 0;
                lights += std::memcmp(was->light, P.light, sizeof P.light) != 0;
                flags += was->info[2] != P.info[2] || was->info[3] != P.info[3];
            }
            words += wc != nullptr && wc[1] != cm[1];
            layers += wc != nullptr && wc[2] != cm[2];
            white += (cm[1] & 1u);
            const bool on = !other && next == c.first_index;  // (one draw with the last one, were the texture's words not the draw's)
            joined += on;
            if (!on) {
                waves_j += (held + 63) / 64;
                held = 0;
                std::memset(fifo, 0xff, sizeof fifo);
            }
            next = c.first_index + c.count;
            uint32_t own[16], oa = 0, om = 0;
            std::memset(own, 0xff, sizeof own);
            for (uint32_t k = c.first_index; k < c.first_index + c.count && k < ix.size(); ++k) {
                const uint32_t v = ix[k];
                bool hit = false, hj = false;
                for (uint32_t s = 0; s < 16; ++s) hit |= own[s] == v, hj |= fifo[s] == v;
                if (!hit) own[oa++ & 15] = v, ++om;
                if (!hj) {
                    fifo[at++ & 15] = v, ++held, ++miss_j;
                    const mrpm::GpuVertex& g = verts[v];
                    ++kind[g.n & 3];
                    q2 += (g.flags & 1) != 0;
                }
            }
            miss += om;
            waves += (om + 63) / 64;
            tris += c.count / 3;
            was = &P;
            wc = cm;
        }
        waves_j += (held + 63) / 64;
    }
    std::printf("[moby-stats] %llu batches, %llu draws, %llu triangles; the moby changes %llu times, the packet %llu, within a moby its rows %llu, its light %llu, its flags %llu; "
                "the texture's word %llu, layer %llu, none %llu; joined to the last %llu\n",
                (unsigned long long)nb, (unsigned long long)nd, (unsigned long long)tris, (unsigned long long)mobys, (unsigned long long)packets, (unsigned long long)rows,
                (unsigned long long)lights, (unsigned long long)flags, (unsigned long long)words, (unsigned long long)layers, (unsigned long long)white, (unsigned long long)joined);
    std::printf("[moby-stats] vertices shaded %llu (%llu waves), the draws joined %llu (%llu waves): unresolved %llu, a joint %llu, two %llu, three %llu, with another's Q %llu\n",
                (unsigned long long)miss, (unsigned long long)waves, (unsigned long long)miss_j, (unsigned long long)waves_j, (unsigned long long)kind[0], (unsigned long long)kind[1],
                (unsigned long long)kind[2], (unsigned long long)kind[3], (unsigned long long)q2);
}
}  // namespace

void mrp_moby_gx2_draw(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp, int part) {
    if (!g_ready || cb == nullptr) return;
    // (testing, RAC1_WIIU_MRP_STAGE=<n>: how far a call goes - 0 / 1 nothing (the depth's clear is wiiu_gfx.cpp's now, before the
    // world), 2 the level's textures made, 3 its geometry copied and the state set, no draws, 4 (the default) everything)
    static const int stage = std::getenv("RAC1_WIIU_MRP_STAGE") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_MRP_STAGE")) : 4;
    if (stage <= 0) return;
    const auto t0 = std::chrono::steady_clock::now();
    const int win_w = static_cast<int>(cb->surface.width), win_h = static_cast<int>(cb->surface.height);
    // (the TV's context for the TV's buffer and the scaled 3D's, wiiu_gfx.cpp RAC1_WIIU_3D_SCALE)
    GX2ContextState* ctx = cb != WHBGfxGetDRCColourBuffer() ? WHBGfxGetTVContextState() : WHBGfxGetDRCContextState();
    mrpm::FrameView F;
    mrpm::LevelView L;
    const bool have = mrpm::frame_view(F) && mrpm::level_view(L);
    // the level's textures (GX2CopySurface) change the GPU's state: the context set again after them
    static uint64_t logged = 0;
    if (logged < 3 && have && !F.batches->empty()) {  // (the first frames' size, on the log)
        ++logged;
        std::printf("[wiiu] mrp_moby_gx2: frame %llu: %zu batches, %zu draws, %zu parts, %zu joints; level %d: %zu vertices, %zu indices, %zu buckets\n",
                    static_cast<unsigned long long>(F.serial), F.batches->size(), F.draws->size(), F.parts->size(), F.joints->size(), L.id, L.verts->size(),
                    L.indices->size(), L.buckets);
        std::fflush(stdout);
    }
    bool restore = false;
    if (stage >= 2 && have && (L.loads != g_tex.loads || L.loads != g_geo.loads)) {
        // Free the old level's textures and geometry upfront after a single GX2DrawDone() so the old level's
        // buffers and the new level's textures do not coexist in MEM2 during level transitions.
        GX2DrawDone();
        if (L.loads != g_tex.loads) tex_free();
        if (L.loads != g_geo.loads) geo_free();
    }
    if (stage >= 2 && have && tex_due(L)) {
        std::printf("[wiiu] mrp_moby_gx2: level %d's textures: %zu arrays\n", L.id, L.buckets);
        std::fflush(stdout);
        tex_sync(L);
        restore = true;
    }
    static bool ctx_logged = false;
    if (!ctx_logged) {
        ctx_logged = true;
        std::printf("[wiiu] mrp_moby_gx2: context %p (TV %p, DRC %p)\n", static_cast<void*>(ctx), static_cast<void*>(WHBGfxGetTVContextState()),
                    static_cast<void*>(WHBGfxGetDRCContextState()));
    }
    if (restore && ctx != nullptr) GX2SetContextState(ctx);
    if (!have || F.batches->empty() || stage < 2) return;  // (stage 1: as 0 since the depth's clear left this call)
    geo_sync(L);
    if (g_geo.vb == nullptr || g_geo.ib == nullptr) return;
    if (g_ctx_ok) solid_sync(L);
    static bool geo_logged = false;
    if (!geo_logged) {
        geo_logged = true;
        std::printf("[wiiu] mrp_moby_gx2: geometry on the GPU (%zu vertices, %zu indices)\n", g_geo.v_count, g_geo.i_count);
        std::fflush(stdout);
    }
    ++g_calls;
    static const bool stats_on = std::getenv("RAC1_WIIU_MOBY_STATS") != nullptr;
    if (stats_on && g_target == nullptr && part != 2 && g_calls % 120 == 0) moby_stats(F, L, part);
    if (g_target == nullptr && !F.mobys->empty() && !ctx_frame(F)) mrpm::frame_by_draws(F);  // ((2026-12-26) RAC1_WIIU_MOBY_STEPS: its mobys cannot be drawn so here)
    ring_gpu_invalidate();  // (Gx2Perf::ub_bulk: the blocks' GPU caches once for the call, before its first draw)
    if (!cache_holds(F)) cache_reset(F);

    const std::vector<mrpm::Batch>& batches = *F.batches;
    const std::vector<mrpm::DrawCmd>& draws = *F.draws;
    const std::vector<uint32_t>& cmds = *F.cmds;
    const std::vector<mrpm::PartGpu>& parts = *F.parts;
    const std::vector<MrpMat4>& joints = *F.joints;

    // the frame's plain uniforms (mrp_moby_renderer.cpp's set_common_uniforms / fill_common_vk_push)
    auto frame_block = [&](bool own) {
        FrameBlock fb{};
        std::memcpy(fb.offset, F.offset, sizeof fb.offset);
        const float fb_w = g_gx2_view.fb_w, fb_h = g_gx2_view.fb_h;  // (taken at the prepare: mrp_world_gx2.h gx2_draw_view_take)
        fb.frame[0] = fb_w;
        fb.frame[1] = fb_h;
        fb.frame[2] = own || F.menu ? vp.xscale : vp.xscale_3d;
        fb.frame[3] = 0.0f;
        const double da = g_gx2_view.da, dbb = g_gx2_view.db;
        const bool has = g_gx2_view.depth_ok;
        float xo = static_cast<float>(F.env_xyoff & 0xffff), yo = static_cast<float>((F.env_xyoff >> 32) & 0xffff);
        if (F.env_xyoff == 0) {
            xo = (2048.0f - fb_w * 0.5f) * 16.0f;
            yo = (2048.0f - fb_h * 0.5f) * 16.0f;
        }
        fb.xyoff[0] = xo;
        fb.xyoff[1] = yo;
        fb.xyoff[2] = has ? static_cast<float>(da) : 0.5f;
        fb.xyoff[3] = has ? static_cast<float>(dbb) : 0.0f;
        fb.proj_fog[0] = F.proj;
        fb.proj_fog[1] = F.fog_min;
        fb.mode[0] = own ? 1 : (g_debug & 4) != 0 ? 0 : F.mode;
        fb.mode[1] = (g_debug & 256) != 0 ? 2 : (g_debug & 16) != 0 ? 1 : 0;
        return block_of(&fb, sizeof fb, g_frame_loc.size, true);
    };
    auto target_block = [&] {  // (a render target's: its view, its size in GS pixels, its XYOFFSET, its depth)
        FrameBlock fb{};
        const Target& t = *g_target;
        std::memcpy(fb.offset, t.offset, sizeof fb.offset);
        fb.frame[0] = t.w;
        fb.frame[1] = t.h;
        fb.frame[2] = 1.0f;
        fb.frame[3] = 0.0f;  // (the y as on the screen: GX2's row 0 is the top, the GS's row 0; the GL backend's 1 is for rows counted from the bottom)
        fb.xyoff[0] = t.xo;
        fb.xyoff[1] = t.yo;
        fb.xyoff[2] = t.da;
        fb.xyoff[3] = t.db;
        fb.proj_fog[0] = t.proj;
        fb.proj_fog[1] = t.fog_min;
        fb.mode[0] = 1;
        return block_of(&fb, sizeof fb, g_frame_loc.size, true);
    };
    if (g_cache.frame == nullptr) g_cache.frame = frame_block(false);
    if (g_cache.normals == nullptr) g_cache.normals = block_of(F.normals, 0x200 * 4, g_normals_loc.size, true);
    if (g_cache.frame == nullptr || g_cache.normals == nullptr) return;
    float fog_col[4];
    {  // FOGCOL (the GS register the game's packets set: R, G, B in the low 24 bits; as the frame's chain left it - the MRP's reader, or
       // the GS replica's walk: mrp_chain_gs_reg, as the PC's mobys)
        const uint64_t fc = g_gx2_view.fog_ok ? g_gx2_view.fogcol : mrp_chain_gs_reg(0x3d);
        fog_col[0] = static_cast<float>(fc & 0xff) / 255.0f;
        fog_col[1] = static_cast<float>((fc >> 8) & 0xff) / 255.0f;
        fog_col[2] = static_cast<float>((fc >> 16) & 0xff) / 255.0f;
        fog_col[3] = 0.0f;
    }

    // GX2's state for the whole call
    GX2SetColorBuffer(cb, GX2_RENDER_TARGET_0);
    if (db != nullptr) GX2SetDepthBuffer(db);
    gx2_shader_mode(g_sh.vertexShader->mode, 1);  // (uniform blocks: a reduced build without any, registers; RAC1_WIIU_MOBY_VS_GPRS)
    const GX2FetchShader* const fetch = (g_debug & 128) != 0 && g_scaled_ok ? &g_sh_scaled.fetchShader : &g_sh.fetchShader;
    GX2SetFetchShader(fetch);
    GX2SetVertexShader(g_sh.vertexShader);
    GX2SetPixelShader(g_sh.pixelShader);
    const GX2PixelShader* cur_ps = g_sh.pixelShader;  // (the pixel shader set: its own or the build without the alpha test)
    const GX2VertexShader* cur_vs = g_sh.vertexShader;  // ((2026-11-01) its own or a fast pair's)
    const GX2PixelShader* want_ps = cur_ps;             // (... the first form's for the batch, set before its draws)
    const GX2VertexShader* want_vs = cur_vs;
    uint32_t draw_fl = 0;  // ((2026-11-01) the batch's flags for the fast pairs' vertex shader, MobyDraw's pCmd.w: TME, ATST << 4, AREF << 8)
    int terms_k = -1;      // ((2026-11-01) RAC1_WIIU_MOBY_UTERMS: the batch's pair takes its terms from MobyTerms - [0] / [1]'s place; -1 not)
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
    GX2SetViewport(static_cast<float>(vp.x), static_cast<float>(win_h - vp.y - vp.h), static_cast<float>(vp.w), static_cast<float>(vp.h), 0.0f, 1.0f);
    // ((2026-12-26) the full-screen menu's mobys, and the title menu's boxes (own_view below), cut at the game's 4:3 frame as on the PC: the
    // original's frame ends there and its animations park the boxes just past it - in the widescreen they stood at the picture's sides)
    auto set_scissor = [&](bool cut) {
        if (g_gx2_perf.pixels_off) {  // (testing: 8 x 8 pixels at the frame's centre - the draws' GPU time without their pixels')
            GX2SetScissor(static_cast<uint32_t>(win_w / 2), static_cast<uint32_t>(win_h / 2), 8, 8);
        } else if (cut && g_target == nullptr && vp.xscale < 1.0f) {
            const int cw = static_cast<int>(static_cast<float>(vp.w) * vp.xscale + 0.5f);
            const int x0 = std::clamp(vp.x + (vp.w - cw) / 2, 0, win_w - 1), y0 = std::clamp(win_h - vp.y - vp.h, 0, win_h - 1);
            GX2SetScissor(static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), static_cast<uint32_t>(std::clamp(cw, 1, win_w - x0)),
                          static_cast<uint32_t>(std::clamp(vp.h, 1, win_h - y0)));
        } else if (g_target != nullptr) {
            GX2SetScissor(0, static_cast<uint32_t>(g_target->y0), static_cast<uint32_t>(win_w), static_cast<uint32_t>(g_target->y1 - g_target->y0));
        } else {  // (the picture's own frame: narrower than the screen in 4:3, and the guard band lets a triangle past its sides)
            const int x0 = std::clamp(vp.x, 0, win_w - 1), y0 = std::clamp(win_h - vp.y - vp.h, 0, win_h - 1);
            GX2SetScissor(static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), static_cast<uint32_t>(std::clamp(vp.w, 1, win_w - x0)),
                          static_cast<uint32_t>(std::clamp(vp.h, 1, win_h - y0)));
        }
    };
    set_scissor(vp.cut_3d);
    GX2SetAttribBuffer(0, static_cast<uint32_t>(g_geo.v_count * sizeof(mrpm::GpuVertex)), sizeof(mrpm::GpuVertex), g_geo.vb);
    if (g_normals_loc.found) GX2SetVertexUniformBlock(g_normals_loc.loc, g_normals_loc.size, g_cache.normals);
    const auto none = static_cast<GX2ChannelMask>(0);
    auto set_mask = [&](GX2ChannelMask m) { GX2SetTargetChannelMasks(m, none, none, none, none, none, none, none); };
    set_mask(GX2_CHANNEL_MASK_RGBA);
    // (testing: RAC1_WIIU_MRP_ZCLIP=1 keeps the z clipping in the game's projection, where the GL backend clamps the depth)
    static const bool keep_zclip = std::getenv("RAC1_WIIU_MRP_ZCLIP") != nullptr && std::getenv("RAC1_WIIU_MRP_ZCLIP")[0] == '1';
    const int mm = g_gx2_view.moby_mip != 0 ? 1 : 0;  // (taken at the prepare: mrp_world_gx2.h gx2_draw_view_take)

    bool own_on = false, frame_set = false;
    auto own_view = [&](bool on) {  // (the boot's title menu's boxes: the game's 4:3 projection, whatever the frame's)
        if (frame_set && on == own_on) return;
        frame_set = true;
        own_on = on;
        if (g_target != nullptr) {
            if (void* fb = target_block(); fb != nullptr && g_frame_loc.found) GX2SetVertexUniformBlock(g_frame_loc.loc, g_frame_loc.size, fb);
            GX2SetRasterizerClipControlEx(TRUE, FALSE, FALSE);
            return;
        }
        set_scissor(on || vp.cut_3d);
        if (on && g_cache.frame_own == nullptr) g_cache.frame_own = frame_block(true);
        void* fb = on ? g_cache.frame_own : g_cache.frame;
        if (fb != nullptr && g_frame_loc.found) GX2SetVertexUniformBlock(g_frame_loc.loc, g_frame_loc.size, fb);
        GX2SetRasterizerClipControlEx(TRUE, (on || F.mode == 1) && !keep_zclip ? FALSE : TRUE, FALSE);  // (z in [-w, w]: GL's clip space)
    };
    const void* bound_joints = nullptr;
    PixelBlock last_px{};
    const void* last_px_blk = nullptr;
    uint64_t last_px_wraps = 0;
    auto set_pixel = [&](const PixelBlock& pb) {
        if (last_px_blk == nullptr || last_px_wraps != g_ring_wraps || !(last_px == pb)) {
            static const bool pswap = std::getenv("RAC1_WIIU_MRP_PSWAP") == nullptr || std::atoi(std::getenv("RAC1_WIIU_MRP_PSWAP")) != 0;
            last_px_blk = block_of(&pb, sizeof pb, g_pixel_loc.size, pswap);
            last_px_wraps = g_ring_wraps;
            last_px = pb;
        }
        if (last_px_blk != nullptr && g_pixel_loc.found) GX2SetPixelUniformBlock(g_pixel_loc.loc, g_pixel_loc.size, last_px_blk);
    };
    // (testing, RAC1_WIIU_MOBY_BENCH=<list>, with RAC1_WIIU_GPU_TIME=1 and RAC1_WIIU_PIXELS_OFF=1: what a draw costs the GPU, a variant a
    // window of 60 calls, on a scene that stands still. 0 as drawn; from 1 on every draw with the first one's blocks, the picture wrong: 1
    // no block set between them, 2 an attribute buffer set for each, 3 a base instance for each, 4 the vertex block set for each, 5 the
    // pixel block, 6 the vertex, the pixel and the joints' blocks; 7 a batch's indices as one draw)
    static const char* const bench_list = std::getenv("RAC1_WIIU_MOBY_BENCH");
    static int bench_calls = 0, bench = 0;
    if (bench_list != nullptr && part != 2) {
        const size_t len = std::strlen(bench_list);
        if (bench_calls++ % 60 == 0 && len != 0) {
            bench = bench_list[static_cast<size_t>(bench_calls / 60) % len] - '0';
            std::printf("[bench] call %d: variant %d\n", bench_calls - 1, bench);
        }
    }
    // ((2026-12-26) RAC1_WIIU_MOBY_CTX: 0 the second form, as drawn; 8 the first form; the others are of the first form's draws)
    const bool second = ctx_frame(F) && g_target == nullptr && bench == 0;
    void *bench_db = nullptr, *bench_jb = nullptr, *bench_tb = nullptr;
    auto bench_one = [&](uint32_t i) {
        const mrpm::DrawCmd& c = draws[i];
        if (bench == 4 || bench == 6) GX2SetVertexUniformBlock(g_draw_loc.loc, g_draw_loc.size, bench_db);
        if ((bench == 5 || bench == 6) && bench_tb != nullptr) GX2SetPixelUniformBlock(g_terms_loc[terms_k], sizeof(MobyTermsBlock), bench_tb);
        if (bench == 6) GX2SetVertexUniformBlock(g_joints_loc.loc, g_joints_loc.size, bench_jb);
        if (bench == 2) GX2SetAttribBuffer(0, static_cast<uint32_t>(g_geo.v_count * sizeof(mrpm::GpuVertex)), sizeof(mrpm::GpuVertex), g_geo.vb);
        const void* const ix = static_cast<const uint32_t*>(g_geo.ib) + c.first_index;
        if (bench == 3) GX2DrawIndexedEx2(GX2_PRIMITIVE_MODE_TRIANGLES, c.count, GX2_INDEX_TYPE_U32, ix, 0, 1, i);
        else GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, c.count, GX2_INDEX_TYPE_U32, ix, 0, 1);
        ++g_draws;
        g_tris += c.count / 3;
    };
    // ---- the second form (RAC1_WIIU_MOBY_CTX) ----
    // the draw being made, longer while the next one goes on from its last index with the same blocks; what its shaders have bound
    uint32_t run_first = 0, run_count = 0, run_base = 0;
    const void *ctx_bound = nullptr, *mats_bound = nullptr;
    uint32_t ctx_pi = ~0u;
    int32_t ctx_mesh = -1;
    bool ctx_can = false;  // (... of that part and mesh: ctx_blocks' answer)
    CtxPixelKey px_key;
    bool px_all = false;
    const void* px_blk = nullptr;
    const auto array_of = [](int bucket) -> const GX2Texture* {  // (a batch's or a look's texture; none: the white one)
        const bool has = bucket >= 0 && static_cast<size_t>(bucket) < g_tex.arrays.size() && g_tex.arrays[static_cast<size_t>(bucket)].surface.image != nullptr;
        return has ? &g_tex.arrays[static_cast<size_t>(bucket)] : &g_white;
    };
    bool in_ctx = false;  // (its shaders set)
    uint32_t turns = 0;   // (how often the call went back to the first form: ~1 KB of commands each)
    PixelBlock px_first{};
    bool px_first_set = true;  // (the first form's pixel block for the batch, set before its first draw)
    if (second) GX2SetAttribBuffer(1, static_cast<uint32_t>(g_geo.cv_count * sizeof(mrpm::CtxVertex)), sizeof(mrpm::CtxVertex), g_geo.cvb);
    auto ctx_flush = [&] {
        if (run_count == 0) return;
        GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, run_count, GX2_INDEX_TYPE_U16, static_cast<const uint16_t*>(g_geo.cib) + run_first, run_base, 1);
        ++g_draws;
        ++g_ctx_draws;
        g_tris += run_count / 3;
        run_count = 0;
    };
    // the first form's shaders, as the batch wants them (nothing to do while they are set)
    auto first_shaders = [&] {
        if (in_ctx) {
            ctx_flush();
            GX2SetFetchShader(fetch);
            in_ctx = false;
            ++turns;
        }
        if (want_vs != cur_vs) GX2SetVertexShader(want_vs);
        cur_vs = want_vs;
        if (want_ps != cur_ps) GX2SetPixelShader(want_ps);
        cur_ps = want_ps;
    };
    auto ring_again = [&] {  // (the ring wrapped during this call: what it held is written again as needed)
        if (g_ring_wraps == g_cache.wraps) return;
        ctx_flush();
        cache_reset(F);
        bound_joints = nullptr;
        ctx_bound = mats_bound = nullptr;
        ctx_pi = ~0u;
        px_blk = nullptr;
        g_cache.frame = frame_block(false);
        g_cache.normals = block_of(F.normals, 0x200 * 4, g_normals_loc.size, true);
        if (g_cache.normals != nullptr && g_normals_loc.found) GX2SetVertexUniformBlock(g_normals_loc.loc, g_normals_loc.size, g_cache.normals);
        frame_set = false;
        own_view(own_on);
    };
    // one draw command: its joints' block (the moby's, relative: first joint 0), its part and record, the indexed draw
    auto draw_one = [&](uint32_t i) {
        first_shaders();
        if (!px_first_set) {
            set_pixel(px_first);
            px_first_set = true;
        }
        ring_again();
        const mrpm::DrawCmd& c = draws[i];
        const uint32_t ci = c.base_instance;
        const uint32_t pi = cmds[4 * ci];
        const mrpm::PartGpu& P = parts[pi];
        const uint32_t jf = static_cast<uint32_t>(std::max(0, P.info[0]));
        uint32_t jc = static_cast<uint32_t>(std::max(0, P.info[1]));
        if (jf >= joints.size()) jc = 0;
        jc = std::min<uint32_t>(jc, static_cast<uint32_t>(joints.size() - std::min<size_t>(jf, joints.size())));
        if (jc > kMaxJoints) {
            if (g_joint_clamps++ < 4) std::printf("[wiiu] mrp_moby_gx2: a moby of %u joints drawn with its first %u\n", jc, kMaxJoints);
            jc = kMaxJoints;
        }
        const uint64_t jkey = static_cast<uint64_t>(jf) | (static_cast<uint64_t>(jc) << 32);
        void*& jb = g_cache.joints[jkey];
        if (jb == nullptr) jb = block_of(jc > 0 ? static_cast<const void*>(&joints[jf]) : static_cast<const void*>(F.normals), jc * 64u, g_joints_loc.size, true);
        void*& db_ = g_cache.draws[i];
        if (db_ == nullptr) {
            DrawBlock d;
            d.part = P;
            d.part.info[0] = 0;
            d.part.info[1] = static_cast<int32_t>(jc);
            std::memcpy(d.cmd, &cmds[4 * ci], sizeof d.cmd);
            d.cmd[3] = draw_fl;  // ((2026-11-01) the batch's flags: the fast pairs' vertex shader's; the main one does not read them)
            db_ = block_of(&d, sizeof d, g_draw_loc.size, true);
        }
        if (jb == nullptr || db_ == nullptr) return;
        if (jb != bound_joints && g_joints_loc.found) {
            GX2SetVertexUniformBlock(g_joints_loc.loc, g_joints_loc.size, jb);
            bound_joints = jb;
        }
        if (g_draw_loc.found) GX2SetVertexUniformBlock(g_draw_loc.loc, g_draw_loc.size, db_);
        if (terms_k >= 0) {  // ((2026-11-01) RAC1_WIIU_MOBY_UTERMS: the draw's terms)
            void*& tb = g_cache.terms[i];
            if (tb == nullptr) {
                const MobyTermsBlock t = moby_terms_cpu(cmds[4 * ci + 1], cmds[4 * ci + 2], draw_fl);
                tb = block_of(&t, sizeof t, sizeof t, true);
            }
            if (tb == nullptr) return;
            GX2SetPixelUniformBlock(g_terms_loc[terms_k], sizeof(MobyTermsBlock), tb);
            bench_tb = tb;
        }
        bench_db = db_;
        bench_jb = jb;
        if (stage < 4) return;
        if ((g_debug & 2048) != 0 && g_draws_this_call++ > 0) return;  // (testing: one draw a call - the screen triangles drawn once)
        static bool dumped = false;
        if (!dumped && c.count >= 3) {  // (the first draw's data, on the log: what the GPU reads)
            dumped = true;
            const uint32_t* ix = static_cast<const uint32_t*>(g_geo.ib) + c.first_index;
            const uint8_t* v = static_cast<const uint8_t*>(g_geo.vb) + static_cast<size_t>(ix[0]) * sizeof(mrpm::GpuVertex);
            std::printf("[wiiu] mrp_moby_gx2: first draw: %u indices from %u (%u %u %u), part %u, joints %u; vertex %u:", c.count, c.first_index, ix[0], ix[1], ix[2], pi, jc,
                        ix[0]);
            for (size_t b = 0; b < sizeof(mrpm::GpuVertex); ++b) std::printf(" %02x", v[b]);
            const float* r = P.rows;
            std::printf("; rows T %g %g %g %g\n", r[12], r[13], r[14], r[15]);
            std::fflush(stdout);
        }
        if ((g_debug & 32) != 0) GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, c.count, 0, 1);
        else GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, c.count, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_geo.ib) + c.first_index, 0, 1);
        ++g_draws;
        g_tris += c.count / 3;
    };

    // the blocks of part `pi` with `mesh` bound: false, that moby in the first form
    auto ctx_bind = [&](uint32_t pi, int32_t mesh) {
        ring_again();
        if (pi == ctx_pi && mesh == ctx_mesh) return ctx_can;
        ctx_flush();  // (before the blocks are made: a wrap of the ring)
        const void *cb_ = nullptr, *mb = nullptr;
        ctx_can = ctx_blocks(F, L, pi, mesh, cb_, mb);
        ctx_pi = pi;
        ctx_mesh = mesh;
        if (!ctx_can) return false;
        if (cb_ != ctx_bound) GX2SetVertexUniformBlock(g_ctx_loc, sizeof(CtxBlock), cb_);
        ctx_bound = cb_;
        if (mb != mats_bound) GX2SetVertexUniformBlock(g_ctx_mats_loc, (*L.ctx_meshes)[static_cast<size_t>(mesh)].rows() * kCtxRowBytes, mb);
        mats_bound = mb;
        return true;
    };
    // the second form's shaders set (`all`: no pixel fails the alpha test or goes with it; `mod`: ctx_modulates, every mip)
    auto ctx_shaders = [&](bool all, bool mod = false) {
        if (!in_ctx) GX2SetFetchShader(&g_ctx_sh.fetchShader);
        in_ctx = true;
        if (cur_vs != g_ctx_sh.vertexShader) GX2SetVertexShader(g_ctx_sh.vertexShader);
        cur_vs = g_ctx_sh.vertexShader;
        const GX2PixelShader* const ps = mod ? g_ctx_mod : all && g_gx2_perf.nokill && g_ctx_ps[mm][1] != nullptr ? g_ctx_ps[mm][1] : g_ctx_ps[mm][0];
        if (cur_ps != ps) {
            ctx_flush();
            GX2SetPixelShader(ps);
        }
        cur_ps = ps;
    };
    auto ctx_pixels = [&](const CtxPixelKey& k, bool all) -> const void* {  // (a block of them made)
        CtxPixelBlock b;
        {
            const mrpm::GpuFloats rules;
            ctx_pixel_fill(k, all, fog_col, b);
        }
        ++g_ctx_px;
        return block_of(&b, sizeof b, sizeof b, true);
    };
    // a draw command in its second form (`pk` its batch's part of the pixels' key)
    auto draw_second = [&](uint32_t i, CtxPixelKey pk, bool all) {
        const mrpm::CtxDraw& x = (*F.ctx)[i];
        const uint32_t* const rec = &cmds[4 * draws[i].base_instance];
        if (!ctx_bind(rec[0], x.mesh)) {
            ++g_ctx_old;
            draw_one(i);
            return;
        }
        pk.word = mm != 0 ? rec[1] & kCtxWordAuto : rec[1];
        pk.layer = x.layer;
        if (px_blk == nullptr || px_all != all || !(px_key == pk)) {
            ctx_flush();
            px_blk = ctx_pixels(pk, all);
            if (px_blk == nullptr) return;
            px_key = pk;
            px_all = all;
            GX2SetPixelUniformBlock(g_ctx_pixel_loc, sizeof(CtxPixelBlock), px_blk);
        }
        ctx_shaders(all);
        ++g_ctx_runs;
        const uint32_t base = (*L.ctx_meshes)[static_cast<size_t>(x.mesh)].first_vertex, count = draws[i].count;
        if (run_count != 0 && run_first + run_count == x.first && run_base == base) {
            run_count += count;
            return;
        }
        ctx_flush();
        run_first = x.first;
        run_count = count;
        run_base = base;
    };

    g_draws_this_call = 0;
    int cur_bucket = -2;
    uint32_t cur_sampler = ~0u;
    // ---- the mobys drawn by their meshes' steps (RAC1_WIIU_MOBY_STEPS) ----
    // moby `i`: its blocks once, then per step its texture's state when it is another's and the draw. `px`: the blocks of the pixels' state, by look
    // (null: a wrap of the ring dropped them)
    // (`sel`: every step; of a batch drawn once - RAC1_WIIU_MOBY_ONCE -, those with holes alone, their Z; or every one, the opaque with their Z)
    enum Sel { kEvery, kHoles, kColours };
    bool glass = false;  // (the batch's test is the mobys': what is all under 0x60 writes no Z)
    int z_writes = -1;  // (the depth's writes as last set by a batch drawn once; -1: not by one)
    auto z_write = [&](bool on) {
        if (z_writes == (on ? 1 : 0)) return;
        z_writes = on ? 1 : 0;
        GX2SetDepthOnlyControl(TRUE, on ? TRUE : FALSE, GX2_COMPARE_FUNC_LEQUAL);
    };
    auto draw_moby = [&](uint32_t i, CtxPixelKey pk, bool all, Sel sel) {
        ring_again();
        const mrpm::CtxMoby& x = (*F.mobys)[i];
        const Cache::Moby* const mb = ctx_moby_blocks(F, L, i);
        if (mb == nullptr) return;
        Cache::Pixels* px = nullptr;
        for (size_t k = 0; k < g_cache.pixels_n; ++k)
            if (Cache::Pixels& q = g_cache.pixels[k]; q.fl == pk.fl && q.fog == pk.fog && q.all == all && q.mm == mm) px = &q;
        if (px == nullptr) {
            if (g_cache.pixels.size() == g_cache.pixels_n) g_cache.pixels.emplace_back();
            px = &g_cache.pixels[g_cache.pixels_n++];
            px->fl = pk.fl;
            px->fog = pk.fog;
            px->all = all;
            px->mm = mm;
            px->of.assign(L.ctx_looks->size(), nullptr);
        }
        const bool mods = g_ctx_mod != nullptr && all && mm != 0 && (pk.fl & 1u) != 0 && g_sampler_ok;
        const mrpm::CtxMesh& M = (*L.ctx_meshes)[x.mesh];
        if (mb->mats != mats_bound) GX2SetVertexUniformBlock(g_ctx_mats_loc, M.rows() * kCtxRowBytes, mb->mats);
        mats_bound = mb->mats;
        const mrpm::CtxStep* st = L.ctx_steps->data() + M.first_step;
        uint32_t drawn = 0;
        for (const mrpm::CtxStep* const end = st + M.steps; st != end; ++st) {
            if (sel != kEvery) {
                const StepAlpha& a = g_solid.step[static_cast<size_t>(st - L.ctx_steps->data())];
                const bool solid = a.need < 256 && tinted_alpha(x, st->sub != 0 ? 1u : 0u, a.least) >= a.need;
                if (sel == kHoles && solid) continue;
                if (sel == kHoles && glass && no_pixel(x, st->sub != 0 ? 1u : 0u, a)) {
                    g_once_glass_tris += st->count / 3;
                    continue;
                }
                if (sel == kColours) z_write(solid);
                (sel == kHoles ? g_once_cut_tris : g_once_tris) += st->count / 3;
            }
            ++drawn;
            const void* const cb_ = st->sub != 0 ? mb->sub : mb->ctx;
            if (cb_ != ctx_bound) GX2SetVertexUniformBlock(g_ctx_loc, sizeof(CtxBlock), cb_);
            ctx_bound = cb_;
            const uint32_t look = st->before != 0 ? x.look : st->look;
            const mrpm::CtxLook& t = (*L.ctx_looks)[look];
            const bool mod = mods && ctx_modulates(t.word);
            ctx_shaders(all, mod);
            if ((t.word & 1u) == 0 || cur_bucket == -2) {  // (the white texture: any array, any sampler)
                if (t.bucket != cur_bucket) {
                    cur_bucket = t.bucket;
                    if (g_sampler_ok) GX2SetPixelTexture(array_of(t.bucket), g_sampler_loc);
                }
                const uint32_t most = (t.word >> 22) & 7u, sampler = mod ? t.sampler | (1 + most) << 8 : t.sampler;
                if (sampler != cur_sampler) {
                    cur_sampler = sampler;
                    if (g_sampler_ok) GX2SetPixelSampler(mod ? &g_mod_samplers[most][t.sampler & 15u] : &g_samplers[mm][t.sampler], g_sampler_loc);
                }
            }
            g_ctx_mod_tris += mod ? st->count / 3 : 0;
            const void*& pb_ = px->of[look];
            if (pb_ == nullptr) {
                pk.word = mm != 0 ? t.word & kCtxWordAuto : t.word;
                pk.layer = t.layer;
                if (mm != 0) {  // (every level: the texture's size for its derivatives, ctx_pixel_fill)
                    const GX2Texture* const a = array_of(t.bucket);
                    pk.w = static_cast<int32_t>(a->surface.width);
                    pk.h = static_cast<int32_t>(a->surface.height);
                }
                pb_ = ctx_pixels(pk, all);
                if (pb_ == nullptr) return;
            }
            if (pb_ != px_blk) GX2SetPixelUniformBlock(g_ctx_pixel_loc, sizeof(CtxPixelBlock), pb_);
            px_blk = pb_;
            GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, st->count, GX2_INDEX_TYPE_U16, static_cast<const uint16_t*>(g_geo.cib) + st->first, M.first_vertex, 1);
            g_tris += st->count / 3;
        }
        ++g_ctx_mobys;
        g_ctx_steps += drawn;
        g_draws += drawn;
    };
    for (const mrpm::Batch& b : batches) {
        const mrpm::Key& k = b.key;
        if (k.caster_only) continue;  // (the casters' cache: the shadow maps' only)
        if ((part == 1 && k.deferred) || (part == 2 && !k.deferred)) continue;  // ((2026-10-30) the drop shadows between: wiiu_gfx.cpp)
        if (k.rt != (g_target != nullptr ? g_target->moby : 0u)) {  // (the menus' item models: drawn into their targets by mrp_moby_gx2_draw_target)
            if (g_target == nullptr) ++g_skipped_rt;
            continue;
        }
        if (k.mobys && !second) continue;  // (a frame of no use here: frame_by_draws made another above)
        {  // the batch's draw commands checked against what they read (the GL backend's check): one outside is refused
            bool ok = static_cast<uint64_t>(b.first) + b.count <= (k.mobys ? F.mobys->size() : draws.size());
            for (uint32_t i = b.first; ok && !k.mobys && i < b.first + b.count; ++i) {
                const mrpm::DrawCmd& c = draws[i];
                ok = static_cast<uint64_t>(c.first_index) + c.count <= g_geo.i_count && c.base_vertex == 0 && c.instances == 1 &&
                     (static_cast<uint64_t>(c.base_instance) + 1) * 4 <= cmds.size() && cmds[4 * c.base_instance] < parts.size();
            }
            if (!ok) {
                if (g_refused++ < 8)
                    std::printf("[wiiu] mrp_moby_gx2: batch refused: first %u count %u (%zu draw commands, %zu records, %zu indices)\n", b.first, b.count, draws.size(),
                                cmds.size(), g_geo.i_count);
                continue;
            }
        }
        ++g_batches;
        ctx_flush();  // (before anything of the batch's is set)
        own_view(k.own_view);
        const GX2Texture* const bt = array_of(k.bucket);
        if (k.bucket != cur_bucket && !k.mobys) {  // (a moby's: its steps')
            if (g_sampler_ok) GX2SetPixelTexture(bt, g_sampler_loc);
            cur_bucket = k.bucket;
        }
        if ((k.sampler & 15u) != cur_sampler && !k.mobys) {
            cur_sampler = k.sampler & 15u;
            if (g_sampler_ok) GX2SetPixelSampler(&g_samplers[mm][cur_sampler], g_sampler_loc);
        }
        PixelBlock pb{};
        std::memcpy(pb.fog_col, fog_col, sizeof pb.fog_col);
        pb.a[0] = gs::field(k.prim, 4, 1) != 0 ? 1 : 0;
        pb.a[1] = static_cast<int32_t>(gs::field(k.test, 0, 1));
        pb.a[2] = static_cast<int32_t>(gs::field(k.test, 1, 3));
        pb.a[3] = static_cast<int32_t>(gs::field(k.test, 4, 8));
        pb.b[0] = static_cast<int32_t>(gs::field(k.test, 12, 2));
        pb.b[1] = g_gx2_view.moby_mip;
        pb.b[2] = (g_debug & 2) != 0 ? 3 : (g_debug & 4096) != 0 ? 1 : (g_debug & 8192) != 0 ? 2 : g_render_shade;
        if ((g_debug & 2) != 0) pb.a[1] = 0;
        pb.b[3] = g_mrp_moby_fog != 0 && gs::field(k.prim, 5, 1) != 0 ? 1 : 0;
        if ((g_debug & 2) != 0) GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
        else gs::set_blend_gx2(k.prim, k.alpha);
        // the depth: the GS's GEQUAL / GREATER on the host's depth as LEQUAL / LESS; ZMSK: no writes; no test: no writes (as GL)
        const uint32_t ztst = gs::field(k.test, 17, 2);
        const bool ztest = db != nullptr && gs::field(k.test, 16, 1) != 0 && ztst != 1 && (g_debug & 1) == 0;
        const bool zwrite = ztest && gs::field(k.zbuf, 32, 1) == 0;
        const GX2CompareFunction zf = ztst == 0 ? GX2_COMPARE_FUNC_NEVER : ztst == 2 ? GX2_COMPARE_FUNC_LEQUAL : GX2_COMPARE_FUNC_LESS;
        // the alpha test's fail modes (the GL backend's split): with Z writes and an alpha test whose failing pixels write one of
        // colour / Z (AFAIL FB_ONLY / ZB_ONLY / RGB_ONLY), the Z first (colour masked: the pixels the GS writes Z for), then the
        // colour against it with LEQUAL and no Z writes (the pixels it writes colour for)
        static const bool no_split = std::getenv("RAC1_GS_AFAIL_SPLIT") != nullptr && std::atoi(std::getenv("RAC1_GS_AFAIL_SPLIT")) == 0;
        const bool split = !no_split && zwrite && pb.a[1] != 0 && pb.a[2] != 1 && pb.b[0] != 0;
        // ((2026-11-01) RAC1_WIIU_MOBY_FAST) the fast pair when the batch has no debug: its block's extra words (the bound array's size, the
        // kill rule of mrp_moby.frag: a failing pixel discarded in the colour pass with AFAIL KEEP / ZB_ONLY, in the depth pass but ZB_ONLY)
        const bool noat = g_gx2_perf.nokill && (pb.a[1] == 0 || pb.a[2] == 1);
        const int fk = noat && g_fast_ok[1] ? 1 : 0;
        const bool fast = g_fast_ok[fk] && pb.b[2] == 0 && (g_debug & 2) == 0;
        draw_fl = static_cast<uint32_t>(pb.a[0]) | static_cast<uint32_t>(pb.a[2]) << 4 | static_cast<uint32_t>(pb.a[3]) << 8;
        if (fast) {
            const float tw = static_cast<float>(bt->surface.width), th = static_cast<float>(bt->surface.height);
            std::memcpy(&pb.c[1], &tw, 4);
            std::memcpy(&pb.c[2], &th, 4);
        }
        auto kill_rule = [&] { pb.c[3] = fast ? ((pb.c[0] == 0 && (pb.b[0] == 0 || pb.b[0] == 2)) || (pb.c[0] == 1 && pb.b[0] != 2) ? 1 : 0) : 0; };
        terms_k = fast && g_fast_ut_ok[fk] ? fk : -1;
        {  // (Gx2Perf::nokill: the build without the alpha test when the batch's is off or ALWAYS - its pixels all pass, no discard)
            const WHBGfxShaderGroup* fp = terms_k >= 0 ? &g_fast_ut[fk] : fast ? &g_fast[fk] : nullptr;
            const GX2PixelShader* ps = fp != nullptr ? fp->pixelShader : noat && g_ps_noat != nullptr ? g_ps_noat : g_sh.pixelShader;
            const GX2VertexShader* vs = fp != nullptr ? fp->vertexShader : g_sh.vertexShader;
            want_vs = vs;
            want_ps = ps;
        }
        const bool batch2 = second && fast && terms_k < 0 && ctx_key(k);
        if (!batch2) first_shaders();
        // the batch's draws: in the second form when it may be, its pixels all kept without an alpha test or when none of the failing goes
        auto draw_all = [&](uint32_t first, uint32_t count) {
            if (!batch2) {
                set_pixel(pb);
                for (uint32_t i = first; i < first + count; ++i) draw_one(i);
                return;
            }
            const bool all = pb.a[1] == 0 || pb.a[2] == 1 || pb.c[3] == 0;
            CtxPixelKey pk;
            pk.fl = all ? draw_fl & 1u : draw_fl;
            pk.fog = static_cast<uint32_t>(pb.b[3]);
            if (k.mobys) {
                for (uint32_t i = first; i < first + count; ++i) draw_moby(i, pk, all, kEvery);
                ctx_pi = ~0u;  // (its blocks are not a part's)
                px_key.layer = -2;
                return;
            }
            px_first = pb;
            px_first_set = false;
            if (mm != 0) {  // (every level: the texture's size for its derivatives, ctx_pixel_fill)
                pk.w = static_cast<int32_t>(bt->surface.width);
                pk.h = static_cast<int32_t>(bt->surface.height);
            }
            for (uint32_t i = first; i < first + count; ++i) draw_second(i, pk, all);
            ctx_flush();
            px_first_set = true;
        };
        // ((2026-12-27) RAC1_WIIU_MOBY_ONCE: each moby's opaque steps once, their Z with their colour; what they blend with is hidden whole)
        const bool once = split && k.mobys && batch2 && zf == GX2_COMPARE_FUNC_LEQUAL && moby_once_on() && g_solid.step.size() == L.ctx_steps->size() &&
                          g_solid.mesh.size() == L.ctx_meshes->size() && (gs::field(k.prim, 6, 1) == 0 || (k.alpha & 0xffu) == 0x44u);
        if (once) {
            const auto pixels_of = [&](int z_first, bool& all) {  // (as draw_all's)
                pb.c[0] = z_first;
                kill_rule();
                all = pb.a[1] == 0 || pb.a[2] == 1 || pb.c[3] == 0;
                CtxPixelKey pk;
                pk.fl = all ? draw_fl & 1u : draw_fl;
                pk.fog = static_cast<uint32_t>(pb.b[3]);
                return pk;
            };
            bool all_z = false, all_c = false;
            const CtxPixelKey pk_z = pixels_of(1, all_z), pk_c = pixels_of(0, all_c);
            z_writes = -1;
            glass = moby_glass_on() && gs::field(k.test, 0, 4) == 0xb && gs::field(k.test, 4, 8) >= 0x60;  // (alpha >= AREF)
            for (uint32_t i = b.first; i < b.first + b.count; ++i) {
                const mrpm::CtxMoby& x = (*F.mobys)[i];
                const StepAlpha& a = g_solid.mesh[x.mesh];
                const bool solid = a.need < 256 && tinted_alpha(x, 0, a.least) >= a.need && tinted_alpha(x, 1, a.least) >= a.need;
                ++g_once_mobys;
                if (!solid && glass && no_pixel(x, 0, a) && no_pixel(x, 1, a)) {
                    ++g_once_glass;
                    const mrpm::CtxMesh& M = (*L.ctx_meshes)[x.mesh];
                    for (uint32_t s = M.first_step; s < M.first_step + M.steps; ++s) g_once_glass_tris += (*L.ctx_steps)[s].count / 3;
                } else if (!solid) {
                    ++g_once_cut;
                    set_mask(none);
                    z_write(true);
                    draw_moby(i, pk_z, all_z, kHoles);
                    set_mask(GX2_CHANNEL_MASK_RGBA);
                }
                draw_moby(i, pk_c, all_c, kColours);
            }
            z_write(false);
            ctx_pi = ~0u;  // (its blocks are not a part's)
            px_key.layer = -2;
        }
        // (a batch of whole mobys with the split: one moby after the other - their Z all first, one's colour would be hidden by the next's)
        for (uint32_t one = split && k.mobys ? 1u : std::max(b.count, 1u), at = b.first; !once && (bench == 0 || bench >= 8) && at < b.first + b.count; at += one) {
            if (split) {
                GX2SetDepthOnlyControl(TRUE, TRUE, zf);
                set_mask(none);
                pb.c[0] = 1;
                kill_rule();
                draw_all(at, one);
                set_mask(GX2_CHANNEL_MASK_RGBA);
                GX2SetDepthOnlyControl(TRUE, FALSE, ztst != 0 ? GX2_COMPARE_FUNC_LEQUAL : GX2_COMPARE_FUNC_NEVER);
            } else {
                GX2SetDepthOnlyControl(ztest ? TRUE : FALSE, zwrite ? TRUE : FALSE, zf);
            }
            pb.c[0] = 0;
            kill_rule();
            draw_all(at, one);
        }
        if (bench != 0 && bench < 8 && b.count != 0) {  // (testing: bench_one)
            GX2SetDepthOnlyControl(ztest ? TRUE : FALSE, zwrite ? TRUE : FALSE, zf);
            pb.c[0] = 0;
            kill_rule();
            set_pixel(pb);
            draw_one(b.first);
            if (bench == 7) {
                uint32_t n = 0;
                for (uint32_t i = b.first + 1; i < b.first + b.count; ++i) n += draws[i].count;
                n = std::min<uint32_t>(n, static_cast<uint32_t>(g_geo.i_count) / 3 * 3);
                if (n != 0) GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, n, GX2_INDEX_TYPE_U32, g_geo.ib, 0, 1);
                g_draws += n != 0 ? 1 : 0;
                g_tris += n / 3;
            } else {
                for (uint32_t i = b.first + 1; i < b.first + b.count; ++i) bench_one(i);
            }
        }
    }

    ctx_flush();
    g_ctx_turns += turns;

    // the state left as the header says
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
    set_mask(GX2_CHANNEL_MASK_RGBA);
    GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
    GX2SetRasterizerClipControlEx(TRUE, TRUE, FALSE);
    GX2SetViewport(0.0f, 0.0f, static_cast<float>(win_w), static_cast<float>(win_h), 0.0f, 1.0f);
    GX2SetScissor(0, 0, static_cast<uint32_t>(win_w), static_cast<uint32_t>(win_h));
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);

    g_cpu_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (g_calls % 120 == 0) {  // (the log: what was drawn, the CPU's time in these calls)
        std::printf("[wiiu] mrp_moby_gx2: last 120 calls: %.1f draws, %.1f triangles, %.1f batches, %.2f ms CPU a call; %llu batches refused, %llu render-target "
                    "batches left to the 2D; level vertices %zu, indices %zu\n",
                    static_cast<double>(g_draws) / 120.0, static_cast<double>(g_tris) / 120.0, static_cast<double>(g_batches) / 120.0, g_cpu_ms / 120.0,
                    static_cast<unsigned long long>(g_refused), static_cast<unsigned long long>(g_skipped_rt), g_geo.v_count, g_geo.i_count);
        if (g_ctx_ok) {
            std::printf("[wiiu] mrp_moby_gx2: one context a moby, last 120 calls: %.1f whole mobys in %.1f draws, %.1f draws for %.1f runs, %.1f in the first form (%.1f turns), "
                        "%.1f contexts, %.1f meshes (%.1f matrices, %.1f second factors), %.1f pixel blocks; %.1f matrices made at their poses\n",
                        static_cast<double>(g_ctx_mobys) / 120.0, static_cast<double>(g_ctx_steps) / 120.0, static_cast<double>(g_ctx_draws) / 120.0, static_cast<double>(g_ctx_runs) / 120.0,
                        static_cast<double>(g_ctx_old) / 120.0, static_cast<double>(g_ctx_turns) / 120.0, static_cast<double>(g_ctx_parts) / 120.0, static_cast<double>(g_ctx_meshes) / 120.0,
                        static_cast<double>(g_ctx_mat_n) / 120.0, static_cast<double>(g_ctx_q2_n) / 120.0, static_cast<double>(g_ctx_px) / 120.0, static_cast<double>(g_ctx_here) / 120.0);
            g_ctx_here = 0;
            if (g_pose_cmp != 0 || g_pose_full != 0)
                std::printf("[wiiu] mrp_moby_gx2: the poses' blocks so far: %llu against the draw's own, %llu differ; %llu without room\n", static_cast<unsigned long long>(g_pose_cmp),
                            static_cast<unsigned long long>(g_pose_diff), static_cast<unsigned long long>(g_pose_full));
            std::printf("[wiiu] mrp_moby_gx2: ... left to the first form so far: light row 7 %llu, a light below 0 %llu, the lights' sum %llu, the sub-mesh colour %llu, no "
                        "mesh %llu; the matrices' bytes turned by the %s\n",
                        static_cast<unsigned long long>(g_ctx_no[kCtxTintRow]), static_cast<unsigned long long>(g_ctx_no[kCtxLightSign]),
                        static_cast<unsigned long long>(g_ctx_no[kCtxLightSum]), static_cast<unsigned long long>(g_ctx_no[kCtxSub]),
                        static_cast<unsigned long long>(g_ctx_no[kCtxMesh]), g_ctx_be ? "GPU" : "CPU");
            if (g_once_mobys != 0) {
                std::printf("[wiiu] mrp_moby_gx2: drawn once, last 120 calls: %.1f mobys (%.1f of them with holes, %.1f of glass), %.1f triangles, %.1f of holes twice, %.1f of glass once; %.1f triangles' pixels the texture times the colour alone\n",
                            static_cast<double>(g_once_mobys) / 120.0, static_cast<double>(g_once_cut) / 120.0, static_cast<double>(g_once_glass) / 120.0, static_cast<double>(g_once_tris) / 120.0,
                            static_cast<double>(g_once_cut_tris) / 120.0, static_cast<double>(g_once_glass_tris) / 120.0, static_cast<double>(g_ctx_mod_tris) / 120.0);
                g_once_mobys = g_once_cut = g_once_tris = g_once_cut_tris = g_once_glass = g_once_glass_tris = 0;
            }
            g_ctx_draws = g_ctx_runs = g_ctx_old = g_ctx_turns = g_ctx_parts = g_ctx_meshes = g_ctx_mat_n = g_ctx_q2_n = g_ctx_px = g_ctx_mobys = g_ctx_steps = g_ctx_mod_tris = 0;
        }
        std::fflush(stdout);
        g_draws = g_batches = g_tris = 0;
        g_cpu_ms = 0.0;
    }
}

// ---- (2026-11-02) RAC1_WIIU_MOBY_DL: the mobys' draws recorded into a display list ahead of their place ----------------------------
// wiiu_gfx.cpp's draw_frame records the TV's mobys (both parts when the drop shadows go between them) while the main thread would wait
// for the world's second half, and calls the lists where the mobys are drawn: the GPU runs the same commands in the same place, the CPU
// makes them earlier. Recorded only when nothing in the call can wait for the GPU: the level's textures and geometry ready (the first
// frames of a level draw directly), the blocks' ring with room for the call (wrapped before the recording when it lacks it; a wrap that
// must still wait inside it gives no block: ring_alloc), the list's estimate within its buffer. Two buffers (frames in flight: the one
// the GPU may still read is the other one)
namespace {
constexpr uint32_t kDlBytes = 3u << 20;  // (3 MB: ~4,400 draw commands by the estimate - 640 bytes each, ~170 measured; 1.5 MB until 2026-11-10: Kalebo past it every frame)
constexpr int kDlSlots = 2;
uint8_t* g_dl_buf[kDlSlots] = {};
int g_dl_slot = 0;
const uint8_t* g_dl_at[2] = {};
uint32_t g_dl_size[2] = {};
uint64_t g_dl_calls = 0, g_dl_draws = 0, g_dl_bytes = 0, g_dl_big = 0, g_dl_not = 0, g_dl_empty = 0;
uint32_t g_dl_max = 0;
}  // namespace

void mrp_moby_gx2_dl_probe();

void mrp_moby_gx2_make() {
    mrpm::FrameView F;
    (void)mrpm::frame_view(F);
}

bool mrp_moby_gx2_record(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp, bool two_parts) {
    g_dl_size[0] = g_dl_size[1] = 0;
    static const bool on = std::getenv("RAC1_WIIU_MOBY_DL") == nullptr || std::atoi(std::getenv("RAC1_WIIU_MOBY_DL")) != 0;
    static const int stage = std::getenv("RAC1_WIIU_MRP_STAGE") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_MRP_STAGE")) : 4;
    if (!on || !g_ready || cb == nullptr || stage < 4 || g_ring == nullptr) return false;
    mrpm::FrameView F;
    mrpm::LevelView L;
    if (!mrpm::frame_view(F) || !mrpm::level_view(L) || F.batches->empty()) {
        ++g_dl_empty;
        return false;
    }
    if (tex_due(L) || L.loads != g_geo.loads) {  // (a new level, or more textures: drawn directly, its waits outside any list)
        ++g_dl_not;
        return false;
    }
    geo_sync(L);  // (the level's appended vertices: copied here, a larger buffer's wait outside the list)
    mrp_moby_gx2_dl_probe();
    if (g_geo.vb == nullptr || g_geo.ib == nullptr) return false;
    if (!F.mobys->empty() && !ctx_frame(F)) mrpm::frame_by_draws(F);  // (as in the draw)
    // (the draw commands drawn - each one twice in a batch with the alpha test's split, counted twice here whatever the split -: measured
    // on the console 155-161 bytes each - three blocks and the draw -, 320 counted; a batch's state and pixel block: 1 KB counted)
    size_t nd = 0, nb = 0, ns = 0;  // (`ns`: the steps of the whole mobys, RAC1_WIIU_MOBY_STEPS, as two draws each too: a moby's three blocks are less than its steps' room)
    for (const mrpm::Batch& b : *F.batches) {
        if (b.key.caster_only || b.key.rt != 0) continue;
        ++nb;
        if (!b.key.mobys) nd += b.count;
        else
            for (uint32_t i = b.first; i < b.first + b.count; ++i) ns += (*L.ctx_meshes)[(*F.mobys)[i].mesh].steps + 1;
    }
    const uint64_t est = static_cast<uint64_t>(nd + ns) * 2 * 320 + static_cast<uint64_t>(nb) * 1024 + (64u << 10);
    if (est > kDlBytes) {
        ++g_dl_big;
        return false;
    }
    auto ring_room = [](uint64_t bytes) {  // (the ring wrapped now, waiting as it would, when the call may not fit before its end)
        const uint32_t off = (g_ring_off + GX2_UNIFORM_BLOCK_ALIGNMENT - 1) & ~(GX2_UNIFORM_BLOCK_ALIGNMENT - 1);
        if (off + bytes <= kRingBytes) return;
        const auto need = static_cast<uint32_t>(bytes);
        if (void* p = ring_alloc(need); p != nullptr) {
            g_ring_off = static_cast<uint32_t>(static_cast<uint8_t*>(p) - g_ring);
            g_ring_use.cur -= need;
        }
    };
    // ((2026-12-26) RAC1_WIIU_MOBY_CTX) the second form's blocks made first, outside the list: which draws keep the first is known then, and
    // the room they need. A wrap for the rest leaves them good: at the ring's end, a whole ring before it is written there again
    static const bool benching = std::getenv("RAC1_WIIU_MOBY_BENCH") != nullptr;
    bool ctx = ctx_frame(F) && !benching;
    static std::vector<uint8_t> first_form;  // (per draw command)
    size_t nd2 = 0;
    if (ctx) {
        const auto each = [&](auto&& fn) {
            for (const mrpm::Batch& b : *F.batches) {
                if (b.key.mobys || !ctx_key(b.key) || static_cast<uint64_t>(b.first) + b.count > F.draws->size()) continue;
                for (uint32_t i = b.first; i < b.first + b.count; ++i) {
                    const uint32_t ci = (*F.draws)[i].base_instance;
                    if ((static_cast<uint64_t>(ci) + 1) * 4 > F.cmds->size()) continue;
                    const uint32_t pi = (*F.cmds)[4 * ci];
                    if (pi < F.parts->size()) fn(i, pi, (*F.ctx)[i]);
                }
            }
        };
        uint64_t need = 64u << 10;
        const auto block_room = [&](const mrpm::CtxMesh& M) { return (M.rows() + 4) * kCtxRowBytes + GX2_UNIFORM_BLOCK_ALIGNMENT; };
        for (const mrpm::CtxMoby& x : *F.mobys) need += 2 * sizeof(CtxBlock) + block_room((*L.ctx_meshes)[x.mesh]);
        uint32_t last_pi = ~0u;
        int32_t last_mesh = -1;
        each([&](uint32_t, uint32_t pi, const mrpm::CtxDraw& x) {
            if ((pi == last_pi && x.mesh == last_mesh) || x.mesh < 0) return;
            last_pi = pi;
            last_mesh = x.mesh;
            need += sizeof(CtxBlock) + block_room((*L.ctx_meshes)[static_cast<size_t>(x.mesh)]);
        });
        if (need > kRingBytes / 4) {
            ++g_dl_big;
            return false;
        }
        ring_room(need);
        if (!cache_holds(F)) cache_reset(F);
        for (uint32_t i = 0; i < F.mobys->size(); ++i) (void)ctx_moby_blocks(F, L, i);
        first_form.assign(F.draws->size(), 1);
        bool can = false, was_old = true;
        uint32_t turns = 0;
        last_pi = ~0u;
        each([&](uint32_t i, uint32_t pi, const mrpm::CtxDraw& x) {
            if (pi != last_pi || x.mesh != last_mesh) {
                const void *a = nullptr, *m = nullptr;
                last_pi = pi;
                last_mesh = x.mesh;
                can = ctx_blocks(F, L, pi, x.mesh, a, m);
            }
            turns += !can && !was_old ? 1 : 0;
            was_old = !can;
            first_form[i] = can ? 0 : 1;
            nd2 += can ? 1 : 0;
        });
        if (2 * turns > 800) {  // (a split batch draws twice: 1 MB of the list's 3 at most)
            if (!F.mobys->empty()) mrpm::frame_by_draws(F);  // (the whole frame in the first form: not recorded, this once)
            g_ctx_off_serial = F.serial;
            ++g_dl_big;
            return false;
        }
    }
    // (the ring: per draw command its block and a terms block, per batch two pixel blocks, per moby - its joints' range - one joints'
    // block of 8 KB: the ranges counted)
    static std::vector<uint32_t> jfs;
    jfs.clear();
    size_t nd1 = 0;  // (the draws of the first form)
    for (const mrpm::Batch& b : *F.batches) {
        if (b.key.mobys || b.key.caster_only || b.key.rt != 0 || static_cast<uint64_t>(b.first) + b.count > F.draws->size()) continue;
        for (uint32_t i = b.first; i < b.first + b.count; ++i) {
            const uint32_t ci = (*F.draws)[i].base_instance;
            if ((static_cast<uint64_t>(ci) + 1) * 4 > F.cmds->size()) continue;
            const uint32_t pi = (*F.cmds)[4 * ci];
            if (ctx && first_form[i] == 0) continue;
            ++nd1;
            if (pi < F.parts->size()) jfs.push_back(static_cast<uint32_t>(std::max(0, (*F.parts)[pi].info[0])));
        }
    }
    std::sort(jfs.begin(), jfs.end());
    const size_t nj = static_cast<size_t>(std::unique(jfs.begin(), jfs.end()) - jfs.begin()) + 1;
    // (... a draw of the second form, a whole moby's step: its pixel block, in both of a split batch's passes)
    const uint64_t ring_need = static_cast<uint64_t>(ctx ? nd1 : nd) * (g_draw_loc.size + 2 * GX2_UNIFORM_BLOCK_ALIGNMENT) + static_cast<uint64_t>(nj) * g_joints_loc.size +
                               static_cast<uint64_t>(nb) * 2 * GX2_UNIFORM_BLOCK_ALIGNMENT + static_cast<uint64_t>(nd2 + ns) * 2 * GX2_UNIFORM_BLOCK_ALIGNMENT + (64u << 10);
    if (ring_need > kRingBytes / 4) {
        ++g_dl_big;
        return false;
    }
    ring_room(ring_need);
    if (ctx) g_cache.wraps = g_ring_wraps;
    g_dl_slot = (g_dl_slot + 1) % kDlSlots;
    uint8_t*& buf = g_dl_buf[g_dl_slot];
    if (buf == nullptr) {
        buf = static_cast<uint8_t*>(MEMAllocFromDefaultHeapEx(kDlBytes, 0x100));
        if (buf == nullptr) {
            ++g_dl_not;
            return false;
        }
        // (GX2 writes a list through the write-gather pipe, around the CPU's cache: the heap's memory may still have lines in the cache,
        // dirty ones written back later over the recorded commands - the GPU running garbage, a hang. Out of the cache once, here; the
        // CPU never touches the buffer again)
        DCFlushRange(buf, kDlBytes);
        std::printf("[wiiu] mrp_moby_gx2: display list buffer %d: %u KB\n", g_dl_slot, kDlBytes >> 10);
    }
    const uint64_t draws0 = g_draws, calls0 = g_calls;
    g_recording = true;
    GX2BeginDisplayListEx(buf, kDlBytes, FALSE);
    mrp_moby_gx2_draw(cb, db, vp, two_parts ? 1 : 0);
    g_dl_size[0] = GX2EndDisplayList(buf);
    g_dl_at[0] = buf;
    uint32_t used = g_dl_size[0];
    if (two_parts) {
        const uint32_t off = (used + 0xff) & ~0xffu;
        g_dl_at[1] = buf + off;
        GX2BeginDisplayListEx(buf + off, kDlBytes - off, FALSE);
        mrp_moby_gx2_draw(cb, db, vp, 2);
        g_dl_size[1] = GX2EndDisplayList(buf + off);
        used = off + g_dl_size[1];
    }
    g_recording = false;  // (no DCFlushRange: the list is not in the CPU's cache - see the allocation)
    ++g_dl_calls;
    if (g_calls / 120 == calls0 / 120) g_dl_draws += g_draws - draws0;  // (the draws' count not cleared by the log meanwhile)
    g_dl_bytes += used;
    g_dl_max = std::max(g_dl_max, used);
    if (g_dl_calls % 120 == 0) {
        std::printf("[wiiu] mrp_moby_gx2: display lists, last 120 recorded frames: %.1f draws, %.1f KB a frame (most %u KB, %.0f bytes a draw); %llu not recorded "
                    "(too large %llu, no frame %llu), %llu blocks refused at a wrap\n",
                    static_cast<double>(g_dl_draws) / 120.0, static_cast<double>(g_dl_bytes) / 120.0 / 1024.0, g_dl_max >> 10,
                    g_dl_draws > 0 ? static_cast<double>(g_dl_bytes) / static_cast<double>(g_dl_draws) : 0.0,
                    static_cast<unsigned long long>(g_dl_not + g_dl_big), static_cast<unsigned long long>(g_dl_big), static_cast<unsigned long long>(g_dl_empty), static_cast<unsigned long long>(g_rec_nowrap));
        std::fflush(stdout);
        g_dl_draws = g_dl_bytes = 0;
        g_dl_max = 0;
    }
    return true;
}

// (testing, RAC1_WIIU_DL_PROBE=1: the words GX2 writes for a uniform block and an indexed draw, recorded into a display list - never run
// - and printed once: what a hand-written command stream would have to match)
void mrp_moby_gx2_dl_probe() {
    static bool done = false;
    if (done || std::getenv("RAC1_WIIU_DL_PROBE") == nullptr) return;
    done = true;
    auto* buf = static_cast<uint32_t*>(MEMAllocFromDefaultHeapEx(4096, 0x100));
    if (buf == nullptr) return;
    DCFlushRange(buf, 4096);  // (no dirty line of the heap's left to be written over the lists: see mrp_moby_gx2_record)
    auto dump = [&](const char* what, uint32_t n) {
        DCInvalidateRange(buf, 4096);  // (GX2 writes the list through the write-gather pipe: the CPU's cache does not see it)
        std::printf("[wiiu] dl probe: %s, %u bytes:", what, n);
        for (uint32_t i = 0; i < n / 4; ++i) std::printf(" %08x", buf[i]);
        std::printf("\n");
    };
    void* blk = g_ring;
    GX2BeginDisplayListEx(buf, 4096, FALSE);
    dump("an empty list", GX2EndDisplayList(buf));
    GX2BeginDisplayListEx(buf, 4096, FALSE);
    GX2SetVertexUniformBlock(1, 256, blk);
    dump("GX2SetVertexUniformBlock(1, 256, ring)", GX2EndDisplayList(buf));
    GX2BeginDisplayListEx(buf, 4096, FALSE);
    GX2SetVertexUniformBlock(2, 304, static_cast<uint8_t*>(blk) + 0x100);
    GX2SetPixelUniformBlock(3, 64, static_cast<uint8_t*>(blk) + 0x200);
    dump("vertex block 2 (304, ring+0x100), pixel block 3 (64, ring+0x200)", GX2EndDisplayList(buf));
    GX2BeginDisplayListEx(buf, 4096, FALSE);
    GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, 36, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_geo.ib) + 12, 0, 1);
    dump("GX2DrawIndexedEx(triangles, 36, u32, ib + 12, 0, 1)", GX2EndDisplayList(buf));
    GX2BeginDisplayListEx(buf, 4096, FALSE);
    GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, 36, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_geo.ib) + 12, 0, 1);
    GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, 99, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_geo.ib) + 40, 7, 5);
    dump("two draws (36 at 12, base 0, 1 instance; 99 at 40, base 7, 5 instances)", GX2EndDisplayList(buf));
    std::printf("[wiiu] dl probe: ring %p, ib %p\n", blk, g_geo.ib);
    std::fflush(stdout);
    MEMFreeToDefaultHeap(buf);
}

bool mrp_moby_gx2_call(int part) {
    const int k = part == 2 ? 1 : 0;
    if (g_dl_size[k] == 0) return false;
    GX2CallDisplayList(g_dl_at[k], g_dl_size[k]);
    g_dl_size[k] = 0;
    return true;
}

}  // namespace rac1
