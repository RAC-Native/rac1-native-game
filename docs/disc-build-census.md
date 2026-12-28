# RAC1 disc inputs to the build

## After group F

A clean CMake build links the executable without an ISO or installed assets. The default
`RAC1_NO_GENERATED=ON` checks the target inputs. Setup no longer produces a C++ manifest.
The PAL maps under `overlay_map/codegen/` serve the port inventory, outside the build.
Mods with native plugins still compile their plugins locally.

## After group E

The build translates **0 EE functions and 0 VU programs**. There are **0 generated C++ sources**.
The rest of the census records the earlier inventories. Setup still exports assets and a mod with a
native plugin still needs a local compiler.

The two paths through each draw routine share the same C++ stages. The runtime can advance one cycle at
a time or issue a straight run, preserving packet order, delays and the issue budget.

| Native drawing code | Consumers |
|---|---|
| [Terrain A and B](../src/game/ovl/world_vu1_tfrag.cpp) | World frame chain and packet checks |
| [Tie A and B](../src/game/ovl/world_vu1_tie.cpp) | World frame chain and packet checks, setup traces A |
| [Shrub A and B](../src/game/ovl/world_vu1_shrub.cpp) | World frame chain and packet checks, setup traces A |
| [Moby](../src/game/ovl/moby_vu1.cpp) | Moby pass, packet checks, setup model and flight traces |

[Draw parameters](../src/game/ovl/vu1_parameters.h) come from the player's boot ELF. The game reads
the loaded core, and setup reads the same words through the ELF load segments. The [world exporter](../src/setup/world_trace.cpp)
reads both packet templates from Veldin's overlay, using the release's region table before the level maps exist.

## After group D

Setup translates **0 EE functions and 7 VU1 programs** into **14 C++ files** across two units.
Only the six world programs and the moby VU1 program remain. The export path still uses three of these.

[Skinning](../src/game/ovl/moby_skin.cpp) feeds the [VU0 vertex pipeline](../src/game/ovl/moby_vu0_skin.cpp).
The [angle routines](../src/game/ovl/moby_vu0_shadow.cpp) serve drop shadows, the sky and Novalis water.
The native code reads the normal table from the scratchpad and immediates from the player's VIF uploads.

## After group C

Setup translates **1 EE function and 9 VU programs** into **17 C++ files** across three units.
Only `moby_skin`, the two moby VU0 programs and the seven VU1 programs remain.

[Instance lighting](../src/game/ovl/world_instance_lighting.cpp) supplies lights and batches of normals to
[static lighting](../src/game/ovl/world_light_vu0.cpp). The colour limit comes from the player's VIF upload.

## After group B

Setup translates **3 EE functions and 10 VU programs** into **20 C++ files** across five units.
The EE routines are tie and shrub lighting and `moby_skin`. All VU programs still translate.

[World textures](../src/game/ovl/world_textures.cpp) now handles terrain texture visibility, the three
texture packet builders and the three pass endings. The world passes and mobys share a
[texture uploader](../src/game/ovl/texture_upload.h) that reads packet templates from player data.

## After group A

Setup translates **10 EE functions and 10 VU programs** into **21 C++ files**. The seven texture and pass
routines, tie and shrub lighting and `moby_skin` remain. The VU programs and the export paths are unchanged.
`python3 tools/codegen/generate_all.py --list` lists six units. Use `--files` to check the output paths.

The ten rows marked **Fallback** below are retired. The three culls, terrain lighting and six drop shadow
routines now handle a running VU0 and full flags directly. Shadow quad projection accepts a point buffer in
main memory as well as the scratchpad. The only remaining user of the [journal comparison](../src/game/ovl/hand_check.cpp)
is the tracked moby draw loop. Its port is a separate follow-up.

[World passes](../src/game/ovl/world_passes.cpp) and [skinning passes](../src/game/ovl/moby_skin_pass.cpp)
now own the handwritten code previously emitted with the EE functions.

