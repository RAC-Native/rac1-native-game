# The Wii U port on native/1.0 and the shared engine

Branch `wiiu/engine` (rac1-native-game), from `native/1.0` 39677a71, with `port/wiiu` 58ad18c merged into it (9af29c76).
Engine: `rac-engine` branch `wiiu/platform` (engine-1.0 b6fe48b plus the CafeOS backend, e57fb31), pinned as the submodule.
The Wii U is never realigned to `main`: it follows `native/1.0` and the engine.

## Where it stands (2026-12-10)

Commits so far: merge 9af29c76, build be262637, this plan, then the native-state and thread_local guards.

- The console build compiles and links: `build-wiiu/rac1_wiiu.rpx` (16.6 MB; the ELF 503 MB with debug info).
- Nothing has run on the console yet. The first run is the next step that needs it (Veldin and Novalis with
  `ports/wiiu/tools/bench.sh`, compared with STATO_LAVORI.md's last numbers: Veldin 29.3 ms, Novalis 42.9 ms).
- The PC objects of the engine files touched for the Wii U are byte-identical (stripped, -O2). The game's changes are
  `ee_ref<T>` in place of raw sub-word pointer reads, the same access on a little-endian host.

### Build

```
/opt/devkitpro/portlibs/wiiu/bin/powerpc-eabi-cmake -S ports/wiiu/game -B build-wiiu -G Ninja \
  -DRAC1_PC_BUILD=<a PC build of native/1.0, for generated_vk and the font atlas> \
  -DRAC1_GENERATED_SRC=<tools/codegen/generate_all.py --out DIR> \
  -DRAC_ENGINE_DIR=<rac-engine checkout on wiiu/platform; default: the submodule> \
  -DRAC1_WIIU_GLSLC=<CafeGLSL glslcompiler> -DRAC1_WIIU_MODS=<bundled mods>
nice cmake --build build-wiiu -j 4
```

`generate_all.py --out` keeps the generated units out of the tree; `generated_sources.cmake` there lists them.

## What moved where

| port/wiiu had | now |
| --- | --- |
| `ports/wiiu/game/platform_wiiu.cpp` (SD access, packs, memory) | engine `src/rac/platform/platform_wiiu.cpp` (the CafeOS backend) |
| `src/platform/coroutine_ppc.S`, PPC32 `ctx_switch.h` | engine `src/rac/platform/` (`rac_ctx_*`) |
| Wii U parts of `job_pool`, `host_profiler`, `rumble`, `guard` | the engine modules, under `__WIIU__` |
| edits to `ovl_1e_1f.cpp` (collision) | `src/game/collision/` (native moved the code there): `RAC1_COLL_QOP` inlines the quad ops, `mesh_cache` per core |
| the GX2 renderer, audio, input, launcher | `ports/wiiu/game` as they were |

New platform calls, real on the Wii U and no-ops elsewhere: `keep_in_memory`, `read_kept`, `close_file`, `read_packed`,
`memory_left`.

## The work ahead

### 1. First run on the console (needs the Wii U on)
Boot to Veldin, then Novalis; compare frame times with port/wiiu. Expected first problems:
- **Native state views** (done, 2026-12-10). native/1.0 can keep hero, camera, sound and inventory state in native
  storages (`RAC1_HERO=native` and the like; default `ee`). Their raw byte views are not audited for big endian (25 sites
  cast an EE address to a byte pointer: `hero_state.cpp`, `cameras_state.cpp`, `sound_state.cpp`, `inventory_state.cpp`
  `image()`, ...), so on the Wii U `env_native()` answers false and the `ee` mode is the only one. To lift it: audit those
  sites, then drop the guard one storage at a time.
- **thread_local** (done, 2026-12-10). elf2rpl takes no TLS, so the build defines `thread_local` away. The per-thread
  values native added (`collision_scene.cpp` t_tree / t_mesh, `level_grids.cpp` t_zone / t_cam, `bridge/guard.cpp` t_spr)
  are `PerThread<T, 8>` on the Wii U, as `mesh_cache` is. `PerThread` never frees an entry: a thread started per level
  that reaches them would use one up each time (it aborts at the ninth). The worker threads are long-lived today; check
  this again if a loader thread is added (section 4). `per_thread.h` now lives in `rac::platform` (with the
  `rac1::platform` alias), the namespace the engine's platform module uses.

- **Byte order of native's new readers** (done, 2026-12-10). On the Wii U, EE memory holds native 32-bit words: a byte
  sits at `a ^ 3`, a halfword at `a ^ 2`. native/1.0 added readers that walk the raw RAM as PS2 bytes. Four of them run
  in the default setup, and each now reads through the EE accessors or `ee_copy_out` on a big-endian host:
  - `collision_scene.cpp`: `rd16` and `rd32`, plus the mesh's triangle count byte. Without this, every collision tree
    and mesh would parse wrong.
  - `level_grids.cpp`: `rd16` and `rd32`, plus the zone masks' doublewords in `ld_grids_mask_copy` and `_or`, whose two
    words would swap.
  - `level_registry.cpp`: the gameplay file and the grids' bytes, now copied out in PS2 order before parsing.
  - `enhance/graphics.cpp`: the in-game menu's strings, written with `ee_copy_in`.

  What stays raw is safe. Whole-word `memcpy` (the camera blocks, the emitters' words) and hashes compared against the
  same layout behave the same on both hosts. The remaining byte views sit behind the native-state guard, or belong to
  the PC-only bridge guard.
- **Engine thread-locals.** `rac::profiler` already uses OS-thread flags on the Wii U. `rac::verify`'s guard is
  `RAC1_BRIDGE_GUARD`-only (off by default). Its `t_scope` count races between threads but is read only while the guard
  is on, so the guard is not to be used on the console.
- **The PC identity check.** Every unit this branch changed after the merge (9af29c76) was compiled on the PC (x86-64,
  the native-merge build's flags), 117 units, and their stripped objects compared. 112 are byte-identical. One differs
  only in a local symbol's number (`CSWTCH`). Four (`veldin_particles_1`, `veldin_particles_2`, `umbris_snagglebeast`,
  `camera_follow`) differ in layout only: functions emitted in another order, one operand order swapped. That is GCC
  laying out the same code differently after the `ee_ref` sweep, not a change in what the code does. The merge itself
  brought port/wiiu's edits to shared code, which this check does not cover. A PC build from this branch needs a
  regeneration first (`./setup.sh`). The codegen fingerprint covers `src/game/*.h`, and `hero.h`, `cameras.h` and
  `ovl_common.h` changed.
- **Speed, later.** `PerThread::get()` scans up to eight entries on each mention of `t_tree` / `t_mesh` / `t_zone`. If a
  profile shows it, take one reference per function.

### 2. Memory
- **The level's floor** (done, 2026-12-10, untested on the console). Once a level is laid out (`level_load.cpp`, after the
  registry), the Wii U logs `[wiiu-mem] level N laid out: X MB left`. Below `RAC1_WIIU_MEM_FLOOR_MB` (default 96) it drops
  the files kept in memory (`keep_in_memory(g, {})` for the four groups), which are read from the card again on demand.
  The default is a guess. The first console run's figures per level set it, and the preload's own reserve (192 MB in
  `platform_wiiu.cpp`) should follow the same figures.
- About 490 MB of MEM2 is free on Kerwan, and wut's sbrk never refuses: an over-commit shows as a crash, not a failure.
  Use `memory_left()` (already logged per section) to give each level a budget, and fail early with a message.
- The level's section heap (native's stage 5–7) replaces the port's ad hoc buffers: check each one is freed at level
  exit, so a long session does not fragment MEM2.
