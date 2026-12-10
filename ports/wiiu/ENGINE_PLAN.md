# The Wii U port on native/1.0 and the shared engine

Branch `wiiu/engine` (rac1-native-game), from `native/1.0` 39677a71, with `port/wiiu` 58ad18c merged into it (9af29c76).
Engine: `rac-engine` branch `wiiu/platform` (engine-1.0 b6fe48b plus the CafeOS backend, e57fb31), pinned as the submodule.
The Wii U is never realigned to `main`: it follows `native/1.0` and the engine.

## Where it stands (2026-12-10)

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
- **Native state views.** native/1.0 keeps hero, camera, sound and inventory state in native storages, chosen by env vars
  (default `ee`). On the Wii U only the `ee` mode is safe until the native storages' raw byte views are audited for big
  endian (25 sites cast an EE address to a byte pointer: `hero_state.cpp`, `cameras_state.cpp`, `sound_state.cpp`,
  `inventory_state.cpp` `image()`, ...). Plan: force `ee` on `__WIIU__` first, then audit and switch them one by one.
- **thread_local.** elf2rpl takes no TLS, so the build defines `thread_local` away. Native added four files with it
  (`collision/collide_segment.cpp`, `collision/collision_scene.cpp`, `level/level_grids.cpp`, `bridge/guard.cpp`). Any of
  them used from more than one thread must become `platform::PerThread<T>` (as `mesh_cache` already is).

### 2. Memory
- About 490 MB of MEM2 is free on Kerwan, and wut's sbrk never refuses: an over-commit shows as a crash, not a failure.
  Use `memory_left()` (already logged per section) to give each level a budget, and fail early with a message.
- The level's section heap (native's stage 5–7) replaces the port's ad hoc buffers: check each one is freed at level
  exit, so a long session does not fragment MEM2.
- Once the emulated EE memory leaves native/1.0 (the a5-ee-memory chain), the 32 MB EE image and its byte swizzling go with
  it. That is the largest Wii U win, and why this port waits for that chain instead of optimizing the swizzle.

### 3. Saves
native/1.0's stage 6 writes `save<N>.r1s` per slot with a `.bak` and two renames. On the Wii U:
- the saves dir must be the title's save storage (`/vol/save/<user>`, mounted with `SAVEInit`/`SAVEOpen`), not `data/` on
  the SD card, so the system's data management sees it;
- `write_file_replace` already removes before renaming there (FAT has no atomic replace): the `.bak` keeps the old save
  if the console loses power between the two steps;
- the save must be flushed (`SAVEFlushQuota`) after each write.

### 4. Loading from the SD card
The SD driver serves one request at a time and slows sharply on many small reads. port/wiiu worked around it with up to
four handles per file, 512 KB pieces, `hdr.pack` kept in memory and `files.pack` read whole per folder. Next:
- move the level's reads onto one loader thread that reads big sequential pieces ahead of use (the sound stream is the
  only other reader), instead of reads from the game thread;
- order `files.pack` by first use (a log of the reads of one level start gives the order), so a level loads in one pass;
- keep compressed assets compressed on the card and inflate in memory (the card, not the CPU, is the limit).

### 5. Engine side (asked through the coordinator)
- fold `wiiu/platform` into engine-1.0 once the console run confirms it;
- a big-endian layout knob for the a5-ee-memory chain, so the native storages need no Wii U special case.