## Original census

27 December 2026 · `dev` at `0dfb1cc7` · rac-engine v0.1.31 (`ab77746f`)

**Setup translates 20 EE functions and 10 VU programs into 22 C++ files.**
Ten EE functions already have handwritten alternatives, with the translations still linked as references and fallbacks.
The other ten have direct callers. Three VU programs also run during asset export.
The build has no separate disc-generated shader, header or constant-table file.

| What is counted | Distinct translations | Generated C++ files |
| --- | ---: | ---: |
| MIPS on the Emotion Engine (EE), including VU macro operations | 20 | 4 |
| VU0 microprograms | 3 | 4 |
| VU1 microprograms | 7 | 14 |
| Total | 30 | 22 |

One EE function means one distinct level-zero entry with an assembly fragment in a listed unit.
One VU program means one registered microcode image or range, regardless of its start addresses.
Each has an exact and a fast implementation. The two moby VU0 programs share both files, so nine file pairs cover ten programs.
Two more VU1 implementations already live in the repository and are listed separately below.

## EE code from the level-zero overlay

[EE specifications](../tools/codegen/gen/asm2cpp) select the routines.
[The skeletons](../tools/codegen/gen/skel/game/ovl) gave the C++ names and surrounding handwritten functions.
All output names below are relative to `assets/generated/src/game/ovl/`.

At the census revision, **fallback** rows used a handwritten implementation by default. The public function could call the translation
when VU0 was busy or the no-flags optimisation was disabled (`RAC1_PERF_VU0_NF=0`). The switches `RAC1_DROP_SHADOWS_FAST`, `RAC1_WORLD_CULL_FAST`
and `RAC1_WORLD_LIGHTING_FAST` also selected the reference (0) or requested a comparison (2).
A **direct** row has no equivalent switch to a complete handwritten implementation. Callers can still skip work.

### Moby skinning and drop shadows

`moby_pass_end` in [moby_pass.cpp](../src/game/ovl/moby_pass.cpp) calls `moby_joints` for poses and
`moby_shadows` for queued shadows. The modern renderer (MRP) can skip skinning when it knows the next record.
Unknown records, verification and faithful rendering still need the EE path. The pass also serves flight, menus and the vendor.

| Output | Translated function | Use | Caller and effect |
| --- | --- | --- | --- |
| `moby_skin.cpp` | `moby_skin` | Direct | `moby_joints → moby_skin_all` skins and lights the record's vertices via VU0, writes the draw chain and returns the next record. |
| `moby_shadows_asm.cpp` | `shadow_points_tr` | Fallback | `moby_shadows → shadow_points` transforms joint attachments into the deferred shadow list. |
| same | `shadow_points_clip_tr` | Fallback | `drop_shadows_draw → shadow_points_clip` clips point pairs to the height limits. |
| same | `shadow_point_draw_tr` | Fallback | `shadow_entry_draw → shadow_point_draw` builds the outline for a single joint. |
| same | `shadow_segment_draw_tr` | Fallback | `shadow_entry_draw → shadow_segment_draw` builds the outline between two joints. |
| same | `shadow_quads_tr` | Fallback | `drop_shadows_draw → shadow_quads` projects the outline and determines quad facing and clipping. |
| same | `shadow_packets_tr` | Fallback | `shadow_layer_send → shadow_packets` emits graphics packets for one layer. |

See [shadow callers](../src/game/ovl/moby_shadows.cpp)
and [handwritten shadows](../src/game/ovl/moby_shadows_hand.cpp). The handwritten point and segment paths still call the VU0 trigonometry program.

### World passes