- Once the emulated EE memory leaves native/1.0 (the a5-ee-memory chain), the 32 MB EE image and its byte swizzling go with
  it. That is the largest Wii U win, and why this port waits for that chain instead of optimizing the swizzle.

### 3. Saves
The saves go where the PC puts them, under `data/` in the game's folder on the SD card (`fs:/vol/external01/rac1-native`):
the card form by default, `save<N>.r1s` per slot with `RAC1_SAVE_FORMAT=r1s` (native/1.0's stage 6).
- `write_file_replace` already removes before renaming there (FAT has no atomic replace). Stage 6's `.bak` keeps the
  previous save if the console loses power between the two steps, so the r1s form is the safer one on the console.
- `/vol/save` (the system's save storage): open question. Aroma's RPX loader redirects a homebrew `.wuhb`'s `/vol/save`
  to a folder on the SD card (Aroma beta-23 notes: `RL_GetPathOfSaveRedirection`), so a `.wuhb` build could use the
  standard save path and still keep the files on the card. To check on the console which path the launched build gets
  and whether the system's data management lists it. Until then the saves stay in `data/`, which also keeps them easy
  to copy to and from the PC.
- **Opt-in system saves** (done, 2026-12-10, untested on the console). `RAC1_WIIU_SAVES=vol` (in `run.cfg`) calls
  `SAVEInit` / `SAVEInitSaveDir` for the current account and points `RAC1_SAVES_DIR` at `fs:/vol/save/<persistent id>`. If
  any step fails, the saves stay in `data/saves`. Still open: whether the `fs:` devoptab reaches `/vol/save` in a
  homebrew launch, and a `SAVEFlushQuota` after each write if the system storage is used.
- To do: make r1s the default on the console once a console run has saved and loaded both forms.

### 4. Loading from the SD card
The SD driver serves one request at a time and slows sharply on many small reads. port/wiiu worked around it with up to
four handles per file, 512 KB pieces, `hdr.pack` kept in memory and `files.pack` read whole per folder. Next:
- **Not started, on purpose: the loader thread.** Today the game thread reads the level in 512 KB pieces under the card
  lock, between the sound's stream reads. A loader thread that reads ahead is only worth its risk with the first console
  run's load timings (how much of a level start is the card, how much is parsing). Without them it would change load
  behaviour blind. The design once those figures are in:
- move the level's reads onto one loader thread that reads big sequential pieces ahead of use (the sound stream is the
  only other reader), instead of reads from the game thread;
- order `files.pack` by first use (a log of the reads of one level start gives the order), so a level loads in one pass;
- keep compressed assets compressed on the card and inflate in memory (the card, not the CPU, is the limit).

### 5. Engine side (asked through the coordinator)
- fold `wiiu/platform` into engine-1.0 once the console run confirms it;
- a big-endian layout knob for the a5-ee-memory chain, so the native storages need no Wii U special case.

## Moving to the A5 chain (trial done 2026-12-10, local)

rac-engine's A5 chain moves the PS2 runtime (`runtime/{kernel,ee,vu,iop,sif}`) into `rac::ps2`, and
`RAC_KNOB_EE_WORDS_BE` (a5-forms 90e7ffe) carries port/wiiu's byte-order layer there. The trial:

- **Engine:** `wiiu/platform-a5` = integ/a5-modding a2c3f2f + `wiiu/platform` (the CafeOS backend, merged clean) +
  82d710b. That commit adds the PS2 runtime parts the knob did not bring: the PowerPC FPSCR rounding mode in
  `ps2_fpu.h` (with `host_fpu_modes` and `NearestScope`; the raw forms stay off there, as in port/wiiu), the
  generic-vector SSE2 shim in `vu_simd_shim.h` and its use in `vu_native_fast.h`, and the GIF tag's word order in
  `vu_xgkick.cpp` under the knob.
- **Game:** `wiiu/engine-a5` (local, not pushed) = `wiiu/engine` merged with RAC1's `wip-engine` (b7d53777: A5, rac::content).
  - The runtime files take the engine's forwarders, so the Wii U's own copies in `runtime/` are gone.
  - The forwarder `runtime/kernel/ee_memory.h` maps the port's names (`RAC1_EE_WORDS_BE`, `RAC1_EE_WORDS_ONLY`) onto the
    engine's and declares `Vec4` words-only.
  - The Wii U CMake list takes the PS2 description (the groups, the knobs, `RAC_KNOB_EE_WORDS_BE 1`, the accessors out of
    line) and links `rac::ps2` and `rac::content`.
  - `mrp_world_renderer.cpp`'s Wii U path reads the camera from the native view (stage 6 C2f made `SceneAddrs::camera`
    an array).
