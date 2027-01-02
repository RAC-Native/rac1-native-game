// The Wii U's picture (step 3 of ports/wiiu/PLAN.md): GX2 through the WHB helpers, the TV and the GamePad, a frame drawn
// after each host frame of the game: the MRP's world and mobys, then its 2D (the MRP chain reader's primitives, mrp_2d_gx2.cpp; with
// RAC1_WIIU_REPLICA=1 the GS replica's, gs_draw_gx2.cpp) in a 4:3 area at the centre;
// before the game's first frame, or without the 2D's shaders, a test triangle whose colours follow the frames. RAC1_WIIU_GFX=1 turns it on (the log's screen, WHBLogConsole, is then left out: the log
// goes to the UDP log alone); the shaders are .gsh files compiled on the PC (ports/wiiu/shaders, CafeGLSL) and read
// from shaders/ beside the game's data. Host code.
#include <ports/wiiu/game/wiiu_split.h>
#include <game/enhance/advanced.h>
#include <game/enhance/graphics.h>
#include <game/net/mp_page.h>
#include <game/render/mrp_world_renderer.h>
#include <game/render/mrp_chain.h>
#include <game/render/mrp_fx.h>
#include <game/render/render_toggles.h>
#include <game/render/render_view.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/gs/gs_memory.h>
#include <runtime/ipu/movie_hw.h>
#include <game/boot/front_end.h>
#include <runtime/vu/vu1.h>
#include <platform/core_timeline.h>
#include <profiler/host_profiler.h>
#include "gs_draw_gx2.h"
#include "mrp_2d_gx2.h"
#include "debug_menu.h"
#include "wiiu_pad_chat.h"
#include "mrp_moby_gx2.h"
#include "mrp_world_gx2.h"
#include "wiiu_flips.h"
#include "wiiu_ee_map.h"
#include "wiiu_heap.h"
#include "wiiu_stacks.h"
#include "wiiu_native_world.h"

#include <malloc.h>

#include <coreinit/cache.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/time.h>
#include <coreinit/memexpheap.h>
#include <coreinit/memheap.h>
#include <gx2/clear.h>
#include <gx2/context.h>
#include <gx2/draw.h>
#include <gx2/surface.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/state.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <coreinit/debug.h>
#include <whb/log.h>
#include <gx2/display.h>
#include <gx2/event.h>
#include <gx2/swap.h>
#include <gx2/enum.h>
#include <gx2/shaders.h>
#include <gx2r/buffer.h>
#include <gx2r/draw.h>
#include <whb/gfx.h>

#include <cmath>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <coreinit/memory.h>
#include <unistd.h>
#include <cstring>
#include <vector>

#include "gx2_counters.h"  // (after every GX2 header: the frame's GX2 work counted)

namespace rac1 {
// (mrp_world_renderer.cpp, the Wii U's: the world's preparation worker's side job, 2026-10-31)
void mrp_world_wiiu_side_post(void (*fn)(void*), void* arg);
bool mrp_world_wiiu_head_posted();  // (the world's first half posted to another core's thread: mrp_world_renderer.cpp)
void mrp_world_wiiu_balance(double ahead_ms);  // (a plain frame's wait for the chain's reader: mrp_world_renderer.cpp)
uint32_t mrp_chain_read_end();                 // (when it ended: mrp_chain.cpp)
void mrp_world_wiiu_side_join();
}  // namespace rac1

namespace {
// ((2026-10-31) RAC1_WIIU_FX_WORKER, on by default: the effects' prepare - mrp_fx_wiiu_prepare, every effect vertex taken back to the world
// in doubles: ~3.5 ms of the main thread on Novalis - run by the world's preparation worker on core 0 once the chain is read (after the world
// job's second half, RAC1_WIIU_PREP_SPLIT), beside the main thread's waits for the GPU and the swap; waited for before the effects' draws.
// =0 on the main thread after the chain's join as before)
bool fx_worker_on() {
    static const bool on = std::getenv("RAC1_WIIU_FX_WORKER") == nullptr || std::atoi(std::getenv("RAC1_WIIU_FX_WORKER")) != 0;
    return on;
}
float g_fx_vp[16] = {};  // (the view-projection the job unprojects with: the main thread's at the post)
void fx_prepare_job(void*) { rac1::mrp_fx_wiiu_prepare(rac1::mrp_chain_frame(), g_fx_vp); }

bool g_on = false;
WHBGfxShaderGroup g_test{};
GX2RBuffer g_pos{}, g_col{};
uint64_t g_frames = 0;

std::vector<uint8_t> read_file(const char* path) {
    std::vector<uint8_t> d;
    std::FILE* f = std::fopen(path, "rb");
    if (f == nullptr) return d;
    std::fseek(f, 0, SEEK_END);
    d.resize(static_cast<size_t>(std::ftell(f)));
    std::fseek(f, 0, SEEK_SET);
    if (std::fread(d.data(), 1, d.size(), f) != d.size()) d.clear();
    std::fclose(f);
    return d;
}

bool make_buffer(GX2RBuffer& b, const float* data, uint32_t count) {
    b.flags = static_cast<GX2RResourceFlags>(GX2R_RESOURCE_BIND_VERTEX_BUFFER | GX2R_RESOURCE_USAGE_CPU_READ | GX2R_RESOURCE_USAGE_CPU_WRITE |
                                             GX2R_RESOURCE_USAGE_GPU_READ);
    b.elemSize = 4 * 4;
    b.elemCount = count;
    if (!GX2RCreateBuffer(&b)) return false;
    void* p = GX2RLockBufferEx(&b, GX2R_RESOURCE_BIND_NONE);
    std::memcpy(p, data, b.elemSize * count);
    GX2RUnlockBufferEx(&b, GX2R_RESOURCE_BIND_NONE);
    return true;
}

void draw_test() {
    // (the corners' colours turn with the game's frames: a frame drawn per host frame of the game)
    const float t = static_cast<float>(g_frames) / 60.0f;
    float col[12];
    for (int v = 0; v < 3; ++v) {
        col[4 * v + 0] = 0.5f + 0.5f * std::sin(t + 2.094f * static_cast<float>(v));
        col[4 * v + 1] = 0.5f + 0.5f * std::sin(t * 1.3f + 2.094f * static_cast<float>(v) + 1.0f);
        col[4 * v + 2] = 0.5f + 0.5f * std::sin(t * 0.7f + 2.094f * static_cast<float>(v) + 2.0f);
        col[4 * v + 3] = 1.0f;
    }
    void* p = GX2RLockBufferEx(&g_col, GX2R_RESOURCE_BIND_NONE);
    std::memcpy(p, col, sizeof col);
    GX2RUnlockBufferEx(&g_col, GX2R_RESOURCE_BIND_NONE);
    GX2SetFetchShader(&g_test.fetchShader);
    GX2SetVertexShader(g_test.vertexShader);
    GX2SetPixelShader(g_test.pixelShader);
    GX2RSetAttributeBuffer(&g_pos, 0, g_pos.elemSize, 0);
    GX2RSetAttributeBuffer(&g_col, 1, g_col.elemSize, 0);
    GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLES, 3, 0, 1);
}

// the frame's 2D (orig_main's no-graphics branch, after the frame's chain was read - by the MRP's chain reader, or the GS replica):
// drawn by the next frame
struct Frame2d {
    bool have = false;                     // (a frame given)
    const rac1::gs::Gs* replica = nullptr;  // (the GS replica walked it: RAC1_WIIU_REPLICA=1; else mrp_chain_frame)
    float fb_w = 0, fb_h = 0;
    int screen_fbp = -1, skip_fbp = -1, menu_fbp = -1;  // (menu_fbp: the menu's frame, its targets from this page up)
    uint64_t game_frame = 0;
    int back = 0;  // (Back below)
    bool moby_order = false;  // ((2026-12-26) what the chain has before its mobys drawn before them: the PC's rule, orig_main.cpp's pre_moby)
    // the frame's render targets still to draw (gs_draw_gx2: once per frame of the GS replica, by the first picture drawn
    // of it; a picture of the same frame again only samples them)
    bool targets_due = false;
};
Frame2d g_2d;
// what a frame is drawn over (orig_main.cpp's Wii U branch): black, the frame of the game it follows (the pause menu, the Vendor's screens),
// the picture shown (a screen fade's); kBackScene: a frame of the game the Vendor's screens store, kept for them
enum Back { kBackNone, kBackMenu, kBackVendor, kBackFade, kBackScene };
bool g_2d_ready = false;  // (the GS replica's GX2 backend up: RAC1_WIIU_REPLICA=1)
bool g_m2d_ready = false;  // (the MRP 2D's GX2 backend up)
bool g_mobys_ready = false;  // (the MRP's mobys' GX2 backend up)
bool g_world_ready = false;  // (the MRP world's ties / shrubs' GX2 backend up)
}  // namespace

bool rac1_wiiu_picture() { return g_on; }
bool rac1_wiiu_over_picture() { return g_m2d_ready && (rac1::mp::page_present_due() || rac1::pad_chat_screen() != rac1::PadScreen::kGame); }
namespace {
uint64_t g_picture_of[3] = {};  // (rac1_wiiu_picture_of's: a room's pictures of a step just run, of a step without its drawing, of the same step again)
int g_picture_now = -1;         // (the prepared frame's)
}  // namespace
void rac1_wiiu_picture_of(int what) {
    g_picture_now = what;
    if (++g_picture_of[what]; (g_picture_of[0] + g_picture_of[1] + g_picture_of[2]) % 600 == 0)
        std::printf("[wiiu] a room's pictures: %llu of a step just run, %llu of a step without its drawing, %llu of the same step again\n",
                    static_cast<unsigned long long>(g_picture_of[0]), static_cast<unsigned long long>(g_picture_of[1]), static_cast<unsigned long long>(g_picture_of[2]));
}
void rac1_wiiu_picture_frame(const rac1::gs::Gs* replica, float fb_w, float fb_h, int screen_fbp, int skip_fbp, uint64_t game_frame, int back, int menu_fbp,
                             bool moby_order) {
    g_2d.game_frame = game_frame;
    g_2d.moby_order = moby_order;
    // (testing, RAC1_WIIU_KEPT=0: black under them, as before 2026-12-26)
    static const bool kept = std::getenv("RAC1_WIIU_KEPT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_KEPT")) != 0;
    g_2d.back = kept ? back : kBackNone;
    g_2d.have = true;
    g_2d.replica = replica;
    g_2d.fb_w = fb_w;
    g_2d.fb_h = fb_h;
    g_2d.screen_fbp = screen_fbp;
    g_2d.skip_fbp = skip_fbp;
    g_2d.menu_fbp = menu_fbp;
    g_2d.targets_due = true;
    // ((2026-10-28) what of the game's state the backends' draws read, taken now: the game thread may run the next steps beside the
    // drawing - orig_main.cpp's Wii U branch)
    if (g_on) rac1::gx2_draw_view_take();
}

// the game over (its main returned): its 2D no longer drawn, the frames on the way back to the menu the test's
namespace {
bool g_ending = false;  // (the game ended: wiiu_gfx_game_ended)
OSTime g_frame_ts = 0;  // (the last frame's commands, GX2GetLastSubmittedTimeStamp: waited for before the next frame's writes)
OSTime g_frame_ts_prev = 0;  // ((2026-11-01) the frame before's: waited for instead with two frames in flight, RAC1_WIIU_FRAMES_IN_FLIGHT)
uint64_t g_wait_before = 0;  // (gx2_wait_frame_before's waits: the log every 300 host frames)
// the foreground ours (ProcUI's release / acquire callbacks, wiiu_main.cpp). Released - the HOME menu, the exit - WHB's own
// release callback has waited for the GPU (GX2DrawDone) and freed the TV's and the GamePad's buffers (MEM1, the foreground's):
// no frame drawn into them until the acquire. (The game's host frame after the release still came here - WHBProcIsRunning
// returns true from the release itself -, and the frames on the way back to the menu, 2026-10-28)
bool g_foreground = true;
}  // namespace

std::uint32_t wiiu_gfx_frames() { return static_cast<std::uint32_t>(g_frames); }  // (wiiu_stuck.cpp)
bool wiiu_gfx_is_foreground() { return g_on && g_foreground; }
void wiiu_gfx_foreground(bool on) {
    g_foreground = on;
    if (!on) g_frame_ts = g_frame_ts_prev = 0;  // (the GPU idle: WHB's release callback's GX2DrawDone)
}

// orig: (host) see mrp_world_gx2.h
void rac1::gx2_wait_frame_before() {
    if (rac1::g_gx2_in_flight < 2 || g_frame_ts == 0) return;
    GX2WaitTimeStamp(g_frame_ts);
    ++g_wait_before;
}

void wiiu_gfx_game_ended() {
    // (the GPU may still be drawing the last frame - the frames overlap the next one's work, wiiu_gfx_frame -: waited for before the
    // backends free what it reads)
    // (each step on the log: the way back to the menu hung - 2026-10-28 - and the log says where)
    auto step = [](const char* m) {
        WHBLogPrintf("rac1-wiiu: ending: %s", m);
        OSReport("rac1-wiiu: ending: %s\n", m);
    };
    wiiu_flips_report();
    step("the GPU's last frame");
    if (g_on && g_foreground && g_frame_ts != 0) GX2WaitTimeStamp(g_frame_ts);  // (released: the GPU idle already)
    step("waited");
    g_frame_ts = g_frame_ts_prev = 0;
    rac1::g_wiiu_view = {};
    g_ending = true;  // (the frames from here to ProcUI's release: no timestamp waited for, WHBGfxFinishRender's own wait - the
                      // application leaving the foreground, a frame's commands may never retire: waiting for them hung the console)
    g_2d.have = false;
    g_2d.replica = nullptr;
    // (the backends' memory not freed: the system takes back all of the application's memory when it ends, and freeing it here -
    // the 2D's hundreds of textures after a long game, a full heap - took tens of seconds while ProcUI waited for the foreground:
    // the console seemed hung on its way back, 2026-10-28. Only the world's worker is stopped, before the process goes)
    if (g_world_ready) rac1::mrp_world_wiiu_join();
    g_2d_ready = g_m2d_ready = g_mobys_ready = g_world_ready = false;
    step("backends left (their memory the system's)");
}

bool wiiu_gfx_wanted() {
    const char* g = std::getenv("RAC1_WIIU_GFX");
    return g != nullptr && g[0] == '1';
}

// GX2 up, the test's shaders and buffers made (false: no picture, the game runs on as without graphics)
bool wiiu_gfx_start() {
    if (!WHBGfxInit()) {
        std::printf("[wiiu] gfx: WHBGfxInit failed\n");
        return false;
    }
    const std::vector<uint8_t> gsh = read_file("shaders/test.gsh");
    if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&g_test, 0, gsh.data())) {
        std::printf("[wiiu] gfx: shaders/test.gsh not loaded\n");
        WHBGfxShutdown();
        return false;
    }
    WHBGfxInitShaderAttribute(&g_test, "a_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32);
    WHBGfxInitShaderAttribute(&g_test, "a_col", 1, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32);
    WHBGfxInitFetchShader(&g_test);
    const float pos[12] = {0.0f, 0.7f, 0.0f, 1.0f, -0.7f, -0.6f, 0.0f, 1.0f, 0.7f, -0.6f, 0.0f, 1.0f};
    const float col[12] = {1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 1, 1};
    if (!make_buffer(g_pos, pos, 3) || !make_buffer(g_col, col, 3)) {
        std::printf("[wiiu] gfx: buffers not made\n");
        WHBGfxShutdown();
        return false;
    }
    wiiu_flips_start();
    // the 2D: the MRP's (shaders/mrp_2d.gsh); the GS replica's backend only when the replica walks the chain (RAC1_WIIU_REPLICA=1, orig_main)
    const char* rep = std::getenv("RAC1_WIIU_REPLICA");
    if (rep != nullptr && std::atoi(rep) != 0) g_2d_ready = rac1::gs::draw_gx2_init();
    else g_m2d_ready = rac1::mrp_2d_gx2_init();
    g_mobys_ready = rac1::mrp_moby_gx2_init();
    std::printf("[wiiu] gfx: the MRP's mobys %s\n", g_mobys_ready ? "drawn (shaders/mrp_moby.gsh)" : "not drawn (no shaders/mrp_moby.gsh)");
    // the MRP world's ties / shrubs (RAC1_WIIU_WORLD=0: not drawn, the static path's snapshot not taken)
    const char* world = std::getenv("RAC1_WIIU_WORLD");
    g_world_ready = (world == nullptr || std::atoi(world) != 0) && rac1::mrp_world_gx2_init();
    std::printf("[wiiu] gfx: the MRP world's ties / shrubs %s\n", g_world_ready ? "drawn (shaders/mrp_world.gsh)" : "not drawn (RAC1_WIIU_WORLD=0 or no shaders/mrp_world.gsh)");
    g_on = true;
    if (debug_menu_wanted()) debug_menu_init();  // (the GamePad's debug menu, RAC1_WIIU_MENU=1)
    std::printf("[wiiu] gfx: GX2 up; the game's 2D %s\n", g_m2d_ready ? "drawn by the MRP's 2D (shaders/mrp_2d.gsh)"
                                                           : g_2d_ready ? "drawn by the GS replica's backend (RAC1_WIIU_REPLICA=1, shaders/gs_draw.gsh)"
                                                                        : "not drawn (no shaders/mrp_2d.gsh, or gs_draw.gsh with RAC1_WIIU_REPLICA=1): the test triangle");
    return true;
}

