// The MRP's 2D drawn with GX2 on the Wii U (how a caller uses it: mrp_2d_gx2.h). A port of mrp_2d.cpp's OpenGL submit (gl_submit)
// over the same CPU build, read through mrp_2d_backend.inc (mrp2d::build: the vertices in frame pixels, the runs in the chain's
// order with their state), with what the GS replica's GX2 backend (gs_draw_gx2.cpp) learned on the console:
//
// - the vertices: the build's, mapped to clip space here (mrp_2d.cpp's VS: the frame's x about its centre by the run's x scale, a
//   render target's GS pixels; the GS's row 0 at GX2's top in both, a target's row 0 its texture's row 0), plus their window pixel
//   position (the DATE test's, gl_FragCoord in mrp_2d.cpp), 64 bytes each, one ring allocation a call, a run drawn from its first
//   vertex (GX2DrawEx's first vertex); 32-bit floats as the PPC writes them;
// - per run the pixel shader's uniform block (std140, written with each 32-bit word swapped: GX2 reads uniform blocks as
//   little-endian words), the GS's state as mrp_2d.cpp's uniforms: TME / TFX / TCC, the alpha test and its fail modes, FGE and
//   FOGCOL, the raw alpha of a render target, the screen-reading modes, the mip levels;
// - the textures: one GX2 texture per decoded image (TexImage::id: an image never changes under its id), linear, the texels'
//   bytes as the PPC holds them with the component map putting them back (gs_draw_gx2.cpp's make_texture); returned to a pool by
//   size (g_pool) when the image is gone (a texture the game changed) or unused for kTexKeep calls, refilled in place for the next
//   image of that size, and destroyed after kTexKeep calls unused in the pool, or past kTexCap, at a level change all
//   (mrp_2d_clear_caches);
// - the render targets (a FRAME page the frame samples): a colour buffer per (page, width, height) as large as the build says
//   (Item::rt_w / rt_h, scaled by RAC1_2D_RT_SCALE, noted back with mrp2d::rt_size_note), cleared when made or when a page switches
//   between sizes, kept across frames, the raw GS alpha in them; a run that blends with the source alpha into one is drawn twice,
//   the colour then the raw alpha (gs_draw_gx2.cpp: GX2 has no second output here);
// - the primitives that read the screen (Item::alone: DATE, the frame sampled as a texture): the colour buffer's box around them
//   copied first (GX2CopySurfaceEx) into a texture of the screen's size, which the pixel shader reads with texelFetch (the copy's
//   rows from the top: its y flipped from the build's GL rows); the copy changes the GPU's state, so the context and this call's
//   state are set again after it.
//
// - the menus' item models (type 8, Item::kHost3d): the mobys' backend draws them into the target at their place in the order
//   (mrp_moby_gx2_draw_target), with a depth buffer of the target's own (rt_depth), cleared at the first of a run.
//
// - the frame's stored picture (type 7, Item::kPicture: the Vendor's screens): the viewport's screen_picture, over the whole screen.
//
// Not drawn (yet): the 2D's own Z test in a render target (mrp_2d.cpp's Item::rt_depth: ZTST NEVER draws nothing, the others are
// drawn untested, as gs_draw_gx2.cpp). The game's projected 3D on the GIF path is left out by the build without the frame's depth
// (BuildOptions::drop_gif_3d: a 3D drawn at another size, RAC1_WIIU_3D_SCALE), Z-tested against it otherwise (mrp_2d_gx2_draw's
// `depth`). Host code.
#include <ports/wiiu/game/wiiu_split.h>
#include "mrp_2d_gx2.h"

#include "gs_draw_gx2.h"
#include "mrp_moby_gx2.h"
#include "mrp_world_gx2.h"

#include <game/render/mrp_2d.h>
#include <game/render/mrp_2d_backend.inc>

#include <coreinit/memdefaultheap.h>
#include <gx2/clear.h>
#include <gx2/context.h>
#include <gx2/draw.h>
#include <gx2/enum.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/surface.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <whb/gfx.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "gx2_counters.h"  // (after every GX2 header: the frame's GX2 work counted)

namespace rac1 {

namespace {

using mrp2d::Built;
using mrp2d::Item;
using mrp2d::Key;

// The vertex as the shaders read it (ports/wiiu/shaders/mrp_2d.vert)
struct GV {
    float x, y, z;  // clip space (z: the window depth x 2 - 1, 0 without a Z test)
    float r, g, b, a;
    float s, t, q;
    float f;
    float c0, c1, c2, c3;
    float wx, wy;  // the window pixel position, from the colour buffer's top left
};
static_assert(sizeof(GV) == 68);

// The pixel shader's uniform block (mrp_2d.frag's Mrp2dPixel, std140)
struct alignas(16) Block {
    float fog_col[4];
    int32_t a[4];  // TME, TFX, TCC, ATE
    int32_t b[4];  // ATST, AREF, AFAIL, FGE
    int32_t c[4];  // the raw GS alpha written, the AFAIL pass, the frame sampled, DATE
    int32_t d[4];  // DATM, mip levels after the first, the first level, LCM
    int32_t e[4];  // MXL, the window's height, 0, 0
    float mip[4];  // K, 2^L
    float scr_map[4];
    bool operator==(const Block& o) const { return std::memcmp(this, &o, sizeof *this) == 0; }
};
static_assert(sizeof(Block) == 128);

bool g_ready = false;
WHBGfxShaderGroup g_sh{};
uint32_t g_block_loc = 0, g_block_size = sizeof(Block);
// the samplers' locations: uTexture, uScreen, uMip1..3
uint32_t g_smp_loc[5] = {0, 1, 2, 3, 4};

// (2026-12-26, the GPU's time in the menus: ~30 ms a frame of the pause's pages, nearly all of it mrp_2d.frag's ~60 instructions a
// pixel) the fast builds (ports/wiiu/shaders/mrp_2d_fast.frag): a run that is a colour or one texture's texels - no mip levels, no
// fogging, nothing of the screen read - drawn with straight arithmetic, the GS's functions given as terms (fast_terms).
// RAC1_WIIU_2D_FAST=0: every run with mrp_2d.frag.
enum { kFastColour = 0, kFastTex = 2, kFastCell = 4, kFastN = 6 };  // (+ 1: with the alpha test)
const char* const kFastFile[kFastN] = {"mrp_2d_fast", "mrp_2d_fast_at", "mrp_2d_fast_tex", "mrp_2d_fast_tex_at", "mrp_2d_fast_cell", "mrp_2d_fast_cell_at"};
const bool g_fast_on = std::getenv("RAC1_WIIU_2D_FAST") == nullptr || std::atoi(std::getenv("RAC1_WIIU_2D_FAST")) != 0;
struct FastShader {
    WHBGfxShaderGroup sh{};
    uint32_t block = 0, size = 0, smp = 0;  // (the block's and the sampler's locations)
};
FastShader g_fast[kFastN];
bool g_fast_ready = false;  // (all of them loaded)
// mrp_2d_fast.frag's Fast2d (std140)
struct alignas(16) FastBlock {
    float rgb[4];    // the texture function o = t (A + B c) + C c.a: RGB's A, B, C, 0
    float alpha[4];  // alpha's A, B, C, then the scale of the alpha written
    float at[4];     // the alpha test: y = a 255 - r, pass when y m + |y| n >= th
    bool operator==(const FastBlock& o) const { return std::memcmp(this, &o, sizeof *this) == 0; }
};
static_assert(sizeof(FastBlock) == 48);

// orig: (host) a run's GS functions as mrp_2d_fast.frag's terms: the texture function (mrp_2d.frag's branches by TFX / TCC), the alpha
// test, the alpha written raw (the GS's own, a render target's) or as 0x80 = 1.0
void fast_terms(const Key& k, bool textured, bool at, bool raw, FastBlock& b) {
    constexpr float k2 = 255.0f / 128.0f;
    const bool tcc = k.tcc != 0;
    float ra = 0.0f, rb = 0.0f, rc = 0.0f, aa = 0.0f, ab = 0.0f, ac = 1.0f;  // (alpha with TCC off: the colour's)
    if (textured) {
        if (k.tfx == 0) {  // MODULATE
            rb = k2;
            if (tcc) { ab = k2; ac = 0.0f; }
        } else if (k.tfx == 1) {  // DECAL
            ra = 1.0f;
            if (tcc) { aa = 1.0f; ac = 0.0f; }
        } else {  // HIGHLIGHT, HIGHLIGHT2
            rb = k2;
            rc = 1.0f;
            if (tcc) { aa = 1.0f; ac = k.tfx == 2 ? 1.0f : 0.0f; }
        }
    }
    b = FastBlock{{ra, rb, rc, 0.0f}, {aa, ab, ac, raw ? 1.0f : k2}, {0.0f, 0.0f, 0.0f, 0.0f}};
    if (!at) return;
    // (the GS compares whole numbers; here a = o.a 255 is a product of a few roundings, so a bound is met from 1/1024 before it and
    // passed from 1/1024 after it - the products' own steps are 1/128)
    constexpr float e = 1.0f / 1024.0f;
    const float r = static_cast<float>(k.aref);
    switch (k.atst) {
        case 0: b.at[3] = 1.0f; break;                                                                  // NEVER: 0 >= 1
        case 2: b.at[0] = r; b.at[1] = -1.0f; b.at[3] = e; break;                                       // LESS
        case 3: b.at[0] = r; b.at[1] = -1.0f; b.at[3] = -e; break;                                      // LEQUAL
        case 4: b.at[0] = r; b.at[2] = -1.0f; b.at[3] = -0.49999997f; break;                            // EQUAL: |y| < 0.5
        case 5: b.at[0] = r; b.at[1] = 1.0f; b.at[3] = -e; break;                                       // GEQUAL
        case 6: b.at[0] = r; b.at[1] = 1.0f; b.at[3] = e; break;                                        // GREATER
        case 7: b.at[0] = r; b.at[2] = 1.0f; b.at[3] = 0.5f; break;                                     // NOTEQUAL
        default: break;                                                                                 // ALWAYS: 0 >= 0
    }
}

// The vertices and blocks, appended to a ring in MEM2 (gs_draw_gx2.cpp's): before the ring wraps over what the GPU may still read the
// CPU waits for it only if the current frame's allocations exceed half the ring.
const bool g_ring_nowait = std::getenv("RAC1_WIIU_RING_NOWAIT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_RING_NOWAIT")) != 0;
constexpr uint32_t kRingBytes = 8u << 20;
uint8_t* g_ring = nullptr;
uint32_t g_ring_off = 0;
Gx2RingUse g_ring_use;  // (Gx2RingUse: this host frame's bytes and the frame before's)
uint64_t g_ring_wraps = 0;

void* ring_alloc(uint32_t bytes, uint32_t align) {
    uint32_t off = (g_ring_off + align - 1) & ~(align - 1);
    if (bytes > kRingBytes) return nullptr;
    if (off + bytes > kRingBytes) {
        g_ring_use.cur += (kRingBytes - g_ring_off) + bytes;
        if (!g_ring_nowait || g_ring_use.must_wait(kRingBytes)) {
            GX2DrawDone();
            g_ring_use.waited(bytes);
        }
        off = 0;
        ++g_ring_wraps;
    } else {
        g_ring_use.cur += (off - g_ring_off) + bytes;
    }
    g_ring_off = off + bytes;
    return g_ring + off;
}

// ---- RAC1_2D_TEX_STATS=N (testing): the GPU textures' churn, a line every N calls ----

struct TexStats {
    uint64_t made = 0, reused = 0, freed = 0, rt_made = 0, calls = 0;
    int64_t bytes = 0, peak = 0, rt_bytes = 0;
    std::map<std::string, uint64_t> src;            // made / reused since the last line, by source
    std::unordered_map<uint64_t, std::string> tag;  // image id -> its source
};
TexStats g_ts;
const int g_ts_every = [] {
    const char* e = std::getenv("RAC1_2D_TEX_STATS");
    return e == nullptr ? 0 : std::max(1, std::atoi(e));
}();

void ts_tag(const gs::TexImage* img, uint64_t tex0) {
    if (g_ts_every == 0 || img == nullptr || g_ts.tag.count(img->id) != 0) return;
    char b[64];
    std::snprintf(b, sizeof b, "psm%02x %dx%d tbp%04x", static_cast<unsigned>((tex0 >> 20) & 0x3f), img->w, img->h, static_cast<unsigned>(tex0 & 0x3fff));
    g_ts.tag[img->id] = b;
}

void ts_made(const gs::TexImage* img, bool reused) {
    if (g_ts_every == 0) return;
    if (reused) {
        ++g_ts.reused;
    } else {
        ++g_ts.made;
        g_ts.bytes += static_cast<int64_t>(img->w) * img->h * 4;
        g_ts.peak = std::max(g_ts.peak, g_ts.bytes + g_ts.rt_bytes);
    }
    const auto t = g_ts.tag.find(img->id);
    ++g_ts.src[(t != g_ts.tag.end() ? t->second : std::string("?")) + (reused ? " reused" : " made")];
}

void ts_freed(int w, int h) {
    if (g_ts_every == 0) return;
    ++g_ts.freed;
    g_ts.bytes -= static_cast<int64_t>(w) * h * 4;
}

void ts_rt(int64_t before, int64_t after) {
    if (g_ts_every == 0) return;
    ++g_ts.rt_made;
    g_ts.rt_bytes += after - before;
    g_ts.peak = std::max(g_ts.peak, g_ts.bytes + g_ts.rt_bytes);
}

void ts_print(size_t held, size_t pool_count) {
    if (g_ts_every == 0 || ++g_ts.calls % static_cast<uint64_t>(g_ts_every) != 0) return;
    std::printf("[2d-tex] call %llu: made %llu reused %llu destroyed %llu rt-made %llu | held %zu pooled %zu, %.1f MB + targets %.1f MB (peak %.1f MB)\n",
                static_cast<unsigned long long>(g_ts.calls), static_cast<unsigned long long>(g_ts.made), static_cast<unsigned long long>(g_ts.reused),
                static_cast<unsigned long long>(g_ts.freed), static_cast<unsigned long long>(g_ts.rt_made), held, pool_count,
                static_cast<double>(g_ts.bytes) / 1048576.0, static_cast<double>(g_ts.rt_bytes) / 1048576.0, static_cast<double>(g_ts.peak) / 1048576.0);
    for (const auto& [s, n] : g_ts.src) std::printf("[2d-tex]   %s: %llu\n", s.c_str(), static_cast<unsigned long long>(n));
    g_ts.src.clear();
    if (g_ts.tag.size() > 65536) g_ts.tag.clear();
    std::fflush(stdout);
}

// ---- the textures ----

constexpr size_t kTexCap = 48u << 20;
constexpr uint64_t kTexKeep = 600;  // (mrp_2d.cpp's: unused for this many calls, given back to the pool / destroyed)
struct TexEntry {
    GX2Texture tex{};
    uint32_t bytes = 0;
    uint64_t last_use = 0;
    int w = 0, h = 0;
    std::weak_ptr<const gs::TexImage> src;  // (empty: an image nobody holds, kept by its use alone)
    bool owned = false;
};
struct FreeTex {
    GX2Texture tex{};
    uint32_t bytes = 0;
    uint64_t since = 0;     // the call it entered the pool
    uint64_t last_use = 0;  // the call it was last sampled by the GPU
};
std::unordered_map<uint64_t, TexEntry> g_tex;             // by the image's id
std::map<std::pair<int, int>, std::vector<FreeTex>> g_pool;  // by (w, h)
size_t g_tex_bytes = 0;
uint64_t g_call = 0;
GX2Texture g_white{}, g_black{};

// the calls the GPU may still be drawing from (a texture last sampled by one of them waited for before it is written again or freed): the
// frame before's with one frame in flight, and ((2026-11-01) RAC1_WIIU_FRAMES_IN_FLIGHT=2) the frame before last's - a call or two
// (the GamePad's) a frame, one more while the multiplayer's pages are drawn (mrp_2d_gx2_over)
uint64_t g_over_call = 0, g_pad_call = 0;  // (the last of these; of the chat's on the GamePad, mrp_2d_gx2_pad, another one)
uint64_t gpu_calls() {
    const uint64_t a_frame = 2 + (g_over_call != 0 && g_call - g_over_call < 12 ? 1 : 0) + (g_pad_call != 0 && g_call - g_pad_call < 12 ? 1 : 0);
    return g_gx2_in_flight > 1 ? 2 * a_frame : a_frame;
}

size_t pooled() {
    size_t n = 0;
    for (const auto& [k, l] : g_pool) n += l.size();
    return n;
}

void fill_texture(GX2Texture& t, int w, int h, const uint32_t* src) {
    GX2Surface& s = t.surface;
    auto* dst = static_cast<uint32_t*>(s.image);
    for (int y = 0; y < h; ++y) std::memcpy(dst + static_cast<size_t>(y) * s.pitch, src + static_cast<size_t>(y) * w, static_cast<size_t>(w) * 4);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s.image, s.imageSize);
}

