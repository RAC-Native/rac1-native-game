// The MRP world's ties, shrubs (MRP_LITE.md phase 3) and tfrags (phase 4) drawn with GX2 on the Wii U: the frame mrp_world_renderer.cpp
// prepares on the CPU from the host-made paths (mrp_world_wiiu_prepare: static_frame_build and tfrag_decide -> mrpw::scene_from_static ->
// build_triangles, then the tfrags' vertices / triangles by the CPU route tfrag_frame_cpu; no walker, no compute shader) drawn by
// mrp_world_gx2.cpp instead of its GL backend. Host code.
//
// What the caller does on the Wii U (orig_main's no-graphics branch, the picture on: rac1_wiiu_picture()):
//
//   once, after WHBGfxInit (wiiu_gfx_start), unless RAC1_WIIU_WORLD=0:
//       rac1::mrp_world_gx2_init();      // shaders/mrp_world.gsh beside the game's data; sets g_mrp_world_projection = 0 (the world's)
//
//   every game update, before the real tie / shrub passes (overlay_entry.cpp world_pass): the static path's snapshot
//   (mrpw::static_note_pass, its `handle` mrp_world_ready()) - the passes' own culling and relighting are off on the Wii U
//   (RAC1_WORLD_PASS_SKIP=6): the ties / shrubs are the host's, their lit colours the level's load's; before the real tfrag pass the
//   tfrag decisions' snapshot (mrpw::tfrag_note_pass, `handle` mrp_world_ready()) - the tfrag pass itself runs (its packets read the
//   culling's lists): the frame's view and constants are read from its chain (mrpw::tfrag_pass_vu);
//
//   each host frame, after the game's frames ran and before the next update, in the walk branch next to the mobys' prepare:
//       mrp_world_wiiu_prepare(active);  // (mrp_world_renderer.h) `active` as the PC's mrp_world_begin_frame's
//
//   each host frame too, right before the chain's reader starts (orig_main's walk branch): the sky's range walked (mrp_world_sky.inc)
//       mrp_world_wiiu_sky_capture(walk);  // its packets put before the world's by the prepare, its batches made by build_triangles
//
//   then in the picture (wiiu_gfx.cpp's draw_frame, for the TV and again for the GamePad), after the depth's clear and BEFORE the
//   mobys (mrp_moby_gx2_draw) and the 2D:
//       rac1::mrp_world_gx2_draw_sky(cb, db, vp);  // the sky first: no depth test nor writes (behind everything)
//       rac1::mrp_world_gx2_draw(cb, db, vp);  // as mrp_moby_gx2_draw's arguments (the depth NOT cleared here: shared with the mobys)
//
//   at the end, before WHBGfxShutdown:
//       rac1::mrp_world_gx2_shutdown();
//
// Drawn, in the frame's batch order: the tfrags' GPU path batches (shaders/mrp_tfrag.gsh: the compute program's vertices as the CPU
// makes them, one GX2DrawIndexedEx per run of one texture unit, its texture array bound before it), then the ties' / shrubs' (tie A /
// shrub A templates, one GX2DrawIndexedEx per draw command with the draw's instance and record as a uniform block, its texture array
// bound per draw - or, by default, those draws merged: RAC1_WIIU_WORLD_MERGE below -, the resident lit colours an R32UI texture the
// vertex shader reads with texelFetch), in the world's projection (mode 0:
// the clip matrices, the tfrags' world points through the view-projection). Not drawn: the CPU path's triangles but the sky's (none other
// from the host's paths), the shrub far variants (phase 5), the drop shadows, the modern lighting. The sky (phase 5, mrp_world_gx2_draw_sky):
// its batches (Batch::sky) over the frame's CPU-path vertices with shaders/mrp_sky.gsh (mrp_sky.vert + mrp_world.frag), their textures the
// sky asset's (mrpwb::built_bucket), made at their first draw.
//
// State left by mrp_world_gx2_draw: as mrp_moby_gx2_draw's (mrp_moby_gx2.h). It may call GX2SetContextState (the context of `cb`)
// after the level's texture uploads (GX2CopySurface), which change the GPU's state.
#ifndef RAC1_PORTS_WIIU_MRP_WORLD_GX2_H
#define RAC1_PORTS_WIIU_MRP_WORLD_GX2_H

#include <runtime/gs/gs_draw.h>

#include <gx2/shaders.h>
#include <gx2/surface.h>
#include <whb/gfx.h>

#include <cstdint>

