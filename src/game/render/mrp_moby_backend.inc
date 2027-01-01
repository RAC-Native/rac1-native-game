// The MRP moby renderer's boundary between its CPU preparation and a GPU backend. Host code.
//
// mrp_moby_renderer.cpp prepares, with no GPU: the level's classes as GPU vertices (GpuVertex) and triangle indices, its textures
// as arrays per size (the buckets), and per frame the parts drawn (PartGpu), one draw record and one draw command per texture run
// (DrawCmd: the record's index in `base_instance`), the runs of draws sharing one GPU state (Batch / Key), in the chain's order.
// Its GL and Vulkan backends are inline in that file; the Wii U's GX2 one (ports/wiiu/game/mrp_moby_gx2.cpp) reads the same
// data through the accessors below.
//
// (A .inc, not a .h: the generated code is fingerprinted with every header of src/game - tools/setup.py's CODE_SOURCES - and a
// renderer's change must not ask for ./setup.sh again; as mrp_materials_glsl.inc.)
#ifndef RAC1_GAME_RENDER_MRP_MOBY_BACKEND_INC
#define RAC1_GAME_RENDER_MRP_MOBY_BACKEND_INC

#include <game/render/mrp_scene.h>
#include <rac/fur/shells.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rac1::mrpm {

// One GPU vertex: a VU1 slot of a packet as the kick program sends it (its position, colour, UV are
// the slot's: the asset's kick ops never mix slots but for STQ's second Q factor, kept as q2).
// The slot's skinning record: bind position, normal angles, vertex colour, the VU0 matrix it is
// skinned with as <= 3 weighted joints (n 1: the joint's matrix itself; 2 / 3: the VU0 blend
// M[j0] w0 + M[j1] w1 (+ M[j2] w2), in that order). (Host byte order: big-endian on the Wii U.)
struct GpuVertex {
    int16_t pos[3];
    uint16_t normal;  // the angle bytes n0 | n1 << 8
    uint8_t joint[3];
    uint8_t n;
    uint8_t weight[3];
    uint8_t flags;  // 1: STQ x the Q of the q2 slot
    uint8_t rgba[4];
    int16_t uv[2];
    int16_t q2pos[3];
    int16_t pad0;
    uint8_t q2joint[3];
    uint8_t q2n;
    uint8_t q2weight[3];
    uint8_t pad1;
};
static_assert(sizeof(GpuVertex) == 40);

// One drawn part (a VU1 program start of a moby's chain): what the vertex shader reads of it
struct PartGpu {
    float clip[16];   // the world's projection: model -> GL clip (columns)
    float rows[16];   // the VU1 rows R0, R1, R2, T
    float light[32];  // the skinning record's rows (+0x40..+0xbf)
    float sub[4];     // the sub-mesh colour (bytes)
    int32_t info[4];  // the moby's first joint (in the frame's joints), its joint count, flags (1: the sub-mesh colour), 1: the clipping program
};
static_assert(sizeof(PartGpu) == 4 * (16 + 16 + 32 + 4 + 4));

