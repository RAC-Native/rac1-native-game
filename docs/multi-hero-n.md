# RAC1: three and four heroes (design)

> Since 2026-12-11 (multiplayer-menus.md 5, U3) the code named here lives in `src/game/net/`: `dev_multi_hero.*` is
> `players.*`, `dev_net_play.*` is `net_play.*`, namespace `rac1::mp`. Functions `dev_multi_hero_<x>` are `players_<x>`,
> `dev_multi_hero()` is `players_frame()`, `dev_net_game_frame` is `net_game_frame`. Older sections keep the old names.

Status: design, 2026-12-11. It follows [Two heroes](multi-hero.md), whose M0..M4 are done. The network build with two
heroes is rac1 6344325 + rac-engine d955e15: 0 desyncs over a planet change, each window on its own player, about 60
fps. This document says how the same machinery grows from one extra hero to up to three (four players). The aim is a
co-op session of 3-4 machines over the network, each with its own full screen, as Daino asked for online play ("more
players than the originals later", rac-engine docs/online.md).

## 1. What two heroes taught, and what carries over

Every rule that made two heroes work is per extra player. None of them assumes there is exactly one:

| Piece (two heroes) | Where | For N players |
|---|---|---|
| Player 2's context: the kList ranges (pad, hero block, inventories, bolts, cameras, effect table, animation layers' pool and keys) swapped around its hero and camera stages | `g.ctx[kCount]`, `swap_player2` | one context per extra player; the swap takes the player's index |
| Player 2's moby: a copy of moby 0 in a free slot, its pvars, its item mobys copied (`g.copies`) | `place_player2`, `g.moby` | one moby and one set of item copies per player; slots chosen avoiding every other player's |
| The drawing's lay: player 2's whole context laid at `host_layout::MULTIHERO_FX` (64 KB), its mobys' links pointed there | `fx_shadow_begin/end` | one 64 KB area per extra player; 0x02390000..0x02440000 is free (704 KB): players 3 and 4 at 0x02390000 and 0x023a0000 |
| The moby pass with the nearest living player's context (`g_moby_update_hook`) | `nearest_player` | nearest of N; the lazy swap goes from any player to any other through player 1 (P1 in place between, as now) |
| Soft deaths: a lost hero put back beside a living one | `deaths_check` | beside the nearest living player; all lost = the original's level restart |
| Scenes: extra heroes and their copies hidden in modes 2 and 6, put beside player 1 after | `park_begin`, `after_scene` | all extra players |
| The isolation of the drawing (seed, moby records, pvars, collision, particles' bit, leak cuts) | `isolate_save/restore` | unchanged: it is about the drawing, not the player |
| One drawing per machine (own view): the local player's cameras in for the drawing and the picture, the view block recomputed under player 1's camera, the picture's camera bytes put back (section 51) | `one_view`, `view_swap_one` | the local player's index instead of "player 2" |
| HUD per player, the player part (R1PP) at join, the card, the clock, the sound driver's reset | dev_net_play | per guest: each guest's part becomes its player's context |
| The sim hash's parts | `sim_parts` | a "pK:" part per player and range |

Player 1 stays the game's own hero, in the EE addresses, as in two-hero mode. The others are contexts swapped in for
their frame. This keeps single player byte-identical when the feature is off. It also keeps the change small: the
context machinery already exists, it only gets an index.

## 2. Costs

Two heroes cost about 0.8 ms per frame on Daino's PC (section 47: player 2's frame, the moby pass's swaps, the
isolation). Of that, player 2's own frame and the moby pass's context changes grow with each player; the isolation
does not. Expected: about 0.5 ms more per extra player, so about 1.8 ms for four players, inside the 16.6 ms frame.
The costs line (every 600 frames) gets one figure per player so this is measured, not guessed.