// a w x h texture of `src`'s texels (rows of w; r | g << 8 | b << 16 | a << 24, the bytes in memory a, b, g, r on the PPC: the
// component map puts them back - gs_draw_gx2.cpp's) in MEM2, linear; false: no memory for it
bool make_texture(GX2Texture& t, int w, int h, const uint32_t* src) {
    t = GX2Texture{};
    GX2Surface& s = t.surface;
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    s.width = static_cast<uint32_t>(w);
    s.height = static_cast<uint32_t>(h);
    s.depth = 1;
    s.mipLevels = 1;
    s.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    s.aa = GX2_AA_MODE1X;
    s.use = GX2_SURFACE_USE_TEXTURE;
    s.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    s.swizzle = 0;
    t.viewFirstMip = 0;
    t.viewNumMips = 1;
    t.viewFirstSlice = 0;
    t.viewNumSlices = 1;
    t.compMap = GX2_COMP_MAP(GX2_SQ_SEL_A, GX2_SQ_SEL_B, GX2_SQ_SEL_G, GX2_SQ_SEL_R);
    GX2CalcSurfaceSizeAndAlignment(&s);
    GX2InitTextureRegs(&t);
    s.image = MEMAllocFromDefaultHeapEx(s.imageSize, static_cast<int32_t>(s.alignment));
    if (s.image == nullptr) return false;
    fill_texture(t, w, h, src);
    return true;
}

void tex_free(GX2Texture& t) {
    if (t.surface.image != nullptr) MEMFreeToDefaultHeap(t.surface.image);
    t.surface.image = nullptr;
}

// the pool's unused textures first, then the least recently used past kTexCap, never one this call used; the GPU waited for first
void tex_evict_cap() {
    if (g_tex_bytes <= kTexCap) return;
    bool waited = false;
    for (auto pt = g_pool.begin(); pt != g_pool.end() && g_tex_bytes > kTexCap * 3 / 4;) {
        auto& l = pt->second;
        while (!l.empty() && g_tex_bytes > kTexCap * 3 / 4) {
            FreeTex f = l.front();
            l.erase(l.begin());
            if (!waited && f.last_use + gpu_calls() > g_call) {
                GX2DrawDone();
                waited = true;
            }
            ts_freed(pt->first.first, pt->first.second);
            tex_free(f.tex);
            g_tex_bytes -= f.bytes;
        }
        pt = l.empty() ? g_pool.erase(pt) : std::next(pt);
    }
    if (g_tex_bytes <= kTexCap * 3 / 4) return;
    std::vector<std::pair<uint64_t, uint64_t>> order;
    for (const auto& [id, e] : g_tex)
        if (e.last_use < g_call) order.emplace_back(e.last_use, id);
    std::sort(order.begin(), order.end());
    for (const auto& [use, id] : order) {
        if (g_tex_bytes <= kTexCap * 3 / 4) break;
        if (!waited) {
            GX2DrawDone();
            waited = true;
        }
        auto it = g_tex.find(id);
        ts_freed(it->second.w, it->second.h);
        tex_free(it->second.tex);
        g_tex_bytes -= it->second.bytes;
        g_tex.erase(it);
    }
}