// (testing, RAC1_WIIU_TIMING=1: a host frame's time by stage, averaged over 60 host frames on the log - the game's thread's
// clock: the stages orig_main.cpp times (rac1_wiiu_time), the picture's draws by backend, the GX2 waits, and the rest of the frame
// - the game's steps)
namespace {
// (slots 0..3 orig_main.cpp's: rac1_wiiu_time(0 / 1 / 2 / 3); the sky's two, 2026-10-28: its capture on the game's thread, its draws.
// (2026-10-28) the game thread's, orig_main.cpp's too: kTmJoin (6) also the chain's join before the game thread starts, kTmGameWait (15)
// the main thread's wait for the game thread after its drawing, kTmGameSteps (16) the steps the game thread ran beside the drawing - not
// the main thread's time: out of the sum, its own figure on the line)
enum TimeSlot { kTmChain, kTmMobyPrep, kTmWorldPrep, kTmSkyCapture, kTmWorldJoin, kTmGpuWait, kTmJoin, kTmBegin, kTmSky, kTmWorld, kTmMobys, kTm2d, kTmFinishTv, kTmDrc, kTmFinish,
                kTmGameWait, kTmGameSteps, kTm2dBuild, kTmFxPrep, kTmFx, kTmN };
const char* const kTmName[kTmN] = {"chain start", "mobys' prepare", "world's prepare", "sky's capture", "world's worker join", "GPU wait (the frame before)", "chain join",
                                   "begin (swap wait)", "sky draws", "world draws", "moby draws", "2D draws", "TV finish", "GamePad", "finish", "game thread join",
                                   "game steps beside the drawing", "2D build (before the GPU wait)", "effects' prepare", "effects' draws"};
uint64_t g_tm_gt_frames = 0;  // (the window's host frames whose steps ran on the game thread: kTmGameSteps reported)
double g_tm[kTmN] = {}, g_tm_total = 0.0;
double g_tm_mark[kTmN] = {};  // (the stages' sums at the host frame's start: a hitch's own share)
std::vector<std::string> g_menu_stats;  // (the GamePad's debug menu: the last window's times)
uint64_t g_tm_steps_mark = 0;  // (the game frame at the window's start)
uint64_t g_tm_frames = 0;
std::chrono::steady_clock::time_point g_tm_last{};
bool tm_on() {
    static const bool on = (std::getenv("RAC1_WIIU_TIMING") != nullptr && std::atoi(std::getenv("RAC1_WIIU_TIMING")) != 0) || debug_menu_wanted();
    return on;
}
// the measures' lines on the log ("[timing]", "[core0]", "[gpu]", "[gx2]", "[game]"): only when asked for (RAC1_WIIU_TIMING=1). The debug menu
// alone has the measures taken for its own pages: about twelve lines a second for nobody, each one's text made and sent while the game runs
[[gnu::format(printf, 1, 2)]] void tm_say(const char* format, ...) {
    static const bool told = std::getenv("RAC1_WIIU_TIMING") != nullptr && std::atoi(std::getenv("RAC1_WIIU_TIMING")) != 0;
    if (!told) return;
    va_list args;
    va_start(args, format);
    std::vprintf(format, args);
    va_end(args);
}
double ms_since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }
}  // namespace

// orig: (host) a stage's time of this host frame (orig_main.cpp's Wii U branch: kTmChain, kTmMobyPrep, kTmWorldPrep)
void rac1_wiiu_time(int slot, double ms) {
    if (tm_on() && slot >= 0 && slot < kTmN) g_tm[slot] += ms;
    if (tm_on() && slot == kTmGameSteps) ++g_tm_gt_frames;
}

// ((2026-10-30) the cores' timeline, platform/core_timeline.h) a cycle runs from a prepare's start (the frame before's chain joined, this
// frame's started) to the next one's: the frame's chain read on core 0, the game thread's steps (core 2) and the drawing (the main
// thread, core 1). Its marks as offsets from its start, averaged over 30 cycles ("[core0]" lines, the timing on): an offset is averaged
// over the cycles that had its mark (their count in brackets when not all). With them, what the world's job was doing when the main
// thread reached its joins, and the chain reader's time by kind and by program.
namespace {
struct CycleWindow {
    double sum[rac1::ctl::kEvN] = {};
    uint32_t n[rac1::ctl::kEvN] = {};
    double len = 0.0;
    uint32_t cycles = 0;
    // the world's job at the drawing's join (0) and at the draws' join (1): not started, in its first half, between the halves (the split's
    // second half not started), waiting for the chain's reader, in its second half, done; the chain's reader still reading there (and at
    // the chain's join, 2)
    uint32_t job_at[2][6] = {};
    uint32_t chain_busy[3] = {};
    uint32_t prep_core[4] = {}, tail_core[4] = {};  // (cores 0..2, other)
    uint32_t side_core[4] = {};  // ((2026-10-31) the side job's: the effects' prepare, RAC1_WIIU_FX_WORKER)
    double cat[rac1::ctl::kCatN] = {};
    uint32_t runs[2] = {};
    struct Prog {
        uint32_t pc;
        uint8_t range;
        uint32_t runs;
        double ms;
    };
    Prog prog[32] = {};
    int nprog = 0;
    uint32_t vu7_kicks = 0, vu7_verts = 0;  // ((2026-10-31) program 7's kept batches' kicks read without their vertices)
};
CycleWindow g_cw;
// ((2026-10-31) the VU1 ports' lookups and the textures' memo at the window's start: their counts are the run's)
rac1::vu1::LookupStats g_cw_lookups;
uint64_t g_cw_tex_memo = 0;
}  // namespace

void rac1_wiiu_cycle(int mode) {
    namespace ctl = rac1::ctl;
    wiiu_flips_note(mode, g_2d.game_frame);
    if (!ctl::on()) return;
    ctl::pmc_cycle();
    const uint64_t now = ctl::now();
    const uint64_t c0 = ctl::g_ev[ctl::kCycle].load(std::memory_order_relaxed);
    const double tick_ms = 1000.0 / static_cast<double>(OSTimerClockSpeed);
    CycleWindow& w = g_cw;
    if (c0 != 0 && now > c0) {
        uint64_t ts[ctl::kEvN];
        bool ok[ctl::kEvN];
        for (int e = 0; e < ctl::kEvN; ++e) {
            ts[e] = ctl::g_ev[e].load(std::memory_order_relaxed);
            ok[e] = e != ctl::kCycle && ts[e] >= c0 && ts[e] <= now;
            if (ok[e]) {
                w.sum[e] += static_cast<double>(ts[e] - c0) * tick_ms;
                ++w.n[e];
            }
        }
        w.len += static_cast<double>(now - c0) * tick_ms;
        ++w.cycles;
        auto job_at = [&](uint64_t t) {
            if (!ok[ctl::kPrep0] || ts[ctl::kPrep0] >= t) return 0;
            if (ok[ctl::kPrep1] && ts[ctl::kPrep1] <= t) return 5;
            if (ok[ctl::kTail0] && ts[ctl::kTail0] <= t) return 4;
            if (ok[ctl::kPrepW0] && ts[ctl::kPrepW0] <= t && (!ok[ctl::kPrepW1] || ts[ctl::kPrepW1] > t)) return 3;
            if (ok[ctl::kHead1] && ts[ctl::kHead1] <= t) return 2;
            return 1;
        };
        auto chain_busy = [&](uint64_t t) { return ok[ctl::kChain0] && ts[ctl::kChain0] <= t && (!ok[ctl::kChain1] || ts[ctl::kChain1] > t); };
        const int joins[2] = {ctl::kWJoin0, ctl::kDJoin0};
        for (int j = 0; j < 2; ++j) {
            if (!ok[joins[j]]) continue;
            ++w.job_at[j][job_at(ts[joins[j]])];
            if (chain_busy(ts[joins[j]])) ++w.chain_busy[j];
        }
        if (ok[ctl::kCJoin0] && chain_busy(ts[ctl::kCJoin0])) ++w.chain_busy[2];
        if (ok[ctl::kPrep0]) ++w.prep_core[std::clamp(ctl::g_prep_core.load(std::memory_order_relaxed), 0, 3)];
        if (ok[ctl::kTail0]) ++w.tail_core[std::clamp(ctl::g_tail_core.load(std::memory_order_relaxed), 0, 3)];
        if (ok[ctl::kSide0]) ++w.side_core[std::clamp(ctl::g_side_core.load(std::memory_order_relaxed), 0, 3)];
        // the chain reader's (joined before this call: orig_main.cpp's mrp_chain_join)
        ctl::ChainProf& cp = ctl::g_cp;
        for (int c = 0; c < ctl::kCatN; ++c) w.cat[c] += static_cast<double>(cp.acc[c]) * tick_ms;
        w.runs[0] += cp.runs[0];
        w.runs[1] += cp.runs[1];
        w.vu7_kicks += cp.vu7_kicks;
        w.vu7_verts += cp.vu7_verts;
        for (int i = 0; i < cp.nprog; ++i) {
            const ctl::ChainProf::Prog& p = cp.prog[i];
            int k = 0;
            while (k < w.nprog && !(w.prog[k].pc == p.pc && w.prog[k].range == p.range)) ++k;
            if (k == w.nprog) {
                if (w.nprog == 32) continue;
                w.prog[w.nprog++] = CycleWindow::Prog{p.pc, p.range, 0, 0.0};
            }
            w.prog[k].runs += p.runs;
            w.prog[k].ms += static_cast<double>(p.ticks) * tick_ms;
        }
    }
    {  // (the chain reader's sums started again: it is idle now)
        ctl::ChainProf& cp = ctl::g_cp;
        for (int c = 0; c < ctl::kCatN; ++c) cp.acc[c] = 0;
        cp.runs[0] = cp.runs[1] = 0;
        cp.vu7_kicks = cp.vu7_verts = 0;
        cp.nprog = 0;
        cp.prog_other = 0;
    }
    ctl::g_ev[ctl::kCycle].store(now, std::memory_order_relaxed);
    if (w.cycles < 30) return;
    const double n = w.cycles;
    auto at = [&](int e, char* b, size_t sz) {  // (an offset, or "-": never met)
        if (w.n[e] == 0) std::snprintf(b, sz, "-");
        else if (w.n[e] == w.cycles) std::snprintf(b, sz, "%.1f", w.sum[e] / w.n[e]);
        else std::snprintf(b, sz, "%.1f(%u)", w.sum[e] / w.n[e], w.n[e]);
    };
    char b[25][24];
    const int evs[] = {ctl::kChainKick, ctl::kPrepEnd, ctl::kGfx, ctl::kWJoin0, ctl::kWJoin1, ctl::kCJoin0, ctl::kCJoin1, ctl::kFx1, ctl::kGpu1, ctl::kBegin1, ctl::kDJoin0, ctl::kDJoin1,
                       ctl::kDraw1, ctl::kFrame1, ctl::kGtJoin0, ctl::kGtJoin1, ctl::kGt0, ctl::kGt1, ctl::kChain0, ctl::kChain1, ctl::kPrep0, ctl::kHead1, ctl::kPrepW0, ctl::kPrepW1, ctl::kSwapLate1};
    for (int i = 0; i < 25; ++i) at(evs[i], b[i], sizeof b[i]);
    char t0[24], t1[24];
    at(ctl::kTail0, t0, sizeof t0);
    at(ctl::kPrep1, t1, sizeof t1);
    tm_say("[core0] %u cycles, %.1f ms each, ms from the prepare's start: main: chain kicked %s, prepared %s, drawing %s, world join %s->%s, chain join %s->%s, "
                "fx/2D built %s, GPU wait done %s, swap wait done %s, draws' world join %s->%s, TV drawn %s, held for the flip until %s, frame done %s, game thread join %s->%s | game thread %s->%s | "
                "chain reader %s->%s | world job %s->%s: first half ->%s, the chain waited %s->%s, second half %s->%s\n",
                w.cycles, w.len / n, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[24], b[13], b[14], b[15], b[16], b[17], b[18], b[19], b[20], t1,
                b[21], b[22], b[23], t0, t1);
    static const char* const kJob[6] = {"not started", "in its first half", "between its halves", "waiting for the chain", "in its second half", "done"};
    tm_say("[core0] the world job at the drawing's join:");
    for (int k = 0; k < 6; ++k)
        if (w.job_at[0][k] != 0) tm_say(" %s %u,", kJob[k], w.job_at[0][k]);
    tm_say(" at the draws' join:");
    for (int k = 0; k < 6; ++k)
        if (w.job_at[1][k] != 0) tm_say(" %s %u,", kJob[k], w.job_at[1][k]);
    tm_say(" the chain still reading at the drawing's join %u, the draws' %u, the chain join %u; its first half on cores 0/1/2 %u/%u/%u, its second %u/%u/%u\n",
                w.chain_busy[0], w.chain_busy[1], w.chain_busy[2], w.prep_core[0], w.prep_core[1], w.prep_core[2], w.tail_core[0], w.tail_core[1], w.tail_core[2]);
    {  // ((2026-10-31) the side job: the effects' prepare on the world's worker, RAC1_WIIU_FX_WORKER)
        char s0[24], s1[24], j0[24], j1[24];
        at(ctl::kSide0, s0, sizeof s0);
        at(ctl::kSide1, s1, sizeof s1);
        at(ctl::kSideJ0, j0, sizeof j0);
        at(ctl::kSideJ1, j1, sizeof j1);
        tm_say("[core0] the effects' prepare %s->%s on cores 0/1/2 %u/%u/%u; the main thread's wait for it before the effects' draws %s->%s\n", s0, s1, w.side_core[0],
                    w.side_core[1], w.side_core[2], j0, j1);
    }
    tm_say("[core0] the chain reader, ms a cycle: the walk (VIF, GIF, primitives) %.2f, VU1 programs in the effects' ranges %.2f (%.0f runs), elsewhere %.2f (%.0f runs), "
                "their kicks %.2f, textures %.2f, GS uploads %.2f; programs by time (start, in a range, ms, runs a cycle):",
                w.cat[ctl::kCatVif] / n, w.cat[ctl::kCatVuRange] / n, w.runs[0] / n, w.cat[ctl::kCatVuOther] / n, w.runs[1] / n, w.cat[ctl::kCatKick] / n, w.cat[ctl::kCatTex] / n,
                w.cat[ctl::kCatXfer] / n);
    std::sort(w.prog, w.prog + w.nprog, [](const CycleWindow::Prog& x, const CycleWindow::Prog& y) { return x.ms > y.ms; });
    for (int i = 0; i < std::min(w.nprog, 10); ++i)
        tm_say(" %#x%s %.2f/%.1f,", w.prog[i].pc, w.prog[i].range ? "r" : "", w.prog[i].ms / n, w.prog[i].runs / n);
    // ((2026-10-31) the lookups of the programs' ports (all threads: RAC1_PERF_VU1_LOOKUP), the textures' memo, program 7's kicks read without
    // their vertices (RAC1_MRP_VU7_KICK), the fast lane rules (RAC1_VU1_FAST)
    {
        const rac1::vu1::LookupStats ls = rac1::vu1::lookup_stats();
        const uint64_t memo = 0;  // (the textures' memo of the old runtime/gs: not in the engine's gs_memory yet)
        tm_say(" | a cycle: ports' lookups %.1f (ranges hashed %.1f, %.1f KB; images compared %.1f), textures from the memo %.1f, program 7's kicks without "
                    "their vertices %.1f (%.0f vertices); RAC1_VU1_FAST %s, RAC1_PERF_VU1_LOOKUP %s\n",
                    (ls.misses - g_cw_lookups.misses) / n, (ls.hashed - g_cw_lookups.hashed) / n, static_cast<double>(ls.hashed_bytes - g_cw_lookups.hashed_bytes) / 1024.0 / n,
                    (ls.reused - g_cw_lookups.reused) / n, static_cast<double>(memo - g_cw_tex_memo) / n, w.vu7_kicks / n, w.vu7_verts / n,
                    std::getenv("RAC1_VU1_FAST") != nullptr ? std::getenv("RAC1_VU1_FAST") : "default", std::getenv("RAC1_PERF_VU1_LOOKUP") != nullptr ? std::getenv("RAC1_PERF_VU1_LOOKUP") : "default");
        g_cw_lookups = ls;
        g_cw_tex_memo = memo;
    }
    g_cw = CycleWindow{};
}