#if defined(__WIIU__)
// ((2026-12-26, the GPU's vertices) RAC1_WIIU_MOBY_CTX) the classes a second time, for the shaders that take one context a moby
// (ports/wiiu/shaders/mrp_moby_ctx.vert): a mesh per class and LOD, its vertices with one matrix each and their texture's layer, small
// indices, each run's triangles in their order. A mesh too large keeps the first form. Filled only while mobys_ctx_on()
struct CtxVertex {
    int16_t pos[3];
    int16_t layer;    // the texture array's layer of the runs that use it (a vertex of two layers is there twice)
    uint8_t rgba[4];
    int16_t uv[2];
    float n[3];       // the normal: the table's products, as mrp_moby.vert makes them
    uint16_t q2;      // the row of its STQ's second factor in the moby's block (CtxMesh::q2s; the last row without)
    uint16_t row;     // its matrix's first row there: 3 x its place in the mesh's list
};
static_assert(sizeof(CtxVertex) == 32);
struct CtxMat {  // a matrix of a mesh: a joint's, or the blend of two / three (GpuVertex's n, joint, weight; n 0: zeros)
    uint8_t n;
    uint8_t joint[3];
    float weight[3];  // GpuVertex's / 256
};
static_assert(sizeof(CtxMat) == 16);
struct CtxQ2 {  // a slot whose Q another vertex's STQ is multiplied by too (GpuVertex's q2): its bind position, its matrix's place in the list
    float pos[3];
    uint32_t mat;
};
constexpr uint32_t kCtxRows = 4095;  // a moby's block at most (mrp_moby_ctx.vert's M; Ratchet's LOD 0: 676 matrices)
struct CtxMesh {
    uint32_t first_vertex = 0, vertices = 0;  // (its indices are relative to its first vertex)
    uint32_t first_mat = 0, mats = 0;
    uint32_t ones = 0, twos = 0;  // (its matrices in this order: `ones` of one joint, `twos` of two, the rest of three; each kind by its joints)
    uint32_t first_q2 = 0, q2s = 0;       // into ctx_q2s
    uint32_t first_step = 0, steps = 0;   // into ctx_steps
    uint32_t first_order = 0, rests = 0;  // (RAC1_WIIU_POSE_HERE) into Level::ctx_order: the joints of its `ones` (0xff: none), then the `rests` only its blends read
    uint32_t rows() const { return 3 * mats + q2s + 1; }  // its moby's block: the matrices' rows, a factor's each of ctx_q2s, the one without
};
// ((2026-12-26) RAC1_WIIU_MOBY_STEPS) what a mesh is drawn with, made once with it: its runs in their order, those that go on from one another
// with one texture as one. A moby whose parts are all alike is drawn from its mesh's alone (CtxMoby): its runs, their packets and their
// textures are not gone through for it - ~6,000 runs a frame where Kerwan's crowd is, each written as a draw, a command and a batch's and
// read again
struct CtxLook {  // a texture as the pixels read it, once for the level (ctx_looks)
    uint32_t word = 1;    // FrameView::cmds' second word
    int16_t bucket = -1;  // its array (-1: none)
    int16_t layer = -1;   // -1: the vertices' own
    uint32_t sampler = 0;
};
struct CtxStep {
    uint32_t first = 0, count = 0;  // into ctx_indices
    uint16_t look = 0;              // into ctx_looks
    uint8_t sub = 0;                // 1: of a packet the sub-mesh colour goes to
    uint8_t before = 0;             // 1: before the mesh's first texture: drawn with the one in force (CtxMoby::look)
};
static_assert(sizeof(CtxStep) == 12);
struct alignas(32) CtxBlock {  // mrp_moby_ctx.vert's MobyCtx
    float clip[16];
    float w[4];
    float light[7][4];
    float tint[4];
    float add[4];
    float misc[4];
    float misc2[4];
};
static_assert(sizeof(CtxBlock) == 256);
struct CtxMoby {
    uint32_t block = 0, block_sub = 0;  // (FrameView::blocks) for the steps without the sub-mesh colour, and with it (one kind alone: the same)
    uint32_t mesh = 0;
    uint32_t look = 0;                  // the texture in force before it (for CtxStep::before)
    uint32_t joint_first = 0, joint_count = 0;
    const float* mats = nullptr;        // (MrpMoby::mats) its matrices, made already; null: from its joints
    const void *ctx = nullptr, *sub = nullptr;  // (MrpMobyShort) its two contexts, made already; null: FrameView::blocks' `block`, `block_sub`
    float alpha[2] = {};                // what each of the two makes of a vertex's alpha: this times it or, with `added`'s bit, this alone
    uint32_t added = 0;
};
// a draw command's second form, beside it (FrameView::ctx)
struct CtxDraw {
    int32_t mesh = -1;     // -1: none, the draw command as it is
    uint32_t first = 0;    // into ctx_indices, as many as the draw's
    int32_t layer = -1;    // -1: the vertices' own layer; else the draw's (a skin's texture, a run with the texture of another moby's)
};
// why a moby keeps the first form
enum CtxNo { kCtxYes, kCtxTintRow, kCtxLightSign, kCtxLightSum, kCtxSub, kCtxMesh, kCtxNoN };
struct CtxProj {
    float proj, offset_w, fog_min;  // FrameView's proj, offset[3], fog_min
};
// orig: (host) a moby's MobyCtx from its part's: the clip matrix, the VU1 rows, the skinning record's rows, the sub-mesh colour (null: none), the
// clipping program or not. Not kCtxYes: what mrp_moby_ctx.vert takes for granted does not hold (its header: the light row 7 a byte past
// 65536, no light that darkens, their sum far from the next 128 x 2^8 - written so that a NaN fails too). Between a GpuFloats' two ends:
// the sums are mrp_moby.vert's
int ctx_fill(const float* clip, const float* rows, const float* light, const float* sub, bool clipping, const CtxProj& p, CtxBlock& c);
// the switch (RAC1_WIIU_MOBY_CTX, default 0)
bool mobys_ctx_on();
// ((2026-12-27) RAC1_WIIU_POSE_HERE - 1: when the game's thread has the time for it, 0: never, 2: always, 3: always, and against the draw's own -)
// the matrices of a moby drawn by its mesh's steps made where its pose was, by the game's thread, in memory the GPU reads. The main thread
// made them from the scene's joints, 64 bytes each the other core had written: two lines read from memory a matrix, ~325 cycles, 6,000 to
// 10,000 matrices a frame where a level is full of mobys. After the block's rows (CtxMesh::rows) come the joints no matrix of its own has
// (CtxMesh::rests), so that all those its vertices use can be had back. `order`: Level::ctx_order's from CtxMesh::first_order on; `w`, `proj`: as
// the draw's (CtxBlock::w, FrameView::proj). First the place, by the game's thread (null: no room), then what goes there, by any (a `sync` on its
// core before the GPU reads it)
float* pose_place(const CtxMesh& mesh);
uint32_t pose_bytes(const CtxMesh& mesh);  // (what pose_fill writes there)
void pose_fill(const CtxMesh& mesh, const CtxMat* mats, const CtxQ2* q2s, const uint8_t* order, const MrpMat4* joints, uint32_t count, const float* w, float proj, float* p);
void pose_joint(const float* block, const CtxMesh& mesh, uint32_t k, MrpMat4& out);  // the k-th joint of its order, back
const void* pose_block(const CtxBlock& c);               // ... a context there, as the GPU reads it; null: no room
void pose_block_clip(const void* block, const float* clip);  // ... another clip matrix in it, before the GPU is given it (the main thread)
void pose_clips_end();                                       // ... those are in memory
bool pose_block_same(const void* block, const CtxBlock& c);  // (testing) it is `c`
bool pose_ready();
bool pose_checking();   // (=3)
void pose_frame();      // (the game's thread) a scene begins
void pose_frame_end();  // ... is whole: its blocks are in memory
uint64_t pose_without_room();  // (the blocks not made so far for want of it, a log's)
// The GPU's float rules on the calling thread while this lives - each operation to the nearest, denormals to zero -, for the terms the CPU
// makes in place of mrp_moby.vert: the game's threads round toward zero. (mtfsf with the whole register: Cemu hangs on mtfsfi. The sums
// go in functions of their own that read and write memory, called between the two: nothing of theirs is moved out)
class GpuFloats {
public:
    GpuFloats() {
        union {
            double d;
            uint32_t w[2];
        } r;
        __asm__ volatile("mffs %0" : "=f"(r.d) : : "memory");
        was_ = r.d;
        r.w[1] = (r.w[1] & ~7u) | 4u;  // NI = 1, RN = 00
        __asm__ volatile("mtfsf 0xff, %0" : : "f"(r.d) : "memory");
    }
    ~GpuFloats() { __asm__ volatile("mtfsf 0xff, %0" : : "f"(was_) : "memory"); }
    GpuFloats(const GpuFloats&) = delete;
    GpuFloats& operator=(const GpuFloats&) = delete;

private:
    double was_;
};
#endif

