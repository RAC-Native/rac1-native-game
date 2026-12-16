# rac1's state for rollback: an incremental save on the EE memory journal (design, 2026-12-10)

Status: **a design; its first part is built for testing** (the probe's numbers are in, section 4.1; the frame layer and
the verify mode of section 2 are in, behind `RAC1_ROLLBACK_PROBE=<depth>,journal|verify`, section 7). It is for online play's rollback (rac-engine `docs/online.md` 9.16, phase N6). It says
how rac1 implements the engine's `RollbackGame` interface:

- `save`: the whole simulation state, kept for a few frames;
- `load`: back to one of them, exactly;
- `step`: one game frame from every player's input record;
- `hash`: RAC1_RAMHASH's.

`save` and `load` must cost a small part of a frame. A rollback of 8 frames does one `load` and then 8 `step`s and 8 `save`s
within one 16.7 ms frame. The numbers that size it come from `RAC1_ROLLBACK_PROBE`
(`src/_devtools/dev_rollback_probe.h`). Section 6 lists what the probe must confirm; section 4.1 has its first run.

## 1. What the state is

`dev_snap_test` and the probe take EE RAM (the game's 32 MB) and the scratchpad (16 KB). Rollback needs everything the next
frame reads:

| Part | Where | Size | How it is saved |
|---|---|---|---|
| EE RAM, the game's 32 MB | `g_ram_block` | 32 MB, a few hundred pages change a frame (the probe measures how many) | the pages written since the last save (section 2) |
| the scratchpad | `g_scratchpad_buffer` | 16 KB | whole, every save (a 16 KB copy is cheap) |
| the host modules' copies of game state | `collision_state.h`, `sound_state.h`, `inventory_state.h`, `hero_state.h`, `cameras_state.h` (each only in its `native` mode) | small | each module gets a save and a load of its own (section 3) |
| the modelled hardware the game reads | the EE timers, the VSync count, the IOP / SIF requests in flight, the SPU's voice state the game polls | small | the same registry as the host modules (section 3) |
| host-only RAM above 32 MB | the renderer's shadow packets (`ee_journal_unsaved`) | | not state: never saved |

Rendering, sound output, rumble and the window are presentation (section 5), so they are not saved.

## 2. Finding the changed pages: the journal, with a layer per frame

Comparing every page with a shadow copy costs about as much as copying all 32 MB: 3 to 5 ms in the cloud container (the
probe measures it on real machines). So the changed pages must be **marked as they are written**. rac1 already does this
in its EE memory journal (`runtime/kernel/ee_memory.h`):

- From `ee_journal_begin`, the first access through `ee_ram_ptr` to each 4 KB page (and the page after it) saves that page.
- The inline fast path stays fast for a page already saved: a one-byte check in `g_jseen`.
- `ee_journal_restore` puts the saved pages back; `ee_journal_commit` keeps the writes and reports them.

That is already an undo log for one stretch of code. The design makes a frame one such stretch:

1. **A frame layer.** `g_jseen` gets a bit per layer:
   - bit 0: the frame layer (the rollback save);
   - bit 1: the shadow layer (the renderer's journals: `mrp_lod`, `world_cull_fast`, `render_view`, which run inside a game
     frame on the game thread today).

   The inline check `(g_jseen[p] & g_jseen[p + 1]) != 0` becomes `((g_jseen[p] & g_jseen[p + 1]) & g_jmask) == g_jmask`,
   where `g_jmask` holds the layers that are on. A shadow journal begun inside a frame saves and restores its own pages, as
   today. The frame layer keeps the page as it was at the frame's start: the first touch saves it to the frame's undo
   record, whichever layer saw it first.
2. **The save is the frame's end.** The frame's undo record (the pages as they were before the frame) goes into a ring of the
   last `max_prediction + 1` frames. The frame layer's bits clear, and the next frame starts a new record. No copy is needed
   at the end of the frame: the pages were copied at their first touch.
3. **The load** writes the undo records back, newest first, down to the frame wanted. The probe's `load_back_and_forward`
   does exactly this. The frames after it are then gone: the resimulation writes new ones.
4. **Reads mark pages too.** `ee_ram_ptr` cannot tell a read from a write. Pages only read get saved as well. That costs a
   4 KB copy each but no correctness, and `ee_read` (`ee_ram_ptr_read`) does not mark. The probe's "pages changed" is the
   lower bound and the journal's count the upper; if the gap is large, the hot read paths move to `ee_read`.
5. **Writes the journal cannot see.** These are host code that writes through a pointer taken before the journal begins
   (`ee_get_ram_base()`, 29 places today). Most only read:
   - the renderer's verification copies;
   - `level_grids`, `collision_scene`;
   - the bridge guard.

   Others write only while a level loads:
   - `session.cpp`, `leveldata.cpp`, `context.cpp` (custom levels and enhancements);
   - `level_registry`.

   A level load is a **barrier**: rollback history is dropped and starts again after it, and nobody predicts across a load.
   Two things remain:
   - **mods**: `mod_code.cpp`'s `g_api.ram` gives mods a raw pointer. The mod API gets a write call that marks (or mods'
     writes go through `ee_ram_ptr`), and a mod that keeps a raw pointer is "not rollback-safe" in its manifest.
   - **the probe as a check**: with `RAC1_ROLLBACK_PROBE=verify`, every frame compares the journal's pages with the
     probe's memcmp result and reports any page changed but not journaled, with its address. It is slow, but it finds a
     missed writer in one run.