// after each call (mrp_2d.cpp's evict): the textures of the images gone given back to the pool; every 64 calls those unused for
// kTexKeep calls too, and the pool's unused for as long destroyed
void tex_evict() {
    const bool old = g_call % 64 == 0;
    for (auto it = g_tex.begin(); it != g_tex.end();) {
        TexEntry& t = it->second;
        if ((t.owned && t.src.expired()) || (old && g_call - t.last_use > kTexKeep)) {
            g_pool[{t.w, t.h}].push_back(FreeTex{t.tex, t.bytes, g_call, t.last_use});
            it = g_tex.erase(it);
        } else {
            ++it;
        }
    }
    if (!old) return;
    bool waited = false;
    for (auto pt = g_pool.begin(); pt != g_pool.end();) {
        auto& l = pt->second;
        for (size_t i = 0; i < l.size();) {
            if (g_call - l[i].since > kTexKeep) {
                if (!waited && l[i].last_use + gpu_calls() > g_call) {
                    GX2DrawDone();
                    waited = true;
                }
                ts_freed(pt->first.first, pt->first.second);
                tex_free(l[i].tex);
                g_tex_bytes -= l[i].bytes;
                l.erase(l.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
        pt = l.empty() ? g_pool.erase(pt) : std::next(pt);
    }
}

// the GX2 texture of a decoded image, made at its first use or refilled in place from the pool when one of its size is free
const GX2Texture* texture_of(const mrp2d::TexRef& r) {
    const gs::TexImage* img = r.img;
    if (img == nullptr || img->w <= 0 || img->h <= 0 || img->px.size() < static_cast<size_t>(img->w) * static_cast<size_t>(img->h)) return nullptr;
    auto it = g_tex.find(img->id);
    if (it != g_tex.end()) {
        it->second.last_use = g_call;
        if (!it->second.owned && r.own != nullptr && *r.own != nullptr) {
            it->second.src = *r.own;
            it->second.owned = true;
        }
        return &it->second.tex;
    }
    TexEntry e;
    e.w = img->w;
    e.h = img->h;
    if (r.own != nullptr && *r.own != nullptr) {
        e.src = *r.own;
        e.owned = true;
    }
    const auto pool = g_pool.find({img->w, img->h});
    if (pool != g_pool.end() && !pool->second.empty()) {
        FreeTex f = pool->second.front();
        pool->second.erase(pool->second.begin());
        if (pool->second.empty()) g_pool.erase(pool);
        if (f.last_use + gpu_calls() > g_call) GX2DrawDone();
        fill_texture(f.tex, img->w, img->h, img->px.data());
        e.tex = f.tex;
        e.bytes = f.bytes;
        e.last_use = g_call;
        TexEntry& slot = g_tex[img->id];
        slot = e;
        ts_made(img, true);
        return &slot.tex;
    }
    if (!make_texture(e.tex, img->w, img->h, img->px.data())) {
        tex_evict_cap();
        if (!make_texture(e.tex, img->w, img->h, img->px.data())) return nullptr;
    }
    e.bytes = e.tex.surface.imageSize;
    e.last_use = g_call;
    g_tex_bytes += e.bytes;
    TexEntry& slot = g_tex[img->id];
    slot = e;
    ts_made(img, false);
    tex_evict_cap();
    return &g_tex.find(img->id)->second.tex;
}

// ---- boxes of a target's pixels (the 2D nothing shows, below; what of a target is still to be cleared) ----

// RAC1_WIIU_2D_DEAD: the 2D nothing shows left out (find_dead): 1 the pages', 2 the screen's alpha, 4 an item model's depth cleared in its scissor
// alone, 8 a blend that only puts its colour there drawn as a fill (find_fills), 16 a page that changed its size cleared where something reads it
// alone (31 all, the default; 0 as the game draws)
const int g_dead_on = std::getenv("RAC1_WIIU_2D_DEAD") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_2D_DEAD")) : 31;
struct Px {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // (x1 and y1 past the last)
    bool empty() const { return x1 <= x0 || y1 <= y0; }
    int64_t area() const { return empty() ? 0 : static_cast<int64_t>(x1 - x0) * (y1 - y0); }
    Px with(const Px& o) const { return {std::max(x0, o.x0), std::max(y0, o.y0), std::min(x1, o.x1), std::min(y1, o.y1)}; }
};
// a few boxes, none over another
struct Boxes {
    static constexpr int kMost = 12;
    Px box[kMost];
    int n = 0;
    void only(const Px& b) {
        n = 0;
        if (!b.empty()) box[n++] = b;
    }
    int64_t area() const {
        int64_t a = 0;
        for (int i = 0; i < n; ++i) a += box[i].area();
        return a;
    }
    Boxes within(const Px& b) const {
        Boxes r;
        for (int i = 0; i < n; ++i)
            if (const Px c = box[i].with(b); !c.empty()) r.box[r.n++] = c;
        return r;
    }
    // less `f`; a box there is no room to divide stays whole (false: a part of `f` is still in)
    bool cut(const Px& f) {
        Boxes r;
        bool all = true;
        for (int i = 0; i < n; ++i) {
            const Px b = box[i], c = b.with(f);
            Px part[4];
            int p = 0;
            if (c.empty()) {
                part[p++] = b;
            } else {
                if (b.y0 < c.y0) part[p++] = {b.x0, b.y0, b.x1, c.y0};
                if (c.y1 < b.y1) part[p++] = {b.x0, c.y1, b.x1, b.y1};
                if (b.x0 < c.x0) part[p++] = {b.x0, c.y0, c.x0, c.y1};
                if (c.x1 < b.x1) part[p++] = {c.x1, c.y0, b.x1, c.y1};
                if (r.n + p + (n - 1 - i) > kMost) part[0] = b, p = 1, all = false;
            }
            for (int k = 0; k < p; ++k) r.box[r.n++] = part[k];
        }
        *this = r;
        return all;
    }
    // and `o` (more than it where there is no room: one box around them all)
    void add(const Px& o) {
        if (o.empty()) return;
        Boxes more;
        more.only(o);
        bool room = true;
        for (int i = 0; i < n; ++i) room &= more.cut(box[i]);
        if (!room || n + more.n > kMost) {
            Px u = o;
            for (int i = 0; i < n; ++i) u = {std::min(u.x0, box[i].x0), std::min(u.y0, box[i].y0), std::max(u.x1, box[i].x1), std::max(u.y1, box[i].y1)};
            only(u);
            return;
        }
        for (int i = 0; i < more.n; ++i) box[n++] = more.box[i];
    }
};

// ---- the render targets: a colour buffer per (frame page, GS width, GS height), its texture a view of the same surface ----

int g_rt_s = 1;  // GPU pixels per GS pixel (RAC1_2D_RT_SCALE; 0, the default: the picture's, as the PC's - 3 at 1080p; 1: the GS's own, whose panels'
                 // letters, icons and models came out blurred)

int rt_scale_for(const gs::Viewport& v, float fb_h) {
    static const int s_env = [] {
        const char* e = std::getenv("RAC1_2D_RT_SCALE");
        return e == nullptr ? 0 : std::clamp(std::atoi(e), 0, 8);
    }();
    if (s_env != 0) return s_env;
    return std::clamp(static_cast<int>(std::ceil(static_cast<float>(v.h) / std::max(fb_h, 1.0f) - 1.0f / 64.0f)), 1, 8);
}

struct RtKey {
    uint32_t fbp = 0;
    int w = 0, h = 0;  // GS pixels
    bool operator<(const RtKey& o) const { return std::tie(fbp, w, h) < std::tie(o.fbp, o.w, o.h); }
};
struct Rt {
    GX2ColorBuffer cb{};
    GX2Texture tex{};
    GX2DepthBuffer db{};  // (the item models' depth: made at the first one, rt_depth)
    uint32_t bytes = 0;
    int w = 0, h = 0;  // GS pixels
    int s = 1;         // GPU pixels per GS pixel (g_rt_s)
    Boxes stale;       // ((2026-12-27) its pixels a change of the page's size cleared, not cleared yet: `clean` in mrp_2d_gx2_draw)
};
bool g_rt_kept = false;  // (a page's targets are read after the call at each of its sizes: by the GamePad's own 2D, drawn from them)
std::map<RtKey, Rt> g_rt;
std::map<uint32_t, std::pair<int, int>> g_rt_cur;  // page -> current (w, h) in GS pixels

void rt_free(Rt& r) {
    if (r.cb.surface.image != nullptr) MEMFreeToDefaultHeap(r.cb.surface.image);
    if (r.db.surface.image != nullptr) MEMFreeToDefaultHeap(r.db.surface.image);
    r = Rt{};
}

Rt* rt_find_cur(uint32_t fbp) {
    const auto c = g_rt_cur.find(fbp);
    if (c == g_rt_cur.end()) return nullptr;
    const auto it = g_rt.find(RtKey{fbp, c->second.first, c->second.second});
    return it != g_rt.end() ? &it->second : nullptr;
}

// the target of page `fbp` at GS size w x h (scaled by g_rt_s), kept per (fbp, w, h) so a page drawn at two sizes in a frame
// (the pause menu's) is not reallocated; cleared when made or when the page switches from another size; nullptr: no memory
Rt* render_target(uint32_t fbp, int w, int h, bool& gpu_cleared) {
    gpu_cleared = false;
    const auto cur_it = g_rt_cur.find(fbp);
    const bool size_changed = cur_it != g_rt_cur.end() && (cur_it->second.first != w || cur_it->second.second != h);
    const RtKey key{fbp, w, h};
    Rt& r = g_rt[key];
    if (r.cb.surface.image != nullptr && r.w == w && r.h == h && r.s == g_rt_s) {
        g_rt_cur[fbp] = {w, h};
        mrp2d::rt_size_note(fbp, w, h);
        if (size_changed && (g_dead_on & 16) != 0 && g_fast_ready) {
            r.stale.only({0, 0, w * g_rt_s, h * g_rt_s});
        } else if (size_changed) {
            GX2ClearColor(&r.cb, 0.0f, 0.0f, 0.0f, 0.0f);
            GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), r.cb.surface.image,
                          r.cb.surface.imageSize);
            gpu_cleared = true;
        }
        return &r;
    }
    int64_t before = 0;
    if (r.cb.surface.image != nullptr) {
        GX2DrawDone();
        before = r.bytes;
        rt_free(r);
    }
    GX2Surface& s = r.cb.surface;
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    s.width = static_cast<uint32_t>(w * g_rt_s);
    s.height = static_cast<uint32_t>(h * g_rt_s);
    s.depth = 1;
    s.mipLevels = 1;
    s.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    s.aa = GX2_AA_MODE1X;
    s.use = static_cast<GX2SurfaceUse>(GX2_SURFACE_USE_TEXTURE | GX2_SURFACE_USE_COLOR_BUFFER);
    s.tileMode = GX2_TILE_MODE_DEFAULT;
    s.swizzle = 0;
    r.cb.viewMip = 0;
    r.cb.viewFirstSlice = 0;
    r.cb.viewNumSlices = 1;
    GX2CalcSurfaceSizeAndAlignment(&s);
    GX2InitColorBufferRegs(&r.cb);
    s.image = MEMAllocFromDefaultHeapEx(s.imageSize, static_cast<int32_t>(s.alignment));
    if (s.image == nullptr) {
        if (before != 0) ts_rt(before, 0);
        g_rt.erase(key);
        return nullptr;
    }
    std::memset(s.image, 0, s.imageSize);  // (transparent black, mrp_2d.cpp's clear: zero bytes are zero in any tiling)
    GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), s.image, s.imageSize);
    r.tex.surface = s;
    r.tex.viewFirstMip = 0;
    r.tex.viewNumMips = 1;
    r.tex.viewFirstSlice = 0;
    r.tex.viewNumSlices = 1;
    r.tex.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
    GX2InitTextureRegs(&r.tex);
    r.bytes = s.imageSize;
    r.w = w;
    r.h = h;
    r.s = g_rt_s;
    ts_rt(before, r.bytes);
    g_rt_cur[fbp] = {w, h};
    mrp2d::rt_size_note(fbp, w, h);
    return &r;
}

// a target's own depth buffer, of its size (made at its first item model, freed with it); false: no memory
bool rt_depth(Rt& r) {
    if (r.db.surface.image != nullptr) return true;
    GX2Surface& s = r.db.surface;
    s = GX2Surface{};
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    s.width = r.cb.surface.width;
    s.height = r.cb.surface.height;
    s.depth = 1;
    s.mipLevels = 1;
    s.format = GX2_SURFACE_FORMAT_FLOAT_R32;
    s.aa = GX2_AA_MODE1X;
    s.use = GX2_SURFACE_USE_DEPTH_BUFFER;
    s.tileMode = GX2_TILE_MODE_DEFAULT;
    GX2CalcSurfaceSizeAndAlignment(&s);
    s.image = MEMAllocFromDefaultHeapEx(s.imageSize, static_cast<int32_t>(s.alignment));
    if (s.image == nullptr) return false;
    GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_DEPTH_BUFFER), s.image, s.imageSize);
    r.db.viewMip = 0;
    r.db.viewFirstSlice = 0;
    r.db.viewNumSlices = 1;
    r.db.depthClear = 1.0f;
    r.db.stencilClear = 0;
    GX2InitDepthBufferRegs(&r.db);
    ts_rt(r.bytes, r.bytes + s.imageSize);
    r.bytes += s.imageSize;
    return true;
}

// ---- the screen's copies (one per colour buffer size: the TV's, the GamePad's) ----

std::map<std::pair<uint32_t, uint32_t>, GX2Texture> g_scr;

// a texture laid out as the colour buffer `cb` (its format and tiling: GX2CopySurfaceEx copies between alike surfaces); nullptr: no memory
GX2Texture* screen_copy_of(const GX2ColorBuffer& cb) {
    const auto key = std::make_pair(cb.surface.width, cb.surface.height);
    auto it = g_scr.find(key);
    if (it != g_scr.end() && it->second.surface.format == cb.surface.format) return &it->second;
    if (it != g_scr.end()) {
        GX2DrawDone();
        tex_free(it->second);
        g_scr.erase(it);
    }
    GX2Texture t{};
    GX2Surface& s = t.surface;
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    s.width = cb.surface.width;
    s.height = cb.surface.height;
    s.depth = 1;
    s.mipLevels = 1;
    s.format = cb.surface.format;
    s.aa = GX2_AA_MODE1X;
    s.use = GX2_SURFACE_USE_TEXTURE;
    s.tileMode = cb.surface.tileMode;
    s.swizzle = 0;
    t.viewFirstMip = 0;
    t.viewNumMips = 1;
    t.viewFirstSlice = 0;
    t.viewNumSlices = 1;
    t.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
    GX2CalcSurfaceSizeAndAlignment(&s);
    GX2InitTextureRegs(&t);
    s.image = MEMAllocFromDefaultHeapEx(s.imageSize, static_cast<int32_t>(s.alignment));
    if (s.image == nullptr) return nullptr;
    std::memset(s.image, 0, s.imageSize);
    GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_TEXTURE), s.image, s.imageSize);
    return &(g_scr[key] = t);
}

// ---- the log (every 300 calls) ----

enum DrawSkip { kDsRtOff, kDsRtMem, kDsRtZNever, kDsHost3d, kDsPicture, kDsNoTex, kDsScissor, kDsScreenRead, kDsDebug, kDsN };
const char* const kDsName[kDsN] = {"rt (targets off: the GamePad's call)", "rt (no memory)", "rt ZTST never", "host 3d (type 8)", "picture (type 7)",
                                   "no texture", "empty scissor", "screen read (RAC1_WIIU_2D_DEBUG 16)", "debug (one draw a call)"};
const char* const kBuildSkipName[mrp2d::kSkN] = {"fx", "picture", "host 3d", "type", "skip_fbp", "sub", "no sample point", "edge sliver", "crop", "GIF 3d"};
struct Log {
    uint64_t prims = 0, in_runs = 0, runs = 0, fast = 0, draws = 0, copies = 0, dead = 0, cleared = 0;  // (fast: the runs with the fast builds; dead: left out, find_dead)
    uint64_t build_skip[mrp2d::kSkN] = {};
    uint64_t draw_skip[kDsN] = {};
    double build_ms = 0.0, submit_ms = 0.0;
} g_log;

