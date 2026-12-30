// (host) The effects' short way on the Wii U (2026-12-26): what the VU1 programs of the particles would draw, made into the GPU's vertices
// from the programs' own input. The long way - the program run in C++, its GIF packets read back into the GS's primitives (a texture each),
// their screen points taken back to the world, each vertex written as the world's 72 bytes, six a particle - cost ~20 us a particle on
// core 0; a burst of them (Aridia, Gaspar) took the frame. The picture is the PC's: the same world points (not rounded to 1/16 of a GS
// pixel), the same texture coordinates, colours, GS state and order.
//
// The reader (mrp_chain.cpp) calls it at a program's start inside an effects' range; the vertices go where the GPU will read them
// (mrp_fx.cpp mrp_fx_direct_room), the runs of one GS state into the chain's primitives as type 10, in their place. Anything it does not
// know - a tag, a constant, a view that is not the one it expects - goes the long way.
//
// RAC1_WIIU_FX_PARTICLES: 1 (the default), 0 the long way, 2 (testing) both, the long way drawn: every particle's corners compared on the
// GS's frame, a line every 200 chunks ("[fx-direct]").
#ifndef RAC1_WIIU_FX_DIRECT_H
#define RAC1_WIIU_FX_DIRECT_H

#include <cstdint>
#include <vector>

#include <runtime/vu/vu1.h>

