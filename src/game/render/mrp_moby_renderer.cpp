// orig: (host) The MRP moby renderer (see mrp_moby_renderer.h).
#include <game/hero/hero.h>
#include <game/render/mrp_moby_renderer.h>
#if defined(__WIIU__)
#include "mrp_moby_backend.inc"
#include <game/render/mrp_waves.h>
#include <game/enhance/session.h>
#include <io/asset_paths.h>
#include <game/render/gl_draws.h>
#include <game/render/mrp_lod.h>
#include <game/render/vec_room.h>
#else
#include <game/render/mrp_waves.h>
#include <game/enhance/session.h>
#include <io/asset_paths.h>
#include <game/render/gl_draws.h>
#endif
#include <profiler/host_profiler.h>
#include <jobs/job_pool.h>

#include <formats/moby_mrp.h>
#include <game/boot/front_end.h>
#include <game/ovl/level_change.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#include <game/render/mrp_chain.h>
#include <game/render/mrp_lighting.h>
#include <game/render/mrp_scene.h>
#include <game/render/mrp_shadows.h>
#include <game/render/mrp_world_assets.h>
#include <game/render/render_toggles.h>
#include <game/render/render_view.h>
#if defined(__WIIU__)
#include <runtime/kernel/load_prof.h>
#endif
#include <game/render/frame_extrap.inc>
#include <game/render/extrap_pose.h>
#include <game/render/texture_mods.h>
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_pack.h>
#endif
#include <game/render/skins.h>
#include <game/render/clank_eyes.h>
#include <game/render/fur.h>
#include <runtime/level/host_layout.h>
#include <runtime/gs/gs_draw.h>
#include <runtime/gs/gs_emu.h>
#if defined(__WIIU__)
#include <platform/pinned_thread.h>
#include <runtime/kernel/ee_memory.h>
#include "io/host_endian.h"
#endif
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>

#include <glad/glad.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#ifdef RAC1_HAS_NATIVE_WORLD
#include <native/world_adapter.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#if defined(__WIIU__)
#include <condition_variable>
#endif
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#if defined(__WIIU__)
#include <numeric>
#endif
#include <memory>
#include <string>
#include <set>
#include <tuple>
#include <unordered_map>
#include <vector>

#if defined(__WIIU__)
namespace rac::platform {
std::set<std::string> folder_names(const std::string& dir);
}
#endif
namespace rac1 {
#if defined(__WIIU__)
// ports/wiiu/game/wiiu_ahead.cpp
void wiiu_ahead_mobys_done(const std::string& folder);
bool wiiu_ahead_makes();
void wiiu_ahead_hurry();
void wiiu_let_go(std::shared_ptr<void> what);
#endif

// (mrp_lighting.cpp's, declared here) Lighting: Original - the modern
// lighting without its sun, the drop shadows drawn -, and the occlusion's mobys' marking taken up again after them (OpenGL)
extern int g_lighting_original;
void mrp_lighting_ao_moby_restart();
#if defined(__WIIU__)
namespace mp {
int players_hero_mobys(uint32_t (&out)[92], uint8_t (&whose)[92]);  // (players.cpp's, declared here)
}
#endif

int g_mrp_moby_projection = 0;
bool g_mrp_moby_keep_scissor = false;
int g_mrp_moby_mip = 0;
int g_mrp_moby_fog = 1;
// The debug menu's free hoverboard (src/_devtools/dev_hoverboard.cpp; declared there, not in a header): another level's class
//
// drawn on the hero's feet. `g_mrp_guest_class`: level * 10000 + o_class to load beside the level's own (-1 none; loaded at
// the next frame, with its textures added to the level's); `g_mrp_guest_on`: drawn this frame; `g_mrp_guest_lift`: its
// origin above the hero's along his up axis.
std::atomic<int> g_mrp_guest_class{-1};
std::atomic<bool> g_mrp_guest_on{false};
std::atomic<float> g_mrp_guest_lift{0.0f};
// the import list (mrp_moby_import): level * 10000 + class, and its generation (the level's assets loaded again at a change)
std::mutex g_imports_mu;
std::vector<int> g_imports;
std::atomic<uint32_t> g_imports_gen{0};

namespace {

// ---- GL 4.x entry points (the loader the runtime uses stops at 3.3; the context is 4.6) -------

using PfnMultiDrawElementsIndirect = void(APIENTRYP)(GLenum, GLenum, const void*, GLsizei, GLsizei);
using PfnDrawArraysInstancedBaseInstance = void(APIENTRYP)(GLenum, GLint, GLsizei, GLsizei, GLuint);
PfnMultiDrawElementsIndirect p_multi_draw_elements_indirect = nullptr;
PfnDrawArraysInstancedBaseInstance p_draw_arrays_instanced_base_instance = nullptr;
constexpr GLenum kGlShaderStorageBuffer = 0x90D2, kGlDrawIndirectBuffer = 0x8F3F, kGlMaxAnisotropy = 0x84FE;

const bool g_env_diff = std::getenv("RAC1_MRP_DIFF") != nullptr;
const bool g_env_check = std::getenv("RAC1_MRP_CHECK") != nullptr;
const bool g_env_prof = std::getenv("RAC1_FRAME_PROF") != nullptr;
// (RAC1_FRAME_PROF=2, no glFinish inside the stages: the host times them with GPU queries)
const bool g_env_prof_finish = g_env_prof && std::atoi(std::getenv("RAC1_FRAME_PROF")) <= 1;
const bool g_env_debug = std::getenv("RAC1_MRP_DEBUG") != nullptr;

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// The draws find their command (cmds[i]) by an instanced vertex attribute (location 8, divisor 1) over the integers 0, 1, 2..: a
// draw's base instance offsets it, as the core profile does for every instanced attribute. Not gl_BaseInstance, which the driver
// supplies itself: see mrp_world_renderer.cpp g_draw_ids (issue #113: on an Intel UHD 620 under Windows the mobys were drawn now and
// then with other parts' records, or not at all). The buffer is shared by the levels' VAOs, grown as needed.
GLuint g_draw_ids = 0;
size_t g_draw_ids_n = 0;
// orig: (host) the draw indices' buffer holding at least `n` (bound to GL_ARRAY_BUFFER after)
void draw_ids_reserve(size_t n) {
    if (g_draw_ids == 0) {
        glGenBuffers(1, &g_draw_ids);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &g_draw_ids, "MRP mobys: draw indices");
    }
    glBindBuffer(GL_ARRAY_BUFFER, g_draw_ids);
    if (n <= g_draw_ids_n) return;
    size_t m = std::max<size_t>(g_draw_ids_n, 4096);
    while (m < n) m *= 2;
    std::vector<uint32_t> ids(m);
    for (size_t i = 0; i < m; ++i) ids[i] = static_cast<uint32_t>(i);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m * sizeof(uint32_t)), ids.data(), GL_STATIC_DRAW);
    g_draw_ids_n = m;
}

// ---- the GPU data of a class -----------------------------------------------------------------

#if defined(__WIIU__)
// the GPU vertex, the frame's parts, draw commands and batches: mrp_moby_backend.inc (the backends' boundary)
using mrpm::Batch;
using mrpm::DrawCmd;
using mrpm::GpuVertex;
using mrpm::Key;
using mrpm::PartGpu;
#else
// One GPU vertex: a VU1 slot of a packet as the kick program sends it (its position, colour, UV are
// the slot's: the asset's kick ops never mix slots but for STQ's second Q factor, kept as q2).
// The slot's skinning record: bind position, normal angles, vertex colour, the VU0 matrix it is
// skinned with as <= 3 weighted joints (n 1: the joint's matrix itself; 2 / 3: the VU0 blend
// M[j0] w0 + M[j1] w1 (+ M[j2] w2), in that order).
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
#endif

// a slot's skinning record resolved through the VU0 matrix memory
struct SlotRec {
    int16_t pos[3] = {0, 0, 0};
    uint16_t normal = 0;
    uint8_t joint[3] = {0, 0, 0};
    uint8_t n = 0;  // 0: unresolved (a zero matrix)
    uint8_t weight[3] = {0, 0, 0};
    uint8_t rgba[4] = {0, 0, 0, 0};
};

// the texture of a prim, as a draw record word
struct PrimInfo {
    int bucket = -1;      // texture array (-1: the white 8 x 8 texture, or none found)
    uint32_t layer = 0;
    uint32_t word = 0;    // bit 0 white, 1..2 TFX, 3 TCC, 4..6 MXL, 7 LCM, 8..9 L, 10..21 K (raw 12 bits), 22..24 mips - 1
    uint32_t sampler = 0; // bit 0 MMAG linear, 1 MMIN linear, 2 wrap s repeat, 3 wrap t repeat
    int game_texture = -1;  // the texture's index in the game's moby texture tables (0x199a80 / 0x199e80)
    int local = -1;         // the class's local texture (0..15; the emissive surfaces' key)
    uint64_t tex1 = 0, clamp = 0, tex0 = 0;  // the registers it came from (the checks)
};

struct Run {
    uint32_t first_index = 0, count = 0;  // into the level's index buffer (absolute vertex indices)
    int prim = -1;                        // the packet's texture prim (-1: the one in force before the packet)
#if !defined(__WIIU__)  // (the Wii U: no fur yet)
    std::array<uint32_t, rac::fur::kLengthClasses> fur_first{}, fur_count{};  // its furred triangles again by length class, for the shells (fur.h; 0: none)
#endif
#if defined(__WIIU__)
    // (RAC1_WIIU_MOBY_CTX, build_ctx) its second form: mrpm::CtxDraw's first; its vertices' layer (-1: the texture in force before the class's
    // first switch, not known then)
    uint32_t ctx_first = 0;
    int32_t ctx_layer = -1;
#endif
};

struct PacketGpu {
    uint32_t first_vertex = 0, vertex_count = 0;
    std::vector<Run> runs;
    std::vector<PrimInfo> prims;
    std::vector<std::array<uint8_t, 2>> vslots;  // per vertex: (slot, q2 slot) (the shader check)
    bool tint_part = false;  // the sub-mesh colour applies (packet index in LOD >= class +0xa / +0xb)
    int last_prim = -1;      // the packet's last texture switch (the GS's TEX0 after it: the next packets' until they switch)
};

#if defined(__WIIU__)
using ClassAsset = std::shared_ptr<const mrp::MobyClass>;  // (the level's file itself: a class built from it copied it whole)
struct ClassGpu {
    ClassAsset asset;
    bool file_alone = false;  // (made from its file alone, nothing of the class in memory: the same whatever its header holds)
    size_t made = 0;          // (its vertices, of both forms: what is left of it in the level's when it is dropped)
#else
struct ClassGpu {
    std::unique_ptr<mrp::MobyClass> asset;
#endif
    std::vector<PacketGpu> packets;  // as the class's packet table (lod 2: empty)
    bool from_memory_prims = false;
    uint32_t vdata_ptr = 0;  // the class's first packet's vertex data in EE memory when built
#if defined(__WIIU__)
    int32_t ctx_mesh[2] = {-1, -1};  // (RAC1_WIIU_MOBY_CTX) its LODs' second form in Level::ctx_meshes (-1: none)
    // ((2026-12-26) RAC1_WIIU_MOBY_STEPS) what drawing a moby by a mesh's steps (mrpm::CtxStep) asks of its class: per LOD the packets the mesh is
    // made of, whether its steps are of packets with the sub-mesh colour (2), without (1) or both, whether one comes before its first texture,
    // the texture it leaves in force (null: the one before it); and the shadow mesh's packets, the texture they leave
    struct Steps {
        uint32_t first_packet = 0, packets = 0;  // (0 packets: not drawn so)
        uint8_t kinds = 0;
        bool before = false;
        const PrimInfo* leaves = nullptr;
    } ctx_steps[2];
    uint32_t shadow_packets = 0;
    const PrimInfo* shadow_leaves = nullptr;
    uint32_t pose_from = 0;  // (RAC1_WIIU_POSE_HERE) its mobys' matrices not made at their poses before this frame (PoseHere::frame): they were not drawn with them
#endif
};

// ---- level state -------------------------------------------------------------------------------

struct Bucket {
    uint32_t w = 0, h = 0, levels = 0;
    GLuint tex = 0;
    vk::GpuImage vk_tex{};
    std::vector<int> textures;  // the level texture of each layer
#if defined(__WIIU__)
    pack::Image packed;
    std::vector<std::shared_ptr<const skins::Texture>> skins;  // (a skins' array's: each layer's image, kept for bucket_texels)
#endif
};

struct Level {
    int id = -1;
    bool loaded = false;
    bool gl_loaded = false;
    bool vk_loaded = false;
    bool missing = false;  // (the level's assets not there: not looked for again every frame)
#if defined(__WIIU__)
    std::vector<std::shared_ptr<const texture_mods::Image>> rep;  // (the mods' replacements of `textures`, texture_mods.h; none: nullptr)
    bool alone = false;  // (being made ahead of its turn: without the import list's classes)
#endif
    std::vector<mrp::Texture> textures;
    std::vector<int> tex_bucket, tex_layer;
    std::vector<Bucket> buckets;
    // the skins' textures (skins.h): (skin slot << 32 | level texture) -> its bucket and layer, in buckets of their own after
    // the level's (made at the load for every skin found: a player's hero draws its skin's in place of the level's)
    std::unordered_map<uint64_t, std::pair<int, int>> skin_tex;
#if defined(__WIIU__)
    std::vector<std::pair<int, uint64_t>> skinned;  // (the textures some skin changes, with their hashes)
    uint64_t skin_slots = 0;                        // (the skins, a bit a slot, whose pictures are there: skins_catch_up)
#endif
#if defined(__WIIU__)
    std::vector<ClassAsset> armor;  // armor/<k>_<s>.mrpm (the hero's classes, matched by vertex data)
#else
    std::vector<std::unique_ptr<mrp::MobyClass>> armor;  // armor/<k>_<s>.mrpm (the hero's classes, matched by vertex data)
#endif
    std::vector<int> armor_k, armor_s;                   // their armor file k, class s
    size_t level_textures = 0;  // the level's moby textures (textures.mrpt); the armors' after them, 2 per file
    int armor_base = 0;
    int armor_file = -1;        // the armor file whose classes the hero has (the last matched)
    int build_armor_file = -1;  // the class being built's
#if defined(__WIIU__)
    std::map<int, ClassAsset> files;  // o_class -> asset
#else
    std::map<int, std::unique_ptr<mrp::MobyClass>> files;  // o_class -> asset (not yet on the GPU)
#endif
    // the free hoverboard's class (g_mrp_guest_class): its asset, its textures renumbered into this level's (after the
    // armors'), its GPU data built at its first draw (again after the level's vertex data is dropped)
    std::unique_ptr<mrp::MobyClass> guest;
    std::unique_ptr<ClassGpu> guest_gpu;
    int guest_key = -1;  // the g_mrp_guest_class loaded (or tried)
    // the import list's classes (mrp_moby_import: another level's, in a session): level * 10000 + class -> asset, their
    // textures renumbered into this level's (after the armors' and the guest's); the list's generation loaded
#if defined(__WIIU__)
    std::map<int, ClassAsset> imports;
#else
    std::map<int, std::unique_ptr<mrp::MobyClass>> imports;
#endif
    uint32_t imports_gen = 0;
    std::map<int, std::vector<mrp::Texture>> foreign;  // (the import list's levels' textures, read once while the level is loaded)
    size_t imports_orphaned = 0;  // (textures of imports removed since the load: their layers stay until the next full load)
    // the class header in EE memory and the moby's class id (+0xa6) -> GPU data (the weapons share one header, the class
    // table naming it under each weapon's id: the header alone named the last of them)
    std::unordered_map<uint64_t, std::unique_ptr<ClassGpu>> by_ptr;
    std::unordered_map<uint64_t, int> miss;  // (header, id) with no asset (counted once)
    std::vector<GpuVertex> verts;
    std::vector<uint32_t> indices;
#if defined(__WIIU__)
    // (RAC1_WIIU_MOBY_CTX, mrp_moby_backend.inc) the classes' second form; the normal table its vertices' normals were made from
    std::vector<mrpm::CtxVertex> ctx_verts;
    std::vector<uint16_t> ctx_indices;
    std::vector<mrpm::CtxMat> ctx_mats;
    std::vector<mrpm::CtxMesh> ctx_meshes;
    std::vector<mrpm::CtxQ2> ctx_q2s;
    std::vector<uint8_t> ctx_order;  // (mrpm::CtxMesh::first_order)
    std::vector<mrpm::CtxStep> ctx_steps;
    std::vector<mrpm::CtxLook> ctx_looks;
    std::unordered_map<uint64_t, uint32_t> ctx_look_of;  // (ctx_look's)
    std::array<float, 0x200> ctx_normals{};
    // ((2026-12-27) RAC1_WIIU_MOBY_AHEAD, classes_ahead) the class table's entries (header, o_class) still to be looked at; whether the level's
    // load has had its turn; the vertices of the classes dropped since the arrays were last emptied, and how many times they were
    std::vector<std::pair<uint32_t, int>> ahead;
    size_t ahead_at = 0;
    bool ahead_whole = false;
    size_t dead = 0;
    uint64_t emptied = 0;
#endif
    std::vector<std::array<int8_t, 4>> fur;  // per vertex: its hair (rac::fur::pack), empty without a furred class
    GLuint fur_vbo = 0;
    bool dirty = false;
    bool vk_dirty = false;
    uint64_t table_hash = 0;
    GLuint vao = 0, vbo = 0, ibo = 0;
    size_t vbo_cap = 0, ibo_cap = 0;
    vk::GpuBuffer vk_vbo{};
    vk::GpuBuffer vk_ibo{};
    vk::GpuBuffer vk_fur{};
};
Level g_level;
#if defined(__WIIU__)
uint32_t g_class_drops = 0;  // (the classes dropped: an MrpMobyShort names its own)
uint64_t g_level_loads = 0;  // (load_level's count: the backends' LevelView::loads)
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
uint64_t g_native_epoch = 0;     // how many times the classes were resolved again (native/world_adapter.h, Mobys::epoch)
bool g_native_scene = false;     // the scene's mobys are the engine's: here only its shadows and the batches of another view
#endif

// ---- statistics (reported at the end) ----
struct Stats {
    uint64_t classes = 0, packets = 0, vertices = 0, triangles = 0, mixed_ops = 0, startq_ops = 0, q2_vertices = 0;
    uint64_t unresolved_matrix = 0, nested_blend = 0, misaligned = 0, prev_texture_runs = 0;
    uint64_t tri_check_packets = 0, tri_check_bad = 0;  // the load's triangles against mrp::kick_triangles
    uint64_t prims_asset = 0, prims_memory = 0, prims_white = 0, prims_missing = 0, prims_mismatch = 0, mxl_over_mips = 0;
    uint64_t frames = 0, mobys = 0, parts = 0, draws = 0, gl_calls = 0, no_asset_mobys = 0, shadow_parts = 0, part_mismatch = 0, cc_mobys = 0, cc_bad = 0;
    // shader check (transform feedback against skin_packet / vu1_vertex)
    uint64_t chk_parts = 0, chk_vertices = 0, chk_pos_exact = 0, chk_pos_1 = 0, chk_pos_bad = 0, chk_col_exact = 0, chk_col_1 = 0, chk_col_bad = 0;
    uint64_t chk_stq_bad = 0, chk_xy_exact = 0, chk_xy_1 = 0, chk_xy_bad = 0, chk_z_bad = 0, chk_tint = 0, chk_fog = 0, chk_fog_bad = 0, chk_fog_clip = 0;
    uint64_t chk_chain_slots = 0, chk_chain_pos = 0, chk_chain_col = 0, chk_chain_missing = 0;  // the reference against the frame's chain
    // the faithful pass's GS triangles against the kick program (RAC1_MRP_DIFF + RAC1_MRP_CHECK)
    uint64_t gs_frames = 0, gs_frames_unmatched = 0, gs_parts = 0, gs_clip_parts = 0, gs_parts_count_differ = 0, gs_parts_differ = 0, gs_tris_ref = 0, gs_tris_faithful = 0,
             gs_tris_differ = 0;
    uint64_t kick_tex = 0, kick_tex_bad = 0, kick_tex_stale = 0;  // the same against the faithful triangles' own texture images (at their kick)
    uint64_t kick_tex_level[4] = {};
    uint64_t gs_fogcol_tris = 0, gs_fogcol_bad = 0;  // the faithful triangles' FOGCOL against the register the MRP reads at its draw
    uint64_t gs_fog_verts = 0, gs_fog_bad = 0;  // the faithful GS triangles' F bytes (XYZF2) against the kick program's
    uint64_t clip_tris = 0, clip_tris_matched = 0, clip_tris_differ = 0;  // the clipping program's triangles kept whole
    uint64_t state_tris = 0, state_differ = 0;  // the faithful triangles' GS state (PRIM, TEST, ALPHA) against the MRP's
    uint64_t reg_tris = 0, reg_differ = 0;      // their texture registers (TEX1, CLAMP, TEX0 but the addresses)
    // image diff
    uint64_t diff_frames = 0, px_a = 0, px_b = 0, px_both = 0, px_only_a = 0, px_only_b = 0, px_diff8 = 0, px_sum_abs = 0;
    // world-mode transform sanity (the rows' world matrix against the moby's own transform)
    double world_err_max = 0;
    // profile
    double prof_build_ms = 0, prof_draw_ms = 0;
    int prof_frames = 0;
};
Stats g_st;

std::string asset_root() {
    const char* r = std::getenv("RAC1_MRP_DIR");
    return r != nullptr ? r : io::asset_path("generated/mrp/moby");
}

// the assets' level: the level 0x15ed84 names, or the boot module's title level while the boot runs
// (while the loading screen shows, its own scene: the flight's assets)
int moby_level_id() { return level_exit_loading_screen() ? mrpw::kFlightLevel : boot_active() ? mrpw::kTitleLevel : lw(0x0015ed84); }

// ---- class conversion ----------------------------------------------------------------------------

// orig: (host) one VU0 matrix of the VU0's data memory as the skinning leaves it: a joint (n 1) or
// a blend of joints (n 2 / 3), stored at a quadword address, row r at address + r
struct Vu0Mat {
    uint8_t n = 0, joint[3] = {}, weight[3] = {};
    int origin = -1;  // the store (rows of one store belong together)
    int8_t row = -1;
};

// orig: (host) the slots of every packet of one LOD resolved: each record's matrix as the VU0
// program reads it (the stores before the reads, the blends), the duplicates through the vertex cache
void resolve_lod(const mrp::MobyClass& c, int lod, std::vector<std::vector<SlotRec>>& out) {
    std::array<Vu0Mat, 256> mem{};
    int store_id = 0;
    std::array<SlotRec, 512> cache{};
    auto store = [&](uint8_t at, const Vu0Mat& m) {
        ++store_id;
        for (int r = 0; r < 4; ++r) {
            Vu0Mat& x = mem[static_cast<uint8_t>(at + r)];
            x = m;
            x.origin = store_id;
            x.row = static_cast<int8_t>(r);
        }
    };
    auto read = [&](uint8_t at, Vu0Mat& m) {
        const Vu0Mat& x = mem[at];
        bool ok = x.n != 0 && x.row == 0;
        for (int r = 1; r < 4 && ok; ++r) ok = mem[static_cast<uint8_t>(at + r)].origin == x.origin && mem[static_cast<uint8_t>(at + r)].row == r;
        if (!ok) {
            if (x.n == 0) ++g_st.unresolved_matrix;
            else ++g_st.misaligned;
            m = Vu0Mat{};
            return false;
        }
        m = x;
        return true;
    };
    for (size_t pi = 0; pi < c.packets.size(); ++pi) {
        const mrp::Packet& p = c.packets[pi];
        if (p.lod != lod) continue;
        std::vector<SlotRec>& slots = out[pi];
        slots.assign(p.n_slots, SlotRec{});
        for (const auto& mt : p.matrix_transfers) {
            Vu0Mat j;
            j.n = 1;
            j.joint[0] = mt[0];
            store(mt[1], j);
        }
        for (size_t v = 0; v < p.vertices.size(); ++v) {
            const mrp::SkinVertex& sv = p.vertices[v];
            SlotRec r;
            for (int l = 0; l < 3; ++l) r.pos[l] = sv.pos[l];
            r.normal = static_cast<uint16_t>(sv.normal[0] | (sv.normal[1] << 8));
            std::memcpy(r.rgba, sv.rgba, 4);
            if (sv.kind == mrp::VertexKind::Single || sv.kind == mrp::VertexKind::TwoWay) {
                Vu0Mat j;
                j.n = 1;
                j.joint[0] = sv.joint;
                store(sv.store, j);
            }
            if (sv.kind == mrp::VertexKind::Single) {
                Vu0Mat m;
                if (read(sv.src[0], m)) {
                    r.n = m.n;
                    std::memcpy(r.joint, m.joint, 3);
                    std::memcpy(r.weight, m.weight, 3);
                }
            } else {
                const int nw = sv.kind == mrp::VertexKind::TwoWay ? 2 : 3;
                Vu0Mat blend;
                blend.n = static_cast<uint8_t>(nw);
                bool ok = true;
                for (int k = 0; k < nw; ++k) {
                    Vu0Mat m;
                    if (!read(sv.src[k], m)) {
                        ok = false;
                        continue;
                    }
                    if (m.n != 1) {  // a blend of a blend: not met in the shipped data (counted)
                        ++g_st.nested_blend;
                        ok = false;
                    }
                    blend.joint[k] = m.joint[0];
                    blend.weight[k] = sv.weight[k];
                }
                if (!ok) blend.n = 0;
                r.n = blend.n;
                std::memcpy(r.joint, blend.joint, 3);
                std::memcpy(r.weight, blend.weight, 3);
                if (blend.n != 0) store(sv.blend_store, blend);
                else {  // an unresolved blend stored as such: what reads it is unresolved too
                    Vu0Mat z;
                    store(sv.blend_store, z);
                }
            }
            if (v < slots.size()) slots[v] = r;
            cache[sv.cache_index & 0x1ff] = r;
        }
        for (size_t d = 0; d < p.duplicates.size(); ++d) {
            const size_t s = p.vertices.size() + d;
            if (s >= slots.size()) break;
            slots[s] = cache[p.duplicates[d] & 0x1ff];
        }
    }
}

// orig: (host) a texture prim's GS fields and its level texture (the asset's registers, or the class's
// prims as the level load rebuilt them in EE memory when the asset could not build them)
PrimInfo prim_info(const mrp::TexturePrim& t, uint32_t mem_prim, bool& from_memory) {
    PrimInfo pi;
    pi.local = t.local_texture;
    uint64_t tex1 = 0, clamp = 0, tex0 = 0;
    int texture = -1;
    bool known = t.gs_known;
    if (known) {
        tex1 = t.gs[0];
        clamp = t.gs[1];
        tex0 = t.gs[2];
        texture = t.texture;
        pi.game_texture = texture;
        ++g_st.prims_asset;
    } else if (mem_prim != 0) {  // the class in memory: the prim's 4 qwords TEX1, CLAMP, TEX0, MIPTBP1 (0x2400f0's order)
        auto q64 = [mem_prim](uint32_t q) { return static_cast<uint64_t>(lwu(mem_prim + 16 * q)) | (static_cast<uint64_t>(lwu(mem_prim + 16 * q + 4)) << 32); };
        tex1 = q64(0);
        clamp = q64(1);
        tex0 = q64(2);
        texture = t.texture == -1 ? -1 : static_cast<int>((clamp >> 24) & 0xff);  // (0x2400f0: CLAMP = c | d << 2 | ti << 24)
        if (t.texture < -1) texture = -2;
        pi.game_texture = texture;
        // a texture past the level's: the armor's two (0x23fa00 appends them to the level's textures: 0x199a80[n], [n + 1])
        // (the armor file: the one whose first class - its own mesh, unique per file - the hero's classes matched by
        // their vertex data; the second class and its texture are the same in the files)
        const int level_n = static_cast<int>(g_level.level_textures);
        if (texture >= level_n && texture < level_n + 2 && g_level.build_armor_file >= 0) texture = g_level.armor_base + g_level.build_armor_file * 2 + (texture - level_n);
        from_memory = true;
        known = true;
        ++g_st.prims_memory;
    }
    if (!known) {
        ++g_st.prims_missing;
        pi.word = 1;  // white
        return pi;
    }
    pi.tex1 = tex1;
    pi.clamp = clamp;
    pi.tex0 = tex0;
    const uint32_t tfx = gs::field(tex0, 35, 2), tcc = gs::field(tex0, 34, 1);
    const uint32_t mxl = std::min(gs::field(tex1, 2, 3), 3u), lcm = gs::field(tex1, 0, 1), l = gs::field(tex1, 19, 2), k = gs::field(tex1, 32, 12);
    pi.word = (tfx << 1) | (tcc << 3) | (mxl << 4) | (lcm << 7) | (l << 8) | (k << 10);
    pi.sampler = (gs::field(tex1, 5, 1) != 0 ? 1u : 0u) | (gs::field(tex1, 6, 3) >= 4 ? 2u : 0u) | (gs::field(clamp, 0, 2) == 0 ? 4u : 0u) |
                 (gs::field(clamp, 2, 2) == 0 ? 8u : 0u);
    if (texture == -1) {  // TEX0 0x...7ffb: the 8 x 8 texture of 0x80808080 the boot uploads at block 0x3ffb (boot_start.cpp)
        pi.word |= 1;
        ++g_st.prims_white;
        return pi;
    }
    if (texture < 0 || static_cast<size_t>(texture) >= g_level.tex_bucket.size() || g_level.tex_bucket[static_cast<size_t>(texture)] < 0) {
        ++g_st.prims_missing;
        if (g_env_debug) {
            std::printf("[mrp] prim without a texture: asset texture %d local %d known %d, memory prim %08x tex1 %016llx clamp %016llx tex0 %016llx regs", t.texture, t.local_texture,
                        t.gs_known ? 1 : 0, mem_prim, static_cast<unsigned long long>(tex1), static_cast<unsigned long long>(clamp), static_cast<unsigned long long>(tex0));
            for (uint32_t q = 0; q < 4 && mem_prim != 0; ++q) std::printf(" %08x%08x:%02x", lwu(mem_prim + 16 * q + 4), lwu(mem_prim + 16 * q), lbu(mem_prim + 16 * q + 8));
            std::printf(" (asset regs %02x %02x %02x %02x)\n", t.reg[0], t.reg[1], t.reg[2], t.reg[3]);
        }
        pi.word |= 1;
        return pi;
    }
    pi.bucket = g_level.tex_bucket[static_cast<size_t>(texture)];
    pi.layer = static_cast<uint32_t>(g_level.tex_layer[static_cast<size_t>(texture)]);
    const uint32_t nm = static_cast<uint32_t>(std::max<size_t>(1, g_level.textures[static_cast<size_t>(texture)].mips.size()));
    if (mxl + 1 > nm) ++g_st.mxl_over_mips;
    // the levels the GS may sample: at most TEX1's MXL + 1 (a texture without mips (MXL 0) has no
    // level 1 in the asset either: the bytes after its image are another texture's - Clank's head on Novalis)
#if defined(__WIIU__)
    // The full-detail sampler may use the replacement's own chain. GS mode
    // still clamps to TEX1. Shared skin draws clamp to their own GX2 view.
    if (const auto& b = g_level.buckets[pi.bucket]; b.packed) {
        pi.word |= (b.levels - 1) << 22;
        return pi;
    }
#endif
    pi.word |= (std::min(std::min(nm, mxl + 1), 4u) - 1) << 22;
    return pi;
}

#if !defined(__WIIU__)  // (the Wii U: no fur yet)
// orig: (none) — enhancement: the class's hair (fur.h): each vertex's from the class's groom, and the triangles with some
// listed again after the class's own, a run each. Nothing without a groom
void build_fur(const mrp::MobyClass& c, ClassGpu& cg) {
    const rac::fur::Groom* groom = fur::groom_of(c.o_class);
    if (groom == nullptr) return;
    Level& L = g_level;
    L.fur.resize(L.verts.size());
    std::array<size_t, rac::fur::kLengthClasses> tris{};
    int local = -1;  // (the texture in force, from packet to packet)
    for (size_t pi = 0; pi < c.packets.size(); ++pi) {
        if (c.packets[pi].lod != 0) continue;
        PacketGpu& pg = cg.packets[pi];
        for (Run& run : pg.runs) {
            if (run.prim >= 0 && static_cast<size_t>(run.prim) < pg.prims.size()) local = pg.prims[static_cast<size_t>(run.prim)].local;
            std::array<std::vector<uint32_t>, rac::fur::kLengthClasses> by_length;
            for (uint32_t i = run.first_index; i + 2 < run.first_index + run.count; i += 3) {
                const std::array<uint32_t, 3> t = {L.indices[i], L.indices[i + 1], L.indices[i + 2]};
                int longest = 0;
                for (const uint32_t v : t) {
                    const GpuVertex& g = L.verts[v];
                    const uint32_t a = OV(0x00166080) + 8 * (g.normal & 0xffu), e = OV(0x00166080) + 8 * (g.normal >> 8);  // (the normal table)
                    const rac::fur::Vec3 n = {lwc1(a) * lwc1(e), lwc1(a + 4) * lwc1(e), lwc1(e + 4)};
                    const rac::fur::Hair h = groom->at({static_cast<float>(g.pos[0]), static_cast<float>(g.pos[1]), static_cast<float>(g.pos[2])}, n, local,
                                                       static_cast<float>(g.uv[0]) / 4096.0f, static_cast<float>(g.uv[1]) / 4096.0f);
                    L.fur[v] = rac::fur::pack(h, groom->max_length());
                    longest = std::max<int>(longest, L.fur[v][3]);
                }
                if (longest > 0) {
                    std::vector<uint32_t>& to = by_length[static_cast<size_t>(rac::fur::length_class(static_cast<float>(longest) / 127.0f))];
                    to.insert(to.end(), t.begin(), t.end());
                }
            }
            for (size_t k = 0; k < by_length.size(); ++k) {
                run.fur_first[k] = static_cast<uint32_t>(L.indices.size());
                run.fur_count[k] = static_cast<uint32_t>(by_length[k].size());
                L.indices.insert(L.indices.end(), by_length[k].begin(), by_length[k].end());
                tris[k] += by_length[k].size() / 3;
            }
        }
        if (pg.last_prim >= 0 && static_cast<size_t>(pg.last_prim) < pg.prims.size()) local = pg.prims[static_cast<size_t>(pg.last_prim)].local;
    }
    std::printf("[fur] class %d: furred triangles by length %zu %zu %zu %zu\n", c.o_class, tris[0], tris[1], tris[2], tris[3]);
}
#endif
#if defined(__WIIU__)
// orig: (host) mrp_moby.vert's normal of a vertex (its two angles' entries of the table), under the caller's float rules
__attribute__((noinline)) void ctx_normal(const float* table, uint16_t angles, float* n) {
    const float *a = table + 2 * (angles & 0xffu), *e = table + 2 * (angles >> 8);
    n[0] = a[0] * e[0];
    n[1] = a[1] * e[0];
    n[2] = e[1];
}

// orig: (host) (RAC1_WIIU_MOBY_STEPS) the place of a texture in Level::ctx_looks: `own` its layer is the vertices'
uint32_t ctx_look(Level& L, const PrimInfo& t, bool own) {
    mrpm::CtxLook x;
    x.word = t.word;
    x.bucket = static_cast<int16_t>(t.bucket);
    x.layer = own ? int16_t{-1} : static_cast<int16_t>(t.layer);
    x.sampler = t.sampler & 15u;
    const uint64_t key = static_cast<uint64_t>(x.word) | static_cast<uint64_t>(static_cast<uint32_t>(x.bucket + 1) & 0xfffu) << 32 |
                         static_cast<uint64_t>(static_cast<uint32_t>(x.layer + 1) & 0xfffu) << 44 | static_cast<uint64_t>(x.sampler) << 56;
    const auto [it, made] = L.ctx_look_of.try_emplace(key, static_cast<uint32_t>(L.ctx_looks.size()));
    if (made) L.ctx_looks.push_back(x);
    return it->second;
}

// orig: (host) ((2026-12-26, the GPU's vertices) RAC1_WIIU_MOBY_CTX) the class's second form (mrp_moby_backend.inc), made from its first: a
// mesh per LOD, its runs' triangles in their order. The texture in force goes from packet to packet as the draws have it when they follow
// one another; the frame's own is compared with it at the draw (build_frame)
void build_ctx(const mrp::MobyClass& c, ClassGpu& cg) {
    if (!mrpm::mobys_ctx_on()) return;
    Level& L = g_level;
    std::array<float, 0x200> table;
    for (uint32_t i = 0; i < 0x200; ++i) table[i] = lwc1(OV(0x00166080) + 4 * i);  // (the overlay's normal table)
    if (L.ctx_verts.empty()) L.ctx_normals = table;
    else if (std::memcmp(L.ctx_normals.data(), table.data(), sizeof table) != 0) return;  // (another table than the level's other classes': the first form)
    const mrpm::GpuFloats rules;
    for (int lod = 0; lod < 2; ++lod) {
        size_t most = 0;  // (its triangles' corners)
        for (size_t pi = 0; pi < c.packets.size(); ++pi)
            if (c.packets[pi].lod == lod)
                for (const Run& run : cg.packets[pi].runs) most += run.count;
        if (most == 0) continue;
        mrpm::CtxMesh mesh;
        mesh.first_vertex = static_cast<uint32_t>(L.ctx_verts.size());
        mesh.first_mat = static_cast<uint32_t>(L.ctx_mats.size());
        mesh.first_q2 = static_cast<uint32_t>(L.ctx_q2s.size());
        const size_t i0 = L.ctx_indices.size();
        // the same vertex once, whatever packet it comes from: a table of the mesh's vertices by their 32 bytes (0 free, else its place + 1)
        size_t slots = 64;
        while (slots < 2 * most) slots *= 2;
        std::vector<uint32_t> place(slots, 0u);
        // (... a corner's vertex of the first form met again in the same texture: the answer kept, the layer + 1 above its 16 bits)
        const uint32_t v0 = cg.packets[0].first_vertex;
        std::vector<uint32_t> known(L.verts.size() - v0, 0u);
        std::unordered_map<uint64_t, uint32_t> mat_of, q2_of;
        auto matrix_of = [&](uint8_t n, const uint8_t* joint, const uint8_t* weight) {
            uint64_t mk = n;
            for (uint32_t k = 0; k < n && k < 3; ++k) mk |= static_cast<uint64_t>(joint[k]) << (8 + 8 * k) | static_cast<uint64_t>(n > 1 ? weight[k] : 0) << (32 + 8 * k);
            const auto [m, made] = mat_of.try_emplace(mk, static_cast<uint32_t>(L.ctx_mats.size()) - mesh.first_mat);
            if (made) {
                mrpm::CtxMat x{};
                x.n = n;
                for (uint32_t k = 0; k < n && k < 3; ++k) {
                    x.joint[k] = joint[k];
                    x.weight[k] = n > 1 ? static_cast<float>(weight[k]) * (1.0f / 256.0f) : 0.0f;
                }
                L.ctx_mats.push_back(x);
            }
            return m->second;
        };
        auto vertex_of = [&](const GpuVertex& g, int layer) {
            const uint32_t mat = matrix_of(g.n, g.joint, g.weight);
            uint32_t q2 = 0;  // (until the mesh is whole: 0 none, else its place in the mesh's list + 1)
            if ((g.flags & 1u) != 0) {
                const uint32_t m2 = matrix_of(g.q2n, g.q2joint, g.q2weight);
                uint64_t qk = static_cast<uint64_t>(m2) << 48;
                for (int k = 0; k < 3; ++k) qk |= static_cast<uint64_t>(static_cast<uint16_t>(g.q2pos[k])) << (16 * k);
                const auto [at, made] = q2_of.try_emplace(qk, static_cast<uint32_t>(L.ctx_q2s.size()) - mesh.first_q2);
                if (made) L.ctx_q2s.push_back({{static_cast<float>(g.q2pos[0]), static_cast<float>(g.q2pos[1]), static_cast<float>(g.q2pos[2])}, m2});
                q2 = at->second + 1;
            }
            mrpm::CtxVertex v{};
            std::memcpy(v.pos, g.pos, sizeof v.pos);
            v.layer = static_cast<int16_t>(layer);
            std::memcpy(v.rgba, g.rgba, sizeof v.rgba);
            std::memcpy(v.uv, g.uv, sizeof v.uv);
            ctx_normal(table.data(), g.normal, v.n);
            v.q2 = static_cast<uint16_t>(q2);
            v.row = static_cast<uint16_t>(3 * mat);
            uint32_t w[8];
            std::memcpy(w, &v, sizeof w);
            uint32_t h = 2166136261u;
            for (const uint32_t x : w) h = (h ^ x) * 16777619u, h ^= h >> 15;
            for (size_t at = h & (slots - 1);; at = (at + 1) & (slots - 1)) {
                if (place[at] == 0) {
                    L.ctx_verts.push_back(v);
                    place[at] = static_cast<uint32_t>(L.ctx_verts.size()) - mesh.first_vertex;
                    return place[at] - 1;
                }
                if (std::memcmp(&L.ctx_verts[mesh.first_vertex + place[at] - 1], &v, sizeof v) == 0) return place[at] - 1;
            }
        };
        int layer = -1;  // (the texture in force's)
        for (size_t pi = 0; pi < c.packets.size(); ++pi) {
            if (c.packets[pi].lod != lod) continue;
            PacketGpu& pg = cg.packets[pi];
            for (Run& run : pg.runs) {
                if (run.prim >= 0 && static_cast<size_t>(run.prim) < pg.prims.size()) layer = static_cast<int>(pg.prims[static_cast<size_t>(run.prim)].layer);
                run.ctx_layer = layer;
                run.ctx_first = static_cast<uint32_t>(L.ctx_indices.size());
                for (uint32_t i = run.first_index; i < run.first_index + run.count; ++i) {
                    const uint32_t v = L.indices[i], in = static_cast<uint32_t>(std::max(layer, 0) + 1) << 16;
                    uint32_t& was = known[v - v0];
                    if ((was & 0xffff0000u) != in) was = in | (vertex_of(L.verts[v], std::max(layer, 0)) & 0xffffu);
                    L.ctx_indices.push_back(static_cast<uint16_t>(was));
                }
            }
            if (pg.last_prim >= 0 && static_cast<size_t>(pg.last_prim) < pg.prims.size()) layer = static_cast<int>(pg.prims[static_cast<size_t>(pg.last_prim)].layer);
        }
        mesh.vertices = static_cast<uint32_t>(L.ctx_verts.size()) - mesh.first_vertex;
        mesh.mats = static_cast<uint32_t>(L.ctx_mats.size()) - mesh.first_mat;
        mesh.q2s = static_cast<uint32_t>(L.ctx_q2s.size()) - mesh.first_q2;
        if (mesh.vertices > 0xfff0u || mesh.rows() > mrpm::kCtxRows) {  // (past the small indices, or mrp_moby_ctx.vert's M)
            std::printf("[mrp] class %d, LOD %d: %u vertices, %u matrices: drawn in the first form\n", c.o_class, lod, mesh.vertices, mesh.mats);
            L.ctx_verts.resize(mesh.first_vertex);
            L.ctx_mats.resize(mesh.first_mat);
            L.ctx_q2s.resize(mesh.first_q2);
            L.ctx_indices.resize(i0);
            continue;
        }
        // the matrices in the order the frames make them (mrpm::CtxMesh): one joint's, then two's, then three's, each kind by its joints
        std::vector<uint32_t> order(mesh.mats), place_of(mesh.mats);
        std::iota(order.begin(), order.end(), 0u);
        const mrpm::CtxMat* const mm = L.ctx_mats.data() + mesh.first_mat;
        const auto rank = [&](uint32_t k) {
            const mrpm::CtxMat& x = mm[k];
            return static_cast<uint32_t>(std::max<uint32_t>(x.n, 1u)) << 24 | static_cast<uint32_t>(x.joint[0]) << 16 | static_cast<uint32_t>(x.joint[1]) << 8 | x.joint[2];
        };
        std::stable_sort(order.begin(), order.end(), [&](uint32_t i, uint32_t j) { return rank(i) < rank(j); });
        std::vector<mrpm::CtxMat> sorted(mesh.mats);
        for (uint32_t k = 0; k < mesh.mats; ++k) {
            const mrpm::CtxMat& x = sorted[k] = mm[order[k]];
            place_of[order[k]] = k;
            mesh.ones += x.n < 2 ? 1u : 0u;
            mesh.twos += x.n == 2 ? 1u : 0u;
        }
        std::copy(sorted.begin(), sorted.end(), L.ctx_mats.begin() + mesh.first_mat);
        {  // (RAC1_WIIU_POSE_HERE: the joints in the order a pose's block has them)
            std::array<bool, 256> have{};
            mesh.first_order = static_cast<uint32_t>(L.ctx_order.size());
            for (uint32_t k = 0; k < mesh.ones; ++k) {
                const uint8_t j = sorted[k].n != 0 ? sorted[k].joint[0] : uint8_t{0xff};
                have[j] = true;
                L.ctx_order.push_back(j);
            }
            for (uint32_t k = mesh.ones; k < mesh.mats; ++k)
                for (uint32_t q = 0; q < sorted[k].n && q < 3; ++q)
                    if (!std::exchange(have[sorted[k].joint[q]], true)) {
                        L.ctx_order.push_back(sorted[k].joint[q]);
                        ++mesh.rests;
                    }
        }
        for (uint32_t i = 0; i < mesh.vertices; ++i) {
            mrpm::CtxVertex& v = L.ctx_verts[mesh.first_vertex + i];
            v.row = static_cast<uint16_t>(3 * place_of[v.row / 3]);
            v.q2 = static_cast<uint16_t>(3 * mesh.mats + (v.q2 != 0 ? v.q2 - 1u : mesh.q2s));
        }
        for (uint32_t i = 0; i < mesh.q2s; ++i) {
            uint32_t& mat = L.ctx_q2s[mesh.first_q2 + i].mat;
            mat = place_of[mat];
        }
        // what the mesh is drawn with (mrpm::CtxStep), the texture in force going from packet to packet as build_frame's does
        ClassGpu::Steps use;
        const PrimInfo* in_force = nullptr;
        bool whole = true;  // (its packets one after another in the table)
        mesh.first_step = static_cast<uint32_t>(L.ctx_steps.size());
        for (size_t pi = 0; pi < c.packets.size(); ++pi) {
            if (c.packets[pi].lod != lod) continue;
            const PacketGpu& pg = cg.packets[pi];
            if (use.packets == 0) use.first_packet = static_cast<uint32_t>(pi);
            whole = whole && pi == use.first_packet + use.packets;
            ++use.packets;
            for (const Run& run : pg.runs) {
                const PrimInfo* const t = run.prim >= 0 && static_cast<size_t>(run.prim) < pg.prims.size() ? &pg.prims[static_cast<size_t>(run.prim)] : in_force;
                mrpm::CtxStep x;
                x.first = run.ctx_first;
                x.count = run.count;
                x.sub = pg.tint_part ? 1 : 0;
                x.before = t == nullptr ? 1 : 0;
                if (t != nullptr) x.look = static_cast<uint16_t>(ctx_look(L, *t, run.ctx_layer >= 0 && static_cast<uint32_t>(run.ctx_layer) == t->layer));
                use.kinds |= x.sub != 0 ? 2 : 1;
                use.before = use.before || x.before != 0;
                mrpm::CtxStep* const was = L.ctx_steps.size() > mesh.first_step ? &L.ctx_steps.back() : nullptr;
                if (was != nullptr && was->first + was->count == x.first && was->look == x.look && was->sub == x.sub && was->before == x.before) was->count += x.count;
                else L.ctx_steps.push_back(x);
            }
            if (pg.last_prim >= 0 && static_cast<size_t>(pg.last_prim) < pg.prims.size()) in_force = &pg.prims[static_cast<size_t>(pg.last_prim)];
        }
        use.leaves = in_force;
        mesh.steps = static_cast<uint32_t>(L.ctx_steps.size()) - mesh.first_step;
        if (!whole || mesh.steps == 0) {
            L.ctx_steps.resize(mesh.first_step);
            mesh.steps = 0;
            use = {};
        }
        cg.ctx_steps[lod] = use;
        cg.ctx_mesh[lod] = static_cast<int32_t>(L.ctx_meshes.size());
        L.ctx_meshes.push_back(mesh);
    }
    for (size_t pi = 0; pi < c.packets.size(); ++pi) {  // (the shadow mesh: not drawn, its texture switches are the GS's)
        if (c.packets[pi].lod != 2) continue;
        const PacketGpu& pg = cg.packets[pi];
        ++cg.shadow_packets;
        if (pg.last_prim >= 0 && static_cast<size_t>(pg.last_prim) < pg.prims.size()) cg.shadow_leaves = &pg.prims[static_cast<size_t>(pg.last_prim)];
    }
}
#endif

#if defined(__WIIU__)
// a packet's vertices by (slot | q2 slot << 8), as build_class asks for them (a std::map a packet was a fifth of a class's time)
struct VertexMap {
    struct Entry {
        uint16_t first;
        uint32_t second;
    };
    std::array<Entry, 256> plain;  // (no second Q: by the slot; first 0xffff: none)
    std::vector<Entry> more;
    VertexMap() { plain.fill({0xffff, 0}); }
    Entry* end() { return nullptr; }
    Entry* find(uint16_t key) {
        if (key < 256) return plain[key].first == key ? &plain[key] : nullptr;
        for (Entry& e : more)
            if (e.first == key) return &e;
        return nullptr;
    }
    uint32_t& operator[](uint16_t key) {
        if (key < 256) return plain[key].first = key, plain[key].second;
        if (Entry* const e = find(key)) return e->second;
        return more.push_back({key, 0}), more.back().second;
    }
};

// orig: (host) the class converted to GPU vertices / triangle runs (appended to the level's buffers)
std::unique_ptr<ClassGpu> build_class(ClassAsset asset, uint32_t class_ptr) {
    const size_t made0 = g_level.verts.size() + g_level.ctx_verts.size();
#else
// orig: (host) the class converted to GPU vertices / triangle runs (appended to the level's buffers)
std::unique_ptr<ClassGpu> build_class(std::unique_ptr<mrp::MobyClass> asset, uint32_t class_ptr) {
#endif
    auto cg = std::make_unique<ClassGpu>();
    const mrp::MobyClass& c = *asset;
    cg->packets.resize(c.packets.size());
    std::vector<std::vector<SlotRec>> slots(c.packets.size());
    resolve_lod(c, 0, slots);
    resolve_lod(c, 1, slots);
    const uint32_t ptab = class_ptr != 0 ? lwu(class_ptr) : 0;
    for (size_t pi = 0; pi < c.packets.size(); ++pi) {
        const mrp::Packet& p = c.packets[pi];
        PacketGpu& pg = cg->packets[pi];
        if (p.lod == 2) {  // the shadow mesh: not drawn by this renderer (out of scope); its texture switches still
                           // change the GS's TEX0 the next packets drawn may start with (its last prim: no kick program traced)
            const uint32_t vif = ptab != 0 ? lwu(ptab + static_cast<uint32_t>(pi) * 0x10) : 0;
            for (size_t k = 0; k < p.textures.size(); ++k) {
                bool fm = false;
                pg.prims.push_back(prim_info(p.textures[k], vif != 0 && vif < ee_game_ram_end() ? vif + p.vif_tex_off + static_cast<uint32_t>(k) * 0x40 : 0, fm));
            }
            pg.last_prim = static_cast<int>(p.textures.size()) - 1;
            continue;
        }
        ++g_st.packets;
        pg.tint_part = c.tint_first[p.lod] != 0xff && p.index_in_lod >= c.tint_first[p.lod];
        const uint32_t vif = ptab != 0 ? lwu(ptab + static_cast<uint32_t>(pi) * 0x10) : 0;
        for (size_t k = 0; k < p.textures.size(); ++k) {
            const uint32_t mem_prim = vif != 0 && vif < ee_game_ram_end() ? vif + p.vif_tex_off + static_cast<uint32_t>(k) * 0x40 : 0;
            bool fm = false;
            PrimInfo info = prim_info(p.textures[k], mem_prim, fm);
            if (fm) cg->from_memory_prims = true;
            if (g_env_debug && info.game_texture >= static_cast<int>(g_level.level_textures))
                std::printf("[mrp] class %d packet %zu prim %zu: texture %d (past the level's %zu: the armor's, file %d) -> array %d layer %u\n", c.o_class, pi, k, info.game_texture,
                            g_level.level_textures, g_level.build_armor_file, info.bucket, info.layer);
            if (p.textures[k].gs_known && mem_prim != 0 && p.textures[k].texture >= 0)  // the asset's texture against the class in memory (CLAMP >> 24)
                for (uint32_t q = 0; q < 4; ++q)
                    if (lbu(mem_prim + 16 * q + 8) == 0x08 && static_cast<int>((lwu(mem_prim + 16 * q) >> 24) & 0xff) != p.textures[k].texture) ++g_st.prims_mismatch;
            pg.prims.push_back(info);
        }
        const std::vector<SlotRec>& sr = slots[pi];
        // the GPU vertices: one per (slot, q2 slot) the kick program sends
#if defined(__WIIU__)
        VertexMap vmap;
#else
        std::map<uint16_t, uint32_t> vmap;
#endif
        pg.first_vertex = static_cast<uint32_t>(g_level.verts.size());
        auto vertex_of = [&](uint8_t slot, uint8_t q2) {
            const uint16_t key = static_cast<uint16_t>(slot | (q2 << 8));
            auto it = vmap.find(key);
            if (it != vmap.end()) return it->second;
            GpuVertex gv{};
            const SlotRec& r = sr[slot - 1u];
            std::memcpy(gv.pos, r.pos, sizeof gv.pos);
            gv.normal = r.normal;
            std::memcpy(gv.joint, r.joint, 3);
            gv.n = r.n;
            std::memcpy(gv.weight, r.weight, 3);
            std::memcpy(gv.rgba, r.rgba, 4);
            gv.uv[0] = p.uv[slot - 1u][0];
            gv.uv[1] = p.uv[slot - 1u][1];
            if (q2 != 0) {
                const SlotRec& r2 = sr[q2 - 1u];
                gv.flags = 1;
                std::memcpy(gv.q2pos, r2.pos, sizeof gv.q2pos);
                std::memcpy(gv.q2joint, r2.joint, 3);
                gv.q2n = r2.n;
                std::memcpy(gv.q2weight, r2.weight, 3);
                ++g_st.q2_vertices;
            }
            if (r.n == 0) ++g_st.unresolved_matrix;
            const uint32_t idx = static_cast<uint32_t>(g_level.verts.size());
            g_level.verts.push_back(gv);
            pg.vslots.push_back({slot, q2});
            vmap[key] = idx;
            return idx;
        };
        // the kick program walked as mrp::kick_triangles does: a Restart empties the strip, a
        // vertex with ADC closes no triangle, the texture in force is the last Texture op
        const size_t n = p.n_slots;
        uint32_t qv[2] = {0, 0};
        uint8_t qs[2] = {0, 0};
        int m = 0, tex = -1;
        std::vector<std::array<uint8_t, 3>> my_tris;
        std::vector<int> my_tex;
        for (const mrp::KickOp& op : p.kicks) {
            if (op.kind == mrp::KickKind::Restart) {
                m = 0;
                continue;
            }
            if (op.kind == mrp::KickKind::Texture) {
                tex = op.texture;
                continue;
            }
            if (op.pos == 0 || op.pos > n || op.col == 0 || op.col > n || op.uv == 0 || op.uv > n) continue;
            if (op.pos != op.col || op.pos != op.uv || (op.pos_q != op.pos && op.pos_q != 0xff) || (op.uv_q != op.pos && op.uv_q != 0xff)) ++g_st.mixed_ops;
            if (op.pos_q == 0xff || op.uv_q == 0xff) ++g_st.startq_ops;
            const uint8_t q2 = op.uv_q2 != 0 && op.uv_q2 <= n ? op.uv_q2 : 0;
            const uint32_t v = vertex_of(op.pos, q2);
            if (m >= 2 && !op.adc) {
                Run* run = pg.runs.empty() ? nullptr : &pg.runs.back();
                if (run == nullptr || run->prim != tex || run->first_index + run->count != g_level.indices.size()) {
                    pg.runs.push_back(Run{static_cast<uint32_t>(g_level.indices.size()), 0, tex});
                    run = &pg.runs.back();
                    if (tex < 0) ++g_st.prev_texture_runs;
                }
                g_level.indices.push_back(qv[0]);
                g_level.indices.push_back(qv[1]);
                g_level.indices.push_back(v);
                run->count += 3;
                ++g_st.triangles;
#if defined(__WIIU__)
                if (g_env_check)
#endif
                my_tris.push_back({qs[0], qs[1], op.pos});
#if defined(__WIIU__)
                if (g_env_check)
#endif
                my_tex.push_back(tex);
            }
            qv[0] = qv[1];
            qs[0] = qs[1];
            qv[1] = v;
            qs[1] = op.pos;
            m = std::min(m + 1, 2);
        }
        pg.last_prim = tex;
        pg.vertex_count = static_cast<uint32_t>(g_level.verts.size()) - pg.first_vertex;
        g_st.vertices += pg.vertex_count;
        if (g_env_check) {  // the triangles built here against the CPU reference's (slots and texture, in order)
            ++g_st.tri_check_packets;
            std::vector<std::array<int32_t, 3>> pos(n, {0, 0, 0});
            std::vector<std::array<int32_t, 4>> rgba(n, {0, 0, 0, 0});
            for (size_t s = 0; s < n; ++s) pos[s] = {static_cast<int32_t>(s), 0, static_cast<int32_t>(s) + 1};  // (any data: the slots are compared)
            mrp::Vu1Consts k{};
            k.proj = 1.0f;
            k.rows[0][0] = 1.0f;
            k.rows[1][1] = 1.0f;
            k.rows[2][2] = 1.0f;
            k.rows[2][3] = 1.0f;
            k.rows[3][3] = 1.0f;
            std::vector<mrp::GsTriangle> ref;
            mrp::kick_triangles(p, k, pos, rgba, ref, false);
            bool same = ref.size() == my_tris.size();
            for (size_t t = 0; same && t < ref.size(); ++t)
                same = ref[t].slot[0] == my_tris[t][0] && ref[t].slot[1] == my_tris[t][1] && ref[t].slot[2] == my_tris[t][2] && ref[t].texture == my_tex[t];
            if (!same) ++g_st.tri_check_bad;
        }
    }
#if !defined(__WIIU__)  // (the Wii U: no fur yet)
    build_fur(c, *cg);
#endif
#if defined(__WIIU__)
    build_ctx(c, *cg);
    cg->made = g_level.verts.size() + g_level.ctx_verts.size() - made0;
#endif
    g_level.dirty = true;
    g_level.vk_dirty = true;
    ++g_st.classes;
    cg->asset = std::move(asset);
    return cg;
}

// ---- level loading -----------------------------------------------------------------------------

// orig: (host) the free hoverboard's class (Level::guest): the textures its prims name, read from its own level's
// textures.mrpt, appended to this level's and the prims renumbered to them
// (any other level's class: the import list's too) false when that level's textures cannot be read
bool foreign_textures(Level& L, mrp::MobyClass& cls, int lvl, std::map<int, std::vector<mrp::Texture>>& cache) {
    auto t = cache.find(lvl);
    if (t == cache.end()) {
        std::vector<mrp::Texture> v;
        if (!mrp::read_textures(asset_root() + "/" + mrpw::level_dir_name(lvl) + "/textures.mrpt", v)) return false;
        t = cache.emplace(lvl, std::move(v)).first;
    }
    const std::vector<mrp::Texture>& theirs = t->second;
    std::map<int, int> remap;
    for (mrp::Packet& p : cls.packets)
        for (mrp::TexturePrim& t : p.textures) {
            if (t.texture < 0) continue;
            auto it = remap.find(t.texture);
            if (it == remap.end()) {
                if (static_cast<size_t>(t.texture) >= theirs.size()) {
                    t.gs_known = false;  // (none: drawn white)
                    continue;
                }
                mrp::Texture c = theirs[static_cast<size_t>(t.texture)];
                c.index = static_cast<uint32_t>(L.textures.size());
                it = remap.emplace(t.texture, static_cast<int>(L.textures.size())).first;
                L.textures.push_back(std::move(c));
            }
            t.texture = it->second;
        }
    return true;
}

void guest_textures(Level& L) {
    std::map<int, std::vector<mrp::Texture>> cache;
    const int lvl = L.guest->level >= 0 ? L.guest->level : L.guest_key / 10000;
    if (!foreign_textures(L, *L.guest, lvl, cache)) L.guest.reset();
}

// orig: (host) the import list's classes read from their levels' files, their textures appended (mrp_moby_import)
void import_classes(Level& L) {
    std::vector<int> list;
    {
        std::lock_guard<std::mutex> lock(g_imports_mu);
        list = g_imports;
    }
    L.imports_gen = g_imports_gen.load();
    std::map<int, std::vector<mrp::Texture>>& cache = L.foreign;
    for (int key : list) {
        const int lvl = key / 10000, cls = key % 10000;
        if (lvl == L.id || L.imports.count(key) != 0) continue;
        auto c = std::make_unique<mrp::MobyClass>();
        const std::string path = asset_root() + "/" + mrpw::level_dir_name(lvl) + "/" + std::to_string(cls) + ".mrpm";
        if (!mrp::read_class(path, *c) || c->packets.empty() || !foreign_textures(L, *c, lvl, cache)) {
            std::fprintf(stderr, "[mrp] imported class %d:%d: no class file %s (or its level's textures)\n", lvl, cls, path.c_str());
            continue;
        }
        L.imports[key] = std::move(c);
    }
    if (!L.imports.empty() || L.imports_gen != 0)
        std::printf("[mrp] level %d: %zu imported classes (another level's), %zu moby textures\n", L.id, L.imports.size(), L.textures.size());
}

void upload_buckets(Level& L, size_t first);
void upload_skins(Level& L);

// orig: (host) the import list changed during play (a session's class loaded or released): the new classes read and their
// textures uploaded into arrays of their own, the released ones dropped; the level's own classes, textures and vertex data
// kept (no reload of the level's moby assets). False when a full load is better (too many textures left behind by releases)
bool import_incremental(Level& L) {
    const double t0 = now_ms();
    std::vector<int> list;
    {
        std::lock_guard<std::mutex> lock(g_imports_mu);
        list = g_imports;
    }
    size_t removed = 0;
    for (auto it = L.imports.begin(); it != L.imports.end();) {
        if (std::find(list.begin(), list.end(), it->first) == list.end()) {
            std::set<int> own;  // (its textures: left in their arrays, unused, until the next full load)
            for (const mrp::Packet& p : it->second->packets)
                for (const mrp::TexturePrim& t : p.textures)
                    if (t.texture >= 0) own.insert(t.texture);
            L.imports_orphaned += own.size();
            it = L.imports.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    if (L.imports_orphaned > 256) return false;
    const size_t classes = L.imports.size(), first = L.textures.size();
    import_classes(L);
    L.tex_bucket.resize(L.textures.size(), -1);
    L.tex_layer.resize(L.textures.size(), 0);
    if (L.textures.size() > first) upload_buckets(L, first);
    std::printf("[mrp] level %d: the import list changed: %zu classes read, %zu dropped, %zu textures added in %zu arrays (%.1f ms; the level's "
                "own assets kept)\n",
                L.id, L.imports.size() - classes, removed, L.textures.size() - first, L.buckets.size(), now_ms() - t0);
    return true;
}

#if defined(__WIIU__)
// orig: (host) the texels of one layer's mip level of a texture array (level l: max(1, w >> l) x max(1, h >> l)): the palette (its
// CSM1 order) applied, RGBA bytes in memory order on any host (Texture::palette's); a level the texture lacks: transparent black
void bucket_texels(const Level& L, const Bucket& b, size_t layer, uint32_t l, std::vector<uint32_t>& px) {
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    const mrp::Texture& t = L.textures[static_cast<size_t>(b.textures[layer])];
    const uint32_t w = std::max(1u, b.w >> l), h = std::max(1u, b.h >> l);
    px.assign(static_cast<size_t>(w) * h, 0u);
    if (layer < b.skins.size()) {  // (a skin's texture)
        const auto& s = b.skins[layer];
        if (s != nullptr && l < s->mips.size() && s->mips[l].size() == px.size()) px = s->mips[l], texture_mods::memory_order(px);
        return;
    }
    if (const size_t i = static_cast<size_t>(b.textures[layer]); i < L.rep.size() && L.rep[i] != nullptr) {  // (a mod's replacement)
        const texture_mods::Image& r = *L.rep[i];
        if (l < r.mips.size() && r.mips[l].size() == px.size()) px = r.mips[l], texture_mods::memory_order(px);
        return;
    }
    uint32_t pal[256];
    for (uint32_t i = 0; i < 256; ++i) pal[i] = t.palette[csm1(i)];
    if (l < t.mips.size() && t.mips[l].size() >= static_cast<size_t>(w) * h)
        for (size_t k = 0; k < px.size(); ++k) px[k] = pal[t.mips[l][k]];
}

#endif
// orig: (host) the level's moby textures (textures.mrpt) decoded to RGBA (palette[CSM1 index], the GS's
// 0..0x80 alpha kept) into one texture array per size, every mip
void load_textures(Level& L) {
    const std::string path = asset_root() + "/" + mrpw::level_dir_name(L.id) + "/textures.mrpt";
    if (!mrp::read_textures(path, L.textures)) {
        std::fprintf(stderr, "[mrp] no moby textures %s\n", path.c_str());
        return;
    }
    // the armors' texture blocks (armor/<k>.mrpt, raw as the armor file holds them, 0x23fa00): a PIF2
    // header (+0x18 width, +0x1c height), the palette at +0x30 (0x400 bytes), the image at +0x430
    // (block 0: 0x14000 bytes, mips 0 and 1; block 1: 0x4000, mip 0), after the level's: 2 per file k
    L.level_textures = L.textures.size();
    L.armor_base = static_cast<int>(L.textures.size());
    for (int k = 0; k < 4; ++k) {
        std::vector<mrp::Texture> raw;
        mrp::read_textures(asset_root() + "/armor/" + std::to_string(k) + ".mrpt", raw);
        for (size_t s = 0; s < 2; ++s) {
            mrp::Texture t;
            t.index = static_cast<uint32_t>(L.textures.size());
            if (s < raw.size() && !raw[s].mips.empty() && raw[s].mips[0].size() >= 0x430) {
                const std::vector<uint8_t>& b = raw[s].mips[0];
#if defined(__WIIU__)
                t.width = le32(&b[0x18]);  // (the armor file's bytes: little-endian)
                t.height = le32(&b[0x1c]);
                std::memcpy(t.palette.data(), &b[0x30], 0x400);  // (RGBA bytes, as Texture::palette holds them on any host)
#else
                std::memcpy(&t.width, &b[0x18], 4);
                std::memcpy(&t.height, &b[0x1c], 4);
                std::memcpy(t.palette.data(), &b[0x30], 0x400);
#endif
                size_t at = 0x430;
                uint32_t w = t.width, h = t.height;
                while (w > 0 && h > 0 && w <= 1024 && h <= 1024 && at + static_cast<size_t>(w) * h <= b.size()) {
                    t.mips.emplace_back(b.begin() + static_cast<long>(at), b.begin() + static_cast<long>(at + static_cast<size_t>(w) * h));
                    at += static_cast<size_t>(w) * h;
                    w /= 2;
                    h /= 2;
                }
            }
            L.textures.push_back(std::move(t));
        }
    }
    if (L.guest != nullptr) guest_textures(L);
#if defined(__WIIU__)
    if (!L.alone)
#endif
    import_classes(L);
    L.tex_bucket.assign(L.textures.size(), -1);
    L.tex_layer.assign(L.textures.size(), 0);
    upload_buckets(L, 0);
    upload_skins(L);
}

#if defined(__WIIU__)
// ((2027-01-01) the Wii U: a level is made with the pictures of the skins its players wear, skins.h; the others' are made when somebody wears them)
struct SkinPicture {
    uint64_t key;  // (the skin's slot << 32 | the level's texture)
    int texture;
    std::shared_ptr<const skins::Texture> img;
};

// orig: (none) — enhancement: a texture's level 0 as the skins' hash takes it (the palette's colours)
void skin_texels(const mrp::Texture& t, std::vector<uint32_t>& px) {
    px.resize(static_cast<size_t>(t.width) * t.height);
    for (size_t k = 0; k < px.size(); ++k) {
        const uint32_t i = t.mips[0][k];
        px[k] = t.palette[((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i];
    }
    texture_mods::memory_order(px);
}

// orig: (none) — enhancement: what the skins of `slots` put in place of the level's texture `index`, `t`
void skin_pictures(uint64_t slots, int index, uint64_t hash, const mrp::Texture& t, const std::vector<uint32_t>& px, std::vector<SkinPicture>& made) {
    for (int slot = 0; slot < 64; ++slot)
        if ((slots >> slot & 1) != 0)
            if (auto img = skins::picture(slot, hash, t.width, t.height, px.data())) made.push_back({static_cast<uint64_t>(slot) << 32 | static_cast<uint32_t>(index), index, std::move(img)});
}

// orig: (none) — enhancement: the pictures put in texture arrays of their own by size, after the level's (the GX2 backend makes them: mrpm::bucket_texels)
void add_skins(Level& L, const std::vector<SkinPicture>& made) {
    std::map<std::pair<uint32_t, uint32_t>, int> by_size;
    std::unordered_map<const skins::Texture*, std::pair<int, int>> placed;  // (one picture for two textures: one layer)
    for (const SkinPicture& m : made) {
        auto [at, first] = placed.insert({m.img.get(), {}});
        if (first) {
            auto [it, fresh] = by_size.insert({{m.img->w, m.img->h}, static_cast<int>(L.buckets.size())});
            if (fresh) {
                L.buckets.emplace_back();
                L.buckets.back().w = m.img->w;
                L.buckets.back().h = m.img->h;
            }
            Bucket& b = L.buckets[static_cast<size_t>(it->second)];
            at->second = {it->second, static_cast<int>(b.textures.size())};
            b.textures.push_back(m.texture);
            b.skins.push_back(m.img);
            b.levels = std::max({b.levels, 1u, static_cast<uint32_t>(std::min<size_t>(m.img->mips.size(), 4))});
        }
        L.skin_tex[m.key] = at->second;
    }
    if (!made.empty()) std::printf("[skins] level %d: %zu skin textures, %zu pictures in %zu arrays\n", L.id, made.size(), placed.size(), by_size.size());
}

// orig: (none) — enhancement: the skins' textures (skins.h) for the level's and the armors' textures they change, each
// skin's made from the texture as the level has it (level 0, the palette's colours: texture_mods' hash). Nothing without skins
void upload_skins(Level& L) {
    L.skin_tex.clear();
    L.skinned.clear();
    L.skin_slots = 0;
    if (!skins::on()) return;
    L.skin_slots = skins::asked();
    skins::keep(L.skin_slots);
    std::vector<SkinPicture> made;
    std::vector<uint32_t> px;
    for (size_t i = 0; i < L.textures.size(); ++i) {
        const mrp::Texture& t = L.textures[i];
        if (t.width == 0 || t.height == 0 || t.mips.empty() || t.mips[0].size() < static_cast<size_t>(t.width) * t.height) continue;
        skin_texels(t, px);
        const uint64_t hash = texture_mods::hash(t.width, t.height, px.data());
        if (!skins::changes(hash)) continue;
        L.skinned.push_back({static_cast<int>(i), hash});
        skin_pictures(L.skin_slots, static_cast<int>(i), hash, t, px, made);
    }
    add_skins(L, made);
}

// orig: (none) — enhancement: a skin somebody wears that the level was not made with (a friend who joins, a choice in the Skins page): its pictures made on a thread of
// core 0 below everything the game does (a file unpacked: 50 ms to a second), put in their arrays at the first frame begun after that; the game's own look until then
void skins_catch_up(Level& L) {
    static struct {
        PinnedThread thread;
        std::atomic<bool> done{false};
        uint64_t loads = 0, slots = 0;
        std::vector<std::pair<int, uint64_t>> skinned;
        std::vector<mrp::Texture> textures;  // (copies: the level may go meanwhile)
        std::vector<SkinPicture> made;
    } s_job;
    if (s_job.thread.joinable()) {
        if (!s_job.done.load(std::memory_order_acquire)) return;
        s_job.thread.join();
        if (s_job.loads == g_level_loads) {
            add_skins(L, s_job.made);
            L.skin_slots |= s_job.slots;
        }
        s_job.made.clear();
        s_job.textures.clear();
    }
    if (!L.loaded || !skins::on()) return;
    const uint64_t missing = skins::asked() & ~L.skin_slots;
    if (missing == 0) return;
    s_job.loads = g_level_loads;
    s_job.slots = missing;
    s_job.skinned = L.skinned;
    for (const auto& [i, hash] : L.skinned) s_job.textures.push_back(L.textures[static_cast<size_t>(i)]);
    s_job.done.store(false, std::memory_order_relaxed);
    if (s_job.thread.start(0, 26, "rac1 skins", [] {
            std::vector<uint32_t> px;
            for (size_t k = 0; k < s_job.textures.size(); ++k) {
                skin_texels(s_job.textures[k], px);
                skin_pictures(s_job.slots, s_job.skinned[k].first, s_job.skinned[k].second, s_job.textures[k], px, s_job.made);
            }
            s_job.done.store(true, std::memory_order_release);
        }))
        return;
    L.skin_slots |= missing;  // (no thread: the game's own look in this level)
    s_job.textures.clear();
}
#else
// orig: (none) — enhancement: the skins' textures (skins.h) for the level's and the armors' textures they change, each
// skin's made from the texture as the level has it (level 0, the palette's colours: texture_mods' hash), uploaded into
// texture arrays of their own by size. Nothing without skins
void upload_skins(Level& L) {
    L.skin_tex.clear();
    if (!skins::on()) return;
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    struct Made {
        uint64_t key;
        int texture;
        std::shared_ptr<const skins::Texture> img;
    };
    std::vector<Made> made;
    std::vector<uint32_t> px;
    for (size_t i = 0; i < L.textures.size(); ++i) {
        const mrp::Texture& t = L.textures[i];
        if (t.width == 0 || t.height == 0 || t.mips.empty() || t.mips[0].size() < static_cast<size_t>(t.width) * t.height) continue;
        px.resize(static_cast<size_t>(t.width) * t.height);
        for (size_t k = 0; k < px.size(); ++k) px[k] = t.palette[csm1(t.mips[0][k])];
        auto looks = skins::textures(t.width, t.height, px.data());
        for (size_t slot = 0; slot < looks.size(); ++slot)
            if (looks[slot]) made.push_back({static_cast<uint64_t>(slot) << 32 | static_cast<uint32_t>(i), static_cast<int>(i), std::move(looks[slot])});
    }
    std::map<std::pair<uint32_t, uint32_t>, int> by_size;
    for (const Made& m : made) {
        auto [it, fresh] = by_size.insert({{m.img->w, m.img->h}, static_cast<int>(L.buckets.size())});
        if (fresh) {
            Bucket b;
            b.w = m.img->w;
            b.h = m.img->h;
            L.buckets.push_back(b);
        }
        Bucket& b = L.buckets[static_cast<size_t>(it->second)];
        L.skin_tex[m.key] = {it->second, static_cast<int>(b.textures.size())};
        b.textures.push_back(m.texture);
        b.levels = std::max<uint32_t>(b.levels, static_cast<uint32_t>(std::min<size_t>(m.img->mips.size(), 4)));
    }
    for (const auto& [size, bi] : by_size) {
        Bucket& b = L.buckets[static_cast<size_t>(bi)];
        b.levels = std::max(1u, b.levels);
        const uint32_t layers = static_cast<uint32_t>(b.textures.size());
        if (vk::is_active()) {
            vk::create_image(b.w, b.h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, b.vk_tex,
                             layers, 0, VK_IMAGE_VIEW_TYPE_2D_ARRAY, b.levels);
        } else {
            glGenTextures(1, &b.tex);
            rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &b.tex, "MRP mobys: skins' texture arrays");
            glBindTexture(GL_TEXTURE_2D_ARRAY, b.tex);
            for (uint32_t l = 0; l < b.levels; ++l)
                glTexImage3D(GL_TEXTURE_2D_ARRAY, static_cast<GLint>(l), GL_RGBA8, static_cast<GLsizei>(std::max(1u, b.w >> l)), static_cast<GLsizei>(std::max(1u, b.h >> l)),
                             static_cast<GLsizei>(layers), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(b.levels) - 1);
        }
    }
    for (const Made& m : made) {
        const auto [bi, layer] = L.skin_tex[m.key];
        Bucket& b = L.buckets[static_cast<size_t>(bi)];
        if (!vk::is_active()) glBindTexture(GL_TEXTURE_2D_ARRAY, b.tex);
        for (uint32_t l = 0; l < b.levels && l < m.img->mips.size(); ++l) {
            const uint32_t w = std::max(1u, b.w >> l), h = std::max(1u, b.h >> l);
            const std::vector<uint32_t>& lv = m.img->mips[l];
            if (lv.size() != static_cast<size_t>(w) * h) continue;
            if (vk::is_active())
                vk::upload_image_2d(b.vk_tex, lv.data(), lv.size() * 4, 0, 0, static_cast<int>(w), static_cast<int>(h), 0, static_cast<uint32_t>(layer), l);
            else
                glTexSubImage3D(GL_TEXTURE_2D_ARRAY, static_cast<GLint>(l), 0, 0, static_cast<GLint>(layer), static_cast<GLsizei>(w), static_cast<GLsizei>(h), 1, GL_RGBA,
                                GL_UNSIGNED_BYTE, lv.data());
        }
    }
    if (!vk::is_active()) glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    if (!made.empty()) std::printf("[skins] level %d: %zu skin textures in %zu arrays\n", L.id, made.size(), by_size.size());
}
#endif

// orig: (none) — enhancement: a draw's texture swapped for the skin's when the moby is a hero wearing one (skins.h)
inline void skin_swap(int skin_slot, PrimInfo& pi) {
    if (skin_slot < 0 || pi.bucket < 0 || (pi.word & 1) != 0 || g_level.skin_tex.empty()) return;
    const Bucket& b = g_level.buckets[static_cast<size_t>(pi.bucket)];
    if (pi.layer >= b.textures.size()) return;
    const auto it = g_level.skin_tex.find(static_cast<uint64_t>(skin_slot) << 32 | static_cast<uint32_t>(b.textures[pi.layer]));
    if (it == g_level.skin_tex.end()) return;
    pi.bucket = it->second.first;
    pi.layer = static_cast<uint32_t>(it->second.second);
}

// orig: (host) the textures from `first` on put in texture arrays of their own (one per size: the buckets the draws bind) and
// uploaded: all of a level's at its load, an import's appended ones when the import list grows during play (the level's own
// arrays kept as they are)
void upload_buckets(Level& L, size_t first) {
    const size_t first_bucket = L.buckets.size();
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    std::vector<uint32_t> px;
    // the mods' replacements (texture_mods.h), by the texture's level 0 as uploaded below; a replaced texture goes in the
    // bucket of the replacement's size
    rac::packs::Batch pack_budget("models", L.id, 128u << 20, 40);
    if (pack_budget)
        for (size_t i = first; i < L.textures.size(); ++i) pack_budget.add(L.textures[i]);
#if defined(__WIIU__)
    const auto replacements = first == 0 && !L.alone ? pack::load(L.id) : pack::Level{};
    auto& rep = L.rep;  // (kept: bucket_texels reads them)
    rep.resize(first), rep.resize(L.textures.size());  // (those before `first`: as they were found)
#else
    std::vector<std::shared_ptr<const texture_mods::Image>> rep(L.textures.size());
#endif
    if (texture_mods::on())
        for (size_t i = first; i < L.textures.size(); ++i) {
            const mrp::Texture& t = L.textures[i];
            if (t.width == 0 || t.height == 0 || t.mips.empty() || t.mips[0].size() < static_cast<size_t>(t.width) * t.height) continue;
            px.resize(static_cast<size_t>(t.width) * t.height);
            for (size_t k = 0; k < px.size(); ++k) px[k] = t.palette[csm1(t.mips[0][k])];
#if defined(__WIIU__)
            texture_mods::memory_order(px);
#endif
            rep[i] = texture_mods::find(t.width, t.height, px.data(), "moby");
        }
    std::map<std::pair<uint32_t, uint32_t>, int> by_size;
    for (size_t i = first; i < L.textures.size(); ++i) {
        const mrp::Texture& t = L.textures[i];
        if (t.width == 0 || t.height == 0 || t.mips.empty() || t.mips[0].size() < static_cast<size_t>(t.width) * t.height) continue;
        texture_mods::match_pack(t, rep[i], pack_budget);
#if defined(__WIIU__)
        if (replacements && !rep[i] && i < L.level_textures + 8) {
            if (const auto* m = pack::find(replacements, 3, i, t.width, t.height)) {
                auto b = std::find_if(L.buckets.begin(), L.buckets.end(), [&](const Bucket& a) { return a.packed == m->image; });
                if (b == L.buckets.end()) {
                    L.buckets.emplace_back();
                    b = L.buckets.end() - 1;
                    const auto& s = m->image->tex.surface;
                    b->packed = m->image;
                    b->w = s.width;
                    b->h = s.height;
                    b->levels = std::min(s.mipLevels, 8u);  // the texture word has three bits for MXL
                    b->textures.resize(s.depth);
                }
                L.tex_bucket[i] = int(b - L.buckets.begin());
                L.tex_layer[i] = m->layer;
                b->textures[m->layer] = int(i);
                continue;
            }
        }
#endif
        const uint32_t tw = rep[i] != nullptr ? rep[i]->w : t.width, th = rep[i] != nullptr ? rep[i]->h : t.height;
        auto [it, fresh] = by_size.insert({{tw, th}, static_cast<int>(L.buckets.size())});
        if (fresh) {
            Bucket b;
            b.w = tw;
            b.h = th;
            L.buckets.push_back(b);
        }
        Bucket& b = L.buckets[static_cast<size_t>(it->second)];
        L.tex_bucket[i] = it->second;
        L.tex_layer[i] = static_cast<int>(b.textures.size());
        b.textures.push_back(static_cast<int>(i));
        b.levels = std::max<uint32_t>(b.levels, static_cast<uint32_t>(std::min<size_t>(rep[i] != nullptr ? rep[i]->mips.size() : t.mips.size(), 4)));
    }
    for (size_t bi = first_bucket; bi < L.buckets.size(); ++bi) {
        Bucket& b = L.buckets[bi];
        uint32_t maxl = 1;
        while ((b.w >> maxl) > 0 && (b.h >> maxl) > 0 && maxl < b.levels) ++maxl;
        b.levels = std::max(1u, std::min(b.levels, maxl));
        const uint32_t layers = static_cast<uint32_t>(b.textures.size());
#if defined(__WIIU__)
        continue;  // (the Wii U: the GX2 backend makes its texture arrays from the level's data, mrpm::bucket_texels)
#endif
        if (vk::is_active()) {
            vk::create_image(b.w, b.h, VK_FORMAT_R8G8B8A8_UNORM,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT, b.vk_tex, layers, 0, VK_IMAGE_VIEW_TYPE_2D_ARRAY, b.levels);
        } else {
            glGenTextures(1, &b.tex);
            rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &b.tex, "MRP mobys: texture arrays");
            glBindTexture(GL_TEXTURE_2D_ARRAY, b.tex);
            for (uint32_t l = 0; l < b.levels; ++l)
                glTexImage3D(GL_TEXTURE_2D_ARRAY, static_cast<GLint>(l), GL_RGBA8, static_cast<GLsizei>(std::max(1u, b.w >> l)), static_cast<GLsizei>(std::max(1u, b.h >> l)),
                             static_cast<GLsizei>(layers), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
            glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(b.levels) - 1);
        }
        for (size_t layer = 0; layer < b.textures.size(); ++layer) {
#if defined(__WIIU__)
            for (uint32_t l = 0; l < b.levels; ++l) {
                const uint32_t w = std::max(1u, b.w >> l), h = std::max(1u, b.h >> l);
                bucket_texels(L, b, layer, l, px);
#else
            const mrp::Texture& t = L.textures[static_cast<size_t>(b.textures[layer])];
            const texture_mods::Image* r = rep[static_cast<size_t>(b.textures[layer])].get();
            uint32_t pal[256];
            for (uint32_t i = 0; i < 256; ++i) pal[i] = t.palette[csm1(i)];
            for (uint32_t l = 0; l < b.levels; ++l) {
                const uint32_t w = std::max(1u, b.w >> l), h = std::max(1u, b.h >> l);
                px.assign(static_cast<size_t>(w) * h, 0u);
                if (r != nullptr) {
                    if (l < r->mips.size() && r->mips[l].size() == px.size()) px = r->mips[l];
                } else if (l < t.mips.size() && t.mips[l].size() >= static_cast<size_t>(w) * h)
                    for (size_t k = 0; k < px.size(); ++k) px[k] = pal[t.mips[l][k]];
#endif
                if (vk::is_active()) {
                    vk::upload_image_2d(b.vk_tex, px.data(), px.size() * 4, 0, 0, static_cast<int>(w), static_cast<int>(h), 0, static_cast<uint32_t>(layer), l);
                } else {
                    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, static_cast<GLint>(l), 0, 0, static_cast<GLint>(layer), static_cast<GLsizei>(w), static_cast<GLsizei>(h), 1, GL_RGBA,
                                    GL_UNSIGNED_BYTE, px.data());
                }
            }
        }
    }
#if defined(__WIIU__)
#if !defined(__WIIU__)  // (the Wii U: no GL - glad's functions never loaded, a call jumps to 0)
    if (!vk::is_active()) glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
#endif
#else
    if (!vk::is_active()) glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
#endif
}

void free_level(Level& L) {
    for (Bucket& b : L.buckets) {
        if (!vk::is_active() && b.tex != 0) glDeleteTextures(1, &b.tex);
        if (vk::is_active() && b.vk_tex.image != VK_NULL_HANDLE) vk::destroy_image(b.vk_tex);
    }
    if (!vk::is_active()) {
        if (L.vao != 0) glDeleteVertexArrays(1, &L.vao);
        if (L.vbo != 0) glDeleteBuffers(1, &L.vbo);
        if (L.ibo != 0) glDeleteBuffers(1, &L.ibo);
        if (L.fur_vbo != 0) glDeleteBuffers(1, &L.fur_vbo);
    } else {
        if (L.vk_vbo.buffer != VK_NULL_HANDLE) vk::destroy_buffer(L.vk_vbo);
        if (L.vk_ibo.buffer != VK_NULL_HANDLE) vk::destroy_buffer(L.vk_ibo);
        if (L.vk_fur.buffer != VK_NULL_HANDLE) vk::destroy_buffer(L.vk_fur);
    }
#if defined(__WIIU__)
    // ((2026-12-27) a scene taken in over the change still names the classes of the level that goes, MrpMobyShort::cg and MrpMoby::mats_of: no
    // count of theirs may be found again by the new one. The flight to a level drew one frame from freed classes)
    const uint64_t emptied = L.emptied + 1;
    ++g_class_drops;
    L = Level{};
    L.emptied = emptied;
#else
    L = Level{};
#endif
}

// orig: (host) the level's assets: every class file (by o_class), the armor, the textures
#if defined(__WIIU__)
// (the Wii U's bring-up: each step's first time on the log, flushed - where a first frame stops)
#if defined(__WIIU__)
#define MRP_WIIU_ONCE(s)                                              \
    do {                                                              \
        static bool done_ = false;                                    \
        if (!done_) {                                                 \
            done_ = true;                                             \
            std::fprintf(stderr, "[wiiu-trace] mrp mobys: %s\n", s); \
            std::fflush(stderr);                                      \
        }                                                             \
    } while (0)
#else
#define MRP_WIIU_ONCE(s) (void)0
#endif

// orig: (host) the level's assets read into `L`, an empty one: the class files, the armor, the textures, the lists the draws find them by. Nothing but `L`
// is written: on the main thread, or on the one that makes them ahead (`ahead`: false when it is told to stop; without the classes of the lists that
// may change until the level is there, load_level's to add)
bool read_level(Level& L, int id, const std::atomic<bool>* ahead) {
    L.id = id;
    const std::string dir = asset_root() + "/" + mrpw::level_dir_name(id), ad = asset_root() + "/armor";
    // (a folder's class files, the single ones and its pack's: a card made by ports/wiiu/tools/wiiu_setup.py has the pack alone)
    const std::set<std::string> names = ::rac::platform::folder_names(dir);
    if (names.empty()) {
        std::fprintf(stderr, "[mrp] no MRP moby assets for level %d (%s): run setup.sh\n", id, dir.c_str());
        L.missing = true;
        return true;
    }
    const double t0 = now_ms();
    for (const std::string& n : names) {
        if (ahead != nullptr && ahead->load()) return false;
        if (!n.ends_with(".mrpm")) continue;
        auto c = std::make_unique<mrp::MobyClass>();
        if (mrp::read_class(dir + "/" + n, *c)) L.files[c->o_class] = std::move(c);
    }
    for (const std::string& n : ::rac::platform::folder_names(ad)) {
        if (!n.ends_with(".mrpm")) continue;
        auto c = std::make_unique<mrp::MobyClass>();
        if (mrp::read_class(ad + "/" + n, *c) && !c->packets.empty()) {
            L.armor.push_back(std::move(c));
            L.armor_k.push_back(std::atoi(n.c_str()));  // <k>_<s>.mrpm
            L.armor_s.push_back(n.find('_') != std::string::npos ? std::atoi(n.c_str() + n.find('_') + 1) : 0);
        }
    }
    if (ahead == nullptr) {
        L.guest_key = g_mrp_guest_class.load();
        if (L.guest_key >= 0 && L.guest_key / 10000 != id) {  // (the free hoverboard's class, from its own level's assets)
            auto c = std::make_unique<mrp::MobyClass>();
            const std::string path = asset_root() + "/" + mrpw::level_dir_name(L.guest_key / 10000) + "/" + std::to_string(L.guest_key % 10000) + ".mrpm";
            if (mrp::read_class(path, *c) && !c->packets.empty()) L.guest = std::move(c);
            else std::fprintf(stderr, "[mrp] no guest class %s\n", path.c_str());
        }
    }
    MRP_WIIU_ONCE("classes read");
    const double t_cls = now_ms();
    if (ahead != nullptr && ahead->load()) return false;
    L.alone = ahead != nullptr;
    load_textures(L);
    MRP_WIIU_ONCE("textures read");
    if (load_prof_on())
        std::printf("[load] mrp mobys: %zu classes read %.0f ms, textures %.0f ms%s\n", L.files.size(), t_cls - t0, now_ms() - t_cls, ahead != nullptr ? " (ahead)" : "");
    L.gl_loaded = true;  // (no GL here: the GX2 backend makes its buffers and textures from the level's data)
    L.loaded = true;
    std::printf("[mrp] level %d: %zu moby classes, %zu armor classes, %zu textures in %zu arrays (%.0f ms%s)\n", id, L.files.size(), L.armor.size(), L.textures.size(),
                L.buckets.size(), now_ms() - t0, ahead != nullptr ? ", ahead of its turn" : "");
    return true;
}

// ((2026-12-30) wiiu_ahead.cpp) the assets of the level the game is on its way to, made on the thread that has read their files, and the flight's own (Ratchet's
// ship: 1.1 s before each flight), which stay from one flight to the next
struct MadeAhead {
    std::mutex m;
    std::condition_variable over;
    int making = -1;                       // the one being made; -1: none
    std::unique_ptr<Level> level, flight;  // (a level's names itself: Level::id)
} g_made;

// orig: (host) `id`'s assets made ahead of its turn, waited for if they are being made; none: null
std::unique_ptr<Level> take_made(int id) {
    std::unique_lock lock(g_made.m);
    if (g_made.making == id) {
        wiiu_ahead_hurry();
        while (g_made.making == id) g_made.over.wait(lock);
    }
    if (id == mrpw::kFlightLevel) return std::move(g_made.flight);
    return g_made.level != nullptr && g_made.level->id == id ? std::move(g_made.level) : nullptr;
}

// orig: (host) the level drawn so far put by: the flight's assets for the next one, everything else let go on another thread (its blocks are tens of
// thousands)
void put_by_level() {
    // ((2026-12-27) a scene taken in over the change still names the classes of the level that goes, MrpMobyShort::cg and MrpMoby::mats_of: no
    // count of theirs may be found again by the new one. The flight to a level drew one frame from freed classes)
    const uint64_t emptied = g_level.emptied + 1;
    ++g_class_drops;
    auto old = std::make_shared<Level>(std::move(g_level));
    g_level = Level{};
    g_level.emptied = emptied;
    if (old->id == mrpw::kFlightLevel && old->loaded && old->guest == nullptr && old->imports.empty() && old->imports_orphaned == 0 && wiiu_ahead_makes()) {
        auto k = std::make_unique<Level>();
        k->id = old->id, k->loaded = k->gl_loaded = k->alone = true;
        k->rep = std::move(old->rep), k->textures = std::move(old->textures), k->tex_bucket = std::move(old->tex_bucket), k->tex_layer = std::move(old->tex_layer);
        k->buckets = std::move(old->buckets), k->skin_tex = std::move(old->skin_tex), k->files = std::move(old->files);
        k->skinned = std::move(old->skinned), k->skin_slots = old->skin_slots;
        k->armor = std::move(old->armor), k->armor_k = std::move(old->armor_k), k->armor_s = std::move(old->armor_s);
        k->level_textures = old->level_textures, k->armor_base = old->armor_base;
        std::scoped_lock lock(g_made.m);
        if (g_made.flight == nullptr) g_made.flight = std::move(k);
    }
    if (old->id >= 0) wiiu_let_go(std::move(old));
}

#endif
void load_level(int id) {
#if defined(__WIIU__)
    const double t0 = now_ms();
    std::unique_ptr<Level> made = take_made(id);
    put_by_level();
    Level& L = g_level;
    if (made == nullptr) {
        read_level(L, id, nullptr);
    } else {
        const uint64_t emptied = L.emptied;
        L = std::move(*made);
        L.emptied = emptied;
        // (what it was made without: the free hoverboard's class, and the import list's)
        L.alone = false;
        L.guest_key = g_mrp_guest_class.load();
        if (L.guest_key >= 0 && L.guest_key / 10000 != id) {
            wiiu_let_go(std::make_shared<Level>(std::move(L)));
            L = Level{};
            L.emptied = emptied;
            read_level(L, id, nullptr);
        } else if (mrp_moby_imports_count() > 0) {
            import_incremental(L);
        } else {
            L.imports_gen = g_imports_gen.load();
        }
        std::printf("[mrp] level %d: its moby classes were made ahead (%.0f ms here)\n", id, now_ms() - t0);
    }
    {  // (one made for a level the game did not go to)
        std::unique_ptr<Level> other;
        {
            std::scoped_lock lock(g_made.m);
            if (id != mrpw::kFlightLevel) other = std::move(g_made.level);
        }
        if (other != nullptr) wiiu_let_go(std::shared_ptr<Level>(std::move(other)));
    }
    ++g_level_loads;
    wiiu_ahead_mobys_done(asset_root() + "/" + mrpw::level_dir_name(id));
    if (load_prof_on()) std::printf("[load] %s: %u MB in use\n", "the mobys' level assets", host_mem_mb());
#else
    free_level(g_level);
    Level& L = g_level;
    L.id = id;
    const std::string dir = asset_root() + "/" + mrpw::level_dir_name(id);
    if (!std::filesystem::is_directory(dir)) {
        std::fprintf(stderr, "[mrp] no MRP moby assets for level %d (%s): run setup.sh\n", id, dir.c_str());
        L.missing = true;
        return;
    }
    const double t0 = now_ms();
    for (const auto& de : std::filesystem::directory_iterator(dir)) {
        if (de.path().extension() != ".mrpm") continue;
        auto c = std::make_unique<mrp::MobyClass>();
        if (mrp::read_class(de.path().string(), *c)) L.files[c->o_class] = std::move(c);
    }
    const std::string ad = asset_root() + "/armor";
    if (std::filesystem::is_directory(ad))
        for (const auto& de : std::filesystem::directory_iterator(ad)) {
            if (de.path().extension() != ".mrpm") continue;
            auto c = std::make_unique<mrp::MobyClass>();
            if (mrp::read_class(de.path().string(), *c) && !c->packets.empty()) {
                L.armor.push_back(std::move(c));
                const std::string stem = de.path().stem().string();  // <k>_<s>
                L.armor_k.push_back(std::atoi(stem.c_str()));
                L.armor_s.push_back(stem.find('_') != std::string::npos ? std::atoi(stem.c_str() + stem.find('_') + 1) : 0);
            }
        }
    L.guest_key = g_mrp_guest_class.load();
    if (L.guest_key >= 0 && L.guest_key / 10000 != id) {  // (the free hoverboard's class, from its own level's assets)
        auto c = std::make_unique<mrp::MobyClass>();
        const std::string path = asset_root() + "/" + mrpw::level_dir_name(L.guest_key / 10000) + "/" + std::to_string(L.guest_key % 10000) + ".mrpm";
        if (mrp::read_class(path, *c) && !c->packets.empty()) L.guest = std::move(c);
        else std::fprintf(stderr, "[mrp] no guest class %s\n", path.c_str());
    }
    load_textures(L);
    if (vk::is_active()) {
        L.vk_loaded = true;
    } else {
        glGenVertexArrays(1, &L.vao);
        glGenBuffers(1, &L.vbo);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &L.vbo, "MRP mobys: meshes");
        glGenBuffers(1, &L.ibo);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &L.ibo, "MRP mobys: meshes");
        glBindVertexArray(L.vao);
        glBindBuffer(GL_ARRAY_BUFFER, L.vbo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, L.ibo);
        const GLsizei S = sizeof(GpuVertex);
        glVertexAttribIPointer(0, 4, GL_SHORT, S, reinterpret_cast<void*>(offsetof(GpuVertex, pos)));
        glVertexAttribIPointer(1, 4, GL_UNSIGNED_BYTE, S, reinterpret_cast<void*>(offsetof(GpuVertex, joint)));
        glVertexAttribIPointer(2, 4, GL_UNSIGNED_BYTE, S, reinterpret_cast<void*>(offsetof(GpuVertex, weight)));
        glVertexAttribIPointer(3, 4, GL_UNSIGNED_BYTE, S, reinterpret_cast<void*>(offsetof(GpuVertex, rgba)));
        glVertexAttribIPointer(4, 2, GL_SHORT, S, reinterpret_cast<void*>(offsetof(GpuVertex, uv)));
        glVertexAttribIPointer(5, 4, GL_SHORT, S, reinterpret_cast<void*>(offsetof(GpuVertex, q2pos)));
        glVertexAttribIPointer(6, 4, GL_UNSIGNED_BYTE, S, reinterpret_cast<void*>(offsetof(GpuVertex, q2joint)));
        glVertexAttribIPointer(7, 4, GL_UNSIGNED_BYTE, S, reinterpret_cast<void*>(offsetof(GpuVertex, q2weight)));
        for (GLuint a = 0; a < 8; ++a) glEnableVertexAttribArray(a);
        draw_ids_reserve(0);  // (the draw's index: g_draw_ids)
        glVertexAttribIPointer(8, 1, GL_UNSIGNED_INT, sizeof(uint32_t), nullptr);
        glVertexAttribDivisor(8, 1);
        glEnableVertexAttribArray(8);
        glBindVertexArray(0);
        L.gl_loaded = true;
    }
    L.loaded = true;
    std::printf("[mrp] level %d: %zu moby classes, %zu armor classes, %zu textures in %zu arrays (%.0f ms)\n", id, L.files.size(), L.armor.size(), L.textures.size(),
                L.buckets.size(), now_ms() - t0);
#endif
}

#if defined(__WIIU__)
// ((2026-12-27) RAC1_WIIU_MOBY_AHEAD, 0: off) the level's classes made before a moby of theirs is seen. A class made at its first look, in the
// middle of a frame, cost that frame 40-210 ms: when a level is entered and its view turns, a weapon first held, a section's enemies
bool classes_ahead_on() {
    static const bool on = std::getenv("RAC1_WIIU_MOBY_AHEAD") == nullptr || std::atoi(std::getenv("RAC1_WIIU_MOBY_AHEAD")) != 0;
    return on;
}

// orig: (host) whether build_class makes a class from its file alone: the registers of every texture switch known there, none asked of the
// class in memory (its mem_prim)
bool from_file_alone(const mrp::MobyClass& c) {
    for (const mrp::Packet& p : c.packets)
        for (const mrp::TexturePrim& t : p.textures)
            if (!t.gs_known) return false;
    return true;
}

// what class_of would make a class from: its asset (none: null), and whether its header names an armor's vertex data (the hero's: made again when
// that changes, as another armor's file and textures may be its)
struct ClassSource {
    ClassAsset asset;
    bool armor = false;
};

#endif
// orig: (host) the class header in EE memory -> its asset: the level's loaded classes (0x197300: headers
// by class index, 0x197a00: their o_class, 0x15ffc0 the count), the hero's armor by its first packet's
// vertex data (0x23fa00 puts the armor's classes in place of class 0's). `class_id` the moby's +0xa6: the weapons and gadgets are loaded
// on demand into one shared header (Veldin: 0x6d8000), which the class table lists under every weapon's o_class; the moby's own id picks
// the entry (by the header alone the table's last entry won, and a weapon was drawn with another's model)
#if defined(__WIIU__)
// (`asked`: only what it would be made from; nothing looked up among the made ones, nothing made)
ClassGpu* class_of(uint32_t class_ptr, int class_id, ClassSource* asked = nullptr) {
#else
ClassGpu* class_of(uint32_t class_ptr, int class_id) {
#endif
    Level& L = g_level;
    const uint32_t pt = lwu(class_ptr);
    const uint32_t vd = pt != 0 && pt < ee_game_ram_end() ? lwu(pt + 8) : 0;  // the first packet's vertex data
    const uint64_t key = static_cast<uint64_t>(class_ptr) | (static_cast<uint64_t>(static_cast<uint16_t>(class_id)) << 32);
#if defined(__WIIU__)
    auto it = asked != nullptr ? L.by_ptr.end() : L.by_ptr.find(key);
    if (it != L.by_ptr.end() && it->second->file_alone) return it->second.get();
#else
    auto it = L.by_ptr.find(key);
#endif
    if (it != L.by_ptr.end()) {
        if (it->second->vdata_ptr == vd) return it->second.get();
#if defined(__WIIU__)
        L.dead += it->second->made;
        ++g_class_drops;
#endif
        L.by_ptr.erase(it);  // (the hero's classes replaced under the same header: another armor, 0x23fa00)
        L.miss.erase(key);
    }
#if defined(__WIIU__)
    if (asked == nullptr)
#endif
    if (L.miss.count(key) != 0) return nullptr;
    const uint32_t n = lwu(OV(0x0015ffc0));
    int oc = -1;
    bool exact = false;  // (an entry with this header and the moby's own id)
    for (uint32_t cb = 0; cb < n && cb < 0x100; ++cb)
        if (lwu(OV(0x00197300) + cb * 4) == class_ptr && !exact) {
            oc = static_cast<int>(lhu(OV(0x00197a00) + cb * 2));
            exact = oc == class_id;
        }
    // (the item in hand of another player (multi-hero-n.md 15): the table's one entry of its class names the buffer of the player in
    // place, and with both holding the same item the other's was not drawn. Its moby's own id names it)
    // Nor is an entry of another class that names the buffer its: the one the buffer held before (the table keeps it), and the
    // wrench was drawn with that weapon's mesh on its own joints (Daino, 13/12)
    if (!exact && (class_ptr - host_layout::MULTIHERO_ITEMS < host_layout::MULTIHERO_ITEMS_SIZE * host_layout::MULTIHERO_FX_PLAYERS ||
                   class_ptr - (lwu(OV(0x00173e14)) - 0x30000u) < 0x30000u)) {
        oc = class_id;
    }
#if defined(__WIIU__)
    ClassAsset asset;
    bool armor_class = false;
#else
    std::unique_ptr<mrp::MobyClass> asset;
#endif
    if (oc >= 0) {
        auto f = L.files.find(oc);
        int src_level = 0;
        uint32_t src = 0;
        if (f == L.files.end() && g_session_classes && session_class_source(static_cast<uint32_t>(oc), &src_level, &src)) {
            // (a session class: its source class's file, the level's own or, another level's, the import list's)
            if (src_level == L.id) f = L.files.find(static_cast<int>(src));
            else if (auto im = L.imports.find(src_level * 10000 + static_cast<int>(src)); im != L.imports.end())
#if defined(__WIIU__)
                asset = im->second;
            else if (asked != nullptr) return nullptr;
#else
                asset = std::make_unique<mrp::MobyClass>(*im->second);
#endif
            else std::fprintf(stderr, "[mrp] session class %d is level %d's class %u: not in the import list, not drawn\n", oc, src_level, src);
        }
#if defined(__WIIU__)
        if (asset == nullptr && f != L.files.end()) asset = f->second;
#else
        if (asset == nullptr && f != L.files.end()) asset = std::make_unique<mrp::MobyClass>(*f->second);
#endif
    }
    int class_armor = -1;
    if (vd != 0 && vd < ee_game_ram_end())  // the armor's classes: their file k names the armor's two textures
        for (size_t i = 0; i < L.armor.size(); ++i) {
            const auto& v0 = L.armor[i]->packets[0].vdata;
            bool same = lbu(pt + 0xc) * 16u == v0.size();
            for (size_t b = 0; same && b < v0.size(); ++b) same = lbu(vd + static_cast<uint32_t>(b)) == v0[b];
            if (!same) continue;
#if defined(__WIIU__)
            armor_class = true;
            if (asked == nullptr)
#endif
            if (L.armor_s[i] == 0) L.armor_file = class_armor = L.armor_k[i];  // (the first class: its mesh is the file's own)
            if (g_env_debug) std::printf("[mrp] armor class matched by its vertex data: file %d class %d\n", L.armor_k[i], L.armor_s[i]);
#if defined(__WIIU__)
            if (asset == nullptr) asset = L.armor[i];
#else
            if (asset == nullptr) asset = std::make_unique<mrp::MobyClass>(*L.armor[i]);
#endif
            break;
        }
#if defined(__WIIU__)
    if (asked != nullptr) {
        *asked = {std::move(asset), armor_class};
        return nullptr;
    }
#endif
    if (asset == nullptr) {
        L.miss[key] = oc;
        if (g_env_debug) std::printf("[mrp] class header %08x (o_class %d): no asset\n", class_ptr, oc);
        return nullptr;
    }
    if (g_env_debug) std::printf("[mrp] class header %08x: o_class %d -> asset %d (%zu packets)\n", class_ptr, oc, asset->o_class, asset->packets.size());
    L.build_armor_file = class_armor >= 0 ? class_armor : L.armor_file;  // (the file the class's armor textures are)
#if defined(__WIIU__)
    const bool file_alone = classes_ahead_on() && !armor_class && from_file_alone(*asset);
    auto cg = build_class(std::move(asset), file_alone ? 0 : class_ptr);
    cg->file_alone = file_alone;
#else
    auto cg = build_class(std::move(asset), class_ptr);
#endif
    cg->vdata_ptr = vd;
    ClassGpu* r = cg.get();
    L.by_ptr[key] = std::move(cg);
    return r;
}

#if defined(__WIIU__)
// orig: (host) (RAC1_WIIU_MOBY_AHEAD) the vertices and indices a class makes at most (its packets' slots, a triangle a kick)
void class_room(const mrp::MobyClass& c, size_t& verts, size_t& indices) {
    for (const mrp::Packet& p : c.packets) {
        if (p.lod == 2) continue;
        verts += p.n_slots;
        for (const mrp::KickOp& op : p.kicks) indices += op.kind == mrp::KickKind::Vertex && !op.adc ? 3 : 0;
    }
}

// orig: (host) (RAC1_WIIU_MOBY_AHEAD) the classes of the table's entries made, `ms` a call at most (one class more than fits): all of them when
// the level has just been loaded. Left to their first look: one whose file is not all there is to it, under a header several entries share (the
// weapons': the buffer holds another one now)
void classes_ahead(double ms) {
    Level& L = g_level;
    if (!L.loaded || L.ahead_at >= L.ahead.size()) return;
    const double t0 = now_ms();
    const bool whole = !L.ahead_whole;
    const size_t v0 = L.verts.size(), entries = L.ahead.size() - L.ahead_at;
    size_t made = 0, left = 0;
    if (whole) {
        L.ahead_whole = true;
        // (room for everything the level's files can make: no array grows, and is copied, in play)
        size_t v = 0, i = 0;
        for (const auto& [oc, a] : L.files) class_room(*a, v, i);
        for (const auto& [key, a] : L.imports) class_room(*a, v, i);
        v += v / 16;
        L.verts.reserve(v);
        L.indices.reserve(i);
        if (mrpm::mobys_ctx_on()) L.ctx_verts.reserve(v), L.ctx_indices.reserve(i);
    }
    while (L.ahead_at < L.ahead.size()) {
        if (!whole && now_ms() - t0 >= ms) break;
        const auto [ptr, oc] = L.ahead[L.ahead_at++];
        if (ptr == 0 || ptr >= ee_game_ram_end() || L.by_ptr.count(static_cast<uint64_t>(ptr) | static_cast<uint64_t>(static_cast<uint16_t>(oc)) << 32) != 0) continue;
        ClassSource a;
        class_of(ptr, oc, &a);
        if (a.asset == nullptr) continue;
        if (a.armor || !from_file_alone(*a.asset)) {
            size_t same = 0;
            for (const auto& e : L.ahead) same += e.first == ptr ? 1 : 0;
            if (same > 1) {
                ++left;
                continue;
            }
        }
        made += class_of(ptr, oc) != nullptr ? 1 : 0;
    }
    if (whole || made != 0)
        std::printf("[mrp] level %d: %zu classes made ahead of their first look%s (%zu entries looked at, %zu left to it): %zu vertices, the level's %zu now (room for %zu), "
                    "%.1f ms\n", L.id, made, whole ? ", all at the load" : "", entries - (L.ahead.size() - L.ahead_at), left, L.verts.size() - v0, L.verts.size(),
                    L.verts.capacity(), now_ms() - t0);
}

// orig: (host) (RAC1_WIIU_MOBY_AHEAD) the class table is another: the classes made from what the new one names too are kept (the arrays keep the
// others' vertices, until they are too many: false, everything is to be made again), its entries to be looked at ahead
bool classes_table_changed(uint32_t n) {
    Level& L = g_level;
    if (!classes_ahead_on()) return false;
    L.miss.clear();
    L.ahead.clear();
    L.ahead_at = 0;
    for (uint32_t cb = 0; cb < n; ++cb) L.ahead.emplace_back(lwu(OV(0x00197300) + cb * 4), static_cast<int>(lhu(OV(0x00197a00) + cb * 2)));
    for (auto it = L.by_ptr.begin(); it != L.by_ptr.end();) {
        ClassSource a;
        class_of(static_cast<uint32_t>(it->first), static_cast<int16_t>(it->first >> 32), &a);
        if (a.asset == it->second->asset) {
            ++it;
            continue;
        }
        L.dead += it->second->made;
        ++g_class_drops;
        it = L.by_ptr.erase(it);
    }
    if (L.dead <= 60000) return true;
    std::printf("[mrp] level %d: %zu vertices of classes no longer there: the level's made again\n", L.id, L.dead);
    L.dead = 0;
    return false;
}

#endif
}  // namespace

#if defined(__WIIU__)
// orig: (host) see mrp_moby_renderer.h
void mrp_moby_level_ahead(int id, const std::atomic<bool>& stop) {
    if (g_moby_renderer != MobyRenderer::kMrp || stop.load()) return;
    std::unique_ptr<Level> before;
    {
        std::scoped_lock lock(g_made.m);
        if (id == mrpw::kFlightLevel ? g_made.flight != nullptr || g_level.id == id : g_made.level != nullptr && g_made.level->id == id) return;
        if (id != mrpw::kFlightLevel) before = std::move(g_made.level);
        g_made.making = id;
    }
    before.reset();
    auto made = std::make_unique<Level>();
    bool ok = false;
    try {
        ok = read_level(*made, id, &stop) && made->loaded;
    } catch (const std::exception& e) {  // (no memory: it is made at its turn, once the level before is gone)
        std::fprintf(stderr, "[mrp] level %d not made ahead: %s\n", id, e.what());
    }
    if (!ok) made.reset();
    {
        std::scoped_lock lock(g_made.m);
        g_made.making = -1;
        if (ok) (id == mrpw::kFlightLevel ? g_made.flight : g_made.level) = std::move(made);
    }
    g_made.over.notify_all();
}

#endif
// orig: (host) see mrp_moby_renderer.h
void mrp_moby_import(int level, uint32_t cls) {
    std::lock_guard<std::mutex> lock(g_imports_mu);
    const int key = level * 10000 + static_cast<int>(cls);
    for (int k : g_imports)
        if (k == key) return;
    g_imports.push_back(key);
    ++g_imports_gen;
}

// orig: (host) see mrp_moby_renderer.h
void mrp_moby_import_remove(int level, uint32_t cls) {
    std::lock_guard<std::mutex> lock(g_imports_mu);
    const int key = level * 10000 + static_cast<int>(cls);
    const auto it = std::find(g_imports.begin(), g_imports.end(), key);
    if (it == g_imports.end()) return;
    g_imports.erase(it);
    ++g_imports_gen;
}

// orig: (host) see mrp_moby_renderer.h
int mrp_moby_imports_count() {
    std::lock_guard<std::mutex> lock(g_imports_mu);
    return static_cast<int>(g_imports.size());
}

// orig: (host) see mrp_moby_renderer.h
void mrp_moby_imports_clear() {
    std::lock_guard<std::mutex> lock(g_imports_mu);
    if (g_imports.empty()) return;
    g_imports.clear();
    ++g_imports_gen;
}

namespace {

// ---- shaders -----------------------------------------------------------------------------------

const char* kVs = R"(#version 460 core
layout(location = 0) in ivec4 aPosN;
layout(location = 1) in uvec4 aJoint;
layout(location = 2) in uvec4 aWeight;
layout(location = 3) in uvec4 aRgba;
layout(location = 4) in ivec2 aUv;
layout(location = 5) in ivec4 aQ2Pos;
layout(location = 6) in uvec4 aQ2Joint;
layout(location = 7) in uvec4 aQ2Weight;
layout(location = 8) in uint aDraw;  // the draw's index (its base instance: g_draw_ids)

struct Part {
    vec4 clip[4];    // world mode: model -> GL clip (columns)
    vec4 rows[4];    // the VU1 rows R0, R1, R2, T (B+297..B+300)
    vec4 light[8];   // the skinning record's rows (+0x40..+0xbf)
    vec4 sub;        // the sub-mesh colour (bytes)
    ivec4 info;      // joint_first, joint_count, flags (1: sub-mesh colour), 0
};
layout(std430, binding = 0) readonly buffer Joints { vec4 J[]; };
layout(std430, binding = 1) readonly buffer Parts { Part parts[]; };
layout(std430, binding = 2) readonly buffer Cmds { uvec4 cmds[]; };  // x part, y texture word, z layer, w the emissive / material slot
layout(std430, binding = 3) readonly buffer Normals { vec2 normals[]; };

uniform int uMode;       // 0 the world's projection, 1 the VU1's onto the frame
uniform float uProj;     // B+292 x: Q = uProj / w
uniform vec4 uOffset;    // B+296
uniform vec4 uFrame;     // fb width, fb height, x scale, 1 a render target (its rows not flipped)
uniform vec4 uXyOff;     // XYOFFSET x, y (1/16 px), depth a, depth b
uniform float uFogMin;   // B+291 x: the fog's floor
)" RAC1_SHADOW_VS R"(
noperspective out vec4 vColor;
noperspective out vec3 vStq;
noperspective out float vFog;  // the XYZF2's F byte (the GS interpolates it along the triangle)
flat out uvec4 vCmd;
// the shader check (transform feedback)
flat out ivec4 tfPos;
flat out ivec4 tfCol;
flat out vec4 tfStq;
flat out ivec4 tfXyz;
// (the modern lighting: the colour without the key light, the record's first direction; declared last, after the original's
// varyings: their interpolation unchanged)
#ifdef SH_SPLIT
noperspective out vec4 vColorNoKey;
#endif
#ifdef SH_FUR  // (the fur's shells, fur.h)
layout(location = 9) in vec4 aFur;  // the hair's direction, its length / the groom's longest
uniform vec4 uFur;                  // the shell's height 0..1, the longest hair, the lean, the hairs' spacing
smooth out vec3 vFurPos;
smooth out float vFurLen;
smooth out vec3 vFurFlow;
FUR_VERTEX
#endif
#ifdef SH_PIXEL  // (the lighting per pixel, docs/lighting.md: the normal in the record's space and in the world, the vertex's own colour)
smooth out vec3 vNormal;
smooth out vec3 vShNormal;
noperspective out vec3 vTint;
#endif

vec4 joint_row(uint j, int r, int first, int count) {
    return int(j) < count ? J[(first + int(j)) * 4 + r] : vec4(0.0);
}
// the VU0 matrix of a slot (mrp::skin_packet): a joint, or the blend M[j0] w0 + M[j1] w1 (+ M[j2] w2)
void matrix_of(uvec4 jt, uvec4 wt, int first, int count, out vec4 m[4]) {
    if (jt.w == 1u) {
        for (int r = 0; r < 4; ++r) m[r] = joint_row(jt.x, r, first, count);
        return;
    }
    if (jt.w == 0u) {
        for (int r = 0; r < 4; ++r) m[r] = vec4(0.0);
        return;
    }
    float w0 = float(wt.x) * (1.0 / 4096.0) * 16.0, w1 = float(wt.y) * (1.0 / 4096.0) * 16.0, w2 = float(wt.z) * (1.0 / 4096.0) * 16.0;
    for (int r = 0; r < 4; ++r) {
        precise vec4 a = joint_row(jt.x, r, first, count) * w0;
        a = a + joint_row(jt.y, r, first, count) * w1;
        if (jt.w == 3u) a = a + joint_row(jt.z, r, first, count) * w2;
        m[r] = a;
    }
}
// the position: ((R0 x + R1 y) + R2 z) + R3, truncated (FTOI0, saturating), the EE's s16
ivec3 skin_pos(vec4 m[4], ivec3 p) {
    ivec3 q;
    for (int l = 0; l < 3; ++l) {
        precise float a = m[0][l] * float(p.x);
        a = a + m[1][l] * float(p.y);
        a = a + m[2][l] * float(p.z);
        a = a + m[3][l];
        int i = int(clamp(a, -2147483648.0, 2147483520.0));
        q[l] = (i << 16) >> 16;
    }
    return q;
}
// FTOI4, saturating
int ftoi4(float f) {
    return int(clamp(f * 16.0, -2147483648.0, 2147483520.0));
}

void main() {
    uvec4 cmd = cmds[aDraw];
    Part P = parts[cmd.x];
    int first = P.info.x, count = P.info.y;
    vec4 m[4];
    matrix_of(aJoint, aWeight, first, count, m);
    ivec3 q = skin_pos(m, aPosN.xyz);

    // the lighting (skin_packet: the VU0 program's second half and the EE's colour step)
    uint nb = uint(aPosN.w) & 0xffffu;
    vec2 ta = normals[nb & 0xffu], te = normals[(nb >> 8) & 0xffu];
    precise float nx = ta.x * te.x;
    precise float ny = ta.y * te.x;
    float nw = te.y;
    precise vec4 n = m[0] * nx;
    n = n + m[1] * ny;
    n = n + m[2] * nw;
    precise float len2 = n.x * n.x + n.y * n.y;
    len2 = len2 + n.z * n.z;
    float qn = len2 > 0.0 ? 1.0 / sqrt(len2) : 3.4028235e38;
    precise vec4 d = P.light[0] * n.x;
    d = d + P.light[1] * n.y;
    d = d + P.light[2] * n.z;
    precise vec4 dk = d * (-abs(P.light[6]));
    d = max(d, dk);
    precise vec4 a = P.light[3] * d.x;
    a = a + P.light[4] * d.y;
    a = a + P.light[5] * d.z;
    ivec4 col;
    for (int l = 0; l < 4; ++l) {
        precise float c = (a[l] == 0.0 ? 0.0 : a[l] * qn) + P.light[7][l] * 1.0;
        int h = int(floatBitsToUint(c) << 16) >> 16;
        int pr = clamp(h * int(aRgba[l]), -32768, 32767);
        col[l] = (pr >> 7) & 0xff;
    }
    if ((P.info.z & 1) != 0) col = ivec4(P.sub);
#ifdef SH_SPLIT
    vColorNoKey = vec4(col) / 255.0;
    if (uShOn != 0 && (P.info.z & 1) == 0) {  // the same without the key light's term: the shadowed colour
        // (the products recomputed from the record's rows, not from the original's `d`: the original's colour keeps its own operations)
        vec4 dn = P.light[0] * n.x + P.light[1] * n.y + P.light[2] * n.z;
        dn = max(dn, dn * (-abs(P.light[6])));
        vec4 an = P.light[4] * dn.y + P.light[5] * dn.z;
        ivec4 cn;
        for (int l = 0; l < 4; ++l) {
            precise float c = (an[l] == 0.0 ? 0.0 : an[l] * qn) + P.light[7][l] * 1.0;
            int h = int(floatBitsToUint(c) << 16) >> 16;
            int pr = clamp(h * int(aRgba[l]), -32768, 32767);
            cn[l] = (pr >> 7) & 0xff;
        }
        vColorNoKey = vec4(cn) / 255.0;
    }
#endif
#ifdef SH_PIXEL
    vNormal = len2 > 0.0 ? n.xyz * qn : vec3(0.0);
    vec4 nc = mat4(P.clip[0], P.clip[1], P.clip[2], P.clip[3]) * vec4(vNormal, 0.0);
    vShNormal = uShOn != 0 ? (uShInvView * vec4(nc.x / uShProj.x, nc.y / uShProj.y, -nc.w, 0.0)).xyz : vec3(0.0);  // (as sh_clip's point, a direction)
    vTint = vec3(aRgba.rgb) / 128.0;
#endif

    // the VU1 program (micro 0x22d, mrp::vu1_vertex / kick_triangles)
    precise vec4 p = P.rows[3];
    p = p + P.rows[0] * float(q.x);
    p = p + P.rows[1] * float(q.y);
    p = p + P.rows[2] * float(q.z);
    float Q = uProj / p.w;
    float qq = Q;
    if ((aWeight.w & 1u) != 0u) {  // STQ x Q twice: the Q of another slot
        vec4 m2[4];
        matrix_of(aQ2Joint, aQ2Weight, first, count, m2);
        ivec3 q2 = skin_pos(m2, aQ2Pos.xyz);
        precise float w2 = P.rows[3].w;
        w2 = w2 + P.rows[0].w * float(q2.x);
        w2 = w2 + P.rows[1].w * float(q2.y);
        w2 = w2 + P.rows[2].w * float(q2.z);
        qq = Q * (uProj / w2);
    }
    vec3 stq = vec3(float(aUv.x) * (1.0 / 4096.0) * qq, float(aUv.y) * (1.0 / 4096.0) * qq, 1.0 * qq);
    precise float X = p.x * Q + uOffset.x;
    precise float Y = p.y * Q + uOffset.y;
    precise float Z = p.z * Q + uOffset.z;
    int xi = ftoi4(X), yi = ftoi4(Y), zi = ftoi4(Z);

    if (uMode == 0) {
        gl_Position = sh_clip(mat4(P.clip[0], P.clip[1], P.clip[2], P.clip[3]) * vec4(vec3(q), 1.0));
    } else {
        vShWorld = vec3(0.0);  // the GS's frame: x = (X16 - XYOFFSET) / 16 px (the VU's 1/16 px snap), the host's depth a + b Z
        // as homogeneous coordinates with w = 1 / Q = p.w / proj (x w, y w, z w all linear in p) so that the GPU
        // clips at the near plane what the VU's clipping program (0x00a) clips; behind the camera (w <= 0) no snap
        float wq = p.w / uProj;
        float X1 = uFrame.x * 0.5;
        float sx = uFrame.z / X1, sy = 1.0 / (uFrame.y * 0.5);
        vec2 c = vec2(uXyOff.x / 16.0 + X1, uXyOff.y / 16.0 + uFrame.y * 0.5);  // the frame's centre in GS units
        vec2 xy = wq > 0.0 ? vec2(float(xi), float(yi)) / 16.0 * wq : vec2(p.x + uOffset.x * wq, p.y + uOffset.y * wq);
        float zc = (2.0 * (uXyOff.z + uXyOff.w * uOffset.z) - 1.0) * wq + 2.0 * uXyOff.w * p.z;  // (2 (a + b Z) - 1) w, Z = p.z Q + offset.z
        gl_Position = vec4((xy.x - c.x * wq) * sx, (uFrame.w != 0.0 ? 1.0 : -1.0) * (xy.y - c.y * wq) * sy, zc, wq);  // (uFrame.w: a render target's rows)
    }
#ifdef SH_FUR
    {
        vec3 fd = m[0].xyz * aFur.x + m[1].xyz * aFur.y + m[2].xyz * aFur.z;
        float fl = length(fd);
        vec3 fo = fur_offset(n.xyz * qn, fl > 1e-6 ? fd / fl : vec3(0.0), max(aFur.w, 0.0) * uFur.y, uFur.x, uFur.z);
        gl_Position = sh_clip(mat4(P.clip[0], P.clip[1], P.clip[2], P.clip[3]) * vec4(vec3(q) + fo, 1.0));
        vFurPos = vec3(aPosN.xyz);
        vFurFlow = aFur.xyz;
        vFurLen = max(aFur.w, 0.0) * uFur.y;
    }
#endif
    // the fog: the VU1 program's F = min(max(T.w + offset.w, floor), 255) (the moby's, micro 0x22d) or, in the clipping program (0x00a: info.w bit 0),
    // min(max(p.w + offset.w, floor), 255) per vertex; the XYZF2's F is the integer part
    vFog = floor(min(max(((P.info.w & 1) != 0 ? p.w : P.rows[3].w) + uOffset.w, uFogMin), 255.0));
    vColor = vec4(col) / 255.0;
    vStq = stq;
    vCmd = cmd;
    tfPos = ivec4(q, 0);
    tfCol = col;
    tfStq = vec4(stq, p.w);
    tfXyz = ivec4(xi, yi, zi, int(vFog));
}
)";

#include "mrp_pixel_light_glsl.inc"

// the GS's texture functions and alpha test (as runtime/gs/gs_draw.cpp's), the texture level by the
// GS's rule from Q (TEX1 LCM / L / K, MXL) or the GPU's trilinear choice over every mip
const std::string kFsText = R"(#version 460 core
noperspective in vec4 vColor;
noperspective in vec3 vStq;
noperspective in float vFog;
flat in uvec4 vCmd;
#ifdef SH_SPLIT
noperspective in vec4 vColorNoKey;  // (last)
#endif
#ifdef SH_FUR
smooth in vec3 vFurPos;
smooth in float vFurLen;
smooth in vec3 vFurFlow;
uniform vec4 uFur;
uniform sampler3D uFurVol;  // the hairs (rac::fur::hair_volume)
uniform vec4 uFurLook;  // the colour at the root, at the tip, its variation; w how much of the fur is there (far away: less)
FUR_FRAGMENT
#endif
#ifdef SH_PIXEL
smooth in vec3 vNormal;
smooth in vec3 vShNormal;
noperspective in vec3 vTint;
struct Part { vec4 clip[4]; vec4 rows[4]; vec4 light[8]; vec4 sub; ivec4 info; };  // (the vertex shader's)
layout(std430, binding = 1) readonly buffer Parts { Part parts[]; };
#endif
uniform sampler2DArray uTex;
uniform int uTme, uAte, uAtst, uAref, uAfail, uMipMode, uShade, uFge;
// a batch with Z writes whose alpha test's fail mode writes one of colour / Z only (AFAIL FB_ONLY / RGB_ONLY / ZB_ONLY) is
// drawn twice: 0 the colour (no Z writes), 1 the Z (colour masked), each pass keeping the pixels the GS writes that buffer for
uniform int uPass;
uniform vec3 uFogCol;    // FOGCOL (the GS register), 0..1
)" + mrp_shadow_fs() + R"(
#ifdef SH_PIXEL
)"
// (the lights per pixel, Options > Graphics > Per-Pixel Lighting: the engine's src/rac/scene/shaders/model_light.glsl, made a string by
// CMakeLists.txt, then the record's; gen_vk_shaders.py takes the same two texts for Vulkan)
#include <model_light_glsl.inc>
RAC1_MOBY_PIXEL_FS R"(
#endif
out vec4 FragColor;
void main() {
#ifdef SH_FUR
    vec2 hair = fur_coverage(uFurVol, vFurPos, vFurFlow, vFurLen, uFur.w, uFur.x);
    if (hair.x < 0.04) discard;
#endif
    sh_prepare();
    vec4 c = vColor;
#ifdef SH_SPLIT
#ifdef SH_PIXEL
    vec3 c_nokey = vColorNoKey.rgb;
    px_light(c.rgb, c_nokey);
    vec3 c_game = c.rgb;
    c.rgb = sh_apply_split(c.rgb, c_nokey);
#else
    vec3 c_game = c.rgb;  // (the game's colour: an emissive texel's, sh_emissive)
    c.rgb = sh_apply_split(c.rgb, vColorNoKey.rgb);  // the key light's term where the sun is hidden
#endif
    // (the mobys keep the game's point lights - the record's third direction, per vertex: small meshes, and the effects'
    // shells - explosions - are coloured by them; the world takes them per pixel, sh_points). Ours (placed by hand, per
    // class, the emitters) per pixel as the world's: sh_points_moby leaves the game's out (#110)
    c.rgb = sh_points_moby(c.rgb);
#else
    c.rgb = sh_apply(c.rgb);
#endif
    vec4 o = c;
    uint w = vCmd.y;
    if (uTme != 0) {
        vec2 st = vStq.xy / vStq.z;
#ifdef SH_SPLIT
        st = sh_mat_uv(st, vCmd.w & 255u);  // (lava, mud, quicksand: the slow flow)
#endif
        vec4 t;
        if ((w & 1u) != 0u) {
            t = vec4(128.0 / 255.0);
        } else {
            int mips = int((w >> 22) & 7u) + 1;
            float layer = float(vCmd.z);
            if (uMipMode == 0) {
                int mxl = int((w >> 4) & 7u), lcm = int((w >> 7) & 1u), L = int((w >> 8) & 3u);
                float K = float((int(w >> 10) << 20) >> 20) / 16.0;
                float lod = lcm != 0 ? K : log2(1.0 / max(abs(vStq.z), 1e-20)) * float(1 << L) + K;
                int level = lod <= 0.0 ? 0 : min(int(floor(lod + 0.5)), mxl);
                level = min(level, mips - 1);
                t = textureLod(uTex, vec3(st, layer), float(level));
                if (level == 0 && (w & (1u << 25)) != 0u) { FragColor = vec4(1.0, 0.0, 1.0, 1.0); return; }
                if (level == 1 && (w & (1u << 26)) != 0u) { FragColor = vec4(0.0, 1.0, 1.0, 1.0); return; }
            } else {
                float lod = clamp(textureQueryLod(uTex, st).y, 0.0, float(mips - 1));
                t = textureLod(uTex, vec3(st, layer), lod);
            }
        }
        uint tfx = (w >> 1) & 3u, tcc = (w >> 3) & 1u;
        if (tfx == 0u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = tcc != 0u ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (tfx == 1u) { o.rgb = t.rgb; o.a = tcc != 0u ? t.a : c.a; }
        else if (tfx == 2u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a : c.a; }
#ifdef SH_SPLIT
        o.rgb = sh_emissive(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, vCmd.w & 255u);  // (the command's fourth word)
        o.rgb = sh_material(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, tfx == 1u ? vec3(1.0) : c.rgb * (255.0 / 128.0), vCmd.w & 255u);
        o = sh_glass(o, vCmd.w & 255u);
#endif
        if (uShade == 2) o.rgb = t.rgb;
    }
    if (uShade == 1) o.rgb = c.rgb;
    else if (uShade == 3) o.rgb = vec3(0.8);
#ifdef SH_FUR
    o.rgb = fur_tint(o.rgb, uFur.x, hair.y, uFurLook);
#endif
    o = clamp(o, 0.0, 1.0);
    if (uFge != 0) {  // the GS's fogging (PRIM FGE) after the texture function: Cv F + FOGCOL (1 - F), F the byte / 255
        float f = vFog / 255.0;
        o.rgb = o.rgb * f + uFogCol * (1.0 - f);
    }
    float a = o.a * 255.0;
    if (uAte != 0) {
        bool pass = true;
        if (uAtst == 0) pass = false;
        else if (uAtst == 2) pass = a < float(uAref);
        else if (uAtst == 3) pass = a <= float(uAref);
        else if (uAtst == 4) pass = abs(a - float(uAref)) < 0.5;
        else if (uAtst == 5) pass = a >= float(uAref);
        else if (uAtst == 6) pass = a > float(uAref);
        else if (uAtst == 7) pass = abs(a - float(uAref)) >= 0.5;
        if (!pass && uShPass == 1) discard;  // (the shadow map: the cut-outs' passing pixels cast)
        if (!pass && uPass == 0 && (uAfail == 0 || uAfail == 2)) discard;
        if (!pass && uPass == 1 && uAfail != 2) discard;
    }
    FragColor = vec4(o.rgb, min(o.a * (255.0 / 128.0), 1.0));
#ifdef SH_FUR
    FragColor.a *= hair.x * uFurLook.w;
#endif
}
)";
const char* const kFs = kFsText.c_str();

GLuint g_prog = 0, g_tf_prog = 0;
// the modern lighting's variant (SH_SPLIT: the colour without the key light too, a varying more): only while the lighting is
// on, so that the original's program - its interpolation - stays as it was
GLuint g_prog_split = 0;
// the same with the lights per pixel (SH_PIXEL, Per-Pixel Lighting): made when first asked for
GLuint g_prog_pixel = 0;
bool g_prog_pixel_tried = false;
GLuint g_ssbo[4] = {}, g_indirect = 0, g_tf_buf = 0;
GLuint g_samplers[2][16] = {};  // [mip mode][sampler bits]
struct Loc {
    GLint mode, proj, offset, frame, xyoff, tex, tme, ate, atst, aref, afail, mip, shade, fogmin, fge, fogcol, pass;
    ShadowLocs sh;  // (the modern lighting, mrp_lighting.h)
} g_loc{}, g_tf_loc{}, g_loc_split{}, g_loc_pixel{};
// orig: (none) — enhancement: the fur's shells' programs (fur.h; [1] with the modern lighting's variant), made at the first
// furred draw; 0 when one did not build
struct FurProg {
    GLuint prog = 0;
    bool tried = false;
    Loc loc{};
    GLint fur = -1, look = -1, vol = -1;
} g_fur_prog[2];
constexpr GLint kFurUnit = 17;  // the hairs' volume's texture unit (the world's samplers use 0..16, the lighting's 22 on)
GLuint g_fur_volume = 0;
// orig: (host) the draw's program and locations swapped for the lighting's variant while it is on (restored at the scope's end)
struct SplitScope {
    GLuint* prog = nullptr;  // (the variant's, null: the original's program)
    Loc* loc = nullptr;
    SplitScope();
    ~SplitScope();
};

GLuint compile(GLenum type, const char* src) {
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[8192];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrp] the mobys' %s shader did not compile: %s\n", type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
    }
    return s;
}
Loc locs(GLuint p) {
    Loc l;
    l.mode = glGetUniformLocation(p, "uMode");
    l.proj = glGetUniformLocation(p, "uProj");
    l.offset = glGetUniformLocation(p, "uOffset");
    l.frame = glGetUniformLocation(p, "uFrame");
    l.xyoff = glGetUniformLocation(p, "uXyOff");
    l.tex = glGetUniformLocation(p, "uTex");
    l.tme = glGetUniformLocation(p, "uTme");
    l.ate = glGetUniformLocation(p, "uAte");
    l.atst = glGetUniformLocation(p, "uAtst");
    l.aref = glGetUniformLocation(p, "uAref");
    l.afail = glGetUniformLocation(p, "uAfail");
    l.pass = glGetUniformLocation(p, "uPass");
    l.mip = glGetUniformLocation(p, "uMipMode");
    l.shade = glGetUniformLocation(p, "uShade");
    l.fogmin = glGetUniformLocation(p, "uFogMin");
    l.fge = glGetUniformLocation(p, "uFge");
    l.fogcol = glGetUniformLocation(p, "uFogCol");
    l.sh = mrp_lighting_locs(p);
    return l;
}

// orig: (none) — enhancement: see g_fur_prog
FurProg& fur_prog(bool split) {
    FurProg& p = g_fur_prog[split ? 1 : 0];
    if (p.tried) return p;
    p.tried = true;
    auto make = [split](const char* src) {
        std::string t = src;
        const std::string v = "#version 460 core\n";
        t.insert(v.size(), split ? "#define SH_SPLIT 1\n#define SH_MOBY 1\n#define SH_FUR 1\n" : "#define SH_FUR 1\n");
        for (const auto& [name, code] : {std::pair<std::string, const char*>{"FUR_VERTEX\n", rac::fur::kVertexGlsl}, {"FUR_FRAGMENT\n", rac::fur::kFragmentGlsl}})
            if (const size_t at = t.find(name); at != std::string::npos) t.replace(at, name.size(), code);
        return t;
    };
    const std::string vs = make(kVs), fs = make(kFs);
    const GLuint v = compile(GL_VERTEX_SHADER, vs.c_str()), f = compile(GL_FRAGMENT_SHADER, fs.c_str());
    p.prog = glCreateProgram();
    glAttachShader(p.prog, v);
    glAttachShader(p.prog, f);
    glLinkProgram(p.prog);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p.prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[8192];
        glGetProgramInfoLog(p.prog, sizeof log, nullptr, log);
        std::fprintf(stderr, "[fur] the shells' program did not link, no fur: %s\n", log);
        glDeleteProgram(p.prog);
        p.prog = 0;
        return p;
    }
    p.loc = locs(p.prog);
    if (g_fur_volume == 0) {
        const std::vector<uint8_t> texels = rac::fur::hair_volume();
        glActiveTexture(GL_TEXTURE0 + kFurUnit);
        glGenTextures(1, &g_fur_volume);
        glBindTexture(GL_TEXTURE_3D, g_fur_volume);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage3D(GL_TEXTURE_3D, 0, GL_RGBA8, rac::fur::kVolume, rac::fur::kVolume, rac::fur::kVolume, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels.data());
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAX_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        for (const GLenum w : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}) glTexParameteri(GL_TEXTURE_3D, w, GL_REPEAT);
        glActiveTexture(GL_TEXTURE0);
    }
    p.vol = glGetUniformLocation(p.prog, "uFurVol");
    p.fur = glGetUniformLocation(p.prog, "uFur");
    p.look = glGetUniformLocation(p.prog, "uFurLook");
    return p;
}

// orig: (host) a variant of the mobys' program: the same shaders after `defines` (0: it did not link, the mobys drawn without it)
GLuint variant_prog(const char* defines, const char* what) {
    auto with = [defines](const char* src) {
        std::string t = src;
        const std::string v = "#version 460 core\n";
        if (t.compare(0, v.size(), v) == 0) t.insert(v.size(), defines);
        return t;
    };
    const std::string vss = with(kVs), fss = with(kFs);
    const GLuint v3 = compile(GL_VERTEX_SHADER, vss.c_str()), f3 = compile(GL_FRAGMENT_SHADER, fss.c_str());
    GLuint p = glCreateProgram();
    glAttachShader(p, v3);
    glAttachShader(p, f3);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[8192];
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrp] the mobys' %s program did not link, the mobys drawn without it: %s\n", what, log);
        glDeleteProgram(p);
        p = 0;
    }
    glDeleteShader(v3);
    glDeleteShader(f3);
    return p;
}

bool init_gl() {
    if (g_prog != 0) return true;
    p_multi_draw_elements_indirect = reinterpret_cast<PfnMultiDrawElementsIndirect>(glfwGetProcAddress("glMultiDrawElementsIndirect"));
    p_draw_arrays_instanced_base_instance = reinterpret_cast<PfnDrawArraysInstancedBaseInstance>(glfwGetProcAddress("glDrawArraysInstancedBaseInstance"));
    if (p_multi_draw_elements_indirect == nullptr || p_draw_arrays_instanced_base_instance == nullptr) {
        std::fprintf(stderr, "[mrp] no OpenGL 4.6 entry points\n");
        return false;
    }
    std::printf("[mrp] GL %s, %s\n", reinterpret_cast<const char*>(glGetString(GL_VERSION)), reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    const GLuint vs = compile(GL_VERTEX_SHADER, kVs), fs = compile(GL_FRAGMENT_SHADER, kFs);
    g_prog = glCreateProgram();
    glAttachShader(g_prog, vs);
    glAttachShader(g_prog, fs);
    glLinkProgram(g_prog);
    GLint ok = 0;
    glGetProgramiv(g_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[8192];
        glGetProgramInfoLog(g_prog, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrp] the mobys' program did not link, the MRP mobys off: %s\n", log);
        glDeleteProgram(g_prog);
        g_prog = 0;  // (not taken for a working program by the next call)
        return false;
    }
    g_loc = locs(g_prog);
    g_prog_split = variant_prog("#define SH_SPLIT 1\n#define SH_MOBY 1\n", "modern lighting");  // (SH_MOBY: no reflections of the last frame on a moby, sh_material)
    if (g_prog_split != 0) g_loc_split = locs(g_prog_split);
    // the shader check's program: the same vertex shader, its outputs captured
    const GLuint vs2 = compile(GL_VERTEX_SHADER, kVs);
    g_tf_prog = glCreateProgram();
    glAttachShader(g_tf_prog, vs2);
    const char* outs[] = {"tfPos", "tfCol", "tfStq", "tfXyz"};
    glTransformFeedbackVaryings(g_tf_prog, 4, outs, GL_INTERLEAVED_ATTRIBS);
    glLinkProgram(g_tf_prog);
    g_tf_loc = locs(g_tf_prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    glDeleteShader(vs2);
    glGenBuffers(4, g_ssbo);
    rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 4, g_ssbo, "MRP mobys: frame buffers");
    glGenBuffers(1, &g_indirect);
    rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &g_indirect, "MRP mobys: frame buffers");
    glGenBuffers(1, &g_tf_buf);
    rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &g_tf_buf, "MRP mobys: frame buffers");
    float aniso = 1.0f;
    glGetFloatv(kGlMaxAnisotropy, &aniso);
    for (int mm = 0; mm < 2; ++mm)
        for (uint32_t s = 0; s < 16; ++s) {
            GLuint& sm = g_samplers[mm][s];
            glGenSamplers(1, &sm);
            const bool mag = (s & 1) != 0, mn = (s & 2) != 0;
            glSamplerParameteri(sm, GL_TEXTURE_MAG_FILTER, mag ? GL_LINEAR : GL_NEAREST);
            if (mm == 0) glSamplerParameteri(sm, GL_TEXTURE_MIN_FILTER, mn ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST);
            else {
                glSamplerParameteri(sm, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
                glSamplerParameterf(sm, kGlMaxAnisotropy, std::min(aniso, 16.0f));
            }
            glSamplerParameteri(sm, GL_TEXTURE_WRAP_S, (s & 4) != 0 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
            glSamplerParameteri(sm, GL_TEXTURE_WRAP_T, (s & 8) != 0 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        }
    return true;
}

struct MobyVkPush {
    float uOffset[4];
    float uFrame[4];
    float uXyOff[4];
    float uFogCol_Min[4];
    int32_t uMode;
    float uProj;
    int32_t uTme;
    int32_t uAte;
    int32_t uAtst;
    int32_t uAref;
    int32_t uAfail;
    int32_t uMipMode;
    int32_t uShade;
    int32_t uFge;
    int32_t uPass;
    int32_t _pad = 0;
};
static_assert(sizeof(MobyVkPush) == 112);

struct MobyVkPipeKey {
    uint8_t split_prog = 0;  // (0 the original's shaders, 1 the modern lighting's, 2 those with the lights per pixel)
    bool fur = false;  // (the fur's shells, fur.h)
    bool caster = false;
    bool depth_clamp = false;
    bool depth_test = false;
    bool depth_write = false;
    VkCompareOp depth_compare = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkColorComponentFlags color_mask = 0xF;
    uint64_t prim = 0;
    uint64_t alpha = 0;
    VkFormat color_fmt = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormat depth_fmt = VK_FORMAT_D32_SFLOAT_S8_UINT;
    bool has_stencil = true;
    bool ao_mark = false;  // (the pixels drawn set the stencil to 1: the ambient occlusion's mobys, mrp_lighting_ao_moby_mark)
    bool operator==(const MobyVkPipeKey&) const = default;
};

struct MobyVkState {
    bool inited = false;
    bool shutdown_reg = false;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkPipelineLayout pipe_layout = VK_NULL_HANDLE;
    VkShaderModule vs = VK_NULL_HANDLE;
    VkShaderModule fs = VK_NULL_HANDLE;
    VkShaderModule split_vs = VK_NULL_HANDLE;
    VkShaderModule split_fs = VK_NULL_HANDLE;
    std::array<VkShaderModule, 4> fur{};  // the fur's shells' (fur.h): vs, fs, the lighting's variant's; made at the first furred draw
    vk::GpuImage fur_volume{};            // rac::fur::hair_volume, an array of its slices
    VkShaderModule pixel_vs = VK_NULL_HANDLE;
    VkShaderModule pixel_fs = VK_NULL_HANDLE;
    std::vector<std::pair<MobyVkPipeKey, VkPipeline>> pipes;
    vk::RingAlloc joints_alloc{};
    vk::RingAlloc parts_alloc{};
    vk::RingAlloc cmds_alloc{};
    vk::RingAlloc normals_alloc{};
    vk::RingAlloc indirect_alloc{};
} g_vk_moby;

void moby_vk_shutdown() {
    VkDevice dev = vk::device();
    for (Bucket& b : g_level.buckets) {
        if (b.vk_tex.image != VK_NULL_HANDLE) vk::destroy_image_now(b.vk_tex);
    }
    if (g_level.vk_vbo.buffer != VK_NULL_HANDLE) vk::destroy_buffer_now(g_level.vk_vbo);
    if (g_level.vk_ibo.buffer != VK_NULL_HANDLE) vk::destroy_buffer_now(g_level.vk_ibo);
    if (g_level.vk_fur.buffer != VK_NULL_HANDLE) vk::destroy_buffer_now(g_level.vk_fur);
    if (g_vk_moby.fur_volume.image != VK_NULL_HANDLE) vk::destroy_image_now(g_vk_moby.fur_volume);
    g_level.vk_loaded = false;
    if (g_level.id >= 0 && !g_level.gl_loaded) g_level.id = -1;

    for (auto& [k, p] : g_vk_moby.pipes) {
        if (p != VK_NULL_HANDLE) vkDestroyPipeline(dev, p, nullptr);
    }
    g_vk_moby.pipes.clear();
    if (g_vk_moby.vs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g_vk_moby.vs, nullptr);
    if (g_vk_moby.fs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g_vk_moby.fs, nullptr);
    if (g_vk_moby.split_vs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g_vk_moby.split_vs, nullptr);
    if (g_vk_moby.split_fs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g_vk_moby.split_fs, nullptr);
    for (VkShaderModule m : g_vk_moby.fur)
        if (m != VK_NULL_HANDLE) vkDestroyShaderModule(dev, m, nullptr);
    if (g_vk_moby.pixel_vs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g_vk_moby.pixel_vs, nullptr);
    if (g_vk_moby.pixel_fs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, g_vk_moby.pixel_fs, nullptr);
    if (g_vk_moby.pipe_layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(dev, g_vk_moby.pipe_layout, nullptr);
    if (g_vk_moby.set_layout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(dev, g_vk_moby.set_layout, nullptr);
    const bool reg = g_vk_moby.shutdown_reg;
    g_vk_moby = MobyVkState{};
    g_vk_moby.shutdown_reg = reg;
}

bool init_vk() {
    if (g_vk_moby.inited) return true;
    VkDevice dev = vk::device();
    if (dev == VK_NULL_HANDLE) return false;
    if (!g_vk_moby.shutdown_reg) {
        vk::register_shutdown_callback(moby_vk_shutdown);
        g_vk_moby.shutdown_reg = true;
    }

    VkDescriptorSetLayoutBinding bindings[6]{};
    for (uint32_t i = 0; i < 4; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    bindings[4].binding = 4;
    bindings[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[4].descriptorCount = 1;
    bindings[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bindings[5] = bindings[4];  // (the fur's hairs, fur.h)
    bindings[5].binding = 5;

    VkDescriptorSetLayoutCreateInfo dslci{};
    dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 6;
    dslci.pBindings = bindings;
    vkCreateDescriptorSetLayout(dev, &dslci, nullptr, &g_vk_moby.set_layout);

    VkDescriptorSetLayout set_layouts[2] = {
        g_vk_moby.set_layout,
        reinterpret_cast<VkDescriptorSetLayout>(mrp_lighting_vk_set_layout()),
    };
    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(MobyVkPush);

    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 2;
    plci.pSetLayouts = set_layouts;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    vkCreatePipelineLayout(dev, &plci, nullptr, &g_vk_moby.pipe_layout);

    g_vk_moby.vs = vk::create_shader_module(vk::shaders::kMrpMobyVs, sizeof(vk::shaders::kMrpMobyVs));
    g_vk_moby.fs = vk::create_shader_module(vk::shaders::kMrpMobyFs, sizeof(vk::shaders::kMrpMobyFs));
    g_vk_moby.split_vs = vk::create_shader_module(vk::shaders::kMrpMobySplitVs, sizeof(vk::shaders::kMrpMobySplitVs));
    g_vk_moby.split_fs = vk::create_shader_module(vk::shaders::kMrpMobySplitFs, sizeof(vk::shaders::kMrpMobySplitFs));
    g_vk_moby.pixel_vs = vk::create_shader_module(vk::shaders::kMrpMobyPixelVs, sizeof(vk::shaders::kMrpMobyPixelVs));
    g_vk_moby.pixel_fs = vk::create_shader_module(vk::shaders::kMrpMobyPixelFs, sizeof(vk::shaders::kMrpMobyPixelFs));
    g_vk_moby.inited = true;
    return true;
}

VkPipeline get_moby_vk_pipeline(const MobyVkPipeKey& key) {
    for (const auto& [k, p] : g_vk_moby.pipes) {
        if (k == key) return p;
    }
    vk::GraphicsPipelineDesc desc{};
    desc.layout = g_vk_moby.pipe_layout;
    desc.vs = key.split_prog == 2 ? g_vk_moby.pixel_vs : key.split_prog != 0 ? g_vk_moby.split_vs : g_vk_moby.vs;
    desc.fs = key.split_prog == 2 ? g_vk_moby.pixel_fs : key.split_prog != 0 ? g_vk_moby.split_fs : g_vk_moby.fs;
    if (key.fur) {
        desc.vs = g_vk_moby.fur[key.split_prog ? 2 : 0];
        desc.fs = g_vk_moby.fur[key.split_prog ? 3 : 1];
    }
    desc.vertex_bindings = {
        {0, sizeof(GpuVertex), VK_VERTEX_INPUT_RATE_VERTEX},
    };
    desc.vertex_attribs = {
        {0, 0, VK_FORMAT_R16G16B16A16_SINT, static_cast<uint32_t>(offsetof(GpuVertex, pos))},
        {1, 0, VK_FORMAT_R8G8B8A8_UINT, static_cast<uint32_t>(offsetof(GpuVertex, joint))},
        {2, 0, VK_FORMAT_R8G8B8A8_UINT, static_cast<uint32_t>(offsetof(GpuVertex, weight))},
        {3, 0, VK_FORMAT_R8G8B8A8_UINT, static_cast<uint32_t>(offsetof(GpuVertex, rgba))},
        {4, 0, VK_FORMAT_R16G16_SINT, static_cast<uint32_t>(offsetof(GpuVertex, uv))},
        {5, 0, VK_FORMAT_R16G16B16A16_SINT, static_cast<uint32_t>(offsetof(GpuVertex, q2pos))},
        {6, 0, VK_FORMAT_R8G8B8A8_UINT, static_cast<uint32_t>(offsetof(GpuVertex, q2joint))},
        {7, 0, VK_FORMAT_R8G8B8A8_UINT, static_cast<uint32_t>(offsetof(GpuVertex, q2weight))},
    };
    if (key.fur) {  // (its signed bytes as the shader takes them: not every back end has the SNORM vertex format)
        desc.vertex_bindings.push_back({1, 4, VK_VERTEX_INPUT_RATE_VERTEX});
        desc.vertex_attribs.push_back({9, 1, VK_FORMAT_R8G8B8A8_UINT, 0});
    }
    desc.cull_mode = VK_CULL_MODE_NONE;
    desc.depth_clamp = key.depth_clamp;
    desc.depth_test = key.depth_test;
    desc.depth_write = key.depth_write;
    desc.depth_compare = key.depth_compare;
    desc.color_write_mask = key.color_mask;
    desc.color_format = key.color_fmt;
    desc.depth_format = key.depth_fmt;
    desc.has_depth_attachment = key.depth_fmt != VK_FORMAT_UNDEFINED;
    desc.has_stencil_attachment = key.has_stencil;
    if (key.ao_mark && key.has_stencil) {
        desc.stencil_test = true;
        desc.stencil_front = {VK_STENCIL_OP_KEEP, VK_STENCIL_OP_REPLACE, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xff, 0xff, 1};
        desc.stencil_back = desc.stencil_front;
    }
    if (key.caster) {
        desc.depth_bias_enable = true;  // (OpenGL's glPolygonOffset(1.5, 2.0) in mrp_lighting, as the world's casters)
        desc.depth_bias_constant = 2.0f;
        desc.depth_bias_slope = 1.5f;
    } else if (key.fur) {
        desc.blend_enable = true;
        desc.src_alpha_blend = VK_BLEND_FACTOR_ZERO;
        desc.dst_alpha_blend = VK_BLEND_FACTOR_ONE;
    } else {
        gs::DrawState ds{};
        ds.prim = key.prim;
        ds.alpha = key.alpha;
        float fix = 0.0f;
        gs::vk_blend_state(ds, false, desc, fix);
    }
    VkPipeline pipe = vk::create_graphics_pipeline(desc);
    g_vk_moby.pipes.emplace_back(key, pipe);
    return pipe;
}

// orig: (none) — enhancement: the fur's hairs (rac::fur::hair_volume) on the GPU, a layer a slice (FUR_ARRAY, fur.h)
void make_fur_volume_vk() {
    constexpr uint32_t kN = rac::fur::kVolume;
    if (!vk::create_image(kN, kN, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, g_vk_moby.fur_volume, kN, 0,
                          VK_IMAGE_VIEW_TYPE_2D_ARRAY, 1))
        return;
    const std::vector<uint8_t> texels = rac::fur::hair_volume();
    constexpr size_t kSlice = static_cast<size_t>(kN) * kN * 4;
    for (uint32_t z = 0; z < kN; ++z) vk::upload_image_2d(g_vk_moby.fur_volume, texels.data() + z * kSlice, kSlice, 0, 0, static_cast<int>(kN), static_cast<int>(kN), 0, z);
}

void bind_moby_vk_set0(VkCommandBuffer cb, int bucket, uint32_t sampler_bits, int mm) {
    // (the frame's sets kept by what they bind - the texture array, the sampler, the frame's buffers -: a batch binding the same
    // as one before, the casters' passes' too, reuses its set; the transient pools are reset at each frame's start, the cache with them)
    static uint64_t cache_frame = ~0ull;
    static std::map<std::array<uint64_t, 10>, VkDescriptorSet> cache;
    if (cache_frame != vk::frame_number()) {
        cache_frame = vk::frame_number();
        cache.clear();
    }
    const vk::RingAlloc* rb[4] = {&g_vk_moby.joints_alloc, &g_vk_moby.parts_alloc, &g_vk_moby.cmds_alloc, &g_vk_moby.normals_alloc};
    std::array<uint64_t, 10> key = {static_cast<uint64_t>(static_cast<int64_t>(bucket)), (sampler_bits & 15u) | (static_cast<uint64_t>(mm) << 8)};
    for (int i = 0; i < 4; ++i) {
        key[static_cast<size_t>(2 + i * 2)] = reinterpret_cast<uint64_t>(rb[i]->buffer);
        key[static_cast<size_t>(3 + i * 2)] = rb[i]->offset;
    }
    VkDescriptorSet& cached = cache[key];
    if (cached != VK_NULL_HANDLE) {
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vk_moby.pipe_layout, 0, 1, &cached, 0, nullptr);
        return;
    }
    VkDescriptorSet set = vk::alloc_descriptor_set(g_vk_moby.set_layout);
    cached = set;
    VkDescriptorBufferInfo binfo[4] = {
        {g_vk_moby.joints_alloc.buffer, g_vk_moby.joints_alloc.offset, VK_WHOLE_SIZE},
        {g_vk_moby.parts_alloc.buffer, g_vk_moby.parts_alloc.offset, VK_WHOLE_SIZE},
        {g_vk_moby.cmds_alloc.buffer, g_vk_moby.cmds_alloc.offset, VK_WHOLE_SIZE},
        {g_vk_moby.normals_alloc.buffer, g_vk_moby.normals_alloc.offset, VK_WHOLE_SIZE},
    };
    const uint32_t s = sampler_bits & 15u;
    const bool mag = (s & 1u) != 0, mn = (s & 2u) != 0;
    const VkFilter mag_f = mag ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    const VkFilter min_f = (mm == 0) ? (mn ? VK_FILTER_LINEAR : VK_FILTER_NEAREST) : VK_FILTER_LINEAR;
    const VkSamplerMipmapMode mip_m = (mm == 0) ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
    const float aniso = (mm == 0) ? 1.0f : 16.0f;
    const VkSamplerAddressMode ws = (s & 4u) != 0 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    const VkSamplerAddressMode wt = (s & 8u) != 0 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkDescriptorImageInfo iinfo{};
    iinfo.sampler = vk::get_sampler(min_f, mag_f, ws, wt, false, VK_COMPARE_OP_ALWAYS, aniso, mip_m, 1000.0f);
    if (bucket >= 0 && static_cast<size_t>(bucket) < g_level.buckets.size() && g_level.buckets[static_cast<size_t>(bucket)].vk_tex.view != VK_NULL_HANDLE) {
        iinfo.imageView = g_level.buckets[static_cast<size_t>(bucket)].vk_tex.view;
    } else {
        iinfo.imageView = vk::white_texture_array().view;
    }
    iinfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkDescriptorImageInfo finfo{};
    const bool hairs = g_vk_moby.fur_volume.view != VK_NULL_HANDLE;
    finfo.sampler = hairs ? vk::get_sampler(VK_FILTER_LINEAR, VK_FILTER_LINEAR, VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_REPEAT) : iinfo.sampler;
    finfo.imageView = hairs ? g_vk_moby.fur_volume.view : vk::white_texture_array().view;
    finfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet writes[6]{};
    for (uint32_t i = 0; i < 4; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = set;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &binfo[i];
    }
    writes[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[4].dstSet = set;
    writes[4].dstBinding = 4;
    writes[4].descriptorCount = 1;
    writes[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[4].pImageInfo = &iinfo;
    writes[5] = writes[4];
    writes[5].dstBinding = 5;
    writes[5].pImageInfo = &finfo;
    vkUpdateDescriptorSets(vk::device(), 6, writes, 0, nullptr);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vk_moby.pipe_layout, 0, 1, &set, 0, nullptr);
}

// ---- per-frame state ---------------------------------------------------------------------------

#if defined(__WIIU__)
#else
struct PartGpu {
    float clip[16];
    float rows[16];
    float light[32];
    float sub[4];
    int32_t info[4];
};
static_assert(sizeof(PartGpu) == 4 * (16 + 16 + 32 + 4 + 4));

struct DrawCmd {  // DrawElementsIndirectCommand
    uint32_t count, instances, first_index;
    int32_t base_vertex;
    uint32_t base_instance;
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
    bool operator==(const Key&) const = default;
};
struct Batch {
    Key key;
    uint32_t first = 0, count = 0;  // into the frame's draw commands
    std::array<uint32_t, rac::fur::kLengthClasses> fur_first{}, fur_count{};  // its shells' draws by length class (Frame::fur_draws)
    float fur_px = 0.0f;  // a model unit there, in half screen heights
    bool furred = false;
};

#endif
struct Frame {
    bool active = false;
    bool title = false, menu = false, title_menu = false;
    std::vector<PartGpu> parts;
    std::vector<uint32_t> cmds;  // 4 words each
    std::vector<DrawCmd> draws;
    std::array<std::vector<DrawCmd>, rac::fur::kLengthClasses> fur_draws;  // the furred triangles' (fur.h), put after `draws` at the upload
    std::array<uint32_t, rac::fur::kLengthClasses> fur_base{};             // (where; 0 before it)
    std::vector<Batch> batches;
    // per part: the moby, the class, the packet (the shader check)
    struct PartRef {
        uint32_t moby = 0;
        ClassGpu* cls = nullptr;
        uint32_t packet = 0, part = 0;
        bool tint = false;
        uint64_t test = 0, alpha = 0;  // the GS state the MRP draws the part with
    };
    std::vector<PartRef> refs;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    struct Unseen {  // a moby outside the view, its copy cast (g_mcache)
        uint32_t moby = 0;
        int16_t class_id = 0;
        uint32_t joint_first = 0, joint_count = 0, first_ref = 0, refs = 0;  // in unseen_refs
        PrimInfo before;  // the texture in force before its first part
    };
    std::vector<Unseen> unseen;
    std::vector<PartRef> unseen_refs;
#endif
    float proj = 0, offset[4] = {}, fog_min = 0;
    uint64_t prim = 0;
    uint64_t env_test = 0x5360b, env_alpha = 0x44, env_zbuf = 0, env_xyoff = 0;
    bool built = false;
#if defined(__WIIU__)
    bool pending = false;  // (its scene taken, its build left for the drawing: RAC1_WIIU_MOBY_PREP_LATE)
#endif
    bool uploaded = false;
    uint64_t uploaded_at = 0;  // (Vulkan: in which frame, frame_uploaded)
    int mode = 0;
    float normals[0x200] = {};
    std::vector<MrpMat4> joints_all;
#if defined(__WIIU__)
    const std::vector<MrpMat4>* joints_src = nullptr;  // (the joints the draws read: joints_all, or the taken scene's own when nothing is added to them)
    std::vector<mrpm::CtxDraw> ctx;  // (RAC1_WIIU_MOBY_CTX) the draws' second form, one each
    std::vector<mrpm::CtxMoby> mobys;  // (RAC1_WIIU_MOBY_STEPS) the mobys drawn by their meshes' steps (Key::mobys' batches), their blocks
    std::vector<mrpm::CtxBlock> blocks;  // (its first `blocks_n`; the rest kept for the frames to come)
    size_t blocks_n = 0;
    bool by_draws = false;           // (... none: mrpm::frame_by_draws)
    bool ctx_ok = false;             // (... of this frame's normal table)
#endif
    std::vector<MrpMat4> joints_extra;  // the cached casters' joints, after the frame's (mrp_scene's)
    std::vector<glm::vec3> part_pos;    // each part's world origin (a point light's cube takes the parts near it)
    std::vector<float> part_rad;        // a radius around it holding the part (its class's bounding sphere, generous)
    std::vector<uint8_t> part_own;      // 1: a part of an own_view moby (Key::own_view: no world place, not a caster)
    std::vector<glm::mat4> part_w;      // each part's model -> world matrix (the ray tracing's mobys: mrp_moby_rt_frame)
    std::vector<uint32_t> part_moby;    // the moby each part is of (its address; the free hoverboard's 1)
    // the view of each moby drawn into a render target (MrpMoby::rt_proj): B+292 x, B+296, B+291 x as for the frame's
    struct RtView {
        float proj = 0, offset[4] = {}, fog_min = 0;
    };
    std::unordered_map<uint32_t, RtView> rt_views;
    // per moby drawn in the world's view (the light editor's: its pose for "emit moby ... joint <n>", the moby under the mouse):
    // its model -> world matrix (its first part's), its pose's joints in joints_all, its class's bounding sphere in the world
    struct MobyXf {
        uint64_t clock = 0; // frames, clips and phase, including a stopped script
        uint32_t uid = 0, owner = 0, pose = 0;
        const char* hold = "disabled";
        uint32_t clip() const { return (clock >> 24) & 255; }
        int tip = -1;
        bool known = false, pending = false, custom = false;
        uint32_t moby = 0;
        int16_t class_id = 0;
        glm::mat4 W{1.0f};
        uint32_t joint_first = 0, joint_count = 0;
        glm::vec3 centre{0.0f};
        float radius = 0.0f;
        const ClassGpu* cg = nullptr;  // (its class: the joints' bind pose, the vertices the light editor finds a joint by)
    };
    std::vector<MobyXf> xf;
};
Frame g_frame;
const bool g_carry_pose = !std::getenv("RAC1_EXTRAP_POSES") || std::atoi(std::getenv("RAC1_EXTRAP_POSES")) != 0;
void equipped(Frame::MobyXf& x);
// set while mrp_moby_draw_target draws: the target's uniforms in place of the frame's
struct RtDraw {
    const Frame::RtView* view = nullptr;
    float w = 0, h = 0, xo = 0, yo = 0, da = 0, db = 0;
};
const RtDraw* g_rt_draw = nullptr;

// orig: (host) a radius around a part's origin holding it: its class's bounding sphere (class +0x30: centre, radius) by the
// part's scale, half again and a unit more (the animated poses, a cloth's swing); 4 units without a class
float part_radius(const ClassGpu* cg, const glm::dmat4& W) {
    if (cg == nullptr || cg->asset == nullptr) return 4.0f;
    const auto& b = cg->asset->bsphere;
    const float s = static_cast<float>(std::max({glm::length(glm::dvec3(W[0])), glm::length(glm::dvec3(W[1])), glm::length(glm::dvec3(W[2]))}));
    const float r = (std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]) + std::fabs(b[3])) * s;
    return std::isfinite(r) ? r * 1.5f + 1.0f : 4.0f;
}

// the modern lighting's mobys outside the view: the game skins and poses only the mobys it draws, so each drawn moby is
// kept (its parts' world matrices, joints, draws) and, while it stays alive, of its class and where it was, cast from that copy when
// the camera no longer sees it (a static moby - Ratchet's house, a crate - exactly; an animated one with its last pose)
struct CachedRun {
    uint32_t count = 0, first_index = 0, word = 0, layer = 0;
    Key key;
};
struct CachedPart {
    glm::dmat4 W{1.0};
    float rad = 0.0f;  // (Frame::part_rad)
    float rows[16] = {}, light[32] = {}, sub[4] = {};
    int32_t info2 = 0, info3 = 0;
    std::vector<CachedRun> runs;
};
struct CachedMoby {
    int16_t class_id = 0;
    float pos[3] = {};
    uint64_t seen = 0;
    std::vector<MrpMat4> joints;
    std::vector<CachedPart> parts;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    std::vector<Frame::PartRef> refs;  // (its parts as the frame had them)
    PrimInfo before;                   // the texture in force before them
#endif
};
std::unordered_map<uint32_t, CachedMoby> g_mcache;
uint64_t g_mcache_frame = 0;
uint32_t g_mcache_level = 0xffffffffu;
std::vector<size_t> g_prog_marks;  // the GS's primitive count before / after each faithful moby program start (the diff)

// orig: (host) the GS registers an A+D GIF packet at `a` writes (FLG PACKED, every REGS 0xe)
void gif_ad(uint32_t a, uint32_t qwc, std::map<uint8_t, uint64_t>& regs) {
    uint32_t off = 0;
    while (off < qwc) {
        const uint64_t lo = static_cast<uint64_t>(lwu(a + off * 16)) | (static_cast<uint64_t>(lwu(a + off * 16 + 4)) << 32);
        const uint64_t hi = static_cast<uint64_t>(lwu(a + off * 16 + 8)) | (static_cast<uint64_t>(lwu(a + off * 16 + 12)) << 32);
        const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg0 = (lo >> 60) & 0xf;
        const uint32_t nreg = nreg0 == 0 ? 16 : nreg0;
        if (flg != 0) break;
        for (uint32_t i = 0; i < nloop; ++i)
            for (uint32_t r = 0; r < nreg; ++r) {
                const uint32_t q = a + (off + 1 + i * nreg + r) * 16;
                if (((hi >> (4 * r)) & 0xf) != 0xe) continue;
                regs[static_cast<uint8_t>(lbu(q + 8))] = static_cast<uint64_t>(lwu(q)) | (static_cast<uint64_t>(lwu(q + 4)) << 32);
            }
        off += 1 + nloop * nreg;
        if ((lo >> 15) & 1) break;
    }
}

#if defined(__WIIU__)
glm::mat4 world_view_proj(const float* tan = nullptr) {  // as tfrag_render_update builds the world's (`tan`: render_proj_of's)
#else
glm::mat4 world_view_proj() {  // as tfrag_render_update builds the world's
#endif
    const glm::mat4 view = render_view_matrix();
    glm::mat4 proj(0.0f);
    const float fov = glm::radians(60.0f), n = kRenderNear, f = kRenderFar;
#if defined(__WIIU__)
    if (tan == nullptr || !render_proj_of(tan, proj[0][0], proj[1][1])) {
#endif
    proj[0][0] = render_proj_x(g_render_aspect, fov);
    proj[1][1] = render_proj_y(fov);
#if defined(__WIIU__)
    }
#endif
    proj[2][2] = -(f + n) / (f - n);
    proj[3][2] = -(2.0f * f * n) / (f - n);
    proj[2][3] = -1.0f;
    return proj * view;
}

// orig: (host) the model -> world matrix of a part's VU1 rows: the rows are the moby's model axes (x its
// scale) and its translation ((pos - camera) x 1024, w 1) through the draw loop's view (0x166cc0..0x166cf0,
// vf28..vf31: p = (u, c) V); (u, c) = p V^-1 gives the world point camera + u / (1024 c): homogeneous,
// linear in the model point
struct ViewInverse {
    bool ok = false;
    glm::dmat4 inv{1.0};
    glm::dvec3 cam{0.0};
};
ViewInverse view_inverse(const MrpFrame& f) {
    // the loop's transform (vf28..vf31 the view rows): p = x vf28 + y vf29 + z vf30 + w vf31 = A (x, y, z, w),
    // the rows as A's columns
    ViewInverse v;
    glm::dmat4 A;
    const MrpVec4* vr[4] = {&f.view_rows[0], &f.view_rows[1], &f.view_rows[2], &f.view_trans};
    for (int i = 0; i < 4; ++i) A[i] = glm::dvec4(vr[i]->x, vr[i]->y, vr[i]->z, vr[i]->w);
    v.ok = std::fabs(glm::determinant(A)) > 1e-30;
    if (v.ok) v.inv = glm::inverse(A);
    v.cam = glm::dvec3(f.cam_pos.x, f.cam_pos.y, f.cam_pos.z);
    return v;
}
bool world_of_rows(const ViewInverse& v, const MrpMat4& r, glm::dmat4& out) {
    if (!v.ok) return false;
    for (int i = 0; i < 4; ++i) {
        const glm::dvec4 p(r.r[i].x, r.r[i].y, r.r[i].z, r.r[i].w);
        const glm::dvec4 uc = v.inv * p;  // (u, c): the row's world offset x 1024 and its w
        const glm::dvec3 u(uc.x, uc.y, uc.z);
        out[i] = glm::dvec4(u / 1024.0 + v.cam * uc.w, uc.w);
    }
    return true;
}
// orig: (host) world_of_rows the other way: the rows the draw loop would send for a world matrix (the free hoverboard's)
void rows_of_world(const MrpFrame& f, const glm::dmat4& W, MrpMat4& r) {
    glm::dmat4 A;
    const MrpVec4* vr[4] = {&f.view_rows[0], &f.view_rows[1], &f.view_rows[2], &f.view_trans};
    for (int i = 0; i < 4; ++i) A[i] = glm::dvec4(vr[i]->x, vr[i]->y, vr[i]->z, vr[i]->w);
    const glm::dvec3 cam(f.cam_pos.x, f.cam_pos.y, f.cam_pos.z);
    for (int i = 0; i < 4; ++i) {
        const glm::dvec4 p = A * glm::dvec4((glm::dvec3(W[i]) - cam * W[i].w) * 1024.0, W[i].w);
        r.r[i] = MrpVec4{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z), static_cast<float>(p.w)};
    }
}

}  // namespace

// orig: (host) see mrp_moby_renderer.h
bool mrp_moby_active() { return g_frame.active; }

// orig: (host) see mrp_moby_renderer.h
void mrp_world_view_proj(float out[16]) { std::memcpy(out, glm::value_ptr(world_view_proj()), 16 * sizeof(float)); }

// orig: (host) see mrp_moby_renderer.h
bool mrp_moby_ready() {
#if defined(__WIIU__)
    return g_moby_renderer == MobyRenderer::kMrp && mrp_moby_gx2_ready() && g_level.loaded && g_level.id == moby_level_id();
#else
    return g_moby_renderer == MobyRenderer::kMrp && (vk::is_active() ? g_vk_moby.inited : g_prog != 0) && g_level.loaded && g_level.id == moby_level_id();
#endif
}

// orig: (host) see mrp_moby_renderer.h
void mrp_moby_begin_frame(bool title, bool menu_mode, bool title_menu) {
    g_frame.title = title;
    g_frame.menu = menu_mode;
    g_frame.title_menu = title_menu && !menu_mode;
    g_frame.built = false;
#if defined(__WIIU__)
    g_frame.pending = false;
#endif
    g_frame.uploaded = false;
    g_frame.active = false;
    g_prog_marks.clear();
    if (g_moby_renderer != MobyRenderer::kMrp || title) return;
#if defined(__WIIU__)
#if defined(__WIIU__)
    if (!mrp_moby_gx2_ready()) return;  // (the Wii U: the GX2 backend's shaders, ports/wiiu/game/mrp_moby_gx2.cpp)
#else
    if (vk::is_active()) {
        if (!init_vk()) return;
    } else {
        if (!init_gl()) return;
    }
#endif
    const bool fur_new = false;  // (no fur yet)
    const int id = moby_level_id();
    MRP_WIIU_ONCE("begin_frame");
#else
    if (vk::is_active()) {
        if (!init_vk()) return;
    } else {
        if (!init_gl()) return;
    }
    const bool fur_new = fur::begin_frame();  // (Ratchet's Fur turned on or off: the classes made again below)
    const int id = moby_level_id();
#endif
    const int guest = g_mrp_guest_class.load();  // (the free hoverboard's class asked for after the level's load: loaded again with it)
    const bool guest_new = guest >= 0 && guest != g_level.guest_key && guest / 10000 != id;
    const bool imports_new = g_imports_gen.load() != g_level.imports_gen;  // (the import list changed: a session's classes)
    const bool whole = g_level.id != id || (!g_level.missing && ((vk::is_active() && !g_level.vk_loaded) || (!vk::is_active() && !g_level.gl_loaded))) || guest_new;
    if (whole || (imports_new && (g_level.missing || !g_level.loaded || !import_incremental(g_level)))) load_level(id);
#if defined(__WIIU__)
    skins_catch_up(g_level);
#endif
    // the level's loaded classes (0x197300 / 0x197a00, count 0x15ffc0): a new set (the level entered
    // again, a class loaded) forgets the classes resolved by header address
    uint64_t h = 1469598103934665603ull;
    const uint32_t n = std::min<uint32_t>(lwu(OV(0x0015ffc0)), 0x100);
    auto mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    mix(n);
    for (uint32_t cb = 0; cb < n; ++cb) {
        mix(lwu(OV(0x00197300) + cb * 4));
        mix(lhu(OV(0x00197a00) + cb * 2));
    }
#if defined(__WIIU__)
    if (g_level.loaded && h != g_level.table_hash && classes_table_changed(n)) {
        g_level.table_hash = h;
        g_mcache.clear();
    }
#endif
    if (g_level.loaded && (h != g_level.table_hash || fur_new)) {
        g_level.table_hash = h;
#if defined(__WIIU__)
        ++g_level.emptied;
        ++g_class_drops;
#endif
        g_level.by_ptr.clear();
        g_level.miss.clear();
        g_level.guest_gpu.reset();
        g_mcache.clear();  // (the casters kept out of the view: their parts and indices are of the classes dropped here)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        ++g_native_epoch;
#endif
        g_level.verts.clear();
        g_level.indices.clear();
#if defined(__WIIU__)
        g_level.ctx_verts.clear();
        g_level.ctx_indices.clear();
        g_level.ctx_mats.clear();
        g_level.ctx_meshes.clear();
        g_level.ctx_q2s.clear();
        g_level.ctx_order.clear();
        g_level.ctx_steps.clear();
        g_level.ctx_looks.clear();
        g_level.ctx_look_of.clear();
#endif
        g_level.fur.clear();
        g_level.dirty = true;
        g_level.vk_dirty = true;
    }
#if defined(__WIIU__)
    if (classes_ahead_on()) classes_ahead(1.0);
#endif
    g_frame.active = g_level.loaded;
}

#if defined(__WIIU__)
// ---- the mobys' matrices made at their poses (RAC1_WIIU_POSE_HERE: mrp_moby_backend.inc) ----------------------------------------------
namespace {
struct PoseHere {
    // the game's thread makes them in this update: set between two of them, the game standing still. `blocks`: the mobys' MrpMobyShorts
    bool on = false, blocks = false;
    // the last frame built could draw its mobys so (build_frame)
    bool fits = false;
    bool by_time = true;     // (=1: who has the time for it, the last word)
    double room = 0.0;       // how long the game's thread had ended before the main one came to wait for it, ms (over ~4 frames; below 0: waited for)
    uint32_t frame = 0;      // (the host frames whose update ran beside the drawing)
    uint32_t shadow = 0;     // frames without, after a second run of the moby pass
    uint32_t mats = 0, last = 0;  // the matrices of the mobys drawn by their steps: the frame being built's, the one before's
    uint32_t back = 0, moves = 0, frames_on = 0, frames = 0;
    uint32_t shorts = 0, whole = 0, views = 0, whole_views = 0;  // (the log: the mobys drawn from their MrpMobyShorts, the others; the scenes taken with them, those whose view was another)
    uint64_t cmp = 0, diff = 0;                 // (=3)
} g_pose;
int pose_mode() {
    static const int mode = [] {
        const char* const e = std::getenv("RAC1_WIIU_POSE_HERE");
        const int m = e == nullptr ? 1 : std::atoi(e);
        // (what goes through every joint of the scene: they stay there)
        for (const char* v : {"RAC1_MRP_CHECK", "RAC1_MRP_SCENE_CHECK", "RAC1_MRP_SCENE_HASH", "RAC1_MRP_TRACE_MOBY", "RAC1_MRP_CLASS_CHECK", "RAC1_WIIU_REPLICA"})
            if (std::getenv(v) != nullptr) return 0;
        return m;
    }();
    return mode;
}
}  // namespace
bool mrpm::pose_checking() {
    static const bool on = pose_mode() == 3;
    return on;
}

namespace {
// orig: (host) the draw loop's view space -> clip: vp K V^-1 (build_take)
void lean_clip(const glm::dmat4& vp, const ViewInverse& v, float* out) {
    glm::dmat4 K(1.0);
    K[0][0] = K[1][1] = K[2][2] = 1.0 / 1024.0;
    K[3] = glm::dvec4(v.cam, 1.0);
    const glm::mat4 M = glm::mat4(vp * K * v.inv);
    std::memcpy(out, glm::value_ptr(M), sizeof M);
}
// orig: (host) a part's clip matrix: `M` (lean_clip's) times its rows `R`
inline void part_clip(const float* M, const float* R, float* clip) {
    for (int c4 = 0; c4 < 16; c4 += 4) {
        const float x = R[c4], y = R[c4 + 1], z = R[c4 + 2], w = R[c4 + 3];
        clip[c4 + 0] = M[0] * x + M[4] * y + M[8] * z + M[12] * w;
        clip[c4 + 1] = M[1] * x + M[5] * y + M[9] * z + M[13] * w;
        clip[c4 + 2] = M[2] * x + M[6] * y + M[10] * z + M[14] * w;
        clip[c4 + 3] = M[3] * x + M[7] * y + M[11] * z + M[15] * w;
    }
}
// orig: (host) mrpm::CtxMoby::alpha of a context
inline float block_alpha(const mrpm::CtxBlock& c, bool& added) {
    added = c.misc2[1] == 0.0f;
    return added ? c.add[3] : c.tint[3];
}
}  // namespace

// orig: (host) see mrp_moby_backend.inc. On the game's thread, while the main one may be building the frame before: the level's classes and
// meshes change only between two updates
void mrp_moby_draw_make(MrpFrame& f, const MrpMoby& m) {
    if (mrp_moby_draw_open(f, m)) mrp_moby_draw_fill(f, m, f.shorts.back());
}
bool mrp_moby_draw_open(MrpFrame& f, const MrpMoby& m) {
    if (!g_pose.blocks) return false;
    vec_room_zeroed(f.shorts, 1);
    MrpMobyShort& s = f.shorts.emplace_back();
    s.moby = m.moby;
    s.class_id = m.class_id;
    if (!f.short_cam && !m.rt && !m.other_view && m.direct && m.part_count != 0) {
        // (the tangents the drawing will find: the pass runs with them widened, mrp_lod_moby_widen_real)
        lean_clip(glm::dmat4(world_view_proj(mrp_lod_moby_tangents())), view_inverse(f), f.short_clip);
        f.short_drops = g_class_drops;
        f.short_cam = true;
    }
    return true;
}
void mrp_moby_draw_fill(const MrpFrame& f, const MrpMoby& m, MrpMobyShort& s) {
    if (m.rt || m.other_view || !m.direct || m.part_count == 0) return;
    const MrpPart& part = f.parts[m.part_first];
    if (part.has_gs_state && !part.gs_resolved) return;
    const Level& L = g_level;
    const auto it = L.by_ptr.find(static_cast<uint64_t>(m.class_ptr) | static_cast<uint64_t>(static_cast<uint16_t>(m.class_id)) << 32);
    if (it == L.by_ptr.end()) return;
    const ClassGpu& cg = *it->second;
    if (static_cast<int32_t>(g_pose.frame - __atomic_load_n(&cg.pose_from, __ATOMIC_RELAXED)) < 0) return;
    if (!cg.file_alone) {  // (class_of's: the class under this header is still the one it was made from)
        const uint32_t pt = lwu(m.class_ptr);
        if ((pt != 0 && pt < ee_game_ram_end() ? lwu(pt + 8) : 0u) != cg.vdata_ptr) return;
    }
    const uint32_t nparts = std::min(m.part_count, m.packet_count);
    if (nparts == 0 || (nparts != 1 && !m.one_part)) return;
    int lod = 0;
    while (lod < 2 && !(cg.ctx_mesh[lod] >= 0 && cg.ctx_steps[lod].packets == nparts && cg.ctx_steps[lod].first_packet == m.first_packet)) ++lod;
    if (lod == 2) return;
    const float* const R = &part.model_to_view.r[0].x;
    const auto* const light = reinterpret_cast<const float*>(&f.records[m.record_first + 0x40]);
    alignas(32) float clip[16];
    part_clip(f.short_clip, R, clip);
    const mrpm::CtxProj proj{f.proj[1].x, f.proj[5].w, f.proj[0].x};
    const uint32_t want = (m.flags & 0x10) == 0 ? 1u : cg.ctx_steps[lod].kinds;
    const float sub[4] = {static_cast<float>(m.sub_now[0]), static_cast<float>(m.sub_now[1]), static_cast<float>(m.sub_now[2]),
                          static_cast<float>(f.records[m.record_first + ee_byte_addr(0xbc)])};
    alignas(32) mrpm::CtxBlock c;
    bool added[2] = {};
    const mrpm::GpuFloats rules;  // (the contexts' sums alone, as the drawing's: those above in the mode the two threads share)
    if ((want & 1u) != 0) {
        if (mrpm::ctx_fill(clip, R, light, nullptr, part.mscal == 0x00a, proj, c) != mrpm::kCtxYes) return;
        s.block = s.block_sub = mrpm::pose_block(c);
        s.a[0] = s.a[1] = block_alpha(c, added[0]);
        added[1] = added[0];
    }
    if ((want & 2u) != 0) {
        if (mrpm::ctx_fill(clip, R, light, sub, part.mscal == 0x00a, proj, c) != mrpm::kCtxYes) return;
        s.block_sub = mrpm::pose_block(c);
        s.a[1] = block_alpha(c, added[1]);
        if ((want & 1u) == 0) {
            s.block = s.block_sub;
            s.a[0] = s.a[1];
            added[0] = added[1];
        }
    }
    if (s.block == nullptr || s.block_sub == nullptr) return;
    s.test = part.test;
    s.alpha = part.alpha;
    s.past = static_cast<uint16_t>(m.part_count - nparts);
    s.lod = static_cast<uint8_t>(lod);
    s.part = m.part_first;
    s.state = static_cast<uint8_t>((part.gs_resolved && part.has_test ? 1 : 0) | (part.gs_resolved && part.has_alpha ? 2 : 0) | (m.deferred ? 4 : 0) | (added[0] ? 8 : 0) | (added[1] ? 16 : 0));
    s.cg = &cg;
}

// orig: (host) see mrp_moby_backend.inc
bool mrp_moby_view_ok(const MrpFrame& f) { return view_inverse(f).ok; }

// orig: (host) see mrp_moby_backend.inc
bool mrp_moby_pose_place(MrpFrame& f, MrpMoby& m, MrpPosePlace& to) {
    const size_t mi = static_cast<size_t>(&m - f.mobys.data());
    if (!g_pose.blocks || mi >= f.shorts.size() || f.shorts[mi].cg == nullptr) return false;
    MrpMobyShort& s = f.shorts[mi];
    const Level& L = g_level;
    const ClassGpu& cg = *static_cast<const ClassGpu*>(s.cg);
    const mrpm::CtxMesh& M = L.ctx_meshes[static_cast<size_t>(cg.ctx_mesh[s.lod])];
    float* const p = mrpm::pose_place(M);
    if (p == nullptr) return false;
    const MrpVec4* const r = f.parts[m.part_first].model_to_view.r;
    to = {&M, L.ctx_mats.data() + M.first_mat, L.ctx_q2s.data() + M.first_q2, L.ctx_order.data() + M.first_order, {r[0].w, r[1].w, r[2].w, r[3].w}, f.proj[1].x, p};
    s.mats = m.mats = p;
    m.mats_of = cg.asset.get();
    m.mats_gen = L.emptied;
    m.mats_mesh = cg.ctx_mesh[s.lod];
    m.mats_lod = s.lod;
    return true;
}
void mrp_moby_pose_fill(const MrpPosePlace& at, const MrpMat4* joints, uint32_t count) {
    mrpm::pose_fill(*at.mesh, at.mats, at.q2s, at.order, joints, count, at.w, at.proj, at.out);
}
bool mrp_moby_pose_make(MrpFrame& f, MrpMoby& m, const MrpMat4* joints, uint32_t count) {
    MrpPosePlace at;
    if (!g_pose.on || !mrp_moby_pose_place(f, m, at)) return false;
    mrp_moby_pose_fill(at, joints, count);
    return true;
}

// orig: (host) see mrp_moby_backend.inc. (their fourth lane, which no shader reads: 0, 0, 0, 1)
void mrp_moby_joints_back(MrpFrame& f, MrpMoby& m) {
    if (m.mats == nullptr || m.joint_first != MrpMoby::kNoJoints) return;
    const Level& L = g_level;
    int32_t mesh = m.mats_gen == L.emptied ? m.mats_mesh : -1;
    if (mesh < 0)  // (the level's meshes made again since: the same asset's is the same)
        for (const auto& [key, cg] : L.by_ptr)
            if (cg != nullptr && cg->asset.get() == m.mats_of) mesh = cg->ctx_mesh[m.mats_lod];
    m.joint_first = static_cast<uint32_t>(f.joints.size());
    f.joints.resize(f.joints.size() + m.joint_count, MrpMat4{});
    ++g_pose.back;
    if (mesh < 0 || static_cast<size_t>(mesh) >= L.ctx_meshes.size()) return;
    const mrpm::CtxMesh& M = L.ctx_meshes[static_cast<size_t>(mesh)];
    for (uint32_t k = 0; k < M.ones + M.rests; ++k)
        if (const uint32_t j = L.ctx_order[M.first_order + k]; j < m.joint_count) mrpm::pose_joint(m.mats, M, k, f.joints[m.joint_first + j]);
}

// orig: (host) see mrp_moby_backend.inc
void mrp_moby_pose_shadow(MrpFrame& f) {
    if (g_pose.on)
        for (MrpMoby& m : f.mobys) mrp_moby_joints_back(f, m);
    f.shorts.clear();
    f.short_cam = false;
    g_pose.on = g_pose.blocks = false;
    g_pose.shadow = 120;
}

// orig: (host) see mrp_moby_backend.inc: between two updates, on the main thread. The game's thread makes them in a third of the time, the joints
// being in its cache; but where it is the one waited for, what it does is what the frame lasts
void mrp_moby_wiiu_game_timing(double wait_ms, double idle_ms) {
    constexpr double kHere = 110.0 / 1243125.0, kThere = 325.0 / 1243125.0;  // (ms a matrix: the game's thread's, the main one's)
    PoseHere& P = g_pose;
    ++P.frame;
    if (P.shadow != 0) --P.shadow;
    P.room = 0.75 * P.room + 0.25 * std::clamp(idle_ms - wait_ms, -20.0, 20.0);
    const double here = P.last * kHere, there = P.last * kThere;
    if (P.by_time ? -P.room > there + 0.3 : P.room > here + 0.5) {
        P.room += P.by_time ? here : -here;
        P.by_time = !P.by_time;
        ++P.moves;
    }
    const int mode = pose_mode();
    P.blocks = P.fits && mode != 0 && P.shadow == 0 && mrpm::pose_ready();
    P.on = P.blocks && (mode != 1 || P.by_time);
    P.frames_on += P.on ? 1 : 0;
    if (++P.frames == 600) {
        if (P.last != 0) {
            std::printf("[mrp] the mobys' matrices, 600 frames: made at their poses in %u (%u changes; the game's thread %.1f ms before the main one), %u matrices; the joints of %u mobys put back\n",
                        P.frames_on, P.moves, P.room, P.last, P.back);
            std::printf("[mrp] the mobys' blocks: %.1f a frame made where they were drawn, %.1f not; %u scenes, %u of them seen from another view since", P.shorts / 600.0, P.whole / 600.0,
                        P.views + P.whole_views, P.whole_views);
            if (P.cmp != 0) std::printf("; %llu against the drawing's own, %llu differ", static_cast<unsigned long long>(P.cmp), static_cast<unsigned long long>(P.diff));
            if (const uint64_t full = mrpm::pose_without_room(); full != 0) std::printf("; %llu blocks had no room so far", static_cast<unsigned long long>(full));
            std::printf("\n");
        }
        P.frames = P.frames_on = P.moves = P.back = P.shorts = P.whole = P.views = P.whole_views = 0;
    }
}

#endif
namespace {

// orig: (host) the frame's draw list from the scene (mrp_scene_draw(): the real pass's, or its shadow's): parts, draw records, batches
// A drawn part's transforms, computed before build_frame's loop (on the job pool): the part's world matrix (from the rows the
// draw loop sent, or the moby's own transform when the view is singular: rows_ok false), its clip matrix, its lights (the key
// light turned with the level's sun), its position and radius
struct PartPre {
    glm::dmat4 W{1.0};
    bool rows_ok = false;
    float clip[16] = {}, light[32] = {};
    glm::vec3 pos{0.0f};
    float rad = 0.0f;
};
std::vector<PartPre> g_part_pre;            // (kept from frame to frame: their room reused)
std::vector<uint32_t> g_part_pre_first;     // a moby's first slot in g_part_pre (one slot a part, drawn or not)
std::vector<ClassGpu*> g_frame_classes;     // the frame's mobys' classes (class_of)

// orig: (host) one part's PartPre (no state of its own: any thread)
void part_pre(const MrpFrame& f, const MrpMoby& m, const ClassGpu* cg, const MrpPart& part, const ViewInverse& vinv, const glm::dmat4& vp, bool turned,
#if defined(__WIIU__)
              const glm::mat3& turn, PartPre& out, bool extras = true) {
#else
              const glm::mat3& turn, PartPre& out) {
#endif
    glm::dmat4 W(1.0);
    out.rows_ok = world_of_rows(vinv, part.model_to_view, W);
    if (!out.rows_ok) {  // (a singular view: the moby's own transform, 0x2559c0's inputs)
        for (int i = 0; i < 3; ++i)
            W[i] = glm::dvec4(m.rot[i].x * m.scale / 1024.0, m.rot[i].y * m.scale / 1024.0, m.rot[i].z * m.scale / 1024.0, 0.0);
        W[3] = glm::dvec4(m.pos[0], m.pos[1], m.pos[2], 1.0);
    }
    out.W = W;
    const glm::mat4 clip = glm::mat4(vp * W);
    std::memcpy(out.clip, glm::value_ptr(clip), sizeof out.clip);
    for (uint32_t q = 0; q < 8; ++q) std::memcpy(&out.light[q * 4], &f.records[m.record_first + 0x40 + q * 0x10], 16);
    if (turned) {  // the level's own sun (the modern lighting): the record's key light (its first direction, in the part's frame) turned with it
        glm::dmat3 L3(W);
        for (int i = 0; i < 3; ++i) L3[i] = glm::normalize(L3[i]);
        const glm::dvec3 kd(out.light[0], out.light[4], out.light[8]);
        glm::dvec3 t = glm::inverse(L3) * (glm::dmat3(turn) * (L3 * kd));
        if (glm::length(t) > 0.0) t *= glm::length(kd) / glm::length(t);
        out.light[0] = static_cast<float>(t.x);
        out.light[4] = static_cast<float>(t.y);
        out.light[8] = static_cast<float>(t.z);
    }
#if defined(__WIIU__)
    if (!extras) return;  // ((2026-11-09) the Wii U without the modern lighting: its position and radius read by nothing)
#endif
    out.pos = glm::vec3(W[3]) / static_cast<float>(W[3].w != 0.0 ? W[3].w : 1.0);
    out.rad = part_radius(cg, W);
}

// the emissive surfaces of the moby classes (mrp_lighting.h EmissiveSurface): (class, local texture) -> shader slot, made again when the
// list or the preview changes; the slot goes into the draw command's fourth word (bits 27..31 of its texture word until #102's batch 1)
// while the modern lighting is on
struct MobyEmissive {
    uint32_t gen = 0;
    std::unordered_map<uint32_t, uint8_t> slot;
} g_memis;
uint32_t emis_key(int o_class, int local) { return (static_cast<uint32_t>(static_cast<uint16_t>(o_class)) << 8) | (static_cast<uint32_t>(local) & 0xffu); }
// orig: (host) the table brought up to date (the frame's build)
void moby_emissive_refresh() {
    std::vector<EmissiveSurface> list;
    EmissiveSurface pv;
    bool has_pv = false;
    const uint32_t gen = mrp_emissive_snapshot(list, &pv, &has_pv);
    if (gen == g_memis.gen) return;
    g_memis.gen = gen;
    g_memis.slot.clear();
    for (size_t i = 0; i < list.size() && i < static_cast<size_t>(kEmissiveSlots); ++i)
        if (list[i].kind == 3) {
            g_memis.slot[emis_key(list[i].o_class, list[i].tex)] = static_cast<uint8_t>(i + 1);
            static const bool trace = std::getenv("RAC1_LIGHTS_TRACE") != nullptr;
            if (trace)
                std::printf("[lights] emissive moby %d tex %d: slot %zu (the class's local textures in use: mask %08x)\n", list[i].o_class, list[i].tex, i + 1,
                            mrp_moby_class_local_textures(list[i].o_class));
        }
    if (has_pv && pv.kind == 3) g_memis.slot[emis_key(pv.o_class, pv.tex)] = static_cast<uint8_t>(kEmissivePreviewSlot);
}

// orig: (host) the free hoverboard (g_mrp_guest_on, dev_hoverboard.cpp): the guest class (Level::guest) drawn on the hero as the
// frame drew him: his world matrix (his first part's rows) with the class's own scale, lifted g_mrp_guest_lift along his up
// axis, its joints at rest (as the game posed Kalebo III's board standing still), lit by the hero's lights; its near mesh's
// packets drawn after the frame's mobys as one more moby
void append_guest(Frame& F, const MrpFrame& f, const ViewInverse& vinv, const glm::dmat4& vp, bool turned, const glm::mat3& turn) {
    Level& L = g_level;
    if (L.guest == nullptr || F.menu || F.title) return;
    const uint32_t hero = hero_view().moby;
    const MrpMoby* h = nullptr;
    for (const MrpMoby& m : f.mobys)
        if (m.moby == hero && !m.rt && !m.other_view && m.part_count > 0 && m.scale > 0.0f) {
            h = &m;
            break;
        }
    if (h == nullptr) return;
    glm::dmat4 Wh(1.0);
    if (!world_of_rows(vinv, f.parts[h->part_first].model_to_view, Wh)) return;
    if (L.guest_gpu == nullptr) L.guest_gpu = build_class(std::make_unique<mrp::MobyClass>(*L.guest), 0);
    ClassGpu* cg = L.guest_gpu.get();
    const mrp::MobyClass& c = *cg->asset;
    const double k = static_cast<double>(c.scale) / static_cast<double>(h->scale);
    glm::dmat4 W = Wh;
    for (int i = 0; i < 3; ++i) W[i] *= k;
    const glm::dvec3 up = glm::length(glm::dvec3(Wh[2])) > 0.0 ? glm::normalize(glm::dvec3(Wh[2])) : glm::dvec3(0.0, 0.0, 1.0);
    W[3] += glm::dvec4(up * static_cast<double>(g_mrp_guest_lift.load()), 0.0);
    MrpPart part = f.parts[h->part_first];
    rows_of_world(f, W, part.model_to_view);
    PartPre pre;
    part_pre(f, *h, cg, part, vinv, vp, turned, turn, pre);
    const uint32_t jbase = static_cast<uint32_t>(F.joints_all.size());
    const uint32_t nj = std::max<uint32_t>(1, c.joint_count);
    MrpMat4 rest;
    rest.r[0] = {1, 0, 0, 0};
    rest.r[1] = {0, 1, 0, 0};
    rest.r[2] = {0, 0, 1, 0};
    rest.r[3] = {0, 0, 0.333f, 1};  // (Kalebo III's board standing: every joint the identity, raised 0.333)
    F.joints_all.insert(F.joints_all.end(), nj, rest);
    PrimInfo cur_tex;
    cur_tex.word = 1;
    for (size_t pk = 0; pk < c.packets.size() && pk < cg->packets.size(); ++pk) {
        if (c.packets[pk].lod != 0) continue;
        const PacketGpu& pg = cg->packets[pk];
        PartGpu P{};
        for (int r = 0; r < 4; ++r) {
            P.rows[r * 4 + 0] = part.model_to_view.r[r].x;
            P.rows[r * 4 + 1] = part.model_to_view.r[r].y;
            P.rows[r * 4 + 2] = part.model_to_view.r[r].z;
            P.rows[r * 4 + 3] = part.model_to_view.r[r].w;
        }
        std::memcpy(P.clip, pre.clip, sizeof P.clip);
        std::memcpy(P.light, pre.light, sizeof P.light);
        P.info[0] = static_cast<int32_t>(jbase);
        P.info[1] = static_cast<int32_t>(nj);
        P.info[2] = 0;
        P.info[3] = part.mscal == 0x00a ? 1 : 0;
        const uint32_t part_index = static_cast<uint32_t>(F.parts.size());
        F.parts.push_back(P);
        F.part_pos.push_back(pre.pos);
        F.part_rad.push_back(pre.rad);
        F.part_own.push_back(0);
        F.part_w.push_back(glm::mat4(pre.W));
        F.part_moby.push_back(1u);
        for (const Run& run : pg.runs) {
            PrimInfo pi = cur_tex;
            if (run.prim >= 0 && static_cast<size_t>(run.prim) < pg.prims.size()) pi = pg.prims[static_cast<size_t>(run.prim)];
            const uint32_t ci = static_cast<uint32_t>(F.cmds.size() / 4);
            F.cmds.insert(F.cmds.end(), {part_index, pi.word, pi.layer, 0u});
            Key key;
            key.bucket = pi.bucket;
            key.sampler = pi.sampler;
            key.prim = F.prim;
            key.test = F.env_test;
            key.alpha = F.env_alpha;
            key.zbuf = F.env_zbuf;
            Batch* b = F.batches.empty() ? nullptr : &F.batches.back();
            if (b != nullptr && (pi.word & 1) != 0) {
                key.bucket = b->key.bucket;
                key.sampler = b->key.sampler;
            }
            if (b == nullptr || !(b->key == key)) {
                F.batches.push_back(Batch{key, static_cast<uint32_t>(F.draws.size()), 0});
                b = &F.batches.back();
            }
            F.draws.push_back(DrawCmd{run.count, 1, run.first_index, 0, ci});
            ++b->count;
        }
        if (pg.last_prim >= 0 && static_cast<size_t>(pg.last_prim) < pg.prims.size()) cur_tex = pg.prims[static_cast<size_t>(pg.last_prim)];
    }
}

#if defined(__WIIU__)
// ((2026-12-26) the Wii U) the build in two halves. The take reads what the build needs of the game's state (EE memory, the view, the
// classes: a class's first use makes it) with the game's update standing still; the build proper reads the taken scene and this alone, so
// that it may run beside the game's next update (RAC1_WIIU_MOBY_PREP_LATE, mrp_moby_prepare): the update waited for all of it before,
// ~7 ms of Kerwan's 38 a frame
struct TakenIn {
    const MrpFrame* f = nullptr;
    bool kept = false;                    // (the scene stays as it is until the next take: mrp_scene_take)
    bool guest = false;                   // (g_mrp_guest_on)
    glm::dmat4 vp{1.0};
    ViewInverse vinv;
    glm::mat3 turn{1.0f};
    bool turned = false;
    bool lean = false;                    // (the parts' clip matrices from `clip_m` alone: see below)
    bool shorts = false;                  // (the scene's MrpMobyShorts are of the classes there are)
    bool moved = false;                   // (... of another view: their contexts turned to this one, build_frame)
    float clip_m[16] = {};                // the draw loop's view space -> clip (columns)
    std::vector<std::array<float, 3>> sub;  // per moby: +0x90 .. +0x92 (the sub-mesh colour)
    std::vector<int> skin;                // per moby: the skin worn (-1 none)
} g_take;
const int g_env_hide_class = std::getenv("RAC1_MRP_HIDE") != nullptr ? std::atoi(std::getenv("RAC1_MRP_HIDE")) : -9999;  // (testing: a class not drawn)
void build_take(bool keep) {
    Frame& F = g_frame;
    TakenIn& T = g_take;
    MrpFrame& f = mrp_scene_take(keep);
    T.f = &f;
    T.kept = keep;
    T.guest = g_mrp_guest_on.load();
    moby_emissive_refresh();
    for (uint32_t i = 0; i < 0x200; ++i) F.normals[i] = lwc1(OV(0x00166080) + 4 * i);  // the normal table (the overlay's 0x166080: 256 x 2 floats)
    {  // the frame's draw environment (0x13cf10, 11 qwords, render_passes.cpp): TEST_1, ALPHA_1, ZBUF_1, XYOFFSET_1
        std::map<uint8_t, uint64_t> env;
        gif_ad(0x0013cf10, 0xb, env);
        if (env.count(0x47)) F.env_test = env[0x47];
        if (env.count(0x42)) F.env_alpha = env[0x42];
        if (env.count(0x4e)) F.env_zbuf = env[0x4e];
        if (env.count(0x18)) F.env_xyoff = env[0x18];
    }
    T.vp = glm::dmat4(world_view_proj());
    T.vinv = view_inverse(f);
    T.turn = glm::mat3(1.0f);
    T.turned = mrp_lighting_sun_turn(glm::value_ptr(T.turn));
    // (without the modern lighting nothing reads a part's world matrix but its clip matrix, clip = vp K V^-1 p with p the rows the draw loop
    // sent, V its view and K the camera's place and scale (world_of_rows): vp K V^-1 is the frame's - the camera's place cancels in it, in
    // double -, and a part's matrix is one product of floats. RAC1_WIIU_PART_LEAN=0: as before, each part's in double through its world)
    static const bool lean_on = std::getenv("RAC1_WIIU_PART_LEAN") == nullptr || std::atoi(std::getenv("RAC1_WIIU_PART_LEAN")) != 0;
    T.lean = lean_on && g_modern_shadows == 0 && !T.turned && T.vinv.ok && !g_env_debug;
    if (T.lean) lean_clip(T.vp, T.vinv, T.clip_m);
    const size_t n = f.mobys.size();
    g_frame_classes.resize(n);
    g_part_pre_first.resize(n + 1);
    T.sub.resize(n);
    T.skin.resize(n);
    bool skins_on = false;  // (a player wears one: else the mobys are not asked whose hero they are)
    int worn[5] = {-1, -1, -1, -1, -1}, worn_clank[5] = {-1, -1, -1, -1, -1};
    if (skins::on())
        for (int p = 1; p <= 4; ++p) {
            worn[p] = skins::worn_slot(p, skins::Character::Ratchet);
            worn_clank[p] = skins::worn_slot(p, skins::Character::Clank);
            skins_on = skins_on || worn[p] >= 0 || worn_clank[p] >= 0;
        }
    // ((2026-12-27) the heroes' mobys looked up once: skins::hero_of and worn_slot, a lock each, were 0.35 ms of Kerwan's frame for its 375 mobys)
    uint32_t heroes[92];
    uint8_t whose[92];
    const int n_heroes = skins_on ? mp::players_hero_mobys(heroes, whose) : 0;
    const auto skin_of = [&](uint32_t moby, int class_id, const MrpMoby& m) {
        if (!skins_on) return -1;
        // (a Clank captured without an owner, on a pad, keeps the original)
        if (skins::clank_class(class_id)) return m.skin_owner == 0 ? -1 : worn_clank[m.skin_owner];
        if (m.skin_owner != 0) return worn[m.skin_owner];
        if (class_id == 0) return skins::worn_slot(skins::hero_of(moby, class_id), skins::Character::Ratchet);
        for (int i = 0; i < n_heroes; ++i)
            if (heroes[i] == moby) return worn[whose[i]];
        return -1;
    };
    T.shorts = T.lean && n != 0 && f.shorts.size() == n && f.short_cam && f.short_drops == g_class_drops;
    // (an arrival, a scene: the camera moves after the loop has drawn. The clip matrix alone is of the view, 64 bytes of a context's 256: made again
    // where the GPU reads it - but for a scene taken a second time, no update since, the GPU may be reading them: another view then is the long way's)
    T.moved = T.shorts && std::memcmp(T.clip_m, f.short_clip, sizeof T.clip_m) != 0;
    if (T.moved && f.short_used) T.shorts = T.moved = false;
    if (f.short_cam) ++(T.moved || !T.shorts ? g_pose.whole_views : g_pose.views);
    uint32_t slots = 0;
    for (size_t mi = 0; mi < n; ++mi) {
        if (T.shorts && f.shorts[mi].cg != nullptr) {  // (nothing else of it is asked)
            const MrpMobyShort& s = f.shorts[mi];
            g_frame_classes[mi] = const_cast<ClassGpu*>(static_cast<const ClassGpu*>(s.cg));
            g_part_pre_first[mi] = slots;
            T.skin[mi] = skin_of(s.moby, s.class_id, f.mobys[mi]);
            continue;
        }
        const MrpMoby& m = f.mobys[mi];
        g_frame_classes[mi] = class_of(m.class_ptr, m.class_id);
        if (T.shorts && f.short_drops != g_class_drops) {  // (a class of theirs may be the one it dropped: all of them the long way)
            T.shorts = false;
            mi = ~size_t{0};
            slots = 0;
            continue;
        }
        g_part_pre_first[mi] = slots;
        if (g_frame_classes[mi] != nullptr && m.class_id != g_env_hide_class) slots += std::min(m.part_count, m.packet_count);
        T.sub[mi] = {static_cast<float>(lbu(m.moby + 0x90)), static_cast<float>(lbu(m.moby + 0x91)), static_cast<float>(lbu(m.moby + 0x92))};
        T.skin[mi] = skin_of(m.moby, m.class_id, m);
        if (m.part_count > 0) {  // (its first part's DIRECT read now, as a shadow frame's is at its capture)
            MrpPart& p0 = f.parts[m.part_first];
            if (!p0.gs_resolved && p0.has_gs_state) {
                std::map<uint8_t, uint64_t> regs;
                gif_ad(p0.direct_data, p0.direct_qwc, regs);
                p0.has_test = regs.count(0x47) != 0;
                p0.has_alpha = regs.count(0x42) != 0;
                if (p0.has_test) p0.test = regs[0x47];
                if (p0.has_alpha) p0.alpha = regs[0x42];
                p0.gs_resolved = true;
            }
        }
    }
    g_part_pre_first[n] = slots;
    if (!T.lean && g_part_pre.size() < slots) g_part_pre.resize(slots);
    if (skins_on) {  // (the skins drawn: their pictures asked for, skins_catch_up)
        uint64_t drawn = 0;
        for (size_t mi = 0; mi < n; ++mi)
            if (T.skin[mi] >= 0 && T.skin[mi] < 64) drawn |= 1ull << T.skin[mi];
        if (drawn != 0) skins::ask(drawn);
    }
}
#endif
void build_frame() {
    Frame& F = g_frame;
    F.built = true;
#if !defined(__WIIU__)  // (the Wii U: build_take's)
    moby_emissive_refresh();
#endif
    const bool emis = !g_memis.slot.empty() && g_modern_shadows != 0;  // (RAC1_EMISSIVE=0: the shaders ignore the emissive slots, uEmis[0])
    F.parts.clear();
    F.part_pos.clear();
    F.part_rad.clear();
    F.part_own.clear();
    F.part_w.clear();
    F.part_moby.clear();
    F.cmds.clear();
    F.draws.clear();
#if defined(__WIIU__)
    F.ctx.clear();
    F.ctx_ok = false;
    F.mobys.clear();
    F.blocks_n = 0;
    const bool ctx_on = mrpm::mobys_ctx_on();
#endif
    for (std::vector<DrawCmd>& d : F.fur_draws) d.clear();
    F.fur_base = {};
    F.batches.clear();
    F.refs.clear();
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    F.unseen.clear();
    F.unseen_refs.clear();
#endif
    F.xf.clear();
    if (g_frame_extrap && g_carry_pose) extrap_pose::reset();
    F.rt_views.clear();
#if defined(__WIIU__)
    const MrpFrame& f = *g_take.f;
    F.joints_all.clear();
    // (without the casters' cache and the free hoverboard nothing is added to the scene's joints: read where they are, the taken scene
    // stays as it is until the next take - no copy)
    const bool joints_own = !g_take.kept || g_modern_shadows != 0 || g_take.guest;
    F.joints_src = joints_own ? &F.joints_all : &f.joints;
    MrpFrame& scene = const_cast<MrpFrame&>(f);  // (its joints alone, put back in it: mrp_moby_joints_back)
    if (joints_own) {
        for (MrpMoby& m : scene.mobys) mrp_moby_joints_back(scene, m);
        vec_room_zeroed(F.joints_all, f.joints.size());  // (the Wii U: the frame's poses - ~0.6 MB on Kerwan - into zeroed cache lines, vec_room.h)
        F.joints_all.assign(f.joints.begin(), f.joints.end());
    }
#else
    const MrpFrame& f = mrp_scene_draw();
    for (uint32_t i = 0; i < 0x200; ++i) F.normals[i] = lwc1(OV(0x00166080) + 4 * i);  // the normal table (the overlay's 0x166080: 256 x 2 floats)
    F.joints_all.assign(f.joints.begin(), f.joints.end());
#endif
    F.mode = F.menu ? 1 : g_mrp_moby_projection;
    F.fog_min = f.proj[0].x;
    F.proj = f.proj[1].x;
    F.offset[0] = f.proj[5].x;
    F.offset[1] = f.proj[5].y;
    F.offset[2] = f.proj[5].z;
    F.offset[3] = f.proj[5].w;
    {  // B+292: the PRIM GIF tag (PRE bit 46, PRIM bits 47..57, the y lane's bits 14 / 15..25)
        uint32_t y;
        std::memcpy(&y, &f.proj[1].y, 4);
        F.prim = (y >> 15) & 0x7ff;
    }
#if defined(__WIIU__)
    const glm::dmat4& vp = g_take.vp;
    const ViewInverse& vinv = g_take.vinv;
    const glm::mat3& turn = g_take.turn;
    const bool turned = g_take.turned;
#else
    {  // the frame's draw environment (0x13cf10, 11 qwords, render_passes.cpp): TEST_1, ALPHA_1, ZBUF_1, XYOFFSET_1
        std::map<uint8_t, uint64_t> env;
        gif_ad(0x0013cf10, 0xb, env);
        if (env.count(0x47)) F.env_test = env[0x47];
        if (env.count(0x42)) F.env_alpha = env[0x42];
        if (env.count(0x4e)) F.env_zbuf = env[0x4e];
        if (env.count(0x18)) F.env_xyoff = env[0x18];
    }
    const glm::dmat4 vp = glm::dmat4(world_view_proj());
    const ViewInverse vinv = view_inverse(f);
    glm::mat3 turn(1.0f);  // (the modern lighting's sun turned by the level's file: the mobys' key light with it)
    const bool turned = mrp_lighting_sun_turn(glm::value_ptr(turn));
#endif
    PrimInfo cur_tex;  // the GS's texture state along the chain (before the first switch: the white texture)
    cur_tex.word = 1;
#if defined(__WIIU__)
    const PrimInfo* cur_late = nullptr;  // (RAC1_WIIU_MOBY_STEPS: the one in force, not copied to cur_tex yet; null: cur_tex is)
#endif
    F.joints_extra.clear();
    // the casters' cache, with the lighting on in the world's projection
    static const bool cache_off = std::getenv("RAC1_SHADOW_MCACHE") != nullptr && std::atoi(std::getenv("RAC1_SHADOW_MCACHE")) == 0;  // (testing)
    const bool caching = g_modern_shadows != 0 && F.mode == 0 && !F.menu && !F.title && !cache_off;
    ++g_mcache_frame;
    if (!caching || g_mcache_level != static_cast<uint32_t>(moby_level_id())) {
        g_mcache.clear();
        g_mcache_level = moby_level_id();
    }
    // the mobys' classes (in the mobys' order, on this thread: a class's first use loads it to the GPU), then each drawn part's
    // transforms (its world matrix, clip matrix, lights, position, radius: pure arithmetic on the scene) on the job pool, a
    // chunk of mobys per job, each part into its own slot; the loop below takes them in order: the same lists as one moby
    // after another (RAC1_JOBS=1), on any number of threads
#if defined(__WIIU__)
    const int hide_class = g_env_hide_class;
#else
    static const int hide_class = std::getenv("RAC1_MRP_HIDE") != nullptr ? std::atoi(std::getenv("RAC1_MRP_HIDE")) : -9999;  // (testing: a class not drawn)
    g_frame_classes.resize(f.mobys.size());
    g_part_pre_first.resize(f.mobys.size() + 1);
    {
        uint32_t slots = 0;
        for (uint32_t mi = 0; mi < f.mobys.size(); ++mi) {
            const MrpMoby& m = f.mobys[mi];
            g_frame_classes[mi] = class_of(m.class_ptr, m.class_id);
            g_part_pre_first[mi] = slots;
            if (g_frame_classes[mi] != nullptr && m.class_id != hide_class) slots += std::min(m.part_count, m.packet_count);
        }
        g_part_pre_first[f.mobys.size()] = slots;
        if (g_part_pre.size() < slots) g_part_pre.resize(slots);
    }
#endif
#if defined(__WIIU__)
    // ((2026-11-09) the Wii U without the modern lighting: the parts' positions, radii, world matrices, owners, mobys, references and
    // the light editor's frames - read by the modern lighting's casters, the PC's ray tracing, its light editor and its checks alone -
    // not made: ~3 ms of Kerwan's mobys' prepare, which the game's update waits for)
#if defined(__WIIU__)
    const bool extras = g_modern_shadows != 0;
#else
    const bool extras = true;
#endif
#endif
#if defined(__WIIU__)
    const bool lean = g_take.lean;  // (each part's matrices made in its place below)
    // ((2026-12-26) RAC1_WIIU_MOBY_STEPS, 0: off) the mobys drawn by their meshes' steps (mrpm::CtxStep): those in the world's view, with their own
    // textures, their parts all alike and the ones a mesh is made of. Each one's block is made here (no part, no draw command)
    static const bool steps_on = std::getenv("RAC1_WIIU_MOBY_STEPS") == nullptr || std::atoi(std::getenv("RAC1_WIIU_MOBY_STEPS")) != 0;
    static const bool tracing = std::getenv("RAC1_MRP_TRACE_MOBY") != nullptr;
    const bool by_steps = steps_on && lean && ctx_on && !extras && !emis && F.mode == 0 && !F.by_draws && !tracing && mrp_moby_gx2_steps_ready() &&
                          std::memcmp(F.normals, g_level.ctx_normals.data(), sizeof F.normals) == 0;
    const mrpm::CtxProj ctx_proj{F.proj, F.offset[3], F.fog_min};
    g_pose.fits = by_steps && !joints_own;
    g_pose.last = std::exchange(g_pose.mats, 0u);
    if (!lean)
#endif
    jobs::parallel_for(f.mobys.size(), 8, [&](size_t b, size_t e) {
        for (size_t mi = b; mi < e; ++mi) {
            const MrpMoby& m = f.mobys[mi];
            const ClassGpu* cg = g_frame_classes[mi];
            if (cg == nullptr || m.class_id == hide_class) continue;
            const uint32_t nparts = std::min(m.part_count, m.packet_count);
            for (uint32_t k = 0; k < nparts; ++k) {
                const uint32_t pk = m.first_packet + k;
                if (pk >= cg->packets.size() || cg->asset->packets[pk].lod == 2) continue;
#if defined(__WIIU__)
                part_pre(f, m, cg, f.parts[m.part_at(k)], vinv, vp, turned, turn, g_part_pre[g_part_pre_first[mi] + k], extras);
#else
                part_pre(f, m, cg, f.parts[m.part_first + k], vinv, vp, turned, turn, g_part_pre[g_part_pre_first[mi] + k]);
#endif
            }
        }
    });
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    const uint32_t table = lwu(OV(0x0015ffd8));  // the mobys' table
#endif
#if defined(__WIIU__)
    // a moby drawn by the steps of its class's mesh `lod`: `x` with its blocks and its matrices, or its joints; `past` its parts past the mesh's
    const auto add_by_steps = [&](mrpm::CtxMoby& x, const ClassGpu* cg, int lod, uint64_t test, uint64_t alpha, bool deferred, uint32_t past) {
        const ClassGpu::Steps& st = cg->ctx_steps[lod];
        x.mesh = static_cast<uint32_t>(cg->ctx_mesh[lod]);
        if (st.before) x.look = ctx_look(g_level, cur_late != nullptr ? *cur_late : cur_tex, false);
        g_pose.mats += g_level.ctx_meshes[x.mesh].mats;
        Key key;
        key.prim = F.prim;
        key.test = test;
        key.alpha = alpha;
        key.zbuf = F.env_zbuf;
        key.deferred = deferred;
        key.mobys = true;
        if (F.batches.empty() || !(F.batches.back().key == key)) F.batches.push_back(Batch{key, static_cast<uint32_t>(F.mobys.size()), 0});
        ++F.batches.back().count;
        F.mobys.push_back(x);
        g_st.parts += st.packets;
        ++g_st.draws;
        if (st.leaves != nullptr) cur_late = st.leaves;
        if (past >= cg->shadow_packets) {  // (the shadow mesh's parts, as below)
            if (cg->shadow_leaves != nullptr) cur_late = cg->shadow_leaves;
        } else {
            const mrp::MobyClass& c = *cg->asset;
            for (uint32_t k = 0; k < past; ++k)
                for (size_t q = 0; q < c.packets.size(); ++q)
                    if (c.packets[q].lod == 2 && c.packets[q].index_in_lod == k) {
                        const PacketGpu& sg = cg->packets[q];
                        if (sg.last_prim >= 0 && static_cast<size_t>(sg.last_prim) < sg.prims.size()) cur_late = &sg.prims[static_cast<size_t>(sg.last_prim)];
                    }
        }
    };
    const auto of_short = [](const MrpMobyShort& s, mrpm::CtxMoby& x) {
        x.ctx = s.block;
        x.sub = s.block_sub;
        x.alpha[0] = s.a[0];
        x.alpha[1] = s.a[1];
        x.added = s.state >> 3 & 3u;
        x.mats = s.mats;
        x.joint_first = s.joint_first;
        x.joint_count = s.joint_count;
    };
    if (by_steps && g_take.shorts) scene.short_used = true;
    if (by_steps && g_take.shorts && g_take.moved) {
        std::memcpy(scene.short_clip, g_take.clip_m, sizeof scene.short_clip);
        for (const MrpMobyShort& s : f.shorts) {
            if (s.cg == nullptr) continue;
            alignas(32) float clip[16];
            part_clip(g_take.clip_m, &f.parts[s.part].model_to_view.r[0].x, clip);
            mrpm::pose_block_clip(s.block, clip);
            if (s.block_sub != s.block) mrpm::pose_block_clip(s.block_sub, clip);
        }
        mrpm::pose_clips_end();
    }
#endif
    for (uint32_t mi = 0; mi < f.mobys.size(); ++mi) {
#if defined(__WIIU__)
        if (by_steps && g_take.shorts && f.shorts[mi].cg != nullptr && g_take.skin[mi] < 0 && f.shorts[mi].class_id != hide_class && !mrpm::pose_checking()) {
            const MrpMobyShort& s = f.shorts[mi];
            mrpm::CtxMoby x;
            of_short(s, x);
            ++g_st.mobys;
            ++g_pose.shorts;
            g_st.shadow_parts += s.past;
            add_by_steps(x, static_cast<const ClassGpu*>(s.cg), s.lod, (s.state & 1) != 0 ? s.test : F.env_test, (s.state & 2) != 0 ? s.alpha : F.env_alpha, (s.state & 4) != 0, s.past);
            continue;
        }
#endif
        const MrpMoby& m = f.mobys[mi];
        const bool own_view = F.title_menu && m.other_view && !m.rt;
#if defined(__WIIU__)
        // (a hero or a Clank wearing a skin: build_take's)
        const int skin_slot = g_take.skin[mi];
        const bool clank = skins::clank_class(m.class_id);
#else
        // A Clank captured without an owner (e.g. on a pad) keeps the original.
        const bool clank = skins::clank_class(m.class_id);
        const int owner = clank || m.skin_owner ? m.skin_owner : skins::on() ? skins::hero_of(m.moby, m.class_id) : 0;
        const int skin_slot = owner == 0 ? -1 : skins::worn_slot(owner, clank ? skins::Character::Clank : skins::Character::Ratchet);
#endif
        CachedMoby* cm = nullptr;
        size_t cm_used = 0;  // (the moby's cached parts kept as they are, each one's room reused: no allocations frame after frame)
        struct Trim {
            CachedMoby*& cm;
            size_t& used;
            ~Trim() {
                if (cm != nullptr) cm->parts.resize(used);
            }
        } trim{cm, cm_used};
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        // (not the Vendor's own, made in the frame's packets for one picture: nothing says afterwards that they are gone)
        if (caching && !own_view && m.moby >= table) {
#else
        if (caching && !own_view) {
#endif
            cm = &g_mcache[m.moby];
            cm->class_id = m.class_id;
            std::memcpy(cm->pos, m.pos, sizeof cm->pos);
            cm->seen = g_mcache_frame;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            cm->refs.clear();
            cm->before = cur_tex;
#endif
            cm->joints.clear();
            for (uint32_t j = 0; j < m.joint_count && m.joint_first + j < f.joints.size(); ++j) cm->joints.push_back(f.joints[m.joint_first + j]);
        }
        ClassGpu* cg = g_frame_classes[mi];
        if (cg == nullptr) {
            ++g_st.no_asset_mobys;
            continue;
        }
        static const bool class_check = std::getenv("RAC1_MRP_CLASS_CHECK") != nullptr;  // (testing: the class the MRP draws vs the game's)
        if (class_check) {
            ++g_st.cc_mobys;
            const uint32_t pt = lwu(m.class_ptr), vd = pt != 0 && pt < ee_game_ram_end() ? lwu(pt + 8) : 0, vn = pt != 0 && pt < ee_game_ram_end() ? lbu(pt + 0xc) * 16u : 0;
            const auto& v0 = cg->asset->packets.empty() ? std::vector<uint8_t>{} : cg->asset->packets[0].vdata;
            bool same = vd != 0 && vn == v0.size();
            for (size_t i = 0; same && i < v0.size(); ++i) same = lbu(vd + static_cast<uint32_t>(i)) == v0[i];
            const bool id_ok = cg->asset->o_class == m.class_id || m.class_id == 0 || cg->asset->o_class < 0;  // (an armor-matched asset: by its vertex data)
            if (!same || !id_ok) {
                ++g_st.cc_bad;
                static int shown = 0;
                if (shown++ < 20)
                    std::printf("[mrp-class] moby %08x class %d header %08x: asset o_class %d, first packet's vertex data %s (EE %u bytes at %08x, asset %zu)\n", m.moby,
                                m.class_id, m.class_ptr, cg->asset->o_class, same ? "equal" : "DIFFERS", vn, vd, v0.size());
            if (!same || !id_ok) {
                static int shown_t = 0;
                if (shown_t++ < 3) {
                    std::printf("[mrp-class]  the class table (%u):", lwu(OV(0x0015ffc0)));
                    for (uint32_t cb = 0; cb < lwu(OV(0x0015ffc0)) && cb < 0x100; ++cb)
                        if (lwu(OV(0x00197300) + cb * 4) == m.class_ptr || lhu(OV(0x00197a00) + cb * 2) == static_cast<uint32_t>(m.class_id) ||
                            lhu(OV(0x00197a00) + cb * 2) == static_cast<uint32_t>(cg->asset->o_class))
                            std::printf(" [%u] %08x id %u", cb, lwu(OV(0x00197300) + cb * 4), lhu(OV(0x00197a00) + cb * 2));
                    std::printf("\n");
                }
            }
            }
        }
        if (m.class_id == hide_class) continue;
        ++g_st.mobys;
        const mrp::MobyClass& c = *cg->asset;
        if (m.rt) {  // its own view: the block the draw loop sent at its call
            Frame::RtView& rv = F.rt_views[m.moby];
            rv.fog_min = m.rt_proj[0].x;
            rv.proj = m.rt_proj[1].x;
            rv.offset[0] = m.rt_proj[5].x;
            rv.offset[1] = m.rt_proj[5].y;
            rv.offset[2] = m.rt_proj[5].z;
            rv.offset[3] = m.rt_proj[5].w;
        }
        // the moby's GS state: the frame's, or the one its first part's DIRECT sets (the fade / alpha test, 0x2559c0)
        uint64_t test = F.env_test, alpha = F.env_alpha;
        if (m.part_count > 0 && f.parts[m.part_first].gs_resolved) {  // (a shadow frame's: read at its capture)
            if (f.parts[m.part_first].has_test) test = f.parts[m.part_first].test;
            if (f.parts[m.part_first].has_alpha) alpha = f.parts[m.part_first].alpha;
        } else if (m.part_count > 0 && f.parts[m.part_first].has_gs_state) {
            std::map<uint8_t, uint64_t> regs;
            gif_ad(f.parts[m.part_first].direct_data, f.parts[m.part_first].direct_qwc, regs);
            if (regs.count(0x47)) test = regs[0x47];
            if (regs.count(0x42)) alpha = regs[0x42];
        }
        // the sub-mesh colour (0x255870 over the chain, the record's +0xbc alpha: mrp_scene_asset)
#if defined(__WIIU__)
        ++g_pose.whole;
        const bool is_short = g_take.shorts && f.shorts[mi].cg != nullptr;  // (its +0x90 not read at the take)
        float sub[4] = {is_short ? static_cast<float>(m.sub_now[0]) : g_take.sub[mi][0], is_short ? static_cast<float>(m.sub_now[1]) : g_take.sub[mi][1],
                        is_short ? static_cast<float>(m.sub_now[2]) : g_take.sub[mi][2],
                        static_cast<float>(f.records[m.record_first + ee_byte_addr(0xbc)])};  // (the record holds host-order words: its PS2 byte +0xbc)
#else
        float sub[4] = {static_cast<float>(lbu(m.moby + 0x90)), static_cast<float>(lbu(m.moby + 0x91)), static_cast<float>(lbu(m.moby + 0x92)),
                        static_cast<float>(f.records[m.record_first + 0xbc])};
#endif
        bool use_sub = (m.flags & 0x10) != 0;
        // The pause preview has the same eye packet but no pulse or tint flag.
        const bool preview = m.rt && m.class_id == 601 && !use_sub;
        if (clank && skin_slot >= 0 && (use_sub || preview)) {
            if (const auto eyes = skins::eye_colour(skin_slot)) {
                const auto rgb = skins::clank_eyes(*eyes, sub[0], sub[1], sub[2], preview);
                std::copy(rgb.begin(), rgb.end(), sub);
                use_sub = true;
            }
        }
        const uint32_t nparts = std::min(m.part_count, m.packet_count);
        static const uint32_t trace_moby = std::getenv("RAC1_MRP_TRACE_MOBY") != nullptr ? static_cast<uint32_t>(std::strtoul(std::getenv("RAC1_MRP_TRACE_MOBY"), nullptr, 0)) : 0;  // (testing)
        if (trace_moby == 1 && m.part_count > 0 && f.parts[m.part_first].has_gs_state) {  // (testing: every moby's own GS registers)
            std::map<uint8_t, uint64_t> regs;
            gif_ad(f.parts[m.part_first].direct_data, f.parts[m.part_first].direct_qwc, regs);
            std::printf("[mrp-trace] class %d moby %08x flags %04x tint %u %u %u %u regs:", m.class_id, m.moby, m.flags, m.tint[0], m.tint[1], m.tint[2], m.tint[3]);
            for (const auto& [r, v] : regs) std::printf(" %02x=%llx", r, static_cast<unsigned long long>(v));
            std::printf("\n");
        }
        if (trace_moby != 0 && m.moby == trace_moby) {
            std::printf("[mrp-trace] moby %08x class %d parts %u packets %u first %u test %llx alpha %llx sub %g %g %g %g tint %u %u %u %u flags %04x deferred %d far %d", m.moby, m.class_id,
                        m.part_count, m.packet_count, m.first_packet, static_cast<unsigned long long>(test), static_cast<unsigned long long>(alpha), sub[0], sub[1], sub[2], sub[3],
                        m.tint[0], m.tint[1], m.tint[2], m.tint[3], m.flags, m.deferred ? 1 : 0, m.far_lod ? 1 : 0);
            for (uint32_t k = 0; k < nparts && k < 4; ++k) {
                const uint32_t pk = m.first_packet + k;
                if (pk < cg->packets.size()) std::printf(" [pk %u lod %d m2v.w %g %g %g %g]", pk, c.packets[pk].lod, f.parts[m.part_first + k].model_to_view.r[3].x,
                                                         f.parts[m.part_first + k].model_to_view.r[3].y, f.parts[m.part_first + k].model_to_view.r[3].z, f.parts[m.part_first + k].model_to_view.r[3].w);
            }
            std::printf("\n");
#if defined(__WIIU__)
            const auto row = [](const char* what, uint32_t i, const void* p, int k) {  // (testing: what the vertex shader gets, one time in 60)
                float v[16];
                std::memcpy(v, p, static_cast<size_t>(k) * 4);
                std::printf("[mrp-trace]   %s %u:", what, i);
                for (int q = 0; q < k; ++q) std::printf(" %g", static_cast<double>(v[q]));
                std::printf("\n");
            };
            static uint32_t told = 0;
            if (told++ % 60 == 0) {
                std::printf("[mrp-trace]   serial %llu pos %g %g %g joints %u from %u own_view %d deferred %d lean %d\n", static_cast<unsigned long long>(told), m.pos[0], m.pos[1], m.pos[2], m.joint_count,
                            m.joint_first, own_view ? 1 : 0, m.deferred ? 1 : 0, lean ? 1 : 0);
                for (uint32_t j = 0; j < m.joint_count && j < 6; ++j) row("joint", j, &f.joints[m.joint_first + j], 16);
                for (uint32_t k = 0; k < nparts && k < 2; ++k) row("part", k, &f.parts[m.part_first + k].model_to_view, 16);
                row("clip", 0, g_take.clip_m, 16);
                for (uint32_t k = 0; k < nparts && k < 2; ++k) {
                    const PacketGpu& pg = cg->packets[m.first_packet + k];
                    for (uint32_t v = 0; v < pg.vertex_count && v < 40; ++v) {
                        const GpuVertex& g = g_level.verts[pg.first_vertex + v];
                        std::printf("[mrp-trace]   packet %u vertex %u: %d %d %d n %u joints %u %u %u weights %u %u %u flags %u\n", m.first_packet + k, v, g.pos[0], g.pos[1], g.pos[2], g.n, g.joint[0],
                                    g.joint[1], g.joint[2], g.weight[0], g.weight[1], g.weight[2], g.flags);
                    }
                }
            }
#endif
        }
        if (m.part_count != m.packet_count) {
            if (m.part_count > m.packet_count) g_st.shadow_parts += m.part_count - m.packet_count;
            else ++g_st.part_mismatch;
        }
#if defined(__WIIU__)
        if (by_steps && !m.rt && !own_view && skin_slot < 0 && nparts != 0 && (nparts == 1 || m.one_part) && m.first_packet < cg->packets.size()) {
            const int lod = c.packets[m.first_packet].lod;
            const ClassGpu::Steps* const st = lod >= 0 && lod < 2 && cg->ctx_mesh[lod] >= 0 ? &cg->ctx_steps[lod] : nullptr;
            if (st != nullptr && st->packets == nparts && st->first_packet == m.first_packet) {
                const MrpPart& part = f.parts[m.part_first];
                static_assert(sizeof(part.model_to_view) == 64);
                const float* const R = &part.model_to_view.r[0].x;
                alignas(32) float clip[16];
                part_clip(g_take.clip_m, R, clip);
                if (F.blocks.size() < F.blocks_n + 2) F.blocks.resize(F.blocks_n + 256);
                const uint32_t b0 = static_cast<uint32_t>(F.blocks_n), want = (m.flags & 0x10) == 0 ? 1u : st->kinds;  // (bit 0: without the sub-mesh colour, bit 1: with it)
                int why = mrpm::kCtxYes;
                {
                    const mrpm::GpuFloats rules;
                    const auto* const light = reinterpret_cast<const float*>(&f.records[m.record_first + 0x40]);
                    if ((want & 1u) != 0) why = mrpm::ctx_fill(clip, R, light, nullptr, part.mscal == 0x00a, ctx_proj, F.blocks[F.blocks_n++]);
                    if ((want & 2u) != 0 && why == mrpm::kCtxYes) why = mrpm::ctx_fill(clip, R, light, sub, part.mscal == 0x00a, ctx_proj, F.blocks[F.blocks_n++]);
                }
                if (why == mrpm::kCtxYes) {
                    mrpm::CtxMoby x;
                    x.block = b0;
                    x.block_sub = static_cast<uint32_t>(F.blocks_n) - 1u;
                    bool added[2];
                    x.alpha[0] = block_alpha(F.blocks[x.block], added[0]);
                    x.alpha[1] = block_alpha(F.blocks[x.block_sub], added[1]);
                    x.added = (added[0] ? 1u : 0u) | (added[1] ? 2u : 0u);
                    if (m.mats != nullptr) {  // (RAC1_WIIU_POSE_HERE; another class under its header since its pose: its joints)
                        if (m.mats_lod == lod && m.mats_of == cg->asset.get()) x.mats = m.mats;
                        else mrp_moby_joints_back(scene, scene.mobys[mi]);
                    }
                    x.joint_first = m.joint_first;
                    x.joint_count = m.joint_count;
                    if (is_short && mrpm::pose_checking()) {  // (=3: what it says against all this; then drawn from it)
                        const MrpMobyShort& s = f.shorts[mi];
                        const mrpm::CtxMoby here = x;
                        of_short(s, x);
                        ++g_pose.cmp;
                        const bool same = s.cg == cg && s.lod == lod && s.past == m.part_count - nparts && ((s.state & 1) != 0 ? s.test : F.env_test) == test &&
                                          ((s.state & 2) != 0 ? s.alpha : F.env_alpha) == alpha && ((s.state & 4) != 0) == m.deferred && x.mats == here.mats && x.joint_first == here.joint_first &&
                                          x.joint_count == here.joint_count && x.added == here.added && x.alpha[0] == here.alpha[0] && x.alpha[1] == here.alpha[1] &&
                                          mrpm::pose_block_same(x.ctx, F.blocks[here.block]) && mrpm::pose_block_same(x.sub, F.blocks[here.block_sub]);
                        if (!same && g_pose.diff++ < 8) std::printf("[mrp] moby %08x class %d: what was made where it was drawn DIFFERS (state %u)\n", m.moby, m.class_id, s.state);
                    }
                    add_by_steps(x, cg, lod, test, alpha, m.deferred, m.part_count - nparts);
                    continue;
                }
                F.blocks_n = b0;
            }
        }
        if (m.mats != nullptr) {  // (not by its steps: its joints)
            mrp_moby_joints_back(scene, scene.mobys[mi]);
            __atomic_store_n(&cg->pose_from, g_pose.frame + 120u, __ATOMIC_RELAXED);
        }
        if (cur_late != nullptr) {
            cur_tex = *cur_late;
            cur_late = nullptr;
        }
        const size_t moby_parts = F.parts.size();  // (the moby's own from here on)
#endif
        for (uint32_t k = 0; k < nparts; ++k) {
            const uint32_t pk = m.first_packet + k;
            if (pk >= cg->packets.size() || c.packets[pk].lod == 2) continue;
            const PacketGpu& pg = cg->packets[pk];
#if defined(__WIIU__)
            const MrpPart& part = f.parts[m.part_at(k)];
#else
            const MrpPart& part = f.parts[m.part_first + k];
#endif
#if defined(__WIIU__)
            if (lean) {
                const bool tint = use_sub && pg.tint_part;
                static_assert(sizeof(part.model_to_view) == sizeof(PartGpu::rows));
                // (RAC1_WIIU_MOBY_CTX: a packet with the rows, the colour and the program of the one before it in its moby is of its part - one
                // context, and the draws of both can be one)
                const PartGpu* const was = ctx_on && F.parts.size() > moby_parts ? &F.parts.back() : nullptr;
                const bool same = was != nullptr && was->info[2] == (tint ? 1 : 0) && was->info[3] == (part.mscal == 0x00a ? 1 : 0) &&
                                  std::memcmp(was->rows, &part.model_to_view, sizeof was->rows) == 0;
                const uint32_t part_index = static_cast<uint32_t>(F.parts.size()) - (same ? 1u : 0u);
                if (!same) {
                    vec_room_zeroed(F.parts, 1);
                    PartGpu& P = F.parts.emplace_back();
                    std::memcpy(P.rows, &part.model_to_view, sizeof P.rows);
                    const float* const M = g_take.clip_m;
                    for (int c4 = 0; c4 < 16; c4 += 4) {
                        const float x = P.rows[c4], y = P.rows[c4 + 1], z = P.rows[c4 + 2], w = P.rows[c4 + 3];
                        P.clip[c4 + 0] = M[0] * x + M[4] * y + M[8] * z + M[12] * w;
                        P.clip[c4 + 1] = M[1] * x + M[5] * y + M[9] * z + M[13] * w;
                        P.clip[c4 + 2] = M[2] * x + M[6] * y + M[10] * z + M[14] * w;
                        P.clip[c4 + 3] = M[3] * x + M[7] * y + M[11] * z + M[15] * w;
                    }
                    std::memcpy(P.light, &f.records[m.record_first + 0x40], sizeof P.light);
                    std::memcpy(P.sub, sub, sizeof sub);
                    P.info[0] = static_cast<int32_t>(m.joint_first);
                    P.info[1] = static_cast<int32_t>(m.joint_count);
                    P.info[2] = tint ? 1 : 0;
                    P.info[3] = part.mscal == 0x00a ? 1 : 0;  // the clipping program: the fog per vertex
                }
                ++g_st.parts;
                for (const Run& run : pg.runs) {
                    PrimInfo pi = cur_tex;  // (the runs before the packet's first texture switch: see below)
                    if (run.prim >= 0 && static_cast<size_t>(run.prim) < pg.prims.size()) pi = pg.prims[static_cast<size_t>(run.prim)];
                    skin_swap(skin_slot, pi);
                    const uint32_t ci = static_cast<uint32_t>(F.cmds.size() / 4);
                    uint32_t slot = 0;
                    if (emis && pi.local >= 0)
                        if (const auto es = g_memis.slot.find(emis_key(m.class_id, pi.local)); es != g_memis.slot.end()) slot = es->second;
                    vec_room_zeroed(F.cmds, 4);
                    F.cmds.insert(F.cmds.end(), {part_index, pi.word, pi.layer, slot});
                    Key key;
                    key.bucket = pi.bucket;
                    key.sampler = pi.sampler;
                    key.prim = F.prim;
                    key.test = test;
                    key.alpha = alpha;
                    key.zbuf = F.env_zbuf;
                    key.deferred = m.deferred;
                    key.rt = m.rt ? m.moby : 0u;
                    key.own_view = own_view;
                    Batch* b = F.batches.empty() ? nullptr : &F.batches.back();
                    if (b != nullptr && (pi.word & 1) != 0 && !b->key.mobys) {  // the white texture: any array, any sampler
                        key.bucket = b->key.bucket;
                        key.sampler = b->key.sampler;
                    }
                    if (b == nullptr || !(b->key == key)) {
                        F.batches.push_back(Batch{key, static_cast<uint32_t>(F.draws.size()), 0});
                        b = &F.batches.back();
                    }
                    vec_room_zeroed(F.draws, 1);
                    F.draws.push_back(DrawCmd{run.count, 1, run.first_index, 0, ci});
                    if (ctx_on) {
                        vec_room_zeroed(F.ctx, 1);
                        F.ctx.push_back({cg->ctx_mesh[c.packets[pk].lod], run.ctx_first,
                                         run.ctx_layer >= 0 && static_cast<uint32_t>(run.ctx_layer) == pi.layer ? -1 : static_cast<int32_t>(pi.layer)});
                    }
                    ++b->count;
                    ++g_st.draws;
                }
                if (pg.last_prim >= 0 && static_cast<size_t>(pg.last_prim) < pg.prims.size()) cur_tex = pg.prims[static_cast<size_t>(pg.last_prim)];
                continue;
            }
#endif
            PartGpu P{};
            for (int r = 0; r < 4; ++r) {
                P.rows[r * 4 + 0] = part.model_to_view.r[r].x;
                P.rows[r * 4 + 1] = part.model_to_view.r[r].y;
                P.rows[r * 4 + 2] = part.model_to_view.r[r].z;
                P.rows[r * 4 + 3] = part.model_to_view.r[r].w;
            }
            const PartPre& pre = g_part_pre[g_part_pre_first[mi] + k];
            const glm::dmat4& W = pre.W;
            if (pre.rows_ok && g_env_debug) {  // the rows' world point against the moby's own transform
                const glm::dvec4 o = W[3];
                const double e = glm::length(glm::dvec3(o) / o.w - glm::dvec3(m.pos[0], m.pos[1], m.pos[2]));
                g_st.world_err_max = std::max(g_st.world_err_max, e);
                static int shown_w = 0;
                if (e > 0.01 && shown_w++ < 8)
                    std::printf("[mrp] world origin of class %d part %u: %.4f %.4f %.4f, the moby at %.4f %.4f %.4f (flags %04x, shadow mesh %d, deferred %d)\n", m.class_id, k,
                                o.x / o.w, o.y / o.w, o.z / o.w, m.pos[0], m.pos[1], m.pos[2], m.flags, m.shadow_mesh ? 1 : 0, m.deferred ? 1 : 0);
            }
            std::memcpy(P.clip, pre.clip, sizeof P.clip);
            std::memcpy(P.light, pre.light, sizeof P.light);
            const bool tint = use_sub && pg.tint_part;
            std::memcpy(P.sub, sub, sizeof sub);
            P.info[0] = static_cast<int32_t>(m.joint_first);
            P.info[1] = static_cast<int32_t>(m.joint_count);
            P.info[2] = tint ? 1 : 0;
            P.info[3] = part.mscal == 0x00a ? 1 : 0;  // the clipping program: the fog per vertex
            const uint32_t part_index = static_cast<uint32_t>(F.parts.size());
#if defined(__WIIU__)
            vec_room_zeroed(F.parts, 1);
            F.parts.push_back(P);
            if (extras) {
#else
            F.parts.push_back(P);
#endif
            F.part_pos.push_back(pre.pos);
            F.part_rad.push_back(pre.rad);
            F.part_own.push_back(own_view ? 1 : 0);
            F.part_w.push_back(glm::mat4(W));
            F.part_moby.push_back(m.moby);
            F.refs.push_back({mi, cg, pk, part_index, tint, test, alpha});
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            if (cm != nullptr) cm->refs.push_back(F.refs.back());
#endif
#if defined(__WIIU__)
            }
            if (extras && !own_view && !m.rt && (F.xf.empty() || F.xf.back().moby != m.moby)) {  // (the moby's first part: its frame for the light editor)
#else
            if (!own_view && !m.rt && (F.xf.empty() || F.xf.back().moby != m.moby)) {  // (the moby's first part: its frame for the light editor)
#endif
                Frame::MobyXf x;
                x.moby = m.moby;
                x.class_id = m.class_id;
                if (g_frame_extrap && !g_draw_from_snapshot) {
                    x.uid = lhu(m.moby + 0xb2);
                    x.clock = lwu(m.moby + 0x50) | (uint64_t(lwu(m.moby + 0x54)) << 32);
                    equipped(x);
                    x.known = x.owner != 0;
                    // moby_pose_encode: generated glove, helmet and boot keys,
                    // also used during arrivals. They have no next clip key.
                    const auto key = lwu(m.moby + 0x68);
                    x.custom = m.animated && key == lwu(m.moby + 0x6c) &&
                               (key == OV(0x0017c480) || key == OV(0x0017c680) || key == OV(0x0017c880) || key == OV(0x0017c980));
                    if (g_carry_pose) x.pose = extrap_pose::take(f, m, x.custom, x.hold);
                }
                x.W = glm::mat4(W);
                x.joint_first = m.joint_first;
                x.joint_count = m.joint_count;
                x.cg = cg;
                const auto& b = c.bsphere;
                const glm::dvec4 cw = W * glm::dvec4(b[0], b[1], b[2], 1.0);
                x.centre = glm::vec3(cw) / static_cast<float>(cw.w != 0.0 ? cw.w : 1.0);
                const float sc = static_cast<float>(std::max({glm::length(glm::dvec3(W[0])), glm::length(glm::dvec3(W[1])), glm::length(glm::dvec3(W[2]))}));
                x.radius = std::isfinite(sc * std::fabs(b[3])) ? sc * std::fabs(b[3]) : 0.0f;
                F.xf.push_back(x);
            }
            CachedPart* cp = nullptr;
            if (cm != nullptr) {
                if (cm_used < cm->parts.size()) {
                    cp = &cm->parts[cm_used];
                    cp->runs.clear();
                } else {
                    cp = &cm->parts.emplace_back();
                }
                ++cm_used;
                cp->W = W;
                cp->rad = F.part_rad.back();
                std::memcpy(cp->rows, P.rows, sizeof P.rows);
                std::memcpy(cp->light, P.light, sizeof P.light);
                std::memcpy(cp->sub, P.sub, sizeof P.sub);
                cp->info2 = P.info[2];
                cp->info3 = P.info[3];
            }
            ++g_st.parts;
            for (const Run& run : pg.runs) {
                // the triangles before the packet's first texture switch: the texture the GS has from the
                // packets drawn before (the kick program's A+D comes after its first vertices, e.g. Ratchet's packet 1)
                PrimInfo pi = cur_tex;
                if (run.prim >= 0 && static_cast<size_t>(run.prim) < pg.prims.size()) pi = pg.prims[static_cast<size_t>(run.prim)];
                skin_swap(skin_slot, pi);
                const uint32_t ci = static_cast<uint32_t>(F.cmds.size() / 4);
                uint32_t word = pi.word;
                // (testing, RAC1_MRP_MIP0=1: the textures whose big mip the frame did not upload, 0x199e80's slot 0: the
                // faithful path samples stale GS memory where the GS's level is 0; shown magenta there)
                static const bool mark_mip0 = std::getenv("RAC1_MRP_MIP0") != nullptr;
                if (mark_mip0 && pi.game_texture >= 0 && lh(OV(0x00199e80) + 4 * static_cast<uint32_t>(pi.game_texture)) == 0) word |= 1u << 25;
                if (mark_mip0 && pi.game_texture >= 0 && lh(OV(0x00199e80) + 4 * static_cast<uint32_t>(pi.game_texture) + 2) == 0) word |= 1u << 26;
                uint32_t slot = 0;  // (an emissive surface's or a material's slot: the command's fourth word)
                if (emis && pi.local >= 0)
                    if (const auto es = g_memis.slot.find(emis_key(m.class_id, pi.local)); es != g_memis.slot.end()) slot = es->second;
#if defined(__WIIU__)
                vec_room_zeroed(F.cmds, 4);
#endif
                F.cmds.insert(F.cmds.end(), {part_index, word, pi.layer, slot});
                Key key;
                key.bucket = pi.bucket;
                key.sampler = pi.sampler;
                key.prim = F.prim;
                key.test = test;
                key.alpha = alpha;
                key.zbuf = F.env_zbuf;
                key.deferred = m.deferred;
                key.rt = m.rt ? m.moby : 0u;
                key.own_view = own_view;
                Batch* b = F.batches.empty() ? nullptr : &F.batches.back();
                if (b != nullptr && (pi.word & 1) != 0) {  // the white texture: any array, any sampler
                    key.bucket = b->key.bucket;
                    key.sampler = b->key.sampler;
                }
                if (b == nullptr || !(b->key == key)) {
                    F.batches.push_back(Batch{key, static_cast<uint32_t>(F.draws.size()), 0});
                    b = &F.batches.back();
                }
#if defined(__WIIU__)
                vec_room_zeroed(F.draws, 1);
#endif
                F.draws.push_back(DrawCmd{run.count, 1, run.first_index, 0, ci});
                ++b->count;
                ++g_st.draws;
#if !defined(__WIIU__)  // (the Wii U: no fur yet)
                for (size_t fk = 0; fk < run.fur_count.size() && F.mode == 0 && !own_view && !m.rt; ++fk) {
                    if (run.fur_count[fk] == 0) continue;
                    if (b->fur_count[fk] == 0) b->fur_first[fk] = static_cast<uint32_t>(F.fur_draws[fk].size());
                    ++b->fur_count[fk];
                    b->furred = true;
                    F.fur_draws[fk].push_back(DrawCmd{run.fur_count[fk], 1, run.fur_first[fk], 0, ci});
                    // (a model unit's height on the screen where the furred part is, its first vertex)
                    const GpuVertex& gv = g_level.verts[g_level.indices[run.fur_first[fk]]];
                    const float* k = P.clip;
                    const float cw = k[3] * static_cast<float>(gv.pos[0]) + k[7] * static_cast<float>(gv.pos[1]) + k[11] * static_cast<float>(gv.pos[2]) + k[15];
                    const float up = std::sqrt(k[1] * k[1] + k[5] * k[5] + k[9] * k[9]);
                    if (cw > 0.0f) b->fur_px = std::max(b->fur_px, up / cw);
                }
#endif
                if (cp != nullptr) cp->runs.push_back({run.count, run.first_index, word, pi.layer, key});
            }
            if (pg.last_prim >= 0 && static_cast<size_t>(pg.last_prim) < pg.prims.size()) cur_tex = pg.prims[static_cast<size_t>(pg.last_prim)];
        }
        // the parts after the class's packets: the shadow mesh (class +6 / +7, 0x256b50), not drawn; the TEX0 it leaves
        for (uint32_t k = nparts; k < m.part_count; ++k)
            for (size_t q = 0; q < c.packets.size(); ++q)
                if (c.packets[q].lod == 2 && c.packets[q].index_in_lod == k - nparts) {
                    const PacketGpu& sg = cg->packets[q];
                    if (sg.last_prim >= 0 && static_cast<size_t>(sg.last_prim) < sg.prims.size()) cur_tex = sg.prims[static_cast<size_t>(sg.last_prim)];
                }
    }
#if defined(__WIIU__)
    if (g_take.guest) append_guest(F, f, vinv, vp, turned, turn);
    if (ctx_on) {
        F.ctx.resize(F.draws.size());  // (the draws not made above: the first form)
        F.ctx_ok = std::memcmp(F.normals, g_level.ctx_normals.data(), sizeof F.normals) == 0;
    }
#else
    if (g_mrp_guest_on.load()) append_guest(F, f, vinv, vp, turned, turn);
#endif
    if (!caching) return;
    // the cached mobys the frame did not draw: kept while the moby is alive, shown, of its class and still (the moby's EE state now;
    // a slot reused or a moby moved drops its copy), drawn as casters within reach of the shadows
    const glm::dvec3 cam = vinv.cam;
    for (auto it = g_mcache.begin(); it != g_mcache.end();) {
        CachedMoby& c = it->second;
        if (c.seen == g_mcache_frame) {
            ++it;
            continue;
        }
        const uint32_t mb = it->first;
        const int8_t state = static_cast<int8_t>(lbu(mb + 0x20));
        // (and not hidden by the game: the draw loop 0x2559c0 skips a moby whose +0x34 has 0x81 - Ratchet and Clank while Giant
        // Clank stands in for them on Quartu, objects of its arena hidden in place - and its copy cast a shadow with nothing there, #74)
        bool keep = state >= 0 && lh(mb + 0xa6) == c.class_id && (lhu(mb + 0x34) & 0x81u) == 0;
        for (int i = 0; keep && i < 3; ++i) keep = std::fabs(lwc1(mb + 0x10 + 4 * static_cast<uint32_t>(i)) - c.pos[i]) < 1e-3f;
        if (!keep) {
            it = g_mcache.erase(it);
            continue;
        }
        ++it;
        if (glm::length(glm::dvec3(c.pos[0], c.pos[1], c.pos[2]) - cam) > 400.0) continue;
        const uint32_t jbase = static_cast<uint32_t>(F.joints_all.size());
        F.joints_all.insert(F.joints_all.end(), c.joints.begin(), c.joints.end());
        F.joints_extra.insert(F.joints_extra.end(), c.joints.begin(), c.joints.end());
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        if (c.refs.size() == c.parts.size()) {
            F.unseen.push_back({mb, c.class_id, jbase, static_cast<uint32_t>(c.joints.size()), static_cast<uint32_t>(F.unseen_refs.size()), static_cast<uint32_t>(c.refs.size()), c.before});
            F.unseen_refs.insert(F.unseen_refs.end(), c.refs.begin(), c.refs.end());
            for (size_t i = 0; i < c.refs.size(); ++i) F.unseen_refs[F.unseen.back().first_ref + i].part = static_cast<uint32_t>(F.parts.size() + i);
        }
#endif
        for (const CachedPart& cp : c.parts) {
            PartGpu P{};
            const glm::mat4 clip = glm::mat4(vp * cp.W);
            std::memcpy(P.clip, glm::value_ptr(clip), sizeof P.clip);
            std::memcpy(P.rows, cp.rows, sizeof P.rows);
            std::memcpy(P.light, cp.light, sizeof P.light);
            std::memcpy(P.sub, cp.sub, sizeof P.sub);
            P.info[0] = static_cast<int32_t>(jbase);
            P.info[1] = static_cast<int32_t>(c.joints.size());
            P.info[2] = cp.info2;
            P.info[3] = cp.info3;
            const uint32_t part_index = static_cast<uint32_t>(F.parts.size());
            F.parts.push_back(P);
            F.part_pos.push_back(glm::vec3(cp.W[3]) / static_cast<float>(cp.W[3].w != 0.0 ? cp.W[3].w : 1.0));
            F.part_rad.push_back(cp.rad);
            F.part_own.push_back(0);
            F.part_w.push_back(glm::mat4(cp.W));
            F.part_moby.push_back(mb);
            for (const CachedRun& r : cp.runs) {
                const uint32_t ci = static_cast<uint32_t>(F.cmds.size() / 4);
                F.cmds.insert(F.cmds.end(), {part_index, r.word, r.layer, 0u});
                Key key = r.key;
                key.caster_only = true;
                key.deferred = false;
                if (F.batches.empty() || !(F.batches.back().key == key)) F.batches.push_back(Batch{key, static_cast<uint32_t>(F.draws.size()), 0});
                F.draws.push_back(DrawCmd{r.count, 1, r.first_index, 0, ci});
                ++F.batches.back().count;
            }
        }
    }
}

// orig: (host) the frame's buffers are on the GPU. Vulkan: in the Vulkan frame under way, as they are in its ring, used again two
// frames later - a split screen draws one pause menu in more than one (a view each, the picture alone between: the third draw
// read buffers written over, the GPU hung)
bool frame_uploaded() { return g_frame.uploaded && (!vk::is_active() || g_frame.uploaded_at == vk::frame_number()); }

// orig: (host) the level's vertex / index data and the frame's buffers to the GPU
void upload_frame() {
    if (frame_uploaded()) return;
    g_frame.uploaded = true;
    if (vk::is_active()) g_frame.uploaded_at = vk::frame_number();
    Level& L = g_level;
    for (size_t k = 0; k < g_frame.fur_draws.size(); ++k) {
        Frame& F = g_frame;
        if (F.fur_draws[k].empty() || F.fur_base[k] != 0) continue;
        F.fur_base[k] = static_cast<uint32_t>(F.draws.size());
        F.draws.insert(F.draws.end(), F.fur_draws[k].begin(), F.fur_draws[k].end());
    }

    if (vk::is_active()) {
        if (!L.fur.empty() && (L.vk_dirty || L.vk_fur.buffer == VK_NULL_HANDLE)) {
            L.fur.resize(L.verts.size());
            vk::upload_buffer(L.vk_fur, L.fur.data(), L.fur.size() * 4, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        }
        if (!L.fur.empty() && g_vk_moby.fur_volume.image == VK_NULL_HANDLE) make_fur_volume_vk();
        if (L.vk_dirty || L.vk_vbo.buffer == VK_NULL_HANDLE || L.vk_ibo.buffer == VK_NULL_HANDLE) {
            GpuVertex dummy_v{};
            uint32_t dummy_i = 0;
            const void* v_ptr = L.verts.empty() ? static_cast<const void*>(&dummy_v) : L.verts.data();
            const VkDeviceSize v_bytes = std::max<VkDeviceSize>(L.verts.size() * sizeof(GpuVertex), sizeof(GpuVertex));
            const void* i_ptr = L.indices.empty() ? static_cast<const void*>(&dummy_i) : L.indices.data();
            const VkDeviceSize i_bytes = std::max<VkDeviceSize>(L.indices.size() * sizeof(uint32_t), sizeof(uint32_t));
            // (storage too: the ray tracing's moby pass reads them, mrp_rt.cpp)
            vk::upload_buffer(L.vk_vbo, v_ptr, v_bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            vk::upload_buffer(L.vk_ibo, i_ptr, i_bytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
            L.vk_dirty = false;
        }
        auto alloc_ssbo = [](const void* data, size_t bytes) {
            const VkDeviceSize sz = std::max<VkDeviceSize>(bytes, 16);
            vk::RingAlloc r = vk::alloc_ring(sz, 16);
            if (bytes > 0 && data != nullptr) std::memcpy(r.ptr, data, bytes);
            else std::memset(r.ptr, 0, sz);
            return r;
        };
        g_vk_moby.joints_alloc = alloc_ssbo(g_frame.joints_all.data(), g_frame.joints_all.size() * sizeof(MrpMat4));
        g_vk_moby.parts_alloc = alloc_ssbo(g_frame.parts.data(), g_frame.parts.size() * sizeof(PartGpu));
        g_vk_moby.cmds_alloc = alloc_ssbo(g_frame.cmds.data(), g_frame.cmds.size() * 4);
        g_vk_moby.normals_alloc = alloc_ssbo(g_frame.normals, sizeof(g_frame.normals));
        g_vk_moby.indirect_alloc = alloc_ssbo(g_frame.draws.data(), g_frame.draws.size() * sizeof(DrawCmd));
        return;
    }

    if (L.dirty && !L.fur.empty()) {
        L.fur.resize(L.verts.size());
        if (L.fur_vbo == 0) {
            glGenBuffers(1, &L.fur_vbo);
            rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &L.fur_vbo, "MRP mobys: meshes");
        }
        glBindVertexArray(L.vao);
        glBindBuffer(GL_ARRAY_BUFFER, L.fur_vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(L.fur.size() * 4), L.fur.data(), GL_STATIC_DRAW);
        glVertexAttribPointer(9, 4, GL_BYTE, GL_TRUE, 4, nullptr);
        glEnableVertexAttribArray(9);
    }
    if (L.dirty) {
        glBindVertexArray(L.vao);
        glBindBuffer(GL_ARRAY_BUFFER, L.vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(L.verts.size() * sizeof(GpuVertex)), L.verts.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, L.ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(L.indices.size() * sizeof(uint32_t)), L.indices.data(), GL_STATIC_DRAW);
        glBindVertexArray(0);
        L.dirty = false;
    }
    auto ssbo = [](GLuint b, int binding, const void* data, size_t bytes) {
        glBindBuffer(kGlShaderStorageBuffer, b);
        glBufferData(kGlShaderStorageBuffer, static_cast<GLsizeiptr>(std::max<size_t>(bytes, 16)), nullptr, GL_STREAM_DRAW);
        if (bytes > 0) glBufferSubData(kGlShaderStorageBuffer, 0, static_cast<GLsizeiptr>(bytes), data);
        glBindBufferBase(kGlShaderStorageBuffer, static_cast<GLuint>(binding), b);
    };
    ssbo(g_ssbo[0], 0, g_frame.joints_all.data(), g_frame.joints_all.size() * sizeof(MrpMat4));
    ssbo(g_ssbo[1], 1, g_frame.parts.data(), g_frame.parts.size() * sizeof(PartGpu));
    ssbo(g_ssbo[2], 2, g_frame.cmds.data(), g_frame.cmds.size() * 4);
    ssbo(g_ssbo[3], 3, g_frame.normals, sizeof g_frame.normals);
    glBindBuffer(kGlShaderStorageBuffer, 0);
    glBindBuffer(kGlDrawIndirectBuffer, g_indirect);
    glBufferData(kGlDrawIndirectBuffer, static_cast<GLsizeiptr>(std::max<size_t>(g_frame.draws.size() * sizeof(DrawCmd), 16)), g_frame.draws.data(), GL_STREAM_DRAW);
    uint32_t ids = 0;  // (the draws' base instances within the draw indices' buffer)
    for (const DrawCmd& d : g_frame.draws) ids = std::max(ids, d.base_instance + 1);
    draw_ids_reserve(ids);
}

void set_common_uniforms(const Loc& l, int win_w, int win_h, const gs::Viewport* vp) {
    const Frame& F = g_frame;
    glUniform1i(l.mode, F.mode);
    glUniform1f(l.proj, F.proj);
    glUniform4f(l.offset, F.offset[0], F.offset[1], F.offset[2], F.offset[3]);
    float fb_w = static_cast<float>(lhu(0x001518d0)), fb_h = static_cast<float>(lhu(0x001518d2));
    if (fb_w <= 0.0f) fb_w = 512.0f;
    if (fb_h <= 0.0f) fb_h = 416.0f;
    const float sx = vp != nullptr ? (F.menu ? vp->xscale : vp->xscale_3d) : 1.0f;
    glUniform4f(l.frame, fb_w, fb_h, sx, 0.0f);
    double da = 0.0, db = 0.0;
    const bool has = render_gs_depth(da, db);
    float xo = static_cast<float>(F.env_xyoff & 0xffff), yo = static_cast<float>((F.env_xyoff >> 32) & 0xffff);
    if (F.env_xyoff == 0) {
        xo = (2048.0f - fb_w * 0.5f) * 16.0f;
        yo = (2048.0f - fb_h * 0.5f) * 16.0f;
    }
    glUniform4f(l.xyoff, xo, yo, has ? static_cast<float>(da) : 0.5f, has ? static_cast<float>(db) : 0.0f);
    glUniform1f(l.fogmin, F.fog_min);
    if (g_rt_draw != nullptr) {  // a render target: its view, its size (one pixel per GS pixel, rows not flipped: uFrame.w), its XYOFFSET, its depth
        const RtDraw& r = *g_rt_draw;
        glUniform1i(l.mode, 1);
        glUniform1f(l.proj, r.view->proj);
        glUniform4f(l.offset, r.view->offset[0], r.view->offset[1], r.view->offset[2], r.view->offset[3]);
        glUniform4f(l.frame, r.w, r.h, 1.0f, 1.0f);
        glUniform4f(l.xyoff, r.xo, r.yo, r.da, r.db);
        glUniform1f(l.fogmin, r.view->fog_min);
    }
    if (F.mode == 0 && g_rt_draw == nullptr) mrp_lighting_bind_receiver(l.sh);
    else mrp_lighting_bind_off(l.sh);
    {  // FOGCOL (the GS register the game's packets set: R, G, B in the low 24 bits)
        const uint64_t fc = mrp_chain_gs_reg(0x3d);
        glUniform3f(l.fogcol, static_cast<float>(fc & 0xff) / 255.0f, static_cast<float>((fc >> 8) & 0xff) / 255.0f, static_cast<float>((fc >> 16) & 0xff) / 255.0f);
    }
    (void)win_w;
    (void)win_h;
}

void fill_common_vk_push(MobyVkPush& push, const gs::Viewport* vp) {
    const Frame& F = g_frame;
    push.uMode = F.mode;
    push.uProj = F.proj;
    std::memcpy(push.uOffset, F.offset, sizeof(push.uOffset));
    float fb_w = static_cast<float>(lhu(0x001518d0)), fb_h = static_cast<float>(lhu(0x001518d2));
    if (fb_w <= 0.0f) fb_w = 512.0f;
    if (fb_h <= 0.0f) fb_h = 416.0f;
    const float sx = vp != nullptr ? (F.menu ? vp->xscale : vp->xscale_3d) : 1.0f;
    push.uFrame[0] = fb_w;
    push.uFrame[1] = fb_h;
    push.uFrame[2] = sx;
    push.uFrame[3] = 0.0f;
    double da = 0.0, db = 0.0;
    const bool has = render_gs_depth(da, db);
    float xo = static_cast<float>(F.env_xyoff & 0xffff), yo = static_cast<float>((F.env_xyoff >> 32) & 0xffff);
    if (F.env_xyoff == 0) {
        xo = (2048.0f - fb_w * 0.5f) * 16.0f;
        yo = (2048.0f - fb_h * 0.5f) * 16.0f;
    }
    push.uXyOff[0] = xo;
    push.uXyOff[1] = yo;
    push.uXyOff[2] = has ? static_cast<float>(da) : 0.5f;
    push.uXyOff[3] = has ? static_cast<float>(db) : 0.0f;
    const uint64_t fc = mrp_chain_gs_reg(0x3d);
    push.uFogCol_Min[0] = static_cast<float>(fc & 0xff) / 255.0f;
    push.uFogCol_Min[1] = static_cast<float>((fc >> 8) & 0xff) / 255.0f;
    push.uFogCol_Min[2] = static_cast<float>((fc >> 16) & 0xff) / 255.0f;
    push.uFogCol_Min[3] = F.fog_min;
    if (g_rt_draw != nullptr) {
        const RtDraw& r = *g_rt_draw;
        push.uMode = 1;
        push.uProj = r.view->proj;
        std::memcpy(push.uOffset, r.view->offset, sizeof(push.uOffset));
        push.uFrame[0] = r.w;
        push.uFrame[1] = r.h;
        push.uFrame[2] = 1.0f;
        push.uFrame[3] = 1.0f;
        push.uXyOff[0] = r.xo;
        push.uXyOff[1] = r.yo;
        push.uXyOff[2] = r.da;
        push.uXyOff[3] = r.db;
        push.uFogCol_Min[3] = r.view->fog_min;
    }
}

SplitScope::SplitScope() {
    if (vk::is_active() || !mrp_lighting_active()) return;
    if (g_pixel_light != 0 && !g_prog_pixel_tried) {
        g_prog_pixel_tried = true;
        g_prog_pixel = variant_prog("#define SH_SPLIT 1\n#define SH_MOBY 1\n#define SH_PIXEL 1\n", "per-pixel lighting");
        if (g_prog_pixel != 0) g_loc_pixel = locs(g_prog_pixel);
    }
    if (g_pixel_light != 0 && g_prog_pixel != 0) prog = &g_prog_pixel, loc = &g_loc_pixel;
    else if (g_prog_split != 0) prog = &g_prog_split, loc = &g_loc_split;
    if (prog == nullptr) return;
    std::swap(g_prog, *prog);
    std::swap(g_loc, *loc);
}
SplitScope::~SplitScope() {
    if (prog == nullptr) return;
    std::swap(g_prog, *prog);
    std::swap(g_loc, *loc);
}

void set_batch_push(MobyVkPush& push, const Key& k) {
    push.uTme = gs::field(k.prim, 4, 1) != 0 ? 1 : 0;
    push.uFge = g_mrp_moby_fog != 0 && gs::field(k.prim, 5, 1) != 0 ? 1 : 0;
    push.uAte = static_cast<int32_t>(gs::field(k.test, 0, 1));
    push.uAtst = static_cast<int32_t>(gs::field(k.test, 1, 3));
    push.uAref = static_cast<int32_t>(gs::field(k.test, 4, 8));
    push.uAfail = static_cast<int32_t>(gs::field(k.test, 12, 2));
}

// orig: (none) — enhancement: draw_fur's Vulkan draws (`px` the longest hair on the screen, `push` the frame's). The view (set 1) and
// the vertices are bound; the pipeline, the push constants and set 0 are left to set again
void draw_fur_vk(const std::vector<const Batch*>& batches, bool split, float px, float longest, MobyVkPush push) {
    if (g_level.vk_fur.buffer == VK_NULL_HANDLE || g_vk_moby.fur_volume.view == VK_NULL_HANDLE) return;
    if (g_vk_moby.fur[0] == VK_NULL_HANDLE) {
        g_vk_moby.fur = {vk::create_shader_module(vk::shaders::kMrpMobyFurVs, sizeof(vk::shaders::kMrpMobyFurVs)),
                         vk::create_shader_module(vk::shaders::kMrpMobyFurFs, sizeof(vk::shaders::kMrpMobyFurFs)),
                         vk::create_shader_module(vk::shaders::kMrpMobyFurSplitVs, sizeof(vk::shaders::kMrpMobyFurSplitVs)),
                         vk::create_shader_module(vk::shaders::kMrpMobyFurSplitFs, sizeof(vk::shaders::kMrpMobyFurSplitFs))};
    }
    const fur::Settings& s = fur::settings();
    const Frame& F = g_frame;
    const auto& target = vk::current_target();
    MobyVkPipeKey pk{};
    pk.fur = true;
    pk.split_prog = split;
    pk.depth_test = true;
    pk.depth_write = true;
    pk.color_fmt = target.color_view != VK_NULL_HANDLE ? target.color_format : VK_FORMAT_UNDEFINED;
    pk.depth_fmt = target.depth_view != VK_NULL_HANDLE ? target.depth_format : VK_FORMAT_UNDEFINED;
    pk.has_stencil = target.stencil_view != VK_NULL_HANDLE;
    pk.ao_mark = pk.has_stencil && mrp_lighting_vk_ao_marking();
    VkCommandBuffer cb = vk::cmd();
    const VkBuffer buffers[2] = {g_level.vk_vbo.buffer, g_level.vk_fur.buffer};
    const VkDeviceSize offsets[2] = {0, 0};
    vkCmdBindVertexBuffers(cb, 0, 2, buffers, offsets);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, get_moby_vk_pipeline(pk));
    push.uPass = 0;
    const Batch* last = nullptr;
    rac::fur::each_shell(px, s.most, [&](int shell_class, float h, float fade) {
        const size_t c = static_cast<size_t>(shell_class);
        // (the shader's uFur and uFurLook in the two vectors the world's projection leaves unused: 128 bytes are all there may be)
        const float shell[4] = {h, longest, s.look.lean, s.look.cell}, look[4] = {s.look.root, s.look.tip, s.look.vary, fade};
        std::memcpy(push.uFrame, shell, sizeof shell);
        std::memcpy(push.uXyOff, look, sizeof look);
        for (const Batch* b : batches) {
            if (b->fur_count[c] == 0) continue;
            if (b != last) {
                bind_moby_vk_set0(cb, b->key.bucket, b->key.sampler, g_mrp_moby_mip != 0 ? 1 : 0);
                set_batch_push(push, b->key);
                last = b;
            }
            vkCmdPushConstants(cb, g_vk_moby.pipe_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
            vkCmdDrawIndexedIndirect(cb, g_vk_moby.indirect_alloc.buffer,
                                     g_vk_moby.indirect_alloc.offset + static_cast<VkDeviceSize>(F.fur_base[c] + b->fur_first[c]) * sizeof(DrawCmd), b->fur_count[c], sizeof(DrawCmd));
            ++g_st.gl_calls;
        }
    });
}

// orig: (none) — enhancement: the fur (fur.h) of some batches over them, shell by shell from the skin out, each over the ones
// below. After all of them: a part drawn after its neighbour's shells would be hidden at the seam behind their see-through
// edges. The depth's test is these batches' own; the program, the texture and the state are left to set again
void draw_fur(const std::vector<const Batch*>& batches, bool split, int win_w, int win_h, const gs::Viewport* vp, const MobyVkPush* vk_push = nullptr) {
    const fur::Settings& s = fur::settings();
    const rac::fur::Groom* groom = fur::groom_of(0);
    if (groom == nullptr) return;
    float unit = 0.0f;
    for (const Batch* b : batches) unit = std::max(unit, b->fur_px);
    const float longest = groom->max_length() * s.length;
    const float px = longest * unit * 0.5f * static_cast<float>(vp != nullptr ? vp->h : win_h);
    if (rac::fur::shell_count(px, s.most) == 0) return;
    const Frame& F = g_frame;
    if (vk::is_active()) {
        draw_fur_vk(batches, split, px, longest, *vk_push);
        return;
    }
    const FurProg& p = fur_prog(split);
    if (p.prog == 0) return;
    glUseProgram(p.prog);
    set_common_uniforms(p.loc, win_w, win_h, vp);
    glUniform1i(p.loc.tex, 0);
    glUniform1i(p.loc.mip, g_mrp_moby_mip);
    glUniform1i(p.loc.shade, g_render_shade);
    glUniform1i(p.loc.pass, 0);
    glUniform1i(p.vol, kFurUnit);
    glActiveTexture(GL_TEXTURE0 + kFurUnit);
    glBindTexture(GL_TEXTURE_3D, g_fur_volume);
    glBindSampler(static_cast<GLuint>(kFurUnit), 0);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    const Batch* last = nullptr;
    rac::fur::each_shell(px, s.most, [&](int shell_class, float h, float fade) {
        const size_t c = static_cast<size_t>(shell_class);
        glUniform4f(p.look, s.look.root, s.look.tip, s.look.vary, fade);
        glUniform4f(p.fur, h, longest, s.look.lean, s.look.cell);
        for (const Batch* b : batches) {
            if (b->fur_count[c] == 0) continue;
            if (b != last) {
                const Key& k = b->key;
                glBindTexture(GL_TEXTURE_2D_ARRAY, k.bucket >= 0 ? g_level.buckets[static_cast<size_t>(k.bucket)].tex : 0);
                glBindSampler(0, g_samplers[g_mrp_moby_mip != 0 ? 1 : 0][k.sampler & 15]);
                glUniform1i(p.loc.tme, gs::field(k.prim, 4, 1) != 0 ? 1 : 0);
                glUniform1i(p.loc.fge, g_mrp_moby_fog != 0 && gs::field(k.prim, 5, 1) != 0 ? 1 : 0);
                glUniform1i(p.loc.ate, static_cast<GLint>(gs::field(k.test, 0, 1)));
                glUniform1i(p.loc.atst, static_cast<GLint>(gs::field(k.test, 1, 3)));
                glUniform1i(p.loc.aref, static_cast<GLint>(gs::field(k.test, 4, 8)));
                glUniform1i(p.loc.afail, static_cast<GLint>(gs::field(k.test, 12, 2)));
                last = b;
            }
            gl_multi_draw_elements(F.draws.data(), F.fur_base[c] + b->fur_first[c], b->fur_count[c]);
            ++g_st.gl_calls;
        }
    });
    glActiveTexture(GL_TEXTURE0 + kFurUnit);
    glBindTexture(GL_TEXTURE_3D, 0);
    glActiveTexture(GL_TEXTURE0);
}

// orig: (host) the draw itself (the bound framebuffer, the viewport set by the caller)
// `rt`: only the batches of the moby at that address drawn into a render target (0: the frame's own, those never)
// (the furred batches' shells drawn before the batch of `k`: one that is blended, writes no depth or comes after the drop shadows)
bool fur_before(const Key& k, const Key& furred, bool shadows_to_come) {
    return gs::field(k.zbuf, 32, 1) != 0 || k.own_view || (shadows_to_come && k.deferred) || k.prim != furred.prim || k.alpha != furred.alpha;
}
void draw_batches(int win_w, int win_h, const gs::Viewport* vp, bool shadows = false, uint32_t rt = 0) {
    if (vk::is_active()) {
        if (!frame_uploaded()) upload_frame();
        Frame& F = g_frame;
        MobyVkPush push{};
        fill_common_vk_push(push, vp);
        push.uMipMode = g_mrp_moby_mip;
        push.uShade = g_render_shade;
        push.uPass = 0;

        if (!g_mrp_moby_keep_scissor) vk::set_scissor(false);
        bool cur_depth_clamp = (F.mode == 1 || rt != 0);
        const int mm = g_mrp_moby_mip != 0 ? 1 : 0;
        const uint8_t split_prog = !mrp_lighting_active() ? 0 : g_pixel_light != 0 ? 2 : 1;
        const uint64_t pl = reinterpret_cast<uint64_t>(g_vk_moby.pipe_layout);
        bool light_off = !(F.mode == 0 && g_rt_draw == nullptr);
        auto bind_light = [&] {
            if (light_off) mrp_lighting_vk_bind_off(pl);
            else mrp_lighting_vk_bind_receiver(pl, false, split_prog != 0);
        };

        vk::ensure_rendering();
        VkCommandBuffer cb = vk::cmd();
        VkDeviceSize voff = 0;
        vkCmdBindVertexBuffers(cb, 0, 1, &g_level.vk_vbo.buffer, &voff);
        vkCmdBindIndexBuffer(cb, g_level.vk_ibo.buffer, 0, VK_INDEX_TYPE_UINT32);
        bind_light();

        Key cur;
        bool have = false;
        bool shadows_done = !shadows || F.mode != 0 || (g_modern_shadows != 0 && g_lighting_original == 0);
        auto draw_shadows = [&] {
            shadows_done = true;
            const glm::mat4 m = world_view_proj();
#ifdef RAC1_HAS_NATIVE_WORLD
            const bool native = g_native_scene && native_world::draw_shadows();
#else
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            const bool native = false;
#else
            if (!mrp_shadows_draw(glm::value_ptr(m))) return;
#endif
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            if (!native && !mrp_shadows_draw(glm::value_ptr(m))) return;
#endif
            // (Lighting: Original with the occlusion: the shadows' counter left in the stencil the occlusion reads its mobys' marks from -
            // cleared, the mobys after it marking again; those drawn before lose their marks, the world's occlusion on them)
            if (mrp_lighting_vk_ao_marking()) vk::clear_attachments(false, nullptr, false, 1.0f, true, 0u);
            vk::ensure_rendering();
            VkDeviceSize vo = 0;
            vkCmdBindVertexBuffers(cb, 0, 1, &g_level.vk_vbo.buffer, &vo);
            vkCmdBindIndexBuffer(cb, g_level.vk_ibo.buffer, 0, VK_INDEX_TYPE_UINT32);
            bind_light();
            have = false;
        };
        bool own_on = false;
        auto own_view = [&](bool on) {
            if (on == own_on) return;
            own_on = on;
            push.uMode = on ? 1 : F.mode;
            float fb_w = static_cast<float>(lhu(0x001518d0)), fb_h = static_cast<float>(lhu(0x001518d2));
            if (fb_w <= 0.0f) fb_w = 512.0f;
            if (fb_h <= 0.0f) fb_h = 416.0f;
            const float xs = vp != nullptr ? vp->xscale : 1.0f;
            push.uFrame[0] = fb_w;
            push.uFrame[1] = fb_h;
            push.uFrame[2] = on ? xs : (vp != nullptr ? vp->xscale_3d : 1.0f);
            push.uFrame[3] = 0.0f;
            if (on) light_off = true;
            else if (F.mode == 0 && g_rt_draw == nullptr) light_off = false;
            bind_light();
            cur_depth_clamp = (on || F.mode == 1);
            if (on && vp != nullptr && xs < 1.0f) {
                const int cw = static_cast<int>(static_cast<float>(vp->w) * xs);
                vk::set_scissor(true, vp->x + (vp->w - cw) / 2, vp->y, cw, vp->h);
            } else if (!g_mrp_moby_keep_scissor) {
                vk::set_scissor(false);
            }
        };

        const auto& rt_info = vk::current_target();
        const VkFormat cfmt = rt_info.color_view != VK_NULL_HANDLE ? rt_info.color_format : VK_FORMAT_UNDEFINED;
        const VkFormat dfmt = rt_info.depth_view != VK_NULL_HANDLE ? rt_info.depth_format : VK_FORMAT_UNDEFINED;
        const bool has_stencil = rt_info.stencil_view != VK_NULL_HANDLE;

#ifdef RAC1_HAS_NATIVE_WORLD
        if (g_native_scene) {  // (those before the shadows are drawn)
            if (!shadows_done) draw_shadows();
            if (native_world::draw_deferred_mobys(mrp_lighting_vk_ao_marking())) {
                vk::ensure_rendering();
                VkDeviceSize vo = 0;
                vkCmdBindVertexBuffers(cb, 0, 1, &g_level.vk_vbo.buffer, &vo);
                vkCmdBindIndexBuffer(cb, g_level.vk_ibo.buffer, 0, VK_INDEX_TYPE_UINT32);
                bind_light();
                have = false;
            }
        }
#endif
        static std::vector<const Batch*> furred;  // (as OpenGL's below)
        furred.clear();
        auto draw_furred = [&] {
            if (furred.empty()) return;
            draw_fur(furred, split_prog, win_w, win_h, vp, &push);
            furred.clear();
            have = false;
        };
        for (const Batch& b : F.batches) {
            const Key& k = b.key;
            if (k.caster_only) continue;
            if (k.rt != rt) continue;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            if (g_native_scene && !k.own_view) continue;
#endif
            if (!furred.empty() && fur_before(k, furred[0]->key, !shadows_done)) draw_furred();
            if (rt == 0) own_view(k.own_view);
            if (!shadows_done && k.deferred) draw_shadows();
            {
                const char* why = nullptr;
                if (static_cast<uint64_t>(b.first) + b.count > F.draws.size()) why = "draw commands";
                for (uint32_t i = b.first; why == nullptr && i < b.first + b.count; ++i) {
                    const DrawCmd& c = F.draws[i];
                    if (static_cast<uint64_t>(c.first_index) + c.count > g_level.indices.size()) why = "indices";
                    else if (c.base_vertex != 0 || c.instances != 1 || (static_cast<uint64_t>(c.base_instance) + 1) * 4 > F.cmds.size()) why = "draw records";
                }
                if (why != nullptr) {
                    static uint32_t shown = 0;
                    if (shown++ < 8)
                        std::fprintf(stderr, "[mrp] batch refused (%s): first %u count %u (%zu draw commands, %zu records, %zu indices)\n", why, b.first, b.count, F.draws.size(),
                                     F.cmds.size(), g_level.indices.size());
                    continue;
                }
            }
            if (!have || k.bucket != cur.bucket || k.sampler != cur.sampler) {
                bind_moby_vk_set0(cb, k.bucket, k.sampler, mm);
            }
            if (!have || k.prim != cur.prim || k.test != cur.test || k.alpha != cur.alpha || k.zbuf != cur.zbuf) {
                set_batch_push(push, k);
                gs::DrawState ds{};
                ds.prim = k.prim;
                ds.alpha = k.alpha;
                gs::blend_state(ds);
            }
            const uint32_t kztst = gs::field(k.test, 17, 2);
            const bool ztest = gs::field(k.test, 16, 1) != 0 && kztst != 1;
            const bool zwrite = ztest && gs::field(k.zbuf, 32, 1) == 0;
            static const bool no_split = std::getenv("RAC1_GS_AFAIL_SPLIT") != nullptr && std::atoi(std::getenv("RAC1_GS_AFAIL_SPLIT")) == 0;
            const bool split = !no_split && zwrite && gs::field(k.test, 0, 1) != 0 && gs::field(k.test, 1, 3) != 1 && gs::field(k.test, 12, 2) != 0;

            MobyVkPipeKey pk{};
            pk.split_prog = split_prog;
            pk.caster = false;
            pk.depth_clamp = cur_depth_clamp;
            pk.depth_test = ztest;
            pk.depth_write = gs::field(k.zbuf, 32, 1) == 0;
            pk.depth_compare = kztst == 0 ? VK_COMPARE_OP_NEVER : kztst == 2 ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS;
            pk.color_mask = 0xF;
            pk.prim = k.prim & (1ull << 6);
            pk.alpha = pk.prim ? k.alpha : 0;
            pk.color_fmt = cfmt;
            pk.depth_fmt = dfmt;
            pk.has_stencil = has_stencil;
            pk.ao_mark = has_stencil && mrp_lighting_vk_ao_marking();

            cur = k;
            have = true;
            if (split) {
                MobyVkPipeKey pk_z = pk;
                pk_z.color_mask = 0;
                push.uPass = 1;
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, get_moby_vk_pipeline(pk_z));
                vkCmdPushConstants(cb, g_vk_moby.pipe_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
                vkCmdDrawIndexedIndirect(cb, g_vk_moby.indirect_alloc.buffer, g_vk_moby.indirect_alloc.offset + static_cast<VkDeviceSize>(b.first) * sizeof(DrawCmd), b.count,
                                         sizeof(DrawCmd));
                ++g_st.gl_calls;
                push.uPass = 0;
                pk.depth_write = false;
                if (kztst != 0) pk.depth_compare = VK_COMPARE_OP_LESS_OR_EQUAL;
            }
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, get_moby_vk_pipeline(pk));
            vkCmdPushConstants(cb, g_vk_moby.pipe_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
            vkCmdDrawIndexedIndirect(cb, g_vk_moby.indirect_alloc.buffer, g_vk_moby.indirect_alloc.offset + static_cast<VkDeviceSize>(b.first) * sizeof(DrawCmd), b.count,
                                     sizeof(DrawCmd));
            ++g_st.gl_calls;
            if (b.furred && rt == 0 && zwrite) furred.push_back(&b);
        }
        draw_furred();
        if (!shadows_done) draw_shadows();
        own_view(false);
        return;
    }

    const SplitScope split_scope;
    Frame& F = g_frame;
    // (the frame's storage buffers bound again: uploaded at its prepare, the world's draw may have bound its own since)
    for (int i = 0; i < 4; ++i) glBindBufferBase(kGlShaderStorageBuffer, static_cast<GLuint>(i), g_ssbo[i]);
    glUseProgram(g_prog);
    glBindVertexArray(g_level.vao);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_level.ibo);
    glBindBuffer(kGlDrawIndirectBuffer, g_indirect);
    set_common_uniforms(g_loc, win_w, win_h, vp);
    glUniform1i(g_loc.tex, 0);
    glUniform1i(g_loc.mip, g_mrp_moby_mip);
    glUniform1i(g_loc.shade, g_render_shade);
    glUniform1i(g_loc.pass, 0);
    glDisable(GL_CULL_FACE);
    if (!g_mrp_moby_keep_scissor) glDisable(GL_SCISSOR_TEST);  // (the full-screen menu's 4:3 cut kept)
    // the VU projection: the GS's depth clamped as gs_draw clamps it (the near plane: w > 0 by the side planes);
    // the world's: the GPU's near / far planes
    GLboolean depth_clamp = glIsEnabled(GL_DEPTH_CLAMP);
    if (F.mode == 1 || rt != 0) glEnable(GL_DEPTH_CLAMP);
    else glDisable(GL_DEPTH_CLAMP);
    glActiveTexture(GL_TEXTURE0);
    const int mm = g_mrp_moby_mip != 0 ? 1 : 0;
    Key cur;
    bool have = false;
    // (the drop shadows only in the world's projection and depth space; never with the modern lighting on - Daino's choice,
    // 2026-10-19 -, even where it has no sun's shadows (a zone without a sun, a view covered from it, the frames it does not
    // light): the mobys cast their own where there is a sun. The game still makes them: the frame's capture only goes undrawn)
    // (Lighting: Original, #138: the modern lighting without its sun - the drop shadows drawn as with the lighting off)
    bool shadows_done = !shadows || F.mode != 0 || (g_modern_shadows != 0 && g_lighting_original == 0);
    // the drop shadows come between the draw loop's first chain and its deferred mobys (0x24fc38 chains them there): the mobys
    // of the first chain are in the depth buffer the shadows' faces test against, the deferred ones are drawn over the darkening
    auto draw_shadows = [&] {
        shadows_done = true;
        const glm::mat4 m = world_view_proj();
        if (!mrp_shadows_draw(glm::value_ptr(m))) return;
        mrp_lighting_ao_moby_restart();  // (Lighting: Original with the occlusion: the mobys' marks after the shadows' counter, see Vulkan's)
        glUseProgram(g_prog);
        glBindVertexArray(g_level.vao);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_level.ibo);
        glBindBuffer(kGlDrawIndirectBuffer, g_indirect);
        glActiveTexture(GL_TEXTURE0);
        have = false;  // (the state of the batches is set again)
    };
    // the boot's title main menu: its boxes' batches (Key::own_view) in the game's 4:3 projection onto the 4:3 frame (as the
    // full-screen menu's mobys: mode 1, the frame's x scale, the GS depth clamped) and cut at that frame, the scene's in the world's
    bool own_on = false;
    auto own_view = [&](bool on) {
        if (on == own_on) return;
        own_on = on;
        glUniform1i(g_loc.mode, on ? 1 : F.mode);
        float fb_w = static_cast<float>(lhu(0x001518d0)), fb_h = static_cast<float>(lhu(0x001518d2));
        if (fb_w <= 0.0f) fb_w = 512.0f;
        if (fb_h <= 0.0f) fb_h = 416.0f;
        const float xs = vp != nullptr ? vp->xscale : 1.0f;
        glUniform4f(g_loc.frame, fb_w, fb_h, on ? xs : (vp != nullptr ? vp->xscale_3d : 1.0f), 0.0f);
        if (on) mrp_lighting_bind_off(g_loc.sh);
        else if (F.mode == 0) mrp_lighting_bind_receiver(g_loc.sh);
        if (on || F.mode == 1) glEnable(GL_DEPTH_CLAMP);
        else glDisable(GL_DEPTH_CLAMP);
        if (on && vp != nullptr && xs < 1.0f) {
            const int cw = static_cast<int>(static_cast<float>(vp->w) * xs);
            glEnable(GL_SCISSOR_TEST);
            glScissor(vp->x + (vp->w - cw) / 2, vp->y, cw, vp->h);
        } else if (!g_mrp_moby_keep_scissor) {
            glDisable(GL_SCISSOR_TEST);
        }
    };
    // the fur (fur.h) of the batches since the last call: before one that is blended or writes no depth, and at the end
    static std::vector<const Batch*> furred;
    furred.clear();
    auto draw_furred = [&] {
        if (furred.empty()) return;
        draw_fur(furred, split_scope.prog != nullptr, win_w, win_h, vp);
        furred.clear();
        glUseProgram(g_prog);
        have = false;  // (the state of the batches is set again)
    };
    for (const Batch& b : F.batches) {
        const Key& k = b.key;
        if (k.caster_only) continue;  // (the cached mobys outside the view: the shadow maps' only)
        if (k.rt != rt) continue;     // (a render target's mobys, drawn there)
        if (!furred.empty() && fur_before(k, furred[0]->key, !shadows_done)) draw_furred();
        if (rt == 0) own_view(k.own_view);
        if (!shadows_done && k.deferred) draw_shadows();
        {  // the batch's draw commands checked against the buffers they read: one outside them is refused (logged)
            const char* why = nullptr;
            if (static_cast<uint64_t>(b.first) + b.count > F.draws.size()) why = "draw commands";
            for (uint32_t i = b.first; why == nullptr && i < b.first + b.count; ++i) {
                const DrawCmd& c = F.draws[i];
                if (static_cast<uint64_t>(c.first_index) + c.count > g_level.indices.size()) why = "indices";
                else if (c.base_vertex != 0 || c.instances != 1 || (static_cast<uint64_t>(c.base_instance) + 1) * 4 > F.cmds.size()) why = "draw records";
            }
            if (why != nullptr) {
                static uint32_t shown = 0;
                if (shown++ < 8)
                    std::fprintf(stderr, "[mrp] batch refused (%s): first %u count %u (%zu draw commands, %zu records, %zu indices)\n", why, b.first, b.count, F.draws.size(),
                                 F.cmds.size(), g_level.indices.size());
                continue;
            }
        }
        if (!have || k.bucket != cur.bucket) glBindTexture(GL_TEXTURE_2D_ARRAY, k.bucket >= 0 ? g_level.buckets[static_cast<size_t>(k.bucket)].tex : 0);
        if (!have || k.sampler != cur.sampler) glBindSampler(0, g_samplers[mm][k.sampler & 15]);
        if (!have || k.prim != cur.prim || k.test != cur.test || k.alpha != cur.alpha || k.zbuf != cur.zbuf) {
            glUniform1i(g_loc.tme, gs::field(k.prim, 4, 1) != 0 ? 1 : 0);
            glUniform1i(g_loc.fge, g_mrp_moby_fog != 0 && gs::field(k.prim, 5, 1) != 0 ? 1 : 0);
            glUniform1i(g_loc.ate, static_cast<GLint>(gs::field(k.test, 0, 1)));
            glUniform1i(g_loc.atst, static_cast<GLint>(gs::field(k.test, 1, 3)));
            glUniform1i(g_loc.aref, static_cast<GLint>(gs::field(k.test, 4, 8)));
            glUniform1i(g_loc.afail, static_cast<GLint>(gs::field(k.test, 12, 2)));
            gs::DrawState ds{};
            ds.prim = k.prim;
            ds.alpha = k.alpha;
            gs::blend_state(ds);
            const uint32_t ztst = gs::field(k.test, 17, 2);
            if (gs::field(k.test, 16, 1) != 0 && ztst != 1) {  // the GS's GEQUAL / GREATER on the host's depth: LEQUAL / LESS
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(ztst == 0 ? GL_NEVER : ztst == 2 ? GL_LEQUAL : GL_LESS);
            } else {
                glDisable(GL_DEPTH_TEST);
            }
        }
        // the GS writes the Z of the pixels that pass the alpha test (and of those failing with ZB_ONLY), the colour of those
        // that pass (and of those failing with FB_ONLY / RGB_ONLY): a translucent moby with AFAIL != KEEP (the explosions' shock-wave
        // spheres, alpha GEQUAL 8 failing RGB_ONLY) wrote Z over its whole surface and hid what is drawn after it inside (the hero)
        const uint32_t kztst = gs::field(k.test, 17, 2);
        const bool zwrite = gs::field(k.test, 16, 1) != 0 && kztst != 1 && gs::field(k.zbuf, 32, 1) == 0;
        static const bool no_split = std::getenv("RAC1_GS_AFAIL_SPLIT") != nullptr && std::atoi(std::getenv("RAC1_GS_AFAIL_SPLIT")) == 0;  // (testing: the old way)
        const bool split = !no_split && zwrite && gs::field(k.test, 0, 1) != 0 && gs::field(k.test, 1, 3) != 1 && gs::field(k.test, 12, 2) != 0;
        glDepthMask(gs::field(k.zbuf, 32, 1) == 0 ? GL_TRUE : GL_FALSE);
        cur = k;
        have = true;
        if (split) {  // (the Z first, then the colour against it with LEQUAL: an opaque part's back faces stay hidden, as per primitive on the GS)
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glUniform1i(g_loc.pass, 1);
            gl_multi_draw_elements(F.draws.data(), b.first, b.count);
            glUniform1i(g_loc.pass, 0);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDepthMask(GL_FALSE);
            if (kztst != 0) glDepthFunc(GL_LEQUAL);
            ++g_st.gl_calls;
        }
        gl_multi_draw_elements(F.draws.data(), b.first, b.count);
        ++g_st.gl_calls;
        if (split) {
            glDepthMask(GL_TRUE);
            glDepthFunc(kztst == 0 ? GL_NEVER : kztst == 2 ? GL_LEQUAL : GL_LESS);
        }
        if (b.furred && rt == 0 && zwrite) furred.push_back(&b);
    }
    draw_furred();
    if (!shadows_done) draw_shadows();
    own_view(false);
    glBindSampler(0, 0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    if (depth_clamp) glEnable(GL_DEPTH_CLAMP);
    else glDisable(GL_DEPTH_CLAMP);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    glBindVertexArray(0);
    glBindBuffer(kGlDrawIndirectBuffer, 0);
    glUseProgram(0);
}

// orig: (host) see mrp_lighting.h: the frame's mobys into the bound shadow map (their batches that write depth; alpha-tested cut-outs)
// (`sphere` (x, y, z, r): a point light's cube - the draws of the parts within its radius (+ a margin for the part's size) alone,
// their commands in a buffer of their own)
GLuint g_indirect_near = 0;
// a draw command within the index list its draw reads. One past its end is never submitted: Radeon RX 5000 (GFX10) hangs on an
// indexed draw with nothing left in its index buffer, and the drivers cannot see an indirect draw's first index (#210)
bool caster_draw_ok(const DrawCmd& c) { return static_cast<uint64_t>(c.first_index) + c.count <= g_level.indices.size(); }
// orig: (host) the batch's draws all within the index list (the first ones refused are logged)
bool caster_batch_ok(const Frame& F, const Batch& b) {
    if (static_cast<uint64_t>(b.first) + b.count > F.draws.size()) return false;
    for (uint32_t i = b.first; i < b.first + b.count; ++i)
        if (!caster_draw_ok(F.draws[i])) {
            static uint32_t shown = 0;
            if (shown++ < 8)
                std::fprintf(stderr, "[mrp] shadow casters refused (indices): first %u count %u of %zu\n", F.draws[i].first_index, F.draws[i].count, g_level.indices.size());
            return false;
        }
    return true;
}
void draw_casters(const float* light_vp, const float* sphere, const float* within) {
    Frame& F = g_frame;
    if (F.mode != 0 || F.batches.empty()) return;
    if (vk::is_active() && !frame_uploaded()) upload_frame();
    static std::vector<std::pair<uint32_t, uint32_t>> ranges;  // (per batch: first / count in the near buffer)
    static std::vector<DrawCmd> near;
    static std::vector<uint8_t> part_vis;
    ranges.clear();
    // a sun cascade's (an orthographic light_vp: w 1): the parts whose bounding sphere lies outside its square left out - nothing of
    // theirs reaches the map, the near cascade (18 units across at High) no longer drawing every moby within the shadows' distance
    // (RAC1_SHADOW_PART_CULL=0: every part, as before)
    static const bool ortho_cull_on = std::getenv("RAC1_SHADOW_PART_CULL") == nullptr || std::atoi(std::getenv("RAC1_SHADOW_PART_CULL")) != 0;
    const bool ortho = ortho_cull_on && light_vp != nullptr && light_vp[3] == 0.0f && light_vp[7] == 0.0f && light_vp[11] == 0.0f && light_vp[15] == 1.0f;
    const bool filter = sphere != nullptr || within != nullptr || ortho;
    vk::RingAlloc near_alloc{};
    if (filter) {
        const glm::vec3 c = sphere != nullptr ? glm::vec3(sphere[0], sphere[1], sphere[2]) : glm::vec3(0.0f);
        const float lim = sphere != nullptr ? sphere[3] + 6.0f : 1e30f;
        const float lim2 = sphere != nullptr ? lim * lim : 1e30f;
        // the shadows' distance: the parts within it of the camera
        const glm::vec3 wc = within != nullptr ? glm::vec3(within[0], within[1], within[2]) : glm::vec3(0.0f);
        const float wd = within != nullptr ? within[3] : 1e30f;
        const float wd2 = within != nullptr ? wd * wd : 1e30f;
        const glm::mat4 vp = ((sphere != nullptr || ortho) && light_vp != nullptr) ? glm::make_mat4(light_vp) : glm::mat4(1.0f);
        const float osx = glm::length(glm::vec3(vp[0][0], vp[1][0], vp[2][0])), osy = glm::length(glm::vec3(vp[0][1], vp[1][1], vp[2][1]));
        const size_t nparts = F.part_pos.size();
        part_vis.assign(nparts, 0);
        uint32_t any_vis = 0;
        for (size_t p = 0; p < nparts; ++p) {
            if (p < F.part_own.size() && F.part_own[p] != 0) continue;
            const glm::vec3 pos = F.part_pos[p];
            if (ortho) {  // (the part's sphere - as mrp_moby_caster_parts takes it - against the cascade's square)
                const glm::vec4 q = vp * glm::vec4(pos, 1.0f);
                const float r = p < F.part_rad.size() ? F.part_rad[p] : 4.0f;
                if (std::abs(q.x) - r * osx > 1.0f || std::abs(q.y) - r * osy > 1.0f) continue;
            }
            if (sphere != nullptr) {
                const glm::vec3 d = pos - c;
                if (glm::dot(d, d) > lim2) continue;
                if (light_vp != nullptr) {
                    const glm::vec4 clip = vp * glm::vec4(pos, 1.0f);
                    // Reject parts behind the cube face or well outside its 90-degree frustum (with 6.0u margin for part size)
                    if (clip.w < -6.0f || std::abs(clip.x) > clip.w + 8.5f || std::abs(clip.y) > clip.w + 8.5f) continue;
                }
            }
            if (within != nullptr) {
                const glm::vec3 dw = pos - wc;
                if (glm::dot(dw, dw) > wd2) continue;
            }
            part_vis[p] = 1;
            ++any_vis;
        }
        if (any_vis == 0) return;
        near.clear();
        ranges.reserve(F.batches.size());
        for (const Batch& b : F.batches) {
            const uint32_t first = static_cast<uint32_t>(near.size());
            const uint32_t kztst = gs::field(b.key.test, 17, 2);
            const bool zwrite = gs::field(b.key.test, 16, 1) != 0 && kztst != 1 && gs::field(b.key.zbuf, 32, 1) == 0;
            if (zwrite) {
                for (uint32_t i = b.first; i < b.first + b.count && i < F.draws.size(); ++i) {
                    const uint32_t ci = F.draws[i].base_instance;
                    const uint32_t part = 4 * ci < F.cmds.size() ? F.cmds[4 * ci] : 0xffffffffu;
                    if (part >= nparts || !part_vis[part] || !caster_draw_ok(F.draws[i])) continue;
                    near.push_back(F.draws[i]);
                }
            }
            ranges.push_back({first, static_cast<uint32_t>(near.size()) - first});
        }
        if (near.empty()) return;
        if (vk::is_active()) {
            near_alloc = vk::alloc_ring(near.size() * sizeof(DrawCmd), 16);
            std::memcpy(near_alloc.ptr, near.data(), near.size() * sizeof(DrawCmd));
        } else {
            if (g_indirect_near == 0) glGenBuffers(1, &g_indirect_near);
            rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &g_indirect_near, "MRP mobys: frame buffers");
            glBindBuffer(kGlDrawIndirectBuffer, g_indirect_near);
            glBufferData(kGlDrawIndirectBuffer, static_cast<GLsizeiptr>(near.size() * sizeof(DrawCmd)), near.data(), GL_STREAM_DRAW);
        }
    }
    if (vk::is_active()) {
        vk::ensure_rendering();
        VkCommandBuffer cb = vk::cmd();
        VkDeviceSize voff = 0;
        vkCmdBindVertexBuffers(cb, 0, 1, &g_level.vk_vbo.buffer, &voff);
        vkCmdBindIndexBuffer(cb, g_level.vk_ibo.buffer, 0, VK_INDEX_TYPE_UINT32);
        mrp_lighting_vk_bind_caster(reinterpret_cast<uint64_t>(g_vk_moby.pipe_layout), light_vp);

        MobyVkPush push{};
        fill_common_vk_push(push, nullptr);
        push.uMipMode = g_mrp_moby_mip;
        push.uShade = 0;
        push.uPass = 0;
        push.uFge = 0;

        MobyVkPipeKey pk{};
        pk.split_prog = 0;
        pk.caster = true;
        pk.depth_clamp = false;
        pk.depth_test = true;
        pk.depth_write = true;
        pk.depth_compare = VK_COMPARE_OP_LESS_OR_EQUAL;
        pk.color_mask = 0;
        pk.color_fmt = VK_FORMAT_UNDEFINED;
        pk.depth_fmt = VK_FORMAT_D32_SFLOAT;
        pk.has_stencil = false;
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, get_moby_vk_pipeline(pk));

        const int mm = g_mrp_moby_mip != 0 ? 1 : 0;
        const vk::RingAlloc& ind = filter ? near_alloc : g_vk_moby.indirect_alloc;
        Key cur;
        bool have = false;
        for (size_t bi = 0; bi < F.batches.size(); ++bi) {
            const Batch& b = F.batches[bi];
            const Key& k = b.key;
            const uint32_t kztst = gs::field(k.test, 17, 2);
            const bool zwrite = gs::field(k.test, 16, 1) != 0 && kztst != 1 && gs::field(k.zbuf, 32, 1) == 0;
            if (!zwrite || k.own_view) continue;
            if (!filter && !caster_batch_ok(F, b)) continue;
            const uint32_t dfirst = filter ? ranges[bi].first : b.first, dcount = filter ? ranges[bi].second : b.count;
            if (dcount == 0) continue;
            if (!have || k.bucket != cur.bucket || k.sampler != cur.sampler) {
                bind_moby_vk_set0(cb, k.bucket, k.sampler, mm);
            }
            if (!have || k.prim != cur.prim || k.test != cur.test) {
                push.uTme = gs::field(k.prim, 4, 1) != 0 ? 1 : 0;
                push.uAte = static_cast<int32_t>(gs::field(k.test, 0, 1));
                push.uAtst = static_cast<int32_t>(gs::field(k.test, 1, 3));
                push.uAref = static_cast<int32_t>(gs::field(k.test, 4, 8));
                push.uAfail = static_cast<int32_t>(gs::field(k.test, 12, 2));
                vkCmdPushConstants(cb, g_vk_moby.pipe_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
            }
            cur = k;
            have = true;
            vkCmdDrawIndexedIndirect(cb, ind.buffer, ind.offset + static_cast<VkDeviceSize>(dfirst) * sizeof(DrawCmd), dcount, sizeof(DrawCmd));
        }
        return;
    }
    for (int i = 0; i < 4; ++i) glBindBufferBase(kGlShaderStorageBuffer, static_cast<GLuint>(i), g_ssbo[i]);
    glUseProgram(g_prog);
    glBindVertexArray(g_level.vao);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g_level.ibo);
    glBindBuffer(kGlDrawIndirectBuffer, filter ? g_indirect_near : g_indirect);
    set_common_uniforms(g_loc, 0, 0, nullptr);
    mrp_lighting_bind_caster(g_loc.sh, light_vp);
    glUniform1i(g_loc.tex, 0);
    glUniform1i(g_loc.mip, g_mrp_moby_mip);
    glUniform1i(g_loc.shade, 0);
    glUniform1i(g_loc.pass, 0);
    glUniform1i(g_loc.fge, 0);
    glDisable(GL_CULL_FACE);
    glActiveTexture(GL_TEXTURE0);
    const int mm = g_mrp_moby_mip != 0 ? 1 : 0;
    Key cur;
    bool have = false;
    for (size_t bi = 0; bi < F.batches.size(); ++bi) {
        const Batch& b = F.batches[bi];
        const Key& k = b.key;
        const uint32_t kztst = gs::field(k.test, 17, 2);
        const bool zwrite = gs::field(k.test, 16, 1) != 0 && kztst != 1 && gs::field(k.zbuf, 32, 1) == 0;
        if (!zwrite || k.own_view) continue;
        if (!filter && !caster_batch_ok(F, b)) continue;
        const uint32_t dfirst = filter ? ranges[bi].first : b.first, dcount = filter ? ranges[bi].second : b.count;
        if (dcount == 0) continue;
        if (!have || k.bucket != cur.bucket) glBindTexture(GL_TEXTURE_2D_ARRAY, k.bucket >= 0 ? g_level.buckets[static_cast<size_t>(k.bucket)].tex : 0);
        if (!have || k.sampler != cur.sampler) glBindSampler(0, g_samplers[mm][k.sampler & 15]);
        if (!have || k.prim != cur.prim || k.test != cur.test) {
            glUniform1i(g_loc.tme, gs::field(k.prim, 4, 1) != 0 ? 1 : 0);
            glUniform1i(g_loc.ate, static_cast<GLint>(gs::field(k.test, 0, 1)));
            glUniform1i(g_loc.atst, static_cast<GLint>(gs::field(k.test, 1, 3)));
            glUniform1i(g_loc.aref, static_cast<GLint>(gs::field(k.test, 4, 8)));
            glUniform1i(g_loc.afail, static_cast<GLint>(gs::field(k.test, 12, 2)));
        }
        cur = k;
        have = true;
        gl_multi_draw_elements(filter ? near.data() : F.draws.data(), dfirst, dcount);
    }
    glBindSampler(0, 0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    glBindVertexArray(0);
    glBindBuffer(kGlDrawIndirectBuffer, 0);
    mrp_lighting_bind_off(g_loc.sh);
    glUseProgram(0);
}

// orig: (host) the shader check: every part's GPU vertices run through the vertex shader with transform
// feedback, against mrp::skin_packet (the moby's packets in order, one VU0 state) and mrp::vu1_vertex
void shader_check(const gs::Viewport* vp) {
    Frame& F = g_frame;
    const MrpFrame& f = mrp_scene();
    if (F.refs.empty()) return;
    // the TF draws need a draw record per part: appended after the frame's
    std::vector<uint32_t> cmds = F.cmds;
    const uint32_t base = static_cast<uint32_t>(cmds.size() / 4);
    for (uint32_t i = 0; i < F.refs.size(); ++i) cmds.insert(cmds.end(), {i, 1u, 0u, 0u});
    draw_ids_reserve(cmds.size() / 4);  // (the TF draws' base instances: base + i)
    glBindBuffer(kGlShaderStorageBuffer, g_ssbo[2]);
    glBufferData(kGlShaderStorageBuffer, static_cast<GLsizeiptr>(cmds.size() * 4), cmds.data(), GL_STREAM_DRAW);
    glBindBufferBase(kGlShaderStorageBuffer, 2, g_ssbo[2]);
    size_t total = 0;
    for (const auto& r : F.refs) total += r.cls->packets[r.packet].vertex_count;
    struct TfOut {
        int32_t pos[4];
        int32_t col[4];
        float stq[4];
        int32_t xyz[4];
    };
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, g_tf_buf);
    glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, static_cast<GLsizeiptr>(std::max<size_t>(total, 1) * sizeof(TfOut)), nullptr, GL_STREAM_READ);
    glUseProgram(g_tf_prog);
    set_common_uniforms(g_tf_loc, 0, 0, vp);
    glBindVertexArray(g_level.vao);
    glEnable(GL_RASTERIZER_DISCARD);
    size_t at = 0;
    std::vector<size_t> offs(F.refs.size());
    for (uint32_t i = 0; i < F.refs.size(); ++i) {
        const PacketGpu& pg = F.refs[i].cls->packets[F.refs[i].packet];
        offs[i] = at;
        if (pg.vertex_count == 0) continue;
        glBindBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER, 0, g_tf_buf, static_cast<GLintptr>(at * sizeof(TfOut)), static_cast<GLsizeiptr>(pg.vertex_count * sizeof(TfOut)));
        glBeginTransformFeedback(GL_POINTS);
        p_draw_arrays_instanced_base_instance(GL_POINTS, static_cast<GLint>(pg.first_vertex), static_cast<GLsizei>(pg.vertex_count), 1, base + i);
        glEndTransformFeedback();
        at += pg.vertex_count;
    }
    glDisable(GL_RASTERIZER_DISCARD);
    std::vector<TfOut> out(at);
    if (at > 0) glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER, 0, static_cast<GLsizeiptr>(at * sizeof(TfOut)), out.data());
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, 0);
    glBindVertexArray(0);
    glUseProgram(0);
    // the CPU reference: per moby, its packets skinned in order on one VU0 state
    std::vector<float> normals(0x200);
    for (uint32_t i = 0; i < 0x200; ++i) normals[i] = lwc1(OV(0x00166080) + 4 * i);
    uint32_t cur_moby = 0xffffffffu;
    auto st = std::make_unique<mrp::SkinState>();
    std::vector<float> joints;
    mrp::SkinInput in;
    static int shown = 0;
    for (uint32_t i = 0; i < F.refs.size(); ++i) {
        const auto& r = F.refs[i];
        const MrpMoby& m = f.mobys[r.moby];
        const mrp::MobyClass& c = *r.cls->asset;
        if (cur_moby != r.moby || r.packet == m.first_packet) {
            cur_moby = r.moby;
            *st = mrp::SkinState{};
            joints.assign(static_cast<size_t>(m.joint_count) * 16, 0.0f);
            for (uint32_t j = 0; j < m.joint_count; ++j) std::memcpy(&joints[j * 16], &f.joints[m.joint_first + j], 64);
            in.joints = reinterpret_cast<const float(*)[16]>(joints.data());
            in.joint_count = m.joint_count;
            for (uint32_t q = 0; q < 8; ++q) std::memcpy(in.light[q].data(), &f.records[m.record_first + 0x40 + q * 0x10], 16);
            in.normal_table = reinterpret_cast<const float(*)[2]>(normals.data());
        }
        const mrp::Packet& p = c.packets[r.packet];
        std::vector<std::array<int16_t, 3>> pos;
        std::vector<std::array<uint8_t, 4>> rgba;
        mrp::skin_packet(p, in, *st, pos, rgba);
        ++g_st.chk_parts;
        {  // the CPU reference against what this frame's chain sends VU1 (the skinning's output in EE memory: as in
           // mrp_scene_asset, here on every frame of the run): positions V3-16 at 0, colours V4-8 at 97
            const MrpPart& sp = f.parts[m.part_first + (r.packet - m.first_packet)];
            const MrpUnpack* up = nullptr;
            const MrpUnpack* uc = nullptr;
            for (uint32_t u = 0; u < sp.unpack_count; ++u) {
                const MrpUnpack& un = f.unpacks[sp.unpack_first + u];
                if (un.cmd == 0x69 && un.dest == 0) up = &un;
                if (un.cmd == 0x6e && un.dest == 97) uc = &un;
            }
            if (up == nullptr || uc == nullptr) ++g_st.chk_chain_missing;
            else
                for (uint32_t s = 0; s < p.n_slots && s < up->num; ++s) {
                    ++g_st.chk_chain_slots;
                    bool pok = true, cok = true;
                    for (uint32_t l = 0; l < 3; ++l) pok = pok && std::abs(static_cast<int16_t>(lhu(up->data + s * 6 + l * 2)) - pos[s][l]) <= 1;
                    for (uint32_t l = 0; l < 4; ++l) {
                        const int32_t want = r.tint ? static_cast<int32_t>(F.parts[r.part].sub[l]) : rgba[s][l];
                        cok = cok && std::abs(static_cast<int32_t>(lbu(uc->data + s * 4 + l)) - want) <= 1;
                    }
                    if (!pok) ++g_st.chk_chain_pos;
                    if (!cok) ++g_st.chk_chain_col;
                    static int shown_c = 0;
                    if ((!pok || !cok) && shown_c++ < 10)
                        std::printf("[mrp-check] chain differs: class %d packet %u slot %u pos %d %d %d / %d %d %d col %u %u %u %u / %u %u %u %u\n", c.o_class, r.packet, s + 1,
                                    static_cast<int16_t>(lhu(up->data + s * 6)), static_cast<int16_t>(lhu(up->data + s * 6 + 2)), static_cast<int16_t>(lhu(up->data + s * 6 + 4)),
                                    pos[s][0], pos[s][1], pos[s][2], lbu(uc->data + s * 4), lbu(uc->data + s * 4 + 1), lbu(uc->data + s * 4 + 2), lbu(uc->data + s * 4 + 3),
                                    rgba[s][0], rgba[s][1], rgba[s][2], rgba[s][3]);
                }
        }
        const PartGpu& P = F.parts[r.part];
        mrp::Vu1Consts k{};
        std::memcpy(k.rows, P.rows, sizeof k.rows);
        std::memcpy(k.offset, F.offset, sizeof k.offset);
        k.proj = F.proj;
        k.fog_min = F.fog_min;
        const PacketGpu& pg = r.cls->packets[r.packet];
        for (uint32_t v = 0; v < pg.vertex_count; ++v) {
            const TfOut& o = out[offs[i] + v];
            const uint8_t slot = pg.vslots[v][0], q2 = pg.vslots[v][1];
            ++g_st.chk_vertices;
            const auto& ep = pos[slot - 1u];
            int dp = 0;
            for (int l = 0; l < 3; ++l) dp = std::max(dp, std::abs(o.pos[l] - ep[static_cast<size_t>(l)]));
            if (dp == 0) ++g_st.chk_pos_exact;
            else if (dp <= 1) ++g_st.chk_pos_1;
            else ++g_st.chk_pos_bad;
            int32_t ec[4];
            for (int l = 0; l < 4; ++l) ec[l] = r.tint ? static_cast<int32_t>(P.sub[l]) : rgba[slot - 1u][static_cast<size_t>(l)];
            if (r.tint) ++g_st.chk_tint;
            int dc = 0;
            for (int l = 0; l < 4; ++l) dc = std::max(dc, std::abs(o.col[l] - ec[l]));
            if (dc == 0) ++g_st.chk_col_exact;
            else if (dc <= 1) ++g_st.chk_col_1;
            else ++g_st.chk_col_bad;
            // the VU1 vertex from the GPU's own skinned position (the skinning compared above)
            const int32_t ip[3] = {o.pos[0], o.pos[1], o.pos[2]};
            const int32_t irgba[4] = {ec[0], ec[1], ec[2], ec[3]};
            const int32_t iuv[2] = {p.uv[slot - 1u][0], p.uv[slot - 1u][1]};
            mrp::GsVertex g = mrp::vu1_vertex(k, ip, irgba, iuv, false);
            if (q2 != 0) {  // STQ x the q2 slot's Q (kick_triangles), from the CPU's skinned q2 position
                float p2w = k.rows[3][3];
                p2w = p2w + k.rows[0][3] * static_cast<float>(pos[q2 - 1u][0]);
                p2w = p2w + k.rows[1][3] * static_cast<float>(pos[q2 - 1u][1]);
                p2w = p2w + k.rows[2][3] * static_cast<float>(pos[q2 - 1u][2]);
                float pw = k.rows[3][3];
                pw = pw + k.rows[0][3] * static_cast<float>(ip[0]);
                pw = pw + k.rows[1][3] * static_cast<float>(ip[1]);
                pw = pw + k.rows[2][3] * static_cast<float>(ip[2]);
                const float qq = (k.proj / pw) * (k.proj / p2w);
                g.s = static_cast<float>(iuv[0]) * (1.0f / 4096.0f) * qq;
                g.t = static_cast<float>(iuv[1]) * (1.0f / 4096.0f) * qq;
                g.q = 1.0f * qq;
            }
            auto rel = [](float a, float b) { return std::fabs(a - b) <= 1e-5f * std::max(1.0f, std::max(std::fabs(a), std::fabs(b))); };
            if (!rel(o.stq[0], g.s) || !rel(o.stq[1], g.t) || !rel(o.stq[2], g.q)) ++g_st.chk_stq_bad;
            const int dx = std::max(std::abs(o.xyz[0] - static_cast<int32_t>(g.x)), std::abs(o.xyz[1] - static_cast<int32_t>(g.y)));
            if (dx == 0) ++g_st.chk_xy_exact;
            else if (dx <= 1) ++g_st.chk_xy_1;
            else {
                ++g_st.chk_xy_bad;
                static int shown_xy = 0;
                if (shown_xy++ < 6)
                    std::printf("[mrp-check] class %d packet %u slot %u: X %d / %u, Y %d / %u (w %g, Q %g)\n", c.o_class, r.packet, slot, o.xyz[0], g.x, o.xyz[1], g.y, o.stq[3],
                                static_cast<double>(k.proj / o.stq[3]));
            }
            // Z: the XYZF2 24 bits (z >> 4); within 1 or 1/1024 relative (the float's rounding, 4)
            const int64_t za = (o.xyz[2] >> 4) & 0xffffff, zb = (static_cast<int32_t>(g.z) >> 4) & 0xffffff;
            if (std::llabs(za - zb) > std::max<int64_t>(1, std::max(za, zb) / 1024)) ++g_st.chk_z_bad;
            {  // the fog byte: the moby's F (micro 0x22d), or per vertex in the clipping program (0x00a), from the position the GPU skinned
                const bool clipmode = P.info[3] != 0;
                float pw = k.rows[3][3];
                pw = pw + k.rows[0][3] * static_cast<float>(ip[0]);
                pw = pw + k.rows[1][3] * static_cast<float>(ip[1]);
                pw = pw + k.rows[2][3] * static_cast<float>(ip[2]);
                const float fog = std::min(std::max((clipmode ? pw : k.rows[3][3]) + k.offset[3], k.fog_min), 255.0f);
                ++g_st.chk_fog;
                if (clipmode) ++g_st.chk_fog_clip;
                if (std::abs(o.xyz[3] - static_cast<int32_t>(fog)) > 0) ++g_st.chk_fog_bad;
            }
            if ((dp > 1 || dc > 1) && shown < 10) {
                ++shown;
                std::printf("[mrp-check] class %d packet %u slot %u: pos %d %d %d / %d %d %d col %d %d %d %d / %d %d %d %d\n", c.o_class, r.packet, slot, o.pos[0], o.pos[1], o.pos[2],
                            ep[0], ep[1], ep[2], o.col[0], o.col[1], o.col[2], o.col[3], ec[0], ec[1], ec[2], ec[3]);
            }
        }
    }
    // the frame's draw records back
    glBindBuffer(kGlShaderStorageBuffer, g_ssbo[2]);
    glBufferData(kGlShaderStorageBuffer, static_cast<GLsizeiptr>(std::max<size_t>(F.cmds.size() * 4, 16)), F.cmds.data(), GL_STREAM_DRAW);
    glBindBufferBase(kGlShaderStorageBuffer, 2, g_ssbo[2]);
    glBindBuffer(kGlShaderStorageBuffer, 0);
}

// the frame extrapolation's history (g_frame_extrap only): per step, each moby drawn in the world's view, its world matrix (its first
// part's), by its address and class; the frame's own clips, put back after the extrapolated draws
struct MobyHistory {
    bool ok = false;
    uint64_t frame = 0;
    std::unordered_map<uint64_t, Frame::MobyXf> w;
    std::unordered_map<uint32_t, size_t> by_address;
    std::vector<MrpMat4> joints;
};
MobyHistory g_mh_prev, g_mh_cur;
std::unordered_map<uint32_t,glm::vec3> g_shadow_shift;
uint64_t g_mx_build = 0, g_mx_base_build = ~0ull;
std::vector<std::array<float, 16>> g_mx_base;
uint64_t mx_key(const Frame::MobyXf& x) {
    return (uint64_t(x.moby) << 32) | (x.uid << 16) | uint16_t(x.class_id);
}
glm::mat4 joint_mat(const MrpMat4&);
#include "extrap_check.inc"

#include "extrap_attachments.inc"
// A nearly static key can give a larger rounding change in the VU
// operations at a partial time than over the entire step (e.g. 607).
// For tiny axis changes, distribute the predicted endpoint's
// rounding evenly. Larger turns always use the local joint solver.
void refine_small_motion(const Frame::MobyXf& x, uint32_t previous, float fraction, MrpMat4* out) {
    const auto* start = g_mh_cur.joints.data() + x.joint_first;
    auto tiny = [&](const MrpMat4* pose) {
        for (unsigned j = 0; j < x.joint_count; ++j) {
            const auto d = joint_mat(pose[j]) - joint_mat(start[j]);
            for (int c = 0; c < 4; ++c) {
                const auto v = glm::vec3(d[c]);
                if (glm::dot(v, v) > (c == 3 ? 64.f : 1.6e-5f)) return false;
            }
        }
        return true;
    };
    if (!tiny(out)) return;
    static thread_local std::vector<MrpMat4> target;
    target.assign(start, start + x.joint_count);
    const auto* path = extrap_pose::carry(x.pose, previous, false, 1, target.data());
    if (!std::strcmp(path, "clock-hold")) return;
    if (!tiny(target.data())) return;
    for (unsigned j = 0; j < x.joint_count; ++j)
        for (int k = 0; k < 4; ++k) {
            const auto& a = start[j].r[k];
            const auto& b = target[j].r[k];
            auto& v = out[j].r[k];
            v.x = std::lerp(a.x, b.x, fraction);
            v.y = std::lerp(a.y, b.y, fraction);
            v.z = std::lerp(a.z, b.z, fraction);
        }
}

Motion carry_frame(const Frame& F, uint64_t frame, double ahead, std::vector<MrpMat4>& posed, std::unordered_map<uint32_t, const char*>* reasons = nullptr) {
    Motion delta;
    if (g_mh_cur.ok && g_mh_prev.ok && g_mh_cur.frame == frame && g_mh_prev.frame < frame && frame - g_mh_prev.frame <= 4) {
        const double gap = static_cast<double>(frame - g_mh_prev.frame);
        for (const Frame::MobyXf& x : F.xf) {
            const auto it = g_mh_prev.w.find(mx_key(x));
            if (it == g_mh_prev.w.end()) continue;
            glm::dmat4 we;
            const glm::dmat4 wc(x.W);
            if (const auto* actor = recorded_actor(x.moby)) {
                we = wc;
                we[3] += glm::dvec4(actor->delta, 0) * ahead * wc[3].w;
            } else if (!render_view_extrap_affine(glm::dmat4(it->second.W), wc, gap, ahead, 8.0, 90.0, we)) continue;
            if (std::fabs(glm::determinant(wc)) < 1e-18) continue;
            delta[x.moby] = we * glm::inverse(wc);
            if (reasons) (*reasons)[x.moby] = gap == 1 ? x.hold : "gap";
            if (g_carry_pose && gap == 1 && ahead > 0 && x.pose && x.joint_first + x.joint_count <= posed.size()) {
                // Some scripts leave speed and rate set while the clock is
                // stopped. Wait for a real advance before moving those joints.
                const bool stopped = x.clock == it->second.clock;
                const char* why = extrap_pose::carry(x.pose, it->second.pose, stopped, float(ahead), posed.data() + x.joint_first);
                if (ahead < 1 && (!std::strcmp(why, "key") || !std::strcmp(why, "blend") || !std::strcmp(why, "boundary")))
                    refine_small_motion(x, it->second.pose, float(ahead), posed.data() + x.joint_first);
                if (reasons) (*reasons)[x.moby] = why;
            }
        }
    }
    if (g_carry_pose) follow_links(F, delta, posed);
    return delta;
}

void check_frame(const Frame& f, uint64_t frame) {
    const auto camera = extrap_camera_world();
    check::measure(f, frame, camera);
    check::target = frame + 1;
    check::held = render_view_extrap_begin(frame, 1.0) != kExtrapOk;
    check::camera = extrap_camera_world();
    render_view_extrap_end();
    check::predicted.clear();
    check::joints = f.joints_all;
    std::unordered_map<uint32_t, const char*> reasons;
    const auto delta = check::held ? Motion{} : carry_frame(f, frame, 1.0, check::joints, &reasons);
    for (const auto& x : f.xf) {
        auto it = delta.find(x.moby);
        const auto w = it == delta.end() ? x.W : glm::mat4(it->second * glm::dmat4(x.W));
        const char* reason = check::held ? "camera-hold" : it == delta.end() ? "new/jump" : "body-motion/pose-held";
        if (reasons.count(x.moby)) reason = reasons.at(x.moby);
        if (!check::held && x.owner && !x.pending && it != delta.end())
            reason = !g_carry_pose ? "independent" : x.tip < 0 ? "owner-body" : x.known ? "slot-joint" : "inferred-joint";
        check::predicted[mx_key(x)] = {w, x.joint_first, x.joint_count, x.clip(), x.pending ? 0u : x.owner, reason};
    }
}
// orig: (host) a build's mobys kept as the newest step (prepare_frame)
void extrap_note_build() {
    ++g_mx_build;
    if (!g_frame_extrap) {
        g_mh_prev.ok = g_mh_cur.ok = false;
        return;
    }
    Frame& F = g_frame;
    const uint64_t frame = render_view_extrap_step_frame();
    if (!(g_mh_cur.ok && g_mh_cur.frame == frame)) std::swap(g_mh_prev, g_mh_cur);
    g_mh_cur.ok = F.mode == 0 && !F.menu && !F.title;
    g_mh_cur.frame = frame;
    g_mh_cur.w.clear();
    g_mh_cur.by_address.clear();
    if (g_mh_cur.ok) {
        g_mh_cur.joints = F.joints_all;
        find_links(F);
        for (size_t i = 0; i < F.xf.size(); ++i) {
            const auto& x = F.xf[i];
            g_mh_cur.w[mx_key(x)] = x;
            g_mh_cur.by_address[x.moby] = i;
        }
    }
    if (g_extrap_check && g_mh_cur.ok) check_frame(F, frame);
}

void prepare_frame(const gs::Viewport* vp) {
    if (g_frame.built) return;
    const double t0 = now_ms();
#if defined(__WIIU__)
    if (g_frame.pending) return;
    // (the build proper left for the drawing, which runs beside the game's next update: frame_view makes it at its first reader. Not with the
    // modern lighting - its casters' cache reads the mobys' state - nor with the free hoverboard's guest. RAC1_WIIU_MOBY_PREP_LATE=0: here)
    static const bool late_on = std::getenv("RAC1_WIIU_MOBY_PREP_LATE") == nullptr || std::atoi(std::getenv("RAC1_WIIU_MOBY_PREP_LATE")) != 0;
    const bool late = late_on && g_modern_shadows == 0 && !g_mrp_guest_on.load();
    build_take(late);
    if (late) {
        g_frame.pending = true;
        g_st.prof_build_ms += now_ms() - t0;
        return;
    }
#endif
    build_frame();
    extrap_note_build();
#if defined(__WIIU__)
#if !defined(__WIIU__)  // (the Wii U: the GX2 backend reads the frame at its draw, mrpm::frame_view)
    if (!vk::is_active()) {
        upload_frame();
        if (g_env_check) shader_check(vp);
    }
#endif
#else
    if (!vk::is_active()) {
        upload_frame();
        if (g_env_check) shader_check(vp);
    }
#endif
    ++g_st.frames;
    g_st.prof_build_ms += now_ms() - t0;
}

#if defined(__WIIU__)
// the taken frame's build (prepare_frame), on the thread that draws it
void build_pending() {
    const double t0 = now_ms();
    g_frame.pending = false;
    build_frame();
    extrap_note_build();
    ++g_st.frames;
    g_st.prof_build_ms += now_ms() - t0;
}
#endif
}  // namespace

// orig: (host) see mrp_moby_renderer.h
void extrap_check_report() {
    check::report();
}

void mrp_moby_prepare(const gs::Viewport* vp) {
#if defined(__WIIU__)
    if (!g_frame.active) return;
    MRP_WIIU_ONCE("prepare");
    prepare_frame(vp);
    MRP_WIIU_ONCE("prepared");
#else
    if (g_frame.active) prepare_frame(vp);
#endif
}

// orig: (host) see mrp_moby_renderer.h
bool extrap_shadow_shift(uint32_t moby, glm::vec3& shift) {
    auto it = g_shadow_shift.find(moby);
    if (it == g_shadow_shift.end()) return false;
    shift = it->second;
    return true;
}
void mrp_moby_extrap_apply() {
    g_shadow_shift.clear();
    Frame& F = g_frame;
    if (!F.active || !F.built || F.mode != 0 || F.menu || F.title || F.part_w.size() != F.parts.size() || F.part_own.size() != F.parts.size() ||
        F.part_moby.size() != F.parts.size())
        return;
    if (g_mx_base_build != g_mx_build) {  // (this build's own clips, kept before the first change)
        g_mx_base_build = g_mx_build;
        g_mx_base.resize(F.parts.size());
        for (size_t i = 0; i < F.parts.size(); ++i) std::memcpy(g_mx_base[i].data(), F.parts[i].clip, sizeof F.parts[i].clip);
    }
    uint64_t frame = 0;
    double ahead = 0.0;
    const bool on = render_view_extrap_active(&frame, &ahead);
    if (g_mh_cur.ok && F.joints_all.size()==g_mh_cur.joints.size()) F.joints_all=g_mh_cur.joints;
    if (!on) {
        for (size_t i = 0; i < F.parts.size(); ++i) std::memcpy(F.parts[i].clip, g_mx_base[i].data(), sizeof F.parts[i].clip);
    } else {
        // each moby's motion over the steps before: its first part's world matrix carried forward, the change applied to its parts
        // (a moby new this step, one that jumped - more than 8 units or 90 degrees a step: a teleport, a respawn, a slot reused - stays)
        std::unordered_map<uint32_t, const char*> reasons;
        const auto delta = carry_frame(F, frame, ahead, F.joints_all, g_extrap_check ? &reasons : nullptr);
        if (g_extrap_check && g_mh_cur.ok && F.joints_all.size() == g_mh_cur.joints.size()) {
            auto& pic = check::pictures.emplace_back(check::Picture{frame, int(std::lround(1000 * ahead)), extrap_camera_world(), {}});
            for (const auto& x : F.xf) {
                const auto it = delta.find(x.moby);
                const auto w = it == delta.end() ? x.W : glm::mat4(it->second * glm::dmat4(x.W));
                const char* why = it == delta.end() ? "new/jump" : x.custom ? "custom" : "body";
                if (reasons.count(x.moby)) why = reasons.at(x.moby);
                float pose = 0;
                if (x.joint_count)
                    pose = check::travel(g_mh_cur.joints.data() + x.joint_first, F.joints_all.data() + x.joint_first, x.joint_count);
                pic.objects[mx_key(x)] = {pose, check::distance(x.W, w), why};
            }
        }
        if (g_carry_pose)
            for (const auto& x : F.xf) {
                if (auto it = delta.find(x.moby); it != delta.end()) g_shadow_shift[x.moby] = glm::vec3(origin(it->second * glm::dmat4(x.W)) - origin(x.W));
            }
        const glm::dmat4 vp = glm::dmat4(world_view_proj());
        for (size_t i = 0; i < F.parts.size(); ++i) {
            if (F.part_own[i] != 0) {
                std::memcpy(F.parts[i].clip, g_mx_base[i].data(), sizeof F.parts[i].clip);
                continue;
            }
            glm::dmat4 W(F.part_w[i]);
            if (!delta.empty())
                if (const auto it = delta.find(F.part_moby[i]); it != delta.end()) W = it->second * W;
            const glm::mat4 clip = glm::mat4(vp * W);
            std::memcpy(F.parts[i].clip, glm::value_ptr(clip), sizeof F.parts[i].clip);
        }
    }
    F.uploaded = false;
    if (!vk::is_active()) upload_frame();
}

#ifdef RAC1_HAS_NATIVE_WORLD
namespace {
// orig: (host) RAC1_NATIVE_WORLD=check: the frame's mobys as the engine's renderer takes them (native/world_adapter.h); `panels`: those
// drawn into the interface's pictures in their place
void native_mobys(native_world::Mobys& out, std::vector<native_world::PanelMoby>* panels = nullptr) {
    const Frame& F = g_frame;
    const MrpFrame& f = mrp_scene_draw();
    static native_world::Shine glows[256];  // (of the emissive surfaces' slots; the interface's models are not lit by this lighting)
    // (not mrp_lighting_active(): the sun's maps take the mobys first, while the shadow pass has not said yes yet)
    const bool glow = panels == nullptr && g_modern_shadows != 0 && !g_memis.slot.empty() && mrp_lighting_native_glows(glows);
    out.read_vertices = [](std::vector<native_world::MobyVertex>& to) {
        for (const GpuVertex& g : g_level.verts) {
            native_world::MobyVertex v{};
            const float* ta = &g_frame.normals[2 * (g.normal & 0xff)];
            const float* te = &g_frame.normals[2 * (g.normal >> 8)];
            v.normal[0] = ta[0] * te[0], v.normal[1] = ta[1] * te[0], v.normal[2] = te[1];
            for (int i = 0; i < 3; ++i) v.pos[i] = g.pos[i], v.joint[i] = g.joint[i], v.weight[i] = static_cast<float>(g.weight[i]) / 256.0f;
            v.joints = g.n;
            v.u = static_cast<float>(g.uv[0]) / 4096.0f, v.v = static_cast<float>(g.uv[1]) / 4096.0f;
            std::memcpy(&v.rgba, g.rgba, 4);
            to.push_back(v);
        }
    };
    out.epoch = g_native_epoch << 16 ^ static_cast<uint64_t>(static_cast<uint32_t>(g_level.id)) ^ reinterpret_cast<uintptr_t>(g_level.textures.data()) << 20;
    out.indices = &g_level.indices;
    out.textures = &g_level.textures;
    for (const MrpMat4& j : F.joints_all)
        for (const MrpVec4& r : j.r) out.joints.insert(out.joints.end(), {r.x, r.y, r.z, r.w});
    // (as build_frame goes over them: the texture in force carries on from part to part)
    struct MobyOf {
        uint32_t moby;
        int class_id;
        uint32_t joint_first, joint_count;
        bool deferred, unseen;
    };
    PrimInfo cur;
    cur.word = 1;
    const auto add = [&](const Frame::PartRef& ref, const MobyOf& m, bool first) {
        const PacketGpu& pg = ref.cls->packets[ref.packet];
        if (first) {
            native_world::Moby& o = panels != nullptr ? panels->emplace_back().moby : out.mobys.emplace_back();
            if (panels != nullptr) {
                native_world::PanelMoby& p = panels->back();
                std::memcpy(p.rows, F.parts[ref.part].rows, sizeof p.rows);
                if (const auto view = F.rt_views.find(m.moby); view != F.rt_views.end()) {
                    p.proj = view->second.proj, p.fog_min = view->second.fog_min;
                    std::copy(std::begin(view->second.offset), std::end(view->second.offset), p.offset);
                }
            }
            o.moby = m.moby;
            o.o_class = m.class_id;
            o.model = ref.cls;
            std::memcpy(o.world, glm::value_ptr(F.part_w[ref.part]), sizeof o.world);
            o.joint_first = m.joint_first;
            o.joint_count = m.joint_count;
            std::memcpy(o.light, F.parts[ref.part].light, sizeof o.light);
            std::memcpy(o.sub, F.parts[ref.part].sub, sizeof o.sub);
            for (int i = 0; i < 3; ++i) o.centre[i] = F.part_pos[ref.part][i];
            o.radius = F.part_rad[ref.part];
            o.alpha = ref.alpha;
            o.test = ref.test;
            o.deferred = m.deferred;
            o.unseen = m.unseen;
        }
        for (const Run& run : pg.runs) {
            const PrimInfo& pi = run.prim >= 0 && static_cast<size_t>(run.prim) < pg.prims.size() ? pg.prims[static_cast<size_t>(run.prim)] : cur;
            native_world::MobyRun r;
            if (glow && pi.local >= 0)
                if (const auto s = g_memis.slot.find(emis_key(m.class_id, pi.local)); s != g_memis.slot.end()) r.shine = glows[s->second];
            r.first_index = run.first_index;
            r.count = run.count;
            if ((pi.word & 1) == 0 && pi.bucket >= 0) r.texture = g_level.buckets[static_cast<size_t>(pi.bucket)].textures[pi.layer];
            r.repeat_u = (pi.sampler & 4) != 0;
            r.repeat_v = (pi.sampler & 8) != 0;
            r.linear = (pi.sampler & 1) != 0;
            r.texture_alpha = (pi.word >> 3 & 1) != 0;
            r.tinted = ref.tint;
            r.function = pi.word >> 1 & 3;
            r.levels = (pi.word >> 22 & 3) + 1;
            (panels != nullptr ? panels->back().moby : out.mobys.back()).runs.push_back(r);
        }
        if (pg.last_prim >= 0 && static_cast<size_t>(pg.last_prim) < pg.prims.size()) cur = pg.prims[static_cast<size_t>(pg.last_prim)];
    };
    uint32_t last = ~0u;
    for (const Frame::PartRef& ref : F.refs) {
        const MrpMoby& m = f.mobys[ref.moby];
        if (m.rt != (panels != nullptr) || (panels == nullptr && F.part_own[ref.part] != 0)) continue;
        add(ref, {m.moby, m.class_id, m.joint_first, m.joint_count, m.deferred, false}, std::exchange(last, ref.moby) != ref.moby);
    }
    for (const Frame::Unseen& u : F.unseen) {
        if (panels != nullptr) break;
        cur = u.before;
        for (uint32_t i = 0; i < u.refs; ++i) add(F.unseen_refs[u.first_ref + i], {u.moby, u.class_id, u.joint_first, u.joint_count, false, true}, i == 0);
    }
}
// (the frame's, made once: the sun's maps and the picture both draw with them)
const native_world::Mobys& frame_mobys() {
    static native_world::Mobys mobys;
    static uint64_t at = ~0ull;
    if (std::exchange(at, vk::frame_number()) != vk::frame_number()) {
        mobys = {};
        native_mobys(mobys);
    }
    return mobys;
}
}  // namespace
// orig: (host) see mrp_lighting.cpp (its declaration)
const native_world::Mobys* mrp_moby_native() { return g_frame.active && g_frame.built && g_frame.mode == 0 ? &frame_mobys() : nullptr; }
#endif
// orig: (host) see mrp_moby_renderer.h
void mrp_moby_draw(int win_w, int win_h, const gs::Viewport* vp) {
#if defined(__WIIU__)
    return;  // (the Wii U: mrp_moby_gx2_draw, ports/wiiu/game/mrp_moby_gx2.h)
#endif
    if (!g_frame.active) return;
    prepare_frame(vp);
#ifdef RAC1_HAS_NATIVE_WORLD
    if (native_world::wanted() && vp != nullptr && g_frame.mode == 0) {  // (pictures of their own, the frame as it would be)
        native_world::Mobys mobys;
        native_mobys(mobys);
        gs::Viewport own = *vp;
        own.x = own.y = 0;
        native_world::check_mobys(mobys, vp->w, vp->h, [&] { draw_batches(vp->w, vp->h, &own, true); });
    }
#endif
    const double t0 = now_ms();
    if (vp != nullptr) {  // (the world's viewport: the frame's rectangle in the window)
        if (vk::is_active()) vk::set_viewport(vp->x, vp->y, vp->w, vp->h);
        else glViewport(vp->x, vp->y, vp->w, vp->h);
    }
#ifdef RAC1_HAS_NATIVE_WORLD
    if (native_world::drawing() && vp != nullptr && g_frame.mode == 0 && !g_mrp_moby_keep_scissor && (!mrp_lighting_active() || native_world::lights())) {
        g_native_scene = native_world::draw_mobys(frame_mobys(), vp->x, vp->y, vp->w, vp->h, mrp_lighting_vk_ao_marking());
    }
#endif
    draw_batches(win_w, win_h, vp, true);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    g_native_scene = false;
#endif
    if (g_env_prof) {
        if (g_env_prof_finish) {
            if (vk::is_active()) vk::wait_idle();
            else glFinish();
        }
        g_st.prof_draw_ms += now_ms() - t0;
        if (++g_st.prof_frames >= 120) {
            std::printf("[prof] mrp_mobys ms/frame: build+upload %.3f draw %.3f (%llu draws in %llu GL calls so far)\n", g_st.prof_build_ms / g_st.prof_frames,
                        g_st.prof_draw_ms / g_st.prof_frames, static_cast<unsigned long long>(g_st.draws), static_cast<unsigned long long>(g_st.gl_calls));
            g_st.prof_build_ms = g_st.prof_draw_ms = 0;
            g_st.prof_frames = 0;
        }
    }
}
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)

int g_mrp_moby_target_engine = 0;
#endif

// orig: (host) see mrp_moby_renderer.h
void mrp_moby_draw_target(uint32_t moby, uint64_t xyoffset, uint64_t zbuf, int w, int h) {
#if defined(__WIIU__)
    return;  // (the Wii U: the render targets' mobys not drawn yet)
#endif
    if (!g_frame.active || moby == 0) return;
    prepare_frame(nullptr);
    const auto it = g_frame.rt_views.find(moby);
    if (it == g_frame.rt_views.end()) return;
    RtDraw r;
    r.view = &it->second;
    r.w = static_cast<float>(w);
    r.h = static_cast<float>(h);
    r.xo = static_cast<float>(xyoffset & 0xffff);
    r.yo = static_cast<float>((xyoffset >> 32) & 0xffff);
    // the GS's Z in the target's depth buffer (its own, cleared by the caller): window depth = 1 - Z / 2^bits of ZBUF's format (Z32 / Z24 /
    // Z16), the GEQUAL test as LEQUAL (draw_batches)
    const uint32_t psm = gs::field(zbuf, 24, 4);
    const double bits = psm == 0 ? 32.0 : psm == 1 ? 24.0 : 16.0;
    r.da = 1.0f;
    r.db = static_cast<float>(-1.0 / std::ldexp(1.0, static_cast<int>(bits)));
#ifdef RAC1_HAS_NATIVE_WORLD
    if (g_mrp_moby_target_engine != 0 && vk::is_active()) {
        const native_world::PanelPlace at{r.w, r.h, r.xo / 16.0f, r.yo / 16.0f, r.da, r.db, static_cast<uint32_t>(mrp_chain_gs_reg(0x3d) & 0xffffff), g_mrp_moby_target_engine};
        if (native_world::draw_panel_moby(moby, at, [](native_world::PanelMobys& out) { native_mobys(out.all, &out.mobys); })) return;
    }
#endif
    g_rt_draw = &r;
    draw_batches(w, h, nullptr, false, moby);
    g_rt_draw = nullptr;
}

// orig: (host) see mrp_lighting.h
void mrp_moby_draw_reflect() {
    if (!g_frame.active || !g_frame.built || g_frame.mode != 0) return;
    draw_batches(0, 0, nullptr, false);
}

// orig: (host) see mrp_lighting.h
void mrp_moby_draw_casters(const float* light_vp, const float* sphere, const float* within) {
#if defined(__WIIU__)
    return;  // (the Wii U: no modern lighting)
#endif
    if (!g_frame.active || !g_frame.built) return;
    draw_casters(light_vp, sphere, within);
}

// orig: (host) see mrp_lighting.cpp (its declaration)
int mrp_moby_caster_parts(const float* light_vp, std::vector<float>& out, const float* within) {
    if (!g_frame.active || !g_frame.built || g_frame.mode != 0 || g_frame.part_pos.empty()) return 0;
    const glm::mat4 vp = glm::make_mat4(light_vp);
    const float sx = glm::length(glm::vec3(vp[0][0], vp[1][0], vp[2][0])), sy = glm::length(glm::vec3(vp[0][1], vp[1][1], vp[2][1]));
    int n = 0;
    for (size_t i = 0; i < g_frame.part_pos.size(); ++i) {  // (the parts a caster pass draws)
        if (i < g_frame.part_own.size() && g_frame.part_own[i] != 0) continue;
        const glm::vec3 p = g_frame.part_pos[i];
        if (within != nullptr && glm::length(p - glm::vec3(within[0], within[1], within[2])) > within[3]) continue;
        const glm::vec4 q = vp * glm::vec4(p, 1.0f);
        const float r = i < g_frame.part_rad.size() ? g_frame.part_rad[i] : 4.0f;
        out.insert(out.end(), {q.x - r * sx, q.y - r * sy, q.x + r * sx, q.y + r * sy, p.x, p.y, p.z, r});
        ++n;
    }
    return n;
}

// orig: (host) see mrp_lighting.h
float mrp_moby_nearest_part(const float p[3]) {
    float best = 1e30f;
    if (!g_frame.active || !g_frame.built || g_frame.mode != 0) return best;
    const glm::vec3 c(p[0], p[1], p[2]);
    for (size_t i = 0; i < g_frame.part_pos.size(); ++i)
        if (i >= g_frame.part_own.size() || g_frame.part_own[i] == 0) best = std::min(best, glm::length(g_frame.part_pos[i] - c));
    return best;
}

namespace {
// orig: (host) a pose's joint matrix as a glm matrix (its rows the shader's m[0..3], q = m0 x + m1 y + m2 z + m3: glm's columns)
glm::mat4 joint_mat(const MrpMat4& J) {
    glm::mat4 m(1.0f);
    for (int r = 0; r < 4; ++r) m[r] = glm::vec4(J.r[r].x, J.r[r].y, J.r[r].z, r == 3 ? 1.0f : 0.0f);
    return m;
}
}  // namespace

// orig: (host) see mrp_lighting.h. The pose's matrix of a joint is the skinning's (the pose by the joint's inverse bind matrix,
// class +0x14: a bind-pose point of the model to where the joint carries it), its origin the model's origin carried, not the joint;
// the joint's own frame is that matrix by the bind matrix (the inverse bind's inverse): its origin the joint itself (#102)
bool mrp_moby_draw_frame(uint32_t moby, int joint, float pos[3], float axes[9], int* joints) {
    if (!g_frame.active || !g_frame.built || g_frame.mode != 0) return false;
    for (const Frame::MobyXf& x : g_frame.xf) {
        if (x.moby != moby) continue;
        if (joints != nullptr) *joints = static_cast<int>(x.joint_count);
        glm::mat4 M = x.W;  // (model -> world; a joint: model -> model)
        if (joint >= 0) {
            if (static_cast<uint32_t>(joint) >= x.joint_count || x.joint_first + static_cast<uint32_t>(joint) >= g_frame.joints_all.size()) return false;
            M = x.W * joint_mat(g_frame.joints_all[x.joint_first + static_cast<uint32_t>(joint)]);
            if (x.cg != nullptr && x.cg->asset != nullptr && static_cast<size_t>(joint) < x.cg->asset->inverse_bind.size()) {
                const std::array<float, 16>& ib = x.cg->asset->inverse_bind[static_cast<size_t>(joint)];
                glm::mat4 IB(1.0f);  // (its rows as the pose's; the fourth column holds the bone's own data, not the matrix's)
                for (int r = 0; r < 4; ++r) IB[r] = glm::vec4(ib[4 * r], ib[4 * r + 1], ib[4 * r + 2], r == 3 ? 1.0f : 0.0f);
                if (const float d = glm::determinant(IB); std::isfinite(d) && std::fabs(d) > 1e-12f) M = M * glm::inverse(IB);
            }
        }
        const glm::vec4 o = M[3];
        const float w = o.w != 0.0f ? o.w : 1.0f;
        for (int k = 0; k < 3; ++k) {
            pos[k] = o[k] / w;
            glm::vec3 a(M[k]);
            const float l = glm::length(a);
            a = l > 0.0f ? a / l : glm::vec3(k == 0, k == 1, k == 2);
            for (int c = 0; c < 3; ++c) axes[k * 3 + c] = a[c];
        }
        return std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2]);
    }
    return false;
}

namespace {
// orig: (host) a point's distance from a triangle (the closest point of the triangle, by its region: Ericson's)
float point_triangle_dist(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    const glm::vec3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) return glm::length(p - a);
    const glm::vec3 bp = p - b;
    const float d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) return glm::length(p - b);
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return glm::length(p - (a + ab * (d1 / (d1 - d3))));
    const glm::vec3 cp = p - c;
    const float d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) return glm::length(p - c);
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return glm::length(p - (a + ac * (d2 / (d2 - d6))));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) return glm::length(p - (b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)))));
    const float den = 1.0f / (va + vb + vc);
    return glm::length(p - (a + ab * (vb * den) + ac * (vc * den)));
}

// orig: (host) the drawn moby's surface nearest a world point: its triangles (both LODs) skinned on the CPU as the shader does (a
// vertex's joint matrix, or the blend of two or three by their weights / 256) through its model-to-world matrix; the distance, and
// the heaviest joint of that triangle's vertex nearest the point (-1: no triangles, no pose)
float surface_near(const Frame::MobyXf& x, const glm::vec3& P, int* joint) {
    *joint = -1;
    if (x.cg == nullptr || x.cg->asset == nullptr || x.joint_count == 0 || x.joint_first + x.joint_count > g_frame.joints_all.size()) return 1e30f;
    static std::vector<glm::mat4> J;
    J.resize(x.joint_count);
    for (uint32_t j = 0; j < x.joint_count; ++j) J[j] = x.W * joint_mat(g_frame.joints_all[x.joint_first + j]);
    static std::vector<glm::vec3> wp;
    static std::vector<int> heavy;
    float best = 1e30f;
    const mrp::MobyClass& c = *x.cg->asset;
    for (size_t pi = 0; pi < x.cg->packets.size() && pi < c.packets.size(); ++pi) {
        if (c.packets[pi].lod > 1) continue;
        const PacketGpu& pg = x.cg->packets[pi];
        if (pg.first_vertex + pg.vertex_count > g_level.verts.size()) continue;
        wp.assign(pg.vertex_count, glm::vec3(0.0f));
        heavy.assign(pg.vertex_count, -1);
        for (uint32_t v = 0; v < pg.vertex_count; ++v) {
            const GpuVertex& gv = g_level.verts[pg.first_vertex + v];
            if (gv.n == 0 || gv.n > 3) continue;
            glm::mat4 M(0.0f);
            int hw = -1;
            bool ok = true;
            for (uint8_t k = 0; k < gv.n && ok; ++k) {
                ok = gv.joint[k] < x.joint_count;
                if (!ok) break;
                M += J[gv.joint[k]] * (gv.n == 1 ? 1.0f : static_cast<float>(gv.weight[k]) / 256.0f);
                if (gv.n == 1 || gv.weight[k] > hw) {
                    hw = gv.weight[k];
                    heavy[v] = gv.joint[k];
                }
            }
            const glm::vec4 q = M * glm::vec4(gv.pos[0], gv.pos[1], gv.pos[2], 1.0f);
            if (!ok || !(std::fabs(q.w) > 1e-12f)) {
                heavy[v] = -1;
                continue;
            }
            wp[v] = glm::vec3(q) / q.w;
        }
        for (const Run& r : pg.runs)
            for (uint32_t t = r.first_index; t + 2 < r.first_index + r.count && t + 2 < g_level.indices.size(); t += 3) {
                uint32_t i[3];
                bool ok = true;
                for (int k = 0; k < 3; ++k) {
                    i[k] = g_level.indices[t + static_cast<uint32_t>(k)] - pg.first_vertex;
                    ok = ok && i[k] < pg.vertex_count && heavy[i[k]] >= 0;
                }
                if (!ok) continue;
                const float d = point_triangle_dist(P, wp[i[0]], wp[i[1]], wp[i[2]]);
                if (d >= best) continue;
                best = d;
                int nk = 0;
                for (int k = 1; k < 3; ++k)
                    if (glm::length(wp[i[k]] - P) < glm::length(wp[i[nk]] - P)) nk = k;
                *joint = heavy[i[nk]];
            }
    }
    return best;
}
}  // namespace

// orig: (host) see mrp_lighting.cpp (its declaration)
int mrp_moby_surface_joint(uint32_t moby, const float p[3], float* dist) {
    if (!g_frame.active || !g_frame.built || g_frame.mode != 0) return -1;
    for (const Frame::MobyXf& x : g_frame.xf) {
        if (x.moby != moby) continue;
        int j = -1;
        const float d = surface_near(x, glm::vec3(p[0], p[1], p[2]), &j);
        if (dist != nullptr) *dist = d;
        return j;
    }
    return -1;
}

// orig: (host) see mrp_waves.h
void mrp_moby_drawn_spheres(std::vector<MobySphere>& out) {
    out.clear();
    if (!g_frame.active || !g_frame.built || g_frame.mode != 0) return;
    for (const Frame::MobyXf& x : g_frame.xf) out.push_back({x.moby, x.class_id, {x.centre.x, x.centre.y, x.centre.z}, x.radius});
}

// orig: (host) see mrp_lighting.h. Among the drawn mobys whose parts' bounding spheres hold the point, the one whose skinned surface
// is nearest it, the smallest sphere between equals (#102: the smallest sphere alone took a little moby at Clank's head, class 1204,
// over Clank and Ratchet)
bool mrp_moby_at(const float p[3], uint32_t* moby, int* o_class, float* dist) {
    if (!g_frame.active || !g_frame.built || g_frame.mode != 0) return false;
    const glm::vec3 P(p[0], p[1], p[2]);
    float best = 1e30f, best_surface = 1e30f;
    bool any = false;
    for (const Frame::MobyXf& x : g_frame.xf) {
        const float d = glm::length(P - x.centre);
        if (!(x.radius > 0.0f) || d > x.radius + 0.25f) continue;
        int j = -1;
        const float s = surface_near(x, P, &j);
        if (!(s < best_surface || (s == best_surface && x.radius < best))) continue;
        best_surface = s;
        best = x.radius;
        any = true;
        *moby = x.moby;
        *o_class = x.class_id;
        *dist = glm::length(P - glm::vec3(x.W[3]) / (x.W[3].w != 0.0f ? x.W[3].w : 1.0f));
    }
    return any;
}

// orig: (host) see mrp_lighting.h. Each drawn moby of a class with one of the surfaces is skinned on the CPU as surface_near does
// (both LODs' packets, its texture prims in force along them); on each of that texture's triangles, whichever way it faces (the
// lava on the sides of Drek's broken plateaus too: #136; only their tops were taken before), floor(area / spacing + h) points, h the triangle's own fixed fraction, each at its own fixed
// place (barycentric) on it: the same points frame after frame while the pose moves them
void mrp_moby_surface_points(const std::vector<EmissiveSurface>& surfaces, const float cam[3], float range, float spacing, std::vector<MobySurfacePoint>& out) {
    out.clear();
    if (!g_frame.active || !g_frame.built || g_frame.mode != 0 || !(spacing > 0.0f)) return;
    std::unordered_map<int, uint32_t> want;  // (class -> its local textures' mask)
    for (const EmissiveSurface& e : surfaces)
        if (e.kind == 3 && e.tex >= 0 && e.tex < 32) want[e.o_class] |= 1u << e.tex;
    if (want.empty()) return;
    const glm::vec3 C(cam[0], cam[1], cam[2]);
    auto hash = [](uint32_t x) {
        x ^= x >> 16;
        x *= 0x7feb352du;
        x ^= x >> 15;
        x *= 0x846ca68bu;
        x ^= x >> 16;
        return x;
    };
    auto unit = [](uint32_t h) { return static_cast<float>(h >> 8) * (1.0f / 16777216.0f); };
    static std::vector<glm::mat4> J;
    static std::vector<glm::vec3> wp;
    static std::vector<uint8_t> ok_v;
    for (const Frame::MobyXf& x : g_frame.xf) {
        const auto wi = want.find(x.class_id);
        if (wi == want.end() || glm::length(x.centre - C) > range + x.radius) continue;
        if (x.cg == nullptr || x.cg->asset == nullptr || x.joint_count == 0 || x.joint_first + x.joint_count > g_frame.joints_all.size()) continue;
        J.resize(x.joint_count);
        for (uint32_t j = 0; j < x.joint_count; ++j) J[j] = x.W * joint_mat(g_frame.joints_all[x.joint_first + j]);
        const mrp::MobyClass& c = *x.cg->asset;
        int local = -1;  // (the texture prim in force: a run without one keeps the one before it)
        for (size_t pi = 0; pi < x.cg->packets.size() && pi < c.packets.size(); ++pi) {
            if (c.packets[pi].lod > 1) continue;
            const PacketGpu& pg = x.cg->packets[pi];
            if (pg.first_vertex + pg.vertex_count > g_level.verts.size()) continue;
            const int local_before = local;
            bool wanted = false;
            for (const Run& r : pg.runs) {
                if (r.prim >= 0 && static_cast<size_t>(r.prim) < pg.prims.size()) local = pg.prims[static_cast<size_t>(r.prim)].local;
                wanted = wanted || (local >= 0 && local < 32 && ((wi->second >> local) & 1u) != 0);
            }
            if (!wanted) continue;
            wp.assign(pg.vertex_count, glm::vec3(0.0f));
            ok_v.assign(pg.vertex_count, 0);
            for (uint32_t v = 0; v < pg.vertex_count; ++v) {
                const GpuVertex& gv = g_level.verts[pg.first_vertex + v];
                if (gv.n == 0 || gv.n > 3) continue;
                glm::mat4 M(0.0f);
                bool ok = true;
                for (uint8_t k = 0; k < gv.n && ok; ++k) {
                    ok = gv.joint[k] < x.joint_count;
                    if (ok) M += J[gv.joint[k]] * (gv.n == 1 ? 1.0f : static_cast<float>(gv.weight[k]) / 256.0f);
                }
                const glm::vec4 q = M * glm::vec4(gv.pos[0], gv.pos[1], gv.pos[2], 1.0f);
                if (!ok || !(std::fabs(q.w) > 1e-12f)) continue;
                wp[v] = glm::vec3(q) / q.w;
                ok_v[v] = 1;
            }
            int lc = local_before;  // (the runs again, the prim in force from the packet's start)
            for (const Run& r : pg.runs) {
                if (r.prim >= 0 && static_cast<size_t>(r.prim) < pg.prims.size()) lc = pg.prims[static_cast<size_t>(r.prim)].local;
                if (lc < 0 || lc >= 32 || ((wi->second >> lc) & 1u) == 0) continue;
                for (uint32_t t = r.first_index; t + 2 < r.first_index + r.count && t + 2 < g_level.indices.size(); t += 3) {
                    uint32_t i[3];
                    bool ok = true;
                    for (int k = 0; k < 3; ++k) {
                        i[k] = g_level.indices[t + static_cast<uint32_t>(k)] - pg.first_vertex;
                        ok = ok && i[k] < pg.vertex_count && ok_v[i[k]] != 0;
                    }
                    if (!ok) continue;
                    const glm::vec3 &a = wp[i[0]], &b = wp[i[1]], &cc = wp[i[2]];
                    const glm::vec3 n = glm::cross(b - a, cc - a);
                    const float nl = glm::length(n), area = 0.5f * nl;
                    if (!(area > 1e-4f)) continue;  // (any face: a broken plateau's lava is its sides, #136)
                    const uint32_t tri = static_cast<uint32_t>(pi) << 20 | ((t / 3) & 0xfffffu);
                    const uint32_t h0 = hash(tri * 0x9e3779b9u ^ static_cast<uint32_t>(x.class_id));
                    const int count = std::min(static_cast<int>(area / spacing + unit(h0)), 64);
                    for (int s = 0; s < count; ++s) {
                        float u = unit(hash(h0 + static_cast<uint32_t>(2 * s + 1))), w = unit(hash(h0 + static_cast<uint32_t>(2 * s + 2)));
                        if (u + w > 1.0f) {
                            u = 1.0f - u;
                            w = 1.0f - w;
                        }
                        const glm::vec3 p = a + u * (b - a) + w * (cc - a);
                        MobySurfacePoint mp;
                        mp.key = (1ull << 63) | (static_cast<uint64_t>(x.moby & 0x7fffffffu) << 32) | (static_cast<uint64_t>(hash(tri) ^ static_cast<uint32_t>(s) * 0x85ebca6bu));
                        mp.pos[0] = p.x;
                        mp.pos[1] = p.y;
                        mp.pos[2] = p.z;
                        out.push_back(mp);
                    }
                }
            }
        }
    }
}

// orig: (host) see mrp_lighting.h
std::vector<TextureEntry> mrp_moby_texture_list(int thumb) {
    std::vector<TextureEntry> out;
    const Level& L = g_level;
    if (!L.loaded) return out;
    std::map<int, std::vector<std::pair<int, int>>> users;  // (level texture -> class, local texture)
    auto add = [&](const mrp::MobyClass& c) {
        for (const mrp::Packet& pk : c.packets)
            for (const mrp::TexturePrim& t : pk.textures)
                if (t.texture >= 0 && t.local_texture >= 0) {
                    auto& u = users[t.texture];
                    const std::pair<int, int> e{c.o_class, t.local_texture};
                    if (std::find(u.begin(), u.end(), e) == u.end()) u.push_back(e);
                }
    };
    for (const auto& [cls, a] : L.files)
        if (a != nullptr) add(*a);
    for (const auto& [ptr, cg] : L.by_ptr)
        if (cg != nullptr && cg->asset != nullptr && cg->asset->o_class >= 0) add(*cg->asset);
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    for (size_t i = 0; i < L.level_textures && i < L.textures.size(); ++i) {
        const mrp::Texture& t = L.textures[i];
        if (t.width == 0 || t.height == 0 || t.mips.empty() || t.mips[0].size() < static_cast<size_t>(t.width) * t.height) continue;
        TextureEntry e;
        e.kind = 3;
        e.texture = static_cast<int>(i);
        e.w = static_cast<int>(t.width);
        e.h = static_cast<int>(t.height);
        if (const auto it = users.find(static_cast<int>(i)); it != users.end()) e.users = it->second;
        std::sort(e.users.begin(), e.users.end());
        e.thumb.resize(static_cast<size_t>(thumb) * thumb);
        for (int y = 0; y < thumb; ++y)
            for (int x = 0; x < thumb; ++x) {
                const uint32_t sx = static_cast<uint32_t>(x) * t.width / static_cast<uint32_t>(thumb), sy = static_cast<uint32_t>(y) * t.height / static_cast<uint32_t>(thumb);
                e.thumb[static_cast<size_t>(y) * thumb + x] = t.palette[csm1(t.mips[0][sy * t.width + sx])] | 0xff000000u;
            }
        out.push_back(std::move(e));
    }
    return out;
}

// orig: (host) see mrp_moby_renderer.h
void mrp_moby_diff_program(size_t primitives) { g_prog_marks.push_back(primitives); }

namespace {
// orig: (host) per part the MRP draws, the faithful pass's GS triangles of that program start (the k-th
// start = the scene's k-th part, as mrp_scene's check counts them) against mrp::kick_triangles on the
// chain's slot data (the asset's kick program): count, then each vertex (x / y 1/16 px, STQ, colour)
// orig: (host) the texture levels a faithful triangle may sample (mip_lo .. mip_lo + mip_n), as the GS memory held
// them at its kick, against the asset's (palette[CSM1 index]); a level the frame did not upload (0x199e80's slot 0:
// stale GS memory) is counted, not compared. `prim`: the packet's texture prim in force (-1: carried, not checked)
void check_kick_texture(const gs::Primitive& fp, const PacketGpu& pg, int prim) {
    if (fp.tex == nullptr || prim < 0 || static_cast<size_t>(prim) >= pg.prims.size()) return;
    const PrimInfo& pi = pg.prims[static_cast<size_t>(prim)];
    if (pi.bucket < 0 || pi.game_texture < 0) return;
    {  // the texture registers but the addresses (TEX0's TBP0 / TBW / CBP: the frame's VRAM slots): TEX1, CLAMP, TEX0's PSM / size / TCC / TFX / CPSM / CSM
        ++g_st.reg_tris;
        // (gs_emu keeps the primitive's TEX0 at its lowest level mip_lo: TW / TH of that level)
        constexpr uint64_t tex0_mask = (0x3full << 20) | (0x7ull << 34) | (0xfull << 51) | (0x1full << 56);
        const uint32_t lo = static_cast<uint32_t>(std::max(0, fp.mip_lo));
        const uint32_t tw = gs::field(pi.tex0, 26, 4), th = gs::field(pi.tex0, 30, 4);
        const bool same = fp.st.tex1 == pi.tex1 && fp.st.clamp == pi.clamp && (fp.st.tex0 & tex0_mask) == (pi.tex0 & tex0_mask) &&
                          gs::field(fp.st.tex0, 26, 4) == (tw > lo ? tw - lo : 0) && gs::field(fp.st.tex0, 30, 4) == (th > lo ? th - lo : 0);
        if (!same) {
            ++g_st.reg_differ;
            static int shown_r = 0;
            if (shown_r++ < 8)
                std::printf("[mrp-gs] texture %d: the faithful TEX1 %llx CLAMP %llx TEX0 %016llx / the MRP's TEX1 %llx CLAMP %llx TEX0 %016llx\n", pi.game_texture,
                            static_cast<unsigned long long>(fp.st.tex1), static_cast<unsigned long long>(fp.st.clamp), static_cast<unsigned long long>(fp.st.tex0),
                            static_cast<unsigned long long>(pi.tex1), static_cast<unsigned long long>(pi.clamp), static_cast<unsigned long long>(pi.tex0));
        }
    }
    static std::set<std::tuple<int, int, uint64_t>> seen;
    const uint32_t slot = OV(0x00199e80) + 4 * static_cast<uint32_t>(pi.game_texture);
    const mrp::Texture& tx = g_level.textures[static_cast<size_t>(g_level.buckets[static_cast<size_t>(pi.bucket)].textures[pi.layer])];
    for (int m = -1; m < fp.mip_n && m < 3; ++m) {
        const gs::TexImage* img = m < 0 ? fp.tex.get() : fp.mip_tex[m].get();
        const int l = fp.mip_lo + 1 + m;
        if (img == nullptr) continue;
        if ((l == 0 && lh(slot) == 0) || (l == 1 && lh(slot + 2) == 0)) {
            ++g_st.kick_tex_stale;
            continue;
        }
        if (!seen.insert({pi.game_texture, l, img->id}).second) continue;
        const uint32_t w = std::max(1u, tx.width >> l), h = std::max(1u, tx.height >> l);
        ++g_st.kick_tex;
        ++g_st.kick_tex_level[std::min(l, 3)];
        uint64_t bad = 0;
        if (l >= static_cast<int>(tx.mips.size()) || static_cast<uint32_t>(img->w) != w || static_cast<uint32_t>(img->h) != h || img->px.size() < w * h) bad = w * h;
        else
            for (uint32_t q = 0; q < w * h; ++q) {
                const uint32_t idx = tx.mips[static_cast<size_t>(l)][q];
                if (img->px[q] != tx.palette[((idx & 0x08) != 0) != ((idx & 0x10) != 0) ? idx ^ 0x18u : idx]) ++bad;
            }
        if (bad == 0) continue;
        ++g_st.kick_tex_bad;
        static int shown_t = 0;
        if (shown_t++ >= 8) continue;
        // the same indices through another palette? (each asset index always the same GS colour)
        uint32_t col_of[256];
        bool has[256] = {}, consistent = l < static_cast<int>(tx.mips.size()) && img->px.size() >= w * h;
        for (uint32_t q = 0; consistent && q < w * h; ++q) {
            const uint8_t idx = tx.mips[static_cast<size_t>(l)][q];
            if (!has[idx]) {
                has[idx] = true;
                col_of[idx] = img->px[q];
            } else if (col_of[idx] != img->px[q]) consistent = false;
        }
        std::printf("[mrp-tex] at the kick: texture %d level %d (TEX0 %016llx): %llu of %u texels differ%s\n", pi.game_texture, l,
                    static_cast<unsigned long long>(m < 0 ? fp.st.tex0 : fp.mip_tex0[m]), static_cast<unsigned long long>(bad), w * h,
                    consistent ? " (the same indices through another palette)" : "");
        if (consistent && g_env_debug) {  // which palette: every level / armor texture's against the colours the GS gave each index
            for (size_t o = 0; o < g_level.textures.size(); ++o) {
                const mrp::Texture& ot = g_level.textures[o];
                bool all = true;
                for (uint32_t i = 0; i < 256 && all; ++i)
                    if (has[i]) all = col_of[i] == ot.palette[((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i];
                if (all) std::printf("[mrp-tex]   the GS colours are texture %zu's palette (level textures %zu, armor base %d) armor %d\n", o, g_level.level_textures,
                                     g_level.armor_base, lh(0x0013e056));
            }
        }
    }
}

void compare_gs_triangles(const gs::Gs& gs) {
    const Frame& F = g_frame;
    const MrpFrame& f = mrp_scene();
    if (g_prog_marks.size() != 2 * f.parts.size()) {
        ++g_st.gs_frames_unmatched;
        return;
    }
    ++g_st.gs_frames;
    const auto& prims = gs.primitives();
    const float xo = static_cast<float>(F.env_xyoff & 0xffff), yo = static_cast<float>((F.env_xyoff >> 32) & 0xffff);
    // the texture prim in force along the chain (as build_frame carries it): before a packet's first switch
    const PacketGpu* carry_pg = nullptr;
    int carry_prim = -1;
    const Frame::PartRef* prev = nullptr;
    for (const auto& r : F.refs) {
        if (prev != nullptr) {
            const PacketGpu& ppg = prev->cls->packets[prev->packet];
            if (ppg.last_prim >= 0) {
                carry_pg = &ppg;
                carry_prim = ppg.last_prim;
            }
        }
        prev = &r;
        auto check_tex = [&](const gs::Primitive& fp, int prim) {
            if (prim >= 0) check_kick_texture(fp, r.cls->packets[r.packet], prim);
            else if (carry_pg != nullptr) check_kick_texture(fp, *carry_pg, carry_prim);
        };
        const MrpMoby& m = f.mobys[r.moby];
        const uint32_t pi = m.part_first + (r.packet - m.first_packet);
        const MrpPart& sp = f.parts[pi];
        const mrp::Packet& p = r.cls->asset->packets[r.packet];
        const MrpUnpack* up = nullptr;
        const MrpUnpack* uc = nullptr;
        for (uint32_t u = 0; u < sp.unpack_count; ++u) {
            const MrpUnpack& un = f.unpacks[sp.unpack_first + u];
            if (un.cmd == 0x69 && un.dest == 0) up = &un;
            if (un.cmd == 0x6e && un.dest == 97) uc = &un;
        }
        if (up == nullptr || uc == nullptr) continue;
        std::vector<std::array<int32_t, 3>> pos(p.n_slots);
        std::vector<std::array<int32_t, 4>> rgba(p.n_slots);
        for (uint32_t s = 0; s < p.n_slots && s < up->num; ++s) {
            for (uint32_t l = 0; l < 3; ++l) pos[s][l] = static_cast<int16_t>(lhu(up->data + s * 6 + l * 2));
            for (uint32_t l = 0; l < 4; ++l) rgba[s][l] = lbu(uc->data + s * 4 + l);
        }
        mrp::Vu1Consts k{};
        const PartGpu& P = F.parts[r.part];
        std::memcpy(k.rows, P.rows, sizeof k.rows);
        std::memcpy(k.offset, F.offset, sizeof k.offset);
        k.proj = F.proj;
        k.fog_min = F.fog_min;
        std::vector<mrp::GsTriangle> ref;
        mrp::kick_triangles(p, k, pos, rgba, ref, sp.mscal == 0x00a);
        ++g_st.gs_parts;
        const size_t b = g_prog_marks[2 * pi], e = g_prog_marks[2 * pi + 1];
        for (size_t i = b; i < e; ++i) {  // the GS state the faithful triangles were drawn with against the MRP's
            if (prims[i].type != 3) continue;
            const gs::DrawState& st = prims[i].st;
            ++g_st.state_tris;
            ++g_st.gs_fogcol_tris;
            if ((st.fogcol & 0xffffffull) != (mrp_chain_gs_reg(0x3d) & 0xffffffull)) ++g_st.gs_fogcol_bad;
            // (ALPHA's FIX matters only with C = 2: the frame environment's 0x44 and the moby pass's 0x80 << 32 | 0x44 blend alike)
            const uint64_t amask = gs::field(st.alpha, 4, 2) == 2 ? ~0ull : 0xffull;
            const bool same = (st.prim & 0x7ff) == F.prim && st.test == r.test && (gs::field(st.prim, 6, 1) == 0 || (st.alpha & amask) == (r.alpha & amask));
            if (!same) {
                ++g_st.state_differ;
                static int shown_s = 0;
                if (shown_s++ < 8)
                    std::printf("[mrp-gs] class %d packet %u: the faithful GS state prim %llx test %llx alpha %llx fba %llx / the MRP's prim %llx test %llx alpha %llx\n",
                                r.cls->asset->o_class, r.packet, static_cast<unsigned long long>(st.prim), static_cast<unsigned long long>(st.test),
                                static_cast<unsigned long long>(st.alpha), static_cast<unsigned long long>(st.fba), static_cast<unsigned long long>(F.prim),
                                static_cast<unsigned long long>(r.test), static_cast<unsigned long long>(r.alpha));
            }
        }
        if (sp.mscal == 0x00a) {  // the clipping program: its clipped / culled triangles differ by design; those it
                                  // keeps whole are matched by their screen positions and compared (STQ, colour)
            ++g_st.gs_clip_parts;
            std::map<std::array<int32_t, 6>, const mrp::GsTriangle*> by_xy;
            for (const mrp::GsTriangle& R : ref) {
                std::array<int32_t, 6> key{};
                for (int c = 0; c < 3; ++c) {
                    key[2 * c] = static_cast<int32_t>(std::lround((static_cast<float>(R.v[c].x & 0xffff) - xo) / 16.0f * 4.0f));
                    key[2 * c + 1] = static_cast<int32_t>(std::lround((static_cast<float>(R.v[c].y & 0xffff) - yo) / 16.0f * 4.0f));
                }
                by_xy[key] = &R;
            }
            for (size_t i = b; i < e; ++i) {
                if (prims[i].type != 3) continue;
                ++g_st.clip_tris;
                std::array<int32_t, 6> key{};
                for (int c = 0; c < 3; ++c) {
                    key[2 * c] = static_cast<int32_t>(std::lround(prims[i].v[static_cast<size_t>(c)].x * 4.0f));
                    key[2 * c + 1] = static_cast<int32_t>(std::lround(prims[i].v[static_cast<size_t>(c)].y * 4.0f));
                }
                auto it = by_xy.find(key);
                if (it == by_xy.end()) continue;  // a clipped triangle (or one a sub-pixel off)
                ++g_st.clip_tris_matched;
                for (int c = 0; c < 3; ++c) {
                    ++g_st.gs_fog_verts;
                    if (prims[i].v[static_cast<size_t>(c)].fog != ((it->second->v[c].f >> 4) & 0xffu)) ++g_st.gs_fog_bad;
                }
                check_tex(prims[i], it->second->texture);
                bool same = true;
                for (int c = 0; c < 3; ++c) {
                    const gs::Vertex& v = prims[i].v[static_cast<size_t>(c)];
                    const mrp::GsVertex& w = it->second->v[c];
                    same = same && v.r == w.rgba[0] && v.g == w.rgba[1] && v.b == w.rgba[2] && v.a == w.rgba[3] &&
                           std::fabs(v.q - w.q) <= 1e-4f * std::max(1.0f, std::fabs(w.q));
                }
                if (!same) {
                    ++g_st.clip_tris_differ;
                    static int shown_c = 0;
                    if (shown_c++ < 6) {
                        const gs::Vertex& v = prims[i].v[0];
                        const mrp::GsVertex& w = it->second->v[0];
                        std::printf("[mrp-gs] clipping program, class %d packet %u: kept triangle differs: rgba %u %u %u %u / %d %d %d %d, q %g / %g, prim %llx test %llx\n",
                                    r.cls->asset->o_class, r.packet, v.r, v.g, v.b, v.a, w.rgba[0], w.rgba[1], w.rgba[2], w.rgba[3], static_cast<double>(v.q),
                                    static_cast<double>(w.q), static_cast<unsigned long long>(prims[i].st.prim), static_cast<unsigned long long>(prims[i].st.test));
                    }
                }
            }
            continue;
        }
        size_t n = 0;
        for (size_t i = b; i < e; ++i) n += prims[i].type == 3 ? 1 : 0;
        g_st.gs_tris_ref += ref.size();
        g_st.gs_tris_faithful += n;
        if (n != ref.size()) {
            ++g_st.gs_parts_count_differ;
            continue;
        }
        size_t t = 0;
        bool part_ok = true;
        for (size_t i = b; i < e; ++i) {
            if (prims[i].type != 3) continue;
            const mrp::GsTriangle& R = ref[t++];
            for (int c = 0; c < 3; ++c) {
                ++g_st.gs_fog_verts;
                if (prims[i].v[static_cast<size_t>(c)].fog != ((R.v[c].f >> 4) & 0xffu)) ++g_st.gs_fog_bad;
            }
            bool ok = true;
            for (int c = 0; c < 3; ++c) {
                const gs::Vertex& v = prims[i].v[static_cast<size_t>(c)];
                const mrp::GsVertex& w = R.v[c];
                const float wx = (static_cast<float>(w.x & 0xffff) - xo) / 16.0f, wy = (static_cast<float>(w.y & 0xffff) - yo) / 16.0f;
                auto rel = [](float a, float bb) { return std::fabs(a - bb) <= 1e-4f * std::max(1.0f, std::max(std::fabs(a), std::fabs(bb))); };
                ok = ok && std::fabs(v.x - wx) <= 0.07f && std::fabs(v.y - wy) <= 0.07f && rel(v.s, w.s) && rel(v.t, w.t) && rel(v.q, w.q) && v.r == w.rgba[0] && v.g == w.rgba[1] &&
                     v.b == w.rgba[2] && v.a == w.rgba[3];
            }
            if (!ok) {
                ++g_st.gs_tris_differ;
                part_ok = false;
            }
            check_tex(prims[i], R.texture);
        }
        if (!part_ok) {
            ++g_st.gs_parts_differ;
            static int shown = 0;
            if (shown++ < 10) std::printf("[mrp-gs] class %d packet %u: the faithful GS triangles differ from the kick program's\n", r.cls->asset->o_class, r.packet);
        }
    }
}
}  // namespace

// orig: (host) see mrp_moby_renderer.h
void mrp_moby_diff(int win_w, int win_h, const gs::Viewport* vp, const gs::Gs& gs, float fb_w, float fb_h, uint64_t frame, const gs::DepthMap* depth) {
    if (!g_frame.active) return;
    if (g_env_check) {
        prepare_frame(vp);
        compare_gs_triangles(gs);
    }
    const int vw = vp != nullptr ? vp->w : win_w, vh = vp != nullptr ? vp->h : win_h;
    if (vw <= 0 || vh <= 0) return;
    static GLuint fbo[2] = {}, tex[2] = {}, rbo[2] = {};
    static int fw = 0, fh = 0;
    if (fbo[0] == 0 || fw != vw || fh != vh) {
        for (int i = 0; i < 2; ++i) {
            if (fbo[i] == 0) {
                glGenFramebuffers(1, &fbo[i]);
                glGenTextures(1, &tex[i]);
                rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &tex[i], "MRP mobys: check targets (testing)");
                glGenRenderbuffers(1, &rbo[i]);
                rac1::prof::gl_track_n(rac1::prof::kGlRenderbuffer, 1, &rbo[i], "MRP mobys: check targets (testing)");
            }
            glBindTexture(GL_TEXTURE_2D, tex[i]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, vw, vh, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
            glBindRenderbuffer(GL_RENDERBUFFER, rbo[i]);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, vw, vh);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rbo[i]);
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        fw = vw;
        fh = vh;
    }
    GLint prev_fbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prev_fbo);
    gs::Viewport lv = vp != nullptr ? *vp : gs::Viewport{};
    lv.x = 0;
    lv.y = 0;
    lv.w = vw;
    lv.h = vh;
    for (int i = 0; i < 2; ++i) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
        glViewport(0, 0, vw, vh);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0, 0, 0, 0);
        glClearDepth(1.0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        if (i == 0) gs::draw(gs, vw, vh, fb_w, fb_h, depth, &lv, 1);  // the faithful pass's moby primitives
        else {
            prepare_frame(&lv);
            draw_batches(vw, vh, &lv);
        }
    }
    std::vector<uint8_t> a(static_cast<size_t>(vw) * vh * 4), b(a.size());
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[0]);
    glReadPixels(0, 0, vw, vh, GL_RGBA, GL_UNSIGNED_BYTE, a.data());
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[1]);
    glReadPixels(0, 0, vw, vh, GL_RGBA, GL_UNSIGNED_BYTE, b.data());
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prev_fbo));
    uint64_t na = 0, nb = 0, both = 0, oa = 0, ob = 0, d8 = 0, sum = 0;
    for (size_t k = 0; k < a.size(); k += 4) {
        const bool da = a[k + 3] > 0, db = b[k + 3] > 0;
        na += da;
        nb += db;
        if (da && db) {
            ++both;
            int m = 0;
            for (int c = 0; c < 3; ++c) {
                const int d = std::abs(static_cast<int>(a[k + c]) - static_cast<int>(b[k + c]));
                m = std::max(m, d);
                sum += static_cast<uint64_t>(d);
            }
            if (m > 8) ++d8;
        } else if (da) ++oa;
        else if (db) ++ob;
    }
    ++g_st.diff_frames;
    g_st.px_a += na;
    g_st.px_b += nb;
    g_st.px_both += both;
    g_st.px_only_a += oa;
    g_st.px_only_b += ob;
    g_st.px_diff8 += d8;
    g_st.px_sum_abs += sum;
    if (g_env_debug && std::getenv("RAC1_MRP_DIFF_SHOTS") != nullptr && std::strstr(std::getenv("RAC1_MRP_DIFF_SHOTS"), std::to_string(frame).c_str()) != nullptr) {
        const MrpFrame& f = mrp_scene();
        for (const MrpMoby& m : f.mobys) {  // (testing: where each moby's origin is on the frame)
            const MrpMat4& r = m.part_count > 0 ? f.parts[m.part_first].model_to_view : m.model_to_view;
            const float q = f.proj[1].x / r.r[3].w;
            std::printf("[mrp-moby] frame %llu moby %08x class %d flags %04x parts %u packets %u deferred %d shadow %d mscal %x origin px %.1f %.1f\n",
                        static_cast<unsigned long long>(frame), m.moby, m.class_id, m.flags, m.part_count, m.packet_count, m.deferred ? 1 : 0, m.shadow_mesh ? 1 : 0,
                        m.part_count > 0 ? f.parts[m.part_first].mscal : 0, r.r[3].x * q + f.proj[5].x - 2048.0f + fb_w * 0.5f, r.r[3].y * q + f.proj[5].y - 2048.0f + fb_h * 0.5f);
        }
    }
    uint32_t clip_parts = 0;  // parts the VU's clipping program draws (MSCAL 0xa: the moby crosses the guard band)
    for (const MrpPart& p : mrp_scene().parts) clip_parts += p.mscal == 0x00a ? 1u : 0u;
    std::printf("[mrp-diff] frame %llu: faithful %llu px, mrp %llu px, both %llu (colour diff > 8: %llu, mean abs %.2f), only faithful %llu, only mrp %llu; clipping-program parts %u\n",
                static_cast<unsigned long long>(frame), static_cast<unsigned long long>(na), static_cast<unsigned long long>(nb), static_cast<unsigned long long>(both),
                static_cast<unsigned long long>(d8), both > 0 ? static_cast<double>(sum) / (3.0 * static_cast<double>(both)) : 0.0, static_cast<unsigned long long>(oa),
                static_cast<unsigned long long>(ob), clip_parts);
    if (const char* shots = std::getenv("RAC1_MRP_DIFF_SHOTS")) {  // the two images (and their difference) at the frames listed
        for (const char* q = shots; *q != 0;) {
            char* e;
            const unsigned long fr = std::strtoul(q, &e, 10);
            if (e == q) break;
            if (fr == frame) {
                for (int i = 0; i < 3; ++i) {
                    char fn[64];
                    std::snprintf(fn, sizeof fn, "mrp_diff_%lu_%s.ppm", fr, i == 0 ? "faithful" : i == 1 ? "mrp" : "delta");
                    if (FILE* fp = std::fopen(fn, "wb")) {
                        std::fprintf(fp, "P6\n%d %d\n255\n", vw, vh);
                        for (int y = vh - 1; y >= 0; --y)
                            for (int x = 0; x < vw; ++x) {
                                const size_t o = (static_cast<size_t>(y) * vw + x) * 4;
                                uint8_t px[3];
                                for (int c = 0; c < 3; ++c)
                                    px[c] = i == 0 ? a[o + c] : i == 1 ? b[o + c]
                                                                   : static_cast<uint8_t>(std::min(255, 4 * std::abs(static_cast<int>(a[o + c]) - static_cast<int>(b[o + c]))));
                                if (i == 2 && (a[o + 3] > 0) != (b[o + 3] > 0)) {  // coverage: red only faithful, green only MRP
                                    px[0] = a[o + 3] > 0 ? 255 : 0;
                                    px[1] = b[o + 3] > 0 ? 255 : 0;
                                    px[2] = 0;
                                }
                                std::fwrite(px, 1, 3, fp);
                            }
                        std::fclose(fp);
                    }
                }
            }
            q = *e == ',' ? e + 1 : e;
        }
    }
}

// orig: (host) see mrp_moby_renderer.h
void mrp_moby_report() {
    if (g_st.frames == 0) return;
    const Stats& s = g_st;
    auto u = [](uint64_t v) { return static_cast<unsigned long long>(v); };
    std::printf("[mrp] load: %llu classes, %llu packets, %llu GPU vertices (%llu with STQ x a second Q), %llu triangles; kick ops mixing slots %llu, program-start Q %llu; "
                "matrices unresolved %llu, misaligned %llu, blends of blends %llu; runs on the previous texture %llu\n",
                u(s.classes), u(s.packets), u(s.vertices), u(s.q2_vertices), u(s.triangles), u(s.mixed_ops), u(s.startq_ops), u(s.unresolved_matrix), u(s.misaligned), u(s.nested_blend),
                u(s.prev_texture_runs));
    std::printf("[mrp] textures: prims from the asset %llu, from the class in memory %llu, white %llu, missing %llu, asset / memory texture mismatches %llu, MXL above the mips %llu\n",
                u(s.prims_asset), u(s.prims_memory), u(s.prims_white), u(s.prims_missing), u(s.prims_mismatch), u(s.mxl_over_mips));
    std::printf("[mrp] frames %llu: mobys %llu (without an asset %llu), parts %llu (shadow-mesh parts not drawn %llu, fewer parts than packets %llu), draws %llu in %llu GL calls\n",
                u(s.frames), u(s.mobys), u(s.no_asset_mobys), u(s.parts), u(s.shadow_parts), u(s.part_mismatch), u(s.draws), u(s.gl_calls));
    if (g_env_debug) std::printf("[mrp] world matrix: the rows' origin against the moby's position, max %.6f m\n", s.world_err_max);
    if (s.cc_mobys != 0)
        std::printf("[mrp-class] %llu moby draws checked: %llu whose asset is not the class in EE memory (class id or first packet's vertex data)\n", u(s.cc_mobys), u(s.cc_bad));
    if (g_env_check)
        std::printf("[mrp-check] triangles: %llu packets, %llu differ from kick_triangles; vertex shader: %llu parts, %llu vertices: position exact %llu, within 1 %llu, worse %llu; "
                    "colour exact %llu, within 1 %llu, worse %llu (sub-mesh colour %llu); STQ off %llu; XY exact %llu, within 1/16 px %llu, worse %llu; Z off %llu\n",
                    u(s.tri_check_packets), u(s.tri_check_bad), u(s.chk_parts), u(s.chk_vertices), u(s.chk_pos_exact), u(s.chk_pos_1), u(s.chk_pos_bad), u(s.chk_col_exact),
                    u(s.chk_col_1), u(s.chk_col_bad), u(s.chk_tint), u(s.chk_stq_bad), u(s.chk_xy_exact), u(s.chk_xy_1), u(s.chk_xy_bad), u(s.chk_z_bad));
    if (g_env_check)
        std::printf("[mrp-check] fog byte: %llu vertices (%llu of the clipping program's per-vertex F), %llu differ\n", u(s.chk_fog), u(s.chk_fog_clip), u(s.chk_fog_bad));
    if (g_env_check)
        std::printf("[mrp-check] the reference against the frame's chain (what VU1 gets): %llu slots, positions off by more than 1: %llu, colours off by more than 1: %llu; "
                    "parts without the two UNPACKs %llu\n",
                    u(s.chk_chain_slots), u(s.chk_chain_pos), u(s.chk_chain_col), u(s.chk_chain_missing));
    if (s.gs_frames + s.gs_frames_unmatched > 0)
        std::printf("[mrp-gs] the faithful pass's GS triangles against the kick programs: %llu frames (%llu not matched to the scene), %llu parts (%llu by the clipping program, not "
                    "compared); triangles %llu faithful / %llu kick program; parts with another count %llu, parts with differing triangles %llu (%llu triangles)\n",
                    u(s.gs_frames), u(s.gs_frames_unmatched), u(s.gs_parts), u(s.gs_clip_parts), u(s.gs_tris_faithful), u(s.gs_tris_ref), u(s.gs_parts_count_differ),
                    u(s.gs_parts_differ), u(s.gs_tris_differ));
    if (s.state_tris > 0)
        std::printf("[mrp-gs] the GS state (PRIM, TEST, ALPHA when blending) of %llu faithful triangles: %llu with another than the MRP's; texture registers of %llu: %llu differ\n",
                    u(s.state_tris), u(s.state_differ), u(s.reg_tris), u(s.reg_differ));
    if (s.gs_fogcol_tris > 0)
        std::printf("[mrp-gs] FOGCOL of the faithful GS triangles against the register the MRP reads at its draw: %llu triangles, %llu differ\n", u(s.gs_fogcol_tris), u(s.gs_fogcol_bad));
    if (s.gs_fog_verts > 0)
        std::printf("[mrp-gs] the faithful GS triangles' fog bytes (XYZF2 F) against the kick program's: %llu vertices, %llu differ\n", u(s.gs_fog_verts), u(s.gs_fog_bad));
    if (s.clip_tris > 0)
        std::printf("[mrp-gs] the clipping program's parts: %llu faithful triangles, %llu found among the kick program's by their screen position, %llu of those with "
                    "another colour / Q\n",
                    u(s.clip_tris), u(s.clip_tris_matched), u(s.clip_tris_differ));
    if (s.kick_tex > 0)
        std::printf("[mrp-tex] the asset textures against the images the faithful triangles sampled (GS memory at the kick, each texture / level / image once): %llu "
                    "(levels 0 / 1 / 2 / 3: %llu / %llu / %llu / %llu), differing %llu; levels the frame did not upload (stale GS memory, not compared) %llu\n",
                    u(s.kick_tex), u(s.kick_tex_level[0]), u(s.kick_tex_level[1]), u(s.kick_tex_level[2]), u(s.kick_tex_level[3]), u(s.kick_tex_bad), u(s.kick_tex_stale));
    if (s.diff_frames > 0)
        std::printf("[mrp-diff] %llu frames: faithful %llu px, mrp %llu px, both %llu (colour diff > 8: %llu = %.3f%%, mean abs %.3f), only faithful %llu (%.3f%%), only mrp %llu (%.3f%%)\n",
                    u(s.diff_frames), u(s.px_a), u(s.px_b), u(s.px_both), u(s.px_diff8), s.px_both ? 100.0 * static_cast<double>(s.px_diff8) / static_cast<double>(s.px_both) : 0.0,
                    s.px_both ? static_cast<double>(s.px_sum_abs) / (3.0 * static_cast<double>(s.px_both)) : 0.0, u(s.px_only_a),
                    s.px_a ? 100.0 * static_cast<double>(s.px_only_a) / static_cast<double>(s.px_a) : 0.0, u(s.px_only_b),
                    s.px_b ? 100.0 * static_cast<double>(s.px_only_b) / static_cast<double>(s.px_b) : 0.0);
    std::fflush(stdout);
}

// orig: (host) see mrp_lighting.h
uint32_t mrp_moby_class_local_textures(int o_class) {
    uint32_t bits = 0;
    auto add = [&](const mrp::MobyClass& c) {
        for (const mrp::Packet& p : c.packets)
            for (const mrp::TexturePrim& t : p.textures)
                if (t.local_texture >= 0 && t.local_texture < 32) bits |= 1u << t.local_texture;
    };
    for (const auto& [ptr, cg] : g_level.by_ptr)
        if (cg != nullptr && cg->asset != nullptr && cg->asset->o_class == o_class) add(*cg->asset);
    if (const auto it = g_level.files.find(o_class); bits == 0 && it != g_level.files.end() && it->second != nullptr) add(*it->second);
    return bits;
}

#if defined(__WIIU__)
// ---- the backends' accessors (mrp_moby_backend.inc) ---------------------------------------------------------------------

namespace mrpm {

// orig: (host) see mrp_moby_backend.inc
bool frame_view(FrameView& out) {
    if (g_frame.active && g_frame.pending) build_pending();
    const Frame& F = g_frame;
    if (!F.active || !F.built) return false;
    out.serial = g_st.frames;
    out.mode = F.mode;
    out.menu = F.menu;
    out.title_menu = F.title_menu;
    out.parts = &F.parts;
    out.cmds = &F.cmds;
    out.draws = &F.draws;
    out.batches = &F.batches;
    out.joints = F.joints_src;
    out.normals = F.normals;
    out.proj = F.proj;
    std::memcpy(out.offset, F.offset, sizeof out.offset);
    out.fog_min = F.fog_min;
    out.env_xyoff = F.env_xyoff;
#if defined(__WIIU__)
    out.ctx = F.ctx_ok && F.ctx.size() == F.draws.size() ? &F.ctx : nullptr;
    out.mobys = &F.mobys;
    out.blocks = &F.blocks;
#endif
    return true;
}

#if defined(__WIIU__)
// orig: (host) see mrp_moby_backend.inc (the scene taken stays until the next take: the same frame, with a new number)
void frame_by_draws(FrameView& out) {
    Frame& F = g_frame;
    if (!F.active || !F.built || F.mobys.empty()) return;
    F.by_draws = true;
    build_frame();
    F.by_draws = false;
    ++g_st.frames;
    static uint64_t told = 0;
    if (told++ < 4 || told % 600 == 0) std::printf("[mrp] a frame of the mobys built again by its draw commands (%llu so far)\n", static_cast<unsigned long long>(told));
    (void)frame_view(out);
}

// orig: (host) see mrp_moby_backend.inc
bool mobys_ctx_on() {
    static const bool on = std::getenv("RAC1_WIIU_MOBY_CTX") != nullptr && std::atoi(std::getenv("RAC1_WIIU_MOBY_CTX")) != 0;
    return on;
}

// orig: (host) see mrp_moby_backend.inc
bool frame_rt_view(uint32_t moby, float& proj, float offset[4], float& fog_min) {
    const auto it = g_frame.rt_views.find(moby);
    if (!g_frame.active || !g_frame.built || it == g_frame.rt_views.end()) return false;
    proj = it->second.proj;
    std::memcpy(offset, it->second.offset, sizeof it->second.offset);
    fog_min = it->second.fog_min;
    return true;
}
#endif

// orig: (host) see mrp_moby_backend.inc
bool level_view(LevelView& out) {
    const Level& L = g_level;
    if (!L.loaded) return false;
    out.id = L.id;
    out.loads = g_level_loads;
#if defined(__WIIU__)
    out.table_hash = L.emptied;  // (RAC1_WIIU_MOBY_AHEAD: another table does not empty the arrays)
    out.room_verts = L.verts.capacity();
    out.room_indices = L.indices.capacity();
#else
    out.table_hash = L.table_hash;
#endif
    out.verts = &L.verts;
    out.indices = &L.indices;
    out.buckets = L.buckets.size();
#if defined(__WIIU__)
    out.ctx_verts = &L.ctx_verts;
    out.ctx_indices = &L.ctx_indices;
    out.ctx_mats = &L.ctx_mats;
    out.ctx_meshes = &L.ctx_meshes;
    out.ctx_q2s = &L.ctx_q2s;
    out.ctx_steps = &L.ctx_steps;
    out.ctx_looks = &L.ctx_looks;
#endif
    return true;
}

// orig: (host) see mrp_moby_backend.inc
#if defined(__WIIU__)
pack::Image packed(size_t bucket) { return g_level.buckets[bucket].packed; }
#endif
BucketInfo bucket_info(size_t bucket) {
    BucketInfo r;
    if (bucket >= g_level.buckets.size()) return r;
    const Bucket& b = g_level.buckets[bucket];
    r.w = b.w;
    r.h = b.h;
    r.levels = b.levels;
    r.layers = static_cast<uint32_t>(b.textures.size());
    return r;
}

// orig: (host) see mrp_moby_backend.inc
void bucket_texels(size_t bucket, uint32_t layer, uint32_t level, std::vector<uint32_t>& px) {
    px.clear();
    if (bucket >= g_level.buckets.size() || layer >= g_level.buckets[bucket].textures.size()) return;
    rac1::bucket_texels(g_level, g_level.buckets[bucket], layer, level, px);
}

#if defined(__WIIU__)
// orig: (host) see mrp_moby_backend.inc
void bucket_lost(size_t bucket) {
    std::erase_if(g_level.skin_tex, [bucket](const auto& e) { return e.second.first == static_cast<int>(bucket); });
}
#endif

}  // namespace mrpm

#if defined(__WIIU__)
// orig: (host) see mrp_moby_renderer.h (the Wii U: no ray tracing)
bool mrp_moby_rt_frame(MrpMobyRtFrame&) { return false; }
#else
// orig: (host) see mrp_moby_renderer.h
bool mrp_moby_rt_frame(MrpMobyRtFrame& out) {
    Frame& F = g_frame;
    out.runs.clear();
    out.run_bucket.clear();
    out.part_world.clear();
    out.part_moby.clear();
    out.part_pose.clear();
    out.buckets.clear();
    if (!vk::is_active() || !F.active || !F.built || F.mode != 0 || F.menu || F.title || F.parts.empty() || F.part_w.size() != F.parts.size()) return false;
    if (!frame_uploaded()) upload_frame();
    const Level& L = g_level;
    if (L.vk_vbo.buffer == VK_NULL_HANDLE || L.vk_ibo.buffer == VK_NULL_HANDLE) return false;
    auto buf = [](VkBuffer b, VkDeviceSize off, size_t bytes) {
        return MrpMobyRtBuf{reinterpret_cast<uint64_t>(b), static_cast<uint64_t>(off), static_cast<uint64_t>(std::max<size_t>(bytes, 16))};
    };
    out.verts = buf(L.vk_vbo.buffer, 0, L.verts.size() * sizeof(GpuVertex));
    out.indices = buf(L.vk_ibo.buffer, 0, L.indices.size() * sizeof(uint32_t));
    out.joints = buf(g_vk_moby.joints_alloc.buffer, g_vk_moby.joints_alloc.offset, F.joints_all.size() * sizeof(MrpMat4));
    out.parts = buf(g_vk_moby.parts_alloc.buffer, g_vk_moby.parts_alloc.offset, F.parts.size() * sizeof(PartGpu));
    out.cmds = buf(g_vk_moby.cmds_alloc.buffer, g_vk_moby.cmds_alloc.offset, F.cmds.size() * 4);
    out.normals = buf(g_vk_moby.normals_alloc.buffer, g_vk_moby.normals_alloc.offset, sizeof(F.normals));
    for (const Batch& b : F.batches) {
        if (b.key.rt != 0 || b.key.own_view) continue;
        // (blended other than Cs As + Cd (1 - As) or Cs alone - additive glows, ...: left out; the usual blend's see-through texels the
        // trace leaves out as the world's alpha test does, sm_rt_surface)
        const uint32_t al = static_cast<uint32_t>(b.key.alpha & 0xffu);
        const uint32_t ba = al & 3u, bb = (al >> 2) & 3u, bc = (al >> 4) & 3u, bd = (al >> 6) & 3u;
        const bool abe = ((b.key.prim >> 6) & 1u) != 0;
        if (abe && !(ba == 0 && bb == 1 && bc == 0 && bd == 1) && !(ba == 0 && bb == 2 && bd == 2)) continue;
        for (uint32_t d = b.first; d < b.first + b.count && d < F.draws.size(); ++d) {
            const DrawCmd& dc = F.draws[d];
            const uint32_t ci = dc.base_instance;
            if (dc.count < 3 || 4 * ci + 3 >= F.cmds.size()) continue;
            const uint32_t part = F.cmds[4 * ci];
            if (part >= F.parts.size() || F.part_own[part] != 0) continue;
            out.runs.insert(out.runs.end(), {dc.first_index, dc.count, ci, part});
            out.run_bucket.push_back((F.cmds[4 * ci + 1] & 1u) != 0 ? -1 : b.key.bucket);
        }
    }
    out.part_world.resize(F.part_w.size() * 16);
    for (size_t p = 0; p < F.part_w.size(); ++p) std::memcpy(&out.part_world[p * 16], glm::value_ptr(F.part_w[p]), 16 * sizeof(float));
    out.part_moby = F.part_moby;
    out.part_pose.resize(F.parts.size());
    for (size_t p = 0; p < F.parts.size(); ++p) {  // (FNV-1a over the world matrix and the joints the part is skinned with)
        uint64_t h = 1469598103934665603ull;
        auto mix = [&h](const void* d, size_t n) {
            const auto* b = static_cast<const uint8_t*>(d);
            for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
        };
        mix(glm::value_ptr(F.part_w[p]), 16 * sizeof(float));
        const int32_t jf = F.parts[p].info[0], jn = F.parts[p].info[1];
        if (jf >= 0 && jn > 0 && static_cast<size_t>(jf) + static_cast<size_t>(jn) <= F.joints_all.size())
            mix(&F.joints_all[static_cast<size_t>(jf)], static_cast<size_t>(jn) * sizeof(MrpMat4));
        out.part_pose[p] = h;
    }
    for (const Bucket& b : L.buckets) out.buckets.push_back(reinterpret_cast<uint64_t>(b.vk_tex.view != VK_NULL_HANDLE ? b.vk_tex.view : vk::white_texture_array().view));
    return !out.runs.empty();
}
#endif
#else
// orig: (host) see mrp_moby_renderer.h
bool mrp_moby_rt_frame(MrpMobyRtFrame& out) {
    Frame& F = g_frame;
    out.runs.clear();
    out.run_bucket.clear();
    out.part_world.clear();
    out.part_moby.clear();
    out.part_pose.clear();
    out.buckets.clear();
    if (!vk::is_active() || !F.active || !F.built || F.mode != 0 || F.menu || F.title || F.parts.empty() || F.part_w.size() != F.parts.size()) return false;
    if (!frame_uploaded()) upload_frame();
    const Level& L = g_level;
    if (L.vk_vbo.buffer == VK_NULL_HANDLE || L.vk_ibo.buffer == VK_NULL_HANDLE) return false;
    auto buf = [](VkBuffer b, VkDeviceSize off, size_t bytes) {
        return MrpMobyRtBuf{reinterpret_cast<uint64_t>(b), static_cast<uint64_t>(off), static_cast<uint64_t>(std::max<size_t>(bytes, 16))};
    };
    out.verts = buf(L.vk_vbo.buffer, 0, L.verts.size() * sizeof(GpuVertex));
    out.indices = buf(L.vk_ibo.buffer, 0, L.indices.size() * sizeof(uint32_t));
    out.joints = buf(g_vk_moby.joints_alloc.buffer, g_vk_moby.joints_alloc.offset, F.joints_all.size() * sizeof(MrpMat4));
    out.parts = buf(g_vk_moby.parts_alloc.buffer, g_vk_moby.parts_alloc.offset, F.parts.size() * sizeof(PartGpu));
    out.cmds = buf(g_vk_moby.cmds_alloc.buffer, g_vk_moby.cmds_alloc.offset, F.cmds.size() * 4);
    out.normals = buf(g_vk_moby.normals_alloc.buffer, g_vk_moby.normals_alloc.offset, sizeof(F.normals));
    for (const Batch& b : F.batches) {
        if (b.key.rt != 0 || b.key.own_view) continue;
        // (blended other than Cs As + Cd (1 - As) or Cs alone - additive glows, ...: left out; the usual blend's see-through texels the
        // trace leaves out as the world's alpha test does, sm_rt_surface)
        const uint32_t al = static_cast<uint32_t>(b.key.alpha & 0xffu);
        const uint32_t ba = al & 3u, bb = (al >> 2) & 3u, bc = (al >> 4) & 3u, bd = (al >> 6) & 3u;
        const bool abe = ((b.key.prim >> 6) & 1u) != 0;
        if (abe && !(ba == 0 && bb == 1 && bc == 0 && bd == 1) && !(ba == 0 && bb == 2 && bd == 2)) continue;
        for (uint32_t d = b.first; d < b.first + b.count && d < F.draws.size(); ++d) {
            const DrawCmd& dc = F.draws[d];
            const uint32_t ci = dc.base_instance;
            if (dc.count < 3 || 4 * ci + 3 >= F.cmds.size()) continue;
            const uint32_t part = F.cmds[4 * ci];
            if (part >= F.parts.size() || F.part_own[part] != 0) continue;
            out.runs.insert(out.runs.end(), {dc.first_index, dc.count, ci, part});
            out.run_bucket.push_back((F.cmds[4 * ci + 1] & 1u) != 0 ? -1 : b.key.bucket);
        }
    }
    out.part_world.resize(F.part_w.size() * 16);
    for (size_t p = 0; p < F.part_w.size(); ++p) std::memcpy(&out.part_world[p * 16], glm::value_ptr(F.part_w[p]), 16 * sizeof(float));
    out.part_moby = F.part_moby;
    out.part_pose.resize(F.parts.size());
    for (size_t p = 0; p < F.parts.size(); ++p) {  // (FNV-1a over the world matrix and the joints the part is skinned with)
        uint64_t h = 1469598103934665603ull;
        auto mix = [&h](const void* d, size_t n) {
            const auto* b = static_cast<const uint8_t*>(d);
            for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
        };
        mix(glm::value_ptr(F.part_w[p]), 16 * sizeof(float));
        const int32_t jf = F.parts[p].info[0], jn = F.parts[p].info[1];
        if (jf >= 0 && jn > 0 && static_cast<size_t>(jf) + static_cast<size_t>(jn) <= F.joints_all.size())
            mix(&F.joints_all[static_cast<size_t>(jf)], static_cast<size_t>(jn) * sizeof(MrpMat4));
        out.part_pose[p] = h;
    }
    for (const Bucket& b : L.buckets) out.buckets.push_back(reinterpret_cast<uint64_t>(b.vk_tex.view != VK_NULL_HANDLE ? b.vk_tex.view : vk::white_texture_array().view));
    return !out.runs.empty();
}
#endif

}  // namespace rac1
