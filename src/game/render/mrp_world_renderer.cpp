// orig: (host) The MRP world renderer (see mrp_world_renderer.h).
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_split.h>
#endif
#include <game/render/mrp_world_renderer.h>
#include <game/render/frame_extrap.inc>
#include <game/render/texture_mods.h>
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_pack.h>
#endif
#include <io/asset_paths.h>
#if defined(__WIIU__)
#include <game/render/vec_room.h>
#include <game/render/gl_draws.h>
#include <game/render/mrp_chain.h>
#include "mrp_world_backend.inc"
#include "mrp_world_sky.inc"
#include "mrp_world_wiiu.inc"
#else
#include <game/render/gl_draws.h>
#include <game/render/mrp_chain.h>
#endif

#include <formats/host_meshes.h>
#include <game/enhance/section_world.h>
#include <formats/moby_mrp.h>
#include <formats/world_mrp.h>
#include <game/boot/front_end.h>
#include <game/ovl/level_change.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/ovl_reloc.h>
#if defined(__WIIU__)
#include <game/ovl/vu0_regs.h>
#endif
#include <game/ovl/world_vu1.h>
#include <game/render/mrp_lighting.h>
#include <game/render/mrp_lod.h>
#include <game/render/mrp_moby_renderer.h>
#include <game/render/mrp_reflect.h>
#include <game/render/mrp_rt.h>
#include <game/render/mrp_tfrag_gpu.h>
#include <game/render/mrp_world_assets.h>
#include <game/render/mrp_world_check.h>
#include <game/render/mrp_world_scene.h>
#ifdef RAC1_HAS_NATIVE_WORLD
#if defined(__WIIU__)
#include <game/ovl/drawn_view.h>
#endif
#include <native/world_adapter.h>
#endif
#include <game/render/mrp_world_static.h>
#include <game/render/render_toggles.h>
#include <game/render/render_view.h>
#if defined(__WIIU__)
#include <platform/core_timeline.h>
#include <platform/pinned_thread.h>
#include <host/level_slots.h>
#include <profiler/host_profiler.h>
#include <runtime/kernel/load_prof.h>
#else
#include <host/level_slots.h>
#include <profiler/host_profiler.h>
#endif
#include <profiler/perf_switch.h>
#include <rac/look/light_glsl.h>  // (the normal between the vertices, px_world)
#include "mrp_materials_glsl.inc"  // (RAC1_NATURE_VS: the grass shells)
#include <runtime/gs/gs_draw.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/kernel/ee_memory.h>
#if defined(__WIIU__)
#include <runtime/vu/vu0.h>
#endif
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_shaders.h>

#include <glad/glad.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <map>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>
#if defined(__WIIU__)
#include <coreinit/core.h>
#include <coreinit/thread.h>
#endif

namespace rac1 {
#if defined(__WIIU__)
void wiiu_let_go(std::shared_ptr<void> what);  // (ports/wiiu/game/wiiu_ahead.cpp)
#endif

int g_mrp_world_projection = 0;
int g_mrp_world_mip = 0;
int g_mrp_world_fog = 1;

namespace {

using namespace mrpw;

const bool g_env_check = std::getenv("RAC1_WORLD_MRP_CHECK") != nullptr;
const bool g_env_diff = std::getenv("RAC1_WORLD_MRP_DIFF") != nullptr;
const bool g_env_prof = std::getenv("RAC1_FRAME_PROF") != nullptr;
// (RAC1_FRAME_PROF=2, no glFinish inside the stages: the host times them with GPU queries)
const bool g_env_prof_finish = g_env_prof && std::atoi(std::getenv("RAC1_FRAME_PROF")) <= 1;
const bool g_env_debug = std::getenv("RAC1_WORLD_MRP_DEBUG") != nullptr;

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string asset_root() {
    const char* r = std::getenv("RAC1_MRPW_DIR");
    return r != nullptr ? r : io::asset_path("generated/mrp/world");
#if defined(__WIIU__)
}

// a doubleword of a VU1 memory image (host-order 32-bit words, as vif1_command writes them): its low word first on any host
uint64_t img_r64(const uint8_t* p) {
    uint32_t w[2];
    std::memcpy(w, p, 8);
    return (static_cast<uint64_t>(w[1]) << 32) | w[0];
#endif
}

// the assets' level: the level 0x15ed84 names, or the boot module's title level while the boot runs (the title loop
// sets 0x15ed84 to 0, its scene is its own level)
// (while the loading screen shows, its own scene: the flight's assets)
// (a level mod's level, src/host/level_slots.h: its host slot, 19..)
// (a session's section of a game level's world, src/game/enhance/section_world.h: that level's while it is the current section)
int world_level_id() {
    if (level_exit_loading_screen()) return kFlightLevel;
    if (boot_active()) return kTitleLevel;
    const int w = world_renderer_level_get();
    return w >= 0 ? w : level_slot();
}

// orig: (host) the folder of level `id`'s level folders, and the level whose folder it is: a level mod's slot's, its build's
// (rac1-native --setup --level-mods writes it: <build>/mrp/world/level<base>), else asset_root() and `id`
std::string world_root(int id, int& dir_level) {
    dir_level = id;
    if (level_slot_base(id) >= 0) {  // (a level mod's slot)
        dir_level = std::max(level_slot_base(id), 0);
        return level_slot_build_dir(id) + "/mrp/world";
    }
    return asset_root();
}

// ---- level state -------------------------------------------------------------------------------

struct Bucket {
    uint32_t w = 0, h = 0, levels = 0;
    GLuint tex = 0;
    vk::GpuImage vk_tex{};
    std::vector<std::pair<int, int>> textures;  // (table, index) per layer
#if defined(__WIIU__)
    std::vector<uint32_t> texels;  // a bucket a frame's build made (the sky's): its one level's texels, for the GX2 backend (mrpwb::built_bucket)
    std::vector<std::vector<uint32_t>> below;  // (its levels under that one: a GIF stream's texture, vram_texture)
#endif
};
struct TexRef {
    int bucket = -1;
    uint32_t layer = 0, mips = 1;
    bool opaque = false;  // (host) every texel of the levels it is sampled at (0 .. mips - 1) has an alpha >= 0x80 (RAC1_PERF_OPAQUE)
};
#if defined(__WIIU__)
// the GPU path's template vertex, the frame's instances, draw commands and batches: mrp_world_backend.inc (the backends' boundary)
using mrpwb::Batch;
using mrpwb::DrawCmd;
using mrpwb::InstGpu;
using mrpwb::Key;
using mrpwb::P2Run;
using mrpwb::RKey;
using mrpwb::TVert;
#else
// The GPU path's static data of a tie / shrub packet (its kick program evaluated once, by the GS's rules): one GPU vertex per
// kicked vertex (its sources), the triangles as runs of one texture slot and PRIM.
struct TVert {
    int16_t pos[4];    // the position (tie fat: the base), flags (1: a tie fat vertex)
    int16_t delta[4];  // tie fat: the delta the morph factor scales
    int16_t uv[4];     // s, t, q (shrub h), x 4096
    uint8_t col[4];    // the colour indices (tie fat: c0, c1, c2)
};
static_assert(sizeof(TVert) == 28);
#endif
struct TplRun {
    uint32_t first = 0, count = 0;  // indices, relative to the template's
    int slot = -1;                  // the texture slot / prim in force (-1: the GS's before the packet)
    uint64_t prim = 0;
};
struct Tpl {
    uint32_t first_vertex = 0, first_index = 0;
    std::vector<TplRun> runs;
    int last_slot = -1;  // the packet's last texture switch
    uint64_t last_prim = 0;
    bool has_prim = false;
    float bmin[3] = {0.0f, 0.0f, 0.0f}, bmax[3] = {-1.0f, -1.0f, -1.0f};  // its vertices' box (a tie fat's base and base + delta; empty: min > max)
};

struct Level {
    int id = -1;
    size_t sky_pack_remaining = SIZE_MAX;
    bool loaded = false, tried = false;
    std::unique_ptr<World> world;
    std::unique_ptr<WorldIndex> idx;
    std::vector<mrp::Texture> tex[3];  // tfrag, tie, shrub
#if defined(__WIIU__)
    pack::Level replacements;
    std::map<int, pack::Image> pack_sky;
    std::vector<std::shared_ptr<const texture_mods::Image>> rep[3];  // (the mods' replacements of tex, texture_mods.h; none: nullptr)
#endif
    std::vector<mrp::Texture> host_tex;  // (a session's world section: the session's host mesh textures added after the tie ones)
    size_t host_first_tie = 0;           // (and its first tie class of the session's, whose textures load_textures moves past the level's)
    std::vector<TexRef> ref[3];
    std::vector<Bucket> buckets;
    GLuint vao = 0, vbo = 0, ibo = 0;
    bool reset_walker = true;
    // the GPU path
    std::unordered_map<const void*, Tpl> tpl;  // TiePacket / ShrubPacket -> its template
    std::vector<TVert> tverts;
    std::vector<uint32_t> tidx;
    GLuint tvao = 0, tvbo = 0, tibo = 0;
    vk::GpuBuffer vk_tvbo{}, vk_tibo{};
    // the sky's textures: decoded from the sky asset's data in EE memory at their first use (the image / palette the
    // texture uploads of the sky's chain send), each a bucket of its own; by (image, palette, TEX0's format and size fields)
    std::map<std::tuple<uint32_t, uint32_t, uint64_t>, TexRef> sky_tex;
    // the world GIF streams' textures (the shrub billboards: the level's GS RAM block gs_ram_upload 0x240498 put in GS
    // memory at the level load), decoded from the GS's local memory (gs_memory.h) at their first use; by (TEX0 but TCC / TFX, MIPTBP1, mips)
    std::map<std::tuple<uint64_t, uint64_t, uint32_t>, TexRef> vram_tex;
};
Level g_level;
#if defined(__WIIU__)
uint64_t g_level_loads = 0;  // (a new number for each level loaded: mrpwb::LevelView::loads)
#endif
// (stage 2) the level's classes as the passes find them, the frame's host-made ties / shrubs, the check switch
StaticLevel g_slevel;
// the level's tfrags for the GPU path (mrp_tfrag_gpu.h), their resident lit colours, the VAO over the vertices / indices the
// compute program writes; RAC1_MRPW_TFRAG_VERIFY=1: the GPU's vertices / triangles read back and compared with the CPU reference's
TfragLevel g_tlevel;
TfragColours g_tcols;
#if defined(__WIIU__)
// ((2026-10-30) the tfrags' programs in a vertex shader, mrp_tfrag_gpu_vs.inc: the level's tables - the Wii U's RAC1_WIIU_TFRAG_VS, the
// PC's check RAC1_MRPW_TFRAG_VS_CHECK)
TfragVsLevel g_tvs;
#ifdef RAC1_HAS_NATIVE_WORLD
// ((2026-12-30) what the game's own scene of a level is built from - the tfrags' images and plans, the vertex shader's tables, the ties' and shrubs'
// templates - takes 1.2-1.7 s of its arrival with the picture still, and nothing asks for it where the engine draws the world (Frame::lean): left
// for the first frame that is not lean. RAC1_NATIVE_TABLES=1: made at the load, as before)
bool g_tables_due = false;
bool tables_can_wait(int id);
void tables_make();
#endif
// (the tfrags' lit colours changed since the vertex shader's last send: wiiu_prep_tail keeps them for it, the backend takes them)
bool g_tvs_cols_all = true;
std::vector<std::pair<uint32_t, uint32_t>> g_tvs_cols_dirty;
// (testing, the PC: RAC1_MRPW_TFRAG_VS_CHECK=1 - with RAC1_MRPW_TFRAG_CPU=1 - the shader's C++ twin against the CPU route, every frame)
bool tfrag_vs_check_on() {
    static const bool on = std::getenv("RAC1_MRPW_TFRAG_VS_CHECK") != nullptr && std::atoi(std::getenv("RAC1_MRPW_TFRAG_VS_CHECK")) != 0;
    return on;
}
// ((2026-10-31) RAC1_WIIU_TFRAG_IDX, on by default: the vertex shader's tfrags drawn indexed - each sent vertex evaluated once and
// shared by the strip's triangles through the post-transform cache, form 3's triangles with ADC as their corners -; =0 one invocation
// per triangle corner as before. The PC's check (RAC1_MRPW_TFRAG_VS_CHECK) follows the same switch)
bool tfrag_vs_indexed() {
    static const bool on = std::getenv("RAC1_WIIU_TFRAG_IDX") == nullptr || std::atoi(std::getenv("RAC1_WIIU_TFRAG_IDX")) != 0;
    return on;
}
// the tables wanted: the Wii U's RAC1_WIIU_TFRAG_VS (on by default; drawn only with its shaders loaded), the PC's check
bool tfrag_vs_wanted() {
#if defined(__WIIU__)
    static const bool on = std::getenv("RAC1_WIIU_TFRAG_VS") == nullptr || std::atoi(std::getenv("RAC1_WIIU_TFRAG_VS")) != 0;
    return on;
#else
    return tfrag_vs_check_on();
#endif
}
#endif
uint64_t g_tcols_resets = 0;  // (g_tcols made anew: a level's arrival; its counters start again)
GLuint g_tfrag_vao = 0;
// The GPU path's draws find their command (cmds[2 x i]) by an instanced vertex attribute (location 8, divisor 1) over the
// integers 0, 1, 2..: a draw's base instance offsets it, as the core profile does for every instanced attribute (the hardware's own
// instance start). Not gl_BaseInstance, a value the driver supplies itself: on an Intel UHD 620 under Windows the ties, shrubs and mobys
// were drawn now and then with other draws' records (the world in pieces, issue #113), as a wrong gl_BaseInstance draws them. The
// same values, the same picture elsewhere. The buffer is shared by the levels' VAOs, grown as needed. (Vulkan: gl_InstanceIndex.)
GLuint g_draw_ids = 0;
size_t g_draw_ids_n = 0;
// orig: (host) the draw indices' buffer holding at least `n` (bound to GL_ARRAY_BUFFER after)
void draw_ids_reserve(size_t n) {
    if (g_draw_ids == 0) {
        glGenBuffers(1, &g_draw_ids);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &g_draw_ids, "MRP world: draw indices");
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
const bool g_tfrag_verify = std::getenv("RAC1_MRPW_TFRAG_VERIFY") != nullptr;
// (RAC1_MRPW_TFRAG_CHECK=1: the host's tfrag decisions made at the game's own distances / frustum and compared with the walker's draws,
// nothing replaced) the frame's decisions (made in the capture step from the snapshot the tfrag pass left)
const bool g_tfrag_check = std::getenv("RAC1_MRPW_TFRAG_CHECK") != nullptr;
std::vector<std::pair<uint32_t, uint8_t>> g_tdecide;
std::vector<std::pair<uint32_t, uint8_t>> g_tshadow;  // the tfrag casters outside the view
std::vector<uint16_t> g_tshadow_views;  // their shadow views
bool g_tfrag_shadow_on = false;  // this frame's scene has the tfrag casters (SceneInput::tfrag_shadow)
StaticFrame g_sframe;
// the modern lighting's ties / shrubs outside the view whose shadows can fall into it (mrp_world_static.h ShadowCull)
StaticFrame g_shframe;
const bool g_static_check = std::getenv("RAC1_MRPW_STATIC_CHECK") != nullptr;

#if defined(__WIIU__)
// One GPU vertex: mrp_world_backend.inc (the backends' boundary)
using mrpwb::GpuV;
#else
// One GPU vertex (an XYZF2 the programs kick): its world point (homogeneous), its point on the GS's frame (x w), the STQ
// undivided ((S, T, Q) x w: S / Q is the texture coordinate), the GS's Q (the mip level), RGBA, F.
struct GpuV {
    float wp[4];
    float vu[4];
    float stq[3];
    float lodq;
    uint8_t rgba[4];
    float fog;
    uint32_t word, layer;  // the texture (the triangle this vertex closes: flat, the last vertex provokes)
    uint32_t state[2];     // its GS state as data (draw_flags, FOGCOL), flat as the texture
};
static_assert(sizeof(GpuV) == 72);

// the GL state of a run of triangles
struct Key {
    int bucket = -1;
    uint32_t layer = 0, word = 1, sampler = 0;
    uint64_t prim = 0, test = 0, alpha = 0, zbuf = 0;
    uint32_t fogcol = 0;
    bool opaque = false;  // (host) the texture's TexRef::opaque: not GS state, not compared
    bool operator==(const Key& o) const {
        return bucket == o.bucket && layer == o.layer && word == o.word && sampler == o.sampler && prim == o.prim && test == o.test && alpha == o.alpha &&
               zbuf == o.zbuf && fogcol == o.fogcol;
    }
};
// what a batch's draws share: the GL state the GS state maps to (blending: PRIM ABE + ALPHA; the depth test; the depth
// write; the alpha test's second pass, AFAIL), and for the CPU path its texture (bucket, sampler); the rest of the GS state (TME, IIP,
// FGE, the alpha test itself, FOGCOL; the GPU path's texture unit) is per draw data (draw_flags), so runs that differ only in it are
// one multi-draw
struct RKey {
    bool gpu = false, sky = false;
    bool shadow = false;  // the modern lighting's casters outside the view: drawn into the shadow maps only
    uint16_t views = 0;   // a caster's shadow views (bits 0..2 the cascades, 3 + i point light slot i)
    bool view_only = false;  // the frame's shrubs while the lighting casts its own (full models): not drawn into the shadow maps
    uint32_t abe = 0, ztest = 0, zwrite = 0, pass2 = 0, sampler = 0, fogcol = 0;
    uint64_t alpha = 0;
    int bucket = -1;
    bool operator==(const RKey&) const = default;
};
struct Batch {
    Key key;
    bool gpu = false;               // the GPU path's draws (word / layer in its draw records)
    bool sky = false;               // the sky's (in the world projection, directions: the depth clamped to the far plane)
    uint32_t first = 0, count = 0;  // indices (CPU path) / draw commands (GPU path)
    RKey rk;
    int epoch = -1;                 // the GPU path's texture units (Frame::epochs)
    bool tfrag = false;             // the GPU path's tfrag triangles (first / count: in the compute program's indices)
    bool ate = false;               // one of its draws has the alpha test on (the shadow pass's depth-only program not for it)
    // (host, RAC1_PERF_OPAQUE) its draws as runs of Frame::p2runs [r0, r0 + rn) by whether their pixels can fail the alpha test;
    // runs_ok: the runs cover [first, first + count) in order (else the batch is drawn whole, as before)
    uint32_t r0 = 0, rn = 0;
    bool runs_ok = true;
};
// (host, RAC1_PERF_OPAQUE) a run of a batch's draws (draw commands on the GPU path, indices otherwise): state 0 no alpha test (its mode
// off), 1 the test on but no pixel can fail it (every texel sampled and every vertex colour has an alpha >= 0x80, the test GEQUAL /
// GREATER below that), 2 pixels may fail it
struct P2Run {
    uint32_t first = 0, count = 0;
    uint8_t state = 2;
};
struct InstGpu {
    float clip[16];  // model -> GL clip (the world's projection)
    float rows[16];  // R0, R1, R2, T
    float morph[4];
    uint32_t info[4];  // colour first, F, alpha, kind (0 tie, 1 shrub)
};
struct DrawCmd {  // DrawElementsIndirectCommand
    uint32_t count, instances, first_index;
    int32_t base_vertex;
    uint32_t base_instance;
};
#endif

struct Stats {
    uint64_t gpu_packets = 0;
    uint64_t tfrag_gpu_draws = 0, tfrag_cpu_draws = 0, tfrag_checked = 0, tfrag_bad = 0, tfrag_host = 0;
    uint64_t tv_frames = 0, tv_verts = 0, tv_vbad = 0, tv_tris = 0, tv_tbad = 0, tv_field[8] = {};
#if defined(__WIIU__)
    // the tfrag CPU route (tfrag_frame_cpu): frames, draws, vertices, triangle slots, degenerate (ADC) ones, its time (ms: the sum, the
    // most); RAC1_MRPW_TFRAG_CPU=2: its output against the compute program's read back (frames, vertices / indices compared, differing)
    uint64_t tc_frames = 0, tc_draws = 0, tc_verts = 0, tc_tris = 0, tc_adc = 0, tc_ranges = 0, tc_batches = 0;
    double tc_ms = 0, tc_max = 0;
    uint64_t tcmp_frames = 0, tcmp_verts = 0, tcmp_vbad = 0, tcmp_idx = 0, tcmp_ibad = 0;
#endif
    uint64_t tchk_walker = 0, tchk_found = 0, tchk_missing = 0, tchk_extra = 0, tchk_code = 0;
    uint64_t col_resident = 0, col_copied = 0, col_verified = 0, col_bad = 0;
    uint64_t stat_draws[2] = {}, chk_walker[2] = {}, chk_found[2] = {}, chk_missing[2] = {}, chk_extra[2] = {};
    uint64_t stat_variants = 0, chk_gif_frames = 0, chk_gif_bad = 0, chk_gif_quads = 0;
    uint64_t chk_morph_bad = 0, chk_fog_bad = 0, chk_alpha_bad = 0, chk_rows_bad = 0;
    double chk_rows_maxrel = 0;
    std::vector<std::string> chk_notes;
    uint64_t frames = 0, scene_frames = 0, packets = 0, vertices = 0, triangles = 0, adc = 0, clip_dropped = 0, batches = 0;
    uint64_t draws[6] = {}, unknown[6] = {}, setups = 0, unknown_program = 0;
    uint64_t tex_white = 0, tex_missing = 0, tex_ok = 0;
    uint64_t gif_packets = 0, gif_vertices = 0, gif_triangles = 0, gif_textures = 0, gif_tex_missing = 0;
    uint64_t sky_frames = 0, sky_packets = 0, sky_kicks = 0, sky_vertices = 0, sky_triangles = 0, sky_sprites = 0, sky_other = 0, sky_tex_missing = 0, sky_textures = 0;
    double ms_sky = 0, ms_sky_scene = 0;
    double ms_scene = 0, ms_build = 0, ms_draw = 0, ms_submit = 0, ms_wait = 0;
    int prof_frames = 0;
    // image diff
    uint64_t diff_frames = 0, px_a = 0, px_b = 0, px_both = 0, px_only_a = 0, px_only_b = 0, px_diff8 = 0, px_sum_abs = 0;
};
Stats g_st;
CheckStats g_check;

struct Frame {
    uint64_t build_serial = 0;  // (build_triangles counts its builds: the frame extrapolation's kept clips, mrp_world_extrap_apply)
    bool active = false;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    bool lean = false;       // the engine draws this frame's world and sky: no scene, no batches
    uint32_t env_fog = 0;    // the frame's FOGCOL (0x16cc70..78, what render_static_packets writes)
#endif
    SceneFrame scene;
    std::vector<GpuV> v;
    std::vector<uint32_t> idx;
    std::vector<Batch> batches;
#if defined(__WIIU__)
    std::vector<mrpwb::SkyHostDraw> sky_host;  // ((2026-10-28) the host sky's shell runs: Batch::host)
#endif
    std::vector<InstGpu> insts;
    // (per record of `insts`: its world box, lo and hi - Water Reflections' views cull by it; lo.x > hi.x: no packet yet; NaN: not known)
    std::vector<std::array<float, 6>> inst_box;
    std::vector<uint32_t> cmds;  // 8 words per draw command: instance, texture word, layer, draw_flags; FOGCOL, 0, 0, 0
    // the GPU path's texture units: per epoch the (bucket, sampler) bound to units 1; a new epoch when they are full
    std::vector<std::vector<std::pair<int, uint32_t>>> epochs;
    std::vector<uint32_t> inst_of;  // the scene's instance -> its record in `insts`
    std::vector<P2Run> p2runs;      // (host, RAC1_PERF_OPAQUE) the batches' runs (Batch::r0 / rn)
    // the alpha test's second pass (AFAIL) made once for consecutive draws of different GS states that share the GL
    // state (RKey), as it already was for draws of one GS state: the GS writes a primitive's failing pixels before the next primitive,
    // the two passes write all the batch's passing pixels first - differs where draws of the batch overlap. Off (the earlier batching,
    // one batch per GS state) at the original settings, so that their image is unchanged; on when the host makes the ties / shrubs
    // (LOD > 0, widescreen), where the batches would otherwise be ~2500 a frame. RAC1_MRPW_MERGE_AFAIL=0 / 1: never / always.
    bool merge_afail = false;
    bool uploaded = false;  // (the frame's GPU data sent: the modern lighting draws it more than once)
    bool shadow_casters = false;  // the frame has the casters' batches (RKey::shadow): the shadow pass draws them for the ties / shrubs
    std::vector<DrawCmd> draws;
    std::vector<std::pair<uint32_t, uint32_t>> skips;
    uint64_t env_xyoff = 0;
    // The scene built on the worker thread while the host reads the frame's chain (mrp_world_begin_frame_async /
    // mrp_world_finish_frame): the skip ranges known before (they depend on the passes alone), the GS registers as the last chain
    // read left them (mrp_chain_gs_reg: build_triangles' start)
    bool skips_ready = false;
    bool pending = false;
    std::array<uint64_t, 128> gs_regs{};
    // the GPU path's tfrag draws (mrp_tfrag_gpu.h); with RAC1_MRPW_TFRAG_VERIFY the CPU reference's vertices / triangles of
    // each (GsFront on its kicks: (first vertex, vertices, the triangles' local indices))
    TfragGpuFrame tf;
    struct TfragExpect {
        uint32_t vbase = 0, nverts = 0;
        std::vector<GpuV> v;
        std::vector<uint32_t> tri;
    };
    std::vector<TfragExpect> tf_expect;
#if defined(__WIIU__)
    // the tfrag draws' host side (per TfragGpuFrame draw: its entry, plan, image), the CPU route's output (tfrag_frame_cpu: the
    // compute program's vertices / indices), the batches' ranges by texture unit (mrpwb::TfragRange)
    struct TfragCpuDraw {
        uint32_t entry = 0;
        const TfragPlan* plan = nullptr;
        int lod = 0;
    };
    std::vector<TfragCpuDraw> tf_cpu;
    std::vector<GpuV> tf_v;
    std::vector<uint32_t> tf_idx;
    std::vector<mrpwb::TfragRange> tf_ranges;
    // ((2026-10-30) the vertex shader's route, mrp_tfrag_gpu_vs.inc: the frame's block - its words, host order - and one u32 per triangle
    // corner (draw << 16 | closing vertex << 2 | corner), the frame's triangle slots' order; `tvs` set when the frame's tfrags take it)
    std::vector<uint32_t> tvs_block, tvs_corners;
    // ((2026-10-31) RAC1_WIIU_TFRAG_IDX: the indexed form - `tvs_corners` then holds the attribute words, a sent vertex's once (draw << 16
    // | vertex << 2 | 3) or a triangle's three corners (form 3 drawn with ADC), and `tvs_index` one u32 per triangle corner into them, the
    // frame's triangle slots' order; empty: the corners drawn in order, as before)
    std::vector<uint32_t> tvs_index;
    // ((2026-11-09) the Wii U, RAC1_WIIU_TVS_DIRECT: the indexed form written straight into GPU-readable memory - the attribute words
    // from tvs_geo, the indices from tvs_geo + tvs_geo_at_i (words) -, tvs_corners / tvs_index left empty; null: in the vectors)
    const uint32_t* tvs_geo = nullptr;
    uint32_t tvs_geo_corners = 0, tvs_geo_at_i = 0, tvs_geo_nidx = 0;
    bool tvs = false;
    double tf_ms = 0;  // (the CPU route's time)
    double sky_ms = 0;  // (the Wii U: the sky's packets' build time, build_triangles)
#endif
    // what build_triangles reads of the host's state, taken when the frame's scene starts (mrp_world_begin_frame_async, the host
    // thread): the same values as the host thread had at its end, the build may run on the scene's worker (RAC1_MRPW_BUILD_THREAD)
    struct BuildInputs {
        float vp[16] = {};    // mrp_world_view_proj
        float widen = 1.0f;   // mrp_lod_frame_widen
        int projection = 0;   // g_mrp_world_projection
        int modern_shadows = 0;
        bool sky = true, tfrag = true, tie = true, shrub = true;  // g_render_sky / tfrag / tie / shrub
    } in;
    bool built_on_worker = false;  // (build_triangles ran on the worker after the scene)
    double ms_build = 0;           // (its time)
};
Frame g_frame;
#if defined(__WIIU__)

// orig: (host) the texels of one layer's mip level of a texture array (level l: max(1, w >> l) x max(1, h >> l)): the palette (its
// CSM1 order) applied, RGBA bytes in memory order on any host (Texture::palette's); a level the texture lacks: transparent black
void bucket_texels(const Level& L, const Bucket& b, size_t layer, uint32_t l, std::vector<uint32_t>& px) {
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    const mrp::Texture& t = L.tex[b.textures[layer].first][static_cast<size_t>(b.textures[layer].second)];
    const uint32_t w = std::max(1u, b.w >> l), h = std::max(1u, b.h >> l);
    px.assign(static_cast<size_t>(w) * h, 0u);
    const auto& reps = L.rep[b.textures[layer].first];
    if (const size_t i = static_cast<size_t>(b.textures[layer].second); i < reps.size() && reps[i] != nullptr) {  // (a mod's replacement)
        const texture_mods::Image& r = *reps[i];
        if (l < r.mips.size() && r.mips[l].size() == px.size()) px = r.mips[l], texture_mods::memory_order(px);
        return;
    }
    uint32_t pal[256];
    for (uint32_t i = 0; i < 256; ++i) pal[i] = t.palette[csm1(i)];
    if (l < t.mips.size() && t.mips[l].size() >= static_cast<size_t>(w) * h)
        for (size_t q = 0; q < px.size(); ++q) px[q] = pal[t.mips[l][q]];
}
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
int g_lean_hold = 0;  // (frames whose scene is built, after one that lacked it)
#endif

// orig: (host) the level's tfrag / tie / shrub textures (textures_<kind>.mrpt) to RGBA (palette[CSM1 index], the GS's 0..0x80
// alpha kept) in one texture array per size, every mip
// (a session's game world sections, src/game/enhance/section_world.h: a level's world asset and textures read and derived on a
// worker while its section streams in, taken by load_level when the section is entered)
struct Prefetched {
    std::unique_ptr<World> world;
#if defined(__WIIU__)
    std::unique_ptr<WorldIndex> idx;  // (`world`'s, made by its reader)
#ifdef RAC1_HAS_NATIVE_WORLD
    std::shared_ptr<void> made;  // (what the engine's world has from its files alone: native_world::ahead)
#endif
#endif
    std::vector<mrp::Texture> tex[3];
    bool ok = false;
};
std::mutex g_pf_mu;
std::map<int, std::shared_future<std::shared_ptr<Prefetched>>> g_pf;
const char* const kTexNames[3] = {"tfrag", "tie", "shrub"};

#if defined(__WIIU__)
void prefetch_hurry();
#endif
std::shared_ptr<Prefetched> prefetch_take(int id) {
    std::shared_future<std::shared_ptr<Prefetched>> f;
    {
        std::lock_guard<std::mutex> lk(g_pf_mu);
        const auto it = g_pf.find(id);
        if (it == g_pf.end()) return nullptr;
        f = it->second;
        g_pf.erase(it);
#if defined(__WIIU__)
        if (f.wait_for(std::chrono::seconds(0)) != std::future_status::ready) prefetch_hurry();  // (it is waited for here)
#endif
    }
    return f.get();
}

void load_textures(Level& L, Prefetched* pf = nullptr) {
    static const char* names[3] = {"tfrag", "tie", "shrub"};
#if defined(__WIIU__)
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    std::map<std::pair<uint32_t, uint32_t>, int> by_size;
    // the mods' replacements (texture_mods.h), by the texture's level 0 as uploaded below; a replaced texture goes in the
    // bucket of the replacement's size
    rac::packs::Batch pack_budget("world", L.id, 160u << 20, 50);  // (none on the console: over_engine/rac/texture_packs)
    auto& rep = L.rep;  // (kept: bucket_texels reads them)
#else
    std::map<std::pair<uint32_t, uint32_t>, int> by_size;
    // the mods' replacements (texture_mods.h), by the texture's level 0 as uploaded below; a replaced texture goes in the
    // bucket of the replacement's size
    rac::packs::Batch pack_budget("world", L.id, 160u << 20, 50);
    std::vector<std::shared_ptr<const texture_mods::Image>> rep[3];
#endif
    for (int k = 0; k < 3; ++k) {
        int dir_level = L.id;
        const std::string root = world_root(L.id, dir_level);
        const std::string path = root + "/" + level_dir_name(dir_level) + "/textures_" + names[k] + ".mrpt";
        if (pf != nullptr && pf->ok) L.tex[k] = std::move(pf->tex[k]);
        else if (!mrp::read_textures(path, L.tex[k])) std::fprintf(stderr, "[mrpw] no %s textures %s\n", names[k], path.c_str());
        if (k == 1 && L.host_first_tie != 0 && L.world != nullptr) {  // (a session's world section: the host meshes' textures after the level's)
            const uint64_t base = L.tex[1].size();
            for (mrp::Texture& t : L.host_tex) L.tex[1].push_back(std::move(t));
            L.host_tex.clear();
            for (size_t c = L.host_first_tie; c < L.world->ties.size(); ++c)
                for (TexturePrim& tp : L.world->ties[c].textures) {
                    if (tp.texture < 0) continue;
                    tp.texture += static_cast<int32_t>(base);
                    tp.ad[1][0] = (tp.ad[1][0] & 0xffffffull) | ((static_cast<uint64_t>(tp.texture) & 0x3ffu) << 24);  // (CLAMP_1's MINV: its index)
                }
            if (L.tex[1].size() > 1024) std::fprintf(stderr, "[mrpw] level %d: %zu tie textures with the session's: past 1024 they are not found\n", L.id, L.tex[1].size());
        }
        if (pack_budget)
            for (const auto& t : L.tex[k]) pack_budget.add(t);
    }
    for (int k = 0; k < 3; ++k) {
        L.ref[k].assign(L.tex[k].size(), TexRef{});
        rep[k].assign(L.tex[k].size(), nullptr);
        for (size_t i = 0; i < L.tex[k].size(); ++i) {
            const mrp::Texture& t = L.tex[k][i];
            if (t.width == 0 || t.height == 0 || t.mips.empty() || t.mips[0].size() < static_cast<size_t>(t.width) * t.height) continue;
            if (texture_mods::on()) {
                auto csm1 = [](uint32_t c) { return ((c & 0x08) != 0) != ((c & 0x10) != 0) ? c ^ 0x18u : c; };
                std::vector<uint32_t> px(static_cast<size_t>(t.width) * t.height);
                for (size_t q = 0; q < px.size(); ++q) px[q] = t.palette[csm1(t.mips[0][q])];
#if defined(__WIIU__)
                texture_mods::memory_order(px);
#endif
                rep[k][i] = texture_mods::find(t.width, t.height, px.data(), names[k]);
            }
            texture_mods::match_pack(t, rep[k][i], pack_budget);
            const texture_mods::Image* r = rep[k][i].get();
            const uint32_t tw = r != nullptr ? r->w : t.width, th = r != nullptr ? r->h : t.height;
            auto [it, fresh] = by_size.insert({{tw, th}, static_cast<int>(L.buckets.size())});
            if (fresh) {
                Bucket b;
                b.w = tw;
                b.h = th;
                L.buckets.push_back(b);
            }
            Bucket& b = L.buckets[static_cast<size_t>(it->second)];
            L.ref[k][i].bucket = it->second;
            L.ref[k][i].layer = static_cast<uint32_t>(b.textures.size());
            L.ref[k][i].mips = static_cast<uint32_t>(std::min<size_t>(r != nullptr ? r->mips.size() : t.mips.size(), 4));
            if (r != nullptr) {
                L.ref[k][i].opaque = r->opaque;
                b.textures.push_back({k, static_cast<int>(i)});
                b.levels = std::max<uint32_t>(b.levels, L.ref[k][i].mips);
                continue;
            }
            {  // (host, RAC1_PERF_OPAQUE) every texel of the levels sampled (the palette's CSM1 entries, as uploaded below) with alpha >= 0x80
                auto csm1 = [](uint32_t c) { return ((c & 0x08) != 0) != ((c & 0x10) != 0) ? c ^ 0x18u : c; };
                bool pal_opq[256];
#if defined(__WIIU__)
                for (uint32_t c = 0; c < 256; ++c) pal_opq[c] = reinterpret_cast<const uint8_t*>(&t.palette[csm1(c)])[3] >= 0x80u;  // (its bytes R, G, B, A in memory on any host)
#else
                for (uint32_t c = 0; c < 256; ++c) pal_opq[c] = (t.palette[csm1(c)] >> 24) >= 0x80u;
#endif
                bool opq = true;
                for (uint32_t l = 0; opq && l < L.ref[k][i].mips; ++l) {
                    const size_t n = static_cast<size_t>(std::max(1u, t.width >> l)) * std::max(1u, t.height >> l);
                    if (l >= t.mips.size() || t.mips[l].size() < n) {
                        opq = false;
                        break;
                    }
                    const uint8_t* mip = t.mips[l].data();
                    for (size_t q = 0; q < n && opq; ++q) opq = pal_opq[mip[q]];
                }
                L.ref[k][i].opaque = opq;
            }
            b.textures.push_back({k, static_cast<int>(i)});
            b.levels = std::max<uint32_t>(b.levels, L.ref[k][i].mips);
        }
    }
#if defined(__WIIU__)
#else
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
#endif
    std::vector<uint32_t> px;
    for (Bucket& b : L.buckets) {
        uint32_t maxl = 1;
        while ((b.w >> maxl) > 0 && (b.h >> maxl) > 0 && maxl < b.levels) ++maxl;
        b.levels = std::max(1u, std::min(b.levels, maxl));
        const uint32_t layers = static_cast<uint32_t>(b.textures.size());
#if defined(__WIIU__)
        continue;  // (the Wii U: the GX2 backend makes its texture arrays from the level's data, mrpwb::bucket_texels)
#endif
        if (vk::is_active()) {
            vk::create_image(b.w, b.h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT, b.vk_tex, layers, 0, VK_IMAGE_VIEW_TYPE_2D_ARRAY, b.levels);
        } else {
            glGenTextures(1, &b.tex);
            rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &b.tex, "MRP world: texture arrays");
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
            const mrp::Texture& t = L.tex[b.textures[layer].first][static_cast<size_t>(b.textures[layer].second)];
            const texture_mods::Image* r = rep[b.textures[layer].first][static_cast<size_t>(b.textures[layer].second)].get();
            uint32_t pal[256];
            for (uint32_t i = 0; i < 256; ++i) pal[i] = t.palette[csm1(i)];
            for (uint32_t l = 0; l < b.levels; ++l) {
                const uint32_t w = std::max(1u, b.w >> l), h = std::max(1u, b.h >> l);
                px.assign(static_cast<size_t>(w) * h, 0u);
                if (r != nullptr) {
                    if (l < r->mips.size() && r->mips[l].size() == px.size()) px = r->mips[l];
                } else if (l < t.mips.size() && t.mips[l].size() >= static_cast<size_t>(w) * h)
                    for (size_t q = 0; q < px.size(); ++q) px[q] = pal[t.mips[l][q]];
#endif
                if (vk::is_active()) {
                    vk::upload_image_2d(b.vk_tex, px.data(), px.size() * 4, 0, 0, static_cast<int>(w), static_cast<int>(h), 0,
                                        static_cast<uint32_t>(layer), l);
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
}

void free_level(Level& L) {
#if defined(__WIIU__)
    // (the Wii U: no GL / Vulkan objects - the GX2 backend frees its own when the level's `loads` changes. The level itself is a tenth of a second
    // and more of small blocks: let go beside the game)
    if (L.world != nullptr) wiiu_let_go(std::make_shared<Level>(std::move(L)));
    L = Level{};
    return;
#endif
#else
    if (!vk::is_active()) glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
}

void free_level(Level& L) {
#endif
    if (vk::is_active()) {
        for (Bucket& b : L.buckets) vk::destroy_image(b.vk_tex);
        vk::destroy_buffer(L.vk_tvbo);
        vk::destroy_buffer(L.vk_tibo);
    } else {
        for (Bucket& b : L.buckets)
            if (b.tex != 0) glDeleteTextures(1, &b.tex);
        if (L.vao != 0) glDeleteVertexArrays(1, &L.vao);
        if (L.vbo != 0) glDeleteBuffers(1, &L.vbo);
        if (L.ibo != 0) glDeleteBuffers(1, &L.ibo);
        if (L.tvao != 0) glDeleteVertexArrays(1, &L.tvao);
        if (L.tvbo != 0) glDeleteBuffers(1, &L.tvbo);
        if (L.tibo != 0) glDeleteBuffers(1, &L.tibo);
    }
    L = Level{};
}

// orig: (host) a packet's kick program as GPU triangles (the GS's primitive assembly, as GsFront below: PRE / PRIM restart the
// primitive, strips / fans / lists; the world's A programs send no ADC)
template <typename P, typename F>
void build_tpl(Level& L, const P& p, F&& tvert) {
    Tpl t;
    t.first_vertex = static_cast<uint32_t>(L.tverts.size());
    t.first_index = static_cast<uint32_t>(L.tidx.size());
    uint64_t prim = 0;
    int slot = -1;
    std::vector<uint32_t> queue;
    uint32_t nv = 0;
    for (const Op& o : p.ops) {
        if (o.kind == OpKind::Tag) {
            if (((o.tag[0] >> 46) & 1) != 0) {
                prim = (o.tag[0] >> 47) & 0x7ff;
                t.has_prim = true;
                queue.clear();
            }
        } else if (o.kind == OpKind::Texture) {
            slot = o.index;
            t.last_slot = slot;
        } else if (o.kind == OpKind::Vertex) {
            L.tverts.push_back(tvert(o.index));
            queue.push_back(nv++);
            const int type = static_cast<int>(prim & 7);
            if (type != 3 && type != 4 && type != 5) {
                queue.clear();
                continue;
            }
            if (queue.size() < 3) continue;
            const uint32_t a = type == 5 ? queue.front() : queue[queue.size() - 3], b = queue[queue.size() - 2], c = queue.back();
            const uint32_t rel = static_cast<uint32_t>(L.tidx.size()) - t.first_index;
            if (t.runs.empty() || t.runs.back().slot != slot || t.runs.back().prim != prim) t.runs.push_back(TplRun{rel, 0, slot, prim});
            L.tidx.insert(L.tidx.end(), {a, b, c});
            t.runs.back().count += 3;
            if (type == 3) queue.clear();
            else if (type == 4) queue.erase(queue.begin());
            else queue.erase(queue.begin() + 1);
        }
    }
    t.last_prim = prim;
    for (size_t i = t.first_vertex; i < L.tverts.size(); ++i)  // (the box Water Reflections' views cull the instances by)
        for (int k = 0; k < 3; ++k) {
            const float a = L.tverts[i].pos[k], b = a + ((L.tverts[i].pos[3] & 1) != 0 ? L.tverts[i].delta[k] : 0.0f);
            if (i == t.first_vertex) t.bmin[k] = t.bmax[k] = a;
            t.bmin[k] = std::min({t.bmin[k], a, b});
            t.bmax[k] = std::max({t.bmax[k], a, b});
        }
    L.tpl[&p] = std::move(t);
}

void build_templates(Level& L) {
    for (const TieClass& c : L.world->ties)
        for (const TiePacket& p : c.packets)
            build_tpl(L, p, [&p](uint16_t vi) {
                const TieKickVertex& v = p.verts[vi];
                TVert t{};
                const uint32_t nd = p.n_dinky;
                if (v.pos < nd) {
                    for (int l = 0; l < 3; ++l) t.pos[l] = p.dinky[v.pos][static_cast<size_t>(l)];
                } else {
                    const auto& f = p.fat[v.pos - nd];
                    for (int l = 0; l < 3; ++l) {
                        t.pos[l] = f[static_cast<size_t>(4 + l)];
                        t.delta[l] = f[static_cast<size_t>(l)];
                    }
                    t.pos[3] = 1;
                }
                for (int l = 0; l < 3; ++l) t.uv[l] = v.uv < nd ? p.dinky[v.uv][static_cast<size_t>(4 + l)] : p.fat[v.uv - nd][static_cast<size_t>(8 + l)];
                t.col[0] = static_cast<uint8_t>(v.colour & 63);
                t.col[1] = static_cast<uint8_t>(v.colour2[0] & 63);
                t.col[2] = static_cast<uint8_t>(v.colour2[1] & 63);
                t.col[3] = v.fat;
                if (v.fat != 0) t.pos[3] |= 2;
                return t;
            });
    for (const ShrubClass& c : L.world->shrubs)
        for (const ShrubPacket& p : c.packets)
            build_tpl(L, p, [&p](uint16_t vi) {
                const ShrubKickVertex& v = p.verts[vi];
                TVert t{};
                for (int l = 0; l < 3; ++l) {
                    t.pos[l] = p.pos[v.pos][static_cast<size_t>(l)];
                    t.uv[l] = p.uv[v.uv][static_cast<size_t>(l)];
                }
                t.col[0] = static_cast<uint8_t>(v.colour < 24 ? v.colour : 0);
                return t;
            });
}

// (RAC1_RT, testing: the static world as clusters and instances; below, after the GS state replay it uses)
RtLevelGeometry rt_gather(const Level& L);

// (a session's game world sections, src/game/enhance/section_world.h: a world's level kept when the section is left - its GPU
// textures and buffers, its classes and tfrag plans as the passes find them in EE memory - and taken back when it is entered
// again, its section's tables at the same addresses; at most two)
struct CachedWorld {
    Level L;
    StaticLevel s;
    TfragLevel t;
    uint32_t key = 0;
};
std::map<int, CachedWorld> g_wcache;
std::map<int, uint32_t> g_wkey;  // (each world level's key as its level was built)
// orig: (host) where a world section's tables are now (the tie classes' headers, the tfrag entries): its kept level's key
uint32_t world_cache_key() { return lwu(OV(0x001c5800)) ^ (lwu(OV(0x00160f4c)) << 1) ^ lwu(OV(0x00160fc0)); }

// orig: (host) a session's game world section (stage 8; open engine, its rails' models and objects): its level `L` (the planet's
// world, not the session's) given the session's host meshes it shows - the static ones of its world sections (the mod's rails'
// models, level.txt's `rail ... mesh` there) and the classes of the level's objects (level.sdk's, drawn where the objects are):
// their classes added after the planet's ties (World::host_class_map), their textures after its tie textures (load_textures),
// the static instances with their sections; the host meshes then bound to it
void world_host_meshes(Level& L) {
    const int slot = level_slot();
    if (slot < 19 || world_renderer_level_get() != L.id || level_slot_base(L.id) >= 0 || L.world == nullptr) return;
    const std::string dir = level_slot_build_dir(slot);
    std::error_code ec;
    if (dir.empty() || !std::filesystem::exists(dir + "/host_meshes.mrpc", ec)) return;
    std::map<unsigned, std::pair<size_t, size_t>> ranges;  // section -> its static instances
    std::set<unsigned> mine;                              // the sections whose world is this level
    if (std::ifstream sf(dir + "/sections.txt"); sf) {
        std::string line;
        while (std::getline(sf, line)) {
            unsigned sec = 0;
            int level = -1;
            unsigned long long first = 0, count = 0;
            if (std::sscanf(line.c_str(), "meshes %u %llu %llu", &sec, &first, &count) == 3 && sec > 0 && sec <= 31) ranges[sec] = {first, count};
            else if (std::sscanf(line.c_str(), "world %u %d", &sec, &level) == 2 && level == L.id && sec > 0 && sec <= 31) mine.insert(sec);
        }
    }
    std::set<uint32_t> want;  // the classes: the objects' models, the world sections' instances
    if (std::ifstream kf(dir + "/level.sdk"); kf) {
        std::string line;
        while (std::getline(kf, line)) {
            std::istringstream in(line);
            std::string k, name;
            int mesh = -1;
            if ((in >> k >> name >> mesh) && k == "class" && mesh >= 0) want.insert(static_cast<uint32_t>(mesh));
        }
    }
    HostMeshes hm;
    std::string err;
    if (!read_host_meshes(dir + "/host_meshes.mrpc", hm, err)) {
        std::fprintf(stderr, "[mrpw] %s\n", err.c_str());
        return;
    }
    std::vector<HostMeshInstance> stat;
    for (const unsigned sec : mine) {
        const auto r = ranges.find(sec);
        if (r == ranges.end()) continue;
        for (size_t k = r->second.first; k < r->second.first + r->second.second && k < hm.instances.size(); ++k) {
            HostMeshInstance in = hm.instances[k];
            in.section = static_cast<uint8_t>(sec);
            want.insert(in.cls);
            stat.push_back(std::move(in));
        }
    }
    if (want.empty()) return;
    std::vector<int32_t> map(hm.classes.size(), -1), tex_map(hm.textures.size(), -1);
    for (const uint32_t c : want) {
        if (c >= hm.classes.size()) continue;
        TieClass tc = std::move(hm.classes[c]);
        for (TexturePrim& tp : tc.textures) {  // (its textures' indices among those added: load_textures puts them past the level's)
            if (tp.texture < 0 || static_cast<size_t>(tp.texture) >= hm.textures.size()) {
                tp.texture = -1;
                continue;
            }
            int32_t& t = tex_map[static_cast<size_t>(tp.texture)];
            if (t < 0) {
                t = static_cast<int32_t>(L.host_tex.size());
                L.host_tex.push_back(hm.textures[static_cast<size_t>(tp.texture)]);
            }
            tp.texture = t;
        }
        tc.texture_remap.fill(0xff);  // (read only from world.mrpw's classes)
        if (L.host_first_tie == 0) L.host_first_tie = L.world->ties.size();
        tc.index = static_cast<uint32_t>(L.world->ties.size());
        map[c] = static_cast<int32_t>(L.world->ties.size());
        L.world->ties.push_back(std::move(tc));
    }
    size_t drawn = 0;
    for (HostMeshInstance& in : stat) {
        if (map[in.cls] < 0) continue;
        in.cls = static_cast<uint32_t>(map[in.cls]);
        L.world->host_meshes.push_back(std::move(in));
        ++drawn;
    }
    L.world->host_class_map = std::move(map);
    std::printf("[mrpw] level %d (a world section's): %zu of the session's host mesh classes added (%zu textures), %zu meshes of its sections drawn\n", L.id,
                want.size(), L.host_tex.size(), drawn);
}

// orig: (host) the level's world asset, its index, its textures, the GL buffers
void load_level(int id) {
    host_meshes_bind(nullptr, nullptr);  // (a level mod's host meshes: the world about to be freed)
    const bool session = level_slot() >= 19;  // (a level mod's slot: its world sections' levels kept)
    if (session && g_level.loaded && g_level.id != id && g_wkey.count(g_level.id) != 0) {  // (a world section's level only)
        CachedWorld& c = g_wcache[g_level.id];
        free_level(c.L);
        c.L = std::move(g_level);
        c.s = std::move(g_slevel);
        c.t = std::move(g_tlevel);
        c.key = g_wkey[c.L.id];
        g_level = Level{};
        g_slevel = StaticLevel{};
        g_tlevel = TfragLevel{};
        while (g_wcache.size() > 2) {
            auto it = g_wcache.begin();
            if (it->first == c.L.id) ++it;
            free_level(it->second.L);
            g_wcache.erase(it);
        }
    }
    if (!session)
        for (auto& [lv, c] : g_wcache) free_level(c.L);
    if (!session) g_wcache.clear(), g_wkey.clear();
    const std::shared_ptr<Prefetched> pf = prefetch_take(id);  // (a world section's, or the level exit's: read on a worker already)
    if (!session) {  // (no sections: another level's read, for a level not entered after all, freed once done - the last
                     // std::async future's end waits for its task)
        std::lock_guard<std::mutex> lk(g_pf_mu);
#if defined(__WIIU__)  // (not the level being flown to: its read is done before the flight's own world, level 101's, is asked for when its files came early)
        for (auto it = g_pf.begin(); it != g_pf.end();)
            it = it->first != lw(0x0015ed84) && it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready ? g_pf.erase(it) : std::next(it);
#else
        for (auto it = g_pf.begin(); it != g_pf.end();)
            it = it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready ? g_pf.erase(it) : std::next(it);
#endif
    }
    if (const auto it = g_wcache.find(id); it != g_wcache.end()) {
        CachedWorld c = std::move(it->second);
        g_wcache.erase(it);
        if (c.key == world_cache_key() && c.L.loaded) {
            free_level(g_level);
            const double t0 = now_ms();
            g_level = std::move(c.L);
            g_slevel = std::move(c.s);
            g_tlevel = std::move(c.t);
            g_tcols = TfragColours{};
            ++g_tcols_resets;
            if (mrp_rt_active()) mrp_rt_level(rt_gather(g_level));
            else mrp_rt_level_drop();
            g_level.reset_walker = true;
            if (g_level.world != nullptr && !g_level.world->host_class_map.empty()) host_meshes_bind(g_level.idx.get(), g_level.world.get());
            std::printf("[mrpw] level %d (a world section's): kept since it was left, taken back (%.1f ms)\n", id, now_ms() - t0);
            return;
        }
        free_level(c.L);
    }
    free_level(g_level);
#if defined(__WIIU__) && defined(RAC1_HAS_NATIVE_WORLD)
    native_world::give_ahead(pf != nullptr ? std::move(pf->made) : nullptr);
#endif
    Level& L = g_level;
    L.id = id;
#if defined(__WIIU__)
    L.replacements = pack::load(id);
#endif
    L.tried = true;
    const double t0 = now_ms();
    L.world = std::make_unique<World>();
    int dir_level = id;
    const std::string root = world_root(id, dir_level);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (pf != nullptr && pf->ok) {
        L.world = std::move(pf->world);
#else
    if (pf != nullptr && pf->ok) L.world = std::move(pf->world);
    else if (!load_world(root, dir_level, *L.world)) {
#endif
#if defined(__WIIU__)
        L.idx = std::move(pf->idx);
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    } else if (!load_world(root, dir_level, *L.world)) {
#endif
        std::fprintf(stderr, "[mrpw] no MRP world asset for level %d (%s/%s/world.mrpw): run setup.sh\n", id, root.c_str(), level_dir_name(dir_level).c_str());
        L.world.reset();
        return;
    }
#if defined(__WIIU__)  // (RAC1_LOAD_PROF: the load's parts)
    const double t_w = now_ms();
#endif
    const double t_world = now_ms();
#if defined(__WIIU__)
    if (L.idx == nullptr) {
        L.idx = std::make_unique<WorldIndex>();
        L.idx->add(L.world.get());
    }
#else
    L.idx = std::make_unique<WorldIndex>();
    L.idx->add(L.world.get());
#endif
    if (level_slot_base(id) >= 0) {  // (a level mod's host meshes, src/formats/host_meshes.h: their placements, drawn by the scene itself)
        const std::string path = level_slot_build_dir(id) + "/host_meshes.mrpc";
        HostMeshes hm;
        std::string err;
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
        } else if (!read_host_meshes(path, hm, err)) {
            std::fprintf(stderr, "[mrpw] %s\n", err.c_str());
        } else if (hm.classes.size() != L.world->ties.size()) {
            std::fprintf(stderr, "[mrpw] %s: %zu meshes, the world %zu tie classes (run the setup again)\n", path.c_str(), hm.classes.size(), L.world->ties.size());
        } else {
            L.world->host_meshes = std::move(hm.instances);
            // (a session's sections, format 3: each instance's section, from the build's sections.txt `meshes <section> <first>
            // <count>` lines; drawn while its section is current, host_meshes_sections)
            size_t tagged = 0;
            if (std::ifstream sf(level_slot_build_dir(id) + "/sections.txt"); sf) {
                std::string line;
                while (std::getline(sf, line)) {
                    unsigned sec = 0;
                    unsigned long long first = 0, count = 0;
                    if (std::sscanf(line.c_str(), "meshes %u %llu %llu", &sec, &first, &count) != 3 || sec == 0 || sec > 31) continue;
                    for (size_t k = first; k < first + count && k < L.world->host_meshes.size(); ++k, ++tagged) L.world->host_meshes[k].section = static_cast<uint8_t>(sec);
                }
            }
            host_meshes_bind(L.idx.get(), L.world.get());
            std::printf("[mrpw] level slot %d: %zu host meshes drawn by the host%s\n", id, L.world->host_meshes.size(),
                        tagged != 0 ? (" (" + std::to_string(tagged) + " of them the sections')").c_str() : "");
        }
    }
    world_host_meshes(L);  // (a session's world section: the session's host meshes it shows)
    if (!L.world->host_class_map.empty()) host_meshes_bind(L.idx.get(), L.world.get());
    const double t_index = now_ms();
#if defined(__WIIU__)
#if defined(__WIIU__)
    const double t_i = now_ms();
#endif
    load_textures(L, pf.get());
#if defined(__WIIU__)
    const double t_t = now_ms();
#endif
    const double t_tex = now_ms();
#ifdef RAC1_HAS_NATIVE_WORLD
    g_tables_due = tables_can_wait(id);
    if (!g_tables_due)
#endif
    // the GPU path's templates (static)
    build_templates(L);
#if defined(__WIIU__)
    if (std::getenv("RAC1_LOAD_PROF") != nullptr)
        std::printf("[load] mrp world: asset %.0f ms, index %.0f ms, textures %.0f ms, templates %.0f ms\n", t_w - t0, t_i - t_w, t_t - t_i, now_ms() - t_t);
#endif
    ++g_level_loads;
#if !defined(__WIIU__)  // (the Wii U: no GL / Vulkan; the GX2 backend makes its buffers from the level's data, mrpwb::level_view)
    if (vk::is_active()) {
        const size_t vbytes = std::max<size_t>(L.tverts.size() * sizeof(TVert), sizeof(TVert));
        TVert dummy_v{};
        vk::upload_buffer(L.vk_tvbo, L.tverts.empty() ? &dummy_v : L.tverts.data(), vbytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        const size_t ibytes = std::max<size_t>(L.tidx.size() * sizeof(uint32_t), sizeof(uint32_t));
        uint32_t dummy_i = 0;
        vk::upload_buffer(L.vk_tibo, L.tidx.empty() ? &dummy_i : L.tidx.data(), ibytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    } else {
        glGenVertexArrays(1, &L.vao);
        glGenBuffers(1, &L.vbo);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &L.vbo, "MRP world: meshes");
        glGenBuffers(1, &L.ibo);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &L.ibo, "MRP world: meshes");
        glBindVertexArray(L.vao);
        glBindBuffer(GL_ARRAY_BUFFER, L.vbo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, L.ibo);
        const GLsizei S = sizeof(GpuV);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, wp)));
        glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, vu)));
        glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, stq)));
        glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, lodq)));
        glVertexAttribIPointer(4, 4, GL_UNSIGNED_BYTE, S, reinterpret_cast<void*>(offsetof(GpuV, rgba)));
        glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, fog)));
        glVertexAttribIPointer(6, 2, GL_UNSIGNED_INT, S, reinterpret_cast<void*>(offsetof(GpuV, word)));
        glVertexAttribIPointer(7, 2, GL_UNSIGNED_INT, S, reinterpret_cast<void*>(offsetof(GpuV, state)));
        for (GLuint a = 0; a < 8; ++a) glEnableVertexAttribArray(a);
        glGenVertexArrays(1, &L.tvao);
        glGenBuffers(1, &L.tvbo);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &L.tvbo, "MRP world: meshes");
        glGenBuffers(1, &L.tibo);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &L.tibo, "MRP world: meshes");
        glBindVertexArray(L.tvao);
        glBindBuffer(GL_ARRAY_BUFFER, L.tvbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(L.tverts.size() * sizeof(TVert)), L.tverts.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, L.tibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(L.tidx.size() * sizeof(uint32_t)), L.tidx.data(), GL_STATIC_DRAW);
        const GLsizei T = sizeof(TVert);
        glVertexAttribIPointer(0, 4, GL_SHORT, T, reinterpret_cast<void*>(offsetof(TVert, pos)));
        glVertexAttribIPointer(1, 4, GL_SHORT, T, reinterpret_cast<void*>(offsetof(TVert, delta)));
        glVertexAttribIPointer(2, 4, GL_SHORT, T, reinterpret_cast<void*>(offsetof(TVert, uv)));
        glVertexAttribIPointer(3, 4, GL_UNSIGNED_BYTE, T, reinterpret_cast<void*>(offsetof(TVert, col)));
        for (GLuint a = 0; a < 4; ++a) glEnableVertexAttribArray(a);
        draw_ids_reserve(0);  // (the draw's index: g_draw_ids)
        glVertexAttribIPointer(8, 1, GL_UNSIGNED_INT, sizeof(uint32_t), nullptr);
        glVertexAttribDivisor(8, 1);
        glEnableVertexAttribArray(8);
        glBindVertexArray(0);
    }
#endif
#else
    load_textures(L, pf.get());
    const double t_tex = now_ms();
    // the GPU path's templates (static)
    build_templates(L);
    if (vk::is_active()) {
        const size_t vbytes = std::max<size_t>(L.tverts.size() * sizeof(TVert), sizeof(TVert));
        TVert dummy_v{};
        vk::upload_buffer(L.vk_tvbo, L.tverts.empty() ? &dummy_v : L.tverts.data(), vbytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        const size_t ibytes = std::max<size_t>(L.tidx.size() * sizeof(uint32_t), sizeof(uint32_t));
        uint32_t dummy_i = 0;
        vk::upload_buffer(L.vk_tibo, L.tidx.empty() ? &dummy_i : L.tidx.data(), ibytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    } else {
        glGenVertexArrays(1, &L.vao);
        glGenBuffers(1, &L.vbo);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &L.vbo, "MRP world: meshes");
        glGenBuffers(1, &L.ibo);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &L.ibo, "MRP world: meshes");
        glBindVertexArray(L.vao);
        glBindBuffer(GL_ARRAY_BUFFER, L.vbo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, L.ibo);
        const GLsizei S = sizeof(GpuV);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, wp)));
        glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, vu)));
        glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, stq)));
        glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, lodq)));
        glVertexAttribIPointer(4, 4, GL_UNSIGNED_BYTE, S, reinterpret_cast<void*>(offsetof(GpuV, rgba)));
        glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, fog)));
        glVertexAttribIPointer(6, 2, GL_UNSIGNED_INT, S, reinterpret_cast<void*>(offsetof(GpuV, word)));
        glVertexAttribIPointer(7, 2, GL_UNSIGNED_INT, S, reinterpret_cast<void*>(offsetof(GpuV, state)));
        for (GLuint a = 0; a < 8; ++a) glEnableVertexAttribArray(a);
        glGenVertexArrays(1, &L.tvao);
        glGenBuffers(1, &L.tvbo);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &L.tvbo, "MRP world: meshes");
        glGenBuffers(1, &L.tibo);
        rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &L.tibo, "MRP world: meshes");
        glBindVertexArray(L.tvao);
        glBindBuffer(GL_ARRAY_BUFFER, L.tvbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(L.tverts.size() * sizeof(TVert)), L.tverts.data(), GL_STATIC_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, L.tibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(L.tidx.size() * sizeof(uint32_t)), L.tidx.data(), GL_STATIC_DRAW);
        const GLsizei T = sizeof(TVert);
        glVertexAttribIPointer(0, 4, GL_SHORT, T, reinterpret_cast<void*>(offsetof(TVert, pos)));
        glVertexAttribIPointer(1, 4, GL_SHORT, T, reinterpret_cast<void*>(offsetof(TVert, delta)));
        glVertexAttribIPointer(2, 4, GL_SHORT, T, reinterpret_cast<void*>(offsetof(TVert, uv)));
        glVertexAttribIPointer(3, 4, GL_UNSIGNED_BYTE, T, reinterpret_cast<void*>(offsetof(TVert, col)));
        for (GLuint a = 0; a < 4; ++a) glEnableVertexAttribArray(a);
        draw_ids_reserve(0);  // (the draw's index: g_draw_ids)
        glVertexAttribIPointer(8, 1, GL_UNSIGNED_INT, sizeof(uint32_t), nullptr);
        glVertexAttribDivisor(8, 1);
        glEnableVertexAttribArray(8);
        glBindVertexArray(0);
    }
#endif
    L.loaded = true;
    const double t_gpu = now_ms();
    static_level_build(g_slevel, *L.world);  // (the classes as the passes find them in EE memory)
#if defined(__WIIU__)
#ifdef RAC1_HAS_NATIVE_WORLD
    if (g_tables_due) g_tlevel = TfragLevel{}, g_tvs = TfragVsLevel{};  // (the last level's)
    else
#endif
    tfrag_level_build(g_tlevel, *L.world);   // (the tfrag images / plans from EE memory)
#ifdef RAC1_HAS_NATIVE_WORLD
    if (!g_tables_due)
#endif
    if (tfrag_vs_wanted()) tfrag_vs_build(g_tlevel, g_tvs);  // ((2026-10-30) the vertex shader's tables)
#else
    tfrag_level_build(g_tlevel, *L.world);   // (the tfrag images / plans from EE memory)
#endif
    const double t_ee = now_ms();
    if (world_renderer_level_get() == id && level_slot() >= 19) g_wkey[id] = world_cache_key();  // (a world section's: kept when left)
    g_tcols = TfragColours{};
    ++g_tcols_resets;
    if (mrp_rt_active()) mrp_rt_level(rt_gather(L));  // (Water Reflections (RT): the static world's acceleration structures)
    else mrp_rt_level_drop();                          // (the last level's freed; made at the frame the row turns an RT value on)
    L.reset_walker = true;
    size_t ns = 0, nt = 0;
    for (const auto& c : L.world->shrubs) ns += c.packets.size();
    for (const auto& c : L.world->ties) nt += c.packets.size();
    std::printf("[mrpw] level %d: %zu shrub classes (%zu packets), %zu tie classes (%zu packets), %zu tfrags; %zu / %zu / %zu textures in %zu arrays (%.0f ms)\n", id,
                L.world->shrubs.size(), ns, L.world->ties.size(), nt, L.world->tfrags.size(), L.tex[0].size(), L.tex[1].size(), L.tex[2].size(), L.buckets.size(), now_ms() - t0);
#if defined(__WIIU__)
    if (load_prof_on()) std::printf("[load] %s: %u MB in use\n", "the world's level assets", host_mem_mb());
#endif
    // (where the load's time went: a session's game world section's, and every level's - its start's stall, on the main thread)
    std::printf("[mrpw] level %d (%s): the world %.0f ms, its index %.0f, textures %.0f, templates and buffers %.0f, the EE tables %.0f, "
                    "the rest %.0f\n",
                    id, pf != nullptr && pf->ok ? "read on a worker before" : "read now", t_world - t0, t_index - t_world, t_tex - t_index, t_gpu - t_tex, t_ee - t_gpu,
                    now_ms() - t_ee);
}
#if defined(__WIIU__)
#ifdef RAC1_HAS_NATIVE_WORLD
bool prep_all_on();
bool tables_can_wait(int id) {
    static const bool off = (std::getenv("RAC1_NATIVE_TABLES") != nullptr && std::atoi(std::getenv("RAC1_NATIVE_TABLES")) != 0) ||
                            (std::getenv("RAC1_NATIVE_LEAN") != nullptr && std::atoi(std::getenv("RAC1_NATIVE_LEAN")) == 0);
    // (the flights and the title: their scenes are the game's, or their tables next to nothing; a level mod's meshes are the game's to draw)
    return !off && id >= 0 && id < 19 && level_slot() < 19 && prep_all_on() && native_world::draws_gx2();
}
void tables_make() {
    const double t0 = now_ms();
    g_tables_due = false;
    build_templates(g_level);
    ++g_level_loads;
    tfrag_level_build(g_tlevel, *g_level.world);
    if (tfrag_vs_wanted()) tfrag_vs_build(g_tlevel, g_tvs);
    g_tcols = TfragColours{};
    ++g_tcols_resets;
    std::printf("[mrpw] level %d: the tables of the game's own scene, asked for after all: %.0f ms\n", g_level.id, now_ms() - t0);
}
#endif
#endif

// ---- shaders -----------------------------------------------------------------------------------

const char* kVs = R"(#version 460 core
layout(location = 0) in vec4 aWorld;
layout(location = 1) in vec4 aVu;
layout(location = 2) in vec3 aStq;
layout(location = 3) in float aLodQ;
layout(location = 4) in uvec4 aRgba;
layout(location = 5) in float aFog;
layout(location = 6) in uvec2 aTex;    // the texture word, the array layer
layout(location = 7) in uvec2 aState;  // the GS state: draw_flags, FOGCOL
uniform int uMode;      // 0 the world renderers' projection (uVP), 1 the GS's frame
uniform mat4 uVP;
uniform vec4 uFrame;    // fb width, fb height, x scale, 0
uniform vec4 uXyOff;    // XYOFFSET x, y (1/16 px), depth a, depth b
uniform int uShell;     // Options > Graphics > Grass: the shell drawn (k + 256 n), a probe (< 0: sm_grass_probe), 0 the ground itself
)" RAC1_SHADOW_VS RAC1_NATURE_VS R"(
smooth out vec3 vStq;
noperspective out float vLodQ;
noperspective out vec4 vColor;
flat out vec4 vFlat;
noperspective out float vFog;
flat out uvec2 vTex;
flat out uvec2 vState;
#ifdef SH_PIXEL
smooth out vec3 vShNormal;  // the vertex's normal in the world, 0: none known (Per-Pixel Lighting)
noperspective out vec3 vShNormalG;  // the same as the game's colour goes between the vertices: for its own light in that colour
#endif
void main() {
    vTex = aTex;
    vState = aState;
#ifdef SH_PIXEL
    vShNormal = aVu.w == 0.0 ? aVu.xyz : vec3(0.0);  // (the tfrag compute program's; a CPU vertex has the GS's frame there)
    vShNormalG = vShNormal;
#endif
#ifdef SH_POINTS
    if (uShell != 0) {  // (a grass shell: the tfrags' grass alone, lifted, the rest behind the near plane; a probe: the tfrags near)
        vec4 wp = aWorld;
        if (!sh_shell(wp, aTex.x, uShell)) {
            vShWorld = vec3(0.0);
            gl_ClipDistance[0] = 1.0;
            gl_Position = vec4(0.0, 0.0, -2.0, 1.0);
            return;
        }
        gl_Position = sh_clip(uVP * wp);
    } else
#endif
    if (uMode == 0) {
        gl_Position = sh_clip(uVP * aWorld);
    } else {
        vShWorld = vec3(0.0);  // the GS's frame: x = X - XYOFFSET (px), depth a + b Z, as homogeneous coordinates with w (aVu = (X w, Y w, Z w, w))
        float w = aVu.w;
        float X1 = uFrame.x * 0.5;
        float sx = uFrame.z / X1, sy = 1.0 / (uFrame.y * 0.5);
        vec2 c = vec2(uXyOff.x / 16.0 + X1, uXyOff.y / 16.0 + uFrame.y * 0.5);
        float zc = 2.0 * (uXyOff.z * w + uXyOff.w * aVu.z) - w;
        gl_Position = vec4((aVu.x - c.x * w) * sx, -(aVu.y - c.y * w) * sy, zc, w);
    }
    vStq = aStq;
    vLodQ = aLodQ;
    vColor = vec4(aRgba) / 255.0;
    vFlat = vColor;
    vFog = aFog;
}
)";

// The GPU path (tie A, shrub A): the packet's kicked vertex (its sources: the template) evaluated as the CPU reference does
// (tie_kick / shrub_kick, src/formats/world_mrp.cpp) with the instance's rows, morph, lit colours, F
const char* kVsGpu = R"(#version 460 core
layout(location = 0) in ivec4 aPos;    // x, y, z, flags (1: a tie fat position, 2: a tie fat colour)
layout(location = 1) in ivec4 aDelta;  // a tie fat vertex's delta
layout(location = 2) in ivec4 aUv;     // s, t, q (shrub h) x 4096
layout(location = 3) in uvec4 aCol;    // colour indices (tie fat: c0, c1, c2)
layout(location = 8) in uint aDraw;    // the draw's index (its base instance: g_draw_ids)
struct Inst {
    mat4 clip;
    vec4 rows[4];
    vec4 morph;
    uvec4 info;  // colour first, F, alpha, kind (0 tie, 1 shrub)
};
layout(std430, binding = 0) readonly buffer Insts { Inst insts[]; };
layout(std430, binding = 1) readonly buffer Cols { uvec4 cols[]; };
layout(std430, binding = 2) readonly buffer Cmds { uvec4 cmds[]; };  // instance, texture word, layer, 0
layout(std430, binding = 3) readonly buffer RCols { uint rcols[]; };  // the resident lit colours: RGBA8 as the level's data holds them
#ifdef SH_PIXEL
layout(std430, binding = 5) readonly buffer RNorms { uint rnorms[]; };  // the resident colours' normals, in the world
vec3 rnorm(uint i) { return i < uint(rnorms.length()) ? vec3((ivec3(int(rnorms[i])) << ivec3(22, 12, 2)) >> 22) * (1.0 / 511.0) : vec3(0.0); }
#endif
uniform int uMode;
uniform vec4 uFrame;
uniform vec4 uXyOff;
)" RAC1_SHADOW_VS RAC1_NATURE_VS R"(
smooth out vec3 vStq;
noperspective out float vLodQ;
noperspective out vec4 vColor;
flat out vec4 vFlat;
noperspective out float vFog;
flat out uvec2 vTex;
flat out uvec2 vState;
#ifdef SH_PIXEL
smooth out vec3 vShNormal;  // the vertex's normal in the world, 0: none known (Per-Pixel Lighting)
noperspective out vec3 vShNormalG;  // the same as the game's colour goes between the vertices: for its own light in that colour
#endif
int ftoi4(float f) { return int(clamp(f * 16.0, -2147483648.0, 2147483520.0)); }
void main() {
    uvec4 cmd = cmds[2u * aDraw];
    vState = uvec2(cmd.w, cmds[2u * aDraw + 1u].x);
    Inst I = insts[cmd.x];
    vTex = cmd.yz;
    // the position: tie fat (delta x morph) + base
    vec3 P = vec3(aPos.xyz);
    if ((aPos.w & 1) != 0) {
        precise vec3 d = vec3(aDelta.xyz) * I.morph.x;
        P = d + vec3(aPos.xyz);
    }
    precise vec4 p = I.rows[3];
    p = p + I.rows[0] * P.x;
    p = p + I.rows[1] * P.y;
    p = p + I.rows[2] * P.z;
    float Q = 1.0 / p.w;
    vec3 uv = vec3(aUv.xyz) * (1.0 / 4096.0);
    // the colour: tie dinky the lit colour's bytes, tie fat ((C1 0.5 + C2 0.5) morph.w + C0 morph.z), shrub the colour and the instance's alpha
    uvec4 c;
    uint first = I.info.x;
    uint kind = I.info.w & 1u;
    bool resident = (I.info.w & 2u) != 0u;
    if (kind == 0u) {
        // (a resident colour is the byte VU1 memory holds as 2^23 + byte after the UNPACK's STMOD row 0x4b000000)
        uvec4 c0 = resident ? (uvec4(rcols[first + aCol.x]) >> uvec4(0u, 8u, 16u, 24u) & 0xffu) | 0x4b000000u : cols[first + aCol.x];
        if ((aPos.w & 2) != 0) {
            uvec4 c1 = resident ? (uvec4(rcols[first + aCol.y]) >> uvec4(0u, 8u, 16u, 24u) & 0xffu) | 0x4b000000u : cols[first + aCol.y];
            uvec4 c2 = resident ? (uvec4(rcols[first + aCol.z]) >> uvec4(0u, 8u, 16u, 24u) & 0xffu) | 0x4b000000u : cols[first + aCol.z];
            for (int l = 0; l < 4; ++l) {
                precise float a = uintBitsToFloat(c1[l]) * 0.5;
                a = a + uintBitsToFloat(c2[l]) * 0.5;
                precise float b = uintBitsToFloat(c0[l]) * I.morph.z;
                precise float r = a * I.morph.w;
                r = r + b;
                c[l] = floatBitsToUint(r) & 0xffu;
            }
        } else {
            c = c0 & 0xffu;
        }
    } else if (resident) {
        c = uvec4(uvec3(rcols[first + aCol.x]) >> uvec3(0u, 8u, 16u) & 0xffu, I.info.z);
    } else {
        c = uvec4(cols[first + aCol.x].xyz & 0xffu, I.info.z);
    }
#ifdef SH_PIXEL
    vShNormal = vec3(0.0);
    if (resident) {
        vShNormal = rnorm(first + aCol.x);
        if (kind == 0u && (aPos.w & 2) != 0) vShNormal = ((rnorm(first + aCol.y) + rnorm(first + aCol.z)) * (0.5 * I.morph.w) + vShNormal * I.morph.z) / 256.0;  // (the weights: of 256)
    }
    vShNormalG = vShNormal;
#endif
    vColor = vec4(c) / 255.0;
    vFlat = vColor;
    vFog = float(I.info.y);
    vStq = uv;  // ((s, t, q) Q: undivided by Q = 1 / w)
    vLodQ = uv.z * Q;
    if (uMode == 0) {
        gl_Position = sh_clip(I.clip * vec4(P, 1.0));
    } else {
        vShWorld = vec3(0.0);  // the GS's frame from the kicked coordinates (FTOI4, 16 bits; Z 24 bits)
        float w = p.w;
        float X = float(ftoi4(p.x * Q) & 0xffff) / 16.0, Y = float(ftoi4(p.y * Q) & 0xffff) / 16.0;
        float Z = float((ftoi4(p.z * Q) >> 4) & 0xffffff);
        float X1 = uFrame.x * 0.5;
        float sx = uFrame.z / X1, sy = 1.0 / (uFrame.y * 0.5);
        vec2 cc = vec2(uXyOff.x / 16.0 + X1, uXyOff.y / 16.0 + uFrame.y * 0.5);
        float zc = (2.0 * (uXyOff.z + uXyOff.w * Z) - 1.0) * w;
        gl_Position = vec4((X - cc.x) * w * sx, -(Y - cc.y) * w * sy, zc, w);
    }
}
)";

// the GS's texture functions, alpha test (its AFAIL modes by two passes: uAtPass 1 the pixels that pass, 2 those that fail),
// the GS's mip level from Q (TEX1 LCM / L / K, MXL) or the GPU's over every mip, the fog (as the MRP mobys')
const std::string kFsText = R"(#version 460 core
#extension GL_KHR_shader_subgroup_ballot : require
smooth in vec3 vStq;
noperspective in float vLodQ;
noperspective in vec4 vColor;
flat in vec4 vFlat;
noperspective in float vFog;
flat in uvec2 vTex;
flat in uvec2 vState;  // the GS state as data: x = TME | IIP << 1 | FGE << 2 | the alpha test's mode << 3 | ATST << 4 | AREF << 8 | texture unit << 16, y = FOGCOL
uniform sampler2DArray uTexs[16];
uniform int uAtPass, uMipMode, uShade, uFge;
uniform int uShell;  // (a grass shell: k + 256 n)
uniform vec3 uFogCol;  // (FOGCOL: per batch, RKey; as a uniform the fog's arithmetic compiles as before bit for bit)
)" + mrp_shadow_fs() + R"(
#ifdef SH_PIXEL
smooth in vec3 vShNormal;
noperspective in vec3 vShNormalG;
)"
#include <model_light_glsl.inc>
    + std::string(rac::look::glsl::kLightWorldNormal) + R"(
#endif
out vec4 FragColor;
void main() {
    sh_prepare();
#ifdef SH_PIXEL
    px_world();
#endif
    uint fl = vState.x;
    int uTme = int(fl & 1u), uIip = int((fl >> 1) & 1u), uAte = int((fl >> 3) & 1u), uAtst = int((fl >> 4) & 7u), uAref = int((fl >> 8) & 0xffu);
    uint unit = (fl >> 16) & 15u;  // (the CPU path's 0, the GPU path's from its draw command: one per primitive, not per wave)
#ifdef SH_POINTS
    if (uShPass == 1 && uAte == 0) return;  // (a caster without the alpha test: its depth alone, no texture read)
#endif
    vec4 c = uIip != 0 ? vColor : vFlat;
#ifdef SH_POINTS
    vec3 c_game = c.rgb;  // (the game's colour: an emissive texel's, sh_emissive)
    // (Options > Graphics > Grass: a shell's blade here, -1 none; a shell's pixel without one and a probe's are not lit)
    float gk = uShell > 0 ? sm_grass((vTex.x >> 24) & 255u, uShell & 255, uShell >> 8) : 1.0;
    if (uShell >= 0 && gk >= 0.0) {
        c.rgb = sh_apply(c.rgb);
        c.rgb = sh_points(c.rgb);  // (the game's point lights per pixel; the lighting's variant only)
    }
#else
    c.rgb = sh_apply(c.rgb);
#endif
    vec4 o = c;
    uint w = vTex.x;
    float uLayer = float(vTex.y);
    if (uTme != 0) {
        vec2 st = vStq.xy / vStq.z;
#ifdef SH_POINTS
        st = sh_mat_uv(st, (w >> 24) & 255u);  // (lava, mud, quicksand: the slow flow)
#endif
        vec4 t;
        if ((w & 1u) != 0u) {
            t = vec4(128.0 / 255.0);
        } else {
            int mips = int((w >> 22) & 3u) + 1;
            // (a multi-draw's fragments of several draws share a wave, their units may differ: each unit the wave holds
            // sampled in turn with an index uniform over the subgroup; a quad is one primitive's, so its derivatives stay its own)
            t = vec4(0.0);
            for (uint wl = 0u; wl < 16u; ++wl) {  // (16 units at most: bounded, a driver that runs it wrong cannot hang the GPU, #113)
                uint u = subgroupBroadcastFirst(unit);
                if (u != unit) continue;
                if (uMipMode == 0) {
                    int mxl = int((w >> 4) & 7u), lcm = int((w >> 7) & 1u), L = int((w >> 8) & 3u);
                    float K = float((int(w >> 10) << 20) >> 20) / 16.0;
                    float lod = lcm != 0 ? K : log2(1.0 / max(abs(vLodQ), 1e-20)) * float(1 << L) + K;
                    int level = lod <= 0.0 ? 0 : min(int(floor(lod + 0.5)), mxl);
                    level = min(level, mips - 1);
                    t = textureLod(uTexs[u], vec3(st, uLayer), float(level));
                } else {
                    float lod = clamp(textureQueryLod(uTexs[u], st).y, 0.0, float(mips - 1));
                    t = textureLod(uTexs[u], vec3(st, uLayer), lod);
                }
                break;
            }
        }
        uint tfx = (w >> 1) & 3u, tcc = (w >> 3) & 1u;
        if (tfx == 0u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0); o.a = tcc != 0u ? t.a * c.a * (255.0 / 128.0) : c.a; }
        else if (tfx == 1u) { o.rgb = t.rgb; o.a = tcc != 0u ? t.a : c.a; }
        else if (tfx == 2u) { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a + c.a : c.a; }
        else { o.rgb = t.rgb * c.rgb * (255.0 / 128.0) + c.a; o.a = tcc != 0u ? t.a : c.a; }
#ifdef SH_POINTS
        if (uShell >= 0) {
            o.rgb = sh_emissive(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, (w >> 24) & 255u);  // (the word's bits 24..31)
            o.rgb = sh_material(o.rgb, tfx == 1u ? t.rgb : t.rgb * c_game * (255.0 / 128.0), t.rgb, tfx == 1u ? vec3(1.0) : c.rgb * (255.0 / 128.0), (w >> 24) & 255u);
        }
        if (uShell > 0) {  // (Options > Graphics > Grass: a shell's blade, or nothing)
            if (gk < 0.0) discard;
            o.rgb *= gk;
        }
#endif
        if (uShade == 2) o.rgb = t.rgb;
    }
#ifdef SH_POINTS
    if (uShell < 0 && !sm_grass_probe((w >> 24) & 255u, min(o.a * (255.0 / 128.0), 1.0), uShell)) discard;  // (the grass's stencil)
#endif
    if (uShade == 1) o.rgb = c.rgb;
    else if (uShade == 3) o.rgb = vec3(0.8);
    o = clamp(o, 0.0, 1.0);
    if (uFge != 0) {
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
        if (uShPass == 1 && !pass) discard;  // (the shadow map: the cut-outs' passing pixels cast)
        if (uAtPass == 1 && !pass) discard;  // (uAte: the draw's mode - the test on and its failing pixels treated apart)
        if (uAtPass == 2 && pass) discard;
    }
    FragColor = vec4(o.rgb, min(o.a * (255.0 / 128.0), 1.0));
}
)";
const char* const kFs = kFsText.c_str();

// orig: (host) the modern lighting's second pass of an alpha-tested batch (AFAIL RGB_ONLY: its failing pixels, no depth written)
// tested LESS where the GS's test is GEQUAL (the host's LEQUAL): the pixels where the batch's first pass wrote its own depth -
// those the second pass discards (their alpha passes) - not shaded again, the driver's early depth test leaving them out. Only a
// failing pixel lying exactly on another surface's depth is lost (a few pixels in a million: docs/performance.md). 0: LEQUAL, as
// the original lighting keeps it (RAC1_MRPW_P2_LESS)
const bool g_p2_less = [] {
    const char* e = std::getenv("RAC1_MRPW_P2_LESS");
    return e == nullptr || std::atoi(e) != 0;
}();
GLuint g_prog = 0, g_prog_gpu = 0;
GLuint g_prog_l = 0, g_prog_gpu_l = 0;  // the modern lighting's variants (SH_POINTS)
GLuint g_prog_e = 0, g_prog_gpu_e = 0;  // the shadow pass's depth-only variants (early fragment tests: the opaque batches)
// (host, RAC1_PERF_OPAQUE) the view's first pass of the draws no pixel of which fails the alpha test (the base program's and the
// modern lighting's; OpenGL: their late depth test, see init_gl)
GLuint g_prog_o = 0, g_prog_gpu_o = 0, g_prog_o_l = 0, g_prog_gpu_o_l = 0;
int perf_opaque();
GLuint g_ssbo[3] = {}, g_indirect = 0;
// the resident lit colours (mrp_world_static.h): the mirror the worker keeps, its GL buffer
ResidentColours g_rcols;
GLuint g_rcol_buf = 0;
size_t g_rcol_size = 0;
const bool g_static_on = [] {
    const char* e = std::getenv("RAC1_MRPW_STATIC");
    return e == nullptr || std::atoi(e) != 0;
}();
GLuint g_samplers[2][16] = {};
using PfnMultiDrawElementsIndirect = void(APIENTRYP)(GLenum, GLenum, const void*, GLsizei, GLsizei);
PfnMultiDrawElementsIndirect p_multi_draw_elements_indirect = nullptr;
constexpr GLenum kGlShaderStorageBuffer = 0x90D2, kGlDrawIndirectBuffer = 0x8F3F;
struct Loc {
    GLint mode, vp, frame, xyoff, tex, word, layer, tme, iip, ate, atst, aref, atpass, mip, shade, fge, fogcol, u8, shell;
    ShadowLocs sh;  // (the modern lighting, mrp_lighting.h)
} g_loc{}, g_loc_gpu{}, g_loc_l{}, g_loc_gpu_l{}, g_loc_e{}, g_loc_gpu_e{}, g_loc_o{}, g_loc_gpu_o{}, g_loc_o_l{}, g_loc_gpu_o_l{};
// the lighting's variants with the lights per pixel (Per-Pixel Lighting), made when first asked for
struct PixelProgs {
    bool tried = false;
    GLuint prog = 0, prog_gpu = 0, prog_o = 0, prog_gpu_o = 0;
    Loc loc{}, loc_gpu{}, loc_o{}, loc_gpu_o{};
} g_px;
bool pixel_programs();
// (the resident colours' normals: the level and tables they were made for, the GL buffer)
struct ResidentNormals {
    uint32_t gen = 0;  // (StaticLevel::gen; 0: none)
    ColourSource src{};
    GLuint buf = 0;
    vk::GpuBuffer vk_buf{};
} g_rnorm;
// orig: (host) the draw's programs swapped for the lighting's variants while it is on (restored at the scope's end)
// (`pixel`, Per-Pixel Lighting: the variants with the lights per pixel, put in the lighting's variants' place meanwhile)
struct VariantScope {
    bool on = false, px = false;
    explicit VariantScope(bool want, bool pixel = false) {
        if (want && g_prog_l != 0 && g_prog_gpu_l != 0) {
            on = true;
            px = pixel && pixel_programs();
            if (px) swap_pixel();
            swap_all();
        }
    }
    ~VariantScope() {
        if (on) swap_all();
        if (px) swap_pixel();
    }
    static void swap_pixel() {
        std::swap(g_prog_l, g_px.prog);
        std::swap(g_prog_gpu_l, g_px.prog_gpu);
        std::swap(g_loc_l, g_px.loc);
        std::swap(g_loc_gpu_l, g_px.loc_gpu);
        std::swap(g_prog_o_l, g_px.prog_o);
        std::swap(g_prog_gpu_o_l, g_px.prog_gpu_o);
        std::swap(g_loc_o_l, g_px.loc_o);
        std::swap(g_loc_gpu_o_l, g_px.loc_gpu_o);
    }
    static void swap_all() {
        std::swap(g_prog, g_prog_l);
        std::swap(g_prog_gpu, g_prog_gpu_l);
        std::swap(g_loc, g_loc_l);
        std::swap(g_loc_gpu, g_loc_gpu_l);
        std::swap(g_prog_o, g_prog_o_l);
        std::swap(g_prog_gpu_o, g_prog_gpu_o_l);
        std::swap(g_loc_o, g_loc_o_l);
        std::swap(g_loc_gpu_o, g_loc_gpu_o_l);
    }
};

// Whether the driver runs subgroupBroadcastFirst in a fragment shader (GL_KHR_shader_subgroup: its stages and its features; a
// driver may have it in compute shaders only). Without it kFs compares its unit with each of the 16 instead: the same picture,
// up to 16 turns a fragment. RAC1_GL_BALLOT=0: as without it (testing)
bool gl_ballot() {
    static const bool on = [] {
        if (const char* e = std::getenv("RAC1_GL_BALLOT"); e != nullptr && e[0] == '0') return false;
        if (glfwExtensionSupported("GL_KHR_shader_subgroup") != GLFW_TRUE) return false;
        constexpr GLenum kStages = 0x9533, kFeatures = 0x9534;  // GL_SUBGROUP_SUPPORTED_STAGES_KHR, GL_SUBGROUP_SUPPORTED_FEATURES_KHR
        GLint stages = 0, features = 0;
        glGetIntegerv(kStages, &stages);
        glGetIntegerv(kFeatures, &features);
        return (stages & 0x2) != 0 && (features & 0x8) != 0;  // GL_FRAGMENT_SHADER_BIT, GL_SUBGROUP_FEATURE_BALLOT_BIT_KHR
    }();
    return on;
}

GLuint compile(GLenum type, const char* src) {
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[8192];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrpw] the %s shader did not compile: %s\n", type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
    }
    return s;
}

// (`variant` the modern lighting's program, SH_POINTS defined: its point lights; the original program's code - its
// rounding - left as it was)
// (`pixel`: the modern lighting's with the lights per pixel, SH_PIXEL)
GLuint link(const char* vsrc, bool variant = false, bool early = false, bool pixel = false) {
    auto src = [variant, early, pixel](const char* s) {
        std::string t = s;
        const std::string v = "#version 460 core\n";
        if (variant && t.compare(0, v.size(), v) == 0) t.insert(v.size(), pixel ? "#define SH_POINTS 1\n#define SH_PIXEL 1\n" : "#define SH_POINTS 1\n");
        // (the shadow pass's depth-only variant: the depth test and write before the fragment shader - an opaque caster's fragments
        // hidden by nearer ones not run; its draws have no alpha test, the shader leaves at once)
        if (early && s == kFs) t.insert(t.find("smooth in vec3 vStq"), "layout(early_fragment_tests) in;\n");
        if (s == kFs && !gl_ballot()) {
            for (const auto& [from, to] : {std::pair<std::string, std::string>{"#extension GL_KHR_shader_subgroup_ballot : require\n", ""},
                                           {"subgroupBroadcastFirst(unit)", "wl"}})
                if (const size_t at = t.find(from); at != std::string::npos) t.replace(at, from.size(), to);
        }
        return t;
    };
    const std::string vss = src(vsrc), fss = src(kFs);
    const GLuint vs = compile(GL_VERTEX_SHADER, vss.c_str()), fs = compile(GL_FRAGMENT_SHADER, fss.c_str());
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {  // (#113: a driver may refuse a program - too many uniform components -: said, never drawn with)
        char log[8192];
        glGetProgramInfoLog(prog, sizeof log, nullptr, log);
        std::fprintf(stderr, "[mrpw] the world's program (%s, %s%s) did not link, %s: %s\n", vsrc == kVs ? "the CPU path" : "the GPU path",
                     variant ? "the modern lighting's variant" : "the base program", early ? ", depth only" : "",
                     variant ? "the world drawn without the modern lighting's variant" : "the MRP world off", log);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}
Loc locs(GLuint prog);
// orig: (host) see g_px
bool pixel_programs() {
    if (!g_px.tried) {
        g_px.tried = true;
        const GLuint p[4] = {link(kVs, true, false, true), link(kVsGpu, true, false, true), g_prog_o_l != 0 ? link(kVs, true, false, true) : 0,
                             g_prog_gpu_o_l != 0 ? link(kVsGpu, true, false, true) : 0};
        if (p[0] == 0 || p[1] == 0 || (g_prog_o_l != 0 && (p[2] == 0 || p[3] == 0))) return false;
        g_px.prog = p[0];
        g_px.prog_gpu = p[1];
        g_px.prog_o = p[2];
        g_px.prog_gpu_o = p[3];
        g_px.loc = locs(p[0]);
        g_px.loc_gpu = locs(p[1]);
        if (p[2] != 0) g_px.loc_o = locs(p[2]);
        if (p[3] != 0) g_px.loc_gpu_o = locs(p[3]);
    }
    return g_px.prog != 0;
}
Loc locs(GLuint prog) {
    Loc l;
    l.mode = glGetUniformLocation(prog, "uMode");
    l.vp = glGetUniformLocation(prog, "uVP");
    l.frame = glGetUniformLocation(prog, "uFrame");
    l.xyoff = glGetUniformLocation(prog, "uXyOff");
    l.tex = glGetUniformLocation(prog, "uTexs");
    l.word = glGetUniformLocation(prog, "uWord");
    l.layer = glGetUniformLocation(prog, "uLayer");
    l.tme = glGetUniformLocation(prog, "uTme");
    l.iip = glGetUniformLocation(prog, "uIip");
    l.ate = glGetUniformLocation(prog, "uAte");
    l.atst = glGetUniformLocation(prog, "uAtst");
    l.aref = glGetUniformLocation(prog, "uAref");
    l.atpass = glGetUniformLocation(prog, "uAtPass");
    l.mip = glGetUniformLocation(prog, "uMipMode");
    l.shade = glGetUniformLocation(prog, "uShade");
    l.fge = glGetUniformLocation(prog, "uFge");
    l.fogcol = glGetUniformLocation(prog, "uFogCol");
    l.u8 = glGetUniformLocation(prog, "uU8");
    l.shell = glGetUniformLocation(prog, "uShell");
    l.sh = mrp_lighting_locs(prog);
    return l;
}

struct WorldVkPush {
    float uVP[16];
    float uFrame[4];
    float uXyOff[4];
    float uFogCol_Pad[4];  // (w: uAtPass's bits, set_at_pass)
    int32_t uMode;
    int32_t uMipMode;
    int32_t uShade;
    int32_t uFge;
    void set_at_pass(int32_t pass) { std::memcpy(&uFogCol_Pad[3], &pass, sizeof pass); }
    // (Options > Graphics > Grass: the shell drawn, k + 256 n, in the frame's spare w - 0.0f's bits: none; the shader's uShell)
    void set_shell(int32_t shell) { std::memcpy(&uFrame[3], &shell, sizeof shell); }
};
// (128 bytes, the least maxPushConstantsSize a device may have - Intel's: 144 overran it, GitHub issue #113)
static_assert(sizeof(WorldVkPush) == 128);

struct WorldVkPipeKey {
    bool gpu = false;
    bool lit = false;
    bool early = false;
    bool caster = false;
    bool pixel = false;  // (Per-Pixel Lighting: the lit programs' variants)
    bool depth_clamp = false;
    bool depth_test = false;
    bool depth_write = false;
    VkCompareOp depth_compare = VK_COMPARE_OP_ALWAYS;
    uint8_t color_mask = 0xF;
    uint64_t prim = 0;
    uint64_t alpha = 0;
    VkFormat color_fmt = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormat depth_fmt = VK_FORMAT_D32_SFLOAT_S8_UINT;
    bool has_stencil = true;
    uint8_t grass = 0;  // (Options > Graphics > Grass: 1 / 2 a probe setting / clearing the stencil, 3 the shells tested on it)
    bool operator==(const WorldVkPipeKey& o) const {
        return gpu == o.gpu && lit == o.lit && early == o.early && caster == o.caster && pixel == o.pixel &&
               depth_clamp == o.depth_clamp && depth_test == o.depth_test && depth_write == o.depth_write &&
               depth_compare == o.depth_compare && color_mask == o.color_mask &&
               prim == o.prim && alpha == o.alpha && color_fmt == o.color_fmt &&
               depth_fmt == o.depth_fmt && has_stencil == o.has_stencil && grass == o.grass;
    }
};

struct WorldVkPipeKeyHash {
    size_t operator()(const WorldVkPipeKey& k) const {
        size_t h = std::hash<uint64_t>{}(k.prim ^ (k.alpha * 0x9e3779b97f4a7c15ULL));
        uint32_t flags = (k.gpu ? 1u : 0u) | (k.lit ? 2u : 0u) | (k.early ? 4u : 0u) |
                         (k.caster ? 8u : 0u) | (k.depth_clamp ? 16u : 0u) |
                         (k.depth_test ? 32u : 0u) | (k.depth_write ? 64u : 0u) |
                         (static_cast<uint32_t>(k.depth_compare) << 7) |
                         (static_cast<uint32_t>(k.color_mask) << 11) |
                         (static_cast<uint32_t>(k.color_fmt) << 15) |
                         (static_cast<uint32_t>(k.depth_fmt) << 23) |
                         (k.has_stencil ? (1u << 31) : 0u);
        h ^= std::hash<uint32_t>{}(flags) + 0x9e3779b9 + (h << 6) + (h >> 2);
        return h ^ (static_cast<size_t>(k.grass) << 40) ^ (static_cast<size_t>(k.pixel) << 43);
    }
};

struct VkWorldState {
    bool inited = false;
    VkDescriptorSetLayout set0_layout = VK_NULL_HANDLE;
    VkPipelineLayout pipe_layout = VK_NULL_HANDLE;
    VkShaderModule vs = VK_NULL_HANDLE;
    VkShaderModule vs_gpu = VK_NULL_HANDLE;
    VkShaderModule fs = VK_NULL_HANDLE;
    VkShaderModule vs_lit = VK_NULL_HANDLE;
    VkShaderModule vs_gpu_lit = VK_NULL_HANDLE;
    VkShaderModule fs_lit = VK_NULL_HANDLE;
    VkShaderModule fs_early = VK_NULL_HANDLE;
    VkShaderModule px_vs = VK_NULL_HANDLE, px_vs_gpu = VK_NULL_HANDLE, px_fs = VK_NULL_HANDLE, px_fs_early = VK_NULL_HANDLE;  // (Per-Pixel Lighting)
    VkShaderModule fs_early_base = VK_NULL_HANDLE;  // (RAC1_PERF_OPAQUE: the base program's early fragment tests)
    VkSampler samplers[2][16]{};
    std::unordered_map<WorldVkPipeKey, VkPipeline, WorldVkPipeKeyHash> pipelines;
    vk::RingAlloc cpu_vbo_alloc{};
    vk::RingAlloc cpu_ibo_alloc{};
    vk::RingAlloc insts_alloc{};
    vk::RingAlloc cols_alloc{};
    vk::RingAlloc cmds_alloc{};
    vk::RingAlloc rcols_alloc{};
    vk::RingAlloc indirect_alloc{};
    // (RAC1_PERF_RCOL_KEEP) the resident colours in a buffer per frame in flight, kept from frame to frame: a slot is written
    // with the changes since it was last written (upload_resident_colours), not the whole mirror into the ring each frame
    vk::GpuBuffer rcol_buf[vk::kFramesInFlight]{};
    uint64_t rcol_at[vk::kFramesInFlight]{};  // (the upload a slot holds, 0: none)
    uint64_t rcol_seq = 0;                     // (the uploads so far)
    std::vector<std::pair<uint32_t, uint32_t>> rcol_prev_dirty;  // (the last upload's changes)
    std::vector<uint32_t> rcol_prev_words;
} g_vk_world;
struct RcolKeepStats {
    uint64_t uploads = 0, whole = 0, checked = 0, differing = 0;
} g_rcol_keep;

void shutdown_vk_world() {
    VkDevice dev = vk::device();
    if (dev != VK_NULL_HANDLE) {
        for (auto& kv : g_vk_world.pipelines) {
            if (kv.second != VK_NULL_HANDLE) vkDestroyPipeline(dev, kv.second, nullptr);
        }
        g_vk_world.pipelines.clear();
        auto destroy_mod = [&](VkShaderModule& m) {
            if (m != VK_NULL_HANDLE) {
                vkDestroyShaderModule(dev, m, nullptr);
                m = VK_NULL_HANDLE;
            }
        };
        destroy_mod(g_vk_world.vs);
        destroy_mod(g_vk_world.vs_gpu);
        destroy_mod(g_vk_world.fs);
        destroy_mod(g_vk_world.vs_lit);
        destroy_mod(g_vk_world.vs_gpu_lit);
        destroy_mod(g_vk_world.fs_lit);
        destroy_mod(g_vk_world.fs_early);
        for (VkShaderModule* m : {&g_vk_world.px_vs, &g_vk_world.px_vs_gpu, &g_vk_world.px_fs, &g_vk_world.px_fs_early}) destroy_mod(*m);
        destroy_mod(g_vk_world.fs_early_base);
        if (g_vk_world.pipe_layout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(dev, g_vk_world.pipe_layout, nullptr);
            g_vk_world.pipe_layout = VK_NULL_HANDLE;
        }
        if (g_vk_world.set0_layout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(dev, g_vk_world.set0_layout, nullptr);
            g_vk_world.set0_layout = VK_NULL_HANDLE;
        }
    }
    for (vk::GpuBuffer& b : g_vk_world.rcol_buf) vk::destroy_buffer_now(b);
    vk::destroy_buffer_now(g_rnorm.vk_buf);
    g_rnorm.gen = 0;
    free_level(g_level);
    g_vk_world = VkWorldState{};
}

bool init_vk_world() {
    if (g_vk_world.inited) return true;
    VkDevice dev = vk::device();
    if (dev == VK_NULL_HANDLE) return false;

    VkDescriptorSetLayoutBinding b[6]{};
    for (uint32_t i = 0; i < 4; ++i) {
        b[i].binding = i;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    b[4].binding = 4;
    b[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b[4].descriptorCount = 16;
    b[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    b[5].binding = 5;  // (Per-Pixel Lighting: the resident colours' normals)
    b[5].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b[5].descriptorCount = 1;
    b[5].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutCreateInfo slci{};
    slci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    slci.bindingCount = 6;
    slci.pBindings = b;
    if (vkCreateDescriptorSetLayout(dev, &slci, nullptr, &g_vk_world.set0_layout) != VK_SUCCESS) return false;

    VkDescriptorSetLayout set_layouts[2] = {
        g_vk_world.set0_layout,
        reinterpret_cast<VkDescriptorSetLayout>(mrp_lighting_vk_set_layout()),
    };
    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = sizeof(WorldVkPush);

    VkPipelineLayoutCreateInfo plci{};
    plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 2;
    plci.pSetLayouts = set_layouts;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(dev, &plci, nullptr, &g_vk_world.pipe_layout) != VK_SUCCESS) return false;

    g_vk_world.vs = vk::create_shader_module(vk::shaders::kMrpWorldVs, sizeof(vk::shaders::kMrpWorldVs));
    g_vk_world.vs_gpu = vk::create_shader_module(vk::shaders::kMrpWorldGpuVs, sizeof(vk::shaders::kMrpWorldGpuVs));
    g_vk_world.fs = vk::create_shader_module(vk::shaders::kMrpWorldFs, sizeof(vk::shaders::kMrpWorldFs));
    g_vk_world.vs_lit = vk::create_shader_module(vk::shaders::kMrpWorldLitVs, sizeof(vk::shaders::kMrpWorldLitVs));
    g_vk_world.vs_gpu_lit = vk::create_shader_module(vk::shaders::kMrpWorldGpuLitVs, sizeof(vk::shaders::kMrpWorldGpuLitVs));
    g_vk_world.fs_lit = vk::create_shader_module(vk::shaders::kMrpWorldLitFs, sizeof(vk::shaders::kMrpWorldLitFs));
    g_vk_world.fs_early = vk::create_shader_module(vk::shaders::kMrpWorldEarlyFs, sizeof(vk::shaders::kMrpWorldEarlyFs));
    g_vk_world.px_vs = vk::create_shader_module(vk::shaders::kMrpWorldPixelVs, sizeof(vk::shaders::kMrpWorldPixelVs));
    g_vk_world.px_vs_gpu = vk::create_shader_module(vk::shaders::kMrpWorldGpuPixelVs, sizeof(vk::shaders::kMrpWorldGpuPixelVs));
    g_vk_world.px_fs = vk::create_shader_module(vk::shaders::kMrpWorldPixelFs, sizeof(vk::shaders::kMrpWorldPixelFs));
    g_vk_world.px_fs_early = vk::create_shader_module(vk::shaders::kMrpWorldPixelEarlyFs, sizeof(vk::shaders::kMrpWorldPixelEarlyFs));
    g_vk_world.fs_early_base = vk::create_shader_module(vk::shaders::kMrpWorldEarlyBaseFs, sizeof(vk::shaders::kMrpWorldEarlyBaseFs));

    for (int mm = 0; mm < 2; ++mm) {
        for (uint32_t s = 0; s < 16; ++s) {
            const VkFilter mag = (s & 1) != 0 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
            const VkFilter min = (mm != 0 || (s & 2) != 0) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
            const VkSamplerMipmapMode mip = mm == 0 ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR;
            const VkSamplerAddressMode ws = (s & 4) != 0 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            const VkSamplerAddressMode wt = (s & 8) != 0 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            g_vk_world.samplers[mm][s] = vk::get_sampler(min, mag, ws, wt, false, VK_COMPARE_OP_ALWAYS, mm != 0 ? 16.0f : 1.0f, mip, 16.0f);
        }
    }
    vk::register_shutdown_callback(shutdown_vk_world);
    g_vk_world.inited = true;
    return true;
}

VkPipeline get_world_vk_pipeline(const WorldVkPipeKey& k) {
    auto it = g_vk_world.pipelines.find(k);
    if (it != g_vk_world.pipelines.end()) return it->second;

    vk::GraphicsPipelineDesc ci{};
    ci.layout = g_vk_world.pipe_layout;
    if (k.early && !k.lit && !k.caster) {  // (RAC1_PERF_OPAQUE: the base program's first pass of opaque draws)
        ci.vs = k.gpu ? g_vk_world.vs_gpu : g_vk_world.vs;
        ci.fs = g_vk_world.fs_early_base;
    } else if (k.early) {
        ci.vs = k.gpu ? g_vk_world.vs_gpu_lit : g_vk_world.vs_lit;
        ci.fs = g_vk_world.fs_early;
    } else if (k.lit) {
        ci.vs = k.gpu ? g_vk_world.vs_gpu_lit : g_vk_world.vs_lit;
        ci.fs = g_vk_world.fs_lit;
    } else {
        ci.vs = k.gpu ? g_vk_world.vs_gpu : g_vk_world.vs;
        ci.fs = g_vk_world.fs;
    }

    if (k.pixel && k.lit && !k.caster) {
        ci.vs = k.gpu ? g_vk_world.px_vs_gpu : g_vk_world.px_vs;
        ci.fs = k.early ? g_vk_world.px_fs_early : g_vk_world.px_fs;
    }

    if (k.gpu) {
        VkVertexInputBindingDescription bind{};
        bind.binding = 0;
        bind.stride = sizeof(TVert);
        bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        ci.vertex_bindings = {bind};
        ci.vertex_attribs = {
            {0, 0, VK_FORMAT_R16G16B16A16_SINT, static_cast<uint32_t>(offsetof(TVert, pos))},
            {1, 0, VK_FORMAT_R16G16B16A16_SINT, static_cast<uint32_t>(offsetof(TVert, delta))},
            {2, 0, VK_FORMAT_R16G16B16A16_SINT, static_cast<uint32_t>(offsetof(TVert, uv))},
            {3, 0, VK_FORMAT_R8G8B8A8_UINT, static_cast<uint32_t>(offsetof(TVert, col))},
        };
    } else {
        VkVertexInputBindingDescription bind{};
        bind.binding = 0;
        bind.stride = sizeof(GpuV);
        bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        ci.vertex_bindings = {bind};
        ci.vertex_attribs = {
            {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<uint32_t>(offsetof(GpuV, wp))},
            {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<uint32_t>(offsetof(GpuV, vu))},
            {2, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(GpuV, stq))},
            {3, 0, VK_FORMAT_R32_SFLOAT, static_cast<uint32_t>(offsetof(GpuV, lodq))},
            {4, 0, VK_FORMAT_R8G8B8A8_UINT, static_cast<uint32_t>(offsetof(GpuV, rgba))},
            {5, 0, VK_FORMAT_R32_SFLOAT, static_cast<uint32_t>(offsetof(GpuV, fog))},
            {6, 0, VK_FORMAT_R32G32_UINT, static_cast<uint32_t>(offsetof(GpuV, word))},
            {7, 0, VK_FORMAT_R32G32_UINT, static_cast<uint32_t>(offsetof(GpuV, state))},
        };
    }

    ci.cull_mode = VK_CULL_MODE_NONE;
    ci.depth_clamp = k.depth_clamp;
    ci.depth_test = k.depth_test;
    ci.depth_write = k.depth_write;
    ci.depth_compare = k.depth_compare;
    if (k.caster) {
        ci.depth_bias_enable = true;
        ci.depth_bias_constant = 2.0f;
        ci.depth_bias_slope = 1.5f;
    }
    if (k.grass != 0 && k.has_stencil) {  // (the grass's stencil: the probes a little toward the camera, as the OpenGL path's offset)
        ci.stencil_test = true;
        VkStencilOpState st{};
        st.failOp = VK_STENCIL_OP_KEEP;
        st.depthFailOp = VK_STENCIL_OP_KEEP;
        st.passOp = k.grass == 3 ? VK_STENCIL_OP_KEEP : VK_STENCIL_OP_REPLACE;
        st.compareOp = k.grass == 3 ? VK_COMPARE_OP_EQUAL : VK_COMPARE_OP_ALWAYS;
        st.compareMask = 0xff;
        st.writeMask = 0xff;
        st.reference = k.grass == 2 ? 0u : 1u;
        ci.stencil_front = ci.stencil_back = st;
        if (k.grass != 3) {
            ci.depth_bias_enable = true;
            ci.depth_bias_constant = -4.0f;
            ci.depth_bias_slope = -1.0f;
        }
    }
    ci.color_write_mask = k.color_mask;
    ci.color_format = k.color_fmt;
    ci.depth_format = k.depth_fmt;
    ci.has_depth_attachment = (k.depth_fmt != VK_FORMAT_UNDEFINED);
    ci.has_stencil_attachment = k.has_stencil;

    if (!k.caster) {
        gs::DrawState ds{};
        ds.prim = k.prim;
        ds.alpha = k.alpha;
        float fix = 0.0f;
        gs::vk_blend_state(ds, false, ci, fix);
    }

    VkPipeline p = vk::create_graphics_pipeline(ci);
    g_vk_world.pipelines[k] = p;
    return p;
}

bool init_gl() {
    if (vk::is_active()) return init_vk_world();
    if (g_prog != 0) return true;
    static bool failed = false;  // (said once, not compiled again every frame)
    if (failed) return false;
    if (!gl_ballot()) std::printf("[mrpw] OpenGL without subgroup operations in the fragment shader: the texture units compared one by one\n");
    p_multi_draw_elements_indirect = reinterpret_cast<PfnMultiDrawElementsIndirect>(glfwGetProcAddress("glMultiDrawElementsIndirect"));
    if (p_multi_draw_elements_indirect == nullptr) return false;
    g_prog = link(kVs);
    g_prog_gpu = link(kVsGpu);
    if (g_prog == 0 || g_prog_gpu == 0) {
        g_prog = 0;
        failed = true;
        return false;
    }
    g_loc = locs(g_prog);
    g_loc_gpu = locs(g_prog_gpu);
    g_prog_l = link(kVs, true);
    g_prog_gpu_l = link(kVsGpu, true);
    if (g_prog_l != 0 && g_prog_gpu_l != 0) {
        g_loc_l = locs(g_prog_l);
        g_loc_gpu_l = locs(g_prog_gpu_l);
    }
    g_prog_e = link(kVs, true, true);
    g_prog_gpu_e = link(kVsGpu, true, true);
    if (g_prog_e != 0 && g_prog_gpu_e != 0) {
        g_loc_e = locs(g_prog_e);
        g_loc_gpu_e = locs(g_prog_gpu_e);
    } else {
        g_prog_e = g_prog_gpu_e = 0;
    }
    if (perf_opaque() != 0) {  // (RAC1_PERF_OPAQUE: without them, every draw with the base programs)
        // (OpenGL: the first pass of the opaque runs keeps the late depth test - the base program's code, the second pass still left
        // out. With the early fragment tests, or with a shader without a discard that the driver tests early by itself, Mesa's radeonsi
        // (Radeon 890M, Mesa 26.0.8) let a few pixels of a later early-tested draw through over a nearer late-tested one, by the
        // GPU's timing: a different picture from one run to the next, a few pixels of foliage at 16:9 / 32:9 on Veldin; gone with
        // AMD_DEBUG=nohyperz. Vulkan keeps its early variant: the same picture run after run)
        g_prog_o = link(kVs, false);
        g_prog_gpu_o = link(kVsGpu, false);
        g_prog_o_l = link(kVs, true);
        g_prog_gpu_o_l = link(kVsGpu, true);
        if (g_prog_o != 0 && g_prog_gpu_o != 0 && g_prog_o_l != 0 && g_prog_gpu_o_l != 0) {
            g_loc_o = locs(g_prog_o);
            g_loc_gpu_o = locs(g_prog_gpu_o);
            g_loc_o_l = locs(g_prog_o_l);
            g_loc_gpu_o_l = locs(g_prog_gpu_o_l);
        } else {
            g_prog_o = g_prog_gpu_o = g_prog_o_l = g_prog_gpu_o_l = 0;
        }
    }
    glGenBuffers(3, g_ssbo);
    rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 3, g_ssbo, "MRP world: frame buffers");
    glGenBuffers(1, &g_indirect);
    rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &g_indirect, "MRP world: frame buffers");
    constexpr GLenum kGlMaxAnisotropy = 0x84FE;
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

// ---- the frame's GS stream to GPU triangles ------------------------------------------------------

using gs::field;

// orig: (host) a draw's GS state as the fragment shader's data (see RKey): TME, IIP, FGE (and the fog switch), the alpha test's
// mode (on, not ALWAYS, its failing pixels not drawn as passing: the AFAIL FB_ONLY without a depth write is one pass), ATST, AREF, the
// texture unit
uint32_t draw_flags(const Key& k, uint32_t unit) {
    const uint32_t ate = field(k.test, 0, 1), atst = field(k.test, 1, 3), afail = field(k.test, 12, 2);
    const bool zwrite = field(k.zbuf, 32, 1) == 0;
    const bool z_effective = zwrite && field(k.test, 16, 1) != 0 && field(k.test, 17, 2) != 1;
    const uint32_t mode = ate != 0 && atst != 1 && !(afail == 1 && !z_effective) ? 1u : 0u;
    const uint32_t fge = g_mrp_world_fog != 0 && field(k.prim, 5, 1) != 0 ? 1u : 0u;
    return field(k.prim, 4, 1) | (field(k.prim, 3, 1) << 1) | (fge << 2) | (mode << 3) | (atst << 4) | (field(k.test, 4, 8) << 8) | (unit << 16);
}

// ---- (host) the alpha test's passes left out where no pixel can fail it (RAC1_PERF_OPAQUE; found while profiling a low-end target) --
// The world passes draw with the alpha test on (TEST_1 0x5360b: GEQUAL 0x60, AFAIL RGB_ONLY), so every tie / shrub / tfrag draw had
// the shader's discard in its first pass (no early depth test) and a second pass for the failing pixels. Most of them cannot fail:
// every texel the draw samples (TexRef::opaque) and every vertex colour have an alpha >= 0x80, the test GEQUAL / GREATER below
// 0x80. Those draws' first pass is drawn with the program without the discard's effect on the depth (early fragment tests; OpenGL:
// the late test, as before - radeonsi's early test was not the same picture run after run, see init_gl), their second pass left
// out: the same pixels. 1 on (default), 0 off, 2 also a check (OpenGL): each such draw drawn again with the test's failing pixels
// counted (an occlusion query, no depth test), the count reported - it must be 0.
// orig: (host)
int perf_opaque() {
    static const int m = std::getenv("RAC1_PERF_OPAQUE") != nullptr ? std::atoi(std::getenv("RAC1_PERF_OPAQUE")) : 1;
    return m;
}
// (RAC1_PERF_OPAQUE=2) the check's totals: runs drawn again, their draws / indices, the runs with failing pixels and those pixels
struct OpaqueCheck {
    uint64_t runs = 0, units = 0, bad_runs = 0, pixels = 0;
    uint64_t built[2][3] = {};  // (the frames' runs' units by state: [0] draw commands, [1] indices)
} g_opq_chk;
uint64_t g_opq_by_level[32][3] = {};  // (the GPU path's draw commands of g_opq_chk.built by level: the report)
// orig: (host) whether a draw's pixels can fail its alpha test (P2Run's state): `fl` its draw_flags, `k` its key (the full texture
// word), `vert_opq` every vertex colour it draws with has an alpha >= 0x80
uint8_t alpha_state(const Key& k, uint32_t fl, bool vert_opq) {
    if ((fl & 8u) == 0) return 0;  // (the test's mode off: drawn in one pass, no discard)
    const uint32_t atst = (fl >> 4) & 7u, aref = (fl >> 8) & 0xffu;
    if (!((atst == 5u && aref <= 0x7fu) || (atst == 6u && aref < 0x7fu))) return 2;
    const bool tme = (fl & 1u) != 0;
    const uint32_t tfx = (k.word >> 1) & 3u, tcc = (k.word >> 3) & 1u;
    const bool tex_opq = (k.word & 1u) != 0 || (k.bucket >= 0 && k.opaque);  // (the white texture: 0x80)
    bool opq;
    if (!tme || tcc == 0u) opq = vert_opq;           // (the alpha the vertex colour's)
    else if (tfx == 1u || tfx == 3u) opq = tex_opq;  // (DECAL / HIGHLIGHT2: the texel's)
    else opq = tex_opq && vert_opq;                  // (MODULATE: the product x 2; HIGHLIGHT: the sum)
    return opq ? 1 : 2;
}
// orig: (host) a draw of the last batch noted in its runs (first / count: draw commands or indices)
void note_run(std::vector<P2Run>& runs, Batch& b, uint32_t first, uint32_t count, uint8_t state) {
    if (b.rn != 0) {
        P2Run& r = runs.back();
        if (r.first + r.count != first) b.runs_ok = false;
        if (r.state == state && r.first + r.count == first) {
            r.count += count;
            return;
        }
    } else {
        b.r0 = static_cast<uint32_t>(runs.size());
        if (first != b.first) b.runs_ok = false;
    }
    runs.push_back({first, count, state});
    ++b.rn;
}

// (testing, RAC1_MRPW_SPLIT_DRAWS=1: the GPU path's last draw command made two, the same triangles in the same order - what a
// draw command costs the GPU, counted by doubling them)
void split_last_draw(Frame& F, uint8_t state) {
    static const bool on = std::getenv("RAC1_MRPW_SPLIT_DRAWS") != nullptr && std::atoi(std::getenv("RAC1_MRPW_SPLIT_DRAWS")) != 0;
    if (!on || F.draws.back().count < 6) return;
    DrawCmd second = F.draws.back();
    const uint32_t c1 = (second.count / 6) * 3;
    F.draws.back().count = c1;
    second.count -= c1;
    second.first_index += c1;
    note_run(F.p2runs, F.batches.back(), static_cast<uint32_t>(F.draws.size()), 1, state);
    F.draws.push_back(second);
    ++F.batches.back().count;
}

// orig: (host) the batch key of a draw (RKey)
bool g_view_only_emit = false;  // the batches made now are the view's only (RKey::view_only)
RKey batch_key(const Key& k, bool gpu, bool sky) {
    RKey r;
    r.view_only = g_view_only_emit;
    r.gpu = gpu;
    r.sky = sky;
    r.abe = field(k.prim, 6, 1);
    r.alpha = k.alpha;
    r.ztest = field(k.test, 16, 3);
    r.zwrite = field(k.zbuf, 32, 1) == 0 ? 1u : 0u;
    r.fogcol = k.fogcol | ((draw_flags(k, 0) & 4u) << 22);  // (FOGCOL and FGE: uniforms, see kFs)
    r.pass2 = (draw_flags(k, 0) & 8u) != 0 ? field(k.test, 12, 2) : 0u;
    static const bool unit_key = std::getenv("RAC1_MRPW_UNITKEY") != nullptr;  // (testing: the GPU path's texture in the key too)
    if (!gpu || unit_key) {
        r.bucket = k.bucket;
        r.sampler = k.sampler;
    }
    return r;
}

// A texture the frame's build found first (the sky's, a world GIF stream's): made with the GL / Vulkan image at once on the
// host thread; on the scene's worker (the build there, RAC1_MRPW_BUILD_THREAD) its texels kept and the image made by the host
// thread when it takes the frame (mrp_world_finish_frame), its bucket's index reserved now (only the worker adds buckets meanwhile)
struct NewBucket {
    uint32_t w = 0, h = 0;
    std::vector<std::vector<uint32_t>> levels;  // RGBA, level 0 first
};
bool g_tex_defer = false;              // (the build runs on the scene's worker)
std::vector<NewBucket> g_new_buckets;  // (made by the host thread: create_new_buckets)
// orig: (host) the GPU image of a bucket of one layer, `levels` mip levels
void create_bucket_image(Bucket& b, const std::vector<std::vector<uint32_t>>& levels) {
    const uint32_t n = static_cast<uint32_t>(levels.size());
#if defined(__WIIU__)
    // (the Wii U: no GL / Vulkan images; the texels of such a bucket - the sky's - kept for the GX2 backend, which makes its texture at
    // its first draw: mrpwb::built_bucket)
    if (n != 0) b.texels = levels[0];
    for (uint32_t l = 1; l < n; ++l) b.below.push_back(levels[l]);
    return;
#endif
    if (vk::is_active()) {
        vk::create_image(b.w, b.h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                         VK_IMAGE_ASPECT_COLOR_BIT, b.vk_tex, 1, 0, VK_IMAGE_VIEW_TYPE_2D_ARRAY, n);
        for (uint32_t l = 0; l < n; ++l)
            vk::upload_image_2d(b.vk_tex, levels[l].data(), levels[l].size() * 4, 0, 0, static_cast<int>(b.w >> l), static_cast<int>(b.h >> l), 0, 0, l);
    } else {
        glGenTextures(1, &b.tex);
        rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &b.tex, "MRP world: texture arrays");
        glBindTexture(GL_TEXTURE_2D_ARRAY, b.tex);
        for (uint32_t l = 0; l < n; ++l)
            glTexImage3D(GL_TEXTURE_2D_ARRAY, static_cast<GLint>(l), GL_RGBA8, static_cast<GLsizei>(b.w >> l), static_cast<GLsizei>(b.h >> l), 1, 0, GL_RGBA,
                         GL_UNSIGNED_BYTE, levels[l].data());
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(n - 1));
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    }
}
// orig: (host) a new bucket for a texture of the frame's build: its index (see NewBucket)
int add_bucket(Level& L, uint32_t w, uint32_t h, std::vector<std::vector<uint32_t>>&& levels) {
    const int index = static_cast<int>(L.buckets.size() + g_new_buckets.size());
    if (g_tex_defer) {
        g_new_buckets.push_back(NewBucket{w, h, std::move(levels)});
        return index;
    }
    Bucket b;
    b.w = w;
    b.h = h;
    b.levels = static_cast<uint32_t>(levels.size());
    create_bucket_image(b, levels);
    L.buckets.push_back(b);
    return index;
}
// orig: (host) the buckets the worker's build asked for, made on the host thread (in their reserved order)
void create_new_buckets(Level& L) {
    for (const NewBucket& nb : g_new_buckets) {
        Bucket b;
        b.w = nb.w;
        b.h = nb.h;
        b.levels = static_cast<uint32_t>(nb.levels.size());
        create_bucket_image(b, nb.levels);
        L.buckets.push_back(b);
    }
    g_new_buckets.clear();
}

// orig: (host) the sky's texture whose TEX0 the frame's sky packets set: the sky asset's entry caching that TEX0 this
// frame (the per-frame cache at its +0, 0x28b680 / 0x28c3c0 / 0x28c07c), its texels (+8: offset / 16 in the
// asset's texture data *(asset + 0x14)) and palette (+0xa) as the sky's texture uploads send them (texture_uploads 0x24d760: the
// texels as PSMT8 rows, the palette 16 x 16 PSMCT32, CSM1), decoded once per level to RGBA (the GS's 0..0x80 alpha kept)
#if defined(__WIIU__)
#if defined(__WIIU__)
// ((2026-10-28) the Wii U, g_wiiu_sky_at_prepare: the frame's sky textures resolved by the prepare's first half - the entries' offsets
// read from EE memory, a texture missing decoded -, the second half on its worker, beside the game thread's update, then reading
// no EE memory: sky_texture finds them here)
std::vector<std::pair<uint64_t, const TexRef*>> g_sky_resolved;
bool g_sky_resolved_on = false;
#endif
const TexRef* sky_texture(Level& L, const SceneFrame& S, uint64_t tex0) {
#if defined(__WIIU__)
    if (g_sky_resolved_on) {
        for (const auto& [t, r] : g_sky_resolved)
            if (t == tex0) return r;
        return nullptr;
    }
#endif
#else
const TexRef* sky_texture(Level& L, const SceneFrame& S, uint64_t tex0) {
#endif
    uint32_t e = 0;
    for (const auto& [t, a] : S.sky_tex)
        if (t == tex0) {
            e = a;
            break;
        }
    if (e == 0 || S.sky_asset == 0) return nullptr;
    const uint32_t data = lwu(S.sky_asset + 0x14);
    const uint32_t img = data + (static_cast<uint32_t>(lhu(e + 8)) << 4), pal = data + (static_cast<uint32_t>(lhu(e + 0xa)) << 4);
    const uint64_t fmt = tex0 & ((0x3full << 20) | (0xfull << 26) | (0xfull << 30) | (0xfull << 51) | (1ull << 55));
    const auto key = std::make_tuple(img, pal, fmt);
    const auto it = L.sky_tex.find(key);
    if (it != L.sky_tex.end()) return it->second.bucket >= 0 ? &it->second : nullptr;
    TexRef& r = L.sky_tex[key];
    const uint32_t psm = field(tex0, 20, 6), tw = field(tex0, 26, 4), th = field(tex0, 30, 4), cpsm = field(tex0, 51, 4), csm = field(tex0, 55, 1);
    const uint32_t w = 1u << tw, h = 1u << th;
    if ((psm != 0x13 && psm != 0x14) || cpsm != 0 || w > 1024 || h > 1024) {
        std::fprintf(stderr, "[mrpw] sky texture TEX0 %016llx: format not decoded (psm %x cpsm %x)\n", static_cast<unsigned long long>(tex0), psm, cpsm);
        return nullptr;
    }
    // (reads only: never a journal's page, the build may run on the scene's worker while the game's thread re-runs a pass, mrp_lod.h)
#if defined(__WIIU__)
    const uint32_t o = img & 3u;  // (the texels' first byte in its word)
    const uint8_t* pix = static_cast<const uint8_t*>(ee_ram_ptr_read(img - o));
#else
    const uint8_t* pix = static_cast<const uint8_t*>(ee_ram_ptr_read(img));
#endif
    const uint8_t* clut = static_cast<const uint8_t*>(ee_ram_ptr_read(pal));
    const uint32_t bytes = psm == 0x13 ? w * h : w * h / 2;
    if (pix == nullptr || clut == nullptr || ee_ram_ptr_read(img + bytes - 1) == nullptr) return nullptr;
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
#if defined(__WIIU__)
    // (EE memory as the host holds it: its bytes by ee_byte_addr, its CLUT entries as 32-bit words - RGBA from the low byte -, the
    // texels' bytes R, G, B, A in memory on any host: the big-endian Wii U's too)
    std::vector<uint32_t> px(static_cast<size_t>(w) * h);
    for (uint32_t i = 0; i < w * h; ++i) {
        const uint32_t idx = psm == 0x13 ? pix[ee_byte_addr(o + i)] : (pix[ee_byte_addr(o + (i >> 1))] >> (4 * (i & 1))) & 0xf;
        const uint32_t ci = psm == 0x13 && csm == 0 ? csm1(idx) : idx;
        uint32_t c;
        std::memcpy(&c, clut + 4 * ci, 4);
        const uint8_t rgba[4] = {static_cast<uint8_t>(c), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 24)};
        std::memcpy(&px[i], rgba, 4);
#else
    std::vector<uint32_t> px(static_cast<size_t>(w) * h);
    for (uint32_t i = 0; i < w * h; ++i) {
        const uint32_t idx = psm == 0x13 ? pix[i] : (pix[i >> 1] >> (4 * (i & 1))) & 0xf;
        const uint32_t ci = psm == 0x13 && csm == 0 ? csm1(idx) : idx;
        std::memcpy(&px[i], clut + 4 * ci, 4);
#endif
    }
    std::vector<std::vector<uint32_t>> lv;
    uint32_t bw = w, bh = h;
#if defined(__WIIU__)
    const bool mods = texture_mods::on();
    if (mods) texture_mods::memory_order(px);
#endif
    auto rep = texture_mods::find(w, h, px.data(), "sky");
    if (rac::packs::enabled() && (!rep || rep->generated) && psm == 0x13 && csm == 0 && ee_ram_ptr_read(pal + 1023)) {
        std::array<uint32_t, 256> palette;
        std::memcpy(palette.data(), clut, 1024);
        rac::packs::Bytes rows(pix, pix + bytes);
        if (auto pack = rac::packs::sky(w, h, palette, rows, L.sky_pack_remaining)) rep = std::move(pack);
    }
    if (rep) {
        px = rep->mips[0];
        bw = rep->w;
        bh = rep->h;
    }
#if defined(__WIIU__)
    if (mods) texture_mods::memory_order(px);
#endif
    lv.push_back(std::move(px));
    r.bucket = add_bucket(L, bw, bh, std::move(lv));
#if defined(__WIIU__)
    // This cache miss is the only time this sky entry is decoded. The EE holds
    // both index bytes and palette words in host order.
    if (L.replacements && !texture_mods::on() && psm == 0x13 && !csm && ee_ram_ptr_read(pal + 1023)) {
        uint32_t hash = 2166136261u;
        for (unsigned j = 0; j < 1024; ++j) hash = (hash ^ clut[ee_byte_addr(j)]) * 16777619u;
        for (unsigned j = 0; j < bytes; ++j) hash = (hash ^ pix[ee_byte_addr(o + j)]) * 16777619u;
        if (const auto* m = pack::find(L.replacements, 4, hash, w, h)) {
            L.pack_sky[r.bucket] = m->image;
            std::printf("[pack] sky %ux%u in bucket %d\n", w, h, r.bucket);
        }
    }
#endif
    r.layer = 0;
    r.mips = 1;
    ++g_st.sky_textures;
    return &r;
}

// orig: (host) a world GIF stream's texture (the shrub far variants' billboards): TEX0 names it in GS
// memory, which holds it since the level load (gs_ram_upload 0x240498: the core's GS RAM block, the shrub classes' billboard images
// and palettes; shrub_class_register 0x240e80 writes the variant record's TEX0 / TEX1 / MIPTBP1 from the class entry), so it is
// decoded from the GS's local memory (PSMT8 + PSMCT32 CLUT, CSM1, as Gs::texel reads it; the GS's 0..0x80 alpha kept),
// the levels below 0 from MIPTBP1 (TEX1 MXL of them, 3 at most), once per level. (The frame's own uploads start past that block,
// 0x15ee78: the frame's chain, which may be being read, does not write it.)
const TexRef* vram_texture(Level& L, uint64_t tex0, uint64_t tex1, uint64_t mip1) {
    const uint32_t mxl = std::min(field(tex1, 2, 3), 3u);
    const uint64_t fmt = tex0 & ~((1ull << 34) | (3ull << 35) | (7ull << 61));
    const auto key = std::make_tuple(fmt, mxl != 0 ? mip1 : 0ull, mxl);
    const auto it = L.vram_tex.find(key);
    if (it != L.vram_tex.end()) return it->second.bucket >= 0 ? &it->second : nullptr;
    TexRef& r = L.vram_tex[key];
    const uint32_t psm = field(tex0, 20, 6), tw = field(tex0, 26, 4), th = field(tex0, 30, 4), cpsm = field(tex0, 51, 4), csa = field(tex0, 56, 5);
    const uint32_t cbp = field(tex0, 37, 14);
    const uint32_t w = 1u << tw, h = 1u << th;
    if (psm != 0x13 || cpsm != 0 || csa != 0 || w > 1024 || h > 1024) {
        std::fprintf(stderr, "[mrpw] world GIF texture TEX0 %016llx: format not decoded (psm %x cpsm %x csa %x)\n", static_cast<unsigned long long>(tex0), psm, cpsm, csa);
        return nullptr;
    }
    const uint8_t* vram = gs::local_memory().vram();
    uint32_t clut[256];
    for (uint32_t i = 0; i < 256; ++i) {
        const uint32_t j = (i & 0xe7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1);  // (CSM1)
#if defined(__WIIU__)
        std::memcpy(&clut[i], vram + gs::LocalMemory::addr32(cbp, 1, j & 0xf, j >> 4), 4);  // (the texels' bytes R, G, B, A in memory, as sky_texture's)
#else
        std::memcpy(&clut[i], vram + gs::LocalMemory::addr32(cbp, 1, j & 0xf, j >> 4), 4);
#endif
    }
    uint32_t levels = 1;
    while (levels <= mxl && (w >> levels) >= 1 && (h >> levels) >= 1) ++levels;
    std::vector<std::vector<uint32_t>> lv(levels);
    for (uint32_t l = 0; l < levels; ++l) {
        const uint32_t tbp = l == 0 ? field(tex0, 0, 14) : field(mip1, 20 * (l - 1), 14);
        const uint32_t tbw = l == 0 ? field(tex0, 14, 6) : field(mip1, 20 * (l - 1) + 14, 6);
        const uint32_t lw = w >> l, lh = h >> l;
        std::vector<uint32_t>& px = lv[l];
        px.resize(static_cast<size_t>(lw) * lh);
        for (uint32_t y = 0; y < lh; ++y)
            for (uint32_t x = 0; x < lw; ++x) px[y * lw + x] = clut[vram[gs::LocalMemory::addr8(tbp, tbw, x, y)]];
    }
    r.bucket = add_bucket(L, w, h, std::move(lv));
    r.layer = 0;
    r.mips = levels;
    ++g_st.gif_textures;
    return &r;
}

// ---- the emissive surfaces (mrp_lighting.h EmissiveSurface; our data) ----------------------------------------------------------
// per level texture (tfrag, tie, shrub tables) its shader slot (0 none), rebuilt on the scene's worker when the list, the preview or
// the level changes; the slot goes into the texture word's bits 24..31 (key_now) while the modern lighting is on, the original's draws
// untouched
}  // namespace
void mrp_world_texture_survey();
namespace {
struct EmissiveTable {
    uint32_t gen = 0;
    int level = -1;
    bool on = false;  // (this frame: the modern lighting and the option on, a surface marked)
    bool grass = false;  // (a tfrag texture has the grass material: Options > Graphics > Grass draws its shells)
    std::vector<uint8_t> slot[3];
} g_emis;

// orig: (host) a class's texture (EmissiveSurface::tex) as the level's texture (-1 none), the class's count
int class_texture(const Level& L, int kind, int o_class, int tex, int* ntex) {
    if (ntex != nullptr) *ntex = 0;
    if (!L.loaded || L.world == nullptr) return -1;
    if (kind == 0) {
        if (ntex != nullptr) *ntex = static_cast<int>(L.tex[0].size());
        return tex >= 0 && static_cast<size_t>(tex) < L.tex[0].size() ? tex : -1;
    }
    if (kind == 1)
        for (const TieClass& c : L.world->ties)
            if (c.o_class == o_class) {
                if (ntex != nullptr) *ntex = static_cast<int>(c.textures.size());
                return tex >= 0 && static_cast<size_t>(tex) < c.textures.size() ? c.textures[static_cast<size_t>(tex)].texture : -1;
            }
    if (kind == 2)
        for (const ShrubClass& c : L.world->shrubs)
            if (c.o_class == o_class) {
                int found = -1, n = 0;
                for (const ShrubPacket& p : c.packets)
                    for (const TexturePrim& t : p.textures) {
                        n = std::max(n, t.local_texture + 1);
                        if (t.local_texture == tex && t.texture >= 0) found = t.texture;
                    }
                if (ntex != nullptr) *ntex = n;
                return found;
            }
    return -1;
}

// orig: (host) the table brought up to date (the frame's build, on the scene's worker)
void emissive_refresh() {
    const Level& L = g_level;
    std::vector<EmissiveSurface> list;
    EmissiveSurface pv;
    bool has_pv = false;
    const uint32_t gen = mrp_emissive_snapshot(list, &pv, &has_pv);
    const int level = L.loaded ? L.id : -1;
    if (gen != g_emis.gen || level != g_emis.level) {
        static const bool survey = std::getenv("RAC1_LIGHTS_TRACE") != nullptr;
        if (survey && level >= 0 && level != g_emis.level) mrp_world_texture_survey();  // (testing: the materials' survey)
        g_emis.gen = gen;
        g_emis.level = level;
        bool any = false;
        for (int k = 0; k < 3; ++k) g_emis.slot[k].assign(L.tex[k].size(), 0);
        auto mark = [&](const EmissiveSurface& e, uint8_t slot) {
            if (e.kind < 0 || e.kind > 2) return;
            int n = 0;
            const int t = class_texture(L, e.kind, e.o_class, e.tex, &n);
            static const bool trace = std::getenv("RAC1_LIGHTS_TRACE") != nullptr;
            if (trace && level >= 0)
                std::printf("[lights] emissive %s %d tex %d (of %d): level texture %d, slot %u\n", rac::look::kind_name(e.kind), e.o_class, e.tex, n, t, slot);
            if (t < 0 || static_cast<size_t>(t) >= g_emis.slot[e.kind].size()) return;
            g_emis.slot[e.kind][static_cast<size_t>(t)] = slot;
            any = true;
        };
        bool grass = false;
        for (size_t i = 0; i < list.size() && i < static_cast<size_t>(kEmissiveSlots); ++i) {
            mark(list[i], static_cast<uint8_t>(i + 1));
            grass = grass || (list[i].kind == 0 && list[i].type == MAT_GRASS);
        }
        if (has_pv) mark(pv, static_cast<uint8_t>(kEmissivePreviewSlot));
        g_emis.on = any;
        g_emis.grass = grass;
    }
}
bool g_emis_frame = false;  // (this frame's batches carry the slots)
#if defined(__WIIU__)

// ((2026-10-28) the host sky's check, RAC1_SKY_HOST_CHECK=2) where the pass's 0x28c14c puts a shell's point `p` turned by `m` on the GS's
// frame: its VU0 macro code as sky_ee.cpp runs it, on VU0's registers (the caller keeps them), the view 0x166d80 and the screen's scale /
// offset 0x16cbd0 / 0x16cbe0 (g_game_view: read by the check) - X, Y as its XYZ2 has them (1/16 pixel, 16 bits)
struct GameView {
    bool on = false;
    float v[16] = {}, scale[4] = {}, off[4] = {};
} g_game_view;
void game_xy(const float m[16], const float p[3], float& X, float& Y) {
    using namespace vu0m;
    Vf* const f = vf();
    for (int c = 0; c < 4; ++c)
        for (int l = 0; l < 4; ++l) {
            f[11 + c].v[l] = g_game_view.v[4 * c + l];
            f[1 + c].v[l] = m[4 * c + l];
        }
    for (int c = 1; c <= 4; ++c) {
        mulabc(f[11], f[c].v[0], 15);
        maddabc(f[12], f[c].v[1], 15);
        maddabc(f[13], f[c].v[2], 15);
        maddbc(f[c], f[14], f[c].v[3], 15);
    }
    for (int l = 0; l < 4; ++l) {
        f[26].v[l] = g_game_view.scale[l];
        f[27].v[l] = g_game_view.off[l];
    }
    f[5].v[0] = 0.25f;
    mulbc(f[26], f[26], f[5].v[0], 3);
    f[11].v[0] = p[0];
    f[11].v[1] = p[1];
    f[11].v[2] = p[2];
    mulabc(f[1], f[11].v[0], 15);
    maddabc(f[2], f[11].v[1], 15);
    maddabc(f[3], f[11].v[2], 15);
    maddbc(f[10], f[4], f[0].v[3], 15);
    q() = div(f[0].v[3], f[10].v[3]);
    mulbc(f[10], f[10], q(), 7);
    mulav(f[10], f[26], 15);
    maddbc(f[14], f[27], f[0].v[3], 15);
    ftoiv(f[15], f[14], 7, 16.0f);
    uint32_t x, y;
    std::memcpy(&x, &f[15].v[0], 4);
    std::memcpy(&y, &f[15].v[1], 4);
    X = static_cast<float>(x & 0xffff) / 16.0f;
    Y = static_cast<float>(y & 0xffff) / 16.0f;
}

// ((2026-10-28) the host sky, mrp_sky_host.inc) its shells drawn from the model's static corners by the backend (the Wii U's: Batch::host,
// SkyHostDraw), or made as the CPU path's triangles each frame (elsewhere: the GL / Vulkan backends draw no Batch::host)
#if defined(__WIIU__)
constexpr bool g_sky_host_static = true;
#else
constexpr bool g_sky_host_static = false;
#endif
// the model's corners as GPU vertices (wp the shell's point, w 0; STQ undivided; the flat values a draw's own, SkyHostDraw), made again
// for a new model (main thread: the frame's view; the model is made again only at the next capture)
std::vector<GpuV> g_sky_host_v;
uint64_t g_sky_host_v_serial = 0;
const std::vector<GpuV>* sky_host_verts(uint64_t& serial) {
    const SkyHostModel* M = sky_host_model();
    serial = M != nullptr ? M->serial : 0;
    if (M == nullptr) return nullptr;
    if (g_sky_host_v_serial != M->serial) {
        g_sky_host_v.clear();
        g_sky_host_v.reserve(M->corners.size());
        for (const SkyHostCorner& h : M->corners) {
            GpuV v{};
            for (int l = 0; l < 3; ++l) v.wp[l] = h.p[l];
            float q;
            std::memcpy(&q, &h.q, 4);
            v.stq[0] = h.st[0];
            v.stq[1] = h.st[1];
            v.stq[2] = q;
            v.lodq = q;
            for (int c = 0; c < 4; ++c) v.rgba[c] = static_cast<uint8_t>(h.rgba >> (8 * c));  // (R the low byte: as sky_gpuv's)
            g_sky_host_v.push_back(v);
        }
        g_sky_host_v_serial = M->serial;
    }
    return &g_sky_host_v;
}
#endif

// orig: (host) the GS's state along the world's packets (the registers as the replica keeps them, gs_emu.cpp) and the vertex
// queue; the triangles the GS would draw become GPU triangles with the state of their closing vertex
struct GsFront {
    std::array<uint64_t, 128> regs{};
    uint32_t rgba = 0;
    float stq[3] = {0, 0, 1};
    struct QV {
        uint32_t index;
        bool flagged;
    };
    std::vector<QV> queue;
    Frame& F;
    const SceneFrame& S;
    explicit GsFront(Frame& f) : F(f), S(f.scene) {}

    uint64_t prim() const { return field(regs[0x1a], 0, 1) != 0 ? regs[0x00] : ((regs[0x1b] & ~7ull) | (regs[0x00] & 7)); }
    uint64_t gen = 0;  // (host) the writes that changed a register's value (gpu_packet's memo, RAC1_PERF_PKT_MEMO)
    void write(uint32_t reg, uint64_t v) {
        reg &= 0x7f;
        if (regs[reg] != v) ++gen;
        regs[reg] = v;
        if (reg == 0x00) {
            queue.clear();
            sq.clear();  // (the GS's one vertex queue)
        } else if (reg == 0x01) rgba = static_cast<uint32_t>(v);
        else if (reg == 0x02) {
            const uint32_t s = static_cast<uint32_t>(v), t = static_cast<uint32_t>(v >> 32);
            std::memcpy(&stq[0], &s, 4);
            std::memcpy(&stq[1], &t, 4);
            stq[2] = 1.0f;
        }
    }
    Key key_now(int table) {
        const uint64_t p = prim();
        const int ctx = static_cast<int>(field(p, 9, 1));
        Key k;
        k.prim = p;
        k.test = regs[0x47 + ctx];
        k.alpha = regs[0x42 + ctx];
        k.zbuf = regs[0x4e + ctx];
        k.fogcol = static_cast<uint32_t>(regs[0x3d] & 0xffffff);
        if (field(p, 4, 1) == 0) return k;  // (no texture)
        const uint64_t tex0 = regs[0x06 + ctx], tex1 = regs[0x14 + ctx], clamp = regs[0x08 + ctx];
        const uint32_t tfx = field(tex0, 35, 2), tcc = field(tex0, 34, 1);
        const uint32_t mxl = std::min(field(tex1, 2, 3), 3u), lcm = field(tex1, 0, 1), l = field(tex1, 19, 2), kk = field(tex1, 32, 12);
        k.word = (tfx << 1) | (tcc << 3) | (mxl << 4) | (lcm << 7) | (l << 8) | (kk << 10);
        k.sampler = (field(tex1, 5, 1) != 0 ? 1u : 0u) | (field(tex1, 6, 3) >= 4 ? 2u : 0u) | (field(clamp, 0, 2) == 0 ? 4u : 0u) | (field(clamp, 2, 2) == 0 ? 8u : 0u);
        if (gif_now) {  // a world GIF stream's: by its TEX0 in GS memory
            const TexRef* r = vram_texture(g_level, tex0, tex1, regs[0x34 + ctx]);
            if (r == nullptr) {
                ++g_st.gif_tex_missing;
                k.word |= 1;
                return k;
            }
            k.bucket = r->bucket;
            k.layer = r->layer;
            k.word |= (std::min(std::min(r->mips, mxl + 1), 4u) - 1) << 22;  // (the GS samples levels 0..MXL only, as the mobys')
            ++g_st.tex_ok;
            return k;
        }
        if (table == 3) {  // the sky's: by the TEX0 its packets set
            const TexRef* r = sky_texture(g_level, S, tex0);
            if (r == nullptr) {
                ++g_st.sky_tex_missing;
                k.word |= 1;
                return k;
            }
            k.bucket = r->bucket;
            k.layer = r->layer;
            ++g_st.tex_ok;
            return k;
        }
        // the level texture: CLAMP_1's MINV field holds its index in the pass's table (the level load)
        const uint64_t ti = clamp >> 24;
        const Level& L = g_level;
        if (g_env_debug) {
            static int shown = 0;
            if (shown++ < 4)
                std::printf("[mrpw-dbg] prim %llx (PRIM %llx PRMODECONT %llx PRMODE %llx) test %llx alpha %llx zbuf %llx\n", static_cast<unsigned long long>(p),
                            static_cast<unsigned long long>(regs[0]), static_cast<unsigned long long>(regs[0x1a]), static_cast<unsigned long long>(regs[0x1b]),
                            static_cast<unsigned long long>(k.test), static_cast<unsigned long long>(k.alpha), static_cast<unsigned long long>(k.zbuf));
            static std::map<std::tuple<int, uint64_t, uint64_t>, int> seen;
            if (seen.size() < 60 && seen.insert({{table, clamp, tex0}, 1}).second)
                std::printf("[mrpw-dbg] table %d clamp %016llx tex0 %016llx tex1 %016llx -> texture %llu\n", table, static_cast<unsigned long long>(clamp), static_cast<unsigned long long>(tex0),
                            static_cast<unsigned long long>(tex1), static_cast<unsigned long long>(ti));
        }
        if (table < 0 || table > 2 || ti >= L.ref[table].size() || L.ref[table][ti].bucket < 0) {
            ++g_st.tex_missing;
            k.word |= 1;
            return k;
        }
        const TexRef& r = L.ref[table][ti];
        k.bucket = r.bucket;
        k.layer = r.layer;
        k.opaque = r.opaque;
        k.word |= (std::min(std::min(r.mips, mxl + 1), 4u) - 1) << 22;  // (the GS samples levels 0..MXL only, as the mobys')
        if (g_emis_frame && ti < g_emis.slot[table].size()) k.word |= static_cast<uint32_t>(g_emis.slot[table][ti]) << 24;  // (an emissive surface's slot: bits 24..31, the mip count below it in 22..23)
        ++g_st.tex_ok;
        return k;
    }
    void triangle(uint32_t a, uint32_t b, uint32_t c, int table) {
        Key k = key_now(table);
        F.v[c].word = k.word;
        F.v[c].layer = k.layer;
        F.v[c].state[0] = draw_flags(k, 0);
        F.v[c].state[1] = k.fogcol;
        const uint8_t astate = perf_opaque() != 0 ? alpha_state(k, F.v[c].state[0], F.v[a].rgba[3] >= 0x80 && F.v[b].rgba[3] >= 0x80 && F.v[c].rgba[3] >= 0x80) : 2;
        k.word = 0;
        k.layer = 0;
        const RKey rk = batch_key(k, false, sky_now);
        if (F.batches.empty() || !(F.batches.back().rk == rk) || (rk.pass2 != 0 && !F.merge_afail && !(F.batches.back().key == k))) {  // (an AFAIL second pass: as one GS state, see draw_frame)
            F.batches.push_back(Batch{k, false, sky_now, static_cast<uint32_t>(F.idx.size()), 0});
            F.batches.back().rk = rk;
        }
        note_run(F.p2runs, F.batches.back(), static_cast<uint32_t>(F.idx.size()), 3, astate);
        F.idx.insert(F.idx.end(), {a, b, c});
        if (field(k.test, 0, 1) != 0 && field(k.test, 1, 3) != 1) F.batches.back().ate = true;  // (ATST ALWAYS: no test)
        F.batches.back().count += 3;
        ++g_st.triangles;
    }

    // ---- the sky: the GS register writes of its streams (SceneFrame::sky), its vertices as the GS kicks them; drawn on
    // the GS's frame (projection 1: (X, Y, Z) as kicked, w = 1: the GS's affine S / T / Q interpolation) or in the world's projection
    // (0: the direction the frame's projection A sees the point (X, Y) in, as a point at infinity: the sky behind everything)
    struct SkyRaw {
        uint32_t index;
        float x, y, z, s, t, q, fog;
        uint32_t rgba;
    };
    std::vector<SkyRaw> sq;  // the sky's vertex queue (the GS's)
    float qreg = 1.0f;       // the GS's Q (RGBAQ's, PACKED STQ's)
    uint32_t fogreg = 0;
    bool sky_now = false;
    int sky_mode = 0;
    glm::dmat4 sky_vp{1.0}, sky_a{1.0};
    // orig: (host) the direction (world axes) of the points the frame's projection A (A p: the GS's homogeneous screen point of
    // p = (world - camera) x 1024) puts at the GS's (X, Y): (A0 - X A3) . d = 0, (A1 - Y A3) . d = 0, in front: A3 . d > 0
    glm::dvec3 sky_dir(double X, double Y) const {
        const glm::dvec3 r0(sky_a[0][0], sky_a[1][0], sky_a[2][0]), r1(sky_a[0][1], sky_a[1][1], sky_a[2][1]), r3(sky_a[0][3], sky_a[1][3], sky_a[2][3]);
        glm::dvec3 d = glm::cross(r0 - X * r3, r1 - Y * r3);
        if (glm::dot(r3, d) < 0.0) d = -d;
        const double n = glm::length(d);
        return n > 0.0 ? d / n : d;
    }
#if defined(__WIIU__)
    // ((2026-10-28) the host sky, mrp_sky_host.inc) a corner turned to the world's axes `d` (a direction): wp the unit direction, vu where
    // the projection A puts it (the GS's X, Y the capture's would have, unsnapped: the check's), STQ x its clip w - its own, negative
    // behind the camera: the GPU clips the triangle with the attribute homogeneous (the capture's directions are all in front)
    uint32_t host_gpuv(const glm::dvec3& d, float s, float t, float q, uint32_t rgba_, float fog, const float* m = nullptr, const float* p = nullptr) {
        GpuV v{};
        const double n = glm::length(d);
        const glm::dvec3 u = n > 0.0 ? d / n : d;
        const glm::dvec4 hp = sky_a * glm::dvec4(u, 0.0);
        v.vu[0] = hp.w != 0.0 ? static_cast<float>(hp.x / hp.w) : 0.0f;
        v.vu[1] = hp.w != 0.0 ? static_cast<float>(hp.y / hp.w) : 0.0f;
        if (g_game_view.on && m != nullptr) game_xy(m, p, v.vu[0], v.vu[1]);  // (the check's: the pass's own X, Y)
        v.vu[2] = static_cast<float>(hp.w);  // (the check's: in front of A where positive)
        v.vu[3] = 1.0f;
        for (int l = 0; l < 3; ++l) v.wp[l] = static_cast<float>(u[l]);
        v.wp[3] = 0.0f;
        const double w = sky_mode == 0 ? (sky_vp * glm::dvec4(u, 0.0)).w : 1.0;
        v.stq[0] = static_cast<float>(s * w);
        v.stq[1] = static_cast<float>(t * w);
        v.stq[2] = static_cast<float>(q * w);
        v.lodq = q;
        for (int c = 0; c < 4; ++c) v.rgba[c] = static_cast<uint8_t>(rgba_ >> (8 * c));
        v.fog = fog;
        const uint32_t index = static_cast<uint32_t>(F.v.size());
        F.v.push_back(v);
        ++g_st.sky_vertices;
        return index;
    }
    // orig: (host) a host sky shell where the pass would have written its clusters' DIRECTs (mrp_sky_host.inc): every triangle of the
    // model's shell, in the pass's order, by runs of one texture entry - its TEX0 written as 0x28c3c0 writes it at a change -, the GS's state
    // along the stream as the pass's packets leave it but for RGBAQ / ST (not used by what follows). On the Wii U (g_sky_host_static) a run
    // is a batch drawn from the model's static corners (Batch::host: SkyHostDraw); elsewhere its corners are made here, turned by `m`, as
    // the CPU path's triangles (the PC: its picture with RAC1_WIIU_SKY_HOST=1, the check)
    void host_shell(uint32_t shell, const float m[16]) {
        const SkyHostModel* M = sky_host_model();
        if (M == nullptr || shell >= M->shells.size()) return;
        const SkyHostShell& sh = M->shells[shell];
        const glm::dmat3 R(m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]);  // (its columns: the quadwords x, y, z)
        for (const SkyHostRun& r : sh.runs) {
            if (r.tex >= 0 && static_cast<size_t>(r.tex) < M->tex0.size()) write(0x06, M->tex0[static_cast<size_t>(r.tex)]);
            if (g_sky_host_static) {
                Key k = key_now(3);
                mrpwb::SkyHostDraw d;
                std::memcpy(d.m, m, sizeof d.m);
                d.first = r.first;
                d.count = r.count;
                d.word = k.word;
                d.layer = k.layer;
                d.state[0] = draw_flags(k, 0);
                d.state[1] = k.fogcol;
                d.fog = static_cast<float>(fogreg);
                k.word = 0;
                k.layer = 0;
                Batch b;
                b.key = k;
                b.sky = true;
                b.rk = batch_key(k, false, true);
                b.host = static_cast<int32_t>(F.sky_host.size());
                if (field(k.test, 0, 1) != 0 && field(k.test, 1, 3) != 1) b.ate = true;
                F.batches.push_back(b);
                F.sky_host.push_back(d);
                g_st.sky_triangles += r.count / 3;
                continue;
            }
            for (uint32_t c = r.first; c + 3 <= r.first + r.count; c += 3) {
                uint32_t ix[3];
                for (uint32_t j = 0; j < 3; ++j) {
                    const SkyHostCorner& h = M->corners[c + j];
                    float q;
                    std::memcpy(&q, &h.q, 4);
                    ix[j] = host_gpuv(R * glm::dvec3(h.p[0], h.p[1], h.p[2]), h.st[0], h.st[1], q, h.rgba, static_cast<float>(fogreg), m, h.p);
                }
                triangle(ix[0], ix[1], ix[2], 3);
                ++g_st.sky_triangles;
            }
        }
    }
#endif
    // a world pass's GIF stream (gif_now): its points (X, Y, Z) taken back to the world through the pass's view
    // (hp = (X, Y, Z, 1) up to its w: the EE's quads are projected as the pass's programs are, by A), drawn with the world
    bool gif_now = false;
    int stream_table = 3;
    glm::dmat4 gif_view{1.0};
    uint32_t sky_gpuv(float x, float y, float z, float s, float t, float q, uint32_t rgba_, float fog) {
        GpuV v{};
        v.vu[0] = x;
        v.vu[1] = y;
        v.vu[2] = z;
        v.vu[3] = 1.0f;
        glm::dvec4 wp;
        if (gif_now) {
            wp = gif_view * glm::dvec4(x, y, z, 1.0);
            wp = std::fabs(wp.w) > 1e-30 ? wp / wp.w : glm::dvec4(0.0);
        } else {
            wp = glm::dvec4(sky_dir(x, y), 0.0);
        }
        for (int l = 0; l < 4; ++l) v.wp[l] = static_cast<float>(wp[l]);
        double w = 1.0;  // (STQ x the clip w: the GPU's perspective interpolation then gives the GS's affine S / Q)
        if (sky_mode == 0) {
            w = (sky_vp * wp).w;
            if (!(w > 1e-9)) w = 1e-9;
        }
        v.stq[0] = static_cast<float>(s * w);
        v.stq[1] = static_cast<float>(t * w);
        v.stq[2] = static_cast<float>(q * w);
        v.lodq = q;
#if defined(__WIIU__)
        for (int c = 0; c < 4; ++c) v.rgba[c] = static_cast<uint8_t>(rgba_ >> (8 * c));  // (R the low byte: its bytes R, G, B, A on any host)
#else
        std::memcpy(v.rgba, &rgba_, 4);
#endif
        v.fog = fog;
        const uint32_t index = static_cast<uint32_t>(F.v.size());
        F.v.push_back(v);
        ++(gif_now ? g_st.gif_vertices : g_st.sky_vertices);
        return index;
    }
    // orig: (host) an XYZ(F)2 / 3 write: the vertex, the GS's primitive assembly (gs_emu.cpp vertex_kick: triangles, strips, fans,
    // sprites as two triangles; points and lines counted, not drawn)
    void sky_vertex(uint64_t v, bool xyzf, bool draw) {
        float st[2];
        std::memcpy(st, stq, 8);
        SkyRaw r{0, static_cast<float>(v & 0xffff) / 16.0f, static_cast<float>((v >> 16) & 0xffff) / 16.0f,
                 xyzf ? static_cast<float>((v >> 32) & 0xffffff) : static_cast<float>(static_cast<uint32_t>(v >> 32)), st[0], st[1], qreg,
                 static_cast<float>(xyzf ? (v >> 56) & 0xff : fogreg), rgba};
        r.index = sky_gpuv(r.x, r.y, r.z, r.s, r.t, r.q, r.rgba, r.fog);
        sq.push_back(r);
        const int type = static_cast<int>(field(regs[0x00], 0, 3));
        const size_t need = type == 0 ? 1 : type <= 2 || type == 6 ? 2 : type <= 5 ? 3 : 0;
        if (need == 0) {
            sq.clear();
            return;
        }
        if (sq.size() < need) return;
        if (draw) {
            if (type >= 3 && type <= 5) {
                const SkyRaw& a = type == 5 ? sq.front() : sq[sq.size() - 3];
                triangle(a.index, sq[sq.size() - 2].index, sq.back().index, stream_table);
                ++(gif_now ? g_st.gif_triangles : g_st.sky_triangles);
            } else if (type == 6) {  // a sprite: the corners (S, T from the two vertices'), the second vertex's colour, Z, F
                const SkyRaw a = sq[sq.size() - 2], b = sq.back();
                const uint32_t c01 = sky_gpuv(b.x, a.y, b.z, b.s, a.t, b.q, b.rgba, b.fog), c10 = sky_gpuv(a.x, b.y, b.z, a.s, b.t, a.q, b.rgba, b.fog);
                const uint32_t c00 = sky_gpuv(a.x, a.y, b.z, a.s, a.t, a.q, b.rgba, b.fog);
                triangle(c00, c01, c10, stream_table);
                triangle(c01, b.index, c10, stream_table);
                ++g_st.sky_sprites;
            } else {
                ++g_st.sky_other;
            }
        }
        if (type == 2) sq.erase(sq.begin(), sq.end() - 1);
        else if (type == 4) sq.erase(sq.begin());
        else if (type == 5) sq.erase(sq.begin() + 1);
        else sq.clear();
    }
    // orig: (host) a sky packet (or, a world pass's GIF packet: gif_packet): its register writes in order (the GS's:
    // gs_emu.cpp write_reg / packed)
    void gif_packet(const ScenePacket& p) {
        if (p.view < 0 || static_cast<size_t>(p.view) >= S.views.size()) return;
        std::memcpy(&gif_view[0][0], S.views[static_cast<size_t>(p.view)].data(), sizeof(double) * 16);
        gif_now = true;
        stream_table = p.table;
        stream_writes(p);
        gif_now = false;
        stream_table = 3;
    }
    void sky_packet(const ScenePacket& p) {
        sky_now = true;
        stream_writes(p);
        sky_now = false;
    }
    void stream_writes(const ScenePacket& p) {
        static const bool dump = std::getenv("RAC1_MRPW_SKY_DUMP") != nullptr;  // (testing: the sky's register writes but the vertices', once a run)
        static int dumped = 0;
        for (uint32_t k = p.sky_first; k < p.sky_first + p.sky_count && k < S.sky.size(); ++k) {
            const SkyWrite& w = S.sky[k];
#if defined(__WIIU__)
            if (w.mode == 4 || w.mode == 5) {  // ((2026-10-28) the host sky's shell, its matrix's columns in the four writes after it)
                if (w.mode == 4 && k + 4 < p.sky_first + p.sky_count && k + 4 < S.sky.size()) {
                    float m[16] = {};
                    for (uint32_t c = 0; c < 4; ++c) {
                        const SkyWrite& x = S.sky[k + 1 + c];
                        const uint32_t u[3] = {static_cast<uint32_t>(x.v), static_cast<uint32_t>(x.v >> 32), x.q};
                        std::memcpy(&m[4 * c], u, 12);
                    }
                    m[15] = 1.0f;
                    host_shell(w.reg, m);
                    k += 4;
                }
                continue;
            }
#endif
            if (dump && dumped < 400 && w.mode == 0 && w.reg != 0x01 && w.reg != 0x02 && w.reg != 0x04 && w.reg != 0x05) {
                ++dumped;
                std::printf("[mrpw-sky] packet %u reg %02x %016llx\n", p.sky_first, w.reg, static_cast<unsigned long long>(w.v));
            }
            switch (w.mode) {
            case 1: rgba = static_cast<uint32_t>(w.v); break;
            case 2: {
                const uint32_t s = static_cast<uint32_t>(w.v), t = static_cast<uint32_t>(w.v >> 32);
                std::memcpy(&stq[0], &s, 4);
                std::memcpy(&stq[1], &t, 4);
                std::memcpy(&qreg, &w.q, 4);
                break;
            }
            default:
                switch (w.reg & 0x7f) {
                case 0x00: write(0x00, w.v); sq.clear(); break;
                case 0x01: {
                    rgba = static_cast<uint32_t>(w.v);
                    const uint32_t q = static_cast<uint32_t>(w.v >> 32);
                    std::memcpy(&qreg, &q, 4);
                    regs[0x01] = w.v;
                    break;
                }
                case 0x02: {
                    const uint32_t s = static_cast<uint32_t>(w.v), t = static_cast<uint32_t>(w.v >> 32);
                    std::memcpy(&stq[0], &s, 4);
                    std::memcpy(&stq[1], &t, 4);
                    regs[0x02] = w.v;
                    break;
                }
                case 0x04: case 0x0c: sky_vertex(w.v, true, (w.reg & 0x7f) == 0x04); break;
                case 0x05: case 0x0d: sky_vertex(w.v, false, (w.reg & 0x7f) == 0x05); break;
                case 0x0a: fogreg = static_cast<uint32_t>(w.v >> 56) & 0xff; regs[0x0a] = w.v; break;
                default: write(w.reg, w.v); break;
                }
            }
        }
    }
    // a vertex kick (XYZF2 / XYZ2 PACKED): the GPU vertex, the GS's primitive assembly (gs_emu.cpp vertex_kick)
    void vertex(const ScenePacket& p, size_t qi, const std::array<uint32_t, 4>& q, bool xyzf) {
        GpuV v{};
#if defined(__WIIU__)
        const std::array<float, 4> hp = qi < p.cpu.view().k.hp.size() ? p.cpu.view().k.hp[qi] : std::array<float, 4>{};
#else
        const std::array<float, 4> hp = qi < p.k.hp.size() ? p.k.hp[qi] : std::array<float, 4>{};
#endif
        const float W = hp[3];
        if (p.view >= 0 && static_cast<size_t>(p.view) < S.views.size()) {
            const std::array<double, 16>& m = S.views[static_cast<size_t>(p.view)];
            for (int r = 0; r < 4; ++r)
                v.wp[r] = static_cast<float>(m[r] * hp[0] + m[4 + r] * hp[1] + m[8 + r] * hp[2] + m[12 + r] * hp[3]);
        }
        const float X = static_cast<float>(q[0] & 0xffff) / 16.0f, Y = static_cast<float>(q[1] & 0xffff) / 16.0f;
        const float Z = xyzf ? static_cast<float>((q[2] >> 4) & 0xffffff) : static_cast<float>(q[2]);
        if (g_env_debug) {
            static int shown[6] = {};
            if (shown[static_cast<int>(p.prog)]++ < 3)
                std::printf("[mrpw-dbg] prog %d vertex hp %g %g %g %g stq %g %g %g xyz %08x %08x %08x %08x world %g %g %g %g\n", static_cast<int>(p.prog), static_cast<double>(hp[0]),
                            static_cast<double>(hp[1]), static_cast<double>(hp[2]), static_cast<double>(hp[3]), static_cast<double>(stq[0]), static_cast<double>(stq[1]),
                            static_cast<double>(stq[2]), q[0], q[1], q[2], q[3], static_cast<double>(v.wp[0]), static_cast<double>(v.wp[1]), static_cast<double>(v.wp[2]),
                            static_cast<double>(v.wp[3]));
        }
#if defined(__WIIU__)
        const bool flagged = qi < p.cpu.view().k.clip.size() && p.cpu.view().k.clip[qi] != 0;
#else
        const bool flagged = qi < p.k.clip.size() && p.k.clip[qi] != 0;
#endif
        const bool clipping = p.prog == Program::TfragB || p.prog == Program::TieB || p.prog == Program::ShrubB;
        // the program's screen formula X = (hp.x k scale.x + offset.x hp.w) / hp.w (k: 1, or the vertex's Q x hp.w: tfrag C0.x, shrub B h,
        // tie B q); in front of the camera where Q > 0, i.e. hp.w k > 0: the homogeneous point taken with the sign that makes its w
        // positive (the tfrag view's w is negative, C0.x too)
#if defined(__WIIU__)
        const float k = p.cpu.view().scr_k != 0 ? stq[2] * W : 1.0f;
#else
        const float k = p.scr_k != 0 ? stq[2] * W : 1.0f;
#endif
        const float sgn = k < 0.0f ? -1.0f : 1.0f;
        const float Wg = W * sgn;
        if (Wg > 0.0f && !(clipping && flagged)) {  // (the GS's coordinates as kicked: the 1/16 px snap)
            v.vu[0] = X * Wg;
            v.vu[1] = Y * Wg;
            v.vu[2] = Z * Wg;
            v.vu[3] = Wg;
        } else {  // a clipping program's vertex outside its volume (its 16-bit coordinates wrap; behind the camera): the linear form of
                  // the program's screen formula, which the GPU clips as the program does
#if defined(__WIIU__)
            for (int l = 0; l < 3; ++l) v.vu[l] = sgn * (hp[static_cast<size_t>(l)] * k * p.cpu.view().scr_scale[l] + p.cpu.view().scr_off[l] * W);
#else
            for (int l = 0; l < 3; ++l) v.vu[l] = sgn * (hp[static_cast<size_t>(l)] * k * p.scr_scale[l] + p.scr_off[l] * W);
#endif
            v.vu[3] = Wg;
        }
        // (STQ undivided: x the positive w, the GPU's perspective interpolation then gives the GS's S / Q)
        const float ws = Wg != 0.0f ? Wg : 1.0f;
        v.stq[0] = stq[0] * ws;
        v.stq[1] = stq[1] * ws;
        v.stq[2] = stq[2] * ws;
        v.lodq = stq[2];
#if defined(__WIIU__)
        for (int c = 0; c < 4; ++c) v.rgba[c] = static_cast<uint8_t>(rgba >> (8 * c));  // (R the low byte: its bytes R, G, B, A on any host)
#else
        std::memcpy(v.rgba, &rgba, 4);
#endif
        v.fog = xyzf ? static_cast<float>((q[3] >> 4) & 0xff) : 0.0f;
        const uint32_t index = static_cast<uint32_t>(F.v.size());
        F.v.push_back(v);
        ++g_st.vertices;
        const bool adc = ((q[3] >> 15) & 1) != 0;
        queue.push_back({index, flagged});
        const int type = static_cast<int>(field(regs[0x00], 0, 3));
        if (type != 3 && type != 4 && type != 5) {
            queue.clear();
            return;
        }
        if (queue.size() < 3) return;
        const QV& a = type == 5 ? queue.front() : queue[queue.size() - 3];
        const QV& b = queue[queue.size() - 2];
        const QV& c = queue.back();
        if (adc) ++g_st.adc;
        else if (p.prog == Program::TieB && (a.flagged || b.flagged || c.flagged) && !(F.in.projection == 0 && F.in.widen > 1.0f))
            ++g_st.clip_dropped;  // (tie B drops them; in a widened view the flags are the 4:3 frame's: drawn whole, the GPU clips)
        else triangle(a.index, b.index, c.index, p.table);
        if (type == 3) queue.clear();
        else if (type == 4) queue.erase(queue.begin());
        else queue.erase(queue.begin() + 1);
    }
    void packet(const ScenePacket& p) {
#if defined(__WIIU__)
        const auto& pk = p.cpu.view().k.q;
#else
        const auto& pk = p.k.q;
#endif
        size_t i = 0;
        while (i < pk.size()) {
            const uint64_t lo = static_cast<uint64_t>(pk[i][0]) | static_cast<uint64_t>(pk[i][1]) << 32;
            const uint64_t hi = static_cast<uint64_t>(pk[i][2]) | static_cast<uint64_t>(pk[i][3]) << 32;
            ++i;
            const uint32_t nloop = lo & 0x7fff, flg = (lo >> 58) & 3, nreg = ((lo >> 60) & 0xf) == 0 ? 16 : (lo >> 60) & 0xf;
            if (flg != 0) break;  // (the world programs kick PACKED only)
            if (((lo >> 46) & 1) != 0) write(0x00, (lo >> 47) & 0x7ff);
            for (uint32_t n = 0; n < nloop && i < pk.size(); ++n)
                for (uint32_t r = 0; r < nreg && i < pk.size(); ++r, ++i) {
                    const uint32_t d = static_cast<uint32_t>(hi >> (4 * r)) & 0xf;
                    const auto& q = pk[i];
                    switch (d) {
                    case 0x0: write(0x00, q[0] & 0x7ff); break;
                    case 0x1: rgba = (q[0] & 0xff) | ((q[1] & 0xff) << 8) | ((q[2] & 0xff) << 16) | ((q[3] & 0xff) << 24); break;
                    case 0x2: std::memcpy(stq, q.data(), 12); break;
                    case 0x4: case 0xc: vertex(p, i, q, true); break;
                    case 0x5: case 0xd: vertex(p, i, q, false); break;
                    case 0xe: write(q[2] & 0xff, static_cast<uint64_t>(q[0]) | static_cast<uint64_t>(q[1]) << 32); break;
                    default: break;
                    }
                }
            if (((lo >> 15) & 1) != 0 && i >= pk.size()) break;
        }
    }
};

bool g_shadow_emit = false;  // gpu_packet's batches are the casters'
uint16_t g_shadow_emit_views = 0xffff;  // and their shadow views

// (host, RAC1_PERF_OPAQUE) the resident tie colours' and the tfrag entries' alpha: 1 when every colour word of the instance slot /
// entry has an alpha >= 0x80, made again when the colours change (their update counters)
std::vector<uint8_t> g_tie_slot_amin;  // (the least alpha of an instance slot's resident colours)
uint64_t g_tie_slot_opq_updates = ~0ull;
size_t g_tie_slot_opq_size = 0;
#if defined(__WIIU__)
std::vector<uint8_t> g_host_slot_amin;  // (a level mod's host meshes': their colours past the level's ties', made with them - wiiu_host_colours)
#endif
// orig: (host) whether every vertex of a tie instance has an alpha >= 0x80: its resident colours' least alpha A, and a fat vertex's
// colour as the GPU path's vertex shader makes it from three of them - ((C1 0.5 + C2 0.5) morph.w + C0 morph.z), each C the float
// 2^23 + byte, the result's low byte - is at least that of three colours of alpha A: the operations are monotonic for weights >= 0,
// and the low byte is too while the bits above it do not change (checked with three colours of alpha 0xff)
bool tie_vert_opaque(const SceneInst& si) {
    if (!si.resident) return si.host_opaque;
    // (remade when the mirror's colours changed: its count of instances changed, not of its updates - one a frame, which remade the
    // table of every tie's lowest alpha every frame; RAC1_PERF_OPAQUE_KEEP=0: as before)
    static const bool keep = std::getenv("RAC1_PERF_OPAQUE_KEEP") == nullptr || std::atoi(std::getenv("RAC1_PERF_OPAQUE_KEEP")) != 0;
    const uint64_t key = keep ? g_rcols.instances_changed : g_rcols.updates;
    if (g_tie_slot_opq_updates != key || g_tie_slot_opq_size != g_rcols.mirror.size()) {
        g_tie_slot_opq_updates = key;
        g_tie_slot_opq_size = g_rcols.mirror.size();
        const uint32_t n = g_rcols.src.tie_count;
        g_tie_slot_amin.assign(n, 0);
        for (uint32_t i = 0; i < n && static_cast<size_t>(i + 1) * kTieColours <= g_rcols.mirror.size(); ++i) {
            const uint32_t* c = &g_rcols.mirror[static_cast<size_t>(i) * kTieColours];
            uint32_t m = 0xff;
            for (uint32_t j = 0; j < kTieColours; ++j) m = std::min(m, c[j] >> 24);
            g_tie_slot_amin[i] = static_cast<uint8_t>(m);
        }
    }
#if defined(__WIIU__)
    // ((2026-12-27) a host mesh's too: unknown before, taken for one that may fail its test - its first pass with the shader's discard, its
    // second drawn whole, for no pixel: 5 of the 13 ms the Arena's scenery cost the GPU)
    static const bool host_on = std::getenv("RAC1_WIIU_HOST_OPAQUE") == nullptr || std::atoi(std::getenv("RAC1_WIIU_HOST_OPAQUE")) != 0;
    const size_t host0 = g_rcols.mirror.size() - g_rcols.extra;
    const bool host = g_rcols.extra != 0 && si.colour_first >= host0;
    const std::vector<uint8_t>& amin = host ? g_host_slot_amin : g_tie_slot_amin;
    const uint32_t first = host ? si.colour_first - static_cast<uint32_t>(host0) : si.colour_first, slot = first / kTieColours;
    if ((host && !host_on) || first % kTieColours != 0 || slot >= amin.size() || amin[slot] < 0x80u) return false;
#else
    const uint32_t slot = si.colour_first / kTieColours;
    if (si.colour_first % kTieColours != 0 || slot >= g_tie_slot_amin.size() || g_tie_slot_amin[slot] < 0x80u) return false;
#endif
    const float mz = si.morph[2], mw = si.morph[3];
    if (!(mz >= 0.0f) || !(mw >= 0.0f)) return false;
    auto fat = [mz, mw](uint32_t byte) {  // (the shader's arithmetic, `precise`: no fused operations)
        const uint32_t cu = 0x4b000000u | byte;
        float c;
        std::memcpy(&c, &cu, 4);
        float a = c * 0.5f;
        a = a + c * 0.5f;
        const float b = c * mz;
        float r = a * mw;
        r = r + b;
        uint32_t u;
        std::memcpy(&u, &r, 4);
        return u;
    };
#if defined(__WIIU__)
    const uint32_t lo = fat(amin[slot]), hi = fat(0xffu);
#else
    const uint32_t lo = fat(g_tie_slot_amin[slot]), hi = fat(0xffu);
#endif
    return (lo >> 8) == (hi >> 8) && (lo & 0xffu) >= 0x80u;
}
std::vector<uint8_t> g_tfrag_entry_opq;
uint64_t g_tfrag_entry_opq_updates = ~0ull, g_tfrag_entry_opq_gen = ~0ull;
size_t g_tfrag_entry_opq_size = 0;
uint64_t g_tfrag_entry_opq_resets = ~0ull;
// orig: (host)
bool tfrag_entry_opaque(uint32_t entry) {
    // (remade when an entry's colours changed - the mirror's count of entries changed, which also counts a new level's first fill -
    // not at every update of the mirror, one a frame: the ties' table above had the same fault. RAC1_PERF_OPAQUE_KEEP_TFRAG=0: as
    // before)
    static const bool keep = perf::switch_value("RAC1_PERF_OPAQUE_KEEP_TFRAG", 1) != 0;
    const uint64_t key = keep ? g_tcols.entries_changed : g_tcols.updates;
    if (g_tfrag_entry_opq_updates != key || g_tfrag_entry_opq_gen != g_tlevel.generation || g_tfrag_entry_opq_size != g_tcols.mirror.size() ||
        g_tfrag_entry_opq_resets != g_tcols_resets) {
        g_tfrag_entry_opq_updates = key;
        g_tfrag_entry_opq_size = g_tcols.mirror.size();
        g_tfrag_entry_opq_resets = g_tcols_resets;
        g_tfrag_entry_opq_gen = g_tlevel.generation;
        g_tfrag_entry_opq.assign(g_tlevel.entries.size(), 0);
        for (size_t i = 0; i < g_tlevel.entries.size(); ++i) {
            const TfragEntryGpu& e = g_tlevel.entries[i];
            if (!e.ok || e.colour_n == 0 || static_cast<size_t>(e.colour_slot) + e.colour_n > g_tcols.mirror.size()) continue;
            const uint32_t* c = &g_tcols.mirror[e.colour_slot];
            uint8_t opq = 1;
            for (uint32_t j = 0; j < e.colour_n && opq != 0; ++j) opq = (c[j] >> 24) >= 0x80u ? 1 : 0;
            g_tfrag_entry_opq[i] = opq;
        }
    }
    return entry < g_tfrag_entry_opq.size() && g_tfrag_entry_opq[entry] != 0;
}

#if defined(__WIIU__)
// True when a draw's fragments can fail its alpha test (so Pass 1 needs the `discard` shader and Pass 2 must run for it).
// When every sampled texel has alpha >= 0x80 (`k.opaque`) and/or every vertex colour has alpha >= 0x80 (`vert_opq`, >= 0x7f after
// morphing), `o.a * 255.0 >= 127.0` for 100% of fragments; under ATST GEQUAL (`5`) with AREF <= 0x7f (e.g. world TEST_1 0x5360b:
// ATST=5, AREF=0x60) or ATST GREATER (`6`) with AREF < 0x7f, `pass` is guaranteed true for every pixel.
bool draw_needs_pass2(const Key& k, uint32_t fl, bool vert_opq) {
    if ((fl & 8u) == 0) return false;
    const uint32_t atst = (fl >> 4) & 7u, aref = (fl >> 8) & 0xffu;
    if (!((atst == 5u && aref <= 0x7fu) || (atst == 6u && aref < 0x7fu))) return true;
    const bool tme = (fl & 1u) != 0;
    const uint32_t tfx = (k.word >> 1) & 3u, tcc = (k.word >> 3) & 1u;
    const bool tex_opq = !tme || ((k.word & 1u) != 0) || k.opaque;
    if (!tme || tcc == 0u) return !vert_opq;
    if (tfx == 1u || tfx == 3u) return !tex_opq;
    return !(tex_opq && vert_opq);
}

// orig: (host) ((2026-10-30) the Wii U's late sky, mrp_world_gx2.cpp) whether every pixel a draw's first pass writes has alpha >= 0x80
// (the texture function's alpha from the texture's sampled levels and the vertices' alphas, as draw_needs_pass2 reads them): blended
// as ALPHA_1 0x44 does, such a pixel is the source alone - what was drawn behind it does not show
bool draw_opaque(const Key& k, uint32_t fl, bool vert_opq) {
    const bool tme = (fl & 1u) != 0;
    const uint32_t tfx = (k.word >> 1) & 3u, tcc = (k.word >> 3) & 1u;
    const bool tex_opq = !tme || ((k.word & 1u) != 0) || k.opaque;
    if (!tme || tcc == 0u) return vert_opq;
    if (tfx == 1u || tfx == 3u) return tex_opq;
    return tex_opq && vert_opq;
}

// ((2026-10-31) RAC1_MRPW_PKT_MEMO: 1 the Wii U's default, 0 the PC's; =2 testing, every replay checked against the full replay) The host's
// ties / shrubs come packet by packet, each packet for every instance of its class at that LOD in a row (static_frame_build's order): the
// same template, texture prims and incoming GS state, so the same runs, keys, units and batch keys - only the instance (and the pass 2 flag
// its vertices' alpha gives) differs. A packet's replay whose GS registers came out as they went in (no value changed: GsFront::gen) and
// whose texture units added none to the frame's epoch is kept; the next packet with the same inputs - template, texture prims, table, the
// emit flags, the registers untouched since (gen), the epochs as they were - appends the kept runs' draw records and commands, its batches
// decided as the full replay decides them, without the A+D writes, key_now, the units' search and batch_key of every run. The same output by
// construction (the replay is a function of those inputs). Also the world's view-projection times the packet's view kept per view
// (vp * V, the product the instance's clip starts with: the same doubles).
#endif
// (host, RAC1_PERF_PKT_MEMO; found while profiling a low-end target) The host's ties / shrubs come packet by packet, each packet for
// every instance of its class at that LOD in a row (static_frame_build's order): the same template, texture prims and incoming GS
// state, so the same runs, keys, texture units and batch keys - only the instance (and its vertices' alpha, RAC1_PERF_OPAQUE)
// differs. A packet's replay whose GS registers read before it wrote them came out as they went in, and that opened no epoch, is kept;
// the next packet with the same inputs - template, texture prims, table, the emit flags, the registers untouched since (GsFront::gen),
// the epochs as they were - appends the kept runs' draw records and commands, its batches decided as the full replay decides them,
// without the A+D writes, key_now, the units' search and batch_key of every run: the same output (the replay is a function of those
// inputs). Also the view-projection times the packet's view kept per view (vp * V * R is (vp * V) * R: the same doubles).
// 1 on (default), 0 off, 2 a check: every reuse compared with the full replay (the report's count of differences must be 0).
// orig: (host)
int pkt_memo_mode() {
    static const int m = std::getenv("RAC1_PERF_PKT_MEMO") != nullptr ? std::atoi(std::getenv("RAC1_PERF_PKT_MEMO")) : 1;
    return m;
}
struct PktMemo {
    bool valid = false;
    const void* key = nullptr;
    const Tpl* t = nullptr;
    int32_t table = 0;
    uint32_t tex = 0, ntex = 0;
    bool shadow = false, view_only = false, gif = false, sky = false;
    uint16_t views = 0;
    uint64_t gen = 0;
    size_t epochs = 0, epoch_back = 0;
    uint64_t tex_ok = 0, tex_missing = 0;  // (key_now's counts over the packet, added again by a replay)
    struct Run {
        Key k;  // (word / layer cleared: the batch's)
        RKey rk;
        uint32_t word = 0, layer = 0, fl = 0, fogcol = 0, unit = 0, count = 0, first = 0;
        int epoch = -1;
#if defined(__WIIU__)
        bool p2[2] = {};  // (pass 2 for the instance's vertices not opaque / opaque: the draw record's, the Wii U's GX2 backend reads it)
#endif
        uint8_t astate[2] = {2, 2};  // (RAC1_PERF_OPAQUE: for an instance whose vertices are not / are opaque)
        bool ate = false;
    };
    std::vector<Run> runs;
#if defined(__WIIU__)
    // the view-projection times a view (vp * V), for one build
    int32_t vv_view = -2;
    glm::dmat4 vv{1.0};
};
PktMemo g_pkt_memo;
// orig: (host) a draw record's 8 words appended (the vector's initializer-list insert, generic, was ~10% of gpu_packet on the Wii U)
inline void cmds_put(std::vector<uint32_t>& c, uint32_t a, uint32_t b, uint32_t d, uint32_t e, uint32_t f, uint32_t g) {
#if defined(__WIIU__)
    vec_room_zeroed(c, 8);
#endif
    c.push_back(a);
    c.push_back(b);
    c.push_back(d);
    c.push_back(e);
    c.push_back(f);
    c.push_back(0u);
    c.push_back(g);
    c.push_back(0u);
}
#else
    int32_t vv_view = -2;  // (the view-projection times a view, for one build)
    glm::dmat4 vv{1.0};
};
PktMemo g_pkt_memo;
#endif
uint64_t g_memo_hits = 0, g_memo_packets = 0, g_memo_checked = 0, g_memo_bad = 0;

// orig: (host) a GPU path packet (tie A / shrub A): its instance record, its template's runs as draw commands with the GS state
// at each (its texture prims' A+D from the instance's VU1 memory applied to the registers as the GS would)
#if defined(__WIIU__)
#if defined(__WIIU__)
bool part_time_on();
// ((2026-11-03) RAC1_WIIU_PREP_TIME) gpu_packet's time by part: the instance's data made (its first packet in the frame), the replays of the
// packet before's runs, the full packets; their counts
struct PktTime {
    double inst = 0, replay = 0, full = 0;
    uint64_t n_inst = 0, n_replay = 0, n_full = 0, n_runs = 0;
} g_pkt_time;
#endif
void gpu_packet(GsFront& g, Frame& F, const ScenePacket& p, const glm::dmat4& vp) {
#if defined(__WIIU__)
    const bool timed = part_time_on();
    const double pt0 = timed ? now_ms() : 0.0;
    double pt1 = pt0;
    struct PktTimeEnd {
        bool on;
        const double& t1;
        bool* replayed;
        ~PktTimeEnd() {
            if (!on) return;
            const double d = now_ms() - t1;
            if (*replayed) {
                g_pkt_time.replay += d;
                ++g_pkt_time.n_replay;
            } else {
                g_pkt_time.full += d;
                ++g_pkt_time.n_full;
            }
        }
    };
    bool pt_replayed = false;
    PktTimeEnd pt_end{timed, pt1, &pt_replayed};
#endif
#else
void gpu_packet(GsFront& g, Frame& F, const ScenePacket& p, const glm::dmat4& vp) {
#endif
    const Level& L = g_level;
    const void* key = p.tie != nullptr ? static_cast<const void*>(p.tie) : static_cast<const void*>(p.shrub);
    const int memo_mode = pkt_memo_mode();
    PktMemo& M = g_pkt_memo;
    const Tpl* tp = nullptr;
    if (memo_mode != 0 && M.valid && M.key == key) {
        tp = M.t;
    } else {
        const auto it = L.tpl.find(key);
        if (it != L.tpl.end()) tp = &it->second;
    }
    if (tp == nullptr || p.inst >= F.scene.insts.size()) return;
    const Tpl& t = *tp;
    const SceneInst& si = F.scene.insts[p.inst];
    // (RAC1_PERF_OPAQUE) its vertices' alpha: a shrub's the instance's, a tie's its resident colours' (tie_vert_opaque)
    const bool vert_opq = perf_opaque() != 0 && (p.shrub != nullptr ? si.alpha >= 0x80u : tie_vert_opaque(si));
    // (an instance drawn by several packets - the host's ties / shrubs, each packet of its LOD - made once)
    if (F.inst_of.size() < F.scene.insts.size()) F.inst_of.resize(F.scene.insts.size(), 0xffffffffu);
    uint32_t inst = F.inst_of[p.inst];
    if (inst == 0xffffffffu) {
    InstGpu ig{};
    glm::dmat4 R;
    for (int r = 0; r < 4; ++r) {
        R[r] = glm::dvec4(si.rows[r][0], si.rows[r][1], si.rows[r][2], si.rows[r][3]);
        for (int l = 0; l < 4; ++l) ig.rows[r * 4 + l] = si.rows[r][l];
    }
    glm::mat4 clip;
    if (memo_mode != 0) {  // ((vp * V) once per view)
        if (M.vv_view != p.view) {
            glm::dmat4 V(0.0);
            if (p.view >= 0 && static_cast<size_t>(p.view) < F.scene.views.size()) std::memcpy(&V[0][0], F.scene.views[static_cast<size_t>(p.view)].data(), sizeof(double) * 16);
            M.vv = vp * V;
            M.vv_view = p.view;
        }
        clip = glm::mat4(M.vv * R);
    } else {
        glm::dmat4 V(0.0);
        if (p.view >= 0 && static_cast<size_t>(p.view) < F.scene.views.size()) std::memcpy(&V[0][0], F.scene.views[static_cast<size_t>(p.view)].data(), sizeof(double) * 16);
        clip = glm::mat4(vp * V * R);
    }
    std::memcpy(ig.clip, glm::value_ptr(clip), sizeof ig.clip);
    std::memcpy(ig.morph, si.morph, sizeof ig.morph);
    ig.info[0] = si.colour_first;
    ig.info[1] = si.fog;
    ig.info[2] = si.alpha;
    ig.info[3] = (p.shrub != nullptr ? 1u : 0u) | (si.resident ? 2u : 0u);
    inst = static_cast<uint32_t>(F.insts.size());
    F.inst_of[p.inst] = inst;
#if defined(__WIIU__)
#if defined(__WIIU__)
    vec_room_zeroed(F.insts, 1);
#endif
    F.insts.push_back(ig);
    F.inst_box.push_back({1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f});  // (none yet: its packets' boxes below)
#if defined(__WIIU__)
    if (timed) {
        pt1 = now_ms();
        g_pkt_time.inst += pt1 - pt0;
        ++g_pkt_time.n_inst;
    }
#endif
    }
#if !defined(__WIIU__)  // ((2026-11-09) the Wii U draws no reflections' views: 8 corners in doubles a packet, ~1 us each, not made)
    // (Water Reflections' views cull by it: the instance's world bounding sphere grown by this packet's template's box, through the
    // view's matrix to the world and the instance's rows - an instance is drawn by several packets, each a part of it. Made only
    // when such a view can be drawn this frame (the row on, with Surface Detail: mrp_reflect_pass draws none otherwise); an
    // instance without a box is never left out, as before the views culled. RAC1_PERF_REFLECT_BOX=0: always, as before)
    static const bool box_always = perf::switch_value("RAC1_PERF_REFLECT_BOX", 1) == 0;
    if (box_always || (g_water_reflections > 0 && g_surface_detail > 0)) {
        std::array<float, 6>& bx = F.inst_box[inst];
        if (std::isnan(bx[0])) {
            // (a box that could not be taken: never left out)
        } else if (t.bmin[0] > t.bmax[0]) {
            bx[0] = std::numeric_limits<float>::quiet_NaN();
        } else {
            glm::dmat4 V(0.0), Rw;
            if (p.view >= 0 && static_cast<size_t>(p.view) < F.scene.views.size()) std::memcpy(&V[0][0], F.scene.views[static_cast<size_t>(p.view)].data(), sizeof(double) * 16);
            for (int r = 0; r < 4; ++r) Rw[r] = glm::dvec4(si.rows[r][0], si.rows[r][1], si.rows[r][2], si.rows[r][3]);
            const glm::dmat4 W = V * Rw;
            bool ok = true;
            for (int c = 0; c < 8 && ok; ++c) {
                const glm::dvec4 q = W * glm::dvec4((c & 1) ? t.bmax[0] : t.bmin[0], (c & 2) ? t.bmax[1] : t.bmin[1], (c & 4) ? t.bmax[2] : t.bmin[2], 1.0);
                ok = q.w > 1e-6 && std::isfinite(q.x + q.y + q.z);
                if (!ok) break;
                const bool first = bx[0] > bx[3];
                for (int k = 0; k < 3; ++k) {
                    const float v = static_cast<float>(q[k] / q.w);
                    bx[k] = first && c == 0 ? v : std::min(bx[k], v);
                    bx[3 + k] = first && c == 0 ? v : std::max(bx[3 + k], v);
                }
            }
            if (!ok) bx[0] = std::numeric_limits<float>::quiet_NaN();
        }
    }
#endif
#else
    F.insts.push_back(ig);
    F.inst_box.push_back({1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f});  // (none yet: its packets' boxes below)
    }
    // (Water Reflections' views cull by it: the instance's world bounding sphere grown by this packet's template's box, through the
    // view's matrix to the world and the instance's rows - an instance is drawn by several packets, each a part of it. Made only
    // when such a view can be drawn this frame (the row on, with Surface Detail: mrp_reflect_pass draws none otherwise); an
    // instance without a box is never left out, as before the views culled. RAC1_PERF_REFLECT_BOX=0: always, as before)
    static const bool box_always = perf::switch_value("RAC1_PERF_REFLECT_BOX", 1) == 0;
    if (box_always || (g_water_reflections > 0 && g_surface_detail > 0)) {
        std::array<float, 6>& bx = F.inst_box[inst];
        if (std::isnan(bx[0])) {
            // (a box that could not be taken: never left out)
        } else if (t.bmin[0] > t.bmax[0]) {
            bx[0] = std::numeric_limits<float>::quiet_NaN();
        } else {
            glm::dmat4 V(0.0), Rw;
            if (p.view >= 0 && static_cast<size_t>(p.view) < F.scene.views.size()) std::memcpy(&V[0][0], F.scene.views[static_cast<size_t>(p.view)].data(), sizeof(double) * 16);
            for (int r = 0; r < 4; ++r) Rw[r] = glm::dvec4(si.rows[r][0], si.rows[r][1], si.rows[r][2], si.rows[r][3]);
            const glm::dmat4 W = V * Rw;
            bool ok = true;
            for (int c = 0; c < 8 && ok; ++c) {
                const glm::dvec4 q = W * glm::dvec4((c & 1) ? t.bmax[0] : t.bmin[0], (c & 2) ? t.bmax[1] : t.bmin[1], (c & 4) ? t.bmax[2] : t.bmin[2], 1.0);
                ok = q.w > 1e-6 && std::isfinite(q.x + q.y + q.z);
                if (!ok) break;
                const bool first = bx[0] > bx[3];
                for (int k = 0; k < 3; ++k) {
                    const float v = static_cast<float>(q[k] / q.w);
                    bx[k] = first && c == 0 ? v : std::min(bx[k], v);
                    bx[3 + k] = first && c == 0 ? v : std::max(bx[3 + k], v);
                }
            }
            if (!ok) bx[0] = std::numeric_limits<float>::quiet_NaN();
        }
    }
#endif
    // (RAC1_PERF_PKT_MEMO) the kept runs appended when this packet's inputs are the kept one's
    const bool memo_hit = memo_mode != 0 && M.valid && M.key == key && M.table == p.table && M.tex == p.tex && M.ntex == p.ntex && M.shadow == g_shadow_emit &&
                          M.views == (g_shadow_emit ? g_shadow_emit_views : 0) && M.view_only == g_view_only_emit && M.gif == g.gif_now && M.sky == g.sky_now &&
                          M.gen == g.gen && M.epochs == F.epochs.size() && M.epoch_back == (F.epochs.empty() ? 0 : F.epochs.back().size());
    ++g_memo_packets;
    auto replay = [&] {
        for (const PktMemo::Run& r : M.runs) {
            const uint32_t cmd = static_cast<uint32_t>(F.cmds.size() / 8);
#if defined(__WIIU__)
            cmds_put(F.cmds, inst, r.word, r.layer, r.fl, r.fogcol, r.p2[vert_opq ? 1 : 0] ? 1u : 0u);
#else
            F.cmds.insert(F.cmds.end(), {inst, r.word, r.layer, r.fl, r.fogcol, 0u, 0u, 0u});
#endif
            if (F.batches.empty() || F.batches.back().tfrag || !(F.batches.back().rk == r.rk) || (r.rk.pass2 != 0 && !F.merge_afail && !(F.batches.back().key == r.k)) ||
                (r.unit != 0 && F.batches.back().epoch >= 0 && F.batches.back().epoch != r.epoch)) {
                F.batches.push_back(Batch{r.k, true, false, static_cast<uint32_t>(F.draws.size()), 0, r.rk});
            }
            if (r.unit != 0) F.batches.back().epoch = r.epoch;
            note_run(F.p2runs, F.batches.back(), static_cast<uint32_t>(F.draws.size()), 1, r.astate[vert_opq ? 1 : 0]);
#if defined(__WIIU__)
            vec_room_zeroed(F.draws, 1);
#endif
            F.draws.push_back(DrawCmd{r.count, 1, r.first, static_cast<int32_t>(t.first_vertex), cmd});
            if (r.ate) F.batches.back().ate = true;
            ++F.batches.back().count;
            split_last_draw(F, r.astate[vert_opq ? 1 : 0]);
            g_st.triangles += r.count / 3;
        }
        g_st.tex_ok += M.tex_ok;
        g_st.tex_missing += M.tex_missing;
        g.queue.clear();
        ++g_st.gpu_packets;
    };
    // (=2: the replay made, its output kept aside and taken back, then the full replay compared with it)
    std::vector<uint32_t> chk_cmds;
    std::vector<DrawCmd> chk_draws;
    std::vector<Batch> chk_batches;
    std::vector<P2Run> chk_runs;
    size_t chk_c = 0, chk_d = 0, chk_b = 0, chk_r = 0;
    bool chk = false;
    if (memo_hit) {
        ++g_memo_hits;
        if (memo_mode != 2) {
#if defined(__WIIU__)
            pt_replayed = true;
#endif
            replay();
            return;
        }
        chk = true;
        chk_c = F.cmds.size();
        chk_d = F.draws.size();
        chk_b = F.batches.size();
        chk_r = F.p2runs.size();
        const Batch back = F.batches.empty() ? Batch{} : F.batches.back();
        const P2Run rback = F.p2runs.empty() ? P2Run{} : F.p2runs.back();
        const uint64_t tri = g_st.triangles, tok = g_st.tex_ok, tmiss = g_st.tex_missing, gp = g_st.gpu_packets;
        replay();
        chk_cmds.assign(F.cmds.begin() + static_cast<std::ptrdiff_t>(chk_c), F.cmds.end());
        chk_draws.assign(F.draws.begin() + static_cast<std::ptrdiff_t>(chk_d), F.draws.end());
        chk_batches.assign(F.batches.begin() + static_cast<std::ptrdiff_t>(chk_b == 0 ? 0 : chk_b - 1), F.batches.end());
        chk_runs.assign(F.p2runs.begin() + static_cast<std::ptrdiff_t>(chk_r == 0 ? 0 : chk_r - 1), F.p2runs.end());
        F.cmds.resize(chk_c);
        F.draws.resize(chk_d);
        F.batches.resize(chk_b);
        F.p2runs.resize(chk_r);
        if (chk_b != 0) F.batches.back() = back;
        if (chk_r != 0) F.p2runs.back() = rback;
        g_st.triangles = tri;
        g_st.tex_ok = tok;
        g_st.tex_missing = tmiss;
        g_st.gpu_packets = gp;
    }
    // (the full replay, kept for the next packet when the registers its keys read before writing them come out as they went in, and it
    // opened no epoch)
    const uint64_t tok0 = g_st.tex_ok, tmiss0 = g_st.tex_missing;
    const size_t ep0 = F.epochs.size();
    const bool record = memo_mode != 0;
    uint64_t wmask[2] = {}, rmask[2] = {};  // (the registers written by this packet / read by its keys before it wrote them)
    std::pair<uint8_t, uint64_t> reads[24];
    int nreads = 0;
    bool reads_over = false;
    auto note_write = [&](uint32_t r) { wmask[(r >> 6) & 1] |= 1ull << (r & 63); };
    auto note_read = [&](uint32_t r) {
        const uint64_t bit = 1ull << (r & 63);
        if ((wmask[(r >> 6) & 1] & bit) != 0 || (rmask[(r >> 6) & 1] & bit) != 0) return;
        rmask[(r >> 6) & 1] |= bit;
        if (nreads == 24) reads_over = true;
        else reads[nreads++] = {static_cast<uint8_t>(r), g.regs[r]};
    };
    if (record) {
        M.valid = false;
        M.runs.clear();
    }
    const uint32_t n = p.tie != nullptr ? 5u : 4u;  // (the A+D qwords of a tie texture slot / a shrub prim)
    auto apply = [&](int slot) {
        for (uint32_t r = 0; r < n; ++r) {
            const uint32_t at = static_cast<uint32_t>(slot) * n + r;
            if (at >= p.ntex) break;
            const auto& q = F.scene.tex[p.tex + at];
            g.write(q[2] & 0xff, static_cast<uint64_t>(q[0]) | static_cast<uint64_t>(q[1]) << 32);
            if (record) note_write(q[2] & 0x7f);
        }
    };
    int applied = -1;
    for (const TplRun& run : t.runs) {
        if (run.slot >= 0 && run.slot != applied) {
            apply(run.slot);
            applied = run.slot;
        }
        if (g.regs[0] != run.prim) ++g.gen;
        g.regs[0] = run.prim;
        if (record) {  // (what key_now reads: GsFront::prim, the context's TEST / ALPHA / ZBUF, FOGCOL; textured: TEX0 / TEX1 / CLAMP; a GIF stream's MIPTBP1)
            note_write(0);
            note_read(0x1a);
            note_read(0x1b);
            const uint64_t pr = g.prim();
            const uint32_t ctx = field(pr, 9, 1);
            note_read(0x47 + ctx);
            note_read(0x42 + ctx);
            note_read(0x4e + ctx);
            note_read(0x3d);
            if (field(pr, 4, 1) != 0) {
                note_read(0x06 + ctx);
                note_read(0x14 + ctx);
                note_read(0x08 + ctx);
                note_read(0x34 + ctx);
            }
        }
        Key k = g.key_now(p.table);
        const uint32_t cmd = static_cast<uint32_t>(F.cmds.size() / 8);
        // (the texture's unit in the frame's current epoch; a new epoch, so a new batch, when the 15 units are taken)
        uint32_t unit = 0;
        if (k.bucket >= 0 && field(k.prim, 4, 1) != 0) {
            if (F.epochs.empty()) F.epochs.emplace_back();
            auto& ep = F.epochs.back();
            const std::pair<int, uint32_t> combo{k.bucket, k.sampler};
            size_t u = std::find(ep.begin(), ep.end(), combo) - ep.begin();
            if (u == ep.size()) {
                if (ep.size() == 15) {
                    F.epochs.emplace_back();
                    u = 0;
                }
                F.epochs.back().push_back(combo);
            }
            unit = static_cast<uint32_t>(u) + 1;
        }
        const uint32_t fl = draw_flags(k, unit);
#if defined(__WIIU__)
        const bool pass2 = draw_needs_pass2(k, fl, vert_opq);  // (the draw record's: the Wii U's GX2 backend reads it)
        const uint8_t astate = perf_opaque() != 0 ? alpha_state(k, fl, vert_opq) : 2;
        cmds_put(F.cmds, inst, k.word, k.layer, fl, k.fogcol, pass2 ? 1u : 0u);
#else
        const uint8_t astate = perf_opaque() != 0 ? alpha_state(k, fl, vert_opq) : 2;
        F.cmds.insert(F.cmds.end(), {inst, k.word, k.layer, fl, k.fogcol, 0u, 0u, 0u});
#endif
        k.word = 0;
        k.layer = 0;
        RKey rk = batch_key(k, true, false);
        rk.shadow = g_shadow_emit;
        rk.views = g_shadow_emit ? g_shadow_emit_views : 0;
        const int epoch = F.epochs.empty() ? -1 : static_cast<int>(F.epochs.size()) - 1;
        if (F.batches.empty() || F.batches.back().tfrag || !(F.batches.back().rk == rk) || (rk.pass2 != 0 && !F.merge_afail && !(F.batches.back().key == k)) || (unit != 0 && F.batches.back().epoch >= 0 && F.batches.back().epoch != epoch)) {
            F.batches.push_back(Batch{k, true, false, static_cast<uint32_t>(F.draws.size()), 0});
            F.batches.back().rk = rk;
        }
        if (unit != 0) F.batches.back().epoch = epoch;
        note_run(F.p2runs, F.batches.back(), static_cast<uint32_t>(F.draws.size()), 1, astate);
#if defined(__WIIU__)
        vec_room_zeroed(F.draws, 1);
#endif
        F.draws.push_back(DrawCmd{run.count, 1, t.first_index + run.first, static_cast<int32_t>(t.first_vertex), cmd});
        const bool ate = field(k.test, 0, 1) != 0 && field(k.test, 1, 3) != 1;
        if (ate) F.batches.back().ate = true;  // (ATST ALWAYS: no test)
        ++F.batches.back().count;
        split_last_draw(F, astate);
        g_st.triangles += run.count / 3;
        if (record) {
            PktMemo::Run r;
            r.k = k;
            r.rk = rk;
            r.word = F.cmds[8 * static_cast<size_t>(cmd) + 1];
            r.layer = F.cmds[8 * static_cast<size_t>(cmd) + 2];
            r.fl = fl;
            r.fogcol = F.cmds[8 * static_cast<size_t>(cmd) + 4];
            r.unit = unit;
            r.count = run.count;
            r.first = t.first_index + run.first;
            r.epoch = epoch;
#if defined(__WIIU__)
            Key kf = k;  // (pass 2 for either kind of instance: draw_needs_pass2 / alpha_state read the texture's word, cleared in k)
            kf.word = r.word;
            r.p2[0] = draw_needs_pass2(kf, fl, false);
            r.p2[1] = draw_needs_pass2(kf, fl, true);
            if (perf_opaque() != 0) {
#else
            if (perf_opaque() != 0) {  // (alpha_state reads the texture's word, cleared in k)
                Key kf = k;
                kf.word = r.word;
#endif
                r.astate[0] = alpha_state(kf, fl, false);
                r.astate[1] = alpha_state(kf, fl, true);
            }
            r.ate = ate;
            M.runs.push_back(r);
        }
    }
    if (t.last_slot >= 0 && t.last_slot != applied) apply(t.last_slot);
    if (t.has_prim) {
        if (g.regs[0] != t.last_prim) ++g.gen;
        g.regs[0] = t.last_prim;
    }
    g.queue.clear();
    ++g_st.gpu_packets;
    if (record) {  // (kept when the registers it read before writing them are as they were, and no epoch opened)
        bool fixed = !reads_over && F.epochs.size() == ep0 && p.table >= 1 && p.table <= 2;
        for (int i = 0; fixed && i < nreads; ++i) fixed = g.regs[reads[i].first] == reads[i].second;
        M.valid = fixed;
        M.key = key;
        M.t = &t;
        M.table = p.table;
        M.tex = p.tex;
        M.ntex = p.ntex;
        M.shadow = g_shadow_emit;
        M.views = g_shadow_emit ? g_shadow_emit_views : 0;
        M.view_only = g_view_only_emit;
        M.gif = g.gif_now;
        M.sky = g.sky_now;
        M.gen = g.gen;
        M.epochs = F.epochs.size();
        M.epoch_back = F.epochs.empty() ? 0 : F.epochs.back().size();
        M.tex_ok = g_st.tex_ok - tok0;
        M.tex_missing = g_st.tex_missing - tmiss0;
    }
    if (chk) {  // (=2: the replay's output against this one's)
        ++g_memo_checked;
        bool same = chk_cmds.size() == F.cmds.size() - chk_c && std::equal(chk_cmds.begin(), chk_cmds.end(), F.cmds.begin() + static_cast<std::ptrdiff_t>(chk_c));
        same = same && chk_draws.size() == F.draws.size() - chk_d;
        for (size_t i = 0; same && i < chk_draws.size(); ++i) {
            const DrawCmd &a = chk_draws[i], &b = F.draws[chk_d + i];
            same = a.count == b.count && a.instances == b.instances && a.first_index == b.first_index && a.base_vertex == b.base_vertex && a.base_instance == b.base_instance;
        }
        const size_t b0 = chk_b == 0 ? 0 : chk_b - 1;
        same = same && chk_batches.size() == F.batches.size() - b0;
        for (size_t i = 0; same && i < chk_batches.size(); ++i) {
            const Batch &a = chk_batches[i], &b = F.batches[b0 + i];
            same = a.key == b.key && a.gpu == b.gpu && a.sky == b.sky && a.first == b.first && a.count == b.count && a.rk == b.rk && a.epoch == b.epoch && a.tfrag == b.tfrag &&
#if defined(__WIIU__)
                   a.ate == b.ate && a.host == b.host && a.r0 == b.r0 && a.rn == b.rn && a.runs_ok == b.runs_ok;
#else
                   a.ate == b.ate && a.r0 == b.r0 && a.rn == b.rn && a.runs_ok == b.runs_ok;
#endif
        }
        const size_t r0 = chk_r == 0 ? 0 : chk_r - 1;
        same = same && chk_runs.size() == F.p2runs.size() - r0;
        for (size_t i = 0; same && i < chk_runs.size(); ++i) {
            const P2Run &a = chk_runs[i], &b = F.p2runs[r0 + i];
            same = a.first == b.first && a.count == b.count && a.state == b.state;
        }
        if (!same && g_memo_bad++ < 5) std::printf("[perf] packet memo: a replay differs from the full one (packet %p, instance %u)\n", key, inst);
    }
}

// orig: (host) RAC1_RT (testing, ray tracing: mrp_rt.h): the level's static world as clusters and instances - every tie
// instance (its class's finest LOD's packets), every shrub instance (its packets; not the far billboards), every tfrag entry (its near
// image's raw records, unmorphed: the start 0x014 / tfrag B on a view of their own); the partitions by zone cell (ties, tfrags), the
// shrubs in one of their own. The instances' matrices as the tie / shrub passes read them (data +0 .. +0x30, the scale +0x3c: world =
// position + M p / 1024), no wind. Phase 2: per triangle its shading (RtTri) - the texture its run's GS state names (the GS state
// replayed as the draws do: a tie / shrub packet's texture slots from the level's class tables, a tfrag run's texture prims from
// its image), its vertices' texture coordinates and colour indices
RtLevelGeometry rt_gather(const Level& L) {
    RtLevelGeometry g;
    g.level = L.id;
    for (const Bucket& b : L.buckets) g.textures.push_back(reinterpret_cast<uint64_t>(b.vk_tex.view));
    const int merged = mrp_rt_cluster_mode();
    constexpr uint32_t kUnzoned = 0x80;  // (the shrubs' partition; the zone cells' are 0 .. 0x7f)
    g.partitions = kUnzoned + 1;
    static Frame gs_frame;  // (the GS state's replay: key_now's texture lookups only)
    GsFront gs(gs_frame);
    gs.regs[0x1a] = 1;  // (PRMODECONT: PRIM's own attributes)
    // a triangle's texture from the replay's state (`table`: 0 tfrag, 1 tie, 2 shrub)
    auto tri_tex = [&](int table, RtTri& t) {
        const Key k = gs.key_now(table);
        if (field(k.prim, 4, 1) == 0 || k.bucket < 0 || (k.word & 1u) != 0) {
            t.tex = 0xffu;
            t.word = 1u;
            return true;
        }
        t.tex = static_cast<uint32_t>(k.bucket & 0xff) | (k.layer << 8);
        t.word = (k.word & 0x00c0000eu) | (k.opaque ? 0x10u : 0u);
        return k.opaque;
    };
    // the density (RtTri::density) from the triangle's corners in its cluster's space
    auto tri_density = [](const float* a, const float* b, const float* c, RtTri& t) {
        const float e1[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float cx = e1[1] * e2[2] - e1[2] * e2[1], cy = e1[2] * e2[0] - e1[0] * e2[2], cz = e1[0] * e2[1] - e1[1] * e2[0];
        const float area = std::sqrt(cx * cx + cy * cy + cz * cz);
        const float uarea = std::fabs((t.uv[2] - t.uv[0]) * (t.uv[5] - t.uv[1]) - (t.uv[4] - t.uv[0]) * (t.uv[3] - t.uv[1]));
        t.density = area > 1e-12f && uarea > 1e-12f ? 0.5f * std::log2(uarea / area) : -30.0f;
    };
    // a packet template's triangles appended to `c`, each shaded from the run it is in (`slots`: the class's texture qwords, `n` a slot's)
    auto tpl_cluster = [&](const void* key, const StaticPacket& pk, int table, RtCluster& c) {
        const auto it = L.tpl.find(key);
        if (it == L.tpl.end()) return;
        const Tpl& t = it->second;
        uint32_t ni = 0;
        for (const TplRun& r : t.runs) ni = std::max(ni, r.first + r.count);
        uint32_t nv = 0;
        for (uint32_t k = 0; k < ni; ++k) nv = std::max(nv, L.tidx[t.first_index + k] + 1);
        const uint32_t base = static_cast<uint32_t>(c.pos.size() / 3);
        for (uint32_t v = 0; v < nv; ++v)
            for (int l = 0; l < 3; ++l) c.pos.push_back(static_cast<float>(L.tverts[t.first_vertex + v].pos[l]));
        for (uint32_t k = 0; k < ni; ++k) c.idx.push_back(base + L.tidx[t.first_index + k]);
        const uint32_t n = table == 1 ? 5u : 4u;  // (the A+D qwords of a tie texture slot / a shrub prim, as gpu_packet)
        c.tri.resize(c.idx.size() / 3);
        const uint32_t t0 = static_cast<uint32_t>(c.tri.size()) - ni / 3;
        int applied = -1;
        for (const TplRun& run : t.runs) {
            if (run.slot >= 0 && run.slot != applied) {
                for (uint32_t r = 0; r < n; ++r) {
                    const uint32_t at = static_cast<uint32_t>(run.slot) * n + r;
                    if (at >= pk.ntex || pk.tex_first + at >= g_slevel.tex.size()) break;
                    const auto& q = g_slevel.tex[pk.tex_first + at];
                    gs.write(q[2] & 0xff, static_cast<uint64_t>(q[0]) | static_cast<uint64_t>(q[1]) << 32);
                }
                applied = run.slot;
            }
            gs.regs[0] = run.prim;
            RtTri proto;
            if (!tri_tex(table, proto)) c.opaque = false;
            for (uint32_t k = run.first; k + 2 < run.first + run.count; k += 3) {
                RtTri tr = proto;
                const uint32_t* vi = &L.tidx[t.first_index + k];
                for (int j = 0; j < 3; ++j) {
                    const TVert& v = L.tverts[t.first_vertex + vi[j]];
                    const float q = v.uv[2] != 0 ? static_cast<float>(v.uv[2]) : 4096.0f;
                    tr.uv[2 * j] = static_cast<float>(v.uv[0]) / q;
                    tr.uv[2 * j + 1] = static_cast<float>(v.uv[1]) / q;
                    tr.col[j] = v.col[0];
                }
                const float* P = c.pos.data();
                tri_density(P + 3 * (base + vi[0]), P + 3 * (base + vi[1]), P + 3 * (base + vi[2]), tr);
                c.tri[t0 + k / 3] = tr;
            }
        }
    };
    auto inst_xform = [](uint32_t data, float x[12]) {  // (rows: world axis l = pos[l] + sum_r m[r][l] P[r] / 1024)
        float m[3][3], pos[4];
        for (uint32_t l = 0; l < 4; ++l) pos[l] = lwc1(data + 0x30 + 4 * l);
        for (uint32_t r = 0; r < 3; ++r)
            for (uint32_t l = 0; l < 3; ++l) m[r][l] = lwc1(data + 0x10 * r + 4 * l) * pos[3];
        for (int l = 0; l < 3; ++l) {
            for (int r = 0; r < 3; ++r) x[4 * l + r] = m[r][l] / 1024.0f;
            x[4 * l + 3] = pos[l];
        }
    };
    const ColourSource cs = colour_source();  // (the resident colours' slots: ResidentColours::tie_slot / shrub_slot)
    std::unordered_map<const void*, uint32_t> by_packet;
    uint32_t n_tie = 0, n_shrub = 0, n_tfrag = 0, n_tfrag_fail = 0;
    // the ties
    for (const StaticTieClass& tc : g_slevel.ties) {
        if (tc.lod[0].empty()) continue;
        const uint32_t flags = lhu(tc.rec + 0x24);
        if ((flags & 9) != 0) continue;
        std::vector<uint32_t> cl;  // (the clusters of an instance)
        if (merged != 0) {
            RtCluster c;
            for (const StaticPacket& pk : tc.lod[0]) tpl_cluster(pk.tie, pk, 1, c);
            if (c.idx.empty()) continue;
            cl.push_back(static_cast<uint32_t>(g.clusters.size()));
            g.clusters.push_back(std::move(c));
        } else {
            for (const StaticPacket& pk : tc.lod[0]) {
                auto it = by_packet.find(pk.tie);
                if (it == by_packet.end()) {
                    RtCluster c;
                    tpl_cluster(pk.tie, pk, 1, c);
                    it = by_packet.emplace(pk.tie, c.idx.empty() ? ~0u : static_cast<uint32_t>(g.clusters.size())).first;
                    if (!c.idx.empty()) g.clusters.push_back(std::move(c));
                }
                if (it->second != ~0u) cl.push_back(it->second);
            }
        }
        const uint32_t bounds = lwu(tc.rec + 0x28), n = lhu(tc.rec + 0x26);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t b = bounds + 0x20 * i;
            const uint32_t data = lwu(b + 0x10);
            RtInstance ri;
            inst_xform(data, ri.xform);
            ri.zmask = static_cast<uint8_t>(lbu(b + 0x18));
            ri.zcell = static_cast<uint8_t>(lbu(b + 0x19));
            ri.partition = ri.zcell < 0x80 ? ri.zcell : kUnzoned;
            {
                const uint32_t a = data + kTieColourOffset;
                const bool in = cs.tie_count != 0 && a >= cs.tie_data + kTieColourOffset && (a - cs.tie_data - kTieColourOffset) % kTieDataStride == 0 &&
                                (a - cs.tie_data - kTieColourOffset) / kTieDataStride < cs.tie_count;
                ri.colour = in ? (a - cs.tie_data - kTieColourOffset) / kTieDataStride * kTieColours : 0u;
            }
            ++n_tie;
            for (uint32_t c : cl) {
                ri.cluster = c;
                g.instances.push_back(ri);
            }
        }
    }
    // the shrubs (their instance data *(0x16049c) + 0x40 x the bounds' index; their colours *(0x1604a0) + 0x60 x the same)
    const uint32_t shrub_data = lwu(OV(0x0016049cu));
    for (const StaticShrubClass& sc : g_slevel.shrubs) {
        if (sc.packets.empty()) continue;
        const uint32_t flags = lhu(sc.rec + 0x14);
        if ((flags & 1) != 0) continue;
        std::vector<uint32_t> cl;
        for (size_t k = 0; k < sc.packets.size(); ++k) {
            const StaticPacket& pk = sc.packets[k];
            if (merged != 0) {
                if (k == 0) {
                    RtCluster c;
                    c.kind = 1;
                    for (const StaticPacket& q : sc.packets) tpl_cluster(q.shrub, q, 2, c);
                    if (c.idx.empty()) break;
                    cl.push_back(static_cast<uint32_t>(g.clusters.size()));
                    g.clusters.push_back(std::move(c));
                }
                break;
            }
            auto it = by_packet.find(pk.shrub);
            if (it == by_packet.end()) {
                RtCluster c;
                c.kind = 1;
                tpl_cluster(pk.shrub, pk, 2, c);
                it = by_packet.emplace(pk.shrub, c.idx.empty() ? ~0u : static_cast<uint32_t>(g.clusters.size())).first;
                if (!c.idx.empty()) g.clusters.push_back(std::move(c));
            }
            if (it->second != ~0u) cl.push_back(it->second);
        }
        const uint32_t bounds = lwu(sc.rec + 0x18), n = lhu(sc.rec + 0x16);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t b = bounds + 0x20 * i;
            const uint32_t idx = lhu(b + 0x18);
            RtInstance ri;
            inst_xform(shrub_data + 0x40 * idx, ri.xform);
            ri.partition = kUnzoned;
            ri.colour = idx < cs.shrub_count ? cs.tie_count * kTieColours + idx * kShrubColours : 0u;
            ++n_shrub;
            for (uint32_t c : cl) {
                ri.cluster = c;
                g.instances.push_back(ri);
            }
        }
    }
    // the tfrags: the near image's raw records (the start 0x014: no morph, no steps) on the identity view - the records' world x 1024
    // integer positions - their strips' triangles (each vertex at strip position >= 2 closes one); world space (an identity instance).
    // The colours given as their own indices (the raw records' colour is the colour table's entry: its index comes out), the constant
    // 0x290.x 1 (the texture coordinates divided by the records' w, as the draw's)
    std::map<uint32_t, uint32_t> by_cell;  // (merged: the zone cell's cluster)
    const float ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    uint32_t consts[4 * 14] = {};
    {
        const float one = 1.0f;
        std::memcpy(&consts[0], &one, 4);
    }
    std::vector<uint32_t> cindex(4096);
    for (uint32_t k = 0; k < cindex.size(); ++k) cindex[k] = k;
    std::vector<TfragCpuVertex> out;
    for (const TfragEntryGpu& e : g_tlevel.entries) {
        if (!e.ok) continue;
        const TfragPlan* p = e.plan(2, 0x014, false);
        if (p == nullptr) p = e.plan(2, 0x002, true);
        if (p == nullptr || e.colour_count[2] > cindex.size() || !tfrag_exec_cpu(e, *p, 2, cindex.data(), ident, consts, out) || out.size() != p->verts.size()) {
            ++n_tfrag_fail;
            continue;
        }
        const uint8_t zmask = static_cast<uint8_t>(lbu(e.ee + 0x3a)), zcell = static_cast<uint8_t>(lbu(e.ee + 0x3b));
        const uint32_t key = zcell < 0x80 ? (zcell << 8 | zmask) : 0xffffu;
        uint32_t ci;
        bool fresh = true;
        if (merged != 0 && by_cell.count(key) != 0) {
            ci = by_cell[key];
            fresh = false;
        } else {
            ci = static_cast<uint32_t>(g.clusters.size());
            g.clusters.emplace_back();
            g.clusters.back().kind = 2;
            if (merged != 0) by_cell[key] = ci;
        }
        RtCluster& c = g.clusters[ci];
        const uint32_t base = static_cast<uint32_t>(c.pos.size() / 3);
        for (const TfragCpuVertex& v : out)
            for (int l = 0; l < 3; ++l) c.pos.push_back(v.hp[static_cast<size_t>(l)] / 1024.0f);
        // the runs' textures (tfrag_packet: run r's texture prims at event r's qword), the triangles in emission order
        std::vector<RtTri> run_tri(p->runs.size());
        const std::vector<uint8_t>& img = e.image[2];
        for (size_t r = 0; r < p->runs.size() && r < p->events.size(); ++r) {
            const uint32_t at = p->events[r].at;
            for (uint32_t k = 0; k < 5; ++k) {
                uint32_t q[4] = {};
                if (16u * (at + k) + 16u <= img.size()) std::memcpy(q, img.data() + 16u * (at + k), 16);
                gs.write(q[2] & 0xff, static_cast<uint64_t>(q[0]) | static_cast<uint64_t>(q[1]) << 32);
            }
            gs.regs[0] = 0x1c;  // (a textured, Gouraud strip: the tag 0x292's PRIM)
            if (!tri_tex(0, run_tri[r])) c.opaque = false;
        }
        auto vtx = [&](size_t j, RtTri& tr, int s) {
            const TfragCpuVertex& v = out[j];
            float st[3];
            for (int l = 0; l < 3; ++l) std::memcpy(&st[l], &v.stq[static_cast<size_t>(l)], 4);
            const float q = st[2] != 0.0f ? st[2] : 1.0f;
            tr.uv[2 * s] = st[0] / q;
            tr.uv[2 * s + 1] = st[1] / q;
            const uint32_t k = (v.rgba[0] & 0xff) | (v.rgba[1] & 0xff) << 8;
            tr.col[s] = e.colour_slot + (k < e.colour_n ? k : 0u);
        };
        uint32_t tri = 0;
        size_t run = 0;
        for (size_t j = 2; j < p->verts.size(); ++j) {
            if (p->verts[j].pos < 2) continue;
            c.idx.insert(c.idx.end(), {base + static_cast<uint32_t>(j - 2), base + static_cast<uint32_t>(j - 1), base + static_cast<uint32_t>(j)});
            while (run + 1 < p->runs.size() && tri >= p->runs[run].first_tri + p->runs[run].ntri) ++run;
            RtTri tr = run < run_tri.size() ? run_tri[run] : RtTri{};
            vtx(j - 2, tr, 0);
            vtx(j - 1, tr, 1);
            vtx(j, tr, 2);
            const float* P = c.pos.data();
            tri_density(P + 3 * (base + j - 2), P + 3 * (base + j - 1), P + 3 * (base + j), tr);
            c.tri.push_back(tr);
            ++tri;
        }
        ++n_tfrag;
        if (!fresh) continue;
        RtInstance ri;
        ri.cluster = ci;
        ri.xform[0] = ri.xform[5] = ri.xform[10] = 1.0f;
        ri.zmask = zmask;
        ri.zcell = zcell;
        ri.partition = zcell < 0x80 ? zcell : kUnzoned;
        g.instances.push_back(ri);
    }
    char buf[256];
    std::snprintf(buf, sizeof buf, "%u tie instances, %u shrub instances, %u tfrag entries (%u without a near image)", n_tie, n_shrub, n_tfrag, n_tfrag_fail);
    g.source = buf;
    return g;
}

// orig: (host) a GPU path tfrag draw (mrp_tfrag_gpu.h): its vertices / triangles laid out in the compute program's buffers;
// the GS state along its strips replayed as GsFront would from its kicks (each run's texture prim's 5 A+D qwords - the image's, as
// the level load left them in EE memory -, the strips' tag 0x292 writing PRIM), each run's Key giving its draw's texture / GS state
// and the batches (as GsFront::triangle: a new batch when the GL state changes, or for an AFAIL second pass when the GS state does)
void tfrag_packet(GsFront& g, Frame& F, const ScenePacket& p) {
    const SceneFrame& S = F.scene;
    const TfragDraw& d = S.tfrag.draws[static_cast<size_t>(p.tfrag)];
    if (d.entry >= g_tlevel.entries.size()) return;
    const TfragEntryGpu& e = g_tlevel.entries[d.entry];
    const TfragPlan* pl = e.plan(d.lod, d.code, d.b);
    if (pl == nullptr) return;
    const bool vert_opq = perf_opaque() != 0 && tfrag_entry_opaque(d.entry);  // (RAC1_PERF_OPAQUE)
    TfragGpuFrame& T = F.tf;
    TfragGpuDraw gd{};
    gd.image = e.gpu_image[d.lod];
    gd.nq = static_cast<uint32_t>(e.image[d.lod].size() / 16);
    gd.plan = pl->gpu_first;
    gd.colour = e.colour_n != 0 ? e.colour_slot : 0xffffffffu;
    gd.col_addr = e.colour_addr[d.lod];
    gd.col_count = e.colour_count[d.lod];
    gd.view = d.view;
    gd.consts = d.consts;
    gd.wview = p.view >= 0 ? static_cast<uint32_t>(p.view) : 0;
    if (g_shadow_emit) gd.flags |= 0x80000000u;  // (a caster, no guard band ADC)
    gd.vbase = T.nverts;
    gd.ibase = T.nidx;
    gd.rbase = static_cast<uint32_t>(T.runs.size() / 4);
    T.nverts += static_cast<uint32_t>(pl->verts.size());
    T.nidx += 3 * pl->ntris;
    const auto& K = S.tfrag.consts[d.consts];
    const uint64_t tag = static_cast<uint64_t>(K[8]) | static_cast<uint64_t>(K[9]) << 32;  // (0x292)
    const uint64_t prim = (tag >> 47) & 0x7ff;
    const std::vector<uint8_t>& img = e.image[d.lod];
    for (size_t r = 0; r < pl->runs.size(); ++r) {
        const uint32_t at = pl->events[r].at;
        for (uint32_t k = 0; k < 5; ++k) {
            uint32_t q[4] = {};
            if (16u * (at + k) + 16u <= img.size()) std::memcpy(q, img.data() + 16u * (at + k), 16);
            g.write(q[2] & 0xff, static_cast<uint64_t>(q[0]) | static_cast<uint64_t>(q[1]) << 32);
        }
        g.write(0x00, prim);
        Key k = g.key_now(0);
        const uint32_t ntri = pl->runs[r].ntri;
        // the texture's unit in the frame's epoch, as the tie / shrub GPU path (gpu_packet): a batch's draws then share the GL state only
        // (the CPU path's batches break at every texture bucket / sampler change: ~60..180 tfrag batches a frame)
        uint32_t unit = 0;
        if (ntri != 0 && k.bucket >= 0 && field(k.prim, 4, 1) != 0) {
            if (F.epochs.empty()) F.epochs.emplace_back();
            auto& ep = F.epochs.back();
            const std::pair<int, uint32_t> combo{k.bucket, k.sampler};
            size_t u = std::find(ep.begin(), ep.end(), combo) - ep.begin();
            if (u == ep.size()) {
                if (ep.size() == 15) {
                    F.epochs.emplace_back();
                    u = 0;
                }
                F.epochs.back().push_back(combo);
            }
            unit = static_cast<uint32_t>(u) + 1;
        }
        const uint32_t fl = draw_flags(k, unit);
#if defined(__WIIU__)
        const bool run_pass2 = draw_needs_pass2(k, fl, vert_opq);  // (the Wii U's GX2 backend: TfragRange)
        const bool run_opaque = draw_opaque(k, fl, vert_opq);
#endif
        const uint8_t astate = perf_opaque() != 0 ? alpha_state(k, fl, vert_opq) : 2;
        T.runs.insert(T.runs.end(), {k.word, k.layer, fl, k.fogcol});
        if (ntri == 0) continue;
        k.word = 0;
        k.layer = 0;
        RKey rk = batch_key(k, true, false);
        rk.shadow = g_shadow_emit;
        rk.views = g_shadow_emit ? g_shadow_emit_views : 0;
        const int epoch = F.epochs.empty() ? -1 : static_cast<int>(F.epochs.size()) - 1;
        if (F.batches.empty() || !F.batches.back().tfrag || !(F.batches.back().rk == rk) || (rk.pass2 != 0 && !F.merge_afail && !(F.batches.back().key == k)) ||
            (unit != 0 && F.batches.back().epoch >= 0 && F.batches.back().epoch != epoch)) {
            F.batches.push_back(Batch{k, false, false, gd.ibase + 3 * pl->runs[r].first_tri, 0});
            F.batches.back().rk = rk;
            F.batches.back().tfrag = true;
        }
        if (unit != 0) F.batches.back().epoch = epoch;
        if (field(k.test, 0, 1) != 0 && field(k.test, 1, 3) != 1) F.batches.back().ate = true;  // (ATST ALWAYS: no test)
        note_run(F.p2runs, F.batches.back(), gd.ibase + 3 * pl->runs[r].first_tri, 3 * ntri, astate);
        F.batches.back().count += 3 * ntri;
        g_st.triangles += ntri;
#if defined(__WIIU__)
        const uint32_t first = gd.ibase + 3 * pl->runs[r].first_tri, batch = static_cast<uint32_t>(F.batches.size() - 1);
        auto& tr = F.tf_ranges;
        if (!tr.empty() && tr.back().batch == batch && tr.back().unit == unit && tr.back().pass2 == run_pass2 && tr.back().opaque == run_opaque &&
            tr.back().first + tr.back().count == first)
            tr.back().count += 3 * ntri;
        else
            tr.push_back({batch, first, 3 * ntri, unit, run_pass2, run_opaque});
    }
    g.queue.clear();
    T.draws.push_back(gd);
    F.tf_cpu.push_back({d.entry, pl, d.lod});
#else
    }
    g.queue.clear();
    T.draws.push_back(gd);
#endif
    ++g_st.tfrag_gpu_draws;
}

// orig: (host), RAC1_MRPW_TFRAG_VERIFY: the CPU reference's vertices / triangles of a GPU path tfrag draw (its kicks through a
// GsFront of its own from the same GS registers), kept to be compared with the compute program's
void tfrag_expect(const GsFront& g, Frame& F, const ScenePacket& p, uint32_t vbase) {
    static Frame tmp;
    tmp.v.clear();
    tmp.idx.clear();
    tmp.batches.clear();
    tmp.p2runs.clear();
    tmp.scene.views = F.scene.views;
    GsFront g2(tmp);
    g2.regs = g.regs;
    g2.packet(p);
    Frame::TfragExpect x;
    x.vbase = vbase;
    x.nverts = static_cast<uint32_t>(tmp.v.size());
    x.v = tmp.v;
    x.tri = tmp.idx;
    F.tf_expect.push_back(std::move(x));
}

// orig: (host) the frame's GPU vertices / triangles / batches from the scene
void build_triangles(Frame& F) {
    const Frame::BuildInputs& in = F.in;
    emissive_refresh();
    g_emis_frame = g_emis.on && in.modern_shadows != 0;  // (RAC1_EMISSIVE=0: the shaders ignore the emissive slots, uEmis[0])
    F.v.clear();
    F.idx.clear();
    F.batches.clear();
#if defined(__WIIU__)
    F.sky_host.clear();
#endif
    F.p2runs.clear();
    F.insts.clear();
    ++F.build_serial;
    F.inst_box.clear();
    F.cmds.clear();
    F.draws.clear();
    F.epochs.clear();
    F.inst_of.assign(F.scene.insts.size(), 0xffffffffu);
    // (host) the tfrag frame emptied with its vectors' storage kept, not made anew each frame (RAC1_PERF_TFRAG_ALLOC=0: made anew)
    static const bool tf_keep = std::getenv("RAC1_PERF_TFRAG_ALLOC") == nullptr || std::atoi(std::getenv("RAC1_PERF_TFRAG_ALLOC")) != 0;
    if (tf_keep) F.tf.clear();
    else F.tf = TfragGpuFrame{};
    F.tf_expect.clear();
#if defined(__WIIU__)
    F.tf_cpu.clear();
    F.tf_ranges.clear();
#if !defined(__WIIU__)
    F.tf_v.clear();
    F.tf_idx.clear();
#endif
    F.tf_ms = 0;
    F.sky_ms = 0;
#endif
    for (const auto& v : F.scene.tfrag.views) F.tf.vu_views.insert(F.tf.vu_views.end(), v.begin(), v.end());
    for (const auto& c : F.scene.tfrag.consts) F.tf.consts.insert(F.tf.consts.end(), c.begin(), c.end());
    if (!F.scene.tfrag.draws.empty())
        for (const auto& v : F.scene.views) F.tf.views.insert(F.tf.views.end(), v.begin(), v.end());
    {
        static const char* env = std::getenv("RAC1_MRPW_MERGE_AFAIL");
        F.merge_afail = env != nullptr ? std::atoi(env) != 0 : (F.scene.stat_draws[0] + F.scene.stat_draws[1]) != 0;
    }
    GsFront g(F);
#if defined(__WIIU__)
    g_pkt_memo.valid = false;  // ((2026-10-31) RAC1_MRPW_PKT_MEMO: nothing kept from another build - its view-projection, its templates)
    g_pkt_memo.vv_view = -2;
#endif
    // the GS's registers as the last chain read left them, before this frame's chain (the frame packets set them again: the
    // scene's DIRECT writes from the chain's start)
    for (uint32_t r = 0; r < 128; ++r) g.regs[r] = F.gs_regs[r];  // (taken before the frame's chain: mrp_world_begin_frame_async)
    g_pkt_memo.valid = false;  // (RAC1_PERF_PKT_MEMO: nothing kept from another build - its view-projection, its templates)
    g_pkt_memo.vv_view = -2;
    glm::mat4 vpm;
    std::memcpy(&vpm[0][0], in.vp, sizeof in.vp);
    const glm::dmat4 vp(vpm);
    size_t ri = 0;
    const auto& regs = F.scene.regs;
    static const int only = std::getenv("RAC1_MRPW_ONLY") != nullptr ? std::atoi(std::getenv("RAC1_MRPW_ONLY")) : -1;  // (testing: one program's packets)
    static const bool no_gpu = std::getenv("RAC1_MRPW_CPU") != nullptr;  // (testing: every packet by the CPU reference's kicks)
    g.sky_mode = in.projection != 0 ? 1 : 0;
    g.sky_vp = vp;
    std::memcpy(&g.sky_a[0][0], F.scene.sky_a.data(), sizeof(double) * 16);
    F.shadow_casters = false;
    bool cast_have[2] = {};
    std::array<uint64_t, 128> cast_regs[2]{};
    int32_t cast_view[2] = {-1, -1};
    for (size_t pi = 0; pi < F.scene.packets.size(); ++pi) {
        while (ri < regs.size() && regs[ri].before <= pi) {
            g.write(regs[ri].reg, regs[ri].value);
            ++ri;
        }
        const ScenePacket& p = F.scene.packets[pi];
#if defined(__WIIU__)
        // ((2026-10-31) RAC1_MRPW_PKT_MEMO: a packet not the GPU path's may set the registers otherwise - the kept packet dropped)
        if (p.sky || p.gif || p.tfrag >= 0 || (p.tie == nullptr && p.shrub == nullptr) || (no_gpu && !p.cpu.view().k.q.empty())) g_pkt_memo.valid = false;
#else
        // (RAC1_PERF_PKT_MEMO: a packet not the GPU path's may set the registers otherwise - the kept packet dropped)
        if (p.sky || p.gif || p.tfrag >= 0 || (p.tie == nullptr && p.shrub == nullptr) || (no_gpu && !p.k.q.empty())) g_pkt_memo.valid = false;
#endif
        // with the lighting's casters made (g_shframe), the frame's shrubs - their far variants camera-facing quads, the
        // faded ones without depth writes - are the view's only: the casters' full shrub models cast instead
        // ... and so are the clipping programs' draws (tie B, tfrag B: their triangles cut to the view): the casters' whole instances cast instead
        // ... and every tfrag of the frame (the casters' own tfrags at their distance's LOD, mrp_tfrag_gpu.cpp tfrag_shadow_decide)
        static const bool keep_tfrag = std::getenv("RAC1_SHADOW_TFRAG_KEEP") != nullptr;
        g_view_only_emit = g_shframe.on[1] && !p.sky && !p.shadow &&
                           (p.table == 2 || p.prog == Program::TieB || p.prog == Program::TfragB || (!keep_tfrag && p.tfrag >= 0 && g_tfrag_shadow_on));
        if (p.sky) {  // the sky
#if defined(__WIIU__)
            const double ts = now_ms();
            if (in.sky) g.sky_packet(p);
            F.sky_ms += now_ms() - ts;
#else
            if (in.sky) g.sky_packet(p);
#endif
            continue;
        }
        if (p.gif) {  // a world pass's GIF vertices (the shrub far variants)
            if (p.table == 0 ? in.tfrag : p.table == 1 ? in.tie : in.shrub) g.gif_packet(p);
            continue;
        }
        const bool shown = p.table == 0 ? in.tfrag : p.table == 1 ? in.tie : in.shrub;
        if (!shown && !p.state) continue;
        if (only >= 0 && static_cast<int>(p.prog) != only) continue;
        if (p.tfrag >= 0 && p.shadow) {  // (a caster outside the view, its GS state replay not left to the next packets)
            const auto saved = g.regs;
            g_shadow_emit = true;
            g_shadow_emit_views = p.shadow_views;
            tfrag_packet(g, F, p);
            g_shadow_emit = false;
            g.regs = saved;
            g_pkt_memo.valid = false;
            g.queue.clear();
            F.shadow_casters = true;
        } else if (p.tfrag >= 0) {
#if defined(__WIIU__)
            if (g_tfrag_verify && !p.cpu.view().k.q.empty()) tfrag_expect(g, F, p, F.tf.nverts);
            tfrag_packet(g, F, p);
        } else if ((p.tie != nullptr || p.shrub != nullptr) && !(no_gpu && !p.cpu.view().k.q.empty())) {
#else
            if (g_tfrag_verify && !p.k.q.empty()) tfrag_expect(g, F, p, F.tf.nverts);
            tfrag_packet(g, F, p);
        } else if ((p.tie != nullptr || p.shrub != nullptr) && !(no_gpu && !p.k.q.empty())) {
#endif
            const int kind = p.tie != nullptr ? 0 : 1;
            if (!cast_have[kind] && p.view >= 0) {  // (the GS state and view the casters' packets of that kind start from)
                cast_have[kind] = true;
                cast_regs[kind] = g.regs;
                cast_view[kind] = p.view;
            }
            gpu_packet(g, F, p, vp);
        } else g.packet(p);
        ++g_st.packets;
    }
    g_view_only_emit = false;
    // the modern lighting's ties / shrubs outside the view (g_shframe): GPU path packets as the host's ties / shrubs (emit_static),
    // their batches the shadow maps' only
    if (g_shframe.on[0] && (cast_have[0] || cast_have[1])) {
        const StaticFrame& sf = g_shframe;
        uint32_t tex_base = static_cast<uint32_t>(F.scene.tex.size());
#if defined(__WIIU__)
        if (F.scene.static_tex_base >= 0 && F.scene.static_tex_gen == g_slevel.gen && F.scene.static_tex_n == g_slevel.tex.size() &&
            static_cast<size_t>(F.scene.static_tex_base) + g_slevel.tex.size() <= F.scene.tex.size())
            tex_base = static_cast<uint32_t>(F.scene.static_tex_base);  // (the level's table already there: scene_from_static_k)
#else
        const SceneFrame& S = F.scene;
        if (S.static_tex_base >= 0 && S.static_tex_gen == g_slevel.gen && S.static_tex_n == g_slevel.tex.size() &&
            static_cast<size_t>(S.static_tex_base) + g_slevel.tex.size() <= S.tex.size())
            tex_base = static_cast<uint32_t>(S.static_tex_base);  // (the level's table kept in the frame: scene_build)
#endif
        else F.scene.tex.insert(F.scene.tex.end(), g_slevel.tex.begin(), g_slevel.tex.end());
        const uint32_t inst_base = static_cast<uint32_t>(F.scene.insts.size());
        for (const StaticInst& si : sf.insts) {
            SceneInst x;
            std::memcpy(x.rows, si.rows, sizeof x.rows);
            std::memcpy(x.morph, si.morph, sizeof x.morph);
            x.colour_first = si.slot;
            x.resident = true;
            x.alpha = 0x80;
            F.scene.insts.push_back(x);
        }
        g_shadow_emit = true;
        for (int kind = 0; kind < 2; ++kind) {
            const int from = cast_have[kind] ? kind : 1 - kind;
            g.regs = cast_regs[from];
            g_pkt_memo.valid = false;  // (the registers set again)
            g.queue.clear();
            for (const StaticDraw& d : sf.draws[kind]) {
                ScenePacket sp;
                sp.prog = kind == 0 ? Program::TieA : Program::ShrubA;
                sp.view = cast_view[from];
                sp.table = kind + 1;
                sp.tie = d.pk->tie;
                sp.shrub = d.pk->shrub;
                sp.tex = tex_base + d.pk->tex_first;
                sp.ntex = d.pk->ntex;
                sp.inst = inst_base + d.inst;
                g_shadow_emit_views = sf.insts[d.inst].mask;
                gpu_packet(g, F, sp, vp);
            }
        }
        g_shadow_emit = false;
        F.shadow_casters = true;
    }
    g_st.batches += F.batches.size();
    for (const Batch& b : F.batches)
        for (uint32_t r = b.r0; r < b.r0 + b.rn; ++r) {
            g_opq_chk.built[b.gpu ? 0 : 1][F.p2runs[r].state] += F.p2runs[r].count;
            if (b.gpu) g_opq_by_level[static_cast<size_t>(g_level.id) & 31][F.p2runs[r].state] += F.p2runs[r].count;
        }
}
#if defined(__WIIU__)

// ---- the tfrag CPU route ---------------------------------------------------------------------------

// The EE's float rules on the calling thread while this lives - the tfrag compute program's: add / sub / mul / the division toward
// zero, denormals flushed; the world point's doubles toward zero, as GsFront::vertex makes them on the game's thread -, the thread's own
// mode put back after (the CPU route runs where the GL backend's dispatch is, the host's thread, or later on a worker)
class EeFloatScope {
public:
#if (defined(__PPC__) || defined(__powerpc__)) && !defined(__powerpc64__)
    // (the Wii U: the game's thread has them already, nothing done; RAC1_FPU_NEAREST, ps2fpu::g_ee_chop off: left as it is - Cemu
    // hangs on mtfsfi)
    EeFloatScope() {
        if (!ps2fpu::g_ee_chop || (ps2fpu::ppc_fpscr() & 7u) == 5u) return;
        __asm__ volatile("mffs %0" : "=f"(prev_));
        __asm__ volatile("mtfsfi 7, 5");  // XE = 0, NI = 1 (denormals to zero), RN = 01 (toward zero)
        set_ = true;
    }
    ~EeFloatScope() {
        if (set_) __asm__ volatile("mtfsf 0xff, %0" : : "f"(prev_));
    }

private:
    double prev_ = 0.0;
    bool set_ = false;
#else
    EeFloatScope() : round_(std::fegetround()) {
#if defined(__SSE__) || defined(__x86_64__)
        csr_ = _mm_getcsr();
#endif
        std::fesetround(FE_TOWARDZERO);
#if defined(__SSE__) || defined(__x86_64__)
        _mm_setcsr(_mm_getcsr() | 0x8040u);  // MXCSR FTZ (bit 15) | DAZ (bit 6)
#endif
    }
    ~EeFloatScope() {
#if defined(__SSE__) || defined(__x86_64__)
        _mm_setcsr(csr_);
#endif
        std::fesetround(round_);
    }

private:
    int round_;
    unsigned csr_ = 0;
#endif
public:
    EeFloatScope(const EeFloatScope&) = delete;
    EeFloatScope& operator=(const EeFloatScope&) = delete;
};

// a double narrowed to a float toward zero, by its bits (the compute program's d2fz: the mantissa's top 23 bits kept; below the float
// range a signed zero, above it the largest float)
float d2fz(double d) {
    uint64_t u;
    std::memcpy(&u, &d, 8);
    const uint32_t hi = static_cast<uint32_t>(u >> 32), lo = static_cast<uint32_t>(u);
    const uint32_t sign = hi & 0x80000000u;
    const int e = static_cast<int>((hi >> 20) & 0x7ffu) - 1023 + 127;
    uint32_t r;
    if (e <= 0) r = sign;
    else if (e >= 255) r = sign | 0x7f7fffffu;
    else r = sign | static_cast<uint32_t>(e) << 23 | (hi & 0xfffffu) << 3 | lo >> 29;
    float f;
    std::memcpy(&f, &r, 4);
    return f;
}
// (the VU's FTOI0, saturated: the program's ftoi)
int32_t ftoi_sat(float v) {
    if (std::isnan(v)) return 0x7fffffff;
    if (!(v < 2147483648.0f)) return 0x7fffffff;
    if (!(v > -2147483648.0f)) return static_cast<int32_t>(0x80000000u);
    return static_cast<int32_t>(v);
}

// orig: (host) the frame's tfrag vertices / triangles made on the CPU, as the compute program (mrp_tfrag_gpu.cpp kCs) writes them for the
// renderer: per draw its plan run by the program's CPU form (tfrag_exec_cpu: the same operations in the same order), then per sent vertex
// the GpuV of the program's last phase - the world point through the draw's world view in doubles, narrowed toward zero; STQ x the
// positive w; the GS's Q; RGBA; F; its run's texture and GS state - and per strip triangle its three vertices, or its closing vertex
// thrice when that one's ADC is set (degenerate); a caster draw (flags bit 31) keeps every triangle, its F without the guard band's
// C0.w. A draw the dispatch would refuse (its data outside the frame's) is left out: its triangles stay (0, 0, 0). Reads only the frame
// (`T`, `cd`: inputs frozen after the game's update), the level and the colours' mirror, writes `v` / `idx` alone (a worker can run
// it); under the EE's float rules whatever the thread's (EeFloatScope). The Wii U's tfrags (no compute shader); on the PC
// RAC1_MRPW_TFRAG_CPU (testing)
uint32_t tfrag_draw_cpu_one(const TfragGpuFrame& T, const std::vector<Frame::TfragCpuDraw>& cd, const TfragLevel& L, const TfragColours& C, std::vector<GpuV>& v,
                            std::vector<uint32_t>& idx, size_t di, int slot) {
    static std::vector<TfragCpuVertex> out_slots[2];
    static std::vector<uint8_t> adc_slots[2];
    std::vector<TfragCpuVertex>& out = out_slots[slot & 1];
    std::vector<uint8_t>& adc = adc_slots[slot & 1];
    const TfragGpuDraw& d = T.draws[di];
    const Frame::TfragCpuDraw& h = cd[di];
    if (h.plan == nullptr || h.entry >= L.entries.size()) return 0;
    const TfragEntryGpu& e = L.entries[h.entry];
    const TfragPlan& pl = *h.plan;
    const uint32_t nv = static_cast<uint32_t>(pl.verts.size());
    auto zero_out = [&] {
        if (d.vbase <= T.nverts && nv <= T.nverts - d.vbase) std::fill_n(v.data() + d.vbase, nv, GpuV{});
        if (d.ibase <= T.nidx && 3 * pl.ntris <= T.nidx - d.ibase) std::fill_n(idx.data() + d.ibase, 3 * pl.ntris, 0u);
    };
    if (d.vbase > T.nverts || nv > T.nverts - d.vbase || d.ibase > T.nidx || 3 * pl.ntris > T.nidx - d.ibase || (static_cast<size_t>(d.view) + 1) * 16 > T.vu_views.size() ||
        (static_cast<size_t>(d.consts) + 1) * 56 > T.consts.size() || (static_cast<size_t>(d.wview) + 1) * 16 > T.views.size() ||
        static_cast<size_t>(d.rbase) + pl.runs.size() > T.runs.size() / 4 || (d.colour != 0xffffffffu && static_cast<size_t>(d.colour) + d.col_count > C.mirror.size())) {
        zero_out();
        return 0;
    }
    const uint32_t* K = T.consts.data() + 56 * static_cast<size_t>(d.consts);
    const uint32_t* col = d.colour != 0xffffffffu ? C.mirror.data() + d.colour : nullptr;
    if (!tfrag_exec_cpu_fast(e, pl, h.lod, col, T.vu_views.data() + 16 * static_cast<size_t>(d.view), K, out, &adc, false, slot) || out.size() != nv) {
        zero_out();
        return 0;
    }
    const bool caster = (d.flags & 0x80000000u) != 0;
    const int form = pl.form == 4 ? 3 : pl.form;
    float c0[4], c5w;
    std::memcpy(c0, K, 16);
    std::memcpy(&c5w, K + 4 * 5 + 3, 4);
    const double* M = T.views.data() + 16 * static_cast<size_t>(d.wview);
    uint32_t tri = 0, adc_tris = 0;
    for (uint32_t j = 0; j < nv; ++j) {
        const TfragCpuVertex& o = out[j];
        const TfragPlanVertex& pv = pl.verts[j];
        bool a = adc[j] != 0;
        uint32_t xyzf3 = o.xyzf[3];
        if (caster && a) {  // (F as the vertex's without the guard band: P.w + C5.w clamped to C0.y..C0.z, no C0.w)
            a = false;
            float fw = o.hp[3] + c5w;
            if (form == 3) {
                fw = c0[2] < fw ? c0[2] : fw;
                fw = fw < c0[1] ? c0[1] : fw;
            } else {
                fw = fw < c0[1] ? c0[1] : fw;
                fw = c0[2] < fw ? c0[2] : fw;
            }
            xyzf3 = static_cast<uint32_t>(ftoi_sat(fw * 16.0f));
        }
        GpuV& g = v[d.vbase + j];
        const double h0 = o.hp[0], h1 = o.hp[1], h2 = o.hp[2], h3 = o.hp[3];
        for (int r = 0; r < 4; ++r) g.wp[r] = d2fz(M[r] * h0 + M[4 + r] * h1 + M[8 + r] * h2 + M[12 + r] * h3);
#if !defined(__WIIU__)
        g.vu[0] = g.vu[1] = g.vu[2] = g.vu[3] = 0.0f;
#endif
        float ss, tt, qq;
        std::memcpy(&ss, &o.stq[0], 4);
        std::memcpy(&tt, &o.stq[1], 4);
        std::memcpy(&qq, &o.stq[2], 4);
        const float kk = qq * o.hp[3];
        const float sgn = kk < 0.0f ? -1.0f : 1.0f;
        const float Wg = o.hp[3] * sgn;
        const float ws = Wg != 0.0f ? Wg : 1.0f;
        g.stq[0] = ss * ws;
        g.stq[1] = tt * ws;
        g.stq[2] = qq * ws;
        g.lodq = qq;
        for (int l = 0; l < 4; ++l) g.rgba[l] = static_cast<uint8_t>(o.rgba[static_cast<size_t>(l)] & 0xffu);
        g.fog = static_cast<float>((xyzf3 >> 4) & 0xffu);
        const uint32_t* run = T.runs.data() + 4 * (static_cast<size_t>(d.rbase) + pv.run);
        g.word = run[0];
        g.layer = run[1];
        g.state[0] = run[2];
        g.state[1] = run[3];
        if (pv.pos >= 2) {
            uint32_t* t = idx.data() + d.ibase + 3 * tri++;
            const uint32_t c = d.vbase + j;
            t[0] = a ? c : c - 2;
            t[1] = a ? c : c - 1;
            t[2] = c;
            if (a) ++adc_tris;
        }
    }
    return adc_tris;
}

void tfrag_frame_cpu(const TfragGpuFrame& T, const std::vector<Frame::TfragCpuDraw>& cd, const TfragLevel& L, const TfragColours& C, std::vector<GpuV>& v,
                     std::vector<uint32_t>& idx, uint64_t* adc_out = nullptr) {
    const EeFloatScope fenv;
    v.resize(T.nverts);
    idx.resize(T.nidx);
    uint64_t adc_sum = 0;
    for (size_t di = 0; di < T.draws.size() && di < cd.size(); ++di) {
        adc_sum += tfrag_draw_cpu_one(T, cd, L, C, v, idx, di, 0);
    }
    if (adc_out != nullptr) *adc_out += adc_sum;
}

// orig: (host) the frame's CPU route run (tfrag_frame_cpu into F.tf_v / F.tf_idx), timed, its counts in the stats
void tfrag_cpu_run(Frame& F) {
    const double t0 = now_ms();
    tfrag_frame_cpu(F.tf, F.tf_cpu, g_tlevel, g_tcols, F.tf_v, F.tf_idx, &g_st.tc_adc);
    const double ms = now_ms() - t0;
    F.tf_ms = ms;
    ++g_st.tc_frames;
    g_st.tc_draws += F.tf.draws.size();
    g_st.tc_verts += F.tf.nverts;
    g_st.tc_tris += F.tf.nidx / 3;
    g_st.tc_ranges += F.tf_ranges.size();
    for (const Batch& b : F.batches) g_st.tc_batches += b.tfrag ? 1 : 0;
    g_st.tc_ms += ms;
    g_st.tc_max = std::max(g_st.tc_max, ms);
}

// orig: (host) ((2026-10-30) mrp_tfrag_gpu_vs.inc) the frame's tfrags for the vertex shader's route: the block (mrp_world_wiiu.inc
// kTvs*: the draws, their view sets - the clip matrix the world renderers' view-projection `in.vp` x the draw's world view, in doubles -,
// the runs) and the triangle corners, in the frame's triangle slots' order (TfragGpuDraw::ibase: the ranges' indices are the corners').
// false (the CPU route's frame): a draw whose plan the tables refused, a caster, or more than the block holds. Reads the frame alone
// (a worker can run it)
bool tfrag_vs_frame(Frame& F) {
    F.tvs = false;
    F.tvs_block.clear();
    F.tvs_corners.clear();
    F.tvs_index.clear();
    F.tvs_geo = nullptr;
    const TfragGpuFrame& T = F.tf;
    if (!g_tvs.ok || g_tvs.generation != g_tlevel.generation || T.draws.size() != F.tf_cpu.size() || T.draws.size() >= 0x10000) return false;
    const uint32_t nd = static_cast<uint32_t>(T.draws.size());
    // the view sets: (view, constants, world view) as the draws name them
    std::vector<std::array<uint32_t, 3>> sets;
    std::vector<uint32_t> set_of(nd);
    for (uint32_t d = 0; d < nd; ++d) {
        const TfragGpuDraw& g = T.draws[d];
        const std::array<uint32_t, 3> k{g.view, g.consts, g.wview};
        size_t i = 0;
        while (i < sets.size() && sets[i] != k) ++i;
        if (i == sets.size()) sets.push_back(k);
        set_of[d] = static_cast<uint32_t>(i);
    }
    const uint32_t nruns = static_cast<uint32_t>(T.runs.size() / 4);
    // ((2026-10-31) a header, the view sets, the draws, the runs: one set's constants at fixed texels for RAC1_TVS_ONE_SET)
    const uint32_t set0 = 1, draw0 = set0 + kTvsSetTexels * static_cast<uint32_t>(sets.size()), run0 = draw0 + kTvsDrawTexels * nd;
    const uint32_t texels = run0 + nruns;
    if (texels > kTvsBlockTexels) return false;
    std::vector<uint32_t>& B = F.tvs_block;
    B.assign(4 * static_cast<size_t>(texels), 0u);
    B[0] = draw0;
    B[1] = static_cast<uint32_t>(sets.size());
    auto putf = [&B](uint32_t at, float f) { std::memcpy(&B[at], &f, 4); };
    glm::dmat4 vp;
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) vp[c][r] = static_cast<double>(F.in.vp[4 * c + r]);
    for (size_t i = 0; i < sets.size(); ++i) {
        const auto [view, consts, wview] = sets[i];
        if ((static_cast<size_t>(view) + 1) * 16 > T.vu_views.size() || (static_cast<size_t>(consts) + 1) * 56 > T.consts.size() ||
            (static_cast<size_t>(wview) + 1) * 16 > T.views.size())
            return false;
        const uint32_t at = 4 * (set0 + kTvsSetTexels * static_cast<uint32_t>(i));
        for (uint32_t k = 0; k < 16; ++k) putf(at + k, T.vu_views[16 * static_cast<size_t>(view) + k]);
        glm::dmat4 m;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) m[c][r] = T.views[16 * static_cast<size_t>(wview) + static_cast<size_t>(4 * c + r)];
        const glm::dmat4 cm = vp * m;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) putf(at + 16 + static_cast<uint32_t>(4 * c + r), static_cast<float>(cm[c][r]));
        static const uint32_t kConst[9] = {0, 1, 8, 5, 6, 10, 11, 12, 13};  // (0x290, 0x291, 0x298, 0x295, 0x296, 0x29a, 0x29b, 0x29c, 0x29d)
        const uint32_t* K = T.consts.data() + 56 * static_cast<size_t>(consts);
        for (uint32_t k = 0; k < 9; ++k) std::memcpy(&B[at + 32 + 4 * k], K + 4 * kConst[k], 16);
    }
    if (!T.runs.empty()) std::memcpy(&B[4 * static_cast<size_t>(run0)], T.runs.data(), 4 * T.runs.size());
    const bool indexed = tfrag_vs_indexed();
    // ((2026-11-09) RAC1_WIIU_TVS_DIRECT, the Wii U: the indexed form's words written into a GPU-readable slot (mrp_world_gx2_tvs_geo):
    // the main thread no longer copies them into its ring - on Kerwan ~2.3 ms of its draws, the lines in this core's cache -, nor are the
    // indices zeroed first. The attribute words at 0 (room for every corner: a draw's at most its indices + 2), the indices after them)
    uint32_t* geo = nullptr;
    uint32_t geo_n = 0, geo_cap = 0;
#if defined(__WIIU__)
    if (indexed) {
        geo_cap = (T.nidx + 2u * nd + 63u) & ~63u;
        geo = mrp_world_gx2_tvs_geo(geo_cap + T.nidx);
        // (its whole lines zeroed in the cache first, dcbz: a slot last written four frames ago is not read from memory to be
        // overwritten - the writes below were ~70% of this function on Kerwan)
        for (uint32_t o = 0, n = 4u * (geo_cap + T.nidx); geo != nullptr && o + 32 <= n; o += 32)
            __asm__ volatile("dcbz 0,%0" : : "r"(reinterpret_cast<uint8_t*>(geo) + o) : "memory");
    }
#endif
    if (geo != nullptr) {
    } else if (indexed) {
        F.tvs_index.assign(T.nidx, 0u);
        F.tvs_corners.reserve(T.nidx);
    } else {
        F.tvs_corners.assign(T.nidx, 0u);
    }
    for (uint32_t d = 0; d < nd; ++d) {
        const TfragGpuDraw& g = T.draws[d];
        const Frame::TfragCpuDraw& h = F.tf_cpu[d];
        if (h.plan == nullptr || h.entry >= g_tlevel.entries.size() || (g.flags & 0x80000000u) != 0) return false;
        const uint32_t pb = tfrag_vs_plan(g_tvs, g_tlevel, h.entry, h.plan);
        if (pb == ~0u) return false;
        const TfragPlan& pl = *h.plan;
        const TfragEntryGpu& e = g_tlevel.entries[h.entry];
        if (g.ibase > T.nidx || 3 * pl.ntris > T.nidx - g.ibase || static_cast<size_t>(g.rbase) + pl.runs.size() > nruns) return false;
        float stoff;
        const uint32_t* K = T.consts.data() + 56 * static_cast<size_t>(g.consts);
        std::memcpy(&stoff, K + 4 + 2, 4);  // (0x291.z)
        if (pl.form == 4) {  // (tfrag B: the first texture prim's second qword's w, as tf_emit)
            const std::vector<uint8_t>& img = e.image[static_cast<size_t>(h.lod)];
            uint32_t tex = 0, w = 0;
            if (4 * 16 + 16 <= img.size()) std::memcpy(&tex, img.data() + 4 * 16 + 12, 4);
            tex &= 0xffff;
            if (16u * (tex + 1) + 16 <= img.size()) std::memcpy(&w, img.data() + 16u * (tex + 1) + 12, 4);
            std::memcpy(&stoff, &w, 4);
        }
        const float q0 = (1.0f + stoff) - stoff;
        uint32_t* r = &B[4 * static_cast<size_t>(draw0 + kTvsDrawTexels * d)];
        r[0] = g.image;
        r[1] = pb;
        r[2] = g.colour;
        r[3] = run0 + g.rbase;
        r[4] = set0 + kTvsSetTexels * set_of[d];
        std::memcpy(&r[5], &stoff, 4);
        std::memcpy(&r[6], &q0, 4);
        r[7] = 0;
        r[8] = g.col_addr;
        r[9] = g.col_count;
        const uint32_t nv = static_cast<uint32_t>(pl.verts.size());
        if (geo != nullptr) {  // (as below, into the slot)
            uint32_t* ix = geo + geo_cap + g.ibase;
            uint32_t* const ix_end = ix + 3 * pl.ntris;
            if (geo_n + std::max(nv, 3 * pl.ntris) > geo_cap) return false;
            const uint32_t vb = geo_n;
            uint32_t* cn = geo + geo_n;
            if (pl.form == 3) {
                for (uint32_t j = 0; j < nv; ++j) {
                    if (pl.verts[j].pos < 2) continue;
                    if (ix == ix_end) return false;
                    const uint32_t w = d << 16 | j << 2;
                    const uint32_t at = static_cast<uint32_t>(cn - geo);
                    cn[0] = w;
                    cn[1] = w | 1u;
                    cn[2] = w | 2u;
                    cn += 3;
                    ix[0] = at;
                    ix[1] = at + 1;
                    ix[2] = at + 2;
                    ix += 3;
                }
            } else {
                for (uint32_t j = 0; j < nv; ++j) cn[j] = d << 16 | j << 2 | 3u;
                cn += nv;
                for (uint32_t j = 0; j < nv; ++j) {
                    if (pl.verts[j].pos < 2) continue;
                    if (ix == ix_end) return false;
                    ix[0] = vb + j - 2;
                    ix[1] = vb + j - 1;
                    ix[2] = vb + j;
                    ix += 3;
                }
            }
            while (ix < ix_end) *ix++ = 0u;  // (as the vectors' zeros: never met)
            geo_n = static_cast<uint32_t>(cn - geo);
            continue;
        }
        if (indexed) {
            // a sent vertex once (corner 3: the vertex itself, no triangle's ADC), its triangles' indices into them; form 3 drawn with ADC
            // (not a caster: always here) keeps its corners - the triangle's drop is decided per corner from its three vertices
            uint32_t* ix = F.tvs_index.data() + g.ibase;
            const uint32_t vb = static_cast<uint32_t>(F.tvs_corners.size());
            if (pl.form == 3) {
                for (uint32_t j = 0; j < nv; ++j) {
                    if (pl.verts[j].pos < 2) continue;
                    const uint32_t w = d << 16 | j << 2;
                    const uint32_t at = static_cast<uint32_t>(F.tvs_corners.size());
                    F.tvs_corners.push_back(w);
                    F.tvs_corners.push_back(w | 1u);
                    F.tvs_corners.push_back(w | 2u);
                    ix[0] = at;
                    ix[1] = at + 1;
                    ix[2] = at + 2;
                    ix += 3;
                }
            } else {
                for (uint32_t j = 0; j < nv; ++j) F.tvs_corners.push_back(d << 16 | j << 2 | 3u);
                for (uint32_t j = 0; j < nv; ++j) {
                    if (pl.verts[j].pos < 2) continue;
                    ix[0] = vb + j - 2;
                    ix[1] = vb + j - 1;
                    ix[2] = vb + j;
                    ix += 3;
                }
            }
            continue;
        }
        uint32_t* c = F.tvs_corners.data() + g.ibase;
        for (uint32_t j = 0; j < nv; ++j) {
            if (pl.verts[j].pos < 2) continue;
            const uint32_t w = d << 16 | j << 2;
            c[0] = w;
            c[1] = w | 1u;
            c[2] = w | 2u;
            c += 3;
        }
    }
#if defined(__WIIU__)
    if (geo != nullptr) {
        if (geo_n == 0) return false;  // (the GX2 side draws the tfrags' corners only when there are some)
        mrp_world_gx2_tvs_geo_done(geo, 4u * (geo_cap + T.nidx));
        F.tvs_geo = geo;
        F.tvs_geo_corners = geo_n;
        F.tvs_geo_at_i = geo_cap;
        F.tvs_geo_nidx = T.nidx;
    }
#endif
    F.tvs = true;
    return true;
}

#if !defined(__WIIU__)
// orig: (host) testing (RAC1_MRPW_TFRAG_VS_CHECK=2): the Wii U's shader itself (ports/wiiu/shaders/mrp_tfrag_vs.vert, its
// "#pragma rac1_include" put in, read from the working directory) compiled by the PC's GL, run over the frame's corners with the
// rasterizer off, its outputs caught by transform feedback (gl_Position, vStq, vQF, vColor, vLod) and compared with the C++ twin's
void tfrag_vs_gltest(Frame& F) {
    static GLuint prog = 0, vao = 0, buf[4] = {}, tex[3] = {};
    static bool tried = false;
    static uint64_t gen = 0, frames = 0, corners = 0, adc_bad = 0, pos_bad = 0, stq_bad = 0, col_bad = 0, fog_bad = 0, layer_bad = 0;
    static double pos_max = 0.0, stq_max = 0.0;
    if (!tried) {
        tried = true;
        auto rd = [](const char* path) {
            std::string t;
            if (std::FILE* f = std::fopen(path, "rb")) {
                char b[4096];
                size_t n;
                while ((n = std::fread(b, 1, sizeof b, f)) > 0) t.append(b, n);
                std::fclose(f);
            }
            return t;
        };
        std::string src = rd("ports/wiiu/shaders/mrp_tfrag_vs.vert");
        const std::string inc = rd("ports/wiiu/shaders/mrp_world_fast.glsl");
        const std::string pr = "#pragma rac1_include mrp_world_fast.glsl";
        const size_t at = src.find(pr);
        if (src.empty() || inc.empty() || at == std::string::npos) {
            std::printf("[mrpw tfrag vs] GL test: ports/wiiu/shaders not found from here\n");
            return;
        }
        src.replace(at, pr.size(), inc);
        if (std::atoi(std::getenv("RAC1_MRPW_TFRAG_VS_CHECK")) >= 3) {  // ((2026-10-31) =3: the one-set build, RAC1_TVS_ONE_SET)
            const size_t v = src.find('\n', src.find("#version"));
            src.insert(v + 1, "#define RAC1_TVS_ONE_SET 1\n");
            std::printf("[mrpw tfrag vs] GL test: the RAC1_TVS_ONE_SET build (frames of more than one view set skipped)\n");
        }
        const GLuint vs = glCreateShader(GL_VERTEX_SHADER);
        const char* c = src.c_str();
        glShaderSource(vs, 1, &c, nullptr);
        glCompileShader(vs);
        GLint ok = 0;
        glGetShaderiv(vs, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[4096];
            glGetShaderInfoLog(vs, sizeof log, nullptr, log);
            std::printf("[mrpw tfrag vs] GL test: the shader does not compile:\n%s\n", log);
            return;
        }
        prog = glCreateProgram();
        glAttachShader(prog, vs);
        glBindAttribLocation(prog, 0, "aCorner");
        const char* outs[] = {"gl_Position", "vStq", "vQF", "vColor", "vLod"};
        glTransformFeedbackVaryings(prog, 5, outs, GL_INTERLEAVED_ATTRIBS);
        glLinkProgram(prog);
        glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[4096];
            glGetProgramInfoLog(prog, sizeof log, nullptr, log);
            std::printf("[mrpw tfrag vs] GL test: the program does not link:\n%s\n", log);
            glDeleteProgram(prog);
            prog = 0;
            return;
        }
        glUseProgram(prog);
        glUniformBlockBinding(prog, glGetUniformBlockIndex(prog, "TfragVs"), 7);
        glUniform1i(glGetUniformLocation(prog, "uImg"), 0);
        glUniform1i(glGetUniformLocation(prog, "uPlan"), 1);
        glUniform1i(glGetUniformLocation(prog, "uTCol"), 2);
        glUseProgram(0);
        glGenVertexArrays(1, &vao);
        glGenBuffers(4, buf);
        glGenTextures(3, tex);
        std::printf("[mrpw tfrag vs] GL test: ports/wiiu/shaders/mrp_tfrag_vs.vert compiled by the PC's GL\n");
    }
    if (prog == 0 || !F.tvs || F.tvs_corners.empty()) return;
    if (std::atoi(std::getenv("RAC1_MRPW_TFRAG_VS_CHECK")) >= 3 && F.tvs_block[1] != 1) return;
    auto upload = [](GLuint t, GLenum ifmt, GLenum fmt, uint32_t log2w, const void* data, size_t texels, size_t texel_bytes) {
        const uint32_t w = 1u << log2w;
        const uint32_t h = static_cast<uint32_t>(std::max<size_t>(1, (texels + w - 1) >> log2w));
        std::vector<uint8_t> px(static_cast<size_t>(w) * h * texel_bytes, 0);
        if (texels != 0) std::memcpy(px.data(), data, texels * texel_bytes);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(ifmt), static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0, fmt, GL_UNSIGNED_INT, px.data());
    };
    if (gen != g_tvs.generation) {
        gen = g_tvs.generation;
        upload(tex[0], GL_RGBA32UI, GL_RGBA_INTEGER, 12, g_tlevel.images.data(), g_tlevel.images.size(), 16);
        upload(tex[1], GL_RGBA32UI, GL_RGBA_INTEGER, 12, g_tvs.plans.data(), g_tvs.plans.size(), 16);
    }
    upload(tex[2], GL_R32UI, GL_RED_INTEGER, 10, g_tcols.mirror.data(), g_tcols.mirror.size(), 4);
    const size_t n = F.tvs_corners.size();
    glBindBuffer(GL_UNIFORM_BUFFER, buf[0]);
    std::vector<uint32_t> blk(4 * kTvsBlockTexels, 0u);
    std::memcpy(blk.data(), F.tvs_block.data(), 4 * std::min(F.tvs_block.size(), blk.size()));
    glBufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(blk.size() * 4), blk.data(), GL_STREAM_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 7, buf[0]);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, buf[1]);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(n * 4), F.tvs_corners.data(), GL_STREAM_DRAW);
    glVertexAttribIPointer(0, 1, GL_UNSIGNED_INT, 4, nullptr);
    glEnableVertexAttribArray(0);
    constexpr size_t kOut = 4 + 3 + 2 + 4 + 4;
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, buf[2]);
    glBufferData(GL_TRANSFORM_FEEDBACK_BUFFER, static_cast<GLsizeiptr>(n * kOut * 4), nullptr, GL_STREAM_READ);
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, buf[2]);
    for (int k = 0; k < 3; ++k) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(k));
        glBindTexture(GL_TEXTURE_2D, tex[k]);
    }
    glActiveTexture(GL_TEXTURE0);
    glUseProgram(prog);
    glEnable(GL_RASTERIZER_DISCARD);
    glBeginTransformFeedback(GL_POINTS);
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(n));
    glEndTransformFeedback();
    glDisable(GL_RASTERIZER_DISCARD);
    std::vector<float> out(n * kOut);
    glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER, 0, static_cast<GLsizeiptr>(out.size() * 4), out.data());
    glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, 0);
    glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER, 0);
    glUseProgram(0);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    for (int k = 2; k >= 0; --k) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(k));
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    ++frames;
    for (size_t i = 0; i < n; ++i) {
        TfragVsCorner o;
        tfrag_vs_eval_cpu(g_tvs, g_tlevel, g_tcols, F.tvs_block.data(), F.tvs_corners[i], o);
        const float* g = out.data() + i * kOut;
        ++corners;
        const bool gadc = g[0] == 2.0f && g[1] == 2.0f && g[2] == 2.0f && g[3] == 1.0f;
        if (gadc != o.adc) ++adc_bad;
        if (o.adc) continue;
        const double sz = std::fabs(o.clip[3]) + 1e-3;
        double e = 0.0;
        for (int l = 0; l < 4; ++l) e = std::max(e, std::fabs(static_cast<double>(g[l]) - o.clip[static_cast<size_t>(l)]) / sz);
        const double ssz = std::fabs(o.stq[0]) + std::fabs(o.stq[1]) + std::fabs(o.stq[2]) + 1e-6;
        double es = std::fabs(static_cast<double>(g[7]) - o.lodq) / (std::fabs(o.lodq) + 1e-9);
        for (int l = 0; l < 3; ++l) es = std::max(es, std::fabs(static_cast<double>(g[4 + l]) - o.stq[static_cast<size_t>(l)]) / ssz);
        pos_max = std::max(pos_max, e);
        stq_max = std::max(stq_max, es);
        bool cb = false;
        for (int l = 0; l < 4; ++l) cb = cb || std::fabs(g[9 + l] * 255.0f - static_cast<float>(o.rgba[static_cast<size_t>(l)])) > 1.5f;  // (C x C4 at an integer: the GPU's rounding)
        const bool fb = std::fabs(g[8] * 255.0f - o.fog) > 0.5f;
        const bool lb = std::fabs(g[16] - static_cast<float>(o.run[1])) > 0.5f;
        pos_bad += e > 1e-4 ? 1 : 0;
        stq_bad += es > 1e-4 ? 1 : 0;
        col_bad += cb ? 1 : 0;
        fog_bad += fb ? 1 : 0;
        layer_bad += lb ? 1 : 0;
        if (e > 1e-4 || es > 1e-4 || fb || lb) {
            static int shown = 0;
            if (shown++ < 12)
                std::printf("[mrpw tfrag vs] GL corner %zu (word %08x): clip %.7g %.7g %.7g %.7g / %.7g %.7g %.7g %.7g stq %.7g %.7g %.7g / %.7g %.7g %.7g lodq %.7g / %.7g "
                            "colour %g %g %g %g / %u %u %u %u fog %g / %g layer %g / %u\n",
                            i, F.tvs_corners[i], g[0], g[1], g[2], g[3], o.clip[0], o.clip[1], o.clip[2], o.clip[3], g[4], g[5], g[6], o.stq[0], o.stq[1], o.stq[2], g[7],
                            o.lodq, g[9] * 255.0f, g[10] * 255.0f, g[11] * 255.0f, g[12] * 255.0f, o.rgba[0], o.rgba[1], o.rgba[2], o.rgba[3], g[8] * 255.0f, o.fog, g[16],
                            o.run[1]);
        }
    }
    if (frames % 120 == 0)
        std::printf("[mrpw tfrag vs] GL test, %llu frames: %llu corners; ADC differing %llu; positions past 1e-4 %llu (most %.3g), STQ / Q %llu (most %.3g), colour past 1 %llu, "
                    "F %llu, layer %llu\n",
                    static_cast<unsigned long long>(frames), static_cast<unsigned long long>(corners), static_cast<unsigned long long>(adc_bad),
                    static_cast<unsigned long long>(pos_bad), pos_max, static_cast<unsigned long long>(stq_bad), stq_max, static_cast<unsigned long long>(col_bad),
                    static_cast<unsigned long long>(fog_bad), static_cast<unsigned long long>(layer_bad));
}

// orig: (host) testing (RAC1_MRPW_TFRAG_VS_CHECK=1 with RAC1_MRPW_TFRAG_CPU=1): every triangle corner of the frame by the shader's C++
// twin (tfrag_vs_eval_cpu) against the CPU route's vertex (F.tf_v / F.tf_idx): the triangle dropped (ADC) or not, the clip position (the
// route's world point x in.vp) and STQ / the GS's Q relative to their size, RGBA / F, the run's words; a summary every 120 frames
void tfrag_vs_check(Frame& F) {
    static uint64_t frames = 0, corners = 0, adc_bad = 0, adc_n = 0, pos_bad = 0, stq_bad = 0, col_bad = 0, fog_bad = 0, run_bad = 0, refused = 0;
    static double pos_max = 0.0, stq_max = 0.0;
    static uint64_t forms[5] = {};
    ++frames;
    if (!tfrag_vs_frame(F)) {
        ++refused;
    } else {
        for (const Frame::TfragCpuDraw& h : F.tf_cpu) ++forms[std::min(h.plan->form, 4)];
        // ((2026-10-31) the indexed form: each triangle corner's attribute word through its index)
        static std::vector<uint32_t> Wx;
        if (!F.tvs_index.empty()) {
            Wx.resize(F.tvs_index.size());
            for (size_t i = 0; i < Wx.size(); ++i) Wx[i] = F.tvs_index[i] < F.tvs_corners.size() ? F.tvs_corners[F.tvs_index[i]] : 0u;
        }
        const std::vector<uint32_t>& W = F.tvs_index.empty() ? F.tvs_corners : Wx;
        for (size_t i = 0; i + 2 < W.size() && i + 2 < F.tf_idx.size(); i += 3) {
            const uint32_t* t = F.tf_idx.data() + i;
            const bool cpu_adc = t[0] == t[1] && t[1] == t[2];
            for (int k = 0; k < 3; ++k) {
                TfragVsCorner o;
                tfrag_vs_eval_cpu(g_tvs, g_tlevel, g_tcols, F.tvs_block.data(), W[i + static_cast<size_t>(k)], o);
                ++corners;
                if (k == 0) {
                    adc_n += cpu_adc ? 1 : 0;
                    if (o.adc != cpu_adc) {
                        ++adc_bad;
                        static int shown = 0;
                        if (shown++ < 8) std::printf("[mrpw tfrag vs] triangle %zu: ADC %d, the CPU route's %d\n", i / 3, o.adc ? 1 : 0, cpu_adc ? 1 : 0);
                    }
                }
                if (cpu_adc || o.adc) continue;
                const GpuV& g = F.tf_v[t[k]];
                float cc[4];
                for (int l = 0; l < 4; ++l) cc[l] = F.in.vp[l] * g.wp[0] + F.in.vp[4 + l] * g.wp[1] + F.in.vp[8 + l] * g.wp[2] + F.in.vp[12 + l] * g.wp[3];
                const double sz = std::fabs(cc[3]) + 1e-3;
                double e = 0.0;
                for (int l = 0; l < 4; ++l) e = std::max(e, std::fabs(static_cast<double>(cc[l]) - o.clip[static_cast<size_t>(l)]) / sz);
                pos_max = std::max(pos_max, e);
                const double ssz = std::fabs(g.stq[0]) + std::fabs(g.stq[1]) + std::fabs(g.stq[2]) + 1e-6;
                double es = std::fabs(static_cast<double>(g.lodq) - o.lodq) / (std::fabs(g.lodq) + 1e-9);
                for (int l = 0; l < 3; ++l) es = std::max(es, std::fabs(static_cast<double>(g.stq[l]) - o.stq[static_cast<size_t>(l)]) / ssz);
                stq_max = std::max(stq_max, es);
                bool cb = false;
                for (int l = 0; l < 4; ++l) cb = cb || std::abs(static_cast<int>(g.rgba[l]) - static_cast<int>(o.rgba[static_cast<size_t>(l)])) > 1;
                const bool fb = std::fabs(g.fog - o.fog) > 1.0f;
                const bool rb = g.word != o.run[0] || g.layer != o.run[1] || g.state[0] != o.run[2] || g.state[1] != o.run[3];
                if (e > 1e-4) ++pos_bad;
                if (es > 1e-4) ++stq_bad;
                col_bad += cb ? 1 : 0;
                fog_bad += fb ? 1 : 0;
                run_bad += rb ? 1 : 0;
                if (e > 1e-4 || es > 1e-4 || cb || fb || rb) {
                    static int shown = 0;
                    if (shown++ < 12)
                        std::printf("[mrpw tfrag vs] corner %zu (word %08x): clip %.7g %.7g %.7g %.7g / %.7g %.7g %.7g %.7g stq %.7g %.7g %.7g / %.7g %.7g %.7g lodq %.7g / %.7g "
                                    "rgba %02x%02x%02x%02x / %02x%02x%02x%02x fog %g / %g word %x / %x\n",
                                    i + static_cast<size_t>(k), W[i + static_cast<size_t>(k)], cc[0], cc[1], cc[2], cc[3], o.clip[0], o.clip[1], o.clip[2], o.clip[3], g.stq[0],
                                    g.stq[1], g.stq[2], o.stq[0], o.stq[1], o.stq[2], g.lodq, o.lodq, g.rgba[0], g.rgba[1], g.rgba[2], g.rgba[3], o.rgba[0], o.rgba[1], o.rgba[2],
                                    o.rgba[3], g.fog, o.fog, g.word, o.run[0]);
                }
            }
        }
    }
    if (frames % 120 == 0)
        std::printf("[mrpw tfrag vs] check, %llu frames (%llu refused): %llu corners; triangles dropped (ADC) %llu, differing %llu; positions past 1e-4 %llu (most %.3g), "
                    "STQ / Q %llu (most %.3g), RGBA %llu, F %llu, runs %llu; draws by form 0 %llu, 3 %llu, 4 %llu\n",
                    static_cast<unsigned long long>(frames), static_cast<unsigned long long>(refused), static_cast<unsigned long long>(corners),
                    static_cast<unsigned long long>(adc_n), static_cast<unsigned long long>(adc_bad), static_cast<unsigned long long>(pos_bad), pos_max,
                    static_cast<unsigned long long>(stq_bad), stq_max, static_cast<unsigned long long>(col_bad), static_cast<unsigned long long>(fog_bad),
                    static_cast<unsigned long long>(run_bad), static_cast<unsigned long long>(forms[0]), static_cast<unsigned long long>(forms[3]),
                    static_cast<unsigned long long>(forms[4]));
    static const bool gl = std::atoi(std::getenv("RAC1_MRPW_TFRAG_VS_CHECK")) >= 2;
    if (gl && F.tvs) tfrag_vs_gltest(F);
}
#endif

#if !defined(__WIIU__)
// (testing, RAC1_MRPW_TFRAG_CPU=1: the frame's tfrag vertices / indices made by the CPU route and sent to the buffers the tfrag VAO
// reads, instead of the compute program's dispatch - the GL backend; 2: the dispatch as always, its output read back and compared with
// the CPU route's, byte for byte)
int tfrag_cpu_mode() {
    static const int m = std::getenv("RAC1_MRPW_TFRAG_CPU") != nullptr ? std::atoi(std::getenv("RAC1_MRPW_TFRAG_CPU")) : 0;
    return m;
}
// orig: (host) testing: the CPU route's vertices / indices into the compute program's output buffers (GL_ARRAY_BUFFER for the upload:
// not the VAOs' element binding)
void tfrag_cpu_upload(Frame& F) {
    tfrag_cpu_run(F);
    glBindBuffer(GL_ARRAY_BUFFER, tfrag_gpu_vbo());
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(std::max<size_t>(F.tf_v.size() * sizeof(GpuV), 16)), F.tf_v.empty() ? nullptr : F.tf_v.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, tfrag_gpu_ibo());
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(std::max<size_t>(F.tf_idx.size() * 4, 16)), F.tf_idx.empty() ? nullptr : F.tf_idx.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}
// orig: (host) testing: the compute program's output read back against the CPU route's (vertices byte for byte, indices)
void tfrag_cpu_compare(Frame& F) {
    tfrag_cpu_run(F);
    std::vector<uint8_t> vb;
    std::vector<uint32_t> ib;
    tfrag_gpu_readback(F.tf, sizeof(GpuV), vb, ib);
    ++g_st.tcmp_frames;
    for (size_t i = 0; i < F.tf_v.size() && (i + 1) * sizeof(GpuV) <= vb.size(); ++i) {
        ++g_st.tcmp_verts;
        if (std::memcmp(&F.tf_v[i], vb.data() + i * sizeof(GpuV), sizeof(GpuV)) == 0) continue;
        static int shown = 0;
        if (shown++ < 10) {
            GpuV gv;
            std::memcpy(&gv, vb.data() + i * sizeof(GpuV), sizeof gv);
            const GpuV& c = F.tf_v[i];
            std::printf("[mrpw tfrag] CPU route vertex %zu: wp %.9g %.9g %.9g %.9g / %.9g %.9g %.9g %.9g stq %.9g %.9g %.9g / %.9g %.9g %.9g lodq %.9g / %.9g rgba %02x%02x%02x%02x / "
                        "%02x%02x%02x%02x fog %g / %g word %x / %x layer %u / %u state %x %x / %x %x\n",
                        i, c.wp[0], c.wp[1], c.wp[2], c.wp[3], gv.wp[0], gv.wp[1], gv.wp[2], gv.wp[3], c.stq[0], c.stq[1], c.stq[2], gv.stq[0], gv.stq[1], gv.stq[2], c.lodq, gv.lodq,
                        c.rgba[0], c.rgba[1], c.rgba[2], c.rgba[3], gv.rgba[0], gv.rgba[1], gv.rgba[2], gv.rgba[3], c.fog, gv.fog, c.word, gv.word, c.layer, gv.layer, c.state[0],
                        c.state[1], gv.state[0], gv.state[1]);
        }
        ++g_st.tcmp_vbad;
    }
    for (size_t i = 0; i < F.tf_idx.size() && i < ib.size(); ++i) {
        ++g_st.tcmp_idx;
        if (F.tf_idx[i] != ib[i]) ++g_st.tcmp_ibad;
    }
}
#endif
#endif

// ---- drawing -----------------------------------------------------------------------------------

void set_frame_uniforms(const Loc& l, const gs::Viewport* vp, int mode) {
    glUniform1i(l.mode, mode);
    float vpm[16];
    mrp_world_view_proj(vpm);
    glUniformMatrix4fv(l.vp, 1, GL_FALSE, vpm);
    float fb_w = static_cast<float>(lhu(0x001518d0)), fb_h = static_cast<float>(lhu(0x001518d2));
    if (fb_w <= 0.0f) fb_w = 512.0f;
    if (fb_h <= 0.0f) fb_h = 416.0f;
    glUniform4f(l.frame, fb_w, fb_h, vp != nullptr ? vp->xscale_3d : 1.0f, 0.0f);
    double da = 0.0, db = 0.0;
    const bool has = render_gs_depth(da, db);
    // XYOFFSET_1 of the frame's draw environment (0x13cf10)
    const uint64_t xo = g_frame.env_xyoff;
    float x = static_cast<float>(xo & 0xffff), y = static_cast<float>((xo >> 32) & 0xffff);
    if (xo == 0) {
        x = (2048.0f - fb_w * 0.5f) * 16.0f;
        y = (2048.0f - fb_h * 0.5f) * 16.0f;
    }
    glUniform4f(l.xyoff, x, y, has ? static_cast<float>(da) : 0.5f, has ? static_cast<float>(db) : 0.0f);
    static const GLint units[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    glUniform1iv(l.tex, 16, units);

    glUniform1i(l.mip, g_mrp_world_mip);
    glUniform1i(l.shade, g_render_shade);
    mrp_lighting_bind_off(l.sh);
}

// orig: (host) the resident colours' changes since the last draw sent (a new level: the whole table), the buffer bound
void upload_resident_colours() {
    ResidentColours& rc = g_rcols;
    const size_t bytes = std::max<size_t>(rc.mirror.size() * 4, 16);
    // (Vulkan, RAC1_PERF_RCOL_KEEP; 0: the whole mirror copied into the frame's ring every frame, as before; 2: the kept buffer
    // compared with the mirror after every upload) a buffer per frame in flight holds the colours as of the upload that wrote
    // it last: the slot of the upload before this one takes this one's changes, the slot of the one before that the last
    // upload's then this one's, any other the whole mirror - the tfrag colours' scheme (tfrag_gpu_colours)
    static const int keep = perf::switch_value("RAC1_PERF_RCOL_KEEP", 1);
    if (vk::is_active() && keep != 0) {
        VkWorldState& w = g_vk_world;
        const uint32_t fi = vk::frame_index() % vk::kFramesInFlight;
        if (rc.all_dirty || bytes != g_rcol_size)
            for (uint64_t& at : w.rcol_at) at = 0;  // (a new table: every slot written whole when its turn comes)
        vk::GpuBuffer& buf = w.rcol_buf[fi];
        if (buf.buffer == VK_NULL_HANDLE || buf.size < bytes) {
            vk::destroy_buffer(buf);
            vk::create_buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, buf, true);
            w.rcol_at[fi] = 0;
        }
        const uint64_t seq = ++w.rcol_seq;
        ++g_rcol_keep.uploads;
        if (buf.mapped != nullptr) {
            auto apply = [&](const std::vector<std::pair<uint32_t, uint32_t>>& ranges, const std::vector<uint32_t>& words) {
                size_t at = 0;
                uint8_t* dst = static_cast<uint8_t*>(buf.mapped);
                for (const auto& [first, n] : ranges) {
                    if (static_cast<size_t>(first + n) * 4 <= buf.size) std::memcpy(dst + static_cast<size_t>(first) * 4, words.data() + at, static_cast<size_t>(n) * 4);
                    at += n;
                }
                rc.words_uploaded += at;
            };
            if (w.rcol_at[fi] != 0 && w.rcol_at[fi] + 1 == seq) {
                apply(rc.dirty, rc.dirty_words);
            } else if (w.rcol_at[fi] != 0 && w.rcol_at[fi] + 2 == seq) {
                apply(w.rcol_prev_dirty, w.rcol_prev_words);
                apply(rc.dirty, rc.dirty_words);
            } else {
                if (!rc.mirror.empty()) std::memcpy(buf.mapped, rc.mirror.data(), rc.mirror.size() * 4);
                rc.words_uploaded += rc.mirror.size();
                ++g_rcol_keep.whole;
            }
            if (keep == 2) {
                ++g_rcol_keep.checked;
                if (!rc.mirror.empty() && std::memcmp(buf.mapped, rc.mirror.data(), rc.mirror.size() * 4) != 0) ++g_rcol_keep.differing;
            }
        }
        w.rcol_at[fi] = seq;
        w.rcol_prev_dirty.swap(rc.dirty);
        w.rcol_prev_words.swap(rc.dirty_words);
        g_rcol_size = bytes;
        rc.all_dirty = false;
        rc.dirty.clear();
        rc.dirty_words.clear();
        w.rcols_alloc = vk::RingAlloc{buf.buffer, 0, buf.mapped};
        return;
    }
    if (vk::is_active()) {
        if (rc.all_dirty || bytes != g_rcol_size) {
            g_rcol_size = bytes;
            rc.words_uploaded += rc.mirror.size();
            rc.all_dirty = false;
        } else {
            size_t at = 0;
            for (const auto& [first, n] : rc.dirty) at += n;
            rc.words_uploaded += at;
        }
        rc.dirty.clear();
        rc.dirty_words.clear();
        g_vk_world.rcols_alloc = vk::alloc_ring(bytes, 16);
        if (!rc.mirror.empty()) std::memcpy(g_vk_world.rcols_alloc.ptr, rc.mirror.data(), rc.mirror.size() * 4);
        return;
    }
    if (g_rcol_buf == 0) glGenBuffers(1, &g_rcol_buf);
    rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &g_rcol_buf, "MRP world: frame buffers");
    glBindBuffer(kGlShaderStorageBuffer, g_rcol_buf);
    if (rc.all_dirty || bytes != g_rcol_size) {
        glBufferData(kGlShaderStorageBuffer, static_cast<GLsizeiptr>(bytes), nullptr, GL_DYNAMIC_DRAW);
        if (!rc.mirror.empty()) glBufferSubData(kGlShaderStorageBuffer, 0, static_cast<GLsizeiptr>(rc.mirror.size() * 4), rc.mirror.data());
        g_rcol_size = bytes;
        rc.words_uploaded += rc.mirror.size();
        rc.all_dirty = false;
    } else {
        size_t at = 0;
        for (const auto& [first, n] : rc.dirty) {
            glBufferSubData(kGlShaderStorageBuffer, static_cast<GLintptr>(first) * 4, static_cast<GLsizeiptr>(n) * 4, rc.dirty_words.data() + at);
            at += n;
        }
        rc.words_uploaded += at;
    }
    rc.dirty.clear();
    rc.dirty_words.clear();
    glBindBufferBase(kGlShaderStorageBuffer, 3, g_rcol_buf);
}

// orig: (host) Per-Pixel Lighting: the resident colours' normals (resident_normals_build) made and uploaded at a new level, bound
void resident_normals_upload() {
    if (g_rnorm.gen != g_slevel.gen || g_rnorm.gen == 0 || !(g_rnorm.src == g_rcols.src)) {
        std::vector<uint32_t> n;
        resident_normals_build(n, g_rcols.src, g_slevel);
        n.resize(std::max<size_t>(n.size(), 4), 0);
        if (vk::is_active()) {
            vk::upload_buffer(g_rnorm.vk_buf, n.data(), n.size() * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        } else {
            if (g_rnorm.buf == 0) {
                glGenBuffers(1, &g_rnorm.buf);
                rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &g_rnorm.buf, "MRP world: frame buffers");
            }
            glBindBuffer(kGlShaderStorageBuffer, g_rnorm.buf);
            glBufferData(kGlShaderStorageBuffer, static_cast<GLsizeiptr>(n.size() * 4), n.data(), GL_STATIC_DRAW);
            glBindBuffer(kGlShaderStorageBuffer, 0);
        }
        g_rnorm.gen = g_slevel.gen;
        g_rnorm.src = g_rcols.src;
    }
    if (!vk::is_active()) glBindBufferBase(kGlShaderStorageBuffer, 5, g_rnorm.buf);
}

// orig: (host), RAC1_MRPW_TFRAG_VERIFY: the compute program's vertices / triangles read back and compared with the CPU
// reference's (tfrag_expect): every field the world projection's vertex shader reads (the world point, STQ, the GS's Q, RGBA, F) bit
// for bit, the drawn triangles in order and their closing vertex's texture / GS state
void tfrag_verify(Frame& F) {
    std::vector<uint8_t> vb;
    std::vector<uint32_t> ib;
    tfrag_gpu_readback(F.tf, sizeof(GpuV), vb, ib);
    ++g_st.tv_frames;
    for (const Frame::TfragExpect& x : F.tf_expect) {
        const TfragGpuDraw* gd = nullptr;
        size_t di = 0;
        for (; di < F.tf.draws.size(); ++di)
            if (F.tf.draws[di].vbase == x.vbase) {
                gd = &F.tf.draws[di];
                break;
            }
        if (gd == nullptr) continue;
        const uint32_t nv = (di + 1 < F.tf.draws.size() ? F.tf.draws[di + 1].vbase : F.tf.nverts) - gd->vbase;
        const uint32_t ni = (di + 1 < F.tf.draws.size() ? F.tf.draws[di + 1].ibase : F.tf.nidx) - gd->ibase;
        g_st.tv_verts += nv;
        if (nv != x.nverts) {
            g_st.tv_vbad += nv;
            continue;
        }
        auto gpu = [&](uint32_t i) {
            GpuV v;
            std::memcpy(&v, vb.data() + static_cast<size_t>(gd->vbase + i) * sizeof(GpuV), sizeof(GpuV));
            return v;
        };
        static int shown = 0;
        for (uint32_t i = 0; i < nv; ++i) {
            const GpuV a = x.v[i], b = gpu(i);
            const bool d[6] = {std::memcmp(a.wp, b.wp, 16) != 0, std::memcmp(a.stq, b.stq, 12) != 0, std::memcmp(&a.lodq, &b.lodq, 4) != 0, std::memcmp(a.rgba, b.rgba, 4) != 0,
                               std::memcmp(&a.fog, &b.fog, 4) != 0, false};
            bool any = false;
            for (int k = 0; k < 5; ++k) {
                g_st.tv_field[k] += d[k] ? 1 : 0;
                any = any || d[k];
            }
            if (any) {
                ++g_st.tv_vbad;
                if (shown++ < 10)
                    std::printf("[mrpw tfrag] verify draw %zu vertex %u: wp %.9g %.9g %.9g %.9g / %.9g %.9g %.9g %.9g stq %.9g %.9g %.9g / %.9g %.9g %.9g lodq %.9g / %.9g rgba %02x%02x%02x%02x / "
                                "%02x%02x%02x%02x fog %g / %g\n",
                                di, i, a.wp[0], a.wp[1], a.wp[2], a.wp[3], b.wp[0], b.wp[1], b.wp[2], b.wp[3], a.stq[0], a.stq[1], a.stq[2], b.stq[0], b.stq[1], b.stq[2], a.lodq, b.lodq,
                                a.rgba[0], a.rgba[1], a.rgba[2], a.rgba[3], b.rgba[0], b.rgba[1], b.rgba[2], b.rgba[3], a.fog, b.fog);
            }
        }
        std::vector<uint32_t> got;
        for (uint32_t t = 0; t + 2 < ni; t += 3) {
            const uint32_t i0 = ib[gd->ibase + t], i1 = ib[gd->ibase + t + 1], i2 = ib[gd->ibase + t + 2];
            if (i0 == i1 && i1 == i2) continue;
            got.insert(got.end(), {i0 - gd->vbase, i1 - gd->vbase, i2 - gd->vbase});
        }
        g_st.tv_tris += x.tri.size() / 3;
        if (got != x.tri) {
            ++g_st.tv_tbad;
            if (shown++ < 10) std::printf("[mrpw tfrag] verify draw %zu: %zu triangles, the reference's %zu\n", di, got.size() / 3, x.tri.size() / 3);
            continue;
        }
        for (size_t t = 2; t < x.tri.size(); t += 3) {
            const GpuV a = x.v[x.tri[t]], b = gpu(x.tri[t]);
            constexpr uint32_t kUnit = 0xfu << 16;  // (the texture's unit: the GPU path's own, 0 in the CPU path's)
            if (a.word != b.word || a.layer != b.layer || (a.state[0] & ~kUnit) != (b.state[0] & ~kUnit) || a.state[1] != b.state[1]) {
                ++g_st.tv_field[5];
                if (shown++ < 10)
                    std::printf("[mrpw tfrag] verify draw %zu triangle %zu: word %x layer %u state %x %x / %x %u %x %x\n", di, t / 3, a.word, a.layer, a.state[0], a.state[1], b.word, b.layer,
                                b.state[0], b.state[1]);
            }
        }
    }
}

// orig: (host) a batch checked against the buffers its draw reads before it is submitted (the CPU path's indices, the
// compute program's tfrag indices, the GPU path's draw commands: their template indices / vertices and their records): a batch
// outside them is refused (logged), so that a data bug draws nothing instead of handing the GPU garbage. Null when it is fine.
const char* batch_refused(const Frame& F, const Level& L, const Batch& b) {
    const uint64_t end = static_cast<uint64_t>(b.first) + b.count;
    if (b.gpu) {
        if (end > F.draws.size()) return "draw commands";
        for (uint32_t i = b.first; i < end; ++i) {
            const DrawCmd& c = F.draws[i];
            if (static_cast<uint64_t>(c.first_index) + c.count > L.tidx.size()) return "template indices";
            if (c.base_vertex < 0 || static_cast<size_t>(c.base_vertex) > L.tverts.size()) return "template vertices";
            if (c.instances != 1 || (static_cast<uint64_t>(c.base_instance) + 1) * 8 > F.cmds.size()) return "draw records";
        }
        return nullptr;
    }
    if (b.tfrag) return end > F.tf.nidx ? "tfrag indices" : nullptr;
    return end > F.idx.size() ? "indices" : nullptr;
}

// (the modern lighting: `caster_vp` set, the frame's casters into the bound shadow map with that light view-projection, depth only)
// (`view` the shadow view a caster draw is for: 0..2 a cascade - the frame's draws and the casters sorted into it -, 3 + i
// point light slot i's cube - the casters near it alone)
// orig: (host) Options > Graphics > Grass: the shells drawn this frame (High, the lighting, a tfrag texture with the grass material;
// Low draws none: the detail relief alone), and how many (4, or RAC1_GRASS_SHELLS / the debug menu's count)
bool g_reflect_draw = false, g_reflect_casters = false, g_reflect_sky_only = false;  // (Water Reflections' views: mrp_world_draw_reflect)
// Water Reflections' views: the ties' and shrubs' instances outside the view's frustum or wholly under the cut (z below g_reflect_cut_z)
// left out - the frame's instances are the game's view's, most of them out of a mirrored or a cube face's view
bool g_reflect_cull = false;
glm::mat4 g_reflect_cull_vp{1.0f};
float g_reflect_cut_z = -1e30f;
std::vector<uint8_t> g_reflect_vis;  // (per record of Frame::insts: drawn)
uint64_t g_reflect_n[2] = {};         // (the GPU path's draws in the reflections' views: drawn, left out)
// orig: (host) the instances' verdicts for this view (g_reflect_cull)
void reflect_cull_prepare(const Frame& F) {
    g_reflect_vis.assign(F.insts.size(), 1);
    if (!g_reflect_cull) return;
    const glm::mat4& m = g_reflect_cull_vp;
    const glm::vec4 r0(m[0][0], m[1][0], m[2][0], m[3][0]), r1(m[0][1], m[1][1], m[2][1], m[3][1]), r3(m[0][3], m[1][3], m[2][3], m[3][3]);
    glm::vec4 pl[5] = {r3 + r0, r3 - r0, r3 + r1, r3 - r1, r3};  // (left, right, bottom, top; in front of the eye)
    for (glm::vec4& p : pl) p /= std::max(1e-12f, glm::length(glm::vec3(p)));
    for (size_t i = 0; i < F.insts.size() && i < F.inst_box.size(); ++i) {
        const std::array<float, 6>& bx = F.inst_box[i];
        if (std::isnan(bx[0]) || bx[0] > bx[3]) continue;
        const glm::vec3 lo(bx[0], bx[1], bx[2]), hi(bx[3], bx[4], bx[5]);
        const glm::vec4 s(glm::vec3((lo + hi) * 0.5f), glm::length(hi - lo) * 0.5f);
        bool in = s.z + s.w >= g_reflect_cut_z;
        for (int k = 0; k < 5 && in; ++k) in = glm::dot(glm::vec3(pl[k]), glm::vec3(s)) + pl[k].w >= -s.w;
        g_reflect_vis[i] = in ? 1 : 0;
    }
}
// orig: (host) the GPU path's draws [first, first + count) given to `emit` as the ranges of those drawn (all of them but in the
// reflections' views)
template <typename Emit>
void reflect_ranges(const Frame& F, uint32_t first, uint32_t count, Emit&& emit) {
    if (!g_reflect_draw || !g_reflect_cull) {
        emit(first, count);
        return;
    }
    uint32_t run = first, n = 0;
    for (uint32_t i = first; i < first + count; ++i) {
        const uint32_t cmd = F.draws[i].base_instance, inst = 8u * cmd < F.cmds.size() ? F.cmds[8u * cmd] : 0xffffffffu;
        const bool vis = inst >= g_reflect_vis.size() || g_reflect_vis[inst] != 0;
        ++g_reflect_n[vis ? 0 : 1];
        if (vis) {
            if (n == 0) run = i;
            ++n;
        } else if (n != 0) {
            emit(run, n);
            n = 0;
        }
    }
    if (n != 0) emit(run, n);
}
bool grass_shells_now() { return !g_reflect_draw && g_grass >= 2 && g_emis.grass && mrp_lighting_active() && g_mrp_world_projection == 0 && g_render_tfrag; }
int grass_shell_count() { return std::clamp(g_grass_shells > 0 ? g_grass_shells : 4, 1, 32); }
// orig: (host) Options > Graphics > Grass: a tfrag batch's probe for the stencil under the shells (sm_grass_probe; its grass, or its
// other textures): -1 / -3 drawn opaque, -2 / -4 blended with the GS's usual alpha blend (ALPHA 0x44: its alpha is how much it covers);
// 0 another blend (an additive one hides nothing): no probe
int grass_probe(const RKey& rk, bool grass) {
    const int blended = rk.abe == 0 ? 0 : (rk.alpha & 0xffu) == 0x44u ? 1 : -1;
    if (blended < 0) return 0;
    return grass ? -1 - blended : -3 - blended;
}
// ---- (host) the sky after the terrain's first pass (RAC1_PERF_SKY_LATE; found while profiling a low-end target) ----------------
// The sky's batches come first in the frame and are drawn without a depth test over the whole screen: its shells (five on Veldin and
// Novalis) shade and blend every pixel the terrain then covers. With it on, the frame's leading tfrag batches whose first pass should
// write the source alone - every run held opaque (RAC1_PERF_OPAQUE's state 1: the texels' and the vertex colours' alpha >= 0x80, and
// blended as ALPHA 0x44, (Cs - Cd) As + Cd; or not blended), the depth tested LEQUAL / LESS and written - are drawn first; then the
// sky with the depth test LEQUAL at depth 1.0 (the depth range [1, 1]): it passes where nothing was drawn (the cleared depth), and
// the early depth test drops it under the terrain; then the rest of the frame as before. The sky writes no depth.
// Not exact, so off by default: the opaque state is decided from the tfrag entries' colour words, but the vertex alphas the tfrag
// programs make from them (an LOD's blended colours, rounded toward zero) can end just below 0x80, and such a pixel's As just below 1
// lets a trace of what lay behind through - the sky before, the cleared colour now (on Veldin's reference frame 51 pixels on the
// terrain's edge at the horizon, one level of one channel). 0 off (default: the sky first), 1 on, 2 on and the frames that used it
// counted (printed every 600).
// orig: (host)
int perf_sky_late() {
    static const int m = std::getenv("RAC1_PERF_SKY_LATE") != nullptr ? std::atoi(std::getenv("RAC1_PERF_SKY_LATE")) : 0;
    return m;
}
// orig: (host) a batch that may be drawn before the sky (see above)
bool sky_late_lead(const Frame& F, const Level& L, const Batch& b) {
    if (b.sky || !b.tfrag || b.rk.shadow || b.rn == 0 || !b.runs_ok || batch_refused(F, L, b) != nullptr) return false;
    const uint32_t ztst = field(b.key.test, 17, 2);
    if (field(b.key.test, 16, 1) == 0 || (ztst != 2 && ztst != 3) || b.rk.zwrite == 0) return false;
    const bool blend = b.rk.abe != 0;
    if (blend && (b.rk.alpha & 0xffu) != 0x44u) return false;
    for (uint32_t r = b.r0; r < b.r0 + b.rn; ++r) {
        const uint8_t st = F.p2runs[r].state;
        if (st == 2 || (blend && st != 1)) return false;
    }
    return true;
}
// The frame's batches in the order they are drawn: with the late sky, the leading batches [n_sky, n_sky + n_lead) first, then the
// sky's [0, n_sky), then the rest; else as they are
struct SkyLate {
    uint32_t n_sky = 0, n_lead = 0;
    bool on() const { return n_lead != 0; }
    size_t at(size_t i) const {
        if (n_lead == 0) return i;
        if (i < n_lead) return n_sky + i;
        if (i < n_lead + n_sky) return i - n_lead;
        return i;
    }
};
// orig: (host) the frame's late sky (none: the sky first, as before): the view's draw with its sky, the early programs there
// (`early_ok`: the leading batches drawn by their runs, no second pass)
SkyLate sky_late_plan(const Frame& F, const Level& L, bool caster, bool with_sky, bool early_ok) {
    SkyLate s;
    if (caster || !with_sky || !early_ok || perf_sky_late() == 0 || perf_opaque() == 0) return s;
    uint32_t n = 0;
    while (n < F.batches.size() && F.batches[n].sky) ++n;
    if (n == 0) return s;
    uint32_t j = n;
    while (j < F.batches.size() && sky_late_lead(F, L, F.batches[j])) ++j;
    s.n_sky = n;
    s.n_lead = j - n;
    if (perf_sky_late() == 2) {
        static uint64_t frames = 0, used = 0, lead = 0;
        ++frames;
        if (s.on()) ++used, lead += s.n_lead;
        if (frames % 600 == 0)
            std::printf("[perf] late sky: %llu of %llu frames, %.1f leading batches a frame\n", static_cast<unsigned long long>(used),
                        static_cast<unsigned long long>(frames), used != 0 ? static_cast<double>(lead) / static_cast<double>(used) : 0.0);
    }
    return s;
}

#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
uint64_t g_lean_frames = 0, g_lean_missed = 0, g_fog_differs = 0;
#endif
void draw_frame(const gs::Viewport* vp, bool with_sky = true, const float* caster_vp = nullptr, int view = 0) {
    Frame& F = g_frame;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (F.lean) {  // (something of this frame was the game's to draw after all: not drawn, the next frame's scene is built)
        if (++g_lean_missed <= 8)
            std::printf("[native world] the game's scene was asked for in a frame without it: %s\n", caster_vp != nullptr ? "casters" : g_reflect_draw ? "a reflection" : "the world");
        g_lean_hold = 30;
        return;
    }
#endif
    Level& L = g_level;
    if (F.batches.empty()) return;
    if (g_reflect_draw) reflect_cull_prepare(F);
    const bool caster = caster_vp != nullptr;
    const bool upload = !F.uploaded;
    // (Per-Pixel Lighting: the tfrags' vertices take their normals at the frame's one dispatch - which a shadow map's draw makes when it
    // comes first, before the lighting is on for the frame: the setting alone decides there, or the view found no normals)
    const bool normals = g_pixel_light != 0 && (caster || mrp_lighting_active());
    F.uploaded = true;

    if (vk::is_active()) {
        const bool pixel = g_pixel_light != 0 && mrp_lighting_active();  // (Per-Pixel Lighting: the view's draws)
        if (pixel) resident_normals_upload();
        if (upload) {
            const size_t v_bytes = std::max<size_t>(F.v.size() * sizeof(GpuV), sizeof(GpuV));
            g_vk_world.cpu_vbo_alloc = vk::alloc_ring(v_bytes, 16);
            if (!F.v.empty()) std::memcpy(g_vk_world.cpu_vbo_alloc.ptr, F.v.data(), F.v.size() * sizeof(GpuV));

            const size_t i_bytes = std::max<size_t>(F.idx.size() * sizeof(uint32_t), sizeof(uint32_t));
            g_vk_world.cpu_ibo_alloc = vk::alloc_ring(i_bytes, 16);
            if (!F.idx.empty()) std::memcpy(g_vk_world.cpu_ibo_alloc.ptr, F.idx.data(), F.idx.size() * sizeof(uint32_t));

            if (!F.tf.draws.empty()) {
                tfrag_gpu_level(g_tlevel);
                tfrag_gpu_colours(g_tcols);
                tfrag_gpu_dispatch(F.tf, sizeof(GpuV), normals ? &g_tlevel : nullptr);
                if (g_tfrag_verify) tfrag_verify(F);
            }
            upload_resident_colours();

            const size_t inst_bytes = std::max<size_t>(F.insts.size() * sizeof(InstGpu), 16);
            g_vk_world.insts_alloc = vk::alloc_ring(inst_bytes, 16);
            if (!F.insts.empty()) std::memcpy(g_vk_world.insts_alloc.ptr, F.insts.data(), F.insts.size() * sizeof(InstGpu));

            const size_t col_bytes = std::max<size_t>(F.scene.colours.size() * 16, 16);
            g_vk_world.cols_alloc = vk::alloc_ring(col_bytes, 16);
            if (!F.scene.colours.empty()) std::memcpy(g_vk_world.cols_alloc.ptr, F.scene.colours.data(), F.scene.colours.size() * 16);

            const size_t cmd_bytes = std::max<size_t>(F.cmds.size() * 4, 16);
            g_vk_world.cmds_alloc = vk::alloc_ring(cmd_bytes, 16);
            if (!F.cmds.empty()) std::memcpy(g_vk_world.cmds_alloc.ptr, F.cmds.data(), F.cmds.size() * 4);

            const size_t ind_bytes = std::max<size_t>(F.draws.size() * sizeof(DrawCmd), sizeof(DrawCmd));
            g_vk_world.indirect_alloc = vk::alloc_ring(ind_bytes, 16);
            if (!F.draws.empty()) std::memcpy(g_vk_world.indirect_alloc.ptr, F.draws.data(), F.draws.size() * sizeof(DrawCmd));
        }

        vk::ensure_rendering();
        VkCommandBuffer cb = vk::cmd();
        if (!caster) vk::set_scissor(false);

        const int mode = g_mrp_world_projection != 0 ? 1 : 0;
        const int mm = g_mrp_world_mip != 0 ? 1 : 0;
        const bool lit_prog = caster || mrp_lighting_active();

        WorldVkPush push{};
        mrp_world_view_proj(push.uVP);
        float fb_w = static_cast<float>(lhu(0x001518d0)), fb_h = static_cast<float>(lhu(0x001518d2));
        if (fb_w <= 0.0f) fb_w = 512.0f;
        if (fb_h <= 0.0f) fb_h = 416.0f;
        push.uFrame[0] = fb_w;
        push.uFrame[1] = fb_h;
        push.uFrame[2] = vp != nullptr ? vp->xscale_3d : 1.0f;
        push.uFrame[3] = 0.0f;
        double da = 0.0, db = 0.0;
        const bool has = render_gs_depth(da, db);
        const uint64_t xo = g_frame.env_xyoff;
        float x = static_cast<float>(xo & 0xffff), y = static_cast<float>((xo >> 32) & 0xffff);
        if (xo == 0) {
            x = (2048.0f - fb_w * 0.5f) * 16.0f;
            y = (2048.0f - fb_h * 0.5f) * 16.0f;
        }
        push.uXyOff[0] = x;
        push.uXyOff[1] = y;
        push.uXyOff[2] = has ? static_cast<float>(da) : 0.5f;
        push.uXyOff[3] = has ? static_cast<float>(db) : 0.0f;
        push.uMode = mode;
        push.uMipMode = g_mrp_world_mip;
        push.uShade = g_render_shade;
        push.set_at_pass(1);

        if (caster) {
            mrp_lighting_vk_bind_caster(reinterpret_cast<uint64_t>(g_vk_world.pipe_layout), caster_vp);
        }

        VkDescriptorImageInfo tex_infos[16]{};
        for (int u = 0; u < 16; ++u) {
            tex_infos[u].sampler = g_vk_world.samplers[mm][0];
            tex_infos[u].imageView = vk::white_texture_array().view;
            tex_infos[u].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
        auto set_unit_info = [&](uint32_t u, int bucket, uint32_t sampler) {
            if (u >= 16) return;
            tex_infos[u].sampler = g_vk_world.samplers[mm][sampler & 15];
            tex_infos[u].imageView = (bucket >= 0 && static_cast<size_t>(bucket) < L.buckets.size() &&
                                      L.buckets[static_cast<size_t>(bucket)].vk_tex.view != VK_NULL_HANDLE)
                                         ? L.buckets[static_cast<size_t>(bucket)].vk_tex.view
                                         : vk::white_texture_array().view;
            tex_infos[u].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        };
        auto bind_set0 = [&] {
            VkDescriptorSet ds = vk::alloc_descriptor_set(g_vk_world.set0_layout);
            const vk::RingAlloc* bufs[4] = {
                &g_vk_world.insts_alloc,
                &g_vk_world.cols_alloc,
                &g_vk_world.cmds_alloc,
                &g_vk_world.rcols_alloc,
            };
            VkDescriptorBufferInfo bi[5]{};
            VkWriteDescriptorSet writes[6]{};
            for (uint32_t i = 0; i < 4; ++i) {
                bi[i].buffer = bufs[i]->buffer;
                bi[i].offset = bufs[i]->offset;
                bi[i].range = VK_WHOLE_SIZE;
                writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writes[i].dstSet = ds;
                writes[i].dstBinding = i;
                writes[i].descriptorCount = 1;
                writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                writes[i].pBufferInfo = &bi[i];
            }
            writes[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[4].dstSet = ds;
            writes[4].dstBinding = 4;
            writes[4].descriptorCount = 16;
            writes[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[4].pImageInfo = tex_infos;
            bi[4] = {pixel ? g_rnorm.vk_buf.buffer : bufs[3]->buffer, pixel ? 0 : bufs[3]->offset, VK_WHOLE_SIZE};  // (unread without Per-Pixel Lighting)
            writes[5] = writes[3];
            writes[5].dstBinding = 5;
            writes[5].pBufferInfo = &bi[4];
            vkUpdateDescriptorSets(vk::device(), 6, writes, 0, nullptr);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, g_vk_world.pipe_layout, 0, 1, &ds, 0, nullptr);
        };

        const auto& rt_info = vk::current_target();
        const VkFormat cfmt = rt_info.color_view != VK_NULL_HANDLE ? rt_info.color_format : VK_FORMAT_UNDEFINED;
        const VkFormat dfmt = rt_info.depth_view != VK_NULL_HANDLE ? rt_info.depth_format : VK_FORMAT_UNDEFINED;
        const bool has_stencil = rt_info.stencil_view != VK_NULL_HANDLE;

        RKey cur;
        bool have = false;
        int cur_vb = -1, bound_epoch = -2, bound0_bucket = -2, cur_sky = -1;
        uint32_t bound0_sampler = 0xffffffffu;
        bool set0_bound = false;

        struct Pending {
            bool on = false;
            int kind = 0;  // 0 the CPU path, 1 the GPU path, 2 tfrag; + 3 the depth-only program
            uint32_t first = 0, count = 0;
            int epoch = -1, bucket = -2;
            uint32_t sampler = 0;
        } pend;
        auto flush = [&] {
            if (!pend.on) return;
            if (pend.kind % 3 == 1) {
                vkCmdDrawIndexedIndirect(cb, g_vk_world.indirect_alloc.buffer,
                                         g_vk_world.indirect_alloc.offset + static_cast<VkDeviceSize>(pend.first) * sizeof(DrawCmd),
                                         pend.count, sizeof(DrawCmd));
            } else {
                vkCmdDrawIndexed(cb, pend.count, 1, pend.first, 0, 0);
            }
            pend.on = false;
        };

        // (RAC1_PERF_SKY_LATE) the sky after the leading tfrag batches' first pass, at depth 1.0 (the viewport's depth range [1, 1])
        const SkyLate late = sky_late_plan(F, L, caster, with_sky, g_vk_world.fs_early_base != VK_NULL_HANDLE && g_vk_world.fs_early != VK_NULL_HANDLE);
        int late_vp = 0;  // (the viewport's depth range [1, 1] set)
        int vp_rect[4] = {};
        auto late_depth = [&](bool on) {
            if (static_cast<int>(on) == late_vp) return;
            if (on) vk::get_viewport(vp_rect);
            vk::set_viewport(vp_rect[0], vp_rect[1], vp_rect[2], vp_rect[3], on ? 1.0f : 0.0f, 1.0f);
            late_vp = on ? 1 : 0;
        };
        for (size_t bi = 0; bi < F.batches.size(); ++bi) {
            const Batch& b = F.batches[late.at(bi)];
            const bool late_sky = late.on() && b.sky;
            if (late.on()) late_depth(late_sky);
            if (b.sky && !with_sky) continue;
            if (!b.sky && g_reflect_sky_only) continue;
            if (caster && (b.sky || b.rk.zwrite == 0)) continue;
            static const bool show_casters = std::getenv("RAC1_SHADOW_SHOW_CASTERS") != nullptr;
            if (!caster && b.rk.shadow != show_casters && (b.gpu || b.rk.shadow) && !(g_reflect_casters && b.rk.shadow)) continue;
            if (caster && b.rk.view_only) continue;
            if (caster && (b.rk.shadow ? ((b.rk.views >> view) & 1u) == 0 : view >= 3)) continue;
            static const int part = std::getenv("RAC1_SHADOW_REF_PART") != nullptr ? std::atoi(std::getenv("RAC1_SHADOW_REF_PART")) : 0;
            if (caster && part != 0 && (part == 1) == b.rk.shadow) continue;
            if (const char* why = batch_refused(F, L, b); why != nullptr) {
                static uint32_t shown = 0;
                if (shown++ < 8)
                    std::fprintf(stderr, "[mrpw] batch refused (%s): first %u count %u (frame: %zu indices, %u tfrag indices, %zu draw commands; level: %zu template indices)\n", why,
                                 b.first, b.count, F.idx.size(), F.tf.nidx, F.draws.size(), L.tidx.size());
                continue;
            }
            const Key& k = b.key;
            const RKey& rk = b.rk;
            static const bool no_early = std::getenv("RAC1_SHADOW_EARLYZ") != nullptr && std::atoi(std::getenv("RAC1_SHADOW_EARLYZ")) == 0;
            const bool early = caster && !b.ate && g_vk_world.fs_early != VK_NULL_HANDLE && !no_early;

            if (caster && pend.on) {
                const int kind = (b.gpu ? 1 : b.tfrag ? 2 : 0) + (early ? 3 : 0);
                const bool same = kind == pend.kind && b.first == pend.first + pend.count &&
                                  (kind % 3 == 0 ? k.bucket == pend.bucket && k.sampler == pend.sampler : (b.epoch < 0 || b.epoch == pend.epoch));
                if (same) {
                    pend.count += b.count;
                    continue;
                }
                flush();
            }

            if (!caster && cur_sky != (b.sky ? 1 : 0)) {
                cur_sky = b.sky ? 1 : 0;
                mrp_lighting_vk_bind_receiver(reinterpret_cast<uint64_t>(g_vk_world.pipe_layout), b.sky, lit_prog);
            }

            const int want_vb = b.gpu ? 1 : b.tfrag ? 2 : 0;
            if (want_vb != cur_vb) {
                if (want_vb == 1) {
                    VkDeviceSize vo = 0;
                    vkCmdBindVertexBuffers(cb, 0, 1, &L.vk_tvbo.buffer, &vo);
                    vkCmdBindIndexBuffer(cb, L.vk_tibo.buffer, 0, VK_INDEX_TYPE_UINT32);
                } else if (want_vb == 2) {
                    VkBuffer vbo = reinterpret_cast<VkBuffer>(tfrag_gpu_vk_vbo());
                    VkBuffer ibo = reinterpret_cast<VkBuffer>(tfrag_gpu_vk_ibo());
                    VkDeviceSize vo = 0;
                    vkCmdBindVertexBuffers(cb, 0, 1, &vbo, &vo);
                    vkCmdBindIndexBuffer(cb, ibo, 0, VK_INDEX_TYPE_UINT32);
                } else {
                    VkDeviceSize vo = g_vk_world.cpu_vbo_alloc.offset;
                    vkCmdBindVertexBuffers(cb, 0, 1, &g_vk_world.cpu_vbo_alloc.buffer, &vo);
                    vkCmdBindIndexBuffer(cb, g_vk_world.cpu_ibo_alloc.buffer, g_vk_world.cpu_ibo_alloc.offset, VK_INDEX_TYPE_UINT32);
                }
                cur_vb = want_vb;
            }

            bool set0_dirty = !set0_bound;
            if (b.gpu || b.tfrag) {
                if (b.epoch >= 0 && b.epoch != bound_epoch) {
                    const auto& ep = F.epochs[static_cast<size_t>(b.epoch)];
                    for (size_t u = 0; u < ep.size(); ++u) set_unit_info(static_cast<uint32_t>(u) + 1, ep[u].first, ep[u].second);
                    bound_epoch = b.epoch;
                    set0_dirty = true;
                }
            } else if (k.bucket != bound0_bucket || k.sampler != bound0_sampler) {
                set_unit_info(0, k.bucket, k.sampler);
                bound0_bucket = k.bucket;
                bound0_sampler = k.sampler;
                set0_dirty = true;
            }
            if (set0_dirty) {
                bind_set0();
                set0_bound = true;
            }

            if (!caster && (!have || rk.abe != cur.abe || rk.alpha != cur.alpha)) {
                gs::DrawState ds{};
                ds.prim = k.prim;
                ds.alpha = k.alpha;
                gs::blend_state(ds);
            }

            push.uFogCol_Pad[0] = static_cast<float>(rk.fogcol & 0xff) / 255.0f;
            push.uFogCol_Pad[1] = static_cast<float>((rk.fogcol >> 8) & 0xff) / 255.0f;
            push.uFogCol_Pad[2] = static_cast<float>((rk.fogcol >> 16) & 0xff) / 255.0f;
            push.uFge = (rk.fogcol >> 24) & 1 ? 1 : 0;

            const uint32_t ztst = field(k.test, 17, 2);
            const bool ztest = caster || late_sky ? true : (field(k.test, 16, 1) != 0 && ztst != 1);
            const VkCompareOp zcmp = caster || late_sky ? VK_COMPARE_OP_LESS_OR_EQUAL
                                                        : (ztst == 0 ? VK_COMPARE_OP_NEVER : ztst == 2 ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS);
            const bool zwrite = rk.zwrite != 0;

            WorldVkPipeKey pk{};
            pk.gpu = b.gpu;
            pk.lit = lit_prog;
            pk.pixel = pixel;
            pk.early = early;
            pk.caster = caster;
            pk.depth_clamp = caster ? false : (mode == 1 || b.sky);
            pk.depth_test = ztest;
            pk.depth_compare = zcmp;
            pk.prim = k.prim & (1ull << 6);
            pk.alpha = pk.prim ? k.alpha : 0;
            pk.color_fmt = cfmt;
            pk.depth_fmt = dfmt;
            pk.has_stencil = has_stencil;

            auto bind_pass = [&](int pass, bool dmask, int cmask) {
                push.set_at_pass(pass);
                pk.depth_write = dmask;
                static const bool p2_less_orig = std::getenv("RAC1_PERF_P2_LESS") != nullptr && std::atoi(std::getenv("RAC1_PERF_P2_LESS")) != 0;
                pk.depth_compare = (g_p2_less && (lit_prog || p2_less_orig) && pass == 2 && !dmask && zcmp == VK_COMPARE_OP_LESS_OR_EQUAL && !late_sky) ? VK_COMPARE_OP_LESS : zcmp;
                pk.color_mask = cmask == 0 ? 0xF : cmask == 2 ? 0 : 0x7;
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, get_world_vk_pipeline(pk));
                vkCmdPushConstants(cb, g_vk_world.pipe_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
            };
            auto draw_vk = [&] {
                if (b.gpu) {
                    reflect_ranges(F, b.first, b.count, [&](uint32_t f, uint32_t n) {
                        vkCmdDrawIndexedIndirect(cb, g_vk_world.indirect_alloc.buffer,
                                                 g_vk_world.indirect_alloc.offset + static_cast<VkDeviceSize>(f) * sizeof(DrawCmd), n, sizeof(DrawCmd));
                    });
                } else {
                    vkCmdDrawIndexed(cb, b.count, 1, b.first, 0, 0);
                }
            };

            if (caster) {
                bind_pass(1, true, 2);
                pend.on = true;
                pend.kind = (b.gpu ? 1 : b.tfrag ? 2 : 0) + (early ? 3 : 0);
                pend.first = b.first;
                pend.count = b.count;
                pend.epoch = b.epoch;
                pend.bucket = k.bucket;
                pend.sampler = k.sampler;
                cur = rk;
                have = true;
                continue;
            }
            static const bool one_pass = std::getenv("RAC1_MRPW_ONEPASS") != nullptr;
            // (RAC1_PERF_OPAQUE) the batch by its runs: those whose pixels cannot fail the alpha test left out of the second pass (as the
            // OpenGL path)
            const bool by_runs = b.rn != 0 && b.runs_ok && g_vk_world.fs_early_base != VK_NULL_HANDLE && g_vk_world.fs_early != VK_NULL_HANDLE;
            bool all_opq = by_runs, any_opq = false;
            if (by_runs)
                for (uint32_t r = b.r0; r < b.r0 + b.rn; ++r) {
                    const bool o = F.p2runs[r].state != 2;
                    all_opq = all_opq && o;
                    any_opq = any_opq || o;
                }
            auto draw_range = [&](uint32_t first, uint32_t count) {
                if (b.gpu)
                    reflect_ranges(F, first, count, [&](uint32_t f, uint32_t n) {
                        vkCmdDrawIndexedIndirect(cb, g_vk_world.indirect_alloc.buffer,
                                                 g_vk_world.indirect_alloc.offset + static_cast<VkDeviceSize>(f) * sizeof(DrawCmd), n, sizeof(DrawCmd));
                    });
                else
                    vkCmdDrawIndexed(cb, count, 1, first, 0, 0);
            };
            auto group_end = [&](uint32_t r) {
                const bool o = F.p2runs[r].state != 2;
                uint32_t e = r + 1;
                while (e < b.r0 + b.rn && (F.p2runs[e].state != 2) == o) ++e;
                return e;
            };
            auto group_count = [&](uint32_t r, uint32_t e) { return F.p2runs[e - 1].first + F.p2runs[e - 1].count - F.p2runs[r].first; };
            // (the first pass of every run with the late depth test, as the OpenGL path's: the early variant, fs_early_base, let a few
            // pixels of foliage through by the GPU's timing on RADV too - init_gl)
            pk.early = false;
            bind_pass(1, zwrite, 0);
            draw_vk();
            if (rk.pass2 != 0 && !one_pass && !all_opq) {
                const uint32_t afail = rk.pass2;
                bind_pass(2, afail == 2 && zwrite, afail == 2 ? 2 : afail == 3 ? 3 : 0);
                if (!by_runs || !any_opq) {
                    draw_vk();
                } else {
                    for (uint32_t r = b.r0; r < b.r0 + b.rn;) {
                        const uint32_t e = group_end(r);
                        if (F.p2runs[r].state == 2) draw_range(F.p2runs[r].first, group_count(r, e));
                        r = e;
                    }
                }
            }
            cur = rk;
            have = true;
        }
        flush();
        late_depth(false);
        // Options > Graphics > Grass: the shells over the tfrags' grass (after the world, before the occlusion: shadowed, occluded)
        if (!caster && lit_prog && grass_shells_now()) {
            RAC1_PROF_ZONE(kGrass);
            const int n = grass_shell_count();
            mrp_lighting_vk_bind_receiver(reinterpret_cast<uint64_t>(g_vk_world.pipe_layout), false, true);
            bool vb = false;
            auto shell_batch = [&](const Batch& b) { return b.tfrag && !b.sky && !b.rk.shadow && batch_refused(F, L, b) == nullptr; };
            auto bind_batch = [&](const Batch& b) {
                if (!vb) {
                    VkBuffer vbo = reinterpret_cast<VkBuffer>(tfrag_gpu_vk_vbo());
                    VkBuffer ibo = reinterpret_cast<VkBuffer>(tfrag_gpu_vk_ibo());
                    VkDeviceSize vo = 0;
                    vkCmdBindVertexBuffers(cb, 0, 1, &vbo, &vo);
                    vkCmdBindIndexBuffer(cb, ibo, 0, VK_INDEX_TYPE_UINT32);
                    vb = true;
                }
                if (b.epoch >= 0 && b.epoch != bound_epoch) {
                    const auto& ep = F.epochs[static_cast<size_t>(b.epoch)];
                    for (size_t u = 0; u < ep.size(); ++u) set_unit_info(static_cast<uint32_t>(u) + 1, ep[u].first, ep[u].second);
                    bound_epoch = b.epoch;
                    bind_set0();
                }
                push.uFogCol_Pad[0] = static_cast<float>(b.rk.fogcol & 0xff) / 255.0f;
                push.uFogCol_Pad[1] = static_cast<float>((b.rk.fogcol >> 8) & 0xff) / 255.0f;
                push.uFogCol_Pad[2] = static_cast<float>((b.rk.fogcol >> 16) & 0xff) / 255.0f;
                push.uFge = (b.rk.fogcol >> 24) & 1 ? 1 : 0;
                push.set_at_pass(1);
            };
            auto pipe = [&](uint8_t grass) {
                WorldVkPipeKey pk{};
                pk.lit = true;
                pk.pixel = pixel;
                pk.depth_test = true;
                pk.depth_write = grass == 0 || grass == 3;
                pk.depth_compare = VK_COMPARE_OP_LESS_OR_EQUAL;
                pk.color_mask = grass == 1 || grass == 2 ? 0 : 0xF;
                pk.color_fmt = cfmt;
                pk.depth_fmt = dfmt;
                pk.has_stencil = has_stencil;
                pk.grass = has_stencil ? grass : 0;
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, get_world_vk_pipeline(pk));
            };
            auto draw_batch = [&](const Batch& b, int shell) {
                push.set_shell(shell);
                vkCmdPushConstants(cb, g_vk_world.pipe_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
                vkCmdDrawIndexed(cb, b.count, 1, b.first, 0, 0);
            };
            // the stencil: 1 where the grass is the ground seen (as the OpenGL path: the tfrags again in the world's order, the grass
            // setting it, the other textures clearing it; the drop shadows clear it for their own count after)
            if (has_stencil) {
                vk::clear_attachments(false, nullptr, false, 1.0f, true, 0u);
                for (const Batch& b : F.batches) {
                    if (!shell_batch(b)) continue;
                    bind_batch(b);
                    for (int g = 1; g >= 0; --g) {
                        const int probe = grass_probe(b.rk, g != 0);
                        if (probe == 0) continue;
                        pipe(g != 0 ? 1 : 2);
                        draw_batch(b, probe);
                    }
                }
            }
            pipe(3);
            for (const Batch& b : F.batches) {
                if (!shell_batch(b)) continue;
                bind_batch(b);
                for (int k = 1; k <= n; ++k) draw_batch(b, k + 256 * n);
            }
            push.set_shell(0);
        }
        return;
    }

    const bool pixel = g_pixel_light != 0 && mrp_lighting_active();  // (Per-Pixel Lighting: the view's draws)
    const VariantScope variant(caster || mrp_lighting_active(), pixel && !caster);  // (the shadow pass too: its early exit)
    // (the modern lighting draws the frame several times: its data uploaded once, by the first)
    if (upload && !F.idx.empty()) {
        glBindVertexArray(L.vao);
        glBindBuffer(GL_ARRAY_BUFFER, L.vbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(F.v.size() * sizeof(GpuV)), F.v.data(), GL_STREAM_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, L.ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(F.idx.size() * sizeof(uint32_t)), F.idx.data(), GL_STREAM_DRAW);
    }
    auto ssbo = [](GLuint b, int binding, const void* data, size_t bytes) {
        glBindBuffer(kGlShaderStorageBuffer, b);
        glBufferData(kGlShaderStorageBuffer, static_cast<GLsizeiptr>(std::max<size_t>(bytes, 16)), nullptr, GL_STREAM_DRAW);
        if (bytes > 0) glBufferSubData(kGlShaderStorageBuffer, 0, static_cast<GLsizeiptr>(bytes), data);
        glBindBufferBase(kGlShaderStorageBuffer, static_cast<GLuint>(binding), b);
    };
    if (upload && !F.tf.draws.empty()) {  // the compute program writes the frame's tfrag vertices / triangles (first: it binds the storage buffers of its own)
        tfrag_gpu_level(g_tlevel);
        tfrag_gpu_colours(g_tcols);
#if defined(__WIIU__)
#if !defined(__WIIU__)
        if (tfrag_cpu_mode() == 1) tfrag_cpu_upload(F);  // (testing: the CPU route's instead, RAC1_MRPW_TFRAG_CPU)
        else tfrag_gpu_dispatch(F.tf, sizeof(GpuV), normals ? &g_tlevel : nullptr);
        if (tfrag_cpu_mode() == 1 && tfrag_vs_check_on()) tfrag_vs_check(F);  // (testing: the vertex shader's C++ twin against it)
        if (tfrag_cpu_mode() == 2) tfrag_cpu_compare(F);
#else
        tfrag_gpu_dispatch(F.tf, sizeof(GpuV), normals ? &g_tlevel : nullptr);
#endif
#else
        tfrag_gpu_dispatch(F.tf, sizeof(GpuV), normals ? &g_tlevel : nullptr);
#endif
        if (g_tfrag_vao == 0) {
            glGenVertexArrays(1, &g_tfrag_vao);
            glBindVertexArray(g_tfrag_vao);
            glBindBuffer(GL_ARRAY_BUFFER, tfrag_gpu_vbo());
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, tfrag_gpu_ibo());
            const GLsizei S = sizeof(GpuV);
            glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, wp)));
            glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, vu)));
            glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, stq)));
            glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, lodq)));
            glVertexAttribIPointer(4, 4, GL_UNSIGNED_BYTE, S, reinterpret_cast<void*>(offsetof(GpuV, rgba)));
            glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, S, reinterpret_cast<void*>(offsetof(GpuV, fog)));
            glVertexAttribIPointer(6, 2, GL_UNSIGNED_INT, S, reinterpret_cast<void*>(offsetof(GpuV, word)));
            glVertexAttribIPointer(7, 2, GL_UNSIGNED_INT, S, reinterpret_cast<void*>(offsetof(GpuV, state)));
            for (GLuint a = 0; a < 8; ++a) glEnableVertexAttribArray(a);
            glBindVertexArray(0);
        }
        if (g_tfrag_verify) tfrag_verify(F);
    }
    if (upload) {
        upload_resident_colours();
        ssbo(g_ssbo[0], 0, F.insts.data(), F.insts.size() * sizeof(InstGpu));
        ssbo(g_ssbo[1], 1, F.scene.colours.data(), F.scene.colours.size() * 16);
        ssbo(g_ssbo[2], 2, F.cmds.data(), F.cmds.size() * 4);
        glBindBuffer(kGlShaderStorageBuffer, 0);
        glBindBuffer(kGlDrawIndirectBuffer, g_indirect);
        glBufferData(kGlDrawIndirectBuffer, static_cast<GLsizeiptr>(std::max<size_t>(F.draws.size() * sizeof(DrawCmd), 16)), F.draws.data(), GL_STREAM_DRAW);
        uint32_t ids = 0;  // (the draws' base instances within the draw indices' buffer)
        for (const DrawCmd& d : F.draws) ids = std::max(ids, d.base_instance + 1);
        draw_ids_reserve(ids);
    } else {  // (the buffers bound again: another renderer's draw may have bound its own since)
        for (int i = 0; i < 3; ++i) glBindBufferBase(kGlShaderStorageBuffer, static_cast<GLuint>(i), g_ssbo[i]);
        glBindBufferBase(kGlShaderStorageBuffer, 3, g_rcol_buf);
        glBindBuffer(kGlDrawIndirectBuffer, g_indirect);
    }
    if (pixel) resident_normals_upload();
    const int mode = g_mrp_world_projection != 0 ? 1 : 0;
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    const GLboolean depth_clamp = glIsEnabled(GL_DEPTH_CLAMP);
    int clamp_on = -1;  // (the VU projection; the sky's directions in the world projection: at the far plane)
    // (RAC1_FRAME_PROF: the sky's batches, first in the frame, timed on the GPU by a timer query)
    static GLuint sky_query = 0;
    bool sky_timing = false, sky_timed = false;
    static const bool sky_prof = g_env_prof && std::atoi(std::getenv("RAC1_FRAME_PROF")) <= 1;  // (RAC1_FRAME_PROF=2 times whole stages)
    // (RAC1_PERF_SKY_LATE) the sky after the leading tfrag batches' first pass, at depth 1.0 (the depth range [1, 1])
    const SkyLate late = sky_late_plan(F, L, caster, with_sky, g_prog_o != 0 && g_prog_gpu_o != 0);
    int late_dr = 0;  // (the depth range [1, 1] set)
    auto late_depth = [&](bool on) {
        if (static_cast<int>(on) == late_dr) return;
        glDepthRange(on ? 1.0 : 0.0, 1.0);
        late_dr = on ? 1 : 0;
    };
    const int mm = g_mrp_world_mip != 0 ? 1 : 0;
    // the GL state of the batch key (RKey) set when it changes; the textures: unit 0 the CPU path's batch's, units 1. the GPU
    // path's epoch's
    RKey cur;
    bool have = false;
    int cur_path = -1, last_path = -1, bound_epoch = -2, bound0_bucket = -2;
    GLuint cur_vao = 0xffffffffu;  // (the tfrag GPU path's batches read the compute program's buffers)
    int gl_pass[8] = {-1, -1, -1, -1, -1, -1, -1, -1}, gl_dmask = -1, gl_cmask = -1;
    uint32_t bound0_sampler = 0xffffffffu, bound_units = 0;
    auto bind_unit = [&](uint32_t u, int bucket, uint32_t sampler) {
        glActiveTexture(GL_TEXTURE0 + u);
        glBindTexture(GL_TEXTURE_2D_ARRAY, bucket >= 0 ? L.buckets[static_cast<size_t>(bucket)].tex : 0);
        glBindSampler(u, g_samplers[mm][sampler & 15]);
    };
    int cur_sky = -1;
    bool cur_late = false;  // (the depth test set for the late sky: RAC1_PERF_SKY_LATE)
    // (the shadow pass merges consecutive batches whose draws are contiguous and share what a depth-only draw needs - the path,
    // the texture units / texture: the depth state is one; the per-batch GL state of the view - blending, depth tests - not needed)
    struct Pending {
        bool on = false;
        int kind = 0;  // 0 the CPU path, 1 the GPU path, 2 tfrag; + 3 the depth-only program
        uint32_t first = 0, count = 0;
        int epoch = -1, bucket = -2;
        uint32_t sampler = 0;
    } pend;
    auto flush = [&] {
        if (!pend.on) return;
        if (pend.kind % 3 == 1)
            gl_multi_draw_elements(F.draws.data(), pend.first, pend.count);
        else
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(pend.count), GL_UNSIGNED_INT, reinterpret_cast<const void*>(static_cast<uintptr_t>(pend.first) * sizeof(uint32_t)));
        pend.on = false;
    };
    for (size_t bi = 0; bi < F.batches.size(); ++bi) {
        const Batch& b = F.batches[late.at(bi)];
        const bool late_sky = late.on() && b.sky;
        if (late.on()) late_depth(late_sky);
        if (b.sky && !with_sky) continue;
        if (!b.sky && g_reflect_sky_only) continue;  // (Water Reflections' sky)
        if (caster && (b.sky || b.rk.zwrite == 0)) continue;  // (the casters: what writes depth, not the sky)
        static const bool show_casters = std::getenv("RAC1_SHADOW_SHOW_CASTERS") != nullptr;  // (testing: the casters' set drawn in the view instead)
        if (!caster && b.rk.shadow != show_casters && (b.gpu || b.rk.shadow) && !(g_reflect_casters && b.rk.shadow)) continue;  // (the casters outside the view, the shadow maps' only - and Water Reflections' views, RAC1_REFLECT_CASTERS)
        if (caster && b.rk.view_only) continue;  // (the frame's shrubs: the casters' own models cast)
        if (caster && (b.rk.shadow ? ((b.rk.views >> view) & 1u) == 0 : view >= 3)) continue;  // (the view's own casters)
        static const int part = std::getenv("RAC1_SHADOW_REF_PART") != nullptr ? std::atoi(std::getenv("RAC1_SHADOW_REF_PART")) : 0;  // (testing: 1 the frame's casters, 2 the added ones)
        if (caster && part != 0 && (part == 1) == b.rk.shadow) continue;
        if (const char* why = batch_refused(F, L, b); why != nullptr) {
            static uint32_t shown = 0;
            if (shown++ < 8)
                std::fprintf(stderr, "[mrpw] batch refused (%s): first %u count %u (frame: %zu indices, %u tfrag indices, %zu draw commands; level: %zu template indices)\n", why,
                             b.first, b.count, F.idx.size(), F.tf.nidx, F.draws.size(), L.tidx.size());
            continue;
        }
        const Key& k = b.key;
        const RKey& rk = b.rk;
        static const bool no_early = std::getenv("RAC1_SHADOW_EARLYZ") != nullptr && std::atoi(std::getenv("RAC1_SHADOW_EARLYZ")) == 0;  // (testing)
        const bool early = caster && !b.ate && g_prog_e != 0 && !no_early;  // (an opaque caster batch: the depth-only program)
        // (RAC1_PERF_OPAQUE) the view's batch drawn by its runs: those whose pixels cannot fail the alpha test with the early program
        // in the first pass, left out of the second
        const bool by_runs = !caster && b.rn != 0 && b.runs_ok && g_prog_o != 0 && g_prog_gpu_o != 0;
        bool all_opq = by_runs, any_opq = false;
        if (by_runs)
            for (uint32_t r = b.r0; r < b.r0 + b.rn; ++r) {
                const bool o = F.p2runs[r].state != 2;
                all_opq = all_opq && o;
                any_opq = any_opq || o;
            }
        // (the path: 1 the GPU path's program, + 2 the casters' depth-only one, + 4 the view's early one)
        auto path_of = [&](bool opq) { return (b.gpu ? 1 : 0) + (early ? 2 : 0) + (opq ? 4 : 0); };
        auto loc_of = [&](int path) -> const Loc& {
            return (path & 4) != 0 ? ((path & 1) != 0 ? g_loc_gpu_o : g_loc_o) : (path & 2) != 0 ? ((path & 1) != 0 ? g_loc_gpu_e : g_loc_e) : ((path & 1) != 0 ? g_loc_gpu : g_loc);
        };
        const Loc* lcp = &loc_of(path_of(all_opq));
        if (caster && pend.on) {
            const int kind = (b.gpu ? 1 : b.tfrag ? 2 : 0) + (early ? 3 : 0);
            const bool same = kind == pend.kind && b.first == pend.first + pend.count &&
                              (kind % 3 == 0 ? k.bucket == pend.bucket && k.sampler == pend.sampler : (b.epoch < 0 || b.epoch == pend.epoch));
            if (same) {
                pend.count += b.count;
                continue;
            }
            flush();
        }
        if (sky_prof && b.sky && !sky_timing && !sky_timed) {  // (the sky's batches timed: the first one starts the query)
            if (sky_query == 0) glGenQueries(1, &sky_query);
            glBeginQuery(GL_TIME_ELAPSED, sky_query);
            sky_timing = true;
            sky_timed = true;
        }
        if (sky_timing && !b.sky) {
            glEndQuery(GL_TIME_ELAPSED);
            sky_timing = false;
            GLuint64 ns = 0;
            glGetQueryObjectui64v(sky_query, GL_QUERY_RESULT, &ns);
            g_st.ms_sky += static_cast<double>(ns) * 1e-6;
        }
        if (const int want = caster ? 0 : mode == 1 || b.sky ? 1 : 0; want != clamp_on) {  // (the casters not clamped, mrp_lighting.cpp kBack)
            if (want != 0) glEnable(GL_DEPTH_CLAMP);
            else glDisable(GL_DEPTH_CLAMP);
            clamp_on = want;
        }
        // (the program of a path made current: its frame uniforms, the lighting's binding, FOGCOL - the first of a batch's runs, or
        // between its runs)
        auto use_path = [&](int path) {
            if (cur_path != path) {
                cur_path = path;
                lcp = &loc_of(path);
                const Loc& lc = *lcp;
                glUseProgram((path & 4) != 0 ? ((path & 1) != 0 ? g_prog_gpu_o : g_prog_o)
                                             : (path & 2) != 0 ? ((path & 1) != 0 ? g_prog_gpu_e : g_prog_e) : ((path & 1) != 0 ? g_prog_gpu : g_prog));
                set_frame_uniforms(lc, vp, mode);
                if (caster) mrp_lighting_bind_caster(lc.sh, caster_vp);
                cur_sky = -1;
            }
            if (!caster && cur_sky != (b.sky ? 1 : 0)) {  // (the modern lighting's receivers: not the sky)
                cur_sky = b.sky ? 1 : 0;
                mrp_lighting_bind_receiver(lcp->sh, b.sky);
            }
        };
        use_path(path_of(all_opq));
        const Loc& lc = *lcp;
        if (const GLuint want = b.gpu ? L.tvao : b.tfrag ? g_tfrag_vao : L.vao; want != cur_vao) {
            glBindVertexArray(want);
            cur_vao = want;
        }
        if (b.gpu || b.tfrag) {  // (the tfrag GPU path samples by unit too)
            if (b.epoch >= 0 && b.epoch != bound_epoch) {
                const auto& ep = F.epochs[static_cast<size_t>(b.epoch)];
                for (size_t u = 0; u < ep.size(); ++u) bind_unit(static_cast<uint32_t>(u) + 1, ep[u].first, ep[u].second);
                bound_units = std::max(bound_units, static_cast<uint32_t>(ep.size()));
                bound_epoch = b.epoch;
            }
        } else if (k.bucket != bound0_bucket || k.sampler != bound0_sampler) {
            bind_unit(0, k.bucket, k.sampler);
            bound0_bucket = k.bucket;
            bound0_sampler = k.sampler;
        }
        if (!caster && (!have || rk.abe != cur.abe || rk.alpha != cur.alpha)) {
            gs::DrawState ds{};
            ds.prim = k.prim;
            ds.alpha = k.alpha;
            gs::blend_state(ds);
        }
        auto set_fog = [&] {
            if (!have || rk.fogcol != cur.fogcol || cur_path != last_path) {
                glUniform3f(lcp->fogcol, static_cast<float>(rk.fogcol & 0xff) / 255.0f, static_cast<float>((rk.fogcol >> 8) & 0xff) / 255.0f,
                            static_cast<float>((rk.fogcol >> 16) & 0xff) / 255.0f);
                glUniform1i(lcp->fge, (rk.fogcol >> 24) & 1 ? 1 : 0);
                last_path = cur_path;
            }
        };
        set_fog();
        (void)lc;
        if (!caster && (!have || rk.ztest != cur.ztest || late_sky != cur_late)) {
            cur_late = late_sky;
            const uint32_t ztst = late_sky ? 2u : field(k.test, 17, 2);  // (the late sky: LEQUAL at depth 1.0)
            if (late_sky || (field(k.test, 16, 1) != 0 && ztst != 1)) {  // the GS's GEQUAL / GREATER on the host's depth: LEQUAL / LESS
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(ztst == 0 ? GL_NEVER : ztst == 2 ? GL_LEQUAL : GL_LESS);
            } else {
                glDisable(GL_DEPTH_TEST);
            }
        }
        const bool zwrite = rk.zwrite != 0;
        auto draw = [&] {
            if (b.gpu)
                reflect_ranges(F, b.first, b.count, [&](uint32_t f, uint32_t n) { gl_multi_draw_elements(F.draws.data(), f, n); });
            else
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(b.count), GL_UNSIGNED_INT, reinterpret_cast<const void*>(static_cast<uintptr_t>(b.first) * sizeof(uint32_t)));
        };
        // the alpha test (per draw, draw_flags): pass 1 draws the passing pixels of the draws whose test is on (its mode: on, not ALWAYS,
        // and not AFAIL FB_ONLY without a depth write - that draws the failing pixels as the passing ones: one pass, in the primitives'
        // order as the GS blends them; e.g. the sky's shells) and every pixel of the others; pass 2 the failing ones as AFAIL
        // says (RKey::pass2: 1 FB_ONLY the colour with alpha, 2 ZB_ONLY the depth, 3 RGB_ONLY the colour without alpha; 0 KEEP nothing)
        // (the pass uniform, depth mask and colour mask set only when they change)
        auto set_pass = [&](int pass, bool dmask, int cmask) {
            if (pass != gl_pass[cur_path]) {
                glUniform1i(lcp->atpass, pass);
                gl_pass[cur_path] = pass;
            }
            if (static_cast<int>(dmask) != gl_dmask) {
                glDepthMask(dmask ? GL_TRUE : GL_FALSE);
                gl_dmask = dmask ? 1 : 0;
            }
            if (cmask != gl_cmask) {
                if (cmask == 0) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
                else if (cmask == 2) glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
                else glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
                gl_cmask = cmask;
            }
        };
        if (caster) {
            set_pass(1, true, 2);
            pend.on = true;
            pend.kind = (b.gpu ? 1 : b.tfrag ? 2 : 0) + (early ? 3 : 0);
            pend.first = b.first;
            pend.count = b.count;
            pend.epoch = b.epoch;
            pend.bucket = k.bucket;
            pend.sampler = k.sampler;
            cur = rk;
            have = true;
            continue;
        }
        static const bool one_pass = std::getenv("RAC1_MRPW_ONEPASS") != nullptr;  // (testing: the failing pixels not drawn)
        // (RAC1_PERF_OPAQUE) a range of the batch's draws / indices
        auto draw_range = [&](uint32_t first, uint32_t count) {
            if (b.gpu)
                reflect_ranges(F, first, count, [&](uint32_t f, uint32_t n) { gl_multi_draw_elements(F.draws.data(), f, n); });
            else
                glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(count), GL_UNSIGNED_INT, reinterpret_cast<const void*>(static_cast<uintptr_t>(first) * sizeof(uint32_t)));
        };
        // (the runs taken together where they share the program: [r, e) of the same kind, opaque or not)
        auto group_end = [&](uint32_t r) {
            const bool o = F.p2runs[r].state != 2;
            uint32_t e = r + 1;
            while (e < b.r0 + b.rn && (F.p2runs[e].state != 2) == o) ++e;
            return e;
        };
        auto group_count = [&](uint32_t r, uint32_t e) { return F.p2runs[e - 1].first + F.p2runs[e - 1].count - F.p2runs[r].first; };
        if (!by_runs || all_opq || !any_opq) {
            set_pass(1, zwrite, 0);
            draw();
        } else {
            for (uint32_t r = b.r0; r < b.r0 + b.rn;) {
                const uint32_t e = group_end(r);
                use_path(path_of(F.p2runs[r].state != 2));
                set_fog();
                set_pass(1, zwrite, 0);
                draw_range(F.p2runs[r].first, group_count(r, e));
                r = e;
            }
        }
        if (rk.pass2 != 0 && !one_pass && !all_opq) {
            const uint32_t afail = rk.pass2;
            static const bool p2_less_orig = std::getenv("RAC1_PERF_P2_LESS") != nullptr && std::atoi(std::getenv("RAC1_PERF_P2_LESS")) != 0;
            const bool less = g_p2_less && (variant.on || p2_less_orig) && !(afail == 2 && zwrite) && field(k.test, 16, 1) != 0 && field(k.test, 17, 2) == 2 && !late_sky;  // (as the Vulkan path: g_p2_less)
            if (by_runs) {
                use_path(path_of(false));
                set_fog();
            }
            if (less) glDepthFunc(GL_LESS);
            set_pass(2, afail == 2 && zwrite, afail == 2 ? 2 : afail == 3 ? 3 : 0);
            if (!by_runs || !any_opq) {
                draw();
            } else {
                for (uint32_t r = b.r0; r < b.r0 + b.rn;) {
                    const uint32_t e = group_end(r);
                    if (F.p2runs[r].state == 2) draw_range(F.p2runs[r].first, group_count(r, e));
                    r = e;
                }
            }
            if (less) glDepthFunc(GL_LEQUAL);
        }
        if (by_runs && perf_opaque() == 2) {  // (the check: the failing pixels of the runs held opaque counted - none)
            static GLuint q = 0;
            if (q == 0) glGenQueries(1, &q);
            use_path(path_of(false));
            set_fog();
            set_pass(2, false, 2);
            glDisable(GL_DEPTH_TEST);
            for (uint32_t r = b.r0; r < b.r0 + b.rn; ++r) {
                const P2Run& pr = F.p2runs[r];
                if (pr.state != 1) continue;
                glBeginQuery(GL_SAMPLES_PASSED, q);
                draw_range(pr.first, pr.count);
                glEndQuery(GL_SAMPLES_PASSED);
                GLuint n = 0;
                glGetQueryObjectuiv(q, GL_QUERY_RESULT, &n);
                ++g_opq_chk.runs;
                g_opq_chk.units += pr.count;
                if (n != 0) {
                    ++g_opq_chk.bad_runs;
                    g_opq_chk.pixels += n;
                    if (g_opq_chk.bad_runs <= 8)
                        std::printf("[perf] opaque check: a run of %u %s (batch %s) drew %u pixels that fail the alpha test\n", pr.count,
                                    b.gpu ? "draw commands" : "indices", b.tfrag ? "tfrag" : b.gpu ? "tie / shrub" : "CPU path", n);
                }
            }
            const uint32_t ztst = field(k.test, 17, 2);  // (the batch's depth test back)
            if (late_sky || (field(k.test, 16, 1) != 0 && ztst != 1)) glEnable(GL_DEPTH_TEST);
        }
        cur = rk;
        have = true;
    }
    flush();  // (the shadow pass's last merged draw)
    late_depth(false);
    // Options > Graphics > Grass: the shells over the tfrags' grass (after the world, before the occlusion: shadowed, occluded)
    if (!caster && variant.on && grass_shells_now()) {
        RAC1_PROF_ZONE(kGrass);
        const int n = grass_shell_count();
        glUseProgram(g_prog);
        set_frame_uniforms(g_loc, vp, mode);
        mrp_lighting_bind_receiver(g_loc.sh, false);
        cur_path = -1;
        glBindVertexArray(g_tfrag_vao);
        cur_vao = g_tfrag_vao;
        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_TRUE);
        gl_dmask = 1;
        if (gl_cmask != 0) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        gl_cmask = 0;
        glUniform1i(g_loc.atpass, 1);
        auto bind_batch = [&](const Batch& b) {
            if (b.epoch >= 0 && b.epoch != bound_epoch) {
                const auto& ep = F.epochs[static_cast<size_t>(b.epoch)];
                for (size_t u = 0; u < ep.size(); ++u) bind_unit(static_cast<uint32_t>(u) + 1, ep[u].first, ep[u].second);
                bound_units = std::max(bound_units, static_cast<uint32_t>(ep.size()));
                bound_epoch = b.epoch;
            }
            glUniform3f(g_loc.fogcol, static_cast<float>(b.rk.fogcol & 0xff) / 255.0f, static_cast<float>((b.rk.fogcol >> 8) & 0xff) / 255.0f,
                        static_cast<float>((b.rk.fogcol >> 16) & 0xff) / 255.0f);
            glUniform1i(g_loc.fge, (b.rk.fogcol >> 24) & 1 ? 1 : 0);
        };
        auto draw_batch = [&](const Batch& b) {
            glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(b.count), GL_UNSIGNED_INT, reinterpret_cast<const void*>(static_cast<uintptr_t>(b.first) * sizeof(uint32_t)));
        };
        auto shell_batch = [&](const Batch& b) { return b.tfrag && !b.sky && !b.rk.shadow && batch_refused(F, L, b) == nullptr; };
        // the stencil: 1 where the grass is the ground seen - the tfrags drawn again in the world's order, colour and depth kept,
        // the grass's pixels setting it and the other textures' (the dirt path laid over the meadow) clearing it, both a little
        // toward the camera to pass on their own depth (the drop shadows clear the stencil for their own count after)
        GLint fbo = 0, sbits = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fbo);
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, fbo == 0 ? GL_STENCIL : GL_STENCIL_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_STENCIL_SIZE, &sbits);
        const bool mask = sbits > 0;
        if (mask) {
            glEnable(GL_STENCIL_TEST);
            glStencilMask(0xff);
            glClearStencil(0);
            glClear(GL_STENCIL_BUFFER_BIT);
            glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glDepthMask(GL_FALSE);
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(-1.0f, -4.0f);
            for (const Batch& b : F.batches) {
                if (!shell_batch(b)) continue;
                bind_batch(b);
                for (int g = 1; g >= 0; --g) {
                    const int probe = grass_probe(b.rk, g != 0);
                    if (probe == 0) continue;
                    glStencilFunc(GL_ALWAYS, g, 0xff);
                    glUniform1i(g_loc.shell, probe);
                    draw_batch(b);
                }
            }
            glDisable(GL_POLYGON_OFFSET_FILL);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDepthMask(GL_TRUE);
            glStencilFunc(GL_EQUAL, 1, 0xff);
            glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        }
        for (const Batch& b : F.batches) {
            if (!shell_batch(b)) continue;
            bind_batch(b);
            for (int k = 1; k <= n; ++k) {
                glUniform1i(g_loc.shell, k + 256 * n);
                draw_batch(b);
            }
        }
        glUniform1i(g_loc.shell, 0);
        if (mask) glDisable(GL_STENCIL_TEST);
    }
    if (sky_timing) {  // (a frame of sky alone)
        glEndQuery(GL_TIME_ELAPSED);
        GLuint64 ns = 0;
        glGetQueryObjectui64v(sky_query, GL_QUERY_RESULT, &ns);
        g_st.ms_sky += static_cast<double>(ns) * 1e-6;
    }
    if (gl_cmask != 0) glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    for (uint32_t u = 0; u <= bound_units; ++u) {
        glActiveTexture(GL_TEXTURE0 + u);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        glBindSampler(u, 0);
    }
    glActiveTexture(GL_TEXTURE0);
    if (depth_clamp) glEnable(GL_DEPTH_CLAMP);
    else glDisable(GL_DEPTH_CLAMP);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    glBindVertexArray(0);
    glBindBuffer(kGlDrawIndirectBuffer, 0);
    glUseProgram(0);
}

int program_index(uint64_t hash) {
    int n = 0;
    const WorldVu1Program* p = world_vu1_programs(n);
    for (int i = 0; i < n; ++i)
        if (p[i].hash == hash) return i;
    return -1;
}

}  // namespace

// orig: (host) see mrp_world_renderer.h
// orig: (host) see mrp_world_renderer.h
#if defined(__WIIU__)
#if defined(__WIIU__)
// (the Wii U: no g_world_mrp - the GX2 backend draws the world; the read on an OS thread pinned to core 0, where the chain
// reader and the world's preparation worker run, at priority 28: below the game thread's 25 and the streams' I/O thread's 24,
// so the music's reads and the game's steps go first; 1 MB of stack, as the main thread's for the VU1 images. One at a time:
// a new one waits for the last to end. RAC1_WIIU_PREFETCH=0: none, the world read at the level's first frame as before)
namespace {
PinnedThread g_wiiu_pf_thread;
// (g_pf_mu held) before the other threads of its core: somebody waits for it
void prefetch_hurry() { g_wiiu_pf_thread.set_priority(15); }
}  // namespace
void mrp_world_prefetch(int level) {
    if (level < 0 || level >= 19) return;
    if (const char* e = std::getenv("RAC1_WIIU_PREFETCH"); e != nullptr && std::strcmp(e, "0") == 0) return;
    std::lock_guard<std::mutex> lk(g_pf_mu);
    if (g_pf.count(level) != 0) return;
    if (g_wiiu_pf_thread.joinable()) g_wiiu_pf_thread.join();
    auto pr = std::make_shared<std::promise<std::shared_ptr<Prefetched>>>();
    std::shared_future<std::shared_ptr<Prefetched>> f = pr->get_future().share();
    const bool started = g_wiiu_pf_thread.start(0, 28, "rac1 world prefetch", [pr, level] {
        const auto t0 = std::chrono::steady_clock::now();
        auto p = std::make_shared<Prefetched>();
        p->world = std::make_unique<World>();
        const std::string root = asset_root();
        p->ok = load_world(root, level, *p->world);
        for (int k = 0; k < 3 && p->ok; ++k)
            mrp::read_textures(root + "/" + level_dir_name(level) + "/textures_" + kTexNames[k] + ".mrpt", p->tex[k]);
        if (p->ok) {
            p->idx = std::make_unique<WorldIndex>();
            p->idx->add(p->world.get());
#ifdef RAC1_HAS_NATIVE_WORLD
            try {
                p->made = native_world::ahead(*p->world, p->tex, level);
            } catch (const std::exception& e) {  // (no memory after all: its first frame makes it)
                std::printf("[native world] level %d: not made ahead: %s\n", level, e.what());
            }
#endif
        }
        if (std::getenv("RAC1_LOAD_PROF") != nullptr)
            std::printf("[load] world prefetch of level %d: %s in %.0f ms (core 0)\n", level, p->ok ? "read" : "failed",
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        pr->set_value(std::move(p));
    }, 1u << 20);
    if (started) g_pf[level] = f;
}
#else
void mrp_world_prefetch(int level) {
    if (!g_world_mrp || level < 0 || level >= 19) return;
    std::lock_guard<std::mutex> lk(g_pf_mu);
    if (g_pf.count(level) != 0) return;
    g_pf[level] = std::async(std::launch::async, [level] {
                      auto p = std::make_shared<Prefetched>();
                      p->world = std::make_unique<World>();
                      const std::string root = asset_root();
                      p->ok = load_world(root, level, *p->world);
                      for (int k = 0; k < 3 && p->ok; ++k)
                          mrp::read_textures(root + "/" + level_dir_name(level) + "/textures_" + kTexNames[k] + ".mrpt", p->tex[k]);
                      return p;
                  }).share();
}
#endif

bool mrp_world_ready() {
#if defined(__WIIU__)
    return mrp_world_gx2_ready() && g_level.loaded && g_level.id == world_level_id();  // (the Wii U: the GX2 backend's shaders, no g_world_mrp)
#else
    return g_world_mrp && (vk::is_active() ? g_vk_world.inited : g_prog != 0) && g_level.loaded && g_level.id == world_level_id();
#endif
}
#else
void mrp_world_prefetch(int level) {
    if (!g_world_mrp || level < 0 || level >= 19) return;
    std::lock_guard<std::mutex> lk(g_pf_mu);
    if (g_pf.count(level) != 0) return;
    g_pf[level] = std::async(std::launch::async, [level] {
                      auto p = std::make_shared<Prefetched>();
                      p->world = std::make_unique<World>();
                      const std::string root = asset_root();
                      p->ok = load_world(root, level, *p->world);
                      for (int k = 0; k < 3 && p->ok; ++k)
                          mrp::read_textures(root + "/" + level_dir_name(level) + "/textures_" + kTexNames[k] + ".mrpt", p->tex[k]);
                      return p;
                  }).share();
}

bool mrp_world_ready() { return g_world_mrp && (vk::is_active() ? g_vk_world.inited : g_prog != 0) && g_level.loaded && g_level.id == world_level_id(); }
#endif

// orig: (host) see mrp_world_renderer.h
bool mrp_world_active() { return g_frame.active; }

// orig: (host) see mrp_world_renderer.h
bool mrp_world_static_lod() { return g_static_on && !g_static_check && mrp_world_ready() && g_slevel.ok && g_mrp_world_projection == 0 && !g_env_check && !g_env_diff; }

// orig: (host) see mrp_world_renderer.h
bool mrp_world_tfrag_lod() {
    // (the direct world makes the CPU tfrag fallback's draws from the host's decisions too, with the host's ties and shrubs: no GPU path
    // needed, RAC1_PERF_DIRECT_WORLD)
    return tfrag_gpu_enabled() && tfrag_host_enabled() && !g_tfrag_check && mrp_world_ready() && g_tlevel.ok &&
           (tfrag_gpu_ready() || (direct_world_mode() != 0 && mrp_world_static_lod())) && g_mrp_world_projection == 0 && !g_env_check && !g_env_diff;
}

// orig: (host) see mrp_world_renderer.h
bool mrp_world_testing() { return g_world_mrp && (g_env_check || g_env_diff); }

namespace {
// orig: (host) the scene's worker: one thread, one job a frame (scene_build reads EE memory, the level's assets and
// its own walker; the host thread meanwhile reads the frame's chain, which only reads EE memory)
// ---- the automatic emitters: the ties whose textures glow -----------------------------------------------------------
//
// Our art choice, not the game's: a tie class's triangles textured with bright, saturated texels (lamps, glowing
// panels: value >= 0.8, saturation >= 0.55, most of the triangle's samples) grouped per class into lights in the model's frame (a
// 4-unit grid, the class's 12 largest cells: their area-weighted centre, mean colour, area), then placed at every instance of the class (its matrix and position
// in the level's tables) as the level's static list of point lights, lit per pixel with the game's (mrp_lighting.cpp).
struct Emitter {
    float pos[3] = {}, r = 0.0f;
    float col[3] = {};
};
std::vector<Emitter> g_emitters;
std::vector<EmitterClass> g_emitter_classes;  // (mrp_world_emitter_classes)
int g_emitters_level = -2;

bool emissive_rgba(uint32_t c) {
    const float r = static_cast<float>(c & 0xff) / 255.0f, g = static_cast<float>((c >> 8) & 0xff) / 255.0f, b = static_cast<float>((c >> 16) & 0xff) / 255.0f;
    const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
    if (!(mx >= 0.8f && mx > 0.0f && (mx - mn) / mx >= 0.55f && ((c >> 24) & 0xff) >= 0x40)) return false;
    // Warm diffuse palettes (ochre rock, orange wood, rust, dirt: R dominant, low B, moderate G) often have V in 0.80..0.90;
    // require genuinely bright emission on warm texels so terrain highlights and wooden beams are not mistaken for bulbs.
    const bool warm = r >= g && g >= b && b < 0.35f;
    if (warm && mx < 0.92f && (0.299f * r + 0.587f * g + 0.114f * b) < 0.72f) return false;
    return true;
}

// orig: (host) a colour's hue, degrees (0 red, 120 green, 240 blue)
float hue_of(double r, double g, double b) {
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b});
    if (!(mx - mn > 1e-6)) return 0.0f;
    const double h = mx == r ? std::fmod((g - b) / (mx - mn), 6.0) : mx == g ? (b - r) / (mx - mn) + 2.0 : (r - g) / (mx - mn) + 4.0;
    return static_cast<float>(h < 0.0 ? h * 60.0 + 360.0 : h * 60.0);
}

void build_emitters() {
    const Level& L = g_level;
    const double t0 = now_ms();
    g_emitters.clear();
    g_emitter_classes.clear();
    g_emitters_level = L.id;
    if (!L.loaded || L.world == nullptr || !g_slevel.ok) return;
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    // the packets' classes
    std::unordered_map<const TiePacket*, const TieClass*> cls_of;
    for (const TieClass& c : L.world->ties)
        for (const TiePacket& p : c.packets) cls_of[&p] = &c;
    struct Cell {
        double w = 0, p[3] = {}, c[3] = {};
    };
    std::unordered_map<const TieClass*, std::vector<Emitter>> model;  // per class: lights in the model's frame (pos: model units; r: area)
    for (const StaticTieClass& sc : g_slevel.ties) {
        if (sc.lod[0].empty() || sc.lod[0].front().tie == nullptr) continue;
        const auto ci = cls_of.find(sc.lod[0].front().tie);
        if (ci == cls_of.end() || model.count(ci->second) != 0) continue;
        const TieClass& tc = *ci->second;
        std::map<std::tuple<int, int, int>, Cell> cells;
        double total_area = 0.0, lit_area = 0.0;  // (the class's whole surface, its glowing part)
        double white_area = 0.0;                  // (testing, RAC1_LIGHTS_WHITE: the part textured near white - neon panels)
        static const bool white_trace = std::getenv("RAC1_LIGHTS_WHITE") != nullptr;
        for (const StaticPacket& sp : sc.lod[0]) {
            const auto ti = L.tpl.find(sp.tie);
            if (ti == L.tpl.end()) continue;
            const Tpl& t = ti->second;
            for (const TplRun& run : t.runs) {
                if (run.slot < 0 || static_cast<size_t>(run.slot) >= sp.tie->prims.size()) continue;
                const int prim = sp.tie->prims[static_cast<size_t>(run.slot)];
                if (prim < 0 || static_cast<size_t>(prim) >= tc.textures.size()) continue;
                const int ti2 = tc.textures[static_cast<size_t>(prim)].texture;
                if (ti2 < 0 || static_cast<size_t>(ti2) >= L.tex[1].size()) continue;
                const mrp::Texture& tx = L.tex[1][static_cast<size_t>(ti2)];
                if (tx.width == 0 || tx.mips.empty() || tx.mips[0].size() < static_cast<size_t>(tx.width) * tx.height) continue;
                auto texel = [&](float s, float tt) {
                    const float fs = s - std::floor(s), ft = tt - std::floor(tt);
                    const uint32_t x = std::min(tx.width - 1, static_cast<uint32_t>(fs * static_cast<float>(tx.width)));
                    const uint32_t y = std::min(tx.height - 1, static_cast<uint32_t>(ft * static_cast<float>(tx.height)));
                    return tx.palette[csm1(tx.mips[0][static_cast<size_t>(y) * tx.width + x])];
                };
                for (uint32_t k = 0; k + 2 < run.count; k += 3) {
                    const TVert* v[3];
                    for (int j = 0; j < 3; ++j) v[j] = &L.tverts[t.first_vertex + L.tidx[t.first_index + run.first + k + static_cast<uint32_t>(j)]];
                    float s[3], tt[3], p[3][3];
                    for (int j = 0; j < 3; ++j) {
                        s[j] = static_cast<float>(v[j]->uv[0]) / 4096.0f;
                        tt[j] = static_cast<float>(v[j]->uv[1]) / 4096.0f;
                        for (int l = 0; l < 3; ++l) p[j][l] = static_cast<float>(v[j]->pos[l]);
                    }
                    // seven samples: the corners, the edges' middles, the centre
                    static const float bw[7][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {.5f, .5f, 0}, {0, .5f, .5f}, {.5f, 0, .5f}, {1 / 3.f, 1 / 3.f, 1 / 3.f}};
                    int hits = 0, whites = 0;
                    double cr = 0, cg = 0, cb = 0;
                    for (const auto& b : bw) {
                        const uint32_t c = texel(b[0] * s[0] + b[1] * s[1] + b[2] * s[2], b[0] * tt[0] + b[1] * tt[1] + b[2] * tt[2]);
                        if (white_trace) {  // (near white: bright and grey)
                            const int r8 = static_cast<int>(c & 0xff), g8 = static_cast<int>((c >> 8) & 0xff), b8 = static_cast<int>((c >> 16) & 0xff);
                            const int mx = std::max({r8, g8, b8}), mn = std::min({r8, g8, b8});
                            if (mn >= 0xb0 && mx - mn <= mx / 6) ++whites;
                        }
                        if (!emissive_rgba(c)) continue;
                        ++hits;
                        cr += (c & 0xff) / 255.0;
                        cg += ((c >> 8) & 0xff) / 255.0;
                        cb += ((c >> 16) & 0xff) / 255.0;
                    }
                    const double e1[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]}, e2[3] = {p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2]};
                    const double cx = e1[1] * e2[2] - e1[2] * e2[1], cy = e1[2] * e2[0] - e1[0] * e2[2], cz = e1[0] * e2[1] - e1[1] * e2[0];
                    const double tri = 0.5 * std::sqrt(cx * cx + cy * cy + cz * cz) / (1024.0 * 1024.0);  // (world units^2 at scale 1)
                    if (std::isfinite(tri)) total_area += tri;
                    if (whites >= 3 && std::isfinite(tri)) white_area += tri * whites / 7.0;
                    if (hits < 4) continue;
                    const double area = tri * hits / 7.0;
                    if (!(area > 0.0)) continue;
                    lit_area += area;
                    double ctr[3];
                    for (int l = 0; l < 3; ++l) ctr[l] = (p[0][l] + p[1][l] + p[2][l]) / 3.0;
                    Cell& cell = cells[{static_cast<int>(std::floor(ctr[0] / 4096.0)), static_cast<int>(std::floor(ctr[1] / 4096.0)), static_cast<int>(std::floor(ctr[2] / 4096.0))}];
                    cell.w += area;
                    for (int l = 0; l < 3; ++l) cell.p[l] += ctr[l] * area;
                    cell.c[0] += cr / hits * area;
                    cell.c[1] += cg / hits * area;
                    cell.c[2] += cb / hits * area;
                }
            }
        }
        std::vector<Emitter>& out = model[&tc];
        // a class glowing over much of its surface in a warm colour is a bright material - Eudora's orange trees and woodwork,
        // Rilgar's red and yellow paint -, not a lamp (a lamp's bulb, a panel's strip: a small part of its object). A cool one (cyan, blue:
        // screens, glass, energy - Veldin's house panels) stays a light unless nearly the whole large mesh is painted that colour.
        static const double max_share = std::getenv("RAC1_EMIT_MAX_SHARE") != nullptr ? std::atof(std::getenv("RAC1_EMIT_MAX_SHARE")) : 0.15;  // (testing)
        const double share = total_area > 0.0 ? lit_area / total_area : 1.0;
        double mc[3] = {0, 0, 0}, mw = 0;
        for (const auto& [key, cell] : cells) {
            for (int l = 0; l < 3; ++l) mc[l] += cell.c[l];
            mw += cell.w;
        }
        const float hue = mw > 0.0 ? hue_of(mc[0] / mw, mc[1] / mw, mc[2] / mw) : 0.0f;  // (degrees, of the glowing part's mean colour)
        const bool cool = hue >= 165.0f && hue <= 260.0f;
        const bool material = (!cool && (share > max_share || lit_area > 220.0)) || (cool && share > 0.85 && total_area > 500.0);
        if (std::getenv("RAC1_LIGHTS_TRACE") != nullptr && lit_area > 0.0)
            std::printf("[lights] tie class %d: glowing %.1f of %.1f units^2 (%.0f %%), hue %.0f%s\n", tc.o_class, lit_area, total_area, 100.0 * share, hue,
                        material ? ": a material, not a lamp" : "");
        if (white_trace && white_area > 0.0)
            std::printf("[lights] tie class %d: near white %.2f of %.1f units^2 (%.1f %%), %u instances\n", tc.o_class, white_area, total_area, 100.0 * white_area / total_area,
                        lhu(sc.rec + 0x26));
        if (lit_area > 0.0) g_emitter_classes.push_back(EmitterClass{tc.o_class, static_cast<float>(share), hue, 0, material});
        if (material || mrp_user_lights_class_off(tc.o_class)) cells.clear();
        // (the 12 largest cells of the class: a lamp is a few lights, a glowing wall a dozen at most)
        std::vector<const Cell*> order;
        for (const auto& [key, cell] : cells) order.push_back(&cell);
        std::sort(order.begin(), order.end(), [](const Cell* a, const Cell* b) { return a->w > b->w; });
        if (order.size() > 12) order.resize(12);
        for (const Cell* cp : order) {
            const Cell& cell = *cp;
            if (cell.w < 0.05) continue;  // (a speck)
            Emitter e;
            for (int l = 0; l < 3; ++l) {
                e.pos[l] = static_cast<float>(cell.p[l] / cell.w);
                e.col[l] = static_cast<float>(cell.c[l] / cell.w);
            }
            e.r = static_cast<float>(cell.w);
            out.push_back(e);
        }
    }
    // the instances: world = position + rows x scale x model / 1024 (as the GPU path's vertex shader with the instance's rows)
    size_t classes = 0;
    for (const StaticTieClass& sc : g_slevel.ties) {
        if (sc.lod[0].empty() || sc.lod[0].front().tie == nullptr) continue;
        const auto ci = cls_of.find(sc.lod[0].front().tie);
        if (ci == cls_of.end()) continue;
        const std::vector<Emitter>& em = model[ci->second];
        if (em.empty()) continue;
        ++classes;
        if (std::getenv("RAC1_LIGHTS_TRACE") != nullptr) {  // (testing: the emitting classes)
            double area = 0;
            for (const Emitter& e : em) area += e.r;
            std::printf("[lights] tie class %d (rec %08x): %zu lights, area %.2f (model), %u instances; first colour %.2f %.2f %.2f\n", ci->second->o_class, sc.rec, em.size(), area,
                        lhu(sc.rec + 0x26), em[0].col[0], em[0].col[1], em[0].col[2]);
        }
        const uint32_t flags = lhu(sc.rec + 0x24);
        if ((flags & 9) != 0) continue;
        const uint32_t bounds = lwu(sc.rec + 0x28), n = lhu(sc.rec + 0x26);
        for (EmitterClass& ec : g_emitter_classes)
            if (ec.o_class == ci->second->o_class) ec.lights += static_cast<int>(em.size() * n);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t data = lwu(bounds + 0x20 * i + 0x10);
            float m[3][3], pos[4];
            for (uint32_t l = 0; l < 4; ++l) pos[l] = lwc1(data + 0x30 + 4 * l);
            for (uint32_t r = 0; r < 3; ++r)
                for (uint32_t l = 0; l < 3; ++l) m[r][l] = lwc1(data + 0x10 * r + 4 * l) * pos[3];
            for (const Emitter& e : em) {
                Emitter w;
                for (int l = 0; l < 3; ++l) w.pos[l] = pos[l] + (m[0][l] * e.pos[0] + m[1][l] * e.pos[1] + m[2][l] * e.pos[2]) / 1024.0f;
                const float scale = std::fabs(pos[3]) > 0.0f ? std::fabs(pos[3]) : 1.0f;
                const float area = e.r * scale * scale;
                w.r = std::clamp(2.0f + 3.0f * std::sqrt(area), 2.0f, 7.0f);
                static const float gain = std::getenv("RAC1_AUTO_LIGHTS_GAIN") != nullptr ? static_cast<float>(std::atof(std::getenv("RAC1_AUTO_LIGHTS_GAIN"))) : 1.0f;  // (testing)
                const float k = gain * std::clamp(0.35f + 0.25f * std::sqrt(area), 0.35f, 0.9f);
                for (int l = 0; l < 3; ++l) w.col[l] = e.col[l] * k;
                g_emitters.push_back(w);
            }
        }
    }
    // the tfrags: the near image's plan run by its CPU form with an identity view (the records' world x 1024 positions; every
    // morph at its own end: the constants' fy 1, fx 0), its triangles' texels by the texture switches' CLAMP_1 (the level load's index)
    static const int kinds = std::getenv("RAC1_AUTO_LIGHTS_KINDS") != nullptr ? std::atoi(std::getenv("RAC1_AUTO_LIGHTS_KINDS")) : 3;  // (testing: 1 ties, 2 tfrags)
    if ((kinds & 1) == 0) g_emitters.clear();
    const size_t tie_emitters = g_emitters.size();
    if (g_tlevel.ok && (kinds & 2) != 0) {
        float view[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        uint32_t consts[4 * 14] = {};
        const float one = 1.0f;
        uint32_t one_u;
        std::memcpy(&one_u, &one, 4);
        for (uint32_t c = 0; c < 14; ++c) consts[4 * c + 1] = one_u;
        consts[0] = one_u;  // (0x290 x: the 1 / w numerator: STQ as sent)
        std::map<std::tuple<int, int, int>, Cell> cells;
        // per tfrag texture: its whole area, its glowing area and colour, its cells - a texture glowing over much of its
        // surface in a warm colour is a material (Rilgar's, Eudora's, Orxon's ground), as for the ties' classes
        struct TexAcc {
            double total = 0.0, lit = 0.0, c[3] = {0, 0, 0};
            std::map<std::tuple<int, int, int>, Cell> cells;
        };
        std::map<int, TexAcc> tex_acc;
        std::vector<TfragCpuVertex> out;
        size_t dbg[6] = {};
        for (const TfragEntryGpu& e : g_tlevel.entries) {
            ++dbg[0];
            if (!e.ok) continue;
            const TfragPlan* p = e.plan(2, 0x00e, false);
            if (p == nullptr) p = e.plan(2, 0x010, false);
            if (p == nullptr) p = e.plan(2, 0x014, false);
            if (p == nullptr || !tfrag_exec_cpu(e, *p, 2, nullptr, view, consts, out)) continue;
            ++dbg[1];
            const std::vector<uint8_t>& img = e.image[2];
            std::vector<int> run_tex(p->runs.size(), -1);  // (a run per texture switch, in their order)
            size_t run = 0;
            for (const TfragEvent& ev : p->events) {
                if (ev.kind == 0) {
                    int cur = -1;
                    for (uint32_t r = 0; r < 5; ++r) {
                        const size_t o = 16u * (ev.at + r);
                        if (o + 16 > img.size()) break;
#if defined(__WIIU__)
                        const uint64_t data = img_r64(img.data() + o), reg = img_r64(img.data() + o + 8);
#else
                        uint64_t data, reg;
                        std::memcpy(&data, img.data() + o, 8);
                        std::memcpy(&reg, img.data() + o + 8, 8);
#endif
                        if ((reg & 0xff) == 0x08) cur = static_cast<int>(data >> 24);  // (CLAMP_1's MINV: the texture's index)
                    }
                    if (run < run_tex.size()) run_tex[run] = cur;
                    ++run;
                }
            }
            for (size_t j = 2; j < out.size() && j < p->verts.size(); ++j) {
                if (p->verts[j].pos < 2) continue;
                ++dbg[2];
                const int ti = p->verts[j].run < run_tex.size() ? run_tex[p->verts[j].run] : -1;
                if (ti < 0 || static_cast<size_t>(ti) >= L.tex[0].size()) continue;
                ++dbg[3];
                const mrp::Texture& tx = L.tex[0][static_cast<size_t>(ti)];
                if (tx.width == 0 || tx.mips.empty() || tx.mips[0].size() < static_cast<size_t>(tx.width) * tx.height) continue;
                float s[3], tt[3], q[3][3];
                for (int k = 0; k < 3; ++k) {
                    const TfragCpuVertex& v = out[j - 2 + static_cast<size_t>(k)];
                    float fs, ft;
                    std::memcpy(&fs, &v.stq[0], 4);
                    std::memcpy(&ft, &v.stq[1], 4);
                    const float w = v.hp[3] != 0.0f ? v.hp[3] : 1.0f;
                    s[k] = fs * w;
                    tt[k] = ft * w;
                    for (int l = 0; l < 3; ++l) q[k][l] = v.hp[static_cast<size_t>(l)] / 1024.0f;
                }
                static const float bw[7][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {.5f, .5f, 0}, {0, .5f, .5f}, {.5f, 0, .5f}, {1 / 3.f, 1 / 3.f, 1 / 3.f}};
                int hits = 0;
                double cr = 0, cg = 0, cb = 0;
                for (const auto& b : bw) {
                    const float us = b[0] * s[0] + b[1] * s[1] + b[2] * s[2], ut = b[0] * tt[0] + b[1] * tt[1] + b[2] * tt[2];
                    const float fs = us - std::floor(us), ft = ut - std::floor(ut);
                    const uint32_t x = std::min(tx.width - 1, static_cast<uint32_t>(fs * static_cast<float>(tx.width)));
                    const uint32_t y = std::min(tx.height - 1, static_cast<uint32_t>(ft * static_cast<float>(tx.height)));
                    const uint32_t c = tx.palette[csm1(tx.mips[0][static_cast<size_t>(y) * tx.width + x])];
                    if (!emissive_rgba(c)) continue;
                    ++hits;
                    cr += (c & 0xff) / 255.0;
                    cg += ((c >> 8) & 0xff) / 255.0;
                    cb += ((c >> 16) & 0xff) / 255.0;
                }
                if (hits > 0) ++dbg[4];
                const double e1[3] = {q[1][0] - q[0][0], q[1][1] - q[0][1], q[1][2] - q[0][2]}, e2[3] = {q[2][0] - q[0][0], q[2][1] - q[0][1], q[2][2] - q[0][2]};
                const double cx = e1[1] * e2[2] - e1[2] * e2[1], cy = e1[2] * e2[0] - e1[0] * e2[2], cz = e1[0] * e2[1] - e1[1] * e2[0];
                const double len = std::sqrt(cx * cx + cy * cy + cz * cz);
                TexAcc& ta = tex_acc[ti];
                if (std::isfinite(len) && len * 0.5 <= 400.0) ta.total += 0.5 * len;
                static const int tf_min_hits = std::getenv("RAC1_TF_HITS") != nullptr ? std::atoi(std::getenv("RAC1_TF_HITS")) : 3;  // (testing)
                if (hits < tf_min_hits) continue;
                ++dbg[5];
                const double area = 0.5 * len * hits / 7.0;
                if (!(area > 0.0) || area > 64.0) continue;  // (a degenerate or large terrain triangle is ground/wall, not a lamp strip)
                ta.lit += area;
                ta.c[0] += cr / hits * area;
                ta.c[1] += cg / hits * area;
                ta.c[2] += cb / hits * area;
                // (the light a little off its surface, on the upper side: in the surface's plane it lights nothing of it)
                const double sg = cz < 0.0 ? -1.0 : 1.0;
                double ctr[3];
                for (int l = 0; l < 3; ++l) ctr[l] = (q[0][l] + q[1][l] + q[2][l]) / 3.0 + 1.2 * sg * (l == 0 ? cx : l == 1 ? cy : cz) / len;
                Cell& cell = ta.cells[{static_cast<int>(std::floor(ctr[0] / 4.0)), static_cast<int>(std::floor(ctr[1] / 4.0)), static_cast<int>(std::floor(ctr[2] / 4.0))}];
                cell.w += area;
                for (int l = 0; l < 3; ++l) cell.p[l] += ctr[l] * area;
                cell.c[0] += cr / hits * area;
                cell.c[1] += cg / hits * area;
                cell.c[2] += cb / hits * area;
            }
        }
        for (auto& [ti, ta] : tex_acc) {  // (the textures not a warm material or solid terrain surface: their cells)
            if (!(ta.lit > 0.0)) continue;
            const double share = ta.total > 0.0 ? ta.lit / ta.total : 1.0;
            const float hue = hue_of(ta.c[0] / ta.lit, ta.c[1] / ta.lit, ta.c[2] / ta.lit);
            const bool cool = hue >= 165.0f && hue <= 260.0f;
            const bool material = (!cool && (share > 0.12 || ta.lit > 70.0 || ta.total > 350.0)) || (cool && (share > 0.75 || ta.lit > 500.0));
            if (std::getenv("RAC1_LIGHTS_TRACE") != nullptr)
                std::printf("[lights] tfrag texture %d: glowing %.1f of %.1f units^2 (%.0f %%), hue %.0f%s\n", ti, ta.lit, ta.total, 100.0 * share, hue, material ? ": a material" : "");
            if (material) continue;
            for (const auto& [key, c] : ta.cells) {
                Cell& cell = cells[key];
                cell.w += c.w;
                for (int l = 0; l < 3; ++l) {
                    cell.p[l] += c.p[l];
                    cell.c[l] += c.c[l];
                }
            }
        }
        if (std::getenv("RAC1_LIGHTS_TRACE") != nullptr) std::printf("[lights] tfrags: entries %zu run %zu tris %zu textured %zu some %zu emissive %zu cells %zu\n", dbg[0], dbg[1], dbg[2], dbg[3], dbg[4], dbg[5], cells.size());
        static const float gain = std::getenv("RAC1_AUTO_LIGHTS_GAIN") != nullptr ? static_cast<float>(std::atof(std::getenv("RAC1_AUTO_LIGHTS_GAIN"))) : 1.0f;  // (testing)
        for (const auto& [key, cell] : cells) {
            if (cell.w < 0.10) continue;  // (a speck)
            Emitter w;
            for (int l = 0; l < 3; ++l) w.pos[l] = static_cast<float>(cell.p[l] / cell.w);
            const float area = static_cast<float>(cell.w);
            w.r = std::clamp(2.0f + 3.0f * std::sqrt(area), 2.0f, 7.0f);
            const float k = gain * std::clamp(0.35f + 0.25f * std::sqrt(area), 0.35f, 0.9f);
            for (int l = 0; l < 3; ++l) w.col[l] = static_cast<float>(cell.c[l] / cell.w) * k;
            g_emitters.push_back(w);
            if (std::getenv("RAC1_LIGHTS_TRACE") != nullptr)
                std::printf("[lights] tfrag emitter at %.1f %.1f %.1f area %.2f colour %.2f %.2f %.2f\n", w.pos[0], w.pos[1], w.pos[2], area, cell.c[0] / cell.w, cell.c[1] / cell.w,
                            cell.c[2] / cell.w);
        }
    }
    // Merge only truly adjacent emitters of the same fixture (cap cell_size at 4.5 units so separate lamps are never averaged into mid-air)
    const size_t before_merge = g_emitters.size();
    constexpr int kDense = 88;
    const std::vector<Emitter> all = g_emitters;
    float cell_size = 3.0f;
    int dense = 0;
    for (;;) {
        struct Acc {
            double w = 0, p[3] = {}, c[3] = {};
            float r = 0;
        };
        std::map<std::tuple<int, int, int>, Acc> m;
        for (const Emitter& e : all) {
            const double w = e.col[0] + e.col[1] + e.col[2] + 1e-6;
            Acc& a = m[{static_cast<int>(std::floor(e.pos[0] / cell_size)), static_cast<int>(std::floor(e.pos[1] / cell_size)), static_cast<int>(std::floor(e.pos[2] / cell_size))}];
            a.w += w;
            for (int l = 0; l < 3; ++l) {
                a.p[l] += e.pos[l] * w;
                a.c[l] += e.col[l];
            }
            a.r = std::max(a.r, e.r);
        }
        g_emitters.clear();
        for (const auto& [key, a] : m) {
            Emitter e;
            const double mx = std::max({a.c[0], a.c[1], a.c[2]}), sc = mx > 1.0 ? 1.0 / mx : 1.0;  // (merged, at most a bright lamp's)
            for (int l = 0; l < 3; ++l) {
                e.pos[l] = static_cast<float>(a.p[l] / a.w);
                e.col[l] = static_cast<float>(a.c[l] * sc);
            }
            e.r = std::min(a.r + 0.35f * cell_size, 7.5f);
            g_emitters.push_back(e);
        }
        dense = 0;
        for (const Emitter& e : g_emitters) {
            int n = 0;
            for (const Emitter& o : g_emitters) {
                const float dx = o.pos[0] - e.pos[0], dy = o.pos[1] - e.pos[1], dz = o.pos[2] - e.pos[2];
                if (dx * dx + dy * dy + dz * dz < 60.0f * 60.0f) ++n;
            }
            dense = std::max(dense, n);
        }
        if (dense <= kDense || cell_size >= 4.5f) break;
        cell_size = 4.5f;
    }
    if (std::getenv("RAC1_LIGHTS_TRACE") != nullptr) std::printf("[lights] merged in cells of %.1f units: at most %d lights within 60 units of one\n", cell_size, dense);
    std::printf("[lights] level %d: %zu automatic emitters, %zu before merging (%zu from %zu tie classes, %zu from the tfrags; %.0f ms)\n", L.id, g_emitters.size(), before_merge, tie_emitters, classes,
                before_merge - tie_emitters, now_ms() - t0);
}

#if defined(__WIIU__)
// (testing, any host, RAC1_MRPW_PAGES_CHECK=1, 2026-10-28) the Wii U worker's culling against the frame's own: after the capture step's
// static_frame_build / tfrag_decide, the same made again from a copy of their snapshots and from EE memory's pages as the Wii U's
// prepare keeps them (mrp_world_wiiu.inc EePages: noted once a level, copied again here every frame) - the instances, their rows,
// draws, far variants and the tfrag decisions compared bit for bit, the reads outside the pages counted; a line every 300 frames
const bool g_pages_check = std::getenv("RAC1_MRPW_PAGES_CHECK") != nullptr && std::atoi(std::getenv("RAC1_MRPW_PAGES_CHECK")) != 0;
void pages_check() {
    static EePages pg;
    static int level = -1;
    static const StaticLevel* noted = nullptr;
    static uint64_t frames = 0, bad_static = 0, bad_tfrag = 0, misses = 0, insts = 0, tdraws = 0;
    if (!g_slevel.ok) return;
    if (level != g_level.id || noted != &g_slevel) {
        pg.clear();
        static_pages_note(g_slevel, pg);
        tfrag_pages_note(g_tlevel, pg);
        level = g_level.id;
        noted = &g_slevel;
        std::printf("[pages-check] level %d: %zu pages (%zu KB, %zu hot words)\n", level, pg.pages(), pg.pages() * 4, pg.hot_words());
    }
    if (frames % 2 == 0) pg.refresh_all();  // (every other frame: the hot words alone between - the Wii U's every frame)
    else pg.refresh_hot();
    pg.misses = 0;
    const StaticSnapshot snap = static_snapshot();
    StaticFrame f;
    static_frame_build_at(g_slevel, g_rcols, f, g_static_check, snap, &pg);
    bool same = f.on[0] == g_sframe.on[0] && f.on[1] == g_sframe.on[1] && f.insts.size() == g_sframe.insts.size() && f.variant_gif == g_sframe.variant_gif;
    for (int k = 0; k < 2 && same; ++k) {
        same = f.draws[k].size() == g_sframe.draws[k].size();
        for (size_t i = 0; same && i < f.draws[k].size(); ++i) same = f.draws[k][i].pk == g_sframe.draws[k][i].pk && f.draws[k][i].inst == g_sframe.draws[k][i].inst;
    }
    for (size_t i = 0; same && i < f.insts.size(); ++i) {
        const StaticInst &a = f.insts[i], &b = g_sframe.insts[i];
        same = std::memcmp(a.rows, b.rows, sizeof a.rows) == 0 && std::memcmp(a.morph, b.morph, sizeof a.morph) == 0 && a.slot == b.slot && a.fog == b.fog && a.alpha == b.alpha;
    }
    if (!same && bad_static++ < 5) std::printf("[pages-check] frame %llu: the ties' / shrubs' frame differs (%zu / %zu instances)\n", static_cast<unsigned long long>(frames), f.insts.size(), g_sframe.insts.size());
    insts += f.insts.size();
    const TfragSnapshot tsnap = tfrag_snapshot();
    if (g_tlevel.ok && tsnap.valid) {
        std::vector<std::pair<uint32_t, uint8_t>> mine, theirs;
        tfrag_decide_at(g_tlevel, tsnap, false, mine, &pg);
        tfrag_decide(g_tlevel, tsnap, false, theirs);
        if (mine != theirs && bad_tfrag++ < 5) std::printf("[pages-check] frame %llu: the tfrag decisions differ (%zu / %zu)\n", static_cast<unsigned long long>(frames), mine.size(), theirs.size());
        tdraws += mine.size();
    }
    misses += pg.misses;
    if (++frames % 300 == 0)
        std::printf("[pages-check] %llu frames: %llu with another ties' / shrubs' frame, %llu with other tfrag decisions, %llu reads outside the pages; %.0f instances, %.0f tfrag draws a frame\n",
                    static_cast<unsigned long long>(frames), static_cast<unsigned long long>(bad_static), static_cast<unsigned long long>(bad_tfrag),
                    static_cast<unsigned long long>(misses), static_cast<double>(insts) / 300.0, static_cast<double>(tdraws) / 300.0);
    if (frames % 300 == 0) insts = tdraws = 0;
}

#endif
bool g_cast_cascades = false;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
std::atomic<int> g_lean_run = 0, g_lean_level = -1;  // the frames the engine drew alone, one after the other, and their level
std::atomic<bool> g_no_passes = false;               // the game frame just updated built no world passes
uint64_t g_no_passes_frames = 0, g_no_passes_bad = 0;
// orig: (host) whether the engine draws all of this frame's world and sky, and nothing else asks for the game's scene of it (its passes'
// chain captured, walked and made triangles). RAC1_NATIVE_LEAN=0: built all the same, as before
bool lean_frame() {
#endif
#ifdef RAC1_HAS_NATIVE_WORLD
    static const bool off = std::getenv("RAC1_NATIVE_LEAN") != nullptr && std::atoi(std::getenv("RAC1_NATIVE_LEAN")) == 0;
    if (off || !native_world::whole() || g_mrp_world_projection != 0 || g_env_check || g_env_diff || g_tfrag_verify || native_world::wanted() || native_world::captured()) return false;
    if (g_no_passes && g_lean_level == g_level.id) return true;  // (there is no other scene to draw; what asks for it has it from the next frame on)
    if (mrp_rt_active() || mrp_lighting_game_scene_wanted()) return false;
    if (g_lean_hold > 0) return --g_lean_hold, false;
    return true;
#else
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    return false;
#endif
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
}
std::atomic<bool> g_colours_kept = false;  // this frame's scene left them as they were (the game's point lights per pixel instead)
#endif
float g_cast_lamps[4][4] = {};  // the lamps this frame's casters were built for (views 11 + j)
int g_colours_level = -1;  // the level whose resident / tfrag colours were taken at least once (the colours held before: none) // this frame's casters outside the view made for the cascades too
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
}  // namespace
// orig: (host) see mrp_world_renderer.h
bool mrp_world_lean() { return g_frame.lean; }
// orig: (host) see mrp_world_renderer.h
bool mrp_world_passes_unneeded() {
    static const bool off = std::getenv("RAC1_NATIVE_PASSES") != nullptr && std::atoi(std::getenv("RAC1_NATIVE_PASSES")) == 0;
    const bool unneeded = !off && g_lean_run > 10 && g_lean_hold == 0 && g_lean_level == world_level_id();
    g_no_passes = unneeded;
    return unneeded;
}
// orig: (host) see mrp_world_renderer.h
void mrp_world_lean_missed(const char* what) {
    if (++g_lean_missed <= 8) std::printf("[native world] the game's drawing was asked for in a frame without it: %s\n", what);
    g_lean_hold = 30;
}
namespace {
#endif
// orig: (host) the casters' frame built with the static frame (its EE reads among the scene's captured inputs)
void shadow_static_build() {
    ShadowCull c;
    c.on = g_static_on && g_slevel.ok && g_mrp_world_projection == 0 && mrp_lighting_cull_params(c.sun, c.splits, &c.back, &c.tan_x, &c.tan_y);
    mrp_lighting_point_casters(c.pts);
    mrp_lighting_lamp_casters(c.pts + 8);
    if (c.on && !mrp_lighting_casters_wanted()) {  // (no cascade's static cache drawn next: the game lights' shadows' alone, if any)
        bool pts = false;
        for (const auto& p : c.pts) pts = pts || p[3] > 0.0f;
        c.on = pts;
        c.cascades = false;
    }
    g_cast_cascades = c.on && c.cascades;
    for (int j = 0; j < 4; ++j)
        for (int k = 0; k < 4; ++k) g_cast_lamps[j][k] = c.on ? c.pts[8 + j][k] : 0.0f;
    c.grow = mrp_lighting_caster_grow();
    static const bool vol_game = std::getenv("RAC1_SHADOW_VOL_GAME") != nullptr;  // (testing: the passes' own view for the volume)
    if (vol_game) c.tan_x = c.tan_y = 0.0f;
    static_shadow_build(g_slevel, g_rcols, g_shframe, c);
    static const int kinds = std::getenv("RAC1_SHADOW_CAST_KINDS") != nullptr ? std::atoi(std::getenv("RAC1_SHADOW_CAST_KINDS")) : 7;  // (testing: 4 tfrags)
    if (c.on && g_tlevel.ok && (kinds & 4) != 0) tfrag_shadow_decide(g_tlevel, tfrag_snapshot(), caster_volume(c), g_tshadow, g_tshadow_views);
    else {
        g_tshadow.clear();
        g_tshadow_views.clear();
    }
}
SceneInput g_input;  // (the frame's EE inputs of the scene, captured on the game's thread)
// (RAC1_PERF_DIRECT_WORLD=2) the direct world's inputs and scene, built beside the walker's (drawn) and compared with it
SceneInput g_input_direct;
SceneFrame g_scene_direct;
uint64_t g_direct_by_level[32] = {};  // (the scenes made by the direct world, per level: the report)
void direct_count(const SceneInput& in) {
    if (in.dw.ok) ++g_direct_by_level[static_cast<size_t>(g_level.id) & 31];
}
// orig: (host) the =2 comparison's inputs: the walker's own as the frame asked (the walk decodes the chain's draws when the host made
// them only for the direct world), the direct world's
void direct_compare_inputs() {
    SceneInput& d = g_input_direct;
    d.colours = g_input.colours;
    d.stat = g_input.stat;
    d.stat_level = g_input.stat_level;
    d.stat_check = g_input.stat_check;
    d.tfrag_level = g_input.tfrag_level;
    d.tfrag_colours = g_input.tfrag_colours;
    d.tfrag_kicks = g_input.tfrag_kicks;
    d.tfrag_host = g_input.tfrag_host;
    d.tfrag_check = g_input.tfrag_check;
    d.tfrag_shadow = g_input.tfrag_shadow;
    d.tfrag_shadow_views = g_input.tfrag_shadow_views;
    d.tfrag_cpu = g_input.tfrag_cpu;
    d.tfrag_cpu_colours = g_input.tfrag_cpu_colours;
    d.direct = true;
    d.dw_reset = g_input.dw_reset;
    d.walker = 1;
    g_input.direct = false;
    if (direct_world_forced()) {  // (the game's own 4:3 Original: the walker's scene as without the direct world)
        g_input.stat = nullptr;
        g_input.stat_level = nullptr;
        g_input.tfrag_host = nullptr;
    }
}
// orig: (host) the chained world's =2 comparison (RAC1_PERF_WORLD_CHAINED=2; not beside the direct world's): the walker's scene is
// the frame's, made without the passes' notes; the second input asks for them, on the comparison's own walker
bool chained_compare() { return chained_world_mode() == 2 && !direct_world_compare(); }
void chained_compare_inputs() {
    SceneInput& d = g_input_direct;
    d.colours = g_input.colours;
    d.stat = g_input.stat;
    d.stat_level = g_input.stat_level;
    d.stat_check = g_input.stat_check;
    d.tfrag_level = g_input.tfrag_level;
    d.tfrag_colours = g_input.tfrag_colours;
    d.tfrag_kicks = g_input.tfrag_kicks;
    d.tfrag_host = g_input.tfrag_host;
    d.tfrag_check = g_input.tfrag_check;
    d.tfrag_shadow = g_input.tfrag_shadow;
    d.tfrag_shadow_views = g_input.tfrag_shadow_views;
    d.tfrag_cpu = g_input.tfrag_cpu;
    d.tfrag_cpu_colours = g_input.tfrag_cpu_colours;
    d.direct = g_input.direct;
    d.dw_reset = g_input.dw_reset;
    d.walker = 1;
    d.chained.want = true;
    d.chained.scan = g_input.chained.scan;
    g_input.chained.want = false;
}
struct SceneWorker {
    std::mutex m;
    std::condition_variable cv;
    std::thread th;
    bool job = false, done = false, quit = false;
    bool capture = false, captured = true;  // (the job captures its inputs first; `captured` once they are)
    SceneAddrs addrs;
    ColourSource colours;
    uint32_t chain_start = 0, chain_end = 0;
    bool reset = false, kicks = false, built = false;
    bool build = false;  // (the job runs build_triangles after the scene)
    std::exception_ptr error;
    double ms = 0;
    void run() {
        std::unique_lock<std::mutex> lk(m);
        for (;;) {
            cv.wait(lk, [this] { return job || quit; });
            if (quit) return;
            lk.unlock();
            const double t0 = now_ms();
            const rac1::prof::Job prof_job(rac1::prof::kWorkerScene);  // (the debug menu's profiler: the job's time)
            try {
                if (capture) {
                    {
                        const rac1::prof::PartTimer part(rac1::prof::kPartSceneDecide);
                        // (the game's point lights per pixel instead; never before the level's colours were taken once)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
                        const bool freeze = g_colours_kept = mrp_lighting_points_freeze() && g_colours_level == g_level.id;
#else
                        const bool freeze = mrp_lighting_points_freeze() && g_colours_level == g_level.id;
#endif
                        g_input.colours_frozen = freeze;
                        if (g_static_on) {  // (the colours alone kept while a light is in use: the instances are this frame's)
                            if (!freeze) resident_colours_update(g_rcols, colours);
                            static_frame_build(g_slevel, g_rcols, g_sframe, g_static_check);
#if defined(__WIIU__)
                            if (g_pages_check) pages_check();
#endif
                        }
                        shadow_static_build();
                        if ((g_input.tfrag_level != nullptr || g_input.tfrag_cpu != nullptr) && !freeze) tfrag_colours_update(g_tcols, g_tlevel);
                        if (!freeze) g_colours_level = g_level.id;
                        if (g_input.tfrag_host != nullptr) tfrag_decide(g_tlevel, tfrag_snapshot(), g_tfrag_check, g_tdecide);
                    }
                    const rac1::prof::PartTimer part(rac1::prof::kPartSceneCapture);
                    if (direct_world_compare()) {
                        direct_compare_inputs();
                        scene_capture(chain_start, chain_end, g_input_direct, addrs);
                    } else if (chained_compare()) {
                        chained_compare_inputs();
                        scene_capture(chain_start, chain_end, g_input_direct, addrs);
                    }
                    scene_capture(chain_start, chain_end, g_input, addrs);
                    {
                        std::lock_guard<std::mutex> lg(m);
                        captured = true;
                    }
                    cv.notify_all();
                }
                {
                    const rac1::prof::PartTimer part(rac1::prof::kPartSceneWalk);
                    built = scene_build(*g_level.idx, g_input, g_frame.scene, reset, kicks);
                }
                if (built && direct_world_compare() && g_input_direct.dw.ok && scene_build(*g_level.idx, g_input_direct, g_scene_direct, reset, kicks))
                    scene_compare(g_frame.scene, g_scene_direct);  // (the direct world's scene against the walker's, which is drawn)
                if (built && chained_compare() && scene_build(*g_level.idx, g_input_direct, g_scene_direct, reset, kicks))
                    scene_compare(g_frame.scene, g_scene_direct, true);  // (the chained world's scene against the walker's, which is drawn)
                if (built) direct_count(direct_world_compare() ? g_input_direct : g_input);
                g_frame.built_on_worker = false;
                if (built && build) {  // the frame's triangles too, its new textures' images left to the host thread
                    const rac1::prof::PartTimer part(rac1::prof::kPartSceneTris);
                    const double tb = now_ms();
                    g_tex_defer = true;
                    build_triangles(g_frame);
                    g_tex_defer = false;
                    g_frame.ms_build = now_ms() - tb;
                    g_frame.built_on_worker = true;
                }
            } catch (...) {
                g_tex_defer = false;
                error = std::current_exception();
                built = false;
            }
            ms = now_ms() - t0;
            lk.lock();
            job = false;
            done = true;
            captured = true;
            cv.notify_all();
        }
    }
    void start(uint32_t cs, uint32_t ce, bool rs, bool ks, bool cap, const SceneAddrs& ad, const ColourSource& col, bool bt) {
        {
            std::unique_lock<std::mutex> lk(m);
            cv.wait(lk, [this] { return !job; });  // (a job not waited for: its frame's outputs are about to be written again)
            if (!th.joinable()) th = std::thread([this] {
                rac1::prof::thread_name("MRP scene worker");
                run();
            });
            colours = col;
            capture = cap;
            captured = !cap;
            addrs = ad;
            chain_start = cs;
            chain_end = ce;
            reset = rs;
            kicks = ks;
            build = bt;
            done = false;
            error = nullptr;
            job = true;
        }
        cv.notify_all();
    }
    void wait_captured() {
        std::unique_lock<std::mutex> lk(m);
        cv.wait(lk, [this] { return captured; });
    }
    bool wait() {
        std::unique_lock<std::mutex> lk(m);
        cv.wait(lk, [this] { return done; });
        if (error) std::rethrow_exception(error);
        return built;
    }
    ~SceneWorker() {
        {
            std::lock_guard<std::mutex> lk(m);
            quit = true;
        }
        cv.notify_all();
        if (th.joinable()) th.join();
    }
};
SceneWorker g_worker;
// (RAC1_MRPW_THREAD=0: the scene built on the host thread, at mrp_world_begin_frame_async as before; testing modes too)
bool scene_threaded() {
    static const bool on = [] {
        const char* e = std::getenv("RAC1_MRPW_THREAD");
        return (e == nullptr || std::atoi(e) != 0) && !g_env_check && !g_env_diff;
    }();
    return on;
}
#if defined(__WIIU__)
// (testing, RAC1_MRPW_SKY_CHECK=1, with RAC1_MRPW_THREAD=0 - the scene built on the game's thread, the chain in EE memory still the frame's -,
// 2026-10-28) the sky as the Wii U's capture makes it (mrpw::sky_capture, mrp_world_sky.inc: the sky pass's range walked in EE memory) against
// the walker's in the frame's scene: its packets and their writes, the asset, the texture entries, the projection A; the first differences
// printed, a summary every 300 frames
void sky_check(const SceneFrame& S, bool reset) {
    static const bool on = std::getenv("RAC1_MRPW_SKY_CHECK") != nullptr;
    if (!on) return;
    static uint64_t frames = 0, bad = 0, packets = 0, writes = 0, kicks = 0, outside = 0;
    static double ms = 0.0;
    static int shown = 0;
    const PassRange* r = nullptr;
    for (const PassRange& p : scene_passes())
        if (p.pass == 3) r = &p;
    if (r == nullptr || !S.has_sky) return;
    static SceneFrame mine;
    uint32_t out = 0;
    const double t0 = now_ms();
    sky_capture(r->first, r->end, scene_addrs(), mine, reset, &out);
    ms += now_ms() - t0;
    outside += out;
    std::vector<const ScenePacket*> wp;
    for (const ScenePacket& p : S.packets)
        if (p.sky) wp.push_back(&p);
    std::string why;
    if (wp.size() != mine.packets.size()) why = "packets " + std::to_string(wp.size()) + " / " + std::to_string(mine.packets.size());
    for (size_t k = 0; why.empty() && k < wp.size(); ++k) {
        const ScenePacket& a = *wp[k];
        const ScenePacket& b = mine.packets[k];
        if (a.sky_count != b.sky_count) {
            why = "packet " + std::to_string(k) + ": writes " + std::to_string(a.sky_count) + " / " + std::to_string(b.sky_count);
            break;
        }
        for (uint32_t i = 0; i < a.sky_count; ++i) {
            const SkyWrite& x = S.sky[a.sky_first + i];
            const SkyWrite& y = mine.sky[b.sky_first + i];
            if (x.v != y.v || x.q != y.q || x.reg != y.reg || x.mode != y.mode) {
                char b2[160];
                std::snprintf(b2, sizeof b2, "packet %zu write %u: reg %02x mode %u %016llx / reg %02x mode %u %016llx", k, i, x.reg, x.mode,
                              static_cast<unsigned long long>(x.v), y.reg, y.mode, static_cast<unsigned long long>(y.v));
                why = b2;
                break;
            }
        }
    }
    if (why.empty() && S.sky_kicks != mine.sky_kicks) why = "kicks " + std::to_string(S.sky_kicks) + " / " + std::to_string(mine.sky_kicks);
    if (why.empty() && (S.sky_asset != mine.sky_asset || S.sky_tex != mine.sky_tex || S.sky_a != mine.sky_a)) why = "the asset, its entries or the projection";
    if (frames % 300 == 0) {  // (the GS registers the sky leaves: the world's start on the Wii U)
        uint64_t last[0x80] = {};
        bool set[0x80] = {};
        for (const SkyWrite& w : mine.sky)
            if (w.mode == 0 && (w.reg & 0x7f) >= 0x06) {
                last[w.reg & 0x7f] = w.v;
                set[w.reg & 0x7f] = true;
            }
        std::printf("[mrpw] sky check: the registers the sky leaves:");
        for (int r = 0; r < 0x80; ++r)
            if (set[r]) std::printf(" %02x=%llx", r, static_cast<unsigned long long>(last[r]));
        std::printf("\n");
    }
    ++frames;
    packets += mine.packets.size();
    writes += mine.sky.size();
    kicks += mine.sky_kicks;
    if (!why.empty()) {
        ++bad;
        if (shown++ < 10) std::printf("[mrpw] sky check: frame %llu differs: %s\n", static_cast<unsigned long long>(frames), why.c_str());
    }
    if (frames % 300 == 0)
        std::printf("[mrpw] sky check: %llu frames, %llu differ; the capture's %.1f packets, %.1f writes, %.2f kicks a frame, %llu tags outside the range, "
                    "%.3f ms a frame\n",
                    static_cast<unsigned long long>(frames), static_cast<unsigned long long>(bad), static_cast<double>(packets) / static_cast<double>(frames),
                    static_cast<double>(writes) / static_cast<double>(frames), static_cast<double>(kicks) / static_cast<double>(frames),
                    static_cast<unsigned long long>(outside), ms / static_cast<double>(frames));
}

// ((2026-10-28) the host sky, mrp_sky_host.inc) a scene's sky packets through a GS front of their own from the frame's registers, into
// `T` (its vertices, indices, batches): the check's, the PC's picture
void sky_frame_build(Frame& T, const SceneFrame& S) {
    T.scene = SceneFrame{};
    T.scene.sky = S.sky;
    for (const ScenePacket& p : S.packets)
        if (p.sky) T.scene.packets.push_back(p);
    T.scene.sky_tex = S.sky_tex;
    T.scene.sky_asset = S.sky_asset;
    T.scene.sky_a = S.sky_a;
    T.scene.has_sky = S.has_sky;
    T.v.clear();
    T.idx.clear();
    T.batches.clear();
    T.sky_host.clear();
    T.merge_afail = g_frame.merge_afail;
    GsFront g(T);
    for (uint32_t r = 0; r < 128; ++r) g.regs[r] = g_frame.gs_regs[r];
    glm::mat4 vpm;
    std::memcpy(&vpm[0][0], g_frame.in.vp, sizeof g_frame.in.vp);
    g.sky_mode = g_frame.in.projection != 0 ? 1 : 0;
    g.sky_vp = glm::dmat4(vpm);
    std::memcpy(&g.sky_a[0][0], T.scene.sky_a.data(), sizeof(double) * 16);
    for (const ScenePacket& p : T.scene.packets) g.sky_packet(p);
    for (uint32_t r = 0; r < 128; ++r) T.gs_regs[r] = g.regs[r];  // (the registers the sky leaves)
}

// (testing, RAC1_SKY_HOST_CHECK=1, the PC, RAC1_MRPW_THREAD=0 - the game's sky pass run, the frame's chain in EE memory - 2026-10-28)
// the host sky (mrp_sky_host.inc) against the capture of the pass (the walker's scene `S`): the variant's ops noted after the pass, the
// host's stream made and run (its stars by 0x28bd58 again, its writes put back), both through a GS front; then every triangle of the
// capture's found among the host's, in order - the GS state it is drawn with (RKey, the texture word, layer, draw_flags, FOGCOL), its
// corners' RGBA, fog, S / Q and T / Q, and where the GS puts them (the capture's X, Y as kicked, 1/16 pixel; the host's direction through
// the projection A) -; the host's triangles not in the capture (the pass culled them) told apart by where they are: on the frame, all
// off it, or across the camera's plane. A summary every 300 frames, the first differences printed
void sky_host_check(const SceneFrame& S, bool reset) {
    static const bool on = std::getenv("RAC1_SKY_HOST_CHECK") != nullptr;
    if (!on || !S.has_sky) return;
    if (!g_pass_noted) return;  // (a sky not render_frame's: the flight's, the title's - not the host sky's)
    g_pass_noted = false;
    static SkyStream hs;
    static SceneFrame hf;
    static vu1::Vu1* vu = nullptr;
    if (!sky_host_ops_after_pass() || !sky_host_stream(hs, 1.0f) || !sky_capture_run(hs, hf, reset, &vu)) return;
    static Frame fc, fh;
    sky_frame_build(fc, S);
    static const bool game_mode = std::atoi(std::getenv("RAC1_SKY_HOST_CHECK")) == 2;  // (the corners' X, Y the pass's own computing: exact)
    if (game_mode) {
        g_game_view.on = true;
        for (uint32_t k = 0; k < 16; ++k) g_game_view.v[k] = lwc1(OV(0x00166d80u) + 4 * k);
        for (uint32_t k = 0; k < 4; ++k) {
            g_game_view.scale[k] = lwc1(OV(0x0016cbd0u) + 4 * k);
            g_game_view.off[k] = lwc1(OV(0x0016cbe0u) + 4 * k);
        }
    }
    {
        vu0::Vu0& v0 = vu0::global();
        const VUState vs = v0.st;
        hf.sky_a = S.sky_a;  // (the host's corners where the capture's A puts them: its X, Y are that A's - a widened shadow run's on the PC)
        sky_frame_build(fh, hf);
        v0.st = vs;
    }
    g_game_view.on = false;
    struct Tri {
        RKey rk;
        uint32_t word = 0, layer = 0, st0 = 0, st1 = 0;
        const GpuV* c[3] = {};
    };
    auto tris = [](const Frame& T, std::vector<Tri>& out) {
        out.clear();
        for (const Batch& b : T.batches)
            for (uint32_t i = b.first; i + 3 <= b.first + b.count; i += 3) {
                Tri t;
                t.rk = b.rk;
                for (int k = 0; k < 3; ++k) t.c[k] = &T.v[T.idx[i + static_cast<uint32_t>(k)]];
                t.word = t.c[2]->word;
                t.layer = t.c[2]->layer;
                t.st0 = t.c[2]->state[0];
                t.st1 = t.c[2]->state[1];
                out.push_back(t);
            }
    };
    static std::vector<Tri> tc, th;
    tris(fc, tc);
    tris(fh, th);
    static uint64_t frames = 0, ctris = 0, matched = 0, unmatched = 0, skipped_on = 0, skipped_off = 0, skipped_cross = 0, regs_bad = 0, err_n = 0;
    static double err_max = 0.0, err_sum = 0.0;
    static int shown = 0;
    ++frames;
    ctris += tc.size();
    const double ox = static_cast<double>(g_frame.env_xyoff & 0xffff) / 16.0, oy = static_cast<double>((g_frame.env_xyoff >> 32) & 0xffff) / 16.0;
    auto same_state = [](const Tri& a, const Tri& b) { return a.rk == b.rk && a.word == b.word && a.layer == b.layer && a.st0 == b.st0 && a.st1 == b.st1; };
    auto ratio = [](const GpuV& v, int l) { return v.stq[2] != 0.0f ? static_cast<double>(v.stq[l]) / static_cast<double>(v.stq[2]) : 0.0; };
    auto corner_err = [&](const GpuV& a, const GpuV& b, bool tex) -> double {  // (b the host's) -1: not the same corner
        if (std::memcmp(a.rgba, b.rgba, 4) != 0 || a.fog != b.fog || !(b.vu[2] > 0.0f)) return -1.0;
        if (tex && (std::fabs(ratio(a, 0) - ratio(b, 0)) > 1e-5 || std::fabs(ratio(a, 1) - ratio(b, 1)) > 1e-5)) return -1.0;
        const double dx = static_cast<double>(a.vu[0]) - b.vu[0], dy = static_cast<double>(a.vu[1]) - b.vu[1];
        const double e = std::sqrt(dx * dx + dy * dy);
        return e < 0.5 ? e : -1.0;
    };
    // a host triangle the pass did not draw: on the frame (the game's frame buffer from XYOFFSET, fw x fh) or not - its corners' directions
    // through the capture's A, the part in front of the camera (w > 0) projected, tested against the frame's rectangle (separating axes)
    const double scr_w = lhu(0x001518d0u) != 0 ? lhu(0x001518d0u) : 512.0, scr_h = lhu(0x001518d2u) != 0 ? lhu(0x001518d2u) : 416.0;
    glm::dmat4 A;
    std::memcpy(&A[0][0], S.sky_a.data(), sizeof(double) * 16);
    auto skipped = [&](const Tri& t) {
        glm::dvec3 h[3];
        bool behind = false;
        for (int c = 0; c < 3; ++c) {
            const glm::dvec4 hp = A * glm::dvec4(t.c[c]->wp[0], t.c[c]->wp[1], t.c[c]->wp[2], 0.0);
            h[c] = glm::dvec3(hp.x, hp.y, hp.w);
            if (!(hp.w > 1e-9)) behind = true;
        }
        std::vector<glm::dvec2> poly;  // (the triangle clipped to w > e, projected)
        for (int c = 0; c < 3; ++c) {
            const glm::dvec3 &a = h[c], &b = h[(c + 1) % 3];
            const double e = 1e-9;
            if (a.z > e) poly.emplace_back(a.x / a.z, a.y / a.z);
            if ((a.z > e) != (b.z > e)) {
                const double u = (e - a.z) / (b.z - a.z);
                const glm::dvec3 m = a + (b - a) * u;
                poly.emplace_back(m.x / m.z, m.y / m.z);
            }
        }
        bool on = poly.size() >= 3;
        if (on) {  // (separating axes: the rectangle's, then the polygon's edges)
            double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300;
            for (const auto& p : poly) {
                x0 = std::min(x0, p.x);
                x1 = std::max(x1, p.x);
                y0 = std::min(y0, p.y);
                y1 = std::max(y1, p.y);
            }
            if (x1 < ox || x0 > ox + scr_w || y1 < oy || y0 > oy + scr_h) on = false;
            double area = 0.0;
            for (size_t k = 0; k < poly.size(); ++k) area += poly[k].x * poly[(k + 1) % poly.size()].y - poly[(k + 1) % poly.size()].x * poly[k].y;
            const glm::dvec2 rc[4] = {{ox, oy}, {ox + scr_w, oy}, {ox, oy + scr_h}, {ox + scr_w, oy + scr_h}};
            for (size_t k = 0; on && k < poly.size(); ++k) {
                const glm::dvec2 p = poly[k], q = poly[(k + 1) % poly.size()];
                bool all_out = true;
                for (const auto& r : rc)
                    if (((q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x)) * area >= 0.0) all_out = false;
                if (all_out) on = false;
            }
        }
        if (!on) ++skipped_off;
        else if (behind) ++skipped_cross;
        else ++skipped_on;
        static int told_on = 0;
        if (on && frames >= 300 && told_on < 6) {
            ++told_on;
            std::printf("[sky-host] check: frame %llu: a host triangle not drawn by the pass, on the frame (%.0f..%.0f x %.0f..%.0f):", static_cast<unsigned long long>(frames), ox,
                        ox + scr_w, oy, oy + scr_h);
            for (const auto& p : poly) std::printf(" (%.1f %.1f)", p.x, p.y);
            std::printf(" w %.3g %.3g %.3g\n", h[0].z, h[1].z, h[2].z);
        }
    };
    size_t j = 0;
    for (size_t i = 0; i < tc.size(); ++i) {
        const Tri& a = tc[i];
        const bool tex = (a.st0 & 1u) != 0;
        size_t k = j;
        double e3 = 0.0;
        for (; k < th.size(); ++k) {
            const Tri& b = th[k];
            if (!same_state(a, b)) continue;
            double e = 0.0;
            bool ok = true;
            for (int c = 0; ok && c < 3; ++c) {
                const double ec = corner_err(*a.c[c], *b.c[c], tex);
                ok = ec >= 0.0;
                e = std::max(e, ec);
            }
            if (ok) {
                e3 = e;
                break;
            }
        }
        if (k == th.size()) {
            ++unmatched;
            if (shown++ < 12) {
                std::printf("[sky-host] check: frame %llu: the capture's triangle %zu (of %zu) not among the host's: rk alpha %llx abe %u word %x st %x %x; corners",
                            static_cast<unsigned long long>(frames), i, tc.size(), static_cast<unsigned long long>(a.rk.alpha), a.rk.abe, a.word, a.st0, a.st1);
                for (const GpuV* c : a.c)
                    std::printf(" (%.2f %.2f rgba %02x%02x%02x%02x s/q %.4f t/q %.4f)", c->vu[0], c->vu[1], c->rgba[0], c->rgba[1], c->rgba[2], c->rgba[3], ratio(*c, 0),
                                ratio(*c, 1));
                std::printf("\n");
            }
            continue;
        }
        for (size_t m = j; m < k; ++m) skipped(th[m]);
        ++matched;
        err_max = std::max(err_max, e3);
        err_sum += e3;
        ++err_n;
        j = k + 1;
    }
    for (size_t m = j; m < th.size(); ++m) skipped(th[m]);
    {  // the registers the sky leaves (the world's start): the same but the texture's (TEX0 / TEX1 / CLAMP / MIPTBP: its packets set them) and the uploads'
        std::string diff;
        for (uint32_t r = 0; r < 128; ++r) {
            if (r == 0x06 || r == 0x07 || r == 0x14 || r == 0x15 || r == 0x08 || r == 0x09 || r == 0x34 || r == 0x35 || r == 0x36 || r == 0x37 || r == 0x01 || r == 0x02 ||
                r == 0x03 || (r >= 0x50 && r <= 0x54) || r == 0x3f)
                continue;
            if (fc.gs_regs[r] != fh.gs_regs[r]) {
                char b[64];
                std::snprintf(b, sizeof b, " %02x %llx/%llx", r, static_cast<unsigned long long>(fc.gs_regs[r]), static_cast<unsigned long long>(fh.gs_regs[r]));
                diff += b;
            }
        }
        if (!diff.empty()) {
            ++regs_bad;
            if (regs_bad <= 4) std::printf("[sky-host] check: frame %llu: the registers the sky leaves differ (capture / host):%s\n", static_cast<unsigned long long>(frames), diff.c_str());
        }
    }
    if (frames % 300 == 0)
        std::printf("[sky-host] check: %llu frames, the capture's %.1f triangles a frame: %llu found among the host's (the corners' points: %.4f px the most, %.5f "
                    "on average), %llu not; the host's others %.1f a frame: %.1f on the frame, %.1f off it, %.1f on it across the camera's plane; the registers left "
                    "differ in %llu frames\n",
                    static_cast<unsigned long long>(frames), static_cast<double>(ctris) / static_cast<double>(frames), static_cast<unsigned long long>(matched), err_max,
                    err_n != 0 ? err_sum / static_cast<double>(err_n) : 0.0, static_cast<unsigned long long>(unmatched),
                    static_cast<double>(skipped_on + skipped_off + skipped_cross) / static_cast<double>(frames), static_cast<double>(skipped_on) / static_cast<double>(frames),
                    static_cast<double>(skipped_off) / static_cast<double>(frames), static_cast<double>(skipped_cross) / static_cast<double>(frames),
                    static_cast<unsigned long long>(regs_bad));
}

// (testing, the PC: RAC1_WIIU_SKY_HOST=1 with RAC1_MRPW_THREAD=0, 2026-10-28) the host sky's stream in place of the skipped pass's range:
// run (the stars on a private VU1 of its own) and put before the frame's packets, as the Wii U's prepare does
void sky_host_pc(SceneFrame& S, bool reset) {
    static SkyStream hs;
    static SceneFrame hf;
    static vu1::Vu1* vu = nullptr;
    if (!sky_host_stream(hs, 1.0f) || !sky_capture_run(hs, hf, reset, &vu)) return;
    sky_prepend(S, hf);
}

#endif
// (RAC1_MRPW_BUILD_THREAD=0: the frame's triangles built on the host thread when it takes the frame, as before; the testing
// modes too - their checks compare the build with the faithful path's on the host thread)
bool build_threaded() {
    static const bool on = [] {
        const char* e = std::getenv("RAC1_MRPW_BUILD_THREAD");
        return scene_threaded() && (e == nullptr || std::atoi(e) != 0) && !g_tfrag_verify && std::getenv("RAC1_MRPW_CPU") == nullptr;
    }();
    return on;
}
double g_t_begin = 0;
}  // namespace

// orig: (host) see mrp_world_renderer.h
void mrp_world_begin_frame_async(bool active, uint32_t chain_start, uint32_t chain_end) {
    Frame& F = g_frame;
    F.active = false;
    F.skips.clear();
    F.skips_ready = false;
    F.pending = false;
    if (!g_world_mrp || !active) return;
    if (!init_gl()) return;
    const int id = world_level_id();
    // (a level without its asset is not read again every frame: tried, and no world)
    if (g_level.id != id || !g_level.tried || (g_level.world != nullptr && (vk::is_active() ? g_level.vk_tvbo.buffer == VK_NULL_HANDLE : g_level.vao == 0))) {
        load_level(id);
        g_rcols.all_dirty = true;
    }
    if (!g_level.loaded) return;
#ifdef RAC1_HAS_NATIVE_WORLD
#if !defined(__WIIU__)  // (the Wii U's: wiiu_native_reads)
    if (native_world::wanted()) native_world::capture(*g_level.world, g_level.tex, g_level.id);  // (RAC1_NATIVE_WORLD=check)
    if (native_world::drawing()) native_world::update(*g_level.world, g_level.tex, g_level.id);  // (RAC1_NATIVE_WORLD=draw)
#endif
#endif
    g_t_begin = now_ms();
    if (mrp_rt_active()) {  // (Water Reflections (RT): the zones' mask - the ray tracing's partitions by zone cell, mrp_rt.h)
        if (mrp_rt_level_id() != g_level.id) mrp_rt_level(rt_gather(g_level));  // (the row turned to an RT value during the level)
        uint8_t zone[0x80];
        for (uint32_t k = 0; k < 0x80; ++k) zone[k] = static_cast<uint8_t>(lbu(OV(0x00173d00u) + k));
        mrp_rt_note_zones(zone);
        // (the lit colours the hits are shaded with: the last capture's - the worker is not running here)
        mrp_rt_note_colours(g_rcols.mirror, g_rcols.instances_changed, g_tcols.mirror, g_tcols.entries_changed);
        float fog[4];
        for (uint32_t k = 0; k < 4; ++k) fog[k] = lwc1(OV(0x0016cc60u) + 4 * k);
        mrp_rt_note_fog(fog, static_cast<uint32_t>(mrp_chain_gs_reg(0x3d) & 0xffffff), g_mrp_world_fog != 0);
    }
    {  // build_triangles' inputs from the host's state (Frame::BuildInputs)
        mrp_world_view_proj(F.in.vp);
        F.in.widen = mrp_lod_frame_widen();
        F.in.projection = g_mrp_world_projection;
        F.in.modern_shadows = g_modern_shadows;
        F.in.sky = g_render_sky;
        F.in.tfrag = g_render_tfrag;
        F.in.tie = g_render_tie;
        F.in.shrub = g_render_shrub;
    }
    {  // the frame's draw environment's XYOFFSET_1 (0x13cf10, 11 qwords)
        F.env_xyoff = 0;
        for (uint32_t q = 0; q < 0xb; ++q) {
            const uint32_t a = 0x0013cf10 + q * 16;
            if (lbu(a + 8) == 0x18) F.env_xyoff = static_cast<uint64_t>(lwu(a)) | (static_cast<uint64_t>(lwu(a + 4)) << 32);
        }
    }
    {  // the GS registers before the frame's chain (build_triangles): as the last chain read left them
        for (uint32_t r = 0; r < 128; ++r) F.gs_regs[r] = mrp_chain_gs_reg(r);
    }
    // the passes' ranges the chain's reader skips: scene_build builds a scene exactly when there are passes and a chain
    static const bool sky_noskip = std::getenv("RAC1_MRPW_SKY_NOSKIP") != nullptr;  // (testing: the sky's range not skipped by the chain's reader)
    if (!scene_passes().empty() && chain_start != 0) {
        for (const PassRange& r : scene_passes())
            if (r.pass != 3 || !sky_noskip) F.skips.push_back({r.first, r.end - 16});
        F.skips_ready = true;
    }
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    F.env_fog = (lwu(OV(0x0016cc70)) | lwu(OV(0x0016cc74)) << 8 | lwu(OV(0x0016cc78)) << 16) & 0xffffffu;
    F.pending = true;
    F.lean = lean_frame();
    g_lean_run = F.lean ? g_lean_run + 1 : 0;
    if (g_lean_level != g_level.id) g_no_passes = false;  // (said for the level before)
    if (g_no_passes) ++g_no_passes_frames, g_no_passes_bad += !F.lean;
    g_lean_level = g_level.id;
    if (F.lean) {
        // (the colours of the game's tables stay as they were last taken; the engine takes its own, and keeps them in the same frames)
        const bool freeze = g_colours_kept = mrp_lighting_points_freeze() && g_colours_level == g_level.id;
        if (!freeze) g_colours_level = g_level.id;
        g_cast_cascades = false;
        g_level.reset_walker = true;
        return;
    }
#endif
    const bool kicks = g_env_check || std::getenv("RAC1_MRPW_CPU") != nullptr;
#if !defined(__WIIU__) && !defined(RAC1_HAS_NATIVE_WORLD)
    F.pending = true;
#endif
    g_input.colours = g_static_on ? &g_rcols : nullptr;
    g_input.stat = g_static_on ? &g_sframe : nullptr;
    g_input.stat_level = g_static_on ? &g_slevel : nullptr;
    g_input.stat_check = g_static_check;
    {  // the tfrag GPU path: the world projection, not the testing modes
        const bool on = tfrag_gpu_enabled() && g_tlevel.ok && g_mrp_world_projection == 0 && !g_env_check && !g_env_diff && tfrag_gpu_init();
        g_input.tfrag_level = on ? &g_tlevel : nullptr;
        g_input.tfrag_colours = on ? &g_tcols : nullptr;
        g_input.tfrag_kicks = on && g_tfrag_verify;
        const TfragSnapshot& S = tfrag_snapshot();  // (the decisions: made in the capture step, from the pass's snapshot)
        // (the CPU tfrag fallback - no GPU path - with the direct world: the host's decisions drawn by the CPU reference, mrp_world_scene.h)
        const bool cpu = !on && direct_world_mode() != 0 && tfrag_gpu_enabled() && g_tlevel.ok && g_mrp_world_projection == 0 && !g_env_check && !g_env_diff && !g_tfrag_check;
        g_input.tfrag_cpu = cpu ? &g_tlevel : nullptr;
        g_input.tfrag_cpu_colours = cpu ? &g_tcols : nullptr;
        g_input.tfrag_host = (on || cpu) && S.valid && (g_tfrag_check || (S.handle && mrp_world_tfrag_lod())) ? &g_tdecide : nullptr;
        g_input.tfrag_check = g_tfrag_check;
        g_input.tfrag_shadow = g_modern_shadows != 0 && g_input.tfrag_level != nullptr ? &g_tshadow : nullptr;
        g_tfrag_shadow_on = g_input.tfrag_shadow != nullptr;
        g_input.tfrag_shadow_views = &g_tshadow_views;
    }
    g_input.direct = direct_world_on();  // (RAC1_PERF_DIRECT_WORLD: the world's ranges scanned, not walked, when the host makes them)
    g_input.chained.want = chained_world_mode() == 1;  // (RAC1_PERF_WORLD_CHAINED: the passes' own notes of their tie A / shrub A draws)
    g_input.chained.scan = !kicks;  // (RAC1_PERF_WORLD_SCAN: its world ranges scanned in place, not copied and walked)
    g_input.dw_reset = g_level.reset_walker;
    g_input.walker = 0;
    if (scene_threaded()) {  // (the capture on the worker too: the host must call mrp_world_wait_captured before the game's state changes)
        g_worker.start(chain_start, chain_end, g_level.reset_walker, kicks, true, scene_addrs(), colour_source(), build_threaded());
    } else {
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        const bool freeze = g_colours_kept = mrp_lighting_points_freeze() && g_colours_level == g_level.id;
#else
        const bool freeze = mrp_lighting_points_freeze() && g_colours_level == g_level.id;
#endif
        g_input.colours_frozen = freeze;
        if (g_static_on) {  // (the colours alone kept while a light is in use: the instances are this frame's)
            if (!freeze) resident_colours_update(g_rcols, colour_source());
            static_frame_build(g_slevel, g_rcols, g_sframe, g_static_check);
#if defined(__WIIU__)
            if (g_pages_check) pages_check();
#endif
        }
        shadow_static_build();
        if ((g_input.tfrag_level != nullptr || g_input.tfrag_cpu != nullptr) && !freeze) tfrag_colours_update(g_tcols, g_tlevel);
        if (!freeze) g_colours_level = g_level.id;
        if (g_input.tfrag_host != nullptr) tfrag_decide(g_tlevel, tfrag_snapshot(), g_tfrag_check, g_tdecide);
        if (direct_world_compare()) {
            direct_compare_inputs();
            scene_capture(chain_start, chain_end, g_input_direct);
        } else if (chained_compare()) {
            chained_compare_inputs();
            scene_capture(chain_start, chain_end, g_input_direct);
        }
        scene_capture(chain_start, chain_end, g_input);
        g_worker.built = scene_build(*g_level.idx, g_input, F.scene, g_level.reset_walker, kicks);
        if (g_worker.built && direct_world_compare() && g_input_direct.dw.ok && scene_build(*g_level.idx, g_input_direct, g_scene_direct, g_level.reset_walker, kicks))
            scene_compare(F.scene, g_scene_direct);
        if (g_worker.built && chained_compare() && scene_build(*g_level.idx, g_input_direct, g_scene_direct, g_level.reset_walker, kicks))
            scene_compare(F.scene, g_scene_direct, true);
        if (g_worker.built) direct_count(direct_world_compare() ? g_input_direct : g_input);
        g_worker.ms = now_ms() - g_t_begin;
#if defined(__WIIU__)
        sky_check(F.scene, g_level.reset_walker);  // (testing, RAC1_MRPW_SKY_CHECK=1)
        sky_host_check(F.scene, g_level.reset_walker);  // (testing, RAC1_SKY_HOST_CHECK=1)
        sky_host_pc(F.scene, g_level.reset_walker);     // (testing, RAC1_WIIU_SKY_HOST=1: the pass not run)
#endif
    }
    g_level.reset_walker = false;
}

// orig: (host) see mrp_world_renderer.h
bool mrp_world_pending() { return g_frame.pending; }

// orig: (host) see mrp_world_renderer.h
void mrp_world_wait_captured() {
    RAC1_PROF_ZONE(kSceneCaptureWait);
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (g_frame.pending && !g_frame.lean && scene_threaded()) g_worker.wait_captured();
#else
    if (g_frame.pending && scene_threaded()) g_worker.wait_captured();
#endif
}

// orig: (host) see mrp_world_renderer.h
void mrp_world_drop_frame() {
    Frame& F = g_frame;
    if (!F.pending) return;
    F.pending = false;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (scene_threaded() && !F.lean) {
#else
    if (scene_threaded()) {
#endif
        try {
            g_worker.wait();
        } catch (...) {
        }
    }
    create_new_buckets(g_level);  // (the textures its build found: their buckets' indices are taken)
    F.skips.clear();
    F.skips_ready = false;
    F.active = false;
}

// orig: (host) see mrp_world_renderer.h
void mrp_world_finish_frame() {
    Frame& F = g_frame;
    if (!F.pending) return;
    F.pending = false;
    F.uploaded = false;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (F.lean) {
        emissive_refresh();
        g_emis_frame = g_emis.on && F.in.modern_shadows != 0;
        F.v.clear(), F.idx.clear(), F.batches.clear(), F.insts.clear(), F.inst_box.clear(), F.cmds.clear(), F.draws.clear(), F.tf.clear();
        ++F.build_serial;
        F.shadow_casters = false;
        ++g_lean_frames;
        F.active = true;
        return;
    }
#endif
    const int prof_wait = rac1::prof::begin(rac1::prof::kSceneWait);
    bool built = false;
    try {
        built = scene_threaded() ? g_worker.wait() : g_worker.built;
    } catch (...) {
        create_new_buckets(g_level);
        throw;
    }
    rac1::prof::end(prof_wait);
    create_new_buckets(g_level);  // (the textures the worker's build found, their images made here)
    const double t1 = now_ms();
    if (!built) {
        F.skips.clear();
        F.skips_ready = false;
        return;
    }
    for (int i = 0; i < 6; ++i) {
        g_st.draws[i] += F.scene.draws[i];
        g_st.unknown[i] += F.scene.unknown[i];
    }
    g_st.setups += F.scene.setups;
    if (F.scene.has_sky) {
        ++g_st.sky_frames;
        g_st.sky_packets += F.scene.sky_packets;
        g_st.sky_kicks += F.scene.sky_kicks;
        g_st.ms_sky_scene += F.scene.ms_sky;
    }
    g_st.gif_packets += F.scene.gif_packets;
    g_st.unknown_program += F.scene.unknown_program;
    g_st.col_resident += F.scene.resident;
    g_st.col_copied += F.scene.copied;
    g_st.col_verified += F.scene.verified;
    g_st.col_bad += F.scene.verify_bad;
    for (int k = 0; k < 2; ++k) {
        g_st.stat_draws[k] += F.scene.stat_draws[k];
        g_st.chk_walker[k] += F.scene.chk_walker[k];
        g_st.chk_found[k] += F.scene.chk_found[k];
        g_st.chk_missing[k] += F.scene.chk_missing[k];
        g_st.chk_extra[k] += F.scene.chk_extra[k];
    }
    g_st.tfrag_cpu_draws += F.scene.tfrag_cpu;
    g_st.tfrag_checked += F.scene.tfrag_checked;
    g_st.tfrag_bad += F.scene.tfrag_bad;
    g_st.tfrag_host += F.scene.tfrag_host;
    g_st.tchk_walker += F.scene.tchk_walker;
    g_st.tchk_found += F.scene.tchk_found;
    g_st.tchk_missing += F.scene.tchk_missing;
    g_st.tchk_extra += F.scene.tchk_extra;
    g_st.tchk_code += F.scene.tchk_code;
    g_st.stat_variants += F.scene.stat_variants;
    g_st.chk_gif_frames += F.scene.chk_gif_frames;
    g_st.chk_gif_bad += F.scene.chk_gif_bad;
    g_st.chk_gif_quads += F.scene.chk_gif_quads;
    g_st.chk_morph_bad += F.scene.chk_morph_bad;
    g_st.chk_fog_bad += F.scene.chk_fog_bad;
    g_st.chk_alpha_bad += F.scene.chk_alpha_bad;
    g_st.chk_rows_bad += F.scene.chk_rows_bad;
    g_st.chk_rows_maxrel = std::max(g_st.chk_rows_maxrel, F.scene.chk_rows_maxrel);
    for (const std::string& n : F.scene.chk_notes)
        if (g_st.chk_notes.size() < 30) g_st.chk_notes.push_back(n);
    ++g_st.scene_frames;
    if (!F.built_on_worker) {
        build_triangles(F);
        F.ms_build = now_ms() - t1;
    }
    g_st.ms_scene += g_worker.ms - (F.built_on_worker ? F.ms_build : 0.0);  // (the scene's own time, on the worker or not)
    g_st.ms_wait += t1 - g_t_begin;
    g_st.ms_build += F.ms_build;
    F.active = true;
}

#if defined(__WIIU__)
namespace {
uint64_t g_wiiu_serial = 0;  // (mrpwb::FrameView::serial)
}  // namespace

// orig: (host) see mrp_world_renderer.h
bool g_wiiu_world_async = true;  // (see mrp_world_renderer.h)
bool g_wiiu_sky_at_prepare = false;  // (see mrp_world_renderer.h)

namespace {
double g_ms_head = 0.0;  // (the preparation's first half's time, added to the second's)
uint64_t g_regs_last[4][0x80] = {};  // (mrp_world_wiiu_chain_joined)
bool g_regs_last_ok[4] = {};
bool regs_last_on() {
    static const bool on = std::getenv("RAC1_WIIU_REGS_LAST") == nullptr || std::atoi(std::getenv("RAC1_WIIU_REGS_LAST")) != 0;
    return on;
}
void wiiu_prep_dispatch();
// the frame's sky (mrp_world_wiiu_sky_capture), taken by the next prepare; the capture's time (ms), the level its VU1 was for
SceneFrame g_sky_cap;
bool g_sky_cap_fresh = false;
double g_sky_cap_ms = 0.0;
int g_sky_cap_level = -1;
// ((2026-10-28) the whole preparation on the worker, mrp_world_wiiu.inc; RAC1_WIIU_PREP_ALL, on by default, =0 the first half on the
// main thread as before) what the main thread takes for it at the prepare - the game thread's update writes EE memory and the
// snapshots meanwhile -: the snapshots' copies, the projection A and the camera, scene_from_static's constants, the sky's copied range
bool prep_all_on() {
    static const bool on = std::getenv("RAC1_WIIU_PREP_ALL") == nullptr || std::atoi(std::getenv("RAC1_WIIU_PREP_ALL")) != 0;
    return on;
}
// (a level mod's host meshes: their colours in the resident table past the level's - g_rcols.extra -, the changed words queued for
// the upload; their instances read them from in.colour_base, scene_host_meshes)
void wiiu_host_colours(HostMeshIn& in) {
    ResidentColours& rc = g_rcols;
    static std::vector<uint32_t> words;
    scene_host_mesh_colours(in, g_level.idx.get(), words);
    const size_t base = rc.mirror.size() - rc.extra;
    in.colour_base = static_cast<uint32_t>(base);
    if (words.size() != rc.extra) {
        rc.mirror.resize(base + words.size());
        rc.extra = static_cast<uint32_t>(words.size());
        rc.all_dirty = true;  // (the table's size changed: sent whole)
    }
    uint32_t run = 0, first = 0;
    bool changed = g_host_slot_amin.size() != words.size() / kTieColours;
    for (size_t i = 0; i <= words.size(); ++i) {
        const bool diff = i < words.size() && rc.mirror[base + i] != words[i];
        changed = changed || diff;
        if (diff) {
            if (run == 0) first = static_cast<uint32_t>(base + i);
            ++run;
            rc.mirror[base + i] = words[i];
        } else if (run != 0) {
            if (!rc.all_dirty) rc.dirty.emplace_back(first, run);
            run = 0;
        }
    }
    if (!changed) return;
    g_host_slot_amin.assign(words.size() / kTieColours, 0);  // (the least alpha of each one's: tie_vert_opaque)
    for (size_t k = 0; k < g_host_slot_amin.size(); ++k) {
        uint32_t m = 0xff;
        for (uint32_t j = 0; j < kTieColours; ++j) m = std::min(m, words[k * kTieColours + j] >> 24);
        g_host_slot_amin[k] = static_cast<uint8_t>(m);
    }
}
struct HeadIn {
    StaticSnapshot snap;
    TfragSnapshot tsnap;
    bool tfrag = false;
    std::array<float, 16> a{};
    std::array<float, 3> cam{};
    SceneStaticConsts k;
    bool sky = false;  // (the sky's range copied this host frame and drawn: run on the worker, its packets before the world's)
    HostMeshIn host;   // (a level mod's host meshes: their inputs, scene_host_meshes_capture)
};
HeadIn g_head_in;
bool g_job_head = false;  // (the job dispatched runs the first half too: wiiu_prep_head)
// the sky's range of the frame's chain copied by mrp_world_wiiu_sky_capture (prep-all: its codes run on the worker), the level it was
// copied in; the level the capture's private VU1 last ran for (reset at a new one: the main thread's capture or the worker's run)
SkyStream g_sky_stream;
bool g_sky_stream_fresh = false;
int g_sky_stream_level = -1;
int g_sky_vu_level = -1;
// ((2026-12-26) RAC1_WIIU_SKY_LATER, default 1) the sky's run - and, for a sky of the pass's, the walk of its range - left to the chain
// worker's job, ahead of its copy of the chain (mrp_chain_before_copy: one VU1 program at a time, as before; the range's buffer kept from the
// game until both are done): 0.8 - 1.7 ms of the main thread with the game held, every frame of the skies with stars or of the pass's. What
// it takes besides EE memory's range is taken by mrp_world_wiiu_sky_capture (g_sky_names: the prepare's textures); the world's first half,
// which puts the sky's packets first, waits for it (sky_later_wait)
struct SkyLater {
    std::mutex m;
    std::condition_variable cv;
    bool on = false;    // (this frame's run is the worker's)
    bool done = false, ok = false;
    uint32_t first = 0, end = 0;  // (the pass's range; end 0: g_sky_stream made already, the host sky's)
    bool reset = false;
} g_sky_later;
SceneFrame g_sky_names;
bool sky_later_on();
// orig: (host) (the chain's worker)
void sky_later_run() {
    SkyLater& l = g_sky_later;
    bool ok = false;
    try {
        ok = l.end == 0 || sky_capture_walk(l.first, l.end, g_sky_stream);
        if (ok) {
            g_sky_stream.ok = true;
            ok = sky_capture_run(g_sky_stream, g_sky_cap, l.reset);
        }
    } catch (const std::exception& e) {
        static int told = 0;
        if (told++ < 4) std::printf("[mrpw] the sky's run: %s\n", e.what());
        ok = false;
    }
    {
        std::lock_guard<std::mutex> lk(l.m);
        l.ok = ok;
        l.done = true;
    }
    l.cv.notify_all();
}
// orig: (host) the frame's sky there (g_sky_cap): false when its run failed
bool sky_later_wait() {
    SkyLater& l = g_sky_later;
    if (!l.on) return true;
    std::unique_lock<std::mutex> lk(l.m);
    l.cv.wait(lk, [&l] { return l.done; });
    return l.ok;
}
void sky_later_start(uint32_t first, uint32_t end, bool reset) {
    SkyLater& l = g_sky_later;
    g_sky_names.sky_asset = g_sky_stream.sky_asset;
    g_sky_names.sky_tex = g_sky_stream.sky_tex;
    l.first = first, l.end = end;
    l.reset = reset;
    l.done = l.ok = false;
    l.on = true;
    mrp_chain_before_copy(&sky_later_run);
}
// EE memory's pages the culling reads (mrp_world_wiiu.inc), noted again at a new level (g_level_loads) or after a run that read outside
// them; the class records' flags copied every prepare, the other pages RAC1_WIIU_PAGES_EVERY prepares round (default 30)
EePages g_pages;
uint64_t g_pages_loads = ~0ull;
bool g_pages_renote = false;
uint64_t g_pages_renotes = 0;
// the relighting's marks (relight_visible_mark) the worker's culling made, applied by the next prepare - never while the game thread
// runs its update, which reads them (overlay_entry.cpp world_relight): an entry relit a host frame later than with the first half on
// the main thread
struct VisPending {
    bool on = false;
    bool kind[3] = {};
    std::vector<uint32_t> idx[3];
};
VisPending g_vis_pending[4];
void vis_pending_apply() {
    VisPending& v = g_vis_pending[g_wiiu_view.slot];
    if (!v.on) return;
    v.on = false;
    relight_visible_clear();
    for (int k = 0; k < 3; ++k) {
        if (v.kind[k]) relight_visible_mark(k, ~0u);
        for (uint32_t i : v.idx[k]) relight_visible_mark(k, i);
    }
}
// (testing, RAC1_WIIU_PREP_TIME=1) the first half's parts, ms a call: 0..4 the main thread's (as before), 5..8 the worker's
double g_part_ms[10] = {};
int g_part_n = 0, g_part_wn = 0;
bool part_time_on() {
    static const bool on = std::getenv("RAC1_WIIU_PREP_TIME") != nullptr && std::atoi(std::getenv("RAC1_WIIU_PREP_TIME")) != 0;
    return on;
}
}  // namespace

// orig: (host) see mrp_world_sky.inc
void mrp_world_wiiu_sky_again() { sky_host_again(); }

// orig: (host) see mrp_world_sky.inc
void mrp_world_wiiu_sky_capture(bool walk) {
    mrp_world_wiiu_join();  // (the last run, which reads the copy and the sky host model, done)
    mrp_world_wiiu_join();  // (a frame prepared and not drawn: the first call only handed it to the worker)
    mrp_world_wiiu_tfrag_join();
    sky_later_wait();  // (the last frame's: done with its chain's reading)
    g_sky_later.on = false;
    g_sky_cap_fresh = false;
    g_sky_stream_fresh = false;
    g_sky_cap_ms = 0.0;
    if (!walk || !g_render_sky || !mrp_world_gx2_sky_ready()) {
        sky_host_forget();
        return;
    }
    if (sky_host_pending()) {  // ((2026-10-28) the host sky, mrp_sky_host.inc: the pass not run - its stream made here, run as a capture's)
        const int id = world_level_id();
        const double t0 = now_ms();
        if (sky_host_stream(g_sky_stream, std::max(1.0f, g_wiiu_view.widen(g_view_draw_widen)))) {
            if (sky_later_on()) {
                sky_later_start(0, 0, id != g_sky_vu_level);
                g_sky_cap_fresh = true;
            } else {
                mrp_chain_join();  // (already idle at orig_main.cpp:3559 before mrp_chain_start)
                g_sky_cap_fresh = sky_capture_run(g_sky_stream, g_sky_cap, id != g_sky_vu_level);
            }
            g_sky_vu_level = id;
        }
        g_sky_cap_ms = now_ms() - t0;
        g_sky_cap_level = id;
        return;
    }
    sky_host_forget();  // (none noted: the next picture has none of an older step's)
    const PassRange* r = nullptr;
    for (const PassRange& p : scene_passes())
        if (p.pass == 3) r = &p;
    if (r == nullptr) return;
    const int id = world_level_id();
    if (sky_later_on() && r->end > r->first) {
        const double tn = now_ms();
        g_sky_stream.shells.clear();
        g_sky_stream.stars_tag = ~0u;
        sky_capture_names(scene_addrs(), g_sky_stream);
        sky_later_start(r->first, r->end, id != g_sky_vu_level);
        g_sky_cap_fresh = true;
        g_sky_vu_level = id;
        g_sky_cap_ms = now_ms() - tn;
        g_sky_cap_level = id;
        return;
    }
    uint32_t outside = 0;
    mrp_chain_join();  // (already idle at orig_main.cpp:3559 before mrp_chain_start)
    const double t0 = now_ms();
    g_sky_cap_fresh = sky_capture(r->first, r->end, scene_addrs(), g_sky_cap, id != g_sky_vu_level, &outside);
    g_sky_vu_level = id;
    g_sky_cap_ms = now_ms() - t0;
    g_sky_cap_level = id;
    static uint64_t told = 0;
    if (outside != 0 && told++ < 4) std::printf("[mrpw] the sky's capture: %u tags outside the sky's range taken as the sky's\n", outside);
}

namespace {
bool ee_on_head_ready();
void wiiu_ee_post(bool sky_fresh);
}  // namespace

namespace {
#ifdef RAC1_HAS_NATIVE_WORLD
// orig: (host) (RAC1_NATIVE_WORLD=draw, ports/wiiu/NATIVE_WORLD.md) the frame's reads for the engine's world, before the game's own take the
// relighting's notes; true (Frame::lean): the engine has all it draws this frame's world with, so the game's scene of it is its sky alone
// (RAC1_NATIVE_LEAN=0: built all the same). The flights' scenes stay the game's, and a level's with a mod's meshes (and the title's with
// RAC1_NATIVE_GX2_TITLE=0)
bool wiiu_native_reads(HeadIn& in) {
    Frame& F = g_frame;
    if (!native_world::drawing()) return false;
    ++native_world::g_frame;  // (the PC's host sets it, orig_main.cpp; a frame past which its update() did not go is not the engine's)
    static const bool title = std::getenv("RAC1_NATIVE_GX2_TITLE") == nullptr || std::atoi(std::getenv("RAC1_NATIVE_GX2_TITLE")) != 0;
    if (g_level.world == nullptr || g_level.id == kFlightLevel || (g_level.id == kTitleLevel && !title)) return false;
    scene_host_meshes_capture(in.host);
    if (in.host.any) return false;
    F.env_fog = (lwu(OV(0x0016cc70)) | lwu(OV(0x0016cc74)) << 8 | lwu(OV(0x0016cc78)) << 16) & 0xffffffu;
    if (g_drawn_view.fog_on && drawn_view_used()) F.env_fog = (g_drawn_view.fog[4] | g_drawn_view.fog[5] << 8 | g_drawn_view.fog[6] << 16) & 0xffffffu;  // (the view drawn: drawn_view.h)
    const std::vector<uint32_t>* const notes[3] = {tfrag_colours_touched(), resident_colours_touched(false), resident_colours_touched(true)};
    native_world::update(*g_level.world, g_level.tex, g_level.id, notes);
    static const bool off = std::getenv("RAC1_NATIVE_LEAN") != nullptr && std::atoi(std::getenv("RAC1_NATIVE_LEAN")) == 0;
    if (off || !prep_all_on() || !(native_world::loaded_gx2() || (g_tables_due && native_world::to_load_gx2()))) return false;
    if (g_lean_hold > 0) return --g_lean_hold, false;  // (mrp_world_lean_missed)
    return true;
}
#endif
bool g_was_lean = false;  // (the frame before: its colours and pages were not looked at)
bool g_lean_before = false;  // (the frame before was the engine's: what the main thread goes by while core 2 still reads for this one)
}  // namespace

// orig: (host) the Wii U prepare's EE reads (the frame's inputs, the colours, and with RAC1_WIIU_PREP_ALL the snapshots' pages, the
// constants, the sky's textures): true when the whole first half is the worker's (its inputs taken), false for the main thread's
// first half (only the inputs and the ties' / shrubs' colours taken). (2026-11-09) Made by the head's thread with RAC1_WIIU_EE_ON_HEAD
bool wiiu_prepare_reads(bool sky_fresh) {
    Frame& F = g_frame;
    const double t0 = now_ms();
    // (testing, RAC1_WIIU_PREP_TIME=1: the first half's parts, ms a call, every 120 calls)
    const bool part_time = part_time_on();
    double* const part_ms = g_part_ms;
    int& part_n = g_part_n;
    double tp = t0;
    auto part = [&](int k) {
        if (!part_time) return;
        const double t = now_ms();
        part_ms[k] += t - tp;
        tp = t;
    };
    {  // build_triangles' inputs (Frame::BuildInputs): the game's own projection (g_mrp_world_projection 1, mrp_world_gx2_init), no
       // widening, no modern lighting
        mrp_world_view_proj(F.in.vp);
        F.in.widen = 1.0f;
        F.in.projection = g_mrp_world_projection;
        F.in.modern_shadows = 0;
        F.in.sky = g_render_sky;
        F.in.tfrag = g_render_tfrag;
        F.in.tie = g_render_tie;
        F.in.shrub = g_render_shrub;
    }
    {  // the frame's draw environment's XYOFFSET_1 (0x13cf10, 11 qwords)
        F.env_xyoff = 0;
        for (uint32_t q = 0; q < 0xb; ++q) {
            const uint32_t a = 0x0013cf10 + q * 16;
            if (lbu(a + 8) == 0x18) F.env_xyoff = static_cast<uint64_t>(lwu(a)) | (static_cast<uint64_t>(lwu(a + 4)) << 32);
        }
    }
    {  // the GS registers before the world's packets (the frame environment's DIRECT packets the PC's walker reads, SceneFrame::regs):
       // those the MRP's chain reader had at the frame's first world pass (MrpChainFrame::regs_at: its reading waited for here).
       // (with the GS replica - RAC1_WIIU_REPLICA=1 -, or no world pass met: the values the frame environment had on Veldin - the PC's
       // walker: TEST_1 0x5360b, ALPHA_1 0x8000000044, ZBUF_1 0x10000d8, PRMODECONT 1, TEXA 0x8000000000, FBA_1 0 -, FOGCOL and the
       // others as the chain's reading left them: the texture registers are set by each packet's texture prims anyway)
        // (the Wii U: the frame before's, kept when its chain was joined - mrp_world_wiiu_chain_joined -: waiting for this frame's
        // reader here cost 5-17 ms a host frame on Veldin, and these registers hardly change from a frame to the next)
        const uint64_t* regs = nullptr;
        if (mrp_chain_used()) {
            if (g_regs_last_ok[g_wiiu_view.slot] && regs_last_on()) {
                regs = g_regs_last[g_wiiu_view.slot];
            } else {
                mrp_chain_join();
                if (mrp_chain_frame().regs_at_ok) regs = mrp_chain_frame().regs_at;
            }
        }
        if (regs != nullptr) {
            for (uint32_t r = 0; r < 128; ++r) F.gs_regs[r] = regs[r];
        } else {
            for (uint32_t r = 0; r < 128; ++r) F.gs_regs[r] = mrp_chain_gs_reg(r);
            F.gs_regs[0x47] = 0x5360bull;
            F.gs_regs[0x42] = 0x8000000044ull;
            F.gs_regs[0x4e] = 0x10000d8ull;
            F.gs_regs[0x1a] = 1;
            F.gs_regs[0x3b] = 0x8000000000ull;
            F.gs_regs[0x4a] = 0;
        }
    }
    part(0);
    // the ties / shrubs made by the host (mrp_world_static.h: the snapshot static_note_pass took before the passes, handle on - the
    // world passes' culling is off on the Wii U, RAC1_WORLD_PASS_SKIP=6, and so is the relighting: the colours stay the level's load's)
    {  // (the Wii U: with the passes' relighting off - RAC1_WORLD_PASS_SKIP=6 - the colours stay the level's load's, and comparing the
       // whole table every host frame cost ~3.5 ms on Veldin: compared every RAC1_WIIU_COLOUR_EVERY host frames, default 30, and when
       // the level's tables move; a colour the game still changes shows up to that many frames late)
        static const int every = std::getenv("RAC1_WIIU_COLOUR_EVERY") != nullptr ? std::max(1, std::atoi(std::getenv("RAC1_WIIU_COLOUR_EVERY"))) : 30;
        static int since = 0;
        const ColourSource src = colour_source();
#ifdef RAC1_HAS_NATIVE_WORLD
        F.lean = wiiu_native_reads(g_head_in);
        if (!F.lean && g_tables_due) tables_make();
#endif
        if (g_was_lean && !F.lean) g_rcols.all_dirty = g_tcols.all_dirty = g_pages_renote = true;  // (all of it looked at again)
        g_was_lean = F.lean;
        if (F.lean) {
            resident_colours_update_touched(g_rcols, src, true);  // (the notes dropped: the engine had them)
        } else if (g_rcols.all_dirty || !(src == g_rcols.src) || ++since >= every) {
            resident_colours_update(g_rcols, src);
            resident_colours_update_touched(g_rcols, src, true);  // (its notes dropped: the whole table just compared)
            since = 0;
        } else {
            // ((2026-10-28) the instances the skipped passes' relighting relit - the point lights', overlay_entry.cpp world_relight -
            // compared at once, alone)
            resident_colours_update_touched(g_rcols, src, false);
        }
    }
    part(1);
    if (prep_all_on()) {  // ((2026-10-28) the rest on the worker, wiiu_prep_head: its EE reads taken here)
        HeadIn& in = g_head_in;
        if (!F.lean) {
            in.snap = static_snapshot();
            in.tsnap = tfrag_snapshot();
        }
        in.tfrag = !F.lean && g_render_tfrag && mrp_world_gx2_tfrag_ready() && g_tlevel.ok && in.tsnap.valid && in.tsnap.handle;
        if (in.tfrag) {
            // the tfrags' lit colours (their mirror, which the worker's CPU route reads): as the ties' / shrubs' above, the whole table
            // compared every RAC1_WIIU_TFRAG_COLOUR_EVERY host frames (default 30; 1 every frame as before) and at a new level, between
            // them the entries the skipped pass's relighting relit (overlay_entry.cpp world_relight: tfrag_colours_touch)
            static const int every = std::getenv("RAC1_WIIU_TFRAG_COLOUR_EVERY") != nullptr ? std::max(1, std::atoi(std::getenv("RAC1_WIIU_TFRAG_COLOUR_EVERY"))) : 30;
            static int since = 0;
            if (g_tcols.all_dirty || g_tcols.level != &g_tlevel || ++since >= every) {
                tfrag_colours_update(g_tcols, g_tlevel);
                tfrag_colours_update_touched(g_tcols, g_tlevel, true);
                since = 0;
            } else {
                tfrag_colours_update_touched(g_tcols, g_tlevel, false);
            }
        } else {
            tfrag_colours_update_touched(g_tcols, g_tlevel, true);  // (the notes dropped)
        }
        part(2);
        if (!F.lean) {  // the culling's EE pages: noted at a new level, then kept up to date
            static const uint32_t every = std::getenv("RAC1_WIIU_PAGES_EVERY") != nullptr ? static_cast<uint32_t>(std::max(1, std::atoi(std::getenv("RAC1_WIIU_PAGES_EVERY")))) : 30u;
            if (g_pages_loads != g_level_loads || g_pages_renote) {
                g_pages.clear();
                static_pages_note(g_slevel, g_pages);
                tfrag_pages_note(g_tlevel, g_pages);
                g_pages.refresh_all();
                if (g_pages_loads != g_level_loads)
                    std::printf("[mrpw] level %d: the worker's culling reads %zu EE pages (%zu KB) copied, %zu words every prepare\n", g_level.id, g_pages.pages(),
                                g_pages.pages() * 4, g_pages.hot_words());
                g_pages_loads = g_level_loads;
                g_pages_renote = false;
            } else {
                g_pages.refresh_hot();
                g_pages.refresh_rolling(static_cast<uint32_t>((g_pages.pages() + every - 1) / every));
            }
        }
        const SceneAddrs ad = scene_addrs();
        for (uint32_t k = 0; k < 16; ++k) in.a[k] = lwc1(ad.a + 4 * k);
        for (uint32_t k = 0; k < 3; ++k) in.cam[k] = ad.camera[k];
        scene_static_consts(in.k);
        scene_host_meshes_capture(in.host);
        wiiu_host_colours(in.host);
        in.sky = sky_fresh && F.in.sky;
        {  // the sky's textures (sky_texture: the entries' texels in EE memory, decoded once a level) resolved here, as with the game thread
            g_sky_resolved.clear();
            if (in.sky)
                for (const SceneFrame& names = g_sky_later.on ? g_sky_names : g_sky_cap; const auto& [t, e] : names.sky_tex) g_sky_resolved.emplace_back(t, sky_texture(g_level, names, t));
            g_sky_resolved_on = true;
        }
        part(3);
        if (part_time && ++part_n == 120) {
            std::printf("[mrpw] the prepare on the main thread, ms a call: the chain's wait and the registers %.2f, the ties' / shrubs' colours %.2f, "
                        "the tfrags' colours %.2f, the pages, the constants and the sky's textures %.2f\n",
                        part_ms[0] / 120, part_ms[1] / 120, part_ms[2] / 120, part_ms[3] / 120);
            part_n = 0;
            for (int k = 0; k < 5; ++k) part_ms[k] = 0.0;
        }
        g_ms_head += now_ms() - t0;
        return true;
    }
    return false;
}

void mrp_world_wiiu_prepare(bool active) {
    mrp_world_wiiu_join();  // (the frame before's second half, if it was not drawn)
    mrp_world_wiiu_join();  // (handed to the worker by the first call, waited for by this one)
    mrp_world_wiiu_tfrag_join();
    if (g_wiiu_view.first) vis_pending_apply();    // (the worker's last culling's marks: the game thread is joined)
    if (g_pages.misses != 0) {  // (a run read outside the pages - zeros there -: noted again, eight times at most)
        if (g_pages_renotes < 8) std::printf("[mrpw] the worker's culling read %u times outside its EE pages: noted again\n", g_pages.misses);
        g_pages.misses = 0;
        g_pages_renote = g_pages_renotes++ < 8;
    }
    g_sky_resolved_on = false;
    const bool sky_fresh = g_sky_cap_fresh;  // (this host frame's capture only)
    g_sky_cap_fresh = false;
    g_sky_stream_fresh = false;
    Frame& F = g_frame;
    F.active = false;
    F.pending = false;
    g_lean_before = std::exchange(F.lean, false);
    F.skips.clear();
    F.skips_ready = false;
    if (!active || !mrp_world_gx2_ready()) return;
    const int id = world_level_id();
#ifdef RAC1_HAS_NATIVE_WORLD
    if (native_world::drawing()) native_world::begin_gx2(g_level.id != id || !g_level.tried);  // (what it has of the level before let go first)
#endif
    // (a level without its asset is not read again every frame: tried, and no world)
    if (g_level.id != id || !g_level.tried) {
        load_level(id);
        g_rcols.all_dirty = true;
    }
    if (!g_level.loaded || !g_slevel.ok) return;
#if defined(__WIIU__)
    if (ee_on_head_ready()) {  // ((2026-11-09) RAC1_WIIU_EE_ON_HEAD: the reads below made by the head's thread first, wiiu_ee_post)
        wiiu_ee_post(sky_fresh);
        return;
    }
#endif
    if (wiiu_prepare_reads(sky_fresh)) {
        g_job_head = true;
        wiiu_prep_dispatch();
        return;
    }
    const double t0 = now_ms();
    const bool part_time = part_time_on();
    double* const part_ms = g_part_ms;
    int& part_n = g_part_n;
    double tp = t0;
    auto part = [&](int k) {
        if (!part_time) return;
        const double t = now_ms();
        part_ms[k] += t - tp;
        tp = t;
    };
    g_job_head = false;
    static_frame_build(g_slevel, g_rcols, g_sframe, false);
    // ((2026-10-28) the instances drawn, for the skipped passes' relighting: overlay_entry.cpp world_relight relights those alone, as the
    // passes' lists; the tfrags' below)
    if (g_wiiu_view.first) {
        relight_visible_clear();
        for (int k = 0; k < 2; ++k)
            if (g_sframe.on[k]) relight_visible_mark(1 + k, ~0u);
        for (const StaticInst& in : g_sframe.insts) {
            const uint32_t sf = g_rcols.shrub_first();
            if (in.slot < sf) relight_visible_mark(1, in.slot / kTieColours);
            else relight_visible_mark(2, (in.slot - sf) / kShrubColours);
        }
    }
    part(2);
    // the tfrags (MRP_LITE.md phase 4): the host's decisions (tfrag_decide) from the snapshot tfrag_note_pass took before the real tfrag
    // pass (handle on: overlay_entry.cpp world_pass; the game's tfrag pass runs, its culling too), drawn in the view and constants its chain
    // gives VU1 (scene_from_static: tfrag_pass_vu); their lit colours' mirror brought up to date (as the PC's capture step)
    const TfragSnapshot& ts = tfrag_snapshot();
    const bool tfrag = g_render_tfrag && mrp_world_gx2_tfrag_ready() && g_tlevel.ok && ts.valid && ts.handle;
    if (tfrag) {
        tfrag_colours_update(g_tcols, g_tlevel);
        tfrag_decide(g_tlevel, ts, false, g_tdecide);
        if (g_wiiu_view.first) {
            relight_visible_mark(0, ~0u);
            for (const auto& [k, code] : g_tdecide) relight_visible_mark(0, k);
        }
    }
    part(3);
    const SceneAddrs ad = scene_addrs();
    std::array<float, 16> a{};
    std::array<float, 3> cam{};
    for (uint32_t k = 0; k < 16; ++k) a[k] = lwc1(ad.a + 4 * k);
    for (uint32_t k = 0; k < 3; ++k) cam[k] = ad.camera[k];
    if (!scene_from_static(g_sframe, g_slevel, a, cam, tfrag ? &g_tlevel : nullptr, tfrag ? &g_tdecide : nullptr, F.scene)) return;
    {
        static HostMeshIn host;
        scene_host_meshes_capture(host);
        wiiu_host_colours(host);
        scene_host_meshes(g_level.idx.get(), a, cam, host, F.scene);  // (a level mod's host meshes, as the walker's scene has them)
    }
    // the sky (MRP_LITE.md phase 5): this frame's capture's packets before the world's, as its range is in the chain - build_triangles makes
    // its batches (Batch::sky) as the PC's, the GS registers it leaves the world's start (the PC's tfrags see its ALPHA_1)
    if (sky_fresh && F.in.sky) sky_prepend(F.scene, g_sky_cap);
    if (g_wiiu_sky_at_prepare) {  // (the second half may run beside the game thread's update: its EE reads done here, sky_texture)
        g_sky_resolved.clear();
        for (const auto& [t, e] : F.scene.sky_tex) g_sky_resolved.emplace_back(t, sky_texture(g_level, F.scene, t));
        g_sky_resolved_on = true;
    }
    part(4);
    if (part_time && ++part_n == 120) {
        std::printf("[mrpw] the prepare's first half, ms a call: the chain's wait and the registers %.2f, the ties' / shrubs' colours %.2f, "
                    "their frame %.2f, the tfrags' colours and decisions %.2f, the scene %.2f\n",
                    part_ms[0] / 120, part_ms[1] / 120, part_ms[2] / 120, part_ms[3] / 120, part_ms[4] / 120);
        part_n = 0;
        for (int k = 0; k < 5; ++k) part_ms[k] = 0.0;
    }
    g_ms_head += now_ms() - t0;
    wiiu_prep_dispatch();
}

namespace {
// orig: (host) ((2026-10-28) RAC1_WIIU_PREP_ALL) the first half's computing part, on the worker - nothing of it reads EE memory: the ties' /
// shrubs' frame from the snapshot's copy and the pages (static_frame_build_at), the tfrags' decisions (tfrag_decide_at), the scene
// (scene_from_static_k), and the sky's packets put first; the relighting's marks kept for the next prepare (g_vis_pending). false: no scene
// (testing, RAC1_WIIU_REUSE_STAT=1, 2026-11-03: how much of the frame's static draws - a packet of an instance - the frame before had:
// the share of draws found again, and the frames whose whole list came out the same, in the same order; the log every 120 frames)
void reuse_stat(const StaticFrame& f) {
    static const bool on = std::getenv("RAC1_WIIU_REUSE_STAT") != nullptr && std::atoi(std::getenv("RAC1_WIIU_REUSE_STAT")) != 0;
    if (!on) return;
    static std::vector<uint64_t> prev, cur, sorted_prev;
    static uint64_t draws = 0, found = 0, same = 0, frames = 0, lod_moves = 0;
    cur.clear();
    for (int k = 0; k < 2; ++k)
        for (const StaticDraw& d : f.draws[k]) {
            const StaticInst& si = f.insts[d.inst];  // (its colours' slot: the instance's own, frame after frame; its rows move with the camera)
            uint64_t h = reinterpret_cast<uintptr_t>(d.pk) * 0x9e3779b97f4a7c15ull;
            h = (h ^ (si.slot * 2u + static_cast<uint32_t>(k))) * 0x100000001b3ull;
            cur.push_back(h);
        }
    ++frames;
    draws += cur.size();
    if (cur == prev) ++same;
    std::vector<uint64_t> sc = cur;
    std::sort(sc.begin(), sc.end());
    for (uint64_t h : sc) found += std::binary_search(sorted_prev.begin(), sorted_prev.end(), h) ? 1 : 0;
    lod_moves += sc.size() > sorted_prev.size() ? sc.size() - sorted_prev.size() : sorted_prev.size() - sc.size();
    prev.swap(cur);
    sorted_prev.swap(sc);
    if (frames % 120 == 0) {
        std::printf("[mrpw] reuse: last 120 frames %.0f static draws a frame, %.1f%% of them in the frame before, %llu frames the same list in the same order, "
                    "%.1f draws a frame of count change\n",
                    static_cast<double>(draws) / 120.0, draws > 0 ? 100.0 * static_cast<double>(found) / static_cast<double>(draws) : 0.0,
                    static_cast<unsigned long long>(same), static_cast<double>(lod_moves) / 120.0);
        draws = found = same = lod_moves = 0;
    }
}

double g_job_t0 = 0.0;  // (the world's job's start: of the thread that runs it)
bool wiiu_prep_head() {
    // ((2026-12-27) the frame's reads done first - RAC1_WIIU_EE_ON_HEAD: core 2's, posted at the prepare's end, ~1 ms -: a drawing that starts
    // at once came here before them, and made the world with the view, the colours and the culling's tables of the frame before)
    mrp_world_wiiu_wait_ee();
    Frame& F = g_frame;
    const HeadIn& in = g_head_in;
    const double t0 = g_job_t0 = now_ms();
    ctl::mark(ctl::kPrep0);  // ((2026-10-30) the cores' timeline: the job's start, its core)
    ctl::g_prep_core.store(ctl::core_id(), std::memory_order_relaxed);
    const bool part_time = part_time_on();
    double tp = t0;
    auto part = [&](int k) {
        if (!part_time) return;
        const double t = now_ms();
        g_part_ms[k] += t - tp;
        tp = t;
    };
    VisPending& v = g_vis_pending[g_wiiu_view.slot];
    for (int k = 0; k < 3; ++k) {
        v.kind[k] = false;
        v.idx[k].clear();
    }
    bool engine = false;
#ifdef RAC1_HAS_NATIVE_WORLD
    // (the engine's world: what it sees worked out here; Frame::lean: in the place of the game's own, whose scene is its sky alone)
    engine = native_world::drawing() && native_world::prepare_gx2(F.in.vp, F.env_fog, F.lean ? &v.idx : nullptr);
#endif
    if (!F.lean) {
        static_frame_build_at(g_slevel, g_rcols, g_sframe, false, in.snap, &g_pages);
        reuse_stat(g_sframe);
        for (int k = 0; k < 2; ++k) v.kind[1 + k] = g_sframe.on[k];
        const uint32_t sf = g_rcols.shrub_first();
        for (const StaticInst& si : g_sframe.insts) {
            if (si.slot < sf) v.idx[1].push_back(si.slot / kTieColours);
            else v.idx[2].push_back((si.slot - sf) / kShrubColours);
        }
    } else {
        StaticFrame& none = g_sframe;
        none.on[0] = none.on[1] = false;
        none.insts.clear(), none.draws[0].clear(), none.draws[1].clear(), none.variant_gif.clear();
        none.variants = 0;
        for (bool& k : v.kind) k = engine;
    }
    part(5);
    if (in.tfrag) {
        tfrag_decide_at(g_tlevel, in.tsnap, false, g_tdecide, &g_pages);
        v.kind[0] = true;
        for (const auto& [k, code] : g_tdecide) v.idx[0].push_back(k);
    }
    v.on = true;
    part(6);
    const bool sky_ok = in.sky && sky_later_wait();
    part(7);
    g_scene_static_time = part_time;
    const bool ok = scene_from_static_k(g_sframe, g_slevel, in.a, in.cam, in.tfrag ? &g_tlevel : nullptr, in.tfrag ? &g_tdecide : nullptr, in.k, F.scene, sky_ok ? &g_sky_cap : nullptr);
    if (ok) scene_host_meshes(g_level.idx.get(), in.a, in.cam, in.host, F.scene);  // (a level mod's host meshes, as the walker's scene has them)
    part(8);
    if (part_time && ++g_part_wn == 120) {
        // ((2026-10-31) the labels put right - "the scene" was the vis marks' copy, "the sky's run" scene_from_static_k -, its parts added)
        const double* q = g_scene_static_ms;
        std::printf("[mrpw] the prepare's first half, ms a call: the ties' / shrubs' frame %.2f, the tfrags' decisions %.2f, the scene (scene_from_static_k) %.2f: its reset "
                    "and texture table %.2f, the sky's packets %.2f, the tfrags' draws %.2f, the ties' %.2f, the shrubs' %.2f; %zu instances, %zu + %zu tie / shrub draws, %zu tfrag "
                    "draws, %zu packets\n",
                    g_part_ms[5] / 120, g_part_ms[6] / 120, g_part_ms[8] / 120, q[0] / 120, q[1] / 120, q[2] / 120, q[3] / 120, q[4] / 120, g_sframe.insts.size(), g_sframe.draws[0].size(),
                    g_sframe.draws[1].size(), g_tdecide.size(), F.scene.packets.size());
        g_part_wn = 0;
        for (int k = 5; k < 9; ++k) g_part_ms[k] = 0.0;
        for (double& v : g_scene_static_ms) v = 0.0;
    }
    g_ms_head += now_ms() - t0;
    ctl::mark(ctl::kHead1);
    return ok;
}

// The preparation's worker (the Wii U): a core of its own (RAC1_WIIU_PREP_CORE, default 0 - the chain's reader there is done by
// then: the preparation waited for it -, -1 any), the game's thread's float rules (mffs at the dispatch, as mrp_chain.cpp's worker)
struct PrepWorker {
    std::mutex m;
    std::condition_variable cv;
    PinnedThread th;
    PinnedThread th2;  // ((2026-12-27) the boot's title: mrp_world_wiiu_title)
    bool on2 = false;  // (the jobs are `th2`'s)
    bool job = false, tfrag_only = false, tail_only = false, busy = false, quit = false;
    double fpscr = 0.0;
    ~PrepWorker() {
        {
            std::lock_guard<std::mutex> lk(m);
            quit = true;
        }
        cv.notify_all();
        if (th.joinable()) th.join();
        if (th2.joinable()) th2.join();
    }
};
PrepWorker g_prep;
std::atomic<bool> g_prep_urgent{false};  // (mrp_world_wiiu_urgent)
bool g_prep_on_main_pending = false;
double g_prep_on_main_fpscr = 0.0;
std::atomic<size_t> g_tfrag_next_di{0};
std::atomic<uint64_t> g_tfrag_adc_acc{0};
std::atomic<uint64_t> g_tfrag_ns_acc{0};
bool g_tfrag_pending = false;

bool prep_on_main_on() {
    static const bool on = std::getenv("RAC1_WIIU_PREP_ON_MAIN") == nullptr || std::atoi(std::getenv("RAC1_WIIU_PREP_ON_MAIN")) != 0;
    return on;
}
bool tfrag_parallel_on() {
    static const bool on = std::getenv("RAC1_WIIU_TFRAG_PARALLEL") == nullptr || std::atoi(std::getenv("RAC1_WIIU_TFRAG_PARALLEL")) != 0;
    return on;
}
// ((2026-10-30) RAC1_WIIU_PREP_SPLIT=1, with RAC1_WIIU_PREP_ON_MAIN: the first half on the main thread at the drawing's start, as before -
// core 0 is reading the chain then -, the second half (build_triangles, the tfrags' block) on the worker on core 0 once the chain's
// reader is done, beside the main thread's chain join, effects' prepare, 2D build, GPU and swap waits; joined before the world's draws
// (draw_frame's mrp_world_wiiu_join), where the main thread runs it itself if the worker has not started it. The tfrags' CPU route
// (RAC1_WIIU_TFRAG_VS=0) then runs whole where the second half runs (no shared drain). 0, the default: the whole job at the drawing's start)
bool prep_split_on() {
    static const bool on = prep_on_main_on() && std::getenv("RAC1_WIIU_PREP_SPLIT") != nullptr && std::atoi(std::getenv("RAC1_WIIU_PREP_SPLIT")) != 0;
    return on;
}
// the split's second half: 0 none, 1 handed to the worker (not started), 2 taken (by the worker or the main thread)
std::atomic<int> g_tail_state{0};
// ((2026-12-27) RAC1_WIIU_WORLD_BALANCE, default 1; 0: the worker's always, as before; 2: the main thread's always) who makes the job tail_post
// hands over, on a level's plain frames (mrp_world_wiiu_urgent). The worker is on the chain's reader's core and takes it from the reader, the
// main thread waits for the reader before the effects: where that wait is longer than the job (Gaspar's, Batalia's and Aridia's slowest frames
// stood 6 - 9 ms there) the main thread makes it, at the draws' join, and the reader ends that much sooner; back to the worker's when the main
// thread comes to the reader later than its end by more than the job. A move changes the difference by two jobs: no swinging between them
struct WorldBalance {
    double ahead = 0.0;  // how long the main thread waited for the reader (ms, over ~4 frames; negative: the reader's end was that long before)
    double job = 3.0;    // the job's length
    bool on_main = false;
    uint32_t frames[2] = {0, 0}, moves = 0;
};
WorldBalance g_balance;           // (the main thread's alone)
std::atomic<float> g_job_ms{3.0f};
bool world_on_main();
// ((2026-10-31) mrp_world_wiiu_side_post: a host job - the effects' prepare, wiiu_gfx.cpp - run by the worker once it is free, after the
// world's second half when that one is its; never waited for by the world's joins (w.busy is the world job's alone): 0 none, 1 posted (not
// started), 2 taken (by the worker or the main thread), 3 done)
std::atomic<int> g_side_state{0};
void (*g_side_fn)(void*) = nullptr;
void* g_side_arg = nullptr;
double g_side_fpscr = 0.0;
bool side_take() {
    int want = 1;
    return g_side_state.compare_exchange_strong(want, 2, std::memory_order_acq_rel);
}
void side_run() {
    ctl::mark(ctl::kSide0);
    ctl::g_side_core.store(ctl::core_id(), std::memory_order_relaxed);
    g_side_fn(g_side_arg);
    ctl::mark(ctl::kSide1);
}
bool tail_take() {
    int want = 1;
    if (!g_tail_state.compare_exchange_strong(want, 2, std::memory_order_acq_rel)) return false;
    g_job_t0 = now_ms();
    return true;
}

void tfrag_drain_draws(Frame& F, int slot, bool stop_when_chain_idle = false) {
    const size_t n = std::min(F.tf.draws.size(), F.tf_cpu.size());
    if (g_tfrag_next_di.load(std::memory_order_relaxed) >= n) return;
    const auto t0 = std::chrono::steady_clock::now();
    const EeFloatScope fenv;
    uint64_t adc_local = 0;
    for (;;) {
        if (stop_when_chain_idle && mrp_chain_is_idle()) break;
        const size_t di = g_tfrag_next_di.fetch_add(1, std::memory_order_relaxed);
        if (di >= n) break;
        adc_local += tfrag_draw_cpu_one(F.tf, F.tf_cpu, g_tlevel, g_tcols, F.tf_v, F.tf_idx, di, slot);
    }
    if (adc_local != 0) g_tfrag_adc_acc.fetch_add(adc_local, std::memory_order_relaxed);
    const auto ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    g_tfrag_ns_acc.fetch_add(ns, std::memory_order_relaxed);
}

void ensure_prep_worker_started(PrepWorker& w);

// ((2026-11-02) RAC1_WIIU_HEAD_CORE, default 2; -1: off) with the split (RAC1_WIIU_PREP_SPLIT) the first half run at once by a thread of
// its own on the game thread's core - idle until the game thread's next update starts, at the drawing -, above its priority, instead
// of by the main thread at the drawing's join: it reads only what the prepare copied (HeadIn, the pages), the main thread meanwhile
// prepares the mobys; then it hands the second half to the worker as the join did. The drawing's join waits for it.
// ((2026-11-04) RAC1_WIIU_HEAD_CORE=3, auto, the default since (=2 as before): two such threads, on core 2 (as =2) and on core 1 one below the main thread's priority -
// run in the main thread's waits, the game thread's core left to the game alone -, the first half posted to one or the other frame by
// frame: core 1 while the main thread waits for the game thread at its join (the game logic the frame's longest: Kerwan's ~14 ms
// steps), core 2 again once the game thread idles before the join for more than the first half's time (the drawing the longest))
struct HeadHelper {
    std::mutex m;
    std::condition_variable cv;
    PinnedThread th;
    bool job = false, done = true, quit = false;
    bool ee_only = false;  // ((2026-11-09) the job the EE reads alone: the first half the main thread's, RAC1_WIIU_HEAD_CORE=-1)
    ~HeadHelper() {
        {
            std::lock_guard<std::mutex> lk(m);
            quit = true;
        }
        cv.notify_all();
        if (th.joinable()) th.join();
    }
};
HeadHelper g_head[2];  // (0: RAC1_WIIU_HEAD_CORE's core; 1: auto's core 1)
bool g_head_posted = false;
int g_head_at = 0;  // (the helper posted)
std::atomic<double> g_head_last_ms{0.0};
double g_gt_wait_ema = 0.0, g_gt_idle_ema = 0.0;
uint32_t g_head_frames[2] = {0, 0};
// ((2026-12-26) with the mobys' draw list made at the drawing - RAC1_WIIU_MOBY_PREP_LATE, the default - the main thread is free where the
// drawing starts: -1, the first half its own and core 2 the game's update's as soon as the EE reads are done)
int head_core() {
    static const int core = [] {
        if (const char* e = std::getenv("RAC1_WIIU_HEAD_CORE"); e != nullptr) return std::atoi(e);
        const char* late = std::getenv("RAC1_WIIU_MOBY_PREP_LATE");
        return late == nullptr || std::atoi(late) != 0 ? -1 : 3;
    }();
    return core;
}
// (the first half, which waits for it, is then a job of its own after the chain's start: wiiu_prep_head)
bool sky_later_on() {
    static const bool on = std::getenv("RAC1_WIIU_SKY_LATER") == nullptr || std::atoi(std::getenv("RAC1_WIIU_SKY_LATER")) != 0;
    return on && prep_all_on() && g_wiiu_world_async && prep_on_main_on() && prep_split_on() && head_core() == -1;
}
// the second half handed to the worker (the first half done: by the main thread at the drawing's join, or by the head's thread)
void tail_post() {
    PrepWorker& w = g_prep;
    std::lock_guard<std::mutex> lk(w.m);
    ensure_prep_worker_started(w);
    w.fpscr = g_prep_on_main_fpscr;
    g_tail_state.store(1, std::memory_order_release);
    if (world_on_main()) return;  // (taken at the draws' join)
    w.tfrag_only = false;
    w.tail_only = true;
    w.busy = true;
    w.job = true;
    w.cv.notify_all();
}
// (RAC1_WIIU_EE_ON_HEAD's state: wiiu_ee_post below)
std::mutex g_ee_m;
std::condition_variable g_ee_cv;
bool g_ee_pending = false;   // (posted, not read yet)
bool g_ee_on_head = false;   // (the next head job reads first: set by the main thread before head_post, under its lock)
bool g_ee_sky_fresh = false;
void wiiu_ee_run();
void head_post(bool ee_only = false) {
    const bool autom = head_core() == 3 || ee_only;
    // ((2026-11-09) with the prepare's EE reads on the head - RAC1_WIIU_EE_ON_HEAD - core 2 kept: on core 1, below the main thread, the reads
    // waited for the mobys' prepare and the game's update started later - Kerwan 41.9 ms a frame, 39.1 on core 2)
    if (ee_only) {
        g_head_at = 0;  // (core 2's thread: the reads alone)
    } else if (autom && !g_ee_on_head) {  // (the choice: hysteresis on the game thread's wait / idle, smoothed over ~4 frames)
        const int was = g_head_at;
        if (g_head_at == 0 && g_gt_wait_ema > 2.0) g_head_at = 1;
        else if (g_head_at == 1 && g_gt_idle_ema > g_head_last_ms.load(std::memory_order_relaxed) + 2.0) g_head_at = 0;
        if (g_head_at != was) {  // (the other helper's job done first: never two first halves at once)
            HeadHelper& o = g_head[was];
            std::unique_lock<std::mutex> lk(o.m);
            o.cv.wait(lk, [&o] { return o.done; });
        }
    }
    if (!ee_only) ++g_head_frames[g_head_at];
    if (autom && !ee_only && (g_head_frames[0] + g_head_frames[1]) % 600 == 0)
        std::printf("[mrpw] the world's first half: core 2 %u frames, core 1 %u (the game thread's wait %.1f ms, idle %.1f, the half %.1f)\n", g_head_frames[0],
                    g_head_frames[1], g_gt_wait_ema, g_gt_idle_ema, g_head_last_ms.load(std::memory_order_relaxed));
    HeadHelper& h = g_head[g_head_at];
    if (ee_only) {  // (the job before done: its reads were waited for, its flag read)
        std::unique_lock<std::mutex> lk(h.m);
        h.cv.wait(lk, [&h] { return h.done; });
    }
    std::lock_guard<std::mutex> lk(h.m);
    if (!h.th.joinable()) {
        const char* ge = std::getenv("RAC1_WIIU_GAME_CORE");
        const int game = ge != nullptr ? std::atoi(ge) : 2;  // (the game's core: idle here, its update waits for the reads)
        int core = autom ? game : head_core(), prio = 16;
        if (g_head_at == 1) {
            core = static_cast<int>(OSGetCoreId());  // (the host's own)
            prio = std::min(31, OSGetThreadPriority(OSGetCurrentThread()) + 1);  // (below the main thread: in its waits)
        }
        h.th.start(core, prio, "MRP world head", [&h, prio] {
            std::printf("[mrpw] the world's first half on core %u, priority %d (RAC1_WIIU_HEAD_CORE %d)\n", OSGetCoreId(), prio, head_core());
            std::unique_lock<std::mutex> l(h.m);
            for (;;) {
                h.cv.wait(l, [&h] { return h.job || h.quit; });
                if (h.quit) return;
                h.job = false;
                const bool reads_only = h.ee_only;
                l.unlock();
                const auto t0 = std::chrono::steady_clock::now();
                __asm__ volatile("mtfsf 0xff, %0" : : "f"(g_prep_on_main_fpscr));
                wiiu_ee_run();  // ((2026-11-09) RAC1_WIIU_EE_ON_HEAD: the prepare's EE reads first, when posted with them)
                if (!reads_only && wiiu_prep_head()) tail_post();
                g_head_last_ms.store(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(), std::memory_order_relaxed);
                l.lock();
                h.done = true;
                h.cv.notify_all();
            }
        }, 512u * 1024u);
    }
    h.done = false;
    h.ee_only = ee_only;
    h.job = true;
    h.cv.notify_all();
}
void head_wait() {
    HeadHelper& h = g_head[g_head_at];
    std::unique_lock<std::mutex> lk(h.m);
    h.cv.wait(lk, [&h] { return h.done; });
}

// ((2026-11-09) RAC1_WIIU_EE_ON_HEAD, default 1) the prepare's EE reads (wiiu_prepare_reads: the inputs, the colours, the snapshots' pages,
// the constants, the sky's textures - ~2.6 ms on Kerwan) made by the head's thread on core 2 before the first half, instead of by the main
// thread before it posts the head: the main thread goes on to the chain's start and the mobys' prepare at once, the first half starts as
// soon. Nothing may write EE memory meanwhile: the game's update waits for them (mrp_world_wiiu_wait_ee, orig_main.cpp), as for the chain's
// copy. Only when the head's thread takes the first half on core 2 (RAC1_WIIU_HEAD_CORE 2, or auto while it picks core 2)
bool ee_on_head_ready() {
    static const bool on = std::getenv("RAC1_WIIU_EE_ON_HEAD") == nullptr || std::atoi(std::getenv("RAC1_WIIU_EE_ON_HEAD")) != 0;
    return on && prep_all_on() && g_wiiu_world_async && prep_on_main_on() && prep_split_on() && head_core() >= -1 && head_core() != 0 &&
           head_core() != 1 && (head_core() != 3 || g_head_at == 0);
}
void wiiu_ee_post(bool sky_fresh) {
    {
        std::lock_guard<std::mutex> lk(g_ee_m);
        g_ee_pending = true;
    }
    g_ee_sky_fresh = sky_fresh;
    g_ee_on_head = true;
    g_job_head = true;
    if (head_core() == -1) {  // ((2026-11-09) the reads on core 2's thread, the first half the main thread's at the drawing's start: core 2 the
                              // game's as soon as the reads are done)
        __asm__ volatile("mffs %0" : "=f"(g_prep_on_main_fpscr));
        g_prep_on_main_pending = true;
        head_post(true);
        return;
    }
    wiiu_prep_dispatch();  // (head_post: ee_on_head_ready's conditions are its own)
}
void wiiu_ee_run() {
    if (!g_ee_on_head) return;
    g_ee_on_head = false;
    const bool all = wiiu_prepare_reads(g_ee_sky_fresh);
    (void)all;  // (true: prep_all_on is one of ee_on_head_ready's conditions)
    {
        std::lock_guard<std::mutex> lk(g_ee_m);
        g_ee_pending = false;
    }
    g_ee_cv.notify_all();
}

void tfrag_kick_worker_if_needed() {
    if (!g_tfrag_pending) return;
    const size_t n = std::min(g_frame.tf.draws.size(), g_frame.tf_cpu.size());
    if (g_tfrag_next_di.load(std::memory_order_relaxed) >= n) return;
    PrepWorker& w = g_prep;
    std::lock_guard<std::mutex> lk(w.m);
    if (w.busy) return;
    ensure_prep_worker_started(w);
    w.fpscr = g_prep_on_main_fpscr;
    w.tfrag_only = true;
    w.busy = true;
    w.job = true;
    w.cv.notify_all();
}

void wiiu_prep_tail();

// ((2026-12-26) RAC1_NATIVE_GX2_CORE0, default 1) a frame the engine draws the world of (Frame::lean) has little of a second half: the first
// - what the engine's world sees, its instances, the sky's scene - is handed to the worker with it where the main thread would make it at the
// drawing's start (RAC1_WIIU_HEAD_CORE=-1), and is made on core 0 beside the main thread's mobys. 0: by the main thread there.
// ((2026-12-27) by the frame before's: this one's Frame::lean is said by the reads, which a drawing that starts at once does not find done)
bool g_tail_whole = false;  // (what tail_post hands over is both halves: set before it, by the main thread)
bool head_with_tail() {
#ifdef RAC1_HAS_NATIVE_WORLD
    static const bool on = std::getenv("RAC1_NATIVE_GX2_CORE0") == nullptr || std::atoi(std::getenv("RAC1_NATIVE_GX2_CORE0")) != 0;
    return on && g_lean_before;
#else
    return false;
#endif
}
void wiiu_prep_rest() {
    if (std::exchange(g_tail_whole, false) && !wiiu_prep_head()) return;
    wiiu_prep_tail();
}

// ((2026-12-27) RAC1_WIIU_PREP_TITLE_CORE, default 2; -1: the worker's own) the core of the boot's title, whose frames the game's thread does
// not run beside: core 2 idle for 80% of them while the preparation waited on core 0 behind the chain's reader (the Options' grid at 18.2 ms)
int title_core() {
    static const int core = std::getenv("RAC1_WIIU_PREP_TITLE_CORE") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_PREP_TITLE_CORE")) : 2;
    return core;
}
// (its priority: the chain's reader's, mrp_chain.cpp, and one over it for a frame late for its world. RAC1_WIIU_PREP_PRIO)
int prep_prio(bool urgent) {
    static const int prio = std::getenv("RAC1_WIIU_PREP_PRIO") != nullptr ? std::clamp(std::atoi(std::getenv("RAC1_WIIU_PREP_PRIO")), 4, 28) : 14;
    return urgent ? prio - 1 : prio;
}
void ensure_prep_worker_started(PrepWorker& w) {
    PinnedThread& th = w.on2 ? w.th2 : w.th;
    if (th.joinable()) return;
    const char* ce = std::getenv("RAC1_WIIU_PREP_CORE");
    const bool second = w.on2;
    const int core = second ? title_core() : ce != nullptr ? std::atoi(ce) : 0;
    th.start(core, prep_prio(false), second ? "MRP title prep worker" : "MRP world prep worker", [&w, core, second] {
        std::printf("[mrpw] the world's preparation worker%s on core %u (%d wanted)\n", second ? " of the title" : "", OSGetCoreId(), core);
        std::unique_lock<std::mutex> l(w.m);
        for (;;) {
            w.cv.wait(l, [&w, second] { return w.quit || (w.on2 == second && (w.job || g_side_state.load(std::memory_order_acquire) == 1)); });
            if (w.quit) return;
            if (!w.job) {  // ((2026-10-31) a side job alone: mrp_world_wiiu_side_post)
                if (side_take()) {
                    const double fp = g_side_fpscr;
                    l.unlock();
                    __asm__ volatile("mtfsf 0xff, %0" : : "f"(fp));
                    side_run();
                    l.lock();
                    g_side_state.store(3, std::memory_order_release);
                    w.cv.notify_all();
                }
                continue;
            }
            const bool tf_only = w.tfrag_only, tail_only = w.tail_only;
            w.job = false;
            w.tfrag_only = false;
            w.tail_only = false;
            __asm__ volatile("mtfsf 0xff, %0" : : "f"(w.fpscr));
            l.unlock();
            if (tf_only) {
                tfrag_drain_draws(g_frame, 0, false);
            } else if (tail_only) {  // (RAC1_WIIU_PREP_SPLIT: the second half once the chain's reader is done with core 0)
                ctl::mark(ctl::kPrepW0);
                if (!second && !g_prep_urgent.load(std::memory_order_acquire)) mrp_chain_wait_idle();
                ctl::mark(ctl::kPrepW1);
                if (tail_take()) wiiu_prep_rest();
            } else {
                if (!g_job_head || wiiu_prep_head()) wiiu_prep_tail();
            }
            l.lock();
            w.busy = false;
            w.cv.notify_all();
        }
    }, 512u * 1024u);
}

// orig: (host) the preparation's second half - nothing of it reads EE memory: the scene's triangles (build_triangles), tfrag's CPU
// route on its frozen inputs, the colours' changes taken (on the preparation's worker, or here with RAC1_WIIU_WORLD_ASYNC=0)
void wiiu_prep_tail() {
    Frame& F = g_frame;
    const double t0 = now_ms();
    ctl::mark(ctl::kTail0);
    ctl::g_tail_core.store(ctl::core_id(), std::memory_order_relaxed);
    build_triangles(F);
    const double t_built = now_ms();
    // the compute program's vertices / triangles made by the CPU route (tfrag_frame_cpu: on the game's thread for now; its inputs - the
    // frame, the level, the colours' mirror - stay as they are until the next prepare, its output is the frame's: a worker core can take
    // it), the colours' changes taken (no GPU copy of them here: the route reads the mirror)
    // ((2026-10-30) RAC1_WIIU_TFRAG_VS: the frame's tfrags made by the vertex shader - their block and corners here, no vertex -, when its
    // shaders can draw them and every draw's plan has its tables; else the CPU route as before)
    F.tvs = false;
    if (!F.tf.draws.empty() && tfrag_vs_wanted() && mrp_world_gx2_tfrag_vs_ready()) {
        const double tv0 = now_ms();
        if (tfrag_vs_frame(F)) {
            F.tf_v.clear();
            F.tf_idx.clear();
            F.tf_ms = now_ms() - tv0;
        }
    }
    if (g_tcols.all_dirty) {  // (the colours' changes kept for the vertex shader's texture until it takes them)
        g_tvs_cols_all = true;
        g_tvs_cols_dirty.clear();
    } else if (!g_tvs_cols_all) {
        g_tvs_cols_dirty.insert(g_tvs_cols_dirty.end(), g_tcols.dirty.begin(), g_tcols.dirty.end());
        if (g_tvs_cols_dirty.size() > 4096) {
            g_tvs_cols_all = true;
            g_tvs_cols_dirty.clear();
        }
    }
    if (F.tvs) {
    } else if (F.tf.draws.empty()) {
        F.tf_v.clear();
        F.tf_idx.clear();
    } else if (prep_on_main_on() && tfrag_parallel_on() && g_wiiu_world_async && !prep_split_on()) {
        F.tf_v.resize(F.tf.nverts);
        F.tf_idx.resize(F.tf.nidx);
        g_tfrag_next_di.store(0, std::memory_order_relaxed);
        g_tfrag_adc_acc.store(0, std::memory_order_relaxed);
        g_tfrag_ns_acc.store(0, std::memory_order_relaxed);
        g_tfrag_pending = true;
        // If mrp_chain is still running on Core 0, use Core 1's wait time before mrp_chain_join() to drain tfrag draws without contending on Core 0.
        if (!mrp_chain_is_idle()) {
            tfrag_drain_draws(F, 1, true);
        }
        // If mrp_chain is now idle and tfrag draws remain, wake PrepWorker on Core 0 immediately.
        if (mrp_chain_is_idle()) {
            tfrag_kick_worker_if_needed();
        }
    } else {
        tfrag_cpu_run(F);
    }
    g_tcols.dirty.clear();
    g_tcols.dirty_words.clear();
    g_tcols.all_dirty = false;
    for (int k = 0; k < 2; ++k) g_st.stat_draws[k] += F.scene.stat_draws[k];
    ++g_st.scene_frames;
    if (part_time_on()) {  // ((2026-10-30) RAC1_WIIU_PREP_TIME: the second half too - build_triangles, the tfrags' route on this thread)
        static double tri_ms = 0.0, tf_ms = 0.0;
        static int n = 0;
        tri_ms += t_built - t0;
        tf_ms += now_ms() - t_built;
        if (++n == 120) {
            std::printf("[mrpw] the prepare's second half, ms a call: the triangles (build_triangles) %.2f, the tfrags (%s, this thread's share) %.2f\n", tri_ms / 120,
                        F.tvs ? "the vertex shader's block" : "the CPU route", tf_ms / 120);
            const PktTime& T = g_pkt_time;
            std::printf("[mrpw] gpu_packet, ms a call: the instances' data %.2f (%.0f), the replays %.2f (%.0f), the full packets %.2f (%.0f)\n", T.inst / 120,
                        static_cast<double>(T.n_inst) / 120, T.replay / 120, static_cast<double>(T.n_replay) / 120, T.full / 120, static_cast<double>(T.n_full) / 120);
            g_pkt_time = PktTime{};
            n = 0;
            tri_ms = tf_ms = 0.0;
        }
    }
    const double t_end = now_ms();
    g_job_ms.store(static_cast<float>(t_end - g_job_t0), std::memory_order_relaxed);
    g_st.ms_build += t_end - t0 + g_ms_head;
    g_ms_head = 0.0;
    ++g_wiiu_serial;
    F.active = true;
    if (g_wiiu_tail_hook != nullptr && !F.lean) g_wiiu_tail_hook();
    ctl::mark(ctl::kPrep1);
}

// orig: (host)
void wiiu_prep_dispatch() {
    static const bool async_env = std::getenv("RAC1_WIIU_WORLD_ASYNC") == nullptr || std::atoi(std::getenv("RAC1_WIIU_WORLD_ASYNC")) != 0;
    static bool first = true;
    if (first) g_wiiu_world_async = async_env;
    first = false;
    if (!g_wiiu_world_async) {
        if (!g_job_head || wiiu_prep_head()) wiiu_prep_tail();
        return;
    }
    if (prep_on_main_on()) {
        // (run on Core 1 at the start of wiiu_gfx_frame before mrp_chain_join, so Core 1 builds the world in parallel with Core 0's
        // mrp_chain worker and Core 2's game_thread instead of queuing behind mrp_chain on Core 0)
        __asm__ volatile("mffs %0" : "=f"(g_prep_on_main_fpscr));
        if (prep_split_on() && g_job_head && head_core() >= 0) {  // (RAC1_WIIU_HEAD_CORE: the first half at once on its thread)
            g_head_posted = true;
            head_post();
            return;
        }
        g_prep_on_main_pending = true;
        return;
    }
    PrepWorker& w = g_prep;
    std::lock_guard<std::mutex> lk(w.m);
    ensure_prep_worker_started(w);
    __asm__ volatile("mffs %0" : "=f"(w.fpscr));
    w.tfrag_only = false;
    w.busy = true;
    w.job = true;
    w.cv.notify_all();
}
}  // namespace

void (*g_wiiu_tail_hook)() = nullptr;

// orig: (host) see mrp_world_backend.inc
void mrp_world_wiiu_tfrag_join(double* out_ms) {
    if (!g_tfrag_pending) {
        if (out_ms != nullptr) *out_ms = g_frame.tf_ms;
        return;
    }
    g_tfrag_pending = false;
    Frame& F = g_frame;
    double prev_fpscr = 0.0;
    __asm__ volatile("mffs %0" : "=f"(prev_fpscr));
    __asm__ volatile("mtfsf 0xff, %0" : : "f"(g_prep_on_main_fpscr));
    tfrag_drain_draws(F, 1, false);
    __asm__ volatile("mtfsf 0xff, %0" : : "f"(prev_fpscr));
    {
        PrepWorker& w = g_prep;
        std::unique_lock<std::mutex> lk(w.m);
        w.cv.wait(lk, [&w] { return !w.busy; });
    }
    const double ms = static_cast<double>(g_tfrag_ns_acc.load(std::memory_order_relaxed)) * 1e-6;
    F.tf_ms = ms;
    if (out_ms != nullptr) *out_ms = ms;
    ++g_st.tc_frames;
    g_st.tc_draws += F.tf.draws.size();
    g_st.tc_verts += F.tf.nverts;
    g_st.tc_tris += F.tf.nidx / 3;
    g_st.tc_ranges += F.tf_ranges.size();
    for (const Batch& b : F.batches) g_st.tc_batches += b.tfrag ? 1 : 0;
    g_st.tc_adc += g_tfrag_adc_acc.load(std::memory_order_relaxed);
    g_st.tc_ms += ms;
    g_st.tc_max = std::max(g_st.tc_max, ms);
}

// orig: (host) ((2026-10-31) RAC1_WIIU_FX_WORKER, wiiu_gfx.cpp; declared where used) the worker's side job: `fn(arg)` taken by the world's
// preparation worker (core 0) as soon as it is free - after the world's second half when that one is its - with the posting thread's
// float mode; mrp_world_wiiu_side_join before what it makes is read. One at a time (a second post joins the first)
void mrp_world_wiiu_side_join();
void mrp_world_wiiu_side_post(void (*fn)(void*), void* arg) {
    mrp_world_wiiu_side_join();
    PrepWorker& w = g_prep;
    std::lock_guard<std::mutex> lk(w.m);
    ensure_prep_worker_started(w);
    __asm__ volatile("mffs %0" : "=f"(g_side_fpscr));
    g_side_fn = fn;
    g_side_arg = arg;
    g_side_state.store(1, std::memory_order_release);
    w.cv.notify_all();
}
// orig: (host) the side job done: run here if the worker has not taken it, else waited for
void mrp_world_wiiu_side_join() {
    const int s = g_side_state.load(std::memory_order_acquire);
    if (s == 0) return;
    if (s == 1 && side_take()) {
        side_run();
        g_side_state.store(0, std::memory_order_release);
        return;
    }
    PrepWorker& w = g_prep;
    std::unique_lock<std::mutex> lk(w.m);
    w.cv.wait(lk, [] { return g_side_state.load(std::memory_order_acquire) == 3; });
    g_side_state.store(0, std::memory_order_release);
}

// orig: (host) (declared where used: orig_main.cpp) the frame is the boot's title's: its preparation on another core (title_core). Before the
// frame's prepare, the frame before's joined
void mrp_world_wiiu_title(bool on);
void mrp_world_wiiu_title(bool on) {
    PrepWorker& w = g_prep;
    on = on && title_core() >= 0;
    std::unique_lock<std::mutex> lk(w.m);
    if (w.on2 == on) return;
    w.cv.wait(lk, [&w] { return !w.busy; });
    w.on2 = on;
    if (g_side_state.load(std::memory_order_acquire) == 1) ensure_prep_worker_started(w);  // (posted, not taken: the other's now)
    w.cv.notify_all();
}

// orig: (host) see mrp_world_renderer.h
void mrp_world_wiiu_urgent(bool on) {
    if (on == g_prep_urgent.load(std::memory_order_relaxed)) return;
    g_prep_urgent.store(on, std::memory_order_release);
    g_prep.th.set_priority(prep_prio(on));
}

// orig: (host) see mrp_world_renderer.h
void mrp_world_wiiu_chain_joined() {
    const MrpChainFrame& f = mrp_chain_frame();
    g_regs_last_ok[g_wiiu_view.slot] = f.regs_at_ok;
    if (f.regs_at_ok) std::memcpy(g_regs_last[g_wiiu_view.slot], f.regs_at, sizeof g_regs_last[0]);
    tfrag_kick_worker_if_needed();
}

namespace {
bool world_on_main() {
    static const int mode = std::getenv("RAC1_WIIU_WORLD_BALANCE") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_WORLD_BALANCE")) : 1;
    if (mode == 0 || g_prep.on2 || !g_prep_urgent.load(std::memory_order_acquire)) return false;
    WorldBalance& b = g_balance;
    if (mode == 2) {
        b.on_main = true;
    } else if (!b.on_main && b.ahead > b.job + 0.5) {
        b.on_main = true, b.ahead -= 2.0 * b.job, ++b.moves;
    } else if (b.on_main && -b.ahead > b.job + 0.5) {
        b.on_main = false, b.ahead += 2.0 * b.job, ++b.moves;
    }
    if (++b.frames[b.on_main ? 1 : 0], (b.frames[0] + b.frames[1]) % 600 == 0)
        std::printf("[mrpw] the world's job: the worker's %u frames, the main thread's %u, %u moves (now %s; the wait for the chain's reader %.1f ms, the job %.1f)\n", b.frames[0],
                    b.frames[1], b.moves, b.on_main ? "the main thread's" : "the worker's", b.ahead, b.job);
    return b.on_main;
}
}  // namespace

// orig: (host) (declared where used: wiiu_gfx.cpp) a plain frame's wait for the chain's reader (WorldBalance::ahead)
void mrp_world_wiiu_balance(double ahead_ms);
void mrp_world_wiiu_balance(double ahead_ms) {
    WorldBalance& b = g_balance;
    b.ahead = 0.75 * b.ahead + 0.25 * std::clamp(ahead_ms, -20.0, 20.0);
    b.job = 0.75 * b.job + 0.25 * g_job_ms.load(std::memory_order_relaxed);
}

// orig: (host) see mrp_world_renderer.h
void mrp_moby_wiiu_game_timing(double wait_ms, double idle_ms);  // (RAC1_WIIU_POSE_HERE, mrp_moby_renderer.cpp)
void mrp_world_wiiu_game_timing(double wait_ms, double idle_ms) {
    mrp_moby_wiiu_game_timing(wait_ms, idle_ms);
    g_gt_wait_ema = 0.75 * g_gt_wait_ema + 0.25 * wait_ms;
    g_gt_idle_ema = 0.75 * g_gt_idle_ema + 0.25 * idle_ms;
#ifdef RAC1_HAS_NATIVE_WORLD
    native_world::g_hurried = g_gt_wait_ema > g_gt_idle_ema + 0.5;
#endif
}

// orig: (host) see mrp_world_renderer.h
void mrp_world_wiiu_join() {
    if (g_head_posted) {  // (RAC1_WIIU_HEAD_CORE: the first half done by its thread, the second handed to the worker, as below)
        g_head_posted = false;
        head_wait();
        return;
    }
    if (g_prep_on_main_pending) {
        g_prep_on_main_pending = false;
        double prev_fpscr = 0.0;
        __asm__ volatile("mffs %0" : "=f"(prev_fpscr));
        __asm__ volatile("mtfsf 0xff, %0" : : "f"(g_prep_on_main_fpscr));
        if (prep_split_on() && g_job_head) {  // (RAC1_WIIU_PREP_SPLIT: the first half here, the second to the worker)
            g_tail_whole = head_with_tail();
            const bool ok = g_tail_whole || wiiu_prep_head();
            __asm__ volatile("mtfsf 0xff, %0" : : "f"(prev_fpscr));
            if (!ok) return;
            tail_post();
            return;
        }
        if (!g_job_head || wiiu_prep_head()) wiiu_prep_tail();
        __asm__ volatile("mtfsf 0xff, %0" : : "f"(prev_fpscr));
        return;
    }
    if (g_tail_state.load(std::memory_order_acquire) == 1 && tail_take()) {  // (RAC1_WIIU_PREP_SPLIT: not started by the worker - run here)
        double prev_fpscr = 0.0;
        __asm__ volatile("mffs %0" : "=f"(prev_fpscr));
        __asm__ volatile("mtfsf 0xff, %0" : : "f"(g_prep_on_main_fpscr));
        wiiu_prep_rest();
        __asm__ volatile("mtfsf 0xff, %0" : : "f"(prev_fpscr));
    }
    if (g_tfrag_pending) return;
    PrepWorker& w = g_prep;
    std::unique_lock<std::mutex> lk(w.m);
    w.cv.wait(lk, [&w] { return !w.busy; });
}

// orig: (host) (declared where used: wiiu_gfx.cpp) the first half posted to another core's thread, its join not made yet
bool mrp_world_wiiu_head_posted();
bool mrp_world_wiiu_head_posted() { return g_head_posted; }

// orig: (host) see mrp_world_renderer.h
void mrp_world_wiiu_wait_ee() {
    std::unique_lock<std::mutex> lk(g_ee_m);
    g_ee_cv.wait(lk, [] { return !g_ee_pending; });
}
#endif
int g_last_vp[4] = {};  // (mrp_world_last_viewport)
// orig: (host) see mrp_world_renderer.h
bool mrp_world_last_viewport(int out[4]) {
    std::memcpy(out, g_last_vp, sizeof g_last_vp);
    return g_last_vp[2] > 0 && g_last_vp[3] > 0;
}

// orig: (host) see mrp_world_renderer.h
void mrp_world_extrap_apply() {
    Frame& F = g_frame;
    if (!F.active) return;
    static uint64_t base_serial = ~0ull;
    static std::vector<std::array<float, 16>> base;
    if (base_serial != F.build_serial) {  // (this build's own clips, kept before the first change)
        base_serial = F.build_serial;
        base.resize(F.insts.size());
        for (size_t i = 0; i < F.insts.size(); ++i) std::memcpy(base[i].data(), F.insts[i].clip, sizeof F.insts[i].clip);
    }
    // the ties' and shrubs' instances: their clip matrices (the build's view-projection times the instance's) moved to the view in
    // force, (vp now) (vp built)^-1; the rest of the world takes the view-projection at its draw (uVP)
    glm::mat4 built;
    std::memcpy(&built[0][0], F.in.vp, sizeof F.in.vp);
    float now_f[16];
    mrp_world_view_proj(now_f);
    glm::mat4 now;
    std::memcpy(&now[0][0], now_f, sizeof now_f);
    const bool same = std::memcmp(&now[0][0], &built[0][0], sizeof now_f) == 0;
    const glm::dmat4 d = same ? glm::dmat4(1.0) : glm::dmat4(now) * glm::inverse(glm::dmat4(built));
    for (size_t i = 0; i < F.insts.size() && i < base.size(); ++i) {
        if (same) {
            std::memcpy(F.insts[i].clip, base[i].data(), sizeof F.insts[i].clip);
            continue;
        }
        glm::mat4 c;
        std::memcpy(&c[0][0], base[i].data(), sizeof F.insts[i].clip);
        const glm::mat4 e = glm::mat4(d * glm::dmat4(c));
        std::memcpy(F.insts[i].clip, &e[0][0], sizeof F.insts[i].clip);
    }
    F.uploaded = false;  // (uploaded again at the next draw: Vulkan's frame rings are the frame's own)
}
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)

// orig: (host) see mrp_lighting.cpp (its declaration)
bool mrp_world_colours_kept() { return g_colours_kept; }

#endif
#if defined(RAC1_HAS_NATIVE_WORLD) && defined(__WIIU__)
// orig: (host) see mrp_world_renderer.h
uint32_t mrp_world_native_fog() {  // (as mrp_world_draw's fog_colour)
    if (g_frame.lean) return g_frame.env_fog;
    for (const Batch& b : g_frame.batches)
        if (!b.sky && (b.rk.fogcol >> 24 & 1) != 0) return b.rk.fogcol;
    return 0u;
}
#endif

// orig: (host) see mrp_world_renderer.h
void mrp_world_draw(int win_w, int win_h, const gs::Viewport* vp) {
    (void)win_w;
    (void)win_h;
    if (!g_frame.active) return;
    if (g_env_prof_finish && !vk::is_active()) glFinish();  // (the GPU work before it, e.g. the sky, not counted)
    const double t0 = now_ms();
    if (vp != nullptr) {
        if (vk::is_active()) vk::set_viewport(vp->x, vp->y, vp->w, vp->h);
        else glViewport(vp->x, vp->y, vp->w, vp->h);
        g_last_vp[0] = vp->x;
        g_last_vp[1] = vp->y;
        g_last_vp[2] = vp->w;
        g_last_vp[3] = vp->h;
    }
#ifdef RAC1_HAS_NATIVE_WORLD
    const auto fog_colour = [] {
        if (g_frame.lean) return g_frame.env_fog;
        for (const Batch& b : g_frame.batches)
            if (!b.sky && (b.rk.fogcol >> 24 & 1) != 0) {
                if ((b.rk.fogcol & 0xffffffu) != g_frame.env_fog && g_fog_differs++ == 0)
                    std::printf("[native world] the fog's colour: the world's %06x, the game's word %06x\n", b.rk.fogcol & 0xffffffu, g_frame.env_fog);
                return b.rk.fogcol;
            }
        return 0u;
    };
    if (native_world::captured() || native_world::drawing()) {
        native_world::Sun sun;
        const bool lit = mrp_lighting_native_sun(sun);
        native_world::set_sun(lit ? &sun : nullptr);
        static native_world::Shine glows[256];
        native_world::set_glows(lit && g_emis_frame && mrp_lighting_native_glows(glows) ? g_emis.slot : nullptr, glows);
    }
    if (native_world::captured() && vp != nullptr) {  // (RAC1_NATIVE_WORLD=check: pictures of their own, the frame as it would be)
        float m[16];
        mrp_world_view_proj(m);
        const uint32_t fog = fog_colour();
        gs::Viewport own = *vp;
        own.x = own.y = 0;
        native_world::check(vp->w, vp->h, m, fog, [&own] { draw_frame(&own, false); });
    }
    if (native_world::drawing()) native_world::keep_colours(g_colours_kept);
    if (native_world::drawing() && vp != nullptr && (!mrp_lighting_active() || native_world::lights() || g_frame.lean) && g_mrp_world_projection == 0 && native_world::ready()) {
        float m[16];
        mrp_world_view_proj(m);
        const bool sky = native_world::sky_ready();
        if (!sky) {
            g_reflect_sky_only = true;  // (the game's sky, then the engine's world over it)
            draw_frame(vp);
            g_reflect_sky_only = false;
        }
        if (!native_world::draw(vp->x, vp->y, vp->w, vp->h, m, fog_colour())) draw_frame(vp, sky);
        static const int colours_log = std::getenv("RAC1_NATIVE_COLOURS_LOG") != nullptr ? std::atoi(std::getenv("RAC1_NATIVE_COLOURS_LOG")) : 0;  // (testing: every so many frames)
        if (static int n = 0; colours_log > 0 && n++ % colours_log == 0)
            native_world::compare_colours([](uint32_t at, uint32_t count) -> const uint32_t* {
                for (const TfragEntryGpu& e : g_tlevel.entries)
                    if (e.ok && (e.colour_ee & ~3u) == at && e.colour_n >= count && e.colour_slot + count <= g_tcols.mirror.size()) return g_tcols.mirror.data() + e.colour_slot;
                for (const int64_t slot : {g_rcols.tie_slot(at), g_rcols.shrub_slot(at)})
                    if (slot >= 0 && static_cast<size_t>(slot) + count <= g_rcols.mirror.size()) return g_rcols.mirror.data() + slot;
                return nullptr;
            });
    } else
#endif
    draw_frame(vp);
    if (g_env_prof) {
        g_st.ms_submit += now_ms() - t0;
        if (g_env_prof_finish && !vk::is_active()) glFinish();
        g_st.ms_draw += now_ms() - t0;
        if (++g_st.prof_frames >= 120) {
            const double n = static_cast<double>(g_st.prof_frames);
            std::printf("[prof] mrp_world ms/frame: scene %.3f (from its start to its end on the host thread %.3f) triangles %.3f draw %.3f (its GL calls %.3f) | %zu packets, the CPU path's %zu vertices %zu triangles, the GPU path's "
                        "%zu instances %zu draw commands; %zu batches\n",
                        g_st.ms_scene / n, g_st.ms_wait / n, g_st.ms_build / n, g_st.ms_draw / n, g_st.ms_submit / n, g_frame.scene.packets.size(), g_frame.v.size(), g_frame.idx.size() / 3,
                        g_frame.insts.size(), g_frame.draws.size(), g_frame.batches.size());
            {  // the tfrag GPU path (last frame)
                size_t tb = 0;
                for (const Batch& b : g_frame.batches) tb += b.tfrag ? 1 : 0;
                std::printf("[prof] mrp_tfrag (last frame): %zu draws (%u host-made), %u vertices, %u triangle slots, %zu runs, %zu batches\n", g_frame.tf.draws.size(),
                            g_frame.scene.tfrag_host, g_frame.tf.nverts, g_frame.tf.nidx / 3, g_frame.tf.runs.size() / 4, tb);
            }
            std::printf("[prof] mrp_world scene (last frame) set-ups / draws ms: tfrag A %.3f / %.3f, tfrag B %.3f / %.3f, tie A %.3f / %.3f, tie B %.3f / %.3f, shrub A %.3f / %.3f, shrub B %.3f / %.3f\n",
                        g_frame.scene.ms_setup[0], g_frame.scene.ms_draw[0], g_frame.scene.ms_setup[1], g_frame.scene.ms_draw[1], g_frame.scene.ms_setup[2], g_frame.scene.ms_draw[2],
                        g_frame.scene.ms_setup[3], g_frame.scene.ms_draw[3], g_frame.scene.ms_setup[4], g_frame.scene.ms_draw[4], g_frame.scene.ms_setup[5], g_frame.scene.ms_draw[5]);
            std::printf("[prof] mrp_sky ms/frame: scene (its chain range: the GIF streams, the sprites' VU1 program) %.3f, its GPU draw %.3f | %u packets (%u VU1 kicks), %zu "
                        "register writes\n",
                        g_st.ms_sky_scene / n, g_st.ms_sky / n, g_frame.scene.sky_packets, g_frame.scene.sky_kicks, g_frame.scene.sky.size());
            g_st.ms_sky_scene = g_st.ms_sky = 0;
            g_st.ms_scene = g_st.ms_build = g_st.ms_draw = g_st.ms_submit = g_st.ms_wait = 0;
            g_st.prof_frames = 0;
        }
    }
    ++g_st.frames;
}

// orig: (host) see mrp_lighting.h
void mrp_world_draw_casters(const float* light_vp, int view) {
    if (!g_frame.active) return;
    draw_frame(nullptr, false, light_vp, view);
}

// orig: (host) see mrp_lighting.h
void mrp_world_draw_reflect(bool casters, bool with_sky, bool with_world, const float* cull_vp, float cut_z) {
    if (!g_frame.active || g_mrp_world_projection != 0) return;
    g_reflect_draw = true;
    g_reflect_casters = casters;
    g_reflect_sky_only = !with_world;
    g_reflect_cull = cull_vp != nullptr;
    if (g_reflect_cull) g_reflect_cull_vp = glm::make_mat4(cull_vp);
    g_reflect_cut_z = cut_z;
    draw_frame(nullptr, with_sky);
    g_reflect_draw = g_reflect_casters = g_reflect_sky_only = g_reflect_cull = false;
}

// orig: (host) see mrp_lighting.h
void mrp_world_reflect_counts(uint64_t out[2]) {
    out[0] = g_reflect_n[0];
    out[1] = g_reflect_n[1];
}

// orig: (host) see mrp_lighting.h
std::vector<EmitterClass> mrp_world_emitter_classes() { return g_emitter_classes; }
// orig: (host) see mrp_lighting.h
void mrp_world_emitters_rebuild() { g_emitters_level = -2; }

namespace {
// orig: (host) the distance from p to the triangle (a, b, c) (the closest point's, Ericson's regions)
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
// the level's tfrag triangles in world units with their texture (the near image's plan run on the CPU, as the automatic emitters'),
// made at the first pick of a level
struct TfragTris {
    int level = -2;
    std::vector<glm::vec3> v;  // 3 per triangle
    std::vector<int> tex;
};
TfragTris g_tf_tris;
void tfrag_tris_build() {
    const Level& L = g_level;
    g_tf_tris.level = L.id;
    g_tf_tris.v.clear();
    g_tf_tris.tex.clear();
    if (!g_tlevel.ok) return;
    float view[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    uint32_t consts[4 * 14] = {};
    const float one = 1.0f;
    uint32_t one_u;
    std::memcpy(&one_u, &one, 4);
    for (uint32_t c = 0; c < 14; ++c) consts[4 * c + 1] = one_u;
    consts[0] = one_u;
    std::vector<TfragCpuVertex> out;
    for (const TfragEntryGpu& e : g_tlevel.entries) {
        if (!e.ok) continue;
        const TfragPlan* p = e.plan(2, 0x00e, false);
        if (p == nullptr) p = e.plan(2, 0x010, false);
        if (p == nullptr) p = e.plan(2, 0x014, false);
        if (p == nullptr || !tfrag_exec_cpu(e, *p, 2, nullptr, view, consts, out)) continue;
        const std::vector<uint8_t>& img = e.image[2];
        std::vector<int> run_tex(p->runs.size(), -1);
        size_t run = 0;
        for (const TfragEvent& ev : p->events) {
            if (ev.kind != 0) continue;
            int cur = -1;
            for (uint32_t r = 0; r < 5; ++r) {
                const size_t o = 16u * (ev.at + r);
                if (o + 16 > img.size()) break;
#if defined(__WIIU__)
                const uint64_t data = img_r64(img.data() + o), reg = img_r64(img.data() + o + 8);
#else
                uint64_t data, reg;
                std::memcpy(&data, img.data() + o, 8);
                std::memcpy(&reg, img.data() + o + 8, 8);
#endif
                if ((reg & 0xff) == 0x08) cur = static_cast<int>(data >> 24);  // (CLAMP_1's MINV: the texture's index)
            }
            if (run < run_tex.size()) run_tex[run] = cur;
            ++run;
        }
        for (size_t j = 2; j < out.size() && j < p->verts.size(); ++j) {
            if (p->verts[j].pos < 2) continue;
            const int ti = p->verts[j].run < run_tex.size() ? run_tex[p->verts[j].run] : -1;
            if (ti < 0) continue;
            for (int k = 0; k < 3; ++k) {
                const TfragCpuVertex& v = out[j - 2 + static_cast<size_t>(k)];
                g_tf_tris.v.push_back(glm::vec3(v.hp[0], v.hp[1], v.hp[2]) / 1024.0f);
            }
            g_tf_tris.tex.push_back(ti);
        }
    }
}
// orig: (host) a tie / shrub instance's frame: world = pos + M x model point (the instance's rows x its scale / 1024)
struct InstFrame {
    glm::vec3 pos;
    glm::mat3 m;
    glm::vec4 sphere;
};
}  // namespace

// orig: (host) see mrp_lighting.h
int mrp_world_class_texture(int kind, int o_class, int tex, int* ntex) { return class_texture(g_level, kind, o_class, tex, ntex); }

// orig: (host) see mrp_lighting.h
SurfacePick mrp_world_surface_at(const float pp[3], float within) {
    SurfacePick r;
    const Level& L = g_level;
    if (!L.loaded || L.world == nullptr || !g_slevel.ok) return r;
    const glm::vec3 P(pp[0], pp[1], pp[2]);
    float best = std::max(within, 0.01f);  // (units: a triangle farther than this is not the one under the crosshair)
    auto consider = [&](int kind, int o_class, int tex, int texture, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
        const float d = point_triangle_dist(P, a, b, c);
        if (d >= best) return;
        best = d;
        r.kind = kind;
        r.o_class = o_class;
        r.tex = tex;
        r.texture = texture;
        r.dist = d;
        const glm::vec3 n = glm::cross(b - a, c - a);
        const float l = glm::length(n);
        if (l > 1e-12f)
            for (int k = 0; k < 3; ++k) r.normal[k] = n[k] / l;
    };
    std::unordered_map<const TiePacket*, const TieClass*> cls_of;
    for (const TieClass& c : L.world->ties)
        for (const TiePacket& p : c.packets) cls_of[&p] = &c;
    std::vector<InstFrame> near;
    for (const StaticTieClass& sc : g_slevel.ties) {
        if (sc.lod[0].empty() || sc.lod[0].front().tie == nullptr) continue;
        const auto ci = cls_of.find(sc.lod[0].front().tie);
        if (ci == cls_of.end()) continue;
        const TieClass& tc = *ci->second;
        near.clear();
        const uint32_t bounds = lwu(sc.rec + 0x28), n = lhu(sc.rec + 0x26);
        for (uint32_t i = 0; i < n; ++i) {
            InstFrame f;
            for (uint32_t l = 0; l < 4; ++l) f.sphere[static_cast<int>(l)] = lwc1(bounds + 0x20 * i + 4 * l);
            if (glm::length(P - glm::vec3(f.sphere)) > f.sphere.w + 1.0f + best) continue;
            const uint32_t data = lwu(bounds + 0x20 * i + 0x10);
            const float w = lwc1(data + 0x3c);
            f.pos = glm::vec3(lwc1(data + 0x30), lwc1(data + 0x34), lwc1(data + 0x38));
            for (uint32_t c = 0; c < 3; ++c)
                for (uint32_t l = 0; l < 3; ++l) f.m[static_cast<int>(c)][static_cast<int>(l)] = lwc1(data + 0x10 * c + 4 * l) * w / 1024.0f;
            near.push_back(f);
        }
        if (near.empty()) continue;
        for (const StaticPacket& sp : sc.lod[0]) {
            const auto ti = L.tpl.find(sp.tie);
            if (ti == L.tpl.end()) continue;
            const Tpl& t = ti->second;
            for (const TplRun& run : t.runs) {
                if (run.slot < 0 || static_cast<size_t>(run.slot) >= sp.tie->prims.size()) continue;
                const int prim = sp.tie->prims[static_cast<size_t>(run.slot)];
                if (prim < 0 || static_cast<size_t>(prim) >= tc.textures.size()) continue;
                for (uint32_t k = 0; k + 2 < run.count; k += 3) {
                    glm::vec3 v[3];
                    for (int j = 0; j < 3; ++j) {
                        const TVert& tv = L.tverts[t.first_vertex + L.tidx[t.first_index + run.first + k + static_cast<uint32_t>(j)]];
                        v[j] = glm::vec3(tv.pos[0], tv.pos[1], tv.pos[2]);
                    }
                    for (const InstFrame& f : near)
                        consider(1, tc.o_class, prim, tc.textures[static_cast<size_t>(prim)].texture, f.pos + f.m * v[0], f.pos + f.m * v[1], f.pos + f.m * v[2]);
                }
            }
        }
    }
    const uint32_t shrub_data = lwu(OV(0x0016049cu));
    for (size_t c = 0; c < g_slevel.shrubs.size() && c < L.world->shrubs.size(); ++c) {
        const StaticShrubClass& sc = g_slevel.shrubs[c];
        const ShrubClass& cls = L.world->shrubs[c];
        if (sc.packets.empty()) continue;
        near.clear();
        const uint32_t bounds = lwu(sc.rec + 0x18), n = lhu(sc.rec + 0x16);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t b = bounds + 0x20 * i;
            InstFrame f;
            for (uint32_t l = 0; l < 4; ++l) f.sphere[static_cast<int>(l)] = lwc1(b + 4 * l);
            if (glm::length(P - glm::vec3(f.sphere)) > f.sphere.w + 1.0f + best) continue;
            const uint32_t data = shrub_data + 0x40 * lhu(b + 0x18);
            const float w = lwc1(data + 0x3c);
            f.pos = glm::vec3(lwc1(data + 0x30), lwc1(data + 0x34), lwc1(data + 0x38));
            for (uint32_t cc = 0; cc < 3; ++cc)
                for (uint32_t l = 0; l < 3; ++l) f.m[static_cast<int>(cc)][static_cast<int>(l)] = lwc1(data + 0x10 * cc + 4 * l) * w / 1024.0f;
            near.push_back(f);
        }
        if (near.empty()) continue;
        for (const StaticPacket& sp : sc.packets) {
            if (sp.shrub == nullptr) continue;
            const auto ti = L.tpl.find(sp.shrub);
            if (ti == L.tpl.end()) continue;
            const Tpl& t = ti->second;
            for (const TplRun& run : t.runs) {
                if (run.slot < 0 || static_cast<size_t>(run.slot) >= sp.shrub->textures.size()) continue;
                const TexturePrim& tp = sp.shrub->textures[static_cast<size_t>(run.slot)];
                for (uint32_t k = 0; k + 2 < run.count; k += 3) {
                    glm::vec3 v[3];
                    for (int j = 0; j < 3; ++j) {
                        const TVert& tv = L.tverts[t.first_vertex + L.tidx[t.first_index + run.first + k + static_cast<uint32_t>(j)]];
                        v[j] = glm::vec3(tv.pos[0], tv.pos[1], tv.pos[2]);
                    }
                    for (const InstFrame& f : near)
                        consider(2, cls.o_class, tp.local_texture, tp.texture, f.pos + f.m * v[0], f.pos + f.m * v[1], f.pos + f.m * v[2]);
                }
            }
        }
    }
    if (g_tf_tris.level != L.id) tfrag_tris_build();
    for (size_t i = 0; i < g_tf_tris.tex.size(); ++i) {
        const glm::vec3* v = &g_tf_tris.v[3 * i];
        const glm::vec3 lo = glm::min(glm::min(v[0], v[1]), v[2]) - best, hi = glm::max(glm::max(v[0], v[1]), v[2]) + best;
        if (glm::any(glm::lessThan(P, lo)) || glm::any(glm::greaterThan(P, hi))) continue;
        consider(0, 0, g_tf_tris.tex[i], g_tf_tris.tex[i], v[0], v[1], v[2]);
    }
    if (r.kind >= 0) class_texture(L, r.kind, r.o_class, r.tex, &r.ntex);
    return r;
}

// orig: (host) testing (RAC1_LIGHTS_TRACE, the materials' survey): each tfrag / tie / shrub texture of the level with its mean colour
// and the classes that use it - lava, water, mud found by their colour, then looked at (docs/materials.md)
void mrp_world_texture_survey() {
    const Level& L = g_level;
    if (!L.loaded || L.world == nullptr) return;
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    std::map<int, std::string> users[3];
    for (const TieClass& tc : L.world->ties)
        for (size_t i = 0; i < tc.textures.size(); ++i)
            if (tc.textures[i].texture >= 0) users[1][tc.textures[i].texture] += " tie " + std::to_string(tc.o_class) + " tex " + std::to_string(i) + ";";
    for (const ShrubClass& sc : L.world->shrubs)
        for (const ShrubPacket& p : sc.packets)
            for (const TexturePrim& t : p.textures)
                if (t.texture >= 0 && users[2][t.texture].find(" shrub " + std::to_string(sc.o_class) + " ") == std::string::npos)
                    users[2][t.texture] += " shrub " + std::to_string(sc.o_class) + " tex " + std::to_string(t.local_texture) + ";";
    for (int table = 0; table < 3; ++table)
        for (size_t n = 0; n < L.tex[table].size(); ++n) {
            const mrp::Texture& tx = L.tex[table][n];
            if (tx.width == 0 || tx.mips.empty() || tx.mips[0].size() < static_cast<size_t>(tx.width) * tx.height) continue;
            double c[3] = {0, 0, 0};
            const size_t m = static_cast<size_t>(tx.width) * tx.height;
            for (size_t q = 0; q < m; ++q) {
                const uint32_t v = tx.palette[csm1(tx.mips[0][q])];
                for (int k = 0; k < 3; ++k) c[k] += (v >> (8 * k)) & 0xff;
            }
            const std::string u = table == 0 ? std::string(" tfrag 0 tex ") + std::to_string(n) : users[table][static_cast<int>(n)].substr(0, 160);
            std::printf("[lights] texture %s %zu (%dx%d): mean %.0f %.0f %.0f:%s\n", table == 0 ? "tfrag" : table == 1 ? "tie" : "shrub", n, tx.width, tx.height, c[0] / m, c[1] / m,
                        c[2] / m, u.c_str());
        }
}

// orig: (host) see mrp_lighting.h
std::vector<TextureEntry> mrp_world_texture_list(int thumb) {
    std::vector<TextureEntry> out;
    const Level& L = g_level;
    if (!L.loaded || L.world == nullptr) return out;
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    std::map<int, std::vector<std::pair<int, int>>> users[3];
    for (const TieClass& tc : L.world->ties)
        for (size_t i = 0; i < tc.textures.size(); ++i)
            if (tc.textures[i].texture >= 0) users[1][tc.textures[i].texture].push_back({tc.o_class, static_cast<int>(i)});
    for (const ShrubClass& sc : L.world->shrubs)
        for (const ShrubPacket& p : sc.packets)
            for (const TexturePrim& t : p.textures)
                if (t.texture >= 0) {
                    auto& u = users[2][t.texture];
                    const std::pair<int, int> e{sc.o_class, t.local_texture};
                    if (std::find(u.begin(), u.end(), e) == u.end()) u.push_back(e);
                }
    for (int table = 0; table < 3; ++table)
        for (size_t n = 0; n < L.tex[table].size(); ++n) {
            const mrp::Texture& tx = L.tex[table][n];
            if (tx.width == 0 || tx.mips.empty() || tx.mips[0].size() < static_cast<size_t>(tx.width) * tx.height) continue;
            TextureEntry e;
            e.kind = table;
            e.texture = static_cast<int>(n);
            e.w = static_cast<int>(tx.width);
            e.h = static_cast<int>(tx.height);
            if (table == 0) e.users.push_back({0, static_cast<int>(n)});  // (a tfrag texture: "tfrag 0 tex <n>")
            else if (const auto it = users[table].find(static_cast<int>(n)); it != users[table].end()) e.users = it->second;
            if (table != 0 && e.users.empty()) continue;  // (no class of the level uses it)
            e.thumb.resize(static_cast<size_t>(thumb) * thumb);
            for (int y = 0; y < thumb; ++y)
                for (int x = 0; x < thumb; ++x) {
                    const uint32_t sx = static_cast<uint32_t>(x) * tx.width / static_cast<uint32_t>(thumb), sy = static_cast<uint32_t>(y) * tx.height / static_cast<uint32_t>(thumb);
                    e.thumb[static_cast<size_t>(y) * thumb + x] = tx.palette[csm1(tx.mips[0][sy * tx.width + sx])] | 0xff000000u;
                }
            out.push_back(std::move(e));
        }
    return out;
}

// orig: (host) see mrp_lighting.h. The tfrags' triangles as the debug menu's crosshair finds them (their far image), the ties' and
// the shrubs' of every instance (their LOD 0): a surface's texture taken wherever the level uses it, as its emissive line's slot is
void mrp_world_surface_triangles(const std::vector<EmissiveSurface>& surfaces, std::vector<float>& out) {
    out.clear();
    const Level& L = g_level;
    if (!L.loaded || L.world == nullptr || !g_slevel.ok) return;
    std::vector<uint8_t> want[3];
    for (int k = 0; k < 3; ++k) want[k].assign(L.tex[k].size(), 0);
    bool any = false;
    for (const EmissiveSurface& e : surfaces) {
        if (e.kind < 0 || e.kind > 2) continue;
        const int t = class_texture(L, e.kind, e.o_class, e.tex, nullptr);
        if (t < 0 || static_cast<size_t>(t) >= want[e.kind].size()) continue;
        want[e.kind][static_cast<size_t>(t)] = 1;
        any = true;
    }
    if (!any) return;
    auto put = [&out](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
        for (const glm::vec3* v : {&a, &b, &c}) out.insert(out.end(), {v->x, v->y, v->z});
    };
    if (g_tf_tris.level != L.id) tfrag_tris_build();
    for (size_t i = 0; i < g_tf_tris.tex.size(); ++i) {
        const int t = g_tf_tris.tex[i];
        if (t >= 0 && static_cast<size_t>(t) < want[0].size() && want[0][static_cast<size_t>(t)] != 0) put(g_tf_tris.v[3 * i], g_tf_tris.v[3 * i + 1], g_tf_tris.v[3 * i + 2]);
    }
    std::unordered_map<const TiePacket*, const TieClass*> cls_of;
    for (const TieClass& c : L.world->ties)
        for (const TiePacket& p : c.packets) cls_of[&p] = &c;
    std::vector<InstFrame> inst;
    auto inst_frame = [](uint32_t data) {
        InstFrame f;
        const float w = lwc1(data + 0x3c);
        f.pos = glm::vec3(lwc1(data + 0x30), lwc1(data + 0x34), lwc1(data + 0x38));
        for (uint32_t c = 0; c < 3; ++c)
            for (uint32_t l = 0; l < 3; ++l) f.m[static_cast<int>(c)][static_cast<int>(l)] = lwc1(data + 0x10 * c + 4 * l) * w / 1024.0f;
        return f;
    };
    auto run_tris = [&](const Tpl& t, const TplRun& run) {
        for (uint32_t k = 0; k + 2 < run.count; k += 3) {
            glm::vec3 v[3];
            for (int j = 0; j < 3; ++j) {
                const TVert& tv = L.tverts[t.first_vertex + L.tidx[t.first_index + run.first + k + static_cast<uint32_t>(j)]];
                v[j] = glm::vec3(tv.pos[0], tv.pos[1], tv.pos[2]);
            }
            for (const InstFrame& f : inst) put(f.pos + f.m * v[0], f.pos + f.m * v[1], f.pos + f.m * v[2]);
        }
    };
    for (const StaticTieClass& sc : g_slevel.ties) {
        if (sc.lod[0].empty() || sc.lod[0].front().tie == nullptr) continue;
        const auto ci = cls_of.find(sc.lod[0].front().tie);
        if (ci == cls_of.end()) continue;
        const TieClass& tc = *ci->second;
        bool used = false;
        for (const TexturePrim& tp : tc.textures) used = used || (tp.texture >= 0 && static_cast<size_t>(tp.texture) < want[1].size() && want[1][static_cast<size_t>(tp.texture)] != 0);
        if (!used) continue;
        inst.clear();
        const uint32_t bounds = lwu(sc.rec + 0x28), n = lhu(sc.rec + 0x26);
        for (uint32_t i = 0; i < n; ++i) inst.push_back(inst_frame(lwu(bounds + 0x20 * i + 0x10)));
        for (const StaticPacket& sp : sc.lod[0]) {
            const auto ti = L.tpl.find(sp.tie);
            if (ti == L.tpl.end()) continue;
            for (const TplRun& run : ti->second.runs) {
                if (run.slot < 0 || static_cast<size_t>(run.slot) >= sp.tie->prims.size()) continue;
                const int prim = sp.tie->prims[static_cast<size_t>(run.slot)];
                if (prim < 0 || static_cast<size_t>(prim) >= tc.textures.size()) continue;
                const int t = tc.textures[static_cast<size_t>(prim)].texture;
                if (t >= 0 && static_cast<size_t>(t) < want[1].size() && want[1][static_cast<size_t>(t)] != 0) run_tris(ti->second, run);
            }
        }
    }
    const uint32_t shrub_data = lwu(OV(0x0016049cu));
    for (size_t c = 0; c < g_slevel.shrubs.size() && c < L.world->shrubs.size(); ++c) {
        const StaticShrubClass& sc = g_slevel.shrubs[c];
        bool used = false;
        for (const StaticPacket& sp : sc.packets)
            if (sp.shrub != nullptr)
                for (const TexturePrim& tp : sp.shrub->textures) used = used || (tp.texture >= 0 && static_cast<size_t>(tp.texture) < want[2].size() && want[2][static_cast<size_t>(tp.texture)] != 0);
        if (!used) continue;
        inst.clear();
        const uint32_t bounds = lwu(sc.rec + 0x18), n = lhu(sc.rec + 0x16);
        for (uint32_t i = 0; i < n; ++i) inst.push_back(inst_frame(shrub_data + 0x40 * lhu(bounds + 0x20 * i + 0x18)));
        for (const StaticPacket& sp : sc.packets) {
            if (sp.shrub == nullptr) continue;
            const auto ti = L.tpl.find(sp.shrub);
            if (ti == L.tpl.end()) continue;
            for (const TplRun& run : ti->second.runs) {
                if (run.slot < 0 || static_cast<size_t>(run.slot) >= sp.shrub->textures.size()) continue;
                const int t = sp.shrub->textures[static_cast<size_t>(run.slot)].texture;
                if (t >= 0 && static_cast<size_t>(t) < want[2].size() && want[2][static_cast<size_t>(t)] != 0) run_tris(ti->second, run);
            }
        }
    }
}

// orig: (host) see mrp_lighting.h
std::vector<EmissiveCandidate> mrp_world_emissive_candidates() {
    std::vector<EmissiveCandidate> out;
    const Level& L = g_level;
    if (!L.loaded || L.world == nullptr) return out;
    auto csm1 = [](uint32_t i) { return ((i & 0x08) != 0) != ((i & 0x10) != 0) ? i ^ 0x18u : i; };
    std::map<std::pair<int, int>, bool> seen;  // (kind, level texture)
    auto test = [&](int kind, int o_class, int tex, int texture) {
        const int table = kind == 1 ? 1 : 2;
        if (texture < 0 || static_cast<size_t>(texture) >= L.tex[table].size() || !seen.insert({{kind, texture}, true}).second) return;
        const mrp::Texture& tx = L.tex[table][static_cast<size_t>(texture)];
        if (tx.width == 0 || tx.mips.empty() || tx.mips[0].size() < static_cast<size_t>(tx.width) * tx.height) return;
        size_t glow = 0, white = 0, n = static_cast<size_t>(tx.width) * tx.height;
        for (size_t q = 0; q < n; ++q) {
            const uint32_t c = tx.palette[csm1(tx.mips[0][q])];
            if (emissive_rgba(c)) ++glow;
            const int r8 = static_cast<int>(c & 0xff), g8 = static_cast<int>((c >> 8) & 0xff), b8 = static_cast<int>((c >> 16) & 0xff);
            const int mx = std::max({r8, g8, b8}), mn = std::min({r8, g8, b8});
            if (mn >= 0xb0 && mx - mn <= mx / 6) ++white;  // (near white: RAC1_LIGHTS_WHITE's test)
        }
        EmissiveCandidate c{kind, o_class, tex, texture, static_cast<float>(glow) / n, static_cast<float>(white) / n};
        if ((c.glow >= 0.02f || c.white >= 0.02f) && c.glow + c.white <= 0.7f) out.push_back(c);
    };
    for (const TieClass& tc : L.world->ties)
        for (size_t i = 0; i < tc.textures.size(); ++i) test(1, tc.o_class, static_cast<int>(i), tc.textures[i].texture);
    for (const ShrubClass& sc : L.world->shrubs)
        for (const ShrubPacket& p : sc.packets)
            for (const TexturePrim& t : p.textures) test(2, sc.o_class, t.local_texture, t.texture);
    std::sort(out.begin(), out.end(), [](const EmissiveCandidate& a, const EmissiveCandidate& b) { return a.glow + a.white > b.glow + b.white; });
    if (out.size() > 80) out.resize(80);
    return out;
}

// orig: (host) see mrp_lighting.h
const std::vector<TieSpot>& mrp_world_tie_instances() {
    static std::vector<TieSpot> list;
    static int level = -2;
    static std::mutex m;
    std::lock_guard<std::mutex> lg(m);
    if (level == g_level.id && g_level.loaded) return list;
    list.clear();
    level = g_level.id;
    const Level& L = g_level;
    if (!L.loaded || L.world == nullptr || !g_slevel.ok) return list;
    std::unordered_map<const TiePacket*, const TieClass*> cls_of;
    for (const TieClass& c : L.world->ties)
        for (const TiePacket& p : c.packets) cls_of[&p] = &c;
    for (const StaticTieClass& sc : g_slevel.ties) {  // (as the automatic emitters' instances: the level's tables)
        if (sc.lod[0].empty() || sc.lod[0].front().tie == nullptr) continue;
        const auto ci = cls_of.find(sc.lod[0].front().tie);
        if (ci == cls_of.end()) continue;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};  // (the model's box: its LOD 0 vertices)
        for (const StaticPacket& sp : sc.lod[0]) {
            const auto ti = L.tpl.find(sp.tie);
            if (ti == L.tpl.end()) continue;
            const Tpl& t = ti->second;
            for (const TplRun& run : t.runs)
                for (uint32_t k = 0; k < run.count; ++k) {
                    const TVert& v = L.tverts[t.first_vertex + L.tidx[t.first_index + run.first + k]];
                    for (int l = 0; l < 3; ++l) {
                        lo[l] = std::min(lo[l], static_cast<float>(v.pos[l]) / 1024.0f);
                        hi[l] = std::max(hi[l], static_cast<float>(v.pos[l]) / 1024.0f);
                    }
                }
        }
        if ((lhu(sc.rec + 0x24) & 9) != 0) continue;
        const uint32_t bounds = lwu(sc.rec + 0x28), n = lhu(sc.rec + 0x26);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t data = lwu(bounds + 0x20 * i + 0x10);
            TieSpot t;
            t.o_class = ci->second->o_class;
            float pos[4];
            for (uint32_t l = 0; l < 4; ++l) pos[l] = lwc1(data + 0x30 + 4 * l);
            for (uint32_t l = 0; l < 3; ++l) t.pos[l] = pos[l];
            for (uint32_t r = 0; r < 3; ++r)  // (the rows scaled as the emitters' model / 1024: a world unit at scale 1)
                for (uint32_t l = 0; l < 3; ++l) t.rows[r][l] = lwc1(data + 0x10 * r + 4 * l) * pos[3];
            for (int l = 0; l < 3; ++l) {
                t.lo[l] = lo[l] <= hi[l] ? lo[l] : 0.0f;
                t.hi[l] = lo[l] <= hi[l] ? hi[l] : 0.0f;
            }
            const uint32_t b = bounds + 0x20 * i;
            for (uint32_t l = 0; l < 4; ++l) t.sphere[l] = lwc1(b + 4 * l);
            list.push_back(t);
        }
    }
    const uint32_t shrub_data = lwu(OV(0x0016049cu));
    for (size_t c = 0; c < g_slevel.shrubs.size() && c < L.world->shrubs.size(); ++c) {  // the shrubs: class c is the asset's class c
        const StaticShrubClass& sc = g_slevel.shrubs[c];
        if (sc.packets.empty()) continue;
        const uint32_t bounds = lwu(sc.rec + 0x18), n = lhu(sc.rec + 0x16);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t b = bounds + 0x20 * i;
            const uint32_t data = shrub_data + 0x40 * lhu(b + 0x18);
            TieSpot t;
            t.shrub = true;
            t.o_class = L.world->shrubs[c].o_class;
            float pos[4];
            for (uint32_t l = 0; l < 4; ++l) pos[l] = lwc1(data + 0x30 + 4 * l);
            for (uint32_t l = 0; l < 3; ++l) t.pos[l] = pos[l];
            for (uint32_t r = 0; r < 3; ++r)
                for (uint32_t l = 0; l < 3; ++l) t.rows[r][l] = lwc1(data + 0x10 * r + 4 * l) * pos[3];
            for (uint32_t l = 0; l < 4; ++l) t.sphere[l] = lwc1(b + 4 * l);
            list.push_back(t);
        }
    }
    return list;
}

// orig: (host) see mrp_lighting.h
bool mrp_world_casters_built() { return g_cast_cascades; }
// orig: (host) see mrp_lighting.h
const float* mrp_world_lamp_built(int j) { return g_cast_lamps[j]; }

// orig: (host) see mrp_lighting.h
int mrp_world_emitters_near(const float cam[3], float reach, int max, float* pos_r, float* col) {
    if (!g_level.loaded) return 0;
    static std::mutex build_m;  // (the scene's worker - the casters' slots - and the shadow pass both ask)
    std::lock_guard<std::mutex> lg(build_m);
    if (g_emitters_level != g_level.id) build_emitters();
    static std::vector<std::pair<float, size_t>> near;
    near.clear();
    for (size_t i = 0; i < g_emitters.size(); ++i) {
        const Emitter& e = g_emitters[i];
        const float dx = e.pos[0] - cam[0], dy = e.pos[1] - cam[1], dz = e.pos[2] - cam[2];
        const float d2 = dx * dx + dy * dy + dz * dz;
        const float lim = reach + e.r;
        if (d2 >= lim * lim) continue;
        const float d = std::sqrt(d2) - e.r;
        near.push_back({d, i});
    }
    std::sort(near.begin(), near.end());
    const int n = std::min(max, static_cast<int>(near.size()));
    // (faded in and out, never switched: by the distance to the reach, and to the first light left out when there are more than `max`)
    if (std::getenv("RAC1_LIGHTS_TRACE") != nullptr) {  // (testing: how many are near, how many the frame takes)
        static uint64_t calls = 0;
        if (calls++ % 60 == 0) std::printf("[lights] near the camera %zu, taken %d (max %d)\n", near.size(), n, max);
    }
    constexpr float kFade = 6.0f;
    const float cut = static_cast<int>(near.size()) > max ? near[static_cast<size_t>(max)].first : reach;
    for (int k = 0; k < n; ++k) {
        const float d = near[static_cast<size_t>(k)].first;
        const float f = std::clamp((reach - d) / kFade, 0.0f, 1.0f) * std::clamp((cut - d) / kFade, 0.0f, 1.0f);
        const Emitter& e = g_emitters[near[static_cast<size_t>(k)].second];
        for (int l = 0; l < 3; ++l) {
            pos_r[4 * k + l] = e.pos[l];
            col[4 * k + l] = e.col[l] * f;
        }
        pos_r[4 * k + 3] = e.r;
        col[4 * k + 3] = -1.0f;
    }
    if (std::getenv("RAC1_LIGHTS_JUMPS") != nullptr) {  // (testing: a light whose weight jumps between two calls)
        static std::map<size_t, float> prev;
        std::map<size_t, float> now;
        for (int k = 0; k < n; ++k) {
            const float d = near[static_cast<size_t>(k)].first;
            now[near[static_cast<size_t>(k)].second] = std::clamp((reach - d) / kFade, 0.0f, 1.0f) * std::clamp((cut - d) / kFade, 0.0f, 1.0f);
        }
        int jumps = 0;
        for (const auto& [i, f] : now) {
            const auto it = prev.find(i);
            if (std::fabs(f - (it == prev.end() ? 0.0f : it->second)) > 0.2f) ++jumps;
        }
        for (const auto& [i, f] : prev)
            if (now.count(i) == 0 && f > 0.2f) ++jumps;
        static uint64_t calls = 0;
        if (jumps != 0 && calls > 2) std::printf("[lights] call %llu: %d jumps (%zu near, %d taken, max %d)\n", static_cast<unsigned long long>(calls), jumps, near.size(), n, max);
        ++calls;
        prev = now;
    }
    return n;
}

// orig: (host) see mrp_world_renderer.h
std::vector<std::pair<uint32_t, uint32_t>> mrp_world_skip_ranges() {
    if (!g_frame.skips_ready || g_env_check || g_env_diff) return {};
    return g_frame.skips;
}

// orig: (host) see mrp_world_renderer.h
bool mrp_world_program_start(uint64_t hash, uint32_t start) {
    const int p = program_index(hash);
    if (p >= 0 && g_env_check) scene_check_start(static_cast<Program>(p), start);
    return p >= 0;
}

// orig: (host) see mrp_world_renderer.h
void mrp_world_program_kick(const uint8_t* data, uint32_t qwc) {
    if (g_env_check) scene_check_kick(data, qwc);
}

// orig: (host) see mrp_world_renderer.h
void mrp_world_after_chain(int win_w, int win_h, const gs::Viewport* vp, const gs::Gs& gs, float fb_w, float fb_h, uint64_t frame, const gs::DepthMap* depth) {
    if (!g_frame.active) return;
    if (g_env_check) scene_check_frame(g_frame.scene, g_check);
    if (!g_env_diff || vk::is_active()) return;
    const int vw = vp != nullptr ? vp->w : win_w, vh = vp != nullptr ? vp->h : win_h;
    if (vw <= 0 || vh <= 0) return;
    static GLuint fbo[2] = {}, tex[2] = {}, rbo[2] = {};
    static int fw = 0, fh = 0;
    if (fbo[0] == 0 || fw != vw || fh != vh) {
        for (int i = 0; i < 2; ++i) {
            if (fbo[i] == 0) {
                glGenFramebuffers(1, &fbo[i]);
                glGenTextures(1, &tex[i]);
                rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &tex[i], "MRP world: check targets (testing)");
                glGenRenderbuffers(1, &rbo[i]);
                rac1::prof::gl_track_n(rac1::prof::kGlRenderbuffer, 1, &rbo[i], "MRP world: check targets (testing)");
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
        if (i == 0) gs::draw(gs, vw, vh, fb_w, fb_h, depth, &lv, 1);  // the faithful world's primitives (marked: mrp_world_testing)
        else draw_frame(&lv, false);  // (the world alone: the faithful side's marked primitives are the world programs')
    }
    std::vector<uint8_t> a(static_cast<size_t>(vw) * vh * 4), b(a.size());
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[0]);
    glReadPixels(0, 0, vw, vh, GL_RGBA, GL_UNSIGNED_BYTE, a.data());
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[1]);
    glReadPixels(0, 0, vw, vh, GL_RGBA, GL_UNSIGNED_BYTE, b.data());
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prev_fbo));
    glViewport(vp != nullptr ? vp->x : 0, vp != nullptr ? vp->y : 0, vw, vh);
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
    std::printf("[mrpw-diff] frame %llu (%s projection): faithful %llu px, mrp %llu px, both %llu (colour diff > 8: %llu, mean abs %.2f), only faithful %llu, only mrp %llu\n",
                static_cast<unsigned long long>(frame), g_mrp_world_projection != 0 ? "VU" : "world", static_cast<unsigned long long>(na), static_cast<unsigned long long>(nb),
                static_cast<unsigned long long>(both), static_cast<unsigned long long>(d8), both > 0 ? static_cast<double>(sum) / (3.0 * static_cast<double>(both)) : 0.0,
                static_cast<unsigned long long>(oa), static_cast<unsigned long long>(ob));
    if (const char* shots = std::getenv("RAC1_WORLD_MRP_DIFF_SHOTS")) {  // the two images and their difference at the frames listed
        for (const char* q = shots; *q != 0;) {
            char* e;
            const unsigned long fr = std::strtoul(q, &e, 10);
            if (e == q) break;
            if (fr == frame) {
                for (int i = 0; i < 3; ++i) {
                    char fn[64];
                    std::snprintf(fn, sizeof fn, "mrpw_diff_%lu_%s.ppm", fr, i == 0 ? "faithful" : i == 1 ? "mrp" : "delta");
                    if (FILE* fp = std::fopen(fn, "wb")) {
                        std::fprintf(fp, "P6\n%d %d\n255\n", vw, vh);
                        for (int y = vh - 1; y >= 0; --y)
                            for (int x = 0; x < vw; ++x) {
                                const size_t o = (static_cast<size_t>(y) * vw + x) * 4;
                                uint8_t px[3];
                                for (int c = 0; c < 3; ++c)
                                    px[c] = i == 0 ? a[o + c] : i == 1 ? b[o + c] : static_cast<uint8_t>(std::min(255, 4 * std::abs(static_cast<int>(a[o + c]) - static_cast<int>(b[o + c]))));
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

// orig: (host) see mrp_world_renderer.h
void mrp_world_report() {
    if (!g_world_mrp) return;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
    if (g_lean_frames != 0)
        std::printf("[native world] the game's scene not built in %llu frames (asked for all the same %llu times); the fog's colour not the game's word in %llu others\n",
                    static_cast<unsigned long long>(g_lean_frames), static_cast<unsigned long long>(g_lean_missed), static_cast<unsigned long long>(g_fog_differs));
    if (g_no_passes_frames != 0)
        std::printf("[native world] the game's world passes not run in %llu frames (%llu of them not the engine's)\n", static_cast<unsigned long long>(g_no_passes_frames), static_cast<unsigned long long>(g_no_passes_bad));
#endif
    {  // (the GS memory model's upload memo, RAC1_PERF_UPLOAD_MEMO: runtime/gs/gs_memory.h)
        const gs::LocalMemory::UploadMemoStats u = gs::local_memory().upload_memo_stats();
        if (u.skipped + u.written != 0)
            std::printf("[perf] upload memo (RAC1_PERF_UPLOAD_MEMO): upload pieces skipped %llu (%.1f MB), written %llu (%.1f MB)\n", static_cast<unsigned long long>(u.skipped),
                        static_cast<double>(u.skipped_bytes) / 1048576.0, static_cast<unsigned long long>(u.written), static_cast<double>(u.written_bytes) / 1048576.0);
        if (gs::local_memory().upload_memo_check().compared != 0) gs::local_memory().upload_memo_check().report("upload memo", "skipped pieces");
    }
    if (pkt_memo_mode() != 0)
        std::printf("[perf] packet memo (RAC1_PERF_PKT_MEMO=%d): %llu GPU path packets, %llu replayed from the packet before; %llu checked against the full replay, %llu differing\n",
                    pkt_memo_mode(), static_cast<unsigned long long>(g_memo_packets), static_cast<unsigned long long>(g_memo_hits), static_cast<unsigned long long>(g_memo_checked),
                    static_cast<unsigned long long>(g_memo_bad));
    if (perf_opaque() != 0) {
        const auto& c = g_opq_chk.built;
        std::printf("[perf] opaque draws (RAC1_PERF_OPAQUE=%d): draw commands without the test %llu, with it but opaque %llu, may fail %llu; indices %llu / %llu / %llu\n",
                    perf_opaque(), static_cast<unsigned long long>(c[0][0]), static_cast<unsigned long long>(c[0][1]), static_cast<unsigned long long>(c[0][2]),
                    static_cast<unsigned long long>(c[1][0]), static_cast<unsigned long long>(c[1][1]), static_cast<unsigned long long>(c[1][2]));
        for (int l = 0; l < 32; ++l) {  // (the GPU path's draw commands by level: how many still take the second pass)
            const uint64_t* v = g_opq_by_level[l];
            const uint64_t all = v[0] + v[1] + v[2];
            if (all != 0)
                std::printf("[perf] opaque draws, level %d: draw commands without the test %llu, with it but opaque %llu, may fail %llu (%.0f %% in the second pass)\n", l,
                            static_cast<unsigned long long>(v[0]), static_cast<unsigned long long>(v[1]), static_cast<unsigned long long>(v[2]),
                            100.0 * static_cast<double>(v[2]) / static_cast<double>(all));
        }
        if (perf_opaque() == 2)
            std::printf("[perf] opaque check: %llu runs (%llu draw commands / indices) drawn again, %llu with pixels failing the alpha test (%llu pixels)\n",
                        static_cast<unsigned long long>(g_opq_chk.runs), static_cast<unsigned long long>(g_opq_chk.units), static_cast<unsigned long long>(g_opq_chk.bad_runs),
                        static_cast<unsigned long long>(g_opq_chk.pixels));
    }
    if (g_rcol_keep.uploads != 0)
        std::printf("[perf] resident colours kept (RAC1_PERF_RCOL_KEEP): %llu uploads, %llu of the whole table; check: %llu compared with the mirror, %llu differing\n",
                    static_cast<unsigned long long>(g_rcol_keep.uploads), static_cast<unsigned long long>(g_rcol_keep.whole),
                    static_cast<unsigned long long>(g_rcol_keep.checked), static_cast<unsigned long long>(g_rcol_keep.differing));
    if (scene_capture_misses() != 0) std::printf("[mrpw] WARNING: %llu scene reads not captured\n", static_cast<unsigned long long>(scene_capture_misses()));
    if (direct_world_mode() != 0) {  // (RAC1_PERF_DIRECT_WORLD: mrp_world_scene.h)
        const DirectStats& d = direct_world_stats();
        std::printf("[perf] direct world (RAC1_PERF_DIRECT_WORLD=%d): %llu scenes made without the world's walk, %llu scans failed (walked); scanned %llu tags, %llu VIF codes, "
                    "%llu constants UNPACKs, %llu set-up starts; %.3f ms a scan\n",
                    direct_world_mode(), static_cast<unsigned long long>(d.frames), static_cast<unsigned long long>(d.fallback), static_cast<unsigned long long>(d.tags),
                    static_cast<unsigned long long>(d.codes), static_cast<unsigned long long>(d.unpacks), static_cast<unsigned long long>(d.starts),
                    d.scans != 0 ? d.ms / static_cast<double>(d.scans) : 0.0);
        std::printf("[perf] direct world: its scenes by level:");
        for (int l = 0; l < 32; ++l)
            if (g_direct_by_level[l] != 0) std::printf(" %d: %llu", l, static_cast<unsigned long long>(g_direct_by_level[l]));
        std::printf("\n");
        if (direct_world_compare()) {
            std::printf("[perf] direct world check: %llu packets, %llu register writes compared\n", static_cast<unsigned long long>(d.packets), static_cast<unsigned long long>(d.regs));
            d.check.report("direct world", "frames");
        }
    }
    if (chained_world_mode() != 0) {
        const ChainedStats& c = chained_world_stats();
        std::printf("[perf] chained world (RAC1_PERF_WORLD_CHAINED=%d): %llu scenes with a pass made from its notes, %llu tfrag draws, %llu tie draws and %llu shrub "
                    "instances; passes walked whole: %llu tfrag, %llu tie, %llu shrub; scenes made again by the walk: %llu\n",
                    chained_world_mode(), static_cast<unsigned long long>(c.scenes), static_cast<unsigned long long>(c.tfrags), static_cast<unsigned long long>(c.ties),
                    static_cast<unsigned long long>(c.shrubs), static_cast<unsigned long long>(c.walked[0]), static_cast<unsigned long long>(c.walked[1]),
                    static_cast<unsigned long long>(c.walked[2]), static_cast<unsigned long long>(c.again));
        if (c.scanned != 0 || c.scan_failed != 0)
            std::printf("[perf] chained world scan (RAC1_PERF_WORLD_SCAN): %llu scenes made from a scan of the world's ranges, %llu scans stopped (the ranges copied "
                        "and walked), %llu scenes lost; %.3f ms a scan\n",
                        static_cast<unsigned long long>(c.scanned), static_cast<unsigned long long>(c.scan_failed), static_cast<unsigned long long>(c.lost),
                        c.scanned != 0 ? c.scan_ms / static_cast<double>(c.scanned) : 0.0);
        if (chained_world_mode() == 2) {
            std::printf("[perf] chained world check: %llu packets, %llu register writes compared\n", static_cast<unsigned long long>(c.packets), static_cast<unsigned long long>(c.regs));
            c.check.report("chained world", "frames");
            if (c.memory.compared != 0) c.memory.report("chained world: the VU1 memory the shrubs' vertices can read,", "frames");
        }
    }
    static const char* names[6] = {"tfrag A", "tfrag B", "tie A", "tie B", "shrub A", "shrub B"};
    std::printf("[mrpw] %llu frames drawn, %llu scenes: packets %llu, vertices %llu, triangles %llu (ADC %llu, tie B flagged dropped %llu), batches %llu; set-up starts %llu, unknown programs %llu\n",
                static_cast<unsigned long long>(g_st.frames), static_cast<unsigned long long>(g_st.scene_frames), static_cast<unsigned long long>(g_st.packets),
                static_cast<unsigned long long>(g_st.vertices), static_cast<unsigned long long>(g_st.triangles), static_cast<unsigned long long>(g_st.adc),
                static_cast<unsigned long long>(g_st.clip_dropped), static_cast<unsigned long long>(g_st.batches), static_cast<unsigned long long>(g_st.setups),
                static_cast<unsigned long long>(g_st.unknown_program));
    std::printf("[mrpw] static colours: GPU path instances resident %llu, copied %llu; verified %llu, differing %llu; mirror updates %llu, instances changed %llu, words uploaded %llu\n",
                static_cast<unsigned long long>(g_st.col_resident), static_cast<unsigned long long>(g_st.col_copied), static_cast<unsigned long long>(g_st.col_verified),
                static_cast<unsigned long long>(g_st.col_bad), static_cast<unsigned long long>(g_rcols.updates), static_cast<unsigned long long>(g_rcols.instances_changed),
                static_cast<unsigned long long>(g_rcols.words_uploaded));
    std::printf("[mrpw] static ties / shrubs: host draws %llu / %llu, shrub far variants' quads %llu\n", static_cast<unsigned long long>(g_st.stat_draws[0]),
                static_cast<unsigned long long>(g_st.stat_draws[1]), static_cast<unsigned long long>(g_st.stat_variants));
#if defined(__WIIU__)
    if (pkt_memo_mode() != 0)
        std::printf("[mrpw] packet memo (RAC1_MRPW_PKT_MEMO=%d): %llu GPU path packets, %llu replayed from the packet before; %llu checked against the full replay, %llu differing\n",
                    pkt_memo_mode(), static_cast<unsigned long long>(g_memo_packets), static_cast<unsigned long long>(g_memo_hits), static_cast<unsigned long long>(g_memo_checked),
                    static_cast<unsigned long long>(g_memo_bad));
#endif
    if (g_static_check) {
        for (int k = 0; k < 2; ++k)
            std::printf("[mrpw] static check %s: walker draws %llu, found %llu, missing %llu, host extra %llu\n", k == 0 ? "ties" : "shrubs", static_cast<unsigned long long>(g_st.chk_walker[k]),
                        static_cast<unsigned long long>(g_st.chk_found[k]), static_cast<unsigned long long>(g_st.chk_missing[k]), static_cast<unsigned long long>(g_st.chk_extra[k]));
        std::printf("[mrpw] static check values: morph %llu, F %llu, alpha %llu differ; rows beyond 1e-4 relative %llu (worst %.3g)\n", static_cast<unsigned long long>(g_st.chk_morph_bad),
                    static_cast<unsigned long long>(g_st.chk_fog_bad), static_cast<unsigned long long>(g_st.chk_alpha_bad), static_cast<unsigned long long>(g_st.chk_rows_bad), g_st.chk_rows_maxrel);
        std::printf("[mrpw] static check far variants: %llu frames, %llu quads, streams differing %llu\n", static_cast<unsigned long long>(g_st.chk_gif_frames),
                    static_cast<unsigned long long>(g_st.chk_gif_quads), static_cast<unsigned long long>(g_st.chk_gif_bad));
        for (const std::string& n : g_st.chk_notes) std::printf("[mrpw] static check: %s\n", n.c_str());
    }
    std::printf("[mrpw] tfrag: GPU path draws %llu (host-made %llu), CPU reference draws %llu; colours: mirror updates %llu, entries changed %llu, words uploaded %llu\n",
                static_cast<unsigned long long>(g_st.tfrag_gpu_draws), static_cast<unsigned long long>(g_st.tfrag_host), static_cast<unsigned long long>(g_st.tfrag_cpu_draws),
                static_cast<unsigned long long>(g_tcols.updates), static_cast<unsigned long long>(g_tcols.entries_changed), static_cast<unsigned long long>(g_tcols.words_uploaded));
    if (g_st.tfrag_checked != 0)
        std::printf("[mrpw] tfrag selfcheck: %llu vertices compared with the reference on VU1 memory, %llu differ\n", static_cast<unsigned long long>(g_st.tfrag_checked),
                    static_cast<unsigned long long>(g_st.tfrag_bad));
    if (g_st.tv_frames != 0)
        std::printf("[mrpw] tfrag verify (GPU against the CPU reference): %llu frames, %llu vertices (%llu differ: world %llu, STQ %llu, Q %llu, RGBA %llu, F %llu), %llu triangles (%llu "
                    "draws' lists differ, %llu closing vertices' state differ)\n",
                    static_cast<unsigned long long>(g_st.tv_frames), static_cast<unsigned long long>(g_st.tv_verts), static_cast<unsigned long long>(g_st.tv_vbad),
                    static_cast<unsigned long long>(g_st.tv_field[0]), static_cast<unsigned long long>(g_st.tv_field[1]), static_cast<unsigned long long>(g_st.tv_field[2]),
                    static_cast<unsigned long long>(g_st.tv_field[3]), static_cast<unsigned long long>(g_st.tv_field[4]), static_cast<unsigned long long>(g_st.tv_tris),
                    static_cast<unsigned long long>(g_st.tv_tbad), static_cast<unsigned long long>(g_st.tv_field[5]));
#if defined(__WIIU__)
    if (g_st.tc_frames != 0)
        std::printf("[mrpw] tfrag CPU route: %llu frames, a frame %.1f draws, %.0f vertices, %.0f triangles (%.0f degenerate: ADC), %.1f batches in %.1f runs of one "
                    "texture unit, %.3f ms (the most %.3f ms)\n",
                    static_cast<unsigned long long>(g_st.tc_frames), static_cast<double>(g_st.tc_draws) / static_cast<double>(g_st.tc_frames),
                    static_cast<double>(g_st.tc_verts) / static_cast<double>(g_st.tc_frames), static_cast<double>(g_st.tc_tris) / static_cast<double>(g_st.tc_frames),
                    static_cast<double>(g_st.tc_adc) / static_cast<double>(g_st.tc_frames), static_cast<double>(g_st.tc_batches) / static_cast<double>(g_st.tc_frames),
                    static_cast<double>(g_st.tc_ranges) / static_cast<double>(g_st.tc_frames), g_st.tc_ms / static_cast<double>(g_st.tc_frames), g_st.tc_max);
    if (g_st.tcmp_frames != 0)
        std::printf("[mrpw] tfrag CPU route against the compute program: %llu frames, %llu vertices (%llu differ), %llu indices (%llu differ)\n",
                    static_cast<unsigned long long>(g_st.tcmp_frames), static_cast<unsigned long long>(g_st.tcmp_verts), static_cast<unsigned long long>(g_st.tcmp_vbad),
                    static_cast<unsigned long long>(g_st.tcmp_idx), static_cast<unsigned long long>(g_st.tcmp_ibad));
#endif
    if (g_st.tchk_walker + g_st.tchk_extra != 0)
        std::printf("[mrpw] tfrag check (host decisions against the walker's): walker draws %llu, found %llu (code differing %llu), missing %llu, host extra %llu\n",
                    static_cast<unsigned long long>(g_st.tchk_walker), static_cast<unsigned long long>(g_st.tchk_found), static_cast<unsigned long long>(g_st.tchk_code),
                    static_cast<unsigned long long>(g_st.tchk_missing), static_cast<unsigned long long>(g_st.tchk_extra));
    std::printf("[mrpw] draws:");
    for (int i = 0; i < 6; ++i) std::printf(" %s %llu (%llu not in the assets);", names[i], static_cast<unsigned long long>(g_st.draws[i]), static_cast<unsigned long long>(g_st.unknown[i]));
    std::printf(" textures: %llu found, %llu missing\n", static_cast<unsigned long long>(g_st.tex_ok), static_cast<unsigned long long>(g_st.tex_missing));
    std::printf("[mrpw] sky: %llu frames, %llu packets (%llu VU1 kicks), %llu vertices, %llu triangles, %llu sprites, %llu points / lines not drawn; %llu textures decoded, %llu "
                "triangles without their texture\n",
                static_cast<unsigned long long>(g_st.sky_frames), static_cast<unsigned long long>(g_st.sky_packets), static_cast<unsigned long long>(g_st.sky_kicks),
                static_cast<unsigned long long>(g_st.sky_vertices), static_cast<unsigned long long>(g_st.sky_triangles), static_cast<unsigned long long>(g_st.sky_sprites),
                static_cast<unsigned long long>(g_st.sky_other), static_cast<unsigned long long>(g_st.sky_textures), static_cast<unsigned long long>(g_st.sky_tex_missing));
    std::printf("[mrpw] world GIF vertices (the shrub far variants): %llu packets, %llu vertices, %llu triangles; %llu textures decoded, %llu triangles without their texture\n",
                static_cast<unsigned long long>(g_st.gif_packets), static_cast<unsigned long long>(g_st.gif_vertices), static_cast<unsigned long long>(g_st.gif_triangles),
                static_cast<unsigned long long>(g_st.gif_textures), static_cast<unsigned long long>(g_st.gif_tex_missing));
    if (g_env_check) {
        std::printf("[mrpw-check] the scene's kicks against the faithful programs':\n%s", g_check.summary().c_str());
        for (const std::string& n : g_check.notes) std::printf("[mrpw-check]   %s\n", n.c_str());
    }
    if (g_st.diff_frames != 0) {
        const double n = static_cast<double>(g_st.diff_frames);
        std::printf("[mrpw-diff] %llu frames, per frame: faithful %.0f px, mrp %.0f px, both %.0f (colour diff > 8: %.0f, mean abs %.2f), only faithful %.0f, only mrp %.0f\n",
                    static_cast<unsigned long long>(g_st.diff_frames), static_cast<double>(g_st.px_a) / n, static_cast<double>(g_st.px_b) / n, static_cast<double>(g_st.px_both) / n,
                    static_cast<double>(g_st.px_diff8) / n, g_st.px_both > 0 ? static_cast<double>(g_st.px_sum_abs) / (3.0 * static_cast<double>(g_st.px_both)) : 0.0,
                    static_cast<double>(g_st.px_only_a) / n, static_cast<double>(g_st.px_only_b) / n);
    }
}

#if defined(__WIIU__)
// ---- the backends' accessors (mrp_world_backend.inc) --------------------------------------------------------------------

namespace mrpwb {

// orig: (host) see mrp_world_backend.inc
bool frame_view(FrameView& out) {
    const Frame& F = g_frame;
    if (!F.active) return false;
#if defined(__WIIU__)
    out.serial = g_wiiu_serial;
#else
    out.serial = g_st.scene_frames;
#endif
    out.mode = g_mrp_world_projection != 0 ? 1 : 0;
    out.insts = &F.insts;
    out.cmds = &F.cmds;
    out.draws = &F.draws;
    out.batches = &F.batches;
    out.epochs = &F.epochs;
    out.env_xyoff = F.env_xyoff;
    out.tf_verts = &F.tf_v;
    out.tf_idx = &F.tf_idx;
    out.tf_ranges = &F.tf_ranges;
    out.tf_draws = static_cast<uint32_t>(F.tf.draws.size());
    out.tf_ms = F.tf_ms;
    out.tvs = F.tvs;
    out.tvs_block = &F.tvs_block;
    out.tvs_corners = &F.tvs_corners;
    out.tvs_index = &F.tvs_index;
    out.tvs_geo = F.tvs_geo;
    out.tvs_geo_corners = F.tvs_geo_corners;
    out.tvs_geo_at_i = F.tvs_geo_at_i;
    out.tvs_geo_nidx = F.tvs_geo_nidx;
    out.cpu_verts = &F.v;
    out.cpu_idx = &F.idx;
    out.sky_host = &F.sky_host;
    out.sky_host_verts = sky_host_verts(out.sky_host_serial);
#if defined(__WIIU__)
    out.sky_ms = g_sky_cap_ms + F.sky_ms;
#else
    out.sky_ms = F.sky_ms;
#endif
    return true;
}

// orig: (host) see mrp_world_backend.inc
bool level_view(LevelView& out) {
    const Level& L = g_level;
    if (!L.loaded) return false;
    out.id = L.id;
    out.loads = g_level_loads;
    out.tverts = &L.tverts;
    out.tidx = &L.tidx;
    out.buckets = L.buckets.size();
    return true;
}

// orig: (host) see mrp_world_backend.inc
void level_runs(std::vector<TplRunInfo>& out) {
    out.clear();
    const Level& L = g_level;
    if (!L.loaded) return;
    for (const auto& [key, t] : L.tpl)
        for (const TplRun& r : t.runs) out.push_back(TplRunInfo{t.first_index + r.first, r.count, t.first_vertex});
}

// orig: (host) see mrp_world_backend.inc
#if defined(__WIIU__)
pack::Image packed(size_t bucket) {
    const auto it = g_level.pack_sky.find(int(bucket));
    return it == g_level.pack_sky.end() ? nullptr : it->second;
}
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

// orig: (host) see mrp_world_backend.inc
void bucket_texels(size_t bucket, uint32_t layer, uint32_t level, std::vector<uint32_t>& px) {
    px.clear();
    if (bucket >= g_level.buckets.size() || layer >= g_level.buckets[bucket].textures.size()) return;
    rac1::bucket_texels(g_level, g_level.buckets[bucket], layer, level, px);
}

// orig: (host) see mrp_world_backend.inc
bool built_bucket(size_t bucket, uint32_t& w, uint32_t& h, const std::vector<uint32_t>*& px) {
    px = nullptr;
#if defined(__WIIU__)
    if (bucket >= g_level.buckets.size()) return false;
    const Bucket& b = g_level.buckets[bucket];
    if (!b.textures.empty() || b.w == 0 || b.h == 0 || b.texels.size() < static_cast<size_t>(b.w) * b.h) return false;
    w = b.w;
    h = b.h;
    px = &b.texels;
    return true;
#else
    (void)bucket;
    (void)w;
    (void)h;
    return false;
#endif
}

#if defined(__WIIU__)
// orig: (host) see mrp_world_backend.inc
const std::vector<std::vector<uint32_t>>* built_bucket_below(size_t bucket) {
    if (bucket >= g_level.buckets.size() || g_level.buckets[bucket].below.empty()) return nullptr;
    return &g_level.buckets[bucket].below;
}
#endif

// orig: (host) see mrp_world_backend.inc
void colours_view(ColoursView& out) {
    out.words = &g_rcols.mirror;
    out.all = g_rcols.all_dirty;
    out.dirty = &g_rcols.dirty;
}

// orig: (host) see mrp_world_backend.inc
void colours_taken() {
    ResidentColours& rc = g_rcols;
    if (rc.all_dirty) {
        rc.words_uploaded += rc.mirror.size();
    } else {
        for (const auto& [first, n] : rc.dirty) rc.words_uploaded += n;
    }
    rc.all_dirty = false;
    rc.dirty.clear();
    rc.dirty_words.clear();
}


// orig: (host) see mrp_world_backend.inc
bool tfrag_vs_view(TfragVsView& out) {
    if (!g_tvs.ok || g_tvs.generation != g_tlevel.generation) return false;
    out.generation = g_tvs.generation;
    out.images = &g_tlevel.images;
    out.plans = &g_tvs.plans;
    out.colours = &g_tcols.mirror;
    out.colours_all = g_tvs_cols_all;
    out.colours_dirty = &g_tvs_cols_dirty;
    return true;
}
// orig: (host) see mrp_world_backend.inc
void tfrag_vs_tables_taken() { std::vector<std::array<uint32_t, 4>>().swap(g_tvs.plans); }
// orig: (host) see mrp_world_backend.inc
void tfrag_vs_colours_taken() {
    g_tvs_cols_all = false;
    g_tvs_cols_dirty.clear();
}

}  // namespace mrpwb

#endif
}  // namespace rac1