namespace rac1 {

// A vertex of the effects' direct batches: a cache line of the PPC's. What the vertices of a batch share (the texture's word, the state's
// flags, FOGCOL) is the batch's own record, read once an instance (mrp_world_gx2.cpp fxv_fetch)
struct FxV {
    float wp[3];  // the world point (w 1)
    float fog;
    float stq[3];  // S, T, Q (x the clip w where the GS interpolates them across the screen)
    uint8_t rgba[4];
};
static_assert(sizeof(FxV) == 32);

enum : uint8_t { kFxvNone = 0, kFxvQuads = 1, kFxvLines = 2, kFxvIndexed = 3 };

// the particles' projection as their range has it (mrp_fx.cpp's View), in the program's own terms
struct FxParticleView {
    float m[16] = {};             // the view's rows x 1024 on the point less the camera (vf28..vf31)
    float k = 0.0f, off[3] = {};  // vf25.x; vf26.xyz
    float cam[3] = {};
    float ix[3] = {}, iy[3] = {};  // what moves a point at clip w 1 one GS pixel right, one down
};

// a run of one GS state: its PRIM, TEX0, ALPHA and its vertices
struct FxRun {
    uint8_t kind = kFxvNone;
    uint32_t prim = 0;
    uint64_t tex0 = 0, alpha = 0;
    uint32_t first = 0, count = 0;
    uint8_t amax = 0;  // the greatest alpha of its colours
};

// The texture's S and T at the particles' four corners, the program's constants, as the writer last met them; `square`: Q is 1 and the four are a
// parallelogram's. ((2026-12-30) mrp_world_gx2.cpp, RAC1_WIIU_FX_CUT: a quad that is one too, its points and its S T Q, is drawn without its
// texture's empty corners. Those the writer marks, by IIP in their runs' PRIM: their four corners have one colour, IIP says nothing of them)
struct FxCorners {
    float s[4] = {}, t[4] = {};
    bool square = false;
};
extern FxCorners g_fx_corners;
constexpr uint32_t kFxPrimIip = 8u;

// what the chunk's packets leave in the GS and the GIF
struct FxEnd {
    uint32_t prim = 0;
    uint64_t tex0 = 0, alpha = 0;
    uint8_t rgba[4] = {};
    float stq[3] = {};
    bool quads = false;  // (TEX0 and ST written)
};

// a chunk of the particles' (a start 0x14): its half of the double buffer, its quadwords, its vertices
struct FxChunk {
    uint32_t from = 0, count = 0, quads = 0, lines = 0;
    uint32_t prim_quad = 0, prim_line = 0, prim_streak = 0;
    uint32_t verts() const { return 4 * quads + 2 * lines; }
};

// orig: (host) the chunk the start 0x14 on `st` would read; `V` its view (null: nothing drawn). false: not one this file takes
bool fx_particles_chunk(const VUState& st, const FxParticleView* V, FxChunk& c);
// orig: (host) its vertices into `out` (32-byte aligned; `first`: out's index in the frame's), its runs after `runs`
void fx_particles_write(const VUState& st, const FxParticleView& V, const FxChunk& c, FxV* out, uint32_t first, std::vector<FxRun>& runs);
// orig: (host) the state its packets leave
void fx_particles_end(const VUState& st, const FxChunk& c, FxEnd& end);

// ---- The surfaces: VU1 program 7 (src/game/ovl/shadows_vu1.cpp: the levels' water, lava and sand, the trails, the prim lists) ----
// Its batch is a GIF tag and, a vertex, S T Q, the colour's four words, the point; the program projects them in place and kicks the strip,
// and at its 0xe start cuts the triangles that cross the guard band into fans of their own. Here the vertices are taken as they are, one
// each, and the triangles become indices: the cut ones drawn whole, before the others (the program kicks their fans first), as the PC
// draws them from the batch (mrp_fx.cpp build_vu7). RAC1_WIIU_FX_SURFACES: 1 (the default), 0 the long way, 2 (testing) both, compared

// How a surface's points reach the GS's frame (its constants) and the world
struct FxSurfaceView {
    float key[21] = {};    // what it was made of: vf18..vf21, vf31.w, vf30
    bool ok = false;
    bool same = false;     // its points are the world's
    bool affine = false;   // else through u: without a division by w
    float sign = 1.0f;     // w's in front of the eye
    float x[4] = {}, y[4] = {}, z[4] = {}, w[4] = {};  // rows on (point, 1), all times `sign`: the GS's X, Y and Z times w; w
    double u[4][4] = {};   // rows on (point, 1): the world's point times its w
};

struct FxSurface {
    uint32_t x = 0, n = 0, start = 0;  // the batch's place in VU1 memory, its vertices, the program's start
    uint32_t prim = 0, type = 0;       // its tag's PRIM: 3 triangles, 4 a strip, 5 a fan
    uint32_t triangles() const { return type == 3 ? n / 3 : n - 2; }
};
// a vertex's sides: outside of the guard band (the 0xe start: +x -x +y -y -z), outside of the GS's frame or behind the eye
enum : uint8_t { kFxOutBand = 0x1f, kFxOutFrame = 0x80 };

// orig: (host) the batch the start 0xc / 0xe on `st` would read. false: not one this file takes
bool fx_surface_batch(const VUState& st, uint32_t start, FxSurface& s);
// orig: (host) `V` made of these constants already
bool fx_surface_view_is(const VUState& st, const FxSurfaceView& V);
void fx_surface_view_key(const VUState& st, float key[21]);
// orig: (host) its vertices into `out` (32-byte aligned; `fog`: its PRIM has FGE), each one's sides into `sides`; returns them all together,
// and the greatest alpha of its colours in `amax`
uint8_t fx_surface_write(const VUState& st, const FxSurface& s, const FxSurfaceView& V, bool fog, FxV* out, uint8_t* sides, uint8_t& amax);
// orig: (host) indices (from `at`, its first vertex's) of the triangles the program cuts into fans, and of those it draws whole
uint32_t fx_surface_fans(const FxSurface& s, const uint8_t* sides, uint32_t at, uint16_t* ix);
uint32_t fx_surface_whole(const FxSurface& s, uint8_t all, const uint8_t* sides, uint32_t at, uint16_t* ix);

// ---- What packets of the game's own draw (2026-12-27): the quad drawer 0x1fd228's glows, decals, canopies and effect quads, the sparkles ----
// Their triangles, in Rilgar some 900 a frame, took ~3 us each on the main thread after the reader had made a primitive of each: 300 bytes and
// a block of vertices, read back from memory, then 216 bytes of the world's vertices. Here a kicked vertex is made once, by the reader, and
// a triangle is three indices (mrp_chain.cpp kick_direct). The same points, taken back from the GS's frame by the range's own projection.
// RAC1_WIIU_FX_KICKS: 1 (the default), 0 the long way, 2 (testing) both, compared

// A point (X, Y, Z) of the GS's frame in the world: h = X a + Y b + Z c + d, then h.xyz / h.w + base; 1 / h.w grows as its distance does
struct FxKickView {
    double a[4] = {}, b[4] = {}, c[4] = {}, d[4] = {}, base[3] = {};
};

// orig: (host) the vertex at (X, Y, z) into `o` (a line of its own, on its way to the GPU): S, T, Q as the GS takes them across the screen
void fx_kick_vertex(const FxKickView& V, double X, double Y, uint32_t z, double s, double t, double q, uint32_t rgba, float fog, FxV* o);

}  // namespace rac1

#endif