struct DrawCmd {  // DrawElementsIndirectCommand
    uint32_t count, instances, first_index;
    int32_t base_vertex;
    uint32_t base_instance;  // the draw's record: the frame's cmds[4 * base_instance ..] (part, texture word, layer, 0)
};

// the GL state of a run of draws
struct Key {
    int bucket = -1;
    uint32_t sampler = 0;
    uint64_t prim = 0, test = 0, alpha = 0, zbuf = 0;
    bool deferred = false;  // the draw loop's second pass (the mobys whose drop shadow is seen): drawn after the shadows
    bool caster_only = false;  // a moby outside the view (the casters' cache): drawn into the shadow maps only
    uint32_t rt = 0;  // a moby drawn into a render target (MrpMoby::rt): its address; drawn there by mrp_moby_draw_target only
    // the boot's title main menu's boxes (MrpMoby::other_view, Frame::title_menu): drawn in the game's own 4:3 projection (mode 1)
    // over the scene's mobys in the world's, cut at the 4:3 frame; never casters
    bool own_view = false;
#if defined(__WIIU__)
    bool mobys = false;  // (RAC1_WIIU_MOBY_STEPS) a batch of mobys drawn by their meshes' steps: first / count into FrameView::mobys; no array, no sampler
#endif
    bool operator==(const Key&) const = default;
};
struct Batch {
    Key key;
    uint32_t first = 0, count = 0;  // into the frame's draw commands
    // (the fur's, fur.h: made by no Wii U build yet, always empty - the desktop's drawing below reads them)
    std::array<uint32_t, rac::fur::kLengthClasses> fur_first{}, fur_count{};
    float fur_px = 0.0f;
    bool furred = false;
};