// RAC1_WIIU_2D_AREA=N (testing): every N calls on the screen of 1080 rows, the pixels the runs' triangles cover (inside their scissors; a call's mean,
// in screens of 1920 x 1080), by what they are drawn with and onto: what the 2D's GPU time is made of
struct Area {
    double px = 0.0;
    uint64_t draws = 0;
};
const int g_area_every = std::getenv("RAC1_WIIU_2D_AREA") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_2D_AREA")) : 0;
std::map<std::string, Area> g_area;
int g_area_calls = 0, g_area_list = 0;
void area_note(const Item& it, const GV* gv, const uint32_t (&sc)[4], int win_h, int rs, uint64_t draws, const GX2Texture* tex, const char* with) {
    const Key& k = it.key;
    double px = 0.0;
    if (k.lines == 0)
        for (uint32_t i = it.first; i + 2 < it.first + it.count; i += 3) {
            float x[3], y[3];
            for (int c = 0; c < 3; ++c) x[c] = gv[i + c].wx * (k.to_rt ? rs : 1), y[c] = k.to_rt ? gv[i + c].wy * rs : win_h - gv[i + c].wy;
            const float x0 = std::min({x[0], x[1], x[2]}), x1 = std::max({x[0], x[1], x[2]}), y0 = std::min({y[0], y[1], y[2]}), y1 = std::max({y[0], y[1], y[2]});
            const float box = (x1 - x0) * (y1 - y0), all = std::fabs((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])) * 0.5f;
            const float w = std::min<float>(x1, sc[0] + sc[2]) - std::max<float>(x0, sc[0]), h = std::min<float>(y1, sc[1] + sc[3]) - std::max<float>(y0, sc[1]);
            if (box > 0.0f && w > 0.0f && h > 0.0f) px += static_cast<double>(w) * h * (all / box);
        }
    char name[160];
    std::snprintf(name, sizeof name, "%s %s%s%s%s alpha %llx mask %08x tex %ux%u%s", k.to_rt ? "target" : "screen", with, k.blend ? " blend" : "", k.ate && k.atst != 1 ? " at" : "",
                  k.ztest && k.ztst > 1 ? " z" : "", static_cast<unsigned long long>(k.blend ? k.alpha : 0), static_cast<unsigned>(k.fbmsk), tex != nullptr ? tex->surface.width : 0,
                  tex != nullptr ? tex->surface.height : 0, k.tex.rt >= 0 ? " (a target)" : "");
    Area& a = g_area[name];
    a.px += px * static_cast<double>(draws);
    a.draws += draws;
    if (g_area_list > 0) {  // (the runs of the two calls after a print, one by one)
        const GV& v = gv[it.first];
        std::printf("[2d-list] page %d %dx%d box %u,%u %ux%u, %u vertices, %.3f screens x%llu, colour %.3f %.3f %.3f %.3f, from page %d, tfx %d tcc %d ztest %d/%d zw %d ate %d/%d: %s\n", k.want, it.rt_w,
                    it.rt_h, sc[0], sc[1], sc[2], sc[3], static_cast<unsigned>(it.count), px / (1920.0 * 1080.0), static_cast<unsigned long long>(draws), static_cast<double>(v.r),
                    static_cast<double>(v.g), static_cast<double>(v.b), static_cast<double>(v.a), k.tex.rt, k.tfx, k.tcc, k.ztest, k.ztst, k.zwrite, k.ate, k.atst, name);
    }
}
void area_print() {
    if (g_area_list > 0) std::printf("[2d-list] end of a call\n"), --g_area_list;
    if (++g_area_calls < g_area_every) return;
    g_area_list = 2;
    std::vector<std::pair<double, std::string>> v;
    double all = 0.0;
    for (const auto& [n, a] : g_area) v.push_back({a.px, n}), all += a.px;
    std::sort(v.rbegin(), v.rend());
    const double one = 1920.0 * 1080.0 * g_area_calls;
    std::printf("[2d-area] %d calls: %.2f screens a call\n", g_area_calls, all / one);
    for (size_t i = 0; i < v.size() && i < 14; ++i)
        std::printf("[2d-area]   %.2f in %.1f draws: %s\n", v[i].first / one, static_cast<double>(g_area[v[i].second].draws) / g_area_calls, v[i].second.c_str());
    g_area.clear();
    g_area_calls = 0;
}

// ---- the 2D nothing shows ----
// The menus draw their panels one after the other into one page of GS memory and copy each to the screen. For each the game clears more of the page
// than the panel has, some three times - its black, its alpha alone (a blend that keeps the colour: A = B, D = Cd), its black again -, lays the
// panel's colour over it by a blend whose alpha is 0x80, and writes the screen's alpha alone before the copy: the Vendor's six panels filled twelve
// screens of 1920 x 1080 a frame, 12 ms of the GPU, the pause menu's weapons four, 8 ms. Left out, looking from the call's last run to its first:
// what a later fill covers before anything samples the page, what lies outside of what is sampled, and the screen's alpha when no later run reads it
// (the picture shown has none). A page at the call's end is all kept: a later call may sample it. RAC1_WIIU_2D_DEAD: above.
std::vector<uint8_t> g_dead;  // an item's draws left out
struct Seen {
    uint32_t first = 0, n = 0;
};
std::vector<Px> g_seen_boxes;
std::vector<Seen> g_seen;  // the boxes (of g_seen_boxes) a run is drawn in, 0: its scissor's
// the pixels whose centres are in [x0, x1) x [y0, y1) of the target's GS pixels, `s` pixels each, with `more` of a pixel around
Px px_of(float x0, float y0, float x1, float y1, int s, float more) {
    const float f = static_cast<float>(s);
    return {static_cast<int>(std::ceil(x0 * f - 0.5f - more)), static_cast<int>(std::ceil(y0 * f - 0.5f - more)), static_cast<int>(std::ceil(x1 * f - 0.5f + more)),
            static_cast<int>(std::ceil(y1 * f - 0.5f + more))};
}
// a run's scissor in its target
Px px_scissor(const Item& it, int s) {
    const Key& k = it.key;
    return Px{k.sc[0] * s, k.sc[1] * s, (k.sc[0] + k.sc[2]) * s, (k.sc[1] + k.sc[3]) * s}.with({0, 0, it.rt_w * s, it.rt_h * s});
}
// what a run into a target may write
Px px_drawn(const Built& b, const Item& it, int s) {
    float x0 = 1.0e6f, y0 = 1.0e6f, x1 = -1.0e6f, y1 = -1.0e6f;
    for (uint32_t i = it.first; i < it.first + it.count; ++i) {
        const mrp2d::V& q = b.verts[i];
        x0 = std::min(x0, q.x), y0 = std::min(y0, q.y), x1 = std::max(x1, q.x), y1 = std::max(y1, q.y);
    }
    return px_of(x0, y0, x1, y1, s, it.key.lines ? 1.5f : 1.0f / 64.0f);
}
// what it surely fills, whatever was there: the largest of its rectangles, each of two triangles
Px px_filled(const Built& b, const Item& it, int s) {
    Px best;
    const Key& k = it.key;
    if (k.lines || k.blend || k.fbmsk != 0 || k.dt != 0 || (k.ate != 0 && k.atst != 1) || (k.ztest && k.ztst == 0)) return best;
    for (uint32_t i = it.first; i + 6 <= it.first + it.count; i += 6) {
        const mrp2d::V* q = &b.verts[i];
        const auto [x0, x1] = std::minmax({q[0].x, q[1].x, q[2].x, q[3].x, q[4].x, q[5].x});
        const auto [y0, y1] = std::minmax({q[0].y, q[1].y, q[2].y, q[3].y, q[4].y, q[5].y});
        unsigned seen[2] = {};
        bool corners = true;
        for (int c = 0; c < 6; ++c) {
            const bool r = q[c].x == x1, d = q[c].y == y1;
            corners &= (r || q[c].x == x0) && (d || q[c].y == y0);
            seen[c / 3] |= 1u << ((r ? 1 : 0) + (d ? 2 : 0));
        }
        const unsigned miss0 = 15u ^ seen[0], miss1 = 15u ^ seen[1];  // (the corner each triangle does not touch: the ends of a diagonal)
        if (!corners || std::popcount(miss0) != 1 || std::popcount(miss1) != 1 || (std::countr_zero(miss0) ^ std::countr_zero(miss1)) != 3) continue;
        if (const Px r = px_of(x0, y0, x1, y1, s, -1.0f / 64.0f); r.area() > best.area()) best = r;
    }
    return best;
}
// what a run may read of a target of w x h GS pixels, whose texture coordinates are 0 to 1 over it: a pixel and a half around for the filter
Px px_sampled(const Built& b, const Item& it, int w, int h, int s) {
    const Px all{0, 0, w * s, h * s};
    float x0 = 1.0e9f, y0 = 1.0e9f, x1 = -1.0e9f, y1 = -1.0e9f;
    for (uint32_t i = it.first; i < it.first + it.count; ++i) {
        const mrp2d::V& q = b.verts[i];
        if (!(q.q > 0.0f)) return all;
        const float x = q.s / q.q * static_cast<float>(all.x1), y = q.t / q.q * static_cast<float>(all.y1);
        if (!(std::fabs(x) < 1.0e6f) || !(std::fabs(y) < 1.0e6f)) return all;
        x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
    }
    const Px r{static_cast<int>(std::floor(x0 - 1.5f)), static_cast<int>(std::floor(y0 - 1.5f)), static_cast<int>(std::ceil(x1 + 1.5f)), static_cast<int>(std::ceil(y1 + 1.5f))};
    if ((it.key.wrap_s != 0 && (r.x0 < 0 || r.x1 > all.x1)) || (it.key.wrap_t != 0 && (r.y0 < 0 || r.y1 > all.y1))) return all;
    // (outside of the target its edge is read)
    return {std::clamp(r.x0, 0, all.x1 - 1), std::clamp(r.y0, 0, all.y1 - 1), std::clamp(r.x1, 1, all.x1), std::clamp(r.y1, 1, all.y1)};
}
bool alpha_alone(const Key& k) { return k.blend && (k.alpha & 3) == ((k.alpha >> 2) & 3) && ((k.alpha >> 6) & 3) == 1 && !(k.ztest && k.zwrite); }
// a blend that only puts the run's colour in the pixel - (Cs - Cd) C + Cd or (Cs - 0) C + 0 with C = 0x80, 1.0: the menus' panels -: a fill, in one
// pass, nothing of what is under it read; the alpha test of a run whose alpha is 0x80 throughout, done here
void find_fills(Built& b) {
    if ((g_dead_on & 8) == 0) return;
    for (Item& it : b.items) {
        Key& k = it.key;
        if (it.kind != Item::kDraw || !k.blend) continue;
        const unsigned A = k.alpha & 3, B = (k.alpha >> 2) & 3, C = (k.alpha >> 4) & 3, D = (k.alpha >> 6) & 3;
        if (A != 0 || B != D || B == 0) continue;
        bool own = k.tme == 0 || k.tcc == 0;  // (its alpha the vertices', 0x80 in all of them)
        for (uint32_t i = it.first; own && i < it.first + it.count; ++i) own = std::fabs(b.verts[i].a * 255.0f - 128.0f) < 1.0f / 1024.0f;
        if (!(C == 2 ? ((k.alpha >> 32) & 0xff) == 0x80 : C == 0 && own)) continue;
        k.blend = false;
        if (own && k.ate != 0 && k.atst != 1) {
            const int r = k.aref;
            if (k.atst == 2 ? 128 < r : k.atst == 3 ? 128 <= r : k.atst == 4 ? 128 == r : k.atst == 5 ? 128 >= r : k.atst == 6 ? 128 > r : k.atst == 7 && 128 != r) k.ate = 0;
        }
    }
}
// `last`: nothing of the frame is drawn after the call
void find_dead(const Built& b, bool last) {
    g_dead.assign(b.items.size(), 0);
    g_seen.assign(b.items.size(), Seen{});
    g_seen_boxes.clear();
    if ((g_dead_on & 3) == 0) return;
    // a page from a change of its size to the next, which leaves nothing of it
    struct Span {
        int page, w, h;
        Boxes live;  // what something later may read
    };
    static std::vector<Span> spans;
    static std::vector<int> into, from;  // an item's: the span it draws into, the one it samples (-1 none of the call's)
    spans.clear();
    into.assign(b.items.size(), -1);
    from.assign(b.items.size(), -1);
    auto latest = [](int page) {
        for (size_t i = spans.size(); i-- > 0;)
            if (spans[i].page == page) return static_cast<int>(i);
        return -1;
    };
    const int s = g_rt_s;
    bool any = false;
    for (size_t n = 0; n < b.items.size(); ++n) {
        const Item& it = b.items[n];
        if (it.kind == Item::kPicture) continue;
        if (it.kind == Item::kDraw && it.key.tme && it.key.tex.rt >= 0) from[n] = latest(it.key.tex.rt);
        if (it.kind == Item::kDraw && !it.key.to_rt) {
            any |= alpha_alone(it.key);
            continue;
        }
        any = true;
        int i = latest(it.key.want);
        if (i < 0 || spans[static_cast<size_t>(i)].w != it.rt_w || spans[static_cast<size_t>(i)].h != it.rt_h) {
            if (i >= 0 && !g_rt_kept) spans[static_cast<size_t>(i)].live.n = 0;
            i = static_cast<int>(spans.size());
            spans.push_back({it.key.want, it.rt_w, it.rt_h, {}});
            spans.back().live.only({0, 0, it.rt_w * s, it.rt_h * s});
        }
        into[n] = i;
    }
    if (!any) return;
    bool alpha_read = !last;
    for (size_t n = b.items.size(); n-- > 0;) {
        const Item& it = b.items[n];
        if (it.kind != Item::kDraw) continue;
        const Key& k = it.key;
        if (k.to_rt) {
            if ((g_dead_on & 1) != 0) {
                Boxes& live = spans[static_cast<size_t>(into[n])].live;
                const Px sc = px_scissor(it, s), drawn = px_drawn(b, it, s).with(sc);
                const Boxes seen = live.within(drawn);
                if (seen.n == 0) {
                    g_dead[n] = 1;
                    continue;
                }
                if (seen.n <= 4 && drawn.area() > 4096 && seen.area() * 4 < drawn.area() * 3) {  // (a part of it: drawn there alone)
                    g_seen[n] = {static_cast<uint32_t>(g_seen_boxes.size()), static_cast<uint32_t>(seen.n)};
                    g_seen_boxes.insert(g_seen_boxes.end(), seen.box, seen.box + seen.n);
                }
                live.cut(px_filled(b, it, s).with(sc));
            }
        } else if (alpha_alone(k) && !alpha_read && (g_dead_on & 2) != 0) {
            g_dead[n] = 1;
            continue;
        } else if (k.dt != 0 || k.scr != 0 || (k.blend && ((k.alpha >> 4) & 3) == 1)) {
            alpha_read = true;
        }
        if (from[n] >= 0) {
            Span& p = spans[static_cast<size_t>(from[n])];
            p.live.add(px_sampled(b, it, p.w, p.h, s));
        }
    }
}

