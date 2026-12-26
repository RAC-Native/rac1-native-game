# RAC1 on the shared engine (rac-engine)

The branch `dev` builds the game on **[rac-engine](https://github.com/RAC-Native/rac-engine)**, the engine that
the native ports share (rac1, rac2, rac3, later Deadlocked). This page says how the two fit together: what comes from
the engine, what stays in this repository, how to get and update the engine, and how a change moves between them.
`main` and the 0.8.x releases do **not** use the engine. Everything here is about `dev` (`native/1.0`, the branch this
work had until 2026-12-19, is merged into it) and the short-lived branches made from it.

State of 2026-12-23: `engine/` pinned at rac-engine release **v0.1.24** (`RAC_GAME_ENGINE_VERSION 0.1.24`).
The sections below "What comes from the engine" were written on 2026-12-14; the module list is today's.

## Getting it, updating it

The engine is the git submodule `engine/`, pinned to one engine release (a tag `vX.Y.Z` on rac-engine's `dev`, never a
commit between two releases: [Branches](branches.md#the-engine-pin)). A build always uses exactly that commit.

```sh
git clone -b dev --recurse-submodules https://github.com/RAC-Native/rac1-native-game.git
# after every git pull:
git submodule update --init
git submodule status     # no "+" or "-" before engine: engine/ is at the pinned commit
```

- `./setup.sh` (`setup.cmd`) runs `git submodule update --init --recursive` itself and stops when `engine/` is missing,
  not at the pinned commit, or has local changes (`tools/setup.py`, `engine_check`). `play.cmd`'s check counts a wrong
  `engine/` as "a setup is due".
- A source zip (GitHub's "Download ZIP", a release's, the ones `tools/launcher` and `--update` unpack) has no submodule:
  `engine/` is empty. The setup then downloads the pinned engine itself (`engine_fetch_zip`): the zip carries its own commit
  (`tools/source-commit.txt`, filled by `git archive`), GitHub's API says which engine commit that one pins, and
  `engine/.setup-engine-commit` records what was unpacked. A build without the setup still stops with "engine/ (the
  submodule rac-engine) is empty".
- **Working on the engine and the game together:** `cmake -DRAC_ENGINE_DIR=<a rac-engine checkout>` builds that checkout
  instead of `engine/`. Never commit changes inside `engine/`: engine work goes to rac-engine, then the pin moves.

## How the game plugs in

The engine is a set of CMake targets `rac::<module>`. The game describes itself before `add_subdirectory(engine)`
(`CMakeLists.txt`, "RAC1's description"), and the engine builds only what the game asks for:

| Setting | RAC1's value | What it does |
|---|---|---|
| `RAC_GAME_ID`, `RAC_GAME_NAME`, `RAC_GAME_NAMESPACE` | `1`, `rac1`, `rac1` | the game's identity, in the engine's code and logs |
| `RAC_GAME_APP_NAME` | `rac1-native` | the settings and data folders (`~/.config/rac1-native`, `~/.local/share/rac1-native`, `%APPDATA%\rac1-native`) |
| `RAC_GAME_ENV_PREFIX` | `RAC1_` | every environment variable the engine reads keeps its `RAC1_` name ([Environment variables](env-vars.md)) |
| `RAC_GAME_REQUIRED_OPTIONS` | `-frounding-math -ffp-contract=off -fno-strict-aliasing` | compiler flags the engine checks the game builds with |
| `RAC_GAME_MODULES` | see below | the modules taken from the engine |
| `RAC_KNOB_*` | see below | where RAC1's behaviour differs from rac3's, a knob chooses RAC1's |
| `RAC_GAME_PS2_GROUPS` | see below | the PS2 runtime's groups taken, and the form of each |
| `RAC_GAME_PROFILER_ZONES` | `src/rac_game/profiler_zones.def` | RAC1's profiler stages and zones |

The old headers stay at their old paths as **forwarding headers** (`#include <rac/...>`), so the game's code did not
change: `runtime/kernel/ee_memory.h` now includes `engine/src/rac/ps2/ee_memory.h`, and so on.

## What comes from the engine

`RAC_GAME_MODULES pad platform io audio vk_safety profiler jobs vk verify ps2 content edit skin control input ui`, and
`net` with `RAC1_NET_LOBBY` (on by default): the multiplayer. The table below describes the modules of 12-14; `skin` (the
heroes' skins), `control` (the movement and aiming styles), `input` (the input mapping), `ui` (the mouse in the menus) and
`net` are described in the engine's own documents (`engine/docs/skins.md`, `control-styles.md`, `menu-pointer.md`,
`online.md`).

| Module | What it is | It replaced, in this repository | Forwarding headers |
|---|---|---|---|
| `core` | the environment lookup with the game's prefix, the game's description | (new) | |
| `platform` | the operating system: the coroutine and its hand-written switch, files, folders, processes, threads, GPU choice helpers | `src/platform/*.cpp`, `coroutine_*.S`, `ctx_switch.h` | `src/platform/platform.h` |
| `io` | mapped files, the byte reader | `src/io/mapped_file`, `byte_reader` | `src/io/mapped_file.h`, `byte_reader.h` |
| `audio` | the high precision mix's output limiter | `src/host/audio_limiter` | `src/host/audio_limiter.h` |
| `pad` | gamepad rumble, the DualSense's output report and its Bluetooth input on Windows | `src/host/rumble.cpp`, `dualsense.cpp` | `src/host/rumble.h`, `dualsense.h` |
| `profiler` | the frame profiler (debug menu > Profiler, `RAC1_PROFILER_*`), with RAC1's zones | `src/profiler/*.cpp` | `src/profiler/host_profiler.h` |
| `jobs` | the job pool: the renderer's scene building spread over the cores | `src/jobs/job_pool.cpp` | `src/jobs/job_pool.h` |
| `vk_safety` | the Vulkan renderer's safety net: the markers that send the next start to OpenGL when a Vulkan run went wrong ([Vulkan](vulkan.md#when-vulkan-cannot-start)) | `src/host/vk_safety` | `src/host/vk_safety.h` |
| `vk` | the Vulkan device context: instance, device, swapchain, frames, the GPU row (Options > Display > GPU) | `runtime/vk/vk_context.cpp` | `runtime/vk/vk_context.h` |
| `verify` | the behaviour trace's file and the bridge guard's core | parts of `src/host/behav_trace`, the guard | (RAC1's writer stays in `src/host/behav_trace.cpp`) |
| `ps2` | the PS2 runtime: EE memory and journal, the R5900 and VU interpreters, VU0, VU1, the XGKICK parse, the EE thread and timer, the SIF, the IOP's RAM and sound driver, the movie hardware, the GS replica, the disc | `runtime/{kernel,ee,vu,iop,sif,ipu,gs}/*.cpp` | `runtime/*/*.h` |
| `content` | the content file system: the mods' mounts and overrides, the cookers | the file lookup of `runtime/kernel/mods.cpp` | (linked by `rac1_runtime`, `rac1_setup`) |
| `look` | the modern look: the ambient occlusion's and the sun rays' GLSL, the levels' light files (`look.h`), the point lights' and the surface materials' GLSL and table (engine `docs/graphics.md`) | parts of `src/game/render/mrp_lighting.{h,cpp}`, `mrp_materials_glsl.inc`, `mrp_pixel_light_glsl.inc` | |
| `games`, `formats`, `borrow` | the player's other games and their discs, a texture read from one | what the mods borrow, `runtime/kernel/mods_borrow.cpp` | (linked by `rac1_mods_borrow`) |
| `mods` | the mods' choices (`mods.txt`) and the Mods page's rows, words and presses | parts of `runtime/kernel/mods.cpp` and `src/game/enhance/mods_menu.cpp` | (linked by `rac1_runtime`, `rac1_game`) |
| `edit` | the editor's link: the game in edit mode, driven by the engine's editor | (new: `src/host/edit_mode.cpp` is RAC1's side) | |

**The PS2 runtime's groups** (`RAC_GAME_PS2_GROUPS`, the engine's `docs/a5.md`). A group without a form is shared code,
the same for every game; `=rac1` takes RAC1's own form of it, kept in the engine beside the other games' forms
(`engine/src/rac/ps2/forms/<group>/rac1/`):

| Shared | RAC1's form |
|---|---|
| `xgkick`, `ee_memory`, `ee_interp`, `vu_interp`, `vu0`, `sif` | `vu1`, `iop` (989snd's IOP side, streams), `movie` (the IPU, MPEG-2 through libavcodec), `gs_emu` (the GS replica), `disc` |

**The knobs** RAC1 sets, where its behaviour differs from rac3's: `COROUTINE 1` (the hand-written switch),
`WIN32_THREAD_LIST 1`, `JOBS_ONE_CALLER 1`, `JOBS_PLACED 0`, `VK_RAY_TRACING 1` (Water Reflections' RT values),
`VK_GPU_CHOICE 1`, `VK_PERF 0`, `GUARD_FULL 1`, `TRACE_FLUSH 0`, `EE_SESSION 1` (the custom levels' session RAM),
`EE_ACCESSORS` (from `RAC1_INLINE_HELPERS` / `RAC1_ACCESSORS_INLINE`), `FPU_ARM_FZ 1`, `FPU_RAW 1`, `EE_INTERP 1`,
`VU_INTERP 1`, `VU0_INTERLOCK 0`, `SIF_FULL 0`. Each knob is described in the engine's `src/rac/<module>/CMakeLists.txt`.

## What stays in this repository

- **The game**: `src/game/` (the port of the game's code, the levels, the mobys, the hero, the menus), the generated
  code from your disc, and the per-level overlays.
- **The renderer**: the MRP (`src/game/render/`), its lighting (shadows, relighting, what lights a frame, the
  water's reflection), particles; the OpenGL path of the GS
  replica (`runtime/gs/gs_draw`, `gs_renderer`, `gs_blend`, `static_geom_cache`); Metal (`runtime/mtl/`). The engine
  gives the Vulkan device, not the drawing. See [Rendering](rendering.md), [Vulkan](vulkan.md), [Metal](metal.md).
- **The host**: `src/host/` (main and the frame loop, the window, the input mapping, the audio output, test scripting,
  the update check, `progress.json`), `src/setup/` (the setup mode), `src/formats/` (the file formats),
  `src/_devtools/` (the debug menu).
- **What is still RAC1's own in the runtime**: `runtime/kernel/ee_copy` (the drawing's copy of memory),
  `bootstrap`, `mods.cpp` (the mods' loading over `rac::content`), `runtime/level/` (the overlay loader),
  `runtime/ee/game_thread.cpp`.
- **Saves, settings, the mod SDK** (`sdk/rac1_mod.h`, [The mod SDK](sdk.md)) and the enhancements.

## Not on `dev` yet

These come later, each with its own engine release:

- **The native world and character renderer** of 12-14 (it was on the branch `native/world-renderer`, with the engine's
  `integ/rac1-scene`; both branches were retired on 2026-12-19), off by default.
- **The shared camera** (engine `docs/camera.md`), the GPU device facade (`docs/gpu-device.md`).
- `gs`, `gs_gpu` (the GS replica drawn on the GPU) are rac2's and Deadlocked's, not RAC1's.

## How a change moves

1. Engine code changes in rac-engine, on its `dev` (through a short-lived branch), with its tests (`ctest`), and a release
   `vX.Y.Z` is tagged for it.
2. A commit here moves the pin to that release (`Engine vX.Y.Z: ...`), with `RAC_GAME_ENGINE_VERSION` and RAC1's side of
   the change if there is one. `tools/check_engine_pin.py` (and the pre-push hook) refuse any other pin.
3. RAC1's checks run on that pin (targeted and smoke tests on work branches; the full gate before a release).
4. A build never mixes: one pin, one engine.

The engine's own documentation: [`docs/README.md`](https://github.com/RAC-Native/rac-engine/blob/dev/docs/README.md)
on rac-engine's `dev` (every document); in `engine/` at the pin, `engine/docs/DESIGN.md`
(the layout and the rules), `engine/docs/a5.md` (the PS2 runtime), `engine/docs/modding.md` and `editor.md` (mods,
the editor), `engine/docs/online.md` (online play).
