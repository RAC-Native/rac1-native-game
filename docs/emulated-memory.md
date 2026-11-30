# The emulated memory: what is native, what is left

The game's code is ported (see the [Port inventory](port-inventory.md)), but much of the state the ports work on still lives
where the original keeps it: in the original's emulated memory (the EE's 32 MB and the 16 KB scratchpad at 0x70000000), read
and written through `OV()`, `lwu`, `V()` and the overlay maps' translation. The native 1.0 track moves that state onto
native data in stages; version 1.0 is the build with no emulated memory left. This page says where the move stands after
stage 5 (the collision, the level data and the overlay's static tables). The bridge guard (`RAC1_BRIDGE_GUARD`,
[Environment variables](env-vars.md)) is how each claim below is checked at run time: its census counts every access to a
range of emulated memory by function, its trap stops the game at the first access outside the bridge's own code.

## Native now

| What | Where | What is left of it in emulated memory |
|---|---|---|
| The level's collision tree and the hero's mesh list | host copies parsed once from the EE bytes, keyed by their EE pointers (`src/game/collision/collision_scene.h`) | the bytes they are parsed from and the two pointer words (the copies' keys); a pointer the scene cannot hold is read from EE memory and counted |
| The collision routines' work (chunk lists, transformed vertices, crossings, the merged list) | the host stack | segment_collide's crossing lists are written through to the scratchpad for a segment of 126 crossings or more, because the original leaves them there for later readers |
| A query's results: the last hit, its triangle, the moby hit list | native state (`src/game/collision/collision_state.h`), read through `collision.h` | the EE words are written only by a flush of the whole state where something looks at memory (the RAM hash and its dump, the dev menu's state snapshot, the oracle after each compared port run); a hit list of 128 mobys or more overflows into the contact ring's words, as the original's does |
| The level data's records: paths, shapes, volumes, level camera placements, grind rails | native records in a registry per level, world section and session (`src/game/level/level_registry.h`), found by their EE address and read through `level_read.h` / `level_data.h`; the table lookups answer from the current registry | the records' EE image: every run-time writer writes the record and its EE words together (`level_write.h`), because a record's EE address is game state (moby variables hold it) and plugins read paths and rails at those addresses |
| The zone grid and the camera-volume grid | host copies parsed from the EE grids, keyed by the grids' pointer words (`src/game/level/level_grids.h`) | the grids' bytes and their pointer words (the keys) |
| The overlay's static tables TALK, CLSR, CAMT, HNDL | the level cache's tables chunk, held from the level's overlay load (`src/game/ovl/cached_tables.h`) | read from EE memory where a level has no cache file of its own: the title (the boot module), a level mod's composed overlay, a session's own copy of the camera types, `RAC1_LEVEL_CACHE=0` |
| `wad_decompress`'s input | a host buffer filled on the original's transfer schedule | one 16 KB copy of that buffer to the scratchpad at each exit, because posing, skinning and the drawing passes read the words it leaves there |

The comparison modes `RAC1_LD_READ=ee`, `RAC1_LD_GRIDS=ee` and `RAC1_CACHE_TABLES=0` read emulated memory as before; they
give the same behaviour and the same RAM hash.

The level data's claim (no game code reads the records' EE words but the level's load, the registry's build, the writers and
the sections' swap) is checked in two ways: the guard's census on the tours and on the PAL play test's scenarios, and a
static sweep of `src/game` and `src/host` for every use of a record's EE address outside the read API and the writers. The
sweep follows an address by name within a file and into the functions it is handed to; it cannot follow one through a moby
variable, a table of function pointers, the generated code or a plugin. A reader it cannot follow shows only in the census
of a run that reaches it, so one that no tour and no play scenario reaches can still be there.

## Still in emulated memory, and the stage that moves it

| What | Why it stays now | Stage |
|---|---|---|
| The level data's records' EE image and its writers' EE writes; the camera data blocks; the moby groups | records are named by their EE address in moby variables, the camera types write their data blocks as moby state, and plugins read the image (the SDK keeps its layout until it breaks) | 7 (the mobys' variables), 10 (the plugin SDK) |
| The twin capture's copy of the level's paths (`RAC1_TWIN_PATHS=1`, `src/game/enhance/twin.cpp`) | a tool's copy of each path's bytes for a session's twin, taken from the EE image | with the image (7 / 10) |
| The world sections' rail tables in the open engine | built by hand from the level's and the mod's rails; no registry holds them, so their lookups read EE memory | not assigned yet |
| The four static tables of a level mod's composed overlay and of the title | no cache file of their own (the cache is per planet, made from the disc) | not assigned yet |
| The collision tree, mesh-list and grid pointer words | the keys the host copies are found by | the level load's rewrite (7 / 10) |
| The collision block's head words (the tree pointer, the posed-joint cache, the query counter, the contact ring's index), the contact ring, the moby grid | moby state (the query stamp and ring slot a moby keeps) and posing's joint cache | 7 |
| The collision routines' reads of the joint matrices posing leaves in the scratchpad | posing's output | 7 |
| The scratchpad's other users: posing, drawing and skinning (generated code among them), the UI, the host's own infrastructure | moved with their owners | 7, 8, 9, 10 |
| The level load's lighting lists in the scratchpad (`gameplay_load`, `world_build_step`) | read by the lighting code | 8 |
| The zone grid's visible masks and modes | drawing state | 8 |
| The save lists (SAVG, SAVL) | walked by address by the save code | 6 |
| GIFT, the particle quadword | its two readers are drawing code | 8 |
| The item table, the class slots | live tables (written at run time) | 7 / 9 |
| The class descriptors, the moby collision data | built with their first native consumer | 7 |
| The overlay maps (`assets/generated/overlay_map/`) | every `OV()` address is translated through them | 10 |

What the guard cannot see, so what no census above counts: accesses through a host pointer taken once (`V()`, `M()`,
`ee_get_ram_base() + a`: counted once where taken), the drawing thread's reads from `ee_copy`'s copy, plugins' inline
reads of `api->ram`, the EE interpreter (the oracle's original) and the scratchpad's direct users through `g_spr`
(`world_cull_hand.h`, `moby_draw_hand.cpp`).
