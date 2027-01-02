# The engine's world on the Wii U (2026-12-28)

`RAC1_NATIVE_WORLD=draw` draws the level's ties, shrubs and terrain with rac-engine's world renderer on its GX2 device, in place of
the port's `mrp_world_gx2_draw`, and leaves out what the port works out for its own. The sky, the mobys, the shadows, the effects
and the 2D stay the port's. It is the port's default since 28/12, after tours of all the levels on the console; `RAC1_NATIVE_WORLD=off`
leaves the world to the port, as before.

The flight (`kFlightLevel`) and levels with a mod's meshes are always the port's to draw; the title's scene is the engine's unless
`RAC1_NATIVE_GX2_TITLE=0`.

## Where it is

- **Engine:** rac-engine from v0.1.33 on:
  `rac/gx2/gpu_gx2_device.{h,cpp}` (module `gx2`, CafeOS only, `RAC_KNOB_GX2_GPU_DEVICE 1`), its shaders by hand in
  `rac/gx2/shaders` (`tools/gx2/gx2_shaders.py --converted` still makes them from the Vulkan GLSL), `Device::wrote()`, and
  `WorldRenderer::change() / prepare() / draw(seen)`: a frame worked out apart from its drawing.
- **Game:** `src/native/world_adapter_wiiu.inc` (the level read, followed, worked out and drawn),
  `ports/wiiu/game/wiiu_native_world.cpp` (the game's GX2 state left and put back around it), the hooks in
  `src/game/render/mrp_world_renderer.cpp` (`wiiu_native_reads`, `Frame::lean`).
- **Card:** `shaders/world_*.gsh` (six files, in the build's `shaders/` with the others) beside the game's;
  `RAC1_NATIVE_GX2_SHADERS=<folder>` names another place. Missing: the log says so and the port draws the world.

## Who does what

| Thread | What |
| --- | --- |
| the head's (core 2), the game stopped | `update()`: the reads of the game's memory and nothing else: the tables' places, the classes, the colours the relighting notes as made again, a thirtieth of the rest |
| the world's worker (core 0), the game let go | `prepare_gx2()`: the culling, the instances and the draws' blocks, handed to it at the drawing's start with the little that is left of the second half, and made beside the main thread's mobys. `RAC1_NATIVE_GX2_CORE0=0`: by the main thread there. With `RAC1_WIIU_HEAD_CORE=2` or `3`: by the head's thread (core 2, or 1), as the port's first half |
| the drawing's (the main one) | `begin_gx2()`: the level before let go; `draw_gx2()`: the load on its first frame, then the draws. All of GX2 |

The level is drawn by the port until it is loaded (the frame in which the game first draws it takes the 1-3 s of the load).

## What stops while it draws (`Frame::lean`)

- the EE reads for the port's world: the ties', shrubs' and terrain's colours compared, the culling's pages, the copies;
- the head: `static_frame_build_at`, `tfrag_decide_at`, the scene of the ties, shrubs and terrain (the sky's alone is built);
- the second half: `build_triangles` of the world, `tfrag_vs_frame`;
- the draws planned ahead on core 0 (`g_wiiu_tail_hook`);
- `mrp_world_gx2_draw` with its textures', vertices' and colours' syncs and its merged draws;
- the port's own textures and buffers of the level on the GPU (let go before the engine's are made: `mrp_world_gx2_drop_level`).

`RAC1_NATIVE_LEAN=0` builds the port's world all the same (to compare the CPU's times). If a frame that was left to the engine is
not drawn after all, the level goes back to the port for good (`give_up_gx2`).

## Its shaders against the port's

| | ALU groups | fetches / samples | interpolated inputs |
| --- | --- | --- | --- |
| pixel, opaque | 4 (the port's: 16) | 1 | 2 (the port's: 9) |
| pixel, cutout / fringe | 4 / 5 | 1 | 2 |
| vertex, ties and shrubs | 22 | 6 | |
| vertex, terrain | 87 | 24 | |
| vertex, far pictures | 16 | 4 | |

What that is worth comes from the port's bench on a console (2026-12-26), not from a
run of this world: a full 1080p layer takes the larger of its inputs (0.237 ms each past the second) and its ALU groups (0.118 ms
each past the fourth), 0.545 ms at least, 0.95 with two mips sampled. So 0.55 ms a layer here, 1.9 with the port's shader and 0.95
with its packed one. A vertex shader of 22 registers takes 11.9 clocks a vertex with 48 registers for its stage, 5.6 with 128, and
each clause some 40 clocks more to a batch of vertices: the terrain's has 24 of them (69 before both parents were read together).

## Switches

| `RAC1_NATIVE_` | Default | |
| --- | --- | --- |
| `GX2_STAGE` | 4 | 1: the level read and loaded; 2: each frame worked out too; 3: the GPU's state set and put back too, nothing drawn; 4: drawn. At 1-3 the port draws the world |
| `GX2_MAX_DRAWS` | 0 | the frame's first so many draws alone (0: all) |
| `GX2_FLUSH` | 0 | `GX2Flush` every so many draws |
| `GX2_EARLYZ` | 1 | 0: the depth test after the pixel shader for all |
| `GX2_BASEINST` | 1 | 0: the instances' attributes bound at each draw's first one, instead of the GPU's own base instance |
| `GX2_VS_GPRS` | 128 | the vertex shaders' share of the 248 registers (0: GX2's own, 48) |
| `GX2_TRILINEAR` | 0 | 1: two mips mixed, as the PC, at nearly twice a pixel's time; 0: the nearest one, as the port's shaders and the PS2 |
| `GX2_MIP_PERF` | 0 | with it, `GX2InitSamplerFilterAdjust`'s, 0-7: how little two mips are mixed (0: all) |
| `GX2_SKY_LATE` | 1 | the sky after what covers; 0: first |
| `GX2_CORE0` | 1 | 0: a frame worked out by the main thread at the drawing's start instead of core 0's worker |
| `GX2_NEAR` | 1 | what covers drawn from the nearest on, so that what it hides costs no pixels (the level's order: Kerwan's ties and terrain some five layers over a full picture); 0: in the level's order |
| `GX2_FAR` | 1 | 0: without the shrubs' far pictures, which the port does not draw |
| `GX2_EVERY` | 30 | in how many frames all of the level is looked at again (its colours: twice as many) |
| `GX2_STILL` | 1 | 0: what never morphs drawn from the whole vertices too, not from its own of 16 bytes |
| `GX2_STEPS` | 50 | hundredths of a pixel that the plainer shape of a small thing may be from its own; 0: every thing as it is |
| `GX2_LOG` | 120 | a line of figures every so many frames |
| `LEAN` | 1 | 0: the port's world built all the same |

