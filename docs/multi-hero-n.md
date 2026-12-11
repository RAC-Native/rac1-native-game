# RAC1: three and four heroes (design)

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
- Open: `host_input::g_pad_reserved` holds one joystick, player 2's. With pads for players 3 and 4, player 1's pad
  could take theirs when it has no pad of its own. Use the keyboard for player 1 in these runs.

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