The moby pass's swap is the part to watch: with N players, a pass that alternates between targets could swap often.
The pass keeps one context in place and changes only when the next moby's nearest player differs (as now), and a
swap from player j to player k goes through player 1. If the counts show many changes, the pass can be sorted by
player (two passes over the list, the updates' order kept within each), but that changes the order of updates and
would need its own determinism check. It is not the first step.

## 3. Mobys and memory

- **Moby slots.** Each extra player takes one moby plus its item copies (a handful: the weapon, the wrench, Clank's
  pack). Levels keep about 256 free slots (the `[level] load` line of 7ba5bb1: 742 spawned, 256 free on Novalis), so
  three extra players take well under 10% of them.
- **The contexts.** About 30 KB each (the kList ranges, mostly the animation layers' keys), in host memory, not EE.
- **The lay areas.** 64 KB each in the host part of EE memory (above 0x02000000, never the game's): MULTIHERO_FX for
  player 2 as now, then 0x02390000 (player 3) and 0x023a0000 (player 4). host_layout.h gets the two constants.

## 4. Network

- **Slots.** Lockstep already carries one record per slot (`slot_count`). The driver "heroes" takes the slot count
  from the session's players: the host is player 1, each guest the next free player number in join order (rac-engine
  N0: PlayerId, "view v is player v's"). Up to 4.
- **Join.** The transfer is the same for each guest (pages, card, clock, sound table). A guest that joins a running
  game of three is placed at the next quiet frame of the host (mode 0, dialog idle), as now; the other guests receive
  the same join tick and place the new hero at the same frame.
- **Leave.** A guest that leaves keeps its hero idle until the next quiet frame, then its moby and item copies are
  freed and its context dropped, at the same tick on every machine (the host sends the tick). Its player part is
  written back on its own machine only (as now at the end).
- **Own view.** Each machine shows its local player. A machine showing player k swaps player k's cameras for the drawing
  and the picture; the view block is recomputed under player 1's camera on every machine (section 18-19).
- **Desync check.** The parts get one entry per player and range; `RAC1_NET_PARTS` works unchanged.
- **The engine's reliable channel** (rac-engine PR #1) carries more pieces at once with three guests; the joins should
  be tested with three windowed guests (the stall of section 31 appeared only windowed).

## 5. Rules for more than two

- **Targeting**: nearest living player (unchanged rule).
- **Pickups**: whoever touches them (unchanged: the moby pass's context decides).
- **Deaths**: put back beside the nearest living player; all lost at once: the original's level restart for everyone.
- **Scenes**: all extra heroes hidden; after the scene each one more than 8 units from player 1 is put beside it, at
  small offsets so they do not stand inside each other.
- **Level change**: all follow player 1 (the host's world), as now.
- **Difficulty**: unchanged for now. Scaling enemies' health by player count is an option for later, behind a lobby
  setting, off by default.

## 6. Milestones

| | What | Proof |
|---|---|---|
| **N1** | The refactor with no change of behaviour: `State` holds an array of extra players (context, moby, copies, lay area, counters) instead of player 2's fields, every function takes the player's index; `RAC1_MULTIHERO=2` is the array's one entry | the two-hero runs give the same hashes as 6344325 (net pv1 GOTO=2@600, local mirror/idle), and single player still has the reference RAM hash |
| **N2** | Local three and four: `RAC1_MULTIHERO=3|4`, `RAC1_MULTIHERO_P3/P4=idle|mirror|pad[:n]`, views 1..4 locally | local runs with three and four heroes, mirror mode, two runs identical; KILL and GOTO recipes per player |
| **N3** | Network with three and four machines: the slot count from the session, own view per machine, the parts per player | three and four headless processes, 0 desync over GOTO; three windowed guests join 5/5 |
| **N4** | Join and leave during play | a guest leaves and another joins in the same session, 0 desync, the leaver's part written back |
| **N5** | Local split screen for 2-4 (two-hero M5, now for N) | — |

N1 must be its own commit, checked against the two-hero hashes before N2 starts. Everything stays in the debug tools
(`src/_devtools`) with the switch off by default, as two-hero mode does.

## 7. Open questions

1. **Player-specific HUD elements** that keep EE addresses (two-hero 7.5) were solved for two by swapping in the HUD's
   player; with four, only the local player's HUD is drawn, so nothing changes.
2. **Sound listener**: each machine's local player's camera (as two-hero); a local split screen will need one listener,
   probably player 1's.
3. **Moving the record and the state sync into the engine** (rac-engine online.md, RAC3 online-mp.md step B): the
   pad record and the state transfer are rac1's today. They should move into the engine once N3 shows they hold for
   more than two machines, so RAC3 gets the tested form.

## 8. N1 and N2 built (one commit)

The refactor and the local three and four heroes are one commit. Both are checked by the same PC run, which saves a
round of runs on Daino's PC; the two-hero hashes are N1's proof.

- `State` keeps the extra players in `g.ex` (`struct Player`: number, pad source and packet, context, moby, item
  copies, player part, counters). Every function that was about player 2 takes the player: `place`, `swap_player`,
  `revive_ctx_from_place`, `after_scene`, `fx_lay` (lay area by number), `read_packet`, `part_of`, `part_save`.
- `extra_heroes` places and runs each extra player in number order, then one `deaths_check` over all. The testing
  switches GOTO and SCENE_AT count player 2's frames as before.
- The moby pass: `nearest_player` takes the nearest living player of all, ties to the lower number;
  `hero_alive_dist` reads player 1 from the slot of the player in place. `upd_switch` changes j to k through player 1.
- Deaths: a lost extra player is put back beside player 1 when player 1 lives. A lost player 1 is put back beside the
  first living extra player. Put back or placed, player n stands 1.5 x (n - 1) units aside on x, so player 2 is where
  it was before.
- The parking hides all extra players. The view, the HUD and the second drawing take the viewed player
  (`viewed()`). The sim hash adds parts `p3:`, `p4:` after `p2:` for each range, so two players hash exactly as before.
- `host_layout::MULTIHERO_FX_PLAYERS` = 3: players 3 and 4 lay at 0x02390000 and 0x023a0000.
- Switches: `RAC1_MULTIHERO=2|3|4`, `RAC1_MULTIHERO_P3/P4`, and `VIEW`, `HUD`, `KILL` taking 1..4. The network still
  makes player 2 alone (N3).
- Open (closed in 12.25): `host_input::g_pad_reserved` holds one joystick, player 2's. With pads for players 3 and 4,
  player 1's pad could take theirs when it has no pad of its own. Use the keyboard for player 1 in these runs.

Runs requested (PC):

| | Run | Proof |
|---|---|---|
| a | net pv1 `GOTO=2@600`, guest on own view (the 6344325 recipe) | 0 desyncs (a net run's hashes cannot be compared with another run's: the host's clock at tick 0 differs) |
| b | local `RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=mirror`, once on 6344325 and once on this build | the sim hashes of the `[multihero] frame` lines equal at the same frames: N1's proof |
| c | local `RAC1_MULTIHERO=3`, P2 and P3 `mirror`, twice | three heroes, no crash, the two runs' sim hashes identical |
| d | local `RAC1_MULTIHERO=4`, all `mirror`, `KILL=3:300`, twice | player 3 put back beside player 1; runs identical; costs line |
| e | windowed `RAC1_MULTIHERO=3 RAC1_MULTIHERO_VIEW=3` | player 3's view shown, the picture right |

## 9. Runs of 27299a1: two heroes unchanged, three and four run; a local extra view hangs

Report `r27_report.txt`. Runs (a) to (d) pass:

- Net pv1 has 0 desyncs, and its hashes match 6344325's line for line.
- Local two heroes: the hashes equal 6344325's at all 7 frames. This is N1's proof.
- Three heroes, run twice: identical.
- Four heroes with `KILL=3:300`, run twice: identical. Player 3 was put back beside player 1 at 2566 and 4168.

Costs at frame 3600 (four heroes): the extra players' frames 0.83 ms, the moby pass's context changes 0.62 ms, the drawing
prepared 0.09 ms, the drawing 1.93 ms.

Run (e), windowed `VIEW=3`, hangs at about game frame 22. The world worker spins in particles_vu1 (`vi[10] != vi[12]`),
and the main thread waits for it in `SceneWorker::wait`. This is not about player 3. A local extra view used the
**second drawing** (player 1's view, then the shown one under the frame journal), and the second drawing hangs the
modern renderer's world worker (multi-hero.md 13, the 7c4aaa6 runs). The network has used one drawing per machine since
then, and it is the tested path (windowed heroes-own at 60 fps).

So a local `VIEW>=2` now takes the network's path: one drawing with the shown player's cameras, the isolation on
(unless `RAC1_MULTIHERO_ISOLATE` says otherwise), and the picture's swap (`view_swap_hook`). `RAC1_MULTIHERO_SECOND=1`
keeps the old second drawing for the old checks.

Rerun requested: (e) windowed `RAC1_MULTIHERO=3 RAC1_MULTIHERO_VIEW=3`, and `VIEW=2` with two heroes.

## 10. N3 built: three and four machines

The Driver "heroes" now takes one extra player for each session slot after the host's, up to player 4.

- **Players.** Slot s is player s + 1. `enter_playing` calls `dev_multi_hero_net(my_player, min(slots, 4))`. That
  call sets the extra players to exactly the session's count: a machine's own `RAC1_MULTIHERO` cannot add players the
  others lack. `apply_records` gives slot s's buttons and sticks to player s + 1. The PC actions, look and aim stay
  player 1's, as before.
- **Own view and HUD.** With `RAC1_MULTIHERO_NET_VIEW=own` and `RAC1_MULTIHERO_HUD=own`, each machine shows its own
  player (its slot + 1).
- **The player parts.** Each guest sends its own part after its page hashes, as before. The host gives each part to
  that member's player (the roster's slot + 1) and sends all of them to every guest in a new block, `kMsgParts`,
  before `kMsgDone`: u8 count, then per part u8 player, u32 size, the bytes. So every machine starts players 2..4 from
  the same bytes. With two machines the bytes are the ones each side already had. An older guest ignores the block.
- **Joining.** The host serves all guests at one quiet frame, as before: it waits until every guest asked (`g.guests`).

Runs requested (PC, headless, then windowed):

| | Run | Proof |
|---|---|---|
| f | net pv1 `GOTO=2@600` with two machines, guest on own view | 0 desyncs, as at 6344325 (the parts block changes nothing for two) |
| g | three processes: `RAC1_NET_AUTO=host`, `RAC1_NET_AUTO_PLAYERS=3`, `RAC1_NET_AUTO_DRIVER=heroes` and two `join:127.0.0.1`, guests on own view, `GOTO=2@600` | 0 desyncs on every machine through 2399; each guest's `[multihero]` line names its player (2, 3) |
| h | four processes, the same | 0 desyncs; the costs line |
| i | three windowed (host plus two guests on own view) | joins 3/3; each window follows its own player; fps |

Runs of 4265beb (`r42_report.txt`): windowed `RAC1_MULTIHERO=3 VIEW=3` and `=2 VIEW=2` each ran 1750 frames at about
58 fps, with the picture right. With mirror the heroes barely move, so the pictures do not show whose camera it is.
Two additions:

- `RAC1_MULTIHERO_P<n>=walk` (testing) holds the left stick forward, turned a little more for each player number, so
  the player walks away from player 1.
- The frame line's "view n drawn" count now counts the one drawing as well (it counted only the second drawing).

Recheck requested: windowed `RAC1_MULTIHERO=3 RAC1_MULTIHERO_P3=walk RAC1_MULTIHERO_VIEW=3`. The camera should follow
player 3 away from player 1.

## 11. N4, first half: a player leaves during play

The PC runs of ce22679 (three and four headless processes, the two-machine regression) gave 0 desyncs, and each
machine was the right player. The windowed check with three machines waits for disk space on the PC.

**Leaving.** When a guest leaves, the engine's Lockstep has the host fill that slot with zeros from a tick the host
chooses, the same on every machine (lockstep.cpp, `gone_from`). Until now those zeros just made the hero stand idle
for the rest of the game. Now:

- With heroes, each machine's record sets bit 0x80 of byte 6, the presence bit (`make_record`). The other drivers read
  only bits 0 and 1 of that byte, and player 1's PC actions are unchanged.
- `apply_records` passes each extra player's bit to `dev_multi_hero_net_present`. A player that was present once and
  is then absent is **gone**. The first ticks below the input delay are zeros everywhere, so a player is never gone
  before it has been seen. A guest of an older build never sets the bit, so it is never gone.
- At the next play frame (`extra_heroes`, player 1 in place), a gone player's moby and live item copies are retired
  (`moby_retire`, as the game retires a moby), and it is not placed again on later levels. It drops out of the nearest
  player, the deaths, the parking and the view centres because its moby is 0. Its context stays, so the hash parts keep
  their layout.
- Fixed with it: `deaths_check` skipped a lost player only by its flag. An extra player with no moby (gone, or not yet
  placed after a load) would have been put back with `moby_copy(0, ...)`. With three or more players that could
  happen; with two it could not, as `extra_heroes` returned before. Players with no moby are now skipped.

Testing: `RAC1_NET_LEAVE_AT=<tick>` has a guest leave the session after that tick and end its run at once.

**Joining a running game** is the second half and needs the engine. `Session` refuses a join once the roster is
running (close reason "running"), and Lockstep's slot count is fixed at the start. It needs a slot added at a tick the
host chooses, and the new guest's state transfer while the others wait at a quiet frame (the join's transfer
already works that way). That belongs in rac-engine's net branch (online.md), with its own design, after the engine PR
#1 is merged.

Runs requested (when the PC has room):

| | Run | Proof |
|---|---|---|
| j | three processes as (g), the second guest with `RAC1_NET_LEAVE_AT=900` | host and first guest: "player 3's machine left" then "player 3 gone: moby ... retired" at the same tick and game state; 0 desyncs through 2399 |
| k | the same with `GOTO=2@600` and leave at 1500 (during level 2) | player 3 not placed again; 0 desyncs |

## 12. N5 design: local split screen for 2-4

Status: design, 2026-12-11. Daino keeps local split screen next to the online play (rac-engine online.md 7), and the
campaign split screen for RAC1-3 is a later extra there. This section says how rac1's heroes get it. Nothing here is
built yet.

### 12.1 What exists

- **One drawing per view** works: the shown player's cameras are swapped in for `render_frame`, the drawing is isolated
  from the simulation (seed, moby records, pvars, collision, particles' bit, leak cuts), the view block is recomputed
  under player 1's camera after it, and the picture's swap puts the shown player's cameras in place for the host's
  `prepare` / `draw` and back (multi-hero.md sections 18-51; here section 9). Local `VIEW=3` runs at 58 fps.
- **The host draws one picture per host frame**: `prepare(cur)` reads the EE chain `render_frame` built (the chain
  buffer *(0x1611b8 + (ci & 1) * 4) .. *(0x1611c0)), starts the MRP world's scene on its worker
  (`mrp_world_begin_frame_async`), walks the chain on the GS replica; `draw(cur)` draws it into the window's view
  rectangle (`fd.vx/vy/vw/vh`, `render_view_rect`, the world into `mrp_world_draw`'s viewport).
- **What broke before**: the old second drawing (`render_frame` twice in one game frame, the second under the frame
  journal) hung the MRP world worker in particles_vu1. The worker captures the scene's inputs from EE memory after
  `_async` returns (`mrp_world_wait_captured`: "the game's state must not change before this returns"), and the second
  `render_frame` rewrote the chain and the particles' VU1 data under it.

### 12.2 The approach: N drawings, each prepared and drawn before the next

Per game frame with k views (k = players shown, 2..4):

1. The game's Render stage runs `render_frame` for view 1 with the isolation around it, as now.
2. A new hook at the end of the Render stage (`frame_stages.h`, beside `g_view_swap_hook`) hands the frame to the host
   **at once** for view 1: `prepare` (chain walk, scene capture, `mrp_world_finish_frame`, so nothing of the worker is
   left pending) and `draw` into view 1's rectangle, the frame buffer not cleared or presented between views.
3. Then view 2's cameras are swapped in and `render_frame` runs again, isolated the same way, and the host prepares and
   draws it into view 2's rectangle. And so on to view k. Player 1's cameras and view block go back after the last one.
4. The host presents once.

So each chain is consumed before the next `render_frame` writes EE memory: the hang's cause cannot happen. Pipelining,
the game thread beside the drawing and the frame extrapolation stay off while split (as `g_frame_draw_at_once` does
now); they assume one picture per frame.

### 12.3 The pieces

- **Rectangles.** Two views: top and bottom halves (each 2:1 at 16:9), or left and right as an option. Three: two on
  top and one below (or a fourth quarter showing the map later). Four: quarters, each 16:9. `render_view_rect` gets a
  per-view sub-rectangle; `render_view_projection` gets each view's aspect, so the culling and the VU-drawn 3D match it
  (the existing widening, `g_view_widen`, already rebuilds the game's projection for a wider aspect).
- **HUD.** `hud_update` per view with that player's part exchanged in (the existing `part_exchange`, as
  `RAC1_MULTIHERO_HUD=n`), its 2D drawn in the view's rectangle scaled. The HUD's own counters (0x15fab8, 0x17dc58) would
  be kept per player too, so that each view's HUD animates on its own.
- **The GS replica and the MRP across views.** Texture uploads in a chain are the frame's own; a later view's chain
  makes its own uploads, so the GS local memory each chain sees is what it would see alone, provided `memory_join` runs
  between views. The MRP mobys and world take the viewport per draw. To check first: the particles' VU1 memory, the
  shadow run's work area (0x03c00000..), the frame's GPU buffers reused within a frame (persistently mapped rings may
  need one slice per view).
- **Sound.** One listener: player 1's camera, as the game has one.
- **Cost.** About 2 ms of `render_frame` per extra view on the game side (section 47 of multi-hero.md: 1.9-2.2 ms)
  plus the host's prepare and draw per view. Four views should still fit a 60 fps frame on Daino's PC, but the host's
  draw time per view must be measured: the first step adds a costs line per view.

### 12.4 Milestones

| | What | Proof |
|---|---|---|
| S1 | The host draws k pictures in one host frame from k `render_frame`s: the hook, the rectangles, `memory_join` between views; HUD player 1's only | `RAC1_MULTIHERO=2 RAC1_MULTIHERO_SPLIT=2` windowed: two views, no hang, the sim hash equal to a `VIEW=1` run's at the same frames (the drawings isolated) |
| S2 | Each view's HUD, the aspect per view | the HUDs follow their players; screenshots |
| S3 | Three and four views; costs per view | 4 views at 60 fps or the costs that say why not |
| S4 | The menus: pause and the Vendor full screen for the player who opened them, the others' views frozen behind | — |

### 12.5 S1 built

`RAC1_MULTIHERO_SPLIT=<views>` (2..4, with `RAC1_MULTIHERO=<n>`, testing; OpenGL then, Vulkan too since section 16). This first form differs from 12.2
in one way: the extra views are drawn **after the game frame**, from the host's loop, not from a hook inside the
Render stage. The game frame's own `render_frame` (player 1's view) is prepared and drawn first, as in single player.
So the frame is untouched until its picture is done, and each later `render_frame` starts after the last picture
finished with EE memory.

- **Host (orig_main.cpp).** When split is on and the frame is a play frame (not a menu, the title, a movie, a level
  exit, a fade, a scene or the Vendor's picture), the host draws view 1 with `draw(cur)` as always, minus the debug
  menu and the screenshots (`g_split_overlay_off`). Then, for each view v of 2..k:
  - it calls `g_split_view_hook(v, true)`;
  - it runs `prepare(split_fd, false)` and `draw(split_fd)`;
  - it calls `g_split_view_hook(v, false)`.

  `SplitCompose` copies the window after each view into that view's part of a window-sized texture. With two views,
  the copy is the middle half of the rows into the top or bottom half (a wider view, no squeeze). With three or four,
  each frame goes scaled to half into a quarter. The composed picture is then put on the window, with the debug menu
  and `RAC1_SHOTS` drawn over it once. Vulkan stays one view for now.
- **Game (dev_multi_hero.cpp `split_view_hook`).** For view v: g.view = v with one drawing, `render_frame()` (the
  Render stage hook: the isolation, player v's cameras, its context laid, player 1's view block recomputed after),
  then `view_swap_one(true)` puts player v's cameras and view block in place for the host's prepare and draw. The end
  call undoes the swap and restores the view setting. It returns false outside play (mode != 0) or when player v
  has no moby; the host then leaves that part dark.
- While split, pipelining is off (`g_frame_draw_at_once`), the game thread is off, and the isolation is on.
- The HUD in every view is player 1's (S2 adds each player's). The pause menu's stored picture is the last view's
  (the host's `last_shown` capture in each draw).

Single player is unchanged: the hook is null and `g_split_views` 0, so the host's condition is false.

Runs requested (PC, windowed):

| | Run | Proof |
|---|---|---|
| l | `RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=walk RAC1_MULTIHERO_SPLIT=2`, `RAC1_SHOTS` at a few frames | two views, top player 1 and bottom player 2 walking away; no hang; fps |
| m | the same with `RAC1_MULTIHERO=4`, P2..P4 `walk`, `SPLIT=4` | four quarters; fps and the costs line |
| n | isolation check: the `[multihero] frame` lines' sim hash of (l) against a `SPLIT` unset run with the same inputs | equal at the same frames |

### 11.1 Runs of 5c3f2bb (j, k)

Both runs had 0 desyncs (`rjk_report.txt`). The leave landed at the same tick on the host and the remaining guest:
901 in (j), 1501 in (k). The item copies were retired.

In (k) the guest left during the level change. At level 2's first play frame (tick 1946) both machines logged
"player 3 gone: moby 0x01ed6180 and 0 item copies retired". 0x01ed6180 was player 3's level-1 moby, outside level
2's records. `retire` tests each address against the level's records before retiring it, so it wrote nothing; but
the pointer was stale and the line wrong. Now a gone player whose moby is from an earlier level (its `loads` not the
current) just drops it, with no retire and no line.

### 12.6 Runs of 128d803: each view needs its own packet buffer

`r128_report.txt`. (l) `SPLIT=2` hung at about game frame 23: the MRP world worker spun in particles_vu1, as the old
second drawing did. (m) `SPLIT=4` crashed in `texture_block_begin` (render_frame_overlay) reading 0x10000000. (n), the
same run without split, ran at 60 fps.

One cause fits both. A frame's start (overlay_frame) flips the double-buffered packet (`sub_002a0858`) and puts its
first tags (`sub_00201040`, `packet_call_151b60`, `packet_call_display`) before the mode's update draws. The extra
views called `render_frame` without that. So each view's packets went on after the frame's own chain, which the host
had already drawn. The host then walked both chains as one: the particles' VU1 program read the first chain's data
over again, and the worker spun. With four views the chain ran past its buffer into the tables after it, hence the
crash.

Now `split_view_hook` starts each view as a frame does: it flips and puts the first tags. After the view is drawn it
puts back the frame's packet words (0x1611c0, 0x1611c4, 0x1611d0, 0x15f5f8, 0x15f5fc), so the next frame flips as it
would have. The other buffer, overwritten by the view, held the frame before's chain. That chain was already shown,
since pipelining is off while split.

Rerun requested: (l), (m), and (n) as the comparison (the sim hashes at 600, 1200 and 1800 equal to the no-split run's).

### 12.7 Runs of 3ff9cdf: views take turns in the two buffers; the comparison needs the isolation

`parts_split.txt`. (l) `SPLIT=2` drew both halves right at 60 fps, each following its player (drawing 1.831 ms,
undone 0.388 ms). (m) `SPLIT=4` hung at about game frame 22 in particles_vu1. Two more runs narrowed it:
(m1) three heroes with `SPLIT=3` hung at about frame 24 (particles_vu1 called from `scene_build_run`, the MRP world's
build, mrp_world_scene.cpp), and (m2) four heroes with `SPLIT=2` ran at 59.1 fps. So the hang follows the number of
views, not of heroes.

**The hang.** 3ff9cdf put the frame's packet words back after every view. Each extra view therefore flipped from
the frame's own state into the same buffer: views 2, 3 and 4 were all built in the buffer the frame did not use,
one right after the other, inside one host frame. With two views that buffer is used once per frame (then by the
next frame, a whole game frame later), and it ran. Now the views flip one after the other from the frame's state:
view 2 goes to the other buffer, view 3 to the frame's buffer (its chain is already drawn), view 4 to the other again.
The frame's packet words are kept at its first view and put back once, after its last: the host calls the hook with
`(0, false)` when the frame's views are done (frame_stages.h). The next frame then flips as it would have without
split. This is the likeliest cause, not a proven one: the chain log (`RAC1_CHAIN_LOG=1`) of the rerun shows which
buffer each view used.

**The comparison (n).** The no-split run was not a fair reference. `RAC1_MULTIHERO_SPLIT` turns the isolation on
(the drawing's writes the simulation reads are put back, the random seed among them), and a run without split and
with view 1 has it off: there the drawing's `rand` calls move the seed the simulation then uses. So the two runs part
at once; the first parts line (frame 21, P2 frame 1) already had the seed, both hero blocks and the moby groups
different, as expected from a seed that moved apart twenty frames before. The reference must have the isolation on:
`RAC1_MULTIHERO_ISOLATE=1` with `SPLIT` unset. Then the extra views add drawings the simulation must not see; equal
hashes prove it.

Reruns requested:

| | Run | Proof |
|---|---|---|
| l | `RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=walk RAC1_MULTIHERO_SPLIT=2` | as before: two halves, 60 fps (the change must not break it) |
| m | `RAC1_MULTIHERO=4`, P2..P4 `walk`, `SPLIT=4`, `RAC1_CHAIN_LOG=1` | four quarters, no hang; fps and the costs line |
| m1 | `RAC1_MULTIHERO=3`, P2, P3 `walk`, `SPLIT=3` | three parts (the fourth dark), no hang |
| n | the sim hashes of (l) against `RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=walk RAC1_MULTIHERO_ISOLATE=1` (no split) | equal at 600, 1200, 1800 |

### 12.8 Runs of be8374d: each view is an update for the MRP's notes, and draws under the game's own projection

`rbe_report.txt`. (l) `SPLIT=2` ran at 59.9 fps (drawing 1.325 ms, undone 0.291 ms). The chain log of (m) shows the
views now take turns in the two buffers (002f4000 / 004b4000, each chain's 0x1611c4 the one before's end), and
(m) `SPLIT=4` still hung at about frame 26, (m1) `SPLIT=3` at about 31. So the buffers were not the cause.
(n) against the unsplit run with the isolation: equal at 0 and 600, different at 1200; the parts lines are equal
until frame 781, where p1:13f350, p2:13f350, p2:17a680, the seed and three moby groups part.

**The hang.** The host starts each update by emptying the MRP's notes of it: the moby scene (`mrp_scene_begin_frame`,
decoded after the update by `mrp_scene_end_frame`), the world passes' chain ranges and chained notes
(`mrpw::scene_begin_update`) and the drop shadows' capture (`mrp_shadows_begin_frame`). The split views' drawings
ran with none of that, so their notes piled up on the frame's. With two views the frame's pass ranges lay in the
other buffer, outside the view's chain, and did no harm. From the third view on, the view's chain is in the frame's
buffer, and the frame's world notes name places in it the view has overwritten. The chained world then refused its
notes, the MRP world fell back to walking the whole chain (`scene_build_run` with chained false, the stack of 12.7),
and that walk hung in particles_vu1. Now the host does those three steps around each view's hook as it does around
an update.

**The parting (n).** The frame's prepare widens the game's projection in EE memory (`render_view_projection`: the fov
tangent 0x16caf0 and the matrices from `projection_setup`), journaled and put back before the next update
(`render_view_projection_undo`). The split views' `render_frame` ran after that prepare, with the widened projection.
Their Render stage hook computes player 1's view block again at the end (`render_view_setup`, section 19 of
multi-hero.md), and that block, which the simulation reads through `point_on_screen`, was then the widened one. The
next update's undo puts the projection back but not the block. So the simulation tested points against a wider screen
than in the unsplit run; that changes something only near the screen's edges, which fits a parting after some 780
equal frames. Now the host puts the game's projection back before each view (the view's own prepare widens it again
for its picture), so the view draws as the frame's own drawing did, and the block it leaves is the unsplit run's.
This also makes the views' game-projected 3D (the particles) match their pictures, which narrow it by the widening.

Both are likely causes found by reading, not proven ones. A known gap stays: a frame that builds no chain of its own
walks the chain before it (0x1611c4, MobySkipsMemo). With three or more views that chain's buffer may hold a later
view. That needs a frame with no chain right after a split frame; split is off on fades, menus and scenes, and the
chain log shows such frames only around level starts.

Reruns requested: (l), (m), (m1), (n) as in 12.7.

### 12.9 Runs of a337a39: the hang is gone; the parting is between frames 600 and 781

`ra33_report.txt`. (l) `SPLIT=2` 59.9 fps (drawing 1.372 ms). (m1) `SPLIT=3`: three parts, the fourth dark, each
following its hero, 54.2 fps with 27 late frames (drawing 2.094 ms). (m) `SPLIT=4`: four right quarters, 49.7 fps
with 73 late frames (extra players 0.236, context changes 0.287, prepared 0.196, drawing 2.343, undone 0.525 ms).
So 12.8's first fix holds. The second did not explain (n): the sim hashes are still equal at 600 and different at
1200 and 1800, and the first parts line that differs is still frame 781, player 2's first frame on the next level
(p1/p2 hero blocks, p2:17a680, the seed, the new level's moby groups, particle count 563 against 543). The lines of
section 9 stop at player 2's frame 600 on each level, so the parting is somewhere in 600..781, across the level change.

Two things differ between the runs beyond the extra views: split turns the pipelined frames and the game thread off.
Both are meant to leave the game's state word for word the same, but a level's exit and load run on real time
(the files read ahead, the loading screen), so they are the first suspects.

Testing: `RAC1_MULTIHERO_PARTS=<from>-<to>` prints the parts line every game frame of the range (now with the level).

Runs requested:

| | Run | Proof |
|---|---|---|
| n1 | (l) and the unsplit reference, both with `RAC1_MULTIHERO_PARTS=600-800` | the first frame and part that differ |
| n2 | the unsplit reference again with `RAC1_PIPELINE=0 RAC1_GAME_THREAD=0` | equal to (l): the parting is the pipelining's / thread's, not the views' |
| n3 | (l) twice | equal: split is deterministic |

### 12.10 Runs of 741750a: the parting is at a scene's start; the extra views are now put back whole

`first_diff.txt`. (n1) Every part was equal for frames 600..758. At frame 759, the first frame of a scene (mode 2;
frame 758 was mode 0, the last split frame), the seed and two moby groups differed, every player range still equal,
and the particle count was 65 against 43. (n2) The unsplit reference with `RAC1_PIPELINE=0 RAC1_GAME_THREAD=0` gave
the same hashes as with them: neither matters. (n3) Split against itself: equal. So split is deterministic, and its
extra drawing at frame 758 left something that frame 759's update read when the scene started (the simulation spent
its random numbers differently and spawned other particles).

The isolation (seed, moby records, pvars, collision, particle flags, the leak cuts) covers the paths the network
found, where each machine draws once a frame. Split draws twice, and the second drawing runs after the frame's end;
some path that only shows at a scene's start is not covered. Rather than find it, each extra view's drawing is now put
back whole, as the old second drawing's undo did: its `render_frame` runs under the EE journal's frame layer, and at
the view's end (after the picture's swap goes out) every byte it changed that nothing changed since, and the
scratchpad's, is put back. The simulation then sees only the frame's own drawing, player 1's, as in single player.
The views' own state from drawing to drawing (an effect's fade, say) starts each frame from player 1's drawing's; the
isolation already rewound most of it (the moby records), so no change in the picture is expected.

The costs line is followed by a split line every 600 frames: the views' journal and put-back in ms per frame, the bytes
put back, and the views not journaled (a journal already on; expected 0).

Runs requested: (l), (m) for the cost and the picture, and (n) as in 12.7 (equal at 1200 and 1800 now).

### 12.11 Runs of 2169065: the views no longer reach the simulation; four views' cost

`r216_report.txt`. (n) `SPLIT=2` equals the isolated unsplit reference at 0, 600, 1200 and 1800 (185fb084e0ce07d2,
be389cf53ad07eeb): the extra views are invisible to the simulation. (l) `SPLIT=2`: 60.0 fps, 0 late frames (drawing
1.358 ms, undone 0.159 ms; the split put-back 0.437 ms a frame). (m) `SPLIT=4`: four right quarters, 56.5 fps with
25 late frames (prepared 0.298, drawing 2.642 ms; the put-back 1.215 ms a frame).

Two changes for four views (host, orig_main.cpp):

- **The 3D at half scale.** With three or four views every frame is shown scaled to half in its quarter, so the MRP's
  3D (world, sky, mobys) is now drawn at half the window's size for a split frame (`g_split_scale` times the options'
  Render Resolution, through the render-scale buffer that option already uses): a quarter of the pixels, the same
  picture once composed. Two views keep the full size (each shows the middle half of a full frame's rows). Testing:
  `RAC1_MULTIHERO_SPLIT_SCALE=<percent>` (25..100) sets it.
- **Shots.** With split the shown-picture counter skips frames when the host falls behind, and `RAC1_SHOTS` (an exact
  match) missed them. On split frames a listed frame is now shot at the first composed picture at or after it, within
  8 frames, once.

Runs requested: (m) `SPLIT=4` again with `RAC1_FRAME_PROF=2` (fps, late frames, the profiler's stages: if it is still
late, whether the CPU or the GPU), and (m') the same with `RAC1_MULTIHERO_SPLIT_SCALE=100` as the comparison.

### 12.12 S2, first part: each view's own HUD

Until now every view showed player 1's HUD: the HUD's elements are updated once a frame (`hud_update`, in the
update) and drawn by every `render_frame` (`hud_draw`, from render_frame_overlay). Now each extra view updates them
for its own player before its drawing, inside the view's journal (12.10), so it is put back with the rest:

1. the view's player's HUD words from its last view are laid in. These are the words M0's footprint found
   `hud_update` writes (multi-hero.md 9): the elements' private words 0x15fab0..0x15fac0, the 13 elements
   0x17dc50..0x17e3a0 (0x90 each), the HUD block 0x17e4d8..0x17e504. On its first view on a level (a level load
   since: the elements' functions are the level's overlay's), it starts from player 1's;
2. `hud_update(1)` runs with that player's part exchanged in (hero, inventory, bolts), as `RAC1_MULTIHERO_HUD` does
   around the frame's own `hud_update` (the stage hook's exchange is left out meanwhile), and its pad (1d86020: the HUD button, L3, shows only the HUD of the player who pressed it);
3. the view is drawn (`hud_draw` draws its elements), and the words are kept for the player's next view.

So each player's HUD keeps its own fades and counters from frame to frame (the bolts counter rolls to its own bolts,
the health element shows its own health when it changes), and the simulation still sees only player 1's.
`RAC1_MULTIHERO_SPLIT_HUD=0` shows player 1's HUD everywhere, as before. The aspect per view (two views show the middle
half of a full frame's rows, the 3D cut, not widened) is the second part of S2, open.

Runs requested: (s2) `RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=walk RAC1_MULTIHERO_SPLIT=2` with shots where player 1 picks
up bolts (the bottom HUD must not follow), and with `RAC1_MULTIHERO_KILL=2:<n>` (player 2's health in the bottom HUD
only); (s2m) `SPLIT=4` a shot; (n) the sim hashes still equal the isolated reference.

### 12.13 Runs of 6be159f: four views cost CPU, not GPU

`r6be_report.txt` (OpenGL, AMD 890M iGPU, 640x480, four heroes walking, `RAC1_FRAME_PROF=2`). Half scale: 53.3 then
58.4 fps (53, then 8 late frames); full scale (`SPLIT_SCALE=100`): 56.1 then 59.1 fps (15, then 5 late). The GPU's
time is 1.8 / 2.0 ms a frame either way. The host frame's wall time is 16.6 ms, of which the world stage is 11.8 ms
but only 5.9 ms of the thread's CPU: the main thread waits there, on the MRP world's scene (about 1.2 ms per view,
built on the worker and joined before each view's draw), and long frames (30-32 ms) carry two game frames. The
views' journal and put-back cost 1.2 ms a frame. Shots now always fire and the quarters are right.

So the half scale is off again by default (`RAC1_MULTIHERO_SPLIT_SCALE` stays for tests). After the first seconds four
views hold about 58-59 fps on that machine. What is left is the serial chain per view (the game's drawing, then the
scene built and joined, then the draw); overlapping a view's scene with the next view's drawing would need the views'
EE bytes kept apart for the worker and is not planned now.

### 12.14 S2, second part: two views drawn at their own size

Two views used to show the middle half of a full frame's rows: the same horizontal view, the 3D cut at the top and
bottom, and with it the HUD, whose elements sit near the frame's edges (the bolts at the top, the weapon and health at
the corners). Now a play frame with two views is prepared and drawn at the view's own size, the window's width and
half its height (`FrameDraw::split_half`, set in the prepare from the same state the split's own tests read, and only
in game mode 0). The game's projection is then widened for a 2:1 view, as for any wide window (`render_view_projection`:
the same vertical view as a full frame, more to the sides), and the HUD is the wide HUD (its side elements at the
view's sides, Options > Graphics > HUD). `SplitCompose::take` copies each view as drawn, with no cut. Three or four
views are unchanged (whole frames, each scaled to half: their 4:3 quarter keeps the window's aspect). Frames that are
not split (scenes, menus, the Vendor, fades, the level exit) are prepared and drawn whole as before.

A wider alternative (keep the full frame's horizontal view and halve the vertical one, as the crop did) is the fov
setting of the debug menu's graphics options; no switch for it here.

Runs requested: (s2) again on this build, shots of both halves with the HUD visible (bolts, health, weapon), and the
pause menu opened once (its stored picture may be a half: it should still open); (l) fps; (n) the sim hashes as before.

### 12.15 Runs of d4a55ff: two views at their size pass; a way to show the HUD and pause

`rd4a_report.txt`, `s2f_grid.jpg`. (n) `SPLIT=2` with `RAC1_MULTIHERO_KILL=2:300` equals the isolated reference at 0,
600, 1200 and 1800. (s2) 59.9 fps, 0 late frames, the put-back 0.488 ms a frame, every view journaled. (s2m) `SPLIT=4`
54.4 fps with 25 late frames. With Options aspect 2 (fill) the halves are 640x240 and right; with aspect 0 (4:3) each
half is pillarboxed to 320x240, as a 4:3 setting asks: the aspect option applies to each view as to the window. The kill
counts player 2's frames (death at game frame 1079, placed beside player 1 at 1085).

Two checks could not be made from a `shipwalk` run: no HUD element was shown in the shots (900..1500; the HUD shows
only on events), and the pause menu could not be opened (Start lands in the arrival scene). `RAC1_SIM_EXTRA=<script>`
now adds a `seq:` script's presses over the run's input: `L3` (the HUD button: every element shown for a while, in
the view where it is pressed, so here player 1's) and `st` (Start) at chosen frames.

Runs requested: (s2h) (s2) with `RAC1_SIM_EXTRA=1000+4:l3;1300+2:st;1360+2:st` and shots at 1004, 1010, 1080 (after
player 2's death) and 1320 (the pause menu): the top HUD shown at 1004..1010 (player 1's L3), the bottom one not
(player 2 pressed nothing), its health element after its death, and the pause menu drawn and left.

### 12.16 The HUD lost in a 2:1 view: the effects shadow's HUD part (renderer fix, not split's)

Runs on 8fcf1ae (`h123.jpg`, `h45.jpg`, `h67.jpg`, `h7_lod.txt`), all with Options aspect 2 (fill) and the 4:3 HUD
(`hud 0`), the bolt counter shown by `RAC1_SIM_EXTRA=1000+4:l3`:

| Run | Picture | HUD |
|---|---|---|
| h3 | no split, a 640x240 window | missing |
| h2 | `SPLIT=4` (4:3 quarters) | in player 1's quarter |
| h1 | `SPLIT=2`, `SPLIT_HUD=0` | in view 2 (the bottom), not in view 1 |
| h4 | as h3, `RAC1_MRP_WIDEN_EFFECTS=0` | back |
| h5 | 640x360 (16:9) | shown |
| h6 | 16:9, `RAC1_MRP_EFFECTS_SKIP=0` (the shadow every frame) | shown |
| h7 | as h3, `RAC1_MRP_EFFECTS_SELFTEST=1` (the shadow, nothing widened) | back; 304 of 304 shadow chains the real one byte for byte |

h3's own lines: 306 shadow runs, 98 byte for byte, the shadow's chain 41359 bytes a frame against the real 39696
(particles needed 205 times, the draw lists 306). So this is the modern renderer's, not split's: in a view wide
enough that the widened effects block (`mrp_lod_effects_shadow`: render_frame_overlay run again as a shadow with the
widened tests, its chain then standing in for the real block's in the chain reader) differs from the real one, the
HUD drawn in that block (hud_draw, help_draw, the screen bars, the subtitles, at the block's end) is lost. View 2 of a
split frame shows it because the shadow runs only for the frame's own drawing (`g_mrp_lod_frame_drawn`).

The likely mechanism: the reader draws the substitute's 3D and the real range's 2D. The HUD's parts that are not plain
2D (the bolt's turning model, drawn through the VU1) are taken from the substitute, whose chain points at data the
shadow wrote and the real run then wrote over at different places once the shadow's chain is longer. Whatever the exact
path, the HUD has nothing to gain from the widening, so the fix takes it from the real run:

- `render_view_keep_note(first, end)` (render_view.h): render_frame_overlay notes the chain range of its HUD part, in
  the real run and in the shadow (by the shadow's slot).
- The host passes both as `MrpChainInput::keep` when the effects' shadow stands in for the real block (both notes
  needed).
- The chain reader (`Reader::keep_at`): inside a substitute's HUD part nothing is drawn (`sub_skip_`: no kick kept, no
  program's kicks); the real range's HUD part, walked after the substitute, is read as if no substitute stood in for it
  (not `sub_drop_`): its 2D and its effects' kicks drawn as in a frame without a shadow.

The GS replica (the faithful path, `RAC1_MRP=0`) is unchanged: it does not take substitutes for the HUD's 2D anyway.
The game's memory is untouched (host notes only), so single player's state is the same word for word.

Runs requested: h3 again (the counter back at 640x240 with the defaults), h1 with `SPLIT_HUD=1` (both halves, each its
player's HUD: at 1004 the top only, after player 2's death the bottom's health), h5 (16:9 unchanged), and one 4:3
640x480 run against an earlier shot of the same frame (unchanged).

### 12.18 Runs of 497246a: the HUD words follow the context: worse; reverted

(n) equal to the reference, but (h1) turned the HUD over: player 1's L3 counter showed in the bottom half (player 2's)
and the health orbs still in the top. So what starts a HUD element is not only the hero's own code in its context: some
of it runs while another player's context is in place (a moby updated in the nearest player's context reading the
buttons, for one), and the words in place then are the wrong player's either way. 497246a is reverted: the HUD's words
are player 1's in the simulation, and each view's `hud_update` (12.12) makes its player's elements from its player's
state (the bolts' and health elements compare the hero's values with the ones they last showed, hud_elements.cpp).

The orbs in the top half at 1100 and 1200 need not be player 2's: player 2's health was 4 before and after its soft
death (nothing for its health element to show), and player 1, walking on Novalis, may have been hit. The unsplit
reference's shots at the same frames tell: if player 1's HUD shows the orbs there too, they are its own.

Runs requested: (h1) on this build (as fee4546) with shots at 1100 and 1200, and the reference (no split,
`RAC1_MULTIHERO_ISOLATE=1`, same KILL and EXTRA) with shots at 1100 and 1200.

The runs (f7ba4a8): the reference shows the same orbs at 1100 and 1200, so they are player 1's own, and the split HUD
is right. S2 is done. S3 (three and four views, 12.11 and 12.13) is closed too: four views run at 56-59 fps, the
cost is the CPU's (the world stage waits on the scene worker), and half scale gains nothing.

### 12.19 S4: an extra player's Start opens the pause menu, which that player drives

The game reads Start in play, and its pause menu's buttons, from pad 1 only: player 2's (3's, 4's) Start did nothing.
`dev_multi_hero_pad` (dev_multi_hero.cpp), called by the host before each game frame once that frame's packets are
known (after `dev_net_game_frame`, so over the network it sees the same records on every machine), now does this:

- In play (game mode 0, `0x15f5c4`) with no menu player, an extra player's Start pressed (down in its packet, up in its
  last; Start is `packet[0]` bit `0x08`, active low), with its hero placed, makes it the menu player and logs
  `[multihero] game frame N: player P's Start: the pause menu is that player's`.
- From then on pad 1's packet (`g_host_pad_packet`, the bytes the game reads) is that player's: the game sees Start,
  opens its pause menu, and that player moves in it, whatever player 1 presses meanwhile.
- Once the menu has been open (mode not 0) and the game is back in play, pad 1 is player 1's again
  (`... player P's menu closed: pad 1 is player 1's again`); if the menu has not opened within 30 frames, the same, with
  `did not open`.

Player 1's own Start is untouched (the menu is then player 1's, as before). A menu the game opens itself is left as it
is. The menu is the game's one full-window menu: in split screen it covers the whole window, as it does now when player
1 opens it. In the frame or two between the Start and the menu opening, player 1's hero reads the menu player's
packet; that is the press of Start, nothing else. The Vendor (opened by a hero standing at it, mode 5) is not yet
another player's: open.

Off (no extra heroes), the call returns at once: single player is unchanged.

For testing, `RAC1_MULTIHERO_P<n>_START=<f>[,<f>...]`: that player's Start held for two frames at each of its frames
(counted from when it was placed), over its pad source. Two values open and close the menu.

Runs requested (shipwalk, player 2 placed about frame 780):

- (s4) `RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=walk RAC1_MULTIHERO_P2_START=300,360 RAC1_MULTIHERO_SPLIT=2`, aspect 2,
  windowed, with shots at about game frames 1085, 1110 and 1150: the two log lines, the pause menu in the window between
  them, play again after.
- (s4n) the same headless with RAC1_RAMHASH, against the same without SPLIT and with `RAC1_MULTIHERO_ISOLATE=1`: equal
  (the menu switch is in both).

### 12.20 Runs of 559efa0: the menu opens, but player 2 cannot close it; headless, player 2 is not placed on Novalis

(s4), windowed: `game frame 1081: player 2's Start: the pause menu is that player's`, and the menu filled the window
from then to the run's end at 1600: no `menu closed` line. Two causes, both 559efa0's:

- An extra player's packet is read only in its hero's frame (`extra_heroes`, play only). In the menu that frame does not
  run, so the packet that pad 1 was given stayed the one from the frame of the Start: the player could not move in the
  menu at all, with a gamepad either. Now `dev_multi_hero_pad` reads the menu player's packet itself while out of play.
- The testing switch counted the player's gameplay frames (`since_place`), which stop in the menu: its second Start
  (360) never came. It now counts every game frame since the player was placed (`Player::pad_frames`).

Over the network the packet is the record's, set before every frame in any mode: unchanged.

(s4n), headless: player 2 was placed on Veldin at 20, but not on Novalis after the load at about 760: at 1357
`not placed for 600 frames after a load: game mode 2`. Windowed it was placed at 780. So headless the game stays in a
scene (mode 2) on Novalis. The hashes were equal, but they did not test the menu. The line now repeats every 600 frames
and names the level and the dialog words (`0x151720`, `0x1516ec`: a dialog or stream that never ends would show there).

Runs requested:

- (s4) again, `RAC1_MULTIHERO_P2_START=300,420` (game frames about 1080 and 1200), shots at about 1150, 1220 and 1300:
  the menu, then play again, with both log lines.
- (s4h) the s4n command headless with `RAC1_MULTIHERO_P2=idle` and with `=mirror`, no START: does player 2 get placed on
  Novalis, and what do the not-placed lines say.

### 12.21 Runs of 5e9b992: S4's pause menu passes; headless stays in a scene on Novalis

(s4) windowed: player 2 placed at 780, `1081: player 2's Start: the pause menu is that player's`, then
`1203: player 2's menu closed: pad 1 is player 1's again`; the shots show the menu at 1220 and play again at 1300. An
extra player opens, drives and closes the pause menu. The layer-list lines at 758-765 (player 2's moby names layer nodes
not laid) are the old level's moby in the frames of the level exit, before the load drops it: harmless, as before.

(s4h) headless, player 2 idle and mirror alike: placed on Veldin at 20, never on Novalis; at 1357 the game is in mode 2
on level 1 with a dialog open (`0x151720` = `0x04010002`, `0x1516ec` = -1). Player 2 is not on that level then, so the
extra heroes take no part in it; the question is whether headless `shipwalk` alone reaches play on Novalis. The host's
`[orig] frame N mode M ...` line (every 60 frames) answers it: requested for single player headless to frame 1400.

The single player check (coordinator, 5e9b992): headless `shipwalk` alone stays in mode 2 on Novalis from 780 to 1380,
the hero frozen in state 100, and the multi-hero idle run matches it line for line; windowed the same build plays from
900. A harness matter (headless, the landing scene never ends), not the extra heroes': checks past Veldin run windowed
or with `RAC1_GOTO` / `RAC1_MULTIHERO_GOTO`.

### 12.22 S4: the Vendor for the player who opened it

A Vendor opens from inside a context. The Vendor moby's update (veldin_shared_classes.cpp) reads the hero, the
hero's distance and pad 1's pressed word (`0x13cae4`, inside the pad range of the contexts) and calls
`vendor_screen_start_tr`; since M4 (36) that update runs with the nearest player's context in place. The PDA opens one
from the hero's own frame (hero_input.cpp), and an extra player's frame runs in its context. The screens' start then
builds the item list from that context's inventory, holds that hero (state 0x64), and makes that context's camera
the screens'. Before 12.22, the start ran in player 2's context but the Vendor's frames (game mode 5) ran in player 1's:
player 1's inventory and bolts, player 1's pad, the screens' camera missing, and player 2 left held.

Now the whole Vendor runs with the opener's context in place:

- At the moby pass's end (`moby_update_hook(0)`), if the game is in mode 5 and an extra player's context is in place,
  the Vendor is that player's: its context stays (`g.upd_player`), instead of player 1's coming back. The same after an
  extra player's own frame in `extra_heroes` that left mode 5 (the PDA). Log:
  `player P opened the Vendor: its context in place until play again`.
- Pad 1 reads that player's packet, as for the pause menu (12.19-12.20).
- Its bolts pay, its inventory gets the weapons and ammo, its hero is the one held, its camera shows the screens.
- At the first hook back in play (mode 0: the pad hook, the moby pass, `extra_heroes`, the stage hook), player 1's
  context comes back: `player P's Vendor closed: player 1's context back`. A weapon's demo scene from the Vendor (mode 2)
  is still the Vendor's.
- Between frames the context in place is then the opener's, with player 1's bytes in its slot, as within the moby pass.
  The drawing's laying (34) works by player either way, the own view and split screen are mode 0 only, and the
  network's HUD exchange (`RAC1_MULTIHERO_HUD`) is left out during another's Vendor (its HUD is already in place).

All from the game mode and the contexts: the same on every machine.

Testing switches: `RAC1_MULTIHERO_VENDOR_AT=<n>` opens the PDA's Vendor in player 2's frame `n` (its gameplay frames
since placed). `RAC1_MULTIHERO_P<n>_PRESS=<f>:<button>[,...]` holds any button at its frames (as `_START`; names `st sel l3
r3 up down left right l1 r1 l2 r2 tri o x sq`). The screens close with Triangle, and Cross buys.

Runs requested (windowed, shipwalk, player 2 placed on Novalis at about 780, `RAC1_MULTIHERO_P2=walk`):

- (v1) `RAC1_MULTIHERO=2 RAC1_MULTIHERO_VENDOR_AT=200 RAC1_MULTIHERO_P2_PRESS=330:right,360:x,420:tri`, shots at about
  1000, 1120, 1150 and 1260. Expect the two Vendor lines, the screens (the PDA's) with player 2's bolts, the cursor moving
  once, a buy if player 2 can afford one, then play again with player 1 free to move. Player 2's 600-frame line after
  shows its bolts.
- (v2) the same with `RAC1_MULTIHERO_SPLIT=2`: the screens fill the window, then the split comes back.
- (v3) the same, `RAC1_MULTIHERO_P2=mirror` instead of walk, twice with RAC1_RAMHASH: equal (deterministic).

### 12.23 Runs of b431ecb: player 2's Vendor works; the test's close and the bolts line

(v1) windowed: `980: player 2's PDA Vendor`, `980: player 2 opened the Vendor`. The screens show player 2's 2 bolts,
the cursor moves (Right) to the Bomb Glove's ammo (25), and Cross answers "not enough bolts" with "Triangle: back". So
the Vendor is player 2's: its bolts, its pad. The single Triangle at 420 only closed that message, so the screens
stayed open to the run's end (no `closed` line); the next run presses Triangle twice. (v2) the same with split: the
screens fill the window. (v3) two mirror runs differ only in the page 0x15e000 from frame 100, before player 2 exists:
the host's cycle counters 0x15ed40/50 (47), not the simulation.

The 600-frame lines read each extra player's bolts and health from its slot; with its context in place (its Vendor)
the slot holds player 1's: player 2's line said bolts 0. The lines now read the bytes in place for the player whose
context is (`g.upd_player`), and player 1's from that player's slot.

Runs requested: (v1) and (v2) with `RAC1_MULTIHERO_P2_PRESS=330:right,360:x,420:tri,450:tri`, shots also at about
1250 and 1300: the `closed` line, play again, and the split back in (v2).

### 12.24 Runs of 655f6c5: the Vendor passes; a scene started by another player is that player's

(v1) and (v2) passed: the Vendor opened at 980 with player 2's 2 bolts and pad, the buy refused for want of bolts,
`1237: player 2's Vendor closed: player 1's context back`, play again at 1400, the split back in (v2). S4 is done for the
pause menu and the Vendor.

multi-hero.md 37 left open a scene started by a moby updated with player 2's context (a trigger volume player 2
walked into): `cutscene_start` then holds player 2's hero and makes player 2's camera the scene's, and the scene ran
in player 1's context. It is the Vendor's case, so it takes the Vendor's answer (12.22), now for game modes 2 and 6
too:

- At the moby pass's end, or after an extra player's own frame, in mode 2, 5 or 6 with an extra player's context in
  place, that context stays for the whole moment: `player P started a scene: its context in place until play again`.
  That player is the scene's hero; the others are parked as before (37, the parking works by player either way); pad 1
  reads its packet, so its Start skips the scene.
- Back in play: if player 1 (in the slot) is more than 8 units from the scene's hero, it is put beside it (the
  death's put-back with the roles exchanged, 32; player 1 keeps its health), then player 1's context comes back:
  `player P's scene ended: player 1's context back (player 1 put beside it)`. Player 3 and 4 follow at their next play
  frame (after_scene, beside player 1).

Testing: `RAC1_MULTIHERO_SCENE_AT=<scene>@<n>:2` starts the scene in player 2's own frame, its context in place.

Runs requested (windowed, shipwalk, `RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=walk`):

- (c1) `RAC1_MULTIHERO_SCENE_AT=1@300:2`, shots during the scene (about game frame 1090, 1150) and after it: the two
  lines, player 2 the scene's Ratchet (player 1 not drawn), then play with player 1 beside player 2.
- (c2) the same with `RAC1_MULTIHERO_SCENE_AT=1@300` (player 1's context, as before): unchanged from 38.
- (c3) (c1) with `P2=mirror`, twice with RAC1_RAMHASH: equal but for the page 0x15e000.

Runs of 5be7809: (c2) unchanged; (c3) (mirror) the scene ended at 1100, `player 2's scene ended: player 1's context back`
(player 2 mirrors player 1, so not 8 units apart: no move), hashes equal but for 0x15e000. (c1) (walk) started at 1080
in player 2's context and played to the run's end (scene frame 479 at 1650, player 1 not drawn). That is the design
working: pad 1 is the scene's hero's, and `walk` presses no buttons, so shipwalk's Start presses (player 1's packet),
which skip the scenes in (c2) and (c3), no longer reach the game; the scene plays whole. Rerun (c1) with
`RAC1_MULTIHERO_P2_PRESS=320:st,340:st,360:st,380:st` (player 2 skips it).

The (c1) rerun with player 2's Start presses passed: `1113: player 2's scene ended: player 1's context back (player 1
put beside it)`, the two Ratchets side by side on Novalis after it. (A later press of the test's list opened the pause
menu for player 2, as 12.19 makes it.) Scenes started by another player are done.

### 12.25 Local gamepads for players 3 and 4

`host_input::g_pad_reserved` held one joystick, player 2's (8): with gamepads for players 3 and 4, player 1's pad (the
host's, which takes the first active gamepad) could take theirs. It is now a mask, `g_pads_reserved`, one bit per
joystick: every extra player on `pad[:<n>]` leaves the joystick it read last out of player 1's pad. With four
gamepads and `RAC1_MULTIHERO=4 RAC1_MULTIHERO_P2=pad RAC1_MULTIHERO_P3=pad RAC1_MULTIHERO_P4=pad`, players 2, 3 and 4
take the second, third and fourth gamepads present and player 1 the first. No extra heroes: the mask is 0, single player
unchanged.

Check requested when four (or three) gamepads are at hand: each moves its own hero, player 1's never moves another's.

## 13. N6: several local players on one machine over the network

N3 gives the network one player per machine: a machine submits a record for each of its local players (the engine's
Session has had local players since engine.session 2, and Lockstep a slot per local player), but rac1 filled only the
first from its pad and left the others zero, so a second local player was never present (12.25's pad mask aside). N6
lets a machine bring up to four players: its own on pad 1, the others on their gamepads, and in L2 its local players
in split screen.

### 13.1 L1: the local players' records

- `dev_net_play` (heroes): local index 0's record from the host's pad as before; each other local index `i` from
  `dev_multi_hero_local_packet(i)`, which reads the source `RAC1_MULTIHERO_L<i+1>` (`idle`, `mirror`, `walk`,
  `pad[:<n>]`; default `pad`, the (i+1)-th gamepad present) through the same `read_packet` as the local extra players,
  into a record with the presence bit (`make_record_of_packet`; no PC actions, look or aim). The local players' gamepads
  join the mask of 12.25, so pad 1 leaves them out.
- Every machine then plays every slot's record as before (`apply_records`: slot s is player s + 1), so nothing changes
  in the simulation's side: a local player of a guest is a player like any other.
- Testing: `RAC1_NET_AUTO_LOCAL=<k>` (1..4) gives the scripted lobby k local players on this machine (names `host`,
  `host2`, ...); `RAC1_NET_AUTO_PLAYERS` still counts all players.
- Each machine still shows one view, its first local player's (L2: the others in split screen).

Runs requested (headless, the recipe of 10's (g), `GOTO=2@600`):

- (l1) two processes, three players: host `RAC1_NET_AUTO_PLAYERS=3 RAC1_NET_AUTO_LOCAL=2 RAC1_MULTIHERO_L2=walk`, one
  guest. 0 desyncs to 2399; on both machines player 2 (the host's second) placed and walking (its 600-frame lines),
  player 3 the guest's.
- (l2) the same with the guest bringing the second local player instead (`RAC1_NET_AUTO_LOCAL=2 RAC1_MULTIHERO_L2=walk`
  on the guest): players 2 and 3 the guest's.
- (l3) two processes, four players, two local on each.

Runs of fb80487/eb7d029: (l1), (l2), (l3) reached tick 2399 with 0 desyncs on both machines, every player placed on
levels 1 and 2, the 600-frame lines equal on host and guest. (l1) player 2 (the host's second) walks. (l2) the guest's
slots are 1 and 2, so its first local player is player 2 (its pad, idle there) and its second player 3, which walks:
right, though the log line named the machine's own count ("local player 2"); it now says "local player number 2 ...
its game player is its slot's". (l3) players 2 and 4 walk, each machine's second. Open: a guest's second local player
starts from the host's default part, not from the guest's save (each machine sends one part, its first player's).

### 13.2 L2: a machine's local players in split screen

A machine with two or more local players shows them in split screen (`dev_multi_hero_net_split`, from `dev_net_play`
at the start of play with the machine's local slots): view 1 its first local player (the machine's own view, as N3's
`RAC1_MULTIHERO_NET_VIEW=own`, now on), view v its v-th (`g.split_list`; the split hook draws that player's cameras),
each view its player's HUD. The host's split screen is S1-S3's (12): extra views journaled and put back whole,
every machine isolated already, so the simulation is the same whatever a machine shows. `RAC1_MULTIHERO_SPLIT=0` keeps
one view.

Runs requested:

- (l4) windowed, two processes: host `RAC1_NET_AUTO_LOCAL=2 RAC1_MULTIHERO_L2=walk`, one guest, three players, aspect 2,
  `GOTO=2@600`, shots at a few frames after the guest joins: the host's window split in two (player 1 above, player 2
  walking below, each its HUD), the guest's whole on player 3. 0 desyncs; fps of both.
- (l5) the same with the guest bringing two (`RAC1_NET_AUTO_LOCAL=2 RAC1_MULTIHERO_L2=walk` on the guest): the
  guest's window split, players 2 and 3.
- (l6) headless (l3) again: still 0 desyncs (the split's drawings put back).

### 13.3 Runs of 12ae110: the guest's split parts the machines; headless split hangs

(l4) host split (players 1 and 2), guest whole on player 3: 0 desyncs, host 54-56 fps, guest 59.5. The bottom half's
missing HUD is the game's: its HUD shows only when something changes (bolts, health, L3). (l5) guest split (players 2
and 3): desyncs from tick 0 in players 2's and 3's ranges. With `SPLIT=0` on the guest 0 desyncs; with the split HUD
off or the HUD exchange off, still desyncs (player 1's pad and hero ranges too). (l6) headless, two local players on
each machine: both machines hung just after the join, after a burst of `[VU1] no port for the microprogram`.

The cause of (l5): the host puts view 1's picture swap in (`frame_view_swap(true)`) before view 1's prepare and takes it
out only after the whole frame's drawing, split views included. Locally view 1 is player 1's, so the swap never goes
in; over the network a machine's view 1 is its own player's, so during the split views that player's cameras and view
block were still in place, and the split view's drawing then exchanged them with its own player's context (one_view
finding `one_view_in` already set, then exchanging the wrong player's cameras back). Now the split hook takes view 1's
swap out before its view (`view_swap_one(false)`); the host's out half later finds nothing in.

(l6): headless has no window to show a split; the split is now left off headless (`RAC1_HEADLESS`). Why its views hung
headless is left: no picture is wanted there.

Reruns requested on this build: (l5) (0 desyncs, the guest's window split on players 2 and 3), (l4) again, (l6) (0
desyncs, no split).

### 13.4 Runs of 6e70f8e: the guest's split passes; a networked split can hang the renderer

(l5) passed: 0 desyncs on both machines, host 59.9 fps, the guest 59.7 fps split on players 2 and 3. (l4) (the host
split on players 1 and 2) hung at game frame 2575 (about tick 370) after ten `[VU1] no port for the microprogram ...:
skipped` lines; on 12ae110 the same run had reached tick 599, so it comes and goes. 12ae110's headless (l6) hung the
same way (headless split is off since 13.3).

What a networked machine has that a local one rarely has: host frames that run no game frame (the frame held until
every player's record is in). The host prepares and draws a picture every host frame; with the split on it then also
ran the extra views' hook again over the same game frame: its buffer flip and render_frame with no update between,
the MRP's per-view begin again. Locally a host frame nearly always runs one game frame (two when late), so this path
was hardly ever taken. Now the extra views are drawn once per game frame: a host frame with no new game frame redraws
view 1 and keeps the other parts as composed (`SplitCompose::begin(..., clear=false)`). This is the likeliest cause, not a
proven one: no run here can show it.

Runs requested: (l4) three times (it hung once in two before), and (l6) headless. If (l4) still hangs, the VU1 lines'
frame and the `[net]` stall lines around it, with `RAC1_STALL_LOG=50` on the host.

## 14. N4, second half: a machine joins the running game (drop-in)

The engine part is rac-engine's `online.md` 9.20 (branch `claude/project-thread-hm1caj`, a6f8ba3 and b941532): the
capability `engine.drop_in`, `LockstepConfig::capacity` (the slots kept from the start, the same on every machine) and
the join's tick T. When a member joins a running session, the host's Lockstep gives every machine a slot event (T, the
member, its slots) and holds the stream at T (`holding()`) until the game calls `release()`. The newcomer's records
are zeros before T and its own from T.

### 14.1 The rac1 side

`RAC1_NET_DROP_IN=1` on every machine turns it on. The lobby's sessions then offer `engine.drop_in`
(`LobbyConfig::drop_in`), and the host's game settings get a byte 1 = 1 (`dev_net_lobby.cpp settings_of`). A host
without it sends one byte, as before. With it every machine's Lockstep keeps four slots (`capacity = 4`) from the start,
so `dev_multi_hero_net` makes four players. A player over the network is placed only once its records carry the
presence bit (`Player::seen`): a free slot is no hero until someone takes it. The scripted host lobby allows four
players when it is on.

At the join's tick T, before T is played, every machine does the join's work (`dev_net_play.cpp joins_at`):

- **Host.** It waits, held at T, for the newcomer's state hashes (`kMsgHashes`, sent at a quiet frame of the
  newcomer's own game as at the start). Then it:
  - turns the newcomer's players on again (`dev_multi_hero_net_rejoin`: a slot whose machine left starts over) and
    gives the first of them the newcomer's part;
  - takes the extra players' state that is not in EE memory (`dev_multi_hero_net_state`: each player's context,
    part, item copies, placed or not, presence; the menu/Vendor/scene owner and the in-place player);
  - serves the newcomer as a start's guest (`serve_member`: the pages that differ, the card, the parts, the new
    `kMsgHeroes` block, the clock **as fixed at the start**, `kMsgDone` with the sound table);
  - sends the other guests `kMsgJoin` (T, the member, the sound table, the newcomer's part);
  - resets its own sound driver to the table and releases the stream.

  A newcomer on another level is refused at once (no retries: the game is held meanwhile). A newcomer that leaves
  before it was served lets the join go.
- **The other guests.** They hold at T until the host's `kMsgJoin` for that tick and member is here. Then they turn
  the newcomer's players on, take the part and reset the sound driver.
- **The newcomer.** It applies the pages as a start's guest. At `enter_playing` it takes the host's players' state
  (`dev_multi_hero_set_net_state`) after `dev_multi_hero_net`. Its Lockstep starts at T, so its clock (start clock +
  tick / 60) matches.

A host that started alone fixes its console clock at its start when drop-in is on, so that a newcomer reads the same
clock.

Limits of this first form:
- A machine joining during the start's own transfer (before the start's guests play) is not handled.
- A newcomer's second local player starts from the host's default part (as in 13.1).
- The join's frame is whatever the host is in at T: a join in a scene's dialog may meet the sound driver's reset (the
  start waits for a quiet frame; a held game cannot).

The Online tab's "Driver" now shows "two heroes" too (it showed the host's pad for setting 2).

### 14.2 Runs requested

Headless, three processes, every one with `RAC1_NET_DROP_IN=1 RAC1_NET_AUTO_DRIVER=heroes`:

- (d1) host `RAC1_NET_AUTO=host RAC1_NET_AUTO_PLAYERS=2`, guest A `join:127.0.0.1` (as in g), guest B
  `join:127.0.0.1 RAC1_NET_AUTO_AT=<A's AT + 600>`. Proof: every machine logs `member 3 joins the running game at tick
  T`; the host logs `member 3 served its state`, guest A `member 3's join done here`; 0 desyncs on all three to tick
  2399; player 3 placed on every machine (its `[multihero]` placing line at the same tick).
- (d2) the same with `GOTO=2@600` on the host, B joining after the level change.
- (d3) (k)'s leave, then a join: guest A `RAC1_NET_LEAVE_AT=900`, guest B joining after it (B takes slot 1 again:
  player 2 starts over from B's part).
- (d4) reference: (g)'s run with `RAC1_NET_DROP_IN=1` and no late guest: 0 desyncs (four slots, two players).

### 14.3 First runs of 2403044: a late guest parts at once; a late guest into a freed slot hangs

From the PC test thread (d1/d3 on 2403044 + engine b941532):

- **Late guests part at the first check after the join.** The differing parts are the extra players' contexts
  (p2/p3 at 0x15f424, 0x173e4c, 0x13f350, 0x17a680, 0x196e00). The host and the start's guests always agree. Cause:
  each range's address on the level (`g.at`, `translate()`) is made only by `place()`. A newcomer takes the players
  that are already placed from the host's state and places none itself before their frames. So its `swap_player`
  exchanged nothing, and every extra player's frame ran on player 1's bytes. `dev_multi_hero_set_net_state` now calls
  `translate()`.
- **A late guest into a freed slot hangs (3/3).** The renderer's chain worker loops in `particles_vu1` over a garbage
  particle list while the main thread waits in `mrp_chain_join`. Likeliest cause: `guest_apply` writes the host's
  pages while a chain walk still reads EE memory. `guest_apply` now calls `gs::memory_join()` first; the start's
  transfer goes through it too.

Reruns requested: d1 and d3, with `RAC1_NET_PARTS=<T>-<T+120>` on all three machines.

### 14.4 Runs of 7358139: the parting is gone; a late guest into a freed slot still hangs

(e1), d1 on 7358139 with a fresh slot (B joining at tick 380): 0 desyncs on all three machines over 3000 ticks, and
all 83 parts equal at 480, 540 and 600. (e3), d3 on 7358139 (A leaves at tick 900, B takes its slot at tick 1091):
the host and A have 0 desyncs, but B hangs right after "the extra players' state taken from the host" and places no
player. The earlier stack was the chain worker looping in `particles_vu1` while the main thread waits in
`mrp_chain_join`.

What a freed slot has that a fresh one lacks: the gone player's context (each range's bytes, its HUD words) stays in its
`Player`, and went to B in the host's state. `dev_multi_hero_net_rejoin` now drops them for a gone player, so a freed
slot is the same as a fresh one until `place()` makes its context. It does this on every machine at the same tick, so
the sim hash still agrees. This is a likely cause, not a proven one: a gdb stack of the hang is on its way.

### 14.5 The late guest's hang: the particle program's half of the double buffer

The PC thread's correction: the hang does not depend on the freed slot but on when the join happens. Joins at ticks 380,
461 and 1366 ran; joins at 773, 839, 977, 1085, 1091 and 1099 hung. The stack, from gdb:

- the chain worker is in `particles_vu1(start=14)`, called from `vu1::start_program`, called from `Reader::mscal`
  (mrp_chain.cpp);
- the main thread is in `mrp_chain_join`, from `gs::memory_join` in orig_main's drawing.

The particle program (start 0x14) keeps its half of VU1's double buffer in vi15, outside EE memory. It flips vi15
itself at each start and reads its chunk's count there. VIF1 unpacks each chunk to its own TOP, and that flips at each
program start. The two must name the same half. The loop ends only when the input pointer meets the count's end
exactly. If the program reads the other half, the count is not its chunk's and the loop never ends. A newcomer takes
EE memory from another machine but keeps its own renderer state (the chain reader's VU1). By timing, the two halves
were out of step after the join about half the time. Which flip goes astray has not been traced yet.

The port now has a guard. A chunk is at most 0x80 quadwords (its output starts at +0x80). If the loop reads past them,
the chunk is dropped, nothing is kicked, and vi15 is taken from TOP, so the next start flips to the right half again.
One `[VU1] particles: the chunk at ... ran past its half` line is printed per case, up to 8. A normal run never meets
the guard, so single player is unchanged: no chunk is longer than its half.

Reruns requested: e3 and the hanging join ticks (773..1099) on the late guest, and (d4)/(e1) again to check that the
line never shows when no machine joins late.

### 14.6 Runs of 44afc53: no hangs; the newcomer drops particle chunks for a while; one join-then-leave parts

All four runs played to the end, and every late guest placed its player (a freed slot is player 2, a fresh one player
3). f3a (join at 1106, freed slot) had 0 desyncs and no particle lines. f3b (827) and f1 (405) had 0 desyncs, but the
late guest printed the guard's 8 lines right after its join. Some had vi15 equal to TOP and still a count of 2 (a
chunk is at least 4 quadwords), so the half is not the only thing wrong. The guard's line now also lists the last 16
starts (start, vi15 after the flip, TOP, count) to show what came before.

f3c (B joins at 892, A leaves at 900) parted for member 2 from tick 1860, about 970 ticks after the join: 19 desyncs on
the host and 24 on B up to 2940. At 1980 the differing parts were player 1's and player 3's contexts (pad 0x13c940,
hero 0x13f350, cameras 0x166dc0.., 0x173e4c, 0x17a680, 0x184220). This is the only case with a join and a leave within
ten ticks. A rerun with `RAC1_NET_PARTS=1740-2000` is under way.

### 14.7 Runs of 93fe997: the particle lines come from another program's starts

(g1), d1-like with B joining at tick 358 as player 3: 0 desyncs on all three machines over 3000 ticks, and no particle
lines. (g3), A leaving at 900 and B joining at 937 into the freed slot: no hang, but it parts from tick 1980. f3d (B
joins before A leaves) parts at 1980 too, so the order of the join and the leave is not the cause. All 83 parts are
equal at every check up to 1980, so the differing bytes are outside the parts. Dumps at 1920 and 1980 are under way.

Each of the late guest's particle lines lists, just before the bad count, a start at 0xa or 0xe. Neither is an entry of
the particle program (0 the constants, 0x14 the chunks). 0xa is a moby shadow's MSCAL (`moby_draw.cpp`, for the moby
program at micro address 0). The chain walker's micro memory is its own, outside EE memory. Here the newcomer's walker
had the particle program at address 0 where the chain expected another program, and the port ran the shadow's start as
0x14, over a chunk that is not there. The port now skips any start other than 0 and 0x14, printing the first 4. The
guard of 14.5 stays.

Open: why the newcomer's micro memory holds the particle program there (likely a program upload inside a range the
walker reads dry, so its MPG never reaches the walker). A normal run of the game never meets a foreign start on this
program: the gate's pictures should not change.

### 14.8 The parting at tick 1980: the reported hashes logged

The 1980 parting comes and goes: f3c, f3d and g3 had it, and g3d did not. In g3, every part was equal at every check up
to 1980 (`RAC1_NET_PARTS=1740-1980`), yet the host named B out of sync at 1980. The parts and the reported hash are
computed from the same bytes, one right after the other. So either the reported hashes do not differ and the report is
wrong, or something the parts line does not show differs.

Each machine now keeps the hashes it reported (the last 64). Its `[net] out of sync` line names its own, and with
`RAC1_NET_PARTS` a `[net] tick N: reported <hash>` line follows each parts line. Comparing the two machines' lines
shows which case it is.

### 14.9 Runs of f8cdfb4: the parting is in a few moby records and the collision

The particle lines are gone: no "ran past its half" line anywhere, and "start ... skipped" lines (4, the cap) on the
late guest only, in 4 of 5 runs. The single player picture check passed (shots and RAMHASH equal to a build without
the guard).

The partings still come and go, now also in a fresh-slot run (h1 parted at 1680 with the host the odd one, A and B
equal). Comparing all 119 parts, only moby groups (0+37, 296+37, 518+37, 555+37, 592+37) and `coll` differ at the first
parting; the players' contexts, the seed, the particles and the pvars stay equal. The timing (about 1680..2100,
Novalis in the shipwalk) points at a moby of the level whose update reads something the join left different.

Two switches narrow it:

- `RAC1_MULTIHERO_PARTS_GROUPS=each` makes the parts lines one part per moby (named by index + 1), or `<n>` groups.
- `RAC1_NET_DUMP_ON_DESYNC=<prefix>` keeps the moby records at the last 4 checksum ticks. A tick named out of sync
  writes them to `<prefix><tick>.mobys` on each machine that is told. Two machines' files compared with `cmp -l` give
  the moby (offset / 0x100) and the byte.

### 14.10 Runs of c8712f7: the collision's query counter, one query apart

Runs i1a, i1b and i1c (a join, nobody leaves) had 0 desyncs. Runs i3a, i3b and i3c (B joins as player 3 a few ticks
before A leaves at 900) parted in all three, first at 1860, 1980 and 2040. In the `.mobys` files every difference is
one byte, off by exactly 1, and nearly all are at record +0x9c:
- the hero (moby 0);
- mobys of classes 459, 501 and 577;
- one class 660 moby at +0x7d.

The `coll` part differs with them. +0x9c is the stamp a collision query leaves in each moby it tests: the query
counter, block 0x173e40 + 0x10 (section 22 of multi-hero.md). One machine ran one query more or fewer than the other,
and every moby stamped after that carries the difference. The sign flips between runs.

To find the tick: `RAC1_NET_WATCH=ov:0x173e50:4` (the counter, translated on each level) with
`RAC1_NET_WATCH_FROM=<a few hundred ticks before the parting>`. The watch line now prints the first word, which is the
counter itself. The first tick where the host's and B's values differ is the query that went astray. The game frame
and mode on that line show what ran then.

### 14.11 The counter's parting comes late and at any time: a ring, printed at the parting

Of j3a, j3b and j3c (watching the counter from 1700), only j3c parted, and only at tick 3300, past the window. The
counter was equal every tick from 1700 to 2099 in all three. Partings now range from 1680 to 3300, so a fixed window
misses them. `RAC1_NET_RING=ov:0x173e50` keeps the counter after every tick (the last 4096 ticks, with the game frame
and mode). When a tick is named out of sync, each machine that is told prints the 120 ticks up to it in one
`[net] ring` line. The coll part was equal at the check 60 ticks before, so the host's and B's lines contain the first
tick where the counter differs.

### 14.12 Runs of eda10ee: the counter is a tick early, not one query more; the pictures' queries

Run m2 (A leaves at 900, B joins at 1003 into the freed slot) parted at 1980. The ring line shows the counter equal from
1861 to 1974, then:
- at 1975, B is one ahead (host 0x30432, B 0x30433);
- at 1976..1978 the two are equal again;
- at 1979, B is one ahead again;
- at 1980 they are equal.

So no machine ran a query more in total: one query fell on one side of a tick boundary on B and on the other side on the
host. The mobys the next ticks' queries tested keep stamps one apart (+0x9c). Nothing else of them differs.

A query that moves between ticks is one that runs outside the game frame, at a time set by how the machine's host
frames fall. The host's pictures run game code there (the pipelined frame's draw, then this frame's prepare and draw).
The two machines run different numbers of game frames per host frame (a held frame, a catch-up of two), so such a
query lands before one machine's next tick and after the other's. render_frame's isolation does not cover it.

Now, over the network, the host's main loop calls a picture hook (`frame_stages.h g_picture_hook`) around each picture.
Two heroes' hook keeps the collision's state at the picture's start (the block head with the counter, the hit list, the
contact ring, the joint cache and its keys, and the native hit state) and puts it back at the end. It logs the first 20
times a picture changed it: `[multihero] game frame N: the picture changed the collision's state (counter a -> b): put
back`. Single player sets no hook.