**The other option, OS page protection.** The pages are made read-only after a save, and the first write faults and marks
the page:
- Linux and macOS: `mprotect` plus a signal handler;
- Windows: `VirtualProtect` plus a vectored handler, or `MEM_WRITE_WATCH` and `GetWriteWatch`.

It sees every writer, host pointers included. Its costs:
- a fault per page per frame (microseconds each);
- clashes with the bridge guard's and `EE_BT`'s handlers;
- system calls that write into EE RAM (`fread` straight into it) fail with `EFAULT` instead of faulting, so loads go
  through a buffer.

It stays the fallback if the probe shows the journal's frame layer costs too much: the inline path does one more AND per
access. It is not the first choice.

## 3. The host modules: a state registry

Each module that holds game state outside EE RAM registers three callbacks in a small registry (`runtime/kernel/sim_state.h`,
new):

- `flush`: write its copy into the EE image (it exists today for RAC1_RAMHASH);
- `save(buffer)`;
- `load(buffer)`.

A module's state is small next to a page, so it is copied whole at every save. The hash keeps hashing the EE image after
the flushes, as now, so goldens do not change. A module with no `load` makes rollback refuse to start and say which
module it is. That way a native module added later cannot desync silently.

**Built (2026-12-10), a simpler form**: `src/host/sim_state.h` lists the five modules with the two calls they already have,
`flush` (the host copy written to its EE words) and `import` (taken back from them). A save is then `sim_state::flush()`
followed by the journal's record of the frame, which saw the flush's writes; a load writes the pages back and calls
`sim_state::import()`, which also takes the level registry's records again from EE. The modules' state rides in EE memory,
so no separate buffers are needed while every module has a flush and an import. The debug menu's state snapshot and the
probe use the list. Not in it yet: the modelled hardware below.

The same registry carries the modelled hardware that the game's next frame reads: the timers, the VSync count, the
SIF / IOP requests in flight, and the SPU voice state polled by the sound code. Section 6 asks the probe's run to list
which of these change frame to frame.

## 4. The cost, the frame budget

With *d* the pages written per frame:
- a save costs the frame layer's copies at first touch (*d* × about 0.5 µs on a desktop), plus the scratchpad and the
  modules (under 0.1 ms);
- a load of *k* frames costs about *k* × *d* page copies;
- the 8-frame rollback costs that load plus 8 game frames' sim time. The sim time is the real limit, since rac1's update is
  several ms. The performance work (stage D, native functions) is what makes 8 resimulated frames fit; until then the
  prediction window is smaller (`max_prediction` 2 to 4) or play is lockstep.

### 4.1 The probe's first run (2026-12-10)

`RAC1_ROLLBACK_PROBE=8`, the probe's commit `7fdf5f1`, a RelWithDebInfo build on the user's PC, 2,400 game frames of
play. The machine was busy with another job, so the times are pessimistic; the page counts are exact. Averages per frame,
with the maximum in brackets, at each 600-frame report:

| Frame | Pages changed (of 8,196) | Find them (memcmp) | Save them | Load 8 back | Full copy |
|---|---|---|---|---|---|
| 600 | 121 (293) | 5,309 µs | 406 µs (109,668) | 734 µs (2,235) | 8,135 µs |
| 1,200 | 134 (308) | 5,795 µs | 355 µs | 817 µs | 7,231 µs |
| 1,800 | 143 (310) | 5,809 µs | 346 µs | 801 µs | 5,897 µs |
| 2,400 | 147 (310) | 5,466 µs | 314 µs | 786 µs | 5,878 µs |

Every load and every restore of the present matched its hash (0 bad).

What it settles:
- **d is small**: about 140 pages a frame (560 KB, under 2% of the state), at most about 310 (4%).
- **Finding by comparison is too slow**: about 5.5 ms, a third of a 16.7 ms frame, close to a full copy. The journal's
  marking (section 2) is needed, as expected: it makes the find free (the first write marks the page).
- **Copying is cheap**: a save of the changed pages is about 0.35 ms (about 2.5 µs a page on the busy machine) and a load
  of 8 frames about 0.8 ms (2.2 ms at worst). The save's maximum, 110 ms, is the probe's first frame, which copies the
  whole state once.
- **The state is complete for what the probe covered**: EE RAM, the scratchpad and the five modules flushed as for
  RAC1_RAMHASH. No load diverged in 2,400 frames.

So an 8-frame rollback's state work is about 0.8 ms of load plus 8 saves of about 0.35 ms: about 3.6 ms, before the
journal's marking removes the find. The limit stays the 8 resimulated frames' sim time (above).