// (2026-10-29, gx2_counters.h) the frame's GX2 work: the counters, the GX2DrawDone sites
rac1::gx2c::Counters rac1::gx2c::g;
namespace {
struct DrawDoneSite {
    const char* file;
    int line;
    uint32_t n;
};
constexpr int kDdSites = 32;
DrawDoneSite g_dd_sites[kDdSites] = {};
int g_dd_nsites = 0;
uint32_t g_dd_other = 0;
// the window's counts per host frame on the log ("[gx2]") and the menu's lines; the counters reset
void gx2c_window(int frames, std::vector<std::string>& menu) {
    using rac1::gx2c::g;
    const double n = frames > 0 ? frames : 1;
    tm_say("[gx2] per host frame: GX2DrawDone %.1f, GX2Invalidate %.1f, draws %.1f, DCFlushRange %.1f (%.1f KB); DrawDone sites:", g.draw_done / n,
                g.invalidate / n, g.draws / n, g.flushes / n, static_cast<double>(g.flush_bytes) / 1024.0 / n);
    for (int i = 0; i < g_dd_nsites; ++i) {
        if (g_dd_sites[i].n == 0) continue;
        const char* base = std::strrchr(g_dd_sites[i].file, '/');
        tm_say(" %s:%d %.2f,", base != nullptr ? base + 1 : g_dd_sites[i].file, g_dd_sites[i].line, g_dd_sites[i].n / n);
        g_dd_sites[i].n = 0;
    }
    tm_say(" other %.2f; blendings reading the destination's alpha %llu\n", g_dd_other / n, static_cast<unsigned long long>(rac1::gs::g_blend_dst_alpha));
    char b[96];
    std::snprintf(b, sizeof b, "DrawDone %.1f  Inval %.1f  draws %.0f", g.draw_done / n, g.invalidate / n, g.draws / n);
    menu.emplace_back(b);
    std::snprintf(b, sizeof b, "flushed %.0f KB a frame (%.0f calls)", static_cast<double>(g.flush_bytes) / 1024.0 / n, g.flushes / n);
    menu.emplace_back(b);
    g = {};
    g_dd_other = 0;
}
}  // namespace
void rac1::gx2c::note_draw_done(const char* file, int line) {
    for (int i = 0; i < g_dd_nsites; ++i) {
        if (g_dd_sites[i].line == line && g_dd_sites[i].file == file) {
            ++g_dd_sites[i].n;
            return;
        }
    }
    if (g_dd_nsites < kDdSites) g_dd_sites[g_dd_nsites++] = {file, line, 1};
    else ++g_dd_other;
}

// (testing, the timing on - RAC1_WIIU_TIMING=1 or the debug menu -, 2026-10-28: the GPU's time) the TV frame's passes timed by the GPU
// itself: at each mark two samples of the GPU's clock, a bottom-of-pipe one (GX2SampleBottomGPUCycle: written once everything before it
// has been drawn) and a top-of-pipe one (GX2SampleTopGPUCycle: written when the command processor reaches it), into a ring of four
// frames read two frames later (by then the frame before was waited for: no stall). A pass's time is the bottoms' difference; the CP's
// lead (bottom - top at a mark) says how far the commands ran ahead of the drawing - near 0 the GPU waited for the CPU's commands, and
// the pass's time is then the CPU's pace, not the GPU's. Averaged per timing window: the log's "[gpu]" line, the menu's timing page.
extern "C" void GX2SampleTopGPUCycle(uint64_t* result);  // (gx2.rpl: wut has the imports, not the declarations)
extern "C" void GX2SampleBottomGPUCycle(uint64_t* result);
extern "C" int WHBGfxSwapHeld();  // (whb_gfx.c)
namespace {
// ((2026-10-30) RAC1_WIIU_SHADOWS_GPU: the drop shadows between the first chain's mobys and the deferred ones - "drop shadows", "mobys deferred")
enum GpuMark { kGmStart, kGmClear, kGmZclear, kGmSky, kGmWorld, kGmMobys, kGmShadows, kGmMobys2, kGmFx, kGmUpscale, kGm2d, kGmHold, kGmTvCopy, kGmDrc, kGmSwap, kGmN };
const char* const kGmName[kGmN] = {"start", "clear (WHB)", "depth clear", "sky", "world", "mobys", "drop shadows", "mobys deferred", "effects", "3D upscale", "2D",
                                   "held for the flip", "TV copy", "GamePad", "swap"};  // (held: RAC1_WIIU_SWAP_LATE's wait, not in "busy")
struct alignas(64) GpuSlot {  // (a cache line each: the GPU writes it, the CPU only reads it - no CPU line written back over it)
    uint64_t v;
    uint8_t pad[56];
};
constexpr int kGpuRing = 4;
GpuSlot* g_gslots = nullptr;       // [kGpuRing][2: top, bottom][kGmN], MEM2
uint64_t g_gframe[kGpuRing] = {};  // (the host frame whose marks a set holds; 0 none)
uint32_t g_gmarked[kGpuRing] = {}; // (its marks made, bit per GpuMark)
int g_gcur = -1;                   // (the set this host frame marks; -1 none)
double g_gsum[kGmN] = {}, g_glead[kGmN] = {}, g_gbusy = 0.0, g_ggap = 0.0;
uint64_t g_gn = 0, g_glate = 0, g_gbad = 0, g_gswapped = 0, g_gnperiod = 0;
uint64_t g_gprev_end = 0, g_gprev_frame = 0;  // (the last set read: its swap's bottom, its host frame)
GpuSlot& gpu_slot(int set, int bottom, int mark) { return g_gslots[(set * 2 + bottom) * kGmN + mark]; }
// (the samples count the GPU's 27 MHz clock - its raw values on the console, 2026-10-28: a frame's passes 0.8-1 M ticks apart, as 30-36 ms;
// GX2GPUTimeToCPUTime gave nonsense, 27 M ticks as 3.4e11 ms)
double gpu_ms(uint64_t d) { return static_cast<double>(d) / 27000.0; }
void gpu_mark(int mark) {
    if (g_gcur < 0) return;
    GpuSlot& t = gpu_slot(g_gcur, 0, mark);
    GpuSlot& b = gpu_slot(g_gcur, 1, mark);
    t.v = ~0ull;  // (not there yet)
    b.v = ~0ull;
    DCFlushRange(&t, sizeof t);
    DCFlushRange(&b, sizeof b);
    GX2SampleTopGPUCycle(&t.v);
    GX2SampleBottomGPUCycle(&b.v);
    DCFlushRange(&t, sizeof t);  // (whatever GX2 wrote there itself out before the GPU writes it)
    DCFlushRange(&b, sizeof b);
    g_gmarked[g_gcur] |= 1u << mark;
}
// ((2026-10-28, the world's GPU time) RAC1_WIIU_GPU_TIME=2: inside the sky's and the world's passes a bottom and a top sample at the end of
// each pass of each batch (rac1::wiiu_gpu_submark, its kind: mrp_world_gx2.h Gx2SubMark), read with the frame's marks. Per kind the
// GPU's time since the sample before (the bottoms') and the command processor's gap: the top minus the bottom before when positive - the
// GPU had drawn everything before and the CP had not reached the mark yet (its commands not there: the CPU's pace, or not yet sent);
// near 0 the GPU drew those passes with their commands waiting. The log's "[gpu-world]" line)
constexpr int kSubMax = 256;
constexpr int kSubKinds = rac1::kSmN + 1;  // (the last: from the last mark to the world's end - the state's reset, the passes past kSubMax)
const char* const kSubName[kSubKinds] = {"sky pass 1", "sky pass 2", "tfrag pass 1", "tfrag pass 2", "ties/shrubs pass 1", "ties/shrubs pass 2", "the rest"};
bool g_gsub_on = false;
GpuSlot* g_gsub = nullptr;  // [kGpuRing][2: top, bottom][kSubMax], MEM2
uint8_t g_gsub_kind[kGpuRing][kSubMax] = {};
int g_gsub_n[kGpuRing] = {};
uint64_t g_gsub_over = 0;  // (frames whose marks went past kSubMax)
double g_gsub_ms[kSubKinds] = {}, g_gsub_gap[kSubKinds] = {};
uint64_t g_gsub_cnt[kSubKinds] = {};
// ((2026-11-01) the GPU's pixels) the sky's pass-1 marks by their order in the frame (its batches in order): the "[gpu-sky]" line
constexpr int kSkyMarks = 32;
double g_gsky_ms[kSkyMarks] = {};
GpuSlot& gsub_slot(int set, int bottom, int i) { return g_gsub[(set * 2 + bottom) * kSubMax + i]; }
constexpr int kSub2d = rac1::kSm2dEnd - rac1::kSm2dPicture;
const char* const kSub2dName[kSub2d] = {"picture", "target clears", "item models", "targets' colours", "targets' textures", "colours", "textures"};
double g_g2d_ms[kSub2d] = {};
uint64_t g_g2d_cnt[kSub2d] = {};
// a set's sub-marks read (its marks' samples `bot`, swapped as `swap` says): between the depth clear's mark and the world's; the 2D's by the
// mark or the sub-mark before each
void gsub_read(int set, const uint64_t* bot, bool swap) {
    const int n = std::min(g_gsub_n[set], kSubMax);
    g_gsub_n[set] = 0;
    if (g_gsub != nullptr && n != 0) {
        bool any = false;
        for (int i = 0; i < n; ++i) any |= g_gsub_kind[set][i] >= rac1::kSm2dPicture;
        if (any) {
            DCInvalidateRange(&gsub_slot(set, 0, 0), static_cast<uint32_t>(2 * kSubMax * sizeof(GpuSlot)));
            uint64_t prev = 0;
            for (int i = 0; i < n; ++i) {
                uint64_t b = gsub_slot(set, 1, i).v;
                if (b == ~0ull) break;
                if (swap) b = __builtin_bswap64(b);
                if (g_gsub_kind[set][i] >= rac1::kSm2dPicture) {
                    for (int k = 0; k < kGmN; ++k)
                        if ((g_gmarked[set] & (1u << k)) != 0 && bot[k] <= b) prev = std::max(prev, bot[k]);
                    if (prev != 0 && b >= prev) g_g2d_ms[g_gsub_kind[set][i] - rac1::kSm2dPicture] += gpu_ms(b - prev), ++g_g2d_cnt[g_gsub_kind[set][i] - rac1::kSm2dPicture];
                }
                prev = std::max(prev, b);
            }
        }
    }
    if (g_gsub == nullptr || n == 0 || (g_gmarked[set] & (1u << kGmZclear)) == 0 || (g_gmarked[set] & (1u << kGmWorld)) == 0) return;
    DCInvalidateRange(&gsub_slot(set, 0, 0), static_cast<uint32_t>(2 * kSubMax * sizeof(GpuSlot)));
    const uint64_t lo = bot[kGmZclear], hi = bot[kGmWorld];
    uint64_t prev = lo;
    int sky_i = 0;
    for (int i = 0; i < n; ++i) {
        if (g_gsub_kind[set][i] >= rac1::kSm2dPicture) continue;
        uint64_t t = gsub_slot(set, 0, i).v, b = gsub_slot(set, 1, i).v;
        if (t == ~0ull || b == ~0ull) return;  // (not written: the frame's sub-marks dropped from here)
        if (swap) {
            t = __builtin_bswap64(t);
            b = __builtin_bswap64(b);
        }
        if (b < prev || b > hi) return;
        const int k = g_gsub_kind[set][i] < rac1::kSmN ? g_gsub_kind[set][i] : rac1::kSmN;
        g_gsub_ms[k] += gpu_ms(b - prev);
        g_gsub_gap[k] += t > prev ? gpu_ms(t - prev) : 0.0;
        ++g_gsub_cnt[k];
        if (k == rac1::kSmSky1 && sky_i < kSkyMarks) g_gsky_ms[sky_i++] += gpu_ms(b - prev);
        prev = b;
    }
    g_gsub_ms[rac1::kSmN] += gpu_ms(hi - prev);
    ++g_gsub_cnt[rac1::kSmN];
}
// a set two frames old read into the window's sums
void gpu_read(int set) {
    if (g_gframe[set] == 0 || (g_gmarked[set] & 1u) == 0) return;
    uint64_t top[kGmN], bot[kGmN];
    DCInvalidateRange(&gpu_slot(set, 0, 0), static_cast<uint32_t>(2 * kGmN * sizeof(GpuSlot)));
    for (int k = 0; k < kGmN; ++k) {
        top[k] = gpu_slot(set, 0, k).v;
        bot[k] = gpu_slot(set, 1, k).v;
        if ((g_gmarked[set] & (1u << k)) != 0 && (top[k] == ~0ull || bot[k] == ~0ull)) {
            ++g_glate;  // (not written yet: dropped)
            g_gframe[set] = 0;
            return;
        }
    }
    // the samples' byte order checked (the bottoms in mark order, the frame under a second; else byte-swapped, else unreadable)
    auto sane = [&](const uint64_t* b) {
        uint64_t last = b[0];
        for (int k = 1; k < kGmN; ++k) {
            if ((g_gmarked[set] & (1u << k)) == 0) continue;
            if (b[k] < last) return false;
            last = b[k];
        }
        return gpu_ms(last - b[0]) < 1000.0;
    };
    bool swapped = false;
    if (!sane(bot)) {
        swapped = true;
        uint64_t t2[kGmN], b2[kGmN];
        for (int k = 0; k < kGmN; ++k) {
            t2[k] = __builtin_bswap64(top[k]);
            b2[k] = __builtin_bswap64(bot[k]);
        }
        if (!sane(b2)) {
            if (g_gbad++ < 3) {
                std::printf("[gpu] host frame %llu: samples unreadable (marks %#x):", static_cast<unsigned long long>(g_gframe[set]), g_gmarked[set]);
                for (int k = 0; k < kGmN; ++k) std::printf(" %s %016llx/%016llx", kGmName[k], static_cast<unsigned long long>(top[k]), static_cast<unsigned long long>(bot[k]));
                std::printf("\n");
            }
            g_gframe[set] = 0;
            return;
        }
        std::memcpy(top, t2, sizeof top);
        std::memcpy(bot, b2, sizeof bot);
        ++g_gswapped;
    }
    uint64_t prev = bot[0], end = bot[0];
    double held = 0.0;
    for (int k = 1; k < kGmN; ++k) {
        if ((g_gmarked[set] & (1u << k)) == 0) continue;  // (a pass not drawn: its time the next mark's)
        if (k == kGmHold) held = gpu_ms(bot[k] - prev);
        g_gsum[k] += gpu_ms(bot[k] - prev);
        g_glead[k] += bot[k] > top[k] ? gpu_ms(bot[k] - top[k]) : 0.0;
        prev = end = bot[k];
    }
    const double busy = gpu_ms(end - bot[0]) - held;
    g_gbusy += busy;
    // (testing, RAC1_WIIU_GPU_OVER=<ms>: a picture that took the GPU that long, its passes on a line of its own)
    static const double over = std::getenv("RAC1_WIIU_GPU_OVER") != nullptr ? std::atof(std::getenv("RAC1_WIIU_GPU_OVER")) : 0.0;
    if (over > 0.0 && busy >= over) {
        char line[320];
        int at = std::snprintf(line, sizeof line, "[gpu-over] host frame %llu, before game frame %llu: %.1f ms:", static_cast<unsigned long long>(g_gframe[set]),
                               static_cast<unsigned long long>(g_2d.game_frame), busy);
        uint64_t from = bot[0];
        for (int k = 1; k < kGmN && at < static_cast<int>(sizeof line) - 40; ++k) {
            if ((g_gmarked[set] & (1u << k)) == 0) continue;
            at += std::snprintf(line + at, sizeof line - static_cast<size_t>(at), " %s %.2f,", kGmName[k], gpu_ms(bot[k] - from));
            from = bot[k];
        }
        std::printf("%s\n", line);
    }
    gsub_read(set, bot, swapped);
    if (g_gprev_end != 0 && g_gprev_frame + 1 == g_gframe[set] && bot[0] >= g_gprev_end) {  // (from the frame before's end: the GPU idle)
        g_ggap += gpu_ms(bot[0] - g_gprev_end);
        ++g_gnperiod;
    }
    g_gprev_end = end;
    g_gprev_frame = g_gframe[set];
    ++g_gn;
    g_gframe[set] = 0;
}
// a host frame's start (the frame before waited for): the set of two frames ago read, this frame's set begun (`on`: the timing's)
void gpu_frame_begin(bool on, uint64_t frame) {
    g_gcur = -1;
    if (!on) return;
    if (g_gslots == nullptr) {
        const uint32_t bytes = static_cast<uint32_t>(kGpuRing * 2 * kGmN * sizeof(GpuSlot));
        g_gslots = static_cast<GpuSlot*>(MEMAllocFromDefaultHeapEx(bytes, 64));
        if (g_gslots == nullptr) return;
        std::memset(g_gslots, 0xff, bytes);
        DCFlushRange(g_gslots, bytes);
        std::printf("[gpu] the GPU's clock: 27,000,000 of its ticks = %.1f ms (27 MHz)\n", gpu_ms(27000000ull));
    }
    if (g_gsub_on && g_gsub == nullptr) {
        const uint32_t bytes = static_cast<uint32_t>(kGpuRing * 2 * kSubMax * sizeof(GpuSlot));
        g_gsub = static_cast<GpuSlot*>(MEMAllocFromDefaultHeapEx(bytes, 64));
        if (g_gsub != nullptr) {
            std::memset(g_gsub, 0xff, bytes);
            DCFlushRange(g_gsub, bytes);
        }
        std::printf("[gpu] the sky's / world's passes timed by kind (RAC1_WIIU_GPU_TIME=2): %s\n", g_gsub != nullptr ? "on" : "no memory");
    }
    gpu_read(static_cast<int>((frame + kGpuRing - 2) % kGpuRing));
    g_gcur = static_cast<int>(frame % kGpuRing);
    g_gframe[g_gcur] = frame;
    g_gmarked[g_gcur] = 0;
    g_gsub_n[g_gcur] = 0;
}
// the window's averages on the log and the menu's lines (with the [timing] line)
void gpu_window(std::vector<std::string>& menu) {
    if (g_gn == 0) {
        if (g_gslots != nullptr) tm_say("[gpu] no frame read (%llu late, %llu unreadable)\n", static_cast<unsigned long long>(g_glate), static_cast<unsigned long long>(g_gbad));
        return;
    }
    const double n = static_cast<double>(g_gn);
    char b[96];
    tm_say("[gpu] %llu TV frames: busy %.1f ms (pass ms / the CP's lead at its end ms):", static_cast<unsigned long long>(g_gn), g_gbusy / n);
    std::snprintf(b, sizeof b, "GPU %.1f ms a frame, idle between %.1f", g_gbusy / n, g_gnperiod != 0 ? g_ggap / static_cast<double>(g_gnperiod) : 0.0);
    menu.emplace_back(b);
    for (int k = 1; k < kGmN; ++k) {
        tm_say(" %s %.2f/%.1f,", kGmName[k], g_gsum[k] / n, g_glead[k] / n);
        if (g_gsum[k] / n >= 0.3) {
            std::snprintf(b, sizeof b, "  gpu %-20.20s %6.1f", kGmName[k], g_gsum[k] / n);
            menu.emplace_back(b);
        }
        g_gsum[k] = g_glead[k] = 0.0;
    }
    tm_say(" idle between frames %.1f; %llu late, %llu unreadable, %llu byte-swapped\n", g_gnperiod != 0 ? g_ggap / static_cast<double>(g_gnperiod) : 0.0,
                static_cast<unsigned long long>(g_glate), static_cast<unsigned long long>(g_gbad), static_cast<unsigned long long>(g_gswapped));
    if (g_gsub != nullptr) {  // (RAC1_WIIU_GPU_TIME=2)
        tm_say("[gpu-world] ms a TV frame (passes a frame, the CP's gap ms):");
        for (int k = 0; k < kSubKinds; ++k) {
            tm_say(" %s %.2f (%.1f, gap %.2f),", kSubName[k], g_gsub_ms[k] / n, static_cast<double>(g_gsub_cnt[k]) / n, g_gsub_gap[k] / n);
            if (g_gsub_ms[k] / n >= 0.3) {
                std::snprintf(b, sizeof b, "   %-19.19s %6.1f", kSubName[k], g_gsub_ms[k] / n);
                menu.emplace_back(b);
            }
            g_gsub_ms[k] = g_gsub_gap[k] = 0.0;
            g_gsub_cnt[k] = 0;
        }
        tm_say(" %llu frames past %d marks\n", static_cast<unsigned long long>(g_gsub_over), kSubMax);
        g_gsub_over = 0;
        tm_say("[gpu-2d] ms a TV frame (marks a frame):");
        for (int k = 0; k < kSub2d; ++k) {
            if (g_g2d_cnt[k] != 0) tm_say(" %s %.2f (%.1f),", kSub2dName[k], g_g2d_ms[k] / n, static_cast<double>(g_g2d_cnt[k]) / n);
            g_g2d_ms[k] = 0.0, g_g2d_cnt[k] = 0;
        }
        tm_say("\n");
        tm_say("[gpu-sky] the sky's pass 1 by batch, ms a TV frame:");
        for (int j = 0; j < kSkyMarks; ++j) {
            if (g_gsky_ms[j] != 0.0) tm_say(" %.2f", g_gsky_ms[j] / n);
            g_gsky_ms[j] = 0.0;
        }
        tm_say("\n");
    }
    g_gbusy = g_ggap = 0.0;
    g_gn = g_gnperiod = g_glate = g_gswapped = 0;
}

// (Gx2Perf::hiz, 2026-10-28) a depth buffer's hierarchical Z: WHB makes the TV's and the GamePad's without its buffer (HTILE: no
// hierarchical culling, no compressed depth, no fast clear); its memory (MEM2) made at the first frame on and kept, the buffer's
// registers set each frame as the switch says (WHB's acquire may make them again), before the frame's clears
struct HizMem {
    const GX2DepthBuffer* db = nullptr;
    void* mem = nullptr;
    uint32_t size = 0;
};
HizMem g_hiz[3];  // (the TV's, the GamePad's, the scaled 3D's: RAC1_WIIU_3D_SCALE)
void hiz_apply(GX2DepthBuffer* db) {
    if (db == nullptr) return;
    HizMem* h = nullptr;
    for (HizMem& m : g_hiz)
        if (m.db == db || (h == nullptr && m.db == nullptr)) h = &m;
    if (h == nullptr) return;
    h->db = db;
    if (rac1::g_gx2_perf.hiz && (db->hiZPtr == nullptr || db->hiZPtr != h->mem)) {
        uint32_t size = 0, align = 0;
        GX2CalcDepthBufferHiZInfo(db, &size, &align);
        if (h->mem == nullptr || h->size < size) {
            if (h->mem != nullptr) MEMFreeToDefaultHeap(h->mem);
            h->mem = size != 0 ? MEMAllocFromDefaultHeapEx(size, std::max<uint32_t>(align, 64)) : nullptr;
            h->size = h->mem != nullptr ? size : 0;
            if (h->mem != nullptr) DCFlushRange(h->mem, size);  // (no CPU line of it written back over the GPU's)
            std::printf("[gpu] hierarchical Z for the %u x %u depth buffer: %u KB (align %u)%s\n", db->surface.width, db->surface.height, size / 1024, align,
                        h->mem != nullptr ? "" : ": no memory, off");
        }
        if (h->mem == nullptr) {
            rac1::g_gx2_perf.hiz = false;
            return;
        }
        db->hiZPtr = h->mem;
        db->hiZSize = h->size;
    }
    if (db->hiZPtr != nullptr && db->hiZPtr == h->mem) GX2InitDepthBufferHiZEnable(db, rac1::g_gx2_perf.hiz ? TRUE : FALSE);
}
}  // namespace