If those lines show up and the partings stop, this was the cause. If no line ever shows up, the query comes from
somewhere else.

### 14.13 Runs of be7d56e: the pictures are not it; the ring now splits each tick

The picture hook never fired, on any machine in any run, and the partings went on. n4 parted at 2100, n1 at 3180, n2,
n3, n5 and the fresh-slot n6 did not part. In n4 the host's counter ran one ahead of B's for several ticks from 2060.
In n1 it was one ahead at 3176 only. Either machine can be the early one. So a query's tick depends on the machine, but
the query is not in the pictures. The picture hook stays: it costs a copy per picture and puts back nothing.

Each ring entry now also holds the counter just before the tick's game frame, after its records are applied. Entries
print as `tick:start>end/frame/mode`. A tick whose start is not the last tick's end changed the counter between game
frames, outside the simulation. Otherwise the game frame itself ran a different number of queries on the two
machines.

### 14.14 Runs of 68a67c7: the game frame itself runs a query on another tick; which moby

o1 and o2 ran clean. o3 (A leaves at 900, B joins at 858) parted at 3240. On both machines every tick's start equals
the last tick's end, so nothing between game frames moves the counter: the game frame itself ran one query more or
fewer. From 3182 on, the per-tick counts alternate host/B 58/57, 56/57, 54/53, 56/57 ... and later by 2. That looks
like a staggered update (every other frame) whose phase differs by a frame between the machines, keyed on something
outside the transferred state or changed by the join and leave. The moby concerned only reaches it about 2300 ticks
after the join.

