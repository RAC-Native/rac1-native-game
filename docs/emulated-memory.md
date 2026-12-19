# The emulated memory: what is native, what is left

The game's code is ported (see the [Port inventory](port-inventory.md)), but much of the state the ports work on still lives
where the original keeps it: in the original's emulated memory (the EE's 32 MB and the 16 KB scratchpad at 0x70000000), read
and written through `OV()`, `lwu`, `V()` and the overlay maps' translation. The native 1.0 track moves that state onto
native data in stages; version 1.0 is the build with no emulated memory left. This page says where the move stands after
stage 5 (the collision, the level data and the overlay's static tables), with stage 6's objects (the cameras, below) and the
first words of stage 7's mobys (state of 2026-12-14, `native/1.0` b823054). The emulated memory itself, its journal and
the accessors are the shared engine's `rac::ps2` now (`engine/src/rac/ps2/ee_memory.*`, [The shared engine](engine.md)). The bridge guard (`RAC1_BRIDGE_GUARD`,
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
| Three words of each moby (stage 7b, opt-in): the update chain's link `+0x28`, the last collision query's stamp `+0x9c`, the posed-joint cache's key `+0xa8` | read and written through `moby_fields.h` (`moby_next`, `moby_query_stamp`, `moby_pose_key`: 63 sites); with `RAC1_MOBYS=native`, host arrays by slot for the level's moby array (`src/game/ovl/mobys_state.h`), from the end of the level's load to where the level is left; `RAC1_MOBYS_CHECK=1` checks them | the default is still `ee`; with `native`, the records' bytes are an image, written where something reads emulated memory (the RAM hash, the state snapshot, a plugin's callback, a record copied whole, the oracle) |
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

### Stage 6's objects, and the guard's sets that watch them

All of them are still in emulated memory, where the original keeps them; the guard has a built-in set for each group
(`RAC1_BRIDGE_RANGES=<set>,...`; `stage6` is all of them but `emitters`), and the census reports every range by its own
name. Veldin's addresses; the base ELF's objects are at the same address on every level, the overlay's are translated.

| What | Where | Set (its ranges) |
|---|---|---|
| The hero block | `0x13f350..0x141660`, without its five moby pointers | `player` (`hero`) |
| The hero block's moby pointers | `+0x964`, `+0x994`, `+0x15f0`, `+0x1620`, `+0x2080` of the hero block | `player_links` (`hero_links`) |
| The cameras: the active camera and the work values, the 48 cameras, the active camera's work block and its copy, the per-frame copy of the active camera's work block, the live flags | `0x166e00..0x169950` (the overlay's) | `camera` (`cam_globals`, `cameras`, `cam_work`, `cam_snapshot`, `cam_live`, `cam_live_rest`) |
| The view matrices and the view (position, angles, shake) | `0x166c80..0x166e00` (the overlay's) | `view` (`cam_matrices`, `cam_view`) |
| The sound: the listener's positions and the volumes, the 30 sound slots, the level's emitters' count and pointer, the words after them | `0x13e550..0x13f350` | `sound` (`sound_state`, `sound_slots`, `sound_emitters`, `sound_rest`) |
| The level's sound emitter records (0x90 bytes each, in the level's data) | through the count `0x13f2e0` and the pointer `0x13f2e4` | `emitters` (`emitter_records`) |

The sound's state and slots (`0x13e550..0x13f2e0`: the listener's positions, the bank's busy word, the six group volumes,
the reverb request and the occlusion's ignored moby, then the 30 slots of 0x70 bytes) are read and written by the game
through a typed view (`src/game/sound/sound_slots.h`: `SoundState`, `SoundSlot`, `sound_view()`), by name and slot index.
With `RAC1_SOUND_STATE=native` they live in a host copy (`src/game/sound/sound_state.h`) and the EE bytes are its image,
written by a flush where something reads EE memory (the RAM hash, the debug menu's snapshot, a plugin's callback, the
oracle's comparison) and read back where something writes them from outside (the main executable's image, a loaded
snapshot, a plugin's raw store, the oracle's cases). The emitters' count and pointer and the words after the slots stay EE
memory. The level's emitter records are read through the level data's read API (`lvd::emitter_*`, `src/game/level/
level_read.h`): with `RAC1_LD_READ=native` (the default) from the level registry's copy of the records (taken from EE once
the level's load has set them up); the records are written only by the load.

The cameras (`0x167150..`: 48 records of 0xa0 bytes; the live flags `0x169890`; the active camera's work block `0x169110`,
0x280 bytes, its copy for the previous camera `0x169390` and the per-frame copy of the active camera and its block,
`0x168f50` and `0x169610`) and the fixed words before them (`0x166c80..0x167150`: the five view matrices, the view's
position, angles and shake, the active and previous camera's pointers and the work values after them) are read and written
by the game through a typed view (`src/game/camera/cameras.h`: `Camera`, `CameraFollowWork`, `CameraLookWork`,
`CameraGlobals`, `camera_view()`), by name, by camera index, and through `camera_at(ee)` for a camera named by its EE
address (the active camera's pointer, a camera handed on). They are the level overlay's: a fixed field's address is
translated per level as the original's accesses were. The bytes stay in EE memory, read and written by the same accessors;
the work block's layout depends on the active camera's type (one layout per type: the follow and the look camera's,
`CameraScriptedWork`, `CameraOrbitWork`, `CameraRideWork`, `CameraRaceWork`, `CameraPathWork`, `CameraFlyWork`,
`CameraFlyAlongWork`, `CameraRailWork`, `CameraFixedWork`, `CameraType14Work`; `camera_<type>_work_at(ee)` for a block named
by its EE address). `0x167014` (the hero under water: `underwater`) lies among the fixed words: the view names it although
it is not camera state. With `RAC1_CAMERAS=native` the live flags, the view's position, angles and shake (`0x166dc0..0x166e00`), the fixed words only the view reads and writes (`0x166e00..0x167020`,
the active camera's pointer, the rows `0x166fd0..0x167010` and `0x167014` among them) and the per-frame copy of the active camera's record and work block
(`0x168f50..0x168ff0`, `0x169610..0x169890`, made by value copies through the view; the record's `+0x70` names the
block's copy by a key, its readers go through the view) live in a host object (`src/game/camera/cameras_state.h`) and
their EE bytes are its image, at the overlay's place: written by a flush where something reads EE memory (the RAM hash, the debug
menu's snapshot, a plugin's callback, the oracle's comparison), taken back by an import at every overlay load (a level's,
the boot module's) and wherever EE memory was written from outside (a loaded snapshot, a plugin's raw store, the clear of
the fixed words when a level or the title loads, the oracle's cases); a field whose EE address is handed out is lent to EE memory until the game frame ends. The rest of the cameras'
words stay in EE memory in both modes.
| The weapons and the items: the ammo, the items owned, the per-item arrays, the gold weapons, the quick-select ring; the item table | `0x13d428..`, `0x13dd70..`, `0x13e520..`, `0x141ea0..`; `0x179ac0..0x17a680` (the overlay's) | `items` (`weapons`, `items_tab`) |
| The saves: the memory card's machine (with `RAC1_SAVE_FORMAT=r1s` its words written by the save system, `src/game/save/save_system.h`), a save's two blocks, the save item lists, the saved game-wide words and other game state, the per-level saved arrays | `0x13d1d0..`, `0x14eed0..0x1516d0`, `0x1845c0..0x184980` (the overlay's), the gp area `0x15ed84..0x15eeb8`, ... | `save` (`card`, `save_bufs`, `save_lists`, `game_words`, `game_misc`, `levels`) |

The weapons and items (the ammo `0x13d428`, the owned flags `0x13d4c0` and the "given once" flags `0x13d4e8`, the ammo
bought, gained and spent `0x13dd70 / 0x13de08 / 0x13dea0`, the gold weapons `0x13e520`, the quick-select ring `0x141ea0`:
the save's items 9, 10, 11, 1000 .. 1002, 30 and 13) are read and written by the game through a typed view
(`src/game/hero/inventory.h`: `Inventory`, `inventory_view()`), by item id and ring index; a HUD counter keeps an ammo's
EE address as its token and reads it back through `InventoryView::at`. With `RAC1_INVENTORY=native` they live in a host
copy (`src/game/hero/inventory_state.h`) and the EE bytes are its image, written by a flush where something reads EE
memory (the RAM hash, the debug menu's snapshot, a plugin's callback and the SDK's ammo calls, the save code before it
copies an item, the oracle's comparison) and read back where something writes them from outside (the main executable's
image, a loaded snapshot, a plugin's raw store, a save's read, the oracle's cases). The item table's run-time word (+0x20
of each record, `item_table_word_20`) has a named accessor and stays in EE memory with the table.

The hero block (`0x13f350..0x141660`) is read and written by the game through a typed view (`src/game/hero/hero.h`:
`Hero`, `hero_view()`), by field name. With `RAC1_HERO=native` the fields the layout names live in a host object
(`src/game/hero/hero_state.h`) and their EE bytes are its image, written by a flush where something reads EE memory (the
RAM hash, the debug menu's snapshot, a plugin's callback, the oracle's comparison, the hand code's few raw reads) and read
back where something writes them from outside (the main executable's image, a loaded snapshot, a plugin's raw store, the
hand code's few raw writes, the oracle's cases). A field whose EE address the view hands out (`ee_addr()`) is lent: its
image is made current and the view reads and writes it in EE memory until the game frame ends, when it is taken back.
Kept in EE memory in both modes: the five moby pointers, the posed joints the posing writes (`+0xac0..+0xcff`), the
records the game walks by address (the trail record's live word `+0x17ac`, the three bone records `+0x18f0..+0x1b00`, the
light node `+0x1d90..+0x1dd0` the pose walk reads while it is linked) and the bytes no field names. A field whose EE
address a HUD element or a particle keeps past a frame (a camera request's `health`, `race_boost`, `word_1630`,
`word_2048`, `word_2078`, `word_22a0`; a particle's `water_z`) is the object's: the request hands the address out as a key
(`ee_key()`, no lend) and the reader reads the value back through `HeroView::at<T>(address)` (the field when the address
lies in the block, EE memory otherwise; the same load in `ee`). The hand code's raw reads and writes run
inside `HeroEeRead` / `HeroEeWrite` (a `BridgeScope`); the busiest callees that took a field's EE address take the field's
host reference instead (`ref()`: `point_in_box_ref`, the vector callees' `_v` forms, `approach_f_v`, `spring_angle_v`, the
timers, `project`'s field, `mobys_in_sphere_v`, the float* `hero_wall_probe`), its 16 bytes as a copy (`copy_from_ee` /
`copy_to_ee` / `copy_from`: `lq_sq`'s copies; the cameras' copies of the hero's position) or as a value read at once
(`value()`: `glow_draw_v`), its rows (`copy_rows_to_ee`: `mem_copy` of the matrix into the hero's moby), its lanes read as
values by the caller (`sphere_mesh_collide_v`), a float cell
(`cell()`, an `F32Cell`: the spring callees' velocity, still read and written by the callee's own EE loads and stores in
`ee`) or a field by its layout offset (`field_at<T>(offsetof(Hero, ...))`: the loops over lists of fields), so they lend
nothing. `RAC1_BRIDGE_GUARD=trap` with a ranges file of the words the object owns stops on any access to such a
word outside a scope while the object owns it; a word lent for now passes (`bridge_guard_lent`, `guard.h`).

The sets `tables` and `items` share the item table, and `tables`' save descriptors hold the save lists: given together,
the earlier set's range keeps the shared bytes (the guard warns).

What the guard cannot see, so what no census above counts: accesses through a host pointer taken once (`V()`, `M()`,
`ee_get_ram_base() + a`: counted once where taken), the drawing thread's reads from `ee_copy`'s copy, plugins' inline
reads of `api->ram`, the EE interpreter (the oracle's original) and the scratchpad's direct users through `g_spr`
(`world_cull_hand.h`, `moby_draw_hand.cpp`).