namespace {
// ((2026-10-28, the GPU's time: the world's pixels) RAC1_WIIU_3D_SCALE / the debug menu's "3D resolution": the TV's 3D - the sky, the world,
// the mobys - drawn into a colour and a depth buffer that much smaller (the TV's sides times the scale; its own hierarchical Z), then drawn
// over the TV's frame by shaders/wiiu_blit.gsh (a quad, bilinear) before the 2D, which stays at the TV's resolution; the GamePad's copy
// (RAC1_WIIU_GAMEPAD=1) and the shots copy the TV's buffer after it. Its memory: inside the TV's depth buffer (MEM1, WHB's - unused by the
// TV's 3D then: nothing else reads or writes it between the frame's clear and the upscale; the depth caches flushed around it) as far as it
// fits there (RAC1_WIIU_3D_MEM1, on: 1280 x 720 both buffers, 1440 x 810 the colour alone), the rest in MEM2. (g_menu_vpscale, the
// frame's share, is another thing: the frame drawn smaller inside the TV's buffer, not scaled up.) 1: the 3D drawn into the TV's buffer
struct Scaled3d {
    bool ok = false;
    float scale = 1.0f;
    const void* tv_depth = nullptr;  // (the TV's depth image the buffers were placed against: WHB's acquire may make it again)
    GX2ColorBuffer cb{};
    GX2DepthBuffer db{};
    GX2Texture tex{};                // (the colour buffer's image, sampled by the upscale)
    void* own_c = nullptr;           // (MEM2 allocations; nullptr: inside the TV's depth buffer)
    void* own_d = nullptr;
} g_s3;
WHBGfxShaderGroup g_blit{};
bool g_blit_ok = false, g_blit_tried = false;
uint32_t g_blit_loc = 0;
GX2Sampler g_blit_sampler{};
float* g_blit_vb = nullptr;  // [8][4 corners][x, y, u, v], MEM2 (cycled across blits and overlapped frames)
uint32_t g_blit_half = 0;
GX2Texture g_movie_tex{};
bool g_movie_active = false;
uint64_t g_movie_tex_serial = 0;
void movie_tex_free() {
    if (g_movie_tex.surface.image != nullptr) {
        // (the foreground given back, the GPU is idle and GX2 the menu's: asked then, it writes at no address - the program ended by a
        // fault when it was closed with a film or a picture of the boot on the screen)
        if (g_foreground) GX2DrawDone();
        MEMFreeToDefaultHeap(g_movie_tex.surface.image);
    }
    g_movie_tex = GX2Texture{};
    g_movie_active = false;
    g_movie_tex_serial = 0;
}
void s3_free() {
    if (g_s3.own_c != nullptr) MEMFreeToDefaultHeap(g_s3.own_c);
    if (g_s3.own_d != nullptr) MEMFreeToDefaultHeap(g_s3.own_d);
    g_s3 = Scaled3d{};
}
// the upscale's shaders (shaders/wiiu_blit.gsh), sampler and corners, made at the first use; false: not there (the 3D drawn at the TV's size)
bool blit_ready() {
    if (g_blit_tried) return g_blit_ok;
    g_blit_tried = true;
    const std::vector<uint8_t> gsh = read_file("shaders/wiiu_blit.gsh");
    if (gsh.empty() || !WHBGfxLoadGFDShaderGroup(&g_blit, 0, gsh.data())) {
        std::printf("[gpu] shaders/wiiu_blit.gsh not loaded: the 3D drawn at the TV's resolution (RAC1_WIIU_3D_SCALE)\n");
        g_blit = WHBGfxShaderGroup{};
        return false;
    }
    bool loc = false;
    for (uint32_t i = 0; i < g_blit.pixelShader->samplerVarCount; ++i)
        if (std::strcmp(g_blit.pixelShader->samplerVars[i].name, "u_tex") == 0) {
            g_blit_loc = g_blit.pixelShader->samplerVars[i].location;
            loc = true;
        }
    g_blit_vb = static_cast<float*>(MEMAllocFromDefaultHeapEx(8 * 4 * 4 * sizeof(float), GX2_VERTEX_BUFFER_ALIGNMENT));
    if (!loc || g_blit_vb == nullptr || !WHBGfxInitShaderAttribute(&g_blit, "a_pos", 0, 0, GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32) || !WHBGfxInitFetchShader(&g_blit)) {
        std::printf("[gpu] shaders/wiiu_blit.gsh: sampler %d, memory %d: the 3D drawn at the TV's resolution\n", loc, g_blit_vb != nullptr);
        return false;
    }
    GX2InitSampler(&g_blit_sampler, GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_XY_FILTER_MODE_LINEAR);
    g_blit_ok = true;
    return true;
}
// the scaled 3D's buffers for `scale` beside the TV's (made again when the scale or the TV's depth buffer changes); nullptr: the 3D drawn
// into the TV's buffers (scale 1, no upscale shaders, no memory). Called after the frame before's GPU work was waited for: freeing is safe
Scaled3d* s3_get(float scale, const GX2ColorBuffer* tv, GX2DepthBuffer* tvdb) {
    if (scale > 0.99f || tv == nullptr || tvdb == nullptr || !blit_ready()) {
        if (g_s3.ok) s3_free();
        return nullptr;
    }
    if (g_s3.ok && g_s3.scale == scale && g_s3.tv_depth == tvdb->surface.image) return &g_s3;
    s3_free();
    static const bool mem1 = std::getenv("RAC1_WIIU_3D_MEM1") == nullptr || std::atoi(std::getenv("RAC1_WIIU_3D_MEM1")) != 0;
    const uint32_t w = std::max(64u, static_cast<uint32_t>(static_cast<float>(tv->surface.width) * scale + 0.5f) & ~1u);
    const uint32_t h = std::max(64u, static_cast<uint32_t>(static_cast<float>(tv->surface.height) * scale + 0.5f) & ~1u);
    auto surface = [&](GX2Surface& sf, GX2SurfaceFormat format, GX2SurfaceUse use) {
        sf = GX2Surface{};
        sf.dim = GX2_SURFACE_DIM_TEXTURE_2D;
        sf.width = w;
        sf.height = h;
        sf.depth = 1;
        sf.mipLevels = 1;
        sf.format = format;
        sf.aa = GX2_AA_MODE1X;
        sf.use = use;
        sf.tileMode = GX2_TILE_MODE_DEFAULT;
        GX2CalcSurfaceSizeAndAlignment(&sf);
    };
    GX2Surface& cs = g_s3.cb.surface;
    GX2Surface& ds = g_s3.db.surface;
    surface(cs, tv->surface.format, static_cast<GX2SurfaceUse>(GX2_SURFACE_USE_TEXTURE | GX2_SURFACE_USE_COLOR_BUFFER));
    surface(ds, tvdb->surface.format, GX2_SURFACE_USE_DEPTH_BUFFER);
    // the images: inside the TV's depth buffer while they fit (aligned), else MEM2
    auto* base = static_cast<uint8_t*>(tvdb->surface.image);
    uintptr_t at = reinterpret_cast<uintptr_t>(base), end = at + tvdb->surface.imageSize;
    auto place = [&](GX2Surface& sf, void*& own) {
        const uintptr_t p = (at + sf.alignment - 1) & ~static_cast<uintptr_t>(sf.alignment - 1);
        if (mem1 && base != nullptr && p + sf.imageSize <= end) {
            sf.image = reinterpret_cast<void*>(p);
            at = p + sf.imageSize;
            return true;
        }
        own = MEMAllocFromDefaultHeapEx(sf.imageSize, static_cast<int>(sf.alignment));
        sf.image = own;
        return own != nullptr;
    };
    if (!place(cs, g_s3.own_c) || !place(ds, g_s3.own_d)) {
        std::printf("[gpu] the 3D at %u x %u: no memory, drawn at the TV's resolution\n", w, h);
        s3_free();
        return nullptr;
    }
    g_s3.cb.viewMip = 0;
    g_s3.cb.viewFirstSlice = 0;
    g_s3.cb.viewNumSlices = 1;
    GX2InitColorBufferRegs(&g_s3.cb);
    g_s3.db.viewMip = 0;
    g_s3.db.viewFirstSlice = 0;
    g_s3.db.viewNumSlices = 1;
    g_s3.db.depthClear = 1.0f;
    g_s3.db.stencilClear = 0;
    GX2InitDepthBufferRegs(&g_s3.db);
    GX2Texture& t = g_s3.tex;
    t = GX2Texture{};
    t.surface = cs;
    t.viewFirstMip = 0;
    t.viewNumMips = 1;
    t.viewFirstSlice = 0;
    t.viewNumSlices = 1;
    t.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
    GX2InitTextureRegs(&t);
    g_s3.ok = true;
    g_s3.scale = scale;
    g_s3.tv_depth = tvdb->surface.image;
    std::printf("[gpu] the 3D at %u x %u (scale %.3f of %u x %u), upscaled: colour %u KB in %s, depth %u KB in %s\n", w, h, scale, tv->surface.width,
                tv->surface.height, cs.imageSize / 1024, g_s3.own_c == nullptr ? "MEM1 (the TV's depth buffer)" : "MEM2", ds.imageSize / 1024,
                g_s3.own_d == nullptr ? "MEM1 (the TV's depth buffer)" : "MEM2");
    return &g_s3;
}
// `t` drawn on a colour buffer by shaders/wiiu_blit.gsh (blit_ready): `c` a strip's four corners, top left, top right, bottom left, bottom right,
// each x, y (clip space), u, v; the buffers bound, no depth, no blending after it, as the 3D's backends leave them
void quad_draw(const GX2Texture& t, const GX2ColorBuffer* cb, GX2DepthBuffer* db, const float (&c)[16]) {
    float* q = g_blit_vb + 16 * g_blit_half;
    g_blit_half = (g_blit_half + 1u) & 7u;
    std::memcpy(q, c, sizeof c);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, q, sizeof c);
    GX2SetColorBuffer(cb, GX2_RENDER_TARGET_0);
    if (db != nullptr) GX2SetDepthBuffer(db);
    GX2SetViewport(0.0f, 0.0f, static_cast<float>(cb->surface.width), static_cast<float>(cb->surface.height), 0.0f, 1.0f);
    GX2SetScissor(0, 0, cb->surface.width, cb->surface.height);
    GX2SetDepthOnlyControl(FALSE, FALSE, GX2_COMPARE_FUNC_ALWAYS);
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
    const auto none = static_cast<GX2ChannelMask>(0);
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA, none, none, none, none, none, none, none);
    GX2SetShaderMode(g_blit.vertexShader->mode);
    GX2SetFetchShader(&g_blit.fetchShader);
    GX2SetVertexShader(g_blit.vertexShader);
    GX2SetPixelShader(g_blit.pixelShader);
    GX2SetPixelTexture(&t, g_blit_loc);
    GX2SetPixelSampler(&g_blit_sampler, g_blit_loc);
    GX2SetAttribBuffer(0, sizeof c, 4 * sizeof(float), q);
    GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_STRIP, 4, 0, 1);
    GX2SetShaderMode(GX2_SHADER_MODE_UNIFORM_REGISTER);
}
// the scaled 3D's frame `src` (on its buffers) drawn over the TV's frame `dst` (on `tv`), bilinear; the TV's buffers bound after it
void s3_blit(const GX2ColorBuffer* tv, GX2DepthBuffer* tvdb, const rac1::gs::Viewport& src, const rac1::gs::Viewport& dst) {
    // (the 3D's pixels out of the colour cache, the texture cache emptied over them; its depth out of the depth cache - the TV's depth
    // buffer, whose memory it may be, is cleared by the next frame)
    GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), g_s3.cb.surface.image, g_s3.cb.surface.imageSize);
    GX2Invalidate(GX2_INVALIDATE_MODE_DEPTH_BUFFER, g_s3.db.surface.image, g_s3.db.surface.imageSize);
    const float sw = static_cast<float>(g_s3.cb.surface.width), sh = static_cast<float>(g_s3.cb.surface.height);
    const float tw = static_cast<float>(tv->surface.width), th = static_cast<float>(tv->surface.height);
    // (the Viewports' y from the bottom; the buffers' rows and GX2's from the top)
    const float u0 = static_cast<float>(src.x) / sw, u1 = static_cast<float>(src.x + src.w) / sw;
    const float v0 = (sh - static_cast<float>(src.y + src.h)) / sh, v1 = (sh - static_cast<float>(src.y)) / sh;
    const float x0 = static_cast<float>(dst.x) / tw * 2.0f - 1.0f, x1 = static_cast<float>(dst.x + dst.w) / tw * 2.0f - 1.0f;
    const float y0 = 1.0f - (th - static_cast<float>(dst.y + dst.h)) / th * 2.0f, y1 = 1.0f - (th - static_cast<float>(dst.y)) / th * 2.0f;
    const float c[16] = {x0, y0, u0, v0, x1, y0, u1, v0, x0, y1, u0, v1, x1, y1, u1, v1};  // (a strip: top left, top right, bottom left, bottom right)
    quad_draw(g_s3.tex, tv, tvdb, c);
}
// the TV's finished picture on the GamePad's colour buffer, as a texture: where something goes over it there (wiiu_pad_chat.h), in place of
// GX2CopyColorBufferToScanBuffer's copy of it to the GamePad's screen. False: no shader for it
bool tv_on_pad() {
    if (!blit_ready()) return false;
    static GX2Texture tex{};
    const GX2Surface& tv = WHBGfxGetTVColourBuffer()->surface;
    if (tex.surface.image != tv.image || tex.surface.width != tv.width) {
        tex = GX2Texture{};
        tex.surface = tv;
        tex.viewNumMips = 1;
        tex.viewNumSlices = 1;
        tex.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
        GX2InitTextureRegs(&tex);
    }
    GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), tv.image, tv.imageSize);
    static constexpr float whole[16] = {-1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, -1.0f, -1.0f, 0.0f, 1.0f, 1.0f, -1.0f, 1.0f, 1.0f};
    quad_draw(tex, WHBGfxGetDRCColourBuffer(), WHBGfxGetDRCDepthBuffer(), whole);
    return true;
}
void pad_button_draw() {
    float corners[16];
    if (const GX2Texture* t = blit_ready() ? rac1::pad_chat_button(corners) : nullptr) quad_draw(*t, WHBGfxGetDRCColourBuffer(), WHBGfxGetDRCDepthBuffer(), corners);
}
// the picture that is the whole frame: a movie's, or one of the boot's (the memory card's message, the copyright)
const std::vector<uint8_t>* whole_picture(int& w, int& h, uint64_t& serial) {
    if (g_ending) return nullptr;
    if (const std::vector<uint8_t>* movie = rac1::movie_hw_shown(w, h)) {
        serial = rac1::movie_hw_shown_serial();
        return movie;
    }
    return rac1::boot_picture_host(w, h, serial);
}
// ... uploaded to `g_movie_tex` once per host frame (after the previous frame's GPU commands finished)
void movie_sync() {
    int mw = 0, mh = 0;
    uint64_t serial = 0;
    const std::vector<uint8_t>* movie_rgba = whole_picture(mw, mh, serial);
    if (movie_rgba == nullptr || mw <= 0 || mh <= 0 || movie_rgba->size() < static_cast<size_t>(mw) * static_cast<size_t>(mh) * 4) {
        if (g_movie_tex.surface.image != nullptr) movie_tex_free();
        g_movie_active = false;
        return;
    }
    if (!blit_ready()) {
        g_movie_active = false;
        return;
    }
    if (g_movie_tex.surface.image == nullptr ||
        g_movie_tex.surface.width != static_cast<uint32_t>(mw) ||
        g_movie_tex.surface.height != static_cast<uint32_t>(mh)) {
        movie_tex_free();
        g_movie_tex = GX2Texture{};
        GX2Surface& sf = g_movie_tex.surface;
        sf.dim = GX2_SURFACE_DIM_TEXTURE_2D;
        sf.width = static_cast<uint32_t>(mw);
        sf.height = static_cast<uint32_t>(mh);
        sf.depth = 1;
        sf.mipLevels = 1;
        sf.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
        sf.aa = GX2_AA_MODE1X;
        sf.use = GX2_SURFACE_USE_TEXTURE;
        sf.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
        GX2CalcSurfaceSizeAndAlignment(&sf);
        const uint32_t align = std::max<uint32_t>(sf.alignment, 64u);
        sf.image = MEMAllocFromDefaultHeapEx(sf.imageSize, static_cast<int>(align));
        if (sf.image == nullptr) {
            g_movie_active = false;
            return;
        }
        g_movie_tex.viewFirstMip = 0;
        g_movie_tex.viewNumMips = 1;
        g_movie_tex.viewFirstSlice = 0;
        g_movie_tex.viewNumSlices = 1;
        g_movie_tex.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_1);
        GX2InitTextureRegs(&g_movie_tex);
    }
    if (serial != g_movie_tex_serial) {
        const uint8_t* src = movie_rgba->data();
        uint8_t* dst = static_cast<uint8_t*>(g_movie_tex.surface.image);
        const size_t src_row_bytes = static_cast<size_t>(mw) * 4;
        const size_t dst_row_bytes = static_cast<size_t>(g_movie_tex.surface.pitch) * 4;
        if (dst_row_bytes == src_row_bytes) {
            std::memcpy(dst, src, src_row_bytes * static_cast<size_t>(mh));
        } else {
            for (int y = 0; y < mh; ++y) {
                std::memcpy(dst + static_cast<size_t>(y) * dst_row_bytes, src + static_cast<size_t>(y) * src_row_bytes, src_row_bytes);
            }
        }
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, g_movie_tex.surface.image, static_cast<uint32_t>(dst_row_bytes * static_cast<size_t>(mh)));
        g_movie_tex_serial = serial;
    }
    g_movie_active = true;
}
void movie_blit(const GX2ColorBuffer* cb, GX2DepthBuffer* db, const rac1::gs::Viewport& dst) {
    if (!g_movie_active || g_movie_tex.surface.image == nullptr || !blit_ready()) return;
    const float tw = static_cast<float>(cb->surface.width), th = static_cast<float>(cb->surface.height);
    const int cw = static_cast<int>(static_cast<float>(dst.w) * dst.xscale + 0.5f);
    const int cx = dst.x + (dst.w - cw) / 2;
    const float x0 = static_cast<float>(cx) / tw * 2.0f - 1.0f, x1 = static_cast<float>(cx + cw) / tw * 2.0f - 1.0f;
    const float y0 = 1.0f - (th - static_cast<float>(dst.y + dst.h)) / th * 2.0f, y1 = 1.0f - (th - static_cast<float>(dst.y)) / th * 2.0f;
    const float c[16] = {x0, y0, 0.0f, 0.0f, x1, y0, 1.0f, 0.0f, x0, y1, 0.0f, 1.0f, x1, y1, 1.0f, 1.0f};
    quad_draw(g_movie_tex, cb, db, c);
}