With `RAC1_NET_RING`, the moby pass now charges each collision query to the moby whose update ran it (the counter at
each moby's start, via the moby update hook), for the last 256 ticks. The ring's print is followed by `[multihero]
queries by moby (index:count/class) ticks a..b`, covering the 80 ticks up to the out-of-sync tick. The host's and B's
lines name the first moby whose count differs, and its class.

### 14.15 Runs of 7985d78: not a moby; the queries by their callers

p1 parted again at 2274. In the moby lines, all 92 moby entries on the host and B are equal, so the query that runs on
another tick is not charged to any moby in the moby pass. The counts themselves were huge on some ticks: the counter
0x173e50 is in the player context's range 0x173e4c (8 bytes, kList), so every player keeps its own copy, swapped in
by `swap_player` and by the lazy context changes of the moby pass. A difference of the counter across a context change
is meaningless, and the moby charge measured exactly that. Only the totals per tick (the ring) are right.

The query is then outside the moby pass: the hero's or the camera's update, an extra player's frame, or the
multi-hero code itself. `mobys_in_sphere_v` (collide_mobys.cpp, the only place that increments the counter) now calls
`g_coll_query_hook` (ovl.h) after it takes a query number; null unless a dev tool sets it, so the single player is
unchanged. `dev_multi_hero_query_tick` sets it while `RAC1_NET_RING` is on. Every query is charged to its call chain
(3 frames above the hook, as offsets in their module, via `backtrace` + `dladdr`; Linux and macOS only) and to the
player: `p<n>` while extra player n's frame runs (`hero_frame_update`/`camera_update` in the extra heroes loop),
otherwise `c<n>`, the context in place. After the moby lines the ring's print adds `[multihero] queries by caller
(count@player:frames) ticks a..b:` with `|tick (total) count@p<n>:f0,f1,f2 ...` per tick. The first tick whose
entries differ between host and B names the chain; `addr2line -f -C -e <binary> f0 f1 f2` names the functions (the
binary that printed the line, as offsets are its own).

### 14.16 Runs of 0723374: four queries count, not one; every query charged once

q1 parted at 2760 (first count difference at 2748, then every other tick). The callers line held only 3 queries a tick
of about 59: `mobys_in_sphere_v` is not the only query that takes a number. `sphere_collide_v`, `capsule_collide_v` and
`segment_collide_v` increment the counter too (14.15 was wrong there). The moby line's huge values came in pairs
summing to 65536: differences of the counter across a context change (14.15).

Now all four call `g_coll_query_hook(kind)` after taking their number (kind 0 mobys, 1 sphere, 2 capsule, 3 segment).
Each query is charged once, +1, to (kind, the moby whose update the moby pass runs or none, the player, the call chain).
The moby line is built from these: `|tick (total) index:count/class ... -:count`, where `-` is the queries outside
the moby pass. The callers line is `|tick count@p<n>|c<n>/<m|s|c|g>/<moby|->:f0,f1,f2`. A moby that updates others
inside its own update keeps their queries charged to itself; the call chain tells them apart.

### 14.17 Runs of 47be838: the sounds' occlusion; kept out of a net game

r2 parted at 2100, the counts first at 2074. Every moby's count was equal; only the queries outside the moby pass
differed, all in one chain: a segment query from `sound_line_blocked_v` (sound.cpp), called by `sound_frame` for each
playing sound slot (2074: host 2, B 3; 2075: host 7, B 6). Which slots play, and their occlusion ring phase, is the
machine's own playback state (989snd's timing, reset at a join at slightly different moments), not the simulation's.
Each such query takes a number from the counter, stamps the mobys it tests (+0x9c), sets the VU0 contact registers
(`g_vu`) and maybe the hit, and the next sim query then sees another counter.

`sound_frame` now opens a `SoundQueriesScope` (frame_stages.h, `g_sound_queries_hook`, null unless a dev tool sets
it: single player unchanged). In a net game (`dev_multi_hero_net`) the hook keeps at sound_frame's start the collision
ranges (head with the counter, hit list words, contact ring, posed-joint cache and its keys), `g_coll_state`, `g_vu`
and every moby's +0x9c, and puts them back at its end. The occlusion still reads the simulation (its volumes are
unchanged), and changes nothing of it. The first 3 put-backs log `[multihero] game frame N: the sounds' occlusion
changed the collision's state: put back (n)`.

Left as they are: the listener points 0x13f2e8 / 0x13f2f0 that `sound_frame` writes for state-7 slots (EE words; not
seen parting so far). `g_vu` is not part of the join transfer either: if a newcomer parts at its first query, that is
the next suspect.

### 14.18 Runs of 7f7beed: 4 of 7 clean; moby +0x7d is a sound slot, so the sounds themselves are next

With the occlusion kept out, s1/s2/s3/s7 ran with 0 desyncs. s4, s5 (host against the newcomer) and s6 (B against
the newcomer, freed slot) still part, each in only one part: the moby group holding the class 660 mobys (Novalis'
jet fighters, 621/622/627), whose +0x7d already parted by 1-2 before. A moby's +0x7d is the sound slot of its looping
sound (`moby_update_sound`, ovl_24_25.cpp, and the hero's at ovl_23.cpp): `moby_sound_start` takes a free slot of
the sound block (EE 0x13e550, 0xd90 bytes: 30 slots), and a slot's state follows the game's IOP: a play with no voice
free gets no handle (no slot), a sound's end reported by `snd_sound_is_playing` frees its slot. The occlusion's
parting in 14.16 was likely the same thing seen earlier: it runs once per playing slot.

The game's IOP (runtime/iop/snd989_iop.cpp) runs on the game's thread, one 800-sample step a vsync (`vsync_passed`,
orig_main.cpp). The game's own replies are then the same on two machines only if (a) their IOPs agree after the join
(every machine resets it at the join tick: 5227353) and (b) every game frame sees the same number of vsyncs. Neither
the sound block nor the IOP was in the sim hash, so where they first part was not visible.

Now:
- the sim hash has two more parts: `sound` (the sound block's 0xd90 bytes, the host copy flushed first under
  `RAC1_SOUND_STATE=native`) and `iop` (the game's IOP's count of sounds playing);
- each game frame of a net game that saw a vsync count other than 1 logs `[net] tick N: k vsyncs in the game frame
  before it (n)` (the first 20; `host_vsyncs()`, orig_main.cpp).

If `sound`/`iop` part before the mobys, and the vsync lines show counts other than 1 on one machine around that tick,
the fix is to step the game's IOP once per game frame in a net game, whatever the host's vsyncs. If they part right at
the join, the IOP reset at the join leaves something behind.

### 14.19 Runs of e9520da: the sound block parts first; dumped by field at the parting

v4 (A leaves at 900, B joins at 872) parted at 1860, about 990 ticks after the join: of 1273 parts only `sound`;
`iop` (the count of sounds playing) and every moby equal, no game frame with a vsync count other than 1. The moby
+0x7d of 7f7beed's runs (u2: moby 627, class 660, host 5 against B 8) follows later. So a field of the sound block
parts while as many sounds play: a slot's handle (the IOP's own numbers), its state, which slot a start took, or a
value the frame writes into a slot.

With `RAC1_NET_DUMP_ON_DESYNC=<prefix>` the sound block is now kept with the moby records at the last 4 checksum ticks.
At an out-of-sync tick it is written to `<prefix><tick>.sound` (the 0xd90 bytes as at EE 0x13e550), and printed by
field: `[net] tick N: sound block: ring .. busy .. groups .. reverb .. ignore .. cams ..` and then, for each slot not
free, `|i:state/flags h<handle> d<def> s<sound> i<index> v<volume> pb<pitch bend> m<moby> e<emitter> r<ring index>
b<blocked sum> p<pos> o<offset>` (words in hex). The host's and the newcomer's lines at the same tick name the field.

### 14.20 Runs of 8b8f600: one sound in another slot; the game's IOP described

w4 (A leaves at 900, B joins at 923) parted at 1980. The two sound blocks were the same but for one sound (handle
0x32, sound 0xd6 of moby 627, class 660): in slot 8 on the host with slot 4 free, in slot 4 on B with slot 8 free. So
the sound that held slot 4 ended on another game frame on the two machines (its end comes from the game's IOP:
`snd_sound_is_playing`'s reply, and the slot's callback frees it), and a later start took the lowest free slot.

The game's IOP is meant to be the same on every machine: it runs on the game's thread (sif_call_rpc answers at once),
steps one vsync a game frame (no frame with another count, 14.18), takes the game's random numbers (util.cpp
RandUseGame), and is reset on every machine at the join (5227353: Player::NetReset clears the handlers, the voices,
the handle allocator and its clocks). Something there still differs: which, and since when, is the question.