- **Result:** `build-wiiu-a5/rac1_wiiu.rpx` links (16.6 MB). On the PC, a unit that includes the forwarder and nothing
  else of the port (`ovl/camera.cpp`) compiles to the same object as `wip-engine`'s.
- **Not pushed:** `wip-engine` itself is local only. When RAC1 publishes its A5 branch, `wiiu/engine-a5` follows it.
  Then the game's code can switch to the engine's names (`RAC_PS2_EE_WORDS_BE`, `RAC_PS2_EE_WORDS_ONLY`) and drop the
  aliases.
- **The first console run** should be made on this build if RAC1's A5 branch is the one going forward, since it is the
  one that will stay.

## First console run (2026-12-10, A5 build)

Runs with `ports/wiiu/tools/bench.sh` (explore input, 600 / 900 frames); logs in `rac1-scratch/wiiu-engine/bench`.

| | Veldin | Novalis |
|---|---|---|
| crash / hang | none | none |
| hero and camera at frames 60-900 | same as the m081 runs | same as `sweep/n2_lv1` |
| host frame | 21.5 ms | 30.1 ms |
| GPU busy | 21.6 ms | 27.1 ms |
| memory left after the layout | 526 MB | 511 MB |
| mobys' pack from the SD | 10.7 MB in 0.61 s | 17.9 MB in 1.01 s |
| world: asset / textures | 1.37 / 0.28 s | 2.69 / 0.45 s |