// ((2026-12-26) the picture kept) On the PS2 the pause menu's start and the Vendor's screens store the frame buffer (0x2a0f18) and put it back
// under every frame of theirs (0x2a0fc8); the PC keeps its window's picture (orig_main.cpp FrozenFrame, ScenePicture). Here the TV's colour buffer
// still holds the frame before when theirs begins: copied by the GPU then, once, at its own size, and drawn first in each of their frames
struct Kept {
    GX2Texture tex{};  // (laid out as the TV's colour buffer; made at the first menu, kept)
    bool valid = false;
};
Kept g_kept;
int g_back_before = kBackNone;                      // (the frame before's)
bool g_kept_under = false;                          // (the frame before had the multiplayer's pages over it: the kept picture is that frame's without them)
const GX2ColorBuffer* g_drawn_cb = nullptr;         // (the buffers draw_frame draws on, for the 2D's picture primitive)
GX2DepthBuffer* g_drawn_db = nullptr;
// the TV's picture as the frame before left it; the TV's context set again after it
void kept_take(const GX2ColorBuffer* tv) {
    GX2Surface& s = g_kept.tex.surface;
    const GX2Surface& c = tv->surface;
    if (s.image != nullptr && (s.width != c.width || s.height != c.height || s.format != c.format || s.tileMode != c.tileMode)) {
        GX2DrawDone();
        MEMFreeToDefaultHeap(s.image);
        s.image = nullptr;
    }
    g_kept.valid = false;
    if (s.image == nullptr) {
        g_kept.tex = GX2Texture{};
        s.dim = GX2_SURFACE_DIM_TEXTURE_2D;
        s.width = c.width;
        s.height = c.height;
        s.depth = 1;
        s.mipLevels = 1;
        s.format = c.format;
        s.aa = GX2_AA_MODE1X;
        s.use = GX2_SURFACE_USE_TEXTURE;
        s.tileMode = c.tileMode;
        g_kept.tex.viewNumMips = 1;
        g_kept.tex.viewNumSlices = 1;
        g_kept.tex.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
        GX2CalcSurfaceSizeAndAlignment(&s);
        GX2InitTextureRegs(&g_kept.tex);
        s.image = MEMAllocFromDefaultHeapEx(s.imageSize, static_cast<int32_t>(s.alignment));
        if (s.image == nullptr) return;
        GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_TEXTURE), s.image, s.imageSize);
    }
    GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), c.image, c.imageSize);
    GX2CopySurface(&c, 0, 0, &s, 0, 0);
    GX2Invalidate(static_cast<GX2InvalidateMode>(GX2_INVALIDATE_MODE_COLOR_BUFFER | GX2_INVALIDATE_MODE_TEXTURE), s.image, s.imageSize);
    GX2SetContextState(WHBGfxGetTVContextState());
    g_kept.valid = true;
}
void kept_draw(const GX2ColorBuffer* cb, GX2DepthBuffer* db) {
    if (!g_kept.valid || cb == nullptr || !blit_ready()) return;
    static constexpr float whole[16] = {-1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, -1.0f, -1.0f, 0.0f, 1.0f, 1.0f, -1.0f, 1.0f, 1.0f};
    quad_draw(g_kept.tex, cb, db, whole);
}
// ((2026-12-26) a picture of the game's own sent whole into the frame - the credits' slides, every frame of theirs: mrp_chain.h
// MrpChainInput::scr_read, its pixels read from the GS's local memory) over the frame's 4:3 area, bilinear, as the PC's (orig_main.cpp
// ScenePicture::draw). Written when it is another one (gs::TexImage::id)
struct Slide {
    GX2Texture tex{};
    uint64_t id = 0;
};
Slide g_slide;
void slide_draw(const rac1::gs::TexImage& img, const rac1::gs::Viewport& dst, const GX2ColorBuffer* cb, GX2DepthBuffer* db) {
    const uint32_t w = static_cast<uint32_t>(std::max(img.w, 0)), h = static_cast<uint32_t>(std::max(img.h, 0));
    if (w == 0 || h == 0 || img.px.size() < static_cast<size_t>(w) * h || cb == nullptr || !blit_ready()) return;
    GX2Surface& s = g_slide.tex.surface;
    if (s.image != nullptr && (s.width != w || s.height != h)) {
        GX2DrawDone();
        MEMFreeToDefaultHeap(s.image);
        g_slide = Slide{};
    }
    if (s.image == nullptr) {
        g_slide = Slide{};
        s.dim = GX2_SURFACE_DIM_TEXTURE_2D;
        s.width = w;
        s.height = h;
        s.depth = 1;
        s.mipLevels = 1;
        s.format = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
        s.aa = GX2_AA_MODE1X;
        s.use = GX2_SURFACE_USE_TEXTURE;
        s.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
        GX2CalcSurfaceSizeAndAlignment(&s);
        g_slide.tex.viewNumMips = 1;
        g_slide.tex.viewNumSlices = 1;
        g_slide.tex.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_1);
        s.image = MEMAllocFromDefaultHeapEx(s.imageSize, static_cast<int32_t>(std::max<uint32_t>(s.alignment, 64u)));
        if (s.image == nullptr) return;
        GX2InitTextureRegs(&g_slide.tex);
        std::printf("[wiiu] a picture of %u x %u sent into the frame (the credits' slides)\n", w, h);
    }
    if (img.id == 0 || img.id != g_slide.id) {
        rac1::gx2_wait_frame_before();  // (the GPU may still read the one before)
        // (gs_memory.cpp picture_ct32's words, red in their low byte; the texture's bytes red first)
        for (uint32_t y = 0; y < h; ++y) {
            const uint32_t* src = img.px.data() + static_cast<size_t>(y) * w;
            uint32_t* out = static_cast<uint32_t*>(s.image) + static_cast<size_t>(y) * s.pitch;
            for (uint32_t x = 0; x < w; ++x) out[x] = __builtin_bswap32(src[x]);
        }
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s.image, s.imageSize);
        g_slide.id = img.id;
    }
    const float tw = static_cast<float>(cb->surface.width), th = static_cast<float>(cb->surface.height);
    const int cw = static_cast<int>(static_cast<float>(dst.w) * dst.xscale + 0.5f), cx = dst.x + (dst.w - cw) / 2;
    const float x0 = static_cast<float>(cx) / tw * 2.0f - 1.0f, x1 = static_cast<float>(cx + cw) / tw * 2.0f - 1.0f;
    const float y0 = 1.0f - (th - static_cast<float>(dst.y + dst.h)) / th * 2.0f, y1 = 1.0f - (th - static_cast<float>(dst.y)) / th * 2.0f;
    const float c[16] = {x0, y0, 0.0f, 0.0f, x1, y0, 1.0f, 0.0f, x0, y1, 0.0f, 1.0f, x1, y1, 1.0f, 1.0f};
    quad_draw(g_slide.tex, cb, db, c);
}
}  // namespace


namespace {
bool g_tm_draw = false;  // (RAC1_WIIU_TIMING: the TV's call timed by backend)
}  // namespace

// orig: (host) see mrp_world_gx2.h (RAC1_WIIU_GPU_TIME=2: the TV's call only)
void rac1::wiiu_gpu_submark(int kind) {
    if (!g_tm_draw || g_gcur < 0 || g_gsub == nullptr) return;
    const int i = g_gsub_n[g_gcur];
    if (i >= kSubMax) {
        if (i == kSubMax) ++g_gsub_over;
        g_gsub_n[g_gcur] = kSubMax + 1;  // (counted once; read as kSubMax)
        return;
    }
    GpuSlot& t = gsub_slot(g_gcur, 0, i);
    GpuSlot& b = gsub_slot(g_gcur, 1, i);
    t.v = ~0ull;
    b.v = ~0ull;
    DCFlushRange(&t, sizeof t);
    DCFlushRange(&b, sizeof b);
    GX2SampleTopGPUCycle(&t.v);
    GX2SampleBottomGPUCycle(&b.v);
    DCFlushRange(&t, sizeof t);
    DCFlushRange(&b, sizeof b);
    g_gsub_kind[g_gcur][i] = static_cast<uint8_t>(kind);
    g_gsub_n[g_gcur] = i + 1;
}