The sim hash's `iop` part now hashes `snd989_iop_describe()` (runtime/iop/snd989_iop.cpp): the 989snd player's clock
(`mTick`, the 240 Hz handler tick, and its sample counter), each handler (handle and sound id), the synth's live
voices, its allocation clock and the voices' slots (`Player::NetDescribe`, `Synth::NetDescribe`, third_party/989snd's
README). With `RAC1_NET_DUMP_ON_DESYNC` the same text, kept at the last 4 checksum ticks, is printed at an out-of-sync
tick: `[net] tick N: game IOP: tick .. h.. handlers h:id ... voices .. alloc .. slots ..`. If `iop` parts before
`sound`, the first such tick and the two lines show whether the clocks, the handlers or the voices part first.

### 14.21 Runs of 984fdb4: one voice allocation more on the host; the streams next

x4 (A leaves at 900, B joins at 878) parted at 1860, ~980 ticks after the join, only in `iop` (every part equal from
900 to 1800). The two IOP lines at 1860 had the same clock, handlers, live voices and their slots; only the synth's
allocation clock differed: host 146, B 145. Between 1800 and 1860 the host's IOP allocated one voice more, and the
live set is the same after: a voice allocated and gone in the window on one machine only.

Voices are allocated by the sound handlers (`vagvoice.cpp`, from the game's play commands, the same on both) and by
the VAG streams (`snd989_stream.cpp`: music and dialog, one voice a channel, from the same `Synth::AllocVoice`).
The streams are not cleared at the join: since 7647ecb the net reset stops the handlers' voices but keeps the stream
system up (a reset of it hung the scene dialog), so each machine's streams stay as they were before the join, and
their parts end (and the next one starts, a new voice) when each machine's own data runs out. About 980 ticks (16 s)
after the join fits a music part's end.

`snd989_iop_describe()` now adds each stream (`streams h:g<group>:<part lsn>:c<cursor>:h<half>:p<played>:k<copied>`, `e`
its end written, `p` paused; `snd989_stream_net_describe`), so the `iop` part covers them too. With `RAC1_NET_PARTS`,
each checksum tick of the window also prints `[net] tick N: game IOP: ...` on stderr, so the first tick where the
two machines' IOP lines differ, and which field, can be read without a desync.

### 14.22 Runs of 8540b30: the IOP lines equal; a desync at the tick before a join

y4 (A leaves at 900, B joins at 841, parts 600-3400): the game IOP lines equal on host and B at every checksum tick
from 900 to 3360. One out-of-sync report: tick 840, member 1 (A), host and A with different hashes. (B's
"reported 0000000000000000" in its line only says B reported none for 840: it was not playing yet.)

The checksum of tick N is taken at the start of tick N+1's step, and that step began with the drop-in's `joins_at`:
the host serving the newcomer and every machine applying the join (the IOP reset, the newcomer's player, the parts)
came before it. So the hash of 840 included the join of 841, done by different code on the host (`joins_at`'s own
serving) and on the other guests (`kMsgJoin`). The checksum now comes first: the hash of tick N is the state after
tick N on every machine, before any join at N+1. Whatever the join itself leaves different shows at the next
checksum tick (900 here; A left there without reporting it, so runs where the old guests stay show it).

### 14.23 Runs of 8540b30: the streams are not it; the IOP's commands traced

y5 (A leaves at 900, B joins at 811) parted at 3300, ~2490 ticks after the join, only in `iop`; every part and IOP
line equal through 3240. At 3300 the same handlers and the same stream on both, but the host with one voice more
alive (slot 1) and one allocation more (233 against 232). Between 3240 and 3300 several handles of sound 0xd6 ended
and 0xb4 (sound 0x2c) started. The streams, the same on both, are not the cause.

Either the IOP was given something else on one machine (a command, or its words), or the same commands met another
state (a voice's release ending on another vsync). `RAC1_NET_IOP_TRACE=<from>-<to>` now traces the game's IOP
(`snd989_iop_net_trace`, runtime/iop/snd989_iop.cpp): each command with 6 argument words and its reply
(` c<id>(a0,..,a5)=<reply>`), each vsync (` v`), and after each vsync the handlers that ended in it (` d<handle>`,
`Player::SetNetDoneLog`). At the start of each tick in the range it prints `[net] tick N iop: ...`, what the IOP was
given and did in tick N's game frame and vsync. The first tick whose lines differ between two machines shows whether
a command differs (then its sender is found from its id) or the same commands end handlers on other vsyncs.

### 14.24 Runs of 023fe72: same commands, one allocation more; the allocations traced

t1 (B joins at 928, nobody leaves): 0 desyncs. t2 (A leaves at 900, B joins at 920 in the freed slot) parted in
`iop` at 2220. The traces were the same on host and B for every tick from 920 to 2265 (every command, its words and
reply, every vsync, every handler's end), the first difference at 2266 a consequence. Yet between 2160 and 2220 the
host's synth made 18 allocations and B's 17, and one voice took slot 11 on the host against 10 on B.

`Synth::AllocVoice` (the only place the allocation clock moves) is called by a handler's voice start (vagvoice.cpp:
from a play command, or from the handler's own 240 Hz tick: a sound's later grains) and by the streams. Grains choose
with `snd::Rand`, the game's generator (`RandUseGame`: the main thread's and the game thread's); a draw by another
thread, or one more draw on one machine, changes a later choice.

The trace now adds after each vsync: the voices allocated since the last (` a<slot>.<group>.<priority>`, slot ffff when
none could be taken), the dead voices removed by the synth (` f<slot>`), the handlers ended (` d<handle>`) and the game
generator's draws since the last vsync with the count of threads that ever drew from it (` r<n>/t<threads>`;
`snd::RandGameDraws` / `RandGameThreads`, util.cpp). The first tick where these differ names the voice; `r` or `t`
differing names the random numbers.

### 14.25 Runs of 711e599: one random draw more; what the IOP reset left behind

a1 (A leaves at 900, B joins at 886) parted at 1860. The IOP traces were the same through 1809, every command, reply,
allocation, dead voice, handler end and draw count. At 1810, with the same commands and nothing allocated or ended,
the host's IOP drew one random number more than B's (`r1` against `r0`, one thread on both). A draw with no command
comes from a live handler's own tick: a grain (RAND_DELAY, RAND_PLAY, RAND_PB, SET_REGISTER_RAND) or an LFO of type
RAND. With the same handlers made by the same commands since the reset, what differs is state the reset did not
touch, kept by the host from before the join and fresh on B. Two such states in 989snd:
- **RAND_PLAY's last pick** (`sfxgrain.cpp`, its params' [2]): written into the bank's grain as it plays and read the
  next time (the pick after it skips it). The banks stay loaded across the reset, so each machine keeps its own
  history: the same draw then picks another grain, and the grains after it draw on other ticks.
- **The block registers** (`g_block_reg`, the grains' negative registers: SET_REGISTER, INC/DEC, TEST_REGISTER, the
  tones' volume and pan): a global, never reset, and shared by the game's 989snd and the host's mirror on the audio
  thread, each writing the other's (a race even in single player, windowed, where the mirror plays).

The fix: the block registers are each player's own (`VoiceManager::mBlockReg`), and `Player::NetReset` clears them,
puts each RAND_PLAY grain's last pick back to the bank's value (remembered at the load: `SFXBlock::NetRemember`), and
the global excite (AME music) to 0. Headless single player has no mirror: its game IOP is unchanged (the registers
were the same array there); windowed, the game's IOP no longer reads the mirror's register writes.

### 14.26 Runs of 9147e08: drop-in clean

From the PC (rac1 9147e08 + engine net fed0bd3):

- **Single player unchanged**: headless Novalis shipwalk, 2600 frames, shots at 600/1200/1800/2400 and the full
  RAMHASH byte-identical to 711e599.
- **Headless drop-in, 8 of 8 with 0 desyncs**, no hang, every late guest to its run's end: b1-b6 with A leaving at
  900 and B joining at 791 / 699 / 907 / 1078 / 939 / 964 (before and after the leave, into the freed slot or a fresh
  one), b7 (941) and b8 (403) with nobody leaving.
- **Windowed**, three 640x480 GL windows: A leaves at 500, B joins at 650 into the freed slot, its hero placed at
  once; 0 desyncs, 59-60 fps on all three, no audio underrun; one 491 ms stall of the game thread at the join while the
  host serves its state.

The causes found on the way (14.3-14.25): the newcomer's range addresses (7358139), the particle program's VU1 state on
a late walker (44afc53, 8f86fef), the sounds' occlusion queries moving the collision state by each machine's sound
slots (7f7beed), the checksum of a tick taken after the next tick's join (37105f5), and 989snd state the IOP reset at
the join left behind: RAND_PLAY's last picks in the banks and the block registers shared with the mirror (9147e08).

The testing switches of 14.8-14.24 (`RAC1_NET_DUMP_ON_DESYNC`, `RAC1_MULTIHERO_PARTS_GROUPS`, `RAC1_NET_WATCH` `ov:`,
`RAC1_NET_RING`, `RAC1_NET_IOP_TRACE`, the `sound`/`iop` parts) stay: all are off unless set, except the two hash
parts, which only a net heroes game computes.

Open: the windowed join stall (491 ms, the host serving its pages); a guest's second local player starting from the
host's default part (13); the global excite reset to 0 at the join (AME music intensity until the game sets it again,
not judged by ear).

Next: the menus a player uses instead of these switches, [multiplayer-menus.md](multiplayer-menus.md).

### 14.27 Long runs of 24/12: the low air's beep, started by one machine's HUD

Long headless runs (15,000 frames, both heroes walking apart with the wrench, a planet change at 9000) parted in `sound iop`
at a tick that changed from run to run (2520-3660), 0.9.0 with 0.9.0 too; runs where a hero stays still, or without the
wrench's route, did not. The IOP traces were the same up to one play command (sound 0x1f, on the guest's hero) the host
never sent; a trace of every `sound_start` with its caller (`RAC1_NET_IOP_TRACE` now adds `[net] tick N starts:` lines:
sound, flags, moby/class, volume, listener, distance, camera, caller's offset from `sound_start`) named it: `hud_o2_draw`'s
low-air beep (hud_o2.cpp), started from inside the HUD's drawing. Over the network each machine draws its own player's HUD,
so only the machine whose hero was under water with little air started it, once a second; the slot it took then moved the
mobys (14.20). The tick depended on when the session began against each machine's scripted inputs.

The fix (`SessionFix::kHudSound`): inside `hud_draw` (`g_hud_drawing`, frame_stages.h) `sound_start` starts nothing in a
session over the network. Offline, single player and the local split screen are unchanged (single player's RAMHASH
byte for byte as 0.9.0). Its `since` is 0.9.0's base, so it is off in every session until the sessions agree on their
rules; `RAC1_SESSION_FIXES=on` (testing) turns every fix on in a session: three long runs of this build with itself, 0
desyncs, every hash equal. Left: the beep for that machine alone (heard, not in the game's state); the HUD's drawing
starts no other sound (every sound start of the runs traced).

## 15. Each player its own menu, quick select and item in hand

Local split screen (Daino's runs of 12 December): player 2 could not choose a weapon from the quick select, and choosing one
in the pause menu crashed. Three things were one for all the players:

- **The context of the pause menu.** It ran in player 1's, so player 2's choice went to player 1's hero. It now runs in its
  opener's from its first frame to play again, as the Vendor (`menu_context_in`). The choices that leave the game (New Game,
  Load, a movie or a scene replayed, Quit) are player 1's only in local split screen (`g_menu_leave_hook`).
- **The HUD's elements and the quick select.** `hud_update` ran once a frame, with player 1's pad. Their words are now in
  each player's context, and each extra player's `hud_update` runs in its own frame (`extra_heroes`), so its choice is the
  simulation's. `hud_draw_hook` puts the shown player's in place for `hud_draw` alone. The worn items (0x141660) and the
  last item, wrench and pack words (0x15ed8c) are each player's too.
- **The class of the item in hand.** The game keeps one loaded, in turn in two buffers at `*0x173e10` (`item_class_load`):
  a player's new item was loaded over the one in the other's hand, whose moby was then posed with another class's data (the
  crash, in `pose`). Each extra player has its own pair (`host_layout::MULTIHERO_ITEMS`), named by the same word, which is
  in its context with the two words of the load (0x16000c). Copied item mobys get the class loaded in their own player's
  buffers (`item_class_own`). The buffers are above 32 MB: `ee_host_area_classes` lets the DMA chains and the renderers
  reach them without a session's memory.

Runs (Veldin, OpenGL, without a session's memory): player 1 with the Bomb Glove and player 2 with the Pyrocitor, both firing;
player 2 changing item three times from the menu and once from the quick select.

The class table (0x197300) has one entry for an item's class and it names the buffer of the player in place, so with both
players holding the same item the modern renderer found no class for the other's and did not draw it. `class_of` now takes
the moby's own class id for a header in the players' item buffers.

Over the network (LAN, level 1, 1200 ticks, the guest drawing its own view): the guest's HUD button, quick select, first
person and jumps, no desync, 41 of 41 parts equal, its own health, bolts and quick select on its screen. The build before
this section showed the guest player 1's HUD, no quick select, and parted in the same script (parts 0x13f350).

## 16. Split screen in Vulkan (built, 12 December)

A Vulkan frame's resources (the ring, the descriptor sets, the buffers the drawers keep per frame slot) are its own, so a
second view drawn into the same frame would overwrite the first's before the GPU read them. Each view is therefore a whole
frame: `rac::vk::begin_view_frame` (rac-engine), submitted as any, with no swapchain image and no present, on colour and
depth images of the view's size (kept beside the window's, so the sizes do not make them again each time).
`SplitCompose::take` copies it into its part, and `put` opens the window's frame, shown at the present, with the composed
picture in it. With both renderers the last shown picture (what a fade darkens, what the pause menu's start stores) is now
the composed one.

Runs (Gemlik, headless, AMD 890M): 2 players side by side and top and bottom, 3 and 4 in the grid, the pause menu opened
and closed, every graphics row at 2 beside OpenGL's picture: the same views.

The wheel with three rings (Quick Select Rings): player 2's switch was done but not drawn. The ring shown, its dots and
its fade are host state (`quick_rings.cpp`), and the HUD's drawing had player 1's. `hud_draw_hook` now swaps them too.

## 17. The extra players' effects (built, 12 December)

Daino's test: the Thruster-Pack's fire and smoke missing for both players, the Tesla Claw's beam for player 2 only.

- **The queues of draw callbacks** (0x15f424 and 0x15f428 count them) were in the swap list, from the M0 footprint. What a
  moby queued while an extra player was in place went to a count of that player's, never drawn and never emptied: the
  Tesla Claw's beam, the Swingshot, the Suck Cannon, the Walloper, and the level's own mobys near that player. They are
  one queue a frame now, out of the list.
- **Their drawing**: a callback queued by an extra player's own moby runs with that player's hero and effects in place
  (`draw_callback_hook`), in every view; what it writes stays out of the context. The hero's glows are queued with moby
  0's address by every player: `queue_own` gives them the player's moby.
- **The Tesla Claw's beams** (0x161590, 0x1db5a0) are one set, begun again each frame by a claw that does not fire: each
  player its own, so two can fire together.
- **The Thruster-Pack's jets** (class 0xa7, two a pack) are named by no word of the hero, so an extra player had none, and
  player 1's followed the nearest hero. Each is now its player's (the last word of its pvars). Their place was written by
  their drawing only, which is put back with several heroes: the smoke came out at the world's origin. `class167_place`
  puts them at the nozzles in the update.
- **A crash found on the way**: after a level load an extra player kept the old level's moby until it was placed again,
  which waits for play. During an arrival scene the drawing's laid words were written over the new level's mobys, and the
  first split view after it drew from them (Kerwan: an exception in `effect_tex0`, the same on the build before this).
  `drop_old_level` forgets the moby at the load.

Testing: `RAC1_MULTIHERO_P<n>_EQUIP=<item>@<game frame>` asks for an item in that player's hand (or on its back).

Runs (split, 2 players, headless, Vulkan): Veldin, player 2 firing the claw alone, then both at once; Kerwan, both with the
Thruster-Pack, two high jumps each. The context's layout changed: machines on the network must run the same build.

## 18. The Suck Cannon and the Visibomb in two (built, 12 December)

From the sweep of section 17's build, both players firing the same item.

- **The Suck Cannon's cone** (its words at 0x161b40, its rings at 0x1e5f30, its dust at 0x1e4c80) was one for everybody, as
  the Tesla Claw's beams were: now each player's.
- **The Visibomb's rocket** followed the nearest hero. `nearest_player` gives it to the hero that names it (+0x1fe0).
- **The Visibomb's green screen**, the fog, the background's colour and the draw distances are in the swap list as
  "camera's picture": each view is drawn with its player's. With one copy, one rocket turned every view green, and a second
  one launched meanwhile kept the green as the fog to put back. A level's object that changes the fog now changes it for the
  player it runs with (the nearest), not for everybody.
- **The camera's marker moby** (0x166ed4) was copied with player 1's camera block when a player was placed. The first
  camera to switch retired the other's marker; the other, at its own switch, retired whatever had been spawned in that slot
  since. With two Visibombs that was player 1's rocket. Each player's camera now spawns its own.

Runs (split, 2 players, headless, Vulkan): Veldin, the Suck Cannon and the Visibomb each fired by player 1 alone, player 2
alone, and both; both Visibombs, player 1's set off while player 2's flies; Kerwan, the Thruster-Pack again. Not run: the
network (the context's layout changed again: the same build on every machine), the fog's objects with two players apart.

## 19. The pause menu in a split screen (built, 12 December)

Daino's: as Deadlocked's, the menu on every view; the players other than the first only their controls and the enhancements
that are not graphics, the rest not to be chosen.

- **One menu**, driven by whoever pressed Start, drawn in every view. Not one menu each: its opening and closing swap the moby
  lists, the HUD textures and the camera, once for the whole game.
- **Drawing** (orig_main.cpp): the menu's frame is prepared at a view's size and drawn once per view over that view's part of
  the picture the menu opened on (`g_split_menu_view`, `SplitCompose::part`). In the frame it opens in, no view but player
  1's can be drawn: the last composed picture is kept (`split_hold`).
- **Who may choose what** (pause_menu.cpp, `menu_entry_refused`): a list of the pages let through for players 2 to 4 (Weapons,
  Gadgets, Quick Select, Items, Help, and of Options: Camera, Controls, Advanced). Everything else is drawn dark, stepped over
  by the cursor and refused to Cross. A page added later is player 1's until it is listed. Local split screen only: over the
  network each player's menu is still whole.
- The settings themselves are still shared by the players: what player 2 changes in Controls or Advanced, player 1 gets too.

Testing: `RAC1_MULTIHERO_SPLIT_LAYOUT=0|1|2` (side by side, top and bottom, quarters).

Runs (headless, Vulkan unless said): player 2's menu in two views top and bottom (OpenGL too) and side by side, and in four;
the frames around its opening and closing; a weapon chosen in it; player 1's own, whole, down to quitting; player 1 closing
player 2's after 5 s; single player's, unchanged to the eye.

## 20. Each player's own options (12 December; step 1 built, the saves' part a proposal)

Daino's: each player his own controls and enhancements (not the graphics), found again when a local co-op game is resumed, as
Deadlocked does; the saves' compatibility, both ways, studied first.

### 20.1 What is whose

| Setting | Today | Proposed |
|---|---|---|
| Aiming, Movement, Quick Select Rings | the Advanced bytes, kept with the save | each player's, kept with the save |
| Camera (the two inversions 0x15eddc / 0x15ede0, the speed) | the game's own words, in its save | each player's; player 1's stay the game's |
| Vibration, Adaptive Triggers | the Advanced bytes, the machine's file | each player's, the machine's file |
| Buttons, Invert Look (the Controls page) | one table for every pad, controls.txt | each player's, the machine's file |
| Quick Select pause, Skip Cutscenes, Fades, Buy All Ammo, 1.02 rows, Cut Content, Bug Fixes | one for the game | one for the game, player 1's: they change the world or the screen for everyone |
| Display, Graphics, Language, Sound | the machine's | unchanged, player 1's |

A player is his number (1 to 4), not his pad: pads change places. A player with no options of his own yet starts from a copy of
player 1's.

### 20.2 The save

The game's blocks (`save<N>.bin`; CARR and PLNT of a .r1s) are not touched: a PS2, PCSX2 and every version read them as before.
The options of players 2 to 4 are **one new item** among the port's own (save_system.h), in the settings' chunk, with an id never
used (0x40): a version byte, a count, then per player his number, a count and that many (u16 row id, u8 value). The row ids are
SETTINGS_ROWS' own, never reused. Player 1's stay where they are.

- **An older save in the new version:** no item, so players 2 to 4 start from player 1's options.
- **A new save in an older version:** it loads. `settings_item_read` takes every id of its chunk and leaves those it does not
  know (read in the code; to be run before this ships).
- **Saved again by the older version:** `items_make` writes only the items it knows, so players 2 to 4's options are lost and
  come back as copies of player 1's. Nothing else is. A .r1s keeps the *chunks* an older version does not know, not the items
  inside a known chunk; a chunk of its own would survive there, but the card form has no chunks and would lose it all the same.
- **A row or a version not known** inside the item: the row skipped; a newer item version left unread, the copies used.
- **Single player and online** neither read nor apply the item, but write it back as loaded, so a co-op game continued alone
  keeps its players' options.

### 20.3 Steps

1. The options in each player's context, nothing saved: the bytes swapped with the player (`kList`), the menu's pages showing and
   changing the driver's. Player 1's preferences file written from his bytes only, whoever is in place.
2. The item in the save, with the tests of 20.2: old save in new, new in old, saved again by the old, unknown row, unknown version.
3. Buttons, vibration and triggers per player, the machine's files.

Online is out of this: there the host's settings are the session's (multiplayer-modes.md 13), and options that change the
simulation would have to be in its state.

### 20.4 Built: step 1

`advanced_options_swap` (advanced.cpp), called where a player's context goes in and out (players.cpp `swap_player`) and around
his HUD's drawing: Aiming, Movement, Quick Select Rings and the game's three Camera words. Only with every player on this
machine. The files (preferences, a save's items) take player 1's values whoever is in place (`row_value_p1`). The others start
from a copy of player 1's at their first turn, and again after a save is loaded or a new game's mode is chosen. Until step 2
they are lost when the game is closed. The Advanced page's other rows (but Vibration and Adaptive Triggers since step 3, 20.6)
are dark and refused to players 2 to 4 (`advanced_row_refused`).

Runs (headless, Vulkan, two views): player 2 sets three rings and RAC 3: his page keeps them when reopened, player 1's page
and preferences file unchanged; the two wheels side by side, one ring and three; both holding L2 and a direction, against the same
run without the change: player 2 strafes, player 1 ends in the same place; player 2's Camera page reversed, player 1's normal.
Not run: three and four players, a save loaded in between.

Modern aiming never worked whole for an extra player, with shared options either: gameplay_frame runs four steps around player
1's hero and camera (`advanced_aim_before_hero` .. `advanced_aim_after_camera`), and players.cpp ran none of them, so no view over
the shoulder and no reticle. Now `advanced_other_hero_frame` does, with this machine's mouse put aside. The effects drawn over a
view (three and their count, 0x169040..0x169110) are each player's own, or one's reticle showed in the other's view. Runs: the
Pyrocitor and the Blaster, each player aiming alone, the reticle in his view only; both aiming and firing. **This also changes the
simulation of the extra heroes over the network** when the host's Aiming or Movement is not Original: every machine needs the same
build.

Network runs (headless, two machines on one PC, each drawing its own player's view and HUD where said):

| run | cda17731 | with the HUD change below |
|---|---|---|
| LAN, two heroes (2400 ticks) | 0 desyncs | 0 |
| the relay, joined by code (2400 ticks) | 0 | 0 |
| a scene of player 2's in a room (f7k's) | 0 | 0 |
| LAN, the host's aim Modern, both aiming, strafing and firing, own views, player 2 at the Vendor | **5** | 0 |
| the same with the original aim, the Vendor opened at player 2's frame 540 | **5** | 0 |

The five were not the aim's: they last while player 2's Vendor is open, in the part "p2:17dac0". The Vendor keeps player 1's HUD
words in player 2's record, the only time they are in the hash; drawing a HUD writes in them, and only the machine that shows
player 1's HUD drew it. Over the network in play those writes are now dropped, as the other players' were (`hud_draw_hook`).
Vendor runs whose HUD was not showing, or with player 1's view on both machines, never had it.

### 20.5 Built: step 3's buttons

An extra player's gamepad was read through a fixed layout, whatever the Controls page said, and the page, opened by player 2,
changed player 1's table and never saw a press of player 2's pad. Now each local player has his own (`player_bindings`,
host_input): the page shows and changes those of the player who opened the menu, on the device he plays with, and a new input is
taken from that device while his pad is held idle. The files are beside player 1's: `controls_player2.txt`, `_player3`,
`_player4`, made at the first change; without one a player follows player 1's table as it is. The defaults are the old fixed
layout; sticks are now made square as player 1's are. Not for them yet: the next / previous weapon actions and the direct mouse
(their mouse stays a stick).

Runs (headless, `RAC1_MULTIHERO_P2=pad` with `RAC1_MULTIHERO_P2_PAD`): player 2 swaps Cross and Triangle on his page, jumps with
the new one and not with the old, only his file changed; the same after a restart; no file of his own and player 1's Cross moved:
he follows it; alone, a key rebound on the page goes to controls.txt only. Not run: real gamepads, the keyboard as player 2's,
three and four players.

### 20.6 Built: step 3's vibration and adaptive triggers

Before: only player 1's events were read and only player 1's pad driven, so player 2's never vibrated; and with two pads of one
model player 1's pulses went to the first of them, which may be the other player's (the engine found the pad by its GUID alone).

- **The events** (vibration.cpp): a state for each player, read after that player's frame with his context in place
  (`advanced_other_vibration`), player 1's as ever at the start of the gameplay frame. The hits counted (0x15eea8) and, with one
  inventory, the bolts and the ammo are one copy for everyone: a change belongs to the player in place when it was made
  (`vibration_context`, called at each exchange), or a shot of player 1's would be felt by everyone with the same weapon in hand.
- **The pads** (the engine's `rumble::set_pads`, branch `split-views`): each player's pad driven by its own output, a DualSense
  or a DualShock 4 by its own reports, the others by the force feedback of their own event device; pads of one model are told
  apart by their order. The colours go the same way, so one writer has each pad (`pad_lights` is not used with it). Alone,
  `rumble::set` as before.
- **The settings**: Vibration and Adaptive Triggers on the Advanced page are the player's who opened it, kept in
  `advanced_options_player2.txt` (`_player3`, `_player4`) beside player 1's file, made at the first change; without one he follows
  player 1's. Not with the saves.
- **Over the network** the machine's pad now gets its own player's events, no longer the host's hero's.

A blast shakes the pad of the player whose context its moby is updated in, the nearest, as it does the camera.

Runs (headless, simulated pads, RAC1_DUALSENSE_OUT: a file a player): the two fire the same weapon with one inventory in turn,
each shot only in its player's state and file; player 1 blue, player 2 red; player 2 turns Vibration off on his page, player 1's
stays; after player 2's Vendor the shots are still each one's own; alone, the log and the reports are the same bytes as before.
Over a LAN (two machines, p0m and p0n2) no desync, and the guest's pad gets player 2's events. Not run: real pads, two of one model, three and four players.
Windows: XInput has no tie to GLFW's joysticks, so with Xbox pads every pad still vibrates for everyone.

### 20.7 Built: step 2, the save

The item of 20.2, id 0x40 (`save_system::PlayersItem`, its bytes; advanced.cpp, its use): u8 version 1, u8 the number of players, then
each: u8 his number, u8 the number of rows, then (u16 id, u8 value). The ids are SETTINGS_ROWS' for Aiming (2), Movement (3) and
Quick Select Rings (16), and 0x50, 0x51, 0x52 for the Camera's words 0x15eddc, 0x15ede0 and 0x15ede4 (ids of this item alone). It is
laid over a player's copy of player 1's options when that copy is made. Rows and players not known are written back; a later
version's item is written back whole unless a player here has options of his own. Dropped by a new game and by the next save loaded.

Run (headless, copies of a real save; each case loads, plays and writes another slot without an error, the other items of the
Settings chunk unchanged): an older save with two players gains the item; a save with it, an unknown row and an unknown player,
loaded with two players and with one, is written back byte for byte; the version before this loads such a save, and the save it
then writes has no item (the other players' options are lost there, nothing else); a later version's item is written back whole.

## 21. Daino's split-screen test of 12 December, late: aim, sounds, the wrench, the pause menus (13 December)

### 21.1 Player 2's aim

The weapons take their direction from the view block's first matrix (0x166c80, with the rows at 0x16ccc0), written as the frame is
drawn: for every hero it was the last view's. The two ranges are now in each player's context, so first person and the modern aim
fire where that player's own camera looks. Run: player 2 turns his camera alone and fires, both ways of aiming.

### 21.2 The sounds

The game has one listener, its camera. In a local split screen each sound is placed for every local player's camera and the
nearest one is heard (`sound_listeners.h`); and a sound follows its hero when the two heroes' moby records are exchanged, so what
player 2's hero starts (steps, the wrench, his weapons) no longer follows player 1's. Alone and over the network, as before.

### 21.3 The OmniWrench with another weapon's shape

Reproduced: player 2 picks a weapon in his menu, then swings the wrench, drawn with the weapon's model. The renderer looked a
model up by the class table's entry, shared by the players; an item buffer whose header has no entry now takes its moby's own
class (`class_of`, mrp_moby_renderer.cpp).

### 21.4 A pause menu for each player

Daino: "entrambi devono essere liberi di aprirlo e chiuderlo liberamente e controllarlo in maniera indipendente"; the game stays
paused while one is open. A view whose player has no menu shows its picture.

The game has one menu, one set of bytes. The EE memory is kept at the first menu's first frame, before its start (`base`), and an
open menu is the pages it changed of it: a layer. The first is in memory as the game has it, so that one player's pause is the
game's own; the others' are put in place for their update (`menus_step`, before the frame's own) and their drawing
(`menus_view`), then taken out. The pages come from the frame journal, or from a comparison of the whole memory where it cannot
tell (the first time, and after a screen of the memory card's).

- **Live in every menu**, never a layer's: the players' contexts, the heroes' moby records, each player's two item buffers, the
  sounds, the streams and 989snd's queue, the clocks, what a save keeps, the settings.
- **A menu that closes while another is open** is dropped, its player's choices being in his context; the last one closes as the
  game's does. One thing it did to the world is done again at that moment: equipping retires the moby of the item held before
  (`menus_retired_note`, `menus_retire`). Without it that moby lived on with the new weapon's model under it: a crash.
- **Its commands to the IOP** are sent within its own update: a disc read held until the frame's end landed in another menu's
  buffers, and the Weapons page decompressed nothing.
- **What our own pages keep outside the EE's memory** goes with each menu too (`kMenuStates`): the Controls, Graphics and Mods
  pages' scroll and selection, a rebinding under way, which picture buffers hold one of ours (not packed). One control is rebound
  at a time: another player's cross on a control does nothing until it ends.
- **The views are drawn** with the menu in memory first, then each layer: a layer's frame replaces what the drawers hold of the
  first's (players 3 and 4: one's view showed another's menu).
- **Player 1's menu** takes the place in memory when he opens it: Save, Load, Quit are the game's own, and leaving the game closes
  every menu.
- Over the network the menu is the one shared menu of before.
- Left: after player 1 opens Save or Load (screens of their own) the views' pictures behind the menus are black, as the game's
  menu is then; a view without a menu is black too until the menus close.

Found on the way, older than this: a guest's menu or Vendor that ends gives player 1's context back at the first hook in play,
which could be inside the drawing of another view; the view's bytes, put back after it, undid half of the exchange. Now it is done
before a view is drawn (`split_view_hook`).

Vulkan: a frame slot's ring is used again two frames later, and each view is a frame (section 16). Player 2's menu alone is
drawn, then player 1's picture, then the menu again: the third draw bound the mobys' buffers of the first, written over since,
and the GPU hung (a crash on the CPU device). `frame_uploaded` (mrp_moby_renderer.cpp) puts them up again in each Vulkan frame.

Testing: `RAC1_MULTIHERO_MENUS_CHECK=1` says the pages the journal missed and what a closed menu leaves changed outside the live
ranges; `RAC1_MULTIHERO_ITEMS_CHECK=1` the mobys drawn from an item buffer that holds another class; `RAC1_MULTIHERO_MENUS=one`
is the mirrored menu of before.

## 22. The views' frame rate (13 December)

Alone, a window draws each frame beside the next one's update (the pipelined frame and the game thread). With a split screen
every view is drawn at once, so the same work ran in a row: the update, view 1's scene and draw, view 2's drawing by the game, its
scene and draw. The processor is the limit, not the GPU: half the window (640x480) takes as long as 1920x1080.

### 22.1 A view drawn beside the game's drawing of the next

View v is prepared as a pipelined frame is (all its drawing reads is taken then), its bytes put back, and it is drawn from that
while the game thread runs `split_view_hook` for view v + 1 (`split_game_draw`, `split_draw_beside`, orig_main.cpp). The EE work is the
same, in the same order, and no latency is added. Only a local split screen (`g_split_par_ok`): not over the network, nor
beside a blocking loop, a level's exit or load, the boot, the debug menu open. The pause menus' views stay in a row.

The local split screen no longer turns off "Game update on its own thread": nothing overlaps the update there
(`g_frame_draw_at_once`), and the setting stayed off afterwards for a game alone.

`RAC1_MULTIHERO_SPLIT_PAR`: 0 in a row, 1 beside, also headless (by default as the window's settings; headless: in a row).

The put-back compares 64 bytes at a time before it looks at each byte.

Checked, in a row against beside: 1500 frames with the players walking and attacking, 10 pictures and the RAM hashes of every frame
the same, with two views (Veldin), three (level 8, with a scene) and four (level 3), the modern lighting, shadows, particles, grass
and occlusion off and on (two and four views), OpenGL. `RAC1_DRAW_MEM_CHECK` found no read of the live memory. The pause menus'
random runs with two, three and four players in Vulkan on the NVIDIA, and with two in OpenGL: no crash. In a window (a private X server, Vulkan on the
CPU) the new path is taken by default.

Two views on the iGPU, OpenGL, 1920x1080, Veldin, uncapped, the machine busy with other runs: 23.1 and 26.1 ms a frame in a row, 17.8
and 19.2 beside. To be measured again on a quiet machine, and in Vulkan.

### 22.2 The last view drawn beside the next update

In a window the frame's last view is then a pipelined frame: prepared, its bytes put back, and drawn beside the next update on the
game thread (`split_pend`, `FrameDraw::split_last`, `draw_pend`). That completes the composed picture, put on the window at the end
of that host frame, after the new frame's other views were drawn into a second `SplitCompose`. One frame of latency, the same a game
alone has in a window. The composed picture is kept as the last shown as soon as it is complete, since that update may have opened
the pause menu, which stores it. A frame whose last view cannot wait (a menu, a scene, a fade, an exit, the last of a run) first shows the picture
before it.

The extra players' gamepads are read on the main thread before the update starts (`players_pads_presample`): GLFW is that thread's.

`RAC1_MULTIHERO_SPLIT_PAR`: 2 both steps, 1 only 22.1, 0 in a row; headless, 2 also needs `RAC1_PIPELINE=1 RAC1_GAME_THREAD=2`.

Checked as 22.1, in a row against both steps: the same pictures and RAM hashes with two, three and four views in OpenGL, and
with two and four in Vulkan on the NVIDIA; 3600 frames of two players' random menu presses, 12 pictures the same. Two views on
the iGPU in OpenGL at 1920x1080, the machine busy: 12.5 and 14.1 ms a frame.

### 22.3 With a player's real graphics settings (15 December)

Two views on the iGPU, OpenGL, 1920x1080, uncapped, Daino's own graphics options, the second player walking, about 1800 game
frames in play on each level, every host frame timed (`RAC1_FRAME_PROF=2`; headless, both steps on):

| level | mean | worst second's mean | frames over 16.7 ms | longest |
|---|---|---|---|---|
| 1 | 7.4 ms | 10.6 ms | 1 | 17.3 ms |
| 3 | 6.8 ms | 8.0 ms | 0 | |
| 8 | 7.5 ms | 9.2 ms | 4 | 18.8 ms |

In a row (headless' default) the same runs took 9 to 10 ms, 24 and 22 frames over 16.7 ms on levels 1 and 3, at most 24 ms. Not
measured: heavy fights, the other levels, a window's own pacing, Vulkan.

## 23. Daino's split-screen test of 13 December, afternoon: repeated deaths

Reported: after a player's death the OmniWrench works for one of the two only, animations break, one player's input bends the
other's torso, a yellow halo follows player 1, and after several deaths the game crashes
(`Pointer resolution out of bounds: 0x70004001`).

### 23.1 Whose an item is

`Player::copies`, the pairs (player 1's item moby, this player's copy), is made when a player is placed. The items change in play,
so after a change of weapon the pairs name mobys that are gone. Two uses of them went wrong:

- **The put-back after a death** (`revive_ctx_from_place`) turned the living hero's item words into the lost one's by the pairs. With
  stale pairs the lost hero kept the living one's own wrench: two heroes, one moby. Now the lost one's items are retired and the
  living one's copied anew, as `place` does. Its moby also leaves the collision grid before its record is replaced.
- **The moby pass** (`nearest_player`), the parking, the laying of the effects and `retire` asked the pairs whose an item is. Now the
  hero blocks' words are read (`kItemWords`, `ctx_items`, `ctx_item_named`).

The crash is an item moby posed with keys that are not its class's (`moby_joints.cpp`, `pose`).

### 23.2 A captured pose for each hero

A moby that changes animation during a blend keeps its pose in one of 16 buffers, taken in its own address's name
(`sub_0024f698`). Both heroes' frames run at moby 0's address, so they had one buffer between them. `poses_exchange` renames the
owners when the two records are exchanged, and `pose_own` gives a copied record a buffer of its own.

### 23.3 Player 1 held while down

During the countdown player 1's hero block, moby and animation layers are put back each frame. The pose-override list (the moby's
+0x64, through the hero block's seven nodes at +0xd30 and the effect table 0x17a680) was put back in part only: the table went on
living. A node taken off the list and linked again under the old head made a ring, and the game never left `pose_overrides`. The
list now stays live whole.

`RAC1_MULTIHERO_KILL` takes several deaths, `;` between them; `RAC1_MULTIHERO_ITEMS_CHECK` also tells when two players name one item.
**All of this changes the simulation with two or more heroes: every machine of a network game needs the same build.**

### 23.4 What still differs between two runs: the shared random numbers

With `RAC1_MULTIHERO_ANIM_TRACE`, player 1 playing the same and player 2 idle or at random: player 1's state is the same at each
of the 2226 common frames; his joints differ while he stands. Those joints are the ones of the original's idle movements (the four
fidgets of `sub_0020a9e8`, the glances of `hero_head_motion`, and the pick of the idle
animation), all drawn from the game's one random seed, which the other player's shots and steps draw from too. A hero standing
still therefore still turns his head and torso by himself, at times that change with everything else in the game.
`RAC1_MULTIHERO_OWN_RANDOM` (testing) gives each hero update its own seed, to see whether anything else differs.

Run with it: player 1, the same input against player 2 idle or playing, is the same in state, animation and every joint (2226
frames). Player 2, the same input against player 1 idle or playing: the same state; another number of captured pose buffer, and his
head and neck turned while he looks at a creature near him (class 749, `hero_look_at_update`) that had moved otherwise; on 7 frames
the idle animation had another number. Nothing of one player's input reaches the other's animation otherwise.

### 23.5 Player 2's lock-strafe

Run: player 2 holds L2 with Movement = RAC 3, walks sideways, turns his view and fires, while player 1 turns his view the other
way. Player 2's facing follows his own camera (apart by a frame's turn while it moves, else equal) and
player 1's stays. With the other Aiming option
in the file the run was the same; whether player 2 had taken that option was not in the log.

## 24. Out of sync over the network: the fog of the view drawn (14 December)

A two-player session through the relay (Novalis, vk-aa) parted at tick 3840. Of the hash's parts only player 2's view block
(0x166c80) differed there; its rows and camera (0x16ccc0), his cameras, and everything else were the same, so what differed was
the projection the block is made from. `render_frame` makes the projection block (0x16ca40..) at its end, `fog_setup`, from the fog
of the view drawn; since each player has a fog of his own (the Visibomb's fix, 0x15f444), each machine left its own view's there,
and the next frame's `render_view_setup`, for either player, took it. `projection_of_player_1` now makes the block and player 1's
view block again before each frame's mobys, from player 1's fog, on every machine; the picture still has the fog of the view drawn.

## 25. Out of sync: the host's state again; debug tools; each view's fog (14 December)

Daino's test of vk-ac (Novalis, two windows on one computer): player 1 moved by hand with the debug tools (F2 / L3). Both
windows read the same pad and each moved player 1 by its own clock, outside the inputs the machines exchange: the hash parted at
tick 22200 (first in the hero block), the two player 1s ended 30 units apart, and only the first window's reached the plumber,
whose scene so began there alone. Deaths, places and ammunition parted from there. The machines knew (466 "out of sync" lines
each) and did nothing.

- **Resync.** At a mismatch the host stops the stream at a tick T (`Lockstep::resync`, rac-engine docs/online.md 9.29); there every
  guest sends its pages' hashes and is given what differs, the memory card, the sound driver's table and the extra players'
  state (`resync_step`, net_play.cpp), as a drop-in's newcomer at its join. The guests' own player parts are not taken: they
  may be what is wrong. It waits for a frame the state may go over at (the host in play, no dialogue stream), and when mismatches
  keep coming each waits longer (1 s, then doubling to 64 s). A guest on another level is refused and goes there, as at a join. A
  notice says so on every screen. `players_net_state` (version 3) now carries who is down and since when. `RAC1_NET_RESYNC=0`
  turns it off; `RAC1_NET_PART_AT=<tick>` (testing) moves player 1 on one machine alone.
- **Debug tools.** In lockstep, what writes the game's memory every frame or at once on this machine alone is off (moving by hand,
  God mode, infinite bolts / ammo, the freezes, the kill, the hoverboard, level changes, Load state). The host's teleports are made at a
  resync's tick (`net_play_change`), so everyone follows. Any other change the host makes there is spread by the resync at the next hash.
- **The fog of the view drawn.** Player 1 under water put player 2's screen under water too: 24's fix left player 1's projection
  block (the fog, the water's when he is under) in place for the drawing of another player's view. `fog_of_view` now makes it from
  the player whose view is drawn, and player 1's again after it. The flag itself (0x167014) was already each player's own.

### 25.1 What the proofs of 15/12 found

- **The fog, proved.** Novalis, player 1 swimming under water, player 2's view drawn alone (`RAC1_MULTIHERO_VIEW=2`, as a guest's machine
  draws it): before, player 2's picture above the water was blue with player 1's fog; now it has its own. The split screen never showed it.
  The underwater view starts when the camera crosses the surface (`camera_ground_check`): a hero placed below it shows nothing.
- **A guest stopped by the state's transfer.** One run of about fifteen: the frame drawn between the state applied and the guest's next update
  read the world passes its own last update had noted, ranges of packet buffers that held the host's bytes by then (an address
  out of memory on the world's worker). `guest_apply` forgets them; that frame's world is drawn from the chain. A resync takes the same way.
  Rare, so the runs after the fix say only that it did not come back.

## 26. Out of sync all the time between two computers (15 December)

Daino's first game between two computers (a Linux host in a window, a Windows laptop at 3840 x 2160, free mode, a New Game):
55 checks out of sync in 3300 ticks, each a state transfer. At the first check only `p2:166c80` (player 2's view block) differed.

- **Cause found**: the host's picture widens the game's projection in the EE's memory (the window's shape, the field of view) and
  puts it back before the next update. A state was served, and taken, with the widened one in place: the guest's own widening
  then started from a value it did not know. Reproduced on one computer with the guest's field of view at 120 (40 checks out of
  sync of 40, the same first part) and with its window wider (39).
- **Fix**: `projection_home()` (net_play.cpp) puts the game's own back before the hashes, the serving and the taking.
- **Runs** (2400 ticks or more, 0 out of sync): the field of view, the wide window, the laptop's settings, co-op, the pipeline and
  the game's thread on, a New Game on Veldin in free mode.
- **Not explained in full**: with the laptop's settings and the host's window alike in shape the old build stays in sync here, so
  the two pictures of that evening differed in a way the logs do not name.
- **For the runs to come**: the two machines of a net run never with the same display settings only.

## 27. A hero held for good by a scene of the world, and the camera that followed (18 December 2026)

Daino's online game of 17/12 (Shared mode, two players in one room, Novalis, level 1): "player 1 goes onto the bridge where a short
sequence shows a bomber making holes in the bridge and enemies drop. After that player 1 is frozen: the pause menu works and the game
goes on, but the hero no longer moves. Player 2 can go on." The log (`online1-nuovo.log`): player 1's hero moves normally to frame
~62100, then from 62160 to the end sits at 69.50 189.61 46.13 in game mode 0, hero state 114 (0x72), camera fixed. No "a scene in the room"
line: it is not a game-mode scene.

### 27.1 The mechanism

- The sequence is an object of the world that holds the hero without a game mode. Novalis's bomber jet (class 688,
  `jet_bomber_update_l1`, `src/game/ovl/novalis_jets.cpp` ~455-505): when "the hero" is in its trigger box (pvar +0x170) it calls
  `hero_set_state_l1(0x72, 0)`, starts the scripted camera at the box +0x174 (`camera_scripted_set_shape`, 0x15f404 = 1) and sets its
  own timer, pvar +0x186 = `frame_scale(0x1fe)`. Each later update counts the timer (`timer_tick_i16`), and at its end it calls
  `hydro_2eac18(0)` (the scripted camera's end), `hero_set_state_l1(0, 1)` (the release), sets the level's bit and retires itself. The
  scripted camera's trigger (class 737, `scripted_camera_trigger_update_l1`, `novalis_mobys.cpp` ~250-330) is the same shape:
  `hero_place(.., 0x72, 1)` at state 1, `hero_enter_idle()` + `hydro_2eac18` at the end of state 2.
- "The hero" in those calls is the context in place, and the moby pass puts there the NEAREST player at each frame (36,
  `moby_update_hook`). The bomber flies along its path while the players walk, so the nearest one changes during its ~510-frame timer.
  When player 2 was nearer at the timer's end, the release (and the camera's end) ran in player 2's context: player 2, who was in
  state 0, got `hero_set_state(0)` again, and player 1 stayed in 0x72. The bomber then retired: nobody was left to release him.
  The hypothesis was right.
- What ties the held hero to his holder: nothing in the hero's block. State 0x72 (`hero_state.cpp` ~1632-1640, the standing family in
  `hero_state_update.cpp` ~2360) only plays the pose and does `hero_hold_release()`, which is about a carried moby (his +0x1414e0
  words), not this hold. The tie is the holder's own script bytes (its state or timer), which are not per player. So it has to be
  remembered here.
- Also seen: the START of such a scene is taken by the nearest player to the moby, not by whoever walks into the box
  (`point_in_box_ref(hero_view().pos, ..)` reads the in-place hero): a player in the box with the other one nearer to the jet does not
  start it. Not changed.

### 27.2 The rule (`players.cpp`: `hold_note`, `State::Hold`)

- Before each moby update, with the previous moby's context still in place: if that update turned the in-place hero's state into 0x72
  (it was not 0x72 before it), the moby is bound to that player (`g.holds`, the moby and the player; not the heroes, their items, jets).
  `nearest_player(m)` returns the bound player for it, so its begin, its timer and its release all run with the same context.
- A hold ends when that player's hero state is not 0x72 any more (read where his bytes are: in place, or in his slot; player 1's in the
  slot of the one in place). A hold is dropped at a level load (`drop_old_level`), when its player is placed again
  (`revive_ctx_from_place`) or rejoins (`players_net_rejoin`); a player who left reads as "not 0x72".
- Deterministic: it reads only the emulated memory and the contexts; no clock, no window. A joining or resynced machine receives the
  holds: `players_net_state` / `players_set_net_state`, appended at the end, `kNetStateVersion` 3 -> 4 (both directions: the two
  machines must run the same build).
- Log lines: `moby 0x.. (class N) put player P's hero in the hold (state 0x72): it runs in that player's context until he is released`
  and `player P's hold by moby 0x.. (class N) released after K frames (state now 0x..)`; `a level load: N hold(s) dropped`,
  `hold of moby .. dropped: player P was placed again`.
- Limits: a hold begun by a hero's own state change (no moby update) is not bound; a release that comes from a DIFFERENT moby than the
  one that held him goes to whoever is nearest to it (none seen on Novalis: the bomber and the trigger release themselves); if the
  holder is retired while the hero is held, nothing frees him (as in the original).

### 27.3 The same class next to it (not changed)

Mobys that put "the hero" in a state from their update and release it later (all: nearest context at each end):
state 0x72 (`hero_set_state(0x72..)` / `hero_place(.., 0x72, ..)`): umbris_lifts.cpp:87, gemlik_lift.cpp:159,288, gaspar_lift.cpp:46,
shared_cam19.cpp:153, veldin_orbit_monitor.cpp:185, veldin_finale_camera_pan.cpp (88, 107, 124: the finale is a shared scene),
blarg_scientist.cpp:138, blarg_tank.cpp:128, aridia_transport_pod.cpp:275,312, rilgar_water_monster.cpp:181 (swallowed: he is lost when
it falls), umbris_director.cpp:156, shared_gold_bolt.cpp:294, novalis_mobys.cpp:270 and novalis_jets.cpp:491 (the two fixed here), the
checks `state == 0x72` of enemies, aridia_sand_shark.cpp:457, gemlik_ship.cpp:469, veldin_finale_*.cpp, screen_effects.cpp:132 (the
fade). All are covered by the rule, since it follows the state, not the moby.
Other states set by an object and held for frames, which the rule does not cover: 0x1e (swingshot.cpp:51, suck_cannon.cpp:877, the
glove / weapon gadgets: the swing and the aim), 0x32 (the ships and turrets: veldin_orbit_ship, pokitaru_jet, gemlik_ship, hoven_turret,
gaspar_turret: the rider is named in the hero's block word `rider_moby`, which `nearest_player` does not read), 0x64 (vendor_screens,
shared_gold_scene, cutscene: game modes, 12.22-12.24), 0x38-0x3a (hydro.cpp), 0x77 / 0x78 (veldin_finale_platforms,
umbris_snagglebeast), 0x3d (umbris_walker), 0x1f (novalis_birdbot), 0x21 (moby_classes.cpp:2473), 0x6b (shared_hoverboard).
The hero's block also names a platform: `platform_moby` / `platform_latch` (`ovl_23.cpp` 860-880: the hero rides the moving platform), and
`rider_moby`; lifts and platforms ask `moby_hero_on_l1(m)` of the in-place hero, so a platform with player 1 on it and player 2 nearer
sees nobody on it. A stateless rule like the jets' ("the player whose block names this moby in `platform_moby` / `rider_moby` is its
player") is the natural next step; it changes the lifts of every level, so it waits for a proof.

### 27.4 The second symptom: player 1's camera at the Vendor's place

Frames 63689-63834: player 2 opened the Vendor at 167.68 137.38 61.49 while player 1 was held. After it player 1's camera sat at
the Vendor's camera position. A consequence of the hold, but through a shared object, not through `vendor_begin` / `cameras_exchange`
(which exchange the camera RECORDS correctly: the camera at 63840, 75.83 186.33 50.93, was player 1's own). The scripted camera
(`camera_scripted_set`) is a camera record that FOLLOWS the pvars +0x80 / +0x90 of the one moby with uid 5, and the Vendor
(`vendor_update.cpp` ~600) writes its own camera there every frame (`uid5_set_pvar_80/90`). That moby is one for the world, not in
a context, so player 1's scripted camera, alive because of the hold, flew to the Vendor's place when the Vendor closed (63840 -> 63960).
Without the hold nobody has a scripted camera and the leak does not show. Fixed on the same occasion while a hold is on: the 32 bytes
are kept when another player's Vendor or scene begins (`vendor_begin`, `scripted_keep`) and put back when it ends
(`vendor_end_check`, `scripted_put_back`; line: "the scripted camera's pvars put back for the held player"); they are in the net state.
Not covered: two players with scripted cameras at once, or a scene of a player with another's scripted camera running and no hold
(a scripted camera is also made by the gadgets' and ships' scenes): the pvars are one set for all.

### 27.5 A test

Novalis is level 1. Single machine, two heroes (not run here): `RAC1_LEVEL=1 RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=pad ...` with the
scripts of `rac1-scratch/net-play/split/` (`aim.sh` shows the pattern: `RAC1_MULTIHERO_P2_PAD="<frame>+<n>:pad:<button>;.."` for player 2's
pad, `RAC1_SIM_EXTRA` for player 1's), player 1 put in the bomber's trigger box with `RAC1_HERO_AT=-1@<frame>,69.5,189.6,47.3` (the
frame the log gives: the hero's pose at 62160) and player 2 sent along the bridge toward the bomber's path so that he is the nearer at
the timer's end (about 510 frames after the start). The proof is in the log: `put player 1's hero in the hold ... (class 688)`, then
`player 1's hold by moby .. released after ~510 frames`, and the `[orig] frame` lines going back from state 114 to 0 for player 1, and
player 2's `state` not set to 0 by it. Before the fix the first line does not exist and player 1 stays at 114.

## 28. The mark of a particle the drawing makes (1 January 2027)

A Wii U and a PC went out of sync on Batalia, in the particles alone (67 checks of one game). The console's share was its own: it left out the
drawing of a step made up beside another, and a part of the game's work is done in there (the port's NETWORK.md). A smaller share is every
machine's.

- **Some particles are made in the drawing.** The draw callbacks of Batalia's three banners (class 671, `bat_class671_draw_l8`: a spark of
  kind 0x2b a step, an ember of kind 0x16 every 16) and of the Snagglebeast's beam on Umbris (class 1106, `umb_class1106_draw_a_l7`: scorch
  marks of kind 0x3a) make them. The update queues the callback by player 1's camera, so every machine makes the same ones.
- **The mark.** Later in the same picture `particles_draw` marks what it drew (+1, bit 0x20), from this machine's camera. The isolation puts that
  bit back after the drawing, but only for the particles there were before it, up to the highest slot in use. A spark in a slot past that one
  kept this machine's mark for its whole life, 135 steps.
- Nothing in the game reads the bit: the games play alike. But the particles are in the session's hash, so a check in those two seconds
  finds them different, and the host's state is sent for nothing.
- **Seen on one PC**: two heroes walking on Batalia, once with player 1's view and once with player 2's, every step's parts written
  (`RAC1_MULTIHERO_PARTS=600-5650`). 136 of the 5051 steps differed, 1244 to 1379. Two copies of the memory at step 1244 differ in two bytes:
  slots 2002 and 2003, +1, sparks of two of the banners.
- **Fix** (`drawn_marks_clear`, `SessionFix::kDrawnMarks`): after the drawing the bit is taken off the particles past the last there was
  before it. The same two runs: 5051 steps of 5051 the same. A rule of the session, off with a 0.9.x player, who keeps the mark.

## 29. A host that goes on without a guest that is late (2 January 2027, off by default)

Until now everybody waits for everybody: a guest whose Wi-Fi stops for a second stops every player's game for a second, and
with a round trip of 200 ms everybody plays at half speed. The engine can let the host go on (rac-engine `docs/online.md`
9.35): it waits for that guest's pad for a short time, completes the tick with a pad made from the last ones, and the guest
plays the ticks it missed as soon as they come, faster than they pass. There is still one world: a tick once completed never
changes, and every machine plays the same ones. This section is the game's part.

`RAC1_NET_GO_ON=<ms>` on the host turns it on (100 is what the engine was measured with); without it nothing changes. Only the
host decides. A guest needs no setting, only a build that says it can catch up (`engine.catch_up` at the handshake, never
required): a guest without it, 0.9.2 for one, is waited for as before.

**The host** (`go_on_step`, `net_play.cpp`, before each tick). It names to the engine the guests it may go on without, and asks
it to wait for all while a level loads and for a second after, since each machine takes its own time there.

**The guest** (`net_play_behind`, `orig_main.cpp`). When the host is ahead, a picture plays up to 8 steps (`RAC1_CATCH_UP`)
instead of one, and only the last is drawn; no pictures in between are made meanwhile, whatever the Frame Rate Cap. The steps
more than the clock asks make no sound of their own (`vsync_unheard`): the sound driver's copy played on alone while they were
missing, and their commands go with the next step's.

**One that never comes back.** When the host is 600 ticks (10 s) past a guest, the engine lets the guest go. In Co-op it leaves
the session and is told why ("Your game fell too far behind the host's"); its game goes on alone and it may join again. In
a room it leaves the room and stays in the session: its game goes on in a room of its own, as for anybody alone on a planet,
and ten seconds later the two rooms become one again (`room_merge`). If the host was left alone, the host is the one that
goes over, after three seconds. From then on the host waits for that guest as before, or a machine that is simply too slow
would enter and fall behind again and again. The stream forgets the guest by itself, so the host tells it (`kMsgClosing`)
with the number of the link it had: without that it stood still in a room nobody played any more.

Two machines on one PC, both asked for 60 steps a second, the host's side:

| | everybody waits | the host goes on after 100 ms |
| --- | --- | --- |
| nothing goes wrong | 60 ticks a second | 60 |
| the guest's network stops for 1 s, every 600 ticks | 54.7; stands still for 0.98 s | 59.3; for 0.13 s; the guest is in step again 0.13 to 0.18 s later |
| for 3 s | not run | 59.4; for 0.12 s; in step again 0.4 to 1.0 s later |
| a round trip of 100 ms | 47.5 | 60 |
| a round trip of 200 ms | 29.9 | 60 |
| the guest's game stops for 12 s | stands still for 13.7 s | for 0.12 s; the guest leaves |

With three machines the third one sees what the host sees: in a room of three, the two others stayed at 60 ticks a second
while one stood still for 12 s, and ten seconds after its game went on it was back in their room. In all of these, and with
a trip to another planet in between, the machines' checksums were the same at every tick compared.