**The frame layer's run (2026-12-10, `979ccc2`, a quiet machine)**: the reference headless run (`RAC1_FRAMES=3000`,
`RAC1_GOTO=1@100,3@800,5@1500,8@2200`, `RAC1_SIM_INPUT=forward`: four level loads), three times. RAC1_RAMHASH was
identical without the probe, with `8,journal` and with `8,verify` (196,702,208 bytes each). `ee_frame_journal_test`
passed. Journal mode: 66 to 116 pages saved a frame on average (9,073 at most, a level load), the cut 5 to 8 µs, loading 8
frames back 132 to 364 µs on average, no access from another thread, no bad load. Verify mode: no page missed before the
first level load; after the loads 318, then 621 and 933 misses in total (376 distinct pages), all RAM, in 64 KB runs such as
`0x0030e000 .. 0x0031e000` and `0x002e1000 .. 0x002f1000`, each missed for one to three frames; the journal saved many
pages that did not change (read through `ee_ram_ptr`). So the barrier must cover the frames of a level load, and the
probe now reports when, after a load, each miss happens (below).

**The barrier's run (2026-12-10, `7c6bb32`, verify mode)**: the same reference run; RAC1_RAMHASH identical with and
without the probe, no bad load, no bad restore, no RAM resize. Every miss is in **frame 0 after a level load** (318, 621
and 933 in total at the three reports, none at one frame or more after a load, none before the first load): scattered
pages of the base's data (`0x0016e000 .. 0x001e3000`, about 47 pages) and long runs of the level's (`0x001e6000 ..
0x0032f000`, 329 pages; at frame 1,200 `0x0020e000 .. 0x002f4000` and `0x002f5000 .. 0x0031e000`). So the load writes its
data through pointers the journal does not see, and only in the frame that loads. The barrier as built covers it: the
epoch changes in that frame, the history is dropped, and the oldest state a rollback can load is the end of the load frame,
which needs no record of that frame. Rule: **no rollback reaches into or across a load frame**; nothing more to journal.

Not answered yet (section 6): level loads and cutscenes reported apart (the run's frames were mixed), and the pages that
change without the journal seeing them (it needs the `verify` mode). A rerun on a quiet machine can refine the times.

## 5. Step without presenting

A resimulated frame must not present anything: no GS / VU1 output, no new sound, no rumble, no particles. rac1's headless
mode already runs frames without a window, but sound requests and particles are made during the frame. So `step` runs the
frame with a "resimulating" flag:
- sound and rumble requests are recorded, not played. After the rollback, only those that differ from what was played are
  played or stopped;
- the renderer skips the frame;
- particles are host-side presentation state (`mrp_particles`): they are not in the state and are not rewound, so they may
  drift visually for a frame after a correction (acceptable, like other games' rollback).

This is item 4 of rac-engine's online.md section 4 (sim and presentation separate), made concrete for rac1.

## 6. What the probe's run must answer

1. Pages written per frame in ordinary play, in a level load and in a cutscene. Of these, how many are only read (journal
   count versus memcmp count).
2. Whether any page changes without going through `ee_ram_ptr` (the `verify` mode above, once it exists).
3. The cost of finding versus copying, to confirm that marking is needed on the target machines too.
4. The cost of a load of 8 frames, against one game frame's update time (the probe gives the first; the `[pace]` lines give
   the second).

## 7. Steps, in order

1. The probe's numbers: done, section 4.1 (2026-12-10).
2. The frame layer in the journal and the `verify` mode, behind `RAC1_ROLLBACK_PROBE`. Every RAM hash must stay the same with
   it off and with it on. **Built** (2026-12-10, testing): `ee_frame_journal_start / cut / stop` in `runtime/kernel/ee_journal.h`,
   the probe's `journal` and `verify` modes, `tests/unit/ee_frame_journal_test.cpp`. Unlike item 1 of section 2 it needs no
   bit per layer, so the inline accessors are unchanged: the frame layer has its own page table, and while the renderer's
   journal is on too the inline check reads that journal's table, which is then also the AND of both (the slow path saves a
   page into both at its first access). Accesses from another thread than the game frames' are counted, not saved. The hash
   runs on the user's PC are pending.
3. The state registry with the five modules' save and load; the barrier at level loads. **Built** (2026-12-10, testing):
   `src/host/sim_state.h` (section 3); `sim_state::epoch()` counts level loads (`lvd::registry_loads()`) and RAM resizes,
   and the probe drops its history when it changes. Verify mode reports the misses by frames since the last load (0, 1, 2,
   3, 4 to 7, 8 and more) and as runs of pages, to size how long the barrier must hold. The PC run (section 4.1): every
   miss is in the load frame itself, so the barrier at the epoch change is enough.
4. `RollbackGame` for rac1 over them, on a branch that pins an engine with `rac::net` (the `net` branch). It is tested with
   two local instances in one process before any network: the second runs 8 frames behind with predicted input, and its
   rolled-back hashes must equal the first's.
5. The resimulating flag for sound, rumble and the renderer.