Built g_built;
// (mrp_2d_gx2_prebuild) the draw g_built was made for ahead: its screen (null: none), frame, range and depth
const GX2ColorBuffer* g_pre_screen = nullptr;
const MrpChainFrame* g_pre_frame = nullptr;
size_t g_pre_from = 0, g_pre_to = 0;
bool g_pre_depth = false;

}  // namespace

bool mrp_2d_gx2_ready() { return g_ready; }

namespace {
// orig: (host) the fast builds loaded, all of them or none (a data folder of before them: every run with mrp_2d.frag)
void fast_load() {
    if (!g_fast_on || g_fast_ready) return;
    int n = 0;
    for (; n < kFastN; ++n) {
        FastShader& f = g_fast[n];
        std::vector<uint8_t> gsh;
        if (std::FILE* in = std::fopen((std::string("shaders/") + kFastFile[n] + ".gsh").c_str(), "rb")) {
            std::fseek(in, 0, SEEK_END);
            gsh.resize(static_cast<size_t>(std::ftell(in)));
            std::fseek(in, 0, SEEK_SET);
            if (std::fread(gsh.data(), 1, gsh.size(), in) != gsh.size()) gsh.clear();
            std::fclose(in);
        }
        if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&f.sh, 0, gsh.data())) break;
        WHBGfxInitShaderAttribute(&f.sh, "aPos", 0, offsetof(GV, x), GX2_ATTRIB_FORMAT_FLOAT_32_32_32);
        WHBGfxInitShaderAttribute(&f.sh, "aColor", 0, offsetof(GV, r), GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32);
        if (n >= kFastTex) WHBGfxInitShaderAttribute(&f.sh, "aTex", 0, offsetof(GV, s), GX2_ATTRIB_FORMAT_FLOAT_32_32_32);
        if (n >= kFastCell) WHBGfxInitShaderAttribute(&f.sh, "aClamp", 0, offsetof(GV, c0), GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32);
        bool ok = WHBGfxInitFetchShader(&f.sh) && f.sh.vertexShader->mode == g_sh.vertexShader->mode;
        const GX2PixelShader* ps = f.sh.pixelShader;
        bool block = false, smp = n < kFastTex;
        for (uint32_t i = 0; i < ps->uniformBlockCount; ++i)
            if (std::strcmp(ps->uniformBlocks[i].name, "Fast2d") == 0) {
                f.block = ps->uniformBlocks[i].offset;
                f.size = (std::max<uint32_t>(ps->uniformBlocks[i].size, sizeof(FastBlock)) + 15u) & ~15u;
                block = true;
            }
        for (uint32_t i = 0; i < ps->samplerVarCount; ++i)
            if (std::strcmp(ps->samplerVars[i].name, "uTexture") == 0) {
                f.smp = ps->samplerVars[i].location;
                smp = true;
            }
        ok = ok && block && smp;
        if (!ok) {
            WHBGfxFreeShaderGroup(&f.sh);
            f.sh = WHBGfxShaderGroup{};
            break;
        }
    }
    g_fast_ready = n == kFastN;
    if (!g_fast_ready) {
        std::printf("[wiiu] mrp_2d_gx2: shaders/%s.gsh not loaded: every run with mrp_2d.gsh\n", kFastFile[n]);
        while (n-- > 0) {
            WHBGfxFreeShaderGroup(&g_fast[n].sh);
            g_fast[n].sh = WHBGfxShaderGroup{};
        }
    }
}
}  // namespace

bool mrp_2d_gx2_init() {
    if (g_ready) return true;
    std::vector<uint8_t> gsh;
    if (std::FILE* f = std::fopen("shaders/mrp_2d.gsh", "rb")) {
        std::fseek(f, 0, SEEK_END);
        gsh.resize(static_cast<size_t>(std::ftell(f)));
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(gsh.data(), 1, gsh.size(), f) != gsh.size()) gsh.clear();
        std::fclose(f);
    }
    if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&g_sh, 0, gsh.data())) {
        std::printf("[wiiu] mrp_2d_gx2: shaders/mrp_2d.gsh not loaded\n");
        return false;
    }
    // (the attributes the compiler kept: one it dropped is not found, and is not needed; 32-bit floats, WHB's default swap)
    WHBGfxInitShaderAttribute(&g_sh, "aPos", 0, offsetof(GV, x), GX2_ATTRIB_FORMAT_FLOAT_32_32_32);
    WHBGfxInitShaderAttribute(&g_sh, "aColor", 0, offsetof(GV, r), GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32);
    WHBGfxInitShaderAttribute(&g_sh, "aTex", 0, offsetof(GV, s), GX2_ATTRIB_FORMAT_FLOAT_32_32_32);
    WHBGfxInitShaderAttribute(&g_sh, "aFog", 0, offsetof(GV, f), GX2_ATTRIB_FORMAT_FLOAT_32);
    WHBGfxInitShaderAttribute(&g_sh, "aClamp", 0, offsetof(GV, c0), GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32);
    WHBGfxInitShaderAttribute(&g_sh, "aWin", 0, offsetof(GV, wx), GX2_ATTRIB_FORMAT_FLOAT_32_32);
    if (!WHBGfxInitFetchShader(&g_sh)) {
        std::printf("[wiiu] mrp_2d_gx2: fetch shader not made\n");
        WHBGfxFreeShaderGroup(&g_sh);
        return false;
    }
    const GX2PixelShader* ps = g_sh.pixelShader;
    bool block = false;
    for (uint32_t i = 0; i < ps->uniformBlockCount; ++i)
        if (std::strcmp(ps->uniformBlocks[i].name, "Mrp2dPixel") == 0) {
            g_block_loc = ps->uniformBlocks[i].offset;
            g_block_size = (std::max<uint32_t>(ps->uniformBlocks[i].size, sizeof(Block)) + 15u) & ~15u;
            block = true;
        }
    const char* const smp_names[5] = {"uTexture", "uScreen", "uMip1", "uMip2", "uMip3"};
    int samplers = 0;
    for (int k = 0; k < 5; ++k)
        for (uint32_t i = 0; i < ps->samplerVarCount; ++i)
            if (std::strcmp(ps->samplerVars[i].name, smp_names[k]) == 0) {
                g_smp_loc[k] = ps->samplerVars[i].location;
                ++samplers;
            }
    g_ring = static_cast<uint8_t*>(MEMAllocFromDefaultHeapEx(kRingBytes, GX2_UNIFORM_BLOCK_ALIGNMENT));
    const uint32_t white = 0xffffffffu, black = 0;
    const bool tex = g_ring != nullptr && make_texture(g_white, 1, 1, &white) && make_texture(g_black, 1, 1, &black);
    if (!block || samplers != 5 || !tex) {
        std::printf("[wiiu] mrp_2d_gx2: shader block %d samplers %d memory %d\n", block, samplers, tex);
        tex_free(g_white);
        tex_free(g_black);
        if (g_ring != nullptr) MEMFreeToDefaultHeap(g_ring);
        g_ring = nullptr;
        WHBGfxFreeShaderGroup(&g_sh);
        g_sh = WHBGfxShaderGroup{};
        return false;
    }
    g_ring_off = 0;
    g_ready = true;
    fast_load();
    std::printf("[wiiu] mrp_2d_gx2: up (block %u bytes, samplers %u %u %u %u %u; the fast builds %s)\n", g_block_size, g_smp_loc[0], g_smp_loc[1], g_smp_loc[2],
                g_smp_loc[3], g_smp_loc[4], g_fast_ready ? "loaded" : "off");
    return true;
}

void mrp_2d_gx2_shutdown(bool gpu_idle) {
    if (!g_ready) return;
    if (!gpu_idle) GX2DrawDone();
    for (auto& [id, e] : g_tex) tex_free(e.tex);
    g_tex.clear();
    for (auto& [k, l] : g_pool)
        for (FreeTex& f : l) tex_free(f.tex);
    g_pool.clear();
    g_tex_bytes = 0;
    for (auto& [k, r] : g_rt) rt_free(r);
    g_rt.clear();
    g_rt_cur.clear();
    mrp2d::rt_sizes_clear();
    for (auto& [k, t] : g_scr) tex_free(t);
    g_scr.clear();
    tex_free(g_white);
    tex_free(g_black);
    MEMFreeToDefaultHeap(g_ring);
    g_ring = nullptr;
    WHBGfxFreeShaderGroup(&g_sh);
    g_sh = WHBGfxShaderGroup{};
    if (g_fast_ready)
        for (FastShader& f : g_fast) {
            WHBGfxFreeShaderGroup(&f.sh);
            f.sh = WHBGfxShaderGroup{};
        }
    g_fast_ready = false;
    g_ready = false;
}

// orig: (host) see mrp_2d_backend.inc (mrp_2d_clear_caches on the Wii U)
size_t mrp_2d_gx2_clear_caches() {
    const size_t n = g_tex.size() + pooled();
    if (!g_ready || (n == 0 && g_rt.size() <= g_rt_cur.size())) return n;
    GX2DrawDone();
    for (auto& [id, e] : g_tex) {
        ts_freed(e.w, e.h);
        tex_free(e.tex);
    }
    g_tex.clear();
    for (auto& [k, l] : g_pool)
        for (FreeTex& f : l) {
            ts_freed(k.first, k.second);
            tex_free(f.tex);
        }
    g_pool.clear();
    g_tex_bytes = 0;
    // (the targets' buffers of their other sizes too: the targets themselves stay, as the game's memory does)
    for (auto it = g_rt.begin(); it != g_rt.end();) {
        const auto cur = g_rt_cur.find(it->first.fbp);
        if (cur == g_rt_cur.end() || cur->second.first != it->first.w || cur->second.second != it->first.h) {
            ts_rt(it->second.bytes, 0);
            rt_free(it->second);
            it = g_rt.erase(it);
        } else {
            ++it;
        }
    }
    return n;
}

// orig: (host) see mrp_2d_backend.inc
size_t mrp_2d_gx2_texture_count() { return g_tex.size(); }

namespace {
// orig: (host) the build of a call: with the frame's depth (`depth`) as the PC's, without it the game's projected 3D on the GIF path left out
void build_2d(const MrpChainFrame& f, int win_w, int win_h, float fb_w, float fb_h, const gs::Viewport& vp, size_t from, size_t to, bool depth) {
    const gs::DepthMap dm{g_gx2_view.da, g_gx2_view.db};
    mrp2d::BuildOptions opt;
    opt.drop_gif_3d = !depth;
    wiiu_fonts_ahead(static_cast<int>(vp.h));
    mrp2d::build(f, win_w, win_h, fb_w, fb_h, depth ? &dm : nullptr, vp, from, to, g_built, opt);
    find_fills(g_built);
}
// orig: (host) `depth` as asked, with the frame's GS depth map known
bool depth_wanted(bool depth) {
    static const bool on = std::getenv("RAC1_WIIU_2D_DEPTH") == nullptr || std::atoi(std::getenv("RAC1_WIIU_2D_DEPTH")) != 0;
    return depth && on && g_gx2_view.depth_ok;
}
}  // namespace