// The frame mrp_moby_prepare built (valid until the next mrp_moby_begin_frame / mrp_moby_prepare)
struct FrameView {
    uint64_t serial = 0;  // a new number for each frame built
    int mode = 0;         // 0 the world's projection, 1 the game's own VU1 projection onto its frame (the menu: always)
    bool menu = false, title_menu = false;
    const std::vector<PartGpu>* parts = nullptr;
    const std::vector<uint32_t>* cmds = nullptr;  // 4 words a draw record: part, texture word, layer, 0
    const std::vector<DrawCmd>* draws = nullptr;
    const std::vector<Batch>* batches = nullptr;
    const std::vector<MrpMat4>* joints = nullptr;  // PartGpu::info[0] / [1] index them
    const float* normals = nullptr;                // the normal table: 0x200 floats
    float proj = 0, offset[4] = {}, fog_min = 0;   // B+292 x, B+296, B+291 x
    uint64_t env_xyoff = 0;                        // the frame's XYOFFSET_1 (0: none found)
#if defined(__WIIU__)
    const std::vector<CtxDraw>* ctx = nullptr;     // the draws' second form, one each (nullptr: none this frame)
    const std::vector<CtxMoby>* mobys = nullptr;   // the mobys drawn by their meshes' steps (Key::mobys)
    const std::vector<CtxBlock>* blocks = nullptr;
#endif
};
// false: no frame built (the MRP not drawing this frame, or mrp_moby_prepare not called since mrp_moby_begin_frame)
bool frame_view(FrameView& out);
#if defined(__WIIU__)
// the frame built again with no moby drawn by its mesh's steps, each by its runs' draw commands: for a backend that cannot draw one of them so
void frame_by_draws(FrameView& out);
// the view of a moby drawn into a render target (Key::rt, the menus' item models): B+292 x, B+296, B+291 x as for the frame's; false: none
bool frame_rt_view(uint32_t moby, float& proj, float offset[4], float& fog_min);
#endif

// The level's GPU data
struct LevelView {
    int id = -1;
    uint64_t loads = 0;       // a new number for each level loaded
    uint64_t table_hash = 0;  // the class table's: a new value when the vertices and indices were dropped and built again
    // the classes built so far (appended as the frames meet them; dropped when `loads` or `table_hash` changes)
    const std::vector<GpuVertex>* verts = nullptr;
    const std::vector<uint32_t>* indices = nullptr;  // absolute vertex indices
    size_t buckets = 0;                              // the texture arrays (Key::bucket; -1 none: the white texture)
#if defined(__WIIU__)
    size_t room_verts = 0, room_indices = 0;  // (RAC1_WIIU_MOBY_AHEAD: what they may grow to, both forms)
    // (RAC1_WIIU_MOBY_CTX: appended and dropped with the ones above)
    const std::vector<CtxVertex>* ctx_verts = nullptr;
    const std::vector<uint16_t>* ctx_indices = nullptr;
    const std::vector<CtxMat>* ctx_mats = nullptr;
    const std::vector<CtxMesh>* ctx_meshes = nullptr;
    const std::vector<CtxQ2>* ctx_q2s = nullptr;
    const std::vector<CtxStep>* ctx_steps = nullptr;
    const std::vector<CtxLook>* ctx_looks = nullptr;
#endif
};
bool level_view(LevelView& out);  // false: no level loaded
struct BucketInfo {
    uint32_t w = 0, h = 0, levels = 0, layers = 0;
};
BucketInfo bucket_info(size_t bucket);
// the texels of one layer's level of a texture array, as the GL backend uploads them: RGBA bytes in memory order (any host),
// (max(1, w >> level)) x (max(1, h >> level)); a level the texture lacks: transparent black
void bucket_texels(size_t bucket, uint32_t layer, uint32_t level, std::vector<uint32_t>& px);
#if defined(__WIIU__)
// a bucket's array could not be made: a skin's, its hero keeps the game's own look
void bucket_lost(size_t bucket);
#endif

}  // namespace rac1::mrpm