namespace {
// the game's frame on colour buffer `cb`: 4:3, or wider with the widescreen, centred
rac1::gs::Viewport frame_viewport(const GX2ColorBuffer* cb) {
    int w = static_cast<int>(cb->surface.width), h = static_cast<int>(cb->surface.height);
    int left = 0, bottom = 0;
    rac1::g_wiiu_view.rect(left, bottom, w, h);
    rac1::gs::Viewport vp;
    // (testing, RAC1_WIIU_VPSCALE=<0.1..1>: the game's frame drawn that much smaller, centred - the pixels' share of a frame's cost)
    static const float vps_env = std::getenv("RAC1_WIIU_VPSCALE") != nullptr ? std::clamp(static_cast<float>(std::atof(std::getenv("RAC1_WIIU_VPSCALE"))), 0.1f, 1.0f) : 1.0f;
    static bool vps_first = true;
    if (vps_first) g_menu_vpscale = vps_env;  // (the debug menu changes it live)
    vps_first = false;
    const float vps = g_menu_vpscale;
    vp.h = static_cast<int>(static_cast<float>(h) * vps);
    vp.w = vp.h * 4 / 3;
    {  // ((2026-10-28) the widescreen, RAC1_WIIU_WIDE / the debug menu: the 3D in a frame g_view_draw_widen wider than the game's 4:3 -
       // render_proj_x's projection, the host's culling widened the same -, the game's 2D and its projected 3D kept 4:3 in its centre)
        const float wd = rac1::g_wiiu_view.widen(rac1::g_view_draw_widen);
        if (wd > 1.0f) {
            const int w43 = vp.w;
            vp.w = std::min(static_cast<int>(static_cast<float>(w43) * wd + 0.5f), static_cast<int>(static_cast<float>(w) * vps + 0.5f));
            vp.xscale = vp.xscale_3d = static_cast<float>(w43) / static_cast<float>(vp.w);
        } else if (rac1::g_view_mode == 0 && rac1::g_wiiu_view.count == 1) {
            vp.w = static_cast<int>(static_cast<float>(w) * vps + 0.5f);
        }
    }
    vp.hud_shift = g_2d.menu_fbp >= 0 ? 0.0f : rac1::render_view_hud_shift(g_2d.fb_w);  // (a HUD wider than 4:3: its side elements moved, not the menu's)
    if (rac1::g_wiiu_view.count > 1 && vp.w > w) {
        vp.h = w * 3 / 4;
        vp.w = w;
        vp.xscale = vp.xscale_3d = 1.0f;
        vp.hud_shift = 0.0f;
    }
    vp.x = left + (w - vp.w) / 2;
    vp.y = bottom + (h - vp.h) / 2;
    vp.screen_fbp = g_2d.screen_fbp;
    vp.skip_fbp = g_2d.skip_fbp;
    vp.rt_min_fbp = g_2d.menu_fbp;
    vp.cut_3d = g_2d.menu_fbp >= 0;
    vp.sprite_clamp = true;
    vp.hide_edge_slivers = true;
    // ((2026-12-26) the menus' item models: only that there is a drawer - the 2D's build keeps their type-8 primitives, mrp_2d_gx2.cpp calls
    // mrp_moby_gx2_draw_target itself; testing: RAC1_WIIU_MENU_MODELS=0 left out as before)
    static const bool models = std::getenv("RAC1_WIIU_MENU_MODELS") == nullptr || std::atoi(std::getenv("RAC1_WIIU_MENU_MODELS")) != 0;
    if (models && g_mobys_ready) vp.host_3d = [](const rac1::gs::Primitive&, int, int, bool) {};
    // (the frame's picture the Vendor's screens put back, at its place in the 2D)
    if (g_2d.back == kBackVendor)
        vp.screen_picture = [](const rac1::gs::TexImage& img, const rac1::gs::Viewport& v) {
            if (img.px.empty()) kept_draw(g_drawn_cb, g_drawn_db);
            else slide_draw(img, v, g_drawn_cb, g_drawn_db);  // (the credits')
        };
    return vp;
}

// ((2026-12-26) the MRP's mobys go where the game's chain has them (mrp_chain.h MrpChainFrame::moby_mark), as on the PC (orig_main.cpp's
// pre_moby): the effects and the 2D chained before them - flames and pools on the ground, the Vendor's picture put back - under them, the rest
// over them. Testing: RAC1_WIIU_MOBY_ORDER=0 all of it over them, as before)
bool moby_order_on() {
    static const bool on = std::getenv("RAC1_WIIU_MOBY_ORDER") == nullptr || std::atoi(std::getenv("RAC1_WIIU_MOBY_ORDER")) != 0;
    return on && g_2d.have && g_2d.moby_order && g_2d.replica == nullptr && g_mobys_ready && g_menu_draw_mobys;
}
// whether effects (their type-7 ... prims marked fx) are chained before the mobys
bool fx_before_mobys() {
    if (!moby_order_on()) return false;
    const rac1::MrpChainFrame& cf = rac1::mrp_chain_frame();
    if (cf.moby_mark == SIZE_MAX) return false;
    for (size_t i = 0; i < std::min(cf.moby_mark, cf.prims.size()); ++i)
        if (cf.prims[i].fx != 0) return true;
    return false;
}
// the 2D's primitives before the mobys: their end, 0 none (then the 2D is one piece, after them). Not with the 3D drawn smaller
// (RAC1_WIIU_3D_SCALE): its buffers are not the 2D drawer's
size_t moby_order_2d() {
    if (!moby_order_on() || !g_menu_draw_2d || (g_menu_3d_scale < 1.0f && g_2d.back != kBackVendor)) return 0;
    const rac1::MrpChainFrame& cf = rac1::mrp_chain_frame();
    if (cf.moby_mark == SIZE_MAX) return 0;
    for (size_t i = 0; i < std::min(cf.moby_mark, cf.prims.size()); ++i)
        if (cf.prims[i].fx == 0) return cf.moby_mark;
    return 0;
}

// ((2026-12-26) RAC1_WIIU_3D_FIRST, default 1) the chain's reading taken in the middle of the TV's drawing: the mobys' display lists, the sky
// and the world - which read nothing of it - made while core 0 still reads the chain, the reader joined before what the chain gives (the
// effects, the 2D, and their place under or over the mobys). Before, the main thread waited for the whole reading and only then began to
// draw: 4 ms a frame on Kerwan, 11 on Novalis, 27 on Aridia. Only a level's plain frame: with a picture under it (a menu's, the Vendor's, a
// fade's), a movie or the GS replica the order is the old one.
bool g_chain_due = false;  // (this frame's not taken yet)
uint64_t g_fog_last[4] = {};   // (FOGCOL at the last chain's end, for the next one's mobys)
bool g_fog_known[4] = {};

// orig: (host) the frame's chain taken: its reader joined, the effects' vertices and the TV's 2D made from it
void chain_take(bool has_movie, bool tm) {
    auto t = std::chrono::steady_clock::now();
    auto lap = [&](int slot) {
        if (!tm) return;
        g_tm[slot] += ms_since(t);
        t = std::chrono::steady_clock::now();
    };
    const bool due = std::exchange(g_chain_due, false);
    rac1::ctl::mark(rac1::ctl::kCJoin0);
    const uint32_t came = OSGetTick();
    rac1::mrp_chain_join();  // (the frame's chain read on the reader's worker)
    if (due) rac1::mrp_world_wiiu_balance(static_cast<int32_t>(rac1::mrp_chain_read_end() - came) * 1000.0 / OSTimerClockSpeed);
    rac1::ctl::mark(rac1::ctl::kCJoin1);
    rac1::mrp_world_wiiu_chain_joined();  // (its registers kept for the next frame's world)
    g_fog_last[rac1::g_wiiu_view.slot] = rac1::mrp_chain_gs_reg(0x3d);
    g_fog_known[rac1::g_wiiu_view.slot] = true;
    rac1::g_gx2_view.fog_ok = false;  // (this frame's own from here)
    lap(kTmJoin);
    if (!fx_worker_on()) rac1::mrp_fx_wiiu_prepare(rac1::mrp_chain_frame(), rac1::g_gx2_view.vp);
    lap(kTmFxPrep);
    static const int s_2d = std::getenv("RAC1_WIIU_2D") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_2D")) : 2;
    if (!has_movie && g_m2d_ready && g_menu_draw_2d && s_2d == 2) {  // (the part after the mobys; the one before them, seldom there: at its draw)
        const GX2ColorBuffer* tv = WHBGfxGetTVColourBuffer();
        const size_t pre = moby_order_2d();
        if (pre == 0)
            rac1::mrp_2d_gx2_prebuild(rac1::mrp_chain_frame(), tv, g_2d.fb_w, g_2d.fb_h, frame_viewport(tv), 0, SIZE_MAX,
                                      !g_s3.ok && (g_mobys_ready || g_world_ready));  // (draw_frame's z_2d; another then: built again there)
    }
    lap(kTm2dBuild);
    // ((2026-10-31) RAC1_WIIU_FX_WORKER: the effects' prepare handed to the world's worker on core 0 - after the 2D's build, which reads
    // the same chain frame -, waited for before the effects' draws (draw_frame))
    if (fx_worker_on()) {
        std::memcpy(g_fx_vp, rac1::g_gx2_view.vp, sizeof g_fx_vp);
        rac1::mrp_world_wiiu_side_post(fx_prepare_job, nullptr);
    }
    lap(kTmFxPrep);
    rac1::ctl::mark(rac1::ctl::kFx1);
}

// the game's frame (4:3) centred on a colour buffer and its 2D drawn (the test triangle until the game's first frame)
void draw_frame(const GX2ColorBuffer* cb, GX2DepthBuffer* db, bool targets) {
    if (g_movie_active) {
        if (g_world_ready) rac1::mrp_world_wiiu_join();
        movie_blit(cb, db, frame_viewport(cb));
        if (g_tm_draw) gpu_mark(kGm2d);
        return;
    }
    // (testing, RAC1_WIIU_2D: 0 the frame's chain read but nothing of it drawn, 1 the screen's primitives only: no target,
    // 3 the MRP's 3D alone - the world's ties / shrubs and the mobys -: no 2D; the same with the replica's backend)
    static const int s_2d = std::getenv("RAC1_WIIU_2D") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_2D")) : 2;
    if (s_2d == 0) return;
    if (s_2d == 1) targets = false;
    const bool ready = g_2d.replica != nullptr ? g_2d_ready : g_m2d_ready;
    if (!g_2d.have || !ready) {
        if (!g_2d_ready && !g_m2d_ready) draw_test();
        return;
    }
    const int w = static_cast<int>(cb->surface.width), h = static_cast<int>(cb->surface.height);
    const rac1::gs::Viewport vp = frame_viewport(cb);
    // ((2026-10-28) RAC1_WIIU_3D_SCALE, the debug menu's "3D resolution": the TV's 3D drawn smaller and upscaled - Scaled3d above; the
    // GamePad's own drawing never)
    static bool s3_first = true;
    static float s3_gfx_seen = 0.0f;
    if (s3_first) {
        s3_first = false;
        if (!rac1::g_advanced_disabled) s3_gfx_seen = std::clamp(rac1::graphics_render_scale(), 0.25f, 1.0f);
        if (const char* e = std::getenv("RAC1_WIIU_3D_SCALE"); e != nullptr && e[0] != 0) g_menu_3d_scale = std::clamp(static_cast<float>(std::atof(e)), 0.25f, 1.0f);
    }
    if (!rac1::g_advanced_disabled) {
        const float gs = std::clamp(rac1::graphics_render_scale(), 0.25f, 1.0f);
        if (gs != s3_gfx_seen) g_menu_3d_scale = s3_gfx_seen = gs;
    }
    const bool tv = cb != WHBGfxGetDRCColourBuffer();
    g_drawn_cb = cb;
    g_drawn_db = db;
    if ((g_2d.back == kBackMenu && rac1::g_wiiu_view.first) || (g_2d.back == kBackFade && g_kept_under)) kept_draw(cb, db);  // (the frame the menu opened on; the one a fade goes over)
    // (over a kept picture the 3D goes straight onto the TV's frame: the smaller one, put over all of it, would hide the picture)
    const bool over_picture = g_2d.back == kBackMenu || g_2d.back == kBackVendor || g_2d.back == kBackFade;
    Scaled3d* s3 = tv && rac1::g_wiiu_view.count == 1 && !over_picture && (g_mobys_ready || g_world_ready) ? s3_get(g_menu_3d_scale, cb, db) : nullptr;
    const GX2ColorBuffer* cb3 = s3 != nullptr ? &s3->cb : cb;  // (the 3D's buffers and frame)
    GX2DepthBuffer* db3 = s3 != nullptr ? &s3->db : db;
    rac1::gs::Viewport vp3 = s3 != nullptr ? frame_viewport(cb3) : vp;
    if (rac1::g_wiiu_view.count == 2 && rac1::g_wiiu_view.layout == 0 && !over_picture) {
        vp3.h = h;
        vp3.y = 0;
        vp3.xscale_3d = 1.5f;
    }
    {  // (2026-10-28, the GPU's time: the buffers the picture draws into, once on the log - sizes, formats, AA, tiling, hierarchical Z)
        static bool told[2] = {false, false};
        const int which = cb == WHBGfxGetTVColourBuffer() ? 0 : 1;
        if (!told[which]) {
            told[which] = true;
            const GX2Surface& c = cb->surface;
            std::printf("[gpu] the %s's colour buffer %u x %u, format %#x, aa %d, tile mode %d, %u KB; ", which == 0 ? "TV" : "GamePad", c.width, c.height,
                        static_cast<unsigned>(c.format), static_cast<int>(c.aa), static_cast<int>(c.tileMode), c.imageSize / 1024);
            if (db != nullptr)
                std::printf("depth %u x %u, format %#x, aa %d, tile mode %d, %u KB, hierarchical Z %s; ", db->surface.width, db->surface.height,
                            static_cast<unsigned>(db->surface.format), static_cast<int>(db->surface.aa), static_cast<int>(db->surface.tileMode), db->surface.imageSize / 1024,
                            db->hiZPtr != nullptr ? "buffer there" : "none");
            std::printf("the game's frame %d x %d at %d, %d (%.0f%% of the buffer's pixels)\n", vp.w, vp.h, vp.x, vp.y,
                        100.0 * vp.w * vp.h / (static_cast<double>(w) * h));
        }
    }
    // the 3D under the 2D: the depth cleared once (the world and the mobys share it), the world's ties / shrubs, then the mobys.
    // (testing, RAC1_WIIU_ZCLEAR=0: the depth not cleared here - WHBGfxClearColor clears it too, when called before)
    static const bool zclear = std::getenv("RAC1_WIIU_ZCLEAR") == nullptr || std::atoi(std::getenv("RAC1_WIIU_ZCLEAR")) != 0;
    if (s3 != nullptr) {
        // (the scaled 3D's buffers cleared - black, as WHBGfxClearColor the TV's, and the far depth -, after the TV's depth buffer's lines
        // are out of the depth cache: its memory may hold them)
        if (g_s3.own_c == nullptr || g_s3.own_d == nullptr) GX2Invalidate(GX2_INVALIDATE_MODE_DEPTH_BUFFER, db->surface.image, db->surface.imageSize);
        hiz_apply(db3);
        GX2ClearColor(&s3->cb, 0.0f, 0.0f, 0.0f, 1.0f);
        GX2ClearDepthStencilEx(db3, 1.0f, 0, GX2_CLEAR_FLAGS_DEPTH);
        if (GX2ContextState* ctx = WHBGfxGetTVContextState()) GX2SetContextState(ctx);
    }
    // ((2026-10-28) Gx2Perf::zclear2 off: the debug menu's - WHBGfxClearColor's clear alone)
    else if (db != nullptr && zclear && rac1::g_gx2_perf.zclear2 && (g_mobys_ready || g_world_ready)) {
        GX2ClearDepthStencilEx(db, 1.0f, 0, GX2_CLEAR_FLAGS_DEPTH);
        // (the clear changes the GPU's state: the context of `cb` set again, the TV's or the GamePad's)
        GX2ContextState* ctx = cb == WHBGfxGetTVColourBuffer() ? WHBGfxGetTVContextState() : WHBGfxGetDRCContextState();
        if (ctx != nullptr) GX2SetContextState(ctx);
    }
    if (g_tm_draw) gpu_mark(kGmZclear);  // (the TV's call: the GPU's marks, gpu_mark)
    // ((2026-10-28) Gx2Perf::flush: the commands so far sent to the GPU at each pass's end - the clears before the world's worker's join, the
    // sky before the world's draws are made, ...: GX2 sent a frame's commands at its end, the GPU idle meanwhile ("[gpu]" idle between frames
    // 9-43 ms, the frame's making on the CPU))
    rac1::gx2_flush(1);
    auto dt = std::chrono::steady_clock::now();
    auto dlap = [&](int slot) {
        if (!g_tm_draw) return;
        g_tm[slot] += ms_since(dt);
        dt = std::chrono::steady_clock::now();
    };
    // ((2026-11-02) RAC1_WIIU_MOBY_DL) the TV's mobys recorded into display lists before the world's join - the main thread's wait for the
    // world's second half -, called below where they are drawn (mrp_moby_gx2_record: the GPU's order the same; not recorded: drawn there)
    bool moby_dl = false, moby_dl_shadows = false;
    if (g_world_ready && g_mobys_ready && g_menu_draw_mobys && cb == WHBGfxGetTVColourBuffer()) {
        rac1::mrp_moby_gx2_debug_frame(g_2d.game_frame);
        moby_dl_shadows = db3 != nullptr && rac1::mrp_world_gx2_shadows_wanted();
        moby_dl = rac1::mrp_moby_gx2_record(cb3, db3, vp3, moby_dl_shadows);
        dlap(kTmMobys);
    }
    if (g_world_ready) {
        if (g_tm_draw) rac1::ctl::mark(rac1::ctl::kDJoin0);  // ((2026-10-30) the cores' timeline: the TV's call)
        rac1::mrp_world_wiiu_join();  // (the frame's preparation's second half, on its worker core)
        if (g_chain_due) rac1::mrp_world_wiiu_urgent(false);
        if (g_tm_draw) rac1::ctl::mark(rac1::ctl::kDJoin1);
        dlap(kTmWorldJoin);
        rac1::mrp_world_gx2_debug_frame(g_2d.game_frame);
        // the sky first (MRP_LITE.md phase 5): no depth test nor writes, the depth's hierarchical Z untouched
        rac1::mrp_world_gx2_draw_sky(cb3, db3, vp3);
        if (g_tm_draw) gpu_mark(kGmSky);
        rac1::gx2_flush(1);
        dlap(kTmSky);
        // (RAC1_NATIVE_WORLD=draw: the engine's world in its place, wiiu_native_world.h; refused or off: the port's)
        if (!rac1::wiiu_native_world_draw(cb3, db3, vp3, tv)) rac1::mrp_world_gx2_draw(cb3, db3, vp3);
        if (g_tm_draw) gpu_mark(kGmWorld);
        rac1::gx2_flush(1);
        dlap(kTmWorld);
    }
    if (g_chain_due) {  // (RAC1_WIIU_3D_FIRST: chain_take)
        chain_take(false, g_tm_draw);
        dt = std::chrono::steady_clock::now();
    }
    // ((2026-12-26) what the chain draws before its mobys, moby_order_on)
    const bool pre_fx = g_world_ready && fx_before_mobys();
    if (pre_fx) {
        rac1::mrp_world_wiiu_side_join();  // (RAC1_WIIU_FX_WORKER: the effects' prepare done on core 0)
        rac1::mrp_world_gx2_draw_fx(cb3, db3, vp3, 0);
    }
    // ((2026-12-26) the 2D Z-tested as the PC's against this frame's 3D, drawn into the picture's own depth buffer - mrp_2d_gx2_draw's `depth`:
    // not with the smaller 3D, whose buffers lie in it)
    const bool z_2d = s3 == nullptr && db != nullptr && (g_mobys_ready || g_world_ready);
    const size_t pre_moby = s_2d != 3 ? moby_order_2d() : 0;
    if (pre_moby != 0) rac1::mrp_2d_gx2_draw(rac1::mrp_chain_frame(), cb, g_2d.fb_w, g_2d.fb_h, vp, targets, 0, pre_moby, z_2d);
    if (g_mobys_ready && g_menu_draw_mobys) {
        if (!moby_dl) rac1::mrp_moby_gx2_debug_frame(g_2d.game_frame);
        // ((2026-10-30) RAC1_WIIU_SHADOWS_GPU: the drop shadows drawn by the GPU between the first chain's mobys and the deferred ones,
        // as the game chains them - the casters drawn over their own shadow)
        const bool shadows = moby_dl ? moby_dl_shadows : g_world_ready && db3 != nullptr && rac1::mrp_world_gx2_shadows_wanted();
        if (!moby_dl || !rac1::mrp_moby_gx2_call(shadows ? 1 : 0)) rac1::mrp_moby_gx2_draw(cb3, db3, vp3, shadows ? 1 : 0);
        if (g_tm_draw) gpu_mark(kGmMobys);
        if (shadows) {
            const bool drew = rac1::mrp_world_gx2_draw_shadows(cb3, db3, vp3);
            if (g_tm_draw && drew) gpu_mark(kGmShadows);
            if (!moby_dl || !rac1::mrp_moby_gx2_call(2)) rac1::mrp_moby_gx2_draw(cb3, db3, vp3, 2);
            if (g_tm_draw) gpu_mark(kGmMobys2);
        }
        rac1::gx2_flush(1);
        dlap(kTmMobys);
    }
    if (g_tm_draw) rac1::ctl::mark(rac1::ctl::kSideJ0);
    rac1::mrp_world_wiiu_side_join();  // ((2026-10-31) RAC1_WIIU_FX_WORKER: the effects' prepare done on core 0)
    if (g_tm_draw) rac1::ctl::mark(rac1::ctl::kSideJ1);
    if (g_world_ready) {
        rac1::mrp_world_gx2_draw_fx(cb3, db3, vp3, pre_fx ? 1 : -1);
        if (g_tm_draw) gpu_mark(kGmFx);
        rac1::gx2_flush(1);
        dlap(kTmFx);
    }
    if (s3 != nullptr) {  // (the scaled 3D over the TV's frame, the TV's buffers bound again for the 2D)
        s3_blit(cb, db, vp3, vp);
        if (g_tm_draw) gpu_mark(kGmUpscale);
    }
    if (s_2d == 3) {  // (testing, RAC1_WIIU_TEST_AFTER=1: the test triangle drawn over the mobys, the target checked)
        static const bool test_after = std::getenv("RAC1_WIIU_TEST_AFTER") != nullptr && std::atoi(std::getenv("RAC1_WIIU_TEST_AFTER")) != 0;
        if (test_after) draw_test();
        return;
    }
    // the 2D (the render targets: by the TV's first call per frame), after the world and the mobys
    if (!g_menu_draw_2d) return;  // (the GamePad's debug menu)
    if (g_2d.replica != nullptr) rac1::gs::draw_gx2(*g_2d.replica, cb, g_2d.fb_w, g_2d.fb_h, &vp, targets);
    else rac1::mrp_2d_gx2_draw(rac1::mrp_chain_frame(), cb, g_2d.fb_w, g_2d.fb_h, vp, targets, pre_moby, SIZE_MAX, z_2d);
    if (g_tm_draw) gpu_mark(kGm2d);
    dlap(kTm2d);
}
}  // namespace