void mrp_2d_gx2_prebuild(const MrpChainFrame& f, const GX2ColorBuffer* screen, float FB_W, float FB_H, const gs::Viewport& vp, size_t from, size_t to, bool depth) {
    g_pre_screen = nullptr;
    if (!g_ready || screen == nullptr) return;
    const int win_w = static_cast<int>(screen->surface.width), win_h = static_cast<int>(screen->surface.height);
    if (f.prims.empty() || from >= std::min(to, f.prims.size()) || win_w <= 0 || win_h <= 0 || FB_W <= 0.0f || FB_H <= 0.0f) return;
    depth = depth_wanted(depth);
    build_2d(f, win_w, win_h, FB_W, FB_H, vp, from, to, depth);
    g_pre_depth = depth;
    g_pre_screen = screen;
    g_pre_frame = &f;
    g_pre_from = from;
    g_pre_to = to;
}

// orig: (host) see mrp_2d_gx2.h
void mrp_2d_gx2_prebuild_drop() { g_pre_screen = nullptr; }

void mrp_2d_gx2_over(const MrpChainFrame& f, float fb_w, float fb_h, const gs::Viewport& vp) {
    const int scale = g_rt_s;  // (the targets': this picture has none, and other rows)
    mrp_2d_gx2_draw(f, WHBGfxGetTVColourBuffer(), fb_w, fb_h, vp, true);
    g_rt_s = scale;
    g_over_call = g_call;
}
void mrp_2d_gx2_pad(const MrpChainFrame& f, float fb_w, float fb_h) {
    const int scale = g_rt_s;
    const GX2ColorBuffer* pad = WHBGfxGetDRCColourBuffer();
    gs::Viewport vp;
    vp.w = static_cast<int>(pad->surface.width);
    vp.h = static_cast<int>(pad->surface.height);
    vp.sprite_clamp = true;
    mrp_2d_gx2_draw(f, pad, fb_w, fb_h, vp, true);
    g_rt_s = scale;
    g_pad_call = g_call;
}