namespace rac1 {

// its shaders loaded (shaders/mrp_world.gsh, and the tfrags' shaders/mrp_tfrag.gsh, relative to the working directory) and its memory
// made: after WHBGfxInit. false: not loaded (mrp_world_ready() stays false: no world drawn; the tfrags' alone missing: no tfrags)
bool mrp_world_gx2_init();
// true once mrp_world_gx2_init succeeded
bool mrp_world_gx2_ready();
// (testing: the merge mode, RAC1_WIIU_WORLD_MERGE's - the GamePad's debug menu flips it live)
int& mrp_world_gx2_merge_mode();
// the prepared frame's tfrags / ties / shrubs into `cb` / `db` (bound by this call, `db` not cleared), the game's frame mapped onto `vp` (x / y
// from the bottom left, as gs::draw_gx2's); nullptr db: no depth test
void mrp_world_gx2_draw(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp);
// the prepared frame's sky into `cb` (the depth buffer bound, never tested nor written: its hierarchical Z untouched), the game's frame on
// `vp` as mrp_world_gx2_draw's; before it. State left: as mrp_world_gx2_draw's
void mrp_world_gx2_draw_sky(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp);
// the sky mrp_world_gx2_draw_sky kept for after the first terrain (RAC1_WIIU_SKY_LATE) drawn now: the world drawn by the engine
// instead of mrp_world_gx2_draw (wiiu_native_world.h)
void mrp_world_gx2_sky_flush();
// the level's textures, geometry and colours let go (the GPU waited for), made again when mrp_world_gx2_draw next draws it: the engine
// draws the world and has its own (wiiu_native_world.h)
void mrp_world_gx2_drop_level();
// the prepared frame's drop shadows (mrp_shadows) and 3D effects / program 7 surfaces / particles (mrp_fx) into `cb` / `db`; `part`
// ((2026-12-26) the game's order: MrpFxWiiuBatch::pre): 0 the effects chained before the mobys alone, 1 all the rest, -1 everything
void mrp_world_gx2_draw_fx(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp, int part = -1);
// orig: (host) ((2026-12-30) RAC1_WIIU_FX_CUT) whether the particles' quads are drawn without their textures' empty corners: the reader marks
// them then (wiiu_fx_direct.cpp)
bool mrp_world_gx2_fx_cut();
// ((2026-10-30) RAC1_WIIU_SHADOWS_GPU) the drop shadows drawn by the GPU from the game's shadow shapes (mrp_shadows_gpu.inc): a counter
// of the shapes' prisms in a mask of its own against `db` (tested, not written), then `cb` darkened softly where it counts. Called between
// the first chain's mobys and the deferred ones (mrp_moby_gx2_draw's parts 1 and 2); true when it drew. State left: as mrp_world_gx2_draw's.
// _wanted: this frame has shapes to draw (the mobys' draw then split)
bool mrp_world_gx2_shadows_wanted();
bool mrp_world_gx2_draw_shadows(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const gs::Viewport& vp);
// the sky drawn (RAC1_WIIU_SKY=1; off by default; the GamePad's debug menu flips it live): off, the frame's sky is neither captured nor
// drawn, the game's sky pass not run either while the picture is up (mrp_world_wiiu_sky_pass_wanted), and the world's batches start from
// the GS registers before the sky's (as they did before the sky)
extern bool g_wiiu_sky;
// the sky's shaders loaded (shaders/mrp_sky.gsh): g_wiiu_sky can draw it
bool mrp_world_gx2_sky_loaded();
namespace mrpw {
// ((2026-10-28) the host sky, mrp_world_sky.inc / mrp_sky_host.inc: RAC1_WIIU_SKY_HOST, on by default - the sky drawn from the level's
// decoded asset, the game's sky pass not run; off: the pass and its capture. The debug menu's "Sky" row)
bool sky_host_on();
void sky_host_set(bool on);
}  // namespace mrpw

// (testing, RAC1_WIIU_WORLD_DEBUG=<m>[,<m>...]: the debug modes in turn, each for 50 game frames from game frame
// RAC1_WIIU_WORLD_DEBUG_AT (default 0) on, the last one kept; a mode's bits: 1 no depth test, 2 a plain grey (no texture, blending or
// alpha test), 4 the world's projection (the instances' clip matrices), 8 the shrubs alone, 16 the model's own x, y as the position
// (the transforms out), 32 the draws without their indices, 64 the ties alone, 256 the template's first vertex given by the attribute
// buffer's address (not by the draw's offset, GX2DrawIndexedEx's base vertex), 1024 the resident colours' words in the other byte order
// (the whole table sent again), 2048 one draw a call, 4096 the vertices' colours alone, 8192 the textures alone)
// (also testing: RAC1_WIIU_WORLD_STAGE=<n> how far a call goes - 0 / 1 nothing, 2 the level's textures made, 3 its geometry and
// colours sent and the state set, no draws, 4 (the default) everything; RAC1_WIIU_WORLD_GSH=<file> another build of the shaders;
// RAC1_WIIU_WORLD_RCSWAP=0 the resident colours' words (and the run table's) as the PPC holds them (byte-swapped by default);
// RAC1_WIIU_WORLD_MERGE=<n> the ties' / shrubs' draw commands merged (mrp_world_merge.inc): 0 one GX2 draw per command (the per-draw
// path, as before), 1 an instance's consecutive commands of one texture unit one draw, 2 of any unit (the batch's units bound at once),
// 3 (the default) and consecutive instances drawing the same commands one instanced draw (gl_InstanceID), 4 (2026-10-28) as 3 split by
// texture unit (one sampler bound by the CPU: the pixel shader's unit tree not run) - the debug bits 32 and 256 take the per-draw path; RAC1_WIIU_WORLD_PROJ=vu
// the game's VU1 projection (mode 1); RAC1_WIIU_ZCLEAR=0 (wiiu_gfx.cpp) the depth not
// cleared before the world)
// (the tfrags', testing: RAC1_WIIU_TFRAG=0 none made nor drawn; RAC1_WIIU_TFRAG_DEBUG=<m>[,<m>...] / RAC1_WIIU_TFRAG_DEBUG_AT the
// tfrag batches' modes as RAC1_WIIU_WORLD_DEBUG's - bits 1 no depth test, 2 a plain grey (no texture, blending or alpha test), 4 a
// batch in one draw (its first run's texture: no split by texture unit), 8 the tfrags alone (the ties / shrubs not drawn), 1024 the
// 32-bit attributes not swapped (the other byte order), 2048 one tfrag draw a call, 4096 the vertices' colours alone, 8192 the textures
// alone; RAC1_WIIU_TFRAG_STAGE=<n> 1 the CPU route alone (nothing sent), 2 its data sent and the state set, no draws, 3 (the default)
// everything; RAC1_WIIU_TFRAG_GSH=<file> another build of the tfrag shaders)
// (the sky's, testing: RAC1_WIIU_SKY=1 on at the start; RAC1_WIIU_SKY_DEBUG=<m>[,<m>...] / RAC1_WIIU_SKY_DEBUG_AT its modes as the others' -
// bits 2 a plain grey (no texture, blending or alpha test), 16 the batches whose depth test fails at the far plane drawn too, 1024 the
// 32-bit attributes not swapped, 2048 one sky draw a call, 4096 the vertices' colours alone, 8192 the textures alone; RAC1_WIIU_SKY_GSH=<file>
// another build of the sky's shaders)
void mrp_world_gx2_debug_frame(uint64_t game_frame);

// (testing, 2026-10-28: the GPU's time - the console's TV frame took ~60 ms of GPU at full size, in proportion to its pixels) the
// picture's GPU switches: read once from run.cfg (gx2_perf_init: RAC1_WIIU_HIZ, RAC1_WIIU_NOKILL, RAC1_WIIU_LEAN, RAC1_WIIU_PIXELS_OFF,
// RAC1_WIIU_ZCLEAR), then flipped live by the GamePad's debug menu (Picture page); each one leaves the picture as it was, but
// pixels_off (a diagnostic)
struct Gx2Perf {
    bool hiz = false;         // the TV's / GamePad's depth buffers with their hierarchical Z (HTILE: WHB makes them without; wiiu_gfx.cpp)
    bool nokill = true;       // the batches without an alpha test drawn by the shaders' builds without discard (RAC1_NO_ALPHA_TEST: the
                              // depth tested and written before the shader); the world's, the tfrags', the mobys'
    bool lean = false;        // the world's / tfrags' lean pixel shader (mrp_world.frag RAC1_LEAN: the texture level's terms per vertex)
    bool pixels_off = false;  // (diagnostic) the 3D's and the 2D's scissor 8 x 8 pixels: the GPU's time without the pixels' work
    bool zclear2 = true;      // wiiu_gfx.cpp's own depth clear before the 3D (WHBGfxClearColor clears it already)
    // ((2026-10-28, the world's GPU time) read once from run.cfg, not on the menu)
    bool earlyz = true;       // RAC1_WIIU_EARLYZ: the 3D's pixel shaders' DB_SHADER_CONTROL Z_ORDER made EARLY_Z_THEN_LATE_Z at their load
                              // (CafeGLSL writes LATE_Z into every one: every pixel shaded before its depth test, the discarding builds and
                              // the others alike); with a discard the early test culls only, the write stays late (the hardware's rule)
    int flush = 2;            // RAC1_WIIU_FLUSH: GX2Flush at the frame's passes (1: after the depth clear, the sky, the world, the mobys) and
                              // inside the world's every RAC1_WIIU_FLUSH_DRAWS GX2 draws (2); 0 none - the frame reaching the GPU at its end
    uint32_t flush_draws = 64;
    bool ub_bulk = true;      // RAC1_WIIU_UB_BULK: the uniform blocks' GPU caches invalidated once per call (and after a ring's wrap) for the
                              // whole ring, the blocks only flushed out of the CPU's cache - not a GX2Invalidate (a SURFACE_SYNC) per block
    // ((2026-10-28, the world's pixels) RAC1_WIIU_FASTPS, the debug menu's shaders row)
    bool fast = true;         // the world's / tfrags' / sky's fast pixel shader (mrp_world_fast.frag: the per-draw decoding in the vertex
                              // shader, ~16 ALU groups a pixel for ~66): shaders/mrp_{world,tfrag,sky}_fast[_noat].gsh, their own vertex
                              // shaders bound with them; the shade debug and the grey test keep mrp_world.frag
    bool p2_less = true;      // RAC1_WIIU_P2_LESS: the AFAIL second pass (RGB_ONLY / FB_ONLY) uses LESS where pass 1 used LEQUAL, so
                              // hardware early-Z / Hi-Z culls every pixel that already wrote its own depth in pass 1
    bool p2_cull = true;      // RAC1_WIIU_P2_CULL: draws whose texture and vertex alpha are provably >= AREF use the _noat shader in
                              // pass 1 (hardware early-Z + Hi-Z writes) and skip pass 2 completely
};
extern Gx2Perf g_gx2_perf;
// ((2026-11-01) RAC1_WIIU_FRAMES_IN_FLIGHT, wiiu_gfx.cpp) the frames the GPU may hold while the CPU writes this one's data: 1, the frame
// before waited for before this frame's first write (as before); 2, only the frame before last - the GPU draws frame N while the main
// thread makes N + 1 (the movies, the GamePad's debug menu and the GS replica's 2D: 1, their buffers written in place). Set by
// wiiu_gfx_frame before the backends draw; g_gx2_frame the host frame's number
extern int g_gx2_in_flight;
extern uint64_t g_gx2_frame;
// the frame before's GPU work waited for (its timestamp) when g_gx2_in_flight is 2 - before data a frame drew from is written again in
// place (the tfrag vertex shader's colours, the host sky's baked values); nothing with 1 (waited for already)
void gx2_wait_frame_before();
// a ring's use (the backends' blocks / vertices rings): the bytes this host frame and the frame before allocated. At a wrap the ring's start
// is written again: the CPU waits for the GPU (GX2DrawDone) first only when the frames the GPU may still read - this one's and, with two
// in flight, the one before - took more than half the ring (the ring's start then older than both)
struct Gx2RingUse {
    uint32_t cur = 0, prev = 0;
    uint64_t frame = ~0ull;
    void frame_start() {  // (once a host frame counted: the GamePad's call within the TV's frame)
        if (frame == g_gx2_frame) return;
        prev = cur;
        cur = 0;
        frame = g_gx2_frame;
    }
    bool must_wait(uint32_t ring_bytes) const { return cur + (g_gx2_in_flight > 1 ? prev : 0u) > (ring_bytes >> 1); }
    void waited(uint32_t bytes) {  // (GX2DrawDone: nothing older in use)
        cur = bytes;
        prev = 0;
    }
};
// (Gx2Perf::flush) a point where the commands so far may go to the GPU: GX2Flush when the switch is at `level` or more
void gx2_flush(int level);
// ((2026-10-31) RAC1_WIIU_VS_GPRS, RAC1_WIIU_MOBY_VS_GPRS - default the first's) GX2SetShaderMode with the GPR pool split toward the vertex
// shaders: GX2's split gives them 48 of the 248 GPRs, so a vertex shader of 24-27 GPRs (the ties', the tfrags') runs one wavefront a SIMD
// at a time, its fetches' latency never hidden; n (48..184) of them to the vertex shaders, 248 - n to the pixel shaders (theirs use 7-11).
// `who` 0 the world's draws (ties, shrubs, the CPU route's tfrags), 1 the mobys' (RAC1_WIIU_MOBY_VS_GPRS), 2 the tfrags' vertex shader's
// (RAC1_WIIU_TFRAG_VS_GPRS, 128 by default - the others' default 0). 0 / unset: GX2SetShaderMode as before
void gx2_shader_mode(GX2ShaderMode m, int who);
// (Gx2Perf::earlyz) a pixel shader's Z_ORDER made EARLY_Z_THEN_LATE_Z (nullptr: nothing); `who` on the log
void gx2_ps_early_z(const GX2PixelShader* ps, const char* who);
// ((2026-10-28) RAC1_WIIU_GPU_TIME=2, wiiu_gfx.cpp) the GPU's mark at the end of a pass of a sky / world batch, of kind Gx2SubMark: the
// TV frame's sky and world passes split by kind on the log ("[gpu-world]")
enum Gx2SubMark { kSmSky1, kSmSky2, kSmTfrag1, kSmTfrag2, kSmTies1, kSmTies2, kSmN };
// (the 2D's: its picture, a target made and cleared, an item's model, a target's runs of a colour and of a texture, the screen's: "[gpu-2d]")
enum Gx2SubMark2d { kSm2dPicture = 64, kSm2dClear, kSm2dModel, kSm2dTargetColour, kSm2dTargetTex, kSm2dColour, kSm2dTex, kSm2dEnd };
void wiiu_gpu_submark(int kind);
// ((2026-10-28) the game's update on the game thread beside the drawing, orig_main.cpp's Wii U branch) what of the game's state the
// backends' draws read, taken at the frame's prepare (rac1_wiiu_picture_frame, wiiu_gfx.cpp), not at the draw: the world's view-projection
// (mrp_world_view_proj: the camera 0x166c80 / 0x166dc0, the projection's tangents 0x16caf0), the GS depth map (render_gs_depth: the
// projection's 0x16cb28...), the game's frame size (0x1518d0) and the mobys' mip choice (g_mrp_moby_mip, the game's graphics menu).
// In series nothing writes them between the prepare and the draw: the same values
struct Gx2DrawView {
    float vp[16] = {};
    bool depth_ok = false;
    double da = 0.0, db = 0.0;
    float fb_w = 512.0f, fb_h = 416.0f;
    int moby_mip = 0;
    // ((2026-12-26) RAC1_WIIU_3D_FIRST, wiiu_gfx.cpp) the mobys' fog colour: the GS's FOGCOL as the chain read before this one left it, the
    // reader still working on this one's; not `fog_ok`: the reader's own now (mrp_chain_gs_reg)
    bool fog_ok = false;
    uint64_t fogcol = 0;
};
extern Gx2DrawView g_gx2_view;
// (the prepare's end: g_gx2_view taken now)
void gx2_draw_view_take();
// (once; called by the backends' inits and wiiu_gfx.cpp's first frame)
void gx2_perf_init();
// another build of `main`'s shaders (`path`, beside them: the same vertex shader, another pixel shader) loaded into `keep`; its pixel
// shader when it can stand in for `main`'s - the vertex shader the same (program and registers: the same outputs), the same uniform
// mode, its blocks and samplers where `main`'s are -, else nullptr (`keep` freed; the reason on the log)
const GX2PixelShader* gx2_ps_variant(const char* path, const WHBGfxShaderGroup& main, WHBGfxShaderGroup& keep);
// ((2026-10-28) the fast pixel shaders) another pair of `main`'s shaders (`path`: a vertex and a pixel shader compiled together, its vertex
// shader's outputs its own) loaded into `keep`, the caller binding both: true when they can take `main`'s place with `main`'s fetch shader
// and bindings - the same uniform mode, each of its attributes at `main`'s location, its blocks and samplers (vertex and pixel) where
// `main`'s of the same name are, no larger -; false: not (`keep` freed; the reason on the log)
bool gx2_pair_variant(const char* path, const WHBGfxShaderGroup& main, WHBGfxShaderGroup& keep);
// ((2026-12-26, the GPU's pixels and vertices) RAC1_WIIU_PACKED, bits, default 0) the packed shaders: 1 the ties' / shrubs' pairs
// (shaders/mrp_world_s.gsh, _noat: mrp_world_s.frag, four or five inputs a pixel instead of eight or nine), 2 the terrain's
// (mrp_tfrag_vs1_s.gsh, _noat), 4 the mobys' fast pairs with the vertex shader without branches (mrp_moby_fast_nb.gsh, _noat_nb). A batch
// with a draw they cannot say, a debug mode, a file not there: the fast pairs, as before. Kerwan, the three of them: the GPU busy 23.2 ms
// a frame for 29.7
int gx2_packed();
// everything it made freed (the level's textures and buffers, the colours' texture, the ring, the shaders): before WHBGfxShutdown;
// it waits for the GPU
void mrp_world_gx2_shutdown();

}  // namespace rac1

#endif