namespace {
// (testing, RAC1_WIIU_SHOT=<n>[,<n>...]: the TV's picture of the first host frame at or past those game frames written to
// shot_<n>.ppm on the SD card, copied by the GPU into a linear surface first)
// the shot due at game frame `n` (0: none); each one taken once
uint64_t shot_wanted(uint64_t n) {
    static const char* list = std::getenv("RAC1_WIIU_SHOT");
    static uint64_t taken = 0;  // (the last one taken)
    if (list == nullptr) return 0;
    uint64_t due = 0;
    for (const char* q = list; *q != 0;) {
        char* e = nullptr;
        const unsigned long long v = std::strtoull(q, &e, 10);
        if (e == q) break;
        if (v <= n && v > taken && (due == 0 || v < due)) due = v;
        q = *e == ',' ? e + 1 : e;
    }
    if (due != 0) taken = due;
    return due;
}
void shot(const GX2ColorBuffer* cb, uint64_t n, const char* what = "") {
    GX2Surface lin = cb->surface;
    lin.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    lin.aa = GX2_AA_MODE1X;
    lin.mipLevels = 1;
    lin.mipmaps = nullptr;
    lin.mipmapSize = 0;
    lin.swizzle = 0;
    GX2CalcSurfaceSizeAndAlignment(&lin);
    lin.image = std::aligned_alloc(lin.alignment, (lin.imageSize + lin.alignment - 1) / lin.alignment * lin.alignment);
    if (lin.image == nullptr) return;
    DCFlushRange(lin.image, lin.imageSize);
    GX2CopySurface(&cb->surface, 0, 0, &lin, 0, 0);
    GX2DrawDone();
    DCInvalidateRange(lin.image, lin.imageSize);
    char path[64];
    std::snprintf(path, sizeof path, "shot_%llu%s.ppm", static_cast<unsigned long long>(n), what);
    if (std::FILE* f = std::fopen(path, "wb")) {
        // (RAC1_WIIU_SHOT_HALF: the TV's at half the width and height, a quarter of the bytes to fetch)
        const uint32_t part = std::getenv("RAC1_WIIU_SHOT_HALF") != nullptr && lin.width > 854 ? 2 : 1;
        const uint32_t w = lin.width / part, h = lin.height / part;
        std::fprintf(f, "P6\n%u %u\n255\n", w, h);
        std::vector<uint8_t> row(w * 3);
        for (uint32_t y = 0; y < h; ++y) {
            const uint8_t* src = static_cast<const uint8_t*>(lin.image) + static_cast<size_t>(y) * part * lin.pitch * 4;
            const uint8_t* below = src + static_cast<size_t>(part - 1) * lin.pitch * 4;
            const uint32_t next = (part - 1) * 4;
            for (uint32_t x = 0; x < w; ++x)
                for (uint32_t c = 0; c < 3; ++c) {
                    const uint32_t at = x * part * 4 + c;
                    row[3 * x + c] = static_cast<uint8_t>((src[at] + src[at + next] + below[at] + below[at + next] + 2) / 4);
                }
            std::fwrite(row.data(), 1, row.size(), f);
        }
        std::fclose(f);
        std::printf("[wiiu] gfx: %s written (%ux%u)\n", path, lin.width, lin.height);
    }
    std::free(lin.image);
}
}  // namespace

namespace {
// (testing, RAC1_WIIU_FILM=<game frame>:<count>[:<every>]: the TV's pictures of consecutive host frames from that game frame on, 320 x 180, kept in memory
// and written to film_<game frame>.rgb after the last one; a line of the log for each: its game frame, what it was made of - rac1_wiiu_picture_of -)
void film(const GX2ColorBuffer* cb, uint64_t n) {
    static unsigned long long from = 0, count = 0, every = 1, seen = 0;
    static const bool on = [] {
        const char* e = std::getenv("RAC1_WIIU_FILM");
        return e != nullptr && std::sscanf(e, "%llu:%llu:%llu", &from, &count, &every) >= 2 && count != 0 && count <= 400;
    }();
    constexpr uint32_t kW = 320, kH = 180;
    static std::vector<uint8_t> kept;
    static unsigned long long taken = 0;
    if (!on || n < from || taken >= count || seen++ % std::max(1ull, every) != 0) return;
    static GX2Surface lin{};
    if (lin.image == nullptr) {
        lin = cb->surface;
        lin.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
        lin.aa = GX2_AA_MODE1X;
        lin.mipLevels = 1;
        lin.mipmaps = nullptr;
        lin.mipmapSize = 0;
        lin.swizzle = 0;
        GX2CalcSurfaceSizeAndAlignment(&lin);
        lin.image = std::aligned_alloc(lin.alignment, (lin.imageSize + lin.alignment - 1) / lin.alignment * lin.alignment);
        kept.reserve(static_cast<size_t>(count) * kW * kH * 3);
        if (lin.image == nullptr) taken = count;
        if (lin.image == nullptr) return;
    }
    DCInvalidateRange(lin.image, lin.imageSize);
    GX2CopySurface(&cb->surface, 0, 0, &lin, 0, 0);
    GX2DrawDone();
    DCInvalidateRange(lin.image, lin.imageSize);
    for (uint32_t y = 0; y < kH; ++y) {
        const uint8_t* row = static_cast<const uint8_t*>(lin.image) + static_cast<size_t>((2 * y + 1) * lin.height / (2 * kH)) * lin.pitch * 4;
        for (uint32_t x = 0; x < kW; ++x) {
            const uint8_t* p = row + static_cast<size_t>((2 * x + 1) * lin.width / (2 * kW)) * 4;
            kept.insert(kept.end(), p, p + 3);
        }
    }
    static const char* const what[] = {"-", "a step just run", "a step without its drawing", "the same step again"};
    std::printf("[film] %llu: game frame %llu, %s\n", taken, static_cast<unsigned long long>(n), what[g_picture_now + 1]);
    if (++taken < count) return;
    char path[64];
    std::snprintf(path, sizeof path, "film_%llu.rgb", from);
    if (std::FILE* f = std::fopen(path, "wb")) {
        std::fwrite(kept.data(), 1, kept.size(), f);
        std::fclose(f);
        std::printf("[film] %s written (%u x %u, %llu pictures)\n", path, kW, kH, taken);
    }
    std::free(lin.image);
    std::vector<uint8_t>().swap(kept);
}
}  // namespace

namespace {
// ((2026-11-01) RAC1_WIIU_FRAMES_IN_FLIGHT: 1 or 2 - unset 1, wiiu_main.cpp sets 2; read once - mrp_fx.cpp reads it too, for its vertices'
// count)
int frames_in_flight_env() {
    static const int n = [] {
        const char* e = std::getenv("RAC1_WIIU_FRAMES_IN_FLIGHT");
        return e != nullptr && e[0] != 0 ? std::clamp(std::atoi(e), 1, 2) : 1;
    }();
    return n;
}
}  // namespace