// orig: (host) see mrp_2d_gx2.h
void mrp_2d_gx2_draw(const MrpChainFrame& f, const GX2ColorBuffer* screen, float FB_W, float FB_H, const gs::Viewport& vp, bool targets, size_t from, size_t to,
                     bool depth) {
    if (!g_ready || screen == nullptr) return;
    const int win_w = static_cast<int>(screen->surface.width), win_h = static_cast<int>(screen->surface.height);
    if (f.prims.empty() || from >= std::min(to, f.prims.size()) || win_w <= 0 || win_h <= 0 || FB_W <= 0.0f || FB_H <= 0.0f) return;
    static const int s_debug = std::getenv("RAC1_WIIU_2D_DEBUG") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_2D_DEBUG")) : 0;
    static const bool s_log = std::getenv("RAC1_WIIU_2D_LOG") == nullptr || std::atoi(std::getenv("RAC1_WIIU_2D_LOG")) != 0;
    ++g_call;
    g_ring_use.frame_start();
    const auto t0 = std::chrono::steady_clock::now();
    const gs::Viewport& v = vp;
    if (targets) g_rt_s = rt_scale_for(v, FB_H);
    if (g_ts_every != 0) {
        const size_t pend = std::min(to, f.prims.size());
        for (size_t pi = from; pi < pend; ++pi) {
            const gs::Primitive& p = f.prims[pi];
            if (p.tex != nullptr) ts_tag(p.tex.get(), p.st.tex0);
            for (int m = 0; m < p.mip_n && m < 3; ++m)
                if (p.mip_tex[m] != nullptr) ts_tag(p.mip_tex[m].get(), p.mip_tex0[m]);
        }
    }
    // (the build, or the one mrp_2d_gx2_prebuild made for this call)
    depth = depth_wanted(depth);
    if (!(g_pre_screen == screen && g_pre_frame == &f && g_pre_from == from && g_pre_to == to && g_pre_depth == depth))
        build_2d(f, win_w, win_h, FB_W, FB_H, v, from, to, depth);
    g_pre_screen = nullptr;
    const Built& b = g_built;
    const auto t1 = std::chrono::steady_clock::now();
    g_log.prims += b.prims;
    for (int k = 0; k < mrp2d::kSkN; ++k) g_log.build_skip[k] += b.skipped[k];
    GX2ContextState* ctx = screen == WHBGfxGetTVColourBuffer() ? WHBGfxGetTVContextState() : WHBGfxGetDRCContextState();

    // the vertices to clip space (mrp_2d.cpp's VS), their window positions, in one ring allocation
    GV* gv = nullptr;
    static std::vector<uint8_t> run_cells;  // (a run with a glyph's cell in it: the fast build that keeps to it)
    run_cells.assign(b.items.size(), 0);
    if (!b.verts.empty()) {
        gv = static_cast<GV*>(ring_alloc(static_cast<uint32_t>(b.verts.size() * sizeof(GV)), GX2_VERTEX_BUFFER_ALIGNMENT));
        if (gv == nullptr) return;
        const float vx0 = static_cast<float>(v.x), vy0 = static_cast<float>(win_h - v.y - v.h), vw = static_cast<float>(v.w), vh = static_cast<float>(v.h);
        for (size_t n = 0; n < b.items.size(); ++n) {
            const Item& it = b.items[n];
            if (it.kind != Item::kDraw) continue;
            bool cells = false;
            const bool rt = it.key.to_rt;
            const float fw = rt ? static_cast<float>(it.rt_w) : FB_W, fh = rt ? static_cast<float>(it.rt_h) : FB_H;
            const float sx = it.key.sx;
            for (uint32_t i = it.first; i < it.first + it.count; ++i) {
                const mrp2d::V& q = b.verts[i];
                GV& o = gv[i];
                o.x = rt ? q.x / fw * 2.0f - 1.0f : (q.x / fw * 2.0f - 1.0f) * sx;
                o.y = 1.0f - q.y / fh * 2.0f;
                o.z = rt ? 0.0f : q.d * 2.0f - 1.0f;
                o.r = q.r; o.g = q.g; o.b = q.b; o.a = q.a;
                o.s = q.s; o.t = q.t; o.q = q.q;
                o.f = q.f;
                if (q.c0 <= q.c2) {
                    o.c0 = q.c0; o.c1 = q.c1; o.c2 = q.c2; o.c3 = q.c3;
                    cells = true;
                } else {  // (none: a cell nothing leaves, for a run of both)
                    o.c0 = o.c1 = -1.0e6f;
                    o.c2 = o.c3 = 1.0e6f;
                }
                o.wx = rt ? q.x : vx0 + (o.x + 1.0f) * 0.5f * vw;
                o.wy = rt ? q.y : vy0 + (1.0f - o.y) * 0.5f * vh;
            }
            run_cells[n] = cells ? 1 : 0;
        }
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, gv, static_cast<uint32_t>(b.verts.size() * sizeof(GV)));
    }

    // the target bound: -1 the screen (bound by the caller), else a render target's page; -2 none known (after a screen copy / clear)
    int bound = -2;
    auto set_screen_viewport = [&] {  // (GX2's y from the top, the Viewport's from the bottom)
        GX2SetViewport(static_cast<float>(v.x), static_cast<float>(win_h - v.y - v.h), static_cast<float>(v.w), static_cast<float>(v.h), 0.0f, 1.0f);
    };
    int z_set = 0;  // (the depth test set: 0 off, set_depth)
    const WHBGfxShaderGroup* sh_set = nullptr;  // (the shaders set)
    auto set_call_state = [&] {
        z_set = 0;
        sh_set = &g_sh;
        GX2SetShaderMode(g_sh.vertexShader->mode);
        GX2SetFetchShader(&g_sh.fetchShader);
        GX2SetVertexShader(g_sh.vertexShader);
        GX2SetPixelShader(g_sh.pixelShader);
        GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
        GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
        GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
        GX2SetLineWidth(1.0f);
        if (gv != nullptr) GX2SetAttribBuffer(0, static_cast<uint32_t>(b.verts.size() * sizeof(GV)), sizeof(GV), gv);
    };
    set_call_state();
    // a run's Z test against the frame's depth: the GS's GEQUAL / GREATER as LEQUAL / LESS on the host's, no test no writes (mrp_2d.cpp's)
    auto set_depth = [&](bool test, bool write, int ztst) {
        const int want = !test ? 0 : 1 + 2 * ztst + (write ? 1 : 0);
        if (want == z_set) return;
        z_set = want;
        GX2SetDepthOnlyControl(test ? TRUE : FALSE, test && write ? TRUE : FALSE,
                               !test || ztst == 1 ? GX2_COMPARE_FUNC_ALWAYS : ztst == 0 ? GX2_COMPARE_FUNC_NEVER : ztst == 2 ? GX2_COMPARE_FUNC_LEQUAL : GX2_COMPARE_FUNC_LESS);
    };
    // leaving a render target: what was drawn into it written out of the colour cache, the texture cache's view of it dropped
    auto leave_target = [&] {
        if (bound < 0) return;
        if (const Rt* r = rt_find_cur(static_cast<uint32_t>(bound)))
            GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), r->cb.surface.image,
                          r->cb.surface.imageSize);
    };
    auto bind = [&](int want) {
        if (want == bound) return;
        leave_target();
        if (want >= 0) {
            const Rt* r = rt_find_cur(static_cast<uint32_t>(want));
            if (r == nullptr) return;
            GX2SetColorBuffer(&r->cb, GX2_RENDER_TARGET_0);
            GX2SetViewport(0.0f, 0.0f, static_cast<float>(r->w * r->s), static_cast<float>(r->h * r->s), 0.0f, 1.0f);
        } else {
            GX2SetColorBuffer(screen, GX2_RENDER_TARGET_0);
            set_screen_viewport();
        }
        bound = want;
    };
    const void* last_blk = nullptr;  // the last uniform block written (reused while it holds the same, until the ring wraps)
    uint64_t last_blk_wraps = 0;
    Block last_blk_val{};
    auto set_block = [&](const Block& blk) {
        if (last_blk == nullptr || last_blk_wraps != g_ring_wraps || !(last_blk_val == blk)) {
            void* ub = ring_alloc(g_block_size, GX2_UNIFORM_BLOCK_ALIGNMENT);
            if (ub == nullptr) return false;
            std::memset(ub, 0, g_block_size);
            std::memcpy(ub, &blk, sizeof(Block));
            for (uint32_t i = 0; i < sizeof(Block) / 4; ++i) static_cast<uint32_t*>(ub)[i] = __builtin_bswap32(static_cast<uint32_t*>(ub)[i]);
            GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_UNIFORM_BLOCK), ub, g_block_size);
            last_blk = ub;
            last_blk_wraps = g_ring_wraps;
            last_blk_val = blk;
        }
        GX2SetPixelUniformBlock(g_block_loc, g_block_size, last_blk);
        return true;
    };
    auto set_shaders = [&](const WHBGfxShaderGroup& sh) {
        if (sh_set == &sh) return;
        sh_set = &sh;
        GX2SetFetchShader(&sh.fetchShader);
        GX2SetVertexShader(sh.vertexShader);
        GX2SetPixelShader(sh.pixelShader);
    };
    const void* last_fast = nullptr;  // (the fast builds' last block, as last_blk)
    uint64_t last_fast_wraps = 0;
    FastBlock last_fast_val{};
    auto set_fast_block = [&](const FastShader& f, const FastBlock& fb) {
        if (last_fast == nullptr || last_fast_wraps != g_ring_wraps || !(last_fast_val == fb)) {
            auto* ub = static_cast<uint32_t*>(ring_alloc(f.size, GX2_UNIFORM_BLOCK_ALIGNMENT));
            if (ub == nullptr) return false;
            std::memset(ub, 0, f.size);
            std::memcpy(ub, &fb, sizeof(FastBlock));
            for (uint32_t i = 0; i < sizeof(FastBlock) / 4; ++i) ub[i] = __builtin_bswap32(ub[i]);
            GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_UNIFORM_BLOCK), ub, f.size);
            last_fast = ub;
            last_fast_wraps = g_ring_wraps;
            last_fast_val = fb;
        }
        GX2SetPixelUniformBlock(f.block, f.size, last_fast);
        return true;
    };
    auto set_mask = [](uint32_t cm) {
        const auto none = static_cast<GX2ChannelMask>(0);
        GX2SetTargetChannelMasks(static_cast<GX2ChannelMask>(cm), none, none, none, none, none, none, none);
    };
    auto set_texture_at = [](uint32_t loc, const GX2Texture* t, bool lin, bool ws, bool wt) {
        GX2Sampler smp;
        GX2InitSampler(&smp, GX2_TEX_CLAMP_MODE_CLAMP, lin ? GX2_TEX_XY_FILTER_MODE_LINEAR : GX2_TEX_XY_FILTER_MODE_POINT);
        GX2InitSamplerClamping(&smp, ws ? GX2_TEX_CLAMP_MODE_WRAP : GX2_TEX_CLAMP_MODE_CLAMP, wt ? GX2_TEX_CLAMP_MODE_WRAP : GX2_TEX_CLAMP_MODE_CLAMP,
                               GX2_TEX_CLAMP_MODE_CLAMP);
        GX2SetPixelTexture(t, loc);
        GX2SetPixelSampler(&smp, loc);
    };
    auto set_texture = [&](int unit, const GX2Texture* t, bool lin, bool ws, bool wt) { set_texture_at(g_smp_loc[unit], t, lin, ws, wt); };

    if (!targets) g_rt_kept = true;
    find_dead(b, to >= f.prims.size());
    std::pair<int, int> model_rows{0, 0};  // (the GS rows the run of item models draws in)
    const bool tv_marks = win_h == 1080;  // (RAC1_WIIU_GPU_TIME=2: the GPU's time by what is drawn, wiiu_gfx.cpp)
    // what is still to be cleared of page `page`'s target in `box`, cleared: before a run reads it, or draws there without filling it
    auto clean = [&](Rt& r, int page, const Px& box) {
        Boxes now = r.stale.within(box), left = r.stale;
        if (now.n == 0) return;
        if (!left.cut(box)) now = r.stale, left.n = 0;  // (no room to say what is left: all of it)
        r.stale = left;
        bind(page);
        GV* tri = static_cast<GV*>(ring_alloc(3 * sizeof(GV), GX2_VERTEX_BUFFER_ALIGNMENT));
        if (tri == nullptr) return;
        std::memset(tri, 0, 3 * sizeof(GV));
        tri[0].x = tri[0].y = tri[1].y = tri[2].x = -1.0f;
        tri[1].x = tri[2].y = 3.0f;
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, tri, 3 * sizeof(GV));
        FastBlock fb;
        fast_terms(Key{}, false, false, true, fb);
        set_shaders(g_fast[kFastColour].sh);
        if (!set_fast_block(g_fast[kFastColour], fb)) return;
        GX2SetAttribBuffer(0, 3 * sizeof(GV), sizeof(GV), tri);
        set_mask(GX2_CHANNEL_MASK_RGBA);
        gs::set_blend_gx2(0, 0);
        set_depth(false, false, 0);
        for (int i = 0; i < now.n; ++i) {
            const Px& x = now.box[i];
            GX2SetScissor(static_cast<uint32_t>(x.x0), static_cast<uint32_t>(x.y0), static_cast<uint32_t>(x.x1 - x.x0), static_cast<uint32_t>(x.y1 - x.y0));
            GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, 3, 0, 1);
            g_log.cleared += static_cast<uint64_t>(x.area());
            if (g_area_list > 0) std::printf("[2d-list] page %d %dx%d cleared %d,%d %dx%d\n", page, r.w, r.h, x.x0, x.y0, x.x1 - x.x0, x.y1 - x.y0);
        }
        if (gv != nullptr) GX2SetAttribBuffer(0, static_cast<uint32_t>(b.verts.size() * sizeof(GV)), sizeof(GV), gv);
        if (tv_marks) wiiu_gpu_submark(kSm2dClear);
    };
    uint64_t runs_drawn = 0;
    for (size_t n = 0; n < b.items.size(); ++n) {
        const Item& it = b.items[n];
        if (it.kind == Item::kPicture) {  // the frame's picture put back (the Vendor's screens): the port's kept one, over the screen (wiiu_gfx.cpp)
            leave_target();
            vp.screen_picture(*it.p->tex, vp);
            if (tv_marks) wiiu_gpu_submark(kSm2dPicture);
            set_call_state();
            bound = -2;
            last_blk = nullptr;
            continue;
        }
        if (it.kind == Item::kHost3d) {  // a menu's item model: drawn into its target by the mobys' backend, here in the 2D's order
            const uint32_t page = static_cast<uint32_t>(it.key.want);
            if (!targets) {  // (the first call of a frame drew it: as a run into a target below)
                if (g_rt.count(RtKey{page, it.rt_w, it.rt_h}) != 0) {
                    g_rt_cur[page] = {it.rt_w, it.rt_h};
                    mrp2d::rt_size_note(page, it.rt_w, it.rt_h);
                }
                ++g_log.draw_skip[kDsRtOff];
                continue;
            }
            Rt* r = rt_find_cur(page);
            if (r == nullptr || r->w != it.rt_w || r->h != it.rt_h || r->s != g_rt_s) {
                if (bound == it.key.want) bind(-1);
                bool gpu_cleared = false;
                r = render_target(page, it.rt_w, it.rt_h, gpu_cleared);
            }
            if (r == nullptr || !rt_depth(*r)) { ++g_log.draw_skip[kDsRtMem]; continue; }
            if (r->stale.n != 0) {
                const uint64_t sc = it.p->st.scissor;
                clean(*r, it.key.want, {static_cast<int>(gs::field(sc, 0, 11)) * r->s, static_cast<int>(gs::field(sc, 32, 11)) * r->s, (static_cast<int>(gs::field(sc, 16, 11)) + 1) * r->s,
                                        (static_cast<int>(gs::field(sc, 48, 11)) + 1) * r->s});
            }
            if (bound != it.key.want) leave_target();
            // (the models' rows: the page's, of which a panel is a part; the GS cut them at its scissor)
            if (it.host_first) {
                model_rows = {0, it.rt_h};
                if ((g_dead_on & 4) != 0) {
                    model_rows = {it.rt_h, 0};
                    for (size_t m = n; m < b.items.size() && b.items[m].kind == Item::kHost3d && b.items[m].key.want == it.key.want && (m == n || !b.items[m].host_first); ++m) {
                        const uint64_t sc = b.items[m].p->st.scissor;
                        model_rows.first = std::min(model_rows.first, static_cast<int>(gs::field(sc, 32, 11)));
                        model_rows.second = std::max(model_rows.second, static_cast<int>(gs::field(sc, 48, 11)) + 1);
                    }
                    model_rows.second = std::min(model_rows.second, it.rt_h);
                    if (model_rows.first >= model_rows.second) model_rows = {0, it.rt_h};
                }
                GX2DepthBuffer rows = r->db;  // (its first rows alone: the same memory, laid out as the whole's)
                rows.surface.height = std::min(r->db.surface.height, (static_cast<uint32_t>(model_rows.second * r->s) + 63u) & ~63u);
                GX2InitDepthBufferRegs(&rows);
                GX2ClearDepthStencilEx(&rows, 1.0f, 0, GX2_CLEAR_FLAGS_DEPTH);
            }
            if (tv_marks) wiiu_gpu_submark(kSm2dClear);
            if (ctx != nullptr) GX2SetContextState(ctx);  // (the clears change the GPU's state)
            if (g_area_list > 0)
                std::printf("[2d-list] a model into page %u %dx%d, scissor %016llx, rows %d..%d%s\n", page, it.rt_w, it.rt_h, static_cast<unsigned long long>(it.p->st.scissor), model_rows.first,
                            model_rows.second, it.host_first ? ", its depth cleared" : "");
            if (!mrp_moby_gx2_draw_target(it.p->fx_id, it.p->st.xyoffset, it.p->st.zbuf, it.rt_w, it.rt_h, &r->cb, &r->db, model_rows.first * r->s, model_rows.second * r->s))
                ++g_log.draw_skip[kDsHost3d];
            GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), r->cb.surface.image, r->cb.surface.imageSize);
            if (tv_marks) wiiu_gpu_submark(kSm2dModel);
            if (GX2DepthBuffer* sdb = screen == WHBGfxGetDRCColourBuffer() ? WHBGfxGetDRCDepthBuffer() : WHBGfxGetTVDepthBuffer(); sdb != nullptr) GX2SetDepthBuffer(sdb);
            set_call_state();  // (this call's state again, the screen or the next target bound by the next run)
            bound = -2;
            last_blk = nullptr;
            continue;
        }
        const Key& k = it.key;
        if ((s_debug & 1) != 0 && runs_drawn >= 1) { ++g_log.draw_skip[kDsDebug]; continue; }
        if (it.alone && (s_debug & 16) != 0) { ++g_log.draw_skip[kDsScreenRead]; continue; }
        if (k.to_rt) {
            // (drawn by the first call of a frame only: the second, the GamePad's, samples what the first drew at each size in order)
            if (!targets) {
                const uint32_t fbp = static_cast<uint32_t>(k.want);
                if (g_rt.count(RtKey{fbp, it.rt_w, it.rt_h}) != 0) {
                    g_rt_cur[fbp] = {it.rt_w, it.rt_h};
                    mrp2d::rt_size_note(fbp, it.rt_w, it.rt_h);
                }
                ++g_log.draw_skip[kDsRtOff];
                continue;
            }
            // (no depth buffer of a target's own: ZTST NEVER draws nothing, the others untested)
            if (k.ztest && k.ztst == 0) { ++g_log.draw_skip[kDsRtZNever]; continue; }
            const Rt* cur = rt_find_cur(static_cast<uint32_t>(k.want));
            if (cur == nullptr || cur->w != it.rt_w || cur->h != it.rt_h || cur->s != g_rt_s) {
                if (bound == k.want) bind(-1);
                bool gpu_cleared = false;
                if (render_target(static_cast<uint32_t>(k.want), it.rt_w, it.rt_h, gpu_cleared) == nullptr) { ++g_log.draw_skip[kDsRtMem]; continue; }
                if (gpu_cleared) {
                    if (tv_marks) wiiu_gpu_submark(kSm2dClear);
                    if (ctx != nullptr) GX2SetContextState(ctx);
                    set_call_state();
                    bound = -2;
                    last_blk = nullptr;
                }
            }
        }
        if (g_dead[n] != 0) {  // (nothing shows it: find_dead)
            ++g_log.dead;
            continue;
        }
        // the textures it samples (made at their first use)
        const GX2Texture* tex = nullptr;
        const GX2Texture* mips[3] = {nullptr, nullptr, nullptr};
        if (k.tme && (s_debug & 2) == 0) {
            if (k.tex.rt >= 0) {
                if (Rt* r = rt_find_cur(static_cast<uint32_t>(k.tex.rt))) {
                    if (r->stale.n != 0) clean(*r, k.tex.rt, px_sampled(b, it, r->w, r->h, r->s));
                    tex = &r->tex;
                }
                if (bound == k.tex.rt) bind(-1);
            } else {
                tex = texture_of(k.tex);
            }
            if (tex == nullptr) { ++g_log.draw_skip[kDsNoTex]; continue; }
            for (int m = 0; m < k.mip_n && m < 3; ++m) mips[m] = texture_of(k.mip[m]);
        }
        // the scissor: a target's in its GS pixels scaled by r.s (row 0 GX2's top, as the target's row 0 is), the screen's from the
        // bottom left in window pixels to GX2's from the top left inside the buffer
        uint32_t sc[4];
        {
            int gx0, gx1, gy0, gy1;
            if (k.to_rt) {
                const Rt* r = rt_find_cur(static_cast<uint32_t>(k.want));
                const int rs = r != nullptr ? r->s : g_rt_s;
                gx0 = std::clamp(k.sc[0] * rs, 0, it.rt_w * rs);
                gx1 = std::clamp((k.sc[0] + k.sc[2]) * rs, 0, it.rt_w * rs);
                gy0 = std::clamp(k.sc[1] * rs, 0, it.rt_h * rs);
                gy1 = std::clamp((k.sc[1] + k.sc[3]) * rs, 0, it.rt_h * rs);
            } else {
                gx0 = std::clamp(k.sc[0], 0, win_w);
                gx1 = std::clamp(k.sc[0] + k.sc[2], 0, win_w);
                const int top = win_h - (k.sc[1] + k.sc[3]);
                gy0 = std::clamp(top, 0, win_h);
                gy1 = std::clamp(top + k.sc[3], 0, win_h);
                if (g_wiiu_view.count > 1) {
                    gx0 = std::max(gx0, v.x);
                    gx1 = std::min(gx1, v.x + v.w);
                    gy0 = std::max(gy0, win_h - v.y - v.h);
                    gy1 = std::min(gy1, win_h - v.y);
                }
            }
            if (gx1 <= gx0 || gy1 <= gy0) { ++g_log.draw_skip[kDsScissor]; continue; }
            sc[0] = static_cast<uint32_t>(gx0);
            sc[1] = static_cast<uint32_t>(gy0);
            sc[2] = static_cast<uint32_t>(gx1 - gx0);
            sc[3] = static_cast<uint32_t>(gy1 - gy0);
        }
        // the screen under the primitive copied (its window box; the build's rows from the bottom, the copy's from the top)
        const GX2Texture* scr = &g_black;
        if (it.alone && (s_debug & 8) == 0) {
            bind(-1);
            GX2Texture* cp = screen_copy_of(*screen);
            if (cp != nullptr) {
                if (it.copy[2] > it.copy[0] && it.copy[3] > it.copy[1]) {
                    GX2Rect rect{it.copy[0], win_h - it.copy[3], it.copy[2], win_h - it.copy[1]};
                    GX2Point at{it.copy[0], win_h - it.copy[3]};
                    GX2Invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER, screen->surface.image, screen->surface.imageSize);
                    GX2CopySurfaceEx(&screen->surface, 0, 0, &cp->surface, 0, 0, 1, &rect, &at);
                    GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, cp->surface.image, cp->surface.imageSize);
                    ++g_log.copies;
                    // (the copy changes the GPU's state: the context, then this call's state, set again)
                    if (ctx != nullptr) GX2SetContextState(ctx);
                    set_call_state();
                    bound = -2;
                    last_blk = nullptr;
                }
                scr = cp;
            }
        }
        if (Rt* r = k.to_rt ? rt_find_cur(static_cast<uint32_t>(k.want)) : nullptr; r != nullptr && r->stale.n != 0) {  // (what the run does not fill itself)
            const Px in = px_scissor(it, r->s);
            Boxes left = r->stale;
            if (left.cut(px_filled(b, it, r->s).with(in))) r->stale = left;
            clean(*r, k.want, px_drawn(b, it, r->s).with(in));
        }
        bind(k.want);
        const bool lin = k.lin != 0, ws = k.wrap_s != 0, wt = k.wrap_t != 0;
        const bool fast = g_fast_ready && k.scr == 0 && k.dt == 0 && k.fge == 0 && (tex == nullptr || k.mip_n == 0);
        const int fast_kind = tex == nullptr ? kFastColour : run_cells[n] != 0 ? kFastCell : kFastTex;
        if (fast) {
            if (tex != nullptr) {
                set_texture_at(g_fast[fast_kind].smp, tex, lin, ws, wt);
                if (g_fast[fast_kind + 1].smp != g_fast[fast_kind].smp) set_texture_at(g_fast[fast_kind + 1].smp, tex, lin, ws, wt);
            }
            ++g_log.fast;
        } else {
            set_texture(0, tex != nullptr ? tex : &g_white, lin, ws, wt);
            set_texture(1, scr, false, false, false);
            for (int m = 0; m < 3; ++m) set_texture(2 + m, mips[m] != nullptr ? mips[m] : &g_white, k.lin_min != 0, ws, wt);
        }
        // (testing, Gx2Perf::pixels_off: 8 x 8 pixels at the box's corner - the draws' GPU time without their pixels')
        GX2SetScissor(sc[0], sc[1], g_gx2_perf.pixels_off ? std::min<uint32_t>(sc[2], 8) : sc[2], g_gx2_perf.pixels_off ? std::min<uint32_t>(sc[3], 8) : sc[3]);
        Block blk{};
        blk.fog_col[0] = static_cast<float>(k.fogcol & 0xff) / 255.0f;
        blk.fog_col[1] = static_cast<float>((k.fogcol >> 8) & 0xff) / 255.0f;
        blk.fog_col[2] = static_cast<float>((k.fogcol >> 16) & 0xff) / 255.0f;
        blk.a[0] = tex != nullptr ? k.tme : 0;
        blk.a[1] = k.tfx;
        blk.a[2] = k.tcc;
        blk.a[3] = k.ate;
        blk.b[0] = k.atst;
        blk.b[1] = k.aref;
        blk.b[2] = k.afail;
        blk.b[3] = k.fge;
        blk.c[1] = 0;  // (the AFAIL split's Z pass: 1, below)
        blk.c[2] = k.scr;
        blk.c[3] = k.dt;
        blk.d[0] = k.datm;
        blk.d[1] = k.mip_n;
        blk.d[2] = k.mip_lo;
        blk.d[3] = k.lcm;
        blk.e[0] = k.mxl;
        blk.e[1] = win_h;
        blk.mip[0] = k.mip_k;
        blk.mip[1] = k.mip_l;
        std::memcpy(blk.scr_map, it.scr_map, sizeof blk.scr_map);
        // a pass's shaders and block: `raw` the GS's own alpha written, `z` the AFAIL split's Z pass (mrp_2d.frag's uC.x, uC.y)
        auto set_pass = [&](bool raw, bool z) {
            if (fast) {
                const bool at = k.ate != 0 && k.atst != 1 && (z ? k.afail != 2 : k.afail == 0 || k.afail == 2);
                const FastShader& f = g_fast[fast_kind + (at ? 1 : 0)];
                FastBlock fb;
                fast_terms(k, tex != nullptr, at, raw, fb);
                set_shaders(f.sh);
                return set_fast_block(f, fb);
            }
            blk.c[0] = raw ? 1 : 0;
            blk.c[1] = z ? 1 : 0;
            set_shaders(g_sh);
            return set_block(blk);
        };
        const uint64_t draws_before = g_log.draws;
        const uint32_t m = k.fbmsk;
        const uint32_t cm = ((m & 0xffu) != 0xffu ? GX2_CHANNEL_MASK_R : 0) | ((m & 0xff00u) != 0xff00u ? GX2_CHANNEL_MASK_G : 0) |
                            ((m & 0xff0000u) != 0xff0000u ? GX2_CHANNEL_MASK_B : 0) | ((m & 0xff000000u) != 0xff000000u ? GX2_CHANNEL_MASK_A : 0);
        const uint64_t prim = k.blend && (s_debug & 4) == 0 ? (1ull << 6) : 0;
        const GX2PrimitiveMode mode = k.lines ? GX2_PRIMITIVE_MODE_LINES : GX2_PRIMITIVE_MODE_TRIANGLES;
        const bool reads_as = gs::blend_reads_src_alpha_gx2(prim, k.alpha);
        const Seen seen = g_gx2_perf.pixels_off ? Seen{} : g_seen[n];
        auto draw = [&] {
            for (uint32_t c = 0; c < std::max(seen.n, 1u); ++c) {
                if (seen.n != 0) {  // (the part something shows)
                    const Px& x = g_seen_boxes[seen.first + c];
                    GX2SetScissor(static_cast<uint32_t>(x.x0), static_cast<uint32_t>(x.y0), static_cast<uint32_t>(x.x1 - x.x0), static_cast<uint32_t>(x.y1 - x.y0));
                }
                GX2DrawEx(mode, it.count, it.first, 1);
                ++g_log.draws;
            }
        };
        if (k.to_rt && reads_as && (cm & GX2_CHANNEL_MASK_A) != 0) {
            set_depth(false, false, 0);
            // a render target keeps the GS's raw alpha while its blend reads the source alpha as the GS's (0x80 = 1.0): mrp_2d.cpp
            // blends with the second output (dual-source); here two passes of the same pixels - the colour blended (the alpha
            // channel masked), then the alpha alone, unblended, raw (mrp_2d.cpp's alpha blend is ONE / ZERO: the same result)
            if (set_pass(false, false)) {
                set_mask(cm & ~static_cast<uint32_t>(GX2_CHANNEL_MASK_A));
                gs::set_blend_gx2(prim, k.alpha);
                draw();
            }
            if (set_pass(true, false)) {
                set_mask(GX2_CHANNEL_MASK_A);
                gs::set_blend_gx2(0, 0);
                draw();
            }
        } else {
            // the screen: the alpha as 0x80 = 1.0; a render target: the raw alpha (no factor reads the source alpha, or the alpha
            // channel is not written: the source alpha as 0x80 = 1.0 then)
            const bool raw = k.to_rt && !reads_as;
            const bool zt = !k.to_rt && k.ztest;
            // (the alpha test's fail mode FB_ONLY / RGB_ONLY / ZB_ONLY with Z writes: the colour and the Z of different pixels - the Z pass
            // first, then the colour against it with LEQUAL, as mrp_2d.cpp)
            const bool split = zt && k.zwrite && k.ate != 0 && k.atst != 1 && k.afail != 0;
            if (split) {
                if (set_pass(raw, true)) {
                    set_mask(0);
                    gs::set_blend_gx2(0, 0);
                    set_depth(true, true, k.ztst);
                    draw();
                }
            }
            if (set_pass(raw, false)) {
                set_mask(cm);
                gs::set_blend_gx2(prim, k.alpha);
                set_depth(zt, k.zwrite && !split, split && k.ztst != 0 ? 2 : k.ztst);
                draw();
            }
        }
        if (__builtin_expect(g_area_every > 0 && win_h == 1080, 0))
            for (uint32_t c = 0; c < std::max(seen.n, 1u); ++c) {
                if (seen.n != 0) {
                    const Px& x = g_seen_boxes[seen.first + c];
                    sc[0] = static_cast<uint32_t>(x.x0), sc[1] = static_cast<uint32_t>(x.y0), sc[2] = static_cast<uint32_t>(x.x1 - x.x0), sc[3] = static_cast<uint32_t>(x.y1 - x.y0);
                }
                area_note(it, gv, sc, win_h, g_rt_s, (g_log.draws - draws_before) / std::max(seen.n, 1u), tex, !fast ? "mrp_2d" : kFastFile[fast_kind]);
            }
        if (tv_marks) wiiu_gpu_submark(k.to_rt ? (tex != nullptr ? kSm2dTargetTex : kSm2dTargetColour) : (tex != nullptr ? kSm2dTex : kSm2dColour));
        ++runs_drawn;
        ++g_log.runs;
    }
    if (bound != -1) bind(-1);  // (the target left: its drawing written out for the next call's sampling)
    if (g_area_every > 0 && win_h == 1080) area_print();
    g_log.in_runs += b.drawn;  // (the build's primitives in runs; the runs this call did not draw are counted apart)

    // the state left as the header says
    set_depth(false, false, 0);
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA,
                             GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA, GX2_CHANNEL_MASK_RGBA);
    GX2SetScissor(0, 0, static_cast<uint32_t>(win_w), static_cast<uint32_t>(win_h));
    GX2SetViewport(0.0f, 0.0f, static_cast<float>(win_w), static_cast<float>(win_h), 0.0f, 1.0f);
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
    tex_evict();
    ts_print(g_tex.size(), pooled());

    const auto t2 = std::chrono::steady_clock::now();
    g_log.build_ms += std::chrono::duration<double, std::milli>(t1 - t0).count();
    g_log.submit_ms += std::chrono::duration<double, std::milli>(t2 - t1).count();
    if (s_log && g_call % 300 == 0) {
        std::printf("[wiiu] mrp_2d_gx2: last 300 calls: %llu primitives, %llu in runs, %llu runs drawn (%llu fast, %llu draws, %llu screen copies), %llu nothing shows, %.2f screens of targets cleared; left out by the build:",
                    static_cast<unsigned long long>(g_log.prims), static_cast<unsigned long long>(g_log.in_runs), static_cast<unsigned long long>(g_log.runs),
                    static_cast<unsigned long long>(g_log.fast), static_cast<unsigned long long>(g_log.draws), static_cast<unsigned long long>(g_log.copies),
                    static_cast<unsigned long long>(g_log.dead), static_cast<double>(g_log.cleared) / (1920.0 * 1080.0));
        for (int k = 0; k < mrp2d::kSkN; ++k)
            if (g_log.build_skip[k] != 0) std::printf(" %s %llu,", kBuildSkipName[k], static_cast<unsigned long long>(g_log.build_skip[k]));
        std::printf(" runs not drawn:");
        for (int k = 0; k < kDsN; ++k)
            if (g_log.draw_skip[k] != 0) std::printf(" %s %llu,", kDsName[k], static_cast<unsigned long long>(g_log.draw_skip[k]));
        std::printf(" %zu targets, %zu+%zu textures (%zu KB); CPU %.2f ms a call (build %.2f, submit %.2f)\n", g_rt.size(), g_tex.size(), pooled(), g_tex_bytes / 1024,
                    (g_log.build_ms + g_log.submit_ms) / 300.0, g_log.build_ms / 300.0, g_log.submit_ms / 300.0);
        std::fflush(stdout);
        g_log = Log{};
    }
}

}  // namespace rac1