[render_frame](../src/game/ovl/overlay_entry.cpp) and [title_draw](../src/game/boot/title.cpp) call `world_pass`
with each enabled pass. Both renderers use the EE results. MRP can repeat a pass for level of detail (LOD).
Each pass calls its packet builder, whose callback runs inside `world_pass_packets`.
**Frame end** below means the lighting and patch calls in those same two frame functions.
**Load** means `gameplay_load`, `title_instances` and `world_build_step` in
[level loading](../src/game/ovl/level_load.cpp), [title loading](../src/game/boot/title_load.cpp) and
[section loading](../src/game/enhance/section_world.cpp).

| Output | Translated function | Use | Caller and effect |
| --- | --- | --- | --- |
| `world_cull.cpp` | `world_tfrag_cull_tr` | Fallback | `world_tfrag_pass → world_tfrag_cull` selects visible terrain and LOD, chains geometry and queues relighting. |
| same | `world_tfrag_visible_textures` | Direct | `world_tfrag_packets` marks textures needed by depth-tested terrain. |
| same | `world_tfrag_texture_packets` | Direct | `world_tfrag_packets` schedules texture uploads and records video memory locations. |
| same | `world_tfrag_end` | Direct | Frame end patches texture references in queued terrain records. |
| same | `world_tie_cull_tr` | Fallback | `world_tie_pass → world_tie_cull` selects static instances, chains draws and queues lighting and class updates. |
| same | `world_tie_texture_packets` | Direct | `world_tie_packets` schedules instance texture uploads and advances the video memory cursor. |
| same | `world_tie_end` | Direct | Frame end patches queued static classes with texture locations. |
| same | `world_shrub_cull_tr` | Fallback | `world_shrub_pass → world_shrub_cull` selects vegetation, chains draws and queues lighting and class updates. |
| same | `world_shrub_texture_packets` | Direct | `world_shrub_packets` schedules vegetation texture uploads and advances the video memory cursor. |
| same | `world_shrub_end` | Direct | Frame end patches queued vegetation classes with texture locations. |
| `world_lighting.cpp` | `world_tfrag_lighting_tr` | Fallback | Load and frame end via `world_tfrag_lighting` rebuild terrain vertex colours from normals, light sets and point lights. |
| same | `world_tie_lighting` | Direct | Load and frame end transform lights into instance space and bake colours via VU0. |
| same | `world_shrub_lighting` | Direct | Load and frame end light vegetation normals via VU0 and write instance colours. |

The handwritten implementations live in
`world_cull_{tfrag,tie,shrub}.cpp` and `world_lighting_tfrag.cpp`.

**Handwritten code originally in the generator.** The skin skeleton owned
`moby_joints`, `moby_skin_all` and the pose and skip callbacks. The cull skeleton owned visibility recording and restore,
scratchpad transfer, VIF upload, packet and pass wrappers and `moby_anim_lerp_slots_validate`.
The culls record visibility for LOD and comparison runs. Frame, title and flight drawing validate animation slots.
Group A moved these to ordinary source files. They add no translated entries.

## VU code from the boot ELF

[Host startup](../src/host/orig_main.cpp) registers the programs. The VU backends match the uploaded image and dispatch starts.
Each stem below produces `.cpp` and `_fast.cpp`. The selectors use fast execution by default, with exact execution
available for checks. Symbol suffixes are `_step` and `_fast`. For the shared pair the symbol stems are
`moby_vu0_skin` and `moby_vu0_shadow`. World VU1 symbols omit `vu1_` from the filename stem. [Moby VU0](../src/game/ovl/moby_vu0_reg.cpp), [moby VU1](../src/game/ovl/moby_vu1_run.cpp)
and [world VU1](../src/game/ovl/world_vu1.cpp) have tracked registration code.
The generator originally emitted `world_light_vu0_register` with the exact implementation.
[Static lighting](../src/game/ovl/world_light_vu0.cpp) now owns that registration.

