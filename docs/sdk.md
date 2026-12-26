# The mod SDK: reference

The SDK is what a mod's code is written against: one C header, [`sdk/rac1_mod.h`](../sdk/rac1_mod.h), and one CMake
file, [`sdk/rac1_mod.cmake`](../sdk/rac1_mod.cmake). This page is its reference: every struct, service and callback,
when each may be used, the order things happen in, the limits and how versions work. For a first plugin (the folder,
building, testing) read [Custom levels: code](custom-levels.md) first; for the level folder itself (level.txt, the
meshes, the music) see [Mods, "Level mods"](mods.md#level-mods). Daino's Arena, `examples/night-arena/`, uses
nearly everything here.

Contents:

1. [Versions](#versions)
2. [Lifecycle](#lifecycle)
3. [Rules: threads, replays, memory, floats](#rules)
4. [The level's own content (level.txt)](#the-levels-own-content-leveltxt)
5. [Callbacks (`rac1_mod`)](#callbacks-rac1_mod)
6. [Services (`rac1_api`)](#services-rac1_api)
7. [Objects](#objects)
8. [Hits and damage](#hits-and-damage)
9. [Sounds](#sounds)
10. [Structs](#structs)
11. [Limits](#limits)
12. [The game's memory](#the-games-memory)

## Versions

`RAC1_MOD_ABI` is the version of the interface: a whole number that grows by one each time something is added.

| ABI | Game | Added |
|---|---|---|
| 1 | the first with code | the callbacks level_start .. shutdown; the services log .. call_port |
| 2 | the first with level objects | level objects of the level's own classes (`class_define` .. `object_at`, `rac1_class_def`, `rac1_spawn`), `collide_ray`, `objects_near`, `mobys_near`, `hero_damage`, `hit_send`, `hit_take`, the level's own sounds (`sfx_*`), triggers (`trigger_find`, `trigger_inside`, the `trigger` callback), `frame_count` |
| 3 | the first with base levels | the base level's objects at run time: `base_spawn`, `base_moby`, `base_free` (level.txt's `spawn` lines) |
| 4 | the first with the vendor | `vendor_open`, `input_hold`, the HUD's panels, anchors and sizes (`hud_rect`, `hud_text_ex`, `hud_text_width`, `RAC1_HUD_*`), `base_hunt`, `light_add`; level.txt's `update_all` line |
| 5 | the first with Kalebo III's enemies | Kalebo III's enemies: `base_option` (`RAC1_BASE_WEAPON`, `RAC1_BASE_TROOPS`), `base_handle`, `base_hunt` and `base_spawn` for the bomb bots 52, the Gadgetron robots 541, the jetpack troopers 638 and the dropships 1356; the weapons: `weapons_owned`, `weapon_equip`, `weapon_allow`, `ammo_fill` |
| 6 | the first with imports | classes of other levels (level.txt's `import` lines): `import_class`, `import_spawn`, `import_load`, `import_release` |
| 7 | (the room of ABI 11) | `rac1_api`'s 16 entries after ABI 6's (`reserved_abi7` until ABI 10: NULL on those games) are ABI 11's rails and set-piece services, so ABI 8's services stay where they were |
| 8 | the first with profiles | the level data of imported classes: `path_find`, `path_create`, `object_bind_path`, `object_bind`, `group_create`, `object_slots`; level.txt's `path` lines; imported enemies that read their planet's paths and areas |
| 9 | the first with sessions | sessions (level.format 3): `session_on`, `checkpoint_set`, `checkpoint_at`, `checkpoint_get`, `respawn_policy`, `rac1_respawn`, `RAC1_RESPAWN_*`; the callbacks `respawn`, `session_save`, `session_load`; `object_bind`, `object_bind_path`, `group_create`, `object_slots` on the base level's own objects too (a `base_spawn` object of a class with a profile) |
| 10 | the first with sections | sections (a session's `section` blocks and portals): `section_load`, `section_ready`, `section_enter`, `section_unload`, `section_current`, `section_policy`, `RAC1_SECTION_*`; the callbacks `section_leave`, `section_enter` |
| 11 | the first with rails | grind rails and the set-piece kit, in ABI 7's room of the table: `rail_find`, `hero_rail`, `rail_point`, `rail_enable`, `hero_rail_attach`, `rail_speed`, `rail_info`, `item_visit`, `fade`, `fade_active`, `camera_set`, `camera_release`, `hazard_add`, `hazard_set`, `object_follow_path`, `object_path_at` (`rac1_rail_info`, `rac1_camera`, `rac1_hazard`, `RAC1_RAIL_*`, `RAC1_CAMERA_*`, `RAC1_HAZARD_*`, `RAC1_PATH_*`); the callback `rail`; level.txt's `rail`, `rails`, `items` lines and `class ... collision <file>` |
| 12 | the first with hero modes | hero contexts and modes (a session): `hero_build`, `hero_build_now`, `hero_mode`, `hero_mode_now`, `RAC1_HERO_*`; level.txt's `hero` line |
| 13 | the first with bosses | bosses (a session's sections): `boss_set`, `boss_beaten`, `RAC1_BOSS_*`; the callback `boss`; level.txt's `boss` line |
| 14 | the first with the HUD's width | the HUD's width: `hud_width`; `RAC1_HUD_HEIGHT` ([The HUD's area](#the-huds-area)) |
| 15 | the first with saving | saving from a plugin: `game_save`, `game_saving` ([Saving](#saving-abi-15)) |
| 16 | the first with the free hoverboard | the hoverboard outside a race: `board_rule`, `board_return`, `board_fall`, `board_touching`, `RAC1_BOARD_*` ([The hoverboard outside a race](#the-hoverboard-outside-a-race-abi-16)) |
| 17 | the first with fresh sections | a section put back as at its first entry: `section_reset`; level.txt's `fresh` ([Putting a section back](#putting-a-section-back-abi-17)) |
| 18 | the first with Giant Clank's energy | Giant Clank's energy: `hero_energy`, `RAC1_GIANT_ENERGY_MAX` ([Hero modes](#hero-modes-abi-12)) |
| 19 | 0.8.x | the mod's other music: `music_track`, `music_track_now`; level.txt's `music_track` lines ([Music tracks](#music-tracks-abi-19)) |
| 20 | `native/1.0` | typed reads and writes of what plugins read through `api->ram`: `moby_pos` .. `level_path`, `RAC1_AXIS_*`, `RAC1_MOBY_HIDDEN`; `RAC1_MOD_DECLARE_ABI_MIN` ([Typed reads and writes](#typed-reads-and-writes-abi-20)) |
| 21 | (this one) | playing over the network: `sync_declare`, `rac1_sync`, `rac1_sync_block` ([Playing over the network](#playing-over-the-network-abi-21)) |

How compatibility works:

- **Both tables only grow at their end.** Nothing is removed, moved or changed in meaning; a new version appends
  services to `rac1_api`, callbacks to `rac1_mod`, and fields at the end of the structs.
- **A plugin built for an older ABI runs on a newer game.** The game reads the plugin's `mod->size` (set it to
  `sizeof(rac1_mod)`): callbacks past it are none.
- **A plugin built for a newer ABI than the game's is refused** ("needs a newer game" in Options > Mods and the log).
  To run on older games too, build against the older header, or test each newer service before using it:
  `RAC1_API_HAS(api, service)` is true when the game's table has it (`api->size` is the game's `sizeof(rac1_api)`).
  `api->abi` is the game's ABI. **ABI 11's services sit in ABI 7's room**, which games of ABI 8 to 10 have as NULL
  entries: `RAC1_API_HAS(api, rail_find)` is true there too, so test `api->abi >= 11` (or the entry not NULL) for them.
- **Structs carry their size.** Each struct the SDK passes starts with `uint32_t size`. In the ones you fill
  (`rac1_class_def`) set it to `sizeof`; in the ones the game fills for you (`rac1_ray_hit`, `rac1_hit` given to
  `hit_take`) set it to `sizeof` and the game fills only what fits (0 counts as the whole struct of the game's
  version); the ones the game gives you (`rac1_spawn`, `rac1_hit` in the `hit` callback) carry the game's size.

The level folder's own version is `level.format`: 1 runs on Veldin's code (level 0), 2 names another base level
(`level.base`, [Base levels](mods.md#base-levels)), 3 is a **session** (Veldin's code by default, or a base level: loaded once,
a death a soft reset; [The open engine](open-engine.md#sessions-stage-5)). The lines below are additions both formats read; a game without them
refuses the level with the line's number.

## Lifecycle

```
game start ──> plugins loaded (load order), rac1_mod_main(api, mod) each: register callbacks and classes
   │
   ├─ new game ──> new_game                          a save loaded ──> load (your bytes, or NULL)
   │
   ├─ a level loads ──> level_end (the level before) ──> [the level's load]
   │      └─ its first frame of play (with a ship: after the landing, Ratchet off the ship):
   │           sounds' bank loaded ─> placed objects spawned (each class's spawn) ─> level_start
   │
   ├─ each frame of play (not in menus, not while the renderer replays):
   │      objects' pass: for each object: hit (if it took one) ─> update
   │                     (and ABI 1's object_update for the level's placed mobys)
   │      triggers ─> frame ─> test ─> (the objects' models handed to the renderer)
   │      ... the hero, particles, the camera ─> camera
   │      HUD drawn ─> hud (may run twice: draw only)
   │
   ├─ (a session, format 3) Ratchet died ──> [the soft reset: back at the checkpoint, no level load] ──> respawn
   │      (no level_end / level_start: your state and your objects stay)
   ├─ a save is written (a menu's, a planet's, game_save's) ──> save (and in a session: session_save)
   └─ game end ──> shutdown
```

- `rac1_mod_main` runs once, at the game's start, before any level. Call `class_define` there.
- A level's objects are removed when the level is left: each class's `remove` runs (before `level_end`), their
  states are freed. Nothing of a level survives it: keep what must last in your own variables (and in `save`).
- Objects spawn at the level's first frame, **before** `level_start`: a class's `spawn` cannot count on what
  `level_start` sets up (the arena looks its sounds up in both).
- The frame's order: the objects' pass runs inside the game's moby pass (where a moby's class code runs); the
  `trigger`, `frame` and `test` callbacks after it; `camera` after the game's camera; `hud` while the HUD is drawn.

## Rules

- **One thread.** Every callback runs on the game's thread, one at a time. Call the services only from inside a
  callback (or `rac1_mod_main`), never from a thread of your own, never after `shutdown`.
- **Replays.** The renderer runs some of the game's code a second time for a frame inside a journal of the game's
  memory, and puts the memory back after (`api->replaying()` is 1 then). No callback runs during a replay except
  `hud`; there, write nothing (neither the game's memory nor your variables): draw the text you made in `frame`.
  The objects' classes' callbacks never run in a replay; an object simply stays where it was for that pass.
- **The game's memory.** Read it inline through `api->ram` (`rac1_lw`, `rac1_lh`, `rac1_lb`, `rac1_lwf`). Write it
  only through `sw`, `sh`, `sb`, `swf` (and the services): the writes go through the journal. Never write through
  `api->ram`. Raw memory access goes in 1.0, and mods relying on it will very likely break: see
  [The game's memory](#the-games-memory).
- **Your memory.** An object's state (`object_state`) is the host's memory, yours to read and write in your callbacks.
  It is not the game's memory: it is not journaled and not saved.
- **Floats.** Your code runs with the PS2's rounding (toward zero); `rac1_mod.cmake` compiles with the game's float
  rules (no FMA contraction, no fast math). Library functions (`sinf`, ...) may differ in the last bit between C
  libraries: avoid feeding them into the game's own state where a replay must be exact.
- **Handles.** Object handles are `uint32_t`, 0 none. A removed object's handle never names another object: every
  service given a stale handle does nothing and returns 0 / -1 / NULL. Mobys are the game's addresses
  (`uint32_t`): one may be freed and reused by the game; for your own objects prefer the object handle.

## The level's own content (level.txt)

A level mod's `level.txt` (format 1) may carry these lines besides those [Mods, "Level mods"](mods.md#level-mods)
lists. The composer checks them (an error names the file and line) and writes them into the build (`level.sdk`,
`sounds.bnk`, the models in `host_meshes.mrpc`).

```
class <name> <model.obj> [size <s>] [solid | ghost] [scale <k>]
object <class> <x> <y> <z> [<yaw>] [<key>=<value> ...]
sound <name> <file.wav | file.ogg | file.vag> [volume <v>] [range <near> <far>] [loop] [pitch <semitones>]
trigger <name> <x0> <y0> <z0> <x1> <y1> <z1>
```

| Line | What |
|---|---|
| `class` | a class of the level's own objects. `<name>`: letters, digits, `-`, `_`, `.` (31 at most); your plugin binds its behaviour to it with `class_define`. `<model.obj>`: its model, an OBJ in the level folder made **round its own origin, standing on it** (the object's position is the model's origin, and its hit box rises from there); level.txt's `up` and `scale` apply to it, its `offset` does not. The same rules as `meshes.obj` (its MTL, PNG textures or `Kd` colours, vertex colours, 16 materials, 64 colours); the whole file is one model. `size`: the hit box's edge in units (default: the model's largest extent times `scale`). `ghost`: no collision at all (nothing stands on it, bumps into it, hits it; rays miss it); `solid` (the default): a box. `scale`: the model's scale |
| `object` | an object of a level class, placed: at `<x> <y> <z>` (level.txt's offset applies) turned `<yaw>` radians about z. The `key=value` words (no spaces; any keys you like) are for your plugin: `object_param`, `object_named` (`name=`). Placed objects are there whether or not the mod's code runs: drawn and solid, without behaviour |
| `sound` | a sound of the level's own: a WAV (PCM, 8 or 16 bits, mono or stereo: mixed to mono), an Ogg Vorbis file (`.ogg`, mono or stereo: mixed to mono; decoded when the level is composed) or a VAG (the music's format), 8000 to 48000 Hz. `volume` 0 .. 1 (default 1); `range`: full volume within `near` units of the camera, none past `far` (default 10, 60); `loop`: it plays until stopped (the whole file loops); `pitch`: semitones up (or down, negative), -24 .. 24 |
| `trigger` | a box (its two corners; offset applies) Ratchet enters and leaves: the `trigger` callback, `trigger_inside` |

The build's files: `level.sdk` (the classes, placed objects, sounds and triggers, for the game), `sounds.bnk` (one
989snd sound bank, the format of the game's own banks), and the class models as more host meshes in
`host_meshes.mrpc` and the MRP world. `compose.log` lists each class, object, sound and trigger.

## Callbacks (`rac1_mod`)

Fill them in `rac1_mod_main`; all are optional (NULL: none). Each gets your `mod->user` back.

| Callback | ABI | When | Notes |
|---|---|---|---|
| `level_start(user, level)` | 1 | a level's first frame of play, its objects spawned (with a ship: after the landing) | `rac1_level_info`: `level` (the game's level number: a level mod's is its base level's), `slot` (19.. for a level mod), `level_id`, `mine` (1: your mod's level), `objects` (its placed mobys: uids 1..objects) |
| `level_end(user)` | 1 | the level is left (another loads, a save is loaded) | after the objects' `remove` |
| `frame(user)` | 1 | once a frame of play, after the objects' pass | not in menus, not in replays, not while the world is held (Advanced > pause in the quick select: the quick select open) |
| `hud(user)` | 1 | the HUD is drawn (not under the vendor's screens, ABI 4 games) | `hud_text` (and ABI 4's `hud_rect`, `hud_text_ex`) work only here; may run twice a frame: draw only |
| `camera(user)` | 1 | after the game's camera update | change the camera's memory here |
| `object_update(user, moby, uid, cls)` | 1 | before one of your level's placed mobys (level.txt's `moby` lines) is updated | return 1: its class's code skipped (yours instead), 0: it runs |
| `new_game(user)` | 1 | a new game starts | reset your progress |
| `save(user, buf, cap)` | 1 | a save is written | your bytes (at most `cap`, about 64 KB) into `buf`, their count returned (0: none); they go into `save<N>.pc` |
| `load(user, data, size)` | 1 | a save is loaded | your bytes as saved; NULL / 0 when it has none |
| `test(user, text, frame)` | 1 | `RAC1_MOD_TEST=<text>` given, once a frame of play | for scripted tests |
| `shutdown(user)` | 1 | the game ends | |
| `trigger(user, index, name, inside)` | 2 | Ratchet entered (`inside` 1) or left (0) one of level.txt's triggers | before `frame`; once per change |
| `respawn(user, r)` | 9 | a session's soft reset: Ratchet died and is back at the checkpoint (no level load) | `rac1_respawn`: `count` (the session's respawns, this one included), `checkpoint` (its name), `pos`, `yaw`. Every plugin gets it (test your `level_start`'s `mine`). Bring back what the battle needs (its enemies); the level's placed objects are the respawn policy's. What Ratchet's own code spawned (his weapons' hand, agents, mines, drones, decoys, projectiles, his equipment) is already taken out by the reset, as a level's start would: do not remove them |
| `session_save(user, buf, cap)` | 9 | a save is written in a session | your bytes of the session's state (at most `cap`, 16 KB), their count; kept in the session's item of `save<N>.pc`, apart from `save`'s |
| `session_load(user, data, size)` | 9 | a save made in a session was loaded, back in it | after `level_start`; the game does not save the objects' places: a battle running at the save is not resumed |
| `section_leave(user, name)`, `section_enter(user, name, entry)` | 10 | a section switch | [Sections](#sections-abi-10) |
| `boss(user, name, cls, obj, event)` | 13 | a boss of section `name` (`cls` its class as the session numbers it, `obj` its object): `RAC1_BOSS_BEATEN` (it left play: beaten; the session goes on, the game never ends there), `RAC1_BOSS_AGAIN` (placed again after a death of Ratchet's in its section: `obj` the new object, the fight from its start) | before `frame`; every plugin gets it ([Bosses](#bosses-abi-13)) |
| `rail(user, rail, name, event)` | 11 | Ratchet and one of level.txt's rails: `RAC1_RAIL_ENTER` (he is on it: landed, jumped across to it, `hero_rail_attach`), `RAC1_RAIL_END` (he reached its end: its last point riding along its points, its first riding back; not for a loop), `RAC1_RAIL_LEAVE` (off it: jumped off, fell, flew off its end, a switch) | once a frame of play, before `frame` (what the hero did the frame before); every plugin gets it ([Rails](#rails-and-the-set-piece-kit-abi-11)) |

A class's own callbacks are in its `rac1_class_def` ([Objects](#objects)).

## Services (`rac1_api`)

`api` is valid from `rac1_mod_main` until `shutdown`. "Any" in *When*: any callback; "play": any callback but `hud`.

### The log, files (ABI 1)

| Service | Does |
|---|---|
| `void log(const char* text)` | a line in the game's log, `[mod <folder>] text` |
| `int mod_path(const char* name, char* out, size_t cap)` | the full path of `name` in your mod's folder; 0 if it does not fit |

### Memory (ABI 1)

| Service | Does |
|---|---|
| `const uint8_t* ram` | the game's memory (32 MB), read-only: `rac1_lw`, `rac1_lh`, `rac1_lb`, `rac1_lwf` |
| `uint32_t ov(uint32_t veldin_addr)` | where Veldin's overlay address is on the current level |
| `void sw / sh / sb(uint32_t addr, uint32_t v)`, `void swf(uint32_t addr, float v)` | writes (journaled); an address outside the memory is ignored (logged) |
| `uint32_t ee_alloc(uint32_t size)` | `size` bytes of the game's memory of your own (16-byte aligned, zeroed), 0 when the block is full (53 KB shared by all plugins, for the whole run: take it once) |
| `int replaying(void)` | 1 while the renderer replays a frame |

### Mobys (ABI 1)

| Service | Does |
|---|---|
| `uint32_t moby_by_uid(int32_t uid)` | the live moby with that uid, 0 none |
| `uint32_t moby_spawn(int32_t cls)` | a new moby of a class the level has, 0 none; place it, then `moby_moved` |
| `void moby_remove(uint32_t moby)` | (do not use it on an object's moby: `object_remove`) |
| `void moby_moved(uint32_t moby)` | its matrix from its position, rotation, scale |
| `uint32_t moby_link(moby, pvar_offset)`, `void moby_set_link(moby, pvar_offset, other)` | a pvar word naming another moby |

### The base level's objects (ABI 3)

| Service | Does |
|---|---|
| `uint32_t base_spawn(int32_t cls, const float pos[3], float yaw)` | a new object of the base level's class `cls` at `pos`, turned `yaw`, as the base level's first placement of the class (its settings, its pvars, its bolts), its class's own behaviour: a handle, 0 none (no `spawn` line for the class, its room all in use) |
| `uint32_t base_moby(uint32_t handle)` | its moby while it lives; 0 once it is gone (killed, removed with `moby_remove`, the level left): how a plugin knows it died |
| `int32_t base_free(int32_t cls)` | how many more of class `cls` `base_spawn` can start now |

See [Base level objects](#base-level-objects) below.

### Collision and queries

| Service | ABI | Does |
|---|---|---|
| `int collide_line(from, to, hit)` | 1 | the segment against the level's collision and the mobys: 1 and the point |
| `int collide_ray(from, to, ignore, flags, out)` | 2 | the same, with what was hit: `rac1_ray_hit` (point, unit normal, moby or 0 for the level, object or 0). `ignore`: a moby skipped (your own object's, to look out of it). `flags`: `RAC1_RAY_NO_LEVEL` (mobys only), `RAC1_RAY_HITTABLE` (only mobys that take hits), `RAC1_RAY_BACKFACES` |
| `int32_t objects_near(pos, radius, out, max)` | 2 | the level objects whose positions are within `radius`, nearest first: at most `max` into `out`; the count (with `out` NULL: how many there are) |
| `int32_t mobys_near(pos, radius, cls, out, max)` | 2 | the same for live mobys (class `cls`, -1 any; Ratchet and the objects' mobys included) |

### The hero (ABI 1, 2)

| Service | ABI | Does |
|---|---|---|
| `uint32_t hero(void)` | 1 | Ratchet's moby |
| `void hero_place(pos, yaw)` | 1 | put him there standing (as the game's teleports: his state reset to standing, the camera behind him) |
| `int32_t bolts(void)`, `void bolts_add(int32_t n)`, `int32_t health(void)` | 1 | |
| `int hero_damage(int32_t amount, uint32_t from)` | 2 | hurt him by `amount` health points, as the game's enemies do: a hit record on him; the game's hero code then takes the health, plays the hurt, knocks him back from `from` (0: from where he faces), and ignores it while he cannot be hurt (just hurt, in some states). 1 when the hit was sent |

### Sound, music, effects (ABI 1, 2)

| Service | ABI | Does |
|---|---|---|
| `int32_t sound(int32_t index, uint32_t moby)` | 1 | the base level's sound `index` at `moby` (0: Ratchet): its slot, -1 |
| `void music(int32_t track)` | 1 | the level's music table's track (a `music_track` playing ends first) |
| `int32_t music_track(const char* name, int32_t fade_frames)` | 19 | level.txt's `music_track <name>` instead of the level's music, kept through section switches and deaths; NULL: the level's music again ([Music tracks](#music-tracks-abi-19)) |
| `const char* music_track_now(void)` | 19 | the `music_track` playing (its name), NULL none |
| `int32_t sfx_find(const char* name)` | 2 | the current level's own sound of that name (level.txt's `sound` lines): its index, -1 |
| `int32_t sfx_play(int32_t sound, uint32_t moby, const float pos[3])` | 2 | play it: on `moby` (it follows it), else at `pos`, else (0, NULL) everywhere (no distance, no pan). Its slot, -1 when none ([Sounds](#sounds)) |
| `void sfx_stop(int32_t slot)` | 2 | stop it (a slot `sfx_play` gave that still plays one of the level's sounds) |
| `int sfx_active(int32_t slot, int32_t sound)` | 2 | 1 while `slot` plays the level's sound `sound` (-1: any of the level's own) |
| `void smoke(pos, vel, size)` | 1 | a puff of the base level's smoke |

### HUD, camera, pad, random, time, the game's code

| Service | ABI | Does |
|---|---|---|
| `void hud_text(x, y, abgr, text)` | 1 | in `hud` only: plain ASCII in the small font at (x, y) of 512 x 416 ([The HUD's area](#the-huds-area)), colour 0xAABBGGRR (alpha 0x80 opaque); 15 lines a frame at most |
| `void camera_position(float out[3])` | 1 | |
| `uint32_t pad_held(void)`, `uint32_t pad_pressed(void)` | 1 | pad 1's bits: 0x10 triangle, 0x20 circle, 0x40 cross, 0x80 square, 0x800 start, 0x1000 up, 0x2000 right, 0x4000 down, 0x8000 left, 1 L2, 2 R2, 4 L1, 8 R1 |
| `uint32_t random(void)` | 1 | your own numbers (the game's untouched), the same each run from a level's start |
| `uint64_t frame_count(void)` | 2 | the frames of play since the game started (the `test` callback's frame) |
| `int call_port(veldin_addr, arg)` | 1 | one of the game's functions it calls through a pointer (the objects' updates and the like), with one argument; 0 when the port has none. Not the vendor's screens (0x29a6b0: the game calls it directly, never through a pointer): `vendor_open` |

### The vendor, the pad, the HUD's panels, lights (ABI 4)

Test `RAC1_API_HAS(api, vendor_open)` before using them (a game older than ABI 4 has none of them).

| Service | Does |
|---|---|
| `int vendor_open(void)` | the vendor's screens (weapons and ammo to buy), as the game's own vendor item opens them (0x29a6b0 with no Vendor moby): 1 opened, 0 not (not in play - a menu, a cutscene, the landing, the vendor already open -, or called from `hud` or while replaying). Call it from `frame` (or an object's update, a trigger). The game stays paused under them: `frame` and `hud` are not called until the player leaves them (triangle), then play goes on where it was. Works on every base level (the vendor's code is in every level's overlay); tested on Kalebo III |
| `void input_hold(int on)` | on: from the next frame the game gets nothing from the pad in play (no walking, jumping, attacking, no camera stick) but **Start and Select**, so the pause menu (and quitting from it) and the map work as always; menus, the vendor and cutscenes get the pad as always. `pad_held` / `pad_pressed` still read the real pad, for your own menu. Off: the pad is the game's again, except the buttons still held at that moment, until released (the Cross that closed your menu does not make him jump). Off again at every level's start. Use it instead of writing the pad's fields at 0x13c940 (the game's own pad read writes them every frame, before your callbacks, and its moves read the presses' history too) |
| `void hud_rect(x, y, w, h, abgr, anchor)` | in `hud` only: a flat rectangle `w` x `h` from (`x`, `y`) of the 512 x 416 HUD, colour 0xAABBGGRR (alpha 0x80 opaque, 0x40 half transparent): a panel behind your texts (draw it first) |
| `void hud_text_ex(x, y, abgr, scale, anchor, text)` | in `hud` only: `hud_text` at `scale` times the font's size (1: `hud_text`'s, 2: twice; at most 8) |
| `int32_t hud_text_width(text, scale)` | `text`'s width in HUD units at `scale` (to centre or right-align it: `x = 256 - w / 2`) |
| `int base_hunt(uint32_t moby, int on)` | the base level's enemy `moby` (`base_moby`'s, or a `moby` line's) hunts Ratchet wherever he is instead of guarding where it started: [Base level objects](#base-level-objects). 1 done, 0 not (no such moby, a class not known: Kalebo III's robots 1445; from ABI 5 also `base_spawn`'s 52, 541, 638 and 1356, [Kalebo III's enemies](#kalebo-iiis-enemies-abi-5)) |
| `int light_add(pos, rgb, intensity, radius)` | a light for this frame only (call it every frame it shines, from `frame`): at `pos`, colour `rgb` (0..1) times `intensity` (0..8, 1 as a lamp of the debug menu's Lights tab), reaching `radius` units (at most 60). 1 taken, 0 not (31 a frame for all the plugins taken, bad values, from `hud`) |

**Anchors** (`hud_rect`, `hud_text_ex`): `RAC1_HUD_CENTRE` (0) is the 4:3 frame `hud_text` draws in, in the middle of the
screen; `RAC1_HUD_LEFT` (1) and `RAC1_HUD_RIGHT` (2) move the element with the game's own side elements (the health on the
left, the bolts on the right) toward that edge of the screen when the HUD is wider than 4:3 (Options > Display > HUD
16:9, 21:9, 32:9 or Fit, over a widened view). At 4:3 the three are the same. Coordinates stay the 512 x 416 HUD's: a
panel at x 10 anchored left is 10 units from the screen's left edge, one ending at x 502 anchored right ends 10 from its
right edge. Not on the vendor's screens (4:3 there, and the `hud` callback is not called under them).

**Lights** (`light_add`): drawn by the modern lighting's point lights per pixel, as the lights placed by hand in a
level's `lights.txt` and Veldin's plasma beams: on the world, the mobys and the level's meshes, with no shadow (no
shadow cube) and no light of their own on the faithful renderer. Only when the modern lighting draws point lights
(Options > Graphics: Lighting modern, Secondary Lights on; a headless test: `RAC1_SHADOWS=1`); off, or on the
faithful renderer, they draw nothing and cost nothing. A light more than the shadows' second split (about 60 units)
from the camera is left out. They are kept in the game's memory with the frame (the last 1 KB of the mods' block), so a
pipelined frame and the pause show the lights of their own frame. Cost: each one is a point light of the 96 the
lighting's shaders take a pixel, before the automatic emitters (which then get fewer); a few dozen lights near the
camera cost about as much as the same number of hand-placed lamps.

### The HUD's area

The HUD's units are the game's frame's pixels: **512 x 416** (`RAC1_HUD_HEIGHT`), x 0 at the 4:3 frame's left edge, y 0
at the top row and 415 the bottom one. All of it is on the screen, on every renderer and window: the frame is scaled to
the window's height (at 1280 x 720, 1.73 pixels a unit), and nothing is cut off at its top or bottom. Nothing past
y 416 is drawn (a panel from y 400 with `h` 32 shows its top 16 units). (The PS2's display window was 448 lines, the
game's frame the top 416 of them, the last 32 lines black under it: the port shows the frame only. A TV's overscan cut
about 4 more units off the frame's top and sides, never its bottom, and the game's own HUD keeps 15 to 20 units from
the frame's edges; `RAC1_OVERSCAN=1` shows a test run as a TV did.)

The width depends on the HUD (Options > Display > HUD over a widened view):

| Service | ABI | Does |
|---|---|---|
| `int32_t hud_width(void)` | 14 | the HUD's width in HUD units: 512 at 4:3 (the default, or a view not wider than 4:3, or the vendor's screens), about 683 with a 16:9 HUD, 910 with a 21:9 one; never wider than the view (Fit: the view's own). Test `api->abi >= 14` (or `RAC1_API_HAS(api, hud_width)`) before calling it |

The `RAC1_HUD_LEFT` elements move `(hud_width() - 512) / 2` units to the left, the `RAC1_HUD_RIGHT` ones as many to
the right, the `RAC1_HUD_CENTRE` ones (and `hud_text`) stay where they are. So an element anchored left at x `x` is at
`x - (hud_width() - 512) / 2` in the centre's units: compare it with your centred elements there. It is a display value
(the player's window and options): use it to lay out what you draw, in `hud` or `frame`, never to change the game's
state (a replay, another player's window would differ). It can change from one frame to the next (the window resized,
the option changed): ask it each frame.

A banner at the bottom centre that never touches a box at the bottom left, moved right only when it would:

```c
static void my_hud(void* user) {
    const int32_t w = api->abi >= 14 ? api->hud_width() : 512;
    const int32_t box_x = 10, box_w = 230, y = RAC1_HUD_HEIGHT - 40;
    api->hud_rect(box_x, y, box_w, 30, 0x40000000u, RAC1_HUD_LEFT);              /* the box, at the left edge */
    const int32_t box_right = box_x + box_w - (w - 512) / 2;                     /* its right edge, in the centre's units */
    const int32_t tw = api->hud_text_width(g_banner, 2.0f);
    int32_t x = 256 - tw / 2;                                                    /* centred */
    if (x < box_right + 8) x = box_right + 8;                                    /* or just right of the box */
    api->hud_text_ex(x, y + 5, 0x80ffffffu, 2.0f, RAC1_HUD_CENTRE, g_banner);
}
```

With a 4:3 HUD the box ends at x 240 and the banner (158 units wide) starts at 248; with a 16:9 HUD the box ends at
155 and the banner is centred (177..335).

### Kalebo III's enemies, the weapons (ABI 5)

Test `RAC1_API_HAS(api, base_option)` before using them (a game older than ABI 5 has none of them).

| Service | Does |
|---|---|
| `int base_option(uint32_t handle, int32_t option, int32_t value)` | a choice of the class's for an object `base_spawn` has just started, in the same callback (before its first update). `RAC1_BASE_WEAPON` (1): a Gadgetron robot's (541) weapon, 0 the bomb launcher, 1 the club, 2 the flamethrower (the default, the pool's first placement's): 1 done. `RAC1_BASE_TROOPS` (2): a dropship's (1356) jetpack troopers, `value` (at most 4) started from class 638's spawn room, carried and dropped at its landing point: how many it took. 0: not (no such object, updated already, a class or a value the option has not) |
| `uint32_t base_handle(uint32_t moby)` | the handle of a moby `base_spawn` started, 0 none: the troopers a dropship brought (found with `mobys_near(pos, r, 638, ...)`) have handles too, for `base_moby` and `base_hunt` |
| `int32_t weapons_owned(int32_t* out, int32_t max)` | the weapons Ratchet owns: at most `max` item ids into `out` (may be NULL), in id order; the count. The weapons are the pause menu's Weapons page's items: 0x09 Suck Cannon, 0x0a Bomb Glove, 0x0b Devastator, 0x0d Visibomb Gun, 0x0e Taunter, 0x0f Blaster, 0x10 Pyrocitor, 0x11 Mine Glove, 0x12 Walloper, 0x13 Tesla Claw, 0x14 Glove of Doom, 0x15 Morph-o-Ray, 0x17 R.Y.N.O., 0x18 Drone Device, 0x19 Decoy Glove (the owned bytes 0x13d4c0) |
| `int weapon_equip(int32_t item)` | that weapon in his hand as the quick select puts it there (the request P+0x20b8 when Triangle is let go: the game's switch follows, its animation and sound, in the next frames; the ammo clamped to its most). 1 asked (or in hand already); 0 not: not owned, not allowed (`weapon_allow`), not in play (a menu, a cutscene, from `hud`), or where the quick select could not be opened now: swinging or throwing the wrench (state 0x13 and the like), an item being switched or used, in a vehicle, the ship or on a hoverboard. Standing, walking, running, crouching, strafing, jumping and falling it works. Call it again a frame later when it says 0 |
| `void weapon_allow(const int32_t* items, int32_t n)` | only those `n` weapons can be chosen: the others are not shown in the quick select's ring (empty slots), the PC's next / previous weapon skips them, Triangle's double press does not swap to one, and one the game asks for itself (its return to the weapon used before a gadget, a level's own build of the double press) is not taken; one that reached his hand anyway is put back for the last allowed item he held (else the wrench), unless a switch to an allowed weapon is under way (`weapon_equip`'s, the quick select's): that one is left to finish. So `weapon_allow` of a new weapon without the one in hand and `weapon_equip` of the new one, in either order, in one frame or across frames, end with the new one in hand (no need to keep the old one allowed until the switch is done). Only weapons are limited: the wrench and the gadgets never. NULL or 0: all again. Off at every level's start |
| `int ammo_fill(int32_t item)` | that item's ammo (0x13d428) to its most (the item table's, as the HUD and the pickups): 1; 0 not (not owned, an item with no ammo) |

### Classes of other levels (ABI 6)

Test `RAC1_API_HAS(api, import_class)` first. A level mod's `level.txt` brings classes of other planets with `import <name>`
or `import <level>:<class>` lines ([Level mods](mods.md#the-level-folder); the names are the game's
`data/pool/names.txt`), each with what it spawns (its shots, effects, debris: [The open engine](open-engine.md#dependencies)).
They are in the level from its load; these services spawn them and bring them in or out during play. `name` is a name or
`"<level>:<class>"`.

| Service | Does |
|---|---|
| `int32_t import_class(const char* name)` | the class id the import has in the level now (its own id, as on its planet, unless the base level has that id: then one of 2048 and up), for `import_spawn`, `mobys_near` and the moby's +0xa6; the base level's own class when `name` is one of its; -1 when it is not in the level |
| `uint32_t import_spawn(int32_t cls, const float pos[3], float yaw)` | an object of that class started at `pos`, turned `yaw` radians, as its planet first places one: its size, update distance, settings and private values (what names other objects of its planet, or its planet's shared data, is none); it drops its bolts when killed and is gone once killed. Its moby's address, 0 when it cannot be (no such class, no room in the moby array, not in play) |
| `int32_t import_load(const char* name)` | the class brought into the level now, with what it spawns (drawn from the next frame; the modern renderer loads the level's moby assets again, about 25 ms): its id, -1 when it cannot be |
| `int32_t import_release(const char* name)` | the class taken out of the level: its objects removed at once, its memory given back a few frames later, the classes only it needed with it; how many classes went (0: not one of the level's imports). A class `level.txt` imports is back at the level's next load |

Classes that read no level data of their own planet (`compose.log` says `reads -`) work as they are (Umbris's turret
`umbris.turret`, Orxon's spore plant `orxon.spore_plant`). From ABI 8's game on, classes that read their planet's paths,
areas or boxes work too: they find their planet's level data at their planet's indices, and a class with a **profile** (the
game's `data/pool/profiles`) is given level data of its own round where `import_spawn` starts it (an area round it, its
patrol ahead of it...), which the next section's services change. The mobys a placement names (an attached part, the
troopers a ship carries) are spawned with it, and `import_load` no longer reloads the level's moby assets (about 1 ms).

### The level data of imported classes (ABI 8)

Test `RAC1_API_HAS(api, object_bind_path)` first. An imported object's private values that name its planet's paths,
areas, groups or other objects are its class's **slots**, named by its profile ([The open engine](open-engine.md#class-profiles));
`object_slots` lists them. A class without a profile has none. From ABI 9's game these services take the base level's own
objects too (a `base_spawn` object of a class with a profile, such as Kalebo III's robots on a Kalebo III level mod).

| Service | Does |
|---|---|
| `int32_t path_find(const char* name)` | level.txt's `path <name> x y z ...` line `name` (its points moved by the level's `offset`, as every coordinate): its handle, 0 when there is none |
| `int32_t path_create(const float* xyz, int32_t n)` | a path of the plugin's own: `n` points (1 to 64), `xyz[3 * n]` in the game's coordinates: its handle (until the level's next load), 0 when it cannot be |
| `int object_bind_path(uint32_t moby, const char* slot, int32_t path)` | the slot (a path or an area) of the imported object `moby` given the path's points: they are copied into the object's planet's level data (a path of the object's own there, freed when it is gone). 1 done, 0 not (no such object or slot, not a path's slot, no room) |
| `int object_bind(uint32_t moby, const char* slot, uint32_t value)` | the slot set to `value`: a `moby` slot takes another object's moby address (0: none), a `group` slot a `group_create` handle, a `word` slot the word. 1 done, 0 not |
| `int32_t group_create(uint32_t owner, const uint32_t* mobys, int32_t n)` | a group of `n` objects (moby addresses, 1 to 64) in the planet's level data of the imported object `owner` (from ABI 9's game also a `base_spawn` object of the base level's own class with a profile: in the base's groups): its handle for `object_bind`, -1 when it cannot be |
| `int32_t object_slots(uint32_t moby, char* out, int32_t cap)` | the slots of the object's class, `"name:kind name:kind ..."` (kinds: path, area, group, moby, word, vec3), into `out`: their count, 0 when it has no profile |

The enemies with profiles (their names in the game's `data/pool/names.txt`; each fought in the arena example's test copy):

| Name | What | Slots (their defaults at `import_spawn`) |
|---|---|---|
| `fleet.blarg_trooper` (17:1382) | Drek's fleet's Blarg trooper | `area` (a square of 24 round it); `box_a`..`box_d` (none: always awake) |
| `gemlik.flying_robot` (13:63) | Gemlik's flying robot | `path_a`, `path_b` (none, as on its planet) |
| `gaspar.walking_robot` (9:193) | Gaspar's walking robot | `path` (none, as on its planet) |
| `blarg.serpent` (6:1048) | Blarg's serpent: kept inside its pen | `pen` (a square of 8 round it) |
| `pokitaru.amoeboid` (11:572) | Pokitaru's amoeboid | `area`, `home` (squares of 12 round it) |
| `hoven.flying_trooper` (12:294) | Hoven's flying trooper (it does not wake for Ratchet beside it, on its planet either) | `patrol`, `line_a`..`line_c` (none), `area` (a square of 24 round it) |

```c
/* level.txt: import blarg.serpent / path pen 2 -20 0  14 -20 0  14 -8 0  2 -8 0 */
uint32_t m = api->import_spawn(api->import_class("blarg.serpent"), at, yaw);
if (m && RAC1_API_HAS(api, object_bind_path)) api->object_bind_path(m, "pen", api->path_find("pen"));
```

### Sessions (ABI 9)

Test `RAC1_API_HAS(api, session_on)` first. A level mod of `level.format` 3 is a session ([The open engine](open-engine.md#sessions-stage-5)):
loaded once, at the arrival; a death is a soft reset (Ratchet back at the current checkpoint with his health, no level
load, the `respawn` callback). level.txt's `checkpoint <name> x y z [yaw]` lines name the places; `start` (or, without
one, where the level starts Ratchet) is the first.

| Service | Does |
|---|---|
| `int session_on(void)` | 1: the level is a session, 0 not (the services below then do nothing and return 0 / -1) |
| `int checkpoint_set(const char* name)` | level.txt's checkpoint `name` the current one (where the next respawn puts Ratchet, and a save in the session keeps): 1, 0 none of that name |
| `int checkpoint_at(const float pos[3], float yaw, const char* name)` | a checkpoint of your own at `pos` turned `yaw` (radians), named `name` (NULL: `plugin`), the current one: 1 done |
| `int32_t checkpoint_get(float pos[3], float* yaw, char* name, int32_t cap)` | the current checkpoint (any pointer may be NULL): its place, yaw and name; the session's respawns so far, -1 outside a session |
| `int32_t respawn_policy(int32_t policy)` | the level's placed objects (level.txt's `moby` lines) at a respawn: `RAC1_RESPAWN_RESET` (those killed since the arrival come back as placed, except what the level's records keep killed for good: a crate broken, a pickup taken; level.txt's `respawn reset`, the default) or `RAC1_RESPAWN_KEEP` (they stay as they are); -1 only asks. The policy now, -1 outside a session |

The objects your plugin started (`base_spawn`, `import_spawn`, `object_spawn`) are never touched by a respawn: the
`respawn` callback is where you remove them or start them again. On a level of format 1 or 2 a death loads the level
again, as before: `level_end`, `level_start`.

```c
static void respawn(void* user, const rac1_respawn* r) {
    if (!mine || !fighting) return;
    enemies_remove_all();   /* the wave he died in: from its start again */
    wave_start(wave);
}
/* in rac1_mod_main: */ mod->respawn = respawn;
/* at a battle's start: */ if (RAC1_API_HAS(api, session_on) && api->session_on()) api->checkpoint_set("arena");
```

### Sections (ABI 10)

Test `RAC1_API_HAS(api, section_enter)` first. A session's level.txt can have `section` blocks and portals
([Sections](mods.md#sections), [The open engine](open-engine.md#sections-stage-6)); `main` is the part outside them. Every
section is streamed in while the landing plays; a switch is made at the start of a frame, in one frame, with no level load.

| Service | Does |
|---|---|
| `int section_load(const char* name)` | section `name` streamed in (read on a worker, committed a little each frame): 1 started or in already, 0 no such section |
| `int section_ready(const char* name)` | 1: it is in (a switch to it is made at once), 0 not yet, -1 no such section |
| `int section_enter(const char* name, const char* entry, int32_t fade)` | Ratchet to its entry `entry` (NULL or "": its first), the screen faded out and in over `fade` frames (0 none), at the next frame once it is in: 1 asked, 0 no such section or entry. The entry becomes the checkpoint |
| `int section_unload(const char* name)` | its objects out of play, its memory given back: 1, 0 not (main, the current one, no such) |
| `int32_t section_current(char* name, int32_t cap)` | the current section's name into `name`; its index (0 main), -1 no session with sections |
| `int32_t section_policy(const char* name, int32_t policy)` | its objects when Ratchet leaves it: `RAC1_SECTION_REMOVE` (out of play; the killed ones stay so), `RAC1_SECTION_FREEZE` (kept, not updated nor drawn), `RAC1_SECTION_KEEP` (kept running); -1 only asks |

The same services serve a section of a game planet's world ([Game worlds as sections](mods.md#game-worlds-as-sections)):
`section_load` reads its planet's files from the disc in the background (about 20 MB, a fraction of a second), and while it
is the current section the planet's objects there (`mobys_near`, the objects' memory) run on their own code with their
planet's level data; `section_unload` gives its memory back.

Callbacks: `section_leave(user, name)`, then `section_enter(user, name, entry)` (`entry` "" when the switch was a death's
checkpoint or a save's). The objects your plugin started are not a section's: a switch never touches them (remove them in
`section_leave` when they belong to the place left).

```c
static void enter(void* user, const char* name, const char* entry) {
    if (strcmp(name, "arena") == 0) wave_start(0);   /* the arena's battle as Ratchet comes in */
}
/* in rac1_mod_main: */ mod->section_enter = enter;
/* a door the plugin opens: */ api->section_enter("vault", "door", 20);
```

### Rails and the set-piece kit (ABI 11)

Test `api->abi >= 11` first (these entries are in ABI 7's room: NULL on games of ABI 8 to 10). The rails are level.txt's
`rail` and `rails` lines ([Grind rails](mods.md#grind-rails-and-set-pieces)), in main or a section: the game's own rail code
rides them (the Grind Boots needed: level.txt's `items grindboots` or `item_visit`). A rail is in the game's rail table
while its section is the current one (main's always, in a level without sections). On a level mod with rails of its own the
hero code's landing check takes a rail anywhere (Kalebo III's, Oltanis's and Blarg's builds limit it to their own levels'
rail spots: not on such a level mod).

| Service | Does |
|---|---|
| `int32_t rail_find(const char* name)` | the rail's handle (1..), 0 none |
| `int rail_info(int32_t rail, char* name, int32_t cap, float* length, int32_t* section)` | its name, its length in units, its section's index (0 main); any pointer may be NULL: 1, 0 no such |
| `int hero_rail(rac1_rail_info* out)` | 1 while Ratchet grinds (states 0x28 grinding, 0x29 / 0x2a jumping, 0x2b swinging the wrench, 0x42 hopping off), `out` filled: `rail` (its handle; 0 a rail of a plugin's own table), `state`, `segment`, `distance` along it, `length`, `speed` (units a frame), `direction` (1 along its points, -1 back), `pos` (the rail's point under him); 0 not |
| `int rail_point(int32_t rail, float distance, float out[3], float dir[3])` | the point `distance` units along it (clamped; a loop's wraps) and its direction there (unit); either may be NULL: for hazards and triggers along a rail |
| `int rail_enable(int32_t rail, int on)` | the rail out of the game's search (off: Ratchet cannot land on it nor jump across to it; one he is on he rides to its end) or back: 1 |
| `int hero_rail_attach(int32_t rail, float distance, int32_t direction)` | Ratchet put on the rail `distance` along it, riding `direction` (1 along its points, -1 back: the game's own grind always starts along them), as if he had landed: he is on it the next frame (the `rail` callback's ENTER). 0 not: no such rail, not in the current section, no Grind Boots, no hero |
| `int rail_speed(int32_t rail, float scale)` | his speed on that rail times `scale` (0.25 .. 4; 1 the game's): 1 |
| `int item_visit(int32_t item, int on)` | the item (0x1c Magneboots, 0x1d Grind Boots, 0x02 Heli-Pack, 0x03 Thruster-Pack, 0x04 Hydro-Pack, 0x06 O2 Mask, 0x07 Pilot's Helmet; others: their owned flag only) his for this level (on), or taken back (off: only one given this way or by level.txt's `items`): 1, 0 not (he owns it already: his own; not a level mod's level). Never in a save: the card's save is written without it; taken back when the level is left |
| `int fade(int32_t out_frames, int32_t hold_frames, int32_t in_frames, uint32_t rgb)` | the screen faded to `rgb` (0xBBGGRR) over `out_frames`, held `hold_frames`, faded back over `in_frames` (drawn over the HUD): 1 |
| `int fade_active(void)` | 0 none, 1 fading out, 2 held (the screen covered: the time for a `hero_place`, a `camera_set`), 3 fading back |
| `int camera_set(const rac1_camera* cam)` | the camera the plugin's from the next frame (`size` set; `blend` frames from the view now, 0 a cut): `RAC1_CAMERA_FIXED` (`pos`, `yaw` 0 along +x, `pitch` up positive), `RAC1_CAMERA_LOOK` (`pos`, looking at `target`, or at the moby `moby`, following it), `RAC1_CAMERA_PATH` (along the path `path` at `speed` units a second, `loop`, looking at `target` / `moby`, or ahead along the path when both are none), `RAC1_CAMERA_FOLLOW` (behind the moby `moby`, Ratchet's when 0: `pos` its offset in the moby's frame, x ahead y left z up, looking at the moby `target[2]` over its feet): 1, 0 bad. Until `camera_release` or the level's end; the pad still moves Ratchet (hold it with `input_hold` for a cutscene) |
| `int camera_release(int32_t blend_frames)` | the game's camera back, blended over `blend_frames` (0: a cut): 1 |
| `int32_t hazard_add(const rac1_hazard* h)` | a volume that hurts Ratchet while he is in it (his middle): `shape` `RAC1_HAZARD_BOX` (`lo` .. `hi`) or `RAC1_HAZARD_SPHERE` (centre `lo`, radius `hi[0]`), `damage` a hurt (the game's own: his knock-back, then its grace time), on a timer (`on_frames` on, `off_frames` off, `phase` frames into the round; `on_frames` 0: always on), moving with the level object `object` (its volume relative to the object's place; 0 none): its handle, 0 not (bad, 64 already) |
| `int hazard_set(int32_t hazard, int on)` | on (1), off (0), removed (-1): 1, 0 no such |
| `int object_follow_path(uint32_t obj, int32_t path, float speed, int32_t mode)` | a level object moved along a path (`path_find`'s, `path_create`'s) at `speed` units a second, from its first point, `RAC1_PATH_ONCE` (to its last point, then stopped), `RAC1_PATH_LOOP` (round again) or `RAC1_PATH_PINGPONG` (back and forth), in the objects' pass: Ratchet standing on it rides it (the game's own moving-platform ride: its move each frame given to his). `path` 0 or `speed` 0: stopped where it is. 1, 0 no such object or path. 16 such objects at once |
| `float object_path_at(uint32_t obj)` | how far along its path it is (units), -1 none |

A moving platform's shape is its class's collision: its box, or a mesh of its own (`class <name> <model.obj> collision
<coll.obj>`, [Objects](#objects)), so a deck with rails or walls carries Ratchet and keeps him in.

```c
static int32_t rail;
static void on_rail(void* user, int32_t r, const char* name, int32_t ev) {
    if (r == rail && ev == RAC1_RAIL_END) escape_done();        /* the escape's rail ridden to its end */
    if (r == rail && ev == RAC1_RAIL_LEAVE && !done) escape_failed();
}
/* level_start: */ rail = api->rail_find("escape");
/* the escape's start, the screen faded: */ api->fade(15, 20, 15, 0);
/* ... at fade_active() == 2: */ api->hero_rail_attach(rail, 0.0f, 1);
/* in rac1_mod_main: */ mod->rail = on_rail;
```

### Hero modes (ABI 12)

Test `RAC1_API_HAS(api, hero_build)` first. In a session ([The open engine](open-engine.md#hero-contexts-stage-9)) Ratchet runs
on Veldin's hero code; another planet's own hero code can run him instead, with that planet's camera code (the cameras of its
own types: Kalebo III's race camera, Quartu's Giant Clank camera), and he can become Clank, Giant Clank or ride a hoverboard,
with the game's own code for each. A section's level.txt `hero` line does the same when Ratchet enters it
([Hero modes](mods.md#hero-modes)); a switch sets the entered section's (its line's, or Veldin's), so call these after the
`section_enter` callback.

| Service | Does |
|---|---|
| `int hero_build(int32_t level)` | the hero code and camera code of `level` run Ratchet from now on: 16 Kalebo III (its hero rides the hoverboard), 15 Quartu, 13 Gemlik, 10 Orxon, 5 Rilgar; -1 the session's own (Veldin's). `RAC1_HERO_BUILD_GENERIC` (-2): the generic hero code (the game's lava) on a level mod of **any format** whose base has hero code of its own (Kalebo III's: level.txt's `hero generic` does it at the load). 1 done, 0 not (no session, a level without hero code of its own). Off a hoverboard first when the new code has none |
| `int32_t hero_build_now(void)` | the level whose hero code runs Ratchet, -1 the session's own |
| `int hero_mode(int32_t mode, uint32_t obj)` | Ratchet becomes `mode` riding the object `obj` (an object of that mode's class: `import_spawn`'s): `RAC1_HERO_CLANK` (Orxon's Clank, `"10:87"`), `RAC1_HERO_GIANT_CLANK` (Quartu's Giant Clank, `"15:419"`: with `hero_build(15)` for his camera), `RAC1_HERO_BOARD` (a hoverboard, `"16:439"`, with `hero_build(16)`); `RAC1_HERO_NONE` (`obj` 0): back to Ratchet where the object is (Clank's health given back as the game does). 1 done, 0 not (dying, already in a mode: leave it first, no such object, no board code) |
| `int32_t hero_mode_now(void)` | `RAC1_HERO_NONE`, `_CLANK`, `_GIANT_CLANK` or `_BOARD` |
| `int32_t hero_energy(int32_t set)` (ABI 18) | Giant Clank's energy bar, 0 to `RAC1_GIANT_ENERGY_MAX` (200), the one on Quartu's HUD: `set` >= 0 sets it first (`hero_energy(RAC1_GIANT_ENERGY_MAX)` refills it), -1 reads it. Returns the energy now, -1 when Ratchet is not Giant Clank. `hero_mode` starts him with the most; the enemies' hits take from it, and at 0 he falls (state 0x62): Ratchet is dead and the session's soft reset follows |

The classes must be in the level: an `import` line (`import 10:87`), or a section's `hero ... clank` line imports them. Giant
Clank spawns three classes of his own planet while he fights (the missiles of his hands, the energy bomb of his ground pound, the
light shaft of his jump landing: `15:256`, `15:1523`, `15:1427`): `hero_mode` imports them itself when it enters the mode and
takes them out when it leaves it (log: `[hero] Giant Clank's class 15:256 ... imported`), so a plugin needs only `15:419`. They
need three free slots of the class table (224 classes at once, which the other planets' enemies and worlds of a big mod can
fill: the log says `could not be imported`, and the rockets and the bomb are then not there): `import_release` what the
challenge does not need first, or enter the mode before loading the enemies. As
Clank or Giant Clank the hero's moby (`PLAYER + 0x2080`) is the mode's object; `hero()` stays Ratchet's. A death in a mode
brings Ratchet back as himself at the checkpoint (a section's `hero` mode is entered again there). Your plugin's object
for the mode stays when he leaves it: remove it (`moby_remove`) if it should go.

```c
/* Giant Clank where Ratchet stands, from a plugin (the section has no hero line) */
float p[3]; /* Ratchet's position */
const int32_t c = api->import_class("15:419");     /* level.txt: import 15:419 */
const uint32_t gc = api->import_spawn(c, p, 0.0f);
api->hero_build(15);                                /* Quartu's hero code and Giant Clank's camera */
api->hero_mode(RAC1_HERO_GIANT_CLANK, gc);
/* ... later: */ api->hero_mode(RAC1_HERO_NONE, 0); api->hero_build(-1); api->moby_remove(gc);
```

A hero build **replaces** the base's own hero code, it does not add to it: on a Kalebo III base (the arena) `hero_build(15)`
runs Quartu's code alone, as on Quartu. The hero code of a section can change as often as the plugin likes: in one section
(the arena's `quartu`) a challenge can ride the hoverboard (`hero_build(16)`, the board, `hero_mode(RAC1_HERO_BOARD, b)`), leave
it (`hero_mode(RAC1_HERO_NONE, 0)`, `hero_build(RAC1_HERO_BUILD_GENERIC)` or `-1`) and the next one be Giant Clank
(`hero_build(15)`, `hero_mode(RAC1_HERO_GIANT_CLANK, gc)`), then the board again: tested in `world quartu`, each mode's own states,
camera and effects each time. Giant Clank's body (the collision capsule: 5.25 tall, 3.75 across) is Ratchet's at the start of
the mode and grows to his in about two seconds, as on Quartu; Giant Clank walks on the mod's geometry with that body: steps and
walls the size of Ratchet's are not steps for him (a 5-unit block can be walked onto, a 6-unit wall is stopped at), and what is
thinner than his body (a rail's collision strip, a railing) can perch him: keep what he should not walk onto out of reach, or
off the level while his mode lasts.

### Bosses (ABI 13)

Test `RAC1_API_HAS(api, boss_set)` first. A section's level.txt `boss` line ([Bosses](mods.md#bosses)) names its bosses by
class: a death of Ratchet's in the section takes a boss still in play out and places it again (the fight starts over: its
health, its phase), and a boss leaving play otherwise is **beaten**: the `boss` callback says so, and it is not placed again
in this visit of the session. The game itself never ends there: what follows a win (a door opened, a portal, a reward) is
your plugin's.

| Service | Does |
|---|---|
| `int boss_set(uint32_t obj)` | the object `obj` (in play in the current section: one of its placed objects, or one you spawned with `import_spawn`) one of the section's bosses, as a `boss` line makes it: one you spawned is spawned again where it was when you set it after a death. 1 done, 0 not (no sections, no such object) |
| `int32_t boss_beaten(const char* name)` | the bosses beaten in section `name` (`""` or NULL: the current one) in this visit of the session; -1 no such section |

```c
/* the Snagglebeast beaten in the cave: back to main after a moment, with a fade (your own reward, door or portal here) */
static uint64_t won_at;
static void on_boss(void* user, const char* section, int32_t cls, uint32_t obj, int32_t event) {
    if (event == RAC1_BOSS_BEATEN && strcmp(section, "cave") == 0) won_at = api->frame_count();
}
static void on_frame(void* user) {
    if (won_at != 0 && api->frame_count() == won_at + 300) api->section_enter("main", "from_cave", 30);
}
/* rac1_mod_main: */ mod->boss = on_boss; mod->frame = on_frame;
```

### The hoverboard outside a race (ABI 16)

Test `api->abi >= 16` (or `RAC1_API_HAS(api, board_rule)`) first. Kalebo III's and Rilgar's hoverboard (`RAC1_HERO_BOARD`)
is their race's: its code counts the laps on its planet's race path, shows the race HUD (lap, time, place), and puts a fall
"back on the track" (z under 76 on Kalebo III, 61.4 on Rilgar, the nearest point of the race path). On a level mod's level
the board is **free** where there is no such race (by default: main and the mod's own sections, and other planets' worlds:
`world quartu`): no laps, no race HUD, and a fall (under the fall height) puts Ratchet back on the board where he got on
(or at your place); a wipe-out (a wall met) puts him back where he rode 40 frames before. In its own planet's world
(`world rilgar` with `hero rilgar board`, `world kalebo` on a session on another base) it is that planet's race, on its own
heights. These last until the level ends (a section switch keeps them).

| Service | Does |
|---|---|
| `int32_t board_rule(int32_t rule)` | `RAC1_BOARD_AUTO` (the default above), `RAC1_BOARD_FREE` (free everywhere), `RAC1_BOARD_RACE` (the race's code as on its planet, wherever he is; -1 only asks): the rule in force now, `RAC1_BOARD_FREE` or `RAC1_BOARD_RACE` |
| `void board_return(const float pos[3], float yaw)` | where a free board's fall puts him back on it, turned `yaw`; `NULL`: where he got on (the default) |
| `void board_fall(int32_t set, float z)` | a free board's fall height: under `z` he falls (the race's fall: a moment in the air, then back on the board at the place above); `set` 0: 2 units over the death height (the section's `death_height`, else its world's or the level's) |
| `int32_t board_touching(uint32_t* out, int32_t max)` | the mobys Ratchet on the board touches now (the game's own sphere query on their collision, about his body; the board and Ratchet left out): their count, at most `max` into `out`; 0 off the board. The game does nothing to them: `hit_send` them yourself |

```c
/* Quartu's world as a section: the board ridden free from where Ratchet stands; the robots it runs into knocked down */
const uint32_t bh = api->base_spawn(439, here, yaw);      /* level.txt: spawn 439 1 (Kalebo III's base) */
api->hero_build(16);                                       /* Kalebo III's hero code rides it */
api->hero_mode(RAC1_HERO_BOARD, api->base_moby(bh));
api->board_return(start, 0.6f);                            /* a fall: back at the arena's start */
/* in the frame callback: */
uint32_t m[8];
for (int k = 0, n = api->board_touching(m, 8); k < n; ++k) api->hit_send(m[k], RAC1_HIT_PLAYER, 10.0f, api->hero());
```

### Putting a section back (ABI 17)

Test `api->abi >= 17` (or `RAC1_API_HAS(api, section_reset)`) first. A section's placed objects that were killed stay so for
the whole visit of the session (the policy `RAC1_SECTION_REMOVE` brings back the living, not the killed; a save keeps it),
and a boss beaten stays beaten (`boss_beaten`). A challenge that is played again, using the objects of a planet's world or
of a section of the mod's own, wants the section as it was at its first entry:

| Service | Does |
|---|---|
| `int section_reset(const char* name)` | section `name` as at its first entry: what is in play of it (its objects, the mobys they spawned, the bosses you named with `boss_set` and spawned) taken out; the killed and the beaten ones forgotten, placed again when it is entered next (their spawns gone, its bosses to beat again: `boss_beaten(name)` is 0, a boss fought from its start); its level state (the crates broken, the things taken, what the boss's death wrote: the records the game's spawn rule reads) back to a first visit's. 1 done; 0 not, and the log says why: no session with sections, no such section, **main** (its objects are the session's: a death's soft reset is its `respawn` policy), **the current section** (its objects are in play: leave it first), or one a switch into it is pending |

Or in level.txt, a `fresh` word on the section's line (`section cave remove respawn reset fresh`): the section is put back
at **every entry** (a switch into it, a portal, `section_enter`, a save's load), so the plugin has nothing to call. A death
inside the section is not an entry: its `respawn` policy decides as before. Both are the same reset; `fresh` has no
service: set it in level.txt.

What a save holds after it: a section put back holds nothing of it. The save's session item lists a section's killed
objects (not to come back until a death there); after a reset the list is empty ("0 placed objects gone"), a `fresh`
section's is always empty, and the card's own records (the crates broken in a section of the mod's own) are cleared with the
reset. A save made before the reset and loaded after it is as it was saved.

Limits: a world's level state (its crates, things taken, a boss's death) is kept per **world level**, not per section: two
sections of the same planet's world share it (a reset of one resets it for the other); give each planet's world one section
(two sections of Umbris's world in one session crashed the game when the boss's cave was left, in the test: not looked into). The plugin's own objects (`import_spawn`, `base_spawn`) are the plugin's:
remove them yourself. `boss` callback `RAC1_BOSS_AGAIN` is not sent for a boss placed again by a reset (look for it with
`mobys_near` after the section is entered).

```c
/* the Great Escape again: every planet's world as at the first try */
static const char* const WORLDS[] = {"quartu", "batalia", "rilgar", "umbris"};
for (int i = 0; i < 4; ++i) api->section_reset(WORLDS[i]);      /* Ratchet is in the arena: none is the current section */
api->section_enter("quartu", "in", 0);
```

### Music tracks (ABI 19)

Test `api->abi >= 19` (or `RAC1_API_HAS(api, music_track)`) first. A level mod can have more music than its level's:
level.txt's `music_track <name> <loop> [<intro>]` lines (as many as you like; the files as the `music` line's: a WAV, an
Ogg Vorbis file or a VAG, mono or stereo, an intro played once before its loop: [Mods, "Level mods"](mods.md#level-mods)).
`<name>`: letters, digits, `-`, `_`, `.` (at most 31).

- `music_track(name, fade_frames)` plays that track instead of the music: the playing music faded out over `fade_frames`
  frames (at most 600; 0: stopped at once), then the track from its start (its intro, then its loop). **While it plays, the
  music stays**: a section switch (a portal, `section_enter`, a death's checkpoint in another section) does not put the
  section's music on, and a death (a session's soft reset, or a level mod's restart) does not restart it: it plays on.
  The same track asked again while it plays goes on (no restart); another one replaces it. 1 done; 0 the level has no
  such track (the log says so: `music_track("..."): the level has no such music_track`).
- `music_track(NULL, fade_frames)` ends it: the level's music again (the current section's, in a session with sections:
  the music the last switch would have put on), faded the same way. 1 (also when no track plays).
- `music_track_now()`: the track playing (its level.txt name; also while fading to it), NULL none (also while fading back).
- Leaving the level ends it (the next arrival plays the level's music); so does `music(track)`. A save does not keep it:
  a save loaded (a level load) starts with the level's music (call `music_track` again from `session_load` if a battle
  goes on). Its volume is the music's (Options), and it pauses with the game, as the level's music does.

```c
static void challenge_start(void) { if (api->abi >= 19) api->music_track("fight", 60); }
static void challenge_end(void)   { if (api->abi >= 19) api->music_track(NULL, 60); }
```

The log says what plays: `[music_track] "fight" plays (sectors ...)`, `[music_track] the level's music again`.

### Typed reads and writes (ABI 20)

On `native/1.0` only (0.8.x is ABI 19). The first step of 1.0's typed API (rac-engine `docs/modding.md`, section 13):
what a plugin read and wrote through `api->ram` and `sw` / `sb` / `swf` at fixed places, as named services. Each does the
same reads and writes, in the same order, as the raw access it names (writes journaled as `sw`'s are), so a plugin moved
to them behaves the same; on a game whose memory is laid out otherwise, they give the same answers from that game's own
storage, which the raw offsets cannot. Test `RAC1_API_HAS(api, moby_pos)` first. A moby is any moby's address (not
checked to be a live one, as the raw access was not); an address the game's memory does not hold reads 0 and is not written.

| Area | Services | Was |
|---|---|---|
| a moby | `moby_pos`, `moby_set_pos` (axes `RAC1_AXIS_X/Y/Z/ALL`; call `moby_moved` after, as before), `moby_yaw`, `moby_set_yaw`, `moby_state`, `moby_set_state`, `moby_flags` (`RAC1_MOBY_HIDDEN`), `moby_class`, `moby_uid` | +0x10, +0x48, +0x20, +0x34, +0xa6, +0xb2 |
| its class's values | `moby_has_pvars`, `moby_pvar`, `moby_pvarf`, `moby_set_pvar`, `moby_set_pvarf` | +0x78 and the pvars' offsets |
| the hero | `hero_state`, `hero_item`, `hero_set_health` | the hero's addresses |
| the items | `item_owned`, `item_set_owned` (no HUD message, no weapon given: `weapon_allow` / `weapon_equip` for that), `item_gold`, `item_text_id` | the items' bytes |
| the texts | `game_language` (1 English .. 5 Italian), `text_count`, `text_at`, `text_find` (the game's bytes, not ASCII: accented letters are 0x80..0xac) | the text table |
| the level | `level_current`, `grind_rail_count`, `grind_rail`, `level_path_count`, `level_path` (the game's own rails and paths; `rail_find` for level.txt's) | the level's tables |

`RAC1_MOD_DECLARE_ABI_MIN(n)`, in place of `RAC1_MOD_DECLARE_ABI()`, declares the oldest ABI the plugin runs on: a
plugin that tests `RAC1_API_HAS` before each newer service and does without it then loads on an older game too
(`rac1_mod` is unchanged since ABI 13). Daino's Arena (`examples/night-arena/`) uses the typed services on `native/1.0`.

```c
float p[3];
if (RAC1_API_HAS(api, moby_pos) && api->moby_pos(obj, p)) { p[2] += 1.0f; api->moby_set_pos(obj, p, RAC1_AXIS_Z); api->moby_moved(obj); }
```

### Playing over the network (ABI 21)

In a session over the network every machine computes every frame itself, from the same start and the same buttons. A machine
that joins gets the game's memory, and your level objects, triggers and random numbers with it; your plugin's own variables
are outside all that. Declare them once, from `rac1_mod_main`:

```c
static struct { int mode, wave; uint32_t boss; } g;
static int timer[4];

const rac1_sync_block blocks[] = {{"g", &g, sizeof g}, {"timer", timer, sizeof timer}};
const rac1_sync sync = {sizeof sync, 1, blocks, 2, NULL, NULL, NULL};
if (RAC1_API_HAS(api, sync_declare)) api->sync_declare(&sync);
```

- **Declare every variable that decides what a frame does.** One left out, and the machines part from the join on. They are
  also compared while the session plays (once a second): a difference shows as an out of sync and is put right.
- **No pointers**, in them or in your classes' `state_size` bytes: an address means nothing on another machine. Keep an index.
  Object handles, moby addresses and class, sound and rail handles are fine: they are the same on every machine.
- **Leave out what is each player's own**: the texts of the HUD (their language), the progress their save keeps. If the progress
  decides something in play (what a menu offers), keep a copy for the play and declare that one.
- `version`: another number when what the bytes mean changes. Name, size and version must be the same on both machines, or the
  join is refused.
- `ready`: 0 while something you make from the level (a grid, a table) is not finished: a join waits for it.
- `restored`: the declared bytes were just replaced. Make again what you derive from them; do not call services that change the
  game. Return 0 when they do not fit: the join is refused and the machine goes back to what it had.
- At most 32 blocks. They must fit in 64 KB, and everything a level mod's state takes (your blocks, the objects, the engine's own) in 512 KB.
- A join waits while the level's sections stream in, while Ratchet is outside main, while `camera_set`'s camera is on, and while a class
  loaded with `import_load` is in.

A plugin that declares nothing plays as before; a machine that joins its level parts from the others.

### Saving (ABI 15)

Test `api->abi >= 15` (or `RAC1_API_HAS(api, game_save)`) first. A plugin can save the game, as leaving a planet does: into
the memory card's slot the player chose (the one the game was loaded from, saved to, or started in), with no menu.

| Service | Does |
|---|---|
| `int game_save(void)` | a save of the game into the player's slot started: 1 started, 0 not (see below). The game's own save on leaving a planet (`level_change_request`, 0x24d430): the clock, the level's talkers and map kept, the slot's record and the game's and this level's blocks made at once, then written by the card over the next frames |
| `int game_saving(void)` | 1 while a save of the game is being written to the card (a `game_save`'s, the Save page's, a planet's, a new game's), else 0 |

- **Asynchronous.** `game_save` makes the save's blocks at once (the game as it is in that frame) and returns; the card
  writes them over the next few frames (`game_saving` is 1 until then). When the write is over, `save<N>.pc` is written
  beside it, and every plugin's `save` callback (and in a session `session_save`) runs then, as in every save: your records
  go into the save with it. Update them before calling `game_save` (or at the latest in `save`).
- **What it saves** is what a planet's save saves: the game's block (bolts, items, weapons, the time played, ...) and the
  current level's block; the other levels' blocks on the card stay as they were. On a level mod's level it is the game's
  save made there ([Mods, "Saves"](mods.md#level-mods)): the base level's number in the save, the level's progress in
  `save<N>.pc`; loading it with the mod on brings the player back to the level (in a session: at its current checkpoint,
  in its section, your `session_load` bytes given back). The items `item_visit` gave are not saved.
- **0, not started**, when: no slot was chosen (a game started by `RAC1_GOTO`, or never saved nor loaded); no save is in
  use (the card was pulled out or failed since: the game no longer saves on leaving a planet either); a save is being written or the card is
  busy (another `game_save`, so calling it twice in a row starts one save); the slot's save was read with problems (the
  game refuses to save over it); not in play: a menu, the pause menu, a cutscene, a movie, the ship, the vendor, a memory
  card screen (game mode not 0); the level being left (a level change, a save being loaded); Ratchet dead (from his
  health at 0 to the respawn); a section switch running (its streaming, its fade); a loaded save's checkpoint not taken
  yet; the HUD callback or a replay; the last `game_save` started less than a second (60 frames of play) ago. The log
  says why (`[mods] game_save: not now (...)`, each reason once in a row).
- **Calling it every frame** is safe: it starts a save at most once a second, and never while one is written. Do not:
  each save writes the slot's files on the player's disk. Call it at a moment worth saving (a challenge won).
- **A death, a section switch or a level change after it** does not cancel it: the blocks were made in the call, the card
  finishes writing them (after the level's load, for a level change). Your `save` callback then runs at that later moment.
- **The card's errors** are the game's, as for a planet's save (its memory card screens); `game_saving` goes back to 0
  either way. On a PC the card's files are written through to the disk: a disk that cannot take them (full, not writable)
  is not an error the game sees, the log says `[memcard] cannot write ...`.
- **It takes about 18 frames** (the card machine's steps: the open, the seeks, the writes and the close, one a frame).
- From the callbacks of play (`frame`, `trigger`, `rail`, `boss`, `test`, ...), never from `hud` nor during a replay.

```c
/* a challenge won: the record kept, then the game saved, "Saved" shown while it is written */
static int g_saved_msg;
static void challenge_end(int won) {
    if (won) g_record.wins++;
    if (api->abi >= 15 && api->game_save()) g_saved_msg = 1;
}
static void my_hud(void* user) {
    if (g_saved_msg && api->game_saving()) api->hud_text(20, 380, 0x80ffffffu, "Saving...");
}
```

### Classes and objects (ABI 2)

| Service | Does |
|---|---|
| `int class_define(const rac1_class_def* def)` | the behaviour of the level class `def->name` (copied; call again with the same name to replace it). Call in `rac1_mod_main`. 1 done, 0 not (no name, 64 classes already) |
| `int32_t class_find(const char* name)` | the current level's class of that name: its index (0.. in level.txt's order), -1 |
| `uint32_t object_spawn(int32_t cls, const float pos[3], float yaw)` | a new object: its handle, its class's `spawn` run first (with `placed` 0, `params` ""); 0 when none (no such class, 256 objects, the game's mobys all used) |
| `void object_remove(uint32_t obj)` | its class's `remove`, then it is gone (its moby freed, its state freed). May be called from its own callbacks |
| `uint32_t object_moby(uint32_t obj)` | its moby: position +0x10, rotation +0x40, scale +0x2c and the moby services (do not `moby_remove` it) |
| `uint32_t object_of_moby(uint32_t moby)` | the object a moby carries, 0 none (what `collide_ray` uses) |
| `int32_t object_class(uint32_t obj)` | its class's index, -1 no such object |
| `void* object_state(uint32_t obj)` | its state: its class's `state_size` bytes, zeroed at its spawn; NULL when the class has none |
| `int object_param(obj, key, out, cap)` | a placed object's `key=value` word: the value into `out` (cut to `cap`), 1 found, 0 not |
| `uint32_t object_named(const char* name)` | the placed object with `name=<name>`, 0 none |
| `void object_place(obj, pos, rot, scale)` | move it: `pos` (NULL kept), `rot` (x y z radians, NULL kept), `scale` (its model and box times this; <= 0 kept). Its matrix is made at once |
| `void object_show(obj, on)` | its model drawn or not (its collision stays) |
| `void object_solid(obj, on)` | its collision on or off (a ghost class's objects have none to turn on) |
| `int32_t object_count(void)`, `uint32_t object_at(int32_t i)` | the live objects, 0..count-1 (the order changes as objects come and go) |

### Hits (ABI 2)

| Service | Does |
|---|---|
| `void hit_send(uint32_t moby, uint32_t kinds, float strength, uint32_t from)` | a hit record on `moby`, as the game's attacks write them: what an enemy, a crate or one of your objects reads as a hit. `kinds`: `RAC1_HIT_*` (the game's classes look for their own bits: props `RAC1_HIT_PROP`, enemies `RAC1_HIT_ENEMY`) |
| `int hit_take(uint32_t moby, uint32_t kinds, rac1_hit* out)` | the hit `moby` took this frame with one of `kinds`, into `out`, consumed: 1; 0 none. (Your objects' hits come to their class's `hit` callback: no need to ask.) |

### Triggers (ABI 2)

| Service | Does |
|---|---|
| `int32_t trigger_find(const char* name)` | its index (level.txt's order), -1 |
| `int trigger_inside(int32_t index)` | 1 while Ratchet is inside (as of this frame's test, before `frame`) |

## Objects

A **level object** is an object of one of the level's own classes. What it is, in the engine:

- **A moby** of the base level's bolt crate class (every level a format 1 mod builds on has it), which the game sees
  as any of its objects: Ratchet stands on it and bumps into it, the game's rays hit it, his weapons and wrench hit it
  (hit records), sounds can follow it. Its crate code never runs, the game does not draw it, and it is updated at any
  distance. Its collision is the crate's box, scaled to the class's `size`: a cube, `size` on each side, centred on the
  object's x and y, rising from its origin. (A `ghost` class has none.) A class with a collision mesh of its own (level.txt's
  `class <name> <model.obj> collision <coll.obj>`, ABI 11) has that mesh instead, turned and scaled with the object: a
  ring, an arch, a deck with walls, stood on and bumped into where they are drawn (255 vertices at most).
- **A model**: the class's model, drawn by the modern renderer (the GL and Vulkan renderers) at the moby's position,
  rotation and scale, lit and fogged as the level's meshes. The faithful renderer (a debug choice) does not draw it.
- **Behaviour**: the class's callbacks in your plugin, and a state block per object.

```c
typedef struct turret { float home[3]; int cooldown; } turret;

static void turret_spawn(void* user, uint32_t obj, const rac1_spawn* sp) {
    turret* t = api->object_state(obj);
    memcpy(t->home, sp->pos, sizeof t->home);
}
static void turret_update(void* user, uint32_t obj) {
    turret* t = api->object_state(obj);
    if (t->cooldown > 0) --t->cooldown;
    /* ... turn to Ratchet, object_place(obj, NULL, rot, 0) ... */
}
static void turret_hit(void* user, uint32_t obj, const rac1_hit* hit) {
    api->object_remove(obj);
}

RAC1_MOD_EXPORT int rac1_mod_main(const rac1_api* game, rac1_mod* mod) {
    api = game;
    mod->size = sizeof(rac1_mod);
    rac1_class_def d = {sizeof d};
    d.name = "turret";              /* level.txt: class turret turret.obj size 1.5 */
    d.state_size = sizeof(turret);
    d.spawn = turret_spawn;
    d.update = turret_update;
    d.hit = turret_hit;
    api->class_define(&d);
    return 0;
}
```

- **Binding.** At a level's load each of its classes takes the behaviour your mod's plugin defined under its name;
  failing that, another plugin's (in the load order); failing that, none (the log says which). One plugin may define
  classes for several levels: unused definitions cost nothing.
- **Order.** In a frame, objects run in the moby pass's order (by the carrier's class: all objects together, in no
  order you should rely on). A callback may spawn and remove objects, its own too: an object removed in `hit` gets no
  `update`; one spawned during the pass first updates next frame.
- **Moving one.** `object_place`, or write its moby's position / rotation and call `moby_moved`. Its model follows
  each frame. Angles may grow as you like (a yaw you add to every frame): `object_place`, `object_spawn`, `hero_place`
  and `moby_moved` fold them into -pi..pi. (The game's rotation matrix folds its angles once only: past about 3 pi / 2
  its sine runs away and the model grows huge. If you write +0x40..+0x48 yourself, keep them in range or call
  `moby_moved`.)
- **What the game does not do for it.** It does not fall, collide with the level or animate by itself: your `update`
  moves it (use `collide_ray` to find the ground). It is not remembered in a save: placed objects are there again
  each time the level loads (keep what was collected or broken yourself, in `save` / `load`, and `object_remove` it
  in `level_start`).

## Base level objects

A level on a base level other than Veldin is there for the base level's objects, its enemies first. Two ways:

- **Placed**: level.txt's `moby <class> <x> <y> <z> [<yaw>]` (docs/mods.md, Objects): there at the level's start,
  uids 1.. in the lines' order; `moby_by_uid(uid)` is 0 once one is gone.
- **At run time** (ABI 3): level.txt's `spawn <class> <count>` gives room for `<count>` live objects of the class at once.
  The composer places that many copies of the base level's first placement of the class; when the level has loaded the
  game takes them out of play, keeping each one's moby and private values (pvars) as the load left them. `base_spawn`
  starts one of them again at the place given, exactly as loaded (its class runs from its start: it notices Ratchet,
  attacks, takes his hits, dies, drops its bolts); `base_moby(handle)` is its moby until it is gone; its room is free
  again then (`base_free`). They are never saved: a level loaded again starts with all of them free.

```c
static uint32_t wave[3];
static void frame(void* user) {
    for (int i = 0; i < 3; ++i) {
        if (wave[i] != 0 && api->base_moby(wave[i]) == 0) wave[i] = 0;   /* died */
        if (wave[i] == 0) {
            float p[3] = {200.0f + 8.0f * i, 200.0f, 100.5f};
            wave[i] = api->base_spawn(1445, p, 0.0f);                    /* Kalebo III's robot */
        }
    }
}
```

**Kalebo III's robots (1445) guard a place.** Their first update keeps where they stand as their guard point (pvars
+0x1d0..+0x1d8); each frame they pick a target (Ratchet: its moby at +0x1c0, its position at +0x180..+0x188) and give up
for good (+0x1c4 = 2, which nothing clears) when it is more than 16 units from the guard point on the ground or more than
3 units above or below the robot: they walk back to the guard point and stand there. `base_spawn` starts each one fresh,
so its guard point is where it was spawned (tested: +0x1d0 is the spawn position after its first update), not the pool's
placement; but a robot spawned 17 units from Ratchet gives up at once. `base_hunt(base_moby(h), 1)` makes it hunt him
anywhere: after each frame's updates the game puts its guard point on Ratchet and clears its giving up. Kept until the
moby is gone (the level left, killed, removed); `base_hunt(moby, 0)` stops it. The robots walk straight at Ratchet (no
paths): a wall between stops them. The game updates a moby only within its update distance of the camera (moby +0x30,
64 units for the robots; 0xff: always): level.txt's `update_all` line ([Base levels](mods.md#base-levels)) updates every
moby of a level mod's level wherever the camera is.

What works per class is the base level's class's own business: an enemy that walks and fights on flat ground works; one
that follows the base level's paths, waits for another object, a mission or a cutscene does not, unless the game gives
it what it waits for, as for Kalebo III's enemies below (docs/mods.md, [Base levels](mods.md#base-levels) lists what was
tried on Kalebo III). Test with `RAC1_MODS=1 RAC1_MOD_CODE=1` and
`RAC1_SIM_INPUT=attack` (Ratchet swinging the wrench) headless.

### Kalebo III's enemies (ABI 5)

(Since ABI 8's game what follows is these classes' profiles, `data/pool/profiles/L16_*.txt`, and their host behaviours: the
same values and the same behaviour, checked by the arena example's challenges giving the same RAM hashes.)

On Kalebo III's own level its enemies wait for the level's data: its paths (the walks, the flights, the areas they watch),
its moby groups (the Gadgetron robots' doors), its markers, a trigger object that wakes them. A level mod has none of it
(the composer keeps the ship's flight path only), so a `base_spawn` of these classes on a Kalebo III base gives the object
what it reads: paths of its own (the game's path table's free entries, from its end; their points in the mods' block of
memory below the level mods' texts, 0xdf000..0xe0000, 4 KB, room for about 40 of these objects in all), its pvars' indices
set to them or to none. Each `spawn` line's objects get theirs when the level loads (`[sdk] Kalebo III's enemies: N pool
objects given paths of their own`; one with no room left is never started: `base_spawn` skips it). `moby` lines of these
classes are not given any (they stay as before: do not use them).

| Class | What | `base_spawn` (guarding) | `base_hunt(m, 1)` | Needs |
|---|---|---|---|---|
| 52 | the bomb bots: round, a red eye, they roll at Ratchet and blow up (they hurt him, die with it) | watches a square of 24 round where it was spawned: comes for him within it (12 units, 24 alerted) | its alert timer (+0x190) kept running: its target search takes Ratchet at any distance, no giving up | its area: a path of its own (+0x180) |
| 541 | the Gadgetron robots, crash-test-dummy markings; three weapons (`base_option(h, RAC1_BASE_WEAPON, w)`): 0 a bomb launcher (lobs bombs, class 281), 1 a club (hits what it touches), 2 a flamethrower (the default) | patrols between where it was spawned and 5 units ahead (the club walks back and forth on it), attacks Ratchet from there, killed for good (no lives) | its patrol's two points put beside Ratchet on its side (the launcher 9 units away, the flamethrower 3.5, the club through him), again when he has moved 4 units; it walks on its own floor's height | on their level: hidden in an alcove until class 654 opens their group's door and walks them out (+0xcc, +0xc4), the lives +0xc8, the markers +0xd0/+0xd4, the area +0xd8. Here: no door, no lives, no markers (a marker's turn is Ratchet), the area the whole level; shown and put in its weapon's patrol after its first update |
| 638 | the jetpack troopers: hover, shoot green bolts (class 49) | where it was spawned (not on a path, not carried), watches a square of 24 round it; it settles half a unit over the floor under it (its model hangs over that point, as on its own level), the same over a ramp, a step or a block | its alert timer (+0x2e0: range 255) kept running, its home 10 units from Ratchet on its side (a few units aside each, short of a wall between them), flown to (state 1) when he has moved 4 units | on their level: a random point of a path (+0x120), carried by a dropship (+0x128, read once at its start: state 10 is "aboard"; cleared once it is dropped). Their own code flies straight at its target at the target's height, through anything (their level's paths keep clear of walls): here the game takes back a move into a wall (the level's collision), sliding along it or rising over it, and keeps them over the floor |
| 1356 | the dropships: fly in, drop their troopers, shoot (class 50), can be shot down | spawned at its **landing point** (`pos`; it hovers 9 units above it), facing `yaw`: comes down from 60 units behind and 25 up, drops its troopers (`base_option(h, RAC1_BASE_TROOPS, n)`, n <= 4, from class 638's `spawn` room: a `spawn 638` line is needed) one every half second, flies off ahead and up and is gone | stays over the landing point after dropping them and fights (the area the whole level) until shot down; its troopers hunt too | on their level: an arrival and a leave path, an area to wait for and one to fight in (+0xd8, +0xdc, +0xd4, +0xd0), the troopers' indices (+0xc0..+0xcc) |

```c
/* a dropship with three troopers, all hunting; a robot with the bomb launcher */
uint32_t ship = api->base_spawn(1356, landing, yaw);                 /* level.txt: spawn 1356 2, spawn 638 8 */
if (ship) { api->base_option(ship, RAC1_BASE_TROOPS, 3); api->base_hunt(api->base_moby(ship), 1); }
uint32_t bot = api->base_spawn(541, where, yaw);                     /* level.txt: spawn 541 6 */
if (bot) { api->base_option(bot, RAC1_BASE_WEAPON, 0); api->base_hunt(api->base_moby(bot), 1); }
```

Known: a dropship that stays to fight can be hit by its own troopers' shots too (it falls after a while even untouched);
the troopers fly straight at their point (a wall in the way slid along or flown over, never through; one they cannot get
past for 3 s: they stay where they are until Ratchet moves on); the robots walk straight (a wall stops them), as 1445.
A dropship's troopers are 638's room: `base_free(638)` counts them; `base_handle` gives their handles.

## Hits and damage

The game keeps a ring of **hit records** (64 of 0x40 bytes): an attack writes one for the moby it reaches (its
attacker, its kinds, its strength, where, the push), and the moby's class reads its own in its update. The SDK uses
the same records, so your objects and the game's understand each other:

- **Ratchet's attacks on your objects**: before an object's `update`, if its moby has a record with one of the
  player's kinds (`RAC1_HIT_PLAYER`: his weapons, the wrench, explosions), its class's `hit` gets it (`rac1_hit`) and
  it is consumed. What a weapon's `strength` and `kinds` are depends on the weapon (the wrench's and the blaster's are
  not the same): treat any hit as a hit, or tell them apart by `kinds` if you need to.
- **Your objects hurting Ratchet**: `hero_damage(amount, from)`. The game's hero code decides (he blinks after a hit
  and cannot be hurt again at once).
- **Your objects hurting the game's objects**: `hit_send(moby, kinds, strength, from)` with the kinds the target's
  class reads (a crate breaks with `RAC1_HIT_PROP`). `hit_send` on your own object's moby reaches its `hit` callback
  (the arena's tests do that to stand in for Ratchet's wrench).
- **Any moby**: `hit_take(moby, kinds, out)` reads (and consumes) a record yourself.

## Sounds

The level's own sounds (level.txt's `sound` lines) are one sound bank the game's sound driver loads at the level's
first frame and unloads when it is left, played through **the game's own sound slots**: they get the same distance
falloff (your `range`), stereo pan, Doppler pitch, walls muffling them, reverb and 5.1 / 7.1 placement as the game's
world sounds. So:

- `sfx_play` returns -1 when the game would not start it: too far to be heard (past its range's `far` from the
  camera), or all 26 slots busy. A sound on a moby follows it while it plays.
- A **looping** sound plays until `sfx_stop`, or until the game lets it go when it is too far to be heard (as it
  does its own). To keep one on an object, check `sfx_active(slot, sound)` now and then and play it again (the
  arena's electrified zones' buzz does).
- Stop the looping sounds your objects started in their class's `remove`.

## Structs

```c
typedef struct rac1_class_def {     /* (ABI 2) you fill it: class_define */
    uint32_t size;                  /* sizeof(rac1_class_def) */
    const char* name;               /* level.txt's class name (copied) */
    uint32_t state_size;            /* bytes of state per object, zeroed at its spawn (0: none) */
    void* user;                     /* given back to its callbacks */
    void (*spawn)(void* user, uint32_t obj, const rac1_spawn* spawn);
    void (*update)(void* user, uint32_t obj);
    void (*hit)(void* user, uint32_t obj, const rac1_hit* hit);
    void (*remove)(void* user, uint32_t obj);
} rac1_class_def;

typedef struct rac1_spawn {         /* (ABI 2) the game gives it: spawn */
    uint32_t size;
    float pos[3];                   /* where */
    float yaw;                      /* turned, radians about z */
    const char* params;             /* a placed object's key=value words ("" otherwise) */
    int32_t placed;                 /* 1: level.txt's object line; 0: object_spawn */
    int32_t index;                  /* (placed) its line's index among the object lines; -1 */
} rac1_spawn;

typedef struct rac1_hit {           /* (ABI 2) the hit callback, hit_take */
    uint32_t size;
    uint32_t from;                  /* the attacker's moby (0: none known) */
    uint32_t kinds;                 /* RAC1_HIT_* bits */
    float strength;                 /* the game's damage value */
    float point[3];                 /* where (0 0 0 when the attack does not say) */
    float dir[3];                   /* its push (may be 0 0 0) */
} rac1_hit;

typedef struct rac1_ray_hit {       /* (ABI 2) collide_ray */
    uint32_t size;                  /* set it: sizeof(rac1_ray_hit) */
    float point[3];
    float normal[3];                /* unit */
    uint32_t moby;                  /* 0: the level's collision */
    uint32_t object;                /* 0: not a level object */
} rac1_ray_hit;
```

`rac1_level_info` (ABI 1): `level`, `slot`, `level_id`, `mine`, `objects` ([Callbacks](#callbacks-rac1_mod)).

## Limits

| What | Limit |
|---|---|
| Base level objects (`spawn` lines) | as the base level places objects: the placed ones and the pools' together at most as many as it places |
| Level objects at once | 256, and the game's moby pool (the base level's: the objects share it with the game's own mobys) |
| Mobys alive at once (any level) | the moby array: in a session the composer's `room for N spawned objects` (478 on Kalebo III's base) plus the level's placed objects; the game's shots, bolts, sparks and the plugin's enemies all share it. A spawn past it returns 0 and the log says `[mobys] the moby array is full (N slots): spawn of class C refused` (the first and every 256th). Measured on the arena's mix (Kalebo III's robots with Gemlik's, Gaspar's, Pokitaru's and Drek's fleet's classes imported): about 300 enemies alive at once with the game's other mobys, 70 refused spawns a second above that, no corruption |
| Mobys drawn in a frame | the frame's packet buffer (two of 1.4 to 1.7 MB, the base level's size: 0x170000 on Kalebo III's): about 100 enemy-sized mobys (about 12 KB of packets each). The moby draw loop stops at its limit, so the last mobys in the list are not drawn (they stay alive and fight); the log says `[render] the frame's packet buffer is full`. The drop shadows (a shadow less) and the particles (a particle less) stop before the buffer's end: the original wrote past it (a crash with 110 enemies at once) |
| Imported classes | 224 in the class table (the base level's and the session's); `the class table is full (224)` when an import finds none |
| Paths of imported enemies' profiles | the path registry of their level (a Blarg trooper's 4 each): `no room for its paths in level N's registry: its defaults not written` when it is full; the object still spawns |
| Classes a level | as many as the host meshes allow; 64 behaviours (`class_define`) a plugin |
| A class's model | as `meshes.obj`'s meshes: 16 materials, 64 vertex colours, textures to 256 x 256 |
| Sounds a level | 64; 26 playing at once in all (the game's slots, its own sounds included) |
| A sound | 8000 .. 48000 Hz, mono (stereo is mixed down); the bank goes into the sound driver's memory (no fixed limit, keep it to a few MB) |
| Triggers | no fixed limit (tested once a frame each) |
| `ee_alloc` | 53 KB for all the plugins, for the whole run (54 KB up to ABI 3: the last KB holds the frame's lights, `light_add`) |
| Kalebo III's enemies' paths (ABI 5) | 4 KB of paths for the `spawn` lines' objects of classes 52, 541, 638, 1356 (about 40 objects), and the path table's free entries (176 less the level's) |
| Imported objects' level data (ABI 8) | a planet's paths: its own count, the rest of 176 for the paths spawns and binds add (given back when their object is gone); groups: 112 a planet; a bound path 64 points |
| The base level's objects' level data in a session (ABI 9) | the path table's free entries (176 less the level's), their points and the groups in the session heap (no 4 KB limit) |
| A session's bytes (`session_save`) | 16 KB a plugin |
| Rails (ABI 11) | 64 a section (main's, each section's), 2048 points a rail (the composer puts a point every 1.5 units) |
| Classes' collision meshes (ABI 11) | 255 vertices a class; 8 KB for a level's (taken from the mods' block at the first level with one: `ee_alloc` has 8 KB less from then on) |
| Moving platforms, hazards (ABI 11) | 16 objects following a path at once (their blocks, 1.5 KB of the mods' block from the first `object_follow_path`); 64 hazards |
| Jetpack troopers' flight (ABI 5) | half a unit over the floor under them; a wall in their way flown over up to 14 units over the floor; a sudden drop (a ledge) followed down at 0.05 units a frame |
| Lights (`light_add`) | 31 a frame for all the plugins, within the point lights' 96 a pixel (the game's 8, the hand-placed and the per-class lights before them, the automatic emitters after) |
| HUD lines | 15 a frame (`hud_text`, `hud_text_ex` together), 255 characters each; `hud_text_ex`'s scale at most 8 |
| A save's bytes | about 64 KB a plugin |

## The game's memory

> **Planned for 1.0: offsets give way to a typed API.** Begun on `native/1.0`: ABI 20's [typed reads and writes](#typed-reads-and-writes-abi-20)
> name what plugins read by offset; use them where they exist. Version 1.0 makes the game fully native ([#145](https://github.com/RAC-Native/rac1-native-game/issues/145)):
> no emulated PS2 memory, so no `api->ram`, no game addresses and no moby offsets. A typed API on moby handles (class,
> state, position, rotation, pvars, ...) replaces them, as a new ABI. Mods that read or write the game's memory by
> address or offset (`rac1_lw` / `rac1_lh` / `rac1_lb` / `rac1_lwf`, `sw` / `sh` / `sb` / `swf`, `ov`, `ee_alloc`, the
> tables below) will very likely break with 1.0 and need updating: a compatibility layer for the most common offsets may
> soften the move, but don't count on it. The 0.x releases are unchanged. To keep a mod easy to
> move: use the services (`mobys_near`, `object_*`, `hero_*`, `hit_send`, ...) wherever one exists, and keep your
> offset reads in a few helpers of your own instead of spread through the code.

A moby is 0x100 bytes of the game's memory: +0x10 its position (x y z), +0x20 its state (negative: gone), +0x24 its
class data, +0x2c its scale, +0x34 its flags, +0x40 its rotation (Euler angles x y z), +0x74 its update function,
+0x78 its pvars (its class's own values), +0xa4 its hit record's index, +0xa6 its class, +0xb2 its uid, +0xc0..+0xe0
its rotation's rows (made from +0x40 by `moby_moved`). Some of the game's addresses (Veldin's, NTSC-U; on a level
mod's level the code is Veldin's, so they hold there):

| Address | What |
|---|---|
| `0x0015ed84` | the current level (a level mod's level: its base level, 0) |
| `0x0015ed98` | bolts |
| `0x001415f8` | Ratchet's health |
| `0x0013c940` | pad 1 (+0x1b0 held, +0x1c4 pressed) |
| `ov(0x0015ffd8)` | the first moby (Ratchet) |
| `ov(0x00166dc0)` | the camera's position |