- **Fixed:** the native registry took 1.15 s a level, because on a big-endian host it copied all of EE memory above the
  gameplay file into PS2 byte order. Now `gameplay_load` passes it the unpacked file's size (`wad_decompress`'s result).
  Novalis: 1148 ms becomes 27 ms, with the same positions. The PC objects are unchanged.
- **The SD:** about 17.5 MB/s for the packs. The world asset, about 2.7 s on Novalis, is the next load cost to
  split into reading and parsing before deciding on the loader thread.
- The watchdog lines in the logs are its periodic samples (`RAC1_WIIU_WATCHDOG=10`), not hangs.


## The world's load and the loader thread (2026-12-10, console)

`RAC1_LOAD_PROF=1` now splits Novalis's world asset (14.7 MB):

| step | before | now |
|---|---|---|
| read from the SD | 1705 ms (a byte at a time, `istreambuf_iterator`) | 832 ms (`fread`, 512 KB pieces: the SD's ~17.5 MB/s) |
| parse | 278 ms | 278 ms |
| VU1 images (`derive_images`) | 667 ms | 667 ms |
| textures | 442 ms | 442 ms |

**The loader thread:** PC's `level_prefetch` already reads the next level's world on a worker from the level exit's start. On
the Wii U it now does the world part on a `PinnedThread` pinned to core 0, at priority 28, below the game thread (25) and the
streams' I/O thread (24), with a 1 MB stack. The disc's files stay with the game's own reads: they are smaller, and the SD serves
one reader best. Going from Veldin to Novalis (`RAC1_GOTO=1@120`), the prefetch takes 2.1 s during the cards and movies. At the
level's first frame the world asset then takes 0 ms instead of 1781 and the textures 42 ms instead of 442. The positions are the
same. `RAC1_WIIU_PREFETCH=0` turns it off. Still on the main thread at the first frame: index 148 ms and templates 238 ms.

**Next, offline:**
- the VU1 images are deterministic: they could be made at setup and stored in the asset, or spread over cores;
- the index and the templates (~0.4 s) could also move to the prefetch, if they read nothing of the game's state;
- Novalis's frame (30-49 ms) is CPU-bound, not GPU-bound. The GPU's ties/shrubs passes wait on the CP: a gap of 21 ms plus 8 ms,
  against 8.9 ms of "world's worker join" and 10.7 ms of "chain join". The world's preparation worker on core 0 is the next hot
  spot.

## The next console session's tests

Each one is `ports/wiiu/tools/bench.sh <tag> ...` with `BUILD=$PWD/build-wiiu-a5 BENCH_DIR=../rac1-scratch/wiiu-engine/bench`,
about 1 to 2 minutes each:

1. `RAC1_LEVEL=0 RAC1_GOTO=1@120 RAC1_FRAMES=1200 RAC1_LOAD_PROF=1`: the prefetch, against `RAC1_WIIU_PREFETCH=0`.
2. Several level changes in a row (`RAC1_GOTO=1@120,2@900,3@1700`): memory after each (`[wiiu-mem]`, the default heap's line)
   and the kept worlds.
3. A real level exit with a loading-screen flight (not a story movie): the prefetch must still end before the first frame.
4. Saves: `RAC1_WIIU_SAVES=vol`, save and load from the menu (needs Daino's pad), then the file under `/vol/save`.
5. Novalis's frame with the worker's split (`RAC1_WIIU_TIMING=1`) after the next round of CPU work.
6. Daino's own run from the launcher (`rac1-native`), with `rac1-native-prev` as the fallback.

## Novalis's chain reader: the VU1 ports' lookup ring (2026-12-10, console)

The Wii U defines `thread_local` away, so a bare one inside a function becomes a local of each call (the CMake list warns about
this). `vu1.cpp`'s `port_matches` had one, so its ring of seen images was always empty. PERFORMANCE.md's "images compared 0"
(2026-10-31, 2026-11-09) was this bug, not patched immediates. The ring is now a `PerThread` on the Wii U. Novalis, 900 frames:

| | before | now |
|---|---|---|
| bytes hashed a cycle | 419 KB | 0 (53 images compared) |
| the reader's VU1 programs | 10.6 ms | ~4 ms (0xe 3.7, 0xc 1.0, 0x0 0.8) |
| chain join (main thread) | 9.9 ms | 6.5 ms |
| host frame | 30.1 ms | 28.7 ms |

The other bare ones are off the Wii U's hot path: `mrp_fx.cpp`'s `build_vu7` and `tex_average` (the PC's program-7 path),
`mrp_world_scene.cpp`'s CPU tfrag fallback and scene compare, `mrp_world_check.cpp` (testing), `palette_blend.cpp` (arrays, no
cost) and the engine's `ee_exec_alu_interp` (not called by RAC1). They are slow on the Wii U, not wrong.

Next on the reader: program 0xe (~3.7 ms, 34 runs): proposal (a) of 2026-10-31, the kept batches' ADC flags computed on the host.

The next console session adds: 7. the same Novalis run (`RAC1_LEVEL=1 RAC1_FRAMES=900`) on Kerwan and Kalebo, against
PERFORMANCE.md's numbers.

## Program 7's kept batches without the whole program (2026-12-10, built, not run yet: `RAC1_WIIU_VU7_HOST`, default 0)

Proposal (a) of 2026-10-31, reworked so that the GS state stays the program's own. For a batch the reader keeps (the MRP draws it from
its input), the reader needs from program 7 only the strip's ADC flags and the GS state its kicks leave. Read off the port
(`shadows_vu1_body.inc`):
- 0xe disables vertex k > 0 when FCAND 0x02fbef finds a side bit in the CLIP of vertex k, k - 1 or k - 2. Each CLIP is of the vertex's
  clip-space position: xform with vf22..vf25, the same lane rules. Vertex 0 is never disabled. ADC is bit 15 of w x 16, and only
  0xe's +2048 can set it while the fog's clamp vf7 stays within [0, 2048).
- 0xc never disables a vertex, under the same fog condition.

`RAC1_WIIU_VU7_HOST=1`:
- the flags are made on the host, with 0xe's clip pass alone (no screen transform, no divisions, no clipper);
- the program then runs on the batch's last vertices alone: 0xe three, 0xc four or five, the parity of the whole batch's count
  (0xc's loop counts n - 3 down to zero, two vertices a turn: on three it ran 65,536 turns over the whole data memory, found on the
  PC on 2026-12-21, before any console run). Their tag goes over the XYZ of the vertex before them, which is put back afterwards, and the clip flags are set to what the whole run would have there. So the strip's last kick, the GS registers and the
  clip flags it leaves are the whole run's.
- One difference remains: the data memory past the batch keeps the input there instead of the program's output. A later batch's
  CLIP of its one-past vertex reads it, which only changes that batch's kicked[1], a flag no drawing reads (2026-10-31).
- The batch's first two flags are the host's, not the program's: they start the strip and close no triangle, and the effects read
  only a triangle's third (mrp_fx.cpp, kicked[T[2]]). With RAC1_MRP_CHAIN_HASH the readings' hashes then differ from =0 by those
  flags alone: Novalis, 700 frames, 435 of 695 readings, their primitives and GS state the same (2026-12-22).

`=2` makes the flags on the host, runs the whole program as before, and compares the two. Every 2,000 batches it prints a
`[vu7-host]` line: batches, taken, of another size, kicked[1] apart, differing at k >= 2. Under `__WIIU__` only: the PC objects of
`shadows_vu1.cpp` and `mrp_chain.cpp` are identical.

The next console session adds:
8. Novalis, `RAC1_LEVEL=1 RAC1_FRAMES=900 RAC1_WIIU_VU7_HOST=2`: expect 0 differing and 0 of another size.
9. Then `=1` against `=0`: the `[core0]` line's 0xe / 0xc ms, the chain join, the frame. Then a look at Novalis's water and
   Rilgar's sea. If both hold, make 1 the default.