| Program | Output stem | Runtime caller and work | Setup caller |
| --- | --- | --- | --- |
| VU0 skin | `moby_vu0` | `moby_skin` runs the vertex pipeline and individual weighted vertices, synchronising results with the EE. | None |
| VU0 shadow | `moby_vu0` | Point and segment shadows, [sky sprites](../src/game/ovl/sky_hand.cpp) and [nov_strip_verts_l1](../src/game/ovl/novalis_water.cpp) use its sine and cosine entries. | None |
| VU0 static lighting | `world_light_vu0` | `world_tie_lighting` and `world_shrub_lighting` evaluate colours. Terrain uses EE macro operations. | None |
| VU1 moby | `moby_vu1` | Moby pass chains transform, light and clip submeshes and emit graphics packets. MRP can skip draws but still runs vendor state and comparison paths. | `trace_kicks → trace_one` uses the exact step for model, armour and flight export. |
| VU1 terrain A | `world_vu1_tfrag_a` | Terrain pass transforms and morphs terrain across LODs. | None |
| VU1 terrain B | `world_vu1_tfrag_b` | Terrain pass handles clipped near geometry. | None |
| VU1 tie A | `world_vu1_tie_a` | Tie pass transforms static instances and emits strips. | `trace_tie_packet` uses fast A. |
| VU1 tie B | `world_vu1_tie_b` | Tie pass clips instance geometry. | None |
| VU1 shrub A | `world_vu1_shrub_a` | Shrub pass transforms vegetation and emits strips. | `trace_shrub_packet` uses fast A. |
| VU1 shrub B | `world_vu1_shrub_b` | Shrub pass clips vegetation geometry. | None |

All six world programs serve faithful chain execution. [MRP scene construction](../src/game/render/mrp_world_scene.cpp)
can run fast entries for state, and [MRP checks](../src/game/render/mrp_world_check.cpp) replay programs to compare packets.
[World export](../src/setup/world_trace.cpp) decodes terrain directly. The instance traces and
[moby traces](../src/setup/kick_trace.cpp) record which inputs feed output vertices. These mappings are asset data.

Two **tracked** VU1 ports describe themselves as instruction-by-instruction implementations.
[particles_vu1.cpp](../src/game/ovl/particles_vu1.cpp) emits sprites, lines and streaks for particle chains.
[shadows_vu1.cpp](../src/game/ovl/shadows_vu1.cpp) projects and clips strips for shadow meshes and program 7 surfaces.
They bring the registered total to **12**. Neither requires translation at install. Both warrant review for a broader goal of removing all instruction-level ports.

The tracked EE draw loop [moby_draw.cpp](../src/game/ovl/moby_draw.cpp) also retains an instruction-level reference,
`moby_draw_loop_tr`. [The selector](../src/game/ovl/moby_draw_fast.cpp) uses it for fallback and comparison
with `moby_draw_hand.cpp`. Review it separately after the disc-generated code work.

## Data boundary

Paths below are relative to the asset root. Only the generated source tree stays under the repository's asset root when runtime data moves.

