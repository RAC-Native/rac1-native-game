// wiiu: release previous level GX2 buffers before alloc
// The MRP world's ties and shrubs drawn with GX2 on the Wii U (MRP_LITE.md phase 3; how a caller uses it: mrp_world_gx2.h). A port
// of mrp_world_renderer.cpp's GL draw (draw_frame, its GPU path batches) over the same CPU preparation, read through
// mrp_world_backend.inc:
//
// - the level: its packet templates (TVert, 28 bytes, built by the PPC: big-endian; each with its template run, mrpwm::VertR) and
//   their u32 indices (relative to the template's first vertex, and absolute; big-endian: GX2_INDEX_TYPE_U32) copied once into MEM2
//   buffers; its texture buckets as GX2 2D-array textures with
//   their mips (as mrp_moby_gx2.cpp's: each layer's level written into a linear surface and copied into the tiled array by
//   GX2CopySurface; RGBA bytes in memory order);
// - the resident lit colours (one u32 per colour, R in the low byte): an R32UI 2D texture, 1024 texels a row, linear, the vertex
//   shader's texelFetch; the whole table written when the level's is new, then the ranges that changed (none while the relighting is
//   off: RAC1_WORLD_PASS_SKIP=6). Its words are written byte-swapped: GX2 reads the R32UI texels as little-endian words, as the
//   uniform blocks (seen on the console: the PPC's order gave the colours' bytes reversed); RAC1_WIIU_WORLD_RCSWAP=0 writes them as
//   the PPC holds them, and the debug bit 1024 flips the order the run has;
// - per draw command (no storage buffers, no indirect draws, no gl_BaseInstance): a uniform block with the draw's instance (InstGpu,
//   10 vec4) and its record (8 words), one GX2DrawIndexedEx with the template's first vertex as the draw's offset (base vertex); the
//   draw's texture (its unit in the frame's epoch: one bucket and sampler) bound before it when it changes; per call the frame's plain
//   uniforms; per batch and pass the pixel shader's block (the alpha test's pass, FGE, FOGCOL, the shade debug). All written into a
//   MEM2 ring with each 32-bit word byte-swapped (GX2 reads the uniform blocks as little-endian words: mrp_moby_gx2.cpp's block_of).
//   That is the per-draw path (RAC1_WIIU_WORLD_MERGE=0); by default the draw commands are merged (mrp_world_merge.inc: an instance's
//   consecutive commands one draw, consecutive instances drawing the same ones one instanced draw, in the same order): one block slot
//   per instance per frame, the records in a run table (R32UI, the vertex's run), the batch's texture units bound at once (uT1..uT15);
// - the GPU state per batch as the GL backend sets it: the GS's blending (gs::set_blend_gx2), the depth test (GEQUAL / GREATER as
//   LEQUAL / LESS on the host's depth, written when ZBUF's ZMSK is off and the test on), the alpha test's two passes (pass 1 the passing
//   pixels of the draws whose test is on, every pixel of the others; pass 2, RKey::pass2, the failing ones as AFAIL says: FB_ONLY the
//   colour, ZB_ONLY the depth alone, RGB_ONLY the colour without alpha);
// - the world's projection (g_mrp_world_projection 0, the PC's default: the instances' clip matrices), as the mobys' (mrp_moby_gx2_init),
//   whose depth the world shares. The game's own VU1 projection (mode 1, RAC1_WIIU_WORLD_PROJ=vu) repeats the GS's 16-bit screen
//   coordinates: an instance crossing the camera's plane wraps into planes over the screen (the VU's clipping programs keep those
//   from the PS2's GS; the static path draws its instances whole) - seen on the console.
//
// - the tfrags (MRP_LITE.md phase 4): the GPU path's tfrag batches over the compute program's vertices / triangles, made by the CPU
//   (mrp_world_renderer.cpp tfrag_frame_cpu: GpuV, 72 bytes, big-endian; u32 indices, absolute) and copied per frame into a MEM2 ring
//   of their own (GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER), drawn with shaders/mrp_tfrag.gsh (mrp_tfrag.vert: the PC's kVs in the
//   world's projection, the frame's view-projection a uniform block; mrp_world.frag) before the ties / shrubs, in the frame's batch
//   order (the tfrag pass's range comes first in the chain); a batch's triangles sample by texture unit (each vertex's draw_flags) and
//   GX2 binds one texture: one GX2DrawIndexedEx per run of one unit (mrpwb::TfragRange), its texture bound before it. The 32-bit
//   attributes swapped by the fetch shader (GX2_ENDIAN_SWAP_8_IN_32; tfrag debug bit 1024 not), the RGBA bytes as they are.
//
// Not drawn: the CPU path's batches (the static path makes none; the tie A state packet has no triangles), the sky, the shrub far
// variants, the casters, the modern lighting. Host code.
#include <ports/wiiu/game/wiiu_pack.h>
#include "mrp_world_gx2.h"

#include "gs_draw_gx2.h"
#include "mrp_world_merge.inc"
#include "wiiu_fx_direct.h"

#include <game/ovl/ovl_common.h>
#include <game/render/mrp_fx.h>
#include <game/render/mrp_moby_renderer.h>
#include <game/render/mrp_shadows.h>
#include <game/render/mrp_shadows_gpu.inc>
#include <game/render/mrp_world_backend.inc>
#include <game/render/mrp_world_renderer.h>
#include <game/render/mrp_world_sky.inc>
#include <game/render/render_toggles.h>
#include <game/render/render_view.h>
#include <runtime/gs/gs_emu.h>

#include <coreinit/cache.h>
#include <coreinit/memdefaultheap.h>
#include <gx2/draw.h>
#include <gx2/enum.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/state.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/context.h>
#include <gx2/surface.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <whb/gfx.h>

#include <algorithm>
#include <bit>
#include <cmath>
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

constexpr uint32_t kColsLog2 = 10;  // (the colours' texture: 1 << kColsLog2 texels a row)

// The vertex shader's blocks (mrp_world.vert, std140)
struct alignas(16) FrameBlock {
    float frame[4];  // fb width, fb height, x scale, 0
    float xyoff[4];  // XYOFFSET x, y (1/16 px), depth a, depth b
    int32_t mode[4];  // the projection, the position's debug, the colours' row's log2, 0
    int32_t mode2[4];  // 1 the instance's slot by gl_InstanceID (the instanced draws), the run table's row's log2, 0, 0
};
static_assert(sizeof(FrameBlock) == 64);
// a slot of the vertex shader's WorldDraw block (256 bytes: a block may start at any slot, GX2_UNIFORM_BLOCK_ALIGNMENT): the instance
// and a record (cmd[5] 0: the record is this one, the per-draw path's; 1: the vertex's run's in the run table, the merged draws')
struct alignas(16) DrawBlock {
    mrpwb::InstGpu inst;
    uint32_t cmd[8];
};
static_assert(sizeof(DrawBlock) == 192);
constexpr uint32_t kSlot = 256;
// The pixel shader's (mrp_world.frag's WorldPixel)
struct alignas(16) PixelBlock {
    float fog_col[4];
    int32_t a[4];  // the alpha test's pass, the shade debug, FGE, 1 the alpha test off (testing)
    int32_t b[4];  // 1 the texture by the triangle's unit (the merged draws: the batch's units bound), 0, 0, 0
    bool operator==(const PixelBlock& o) const { return std::memcmp(this, &o, sizeof *this) == 0; }
};
static_assert(sizeof(PixelBlock) == 48);
// The tfrag vertex shader's (mrp_tfrag.vert's TfragFrame)
struct alignas(16) TfragFrameBlock {
    float vp[16];  // the world renderers' view-projection, column-major
};
static_assert(sizeof(TfragFrameBlock) == 64);

uint32_t fld(uint64_t v, int lo, int n) { return static_cast<uint32_t>((v >> lo) & ((1ull << n) - 1)); }

bool g_ready = false;
WHBGfxShaderGroup g_sh{};
struct BlockLoc {
    uint32_t loc = 0, size = 0;
    bool found = false;
};
BlockLoc g_frame_loc, g_draw_loc, g_pixel_loc;
uint32_t g_tex_loc = 0, g_cols_loc = 0, g_runs_loc = 0;
bool g_tex_ok = false, g_cols_ok = false, g_runs_ok = false;
uint32_t g_unit_loc[16] = {};  // (the merged draws' texture units: uTex, uT1..uT15)
bool g_units_ok = false;
// RAC1_WIIU_WORLD_MERGE (mrpwm::Mode): 0 one GX2 draw per draw command (as before), 1 (the default since 2026-11-03) an instance's
// consecutive commands of one texture unit one draw, 2 of any unit (the batch's units bound at once), 3 (the default before) and
// consecutive instances drawing the same commands one instanced draw, 4 (2026-10-28) as 3 split by texture unit (one sampler: the pixel
// shader's unit tree not run). (2026-11-03, Veldin on the console: the units' tree of modes 2 / 3 made the ties' pixels ~3x dearer - the
// ties' first pass 6.5 -> ~2.5 ms at 1080p in a normal view by mode 1; the frames 19-20 -> 16.7-17.8 ms, the wide view 39-41 -> 26-29.5.
// Mode 4 is as fast but its fast pixel shader samples a wrong texture on a few triangles - a bright spot on a tower's band, absent with
// RAC1_WIIU_FASTPS=0 and in modes 1 / 3: not the default until found). (2026-11-09) 3 the default again: Kerwan is bound by the main
// thread's draws, not the pixels - its ties' 6,567 GX2 draws a call 984 in mode 3, the call's CPU 12.4 -> 8.0 ms, the frame 45.0 -> 42.7;
// Veldin's deterministic run 27.2 -> 26.1 ms (its normal views within 0.5 ms, the wide view 41 -> 34.5)
int g_merge = mrpwm::kInstanced;
GX2Sampler g_samplers[16];  // [TEX1 / CLAMP bits: 0 MMAG linear, 1 MMIN linear, 2 wrap s, 3 wrap t] (mip mode 0: the GS's level, textureLod)
GX2Sampler g_cols_sampler;  // (the colours' texture: point, clamped)
// the tfrags' shaders (shaders/mrp_tfrag.gsh): their fetch shaders by the 32-bit attributes' byte order ([0] swapped, the default; [1] as
// they are: tfrag debug bit 1024), their blocks and sampler
bool g_tready = false;
WHBGfxShaderGroup g_tsh{};
GX2FetchShader g_tfetch[2]{};
void* g_tfetch_prog[2] = {};
BlockLoc g_tframe_loc, g_tpixel_loc;
uint32_t g_ttex_loc = 0;
bool g_ttex_ok = false;
// the sky's shaders (shaders/mrp_sky.gsh = mrp_sky.vert + mrp_world.frag: MRP_LITE.md phase 5), their fetch shaders ([0] swapped, [1] as
// they are: sky debug bit 1024), blocks and sampler
bool g_sready = false;
WHBGfxShaderGroup g_ssh{};
GX2FetchShader g_sfetch[2]{};
void* g_sfetch_prog[2] = {};
BlockLoc g_sframe_loc, g_spixel_loc;
uint32_t g_stex_loc = 0;
bool g_stex_ok = false;
// ((2026-10-28) Gx2Perf::nokill) its pixel shader's build without the alpha test (shaders/mrp_sky_noat.gsh: mrp_sky.vert + mrp_world.frag
// RAC1_NO_ALPHA_TEST), for the sky batches none of whose draws tests (Batch::ate): ~14 of the shader's ~66 ALU groups fewer a pixel
WHBGfxShaderGroup g_sshv_noat{};
const GX2PixelShader* g_sps_noat = nullptr;
// ((2026-10-28) the host sky, mrp_sky_host.inc: its shells drawn from static corners) the pairs whose vertex shader is mrp_sky.vert built
// RAC1_SKY_HOST (the corners' STQ multiplied by the clip w there, not on the CPU): [0] with mrp_world.frag, [1] without the alpha test
// (RAC1_NO_ALPHA_TEST), [2] / [3] the fast pixel shader's (RAC1_FAST) - each a pair compiled together, bound together (gx2_pair_variant);
// g_hok false: not there. Without [0] the host sky does not stand in for the pass (mrp_world_wiiu_sky_host_wanted)
WHBGfxShaderGroup g_hsh[8]{};  // ((2026-11-01) [4]: the fast pair without the alpha test nor the texture - RAC1_WIIU_SKY_NOTEX; [5] without
bool g_hok[8] = {};             // the alpha test, its pixels of alpha 0 discarded - RAC1_WIIU_SKY_KILL0; [6] / [7]: [3] / [4] with the
uint32_t g_hterms_loc[8] = {};  // draw's terms in a block, SkyTerms - RAC1_WIIU_SKY_UTERMS - its place in their pixel shader)
// (2026-10-28, the GPU's time) the pixel shaders' other builds (Gx2Perf: nokill, lean), [path: 0 the ties' / shrubs', 1 the tfrags'][bits: 1
// no alpha test (RAC1_NO_ALPHA_TEST), 2 lean (RAC1_LEAN)] - [k][0] the shaders' own; nullptr a build not there (or refused: gx2_ps_variant)
WHBGfxShaderGroup g_shv[2][4]{};
const GX2PixelShader* g_ps[2][4] = {};
void variants_load(int path, const WHBGfxShaderGroup& main) {
    static const char* const kFile[2][4] = {{nullptr, "shaders/mrp_world_noat.gsh", "shaders/mrp_world_lean.gsh", "shaders/mrp_world_lean_noat.gsh"},
                                            {nullptr, "shaders/mrp_tfrag_noat.gsh", "shaders/mrp_tfrag_lean.gsh", "shaders/mrp_tfrag_lean_noat.gsh"}};
    g_ps[path][0] = main.pixelShader;
    for (int k = 1; k < 4; ++k) g_ps[path][k] = gx2_ps_variant(kFile[path][k], main, g_shv[path][k]);
}
void variants_free(int path) {
    for (int k = 1; k < 4; ++k) {
        if (g_ps[path][k] != nullptr) WHBGfxFreeShaderGroup(&g_shv[path][k]);
        g_shv[path][k] = WHBGfxShaderGroup{};
    }
    for (int k = 0; k < 4; ++k) g_ps[path][k] = nullptr;
}
// the pixel shader for `path` with the alpha test (`at`) or not, as the switches say: the nearest build there (lean before no-kill)
const GX2PixelShader* variant_ps(int path, bool at) {
    const int k = (g_gx2_perf.lean ? 2 : 0) | (!at && g_gx2_perf.nokill ? 1 : 0);
    for (const int t : {k, k & 2, k & 1, 0})
        if (g_ps[path][t] != nullptr) return g_ps[path][t];
    return nullptr;
}
// ((2026-10-28, the world's pixels) Gx2Perf::fast) the fast pixel shader's pairs (mrp_world_fast.frag with the path's vertex shader built
// RAC1_FAST: ports/wiiu/game/CMakeLists.txt), [path: 0 the ties' / shrubs', 1 the tfrags', 2 the sky's][0 with the alpha test, 1 without
// (RAC1_NO_ALPHA_TEST)]; g_fok false: not there (or refused: gx2_pair_variant). Each pair's vertex shader is bound with its pixel shader
WHBGfxShaderGroup g_fsh[3][2]{};
bool g_fok[3][2] = {};
void gx2_fix_noat_pair(const WHBGfxShaderGroup& at_pair, WHBGfxShaderGroup& noat_pair, const char* who) {
    const GX2VertexShader *va = at_pair.vertexShader, *vb = noat_pair.vertexShader;
    const GX2PixelShader* pa = at_pair.pixelShader;
    GX2PixelShader* pb = noat_pair.pixelShader;
    if (va == nullptr || vb == nullptr || pa == nullptr || pb == nullptr) return;
    if (va->size == vb->size && std::memcmp(&va->regs, &vb->regs, sizeof va->regs) == 0 &&
        pb->regs.num_spi_ps_input_cntl + 1 == pa->regs.num_spi_ps_input_cntl &&
        pb->regs.num_spi_ps_input_cntl > 0 && pb->regs.num_spi_ps_input_cntl < 32 &&
        pb->regs.spi_ps_input_cntls[0] + 1 == pa->regs.spi_ps_input_cntls[1]) {
        for (uint32_t i = 0; i < pb->regs.num_spi_ps_input_cntl; ++i)
            pb->regs.spi_ps_input_cntls[i] = pa->regs.spi_ps_input_cntls[i + 1];
        std::printf("[wiiu] gx2 perf: %s: aligned %u SPI PS inputs to VS outputs (%08x..%08x)\n", who, pb->regs.num_spi_ps_input_cntl,
                    pb->regs.spi_ps_input_cntls[0], pb->regs.spi_ps_input_cntls[pb->regs.num_spi_ps_input_cntl - 1]);
    }
}
void fast_load(int path, const WHBGfxShaderGroup& main) {
    static const char* const kFile[3][2] = {{"shaders/mrp_world_fast.gsh", "shaders/mrp_world_fast_noat.gsh"},
                                            {"shaders/mrp_tfrag_fast.gsh", "shaders/mrp_tfrag_fast_noat.gsh"},
                                            {"shaders/mrp_sky_fast.gsh", "shaders/mrp_sky_fast_noat.gsh"}};
    for (int k = 0; k < 2; ++k) {
        g_fok[path][k] = gx2_pair_variant(kFile[path][k], main, g_fsh[path][k]);
        if (g_fok[path][k]) gx2_ps_early_z(g_fsh[path][k].pixelShader, kFile[path][k]);
    }
    if (g_fok[path][0] && g_fok[path][1]) gx2_fix_noat_pair(g_fsh[path][0], g_fsh[path][1], kFile[path][1]);
}
void fast_free(int path) {
    for (int k = 0; k < 2; ++k) {
        if (g_fok[path][k]) WHBGfxFreeShaderGroup(&g_fsh[path][k]);
        g_fsh[path][k] = WHBGfxShaderGroup{};
        g_fok[path][k] = false;
    }
}
// the fast pair for `path` with the alpha test (`at`) or not (Gx2Perf::nokill: the build without discard), when Gx2Perf::fast says so;
// nullptr: the path's own shaders (mrp_world.frag's builds, variant_ps)
const WHBGfxShaderGroup* fast_pair(int path, bool at) {
    if (!g_gx2_perf.fast) return nullptr;
    if (!at && g_gx2_perf.nokill && g_fok[path][1]) return &g_fsh[path][1];
    return g_fok[path][0] ? &g_fsh[path][0] : nullptr;
}
// ((2026-12-26, the GPU's pixels) RAC1_WIIU_PACKED bit 1) the ties' / shrubs' packed pairs (mrp_world.vert built RAC1_PACKED +
// mrp_world_s.frag): [0] with the alpha test, [1] without. For the merged draws with the batch's units bound, their batches
// Plan::batch_packed
WHBGfxShaderGroup g_psh[2]{};
bool g_pok[2] = {};
uint64_t g_pbatches = 0, g_pterrain = 0;  // (the log's: the batches drawn by them, the calls whose terrain is)
void packed_load(const WHBGfxShaderGroup& main) {
    if ((gx2_packed() & 1) == 0) return;
    static const char* const kFile[2] = {"shaders/mrp_world_s.gsh", "shaders/mrp_world_s_noat.gsh"};
    for (int k = 0; k < 2; ++k) {
        g_pok[k] = gx2_pair_variant(kFile[k], main, g_psh[k]);
        if (g_pok[k]) gx2_ps_early_z(g_psh[k].pixelShader, kFile[k]);
    }
}
void packed_free() {
    for (int k = 0; k < 2; ++k) {
        if (g_pok[k]) WHBGfxFreeShaderGroup(&g_psh[k]);
        g_psh[k] = WHBGfxShaderGroup{};
        g_pok[k] = false;
    }
}
const WHBGfxShaderGroup* packed_pair(bool at) {
    if (!g_gx2_perf.fast || !g_pok[0]) return nullptr;
    return !at && g_gx2_perf.nokill && g_pok[1] ? &g_psh[1] : &g_psh[0];
}

// The uniform blocks, appended to a ring in MEM2 (mrp_moby_gx2.cpp's): before the ring wraps over what the GPU may still read the
// CPU waits for it (GX2DrawDone) only if the current frame's allocations exceed half the ring (wiiu_gfx_frame waits for the previous
// frame's GPU timestamp before any draw call).
const bool g_ring_nowait = std::getenv("RAC1_WIIU_RING_NOWAIT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_RING_NOWAIT")) != 0;
constexpr uint32_t kRingBytes = 16u << 20;
uint8_t* g_ring = nullptr;
uint32_t g_ring_off = 0;
Gx2RingUse g_ring_use;  // (Gx2RingUse: this host frame's bytes and the frame before's)
uint64_t g_ring_wraps = 0;
bool g_ring_stale = false;  // (Gx2Perf::ub_bulk: the ring wrapped since its GPU caches were last invalidated)
void* ring_alloc(uint32_t bytes) {
    uint32_t off = (g_ring_off + GX2_UNIFORM_BLOCK_ALIGNMENT - 1) & ~(GX2_UNIFORM_BLOCK_ALIGNMENT - 1);
    if (bytes > kRingBytes) return nullptr;
    if (off + bytes > kRingBytes) {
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
// ((2026-10-28) Gx2Perf::ub_bulk) the whole ring's GPU caches invalidated: at a call's start (before its first draw) and after a wrap. A
// block is read by the draws after its writing only, at an address no draw read since the ring last came round: the caches emptied once
// a call hold no stale line of it (the blocks start 256 bytes apart: no line shared)
void ring_gpu_invalidate() {
    if (!g_gx2_perf.ub_bulk || g_ring == nullptr) return;
    GX2Invalidate(GX2_INVALIDATE_MODE_UNIFORM_BLOCK, g_ring, kRingBytes);
    g_ring_stale = false;
}
// `bytes` of `data` written at `p`, each 32-bit word swapped (GX2 reads the shaders' blocks as little-endian words)
void words_swapped(void* p, const void* data, uint32_t bytes) {
    const auto* src = static_cast<const uint8_t*>(data);
    auto* dst = static_cast<uint32_t*>(p);
    for (uint32_t i = 0; i + 4 <= bytes; i += 4) {
        uint32_t w;
        std::memcpy(&w, src + i, 4);
        dst[i / 4] = __builtin_bswap32(w);
    }
}
// a block of `size` bytes holding `data` (`bytes` of it; the rest left as it is: never read), each 32-bit word swapped (GX2 reads the
// shaders' blocks as little-endian words), written out of the CPU's cache
void* block_of(const void* data, uint32_t bytes, uint32_t size) {
    void* p = ring_alloc(size);
    if (p == nullptr) return nullptr;
    // ((2026-11-09) the lines written zeroed in the cache first, dcbz - not read from memory to be overwritten: mrp_moby_gx2.cpp's)
    for (uint32_t o = 0, n = std::min(bytes, size); o + 32 <= n; o += 32) __asm__ volatile("dcbz 0,%0" : : "r"(static_cast<uint8_t*>(p) + o) : "memory");
    words_swapped(p, data, std::min(bytes, size));
    if (g_gx2_perf.ub_bulk) {  // (out of the CPU's cache alone; the GPU's emptied by the call: ring_gpu_invalidate)
        DCFlushRange(p, size);
        if (g_ring_stale) ring_gpu_invalidate();
    } else {
        GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_UNIFORM_BLOCK), p, size);
    }
    return p;
}

// The merged draws' frame data (mrpwm::Plan: the instances' slots, the run table, the frame's own indices), written once per frame
// (the TV's call; the GamePad's reuses it) into a MEM2 ring of their own: nothing else allocates there between a frame's calls, so a
// wrap - the GPU waited for first - happens only while a frame's data is written
constexpr uint32_t kPlanRingBytes = 8u << 20;
uint8_t* g_pring = nullptr;
uint32_t g_pring_off = 0;
Gx2RingUse g_pring_use;  // (Gx2RingUse: this host frame's bytes and the frame before's)
uint64_t g_pring_wraps = 0;
void* plan_alloc(uint32_t bytes, uint32_t align) {
    uint32_t off = (g_pring_off + align - 1) & ~(align - 1);
    if (bytes > kPlanRingBytes) return nullptr;
    if (off + bytes > kPlanRingBytes) {
        g_pring_use.cur += (kPlanRingBytes - g_pring_off) + bytes;
        if (!g_ring_nowait || g_pring_use.must_wait(kPlanRingBytes)) {
            GX2DrawDone();
            g_pring_use.waited(bytes);
        }
        off = 0;
        ++g_pring_wraps;
    } else {
        g_pring_use.cur += (off - g_pring_off) + bytes;
    }
    g_pring_off = off + bytes;
    return g_pring + off;
}

// The tfrags' vertices / indices, a frame's appended to a ring in MEM2 of their own (as the blocks' ring: before it wraps over what the
// GPU may still read the CPU waits for it); a frame's twice the size of Veldin's busiest (~2200 vertices: 160 KB) many times over
constexpr uint32_t kGeoRingBytes = 16u << 20;
uint8_t* g_gring = nullptr;
uint32_t g_gring_off = 0;
Gx2RingUse g_gring_use;  // (Gx2RingUse: this host frame's bytes and the frame before's)
uint64_t g_gring_wraps = 0;
void* geo_alloc(uint32_t bytes) {
    uint32_t off = (g_gring_off + GX2_VERTEX_BUFFER_ALIGNMENT - 1) & ~(GX2_VERTEX_BUFFER_ALIGNMENT - 1);
    if (bytes > kGeoRingBytes) return nullptr;
    if (off + bytes > kGeoRingBytes) {
        g_gring_use.cur += (kGeoRingBytes - g_gring_off) + bytes;
        if (!g_ring_nowait || g_gring_use.must_wait(kGeoRingBytes)) {
            GX2DrawDone();
            g_gring_use.waited(bytes);
        }
        off = 0;
        ++g_gring_wraps;
    } else {
        g_gring_use.cur += (off - g_gring_off) + bytes;
    }
    g_gring_off = off + bytes;
    return g_gring + off;
}

// The sky's vertices / indices (the CPU path's: mrpwb::FrameView::cpu_verts / cpu_idx), a frame's appended to a ring in MEM2 of its own, as
// the tfrags'; a frame's on Veldin ~900 vertices (64 KB)
constexpr uint32_t kSkyRingBytes = 2u << 20;
uint8_t* g_sring = nullptr;
uint32_t g_sring_off = 0;
Gx2RingUse g_sring_use;  // (Gx2RingUse: this host frame's bytes and the frame before's)
uint64_t g_sring_wraps = 0;
void* sky_alloc(uint32_t bytes) {
    uint32_t off = (g_sring_off + GX2_VERTEX_BUFFER_ALIGNMENT - 1) & ~(GX2_VERTEX_BUFFER_ALIGNMENT - 1);
    if (bytes > kSkyRingBytes) return nullptr;
    if (off + bytes > kSkyRingBytes) {
        g_sring_use.cur += (kSkyRingBytes - g_sring_off) + bytes;
        if (!g_ring_nowait || g_sring_use.must_wait(kSkyRingBytes)) {
            GX2DrawDone();
            g_sring_use.waited(bytes);
        }
        off = 0;
        ++g_sring_wraps;
    } else {
        g_sring_use.cur += (off - g_sring_off) + bytes;
    }
    g_sring_off = off + bytes;
    return g_sring + off;
}

double now_ms_gx2() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
void* mem_alloc(uint32_t bytes, uint32_t align) { return MEMAllocFromDefaultHeapEx(std::max<uint32_t>(bytes, 4), static_cast<int32_t>(align)); }
void mem_free(void*& p) {
    if (p != nullptr) MEMFreeToDefaultHeap(p);
    p = nullptr;
}

// ---- the level's data on the GPU ----------------------------------------------------------------------------------------

// its templates' vertices and indices (static for the level: copied once per level loaded). The vertices with their template run
// (mrpwm::VertR, 32 bytes: mrpwm::level_build - the vertices two runs share copied after the level's), the indices twice: relative to
// their template's first vertex (tidx: the per-draw path, a draw's offset its base vertex) and absolute (the merged draws')
mrpwm::Level g_mlevel;  // (the CPU's copy: the frame's own indices are copied from it)
struct Geometry {
    uint64_t loads = ~0ull;
    void* vb = nullptr;
    void* ib = nullptr;
    void* ib_abs = nullptr;
    size_t v_count = 0, i_count = 0;
} g_geo;
void geo_free() {
    mem_free(g_geo.vb);
    mem_free(g_geo.ib);
    mem_free(g_geo.ib_abs);
    g_geo = Geometry{};
}
void geo_sync(const mrpwb::LevelView& L) {
    if (L.loads == g_geo.loads) return;
    GX2DrawDone();  // (the old buffers may still be read)
    geo_free();
    g_geo.loads = L.loads;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<mrpwb::TplRunInfo> runs;
    mrpwb::level_runs(runs);
    mrpwm::level_build(L, std::move(runs), g_mlevel);
    const std::vector<mrpwm::VertR>& v = g_mlevel.verts;
    const std::vector<uint32_t>& ix = *L.tidx;
    const uint32_t vbytes = static_cast<uint32_t>(v.size() * sizeof(mrpwm::VertR)), ibytes = static_cast<uint32_t>(ix.size() * sizeof(uint32_t));
    g_geo.vb = mem_alloc(vbytes, GX2_VERTEX_BUFFER_ALIGNMENT);
    g_geo.ib = mem_alloc(ibytes, GX2_INDEX_BUFFER_ALIGNMENT);
    g_geo.ib_abs = mem_alloc(ibytes, GX2_INDEX_BUFFER_ALIGNMENT);
    if (g_geo.vb == nullptr || g_geo.ib == nullptr || g_geo.ib_abs == nullptr) {
        std::printf("[wiiu] mrp_world_gx2: no memory for the level's %zu template vertices / %zu indices\n", v.size(), ix.size());
        geo_free();
        g_geo.loads = L.loads;  // (not tried again every frame)
        return;
    }
    if (vbytes > 0) std::memcpy(g_geo.vb, v.data(), vbytes);
    if (ibytes > 0) std::memcpy(g_geo.ib, ix.data(), ibytes);
    if (ibytes > 0) std::memcpy(g_geo.ib_abs, g_mlevel.idx.data(), ibytes);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, g_geo.vb, std::max<uint32_t>(vbytes, 4));
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, g_geo.ib, std::max<uint32_t>(ibytes, 4));
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, g_geo.ib_abs, std::max<uint32_t>(ibytes, 4));
    g_geo.v_count = v.size();
    g_geo.i_count = ix.size();
    std::printf("[wiiu] mrp_world_gx2: level %d: %zu template vertices (%zu copied for their runs; %u KB), %zu indices (%u KB, twice), %zu runs (%zu left out) "
                "in %.1f ms\n",
                L.id, v.size(), g_mlevel.copies, vbytes / 1024, ix.size(), ibytes / 1024, g_mlevel.first.size(), g_mlevel.bad,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    std::fflush(stdout);
}

// its texture arrays (one per bucket), made at the level's first draw
struct Textures {
    uint64_t loads = ~0ull;
    std::vector<GX2Texture> arrays;
} g_tex;
GX2Texture g_white{};  // a 1 x 1 array of one white layer (a draw without a texture: the shader's white texture or none)

void tex_free_one(GX2Texture& t) {
    mem_free(t.surface.image);
    mem_free(t.surface.mipmaps);
    t = GX2Texture{};
}
void tex_free() {
    for (GX2Texture& t : g_tex.arrays) tex_free_one(t);
    g_tex.arrays.clear();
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
    t.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);  // (the texels' bytes R, G, B, A in memory: the mobys')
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
    std::memset(s.image, 0, s.imageSize);
    DCFlushRange(s.image, s.imageSize);
    if (s.mipmapSize > 0) {
        std::memset(s.mipmaps, 0, s.mipmapSize);
        DCFlushRange(s.mipmaps, s.mipmapSize);
    }
    return true;
}
// the level's buckets made (mrp_moby_gx2.cpp's tex_sync: each layer's level decoded by mrpwb::bucket_texels into a linear surface,
// copied by the GPU into the array's level and slice, the GPU waited for after each array). Changes the GPU's state (the caller sets
// its context again).
void tex_sync(const mrpwb::LevelView& L) {
    if (L.loads == g_tex.loads) return;
    GX2DrawDone();  // (the old arrays may still be sampled)
    tex_free();
    g_tex.loads = L.loads;
    const auto t0 = std::chrono::steady_clock::now();
    size_t bytes = 0, failed = 0, empty = 0;
    std::vector<uint32_t> px;
    std::vector<void*> temps;
    g_tex.arrays.resize(L.buckets);
    for (size_t bi = 0; bi < L.buckets; ++bi) {
        const mrpwb::BucketInfo bk = mrpwb::bucket_info(bi);
        GX2Texture& t = g_tex.arrays[bi];
        if (bk.layers == 0 || bk.levels == 0) {  // (none of the level's tables: a frame's bucket - the sky's -, not drawn here)
            ++empty;
            continue;
        }
        if (!tex_make(t, bk.w, bk.h, bk.layers, bk.levels, GX2_TILE_MODE_DEFAULT)) {
            tex_free_one(t);
            ++failed;
            continue;
        }
        bytes += t.surface.imageSize + t.surface.mipmapSize;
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
                mrpwb::bucket_texels(bi, layer, l, px);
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
    std::printf("[wiiu] mrp_world_gx2: level %d: %zu texture arrays, %zu KB (%zu not made, %zu without layers) in %.0f ms\n", L.id, g_tex.arrays.size(), bytes / 1024,
                failed, empty, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    std::fflush(stdout);
}

int g_debug = 0;   // (RAC1_WIIU_WORLD_DEBUG's mode for this frame: mrp_world_gx2.h)
int g_tdebug = 0;  // (RAC1_WIIU_TFRAG_DEBUG's)
int g_sdebug = 0;  // (RAC1_WIIU_SKY_DEBUG's)

// the resident colours' texture: R32UI, (1 << kColsLog2) x rows, linear (the CPU writes its texels in place)
struct Colours {
    GX2Texture tex{};
    size_t words = 0;
    bool swapped = false;
} g_cols;
void cols_free() {
    mem_free(g_cols.tex.surface.image);
    g_cols = Colours{};
}
bool cols_make(uint32_t rows) {
    GX2Texture& t = g_cols.tex;
    t = GX2Texture{};
    GX2Surface& s = t.surface;
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    s.width = 1u << kColsLog2;
    s.height = rows;
    s.depth = 1;
    s.mipLevels = 1;
    s.format = GX2_SURFACE_FORMAT_UINT_R32;
    s.aa = GX2_AA_MODE1X;
    s.use = GX2_SURFACE_USE_TEXTURE;
    s.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    t.viewNumMips = 1;
    t.viewNumSlices = 1;
    t.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
    GX2CalcSurfaceSizeAndAlignment(&s);
    GX2InitTextureRegs(&t);
    s.image = mem_alloc(s.imageSize, s.alignment);
    if (s.image == nullptr) return false;
    std::memset(s.image, 0, s.imageSize);
    return true;
}
// the R32UI texels' words byte-swapped (the resident colours', the run table's): RAC1_WIIU_WORLD_RCSWAP, debug bit 1024 the other order
bool cols_swap() {
    static const bool rcswap = std::getenv("RAC1_WIIU_WORLD_RCSWAP") == nullptr || std::atoi(std::getenv("RAC1_WIIU_WORLD_RCSWAP")) != 0;
    return rcswap != ((g_debug & 1024) != 0);
}
// the colours' changes since the last call written (the whole table: a new level, its size changed, the byte order changed)
void cols_sync() {
    mrpwb::ColoursView cv;
    mrpwb::colours_view(cv);
    const std::vector<uint32_t>& m = *cv.words;
    const bool swap = cols_swap();
    const uint32_t rows = std::max<uint32_t>(1, static_cast<uint32_t>((m.size() + (1u << kColsLog2) - 1) >> kColsLog2));
    const bool all = cv.all || m.size() != g_cols.words || swap != g_cols.swapped || g_cols.tex.surface.image == nullptr;
    if (!all && cv.dirty->empty()) return;
    GX2DrawDone();  // (the frames drawn before may still read it)
    if (g_cols.tex.surface.image == nullptr || g_cols.tex.surface.height != rows) {
        cols_free();
        if (!cols_make(rows)) {
            std::printf("[wiiu] mrp_world_gx2: no memory for the resident colours' texture (%u rows)\n", rows);
            cols_free();
            return;
        }
    }
    GX2Surface& s = g_cols.tex.surface;
    auto* dst = static_cast<uint32_t*>(s.image);
    auto put = [&](uint32_t first, uint32_t n) {
        for (uint32_t i = first; i < first + n && i < m.size(); ++i) dst[static_cast<size_t>(i >> kColsLog2) * s.pitch + (i & ((1u << kColsLog2) - 1))] = swap ? __builtin_bswap32(m[i]) : m[i];
    };
    if (all) {
        put(0, static_cast<uint32_t>(m.size()));
        std::printf("[wiiu] mrp_world_gx2: resident colours: %zu words sent (%u rows, pitch %u, %s)\n", m.size(), rows, s.pitch, swap ? "byte-swapped" : "as the PPC holds them");
        std::fflush(stdout);
    } else {
        for (const auto& [first, n] : *cv.dirty) put(first, n);
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s.image, s.imageSize);
    g_cols.words = m.size();
    g_cols.swapped = swap;
    mrpwb::colours_taken();
}

// ---- the per-call caches ----------------------------------------------------------------------------------------------
// The blocks written for a frame (the TV's call) reused by its next call (the GamePad's): valid while the frame and the ring's
// wraps are the same
struct Cache {
    uint64_t serial = ~0ull, wraps = ~0ull;
    std::vector<void*> draws;  // per draw command: its DrawBlock
    void* frame = nullptr;
} g_cache;
void cache_reset(uint64_t serial, size_t draws) {
    g_cache.serial = serial;
    g_cache.wraps = g_ring_wraps;
    g_cache.draws.assign(draws, nullptr);
    g_cache.frame = nullptr;
}

// the tfrags' data a frame's first call wrote (its vertices / indices in the geometry ring, its frame block in the blocks' ring), reused
// by the frame's next call while the frame and both rings' wraps are the same
struct TfragCache {
    uint64_t serial = ~0ull, gwraps = ~0ull, wraps = ~0ull;
    void* vb = nullptr;
    void* ib = nullptr;
    uint32_t nverts = 0, nidx = 0;
    void* frame = nullptr;
    // ((2026-10-30) RAC1_WIIU_TFRAG_VS: `vb` the corners - nidx of them -, `ib` none; the vertex shader's block and its size)
    bool tvs = false;
    void* tvs_blk = nullptr;
    uint32_t tvs_bytes = 0;
} g_tcache;

uint64_t g_tris = 0;
// ((2026-11-02) the world call's CPU by section, the log's "sections" line: the merged plan's sync - its blocks written -, the tfrags'
// draws, the late sky, the merged items' draws, the shaders' changes; the rest: the frame's tfrag data and blocks, the state)
double g_sec[5] = {};
struct SecTimer {
    int s;
    std::chrono::steady_clock::time_point t = std::chrono::steady_clock::now();
    explicit SecTimer(int k) : s(k) {}
    ~SecTimer() { g_sec[s] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }
};
uint32_t g_draws_this_call = 0;
uint64_t g_calls = 0, g_draws = 0, g_batches = 0, g_refused = 0, g_skipped = 0;
uint64_t g_cmds = 0, g_blocks = 0, g_merged_calls = 0;  // (the log's: the draw commands drawn, the uniform blocks written, the merged calls)
double g_cpu_ms = 0.0, g_plan_ms = 0.0;
// the tfrags' (the log per 120 calls): GX2 draws, triangles, batches, frames, the CPU route's time (ms: sum, most), vertices
uint64_t g_tdraws = 0, g_ttris = 0, g_tbatches = 0, g_tframes = 0, g_tverts = 0, g_trefused = 0;
double g_troute_ms = 0.0, g_troute_max = 0.0;
uint64_t g_tlast_serial = ~0ull;

// ---- the merged draws' frame (mrpwm::Plan) ------------------------------------------------------------------------------
constexpr uint32_t kRunsLog2 = 10;  // (the run table: 1 << kRunsLog2 texels a row, 4 a run)
struct Merged {
    uint64_t serial = ~0ull, pwraps = ~0ull, loads = ~0ull;
    int mode = -1, kinds = -1;
    bool swap = false, ok = false;
    mrpwm::Plan plan;
    GX2Texture runs{};          // the run table (R32UI, linear): its image in the plan ring, a frame's
    uint32_t runs_rows = 0;
    std::vector<void*> blk;     // per item: its block (its first instance's slot)
    std::vector<uint32_t> item_slot;
    std::vector<int32_t> inst_slot;
    std::vector<uint8_t> written;
    void* own = nullptr;        // the frame's own indices
} g_mg;

// ((2026-11-02) RAC1_WIIU_PLAN_AHEAD, default 1) the frame's plan (mrpwm::plan_build) made at the end of the world's second half, on its
// core (mrpw's g_wiiu_tail_hook): the frame's draw commands, records and instances were just written there and are still in its cache -
// the main thread read them cold (~5 ms of a wide view's frame). The draws' first call takes it when it was made for the same frame,
// mode, kinds and level; else plans as before. (g_mg.plan is the main thread's only between the join and the frame's last call: the
// next prepare's second half starts after them)
struct Ahead {
    uint64_t serial = ~0ull, loads = ~0ull;
    int mode = -1, kinds = -1;
    bool ok = false;
    double ms = 0.0, main_ms = 0.0;  // (the log's: the plans made ahead, those made by the main thread)
    uint64_t made = 0, used = 0, main = 0;
} g_ahead;
bool plan_ahead_on() {
    static const bool on = std::getenv("RAC1_WIIU_PLAN_AHEAD") == nullptr || std::atoi(std::getenv("RAC1_WIIU_PLAN_AHEAD")) != 0;
    return on;
}
void plan_ahead() {
    g_ahead.ok = false;
    if (!g_ready || g_merge <= 0 || (g_debug & (256 | 32)) != 0 || g_mlevel.loads == ~0ull || g_mlevel.loads != g_geo.loads) return;
    mrpwb::FrameView F;
    if (!mrpwb::frame_view(F)) return;
    int kinds = 3;
    if ((g_debug & 64) != 0) kinds &= 1;
    if ((g_debug & 8) != 0) kinds &= 2;
    const auto t0 = std::chrono::steady_clock::now();
    mrpwm::plan_build(F, g_mlevel, kinds, g_merge, g_mg.plan);
    g_ahead.serial = F.serial;
    g_ahead.loads = g_mlevel.loads;
    g_ahead.mode = g_merge;
    g_ahead.kinds = kinds;
    g_ahead.ok = true;
    ++g_ahead.made;
    g_ahead.ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// orig: (host) the frame's merged draws made and written (once per frame: false, none - the per-draw path draws this call): the plan
// (mrpwm::plan_build), the run table (the runs drawn: their 4 words, swapped as the resident colours' - the same R32UI reads -), the
// frame's own indices, the uniform blocks in one allocation: a slot per instance drawn alone (its InstGpu, the record's flag 1: the run
// table's), per lone draw command (its record, flag 0: as the per-draw path), per instanced item its instances' slots in a row (the
// previous item's reused when its instances are the same)
bool merged_sync(const mrpwb::FrameView& F, int kinds, bool swap) {
    SecTimer sec_(0);
    Merged& G = g_mg;
    if (G.ok && G.serial == F.serial && G.pwraps == g_pring_wraps && G.mode == g_merge && G.kinds == kinds && G.loads == g_geo.loads && G.swap == swap) return true;
    const auto t0 = std::chrono::steady_clock::now();
    G.ok = false;
    G.serial = F.serial;
    G.mode = g_merge;
    G.kinds = kinds;
    G.loads = g_geo.loads;
    G.swap = swap;
    const uint64_t wraps0 = g_pring_wraps;
    mrpwm::Plan& P = G.plan;
    if (g_ahead.ok && g_ahead.serial == F.serial && g_ahead.mode == g_merge && g_ahead.kinds == kinds && g_ahead.loads == g_geo.loads && P.serial == F.serial) {
        ++g_ahead.used;
    } else {
        const auto tp = std::chrono::steady_clock::now();
        mrpwm::plan_build(F, g_mlevel, kinds, g_merge, P);
        g_ahead.main_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tp).count();
        ++g_ahead.main;
    }
    g_ahead.ok = false;
    const std::vector<mrpwb::InstGpu>& insts = *F.insts;
    const std::vector<uint32_t>& cmds = *F.cmds;
    const std::vector<mrpwb::DrawCmd>& draws = *F.draws;
    // the run table
    const uint32_t rows = std::max<uint32_t>(1, static_cast<uint32_t>((g_mlevel.first.size() * 4 + (1u << kRunsLog2) - 1) >> kRunsLog2));
    GX2Texture& t = G.runs;
    if (G.runs_rows != rows) {
        t = GX2Texture{};
        GX2Surface& rs = t.surface;
        rs.dim = GX2_SURFACE_DIM_TEXTURE_2D;
        rs.width = 1u << kRunsLog2;
        rs.height = rows;
        rs.depth = 1;
        rs.mipLevels = 1;
        rs.format = GX2_SURFACE_FORMAT_UINT_R32;
        rs.aa = GX2_AA_MODE1X;
        rs.use = GX2_SURFACE_USE_TEXTURE;
        rs.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
        t.viewNumMips = 1;
        t.viewNumSlices = 1;
        t.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
        GX2CalcSurfaceSizeAndAlignment(&rs);
        GX2InitTextureRegs(&t);
        G.runs_rows = rows;
    }
    GX2Surface& rs = t.surface;
    auto* img = static_cast<uint32_t*>(plan_alloc(rs.imageSize, std::max<uint32_t>(rs.alignment, GX2_UNIFORM_BLOCK_ALIGNMENT)));
    if (img == nullptr) return false;
    for (const uint32_t g : P.runs_used)
        for (uint32_t k = 0; k < 4; ++k) {
            const uint32_t i = 4 * g + k, w = P.table[i];
            img[static_cast<size_t>(i >> kRunsLog2) * rs.pitch + (i & ((1u << kRunsLog2) - 1))] = swap ? __builtin_bswap32(w) : w;
        }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, img, rs.imageSize);
    rs.image = img;
    GX2InitTextureRegs(&t);
    // the frame's own indices (big-endian u32, as the level's)
    G.own = nullptr;
    if (!P.idx.empty()) {
        const uint32_t bytes = static_cast<uint32_t>(P.idx.size() * sizeof(uint32_t));
        G.own = plan_alloc(bytes, GX2_INDEX_BUFFER_ALIGNMENT);
        if (G.own == nullptr) return false;
        std::memcpy(G.own, P.idx.data(), bytes);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, G.own, bytes);
    }
    // the blocks: the slots laid out, then written in one allocation
    const size_t n = P.items.size();
    G.item_slot.assign(n, 0);
    G.inst_slot.assign(insts.size(), -1);
    uint32_t nslots = 0;
    size_t prev = ~size_t{0};  // (the previous instance item)
    for (size_t k = 0; k < n; ++k) {
        const mrpwm::Item& it = P.items[k];
        if (it.lone) {
            G.item_slot[k] = nslots++;
            continue;
        }
        if (it.ninst == 1) {
            int32_t& is = G.inst_slot[P.ilist[it.inst]];
            if (is < 0) is = static_cast<int32_t>(nslots++);
            G.item_slot[k] = static_cast<uint32_t>(is);
        } else if (prev != ~size_t{0} && P.items[prev].ninst == it.ninst &&
                   std::equal(P.ilist.begin() + it.inst, P.ilist.begin() + it.inst + it.ninst, P.ilist.begin() + P.items[prev].inst)) {
            G.item_slot[k] = G.item_slot[prev];
        } else {
            G.item_slot[k] = nslots;
            nslots += it.ninst;
        }
        prev = k;
    }
    auto* blocks = static_cast<uint8_t*>(nslots > 0 ? plan_alloc(nslots * kSlot, GX2_UNIFORM_BLOCK_ALIGNMENT) : nullptr);
    if (nslots > 0 && blocks == nullptr) return false;
    G.written.assign(nslots, 0);
    auto put = [&](uint32_t slot, const mrpwb::InstGpu& inst, const uint32_t* rec) {
        if (G.written[slot]) return;
        G.written[slot] = 1;
        DrawBlock d;
        d.inst = inst;
        std::memcpy(d.cmd, rec, sizeof d.cmd);
        words_swapped(blocks + static_cast<size_t>(slot) * kSlot, &d, sizeof d);
    };
    G.blk.assign(n, nullptr);
    for (size_t k = 0; k < n; ++k) {
        const mrpwm::Item& it = P.items[k];
        const uint32_t slot = G.item_slot[k];
        G.blk[k] = blocks + static_cast<size_t>(slot) * kSlot;
        if (it.lone) {
            const uint32_t* rec = &cmds[8 * static_cast<size_t>(draws[it.inst].base_instance)];
            put(slot, insts[rec[0]], rec);
            continue;
        }
        for (uint32_t q = 0; q < it.ninst; ++q) {
            const uint32_t i = P.ilist[it.inst + q];
            const uint32_t rec[8] = {i, 0, 0, 0, 0, 1, 0, 0};
            put(slot + q, insts[i], rec);
        }
    }
    if (nslots > 0) GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_UNIFORM_BLOCK), blocks, nslots * kSlot);
    if (g_pring_wraps > wraps0 + 1) return false;  // (more than the ring in one frame: its first data overwritten)
    G.pwraps = g_pring_wraps;
    G.ok = true;
    g_blocks += nslots;
    g_plan_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return true;
}

}  // namespace

// orig: (host) see mrp_world_gx2.h
bool mrp_world_gx2_ready() { return g_ready; }

// orig: (host) see mrp_world_gx2.h
Gx2Perf g_gx2_perf;
int g_gx2_in_flight = 1;
uint64_t g_gx2_frame = 0;
Gx2DrawView g_gx2_view;

// orig: (host) see mrp_world_gx2.h
void gx2_draw_view_take() {
    Gx2DrawView& v = g_gx2_view;
    mrp_world_view_proj(v.vp);
    v.depth_ok = render_gs_depth(v.da, v.db);
    v.fb_w = static_cast<float>(lhu(0x001518d0));
    v.fb_h = static_cast<float>(lhu(0x001518d2));
    if (v.fb_w <= 0.0f) v.fb_w = 512.0f;
    if (v.fb_h <= 0.0f) v.fb_h = 416.0f;
    v.moby_mip = g_mrp_moby_mip;
}

// orig: (host) see mrp_world_gx2.h
void gx2_perf_init() {
    static bool done = false;
    if (done) return;
    done = true;
    auto env = [](const char* name, bool def) {
        const char* v = std::getenv(name);
        return v != nullptr && v[0] != 0 ? std::atoi(v) != 0 : def;
    };
    // (hierarchical Z on by default: Veldin 101 -> 70 ms a host frame on the console, the GPU no longer waited for, 2026-10-28)
    g_gx2_perf.hiz = env("RAC1_WIIU_HIZ", true);
    // (the builds without discard on by default with the early depth test, 2026-10-28: their batches' depth then tested and written before
    // the shader - the same pixels: no draw of such a batch discards)
    g_gx2_perf.nokill = env("RAC1_WIIU_NOKILL", true);
    g_gx2_perf.lean = env("RAC1_WIIU_LEAN", false);
    g_gx2_perf.pixels_off = env("RAC1_WIIU_PIXELS_OFF", false);
    g_gx2_perf.zclear2 = env("RAC1_WIIU_ZCLEAR", true);
    g_gx2_perf.earlyz = env("RAC1_WIIU_EARLYZ", true);
    g_gx2_perf.ub_bulk = env("RAC1_WIIU_UB_BULK", true);
    if (const char* v = std::getenv("RAC1_WIIU_FLUSH"); v != nullptr && v[0] != 0) g_gx2_perf.flush = std::clamp(std::atoi(v), 0, 2);
    if (const char* v = std::getenv("RAC1_WIIU_FLUSH_DRAWS"); v != nullptr && v[0] != 0) g_gx2_perf.flush_draws = static_cast<uint32_t>(std::max(1, std::atoi(v)));
    g_gx2_perf.fast = env("RAC1_WIIU_FASTPS", true);
    g_gx2_perf.p2_less = env("RAC1_WIIU_P2_LESS", true);
    g_gx2_perf.p2_cull = env("RAC1_WIIU_P2_CULL", true);
    std::printf("[wiiu] gx2 perf: hierarchical Z %d, no-kill shaders %d, lean world shader %d, pixels off %d, second depth clear %d, early depth test %d, "
                "flushes %d (every %u world draws), uniform blocks' caches once a call %d, fast world pixel shaders %d, pass2 less %d, pass2 cull %d\n",
                g_gx2_perf.hiz, g_gx2_perf.nokill, g_gx2_perf.lean, g_gx2_perf.pixels_off, g_gx2_perf.zclear2, g_gx2_perf.earlyz, g_gx2_perf.flush,
                g_gx2_perf.flush_draws, g_gx2_perf.ub_bulk, g_gx2_perf.fast, g_gx2_perf.p2_less, g_gx2_perf.p2_cull);
}

// orig: (host) see mrp_world_gx2.h
void gx2_flush(int level) {
    if (g_gx2_perf.flush >= level) GX2Flush();
}

// orig: (host) see mrp_world_gx2.h. DB_SHADER_CONTROL's Z_ORDER (bits 4..5): 0 EARLY_Z_THEN_LATE_Z, 1 LATE_Z (CafeGLSL's for every
// shader, seen in the .gsh files' registers 2026-10-28: 0x50 with discard, 0x10 without), 2 / 3 the re-Z orders (left alone: Mesa's r600
// driver keeps clear of RE_Z on R6xx / R7xx - lockups - and uses EARLY_Z_THEN_LATE_Z with a discarding shader too, LATE_Z only for the
// fixed-function alpha test, which is off here: GX2SetAlphaTest FALSE). GX2SetPixelShader writes the register from the struct
// orig: (host) ((2026-10-31) RAC1_WIIU_VS_GPRS / RAC1_WIIU_MOBY_VS_GPRS) see mrp_world_gx2.h
void gx2_shader_mode(GX2ShaderMode m, int who) {
    static int gprs[3] = {-1, -1, -1};
    if (gprs[0] < 0) {
        const char* e = std::getenv("RAC1_WIIU_VS_GPRS");
        const char* f = std::getenv("RAC1_WIIU_MOBY_VS_GPRS");
        const char* t = std::getenv("RAC1_WIIU_TFRAG_VS_GPRS");
        gprs[0] = e != nullptr ? std::atoi(e) : 96;  // ((2026-12-26) 96 by default: Kerwan 37.4 -> 32.7 ms a frame, the same picture)
        gprs[1] = f != nullptr ? std::atoi(f) : gprs[0];
        gprs[2] = t != nullptr ? std::atoi(t) : e != nullptr ? gprs[0] : 128;  // (the tfrags' vertex shader: 128 by default, measured)
        for (int k = 0; k < 3; ++k)
            if (gprs[k] != 0 && (gprs[k] < 48 || gprs[k] > 184)) gprs[k] = 0;  // (the pixel shaders keep 64 at least: theirs use 7-11)
        std::printf("[wiiu] gx2: the vertex shaders' GPRs: ties / shrubs %d, mobys %d, tfrags' vertex shader %d (0: GX2's 48 of 248)\n", gprs[0], gprs[1], gprs[2]);
    }
    const int n = gprs[who >= 0 && who < 3 ? who : 0];
    if (n == 0 || m == GX2_SHADER_MODE_GEOMETRY_SHADER) {
        GX2SetShaderMode(m);
        return;
    }
    GX2SetShaderModeEx(m, static_cast<uint32_t>(n), 0x40, 0, 0, static_cast<uint32_t>(248 - n), 0xc0);
}
// orig: (host) ((2026-12-26) RAC1_WIIU_PACKED) see mrp_world_gx2.h
int gx2_packed() {
    static const int bits = std::getenv("RAC1_WIIU_PACKED") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_PACKED")) : 0;
    return bits;
}
void gx2_ps_early_z(const GX2PixelShader* ps, const char* who) {
    if (ps == nullptr || !g_gx2_perf.earlyz) return;
    auto* p = const_cast<GX2PixelShader*>(ps);
    const uint32_t was = p->regs.db_shader_control;
    if (((was >> 4) & 3u) != 1u) return;
    p->regs.db_shader_control = was & ~0x30u;
    std::printf("[wiiu] gx2 perf: %s: db_shader_control %08x -> %08x (early depth test)\n", who, was, p->regs.db_shader_control);
}

// orig: (host) see mrp_world_gx2.h
const GX2PixelShader* gx2_ps_variant(const char* path, const WHBGfxShaderGroup& main, WHBGfxShaderGroup& keep) {
    keep = WHBGfxShaderGroup{};
    if (main.vertexShader == nullptr || main.pixelShader == nullptr) return nullptr;
    std::vector<uint8_t> gsh;
    if (std::FILE* f = std::fopen(path, "rb")) {
        std::fseek(f, 0, SEEK_END);
        gsh.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(gsh.data(), 1, gsh.size(), f) != gsh.size()) gsh.clear();
        std::fclose(f);
    }
    if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&keep, 0, gsh.data())) {
        std::printf("[wiiu] gx2 perf: %s not loaded\n", path);
        keep = WHBGfxShaderGroup{};
        return nullptr;
    }
    const GX2VertexShader *a = main.vertexShader, *b = keep.vertexShader;
    const GX2PixelShader *p = main.pixelShader, *q = keep.pixelShader;
    const char* why = nullptr;
    if (b == nullptr || q == nullptr) {
        why = "no vertex or pixel shader in it";
    } else if (a->size != b->size || std::memcmp(a->program, b->program, a->size) != 0 || std::memcmp(&a->regs, &b->regs, sizeof a->regs) != 0) {
        why = "another vertex shader (its outputs may differ)";
    } else if (p->mode != q->mode) {
        why = "another uniform mode";
    } else {
        for (uint32_t i = 0; why == nullptr && i < q->uniformBlockCount; ++i) {
            bool same = false;
            for (uint32_t j = 0; j < p->uniformBlockCount; ++j)
                if (std::strcmp(q->uniformBlocks[i].name, p->uniformBlocks[j].name) == 0) same = q->uniformBlocks[i].offset == p->uniformBlocks[j].offset;
            if (!same) why = "a uniform block not where the shaders' own is";
        }
        for (uint32_t i = 0; why == nullptr && i < q->samplerVarCount; ++i) {
            bool same = false;
            for (uint32_t j = 0; j < p->samplerVarCount; ++j)
                if (std::strcmp(q->samplerVars[i].name, p->samplerVars[j].name) == 0) same = q->samplerVars[i].location == p->samplerVars[j].location;
            if (!same) why = "a sampler not where the shaders' own is";
        }
    }
    if (why != nullptr) {
        std::printf("[wiiu] gx2 perf: %s refused: %s\n", path, why);
        WHBGfxFreeShaderGroup(&keep);
        keep = WHBGfxShaderGroup{};
        return nullptr;
    }
    std::printf("[wiiu] gx2 perf: %s: its pixel shader (%u bytes, db_shader_control %08x) can stand in\n", path, q->size, q->regs.db_shader_control);
    return q;
}

// orig: (host) see mrp_world_gx2.h. The pair's own vertex shader feeds its own pixel shader (compiled together: the outputs' semantics
// match - 2026-10-28, a vertex output only some pixel shaders read drew the world untextured when another build's pixel shader ran with
// the main vertex shader); what must match `main`'s is what the caller sets once for both: the fetch shader (the attributes' locations),
// the blocks' and samplers' slots, the uniform mode
bool gx2_pair_variant(const char* path, const WHBGfxShaderGroup& main, WHBGfxShaderGroup& keep) {
    keep = WHBGfxShaderGroup{};
    if (main.vertexShader == nullptr || main.pixelShader == nullptr) return false;
    std::vector<uint8_t> gsh;
    if (std::FILE* f = std::fopen(path, "rb")) {
        std::fseek(f, 0, SEEK_END);
        gsh.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(gsh.data(), 1, gsh.size(), f) != gsh.size()) gsh.clear();
        std::fclose(f);
    }
    if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&keep, 0, gsh.data())) {
        std::printf("[wiiu] gx2 perf: %s not loaded\n", path);
        keep = WHBGfxShaderGroup{};
        return false;
    }
    const GX2VertexShader *a = main.vertexShader, *b = keep.vertexShader;
    const GX2PixelShader *p = main.pixelShader, *q = keep.pixelShader;
    const char* why = nullptr;
    // (each of the pair's blocks / samplers where `main`'s of its name is: the caller binds them by `main`'s locations and sizes)
    auto blocks = [&](const GX2UniformBlock* v, uint32_t nv, const GX2UniformBlock* m, uint32_t nm) {
        for (uint32_t i = 0; why == nullptr && i < nv; ++i) {
            bool same = false, named = false;
            for (uint32_t j = 0; j < nm; ++j)
                if (std::strcmp(v[i].name, m[j].name) == 0) {
                    same = v[i].offset == m[j].offset && v[i].size <= m[j].size;
                    named = true;
                }
            // ((2026-11-01) a block of the pair's own the main shaders lack - the sky's SkyTerms, the mobys' MobyTerms: bound by the caller
            // at its own place)
            if (!named && (std::strcmp(v[i].name, "SkyTerms") == 0 || std::strcmp(v[i].name, "MobyTerms") == 0)) {
                bool clash = false;
                for (uint32_t j = 0; j < nm; ++j) clash = clash || m[j].offset == v[i].offset;
                same = !clash;
            }
            if (!same) why = "a uniform block not where (or larger than) the main shaders' own";
        }
    };
    auto samplers = [&](const GX2SamplerVar* v, uint32_t nv, const GX2SamplerVar* m, uint32_t nm) {
        for (uint32_t i = 0; why == nullptr && i < nv; ++i) {
            bool same = false;
            for (uint32_t j = 0; j < nm; ++j)
                if (std::strcmp(v[i].name, m[j].name) == 0) same = v[i].location == m[j].location;
            if (!same) why = "a sampler not where the main shaders' own is";
        }
    };
    if (b == nullptr || q == nullptr) {
        why = "no vertex or pixel shader in it";
    } else if (b->mode != a->mode || q->mode != p->mode) {
        why = "another uniform mode";
    } else {
        for (uint32_t i = 0; why == nullptr && i < b->attribVarCount; ++i) {
            bool same = false;
            for (uint32_t j = 0; j < a->attribVarCount; ++j)
                if (std::strcmp(b->attribVars[i].name, a->attribVars[j].name) == 0) same = b->attribVars[i].location == a->attribVars[j].location;
            if (!same) why = "an attribute not at the main vertex shader's location (its fetch shader)";
        }
        blocks(b->uniformBlocks, b->uniformBlockCount, a->uniformBlocks, a->uniformBlockCount);
        blocks(q->uniformBlocks, q->uniformBlockCount, p->uniformBlocks, p->uniformBlockCount);
        samplers(b->samplerVars, b->samplerVarCount, a->samplerVars, a->samplerVarCount);
        samplers(q->samplerVars, q->samplerVarCount, p->samplerVars, p->samplerVarCount);
    }
    if (why != nullptr) {
        std::printf("[wiiu] gx2 perf: %s refused: %s\n", path, why);
        WHBGfxFreeShaderGroup(&keep);
        keep = WHBGfxShaderGroup{};
        return false;
    }
    std::printf("[wiiu] gx2 perf: %s: its vertex (%u bytes, %u attributes) and pixel shader (%u bytes, db_shader_control %08x) can take the main ones' place\n", path,
                b->size, b->attribVarCount, q->size, q->regs.db_shader_control);
    return true;
}

int& mrp_world_gx2_merge_mode() { return g_merge; }

// orig: (host) see mrp_world_backend.inc
bool mrp_world_gx2_tfrag_ready() { return g_ready && g_tready; }
namespace {
bool tvx_on();
}  // namespace
// orig: (host) see src/game/render/mrp_world_backend.inc
bool mrp_world_gx2_tfrag_vs_ready() { return g_ready && g_tready && tvx_on() && g_gx2_perf.fast && g_render_shade == 0 && g_tdebug == 0; }

// orig: (host) see mrp_world_backend.inc. Four slots in turn: the prepare's worker fills one a frame while the GPU may still draw the two
// frames before (RAC1_WIIU_FRAMES_IN_FLIGHT 2), so a slot is written again four prepares after it was drawn from
namespace {
struct TvsSlot {
    uint32_t* p = nullptr;
    uint32_t words = 0;
};
TvsSlot g_tvs_slots[4];
uint32_t g_tvs_next = 0;
}  // namespace
uint32_t* mrp_world_gx2_tvs_geo(uint32_t words) {
    static const bool on = std::getenv("RAC1_WIIU_TVS_DIRECT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_TVS_DIRECT")) != 0;
    if (!on || words == 0) return nullptr;
    TvsSlot& t = g_tvs_slots[g_tvs_next++ & 3u];
    if (t.words < words) {  // (made larger: its old room's frame four prepares ago)
        void* old = t.p;
        mem_free(old);
        const uint32_t w = std::max<uint32_t>(words + words / 4u, 64u * 1024u);
        t.p = static_cast<uint32_t*>(mem_alloc(4u * w, GX2_VERTEX_BUFFER_ALIGNMENT));
        t.words = t.p != nullptr ? w : 0u;
    }
    return t.p;
}
void mrp_world_gx2_tvs_geo_done(const void* p, uint32_t bytes) { DCFlushRange(const_cast<void*>(p), bytes); }

// orig: (host) see mrp_world_gx2.h
bool g_wiiu_sky = false;

// orig: (host) see mrp_world_sky.inc
bool mrp_world_wiiu_sky_pass_wanted() { return !g_ready || g_wiiu_sky; }

// orig: (host) see mrp_world_sky.inc: the world up; with its sky drawn, the host sky's shaders there (else the pass and its capture)
bool mrp_world_wiiu_sky_host_wanted() { return g_ready && (!(g_sready && g_wiiu_sky) || g_hok[0]); }

// orig: (host) see mrp_world_backend.inc
bool mrp_world_gx2_sky_ready() { return g_ready && g_sready && g_wiiu_sky; }

// orig: (host) see mrp_world_gx2.h
bool mrp_world_gx2_sky_loaded() { return g_ready && g_sready; }

namespace {
// a debug list's mode at `game_frame` (each mode for 50 game frames from `at`, the last one kept)
int debug_mode(const char* list, uint64_t at, uint64_t game_frame) {
    int mode = 0;
    if (list != nullptr && game_frame >= at) {
        uint64_t band = (game_frame - at) / 50;
        const char* q = list;  // (past the list's end its last mode stays)
        for (const char* n = std::strchr(q, ','); band > 0 && n != nullptr; --band, n = std::strchr(q, ',')) q = n + 1;
        mode = std::atoi(q);
    }
    return mode;
}
}  // namespace

// orig: (host) see mrp_world_gx2.h
void mrp_world_gx2_debug_frame(uint64_t game_frame) {
    g_ring_use.frame_start();
    g_pring_use.frame_start();
    g_gring_use.frame_start();
    g_sring_use.frame_start();
    static const char* list = std::getenv("RAC1_WIIU_WORLD_DEBUG");
    static const uint64_t at = std::getenv("RAC1_WIIU_WORLD_DEBUG_AT") != nullptr ? std::strtoull(std::getenv("RAC1_WIIU_WORLD_DEBUG_AT"), nullptr, 10) : 0;
    const int mode = debug_mode(list, at, game_frame);
    if (mode != g_debug) {
        std::printf("[wiiu] mrp_world_gx2: debug mode %d from game frame %llu\n", mode, static_cast<unsigned long long>(game_frame));
        std::fflush(stdout);
        g_cache.serial = ~0ull;  // (the frame's blocks written again: the mode is in them)
    }
    g_debug = mode;
    static const char* tlist = std::getenv("RAC1_WIIU_TFRAG_DEBUG");
    static const uint64_t tat = std::getenv("RAC1_WIIU_TFRAG_DEBUG_AT") != nullptr ? std::strtoull(std::getenv("RAC1_WIIU_TFRAG_DEBUG_AT"), nullptr, 10) : 0;
    const int tmode = debug_mode(tlist, tat, game_frame);
    if (tmode != g_tdebug) {
        std::printf("[wiiu] mrp_world_gx2: tfrag debug mode %d from game frame %llu\n", tmode, static_cast<unsigned long long>(game_frame));
        std::fflush(stdout);
    }
    g_tdebug = tmode;
    static const char* slist = std::getenv("RAC1_WIIU_SKY_DEBUG");
    static const uint64_t sat = std::getenv("RAC1_WIIU_SKY_DEBUG_AT") != nullptr ? std::strtoull(std::getenv("RAC1_WIIU_SKY_DEBUG_AT"), nullptr, 10) : 0;
    const int smode = debug_mode(slist, sat, game_frame);
    if (smode != g_sdebug) {
        std::printf("[wiiu] mrp_world_gx2: sky debug mode %d from game frame %llu\n", smode, static_cast<unsigned long long>(game_frame));
        std::fflush(stdout);
    }
    g_sdebug = smode;
}

namespace {
// orig: (host) the fetch shaders of a vertex shader reading mrpwb::GpuV (72 bytes, written by the PPC: the tfrags' and the sky's vertices):
// the floats and the 32-bit integers big-endian, swapped within each 32 bits (8_IN_32; `out[1]`: not swapped), the RGBA bytes not swapped
// (byte 0 is R). Fewer components than four: the rest 0, w 1 (as WHB's). false: not made (`prog` freed)
bool gpuv_fetch(const GX2VertexShader* vs, GX2FetchShader out[2], void* prog[2], const char* who) {
    const auto f32x4 = GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32, f32x3 = GX2_ATTRIB_FORMAT_FLOAT_32_32_32, f32x1 = GX2_ATTRIB_FORMAT_FLOAT_32;
    // (testing, RAC1_WIIU_CEMU=1: Cemu 2.6 gives a shader nothing for a pair of 32-bit integers; as floats their bits pass whole)
    static const bool cemu = std::getenv("RAC1_WIIU_CEMU") != nullptr && std::atoi(std::getenv("RAC1_WIIU_CEMU")) != 0;
    const auto u32x2 = cemu ? GX2_ATTRIB_FORMAT_FLOAT_32_32 : static_cast<GX2AttribFormat>(GX2_ATTRIB_FLAG_INTEGER | GX2_ATTRIB_TYPE_32_32);
    const auto u8x4 = GX2_ATTRIB_FORMAT_UINT_8_8_8_8;
    struct A {
        const char* name;
        uint32_t offset;
        GX2AttribFormat format;
        uint32_t comps;
    };
    const A attrs[] = {
        {"aWorld", offsetof(mrpwb::GpuV, wp), f32x4, 4}, {"aStq", offsetof(mrpwb::GpuV, stq), f32x3, 3},  {"aLodQ", offsetof(mrpwb::GpuV, lodq), f32x1, 1},
        {"aRgba", offsetof(mrpwb::GpuV, rgba), u8x4, 4}, {"aFog", offsetof(mrpwb::GpuV, fog), f32x1, 1},  {"aTex", offsetof(mrpwb::GpuV, word), u32x2, 2},
        {"aState", offsetof(mrpwb::GpuV, state), u32x2, 2},
    };
    GX2AttribStream streams[2][8]{};
    uint32_t n = 0;
    for (const A& a : attrs) {
        const GX2AttribVar* var = nullptr;
        for (uint32_t i = 0; i < vs->attribVarCount; ++i)
            if (std::strcmp(vs->attribVars[i].name, a.name) == 0) var = &vs->attribVars[i];
        if (var == nullptr) continue;  // (one the compiler dropped: not read)
        for (int k = 0; k < 2; ++k) {
            GX2AttribStream& st = streams[k][n];
            st.location = var->location;
            st.buffer = 0;
            st.offset = a.offset;
            st.format = a.format;
            st.type = GX2_ATTRIB_INDEX_PER_VERTEX;
            st.aluDivisor = 0;
            st.mask = a.comps == 4   ? GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W)
                      : a.comps == 3 ? GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_1)
                      : a.comps == 2 ? GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_0, GX2_SQ_SEL_1)
                                     : GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
            st.endianSwap = a.format == u8x4 || k == 1 ? GX2_ENDIAN_SWAP_NONE : GX2_ENDIAN_SWAP_8_IN_32;
        }
        ++n;
    }
    std::printf("[wiiu] mrp_world_gx2: %s: %u attributes:", who, n);
    for (uint32_t i = 0; i < n; ++i) std::printf(" loc %u off %u fmt %#x", streams[0][i].location, streams[0][i].offset, streams[0][i].format);
    std::printf("\n");
    const uint32_t size = GX2CalcFetchShaderSizeEx(n, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    for (int k = 0; k < 2; ++k) {
        prog[k] = mem_alloc(size, GX2_SHADER_PROGRAM_ALIGNMENT);
        if (prog[k] == nullptr) {
            std::printf("[wiiu] mrp_world_gx2: %s: fetch shader not made\n", who);
            for (int j = 0; j < 2; ++j) mem_free(prog[j]);
            return false;
        }
        GX2InitFetchShaderEx(&out[k], static_cast<uint8_t*>(prog[k]), n, streams[k], GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, prog[k], size);
    }
    return true;
}

// ((2026-12-26) the effects' short way, wiiu_fx_direct.h) the tfrags' vertex shader fed FxV's 32 bytes a vertex and, once an instance - a
// batch is one -, what all the batch's vertices share: FxvBatch; and the index of its quads: (0, 1, 2) (1, 2, 3) of four, the triangles
// of the GS's strip in its order, from any first vertex
struct alignas(64) FxvBatch {
    float lodq = 1.0f;
    uint32_t word = 1, layer = 0;
    uint32_t state[2] = {};
};
static_assert(sizeof(FxvBatch) == 64);
bool g_fxv_ok = false;
GX2FetchShader g_fxv_fetch{};
void* g_fxv_prog = nullptr;
void* g_fxv_quads = nullptr;
constexpr uint32_t kFxvQuadsMax = 4096;
void fxv_free() {
    g_fxv_ok = false;
    g_fxv_fetch = GX2FetchShader{};
    mem_free(g_fxv_prog);
    mem_free(g_fxv_quads);
}
// orig: (host) the fetch shader of FxV's vertices (and the batch's record) for the vertex shader `vs`; false: no memory
bool fxv_fetch_make(const GX2VertexShader* vs, GX2FetchShader& out, void*& prog) {
    static const bool cemu = std::getenv("RAC1_WIIU_CEMU") != nullptr && std::atoi(std::getenv("RAC1_WIIU_CEMU")) != 0;  // (as gpuv_fetch's)
    const auto u32x2 = cemu ? GX2_ATTRIB_FORMAT_FLOAT_32_32 : static_cast<GX2AttribFormat>(GX2_ATTRIB_FLAG_INTEGER | GX2_ATTRIB_TYPE_32_32);
    const uint32_t xyz1 = GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_1), xyzw = GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W),
                   xy01 = GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_0, GX2_SQ_SEL_1), x001 = GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
    struct A {
        const char* name;
        uint32_t buffer, offset;
        GX2AttribFormat format;
        uint32_t mask;
    };
    const A attrs[] = {
        {"aWorld", 0, offsetof(FxV, wp), GX2_ATTRIB_FORMAT_FLOAT_32_32_32, xyz1}, {"aFog", 0, offsetof(FxV, fog), GX2_ATTRIB_FORMAT_FLOAT_32, x001},
        {"aStq", 0, offsetof(FxV, stq), GX2_ATTRIB_FORMAT_FLOAT_32_32_32, xyz1},  {"aRgba", 0, offsetof(FxV, rgba), GX2_ATTRIB_FORMAT_UINT_8_8_8_8, xyzw},
        {"aLodQ", 1, offsetof(FxvBatch, lodq), GX2_ATTRIB_FORMAT_FLOAT_32, x001}, {"aTex", 1, offsetof(FxvBatch, word), u32x2, xy01},
        {"aState", 1, offsetof(FxvBatch, state), u32x2, xy01},
    };
    GX2AttribStream streams[8]{};
    uint32_t n = 0;
    for (const A& a : attrs) {
        const GX2AttribVar* var = nullptr;
        for (uint32_t i = 0; i < vs->attribVarCount; ++i)
            if (std::strcmp(vs->attribVars[i].name, a.name) == 0) var = &vs->attribVars[i];
        if (var == nullptr) continue;  // (one the compiler dropped: not read)
        GX2AttribStream& st = streams[n++];
        st.location = var->location;
        st.buffer = a.buffer;
        st.offset = a.offset;
        st.format = a.format;
        st.type = a.buffer == 1 ? GX2_ATTRIB_INDEX_PER_INSTANCE : GX2_ATTRIB_INDEX_PER_VERTEX;
        st.aluDivisor = a.buffer == 1 ? 1 : 0;
        st.mask = a.mask;
        st.endianSwap = a.format == GX2_ATTRIB_FORMAT_UINT_8_8_8_8 ? GX2_ENDIAN_SWAP_NONE : GX2_ENDIAN_SWAP_8_IN_32;
    }
    const uint32_t size = GX2CalcFetchShaderSizeEx(n, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    prog = mem_alloc(size, GX2_SHADER_PROGRAM_ALIGNMENT);
    if (prog == nullptr) return false;
    GX2InitFetchShaderEx(&out, static_cast<uint8_t*>(prog), n, streams, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, prog, size);
    return true;
}
// orig: (host) false: not made (the effects' direct batches not drawn: said once)
bool fxv_make(const GX2VertexShader* vs) {
    const bool fetch = fxv_fetch_make(vs, g_fxv_fetch, g_fxv_prog);
    const uint32_t ibytes = kFxvQuadsMax * 6u * static_cast<uint32_t>(sizeof(uint16_t));
    g_fxv_quads = mem_alloc(ibytes, std::max<uint32_t>(GX2_INDEX_BUFFER_ALIGNMENT, 64));
    if (!fetch || g_fxv_quads == nullptr) {
        fxv_free();
        std::printf("[wiiu] mrp_world_gx2: the effects' direct batches: no memory for their fetch shader and index\n");
        return false;
    }
    auto* ix = static_cast<uint16_t*>(g_fxv_quads);
    for (uint32_t q = 0; q < kFxvQuadsMax; ++q)
        for (const uint32_t c : {0u, 1u, 2u, 1u, 2u, 3u}) *ix++ = static_cast<uint16_t>(4 * q + c);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, g_fxv_quads, ibytes);
    g_fxv_ok = true;
    return true;
}

// ((2026-12-26, the GPU's pixels) RAC1_WIIU_FX_PS, 1 by default; 0: the effects by the tfrags' fast pair, as before) the effects' own pairs,
// mrp_fx.vert / mrp_fx.frag: a batch is one GS state, so the state is a block of the draw's (FxTerms) and not six inputs of each pixel -
// two or three inputs for nine, 0.6 - 0.7 ms a layer of the 1080p screen for 1.9. [bits: 1 a texture, 2 the fogging, 4 the alpha test]
struct FxPair {
    WHBGfxShaderGroup sh{};
    uint32_t terms = 0;     // FxTerms' place in the pixel shader
    bool has_terms = false;  // (the colour alone has none)
    bool ok = false;
};
FxPair g_fxs[8];
bool g_fxs_ok = false;               // all of them, and their fetch shaders ([0] of GpuV's vertices, [1] of FxV's)
GX2FetchShader g_fxs_fetch[2]{};
void* g_fxs_prog[2] = {};
// ((2026-12-30) RAC1_WIIU_FX_CUT, 1 by default; 0: the whole quads) a particle's quad drawn as the polygon that holds its texture's texels of
// some alpha (fx_poly_make), and nothing of the empty corners round them: a layer of smoke costs the GPU what it covers (0.55 ms the whole
// 1080p screen, whatever its pixels do), and near the camera an explosion is ten layers and more. mrp_fxq.vert: the polygon's points are
// the vertices, the quads the instances - three corners of each, read from the four FxV in their place
FxPair g_fxq[2];  // ([1] with the alpha test)
bool g_fxq_ok = false;
GX2FetchShader g_fxq_fetch{};
void* g_fxq_prog = nullptr;
struct alignas(16) FxTermsBlock {
    float rgb[4], alpha[4], at[4], fog[4];
};
void fxs_free() {
    for (FxPair& p : g_fxs) {
        if (p.ok) WHBGfxFreeShaderGroup(&p.sh);
        p = FxPair{};
    }
    for (int k = 0; k < 2; ++k) {
        g_fxs_fetch[k] = GX2FetchShader{};
        mem_free(g_fxs_prog[k]);
    }
    g_fxs_ok = false;
    for (FxPair& p : g_fxq) {
        if (p.ok) WHBGfxFreeShaderGroup(&p.sh);
        p = FxPair{};
    }
    g_fxq_fetch = GX2FetchShader{};
    mem_free(g_fxq_prog);
    g_fxq_ok = false;
}
// orig: (host) the pairs that draw the quads cut (g_fxq), once the effects' own are up: their pixel shaders are the same
void fxq_load() {
    static const bool on = std::getenv("RAC1_WIIU_FX_CUT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_FX_CUT")) != 0;
    if (!on || !g_fxs_ok) return;
    static const char* const kFile[2] = {"shaders/mrp_fxq_t.gsh", "shaders/mrp_fxq_ta.gsh"};
    const char* why = nullptr;
    for (int at = 0; at < 2 && why == nullptr; ++at) {
        FxPair& p = g_fxq[at];
        std::vector<uint8_t> gsh;
        if (std::FILE* f = std::fopen(kFile[at], "rb")) {
            std::fseek(f, 0, SEEK_END);
            gsh.resize(static_cast<size_t>(std::ftell(f)));
            std::fseek(f, 0, SEEK_SET);
            if (std::fread(gsh.data(), 1, gsh.size(), f) != gsh.size()) gsh.clear();
            std::fclose(f);
        }
        if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&p.sh, 0, gsh.data())) {
            p.sh = WHBGfxShaderGroup{};
            why = "not loaded";
            break;
        }
        p.ok = true;
        const GX2VertexShader* vs = p.sh.vertexShader;
        const GX2PixelShader* ps = p.sh.pixelShader;
        if (vs == nullptr || ps == nullptr || vs->mode != g_tsh.vertexShader->mode || ps->mode != vs->mode) {
            why = "another uniform mode";
            break;
        }
        bool frame = false, tex = false;
        for (uint32_t i = 0; i < vs->uniformBlockCount; ++i)
            frame = frame || (std::strcmp(vs->uniformBlocks[i].name, "TfragFrame") == 0 && vs->uniformBlocks[i].offset == g_tframe_loc.loc);
        for (uint32_t i = 0; i < ps->samplerVarCount; ++i)
            tex = tex || (std::strcmp(ps->samplerVars[i].name, "uTex") == 0 && ps->samplerVars[i].location == g_ttex_loc);
        for (uint32_t i = 0; i < ps->uniformBlockCount; ++i)
            if (std::strcmp(ps->uniformBlocks[i].name, "FxTerms") == 0) {
                p.terms = ps->uniformBlocks[i].offset;
                p.has_terms = true;
            }
        if (!frame || !tex || !p.has_terms) {
            why = "its blocks or its texture not where they are looked for";
            break;
        }
        gx2_ps_early_z(ps, kFile[at]);
    }
    if (why == nullptr) {
        const GX2VertexShader* vs = g_fxq[0].sh.vertexShader;
        struct A {
            const char* name;
            uint32_t buffer, offset;
            GX2AttribFormat format;
            uint32_t mask;
        };
        const uint32_t xyz1 = GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_1), xy01 = GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_0, GX2_SQ_SEL_1),
                       xyzw = GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W);
        constexpr uint32_t V = sizeof(FxV);
        const A attrs[] = {
            {"aAt", 1, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32, xy01},
            {"aP0", 0, offsetof(FxV, wp), GX2_ATTRIB_FORMAT_FLOAT_32_32_32, xyz1},
            {"aP1", 0, V + offsetof(FxV, wp), GX2_ATTRIB_FORMAT_FLOAT_32_32_32, xyz1},
            {"aP2", 0, 2 * V + offsetof(FxV, wp), GX2_ATTRIB_FORMAT_FLOAT_32_32_32, xyz1},
            {"aT0", 0, offsetof(FxV, stq), GX2_ATTRIB_FORMAT_FLOAT_32_32_32, xyz1},
            {"aT1", 0, V + offsetof(FxV, stq), GX2_ATTRIB_FORMAT_FLOAT_32_32_32, xyz1},
            {"aT2", 0, 2 * V + offsetof(FxV, stq), GX2_ATTRIB_FORMAT_FLOAT_32_32_32, xyz1},
            {"aRgba", 0, offsetof(FxV, rgba), GX2_ATTRIB_FORMAT_UINT_8_8_8_8, xyzw},
        };
        GX2AttribStream streams[8]{};
        uint32_t n = 0;
        for (const A& a : attrs) {
            const GX2AttribVar* var = nullptr;
            for (uint32_t i = 0; i < vs->attribVarCount; ++i)
                if (std::strcmp(vs->attribVars[i].name, a.name) == 0) var = &vs->attribVars[i];
            if (var == nullptr) continue;
            GX2AttribStream& st = streams[n++];
            st.location = var->location;
            st.buffer = a.buffer;
            st.offset = a.offset;
            st.format = a.format;
            st.type = a.buffer == 0 ? GX2_ATTRIB_INDEX_PER_INSTANCE : GX2_ATTRIB_INDEX_PER_VERTEX;
            st.aluDivisor = a.buffer == 0 ? 1 : 0;
            st.mask = a.mask;
            st.endianSwap = a.format == GX2_ATTRIB_FORMAT_UINT_8_8_8_8 ? GX2_ENDIAN_SWAP_NONE : GX2_ENDIAN_SWAP_8_IN_32;
        }
        const uint32_t size = GX2CalcFetchShaderSizeEx(n, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
        g_fxq_prog = n == 8 ? mem_alloc(size, GX2_SHADER_PROGRAM_ALIGNMENT) : nullptr;
        if (g_fxq_prog == nullptr) {
            why = "no fetch shader";
        } else {
            GX2InitFetchShaderEx(&g_fxq_fetch, static_cast<uint8_t*>(g_fxq_prog), n, streams, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
            GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, g_fxq_prog, size);
        }
    }
    g_fxq_ok = why == nullptr;
    if (g_fxq_ok) std::printf("[wiiu] gx2 perf: the particles' quads drawn without their textures' empty corners\n");
    else std::printf("[wiiu] gx2 perf: the particles' quads drawn whole: %s\n", why);
}
// orig: (host) the pairs loaded, each where the tfrags' own has its frame block and its texture (bound once for both)
void fxs_load() {
    static const bool on = std::getenv("RAC1_WIIU_FX_PS") == nullptr || std::atoi(std::getenv("RAC1_WIIU_FX_PS")) != 0;
    if (!on) return;
    static const char* const kFile[8] = {"shaders/mrp_fx_c.gsh",  "shaders/mrp_fx_t.gsh",  "shaders/mrp_fx_cf.gsh",  "shaders/mrp_fx_tf.gsh",
                                         "shaders/mrp_fx_ca.gsh", "shaders/mrp_fx_ta.gsh", "shaders/mrp_fx_cfa.gsh", "shaders/mrp_fx_tfa.gsh"};
    const char* why = nullptr;
    int at = 0;
    for (; at < 8 && why == nullptr; ++at) {
        FxPair& p = g_fxs[at];
        std::vector<uint8_t> gsh;
        if (std::FILE* f = std::fopen(kFile[at], "rb")) {
            std::fseek(f, 0, SEEK_END);
            gsh.resize(static_cast<size_t>(std::ftell(f)));
            std::fseek(f, 0, SEEK_SET);
            if (std::fread(gsh.data(), 1, gsh.size(), f) != gsh.size()) gsh.clear();
            std::fclose(f);
        }
        if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&p.sh, 0, gsh.data())) {
            p.sh = WHBGfxShaderGroup{};
            why = "not loaded";
            break;
        }
        p.ok = true;
        const GX2VertexShader* vs = p.sh.vertexShader;
        const GX2PixelShader* ps = p.sh.pixelShader;
        if (vs == nullptr || ps == nullptr || vs->mode != g_tsh.vertexShader->mode || ps->mode != vs->mode) {
            why = "another uniform mode";
            break;
        }
        bool frame = false, tex = (at & 1) == 0;
        for (uint32_t i = 0; i < vs->uniformBlockCount; ++i)
            frame = frame || (std::strcmp(vs->uniformBlocks[i].name, "TfragFrame") == 0 && vs->uniformBlocks[i].offset == g_tframe_loc.loc);
        for (uint32_t i = 0; i < ps->samplerVarCount; ++i)
            tex = tex || (std::strcmp(ps->samplerVars[i].name, "uTex") == 0 && ps->samplerVars[i].location == g_ttex_loc);
        for (uint32_t i = 0; i < ps->uniformBlockCount; ++i)
            if (std::strcmp(ps->uniformBlocks[i].name, "FxTerms") == 0) {
                p.terms = ps->uniformBlocks[i].offset;
                p.has_terms = true;
            }
        if (!frame || !tex || (at != 0 && !p.has_terms)) {
            why = "its blocks or its texture not where they are looked for";
            break;
        }
        gx2_ps_early_z(ps, kFile[at]);
    }
    if (why == nullptr) {  // (the fetch shaders by the vertex shader that reads all four attributes: the others read some of them, at the same places)
        const GX2VertexShader* vs = g_fxs[7].sh.vertexShader;
        GX2FetchShader two[2]{};
        void* prog[2] = {};
        if (!gpuv_fetch(vs, two, prog, "effects")) {
            why = "no fetch shader";
        } else {
            g_fxs_fetch[0] = two[0];
            g_fxs_prog[0] = prog[0];
            mem_free(prog[1]);
            GX2FetchShader fx{};
            void* fp = nullptr;
            if (!fxv_fetch_make(vs, fx, fp)) {
                why = "no fetch shader";
            } else {
                g_fxs_fetch[1] = fx;
                g_fxs_prog[1] = fp;
            }
        }
    }
    if (why != nullptr) {
        std::printf("[wiiu] gx2 perf: the effects' own shaders (%s): %s: the tfrags' instead\n", kFile[std::min(at, 7)], why);
        fxs_free();
        return;
    }
    g_fxs_ok = true;
    fxq_load();
    std::printf("[wiiu] gx2 perf: the effects' own shaders up (terms at %u, frame at %u, texture at %u)\n", g_fxs[7].terms, g_tframe_loc.loc, g_ttex_loc);
}
// the pair of batch `b` without the alpha test's bit, or -1: a state these do not take (the tfrags' pair then). A primitive of one colour
// is the same interpolated; the reader's quads and the prepare's vertices are (mrp_fx.cpp), its lines and surfaces when IIP says so
int fxs_of(const MrpFxWiiuBatch& b) {
    if (!g_fxs_ok) return -1;
    if ((b.dflags & 2u) == 0 && b.direct != 0 && b.direct != kFxvQuads) return -1;
    const uint32_t atst = (b.dflags >> 4) & 7u;
    if (b.ate && atst != 5 && atst != 6) return -1;  // (GEQUAL, GREATER)
    return ((b.dflags & 1u) != 0 ? 1 : 0) | (b.fge ? 2 : 0);
}

void tvx_load();
void tvx_free();
// orig: (host) the tfrags' shaders, fetch shaders and geometry ring freed (the GPU done with them: the caller waited)
void tfrag_free() {
    fxv_free();
    fxs_free();
    for (int k = 0; k < 2; ++k) {
        if (g_tfetch_prog[k] != nullptr) MEMFreeToDefaultHeap(g_tfetch_prog[k]);
        g_tfetch_prog[k] = nullptr;
        g_tfetch[k] = GX2FetchShader{};
    }
    if (g_gring != nullptr) MEMFreeToDefaultHeap(g_gring);
    g_gring = nullptr;
    variants_free(1);
    fast_free(1);
    tvx_free();
    if (g_tsh.vertexShader != nullptr || g_tsh.pixelShader != nullptr) WHBGfxFreeShaderGroup(&g_tsh);
    g_tsh = WHBGfxShaderGroup{};
    g_tcache = TfragCache{};
    g_tready = false;
}

// orig: (host) the tfrags' shaders (shaders/mrp_tfrag.gsh, or RAC1_WIIU_TFRAG_GSH's) and their geometry ring; RAC1_WIIU_TFRAG=0: not
// (no tfrags made nor drawn)
void tfrag_init() {
    const char* on = std::getenv("RAC1_WIIU_TFRAG");
    if (on != nullptr && std::atoi(on) == 0) {
        std::printf("[wiiu] mrp_world_gx2: the tfrags off (RAC1_WIIU_TFRAG=0)\n");
        return;
    }
    std::vector<uint8_t> gsh;
    const char* gsh_env = std::getenv("RAC1_WIIU_TFRAG_GSH");
    const bool variant = gsh_env != nullptr && gsh_env[0] != 0;
    if (std::FILE* f = std::fopen(variant ? gsh_env : "shaders/mrp_tfrag.gsh", "rb")) {
        std::fseek(f, 0, SEEK_END);
        gsh.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(gsh.data(), 1, gsh.size(), f) != gsh.size()) gsh.clear();
        std::fclose(f);
    }
    if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&g_tsh, 0, gsh.data())) {
        std::printf("[wiiu] mrp_world_gx2: shaders/mrp_tfrag.gsh not loaded: no tfrags\n");
        g_tsh = WHBGfxShaderGroup{};
        return;
    }
    const GX2VertexShader* vs = g_tsh.vertexShader;
    if (!gpuv_fetch(vs, g_tfetch, g_tfetch_prog, "tfrag")) {
        tfrag_free();
        return;
    }
    fxv_make(vs);
    auto find = [](const GX2UniformBlock* blocks, uint32_t nb, const char* name, uint32_t min_size, BlockLoc& out) {
        for (uint32_t i = 0; i < nb; ++i)
            if (std::strcmp(blocks[i].name, name) == 0) {
                out.loc = blocks[i].offset;
                out.size = (std::max(blocks[i].size, min_size) + 15u) & ~15u;
                out.found = true;
            }
    };
    find(vs->uniformBlocks, vs->uniformBlockCount, "TfragFrame", sizeof(TfragFrameBlock), g_tframe_loc);
    const GX2PixelShader* ps = g_tsh.pixelShader;
    find(ps->uniformBlocks, ps->uniformBlockCount, "WorldPixel", sizeof(PixelBlock), g_tpixel_loc);
    for (uint32_t i = 0; i < ps->samplerVarCount; ++i)
        if (std::strcmp(ps->samplerVars[i].name, "uTex") == 0) {
            g_ttex_loc = ps->samplerVars[i].location;
            g_ttex_ok = true;
        }
    g_gring = static_cast<uint8_t*>(mem_alloc(kGeoRingBytes, GX2_VERTEX_BUFFER_ALIGNMENT));
    g_gring_off = 0;
    if ((!variant && (!g_tframe_loc.found || !g_tpixel_loc.found || !g_ttex_ok)) || g_gring == nullptr) {
        std::printf("[wiiu] mrp_world_gx2: tfrag: blocks frame %d pixel %d, sampler %d, memory %d: no tfrags\n", g_tframe_loc.found, g_tpixel_loc.found, g_ttex_ok,
                    g_gring != nullptr);
        tfrag_free();
        return;
    }
    g_tready = true;
    if (!variant) variants_load(1, g_tsh);  // (its pixel shader's other builds, Gx2Perf; not for another build of the shaders)
    if (!variant) fast_load(1, g_tsh);      // (the fast pixel shader's pairs, Gx2Perf::fast)
    if (!variant) fxs_load();               // ((2026-12-26) the effects' own pairs, RAC1_WIIU_FX_PS)
    if (!variant) tvx_load();               // ((2026-10-30) the tfrags' vertex shader's pairs, RAC1_WIIU_TFRAG_VS)
    gx2_ps_early_z(g_tsh.pixelShader, "mrp_tfrag");
    for (int k = 1; k < 4; ++k) gx2_ps_early_z(g_ps[1][k], "mrp_tfrag (another build)");
    std::printf("[wiiu] mrp_world_gx2: tfrag up (%s; blocks: frame %u pixel %u bytes; geometry ring %u KB)\n", variant ? gsh_env : "shaders/mrp_tfrag.gsh", g_tframe_loc.size,
                g_tpixel_loc.size, kGeoRingBytes / 1024);
}

// ((2026-10-30) RAC1_WIIU_TFRAG_VS, on by default) the tfrags' programs in the vertex shader (src/game/render/mrp_tfrag_gpu_vs.inc,
// shaders/mrp_tfrag_vs.vert): its pairs with the fast pixel shader ([0] shaders/mrp_tfrag_vs_fast.gsh, [1] _noat: without the alpha
// test), their fetch shader (one u32 a triangle corner, aCorner), the block (TfragVs) and the vertex textures - the level's images and
// plans' tables (RGBA32UI, 4096 texels a row), its lit colours (R32UI, 1024 a row) -, made at the level's first frame. The pixel side
// is the tfrags' fast pairs': its block and sampler where mrp_tfrag.gsh's are (the pairs refused otherwise)
struct TfragVsGx2 {
    // ((2026-10-31) [2], [3]: the RAC1_TVS_ONE_SET builds, shaders/mrp_tfrag_vs1_fast[_noat].gsh - the frames of one view set; `one` this
    // frame's: 2 or 0, added to the pair's index). ((2026-12-26) [4], [5]: RAC1_WIIU_PACKED bit 2, the one-set builds with the packed pixel
    // shader, shaders/mrp_tfrag_vs1_s[_noat].gsh - `one` 4: the frames of one view set whose runs are all packed_ok)
    bool on = false, ok[6] = {};
    WHBGfxShaderGroup sh[6]{};
    int one = 0;
    uint64_t one_frames = 0;
    GX2FetchShader fetch{};
    void* fetch_prog = nullptr;
    BlockLoc blk;
    uint32_t loc_img = 0, loc_plan = 0, loc_col = 0;
    GX2Texture img{}, plan{}, col{};
    uint64_t gen = 0;
    size_t col_words = 0;
    uint64_t frames = 0, corners = 0, verts = 0, block_bytes = 0;  // (the log's; verts: the attribute words - the corners when not indexed)
    double ms = 0.0;
} g_tvx;
constexpr uint32_t kTvsImgLog2 = 12, kTvsColLog2 = 10;
bool tvx_on() { return g_tvx.on; }
void tvx_tex_free(GX2Texture& t) {
    mem_free(t.surface.image);
    t = GX2Texture{};
}
void tvx_free() {
    for (int k = 0; k < 6; ++k) {
        if (g_tvx.ok[k]) WHBGfxFreeShaderGroup(&g_tvx.sh[k]);
        g_tvx.sh[k] = WHBGfxShaderGroup{};
        g_tvx.ok[k] = false;
    }
    mem_free(g_tvx.fetch_prog);
    tvx_tex_free(g_tvx.img);
    tvx_tex_free(g_tvx.plan);
    tvx_tex_free(g_tvx.col);
    g_tvx = TfragVsGx2{};
}
// orig: (host) the pairs, after the tfrags' own shaders (tfrag_init): refused when a block, sampler or attribute is missing, or the pixel
// shader's block / sampler are not where mrp_tfrag.gsh's are (the tfrags' pixel block and texture bound at those)
void tvx_load() {
    const char* e = std::getenv("RAC1_WIIU_TFRAG_VS");
    if (e != nullptr && std::atoi(e) == 0) {
        std::printf("[wiiu] mrp_world_gx2: tfrag vertex shader off (RAC1_WIIU_TFRAG_VS=0): the CPU route\n");
        return;
    }
    static const char* const kFile[6] = {"shaders/mrp_tfrag_vs_fast.gsh", "shaders/mrp_tfrag_vs_fast_noat.gsh", "shaders/mrp_tfrag_vs1_fast.gsh",
                                         "shaders/mrp_tfrag_vs1_fast_noat.gsh", "shaders/mrp_tfrag_vs1_s.gsh", "shaders/mrp_tfrag_vs1_s_noat.gsh"};
    static const bool one_off = std::getenv("RAC1_WIIU_TFRAG_ONESET") != nullptr && std::atoi(std::getenv("RAC1_WIIU_TFRAG_ONESET")) == 0;
    // (testing, RAC1_WIIU_TFRAG_VS_TEST=<name>: the one-set pairs both loaded from shaders/<name>.gsh - a timing experiment's build)
    static const char* const test = std::getenv("RAC1_WIIU_TFRAG_VS_TEST");
    static char test_path[96];
    for (int k = 0; k < 6; ++k) {
        if (k >= 2 && (one_off || !g_tvx.ok[0])) break;
        if (k >= 4 && ((gx2_packed() & 2) == 0 || test != nullptr)) break;  // ((2026-12-26) RAC1_WIIU_PACKED)
        const char* file = kFile[k];
        if (k >= 2 && test != nullptr) {
            std::snprintf(test_path, sizeof test_path, "shaders/%s.gsh", test);
            file = test_path;
        }
        std::vector<uint8_t> gsh;
        if (std::FILE* f = std::fopen(file, "rb")) {
            std::fseek(f, 0, SEEK_END);
            gsh.resize(static_cast<size_t>(std::ftell(f)));
            std::fseek(f, 0, SEEK_SET);
            if (std::fread(gsh.data(), 1, gsh.size(), f) != gsh.size()) gsh.clear();
            std::fclose(f);
        }
        WHBGfxShaderGroup& g = g_tvx.sh[k];
        if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&g, 0, gsh.data())) {
            std::printf("[wiiu] mrp_world_gx2: %s not loaded\n", file);
            g = WHBGfxShaderGroup{};
            continue;
        }
        const GX2VertexShader* vs = g.vertexShader;
        const GX2PixelShader* ps = g.pixelShader;
        bool blk = false, img = false, plan = false, col = false, attr = false, pblk = false, ptex = false;
        // (the pairs after the first: their block and samplers where the first's are)
        for (uint32_t i = 0; i < vs->uniformBlockCount; ++i)
            if (std::strcmp(vs->uniformBlocks[i].name, "TfragVs") == 0) {
                if (k == 0) {
                    g_tvx.blk.loc = vs->uniformBlocks[i].offset;
                    g_tvx.blk.size = vs->uniformBlocks[i].size;
                    g_tvx.blk.found = true;
                }
                blk = vs->uniformBlocks[i].offset == g_tvx.blk.loc;
            }
        for (uint32_t i = 0; i < vs->samplerVarCount; ++i) {
            const char* n = vs->samplerVars[i].name;
            const uint32_t l = vs->samplerVars[i].location;
            if (std::strcmp(n, "uImg") == 0) img = k == 0 || l == g_tvx.loc_img;
            if (k == 0 && std::strcmp(n, "uImg") == 0) g_tvx.loc_img = l;
            if (std::strcmp(n, "uPlan") == 0) plan = k == 0 || l == g_tvx.loc_plan;
            if (k == 0 && std::strcmp(n, "uPlan") == 0) g_tvx.loc_plan = l;
            if (std::strcmp(n, "uTCol") == 0) col = k == 0 || l == g_tvx.loc_col;
            if (k == 0 && std::strcmp(n, "uTCol") == 0) g_tvx.loc_col = l;
        }
        for (uint32_t i = 0; i < vs->attribVarCount; ++i)
            if (std::strcmp(vs->attribVars[i].name, "aCorner") == 0) attr = true;
        for (uint32_t i = 0; i < ps->uniformBlockCount; ++i)
            if (std::strcmp(ps->uniformBlocks[i].name, "WorldPixel") == 0) pblk = ps->uniformBlocks[i].offset == g_tpixel_loc.loc;
        for (uint32_t i = 0; i < ps->samplerVarCount; ++i)
            if (std::strcmp(ps->samplerVars[i].name, "uTex") == 0) ptex = ps->samplerVars[i].location == g_ttex_loc;
        if (!blk || !img || !plan || !col || !attr || !pblk || !ptex) {
            std::printf("[wiiu] mrp_world_gx2: %s refused: block %d, samplers %d %d %d, attribute %d, pixel block %d / sampler %d where mrp_tfrag.gsh's are\n", file, blk,
                        img, plan, col, attr, pblk, ptex);
            WHBGfxFreeShaderGroup(&g);
            g = WHBGfxShaderGroup{};
            continue;
        }
        g_tvx.ok[k] = true;
        gx2_ps_early_z(ps, file);
        std::printf("[wiiu] mrp_world_gx2: %s up (block %u at %u; samplers %u %u %u)\n", file, g_tvx.blk.size, g_tvx.blk.loc, g_tvx.loc_img, g_tvx.loc_plan, g_tvx.loc_col);
    }
    if (!g_tvx.ok[0]) {
        tvx_free();
        return;
    }
    // the fetch shader: aCorner, a big-endian u32 (8_IN_32), the pairs' (the same source: its location checked in both)
    const GX2VertexShader* vs = g_tvx.sh[0].vertexShader;
    uint32_t loc = 0;
    for (uint32_t i = 0; i < vs->attribVarCount; ++i)
        if (std::strcmp(vs->attribVars[i].name, "aCorner") == 0) loc = vs->attribVars[i].location;
    for (int k = 1; k < 6; ++k) {
        if (!g_tvx.ok[k]) continue;
        const GX2VertexShader* v1 = g_tvx.sh[k].vertexShader;
        for (uint32_t i = 0; i < v1->attribVarCount; ++i)
            if (std::strcmp(v1->attribVars[i].name, "aCorner") == 0 && v1->attribVars[i].location != loc) {
                std::printf("[wiiu] mrp_world_gx2: %s: aCorner elsewhere: not used\n", k == 1 ? "shaders/mrp_tfrag_vs_fast_noat.gsh" : "a one-set pair");
                WHBGfxFreeShaderGroup(&g_tvx.sh[k]);
                g_tvx.sh[k] = WHBGfxShaderGroup{};
                g_tvx.ok[k] = false;
            }
    }
    if (g_tvx.ok[2] != g_tvx.ok[3] && g_tvx.ok[1]) {  // (the one-set builds as a whole or not at all, when the first two are both up)
        for (int k = 2; k < 4; ++k) {
            if (g_tvx.ok[k]) WHBGfxFreeShaderGroup(&g_tvx.sh[k]);
            g_tvx.sh[k] = WHBGfxShaderGroup{};
            g_tvx.ok[k] = false;
        }
    }
    if ((gx2_packed() & 2) != 0) std::printf("[wiiu] mrp_world_gx2: the terrain's packed pairs %s (RAC1_WIIU_PACKED)\n", g_tvx.ok[2] && g_tvx.ok[4] ? "on" : "NOT loaded");
    GX2AttribStream st{};
    st.location = loc;
    st.buffer = 0;
    st.offset = 0;
    st.format = static_cast<GX2AttribFormat>(GX2_ATTRIB_FLAG_INTEGER | GX2_ATTRIB_TYPE_32);
    st.type = GX2_ATTRIB_INDEX_PER_VERTEX;
    st.aluDivisor = 0;
    st.mask = GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
    st.endianSwap = GX2_ENDIAN_SWAP_8_IN_32;
    const uint32_t size = GX2CalcFetchShaderSizeEx(1, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    g_tvx.fetch_prog = mem_alloc(size, GX2_SHADER_PROGRAM_ALIGNMENT);
    if (g_tvx.fetch_prog == nullptr) {
        tvx_free();
        return;
    }
    GX2InitFetchShaderEx(&g_tvx.fetch, static_cast<uint8_t*>(g_tvx.fetch_prog), 1, &st, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, g_tvx.fetch_prog, size);
    g_tvx.on = true;
}
// orig: (host) ((2026-12-26) RAC1_WIIU_PACKED bit 2) whether every run of a frame's block (mrp_world_wiiu.inc kTvs*: the header, the view
// sets, the draws, then the runs - (texture word, layer, draw_flags, FOGCOL)) is one the packed pixel shader draws
bool tvx_packed_ok(const std::vector<uint32_t>& B) {
    const size_t texels = B.size() / 4;
    if (texels == 0) return false;
    constexpr size_t kDraw = 3;  // (kTvsDrawTexels)
    size_t run0 = texels;        // (the runs' first texel: the least of the draws' first runs - the draws end where the runs begin)
    for (size_t t = B[0]; t + kDraw <= run0; t += kDraw) run0 = std::min<size_t>(run0, B[4 * t + 3]);
    for (size_t t = run0; t < texels; ++t)
        if (!mrpwm::packed_ok(B[4 * t], B[4 * t + 2])) return false;
    return true;
}
// orig: (host) a vertex texture of `texels` texels of `comps` u32 each (RGBA32UI 4 / R32UI 1), 1 << `log2w` a row, linear; its words
// written byte-swapped from `data` (the GPU reads little-endian words; RAC1_WIIU_CEMU=1: Cemu 2.6 turns an RGBA32UI's over itself, so
// they are left as they are for its pictures). false: no memory
bool tvx_tex_make(GX2Texture& t, uint32_t comps, uint32_t log2w, const uint32_t* data, size_t texels) {
    tvx_tex_free(t);
    GX2Surface& s = t.surface;
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    s.width = 1u << log2w;
    s.height = static_cast<uint32_t>(std::max<size_t>(1, (texels + s.width - 1) >> log2w));
    s.depth = 1;
    s.mipLevels = 1;
    s.format = comps == 4 ? GX2_SURFACE_FORMAT_UINT_R32_G32_B32_A32 : GX2_SURFACE_FORMAT_UINT_R32;
    s.aa = GX2_AA_MODE1X;
    s.use = GX2_SURFACE_USE_TEXTURE;
    s.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    t.viewNumMips = 1;
    t.viewNumSlices = 1;
    t.compMap = comps == 4 ? GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A) : GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
    GX2CalcSurfaceSizeAndAlignment(&s);
    GX2InitTextureRegs(&t);
    s.image = mem_alloc(s.imageSize, s.alignment);
    if (s.image == nullptr) return false;
    std::memset(s.image, 0, s.imageSize);
    static const bool cemu = std::getenv("RAC1_WIIU_CEMU") != nullptr && std::atoi(std::getenv("RAC1_WIIU_CEMU")) != 0;
    auto* dst = static_cast<uint32_t*>(s.image);
    const uint32_t w = s.width;
    for (size_t i = 0; i < texels; ++i) {
        uint32_t* o = dst + ((i >> log2w) * s.pitch + (i & (w - 1))) * comps;
        for (uint32_t c = 0; c < comps; ++c) o[c] = cemu && comps == 4 ? data[i * comps + c] : __builtin_bswap32(data[i * comps + c]);
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s.image, s.imageSize);
    return true;
}
// orig: (host) the level's tables (a new generation: the textures made again, the plans' host copy dropped after) and the lit colours'
// changes into their textures; false: the vertex shader cannot draw this frame (no tables, no memory)
bool tvx_sync() {
    mrpwb::TfragVsView v;
    if (!g_tvx.on || !mrpwb::tfrag_vs_view(v)) return false;
    if (v.generation != g_tvx.gen) {
        GX2DrawDone();  // (a level's first frame: the textures the frames before drew with freed)
        g_tvx.gen = 0;
        g_tvx.col_words = 0;
        if (v.plans->empty() || !tvx_tex_make(g_tvx.img, 4, kTvsImgLog2, v.images->data()->data(), v.images->size()) ||
            !tvx_tex_make(g_tvx.plan, 4, kTvsImgLog2, v.plans->data()->data(), v.plans->size())) {
            std::printf("[wiiu] mrp_world_gx2: tfrag vertex shader: the level's tables not made (%zu / %zu texels): the CPU route from the next frame on\n",
                        v.images->size(), v.plans->size());
            tvx_tex_free(g_tvx.img);
            tvx_tex_free(g_tvx.plan);
            g_tvx.on = false;  // (mrp_world_gx2_tfrag_vs_ready false: the prepare makes the CPU route's vertices again)
            return false;
        }
        std::printf("[wiiu] mrp_world_gx2: tfrag vertex shader: level tables %zu + %zu texels (%u + %u KB)\n", v.images->size(), v.plans->size(),
                    g_tvx.img.surface.imageSize / 1024, g_tvx.plan.surface.imageSize / 1024);
        mrpwb::tfrag_vs_tables_taken();
        g_tvx.gen = v.generation;
    }
    const std::vector<uint32_t>& m = *v.colours;
    // ((2026-11-01) RAC1_WIIU_FRAMES_IN_FLIGHT=2: the frame before may still read the colours' texture - made again or written in place)
    if (g_tvx.col.surface.image != nullptr && (v.colours_all || m.size() != g_tvx.col_words || !v.colours_dirty->empty())) gx2_wait_frame_before();
    if (v.colours_all || m.size() != g_tvx.col_words || g_tvx.col.surface.image == nullptr) {
        if (!tvx_tex_make(g_tvx.col, 1, kTvsColLog2, m.data(), m.size())) {
            std::printf("[wiiu] mrp_world_gx2: tfrag vertex shader: no memory for the colours' texture: the CPU route from the next frame on\n");
            g_tvx.on = false;
            return false;
        }
        g_tvx.col_words = m.size();
    } else if (!v.colours_dirty->empty()) {
        GX2Surface& s = g_tvx.col.surface;
        auto* dst = static_cast<uint32_t*>(s.image);
        for (const auto& [first, n] : *v.colours_dirty)
            for (uint32_t i = first; i < first + n && i < m.size(); ++i) dst[static_cast<size_t>(i >> kTvsColLog2) * s.pitch + (i & ((1u << kTvsColLog2) - 1))] = __builtin_bswap32(m[i]);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s.image, s.imageSize);
    }
    mrpwb::tfrag_vs_colours_taken();
    return true;
}

// the sky's textures: per bucket a frame's build made (mrpwb::built_bucket - the sky asset's, decoded at their first use), a 1 x 1 layer
// array of one level, linear (written by the CPU in place: one texture a few times a level, no GPU copy), made at the bucket's first draw;
// all dropped when the level changes
struct SkyTextures {
    std::vector<pack::Image> owners;
    uint64_t loads = ~0ull;
    std::vector<GX2Texture> tex;
    std::vector<uint8_t> tried;
    size_t made = 0, bytes = 0;
} g_stex;
void sky_tex_free() {
    for (size_t i = 0; i < g_stex.tex.size(); ++i)
        if (i >= g_stex.owners.size() || !g_stex.owners[i]) tex_free_one(g_stex.tex[i]);
    g_stex = SkyTextures{};
}
// ((2026-11-01) RAC1_WIIU_SKY_TILED, default 0: no faster on the console - the shells' textures are magnified) the sky's textures tiled
// as GX2 chooses: made linear, then copied by the GPU (GX2CopySurface) into a tiled one - the same texels, sampled through the texture
// cache's 2D tiles instead of rows. Only where the caller may change the GPU's state (sky_textures_tile, before a sky call sets its own);
// a texture asked for elsewhere first stays linear.
// ((2026-11-01, the GPU's pixels) RAC1_WIIU_SKY_OPAQUE, default 0 (measured better, the shots to compare): a sky batch whose every pixel
// is the source alone under its blending - ALPHA_1 0x44 ((Cs - Cd) As + Cd), no texture (TME off) and every vertex's alpha 0x80 and up:
// As 1 - drawn with the blending off, the ROPs not reading the colour behind (the same values: Cs 1 + Cd 0). RAC1_WIIU_SKY_NOTEX, default
// 1 since 2026-10-31 (the shots the same): an untextured host shell drawn by the fast pair built RAC1_NO_TEX (shaders/mrp_sky_host_fast_noat_notex.gsh:
// mrp_world_fast.frag without its texture's sample - t' = ta, what t tm + ta is with tm 0)
bool sky_opaque_on() {
    static const bool on = std::getenv("RAC1_WIIU_SKY_OPAQUE") != nullptr && std::atoi(std::getenv("RAC1_WIIU_SKY_OPAQUE")) != 0;
    return on;
}
bool sky_notex_on() {
    static const bool on = std::getenv("RAC1_WIIU_SKY_NOTEX") == nullptr || std::atoi(std::getenv("RAC1_WIIU_SKY_NOTEX")) != 0;
    return on;
}
// ((2026-11-01) RAC1_WIIU_SKY_ATMODE, default 1 since 2026-10-31 (measured better, the shots the same): a sky batch keyed with the alpha test
// (Batch::ate) whose draws all have the test's mode off (draw_flags bit 3: ATE with AFAIL FB_ONLY and no depth write - every pixel written
// whatever its alpha: the shader never discards) drawn by the build without the alpha test - the same pixels, no discard, fewer ALU groups.
// RAC1_WIIU_SKY_KILL0 (default 0, testing - no faster: the shells are not bound by their blending): a textured host shell without the
// alpha test blended as (Cs - Cd) As + Cd or Cs As + Cd drawn by the pair discarding the pixels of alpha 0 (mrp_world_fast.frag
// RAC1_KILL_ZERO: the colour the same; the colour buffer's alpha there left as it was instead of 0)
bool sky_atmode_on() {
    static const bool on = std::getenv("RAC1_WIIU_SKY_ATMODE") == nullptr || std::atoi(std::getenv("RAC1_WIIU_SKY_ATMODE")) != 0;
    return on;
}
// ((2026-11-01) RAC1_WIIU_SKY_UTERMS, default 1 since 2026-10-31 (the sky 3.57 -> 2.49 ms on Veldin open, the shots the same): a host shell drawn by the fast pairs
// without the alpha test takes its draw's terms (what mrp_world_fast.glsl's fast_terms makes per vertex from the texture word, the layer
// and draw_flags - the same for the whole draw) from a block (SkyTerms, written by fast_terms_cpu: the same values) instead of five flat
// inputs - the pixel's inputs 9 -> 4 (on Latte the pixels' rate follows their inputs' count: PERFORMANCE.md)
bool sky_uterms_on() {
    static const bool on = std::getenv("RAC1_WIIU_SKY_UTERMS") == nullptr || std::atoi(std::getenv("RAC1_WIIU_SKY_UTERMS")) != 0;
    return on;
}
// orig: (host) mrp_world_fast.glsl's fast_terms for a draw's texture word `w`, layer and draw_flags `fl`: vLod, vFnA, vFnB, vAt, vSel in
// that order (std140 vec4s) - the same float values (every one a small integer, an integer / 16 + 0.5, or a constant)
struct alignas(16) SkyTermsBlock {
    float v[5][4];
};
SkyTermsBlock fast_terms_cpu(uint32_t w, uint32_t layer, uint32_t fl) {
    SkyTermsBlock t{};
    const int mips = static_cast<int>((w >> 22) & 7u) + 1;
    const int mxl = static_cast<int>((w >> 4) & 7u), lcm = static_cast<int>((w >> 7) & 1u), L = static_cast<int>((w >> 8) & 3u);
    const float K = static_cast<float>(static_cast<int32_t>((w >> 10) << 20) >> 20) / 16.0f;
    const float lod[4] = {lcm != 0 ? 0.0f : static_cast<float>(1 << L), K + 0.5f, static_cast<float>(std::min(mxl, mips - 1)) + 0.5f, static_cast<float>(layer)};
    const float k2 = 255.0f / 128.0f;
    const uint32_t tfx = (w >> 1) & 3u, tcc = (w >> 3) & 1u;
    float a[3] = {0.0f, 0.0f, 1.0f}, rgb[3];
    float tm = (w & 1u) != 0u ? 0.0f : 1.0f, ta = (w & 1u) != 0u ? 128.0f / 255.0f : 0.0f;
    auto set3 = [](float* d, float x, float y, float z) { d[0] = x, d[1] = y, d[2] = z; };
    if ((fl & 1u) == 0u) {
        set3(rgb, 0.0f, 1.0f, 0.0f);
        tm = 0.0f;
        ta = 1.0f;
    } else if (tfx == 0u) {
        set3(rgb, 0.0f, k2, 0.0f);
        if (tcc != 0u) set3(a, 0.0f, k2, 0.0f);
    } else if (tfx == 1u) {
        set3(rgb, 1.0f, 0.0f, 0.0f);
        if (tcc != 0u) set3(a, 1.0f, 0.0f, 0.0f);
    } else if (tfx == 2u) {
        set3(rgb, 0.0f, k2, 1.0f);
        if (tcc != 0u) set3(a, 1.0f, 0.0f, 1.0f);
    } else {
        set3(rgb, 0.0f, k2, 1.0f);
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
    const float sel[4] = {static_cast<float>((fl >> 1) & 1u), static_cast<float>((fl >> 3) & 1u), static_cast<float>((fl >> 16) & 15u), 0.0f};
    std::memcpy(t.v[0], lod, sizeof lod);
    const float fa[4] = {rgb[0], rgb[1], rgb[2], tm}, fb[4] = {a[0], a[1], a[2], ta};
    std::memcpy(t.v[1], fa, sizeof fa);
    std::memcpy(t.v[2], fb, sizeof fb);
    std::memcpy(t.v[3], at, sizeof at);
    std::memcpy(t.v[4], sel, sizeof sel);
    return t;
}
bool sky_kill0_on() {
    static const bool on = std::getenv("RAC1_WIIU_SKY_KILL0") != nullptr && std::atoi(std::getenv("RAC1_WIIU_SKY_KILL0")) != 0;
    return on;
}
bool sky_tiled_on() {
    static const bool on = std::getenv("RAC1_WIIU_SKY_TILED") != nullptr && std::atoi(std::getenv("RAC1_WIIU_SKY_TILED")) != 0;
    return on;
}
// the texture of a sky batch's bucket (the white one: none, or not made); `tile`: may be made tiled (the GPU's state changed: the caller
// sets its context again)
const GX2Texture* sky_texture(const mrpwb::LevelView& L, int bucket, bool tile = false) {
    if (g_stex.loads != L.loads) {
        GX2DrawDone();  // (the old level's may still be sampled)
        sky_tex_free();
        g_stex.loads = L.loads;
    }
    if (bucket < 0) return &g_white;
    const size_t b = static_cast<size_t>(bucket);
    if (b >= g_stex.tex.size()) {
        g_stex.tex.resize(b + 1);
        g_stex.tried.resize(b + 1, 0);
    }
    GX2Texture& t = g_stex.tex[b];
    if (t.surface.image != nullptr) return &t;
    if (g_stex.tried[b] != 0) return &g_white;
    g_stex.tried[b] = 1;
    if (auto image = mrpwb::packed(b)) {
        t = image->bind();
        g_stex.owners.resize(g_stex.tex.size());
        g_stex.owners[b] = std::move(image);
        return &t;
    }
    uint32_t w = 0, h = 0;
    const std::vector<uint32_t>* px = nullptr;
    if (!mrpwb::built_bucket(b, w, h, px) || px == nullptr) {
        std::printf("[wiiu] mrp_world_gx2: sky: bucket %d has no texels: drawn white\n", bucket);
        return &g_white;
    }
    // ((2026-12-26) a world GIF stream's texture has its small levels too (vram_texture: the shrub far variants', seen from afar): the linear
    // surface's levels, each at its own pitch - its width up to a power of two, to the linear surfaces' 64 texels)
    const std::vector<std::vector<uint32_t>>* below = mrpwb::built_bucket_below(b);
    const uint32_t levels = below != nullptr ? 1u + static_cast<uint32_t>(below->size()) : 1u;
    if (!tex_make(t, w, h, 1, levels, GX2_TILE_MODE_LINEAR_ALIGNED)) {
        tex_free_one(t);
        std::printf("[wiiu] mrp_world_gx2: sky: no memory for a %u x %u texture\n", w, h);
        return &g_white;
    }
    auto* dst = static_cast<uint32_t*>(t.surface.image);
    for (uint32_t y = 0; y < h; ++y) std::memcpy(dst + static_cast<size_t>(y) * t.surface.pitch, px->data() + static_cast<size_t>(y) * w, w * 4u);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, t.surface.image, t.surface.imageSize);
    if (levels > 1 && t.surface.mipmaps != nullptr) {
        for (uint32_t l = 1; l < levels; ++l) {
            const uint32_t lw = std::max(1u, w >> l), lh = std::max(1u, h >> l), pitch = (std::bit_ceil(lw) + 63u) & ~63u;
            const uint32_t at = l == 1 ? 0u : t.surface.mipLevelOffset[l - 1];
            const std::vector<uint32_t>& lp = (*below)[l - 1];
            if (lp.size() < static_cast<size_t>(lw) * lh || at + (static_cast<size_t>(lh - 1) * pitch + lw) * 4u > t.surface.mipmapSize) {
                std::printf("[wiiu] mrp_world_gx2: sky: bucket %d level %u outside its surface\n", bucket, l);
                break;
            }
            auto* ld = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(t.surface.mipmaps) + at);
            for (uint32_t y = 0; y < lh; ++y) std::memcpy(ld + static_cast<size_t>(y) * pitch, lp.data() + static_cast<size_t>(y) * lw, lw * 4u);
        }
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, t.surface.mipmaps, t.surface.mipmapSize);
    }
    bool tiled = false;
    if (tile && levels == 1 && sky_tiled_on()) {  // (RAC1_WIIU_SKY_TILED: the linear one copied into a tiled one by the GPU, then freed)
        GX2Texture tt;
        if (tex_make(tt, w, h, 1, 1, GX2_TILE_MODE_DEFAULT)) {
            GX2CopySurface(&t.surface, 0, 0, &tt.surface, 0, 0);
            GX2DrawDone();
            tex_free_one(t);
            t = tt;
            GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, t.surface.image, t.surface.imageSize);
            tiled = true;
        } else {
            tex_free_one(tt);
        }
    }
    ++g_stex.made;
    g_stex.bytes += t.surface.imageSize;
    std::printf("[wiiu] mrp_world_gx2: sky: level %d bucket %d: a %u x %u texture of %u levels, %s (%zu made, %zu KB)\n", L.id, bucket, w, h, levels,
                tiled ? "tiled" : "linear", g_stex.made, g_stex.bytes / 1024);
    return &t;
}
// (RAC1_WIIU_SKY_TILED) the textures of the frame's sky batches made before a sky call sets its state: true when one was made (the GPU's
// state changed)
bool sky_textures_tile(const mrpwb::FrameView& F, const mrpwb::LevelView& L) {
    if (!sky_tiled_on()) return false;
    bool made = false;
    for (const mrpwb::Batch& b : *F.batches) {
        if (!b.sky || b.gpu || b.tfrag || b.key.bucket < 0) continue;
        const size_t k = static_cast<size_t>(b.key.bucket);
        if (g_stex.loads == L.loads && k < g_stex.tex.size() && (g_stex.tex[k].surface.image != nullptr || g_stex.tried[k] != 0)) continue;
        sky_texture(L, b.key.bucket, true);
        made = true;
    }
    return made;
}

// the CPU path's indices copied to the ring. (testing, RAC1_WIIU_CEMU=1: Cemu 2.6 on Vulkan takes a flat value from a triangle's first
// vertex, the console from its last, the one that has the triangle's texture and state: the last put first, the winding the same)
void cpu_indices(uint32_t* dst, const uint32_t* src, size_t n) {
    static const bool cemu = std::getenv("RAC1_WIIU_CEMU") != nullptr && std::atoi(std::getenv("RAC1_WIIU_CEMU")) != 0;
    if (!cemu) {
        std::memcpy(dst, src, n * sizeof(uint32_t));
        return;
    }
    for (size_t i = 0; i + 3 <= n; i += 3) {
        dst[i] = src[i + 2];
        dst[i + 1] = src[i];
        dst[i + 2] = src[i + 1];
    }
}
// the sky's data a frame's first call wrote (its vertices / indices in the sky's ring, its frame block in the blocks' ring), reused by the
// frame's next call while the frame and both rings' wraps are the same
struct SkyCache {
    uint64_t serial = ~0ull, swraps = ~0ull, wraps = ~0ull;
    void* vb = nullptr;
    void* ib = nullptr;
    uint32_t nverts = 0, nidx = 0;
    void* frame = nullptr;
} g_scache;
// (the log per 120 calls) GX2 draws, triangles, batches, batches not drawn (their depth test fails at the far plane), frames; the CPU's
// time: the capture and build (the frame's, mrpwb::FrameView::sky_ms), this backend's calls
uint64_t g_scalls = 0, g_sdraws = 0, g_stris = 0, g_sbatches = 0, g_snever = 0, g_sframes = 0, g_srefused = 0, g_slast_serial = ~0ull;
uint64_t g_shost_draws = 0;  // ((2026-10-28) of g_sdraws, the host sky's shells')
double g_sprep_ms = 0.0, g_scpu_ms = 0.0;

// ((2026-10-28) the host sky) the model's corners (mrpwb::FrameView::sky_host_verts: mrpwb::GpuV, written by the PPC as the CPU path's)
// in MEM2, copied once a model (a level); a draw's flat values (its triangles' closing corners: the texture word, layer, draw_flags,
// FOGCOL) and fog (every corner) written into its run when they differ from what the run holds - its first frame, or a GS state that
// changed since (none on Veldin: the same every frame)
struct SkyHostGpu {
    uint64_t serial = 0;
    void* vb = nullptr;
    uint32_t n = 0;
    uint64_t rebakes = 0;
} g_shost;
void sky_host_free() {
    mem_free(g_shost.vb);
    g_shost = SkyHostGpu{};
}
bool sky_host_vb(const mrpwb::FrameView& F) {
    if (F.sky_host_verts == nullptr || F.sky_host_verts->empty()) return false;
    if (g_shost.vb != nullptr && g_shost.serial == F.sky_host_serial) return true;
    if (g_shost.vb != nullptr) GX2DrawDone();  // (the old model's may still be read)
    sky_host_free();
    const uint32_t n = static_cast<uint32_t>(F.sky_host_verts->size());
    void* vb = mem_alloc(n * static_cast<uint32_t>(sizeof(mrpwb::GpuV)), GX2_VERTEX_BUFFER_ALIGNMENT);
    if (vb == nullptr) {
        std::printf("[wiiu] mrp_world_gx2: sky host: no memory for %u corners\n", n);
        return false;
    }
    std::memcpy(vb, F.sky_host_verts->data(), n * sizeof(mrpwb::GpuV));
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, vb, n * static_cast<uint32_t>(sizeof(mrpwb::GpuV)));
    g_shost.vb = vb;
    g_shost.n = n;
    g_shost.serial = F.sky_host_serial;
    std::printf("[wiiu] mrp_world_gx2: sky host: model %llu, %u corners (%u KB) in MEM2\n", static_cast<unsigned long long>(F.sky_host_serial), n,
                n * static_cast<uint32_t>(sizeof(mrpwb::GpuV)) / 1024);
    return true;
}
// a draw's flat values and fog into its run (the CPU's copy is the GPU's: MEM2, invalidated after)
void sky_host_bake(const mrpwb::SkyHostDraw& d) {
    if (d.count < 3 || static_cast<uint64_t>(d.first) + d.count > g_shost.n) return;
    auto* v = static_cast<mrpwb::GpuV*>(g_shost.vb) + d.first;
    const mrpwb::GpuV& c = v[2];
    if (c.word == d.word && c.layer == d.layer && c.state[0] == d.state[0] && c.state[1] == d.state[1] && v[0].fog == d.fog) return;
    gx2_wait_frame_before();  // ((2026-11-01) two frames in flight: the frame before may still draw the run's old values)
    for (uint32_t i = 0; i < d.count; ++i) {
        v[i].word = d.word;
        v[i].layer = d.layer;
        v[i].state[0] = d.state[0];
        v[i].state[1] = d.state[1];
        v[i].fog = d.fog;
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, v, d.count * static_cast<uint32_t>(sizeof(mrpwb::GpuV)));
    ++g_shost.rebakes;
}

// orig: (host) the sky's shaders, fetch shaders, ring and textures freed (the GPU done with them: the caller waited)
void sky_free() {
    for (int k = 0; k < 8; ++k) {
        if (g_hok[k]) WHBGfxFreeShaderGroup(&g_hsh[k]);
        g_hsh[k] = WHBGfxShaderGroup{};
        g_hok[k] = false;
    }
    sky_host_free();
    for (int k = 0; k < 2; ++k) {
        mem_free(g_sfetch_prog[k]);
        g_sfetch[k] = GX2FetchShader{};
    }
    if (g_sring != nullptr) MEMFreeToDefaultHeap(g_sring);
    g_sring = nullptr;
    sky_tex_free();
    if (g_sps_noat != nullptr) WHBGfxFreeShaderGroup(&g_sshv_noat);
    g_sshv_noat = WHBGfxShaderGroup{};
    g_sps_noat = nullptr;
    fast_free(2);
    if (g_ssh.vertexShader != nullptr || g_ssh.pixelShader != nullptr) WHBGfxFreeShaderGroup(&g_ssh);
    g_ssh = WHBGfxShaderGroup{};
    g_scache = SkyCache{};
    g_sready = false;
}

// orig: (host) the sky's shaders (shaders/mrp_sky.gsh, or RAC1_WIIU_SKY_GSH's) and its ring; the sky on at the start unless
// RAC1_WIIU_SKY=0 (the debug menu's "Sky" turns it on and off: the shaders loaded either way). (2026-10-28: on - seen right on the console
// by Daino; its capture costs ~2-3 ms a host frame there, the game's sky pass more: a cheaper sky from the decoded asset is to do)
void sky_init() {
    const char* on = std::getenv("RAC1_WIIU_SKY");
    g_wiiu_sky = on == nullptr || on[0] == 0 || std::atoi(on) != 0;
    std::vector<uint8_t> gsh;
    const char* gsh_env = std::getenv("RAC1_WIIU_SKY_GSH");
    const bool variant = gsh_env != nullptr && gsh_env[0] != 0;
    if (std::FILE* f = std::fopen(variant ? gsh_env : "shaders/mrp_sky.gsh", "rb")) {
        std::fseek(f, 0, SEEK_END);
        gsh.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(gsh.data(), 1, gsh.size(), f) != gsh.size()) gsh.clear();
        std::fclose(f);
    }
    if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&g_ssh, 0, gsh.data())) {
        std::printf("[wiiu] mrp_world_gx2: shaders/mrp_sky.gsh not loaded: no sky\n");
        g_ssh = WHBGfxShaderGroup{};
        return;
    }
    const GX2VertexShader* vs = g_ssh.vertexShader;
    if (!gpuv_fetch(vs, g_sfetch, g_sfetch_prog, "sky")) {
        sky_free();
        return;
    }
    auto find = [](const GX2UniformBlock* blocks, uint32_t nb, const char* name, uint32_t min_size, BlockLoc& out) {
        for (uint32_t i = 0; i < nb; ++i)
            if (std::strcmp(blocks[i].name, name) == 0) {
                out.loc = blocks[i].offset;
                out.size = (std::max(blocks[i].size, min_size) + 15u) & ~15u;
                out.found = true;
            }
    };
    find(vs->uniformBlocks, vs->uniformBlockCount, "SkyFrame", sizeof(TfragFrameBlock), g_sframe_loc);
    const GX2PixelShader* ps = g_ssh.pixelShader;
    find(ps->uniformBlocks, ps->uniformBlockCount, "WorldPixel", sizeof(PixelBlock), g_spixel_loc);
    for (uint32_t i = 0; i < ps->samplerVarCount; ++i)
        if (std::strcmp(ps->samplerVars[i].name, "uTex") == 0) {
            g_stex_loc = ps->samplerVars[i].location;
            g_stex_ok = true;
        }
    g_sring = static_cast<uint8_t*>(mem_alloc(kSkyRingBytes, GX2_VERTEX_BUFFER_ALIGNMENT));
    g_sring_off = 0;
    if (!g_sframe_loc.found || !g_spixel_loc.found || !g_stex_ok || g_sring == nullptr) {
        std::printf("[wiiu] mrp_world_gx2: sky: blocks frame %d pixel %d, sampler %d, memory %d: no sky\n", g_sframe_loc.found, g_spixel_loc.found, g_stex_ok,
                    g_sring != nullptr);
        sky_free();
        return;
    }
    g_sready = true;
    if (!variant) g_sps_noat = gx2_ps_variant("shaders/mrp_sky_noat.gsh", g_ssh, g_sshv_noat);
    if (!variant) fast_load(2, g_ssh);  // (the fast pixel shader's pairs, Gx2Perf::fast)
    {  // ((2026-10-28) the host sky's pairs)
        static const char* const kHost[4] = {"shaders/mrp_sky_host.gsh", "shaders/mrp_sky_host_noat.gsh", "shaders/mrp_sky_host_fast.gsh",
                                             "shaders/mrp_sky_host_fast_noat.gsh"};
        for (int k = 0; k < 4; ++k) {
            g_hok[k] = gx2_pair_variant(kHost[k], g_ssh, g_hsh[k]);
            if (g_hok[k] && k >= 2) gx2_ps_early_z(g_hsh[k].pixelShader, kHost[k]);
        }
        if (g_hok[2] && g_hok[3]) gx2_fix_noat_pair(g_hsh[2], g_hsh[3], kHost[3]);
        if (sky_notex_on()) {  // ((2026-11-01) RAC1_WIIU_SKY_NOTEX: the untextured shells' pair)
            g_hok[4] = gx2_pair_variant("shaders/mrp_sky_host_fast_noat_notex.gsh", g_ssh, g_hsh[4]);
            if (g_hok[4]) gx2_ps_early_z(g_hsh[4].pixelShader, "shaders/mrp_sky_host_fast_noat_notex.gsh");
        }
        if (sky_uterms_on()) {  // ((2026-11-01) RAC1_WIIU_SKY_UTERMS: the shells' pairs with their terms in a block)
            static const char* const kUt[2] = {"shaders/mrp_sky_host_fast_noat_ut.gsh", "shaders/mrp_sky_host_fast_noat_notex_ut.gsh"};
            for (int k = 6; k < 8; ++k) {
                g_hok[k] = gx2_pair_variant(kUt[k - 6], g_ssh, g_hsh[k]);
                bool found = false;
                if (g_hok[k])
                    for (uint32_t i = 0; i < g_hsh[k].pixelShader->uniformBlockCount; ++i)
                        if (std::strcmp(g_hsh[k].pixelShader->uniformBlocks[i].name, "SkyTerms") == 0) {
                            g_hterms_loc[k] = g_hsh[k].pixelShader->uniformBlocks[i].offset;
                            found = true;
                        }
                if (g_hok[k] && !found) {
                    WHBGfxFreeShaderGroup(&g_hsh[k]);
                    g_hsh[k] = WHBGfxShaderGroup{};
                    g_hok[k] = false;
                }
                if (g_hok[k]) gx2_ps_early_z(g_hsh[k].pixelShader, kUt[k - 6]);
            }
        }
        if (sky_kill0_on()) {  // ((2026-11-01) RAC1_WIIU_SKY_KILL0: the textured shells' pair discarding alpha 0)
            g_hok[5] = gx2_pair_variant("shaders/mrp_sky_host_fast_noat_kz.gsh", g_ssh, g_hsh[5]);
            if (g_hok[5]) gx2_ps_early_z(g_hsh[5].pixelShader, "shaders/mrp_sky_host_fast_noat_kz.gsh");
        }
        std::printf("[wiiu] mrp_world_gx2: sky host: shaders %s (RAC1_WIIU_SKY_HOST %s)\n", g_hok[0] ? "loaded" : "NOT loaded: the pass and its capture",
                    mrpw::sky_host_on() ? "on" : "off");
    }
    std::printf("[wiiu] mrp_world_gx2: sky up (%s; blocks: frame %u pixel %u bytes; ring %u KB); %s (RAC1_WIIU_SKY)\n", variant ? gsh_env : "shaders/mrp_sky.gsh",
                g_sframe_loc.size, g_spixel_loc.size, kSkyRingBytes / 1024, g_wiiu_sky ? "drawn" : "off");
}
}  // namespace

// orig: (host) see mrp_world_gx2.h
bool mrp_world_gx2_init() {
    if (g_ready) return true;
    std::vector<uint8_t> gsh;
    // (testing, RAC1_WIIU_WORLD_GSH=<file>: another build of the shaders - a reduced one: the blocks and the samplers it lacks are not bound)
    const char* gsh_env = std::getenv("RAC1_WIIU_WORLD_GSH");
    const bool variant = gsh_env != nullptr && gsh_env[0] != 0;
    if (std::FILE* f = std::fopen(variant ? gsh_env : "shaders/mrp_world.gsh", "rb")) {
        std::fseek(f, 0, SEEK_END);
        gsh.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(gsh.data(), 1, gsh.size(), f) != gsh.size()) gsh.clear();
        std::fclose(f);
    }
    if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&g_sh, 0, gsh.data())) {
        std::printf("[wiiu] mrp_world_gx2: shaders/mrp_world.gsh not loaded\n");
        return false;
    }
    // The template vertex's attributes (mrpwb::TVert, 28 bytes, written by the PPC: big-endian), read as integers (ivec4 / uvec4):
    // the 16-bit ones swapped within each 16 bits (8_IN_16), the 8-bit ones not swapped (byte 0 is X), as mrp_moby_gx2.cpp's
    // (the vertex buffer holds mrpwm::VertR, 32 bytes: the TVert, then its run - a u32, swapped within its 32 bits, 8_IN_32)
    const auto s16x4 = static_cast<GX2AttribFormat>(GX2_ATTRIB_FLAG_SIGNED | GX2_ATTRIB_FLAG_INTEGER | GX2_ATTRIB_TYPE_16_16_16_16);
    const auto u8x4 = GX2_ATTRIB_FORMAT_UINT_8_8_8_8;
    const auto u32x1 = static_cast<GX2AttribFormat>(GX2_ATTRIB_FLAG_INTEGER | GX2_ATTRIB_TYPE_32);
    struct A {
        const char* name;
        uint32_t offset;
        GX2AttribFormat format;
    };
    const A attrs[] = {
        {"aPos", offsetof(mrpwm::VertR, v) + offsetof(mrpwb::TVert, pos), s16x4},
        {"aDelta", offsetof(mrpwm::VertR, v) + offsetof(mrpwb::TVert, delta), s16x4},
        {"aUv", offsetof(mrpwm::VertR, v) + offsetof(mrpwb::TVert, uv), s16x4},
        {"aCol", offsetof(mrpwm::VertR, v) + offsetof(mrpwb::TVert, col), u8x4},
        {"aRun", offsetof(mrpwm::VertR, run), u32x1},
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
        s.mask = a.format == u32x1 ? GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1) : GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W);
        s.endianSwap = a.format == u8x4 ? GX2_ENDIAN_SWAP_NONE : a.format == u32x1 ? GX2_ENDIAN_SWAP_8_IN_32 : GX2_ENDIAN_SWAP_8_IN_16;
    }
    std::printf("[wiiu] mrp_world_gx2: %u attributes:", g_sh.numAttributes);
    for (uint32_t i = 0; i < g_sh.numAttributes; ++i) std::printf(" loc %u off %u fmt %#x", g_sh.attributes[i].location, g_sh.attributes[i].offset, g_sh.attributes[i].format);
    std::printf("\n");
    if (!WHBGfxInitFetchShader(&g_sh)) {
        std::printf("[wiiu] mrp_world_gx2: fetch shader not made\n");
        WHBGfxFreeShaderGroup(&g_sh);
        g_sh = WHBGfxShaderGroup{};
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
    find(vs->uniformBlocks, vs->uniformBlockCount, "WorldFrame", sizeof(FrameBlock), g_frame_loc);
    find(vs->uniformBlocks, vs->uniformBlockCount, "WorldDraw", sizeof(DrawBlock), g_draw_loc);
    const GX2PixelShader* ps = g_sh.pixelShader;
    find(ps->uniformBlocks, ps->uniformBlockCount, "WorldPixel", sizeof(PixelBlock), g_pixel_loc);
    for (uint32_t i = 0; i < ps->samplerVarCount; ++i)
        if (std::strcmp(ps->samplerVars[i].name, "uTex") == 0) {
            g_tex_loc = ps->samplerVars[i].location;
            g_tex_ok = true;
        }
    for (uint32_t i = 0; i < vs->samplerVarCount; ++i) {
        if (std::strcmp(vs->samplerVars[i].name, "uCols") == 0) {
            g_cols_loc = vs->samplerVars[i].location;
            g_cols_ok = true;
        }
        if (std::strcmp(vs->samplerVars[i].name, "uRuns") == 0) {
            g_runs_loc = vs->samplerVars[i].location;
            g_runs_ok = true;
        }
    }
    {  // the merged draws' texture units (uTex, uT1..uT15)
        int found = g_tex_ok ? 1 : 0;
        g_unit_loc[0] = g_tex_loc;
        for (uint32_t u = 1; u < 16; ++u) {
            char name[8];
            std::snprintf(name, sizeof name, "uT%u", u);
            for (uint32_t i = 0; i < ps->samplerVarCount; ++i)
                if (std::strcmp(ps->samplerVars[i].name, name) == 0) {
                    g_unit_loc[u] = ps->samplerVars[i].location;
                    ++found;
                }
        }
        g_units_ok = found == 16;
    }
    // (testing, RAC1_WIIU_WORLD_MERGE=<n>: the ties' / shrubs' draws merged as mrpwm::Mode says - 0 one draw per draw command, as before)
    if (const char* e = std::getenv("RAC1_WIIU_WORLD_MERGE")) g_merge = std::clamp(std::atoi(e), 0, 4);
    if (const char* e = std::getenv("RAC1_WIIU_MAX_INSTANCED")) mrpwm::g_max_instanced = std::clamp<uint32_t>(static_cast<uint32_t>(std::atoi(e)), 1, mrpwm::kMaxInstanced);
    if (g_merge > 0 && (!g_runs_ok || g_draw_loc.size < 2 * kSlot)) {
        std::printf("[wiiu] mrp_world_gx2: the merged draws off: no run table / instance slots in the shaders\n");
        g_merge = 0;
    }
    if (mrpwm::mode_units(g_merge) && !g_units_ok) {
        std::printf("[wiiu] mrp_world_gx2: the merged draws by unit only: the shaders lack the units' samplers\n");
        g_merge = 1;
    }
    g_pring = g_merge > 0 ? static_cast<uint8_t*>(mem_alloc(kPlanRingBytes, GX2_UNIFORM_BLOCK_ALIGNMENT)) : nullptr;
    g_pring_off = 0;
    if (g_merge > 0 && g_pring == nullptr) g_merge = 0;
    g_ring = static_cast<uint8_t*>(mem_alloc(kRingBytes, GX2_UNIFORM_BLOCK_ALIGNMENT));
    const bool white = g_ring != nullptr && tex_make(g_white, 1, 1, 1, 1, GX2_TILE_MODE_LINEAR_ALIGNED);
    if (variant)
        std::printf("[wiiu] mrp_world_gx2: %s: blocks frame %d draw %d pixel %d, samplers texture %d colours %d\n", gsh_env, g_frame_loc.found, g_draw_loc.found,
                    g_pixel_loc.found, g_tex_ok, g_cols_ok);
    if ((!variant && (!g_frame_loc.found || !g_draw_loc.found || !g_pixel_loc.found || !g_tex_ok || !g_cols_ok)) || !white) {
        std::printf("[wiiu] mrp_world_gx2: blocks frame %d draw %d pixel %d, samplers texture %d colours %d, memory %d\n", g_frame_loc.found, g_draw_loc.found,
                    g_pixel_loc.found, g_tex_ok, g_cols_ok, white);
        tex_free_one(g_white);
        if (g_ring != nullptr) MEMFreeToDefaultHeap(g_ring);
        g_ring = nullptr;
        if (g_pring != nullptr) MEMFreeToDefaultHeap(g_pring);
        g_pring = nullptr;
        WHBGfxFreeShaderGroup(&g_sh);
        g_sh = WHBGfxShaderGroup{};
        return false;
    }
    std::memset(g_white.surface.image, 0xff, g_white.surface.imageSize);  // (white in any tiling)
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, g_white.surface.image, g_white.surface.imageSize);
    // the samplers (mrp_world_renderer.cpp's init_gl, mip mode 0: the GS's level chosen in the shader, nearest between levels): the
    // filters from TEX1's MMAG / MMIN, the wraps from CLAMP's WMS / WMT
    for (uint32_t s = 0; s < 16; ++s) {
        GX2Sampler& smp = g_samplers[s];
        GX2InitSampler(&smp, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_POINT);
        const GX2TexXYFilterMode mag = (s & 1) != 0 ? GX2_TEX_XY_FILTER_MODE_LINEAR : GX2_TEX_XY_FILTER_MODE_POINT;
        const GX2TexXYFilterMode mn = (s & 2) != 0 ? GX2_TEX_XY_FILTER_MODE_LINEAR : GX2_TEX_XY_FILTER_MODE_POINT;
        GX2InitSamplerXYFilter(&smp, mag, mn, GX2_TEX_ANISO_RATIO_NONE);
        GX2InitSamplerZMFilter(&smp, GX2_TEX_Z_FILTER_MODE_POINT, GX2_TEX_MIP_FILTER_MODE_POINT);
        GX2InitSamplerClamping(&smp, (s & 4) != 0 ? GX2_TEX_CLAMP_MODE_WRAP : GX2_TEX_CLAMP_MODE_CLAMP, (s & 8) != 0 ? GX2_TEX_CLAMP_MODE_WRAP : GX2_TEX_CLAMP_MODE_CLAMP,
                               GX2_TEX_CLAMP_MODE_CLAMP);
        GX2InitSamplerLOD(&smp, 0.0f, 13.0f, 0.0f);
    }
    GX2InitSampler(&g_cols_sampler, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_POINT);
    g_ring_off = 0;
    // the world's projection, as the mobys' (mrp_moby_gx2_init), whose depth the world shares (testing: RAC1_WIIU_WORLD_PROJ=vu the
    // game's own VU1 projection onto its 4:3 frame)
    const char* pj = std::getenv("RAC1_WIIU_WORLD_PROJ");
    g_mrp_world_projection = pj != nullptr && std::strcmp(pj, "vu") == 0 ? 1 : 0;
    g_ready = true;
    if (plan_ahead_on()) g_wiiu_tail_hook = plan_ahead;  // ((2026-11-02) the merged draws' plan at the second half's end)
    gx2_perf_init();
    if (!variant) variants_load(0, g_sh);  // (its pixel shader's other builds, Gx2Perf; not for another build of the shaders)
    if (!variant) fast_load(0, g_sh);      // (the fast pixel shader's pairs, Gx2Perf::fast)
    if (!variant) packed_load(g_sh);       // (the packed ones, RAC1_WIIU_PACKED)
    gx2_ps_early_z(g_sh.pixelShader, "mrp_world");
    for (int k = 1; k < 4; ++k) gx2_ps_early_z(g_ps[0][k], "mrp_world (another build)");
    std::printf("[wiiu] mrp_world_gx2: up (blocks: frame %u draw %u pixel %u bytes; merged draws: mode %d)\n", g_frame_loc.size, g_draw_loc.size, g_pixel_loc.size, g_merge);
    tfrag_init();
    sky_init();
    return true;
}

// orig: (host) see mrp_world_gx2.h
void mrp_world_gx2_drop_level() {
    if (g_tex.loads == ~0ull && g_geo.loads == ~0ull && g_cols.tex.surface.image == nullptr) return;
    GX2DrawDone();
    tex_free();
    geo_free();
    cols_free();
    g_mlevel = mrpwm::Level{};
    g_mg = Merged{};
}

// orig: (host) see mrp_world_gx2.h
void mrp_world_gx2_shutdown() {
    if (!g_ready) return;
    g_wiiu_tail_hook = nullptr;
    GX2DrawDone();
    tex_free();
    geo_free();
    cols_free();
    tex_free_one(g_white);
    MEMFreeToDefaultHeap(g_ring);
    g_ring = nullptr;
    if (g_pring != nullptr) MEMFreeToDefaultHeap(g_pring);
    g_pring = nullptr;
    g_mg = Merged{};
    g_mlevel = mrpwm::Level{};
    g_cache = Cache{};
    tfrag_free();
    sky_free();
    variants_free(0);
    fast_free(0);
    packed_free();
    WHBGfxFreeShaderGroup(&g_sh);
    g_sh = WHBGfxShaderGroup{};
    g_ready = false;
}

namespace {
// ((2026-10-30) RAC1_WIIU_SKY_LATE, on by default) the sky drawn after the frame's leading tfrag batches' first pass, its pixels tested
// against their depth (LEQUAL, no writes; the viewport's depth range [1, 1]: the sky's pixels at the cleared depth, passing only where
// nothing was drawn) - the terrain's pixels are not shaded twice, hierarchical Z drops the covered tiles. Same picture: those passes'
// pixels all of alpha >= 0x80 (TfragRange::opaque) blended as ALPHA_1 0x44 or not at all write the source alone, what lies behind
// them does not show; the sky's shells blend among themselves in their order as before; the tfrags' second pass and everything else
// drawn after the sky as before. mrp_world_gx2_draw_sky keeps its arguments; mrp_world_gx2_draw draws it where it may (sky_late_flush)
bool sky_late_on() {
    static const bool on = std::getenv("RAC1_WIIU_SKY_LATE") == nullptr || std::atoi(std::getenv("RAC1_WIIU_SKY_LATE")) != 0;
    return on;
}
struct SkyLate {
    bool pending = false;
    const GX2ColorBuffer* cb = nullptr;
    GX2DepthBuffer* db = nullptr;
    gs::Viewport vp{};
    uint64_t late = 0, early = 0;  // (the log's: calls drawn after the tfrags, drawn first)
    uint64_t prepass = 0, prepass_ranges = 0;  // ((2026-10-31) RAC1_WIIU_SKY_PREPASS: calls whose sky followed the depth pre-pass, its ranges)
} g_sky_late;
// ((2026-10-31) RAC1_WIIU_SKY_PREPASS, on by default with the late sky) when the frame's first tfrag batch mixes ranges whose pixels are all
// opaque with others (Novalis: ~93% of its triangles opaque, interleaved by texture with the others - the late sky above then always drawn
// first, 7.4 ms of GPU at 1080p), the depth of its opaque ranges that write every pixel of their first pass (TfragRange::opaque, not pass2)
// is drawn first, colour off, with the very shaders of their first pass; the sky then tested against it (passing only where nothing opaque
// lies), and the batch drawn as before (its opaque ranges again, LEQUAL at their own depth). Requires the batch's depth test LEQUAL with
// writes (the GS's GEQUAL) and its blending the source alone for alpha >= 0x80 (none, or ALPHA_1 0x44). The same picture but where a range
// drawn before an opaque one lies in front of it, writes its depth and has partly transparent pixels: those blended with the clear colour
// instead of the sky (on the PS2 the sky showed through them although the terrain is behind - an ordering artifact either way)
bool sky_prepass_on() {
    static const bool on = std::getenv("RAC1_WIIU_SKY_PREPASS") == nullptr || std::atoi(std::getenv("RAC1_WIIU_SKY_PREPASS")) != 0;
    return on;
}
void sky_draw_impl(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp, bool late);
}  // namespace

// orig: (host) see mrp_world_gx2.h
void mrp_world_gx2_draw(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp) {
    // ((2026-10-30) RAC1_WIIU_SKY_LATE) the sky kept by mrp_world_gx2_draw_sky drawn before this call ends (a return before any draw: as
    // if first - the depth all cleared)
    struct SkyGuard {
        ~SkyGuard() {
            if (!g_sky_late.pending) return;
            g_sky_late.pending = false;
            ++g_sky_late.early;
            sky_draw_impl(g_sky_late.cb, g_sky_late.db, g_sky_late.vp, true);
        }
    } sky_guard;
    if (!g_ready || cb == nullptr) return;
    // (testing, RAC1_WIIU_WORLD_STAGE=<n>: how far a call goes - 0 / 1 nothing, 2 the level's textures made, 3 its geometry and colours
    // sent and the state set, no draws, 4 (the default) everything; as RAC1_WIIU_MRP_STAGE's, the depth's clear wiiu_gfx.cpp's)
    static const int stage = std::getenv("RAC1_WIIU_WORLD_STAGE") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_WORLD_STAGE")) : 4;
    if (stage <= 1) return;
    const auto t0 = std::chrono::steady_clock::now();
    const int win_w = static_cast<int>(cb->surface.width), win_h = static_cast<int>(cb->surface.height);
    // (the TV's context for the TV's buffer and the scaled 3D's, wiiu_gfx.cpp RAC1_WIIU_3D_SCALE)
    GX2ContextState* ctx = cb != WHBGfxGetDRCColourBuffer() ? WHBGfxGetTVContextState() : WHBGfxGetDRCContextState();
    mrpwb::FrameView F;
    mrpwb::LevelView L;
    const bool have = mrpwb::frame_view(F) && mrpwb::level_view(L);
    static uint64_t logged = 0;
    if (logged < 3 && have && !F.batches->empty()) {  // (the first frames' size, on the log)
        ++logged;
        std::printf("[wiiu] mrp_world_gx2: frame %llu: %zu batches, %zu draws, %zu instances, %zu epochs; level %d: %zu template vertices, %zu indices, %zu buckets\n",
                    static_cast<unsigned long long>(F.serial), F.batches->size(), F.draws->size(), F.insts->size(), F.epochs->size(), L.id, L.tverts->size(),
                    L.tidx->size(), L.buckets);
        std::fflush(stdout);
    }
    if (!have) return;
    if (L.loads != g_tex.loads || L.loads != g_geo.loads) {
        // Free the previous level's GPU/MEM2 buffers (textures, template geometry, merged plan, resident colours)
        // upfront after a single GX2DrawDone() so the old level's geometry and the new level's textures never
        // coexist in MEM2 during level transitions (level0 -> flight -> level1 or level0 -> level1).
        GX2DrawDone();
        if (L.loads != g_tex.loads) tex_free();
        if (L.loads != g_geo.loads) {
            geo_free();
            cols_free();
            g_mlevel = mrpwm::Level{};
            g_mg = Merged{};
        }
    }
    if (L.loads != g_tex.loads) {  // (the level's textures: GX2CopySurface changes the GPU's state, the context set again after)
        std::printf("[wiiu] mrp_world_gx2: level %d's textures: %zu arrays\n", L.id, L.buckets);
        std::fflush(stdout);
        tex_sync(L);
        // ((2026-10-31) the tfrag vertex shader's tables (~21 MB on Novalis) made with the level's textures, not at the first frame
        // that draws a tfrag: Novalis' opening scene shows none until the crash, where they stalled the scene ~0.4 s)
        if (g_tvx.on) tvx_sync();
        if (ctx != nullptr) GX2SetContextState(ctx);
    }
    if (stage < 3) return;
    geo_sync(L);
    cols_sync();
    if (g_geo.vb == nullptr || g_geo.ib == nullptr || g_cols.tex.surface.image == nullptr || F.batches->empty()) return;
    ++g_calls;
    ring_gpu_invalidate();  // (Gx2Perf::ub_bulk: the blocks' GPU caches once for the call, before its first draw)
    if (F.serial != g_cache.serial || g_ring_wraps != g_cache.wraps || g_cache.draws.size() != F.draws->size()) cache_reset(F.serial, F.draws->size());

    const std::vector<mrpwb::Batch>& batches = *F.batches;
    const std::vector<mrpwb::DrawCmd>& draws = *F.draws;
    const std::vector<uint32_t>& cmds = *F.cmds;
    const std::vector<mrpwb::InstGpu>& insts = *F.insts;
    const std::vector<std::vector<std::pair<int, uint32_t>>>& epochs = *F.epochs;

    // the frame's plain uniforms (mrp_world_renderer.cpp's set_frame_uniforms)
    auto frame_block = [&] {
        FrameBlock fb{};
        const float fb_w = g_gx2_view.fb_w, fb_h = g_gx2_view.fb_h;  // (taken at the prepare: gx2_draw_view_take)
        fb.frame[0] = fb_w;
        fb.frame[1] = fb_h;
        fb.frame[2] = vp.xscale_3d;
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
        fb.mode[0] = (g_debug & 4) != 0 ? 0 : F.mode;
        fb.mode[1] = (g_debug & 16) != 0 ? 1 : 0;
        fb.mode[2] = static_cast<int32_t>(kColsLog2);
        fb.mode2[0] = mrpwm::mode_instanced(g_merge) ? 1 : 0;  // (a draw of one instance: gl_InstanceID 0, its first slot either way)
        fb.mode2[1] = static_cast<int32_t>(kRunsLog2);
        return block_of(&fb, sizeof fb, g_frame_loc.size);
    };
    if (g_cache.frame == nullptr) g_cache.frame = frame_block();
    if (g_cache.frame == nullptr) return;
    const int mode = (g_debug & 4) != 0 ? 0 : F.mode;
    // the merged draws (mrp_world_merge.inc), made by the frame's first call; the per-draw path when they are off
    // (RAC1_WIIU_WORLD_MERGE=0), not made, or for the debug modes that draw by the template's base vertex (bits 32, 256)
    int kinds = 3;  // (the debug modes' ties / shrubs alone)
    if ((g_debug & 64) != 0) kinds &= 1;
    if ((g_debug & 8) != 0) kinds &= 2;
    const bool merged = g_merge > 0 && (g_debug & (256 | 32)) == 0 && merged_sync(F, kinds, cols_swap());
    if (merged) ++g_merged_calls;

    // the tfrags' data (mrpwb::FrameView::tf_*: the CPU route's output), sent by the frame's first call: its vertices / indices into the
    // geometry ring (one allocation), its frame block (the world renderers' view-projection, as the PC's set_frame_uniforms reads it).
    // (testing, RAC1_WIIU_TFRAG_STAGE=<n>: 1 the CPU route alone - nothing sent -, 2 its data sent and the batches' state set, no draws, 3
    // (the default) everything)
    static const int tstage = std::getenv("RAC1_WIIU_TFRAG_STAGE") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_TFRAG_STAGE")) : 3;
    mrp_world_wiiu_tfrag_join(&F.tf_ms);
    const std::vector<mrpwb::GpuV>& tverts = *F.tf_verts;
    const std::vector<uint32_t>& tidx = *F.tf_idx;
    const std::vector<mrpwb::TfragRange>& tranges = *F.tf_ranges;
    if (g_tready && !tverts.empty() && F.serial != g_tlast_serial) {  // (the log's: per frame)
        g_tlast_serial = F.serial;
        ++g_tframes;
        g_tverts += tverts.size();
        g_troute_ms += F.tf_ms;
        g_troute_max = std::max(g_troute_max, F.tf_ms);
    }
    auto tfrag_frame = [&] {
        TfragFrameBlock fb{};
        std::memcpy(fb.vp, g_gx2_view.vp, sizeof fb.vp);  // (mrp_world_view_proj at the prepare: gx2_draw_view_take)
        return block_of(&fb, sizeof fb, g_tframe_loc.size);
    };
    bool tfrag = g_tready && tstage >= 2 && !tverts.empty() && !tidx.empty();
    // ((2026-10-30) RAC1_WIIU_TFRAG_VS) the frame's tfrags made by the vertex shader: the level's tables and colours brought up to date
    // (tvx_sync), the corners into the geometry ring, the block into the blocks' ring - by the frame's first call
    const bool tvs = g_tready && tstage >= 2 && F.tvs && F.tvs_corners != nullptr && F.tvs_block != nullptr && (F.tvs_geo != nullptr || !F.tvs_corners->empty());
    const uint32_t tvs_bytes = tvs ? static_cast<uint32_t>(F.tvs_block->size() * 4) : 0u;
    auto tvs_block = [&] {
        g_tcache.tvs_blk = block_of(F.tvs_block->data(), tvs_bytes, (tvs_bytes + 255u) & ~255u);
        g_tcache.tvs_bytes = (tvs_bytes + 15u) & ~15u;
    };
    if (tvs) {
        if (F.serial != g_tcache.serial || g_gring_wraps != g_tcache.gwraps || g_tcache.vb == nullptr || !g_tcache.tvs) {
            const double t0v = now_ms_gx2();
            g_tcache = TfragCache{};
            g_tcache.serial = F.serial;
            g_tcache.tvs = true;
            if (F.tvs_geo != nullptr) {  // ((2026-11-09) RAC1_WIIU_TVS_DIRECT: written where the GPU reads them, flushed by their worker)
                if (tvx_sync()) {
                    auto* p = const_cast<uint32_t*>(F.tvs_geo);
                    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, p, 4u * (F.tvs_geo_at_i + F.tvs_geo_nidx));
                    g_tcache.vb = p;
                    g_tcache.nverts = F.tvs_geo_corners;
                    g_tcache.ib = p + F.tvs_geo_at_i;
                    g_tcache.nidx = F.tvs_geo_nidx;
                }
                g_tcache.gwraps = g_gring_wraps;
                ++g_tvx.frames;
                g_tvx.one_frames += F.tvs_block->size() >= 2 && (*F.tvs_block)[1] == 1 && g_tvx.ok[2] ? 1 : 0;
                g_tvx.corners += F.tvs_geo_nidx;
                g_tvx.verts += F.tvs_geo_corners;
                g_tvx.block_bytes += tvs_bytes;
                g_tvx.ms += now_ms_gx2() - t0v;
            } else {
            const auto& cn = *F.tvs_corners;
            // ((2026-10-31) RAC1_WIIU_TFRAG_IDX) the indexed form: the attribute words, then the indices (big-endian u32, as the CPU route's)
            const std::vector<uint32_t>* ix = F.tvs_index != nullptr && !F.tvs_index->empty() ? F.tvs_index : nullptr;
            const uint32_t bytes = static_cast<uint32_t>(cn.size() * 4);
            const uint32_t at_i = (bytes + GX2_VERTEX_BUFFER_ALIGNMENT - 1) & ~(GX2_VERTEX_BUFFER_ALIGNMENT - 1);
            const uint32_t ibytes = ix != nullptr ? static_cast<uint32_t>(ix->size() * 4) : 0u;
            if (tvx_sync()) {
                if (auto* p = static_cast<uint8_t*>(geo_alloc(ix != nullptr ? at_i + ibytes : bytes))) {
                    std::memcpy(p, cn.data(), bytes);
                    if (ix != nullptr) std::memcpy(p + at_i, ix->data(), ibytes);
                    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, p, ix != nullptr ? at_i + ibytes : bytes);
                    g_tcache.vb = p;
                    g_tcache.nverts = static_cast<uint32_t>(cn.size());
                    g_tcache.ib = ix != nullptr ? p + at_i : nullptr;
                    g_tcache.nidx = ix != nullptr ? static_cast<uint32_t>(ix->size()) : static_cast<uint32_t>(cn.size());
                }
            }
            g_tcache.gwraps = g_gring_wraps;
            ++g_tvx.frames;
            g_tvx.one_frames += F.tvs_block->size() >= 2 && (*F.tvs_block)[1] == 1 && g_tvx.ok[2] ? 1 : 0;
            g_tvx.corners += ix != nullptr ? ix->size() : cn.size();
            g_tvx.verts += cn.size();
            g_tvx.block_bytes += tvs_bytes;
            g_tvx.ms += now_ms_gx2() - t0v;
            }
        }
        if (g_tcache.tvs_blk == nullptr || g_tcache.wraps != g_ring_wraps) {
            tvs_block();
            g_tcache.wraps = g_ring_wraps;
        }
        tfrag = g_tcache.vb != nullptr && g_tcache.tvs_blk != nullptr;
        g_tvx.one = F.tvs_block->size() >= 2 && (*F.tvs_block)[1] == 1 && g_tvx.ok[2] ? 2 : 0;  // ((2026-10-31) the one-set pairs)
        if (g_tvx.one == 2 && g_tvx.ok[4] && tvx_packed_ok(*F.tvs_block)) {                      // ((2026-12-26) the packed ones)
            g_tvx.one = 4;
            ++g_pterrain;
        }
    } else if (tfrag) {
        if (F.serial != g_tcache.serial || g_gring_wraps != g_tcache.gwraps || g_tcache.vb == nullptr) {
            const uint32_t vbytes = static_cast<uint32_t>(tverts.size() * sizeof(mrpwb::GpuV));
            const uint32_t at_i = (vbytes + GX2_VERTEX_BUFFER_ALIGNMENT - 1) & ~(GX2_VERTEX_BUFFER_ALIGNMENT - 1);
            const uint32_t ibytes = static_cast<uint32_t>(tidx.size() * sizeof(uint32_t));
            g_tcache = TfragCache{};
            g_tcache.serial = F.serial;
            auto* p = static_cast<uint8_t*>(geo_alloc(at_i + ibytes));
            if (p != nullptr) {
                std::memcpy(p, tverts.data(), vbytes);
                std::memcpy(p + at_i, tidx.data(), ibytes);
                GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, p, at_i + ibytes);
                g_tcache.vb = p;
                g_tcache.ib = p + at_i;
                g_tcache.nverts = static_cast<uint32_t>(tverts.size());
                g_tcache.nidx = static_cast<uint32_t>(tidx.size());
            } else if (g_trefused++ < 4) {
                std::printf("[wiiu] mrp_world_gx2: tfrag: %u bytes of vertices / indices: more than the ring's %u\n", at_i + ibytes, kGeoRingBytes);
            }
            g_tcache.gwraps = g_gring_wraps;
        }
        if (g_tcache.frame == nullptr || g_tcache.wraps != g_ring_wraps) {
            g_tcache.frame = tfrag_frame();
            g_tcache.wraps = g_ring_wraps;
        }
        tfrag = g_tcache.vb != nullptr && g_tcache.frame != nullptr;
    }
    bool cpu_ready = false;
    if (g_tready && g_sring != nullptr && F.cpu_verts != nullptr && F.cpu_idx != nullptr && !F.cpu_verts->empty() && !F.cpu_idx->empty()) {
        if (F.serial != g_scache.serial || g_sring_wraps != g_scache.swraps || g_scache.vb == nullptr) {
            const auto& sv = *F.cpu_verts;
            const auto& si = *F.cpu_idx;
            const uint32_t vbytes = static_cast<uint32_t>(sv.size() * sizeof(mrpwb::GpuV));
            const uint32_t at_i = (vbytes + GX2_VERTEX_BUFFER_ALIGNMENT - 1) & ~(GX2_VERTEX_BUFFER_ALIGNMENT - 1);
            const uint32_t ibytes = static_cast<uint32_t>(si.size() * sizeof(uint32_t));
            g_scache = SkyCache{};
            g_scache.serial = F.serial;
            if (auto* p = static_cast<uint8_t*>(sky_alloc(at_i + ibytes))) {
                std::memcpy(p, sv.data(), vbytes);
                cpu_indices(reinterpret_cast<uint32_t*>(p + at_i), si.data(), si.size());
                GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, p, at_i + ibytes);
                g_scache.vb = p;
                g_scache.ib = p + at_i;
                g_scache.nverts = static_cast<uint32_t>(sv.size());
                g_scache.nidx = static_cast<uint32_t>(si.size());
            }
            g_scache.swraps = g_sring_wraps;
        }
        if (g_tcache.frame == nullptr || g_tcache.wraps != g_ring_wraps) {
            g_tcache.frame = tfrag_frame();
            g_tcache.wraps = g_ring_wraps;
        }
        cpu_ready = g_scache.vb != nullptr && g_scache.ib != nullptr && g_tcache.frame != nullptr;
    }

    // GX2's state for the whole call (set again after the late sky)
    auto call_state = [&] {
        GX2SetColorBuffer(cb, GX2_RENDER_TARGET_0);
        if (db != nullptr) GX2SetDepthBuffer(db);
        GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
        GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
        GX2SetViewport(static_cast<float>(vp.x), static_cast<float>(win_h - vp.y - vp.h), static_cast<float>(vp.w), static_cast<float>(vp.h), 0.0f, 1.0f);
        // (testing, Gx2Perf::pixels_off: 8 x 8 pixels at the frame's centre - the draws' GPU time without their pixels')
        if (g_gx2_perf.pixels_off) GX2SetScissor(static_cast<uint32_t>(win_w / 2), static_cast<uint32_t>(win_h / 2), 8, 8);
        else {  // (the picture's own frame: as the mobys')
            const int x0 = std::clamp(vp.x, 0, win_w - 1), y0 = std::clamp(win_h - vp.y - vp.h, 0, win_h - 1);
            GX2SetScissor(static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), static_cast<uint32_t>(std::clamp(vp.w, 1, win_w - x0)), static_cast<uint32_t>(std::clamp(vp.h, 1, win_h - y0)));
        }
        GX2SetRasterizerClipControlEx(TRUE, mode == 1 ? FALSE : TRUE, FALSE);  // (the VU projection: the GL backend's depth clamp)
    };
    call_state();
    // (testing, debug bit 256: the template's first vertex given by the attribute buffer's address instead of the draw's offset)
    const bool by_address = (g_debug & 256) != 0;
    const uint32_t vbytes = static_cast<uint32_t>(g_geo.v_count * sizeof(mrpwm::VertR));
    const auto none = static_cast<GX2ChannelMask>(0);
    auto set_mask = [&](GX2ChannelMask m) { GX2SetTargetChannelMasks(m, none, none, none, none, none, none, none); };
    set_mask(GX2_CHANNEL_MASK_RGBA);

    // ((2026-10-28) Gx2Perf::flush 2: the commands so far sent to the GPU every flush_draws GX2 draws - it draws while the CPU makes the rest)
    uint32_t since_flush = 0;
    auto drawn = [&] {
        if (g_gx2_perf.flush >= 2 && ++since_flush >= g_gx2_perf.flush_draws) {
            GX2Flush();
            since_flush = 0;
        }
    };
    // the shaders of a batch: 0 the ties / shrubs' (mrp_world.gsh: the level's templates, the frame's plain uniforms, the resident colours),
    // 1 the tfrags' (mrp_tfrag.gsh: the frame's tfrag vertices, its frame block); set when the batches' path changes - the shader mode
    // when it differs (the two paths' the same: uniform blocks)
    int path = -1;
    int shader_mode = -1;
    auto set_mode = [&](GX2ShaderMode m, int who = 0) {  // (who: gx2_shader_mode's - 0 the ties' / shrubs' and the rest, 2 the tfrags' vertex shader)
        const int key = static_cast<int>(m) | who << 8;
        if (key == shader_mode) return;
        gx2_shader_mode(m, who);
        shader_mode = key;
    };
    int cur_bucket = -2;
    uint32_t cur_sampler = ~0u;
    int units_epoch = -3;  // (the merged draws' units bound: the batch epoch's; -3 none)
    const GX2PixelShader* cur_ps = nullptr;  // (the pixel shader set: the path's own or another build of it, Gx2Perf)
    const GX2VertexShader* cur_vs = nullptr;  // (the vertex shader set: the path's own or a fast pair's, Gx2Perf::fast)
    auto use_ps = [&](const GX2PixelShader* ps) {
        if (ps == nullptr || ps == cur_ps) return;
        GX2SetPixelShader(ps);
        cur_ps = ps;
    };
    auto use_vs = [&](const GX2VertexShader* vs) {
        if (vs == nullptr || vs == cur_vs) return;
        GX2SetVertexShader(vs);
        cur_vs = vs;
    };
    PixelBlock last_px{};
    const void* last_px_blk = nullptr;
    uint64_t last_px_wraps = 0;
    auto set_pixel = [&](const PixelBlock& pb) {
        if (last_px_blk == nullptr || last_px_wraps != g_ring_wraps || !(last_px == pb)) {
            last_px_blk = block_of(&pb, sizeof pb, path != 0 ? g_tpixel_loc.size : g_pixel_loc.size);
            last_px_wraps = g_ring_wraps;
            last_px = pb;
        }
        const BlockLoc& pl = path != 0 ? g_tpixel_loc : g_pixel_loc;
        if (last_px_blk != nullptr && pl.found) GX2SetPixelUniformBlock(pl.loc, pl.size, last_px_blk);
    };
    auto bind_path = [&](int want) {
        if (want == path) return;
        path = want;
        cur_bucket = -2;  // (the texture, sampler and pixel block bound again: the other shader's locations, its block's size)
        cur_sampler = ~0u;
        units_epoch = -3;
        last_px_blk = nullptr;
        if (want == 0) {
            set_mode(g_sh.vertexShader->mode);
            GX2SetFetchShader(&g_sh.fetchShader);
            GX2SetVertexShader(g_sh.vertexShader);
            GX2SetPixelShader(g_sh.pixelShader);
            cur_vs = g_sh.vertexShader;
            cur_ps = g_sh.pixelShader;
            if (!by_address) GX2SetAttribBuffer(0, vbytes, sizeof(mrpwm::VertR), g_geo.vb);
            if (g_frame_loc.found) GX2SetVertexUniformBlock(g_frame_loc.loc, g_frame_loc.size, g_cache.frame);
            if (g_cols_ok) {
                GX2SetVertexTexture(&g_cols.tex, g_cols_loc);
                GX2SetVertexSampler(&g_cols_sampler, g_cols_loc);
            }
            if (g_runs_ok) {  // (the per-draw path never reads it: the colours' texture in its place)
                GX2SetVertexTexture(merged ? &g_mg.runs : &g_cols.tex, g_runs_loc);
                GX2SetVertexSampler(&g_cols_sampler, g_runs_loc);
            }
        } else if (want == 1 && tvs) {  // ((2026-10-30) the tfrags' vertex shader: its corners, block and tables)
            const WHBGfxShaderGroup& p = g_tvx.sh[g_tvx.one];
            set_mode(p.vertexShader->mode, 2);
            GX2SetFetchShader(&g_tvx.fetch);
            GX2SetVertexShader(p.vertexShader);
            GX2SetPixelShader(p.pixelShader);
            cur_vs = p.vertexShader;
            cur_ps = p.pixelShader;
            GX2SetAttribBuffer(0, g_tcache.nverts * 4u, 4, g_tcache.vb);
            if (g_tcache.tvs_blk != nullptr) GX2SetVertexUniformBlock(g_tvx.blk.loc, g_tcache.tvs_bytes, g_tcache.tvs_blk);
            GX2SetVertexTexture(&g_tvx.img, g_tvx.loc_img);
            GX2SetVertexSampler(&g_cols_sampler, g_tvx.loc_img);
            GX2SetVertexTexture(&g_tvx.plan, g_tvx.loc_plan);
            GX2SetVertexSampler(&g_cols_sampler, g_tvx.loc_plan);
            GX2SetVertexTexture(&g_tvx.col, g_tvx.loc_col);
            GX2SetVertexSampler(&g_cols_sampler, g_tvx.loc_col);
        } else {
            set_mode(g_tsh.vertexShader->mode);
            GX2SetFetchShader(&g_tfetch[(g_tdebug & 1024) != 0 ? 1 : 0]);
            GX2SetVertexShader(g_tsh.vertexShader);
            GX2SetPixelShader(g_tsh.pixelShader);
            cur_vs = g_tsh.vertexShader;
            cur_ps = g_tsh.pixelShader;
            if (want == 2) GX2SetAttribBuffer(0, g_scache.nverts * static_cast<uint32_t>(sizeof(mrpwb::GpuV)), sizeof(mrpwb::GpuV), g_scache.vb);
            else GX2SetAttribBuffer(0, g_tcache.nverts * static_cast<uint32_t>(sizeof(mrpwb::GpuV)), sizeof(mrpwb::GpuV), g_tcache.vb);
            if (g_tframe_loc.found) GX2SetVertexUniformBlock(g_tframe_loc.loc, g_tframe_loc.size, g_tcache.frame);
        }
    };
    // a texture unit of a batch's epoch (0: none) bound: its bucket's array (or the white texture) and sampler, when they change
    auto bind_unit = [&](const mrpwb::Batch& b, uint32_t unit) {
        int bucket = -1;
        uint32_t sampler = 0;
        if (unit != 0 && b.epoch >= 0 && static_cast<size_t>(b.epoch) < epochs.size() && unit - 1 < epochs[static_cast<size_t>(b.epoch)].size()) {
            bucket = epochs[static_cast<size_t>(b.epoch)][unit - 1].first;
            sampler = epochs[static_cast<size_t>(b.epoch)][unit - 1].second & 15u;
        }
        const bool ok = path == 1 ? g_ttex_ok : g_tex_ok;
        const uint32_t loc = path == 1 ? g_ttex_loc : g_tex_loc;
        if (bucket != cur_bucket) {
            const GX2Texture* t = bucket >= 0 && static_cast<size_t>(bucket) < g_tex.arrays.size() && g_tex.arrays[static_cast<size_t>(bucket)].surface.image != nullptr
                                      ? &g_tex.arrays[static_cast<size_t>(bucket)]
                                      : &g_white;
            if (ok) GX2SetPixelTexture(t, loc);
            cur_bucket = bucket;
        }
        if (sampler != cur_sampler) {
            if (ok) GX2SetPixelSampler(&g_samplers[sampler], loc);
            cur_sampler = sampler;
        }
        return bucket;
    };
    // ((2026-10-30) RAC1_WIIU_SKY_LATE) the sky kept back drawn now (its depth test on: sky_draw_impl late), the call's state set again
    bool sky_drew_world = false;  // (a batch drawn before it: the log's late / early)
    auto sky_flush = [&] {
        if (!g_sky_late.pending) return;
        SecTimer sec_(2);
        g_sky_late.pending = false;
        ++(sky_drew_world ? g_sky_late.late : g_sky_late.early);
        sky_draw_impl(g_sky_late.cb, g_sky_late.db, g_sky_late.vp, true);
        call_state();
        set_mask(GX2_CHANNEL_MASK_RGBA);
        path = -1;
        shader_mode = -1;
        cur_bucket = -2;
        cur_sampler = ~0u;
        units_epoch = -3;
        cur_ps = nullptr;
        cur_vs = nullptr;
        last_px_blk = nullptr;
    };
    // one draw command: its texture (the unit its record names in the batch's epoch), its instance and record, the indexed draw
    auto draw_one = [&](const mrpwb::Batch& b, uint32_t i, bool pass2_only, auto&& set_p1_at) {
        const mrpwb::DrawCmd& c = draws[i];
        const uint32_t* rec = &cmds[8 * static_cast<size_t>(c.base_instance)];
        const bool need_p2 = rec[6] != 0;
        if (pass2_only && g_gx2_perf.p2_cull && !need_p2) return;
        if (!pass2_only) set_p1_at(need_p2);
        if (g_ring_wraps != g_cache.wraps) {  // (the ring wrapped during this call: what it held is written again as needed)
            const uint64_t serial = g_cache.serial;
            cache_reset(serial, draws.size());
            g_cache.frame = frame_block();
            if (g_cache.frame != nullptr && g_frame_loc.found) GX2SetVertexUniformBlock(g_frame_loc.loc, g_frame_loc.size, g_cache.frame);
            last_px_blk = nullptr;
            set_pixel(last_px);
        }
        const mrpwb::InstGpu& I = insts[rec[0]];
        const uint32_t kind = I.info[3] & 1u;
        if (((g_debug & 64) != 0 && kind != 0) || ((g_debug & 8) != 0 && kind != 1)) return;  // (testing: the ties / shrubs alone)
        bind_unit(b, (rec[3] >> 16) & 15u);
        void*& blk = g_cache.draws[i];
        if (blk == nullptr) {
            DrawBlock d;
            d.inst = I;
            std::memcpy(d.cmd, rec, sizeof d.cmd);  // (cmd[5] 0: this record, not the run table's)
            blk = block_of(&d, sizeof d, kSlot);
            ++g_blocks;
        }
        if (blk == nullptr) return;
        if (g_draw_loc.found) GX2SetVertexUniformBlock(g_draw_loc.loc, kSlot, blk);
        if (stage < 4) return;
        if ((g_debug & 2048) != 0 && g_draws_this_call++ > 0) return;  // (testing: one draw a call)
        static bool dumped = false;
        if (!dumped && c.count >= 3) {  // (the first draw's data, on the log: what the GPU reads)
            dumped = true;
            const uint32_t* ix = static_cast<const uint32_t*>(g_geo.ib) + c.first_index;
            const uint32_t v0 = static_cast<uint32_t>(c.base_vertex) + ix[0];
            const uint8_t* v = static_cast<const uint8_t*>(g_geo.vb) + static_cast<size_t>(v0) * sizeof(mrpwm::VertR);
            std::printf("[wiiu] mrp_world_gx2: first draw: %u indices from %u (%u %u %u) + base %d, record %08x %08x %08x %08x %08x, instance rows T %g %g %g %g, "
                        "morph %g %g %g %g, info %u %u %u %u; vertex %u:",
                        c.count, c.first_index, ix[0], ix[1], ix[2], c.base_vertex, rec[0], rec[1], rec[2], rec[3], rec[4], I.rows[12], I.rows[13], I.rows[14], I.rows[15],
                        I.morph[0], I.morph[1], I.morph[2], I.morph[3], I.info[0], I.info[1], I.info[2], I.info[3], v0);
            for (size_t k = 0; k < sizeof(mrpwm::VertR); ++k) std::printf(" %02x", v[k]);
            const uint8_t ci = v[24];
            const size_t at = static_cast<size_t>(I.info[0]) + ci;
            const uint32_t* colw = static_cast<const uint32_t*>(g_cols.tex.surface.image);
            const uint32_t pitch = g_cols.tex.surface.pitch;
            std::printf("; its colour %zu: texel %08x\n", at, at < g_cols.words ? colw[(at >> kColsLog2) * pitch + (at & ((1u << kColsLog2) - 1))] : 0u);
            std::fflush(stdout);
        }
        if (by_address) {
            GX2SetAttribBuffer(0, vbytes - static_cast<uint32_t>(c.base_vertex) * sizeof(mrpwm::VertR), sizeof(mrpwm::VertR),
                               static_cast<uint8_t*>(g_geo.vb) + static_cast<size_t>(c.base_vertex) * sizeof(mrpwm::VertR));
            GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, c.count, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_geo.ib) + c.first_index, 0, 1);
        } else if ((g_debug & 32) != 0) {
            GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, c.count, static_cast<uint32_t>(c.base_vertex), 1);
        } else {
            GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, c.count, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_geo.ib) + c.first_index,
                             static_cast<uint32_t>(c.base_vertex), 1);
        }
        ++g_draws;
        ++g_cmds;
        g_tris += c.count / 3;
        drawn();
    };
    // the merged draws: a batch's texture units all bound (mrpwm::kUnits and up: the pixel shader samples the triangle's unit; unit 0 and
    // the units the epoch lacks the white texture), when the batch's epoch is not the one bound
    auto bind_units = [&](const mrpwb::Batch& b) {
        if (b.epoch == units_epoch) return;
        units_epoch = b.epoch;
        for (uint32_t u = 0; u < 16; ++u) {
            int bucket = -1;
            uint32_t sampler = 0;
            if (u != 0 && b.epoch >= 0 && static_cast<size_t>(b.epoch) < epochs.size() && u - 1 < epochs[static_cast<size_t>(b.epoch)].size()) {
                bucket = epochs[static_cast<size_t>(b.epoch)][u - 1].first;
                sampler = epochs[static_cast<size_t>(b.epoch)][u - 1].second & 15u;
            }
            const GX2Texture* t = bucket >= 0 && static_cast<size_t>(bucket) < g_tex.arrays.size() && g_tex.arrays[static_cast<size_t>(bucket)].surface.image != nullptr
                                      ? &g_tex.arrays[static_cast<size_t>(bucket)]
                                      : &g_white;
            GX2SetPixelTexture(t, g_unit_loc[u]);
            GX2SetPixelSampler(&g_samplers[sampler], g_unit_loc[u]);
        }
        cur_bucket = -2;  // (unit 0's slot is bind_unit's too)
        cur_sampler = ~0u;
    };
    // a batch's merged items (mrpwm::Plan): per item its block (its instances' slots; a lone command's own), its texture (mrpwm::kByUnit,
    // kInstancedByUnit: the item's unit bound), one GX2DrawIndexedEx - absolute indices (the level's or the frame's own) and its
    // instances, or a lone command's relative ones from its template's first vertex
    auto draw_items = [&](const mrpwb::Batch& b, size_t bi, bool pass2_only, auto&& set_p1_at) {
        SecTimer sec_(3);
        const mrpwm::Plan& P = g_mg.plan;
        if (bi + 1 >= P.batch_items.size()) return;
        for (uint32_t k = P.batch_items[bi]; k < P.batch_items[bi + 1]; ++k) {
            const mrpwm::Item& it = P.items[k];
            if (pass2_only && g_gx2_perf.p2_cull && !it.pass2) continue;
            if (!pass2_only) set_p1_at(it.pass2);
            if (mrpwm::mode_by_unit(g_merge)) bind_unit(b, it.unit);
            if (g_draw_loc.found) GX2SetVertexUniformBlock(g_draw_loc.loc, (it.lone ? 1u : it.ninst) * kSlot, g_mg.blk[k]);
            if (stage < 4) continue;
            if ((g_debug & 2048) != 0 && g_draws_this_call++ > 0) return;  // (testing: one draw a call)
            static bool dumped = false;
            if (!dumped && !it.lone && it.count >= 3) {  // (the first merged draw's data, on the log: what the GPU reads)
                dumped = true;
                const uint32_t* ix = (it.own ? P.idx.data() : g_mlevel.idx.data()) + it.first;
                const mrpwm::VertR& v = g_mlevel.verts[ix[0]];
                const uint32_t* t = &P.table[4 * static_cast<size_t>(v.run)];
                std::printf("[wiiu] mrp_world_gx2: first merged draw: %u indices from %u%s (%u %u %u), %u instances from %u, %u commands, unit %u; vertex %u: run %u, "
                            "its record %08x %08x %08x %08x\n",
                            it.count, it.first, it.own ? " (the frame's)" : "", ix[0], ix[1], ix[2], it.ninst, P.ilist[it.inst], it.cmds, it.unit, ix[0], v.run, t[0], t[1], t[2],
                            t[3]);
                std::fflush(stdout);
            }
            if (it.lone) {
                GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, it.count, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_geo.ib) + it.first, static_cast<uint32_t>(it.base), 1);
                g_tris += it.count / 3;
            } else {
                const auto* ib = static_cast<const uint32_t*>(it.own ? g_mg.own : g_geo.ib_abs);
                GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, it.count, GX2_INDEX_TYPE_U32, ib + it.first, 0, it.ninst);
                g_tris += static_cast<uint64_t>(it.count / 3) * it.ninst;
            }
            ++g_draws;
            g_cmds += it.cmds;
            drawn();
        }
    };
    // a tfrag batch's triangles: one indexed draw per run of one texture unit (mrpwb::TfragRange, from `r0`: the batch's first), its
    // texture bound first; the frame's tfrag vertices absolute (base vertex 0). (testing, tfrag debug bit 4: the batch in one draw, its
    // first range's texture)
    uint32_t tdraws_this_call = 0;
    auto draw_tfrag = [&](const mrpwb::Batch& b, size_t bi, size_t r0, bool pass2_only, auto&& set_p1_at, bool prepass = false) {
        SecTimer sec_(1);
        const bool whole = (g_tdebug & 4) != 0 && !prepass;
        for (size_t r = r0; r < tranges.size() && tranges[r].batch == bi; ++r) {
            const mrpwb::TfragRange& R = tranges[r];
            if (prepass && !(R.opaque && !R.pass2)) continue;  // ((2026-10-31) RAC1_WIIU_SKY_PREPASS: the opaque ranges writing every pixel)
            if (!whole && pass2_only && g_gx2_perf.p2_cull && !R.pass2) continue;
            if (!whole && !pass2_only) set_p1_at(R.pass2);
            if (g_ring_wraps != g_tcache.wraps) {  // (the blocks' ring wrapped during this call: the frame block written again)
                if (tvs) {
                    tvs_block();
                    if (g_tcache.tvs_blk != nullptr) GX2SetVertexUniformBlock(g_tvx.blk.loc, g_tcache.tvs_bytes, g_tcache.tvs_blk);
                } else {
                    g_tcache.frame = tfrag_frame();
                    if (g_tcache.frame != nullptr && g_tframe_loc.found) GX2SetVertexUniformBlock(g_tframe_loc.loc, g_tframe_loc.size, g_tcache.frame);
                }
                g_tcache.wraps = g_ring_wraps;
                last_px_blk = nullptr;
                set_pixel(last_px);
            }
            const int bucket = bind_unit(b, R.unit);
            if (tstage < 3) return;
            if ((g_tdebug & 2048) != 0 && tdraws_this_call++ > 0) return;  // (testing: one draw a call)
            const uint32_t first = whole ? b.first : R.first, count = whole ? b.count : R.count;
            if (tvs) {  // ((2026-10-30) the corners [first, first + count): the vertex shader makes each one's vertex)
                if (g_tcache.ib != nullptr)  // ((2026-10-31) RAC1_WIIU_TFRAG_IDX: through the indices, a sent vertex evaluated once)
                    GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, count, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_tcache.ib) + first, 0, 1);
                else
                    GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, count, first, 1);
                ++g_tdraws;
                g_ttris += count / 3;
                drawn();
                if (whole) return;
                continue;
            }
            static bool dumped = false;
            if (!dumped && count >= 3) {  // (the first tfrag draw's data, on the log: what the GPU reads)
                dumped = true;
                const uint32_t* ix = static_cast<const uint32_t*>(g_tcache.ib) + first;
                const auto* v = static_cast<const uint8_t*>(g_tcache.vb) + static_cast<size_t>(ix[0]) * sizeof(mrpwb::GpuV);
                const mrpwb::GpuV& g = tverts[ix[0]];
                std::printf("[wiiu] mrp_world_gx2: first tfrag draw: batch %zu, %u indices from %u (%u %u %u), unit %u (bucket %d sampler %u); vertex %u: wp %g %g %g %g "
                            "stq %g %g %g lodq %g rgba %02x%02x%02x%02x fog %g word %08x layer %u state %08x %08x; its bytes:",
                            bi, count, first, ix[0], ix[1], ix[2], R.unit, bucket, cur_sampler, ix[0], g.wp[0], g.wp[1], g.wp[2], g.wp[3], g.stq[0], g.stq[1], g.stq[2], g.lodq,
                            g.rgba[0], g.rgba[1], g.rgba[2], g.rgba[3], g.fog, g.word, g.layer, g.state[0], g.state[1]);
                for (size_t k = 0; k < sizeof(mrpwb::GpuV); ++k) std::printf(" %02x", v[k]);
                std::printf("\n");
                std::fflush(stdout);
            }
            GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, count, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_tcache.ib) + first, 0, 1);
            ++g_tdraws;
            g_ttris += count / 3;
            drawn();
            if (whole) return;
        }
    };

    g_draws_this_call = 0;
    static const bool one_pass = std::getenv("RAC1_MRPW_ONEPASS") != nullptr;  // (testing: the failing pixels not drawn, as the GL backend's)
    size_t tr = 0;  // (the tfrag ranges' cursor: made in the batches' order)
    for (size_t bi = 0; bi < batches.size(); ++bi) {
        const mrpwb::Batch& b = batches[bi];
        if (b.sky || b.rk.shadow) {
            ++g_skipped;
            continue;
        }
        const bool cpu_batch = !b.gpu && !b.tfrag;
        if (cpu_batch && !cpu_ready) {
            ++g_skipped;
            continue;
        }
        if (b.tfrag && !tfrag) continue;
        if (!b.tfrag && (g_tdebug & 8) != 0) continue;  // (testing, tfrag debug bit 8: the tfrags alone)
        size_t r0 = 0;
        if (cpu_batch) {
            if (static_cast<uint64_t>(b.first) + b.count > g_scache.nidx) continue;
        } else if (b.tfrag) {  // the batch's triangles and ranges checked against the frame's tfrag indices
            while (tr < tranges.size() && tranges[tr].batch < bi) ++tr;
            r0 = tr;
            bool ok = static_cast<uint64_t>(b.first) + b.count <= g_tcache.nidx;
            for (size_t r = r0; ok && r < tranges.size() && tranges[r].batch == bi; ++r) ok = static_cast<uint64_t>(tranges[r].first) + tranges[r].count <= g_tcache.nidx;
            if (!ok) {
                if (g_refused++ < 8)
                    std::printf("[wiiu] mrp_world_gx2: tfrag batch refused: first %u count %u (%u indices)\n", b.first, b.count, g_tcache.nidx);
                continue;
            }
        } else {  // the batch's draw commands checked against what they read (the GL backend's batch_refused): one outside is refused
            bool ok = static_cast<uint64_t>(b.first) + b.count <= draws.size();
            for (uint32_t i = b.first; ok && i < b.first + b.count; ++i) {
                const mrpwb::DrawCmd& c = draws[i];
                ok = static_cast<uint64_t>(c.first_index) + c.count <= g_geo.i_count && c.base_vertex >= 0 && static_cast<size_t>(c.base_vertex) <= g_geo.v_count &&
                     c.instances == 1 && (static_cast<uint64_t>(c.base_instance) + 1) * 8 <= cmds.size() && cmds[8 * static_cast<size_t>(c.base_instance)] < insts.size();
            }
            if (!ok) {
                if (g_refused++ < 8)
                    std::printf("[wiiu] mrp_world_gx2: batch refused: first %u count %u (%zu draw commands, %zu records, %zu indices)\n", b.first, b.count, draws.size(),
                                cmds.size() / 8, g_geo.i_count);
                continue;
            }
        }
        // ((2026-10-30) RAC1_WIIU_SKY_LATE) the sky kept back drawn before the first batch that is not a leading tfrag batch whose first
        // pass writes the source alone where it writes its depth (every range TfragRange::opaque, blended as ALPHA_1 0x44 or not at all,
        // the depth tested LEQUAL / LESS and written)
        bool prepass = false;  // ((2026-10-31) RAC1_WIIU_SKY_PREPASS: this batch's opaque ranges' depth, then the sky, before its first pass)
        if (g_sky_late.pending) {
            const uint32_t zt = fld(b.key.test, 17, 2);
            const bool zon = db != nullptr && fld(b.key.test, 16, 1) != 0 && zt != 1 && (g_tdebug & 1) == 0 && zt != 0;
            const bool base = b.tfrag && tfrag && zon && b.rk.zwrite != 0 && (g_tdebug & 2) == 0 && (fld(b.key.prim, 6, 1) == 0 || (b.key.alpha & 0xffu) == 0x44u);
            bool safe = base;
            bool any = false;
            for (size_t r = r0; safe && r < tranges.size() && tranges[r].batch == bi; ++r) {
                safe = tranges[r].opaque;
                any = true;
            }
            if (!safe || !any) {
                if (base && zt == 2 && sky_prepass_on() && (g_tdebug & 4) == 0)
                    for (size_t r = r0; !prepass && r < tranges.size() && tranges[r].batch == bi; ++r) prepass = tranges[r].opaque && !tranges[r].pass2 && tranges[r].count != 0;
                if (!prepass) sky_flush();
            }
        }
        bind_path(cpu_batch ? 2 : b.tfrag ? 1 : 0);
        if (b.tfrag || cpu_batch) ++g_tbatches;
        else ++g_batches;
        const int dbg = (b.tfrag || cpu_batch) ? g_tdebug : g_debug;  // (the tfrags' debug bits: RAC1_WIIU_TFRAG_DEBUG)
        const bool grey = (dbg & 2) != 0;
        const int shade = grey ? 3 : (dbg & 4096) != 0 ? 1 : (dbg & 8192) != 0 ? 2 : g_render_shade;
        const mrpwb::Key& k = b.key;
        const mrpwb::RKey& rk = b.rk;
        if (grey) GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
        else gs::set_blend_gx2(k.prim, k.alpha);
        // the depth: the GS's GEQUAL / GREATER on the host's depth as LEQUAL / LESS; no test: no writes (as GL)
        const uint32_t ztst = fld(k.test, 17, 2);
        const bool ztest = db != nullptr && fld(k.test, 16, 1) != 0 && ztst != 1 && (dbg & 1) == 0;
        const bool zwrite = rk.zwrite != 0;
        const GX2CompareFunction zf = ztst == 0 ? GX2_COMPARE_FUNC_NEVER : ztst == 2 ? GX2_COMPARE_FUNC_LEQUAL : GX2_COMPARE_FUNC_LESS;
        PixelBlock pb{};
        pb.fog_col[0] = static_cast<float>(rk.fogcol & 0xff) / 255.0f;
        pb.fog_col[1] = static_cast<float>((rk.fogcol >> 8) & 0xff) / 255.0f;
        pb.fog_col[2] = static_cast<float>((rk.fogcol >> 16) & 0xff) / 255.0f;
        pb.a[1] = shade;
        pb.a[2] = (rk.fogcol >> 24) & 1 ? 1 : 0;
        pb.a[3] = grey ? 1 : 0;
        const bool items = merged && !b.tfrag && !cpu_batch;
        pb.b[0] = items && mrpwm::mode_units(g_merge) ? 1 : 0;
        if (items && mrpwm::mode_units(g_merge)) bind_units(b);
        if (cpu_batch) {
            const GX2Texture* ct = sky_texture(L, k.bucket);
            if (g_ttex_ok) {
                GX2SetPixelTexture(ct, g_ttex_loc);
                GX2SetPixelSampler(&g_samplers[k.sampler & 15u], g_ttex_loc);
            }
            cur_bucket = -2;
            cur_sampler = ~0u;
        }
        // the batch's shaders (a pass's): the fast pair (Gx2Perf::fast; not with the shade debug nor the grey test - mrp_world.frag's), else
        // the path's own vertex shader and pixel shader build
        const int sp = (b.tfrag || cpu_batch) ? 1 : 0;
        // ((2026-12-26) RAC1_WIIU_PACKED: the merged draws whose units are bound, every draw of the batch one the packed pair says)
        const bool packed = items && mrpwm::mode_units(g_merge) && dbg == 0 && bi < g_mg.plan.batch_packed.size() && g_mg.plan.batch_packed[bi] != 0 && packed_pair(true) != nullptr;
        if (packed) ++g_pbatches;
        const GX2VertexShader* own_vs = (b.tfrag || cpu_batch) ? g_tsh.vertexShader : g_sh.vertexShader;
        auto use_shaders = [&](bool at) {
            SecTimer sec_(4);
            if (b.tfrag && tvs) {  // ((2026-10-30) the tfrags' vertex shader's pairs: without the alpha test when Gx2Perf::nokill says so)
                const int o = g_tvx.one;
                const WHBGfxShaderGroup& p = g_tvx.sh[o + (!at && g_gx2_perf.nokill && g_tvx.ok[o + 1] ? 1 : 0)];
                use_vs(p.vertexShader);
                use_ps(p.pixelShader);
                return;
            }
            if (const WHBGfxShaderGroup* fp = shade == 0 && !grey ? (packed ? packed_pair(at) : fast_pair(sp, at)) : nullptr) {
                use_vs(fp->vertexShader);
                use_ps(fp->pixelShader);
            } else {
                use_vs(own_vs);
                use_ps(variant_ps(sp, at));
            }
        };
        auto set_p1_at = [&](bool at) {
            if (g_gx2_perf.p2_cull && b.ate && !grey) use_shaders(at);
        };
        // pass 1: the passing pixels of the draws whose alpha test is on (their mode in draw_flags), every pixel of the others - by the
        // build without the alpha test when none of the batch's draws tests (Batch::ate; grey: the test off) and Gx2Perf says so
        use_shaders(b.ate && !grey);
        GX2SetDepthOnlyControl(ztest ? TRUE : FALSE, ztest && zwrite ? TRUE : FALSE, zf);
        pb.a[0] = 1;
        set_pixel(pb);
        if (prepass) {  // ((2026-10-31) RAC1_WIIU_SKY_PREPASS: the opaque ranges' depth alone, the sky, then this batch's state again)
            set_mask(none);
            GX2SetDepthOnlyControl(TRUE, TRUE, GX2_COMPARE_FUNC_LEQUAL);
            const uint64_t before = g_tdraws;
            draw_tfrag(b, bi, r0, false, set_p1_at, true);
            g_sky_late.prepass_ranges += g_tdraws - before;
            set_mask(GX2_CHANNEL_MASK_RGBA);
            wiiu_gpu_submark(kSmTfrag1);
            sky_drew_world = true;
            ++g_sky_late.prepass;
            sky_flush();
            bind_path(1);
            gs::set_blend_gx2(k.prim, k.alpha);
            use_shaders(b.ate && !grey);
            GX2SetDepthOnlyControl(ztest ? TRUE : FALSE, ztest && zwrite ? TRUE : FALSE, zf);
            set_pixel(pb);
        }
        if (cpu_batch) {
            GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, b.count, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_scache.ib) + b.first, 0, 1);
            ++g_tdraws;
            g_ttris += b.count / 3;
            drawn();
        } else if (b.tfrag) draw_tfrag(b, bi, r0, false, set_p1_at);
        else if (items) draw_items(b, bi, false, set_p1_at);
        else
            for (uint32_t i = b.first; i < b.first + b.count; ++i) draw_one(b, i, false, set_p1_at);
        wiiu_gpu_submark((b.tfrag || cpu_batch) ? kSmTfrag1 : kSmTies1);  // (RAC1_WIIU_GPU_TIME=2: the GPU's time by pass, wiiu_gfx.cpp)
        sky_drew_world = true;
        // pass 2: the failing ones as AFAIL says (RKey::pass2: 1 FB_ONLY the colour with alpha, 2 ZB_ONLY the depth, 3 RGB_ONLY the
        // colour without alpha)
        bool has_p2 = rk.pass2 != 0 && !one_pass && !grey;
        if (has_p2 && g_gx2_perf.p2_cull && !cpu_batch) {
            has_p2 = false;
            if (b.tfrag) {
                const bool whole = (g_tdebug & 4) != 0;
                if (whole) has_p2 = true;
                else
                    for (size_t r = r0; r < tranges.size() && tranges[r].batch == bi; ++r)
                        if (tranges[r].pass2) {
                            has_p2 = true;
                            break;
                        }
            } else if (items) {
                const mrpwm::Plan& P = g_mg.plan;
                if (bi + 1 < P.batch_items.size())
                    for (uint32_t q = P.batch_items[bi]; q < P.batch_items[bi + 1]; ++q)
                        if (P.items[q].pass2) {
                            has_p2 = true;
                            break;
                        }
            } else {
                for (uint32_t i = b.first; i < b.first + b.count; ++i)
                    if (cmds[8 * static_cast<size_t>(draws[i].base_instance) + 6] != 0) {
                        has_p2 = true;
                        break;
                    }
            }
        }
        if (has_p2 && g_sky_late.pending) {  // (the late sky before a second pass: its pixels blend with what lies behind them)
            sky_flush();
            bind_path(cpu_batch ? 2 : b.tfrag ? 1 : 0);
            gs::set_blend_gx2(k.prim, k.alpha);
        }
        if (has_p2) {
            const uint32_t afail = rk.pass2;
            const GX2CompareFunction zf2 = g_gx2_perf.p2_less && !(afail == 2 && zwrite) && zf == GX2_COMPARE_FUNC_LEQUAL ? GX2_COMPARE_FUNC_LESS : zf;
            use_shaders(true);
            GX2SetDepthOnlyControl(ztest ? TRUE : FALSE, ztest && afail == 2 && zwrite ? TRUE : FALSE, zf2);
            set_mask(afail == 2 ? none : afail == 3 ? GX2_CHANNEL_MASK_RGB : GX2_CHANNEL_MASK_RGBA);
            pb.a[0] = 2;
            set_pixel(pb);
            if (cpu_batch) {
                GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, b.count, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_scache.ib) + b.first, 0, 1);
                ++g_tdraws;
                g_ttris += b.count / 3;
                drawn();
            } else if (b.tfrag) draw_tfrag(b, bi, r0, true, set_p1_at);
            else if (items) draw_items(b, bi, true, set_p1_at);
            else
                for (uint32_t i = b.first; i < b.first + b.count; ++i) draw_one(b, i, true, set_p1_at);
            set_mask(GX2_CHANNEL_MASK_RGBA);
            wiiu_gpu_submark((b.tfrag || cpu_batch) ? kSmTfrag2 : kSmTies2);
        }
    }

    sky_flush();  // (every batch a leading tfrag one: the sky after them)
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
        std::printf("[wiiu] mrp_world_gx2: last 120 calls: %.1f draw commands, %.1f GX2 draws (merged: mode %d, %llu calls), %.1f triangles, %.1f uniform blocks "
                    "written, %.1f batches, %.2f ms CPU a call (the merge's plan and writing %.2f); %llu batches refused, %llu skipped (not the GPU path's); %zu "
                    "instances; the last plan: %zu items, %zu instanced (%zu instances), %zu lone (%zu conflicts), %zu indices copied\n",
                    static_cast<double>(g_cmds) / 120.0, static_cast<double>(g_draws) / 120.0, g_merge, static_cast<unsigned long long>(g_merged_calls),
                    static_cast<double>(g_tris) / 120.0, static_cast<double>(g_blocks) / 120.0, static_cast<double>(g_batches) / 120.0, g_cpu_ms / 120.0,
                    g_plan_ms / 120.0, static_cast<unsigned long long>(g_refused), static_cast<unsigned long long>(g_skipped), insts.size(), g_mg.plan.items.size(),
                    g_mg.plan.instanced, g_mg.plan.instanced_insts, g_mg.plan.conflicts + g_mg.plan.unmatched, g_mg.plan.conflicts, g_mg.plan.copied);
        std::printf("[wiiu] mrp_world_gx2: the merged draws' plan (RAC1_WIIU_PLAN_AHEAD): %llu made by the second half's core (%.2f ms each), %llu of them "
                    "used; %llu made by the main thread (%.2f ms each)\n",
                    static_cast<unsigned long long>(g_ahead.made), g_ahead.made > 0 ? g_ahead.ms / static_cast<double>(g_ahead.made) : 0.0,
                    static_cast<unsigned long long>(g_ahead.used), static_cast<unsigned long long>(g_ahead.main),
                    g_ahead.main > 0 ? g_ahead.main_ms / static_cast<double>(g_ahead.main) : 0.0);
        std::printf("[wiiu] mrp_world_gx2: sections, ms a call: the merged plan's sync %.2f, tfrag draws %.2f, the late sky %.2f, merged items %.2f "
                    "(the shaders' changes %.2f, inside the others), the rest %.2f\n",
                    g_sec[0] / 120.0, g_sec[1] / 120.0, g_sec[2] / 120.0, g_sec[3] / 120.0, g_sec[4] / 120.0,
                    (g_cpu_ms - g_sec[0] - g_sec[1] - g_sec[2] - g_sec[3]) / 120.0);
        for (double& v : g_sec) v = 0.0;
        g_ahead.made = g_ahead.used = g_ahead.main = 0;
        g_ahead.ms = g_ahead.main_ms = 0.0;
        if (g_tready)
            std::printf("[wiiu] mrp_world_gx2: tfrag, last 120 calls: %.1f draws, %.1f triangles, %.1f batches; %llu frames: %.0f vertices, the CPU route %.2f ms "
                        "(the most %.2f ms); geometry ring wraps %llu\n",
                        static_cast<double>(g_tdraws) / 120.0, static_cast<double>(g_ttris) / 120.0, static_cast<double>(g_tbatches) / 120.0,
                        static_cast<unsigned long long>(g_tframes), g_tframes != 0 ? static_cast<double>(g_tverts) / static_cast<double>(g_tframes) : 0.0,
                        g_tframes != 0 ? g_troute_ms / static_cast<double>(g_tframes) : 0.0, g_troute_max, static_cast<unsigned long long>(g_gring_wraps));
        if (gx2_packed() != 0)
            std::printf("[wiiu] mrp_world_gx2: packed shaders (RAC1_WIIU_PACKED=%d), last 120 calls: %llu of %llu ties' / shrubs' batches, the terrain in %llu calls\n",
                        gx2_packed(), static_cast<unsigned long long>(g_pbatches), static_cast<unsigned long long>(g_batches), static_cast<unsigned long long>(g_pterrain));
        g_pbatches = g_pterrain = 0;
        std::fflush(stdout);
        g_draws = g_batches = g_tris = g_cmds = g_blocks = g_merged_calls = 0;
        g_plan_ms = 0.0;
        if (g_sky_late.late + g_sky_late.early != 0) {
            std::printf("[wiiu] mrp_world_gx2: late sky, last 120 calls: %llu after the tfrags' first pass, %llu first; %llu of the late ones after the depth pre-pass "
                        "(%.1f ranges a call, RAC1_WIIU_SKY_PREPASS)\n", static_cast<unsigned long long>(g_sky_late.late), static_cast<unsigned long long>(g_sky_late.early),
                        static_cast<unsigned long long>(g_sky_late.prepass), g_sky_late.prepass != 0 ? static_cast<double>(g_sky_late.prepass_ranges) / static_cast<double>(g_sky_late.prepass) : 0.0);
            g_sky_late.late = g_sky_late.early = g_sky_late.prepass = g_sky_late.prepass_ranges = 0;
        }
        if (g_tvx.frames != 0) {
            std::printf("[wiiu] mrp_world_gx2: tfrag vertex shader, %llu frames: %.0f corners, %.0f vertices shaded (%s), %.1f KB of block, %.3f ms sending (tables, corners) a frame; %llu frames by the one-set pairs\n",
                        static_cast<unsigned long long>(g_tvx.frames), static_cast<double>(g_tvx.corners) / static_cast<double>(g_tvx.frames),
                        static_cast<double>(g_tvx.verts) / static_cast<double>(g_tvx.frames), g_tcache.ib != nullptr ? "indexed, RAC1_WIIU_TFRAG_IDX" : "a corner each",
                        static_cast<double>(g_tvx.block_bytes) / 1024.0 / static_cast<double>(g_tvx.frames), g_tvx.ms / static_cast<double>(g_tvx.frames),
                        static_cast<unsigned long long>(g_tvx.one_frames));
            g_tvx.frames = g_tvx.corners = g_tvx.verts = g_tvx.block_bytes = g_tvx.one_frames = 0;
            g_tvx.ms = 0.0;
        }
        g_tdraws = g_ttris = g_tbatches = g_tframes = g_tverts = 0;
        g_troute_ms = g_troute_max = 0.0;
        g_cpu_ms = 0.0;
    }
}


// orig: (host) see mrp_world_gx2.h: the frame's sky batches (Batch::sky, in their order: the CPU path's vertices / indices of the frame,
// mrpwb::FrameView::cpu_*) as the PC's draw_frame draws them - the GS's blending (PRIM ABE + ALPHA), the sky asset's texture (its bucket,
// Key::bucket / sampler), the alpha test's passes, the world's projection with the depth clamped to the far plane (mrp_sky.vert) - but the
// depth: the PC tests the sky at the far plane against the cleared depth (its GEQUAL / ALWAYS pass, GREATER / NEVER fail) and writes the
// value that is there; here the test and the writes are off, the batches whose test would fail not drawn. The depth function stays LEQUAL,
// the world's: no change of its direction, the depth buffer's hierarchical Z untouched (nothing read or written)

// orig: (host) see mrp_world_gx2.h
void mrp_world_gx2_draw_sky(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp) {
    if (sky_late_on() && db != nullptr && g_ready && g_sready && g_wiiu_sky && cb != nullptr) {
        g_sky_late.pending = true;
        g_sky_late.cb = cb;
        g_sky_late.db = db;
        g_sky_late.vp = vp;
        return;
    }
    sky_draw_impl(cb, db, vp, false);
}

// orig: (host) see mrp_world_gx2.h
void mrp_world_gx2_sky_flush() {
    if (!g_sky_late.pending) return;
    g_sky_late.pending = false;
    ++g_sky_late.early;
    sky_draw_impl(g_sky_late.cb, g_sky_late.db, g_sky_late.vp, true);  // (as mrp_world_gx2_draw's guard: nothing drawn yet)
}

namespace {
// ((2026-11-01) the GPU's pixels) the sky's batches once a level on the log: per batch its kind (a host shell / the CPU path's), triangles,
// blending, test, texture word, its texture's size and texels' alphas (0, below 0x80, 0x80 and up) and its vertices' alphas - what the
// pixels it costs could be spared by
void sky_info(const mrpwb::FrameView& F, const mrpwb::LevelView& L) {
    // (testing, RAC1_WIIU_SKY_INFO=1. Until 2026-12-27 always: sixty lines, up to eight times a level, each time a frame of 45 - 60 ms)
    static const bool on = std::getenv("RAC1_WIIU_SKY_INFO") != nullptr && std::atoi(std::getenv("RAC1_WIIU_SKY_INFO")) != 0;
    if (!on) return;
    static uint64_t told = ~0ull;
    static int frames = 0, prints = 0;
    static size_t last_n = 0;
    if (told != L.loads) frames = prints = 0, last_n = 0;
    told = L.loads;
    if (++frames < 2 || prints >= 8) return;  // (from the level's second sky frame: the first may lack a shell)
    size_t nb = 0;
    for (const mrpwb::Batch& b : *F.batches) nb += b.sky && !b.gpu && !b.tfrag ? 1 : 0;
    if (nb == last_n) return;  // (again when the count changes: the CPU path's batches come and go)
    last_n = nb;
    ++prints;
    int n = 0;
    for (const mrpwb::Batch& b : *F.batches) {
        if (!b.sky || b.gpu || b.tfrag) continue;
        uint32_t count = b.count, va_min = 255, va_max = 0, word = 0;
        const std::vector<mrpwb::GpuV>* vs = nullptr;
        const mrpwb::GpuV* v0 = nullptr;
        std::vector<uint32_t> ix;
        if (b.host >= 0 && F.sky_host != nullptr && static_cast<size_t>(b.host) < F.sky_host->size() && F.sky_host_verts != nullptr) {
            const mrpwb::SkyHostDraw& d = (*F.sky_host)[static_cast<size_t>(b.host)];
            count = d.count;
            word = d.word;
            vs = F.sky_host_verts;
            for (uint32_t i = 0; i < d.count; ++i) ix.push_back(d.first + i);
        } else if (F.cpu_idx != nullptr && F.cpu_verts != nullptr) {
            vs = F.cpu_verts;
            for (uint32_t i = 0; i < b.count && b.first + i < F.cpu_idx->size(); ++i) ix.push_back((*F.cpu_idx)[b.first + i]);
        }
        float bx0 = 9.0f, by0 = 9.0f, bx1 = -9.0f, by1 = -9.0f;  // (the CPU path's: its corners' NDC box, those in front)
        for (uint32_t i : ix)
            if (vs != nullptr && i < vs->size()) {
                v0 = &(*vs)[i];
                va_min = std::min<uint32_t>(va_min, v0->rgba[3]);
                va_max = std::max<uint32_t>(va_max, v0->rgba[3]);
                if (b.host < 0) {
                    word = v0->word;
                    const float* A = g_gx2_view.vp;
                    float q[4];
                    for (int r = 0; r < 4; ++r) q[r] = A[r] * v0->wp[0] + A[4 + r] * v0->wp[1] + A[8 + r] * v0->wp[2] + A[12 + r] * v0->wp[3];
                    if (q[3] > 0.0f) {
                        bx0 = std::min(bx0, q[0] / q[3]);
                        bx1 = std::max(bx1, q[0] / q[3]);
                        by0 = std::min(by0, q[1] / q[3]);
                        by1 = std::max(by1, q[1] / q[3]);
                    }
                }
            }
        uint32_t w = 0, h = 0, a0 = 0, alow = 0, ahigh = 0;
        const std::vector<uint32_t>* px = nullptr;
        if (b.key.bucket >= 0 && mrpwb::built_bucket(static_cast<size_t>(b.key.bucket), w, h, px) && px != nullptr)
            for (uint32_t t : *px) {
                const uint8_t a = reinterpret_cast<const uint8_t*>(&t)[3];
                ++(a == 0 ? a0 : a < 0x80 ? alow : ahigh);
            }
        std::printf("[wiiu] mrp_world_gx2: sky info, level %d batch %d: %s, %u corners, prim %llx alpha %llx test %llx, word %08x, bucket %d (%u x %u: alpha 0 %u, "
                    "below 0x80 %u, 0x80+ %u), vertex alpha %u..%u, pass2 %u, NDC box %.2f %.2f .. %.2f %.2f\n",
                    L.id, n++, b.host >= 0 ? "host shell" : "cpu", count, static_cast<unsigned long long>(b.key.prim), static_cast<unsigned long long>(b.key.alpha),
                    static_cast<unsigned long long>(b.key.test), word, b.key.bucket, w, h, a0, alow, ahigh, va_min, va_max, b.rk.pass2, bx0, by0, bx1, by1);
        if (v0 != nullptr)
            std::printf("[wiiu] mrp_world_gx2:   its last corner: wp %g %g %g, stq %g %g %g, lodq %g, rgba %02x %02x %02x %02x, layer %u, state %08x %08x; the texel in the middle %08x\n",
                        v0->wp[0], v0->wp[1], v0->wp[2], v0->stq[0], v0->stq[1], v0->stq[2], v0->lodq, v0->rgba[0], v0->rgba[1], v0->rgba[2], v0->rgba[3], v0->layer,
                        v0->state[0], v0->state[1], px != nullptr && !px->empty() ? (*px)[static_cast<size_t>(h / 2) * w + w / 2] : 0u);
    }
    std::fflush(stdout);
}

// orig: (host) the sky's batches (`late`: after the leading tfrag passes, its depth test on at the cleared depth - SkyLate)
void sky_draw_impl(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp, bool late) {
    if (!g_ready || !g_sready || !g_wiiu_sky || cb == nullptr) return;
    const auto t0 = std::chrono::steady_clock::now();
    mrpwb::FrameView F;
    mrpwb::LevelView L;
    if (!mrpwb::frame_view(F) || !mrpwb::level_view(L) || F.cpu_verts == nullptr || F.cpu_idx == nullptr) return;
    const std::vector<mrpwb::Batch>& batches = *F.batches;
    const std::vector<mrpwb::GpuV>& sv = *F.cpu_verts;
    const std::vector<uint32_t>& si = *F.cpu_idx;
    bool any_cpu = false, any_host = false;  // ((2026-10-28) the host sky's shells: Batch::host, drawn from the model's static corners)
    for (const mrpwb::Batch& b : batches)
        if (b.sky) (b.host >= 0 ? any_host : any_cpu) = true;
    if (sv.empty() || si.empty()) any_cpu = false;
    if (!any_cpu && !any_host) return;
    if (sky_textures_tile(F, L)) {  // ((2026-11-01) RAC1_WIIU_SKY_TILED: GX2CopySurface changed the GPU's state - the context set again)
        GX2ContextState* ctx = cb != WHBGfxGetDRCColourBuffer() ? WHBGfxGetTVContextState() : WHBGfxGetDRCContextState();
        if (ctx != nullptr) GX2SetContextState(ctx);
    }
    sky_info(F, L);
    ++g_scalls;
    ring_gpu_invalidate();  // (Gx2Perf::ub_bulk: the blocks' GPU caches once for the call, before its first draw)
    if (F.serial != g_slast_serial) {  // (the log's: per frame)
        g_slast_serial = F.serial;
        ++g_sframes;
        g_sprep_ms += F.sky_ms;
    }
    // the frame's vertices / indices into the sky's ring (one allocation) and its frame block, by the frame's first call
    if (any_cpu && (F.serial != g_scache.serial || g_sring_wraps != g_scache.swraps || g_scache.vb == nullptr)) {
        const uint32_t vbytes = static_cast<uint32_t>(sv.size() * sizeof(mrpwb::GpuV));
        const uint32_t at_i = (vbytes + GX2_VERTEX_BUFFER_ALIGNMENT - 1) & ~(GX2_VERTEX_BUFFER_ALIGNMENT - 1);
        const uint32_t ibytes = static_cast<uint32_t>(si.size() * sizeof(uint32_t));
        g_scache = SkyCache{};
        g_scache.serial = F.serial;
        auto* p = static_cast<uint8_t*>(sky_alloc(at_i + ibytes));
        if (p != nullptr) {
            std::memcpy(p, sv.data(), vbytes);
            cpu_indices(reinterpret_cast<uint32_t*>(p + at_i), si.data(), si.size());
            GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, p, at_i + ibytes);
            g_scache.vb = p;
            g_scache.ib = p + at_i;
            g_scache.nverts = static_cast<uint32_t>(sv.size());
            g_scache.nidx = static_cast<uint32_t>(si.size());
        } else if (g_srefused++ < 4) {
            std::printf("[wiiu] mrp_world_gx2: sky: %u bytes of vertices / indices: more than the ring's %u\n", at_i + ibytes, kSkyRingBytes);
        }
        g_scache.swraps = g_sring_wraps;
    }
    auto frame_block = [&] {
        TfragFrameBlock fb{};
        std::memcpy(fb.vp, g_gx2_view.vp, sizeof fb.vp);  // (mrp_world_view_proj at the prepare: gx2_draw_view_take)
        return block_of(&fb, sizeof fb, g_sframe_loc.size);
    };
    if (g_scache.frame == nullptr || g_scache.wraps != g_ring_wraps) {
        g_scache.frame = frame_block();
        g_scache.wraps = g_ring_wraps;
    }
    if (g_scache.frame == nullptr || (any_cpu && g_scache.vb == nullptr && !any_host)) return;
    if (g_scache.vb == nullptr) any_cpu = false;
    const bool host_ok = any_host && g_hok[0] && F.sky_host != nullptr && sky_host_vb(F);

    // GX2's state for the call (the world's, mrp_world_gx2_draw: the same viewport, scissor, no culling, the GS's alpha test in the shader)
    const int win_w = static_cast<int>(cb->surface.width), win_h = static_cast<int>(cb->surface.height);
    GX2SetColorBuffer(cb, GX2_RENDER_TARGET_0);
    if (db != nullptr) GX2SetDepthBuffer(db);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
    GX2SetViewport(static_cast<float>(vp.x), static_cast<float>(win_h - vp.y - vp.h), static_cast<float>(vp.w), static_cast<float>(vp.h), 0.0f, 1.0f);
    // (the scissor the game's frame: the clipper keeps a primitive whole inside its guard band, past the viewport - the sky's triangles,
    // as wide as the view, were drawn into the bars beside the 4:3 frame on the console, 2026-10-28)
    if (g_gx2_perf.pixels_off) GX2SetScissor(static_cast<uint32_t>(win_w / 2), static_cast<uint32_t>(win_h / 2), 8, 8);
    else GX2SetScissor(static_cast<uint32_t>(std::max(0, vp.x)), static_cast<uint32_t>(std::max(0, win_h - vp.y - vp.h)), static_cast<uint32_t>(vp.w), static_cast<uint32_t>(vp.h));
    GX2SetRasterizerClipControlEx(TRUE, TRUE, FALSE);  // (the shader puts the depth inside the far plane: nothing clipped there)
    GX2SetDepthOnlyControl(late ? TRUE : FALSE, FALSE, GX2_COMPARE_FUNC_LEQUAL);
    if (late)  // (every pixel at the cleared depth 1: LEQUAL passes where nothing was drawn)
        GX2SetViewport(static_cast<float>(vp.x), static_cast<float>(win_h - vp.y - vp.h), static_cast<float>(vp.w), static_cast<float>(vp.h), 1.0f, 1.0f);
    const auto none = static_cast<GX2ChannelMask>(0);
    auto set_mask = [&](GX2ChannelMask m) { GX2SetTargetChannelMasks(m, none, none, none, none, none, none, none); };
    set_mask(GX2_CHANNEL_MASK_RGBA);
    GX2SetShaderMode(g_ssh.vertexShader->mode);
    GX2SetFetchShader(&g_sfetch[(g_sdebug & 1024) != 0 ? 1 : 0]);
    GX2SetVertexShader(g_ssh.vertexShader);
    GX2SetPixelShader(g_ssh.pixelShader);
    const GX2PixelShader* cur_ps = g_ssh.pixelShader;  // (its own or the build without the alpha test, Gx2Perf::nokill)
    const GX2VertexShader* cur_vs = g_ssh.vertexShader;  // (its own or a fast pair's, Gx2Perf::fast)
    auto use_ps = [&](const GX2PixelShader* ps) {
        if (ps == cur_ps) return;
        GX2SetPixelShader(ps);
        cur_ps = ps;
    };
    // (2026-10-28) a pass's shaders: the fast pair (Gx2Perf::fast; not with the shade debug nor the grey test), else its own vertex shader
    // and its own pixel shader or the build without the alpha test (`at` false, Gx2Perf::nokill)
    auto use_shaders = [&](bool at, bool plain) {
        const WHBGfxShaderGroup* fp = plain ? fast_pair(2, at) : nullptr;
        const GX2VertexShader* vs = fp != nullptr ? fp->vertexShader : g_ssh.vertexShader;
        if (vs != cur_vs) {
            GX2SetVertexShader(vs);
            cur_vs = vs;
        }
        use_ps(fp != nullptr ? fp->pixelShader : g_gx2_perf.nokill && g_sps_noat != nullptr && !at ? g_sps_noat : g_ssh.pixelShader);
    };
    // (the CPU path's vertices and frame block, or a host shell's: its static corners, the world's view-projection x its matrix)
    int bound = -1;  // (0 the CPU path's, 1 a host shell's)
    auto bind_cpu = [&] {
        if (bound == 0) return;
        GX2SetAttribBuffer(0, g_scache.nverts * static_cast<uint32_t>(sizeof(mrpwb::GpuV)), sizeof(mrpwb::GpuV), g_scache.vb);
        GX2SetVertexUniformBlock(g_sframe_loc.loc, g_sframe_loc.size, g_scache.frame);
        bound = 0;
    };
    auto bind_host = [&](const mrpwb::SkyHostDraw& d) -> bool {
        TfragFrameBlock fb{};
        const float* A = g_gx2_view.vp;  // (column-major; the shell's columns x, y, z - a direction, w 0 - and (0, 0, 0, 1))
        const float S[16] = {d.m[0], d.m[1], d.m[2], 0.0f, d.m[4], d.m[5], d.m[6], 0.0f, d.m[8], d.m[9], d.m[10], 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) {
                float acc = 0.0f;
                for (int k = 0; k < 4; ++k) acc += A[k * 4 + r] * S[c * 4 + k];
                fb.vp[c * 4 + r] = acc;
            }
        void* blk = block_of(&fb, sizeof fb, g_sframe_loc.size);
        if (blk == nullptr) return false;
        if (bound != 1) GX2SetAttribBuffer(0, g_shost.n * static_cast<uint32_t>(sizeof(mrpwb::GpuV)), sizeof(mrpwb::GpuV), g_shost.vb);
        GX2SetVertexUniformBlock(g_sframe_loc.loc, g_sframe_loc.size, blk);
        bound = 1;
        return true;
    };
    // the host pairs (g_hsh) as use_shaders picks the sky's own: the fast pair, else the main one or its build without the alpha test
    auto use_host_shaders = [&](bool at, bool plain, bool notex = false, bool kill0 = false, const mrpwb::SkyHostDraw* uterms = nullptr) {
        int k = 0;
        if (plain && g_gx2_perf.fast) k = !at && g_gx2_perf.nokill && g_hok[3] ? 3 : g_hok[2] ? 2 : 0;
        if (k == 3 && notex && g_hok[4]) k = 4;  // ((2026-11-01) RAC1_WIIU_SKY_NOTEX)
        else if (k == 3 && kill0 && g_hok[5]) k = 5;  // ((2026-11-01) RAC1_WIIU_SKY_KILL0)
        if (uterms != nullptr && (k == 3 || k == 4) && g_hok[k + 3]) {  // ((2026-11-01) RAC1_WIIU_SKY_UTERMS: the terms' block)
            k += 3;
            const SkyTermsBlock tb = fast_terms_cpu(uterms->word, uterms->layer, uterms->state[0]);
            if (void* blk = block_of(&tb, sizeof tb, sizeof tb)) GX2SetPixelUniformBlock(g_hterms_loc[k], sizeof tb, blk);
            else k -= 3;
        }
        if (k == 0 && !at && g_gx2_perf.nokill && g_hok[1]) k = 1;
        const WHBGfxShaderGroup& g = g_hsh[k];
        if (g.vertexShader != cur_vs) {
            GX2SetVertexShader(g.vertexShader);
            cur_vs = g.vertexShader;
        }
        use_ps(g.pixelShader);
    };

    static const bool one_pass = std::getenv("RAC1_MRPW_ONEPASS") != nullptr;  // (testing: the failing pixels not drawn, as the world's)
    const GX2Texture* cur_tex = nullptr;
    uint32_t cur_sampler = ~0u, draws_this_call = 0;
    auto draw = [&](const mrpwb::Batch& b) {
        if ((g_sdebug & 2048) != 0 && draws_this_call++ > 0) return;  // (testing: one draw a call)
        if (b.host >= 0) {  // (a host shell's run: its corners in order, three a triangle)
            const mrpwb::SkyHostDraw& d = (*F.sky_host)[static_cast<size_t>(b.host)];
            static bool told = false;
            if (!told) {
                told = true;
                std::printf("[wiiu] mrp_world_gx2: first sky host draw: corners %u from %u, bucket %d, prim %llx alpha %llx test %llx; matrix x %g %g %g y %g %g %g "
                            "z %g %g %g; word %08x state %08x %08x\n",
                            d.count, d.first, b.key.bucket, static_cast<unsigned long long>(b.key.prim), static_cast<unsigned long long>(b.key.alpha),
                            static_cast<unsigned long long>(b.key.test), d.m[0], d.m[1], d.m[2], d.m[4], d.m[5], d.m[6], d.m[8], d.m[9], d.m[10], d.word, d.state[0],
                            d.state[1]);
                std::fflush(stdout);
            }
            GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, d.count, d.first, 1);
            ++g_sdraws;
            ++g_shost_draws;
            g_stris += d.count / 3;
            return;
        }
        static bool dumped = false;
        if (!dumped && b.count >= 3) {  // (the first sky draw's data, on the log: what the GPU reads)
            dumped = true;
            const uint32_t* ix = static_cast<const uint32_t*>(g_scache.ib) + b.first;
            const mrpwb::GpuV& g = sv[ix[0]];
            std::printf("[wiiu] mrp_world_gx2: first sky draw: %u indices from %u (%u %u %u), bucket %d sampler %u, prim %llx alpha %llx test %llx; vertex %u: wp %g %g %g "
                        "%g stq %g %g %g rgba %02x%02x%02x%02x word %08x state %08x %08x\n",
                        b.count, b.first, ix[0], ix[1], ix[2], b.key.bucket, b.key.sampler, static_cast<unsigned long long>(b.key.prim),
                        static_cast<unsigned long long>(b.key.alpha), static_cast<unsigned long long>(b.key.test), ix[0], g.wp[0], g.wp[1], g.wp[2], g.wp[3], g.stq[0],
                        g.stq[1], g.stq[2], g.rgba[0], g.rgba[1], g.rgba[2], g.rgba[3], g.word, g.state[0], g.state[1]);
            std::fflush(stdout);
        }
        GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, b.count, GX2_INDEX_TYPE_U32, static_cast<const uint32_t*>(g_scache.ib) + b.first, 0, 1);
        ++g_sdraws;
        g_stris += b.count / 3;
    };
    for (const mrpwb::Batch& b : batches) {
        if (!b.sky || b.gpu || b.tfrag) continue;
        const bool host = b.host >= 0;
        if (host) {
            if (!host_ok || static_cast<size_t>(b.host) >= F.sky_host->size()) continue;
            const mrpwb::SkyHostDraw& d = (*F.sky_host)[static_cast<size_t>(b.host)];
            if (static_cast<uint64_t>(d.first) + d.count > g_shost.n) {
                if (g_srefused++ < 8) std::printf("[wiiu] mrp_world_gx2: sky host draw refused: first %u count %u (%u corners)\n", d.first, d.count, g_shost.n);
                continue;
            }
        } else if (!any_cpu || static_cast<uint64_t>(b.first) + b.count > g_scache.nidx) {
            if (any_cpu && g_srefused++ < 8) std::printf("[wiiu] mrp_world_gx2: sky batch refused: first %u count %u (%u indices)\n", b.first, b.count, g_scache.nidx);
            continue;
        }
        const mrpwb::Key& k = b.key;
        const mrpwb::RKey& rk = b.rk;
        // (the PC's depth test at the far plane, against the cleared depth: NEVER and GREATER - the host's LESS - fail; testing, debug bit 16:
        // drawn anyway)
        const uint32_t ztst = fld(k.test, 17, 2);
        if (fld(k.test, 16, 1) != 0 && (ztst == 0 || ztst == 3) && (g_sdebug & 16) == 0) {
            ++g_snever;
            continue;
        }
        ++g_sbatches;
        const bool grey = (g_sdebug & 2) != 0;
        const int shade = grey ? 3 : (g_sdebug & 4096) != 0 ? 1 : (g_sdebug & 8192) != 0 ? 2 : g_render_shade;
        // ((2026-11-01) RAC1_WIIU_SKY_OPAQUE / NOTEX) untextured and every vertex's alpha 0x80 and up (a host shell's static corners, the
        // CPU path's this frame's): under ALPHA_1 0x44 the source alone
        bool untex = false, opaque = false, at_mode = true;
        if (sky_opaque_on() || sky_notex_on() || sky_atmode_on()) {
            untex = true;
            at_mode = false;
            uint32_t amin = 255;
            if (host) {
                const mrpwb::SkyHostDraw& d = (*F.sky_host)[static_cast<size_t>(b.host)];
                untex = (d.state[0] & 1u) == 0;
                at_mode = (d.state[0] & 8u) != 0;
                if (untex && F.sky_host_verts != nullptr)
                    for (uint32_t i = d.first; i < d.first + d.count && i < F.sky_host_verts->size(); ++i) amin = std::min<uint32_t>(amin, (*F.sky_host_verts)[i].rgba[3]);
            } else {
                for (uint32_t i = b.first; i < b.first + b.count && i < si.size(); ++i) {
                    const uint32_t v = si[i];
                    if (v >= sv.size()) {
                        untex = false;
                        at_mode = true;
                        break;
                    }
                    untex = untex && (sv[v].state[0] & 1u) == 0;
                    at_mode = at_mode || (sv[v].state[0] & 8u) != 0;
                    amin = std::min<uint32_t>(amin, sv[v].rgba[3]);
                }
            }
            opaque = untex && amin >= 0x80u && fld(k.prim, 6, 1) != 0 && (k.alpha & 0xffu) == 0x44u && rk.pass2 == 0 && sky_opaque_on();
            untex = untex && sky_notex_on();
            if (!sky_atmode_on()) at_mode = true;
        }
        const bool kill0 = host && !untex && fld(k.prim, 6, 1) != 0 && ((k.alpha & 0xffu) == 0x44u || (k.alpha & 0xffu) == 0x48u) && rk.pass2 == 0 && sky_kill0_on();
        if (grey) GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
        else if (opaque) GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);  // (RAC1_WIIU_SKY_OPAQUE: Cs 1 + Cd 0 is Cs)
        else gs::set_blend_gx2(k.prim, k.alpha);
        const GX2Texture* t = sky_texture(L, k.bucket);
        if (t != cur_tex) {
            GX2SetPixelTexture(t, g_stex_loc);
            cur_tex = t;
        }
        if ((k.sampler & 15u) != cur_sampler) {
            cur_sampler = k.sampler & 15u;
            GX2SetPixelSampler(&g_samplers[cur_sampler], g_stex_loc);
        }
        if (host) {
            const mrpwb::SkyHostDraw& d = (*F.sky_host)[static_cast<size_t>(b.host)];
            sky_host_bake(d);
            if (!bind_host(d)) continue;
        } else {
            bind_cpu();
        }
        PixelBlock pb{};
        pb.fog_col[0] = static_cast<float>(rk.fogcol & 0xff) / 255.0f;
        pb.fog_col[1] = static_cast<float>((rk.fogcol >> 8) & 0xff) / 255.0f;
        pb.fog_col[2] = static_cast<float>((rk.fogcol >> 16) & 0xff) / 255.0f;
        pb.a[1] = shade;
        pb.a[2] = (rk.fogcol >> 24) & 1 ? 1 : 0;
        pb.a[3] = grey ? 1 : 0;
        // pass 1: the passing pixels of the draws whose alpha test is on (their mode in draw_flags), every pixel of the others - by the
        // build without the alpha test when none of the batch's draws tests (Batch::ate; grey: the test off) and Gx2Perf says so
        if (host) use_host_shaders(b.ate && at_mode && !grey, shade == 0 && !grey, untex, kill0, sky_uterms_on() ? &(*F.sky_host)[static_cast<size_t>(b.host)] : nullptr);
        else use_shaders(b.ate && at_mode && !grey, shade == 0 && !grey);
        pb.a[0] = 1;
        if (void* blk = block_of(&pb, sizeof pb, g_spixel_loc.size)) GX2SetPixelUniformBlock(g_spixel_loc.loc, g_spixel_loc.size, blk);
        draw(b);
        wiiu_gpu_submark(kSmSky1);  // (RAC1_WIIU_GPU_TIME=2: the GPU's time by pass, wiiu_gfx.cpp)
        // pass 2: the failing ones as AFAIL says (1 FB_ONLY the colour with alpha, 3 RGB_ONLY the colour without alpha; 2 ZB_ONLY the depth
        // alone: nothing here, the depth not written)
        if (rk.pass2 != 0 && rk.pass2 != 2 && !one_pass && !grey) {
            set_mask(rk.pass2 == 3 ? GX2_CHANNEL_MASK_RGB : GX2_CHANNEL_MASK_RGBA);
            if (host) use_host_shaders(true, shade == 0);
            else use_shaders(true, shade == 0);
            pb.a[0] = 2;
            if (void* blk = block_of(&pb, sizeof pb, g_spixel_loc.size)) GX2SetPixelUniformBlock(g_spixel_loc.loc, g_spixel_loc.size, blk);
            draw(b);
            set_mask(GX2_CHANNEL_MASK_RGBA);
            wiiu_gpu_submark(kSmSky2);
        }
    }

    // the state left as the header says (the world's)
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
    set_mask(GX2_CHANNEL_MASK_RGBA);
    GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
    GX2SetRasterizerClipControlEx(TRUE, TRUE, FALSE);
    GX2SetViewport(0.0f, 0.0f, static_cast<float>(win_w), static_cast<float>(win_h), 0.0f, 1.0f);
    GX2SetScissor(0, 0, static_cast<uint32_t>(win_w), static_cast<uint32_t>(win_h));
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);

    g_scpu_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (g_scalls % 120 == 0) {
        std::printf("[wiiu] mrp_world_gx2: sky, last 120 calls: %.1f GX2 draws, %.1f triangles, %.1f batches (%.1f not drawn: their depth test fails at the far "
                    "plane); %llu frames: %zu vertices, the capture and build %.2f ms a frame (game thread and worker), the draws %.3f ms a call; %zu textures (%zu KB), "
                    "%llu refused, ring wraps %llu; host shells: %.1f draws a call (%s), %llu runs' values written again\n",
                    static_cast<double>(g_sdraws) / 120.0, static_cast<double>(g_stris) / 120.0, static_cast<double>(g_sbatches) / 120.0,
                    static_cast<double>(g_snever) / 120.0, static_cast<unsigned long long>(g_sframes), sv.size(),
                    g_sframes != 0 ? g_sprep_ms / static_cast<double>(g_sframes) : 0.0, g_scpu_ms / 120.0, g_stex.made, g_stex.bytes / 1024,
                    static_cast<unsigned long long>(g_srefused), static_cast<unsigned long long>(g_sring_wraps), static_cast<double>(g_shost_draws) / 120.0,
                    any_host ? (host_ok ? "drawn" : "NOT drawn: no shaders or memory") : "none", static_cast<unsigned long long>(g_shost.rebakes));
        std::fflush(stdout);
        g_sdraws = g_stris = g_sbatches = g_snever = g_sframes = g_shost_draws = 0;
        g_sprep_ms = g_scpu_ms = 0.0;
    }
}

}  // namespace

namespace {
// a texture's polygon on a particle's quad (u from its corner 0 toward 1, v toward 2), convex, its points in order
constexpr uint32_t kFxPolyMax = 24;
struct FxPoly {
    void* p = nullptr;    // the points for the GPU (mem_alloc), null: the whole quad
    uint32_t n = 0;
    float part = 1.0f;    // of the quad, what it covers
};
struct FxTexture {
    GX2Texture t{};
    uint32_t top = 255;  // its texels' greatest alpha
    FxPoly poly;
    bool poly_made = false;  // (or tried)
};
struct FxTextures {
    uint64_t loads = ~0ull;
    std::unordered_map<uint64_t, FxTexture> map;
    size_t bytes = 0;
} g_fxtex;

void fx_tex_free() {
    for (auto& [id, t] : g_fxtex.map) {
        tex_free_one(t.t);
        mem_free(t.poly.p);
    }
    g_fxtex = FxTextures{};
}

// orig: (host) ((2026-12-30) RAC1_WIIU_FX_CUT, g_fxq) the polygon of a texture: of 16 directions, how far its texels with some alpha go, each
// with what the bilinear filter makes of it (half a texel round it, and over the other side's edge where the texture repeats), and the
// quad inside them all. Outside of it every pixel's alpha is 0. Not made where it would leave little out, or nothing of the texture shows
void fx_poly_make(const gs::TexImage& ti, FxPoly& out) {
    out = FxPoly{};
    const FxCorners& k = g_fx_corners;
    const int w = ti.w, h = ti.h;
    const double ax = k.s[1] - k.s[0], ay = k.t[1] - k.t[0], bx = k.s[2] - k.s[0], by = k.t[2] - k.t[0], det = ax * by - ay * bx;
    if (!g_fxq_ok || !k.square || w < 4 || h < 4 || std::fabs(det) < 1e-6) return;
    for (int c = 0; c < 4; ++c)  // (the texture once, or a part of it: then what the filter reads past an edge is the other edge at most)
        if (k.s[c] < 0.0f || k.s[c] > 1.0f || k.t[c] < 0.0f || k.t[c] > 1.0f) return;
    constexpr int kDirs = 16;
    double nx[kDirs], ny[kDirs], far[kDirs];
    for (int d = 0; d < kDirs; ++d) {
        nx[d] = std::cos(d * 3.14159265358979 / 8.0);
        ny[d] = std::sin(d * 3.14159265358979 / 8.0);
        far[d] = -1e9;
    }
    auto texel = [&](int x, int y) {
        for (int d = 0; d < kDirs; ++d) {
            const double px = (nx[d] > 0.0 ? x + 1.5 : x - 0.5) / w, py = (ny[d] > 0.0 ? y + 1.5 : y - 0.5) / h;
            far[d] = std::max(far[d], nx[d] * px + ny[d] * py);
        }
    };
    bool any = false;
    for (int y = 0; y < h; ++y) {
        const uint32_t* row = ti.px.data() + static_cast<size_t>(y) * w;
        int a = 0, b = w - 1;
        while (a < w && (row[a] >> 24) == 0) ++a;
        if (a == w) continue;
        while ((row[b] >> 24) == 0) --b;
        any = true;
        for (int dy = -1; dy <= 1; ++dy) {
            if ((dy < 0 && y != h - 1) || (dy > 0 && y != 0)) continue;
            texel(a, y + dy * h);
            texel(b, y + dy * h);
            if (b == w - 1) texel(-1, y + dy * h);
            if (a == 0) texel(w, y + dy * h);
        }
    }
    if (!any) return;
    // the quad in the texture's S and T, cut by each direction in turn
    struct P { double s, t; };
    std::vector<P> poly = {{k.s[0], k.t[0]}, {k.s[1], k.t[1]}, {k.s[3], k.t[3]}, {k.s[2], k.t[2]}}, next;
    for (int d = 0; d < kDirs; ++d) {
        next.clear();
        for (size_t i = 0; i < poly.size(); ++i) {
            const P &p = poly[i], &q = poly[(i + 1) % poly.size()];
            const double dp = nx[d] * p.s + ny[d] * p.t - far[d], dq = nx[d] * q.s + ny[d] * q.t - far[d];
            if (dp <= 0.0) next.push_back(p);
            if ((dp < 0.0 && dq > 0.0) || (dp > 0.0 && dq < 0.0)) {
                const double u = dp / (dp - dq);
                next.push_back({p.s + (q.s - p.s) * u, p.t + (q.t - p.t) * u});
            }
        }
        poly.swap(next);
    }
    double twice = 0.0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const P &p = poly[i], &q = poly[(i + 1) % poly.size()];
        twice += p.s * q.t - q.s * p.t;
    }
    const double part = std::fabs(twice) * 0.5 / std::fabs(det);
    if (poly.size() < 3 || poly.size() > kFxPolyMax || part > 0.97) return;
    out.p = mem_alloc(kFxPolyMax * 8u, 64);
    if (out.p == nullptr) return;
    auto* o = static_cast<float*>(out.p);
    for (const P& p : poly) {  // (S and T back to the quad's own two sides)
        const double s = p.s - k.s[0], t = p.t - k.t[0];
        *o++ = static_cast<float>(std::clamp((s * by - t * bx) / det, 0.0, 1.0));
        *o++ = static_cast<float>(std::clamp((t * ax - s * ay) / det, 0.0, 1.0));
    }
    out.n = static_cast<uint32_t>(poly.size());
    out.part = static_cast<float>(part);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, out.p, kFxPolyMax * 8u);
}
// orig: (host) a texture's polygon, made the first time it is asked for (its texture up: fx_texture); null: the whole quad
const FxPoly* fx_poly_of(const gs::TexImage* ti) {
    const auto it = ti != nullptr ? g_fxtex.map.find(ti->id) : g_fxtex.map.end();
    if (it == g_fxtex.map.end()) return nullptr;
    FxTexture& e = it->second;
    if (!e.poly_made && static_cast<size_t>(ti->w) * static_cast<size_t>(ti->h) <= ti->px.size()) fx_poly_make(*ti, e.poly);
    e.poly_made = true;
    return e.poly.p != nullptr ? &e.poly : nullptr;
}

}  // namespace
bool mrp_world_gx2_fx_cut() { return g_fxq_ok; }
namespace {
// orig: (host) ((2026-12-30) RAC1_WIIU_FX_CUT) whether a pixel of no texel's alpha leaves the picture as it is in batch `b`: quads the reader
// marked (kFxPrimIip), the texture's alpha times the colour's (MODULATE, TCC), a blend by the source's alpha over what is there
// (C As, D Cd), and no Z written for it (none at all, or the alpha test's to give)
bool fx_empty_is_nothing(const MrpFxWiiuBatch& b) {
    if (b.direct != kFxvQuads || (b.dflags & 3u) != 3u || (b.word & 0xeu) != 8u || (b.prim & (1ull << 6)) == 0) return false;
    if (((b.alpha >> 4) & 3u) != 0u || ((b.alpha >> 6) & 3u) != 1u) return false;
    const uint32_t atst = (b.dflags >> 4) & 7u, aref = (b.dflags >> 8) & 0xffu;
    return !b.zwrite || (b.ate && b.pass2 != 2u && (atst == 6u || (atst == 5u && aref != 0u)));
}

const GX2Texture* fx_texture(const mrpwb::LevelView& L, const gs::TexImage* ti, uint32_t& top) {
    top = 255;
    if (g_fxtex.loads != L.loads || g_fxtex.bytes > 8u * 1024u * 1024u) {
        GX2DrawDone();
        fx_tex_free();
        g_fxtex.loads = L.loads;
    }
    if (ti == nullptr || ti->w <= 0 || ti->h <= 0 || ti->px.empty()) return &g_white;
    auto it = g_fxtex.map.find(ti->id);
    if (it != g_fxtex.map.end()) {
        top = it->second.top;
        return it->second.t.surface.image != nullptr ? &it->second.t : &g_white;
    }
    FxTexture& e = g_fxtex.map[ti->id];
    GX2Texture& t = e.t;
    const uint32_t w = static_cast<uint32_t>(ti->w), h = static_cast<uint32_t>(ti->h);
    if (!tex_make(t, w, h, 1, 1, GX2_TILE_MODE_LINEAR_ALIGNED)) {
        tex_free_one(t);
        return &g_white;
    }
    t.compMap = GX2_COMP_MAP(GX2_SQ_SEL_A, GX2_SQ_SEL_B, GX2_SQ_SEL_G, GX2_SQ_SEL_R);
    GX2InitTextureRegs(&t);
    auto* dst = static_cast<uint32_t*>(t.surface.image);
    for (uint32_t y = 0; y < h && static_cast<size_t>(y + 1) * w <= ti->px.size(); ++y)
        std::memcpy(dst + static_cast<size_t>(y) * t.surface.pitch, ti->px.data() + static_cast<size_t>(y) * w, w * 4u);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, t.surface.image, t.surface.imageSize);
    g_fxtex.bytes += t.surface.imageSize;
    e.top = 0;
    for (const uint32_t px : ti->px) e.top = std::max(e.top, px >> 24);
    top = e.top;
    return &t;
}

// orig: (host) ((2026-12-27) RAC1_WIIU_FX_NOPASS, 1 the default) whether no pixel of a batch can pass its alpha test: the greatest alpha the
// texture function makes of its colours' and its texels' (`top`) is a whole step below the reference. Smoke, flames, trails: what the passing
// pixels alone write is then not drawn, nothing of it would be - the depth of a whole layer, half of what a cloud of particles cost
bool fx_none_passes(const MrpFxWiiuBatch& b, uint32_t top) {
    static const bool on = std::getenv("RAC1_WIIU_FX_NOPASS") == nullptr || std::atoi(std::getenv("RAC1_WIIU_FX_NOPASS")) != 0;
    const uint32_t atst = (b.dflags >> 4) & 7u, aref = (b.dflags >> 8) & 0xffu;
    if (!on || (atst != 5u && atst != 6u) || aref == 0) return false;  // (GEQUAL, GREATER)
    const uint32_t fn = (b.word >> 1) & 3u, a = b.amax;
    const bool texel = (b.dflags & 1u) != 0 && (b.word & 8u) != 0;  // (textured, TCC)
    const uint32_t most = !texel ? a * 128u : fn == 0 ? a * top : fn == 2u ? (a + top) * 128u : top * 128u;
    return most <= (aref - 1u) * 128u;
}

struct FxCache {
    uint64_t serial = ~0ull, gwraps = ~0ull;
    void* vb = nullptr;
    uint32_t nverts = 0;
} g_fxcache;
uint64_t g_fxv_serial = ~0ull;  // the prepare whose direct vertices the GPU's caches were told of
}  // namespace

namespace {
// orig: (host) testing (RAC1_WIIU_FX_STATS=1): the effects' layers over the screen (1: the whole screen once) by the shaders that draw them, and
// of the batches whose alpha test still writes one of the two (drawn twice: their Z, their colour) the part whose quads can pass it at
// all, and that of the batches none of whose can (fx_none_passes: drawn once): the mean and the most of 30 pictures, a line
void fx_stats(const MrpFxWiiuView& fv, const float vp[16]) {
    static const bool on = std::getenv("RAC1_WIIU_FX_STATS") != nullptr && std::atoi(std::getenv("RAC1_WIIU_FX_STATS")) != 0;
    if (!on) return;
    struct Sum {
        double own = 0, old = 0, twice = 0, may = 0, quads = 0, may_quads = 0, batches = 0, may_batches = 0, once = 0, cut = 0, left = 0, whole = 0;
    };
    static Sum sum, most;
    static int n = 0;
    Sum f;
    auto point = [&](const float* wp, float o[2]) {
        const float w = vp[3] * wp[0] + vp[7] * wp[1] + vp[11] * wp[2] + vp[15];
        const float x = vp[0] * wp[0] + vp[4] * wp[1] + vp[8] * wp[2] + vp[12], y = vp[1] * wp[0] + vp[5] * wp[1] + vp[9] * wp[2] + vp[13];
        if (w <= 1e-6f) return false;
        o[0] = std::clamp(x / w, -1.0f, 1.0f);
        o[1] = std::clamp(y / w, -1.0f, 1.0f);
        return true;
    };
    auto tri = [&](const float* a, const float* b, const float* c) {
        float p[3][2];
        if (!point(a, p[0]) || !point(b, p[1]) || !point(c, p[2])) return 0.0;
        return std::fabs(static_cast<double>((p[1][0] - p[0][0]) * (p[2][1] - p[0][1]) - (p[2][0] - p[0][0]) * (p[1][1] - p[0][1]))) / 8.0;
    };
    const auto* D = static_cast<const FxV*>(fv.direct);
    const auto* G = static_cast<const mrpwb::GpuV*>(fv.verts);
    for (const MrpFxWiiuBatch& b : *fv.batches) {
        double area = 0, may = 0;
        uint32_t top = 0;
        if (b.tex != nullptr)
            for (const uint32_t t : b.tex->px) top = std::max(top, t >> 24);
        else top = 128;
        const uint32_t aref = (b.dflags >> 8) & 0xffu;
        bool any = false;
        if (b.direct == kFxvQuads && D != nullptr) {
            for (uint32_t i = 0; i + 4 <= b.count; i += 4) {
                const FxV* q = D + b.first + i;
                const double a = tri(q[0].wp, q[1].wp, q[2].wp) + tri(q[1].wp, q[2].wp, q[3].wp);
                const bool pass = std::max(q[0].rgba[3], q[2].rgba[3]) * top >= aref * 128u;
                area += a;
                may += pass ? a : 0.0;
                any = any || pass;
                if (b.pass2 != 0) f.quads += 1, f.may_quads += pass ? 1 : 0;
            }
        } else if (b.direct == kFxvIndexed && D != nullptr && fv.index != nullptr) {
            for (uint32_t i = 0; i + 3 <= b.count; i += 3) {
                const uint16_t* x = fv.index + b.first + i;
                area += tri(D[b.base + x[0]].wp, D[b.base + x[1]].wp, D[b.base + x[2]].wp);
            }
            any = !fx_none_passes(b, top);
            may = any ? area : 0.0;
        } else if (b.direct == 0) {
            for (uint32_t i = 0; i + 3 <= b.count; i += 3) area += tri(G[b.first + i].wp, G[b.first + i + 1].wp, G[b.first + i + 2].wp);
            may = area;
            any = true;
        }
        const bool once = b.pass2 != 0 && b.zwrite && fx_none_passes(b, top);
        const double times = b.pass2 != 0 && b.zwrite && !once ? 2.0 : 1.0;
        f.once += once ? area : 0.0;
        (fxs_of(b) >= 0 ? f.own : f.old) += times * area;
        if (b.direct == kFxvQuads) {  // (RAC1_WIIU_FX_CUT)
            const FxPoly* const poly = fx_empty_is_nothing(b) ? fx_poly_of(b.tex.get()) : nullptr;
            const bool cut = poly != nullptr;
            (cut ? f.cut : f.whole) += times * area;
            f.left += cut ? times * area * poly->part : 0.0;
        }
        if (b.pass2 != 0 && b.zwrite) {
            f.twice += area;
            f.may += may;
            f.batches += 1;
            f.may_batches += any ? 1 : 0;
        }
    }
    auto each = [](Sum& a, const Sum& b, bool add) {
        double Sum::*const all[] = {&Sum::own, &Sum::old, &Sum::twice, &Sum::may, &Sum::quads, &Sum::may_quads, &Sum::batches, &Sum::may_batches, &Sum::once,
                                       &Sum::cut, &Sum::left, &Sum::whole};
        for (const auto m : all) a.*m = add ? a.*m + b.*m : std::max(a.*m, b.*m);
    };
    each(sum, f, true);
    each(most, f, false);
    if (++n < 30) return;
    std::printf("[fx-stats] 30 pictures, layers of the screen (mean / most): own shaders %.2f / %.2f, the tfrags' %.2f / %.2f; with a depth of their own %.2f / %.2f, of them able to pass "
                "the test %.2f / %.2f, in batches where none can (drawn once) %.2f / %.2f; quads %.0f / %.0f, able %.0f / %.0f; batches %.1f, able %.1f; particles whole %.2f / %.2f, "
                "cut from %.2f / %.2f to %.2f / %.2f\n",
                sum.own / n, most.own, sum.old / n, most.old, sum.twice / n, most.twice, sum.may / n, most.may, sum.once / n, most.once, sum.quads / n, most.quads, sum.may_quads / n, most.may_quads,
                sum.batches / n, sum.may_batches / n, sum.whole / n, most.whole, sum.cut / n, most.cut, sum.left / n, most.left);
    sum = most = Sum{};
    n = 0;
}
}  // namespace

void mrp_world_gx2_draw_fx(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp, int part) {
    if (!g_ready || !g_tready || cb == nullptr) return;
    mrpwb::LevelView L;
    if (!mrpwb::level_view(L)) return;
    MrpShadowsWiiuView sv;
    const bool have_sh = part != 0 && mrp_shadows_wiiu_view(sv) && sv.mark_floats >= 9;
    MrpFxWiiuView fv;
    bool have_fx = mrp_fx_wiiu_view(fv) && (fv.nverts >= 3 || fv.ndirect >= 2);
    if (have_fx && part >= 0) {
        have_fx = false;
        for (const MrpFxWiiuBatch& b : *fv.batches) have_fx = have_fx || b.pre == (part == 0);
    }
    if (!have_sh && !have_fx) return;

    ring_gpu_invalidate();
    TfragFrameBlock fb{};
    std::memcpy(fb.vp, g_gx2_view.vp, sizeof fb.vp);
    void* frame_blk = block_of(&fb, sizeof fb, g_tframe_loc.size);
    if (frame_blk == nullptr) return;

    const int win_w = static_cast<int>(cb->surface.width), win_h = static_cast<int>(cb->surface.height);
    GX2SetColorBuffer(cb, GX2_RENDER_TARGET_0);
    if (db != nullptr) GX2SetDepthBuffer(db);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
    GX2SetViewport(static_cast<float>(vp.x), static_cast<float>(win_h - vp.y - vp.h), static_cast<float>(vp.w), static_cast<float>(vp.h), 0.0f, 1.0f);
    if (g_gx2_perf.pixels_off) GX2SetScissor(static_cast<uint32_t>(win_w / 2), static_cast<uint32_t>(win_h / 2), 8, 8);
    else GX2SetScissor(static_cast<uint32_t>(std::max(0, vp.x)), static_cast<uint32_t>(std::max(0, win_h - vp.y - vp.h)), static_cast<uint32_t>(vp.w), static_cast<uint32_t>(vp.h));
    GX2SetRasterizerClipControlEx(TRUE, TRUE, FALSE);
    const auto none = static_cast<GX2ChannelMask>(0);
    auto set_mask = [&](GX2ChannelMask m) { GX2SetTargetChannelMasks(m, none, none, none, none, none, none, none); };
    set_mask(GX2_CHANNEL_MASK_RGBA);

    GX2SetShaderMode(g_tsh.vertexShader->mode);
    GX2SetFetchShader(&g_tfetch[0]);
    const GX2VertexShader* cur_vs = g_tsh.vertexShader;
    const GX2PixelShader* cur_ps = g_tsh.pixelShader;
    GX2SetVertexShader(cur_vs);
    GX2SetPixelShader(cur_ps);
    if (g_tframe_loc.found) GX2SetVertexUniformBlock(g_tframe_loc.loc, g_tframe_loc.size, frame_blk);

    auto use_shaders = [&](bool at, bool plain) {
        const WHBGfxShaderGroup* fp = plain ? fast_pair(1, at) : nullptr;
        const GX2VertexShader* vs = fp != nullptr ? fp->vertexShader : g_tsh.vertexShader;
        const GX2PixelShader* ps = fp != nullptr ? fp->pixelShader : variant_ps(1, at);
        if (vs != cur_vs) {
            GX2SetVertexShader(vs);
            cur_vs = vs;
        }
        if (ps != cur_ps) {
            GX2SetPixelShader(ps);
            cur_ps = ps;
        }
    };

    if (have_sh) {
        const uint32_t sverts = static_cast<uint32_t>(sv.mark_floats / 3);
        const uint32_t sbytes = sverts * static_cast<uint32_t>(sizeof(mrpwb::GpuV));
        if (auto* svb = static_cast<mrpwb::GpuV*>(geo_alloc(sbytes))) {
            for (uint32_t i = 0; i < sverts; ++i) {
                mrpwb::GpuV& g = svb[i];
                g = mrpwb::GpuV{};
                g.wp[0] = sv.mark[3 * i + 0];
                g.wp[1] = sv.mark[3 * i + 1];
                g.wp[2] = sv.mark[3 * i + 2];
                g.wp[3] = 1.0f;
                g.stq[2] = 1.0f;
                g.lodq = 1.0f;
                for (int l = 0; l < 4; ++l) g.rgba[l] = static_cast<uint8_t>((sv.apply_rgba >> (8 * l)) & 0xffu);
                g.fog = 255.0f;
                g.word = 1u;
            }
            GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, svb, sbytes);
            GX2SetAttribBuffer(0, sbytes, sizeof(mrpwb::GpuV), svb);
            if (g_ttex_ok) {
                GX2SetPixelTexture(&g_white, g_ttex_loc);
                GX2SetPixelSampler(&g_samplers[0], g_ttex_loc);
            }
            gs::set_blend_gx2(1ull << 6, sv.apply_alpha);
            GX2SetDepthOnlyControl(db != nullptr ? TRUE : FALSE, FALSE, GX2_COMPARE_FUNC_LEQUAL);
            use_shaders(false, true);
            PixelBlock pb{};
            pb.a[0] = 1;
            if (void* blk = block_of(&pb, sizeof pb, g_tpixel_loc.size); blk != nullptr && g_tpixel_loc.found)
                GX2SetPixelUniformBlock(g_tpixel_loc.loc, g_tpixel_loc.size, blk);
            GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, sverts, 0, 1);
        }
    }

    if (have_fx) {
        if (win_w > 1000 && part != 0) fx_stats(fv, g_gx2_view.vp);
        const uint32_t vbytes = static_cast<uint32_t>(fv.nverts * sizeof(mrpwb::GpuV));
        // ((2026-10-31) RAC1_WIIU_FX_DIRECT, mrp_fx.cpp: the prepare's own vertices, 64-byte aligned and flushed by the core that wrote them -
        // read where they are, the GPU's attribute cache invalidated; else copied into the geometry ring as before)
        static const bool direct_env = std::getenv("RAC1_WIIU_FX_DIRECT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_FX_DIRECT")) != 0;
        const bool direct = direct_env && (reinterpret_cast<uintptr_t>(fv.verts) & 63u) == 0;
        if (direct && (fv.serial != g_fxcache.serial || g_fxcache.vb != fv.verts)) {
            g_fxcache = FxCache{};
            g_fxcache.serial = fv.serial;
            g_fxcache.gwraps = ~0ull;
            g_fxcache.vb = const_cast<void*>(fv.verts);
            g_fxcache.nverts = static_cast<uint32_t>(fv.nverts);
            GX2Invalidate(GX2_INVALIDATE_MODE_ATTRIBUTE_BUFFER, g_fxcache.vb, vbytes);
        } else if (!direct && (fv.serial != g_fxcache.serial || g_gring_wraps != g_fxcache.gwraps || g_fxcache.vb == nullptr)) {
            g_fxcache = FxCache{};
            g_fxcache.serial = fv.serial;
            if (void* p = geo_alloc(vbytes)) {
                std::memcpy(p, fv.verts, vbytes);
                GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, p, vbytes);
                g_fxcache.vb = p;
                g_fxcache.nverts = static_cast<uint32_t>(fv.nverts);
            }
            g_fxcache.gwraps = g_gring_wraps;
        }
        // ((2026-12-26) wiiu_fx_direct.h) the batches of the reader's own vertices: their records, one an attribute buffer read by instance
        const FxvBatch* recs = nullptr;
        if (fv.ndirect != 0 && g_fxv_ok) {
            if (fv.serial != g_fxv_serial) {
                g_fxv_serial = fv.serial;
                GX2Invalidate(GX2_INVALIDATE_MODE_ATTRIBUTE_BUFFER, const_cast<void*>(fv.direct), static_cast<uint32_t>(fv.ndirect * sizeof(FxV)));
            }
            uint32_t nd = 0;
            for (const MrpFxWiiuBatch& b : *fv.batches) nd += b.direct != 0 && (part < 0 || b.pre == (part == 0)) ? 1 : 0;
            if (auto* r = nd != 0 ? static_cast<FxvBatch*>(geo_alloc(nd * static_cast<uint32_t>(sizeof(FxvBatch)))) : nullptr) {
                recs = r;
                for (const MrpFxWiiuBatch& b : *fv.batches) {
                    if (b.direct == 0 || (part >= 0 && b.pre != (part == 0))) continue;
                    *r = FxvBatch{};
                    r->word = b.word;
                    r->state[0] = b.dflags;
                    r->state[1] = b.fogcol;
                    ++r;
                }
                GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, const_cast<FxvBatch*>(recs), nd * static_cast<uint32_t>(sizeof(FxvBatch)));
            }
        }
        if (g_fxcache.vb != nullptr || recs != nullptr) {
            int cur_kind = -1;  // the vertices the GPU reads: 0 the prepare's, 1 the reader's
            const GX2FetchShader* cur_fetch = nullptr;
            // ((2026-12-26) the effects' own pairs, fxs_load) the block of the last batch drawn by them, written again when what it holds changes
            // (the texture function and the test: the texture's word, the flags; FOGCOL when it fogs) or another took its place
            const void* cur_terms = nullptr;
            uint32_t terms_word = 0, terms_flags = 0, terms_fog = 0, terms_at = 0;
            bool terms_bound = false;
            bool cut = false;  // ((2026-12-30) this batch's quads without their texture's empty corners: g_fxq)
            auto use_fxs = [&](const MrpFxWiiuBatch& b, int k) {
                const FxPair& fp = cut ? g_fxq[(k & 4) != 0 ? 1 : 0] : g_fxs[k];
                if (fp.sh.vertexShader != cur_vs) {
                    GX2SetVertexShader(fp.sh.vertexShader);
                    cur_vs = fp.sh.vertexShader;
                }
                if (fp.sh.pixelShader != cur_ps) {
                    GX2SetPixelShader(fp.sh.pixelShader);
                    cur_ps = fp.sh.pixelShader;
                }
                if (!fp.has_terms) return;
                const uint32_t fog = b.fge ? b.fogcol : 0u;
                if (cur_terms == nullptr || b.word != terms_word || b.dflags != terms_flags || fog != terms_fog) {
                    const SkyTermsBlock t = fast_terms_cpu(b.word, 0, b.dflags);
                    FxTermsBlock tb{};
                    for (int l = 0; l < 3; ++l) {
                        tb.rgb[l] = t.v[1][l];
                        tb.alpha[l] = t.v[2][l];
                        tb.fog[l] = static_cast<float>((fog >> (8 * l)) & 0xffu) / 255.0f;
                    }
                    std::memcpy(tb.at, t.v[3], sizeof tb.at);
                    cur_terms = block_of(&tb, sizeof tb, sizeof tb);
                    terms_word = b.word, terms_flags = b.dflags, terms_fog = fog;
                    terms_bound = false;
                }
                if (cur_terms != nullptr && (!terms_bound || terms_at != fp.terms)) {
                    GX2SetPixelUniformBlock(fp.terms, sizeof(FxTermsBlock), cur_terms);
                    terms_at = fp.terms;
                    terms_bound = true;
                }
            };
            const GX2Texture* cur_tex = nullptr;
            uint32_t cur_sampler = ~0u;
            const int shade = g_render_shade;
            // the batch's primitives in their order, as the state now set draws them
            const FxPoly* poly = nullptr;
            auto draw_batch = [&](const MrpFxWiiuBatch& b) {
                if (cut) {
                    GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_FAN, poly->n, 0, b.count / 4);
                } else if (b.direct == kFxvIndexed) {
                    GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, b.count, GX2_INDEX_TYPE_U16, fv.index + b.first, b.base, 1);
                } else if (b.direct == kFxvQuads) {
                    for (uint32_t at = 0; at < b.count; at += 4 * kFxvQuadsMax)
                        GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, std::min(b.count - at, 4 * kFxvQuadsMax) / 4 * 6, GX2_INDEX_TYPE_U16, g_fxv_quads, b.first + at, 1);
                } else {
                    GX2DrawEx(b.direct == kFxvLines ? GX2_PRIMITIVE_MODE_LINES : GX2_PRIMITIVE_MODE_TRIANGLES, b.count, b.first, 1);
                }
            };
            for (const MrpFxWiiuBatch& b : *fv.batches) {
                if (part >= 0 && b.pre != (part == 0)) continue;
                const FxvBatch* const rec = b.direct != 0 && recs != nullptr ? recs++ : nullptr;
                if (b.count == 0 || (b.direct != 0 ? rec == nullptr || static_cast<uint64_t>(b.first) + b.count > (b.direct == kFxvIndexed ? fv.nindex : fv.ndirect)
                                                   : g_fxcache.vb == nullptr || static_cast<uint64_t>(b.first) + b.count > g_fxcache.nverts))
                    continue;
                const int kind = b.direct != 0 ? 1 : 0;
                static const bool split_env = std::getenv("RAC1_WIIU_FX_SPLIT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_FX_SPLIT")) != 0;
                const int own = shade == 0 && (b.pass2 == 0 || split_env) ? fxs_of(b) : -1;  // (the effects' own pair for it, -1: the tfrags')
                uint32_t top = 255;
                const GX2Texture* t = fx_texture(L, b.tex.get(), top);
                poly = own == 1 && g_fxq_ok && fx_empty_is_nothing(b) ? fx_poly_of(b.tex.get()) : nullptr;
                cut = poly != nullptr;
                const GX2FetchShader* const fetch = cut ? &g_fxq_fetch : own >= 0 ? &g_fxs_fetch[kind] : kind == 1 ? &g_fxv_fetch : &g_tfetch[0];
                if (fetch != cur_fetch) {
                    GX2SetFetchShader(fetch);
                    cur_fetch = fetch;
                }
                if (cut) {
                    GX2SetAttribBuffer(0, b.count * static_cast<uint32_t>(sizeof(FxV)), 4 * sizeof(FxV), static_cast<const FxV*>(fv.direct) + b.first);
                    GX2SetAttribBuffer(1, poly->n * 8u, 8, poly->p);
                    cur_kind = -1;
                } else if (kind != cur_kind) {
                    if (kind == 1) GX2SetAttribBuffer(0, static_cast<uint32_t>(fv.ndirect * sizeof(FxV)), sizeof(FxV), fv.direct);
                    else GX2SetAttribBuffer(0, vbytes, sizeof(mrpwb::GpuV), g_fxcache.vb);
                    cur_kind = kind;
                }
                if (rec != nullptr && own < 0) GX2SetAttribBuffer(1, sizeof(FxvBatch), sizeof(FxvBatch), rec);
                gs::set_blend_gx2(b.prim, b.alpha);
                const bool ztest = db != nullptr && b.ztest;
                const bool zwrite = ztest && b.zwrite;
                const GX2CompareFunction zf = b.ztst == 0 ? GX2_COMPARE_FUNC_NEVER : b.ztst == 2 ? GX2_COMPARE_FUNC_LEQUAL : GX2_COMPARE_FUNC_LESS;
                const bool no_pass = b.pass2 != 0 && fx_none_passes(b, top);
                if (g_ttex_ok && t != cur_tex) {
                    GX2SetPixelTexture(t, g_ttex_loc);
                    cur_tex = t;
                }
                const uint32_t smp = b.sampler & 15u;
                if (g_ttex_ok && smp != cur_sampler) {
                    GX2SetPixelSampler(&g_samplers[smp], g_ttex_loc);
                    cur_sampler = smp;
                }
                if (own >= 0) {  // (the same draws as below's: a test whose fail mode still writes one of the two in its two steps)
                    const bool z_all = b.pass2 == 2;
                    if (b.pass2 != 0 && zwrite && (z_all || !no_pass)) {
                        use_fxs(b, own | (z_all ? 0 : 4));
                        GX2SetDepthOnlyControl(TRUE, TRUE, zf);
                        set_mask(none);
                        draw_batch(b);
                        set_mask(GX2_CHANNEL_MASK_RGBA);
                    }
                    if (z_all && no_pass) continue;
                    if (b.pass2 != 0) {
                        use_fxs(b, own | (z_all ? 4 : 0));
                        GX2SetDepthOnlyControl(ztest ? TRUE : FALSE, FALSE, b.ztst == 0 ? GX2_COMPARE_FUNC_NEVER : GX2_COMPARE_FUNC_LEQUAL);
                    } else {
                        use_fxs(b, own | (b.ate ? 4 : 0));
                        GX2SetDepthOnlyControl(ztest ? TRUE : FALSE, zwrite ? TRUE : FALSE, zf);
                    }
                    draw_batch(b);
                    continue;
                }
                terms_bound = false;  // (the pixel block below goes where FxTerms is)
                PixelBlock pb{};
                pb.fog_col[0] = static_cast<float>(b.fogcol & 0xff) / 255.0f;
                pb.fog_col[1] = static_cast<float>((b.fogcol >> 8) & 0xff) / 255.0f;
                pb.fog_col[2] = static_cast<float>((b.fogcol >> 16) & 0xff) / 255.0f;
                pb.a[0] = 1;
                pb.a[1] = shade;
                pb.a[2] = b.fge ? 1 : 0;
                // ((2026-12-26) an alpha test whose fail mode still writes one of the two (AFAIL FB_ONLY / ZB_ONLY / RGB_ONLY: the particles',
                // GEQUAL 128 RGB_ONLY), as the PC draws it (mrp_fx.cpp gl_draw_batches' split): first the Z of the batch's pixels the GS writes
                // it for, then their colour against it, every primitive in its order. The opaque pixels first and the others over them
                // put a far particle's core under the near ones' smoke: hard-edged pieces in the ship's trail. RAC1_WIIU_FX_SPLIT=0: that order)
                if (b.pass2 != 0 && split_env && shade == 0 && g_gx2_perf.fast && g_gx2_perf.nokill && g_fok[1][0] && g_fok[1][1]) {
                    const bool z_all = b.pass2 == 2;  // (ZB_ONLY: every pixel's Z, the passing ones' colour)
                    if (void* blk = block_of(&pb, sizeof pb, g_tpixel_loc.size); blk != nullptr && g_tpixel_loc.found)
                        GX2SetPixelUniformBlock(g_tpixel_loc.loc, g_tpixel_loc.size, blk);
                    if (zwrite && (z_all || !no_pass)) {
                        use_shaders(!z_all, true);
                        GX2SetDepthOnlyControl(TRUE, TRUE, zf);
                        set_mask(none);
                        draw_batch(b);
                        set_mask(GX2_CHANNEL_MASK_RGBA);
                    }
                    if (z_all && no_pass) continue;
                    use_shaders(z_all, true);
                    GX2SetDepthOnlyControl(ztest ? TRUE : FALSE, FALSE, b.ztst == 0 ? GX2_COMPARE_FUNC_NEVER : GX2_COMPARE_FUNC_LEQUAL);
                    draw_batch(b);
                    continue;
                }
                use_shaders(b.ate, shade == 0);
                GX2SetDepthOnlyControl(ztest ? TRUE : FALSE, zwrite ? TRUE : FALSE, zf);
                if (void* blk = block_of(&pb, sizeof pb, g_tpixel_loc.size); blk != nullptr && g_tpixel_loc.found)
                    GX2SetPixelUniformBlock(g_tpixel_loc.loc, g_tpixel_loc.size, blk);
                draw_batch(b);
                if (b.pass2 != 0) {
                    const uint32_t afail = b.pass2;
                    use_shaders(true, shade == 0);
                    GX2SetDepthOnlyControl(ztest ? TRUE : FALSE, ztest && afail == 2 && zwrite ? TRUE : FALSE, zf);
                    set_mask(afail == 2 ? none : afail == 3 ? GX2_CHANNEL_MASK_RGB : GX2_CHANNEL_MASK_RGBA);
                    pb.a[0] = 2;
                    if (void* blk = block_of(&pb, sizeof pb, g_tpixel_loc.size); blk != nullptr && g_tpixel_loc.found)
                        GX2SetPixelUniformBlock(g_tpixel_loc.loc, g_tpixel_loc.size, blk);
                    draw_batch(b);
                    set_mask(GX2_CHANNEL_MASK_RGBA);
                }
            }
        }
    }

    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
    set_mask(GX2_CHANNEL_MASK_RGBA);
    GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
    GX2SetRasterizerClipControlEx(TRUE, TRUE, FALSE);
    GX2SetViewport(0.0f, 0.0f, static_cast<float>(win_w), static_cast<float>(win_h), 0.0f, 1.0f);
    GX2SetScissor(0, 0, static_cast<uint32_t>(win_w), static_cast<uint32_t>(win_h));
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
}

// ---- the drop shadows drawn by the GPU (RAC1_WIIU_SHADOWS_GPU, 2026-10-30) -------------------------------------------------------------
// The game's shadow shapes (mrp_shadows_gpu.inc: per deferred moby its spheres / capsules, the direction, the slab) as prisms - the
// original's tubes, closed by the slab's planes -, counted per pixel in a mask of their own and darkened softly. Between the first
// chain's mobys and the deferred ones, as the game chains them (wiiu_gfx.cpp): the shadows' casters are drawn over their own shadow.
//  1. the mask (an R8 colour buffer the size of the 3D's, beside the frame's depth buffer: tested LEQUAL, not written - the passes'
//     function, its hierarchical Z untouched): an RG8 mask cleared to 0 over the shadows' rectangles (one per group of casters near on the
//     screen; a quad each); the faces toward the camera counted in red where they are not farther than the surface, the others in green
//     (adds alone, 1.25 / 255 a face: one count whatever the colour buffer's rounding); a pixel is inside where red > green - the
//     original's sign of (faces marking - faces unmarking), z-pass; a prism holding the camera (its front faces behind it) adds one to red
//     over the whole viewport;
//  2. the darkening: a quad over each rectangle on the frame, the mask read at 13 points around each pixel (the edge's softness, ~2.5
//     pixels at 1080p), the colour multiplied by 1 - 0.25 x the share inside (the original's FIX 0x20: x 0.75), its alpha kept.
// The world's pixel shaders are not touched; the pass costs the prisms' faces (twice the screen they cover, depth-tested: the
// hierarchical Z culls the hidden ones) and the rectangles' pixels. Switches: RAC1_WIIU_SHADOWS_GPU=0 the game's own shadow code (its
// faces drawn by draw_fx as before), RAC1_WIIU_SHADOWS_GPU_RING the sphere's points (12), RAC1_WIIU_SHADOWS_GPU_DARK the darkening in
// percent (25), RAC1_WIIU_SHADOWS_GPU_SOFT the edge's radius in pixels at 1080p (2.5; 0 hard), RAC1_WIIU_SHADOWS_GPU_DEBUG (testing): 1 the
// shadows red (60%: the green and blue darkened alone), 2 the rectangles darkened whole (the mask filled: the darkening and the mask's
// reading alone), 3 the prisms' faces toward the camera white on the frame where they pass the depth test (the geometry and the depth;
// no darkening), 4 the mask's raw counts in the rectangles (red the front faces / 8, green the others / 8, blue the net / 4); the log
// line every 300 calls.
namespace {
struct ShadowMask {
    GX2ColorBuffer cb{};
    GX2Texture tex{};
    void* mem = nullptr;
    uint32_t w = 0, h = 0;
};
ShadowMask g_smask[2], g_squarters[2], g_sblocks[2];
bool g_sh_tried = false, g_sh_ok = false;
WHBGfxShaderGroup g_shvol{}, g_shdark{};
BlockLoc g_shvol_loc;
uint32_t g_shdark_tex = 0;
GX2Sampler g_shdark_sampler{};
// ((2026-12-30) RAC1_WIIU_SHADOWS_COARSE, 1 by default: the mask by blocks, mrp_shadow_coarse.frag, and the darkening that reads it first;
// 0, or without their files: every pixel of the rectangles with its 13 taps)
WHBGfxShaderGroup g_shcoarse{}, g_shdark_c{};
uint32_t g_shcoarse_tex = 0, g_shdark_c_tex = 0, g_shdark_c_blocks = 0;
GX2Sampler g_shlinear{};
bool g_shc_on = false;
struct ShadowStats {
    uint64_t calls = 0, drawn = 0, casters = 0, prisms = 0, tris = 0, inside = 0, pixels = 0, rects = 0;
    double cpu_ms = 0.0;
} g_shs;

bool shadow_shaders() {
    if (g_sh_tried) return g_sh_ok;
    g_sh_tried = true;
    auto load = [](const char* path, WHBGfxShaderGroup& g) {
        const std::vector<uint8_t> gsh = [&] {
            std::vector<uint8_t> v;
            if (std::FILE* f = std::fopen(path, "rb")) {
                std::fseek(f, 0, SEEK_END);
                v.resize(static_cast<size_t>(std::ftell(f)));
                std::fseek(f, 0, SEEK_SET);
                if (std::fread(v.data(), 1, v.size(), f) != v.size()) v.clear();
                std::fclose(f);
            }
            return v;
        }();
        if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&g, 0, gsh.data())) {
            g = WHBGfxShaderGroup{};
            return false;
        }
        return true;
    };
    bool ok = load("shaders/mrp_shadow_vol.gsh", g_shvol) && load("shaders/mrp_shadow_dark.gsh", g_shdark);
    if (ok) {
        const GX2VertexShader* vs = g_shvol.vertexShader;
        for (uint32_t i = 0; i < vs->uniformBlockCount; ++i)
            if (std::strcmp(vs->uniformBlocks[i].name, "ShadowFrame") == 0) {
                g_shvol_loc.loc = vs->uniformBlocks[i].offset;
                g_shvol_loc.size = (std::max(vs->uniformBlocks[i].size, 64u) + 15u) & ~15u;
                g_shvol_loc.found = true;
            }
        bool smp = false;
        for (uint32_t i = 0; i < g_shdark.pixelShader->samplerVarCount; ++i)
            if (std::strcmp(g_shdark.pixelShader->samplerVars[i].name, "u_mask") == 0) {
                g_shdark_tex = g_shdark.pixelShader->samplerVars[i].location;
                smp = true;
            }
        ok = g_shvol_loc.found && smp && WHBGfxInitShaderAttribute(&g_shvol, "a_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32) && WHBGfxInitFetchShader(&g_shvol) &&
             WHBGfxInitShaderAttribute(&g_shdark, "a_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32) &&
             WHBGfxInitShaderAttribute(&g_shdark, "a_par", 0, 16, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32) && WHBGfxInitFetchShader(&g_shdark);
        if (ok) gx2_ps_early_z(g_shvol.pixelShader, "mrp_shadow_vol");
    }
    GX2InitSampler(&g_shdark_sampler, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_POINT);
    if (ok && (std::getenv("RAC1_WIIU_SHADOWS_COARSE") == nullptr || std::atoi(std::getenv("RAC1_WIIU_SHADOWS_COARSE")) != 0)) {
        const auto place = [](const WHBGfxShaderGroup& g, const char* name, uint32_t& at) {
            for (uint32_t i = 0; i < g.pixelShader->samplerVarCount; ++i)
                if (std::strcmp(g.pixelShader->samplerVars[i].name, name) == 0) {
                    at = g.pixelShader->samplerVars[i].location;
                    return true;
                }
            return false;
        };
        const auto fetch = [](WHBGfxShaderGroup& g) {
            return WHBGfxInitShaderAttribute(&g, "a_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32) &&
                   WHBGfxInitShaderAttribute(&g, "a_par", 0, 16, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32) && WHBGfxInitFetchShader(&g);
        };
        g_shc_on = load("shaders/mrp_shadow_coarse.gsh", g_shcoarse) && load("shaders/mrp_shadow_dark_c.gsh", g_shdark_c) && place(g_shcoarse, "u_mask", g_shcoarse_tex) &&
                   place(g_shdark_c, "u_mask", g_shdark_c_tex) && place(g_shdark_c, "u_coarse", g_shdark_c_blocks) && fetch(g_shcoarse) && fetch(g_shdark_c);
        GX2InitSampler(&g_shlinear, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_LINEAR);
    }
    g_sh_ok = ok && g_ring != nullptr && g_gring != nullptr;
    // (not there - the SD's shaders/ without the new files -: the game's own shadow code again, its faces drawn by draw_fx)
    if (!g_sh_ok) g_drop_shadows_gpu = 0;
    std::printf("[wiiu] mrp_world_gx2: the drop shadows on the GPU (shaders/mrp_shadow_vol.gsh, mrp_shadow_dark.gsh): %s\n",
                !g_sh_ok ? "not loaded (the game's drop shadows instead)" : g_shc_on ? "ready, the darkening near them alone (mrp_shadow_coarse.gsh)" : "ready");
    return g_sh_ok;
}

// the mask for a 3D buffer of w x h (two kept: the TV's and the GamePad's sizes); nullptr: no memory. `kept`: g_smask, or those of the
// masks by 4 x 4 blocks (g_squarters) and 8 x 8 ones
ShadowMask* shadow_mask(uint32_t w, uint32_t h, ShadowMask (&kept)[2] = g_smask) {
    for (ShadowMask& m : kept)
        if (m.mem != nullptr && m.w == w && m.h == h) return &m;
    ShadowMask* m = kept[0].mem == nullptr ? &kept[0] : kept[1].mem == nullptr ? &kept[1] : &kept[0];
    if (m->mem != nullptr) {
        GX2DrawDone();
        MEMFreeToDefaultHeap(m->mem);
    }
    *m = ShadowMask{};
    GX2Surface& sf = m->cb.surface;
    sf.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    sf.width = w;
    sf.height = h;
    sf.depth = 1;
    sf.mipLevels = 1;
    sf.format = GX2_SURFACE_FORMAT_UNORM_R8_G8;
    sf.aa = GX2_AA_MODE1X;
    sf.use = static_cast<GX2SurfaceUse>(GX2_SURFACE_USE_TEXTURE | GX2_SURFACE_USE_COLOR_BUFFER);
    sf.tileMode = GX2_TILE_MODE_DEFAULT;
    GX2CalcSurfaceSizeAndAlignment(&sf);
    m->mem = MEMAllocFromDefaultHeapEx(sf.imageSize, static_cast<int>(std::max<uint32_t>(sf.alignment, 256u)));
    if (m->mem == nullptr) {
        std::printf("[wiiu] mrp_world_gx2: the drop shadows' mask %u x %u: no memory\n", w, h);
        *m = ShadowMask{};
        return nullptr;
    }
    sf.image = m->mem;
    m->cb.viewMip = 0;
    m->cb.viewFirstSlice = 0;
    m->cb.viewNumSlices = 1;
    GX2InitColorBufferRegs(&m->cb);
    m->tex.surface = sf;
    m->tex.viewFirstMip = 0;
    m->tex.viewNumMips = 1;
    m->tex.viewFirstSlice = 0;
    m->tex.viewNumSlices = 1;
    m->tex.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
    GX2InitTextureRegs(&m->tex);
    m->w = w;
    m->h = h;
    std::printf("[wiiu] mrp_world_gx2: the drop shadows' mask %u x %u (%u KB, MEM2)\n", w, h, sf.imageSize / 1024);
    return m;
}
// ---- the prisms, indexed (RAC1_WIIU_SHADOWS_FAST: 1, the default; 0: mrp_drop_shadows_volumes' triangles, as before; 2: both, compared) ---
// ((2026-12-27) mrp_drop_shadows_volumes' prisms with each outline point once, written where the GPU reads it: the triangles of Ratchet's
// shadow are 2,800 vertices, 45 KB put into two vectors and copied, for 600 points - 0.8 ms of the main core a frame, on every level. The
// same outlines, the same faces to the same side; the arcs' points by a turn from the one before, a cosine and a sine an arc)
struct ShadowPrisms {
    float* v = nullptr;     // x, y, z, the counters' step: the outlines' points, each in the upper plane, then in the lower one
    const uint16_t *front = nullptr, *back = nullptr;  // the corners of the faces toward the camera, of the others (mrp_drop_shadows_volumes' order)
    uint32_t verts = 0, nf = 0, nb = 0;
    uint32_t prisms = 0, inside = 0;
};
uint32_t shadow_ring(int ring) { return static_cast<uint32_t>(std::clamp(ring, 6, 32)); }
// (the most of a shape's outline points: its arcs' steps together are at most the ring's and two more, a point more an arc)
uint32_t shadow_points_most(const DropShadowFrame& f, uint32_t ring) { return static_cast<uint32_t>(f.prims.size()) * (ring + 4); }
inline float fmin2(float a, float b) { return a < b ? a : b; }
inline float fmax2(float a, float b) { return a > b ? a : b; }
// orig: (host) mrp_drop_shadows_volumes into `out`'s memory (its vertices from the index `first` on); `boxes`: DropShadowVolumes::boxes
void shadow_prisms(const DropShadowFrame& f, const float cam[3], uint32_t ring, float step, uint32_t first, ShadowPrisms& out, std::vector<float>& boxes) {
    boxes.clear();
    static uint32_t s_ring = 0;
    static float s_cos[40], s_sin[40], s_grow = 1.0f;
    if (s_ring != ring) {
        s_ring = ring;
        for (uint32_t k = 0; k < ring; ++k) {
            const float a = 6.2831853f * static_cast<float>(ring - 1) / static_cast<float>(ring) * static_cast<float>(k) / static_cast<float>(ring - 1);
            s_cos[k] = std::cos(a);
            s_sin[k] = std::sin(a);
        }
        s_grow = 1.0f / std::cos(3.14159265f / static_cast<float>(ring));
    }
    // (the corners' numbers put together here, in the cache; copied beside the vertices by the caller)
    static std::vector<uint16_t> s_front, s_back;
    const size_t most = 12 * static_cast<size_t>(shadow_points_most(f, ring));
    if (s_front.size() < most) {
        s_front.resize(most);
        s_back.resize(most);
    }
    float o2[2 * 40];
    float* v = out.v;
    uint16_t* fi = s_front.data();
    uint16_t* bi = s_back.data();
    const auto line_zero = [](float* p) {
        if ((reinterpret_cast<uintptr_t>(p) & 31u) == 0) __asm__ volatile("dcbz 0,%0" : : "r"(p) : "memory");
    };
    for (const DropShadowCaster& c : f.casters) {
        const float* d = c.dir;
        if (!(std::fabs(d[2]) > 0.05f) || c.z_near == c.z_far) continue;  // (a light along the ground; an empty slab)
        float U[3], V[3];
        {
            const float ax[3] = {std::fabs(d[0]) < 0.9f ? 1.0f : 0.0f, std::fabs(d[0]) < 0.9f ? 0.0f : 1.0f, 0.0f};
            U[0] = d[1] * ax[2] - d[2] * ax[1];
            U[1] = d[2] * ax[0] - d[0] * ax[2];
            U[2] = d[0] * ax[1] - d[1] * ax[0];
            const float l = std::sqrt(U[0] * U[0] + U[1] * U[1] + U[2] * U[2]);
            for (float& x : U) x /= l;
            V[0] = d[1] * U[2] - d[2] * U[1];
            V[1] = d[2] * U[0] - d[0] * U[2];
            V[2] = d[0] * U[1] - d[1] * U[0];
        }
        const float zlo = std::min(c.z_near, c.z_far), zhi = std::max(c.z_near, c.z_far);
        const float cu = cam[0] * U[0] + cam[1] * U[1] + cam[2] * U[2], cv = cam[0] * V[0] + cam[1] * V[1] + cam[2] * V[2];
        // an outline point's line, u U + v V + t d, at a plane z: x and y are linear in u, v and z
        const float kx = d[0] / d[2], ky = d[1] / d[2];
        const float xu = U[0] - U[2] * kx, xv = V[0] - V[2] * kx, yu = U[1] - U[2] * ky, yv = V[1] - V[2] * ky;
        const float hx = zhi * kx, hy = zhi * ky, lx = zlo * kx, ly = zlo * ky;
        float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
        const bool slab = cam[2] >= zlo && cam[2] <= zhi, over = cam[2] > zhi, under = cam[2] < zlo;
        for (uint32_t i = c.first; i < c.first + c.count && i < f.prims.size(); ++i) {
            const DropShadowPrim& p = f.prims[i];
            const float a0u = p.c0[0] * U[0] + p.c0[1] * U[1] + p.c0[2] * U[2], a0v = p.c0[0] * V[0] + p.c0[1] * V[1] + p.c0[2] * V[2];
            const float r0 = std::max(p.r0, 0.0f), r1 = std::max(p.r1, 0.0f);
            bool one = !p.capsule;
            float b0u = 0.0f, b0v = 0.0f, L = 0.0f;
            if (p.capsule) {
                b0u = p.c1[0] * U[0] + p.c1[1] * U[1] + p.c1[2] * U[2];
                b0v = p.c1[0] * V[0] + p.c1[1] * V[1] + p.c1[2] * V[2];
                L = std::sqrt((b0u - a0u) * (b0u - a0u) + (b0v - a0v) * (b0v - a0v));
                if (!(L > std::fabs(r0 - r1) + 1e-4f)) one = true;  // (one circle holds the other: the larger alone)
            }
            float* o = o2;
            if (one) {
                const bool far = p.capsule && r1 > r0;
                const float cu0 = far ? b0u : a0u, cv0 = far ? b0v : a0v, r = far ? r1 : r0;
                if (!(r > 0.0f)) continue;
                for (uint32_t k = 0; k < ring; ++k, o += 2) {
                    o[0] = cu0 + r * s_grow * s_cos[k];
                    o[1] = cv0 + r * s_grow * s_sin[k];
                }
            } else {
                // (the outer tangents' points: the axis' direction e turned by al to either side, cos al = (r0 - r1) / L)
                const float ce = (b0u - a0u) / L, se = (b0v - a0v) / L, ca = std::clamp((r0 - r1) / L, -1.0f, 1.0f), sa = std::sqrt(std::max(0.0f, 1.0f - ca * ca));
                const float al = std::acos(ca);
                const int nb = std::max(1, static_cast<int>(std::lround(static_cast<float>(ring) * al / 6.2831853f)));
                const int na = std::max(1, static_cast<int>(std::lround(static_cast<float>(ring) * (6.2831853f - 2.0f * al) / 6.2831853f)));
                const auto arc = [&](float cu0, float cv0, float r, float cs, float sn, float turn, int steps) {
                    const float ct = std::cos(turn), st = std::sin(turn), g = r * s_grow;
                    for (int k = 0;; ++k) {
                        o[0] = cu0 + g * cs;
                        o[1] = cv0 + g * sn;
                        o += 2;
                        if (k == steps) break;
                        const float c1 = cs * ct - sn * st;
                        sn = sn * ct + cs * st;
                        cs = c1;
                    }
                };
                arc(b0u, b0v, r1, ce * ca + se * sa, se * ca - ce * sa, 2.0f * al / static_cast<float>(nb), nb);
                arc(a0u, a0v, r0, ce * ca - se * sa, se * ca + ce * sa, (6.2831853f - 2.0f * al) / static_cast<float>(na), na);
            }
            const uint32_t n = static_cast<uint32_t>(o - o2) / 2;
            o[0] = o2[0];  // (the outline closed)
            o[1] = o2[1];
            const uint32_t base = first + static_cast<uint32_t>(v - out.v) / 4;
            bool inside = slab;
            for (uint32_t k = 0; k < n; ++k, v += 8) {
                const float u = o2[2 * k], w = o2[2 * k + 1];
                const float x = u * xu + w * xv, y = u * yu + w * yv;
                x0 = fmin2(x0, x);
                x1 = fmax2(x1, x);
                y0 = fmin2(y0, y);
                y1 = fmax2(y1, y);
                line_zero(v);
                v[0] = x + hx;
                v[1] = y + hy;
                v[2] = zhi;
                v[3] = step;
                v[4] = x + lx;
                v[5] = y + ly;
                v[6] = zlo;
                v[7] = step;
                // the side to the next point: toward the camera where that is right of the edge (the camera inside the outline: left of all)
                const uint32_t a = base + 2 * k, b = k + 1 == n ? base : a + 2;
                const bool fr = (o2[2 * k + 3] - w) * (cu - u) - (o2[2 * k + 2] - u) * (cv - w) > 0.0f;
                if (fr) inside = false;
                uint16_t*& at = fr ? fi : bi;
                uint16_t* const q = at;
                at += 6;
                q[0] = static_cast<uint16_t>(a);
                q[1] = static_cast<uint16_t>(a + 1);
                q[2] = static_cast<uint16_t>(b);
                q[3] = static_cast<uint16_t>(a + 1);
                q[4] = static_cast<uint16_t>(b + 1);
                q[5] = static_cast<uint16_t>(b);
            }
            ++out.prisms;
            if (inside) ++out.inside;
            // the caps: the upper one's outward side up, the lower one's down
            uint16_t*& up = over ? fi : bi;
            uint16_t*& down = under ? fi : bi;
            for (uint32_t k = 2; k < n; ++k) {
                up[0] = static_cast<uint16_t>(base);
                up[1] = static_cast<uint16_t>(base + 2 * k - 2);
                up[2] = static_cast<uint16_t>(base + 2 * k);
                up += 3;
                down[0] = static_cast<uint16_t>(base + 1);
                down[1] = static_cast<uint16_t>(base + 2 * k + 1);
                down[2] = static_cast<uint16_t>(base + 2 * k - 1);
                down += 3;
            }
        }
        if (x1 >= x0) boxes.insert(boxes.end(), {x0 + fmin2(hx, lx), y0 + fmin2(hy, ly), zlo, x1 + fmax2(hx, lx), y1 + fmax2(hy, ly), zhi});
        else boxes.insert(boxes.end(), {1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f});
    }
    out.verts = static_cast<uint32_t>(v - out.v) / 4;
    out.front = s_front.data();
    out.back = s_back.data();
    out.nf = static_cast<uint32_t>(fi - s_front.data());
    out.nb = static_cast<uint32_t>(bi - s_back.data());
}
// orig: (host) (testing, RAC1_WIIU_SHADOWS_FAST=2) the prisms against mrp_drop_shadows_volumes': the same faces to either side, how far their
// corners and the casters' boxes
struct ShadowCheck {
    uint64_t frames = 0, faces = 0, lists = 0, inside = 0;
    double box = 0.0, corner = 0.0;
} g_shc;
void shadow_check(const DropShadowFrame& f, const float cam[3], int ring, uint32_t first, const ShadowPrisms& P, const std::vector<float>& boxes) {
    static DropShadowVolumes old;
    mrp_drop_shadows_volumes(f, cam, ring, old);
    ++g_shc.frames;
    g_shc.faces += (P.nf + P.nb) / 3;
    if (old.inside != P.inside) ++g_shc.inside;
    if (old.front.size() != 3 * P.nf || old.back.size() != 3 * P.nb || old.boxes.size() != boxes.size()) {
        if (g_shc.lists++ < 8)
            std::printf("[wiiu] mrp_world_gx2: the prisms' faces DIFFER: %zu and %zu corners toward the camera and away, %u and %u here\n", old.front.size() / 3, old.back.size() / 3, P.nf, P.nb);
        return;
    }
    for (size_t k = 0; k < boxes.size(); ++k) g_shc.box = std::max(g_shc.box, static_cast<double>(std::fabs(boxes[k] - old.boxes[k])));
    const auto far = [&](const std::vector<float>& a, const uint16_t* ix, uint32_t n) {
        for (uint32_t k = 0; k < n; ++k)
            for (uint32_t q = 0; q < 3; ++q) g_shc.corner = std::max(g_shc.corner, static_cast<double>(std::fabs(P.v[4 * (ix[k] - first) + q] - a[3 * k + q])));
    };
    far(old.front, P.front, P.nf);
    far(old.back, P.back, P.nb);
}
}  // namespace

// orig: (host) see mrp_world_gx2.h
// (the shaders asked for at the first frame, not at the first shadow: read from the SD, 20 ms, in the middle of the game)
bool mrp_world_gx2_shadows_wanted() { return g_ready && g_drop_shadows_gpu != 0 && shadow_shaders() && mrp_drop_shadows_view() != nullptr; }

// orig: (host) see mrp_world_gx2.h
bool mrp_world_gx2_draw_shadows(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp) {
    if (!g_ready || cb == nullptr || db == nullptr || g_drop_shadows_gpu == 0) return false;
    const DropShadowFrame* f = mrp_drop_shadows_view();
    if (f == nullptr || !shadow_shaders()) return false;
    const auto t0 = std::chrono::steady_clock::now();
    ++g_shs.calls;
    static const int ring = std::getenv("RAC1_WIIU_SHADOWS_GPU_RING") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_SHADOWS_GPU_RING")) : 12;
    static const float dark = (std::getenv("RAC1_WIIU_SHADOWS_GPU_DARK") != nullptr ? static_cast<float>(std::atof(std::getenv("RAC1_WIIU_SHADOWS_GPU_DARK"))) : 25.0f) / 100.0f;
    static const float soft = std::getenv("RAC1_WIIU_SHADOWS_GPU_SOFT") != nullptr ? static_cast<float>(std::atof(std::getenv("RAC1_WIIU_SHADOWS_GPU_SOFT"))) : 2.5f;
    static const int debug = std::getenv("RAC1_WIIU_SHADOWS_GPU_DEBUG") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_SHADOWS_GPU_DEBUG")) : 0;
    float cam[3];
    if (!mrp_drop_shadows_camera(g_gx2_view.vp, cam)) return false;
    static DropShadowVolumes vol;
    static const int fast_mode = std::getenv("RAC1_WIIU_SHADOWS_FAST") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_SHADOWS_FAST")) : 1;
    // the vertices: the quads (the clear's 0, the inside prisms' step; a strip over the window, the scissor cuts it), the prisms'; the
    // darkening's quad before them in the fast form, after them in the other
    // (the counters' step: 1.25 / 255 - one count whether the colour buffer rounds or truncates the blend's result (the first build's
    // 1 / 255 with a reverse subtract lost its counts: 0.99998 truncated; 2026-10-30, the console's picture), 255 faces before saturating)
    constexpr float kStep = 1.25f / 255.0f;
    constexpr uint32_t kQuads = 8, kDark = 3u * 4u * 32u;  // (the darkening's quad, the two of the blocks)
    const uint32_t points = shadow_points_most(*f, shadow_ring(ring));
    const bool fast = fast_mode != 0 && debug != 3 && points != 0 && kQuads + 2 * points <= 0xffffu;
    ShadowPrisms pr;
    float *fast_vb = nullptr, *fast_dq = nullptr;
    uint16_t* fast_ix = nullptr;
    if (fast) {
        auto* const p = static_cast<uint8_t*>(geo_alloc(kDark + (kQuads + 2 * points) * 16u));
        if (p == nullptr) return false;
        fast_dq = reinterpret_cast<float*>(p);
        fast_vb = reinterpret_cast<float*>(p + kDark);
        pr.v = fast_vb + 4 * kQuads;
        shadow_prisms(*f, cam, shadow_ring(ring), kStep, kQuads, pr, vol.boxes);
        vol.inside = pr.inside;
        vol.prisms = pr.prisms;
        if (fast_mode == 2) shadow_check(*f, cam, ring, kQuads, pr, vol.boxes);
        if (pr.nf + pr.nb == 0) return false;
        fast_ix = static_cast<uint16_t*>(geo_alloc((pr.nf + pr.nb) * 2u));
        if (fast_ix == nullptr) return false;
        std::memcpy(fast_ix, pr.front, pr.nf * 2u);
        std::memcpy(fast_ix + pr.nf, pr.back, pr.nb * 2u);
        DCFlushRange(fast_ix, (pr.nf + pr.nb) * 2u);
    } else {
        mrp_drop_shadows_volumes(*f, cam, ring, vol);
        if (vol.front.empty() && vol.back.empty()) return false;
    }
    const int win_w = static_cast<int>(cb->surface.width), win_h = static_cast<int>(cb->surface.height);
    // the world's viewport (top-left origin, as GX2's) and the shadows' rectangles on it: each caster's prisms' bounds projected (a corner
    // behind the camera, a prism holding it: the whole viewport), grown by the taps' reach twice (the clear's: every tap reads a cleared
    // texel), those that meet merged - the darkening's rectangles (grown once) never overlap: no pixel darkened twice
    const float vx = static_cast<float>(vp.x), vy = static_cast<float>(win_h - vp.y - vp.h), vw = static_cast<float>(vp.w), vh = static_cast<float>(vp.h);
    const float rad = soft > 0.0f ? std::max(1.0f, soft * static_cast<float>(win_h) / 1080.0f) : 0.0f;  // (the taps' radius, pixels)
    const float grow_clear = 2.0f * rad + 2.0f, grow_dark = rad + 1.0f;
    // ((2026-12-30) RAC1_WIIU_SHADOWS_COARSE) the mask by blocks first; they read up to 12 pixels past the darkening's rectangles
    const bool coarse = g_shc_on && debug == 0 && rad <= 3.0f && (win_w & 7) == 0 && (win_h & 7) == 0;
    const float grow_wide = coarse ? std::max(grow_clear, grow_dark + 13.0f) : grow_clear;
    struct Rect {
        float x0, y0, x1, y1;  // (the shadows', not grown)
    };
    static std::vector<Rect> rects;
    rects.clear();
    {
        const float* M = g_gx2_view.vp;
        bool whole = vol.inside != 0;
        for (size_t b = 0; !whole && b + 6 <= vol.boxes.size(); b += 6) {
            const float* lo = &vol.boxes[b];
            const float* hi = lo + 3;
            if (!(hi[0] >= lo[0])) continue;  // (a caster without prisms)
            Rect r{1e30f, 1e30f, -1e30f, -1e30f};
            for (int k = 0; k < 8; ++k) {
                const float P[3] = {(k & 1) ? hi[0] : lo[0], (k & 2) ? hi[1] : lo[1], (k & 4) ? hi[2] : lo[2]};
                float c[4];
                for (int q = 0; q < 4; ++q) c[q] = M[q] * P[0] + M[4 + q] * P[1] + M[8 + q] * P[2] + M[12 + q];
                if (!(c[3] > 1e-3f)) {
                    whole = true;
                    break;
                }
                const float px = vx + (c[0] / c[3] + 1.0f) * 0.5f * vw, py = vy + (1.0f - c[1] / c[3]) * 0.5f * vh;
                r.x0 = std::min(r.x0, px);
                r.x1 = std::max(r.x1, px);
                r.y0 = std::min(r.y0, py);
                r.y1 = std::max(r.y1, py);
            }
            r.x0 = std::max(r.x0, vx);
            r.y0 = std::max(r.y0, vy);
            r.x1 = std::min(r.x1, vx + vw);
            r.y1 = std::min(r.y1, vy + vh);
            if (r.x1 > r.x0 && r.y1 > r.y0) rects.push_back(r);
        }
        if (whole) {
            rects.clear();
            rects.push_back(Rect{vx, vy, vx + vw, vy + vh});
        }
        // (merged while two grown ones meet; more than 8 left: their union)
        for (bool again = true; again;) {
            again = false;
            for (size_t a = 0; a < rects.size() && !again; ++a)
                for (size_t b = a + 1; b < rects.size() && !again; ++b) {
                    const Rect& A = rects[a];
                    const Rect& B = rects[b];
                    if (A.x0 - grow_clear <= B.x1 + grow_clear && B.x0 - grow_clear <= A.x1 + grow_clear && A.y0 - grow_clear <= B.y1 + grow_clear &&
                        B.y0 - grow_clear <= A.y1 + grow_clear) {
                        rects[a] = Rect{std::min(A.x0, B.x0), std::min(A.y0, B.y0), std::max(A.x1, B.x1), std::max(A.y1, B.y1)};
                        rects.erase(rects.begin() + static_cast<std::ptrdiff_t>(b));
                        again = true;
                    }
                }
        }
        if (rects.size() > 8) {
            Rect u = rects[0];
            for (const Rect& r : rects) u = Rect{std::min(u.x0, r.x0), std::min(u.y0, r.y0), std::max(u.x1, r.x1), std::max(u.y1, r.y1)};
            rects.assign(1, u);
        }
    }
    if (rects.empty()) return false;
    ShadowMask* mask = shadow_mask(cb->surface.width, cb->surface.height);
    if (mask == nullptr) return false;
    ShadowMask* const quarters = coarse ? shadow_mask(cb->surface.width / 4, cb->surface.height / 4, g_squarters) : nullptr;
    ShadowMask* const blocks = quarters != nullptr ? shadow_mask(cb->surface.width / 8, cb->surface.height / 8, g_sblocks) : nullptr;
    // a rectangle grown by `grow` as a scissor (x, y, w, h in pixels, top-left origin)
    auto scissor = [&](const Rect& r, float grow) {
        const int x0 = std::max(0, static_cast<int>(std::floor(r.x0 - grow))), y0 = std::max(0, static_cast<int>(std::floor(r.y0 - grow)));
        const int x1 = std::min(win_w, static_cast<int>(std::ceil(r.x1 + grow))), y1 = std::min(win_h, static_cast<int>(std::ceil(r.y1 + grow)));
        GX2SetScissor(static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), static_cast<uint32_t>(std::max(1, x1 - x0)), static_cast<uint32_t>(std::max(1, y1 - y0)));
        return static_cast<uint64_t>(std::max(0, x1 - x0)) * static_cast<uint64_t>(std::max(0, y1 - y0));
    };
    Rect all = rects[0];
    for (const Rect& r : rects) all = Rect{std::min(all.x0, r.x0), std::min(all.y0, r.y0), std::max(all.x1, r.x1), std::max(all.y1, r.y1)};

    // the vertices: the quads (the clear's 0, the inside prisms' step; a strip over the window, the scissor cuts it), the faces (front, back)
    const uint32_t nf = fast ? pr.nf : static_cast<uint32_t>(vol.front.size() / 3), nb = fast ? pr.nb : static_cast<uint32_t>(vol.back.size() / 3);
    const uint32_t nverts = kQuads + (fast ? pr.verts : nf + nb);
    auto* vb = fast ? fast_vb : static_cast<float*>(geo_alloc(nverts * 16u + kDark));
    if (vb == nullptr) return false;
    {
        float* q = vb;
        const float in_val = std::min(1.0f, kStep * static_cast<float>(std::max<uint32_t>(vol.inside, 1)));  // (debug 2: one count)
        for (int k = 0; k < 2; ++k) {
            const float v = k == 0 ? 0.0f : in_val;
            const float c[16] = {-1, 1, 0, v, 1, 1, 0, v, -1, -1, 0, v, 1, -1, 0, v};
            std::memcpy(q, c, sizeof c);
            q += 16;
        }
        auto faces = [&](const std::vector<float>& src) {
            for (size_t i = 0; i + 3 <= src.size(); i += 3) {
                q[0] = src[i];
                q[1] = src[i + 1];
                q[2] = src[i + 2];
                q[3] = kStep;
                q += 4;
            }
        };
        if (!fast) {
            faces(vol.front);
            faces(vol.back);
        }
    }
    // the darkening's quad: over the whole window (the scissors cut it), clip x, y and the mask's u, v; the taps' step, the darkening,
    // 1 / the counter's step
    float* dq = fast ? fast_dq : vb + nverts * 4;
    {
        const float pu = rad / static_cast<float>(win_w), pv = rad / static_cast<float>(win_h);
        const float corners[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}};
        for (int k = 0; k < 4; ++k) {
            float* o = dq + 8 * k;
            o[0] = corners[k][0] * 2.0f - 1.0f;
            o[1] = 1.0f - corners[k][1] * 2.0f;
            o[2] = corners[k][0];
            o[3] = corners[k][1];
            o[4] = pu;
            o[5] = pv;
            o[6] = debug == 1 ? 0.6f : debug == 4 ? -1.0f : dark;
            o[7] = 255.0f;  // (the counts' difference x 255: whole counts)
            for (int q = 1; q < 3; ++q) {  // (the blocks' quads: the same corners, the step a texel of what they read)
                float* const c = o + 4 * 8 * q;
                std::memcpy(c, o, 8 * sizeof(float));
                c[4] = (q == 1 ? 1.0f : 4.0f) / static_cast<float>(win_w);
                c[5] = (q == 1 ? 1.0f : 4.0f) / static_cast<float>(win_h);
            }
        }
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, fast ? dq : vb, nverts * 16u + kDark);
    ring_gpu_invalidate();
    struct alignas(16) VpBlock {
        float m[16];
    } world_b{}, ident_b{};
    std::memcpy(world_b.m, g_gx2_view.vp, sizeof world_b.m);
    for (int k = 0; k < 4; ++k) ident_b.m[k * 5] = 1.0f;
    void* world_blk = block_of(&world_b, sizeof world_b, g_shvol_loc.size);
    void* ident_blk = block_of(&ident_b, sizeof ident_b, g_shvol_loc.size);
    if (world_blk == nullptr || ident_blk == nullptr) return false;

    const auto none = static_cast<GX2ChannelMask>(0);
    auto set_mask = [&](GX2ChannelMask m) { GX2SetTargetChannelMasks(m, none, none, none, none, none, none, none); };
    auto full_viewport = [&] { GX2SetViewport(0.0f, 0.0f, static_cast<float>(win_w), static_cast<float>(win_h), 0.0f, 1.0f); };
    // 1. the mask
    GX2SetColorBuffer(&mask->cb, GX2_RENDER_TARGET_0);
    GX2SetDepthBuffer(db);
    GX2SetShaderMode(g_shvol.vertexShader->mode);
    GX2SetFetchShader(&g_shvol.fetchShader);
    GX2SetVertexShader(g_shvol.vertexShader);
    GX2SetPixelShader(g_shvol.pixelShader);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
    GX2SetAttribBuffer(0, nverts * 16u, 16u, vb);
    set_mask(GX2_CHANNEL_MASK_RG);
    // the clears (both counters; RAC1_WIIU_SHADOWS_GPU_DEBUG=2: the front counter one, every pixel of the rectangles "inside") and the
    // inside prisms' step (the front counter): no depth, the identity
    full_viewport();
    GX2SetRasterizerClipControlEx(TRUE, FALSE, FALSE);
    GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
    GX2SetVertexUniformBlock(g_shvol_loc.loc, g_shvol_loc.size, ident_blk);
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
    for (const Rect& r : rects) {
        scissor(r, grow_wide);
        GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_STRIP, 4, 0, 1);
    }
    GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_ONE, GX2_BLEND_COMBINE_MODE_ADD, FALSE, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_ONE,
                       GX2_BLEND_COMBINE_MODE_ADD);
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 1, FALSE, TRUE);
    set_mask(GX2_CHANNEL_MASK_R);
    if (debug == 2) {  // (testing (a): the darkening and the mask's reading alone - the rectangles darkened whole)
        for (const Rect& r : rects) {
            scissor(r, grow_clear);
            GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_STRIP, 4, 4, 1);
        }
    }
    scissor(all, grow_clear);  // (the faces: within the rectangles' union - every prism inside its caster's rectangle)
    if (vol.inside != 0 && debug != 2) GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_STRIP, 4, 4, 1);
    // the faces: the world's projection and viewport, the depth tested as the passes test it (LEQUAL, no writes); those toward the camera
    // counted in red, the others in green - adds alone (no subtraction: a counter never under 0, the blend's rounding the same both ways)
    GX2SetViewport(vx, vy, vw, vh, 0.0f, 1.0f);
    GX2SetRasterizerClipControlEx(TRUE, TRUE, FALSE);
    GX2SetDepthOnlyControl(TRUE, FALSE, GX2_COMPARE_FUNC_LEQUAL);
    GX2SetVertexUniformBlock(g_shvol_loc.loc, g_shvol_loc.size, world_blk);
    if (debug != 2) {
        if (nf != 0 && fast) GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, nf, GX2_INDEX_TYPE_U16, fast_ix, 0, 1);
        else if (nf != 0) GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, nf, 8, 1);
        set_mask(GX2_CHANNEL_MASK_G);
        if (nb != 0 && fast) GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, nb, GX2_INDEX_TYPE_U16, fast_ix + nf, 0, 1);
        else if (nb != 0) GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, nb, 8 + nf, 1);
    }
    if (debug == 3) {  // (testing (b): the prisms' faces toward the camera, white, on the frame where they pass the depth test - no mask read)
        GX2SetColorBuffer(cb, GX2_RENDER_TARGET_0);
        GX2SetDepthBuffer(db);
        GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
        set_mask(GX2_CHANNEL_MASK_RGB);
        scissor(Rect{vx, vy, vx + vw, vy + vh}, 0.0f);
        // (the faces' value 1.25 / 255 in all channels: drawn again from a copy whose value is 1, white)
        if (auto* wv = static_cast<float*>(geo_alloc(nf * 16u)); wv != nullptr && nf != 0) {
            for (uint32_t i = 0; i < nf; ++i) {
                std::memcpy(wv + 4 * i, vb + 4 * (8 + i), 12);
                wv[4 * i + 3] = 1.0f;
            }
            GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, wv, nf * 16u);
            GX2SetAttribBuffer(0, nf * 16u, 16u, wv);
            GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, nf, 0, 1);
        }
    }
    // 2. the darkening: the mask's pixels out of the colour cache, the texture cache emptied over them
    GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), mask->cb.surface.image, mask->cb.surface.imageSize);
    if (blocks != nullptr) {  // (the mask by blocks: those the darkening's rectangles touch)
        GX2SetDepthBuffer(db);
        GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
        GX2SetRasterizerClipControlEx(TRUE, FALSE, FALSE);
        GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
        set_mask(GX2_CHANNEL_MASK_RG);
        GX2SetShaderMode(g_shcoarse.vertexShader->mode);
        GX2SetFetchShader(&g_shcoarse.fetchShader);
        GX2SetVertexShader(g_shcoarse.vertexShader);
        GX2SetPixelShader(g_shcoarse.pixelShader);
        GX2SetPixelSampler(&g_shlinear, g_shcoarse_tex);
        GX2SetAttribBuffer(0, kDark, 32u, dq);
        for (int step = 0; step < 2; ++step) {
            ShadowMask* const to = step == 0 ? quarters : blocks;
            GX2SetColorBuffer(&to->cb, GX2_RENDER_TARGET_0);
            GX2SetViewport(0.0f, 0.0f, static_cast<float>(to->w), static_cast<float>(to->h), 0.0f, 1.0f);
            GX2SetPixelTexture(step == 0 ? &mask->tex : &quarters->tex, g_shcoarse_tex);
            for (const Rect& r : rects) {
                int x0 = std::max(0, static_cast<int>(std::floor(r.x0 - grow_dark))) / 8, y0 = std::max(0, static_cast<int>(std::floor(r.y0 - grow_dark))) / 8;
                int x1 = (std::min(win_w, static_cast<int>(std::ceil(r.x1 + grow_dark))) + 7) / 8, y1 = (std::min(win_h, static_cast<int>(std::ceil(r.y1 + grow_dark))) + 7) / 8;
                if (step == 0) {  // (the 4 x 4 blocks of them, and one more on each side)
                    x0 = std::max(0, 2 * x0 - 1);
                    y0 = std::max(0, 2 * y0 - 1);
                    x1 = std::min(static_cast<int>(to->w), 2 * x1 + 1);
                    y1 = std::min(static_cast<int>(to->h), 2 * y1 + 1);
                }
                GX2SetScissor(static_cast<uint32_t>(x0), static_cast<uint32_t>(y0), static_cast<uint32_t>(std::max(1, x1 - x0)), static_cast<uint32_t>(std::max(1, y1 - y0)));
                GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_STRIP, 4, 4 * (step + 1), 1);
            }
            GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), to->cb.surface.image, to->cb.surface.imageSize);
        }
    }
    const WHBGfxShaderGroup& shdark = blocks != nullptr ? g_shdark_c : g_shdark;
    const uint32_t shdark_tex = blocks != nullptr ? g_shdark_c_tex : g_shdark_tex;
    GX2SetColorBuffer(cb, GX2_RENDER_TARGET_0);
    GX2SetDepthBuffer(db);
    GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
    GX2SetRasterizerClipControlEx(TRUE, FALSE, FALSE);
    full_viewport();
    GX2SetShaderMode(shdark.vertexShader->mode);
    GX2SetFetchShader(&shdark.fetchShader);
    GX2SetVertexShader(shdark.vertexShader);
    GX2SetPixelShader(shdark.pixelShader);
    GX2SetPixelTexture(&mask->tex, shdark_tex);
    GX2SetPixelSampler(&g_shdark_sampler, shdark_tex);
    if (blocks != nullptr) {
        GX2SetPixelTexture(&blocks->tex, g_shdark_c_blocks);
        GX2SetPixelSampler(&g_shdark_sampler, g_shdark_c_blocks);
    }
    GX2SetAttribBuffer(0, 4u * 32u, 32u, dq);
    GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_ZERO, GX2_BLEND_MODE_SRC_COLOR, GX2_BLEND_COMBINE_MODE_ADD, FALSE, GX2_BLEND_MODE_ZERO, GX2_BLEND_MODE_ONE,
                       GX2_BLEND_COMBINE_MODE_ADD);
    GX2SetColorControl(GX2_LOGIC_OP_COPY, debug == 4 ? 0 : 1, FALSE, TRUE);  // (testing (c), debug 4: the raw counts written as they are)
    set_mask(debug == 1 ? static_cast<GX2ChannelMask>(GX2_CHANNEL_MASK_G | GX2_CHANNEL_MASK_B) : GX2_CHANNEL_MASK_RGB);  // (testing: red shadows)
    uint64_t px = 0;
    if (debug != 3)
        for (const Rect& r : rects) {
            px += scissor(r, grow_dark);
            GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_STRIP, 4, 0, 1);
        }
    // the state as the 3D's backends leave it
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
    set_mask(GX2_CHANNEL_MASK_RGBA);
    GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
    GX2SetRasterizerClipControlEx(TRUE, TRUE, FALSE);
    GX2SetScissor(0, 0, static_cast<uint32_t>(win_w), static_cast<uint32_t>(win_h));
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);

    ++g_shs.drawn;
    g_shs.casters += f->casters.size();
    g_shs.prisms += vol.prisms;
    g_shs.tris += nf + nb;
    g_shs.inside += vol.inside;
    g_shs.pixels += px;
    g_shs.rects += rects.size();
    g_shs.cpu_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (g_shs.calls % 300 == 0 && g_shs.drawn != 0) {
        const double n = static_cast<double>(g_shs.drawn);
        std::printf("[wiiu] mrp_world_gx2: drop shadows on the GPU, last 300 calls: %llu drawn; a call %.1f casters, %.1f prisms, %.0f faces, %.2f holding the camera, "
                    "%.0f K pixels darkened in %.1f rectangles, CPU %.3f ms\n",
                    static_cast<unsigned long long>(g_shs.drawn), static_cast<double>(g_shs.casters) / n, static_cast<double>(g_shs.prisms) / n,
                    static_cast<double>(g_shs.tris) / n, static_cast<double>(g_shs.inside) / n, static_cast<double>(g_shs.pixels) / n / 1000.0, static_cast<double>(g_shs.rects) / n, g_shs.cpu_ms / n);
        if (g_shc.frames != 0) {
            std::printf("[wiiu] mrp_world_gx2: the prisms against the slower form, %llu frames: %llu faces, %llu frames with others, %llu with another place of the camera; "
                        "the farthest corner %.7f, box %.7f\n",
                        static_cast<unsigned long long>(g_shc.frames), static_cast<unsigned long long>(g_shc.faces), static_cast<unsigned long long>(g_shc.lists),
                        static_cast<unsigned long long>(g_shc.inside), g_shc.corner, g_shc.box);
            g_shc = ShadowCheck{};
        }
        std::fflush(stdout);
        g_shs = ShadowStats{};
    }
    return true;
}

}  // namespace rac1