// a frame for the TV and the GamePad, after a host frame of the game
void wiiu_gfx_frame() {
    if (!g_on || !g_foreground) return;  // (released: no buffers to draw into)
    ++g_frames;
    const bool tm = tm_on();
    rac1::ctl::g_on.store(tm, std::memory_order_relaxed);  // ((2026-10-30) the cores' timeline: rac1_wiiu_cycle)
    if (debug_menu_wanted()) rac1::prof::request();  // (the game's stages recorded for the menu's game page: the next host frame)
    if (tm && rac1::g_wiiu_view.first) {  // (the host frame: from the last one's start to this one's)
        const auto now = std::chrono::steady_clock::now();
        if (g_tm_last.time_since_epoch().count() != 0) {
            const double frame_ms = std::chrono::duration<double, std::milli>(now - g_tm_last).count();
            // a hitch (a host frame over RAC1_WIIU_TIMING_SPIKE ms, default 400): its own stages on the log, the game frame it reached
            static const double spike = std::getenv("RAC1_WIIU_TIMING_SPIKE") != nullptr ? std::atof(std::getenv("RAC1_WIIU_TIMING_SPIKE")) : 400.0;
            if (frame_ms > spike) {
                double known = 0.0;
                std::printf("[hitch] game frame %llu: %.0f ms:", static_cast<unsigned long long>(g_2d.game_frame), frame_ms);
                for (int i = 0; i < kTmN; ++i) {
                    const double v = g_tm[i] - g_tm_mark[i];
                    if (v >= 1.0) std::printf(" %s %.0f,", kTmName[i], v);
                    if (i != kTmGameSteps) known += v;
                }
                std::printf(" the rest (the game's steps) %.0f\n", frame_ms - known);
            }
            for (int i = 0; i < kTmN; ++i) g_tm_mark[i] = g_tm[i];
            g_tm_total += frame_ms;
            static const int window = debug_menu_wanted() ? 30 : 60;
            if (++g_tm_frames == window) {
                const double n = window;
                double known = 0.0;
                tm_say("[timing] %d host frames, %.1f ms each:", window, g_tm_total / n);
                g_menu_stats.clear();
                char b[96];
                const uint64_t steps = g_2d.game_frame - g_tm_steps_mark;
                g_tm_steps_mark = g_2d.game_frame;
                std::snprintf(b, sizeof b, "frame %.1f ms  %.1f fps", g_tm_total / n, 1000.0 * n / g_tm_total);
                g_menu_stats.emplace_back(b);
                std::snprintf(b, sizeof b, "game steps %.1f a second", 1000.0 * static_cast<double>(steps) / g_tm_total);
                g_menu_stats.emplace_back(b);
                const double gt_steps = g_tm[kTmGameSteps];
                for (int i = 0; i < kTmN; ++i) {
                    if (i == kTmGameSteps) continue;  // (the game thread's: below)
                    tm_say(" %s %.1f,", kTmName[i], g_tm[i] / n);
                    if (g_tm[i] / n >= 0.3) {
                        std::snprintf(b, sizeof b, "  %-24.24s %6.1f", kTmName[i], g_tm[i] / n);
                        g_menu_stats.emplace_back(b);
                    }
                    known += g_tm[i];
                    g_tm[i] = 0.0;
                    g_tm_mark[i] = 0.0;
                }
                g_tm[kTmGameSteps] = g_tm_mark[kTmGameSteps] = 0.0;
                // (the steps the main thread ran itself - in series -, then those the game thread ran beside the drawing: their host
                // frames of the window, their time a host frame of the window)
                tm_say(" the rest (the game's steps) %.1f; game thread: %llu of %d host frames, its steps %.1f\n", (g_tm_total - known) / n,
                            static_cast<unsigned long long>(g_tm_gt_frames), window, gt_steps / n);
                std::snprintf(b, sizeof b, "  %-24.24s %6.1f", "the game's steps", (g_tm_total - known) / n);
                g_menu_stats.emplace_back(b);
                if (g_tm_gt_frames != 0) {
                    std::snprintf(b, sizeof b, "  %-24.24s %6.1f", "steps on the game thread", gt_steps / n);
                    g_menu_stats.emplace_back(b);
                }
                g_tm_gt_frames = 0;
                gpu_window(g_menu_stats);  // (the GPU's own times of the TV frame's passes: "[gpu]")
                gx2c_window(window, g_menu_stats);  // (the frame's GX2 work: "[gx2]")
                // the menu's game page: the game code's own stages (the host profiler's zones, ms a host frame), the biggest first
                if (debug_menu_wanted() && rac1::prof::history_size() > 0) {
                    const rac1::prof::Summary sm = rac1::prof::summarize(window);
                    g_menu_stats.emplace_back("#game");
                    std::vector<std::pair<double, int>> rows;
                    for (int i = 0; i < rac1::prof::kStageCount; ++i)
                        if ((rac1::prof::stage_info(i).game || i == rac1::prof::kAudioStep) && sm.cpu[i] >= 0.2) rows.emplace_back(sm.cpu[i], i);
                    std::sort(rows.begin(), rows.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
                    std::snprintf(b, sizeof b, "game code %.1f ms, %.1f steps a frame", sm.game_code, sm.steps);
                    g_menu_stats.emplace_back(b);
                    tm_say("[game] code %.1f ms, %.1f steps:", sm.game_code, sm.steps);
                    for (const auto& r : rows) {
                        std::snprintf(b, sizeof b, "  %-26.26s %6.1f", rac1::prof::stage_info(r.second).name, r.first);
                        g_menu_stats.emplace_back(b);
                        tm_say(" %s %.1f,", rac1::prof::stage_info(r.second).name, r.first);
                    }
                    tm_say("\n");
                }
                g_tm_total = 0.0;
                g_tm_frames = 0;
            }
        }
        g_tm_last = now;
    }
    auto t = std::chrono::steady_clock::now();
    auto lap = [&](int slot) {
        if (!tm) return;
        g_tm[slot] += ms_since(t);
        t = std::chrono::steady_clock::now();
    };
    // the GPU draws a frame while the game's thread runs the next steps: the frame before's commands waited for here, before
    // this frame writes the memory the GPU reads (the backends' rings, the per-frame buffers) - not at the frame's end as
    // WHBGfxFinishRender does (GX2DrawDone). (testing: RAC1_WIIU_OVERLAP=0 waits at the end as before)
    static const bool overlap_on = std::getenv("RAC1_WIIU_OVERLAP") == nullptr || std::atoi(std::getenv("RAC1_WIIU_OVERLAP")) != 0;
    const bool overlap = overlap_on && g_menu_overlap && !g_ending;
    // ((2026-10-28) the TV's 2D built before the wait for the GPU, which it then overlaps - mrp_2d_gx2_prebuild: CPU work alone, nothing
    // the GPU reads written; the chain's reader joined for it first. RAC1_WIIU_2D_PREBUILD=0: built at its draw as before)
    static const bool prebuild_on = std::getenv("RAC1_WIIU_2D_PREBUILD") == nullptr || std::atoi(std::getenv("RAC1_WIIU_2D_PREBUILD")) != 0;
    const bool chain_2d = g_2d.have && g_2d.replica == nullptr;
    int pre_mw = 0, pre_mh = 0;
    uint64_t pre_serial = 0;
    const bool has_movie = whole_picture(pre_mw, pre_mh, pre_serial) != nullptr;
    rac1::ctl::mark(rac1::ctl::kGfx);
    // ((2026-10-30) RAC1_WIIU_WJOIN_LATE=1 with RAC1_WIIU_PREP_ON_MAIN=0: the world's job, on its worker, not waited for here but before the
    // world's draws (draw_frame) - the chain's join, the effects' prepare, the 2D's build and the waits for the GPU and the swap meanwhile.
    // With RAC1_WIIU_PREP_ON_MAIN=1 this join runs the job (or its first half, RAC1_WIIU_PREP_SPLIT): kept here)
    static const bool wjoin_late = std::getenv("RAC1_WIIU_WJOIN_LATE") != nullptr && std::atoi(std::getenv("RAC1_WIIU_WJOIN_LATE")) != 0 &&
                                   std::getenv("RAC1_WIIU_PREP_ON_MAIN") != nullptr && std::atoi(std::getenv("RAC1_WIIU_PREP_ON_MAIN")) == 0;
    static const bool first_3d_on = std::getenv("RAC1_WIIU_3D_FIRST") == nullptr || std::atoi(std::getenv("RAC1_WIIU_3D_FIRST")) != 0;
    // (the chain taken in draw_frame: chain_take, above it; the world's job, on the reader's core, before the rest of the reading)
    g_chain_due = first_3d_on && prebuild_on && chain_2d && overlap && !has_movie && g_world_ready && g_mobys_ready && g_menu_draw_mobys &&
                  g_2d.back == kBackNone && !wjoin_late && g_fog_known[rac1::g_wiiu_view.slot];
    if (g_chain_due) {
        rac1::g_gx2_view.fogcol = g_fog_last[rac1::g_wiiu_view.slot];
        rac1::g_gx2_view.fog_ok = true;
        rac1::mrp_world_wiiu_urgent(true);
    }
    // ((2026-12-26) RAC1_WIIU_MOBY_PREP_LATE: the mobys' draw list - frame_view makes it at its first reader - while the world's first half
    // runs on another core; with the first half this thread's, after it: at the mobys' recording)
    if (g_mobys_ready && g_world_ready && rac1::mrp_world_wiiu_head_posted()) rac1::mrp_moby_gx2_make();
    if (g_world_ready && !wjoin_late) {
        rac1::ctl::mark(rac1::ctl::kWJoin0);
        rac1::mrp_world_wiiu_join();  // (runs world prep on Core 1 while Core 0 runs mrp_chain and Core 2 runs game_thread)
        rac1::ctl::mark(rac1::ctl::kWJoin1);
        lap(kTmWorldJoin);
    }
    if (prebuild_on && chain_2d && !g_chain_due) {
        chain_take(has_movie, tm);
        t = std::chrono::steady_clock::now();
    }
    // ((2026-11-01) RAC1_WIIU_FRAMES_IN_FLIGHT=2: only the frame before last waited for - the GPU still drawing the frame before while this
    // one's commands are made and queued behind it (the backends' rings sized for both: Gx2RingUse; the effects' vertices in three vectors,
    // mrp_fx.cpp; in-place rewrites - the GamePad's debug menu's quads among them - wait for the frame before: gx2_wait_frame_before). 1
    // with a movie (its texture written in place every frame), with the GS replica's 2D (its own ring) and without the overlap)
    rac1::g_gx2_frame = g_frames;
    rac1::g_gx2_in_flight = overlap && frames_in_flight_env() >= 2 && !has_movie && g_2d.replica == nullptr ? 2 : 1;
    {
        const OSTime w = rac1::g_gx2_in_flight >= 2 ? g_frame_ts_prev : g_frame_ts;
        if (overlap && w != 0) GX2WaitTimeStamp(w);
    }
    rac1::ctl::mark(rac1::ctl::kGpu1);
    lap(kTmGpuWait);
    movie_sync();
    rac1::gx2_perf_init();         // (the GPU switches' start, run.cfg's: once)
    // (RAC1_WIIU_GPU_TIME=1: the GPU's marks - off by default: the first run with them on hung the console, 2026-10-28, not yet known why)
    static const bool gpu_time = std::getenv("RAC1_WIIU_GPU_TIME") != nullptr && std::atoi(std::getenv("RAC1_WIIU_GPU_TIME")) != 0;
    static const bool gpu_sub = gpu_time && std::atoi(std::getenv("RAC1_WIIU_GPU_TIME")) >= 2;  // (the sky's / world's passes by kind too)
    g_gsub_on = gpu_sub;
    gpu_frame_begin(tm && gpu_time, g_frames);  // (the GPU's marks of two frames ago read, this frame's begun)
    wiiu_ee_faults_log();
    wiiu_heap_check("a frame");  // (testing: RAC1_WIIU_HEAP_CHECK)
    {  // (testing, RAC1_WIIU_HEAP_WHO=<f1>,<f2>,... with RAC1_WIIU_HEAP_CHECK=1: who holds the memory at those host frames)
        static const char* who = std::getenv("RAC1_WIIU_HEAP_WHO");
        if (who != nullptr && *who != 0 && g_frames == std::strtoull(who, nullptr, 10)) {
            char at[32];
            std::snprintf(at, sizeof at, "frame %llu", static_cast<unsigned long long>(g_frames));
            wiiu_heap_who(at);
            who = std::strchr(who, ',');
            if (who != nullptr) ++who;
        }
    }
    if (g_frames % 300 == 0) {  // (the memory left, on the log: a leak shows)
        const WiiuHeap h = wiiu_heap();  // (free: all that malloc may still give, in pieces the largest of which is the last figure)
        const unsigned largest = std::max(h.big_largest, h.gap);
        std::printf("[wiiu] host frame %llu: %u KB free in the default heap (malloc: %u KB free, %u KB used, the largest piece %u KB); frames in flight %d "
                    "(RAC1_WIIU_FRAMES_IN_FLIGHT %d), %llu waits for the frame before\n",
                    static_cast<unsigned long long>(g_frames), h.left() >> 10, h.left() >> 10, (h.small_used + h.big_used) >> 10, largest >> 10, rac1::g_gx2_in_flight,
                    frames_in_flight_env(), static_cast<unsigned long long>(g_wait_before));
        // (testing, RAC1_WIIU_MEM_PROBE=1: malloc's memory, its two parts; RAC1_WIIU_HEAP_LOG=1: every block of it by its size)
        static const bool probe = std::getenv("RAC1_WIIU_MEM_PROBE") != nullptr && std::atoi(std::getenv("RAC1_WIIU_MEM_PROBE")) != 0;
        if (probe) {
            char line[256];
            wiiu_heap_line(line, sizeof line);
            std::printf("[wiiu] host frame %llu: %s\n", static_cast<unsigned long long>(g_frames), line);
            wiiu_heap_verify();
        }
        wiiu_heap_log();
        wiiu_game_stack_check();
        wiiu_stacks_log();
    }
    if (chain_2d && !prebuild_on) {
        rac1::mrp_chain_join();  // (the frame's chain read on the reader's worker)
        rac1::mrp_world_wiiu_chain_joined();  // (its registers kept for the next frame's world)
    }
    lap(kTmJoin);
    // ((2026-12-26) RAC1_WIIU_SWAP_LATE, default 1) the wait for a free scan buffer (WHBGfxBeginRender: at most one swap not shown yet) made
    // before the copy into it, the frame's last command but the swap's - the only one that touches it: everything else is drawn into the TV's
    // own colour buffer. Made here, before the frame's first command, a frame that started late waited for the display with nothing recorded
    // (4 - 8 ms a cycle in every level's slow windows on the console), the next one starting later still. =0: here, as before
    static const bool swap_late = std::getenv("RAC1_WIIU_SWAP_LATE") == nullptr || std::atoi(std::getenv("RAC1_WIIU_SWAP_LATE")) != 0;
    if (!swap_late && rac1::g_wiiu_view.first) WHBGfxBeginRender();
    rac1::ctl::mark(rac1::ctl::kBegin1);
    lap(kTmBegin);
    hiz_apply(WHBGfxGetTVDepthBuffer());  // (Gx2Perf::hiz: before the clears, which clear its hierarchical Z too)
    gpu_mark(kGmStart);
    WHBGfxBeginRenderTV();
    const int back = g_2d.have ? g_2d.back : kBackNone;
    // (the pause menu's first frame; the Vendor's when no Scene frame was kept for it: the frame before's picture, before it is cleared)
    if (rac1::g_wiiu_view.first && !g_kept_under && back != g_back_before && (back == kBackMenu || (back == kBackVendor && !g_kept.valid))) kept_take(WHBGfxGetTVColourBuffer());
    if (back != kBackFade && rac1::g_wiiu_view.first) WHBGfxClearColor(0.0f, 0.0f, 0.0f, 1.0f);  // (a fade's packets go over the picture shown: draw_frame clears the depth)
    gpu_mark(kGmClear);
    g_tm_draw = tm;
    draw_frame(WHBGfxGetTVColourBuffer(), WHBGfxGetTVDepthBuffer(), g_2d.targets_due);
    if (g_chain_due) {  // (a drawing that ended before the chain's place)
        rac1::mrp_world_wiiu_urgent(false);
        chain_take(false, tm);
        rac1::mrp_world_wiiu_side_join();
    }
    g_tm_draw = false;
    // ((2026-12-27) the multiplayer's pages, notices and chat go over the finished picture, as in the PC's window (mp_page.h's page_present); the GamePad's
    // screen is a copy of it. What a menu opened next keeps under it, and what a fade goes over, is the game's picture alone: taken before them)
    if (!rac1::g_wiiu_view.last) {
        gpu_mark(kGmSwap);  // close this ring slot, without a display flip
        if (g_m2d_ready) rac1::mrp_2d_gx2_prebuild_drop();
        GX2Flush();
        if (overlap) {
            g_frame_ts_prev = g_frame_ts;
            g_frame_ts = GX2GetLastSubmittedTimeStamp();
        } else GX2DrawDone();
        return;
    }
    const bool over = g_m2d_ready && rac1::mp::page_present_due(), under = over && (back == kBackNone || back == kBackFade);
    if (back == kBackScene || under) kept_take(WHBGfxGetTVColourBuffer());
    else if (back == kBackNone) g_kept.valid = false;
    g_kept_under = under && g_kept.valid;
    g_back_before = back;
    rac1::ctl::mark(rac1::ctl::kDraw1);
    if (g_m2d_ready) rac1::mrp_2d_gx2_prebuild_drop();
    if (over) {
        const GX2Surface& s = WHBGfxGetTVColourBuffer()->surface;
        auto v = frame_viewport(WHBGfxGetTVColourBuffer());
        // The multiplayer overlay owns the whole TV and places its own labels.
        if (rac1::g_wiiu_view.count > 1) {
            v.x = v.y = 0;
            v.w = static_cast<int>(s.width);
            v.h = static_cast<int>(s.height);
        }
        rac1::mp::page_present(static_cast<int>(s.width), static_cast<int>(s.height), v.x, v.y, v.w, v.h);
    }
    t = std::chrono::steady_clock::now();
    g_2d.targets_due = false;
    if (swap_late) {
        if (WHBGfxSwapHeld() != 0) GX2Flush();  // (the GPU draws meanwhile)
        WHBGfxBeginRender();
        rac1::ctl::mark(rac1::ctl::kSwapLate1);
        lap(kTmBegin);
    }
    gpu_mark(kGmHold);
    WHBGfxFinishRenderTV();
    gpu_mark(kGmTvCopy);
    lap(kTmFinishTv);
    const uint64_t shot_due = shot_wanted(g_2d.game_frame);
    if (shot_due != 0) shot(WHBGfxGetTVColourBuffer(), shot_due);
    film(WHBGfxGetTVColourBuffer(), g_2d.game_frame);
    // (testing, RAC1_WIIU_DRC=0: the GamePad's screen cleared only, the frame drawn for the TV alone)
    static const bool drc = std::getenv("RAC1_WIIU_DRC") == nullptr || std::atoi(std::getenv("RAC1_WIIU_DRC")) != 0;
    // ((2026-10-28) the game's picture on the GamePad, RAC1_WIIU_GAMEPAD: 1 (the default) the TV's colour buffer copied down to the
    // GamePad's screen - GX2CopyColorBufferToScanBuffer scales it, as WHBGfxFinishRenderTV's copy does the TV's -: no second drawing of
    // the frame, neither its CPU work (~2 ms a host frame) nor its GPU work (every pass again, at 854 x 480); 2 drawn for it every other
    // host frame (its colour buffer, which keeps the last one, copied again between); 0 drawn every host frame as before. The debug menu
    // is drawn as before)
    static const int pad_mode = std::getenv("RAC1_WIIU_GAMEPAD") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_GAMEPAD")) : 1;
    const bool menu_on = debug_menu_wanted() && !g_ending;
    if (menu_on) debug_menu_input();
    // ((2026-12-28) an online game's chat: wiiu_pad_chat.h. Its picture, or a player's shared screen, is drawn when it changes, and copied from the
    // GamePad's colour buffer between two of them; over the game's picture, and the debug menu, only its button)
    const bool chat = drc && !g_ending && rac1::pad_chat_input(g_2d.game_frame);
    const bool menu = menu_on && debug_menu_shown();
    if (chat && !menu) {
        const rac1::PadScreen on_pad = rac1::pad_chat_screen();
        const bool page = on_pad != rac1::PadScreen::kGame;
        if (!page || rac1::pad_chat_due()) {
            WHBGfxBeginRenderDRC();
            if (page ? rac1::pad_chat_whole() : !tv_on_pad()) WHBGfxClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            float at[16];
            if (const GX2Texture* t = on_pad == rac1::PadScreen::kWatch && blit_ready() ? rac1::pad_chat_picture(at) : nullptr)
                quad_draw(*t, WHBGfxGetDRCColourBuffer(), WHBGfxGetDRCDepthBuffer(), at);
            if (page) rac1::pad_chat_draw();
            pad_button_draw();
            WHBGfxFinishRenderDRC();
        } else {
            GX2CopyColorBufferToScanBuffer(WHBGfxGetDRCColourBuffer(), GX2_SCAN_TARGET_DRC);
        }
        GX2SetContextState(WHBGfxGetDRCContextState());
        // (testing, RAC1_WIIU_SHOT_PAD=1: the GamePad's picture with the TV's)
        static const bool pad_shot = std::getenv("RAC1_WIIU_SHOT_PAD") != nullptr && std::atoi(std::getenv("RAC1_WIIU_SHOT_PAD")) != 0;
        if (pad_shot && shot_due != 0) shot(WHBGfxGetDRCColourBuffer(), shot_due, "_pad");
    } else if (!menu && drc && (rac1::g_wiiu_view.count > 1 || pad_mode == 1 || (pad_mode == 2 && (g_frames & 1) != 0))) {
        GX2CopyColorBufferToScanBuffer(rac1::g_wiiu_view.count > 1 || pad_mode == 1 ? WHBGfxGetTVColourBuffer() : WHBGfxGetDRCColourBuffer(), GX2_SCAN_TARGET_DRC);
        GX2SetContextState(WHBGfxGetDRCContextState());  // (as WHBGfxFinishRenderDRC after its copy)
    } else {
        hiz_apply(WHBGfxGetDRCDepthBuffer());
        WHBGfxBeginRenderDRC();
        WHBGfxClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        if (menu) {  // (the GamePad's debug menu in place of the game's picture there)
            debug_menu_draw(WHBGfxGetDRCColourBuffer(), g_menu_stats);
            if (chat) pad_button_draw();
        } else if (drc) {
            draw_frame(WHBGfxGetDRCColourBuffer(), WHBGfxGetDRCDepthBuffer(), false);
        }
        WHBGfxFinishRenderDRC();
    }
    gpu_mark(kGmDrc);
    lap(kTmDrc);
    if (overlap) {  // (WHBGfxFinishRender without its GX2DrawDone)
        GX2SwapScanBuffers();
        gpu_mark(kGmSwap);
        GX2Flush();
        GX2SetTVEnable(TRUE);
        GX2SetDRCEnable(TRUE);
        g_frame_ts_prev = g_frame_ts;
        g_frame_ts = GX2GetLastSubmittedTimeStamp();
    } else {
        WHBGfxFinishRender();
        g_frame_ts = g_frame_ts_prev = 0;  // (the GPU idle)
    }
    lap(kTmFinish);
    rac1::ctl::mark(rac1::ctl::kFrame1);
}

void wiiu_gfx_stop() {
    if (!g_on) return;
    movie_tex_free();
    if (g_2d_ready) rac1::gs::draw_gx2_shutdown();
    if (g_m2d_ready) rac1::mrp_2d_gx2_shutdown();
    rac1::pad_chat_shutdown();
    if (g_mobys_ready) rac1::mrp_moby_gx2_shutdown();
    if (g_world_ready) rac1::mrp_world_gx2_shutdown();
    GX2RDestroyBufferEx(&g_pos, GX2R_RESOURCE_BIND_NONE);
    GX2RDestroyBufferEx(&g_col, GX2R_RESOURCE_BIND_NONE);
    WHBGfxFreeShaderGroup(&g_test);
    WHBGfxShutdown();
    g_on = false;
}
