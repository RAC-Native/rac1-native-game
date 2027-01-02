#if defined(__WIIU__)
// wiiu: thread sync for load/reload
#endif
// The original runtime: the game's own start on a level and its main loop, ported
// (src/game/ovl), with the host standing in for the hardware: the disc (the user's ISO), the pad
// (keyboard / gamepad -> the controller packet), the vsync (60 Hz pacing) and the GS / VU (the
// host renderer draws the level's static geometry and the game's mobys from the game's own
// structures, with the game's view).
//
// rac1-native [--level N] (default 0, Veldin; needs assets from setup.sh)
// The game's own start (the intro movie, the title, its main menu; New Game then
//   plays the story's cards and movies before Veldin) runs in a window by default; a headless run,
//   --level / RAC1_LEVEL / RAC1_GOTO / RAC1_ARRIVE or RAC1_BOOT=0 (or the debug menu's "Start with the
//   game's boot" off) start directly on the level as before. RAC1_BOOT=1 forces it (also headless).
//   RAC1_NO_MOVIES=1 (testing: the movies skipped, as without a decoder)
//   RAC1_LEVEL=N (testing: start on level N)  RAC1_GOTO=N@F[,N2@F2..] (testing: the game's level change to N at frame F,
//   as the debug menu's Levels tab asks it; during the boot (RAC1_BOOT=1):
//   its title left for level N, the debug menu's skip)
//   RAC1_LANGUAGE=0|2|3|4|5 (testing: the language)  RAC1_HEADLESS=1  RAC1_FRAMES=N  RAC1_SIM_INPUT=forward|jump|dive|turn|attack|throw|hud|quick|fire|shoot|hold|holdwalk|look|start|menu:<keys>|title:<keys>|ship|shipskip|shipwalk|shipturn|vendor|seq:<script> (sim_script.h)   (testing)
//   RAC1_AUDIO_DUMP=file.raw (the sound output, 48 kHz stereo s16; RAC1_AUDIO_CHANNELS=6 / 8: 5.1 / 7.1, interleaved; with
//   the high-precision mix, RAC1_AUDIO_MIX=hp or Options > Sound's Mix, f32 at full scale 1.0, limited as played)  RAC1_NO_AUDIO=1  RAC1_SND_TRACE=1
// RAC1_FADES=original|fast (the screen fade shown frame by frame as on the PS2, or run in one host frame: the default)
// RAC1_HOST_DELAY_MS=n, RAC1_STEPS=n, RAC1_AUDIO_DEVICE=1 (testing: each host frame n ms longer; n game frames
//     per host frame in a headless run (a window's catch-up); the audio device opened in a headless run: the game's state
// must not change with any of them)
// RAC1_PACING=0 (the old present: swap, then the cap's sleep),
//   RAC1_PACE_GAME=0 (host frames at the cap even above the game's 60), RAC1_PRIORITY=0|1 (rtkit's real-time audio thread and
//   nice -10 game threads; default on in a window), RAC1_AUDIO_QUEUE=0354 (the earlier queue policy, for comparison),
//   RAC1_AUDIO_LOG=1 (the queue's summary every 10 s), RAC1_AUDIO_PERIOD_MS / RAC1_AUDIO_PERIODS (the device's buffer),
//   RAC1_FRAME_PROF_LONG=ms (with RAC1_FRAME_PROF: the host frames longer than that, stage by stage; default 30), a headless
//   run with RAC1_FPS_CAP=n paced at n (testing the audio device at 60 fps), RAC1_REALTIME=1 (a headless run stepped on the
//   wall clock as a window; with RAC1_AUDIO_DEVICE=null, the null sound device; RAC1_DEVICE_DUMP=file what the device plays)
// ADR 0013: RAC1_IOP_MIRROR=0 (the game's IOP's output played, not
//   the host's mirror of the IOP), RAC1_IOP_VERIFY=1 (the mirror never alone, each of its vsyncs compared with the game's
//   IOP's mix: counted at exit), RAC1_LOAD_PROF=1 (each load's steps timed: "[load]" lines)
//   RAC1_MUSIC_ON=1 (testing: the level music's pause lifted at the start (0x265860), as the game does when a menu
//   closes or a landing ends; Veldin's first visit starts with it paused until its opening cutscene (scene 4,
//   game mode 2) ends: 0x298b18 -> 0x265880)
//   RAC1_ARRIVE=1 (testing: the ship's map choosing this planet at the start (0x28ed58): the landing, game mode 6)
//   RAC1_SHOTS=f1,f2,.. (testing: screenshots shot_<f>.ppm at those frames)
//   RAC1_CLOCK=<unix seconds> (testing: the console clock fixed: runs through a level change become deterministic;
// headless runs default to 1700000000 and ignore physical gamepads)
//   RAC1_BOLTS=n (testing: the bolt count set at RAC1_GIVE_FRAME, default 60)
// RAC1_UNLOCK_PLANETS=<l>,.. (testing: planets the ship can fly to); RAC1_HERO_AT=<class>@<frame>[,dx,dy,dz[,yaw]] (testing: the hero put next to the first moby of that class by the game's placement 0x216f90; 834 = Veldin's ship;
//   class -1: at x,y,z itself)
//   RAC1_VIEW_AT=ex,ey,ez,ax,ay,az (testing: the host view fixed at that eye looking at that point)
//   RAC1_VIEW_MOBY=<class>@<frame>,<distance>/.. (testing: from that frame the host view on the first live moby of that class)
//   RAC1_MRP=1 (the Modern Rendering Pipeline for the mobys, the world and the sky: RAC1_MOBY_MRP=1 + RAC1_WORLD_MRP=1; either set
// explicitly decides for its part)
#ifdef RAC1_HAS_NATIVE_WORLD
#include <native/world_adapter.h>
#endif
#include <game/ovl/mobys_state.h>
#include <game/ovl/frame_stages.h>
#include <game/hero/hero.h>
#include <game/hero/inventory.h>
#include <runtime/ee/ps2_fpu.h>
#include <io/asset_paths.h>
#include <algorithm>
#include <cctype>
#include <array>
#include <cmath>
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <rac/texture_packs/gl_memory.h>

#include <bitset>
#include <chrono>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <map>
#include <thread>
#if defined(__WIIU__)
#include <malloc.h>
#endif
#include <set>
#include <sstream>
#include <optional>
#include <vector>

#include <platform/platform.h>
#if defined(__WIIU__)
#include <platform/core_timeline.h>
#endif
#if defined(__SANITIZE_ADDRESS__)
#include <sanitizer/lsan_interface.h>
#endif

#include "audio_limiter.h"
#include "behav_trace.h"
#include "host_language.h"
#include "dualsense.h"
#include "rumble.h"
#include "pad_choose.h"  // (the engine's gamepad choice, rac-engine docs/pad-choose.md; older engines: every pad)

#include <atomic>
#include <mutex>

#include <game/enhance/options_ui.hpp>
#include <game/enhance/session.h>
#include <game/save/save_system.h>
#include <game/enhance/section_world.h>
#include <game/enhance/twin.h>
#include <game/level/level_registry.h>
#include <game/level/level_read.h>
#include <game/enhance/advanced.h>
#include <game/enhance/hero_modes.h>
#include <host/level_slots.h>
#include <host/mod_code.h>
#include <host/edit_mode.h>
#include <host/host_window.h>
#include <host/input_wait.h>
#include <host/start_folder.h>
#include <rac/crash/crash.h>
#include <host/host_gpu_watch.h>
#include <game/enhance/controls.h>
#include <game/enhance/graphics.h>
#include <game/enhance/vibration.h>
#include <game/boot/front_end.h>
#include <game/boot/front_image.h>
#include <game/boot/level_read.h>
#include <game/lib/libcdvd.h>
#include <game/collision/collision_state.h>
#include <game/sound/sound_state.h>
#include <game/hero/inventory_state.h>
#include <game/hero/hero_state.h>
#include <game/camera/cameras.h>
#include <game/camera/cameras_state.h>
#include <game/ovl/arrival.h>
#include <game/ovl/cached_tables.h>
#include <game/ovl/cutscene.h>
#if defined(__WIIU__)
#include <game/ovl/game_skips.h>
#endif
#include <game/ovl/level_change.h>
#include <game/ovl/region_core.h>
#include <game/ovl/movie_mode.h>
#include <game/ovl/veldin_mobys.h>
#include <game/ovl/ovl.h>
#include <game/ovl/ovl_common.h>
#include <game/ovl/particles_vu1.h>
#include <game/ovl/shadows_vu1.h>
#include <game/ovl/moby_pass.h>
#include <game/ovl/moby_vu0.h>
#include <game/ovl/world_light_vu0.h>
#include <game/ovl/moby_vu1.h>
#include <game/ovl/world_vu1.h>
#include <runtime/vu/vu_prof.h>
#include <runtime/vu/vu0.h>
#include <runtime/vu/vu1.h>
#include <game/ovl/ovl_reloc.h>
#include <game/render/moby_render.h>
#include <game/render/orig_moby_draw.h>
#if defined(__WIIU__)
#include <game/render/skins.h>
#endif
#include <game/render/moby_gpu_renderer.h>
#include <game/render/mrp_scene.h>
#include <game/render/mrp_lighting.h>
#include <game/render/mrp_particles.h>
#include <game/render/mrp_fxaa.h>
#include <game/render/mrp_reflect.h>
#include <game/render/mrp_waves.h>
#include <game/render/mrp_rt.h>
#include <game/render/mrp_moby_renderer.h>
#include <game/render/mrp_shadows.h>
#include <game/render/mrp_2d.h>
#if defined(__WIIU__)
#include <game/render/mrp_2d_backend.inc>
#endif
#include <game/render/mrp_chain.h>
#include <game/render/mrp_fx.h>
#include <game/render/mrp_lod.h>
#include <game/render/mrp_world_renderer.h>
#if defined(__WIIU__)
#include <game/render/mrp_world_sky.inc>
#include <game/render/mrp_world_scene.h>
#include <setup/save_cli.h>
#include <setup/setup_manager.h>
#include <formats/mrp_asset_check.h>
#else
#include <game/render/mrp_world_scene.h>
#include <setup/save_cli.h>
#include <setup/setup_manager.h>
#endif
#include <game/render/render_toggles.h>
#include <game/render/gl_draws.h>
#include <game/render/render_view.h>
#include <glm/gtc/type_ptr.hpp>
#include <game/render/frame_extrap.inc>
#include <host/extrap_controller.h>
#include <game/render/shader_manager.h>
#include <game/render/sky_render.h>
#include <game/render/title_scene_host.h>
#include <game/render/mrp_title_view.h>
#include <game/render/tfrag_render.h>
#include <game/render/texture_loader.h>
#include <game/lib/libgraph.h>
#include <game/lib/snd989.h>
#include <game/lib/libmc.h>
#include <game/ovl/memory_card_ops.h>
#include <runtime/gs/gs_draw.h>
#include <runtime/gs/gs_emu.h>
#include <runtime/gs/static_geom_cache.h>
#include <runtime/vk/vk_context.h>
#include <runtime/vk/vk_backend.h>
#if defined(RAC1_HAVE_D3D12)
namespace rac1 {
void register_d3d12_shaders();  // (made when the game is built: tools/gen_d3d12_shaders.py)
bool graphics_d3d12_chosen();   // (src/game/enhance/graphics.cpp)
}
#endif
#include <runtime/vk/vk_shaders.h>
#include <rac/crash/vulkan.h>
#include <runtime/iop/snd989_iop.h>
#include <game/sound/989snd/unheard.h>
#include <game/enhance/voice_language.h>
#include <runtime/iop/snd989_stream.h>
#include <runtime/iop/stash_iop.h>
#include <runtime/ipu/movie_hw.h>
#include <runtime/kernel/load_prof.h>
#include <runtime/ee/ee_thread.h>
#include <runtime/ee/game_thread.h>
#include <runtime/kernel/ee_copy.h>
#include <runtime/ee/ee_timer.h>
#include <game/ovl/vsync_callback.h>
#include <game/ovl/credits_tr.h>
#include <game/ovl/vendor_frame.h>
#include <runtime/kernel/disc.h>
#include <runtime/kernel/mods.h>
#include <runtime/kernel/ee_memory.h>
#include <runtime/level/level_loader.h>
#include "host_priority.h"
#include <host/menu_pointer.h>
#include <rac/ui/cursor.h>
#include <rac/ui/focus.h>
#include "host_input.h"
#if defined(__WIIU__)
#include <ports/wiiu/game/wiiu_split.h>
#include <ports/wiiu/game/wiiu_split_memory.h>
#include <ports/wiiu/game/wiiu_buttons.h>
#if defined(__WIIU__)
rac1::host_input::HostState rac1_wiiu_pad_state();  // ports/wiiu/game/wiiu_input.cpp: the GamePad and the Pro / Classic controllers
bool rac1_wiiu_frame();                             // (ProcUI each host frame: false when the application closes)
bool rac1_wiiu_picture();                           // ports/wiiu/game/wiiu_gfx.cpp: the picture is up (RAC1_WIIU_GFX)
bool rac1_wiiu_over_picture();                      // (an online game's page, notice or chat goes over it)
void rac1_wiiu_picture_of(int what);                // (a room's: 0 a step just run, 1 a step without its drawing, 2 the same step again; counted, noted by RAC1_WIIU_FILM)
// (the frame's 2D for the picture: the game's frame size, its page, the page not drawn in a fade; `replica`: the GS replica walked
// the frame's chain (RAC1_WIIU_REPLICA=1), its primitives drawn; nullptr: the MRP's chain reader read it, mrp_chain_frame drawn; `moby_order`:
// what the chain has before its mobys goes under them, as the PC's pre_moby)
void rac1_wiiu_picture_frame(const rac1::gs::Gs* replica, float fb_w, float fb_h, int screen_fbp, int skip_fbp, uint64_t game_frame, int back, int menu_fbp, bool moby_order);
void rac1_wiiu_time(int slot, double ms);  // (testing, RAC1_WIIU_TIMING: a stage's time of the host frame - wiiu_gfx.cpp)
void rac1_wiiu_cycle(int mode);                    // (testing, RAC1_WIIU_TIMING: the cores' timeline, a cycle from a prepare to the next - wiiu_gfx.cpp)
namespace rac1 {
void wiiu_ahead(int level);    // ports/wiiu/game/wiiu_ahead.cpp: the next level's files read before they are needed
void wiiu_ahead_data_done();  // (its data copied: let go)
}
bool wiiu_tour_next(uint64_t frame, float at[4]);  // (testing, RAC1_WIIU_TOUR: the hero all over the level - ports/wiiu/game/wiiu_tour.h)
bool rac1_wiiu_game_thread();  // ports/wiiu/game/debug_menu.cpp: the game's steps on the game thread beside the drawing (RAC1_WIIU_GAME_THREAD)
void debug_menu_flush();       // (the GamePad menu's taps held while the game thread ran, flipped once it is joined)
void debug_menu_game_frame();  // (the GamePad menu's Player cheats and one-shot actions, between game frames)
int debug_menu_take_goto();    // (the GamePad menu's Levels page level request, or -1)
#endif
namespace rac1 {
extern bool g_world_pass_ranges_on;  // src/game/ovl/overlay_entry.cpp: the world passes' chain ranges noted
extern std::vector<std::pair<uint32_t, uint32_t>> g_world_pass_ranges;
void mrp_world_wiiu_title(bool on);  // mrp_world_renderer.cpp: the frame is the boot's title's
}  // namespace rac1
#endif
#include "sample_prof.h"
#include "profiler/host_profiler.h"
#include "profiler/perf_switch.h"
#include "sim_autopilot.h"
#include "sim_script.h"
#include "update_check.h"
#include "progress.h"
#if !defined(__WIIU__)
#include <rac/safe_start/ask_glfw.h>
#endif
#include <platform/gpu_select.h>
#include <_devtools/item_give_quiet.h>  // (header only: also without the dev tools)
#if defined(__WIIU__)
#ifdef RAC1_DEVTOOLS
#include <_devtools/dev_menu.h>
#include <_devtools/dev_hero_footprint.h>
#include <_devtools/dev_save_map.h>
#endif
#if defined(RAC1_DEVTOOLS) || defined(__WIIU__)  // (the Wii U: the players without the dev tools, as the rumble's and the controls' code reads them)
#include <game/net/players.h>
#endif
#ifdef RAC1_DEVTOOLS
#include <_devtools/dev_rollback_probe.h>
#if defined(RAC1_NET_LOBBY)
#include <game/net/net_play.h>  // (testing: online play's lockstep, -DRAC1_NET_LOBBY=ON)
#include <game/net/mp_page.h>   // (the Multiplayer page)
#include <game/net/room_menu.h>  // (free mode: a player's own pause menu)
#include <game/net/net_lobby.h>  // (lobby_aside: the waiting room while a level is read)
#endif
#include <_devtools/dev_unlocks.h>
#endif
#else
#ifdef RAC1_DEVTOOLS
#include <_devtools/dev_menu.h>
#include <_devtools/dev_hero_footprint.h>
#include <_devtools/dev_save_map.h>
#include <game/net/players.h>
#include <_devtools/dev_rollback_probe.h>
#if defined(RAC1_NET_LOBBY)
#include <game/net/net_play.h>  // (testing: online play's lockstep, -DRAC1_NET_LOBBY=ON)
#include <game/net/mp_page.h>   // (the Multiplayer page)
#include <game/net/room_menu.h>  // (free mode: a player's own pause menu)
#endif
#include <_devtools/dev_unlocks.h>
#endif
#endif

using namespace rac1;
namespace rac1 {
void vibration_take_player(int player, VibeOut& out);  // (vibration.cpp, as the next)
void vibration_set_dualsense_players(uint32_t players);
extern int (*g_controls_player_hook)(int* device);  // (controls.cpp)
// orig: (host) Vulkan, right after the frame's begin (nothing recorded yet binds the ray tracing's set): the change mrp_rt_level /
// mrp_rt_level_drop asked during a frame made (mrp_rt.cpp; declared here)
void mrp_rt_frame_begin();
}  // namespace rac1

bool audio_out_start(int channels, bool hp);  // audio_out.cpp
void audio_out_push(const int16_t* pcm, const int16_t* multi, int frames, int channels, const float* fpcm, const float* fmulti);
int audio_out_channels();
bool audio_out_hp();
namespace rac1 {
int advanced_audio_channels();  // advanced.cpp: Options > Sound's 5.1 / 7.1 (the device's channels)
extern void (*g_advanced_audio_reopen)(int channels);
extern int (*g_split_menu_kind_hook)(int view);  // (game_frame.cpp)
extern bool (*g_split_menu_layer_hook)(int view, bool begin);
extern bool g_split_par_ok;  // (a local split screen, not the network's)
bool advanced_audio_hp();  // advanced.cpp: Options > Sound's Mix: High Precision
extern void (*g_advanced_audio_mix)(bool hp);
bool exit_menu_take();  // exit_menu.cpp: the main menu's Exit confirmed (once)
}
void audio_out_set_channels(int channels);
void audio_out_set_hp(bool hp);
void audio_out_set_alone(bool ok);
void audio_out_set_slowed(bool on);
void audio_out_vsync_unheard();
void audio_out_watch();
uint64_t audio_out_alone_total();
#if defined(__WIIU__)
// orig: (host) a level started: the sound's mirror not left alone through the host's preparation of it (the MRP's classes,
// textures and world built on its first frames, seconds on the Wii U - the level's music ran on alone meanwhile, ahead of the
// landing or the cutscene it opens) nor the host frames after (orig_main's main loop: g_level_hold)
int g_level_hold = 0;
void level_started_hold_sound() {
    static const bool hold = std::getenv("RAC1_SCENE_NO_ALONE") == nullptr || std::atoi(std::getenv("RAC1_SCENE_NO_ALONE")) != 0;
    if (!hold) return;
    audio_out_set_alone(false);
    g_level_hold = 3;
}
#endif
void audio_out_step(bool in_step);
namespace rac1 {
void gs_texture_cache_clear();  // runtime/gs/gs_renderer.cpp (its header clashes with gs_emu.h)
void hand_check_report();  // src/game/ovl/hand_check.cpp (testing: RAC1_PERF_MOBY_DRAW=2's counts)
}
void audio_out_stop();

namespace {

// The debug tools gate. The debug menu, moving Ratchet by hand (F2 / L3),
// the renderer choice and the layer toggles, and the testing switches (the RAC1_* environment variables) are there only
// with --debug-tools or RAC1_DEBUG_TOOLS=1, or in a headless run (the tests). In a window without them the game runs
// as shipped to the player: the MRP with all its optimisations, the pad and the player's settings; every RAC1_*
// variable but the player-facing ones below is removed from the environment before anything reads it (this runs before
// the C++ static initialisers, which read some of them).
bool g_debug_tools = false;   // the debug tools asked for
bool g_test_switches = false; // the RAC1_* testing variables and --level honoured (headless, the debug tools, or RAC1_TESTING=1)
constexpr const char* PLAYER_ENV[] = {
#if defined(__WIIU__)
    "RAC1_DEBUG_TOOLS", "RAC1_HEADLESS", "RAC1_NO_GRAPHICS", "RAC1_ISO", "RAC1_MEMCARD_DIR", "RAC1_SAVES_DIR", "RAC1_SAVE_FORMAT", "RAC1_ADVANCED_FILE", "RAC1_GRAPHICS_FILE", "RAC1_CONTROLS_FILE",
#else
    "RAC1_DEBUG_TOOLS", "RAC1_HEADLESS", "RAC1_ISO", "RAC1_MEMCARD_DIR", "RAC1_SAVES_DIR", "RAC1_SAVE_FORMAT", "RAC1_ADVANCED_FILE", "RAC1_GRAPHICS_FILE", "RAC1_CONTROLS_FILE",
#endif
    "RAC1_RENDERER", "RAC1_GPU", "RAC1_RELAUNCHED", "RAC1_WINDOW", "RAC1_FULLSCREEN", "RAC1_VSYNC", "RAC1_FPS_CAP", "RAC1_FRAME_QUEUE", "RAC1_LATENCY", "RAC1_NO_AUDIO", "RAC1_AUDIO_DEVICE",
    "RAC1_AUDIO_PERIOD_MS", "RAC1_AUDIO_PERIODS", "RAC1_MOVIE_VOLUME", "RAC1_PRIORITY", "RAC1_IOP_MIRROR",
    "RAC1_DUALSENSE_BT",  // (0: Windows, a Bluetooth DualSense left to DirectInput: docs/input.md)
    "RAC1_PROGRESS",  // (where progress.json goes for the launcher, or 0: docs/launcher.md)
    "RAC1_HD_TEXT",  // (0 keeps the disc sheets and the original Options masks)
    "RAC1_MODS", "RAC1_MODS_FILE",  // (0: every mod off; the Mods menu's choices file: docs/mods.md)
    "RAC1_PYTHON",  // (set by tools/setup.py for the setup mode: the Python it runs the overlay matcher with)
    "RAC1_CRASH_MESSAGE", "RAC1_CRASH_DIR", "RAC1_CRASH_TEST", "RAC1_CRASH_FILE", "RAC1_CRASH_SHOWN",  // (the crash reports: host_window.h; the last two are their own)
    "RAC1_SAFE_MODE",  // (0, 1 or ask: the question at the start after a crash, docs/vulkan.md)
    "RAC1_ASSETS",  // (the game's data elsewhere: src/io/asset_paths.h, docs/setup.md)
};

// orig: (host) the gate, from the ELF's .init_array before the static initialisers (glibc passes argc / argv; on Windows
// the C runtime's __argc / __argv, already parsed when the constructors run)
void debug_tools_gate_args(int argc, char** argv) {
    const char* env = std::getenv("RAC1_DEBUG_TOOLS");
    g_debug_tools = env != nullptr && std::atoi(env) != 0;
    for (int i = 1; argv != nullptr && i < argc; ++i)
        if (argv[i] != nullptr && std::strcmp(argv[i], "--debug-tools") == 0) g_debug_tools = true;
#if defined(__WIIU__)
    // (RAC1_NO_GRAPHICS is a headless run: kept whatever the gate decides, never a window instead; RAC1_TESTING=1: the
    // testing switches honoured without the debug menu, as a player's window has it: the PC's runs of the game's own
    // menus, docs/multiplayer-menus.md 6)
    const char* testing = std::getenv("RAC1_TESTING");
    g_test_switches = g_debug_tools || std::getenv("RAC1_HEADLESS") != nullptr || std::getenv("RAC1_NO_GRAPHICS") != nullptr ||
                      (testing != nullptr && std::atoi(testing) != 0);
#else
    // (RAC1_TESTING=1: the testing switches honoured without the debug menu, as a player's window has it: the PC's runs of
    // the game's own menus, docs/multiplayer-menus.md 6)
    const char* testing = std::getenv("RAC1_TESTING");
    g_test_switches = g_debug_tools || std::getenv("RAC1_HEADLESS") != nullptr || (testing != nullptr && std::atoi(testing) != 0);
#endif
    if (g_test_switches) return;
    // the setup mode (--setup / -s) keeps RAC1_MODS_DIR: a tool (the engine's editor, its cooker) composes a mods folder
    // that is not the game's own; the game itself, in a window, still drops it (docs/mods.md)
    bool setup = false;
    for (int i = 1; argv != nullptr && i < argc; ++i)
        if (argv[i] != nullptr && (std::strcmp(argv[i], "--setup") == 0 || std::strcmp(argv[i], "-s") == 0)) setup = true;
    std::vector<std::string> drop;
    for (const std::string& name : rac1::platform::environment_names("RAC1_"))
        if (std::none_of(std::begin(PLAYER_ENV), std::end(PLAYER_ENV), [&name](const char* n) { return name == n; }) &&
            !(setup && name == "RAC1_MODS_DIR"))
            drop.push_back(name);
    for (const std::string& n : drop) {
        std::fprintf(stderr, "[orig] %s ignored: testing switches need --debug-tools (or RAC1_DEBUG_TOOLS=1)\n", n.c_str());
        rac1::platform::unset_environment(n.c_str());
    }
}
#if defined(__WIIU__)
#if defined(_WIN32)
__attribute__((constructor(101))) void debug_tools_gate() { debug_tools_gate_args(__argc, __argv); }
#elif defined(__WIIU__)
// (the Wii U: no arguments reach the constructors, and the settings come from a file read in main: ports/wiiu/game
// runs the gate itself once it has set them)
}  // namespace
void rac1_wiiu_debug_tools_gate(int argc, char** argv) { debug_tools_gate_args(argc, argv); }
namespace {
#else
__attribute__((constructor(101))) void debug_tools_gate(int argc, char** argv, char** /*envp*/) { debug_tools_gate_args(argc, argv); }
#endif
#else
#if defined(_WIN32)
__attribute__((constructor(101))) void debug_tools_gate() { debug_tools_gate_args(__argc, __argv); }
#else
__attribute__((constructor(101))) void debug_tools_gate(int argc, char** argv, char** /*envp*/) { debug_tools_gate_args(argc, argv); }
#endif
#endif

// Testing (RAC1_FRAME_PROF=1): the frame's host stages timed (each closed by glFinish, so the GPU's
// work counts in its stage), averaged and printed every 120 frames.
// orig: (host) a profiler of the host's frame
double g_prof_vu_moby_ms = 0;  // the moby VU1 programs' own time inside the GS chain stage (RAC1_FRAME_PROF)
static int s_mrp_skip_mode = 1;  // orig: (host) RAC1_MRP_SKIP, see main()
#if defined(__WIIU__)
static int s_moby_pass_mrp_mode = 0;  // orig: (host) RAC1_MOBY_PASS_MRP (moby_pass.h g_moby_pass_mrp: 1 on, 2 verify), see main()
#endif
static bool s_mrp_skip_flight = true;  // orig: (host) RAC1_MRP_SKIP_FLIGHT: the skip also in the loading screen's flight, see main()
static unsigned s_mrp_skip_parts = 0xf;  // orig: (host) the skip's parts asked (RAC1_MRP_SKIP_PARTS); the flight's: the skinning's alone

// A vsync passed: the main loop's vsync at the end of each game frame, and each vsync wait of a blocking
// loop (the screen fade's, shown or not; the start's: ee_thread_set_vsync_hook). What runs on the PS2's vsyncs runs
// here, on the game's time, never the host's:
// - the EE timer T1 + 0x2580 (runtime/ee/ee_timer.h: the host's EE takes no time),
// - the game's vsync callback 0x12f1c8 (the vsync count 0x15ed48, the time 0x15ed50),
// - the IOP's sound advanced 1/60 s (800 sample frames at 48 kHz), queued for the audio device and RAC1_AUDIO_DUMP:
//   what the game reads back from it (a sound still playing, a stream's time left) depends on its vsyncs only.
//   With the audio device open the game's IOP's output is not played: the host's mirror of the IOP replays the same
// commands on the audio thread and is what is heard (ADR 0013, it goes on alone while this thread stalls);
//   this vsync is recorded for it, with the movie's samples of these 800 frames.
FILE* g_audio_dump = nullptr;
int g_audio_dump_ch = 2;  // (the dump's channels: the 5.1 / 7.1 choice at the start, Options > Sound or RAC1_AUDIO_CHANNELS)
// (the high-precision mix's end on this thread: the dump's, and the device's without the mirror; audio_limiter.h)
rac1::AudioLimiter g_hp_limiter, g_hp_dump_limiter;
// orig: (host) a vsync: the timer, the vsync callback, the IOP's time (the SPU2's output)
uint64_t g_vsyncs = 0;  // (testing: the vsyncs passed, RAC1_STALL_LOG)
// (testing) RAC1_TEST_ZERO_FB=<first>,<last>[,raw]: the host frames of the frames first..last (exclusive) see a framebuffer
// of 0 x 0, as a minimised window's (Windows: a fullscreen window alt-tabbed out of); `raw`: given to the renderers as it
// is, without the minimised window's skip (the behaviour before it)
uint64_t g_test_zero_fb_from = 0, g_test_zero_fb_to = 0;
bool g_test_zero_fb_raw = false;
// orig: (host) testing: RAC1_TEST_ZERO_FB's size at this frame
static bool test_zero_fb(uint64_t frame) { return g_test_zero_fb_to != 0 && frame >= g_test_zero_fb_from && frame < g_test_zero_fb_to; }
// the longest game step of the last host frame; a step longer than kStallMs is a stall (a load) the host does
// not catch up
double g_last_steps_ms = 0.0;
#if defined(__WIIU__)
uint64_t g_step_waits = 0;  // (the host frames that waited for their game frame to be due: RAC1_WIIU_STEP_WAIT)
int g_room_not_run = 0;       // (the steps the last host frame owed a room whose inputs did not come: RAC1_WIIU_ROOM_PACE)
#endif
#if defined(__WIIU__)
// ((2026-10-29) the Wii U: a drawn game step - the last of a host frame, RAC1_DRAW_LAST_STEP - took 50-60 ms on Novalis, every host frame
// counted as a stall: one game frame a host frame, the game in slow motion at ~11 game frames a second. A load's step takes far longer)
constexpr double kStallMs = 250.0;
#else
constexpr double kStallMs = 50.0;
#endif
// (testing) RAC1_IOP_MIRROR_TEST=<vsync>:<n>,... (or 1): a headless run drives the host's mirror of the IOP itself, on
// the game's thread, with no audio device: each vsync replayed on it (snd989_mirror_next) and, at the vsyncs listed, n frames
// rendered by the mirror alone first (a stall of the game's thread, as the audio thread plays through a load). Each change of
// the live streams (group:sector) of the game's IOP or of the mirror is printed ([mirror-test]); RAC1_MIRROR_DUMP=file: the
// mirror's output (48 kHz, the selected channels and mix, the alone frames included); the mirror's report at the end. (Both IOPs run on this one
// thread here and so share its snd::Rand: the SFX of random pitch / volume differ between them, RAC1_IOP_VERIFY counts those
// vsyncs as different; the streams, the music, do not.)
bool g_mirror_test = false;
FILE* g_mirror_dump = nullptr;
std::map<uint64_t, int> g_mirror_stalls;
void mirror_test_vsync(const int16_t* movie, int movie_frames, float gl, float gr, const int16_t* pcm) {
    int16_t out[800 * 2], multi[800 * 8];
    float stereo_f[800 * 2], multi_f[800 * 8];
    const int channels = g_audio_dump_ch;
    int16_t* speakers = channels > 2 ? multi : nullptr;
    const bool hp = g_snd989_hp.load(std::memory_order_relaxed);
    float* f = hp ? stereo_f : nullptr;
    float* fm = hp && speakers ? multi_f : nullptr;
    const auto dump = [&] {
        if (!g_mirror_dump) return;
        if (hp) std::fwrite(fm ? fm : f, sizeof(float), 800 * channels, g_mirror_dump);
        else std::fwrite(speakers ? speakers : out, sizeof(int16_t), 800 * channels, g_mirror_dump);
    };
    if (const auto it = g_mirror_stalls.find(g_vsyncs); it != g_mirror_stalls.end())
        for (int i = 0; i < it->second; ++i) {
            snd989_mirror_alone(out, speakers, channels, f, fm);
            dump();
        }
    snd989_mirror_vsync(movie, movie_frames, gl, gr, pcm);
    while (snd989_mirror_next(out, speakers, channels, f, fm)) dump();
    static std::string last_g, last_m;
    std::string g = snd989_streams_describe(false), m = snd989_streams_describe(true);
    if (g != last_g || m != last_m) {
        std::printf("[mirror-test] vsync %llu game {%s} mirror {%s}%s\n", static_cast<unsigned long long>(g_vsyncs), g.c_str(), m.c_str(),
                    g == m ? "" : " DIFFER");
        last_g = std::move(g);
        last_m = std::move(m);
    }
}

// orig: (host) Options > Display > Game Speed over x1.00: the game's speed (1: none) in the host frame being run. Set by the main
// loop between two host frames, the game thread joined; read by vsync_passed on the game's thread
double g_fast_speed = 1.0;

// orig: (host) with the game at `g_fast_speed`, whether this vsync makes no sound of its own: as many as leave 60 a second. Its
// commands stay in the mirror's record and go with the next vsync's, so the music, the voices and the effects are heard at their own
// pitch and tempo, each started at the game's moment (the slower speeds' reverse: audio_out_set_slowed)
bool vsync_unheard() {
    static double owed = 0.0;
    if (g_fast_speed <= 1.0) {
        owed = 0.0;
        return false;
    }
    owed += 1.0 - 1.0 / g_fast_speed;
    if (owed < 1.0) return false;
    owed -= 1.0;
    return true;
}

void vsync_passed() {
    ++g_vsyncs;
    ee_t1_vsync();
    vsync_callback();
    int16_t pcm[800 * 2];
    // (host) the 5.1 / 7.1 output of the game's IOP: for the dump, or for the device without the mirror
    int16_t multi[800 * 8];
    const int dev_ch = snd989_mirror_enabled() ? 2 : audio_out_channels();
    const int multi_ch = g_audio_dump != nullptr && g_audio_dump_ch > 2 ? g_audio_dump_ch : dev_ch;
    int16_t* const mp = multi_ch > 2 ? multi : nullptr;
    // (host) the high-precision mix of the game's IOP (Options > Sound's Mix), when it is heard (no mirror) or dumped: the
    // same output in float; the voices' state the same with it or without (Synth::Tick)
    const bool dev_hp = !snd989_mirror_enabled() && audio_out_hp();
    const bool hp = (dev_hp || g_audio_dump != nullptr) && g_snd989_hp.load(std::memory_order_relaxed);
    static float fpcm[800 * 2], fmulti[800 * 8];
    float* const fp = hp ? fpcm : nullptr;
    float* const fmp = hp && mp != nullptr ? fmulti : nullptr;
#if defined(__WIIU__)
    if (g_audio_dump == nullptr && !hp && snd989_iop_state_only()) {  // (the mirror plays the sound: the game's IOP's state alone, no mix)
#if defined(RAC_PS2_SND989_IOP_TICK_START)
        snd989_iop_tick_state_start(800);  // (beside this thread: what asks the game's IOP next waits for it)
#else
        snd989_iop_tick_state(800);
#endif
        std::memset(pcm, 0, sizeof(pcm));
    } else {
        snd989_iop_render(pcm, 800, mp, multi_ch, fp, fmp);
    }
#else
    static const bool state_only = [] {
        const char* e = std::getenv("RAC1_IOP_STATE_ONLY");
        return (!e || std::atoi(e) != 0) && !std::getenv("RAC1_IOP_VERIFY");
    }();
    if (state_only && snd989_mirror_enabled() && !g_audio_dump) snd::unheard_output = pcm;
    snd989_iop_render(pcm, 800, mp, multi_ch, fp, fmp);
    snd::unheard_output = nullptr;
#endif
    float movie_gl = 1.0f, movie_gr = 1.0f;
    snd989_movie_gain(movie_gl, movie_gr);  // (the IRX's volumes of the movie's voices, not unity)
#ifdef RAC1_DEVTOOLS
    if (!rac1::mp::players_movie_mine()) movie_gl = movie_gr = 0.0f;  // (free mode, F7 part 5: another player's movie is not heard here; its samples are still taken, the player's clock goes on)
    {  // (free mode's room: a movie shown, 15.19: another player's heard by the distance; one's own over the world's sound, lowered)
        float rg = 1.0f;
        bool mine = false;
        if (rac1::mp::players_room_movie(rg, mine)) {
            movie_gl *= rg;
            movie_gr *= rg;
            if (mine) {
                for (int k = 0; k < 800 * 2; ++k) pcm[k] = static_cast<int16_t>(pcm[k] * 0.3f);
                if (fp != nullptr)
                    for (int k = 0; k < 800 * 2; ++k) fp[k] *= 0.3f;
            }
        }
    }
#endif
    int16_t movie[800 * 2];
    const int movie_frames = movie_hw_audio_take(movie, 800);
    if (mp != nullptr) snd989_movie_add_multi(mp, multi_ch, movie, movie_frames, movie_gl, movie_gr);
    movie_hw_audio_add(pcm, movie, movie_frames, movie_gl, movie_gr);
    if (fp != nullptr) movie_hw_audio_add_f(fp, 2, movie, movie_frames, movie_gl, movie_gr);
    if (fmp != nullptr) movie_hw_audio_add_f(fmp, multi_ch, movie, movie_frames, movie_gl, movie_gr);
    // the high-precision mix limited at its end (the device's, or the dump's when it is not the device's layout)
    const bool dump_multi = g_audio_dump != nullptr && g_audio_dump_ch > 2;
    if (hp) {
        // (what the device plays without the mirror, its layout; none with the mirror: the IOP thread limits the mirror's)
        float* const heard = !dev_hp ? nullptr : dev_ch > 2 ? fmp : fp;
        if (heard != nullptr) g_hp_limiter.process(heard, 800, dev_ch > 2 ? dev_ch : 2);
        if (g_audio_dump != nullptr) {
            float* const dumped = dump_multi ? fmp : fp;
            if (dumped != heard) g_hp_dump_limiter.process(dumped, 800, dump_multi ? g_audio_dump_ch : 2);
            const int n = 800 * (dump_multi ? g_audio_dump_ch : 2);
            float out[800 * 8];
            for (int i = 0; i < n; ++i) out[i] = dumped[i] * (1.0f / 32768.0f);
            std::fwrite(out, sizeof(float), static_cast<size_t>(n), g_audio_dump);
        }
    } else if (g_audio_dump != nullptr) {
        if (dump_multi) std::fwrite(multi, static_cast<size_t>(800 * g_audio_dump_ch) * 2, 1, g_audio_dump);
        else std::fwrite(pcm, sizeof(pcm), 1, g_audio_dump);
    }
    if (g_mirror_test) {
        mirror_test_vsync(movie, movie_frames, movie_gl, movie_gr, pcm);
        return;
    }
    if (snd989_mirror_enabled()) {
        if (vsync_unheard() && movie_frames == 0) audio_out_vsync_unheard();
        else snd989_mirror_vsync(movie, movie_frames, movie_gl, movie_gr, pcm);
    } else audio_out_push(pcm, multi_ch == dev_ch ? mp : nullptr, 800, multi_ch, fp, multi_ch == dev_ch ? fmp : nullptr);
}

// The chain a blocking loop sent at its last Kicked vsync (the screen fade's frames: the kick 0x2a08c8 at the wait,
// then the flip 0x2a0858 keeps its end at 0x1611c4), shown or not. The chain stage's fallback for a frame that built no chain of
// its own (the previous buffer's chain, kicked by a loop that flips after its kick, e.g. the exit's cards) must not send it again:
// the PS2 sent it once, at that vsync. After a fade the game may write over that buffer before the frame ends (Kerwan's death:
// the checkpoint's reload fills it with other data), and the GS replica then walked the overwritten bytes as a chain - 15 s of
// garbage VIF codes and VU1 programs in one host frame with fast fades (the app "not responding").
struct KickedChain {
    uint32_t start = 0, end = 0;
};
KickedChain g_loop_kicked;

// The moby skip ranges of the last game frame whose chain the MRP's skinning skip left without vertex data (the mobys' tags, the
// texture uploads 0x2555c0 built for the GS path), with the chain's bounds and the hash of its bytes. A frame that builds no chain
// of its own (the chain stage's fallback: the previous buffer's chain, at 0x1611c4) has that chain walked by the GS replica, and
// its mobys' NEXT parts hold the buffer's older bytes, which the VIF takes for codes (STMOD 1 with a stale ROW: the particles'
// UNPACK broken, an endless VU1 loop, task 0358): their tags are skipped again. The ranges are noted for every game frame,
// also those a host frame runs without drawing them (several game frames in one host frame when the host is slow): the previous
// buffer's chain is then a frame never walked, and with no ranges for it the replica ran its garbage - VU1 programs that do not
// exist ("no port for the microprogram"), the GS memory and the VU1 state written with garbage, or the game hung for good in the
// particle program's endless loop on the chain worker (Aridia's arrival, with two or three game frames in its last host frames: #104).
#if defined(__WIIU__)
// (With the MRP-only moby pass, g_moby_pass_mrp, a moby's range is one NEXT over bytes nothing wrote, the uploads' one NEXT too:
// the ranges hold while their first tags are those NEXTs - `tags`: the hash is of the ranges' first tags, not of the chain.)
struct MobySkipsMemo {
    uint32_t start = 0, end = 0;
    uint64_t hash = 0;
    bool tags = false;
#else
struct MobySkipsMemo {
    uint32_t start = 0, end = 0;
    uint64_t hash = 0;
#endif
    std::vector<rac1::gs::Gs::SkipRange> ranges;
};
MobySkipsMemo g_moby_skips_memo;
// orig: (host) the hash of a chain's bytes (a, e): the memo's check that the chain walked again is the one noted. Four words at a
// time, each into its own sum (the multiplies do not wait for one another: a chain is some hundreds of KB, hashed every frame
// in the frame's preparation). RAC1_PERF_CHAIN_HASH=0: one sum, a word at a time, as before
static uint64_t chain_bytes_hash(uint32_t a, uint32_t e) {
    static const bool wide = rac1::perf::switch_value("RAC1_PERF_CHAIN_HASH", 1) != 0;
    uint64_t h = 1469598103934665603ull;
    const uint8_t* p = static_cast<const uint8_t*>(ee_ram_ptr_read(a));
    if (p == nullptr) return h;
    const uint32_t n = e - a;
    uint32_t i = 0;
    if (wide) {
        constexpr uint64_t k = 1099511628211ull;
        uint64_t h1 = 0x9e3779b97f4a7c15ull, h2 = 0xc2b2ae3d27d4eb4full, h3 = 0x165667b19e3779f9ull;
        for (; i + 32 <= n; i += 32) {
            uint64_t w[4];
            std::memcpy(w, p + i, 32);
            h = (h ^ w[0]) * k;
            h1 = (h1 ^ w[1]) * k;
            h2 = (h2 ^ w[2]) * k;
            h3 = (h3 ^ w[3]) * k;
        }
        h = (h ^ (h1 >> 29) ^ h1) * k;
        h = (h ^ (h2 >> 31) ^ h2) * k;
        h = (h ^ (h3 >> 27) ^ h3) * k;
    }
    for (; i + 8 <= n; i += 8) {
        uint64_t w;
        std::memcpy(&w, p + i, 8);
        h = (h ^ w) * 1099511628211ull;
    }
    return h;
}
#if defined(__WIIU__)
// orig: (host) the hash of the ranges' first tags (MobySkipsMemo::tags)
static uint64_t chain_tags_hash(uint32_t start, uint32_t end, const std::vector<rac1::gs::Gs::SkipRange>& ranges) {
    uint64_t h = (1469598103934665603ull ^ start) * 1099511628211ull;
    h = (h ^ end) * 1099511628211ull;
    for (const rac1::gs::Gs::SkipRange& r : ranges)
        for (uint32_t i = 0; i < 16; i += 4) h = (h ^ lwu(r.first + i)) * 1099511628211ull;
    return h;
}
// orig: (host) the moby ranges the replica skips in the chain (start, end) of the game frame just updated (its MRP scene),
// noted in g_moby_skips_memo; appended to `out` when given. (The MRP-only moby pass: one range for the mobys one after
// another in the chain - the reader flips their parts' VU1 buffers at its first tag as at each one's, nothing read between -,
// a render target's moby its own)
static void moby_skips_note(uint32_t start, uint32_t end, std::vector<rac1::gs::Gs::SkipRange>* out) {
    const MrpFrame& sf = mrp_scene();
    std::vector<rac1::gs::Gs::SkipRange> ranges;
    const bool merge = g_moby_pass_mrp && !g_moby_pass_mrp_verify;
    // ((2026-12-26) the chain's reader only counts a range's programs: not read out of the scene's parts one by one - a cache miss each, up to
    // 0.4 ms of every host frame with the game standing still -, but for the GS replica, which starts them)
    static const bool each_program = std::getenv("RAC1_WIIU_REPLICA") != nullptr && std::atoi(std::getenv("RAC1_WIIU_REPLICA")) != 0;
    auto programs = [&sf](rac1::gs::Gs::SkipRange& r, const MrpMoby& m) {
        if (!each_program) {
            r.mscals.resize(r.mscals.size() + m.part_count);
            return;
        }
        for (uint32_t k = 0; k < m.part_count; ++k) r.mscals.push_back(sf.parts[m.part_first + k].mscal);
    };
    // ((2026-12-27) noted by the game's thread as it wrote them: mrp_scene.h MrpChainRun)
    const bool noted = merge && !each_program && sf.chain_run_mobys == sf.mobys.size();
    if (noted)
        for (const MrpChainRun& c : sf.chain_runs) {
            rac1::gs::Gs::SkipRange r;
            r.first = c.first;
            r.last = c.last;
            r.mscals.resize(c.programs);
            r.host_3d = c.rt;
            r.moby = true;
            ranges.push_back(std::move(r));
        }
    else
    for (const MrpMoby& m : sf.mobys)
        if (m.chain_end > m.chain_begin) {
            if (merge && !m.rt && !ranges.empty() && ranges.back().moby && ranges.back().host_3d == 0 && ranges.back().last + 1 == m.chain_begin) {
                rac1::gs::Gs::SkipRange& b = ranges.back();
                b.last = m.chain_end - 1;
                programs(b, m);
                continue;
            }
#else
// orig: (host) the moby ranges the replica skips in the chain (start, end) of the game frame just updated (its MRP scene),
// noted in g_moby_skips_memo; appended to `out` when given
static void moby_skips_note(uint32_t start, uint32_t end, std::vector<rac1::gs::Gs::SkipRange>* out) {
    const MrpFrame& sf = mrp_scene();
    std::vector<rac1::gs::Gs::SkipRange> ranges;
    for (const MrpMoby& m : sf.mobys)
        if (m.chain_end > m.chain_begin) {
#endif
            rac1::gs::Gs::SkipRange r;
            r.first = m.chain_begin;
            r.last = m.chain_end - 1;
#if defined(__WIIU__)
            programs(r, m);
#else
            for (uint32_t k = 0; k < m.part_count; ++k) r.mscals.push_back(sf.parts[m.part_first + k].mscal);
#endif
            if (m.rt) r.host_3d = m.moby;  // a moby drawn into a render target: the MRP draws it there, in the GS's order
            r.moby = true;  // (Gs::moby_mark: where the MRP's mobys go in the primitives' order)
            ranges.push_back(std::move(r));
        }
    if (g_moby_upload_chain_first != 0) {
        rac1::gs::Gs::SkipRange r;
        r.first = g_moby_upload_chain_first;
        r.last = g_moby_upload_chain_last;
        ranges.push_back(std::move(r));
    }
    g_moby_skips_memo.start = start;
    g_moby_skips_memo.end = end;
#if defined(__WIIU__)
    const bool tags = merge || (g_moby_mrp_skip_parts & 8) == 0;  // (the Vendor's screens': their chain's bytes are the frame's pictures too)
    g_moby_skips_memo.tags = tags;
    g_moby_skips_memo.hash = tags ? chain_tags_hash(start, end, ranges) : chain_bytes_hash(start, end);
    if (out != nullptr) out->insert(out->end(), ranges.begin(), ranges.end());
    g_moby_skips_memo.ranges = std::move(ranges);
}
// orig: (host) testing (RAC1_GS_PRIMDUMP=<game frame>): the GS replica's primitives of that frame but the projected 3D, one line
// each (the type, the registers, the vertices, a hash of the texture's pixels), to compare a host's 2D with another's (the
// Wii U's with the PC's)
static void gs_prims_dump(const std::vector<rac1::gs::Primitive>& prims, uint64_t game_frame) {
    static const char* e = std::getenv("RAC1_GS_PRIMDUMP");
    static bool done = false;  // (once, at the first frame drawn at or past it: a slow host runs several game frames in one)
    if (e == nullptr || done || game_frame < std::strtoull(e, nullptr, 10)) return;
    done = true;
    std::printf("[prim] game frame %llu: %zu primitives\n", static_cast<unsigned long long>(game_frame), prims.size());
    // (testing, RAC1_GS_VRAMDUMP=1 with it: the GS's local memory written to vram_<frame>.bin, to compare a big-endian host's with the PC's)
    if (std::getenv("RAC1_GS_VRAMDUMP") != nullptr) {
        char path[64];
        std::snprintf(path, sizeof path, "vram_%llu.bin", static_cast<unsigned long long>(game_frame));
        if (std::FILE* f = std::fopen(path, "wb")) {
#if defined(__WIIU__)
            mrp_chain_memory_settle();
#endif
            std::fwrite(rac1::gs::local_memory().vram(), 1, size_t{4} << 20, f);
            std::fclose(f);
        }
    }
    size_t i = 0;
    for (const rac1::gs::Primitive& p : prims) {
        ++i;
        if (p.vu || p.fx != 0) continue;
        uint64_t th = 1469598103934665603ull;
        if (p.tex)
            for (uint32_t px : p.tex->px) th = (th ^ px) * 1099511628211ull;
        std::printf("[prim] %zu t%d prim %llx tex0 %llx alpha %llx test %llx frame %llx tex %dx%d %016llx", i, p.type, static_cast<unsigned long long>(p.st.prim),
                    static_cast<unsigned long long>(p.st.tex0), static_cast<unsigned long long>(p.st.alpha), static_cast<unsigned long long>(p.st.test),
                    static_cast<unsigned long long>(p.st.frame), p.tex ? p.tex->w : 0, p.tex ? p.tex->h : 0, static_cast<unsigned long long>(p.tex ? th : 0));
        for (const rac1::gs::Vertex& v : p.v) std::printf(" (%.1f %.1f rgba %02x%02x%02x%02x uv %.1f %.1f)", v.x, v.y, v.r, v.g, v.b, v.a, v.u, v.v);
        std::printf("\n");
    }
#else
    g_moby_skips_memo.hash = chain_bytes_hash(start, end);
    if (out != nullptr) out->insert(out->end(), ranges.begin(), ranges.end());
    g_moby_skips_memo.ranges = std::move(ranges);
#endif
}
// orig: (host) a game frame a host frame ran without drawing it: its moby skip ranges noted (the next frame may walk its chain)
static void moby_skips_note_undrawn() {
#if defined(__WIIU__)
    if (!g_moby_mrp_skip || (g_moby_mrp_skip_parts & 9) == 0 || g_moby_mrp_skip_verify) return;  // (the skinning not skipped)
#else
    if (!g_moby_mrp_skip || (g_moby_mrp_skip_parts & 8) == 0 || g_moby_mrp_skip_verify) return;  // (the skinning not skipped)
#endif
    const uint32_t idx = lwu(OV(0x001611d0));
    const uint32_t start = lwu(OV(0x001611b8) + (idx & 1) * 4), end = lwu(OV(0x001611c0));
    if (start != 0 && end > start) moby_skips_note(start, end, nullptr);
}
// orig: (host) a vsync wait inside a blocking loop (ee_thread_vsync): the chain a Kicked wait sent, then the vsync's work
void blocking_loop_vsync(rac1::EeVsyncFrame kind) {
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
    // (free mode's own pause menu waits for one as it starts, 0x276368: not the world's, whose sounds and timer step once a tick)
    if (rac1::mp::room_menu_in()) return;
#endif
    if (kind == rac1::EeVsyncFrame::Kicked) {
        const uint32_t idx = lwu(OV(0x001611d0));
        g_loop_kicked = KickedChain{lwu(OV(0x001611b8) + (idx & 1) * 4), lwu(OV(0x001611c0))};
    }
    vsync_passed();
}

// orig: (host) testing: the page hashes of the game's RAM and scratchpad at the end of a frame's update
static void ram_hash_frame(FILE* f, uint64_t frame) {
    coll_state_ee_sync();  // (the collision's results written to their EE words first: collision_state.h)
    sound_state_flush();   // (the sound block's host copy written to its EE image: sound_state.h; RAC1_SOUND_STATE=native only)
    inventory_state_flush();  // (the inventory's host copy written to its EE image: inventory_state.h; RAC1_INVENTORY=native only)
    hero_state_flush();  // (and the hero's object: hero_state.h; RAC1_HERO=native only)
    cameras_state_flush();  // (and the cameras' object: cameras_state.h; RAC1_CAMERAS=native only)
    mobys_state_flush();  // (and the mobys' native words: mobys_state.h; RAC1_MOBYS=native only)
    static std::vector<uint64_t> h;
    h.assign(8192 + 4, 0);
    auto hash_page = [](const uint8_t* p) {
        uint64_t a = 0xcbf29ce484222325ull;
        for (int i = 0; i < 4096; i += 8) {
            uint64_t w;
            std::memcpy(&w, p + i, 8);
#if defined(__WIIU__)
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
            w = w << 32 | w >> 32;  // (EE memory as host words: the doubleword's low word first, as the PS2 reads it)
#endif
#endif
            a = (a ^ w) * 0x100000001b3ull;
            a ^= a >> 29;
        }
        return a;
    };
    const uint8_t* ram = static_cast<const uint8_t*>(ee_ram_ptr(0x100000u)) - 0x100000;
    for (uint32_t pg = 0; pg < 8192; ++pg) h[pg] = hash_page(ram + static_cast<size_t>(pg) * 4096);
    const uint8_t* spr = static_cast<const uint8_t*>(ee_ram_ptr(0x70000000u));
    for (uint32_t pg = 0; pg < 4; ++pg) h[8192 + pg] = hash_page(spr + pg * 4096);
#if defined(__WIIU__)
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    for (uint64_t& v : h) v = __builtin_bswap64(v);  // (the file little-endian, as the PC writes it: the runs compare)
#endif
#endif
    std::fwrite(h.data(), 8, h.size(), f);
    static const char* dump = std::getenv("RAC1_RAMDUMP");
    if (dump != nullptr) {
        unsigned long long want = 0;
        char path[512] = {};
        if (std::sscanf(dump, "%llu,%511s", &want, path) == 2 && want == frame) {
            std::printf("[ramdump] frame %llu ring0 %08x ring1 %08x work %08x records %08x chain_end %08x\n", static_cast<unsigned long long>(frame), lwu(OV(0x001611b8)), lwu(OV(0x001611bc)), lwu(OV(0x0015f5fc)),
                        lwu(OV(0x0015f5f8)), lwu(OV(0x001611c0)));
            if (FILE* d = std::fopen(path, "wb")) {
                std::fwrite(ram, 1, 32u << 20, d);
                std::fwrite(spr, 1, 0x4000, d);
                std::fclose(d);
            }
        }
    }
}

// The host frame's present on a precise timer. Before, the frame was presented as soon as its work ended and the
// cap's sleep came after the swap: the picture reached the screen at the end of a variable amount of work (an update, the
// GS chain, the MRP scene: 8..20 ms under load), so its interval jittered by that much and, on a 240 Hz display, flipped
// between 3 and 5 refreshes - a visible stutter even at a steady 60 fps. Now the work runs first, then the thread waits until
// the frame's slot (a sleep to 0.5 ms before it, the rest yielded on the CPU: a sleep's wake-up under load can be late),
// then presents: the swaps come 1/60 s apart to within ~0.1 ms whatever the work took, as long as it fit.
// - The slot: 1 / cap s; with the game running at speed 1 the host frames are paced at the game's 60 a second whatever the
//   cap above it (a host frame with no game frame shows the same game state again: it only cost CPU and broke the steps'
//   cadence: 1 0 1 1 0 ...); the cap 0 (Unlimited) too. The debug menu's pause / an open menu with the game held: the cap as
//   set, 0 unlimited.
// - A frame late by more than half a slot is presented at once and the slots restart from it (no burst of short frames
//   catching up); late by less: presented at once, the slots kept.
// - RAC1_PACING=0: the old way (the swap, then the cap's sleep), for comparison; RAC1_PACE_GAME=0: the cap as set.
// The swap interval for the VSync setting. On Wayland the compositor always presents whole frames (no tearing with
// an interval of 0), and an interval of 1 makes eglSwapBuffers wait for the compositor's frame callback, which it does not send
// to a window it does not show (another workspace, minimised, covered): the game's thread then stops in the swap - the game and
// its sound with it - until the window is seen again. So on Wayland the swap never waits and the frames are paced by
// HostPacer (the game running: its 60 a second; held by the debug menu with VSync on and no cap: the display's refresh);
// elsewhere VSync is the swap interval 1.
// orig: (host)
static int host_swap_interval(bool vsync) { return vsync && glfwGetPlatform() != GLFW_PLATFORM_WAYLAND ? 1 : 0; }
// orig: (host) the VSync setting applied: the swap interval set, and in the log what it became - the platform, the
// driver's swap control (an interval of 0 needs GLX_EXT / GLX_MESA_swap_control or WGL_EXT_swap_control; EGL's
// eglSwapInterval always takes it) and Mesa's vblank_mode when set (0 forces the interval 0, 3 forces 1). What
// the swaps then do is measured a few seconds later: the "[display] presents" line (HostPresents).
static void host_apply_swap_interval(bool vsync, const char* why) {
    const int interval = host_swap_interval(vsync);
    glfwSwapInterval(interval);
    const int plat = glfwGetPlatform();
    const char* name = "other";
    const char* control = "?";
    if (plat == GLFW_PLATFORM_WAYLAND) {
        name = "Wayland (EGL)";
        control = "eglSwapInterval";
    } else if (plat == GLFW_PLATFORM_X11) {
        name = "X11 (GLX)";
        control = glfwExtensionSupported("GLX_EXT_swap_control")    ? "GLX_EXT_swap_control"
                  : glfwExtensionSupported("GLX_MESA_swap_control") ? "GLX_MESA_swap_control"
                  : glfwExtensionSupported("GLX_SGI_swap_control")  ? "GLX_SGI_swap_control only (no interval 0)"
                                                                     : "none";
    } else if (plat == GLFW_PLATFORM_WIN32) {
        name = "Windows (WGL)";
        control = glfwExtensionSupported("WGL_EXT_swap_control") ? "WGL_EXT_swap_control" : "none";
    }
    const char* vblank = std::getenv("vblank_mode");
    std::printf("[display] %s: V-Sync %s, swap interval %d on %s (swap control: %s)%s%s%s\n", why, vsync ? "on" : "off", interval, name, control,
                vblank != nullptr ? ", vblank_mode=" : "", vblank != nullptr ? vblank : "",
                plat == GLFW_PLATFORM_WAYLAND ? "; on Wayland the compositor shows whole frames: no tearing either way" : "");
}
// orig: (host) the monitor the Graphics page's Monitor row chose (an index in GLFW's list), else the primary
// monitor, which on Wayland is only the first output the compositor advertises
static GLFWmonitor* host_fullscreen_monitor() {
    GLFWmonitor* primary = glfwGetPrimaryMonitor();
    int n = 0;
    GLFWmonitor** all = glfwGetMonitors(&n);
    const int row = rac1::graphics_display().monitor;
    if (all == nullptr || row < 0 || row >= n) return primary;
    const GLFWvidmode* mode = glfwGetVideoMode(all[row]);
    std::printf("[orig] the monitor: %s (%d), %s x %s at %d Hz\n", glfwGetMonitorName(all[row]), row, mode != nullptr ? std::to_string(mode->width).c_str() : "?", mode != nullptr ? std::to_string(mode->height).c_str() : "?",
                mode != nullptr ? mode->refreshRate : 0);
    return all[row];
}
// orig: (host) a windowed window centred on the monitor the Graphics page's Monitor row chose. GLFW cannot place a
// window on Wayland (the compositor does, and ignores the request), so this does nothing there; it is for X11.
static void host_window_on_monitor(GLFWwindow* w, int row) {
    if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND || row < 0) return;
    int n = 0;
    GLFWmonitor** all = glfwGetMonitors(&n);
    if (all == nullptr || row >= n) return;
    const GLFWvidmode* mode = glfwGetVideoMode(all[row]);
    if (mode == nullptr) return;
    int mx = 0, my = 0, ww = 0, wh = 0;
    glfwGetMonitorPos(all[row], &mx, &my);
    glfwGetWindowSize(w, &ww, &wh);
    glfwSetWindowPos(w, mx + std::max(0, (mode->width - ww) / 2), my + std::max(0, (mode->height - wh) / 2));
}
// orig: (host) the display's refresh rate (the window's monitor, else the first; 60 when unknown)
static double host_refresh_hz(GLFWwindow* w) {
    GLFWmonitor* m = glfwGetWindowMonitor(w);
    int n = 0;
    GLFWmonitor** all = m == nullptr ? glfwGetMonitors(&n) : nullptr;
    if (m == nullptr && all != nullptr && n > 0) m = all[0];
    const GLFWvidmode* v = m != nullptr ? glfwGetVideoMode(m) : nullptr;
    return v != nullptr && v->refreshRate > 0 ? static_cast<double>(v->refreshRate) : 60.0;
}

// orig: (none) — enhancement: the refresh of the monitor the window is on, for the pictures above 60. Wayland does not say where a window is:
// the fastest monitor's then (one that turns out slower is found by the steps that wait, extrap_controller.h)
static double window_refresh_hz(GLFWwindow* w) {
    if (glfwGetWindowMonitor(w) != nullptr) return host_refresh_hz(w);
    int n = 0;
    GLFWmonitor** all = glfwGetMonitors(&n);
    const bool placed = glfwGetPlatform() != GLFW_PLATFORM_WAYLAND;
    int wx = 0, wy = 0, ww = 0, wh = 0;
    if (placed) {
        glfwGetWindowPos(w, &wx, &wy);
        glfwGetWindowSize(w, &ww, &wh);
    }
    long best = 0;
    double hz = 0.0;
    for (int i = 0; i < n; ++i) {
        const GLFWvidmode* v = glfwGetVideoMode(all[i]);
        if (v == nullptr || v->refreshRate <= 0) continue;
        if (!placed) {
            hz = std::max(hz, static_cast<double>(v->refreshRate));
            continue;
        }
        int mx = 0, my = 0;
        glfwGetMonitorPos(all[i], &mx, &my);
        const long shared = static_cast<long>(std::max(0, std::min(wx + ww, mx + v->width) - std::max(wx, mx))) * std::max(0, std::min(wy + wh, my + v->height) - std::max(wy, my));
        if (shared > best) {
            best = shared;
            hz = v->refreshRate;
        }
    }
    return hz > 0.0 ? hz : host_refresh_hz(w);
}

// The frame extrapolation's measures (the host loop's extrap_pictures), "[extrap]" every 10 s and at the end: the steps and pictures,
// the pictures a step chosen (k), the carried pictures left out (budget: they would have made the next step late; late: past their
// slot), the steps held and why; the intervals between presents (in the display's refreshes: even pacing at 240 Hz and k = 4 is all
// 1s), the step's picture late for its slot and the carried ones for theirs; the main thread's costs (the step's picture, a
// carried one, the prepare, the wait for the game thread) and the GPU's. A present wait reports completion at poll time,
// not a compositor timestamp. Several completions can be observed together, including replaced pictures.
struct ExtrapStats {
    using clk = std::chrono::steady_clock;
    rac1::display::Cost cpu_step, cpu_carried, cpu_prepare, gpu_step, gpu_carried;
    bool step_bad = false;  // (the last step's verdict for the choice of k: it waited for the GPU, was late, or left a picture out)
    uint64_t steps = 0, pictures = 0, carried = 0, held = 0, skipped_budget = 0, skipped_late = 0;
    uint64_t held_why[5] = {};
    uint64_t k_count[rac1::display::MOST_PICTURES + 1] = {};
    std::vector<double> intervals, step_late, carried_late;
    size_t completions = 0;
    double sum_cpu_step = 0, sum_cpu_carried = 0, sum_prepare = 0, sum_join = 0, sum_gpu_step = 0, sum_gpu_carried = 0, sum_fence = 0;
    uint64_t n_cpu_step = 0, n_cpu_carried = 0, n_prepare = 0, n_join = 0, n_gpu_step = 0, n_gpu_carried = 0;
    uint64_t at_steps = 0, at_pictures = 0;
    clk::time_point t0 = clk::now(), last_present{};
    bool have_last = false;
    double refresh_ms = 1000.0 / 240.0;
    // vk frame number -> 1 a step's picture, 2 a carried one (the GPU times come two frames later)
    uint8_t kind_of[16] = {};
    // orig: (host) a present done now: its interval
    void presented() {
        const auto now = clk::now();
        if (have_last) intervals.push_back(std::chrono::duration<double, std::milli>(now - last_present).count());
        last_present = now;
        have_last = true;
    }
    void gap() { have_last = false; }  // (a host frame not extrapolated in between: its interval not one of ours)
    static std::string dist(std::vector<double>& v, double unit, bool hist) {
        if (v.empty()) return "none";
        std::sort(v.begin(), v.end());
        auto q = [&](double p) { return v[std::min(v.size() - 1, static_cast<size_t>(p * static_cast<double>(v.size())))]; };
        char b[256];
        std::snprintf(b, sizeof b, "p5 %.2f p50 %.2f p95 %.2f max %.2f", q(0.05), q(0.5), q(0.95), v.back());
        std::string out = b;
        if (hist) {  // (in refreshes of the display: 0 = under half of one, 6 = six and more)
            int h[7] = {};
            for (double x : v) ++h[std::clamp(static_cast<int>(x / unit + 0.5), 0, 6)];
            out += "; refreshes 0:" + std::to_string(h[0]) + " 1:" + std::to_string(h[1]) + " 2:" + std::to_string(h[2]) + " 3:" + std::to_string(h[3]) +
                   " 4:" + std::to_string(h[4]) + " 5:" + std::to_string(h[5]) + " 6+:" + std::to_string(h[6]);
        }
        v.clear();
        return out;
    }
    // orig: (host)
    void report(bool final) {
        const double s = std::chrono::duration<double>(clk::now() - t0).count();
        if (!final && s < 10.0) return;
        if (steps == at_steps) return;  // (nothing since the last line: the run's end reported once)
        auto avg = [](double sum, uint64_t n) { return n > 0 ? sum / static_cast<double>(n) : 0.0; };
        std::printf("[extrap] %.1f s: %.1f pictures a second, %.1f steps shown a second (the game's speed: [pace], RAC1_REALTIME); k", s, static_cast<double>(pictures - at_pictures) / s,
                    static_cast<double>(steps - at_steps) / s);
        for (int k = 1; k <= rac1::display::MOST_PICTURES; ++k)
            if (k_count[k] != 0) std::printf(" %d:%llu", k, static_cast<unsigned long long>(k_count[k]));
        std::printf("; carried %llu, left out %llu for the budget and %llu late; steps held %llu (no history %llu, a gap %llu, the camera moved %llu, turned %llu)\n",
                    static_cast<unsigned long long>(carried), static_cast<unsigned long long>(skipped_budget), static_cast<unsigned long long>(skipped_late),
                    static_cast<unsigned long long>(held), static_cast<unsigned long long>(held_why[1]), static_cast<unsigned long long>(held_why[2]),
                    static_cast<unsigned long long>(held_why[3]), static_cast<unsigned long long>(held_why[4]));
        std::printf("[extrap]   presents (ms): %s\n", dist(intervals, refresh_ms, true).c_str());
        std::printf("[extrap]   the step's picture late for its slot (ms): %s; a carried one for its slot: %s\n", dist(step_late, refresh_ms, false).c_str(),
                    dist(carried_late, refresh_ms, false).c_str());
        std::printf("[extrap]   main thread ms: step picture %.2f, carried %.2f, prepare %.2f, game thread wait %.2f; GPU ms: step picture %.2f, carried %.2f; "
                    "fence waits %.1f ms a second\n",
                    avg(sum_cpu_step, n_cpu_step), avg(sum_cpu_carried, n_cpu_carried), avg(sum_prepare, n_prepare), avg(sum_join, n_join),
                    avg(sum_gpu_step, n_gpu_step), avg(sum_gpu_carried, n_gpu_carried), sum_fence / s);
        if (completions)
            std::printf("[extrap]   %zu present completions observed by polling (display timestamps unavailable from present wait)\n", completions);
        completions = 0;
        sum_cpu_step = sum_cpu_carried = sum_prepare = sum_join = sum_gpu_step = sum_gpu_carried = sum_fence = 0;
        n_cpu_step = n_cpu_carried = n_prepare = n_join = n_gpu_step = n_gpu_carried = 0;
        carried = skipped_budget = skipped_late = held = 0;
        for (uint64_t& h : held_why) h = 0;
        for (uint64_t& k : k_count) k = 0;
        at_steps = steps;
        at_pictures = pictures;
        t0 = clk::now();
    }
};
ExtrapStats g_extrap;

struct HostPacer {
    using clk = std::chrono::steady_clock;
    bool legacy = std::getenv("RAC1_PACING") != nullptr && std::atoi(std::getenv("RAC1_PACING")) == 0;
    clk::time_point next{};
    bool have = false;
    uint64_t late = 0, resync = 0;
    // orig: (host) wait for the frame's slot (before its present)
    void wait(double hz) {
        if (legacy) return;
        if (hz <= 0.0) {
            have = false;
            return;
        }
        const auto period = std::chrono::nanoseconds(static_cast<int64_t>(1e9 / hz));
        const auto now = clk::now();
        if (!have) {
            next = now;
            have = true;
            return;
        }
        next += period;
        if (now > next) {
            ++late;
            if (now > next + period / 2) {
                next = now;
                ++resync;
            }
            return;
        }
        if (next - now > std::chrono::microseconds(1000)) std::this_thread::sleep_until(next - std::chrono::microseconds(500));
        while (clk::now() < next) std::this_thread::yield();
    }
};

// The window's presents measured: the "[display] presents" line, from 1 s to 5 s after the start and after each change of
// the display settings - the pictures shown a second, the time between them (median, 5th and 95th percentile) and how long
// the swap waited (a swap that waits about a refresh each time: V-Sync in effect, the driver's or the compositor's, whatever
// the swap interval asked). Also the stats overlay's rate: present to present, not the host loop's turns (a turn that runs
// no new game frame presents nothing, and counted as a frame it doubled the rate shown: 120 for 60 pictures a second).
// orig: (host)
struct HostPresents {
    using clk = std::chrono::steady_clock;
    bool on = true;  // (a window's run, or a headless RAC1_REALTIME one)
    clk::time_point t0 = clk::now(), last{};
    bool have_last = false, reported = false;
    std::vector<double> gaps, waits;
    double ema_ms = 1000.0 / 60.0;
    rac1::InputWait input_wait{"RAC1_"};  // (the wait for the display before the pad is read: input_wait.h)
    double read_at = 0.0;                 // when the pad of the picture drawn last was read (its clock)
    void restart() {
        t0 = clk::now();
        gaps.clear();
        waits.clear();
        reported = false;
    }
    void swap(GLFWwindow* w) {
        input_wait.before_present(read_at);
        const auto a = clk::now();
        if (rac1::vk::is_active()) rac1::vk::end_frame();  // (the Vulkan renderer: its present)
        else glfwSwapBuffers(w);
        input_wait.after_present();
        const auto b = clk::now();
        if (have_last) ema_ms = ema_ms * 0.9 + std::chrono::duration<double, std::milli>(b - last).count() * 0.1;
        const double since = std::chrono::duration<double>(b - t0).count();
        if (on && !reported && since >= 1.0) {
            if (have_last && last >= t0 + std::chrono::seconds(1)) gaps.push_back(std::chrono::duration<double, std::milli>(b - last).count());
            waits.push_back(std::chrono::duration<double, std::milli>(b - a).count());
            if (since >= 5.0 && !gaps.empty()) {
                reported = true;
                std::vector<double> g = gaps;
                std::sort(g.begin(), g.end());
                double wsum = 0, wmax = 0;
                for (double x : waits) wsum += x, wmax = std::max(wmax, x);
                std::printf("[display] presents: %.1f a second; between them median %.2f ms, p5 %.2f, p95 %.2f; the swap waited %.2f ms mean, %.2f max\n",
                            static_cast<double>(waits.size()) / (since - 1.0), g[g.size() / 2], g[g.size() * 5 / 100], g[g.size() * 95 / 100], wsum / static_cast<double>(waits.size()), wmax);
            }
        }
        // every 10 s of a window's run: the pictures shown a second and the gaps between them over 1.5 frames of 60 (a picture
        // late: shown a refresh or more after its slot) and over 100 ms (a stall: a load, a hitch), for the players' logs
        if (on && have_last) {
            const double gap = std::chrono::duration<double, std::milli>(b - last).count();
            ++win_n;
            if (gap > 25.0) ++win_late;
            if (gap > 100.0) ++win_stall, win_stall_max = std::max(win_stall_max, gap);
            const double span = std::chrono::duration<double>(b - win_t0).count();
            if (span >= 10.0) {
                std::printf("[display] last %.0f s: %.1f pictures a second, %d late (over 25 ms after the one before), %d stalls over 100 ms%s\n", span,
                            static_cast<double>(win_n) / span, win_late, win_stall,
                            win_stall != 0 ? (" (the longest " + std::to_string(static_cast<int>(win_stall_max)) + " ms)").c_str() : "");
                win_t0 = b;
                win_n = win_late = win_stall = 0;
                win_stall_max = 0.0;
            }
        } else {
            win_t0 = b;
        }
        last = b;
        have_last = true;
    }
    clk::time_point win_t0 = clk::now();
    int win_n = 0, win_late = 0, win_stall = 0;
    double win_stall_max = 0.0;
};

// RAC1_FRAME_PROF=2: no glFinish (the stages' CPU time as they run), each stage's GPU time from a time-elapsed
// query around it (its commands flushed at its end; read back R - 1 frames later), the host frame's period (mean, median, p95, the frames over 17.5 / 34 ms) and the
// game frames run per host frame.
struct FrameProf {
    static constexpr int N = 9;
    static constexpr int R = 4;  // the GPU queries' ring (frames in flight)
    const char* names[N] = {"update", "world", "glb_mobys", "capture", "gs_chain", "gpu_mobys", "gs_draw", "menu_shots", "swap"};
    int mode = std::getenv("RAC1_FRAME_PROF") != nullptr ? std::max(1, std::atoi(std::getenv("RAC1_FRAME_PROF"))) : 0;
    bool on = mode != 0;
    double acc[N] = {}, gpu[N] = {}, tcpu[N] = {};
    double tc = 0;  // the main thread's CPU time (not the wall's: the machine's other load left out)
    static double thread_ms() {
        return rac1::platform::thread_cpu_ms();
    }
    int frames = 0, gpu_frames = 0;
    // the whole run's host frames: their periods (present to present), the work before the present (the poll to
    // the swap, the pacing's wait left out) and the game frames each ran; printed at exit (report())
    std::vector<double> run_periods, run_work;
    std::chrono::steady_clock::time_point t_begin;
    int run_steps[5] = {};
    double cur[N] = {};  // (this host frame's stages: printed when the frame is long)
    int cur_steps = 0;
    uint64_t host_frames = 0;
    std::chrono::steady_clock::time_point t, frame_t0;
    bool have_frame_t0 = false;
    std::vector<double> periods;
    int steps_acc = 0;
    GLuint q[R][N + 1] = {};
    bool q_used[R] = {};
    int ring = 0;
    bool gpu_begun = false;
    void begin() {
        if (!on) return;
        t = std::chrono::steady_clock::now();
        t_begin = t;
        for (double& c : cur) c = 0;
        tc = thread_ms();
        if (mode == 2 && !gpu_begun && !rac1::vk::is_active()) {
            if (q[0][0] == 0) glGenQueries(R * (N + 1), &q[0][0]);
            glBeginQuery(GL_TIME_ELAPSED, q[ring][0]);
            gpu_begun = true;
        }
    }
    void steps(int n) {
        steps_acc += n;
        if (on) ++run_steps[std::clamp(n, 0, 4)];
        cur_steps = n;
    }
    void work_done() {  // (the host frame's work ended, its present next)
        if (on) run_work.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_begin).count());
    }
    // the whole run's distributions: the host frames' periods and work, the game frames per host frame
    void report() const {
        if (!on || run_periods.size() < 2) return;
        auto line = [](const char* what, std::vector<double> v) {
            std::sort(v.begin(), v.end());
            static const double edges[] = {8, 12, 15, 16.0, 17.4, 20, 25, 34, 50};
            int bins[10] = {};
            double sum = 0;
            for (double d : v) {
                int b = 0;
                while (b < 9 && d >= edges[b]) ++b;
                ++bins[b];
                sum += d;
            }
            const size_t n = v.size();
            std::printf("[prof] run %s: %zu frames, mean %.2f ms, median %.2f, p95 %.2f, p99 %.2f, max %.2f; ms <8 %d | 8-12 %d | 12-15 %d | 15-16 %d | 16-17.4 %d | 17.4-20 %d | 20-25 %d | "
                        "25-34 %d | 34-50 %d | >=50 %d\n",
                        what, n, sum / static_cast<double>(n), v[n / 2], v[n * 95 / 100], v[n * 99 / 100], v.back(), bins[0], bins[1], bins[2], bins[3], bins[4], bins[5], bins[6], bins[7],
                        bins[8], bins[9]);
        };
        line("host frame period", run_periods);
        if (!run_work.empty()) line("host frame work", run_work);
        std::printf("[prof] run game frames per host frame: 0: %d, 1: %d, 2: %d, 3: %d, 4+: %d\n", run_steps[0], run_steps[1], run_steps[2], run_steps[3], run_steps[4]);
    }
    void mark(int i) {
        if (!on) return;
        if (rac1::vk::is_active()) {
            if (mode == 1) rac1::vk::flush_cmd();
        } else if (mode == 1) {
            glFinish();
        } else if (gpu_begun) {  // (each stage's commands flushed with its query: the GPU's time on them, few idle gaps)
            glEndQuery(GL_TIME_ELAPSED);
            glFlush();
            if (i + 1 < N) glBeginQuery(GL_TIME_ELAPSED, q[ring][i + 1]);
        }
        const auto n = std::chrono::steady_clock::now();
        acc[i] += std::chrono::duration<double, std::milli>(n - t).count();
        cur[i] += std::chrono::duration<double, std::milli>(n - t).count();
        t = n;
        const double c = thread_ms();
        tcpu[i] += c - tc;
        tc = c;
    }
    void end_frame() {
        if (!on) return;
        const auto now = std::chrono::steady_clock::now();
        if (have_frame_t0) {
            periods.push_back(std::chrono::duration<double, std::milli>(now - frame_t0).count());
            run_periods.push_back(periods.back());
            // a long host frame: its stages, the time before its begin (the events' poll, the debug menu's) and the
            // game frames it ran
            static const double long_ms = std::getenv("RAC1_FRAME_PROF_LONG") != nullptr ? std::atof(std::getenv("RAC1_FRAME_PROF_LONG")) : 30.0;
            if (periods.back() > long_ms) {
                std::printf("[prof] long host frame %llu: %.1f ms, %d game frames; before begin %.1f;", static_cast<unsigned long long>(host_frames), periods.back(), cur_steps,
                            std::chrono::duration<double, std::milli>(t_begin - frame_t0).count());
                for (int i = 0; i < N; ++i)
                    if (cur[i] >= 0.5) std::printf(" %s %.1f", names[i], cur[i]);
                std::printf("\n");
            }
        }
        ++host_frames;
        frame_t0 = now;
        have_frame_t0 = true;
        if (mode == 2 && gpu_begun && !rac1::vk::is_active()) {
            gpu_begun = false;
            q_used[ring] = true;
            ring = (ring + 1) % R;
            if (q_used[ring]) {  // (the oldest frame's queries)
                for (int i = 0; i < N; ++i) {
                    GLuint64 ns = 0;
                    glGetQueryObjectui64v(q[ring][i], GL_QUERY_RESULT, &ns);
                    gpu[i] += static_cast<double>(ns) * 1e-6;
                }
                ++gpu_frames;
                q_used[ring] = false;
            }
        }
        if (++frames < 120) return;
        double total = 0;
        std::printf("[prof] ms/frame:");
        for (int i = 0; i < N; ++i) {
            std::printf(" %s %.2f", names[i], acc[i] / frames);
            total += acc[i];
            acc[i] = 0;
        }
        std::printf(" | total %.2f (moby VU1 programs, inside gs_chain: %.2f; inside update: moby skinning+poses %.2f, sub-mesh fill %.2f, texture groups %.2f, texture slots %.2f)\n", total / frames,
                    g_prof_vu_moby_ms / frames, g_prof_moby_skin_ms / frames, g_prof_moby_fill_ms / frames, g_prof_moby_tex_ms / frames, g_prof_moby_slots_ms / frames);
        if (mode == 2) {
            double gt = 0;
            std::printf("[prof] gpu ms/frame:");
            for (int i = 0; i < N; ++i) {
                std::printf(" %s %.2f", names[i], gpu_frames != 0 ? gpu[i] / gpu_frames : 0.0);
                gt += gpu[i];
                gpu[i] = 0;
            }
            std::printf(" | total %.2f\n", gpu_frames != 0 ? gt / gpu_frames : 0.0);
            gpu_frames = 0;
            double ct = 0;
            std::printf("[prof] thread cpu ms/frame:");
            for (int i = 0; i < N; ++i) {
                std::printf(" %s %.2f", names[i], tcpu[i] / frames);
                ct += tcpu[i];
                tcpu[i] = 0;
            }
            std::printf(" | total %.2f\n", ct / frames);
            if (!periods.empty()) {
                std::vector<double> p = periods;
                std::sort(p.begin(), p.end());
                double sum = 0;
                int over16 = 0, over33 = 0;
                for (double d : p) {
                    sum += d;
                    over16 += d > 17.5 ? 1 : 0;
                    over33 += d > 34.0 ? 1 : 0;
                }
                std::printf("[prof] host frame: mean %.2f ms (%.1f fps), median %.2f, p95 %.2f, max %.2f; over 17.5 ms %d / %zu, over 34 ms %d; game frames per host frame %.2f\n",
                            sum / static_cast<double>(p.size()), 1000.0 * static_cast<double>(p.size()) / sum, p[p.size() / 2], p[p.size() * 95 / 100], p.back(), over16, p.size(), over33,
                            static_cast<double>(steps_acc) / frames);
            }
        }
        periods.clear();
        steps_acc = 0;
        g_prof_vu_moby_ms = 0;
        g_prof_moby_skin_ms = g_prof_moby_fill_ms = g_prof_moby_tex_ms = g_prof_moby_slots_ms = 0;
        frames = 0;
    }
};

// The host's last world frame (the 3D, before the game's 2D), kept as the background of the
// full-screen menu (the PS2 captures its frame buffer when the menu opens, 0x2a0f18).
// orig: (host) the menu's captured frame
struct FrozenFrame {
    GLuint fbo = 0, tex = 0;
    rac1::vk::GpuImage vk_tex{};
    int w = 0, h = 0;
    bool valid() const { return rac1::vk::is_active() ? (vk_tex.image != VK_NULL_HANDLE) : (fbo != 0); }
    void vk_reset() {
        if (vk_tex.image != VK_NULL_HANDLE) rac1::vk::destroy_image_now(vk_tex);
        if (rac1::vk::is_active()) w = h = 0;
    }
    void vk_size(int cw, int ch) {
        if (vk_tex.image != VK_NULL_HANDLE && cw == w && ch == h) return;
        w = cw;
        h = ch;
        rac1::vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), VK_FORMAT_R8G8B8A8_UNORM,
                               VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                               VK_IMAGE_ASPECT_COLOR_BIT, vk_tex);
    }
    void gl_size(int cw, int ch) {
        if (fbo == 0) {
            glGenFramebuffers(1, &fbo);
            glGenTextures(1, &tex);
            rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &tex, "Frame captures (menu, fades)");
        }
        if (cw != w || ch != h) {
            w = cw;
            h = ch;
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        }
    }
    void capture(int cw, int ch) {
        if (rac1::vk::is_active()) {
            vk_size(cw, ch);
            rac1::vk::blit_image(rac1::vk::main_color_image(), 0, 0, w, h, vk_tex, 0, 0, w, h, VK_FILTER_NEAREST);
            return;
        }
        gl_size(cw, ch);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    // the part (x0, y0)..(x1, y1) of the picture over the whole of a `dw` x `dh` frame (a split screen's view of the pause menu)
    void blit_part(int x0, int y0, int x1, int y1, int dw, int dh) const {
        const bool same = x1 - x0 == dw && y1 - y0 == dh;
        if (rac1::vk::is_active()) {
            rac1::vk::blit_image(const_cast<rac1::vk::GpuImage&>(vk_tex), x0, y0, x1, y1, rac1::vk::main_color_image(), 0, 0, dw, dh,
                                 same ? VK_FILTER_NEAREST : VK_FILTER_LINEAR, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            return;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBlitFramebuffer(x0, y0, x1, y1, 0, 0, dw, dh, GL_COLOR_BUFFER_BIT, same ? GL_NEAREST : GL_LINEAR);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    void blit_to_screen() const {
        if (rac1::vk::is_active()) {
            if (vk_tex.image != VK_NULL_HANDLE) {
                auto& src = const_cast<rac1::vk::GpuImage&>(vk_tex);
                rac1::vk::blit_image(src, 0, 0, w, h, rac1::vk::main_color_image(), 0, 0, w, h, VK_FILTER_NEAREST,
                                     VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            }
            return;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
};

// orig: (host) Vulkan: the last frame of the game shown kept where it was drawn (the 3D's colour image, untouched until the next
// frame's start clears it) instead of copied into `last_shown` every frame (a full-window copy: 0.6 ms of GPU at 5120 x 1440); the
// copy made only when something reads it - a frame that draws over it (a fade, the pause menu, a blocking loop), the pause menu's
// store - before that clear. Not with the debug menu or its overlays drawn over the frame after the capture (they would be in it).
// RAC1_LAZY_CAPTURE=0: copied every frame, as before
struct LazyShown {
    bool pending = false;  // `dst`'s picture is still the main colour image's (w x h)
    int w = 0, h = 0;
    FrozenFrame* dst = nullptr;
    void resolve() {
        if (!pending) return;
        pending = false;
        if (dst != nullptr && rac1::vk::is_active() && rac1::vk::main_color_image().width == static_cast<uint32_t>(w) &&
            rac1::vk::main_color_image().height == static_cast<uint32_t>(h))
            dst->capture(w, h);
    }
};
LazyShown g_lazy_shown;

// Local split screen (docs/multi-hero-n.md 12, S1; testing, the extra heroes' RAC1_MULTIHERO_SPLIT): each view drawn as a
// whole frame by the usual draw (a path that is proven), copied into its part of a picture of the window's size, the
// picture put on the window once all views are in, then the debug menu over it. Two views: top and bottom, each drawn
// at its own size (the window's width, half its height: a 2:1 view, HUD whole); three or four: quarters, each its frame
// scaled to half. Vulkan: each view is a frame of its own that is not shown (rac::vk::begin_view_frame: what the drawers keep per
// frame stays the view's), the composed picture put on the window's frame after them. `g_split_overlay_off`: the views' draws leave out the debug menu
// and the screenshots (drawn once, over the composed picture)
struct SplitCompose {
    GLuint tex = 0, fbo = 0;
    rac1::vk::GpuImage vk_tex{};
    bool vk_clear = false;  // the Vulkan picture made dark at the next copy into it (inside a frame)
    int w = 0, h = 0;
    void vk_reset() {
        if (vk_tex.image != VK_NULL_HANDLE) rac1::vk::destroy_image_now(vk_tex);
        if (rac1::vk::is_active()) w = h = 0;
    }
    // `clear` false: the parts keep the last composed views (a host frame with no new game frame redraws view 1 alone)
    void begin(int win_w, int win_h, bool clear = true) {
        if (rac1::vk::is_active()) {
            if (vk_tex.image == VK_NULL_HANDLE || w != win_w || h != win_h) {
                clear = true;
                w = win_w;
                h = win_h;
                rac1::vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), VK_FORMAT_R8G8B8A8_UNORM,
                                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                       VK_IMAGE_ASPECT_COLOR_BIT, vk_tex);
            }
            vk_clear = clear;
            return;
        }
        if (tex == 0 || w != win_w || h != win_h) {
            clear = true;
            if (tex == 0) glGenTextures(1, &tex), glGenFramebuffers(1, &fbo);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, win_w, win_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glBindTexture(GL_TEXTURE_2D, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            w = win_w;
            h = win_h;
        }
        if (!clear) return;
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    // the window's picture (the view just drawn, `src_w` x `src_h` at its bottom-left) into view v's part (1-based) of
    // `views` (bottom-left origin: view 1 on top). Two views are drawn at their own size, half the window's height (the
    // prepare's split_half): copied as they are; three or four are whole frames, scaled to half
    static void part(int v, int views, int w, int h, int& dx0, int& dy0, int& dx1, int& dy1) {
        dx0 = 0, dy0 = 0, dx1 = w, dy1 = h;
        if (views == 2 && rac1::g_split_layout == 0) {  // (side by side, G3: view 1 on the left)
            dx0 = v == 1 ? 0 : w - w / 2, dx1 = dx0 + w / 2;
        } else if (views == 2 && rac1::g_split_layout == 1) {  // (top and bottom: view 1 on top)
            dy0 = v == 1 ? h - h / 2 : 0, dy1 = dy0 + h / 2;
        } else {
            const int col = (v - 1) % 2, row = (v - 1) / 2;
            dx0 = col * (w / 2), dx1 = dx0 + w / 2;
            dy0 = row == 0 ? h - h / 2 : 0, dy1 = dy0 + h / 2;
        }
    }
    void take(int v, int views, int src_w, int src_h) {
        int sx0 = 0, sy0 = 0, sx1 = src_w, sy1 = src_h, dx0, dy0, dx1, dy1;
        part(v, views, w, h, dx0, dy0, dx1, dy1);
        if (rac1::vk::is_active()) {  // (the view's frame, still open: its colour image, the rows bottom-up as OpenGL's)
            if (vk_clear) {
                vk_clear = false;
                rac1::vk::end_rendering();
                rac1::vk::transition_image(rac1::vk::cmd(), vk_tex, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                const VkClearColorValue dark{{0.0f, 0.0f, 0.0f, 1.0f}};
                const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                vkCmdClearColorImage(rac1::vk::cmd(), vk_tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dark, 1, &all);
            }
            const bool same = sx1 == dx1 - dx0 && sy1 == dy1 - dy0;
            rac1::vk::blit_image(rac1::vk::main_color_image(), sx0, sy0, sx1, sy1, vk_tex, dx0, dy0, dx1, dy1, same ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
            return;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        glDisable(GL_SCISSOR_TEST);
        glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    void keep(FrozenFrame& f) {  // the composed picture as the last shown, not yet on the window (a frame completed the host frame after)
        if (rac1::vk::is_active()) {  // (in the last view's frame, still open)
            f.vk_size(w, h);
            rac1::vk::blit_image(vk_tex, 0, 0, w, h, f.vk_tex, 0, 0, w, h, VK_FILTER_NEAREST);
            return;
        }
        f.gl_size(w, h);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, f.fbo);
        glDisable(GL_SCISSOR_TEST);
        glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    void put() {  // the composed picture on the window
        if (rac1::vk::is_active()) {  // (the window's own frame: the last view's ended by it)
            rac1::vk::begin_frame(w, h, 0.0f, 0.0f, 0.0f, 1.0f);
            rac1::vk::blit_image(vk_tex, 0, 0, w, h, rac1::vk::main_color_image(), 0, 0, w, h, VK_FILTER_NEAREST,
                                 VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            return;
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glDisable(GL_SCISSOR_TEST);
        glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
};
SplitCompose g_split;
SplitCompose g_split_done;  // (a composed picture completed beside the next update, put on the window at that host frame's end)
bool g_split_overlay_off = false;
// free mode's own pause menu (15.16): the room menu's frame is drawn over the world's picture of this very host frame, kept as `last_shown`
// (RAC1_ROOM_MENU_LIVE=0: the still picture the menu opened on)
bool g_room_live_bg = false;
// the pause menu in a split screen (Daino, 12/12, as Deadlocked's): the one menu's frame drawn once for each view, at the view's
// size, over that view's part of the picture the menu opened on. The view being drawn (1-based; 0: none), and of how many
int g_split_menu_view = 0, g_split_menu_views = 0;
bool g_split_shadows_on = false;  // (the update's mrp_shadows_begin_frame argument: each split view's drawing starts the same)
// the 3D's render scale while a split frame's views are drawn, times the options' (Render Resolution). 1 by default: half
// scale for three or four views (each shown at half) gained nothing, the views' cost being the CPU's (the MRP world's scene
// per view, multi-hero-n.md 12.13). Testing: RAC1_MULTIHERO_SPLIT_SCALE=<percent>
float g_split_scale = 1.0f;

// Options > Graphics > Render Resolution: the MRP's 3D (world, sky, mobys) drawn into a buffer of its own at a
// fraction of the window's resolution (0.5 .. 2), then put on the window - its colour scaled (linear), its depth (nearest: the
// GS replica's 3D effects are tested against it) - before the effects and the 2D (HUD, text, menus) are drawn at the window's
// resolution. Host code: the game's state is not touched.
// orig: (host) the render scale's buffer
struct ScaledScene {
    GLuint fbo = 0, col = 0, dep = 0;
    int w = 0, h = 0;      // the buffer (the window times the scale)
    float s = 1.0f;
    bool on = false;       // this frame's 3D is drawn into it
    bool warned = false;
    // the frame's 3D starts: the buffer bound and cleared
    void begin(int win_w, int win_h, float scale) {
        s = scale;
        const int bw = std::max(1, static_cast<int>(std::lround(win_w * scale))), bh = std::max(1, static_cast<int>(std::lround(win_h * scale)));
        if (rac1::vk::is_active()) {
            w = bw;
            h = bh;
            rac1::vk::scaled_scene_begin(win_w, win_h, bw, bh);
            on = true;
            return;
        }
        if (fbo == 0) {
            glGenFramebuffers(1, &fbo);
            glGenTextures(1, &col);
            rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &col, "Render scale buffer");
            glGenRenderbuffers(1, &dep);
            rac1::prof::gl_track_n(rac1::prof::kGlRenderbuffer, 1, &dep, "Render scale buffer");
        }
        if (bw != w || bh != h) {
            w = bw;
            h = bh;
            glBindTexture(GL_TEXTURE_2D, col);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glBindRenderbuffer(GL_RENDERBUFFER, dep);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, col, 0);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, dep);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glViewport(0, 0, w, h);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);  // (the stencil: the ambient occlusion's moby mark starts at 0)
        on = true;
    }
    // a window viewport in the buffer
    rac1::gs::Viewport scaled(const rac1::gs::Viewport& v) const {
        rac1::gs::Viewport r = v;
        r.x = static_cast<int>(std::lround(v.x * s));
        r.y = static_cast<int>(std::lround(v.y * s));
        r.w = static_cast<int>(std::lround(v.w * s));
        r.h = static_cast<int>(std::lround(v.h * s));
        return r;
    }
    // the 3D put on the window (colour and depth), the window's framebuffer bound again
    void end(int win_w, int win_h) {
        if (!on) return;
        on = false;
        if (rac1::vk::is_active()) {
            rac1::vk::scaled_scene_end(win_w, win_h);
            return;
        }
        if (!warned)
            while (glGetError() != GL_NO_ERROR) {
            }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBlitFramebuffer(0, 0, w, h, 0, 0, win_w, win_h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBlitFramebuffer(0, 0, w, h, 0, 0, win_w, win_h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        if (!warned) {
            if (const GLenum e = glGetError(); e != GL_NO_ERROR) std::fprintf(stderr, "[graphics] render scale: the depth blit failed (GL error 0x%x)\n", e);
            warned = true;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, win_w, win_h);
    }
};
ScaledScene g_scaled_scene;

// The picture of a frame the game draws in order to store it. The Vendor's screens' draw (0x2a02b0) renders a
// frame of the game, shows it (a vsync wait the host makes a frame of its own: EeVsyncFrame::Scene) and stores the GS frame
// buffer's picture in EE memory (0x1f99c0 / 0x2a0f18); every later frame of the screens puts that picture back into the frame
// buffer first (0x2a0fc8) and draws over it. The GS replica draws no pixels into its memory, so the host keeps that frame's
// picture (the window's) and, when the game stores the frame buffer, writes it into the replica's memory at the frame, at the
// frame's resolution (store()); the game's transfer back into the frame is a primitive of type 7 (Gs::set_screen_area), drawn
// here: the kept picture at the window's resolution when the replica's frame holds what store() put there, else the replica's
// frame over the frame's 4:3 area.
// orig: (host) the frame buffer's picture a stored frame leaves
struct ScenePicture {
    FrozenFrame pic;                     // the window's picture of the frame
    int x0 = 0, y0 = 0, cw = 0, ch = 0;  // its 4:3 area (window pixels from the bottom left)
    int view[4] = {0, 0, 0, 0};          // the viewport it was drawn in (a window resized since: the frame's picture drawn instead)
    bool pending = false;                // kept, not yet written into the replica's memory
    // the last picture shown (rac1-native's `displayed`) and its viewport: what the frame buffer holds when a store
    // comes with no Scene frame kept (the pause menu's start 0x276368 stores the frame of the gameplay frame before it)
    const FrozenFrame* shown = nullptr;
    bool menu_pic = false;  // `pic` holds the frame the pause menu's start stored (its background, at the window's resolution)
    int shown_view[4] = {0, 0, 0, 0};
    uint64_t hash = 0;                   // the frame's pixels as store() wrote them (0: none)
    uint64_t match_id = 0;               // last TexImage::id confirmed to match `hash`
    GLuint rb_fbo = 0, rb_tex = 0;       // the frame's resolution: the picture read back / the replica's frame drawn
    rac1::vk::GpuImage vk_rb_tex{};
    int rb_w = 0, rb_h = 0;
    static uint64_t hash_of(const uint32_t* px, size_t n) {
        uint64_t h = 1469598103934665603ull;
        for (size_t i = 0; i < n; ++i) h = (h ^ px[i]) * 1099511628211ull;
        return h == 0 ? 1 : h;
    }
    void target(int w, int h) {  // the frame-sized texture and its framebuffer
        if (rac1::vk::is_active()) {
            if (vk_rb_tex.image == VK_NULL_HANDLE || rb_w != w || rb_h != h) {
                rb_w = w;
                rb_h = h;
                rac1::vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), VK_FORMAT_R8G8B8A8_UNORM,
                                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                       VK_IMAGE_ASPECT_COLOR_BIT, vk_rb_tex);
            }
            return;
        }
        if (rb_fbo == 0) {
            glGenFramebuffers(1, &rb_fbo);
            glGenTextures(1, &rb_tex);
            rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &rb_tex, "Frame captures (menu, fades)");
        }
        if (rb_w != w || rb_h != h) {
            rb_w = w;
            rb_h = h;
            glBindTexture(GL_TEXTURE_2D, rb_tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glBindFramebuffer(GL_FRAMEBUFFER, rb_fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rb_tex, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
    }
    // after a Scene frame is drawn: the window's picture kept (the frame's 4:3 area: the viewport narrowed by the widescreen view)
    void keep(int w, int h, int vx, int vy, int vw, int vh) {
        pic.capture(w, h);
        cw = static_cast<int>(static_cast<float>(vw) / g_view_widen);
        ch = vh;
        x0 = vx + (vw - cw) / 2;
        y0 = vy;
        view[0] = vx;
        view[1] = vy;
        view[2] = vw;
        view[3] = vh;
        pending = true;
    }
    // the game reads the GS memory at block bp (libgraph's store): at the frame, the kept picture written there first, once
    // the Scene frame (or on-demand when the pause menu stores the last frame shown), read back at the frame's resolution
    GLuint pf_fbo = 0, pf_tex = 0, pf_pbo = 0;
    GLsync pf_fence = nullptr;
    rac1::vk::GpuImage vk_pf_tex{};
    rac1::vk::GpuBuffer vk_pf_buf{};
    int pf_w = 0, pf_h = 0;
    bool pf_valid = false;
    void vk_reset() {
        pic.vk_reset();
        if (vk_rb_tex.image != VK_NULL_HANDLE) rac1::vk::destroy_image_now(vk_rb_tex);
        if (vk_pf_tex.image != VK_NULL_HANDLE) rac1::vk::destroy_image_now(vk_pf_tex);
        rac1::vk::destroy_buffer_now(vk_pf_buf);
        pf_valid = false;
    }
    void prefetch(const FrozenFrame& src, int vx, int vy, int vw, int vh) {
        const uint32_t frame = lwu(0x0013cf20);
        const int w = static_cast<int>(((frame >> 16) & 0x3f) * 64), h = static_cast<int>(lhu(0x001518d2));
        if (w == 0 || h == 0 || !src.valid()) return;
        const int scw = static_cast<int>(static_cast<float>(vw) / g_view_widen), sx0 = vx + (vw - scw) / 2;
        if (rac1::vk::is_active()) {
            if (vk_pf_tex.image == VK_NULL_HANDLE || pf_w != w || pf_h != h) {
                pf_w = w;
                pf_h = h;
                rac1::vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), VK_FORMAT_R8G8B8A8_UNORM,
                                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                       VK_IMAGE_ASPECT_COLOR_BIT, vk_pf_tex);
                rac1::vk::create_buffer(static_cast<VkDeviceSize>(w) * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                        rac1::vk::readback_memory_flags(), vk_pf_buf, true);  // (cached: the store reads it ~50 times)
            }
            auto& src_img = const_cast<rac1::vk::GpuImage&>(src.vk_tex);
            rac1::vk::blit_image(src_img, sx0, vy, sx0 + scw, vy + vh, vk_pf_tex, 0, h, w, 0, VK_FILTER_LINEAR,
                                 VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            rac1::vk::submit_immediate([&](VkCommandBuffer cb) {
                VkBufferImageCopy copy{};
                copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
                copy.imageExtent = {static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1};
                vkCmdCopyImageToBuffer(cb, vk_pf_tex.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, vk_pf_buf.buffer, 1, &copy);
            });
            pf_valid = true;
            return;
        }
        if (pf_fbo == 0) {
            glGenFramebuffers(1, &pf_fbo);
            glGenTextures(1, &pf_tex);
            rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &pf_tex, "Frame captures (menu, fades)");
            glGenBuffers(1, &pf_pbo);
            rac1::prof::gl_track_n(rac1::prof::kGlBuffer, 1, &pf_pbo, "Frame captures (menu, fades)");
        }
        if (pf_w != w || pf_h != h) {
            pf_w = w;
            pf_h = h;
            glBindTexture(GL_TEXTURE_2D, pf_tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glBindFramebuffer(GL_FRAMEBUFFER, pf_fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, pf_tex, 0);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, pf_pbo);
            glBufferData(GL_PIXEL_PACK_BUFFER, static_cast<GLsizeiptr>(w) * h * 4, nullptr, GL_STREAM_READ);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        }
        glBindFramebuffer(GL_READ_FRAMEBUFFER, src.fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, pf_fbo);
        glBlitFramebuffer(sx0, vy, sx0 + scw, vy + vh, 0, h, w, 0, GL_COLOR_BUFFER_BIT, GL_LINEAR);  // (row 0 the frame's top)
        glBindFramebuffer(GL_READ_FRAMEBUFFER, pf_fbo);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pf_pbo);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (pf_fence != nullptr) glDeleteSync(pf_fence);
        pf_fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        pf_valid = true;
    }
    void store(uint32_t bp, uint32_t psm) {
        g_lazy_shown.resolve();  // (the last picture shown, still in the 3D's colour image: copied now)
        const bool from_shown = !pending && shown != nullptr && shown->valid();
        if ((!pending && !from_shown) || psm != 0) return;
        const uint32_t frame = lwu(0x0013cf20);  // FRAME_1 of the frame's draw environment 0x13cf10 (render_passes.cpp)
        const uint32_t fbp = frame & 0x1ff, fbw = (frame >> 16) & 0x3f, fh = lhu(0x001518d2);
        if (fbw == 0 || fh == 0 || bp < fbp * 32 || bp >= fbp * 32 + fbw * 64 * fh * 4 / 256) return;
        const int w = static_cast<int>(fbw * 64), h = static_cast<int>(fh);
        if (rac1::vk::is_active()) {
            // (the copy of the last picture shown made once for the store's 16 KB blocks, 0x2a0f18's loop: `shown` changes only with
            // a frame shown, which ends pf_valid; each copy outside a frame is a submit and a fence wait)
            if ((from_shown && (!pf_valid || !menu_pic)) || !pf_valid) {
                if (from_shown) {
                    if (!pic.valid() || pic.w != shown->w || pic.h != shown->h) pic.capture(shown->w, shown->h);
                    auto& src_img = const_cast<rac1::vk::GpuImage&>(shown->vk_tex);
                    rac1::vk::blit_image(src_img, 0, 0, shown->w, shown->h, pic.vk_tex, 0, 0, shown->w, shown->h, VK_FILTER_NEAREST);
                    for (int i = 0; i < 4; ++i) view[i] = shown_view[i];
                    menu_pic = true;
                } else {
                    menu_pic = false;
                }
                if (!pf_valid) prefetch(from_shown ? *shown : pic, view[0], view[1], view[2], view[3]);
                rac1::vk::flush_cmd();
            } else if (!from_shown) {
                menu_pic = false;
            }
            if (!pf_valid || w != pf_w || h != pf_h || vk_pf_buf.mapped == nullptr) return;
            pending = false;
            LoadProf prof_all("the stored picture (libgraph's store)");
            std::vector<uint32_t> px(static_cast<size_t>(w) * h);
            std::memcpy(px.data(), vk_pf_buf.mapped, px.size() * 4);
            for (uint32_t& c : px) c = (c & 0x00ffffffu) | 0x80000000u;
            rac1::gs::gs_global().write_ct32_rect(fbp * 32, fbw, static_cast<uint32_t>(w), static_cast<uint32_t>(h), px.data());
            if (!from_shown) {
                hash = hash_of(px.data(), px.size());
                match_id = 0;
            }
            return;
        }
        if (from_shown || !pf_valid) {
            GLint dfb = 0, rfb = 0;
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dfb);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rfb);
            if (from_shown) {  // (the last picture shown, kept whole as the picture the menu draws over: a GPU copy)
                if (pic.fbo == 0 || pic.w != shown->w || pic.h != shown->h) pic.capture(shown->w, shown->h);  // (its set-up)
                glBindFramebuffer(GL_READ_FRAMEBUFFER, shown->fbo);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, pic.fbo);
                glBlitFramebuffer(0, 0, shown->w, shown->h, 0, 0, shown->w, shown->h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
                for (int i = 0; i < 4; ++i) view[i] = shown_view[i];
                menu_pic = true;
            } else {
                menu_pic = false;
            }
            if (!pf_valid) prefetch(from_shown ? *shown : pic, view[0], view[1], view[2], view[3]);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(dfb));
            glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(rfb));
        } else {
            menu_pic = false;
        }
        if (!pf_valid || w != pf_w || h != pf_h) return;
        pending = false;  // (pf_valid kept: the store's next 16 KB blocks, 0x2a0f18's loop, read the same picture; the next frame shown ends it)
        LoadProf prof_all("the stored picture (libgraph's store)");
        // (the Scene frame is also the last frame shown: its read-back is the same picture)
        if (pf_fence != nullptr) glClientWaitSync(pf_fence, GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000ull);
        std::vector<uint32_t> px(static_cast<size_t>(w) * h);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pf_pbo);
        if (const void* m = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, static_cast<GLsizeiptr>(px.size()) * 4, GL_MAP_READ_BIT)) {
            std::memcpy(px.data(), m, px.size() * 4);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        for (uint32_t& c : px) c = (c & 0x00ffffffu) | 0x80000000u;  // (the alpha the frame's pixels are drawn with, 0x80)
        rac1::gs::gs_global().write_ct32_rect(fbp * 32, fbw, static_cast<uint32_t>(w), static_cast<uint32_t>(h), px.data());
        if (!from_shown) {
            hash = hash_of(px.data(), px.size());  // (the Vendor's copy back drawn at the window's resolution: its own picture only)
            match_id = 0;
        }
    }
    // a whole picture of the window's size over the frame being drawn (a private Vendor's background: the world's, just drawn)
    static void put_whole(FrozenFrame& f) {
        if (rac1::vk::is_active()) {
            int win[4] = {0, 0, 0, 0};
            rac1::vk::get_viewport(win);
            rac1::vk::blit_image(f.vk_tex, 0, 0, f.w, f.h, rac1::vk::active_color_image(), 0, 0, f.w, f.h, VK_FILTER_NEAREST,
                                 VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            rac1::vk::set_viewport(win[0], win[1], win[2], win[3]);
            return;
        }
        GLint screen = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &screen);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, f.fbo);
        glBlitFramebuffer(0, 0, f.w, f.h, 0, 0, f.w, f.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(screen));
    }
    // the replica's frame after the game put a picture back (gs_draw's Viewport::screen_picture)
    void draw(const rac1::gs::TexImage& img, const rac1::gs::Viewport& vp) {
        const bool same_view = view[0] == vp.x && view[1] == vp.y && view[2] == vp.w && view[3] == vp.h;
        if (rac1::vk::is_active()) {
            int win[4] = {0, 0, 0, 0};
            rac1::vk::get_viewport(win);
            if (hash != 0 && pic.valid() && same_view && (img.id == match_id || hash_of(img.px.data(), img.px.size()) == hash)) {
                match_id = img.id;
                rac1::vk::blit_image(pic.vk_tex, 0, 0, pic.w, pic.h, rac1::vk::active_color_image(), 0, 0, pic.w, pic.h,
                                     VK_FILTER_NEAREST, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            } else {
                target(img.w, img.h);
                rac1::vk::upload_image_2d(vk_rb_tex, img.px.data(), img.px.size() * 4);
                const int fw = static_cast<int>(static_cast<float>(vp.w) * vp.xscale), fx = vp.x + (vp.w - fw) / 2;
                rac1::vk::blit_image(vk_rb_tex, 0, 0, img.w, img.h, rac1::vk::active_color_image(), fx, vp.y + vp.h, fx + fw, vp.y,
                                     VK_FILTER_LINEAR, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            }
            rac1::vk::set_viewport(win[0], win[1], win[2], win[3]);
            return;
        }
        GLint screen = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &screen);
        int win[4] = {0, 0, 0, 0};
        glGetIntegerv(GL_VIEWPORT, win);
        if (hash != 0 && pic.fbo != 0 && same_view && (img.id == match_id || hash_of(img.px.data(), img.px.size()) == hash)) {  // the picture kept, at the window's resolution
            match_id = img.id;
            glBindFramebuffer(GL_READ_FRAMEBUFFER, pic.fbo);
            glBlitFramebuffer(0, 0, pic.w, pic.h, 0, 0, pic.w, pic.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        } else {  // the replica's frame over the frame's 4:3 area
            target(img.w, img.h);
            glBindTexture(GL_TEXTURE_2D, rb_tex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, img.w, img.h, GL_RGBA, GL_UNSIGNED_BYTE, img.px.data());
            const int fw = static_cast<int>(static_cast<float>(vp.w) * vp.xscale), fx = vp.x + (vp.w - fw) / 2;
            glBindFramebuffer(GL_READ_FRAMEBUFFER, rb_fbo);
            glBlitFramebuffer(0, 0, img.w, img.h, fx, vp.y + vp.h, fx + fw, vp.y, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(screen));
        glViewport(win[0], win[1], win[2], win[3]);
    }
};
ScenePicture g_scene_pic;
FrozenFrame* g_room_vendor_bg = nullptr;  // (a player's own Vendor online: the world's picture behind it)
// the game mode (0x15f5c4) when the last game update began: the mode whose code built the frame's packets
int32_t g_mode_at_update = 0;

// The movie's picture on the screen (the PS2's player uploads each decoded picture to the GS
// frame buffer at a vblank): a texture blitted over the game's 4:3 area, row 0 at the top.
// orig: (host) the movie player's display
struct MoviePicture {
    GLuint fbo = 0, tex = 0;
    rac1::vk::GpuImage vk_tex{};
    int w = 0, h = 0;
    void vk_reset() {
        if (vk_tex.image != VK_NULL_HANDLE) rac1::vk::destroy_image_now(vk_tex);
        if (rac1::vk::is_active()) w = h = 0;
    }
    // the picture over the rectangle x0..x1, y0 (its bottom)..y1 (its top) of the frame (the viewport's coordinates)
    void draw_rect(const std::vector<uint8_t>& rgba, int pw, int ph, int x0, int y0, int x1, int y1) {
        if (rac1::vk::is_active()) {
            if (vk_tex.image == VK_NULL_HANDLE || pw != w || ph != h) {
                if (vk_tex.image != VK_NULL_HANDLE) rac1::vk::destroy_image_now(vk_tex);
                w = pw;
                h = ph;
                rac1::vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), VK_FORMAT_R8G8B8A8_UNORM,
                                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                       VK_IMAGE_ASPECT_COLOR_BIT, vk_tex);
            }
            rac1::vk::upload_image_2d(vk_tex, rgba.data(), rgba.size());
            rac1::vk::blit_image(vk_tex, 0, 0, w, h, rac1::vk::main_color_image(), x0, y1, x1, y0, VK_FILTER_LINEAR, VK_IMAGE_ASPECT_COLOR_BIT,
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            return;
        }
        if (fbo == 0) {
            glGenFramebuffers(1, &fbo);
            glGenTextures(1, &tex);
            rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &tex, "Room movie picture");
        }
        glBindTexture(GL_TEXTURE_2D, tex);
        if (pw != w || ph != h) {
            w = pw;
            h = ph;
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        }
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBlitFramebuffer(0, 0, w, h, x0, y1, x1, y0, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    void draw(const std::vector<uint8_t>& rgba, int pw, int ph, int vx, int vy, int vw, int vh) {
        const int cw = static_cast<int>(static_cast<float>(vw) / g_view_widen);  // (4:3 in widescreen)
        const int x0 = vx + (vw - cw) / 2;
        if (rac1::vk::is_active()) {
            if (vk_tex.image == VK_NULL_HANDLE || pw != w || ph != h) {
                w = pw;
                h = ph;
                rac1::vk::create_image(static_cast<uint32_t>(w), static_cast<uint32_t>(h), VK_FORMAT_R8G8B8A8_UNORM,
                                       VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                       VK_IMAGE_ASPECT_COLOR_BIT, vk_tex);
            }
            rac1::vk::upload_image_2d(vk_tex, rgba.data(), rgba.size());
            rac1::vk::blit_image(vk_tex, 0, 0, w, h, rac1::vk::main_color_image(), x0, vy + vh, x0 + cw, vy,
                                 VK_FILTER_LINEAR, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            return;
        }
        if (fbo == 0) {
            glGenFramebuffers(1, &fbo);
            glGenTextures(1, &tex);
            rac1::prof::gl_track_n(rac1::prof::kGlTexture, 1, &tex, "Movie picture");
        }
        glBindTexture(GL_TEXTURE_2D, tex);
        if (pw != w || ph != h) {
            w = pw;
            h = ph;
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        }
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBlitFramebuffer(0, 0, w, h, x0, vy + vh, x0 + cw, vy, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
};

// The GS memory layout and the two draw environments the boot module's GS start (0x1f34e8 and
// 0x1fa978 in the base ELF, not ported) leaves, NTSC: the frame buffers at 0 / 0xe0000 bytes
// (0x15ee80 / 0x15ee84), the z buffer 0x1b0000 (0x15ee88), the textures from 0x280000
// (0x15ee8c) (the stores at 0x1f356c..0x1f359c); the libgraph block 0x151780 (*(0x15eeb8)):
// +0x150.. the sizes, PSMs, frame pages and z page (the stores at 0x1fa9ec..0x1faa64), the
// draw environments +0x40 (512 x 416, the frame 0xe0000, z test 3, z PSMZ24 0x31) and +0xd0
// (512 x 448, the frame 0, no z) after their A+D GIF tags +0x30 / +0xc0 (0x1faa84..0x1fac10).
// The game's frames CALL them (0x200f40 +0x30, 0x201040 +0xc0); a render to texture ends with
// the first, which puts the screen's frame back.
// orig: (host) a part of the boot module's GS start (0x001f34e8 / 0x001fa978, not ported)
void gs_memory_and_draw_envs() {
    sw(0x0015ee8c, NOT_ADDR(0x280000));
    sw(0x0015ee84, 0xe0000);
    sw(0x0015ee88, NOT_ADDR(0x1b0000));
    sw(0x0015ee80, 0);
    constexpr uint32_t G = 0x00151780;
    sw(0x0015eeb8, G);
    sh(G + 0x156, lwu(0x0015ee84) >> 13);
    sh(G + 0x16e, lwu(0x0015ee88) >> 13);
    sh(G + 0x150, 0x200);
    sh(G + 0x152, 0x1a0);
    sh(G + 0x16c, 0x31);
    sh(G + 0x15e, lwu(0x0015ee80) >> 13);
    sh(G + 0x158, 0x200);
    sh(G + 0x15a, 0x1c0);
    sh(G + 0x168, 0);
    sh(G + 0x16a, 0);
    sw(G + 0x170, 0);
    sh(G + 0x15c, 0);
    sh(G + 0x154, 0);
    sh(G + 0x164, 0);
    gs_set_def_draw_env(G + 0x40, lh(G + 0x154), lh(G + 0x150), lh(G + 0x152), 3, lh(G + 0x16c));
    sd(G + 0x40, (ld(G + 0x40) & ~0x1ffull) | static_cast<uint64_t>(lh(G + 0x156) & 0x1ff));
    sd(G + 0x50, static_cast<uint64_t>(static_cast<int64_t>(lh(G + 0x16e))) | (static_cast<uint64_t>(lhu(G + 0x16c) & 0xf) << 24));
    gs_set_def_draw_env(G + 0xd0, lh(G + 0x15c), lh(G + 0x158), lh(G + 0x15a), 0, 0);
    sd(G + 0xd0, (ld(G + 0xd0) & ~0x1ffull) | static_cast<uint64_t>(lh(G + 0x15e) & 0x1ff));
    for (uint32_t t : {G + 0x30, G + 0xc0}) {
        sd(t, 0x1000000000008008ull);
        sd(t + 8, 0xe);
    }
}

// The overlay image the ported code runs on. On the PS2 the base ELF's overlay load (0x12d8f8,
// after the level's files are read) copies the level's own overlay executable out of its level
// data: every level has its own build of the engine, linked at its own addresses
// (~80% of Veldin's functions are the same code in each level,
// but the overlay's globals, tables and code all move). The ports in src/game/ovl are Veldin's
// build, with Veldin's addresses, made relocatable (ADR 0008): the played level's own overlay is
// loaded (its code, data, its moby class / camera / sound tables) and the ports translate their
// overlay addresses onto it (OV / OVF); the level's own classes run their level-tagged ports.
// orig: (host) stands in for 0x0012d8f8 (the overlay load)
void engine_image_load(int played) {
    // ADR 0008: every level on its own overlay by default; RAC1_OWN_OVERLAY=0 runs
    // every level on Veldin's image instead (the stand-in of for comparison)
    static const bool own = [] {
        const char* e = std::getenv("RAC1_OWN_OVERLAY");
        return e == nullptr || std::strcmp(e, "0") != 0;
    }();
    const int level = own ? played : 0;
    mobys_state_close();  // (the mobys' native words back in EE memory before the files' copies: mobys_state.h)
    LevelLoader::load_level_overlay(level);  // (after the level's files, as the PS2: their load writes into the overlay's data, which this copy restores)
    ovl_reloc_set_level(level);
    tables::overlay_loaded(level);  // (the overlay's static tables from the level cache: game/ovl/cached_tables.h)
    coll_state_import();  // (the image's words of the collision's hit and hit list taken into their native state)
    cameras_state_import();  // (the overlay's image carries the cameras' words: their object taken from it, cameras_state.h)
    mobys_state_close();  // (no level's mobys until its load ends: mobys_state.h)
}

// The boot module's loader (0x204428: the level's files and sound bank, its reply callback
// 0x22dd78 the boot module's own code) runs before the base ELF loads the overlay: no overlay
// is there, so no overlay translation while it runs (ADR 0008; identity on Veldin).
// orig: (host) the boot module's load before the overlay load 0x12d8f8
template <class F>
auto boot_loader_run(F f) {
    // (the identity, OVL_NONE; on the NTSC-U disc level 0 is that already, on another region's disc it is not)
    const int level = ovl_reloc_level();
    const bool was = !ovl_reloc_identity();
    if (was) ovl_reloc_set_level(OVL_NONE);
    const auto r = f();
    if (was) ovl_reloc_set_level(level);
    return r;
}

// The host's side of a level start: its renderers' copy of the level (geometry, textures, the
// class models), then the overlay image (the overlay load, 0x12d8f8, as above).
// orig: (host) the level's assets for the host renderers, the overlay load
bool level_host_load(int level) {
    if (!disc_has_level(level)) {
        std::fprintf(stderr, "rac1-native: level %d is not on the disc image\n", level);
        return false;
    }
    LoadProf prof_all("level_host_load");
    std::optional<LoadProf> prof("  gs_texture_cache_clear, moby_models_release");
#if defined(__WIIU__)
    if (false) {  // (no OpenGL: its entry points are stand-ins, wiiu_gl_none.cpp)
#else
    if (!rac1::vk::is_active() && glad_glDeleteTextures != nullptr) {
#endif
        gs_texture_cache_clear();
        moby_models_release();
    }
    prof.reset();
    LevelLoader::load_level_wad(level);
    prof.emplace("  engine_image_load");
    engine_image_load(level);
    g_moby_glb_dir = rac1::io::asset_path("generated/moby_glb/level" + std::to_string(level));
    return true;
}

// The next level's files read ahead, on worker threads, from the level exit's start: the host's copy of its
// files (its core decompressed: LevelLoader::prefetch) and the disc's sectors the level exit's load will read (the level's
// header, its data and gameplay files: the OS reads them into its cache). Nothing of the game's state is touched: its own
// reads still happen at its load's steps, in its order; they find the disc's sectors in the host's cache.
// orig: (host) a read ahead of the level's files
void level_prefetch(int level) {
#if defined(__WIIU__)
#if !defined(__WIIU__)
    if (!disc_has_level(level)) return;
    LevelLoader::prefetch(level);
    // (the modern renderer's world asset and textures read and decoded on a worker too, while the loading screen or the story's
    // movies play: else read on the main thread at the level's first frame, 80 ms with the file in the system's cache and 300 to
    // 500 ms from the disk - the picture frozen at the level's start, the sound going on alone)
    mrp_world_prefetch(level);
    const uint32_t header_lba = lwu(0x0013a448 + static_cast<uint32_t>(level) * 8);  // (the table of contents, read at the start: toc_read)
    if (header_lba == 0) return;
    std::thread([header_lba] {
        std::vector<uint8_t> h(5 * 2048);
        if (!disc_read(header_lba, 5, h.data())) return;
        auto word = [&h](uint32_t o) { return rac1::le32(&h[o]); };
        for (uint32_t o : {0x08u, 0x10u, 0x18u}) disc_will_need(word(o), word(o + 4));  // (0x13a4e8 the data, 0x13a4f0 / 0x13a4f8 the gameplay NTSC / PAL)
    }).detach();
#else
    // (the Wii U: the modern renderer's world asset alone, read and derived on a core-0 thread while the loading screen or the
    // movies play - mrp_world_prefetch; the disc's files are left to the game's own reads, which the SD serves)
    mrp_world_prefetch(level);
#endif
#else
    if (!disc_has_level(level)) return;
    LevelLoader::prefetch(level);
    // (the modern renderer's world asset and textures read and decoded on a worker too, while the loading screen or the story's
    // movies play: else read on the main thread at the level's first frame, 80 ms with the file in the system's cache and 300 to
    // 500 ms from the disk - the picture frozen at the level's start, the sound going on alone)
    mrp_world_prefetch(level);
    const uint32_t header_lba = lwu(0x0013a448 + static_cast<uint32_t>(level) * 8);  // (the table of contents, read at the start: toc_read)
    if (header_lba == 0) return;
    std::thread([header_lba] {
        std::vector<uint8_t> h(5 * 2048);
        if (!disc_read(header_lba, 5, h.data())) return;
        auto word = [&h](uint32_t o) { uint32_t v = 0; std::memcpy(&v, &h[o], 4); return v; };
        for (uint32_t o : {0x08u, 0x10u, 0x18u}) disc_will_need(word(o), word(o + 4));  // (0x13a4e8 the data, 0x13a4f0 / 0x13a4f8 the gameplay NTSC / PAL)
    }).detach();
#endif
}

// After the level exit (0x292e08) the overlay's main returns to the base ELF's main loop
// (0x12d9d8), whose overlay load (0x12d8f8) jumps to the new overlay's entry: the level starts
// as at boot (0x245c28). When the exit's last card did not finish loading the level (its loop
// left early), the host reads its files as the boot does (0x12f368, 0x204428).
// orig: (host) the base ELF's main loop between two overlays
bool level_enter(bool files_read) {
    const int level = lw(0x0015ed84);
    if (!files_read && !boot_loader_run([&] {
            if (!level_header_read(level) || !level_files_read()) return false;
            ee_write<uint16_t>(0x0015ee48, 3);
            while (level_bank_step() == 0) {
            }
            return true;
        }))
        return false;
    if (!level_host_load(level)) return false;
#if defined(__WIIU__)
    wiiu_ahead_data_done();
#endif
    {
        LoadProf prof("overlay_entry_start (the game's level setup)");
        overlay_entry_start();
    }
    std::printf("[orig] level %d started: mode %d, mobys %08x..%08x\n", level, lw(OV(0x0015f5c4)), lwu(OV(0x0015ffd8)), lwu(OV(0x0015ffdc)));
#if defined(__WIIU__)
    level_started_hold_sound();
#endif
    rac1::edit_mode::level_started(level);  // (the edit mode's level_loaded: nothing when it is off)
    return true;
}

// Quitting to the title (the pause menu's Quit): after the level exit (its read of the boot module,
// 0x243d38) the overlay's main returns to the base ELF's main loop, whose overlay load (0x12d8f8)
// copies the boot module read back over the level's overlay and jumps to its entry. The host loads
// the boot module's own image in its place (front_image_load: see boot_return_start), the ports
// relocated onto it, and starts it: the title, its main menu, a new game or a loaded one from
// there as at the boot.
// orig: (host) the base ELF's main loop between the overlay and the boot module read back
#if defined(__WIIU__)
// (RAC1_QUIT_ENDS=1: the Quit ends the host's main loop instead - the game's main returns, as at a frame limit. The Wii U's
// default, wiiu_main.cpp read_settings: its title runs under 1 fps there, 2026-10-28)
bool title_return() {
    if (const char* q = std::getenv("RAC1_QUIT_ENDS"); q != nullptr && q[0] == '1') {
        std::printf("[orig] quit: the game ends (RAC1_QUIT_ENDS=1)\n");
        return false;
    }
#else
bool title_return() {
#endif
    if (!front_image_load()) {
        std::fprintf(stderr, "rac1-native: cannot read the boot module from %s\n", disc_boot_elf_path().c_str());
        return false;
    }
    ovl_reloc_set_level(OVL_FRONT);
    coll_state_import();  // (the image's words of the collision's hit and hit list taken into their native state)
    sound_state_import();  // (the main executable's image wrote the sound block: its host copy taken from it, sound_state.h)
    inventory_state_import();  // (and the inventory: inventory_state.h)
    hero_state_import();  // (and the hero's object: hero_state.h)
    cameras_state_import();  // (and the cameras' object, from the boot module's image: cameras_state.h)
    mobys_state_close();  // (no level's mobys until its load ends: mobys_state.h)
    boot_return_start();
    std::printf("[orig] quit to the title: the boot module started again\n");
    return true;
}

void save_ppm(const char* path, int w, int h) {
    if (rac1::vk::is_active()) {
        rac1::vk::save_ppm(path, w, h);
        return;
    }
    std::vector<unsigned char> px(static_cast<size_t>(w) * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);  // rows packed (a window width * 3 not a multiple of 4 overran px)
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << w << " " << h << "\n255\n";
    for (int y = h - 1; y >= 0; --y) out.write(reinterpret_cast<char*>(&px[static_cast<size_t>(y) * w * 3]), w * 3);
}

// A modern pad's stick has a round gate (a diagonal reads about 0.7 on each axis); the
// DualShock 2 the game reads has a square-ish one (a full diagonal reads near the corners).
// The host maps the round range onto the square: same direction, the larger axis at the
// stick's deflection.
// The host's controls (host_input.h): the bindings (~/.config/rac1-native/controls.txt), the standard
// controller database, the mouse captured for its stick bindings. Set up by host_input_init in a window.
namespace hi = rac1::host_input;
hi::Bindings g_bindings = hi::default_bindings();
bool g_input_ready = false;
bool g_cursor_captured = false;
bool g_capture_click_held = false;  // the click that captured the cursor, not given to the game until released
bool g_cursor_free = false;         // the debug menu is open: the cursor is the menu's
double g_cursor_x = 0.0, g_cursor_y = 0.0;
float g_mouse_dx = 0.0f, g_mouse_dy = 0.0f;  // the movement since the last game frame
hi::WheelPulse g_wheel;                      // the wheel's notches, a press each (game frames: host_state)
// the vibration (#10): what the game asked for in its last game frame (vibration_take, pad_packet: the game's thread),
// given to the pad last used (g_pad_guid) once a host frame (host_input_poll: the main thread); neutral when the game's
// thread has given nothing for 150 ms (a stalled game leaves the pad still)
std::mutex g_rumble_lock;
rac1::rumble::Output g_rumble;          // player 1's, or over the network the machine's own player's
constexpr int kRumblePlayers = 4;
rac1::rumble::Output g_rumbles[kRumblePlayers + 1];  // a split screen's, by player (docs/multi-hero-n.md 20.6)
int g_rumble_count = 0;                 // how many it has (below 2: g_rumble alone)
std::chrono::steady_clock::time_point g_rumble_time{};
std::mutex g_pad_guid_lock;
std::string g_pad_guid;  // (the GUID of the pad g_pad_name names)
int g_pad_joystick = -1;  // (and its GLFW joystick)
GLFWcharfun g_prev_char = nullptr;           // (and the characters' and keys', for the menus' text field)
GLFWkeyfun g_prev_key = nullptr;
// Which gamepad plays (2026-12-15, Daino: with an Xbox pad left on beside the DualSense he could not choose; rac-engine
// docs/pad-choose.md): the engine's chooser, the Controls page's Controller row, kept in pads.txt beside controls.txt
// (written only where controls.txt is: g_controls_save). host_state (the game's input) and the page (the game thread) share it.
#if RAC1_PAD_CHOOSE
std::mutex g_chooser_lock;
rac::pad::Chooser g_chooser;
uint32_t g_chooser_saved = 0;
std::string pads_path() { return (std::filesystem::path(hi::controls_path()).parent_path() / "pads.txt").string(); }
#endif
}  // namespace (closed for with_chooser, then opened again)
#if RAC1_PAD_CHOOSE
void rac1::host_input::with_chooser(const std::function<void(rac::pad::Chooser&)>& f) {
    std::lock_guard<std::mutex> lock(g_chooser_lock);
    f(g_chooser);
}
#endif
namespace {
extern bool g_controls_save;
void pads_load() {
#if RAC1_PAD_CHOOSE
    std::ifstream f(pads_path());
    std::stringstream ss;
    if (f) ss << f.rdbuf();
    std::lock_guard<std::mutex> lock(g_chooser_lock);
    g_chooser.load(ss.str());
    g_chooser_saved = g_chooser.revision();
    const rac::pad::Choice c = g_chooser.choice(1);
    std::printf("[controls] controller: %s\n", c.kind == rac::pad::Choice::Kind::kPad ? (c.name + " (GUID " + c.guid + ")").c_str() : "auto");
#endif
}
void pads_save() {
#if RAC1_PAD_CHOOSE
    std::string text;
    {
        std::lock_guard<std::mutex> lock(g_chooser_lock);
        if (g_chooser.revision() == g_chooser_saved) return;
        g_chooser_saved = g_chooser.revision();
        text = g_chooser.save();
    }
    if (!g_controls_save) return;
    std::ofstream f(pads_path());
    f << text;
    if (!f) std::fprintf(stderr, "[controls] %s: not written\n", pads_path().c_str());
#endif
}
// The mouse in the game's own menus (src/host/menu_pointer.h): while one is open the cursor is free and its clicks and wheel
// are the menu's, not the bindings' (a rebinding on the Controls page takes them all: host_input_poll)
bool g_menu_mouse = false;
bool g_menu_was = false;              // a menu was open in the last poll
bool g_menu_resume = false;           // the mouse goes back to the game when it closes
GLFWcursor* g_menu_cursors[2] = {};   // the game's: over nothing, over an item
int g_menu_cursor_size = 0, g_menu_cursor_now = -1;  // (-1: the system's, -2: hidden, 0 / 1 ours)
GLFWscrollfun g_prev_scroll = nullptr;       // the callback before ours (chained)
// orig: (host) the window's wheel: its notches for the game (not while the debug menu has the cursor)
void scroll_callback(GLFWwindow* win, double x, double y) {
    if (!g_cursor_free) {
        if (g_menu_mouse) rac1::menu_pointer::pointer().wheel(y);
        else g_wheel.scroll(y);
    }
    if (g_prev_scroll != nullptr) g_prev_scroll(win, x, y);
}

#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
// orig: (host) a text typed on a real keyboard into the game's menus (mp_page.h: a game's code)
GLFWwindow* g_typed_win = nullptr;
bool g_key_repeat = false;  // (the last key's event is a held key's, its character too)
void char_callback(GLFWwindow* win, unsigned int c) {
    rac1::mp::page_char(c, g_key_repeat);
    if (g_prev_char != nullptr) g_prev_char(win, c);
}
void key_callback(GLFWwindow* win, int key, int scan, int action, int mods) {
    g_typed_win = win;
    g_key_repeat = action == GLFW_REPEAT;
    if (action != GLFW_RELEASE) rac1::mp::page_key(key, mods, [] { return glfwGetClipboardString(g_typed_win); });
    if (g_prev_key != nullptr) g_prev_key(win, key, scan, action, mods);
}
#endif

// The standard game controller database (SDL's gamecontrollerdb.txt format, which GLFW reads): the copy bundled in
// third_party/gamecontrollerdb, then the player's own additions (~/.config/rac1-native/gamecontrollerdb.txt), then
// SDL_GAMECONTROLLERCONFIG (what Steam sets for its configured pads). GLFW's built-in mappings stay under them.
void load_controller_db() {
    auto load_file = [](const std::filesystem::path& p) {
        std::ifstream f(p);
        if (!f) return;
        std::stringstream ss;
        ss << f.rdbuf();
        const bool ok = glfwUpdateGamepadMappings(ss.str().c_str()) == GLFW_TRUE;
        std::printf("[controls] controller database %s%s\n", p.string().c_str(), ok ? "" : " (not read)");
    };
    load_file("third_party/gamecontrollerdb/gamecontrollerdb.txt");
    const std::filesystem::path cfg = std::filesystem::path(hi::controls_path()).parent_path();
    if (!cfg.empty() && std::filesystem::exists(cfg / "gamecontrollerdb.txt")) load_file(cfg / "gamecontrollerdb.txt");
    if (const char* env = std::getenv("SDL_GAMECONTROLLERCONFIG"); env != nullptr && *env != 0) glfwUpdateGamepadMappings(env);
}

// A joystick no mapping covers, on Linux, with the layout every controller of the kernel's Xbox driver (xpad) has: 11
// buttons, 6 axes and a hat, in the evdev order GLFW keeps (A B X Y, LB RB, Back Start Guide, the sticks' clicks; the
// left stick, LT, the right stick, RT). Many Xbox-compatible pads missing from the database are such (issue #1): one is
// given the Xbox layout as its mapping, under its own GUID. Any other unmapped joystick stays unused, and the log says
// how to add its mapping. RAC1_PAD_FALLBACK=force gives the layout to such a pad even when it is mapped (a test: a
// mapped Xbox pad then plays as an unknown one would); RAC1_PAD_FALLBACK=0 turns the fallback off.
std::array<std::string, GLFW_JOYSTICK_LAST + 1> g_joystick_seen;  // the GUID each slot was looked at with ("" none)

void joystick_check(int j) {
    if (!glfwJoystickPresent(j)) {
        g_joystick_seen[j].clear();
        return;
    }
    const char* guid = glfwGetJoystickGUID(j);
    if (guid == nullptr || g_joystick_seen[j] == guid) return;
    g_joystick_seen[j] = guid;
    const char* mode = std::getenv("RAC1_PAD_FALLBACK");
    const bool force = mode != nullptr && std::strcmp(mode, "force") == 0, off = mode != nullptr && std::strcmp(mode, "0") == 0;
    int buttons = 0, axes = 0, hats = 0;
    glfwGetJoystickButtons(j, &buttons);
    glfwGetJoystickAxes(j, &axes);
    glfwGetJoystickHats(j, &hats);
    buttons -= 4 * hats;  // (GLFW lists each hat's four directions after the buttons too: GLFW_JOYSTICK_HAT_BUTTONS)
    std::string name = glfwGetJoystickName(j) != nullptr ? glfwGetJoystickName(j) : "unknown controller";
#if defined(__linux__)
    const bool xpad_layout = (buttons == 11 || buttons == 12) && axes == 6 && hats == 1;  // (12: the Series pads' Share button, last)
#else
    const bool xpad_layout = false;  // (Windows: XInput pads have GLFW's own mappings)
#endif
    if (!off && xpad_layout && (force || !glfwJoystickIsGamepad(j))) {
        std::replace(name.begin(), name.end(), ',', ' ');  // (the mapping's separator)
        const std::string mapping = std::string(guid) + "," + name +
            ",a:b0,b:b1,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5,back:b6,start:b7,guide:b8,leftstick:b9,rightstick:b10,"
            "leftx:a0,lefty:a1,lefttrigger:a2,rightx:a3,righty:a4,righttrigger:a5,dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,"
            "platform:Linux,";
        glfwUpdateGamepadMappings(mapping.c_str());
        std::printf("[controls] joystick %d: %s (GUID %s)%s: given the Xbox layout (if its buttons are wrong, add its "
                    "mapping: docs/input.md)\n", j, name.c_str(), guid, force ? "" : ", not in the controller database");
    } else if (glfwJoystickIsGamepad(j)) {
        std::printf("[controls] joystick %d: %s as %s\n", j, name.c_str(), glfwGetGamepadName(j));
    } else {
        std::printf("[controls] joystick %d: %s (GUID %s, %d buttons, %d axes, %d hats): no mapping, not used (add its "
                    "mapping: docs/input.md)\n", j, name.c_str(), guid, buttons, axes, hats);
    }
    std::fflush(stdout);
}

void host_input_init(GLFWwindow* win) {
    load_controller_db();
    g_bindings = hi::load_or_create(hi::controls_path());
    pads_load();
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j) joystick_check(j);
    // every joystick GLFW sees, on one line (for bug reports: issue #98)
    std::string list;
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j) {
        if (!glfwJoystickPresent(j)) continue;
        const char* name = glfwGetJoystickName(j);
        const char* guid = glfwGetJoystickGUID(j);
        list += (list.empty() ? "" : "; ") + std::to_string(j) + ": " + (name != nullptr ? name : "?") + " (GUID " +
                (guid != nullptr ? guid : "?") + ", gamepad " + (glfwJoystickIsGamepad(j) ? "yes" : "no") + ")";
    }
    std::printf("[controls] joysticks: %s\n", list.empty() ? "none" : list.c_str());
    std::fflush(stdout);
    if (glfwRawMouseMotionSupported()) glfwSetInputMode(win, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
    std::printf("[controls] mouse: %s, raw motion %s\n", g_bindings.mouse_mode == hi::MouseMode::kDirect ? "direct" : "stick",
                glfwRawMouseMotionSupported() ? "on" : "not supported");
    g_prev_scroll = glfwSetScrollCallback(win, scroll_callback);
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
    g_prev_char = glfwSetCharCallback(win, char_callback);
    g_prev_key = glfwSetKeyCallback(win, key_callback);
#endif
    g_input_ready = true;
}

// The menus' cursor: `which` as g_menu_cursor_now. Ours is drawn by the system (no lag, the same under every renderer), in
// the menus' blue, their highlight's yellow over an item
void menu_cursor(GLFWwindow* win, int which) {
    if (which >= 0) {
        int ww = 0, wh = 0;
        glfwGetWindowSize(win, &ww, &wh);
        // (a cursor's picture is in the window's units on Wayland and macOS, in pixels on X11 and Windows, where the window's
        // size is in pixels too)
        if (const int size = rac::ui::cursor_size(wh); size != g_menu_cursor_size) {
            constexpr rac::ui::CursorStyle kStyles[2] = {{{0xc4, 0xd6, 0xff}, {0x6c, 0x8c, 0xf4}, {0x2e, 0x3c, 0x86}, {8, 8, 14}},
                                                         {{0xff, 0xff, 0xa0}, {0xff, 0xd8, 0x10}, {0x96, 0x6c, 0x08}, {8, 8, 14}}};
            glfwSetCursor(win, nullptr);
            for (int i = 0; i < 2; ++i) {
                if (g_menu_cursors[i] != nullptr) glfwDestroyCursor(g_menu_cursors[i]);
                rac::ui::CursorImage img = rac::ui::cursor_image(size, kStyles[i]);
                const GLFWimage g{img.size, img.size, img.rgba.data()};
                g_menu_cursors[i] = glfwCreateCursor(&g, img.hot_x, img.hot_y);  // (null: the system's arrow)
            }
            g_menu_cursor_size = size;
            g_menu_cursor_now = -3;
        }
    }
    if (which == g_menu_cursor_now) return;
    g_menu_cursor_now = which;
    glfwSetCursor(win, which >= 0 ? g_menu_cursors[which] : nullptr);
    if (!g_cursor_captured) glfwSetInputMode(win, GLFW_CURSOR, which == -2 ? GLFW_CURSOR_HIDDEN : GLFW_CURSOR_NORMAL);
}

void cursor_capture(GLFWwindow* win, bool on) {
    if (on == g_cursor_captured) return;
    glfwSetInputMode(win, GLFW_CURSOR, on ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    glfwGetCursorPos(win, &g_cursor_x, &g_cursor_y);
    g_cursor_captured = on;
    g_mouse_dx = g_mouse_dy = 0.0f;
}

// Once per host frame: the cursor captured by a click in the window (when a mouse movement is bound and mouse_look is
// on), let go when the window loses the focus or the debug menu opens; its movement gathered for the next game frame.
// a split screen's vibration, triggers and lights: each player's to the pad it plays with (player 1: `first`, the pad
// host_state reads for him), told from its twins by its place among the joysticks of its model. Elsewhere all given back
bool g_split_rumble = false;
void split_rumble(int first) {
#if defined(RAC_RUMBLE_PADS)
    std::vector<rac1::rumble::PadOutput> pads;
    uint32_t dualsense = 0;
    int count = 0;
    rac1::rumble::Output outs[kRumblePlayers + 1];
    {
        std::lock_guard<std::mutex> lock(g_rumble_lock);
        count = g_rumble_count;
        if (std::chrono::steady_clock::now() - g_rumble_time < std::chrono::milliseconds(150)) std::copy(std::begin(g_rumbles), std::end(g_rumbles), outs);
    }
    for (int n = 1; n <= count; ++n) {
        const int device = n == 1 ? 3 + first : rac1::mp::players_device(n);
        const char* guid = device >= 3 ? glfwGetJoystickGUID(device - 3) : nullptr;
        if (guid == nullptr) continue;
        rac1::rumble::PadOutput p;
        p.guid = guid;
        for (int j = 0; j < device - 3; ++j)
            if (const char* other = glfwGetJoystickGUID(j); other != nullptr && p.guid == other) ++p.nth;
        p.out = outs[n];
        p.out.player = n;  // (its colour, a stalled game's too)
        if (rac1::dualsense::is_dualsense(p.guid)) dualsense |= 1u << n;
        pads.push_back(std::move(p));
    }
    const bool on = count >= 2;
    if (on && !g_split_rumble) rac1::rumble::set("", {});  // (the one pad's way let go first)
    if (on || g_split_rumble) rac1::rumble::set_pads(pads);
    g_split_rumble = on;
    rac1::vibration_set_dualsense_players(on ? dualsense : ~0u);
    if (on) rac1::vibration_set_dualsense(dualsense != 0);
#else
    (void)first;
#endif
}
void host_input_poll(GLFWwindow* win, bool cursor_free, bool rebinding) {
    if (!g_input_ready) return;
    g_cursor_free = cursor_free;
    bool mouse_bound = false;
    for (const auto& v : g_bindings.map)
        for (const auto& in : v) mouse_bound |= in.kind == hi::InputKind::kMouseAxis;
    const bool focused = glfwGetWindowAttrib(win, GLFW_FOCUSED) != 0;
    rac1::menu_pointer::pointer().set_enabled(g_bindings.menu_mouse);  // (the window's one mouse: player 1's option)
    const bool menu = rac1::menu_pointer::open() && !cursor_free;
    if (menu && !g_menu_was) g_menu_resume = g_cursor_captured;
    [[maybe_unused]] const bool captured_was = g_cursor_captured;
    if (g_cursor_captured && (!focused || cursor_free || menu || !g_bindings.mouse_look)) cursor_capture(win, false);
    g_menu_mouse = menu && !rebinding;
    {  // the menus' pointer
        rac::ui::Pointer& p = rac1::menu_pointer::pointer();
        p.set_active(menu);
        if (menu) {
            int ww = 0, wh = 0;
            double x = 0.0, y = 0.0;
            glfwGetWindowSize(win, &ww, &wh);
            glfwGetCursorPos(win, &x, &y);
            p.set_mapping(rac1::menu_pointer::mapping(static_cast<float>(ww), static_cast<float>(wh)));
            bool left = glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
            if (ww > 0 && wh > 0 && focused && rac1::mp::page_mouse(static_cast<float>(x) / ww, static_cast<float>(y) / wh, left)) left = false;  // (another player's screen, over the menu)
#endif
            p.sample(x, y, left, glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS,
                     focused && !rebinding && x >= 0.0 && y >= 0.0 && x < ww && y < wh);
            menu_cursor(win, !focused ? -1 : !p.cursor_shown() ? -2 : rac1::menu_pointer::over_item() ? 1 : 0);
        } else {
            menu_cursor(win, -1);
        }
    }
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
    {  // the chat's Multiplayer panel in the play: the mouse free on it, then the game's again if it was
        static bool quick_was = false, resume = false;
        const bool quick = rac1::mp::page_quick_mouse();
        if (quick && !quick_was) resume = captured_was;
        if (quick && !rebinding && focused) {
            int ww = 0, wh = 0;
            double x = 0.0, y = 0.0;
            glfwGetWindowSize(win, &ww, &wh);
            glfwGetCursorPos(win, &x, &y);
            if (ww > 0 && wh > 0)
                rac1::mp::page_mouse(static_cast<float>(x) / static_cast<float>(ww), static_cast<float>(y) / static_cast<float>(wh),
                                     glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS);
        }
        if (!quick && quick_was && resume && focused && !menu && !cursor_free && g_bindings.mouse_look && mouse_bound) {
            cursor_capture(win, true);
            g_capture_click_held = glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
        }
        quick_was = quick;
    }
#endif
    if (g_menu_was && !menu && !cursor_free) {  // (the menu left: the mouse the game's again, if it was or if it was used there)
        if ((g_menu_resume || rac1::menu_pointer::pointer().used()) && focused && g_bindings.mouse_look && mouse_bound) {
            cursor_capture(win, true);
            g_capture_click_held = glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
        }
    }
    g_menu_was = menu;
    if (!g_cursor_captured && focused && !cursor_free && !menu && g_bindings.mouse_look && mouse_bound &&
        glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS) {
        cursor_capture(win, true);
        g_capture_click_held = true;
    }
    if (g_capture_click_held && glfwGetMouseButton(win, GLFW_MOUSE_BUTTON_LEFT) != GLFW_PRESS) g_capture_click_held = false;
    {  // the vibration: the pad last used (none: stilled); in a split screen each player's own pad
        std::string guid;
        int joystick = -1;
        {
            std::lock_guard<std::mutex> lock(g_pad_guid_lock);
            guid = g_pad_guid;
            joystick = g_pad_joystick;
        }
        split_rumble(joystick);
        if (!g_split_rumble) rac1::vibration_set_dualsense(rac1::dualsense::is_dualsense(guid));  // (the Adaptive Triggers row)
        rac1::rumble::Output out;
        {
            std::lock_guard<std::mutex> lock(g_rumble_lock);
            if (std::chrono::steady_clock::now() - g_rumble_time < std::chrono::milliseconds(150)) out = g_rumble;
        }
        if (!g_split_rumble) rac1::rumble::set(guid, out);
    }
    if (g_cursor_captured) {
        double x = 0.0, y = 0.0;
        glfwGetCursorPos(win, &x, &y);
        g_mouse_dx += static_cast<float>(x - g_cursor_x);
        g_mouse_dy += static_cast<float>(y - g_cursor_y);
        g_cursor_x = x;
        g_cursor_y = y;
    }
}

// What the window's keyboard, mouse and mapped gamepads hold now (host_input.h's HostState).
// `raw`: the mouse's buttons as they are (a rebinding on the Controls page takes any click)
// Every mapped gamepad is read and merged (hi::merge_pad), not only the first (issue #98: on Windows a virtual or
// silent device - a virtual pad's driver, a duplicate of the same pad - can come first and hide the real one). With
// more than one, a pad counts only once it has moved from what it read when first seen (a button, an axis by 0.3),
// so one stuck at a deflection (a wheel's pedal, a throttle) does not hold an input forever.
std::string g_pad_name;  // the name of the mapped gamepad last used ("" none), for the Controls page
struct PadSeen {
    std::string guid;  // ("" none yet)
    bool active = false;
    float first[6]{};
    uint64_t last_held = 0;  // (the poll it last held something at; 0 never)
};
std::array<PadSeen, GLFW_JOYSTICK_LAST + 1> g_pads_seen;
uint64_t g_pad_polls = 0;
// Which gamepads this window reads (RAC1_PADS=all | focus | none): all (the default), or only while the window is
// focused, or none. Unset: all, but focus while a multiplayer lobby or game is on here, so two windows on one PC do not
// both follow one controller (docs/multiplayer-menus.md, the same-PC test)
bool pads_read_now(GLFWwindow* win) {
    static const int policy = [] {
        const char* v = std::getenv("RAC1_PADS");
        if (v == nullptr) return -1;
        if (std::strcmp(v, "none") == 0) return 2;
        if (std::strcmp(v, "focus") == 0) return 1;
        return 0;
    }();
    int p = policy;
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
    if (p < 0) p = rac1::mp::session_active() ? 1 : 0;
#endif
    if (p == 2) return false;
    if (p == 1) return win != nullptr && glfwGetWindowAttrib(win, GLFW_FOCUSED) != 0;
    return true;
}
// Windows: the slot whose DualSense is read by the game itself when it is on Bluetooth (dualsense.h, input_poll; #191), -1
// none. Two DualSenses cannot be told apart by GLFW's GUIDs: the first one keeps it, two at once get none (and so no output
// reports over Bluetooth).
int dualsense_slot() {
    static int slot = -1;
#if defined(_WIN32)
    auto at = [](int j) {
        const char* g = glfwJoystickIsGamepad(j) ? glfwGetJoystickGUID(j) : nullptr;
        return g != nullptr && rac1::dualsense::is_dualsense(g);
    };
    if (slot >= 0 && at(slot)) return slot;
    slot = -1;
    int n = 0;
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j)
        if (at(j) && ++n == 1) slot = j;
    if (n > 1) slot = -1;
#endif
    return slot;
}
hi::HostState host_state(GLFWwindow* win, bool raw = false) {
    hi::HostState st;
    for (int k = GLFW_KEY_SPACE; k <= GLFW_KEY_LAST; ++k) st.keys[k] = glfwGetKey(win, k) == GLFW_PRESS;
    if (!g_cursor_free) {  // (the debug menu's clicks are not the game's)
        for (int m = 0; m < static_cast<int>(st.mouse_buttons.size()); ++m) st.mouse_buttons[m] = glfwGetMouseButton(win, m) == GLFW_PRESS;
        if (!raw && g_menu_mouse)  // (nor the menus': their pointer's)
            for (const int m : {GLFW_MOUSE_BUTTON_LEFT, GLFW_MOUSE_BUTTON_RIGHT}) st.mouse_buttons[m] = false;
        // (the click that captured the cursor is not the game's; nor a left click while the cursor is not captured)
        if (!raw && (g_capture_click_held || (g_bindings.mouse_look && !g_cursor_captured))) st.mouse_buttons[GLFW_MOUSE_BUTTON_LEFT] = false;
    }
    st.mouse_dx = g_mouse_dx;
    st.mouse_dy = g_mouse_dy;
    g_mouse_dx = g_mouse_dy = 0.0f;
    g_wheel.frame(st);  // (one game frame: a notch's press, or its release)
    ++g_pad_polls;
    // (a key or a pad newly pressed: the menus' pointer rests. Newly: a device that holds an input for ever is not a player)
    constexpr size_t kPadInputs = 17;
    static std::bitset<GLFW_KEY_LAST + 1 + (GLFW_JOYSTICK_LAST + 1) * kPadInputs> was_held;
    std::remove_cv_t<decltype(was_held)> held;
    for (size_t k = 0; k < st.keys.size(); ++k) held[k] = st.keys[k];
    struct Pad {
        int j;
        bool buttons[15];
        float axes[6];
    };
    std::array<Pad, GLFW_JOYSTICK_LAST + 1> pads;
    int n = 0;
    const bool pads_on = pads_read_now(win);
    const int ds_slot = dualsense_slot();
    const char* ds_guid = ds_slot >= 0 ? glfwGetJoystickGUID(ds_slot) : nullptr;
    rac1::dualsense::Input ds_in;
    const bool ds_read = rac1::dualsense::input_poll(ds_guid != nullptr ? ds_guid : "", ds_in);
    rac1::dualsense::g_read_slot = ds_read ? ds_slot : -1;  // (the extra heroes' own pads: players.cpp)
    rac1::dualsense::g_read = ds_in;
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j) {
        if (g_input_ready) joystick_check(j);  // (a pad connected while the game runs)
#if !RAC1_PAD_CHOOSE  // (the chooser sees every pad: whose each is; player 1 merges only its own, below)
        if (!pads_on) continue;  // (RAC1_PADS: not this window's now)
        if ((hi::g_pads_reserved >> j) & 1u) continue;  // (testing: the extra heroes' own pads, host_input.h; none by default)
#endif
        GLFWgamepadstate s;
        if (!glfwJoystickIsGamepad(j) || !glfwGetGamepadState(j, &s)) continue;
        Pad& p = pads[n++];
        p.j = j;
        for (int b = 0; b < 15; ++b) p.buttons[b] = s.buttons[b] == GLFW_PRESS;
        for (int a = 0; a < 6; ++a) p.axes[a] = s.axes[a];
        if (ds_read && j == ds_slot) {
            std::copy(std::begin(ds_in.buttons), std::end(ds_in.buttons), p.buttons);
            std::copy(std::begin(ds_in.axes), std::end(ds_in.axes), p.axes);
        }
        if (pads_on) {
            const size_t at = GLFW_KEY_LAST + 1 + static_cast<size_t>(j) * kPadInputs;
            for (size_t b = 0; b < 15; ++b) held[at + b] = p.buttons[b];
            for (size_t a = 0; a < 2; ++a) held[at + 15 + a] = std::fabs(p.axes[a]) > 0.6f;
        }
#if !RAC1_PAD_CHOOSE
        PadSeen& seen = g_pads_seen[j];
        const char* g = glfwGetJoystickGUID(j);
        const std::string guid = g != nullptr && *g != 0 ? g : "?";
        if (seen.guid != guid) {  // (a pad newly seen in this slot)
            seen = PadSeen{};
            seen.guid = guid;
            std::copy(std::begin(p.axes), std::end(p.axes), seen.first);
        }
        for (int a = 0; a < 6 && !seen.active; ++a) seen.active = std::fabs(p.axes[a] - seen.first[a]) > 0.3f;
        for (int b = 0; b < 15 && !seen.active; ++b) seen.active = p.buttons[b];
        if (hi::pad_held(p.buttons, p.axes)) {
            seen.last_held = g_pad_polls;
            if (seen.active) hi::g_last_device = 3 + j;
        }
#endif
    }
    if (g_menu_mouse && (held & ~was_held).any()) rac1::menu_pointer::pointer().other_input();
    was_held = held;
    int named = -1;  // (the pad that leads: last used; the first one when none has been)
    bool pads_ours = n > 0;  // (a pad player 1 may read)
#if RAC1_PAD_CHOOSE
    // the engine's chooser (the Controls page's Controller row): Auto, every pad used (#98's rule, the engine's now), the
    // last pressed leading; or the one pad chosen
    {
        std::vector<rac::pad::Present> present;
        for (int i = 0; i < n; ++i) {
            rac::pad::Present pr;
            pr.handle = pads[i].j;
            if (const char* g = glfwGetJoystickGUID(pads[i].j)) pr.guid = g;
            if (const char* nm = glfwGetGamepadName(pads[i].j)) pr.name = nm;
            std::copy(std::begin(pads[i].buttons), std::end(pads[i].buttons), pr.buttons);
            std::copy(std::begin(pads[i].axes), std::end(pads[i].axes), pr.axes);
            present.push_back(std::move(pr));
        }
        std::lock_guard<std::mutex> lock(g_chooser_lock);
        g_chooser.update(present);
        // (player 1's pads: not another local player's - the split screen's, players.cpp G3b, or the network's local players
        // g_pads_reserved names -, and only while this window reads pads: RAC1_PADS)
        auto ours = [&](int j) { return pads_on && !((hi::g_pads_reserved >> j) & 1u); };
        pads_ours = false;
        for (int i = 0; i < n; ++i) pads_ours |= ours(pads[i].j);
        for (const int h : g_chooser.pads(1))
            for (int i = 0; i < n; ++i)
                if (pads[i].j == h && ours(h)) {
                    hi::merge_pad(st, pads[i].buttons, pads[i].axes);
                    if (hi::pad_held(pads[i].buttons, pads[i].axes)) hi::g_last_device = 3 + h;
                }
        for (int i = 0; i < n; ++i)
            if (pads[i].j == g_chooser.lead(1) && ours(pads[i].j)) named = i;
    }
    pads_save();
#else
    for (int i = 0; i < n; ++i) {
        const PadSeen& seen = g_pads_seen[pads[i].j];
        if (n == 1 || seen.active) hi::merge_pad(st, pads[i].buttons, pads[i].axes);
        if (named < 0 || seen.last_held > g_pads_seen[pads[named].j].last_held) named = i;
    }
#endif
    st.pad_present = pads_ours;
    g_pad_name.clear();
    if (named >= 0)
        if (const char* nm = glfwGetGamepadName(pads[named].j)) g_pad_name = nm;
    {
        std::lock_guard<std::mutex> lock(g_pad_guid_lock);
        const char* g = named >= 0 ? glfwGetJoystickGUID(pads[named].j) : nullptr;
        g_pad_guid = g != nullptr ? g : "";
        g_pad_joystick = g != nullptr ? pads[named].j : -1;
    }
    return st;
}

// whether the debug menu shows the layer a VU1 program draws on the VU emulation path: the world's tfrag / tie /
// shrub programs (unless the MRP world draws), the mobys' (unless the MRP mobys draw), the particles' (unless the MRP effects draw)
bool vu1_layer_shown(uint64_t hash) {
    if (g_render_tfrag && g_render_tie && g_render_shrub && g_render_moby && g_render_fx) return true;
    if (hash == 0x1585563a86921802ull) return g_render_moby || g_moby_renderer == MobyRenderer::kMrp;  // (moby_vu1.cpp)
    if (hash == 0x901435981696d0d3ull) return g_render_fx || (g_mrp_fx && g_world_mrp);  // (particles_vu1.cpp)
    if (g_world_mrp) return true;
    int n = 0;
    const WorldVu1Program* progs = world_vu1_programs(n);
    for (int i = 0; i < n; ++i)
        if (progs[i].hash == hash) return i / 2 == 0 ? g_render_tfrag : i / 2 == 1 ? g_render_tie : g_render_shrub;  // (tfrag A / B, tie A / B, shrub A / B)
    return true;
}

// The Controls page's host side (src/game/enhance/controls.h): the bindings shown, rebound (the game's pad
// held idle meanwhile, pad_packet), saved to the controls file at each change. A headless run saves nothing unless
// RAC1_CONTROLS_FILE names a file (then it reads it at the start too).
hi::Remapper g_remap;
bool g_controls_save = false;
// (testing) RAC1_SIM_HOST=<input>,<input>,...: the host's devices as the `h` keys of a RAC1_SIM_INPUT menu: / title: script
// press them, one input of the list for each `h` in turn (the input names of controls.txt: key:k, pad:b, pad:-lefty, mouse:+x)
hi::HostState g_sim_host;

// (docs/multi-hero-n.md 20, step 3) whose Controls page is open: 1, or in the local split screen the player who opened the
// menu, whose own bindings it shows and changes
int controls_player() { return rac1::g_split_views >= 2 ? std::clamp(rac1::mp::players_menu_player(), 1, hi::kPlayers) : 1; }
const hi::Bindings& controls_shown() { return controls_player() >= 2 ? hi::player_bindings(controls_player()) : g_bindings; }
hi::Bindings& controls_edited() { return controls_player() >= 2 ? hi::player_bindings_own(controls_player()) : g_bindings; }
int g_remap_player = 1;  // (whose rebinding g_remap is)

void controls_save(int player) {
    if (player >= 2) return hi::player_bindings_save(player);
    if (!g_controls_save) return;
    if (!hi::save(g_bindings, hi::controls_path())) std::fprintf(stderr, "[controls] %s: not written\n", hi::controls_path().c_str());
}

class HostControls final : public rac1::ControlsHost {
public:
    bool keyboard_active() const override { return hi::g_last_device == 2; }
    std::string row_value(int row, int device) override { return hi::row_label(controls_shown(), row, dev(device), style()); }
#if defined(__WIIU__)
    std::string pad_name() override { return "Wii U GamePad / Pro Controller"; }
#else
    std::string pad_name() override { return pad_now(); }
#endif
    // the Controller row (rac-engine docs/pad-choose.md): the page's player's own (controls_player: in the local split
    // screen each player's page shows and changes that player's pad, the same choice as G3b's Controllers page)
    int controller(std::string* label) override {
        if (label != nullptr) label->clear();
#if RAC1_PAD_CHOOSE
        const int player = controls_player();
        if (rac1::mp::players_local_count() >= 2 && rac1::mp::players_device_listening() == player) return 3;
        if (rac1::mp::players_local_count() >= 2 && player >= 2 && rac1::mp::players_device(player) == 2) {
            if (label != nullptr) *label = "-";  // (that player plays with the keyboard)
            return 1;
        }
        std::lock_guard<std::mutex> lock(g_chooser_lock);
        if (g_chooser.listening() == player) return 3;
        const rac::pad::Choice c = g_chooser.choice(player);
        if (c.kind == rac::pad::Choice::Kind::kPad) {
            if (label != nullptr) *label = g_chooser.label(c);
            return g_chooser.present(c) ? 1 : 2;
        }
        if (label != nullptr)
            for (const rac::pad::Entry& e : g_chooser.list())
                if (e.handle == g_chooser.lead(player)) *label = e.label;
#endif
        return 0;
    }
    void controller_step(int dir) override {
#if RAC1_PAD_CHOOSE
        const int player = controls_player();
        if (rac1::mp::players_local_count() >= 2) {  // (the split screen: through G3b, which also swaps a keyboard player's)
            if (dir == 0) return rac1::mp::players_device_listen(player);
            int code = 0;
            {
                std::lock_guard<std::mutex> lock(g_chooser_lock);
                const rac::pad::Choice c = g_chooser.step(player, dir);
                if (c.kind == rac::pad::Choice::Kind::kAuto) code = player == 1 ? 2 : 1;
                else
                    for (const rac::pad::Entry& e : g_chooser.list())
                        if (c.kind == rac::pad::Choice::Kind::kPad && e.guid == c.guid && e.nth == c.nth) code = 3 + e.handle;
                if (code == 0) {  // (a pad away: kept as the choice, G3b unchanged)
                    g_chooser.set_choice(player, c);
                    return;
                }
            }
            rac1::mp::players_device_set(player, code);
            return;
        }
        std::lock_guard<std::mutex> lock(g_chooser_lock);
        if (dir == 0) g_chooser.listen(player);
        else g_chooser.set_choice(player, g_chooser.step(player, dir));
#else
        (void)dir;
#endif
    }
    void rebind_begin(int row, int device) override {
        g_remap_player = controls_player();
        g_remap.begin(row, dev(device));
    }
    bool rebind_waiting(int* step) override {
        if (step != nullptr) *step = g_remap.step();
        return g_remap.waiting();
    }
    int rebind_result(std::vector<int>* swapped) override {
        std::vector<int> controls;
        const hi::Remapper::Result r = g_remap.take_result(&controls);
        if (r == hi::Remapper::Result::kNone) return 0;
        if (r == hi::Remapper::Result::kCancelled) return 2;
        controls_save(g_remap_player);
        if (swapped != nullptr) {  // (the controls as the page's rows)
            swapped->clear();
            for (const int c : controls)
                for (int row = 0; row < hi::kRemapRowCount; ++row) {
                    const hi::RemapRow& rr = hi::remap_row(row);
                    bool in = false;
                    for (int k = 0; k < rr.count; ++k) in |= static_cast<int>(rr.controls[k]) == c;
                    if (in && std::find(swapped->begin(), swapped->end(), row) == swapped->end()) swapped->push_back(row);
                }
        }
        return 1;
    }
    void reset(int device) override {
        hi::reset_device(controls_edited(), dev(device));
        controls_save(controls_player());
    }
    bool invert_look() override { return controls_shown().invert_look_y; }
    void set_invert_look(bool on) override {
        controls_edited().invert_look_y = on;
        controls_save(controls_player());
    }
    float mouse_sensitivity() override { return controls_shown().mouse_sensitivity; }
    void set_mouse_sensitivity(float s) override {
        controls_edited().mouse_sensitivity = s;
        controls_save(controls_player());
    }
    bool mouse_direct() override { return controls_shown().mouse_mode == hi::MouseMode::kDirect; }
    void set_mouse_direct(bool on) override {
        controls_edited().mouse_mode = on ? hi::MouseMode::kDirect : hi::MouseMode::kStick;
        controls_save(controls_player());
    }
    bool menu_mouse() override { return g_bindings.menu_mouse; }  // (one mouse, whoever's page it is: player 1's file)
    void set_menu_mouse(bool on) override {
        g_bindings.menu_mouse = on;
        rac1::menu_pointer::pointer().set_enabled(on);
        controls_save(1);
    }
    float aim_sensitivity() override { return controls_shown().aim_sensitivity; }
    void set_aim_sensitivity(float s) override {
        controls_edited().aim_sensitivity = s;
        controls_save(controls_player());
    }

private:
    static hi::Device dev(int d) { return d == 0 ? hi::Device::kPad : hi::Device::kKeyboardMouse; }
    // the pad's labels: its own (a PlayStation pad and no pad: the game's button glyphs)
#if defined(__WIIU__)
    static hi::PadStyle style() { return hi::PadStyle::kNintendo; }
#else
    static hi::PadStyle style() {
        const std::string name = pad_now();
        return name.empty() ? hi::PadStyle::kPlayStation : hi::pad_style(name);
    }
#endif
    static std::string pad_now() {  // (another player's: its own gamepad)
        if (controls_player() < 2) return g_pad_name;
        const int j = rac1::mp::players_device(controls_player()) - 3;
        const char* name = j >= 0 ? glfwGetGamepadName(j) : nullptr;
        return name != nullptr ? name : "";
    }
};
HostControls g_host_controls;
// the Controls page's player and the device it opens on (controls.cpp): what that player plays with (0 a gamepad, 1 the
// keyboard and mouse); player 1 (and alone) as ever: -1, the page's own choice
int controls_player_hook(int* device) {
    const int n = controls_player();
    *device = n < 2 ? -1 : rac1::mp::players_device(n) == 2 ? 1 : 0;
    return n;
}

// (testing) the `h` key at `pos` of a script: the next RAC1_SIM_HOST input held this frame
void sim_host_press(const char* keys, size_t pos) {
    static std::vector<hi::HostInput> list = [] {
        std::vector<hi::HostInput> v;
        if (const char* e = std::getenv("RAC1_SIM_HOST")) {
            std::string s(e);
            size_t p = 0;
            while (p <= s.size()) {
                size_t c = s.find(',', p);
                if (c == std::string::npos) c = s.size();
                hi::HostInput in;
                if (hi::input_from_string(s.substr(p, c - p), in)) v.push_back(in);
                else std::fprintf(stderr, "RAC1_SIM_HOST: '%s' is no input\n", s.substr(p, c - p).c_str());
                p = c + 1;
            }
        }
        return v;
    }();
    size_t n = 0;
    for (size_t i = 0; i < pos; ++i) n += keys[i] == 'h';
    if (n >= list.size()) return;
    const hi::HostInput& in = list[n];
    switch (in.kind) {
        case hi::InputKind::kKey: g_sim_host.keys[in.code] = true; break;
        case hi::InputKind::kMouseButton: g_sim_host.mouse_buttons[in.code] = true; break;
        case hi::InputKind::kMouseAxis: (in.code == 0 ? g_sim_host.mouse_dx : g_sim_host.mouse_dy) = 100.0f * static_cast<float>(in.sign); break;
        case hi::InputKind::kPadButton: g_sim_host.pad_buttons[in.code] = true; break;
        case hi::InputKind::kPadAxis: g_sim_host.pad_axes[in.code] = static_cast<float>(in.sign); break;
        default: break;
    }
}

// The controller packet the pad returns (see g_host_pad_packet): 2 button bytes active low
// (high byte select L3 R3 start up right down left, low byte L2 R2 L1 R1 triangle circle cross
// square), then the right and left sticks (0..255, 0x7f centred, up = 0).
// orig: (host) the game's memory a pipelined frame's drawing reads (runtime/kernel/ee_copy.h), copied at its prepare: the base
// executable's data and every level overlay's data sections (the overlays' code starts at 0x1dd300 .. 0x21c200, their data
// below it: tools/overlay_match's maps) - the lights, the light sets, the hero, the camera, the level's state -, and the moby
// array (0x15ffd8 .. 0x15ffe0, a moby 0x100 bytes, the end's sentinel with it)
void draw_memory_take() {
    // (RAC1_PERF_DRAW_MEM; 0: copied every frame, as before) the copy's readers are the modern lighting and the ambient particles
    // (mrp_lighting.cpp, mrp_particles.cpp): with both off - the original graphics - nothing reads it, and the megabyte is not
    // copied (no range: a read would go to the live memory, and RAC1_DRAW_MEM_CHECK=1 would name it)
    static const bool always = rac1::perf::switch_value("RAC1_PERF_DRAW_MEM", 1) == 0;
    if (!always && g_modern_shadows == 0 && g_ambient_particles <= 0) {
        rac1::ee_copy_take(nullptr, 0);
        return;
    }
    rac1::EeCopyRange r[3];
    r[0] = {0x00130000u, 0x00220000u};
    const uint32_t first = lwu(OV(0x0015ffd8u)), last = lwu(OV(0x0015ffe0u));
    if (first >= 0x00100000u && last >= first && last - first < (4u << 20) && last + 0x200u <= rac1::ee_game_ram_end()) r[1] = {first, last + 0x200u};
    if (rac1::g_mod_code_any) r[2] = {rac1::MOD_LIGHTS, rac1::MOD_LIGHTS_END};  // (the plugins' lights, light_add: src/host/mod_code.h)
    rac1::ee_copy_take(r, rac1::g_mod_code_any ? 3 : 2);
}
uint64_t g_overlapped = 0;  // (the host frames whose game frames ran on the game thread: reported at the end)
// The devices read for the game frames the game thread runs (pad_presample): GLFW's input is the main thread's. One state per
// game frame, read as pad_packet would have read them one after the other (the mouse's motion in the first).
std::vector<hi::HostState> g_pad_pre;
// orig: (host) the devices' states for the host frame's `steps` game frames, read now (main thread)
void pad_presample(GLFWwindow* win, int steps) {
    g_pad_pre.clear();
    if (!g_input_ready || std::getenv("RAC1_SIM_INPUT") != nullptr) return;
    for (int k = 0; k < steps; ++k) g_pad_pre.push_back(host_state(win, g_remap.active()));
}
// orig: (host) the pad packet of a game frame (`pre` >= 0: the devices read for it by pad_presample)
void pad_packet(GLFWwindow* win, uint64_t frame, int pre = -1) {
    uint16_t held = 0;
    float lx = 0, ly = 0, rx = 0, ry = 0;
    // (a headless run (win == nullptr) ignores the physical gamepads: tests are deterministic; so does
    // a simulated run, RAC1_SIM_INPUT, in a window)
    static const bool simulated = std::getenv("RAC1_SIM_INPUT") != nullptr;
    g_sim_host = hi::HostState{};
    g_sim_host.pad_present = true;
    hi::HostState devices;  // (what the Controls page's rebinding reads)
    bool have_devices = false;
    // the Direct mouse (#117) when the game takes it this frame (the follow camera in gameplay; asked once a game frame),
    // and the PC's weapon actions: given to the game beside the packet
    const bool direct = rac1::advanced_mouse_direct() && g_bindings.mouse_mode == hi::MouseMode::kDirect;
    rac1::AdvancedHostInput extra;
#if defined(__WIIU__)
    rac1::wiiu_buttons::follow(g_bindings);  // (the texts' button pictures: ports/wiiu/game/wiiu_buttons.h)
#endif
    if (win != nullptr && !simulated && g_input_ready) {
        devices = pre >= 0 && static_cast<size_t>(pre) < g_pad_pre.size() ? g_pad_pre[static_cast<size_t>(pre)] : host_state(win, g_remap.active());
        have_devices = true;
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
        rac1::mp::chat_keys(devices, !g_remap.active() && !g_cursor_free);  // (the chat's key; while a message is written the keys are its own)
#endif
        hi::g_keys_any = std::any_of(devices.keys.begin(), devices.keys.end(), [](bool k) { return k; }) ||
                         std::any_of(devices.mouse_buttons.begin(), devices.mouse_buttons.end(), [](bool k) { return k; });
        if (hi::g_keys_any) hi::g_last_device = 2;
        if (hi::g_keyboard_reserved) {  // (G3b: the keyboard and mouse another local player's, their own packet; pad 1 the pads)
            hi::HostState kb = devices;
            kb.pad_present = false;
            kb.pad_buttons = {};
            kb.pad_axes = {0, 0, 0, 0, -1.0f, -1.0f};
            hi::to_packet(hi::compute(hi::player_bindings(hi::g_keyboard_player), kb, false), hi::g_keyboard_packet);
            if (hi::g_keyboard_player >= 2 && hi::g_keyboard_player <= hi::kPlayers) hi::g_player_state[hi::g_keyboard_player] = kb;
            devices.keys = {};
            devices.mouse_buttons = {};
            devices.mouse_dx = devices.mouse_dy = 0.0f;
            devices.wheel_up = devices.wheel_down = false;
        }
        hi::PadOutput o = hi::compute(g_bindings, devices, direct);
        // (enhancement, #186: on the hoverboard a held side key steers as the stick pushed to that side)
        if (!rac1::g_advanced_disabled && rac1::hero_mode_now() == rac1::HERO_MODE_BOARD) hi::board_steer_keys(o);
        held = o.held;
        // Enter and Escape normally share Start. A modal has distinct
        // accept and cancel actions. Keep a held key out of the parent.
        static uint16_t dialog_keys = 0;
        const bool cancel = devices.keys[GLFW_KEY_ESCAPE];
        const bool accept = devices.keys[GLFW_KEY_ENTER] || devices.keys[GLFW_KEY_KP_ENTER];
        if (!cancel && !accept) dialog_keys = 0;
        else if (rac1::options_ui::asking()) dialog_keys = cancel ? 0x10 : 0x40;
        if (dialog_keys) held = (held & ~0x800u) | (rac1::options_ui::asking() ? dialog_keys : 0);
        if (rac1::options_ui::asking()) {
            if (devices.keys[GLFW_KEY_LEFT] || devices.keys[GLFW_KEY_UP]) held |= 0x8000;
            if (devices.keys[GLFW_KEY_RIGHT] || devices.keys[GLFW_KEY_DOWN]) held |= 0x2000;
        }
        lx = o.lx;
        ly = o.ly;
        rx = o.rx;
        ry = o.ry;
        extra = {o.look_x, o.look_y, o.aim_x, o.aim_y, o.next_item, o.prev_item};
    }
#if defined(__WIIU__)
    else if (!simulated) {  // (the Wii U: no window, its pads read through the port)
        devices = rac1_wiiu_pad_state();
        have_devices = true;
        const hi::PadOutput o = hi::compute(g_bindings, devices, direct);
        held = o.held;
        lx = o.lx;
        ly = o.ly;
        rx = o.rx;
        ry = o.ry;
        extra = {o.look_x, o.look_y, o.aim_x, o.aim_y, o.next_item, o.prev_item};
    }
#endif
    // (testing) RAC1_SIM_MOUSE=<from>:<to>:<dx>:<dy>[;...]: the mouse moved dx, dy pixels a game frame in the game frames
    // from..to-1 (Direct when the game takes it, else as the stick), as the default bindings take the mouse;
    // RAC1_SIM_ITEM=<frame>:<n|p>[;...]: the next / previous weapon pressed at that frame
    if (simulated || win == nullptr) {
        static const char* sim_mouse = std::getenv("RAC1_SIM_MOUSE");
        for (const char* p = sim_mouse; p != nullptr && *p != 0;) {
            unsigned long long f0 = 0, f1 = 0;
            float dx = 0, dy = 0;
            if (std::sscanf(p, "%llu:%llu:%f:%f", &f0, &f1, &dx, &dy) == 4 && frame >= f0 && frame < f1) {
                hi::HostState ms;
                ms.mouse_dx = dx;
                ms.mouse_dy = dy;
                const hi::PadOutput o = hi::compute(g_bindings, ms, direct);
                rx = o.rx;
                ry = o.ry;
                extra.look_x = o.look_x;
                extra.look_y = o.look_y;
                extra.aim_x = o.aim_x;
                extra.aim_y = o.aim_y;
            }
            p = std::strchr(p, ';');
            if (p != nullptr) ++p;
        }
        // RAC1_SIM_KB=<from>:<to>:<keys>[;...]: (G3b, the keyboard as another local player) the keys (letters and digits,
        // GLFW's codes; space ' ' as '_') held in the game frames from..to-1, made the keyboard player's packet when a
        // player has the keyboard (host_input g_keyboard_reserved), as pad_packet makes it from the real keys
        if (static const char* sim_kb_set = std::getenv("RAC1_SIM_KB"); sim_kb_set != nullptr) {
            static const char* sim_kb = sim_kb_set;
            hi::HostState kb;
            for (const char* p = sim_kb; p != nullptr && *p != 0;) {
                unsigned long long f0 = 0, f1 = 0;
                char keys[32] = {};
                if (std::sscanf(p, "%llu:%llu:%31[^;]", &f0, &f1, keys) == 3 && frame >= f0 && frame < f1)
                    for (const char* k = keys; *k != 0; ++k) {
                        const int c = *k == '_' ? GLFW_KEY_SPACE : std::toupper(static_cast<unsigned char>(*k));
                        if (c >= 0 && c < static_cast<int>(kb.keys.size())) kb.keys[static_cast<size_t>(c)] = true;
                    }
                p = std::strchr(p, ';');
                if (p != nullptr) ++p;
            }
            // (also a press for a player choosing its device, G6: the listen takes it)
            hi::g_keys_any = std::any_of(kb.keys.begin(), kb.keys.end(), [](bool k) { return k; });
            if (hi::g_keyboard_reserved) hi::to_packet(hi::compute(hi::player_bindings(hi::g_keyboard_player), kb, false), hi::g_keyboard_packet);
        }
        static const char* sim_item = std::getenv("RAC1_SIM_ITEM");
        for (const char* p = sim_item; p != nullptr && *p != 0;) {
            unsigned long long f = 0;
            char c = 0;
            if (std::sscanf(p, "%llu:%c", &f, &c) == 2 && frame >= f && frame < f + 2) (c == 'p' ? extra.prev_item : extra.next_item) = true;
            p = std::strchr(p, ';');
            if (p != nullptr) ++p;
        }
    }
    rac1::advanced_host_input(extra);
    {  // the vibration of the game frame before (#10), for the pad (host_input_poll)
        auto take = [](int player) {
            rac1::VibeOut v;
            rac1::vibration_take_player(player, v);
            rac1::rumble::Output out;
            out.low = v.low;
            out.high = v.high;
            out.left = v.left;
            out.right = v.right;
            out.dualsense = v.dualsense;
            out.r2 = rac1::rumble::Trigger{v.r2.kind, v.r2.a, v.r2.b, v.r2.c};
            out.l2 = rac1::rumble::Trigger{v.l2.kind, v.l2.a, v.l2.b, v.l2.c};
            out.health = v.health;
            return out;
        };
        const int players = std::min(rac1::mp::players_local_count(), kRumblePlayers);
        rac1::rumble::Output out = take(rac1::mp::players_pad_player()), others[kRumblePlayers + 1];
        out.player = rac1::g_split_views >= 2 ? 1 : 0;  // (G3b: local split screen, player 1's pad in its colour)
        others[1] = out;
        for (int n = 2; n <= players; ++n) {
            others[n] = take(n);
            others[n].player = n;
        }
        {
            std::lock_guard<std::mutex> lock(g_rumble_lock);
            g_rumble = out;
            std::copy(std::begin(others), std::end(others), g_rumbles);
            g_rumble_count = players;
            g_rumble_time = std::chrono::steady_clock::now();
        }
        // (testing) RAC1_DUALSENSE_OUT in a headless run: the reports written here, once a game frame (no pad is polled)
        static const bool fake_pad = std::getenv("RAC1_HEADLESS") != nullptr && std::getenv("RAC1_DUALSENSE_OUT") != nullptr;
#if defined(RAC_RUMBLE_PADS)
        if (fake_pad && players >= 2) {  // (a file a player: <file>, <file>.1, ...)
            std::vector<rac1::rumble::PadOutput> pads;
            for (int n = 1; n <= players; ++n) pads.push_back({"fake-dualsense", n - 1, others[n]});
            rac1::rumble::set_pads(pads);
        } else
#endif
        if (fake_pad) rac1::rumble::set("fake-dualsense", out);
#if defined(__WIIU__)
        rac1::rumble::set(g_pad_guid, out);  // (the GamePad's motor: no host_input_poll pad on the Wii U)
#endif
        static const bool vlog = std::getenv("RAC1_VIBRATION_LOG") != nullptr;  // (testing: what the host takes, when it changes)
        static rac1::rumble::Output vlast;
        if (vlog && (out.low != vlast.low || out.high != vlast.high || out.left != vlast.left || out.right != vlast.right ||
                     out.dualsense != vlast.dualsense)) {
            std::printf("[vibe] host frame %llu low %.2f high %.2f left %.2f right %.2f%s\n", static_cast<unsigned long long>(frame), out.low,
                        out.high, out.left, out.right, out.dualsense ? " (triggers)" : "");
            vlast = out;
        }
    }
    // (testing) RAC1_SIM_DELAY=N: the RAC1_SIM_INPUT script starts N frames late (after a level's arrival scene)
    static const uint64_t sim_delay = std::getenv("RAC1_SIM_DELAY") != nullptr ? std::strtoull(std::getenv("RAC1_SIM_DELAY"), nullptr, 0) : 0;
    if (const char* sim = frame >= sim_delay ? std::getenv("RAC1_SIM_INPUT") : nullptr) {
        frame -= sim_delay;
        if (std::strcmp(sim, "forward") == 0 && frame >= 30) ly = -1.0f;
        if (std::strcmp(sim, "jump") == 0 && (frame % 60) < 5) held |= 0x0040;
        if (std::strcmp(sim, "dive") == 0 && frame >= 30 && (frame % 40) < 4) held |= 0x0080;  // (testing) square: the dive from the water's surface
        if (std::strcmp(sim, "turn") == 0 && frame >= 30) { ly = -1.0f; lx = (frame / 90) % 2 ? 1.0f : -1.0f; }
        if (std::strcmp(sim, "attack") == 0 && frame >= 30) {  // walk and swing the wrench
            ly = frame % 240 < 120 ? -1.0f : 0.0f;
            lx = (frame / 240) % 2 ? 0.6f : -0.6f;
            if ((frame % 40) < 4) held |= 0x0080;
        }
        if (std::strcmp(sim, "quick") == 0 && frame >= 130 && frame < 200) {  // the quick select (triangle) and the stick
            held |= 0x0010;
            if (frame >= 150) { lx = 0.0f; ly = -1.0f; }
        }
        if (std::strcmp(sim, "fire") == 0) {  // the first quick-select item chosen, then fired (circle)
            if (frame >= 130 && frame < 170) { held |= 0x0010; if (frame >= 140) ly = -1.0f; }
            if (frame >= 200 && (frame % 40) < 4) held |= 0x0020;
        }
        if (std::strcmp(sim, "look") == 0 && frame >= 30 && frame < 300) {  // the first-person look (L1) and the right stick
            held |= 0x0004;
            if (frame >= 60 && frame < 150) rx = 1.0f;
            if (frame >= 150 && frame < 200) ry = -1.0f;
        }
        if (std::strcmp(sim, "start") == 0) {  // the pause menu: Start, down twice, up once, Start again to leave
            if ((frame >= 120 && frame < 124) || (frame >= 420 && frame < 424)) held |= 0x0800;
            if ((frame >= 200 && frame < 204) || (frame >= 240 && frame < 244)) held |= 0x4000;
            if (frame >= 280 && frame < 284) held |= 0x1000;
        }
        if (std::strncmp(sim, "ship", 4) == 0) {  // testing: Veldin's ending. "ship": Start skips the opening cutscene
            // (game mode 2 before frame 1000); "shipskip": Start also skips every later cutscene, the movies and the level exit's story
            // (every game mode but 0 and 3)
            const int32_t md = lw(OV(0x0015f5c4));
            // "shipwalkall": shipwalk, also in another player's scene (game mode 2 on this machine), and from 2340 no more Start
            // (testing: a Shared room's scene, the others walking and jumping through it)
            const bool walk_all = std::strcmp(sim, "shipwalkall") == 0;
            const bool all = std::strcmp(sim, "shipskip") == 0 || std::strcmp(sim, "shipwalk") == 0 || std::strcmp(sim, "shipturn") == 0 ||
                             (walk_all && frame < 2340);
            // "shipturn": shipskip, then from game frame 2340 the camera turns (the right stick at half) while Ratchet stands (testing: the
            // water's reflections with the view turning)
            if (std::strcmp(sim, "shipturn") == 0 && frame >= 2340 && md == 0) rx = 0.5f;
            // "shipwalk": shipskip, then from game frame 2340 Ratchet walks forward, turning a little, and jumps every 60 frames
            // (testing: the water's reflections with Ratchet moving past it)
            if ((std::strcmp(sim, "shipwalk") == 0 || walk_all) && frame >= 2340 && (md == 0 || (walk_all && md == 2))) {
                ly = -1.0f;
                lx = 0.25f;
                if ((frame - 2340) % 60 < 5) held |= 0x0040;
            }
            // (RAC1_SIM_SKIP_UNTIL=<frame>: no more skipping from that frame: the free mode's credits watched, F8, run f8a on
            // 6e0fa12, where shipwalk's Start ended them at once)
            static const uint64_t skip_until = std::getenv("RAC1_SIM_SKIP_UNTIL") != nullptr ? std::strtoull(std::getenv("RAC1_SIM_SKIP_UNTIL"), nullptr, 10) : 0;
            if (all && (skip_until == 0 || frame < skip_until)) {
                if (md != 0 && md != 3 && frame % 20 == 0) held |= 0x0800;  // one frame a press, never in gameplay (the pause menu)
            } else if (md == 2 && frame < 1000 && frame % 20 < 4 && !walk_all) {
                held |= 0x0800;
#if defined(__WIIU__)
            }
        }
        if (std::strcmp(sim, "explore") == 0) {  // testing (the levels' checks): out of gameplay Start every 20 frames as "shipskip";
            // in gameplay forward, a turn of 40 frames every 240, a jump every 90, an attack every 150
            const int32_t md = lw(OV(0x0015f5c4));
            if (md != 0 && md != 3) {
                if (frame % 20 == 0) held |= 0x0800;
            } else if (md == 0) {
                ly = -1.0f;
                if (frame % 240 < 40) lx = 1.0f;
                if (frame % 90 < 4) held |= 0x0040;
                if (frame % 150 < 3) held |= 0x0080;
#endif
            }
        }
        if (std::strcmp(sim, "animsheet") == 0) {  // testing: Start at 120; from 200 the hero's update off (the frame's
            // enable bit 1) and his animation set n (RAC1_ANIM_FIRST.., 16 frames each) started at frame 0; shots via RAC1_SHOTS
            if (frame >= 120 && frame < 124) held |= 0x0800;
            constexpr OvConst<0x0016c058u> C{};
            if (frame == 200 && std::getenv("RAC1_ANIM_FREEZE") != nullptr) sw(C + 8, lwu(C + 8) & ~1u);
            static const int first = std::getenv("RAC1_ANIM_FIRST") ? std::atoi(std::getenv("RAC1_ANIM_FIRST")) : 0;
            if (frame >= 208 && (frame - 208) % 16 == 0) {
                const int n = first + static_cast<int>((frame - 208) / 16);
                if (n < 128) {
                    rac1::hero_anim_set(static_cast<uint32_t>(n), 0, -1.0f);
                    std::printf("[anim] frame %llu set %d\n", static_cast<unsigned long long>(frame), n);
                }
            }
        }
        if (std::strcmp(sim, "wrench") == 0) {  // testing: Start at 120; square at 200 / 216 / 232 (the combo), R1 +
            // square at 320 (the throw) with the stick forward from 330; each frame: state, combo step, animation time, speed
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if ((frame >= 200 && frame < 203) || (frame >= 216 && frame < 219) || (frame >= 232 && frame < 235)) held |= 0x0080;
            if (frame >= 318 && frame < 326) held |= 0x0008;
            if (frame >= 320 && frame < 323) held |= 0x0080;
            if (frame >= 330 && frame < 450) ly = -1.0f;
            if (frame >= 198 && frame < 450)
                std::printf("[wrench] frame %llu state %d step %d t %.1f speed %.2f thrown %d\n", static_cast<unsigned long long>(frame), static_cast<int32_t>(hero_view().state),
                            static_cast<int32_t>(hero_view().word_a60), static_cast<float>(hero_view().anim_pos), std::hypot(static_cast<float>(hero_view().move_vel.x), static_cast<float>(hero_view().move_vel.y)) * 60.0f, static_cast<uint8_t>(hero_view().slots[0].byte_3a));
        }
        if (std::strcmp(sim, "djump") == 0) {  // testing: Start at 120; cross at 200 and again at 216 (the double
            // jump); RAC1_PACK=<item> asks that pack for slot 3 at frame 150 (0x14166c, owned 0x13d4c0+item); the height logged
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (frame >= 150 && std::getenv("RAC1_PACK") != nullptr) {  // (the slot's record itself: the physics read its item)
                const uint32_t id = static_cast<uint32_t>(std::strtol(std::getenv("RAC1_PACK"), nullptr, 0));
                inventory_view().owned[id] = 1;
                sw(0x0014166c, id);
                hero_view().slots[3].item = id;
            }
            static const uint64_t again = std::getenv("RAC1_DJ_AT") != nullptr ? std::strtoull(std::getenv("RAC1_DJ_AT"), nullptr, 10) : 216;
            if ((frame >= 200 && frame < 212) || (frame >= again && frame < again + 12)) held |= 0x0040;
            if (frame >= 195 && frame < 300)
                std::printf("[djump] frame %llu state %d z %.3f slot3 %d/%d\n", static_cast<unsigned long long>(frame), static_cast<int32_t>(hero_view().state), lwc1(hero_view().moby + 0x18),
                            static_cast<int32_t>(hero_view().slots[3].state), static_cast<int32_t>(hero_view().slots[3].item));
        }
        if (std::strcmp(sim, "move") == 0) {  // testing: Start at 120; the stick forward 200..300, back 300..360,
            // let go 360..430, forward again 430..520 with cross (jump) at 440; each frame: state, speed (u/s), facing, height
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (frame >= 200 && frame < 300) ly = -1.0f;
            if (frame >= 300 && frame < 360) ly = 1.0f;
            if (frame >= 430 && frame < 520) ly = -1.0f;
            if (frame >= 440 && frame < 444) held |= 0x0040;
            if (frame >= 195 && frame < 520)
                std::printf("[move] frame %llu state %d speed %.2f facing %.3f z %.3f\n", static_cast<unsigned long long>(frame), static_cast<int32_t>(hero_view().state),
                            std::hypot(static_cast<float>(hero_view().move_vel.x), static_cast<float>(hero_view().move_vel.y)) * 60.0f, static_cast<float>(hero_view().rot.z), lwc1(hero_view().moby + 0x18));
        }
        if (std::strcmp(sim, "spin") == 0) {  // testing: Start at 120 (the arrival scene skipped), then the right stick held
            // right from 200: the hero still, the camera turning around him (the shadows' stability)
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (frame >= 200) rx = 1.0f;
        }
        if (std::strcmp(sim, "stick") == 0 || std::strcmp(sim, "stickaim") == 0) {  // testing: Start at 120; the right
            // stick right 200..240, up 260..300 (with L2 held 190..340 for "stickaim"); the camera's heading / pitch and options
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (sim[5] == 'a' && frame >= 190 && frame < 340) held |= 0x0001;
            if (frame >= 200 && frame < 240) rx = 1.0f;
            if (frame >= 260 && frame < 300) ry = -1.0f;
            if (frame >= 190 && frame < 360 && frame % 10 == 0) {
                const uint32_t c = rac1::camera_view().active;
                std::printf("[stick] frame %llu opt_x %d opt_y %d heading %.3f pitch %.3f\n", static_cast<unsigned long long>(frame), lw(0x0015ede0), lw(0x0015eddc),
                            static_cast<float>(camera_view().angles.z), std::atan2(lwc1(c + 8), std::hypot(lwc1(c), lwc1(c + 4))));
            }
        }
        if (std::strcmp(sim, "aimwrench") == 0) {  // testing: "aimfire", then square (the wrench) at 420 and 460;
            // the hero's held-item mobys logged
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (frame >= 200 && frame < 400) held |= 0x0001;
            if (frame >= 280 && frame < 360) held |= 0x0002;
            if ((frame >= 420 && frame < 424) || (frame >= 460 && frame < 464)) held |= 0x0080;
            if (frame % 20 == 0 && frame >= 140)
                std::printf("[wrench] frame %llu state %d item %u held-class %d 0x141660 %08x %08x %08x %08x\n", static_cast<unsigned long long>(frame), static_cast<int32_t>(hero_view().state),
                            hero_view().slots[0].item.as<uint32_t>(), hero_view().ship_moby != 0 ? lh(hero_view().ship_moby + 0xa6) : -1, lwu(0x00141660), lwu(0x00141664), lwu(0x00141668),
                            lwu(0x0014166c));
        }
        if (std::strcmp(sim, "aimfire") == 0) {  // testing: Start at 120, L2 held 200..400, the right stick up
            // 220..240 (the camera's pitch), R2 held 280..360 (with RAC1_GIVE_ITEMS=0xf RAC1_EQUIP=0xf: the blaster)
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (frame >= 200 && frame < 400) held |= 0x0001;
            if (frame >= 220 && frame < 240) ry = -1.0f;
            if (frame >= 280 && frame < 360) held |= 0x0002;
        }
        if (std::strcmp(sim, "aimback") == 0) {  // testing: Start at 120, L2 held 200..420: the right stick turns
            // the aim about 180 degrees (200..270), then the stick back (280..400): the backpedal
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (frame >= 200 && frame < 420) held |= 0x0001;
            if (frame >= 200 && frame < 270) rx = 1.0f;
            if (frame >= 280 && frame < 400) ly = 1.0f;
        }
        if (std::strcmp(sim, "flips") == 0) {  // testing: Start at 120; a strafe flip (L2 + stick right + cross at
            // 260), then the crouch flip (R1 held 380..430, the stick flicked left at 400, cross at 402); state and position logged
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (frame >= 200 && frame < 320) { held |= 0x0001; if (frame >= 240) lx = 1.0f; }
            if (frame >= 260 && frame < 264) held |= 0x0040;
            if (frame >= 380 && frame < 430) held |= 0x0008;
            if (frame >= 400 && frame < 420) lx = -1.0f;
            if (frame >= 402 && frame < 406) held |= 0x0040;
            if (frame >= 250 && frame < 480)
                std::printf("[flips] frame %llu state %d pos %.2f %.2f %.2f\n", static_cast<unsigned long long>(frame), static_cast<int32_t>(hero_view().state),
                            lwc1(hero_view().moby + 0x10), lwc1(hero_view().moby + 0x14), lwc1(hero_view().moby + 0x18));
        }
        if (std::strcmp(sim, "aimjump") == 0) {  // testing: Start at 120, L2 held 200..420 with the stick right,
            // cross (jump) at 260 and 340; every 5 frames: state, facing, camera heading, position (x, y, z)
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (frame >= 200 && frame < 420) { held |= 0x0001; lx = 1.0f; }
            if ((frame >= 260 && frame < 264) || (frame >= 340 && frame < 344)) held |= 0x0040;
            if (frame >= 250 && frame < 400 && frame % 5 == 0)
                std::printf("[aimjump] frame %llu state %d facing %.3f camera %.3f pos %.2f %.2f %.2f\n", static_cast<unsigned long long>(frame), static_cast<int32_t>(hero_view().state),
                            static_cast<float>(hero_view().rot.z), static_cast<float>(camera_view().angles.z), lwc1(hero_view().moby + 0x10), lwc1(hero_view().moby + 0x14), lwc1(hero_view().moby + 0x18));
        }
        if (std::strcmp(sim, "aimstrafe") == 0) {  // testing: Start at 120, L2 held 200..500 with the stick right
            // (200..330), back (330..430), the right stick turning (430..480), R2 at 300; the hero's / camera's heading logged
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (frame >= 200 && frame < 500) held |= 0x0001;
            if (frame >= 200 && frame < 330) lx = 1.0f;
            if (frame >= 330 && frame < 430) ly = 1.0f;
            if (frame >= 430 && frame < 480) rx = 1.0f;
            if (frame >= 300 && frame < 304) held |= 0x0002;
            if (frame % 10 == 0 || (frame >= 496 && frame < 530))
                std::printf("[aim] frame %llu state %d facing %.3f camera %.3f pos %.2f %.2f speed %.2f cam-hero dist %.2f dz %.2f\n",
                            static_cast<unsigned long long>(frame), static_cast<int32_t>(hero_view().state), static_cast<float>(hero_view().rot.z), static_cast<float>(camera_view().angles.z),
                            lwc1(hero_view().moby + 0x10), lwc1(hero_view().moby + 0x14), static_cast<float>(hero_view().target_speed),
                            std::hypot(static_cast<float>(camera_view().position.x) - hero_view().pos.x, static_cast<float>(camera_view().position.y) - hero_view().pos.y),
                            static_cast<float>(camera_view().position.z) - hero_view().pos.z);
        }
        if (std::strcmp(sim, "strafecam") == 0 || std::strcmp(sim, "strafecam0") == 0) {  // testing (RAC1_ADVANCED=1, Movement
            // Strafing or RAC 3): Start at 120, L2 held 200..250 with the stick right, then the right stick right 255..340 (the
            // camera turned just after the strafe; not for "strafecam0": the view's release alone); the camera's heading logged 240..380
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (frame >= 200 && frame < 250) { held |= 0x0001; lx = 1.0f; }
            if (sim[9] == 0 && frame >= 255 && frame < 340) rx = 1.0f;
            if (frame >= 240 && frame < 380)
                std::printf("[strafecam] frame %llu state %d facing %.3f camera %.3f strafing %d\n", static_cast<unsigned long long>(frame), static_cast<int32_t>(hero_view().state),
                            static_cast<float>(hero_view().rot.z), static_cast<float>(camera_view().angles.z), advanced_strafing() ? 1 : 0);
        }
        if (std::strcmp(sim, "qshold") == 0) {  // Start at 120 (the arrival scene skipped), the quick select held 200..360
            // with the stick up, the frame counters logged (Advanced > pause in the quick select: they stop)
            if (frame >= 120 && frame < 124) held |= 0x0800;
            if (frame >= 200 && frame < 360) { held |= 0x0010; if (frame >= 230) ly = -1.0f; }
            if (frame % 20 == 0) std::printf("[qshold] frame %llu 0x15f5cc %u 0x15eea4 %u\n", static_cast<unsigned long long>(frame), lwu(OV(0x0015f5cc)), lwu(0x0015eea4));
        }
        if (std::strcmp(sim, "shoot") == 0 && frame >= 100 && (frame % 40) < 4) held |= 0x0020;  // the item in hand used (circle)
        if (std::strcmp(sim, "shootwalk") == 0 && frame >= 100) {  // walking forward, the item used every 40 frames: the hero follows his bombs
            ly = -1.0f;
            if ((frame % 40) < 4) held |= 0x0020;
        }
        if (std::strcmp(sim, "hold") == 0 && frame >= 100) held |= 0x0020;  // the item in hand used and held (circle: the Suck Cannon's beam)
        if (std::strcmp(sim, "holdwalk") == 0 && frame >= 100) { held |= 0x0020; ly = (frame % 300) < 150 ? -1.0f : 0.0f; }  // held, walking
        if (std::strncmp(sim, "vendor:", 7) == 0) {  // testing: triangle every 90 frames until the vendor's screens are
            // up (game mode 5), then from 60 frames later one key every 30 frames (the keys of "menu:": u d l r x o t s e 1 2 .)
            static uint64_t vopen = 0;
            const char* keys = sim + 7;
            if (vopen == 0 && lw(OV(0x0015f5c4)) == 5) vopen = frame + 60;
            // (RAC1_VENDOR_OPEN=<buttons> the opening press, e.g. 0x20 circle: the item 0x20 in hand opens the screens
            // with no Vendor moby, 0x29a6b0 from the hero's item code)
            static const uint32_t open_buttons = std::getenv("RAC1_VENDOR_OPEN") != nullptr ? static_cast<uint32_t>(std::strtoul(std::getenv("RAC1_VENDOR_OPEN"), nullptr, 0)) : 0x0010u;
            if (vopen == 0 && frame >= 100 && (frame % 90) < 4) held |= open_buttons;
            const size_t n = std::strlen(keys);
            if (vopen != 0 && frame >= vopen && (frame - vopen) % 30 < 4 && (frame - vopen) / 30 < n) {
                switch (keys[(frame - vopen) / 30]) {
                    case 'u': held |= 0x1000; break;
                    case 'd': held |= 0x4000; break;
                    case 'l': held |= 0x8000; break;
                    case 'r': held |= 0x2000; break;
                    case 'x': held |= 0x0040; break;
                    case 'o': held |= 0x0020; break;
                    case 't': held |= 0x0010; break;
                    case 's': held |= 0x0800; break;
                    case 'e': held |= 0x0100; break;
                    case '1': held |= 0x0004; break;
                    case '2': held |= 0x0008; break;
                    case '3': held |= 0x0001; break;
                    case '4': held |= 0x0002; break;
                }
            }
        }
        if (std::strcmp(sim, "vendor") == 0 && frame >= 100) {  // testing: triangle every 90 frames (a Vendor opens), then
            // right on the d-pad and cross (a purchase) between the presses
            if ((frame % 90) < 4) held |= 0x0010;
            if ((frame % 90) >= 40 && (frame % 90) < 44) held |= 0x2000;
            if ((frame % 90) >= 60 && (frame % 90) < 64) held |= 0x0040;
        }
        if (std::strncmp(sim, "menu:", 5) == 0 || std::strncmp(sim, "map:", 4) == 0) {  // the pause menu opened (Start at 120;
            // map: Select), then one key every 30 frames from 60 frames after it is up (game mode 3, 0x15f5c4): u d l r up /
            // down / left / right, x cross, o circle, t triangle, s Start, e Select, 1 / 2 L1 / R1, 3 / 4 L2 / R2, . nothing
            static uint64_t open = 0;
            const bool map = sim[1] == 'a';
            const char* keys = sim + (map ? 4 : 5);
            // (RAC1_MENU_AT: at that frame instead, the arrival scene skipped by Start at 120)
            static const uint64_t at = std::getenv("RAC1_MENU_AT") != nullptr ? std::strtoull(std::getenv("RAC1_MENU_AT"), nullptr, 10) : 120;
            if (frame >= at && frame < at + 4) held |= map ? 0x0100 : 0x0800;
            if (at != 120 && frame >= 120 && frame < 124) held |= 0x0800;
            if (open == 0 && frame >= at + 4 && lw(OV(0x0015f5c4)) == 3) open = frame + 60;
            const size_t n = std::strlen(keys);
            if (open != 0 && frame >= open && (frame - open) % 30 < 4 && (frame - open) / 30 < n) {
                switch (keys[(frame - open) / 30]) {
                    case 'u': held |= 0x1000; break;
                    case 'd': held |= 0x4000; break;
                    case 'l': held |= 0x8000; break;
                    case 'r': held |= 0x2000; break;
                    case 'x': held |= 0x0040; break;
                    case 'o': held |= 0x0020; break;
                    case 't': held |= 0x0010; break;
                    case 's': held |= 0x0800; break;
                    case 'e': held |= 0x0100; break;
                    case '1': held |= 0x0004; break;
                    case '2': held |= 0x0008; break;
                    case '3': held |= 0x0001; break;
                    case '4': held |= 0x0002; break;
                    case 'h': sim_host_press(keys, (frame - open) / 30); break;  // (RAC1_SIM_HOST's next input)
                    default: break;
                }
            }
        }
        if (std::strncmp(sim, "title:", 6) == 0) {  // the boot's title: Start 60 frames into the title (game mode 0),
            // then one key every 30 frames from 60 frames after the main menu is up (mode 3), as menu:<keys>
            static uint64_t title_at = 0, open = 0;
            const char* keys = sim + 6;
            if (boot_in_card_check() && frame % 60 < 4) held |= 0x0800;  // (the memory card's message: any button)
            if (title_at == 0 && boot_in_title() && lw(OV(0x0015f5c4)) == 0) title_at = frame + (std::getenv("RAC1_TITLE_WAIT") != nullptr ? std::strtoull(std::getenv("RAC1_TITLE_WAIT"), nullptr, 10) : 60);  // (RAC1_TITLE_WAIT: other than 60 frames)
            if (title_at != 0 && frame >= title_at && frame < title_at + 4 && lw(OV(0x0015f5c4)) == 0) held |= 0x0800;
            if (open == 0 && title_at != 0 && lw(OV(0x0015f5c4)) == 3) open = frame + 60;
            const size_t n = std::strlen(keys);
            if (open != 0 && frame >= open && (frame - open) % 30 < 4 && (frame - open) / 30 < n) {
                switch (keys[(frame - open) / 30]) {
                    case 'u': held |= 0x1000; break;
                    case 'd': held |= 0x4000; break;
                    case 'l': held |= 0x8000; break;
                    case 'r': held |= 0x2000; break;
                    case 'x': held |= 0x0040; break;
                    case 'o': held |= 0x0020; break;
                    case 't': held |= 0x0010; break;
                    case 's': held |= 0x0800; break;
                    case 'h': sim_host_press(keys, (frame - open) / 30); break;  // (RAC1_SIM_HOST's next input)
                    default: break;
                }
            }
        }
        if (std::strncmp(sim, "at:", 3) == 0) {  // testing: at:<frame>:<keys>, one key every 30 frames from that
            // frame, as menu:<keys> (s Start, x cross, o circle, t triangle, u d l r, . nothing)
            char* rest = nullptr;
            const uint64_t from = std::strtoull(sim + 3, &rest, 10);
            const char* keys = rest != nullptr && *rest == ':' ? rest + 1 : "";
            const size_t n = std::strlen(keys);
            if (frame >= from && (frame - from) % 30 < 4 && (frame - from) / 30 < n) {
                switch (keys[(frame - from) / 30]) {
                    case 'u': held |= 0x1000; break;
                    case 'd': held |= 0x4000; break;
                    case 'l': held |= 0x8000; break;
                    case 'r': held |= 0x2000; break;
                    case 'x': held |= 0x0040; break;
                    case 'o': held |= 0x0020; break;
                    case 't': held |= 0x0010; break;
                    case 's': held |= 0x0800; break;
                    default: break;
                }
            }
        }
        if (std::strncmp(sim, "seq:", 4) == 0) sim_script(sim + 4, frame, held, lx, ly, rx, ry);  // (a timed script, sim_script.h)
        // (testing: RAC1_SIM_EXTRA=<script>, a seq script's presses added over the input above, e.g. shipwalk with the HUD
        // button or Start at chosen frames: "1000+4:l3;1400+2:st". Not with a seq input: sim_script parses one script a run)
        if (static const char* s_extra = std::getenv("RAC1_SIM_EXTRA"); s_extra != nullptr && std::strncmp(sim, "seq:", 4) != 0) sim_script(s_extra, frame, held, lx, ly, rx, ry);
        sim_autopilot(frame, held, lx, ly);  // (RAC1_AUTOPILOT, sim_autopilot.h)
        if (std::strcmp(sim, "hud") == 0 && frame >= 30 && (frame % 120) < 4) held |= 0x0200;  // the HUD shown (L3)
        if (std::strcmp(sim, "throw") == 0 && frame >= 30 && (frame % 120) < 30) held |= (frame % 120) < 4 ? 0x0088 : 0x0008;  // throw the wrench (R1 + square)
    }
    // the Controls page awaits a new input: the devices go to the rebinding, the game's pad is idle (until the
    // new input is let go: no press of it reaches the game)
    // (another player's, in the split screen: that player's device, its bindings and its packet)
    hi::g_player_idle = 0;
    if (g_remap.active() && g_remap_player >= 2) {
        hi::Bindings b = hi::player_bindings(g_remap_player);  // (its own made only when something changed: not by one cancelled)
        if (g_remap.frame(b, hi::g_player_state[g_remap_player])) hi::g_player_idle = g_remap_player;
        if (b.map != hi::player_bindings(g_remap_player).map) hi::player_bindings_own(g_remap_player) = b;
    } else if (g_remap.active() && g_remap.frame(g_bindings, have_devices ? devices : g_sim_host)) {
        held = 0;
        lx = ly = rx = ry = 0.0f;
    }
    hi::to_packet(hi::PadOutput{held, lx, ly, rx, ry}, g_host_pad_packet);
}

// orig: (host) at start, with the modern renderer on: its assets for every level, the title and the flight are there (the
// file each of the setup's exporters writes last in a level's directory, src/setup/mrp_export.cpp), else one clear error
// naming the first one missing and the setup that makes them (assets/generated deleted, or part of it: without them the
// game draws its levels wrong or without their mobys). The same files tools/setup.py looks at (step_missing).
void check_mrp_assets(bool moby, bool world) {
    std::vector<std::string> dirs;
    for (int lv = 0; lv < 19; ++lv) dirs.push_back("level" + std::to_string(lv));
    dirs.push_back("title");
    dirs.push_back("flight");
    std::vector<std::filesystem::path> want;
    if (moby) {
        const char* r = std::getenv("RAC1_MRP_DIR");  // (mrp_moby_renderer.cpp's asset_root)
        const std::filesystem::path root = r != nullptr ? r : rac1::io::asset_path("generated/mrp/moby");
        for (const std::string& d : dirs) want.push_back(root / d / "textures.mrpt");
        for (int k = 0; k < 4; ++k) want.push_back(root / "armor" / (std::to_string(k) + ".mrpt"));
    }
    if (world) {
        const char* r = std::getenv("RAC1_MRPW_DIR");  // (mrp_world_renderer.cpp's asset_root)
        const std::filesystem::path root = r != nullptr ? r : rac1::io::asset_path("generated/mrp/world");
        for (const std::string& d : dirs) want.push_back(root / d / "world.mrpw");
    }
    size_t missing = 0;
    std::string first;
    std::error_code ec;
    for (const std::filesystem::path& p : want)
        if (!std::filesystem::is_regular_file(p, ec)) {
            if (missing++ == 0) first = p.string();
        }
    if (missing == 0) return;
#if defined(_WIN32)
    const char* setup = "setup.cmd";
#else
    const char* setup = "./setup.sh";
#endif
    std::fprintf(stderr,
                 "rac1-native: Error: the modern renderer's assets are missing (%zu of %zu files, e.g. %s).\n"
                 "             The levels will be drawn without them (wrong, or without their objects).\n"
                 "             Run %s to generate them again.\n",
                 missing, want.size(), first.c_str(), setup);
}


// orig: (host) Options > Display > Game Speed (as R&C 2's, and faster): the game's speed for the next host frame, 0.5 .. 1.2. In
// play only (game mode 0): the menus, the vendor, the cutscenes, the movies, the landing, the title, the loads and the game's
// own waits (a fade, a dialogue's blocking loop) at full speed. Never while a multiplayer lobby or game is on: the machines
// keep one pace. Called between two host frames, the game thread joined.
// RAC1_SPEED_LOG=1 (testing): each change printed
double game_speed_now(bool exiting, uint64_t turn_frame) {
    const int pc = rac1::graphics_game_speed();
    bool on = pc != 100 && !exiting && !boot_active() && !ee_thread_suspended() && lw(OV(0x0015f5c4)) == 0;
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
    on = on && !rac1::mp::session_active();
#endif
    static const bool log = std::getenv("RAC1_SPEED_LOG") != nullptr;
    static int last = 100;
    const int now = on ? pc : 100;
    if (log && now != last) std::printf("[speed] frame %llu: %d %%\n", static_cast<unsigned long long>(turn_frame), now);
    last = now;
    return static_cast<double>(now) / 100.0;
}

// orig: (host) Options > Display > Pause on Focus Loss: true while the game is to be held because the window (`win`; none in a
// headless run) does not have the focus. Once a turn of the main loop, `turn_frame` its frame number. Never while a multiplayer
// lobby or game is on: the other machines would wait for this one.
// RAC1_TEST_UNFOCUSED=<frame>,<turns> (testing): from that frame, that many turns of the loop without the focus
bool focus_paused(GLFWwindow* win, uint64_t turn_frame) {
    static uint64_t test_at = 0, test_turns = 0;
    static const bool test = [] {
        const char* const e = std::getenv("RAC1_TEST_UNFOCUSED");
        unsigned long long at = 0, turns = 0;
        if (e == nullptr || std::sscanf(e, "%llu,%llu", &at, &turns) != 2) return false;
        test_at = at;
        test_turns = turns;
        return true;
    }();
    bool focused = win == nullptr || glfwGetWindowAttrib(win, GLFW_FOCUSED) != 0;
    if (test && test_turns != 0 && turn_frame >= test_at) {
        --test_turns;
        focused = false;
    }
    bool on = rac1::graphics_focus_pause();
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
    on = on && !rac1::mp::session_active();
#endif
    static rac::ui::FocusHold hold;  // (held only once the window has had the focus: rac/ui/focus.h)
    const bool held = hold.step(on, focused);
    if (hold.changed()) {
        if (held) std::printf("[host] frame %llu: the window lost the focus, the game held (Pause on Focus Loss)\n", static_cast<unsigned long long>(turn_frame));
        else std::printf("[host] frame %llu: the game goes on after %llu turns (Pause on Focus Loss)\n", static_cast<unsigned long long>(turn_frame),
                         static_cast<unsigned long long>(hold.turns()));
        std::fflush(stdout);
    }
    return held;
}
}  // namespace

namespace rac1 {
// orig: (host) testing: the vsyncs passed so far (the game's IOP advances one 800-sample step at each: a net game's
// machines need the same count in each game frame, docs/multi-hero-n.md 14.18)
uint64_t host_vsyncs() { return g_vsyncs; }
}  // namespace rac1

// (the restart, rac1::platform::relaunch_self: main's arguments, and the loop's ask for it)
static int g_argc = 0;
static char** g_argv = nullptr;
static bool g_restart_after_exit = false;

// The driver stopped the graphics card: nothing more can be drawn. The player is told instead of being left with a frozen picture
// (not headless: a test's run goes on), and the next start asks whether to use safe mode.
static bool g_lost_ends = false;
static void device_lost(const char* where) {
    if (g_lost_ends) rac::crash::device_lost(where);
}

#if defined(__WIIU__)
#if defined(__WIIU__)
#define RAC1_WIIU_TRACE(s) std::fprintf(stderr, "[wiiu-trace] %s (%u MB in use)\n", s, rac1::host_mem_mb())  // (the Wii U's bring-up: where the start stops)
#else
#define RAC1_WIIU_TRACE(s) ((void)0)
#endif
#endif
int main(int argc, char** argv) {
#if defined(__WIIU__)
    RAC1_WIIU_TRACE("main");
#endif
    // (a crash: a report in a file and a message, no frozen fullscreen window: host_window.h)
    bool played = !g_test_switches || g_debug_tools;  // (a player's window: not a test's run, nor a command's below)
    for (int i = 1; i < argc; ++i) played = played && !rac1::save_cli::is_command(argv[i]) && std::strcmp(argv[i], "--setup") != 0 && std::strcmp(argv[i], "-s") != 0;
    if (rac1::host_crash_start(played && std::getenv("RAC1_HEADLESS") == nullptr && std::getenv("RAC1_FRAMES") == nullptr)) return 0;
    g_argc = argc;  // (the restart: the game started again with these)
    g_argv = argv;
    // (Windows: the console's QuickEdit off - a click in the console window froze the game - and the timer at 1 ms;
    // put back at the exit: platform.h)
    rac1::platform::process_begin();
    hi::set_game(hi::rac1_controls());
    std::atexit(rac1::platform::process_end);
    for (int i = 1; i < argc; ++i) {
        // the save converter (save_cli.h): run without the game, its status the process's
        if (rac1::save_cli::is_command(argv[i])) {
            rac1::save_cli::Context context;
            context.disc_dir = [] { return std::filesystem::path(rac1::io::asset_root()) / "disc"; };
            return rac1::save_cli::run(std::vector<std::string>(argv + 1, argv + argc), std::cout, std::cerr, context);
        }
        if (std::string(argv[i]) == "--setup" || std::string(argv[i]) == "-s") {
            return rac1::setup::run_setup(argc, argv);
        }
    }
    // (started from another folder, as a double-click on the program does: its files are found all the same)
    const bool quiet_start = std::getenv("RAC1_HEADLESS") != nullptr || std::getenv("RAC1_FRAMES") != nullptr;
    if (played && !quiet_start) rac1::start_in_game_folder();
    rac1::ps2fpu::enter_ee_rounding();  // the EE's float rounding (toward zero) for everything the ports run
#if defined(__WIIU__)
    RAC1_WIIU_TRACE("rounding");
#endif
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    int level = std::getenv("RAC1_LEVEL") != nullptr ? std::atoi(std::getenv("RAC1_LEVEL")) : 0;  // testing: the level to start on
    bool level_asked = std::getenv("RAC1_LEVEL") != nullptr || std::getenv("RAC1_GOTO") != nullptr || std::getenv("RAC1_ARRIVE") != nullptr;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (!g_test_switches) {  // (a level chosen at start is a debug tool)
            if (a.rfind("--level", 0) == 0) std::fprintf(stderr, "[orig] %s ignored: it needs --debug-tools\n", a.c_str());
            continue;
        }
        if (a.rfind("--level=", 0) == 0) level = std::atoi(a.c_str() + 8);
        else if (a == "--level" && i + 1 < argc) level = std::atoi(argv[++i]);
        else continue;
        level_asked = true;
    }
    if (level < 0 || level >= 19) {
        std::fprintf(stderr, "rac1-native: level %d has no host assets yet\n", level);
        return 1;
    }
    // the mods (mods.h): looked for before the disc's first read, their disc files in front of the disc's; none in a headless run
    // unless RAC1_MODS=1 (the tests and the reference checks are vanilla)
    rac1::mods_start(std::getenv("RAC1_HEADLESS") != nullptr);
    std::string disc_why;
    const bool have_disc = disc_ready(disc_why);
#if defined(__WIIU__)
    RAC1_WIIU_TRACE(have_disc ? "disc found" : disc_why.c_str());
#endif
    if (!have_disc || !std::filesystem::exists(disc_boot_elf_path()) || !disc_has_level(level)) {
        return rac1::start_failed((have_disc ? "the game's data is missing (" + rac1::io::asset_root() + "/)." : disc_why) +
#ifdef _WIN32
                                      "\nRun setup.cmd in the game's folder again, with your disc image, then start the game with play.cmd.",
#else
                                      "\nRun the setup again from the repository's root, with your disc image:\n"
                                      "  ./setup.sh --iso <path-to-your-iso>\nand start the game from the repository's root.",
#endif
                                  quiet_start);
    }
#if defined(__WIIU__)
    // RAC1_NO_GRAPHICS=1: the game's update alone, no window, no GL / Vulkan context and nothing prepared or drawn, the
    // renderers' switches at the faithful path (the game's state is then that of RAC1_MRP=0 RAC1_WORLD_FAITHFUL=1); a
    // headless run. For machines with no renderer yet (the Wii U port, ports/wiiu) and to check such a build on the PC
    // (RAC1_RAMHASH against that run). The GS's stores of a drawn picture (the pause menu's, a Vendor's) and the movies'
    // reads of the GS memory have no picture to read: their frames differ there.
    const bool no_graphics = std::getenv("RAC1_NO_GRAPHICS") != nullptr && std::atoi(std::getenv("RAC1_NO_GRAPHICS")) != 0;
    rac1::g_draw_last_step_only = std::getenv("RAC1_DRAW_LAST_STEP") != nullptr && std::atoi(std::getenv("RAC1_DRAW_LAST_STEP")) != 0;  // (game_skips.h)
    rac1::g_skip_shadows = std::getenv("RAC1_SKIP_SHADOWS") != nullptr && std::atoi(std::getenv("RAC1_SKIP_SHADOWS")) != 0;
    rac1::g_skip_draw_lists = std::getenv("RAC1_SKIP_DRAW_LISTS") != nullptr && std::atoi(std::getenv("RAC1_SKIP_DRAW_LISTS")) != 0;
    // RAC1_NO_GRAPHICS=2: also the work only the GS / VU1 path reads skipped, as the MRP skips it when it draws (ADR 0010
    // step 3: the VU0 skinning, the sub-mesh colour fill, the texture slots; RAC1_MRP_SKIP / _PARTS apply): a renderer that
    // takes the mobys from the MRP scene state, as the Wii U's will (its game state is then that of a run with the MRP)
    const bool no_graphics_skip = no_graphics && std::atoi(std::getenv("RAC1_NO_GRAPHICS")) == 2;
    const bool headless = no_graphics || std::getenv("RAC1_HEADLESS") != nullptr;
#else
    const bool headless = std::getenv("RAC1_HEADLESS") != nullptr;
#endif
    // the edit mode (edit_mode.h): --edit [port], the engine's editor's view; off, nothing of it runs
    int edit_port = 0;
    const bool edit = rac1::edit_mode::wanted(argc, argv, edit_port);
    if (edit && !rac1::edit_mode::start(edit_port)) return 1;
#if !defined(__WIIU__)
    // (how the player's last run ended, and this one noted from here: the question below. Not the editor's, which ends its game as it likes)
    const rac::crash::LastRun last_run = played && !quiet_start && !edit ? rac::crash::last_run() : rac::crash::LastRun::kClosed;
#endif
    rac::crash::set(rac::crash::Field::kDisc, disc_boot_elf().c_str());
    // the game's own start (the boot module): by default in a window when no level is
    // asked for; RAC1_BOOT=0 / 1 decides
    bool boot = !headless && !level_asked;
#ifdef RAC1_DEVTOOLS
    if (boot && g_debug_tools) boot = rac1::devtools::dev_boot_wanted();  // (the debug menu's choice)
#endif
    if (const char* b = std::getenv("RAC1_BOOT")) boot = std::atoi(b) != 0;
    if (boot) level = 0;  // (New Game's level; the boot module runs on its own image, see front_end.h)
    if (std::getenv("RAC1_NO_MOVIES") != nullptr) movie_hw_enable(false);
    // testing: RAC1_CLOCK=<unix seconds>: the console's clock (sceCdReadClock) fixed, so that runs through a
    // level change (RAC1_GOTO, the level exit) are deterministic (it is read from the host's wall clock otherwise)
    // (a headless run uses a fixed clock (1700000000) unless RAC1_CLOCK is given)
    if (headless) g_host_clock_fixed = 1700000000;
    // a headless run ignores the player's Advanced settings (~/.config/rac1-native/advanced_options.txt, save<N>.pc): tests are
    // deterministic, the enhancements off; RAC1_ADVANCED=1 keeps them (testing an enhancement)
    if (headless && std::getenv("RAC1_ADVANCED") == nullptr) rac1::g_advanced_disabled = true;
    if (headless && std::getenv("RAC1_DUALSENSE_OUT") != nullptr) rac1::vibration_set_dualsense(true);  // (testing: a DualSense taken as connected)
    std::printf("[orig] rac1-native %s\n", rac1::update_check::version_text().c_str());
    // the update check (Updates > Update Check): started when the main menu opens on the title screen (or on demand
    // via Check Now), never in a headless run; what it finds is shown as the update notice
    rac1::update_check::start(headless);
    rac1::progress::start(headless);  // (the launcher's progress.json: host/progress.h)
#if defined(__WIIU__)
    rac1::skins::read_aside();
#endif
    if (const char* ck = std::getenv("RAC1_CLOCK")) g_host_clock_fixed = static_cast<std::time_t>(std::strtoll(ck, nullptr, 0));
    const uint64_t max_frames = std::getenv("RAC1_FRAMES") ? std::strtoull(std::getenv("RAC1_FRAMES"), nullptr, 10) : (headless && !edit ? 300 : 0);  // (an edit session ends when the editor says)

    // EE memory with the base ELF image; the level overlay's image (what the base ELF's loader
    // reads from the disc).
#if defined(__WIIU__)
    RAC1_WIIU_TRACE("init_memory");
#endif
    init_memory();
#if defined(__WIIU__)
    // (rac-engine v0.1.29's Wii U backend took the memory above, 64 MB and its slack, for a custom level's session: no file kept in memory
    // from then on, every level's sounds read from the card at their first use. The switch put back; nothing to do from the next engine on)
    rac1::platform::memory_discard(nullptr, 0, 0);
#endif
    rac1::session_start_tests();  // (testing: RAC1_SESSION_MEM, RAC1_SESSION_HEAP_TEST: game/enhance/session.h)
    rac1::mod_code_start();    // (the mods' plugins loaded: their errors in Options > Mods; none without a mod with code on)
    rac1::region_core_load();  // (another build's core, the PAL disc 2.00's: at the NTSC-U addresses the ports read; game/ovl/region_core.h)
#if defined(__WIIU__)
    RAC1_WIIU_TRACE("memory");
#endif
    g_ee_null_is_ram = true;
    g_view_from_game = true;
    g_legacy_host_writes = false;

#if defined(__WIIU__)
    if (!no_graphics && !glfwInit()) { std::fprintf(stderr, "rac1-native: GLFW init failed\n"); return 1; }
    if (no_graphics) {  // (the frame profiler with no GPU to time: its timestamps' pool none, its stages the CPU's alone)
        static const rac1::prof::GpuApi k_no_gpu = {
            "none", [](int, int) { return false; }, [](int) {}, [](int, int) {}, [](int, int, uint64_t*) { return false; },
            nullptr, [](rac1::prof::Resources*) {}, [](std::vector<rac1::prof::GlOwnerRow>*) {}};
        rac1::prof::set_gpu_api(&k_no_gpu);
    }
#else
    if (!glfwInit()) return rac1::start_failed("GLFW init failed", quiet_start);
    if (!quiet_start || std::getenv("RAC1_SAFE_MODE") != nullptr) {
        // the last run crashed: started normally or in safe mode, as the player answers (the engine's docs/crash-reports.md, "The next start")
#if defined(__APPLE__)
        constexpr const char* kSafeRenderer = "Metal";
#else
        constexpr const char* kSafeRenderer = "OpenGL";
#endif
        const rac::safe_start::Answer how = rac::safe_start::start("Ratchet & Clank", kSafeRenderer, last_run, load_controller_db);
        if (how == rac::safe_start::Answer::kLeft) {  // (the question closed: no game)
            glfwTerminate();
            rac1::platform::process_end();
            std::_Exit(0);
        }
        if (how == rac::safe_start::Answer::kSafe) rac1::graphics_set_safe_mode();
    }
#endif
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    if (headless) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    // Options > Graphics: the window, the view, the level of detail as the player left them (not read in a
    // headless run: g_advanced_disabled); the testing switches below override them
    rac1::graphics_load();
    if (std::getenv("RAC1_RELAUNCHED") != nullptr) {  // (set by the restart below: the log says so, the marker is not passed on)
        std::printf("[restart] the game was started again by its restart\n");
        rac1::platform::unset_environment("RAC1_RELAUNCHED");
    }
    rac1::graphics_set_gpu_lister([]() {  // (Options > Display > GPU: the Vulkan devices, listed once when the row first asks)
        std::vector<rac1::GraphicsGpu> out;
        for (const rac1::vk::GpuInfo& g : rac1::vk::list_gpus()) out.push_back({g.name, g.uuid});
        return out;
    });
    if (!headless) {  // Options > Graphics's Monitor row: the host's monitors, for the row and for the window to go on
        std::vector<std::string> names;
        int n = 0;
        if (GLFWmonitor** all = glfwGetMonitors(&n); all != nullptr) {
            for (int i = 0; i < n; ++i) names.emplace_back(glfwGetMonitorName(all[i]) != nullptr ? glfwGetMonitorName(all[i]) : "?");
            // (two monitors of the same name - "Generic PnP Monitor" twice - told apart by their place on the desktop, which
            // stays from one start to the next where GLFW's order may not: the name kept in the preferences, GitHub issue #111)
            const std::vector<std::string> plain = names;
            for (int i = 0; i < n; ++i) {
                if (std::count(plain.begin(), plain.end(), plain[static_cast<size_t>(i)]) < 2) continue;
                int mx = 0, my = 0;
                glfwGetMonitorPos(all[i], &mx, &my);
                names[static_cast<size_t>(i)] += " (at " + std::to_string(mx) + "," + std::to_string(my) + ")";
            }
        }
        rac1::graphics_set_monitors(std::move(names));
    }
    int win_w0 = 960, win_h0 = 720;  // testing: RAC1_WINDOW=WxH, RAC1_VIEW_MODE=0|1|2 (render_toggles.h)
    if (!headless) {
        win_w0 = rac1::graphics_display().window_w;
        win_h0 = rac1::graphics_display().window_h;
    }
    if (const char* ws = std::getenv("RAC1_WINDOW")) std::sscanf(ws, "%dx%d", &win_w0, &win_h0);
    if (const char* rs = std::getenv("RAC1_RENDER_SCALE")) rac1::graphics_set_render_scale_percent(std::atoi(rs));  // testing: the 3D's render scale, percent
    if (const char* vm = std::getenv("RAC1_VIEW_MODE")) g_view_mode = std::atoi(vm);
    // testing: RAC1_HUD=4:3|16:9|21:9|32:9|fit, the HUD's width (Options > Graphics > HUD)
    if (const char* hv = std::getenv("RAC1_HUD")) {
        const std::string h = hv;
        g_hud_aspect = h == "16:9" ? 16.0f / 9.0f : h == "21:9" ? 64.0f / 27.0f : h == "32:9" ? 32.0f / 9.0f : h == "fit" ? 1.0e6f : 0.0f;
    }
    // testing: RAC1_FULLSCREEN=1 a fullscreen window on the primary monitor at its own mode (as the debug menu's
    // Fullscreen does); RAC1_VSYNC=0|1 and RAC1_FPS_CAP=n (0 unlimited) override the debug menu's display settings
    GLFWmonitor* fs_monitor = nullptr;
    const char* fs_env = std::getenv("RAC1_FULLSCREEN");
    if (!headless && (fs_env != nullptr ? std::atoi(fs_env) != 0 : rac1::graphics_display().fullscreen)) {
        fs_monitor = host_fullscreen_monitor();
        if (const GLFWvidmode* mode = fs_monitor != nullptr ? glfwGetVideoMode(fs_monitor) : nullptr) {
            win_w0 = mode->width;
            win_h0 = mode->height;
            glfwWindowHint(GLFW_REFRESH_RATE, mode->refreshRate);
            std::printf("[orig] RAC1_FULLSCREEN: %d x %d at %d Hz\n", mode->width, mode->height, mode->refreshRate);
        }
    }
    const int env_vsync = std::getenv("RAC1_VSYNC") != nullptr ? std::atoi(std::getenv("RAC1_VSYNC")) : -1;
    const int env_fps_cap = std::getenv("RAC1_FPS_CAP") != nullptr ? std::atoi(std::getenv("RAC1_FPS_CAP")) : -1;
    GLFWwindow* window = nullptr;
    // Options > Graphics > Renderer (RAC1_RENDERER=vulkan): the Vulkan renderer (docs/vulkan.md), read once, here; OpenGL when
    // Vulkan cannot start (no driver, no Vulkan 1.3, no device with what it needs, the build without its shaders) and in safe
    // mode (above). The reason in the log's
    // "[renderer]" line (the launcher shows it) and in the Renderer row
    // (the row never chosen, `renderer auto`, the default: Vulkan in a window, OpenGL headless - the tests' renderer;
    // RAC1_RENDERER=auto: the same path headless too)
    const bool vk_auto = rac1::graphics_display().vulkan_auto;
#if defined(__WIIU__)
    bool want_vk = !no_graphics && (rac1::graphics_display().vulkan || (vk_auto && !headless));
#else
    const bool want_vk = rac1::graphics_display().vulkan || (vk_auto && !headless);
#endif
    rac1::RendererWhy renderer_why = rac1::RendererWhy::kNone;
    std::string renderer_text;
#if defined(RAC1_HAVE_D3D12)
    // Options > Display > Renderer: DirectX 12, or RAC1_RENDERER=d3d12 (Windows): the Vulkan renderer's code on Direct3D 12 (the engine's docs/d3d12.md); Vulkan when it cannot start
    rac1::register_d3d12_shaders();  // (always: the Renderer row offers DirectX 12 only when the build has its shaders)
    const bool want_d3d12 = rac1::graphics_d3d12_chosen();
#endif
    if (want_vk) {
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        window = glfwCreateWindow(win_w0, win_h0, "Ratchet & Clank - original runtime", fs_monitor, nullptr);
        const bool vsync0 = !headless && (env_vsync >= 0 ? env_vsync != 0 : rac1::graphics_display().vsync);
        rac1::vk::set_gpu_choice(rac1::graphics_gpu_name(), rac1::graphics_gpu_uuid());  // (Options > Display > GPU; RAC1_GPU in vk::init)
        bool started = false;
#if defined(RAC1_HAVE_D3D12)
        if (want_d3d12 && window != nullptr) {
            rac1::vk::select_backend(rac1::vk::Backend::kD3D12);
            started = rac1::vk::init(window, vsync0, headless);
            if (started) {
                std::printf("[renderer] Direct3D 12\n");
            } else {
                std::fprintf(stderr, "[renderer] Vulkan instead of Direct3D 12: %s\n", rac1::vk::init_failure_text().c_str());
                rac1::vk::shutdown();
                rac1::vk::select_backend(rac1::vk::Backend::kVulkan);
            }
        }
#endif
        // (a build without the Vulkan shaders: init_no_shaders notes init's failure, kNoShaders)
        if (window != nullptr && (started || (rac1::vk::shaders::kAvailable ? rac1::vk::init(window, vsync0, headless)
                                                                             : rac1::vk::init_no_shaders()))) {
            if (!headless && fs_monitor == nullptr) host_window_on_monitor(window, rac1::graphics_display().monitor);
            g_lost_ends = !headless;
            rac1::vk::set_device_lost_hook(device_lost);
            if (vk_auto) std::printf("[renderer] auto: Vulkan (Options > Display > Renderer to choose)\n");
        } else {
#if defined(__APPLE__)
            std::fprintf(stderr, "rac1-native: Metal could not start\n");  // (no OpenGL 4.6 on macOS)
            return 1;
#endif
            // (vk::InitFailure's kinds are RendererWhy's 1..6, in its order)
            static_assert(static_cast<int>(rac1::vk::InitFailure::kNoShaders) == static_cast<int>(rac1::RendererWhy::kNoShaders) &&
                          static_cast<int>(rac1::vk::InitFailure::kOther) == static_cast<int>(rac1::RendererWhy::kOther), "RendererWhy follows vk::InitFailure");
            renderer_why = window == nullptr ? rac1::RendererWhy::kOther : static_cast<rac1::RendererWhy>(static_cast<int>(rac1::vk::init_failure()));
            renderer_text = window == nullptr ? std::string("no window for Vulkan") : rac1::vk::init_failure_text();
            if (renderer_why == rac1::RendererWhy::kNone) renderer_why = rac1::RendererWhy::kOther;
            if (window != nullptr) glfwDestroyWindow(window);
            window = nullptr;
            glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
        }
    }
    if (renderer_why != rac1::RendererWhy::kNone)
        std::fprintf(stderr, "[renderer] OpenGL instead of Vulkan: %s\n", renderer_text.empty() ? "Vulkan could not start" : renderer_text.c_str());
#if !defined(__APPLE__)
    if (rac1::graphics_safe_mode()) {
        renderer_why = rac1::RendererWhy::kSafeMode;
        std::printf("[renderer] OpenGL: safe mode, for this start\n");
    }
#endif
    rac1::graphics_set_renderer_running(window != nullptr, renderer_why);
    if (window != nullptr) rac1::graphics_set_gpu_running(rac1::vk::device_name(), true);  // (OpenGL: below, once its context is up)
    if (window != nullptr) {  // (the crash report's)
        rac::crash::set(rac::crash::Field::kGpu, rac1::vk::device_name().c_str());
#if defined(__APPLE__)
        rac::crash::set(rac::crash::Field::kRenderer, "Metal");
#else
        const bool d3d12 = rac1::vk::backend() == rac1::vk::Backend::kD3D12;
        rac::crash::set(rac::crash::Field::kRenderer, d3d12 ? "Direct3D 12" : "Vulkan");
        if (!d3d12) rac::crash::set_vulkan_device(rac1::vk::physical_device());
#endif
    }
#if defined(__WIIU__)
    const bool gl_host = !no_graphics && window == nullptr;  // (the OpenGL renderer: the default)
#else
    const bool gl_host = window == nullptr;  // (the OpenGL renderer: the default)
#endif
    if (gl_host) {
        window = glfwCreateWindow(win_w0, win_h0, "Ratchet & Clank - original runtime", fs_monitor, nullptr);
        if (window == nullptr) return rac1::start_failed("no OpenGL 4.6 window: the graphics card or its driver does not have it. An update of the driver may help.", quiet_start);
        glfwMakeContextCurrent(window);
        if (!headless && fs_monitor == nullptr) host_window_on_monitor(window, rac1::graphics_display().monitor);
    }
    glfwSetWindowCloseCallback(window, [](GLFWwindow*) { rac::crash::closing(); });  // (Alt+F4, the window's X: an end asked for, said at once)
    if (!headless) rac1::host_window_created(window);  // (not always on top: host_window.h)
    if (!headless) rac1::host_gpu_watch_start();  // (the GPU held by the system, in the log: host_gpu_watch.h)
    if (!headless) host_input_init(window);  // the controls: the controller database, the bindings
    // the Controls page's host side; its changes saved in a window, headless only to an explicit RAC1_CONTROLS_FILE
#if defined(__WIIU__)
    g_controls_save = !rac1::g_advanced_disabled || std::getenv("RAC1_CONTROLS_FILE") != nullptr;
#else
    g_controls_save = !headless || std::getenv("RAC1_CONTROLS_FILE") != nullptr;
#endif
    if (headless && g_controls_save) g_bindings = hi::load_or_create(hi::controls_path());
    hi::player_bindings_start(&g_bindings, g_controls_save);
    rac1::controls_set_host(&g_host_controls);
    rac1::g_controls_player_hook = controls_player_hook;
    if (gl_host) {
        if (headless) glfwSwapInterval(0);
        else host_apply_swap_interval(env_vsync >= 0 ? env_vsync != 0 : rac1::graphics_display().vsync, env_vsync >= 0 ? "start (RAC1_VSYNC)" : "start");
        if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress))) return rac1::start_failed("GL load failed", quiet_start);
        if (!ShaderManager::get().init()) return rac1::start_failed("shaders failed", quiet_start);
        rac::packs::use_gl_memory();
        rac1::gl_draws_init();  // (the driver in the log; the multi-draws' single-draw path, issue #113)
        if (const GLubyte* gl_name = glGetString(GL_RENDERER); gl_name != nullptr) {
            rac1::graphics_set_gpu_running(reinterpret_cast<const char*>(gl_name), false);
            rac::crash::set(rac::crash::Field::kGpu, reinterpret_cast<const char*>(gl_name));
        }
        rac::crash::set(rac::crash::Field::kRenderer, "OpenGL");
        if (const GLubyte* v = glGetString(GL_VERSION); v != nullptr) rac::crash::set(rac::crash::Field::kDriver, reinterpret_cast<const char*>(v));
    }
    sample_prof_start();  // (testing: RAC1_SAMPLE_PROF=<file>, see sample_prof.h)
#if defined(__WIIU__)
    g_use_gpu_rendering = !no_graphics;
#else
    g_use_gpu_rendering = true;
#endif
    particles_vu1_register();
    moby_vu0_register();  // the ported VU0 / VU1 programs, run when the game uploads their code
    moby_vu1_register();
    world_light_vu0_register();  // the world's static lighting VU0 set
    if (const char* wf = std::getenv("RAC1_WORLD_FAITHFUL"); wf != nullptr && std::atoi(wf) != 0) g_world_faithful = true;
#if defined(__WIIU__)
    if (no_graphics) g_world_faithful = true;
#endif
    // the whole Modern Rendering Pipeline, the default: the MRP mobys, world and sky with every
    // mip ("full texture"). RAC1_MRP=0 the faithful path (the reference); RAC1_WORLD_MRP / RAC1_MOBY_MRP, when set, decide for their part
    // (e.g. RAC1_MOBY_MRP=0: the MRP world and sky with the faithful mobys); RAC1_WORLD_FAITHFUL=1 / RAC1_MOBY_VU1 / RAC1_MOBY_GPU, when
    // set, turn their part's MRP off unless its own switch says otherwise
    const char* mrp_env = std::getenv("RAC1_MRP");
#if defined(__WIIU__)
    const bool mrp_all = !no_graphics && (mrp_env == nullptr || std::atoi(mrp_env) != 0);
#else
    const bool mrp_all = mrp_env == nullptr || std::atoi(mrp_env) != 0;
#endif
    auto mrp_part = [mrp_all](const char* name, bool other_chosen) {
        const char* v = std::getenv(name);
        return v != nullptr ? std::atoi(v) != 0 : (mrp_all && !other_chosen);
    };
    g_mrp_world_mip = 1;  // "full texture" by default (RAC1_MRPW_MIP / RAC1_MRP_MIP=faithful: the GS's mip)
    g_mrp_moby_mip = 1;
    if (mrp_part("RAC1_WORLD_MRP", g_world_faithful)) {  // the MRP world and sky
        g_world_mrp = true;
        if (const char* p = std::getenv("RAC1_MRPW_PROJ")) g_mrp_world_projection = std::string(p) == "vu" ? 1 : 0;
        if (const char* p = std::getenv("RAC1_MRPW_MIP")) g_mrp_world_mip = std::string(p) == "faithful" ? 0 : 1;
        if (const char* p = std::getenv("RAC1_MRPW_FOG")) g_mrp_world_fog = std::atoi(p) != 0 ? 1 : 0;
    }
    // (Vulkan draws no legacy host renderer: without the MRP world, the world of the frame's VU1 chain through the GS replica)
    if (rac1::vk::is_active() && !g_world_mrp) g_world_faithful = true;
    rac1::graphics_mips_apply();  // Options > Graphics > Texture Detail, over the defaults above (the variables win)
    if (const char* l = std::getenv("RAC1_MRP_LOD")) g_mrp_lod = std::clamp(std::atoi(l), 0, 100);  // the LOD slider
    if (const char* l = std::getenv("RAC1_MRP_WIDEN")) g_mrp_lod_widen_off = std::atoi(l) == 0;  // (testing: the widened culling off)
    if (const char* l = std::getenv("RAC1_WIDE_FILL")) g_mrp_wide_fill = std::atoi(l) != 0;  // (fill the widescreen sides, default on)
    world_vu1_register();  // the world's tfrag / tie / shrub programs
    if (gl_host) moby_gpu_init();
    mrp_scene_install();  // the MRP scene state's observers
    mrp_shadows_install();  // the MRP's drop shadows: the shadow pass's observer
    if (const char* g = std::getenv("RAC1_MOBY_GPU")) {
        if (std::atoi(g) != 0) {
            g_moby_renderer = MobyRenderer::kGpu;
            g_moby_vu1_pass = true;
        } else {
            g_moby_renderer = MobyRenderer::kFaithful;
            g_moby_vu1_pass = true;
        }
    } else if (mrp_part("RAC1_MOBY_MRP", std::getenv("RAC1_MOBY_VU1") != nullptr)) {  // the Modern Rendering Pipeline
        g_moby_renderer = MobyRenderer::kMrp;
        g_moby_vu1_pass = true;  // (the pass makes the scene state: mrp_scene.h)
        if (const char* p = std::getenv("RAC1_MRP_PROJ")) g_mrp_moby_projection = std::string(p) == "vu" ? 1 : 0;
        if (const char* p = std::getenv("RAC1_MRP_MIP")) g_mrp_moby_mip = std::string(p) == "faithful" ? 0 : 1;
        if (const char* p = std::getenv("RAC1_MRP_FOG")) g_mrp_moby_fog = std::atoi(p) != 0 ? 1 : 0;
    } else if (const char* m = std::getenv("RAC1_MOBY_VU1")) {
        if (std::atoi(m) == 0) {
            g_moby_renderer = MobyRenderer::kGlb;
            g_moby_vu1_pass = false;
        } else {
            g_moby_renderer = MobyRenderer::kFaithful;
            g_moby_vu1_pass = true;
        }
    }

    check_mrp_assets(g_moby_renderer == MobyRenderer::kMrp, g_world_mrp);
#if defined(__WIIU__)
    // (testing) RAC1_MRP_ASSET_CHECK=<level>: that level's MRP asset files read by the format readers (no GPU: also with
    // RAC1_NO_GRAPHICS=1, and on the Wii U), one hashed line per file: the same on either byte order (mrp_asset_check.h)
    if (const char* lv = std::getenv("RAC1_MRP_ASSET_CHECK")) {
        const char* mr = std::getenv("RAC1_MRP_DIR");  // (the renderers' asset_root)
        const char* wr = std::getenv("RAC1_MRPW_DIR");
        mrp::asset_check(std::atoi(lv), mr != nullptr ? mr : "assets/generated/mrp/moby", wr != nullptr ? wr : "assets/generated/mrp/world");
    }
#endif
    // the legacy host renderers' copy of a level, built only while one of them is in use (level_loader.h)
    g_legacy_level_needed = [] { return (!g_world_mrp && !g_world_faithful) || !g_moby_vu1_pass || g_moby_renderer == MobyRenderer::kGlb || g_title_scene_host; };
    static const bool s_moby_diff = std::getenv("RAC1_MOBY_DIFF") != nullptr;
    // the MRP's skipping of the GS / VU1 path's work: RAC1_MRP_SKIP=1 (default with the MRP) / 0 (off) / verify
    // (on, but the skinning also runs, to compare what it returns with the skip's next record); off with the MRP's debug checks
    {
        const char* ms = std::getenv("RAC1_MRP_SKIP");
        s_mrp_skip_mode = ms == nullptr ? 1 : std::string(ms) == "verify" ? 2 : std::atoi(ms) != 0 ? 1 : 0;
        if (const char* pp = std::getenv("RAC1_MRP_SKIP_PARTS")) g_moby_mrp_skip_parts = static_cast<unsigned>(std::strtoul(pp, nullptr, 16));
        // the loading screen's flight between the planets: its ship and planets are the MRP's (the flight/ assets), so the skip
        // holds there too - the VU0 skinning was nearly all of the flight's frame (RAC1_MRP_SKIP_FLIGHT=0: skinned, as before)
        if (const char* mf = std::getenv("RAC1_MRP_SKIP_FLIGHT")) s_mrp_skip_flight = std::atoi(mf) != 0;
        s_mrp_skip_parts = g_moby_mrp_skip_parts;
        if (std::getenv("RAC1_MRP_DIFF") || std::getenv("RAC1_MRP_CHECK") || std::getenv("RAC1_MRP_SCENE_CHECK") || s_moby_diff) s_mrp_skip_mode = 0;
#if defined(__WIIU__)
        // the MRP-only moby pass (moby_pass.h): RAC1_MOBY_PASS_MRP=1 (a Wii U default) / 0 (off, the default) / verify (the chain written
        // too, the parts given compared with the decoded ones)
        const char* mp = std::getenv("RAC1_MOBY_PASS_MRP");
        s_moby_pass_mrp_mode = mp == nullptr ? 0 : std::string(mp) == "verify" ? 2 : std::atoi(mp) != 0 ? 1 : 0;
#endif
    }
    vu1::g_start_hook = [](vu1::Vu1& vu, uint32_t start, uint64_t hash, vu1::ProgramFn fn, const std::function<void(uint32_t)>& kick) -> bool {
#if defined(__WIIU__)
        if (mrp_chain_start_taken(&vu)) return true;  // (the chain reader made what it draws: ports/wiiu/game/wiiu_fx_direct.h)
#endif
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
        if (mrp_chain_program_unneeded()) return true;
#endif
        // the debug menu's layers on the VU emulation path (the MRP has its own): a hidden layer's program runs, its VU
        // state left as the game's, but kicks nothing to the GS replica
        if (!vu1_layer_shown(hash)) {
            fn(vu.st, start, [](uint32_t) {});
            return true;
        }
        // (testing: RAC1_WORLD_MRP_CHECK / _DIFF run the faithful world as well: its programs' starts and kicks reported,
        // their GS primitives marked with the GS's moby flag, the mobys being the MRP's)
        if (hash != 0x1585563a86921802ull && mrp_world_testing() && mrp_world_program_start(hash, start)) {
            rac1::gs::Gs& gs = rac1::gs::gs_global();
            gs.set_moby_kick(true);
            fn(vu.st, start, [&vu, &kick](uint32_t addr) {
                const uint32_t qwc = vu1::gif_packet_qwc(vu.st, addr);
                std::vector<uint8_t> buf(static_cast<size_t>(qwc) * 16);
                for (uint32_t q = 0; q < qwc; ++q) std::memcpy(&buf[q * 16], &vu.st.mem[((addr + q) & 0x3ff) << 4], 16);
                mrp_world_program_kick(buf.data(), qwc);
                kick(addr);
            });
            gs.set_moby_kick(false);
            return true;
        }
        if (mrp_fx_vu1_check(&vu, start, hash, fn, kick)) return true;  // (testing: RAC1_MRP_FX_KICKCHECK)
        if (hash != 0x1585563a86921802ull) return false;
        if (mrp_scene_check_enabled()) mrp_scene_check_start(vu.st, start);  // (RAC1_MRP_SCENE_CHECK: the MRP scene state against what VU1 got)
        // the MRP draws the frame's mobys from the scene state: the VU1 moby programs are not run
        // (with RAC1_MRP_DIFF they are, for the faithful image the MRP's is compared with)
        static const bool s_mrp_diff = std::getenv("RAC1_MRP_DIFF") != nullptr;
        rac1::gs::Gs& gs = rac1::gs::gs_global();
        if (mrp_moby_active() && !s_mrp_diff && (start == 0x008 || start == 0x00a || start == 0x00c || start == 0x00e)) {
            // the MRP's reader in the Vendor's moby ranges (mrp_chain_reading_moby_state): the programs run for the GS registers their
            // kicks set (the reader drops their primitives), as the GS path ran them before the reader
            if (mrp_chain_reading_moby_state()) {
                fn(vu.st, start, kick);
                return true;
            }
#if defined(__WIIU__)
            if (!boot_active() || boot_in_title()) return true;
#else
            if (!boot_active()) return true;
#endif
            // the boot's title: the programs run for the GS state their kicks leave (the boot module's logo after the mobys
            // draws on it), their primitives flagged as the mobys' (the replica does not draw them: the MRP does)
            gs.set_moby_kick(true);
            fn(vu.st, start, [&kick](uint32_t addr) { kick(addr); });
            gs.set_moby_kick(false);
            return true;
        }
        if (s_moby_diff) {
            if (start != 0x008 && start != 0x00a && start != 0x00c && start != 0x00e) return false;
            moby_gpu_begin_submesh(vu.st, start);
            gs.set_moby_kick(true);
            fn(vu.st, start, [&vu, &kick, start](uint32_t addr) {
                moby_gpu_process_kick(vu.st, start, addr);
                kick(addr);
            });
            gs.set_moby_kick(false);
            moby_gpu_end_submesh();
            return true;
        }
        if (g_moby_renderer == MobyRenderer::kGpu) {
            if (start != 0x008 && start != 0x00a && start != 0x00c && start != 0x00e) return false;
            const auto t0 = std::chrono::steady_clock::now();
            moby_gpu_begin_submesh(vu.st, start);
            fn(vu.st, start, [&vu, start](uint32_t addr) {
                moby_gpu_process_kick(vu.st, start, addr);
            });
            moby_gpu_end_submesh();
            g_prof_vu_moby_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            return true;
        }
        if (start == 0x008 || start == 0x00a || start == 0x00c || start == 0x00e) {
            static const bool s_moby_bench = std::getenv("RAC1_MOBY_BENCH") != nullptr;
            if (s_moby_bench) {
                static auto s_last_report = std::chrono::steady_clock::now();
                static double s_vu1_ms = 0;
                static int s_vu1_submeshes = 0;
                auto t0 = std::chrono::steady_clock::now();
                gs.set_moby_kick(true);
                fn(vu.st, start, kick);
                gs.set_moby_kick(false);
                s_vu1_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                ++s_vu1_submeshes;
                if (std::chrono::duration<double>(std::chrono::steady_clock::now() - s_last_report).count() >= 1.0) {
                    std::printf("[moby_bench] Faithful CPU moby pass: %.2f ms / sec (%d submeshes)\n", s_vu1_ms, s_vu1_submeshes);
                    s_vu1_ms = 0;
                    s_vu1_submeshes = 0;
                    s_last_report = std::chrono::steady_clock::now();
                }
            } else {
                const auto t0 = std::chrono::steady_clock::now();
                if (s_mrp_diff && mrp_moby_active()) mrp_moby_diff_program(gs.primitives().size());  // (the MRP's diff: this start's GS triangles)
                gs.set_moby_kick(true);
                fn(vu.st, start, kick);
                gs.set_moby_kick(false);
                if (s_mrp_diff && mrp_moby_active()) mrp_moby_diff_program(gs.primitives().size());
                g_prof_vu_moby_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            }
            return true;
        }
        return false;
    };
    shadows_vu1_register();

    // The host renderer's copy of the level's assets (above the game's 32 MB, see host_layout.h);
    // with the boot no level yet: the boot module runs on its own image (the image
    // the ELF loaded; its level, the title's, is its own data) until its level exit.
    if (!boot) level_host_load(level);

    // The base ELF's start (not ported): the level to play, NTSC; it reads the disc's table of
    // contents, the level's header and its files (0x204428) before it runs the overlay.
    sw(0x0015ed84, static_cast<uint32_t>(level));
    sw(0x0015ed80, 0);
    // the disc's region 0x15ee90 (1: PAL), which the overlay's main (0x23d598, not ported) sets from the
    // disc's SYSTEM.CNF (the Options' Video page, the save's settings size and folder): set on another region's disc
    // only. Its video mode stays 0: the PAL game's own 60 Hz mode (Daino's decision).
    if (disc_other_region()) sw(0x0015ee90, 1);
    // The language 0x15ed88: the overlay's main (0x23d598, not ported) sets it from the console's
    // language (0x12d240; 1 English → 0, 2 French → 2, 3 Spanish → 4, 4 German → 3, 5 Italian
    // → 5, others 0) before the level's load copies the texts of that language (0x241940). The
    // host stands in for the console's settings (host_language.h): the language the player last
    // chose in the game, else the system's; English in a headless run. Then the debug menu's saved
    // choice, then RAC1_LANGUAGE.
#if defined(__WIIU__)
    sw(0x0015ed88, rac1::host_language::console_language(!rac1::g_advanced_disabled));
#else
    sw(0x0015ed88, rac1::host_language::console_language(!headless));
#endif
#ifdef RAC1_DEVTOOLS
    if (!headless || std::getenv("RAC1_DEVMENU_SHOT") != nullptr) rac1::devtools::dev_language_boot();
#endif
    // (testing) RAC1_LANGUAGE=<0 English, 2 French, 3 German, 4 Spanish, 5 Italian>: the language, also headless
    if (const char* lang = std::getenv("RAC1_LANGUAGE")) sw(0x0015ed88, static_cast<uint32_t>(std::atoi(lang)));
    // The save's names: the overlay's main (0x23d598, not ported) reads SYSTEM.CNF (sector 0x121,
    // 0x12f208) and gives it to 0x24b410 (0x23d69c); the card library's start 0x24cf10
    // (0x23d818). The memory card (libmc's host stand-in): a virtual card backed by
    // the user's card directory (RAC1_MEMCARD_DIR, default ~/.local/share/rac1-native/memcard),
    // inserted in a window; headless runs have none unless RAC1_MEMCARD_DIR is set;
    // RAC1_MEMCARD=0 removes it.
    {
        const uint32_t cnf = ee_stack_alloc(0x800);
        if (disc_read_ee(cnf, 0x121, 1)) rac1::save_names_init(cnf);
        ee_stack_free(0x800);
        rac1::save_system::item_owners_init();  // (the port's items of the saves: their owners, before any save or load)
        rac1::card_lib_init();
        const char* mc = std::getenv("RAC1_MEMCARD");
        const bool want = mc != nullptr ? std::atoi(mc) != 0 : (!headless || std::getenv("RAC1_MEMCARD_DIR") != nullptr);
        if (want) {
            rac1::mc_card_insert(rac1::mc_default_card_dir());
            std::printf("[orig] memory card: %s\n", rac1::mc_default_card_dir().c_str());
        }
    }
    // The IOP's 989snd (host) and the game's sound start (from its main, 0x23d598), the level's
    // sound bank loaded after its files (the loader's steps 3..7).
    // The VU0 programs the overlay's main (0x23d598, not ported) sends at its start (0x23d6dc): the
    // set at 0x190 the drop shadows (0x2860a8 / 0x2861f8) call. (The boot module's start does both.)
    if (!boot) vif0_send(0x0010e4c0);
    snd989_rand_use_game();  // (this thread runs the game's IOP; so will the game thread)
    snd989_iop_start();
    // (ADR 0013) the host's mirror of the IOP records from the first command when a device will play it
    const bool want_audio = (!headless || std::getenv("RAC1_AUDIO_DEVICE") != nullptr) && std::getenv("RAC1_NO_AUDIO") == nullptr;
    if (want_audio && (std::getenv("RAC1_IOP_MIRROR") == nullptr || std::atoi(std::getenv("RAC1_IOP_MIRROR")) != 0)) snd989_mirror_enable();
    if (const char* mt = std::getenv("RAC1_IOP_MIRROR_TEST"); mt != nullptr && headless && !want_audio) {  // (testing)
        g_mirror_test = true;
        snd989_mirror_enable();
        for (const char* q = mt; *q != 0;) {
            char* e = nullptr;
            const unsigned long long v = std::strtoull(q, &e, 10);
            if (*e == ':') g_mirror_stalls[v] = static_cast<int>(std::strtol(e + 1, &e, 10));
            if (*e != ',') break;
            q = e + 1;
        }
        if (const char* md = std::getenv("RAC1_MIRROR_DUMP")) g_mirror_dump = std::fopen(md, "wb");
    }
    stash_iop_start();
    sound_callbacks_register();
    if (!boot) sound_system_init();
    rac1::host_priority_set_enabled(!headless);  // (rtkit's priorities in a window; RAC1_PRIORITY=0 / 1 decides)
    g_snd989_hp.store(advanced_audio_hp());  // (Options > Sound's Mix, or RAC1_AUDIO_MIX: also the dump's without a device)
    if (want_audio && !audio_out_start(advanced_audio_channels(), advanced_audio_hp())) snd989_mirror_disable();
    g_advanced_audio_reopen = audio_out_set_channels;  // (Options > Sound: 5.1 / 7.1 / stereo)
    g_advanced_audio_mix = audio_out_set_hp;           // (Options > Sound: Mix)
    g_snd989_bank_filter = voice_level_bank;            // (the Japanese voices' level banks: voice_language.h)
    if (!boot) {
        if (!boot_loader_run([&] {
                if (!toc_read() || !level_header_read(level) || !level_files_read()) return false;
                ee_write<uint16_t>(0x0015ee48, 3);
                while (level_bank_step() == 0) {
                }
                return true;
            })) {
            return rac1::start_failed(std::string("cannot read the level from the disc (") +
                                          (disc_source() == DiscSource::Image ? disc_path().c_str() : disc_files_dir()) + ")", quiet_start);
        }
        std::printf("[orig] sound bank %08x\n", lwu(0x0015ed5c));
    }
    // The display size the boot module (0x1e9658, not ported) leaves at 0x1518d0 / 0x1518d2:
    // 512 x 416 (as the frame's own GS packet has it: XYOFFSET 0x7000 / 0x7300, scissor 511 / 415).
    ee_write<uint16_t>(0x001518d0, 512);
    ee_write<uint16_t>(0x001518d2, 416);
    gs_memory_and_draw_envs();
    g_audio_dump = std::getenv("RAC1_AUDIO_DUMP") ? std::fopen(std::getenv("RAC1_AUDIO_DUMP"), "wb") : nullptr;
    g_audio_dump_ch = advanced_audio_channels();
    ee_thread_set_vsync_hook(blocking_loop_vsync);  // (the vsync waits inside the game's code: the start's, a blocking loop's)
    // (on the game thread: by the main thread once its drawing is over - the frame's picture is in its GL / Vulkan context)
#if defined(__WIIU__)
    if (!no_graphics) rac1::gs::set_store_image_hook([](uint32_t bp, uint32_t, uint32_t psm) { rac1::game_thread::on_main([&] { g_scene_pic.store(bp, psm); }); });
#else
    rac1::gs::set_store_image_hook([](uint32_t bp, uint32_t, uint32_t psm) { rac1::game_thread::on_main([&] { g_scene_pic.store(bp, psm); }); });
#endif
    if (boot) {  // the boot module: its own image, the ports relocated onto it
        if (!front_image_load()) {
            return rac1::start_failed("cannot read the boot module from " + std::string(disc_boot_elf_path()), quiet_start);
        }
        ovl_reloc_set_level(OVL_FRONT);
        coll_state_import();  // (the image's words of the collision's hit and hit list taken into their native state)
        sound_state_import();  // (the main executable's image wrote the sound block: its host copy taken from it, sound_state.h)
        inventory_state_import();  // (and the inventory: inventory_state.h)
        hero_state_import();  // (and the hero's object: hero_state.h)
    cameras_state_import();  // (and the cameras' object, from the boot module's image: cameras_state.h)
    mobys_state_close();  // (no level's mobys until its load ends: mobys_state.h)
        // the title's scene: its own passes' chain (MRP / faithful); RAC1_TITLE_HOST=1 the old host renderers
        if (const char* th = std::getenv("RAC1_TITLE_HOST")) g_title_scene_host = std::atoi(th) != 0;
        if (g_title_scene_host) g_boot_title_loaded_hook = title_scene_host_load;
        boot_start();
    } else {
        overlay_entry_start();
    }
    if (std::getenv("RAC1_MOBY_LIST") != nullptr)
        for (uint32_t m = lwu(OV(0x0015ffd8)); m < lwu(OV(0x0015ffdc)); m += 0x100) {
            const uint32_t fn = lwu(m + 0x74);
            if (fn != 0 && !rac1::ovl_moby_fn_ported(fn))
                std::printf("[moby] %08x class %d fn %08x pos %.1f %.1f %.1f\n", m, lh(m + 0xa6), fn, lwc1(m + 0x10), lwc1(m + 0x14), lwc1(m + 0x18));
        }
    if (std::getenv("RAC1_MOBY_LIST") != nullptr)  // the particle types whose update (the table 0x1b1e80) has no port
        for (uint32_t t = 0; t < 0x60; ++t) {
            const uint32_t fn = lwu(OV(0x001b1e80) + t * 4);
            if (fn != 0 && fn < 0x02000000u && !rac1::ovl_moby_fn_ported(fn)) std::printf("[particle] type %02x update %08x not ported\n", t, fn);
        }
    if (std::getenv("RAC1_MOBY_LIST") != nullptr)  // the level's live cameras: type, trigger kind
        for (uint32_t i = 0; i < 48; ++i) {
            const uint32_t c = OV(0x00167150) + i * 0xa0;
            if (lw(OV(0x00169890) + i * 4) != 0)
                std::printf("[camera] %u type %d (id %d) trigger %u prio %u pos %.1f %.1f %.1f\n", i, lh(c + 0x8c), lh(c + 0x86), lwu(c + 0x74), lbu(c + 0x7c), lwc1(c + 0x30), lwc1(c + 0x34), lwc1(c + 0x38));
        }
    std::printf("[orig] level %d started: mode %d, mobys %08x..%08x\n", level, lw(OV(0x0015f5c4)), lwu(OV(0x0015ffd8)), lwu(OV(0x0015ffdc)));
#if defined(__WIIU__)
    level_started_hold_sound();
#endif
    rac1::edit_mode::level_started(level);  // (the edit mode's level_loaded: nothing when it is off)
    if (std::getenv("RAC1_MUSIC_ON") != nullptr) {  // testing: the music's pause lifted at once (0x265860), as a menu
        music_volumes_default();                      // closing or the end of a landing (0x290960) does
        std::printf("[orig] RAC1_MUSIC_ON: the music unpaused (0x265860)\n");
    }
    if (std::getenv("RAC1_ARRIVE") != nullptr) {  // testing: this planet chosen on the ship's map (the pause menu's
        rac1::planet_travel(lw(0x0015ed84));     // planet map, 0x276bd0 -> 0x28ed58): the landing again
        const uint32_t ship = lwu(0x0013e030);
        std::printf("[orig] RAC1_ARRIVE: the landing (game mode %d, step %d, scene frame %d of %d), the ship %08x class %d at %.1f %.1f %.1f\n", lw(OV(0x0015f5c4)), lw(0x0013e050),
                    lw(OV(0x0016c894)), lh(OV(0x0016c8a0)), ship, ship != 0 ? lh(ship + 0xa6) : -1, ship != 0 ? lwc1(ship + 0x10) : 0.0f, ship != 0 ? lwc1(ship + 0x14) : 0.0f,
                    ship != 0 ? lwc1(ship + 0x18) : 0.0f);
    }

#ifdef RAC1_DEVTOOLS
    namespace dt = rac1::devtools;
    const bool menu_shot = std::getenv("RAC1_DEVMENU_SHOT") != nullptr;  // testing: the menu open in a headless screenshot
    const bool menu_imgui = !headless || menu_shot || edit;  // (ImGui there: a window, the menu's screenshot, the edit mode's overlay)
    if (menu_imgui) dt::dev_menu_init(window, g_debug_tools || menu_shot || edit);  // (its saved settings always; the menu with the debug tools or the edit mode)
    if (g_debug_tools) std::printf("[orig] debug tools on: F1 / R3 the debug menu, F2 / L3 moves Ratchet by hand\n");
    if (env_vsync >= 0 && !headless) {
        if (rac1::vk::is_active()) rac1::vk::set_vsync(env_vsync != 0);
        else glfwSwapInterval(host_swap_interval(env_vsync != 0));  // (testing: over Options > Graphics)
    }
    if (const char* pe = std::getenv("RAC1_PIPELINE")) dt::dev_settings().pipeline = std::atoi(pe) != 0;  // (testing)
    if (menu_shot) {
        dt::dev_settings().open = true;
        dt::dev_settings().show_stats = true;
    }
#endif
    FrozenFrame displayed;  // the last picture drawn, the GS display buffer a blocking loop's frames draw over
    FrozenFrame last_shown;  // the last frame of the game drawn (not a menu's, a fade's, a movie's): the frame buffer a store reads
    bool displayed_is_last_shown = false;
    MoviePicture movie_picture;
#ifdef RAC1_DEVTOOLS
    MoviePicture room_picture;  // (free mode's room: another player's movie shown on its object, docs/multiplayer-modes.md 15.19)
    std::vector<uint8_t> room_rgba;
    uint64_t room_serial = 0;
#endif
    auto last = std::chrono::steady_clock::now();
    auto next = last;
    double game_time = 0.0;  // game frames owed (60 a second at speed 1)
    uint64_t frame = 0;       // game frame passes run (a blocking loop's frame shown with "Original fades" is one)
    uint64_t game_frame = 0;  // game frames ended: what the testing scripts (RAC1_SIM_INPUT, RAC1_GOTO, RAC1_RAMHASH) count
    double update_ms = 0.0, update_shown = 0.0, update_shown_draw = 0.0;
    bool running = true;
    bool exiting = false;  // the level exit (0x292e08) running its loops: one pass a game frame
    // testing: RAC1_GOTO=N@F: at frame F the game's level change to level N (as the debug menu's
    // Levels tab does: 0x24d430, 0x28eeb0)
    // a chain of them: RAC1_GOTO=N1@F1,N2@F2,.. (the levels a player's session goes through)
    // a level mod's level by its level.id (src/host/level_slots.h): RAC1_GOTO=<id>@F, as its row on the ship's list
    int goto_level = -1;
    uint64_t goto_frame = 0;
    std::vector<std::pair<int, uint64_t>> goto_chain;
    constexpr int kGotoLevelId = 0x1000;  // (a chain entry kGotoLevelId + i: the level id goto_ids[i])
    std::vector<std::string> goto_ids;
    if (const char* g = std::getenv("RAC1_GOTO")) {
        for (const char* q = g; *q != 0;) {
            int l = -1;
            unsigned long long f = 60;
            if ((*q < '0' || *q > '9') && *q != '-') {  // (a level.id)
                const char* at = std::strchr(q, '@');
                const char* comma = std::strchr(q, ',');
                const char* end = at != nullptr && (comma == nullptr || at < comma) ? at : comma != nullptr ? comma : q + std::strlen(q);
                goto_ids.emplace_back(q, end);
                l = kGotoLevelId + static_cast<int>(goto_ids.size()) - 1;
                if (end == at) std::sscanf(at, "@%llu", &f);
            } else if (std::sscanf(q, "%d@%llu", &l, &f) < 1) {
                break;
            }
            goto_chain.emplace_back(l, f);
            const char* c = std::strchr(q, ',');
            if (c == nullptr) break;
            q = c + 1;
        }
        if (!goto_chain.empty()) goto_level = goto_chain[0].first, goto_frame = goto_chain[0].second;
    }
    // testing: RAC1_MOVIE_AT=[h]<n>@<frame>: at that game frame (in play, game mode 0) the game's movie `n` started in game
    // mode 1: the story movie n (0x299560, as the pause menu plays them), or with `h` the level's help movie n (0x299460, as
    // a help desk plays them)
    int movie_at_n = -1;
    bool movie_at_help = false;
    long long movie_at = -1;
    if (const char* m = std::getenv("RAC1_MOVIE_AT")) {
        movie_at_help = *m == 'h';
        if (std::sscanf(m + (movie_at_help ? 1 : 0), "%d@%lld", &movie_at_n, &movie_at) != 2) movie_at = -1;
    }
    // testing: RAC1_DIE_AT=<frame>: at that game frame Ratchet is killed through the game's own death state
    // (the debug menu's Kill Ratchet)
    const long long die_at = std::getenv("RAC1_DIE_AT") != nullptr ? std::atoll(std::getenv("RAC1_DIE_AT")) : -1;
    // testing: RAC1_HOVERBOARD_AT=<on frame>[,<off frame>,<on frame>...]: the debug menu's Hoverboard anywhere ticked /
    // unticked at those frames, in turn (at most 8)
    std::vector<long long> board_at;
    if (const char* b = std::getenv("RAC1_HOVERBOARD_AT"))
        for (const char* q = b; *q != 0 && board_at.size() < 8;) {
            char* e = nullptr;
            const long long v = std::strtoll(q, &e, 10);
            if (e == q) break;
            board_at.push_back(v);
            q = *e == ',' ? e + 1 : e;
        }
    if (const char* z = std::getenv("RAC1_TEST_ZERO_FB"); z != nullptr && g_test_switches) {
        unsigned long long a = 0, b = 0;
        char raw[8] = {};
        if (std::sscanf(z, "%llu,%llu,%7s", &a, &b, raw) >= 2) {
            g_test_zero_fb_from = a;
            g_test_zero_fb_to = b;
            g_test_zero_fb_raw = std::strcmp(raw, "raw") == 0;
        }
    }
    FrameProf fprof;
    HostPacer pacer;
    HostPresents presents;
    presents.on = !headless || (std::getenv("RAC1_REALTIME") != nullptr && std::atoi(std::getenv("RAC1_REALTIME")) != 0);
    // (testing) RAC1_RAMHASH=<file>: after each game frame's update the 4 KB pages' hashes of the game's EE RAM
    // (32 MB) and the scratchpad are appended to the file; RAC1_RAMDUMP=<frame>,<file>: that frame's RAM + scratchpad raw
    FILE* ramhash = std::getenv("RAC1_RAMHASH") ? std::fopen(std::getenv("RAC1_RAMHASH"), "wb") : nullptr;
    behav_trace_init();
    uint32_t display_serial = rac1::graphics_display_serial();
    int windowed_pos[2] = {100, 100};
    int display_settle = 0;  // (frames after a change before the window's size is reported back: the window manager answers late)
    bool unlock_done = false;  // RAC1_UNLOCK_PLANETS done
    int hero_at_done = 0;  // RAC1_HERO_AT: the entries placed (several, '/'-separated, in order)
#if defined(__WIIU__)
    // testing: RAC1_HERO_AT, between two game frames (the PC: the host frame's testing hooks; the Wii U: game_frames, its own
    // frame path not reaching those hooks)
    auto hero_at_step = [&]() {
        // testing: RAC1_GIVE_ITEMS=<id>,.. at RAC1_GIVE_FRAME (60), RAC1_EQUIP=<id> ten frames after: the PC's hooks (below), the ids alone
        static const char* give = std::getenv("RAC1_GIVE_ITEMS");
        static const char* equip = std::getenv("RAC1_EQUIP");
        static const uint64_t give_at = std::getenv("RAC1_GIVE_FRAME") != nullptr ? std::strtoull(std::getenv("RAC1_GIVE_FRAME"), nullptr, 10) : 60;
        if ((give != nullptr || equip != nullptr) && !exiting && !ee_thread_suspended()) {
            if (give != nullptr && frame >= give_at) {
                for (const char* q = give; *q != 0;) {
                    char* e = nullptr;
                    const long id = std::strtol(q, &e, 0);
                    if (e == q) break;
                    devtools::item_give_quiet(static_cast<int32_t>(id), 0);
                    q = *e == ',' ? e + 1 : e;
                }
                give = nullptr;
            }
            if (equip != nullptr && frame >= give_at + 10) {
                hero_view().slot_requests[0] = static_cast<uint32_t>(std::strtol(equip, nullptr, 0));
                equip = nullptr;
            }
        }
        // testing: RAC1_HERO_AT=<class>@<frame>[,dx,dy,dz]: at that game frame, in game mode 0,
        // the hero put by the game's own placement (0x216f90, as a respawn does) next to the first
        // moby of that class (its position + the offset, default 3 0 1), facing it. Only a place:
        // no flag of the story is touched (e.g. 834 = Veldin's ship on its pad, 531 = Ratchet's ship).
        const char* ha = std::getenv("RAC1_HERO_AT");
        for (int k = 0; ha != nullptr && k < hero_at_done; ++k) ha = std::strchr(ha, '/') != nullptr ? std::strchr(ha, '/') + 1 : nullptr;
        if (ha != nullptr && !exiting && !ee_thread_suspended() && lw(OV(0x0015f5c4)) == 0) {
            int cls = 0;
            unsigned long long hf = 0;
            float off[3] = {3.0f, 0.0f, 1.0f};
            float yaw = 1e9f;  // (an optional 6th value, the hero's yaw itself)
            if (const int nf = std::sscanf(ha, "%d@%llu,%f,%f,%f,%f", &cls, &hf, &off[0], &off[1], &off[2], &yaw); nf >= 2 && frame >= hf) {
                // (class -1 = the offset is the position itself)
                // (class -2 = the level's ship *(0x13e030), spawned by the level's load past the placed mobys; without
                // an offset the hero is put at its hatch)
                for (uint32_t m = cls == -2 ? lwu(0x0013e030) : cls < 0 ? 0u : lwu(OV(0x0015ffd8)); cls < 0 || (m <= lwu(OV(0x0015ffe0)) && lbu(m + 0x20) != 0xff); m += 0x100) {  // (the spawned mobys too)
                    if (cls == -2) {
                        if (m == 0) break;
                        cls = lh(m + 0xa6);
                        if (nf == 2) {  // (no offset: the ship's hatch, the point its boarding prompt measures, 0x1bd880[variant] through its rotation)
                            Vec4 h;
                            mat3_transform(h, V(OV(0x001bd880) + static_cast<uint32_t>(lh(0x0013e056)) * 0x10), M(m + 0xc0));
                            off[0] = h.x;
                            off[1] = h.y;
                            off[2] = h.z;
                        }
                    }
                    else if (cls >= 0 && (lh(m + 0xa6) != cls || static_cast<int8_t>(lbu(m + 0x20)) < 0)) continue;
                    const uint32_t buf = ee_stack_alloc(0x20);
                    swc1(buf, (cls < 0 ? 0.0f : lwc1(m + 0x10)) + off[0]);
                    swc1(buf + 4, (cls < 0 ? 0.0f : lwc1(m + 0x14)) + off[1]);
                    swc1(buf + 8, (cls < 0 ? 0.0f : lwc1(m + 0x18)) + off[2]);
                    swc1(buf + 0xc, 0.0f);
                    sw(buf + 0x10, 0);
                    sw(buf + 0x14, 0);
                    swc1(buf + 0x18, yaw != 1e9f ? yaw : std::atan2(-off[1], -off[0]) + 1.5707963f);
                    sw(buf + 0x1c, 0);
                    rac1::hero_place(buf, buf + 0x10, -1, 1);
                    ee_stack_free(0x20);
                    std::printf("[orig] RAC1_HERO_AT: the hero placed at %.1f %.1f %.1f next to moby %08x of class %d at frame %llu\n", static_cast<float>(hero_view().pos.x), static_cast<float>(hero_view().pos.y), static_cast<float>(hero_view().pos.z), m, cls,
                                static_cast<unsigned long long>(frame));
                    ++hero_at_done;
                    break;
                }
            }
        }
        // testing: RAC1_WIIU_TOUR, places all over the level (wiiu_tour.h)
        if (float at[4]; !exiting && !ee_thread_suspended() && lw(OV(0x0015f5c4)) == 0 && hero_view().respawn == 0 && hero_view().health != 0 && wiiu_tour_next(frame, at)) {
            const uint32_t buf = ee_stack_alloc(0x20);
            for (uint32_t k = 0; k < 3; ++k) swc1(buf + 4 * k, at[k]), sw(buf + 0x10 + 4 * k, 0);
            swc1(buf + 0xc, 0.0f);
            swc1(buf + 0x18, at[3]);
            sw(buf + 0x1c, 0);
            rac1::hero_place(buf, buf + 0x10, -1, 1);
            ee_stack_free(0x20);
        }
    };
#endif
    // (testing, RAC1_REALTIME) the game's speed over the run, 60 = real time
    const auto run_t0 = std::chrono::steady_clock::now();
    uint64_t run_host_frames = 0;
    bool pace_reported = false;
    auto pace_report = [&] {
        if (std::getenv("RAC1_REALTIME") == nullptr || pace_reported) return;
        pace_reported = true;
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - run_t0).count();
        std::printf("[pace] %llu game steps in %llu host frames, %.2f s: %.2f game steps a second, %.2f host frames a second\n",
                    static_cast<unsigned long long>(frame), static_cast<unsigned long long>(run_host_frames), secs, static_cast<double>(frame) / secs,
                    static_cast<double>(run_host_frames) / secs);
    };
    double picture_display_hz = 60.0;  // (the window's monitor's refresh, for the pictures above 60)
    std::chrono::nanoseconds extrap_held{0};  // (from the last step's slot to its last picture shown)
    double first_ahead = 0.0;  // (the picture being drawn first in its step, carried to the moment it is shown at; `draw` takes it)
    int first_why = 0;
    bool extrap_shown = false;         // (the last host frame had pictures above 60: its presents have slots of their own)
    double display_hz = 0.0, frame_period_ms = 0.0;  // (the display's refresh, looked at now and then; the host frames' slots, 0: none)
#if defined(__WIIU__)
    while (running && (window == nullptr || !glfwWindowShouldClose(window))) {
        ++run_host_frames;
        rac1::prof::frame_mark();  // (the debug menu's profiler: the frame before ends, this one starts)
        int prof_events = rac1::prof::begin(rac1::prof::kEvents);
        if (window != nullptr) glfwPollEvents();
#else
    while (running && !glfwWindowShouldClose(window)) {
        ++run_host_frames;
        rac1::prof::frame_mark();  // (the debug menu's profiler: the frame before ends, this one starts)
        if (!headless) {  // V-Sync on: the display waited for before the events and the pad (input_wait.h). Not with the frame extrapolation: its presents have slots of their own
            if (run_host_frames % 60 == 1) {
                display_hz = host_refresh_hz(window);
                picture_display_hz = window_refresh_hz(window);
            }
            const bool vsync = env_vsync >= 0 ? env_vsync != 0 : rac1::graphics_display().vsync;
            int win_w = 0, win_h = 0;
            glfwGetFramebufferSize(window, &win_w, &win_h);
            presents.input_wait.before_input(vsync && !extrap_shown, display_hz, frame_period_ms, win_w, win_h);
            extrap_shown = false;
        }
        int prof_events = rac1::prof::begin(rac1::prof::kEvents);
        glfwPollEvents();
#endif
        {  // the GPU / Renderer rows' Restart now (or the debug menu's): the game closes as by the window's close and starts again
            static const long restart_test = std::getenv("RAC1_RESTART_TEST") != nullptr ? std::atol(std::getenv("RAC1_RESTART_TEST")) : -1;
            if (restart_test >= 0 && static_cast<long>(frame) == restart_test) rac1::graphics_request_restart();  // (testing: the restart path once, at that game frame)
            if (rac1::graphics_take_restart()) {
                if (headless && restart_test < 0) {
                    std::printf("[restart] a headless run does not start the game again\n");
                } else if (!rac1::platform::can_relaunch_self(g_argc, g_argv)) {
                    std::fprintf(stderr, "[restart] this program's file is not known: the game cannot start itself again, restart it by hand\n");
                    rac1::graphics_restart_failed();
                } else {
                    std::printf("[restart] the game closes to start again\n");
                    g_restart_after_exit = true;
                    rac::crash::closing();
                    glfwSetWindowShouldClose(window, GLFW_TRUE);
                }
            }
        }
        if (rac1::exit_menu_take()) {  // the main menu's Exit confirmed: the window closed, as by the system (the loop ends after this frame)
            std::printf("[orig] Exit chosen in the main menu: the window closes\n");
#if defined(__WIIU__)
            if (window != nullptr) glfwSetWindowShouldClose(window, GLFW_TRUE);
            else running = false;  // (no window: the Wii U)
#else
            rac::crash::closing();
            glfwSetWindowShouldClose(window, GLFW_TRUE);
#endif
        }
        if (!headless) {  // Options > Graphics: the window's settings changed there applied now; the window as it is reported
            const bool is_fs = glfwGetWindowMonitor(window) != nullptr;
            if (rac1::graphics_display_serial() != display_serial) {
                display_serial = rac1::graphics_display_serial();
                display_settle = 60;
                const rac1::GraphicsDisplay& gd = rac1::graphics_display();
                if (gd.fullscreen && is_fs) {  // (the Monitor row changed while fullscreen: the window goes to that screen)
                    if (GLFWmonitor* m = host_fullscreen_monitor(); m != nullptr && m != glfwGetWindowMonitor(window)) {
                        if (const GLFWvidmode* mode = glfwGetVideoMode(m); mode != nullptr) glfwSetWindowMonitor(window, m, 0, 0, mode->width, mode->height, mode->refreshRate);
                    }
                } else if (gd.fullscreen && !is_fs) {
                    glfwGetWindowPos(window, &windowed_pos[0], &windowed_pos[1]);
                    GLFWmonitor* m = host_fullscreen_monitor();
                    if (const GLFWvidmode* mode = m != nullptr ? glfwGetVideoMode(m) : nullptr) glfwSetWindowMonitor(window, m, 0, 0, mode->width, mode->height, mode->refreshRate);
                } else if (!gd.fullscreen && is_fs) {
                    glfwSetWindowMonitor(window, nullptr, windowed_pos[0], windowed_pos[1], gd.window_w, gd.window_h, 0);
                } else if (!gd.fullscreen) {
                    int cw = 0, ch = 0;
                    glfwGetWindowSize(window, &cw, &ch);
                    if (cw != gd.window_w || ch != gd.window_h) glfwSetWindowSize(window, gd.window_w, gd.window_h);
                    host_window_on_monitor(window, gd.monitor);  // (the Monitor row: the window over on that screen)
                }
                if (rac1::vk::is_active()) rac1::vk::set_vsync(env_vsync >= 0 ? env_vsync != 0 : gd.vsync);
                else host_apply_swap_interval(env_vsync >= 0 ? env_vsync != 0 : gd.vsync, "display settings changed");
                presents.restart();  // (what the swaps do now: measured again)
            } else if (display_settle > 0) {
                --display_settle;
            } else {
                int cw = 0, ch = 0;
                glfwGetWindowSize(window, &cw, &ch);
                rac1::graphics_host_window(cw, ch, is_fs);
            }
        }
        double read_at = 0.0;  // when this host frame's pad was read (InputWait's clock)
        rac1::graphics_frame();
        rac1::update_check::poll();  // (the update check's answer, when it has come: to the main menu's notice)
        if (!headless) {
            bool cursor_free = false;  // (the debug menu has the cursor while it is open)
#ifdef RAC1_DEVTOOLS
            cursor_free = g_debug_tools && dt::dev_settings().open;
#endif
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
            cursor_free = cursor_free || rac1::mp::page_wants_cursor();  // (the Multiplayer / pause / Vendor page: clickable)
#endif
            read_at = presents.input_wait.now();
            host_input_poll(window, cursor_free, g_remap.active());
            rac1::host_window_frame(window);  // (GLFW's fullscreen made it topmost again: an ordinary window, host_window.h)
        }
        // (with pictures above 60 the turn starts when its step's last picture was shown, a time that changes from step to step: the
        // game's clock is the step's own slot)
        const auto now0 = std::chrono::steady_clock::now() - std::exchange(extrap_held, std::chrono::nanoseconds(0));
        const double dt_s = std::chrono::duration<double>(now0 - last).count();
        last = now0;
        // the game frames of this host frame: one in headless runs (deterministic tests); else
        // 60 a second (times the debug menu's speed), paused or single-stepped from the menu
        int steps = 1;
        static const int test_steps = std::getenv("RAC1_STEPS") != nullptr ? std::max(1, std::atoi(std::getenv("RAC1_STEPS"))) : 1;
        if (headless) steps = test_steps;  // (testing: a window's catch-up, several game frames in one host frame)
        static const int host_delay_ms = std::getenv("RAC1_HOST_DELAY_MS") != nullptr ? std::atoi(std::getenv("RAC1_HOST_DELAY_MS")) : 0;
        if (host_delay_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(host_delay_ms));  // (testing: a slow host frame)
        bool iop_alone = true;  // (the IOP's mirror may play alone while the game's thread stalls; not while the host holds the game)
        double game_speed = 1.0;  // (Game Speed, in a window: game_speed_now)
        bool host_paused = false;  // (the debug menu holds the game: its frames still drawn, the menu over them)
        // (testing) RAC1_REALTIME=1: a headless run steps the game as a window does (60 game frames a second of the wall
        // clock, the stalls not caught up), with RAC1_FPS_CAP its host frames' rate and RAC1_AUDIO_DEVICE=null the sound's queue
        static const bool realtime_test = headless && std::getenv("RAC1_REALTIME") != nullptr && std::atoi(std::getenv("RAC1_REALTIME")) != 0;
        if (!headless || realtime_test) {
            // the debug menu's pause, single step and speed (a build without the debug tools: none, speed 1). The game's
            // frames come from the wall clock in every build: without the debug tools the window ran one game frame per host
            // frame, the game's speed tied to the display's refresh rate
            bool paused = false, step_once = false;
            double speed = 1.0;
#ifdef RAC1_DEVTOOLS
            if (!headless) dt::dev_menu_poll(window);
            const dt::DevSettings& ds = dt::dev_settings();
            paused = ds.paused || (ds.open && ds.pause_when_open);
            step_once = ds.step_once;
            speed = static_cast<double>(ds.speed);
            if (paused) dt::dev_settings().step_once = false;
#endif
            iop_alone = !paused && speed == 1.0;
            game_speed = game_speed_now(exiting, frame);  // (Options > Display: the sound's own pace kept, audio_out_set_slowed)
            speed *= game_speed;
#if defined(__WIIU__)
            // ((2026-10-31) RAC1_SCENE_NO_ALONE, default 1: in a scene played to the picture - a cutscene (game mode 2), a ship's
            // landing (game mode 6 but the level exit's flight) - the IOP's mirror does not play on alone while the game is late. A
            // stall there (the level's first frames, the load after a skipped movie) had the music and the dialogue run ahead of the
            // scene's pictures for the rest of the scene, the alone frames never run again (on the Wii U by seconds). The stall is a
            // short silence instead, the sound and the pictures kept together; so is a level's preparation (level_started_hold_sound).
            // =0: alone as in gameplay)
            static const bool scene_no_alone = std::getenv("RAC1_SCENE_NO_ALONE") == nullptr || std::atoi(std::getenv("RAC1_SCENE_NO_ALONE")) != 0;
            {
                const int32_t md = lw(OV(0x0015f5c4));
                if (scene_no_alone && (md == 2 || (md == 6 && !exiting))) iop_alone = false;
            }
            if (g_level_hold > 0) {  // (a level's first host frames: its preparation, level_started_hold_sound)
                iop_alone = false;
                --g_level_hold;
            }
#endif
            host_paused = paused;
            if (paused) {
                game_time = 0.0;
                steps = step_once ? 1 : 0;
            } else {
                // a game frame that took the host long (a load: a level's start, a checkpoint's reload, a movie's open)
                // is not caught up: the game goes on from where it was, as the PS2 after a long frame, instead of running the
                // owed frames at once (up to 6 game frames in one host frame: a jump in the picture, a burst of sound)
                const double owed_s = g_last_steps_ms > kStallMs ? std::min(dt_s, 1.0 / 60.0) : std::min(dt_s, 0.1);
                game_time += owed_s * 60.0 * speed;
                // nor the time the IOP's mirror already played alone while the game was late (ADR 0013): the PS2's
                // IOP played on and the EE did not run those frames again; caught up, their sound would come on top of what
                // was played (a surplus the queue skips). Only the frames owed beyond this host frame's own one are taken off:
                // the game never stops for it (a game frame not run would leave the IOP alone again)
                static uint64_t alone_seen = 0;
                const uint64_t alone_now = audio_out_alone_total();
                // (slowed by Game Speed the mirror plays alone between the vsyncs by design: nothing to take off; faster, each of the
                // mirror's frames is that much more than one of the game's)
                if (game_speed >= 1.0)
                    game_time = std::max(game_time - static_cast<double>(alone_now - alone_seen) * game_speed, std::min(game_time, 1.0));
#if defined(__WIIU__)
                {  // testing: RAC1_STALL_LOG: the frames the IOP's mirror played alone, and the game mode they were played in
                    static const double stall_log_ms = std::getenv("RAC1_STALL_LOG") != nullptr ? std::atof(std::getenv("RAC1_STALL_LOG")) : -1.0;
                    const bool stall_log = stall_log_ms >= 0.0;
                    if (stall_log && dt_s * 1000.0 > stall_log_ms)  // (and the host frames longer than that, a draw's stall included)
                        std::printf("[stall] frame %llu: host frame %.1f ms, mode %d\n", static_cast<unsigned long long>(frame), dt_s * 1000.0, lw(OV(0x0015f5c4)));
                    if (stall_log && alone_now != alone_seen)
                        std::printf("[stall] frame %llu: %llu frames played by the IOP alone, mode %d\n", static_cast<unsigned long long>(frame),
                                    static_cast<unsigned long long>(alone_now - alone_seen), lw(OV(0x0015f5c4)));
                }
#endif
                alone_seen = alone_now;
#if defined(__WIIU__) && defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
                // ((2026-12-29) a room's pace: RAC1_WIIU_ROOM_PACE=<late>[:<every>], default 1:6; 0: as alone. A step of a room takes most of a picture's time here, so two
                // of them in one, to be again at the clock's time after a late one, make the next late too: 42 pictures a second on Kerwan with a PC, whose steps
                // one by one would have fitted. And the clock's time is not what the room needs: the machines may be some ticks apart before anyone waits. So the time
                // waited for the others' inputs is not owed (this machine's steps come that much later from then on, and find their inputs here), nor are the
                // steps past one a picture; one more is run only as the others come near to waiting for this machine's inputs: with net_play_late at <late> in one
                // picture in <every>, a tick later in every other one, from two later on in each. When a step runs changes, not what it does)
                static int pace_late = 1, pace_every = 6;
                static const bool pace_read = [] {
                    if (const char* e = std::getenv("RAC1_WIIU_ROOM_PACE")) std::sscanf(e, "%d:%d", &pace_late, &pace_every);
                    return true;
                }();
                const bool room_pace = pace_read && pace_late > 0 && rac1::mp::net_play_stepping();
                {
                    const uint64_t waited = rac1::mp::net_play_waited_take();
                    if (room_pace) game_time += g_room_not_run - static_cast<double>(waited) / 1e6 * 60.0 * speed;  // (a step whose inputs did not come at all is still due)
                    g_room_not_run = 0;
                }
#endif
                // (the nearest whole number of game frames, the rest carried (-0.5 .. 0.5): host frames of 1/60 s give one
                // game frame each even when their measured length jitters around it - the floor gave 0 then 2, a frame shown twice)
#if defined(__WIIU__)
                // A local pair has one deadline per two game ticks. Keep the
                // fractional debt across pictures. When late, run another
                // pair before drawing, using the existing last-step path.
                const bool paired_ticks = rac1::g_split_views == 2 && rac1::g_split_par_ok && !exiting &&
                                          !boot_active() && !ee_thread_suspended() && lw(OV(0x0015f5c4)) == 0 &&
                                          rac1::mp::players_placed(2) && speed > 0.05;
                if (paired_ticks) {
                    if (game_time < 2.0) {
                        ++g_step_waits;
                        std::this_thread::sleep_for(std::chrono::duration<double>((2.0 - game_time) / (60.0 * speed)));
                        const auto wake = std::chrono::steady_clock::now();
                        game_time += std::chrono::duration<double>(wake - last).count() * 60.0 * speed;
                        last = wake;
                    }
                    steps = game_time >= 4.0 ? 4 : 2;
                    game_time = std::min(game_time, 8.0);
                } else
#endif
                steps = static_cast<int>(std::floor(game_time + 0.5));
                game_time -= steps;
#if defined(__WIIU__)
                steps = std::min(steps, movie_hw_is_open() ? 2 : 8);
                // ((2026-11-04, testing / an option) RAC1_MAX_STEPS=<n>: at most n game frames a host frame, the time owed beyond them
                // dropped - a scene too heavy for the host then runs slower, as the PS2 did, instead of catching up: the catch-up
                // makes the next host frame longer still (Kerwan's busy streets on the Wii U: 4 game frames a host frame, ~15 fps).
                // Unset: 2 (2026-12-20: Kerwan's busy street 100 ms windows -> 50, the average 40.5 -> 37.8 ms); 0: 8, the time kept,
                // as before)
                static const int max_steps = std::getenv("RAC1_MAX_STEPS") != nullptr ? std::max(0, std::atoi(std::getenv("RAC1_MAX_STEPS"))) : 2;
                if (!paired_ticks && max_steps > 0 && steps >= max_steps) {
                    steps = max_steps;
                    game_time = std::min(game_time, 0.0);
                }
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
                if (static int since = 0; room_pace && steps > 0) {
                    ++since;
                    const int late = rac1::mp::net_play_late() - pace_late;
                    if (late >= 0 && since >= (late == 0 ? pace_every : late == 1 ? 2 : 1)) {
                        if (steps < 2) ++rac1::mp::g_room_pace.caught_up;
                        steps = 2;
                        since = 0;
                    } else if (steps > 1) {
                        rac1::mp::g_room_pace.let_go += static_cast<uint64_t>(steps - 1);
                        steps = 1;
                    }
                }
#endif
                // ((2026-12-26) RAC1_WIIU_STEP_WAIT, default 1) a host frame with no game frame due yet: the next one waited for here, as
                // the PC does at the end of its host frame ("shows nothing new") - drawn at once, the picture shown twice was one the display
                // could have had new, its drawing not beside an update. The host frames after a long one are shorter than 1/60 s now
                // that the drawing starts without waiting for the display (RAC1_WIIU_SWAP_LATE). =0: as before
                static const bool step_wait = std::getenv("RAC1_WIIU_STEP_WAIT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_STEP_WAIT")) != 0;
                if (step_wait && steps == 0 && speed > 0.05) {
                    ++g_step_waits;
                    std::this_thread::sleep_for(std::chrono::duration<double>(std::max(0.0, 0.5 - game_time) / (60.0 * speed) + 0.00002));
                    const auto now1 = std::chrono::steady_clock::now();
                    game_time += std::chrono::duration<double>(now1 - last).count() * 60.0 * speed;
                    last = now1;
                    steps = std::min(static_cast<int>(std::floor(game_time + 0.5)), 1);
                    game_time -= steps;
                }
#else
                steps = std::min(steps, 8);
#endif
            }
        }
        if (edit) {  // (the edit mode: the editor's requests answered, its clock decides this host frame's game frames)
            steps = rac1::edit_mode::host_frame(steps, frame);
            if (rac1::edit_mode::quit_asked()) running = false;
            if (steps == 0) {  // (held: as the debug menu's pause, the frames still drawn)
                host_paused = true;
                iop_alone = false;
                game_time = 0.0;
            }
        }
        if (focus_paused(headless ? nullptr : window, frame)) {  // (Pause on Focus Loss: held, as the debug menu's pause)
            steps = 0;
            host_paused = true;
            iop_alone = false;
            game_time = 0.0;
        }
#if defined(__WIIU__)
        {  // testing: RAC1_WIIU_HOLD=<frame>:<host frames>[,...]: held so at that game frame, the same picture drawn again and again - its costs
           // measured
            static std::vector<std::pair<uint64_t, uint64_t>> holds = [] {
                std::vector<std::pair<uint64_t, uint64_t>> v;
                for (const char* e = std::getenv("RAC1_WIIU_HOLD"); e != nullptr && *e != 0;) {
                    char* end = nullptr;
                    const uint64_t at = std::strtoull(e, &end, 10), frames = *end == ':' ? std::strtoull(end + 1, &end, 10) : 60;
                    v.emplace_back(at, frames);
                    e = *end == ',' ? end + 1 : nullptr;
                }
                return v;
            }();
            for (auto& [at, left] : holds)
                if (frame >= at && left != 0) {
                    --left;
                    if (left == 0) std::printf("[hold] frame %llu goes on\n", static_cast<unsigned long long>(frame));
                    steps = 0;
                    host_paused = true;
                    iop_alone = false;
                    game_time = 0.0;
                    break;
                }
        }
#endif
        audio_out_set_alone(iop_alone);
        audio_out_set_slowed(iop_alone && game_speed < 1.0);
        g_fast_speed = iop_alone ? game_speed : 1.0;
        audio_out_watch();  // (the sound back after the device was unplugged, or was not there)
        g_last_steps_ms = 0.0;
        fprof.begin();
        fprof.steps(steps);
        sample_prof_frame(frame);
        rac1::prof::end(prof_events);
        rac1::prof::frame_steps(steps);
        // The host's frame (in two halves). prepare: what reads the game's state after its update - the view, the GS replica's
        // run of the frame's chain, the MRP world's scene capture (its build started on the worker thread), the MRP mobys' draw lists;
        // draw: the GL drawing and the present. Pipelined (RAC1_PIPELINE, the debug menu; on by default in a window): a prepared frame is
        // drawn after the next game frame's update, the scene built while that update runs (one frame of latency); the draw-time
        // functions then use the state captured at its prepare (render_toggles.h g_draw_from_snapshot). Else (and for the frames not
        // pipelined: a movie, the boot's title, the full-screen menu, the level exit, the testing modes) prepare and draw in a row.
        struct FrameDraw {
            double read_at = 0.0;  // when the pad of its game frame was read (HostPresents)
            int w = 0, h = 0, vx = 0, vy = 0, vw = 0, vh = 0;
            bool menu_mode = false, title = false, story = false, exiting = false;
            bool split_menu = false;  // (local split screen: a pause menu's frame, drawn for each view: g_split_menu_view)
            bool split_hold = false;  // (local split screen: the frame the pause menu opens in, the last composed picture kept)
            int split_last = 0, split_views = 0;  // (local split screen: a frame's last view, of so many, drawn beside the next update; 0: not one)
            bool split_half = false;  // (local split screen, two views: prepared at half the window's height, its own view's size)
            // the boot's title with its main menu (game mode 3, mrp_title_view.h): the menu's boxes (its mobys seen from the menu's
            // camera) drawn by the MRP as the full-screen menu's mobys are - the game's own 4:3 projection, cut at its 4:3 frame -, the
            // title scene's own mobys under them in the scene's widened view (mrp_moby_begin_frame)
            bool title_menu = false;
            // the level exit's loading screen (game mode 6 step 4: the ship's flight, 0x2900a0): its 3D drawn by the MRP
            // from the flight's own assets (assets/generated/mrp/{moby,world}/flight/), as a level's
            bool flight = false;
            // a frame of a blocking loop the game waits in (the screen fade, ADR 0012): the picture shown kept and its packets
            // drawn over it (they darken the display buffer); `held`: no packets sent that frame (the picture unchanged)
            bool fade = false, fade_held = false;
            // a frame of the game a blocking loop renders and shows (EeVsyncFrame::Scene: the Vendor's screens before they
            // store its picture): drawn as a main loop's frame, its picture kept (g_scene_pic); `vendor_pic`: the screens draw over
            // the picture they stored (the GS's type-7 primitive drawn by g_scene_pic, the MRP's mobys left to the GS path)
            bool scene = false, vendor_pic = false, room_vendor = false;
            bool prev_chain = false;  // the chain walked is the frame before's (a frame that built none of its own)
            const std::vector<uint8_t>* movie_pic = nullptr;
            bool movie_hold = false;  // (free mode, F7 part 5: a movie that is another player's: this frame is a movie's in every way but the picture, the last world one kept)
            int mw = 0, mh = 0;
            uint64_t frame = 0;
            int32_t level = 0;
            uint32_t chain_start = 0, chain_end = 0;
            bool has_dm = false;
            rac1::gs::DepthMap dm;
            rac1::gs::Viewport gv;
            float fb_w = 0, fb_h = 0;
        };
        static FrameDraw pend;
        static bool have_pend = false;
        static const bool pipe_testing = s_moby_diff || std::getenv("RAC1_MRP_DIFF") != nullptr || mrp_world_testing() || mrp_scene_check_enabled() ||
                                         mrp_shadows_check_enabled() || g_moby_renderer == MobyRenderer::kGpu;
        bool pipeline = !headless;
        if (const char* pe = std::getenv("RAC1_PIPELINE")) pipeline = std::atoi(pe) != 0;
#ifdef RAC1_DEVTOOLS
        if (!headless) pipeline = dt::dev_settings().pipeline;
#endif
        pipeline = pipeline && !pipe_testing;
        // The game thread (runtime/ee/game_thread.h; RAC1_GAME_THREAD, the debug menu; on by default with the pipelined frames,
        // a window's default): a host frame that draws a pipelined frame runs its game frames on the game thread while this thread draws
        // that frame (its drawing reads only what its prepare took: render_toggles.h g_draw_from_snapshot, runtime/kernel/ee_copy.h), then
        // joins it before the next prepare. The same game frames, in the same order, with the same float environment: the game's
        // state is the same word for word. Never in a deterministic headless run (no pipelined frame there), nor for a frame the
        // game runs in a blocking loop, a level's exit or load, the boot, the debug menu open (its tabs write the game's memory)
        bool overlap = false;
        bool split_pend = false;  // (and the frame's last view beside the next update, as a pipelined frame)
        bool split_par = false;  // (local split screen: each extra view's drawing by the game on the game thread, beside the host's of the view before)
        {
            static const int gt_env = std::getenv("RAC1_GAME_THREAD") != nullptr ? std::atoi(std::getenv("RAC1_GAME_THREAD")) : -1;
            bool gt = gt_env != 0;
            bool menu_open = false;
#ifdef RAC1_DEVTOOLS
            if (!headless && gt_env < 0) gt = dt::dev_settings().game_thread;
            menu_open = !headless && (dt::dev_settings().open || dt::dev_menu_owns_input());
#endif
            int fb_w = 1, fb_h = 1;
            if (!headless) glfwGetFramebufferSize(window, &fb_w, &fb_h);
            rac1::options_ui::resize(headless ? win_w0 : fb_w, headless ? win_h0 : fb_h);
            // (testing: RAC1_GAME_THREAD=2 also in a deterministic headless run with RAC1_PIPELINE=1 - its RAM hashes against =0's)
            overlap = gt && pipeline && have_pend && steps > 0 && running && (!headless || realtime_test || gt_env >= 2) && !host_paused && !menu_open && !exiting &&
                      !boot_active() && !ee_thread_suspended() && fb_w > 0 && fb_h > 0 && !(headless && test_zero_fb(frame)) && pend.level == lw(0x0015ed84);
            // (as the overlap above: not beside a blocking loop, an exit or a load, the boot, the debug menu. Headless only when asked:
            // RAC1_MULTIHERO_SPLIT_PAR=1; 0 draws the views in a row, to compare)
            static const int par_env = std::getenv("RAC1_MULTIHERO_SPLIT_PAR") != nullptr ? std::atoi(std::getenv("RAC1_MULTIHERO_SPLIT_PAR")) : -1;
            split_par = rac1::g_split_views >= 2 && rac1::g_split_view_hook != nullptr && rac1::g_split_par_ok && (par_env >= 0 ? par_env != 0 : pipeline && gt) &&
                        !pipe_testing && running && !host_paused && !menu_open && !exiting && !boot_active() && !ee_thread_suspended();
            split_pend = split_par && pipeline && gt && (!headless || realtime_test || gt_env >= 2) && (par_env < 0 || par_env >= 2);
        }
        // (the pads' devices read here, on the main thread, for each game frame the game thread runs: GLFW's input is the main thread's)
        if (overlap && !headless) pad_presample(window, steps);
#ifdef RAC1_DEVTOOLS
        if (overlap && !headless && rac1::g_split_views >= 2) rac1::mp::players_pads_presample();
#endif
#if defined(__WIIU__)
        bool chain_live = false;  // (the first update beside the chain's copy: mrp_chain_live_mode, a frame of the game's main loop alone)
        // ((2026-12-28) a room's pictures (RAC1_WIIU_ROOM_PICTURE, default 3; 0: as before; 1: this player's own view alone, at the prepare below; 2: this alone).
        // Of the two steps a host frame owes the second may be held for another machine's
        // inputs: the one that ran had been taken for a catch-up step and its drawing left out (RAC1_DRAW_LAST_STEP), and the picture made of it was one with
        // no mobys, no sky, or black. A step's drawing is left out now only when the next one's inputs are here, and no picture is made of such a step.
        // A held step is waited for beside the drawing, and starts as the inputs come; a host frame that ran none keeps the picture on the screen)
        static const int room_fix = std::getenv("RAC1_WIIU_ROOM_PICTURE") != nullptr ? std::atoi(std::getenv("RAC1_WIIU_ROOM_PICTURE")) : 3;
        const bool room_steps = (room_fix & 2) != 0;
        static bool room_undrawn = false;  // (the last step ran without its drawing)
        static std::chrono::steady_clock::time_point room_made{};  // (when the last picture was made)
        int room_ran = 0;  // (this host frame's steps)
#endif
        auto game_frames = [&]() {
#if defined(__WIIU__)
            if (!chain_live) mrp_chain_wait_captured();  // ((2026-11-09) the workers' EE reads done before the update writes EE memory: at once, normally)
            rac1::mrp_world_wiiu_wait_ee();
#endif
            rac::crash::thread_start();  // (a stack overflow of the game thread reported too)
            rac1::snd989_rand_use_game();  // (the game's sound's random numbers: the game's sequence on whatever thread runs it)
            int prof_game = rac1::prof::begin(rac1::prof::kGameFrames);
            for (int k = 0; k < steps && running; ++k) {
#if defined(__WIIU__)
                if (k == 0 && mrp_chain_live_mode() == 2) mrp_chain_live_arm(game_frame, lw(0x0015ed84));  // (testing)
                if (k != 0) mrp_chain_wait_captured();  // (the second update takes the chain's own buffer again)
#endif
#if defined(__WIIU__)
                g_mrp_lod_frame_drawn = k == steps - 1 && !rac1::mp::room_menu_shown();  // (none under a room's own menu: the picture is the menu's)
                static const bool s_last_step_only = rac1::g_draw_last_step_only;  // (as set at the start)
                rac1::g_draw_last_step_only = s_last_step_only && !rac1::mp::players_draw_every_step();
#else
                g_mrp_lod_frame_drawn = k == steps - 1;  // (only the last game frame of the host frame is drawn)
#endif
                pad_packet(headless ? nullptr : window, game_frame, overlap ? k : -1);
    #ifdef RAC1_DEVTOOLS
                if (!headless && dt::dev_menu_owns_input()) {
                    static const uint8_t idle[6] = {0xff, 0xff, 0x7f, 0x7f, 0x7f, 0x7f};
                    std::memcpy(g_host_pad_packet, idle, 6);
                }
    #endif
    #if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
                // (the Multiplayer page, mp_page.h: Select in the pause menu opens it; pad 1 idle while it is open)
#if defined(__WIIU__)
                const auto page_from = std::chrono::steady_clock::now();
#endif
                if (!ee_thread_suspended()) rac1::mp::page_pad(game_frame, g_host_pad_packet, boot_active() ? -1 : lw(OV(0x0015f5c4)));
                else rac1::mp::page_held(game_frame, g_host_pad_packet, boot_active());
                // (testing: online play, net_play.h: the frame held until every player's record for it is here; the
                // packet then every machine's same)
#if defined(__WIIU__)
                rac1::mp::net_play_page_time(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - page_from).count()));
                if (!rac1::mp::net_game_frame(game_frame) && !(room_steps && rac1::mp::net_play_wait_inputs(game_frame, 30))) {
                    g_room_not_run = steps - k;
                    break;
                }
                rac1::mp::net_play_state_ran();
                {
                    const bool room = rac1::mp::net_play_stepping();
                    if (room && room_steps && !g_mrp_lod_frame_drawn && !rac1::mp::room_menu_shown() && (room_undrawn || !rac1::mp::net_play_next_here()))
                        g_mrp_lod_frame_drawn = true;
                    room_undrawn = room && rac1::g_draw_last_step_only && !g_mrp_lod_frame_drawn;
                    ++room_ran;
                }
#else
                if (!rac1::mp::net_game_frame(game_frame)) break;
#endif
    #endif
    #ifdef RAC1_DEVTOOLS
                rac1::mp::players_pad(g_host_pad_packet);  // (testing: extra heroes, the menus of another player, multi-hero-n.md 12.19)
    #endif
                const auto t0 = std::chrono::steady_clock::now();
                {
                    RAC1_PROF_ZONE(kAudioStep);
                    audio_out_step(true);  // (the IOP's mirror plays alone only while the game's thread is stuck inside a step: a stall)
                }
                render_view_projection_undo();  // (the game's own projection back before its update: its state is a 4:3 run's)
                {  // the MRP skips what only the GS / VU1 path needs: asked
#if defined(__WIIU__)
                   // before the update, for a frame the MRP will draw (not the title on the PC, the level exit, a movie, the debug diffs)
#else
                   // before the update, for a frame the MRP will draw (not the title, the level exit, a movie, the debug diffs)
#endif
                    int mw0 = 0, mh0 = 0;
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
                    // (on the Vendor's screens, game mode 5 once the picture is stored, only when the engine draws: the reader then knows the
                    // filter their mobys' kicks leave, MrpChainInput::moby_filter; RAC1_VENDOR_MOBY_SKIP=0: not there either;
#else
                    // (not on the Vendor's screens, game mode 5 once the picture is stored: their frames over it are drawn by the GS path;
#endif
                    // in the level exit only in the loading screen's flight, which the MRP draws: s_mrp_skip_flight)
                    // In the flight only the skinning and the host's walk of its chain tags (parts 1 and 8): the sub-mesh fill and the
                    // texture slots are cheap there and write the flight's class data, kept as they were. The game state is then the
                    // same but for the bytes only the GS / VU1 path reads: the scratchpad and the frame's packets during the flight,
                    // and after it the packet ring's parts that the next level's own skipped mobys leave unwritten (the flight's
                    // skinned vertices before, older bytes now) - RAMHASH differs in those pages only.
#ifdef RAC1_HAS_NATIVE_WORLD
                    static const bool s_vendor_skip = native_world::ui_wanted() && mrp_chain_wanted() && std::getenv("RAC1_MRP_CHAIN_CHECK") == nullptr &&
                                                      (std::getenv("RAC1_VENDOR_MOBY_SKIP") == nullptr || std::atoi(std::getenv("RAC1_VENDOR_MOBY_SKIP")) != 0);
#else
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
                    static const bool s_vendor_skip = false;
#endif
#endif
                    const bool skip_exit = !exiting || (s_mrp_skip_flight && level_exit_loading_screen());
                    g_moby_mrp_skip_parts = exiting ? s_mrp_skip_parts & 9u : s_mrp_skip_parts;
#if defined(__WIIU__)
#if defined(__WIIU__)
                    const bool skip_boot = !boot_active() || boot_in_title();  // (the Wii U: the title screen's too, which the MRP draws)
#else
                    const bool skip_boot = !boot_active();
#endif
                    g_moby_mrp_skip = s_mrp_skip_mode != 0 && (mrp_moby_ready() || no_graphics_skip) && skip_boot && skip_exit && movie_hw_shown(mw0, mh0) == nullptr &&
                                      (lw(OV(0x0015f5c4)) != 5 || (lw(OV(0x001ca4c8)) == 0 && !ee_thread_suspended()));
                    // ((2026-12-27) the Vendor's screens once their picture is stored: the game builds its mobys' GS work, but not their vertices, skinned for
                    // VU1 programs this build does not have and read by nothing - 60 ms a frame, the Vendor's own model. RAC1_WIIU_VENDOR_SKIN=1: as before)
                    static const bool vendor_skin = std::getenv("RAC1_WIIU_VENDOR_SKIN") != nullptr && std::atoi(std::getenv("RAC1_WIIU_VENDOR_SKIN")) != 0;
                    if (!g_moby_mrp_skip && !vendor_skin && s_mrp_skip_mode == 1 && mrp_moby_ready() && skip_boot && !exiting && movie_hw_shown(mw0, mh0) == nullptr && vendor_picture_frame()) {
                        g_moby_mrp_skip = true;
                        g_moby_mrp_skip_parts = s_mrp_skip_parts & 1u;
                    }
                    g_moby_mrp_skip_verify = g_moby_mrp_skip && s_mrp_skip_mode == 2;
                    // the MRP-only moby pass: with every skip on (the host's chain processing skipping the mobys' ranges)
                    g_moby_pass_mrp = s_moby_pass_mrp_mode != 0 && g_moby_mrp_skip && (g_moby_mrp_skip_parts & 0xf) == 0xf && !g_moby_mrp_skip_verify;
                    g_moby_pass_mrp_verify = g_moby_pass_mrp && s_moby_pass_mrp_mode == 2;
#else
                    g_moby_mrp_skip = s_mrp_skip_mode != 0 && mrp_moby_ready() && !boot_active() && skip_exit && movie_hw_shown(mw0, mh0) == nullptr &&
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
                                      (lw(OV(0x0015f5c4)) != 5 || ((lw(OV(0x001ca4c8)) == 0 || s_vendor_skip) && !ee_thread_suspended()));
#else
                                      (lw(OV(0x0015f5c4)) != 5 || (lw(OV(0x001ca4c8)) == 0 && !ee_thread_suspended()));
#endif
                    g_moby_mrp_skip_verify = g_moby_mrp_skip && s_mrp_skip_mode == 2;
#endif
                    // the MRP's drop shadows: the shadow pass's data captured on a frame the MRP draws (whatever the skipping; the boot's title loop too)
                    g_split_shadows_on = mrp_moby_ready() && (!boot_active() || boot_in_title()) && !exiting && movie_hw_shown(mw0, mh0) == nullptr;
                    mrp_shadows_begin_frame(g_split_shadows_on);
                }
    #ifdef RAC1_DEVTOOLS
                if (die_at >= 0 && static_cast<long long>(game_frame) == die_at && !exiting && !ee_thread_suspended()) {
                    dt::dev_kill_hero();
                    std::printf("[orig] RAC1_DIE_AT: Ratchet killed at frame %llu\n", static_cast<unsigned long long>(game_frame));
                }
                for (size_t k = 0; k < board_at.size(); ++k)
                    if (static_cast<long long>(game_frame) == board_at[k] && !exiting && !ee_thread_suspended()) {
                        dt::dev_hoverboard_set(k % 2 == 0);
                        std::printf("[orig] RAC1_HOVERBOARD_AT: %s at frame %llu\n", k % 2 == 0 ? "on" : "off", static_cast<unsigned long long>(game_frame));
                    }
    #endif
                mrp_scene_begin_frame();
#if defined(__WIIU__)
                // ((2026-12-26) the frame drawn is the last step's: with three steps a host frame the ranges the first one noted, in the same
                // packet buffer, hid parts of the last one's 2D)
                rac1::g_world_pass_ranges.clear();
#endif
                // A pause frame can reuse the DMA ring without running the moby pass.
                // Its old upload range would then hide unrelated menu glyphs every
                // other frame. Replayed chains have their own hash-checked skip memo.
                g_moby_upload_chain_first = g_moby_upload_chain_last = 0;
                rac1::mrpw::scene_begin_update();  // (the MRP world: the world passes' chain ranges of this update)
#if defined(__WIIU__)
#if defined(__WIIU__)
                g_world_chain_forced = false;
#else
                g_world_chain_forced = boot_active() && !g_title_scene_host;  // (the title's passes keep their chain)
#endif
                // When the game thread runs overlapped with drawing (wiiu_overlap with draw_reads_gs=false, or PC overlap),
                // a level transition (level_exit_start -> loading_screen_setup, level_exit_frame -> card_start / flight load,
                // or RAC1_GOTO) overwrites EE RAM (0x00100000, 0x0015ed84, 0x002c3b00, 0x004c3b00, overlay globals) and GS VRAM
                // (gs_ram_upload at base 0, read by PrepWorker::vram_texture). Synchronize with the main thread (waiting for
                // drawing to finish) and join background chain/world workers before executing the transition.
                bool main_synced = false;
                auto sync_main_for_transition = [&main_synced] {
                    if (!main_synced && rac1::game_thread::on_game_thread()) {
                        rac1::game_thread::on_main([] {
                            mrp_chain_join();
#if defined(__WIIU__)
                            mrp_world_wiiu_join();
#endif
                        });
                        main_synced = true;
                    }
                };
#else
                g_world_chain_forced = boot_active() && !g_title_scene_host;  // (the title's passes keep their chain)
#endif
                if (movie_at >= 0 && static_cast<long long>(game_frame) == movie_at && !exiting && !ee_thread_suspended() && !boot_active() && lw(OV(0x0015f5c4)) == 0) {
                    if (movie_at_help) movie_play(movie_at_n);
                    else movie_story_play(movie_at_n);
                    std::printf("[orig] RAC1_MOVIE_AT: %s movie %d started at frame %llu\n", movie_at_help ? "the help" : "the story", movie_at_n, static_cast<unsigned long long>(game_frame));
                }
                for (const auto& [gl, gf] : goto_chain)  // (the chain's next change)
                    if (game_frame == gf) goto_level = gl, goto_frame = gf;
#if defined(__WIIU__)
                if (const int wl = debug_menu_take_goto(); wl >= 0) {
                    goto_level = wl;
                    goto_frame = game_frame;
                }
#endif
                if (goto_level >= kGotoLevelId && game_frame == goto_frame && !exiting && !ee_thread_suspended()) {  // (a level mod's level: chosen)
                    goto_level = rac1::level_slots_choose_id(goto_ids[static_cast<size_t>(goto_level - kGotoLevelId)]);
                    if (goto_level < 0) goto_frame = 0;
                }
                if (goto_level >= 0 && game_frame == goto_frame && !exiting && !ee_thread_suspended()) {
#if defined(__WIIU__)
                    sync_main_for_transition();
#endif
                    if (boot_active()) {  // the boot's title left for the level (the debug menu's skip)
                        boot_skip_to(goto_level);
                    } else if (movie_mode_stop()) {  // (a movie playing, game mode 1: ended first, the change at the next frame)
                        std::printf("[orig] RAC1_GOTO: a movie playing at frame %llu: stopped first\n", static_cast<unsigned long long>(game_frame));
                        goto_frame = game_frame + 1;
                    } else {
                        level_change_request(0, goto_level);
                        level_exit_to(goto_level);
                    }
                    if (goto_frame == game_frame) {
                        int mw = 0, mh = 0;
                        std::printf("[orig] RAC1_GOTO: the level change to %d asked for at frame %llu (movie: %s, picture %s)\n", goto_level, static_cast<unsigned long long>(frame),
                                    movie_hw_is_open() ? "open" : "closed", movie_hw_shown(mw, mh) != nullptr ? "shown" : "none");
                    }
                }
                {  // (the edit mode's reload: the game's level change to the level it is on, as RAC1_GOTO's)
                    std::string rid;
                    int rlevel = -1;
                    if (edit && !exiting && !ee_thread_suspended() && !boot_active() && rac1::edit_mode::reload_wanted(rid, rlevel)) {
                        if (!rid.empty()) rlevel = rac1::level_slots_choose_id(rid);
                        if (rlevel >= 0) {
                            level_change_request(0, rlevel);
                            level_exit_to(rlevel);
                        }
                        std::printf("[edit] reload: the level change to %d (%s) at frame %llu\n", rlevel, rid.c_str(), static_cast<unsigned long long>(game_frame));
                    }
                }
                // the game's frame on the EE thread's coroutine (ADR 0012): a vsync wait inside a blocking loop (the screen fade
                // 0x1f9838) suspends it, this host frame shows that frame and the next one resumes it (the lambda not called again)
                if (!ee_thread_suspended()) g_mode_at_update = boot_active() ? -100 : lw(OV(0x0015f5c4));
                {  // (a language chosen in the game: kept as the console's; in a session the host's is in the word, this machine's own is kept)
                    const int32_t own = rac1::voice_session_own_language();
                    rac1::host_language::note(own >= 0 ? static_cast<uint32_t>(own) : lwu(0x0015ed88));
                }
#if defined(__WIIU__)
#if defined(__WIIU__)
                hero_at_step();  // (testing: its frame path does not reach the host frame's testing hooks)
                // (the open engine's frame - a session's sections, portals, fades, unloads -, as the host frame's hooks run it below:
                // that path not reached on the Wii U either)
                if (!exiting && !ee_thread_suspended()) {
                    rac1::twin_frame(frame);
                    rac1::session_frame(frame);
                    rac1::world_probe_frame(frame);
                }
#endif
                const int prof_code = rac1::prof::begin(rac1::prof::kGameCode);
                ee_thread_run([&] {
                    if (exiting) {  // the level exit's loops (the loading screen, the load), then the new level
                        sync_main_for_transition();
#else
                const int prof_code = rac1::prof::begin(rac1::prof::kGameCode);
                ee_thread_run([&] {
                    if (exiting) {  // the level exit's loops (the loading screen, the load), then the new level
#endif
                        static uint64_t flight_frames = 0, flight_first = 0;  // (the frames the loading screen's flight was drawn)
                        if (level_exit_loading_screen() && lw(OV(0x0015f5d8)) == 0 && flight_frames++ == 0) flight_first = frame;
                        if (level_exit_frame()) {
                            if (flight_frames != 0)
                                std::printf("[orig] the loading screen's flight: %llu frames (from frame %llu)\n", static_cast<unsigned long long>(flight_frames),
                                            static_cast<unsigned long long>(flight_first));
                            flight_frames = 0;
                            exiting = false;
#if defined(__WIIU__) && defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
                            rac1::mp::lobby_aside(true);
#endif
                            running = level_enter(level_exit_files_read());
#if defined(__WIIU__) && defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
                            rac1::mp::lobby_aside(false);
#endif
                        }
                    } else if (boot_active() ? !boot_frame() : !overlay_frame()) {  // the main loop (or the boot's title loop) left (0x15f570): the level exit
#if defined(__WIIU__)
                        sync_main_for_transition();
                        wiiu_ahead(lw(OV(0x0015f5c0)));  // (before the exit's start: it reads the level's header, and with it its banks. -1: to the title)
#endif
                        switch (level_exit_start()) {
                            case LevelExit::Load:
                                exiting = true;
                                std::printf("[orig] level exit to %d: the loading screen\n", lw(0x0015ed84));
                                level_prefetch(lw(0x0015ed84));
                                break;
                            case LevelExit::Movie:
                                exiting = true;
                                std::printf("[orig] level exit to %d: the story's cards and movies\n", lw(OV(0x0015f5c0)));
                                level_prefetch(lw(OV(0x0015f5c0)));
                                break;
                            case LevelExit::Quit: running = title_return(); break;
                        }
                    }
                });
                rac1::prof::end(prof_code);
                if (rac1::update_check::update_requested()) running = false;
#if defined(__WIIU__)
    #ifdef RAC1_DEVTOOLS
                if (!headless) {
                    dt::dev_menu_game_frame();
                } else {
                    dt::dev_kill_apply();
                    dt::dev_hoverboard_apply();
                    dt::dev_snap_test(game_frame);
                }
    #endif
    #if defined(__WIIU__)
                if (!exiting && !ee_thread_suspended() && !boot_active()) debug_menu_game_frame();
    #endif
#else
    #ifdef RAC1_DEVTOOLS
                if (!headless) {
                    dt::dev_menu_game_frame();
                } else {
                    dt::dev_kill_apply();
                    dt::dev_hoverboard_apply();
                    dt::dev_snap_test(game_frame);
                }
    #endif
#endif
                mrp_scene_end_frame();
                const bool game_frame_ended = !ee_thread_suspended();
                if (game_frame_ended && k + 1 < steps) moby_skips_note_undrawn();  // (a game frame not drawn: the next may walk its chain)
#if defined(__WIIU__)
                if (k == 0 && mrp_chain_live_mode() == 2) mrp_chain_live_check();  // (testing)
#endif
                if (game_frame_ended) {  // the main loop's own vsync (overlay_frame's wait 0x122298)
                    vsync_passed();
                    hero_state_frame_end();  // (the hero's lent words taken back into its object: hero_state.h; RAC1_HERO=native only)
                    cameras_state_frame_end();  // (and the cameras': cameras_state.h; RAC1_CAMERAS=native only)
                    mobys_state_frame_end();  // (the check of the mobys' native words: RAC1_MOBYS_CHECK=1, mobys_state.h)
                    // (a game frame's RAM, also with "Original fades": the hashes of a run compare to another's game frame by game frame)
                    if (ramhash != nullptr) ram_hash_frame(ramhash, game_frame);
    #ifdef RAC1_DEVTOOLS
                    dt::dev_rollback_probe(game_frame);  // (testing: RAC1_ROLLBACK_PROBE, off unless set)
                    dt::dev_hero_footprint(game_frame);  // (testing: RAC1_HERO_FOOTPRINT, off unless set)
                    dt::dev_save_map(game_frame);  // (testing: RAC1_SAVE_MAP, off unless set: multiplayer-modes.md F0)
                    rac1::mp::players_frame(game_frame);  // (testing: RAC1_MULTIHERO=2, off unless set)
                    rac1::mp::players_part_apply(game_frame);  // (testing: RAC1_PLAYER_PART_APPLY=<file>, off unless set)
    #endif
                    behav_trace_frame(game_frame);
                    ++game_frame;
                }
                {
                    RAC1_PROF_ZONE(kAudioStep);
                    audio_out_step(false);
                }
                const double step_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                update_ms += step_ms;
                g_last_steps_ms = std::max(g_last_steps_ms, step_ms);
                {  // testing: RAC1_STALL_LOG=ms: the steps (a game frame, or a blocking loop's frame) longer than that, and the vsyncs they passed
                    static const double stall_ms = std::getenv("RAC1_STALL_LOG") != nullptr ? std::atof(std::getenv("RAC1_STALL_LOG")) : -1.0;
                    static uint64_t vs0 = 0;
                    if (stall_ms >= 0.0 && step_ms > stall_ms)
                        std::printf("[stall] frame %llu game frame %llu step %.1f ms, %llu vsyncs, mode %d\n", static_cast<unsigned long long>(frame),
                                    static_cast<unsigned long long>(game_frame), step_ms, static_cast<unsigned long long>(g_vsyncs - vs0), lw(OV(0x0015f5c4)));
                    vs0 = g_vsyncs;
                }
                ++frame;
                rac::crash::set_level(boot_active() ? -1 : lw(0x0015ed84));  // (0 at the title too, where no level is up)
                rac1::progress::frame(lw(0x0015ed84), boot_active(), exiting);  // (the launcher's progress.json)
                if (std::getenv("RAC1_CARD_LOG") != nullptr) {  // testing: the memory card's machines and screens as they change
                    uint32_t owned = 0;  // the items owned (0x13d4c0, 0x25 bytes) as a bit mask
                    for (uint32_t i = 0; i < 0x20; ++i) owned |= inventory_view().owned[i] != 0 ? 1u << i : 0u;
                    uint32_t sums = 0x811c9dc5u;  // the five slots' summaries (0x13d2b0..) as a hash
                    for (uint32_t a = 0x0013d2b0; a < 0x0013d2b0 + 5 * 0x1c; ++a) sums = (sums ^ lbu(a)) * 0x01000193u;
                    static uint32_t last[13] = {~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u, ~0u};
                    const uint32_t now[13] = {lwu(0x0015eeb0), lwu(0x0015eeb4), lwu(0x0013d290 + 0xd4), lwu(0x0013d290 + 0xe4), lwu(OV(0x0015f5c4)),
                                              lwu(OV(0x001b9cf0) + 4), owned, lwu(0x0013d290 + 0xdc), lwu(0x0013d290 + 0x1c), lwu(0x0013d290 + 0xac),
                                              lwu(0x0013d290 + 0xbc), lwu(0x0013d290 + 0xc8), sums};
                    if (std::memcmp(now, last, sizeof now) != 0) {
                        std::printf("[card] frame %llu ui %u flags %x machine %u error %x mode %u page %08x level %d slot %d items %08x bolts %d"
                                    " asked %d status %d problems %d answer %d level index %d summaries %08x\n",
                                    static_cast<unsigned long long>(frame), now[0], now[1], now[2], now[3], now[4], now[5], lw(0x0015ed84), lw(0x0013d290 + 0x14), owned,
                                    lw(0x0015ed98), static_cast<int32_t>(now[7]), static_cast<int32_t>(now[8]), static_cast<int32_t>(now[9]),
                                    static_cast<int32_t>(now[10]), static_cast<int32_t>(now[11]), now[12]);
                        std::memcpy(last, now, sizeof now);
                    }
                }
                if (frame % 60 == 0) {
                    const uint32_t hero = lwu(OV(0x0015ffd8));
                    std::printf("[orig] frame %llu mode %d update %.2f ms hero %.2f %.2f %.2f camera %.2f %.2f %.2f state %d bolts %d hp %d\n",
                                static_cast<unsigned long long>(frame), lw(OV(0x0015f5c4)), update_ms / 60.0, hero ? lwc1(hero + 0x10) : 0.0f,
                                hero ? lwc1(hero + 0x14) : 0.0f, hero ? lwc1(hero + 0x18) : 0.0f, static_cast<float>(camera_view().position.x), static_cast<float>(camera_view().position.y), static_cast<float>(camera_view().position.z),
                                static_cast<int32_t>(hero_view().state), lw(0x0015ed98), static_cast<int32_t>(hero_view().health));
                    update_shown = update_ms / 60.0;
                    update_ms = 0.0;
                }
                static const bool fade_log = std::getenv("RAC1_FADE_LOG") != nullptr;  // testing: the frames of the blocking loops
                static bool was_suspended = false;
                if (fade_log && (ee_thread_suspended() || was_suspended))
                    std::printf("[fade] frame %llu %s frame counter 0x15f3f8 %u mode %d\n", static_cast<unsigned long long>(frame - 1),
                                !ee_thread_suspended() ? "resumed: the caller went on, the game frame ended" : ee_thread_frame() == rac1::EeVsyncFrame::Held ? "suspended (held)" : "suspended (kicked)",
                                lwu(OV(0x0015f3f8)), lw(OV(0x0015f5c4)));
                was_suspended = ee_thread_suspended();
    #if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
                rac1::g_session_steps = rac1::mp::net_play_stepping();
                if (rac1::g_session_steps && !exiting && !ee_thread_suspended()) rac1::session_frame(frame);
    #endif
                if (ee_thread_suspended()) break;  // (a blocking loop's frame: shown before the game goes on, ADR 0012)
            }
            rac1::prof::end(prof_game);
        };
#if defined(__WIIU__)
        // (testing, RAC1_NO_GRAPHICS_WALK=1: the no-graphics branch's walk below on any host, to try the Wii U's path on the PC)
        static const bool walk_test = std::getenv("RAC1_NO_GRAPHICS_WALK") != nullptr && std::atoi(std::getenv("RAC1_NO_GRAPHICS_WALK")) != 0;
        // ((2026-10-28) the Wii U's game thread, runtime/ee/game_thread.h; RAC1_WIIU_GAME_THREAD, on by default, =0 the host frame in series
        // as before; the GamePad menu's Game page flips it) the frame prepared at the end of the host frame before (wiiu_pend) is drawn
        // now - wiiu_gfx.cpp, on this thread, GX2's -, the host frame's game frames run meanwhile on the game thread (its own core,
        // RAC1_WIIU_GAME_CORE, default 2), joined before the next prepare reads the game's state: one frame of latency, a host frame
        // about max(steps, drawing) + prepare long instead of their sum. The same game frames in the same order with the same float
        // environment (the FPSCR): the game's state the same word for word. What makes it safe: the drawing reads only what the prepare
        // took (the chain reader's frame, the mobys' and the world's prepared frames, the view - mrp_world_gx2.h Gx2DrawView); the chain's
        // reader joined before the update starts (its VU1 runtime, the GS's local memory, the decoded textures); the world's second half,
        // on its worker beside the update, reads no EE memory (g_wiiu_sky_at_prepare); the pads read by the game thread alone meanwhile
        // (the GamePad menu takes the touch from its last sample, its taps held until the join: debug_menu_flush). Not beside a frame the
        // game runs in a blocking loop (ee_thread_suspended), a level's exit or load, the boot, a movie, the full-screen menu, the
        // Vendor's picture, the GS replica's walk: the prepared frame drawn first, then the game frames on this thread, in series.
        // (testing: on the PC, RAC1_NO_GRAPHICS with RAC1_NO_GRAPHICS_WALK=1 and RAC1_WIIU_GAME_THREAD=1 runs the same order headless,
        // nothing drawn: its RAM hashes against =0's)
        struct WiiuPend {
            bool on = false;     // (a frame prepared, not drawn yet)
            bool plain = false;  // (a frame of the game's main loop: its next host frame may run its game frames beside its drawing)
            int32_t level = 0;
        };
        static WiiuPend wiiu_pend;
        static uint64_t wiiu_overlapped = 0;  // (the host frames whose game frames ran on the game thread)
#if defined(__WIIU__)
        const bool wiiu_gt_on = rac1_wiiu_game_thread() && rac1_wiiu_picture();
        rac1::g_wiiu_sky_at_prepare = wiiu_gt_on;
#else
        static const bool wiiu_gt_on = no_graphics && walk_test && std::getenv("RAC1_WIIU_GAME_THREAD") != nullptr && std::atoi(std::getenv("RAC1_WIIU_GAME_THREAD")) != 0;
#endif
        bool steps_run = overlap;  // (the PC's game thread runs them further on)
        if (wiiu_pend.on) {
            wiiu_pend.on = false;
            const bool wiiu_overlap = wiiu_pend.plain && steps > 0 && running && !host_paused && !exiting && (!boot_active() || boot_in_title()) && !ee_thread_suspended() &&
                                      wiiu_pend.level == lw(0x0015ed84);
            double gt_steps_ms = 0.0;
            std::chrono::steady_clock::time_point gt_end{};
            if (wiiu_overlap) {
                // (the chain's bytes were already copied out of EE RAM into g_capture by mrp_chain_start at the end of the previous
                // host frame, and libgraph's GS transfers join gs::memory_join() before touching gs::local_memory(), while wiiu_gfx_frame
                // joins mrp_chain_join() on Core 1 before reading mrp_chain_frame() - so Core 2's game_frames() can start immediately in
                // parallel with Core 0's chain worker; RAC1_WIIU_CHAIN_OVERLAP_GT=0 joins before run_async as before)
                static const bool chain_overlap_gt = std::getenv("RAC1_WIIU_CHAIN_OVERLAP_GT") == nullptr || std::atoi(std::getenv("RAC1_WIIU_CHAIN_OVERLAP_GT")) != 0;
                const auto tj = std::chrono::steady_clock::now();
                if (!chain_overlap_gt) mrp_chain_join();
#if defined(__WIIU__)
                rac1_wiiu_time(6, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tj).count());
#endif
                ++wiiu_overlapped;
#if defined(__WIIU__)
                chain_live = mrp_chain_live_mode() == 1;
#endif
                // (draw_reads_gs false: the drawing reads nothing of the GS's local memory - the 2D's textures decoded by the reader -, the
                // update's GS transfers need not wait for it, game_thread::wait_draw)
                rac1::game_thread::run_async(
                    [&] {
                        const auto t0 = std::chrono::steady_clock::now();
#if defined(__WIIU__)
                        rac1::ctl::mark(rac1::ctl::kGt0);  // ((2026-10-30) the cores' timeline: the game thread's steps)
#endif
                        game_frames();
#if defined(__WIIU__)
                        rac1::ctl::mark(rac1::ctl::kGt1);
#endif
                        gt_end = std::chrono::steady_clock::now();
                        gt_steps_ms = std::chrono::duration<double, std::milli>(gt_end - t0).count();
                    },
                    false);
            }
#if defined(__WIIU__)
            const bool up = rac1_wiiu_frame();  // (the prepared frame drawn; ProcUI: false when the application closes)
#else
            const bool up = true;  // (the PC's test: nothing drawn)
#endif
            if (wiiu_overlap) {
                const auto tw = std::chrono::steady_clock::now();
#if defined(__WIIU__)
                rac1::ctl::mark(rac1::ctl::kGtJoin0);
#endif
                rac1::game_thread::finish();  // (its exception rethrown here)
#if defined(__WIIU__)
                rac1::ctl::mark(rac1::ctl::kGtJoin1);
                const double gt_wait_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tw).count();
                rac1_wiiu_time(15, gt_wait_ms);
                // (RAC1_WIIU_HEAD_CORE=3: the world's first half's core chosen from these)
                rac1::mrp_world_wiiu_game_timing(gt_wait_ms, std::max(0.0, std::chrono::duration<double, std::milli>(tw - gt_end).count()));
                rac1_wiiu_time(16, gt_steps_ms);
                debug_menu_flush();
#endif
                steps_run = true;
            }
            if (!up) break;  // (the HOME menu's closing, the game asked to end: the game thread joined above)
        }
        if (!steps_run) {
#if defined(__WIIU__)
            rac1::ctl::mark(rac1::ctl::kGt0);  // (in series, RAC1_WIIU_GAME_THREAD=0: the same zone of the timeline and of the counters, on this core)
#endif
            game_frames();
#if defined(__WIIU__)
            rac1::ctl::mark(rac1::ctl::kGt1);
#endif
        }
        if (no_graphics) {  // (nothing prepared nor drawn: the next game frame)
            fprof.end_frame();
            if (max_frames != 0 && frame >= max_frames) {
                if (wiiu_overlapped != 0)
                    std::printf("[game-thread] %llu host frames ran their game frames on the game thread beside the drawing\n", static_cast<unsigned long long>(wiiu_overlapped));
#if defined(__WIIU__)
                std::printf("[game-thread] %llu host frames waited for a game frame to be due\n", static_cast<unsigned long long>(g_step_waits));
#endif
                rac1::game_thread::report();
                break;
            }
#if defined(__WIIU__)
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
            // (the host's state just taken, no game frame run on it yet: its frame packets' words name bytes that did not come with it - read as this
            // frame's, 4 MB textures of nothing until the memory was over -; the picture on the screen stays)
            const bool state_taken = rac1::mp::net_play_state_taken();
            // (a room's host frame with nothing new to show, or nothing drawn: room_steps above. The picture is made again now and then for what goes over it)
            const bool room = rac1::mp::net_play_stepping() && !rac1::mp::room_menu_ready() && !host_paused;
            const auto room_now = std::chrono::steady_clock::now();
            const bool room_kept = room_steps && room &&
                                   (room_undrawn || (room_ran == 0 && room_now - room_made < std::chrono::milliseconds(rac1_wiiu_over_picture() ? 30 : 100)));
            if (room && !room_kept) rac1_wiiu_picture_of(room_undrawn ? 1 : room_ran == 0 ? 2 : 0);
#else
            constexpr bool state_taken = false, room_kept = false;
#endif
            const bool walk = walk_test || (rac1_wiiu_picture() && !state_taken && !room_kept);
            if (walk) room_made = std::chrono::steady_clock::now();
#else
            const bool walk = walk_test;
#endif
#if defined(__WIIU__)
            static rac1::WiiuSplitMemory split_memory;
            const bool local = walk && rac1::g_split_views == 2 && rac1::g_split_view_hook && rac1::g_split_par_ok &&
                               !boot_active() && !exiting && !ee_thread_suspended();
            // A scene can return to mode 0 with its owner's context still in
            // place. Its last chain is shared. Starting another view here
            // would restore the owner's item slots over player 1's on return.
            const bool pair = local && lw(OV(0x0015f5c4)) == 0 && g_mode_at_update == 0 && !vendor_picture_frame() &&
                              rac1::mp::players_placed(2);
            // A pause begins on a gameplay chain. Keep the last complete TV
            // picture until the menu has its own chain. A player with no menu
            // sees the same frozen background, refreshed once per composite.
            const bool menu_pair = local && lw(OV(0x0015f5c4)) == 3;
            if (menu_pair && g_mode_at_update != 3) continue;
            int slots[4] = {0, 1, 2, 3};
            int passes = pair ? 2 : 1;
            if (menu_pair) {
                passes = 0;
                // The in-memory menu must precede any swapped-in menu layer.
                for (int kind : {1, 2})
                    for (int v = 1; v <= rac1::g_split_views; ++v)
                        if ((g_split_menu_kind_hook ? g_split_menu_kind_hook(v) : 1) == kind) slots[passes++] = v - 1;
            }
            for (int pass = 0; pass < passes; ++pass) {
                const int slot = slots[pass];
                rac1::g_wiiu_view = {slot, menu_pair ? rac1::g_split_views : passes, rac1::g_split_layout, pass == 0, pass + 1 == passes};
#endif
            if (walk) {  // (the Wii U's picture: the frame's chain read by the MRP's chain reader, its 2D drawn by the port)
                // the frame's chain read by the MRP's reader (mrp_chain.h: the 2D, the uploads into the GS's local memory - game state -,
                // the VU1 programs outside the skipped ranges run for the VU1's and the GS registers' state) on its worker thread, joined
                // before the picture (wiiu_gfx.cpp), the next chain and the game's GS transfers; its 2D drawn by mrp_2d_gx2 (MRP_LITE.md,
                // the 2D on mrp_2d). No effects' or program 7's ranges are given (mrp_fx, the seas: not ported yet): those programs' kicks
                // are dropped, as the GS replica's GX2 backend never drew them. (testing: RAC1_WIIU_REPLICA=1 the GS replica walks it, its
                // 2D drawn by gs_draw_gx2, as before; RAC1_WIIU_CHAIN_ASYNC=0 the reading on this thread)
                static const bool replica = std::getenv("RAC1_WIIU_REPLICA") != nullptr && std::atoi(std::getenv("RAC1_WIIU_REPLICA")) != 0;
                static const bool chain_async = std::getenv("RAC1_WIIU_CHAIN_ASYNC") == nullptr || std::atoi(std::getenv("RAC1_WIIU_CHAIN_ASYNC")) != 0;
                // (chain_stage's choice of the chain below, without the MRP's parts: the frame's own, else the one a loop kicked
                // before it flipped the buffers, never one already sent, nothing on a held fade frame)
                rac1::g_world_pass_ranges_on = true;  // (the next updates' world passes noted: their ranges skipped below)
                rac1::gs::Gs& gs = rac1::gs::gs_global();
                if (replica) gs.reset_frame();
                {  // a level change: the textures decoded for the old level forgotten (as prepare does; the chain's reading waited for)
                    static int32_t s_cache_level = INT32_MIN;
                    const int32_t lv = lw(0x0015ed84);
                    if (lv != s_cache_level) {
                        if (s_cache_level != INT32_MIN) {
                            rac1::gs::memory_join();
#if defined(__WIIU__)
                            mrp_chain_memory_forget();
#endif
                            const size_t decoded = rac1::gs::local_memory().clear_caches(), two_d = mrp_2d_clear_caches();
                            std::printf("[caches] level %d -> %d: dropped %zu decoded textures, %zu 2D textures\n", s_cache_level, lv, decoded, two_d);
                        }
                        s_cache_level = lv;
                    }
                }
#if defined(__WIIU__)
                // (a room: this player's own pause menu, map or Vendor while the game goes on, room_menu.h: its updates here, the game's thread idle,
                // on its own bytes; the frame is then made of its chain, and the world's bytes come back below, the picture noted. The skips as the
                // same screen has them in single player)
                bool room_menu = false;
                if (rac1::mp::room_menu_ready() && !ee_thread_suspended() && !exiting && !boot_active()) {
                    mrp_chain_join();
                    rac1::mrp_world_wiiu_wait_ee();
                    render_view_projection_undo();
                    const bool vendor = rac1::mp::room_menu_vendor();
                    g_moby_mrp_skip = s_mrp_skip_mode != 0 && mrp_moby_ready();
                    g_moby_mrp_skip_parts = vendor ? s_mrp_skip_parts & 1u : s_mrp_skip_parts;
                    g_moby_mrp_skip_verify = g_moby_pass_mrp_verify = false;
                    g_moby_pass_mrp = s_moby_pass_mrp_mode != 0 && g_moby_mrp_skip && (g_moby_mrp_skip_parts & 0xf) == 0xf;
                    g_split_shadows_on = false;
                    g_mrp_lod_frame_drawn = true;
                    mrp_shadows_begin_frame(false);
                    mrp_scene_begin_frame();
                    rac1::g_world_pass_ranges.clear();
                    g_moby_upload_chain_first = g_moby_upload_chain_last = 0;
                    rac1::mrpw::scene_begin_update();
                    g_world_chain_forced = false;
                    room_menu = rac1::mp::room_menu_frame();
                    mrp_scene_end_frame();
                    if (room_menu) g_mode_at_update = vendor ? 5 : 3;
                }
                if (!room_menu) rac1::mp::room_menu_world_video();  // (a scene of the world's over an open menu: its textures)
#endif
                const bool fade = ee_thread_suspended() && ee_thread_frame() != rac1::EeVsyncFrame::Scene;
                const bool fade_held = fade && ee_thread_frame() == rac1::EeVsyncFrame::Held;
                const uint32_t idx = lwu(OV(0x001611d0));
                uint32_t start = lwu(OV(0x001611b8) + (idx & 1) * 4), end = lwu(OV(0x001611c0));
                bool prev_chain = false;
                if (end <= start) {
                    prev_chain = true;
                    start = lwu(OV(0x001611b8) + ((idx & 1) ^ 1) * 4);
                    end = lwu(OV(0x001611c4));
                }
                const bool already_kicked = prev_chain && start == g_loop_kicked.start && end == g_loop_kicked.end;
                if (!prev_chain && !fade) g_loop_kicked = KickedChain{};
                mrp_chain_set_used(!replica);  // (mrp_chain_gs_reg: the reader's registers, or the replica's)
#if defined(__WIIU__)
                // Begin the moby frame before mrp_moby_ready() and mrp_chain_start() (matching chain_stage on PC) so that
                // g_frame.active and g_level are updated before the chain worker on Core 0 reads mrp_moby_active().
                mrp_chain_join();
                rac1_wiiu_cycle(g_mode_at_update);  // ((2026-10-30) the cores' timeline: the cycle before closed, this one's start - the chain's reader joined)
                bool wiiu_world_prepared = false;  // (RAC1_WIIU_WORLD_FIRST: done after the sky's capture)
                auto wiiu_world_first = [] {
                    static const bool on = std::getenv("RAC1_WIIU_WORLD_FIRST") == nullptr || std::atoi(std::getenv("RAC1_WIIU_WORLD_FIRST")) != 0;
                    return on;
                };
                auto wiiu_world_prepare_now = [](bool world_on) {  // (the drop shadows' snapshot, the world's prepare: its first half posted)
                    if (world_on && g_mrp_shadows) mrp_shadows_snapshot();
                    else mrp_shadows_clear_snapshot();
                    mrp_world_wiiu_prepare(world_on);
                };
                const bool wiiu_title = boot_active();
                const bool title_view = wiiu_title && mrp_title_view_swap_in();
                mrp_world_wiiu_title(title_view);
                // ((2026-12-28) a machine that shows another player than player 1 - the one that joined a game -: that player's cameras and view block in
                // place for every read of the frame below, player 1's back after them, as around the PC's picture (frame_view_swap). Without it what the
                // game had made for this player's view was drawn from player 1's: ground missing, its own hero out of the picture, grey or black where
                // player 1's camera was in a wall. Not with this player's own menu on the screen: its bytes are in place already)
                rac1::mrp_world_wiiu_wait_ee();
                if (!pass && !room_menu && (room_fix & 1) != 0) rac1::frame_view_swap(true);
                const bool other_view = rac1::mp::players_view_in_place();
                const bool wiiu_flight = exiting && level_exit_loading_screen();
                const bool wiiu_scene = ee_thread_suspended() && ee_thread_frame() == rac1::EeVsyncFrame::Scene;
                int wiiu_mw = 0, wiiu_mh = 0;
                const bool wiiu_movie = movie_hw_shown(wiiu_mw, wiiu_mh) != nullptr;
                // ((2026-12-26) the credits' too, as the PC's fd.vendor_pic: their slide sent whole into the frame every frame of game mode 7)
                const bool wiiu_credits_pic = !wiiu_title && !wiiu_scene && credits_picture_frame() && g_mode_at_update == 7;
                const bool wiiu_room_vendor = room_menu && rac1::mp::room_menu_vendor();  // (their closing frames too: no world's chain in that memory)
                const bool wiiu_vendor_pic = (!wiiu_title && !wiiu_scene && vendor_picture_frame()) || wiiu_credits_pic || wiiu_room_vendor;
                const bool wiiu_menu_mode = (lw(OV(0x0015f5c4)) == 3 && g_mode_at_update == 3) || (room_menu && !wiiu_room_vendor);
                // ((2026-12-26) the Vendor's screens keep their mobys - the screens' frames, the weapon, the Vendor -: left out with the picture before)
                mrp_moby_begin_frame((wiiu_title && !boot_in_title() && !wiiu_flight) || (exiting && !wiiu_flight) || wiiu_movie || fade || (wiiu_vendor_pic && replica),
                                     wiiu_menu_mode, wiiu_title && mrp_title_menu_drawn());
                // (a frame of the game's main loop, whose drawing the next game frames may run beside: WiiuPend::plain)
                const bool wiiu_plain = !room_menu && !replica && !fade && !ee_thread_suspended() && (!boot_active() || boot_in_title()) && !exiting && !wiiu_movie &&
                                        !(lw(OV(0x0015f5c4)) == 3 && g_mode_at_update == 3) && !vendor_picture_frame() &&
                                        !(credits_picture_frame() && g_mode_at_update == 7);
                // ((2026-12-26) any other's: the next update only once it is drawn, its chain read where it lies - MrpChainInput::still; its
                // update waits for the reading, game_frames. Not with the title's view put back below, a write. RAC1_WIIU_CHAIN_STILL=0: copied)
                static const bool chain_still = std::getenv("RAC1_WIIU_CHAIN_STILL") == nullptr || std::atoi(std::getenv("RAC1_WIIU_CHAIN_STILL")) != 0;
                const bool wiiu_still = chain_still && chain_async && !(wiiu_gt_on && wiiu_plain) && !title_view && !other_view;
                // ((2026-12-30) a plain frame's too: the copy was 1.5 to 2 ms a frame with the effects about, and the drawing waited for what comes after it.
                // The updates beside it write the other packet buffer; what may write over anything it names waits for the reading (mrp_chain_let_go))
                const bool wiiu_place = !pair && mrp_chain_place_mode() != 0 && chain_async && wiiu_gt_on && wiiu_plain && !title_view;
                if (!fade_held && !already_kicked && start != 0 && end > start && !wiiu_movie) {
#else
                if (!fade_held && !already_kicked && start != 0 && end > start) {
#endif
                    // (as chain_stage: the mobys whose skinning was skipped have no vertex data in the chain, their parts' bytes
                    // are older ones the VIF would take for codes - this frame's ranges, or the ones noted when the chain is walked again)
                    std::vector<rac1::gs::Gs::SkipRange> skips;
                    // (testing, RAC1_WIIU_SHADOW_SKIP=0: the drop shadows' range read as any other)
                    static const bool shadow_skip = std::getenv("RAC1_WIIU_SHADOW_SKIP") == nullptr || std::atoi(std::getenv("RAC1_WIIU_SHADOW_SKIP")) != 0;
                    if (shadow_skip && !prev_chain && !fade && mrp_moby_ready() && !(lw(OV(0x0015f5c4)) == 3 && g_mode_at_update == 3)) {
                        // (the MRP's mobys: the drop shadows' tags walked but not processed, as chain_stage does - the MRP-lite
                        // draws no drop shadows yet, MRP_LITE.md phase 5)
                        rac1::gs::Gs::SkipRange r;
                        if (mrp_shadows_chain(r.first, r.last)) skips.push_back(std::move(r));
                    }
#if defined(__WIIU__)
                    if (!prev_chain && g_moby_mrp_skip && (g_moby_mrp_skip_parts & 9) == 1 && !g_moby_mrp_skip_verify) {
                        moby_skips_note(start, end, nullptr);  // (the Vendor's screens': their ranges marked below, noted for the chain walked again)
                    } else
#endif
                    if (!prev_chain && g_moby_mrp_skip && (g_moby_mrp_skip_parts & 8) && !g_moby_mrp_skip_verify) {
                        moby_skips_note(start, end, &skips);
                    } else if (g_moby_skips_memo.start == start && g_moby_skips_memo.end == end && !g_moby_skips_memo.ranges.empty() &&
                               g_moby_skips_memo.hash == (g_moby_skips_memo.tags ? chain_tags_hash(start, end, g_moby_skips_memo.ranges) : chain_bytes_hash(start, end))) {
                        skips.insert(skips.end(), g_moby_skips_memo.ranges.begin(), g_moby_skips_memo.ranges.end());
                    }
                    // (the world: the passes' ranges skipped, their 3D and their textures' uploads, as with the MRP's world)
                    uint32_t world_first = 0;  // (the first world pass's tag: the reader keeps the GS registers there for the world's backend)
                    if (!prev_chain && !fade)
                        for (const auto& [first, last] : rac1::g_world_pass_ranges) {
                            rac1::gs::Gs::SkipRange r;
                            r.first = first;
                            r.last = last - 16;
                            if (world_first == 0 || first < world_first) world_first = first;
                            skips.push_back(std::move(r));
                        }
                    if (replica) {
                        if (!skips.empty()) gs.set_chain_skips(std::move(skips));
#if defined(__WIIU__)
                        if (!prev_chain && !wiiu_menu_mode) {
                            if (auto layers = render_view_layers(); !layers.empty()) gs.set_chain_layers(std::move(layers));
                            if (const auto notes = render_view_hud_notes(); !notes.empty()) {
                                std::vector<rac1::gs::Gs::HudRange> hr;
                                hr.reserve(notes.size());
                                for (const HudNote& n : notes) hr.push_back({n.first, n.last, n.side});
                                gs.set_chain_hud(std::move(hr));
                            }
                        }
#endif
                        gs.set_screen_area(0, 0, 0);
                        gs.vif1_chain(start, end);
                    } else {
                        MrpChainInput ci;
                        ci.start = start;
                        ci.end = end;
                        for (const rac1::gs::Gs::SkipRange& r : skips)
                            ci.skips.push_back(MrpChainInput::Skip{r.first, r.last, static_cast<uint32_t>(r.mscals.size()), r.host_3d, r.moby, true});
                        ci.regs_tag = world_first;
#if defined(__WIIU__)
                        ci.still = wiiu_still || wiiu_place;
                        if (!prev_chain && !wiiu_menu_mode) {
                            if (auto layers = render_view_layers(); !layers.empty()) ci.layers = std::move(layers);
                            if (const auto notes = render_view_hud_notes(); !notes.empty()) {
                                ci.hud.reserve(notes.size());
                                for (const HudNote& n : notes) ci.hud.push_back({n.first, n.last, n.side});
                            }
                        }
                        if (wiiu_vendor_pic) {
                            const bool bare = g_moby_mrp_skip && (g_moby_mrp_skip_parts & 1) != 0 && !g_moby_mrp_skip_verify;  // (no vertices in their chains)
                            for (MrpChainInput::Skip& s : ci.skips)
                                if (s.moby) {
                                    s.dry = false;
                                    s.bare = bare;
                                }
                            // ((2026-12-26) as the PC's chain stage: the game builds these mobys' GS work, their ranges mark where the MRP's go in
                            // the chain's order - after the picture put back - and their kicks' filter, which the panels' 2D takes)
                            if (!prev_chain && mrp_moby_active() && (!g_moby_mrp_skip || (g_moby_mrp_skip_parts & 8) == 0))
                                for (const MrpMoby& m : mrp_scene().mobys)
                                    if (m.chain_end > m.chain_begin)
                                        ci.skips.push_back(MrpChainInput::Skip{m.chain_begin, m.chain_end - 1, 0, m.rt ? m.moby : 0u, true, false, bare});
                            // ((2026-12-26) the picture its screens stored and put back: a type-7 primitive at its place in the 2D, as on the PC)
                            const uint32_t fr = lwu(0x0013cf20);
                            ci.scr_bp = (fr & 0x1ff) * 32;
                            ci.scr_bw = (fr >> 16) & 0x3f;
                            ci.scr_h = lhu(0x001518d2);
                            ci.scr_read = wiiu_credits_pic;  // (the credits' slide is the game's own picture: read from where it was sent)
                        }
                        // (the MRP sky, mrp_world_sky.inc: its range walked in EE memory before the reader starts - their VU1 programs never
                        // run at once -, for mrp_world_wiiu_prepare)
                        mrp_chain_join();  // (the frame before's reading - waited for by the start anyway: not the sky's time)
                        const bool wiiu_fx_world_on = !wiiu_movie && (wiiu_flight || ((wiiu_title ? boot_in_title() : !wiiu_menu_mode) && !exiting)) && !fade && !wiiu_vendor_pic;
                        if (!prev_chain && wiiu_fx_world_on) {
                            std::vector<int> no_subs;
                            mrp_fx_chain_ranges(true, no_subs, ci.fx, ci.vu7);
                            // ((2026-10-31) program 7's batches in the draw lists' ranges kept as the program finds them, drawn from their
                            // input (mrp_fx_wiiu_prepare's program 7 path), as the PC does: their kicks no longer made into primitives - nor
                            // their textures looked up - on the chain's reader (Novalis' water: ~35 batches, ~4 ms of the reader's ~18 a
                            // frame on the console). RAC1_WIIU_SEAS_BATCH=0: as before, the kicks drawn (the prim lists' fx ranges) or dropped)
                            static const bool seas_batch = [] {
                                const char* e = std::getenv("RAC1_WIIU_SEAS_BATCH");
                                return e == nullptr || std::atoi(e) != 0;
                            }();
                            if (seas_batch && !ci.vu7.empty()) {
                                ci.vu7_hash = kMrpVu7Hash;
                                ci.vu7_kind = kMrpFxVu7;
                            }
                        }
                        const auto ts = std::chrono::steady_clock::now();
                        // (a room's own menu, map or Vendor: the sky is the world's, whose update ran before them, and would hide the picture kept under them)
                        static uint64_t sky_of = ~0ull;  // (the game frame the last picture was made of)
                        if (std::exchange(sky_of, game_frame) == game_frame && !pass) mrp_world_wiiu_sky_again();
                        mrp_world_wiiu_sky_capture(!prev_chain && !fade && !room_menu);
                        const auto tc0 = std::chrono::steady_clock::now();
                        rac1_wiiu_time(3, std::chrono::duration<double, std::milli>(tc0 - ts).count());
                        // ((2026-11-03) RAC1_WIIU_WORLD_FIRST, default 1: the world's prepare here, right after the sky's capture it reads -
                        // before the chain's start, the mobys' skips and prepare -: its first half starts on core 2 ~3-4 ms sooner, and so its
                        // second half and the game thread behind it. It reads the frame before's GS registers and its own copies alone)
                        if (wiiu_world_first()) {
                            wiiu_world_prepare_now(!wiiu_movie && (wiiu_flight || ((wiiu_title ? boot_in_title() : !wiiu_menu_mode) && !exiting)) && !fade && !wiiu_vendor_pic);
                            wiiu_world_prepared = true;
                        }
                        const auto tc = std::chrono::steady_clock::now();
#endif
                        mrp_chain_start(std::move(ci), chain_async);
#if defined(__WIIU__)
                        rac1::ctl::mark(rac1::ctl::kChainKick);
                        rac1_wiiu_time(0, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tc).count());
#endif
                    }
                } else if (!replica) {
                    mrp_chain_clear();
                }
                if (replica) {
                    gs_prims_dump(gs.primitives(), game_frame);  // (testing)
                } else if (std::getenv("RAC1_GS_PRIMDUMP") != nullptr || std::getenv("RAC1_WIIU_REGS_LOG") != nullptr) {
                    mrp_chain_join();
                    gs_prims_dump(mrp_chain_frame().prims, game_frame);  // (testing)
                    // (testing, RAC1_WIIU_REGS_LOG=1: every 60 game frames the GS registers the reader had at the first world pass - those
                    // the Wii U's world backend takes -, and FOGCOL at the chain's end - the mobys')
                    const MrpChainFrame& cf = mrp_chain_frame();
                    if (std::getenv("RAC1_WIIU_REGS_LOG") != nullptr && game_frame % 60 == 0)
                        std::printf("[chain] game frame %llu: GS registers at the world passes (%s): TEST_1 %llx ALPHA_1 %llx ZBUF_1 %llx PRMODECONT %llx TEXA %llx FBA_1 %llx "
                                    "FOGCOL %llx; at the chain's end FOGCOL %llx\n",
                                    static_cast<unsigned long long>(game_frame), cf.regs_at_ok ? "kept" : "not met", static_cast<unsigned long long>(cf.regs_at[0x47]),
                                    static_cast<unsigned long long>(cf.regs_at[0x42]), static_cast<unsigned long long>(cf.regs_at[0x4e]),
                                    static_cast<unsigned long long>(cf.regs_at[0x1a]), static_cast<unsigned long long>(cf.regs_at[0x3b]),
                                    static_cast<unsigned long long>(cf.regs_at[0x4a]), static_cast<unsigned long long>(cf.regs_at[0x3d]),
                                    static_cast<unsigned long long>(mrp_chain_gs_reg(0x3d)));
                }
                static const bool build_log = std::getenv("RAC1_WIIU_2D_BUILD_LOG") != nullptr;
                if (build_log && !replica && game_frame % 20 == 0) {
                    // (testing, RAC1_WIIU_2D_BUILD_LOG=1, any host: the Wii U's 2D build of the frame read - mrp2d::build, as mrp_2d_gx2 makes it
                    // for the TV's 1280 x 720, the game's frame in a 4:3 area - and its counts every 20 game frames)
                    mrp_chain_join();
                    rac1::gs::Viewport tv;
                    tv.h = 720;
                    tv.w = 960;
                    tv.x = 160;
                    tv.screen_fbp = static_cast<int>(lwu(0x0013cf20) & 0x1ff);
                    tv.skip_fbp = fade ? tv.screen_fbp : -1;
                    tv.sprite_clamp = true;
                    tv.hide_edge_slivers = true;
                    static rac1::mrp2d::Built bt;
                    rac1::mrp2d::BuildOptions bo;
                    bo.drop_gif_3d = true;
                    rac1::mrp2d::build(mrp_chain_frame(), 1280, 720, static_cast<float>(lhu(0x001518d0)), static_cast<float>(lhu(0x001518d2)), nullptr, tv, 0, SIZE_MAX, bt, bo);
                    size_t runs = 0, rt_runs = 0, alone = 0, other = 0;
                    for (const rac1::mrp2d::Item& it : bt.items) {
                        if (it.kind != rac1::mrp2d::Item::kDraw) ++other;
                        else if (it.alone) ++alone;
                        else if (it.key.to_rt) ++rt_runs;
                        else ++runs;
                    }
                    std::printf("[2d-build] game frame %llu: %u primitives, %u in runs (%zu on the screen, %zu into targets, %zu reading the screen, %zu other), %zu vertices; left out:",
                                static_cast<unsigned long long>(game_frame), bt.prims, bt.drawn, runs, rt_runs, alone, other, bt.verts.size());
                    for (int k = 0; k < rac1::mrp2d::kSkN; ++k)
                        if (bt.skipped[k] != 0) std::printf(" %d:%u", k, bt.skipped[k]);
                    std::printf("\n");
                }
                if (walk_test && game_frame % 300 < 2) {  // (testing: the heap in use, a leak shows)
                    const struct mallinfo mi = mallinfo();
                    std::printf("[heap] game frame %llu: %d KB in use, %d KB in mapped blocks\n", static_cast<unsigned long long>(game_frame), mi.uordblks / 1024, mi.hblkhd / 1024);
                }
#if !defined(__WIIU__)  // (kept: the picture may be made of the same step again; each step clears them before its drawing)
                rac1::g_world_pass_ranges.clear();
#endif
#if defined(__WIIU__)
                {  // the MRP's mobys (ports/wiiu/game/mrp_moby_gx2.h): the frame prepared for the picture (begin_frame ran before mrp_chain_start)
                    rac1::gs::Viewport mgv;
                    // the MRP world's ties / shrubs (ports/wiiu/game/mrp_world_gx2.h): the host-made static path's frame, on a frame
                    // whose world is drawn (mrp_world_begin_frame_async's condition on the PC). ((2026-11-02) before the mobys': its first
                    // half then runs on the game thread's idle core meanwhile, RAC1_WIIU_HEAD_CORE)
                    const auto tm0 = std::chrono::steady_clock::now();
                    const bool wiiu_world_on = !wiiu_movie && (wiiu_flight || ((wiiu_title ? boot_in_title() : !wiiu_menu_mode) && !exiting)) && !fade && !wiiu_vendor_pic;
                    if (!wiiu_world_prepared) wiiu_world_prepare_now(wiiu_world_on);
                    const auto tm1 = std::chrono::steady_clock::now();
                    rac1_wiiu_time(2, std::chrono::duration<double, std::milli>(tm1 - tm0).count());
                    if (mrp_moby_active()) mrp_moby_prepare(&mgv);
                    // ((2026-11-09) the EE reads the workers make on their cores meanwhile - the chain's copy, the world's prepare's
                    // reads -: done before anything here or the game's update can write EE memory.
                    // ((2026-12-26) not waited for here when the next host frame runs a plain update beside this frame's drawing: the game
                    // stood still for the copy up to 1.7 ms a host frame, and near 60 updates a second each of them is worth ten - a host
                    // frame is the time the game stands still / (1 - an update's time / 16.7). The world's reads are waited for on the game's
                    // thread as it starts; the copy by the game's flip and by a second update: game_frames. The title's view put back
                    // below is a write)
                    // ((2026-12-29) nor for another player's view, put back below: the world's reads take its cameras, the chain names none of
                    // their bytes, and the copy, a millisecond of it, goes on. RAC1_WIIU_CHAIN_LIVE=2 finds none changed after it but the packet
                    // buffer's first words as the game turns it over, which mrp_chain_buffer_taken waits for)
                    const bool beside = wiiu_gt_on && wiiu_plain && !title_view && mrp_chain_live_mode() == 1;
                    if (!beside && !wiiu_still) mrp_chain_wait_captured();
                    if (!beside || other_view) rac1::mrp_world_wiiu_wait_ee();
                    rac1::ctl::mark(rac1::ctl::kPrepEnd);
                    rac1_wiiu_time(1, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tm1).count());
                }
                const int screen_fbp = static_cast<int>(lwu(0x0013cf20) & 0x1ff);
                // ((2026-12-26) what is under a frame with no world of its own, wiiu_gfx.cpp's Back: a fade over the picture shown, the pause menu
                // over the frame it opened on, the Vendor's screens over the one they stored - their Scene frame, kept when drawn)
                const int back = wiiu_movie ? 0 : fade ? 3 : wiiu_title ? 0 : wiiu_menu_mode ? 1 : wiiu_vendor_pic ? 2 : wiiu_scene ? 4 : 0;
                // (the menu's render targets: the pages from the z buffer's up, as the PC's Viewport::rt_min_fbp - one nothing samples, an empty slot's
                // item, is no picture on the screen either)
                const int menu_fbp = wiiu_menu_mode ? static_cast<int>((lwu(0x0015ee88) & 0x003fffffu) >> 13) : -1;
                rac1_wiiu_picture_frame(replica ? &gs : nullptr, static_cast<float>(lhu(0x001518d0)), static_cast<float>(lhu(0x001518d2)), screen_fbp, fade ? screen_fbp : -1,
                                        game_frame, back, menu_fbp, mrp_moby_active() && !wiiu_movie && !fade && !wiiu_menu_mode && !wiiu_title);
                if (title_view) {
                    mrp_title_view_swap_out();
                }
                if (!pass && other_view) rac1::frame_view_swap(false);
                if (pass) {
                    mrp_chain_wait_captured();
                    rac1::mrp_world_wiiu_wait_ee();
                    if (menu_pair) {
                        if (g_split_menu_kind_hook && g_split_menu_kind_hook(slot + 1) == 2) g_split_menu_layer_hook(slot + 1, false);
                    } else {
                        rac1::g_split_view_hook(slot + 1, false);
                        rac1::g_split_view_hook(0, false);
                        split_memory.restore();
                    }
                }
                if (pass + 1 < passes) {
                    const int next = slots[pass + 1] + 1;
                    static const bool measure = std::getenv("RAC1_WIIU_TIMING") && std::atoi(std::getenv("RAC1_WIIU_TIMING"));
                    double draw_ms = 0;
                    auto extra = [&] {
                        if (menu_pair && (!g_split_menu_kind_hook || g_split_menu_kind_hook(next) != 2)) return;
                        rac1::mrp_world_wiiu_wait_ee();
                        mrp_chain_wait_captured();
                        const auto t0 = std::chrono::steady_clock::now();
                        render_view_projection_undo();
                        mrp_shadows_begin_frame(g_split_shadows_on);
                        mrp_scene_begin_frame();
                        rac1::g_world_pass_ranges.clear();
                        g_moby_upload_chain_first = g_moby_upload_chain_last = 0;
                        rac1::mrpw::scene_begin_update();
                        if (menu_pair) g_split_menu_layer_hook(next, true);
                        else {
                            split_memory.save();
                            rac1::g_split_view_hook(next, true);
                        }
                        mrp_scene_end_frame();
                        if (measure) draw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    };
                    // Consume this view's native lists before preparing the
                    // next. Core 2 can build its packets alongside the draw.
                    if (wiiu_gt_on && pair) rac1::game_thread::run_async(extra, false);
                    wiiu_gfx_frame();
                    if (wiiu_gt_on && pair) rac1::game_thread::finish();
                    else extra();
                    if (measure && pair) {
                        static unsigned pictures = 0;
                        static uint64_t start = 0;
                        static double total = 0;
                        if (!pictures) start = game_frame;
                        total += draw_ms;
                        if (++pictures == 120) {
                            std::printf("[split] 120 pairs on steps %llu..%llu, extra render %.2f ms/pair, layout %d\n",
                                        static_cast<unsigned long long>(start), static_cast<unsigned long long>(game_frame), total / pictures, rac1::g_split_layout);
                            pictures = 0;
                            total = 0;
                        }
                    }
                    continue;
                }
                if (room_menu) {  // (its chain read, its mobys taken: the world's bytes back for the update beside its drawing)
                    render_view_projection_undo();
                    rac1::mp::room_menu_frame_end();
                }
#endif
                if (wiiu_gt_on) {  // (the game thread's switch: the frame drawn by the next host frame, beside its game frames - wiiu_pend)
                    int mw = 0, mh = 0;
                    wiiu_pend.on = true;
                    wiiu_pend.plain = !replica && !fade && !ee_thread_suspended() && (!boot_active() || boot_in_title()) && !exiting && movie_hw_shown(mw, mh) == nullptr &&
                                      !(lw(OV(0x0015f5c4)) == 3 && g_mode_at_update == 3) && !vendor_picture_frame() &&
                                      !(credits_picture_frame() && g_mode_at_update == 7);
                    wiiu_pend.level = lw(0x0015ed84);
                }
            }
#if defined(__WIIU__)
            }
#endif
            if (!wiiu_pend.on) {
#if defined(__WIIU__)
                if (state_taken || room_kept) std::this_thread::sleep_for(std::chrono::microseconds(room_kept ? 200 : 1000));
                else if (!rac1_wiiu_frame()) break;  // (the HOME menu's closing)
#endif
            }
            if (realtime_test && steps == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));  // (ahead of the clock: no busy loop)
            continue;
        }
#else
        if (!overlap) game_frames();
#endif
        // a host frame that ran no game frame (it came sooner than 1/60 s: a jitter in the host's timing, a faster display)
        // shows nothing new: not prepared nor drawn again (the picture on the screen stays), the host waits for the next game
        // frame instead. A frame prepared twice without the game's update between went wrong: the projection's widening
        // (undone before each update, render_view_projection_undo) applied twice - the title's scene drawn in a wrong view,
        // its menu's frames gone, for that one frame (a flicker, on Windows above all)
        if (steps == 0 && !host_paused && (!headless || realtime_test)) {  // (RAC1_REALTIME: as a window does)
            const double wait_s = std::max(0.0, 0.5 - game_time) / 60.0;  // (the next game frame is due when game_time reaches 0.5)
            {  // (the debug menu's profiler: not a frame - the wait is the frame's that is being recorded, at its cap)
                RAC1_PROF_ZONE(kPacing);
                std::this_thread::sleep_for(std::chrono::duration<double>(std::max(wait_s, 0.001)));
            }
            rac1::prof::frame_hold();
            fprof.end_frame();
            continue;
        }

        LevelLoader::legacy_level_ensure();  // (a legacy renderer chosen since the level's load: its copy of the level now)
        // the game's threads (this one, the GS chain's and the MRP world's workers, the GL driver's) given a higher
        // priority by rtkit (nice -10, host_priority.h) once they exist (the workers start with the first frames), off this thread
        static int prio_stage = 0;
        if (prio_stage < 2 && frame >= (prio_stage == 0 ? 120u : 600u) && rac1::host_priority_enabled() && ++prio_stage != 0)
            std::thread([] { std::fprintf(stderr, "[priority] %d threads at nice -10\n", rac1::host_priority_raise_all(-10)); }).detach();
        if (std::getenv("RAC1_VIEW_HERO_FRONT")) {  // debug: a close look at the hero's face
            const uint32_t hero = lwu(OV(0x0015ffd8));
            const glm::vec3 hp(lwc1(hero + 0x10), lwc1(hero + 0x14), lwc1(hero + 0x18) + 0.75f);
            const glm::vec3 fwd(lwc1(hero + 0xc0), lwc1(hero + 0xc4), 0.0f);
            g_view_debug = true;
            g_view_debug_at = hp;
            const float ang = std::getenv("RAC1_VIEW_ANGLE") ? std::atof(std::getenv("RAC1_VIEW_ANGLE")) : 0.0f;
            const glm::vec3 f = glm::normalize(fwd);
            const glm::vec3 side(-f.y, f.x, 0.0f);
            const float dist = std::getenv("RAC1_VIEW_DIST") ? std::atof(std::getenv("RAC1_VIEW_DIST")) : 1.3f;
            g_view_debug_eye = hp + (f * std::cos(ang) + side * std::sin(ang)) * dist + glm::vec3(0.0f, 0.0f, 0.15f);
        }
        if (const char* vm = std::getenv("RAC1_VIEW_MOBY"); vm != nullptr && !exiting && !ee_thread_suspended() && lw(OV(0x0015f5c4)) == 0) {
            // testing: "<class>@<frame>,<distance>/..": from that frame the host view on the first live moby of the class, wherever it
            // goes, the hero put beside it every 20 frames (the game draws only what is near its own camera)
            int cls = -1;
            unsigned long long from = 0;
            float dist = 4.0f;
            for (const char* e = vm; e != nullptr; e = std::strchr(e, '/') != nullptr ? std::strchr(e, '/') + 1 : nullptr) {
                int c = -1;
                unsigned long long f = 0;
                float d = 4.0f;
                if (std::sscanf(e, "%d@%llu,%f", &c, &f, &d) >= 2 && frame >= f) cls = c, from = f, dist = d;
            }
            for (uint32_t m = lwu(OV(0x0015ffd8)); cls >= 0 && m <= lwu(OV(0x0015ffe0)) && lbu(m + 0x20) != 0xff; m += 0x100) {
                if (lh(m + 0xa6) != cls || static_cast<int8_t>(lbu(m + 0x20)) < 0) continue;
                const glm::vec3 at(lwc1(m + 0x10), lwc1(m + 0x14), lwc1(m + 0x18));
                if ((frame - from) % 20 == 0) {
                    const uint32_t buf = ee_stack_alloc(0x20);
                    swc1(buf, at.x - 0.8f * dist);
                    swc1(buf + 4, at.y);
                    swc1(buf + 8, at.z + 1.0f);
                    swc1(buf + 0xc, 0.0f);
                    sw(buf + 0x10, 0);
                    sw(buf + 0x14, 0);
                    swc1(buf + 0x18, 0.0f);
                    sw(buf + 0x1c, 0);
                    rac1::hero_place(buf, buf + 0x10, -1, 1);
                    ee_stack_free(0x20);
                }
                if (frame == from) std::printf("[view-moby] class %d at %.1f %.1f %.1f, frame %llu\n", cls, at.x, at.y, at.z, from);
                g_view_debug = true;
                g_view_debug_at = at + glm::vec3(0.0f, 0.0f, 0.12f * dist);
                g_view_debug_eye = at + glm::vec3(0.55f, -0.75f, 0.45f) * dist;
                break;
            }
        }
        if (const char* va = std::getenv("RAC1_VIEW_AT")) {  // testing: a fixed host view "ex,ey,ez,ax,ay,az" (eye, target)
            float e[6] = {};
            if (std::sscanf(va, "%f,%f,%f,%f,%f,%f", &e[0], &e[1], &e[2], &e[3], &e[4], &e[5]) == 6) {
                g_view_debug = true;
                g_view_debug_eye = glm::vec3(e[0], e[1], e[2]);
                g_view_debug_at = glm::vec3(e[3], e[4], e[5]);
            }
        }
        int w, h;
        fprof.mark(0);
        // A private pause may prepare two pictures for one game frame.
        // Session commands (including card I/O) belong to the world alone.
        bool world_prepared = false;
        auto world_hooks = [&] {
            if (world_prepared) return;
            world_prepared = true;
            // testing: RAC1_SESSION_TWIN (the open engine's twin run: game/enhance/twin.h)
            if (!exiting && !ee_thread_suspended()) {
                rac1::twin_frame(frame);
                if (!rac1::g_session_steps) rac1::session_frame(frame);  // (a session's unloads and tests: nothing unless a session's memory is on)
                rac1::world_probe_frame(frame);  // (testing: RAC1_COLL_PROBE, the collision probed on a grid)
                rac1::lvd::registry_verify_frame(frame);  // (debugging: RAC1_LD_VERIFY, the native level registries against the EE tables)
            }
        };
        auto prepare = [&](FrameDraw& fd, bool snapshot) {
            fd.read_at = read_at;
            RAC1_PROF_ZONE(kPrepare);
            {  // a level change: the textures decoded for the old level forgotten (the chain's walk and the drawing idle here)
                static int32_t s_cache_level = INT32_MIN;
                const int32_t lv = lw(0x0015ed84);
                if (lv != s_cache_level) {
                    if (s_cache_level != INT32_MIN) {
                        rac1::gs::memory_join();
                        const size_t decoded = rac1::gs::local_memory().clear_caches();
                        const size_t two_d = mrp_2d_clear_caches(), atlas = mrp_fx_clear_caches(), replica = rac1::gs::draw_clear_caches();
                        long rss_kb = 0;
                        if (FILE* st = std::fopen("/proc/self/statm", "r")) {
                            long pages = 0, res = 0;
                            if (std::fscanf(st, "%ld %ld", &pages, &res) == 2) rss_kb = res * 4;
                            std::fclose(st);
                        }
                        std::printf("[caches] level %d -> %d: dropped %zu decoded textures, %zu 2D textures, %zu effects atlas layers, %zu GS replica textures (RSS %ld MB)\n",
                                    s_cache_level, lv, decoded, two_d, atlas, replica, rss_kb / 1024);
                    }
                    s_cache_level = lv;
                }
            }
            glfwGetFramebufferSize(window, &fd.w, &fd.h);
            if (test_zero_fb(frame)) fd.w = fd.h = 0;  // (testing: RAC1_TEST_ZERO_FB with raw)
            // (local split screen with two views, testing: a play frame is prepared and drawn at the view's own size, the
            // window's width and half its height, so its projection and 2D are a 2:1 view's (the HUD whole, the 3D widened);
            // the host composes the halves. The same tests as the split's own below, from the state the flags are made of;
            // in a scene (game mode 2, 6) the frame is one, whole. multi-hero-n.md 12.14)
            fd.split_half = false;
            if (rac1::g_split_views == 2 && rac1::g_split_view_hook != nullptr && fd.h >= 2 &&
                lw(OV(0x0015f5c4)) == 0 && g_mode_at_update != 3 && !boot_active() && !exiting && !ee_thread_suspended() &&
                !vendor_picture_frame()) {
                int mw1 = 0, mh1 = 0;
                if (movie_hw_shown(mw1, mh1) == nullptr && rac1::g_split_layout != 2) {
                    // (top and bottom: the window's width, half its height; side by side, G3: half its width, its height)
                    if (rac1::g_split_layout == 0) fd.w /= 2;
                    else fd.h /= 2;
                    fd.split_half = true;
                }
            }
            // (the pause menu: the same for its frames. The one it opens in is the gameplay's chain with the mode already 3: no view
            // can be drawn from it but player 1's, so the last composed picture stays, which the menu then has behind it)
            fd.split_menu = fd.split_hold = false;
            if (rac1::g_split_views >= 2 && rac1::g_split_view_hook != nullptr && fd.w >= 2 && fd.h >= 2 && lw(OV(0x0015f5c4)) == 3 &&
                !boot_active() && !exiting && last_shown.valid() && last_shown.w == fd.w && last_shown.h == fd.h) {
                if (g_mode_at_update == 3) fd.split_menu = true;
                else fd.split_hold = !ee_thread_suspended();
                if (fd.split_menu && rac1::g_split_views == 2 && rac1::g_split_layout != 2) {
                    if (rac1::g_split_layout == 0) fd.w /= 2;
                    else fd.h /= 2;
                }
            }
            w = fd.w;
            h = fd.h;
            fd.vx = 0, fd.vy = 0, fd.vw = fd.w, fd.vh = fd.h;
            render_view_rect(fd.w, fd.h, fd.vx, fd.vy, fd.vw, fd.vh);
            if (fd.w > 0 && fd.h > 0) {  // (the menus' mouse: where the frame is in the window)
                const float iw = 1.0f / static_cast<float>(fd.w), ih = 1.0f / static_cast<float>(fd.h);
                float at[4] = {static_cast<float>(fd.vx) * iw, static_cast<float>(fd.vy) * ih, static_cast<float>(fd.vw) * iw, static_cast<float>(fd.vh) * ih};
                float xscale = 1.0f / g_view_widen;
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
                rac1::mp::page_place(at, xscale);  // (beside the players' tiles)
#endif
                rac1::menu_pointer::view(at[0], at[1], at[2], at[3], xscale, static_cast<float>(lw(0x0013e504)));
            }
            render_view_projection(fd.w, fd.h);  // the debug menu's fov / widescreen on the game's projection
            // the full-screen menu (mode 3) draws no world: its background is the frame captured
            // when it opened (0x2a0f18, uploaded back each frame by 0x2a0fc8), here the host's last
            // world frame; its mobys (the menu's moby list) are drawn over it
            // and the frame's packets are the menu's: the update began in mode 3 (the frame Start opens the menu
            // in is the gameplay frame's chain: drawn as one, not as a menu frame - that was a frame of partial pictures)
            fd.menu_mode = lw(OV(0x0015f5c4)) == 3 && g_mode_at_update == 3;
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
            fd.menu_mode = fd.menu_mode || (rac1::mp::room_menu_in() && !rac1::mp::room_vendor_in());  // (its closing frame too: its memory has no world's chain)
#endif
            fd.movie_pic = movie_hw_shown(fd.mw, fd.mh);
            // (free mode, F7 part 5, docs/multiplayer-modes.md 15.17: a movie that belongs to another player of the room is not shown
            // here. The frame stays a movie's for everything else (no world chain is walked: the game in game mode 1 builds none, and
            // drawing one would write the GS's local memory the movie's end stores back into the game's memory), only its picture is
            // the last one of the world, held)
#ifdef RAC1_DEVTOOLS
            fd.movie_hold = fd.movie_pic != nullptr && !rac1::mp::players_movie_mine();
#endif
            // the boot (its own image): the host's level data is not loaded (the title's scene draws
            // its mobys through the original pass; its ties, shrubs and sky: see title_scene_draw)
            fd.title = boot_active();
            fd.title_menu = fd.title && mrp_title_menu_drawn();
            fd.exiting = exiting;
            fd.story = exiting && level_exit_in_story();
            fd.flight = exiting && level_exit_loading_screen();
            fd.frame = frame;
            render_view_extrap_step(frame);  // (the frame extrapolation's step: the view's and the mobys' history, when it is on)
            fd.level = lw(0x0015ed84);
            fd.scene = ee_thread_suspended() && ee_thread_frame() == rac1::EeVsyncFrame::Scene;
            fd.fade = ee_thread_suspended() && !fd.scene;
            fd.fade_held = fd.fade && ee_thread_frame() == rac1::EeVsyncFrame::Held;
            // (the credits' slides too: the whole picture sent into the frame each frame, 0x1fc558; from their first own frame on)
            fd.vendor_pic = !fd.title && !fd.scene && (vendor_picture_frame() || (credits_picture_frame() && g_mode_at_update == 7));
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
            fd.room_vendor = rac1::mp::room_vendor_in();
            fd.vendor_pic = fd.vendor_pic || fd.room_vendor;
#endif
            const bool fade = fd.fade;
            const bool menu_mode = fd.menu_mode, title = fd.title;
            const std::vector<uint8_t>* movie_pic = fd.movie_pic;
            uint32_t chain_start_r = 0, chain_end_r = 0;
            // the game's own GS packets of the frame (its DMA chain in the packet buffer: the 2D, the texture uploads) on the GS subset,
            // drawn over the 3D
            auto chain_stage = [&]() {
                RAC1_PROF_ZONE(kChainCapture);
                rac1::gs::memory_join();  // (the previous chain's run ended)
                rac1::gs::Gs& gs = rac1::gs::gs_global();
                gs.reset_frame();
                moby_gpu_begin_frame();
                // the MRP: the level's assets, whether it draws this frame's mobys (not the boot's
                // title before its loop (its scene's mobys are the MRP's), the level exit's loops, a movie: those keep the faithful pass)
                mrp_moby_begin_frame((title && !boot_in_title() && !fd.flight) || (exiting && !fd.flight) || movie_pic != nullptr || fade || (fd.vendor_pic && !mrp_chain_wanted()), menu_mode, fd.title_menu);
                const uint32_t idx = lwu(OV(0x001611d0));
                uint32_t start = lwu(OV(0x001611b8) + (idx & 1) * 4), end = lwu(OV(0x001611c0));
                // a loop that kicks its frame's chain (0x2a08c8, not ported) before it flips the buffers
                // (0x2a0858: the chain's end kept at 0x1611c4), e.g. the exit's cards: the chain kicked
                bool prev_chain = false;  // (the chain of the frame before: not this frame's scene)
                if (end <= start) {
                    prev_chain = true;
                    start = lwu(OV(0x001611b8) + ((idx & 1) ^ 1) * 4);
                    end = lwu(OV(0x001611c4));
                }
                // the previous chain is the one a blocking loop already sent at its vsync (the screen fade's last frame):
                // not sent again (the frame sends nothing: the screen keeps its picture)
                const bool already_kicked = prev_chain && start == g_loop_kicked.start && end == g_loop_kicked.end;
                if (!prev_chain && !fade) g_loop_kicked = KickedChain{};  // (a frame of the game's own: the loop's chain is behind it)
                // (a held fade frame: the packets so far are the caller's frame, never sent - the fade resets the buffers)
                const bool chain_runs = !fd.fade_held && !already_kicked && start != 0 && end > start;
                fd.prev_chain = chain_runs && prev_chain;
                if (mrp_scene_check_enabled()) mrp_scene_check_begin_chain(chain_runs, prev_chain);
                static const bool chain_log = std::getenv("RAC1_CHAIN_LOG") != nullptr;  // testing: the chain each host frame walks
                if (chain_log) std::printf("[chainlog] frame %llu chain %08x..%08x prev %d runs %d fade %d idx %u rings %08x %08x c4 %08x\n", static_cast<unsigned long long>(frame), start, end, prev_chain, chain_runs, fade, idx, lwu(OV(0x001611b8)), lwu(OV(0x001611bc)), lwu(OV(0x001611c4)));
                if (chain_runs && std::getenv("RAC1_VU1_TRACE") != nullptr) std::fprintf(stderr, "[VU1] ==== frame %llu chain %08x..%08x\n", static_cast<unsigned long long>(frame), start, end);
                // the MRP's own reader of the chain (mrp_chain.h: the 2D, the effects, the uploads; no GS emulation) with the MRP drawing
                // the world, the mobys and the effects; else the GS replica (the faithful reference: RAC1_MRP=0, the debug menu's
                // "VU emulation"). (testing: RAC1_MRP_CHAIN=0 the replica for the MRP too; RAC1_MRP_CHAIN_CHECK=1 both, compared, the
                // replica's drawn)
                static const bool s_chain_check = std::getenv("RAC1_MRP_CHAIN_CHECK") != nullptr;
                const bool use_reader = mrp_chain_wanted();
                const bool use_replica = !use_reader || s_chain_check;
                MrpChainInput ci;
                ci.start = start;
                ci.end = end;
                std::vector<rac1::gs::Gs::SkipRange> skips;
                if (chain_runs && !prev_chain && mrp_moby_active() && !menu_mode && g_mrp_moby_projection == 0) {
                    // the MRP draws the drop shadows (in the world's projection): the shadows' tags (the GS path's alpha counter and
                    // darkening) are walked but not processed
                    rac1::gs::Gs::SkipRange r;
                    if (mrp_shadows_chain(r.first, r.last)) skips.push_back(std::move(r));
                }
                if (chain_runs && !prev_chain && mrp_moby_active() && g_moby_mrp_skip && (g_moby_mrp_skip_parts & 8) && g_moby_mrp_skip_verify == false) {
                    // the MRP draws the mobys: their chain tags (UNPACK vertex data, DIRECT fade state) and the texture uploads
                    // 0x2555c0 built for the GS path are walked but not processed; the VU1's double buffer flips as before
                    moby_skips_note(start, end, &skips);  // (noted for the next frame, which may walk this chain again)
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
                    ci.moby_filter = fd.vendor_pic;
#endif
                    if (std::getenv("RAC1_SKIP_DBG")) { std::fprintf(stderr, "[skipdbg] frame %llu chain %08x..%08x ranges:", static_cast<unsigned long long>(frame), start, end); for (auto& r : skips) { std::fprintf(stderr, " %08x-%08x(%zu:", r.first, r.last, r.mscals.size()); for (auto m : r.mscals) std::fprintf(stderr, "%x,", m); std::fprintf(stderr, ")"); } std::fprintf(stderr, "\n"); }
                } else if (chain_runs && g_moby_skips_memo.start == start && g_moby_skips_memo.end == end && !g_moby_skips_memo.ranges.empty() &&
#if defined(__WIIU__)
                           g_moby_skips_memo.hash == (g_moby_skips_memo.tags ? chain_tags_hash(start, end, g_moby_skips_memo.ranges) : chain_bytes_hash(start, end))) {
#else
                           g_moby_skips_memo.hash == chain_bytes_hash(start, end)) {
#endif
                    // the chain of the frame before walked (kept at 0x1611c4; a fade's frame; a frame not drawn): the mobys whose
                    // skinning the MRP skipped have no vertex data in it (their NEXT parts' inline quads are the buffer's older bytes,
                    // which the VIF would take for codes: STMOD 1 with a stale ROW broke the particles' UNPACK, an endless VU1 loop),
                    // so their tags are skipped again as at its first walk
                    skips.insert(skips.end(), g_moby_skips_memo.ranges.begin(), g_moby_skips_memo.ranges.end());
                }
                if (chain_runs && !prev_chain && (!menu_mode || title) && !fade)  // the MRP world: the world passes' chain is not processed (its VU1 starts with it)
                    for (const auto& [first, last] : mrp_world_skip_ranges()) {
                        rac1::gs::Gs::SkipRange r;
                        r.first = first;
                        r.last = last;
                        skips.push_back(std::move(r));
                    }
                for (const rac1::gs::Gs::SkipRange& r : skips)
                    ci.skips.push_back(MrpChainInput::Skip{r.first, r.last, static_cast<uint32_t>(r.mscals.size()), r.host_3d, r.moby, true});
                if (use_reader && chain_runs && !prev_chain && mrp_moby_active() && !g_moby_mrp_skip && fd.vendor_pic) {
                    // the Vendor's screens over their stored picture: the game builds the mobys' GS work (no skip), the MRP draws them; their
                    // ranges only mark where they go in the chain's order (after the picture) and the render targets' models
                    const MrpFrame& sf = mrp_scene();
                    for (const MrpMoby& m : sf.mobys)
                        if (m.chain_end > m.chain_begin) ci.skips.push_back(MrpChainInput::Skip{m.chain_begin, m.chain_end - 1, 0, m.rt ? m.moby : 0u, true, false});
                }
                if (use_replica && !skips.empty()) gs.set_chain_skips(std::move(skips));
                std::vector<int> substituted;  // (the shadow blocks' slots, in the order given to the reader / the replica)
                {  // the widened view's draw lists and 3D effects: the shadows' chains walked in place of the real blocks'
                    std::vector<MrpLodSubstitute> subs;
                    mrp_lod_substitutes(subs);
                    if (chain_runs && !prev_chain && !menu_mode && !fade)
                        for (MrpLodSubstitute& u : subs) {
                            if (ci.subs.size() >= 4) break;  // (Gs::kMaxSubs)
                            if (use_replica) gs.add_chain_substitute(u.first, u.end, use_reader ? u.bytes : std::move(u.bytes));
                            if (use_reader) ci.subs.push_back(MrpChainInput::Sub{u.first, u.end, std::move(u.bytes)});
                            else ci.subs.push_back(MrpChainInput::Sub{u.first, u.end, {}});
                            substituted.push_back(u.slot);
                        }
                    // (the VU1 programs' side tests over the widened view's sides: the shadow program's clipped triangles, mrp_lod.h)
                    float sw[2] = {1.0f, 1.0f};
                    if (chain_runs && !prev_chain && !menu_mode && !fade) mrp_lod_side_widen(sw);
                    if (use_replica) gs.set_side_widen(sw[0], sw[1]);
                    ci.side_widen[0] = sw[0];
                    ci.side_widen[1] = sw[1];
                }
                {  // the MRP's 3D effects: their producers' ranges, their primitives kept for the MRP
                    const bool fx_active = chain_runs && !prev_chain && !menu_mode && !fade && !fd.vendor_pic && movie_pic == nullptr && ((!title && !fd.exiting) || fd.flight);
                    if (mrp_fx_chain_ranges(fx_active, substituted, ci.fx, ci.vu7)) {
                        ci.vu7_hash = kMrpVu7Hash;
                        ci.vu7_kind = kMrpFxVu7;
                        if (use_replica) {
                            std::vector<rac1::gs::Gs::FxRange> fr;
                            std::vector<rac1::gs::Gs::Vu7Range> v7;
                            for (const auto& r : ci.fx) fr.push_back(rac1::gs::Gs::FxRange{r.first, r.last, r.sub, r.kind, r.id});
                            for (const auto& r : ci.vu7) v7.push_back(rac1::gs::Gs::Vu7Range{r.first, r.last, r.sub, r.tag});
                            gs.set_chain_fx(std::move(fr), true);
                            if (!v7.empty()) gs.set_chain_vu7(std::move(v7), kMrpVu7Hash, kMrpFxVu7);
                        }
                    }
                }
                // the full-screen 2D layers the last update drew (render_view_layer_note: the Visibomb's static), stretched across a
                // widened view; not on a chain walked again (a fade's: the frame before's) or the menu's
                if (chain_runs && !prev_chain && !menu_mode)
                    if (auto layers = render_view_layers(); !layers.empty()) {
                        ci.layers = layers;
                        if (use_replica) gs.set_chain_layers(std::move(layers));
                    }
                // the HUD's side elements the last update drew (render_view_hud_note), for a HUD wider than 4:3; the same frames
                // (a space fight's HUD also in the effects' shadow, HudNote::slot: the reader's substitute k is sub k + 1; the replica
                // takes the real chain's)
                auto sub_of = [&](int8_t slot) -> int {
                    if (slot < 0) return 0;
                    for (size_t i = 0; i < substituted.size(); ++i)
                        if (substituted[i] == slot) return static_cast<int>(i + 1);
                    return -1;
                };
                if (chain_runs && !prev_chain && !menu_mode)
                    if (const auto notes = render_view_hud_notes(); !notes.empty()) {
                        std::vector<rac1::gs::Gs::HudRange> hr;
                        hr.reserve(notes.size());
                        for (const HudNote& n : notes) {
                            const int sub = sub_of(n.slot);
                            if (sub < 0) continue;
                            if (sub == 0 && n.side != 3) hr.push_back({n.first, n.last, n.side});  // (the replica: sides 1 / 2)
                            ci.hud.push_back({n.first, n.last, n.side, static_cast<uint8_t>(sub)});
                        }
                        if (use_replica) gs.set_chain_hud(std::move(hr));
                    }
                // a widened view's space fight HUD (render_view_proj_note): its 2D past the frame's sides, from the effects' shadow when it
                // stands in for the real block (the real block's taken when that shadow has none)
                if (chain_runs && !prev_chain && !menu_mode)
                    if (const auto notes = render_view_proj_notes(); !notes.empty()) {
                        std::vector<MrpChainInput::Proj> real, shadow;
                        for (const ProjNote& n : notes) {
                            const int sub = sub_of(n.slot);
                            if (sub == 0) real.push_back({n.first, n.last, 0});
                            else if (sub > 0) shadow.push_back({n.first, n.last, static_cast<uint8_t>(sub)});
                        }
                        const bool effects_sub = sub_of(kMrpLodSlotEffects) > 0;
                        if (!effects_sub || !shadow.empty()) ci.proj = std::move(real);
                        ci.proj.insert(ci.proj.end(), shadow.begin(), shadow.end());
                    }
                // the effects block's HUD part when the effects' shadow stands in for the real block (render_view_keep_note): the real
                // range's drawn, the shadow's not. Both runs' notes needed (else as before). multi-hero-n.md 12.16
                if (chain_runs && !prev_chain && !menu_mode && sub_of(kMrpLodSlotEffects) > 0)
                    if (const auto notes = render_view_keep_notes(); !notes.empty()) {
                        std::vector<MrpChainInput::Keep> real, shadow;
                        for (const KeepNote& n : notes) {
                            const int sub = sub_of(n.slot);
                            if (sub == 0) real.push_back({n.first, n.last, 0});
                            else if (sub > 0 && n.slot == kMrpLodSlotEffects) shadow.push_back({n.first, n.last, static_cast<uint8_t>(sub)});
                        }
                        if (!real.empty() && !shadow.empty()) {
                            ci.keep = std::move(real);
                            ci.keep.insert(ci.keep.end(), shadow.begin(), shadow.end());
                            std::sort(ci.keep.begin(), ci.keep.end(), [](const MrpChainInput::Keep& a, const MrpChainInput::Keep& b) {
                                return a.sub != b.sub ? a.sub < b.sub : a.first < b.first;
                            });
                        }
                    }
                {  // the frame: an IMAGE transfer into it a type-7 primitive, on the Vendor's screens' frames
                    const uint32_t fr = lwu(0x0013cf20);
                    if (fd.vendor_pic) {
                        ci.scr_bp = (fr & 0x1ff) * 32;
                        ci.scr_bw = (fr >> 16) & 0x3f;
                        ci.scr_h = lhu(0x001518d2);
                    }
                    if (use_replica) gs.set_screen_area(ci.scr_bp, ci.scr_bw, ci.scr_h);
                }
                mrp_chain_set_used(use_reader && !s_chain_check);
                if (!chain_runs) {
                    if (use_reader) mrp_chain_clear();
                } else if (use_reader && !s_chain_check) {
                    // (the chain's tags and data captured here, read on the MRP chain worker: joined before the drawing, the next chain
                    // and the game's own GS transfers; RAC1_GS_THREAD=0 or the testing modes: here)
                    static const bool chain_thread = [] {
                        const char* e = std::getenv("RAC1_GS_THREAD");
                        return e == nullptr || std::atoi(e) != 0;
                    }();
                    mrp_chain_start(std::move(ci), chain_thread && !pipe_testing);
                } else {
                    // (the chain's tags and data captured here, its run on a worker thread: joined before the drawing, the
                    // next chain and the game's own GS transfers (libgraph); RAC1_GS_THREAD=0 or the testing modes: here)
                    static const bool chain_thread = [] {
                        const char* e = std::getenv("RAC1_GS_THREAD");
                        return e == nullptr || std::atoi(e) != 0;
                    }();
                    static rac1::gs::Gs::ChainCapture chain_cap;
                    if (s_chain_check) {
                        // (testing: the replica's walk and the reader's from the same local memory, their primitives compared)
                        const rac1::gs::LocalMemory before = rac1::gs::local_memory();
                        gs.vif1_chain(start, end);
                        const rac1::gs::LocalMemory after = rac1::gs::local_memory();
                        rac1::gs::local_memory() = before;
                        mrp_chain_start(std::move(ci), false);
                        mrp_chain_check(frame, gs.primitives(), gs.vu7_batches(), gs.vu7_vertices(), gs.fx_mark(), gs.moby_mark());
                        rac1::gs::local_memory() = after;
                    } else if (chain_thread && !pipe_testing && std::getenv("RAC1_GS_TRACE") == nullptr && std::getenv("RAC1_GS_ZTRACE") == nullptr) {
                        gs.capture_chain(start, end, chain_cap);
                        rac1::gs::chain_start_async(chain_cap);
                    } else {
                        gs.vif1_chain(start, end);
                    }
                }
                if (mrp_scene_check_enabled()) mrp_scene_check_end_chain();
    chain_start_r = start;
                chain_end_r = end;
            };
            {  // the MRP world: the frame's chain decoded on a frame whose world is drawn (else nothing: no skipping)
                RAC1_PROF_ZONE(kChainCapture);
                const uint32_t ci = lwu(OV(0x001611d0));
                const uint32_t cs = lwu(OV(0x001611b8) + (ci & 1) * 4), ce = lwu(OV(0x001611c0));
                // (the scene's inputs captured, its build started on the worker thread while this thread runs the GS replica's chain)
                // (the boot's title scene too, once its level is loaded (the title loop), its main menu (game mode 3) included: the boot module draws its scene under it)
                // (not on the Vendor's screens' frames that put their stored picture back: no world pass runs on them, and the passes
                // noted last are an older frame's - their ranges skipped the screens' own packets at those addresses, issue #47 / #48)
#ifdef RAC1_HAS_NATIVE_WORLD
                native_world::g_frame = frame;
#endif
                mrp_world_begin_frame_async(movie_pic == nullptr && (fd.flight || ((title ? boot_in_title() : !menu_mode) && !exiting)) && !fade &&
                                                !fd.vendor_pic && ce > cs,
                                            cs, ce);
            }
            chain_stage();
            fd.chain_start = chain_start_r;
            fd.chain_end = chain_end_r;
            rac1::gs::Gs& gs = rac1::gs::gs_global();
            const uint32_t start = fd.chain_start, end = fd.chain_end;
            (void)start;
            (void)end;
            fd.has_dm = render_gs_depth(fd.dm.a, fd.dm.b);  // the VU-drawn 3D (particles) against the host's depth
            fd.gv = rac1::gs::Viewport{};
            fd.gv.x = fd.vx; fd.gv.y = fd.vy; fd.gv.w = fd.vw; fd.gv.h = fd.vh;
            fd.gv.xscale = 1.0f / g_view_widen;
            fd.fb_w = static_cast<float>(lhu(0x001518d0));
            fd.fb_h = static_cast<float>(lhu(0x001518d2));
            fd.gv.hud_shift = fd.menu_mode ? 0.0f : render_view_hud_shift(fd.fb_w);  // (a HUD wider than 4:3: its side elements moved)
            render_overscan_crop(fd.fb_w, fd.fb_h, fd.gv.crop);  // the full frame (testing: RAC1_OVERSCAN cuts the 2D to a TV's area)
            // the glyphs' sampling inside their own cells (no neighbouring glyphs' lines around the letters, issue #76): the modern
            // view's; the faithful reference (RAC1_MRP=0) samples as the GS. (testing: RAC1_SPRITE_CLAMP=0 / 1 decides)
            {
                static const char* s_sc = std::getenv("RAC1_SPRITE_CLAMP");
                fd.gv.sprite_clamp = s_sc != nullptr ? std::atoi(s_sc) != 0 : g_moby_renderer == MobyRenderer::kMrp;
                // the 2D slivers the game parks at the frame's edges (a HUD element hiding: its 3 leftmost columns for 16 frames,
                // which a TV's overscan hid) not drawn, now that the full frame is always shown: the modern view's; the faithful
                // reference draws all the GS drew. (testing: RAC1_EDGE_SLIVERS=1 draws them, 0 hides them)
                static const char* s_es = std::getenv("RAC1_EDGE_SLIVERS");
                fd.gv.hide_edge_slivers = s_es != nullptr ? std::atoi(s_es) == 0 : g_moby_renderer == MobyRenderer::kMrp;
            }
            // the frame's page: FRAME_1 of the draw environment the frame's fixed packet 0x13cf10
            // sets (render_passes.cpp), the screen even when sampled (the drop shadows' alpha)
            fd.gv.screen_fbp = static_cast<int>(lwu(0x0013cf20) & 0x1ff);
            if (fade) fd.gv.skip_fbp = fd.gv.screen_fbp;
            fd.gv.cut_3d = fd.menu_mode;  // (the menu's mobys cut at its 4:3 frame, as the GLB drawer's menu_cut)
            // the menu's render targets: the pages from the z buffer's (0x15ee88) up, never the screen in the menu
            if (fd.menu_mode) fd.gv.rt_min_fbp = static_cast<int>((lwu(0x0015ee88) & 0x003fffffu) >> 13);
            // the mobys the game draws into a render target (the menus' item models, 0x24ff08): the MRP draws them into it
            if (mrp_moby_active()) fd.gv.host_3d = [](const rac1::gs::Primitive& p, int tw, int th, bool) { mrp_moby_draw_target(p.fx_id, p.st.xyoffset, p.st.zbuf, tw, th); };
            if (fd.vendor_pic) fd.gv.screen_picture = [](const rac1::gs::TexImage& img, const rac1::gs::Viewport& vp) { g_scene_pic.draw(img, vp); };  // (the fade's black sprite over the render buffer, not shown)
            // (a player's own Vendor online: the world's picture of this host frame behind, not one the game stored)
            if (fd.room_vendor && last_shown.valid() && last_shown.w == w && last_shown.h == h) {
                g_room_vendor_bg = &last_shown;
                fd.gv.screen_picture = [](const rac1::gs::TexImage&, const rac1::gs::Viewport&) { ScenePicture::put_whole(*g_room_vendor_bg); };
            }
            // the game's projected 3D over the window (its projection widened), but in the menu:
            // there the game draws with the menu's own 4:3 view (0x276368)
            // (with the MRP world the 3D is drawn wider than the game projected its own 3D during the update - the 4:3
            // projection the game sets back each update -: the GS's projected 3D narrowed by that widening to sit in it)
            fd.gv.xscale_3d = menu_mode ? fd.gv.xscale : 1.0f / mrp_lod_frame_widen();
            if (snapshot) {  // (a pipelined frame: what its drawing reads of the game's state, captured now; the mobys' lists built now)
                render_view_snapshot();
                if (g_frame_extrap) render_view_extrap_note();
                draw_memory_take();  // (the game's memory its drawing reads: the lighting's, the particles')
                mrp_lod_snapshot();
                mrp_shadows_snapshot();
                RAC1_PROF_ZONE(kMobyLists);
                if (mrp_moby_active()) mrp_moby_prepare(&fd.gv);
            }
            // (the scene's inputs captured on the worker meanwhile: the game's state is written again only after this)
            mrp_world_wait_captured();
            static const uint64_t give_frame = std::getenv("RAC1_GIVE_FRAME") != nullptr ? std::strtoull(std::getenv("RAC1_GIVE_FRAME"), nullptr, 10) : 60;  // testing: after a RAC1_GOTO level change
            if (std::getenv("RAC1_TEXT_AUDIT") != nullptr && frame == give_frame) {  // (testing) the item messages 0x1b0340 the level's text table lacks
                for (int32_t id = 0; id < 0x4a; ++id) {
                    const int32_t m = lw(OV(0x001b0340) + static_cast<uint32_t>(id) * 4);
                    if (m != -1) std::fprintf(stderr, "[textaudit] level %u item 0x%x%s msg 0x%x %s\n", lwu(0x0015ed84), id % 0x25, id >= 0x25 ? " (again)" : "", static_cast<uint32_t>(m), sub_00203a68(m) >= 0 ? "ok" : "MISSING");
                }
                for (uint32_t id = 0; id < 0x25; ++id)
                    for (uint32_t o : {0x46u, 0x48u}) {
                        const int32_t m = static_cast<int16_t>(lhu(OV(0x00179ac0) + id * 0x4c + o));
                        if (m > 0) std::fprintf(stderr, "[textaudit] level %u item 0x%x name+0x%x 0x%x %s\n", lwu(0x0015ed84), id, o, static_cast<uint32_t>(m), sub_00203a68(m) >= 0 ? "ok" : "MISSING");
                    }
            }
            if (const char* gi = std::getenv("RAC1_GIVE_ITEMS"); gi != nullptr && frame == give_frame) {  // testing: items given (ids, comma separated)
                for (const char* q = gi; *q != 0;) {
                    char* e = nullptr;
                    const long id = std::strtol(q, &e, 0);
                    if (e == q) break;
                    devtools::item_give_quiet(static_cast<int32_t>(id), 0);  // (no placeholder message for another level's item)
                    q = *e == ',' ? e + 1 : e;
                }
            }
            if (const char* f = edit ? rac1::edit_mode::shot_wanted() : nullptr) {  // (the edit mode's `shot`: this picture)
                save_ppm(f, w, h);
                rac1::edit_mode::shot_done(w, h);
            }
#ifdef RAC1_DEVTOOLS
            devtools::unlocks_testing(frame);  // testing: RAC1_UNLOCKS=<frame>:<op>,.. (the debug menu's Unlocks tab)
#endif
            if (const char* bo = std::getenv("RAC1_BOLTS"); bo != nullptr && frame == give_frame)  // testing: the bolt count 0x15ed98 set
                sw(0x0015ed98, static_cast<uint32_t>(std::strtol(bo, nullptr, 0)));
            if (const char* pk = std::getenv("RAC1_POKE8"); pk != nullptr) for (const char* q = pk; *q != 0;) { char* e = nullptr; const uint64_t pf = std::strtoull(q, &e, 0); if (*e != ':') break; const uint32_t pa = static_cast<uint32_t>(std::strtoul(e + 1, &e, 0)); if (*e != '=') break; const uint32_t pv = static_cast<uint32_t>(std::strtoul(e + 1, &e, 0)); if (frame == pf) sb(pa, pv); q = *e == ',' ? e + 1 : e; }  // testing: RAC1_POKE8=<frame>:<addr>=<byte>,.. (e.g. the gold bolts found 0x14bec0[level * 4 + k])
            if (const char* eq = std::getenv("RAC1_EQUIP"); eq != nullptr && frame == give_frame + 10)  // testing: an item asked in hand (as the quick select does)
                hero_view().slot_requests[0] = static_cast<uint32_t>(std::strtol(eq, nullptr, 0));
            // testing: RAC1_EQUIP_CYCLE=<item>,<item>,...@<period>: from give_frame + 10, the next item asked in hand every
            // <period> frames, round and round
            if (const char* ec = std::getenv("RAC1_EQUIP_CYCLE"); ec != nullptr && frame >= give_frame + 10) {
                static std::vector<uint32_t> items;
                static uint64_t period = 0;
                if (period == 0) {
                    const char* at = std::strchr(ec, '@');
                    period = at != nullptr ? std::strtoull(at + 1, nullptr, 10) : 60;
                    for (const char* q = ec; *q != 0 && *q != '@';) {
                        char* e;
                        items.push_back(static_cast<uint32_t>(std::strtoul(q, &e, 0)));
                        if (e == q) break;
                        q = *e == ',' ? e + 1 : e;
                    }
                }
                const uint64_t k = frame - (give_frame + 10);
                if (!items.empty() && period != 0 && k % period == 0) {
                    const uint32_t it = items[(k / period) % items.size()];
                    hero_view().slot_requests[0] = it;
                    std::printf("[equip] frame %llu item %u\n", static_cast<unsigned long long>(frame), it);
                }
            }
#if defined(__WIIU__)
            hero_at_step();
#else
            // testing: RAC1_HERO_AT=<class>@<frame>[,dx,dy,dz]: at that game frame, in game mode 0,
            // the hero put by the game's own placement (0x216f90, as a respawn does) next to the first
            // moby of that class (its position + the offset, default 3 0 1), facing it. Only a place:
            // no flag of the story is touched (e.g. 834 = Veldin's ship on its pad, 531 = Ratchet's ship).
            const char* ha = std::getenv("RAC1_HERO_AT");
            for (int k = 0; ha != nullptr && k < hero_at_done; ++k) ha = std::strchr(ha, '/') != nullptr ? std::strchr(ha, '/') + 1 : nullptr;
            if (ha != nullptr && !exiting && !ee_thread_suspended() && lw(OV(0x0015f5c4)) == 0) {
                int cls = 0;
                unsigned long long hf = 0;
                float off[3] = {3.0f, 0.0f, 1.0f};
                float yaw = 1e9f;  // (an optional 6th value, the hero's yaw itself)
                if (const int nf = std::sscanf(ha, "%d@%llu,%f,%f,%f,%f", &cls, &hf, &off[0], &off[1], &off[2], &yaw); nf >= 2 && frame >= hf) {
                    // (class -1 = the offset is the position itself)
                    // (class -2 = the level's ship *(0x13e030), spawned by the level's load past the placed mobys; without
                    // an offset the hero is put at its hatch)
                    for (uint32_t m = cls == -2 ? lwu(0x0013e030) : cls < 0 ? 0u : lwu(OV(0x0015ffd8)); cls < 0 || (m <= lwu(OV(0x0015ffe0)) && lbu(m + 0x20) != 0xff); m += 0x100) {  // (the spawned mobys too)
                        if (cls == -2) {
                            if (m == 0) break;
                            cls = lh(m + 0xa6);
                            if (nf == 2) {  // (no offset: the ship's hatch, the point its boarding prompt measures, 0x1bd880[variant] through its rotation)
                                Vec4 h;
                                mat3_transform(h, V(OV(0x001bd880) + static_cast<uint32_t>(lh(0x0013e056)) * 0x10), M(m + 0xc0));
                                off[0] = h.x;
                                off[1] = h.y;
                                off[2] = h.z;
                            }
                        }
                        else if (cls >= 0 && (lh(m + 0xa6) != cls || static_cast<int8_t>(lbu(m + 0x20)) < 0)) continue;
                        const uint32_t buf = ee_stack_alloc(0x20);
                        swc1(buf, (cls < 0 ? 0.0f : lwc1(m + 0x10)) + off[0]);
                        swc1(buf + 4, (cls < 0 ? 0.0f : lwc1(m + 0x14)) + off[1]);
                        swc1(buf + 8, (cls < 0 ? 0.0f : lwc1(m + 0x18)) + off[2]);
                        swc1(buf + 0xc, 0.0f);
                        sw(buf + 0x10, 0);
                        sw(buf + 0x14, 0);
                        swc1(buf + 0x18, yaw != 1e9f ? yaw : std::atan2(-off[1], -off[0]) + 1.5707963f);
                        sw(buf + 0x1c, 0);
                        rac1::hero_place(buf, buf + 0x10, -1, 1);
                        ee_stack_free(0x20);
                        std::printf("[orig] RAC1_HERO_AT: the hero placed at %.1f %.1f %.1f next to moby %08x of class %d at frame %llu\n", static_cast<float>(hero_view().pos.x), static_cast<float>(hero_view().pos.y), static_cast<float>(hero_view().pos.z), m, cls,
                                    static_cast<unsigned long long>(frame));
                        ++hero_at_done;
                        break;
                    }
                }
            }
#endif
            world_hooks();
            // testing: RAC1_UNLOCK_PLANETS=<l>,<l>..: at the first gameplay frame those planets made reachable by
            // the ship (the game's own 0x2607d0, as a level's infobot does: 0x13dd40[l], the list 0x13d510 the galactic map shows)
            if (const char* up = std::getenv("RAC1_UNLOCK_PLANETS"); up != nullptr && !unlock_done && !exiting && !ee_thread_suspended() && lw(OV(0x0015f5c4)) == 0) {
                for (const char* q = up; *q != 0;) {
                    char* e = nullptr;
                    const long l = std::strtol(q, &e, 0);
                    if (e == q) break;
                    if (l >= 0 && l < 0x13) rac1::level_mark_visited(static_cast<int32_t>(l));
                    q = *e == ',' ? e + 1 : e;
                }
                unlock_done = true;
            }
            if (!exiting && !ee_thread_suspended()) rac1::level_slots_test_frame(game_frame);  // (testing: RAC1_LEVEL_SAVE_IMAGE, level_slots.h)
            // testing: RAC1_KILL_UIDS=<frame>:<uid>,..: at that game frame those mobys' state set to 0xfe (the
            // state a dead moby's watchers test, e.g. Novalis's Blarg dropship 790 for its troopers 325..327); no other effect
            if (const char* ku = std::getenv("RAC1_KILL_UIDS"); ku != nullptr && !exiting) {
                char* e = nullptr;
                const uint64_t kat = std::strtoull(ku, &e, 10);
                if (frame == kat && e != nullptr && *e == ':')
                    for (const char* q = e + 1; *q != 0;) {
                        char* n = nullptr;
                        const long uid = std::strtol(q, &n, 0);
                        if (n == q) break;
                        if (uid >= 0 && uid < 0x800) sb(lwu(OV(0x0015ffd8)) + (static_cast<uint32_t>(uid) << 8) + 0x20, 0xfe);
                        q = *n == ',' ? n + 1 : n;
                    }
            }
            if (const char* k = std::getenv("RAC1_KILL_AT"); k != nullptr && frame == std::strtoull(k, nullptr, 0))  // testing: the hero's health to 0
                hero_view().health = 0;
            // testing: RAC1_AMMO=<item>:<n>,...: those weapons' ammo 0x13d428[item] set at RAC1_GIVE_FRAME + 5
            if (const char* am = std::getenv("RAC1_AMMO"); am != nullptr && frame == give_frame + 5) {
                for (const char* q = am; *q != 0;) {
                    char* e = nullptr;
                    const long it = std::strtol(q, &e, 0);
                    if (e == q || *e != ':') break;
                    const long n = std::strtol(e + 1, &e, 0);
                    inventory_view().ammo[static_cast<uint32_t>(it)] = static_cast<uint32_t>(n);
                    q = *e == ',' ? e + 1 : e;
                }
            }
            // testing: RAC1_PICKUP_LOG=<period>: every <period> frames the live item pickups (update 0x2c53c0) and the
            // crates (0x2cf218) within 15 of the hero (all at the first log): class, state, item / amount / timer / velocity, the item's ammo and maximum
            if (const char* pl = std::getenv("RAC1_PICKUP_LOG"); pl != nullptr && frame % std::max(1ul, std::strtoul(pl, nullptr, 0)) == 0) {
                for (uint32_t m = lwu(OV(0x0015ffd8)); m < lwu(OV(0x0015ffe0)); m += 0x100) {
                    const uint8_t st = lbu(m + 0x20);
                    if (st >= 0xfe) continue;
                    const uint32_t fn = lwu(m + 0x74), p = lwu(m + 0x78);
                    const float dx = lwc1(m + 0x10) - hero_view().pos.x, dy = lwc1(m + 0x14) - hero_view().pos.y;
                    if (fn == OVF(0x002c53c0u)) {
                        const uint32_t it = lwu(p + 8);
                        std::printf("[pickup] frame %d %08x class %d state %u item 0x%x amount %d timer %d pos %.2f %.2f %.2f vel %.3f %.3f %.3f scale %.3f ammo %d/%u hero %.2f %.2f %.2f\n", static_cast<int>(frame), m,
                                    lh(m + 0xa6), st, it, lw(p), lw(p + 0x20), lwc1(m + 0x10), lwc1(m + 0x14), lwc1(m + 0x18), lwc1(p + 0x10), lwc1(p + 0x14), lwc1(p + 0x18), lwc1(m + 0x2c),
                                    it < 0x40 ? inventory_view().ammo[it] : -1, it < 0x40 ? lhu(OV(0x001c40b0) + it * 0x18 + 0xe) : 0u, static_cast<float>(hero_view().pos.x), static_cast<float>(hero_view().pos.y), static_cast<float>(hero_view().pos.z));
                    } else if (fn == OVF(0x002cf218u) && (dx * dx + dy * dy < 225.0f || frame == std::strtoul(pl, nullptr, 0))) {  // (all of them the first time)
                        std::printf("[crate] frame %d %08x class %d state %u kind +0xc6 %d +0xcb %u pos %.2f %.2f %.2f\n", static_cast<int>(frame), m, lh(m + 0xa6), st, lh(p + 0xc6), lbu(p + 0xcb),
                                    lwc1(m + 0x10), lwc1(m + 0x14), lwc1(m + 0x18));
                    }
                }
            }
            if (std::getenv("RAC1_PART_TRACE") != nullptr && frame % 30 == 0) {  // the live particles by type
                const uint32_t base = lwu(OV(0x0016016c));
                const int32_t n = lw(OV(0x00160174));
                int hist[256] = {};
                for (int32_t i = 0; i <= n && i < 0x800; ++i) {
                    const uint32_t r = base + static_cast<uint32_t>(i) * 0x40;
                    if (static_cast<int8_t>(ee_read<uint8_t>(r + 1)) >= 0) ++hist[ee_read<uint8_t>(r)];
                }
                std::printf("[part] frame %llu:", static_cast<unsigned long long>(frame));
                for (int t = 0; t < 256; ++t) if (hist[t] != 0) std::printf(" %d:%d(fn %08x)", t, hist[t], lwu(OV(0x001b1e80u) + 4u * static_cast<uint32_t>(t)));
                std::printf("\n");
            }
            if (std::getenv("RAC1_GS_TRACE") != nullptr && lwu(0x0013c940 + 0x1a4) != 0) std::printf("[gs] pad pressed %x frame %llu\n", lwu(0x0013c940 + 0x1a4), static_cast<unsigned long long>(frame));
            if (const char* zt = std::getenv("RAC1_GS_ZTRACE"); zt != nullptr && frame == std::strtoull(zt, nullptr, 0))  // testing: the primitives' depth state
                for (const auto& pr : gs.primitives())
                    std::printf("[gsz] prim %d vu %d frame %llx scissor %llx test %llx zbuf %llx alpha %llx z %u %u %u xy %.1f %.1f rgba %02x%02x%02x%02x tex0 %llx tex1 %llx miptbp1 %llx q %f %f %f\n", pr.type, pr.vu ? 1 : 0, (unsigned long long)pr.st.frame, (unsigned long long)pr.st.scissor, (unsigned long long)pr.st.test, (unsigned long long)pr.st.zbuf,
                                (unsigned long long)pr.st.alpha, pr.v[0].z, pr.v.size() > 1 ? pr.v[1].z : 0u, pr.v.size() > 2 ? pr.v[2].z : 0u, pr.v[0].x, pr.v[0].y,
                                pr.v[0].r, pr.v[0].g, pr.v[0].b, pr.v[0].a, (unsigned long long)pr.st.tex0, (unsigned long long)pr.st.tex1, (unsigned long long)pr.st.miptbp1, pr.v[0].q, pr.v.size() > 1 ? pr.v[1].q : 0.0f, pr.v.size() > 2 ? pr.v[2].q : 0.0f);
            if (std::getenv("RAC1_GS_TRACE") != nullptr && frame % 60 == 1)
            {
                std::printf("[gs] chain %08x..%08x: %zu primitives (origin %x %x, display %d x %d, xyoffset %llx)\n", start, end, gs.primitives().size(), lwu(0x0013e510), lwu(0x0013e514), lhu(0x001518d0), lhu(0x001518d2), (unsigned long long)gs.reg(0x18));
                if (const char* dd = std::getenv("RAC1_GS_DUMP"); dd != nullptr && !gs.primitives().empty()) {  // the primitives' textures
                    for (size_t k = 0; k < gs.primitives().size() && k < 12; ++k) {
                        const auto& pr = gs.primitives()[k];
                        const int tw = 1 << ((pr.st.tex0 >> 26) & 15), th = 1 << ((pr.st.tex0 >> 30) & 15);
                        char fn[256];
                        std::snprintf(fn, sizeof fn, "%s_%02zu.ppm", dd, k);
                        if (FILE* f = std::fopen(fn, "wb")) {
                            std::fprintf(f, "P6 %d %d 255\n", tw, th);
                            for (int yy = 0; yy < th; ++yy) for (int xx = 0; xx < tw; ++xx) {
                                const uint32_t c = gs.texel(pr.st.tex0, pr.st.texa, xx, yy);
                                const uint8_t rgb[3] = {static_cast<uint8_t>(c), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c >> 16)};
                                std::fwrite(rgb, 1, 3, f);
                            }
                            std::fclose(f);
                        }
                    }
                }
                for (size_t k = 0; k < gs.primitives().size() && k < 6; ++k) {
                    const auto& pr = gs.primitives()[k];
                    std::printf("[gs]  prim %d tex0 %016llx alpha %llx test %llx scissor %llx:", pr.type, (unsigned long long)pr.st.tex0, (unsigned long long)pr.st.alpha, (unsigned long long)pr.st.test, (unsigned long long)pr.st.scissor);
                    for (const auto& v : pr.v) std::printf(" (%.1f %.1f z%x rgba %02x%02x%02x%02x uv %.1f %.1f)", v.x, v.y, v.z, v.r, v.g, v.b, v.a, v.u, v.v);
                    std::printf("\n");
                }
                for (uint32_t i = 0; i < 13; ++i) {  // the HUD slots (request, fade, update / draw)
                    const uint32_t e = OV(0x0017dc50) + i * 0x90;
                    if (lwu(e + 0x18) != 0 || lw(e + 0x68) != 0)
                        std::printf("[gs]  hud %u: key %x pending %d fade %d timer %d upd %08x draw %08x\n", i, lwu(e + 0x20), lw(e + 0x68), lw(e + 0x6c), lw(e + 0x7c), lwu(e + 0x14), lwu(e + 0x18));
                }
            }
        };
        auto draw = [&](FrameDraw& fd) {
            presents.read_at = fd.read_at;
            RAC1_PROF_ZONE(kDraw);
            w = fd.w;
            h = fd.h;
            const int vx = fd.vx, vy = fd.vy, vw = fd.vw, vh = fd.vh;
            const bool menu_mode = fd.menu_mode, title = fd.title, story = fd.story;
            const std::vector<uint8_t>* movie_pic = fd.movie_pic;
            const int mw = fd.mw, mh = fd.mh;
            if (menu_mode || fd.vendor_pic || title || movie_pic != nullptr || fd.exiting) rac1::gs::memory_join();  // (those draws may use the GS's local memory)
            if (fd.prev_chain && !fd.fade && mrp_chain_used()) {
                // the frame before's chain walked again (a frame that built none of its own: the new level's first): its world and
                // mobys are not the MRP's scene (it has none of that chain) - the GS replica drew them as the VU1 programs kicked them;
                // the picture shown is kept instead, as on a held fade's frame (one frame, the loading screen's last)
                rac1::gs::memory_join();
                if (mrp_chain_frame().dropped_3d > 0) {
                    fd.fade = fd.fade_held = true;
                    mrp_moby_begin_frame(true, false, false);
                }
            }
            if (fd.split_hold && !fd.fade) {
                rac1::gs::memory_join();
                fd.fade = fd.fade_held = true;
                mrp_moby_begin_frame(true, false, false);
            }
            // (a frame that is not the game's own may show the last one: kept in the 3D's colour image until now, copied before the clear)
            if (menu_mode || fd.fade || fd.vendor_pic || title || movie_pic != nullptr || fd.exiting) g_lazy_shown.resolve();
            else g_lazy_shown.pending = false;  // (a frame of the game: it will be the last shown)
            if (rac1::vk::is_active()) {
                RAC1_PROF_ZONE(kFrameBegin);
                // (colour, depth and stencil cleared; a split screen's view: a frame of its own, not shown, SplitCompose)
                if (g_split_overlay_off) rac1::vk::begin_view_frame(w, h, 0.0f, 0.0f, 0.0f, 1.0f);
                else rac1::vk::begin_frame(w, h, 0.0f, 0.0f, 0.0f, 1.0f);
                mrp_rt_frame_begin();  // (a level's ray tracing structures changed here, nothing bound yet: mrp_rt.h)
                rac1::vk::set_viewport(vx, vy, vw, vh);
            } else {
                glViewport(0, 0, w, h);
                glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                glClearStencil(0);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);  // (the stencil with the depth: free; the ambient occlusion's moby mark starts at 0)
                glViewport(vx, vy, vw, vh);
                if (g_render_wireframe) glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
            }
            mrp_world_finish_frame();  // (the scene: waited for, its triangles and draw lists)
            mrp_lighting_frame_begin();  // (the modern lighting: off until this frame's shadow pass)
            bool world_3d = false;       // (the MRP drew the level's world this frame: the ambient particles over it)
            if (movie_pic != nullptr && fd.movie_hold) {  // another player's movie (free mode): the last world picture stays
                const FrozenFrame& disp = displayed_is_last_shown ? last_shown : displayed;
                if (disp.valid() && disp.w == w && disp.h == h) disp.blit_to_screen();
            } else if (movie_pic != nullptr) {  // a movie plays: its picture is the whole frame
                movie_picture.draw(*movie_pic, mw, mh, vx, vy, vw, vh);
            } else if (fd.fade) {  // a frame of the screen fade (ADR 0012): the display buffer, the picture shown, its packets drawn over it
                const FrozenFrame& disp = displayed_is_last_shown ? last_shown : displayed;
                if (disp.valid() && disp.w == w && disp.h == h) disp.blit_to_screen();
            } else if (title && !fd.flight) {  // the boot's title level (its menu over it): its sky, ties and shrubs (its mobys: the original pass)
                if (mrp_world_active()) {  // its own passes' chain, drawn by the MRP world
                    rac1::gs::Viewport wv;
                    wv.x = vx; wv.y = vy; wv.w = vw; wv.h = vh;
                    wv.xscale = 1.0f / g_view_widen;
                    wv.xscale_3d = 1.0f;
                    RAC1_PROF_ZONE(kWorld);
                    mrp_world_draw(w, h, &wv);
                } else if (g_title_scene_host && !rac1::vk::is_active()) {  // (RAC1_TITLE_HOST=1) the old host renderers
                    title_scene_host_draw();
                }  // (else the chain's: the ported VU1 programs and the GS replica)
            } else if (menu_mode && g_split_menu_view != 0) {  // (a split screen's view: its part of the picture the menu opened on)
                int x0, y0, x1, y1;
                SplitCompose::part(g_split_menu_view, g_split_menu_views, last_shown.w, last_shown.h, x0, y0, x1, y1);
                last_shown.blit_part(x0, y0, x1, y1, w, h);
            } else if (menu_mode && g_room_live_bg && last_shown.valid() && last_shown.w == w && last_shown.h == h) {  // (the room menu's: the world's picture of this host frame)
                last_shown.blit_to_screen();
            } else if (menu_mode && g_scene_pic.menu_pic && g_scene_pic.pic.w == w && g_scene_pic.pic.h == h) {
                // the frame the menu's start stored (0x2a0f18), put back each frame by 0x2a0fc8: the picture shown then
                g_scene_pic.pic.blit_to_screen();
            } else if (menu_mode && last_shown.valid() && last_shown.w == w && last_shown.h == h) {
                last_shown.blit_to_screen();
            } else if (!menu_mode && !fd.vendor_pic && (!fd.exiting || (fd.flight && g_world_mrp))) {  // (the level exit: the level left is not drawn; its loading screen's flight is)
                if (g_render_sky && !g_world_faithful && !g_world_mrp && !rac1::vk::is_active()) sky_draw();  // (g_world_faithful: the sky comes from the frame's chain too, 0x23d968, g_world_mrp: the MRP draws it from that chain)
                if (g_world_mrp) {  // the MRP world: the frame's chain decoded (above), the world drawn from its assets
                    rac1::gs::Viewport wv;
                    wv.x = vx; wv.y = vy; wv.w = vw; wv.h = vh;
                    wv.xscale = 1.0f / g_view_widen;
                    wv.xscale_3d = 1.0f;
                    // the render scale: the MRP's 3D (world, sky, mobys) into its own buffer, put on the window before the effects
                    if (const float rs = rac1::graphics_render_scale() * g_split_scale; rs != 1.0f && !g_render_wireframe) {
                        g_scaled_scene.begin(w, h, rs);
                        wv = g_scaled_scene.scaled(wv);
                        if (rac1::vk::is_active()) rac1::vk::set_viewport(wv.x, wv.y, wv.w, wv.h);
                        else glViewport(wv.x, wv.y, wv.w, wv.h);
                    }
                    {
                        RAC1_PROF_ZONE(kMobyLists);
                        if (mrp_moby_active()) mrp_moby_prepare(&fd.gv);  // (the modern lighting: the mobys cast too)
                    }
                    if (first_ahead > 0.0) {  // (the step's first picture shown after the step: the scene, just built, carried there)
                        first_why = render_view_extrap_begin(fd.frame, first_ahead);
                        if (first_why == kExtrapOk) {
                            mrp_world_extrap_apply();
                            mrp_moby_extrap_apply();
                        }
                    }
                    mrp_waves_frame(fd.frame);  // (Reactive Water: nothing unless asked)
                    mrp_lighting_shadow_pass();
                    {
                        RAC1_PROF_ZONE(kWorld);
                        mrp_world_draw(w, h, &wv);
                    }
                    world_3d = !fd.exiting && !story;
                    if (world_3d) {  // (Options > Graphics > Water Reflections: the planar view, the cube map; nothing unless the water asks)
                        const int rvp[4] = {wv.x, wv.y, wv.w, wv.h};
                        mrp_reflect_pass(rvp);
                        mrp_rt_frame();  // (Water Reflections (RT): the ray tracing's top level for the seas' reflections)
                    }
                } else if (!g_world_faithful && !rac1::vk::is_active()) {
                    tfrag_render_update();  // (g_world_faithful: the world comes from the frame's VU1 chain)
                }
            }
            fprof.mark(1);
            // the menu's mobys are a part of its 4:3 layout: cut at the frame's edges in widescreen
            // (the original's frame ends there; its animations slide them out of it)
            const bool menu_cut = menu_mode && g_view_widen > 1.0f;
            if (menu_cut) {
                const int cw = static_cast<int>(static_cast<float>(vw) / g_view_widen);
                if (rac1::vk::is_active()) {
                    rac1::vk::set_scissor(true, vx + (vw - cw) / 2, vy, cw, vh);
                } else {
                    glEnable(GL_SCISSOR_TEST);
                    glScissor(vx + (vw - cw) / 2, vy, cw, vh);
                }
            }
            // the mobys: the host's model drawer, or the original pass (g_moby_vu1_pass: debug menu,
            // RAC1_MOBY_VU1; ADR 0007) drawing through the GS; the exit's cards and movies draw no 3D
            // (the moby list left is not drawn)
            if (g_render_moby && !g_moby_vu1_pass && !rac1::vk::is_active() && movie_pic == nullptr && !story && !title && !fd.fade && !fd.vendor_pic) {
                RAC1_PROF_ZONE(kMobysLegacy);
                orig_moby_draw();
            }
            fprof.mark(2);
            if (menu_cut) {
                if (rac1::vk::is_active()) rac1::vk::set_scissor(false);
                else glDisable(GL_SCISSOR_TEST);
            }
            fprof.mark(3);
            if (g_render_wireframe && !rac1::vk::is_active()) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
            {
                rac1::gs::memory_join();  // (the frame's chain run on the worker thread)
                rac1::gs::Gs& gs = rac1::gs::gs_global();
#if defined(__WIIU__)
                gs_prims_dump(gs.primitives(), game_frame);  // (testing)
#endif
                fprof.mark(4);
                rac1::gs::Viewport& gv = fd.gv;
                const bool has_dm = fd.has_dm;
                rac1::gs::DepthMap& dm = fd.dm;
                if (mrp_shadows_check_enabled() && mrp_moby_active()) {  // (RAC1_MRP_SHADOW_CHECK: the captured shadow faces against the GS path's primitives)
                    float vpm[16];
                    mrp_world_view_proj(vpm);
                    mrp_shadows_check_gs(&gs.primitives(), w, h, fd.fb_w, fd.fb_h, vx, vy, vw, vh, has_dm ? dm.a : 0.0, has_dm ? dm.b : 0.0, vpm);
                }
                if (mrp_world_testing() && !rac1::vk::is_active())  // (testing: the in-game check, the offscreen image diff of the faithful world against the MRP's)
                    mrp_world_after_chain(w, h, &gv, gs, fd.fb_w, fd.fb_h, fd.frame, has_dm ? &dm : nullptr);
                if (s_moby_diff && !rac1::vk::is_active()) {
                    moby_gpu_diff_compare_drawn(w, h, &gv, gs, fd.fb_w, fd.fb_h, fd.frame, has_dm ? &dm : nullptr);
                }
                if (g_render_moby && !rac1::vk::is_active() && (g_moby_renderer == MobyRenderer::kGpu || s_moby_diff) && movie_pic == nullptr && !story && !fd.fade && !(title && lw(OV(0x0015f5c4)) == 0)) {
                    moby_gpu_draw(w, h, &gv);
                }
                static const bool s_mrp_diff = std::getenv("RAC1_MRP_DIFF") != nullptr;
                const int prim_filt = (g_moby_renderer == MobyRenderer::kGpu || s_moby_diff || mrp_moby_active() || (mrp_world_testing() && mrp_world_active())) ? 2 : 0;
                // the GS replica's primitives the chain made before the moby pass (the draw lists 0x1f85b8 runs before it: Hoven's water,
                // translucent and without Z): drawn under the MRP's mobys, in the original's order (drawn after them, they covered what a
                // moby draws without Z - the faces of Ratchet's ice cube, which fail its alpha test and write their colour only, #48)
                // the frame's primitives in their order: the reader's (mrp_chain.h; its 2D drawn by mrp_2d.h), or the GS replica's (the
                // faithful reference; with the MRP's effects, testing: RAC1_MRP_CHAIN=0 / _CHECK, a copy of its primitives for mrp_fx)
                const bool reader = mrp_chain_used();
                static MrpChainFrame s_replica_frame;
                if (!reader && gs.fx_external()) {
                    s_replica_frame.prims = gs.primitives();
                    s_replica_frame.vu7_batches = gs.vu7_batches();
                    s_replica_frame.vu7_verts = gs.vu7_vertices();
                    s_replica_frame.fx_mark = gs.fx_mark();
                    s_replica_frame.moby_mark = gs.moby_mark();
                    s_replica_frame.fx_external = true;
                }
                const MrpChainFrame& cf = reader ? mrp_chain_frame() : s_replica_frame;
                const bool fx_external = reader ? cf.fx_external : gs.fx_external();
                const size_t moby_mark = reader ? cf.moby_mark : gs.moby_mark();
                // the 2D of [from, to) in viewport `v`: the MRP's 2D drawer, or the replica's
                auto draw_2d = [&](const rac1::gs::Viewport& v, size_t from, size_t to) {
                    RAC1_PROF_ZONE(kGs2d);
                    if (reader) mrp_2d_draw(cf, w, h, fd.fb_w, fd.fb_h, has_dm ? &dm : nullptr, &v, from, to);
                    else rac1::gs::draw(gs, w, h, fd.fb_w, fd.fb_h, has_dm ? &dm : nullptr, &v, prim_filt, from, to);
                };
                // program 7's surfaces that write Z drawn early, after the 3D's copy (below): with the ambient particles
                const bool surfaces_early = world_3d && g_ambient_particles > 0 && reader && fx_external && movie_pic == nullptr && !fd.fade_held;
                size_t pre_moby = 0;
                if (mrp_moby_active() && g_render_moby && g_render_gs2d && movie_pic == nullptr && !fd.fade_held && !menu_mode && !title) {
                    const size_t mark = moby_mark;
                    if (mark != SIZE_MAX && mark > 0) {
                        const rac1::gs::Viewport pv = g_scaled_scene.on ? g_scaled_scene.scaled(gv) : gv;
                        if (fx_external) {
                            RAC1_PROF_ZONE(kEffects);
                            mrp_fx_draw(cf, w, h, &pv, [&](size_t from, size_t to) { draw_2d(pv, from, to); }, 0, mark);
                        } else {
                            draw_2d(pv, 0, mark);
                        }
                        pre_moby = mark;
                    }
                }
                if (mrp_moby_active()) {  // the MRP's mobys (with RAC1_MRP_DIFF: first both renderers' offscreen, compared)
                    if (s_mrp_diff && !rac1::vk::is_active()) mrp_moby_diff(w, h, &gv, gs, fd.fb_w, fd.fb_h, fd.frame, has_dm ? &dm : nullptr);
                    if (g_render_moby) {
                        RAC1_PROF_ZONE(kMobys);
                        mrp_lighting_ao_moby_mark(true);  // (their pixels marked for the ambient occlusion: gentler on them; nothing unless it is on)
                        if (g_scaled_scene.on) {  // (the render scale's buffer, its viewport)
                            const rac1::gs::Viewport sgv = g_scaled_scene.scaled(gv);
                            mrp_moby_draw(w, h, &sgv);
                        } else {
                            // the full-screen menu's mobys cut at its 4:3 frame (the original's frame ends there)
                            const bool mrp_cut = menu_mode && g_view_widen > 1.0f;
                            if (mrp_cut) {
                                const int cw = static_cast<int>(static_cast<float>(vw) / g_view_widen);
                                if (rac1::vk::is_active()) {
                                    rac1::vk::set_scissor(true, vx + (vw - cw) / 2, vy, cw, vh);
                                } else {
                                    glEnable(GL_SCISSOR_TEST);
                                    glScissor(vx + (vw - cw) / 2, vy, cw, vh);
                                }
                            }
                            g_mrp_moby_keep_scissor = mrp_cut;
                            mrp_moby_draw(w, h, &gv);
                            g_mrp_moby_keep_scissor = false;
                            if (mrp_cut) {
                                if (rac1::vk::is_active()) rac1::vk::set_scissor(false);
                                else glDisable(GL_SCISSOR_TEST);
                            }
                        }
                        mrp_lighting_ao_moby_mark(false);
                    }
                }
                mrp_lighting_ao_pass();  // (the ambient occlusion over the 3D, before the effects and the 2D; nothing unless asked)
                // program 7's surfaces that write Z (the seas, lava, sand) before our ambient particles, which write none: drawn after them,
                // the seas covered the rain, snow and embers in front of them (Batalia's rain). Only with the particles on (the order
                // otherwise the chain's, the translucent effects and the 2D in it still)
                if (surfaces_early) {
                    RAC1_PROF_ZONE(kEffects);
                    const rac1::gs::Viewport sv = g_scaled_scene.on ? g_scaled_scene.scaled(gv) : gv;
                    mrp_fx_draw_surfaces(cf, w, h, &sv, pre_moby);
                }
                if (world_3d && g_ambient_particles > 0) mrp_particles_draw(fd.frame);  // (our ambient particles: nothing unless asked)
                if (world_3d && rac1::graphics_fxaa()) {  // (Options > Display > Anti-Aliasing: on the 3D's own pixels, before the effects and the 2D)
                    RAC1_PROF_ZONE(kFxaa);
                    mrp_fxaa_pass(g_scaled_scene.on ? g_scaled_scene.scaled(gv) : gv);
                }
                if (g_scaled_scene.on) {  // the scaled 3D on the window; the effects and the 2D drawn over it at the window's resolution
                    RAC1_PROF_ZONE(kScaleResolve);
                    g_scaled_scene.end(w, h);
                    if (rac1::vk::is_active()) rac1::vk::set_viewport(vx, vy, vw, vh);
                    else glViewport(vx, vy, vw, vh);
                }
                static const bool s_moby_new = std::getenv("RAC1_MOBY_NEW_TRACE") != nullptr;  // (testing: the mobys that appear, and how they draw)
                if (s_moby_new) {
                    static std::set<uint32_t> seen;
                    std::set<uint32_t> now;
                    uint32_t m = lwu(OV(0x0015ffd8u));
                    for (int guard = 0; guard < 4096 && m != 0 && m < rac1::ee_game_ram_end() && lbu(m + 0x20) != 0xff; ++guard, m += 0x100) {
                        if (static_cast<int8_t>(lbu(m + 0x20)) < 0) continue;
                        const uint32_t key = m ^ (static_cast<uint32_t>(lhu(m + 0xa6)) << 25);
                        now.insert(key);
                        if (seen.count(key) == 0) {
                            bool in_scene = false;
                            if (mrp_moby_active())
                                for (const MrpMoby& sm : mrp_scene_draw().mobys) in_scene = in_scene || sm.moby == m;
                            std::printf("[moby-new] frame %llu moby %08x class %d state %d +0x34 %04x +0x31 %u +0x74 %08x +0x24 %08x in MRP scene %d\n", static_cast<unsigned long long>(fd.frame), m,
                                        lh(m + 0xa6), static_cast<int8_t>(lbu(m + 0x20)), lhu(m + 0x34), lbu(m + 0x31), lwu(m + 0x74), lwu(m + 0x24), in_scene ? 1 : 0);
                        }
                    }
                    seen.swap(now);
                }
                static const bool s_hero_trace = std::getenv("RAC1_HERO_TRACE") != nullptr;  // (testing: the hero in the drawn scene)
                if (s_hero_trace) {
                    const uint32_t hm = hero_view().moby;
                    int in_scene = -1;
                    const MrpMoby* sm = nullptr;
                    if (mrp_moby_active())
                        for (const MrpMoby& m : mrp_scene_draw().mobys)
                            if (m.moby == hm) { in_scene = 1; sm = &m; break; }
                    if (mrp_moby_active() && sm == nullptr) in_scene = 0;
                    std::printf("[hero] frame %llu moby %08x state %d +0x31 %u +0x34 %04x +0x23 %u +0x3c %08x +0x32 %d in MRP scene %d tint a %u far %d deferred %d\n",
                                static_cast<unsigned long long>(fd.frame), hm, hm ? static_cast<int8_t>(lbu(hm + 0x20)) : 0, hm ? lbu(hm + 0x31) : 0, hm ? lhu(hm + 0x34) : 0,
                                hm ? lbu(hm + 0x23) : 0, hm ? lwu(hm + 0x3c) : 0, hm ? lh(hm + 0x32) : 0, in_scene, sm ? sm->tint[3] : 0, sm ? sm->far_lod : 0, sm ? sm->deferred : 0);
                }
                fprof.mark(5);
#ifdef RAC1_DEVTOOLS
                // (free mode's room: another player's movie on the object that shows it, 15.19: a picture facing the view, 2 x 1.5
                // units round its point, drawn over the world; not past 60 units, nor behind the view)
                if (movie_pic == nullptr && !fd.fade_held && !menu_mode && !title && !fd.exiting) {
                    int rw = 0, rh = 0;
                    float at[3];
                    if (rac1::mp::players_room_screen(room_rgba, rw, rh, at, room_serial) && rw > 0 && rh > 0 &&
                        room_rgba.size() >= static_cast<size_t>(rw) * static_cast<size_t>(rh) * 4) {
                        float vp[16];
                        mrp_world_view_proj(vp);
                        const glm::mat4 VP = glm::make_mat4(vp), V = render_view_matrix();
                        const glm::vec3 c(at[0], at[1], at[2]);
                        const glm::vec3 right(V[0][0], V[1][0], V[2][0]), up(V[0][1], V[1][1], V[2][1]);
                        const glm::vec4 cc = VP * glm::vec4(c, 1.0f);
                        if (cc.w > 0.5f && cc.w < 60.0f) {
                            auto px = [&](const glm::vec3& p, float& x, float& y) {
                                const glm::vec4 q = VP * glm::vec4(p, 1.0f);
                                x = static_cast<float>(vx) + (q.x / q.w * 0.5f + 0.5f) * static_cast<float>(vw);
                                y = static_cast<float>(vy) + (q.y / q.w * 0.5f + 0.5f) * static_cast<float>(vh);
                            };
                            float lx, ly, rx, ry, bx, by, tx, ty;
                            px(c - right, lx, ly);
                            px(c + right, rx, ry);
                            px(c - up * 0.75f, bx, by);
                            px(c + up * 0.75f, tx, ty);
                            const int x0 = static_cast<int>(std::min(lx, rx)), x1 = static_cast<int>(std::max(lx, rx));
                            const int y0 = static_cast<int>(std::min(by, ty)), y1 = static_cast<int>(std::max(by, ty));
                            if (x1 - x0 >= 4 && y1 - y0 >= 3 && x1 > vx && x0 < vx + vw && y1 > vy && y0 < vy + vh)
                                room_picture.draw_rect(room_rgba, rw, rh, x0, y0, x1, y1);
                            if (rac1::vk::is_active()) rac1::vk::set_viewport(vx, vy, vw, vh);
                            else glViewport(vx, vy, vw, vh);
                        }
                    }
                }
#endif
                // (the MRP's 3D effects in the primitives' order, the GS replica's runs between them; those before the moby pass drawn above)
                if (fx_external && movie_pic == nullptr && !fd.fade_held) {
                    RAC1_PROF_ZONE(kEffects);
                    mrp_fx_draw(cf, w, h, &gv, [&](size_t from, size_t to) {
                        if (g_render_gs2d) draw_2d(gv, from, to);
                    }, pre_moby, SIZE_MAX, surfaces_early);
                } else if (g_render_gs2d && movie_pic == nullptr && !fd.fade_held) {
                    draw_2d(gv, pre_moby, SIZE_MAX);
                }
                if (rac1::vk::is_active()) rac1::vk::set_viewport(0, 0, w, h);
                else glViewport(0, 0, w, h);
                fprof.mark(6);
            }
            const int prof_capture = rac1::prof::begin(rac1::prof::kFrameCapture);
            if (g_split_overlay_off) {
                // (a split screen's view: the last shown is the composed picture, captured once it is put on the window)
            } else if (!menu_mode && !fd.fade && !fd.vendor_pic && !title && movie_pic == nullptr && !fd.exiting) {
                // the last frame of the game shown: what the frame buffer holds when the pause menu's start stores it (the
                // frame drawn when the menu opens is the gameplay chain drawn as a menu frame here: not that one)
                static const bool lazy_on = std::getenv("RAC1_LAZY_CAPTURE") == nullptr || std::atoi(std::getenv("RAC1_LAZY_CAPTURE")) != 0;
                bool lazy = lazy_on && rac1::vk::is_active() && last_shown.valid() && last_shown.w == w && last_shown.h == h;
#ifdef RAC1_DEVTOOLS
                lazy = lazy && !(menu_imgui && dt::dev_menu_drawing());  // (drawn over the frame after this point)
#ifdef RAC1_NET_LOBBY
                lazy = lazy && !rac1::mp::screens_beside();  // (put in a part of the window after this point)
#endif
#endif
                if (lazy) {
                    g_lazy_shown.pending = true;
                    g_lazy_shown.w = w;
                    g_lazy_shown.h = h;
                    g_lazy_shown.dst = &last_shown;
                } else {
                    last_shown.capture(w, h);
                }
                displayed_is_last_shown = true;
                g_scene_pic.pf_valid = false;
                g_scene_pic.shown = &last_shown;
                g_scene_pic.shown_view[0] = vx;
                g_scene_pic.shown_view[1] = vy;
                g_scene_pic.shown_view[2] = vw;
                g_scene_pic.shown_view[3] = vh;
            } else {
                g_lazy_shown.resolve();  // (not expected: resolved at the frame's start)
                displayed.capture(w, h);  // (the picture shown: what a screen fade darkens)
                displayed_is_last_shown = false;
            }
            if (fd.scene) {
                g_scene_pic.keep(w, h, vx, vy, vw, vh);  // (the picture the game stores after this frame)
                g_scene_pic.prefetch(g_scene_pic.pic, vx, vy, vw, vh);
            }
            rac1::prof::end(prof_capture);
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
            if (!g_split_overlay_off) rac1::mp::page_present(w, h, vx, vy, vw, vh);
#endif
#ifdef RAC1_DEVTOOLS
            if ((menu_imgui || menu_shot) && !g_split_overlay_off) {
                RAC1_PROF_ZONE(kDebugMenu);
                dt::dev_menu_draw(update_shown_draw, presents.ema_ms);
            }
#endif
            const uint64_t shown = fd.frame;  // (the game frame this picture is)
        if (const char* shots = std::getenv("RAC1_SHOTS"); shots != nullptr && !g_split_overlay_off) {  // testing: screenshots at the frames listed
                RAC1_PROF_ZONE(kScreenshots);
                for (const char* q = shots; *q != 0;) {
                    char* e;
                    const unsigned long f = std::strtoul(q, &e, 10);
                    if (e == q) break;
                    if (f == shown) {
                        char fn[64];
                        double fraction = 0;
                        if (render_view_extrap_active(nullptr, &fraction)) {
                            std::snprintf(fn, sizeof fn, "shot_%lu_plus_%03d.ppm", f, static_cast<int>(fraction * 1000));
                            save_ppm(fn, w, h);
                            break;
                        }
                        std::snprintf(fn, sizeof fn, "shot_%lu.ppm", f);
                        save_ppm(fn, w, h);
                        if (g_draw_from_snapshot) break;  // the game can already be in the next step
                        std::printf("[orig] %s: game mode %d step %d scene frame %d music slot +0xc %d dialog state %d\n", fn, lw(OV(0x0015f5c4)), lw(0x0013e050), lw(OV(0x0016c894)),
                                    lh(0x001516d0 + 0x34 + 0xc), lh(0x001516d0 + 0x5a));
                    }
                    q = *e == ',' ? e + 1 : e;
                }
            }
        };
        // a minimised window (Windows: a fullscreen window alt-tabbed out of is minimised, GLFW_AUTO_ICONIFY) has a framebuffer
        // of 0 x 0: nothing is prepared, drawn nor presented (the renderers' buffers, captures and views would be sized from it,
        // their scales divided by its 0; the swap of a minimised window waits for no vsync). The game goes on at 60 game frames
        // a second, as in a window not shown (a host frame of several game frames does not draw the earlier ones either), the
        // host sleeping until the next game frame is due; a pipelined frame waiting is dropped
        {
            int fb_w = 0, fb_h = 0;
            if (!headless) glfwGetFramebufferSize(window, &fb_w, &fb_h);
            const bool zero = (!headless && (fb_w <= 0 || fb_h <= 0 || glfwGetWindowAttrib(window, GLFW_ICONIFIED) != 0)) ||
                              (test_zero_fb(frame) && !g_test_zero_fb_raw);
            if (zero && !(max_frames != 0 && frame >= max_frames)) {
                if (overlap) {  // (minimised meanwhile: the game frames on this thread, the pipelined frame dropped)
                    overlap = false;
                    game_frames();
                }
                if (have_pend) {
                    have_pend = false;
                    mrp_world_drop_frame();
                }
                fprof.end_frame();
                // (the next game frame is due when game_time reaches 0.5; the debug menu holding the game: a frame's time)
                const double wait_s = host_paused ? 1.0 / 60.0 : std::max(0.0, 0.5 - game_time) / 60.0;
                std::this_thread::sleep_for(std::chrono::duration<double>(std::max(wait_s, 0.001)));
                continue;
            }
        }
        int picture_hz = 60;
        {  // the pictures a second asked for: the Frame Rate Cap's in a window (a headless run only with RAC1_EXTRAP=1, or =k pictures a step;
           // 0: never more than 60). A split screen and another game speed keep one picture a step
            static const int x_env = std::getenv("RAC1_EXTRAP") != nullptr ? std::atoi(std::getenv("RAC1_EXTRAP")) : -1;
            bool can = x_env > 0 || (x_env < 0 && !headless);
            can = can && rac1::g_split_views < 2 && game_speed == 1.0;
#ifdef RAC1_DEVTOOLS
            if (!headless && dt::dev_settings().speed != 1.0f) can = false;
#endif
            if (can) {
                const int cap = env_fps_cap >= 0 ? env_fps_cap : headless ? 60 : rac1::graphics_display().fps_cap;
                const bool vsync = !headless && (env_vsync >= 0 ? env_vsync != 0 : rac1::graphics_display().vsync);
                if (x_env >= 2) picture_hz = 60 * std::min(x_env, rac1::display::MOST_PICTURES);
                else picture_hz = rac1::display::picture_rate(cap, headless ? 60.0 : picture_display_hz, vsync);
            }
            static const char* check = std::getenv("RAC1_EXTRAP_CHECK");
            g_extrap_check = check && std::atoi(check) != 0;
            g_frame_extrap = picture_hz > 60 || g_extrap_check;
        }
        // The frame extrapolation (render_view.h; the Frame Rate Cap above 60, RAC1_EXTRAP): a host
        // frame that draws its pipelined frame beside the game thread presents it at its slot, then draws it again up to extrap_k - 1 times,
        // its camera and its mobys' places carried forward along the two steps before it by 1 / extrap_k of a step each, presented
        // 1 / (60 extrap_k) s apart: extrap_k pictures a step, no latency added (the newest step's state, moved on in time). The
        // game's frames, their state and their order are unchanged (the drawing reads only the frame's snapshot, as the first
        // picture's). Only there: the pipelined frames of play; menus, fades, movies, loads, the debug menu open: 60 as before
        int extrap_k = 1;  // (the most pictures a step: the cap's; extrap_pictures chooses how many it draws)
        if (overlap && g_frame_extrap && pend.frame != 0 && pend.split_last == 0) {
            extrap_k = (picture_hz + 59) / 60;
            extrap_shown = extrap_k > 1;
        }
        {  // (Vulkan: the frames' GPU times and, in a window, the present feedback while extrapolating; FIFO when asked)
            static bool timing = false;
            const bool want = g_frame_extrap && rac1::vk::is_active();
            if (want != timing) {
                timing = want;
                rac1::vk::set_frame_timing(want);
                rac1::vk::set_present_feedback(want && rac1::vk::present_feedback_supported());
                if (want) std::printf("[extrap] on: present feedback %s\n", rac1::vk::present_feedback_supported() ? "on (VK_KHR_present_wait)" : "none");
            }
            static const int fifo_env = std::getenv("RAC1_EXTRAP_FIFO") != nullptr ? std::atoi(std::getenv("RAC1_EXTRAP_FIFO")) : -1;
            bool fifo = fifo_env > 0;
#ifdef RAC1_DEVTOOLS
            if (!headless && fifo_env < 0) fifo = dt::dev_settings().extrapolate_fifo;
#endif
            if (rac1::vk::is_active()) rac1::vk::set_force_fifo(want && fifo);
        }
        // the GPU time of the frame two presents ago, to the kind of picture it was
        auto extrap_gpu_note = [&]() {
            if (!rac1::vk::is_active()) return;
            uint64_t fn = 0;
            const double ms = rac1::vk::last_frame_gpu_ms(&fn);
            static uint64_t seen = ~0ull;
            if (ms < 0.0 || fn == seen) return;
            seen = fn;
            const uint8_t kind = g_extrap.kind_of[fn & 15];
            g_extrap.kind_of[fn & 15] = 0;
            if (kind == 1) {
                g_extrap.gpu_step.add(ms);
                g_extrap.sum_gpu_step += ms;
                ++g_extrap.n_gpu_step;
            } else if (kind == 2) {
                g_extrap.gpu_carried.add(ms);
                g_extrap.sum_gpu_carried += ms;
                ++g_extrap.n_gpu_carried;
            }
        };
        // The step's picture (drawn) presented at its slot, then the carried pictures. Each one is drawn for a slot of an even grid,
        // the same distance apart at any rate (extrap_controller.h StepPlan: at 240 Hz 4, 2 or 1 a step; at 144 two or three), its
        // fraction of the step the time it will be shown at, not the time it is drawn at. The step always wins: the pictures are the
        // most the measured costs fit in a step - the main thread's (the step's picture, k - 1 carried ones, the prepare) and the
        // GPU's - and a carried picture that would end past its slot is left out, as is the rest when the next step's prepare and
        // picture would not fit after it. At worst one picture a step, as without
        static const bool extrap_adapt = std::getenv("RAC1_EXTRAP_ADAPT") == nullptr || std::atoi(std::getenv("RAC1_EXTRAP_ADAPT")) != 0;
        static rac1::display::Controller controller;
        auto extrap_plan = [&] {  // (before the step's first picture is drawn: where in the step it is shown)
            static rac1::display::Cadence cadence;
            return cadence.step(picture_hz, extrap_adapt ? controller.choose(picture_hz, g_extrap.step_bad) : 60);
        };
        auto extrap_pictures = [&](uint64_t step, double step_cpu_ms, const rac1::display::StepPlan& plan) {
            using clk = std::chrono::steady_clock;
            ExtrapStats& X = g_extrap;
            const bool paced = !headless || env_fps_cap > 0 || realtime_test;
            const bool fb = rac1::vk::is_active() && rac1::vk::present_feedback_supported();
            X.refresh_ms = 1000.0 / (headless ? picture_hz : picture_display_hz);
            X.cpu_step.add(step_cpu_ms);
            X.sum_cpu_step += step_cpu_ms;
            ++X.n_cpu_step;
            const auto step_ns = std::chrono::nanoseconds(1000000000LL / 60);
            auto wait_until = [](clk::time_point due) {  // (a sleep's wake-up can be late: the last half millisecond on the CPU)
                if (due - clk::now() > std::chrono::microseconds(1000)) std::this_thread::sleep_until(due - std::chrono::microseconds(500));
                while (clk::now() < due) std::this_thread::yield();
            };
            const bool adapt = extrap_adapt;
            X.cpu_carried.tick();
            const int k = plan.count;
            auto into = [&](int ticks) { return step_ns * ticks / plan.hz; };  // (a picture's time in the step)
#ifdef RAC1_DEVTOOLS
            static const char* hitch = std::getenv("RAC1_TEST_EXTRAP_HITCH");
            if (hitch) std::printf("[trial] %llu k=%d hi=%.3f\n", (unsigned long long)X.steps, k, X.cpu_carried.hi());
#endif
            double step_fence = 0.0;
            ++X.k_count[std::clamp(k, 1, rac1::display::MOST_PICTURES)];
            clk::time_point slot;
            {
                RAC1_PROF_ZONE(kPacing);
                if (paced) pacer.wait(60.0);
                slot = paced && pacer.have ? pacer.next : clk::now();  // (the step's slot; late: now, the slots restarted)
                if (paced && plan.first > 0) wait_until(slot + into(plan.first));
            }
            const double late_ms = std::max(0.0, std::chrono::duration<double, std::milli>(clk::now() - slot - into(plan.first)).count());
            X.step_late.push_back(late_ms);
            if (paced && adapt && pacer.have && controller.rephase(late_ms)) {
                slot = pacer.next = clk::now() - into(plan.first);
                ++pacer.resync;
            }
            if (rac1::vk::is_active()) X.kind_of[rac1::vk::frame_number() & 15] = 1;
            {
                RAC1_PROF_ZONE(kPresent);
                presents.swap(window);
            }
            step_fence += rac1::vk::is_active() ? rac1::vk::last_fence_wait_ms() : 0.0;
            extrap_gpu_note();
            X.presented();
            ++X.steps;
            ++X.pictures;
            rac1::prof::frame_picture();
            g_draw_from_snapshot = true;
            rac1::ee_copy_use(true);
            const auto step_end = slot + step_ns + into(plan.next_first());  // (the next step's first picture)
            if (paced) extrap_held = into(plan.first);
            const double reserve_ms = X.cpu_prepare.hi() + X.cpu_step.hi() + 1.0;  // (the next step's prepare and picture, before its slot)
            int why = first_why;
            bool moved = plan.first > 0 && why == kExtrapOk, budget_cut = false;
            for (int j = 1; j < k && why == kExtrapOk; ++j) {
                const auto due = slot + into(plan.at(j));
                const auto t_start = clk::now();
                const double est = X.cpu_carried.any ? X.cpu_carried.hi() : 0.0;
                if (paced && adapt && t_start + std::chrono::duration<double, std::milli>(est + reserve_ms) > step_end) {
                    X.skipped_budget += static_cast<uint64_t>(k - j);
                    budget_cut = true;
                    break;
                }
                if (paced && adapt && t_start + std::chrono::duration<double, std::milli>(est) > due + into(plan.spacing) / 4) {  // (it would be shown a slot late)
                    ++X.skipped_late;
                    budget_cut = true;
                    continue;
                }
                why = render_view_extrap_begin(step, plan.fraction(j));
                if (why != kExtrapOk) break;  // (a cut, a first step: the picture held)
                mrp_world_extrap_apply();
                mrp_moby_extrap_apply();
                moved = true;
                if (rac1::vk::is_active()) X.kind_of[rac1::vk::frame_number() & 15] = 2;
                draw(pend);
                render_view_extrap_end();
#ifdef RAC1_DEVTOOLS
                static bool injected = false;
                if (hitch && !injected && X.carried == std::strtoull(hitch, nullptr, 10)) {
                    injected = true;
                    std::printf("[hitch] %llu\n", (unsigned long long)X.steps);
                    std::this_thread::sleep_for(std::chrono::milliseconds(80));
                }
#endif
                const double cpu_ms = std::chrono::duration<double, std::milli>(clk::now() - t_start).count();
                X.cpu_carried.add(cpu_ms);
                X.sum_cpu_carried += cpu_ms;
                ++X.n_cpu_carried;
                {
                    RAC1_PROF_ZONE(kPacing);
                    if (paced) {
                        wait_until(due);
                        extrap_held = into(plan.at(j));
                    }
                }
                X.carried_late.push_back(std::max(0.0, std::chrono::duration<double, std::milli>(clk::now() - due).count()));
                {
                    RAC1_PROF_ZONE(kPresent);
                    presents.swap(window);
                }
                step_fence += rac1::vk::is_active() ? rac1::vk::last_fence_wait_ms() : 0.0;
                extrap_gpu_note();
                X.presented();
                ++X.pictures;
                rac1::prof::frame_picture();
                ++X.carried;
            }
            X.sum_fence += step_fence;
            X.step_bad = step_fence > 4.0 || late_ms > 3.0 || budget_cut;
            if (why != kExtrapOk) {
                ++X.held;
                ++X.held_why[std::clamp(why, 0, 4)];
            }
            if (moved) {
                mrp_world_extrap_apply();  // (the frame's own clips back)
                mrp_moby_extrap_apply();
            }
            rac1::ee_copy_use(false);
            g_draw_from_snapshot = false;
            if (fb) {
                rac1::vk::poll_presents();
                static std::vector<clk::time_point> observed;
                observed.clear();
                rac1::vk::take_present_times(observed);
                X.completions += observed.size();
            }
            X.report(false);
        };
        // the pipelined frame of the last host frame: drawn now, after this host frame's game frames (its scene built meanwhile)
        bool presented = false;
        // (a split screen's: its last view, the composed picture then complete: kept as the last shown at once, since the update may have
        // opened the pause menu, which stores it, and put on the window by split_show)
        bool split_composed = false;
        uint64_t split_composed_frame = 0;
        auto split_shown_is = [&](int win_w, int win_h) {  // (what a fade darkens and the pause menu's start stores: every view)
            displayed_is_last_shown = true;
            g_scene_pic.pf_valid = false;
            g_scene_pic.shown = &last_shown;
            g_scene_pic.shown_view[0] = g_scene_pic.shown_view[1] = 0;
            g_scene_pic.shown_view[2] = win_w;
            g_scene_pic.shown_view[3] = win_h;
        };
        auto split_scale = [] {
            static const char* s_sc = std::getenv("RAC1_MULTIHERO_SPLIT_SCALE");
            return s_sc != nullptr ? std::clamp(std::atoi(s_sc), 25, 100) / 100.0f : 1.0f;
        };
        auto draw_pend = [&] {
            if (pend.split_last == 0) {
                draw(pend);
                presented = true;
                return;
            }
            g_split_overlay_off = true;
            g_split_scale = split_scale();
            draw(pend);
            g_split.take(pend.split_last, pend.split_views, pend.w, pend.h);
            g_split.keep(last_shown);
            split_shown_is(g_split.w, g_split.h);
            g_split_overlay_off = false;
            g_split_scale = 1.0f;
            std::swap(g_split, g_split_done);
            split_composed = true;
            split_composed_frame = pend.frame;
        };
        // (the composed picture's extras: the debug menu over it, the shots)
        auto split_over = [&](uint64_t shown) {
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
            // One shared menu above the composed views, before captures.
            rac1::mp::page_present(w, h, 0, 0, w, h);
#endif
#ifdef RAC1_DEVTOOLS
            if (!headless || menu_shot) {
                RAC1_PROF_ZONE(kDebugMenu);
                if (!rac1::vk::is_active()) glViewport(0, 0, w, h);
                dt::dev_menu_draw(update_shown_draw, presents.ema_ms);
            }
#endif
            if (const char* shots = std::getenv("RAC1_SHOTS")) {  // (testing: the composed picture at the frames listed)
                for (const char* q = shots; *q != 0;) {
                    char* e;
                    const unsigned long f = std::strtoul(q, &e, 10);
                    if (e == q) break;
                    // (the first split frame shown at or after f, within 8: a host frame that ran behind shows no
                    // picture for some frames, and an exact match missed the shot)
                    static std::vector<unsigned long> s_taken;
                    if (f <= shown && shown - f < 8 && std::find(s_taken.begin(), s_taken.end(), f) == s_taken.end()) {
                        s_taken.push_back(f);
                        char fn[64];
                        std::snprintf(fn, sizeof fn, "shot_%lu.ppm", f);
                        save_ppm(fn, w, h);
                    }
                    q = *e == ',' ? e + 1 : e;
                }
            }
        };
        auto split_show = [&] {  // (the picture draw_pend completed, on the window)
            g_split_done.put();
            w = g_split_done.w;
            h = g_split_done.h;
            split_over(split_composed_frame);
            split_composed = false;
            presented = true;
        };
        update_shown_draw = update_shown;  // (the debug menu's figure: the game thread may write update_shown meanwhile)
        if (overlap) {  // the game frames on the game thread, the pipelined frame drawn meanwhile (from what its prepare took)
            ++g_overlapped;
            have_pend = false;
            rac1::game_thread::run_async(game_frames);
            static const bool gt_serial = std::getenv("RAC1_GT_SERIAL") != nullptr;  // (debug: the game thread joined before the draw)
            if (gt_serial) rac1::game_thread::finish();
            g_draw_from_snapshot = true;
            rac1::ee_copy_use(true);
            const auto draw_t0 = std::chrono::steady_clock::now();
            rac1::display::StepPlan plan;
            first_why = kExtrapOk;
            if (extrap_k > 1) {
                plan = extrap_plan();
                first_ahead = plan.fraction(0);
            }
            draw_pend();
            if (first_ahead > 0.0) render_view_extrap_end();
            first_ahead = 0.0;
            const double draw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - draw_t0).count();
            rac1::ee_copy_use(false);
            g_draw_from_snapshot = false;
            if (extrap_k > 1) {  // the frame extrapolation: this picture shown now, then more carried forward until the next step's
                extrap_pictures(pend.frame, draw_ms, plan);
                presented = false;  // (every picture of this frame presented)
            }
            {
                RAC1_PROF_ZONE(kGameThreadWait);
                const auto j0 = std::chrono::steady_clock::now();
                rac1::game_thread::finish();  // (the game thread's GL / GS requests run here, after the drawing)
                if (extrap_k > 1) {
                    g_extrap.sum_join += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - j0).count();
                    ++g_extrap.n_join;
                }
            }
        } else if (have_pend) {
            have_pend = false;
            if (pend.level != lw(0x0015ed84) || (exiting && !pend.exiting)) {  // (the level changed or left meanwhile: its picture dropped)
                mrp_world_drop_frame();
            } else {
                rac1::frame_picture(true, 0);  // (testing: two heroes over the network, the picture's writes to the simulation put back)
                g_draw_from_snapshot = true;
                rac1::ee_copy_use(true);
                draw_pend();
                rac1::ee_copy_use(false);
                g_draw_from_snapshot = false;
                rac1::frame_picture(false, 0);
            }
        }
        static FrameDraw cur;
        // (a run's last frame drawn at once; testing: so is every frame of the network's two heroes keeping their drawing
        // apart, frame_stages.h g_frame_draw_at_once)
        const bool pipelined_ok = pipeline && !rac1::g_frame_draw_at_once && !(max_frames != 0 && frame >= max_frames);
        // the boot's title: its world passes' view in EE memory while the host prepares and draws the frame (the menu's
        // draw set its own after them), the game's bytes back after (mrp_title_view.h); a title frame is never pipelined
        const bool title_view = boot_active() && mrp_title_view_swap_in();
        const auto prep_t0 = std::chrono::steady_clock::now();
        rac1::frame_picture(true, 1);
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
        // (free mode: this machine's own pause menu over the world that goes on, room_menu.h: its updates on its copy of the
        // game's memory, which stays in place until its frame is drawn)
        bool room_menu = false;
        bool room_live = false;
        // (the world's own picture first, this player's view and HUD, as a gameplay frame of this machine: prepared in the world's
        // memory before the menu's frame swaps its own in, drawn as a view frame that is not shown and kept as `last_shown`, which the
        // menu's frame then draws over. Not pipelined, not extrapolated. A local split screen keeps the still picture)
        static const bool room_live_on = std::getenv("RAC1_ROOM_MENU_LIVE") == nullptr || std::atoi(std::getenv("RAC1_ROOM_MENU_LIVE")) != 0;
        // A held network tick has no new world packets. The previous prepare
        // consumed the draw lists, so a second pass could capture sky alone.
        static uint64_t captured_world = ~uint64_t{0};
        const bool want_live = room_live_on && rac1::g_split_views < 2 && rac1::mp::room_menu_ready() &&
                               !ee_thread_suspended() && !exiting && !boot_active();
        if (want_live && captured_world == game_frame && last_shown.valid() && last_shown.w == w && last_shown.h == h) {
            room_live = true;
        } else if (want_live) {
            if (presented) {  // (a pipelined picture drawn this host frame: shown before this one's frames begin)
                fprof.mark(7);
                RAC1_PROF_ZONE(kPresent);
                presents.swap(window);
                presented = false;
            }
            if (g_mode_at_update == 3) g_mode_at_update = lw(OV(0x0015f5c4));  // (a menu frame's mark from the host frame before: the world's own mode)
            static FrameDraw room_fd;
            rac1::frame_view_swap(true);
            prepare(room_fd, false);
            if (!room_fd.menu_mode && !room_fd.title && room_fd.movie_pic == nullptr && !room_fd.exiting && !room_fd.fade && !room_fd.scene &&
                !room_fd.vendor_pic && room_fd.w > 0 && room_fd.h > 0) {
                g_split_overlay_off = true;  // (a frame of its own, not shown; no debug menu nor screenshots over it)
                draw(room_fd);
                g_split_overlay_off = false;
                last_shown.capture(w, h);  // (a GPU copy, inside the view's frame in Vulkan)
                displayed_is_last_shown = true;
                g_scene_pic.pf_valid = false;
                g_scene_pic.shown = &last_shown;
                g_scene_pic.shown_view[0] = room_fd.vx;
                g_scene_pic.shown_view[1] = room_fd.vy;
                g_scene_pic.shown_view[2] = room_fd.vw;
                g_scene_pic.shown_view[3] = room_fd.vh;
                room_live = true;
            } else {
                mrp_world_drop_frame();  // (not a plain gameplay frame: the still picture, as with the switch off)
            }
            rac1::frame_view_swap(false);
        }
        if (rac1::mp::room_menu_ready() && !ee_thread_suspended() && !exiting && !boot_active()) {  // (else the world's scene stays as its update left it)
            render_view_projection_undo();
            mrp_shadows_begin_frame(false);
            mrp_scene_begin_frame();
            rac1::mrpw::scene_begin_update();
            world_hooks();  // still background or split screen: before swapping in the menu's private RAM
            room_menu = rac1::mp::room_menu_frame();
            mrp_scene_end_frame();
            if (room_menu) g_mode_at_update = 3;
        }
        g_room_live_bg = room_live && room_menu;
        captured_world = g_room_live_bg ? game_frame : ~uint64_t{0};
        if (!room_menu)
#endif
        rac1::frame_view_swap(true);  // (testing: two heroes, another player's view in place for the picture; frame_stages.h)
        split_par = split_par && !exiting && !ee_thread_suspended();  // (the update may have changed them)
        prepare(cur, pipelined_ok || split_par);
        if (g_frame_extrap && overlap) {  // (the frame extrapolation's budget: the prepare that follows the carried pictures)
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - prep_t0).count();
            g_extrap.cpu_prepare.add(ms);
            g_extrap.sum_prepare += ms;
            ++g_extrap.n_prepare;
        } else if (g_frame_extrap) {
            g_extrap.gap();
        }
        const bool pipe_this = pipelined_ok && mrp_world_pending() && !cur.menu_mode && cur.movie_pic == nullptr && !cur.title && !cur.exiting && !cur.fade && !cur.scene;
        // (a split screen's last picture first, unless this frame's last view waits too: then it is put at this host frame's end)
        static uint64_t s_split_frame = ~0ull;
        split_pend = split_pend && split_par && !pipe_this && cur.split_half == (std::min(rac1::g_split_views, 4) == 2 && rac1::g_split_layout != 2) && !cur.menu_mode &&
                     !cur.split_hold && !cur.title && cur.movie_pic == nullptr && !cur.exiting && !cur.fade && !cur.scene && !cur.vendor_pic && game_frame != s_split_frame &&
                     mrp_world_pending() && !(max_frames != 0 && frame >= max_frames);
        if (split_composed && !split_pend) split_show();
        if (pipe_this) {
            pend = cur;
            have_pend = true;
        } else {
            if (presented) {  // (two pictures this host frame: the pipelined one shown first)
                fprof.mark(7);
                RAC1_PROF_ZONE(kPresent);
                presents.swap(window);
            }
            // (local split screen, testing: the frame's own view, then the others, composed: SplitCompose)
            const bool split = rac1::g_split_views >= 2 && rac1::g_split_view_hook != nullptr &&
                               !cur.menu_mode && !cur.split_hold && !cur.title && cur.movie_pic == nullptr && !cur.exiting && !cur.fade && !cur.scene &&
                               !cur.vendor_pic && (std::min(rac1::g_split_views, 4) != 2 || rac1::g_split_layout == 2 || cur.split_half);
            const bool split_menu = cur.split_menu && cur.menu_mode && cur.movie_pic == nullptr && !cur.fade && !cur.scene;
            g_split_overlay_off = split || split_menu;
            if (split_menu) g_split_menu_view = 1, g_split_menu_views = std::min(rac1::g_split_views, 4);
            if (split) {
                g_split_scale = split_scale();
            }
            // an extra view drawn by the game (its packets and the MRP's notes), after the view before it was prepared
            // (each view's drawing is an update's as far as the MRP's notes go: the moby scene, the world passes' ranges
            // and chained notes, the shadows' capture start empty and the moby scene is decoded after it. Without that the
            // views' notes piled up on the frame's: from the third view on the world's notes named a buffer the view had
            // overwritten, the MRP world fell back to walking the chain and hung in particles_vu1, multi-hero-n.md 12.8)
            // (and the game's own projection back first, as before an update: the frame's prepare widened it in EE
            // memory, and the view's render_frame then computed player 1's view block (render_view_setup, which the
            // simulation reads) from the widened projection: the runs parted from the unsplit one, 12.8. The view's
            // prepare widens it again)
            auto split_game_draw = [&](int v) {
                render_view_projection_undo();
                mrp_shadows_begin_frame(g_split_shadows_on);
                mrp_scene_begin_frame();
                rac1::mrpw::scene_begin_update();
                const bool drawn = rac1::g_split_view_hook(v, true);
                mrp_scene_end_frame();
                return drawn;
            };
            // (split_par: view v's picture drawn from what its prepare took, as a pipelined frame's, while the game thread draws
            // view v + 1 in EE memory: multi-hero-n.md 22. `split_next`: that view was drawn)
            const bool par = split && split_par && game_frame != s_split_frame && mrp_world_pending();
            bool split_next = false;
            auto split_draw_beside = [&](FrameDraw& fd, int next) {
                const bool more = next <= std::min(rac1::g_split_views, 4);
                split_next = false;
                if (more) rac1::game_thread::run_async([&split_next, &split_game_draw, next] { split_next = split_game_draw(next); });
                g_draw_from_snapshot = true;
                rac1::ee_copy_use(true);
                draw(fd);
                rac1::ee_copy_use(false);
                g_draw_from_snapshot = false;
                if (more) rac1::game_thread::finish();
            };
            if (par) {
                static bool s_said = false;
                if (!s_said) std::printf("[orig] split screen: the views drawn beside the game's drawing of the next (game frame %llu)\n", static_cast<unsigned long long>(game_frame));
                s_said = true;
                split_draw_beside(cur, 2);
            }
            else draw(cur);
            if (!split_pend) presented = true;
            if (split || split_menu) {
                const int views = std::min(rac1::g_split_views, 4);
                int win_w = w, win_h = h;  // (the window's size: a view of two was drawn at its own, half the height)
                glfwGetFramebufferSize(window, &win_w, &win_h);
                // (the extra views only once per game frame: a host frame that ran no game frame, as the network's held
                // frames give, redraws view 1 and keeps the other parts. Their drawing again over the same game frame
                // flips the packet buffers and runs render_frame with no update between: the networked split's runs hung
                // the renderer, VU1 fed garbage, multi-hero-n.md 13.4)
                const bool fresh = split_menu || game_frame != s_split_frame;
                if (split) s_split_frame = game_frame;
                if (!fresh && g_split_done.w != 0) std::swap(g_split, g_split_done);  // (the parts kept: the last picture's)
                g_split.begin(win_w, win_h, fresh);
                g_split.take(1, views, cur.w, cur.h);
                static FrameDraw split_fd;
                // (each player's own menu over his view's picture, the picture alone for a player with none: multi-hero-n.md 21.4.
                // Over the network, the same menu in every view. The menu in memory before the layers: preparing a layer's
                // frame replaces what the drawers hold of `cur`, and a view of `cur` after it showed the layer's menu)
                for (int i = 0; i < 2 * views && split_menu; ++i) {
                    const int v = i % views + 1;
                    const int kind = rac1::g_split_menu_kind_hook != nullptr ? rac1::g_split_menu_kind_hook(v) : 1;
                    if ((kind == 2) != (i >= views)) continue;
                    if (v == 1 && kind == 1) continue;  // (drawn)
                    g_split_menu_view = v;
                    if (kind == 2) {
                        render_view_projection_undo();
                        mrp_shadows_begin_frame(g_split_shadows_on);
                        mrp_scene_begin_frame();
                        rac1::mrpw::scene_begin_update();
                        const bool in = rac1::g_split_menu_layer_hook(v, true);
                        mrp_scene_end_frame();
                        if (in) {
                            prepare(split_fd, false);
                            draw(split_fd);
                            g_split.take(v, views, split_fd.w, split_fd.h);
                            render_view_projection_undo();
                            rac1::g_split_menu_layer_hook(v, false);
                            continue;
                        }
                    }
                    if (kind == 1) {  // (before any layer: above)
                        draw(cur);
                    } else {
                        if (rac1::vk::is_active()) rac1::vk::begin_view_frame(cur.w, cur.h, 0.0f, 0.0f, 0.0f, 1.0f);
                        int x0, y0, x1, y1;
                        SplitCompose::part(v, views, last_shown.w, last_shown.h, x0, y0, x1, y1);
                        last_shown.blit_part(x0, y0, x1, y1, cur.w, cur.h);
                    }
                    g_split.take(v, views, cur.w, cur.h);
                }
                g_split_menu_view = 0;
                for (int v = 2; v <= views && fresh && split; ++v) {
                    const bool drawn = par ? split_next : split_game_draw(v);
                    if (par && !drawn) {  // (no such view now: its part stays dark; the next one's turn, with nothing to draw beside it)
                        if (v < views) split_next = split_game_draw(v + 1);
                        continue;
                    }
                    if (!drawn) continue;  // (no such view now: its part stays dark)
                    prepare(split_fd, par);
                    if (par) {  // (all its drawing reads is taken: the view's bytes out before the next one's)
                        rac1::g_split_view_hook(v, false);
                        if (v == views && split_pend) {  // (drawn beside the next update)
                            pend = split_fd;
                            pend.split_last = v;
                            pend.split_views = views;
                            have_pend = true;
                            break;
                        }
                        split_draw_beside(split_fd, v + 1);
                    } else {
                        draw(split_fd);
                    }
                    g_split.take(v, views, split_fd.w, split_fd.h);
                    if (!par) rac1::g_split_view_hook(v, false);
                }
                if (split) rac1::g_split_view_hook(0, false);  // (the frame's views done: its packet words back)
                g_split_overlay_off = false;
                g_split_scale = 1.0f;
                if (split_composed) split_show();  // (the frame before's, complete)
                if (!(split_pend && have_pend)) {
                    if (presented && split_pend) {  // (no last view to wait for after all: this one complete too)
                        RAC1_PROF_ZONE(kPresent);
                        presents.swap(window);
                    }
                    presented = true;
                    g_split.put();
                    w = win_w;  // (the debug menu and the shots over the composed picture: the window's size)
                    h = win_h;
                    if (split) {
                        last_shown.capture(w, h);
                        split_shown_is(w, h);
                    } else {
                        displayed.capture(w, h);  // (the menu in every view: what a fade darkens)
                        displayed_is_last_shown = false;
                    }
                    split_over(cur.frame);
                    if (split) std::swap(g_split, g_split_done);
                }
            }
        }
        if (title_view) mrp_world_drop_frame();  // (a pending scene's capture done before the bytes go back: none when drawn)
        mrp_title_view_swap_out();
#if defined(RAC1_DEVTOOLS) && defined(RAC1_NET_LOBBY)
        g_room_live_bg = false;
        if (room_menu) {
            render_view_projection_undo();
            rac1::mp::room_menu_frame_end();
        } else
#endif
        rac1::frame_view_swap(false);
        rac1::frame_picture(false, 1);
        if (max_frames != 0 && frame >= max_frames) {
            if (g_overlapped != 0) std::printf("[game-thread] %llu host frames ran their game frames on the game thread beside the drawing\n", static_cast<unsigned long long>(g_overlapped));
            rac1::game_thread::report();
            pace_report();
            g_extrap.report(true);
            sample_prof_stop();
            mrp_scene_report();
            if (g_extrap_check) extrap_check_report();
            mrp_moby_report();
            mrp_shadows_report();
            mrp_world_report();
            mrp_lod_report();
            mrp_fx_report();
#if defined(__WIIU__) || defined(RAC1_HAS_NATIVE_WORLD)
            mrp_2d_report();
#endif
            mrp_reflect_report();
            rac1::ps2fpu::raw_report();
            rac1::ovl_code_memo_report();
            if (s_mrp_skip_mode != 0)
                std::printf("[mrp-skip] mode %d: chain tags walked dry %llu; verify: skipped skinning's next record equal %llu, different %llu\n", s_mrp_skip_mode,
                            static_cast<unsigned long long>(rac1::gs::gs_global().skipped_tags()), static_cast<unsigned long long>(g_moby_mrp_skip_next_ok),
                            static_cast<unsigned long long>(g_moby_mrp_skip_next_bad));
            save_ppm("screenshot.ppm", w, h);
            if (rac1::vk::is_active()) rac1::vk::end_frame();
            if (std::getenv("RAC1_MOBY_LIST") != nullptr)  // the live mobys near the hero at the end
                for (uint32_t m = lwu(OV(0x0015ffd8)); lbu(m + 0x20) != 0xff && m < 0x01fe0000u; m += 0x100) {
                    const float dx = lwc1(m + 0x10) - hero_view().pos.x, dy = lwc1(m + 0x14) - hero_view().pos.y;
                    if (static_cast<int8_t>(lbu(m + 0x20)) >= 0 && dx * dx + dy * dy < 400.0f)
                        std::printf("[moby-end] %08x class %d state %d fn %08x pos %.1f %.1f %.1f flags %04x\n", m, lh(m + 0xa6), lbu(m + 0x20), lwu(m + 0x74), lwc1(m + 0x10), lwc1(m + 0x14), lwc1(m + 0x18), lhu(m + 0x34));
                }
            break;
        }
        if (!presented) {  // (nothing drawn this host frame: the first pipelined frame)
            fprof.mark(8);
            fprof.end_frame();
            continue;
        }
        fprof.mark(7);
        fprof.work_done();
        int cap = env_fps_cap >= 0 ? env_fps_cap : 60;
        double pace_hz = 0.0;  // (the present's slot, see HostPacer)
        {
            bool game_held = false;
            double speed = 1.0;
            bool vsync = env_vsync != 0;
            if (!headless) {  // (Options > Graphics; RAC1_FPS_CAP / RAC1_VSYNC over it)
                cap = env_fps_cap >= 0 ? env_fps_cap : rac1::graphics_display().fps_cap;
                vsync = env_vsync >= 0 ? env_vsync != 0 : rac1::graphics_display().vsync;
            }
#ifdef RAC1_DEVTOOLS
            if (!headless) {
                const dt::DevSettings& ds = dt::dev_settings();
                game_held = ds.paused || (ds.open && ds.pause_when_open);
                speed = static_cast<double>(ds.speed);
            }
#endif
            pace_hz = static_cast<double>(cap);
            // the game running: its 60 frames a second (times the debug menu's speed) are the most there is to show, whatever
            // the cap above it - Unlimited too: the host frames past them show no new picture (not presented, see "a host frame
            // that ran no game frame"), and without a slot the presents came at the end of each frame's variable work (the
            // jitter HostPacer removes: 3 or 5 refreshes of a 240 Hz display for one game frame)
            static const bool pace_game = std::getenv("RAC1_PACE_GAME") == nullptr || std::atoi(std::getenv("RAC1_PACE_GAME")) != 0;
            // (with Game Speed: at its rate, one host frame a game frame, evenly spaced; faster than the cap, some host frames run two)
            if (pace_game && !game_held && speed >= 1.0) pace_hz = cap > 0 ? std::min(pace_hz, 60.0 * speed * game_speed) : 60.0 * speed * game_speed;
            static const bool wayland = glfwGetPlatform() == GLFW_PLATFORM_WAYLAND;
            if (pace_hz <= 0.0 && vsync && wayland) pace_hz = host_refresh_hz(window);  // (no swap interval there: the display's rate; the game held, cap Unlimited)
        }
        frame_period_ms = pace_hz > 0.0 ? 1000.0 / pace_hz : 0.0;
        {
            RAC1_PROF_ZONE(kPacing);
            // (a headless run paced only when RAC1_FPS_CAP asks: testing the audio at 60 fps; RAC1_REALTIME with RAC1_FPS_CAP=0: as a window with the cap Unlimited)
            if (!headless || env_fps_cap > 0 || (realtime_test && env_fps_cap == 0)) pacer.wait(pace_hz);
        }
        {
            RAC1_PROF_ZONE(kPresent);
            presents.swap(window);
        }
        fprof.mark(8);
        fprof.end_frame();
        if (!headless && pacer.legacy) {
            RAC1_PROF_ZONE(kPacing);
            if (cap > 0) {
                const auto period = std::chrono::nanoseconds(1000000000LL / cap);
                next += period;
                const auto now = std::chrono::steady_clock::now();
                if (now > next + period * 4) next = now;
                std::this_thread::sleep_until(next);
            } else {
                next = std::chrono::steady_clock::now();
            }
        }
    }
    rac::crash::closing();
    pace_report();
    rac1::host_gpu_watch_stop();
    g_extrap.report(true);
    sample_prof_stop();
    rac1::prof::shutdown();
    fprof.report();
    if (fprof.on && !pacer.legacy)
        std::printf("[prof] pacing: %llu frames late for their slot, %llu re-anchored\n", static_cast<unsigned long long>(pacer.late),
                    static_cast<unsigned long long>(pacer.resync));
#ifdef RAC1_DEVTOOLS
    if (menu_imgui) dt::dev_menu_shutdown();
#endif
    if (rac1::vk::is_active()) {
        g_lazy_shown.pending = false;
        displayed.vk_reset();
        last_shown.vk_reset();
        g_split.vk_reset();
        g_split_done.vk_reset();
        g_scene_pic.vk_reset();
        movie_picture.vk_reset();
#ifdef RAC1_HAS_NATIVE_WORLD
        rac1::native_world::shutdown();
#endif
        rac1::vk::shutdown();
    }
    rac1::rumble::shutdown();
    rac1::dualsense::input_close();
#if defined(__WIIU__)
    if (window != nullptr) glfwDestroyWindow(window);
#else
    glfwDestroyWindow(window);
#endif
    if (g_audio_dump != nullptr) std::fclose(g_audio_dump);
    // _Exit skips stdio cleanup. Keep the final partial buffer of page hashes.
    if (ramhash != nullptr && std::fclose(ramhash) != 0) std::perror("RAC1_RAMHASH");
    if (g_mirror_test) {  // (testing)
        snd989_mirror_report();
        if (g_mirror_dump != nullptr) std::fclose(g_mirror_dump);
    }
    audio_out_stop();
    snd989_iop_stop();
#if defined(__WIIU__)
    if (!no_graphics) glfwTerminate();
#else
    glfwTerminate();
#endif
    std::fflush(stdout);
    if (rac1::vuprof::enabled()) rac1::vuprof::report();  // (testing: RAC1_VU_PROF)
    rac1::vu0::fallback_report();  // (testing: RAC1_VU_FALLBACK)
    rac1::vu1::fallback_report();
#if defined(__WIIU__)
    if (no_graphics_skip && s_mrp_skip_mode == 2)  // (the graphics path's own report is at its last frame)
        std::printf("[mrp-skip] verify: skipped skinning's next record equal %llu, different %llu\n", static_cast<unsigned long long>(g_moby_mrp_skip_next_ok),
                    static_cast<unsigned long long>(g_moby_mrp_skip_next_bad));
#endif
    rac1::hand_check_report();  // (testing: RAC1_PERF_MOBY_DRAW=2)
    rac1::lvd::registry_verify_end();  // (testing: RAC1_LD_VERIFY)
    rac1::lvd::read_report();  // (testing: printed when RAC1_LD_READ is set or with RAC1_LD_READ_CHECK: the misses)
    rac1::sound_state_report();  // (testing: printed with RAC1_SOUND_STATE=native)
    rac1::inventory_state_report();  // (testing: printed with RAC1_INVENTORY=native)
    rac1::hero_state_report();  // (testing: printed with RAC1_HERO=native)
    rac1::cameras_state_report();  // (testing: printed with RAC1_CAMERAS=native)
    rac1::mobys_state_report();  // (testing: printed with RAC1_MOBYS=native)
    rac1::tables::report();  // (testing: printed when RAC1_CACHE_TABLES is set or with RAC1_CACHE_TABLES_CHECK)
    if (std::getenv("RAC1_VU0_CHAIN") != nullptr) std::fprintf(stderr, "[vu0-chain] %016llx\n", static_cast<unsigned long long>(rac1::vu0::chain_hash()));
    behav_trace_shutdown();
    rac1::progress::finish();  // (the launcher's progress.json: the time played since its last write)
#if defined(RAC1_NET_LOBBY)
    rac1::mp::net_play_at_exit();  // (the network session left, its members told: std::_Exit below runs no atexit handler)
#endif
    rac1::platform::process_end();  // (std::_Exit runs no atexit handler)
    if (g_restart_after_exit) {  // the GPU / Renderer rows' Restart now: the same program, arguments, environment and folder (a test's trigger dropped)
        rac1::platform::unset_environment("RAC1_RESTART_TEST");
        rac1::platform::set_environment("RAC1_RELAUNCHED", "1");
        std::printf("[restart] starting the game again\n");
        std::fflush(stdout);
        if (!rac1::platform::relaunch_self(g_argc, g_argv)) std::fprintf(stderr, "[restart] the game could not be started again: start it by hand\n");
        else std::_Exit(0);  // (Windows: the new process runs; POSIX never gets here)
    }
    rac1::update_check::run_update();
#if defined(__WIIU__)
    if (ramhash != nullptr) std::fclose(ramhash);  // (no _Exit here: the file's last frame written)
    return 0;  // (the Wii U: back to ports/wiiu/game's main, which goes back to the menu; no GL objects there)
#else
#if defined(__SANITIZE_ADDRESS__)
    __lsan_do_leak_check();  // (an AddressSanitizer build: std::_Exit skips LeakSanitizer's own check at exit)
#endif
    std::_Exit(0);  // the renderers' static GL objects would be freed after the context is gone
#endif
}