`RAC1_WIIU_PIXELS_OFF=1` leaves the engine's draws without pixels too.

## Trying it, from the safest

1. `RAC1_NATIVE_WORLD=off`: the port's own drawing of the world.
2. `STAGE=1`, `STAGE=2`, `STAGE=3`: nothing of the engine's reaches the screen; the log's figures say what reading, working out
   and the state's changes cost. At 1 the level's uploads (`GX2CopySurface`) are the only GPU work.
3. `STAGE=4` with `MAX_DRAWS=1`, then 50, then all.
4. If a full frame stops the GPU: `EARLYZ=0`, `BASEINST=0`, `FLUSH=100`, one at a time.

Before all of these, without the game: `engine/tests/gx2/build.sh`, a program of its own that draws a made-up level with the engine's
device and shaders, one kind of thing at a time from the least risky on, looks at the pixels and then times layers, things and ground.

Under Cemu 2.6 (pictures only): `ports/wiiu/tools/cemu_rpx.py`, `RAC1_FPU_NEAREST=1`, `RAC1_WIIU_CEMU=1`, and every shader of the card
passed through `engine/tests/gx2/split_bursts.py`: Cemu takes the first parameter alone of a vertex shader's burst of exports (the
engine's shaders and some of the port's have one). It gives a linear `GX2CopySurface` back to the CPU only if it is 8 x 8 and tiled, so
`RAC1_WIIU_SHOT`'s pictures come out black from a Cemu as it is.

## To look at

- **A column whole where the game's has a hole** (Kerwan, the PC's pictures of 2026-12-21, first taken for another light): the game's
  programs drop a triangle with a vertex outside their guard band, so a thing right beside the camera loses its near faces and shows
  its inside; the engine's draw has them all. Expected, on every level.
- **The ground torn near the camera, with the Level of Detail at Original or Low** (the console, until 2027-01-02): a vertex of the terrain
  that passes to the next detail reads its two parents from the same buffer as a texture, and the GPU gave it, for some pieces of 128 bytes,
  zeros or something else, the same pieces each time, where the attributes of the same bytes were right; emptying both caches before each
  draw left half of them wrong. Textures now read a copy of such a buffer (`Gx2Device::read_apart`; 2.3 MB on Veldin). Looked at on Veldin,
  5,891 vertices: 851 wrong before, none after. At High and Maximum nothing near passes, and all the runs before had Maximum: **a build's
  runs need a tour with the default options too** (`RAC1_GRAPHICS_FILE` naming a file that isn't there).
- The mip is chosen by the picture's own derivatives, not by the GS's distance (`TEX1`'s L and K) as the port's shader does: another
  one here and there, on slanted surfaces most of all.
- A thing the game moves or lights without a note is seen up to 30 frames later, a colour up to 60.
- Attributes by instance are not used by the port's own renderers: first tried here (`GX2DrawIndexedEx2` with a first instance has
  run on a console, in the port's bench).
- An allocation that fails ends the game (`wiiu_stubs.cpp`'s `operator new`): the room is measured before the level is read and before it
  is loaded.