#if defined(__WIIU__)
namespace rac1 {
// ports/wiiu/game/mrp_moby_gx2.cpp: its shaders loaded (mrp_moby_gx2_init); what mrp_moby_begin_frame / mrp_moby_ready ask
// on the Wii U in place of the GL program
bool mrp_moby_gx2_ready();
// ((2026-12-26) RAC1_WIIU_MOBY_STEPS) ... its second form's shaders there, nothing asked of it that only the first form does: a frame may have
// mobys drawn by their meshes' steps
bool mrp_moby_gx2_steps_ready();
// ((2026-12-26) RAC1_WIIU_MOBY_PREP_LATE, mrp_scene.cpp) the scene the MRP draws (mrp_scene_draw()) taken out of the way of the game's next
// update: the renderer's until its next call after an update; mrp_scene() / mrp_scene_draw() give it until that update begins. On the
// main thread, the game's update standing still. `keep` false: left where it is (mrp_scene_draw() itself, the next update writes it)
MrpFrame& mrp_scene_take(bool keep);
// ((2026-12-27) RAC1_WIIU_POSE_HERE, mrp_moby_renderer.cpp) a moby's matrices made from the pose just seen (mrpm::pose_make), when this update makes
// them: true, MrpMoby::mats and the rest set
bool mrp_moby_pose_make(MrpFrame& f, MrpMoby& m, const MrpMat4* joints, uint32_t count);
// ((2026-12-29) RAC1_WIIU_POSE_ASIDE, mrp_scene.cpp) ... in two halves: the place taken and the moby's own marks set, by the game's thread (whoever has the
// time for the rest: not RAC1_WIIU_POSE_HERE's word), then the matrices made there, by any
struct MrpPosePlace {
    const mrpm::CtxMesh* mesh = nullptr;
    const mrpm::CtxMat* mats = nullptr;
    const mrpm::CtxQ2* q2s = nullptr;
    const uint8_t* order = nullptr;
    float w[4] = {}, proj = 0.0f;
    float* out = nullptr;
};
bool mrp_moby_pose_place(MrpFrame& f, MrpMoby& m, MrpPosePlace& to);
void mrp_moby_pose_fill(const MrpPosePlace& at, const MrpMat4* joints, uint32_t count);
// ... the moby the draw loop just wrote, the last of the scene: its MrpMobyShort, when this update makes them
void mrp_moby_draw_make(MrpFrame& f, const MrpMoby& m);
// ((2026-12-30) RAC1_WIIU_DRAW_ASIDE, mrp_scene.cpp) ... in two halves: its place in the list, by the draw loop (false: this update makes none), then what is
// in it, by any core, while the scene's lists stand still
bool mrp_moby_draw_open(MrpFrame& f, const MrpMoby& m);
void mrp_moby_draw_fill(const MrpFrame& f, const MrpMoby& m, MrpMobyShort& s);
// ... the view of the scene, its first moby just seen, has an inverse
bool mrp_moby_view_ok(const MrpFrame& f);
// ... its joints put back in the scene's list, when they are not there
void mrp_moby_joints_back(MrpFrame& f, MrpMoby& m);
// ... a second run of the moby pass begins: those of the scene so far put back, none made so for a while
void mrp_moby_pose_shadow(MrpFrame& f);
// ... the two threads' times at the end of a host frame: the main thread's wait for the game's, how long the game's had ended before
void mrp_moby_wiiu_game_timing(double wait_ms, double idle_ms);
}  // namespace rac1
#endif

#endif