| Input or output | Kind | Producer and consumer |
| --- | --- | --- |
| `disc/`, `disc-*/`, layout and `data-discs.txt` | Disc files and indexes | Disc extraction supplies the virtual disc, level, sound and movie readers. Additional releases supply language data. Only the selected game disc feeds translation. |
| `dumps/<boot executable>` and level overlays in disc files | Original code and data | Setup copies the ELF and reads the level-zero overlay. The generators consume those inputs. The runtime still loads images for memory contents, constants, pointers and VU uploads. Interpreter and oracle paths can use original instructions. |
| `generated/src/generated_sources.cmake` | Build metadata | [Setup](../tools/setup.py) writes paths and a generator-input fingerprint. [Game CMake](../src/game/CMakeLists.txt) checks them and adds the 22 sources to `rac1_game`. |
| `generated/overlay_map/level*.txt`, `*.ext`, `front_reloc.txt`, `front.txt` | Address maps, extents and matching report | Overlay tools match level and title images. `ovl_reloc.cpp` and imported contexts resolve addresses and object extents. Inventory tools read the front report. |
| `generated/overlay_map/region_{level*,boot,core}.txt`, `codegen/level*.txt` | Region mapping data | PAL tools apply tracked region descriptions. `ovl_reloc.cpp` and `region_core.cpp` use runtime mappings. Setup separately produces and checks generator maps for levels 1–18. The current level-zero fragments do not need those maps. |
| `generated/level_cache/planet*.r1lc` | Overlay table data | [Cache extraction](../src/game/level/level_cache_load.cpp) runs at explicit setup or level start. See table readers below. |
| `generated/mrp/moby/` | Models, textures and vertex mappings | `mrp_export.cpp` writes level, title and armour assets. `scene_export.cpp` supplies flight. The moby renderer reads `.mrpm` and `.mrpt`. |
| `generated/mrp/world/` | Geometry, texture banks and vertex mappings | The same exporters write level, title and flight `.mrpw` and `.mrpt` for the world renderer. |
| `generated/pool/` | Optional asset data and indexes | [Pool](../src/game/enhance/pool.h) supplies imported classes, context images, placements, sounds and gameplay to custom sessions. Context relocation reports, dependency and site lists support imports and checks. |
| `generated/mods/` | Optional composed data, metadata and separate plugin code | [Composition](../src/setup/level_compose.h) combines player assets and mod inputs for level slots and MRP. A WAD can retain original overlay bytes. Mods with a [plugin](../src/setup/mod_plugins.h) still compile the plugin from mod-author source on the player’s machine, even with a prebuilt game. |
| `generated/moby_glb/`, `generated/ratchet_class0.glb` | Legacy model data | Optional host model readers in `orig_main.cpp` and `moby_render.cpp`. Outside current setup exports. |
| `generated/inventory/`, `setup-state.json` | Reports and stamps | Inventory tools record coverage. Setup tracks disc and step freshness. Neither supplies program code. |

[Seven cache table kinds](formats/README.md#the-tables-chunk) are defined. [Cached readers](../src/game/ovl/cached_tables.h)
use `TALK` for dialogue ranges and level transitions, `CLSR` for class updates, `CAMT` for camera dispatch and
`HNDL` for record handlers. The cache also records `SAVG` and `SAVL` for game and level save lists and `GIFT` for graphics tags.
Those three still have live memory readers. Function references in tables remain data.

The normal-angle lookup used by skinning, terrain lighting and MRP already comes from overlay memory.
Light sets, class normals and texture records likewise stay with player data. Group E moved the two packet templates
previously embedded in the world exporter to reads from the player's overlay.
Keep disc words little-endian across hosts. No table payloads are included here.

## Build checks and scope

- From the repository root, `python3 tools/codegen/generate_all.py --list` lists seven units and `--files` lists 22 outputs.
  Match each listed EE JSON fragment to one skeleton marker and count distinct addresses (1 skin, 6 shadow, 10 world cull and packet, 3 lighting).
  Pair VU step and fast symbols and check registrations (3 VU0 and 7 VU1 generated).
  Existing setup manifests with matching input fingerprints confirmed the paths. Old setup directories can contain retired units.
- [Top-level CMake](../CMakeLists.txt) makes `generated_glsl`, `generated_vk`, `generated_mtl` and `generated_d3d12`
  from game and engine shader sources for the graphics backends. Compiler stamps, version and simulation headers are build metadata.
  `RAC1_NO_GENERATED=ON` currently makes the host an object library and excludes the oracle. It cannot deliver a linked game.
- Existing oracle entry points include batches 79 and 93 for mobys, 79 and 482 for shadows, 102 and 130 for world passes,
  480 for culling, 101 and 481 for lighting, 79 and 95 for moby VUs, 104 and 108 for world VU1 and export, and 125 for lighting VU0.
  Tracked VU1 ports have batches 71 and 78. Some checks require captures or cover a whole pass.
- The original census was static. Documentation is outside the
  [simulation source inputs](../src/game/net/CMakeLists.txt). No compatibility entry follows from this census.
