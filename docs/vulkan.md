# The Vulkan renderer

The default backend of the renderer, beside OpenGL: Options > Display > **Renderer** (Vulkan or
OpenGL), or `RAC1_RENDERER=vulkan` / `opengl` for one run. It draws exactly what the OpenGL path
draws - the [MRP](rendering.md) world, sky, mobys, particles, effects, VU1 program 7's water and
lava surfaces and drop shadows, the [modern lighting](lighting.md) (sun cascades, point lights and
their shadow cubes, ambient occlusion, sun rays, emissive surfaces, [materials](materials.md)), the
[ambient particles](particles.md) and the 2D - from the same scene the game's own render code
decides; only the API calls differ. Nothing of the game's state depends on it.

The renderer is read once, when the window is made: a change on the Graphics page takes effect at
the next start. When Vulkan cannot start, or the last Vulkan run went wrong, the game opens with
OpenGL and says why (see [When Vulkan cannot start](#when-vulkan-cannot-start)); the saved choice is
kept.

Until the player chooses the row, the preferences say `renderer auto`: Vulkan in a window (OpenGL when
it cannot start, as above; the row shows the renderer running), OpenGL in a headless run, so the
tests' pictures do not move (`RAC1_RENDERER=auto` takes the auto path headless too). Choosing the row
writes the choice (`renderer opengl`, `renderer vulkan`, or `renderer d3d12` for DirectX 12 on Windows, which the two markers below cover too) with `renderer_set 1`. A preferences file
without `renderer_set` (0.5.0 to 0.7.x wrote `renderer opengl` as their default) is read as auto: those
players move to Vulkan once, and Options > Display > Renderer takes them back to OpenGL; `renderer
vulkan` stays. Versions up to 0.7.x read `auto` as OpenGL.

At the start the log names the device (`[vk] <name>, Vulkan x.y.z, driver ...: push constants N
bytes, subgroup S`) and checks what the renderer relies on: the features (dynamic rendering,
synchronization2, scalar block layout, cube arrays, multi-draw indirect, depth clamp, clip
distances, dual-source blending, subgroup ballot in fragment shaders), the limits (128 bytes of push
constants, 24 samplers a stage) and the target formats. A missing one is listed (`[vk] missing:
...`) and the next device is checked, then OpenGL. A few are optional and only turned off (`[vk] not there,
turned off: ...`): without `shaderFloat64` the tfrags are made on the CPU instead of by the compute
shader (the same picture), and without `samplerAnisotropy` there is no anisotropic filtering. Every
pass keeps to 128 bytes of push constants, the least a device may have (the ambient occlusion's
parameters are in a uniform buffer). When the driver stops the GPU
(`VK_ERROR_DEVICE_LOST`), the log says so once: the picture stays black while the game runs on, and
the next start is on OpenGL (below).

The tfrags are also made on the CPU on an Intel GPU of generation 9 or older (Skylake to Comet
Lake, the UHD 620 among them; by the PCI device ID), whose doubles are slow: on a UHD 620 under
Windows the first frame of Novalis lost the device (Windows resets a GPU whose work runs past about
2 s, #113). Elsewhere a level's first tfrag dispatch goes in chunks of 64 pieces, each its own
submit, waited for and timed; when its cost per piece puts a big level's frame (1500 pieces) past
12 ms, the tfrags are made on the CPU for the rest of the session. The log has a line for each
(`[mrpw tfrag] ...`). `RAC1_TFRAG_CPU=1` asks for the CPU, `=0` for the GPU whatever the device. Every
chunk is full: a frame's last one, or a frame of fewer than 64 pieces (most levels start on their arrival's
few tfrags, 10 to 56 pieces), is filled up with the same frame's pieces again, which write the same vertices,
so its time is 64 pieces' work and not mostly the GPU starting up. The timing ends after 512 pieces (8 frames
at most) or 30 frames, and the frames after it go as one dispatch.
The world's fragment shader picks its texture unit in a loop over the units its subgroup holds;
the loop stops after 16 rounds (there are 16 units), so a driver that runs it wrong cannot hang
the GPU.

## When Vulkan cannot start

Every start that asks for Vulkan passes these, each with its line in the log; when one fails the
game opens with OpenGL:

1. The build has the shaders (`glslc` was there when it was built: the setup requires it).
2. A Vulkan loader and driver of version 1.3.
3. A device: every Vulkan 1.3 device that can show the window is checked against the list above,
   the best first (a discrete GPU, then an integrated one, then the others: `[vk] <name> cannot run
   the Vulkan renderer: trying <next>`), and the first that passes is used. A laptop whose discrete
   GPU misses something plays Vulkan on its integrated one.
   Options > Display > GPU (or `RAC1_GPU`) puts a chosen device first; see [Choosing the GPU](#choosing-the-gpu).
4. The last Vulkan run, by two markers in the settings' folder ($XDG_CONFIG_HOME/rac1-native,
   %APPDATA%\rac1-native on Windows): `vk_start_pending` is written before Vulkan starts and removed
   after 600 frames or when the game closes normally, so finding it means the last start crashed
   (in the driver, the pipelines' making or the first frames); `vk_failed` is written when the GPU
   is lost (`VK_ERROR_DEVICE_LOST`, as on the UHD 620 of #113). Either one sends every start to
   OpenGL until the player chooses the Renderer row again, which removes both, so a start that
   crashes is not tried again at every start. A lost GPU also closes the game with a message that says so
   (in a window; `src/host/host_window.h`). They count only for Vulkan chosen in the options or
   by auto (`RAC1_RENDERER=auto` too): `RAC1_RENDERER=vulkan` neither reads nor writes them, and a headless run uses them only with
   `RAC1_VK_MARKERS=1`. Not on macOS (Metal, the one renderer there).

The game then logs one line with the reason, which the [launcher](launcher.md) shows under its
status when the game has closed:

```
[renderer] OpenGL instead of Vulkan: the graphics device lacks dynamicRendering ...
```

and Options > Display > **Renderer** shows the renderer running beside the choice, `Vulkan
(OpenGL)` (under auto, the renderer running alone: `OpenGL`), with the reason in the row's help (in the game's language: no shaders, no driver, no
Vulkan 1.3, no GPU, missing features, could not start, the last start crashed, the GPU stopped;
"from the next start" after the row was changed during the session, RAC1_RENDERER when that
variable chose).

Each path can be tried headless with fake failures: `RAC1_VK_FAIL=loader` (no loader), `check`
(every device fails the check), `first` (the best device fails it: the next one is used), `crash`
(the game ends at the 120th Vulkan frame, as by a crash), `lost` (a lost device at the 120th
frame); more than one with commas. The markers need the Renderer row's Vulkan (a preferences file
with `renderer vulkan`, `RAC1_ADVANCED=1`), or `RAC1_RENDERER=auto`, and `RAC1_VK_MARKERS=1`:

```sh
mkdir -p /tmp/vkt/rac1-native && printf 'renderer vulkan\n' > /tmp/vkt/prefs.txt
export XDG_CONFIG_HOME=/tmp/vkt RAC1_GRAPHICS_FILE=/tmp/vkt/prefs.txt RAC1_ADVANCED=1 RAC1_VK_MARKERS=1 RAC1_HEADLESS=1
RAC1_VK_FAIL=crash RAC1_FRAMES=300 ./build/rac1-native   # ends at frame 120, vk_start_pending left
RAC1_FRAMES=300 ./build/rac1-native                      # [renderer] OpenGL instead of Vulkan: the last Vulkan start did not finish ...
```

## How it is built

- `runtime/vk/vk_context.{h,cpp}`: the device, the swapchain, the frames in flight (2), a 32 MB
  ring per frame for the per-frame data (vertices, uniforms, uploads), transient descriptor pools
  reset each frame, a sampler cache, render targets with dynamic rendering, and helpers that mirror
  the GL calls the renderer used (viewport, scissor, a stack of targets, blits, copies, uploads,
  readbacks). The loader is [volk](https://github.com/zeux/volk) (no Vulkan SDK needed to build);
  the headers are Vulkan-Headers. Both come with the build (`cmake/dependencies.cmake`).
- The scene is drawn into an RGBA8 colour image with a depth-and-stencil image (D32S8, else D24S8)
  in OpenGL's orientation (row 0 the bottom), blitted onto the swapchain at the present. The
  depth uses OpenGL's -1..1 range (`VK_EXT_depth_clip_control`) and the last vertex provokes
  (`VK_EXT_provoking_vertex`), so the shaders' arithmetic is OpenGL's.
- Each rendering module keeps its OpenGL code and gains a Vulkan branch (`vk::is_active()`):
  `mrp_2d.cpp` (the 2D: the same vertices and runs as OpenGL's, built once, drawn with Vulkan pipelines
  keyed by their blend, depth and colour-mask state), `runtime/gs/gs_draw.cpp` (the GS replica, the
  faithful path: `draw_vk`),
  `mrp_world_renderer.cpp`, `mrp_tfrag_gpu.cpp` (the tfrag compute shader), `mrp_moby_renderer.cpp`,
  `mrp_fx.cpp`, `mrp_shadows.cpp`, `mrp_lighting.cpp`; `orig_main.cpp`'s frame (the clears, the
  render scale's buffer, the frozen frames of the menus and fades, the movies, the screenshots).
  The last frame of the game shown is kept in the 3D's colour image (cleared only at the next frame's start) and copied for the
  pause menu, a fade or a store only when one of them reads it (OpenGL draws into the window's own framebuffer, gone at the swap:
  it copies every frame). The tfrag compute shader's resident colours are a buffer per frame in flight, each brought up to date
  when its frame comes (the changes of the uploads it missed), so the frame before's compute never reads colours being written.
- The shaders are GLSL in `tools/gen_vk_shaders.py` (the OpenGL ones, made Vulkan's: push
  constants and descriptor sets instead of uniforms), compiled to SPIR-V **at build time** by `glslc`
  (shaderc, part of the Vulkan SDK; the `glslc` package on Debian / Ubuntu / Fedora, `shaderc` on
  Arch, `mingw-w64-clang-x86_64-shaderc` in MSYS2) or `glslangValidator`, into the build directory
  (`build/generated_vk/`). Nothing generated is kept in the repository. The setup requires `glslc`
  (on Linux and Windows; the private MSYS2 that `setup.cmd` and the launcher download on Windows
  includes it) and configures the build with `-DRAC1_VULKAN=REQUIRED`, which stops at the
  configuration when no compiler is found. A bare `cmake` (`RAC1_VULKAN=AUTO`, the default) without
  either compiler still builds, with the renderer left out (its shaders empty: it never starts). The
  compiler chosen is written to `build/generated_vk/compiler.txt`, which the shaders depend on: a build
  configured again after glslc is installed makes them (the setup configures again by itself when the
  build has none and a compiler is there now).
- The driver's compiled pipelines are kept between starts in `vk_pipeline_cache.bin` in the settings'
  folder (a `VkPipelineCache`, read back when its header is this device's and driver's), so a start
  after the first creates them faster. Not used headless unless `RAC1_VK_PIPELINE_CACHE=1`;
  `RAC1_VK_PIPELINE_CACHE=0` turns it off.
- The debug menu (ImGui's Vulkan backend) and the Profiler work with it: the GPU's time per stage
  from Vulkan timestamps (a query pool, read back frames later, never waited for), the GPU's memory
  from `VK_EXT_memory_budget`, and "Count Vulkan allocations" (the renderer's images and buffers by
  use) in place of the GL object count. The debug crosshair's world point (the Lighting tab) reads
  the depth two frames late, without a wait.

Requirements: Vulkan 1.3 (dynamic rendering, synchronization2, shaderDemoteToHelperInvocation: glslc compiles `discard` to it), with `samplerAnisotropy`,
`fillModeNonSolid`, `imageCubeArray`, `multiDrawIndirect`, `drawIndirectFirstInstance`,
`depthClamp`, `depthBiasClamp`, `shaderClipDistance`, `dualSrcBlend`, `shaderFloat64` (the tfrag
compute shader's EE rounding), `shaderInt64` and scalar block layout; `hostQueryReset` for the
profiler's GPU times.

## Performance

Measured headless and unpaced (each frame as fast as it goes) on the development machine (Ryzen AI 9
HX 470, Radeon 890M integrated, Mesa 26: radeonsi for OpenGL, RADV for Vulkan), with Lighting High,
Dynamic Shadows, Ambient Occlusion SSAO, Level of Detail High, Fill Screen; frames 1801 to 2400 of
`RAC1_GOTO=<level>@60 RAC1_SIM_INPUT=forward`, `RAC1_PROFILER_DUMP=600`. Frame time in ms (fps),
the main thread's own work, the GPU's busy time from the timestamps (the kernel's account in
brackets). Run to run, the frame rates vary by about 5 % (Veldin 1920x540 again: OpenGL 134 fps,
Vulkan 162):

| Scene | OpenGL frame | Vulkan frame | OpenGL main / GPU | Vulkan main / GPU |
|---|---|---|---|---|
| Veldin 1920x540 | 7.92 (126) | 5.87 (170) | 6.67 / 6.73 (5.53) | 4.55 / 4.10 (4.20) |
| Aridia 1920x540 | 11.78 (85) | 10.41 (96) | 8.72 / 7.75 (7.11) | 7.97 / 6.51 (7.09) |
| Kerwan 1920x540 | 10.68 (94) | 9.66 (104) | 8.46 / 7.40 (6.90) | 7.67 / 6.25 (6.54) |
| Rilgar 1920x540 | 11.16 (90) | 10.73 (93) | 9.58 / 7.56 (6.72) | 8.51 / 6.45 (6.46) |
| Veldin 3840x1080 | 11.35 (88) | 9.30 (107) | 9.49 / 10.60 (8.91) | 7.46 / 7.83 (8.60) |
| Aridia 3840x1080 | 13.87 (72) | 14.20 (70) | 10.68 / 11.04 (10.98) | 10.84 / 10.00 (10.04) |
| Kerwan 3840x1080 | 13.85 (72) | 13.40 (75) | 10.91 / 11.38 (9.85) | 10.36 / 9.55 (9.90) |
| Rilgar 3840x1080 | 12.84 (78) | 12.56 (80) | 11.03 / 10.14 (9.40) | 9.98 / 8.77 (9.24) |

Both are bound by the main thread (the game's own code, the same in both, is most of it). Vulkan's
GPU time is lower, mostly in the sun's cascades and the mobys (the casters' and the mobys' draws
cost less to submit); the occlusion and the world cost the same. Its CPU work in the draw itself is
a little higher where the frame's data is copied into the frame's ring (a "Draw (other)" stage of
1.4 to 4.9 ms against OpenGL's 1.1 to 2.3, where the driver does that copy on its own thread); in
all, the main thread works the same or less. The process's resident memory is about 70 MB lower;
its VRAM about 80 to 160 MB higher as measured (128 MB of it the two frame rings, which a frame used about 6 MB of: since made 32 MB each)
and its GTT lower.

## What it does not do

- The legacy host renderers (the old world, sky and moby drawers, `RAC1_TITLE_HOST`,
  `RAC1_MOBY_GPU`): not drawn. With the MRP world off (`RAC1_MRP=0`, `RAC1_WORLD_MRP=0`) the world
  comes from the frame's VU1 chain through the GS replica (as `RAC1_WORLD_FAITHFUL=1`), so
  `RAC1_MRP=0` is not the OpenGL path's picture.
- The testing comparisons that draw both renderers offscreen (`RAC1_MRP_DIFF`, `RAC1_MOBY_DIFF`,
  the world check), the debug menu's Wireframe and Shading views, `RAC1_FRAME_PROF=2`'s GPU columns
  (the Profiler's own timings work), `RAC1_LAMP_SCAN` and `RAC1_SUN_COVER`'s probe.
- Switching the renderer while the game runs.

## Checking it

Headless runs work as with OpenGL (an invisible window, no swapchain; screenshots read back from
the frame's image):

```sh
RAC1_RENDERER=vulkan RAC1_HEADLESS=1 RAC1_FRAMES=600 RAC1_SHOTS=600 RAC1_GOTO=0@60 RAC1_SIM_INPUT=forward ./build/rac1-native
```

The reference images are OpenGL's and stay so; a Vulkan picture is compared with OpenGL's of the
same run: on a tour of the 19 levels (two pictures each, Daino's settings) the mean difference is 0.01
to 0.3 of a level in 255, under 0.5 % of the pixels off by more than 8 - single pixels at polygon
edges and alpha-tested leaves, where the two drivers rasterise a hair differently. The texture level
of the "Full" Texture Detail is computed in the shaders (isotropic, as OpenGL's `textureQueryLod`
gives it): Vulkan drivers may fold the sampler's anisotropy into `textureQueryLod`, which picked
sharper levels than OpenGL (the Gadgetron signs on Aridia and Hoven). `RAC1_VK_VALIDATION=1` turns the
Khronos validation layer on when it is installed. `RAC1_PROFILER_DUMP=300` prints both renderers'
stage times for a comparison.

## Choosing the GPU

A machine with more than one GPU (a laptop's integrated and discrete one, an external GPU) uses the best one by default:
discrete before integrated. Options > Display > GPU picks another one, from the next start; the row works with the
Vulkan renderer only and is greyed while the Renderer row says OpenGL. The choice is saved by the GPU's name and its UUID
(`gpu` and `gpu_uuid` in `graphics_options.txt`), so an external GPU found at another bus address is still the one, and
two identical cards are told apart. `RAC1_GPU=<number|name part|auto>` overrides it for one run.

Leaving the Display page after changing the GPU row (or the Renderer row) asks "Restart the game?" (not while stepping the values; nothing is asked when the row is set back to what the game started with): Restart Now saves the options, closes the game as a normal
quit does (renderer, audio, window) and starts it again with the same arguments, environment and folder; Later keeps the
change for the next start. A headless run never restarts. The debug menu's Rendering tab shows "In use: <GPU> (Vulkan|OpenGL)",
the list of GPUs and a Restart now button.

The log says what was found and why, at the start:

```
[gpu] Vulkan devices: 0 AMD Radeon 890M (integrated, ...) 1 NVIDIA GeForce RTX 4070 Ti (discrete, ...) [chosen]
[gpu] Automatic (the best of the devices that can run the renderer: discrete before integrated): NVIDIA GeForce RTX 4070 Ti
```

When the chosen GPU is not there (the external one unplugged), or cannot run the renderer, the game starts on the Automatic
choice and the second line says so (`[gpu] the GPU row's choice 'X': not found (not connected), Automatic instead: Y`); the
saved choice is kept until you pick another one, and the row shows it marked `(not connected)`. This setting never stops
the game from starting.
