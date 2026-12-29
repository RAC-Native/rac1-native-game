# Two heroes: real multiplayer in RAC1 (design)

Work in progress, for developers. Nothing here changes the game unless a testing switch turns it on.

> Since 2026-12-11 (multiplayer-menus.md 5, U3) the code named here lives in `src/game/net/`: `dev_multi_hero.*` is
> `players.*`, `dev_net_play.*` is `net_play.*`, namespace `rac1::mp`. Functions `dev_multi_hero_<x>` are `players_<x>`,
> `dev_multi_hero()` is `players_frame()`, `dev_net_game_frame` is `net_game_frame`. Older sections keep the old names.

The online lockstep that exists now (`src/game/net/net_play.h`, rac-engine `docs/online.md`) keeps the same game in
step on several machines: one Ratchet, steered by the host's pad or by every pad together. This page designs the next step,
asked for on 2026-12-10: **two Ratchets in one world**, each with its own life, weapons, ammo, bolts and save, each player
seeing their own full screen over the net (and, later, sharing a screen locally). It is written before the code, as the
project's standard asks; each milestone below lands on its own, off by default, with single player unchanged (its RAM hash
the same with the code built in and the switch off).

## 1. What the game assumes

RAC1 was written for one hero, and it says so in fixed addresses:

| What | Where | Notes |
|---|---|---|
| The hero block | 0x13f350 .. 0x141660 (0x2310 bytes) | `hero_view()` (`src/game/hero/hero.h`), read and written at about 14,000 sites in 424 files; `RAC1_HERO=native` keeps it in a host object (`hero_state.h`) |
| The hero's moby | moby 0, the first of the moby array (`*OV(0x15ffd8)`); also the hero block's +0x2080 | four more moby links in the block (+0x964, +0x994, +0x15f0, +0x1620): the weapon, the ship, Clank's... |
| The pad | 0x13c940 (held +0x1a0, pressed +0x1a4, released +0x1a8, the sticks as floats +0x100, a 30-frame history) | filled from the 6-byte packet by `pad_read_packet` (0x266f50) at each mode's start (`overlay_frame`) |
| The inventory | four pieces: 0x13d428 .. 0x13d50c, 0x13dd70 .. 0x13df33, 0x13e520 .. 0x13e547, 0x141ea0 .. 0x141ebf | `inventory.h`; `RAC1_INVENTORY=native` keeps it in a host copy |
| The cameras | the level overlay's camera records, the fixed words 0x166e00 .. 0x167020, the view 0x166dc0 / 0x166fd0 / 0x166dd0 | `cameras.h`; `camera_update` (0x1ed0a8) follows the hero |
| The HUD | `hud_update(1)` reads the hero (health, ammo, bolts) and keeps addresses of some hero fields past a frame | `hero_state.h` lists them (health, race_boost, ...) |
| The modern controls' aim | `AdvancedHostInput` (look, aim, next / previous item) | host-side, `advanced.cpp` |
| Death | the hero's respawn word; `overlay_frame_end` restarts the level when the hero died (0x141401) | in a session (`level.format 3`): a soft reset, no level load (open-engine.md, stage 5) |

One gameplay frame (`gameplay_frame`, 0x297f78, `src/game/ovl/game_frame.cpp`) runs the menus' checks on the pad, then
`moby_updates` (every moby, enemies reading the hero through `hero_view()`), then `hero_frame_update` (0x2070d0), the
particles, `camera_update`, the sound, the lights, `hud_update(1)`. The frame then draws one view, the camera's.

## 2. The approach: player contexts swapped around the hero's stages

Rewriting 14,000 hero sites to take a player index is the end goal (section 6), not the first step. The first step keeps
every site as it is and gives each player a **context**: their own copy of everything section 1 lists as the player's. The
canonical addresses always hold the context of the player being run; the others wait in host memory.

```mermaid
flowchart LR
    M["moby_updates<br/>(enemies see player 1)"] --> H1["hero_frame_update<br/>camera_update<br/>(player 1 in place)"]
    H1 --> S["swap: player 1 out,<br/>player 2 in"]
    S --> H2["hero_frame_update<br/>camera_update<br/>(player 2 in place)"]
    H2 --> B["swap back"]
    B --> R["HUD, end of frame;<br/>draw: the local player's view"]
```

A **swap** copies the canonical bytes of each item into the leaving player's context and the arriving player's context
into the canonical bytes: about 9 KB for the hero, under 1 KB for the inventory, a few KB for the pad and the cameras. It
costs microseconds and, because it is plain copies in a fixed order, it is **deterministic**: two machines running the
lockstep with the same records make the same swaps and stay in step, which the existing desync check (a state hash every
60 frames) proves or disproves. With `RAC1_HERO=native` (and the inventory's, the cameras') the swap runs between a flush
and an import of the host object, or later (section 6) swaps the object's pointer instead of copying.

**The footprint.** What exactly belongs to a player is not only the four blocks above: the hero's code also writes words
elsewhere (its effects, timers, the HUD's counters, the weapons' state). Guessing that list wrong makes the second hero
corrupt the first. So the first milestone is a **measurement**: a probe that journals EE memory around each stage of the
gameplay frame and records every byte each stage changes (section 4, M0). The swap list is built from that report, region
by region, each entry with the reason it is a player's and not the world's.

**The second moby.** The hero is moby 0. Player 2's hero is a second moby made at join time as a copy of moby 0's record
(class, model, animation set; its own place), with its own weapon and attachment mobys copied the same way, and player 2's
hero block's moby links pointing at them. Both mobys are in the array, so both are drawn and both collide; the swap does not
move mobys, only the links.

**Pads.** Each player's pad state is part of their context. In `overlay_frame` the packet is read into the canonical pad
(player 1's, or the one in place); player 2's packet is read into player 2's pad when player 2 is swapped in. Over the net
the packet comes from the N0 record (rac-engine `docs/online-n0.md`: buttons, sticks, next / previous, the quantised look
and aim), one record per player, which `dev_net_play` already exchanges; locally, from a second controller.

## 3. What is shared and what is the player's

| Item | Owner | Notes |
|---|---|---|
| Health, nanotech, deaths, respawn | player | each dies and respawns alone (below) |
| Weapons, ammo, gadgets, items, the selected item, the quick select | player | the inventory's pieces |
| Bolts | player | a pickup goes to whoever touches it (the bolt's own code: open question 7.3) |
| Gold bolts, skill points, planets unlocked, story progress, the level's state (doors, crates, enemies) | world (host) | one world: what one player does, both see |
| The camera and the view | player | each player's screen shows their own camera |
| The HUD | player | drawn for the view being drawn, from that player's context |
| The save | each machine its own | section 5 |

**Death.** In the original a death restarts the level (0x141401). With two heroes that would reset the other player. The
design uses the session's soft reset (open-engine.md, stage 5: back at the checkpoint, no level load), applied to the dying
player only; the level is never reloaded while two heroes play. Until that is wired, a death in a two-hero game puts the
dead player back at the last checkpoint with full health (a host rule, deterministic).

**Enemies.** They read `hero_view()` during `moby_updates`, when player 1 is in place: in the first milestones every enemy
targets player 1 and player 2 is ignored (but can still damage them: their weapons hit mobys). The real rule (each enemy
picks the nearest living player) needs the place where each class reads the hero's position, which the footprint report's
read side and the ported classes' code point to: a `target_hero()` the classes ask, choosing a player and swapping only that
player's position words in. This is the largest open part (7.1).

**The world's moments.** Cutscenes, the Vendor, the ship, level exits and the pause stay the host's: the host's player
triggers them, both machines run them, player 2's hero is parked during a cutscene and follows the host to the next planet
(the guest's game travels with the host's, as the lockstep already does). The lobby's "host can pause" option (decided
2026-12-10) applies.

## 4. Milestones

| | What | Proof |
|---|---|---|
| **M0** | The footprint probe: `RAC1_HERO_FOOTPRINT=<file>` (debug tools) journals four updates of a frame (moby updates, hero, camera, HUD) and writes every byte range each stage changed, how many frames, and the region it is in | the report over a run that visits several planets and hero modes (Clank, the board, the ship); the run's RAM hash unchanged |
| **M1** | Player 2 as a context, locally: `RAC1_MULTIHERO=2` (debug tools) spawns player 2's moby next to Ratchet, runs `hero_frame_update` and `camera_update` twice with the swap, player 2 on the second controller; the screen still shows player 1 | player 2 runs, jumps and shoots; a two-process lockstep run with both heroes shows no desync; a run with the switch off has the reference RAM hash |
| **M2** | Each machine's own screen: the draw uses the local player's camera and HUD (the view swapped in for the drawing only, nothing simulated changes) | two machines over the net, each player full screen, no desync |
| **M3** | Each player's own save and items: at the join the guest sends their save's inventory and stats (a block, as the state transfer does); when the game saves, each machine writes its own player's part into its own card | a guest joins with their own weapons and leaves with what they earned |
| **M4** | The game's rules for two: deaths (soft reset per player), enemies targeting the nearest player, pickups to whoever touches them, cutscenes and level exits | playing a planet through together |
| **M5** | Local split screen (two views in one window); then the native refactor of section 6 | — |

M0 is done (section 9: its run and the swap list it gave). M1 runs and is deterministic (section 10). M2's first part ran
(section 12: the drawing feeds the simulation; a hang over the network, fixed); its fixes are not yet run. The order after it follows what each milestone needs: M1 needs M0's list, M2 needs M1, M3 and M4
are independent of each other.

## 5. Saves

The guest's machine keeps its own memory card. Joining a game takes the guest's **player part** from their own save (their
weapons, ammo, bolts, health upgrades; the list is the save's game block's entries that the footprint and the inventory say
are the player's) and sends it to the host in the join; the host builds player 2's context from it. The **world part**
(planets, gold bolts, story) is the host's. When the host's game saves (a planet change, the menu), each machine writes into
its own slot: the host its normal save; the guest their player part over their own save's, their world part unchanged
(a guest does not gain the host's story progress; a later option may offer "keep the planets you visited"). The format of
the save files does not change.

## 6. The end goal: heroes as values

The swap is a bridge. The native modules already separate storage from view (`hero_state.h`, `inventory_state.h`,
`cameras_state.h`: a host object behind `hero_view()`); the next form gives that object an index: `hero_view()` reads the
current player's object (a pointer swap instead of a copy), then the callers that are about a specific player (the HUD, the
camera, the targeting) take a `PlayerId` (rac-engine N0: player v's view is view v). The EE addresses become an image of
player 0's object only, for the code still on EE memory. This is the same direction as the engine's per-player game state,
and it is what rollback needs too (smaller, per-player state to save).

## 7. Open questions

1. **Enemies' targeting**: where each class reads the hero (position, state, the "seen" checks); how many classes read the
   hero block directly rather than moby 0.
2. **Hero-owned mobys**: the weapons' shots, Clank, the hoverboard and the ship are mobys linked from the block; which of
   them a second hero needs its own copies of, and whether moby 0 being the hero is assumed anywhere (`*OV(0x15ffd8)` is
   "Ratchet" in the SDK's table).
3. **Pickups**: bolts and ammo go to the hero in place; with the swap, a pickup touched by player 2 during `moby_updates`
   would go to player 1.
4. **Sound**: the listener follows the camera; on each machine, its local player's.
5. **The HUD's kept addresses**: fields whose EE address a HUD element keeps past the frame (health, ...) must read the
   drawn player's context.
6. **Determinism of the swap with the native modules**: the flush / import must run at the same point on every machine.

## 8. M0: the footprint probe

`src/_devtools/dev_hero_footprint.cpp`, with `RAC1_HERO_FOOTPRINT=<path>` (`-` for stderr) and the debug tools. Four updates
call a hook at their start and end (`src/game/ovl/frame_stages.h`: `moby_updates`, `hero_frame_update`, `camera_update`,
`hud_update`; a null pointer unless the probe sets it). The hook is in the functions themselves, not in the gameplay frame:
the hero is also updated by a cutscene's frame (`cutscene_update`, game mode 2), the arrival and the Vendor, and the report
counts each stage's calls by game mode. Around each stage the probe begins the EE memory journal (`ee_journal_begin`) and commits it
(`ee_journal_commit`): the byte runs that changed. It counts, per stage and per byte, the frames that changed it, and every
600 game frames rewrites the report: each stage's merged ranges with their size, the most frames any of their bytes changed,
and the region (the hero block and its field offset, the pad, the inventory's pieces, the cameras' fixed words, moby 0, the
other mobys summed up, the scratchpad, the stack). The memory the game sees is the same: the journal only copies pages.

Limits: the journal sees only what changed (a write of the same value is not seen: a long run makes that rare), only
writes through the accessors on the game frames' thread, and only EE memory (run with the native modules off, their
default). It sees no reads: the read side of the footprint (open question 1) needs the ported code.

A run that reaches play: `RAC1_SIM_INPUT=forward` never presses Start, so a headless run stays in a level's arrival
cutscene (game mode 2: the first run, 2026-12-10, called the gameplay frame twice in 1,500 frames, and its hooks were then
only at the gameplay frame's call sites). `shipwalk` skips every cutscene with Start and, from game frame 2340, walks,
turns and jumps; the level changes take it to other planets:

    RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_FRAMES=8000 RAC1_GOTO=3@3600,5@4800,8@6000 \
      RAC1_SIM_INPUT=shipwalk RAC1_HERO_FOOTPRINT=footprint.txt RAC1_RAMHASH=fp.bin ./build/rac1-native

and the same without `RAC1_HERO_FOOTPRINT` (`RAC1_RAMHASH=ref.bin`): the two hash files must be the same.

## 9. M0's run and the swap list v1

The run (2026-12-10, `b675011`, the recipe above, the user's PC): RAC1_RAMHASH identical with and without the probe. The
calls by game mode: the moby updates 3,581 (3,580 in play), the hero 5,893 (3,580 in play, 413 in cutscenes, 1,900 in the
ship's mode 6), the camera 3,586, the HUD 3,581. What each stage changed, merged by region (Veldin's addresses for the
overlay):

| Stage | Region | Bytes changed | How often |
|---|---|---|---|
| hero | the hero block, in places from +0x0 to +0x22c5 | 2,142 of 0x2310 | every call: +0x198 .. +0x1a5, +0x300, +0xaaa, +0xac0 .. +0xcf9 (the posed joints), +0x10b0, +0x11a0, +0x1628 .. +0x162b, +0x21a8 .. +0x21b1 |
| hero | moby 0's record | +0x00 .. +0xff | +0x40 .. +0xaa every call |
| hero | overlay 0x15f424 .. 0x15f42c, 0x173e50 .. 0x173e53, 0x196cc0 .. 0x196f28 | about 0x290 | every call |
| hero | overlay 0x17a680 .. 0x17b38c, a table of 0xb0-byte entries | about 0x500 | up to 2,700 calls |
| hero | overlay 0x184220 .. 0x18429a | 122 | 676 calls |
| hero | overlay 0x186d40 .. 0x187580, 0x18ecc6 .. 0x18fe00 | about 4 KB | up to 238 calls (effects: left shared) |
| hero | main 0x12f4d8 (newlib's random seed) | 4 | 4,684 calls (the world's: left shared) |
| hero | main 0x13e5c0 .. 0x13e980 | about 500 | at most 8 calls (the ship's: left shared, mode 6 only) |
| hero | a level's own data | 17 KB on level 3, 2 KB on Veldin | (the heaps, other mobys' pvars: left shared) |
| camera | overlay 0x166dc0 .. 0x167020 (the view, the fixed words) | 0x260 | 0x167018 every call |
| camera | overlay 0x167290 .. 0x167300, 0x169110 .. 0x169341, 0x173e4c .. 0x173e52 | about 0x2d0 | most calls |
| camera | overlay 0x173ec0 .. 0x173fc0 and 0x174708 + n * 0x800 (7 cameras' blocks, 0x48 each) | 0x300 | 190 calls (a camera change) |
| HUD | overlay 0x15fab8, a table of 0x38-byte entries 0x17dc58 .. 0x17e379 | about 0x60 | 190 calls at most |
| mobys | (every moby; their pvars in a level's data) | | |

The pad was not seen (it is written at the mode's start, outside the four stages) and nothing was counted under the mobys
the hero block links (outside the moby array, or unchanged). The report itself had two faults, fixed after the run: a
hero-block label carried each byte's offset, so no two bytes merged and the 4,000-line cap cut each stage short (the
levels' data, sorted last, mostly); and the place column printed a level's data as "link". The figures above are from
the ranges that were printed.

**The swap list v1** (`src/game/net/players.cpp`, kList), each a range exchanged whole: pad 1 (0x350 bytes), the
hero block, the inventory's four pieces, and the overlay's ranges above that the hero and the camera change every call or
most calls (the 0xb0-byte table, 0x184220, the cameras' words and blocks). Left shared, and why: the random seed (one world:
a second hero's draws come from the same sequence, which stays deterministic), the effects' buffers (two heroes' effects in
one pool), the ship's words (mode 6, where player 2 waits), the levels' own data (the other mobys' and the heaps'). The HUD
stays player 1's until M2. Moby 0 is not in the list: its record is exchanged with player 2's moby's.

## 10. M1: player 2 as a context

`src/game/net/players.h`, `RAC1_MULTIHERO=2` with the debug tools. In play (game mode 0), once per gameplay frame
after player 1's camera (`frame_extra_heroes`, `frame_stages.h`): player 2's context is exchanged in (the swap list, then
moby 0's record with player 2's moby's), player 2's packet is read into the pad (`pad_read_packet`), `hero_frame_update`
and `camera_update` run, and the exchange is made again. Player 2 is placed when a level's play starts (a free moby slot
filled from moby 0's record, its own pvars a copy of moby 0's; the hero block a copy of player 1's, 1.5 units aside; the
inventory a copy of player 1's the first time, then kept).

Player 2's pad: `RAC1_MULTIHERO_P2=idle` (none, the default), `mirror` (player 1's packet) or `pad[:<n>]` (a gamepad; the
host's pad 1 leaves that joystick out, `host_input::g_pad_reserved`, so the keyboard drives player 1; since multi-hero-n.md 12.25 a mask, `g_pads_reserved`, one bit per extra player's pad).

Expected limits of this first form (what the next milestones fix): the screen and the HUD are player 1's; the enemies
target player 1; the weapon's and the other linked mobys are shared; the modern controls' look and aim are player 1's;
moby 0's record is exchanged as a whole, so anything that keeps the address of moby 0 sees player 2 during its update
(intended), and anything that keeps player 2's moby's address sees player 1 then.

Runs to make (the user's PC):

    # a: the switch off, the reference hash: must equal a run of the commit before
    RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_FRAMES=4000 RAC1_SIM_INPUT=shipwalk RAC1_RAMHASH=ref.bin ./build/rac1-native
    # b: player 2 mirroring player 1: two heroes walking side by side; [multihero] lines
    RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_FRAMES=4000 RAC1_SIM_INPUT=shipwalk RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=mirror \
      RAC1_RAMHASH=mh1.bin ./build/rac1-native
    # c: b again: mh2.bin must equal mh1.bin (determinism)
    # d: in a window, the keyboard for player 1 and a gamepad for player 2
    RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=pad ./build/rac1-native --debug-tools

**The first runs (2026-12-10, `3954480`, the user's PC):** (a) the switch off: the RAM hash identical to the run built from
`b675011`; (b) player 2 mirroring: no crash, player 2 placed on Veldin and run every gameplay frame (none waited, no spawn
refused); placed again twice between frames 2,400 and 3,600, on the same level (level loads, most likely player 1's deaths: a death restarts the
level with a level setup, `overlay_frame_end`; the log lines now name the frame, the loads and both players' health to
tell); its run count passed the game frames (3,627 at frame 3,600: a game frame that ran long runs a second gameplay frame,
`overlay_frame_end`); (c) the same run twice: identical RAM hashes, so the two heroes are deterministic. The windowed try
with a gamepad is with the user.

## 11. M2, first part: each player's view, the mobys near player 2, two heroes over the network

**Player 2's view.** `render_frame` (called by `render_frame_gate`) is the fifth testing stage (`FrameStage::Render`). With
`RAC1_MULTIHERO_VIEW=2` the cameras' ranges of the swap list are exchanged in around it, so the drawing uses player 2's
camera, and back after; the simulation runs as before. The HUD is still player 1's (it is built in `hud_update`, inside the
simulation: the next part).

**The mobys near player 2.** The moby updates only update the mobys within their draw distance of the camera
(`moby_visible_queue`, 0x250768: the place 0x166dc0). With player 1's camera alone, the enemies and platforms near player 2
froze when player 1 was far. `g_extra_view_centre` (`frame_stages.h`) adds places the same test accepts; after player 2's
update the tool sets player 2's camera place there. The place is part of the simulated state (player 2's context), so every
machine computes the same set. With no extra place (single player) the test is the original's.

**Over the network.** The lobby's Driver has a third value, "two heroes" (`NetDriver::kHeroes`, setting byte 2;
`RAC1_NET_AUTO_DRIVER=heroes`): slot 0's record drives player 1 (with the PC actions), slot 1's buttons and sticks drive
player 2 (`dev_multi_hero_net_packet`); each machine turns player 2 on before the first played frame
(`dev_multi_hero_net`) and draws its own player's view (the host player 1, the guest player 2).

**The desync check and the views.** The check hashes the whole 32 MB. The drawing writes EE memory (its packets, and
whatever else `render_frame` keeps), and two machines drawing different views write different bytes, so the check may
report a desync that is only the drawing. Two local runs tell: the same run with `RAC1_MULTIHERO_VIEW=1` and `=2` (equal
RAM hashes: the drawing's writes do not depend on the view), and the footprint probe's Render stage, which lists what the
drawing changes. What the drawing writes that the simulation never reads then leaves the hash (a sim-only hash), and anything it writes that the simulation reads is a real divergence to fix.

Runs to make (the user's PC):

    # e: the switch off: the reference hash unchanged (the moby test and the Render stage are built in)
    RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_FRAMES=4000 RAC1_SIM_INPUT=shipwalk RAC1_RAMHASH=ref.bin ./build/rac1-native
    # f, g: two heroes, view 1 and view 2: do the hashes differ (the drawing's writes depend on the view)?
    RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_FRAMES=4000 RAC1_SIM_INPUT=shipwalk RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=mirror \
      RAC1_MULTIHERO_VIEW=1 RAC1_RAMHASH=v1.bin ./build/rac1-native          (and VIEW=2 into v2.bin; ramhash_diff.py v1.bin v2.bin)
    # h: f with RAC1_HERO_FOOTPRINT=render.txt and VIEW=2: the Render stage's section
    # i: the scripted network run with RAC1_NET_AUTO_DRIVER=heroes on the host (README's recipe): desyncs, [multihero] lines

## 12. M2's runs: the drawing feeds the simulation

The runs (2026-12-10, `49aaf20`, the user's PC): (e) the switch off: the reference hash unchanged. (f, g) two heroes drawn
from player 1's and from player 2's view: 3,978 of 3,999 frames differ from frame 21 (the overlay's pages 0x15f000,
0x160000, 0x16c000, 0x1bc000 .. 0x1bd000, 0x1e0000 and the level's 0x4b4000 .. 0x4c1000 most often). (h) the probe on
changes nothing; its Render stage (3,578 calls, play only): about 1.2 MB of a level's data (the packets), 10.7 KB of the
overlay, 24 KB of other mobys' records, and two words that matter: **newlib's random seed** (`*0x12f76c + 0x58`, every
call: `render_frame` draws random numbers) and **moby 0's +0x31** (the flag `moby_visible_queue` reads: update whatever
the distance). (i) over the network with two heroes: no desync and the same RAM for 1,868 frames, then both machines hung
at the first frame after player 2 was placed on Novalis: `moby_pose_matrices_masked` looped on player 2's moby's +0x64 list
(the pose overrides), which had become cyclic.

What follows:

- **The hang.** The pose-override nodes linked from the hero moby's +0x64 are entries of the hero's effect table, 31 of
  0xb0 bytes from 0x17a680 (`hero_update.cpp` resets them); the swap list held only the part M0 saw written
  (to 0x17b390), so the two heroes' lists crossed in the rest. The whole table is now in the list.
- **The drawing's writes the simulation reads.** Different views draw different random numbers, so the two machines'
  random sequences part, and with them the simulation. With isolate on (by itself over the network, or
  `RAC1_MULTIHERO_ISOLATE=1`) the seed and every moby's +0x31 are saved before the drawing and put back after it, on every
  machine: the simulation sees no drawing. (Single player is unchanged: nothing of this runs.)
- **The desync check's hash.** The whole 32 MB cannot match across different views (the packets). With two heroes over the
  network the check uses `dev_multi_hero_sim_hash`: the swap list's fixed ranges, player 2's context, the random seed, every
  moby's record and the spawned mobys' pvars. Its blind spots: the overlay's data and the rest of a level's. If the drawing
  writes other words of the moby records (24 KB in the run: their offsets are now in the probe's report), they must leave
  the hash or be put back too.
- The probe now counts the other mobys' bytes and the pvars' by offset in each stage's header.

Runs to make next (the user's PC): f and g again with `RAC1_MULTIHERO_ISOLATE=1` (their `[multihero]` lines' sim hash
must be the same at each report), h again (the Render stage's moby offsets), and i again (no hang, no desync).

**The reruns (940e9e5):** (f, g) with isolate the sim hash matched at every report while the views differed, so the
drawing no longer feeds the simulation; (h) the drawing writes the other mobys' +0x31 (149,467 bytes), +0x20 (3) and
+0xbc (2), and no pvars; (i) over the network the sim hashes matched (no desync) until player 2 was placed after a level
reload on Novalis, and both machines hung again, this time in **player 1's** update: player 1's slot 3 second moby
(+0x1070 + 3 * 0x50 + 0x24) named player 2's moby. Player 2's moby had been spawned into the first free slot, a slot
player 1's hero block still named (an item moby the hero keeps and respawns in place). The fix (`place`): player 2's
moby, and copies of player 1's live item mobys (the seven slots' three moby words, the five links, the Suck Cannon's ten),
are spawned into free slots none of those words name (they are marked busy for the spawn and given back); player 2's hero
block, and each copy's own words, name the copies. So each hero owns its items. A dead item moby player 1 names is not
copied: both heroes still name it (open).

**The reruns (d604d08):** (j) locally, player 2 placed on Novalis after a level change: no hang, four items copied each
time. (i) over the network: no hang, but the sim hashes part from player 2's first frame on Novalis (equal to frame
1,800, different at 2,400; the RAM from frame 2,268), with and without isolate, while locally two views keep the same sim
hash. What differs between the machines is the view (the host draws player 1's, the guest player 2's), so the drawing
still writes something the simulation reads on Novalis that the Veldin runs did not show. Two changes (`d604d08`'s
successor): isolate now saves every moby record and the spawned pvars before the drawing and puts back each byte the
drawing changed (counted by offset in the 600-frame lines), not only +0x31; and the `[multihero] parts` lines print the
sim hash in parts (each swap range of each player, the seed, the mobys in 32 groups, the pvars) for player 2's first 30
frames and every 60 to 600, and at each desync, keyed by player 2's frames since its placing, so the two machines' logs
show which part parts first.

**The reruns (d80b4d7):** it is the view, not the network: locally on Novalis, views 1 and 2 with isolate part at player
2's second frame, in the mobys 592 .. 628 first, then 259 .. 295, then the seed and the heroes, while the bytes put back
were only +0x20 and +0x31. So the drawing feeds the simulation through more than the moby records: most likely the posed
joints (the drawing poses the mobys it draws; attachments and the hero's items read those joints in the simulation) and
the scratchpad. Putting back words one by one cannot cover that.

**The change (after `d80b4d7`):** every machine draws player 1's view, as single player does, so the simulation sees the
same drawing everywhere. A machine that shows player 2 draws a second time, player 2's cameras exchanged in, under the EE
journal's frame layer (`ee_frame_journal_start` / `cut`: each page saved at its first access; the classic journal stays
free for the drawing's own begin / restore pairs); that drawing's packets are the ones displayed. At the next pass, after
the packets are kicked to the display (`frame_after_display`, in `overlay_frame` after `packet_call_display`), each byte
the second drawing changed that nothing changed since is put back, the scratchpad too: the simulation never sees it.
Isolate is off by default now (`RAC1_MULTIHERO_ISOLATE=1` keeps it for tests). Costs: a second drawing on the machines
that show player 2; open: the modern renderer may collect both drawings in one frame (a windowed check).

## 13. Where M2 stands: the drawing feeds the simulation

The runs of `7c4aaa6` (2026-12-10): (e) the switch off: the reference unchanged; (k) view 1: fine; view 2: a hang at
player 2's first frame, on Veldin too: the modern renderer's world scene worker (asynchronous, `mrp_world_renderer.cpp`)
spun in the particles' VU1 program while the main thread waited for it: it reads EE memory after the game frame, while
the second drawing's packets and their undo changed under it, or the second drawing in one frame chained the particles'
packets twice; (i) over the network: no hang (headless), but the machines part from player 2's first frame (the logged
hashes are taken before the undo, so they see the second drawing too).

So drawing a second view inside the same EE memory collides with the renderer's own pipelining, and the simplest
determinism (every machine draws only its own view) fails because the drawing writes what the simulation reads. The
known paths: newlib's random seed (render_frame draws random numbers), the mobys' +0x31 and +0x20, and, from the Novalis
runs, more (most likely the posed joints the drawing writes and the attachments read, and the scratchpad).

What is done meanwhile: over the network every machine shows player 1's view (the guest steers player 2 but sees player
1's camera) unless `RAC1_MULTIHERO_NET_VIEW=own` (testing); locally `RAC1_MULTIHERO_VIEW=2` stays as it is (testing; it
hangs with the modern renderer's worker).

The plan, in order:

1. **Find every reader.** The footprint report's Render stage becomes a bridge guard ranges file
   (`tools/bridge/footprint_ranges.py`); the same deterministic run with `RAC1_BRIDGE_GUARD=census` counts, per calling
   function, the reads of the bytes the drawing changed; `tools/bridge/guard_report.py` names them. A reader outside the
   drawing's own code is a path from the drawing into the simulation.
2. **Cut each path** at its reader, so that the simulation computes what it needs itself (its own random sequence, the
   joints it reads posed by the simulation, the flag kept apart): the simulation then no longer depends on what was drawn,
   and each machine draws only its own view, once. This is the right fix and also what rollback needs (a resimulated frame
   must not depend on a drawing).
3. Then the HUD per player (M2's second part).

Recipe for step 1 (the user's PC; the same build; Novalis, where the views part):

    # the drawing's bytes on Novalis (view 1: the drawing every machine makes)
    RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_FRAMES=5000 RAC1_SIM_INPUT=shipwalk RAC1_GOTO=1@2600 RAC1_MULTIHERO=2 \
      RAC1_MULTIHERO_P2=mirror RAC1_HERO_FOOTPRINT=fp_novalis.txt ./build/rac1-native
    tools/bridge/footprint_ranges.py fp_novalis.txt --level 1 > render_ranges.txt
    # the same run, counted
    RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_FRAMES=5000 RAC1_SIM_INPUT=shipwalk RAC1_GOTO=1@2600 RAC1_MULTIHERO=2 \
      RAC1_MULTIHERO_P2=mirror RAC1_BRIDGE_GUARD=census:render_census.bin RAC1_BRIDGE_RANGES=render_ranges.txt ./build/rac1-native
    tools/bridge/guard_report.py census render_census.bin --binary build/rac1-native

The run of `443bcca` (2026-12-10): (i) over the network, every machine showing player 1's view: all parts equal on the
40 logged frames of player 2, the sim hashes equal (600 `47a6bfa74ba8a2b0` ... 2400 `ded7c9a9f17ccba9`), no desync, the
RAM hash equal over 2,599 frames; windowed on Vulkan, 75 s, player 2 ran 1,333 frames, no desync, no hang. So two heroes
over the network work as long as every machine draws the same view; step 1's census is running.

## 14. M3: each player's own part; M2's HUD per player

**The player part** (format R1PP v1, `src/game/net/players.cpp`): what belongs to a player and goes home with
them: the four pieces of the inventory (sections 1-4: the weapons, their ammo, the gadgets and items), the bolts
(0x15ed98, section 5) and the health's most (0x15eda0, section 6). Layout: `"R1PP"`, u16 version, u16 section count,
then per section u16 id, u32 size, the bytes (little endian). A reader skips the sections it does not know and keeps
its own value for one it lacks or whose size differs, so the format can grow without breaking older peers. World
progress (gold bolts, planets, the story) is not in it: it stays the host's.

**Flow.**

- Player 2's part ranges are kept across levels once made (they are no longer copied from player 1 at each level).
  The first placement takes them from the given part, if any, else from player 1's copy as before.
- Locally `RAC1_MULTIHERO_PLAYER_FILE=<file>`: player 2 starts from that file if it exists, and its part is written
  there (through a temporary file) every 600 frames.
- Over the network (Driver "two heroes"): the guest appends its own game's part (its bytes in place before the state
  transfer: its loaded save's weapons, bolts, health) to the hashes it sends; the guest and the host both give it to
  player 2, who is placed after the transfer, at the same frame on both. The guest writes player 2's part to
  `RAC1_MULTIHERO_PLAYER_FILE` every 600 frames and when the network game stops.
- Taking it home: `RAC1_PLAYER_PART_APPLY=<file>` writes a part over the own player once in play (the hero alive); the
  game's next save keeps it on the guest's own card. The save files are never written by these tools.

Limits now: the guest's part is taken once, at the join (a guest that joins with the multi hero already placed keeps
the place it had); with more guests only the last one's part is used (player 2 is one); pickups go to whoever's
context is in place when the pickup runs (M4).

**The HUD per player**: `RAC1_MULTIHERO_HUD=2` exchanges player 2's part and hero block in around `hud_update`, so the
HUD shows player 2's health, weapons and bolts with player 1's view. It needs no second drawing. Over the network
`RAC1_MULTIHERO_HUD=own` (testing) has the guest draw player 2's HUD; it is not the default because `hud_update` keeps its
own counters (0x15fab8 and the table at 0x17dc58, section 9), which would then differ between the machines. Whether the
simulation reads them is a question for the census (section 13); if nothing does, they leave the sim hash and `own`
becomes the default.

Runs asked (the user's PC):

    # (m) local HUD of player 2: the HUD shows player 2's numbers; RAMHASH with RAC1_MULTIHERO unset = reference
    RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=mirror RAC1_MULTIHERO_HUD=2 ./build/rac1-native
    # (n) round trip: player 2 writes p2.r1pp; a second run starts player 2 from it; then the part applied to player 1
    RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_FRAMES=3000 RAC1_SIM_INPUT=shipwalk RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=mirror \
      RAC1_MULTIHERO_PLAYER_FILE=p2.r1pp ./build/rac1-native
    RAC1_PLAYER_PART_APPLY=p2.r1pp ./build/rac1-native   # then save, reload: the bolts and weapons kept
    # (o) the scripted network run (README's recipe) with RAC1_NET_AUTO_DRIVER=heroes on the host and
    #     RAC1_MULTIHERO_PLAYER_FILE=p2.r1pp on the guest, the guest loading a different save: 0 desync, player 2 starts
    #     with the guest's weapons and bolts ("[multihero] player 2 will start from the guest's own part" on both), the
    #     guest's p2.r1pp written at the end

## 15. The census of the drawing's readers, and its sharper second form

The census of step 1 (section 13; run on `443bcca`, Novalis, 5,300 frames, 11,892 ranges from the footprint's Render
stage; 520 million accesses) counts every access to the bytes the drawing writes, by function. Almost all of it is the
drawing itself: the packet builders, the posing for the drawing (`pose`, `moby_pose_matrices`, `moby_joints`), the sky,
the shadows, the modern renderer's captures (`mrpw::scene_capture`), Novalis's strips and water. The rows that are not the
drawing:

| Reader | Range | What it most likely is |
|---|---|---|
| `libc_rand` (R and W 925k) | the base data | newlib's seed, shared by the drawing and the simulation (known since section 12) |
| `bolt_update`, `smoke_vent_update`, `wisp_init_*`, `spin_timers_update`, `zones_from_camera`, `moby_anim_lerp_slots_validate`, `sparkle_add` | the overlay's data | updates reading or writing words the drawing writes (the view's matrices, `render_view_setup`, and the drawing's per-moby words); a read here is a path if the word read was last written by the drawing |
| `moby_visible_queue`, `moby_chain_point_v`, `moby_chain_world_one_v`, `moby_pose_blend`, `moby_pose_capture` | the scratchpad and the overlay | the moby updates' posing and attachment points: the joints the drawing poses for the visible mobys only (the view decides which), read by the attachments in the next update |
| `collide_detail::l3`, `closest_on_segment`, `capsule_collide_v`, `lerp_vertex` | the scratchpad | the collision routines' scratch: a path only if they read scratchpad words before writing them |
| `gameplay_load`, `level_setup_body`, `wad_decompress`, `armor_load`, `hero_init`, `tie_class_register`, ... | everywhere | the level's load (one frame, under the load barrier): not a path between frames |

The census cannot tell the two cases apart that matter: a function that reads a byte the drawing wrote last (a path)
and one that writes the byte first and then reads its own value (no path; the scratchpad's users, all of them). So the
second form, `RAC1_BRIDGE_TAINT=1` (`src/game/bridge/guard.{h,cpp}`): each byte in the guard's ranges is marked when the
drawing (`render_frame`, set in `render_frame_gate`) writes it and unmarked when anything else writes it; the guard then
sees only the reads outside the drawing of marked bytes. Its census is the list of paths, with nothing else in it. It
changes nothing in the game's memory (host words only), and off it is one test in the guard's slow path.

Recipe (the user's PC, the same ranges file as run B):

    RAC1_HEADLESS=1 RAC1_NO_MOVIES=1 RAC1_FRAMES=5000 RAC1_SIM_INPUT=shipwalk RAC1_GOTO=1@2600 RAC1_MULTIHERO=2 \
      RAC1_MULTIHERO_P2=mirror RAC1_BRIDGE_GUARD=census:taint_census.bin RAC1_BRIDGE_RANGES=render_ranges.txt \
      RAC1_BRIDGE_TAINT=1 ./build/rac1-native
    tools/bridge/guard_report.py census taint_census.bin --binary build/rac1-native

Each row is then a reader to cut (section 13, step 2). The expected ones: `libc_rand` (fix: the drawing gets its own
seed, swapped in around `render_frame`), the moby updates reading joints the drawing posed (fix: the simulation poses
what it reads itself, for every moby an attachment reads, whatever is visible), the words the view setup writes (fix: the
simulation's copy of the camera's matrices, from the camera update instead of the drawing).

## 16. The taint census's result, and M3's first runs

**The taint census** (`6e8c757`, the same run as section 15's census; 4.5 million reads of bytes the drawing wrote last,
outside `render_frame`). Most of what is left is still drawing, done outside `render_frame`:

- The modern renderer's captures and its world worker (`capture`, `mrpw::scene_capture`, `scan_world`, `gif_ad`,
  `parts_noted`, `copy_at`).
- `view_matrix_live`, the host view's matrix from 0x166c80.
- The display and its packets (`packet_call_display`, `packet_call_151b60`, the `world_*_end` calls).
- The packet cursor 0x1611c0's users: `sub_002a0ba8`, `sub_00201040`, `sub_002a0858`, `sub_00200fd8`, `sub_001fa050`,
  `screen_fade`.
- The HUD's and the text's sprites: `card_sprite`, `card_frame`, `glyph_sprite`.

These read what was drawn in order to draw more. They are a path only into the drawing's own state, which the sim hash
should leave out. The rest:

| Reader | Reads | Reading |
|---|---|---|
| `libc_rand` (2,585) | the seed | the shared random sequence: a real path (the drawing's own seed cuts it) |
| `moby_pose_matrices_masked`, `pos_rec`, `key_q`, `pose_blend_list`, `moby_pose_matrices`, `moby_pose_blend`, `moby_pose_capture`, `moby_visible_queue` | the scratchpad | the original's four-at-a-time loops read past what was DMAed (a joint count not a multiple of 4, `pose_blend_list`'s dummy entry 0x70001e00) and write the garbage to joint slots past the class's count, which nothing in the simulation reads; this makes the scratchpad differ, but it is not a path (to be confirmed by leaving the scratchpad out of the sim hash) |
| `bolt_update` (R 32, P 31), `spin_timers_update` (419), `zones_from_camera`'s lambda (180), `sparkle_add` (7, P 6) | the overlay's data | real paths, small; each read next |

Not seen by the taint: the moby records read through host pointers (`M()`), which section 12's runs point at (the mobys'
+0x20 / +0x31 / +0xbc). The next local check is the same pair of runs as (f) and (g) (views 1 and 2), with the
drawing's own seed, without the scratchpad and the packet buffers in the sim hash. If the hashes are then equal, the
paths are cut; if not, the host-pointer readers are next.

**M3's runs** (`cb56662`):

- (m) Switch off: the reference hash is unchanged. Player 2 starts from the part file locally.
- (n) The part file was written and applied (the bolts kept to the end of the run). The save step failed because
  `RAC1_SESSION_SAVE_AT` needs the session memory (`RAC1_SESSION_MEM=1`) for the save's image. The rerun needs it.
- (o) Over the network, with the guest on its own save: both machines took the guest's part, but the machines part from
  the first played frame. The RAM hash differs at the transfer's frame itself on 3 pages (0x137000, 0x13e000, 0x151000),
  although the state hash checked after the transfer was the host's. So something the guest keeps outside EE memory,
  most likely from its own save (the session load's last steps, or the port's save items), writes those pages in the
  first frame. Next step: dumps of both machines at that frame (`RAC1_RAMDUMP`), and the bytes compared.
- `RAC1_MULTIHERO_HUD` and `RAC1_MULTIHERO_PLAYER_FILE` were read only with `RAC1_MULTIHERO=2` set, so a network guest
  ignored them (no `own` HUD, no file written). Fixed: they are now read on their own.

**Which words the small readers read.** The census names the readers but not the words. `RAC1_BRIDGE_TAINT=2` prints
each marked word's first read outside the drawing with its call stack, and `tools/bridge/taint_symbolize.py` groups the
words by the reading function. Recipe: section 15's run with `RAC1_BRIDGE_TAINT=2 2> taint.log`, then
`tools/bridge/taint_symbolize.py taint.log --binary build/rac1-native > taint_reads.txt`.

## 17. The guest's own save: the sound driver's state

Run (o) again on `8645627` (`o_report.txt`): the guest loaded slot 3 (`RAC1_SESSION_LOAD_AT=200:3`), the host went to
Novalis directly. After the transfer, the machines' dumps at frame 2200 differ in 31 bytes, all of them written by the
sound driver (the IOP) into EE memory:

- the 989snd command replies, 0x137280 onward (`snd989.cpp`'s REPLIES);
- the dialog stream's state, 0x151720..0x15172c (`gemlik_qwark.cpp`, `blarg_countdown.cpp`).

The IOP's state is outside EE memory: the banks it loaded, the sounds playing, its handle counter, its clocks, its
random numbers. The transfer does not carry it. Two machines that came to the same EE memory by different paths (here
the guest's save load, a level entered twice) get different answers from their IOPs to the same commands, and the game
reads them.

The fix (`snd989_iop_net_table` / `snd989_iop_net_reset`, `runtime/iop/snd989_iop.h`):

- The host sends its IOP's bank table with the transfer's end (`kMsgDone`'s tail): each bank's handle and the hash of
  its bytes, and the next handle.
- Each machine then resets its IOP at the same frame, the host after the transfer and the guest after applying it.
  Each bank of the table is taken under the host's handle, found among this machine's banks by its bytes; this
  machine's other banks are unloaded. Every sound, voice and stream is stopped, the handles and clocks start again, and
  the driver's random numbers start from srand(1). The host's mirror (what is heard) gets the same reset through its
  record.
- A bank the host has and the guest has not is refused, with a message.
- The rac1 additions to OpenGOAL's 989snd (`third_party/989snd`, marked "rac1") are `Player::NetReset`,
  `Synth::DropVoices` and `RandResetGame`.

What the players notice: the sounds playing at the join stop, both machines at once. The game then starts its own
again (music and ambience, through its usual commands).

This holds for every driver, not only two heroes: any network game whose guest came by another path needed it.

**The taint, again** (`80e35d7`, `taint_reads.txt`): no function of the simulation is among the readers. All the
readers left are the modern renderer's (`mrp_chain_start`, `scene_capture`, its scene worker), reading the frame's EE
memory after `render_frame`, on the main thread and on the worker's. Two changes for this:

- The taint now counts only the game frames' thread (the one `render_frame_gate` runs on).
- Each `[taint]` line is one write, so other threads' lines are not cut into it. `taint_symbolize.py` skips a line
  that is cut anyway.

So the drawing's path into the simulation goes through no EE word the guard sees, apart from the seed
(`RAC1_MULTIHERO_ISOLATE` restores it). What is left are host-side states that the drawing changes. The next step tests
one drawing per machine directly.

## 18. One drawing per machine: each player's own camera

The user saw both windows follow player 1 (the default since section 13). Sections 15 to 17 found no EE word that the
simulation reads from the drawing, apart from the seed and the moby records' flags that `RAC1_MULTIHERO_ISOLATE`
already puts back. So `RAC1_MULTIHERO_NET_VIEW=own` now draws once per machine instead of twice:

- On the machine of player 2, player 2's cameras are exchanged in around `render_frame` (the Render stage) and around
  the host's own reading of the frame for the picture (`prepare` / `draw` in the main loop: the new hook
  `frame_view_swap`, `frame_stages.h`, placed like the title's view swap). The machine of player 1 draws as before.
- On every machine, whichever view it draws, the same isolation: the seed and the moby records put back after the
  drawing (isolate on), and the camera ranges' bytes as they were before the drawing (its writes into them dropped).
  The simulation then never depends on which view was drawn, as far as EE memory goes.
- No second drawing, no journal: the hang of section 13 (the modern renderer's worker and a second drawing) cannot
  occur.

The log line `[multihero] the network drives player 2; this machine draws player N's view (one drawing), player M's HUD`
says what each machine does.

Runs asked: (p) the scripted network run with `RAC1_NET_AUTO_DRIVER=heroes` on the host and
`RAC1_MULTIHERO_NET_VIEW=own RAC1_MULTIHERO_HUD=own` on the guest, the guest on its own save as in (o): 0 desync (with
section 17's sound reset); (q) the same windowed, each window following its own player. If (p) parts, the
`[multihero] parts` lines give the first part, and the drawing's path is in host state, not in EE memory.

## 19. Runs of section 18: the sound fix holds, the own view still leaks, a join that hangs

The runs of `deea02c` (`pq_report.txt`):

- (p0) The sound reset alone: no desync, every part equal.
- (ph) `HUD=own` alone: no desync, every part equal.
- (pv) and (p), `NET_VIEW=own`: the machines part one frame after player 2 is placed. The first difference is only in
  the moby records; the seed differs from the next frames on.
- (q) Each window follows its own player, but the simulations drift apart.
- A new hang: a join during the level's start froze both machines in `cutscene_start`. It waits for its dialog stream
  (0x15172a == 3), which the sound reset had stopped.

**The leak: the drawn view.** `render_view_setup` writes the view block in `render_frame`, and the block stays in EE
memory after the frame: the view and projection matrices at 0x166c80..0x166dc0, the rows and the camera at
0x16ccc0..0x16cd00. The simulation reads it. `point_on_screen` (0x2002e0) tests points against the last drawn view,
and about forty callers use it (effects, enemies, pickups: nanotech, smoke vents, weapon effects, `moby_classes`). It
reads through a host pointer (`V()`), which the guard counts at most once, so the taint missed it.

With one drawing per machine, the machine showing player 2 left player 2's view there. The fix: after player 2's
drawing, that block is set back to player 1's. `render_view_setup` runs under player 1's camera, giving the same bytes
player 1's drawing leaves on the other machines. Player 2's block is kept and exchanged in with the cameras only for
the host's picture (`frame_view_swap`).

"On screen" in the game's logic thus means on player 1's screen, on every machine. Whether something two players see
should count for either player is an M4 rule (section 5's table).

**The hang: the join waits for a quiet frame.** The host sends the state only at a frame in play (game mode 0) with
the dialog stream idle: 0x151720 0 and 0x1516ec -1, the test `gemlik_qwark.cpp` makes. Until then it plays on alone,
since the guests' hashes are compared with its pages when it serves. The sound reset then stops nothing the game waits
for. Music and ambience are stopped and started again by the game.

## 20. Runs of section 19, and the join made one moment

The runs of `123ca33` (`pq2_report.txt`):

- (p0) and the windowed `heroes` are clean.
- (p), (pv) and the windowed `heroes-own` still part.
- The quiet-frame wait put a problem in sight: the host played on alone 67 frames before serving, and player 2 was
  turned on at the session's start, so the host placed player 2 alone while it waited. The guest placed its own copy
  at its first played frame (logged as "game frame 0": the multi hero's frame counter was set only while it was on).
  The machines' game frame numbers differ from then on (host 2269, guest 2200 at the same tick), so no RAM hash frame
  pairs.
- A join during the level load (`AT=400`) still hung. The guest, on the other level, was removed. The host, with no
  guest left, still reset its sound driver, which stopped the stream its cutscene waits for.

What changed (`dev_net_play.cpp`, `dev_multi_hero.cpp`):

- **One moment for every machine.** Player 2 is turned on when the game starts together (`enter_playing`: the host
  after serving, the guest after applying), so both place it at the same tick. Each machine logs
  `[net] tick 0 is this machine's game frame N`, the offset that pairs their frame numbers.
- **Dumps by tick.** `RAC1_NET_DUMP_TICKS=<tick>[,<tick>...]:<prefix>` writes EE RAM and the scratchpad, as they are
  after each of those ticks, to `<prefix><tick>.bin` on each machine. That is the same moment on every machine; compare
  them with `cmp -l`.
- **Both sides wait for a quiet frame.** The guest sends its hashes only at a quiet frame too (in play, the dialog
  stream idle), playing on alone until then. While its guests have not all asked, the host plays on alone instead of
  holding its frames.
- **Another level: ask again.** A guest on another level is told to ask again later (`kMsgRetry`, new message type)
  instead of being removed. It plays on alone for half a second and asks again, at most 120 times (about a minute)
  before it is refused. When any guest is told to retry, no guest's state goes over that frame.
- **No guest, no reset.** With no guest left (each refused), the host does not reset its sound driver.

The own view still parts. The next candidate is the joints the drawing poses: the original game poses only the mobys
it draws, and attachments (a weapon's muzzle, a hand) read those joints in the next update. Two views pose two
different sets. The dumps by tick will say which bytes differ first.

## 21. The dumps by tick: the isolation was on one machine only

The runs of `2c2496b` (`pv_report.txt`):

- (p0), the windowed `heroes` and the control (c0) are clean. Both machines place player 2 at the same tick.
- In c0's dumps two bytes differ at every tick: 0x15ed41 and 0x15ed51. These are the main loop's cycle counters
  (`overlay_frame` adds `host_rcnt1()` to 0x15ed40), which are host time and not part of the simulation.
- The "session ended: timeout" lines are the host process ending at `RAC1_FRAMES` before the guest.
- The join during the load (`AT=400`) now starts normally. Its desyncs come from `NET_VIEW=own` on its guest.
- (pv) differs at tick 0. In the moby array, 28 bytes differ, all at record offset +0x31: 0 on the host, 1 on the
  guest.

The cause: the isolation of section 18 (the seed, the moby records, the camera ranges put back after the drawing) was
turned on only by `NET_VIEW=own`, so only on the guest. The host kept its drawing's +0x31 flags (`moby_draw.cpp`), and
the guest put them back. Section 18 meant the same isolation on every machine, but a machine does not know which view
the others show.

Now the isolation and the one-drawing path are always on in a network two-heroes game, whichever view a machine draws.
On every machine, the view block is computed afresh after the drawing (`render_view_setup` under player 1's camera:
the same function on the same bytes). The other ranges that differ in the dumps (the overlay's packet words
0x160000..0x1611c2, the regions 0x19a4ac, 0x1ac688, 0x1bce6e, 0x1c4520, 0x1fe704) are the next check: whatever still
differs once the isolation is symmetric, and still parts the sim hash, is a path to cut.

## 22. The drawing's collision queries

The runs of `e0c98c0` (`e0_report.txt`): (p0) is clean through tick 1199, and the +0x31 difference of section 21 is gone.
The own view (pv, pw, px) still parts, but later: at tick 720 (pv, pw) and tick 540 (px). The moby array is the same
on both machines at ticks 0, 1, 60 and 600.

- pw, tick 700: one record differs (moby 0x284, class 695), in the low bytes of the floats at +0x08 and +0x18.
- px, tick 610: 29 records differ, almost all at +0x9c by 1 or 2. One record (0x245, class 577) differs in its floats
  at +0x00..+0x1c.

+0x9c is the collision query stamp. Each query (segment, sphere, capsule, sphere-mesh, mobys-in-sphere) increments the
query counter at block 0x173e40 +0x10, stores it in each moby it tests, and skips a moby whose stamp already equals it.
The drawing runs collision queries of its own (the shadows' floor probes and the attachments' probes), so a machine
that draws another view moves the counter by a different amount. The stamps then differ by the count of those queries.
The queries also leave a moby posed in the posed-joint cache (block +0x04 its eight 0x800-byte buffers, +0x08 its key
ring, +0x0c its next slot). A query in the simulation then finds that moby cached, or finds another one pushed out,
and positions taken from the cached joints differ in their low bits: the class 695 and 577 floats. The contact ring
0x178100 with its index (+0x14) and the hit and hit list (native state, `collision_state.h`) are changed in the same
way.

The isolation now covers the collision too (`dev_multi_hero.cpp`, `coll_ranges`). Before the drawing it saves:

- the native state `g_coll_state`;
- the block head (+0x00..+0x17);
- the hit list's EE words 0x177f00 (0x200 bytes);
- the contact ring (64 × 64 bytes);
- the joint cache's buffers and its key ring.

After the drawing, each changed byte is put back and the native state is assigned again. The bytes put back are
counted per range in the `[multihero]` line, after the moby and pvar offsets.

The sim hash has a new part, `coll`: the head, the contact ring, the key ring and the native hit and list. A drawing
query that still leaks shows in that part at its first frame, before the moby stamps diverge.

The other words that differed (0x13d298, 0x15ee75, 0x15f410, 0x19a4ac, the regions 0x1bd.., 0x1c7.. and the float
lists at 0x1fe7xx) are checked again in the reruns. Once the counter is the same, any that still differ are the next
paths to cut. 0x15ed40 and 0x15ed50 (the host cycle counters) differ by nature and are ignored.

## 23. The drawing kept apart from the simulation

The runs of `ebf4e30` (`ebf_report.txt`): (p0) is clean; the own view still parts, first at tick 660 or 720. The
collision isolation of section 22 put back nothing (all its counts 0), so the drawing's queries were not the leak. At
tick 600 and 660 the moby array is the same on both machines; at 720 three fresh records differ (0x3b9 class 71, 0x3ba
class 607, 0x3bb class 601: their positions), and almost every part of the sim hash differs.

The 16-byte lines that differ at 660 but not at 600 show what the drawing leaves behind:

- the particle pool (`*0x16016c`, 0x40-byte records): byte +1 bit 0x20, "drawn last frame" (`particles_draw.cpp` sets it
  for each particle it draws and clears it for the others), set on the particles each machine's view shows;
- lists the drawing fills at 0x1bce30, 0x1c5970, 0x1c6f80 and 0x1c7580;
- packet words inside the level's data (0x6cc2e0, 0x712f90, 0x7b6970, 0x1a6f910, 0x1a8d930..), whose first halfword
  differs;
- flags at +0xe of records at 0x1733d10 / 0x18ac1d0, and words at 0x1a6ae30 / 0x1a70df0.

Each of these is one more path like the seed, the moby flags and the view block, and the list keeps growing because
each machine draws a different view. Cutting them one by one does not converge. So the network's two heroes now keep the
whole drawing apart (`RAC1_MULTIHERO_DRAW_APART`, default on there):

1. At the Render stage, before `render_frame`, the EE memory journal's frame layer starts (`ee_journal.h`: each page
   saved at its first access, the scratchpad whole).
2. Right after the drawing (and after section 18-22's own put-backs), the journal is cut. Every page the drawing
   changed is put back as it was before it, and so is the scratchpad. The drawing's version of those pages is kept.
   Player 1's view block is computed again over the restored bytes (`render_view_setup`, section 19), since the
   simulation reads it.
3. The rest of the frame (its end: the frame counter, the autosave tick, the restart after a death) and the next frame's
   simulation see no drawing at all, the same on every machine whatever it drew.
4. For the host's picture (`frame_view_swap` around prepare / draw) the drawing's bytes are exchanged in, then player
   2's cameras and view block as before; after it they are exchanged out again. A pipelined frame draws from the copy
   prepare takes (`ee_copy`).

What this costs or changes:

- The journal saves each page the drawing touches (reads too), so the drawing is slower; how much is to be measured.
- The drawing starts every frame from the simulation's memory. State it keeps for itself from frame to frame (the
  particles' "drawn last frame" flags, any counters it advances) is lost each frame. The picture can differ from single
  player's there (to be looked at in the windowed run). If it matters, the drawing's own bytes can be carried from
  drawing to drawing where the simulation did not change them.
- It is a fix for the network only; single player and the local two heroes are unchanged.

The sim hash has a new part, `particles` (the pool up to its highest slot and the busy map 0x1b1880), so a particle
difference shows at its first frame. The 600-frame `[multihero]` line now also reports the drawings kept apart and the
pages and bytes put back.

## 24. Runs of section 23: in sync, but the picture is broken while pipelined; a join that timed out

The runs of `e5398a2` (`e5_report.txt`):

- Headless, (p0) and (pv1-3): 0 desyncs through tick 1199. The drawing kept apart puts back about 250 pages (some 250 KB)
  per drawing, refused 0, dropped 0. So the own view is in sync once the simulation never sees a drawing.
- Windowed, `heroes-own` with the drawing kept apart: in sync, no hang, the frame rate about the same (guest 50.8-58.5
  pictures a second). But both pictures are garbled (stray triangles, a fan of spikes, no Ratchet).
- Windowed with `RAC1_MULTIHERO_DRAW_APART=0`: the right pictures, each window following its own Ratchet, but 10
  desyncs by tick 599.
- Once, a windowed plain `heroes` join failed. The guest sent its hashes at frame 2200, then its session ended with
  "timeout" at frame 2268, while the host still showed "waiting for the guests' state". The second try worked.

**The picture.** The host draws a frame pipelined: prepare takes what the picture needs, and the frame is drawn in the
next host frame, after (with the game thread: during) the next update. That drawing reads most of EE memory live
(`ee_copy.h` copies only the lighting's and the particles' ranges), relying on the game's double-buffered packets
staying in place until then. With the drawing kept apart, its pages hold the simulation's bytes again as soon as the
view swap ends after prepare, so the pipelined drawing read stale packets and poses.

Now, while the drawing is kept apart, the host draws every frame at once, inside the view swap
(`g_frame_draw_at_once`, `frame_stages.h`; `orig_main.cpp`'s `pipelined_ok`). The game thread's overlap needs a
pipelined frame, so it is off too. This costs some frame rate (no update beside the drawing), to be measured. If it
matters, the drawing's pages can be handed to the pipelined drawing as a copy instead (`ee_copy`).

**The join.** Each peer drops the other after 5 s without hearing from it (`rac::net` `EndpointConfig::timeout_us`).
So one of the two machines did not pump the network for 5 s around the transfer. The logs don't say which, or why
(the windowed first try: perhaps a long first-time stall such as shader compiling). New `[net]` lines say it next
time:

- "the network was not pumped for N ms (phase ...)" for any gap over 1 s;
- "the state's hashes sent to the host (N bytes)" on the guest, and "member M's state hashes received" on the host;
- "member M left (reason)", and "the session ended for this machine (reason) in phase ...".

## 25. Runs of section 24, and a check for who reads the pages put back

The runs of `a6003bb` (`a6_report.txt`): in sync everywhere (windowed 0 desyncs at ticks 599 and 1199, headless p0 and
pv1 0), refused and dropped 0, no "not pumped" lines and no failed join. But the windowed picture is still wrong with the
drawing kept apart: the guest shows the fan of spikes; the host is black with a band of noise at frame 2600, and at 3400
and 3800 the scenery is right but Ratchet is missing. Drawing at once did not fix it, and it cost frame rate (host 43-59
pictures a second over 10 s windows, guest 37-60, up to 204 late pictures, against 51-60 before).

So something that makes the picture still sees the simulation's bytes in the pages put back. The candidates are a
renderer's thread reading after the swap (the chain worker, the world worker, the moby renderer's posed joints), or the
main loop's own reads after `draw`. Instead of guessing, a check now names it:

`RAC1_MULTIHERO_DRAW_APART=check` (Linux x86-64; otherwise the same as on). From the end of the picture's view swap to the
start of the next game frame (`dev_net_game_frame` calls `dev_multi_hero_frame_begin`), the pages put back are protected
(`mprotect`, `PROT_NONE`). Any access to one in that window faults. The handler notes the page, the thread, the
instruction and whether it was a write, then opens the page and returns, so the access completes as usual. The next
game frame opens every page and logs each instruction once:

    [multihero] apart check: page 0x01f30000 read by thread 12345 (main) at /path/rac1-native+0x1234567 (symbol) (game frame N, M so far)

The offset goes to `addr2line -f -C -e build/rac1-native 0x1234567` (the executable is position-independent; `dladdr`'s
base is subtracted). Accesses inside the game frame (the simulation's own reads of its pages) are not seen, because the
pages are open by then.

The fix depends on what the check finds: either hand that reader the drawing's bytes (the swap held open until it has
read, or a copy such as `ee_copy`'s), or move the read inside the swap. Pipelining can come back once the readers are
known, which also recovers the frame rate.

## 26. The check's result, and two bytes sets the picture lacked

The check of `1a2f336` (`apart_check_report.txt`, windowed, 0 desyncs through tick 1799): after the picture's view swap
only host-side readers touched the pages put back, all on the main thread and all reads: `advanced_mouse_direct`
(0x15f000), `sim_autopilot` (0x141000, from `RAC1_SIM_INPUT` only), `dev_menu_poll` (0x15e000), and `hero_mode_now`
(0x141000, guest). No renderer touched them, yet the picture was still broken. So the picture itself, inside the swap,
lacks something the drawing made. Two candidates in our own code:

- **The isolation's put-backs ran inside the journal.** Sections 18-22 put back the moby records, the pvars and the seed
  before the journal was cut, so the drawing's version of those bytes (the version kept for the picture) was already the
  simulation's. Without the drawing kept apart that was harmless: a moby's bytes pointing at last frame's buffers (posed
  joints, packets) still found last frame's data in place. With the drawing kept apart, those buffers hold the
  simulation's bytes, which are stale or garbage for the picture: no Ratchet, a fan of spikes. Now, with the drawing kept
  apart, the isolation keeps only the native collision state (not in EE memory). Every EE byte is put back by the journal
  alone, and the picture gets the drawing's moby bytes.
- **The scratchpad** was put back after the drawing but never exchanged in for the picture. It is now kept like the
  pages: the drawing's copy goes in at the swap and the simulation's comes back after it.

For the PC thread's other guess (the journal changing what the drawing sees): `RAC1_MULTIHERO_DRAW_APART=journal` runs the
journal around the drawing but puts nothing back. If that picture is right, the journal is innocent. That run will
desync, as with the drawing not kept apart.

## 27. The drawing's shadow, and page protection instead of the journal

The runs of `dea6c1d` (`dea6_report.txt`; the PC was under other load, about 10):

- (a) Drawing kept apart: in sync, but the picture is still broken (the fan of spikes, slabs, no Ratchet). Frame rate:
  host 28-36, guest 24-27, then down to about 10.
- (b) `DRAW_APART=journal` (tracked, nothing put back): the picture is right, each window with its own Ratchet. It
  desyncs, as expected. Frame rate: host 29-39, guest 12-15.
- (c) Headless pv1: 0 desyncs.

So the journal does not spoil the picture; putting back does. Nothing reads the pages put back after the picture (section
26), so the drawing itself must need its own bytes from one frame to the next: state it carries across frames (ring and
buffer cursors, posed-joint buffers it fills on one frame and reads on the next, upload state). Started every frame from
the simulation's bytes, it rewinds that state.

**The drawing's shadow.** Each machine now keeps the drawing's own bytes, page by page, from drawing to drawing (`Apart::
shadow`: for each page the drawing changed, its bytes and the simulation's as they were put back).

1. Before a drawing, the shadow is laid over the simulation's memory, byte by byte, wherever the simulation's byte is
   still the one put back. A byte the simulation changed since keeps the simulation's value and leaves the shadow.
2. The drawing runs on that.
3. After it, each page it wrote is put back to the simulation's version: the page as it was before the drawing, with the
   laid bytes returned to the simulation's. The page as the drawing left it becomes its new shadow. Laid bytes on pages
   the drawing did not write go back to the simulation's too.
4. The picture's view swap exchanges the whole shadow in (and the drawing's scratchpad), then out.

The simulation still never sees a drawing byte, and the drawing sees what it would have in single player, except where
the simulation itself changed a byte since.

**The frame rate.** The journal saves every page the drawing reads as well as writes, on the accessors' slow path. On
Linux x86-64 the pages are now tracked by protection instead (`RAC1_MULTIHERO_APART_TRACK=journal` keeps the journal).
For the drawing, the whole EE RAM block is made read-only. The first write to a page faults, and the handler copies the
page into a pool set aside beforehand (4,096 pages), opens it and returns. This also sees writes through any pointer. A
page another thread writes meanwhile is noted as foreign and left as it is. A standalone test of the same mechanism: 250
written pages in about 2.6 ms, including protecting and opening the 64 MB twice.

What remains for the frame rate: frames are still drawn at once (section 24: no pipelining, no game-thread overlap).
That comes back once the picture is right. A pipelined frame then needs the shadow in place while it is drawn. Since
the shadow covers only some 250 pages, it can go into the copy that frame's drawing reads (`ee_copy`) instead of the
live memory.

The 600-frame line now reads: "the drawing kept apart: on (page protection | journal), N drawings, P pages and B bytes
put back, L shadow bytes laid, S shadow pages, refused, dropped, foreign pages F".

## 28. The shadow fails; the drawing kept apart is now off by default; a leak finder

The runs of `d9ea858` (`d9_report.txt`; PC load 9-17):

- Windowed `heroes-own`, defaults: the guest hangs 30-60 frames after the join, 3 runs out of 3. The modern renderer's
  chain worker spins in `particles_vu1` (its loop never meets its end: an inconsistent particle count in the VU1 data),
  and the main thread waits for it in `mrp_chain_join`. The same with `RAC1_MULTIHERO_APART_TRACK=journal`, so the cause
  is the shadow, not the tracker.
- Headless p0 and pv1: all four processes crash right after the join, in `mrpw::scene_capture` (a read past the end of
  EE memory at a 2 MB-aligned address: a chain with a wild address). p0 crashes too, so it is not the own view alone.
- The host's line: 83 drawings, 19,617 pages put back, 91 MB of shadow bytes laid (some 1.1 MB per drawing, more than a
  drawing writes), 556 shadow pages.

Why the shadow is wrong: it decides "the simulation did not touch this byte" by comparing values (the byte is still the
one put back). A byte the simulation rewrote with the same value, or a byte two frames old on a double-buffered page,
is then taken as the drawing's. The drawing resumes from inconsistent cursors, counts and chains. Getting this right
needs to know, byte by byte, who wrote last between two drawings. The page tracker sees only pages.

So the drawing kept apart is now **off by default** in the network's two heroes (`RAC1_MULTIHERO_DRAW_APART=1` turns it
back on, testing only). The default is again section 18-22's isolation, whose picture is right and whose remaining
drift is the specific paths not cut yet. The page tracker is put to another use, finding exactly those paths:

**The leak finder** (`RAC1_MULTIHERO_LEAK_FIND=1`, Linux x86-64, with the drawing not kept apart).

1. The page tracker finds the pages each drawing writes. The bytes it changed in them are kept as masks, after the
   isolation's own put-backs, which therefore don't count.
2. Those pages are protected whenever code other than the drawing runs: from the drawing's end to the picture's view
   swap, and from the next game frame's start to the next drawing. Headless, there is no picture, so they stay
   protected through the whole simulation.
3. The first access to each such page in each stretch faults. If the 16 bytes from the faulting address include one the
   drawing changed, that is a path from the drawing into the simulation (or, when written, an overwrite). It is logged
   once per instruction:

       [multihero] leak: 0x01f30501 read by thread T (main) at <exe>+0xOFF (sym): a byte the drawing changed (game frame N)

   `addr2line -f -C -e build/rac1-native 0xOFF` names it.

The finder sees the first access to a page in each stretch only, so a run of a few thousand frames is needed to see the
readers that come later on a page. Unlike the taint census (section 16) it sees host pointers (`V()`, `M()`, raw
pointers) as well as the accessors.

## 29. The leak finder's first run; the particles' flag; every access seen; a keepalive thread

The run of `0ddfdcf` (`leak_report.txt`): headless pv1 drifts (39 desyncs, the first at tick 60) with or without the
finder, and nothing crashes. Each machine logged five readers of bytes the drawing changed, all on the main thread:

| Reader | Byte | Reading |
|---|---|---|
| libc `memcpy` (no caller shown) | 0x4ba450 / 0x4b3290, at the join | the state transfer copying pages at the join (the sim hash's own pages); not a path |
| `parts_noted` (mrp_scene.cpp:393) | 0x4c4258 / 0x4ca328, at the join | the modern renderer's moby parts; at the join frame only, to be confirmed by the next run |
| `sim_parts` (this file) | the particle pool 0x1f30000 | the sim hash's `particles` part (section 23) reading the "drawn" flags: this is why pv1 now parts from tick 60 |
| `particles_update` (particles.cpp:35) | the particle flags 0x1f32001 / 0x1f2fdc1 | the update reads the flags byte. It tests only the sign (free), but the byte is the drawing's |
| `point_on_screen_v` (moby_classes.cpp:289) | 0x16d170 | Novalis' address of the view block's rows (0x16ccc0 on Veldin). `render_view_setup` writes it again after every drawing under player 1's camera (section 19), the same everywhere. The finder counts that as the drawing's change. Not a path |

**Cut: the particles' "drawn" flag.** The isolation now saves each live particle's flags byte before the drawing and
puts back bit 0x20 alone after it. Only that bit, so that a particle the drawing took or freed stays so. The count is in
the `[multihero]` line ("particle flags N"). The sim hash's particle part should now agree.

**The finder saw only each page's first access in a stretch.** After the first fault the page stayed open, so a page
with one changed byte hid every later reader of it. Now the page is opened for one instruction only: the handler sets
the trap flag, and the SIGTRAP after the instruction protects the page again. So every access to a page with a changed
byte is seen. Only those touching a changed byte are noted, and each instruction is still logged once. A standalone
test: 102 accesses, 102 faults, 102 traps. For an instruction outside the executable (libc's `memcpy`), the word at the
stack's top is logged as "stack top" (a leaf's return address: its caller) and keeps callers apart. The finder is slow,
for diagnosis only, and a kernel call that reads a protected page (a dump's `fwrite`) fails with EFAULT meanwhile.

**The join that times out** (about one windowed run in three). A guest sent its hashes and heard nothing from the host
for 5 s. In a good run the hashes arrived some 3 s after they were sent. The game pumps the network only from its own
frames, so a main thread blocked in the window's present, a long stall, or a frame held by the game starves the
session. A keepalive thread now updates the Lockstep (sends, acknowledgements, keepalives; its game events stay queued
for the game) every 20 ms while the game has not pumped for 100 ms, under the same lock (`dev_net_play.cpp`). When the game
pumps again after more than 1 s, its line says how many times the thread pumped meanwhile.

## 30. The finder's second run: the paths cut; a sharper finder; the join watched from inside

The run of `e95da9d`: headless pv1 without the finder parts from tick 660 (29 desyncs; particle flags put back: host
402904, guest 740345, so the cut of section 29 works). With the finder about 68 instructions were logged. Read against
the sources:

| Reader (or writer) | Bytes (Veldin) | Reading |
|---|---|---|
| `sparkles_draw` (sparkles_draw.cpp) clears a slot whose sparkle is off screen (`mem_fill32`); `spin_timers_update`, `sparkle_add`, `bolt_update` then read and fill the slots | the 16 slots 0x16ea40, 0x20 each | **a real path**: which slots are free depends on the view drawn. Cut |
| `nov_water_grid_update_l1`, guest only | the water's words 0x161218..0x161227 | the drawing writes its texture cache 0x161228..0x161234, within the finder's 16 bytes. Probably not a path; put back anyway (counted) |
| `region_find`, `region_height_splash`, `nov_water_grid_step/wave` | each water tile's live mask +0x1e | `nov_water_uv_scroll_l1` (drawing) writes the tile's +0x20..+0x34 and the finder looked 16 bytes on. Not a path; not cut |
| `nanotech_update` | the nanotech master 0x15f63c | next to words the drawing may write; put back (counted) |
| `low_detail`, `hud_update` | the scene flag 0x15f404 | the same; put back (counted) |
| `sub_0024f698` | its 16-slot table 0x196cc0 | put back (counted) |
| `hero_slot_mobys_update`, the context swap | the hero block 0x1410c0..0x1410df (+0x1d70..+0x1d8f) | put back (counted) |
| `point_on_screen_v` | the view rows 0x16cd00.. | `render_view_setup` after the drawing (section 19). Not a path |
| `parts_noted`, `sim_parts`, packet code at the join | the packet cursor 0x1611c0 and the renderer's parts | drawing-side or the hash's own reads. Not paths |

**The cuts** (`kLeakCuts` in `dev_multi_hero.cpp`). Each range is saved before the drawing and each byte the drawing
changed is put back after it, as for the moby records, on every machine. The `[multihero]` line counts the bytes put
back per range ("sparkles N; water words N; ..."). A range whose count stays 0 over a run was not written by the drawing
and can be dropped later. Off in "drawing kept apart" mode (section 23), which puts back every page itself.

**A sharper finder.** A note now gives the Veldin address too (`ovl_data_to_veldin`; 0 for the level's own data) and a
mask of which of the 16 bytes from the address the drawing changed. "at a byte" means one of the first four (the access's
own bytes, for any accessor up to a word). "near a byte" means only further ones (a neighbour's bytes, or a quadword's):
most of the water readers above were these. Each instruction is logged once "at" and, if it never was, once "near".

**The join that times out** (windowed, 2 of 4 on `e95da9d`). The guest sent its 131 KB of hashes and then heard nothing
from the host for 5 s; the host logged neither the hashes nor the guest leaving, and no pump gap. The engine's block
path was read for a cause: the pieces (about 130 of 1012 bytes) go in order on the reliable channel, at most 256 in
flight, reassembled in order on the other side; acknowledgements cover 33 packets each, so a burst larger than the
receiver's socket buffer is resent over a few round trips, but nothing there loses a block for good. The guest's
"timeout" means the host itself went silent: it stopped sending even keepalives. Three things fit: the host's game
thread held the network lock (then the keepalive thread cannot pump either), the host stopped running, or the host's
scripted run ended before the slower windowed guest got there. The keepalive thread now says which, on stderr, without
waiting for the game:

- "the network lock has been held by the game for N ms": once a second while it cannot take the lock;
- "the game has not pumped the network for N ms": once a second while it pumps in the game's place;
- once a second while a join is under way (any phase but playing), each peer's link: round trip, reliable messages
  pending and resent, packets sent / received / acknowledged / lost / duplicate;
- at exit, "the process exits at game frame N in phase X".

If the host's log shows the lock held, a `gdb -p <host pid> -batch -ex "thread apply all bt"` during the hang names the
holder.

## 31. The own view in sync headless; the join stall is the engine's

The run of `ff225f8`: headless pv1 0 desyncs through tick 2399, with and without the finder; p0 0. The own view (each
machine drawing its own player) now keeps the worlds equal. Put back per range over the run: sparkles 75,792, register
table 110,704, hero +0x1d70 2,614, particle flags 588,394; water words, nanotech master and scene flag 0 (kept for now,
free when nothing changes). The finder's remaining "at" lines are not paths: the packet cursor 0x1611c0 at the join frame
(packet code), the view rows (render_view_setup, section 19), the modern renderer's `parts_noted`, and the water tile's
+0x1e read as a halfword while the bytes changed were +0x20..+0x23 (mask 0x003c: "at" counts the first four bytes, too
wide for a halfword).

Windowed joins failed 3 of 5, and the keepalive thread's lines (section 30) say why: no lock held, no pump gap, but
the guest's 131 pieces were sent again for 18 s (2,700 packets a second) while the host received about 1,900 a second,
acknowledged almost none and never completed the block; once (w5) it completed 5 s late, once (w1) the host dropped the
guest by timeout two frames after the state started going over. The engine's reliable channel acknowledged packets, not
messages, and only the last 33 a peer had seen; a burst past the socket buffer left received messages unacknowledged
and sent again in front of the missing ones. Fixed in rac-engine `claude/project-thread-hm1caj` (d955e15, its
`docs/online.md` 9.19): a cumulative acknowledgement (capability `engine.cumulative_ack`), an answer during a batch,
gentler resends, 4 MiB socket buffers. A timeout now says how long the peer was silent; `dev_net_play` prints that detail
with a member's leaving and the session's end. rac1 builds against that engine branch (`-DRAC_ENGINE_DIR`).

## 32. M4, the rules for two: deaths first

`ff225f8` + the engine's fix (rac-engine d955e15, section 31) are the stable build: windowed joins 5 of 5, both heroes'
views at 60 fps, 0 desyncs, each window following its own player. M4 starts.

**Deaths** (`deaths_check` in `dev_multi_hero.cpp`, after both heroes' frames). A hero is lost when its respawn flag
(+0x20b1) is set: at the end of the death (hero_input.cpp), or when it leaves the map (hero_update.cpp). In the original
`overlay_frame_end` then restarts the level, which with two heroes takes the living one back too, and player 2's flag,
in its context, was read by nothing: player 2 stayed down for good. Now, while the other hero lives:

- the lost hero's context becomes the living one's copy, as `place` makes player 2 at a level's start: every range but
  the pad and the player part (inventory, bolts, the health's most stay its own); the item links in its hero block name
  its own item mobys (`g.copies`, kept by `place`); its moby a copy of the living one's (so the effect table's nodes and
  the moby's +0x64 list agree, the M2 hang's lesson); 1.5 units aside on x; its health its own most; the flag clear;
- player 1 lost: the same with the roles exchanged (player 2 swapped in, player 1's context rebuilt from it, swapped
  back), so `overlay_frame_end` finds the flag clear and the level does not restart;
- both lost in the same frame: the original's restart (player 2 placed again after the load, as before).

The death's own fade (`screen_fade`, a blocking black-out inside the frame) runs as before, on every machine alike. It
all reads the simulation's bytes only, so the machines agree. `RAC1_MULTIHERO_DEATH=level` keeps the original rule.
`RAC1_MULTIHERO_KILL=<player>:<n>` makes a player lost at player 2's n-th frame since it was placed, for testing (a local
count; over the network only when both machines placed player 2 at the same tick, as `enter_playing` does).

**Next, in order.**
1. Enemies targeting the nearest living player: the classes read `hero_view()` during `moby_updates` with player 1 in
   place. A first cut per class family: the enemies whose target is the hero's position words (pos +0x80, the moby 0
   links) get, for their update, the nearest player's position swapped in (the footprint's read side names the readers).
2. Pickups (bolts, ammo, nanotech) to whoever touches them: the pickup code tests the hero's distance; it runs once
   per frame with player 1 in place, so player 2 picks up nothing today. A second pass of the pickup tests with player
   2 swapped in, crediting player 2's context.
3. Cutscenes and level exits: the host's player triggers them; player 2 is parked (hidden, not updated) during mode 2
   and follows to the next planet (placed again after the load, already done).

## 33. Player 2's bone nodes in the drawing

The run of `a2fa978` (`m4_report.txt`): player 1 lost and put back beside player 2 runs on (1,334 frames, no reload).
Player 2 lost and put back crashed about 150 frames later, locally and over the network alike (the machines in sync to
the end): "Pointer resolution out of bounds" in the pose (`moby_joints.cpp:1181`, the blend channels' joint words), from
`moby_skin_all` in `render_frame`.

The cause is older than M4. The hero's 31 bone nodes (0x17a680, 0xb0 each; `hero_init` clears them) are the blend
channels and the additive layers the hero moby's +0x60 / +0x64 chain through; the moby draw puts those two words in
each pose job (job +8, +0xc), and the pose reads the nodes while the frame is drawn. The table is in the swap list, so
player 2's moby chains through player 2's own table, but the frame is drawn with player 1's table in place: player 2
was posed from player 1's nodes. With `P2=mirror` both heroes made the same moves from the same start, the two tables
agreed and nothing showed; put back beside player 1 at another moment, player 2's chain named nodes player 1 had freed.

Now, around the drawing (the Render stage, after the isolation's save and undone before its put-back), player 2's table
from its context is laid in the host area above the game's 32 MB (`host_layout::MULTIHERO_FX`, 0x02380000, 8 KB), each
word of it and of player 2's moby record that names a node of the table moved by the same distance, and the moby's
words put back after the drawing. The simulation never sees it (the area is above the sim hash's 32 MB, the moby's
words are back before the frame goes on). The picture of player 2 now shows its own blends (its arms, its aim).

## 34. Player 2's whole context in the drawing, and its items put back too

The run of `e229452` still crashed the same way once player 2 had been put back (local and network, both machines in
sync to the crash at tick 599): the pose job of a moby at 0x5c3c50 read a joint word 0x7faf0000 from its key data
(+0x2c). Laying the bone table alone was not enough, for two reasons:

- the nodes' key lists and joint words name more than the table: they point into player 2's other ranges (its hero
  block above all), which in the drawing were still player 1's;
- player 2's item mobys (the weapon in its hand and the others `place()` copied, `g.copies`) chain through the nodes as
  well, and on a revive they kept the chains of the lost moment: `revive_ctx_from_place` put player 2's context back
  but not these mobys.

Now (dev_multi_hero.cpp):
- **Revive**: each item copy whose original is still live with the same class is copied from it again, and its words
  that name originals are moved to the copies (the reverse when player 1 is the one put back).
- **Drawing**: every range of player 2's context is laid, in kList's order and 16-byte aligned, in
  `host_layout::MULTIHERO_FX` (now 32 KB, 0x02380000..0x02388000). Each word of the laid ranges, of player 2's moby and
  of its live item copies that names a byte of a range is moved to the same byte of its copy; the mobys' words are put
  back after the drawing, in reverse order. The simulation still sees none of it (above the 32 MB, mobys restored
  before the frame goes on).
- **Check**: after laying, player 2's moby's two chains (+0x60, +0x64; next at +0x1c) are walked; a node outside the
  laid area is printed (`player 2's moby +0x.. chain names 0x... (not laid; keys 0x...)`, at most 8 lines). If the
  crash comes back, those lines name what the laying still misses.

Runs requested: local `RAC1_MULTIHERO_KILL=2:600` and `1:600` (RAC1_FRAMES=4200), net pv1 with `KILL=2:600` on both
machines, and a windowed heroes-own check that the picture is unchanged.

## 35. Each player its own animation layers

The run of `f88d2d6` (`f88_report.txt`) still crashed after player 2's put-back, and the pose job's words named the
cause. The job at 0x5c3c50 (moby_draw.cpp: job +4 = moby +0x54, +8 = moby +0x60, +0xc = moby +0x64, +0x20 / +0x30 = the
two animation records +0x68 / +0x6c plus 0x10) walks its +8 list, the moby's **animation layers**: nodes of a 6-node
pool (0x18eb40 on Veldin, 0x40 each; `sub_0024f028` takes one and pushes it on the moby's +0x60, `sub_0024f0e8` clears it
and unlinks it), each with its keys at 0x186d40 + i * 0x1500 (node +0x10). The hero is the only taker; its block names
its nodes at +0xd00..+0xd10 (hero.h: `anim_layers`, `hand_layers`, `word_d10`).

The pool was not in the swap list, so the two heroes shared it:
- `place()` and the put-back copy player 1's moby (+0x60) and hero block (+0xd00..) to player 2: from then on both
  heroes own the same nodes. The first to let one go clears it (0x40 bytes of zeros) and the pool gives it again to
  whoever asks, while the other hero's list and words still name it: the lists cross and a node's keys are then another
  layer's or nothing, and the pose reads a joint word from them (0x7faf0000, 0x7fdcfe71). With `P2=mirror` from the
  start, player 1 held no layer at the moment of the copy; a put-back mid-move copies held layers.
- Each hero takes up to 5 nodes: two can ask for more than 6, and the original then takes "node 6" past the pool's end
  (its keys over the pool itself).

The pool and its keys (0x186d40..0x18ecc0, 0x7f80 bytes, overlay addresses) are now a range of the swap list: each player
has its own six nodes at the same addresses, the copies made by `place()` and the put-back are a consistent set (the
moby's list, the hero block's words and the nodes all player 2's), and for the drawing they are laid with the rest of
player 2's context (`MULTIHERO_FX` grown to 64 KB, 0x02380000..0x02390000; the nodes' links and keys pointers moved with
the moby's +0x60). The check after laying now walks only +0x60 (+0x64 names a bone node whose +0x1c is no link: the
`0x3f800000` lines of the last run were floats) and prints `player 2's moby +0x60 layer list names 0x... (not laid ...)`.

Single player is unchanged: the list is used only when the two heroes are on (`RAC1_MULTIHERO=2`).

## 36. M4: each moby answers the nearest player

The original's mobys know one hero. During its class update (`moby_update_visible`, the +0x74 function) an enemy reads
the hero's block and moby 0 to aim, chase and hit; a bolt or a pickup reads the hero's position to fly to it and credits
the bolts (0x15ed98), the ammo (inventory) or the health; crates and doors answer the hero near them. With player 1's
context in place for the whole pass, player 2 was invisible to them: nothing aimed at it, nothing it walked over was its.

Now (`RAC1_MULTIHERO_TARGET=nearest`, the default; `p1` the old rule) each moby's update runs with the context of the
player nearest to it in place:
- **Host hook** (`frame_stages.h`, `g_moby_update_hook`): `moby_update_visible` calls it with the moby's record before
  its class update, and with 0 after the pass. Null unless the two heroes are on: single player unchanged.
- **The choice** (`nearest_player`): the moby's position (+0x10) against each hero's (+0x80); a lost or dead hero
  (+0x20b1 set, health <= 0) is never the nearest; a tie is player 1's. Fixed: the two hero mobys with player 1 (their
  records are exchanged with the contexts; with player 1 in place the queue's links, +0x28, are the ones the pass
  built), player 1's items with player 1, player 2's item copies with player 2.
- **The exchange** (`swap_player2`) runs only when the next moby wants the other context, and player 1's is back after
  the pass. Only in play (mode 0), never inside player 2's own frame.

So an enemy near player 2 aims at player 2 and its hits take player 2's health (then M4's put-back, section 32, when
player 2 is lost); a bolt or ammo near player 2 is player 2's (its player part, which it takes home, section 14). All
from the simulation's bytes: the machines agree.

The 600-frame line adds "mobys updated with player 2 N, context changes N; player 2 bolts N, player 1 bolts N". The cost
is one exchange of player 2's context (about 45 KB each way) per change; the count says whether the queue's order makes it
large (then a lighter exchange for the moby pass: the hero block, moby 0, inventory, bolts, health only).

Known limits, next steps:
- A moby that starts a cutscene or a level exit while updated with player 2 starts it with player 2's hero in place;
  parking player 2 during cutscenes (next) has to cover that.
- The camera ranges are exchanged too: a moby that tests "on screen" against the camera does so against player 2's
  camera when player 2 is nearer, which is right for each machine's own view.

Runs requested (Veldin, `RAC1_SIM_INPUT=shipwalk`, RAC1_FRAMES=4200): (a) `RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=idle`,
nearest vs `TARGET=p1` (player 2 stays where it was placed while player 1 walks: the counters, player 2's health and
bolts); (b) the same with `P2=mirror`; (c) net pv1 (0 desync, the counters equal on both machines); (d) windowed
heroes-own, fps with the counters.

## 37. M4: player 2 parked in the scenes

In the in-engine cutscenes (game mode 2) and the planets' arrival and departure scenes (mode 6) player 2 is not updated
(`extra_heroes` runs in play only, mode 0), so it stood in the scene where it was, and after the scene, which usually
moves player 1, it was left behind.

Now:
- **Not drawn during a scene.** Around the drawing (Render stage, inside the bone-node laying of section 33) player 2's
  moby and its live item copies get +0x34 bit 0 (as `cutscene_start` hides the talking moby; `moby_draw` skips a moby
  with +0x34 & 0x81), and their halfwords are put back right after the drawing: the simulation never sees the bit.
- **Brought along after a scene.** `dev_multi_hero` notes a scene (mode 2 or 6) while player 2 is placed; at player 2's
  next play frame, if it is more than 8 units from player 1, it is put beside player 1 like the put-back of section 32
  (player 1's state, its own player part), keeping its own health. Printed: `after a scene player 2 put beside player 1
  (N times)`. The mode is the simulation's, so every machine does it at the same frame.

Still open: a scene started by a moby updated with player 2's context (section 36: a trigger volume player 2 walked
into) starts with player 2's hero in place (`cutscene_start` sets the hero's state 0x64 on player 2's block), and
player 1 then plays the scene in its own state. If runs show it, the fix is to give such updates back to player 1 when
the mode changes during them (or to make `cutscene_start` act on player 1 whichever context is in place).

Runs requested: a windowed play (or a sim-input recipe that reaches a Veldin cutscene) with two heroes: player 2 not
seen in the scene, put beside player 1 after it; net pv1 through a scene: 0 desync.

## 38. The runs of 8ab3994 / 5f93aa2, and testing aids

The PC runs (`r5f_report.txt`):
- **Nearest player (section 36) works.** Defaults clean everywhere. With `P2=idle`, 240,894 moby updates ran with player
  2's context and there were 93,846 context changes. With `P2=mirror`, player 2 picked up 5 bolts and player 1 picked
  up 11. Net pv1 had 0 desyncs, with the bolts equal on both machines (3 and 13). Windowed heroes-own ran at
  59.1 / 55.7 fps.
- **A crash with `P2=mirror RAC1_MULTIHERO_TARGET=p1`** at about frame 3480 on Novalis, on both builds: "Pointer
  resolution out of bounds 0x3e774000" in `pose_blend_list` <- `moby_pose_capture` <- `moby_anim_set` <-
  `peckbot_update_l1`. The capture works in the scratchpad from the peckbot's own animation frames (+0x68 / +0x6c): its
  lists at 0x70003c00 are overrun by joint records (S + joint byte * 64) only when those frames are wrong, so the
  peckbot's animation words were wrong. With `p1` the moby pass is the one of 20585a3, so the cause is older than
  section 36. Asked for: the same run on 20585a3; at the throw, the peckbot's record (0x100 bytes, `moby_anim_set`'s
  first argument), its class pointer's words and +0x68 / +0x6c; and the slots player 2 took (now printed at placing).
- **The counters by player 2's frames.** The 600-frame line counts game frames, which differ between machines (68 apart
  in pv1). A line every 600 of player 2's frames since its placing, the same frames everywhere, now prints:
  `player 2 frame N: mobys updated with player 2 .., context changes ..; bolts player 2 .., player 1 ..; health ..;
  after-scene moves ..`.
- **The placing printed**: `player 2 placed: moby 0x.., item copies 0x.. (of 0x.., class n) ...`.
- **A scene to test the parking** (section 37): Veldin's only scene is the arrival, before player 2 is placed, and a
  level change places player 2 again. `RAC1_MULTIHERO_SCENE_AT=<scene>@<n>` starts the level's scene `<scene>` with
  `cutscene_start` at player 2's n-th frame since placing, once, with player 1's context in place, on every machine at
  the same frame. Which scene numbers a level has is the level's table; 0 and 1 are the first to try.
- **A level change over the network** (`RAC1_GOTO` changes only the host's level) is not there yet: it needs the level
  change sent as a lockstep event. Noted for the next network step.

## 39. The runs of 7a03f07: the scene over the network, the peckbot crash

**Scenes, local**: `RAC1_MULTIHERO_SCENE_AT=1@300` works. Headless, scene 1 started at game frame 2567, and "after a
scene player 2 put beside player 1" printed at 3406. Windowed, player 2 was not seen in the scene, and the two stood
side by side after it.

**Scenes, network: both machines hung** in the scene's first dialog line. The host's stack was `snd_command_bytes`
(waiting for room in the batch) <- `snd_stream_play` <- `dialog_start` <- `sound_frame` <- `cutscene_start`. The cause
is the network's IOP reset (section 17). It stopped the streams with `snd989_stream_reset`, the IOP's shutdown, which
also takes the stream system down (`up` false, no slots). On a reset machine no stream played again: no music, no
dialog line. A scene waits for its line, so it never ended. The reset now calls `snd989_stream_stop_all`: every
stream is stopped and freed, and the system stays up with the same number of slots, the same buffer size and the same
status word. This affects every network game (the music after the join too), not only the test trigger.

**The peckbot crash is older than M4** (20585a3 crashed the same way). gdb gave `moby_anim_set(peckbot, 5, 0, 3)` with
a capture <- `moby_pose_capture(m, slot | 0x300)` <- `pose_blend_list`, which read a float as a joint record pointer.
A capture takes a slot of `sub_0024f698`'s 16-slot table (0x196cc0, the owner's address; each slot's word at
0x196d00) and writes the pose to 0x18ecc0 + slot * 0x800. Every moby takes these slots, the hero too. The table was
inside the swap list's last range (0x196cc0..0x196f28, "hero: written each call" in the footprint), so each player had
its own copy of it, but the pose buffers were shared. Player 2's hero took a slot its copy called free while player
1's copy had given it to a peckbot, and the hero's capture overwrote the peckbot's pose. With `TARGET=nearest`,
enemies near player 2 took their slots in player 2's copy, which made the clash rarer but did not remove it. The range
now starts at 0x196e00: the table and the slot words are shared, as the poses are. The two heroes register under the
same address (moby 0's, where the hero in place lives), so they share one slot. At worst that blends one hero's
transition from the other's captured pose (the same class, so no crash).

Reruns requested: net pv1 with `SCENE_AT=1@300` (no hang, 0 desync, the dialog heard on both machines, music after
the join); `P2=mirror TARGET=p1` and the default on Novalis to frame 4200; windowed heroes-own sanity.

## 40. A level change over the network

The 7647ecb runs (`r76_report.txt`) were clean everywhere. Net pv1 with a scene: 0 desyncs, and the player 2 frame
counters were identical on both machines at 600, 1200 and 1800. Music and the dialog stream played after the join, and
the peckbot crash is gone.

A level change is the simulation's own in real play: a ship's take-off, a level exit. Every machine takes it at the same
tick. Two things kept a network game from crossing one, or from being tested across one:

- **The console clock.** `cd_read_clock` (the save's date, read during a level change) reads the host's wall clock,
  which differs between machines by seconds and by time zone. That is why headless runs fix it, and why `RAC1_CLOCK`
  exists. Now the host sends its clock at tick 0 (`kMsgClock`, a new message after `kMsgRetry`, sent before
  `kMsgDone`: an older guest ignores it, and an older host sends none). Each machine then reads the clock as that
  value plus tick / 60, as UTC (`g_host_clock_utc`: a fixed civil-date conversion, with no OS time zone), so every
  machine gets the same date and hour. The machine's own setting comes back when the session ends.
- **A test trigger.** `RAC1_GOTO` counts this machine's game frames and only the host was given it.
  `RAC1_MULTIHERO_GOTO=<level>@<n>` asks for the game's level change, as `RAC1_GOTO` does (`level_change_request`,
  `level_exit_to`), at player 2's n-th frame since placing: on every machine at the same frame. After the load player 2
  is placed again (section 31's `place` at the next play frame with the hero alive).

What the load itself does to the lockstep is the open question. The load runs inside one game frame (the EE
coroutine's vsync waits; 4.1 of rollback-state.md found the pages differing only in that frame), and the desync hash
after it says whether the machines still agree.

Runs requested: net pv1 (both machines) with `RAC1_MULTIHERO_GOTO=1@600` (Veldin to Novalis): no hang; 0 desyncs after
the load; player 2 placed again on both; the counters equal. The same locally (`RAC1_MULTIHERO=2 P2=mirror`), for the
placement.

## 41. The memory card over the network

The 530a591 runs (`r53_report.txt`). `GOTO=1@600` is clean on both machines, but pv1 starts on level 1, so that run only
reloaded the level. `GOTO=2@600`, a real change, is clean locally. Over the network both machines changed level, but
they parted from tick 1260, and player 2 was placed on level 2 on neither machine. The tick dumps at 1260 (after the
load) differ in a few places:
- **0x13d298..0x13d2a0 and 0x13d34c**: the save block 0x13d290 (memory_card_ops.cpp). Host 0 0 0 and -10 ("no card",
  mc_sync's result at +0xbc); guest 2, 0x1c78, 1 and 0. The level change saves (level_exit.cpp), and each machine's
  virtual card answered from its own contents: the host had no card, the guest had one. A card call's answer is the
  simulation's.
- **0x5386b0..0x53a7ff** (8 KB): probably the save being built, which only the machine with a card wrote.
- **0x167280..0x1673ae**: camera floats just past the swapped 0x167290..0x167300; possibly a consequence of the above.
  To be checked after this fix.

Now **every machine holds the host's card** while playing. At the join the host sends its card (`kMsgCard`, a block
before `kMsgDone`: its files with their order and times, the open files, the listing, any pending command;
`mc_net_image`). The guest holds it in memory only (`mc_net_mount`: nothing is written to its own card folder) and
gets its own card back when the session ends (`mc_net_unmount`). So the guest's real saves are untouched: until now a
guest's level-change save would have written the host's world over a slot of its own card. Files written during play
are stamped with the console clock (`card_now`: the network's clock of section 40, the same everywhere). This is
for the card form (`RAC1_SAVE_FORMAT` unset or `card`, the default). The r1s form's slots (save_system) are not sent
yet.

For player 2 not being placed after the load: if 600 frames pass after a load with player 2 not placed again, one
line now gives the game mode, player 1's health and the refused spawns.

Runs requested: net pv1 with `RAC1_MULTIHERO_GOTO=2@600` (no desync after the load, "player 2 placed" on both
machines; otherwise the new line, and tick dumps at the first two checks after the load); local mirror GOTO=2 again
(the second placing at 4730).

## 42. The runs of 4c38d3d: the host's card works; scenes drawn in player 1's view

`r4c_report.txt`:
- **The card**: the guest printed "the host's memory card held here (304 bytes)", the save block no longer
  differed, player 2 was placed on level 2 on both machines, and `GOTO=2@600` had 0 desyncs to tick 2399 with
  player 1's view everywhere.
- **Own view through the arrival scene**: with the guest on `NET_VIEW=own` the machines parted only during the mode 6
  arrival (ticks 1260..1920) and agreed again from 1980. What differed: a buffer at 0x5386b0..0x53a7ff (8 KB), floats at
  0x167280..0x1673ae, and the words 0x15ed40 / 0x15ed50. Those two are not pointers: they are the main loop's 64-bit
  sum of its frames' T1 counts and the vsync callback's time (`vsync_callback.cpp`; their second byte looks like an
  address). They are host timing, different on every machine whatever the view, which is why the comparisons ignore
  them. The other two came from player 2's own view drawn during the scene: player 2's cameras hold no scene, and its
  drawing left bytes the simulation reads.
  Now **in a scene (game mode 2 or 6) every machine draws player 1's view**, which is the scene's camera: `one_view`
  does not put player 2's cameras in, and the picture's view block is dropped for that frame, so the host shows the
  drawing as it is. Both players watch the same scene, as they would side by side.
- **Local mirror: player 1 put back at 4670, player 2 placed again at 4730.** Placed again means a level load: the
  original's restart, which runs only when player 1's flag is still set at the frame's end. In mirror both heroes walk
  the same moves 1.5 units apart, so the hazard that took player 1 most likely took player 2 a moment later, with no
  living player to join. That is the intended rule (section 32: both lost, the level restarts), and player 2 is placed
  after the restart. To be sure, `deaths_check` now prints when a lost player has no living one to join (`player 1
  and 2 lost with no living player to join: the level restarts`, once per change).

Runs requested: net pv1 `GOTO=2@600` with the guest on `NET_VIEW=own` (0 desyncs through the arrival); local mirror
GOTO=2 (the new line near 4730).

## 43. 8ccf47c made the own view worse: the picture's swap left half done

The 8ccf47c run (`r8c_report.txt`): with the guest on own view, `GOTO=2@600` parted at tick 1260 and never came back
(1.1 MB differed by 2040). On 4c38d3d it had come back at 1980. Section 42's change sat in `one_view`, which is shared
by the drawing and by the host's picture (`view_swap_one`, around prepare and draw). When a scene began between the
last own-view drawing and the picture of it, the picture's swap in exchanged player 2's view block but `one_view`
refused the cameras. Its swap out then saw the cameras "not in" and returned early. Player 2's view block stayed in
the simulation's memory for good (the view block feeds `point_on_screen` and its ~40 callers: section 19), and the
machines parted for good.

Now:
- The scene rule is at the drawing's call only: in a scene `stage_hook` does not call `one_view(true)`; `one_view`
  itself is as before.
- The picture's swap keeps its own state (`g_view_swapped`). It swaps in only when the last drawing was player 2's view
  (`g_view_block_ok`, set at the Render stage's end), and it always swaps out whatever it swapped in. The block is
  never cleared while a swap may be in.

The local mirror run: the line at 4729 says both players were lost with health 4. A fall (out of the map: hero_update's
bounds, or a level's pit) sets the lost flag through `hero_lost` without touching the health. In mirror both heroes
walk the same moves 1.5 units apart, so they fell together, and the restart is the rule.

Rerun requested: net pv1 `GOTO=2@600`, guest on own view.

## 44. 77ec360: back to the scene-only parting; what is left

The 77ec360 run (`r77_report.txt`): with the guest on own view, net `GOTO=2@600` is back to the 4c38d3d result. It is
out of sync only during the arrival scene (ticks 1260..1920) and in sync again from 1980. Player 2 is placed on both
machines and the counters are equal. Windowed heroes-own is clean at 59 / 58 fps. The same three ranges differ:
- 0x5386b0..0x53a7ff (Novalis' physical addresses): on the host, regular 16-byte packet or vertex records; on the
  guest, other bytes.
- 0x167280..0x1673ae: a 4x4 matrix with slightly different rows (Novalis' scripted camera record: novalis_scenes.cpp
  names "the current camera 0x167280" for the moby with uid 5).
- 0x15ed40 / 0x15ed50: host timing (section 42).

Player 2 is placed only when the arrival is over (mode 0, `extra_heroes`), so during the arrival every machine draws
player 1's view. The parting therefore comes from bytes the guest's own-view frames on level 1 left behind, which the
arrival's scripted camera starts from: the matrix's rows differ slightly, as a smoothed camera's would. The arrival's
camera may lerp from the camera words the last drawing left, and the moby pass's packets come from that camera. When
the scene ends and the play camera takes over, the bytes are rewritten and the machines agree again.

Which words those are is the leak finder's question (section 28): `RAC1_MULTIHERO_LEAK_FIND=1` on the guest over the
level change logs the code that reads bytes the drawing changed. Once named, each gets the same treatment as
`kLeakCuts` (put back after the drawing, on every machine).

## 45. fps: what the two heroes cost, and the first cut

On the PC, windowed heroes-own runs at 56..59 fps and the single-hero game at 60. What the two heroes add per frame:
- player 2's frame: two swaps of its context, its hero and camera updates;
- the moby pass's context changes (section 36: 94k over a 4200-frame idle run, about 22 a frame), each a swap;
- around the drawing: the isolation's save and put-back (every moby record and pvars), the lay of player 2's
  context with its words moved (section 34), the parking, the own view's cameras;
- the drawing itself (the one per machine; with the second view off).

A swap moves player 2's context, about 85 KB since section 35's animation layer pool. `exchange` and `copy_in` went
byte by byte through the accessors (a read and a write accessor per byte, plus the buffer), roughly 4 million accessor
calls a frame at 22 swaps. They now go a page piece at a time: one `ee_ram_ptr_write` / `ee_ram_ptr_read` per piece
inside a 4 KB page, so a journal still saves the pages written, then `memcpy`. The lay of section 34 tests each word
against one span first (the lowest to the highest range) before the per-range test, since most words are floats.

To see the rest, the 600-frame line now has a costs line: `frame N costs, ms per frame: player 2's frame ..,
moby pass context changes .., drawing prepared .., drawing .., drawing undone ..` (steady clock, the last 600 game
frames).

Runs requested: windowed heroes-own (fps, and the costs lines from both windows), and headless `P2=idle` (the costs).
The numbers decide the next cut: a lighter swap for the moby pass (only the hero block, moby 0, the inventory, bolts and
health, instead of every range), the isolation's moby save limited to the mobys the drawing can write, or pipelining
back for the drawing.

## 46. The scenes' drawings were outside the isolation

The leak finder over the level change (77ec360, guest own view; `leak_lvl2_77ec360.txt`) found two bursts of
accesses. The first is at ticks 600..660: the level exit, `screen_fade`'s loop, the moby pass and texture uploads,
`render_view_setup`, and a `memcpy` reading the view rows at 0x1670f8... The second is at 1209..1211, inside the
arrival: projection and screen setup at 0x16d254.., the ocean, the shadows, `world_hand`, the nanotech orbs. Almost all
of them are drawing code, and they run outside the stage the isolation covers.

The reason: the hook's Render stage was opened in `render_frame_gate`, the play frame's drawing. The scenes and the
arrival draw through `mode2_draw` and `ship_sequence_draw`, which call `render_frame` directly, as do the screens and
the Vendor. Those drawings ran with no isolation, no laid context and no parking. In play, each machine's drawing state
(packets, texture chains, the view rows) follows its own view, and the isolation keeps it out of the simulation.
Through a scene, the unisolated drawing started from that state and wrote into bytes the simulation reads, so the
machines parted until play resumed and the isolation took over again.

Now:
- **The Render stage is opened in `render_frame` itself**, so the hook covers every drawing of a frame, whoever calls
  it. Single player: the hook is null, nothing changes. `second_drawing` (the local two views, off over the network)
  calls `render_frame` from inside the hook; the hook's parts are all guarded by `g_second`, so it re-enters only the
  footprint probe's hook.
- **Player 2's own view is drawn only in play (game mode 0).** In scenes, menus and the Vendor every machine draws
  player 1's view, the scene's camera or the one behind the menu. Section 42 tested modes 2 and 6 only; with the hook
  now on the menus' and Vendor's drawings too, a P2 camera would have been drawn behind them.

Rerun requested: net pv1 `GOTO=2@600`, guest on own view (0 desyncs through the arrival); local `SCENE_AT=1@300`
windowed (player 2 hidden in the scene: the parking now has the scene's drawings too); windowed heroes-own sanity.

## 47. The runs of 08697f8: fps settled; the arrival still parts with the own view

`r08_report.txt`:
- **fps**: windowed heroes-own at 59.5 / 59.9 fps, 0 desyncs. The costs line (ms per frame at frame 3000,
  host / guest): player 2's frame 0.20 / 0.23, moby pass context changes 0.23 / 0.27, drawing prepared 0.13 / 0.15,
  drawing 2.0 / 2.1, drawing undone 0.23 / 0.25. The two heroes add about 0.8 ms a frame. Pipelining the drawing back
  (section 24's cut) is not worth its risk at these numbers. The fps item is closed unless play shows drops.
- **Headless idle**: clean, bolts and health as in the earlier idle runs (7f2a75e's memcpy swaps change no result).
- **Scene trigger, windowed**: clean, player 2 hidden.
- **Net `GOTO=2@600`, guest on own view**: still out of sync at the 12 checks from 1260 to 1920, then in sync again.
  Section 46's change did not touch it, so the scenes' unisolated drawings were not the carrier. The desync hash
  covers only part of RAM (player 2's context, the seed, the moby records, the collision state, the particles), so
  bytes outside it may already differ at the exit (tick 600) with no desync line, and feed the load or the arrival.
  Next: full dumps at 540 / 600 / 660 / 1260 on both machines, to find the ranges that differ before the exit and
  are outside the hash.

## 48. The arrival's parting: the spawned mobys' pvars a level load leaves as they were

The dumps of 08697f8 (`r08_dumps.txt`): at tick 1260 the only range that differs is 0x5386b0..0x53a7ff (8 KB). It does
not change on either machine from 540 to 1260, and it already differs before the level exit. Nothing writes it during
the scene.

On level 2 that range is the **spawned mobys' pvars**. `level_load` clears the moby records (`mem_fill32` over
(n1 + n2) x 0x100), sets the spawned pvars' start (*(0x15ffe8)) and reserves n2 x 0x80 bytes after it, but does not
clear them: they keep whatever the memory held on the last level. On level 1, with its own layout, that range was a
drawing buffer, and each machine's buffer held its own view. The desync hash includes those pvars ("pvars" part), so
the machines were reported out of sync from the first check after the load until the spawns had overwritten the slots
(1980). A spawned moby that reads a pvar before writing it would part them for real.

Now, while a network game plays, the load clears those pvars too (`g_level_load_clear_spawn_pvars`, set at
`enter_playing`, cleared when the session ends; frame_stages.h). Every machine then has the same zeros. In single
player the flag is false and the load is the original's.

The ~1 MB that differs at ticks 540..660 outside the hash (0x320084.., 0x480084.., 0x460000.., 0x1fe700.., 0x1acc08..,
0x16d201.., 0x15f410..0x161237, 0x1bce.., 0x1c4520..) is each machine's drawing: packets, texture chains, the view
rows, the moby pass's lists, all built from its own view. The isolation keeps the simulation from reading them during
play (sections 22..30), and the level-2 load overwrites them. The pvars were the one place where a load put
simulation state over such bytes without clearing it first.

Rerun requested: net pv1 `GOTO=2@600`, guest on own view: 0 desyncs through the arrival.

## 49. dfe3178 did not end it: the exit layout, and logs instead of dumps

The rerun of dfe3178: the arrival still parts from 1260, with 0x5386b0..0x53a7ff the only difference. So either the
cleared range is not that range, or another layout is in force when the hash reads it.

There is a second layout. `level_exit` (level_exit.cpp, the transition between two levels) puts its own moby list at
`list` (the end of the loaded data): records list..list+0x4000 (cleared), the spawned pvars at list+0x4000 and the
particle pool at list+0x6000, neither cleared. With *(0x15ffe0) = list+0x3f00 and *(0x15ffdc) = list, the hash's
"pvars" part is 0x1f80 bytes from list+0x4000, over memory the last level used as it liked.

This commit:

- While a network game plays (`g_level_load_clear_spawn_pvars`), `level_exit` also clears list+0x4000..list+0x8000
  (the pvars and the first 0x80 particle records; the pool is empty there, *(0x160174) = -1). Single player is unchanged.
- Both loads print their layout on stderr when the flag is set: `[level] load: mobys a..b (n spawned, m free), pvars p,
  cleared x..y` and `[level] exit layout: mobys .., pvars .., particles .., cleared x..y`. Compare them with 0x5386b0.
- `RAC1_NET_WATCH=<addr>:<size>` (dev_net_play): after each tick in which those bytes changed (and every 600 ticks), one
  line with the hash, the game mode and the moby layout (*(0x15ffd8), *(0x15ffe0), *(0x15ffdc), *(0x15ffe8)); at most 400
  lines. The tick at which the range first parts, and which layout the game was in then, show side by side in the two
  logs, with no dumps (the PC disk is short).

Rerun requested: net pv1 `GOTO=2@600`, guest on own view, both machines with `RAC1_NET_WATCH=0x5386b0:0x2150`; the
`[level]` and `[net] watch` lines of both logs.

## 50. 0x5386b0 is not in the hash: the parting is in what the dumps do not hold

The watch run of 7ba5bb1 (`r7b_report.txt`) found that the host's P1-view drawing writes 0x5386b0..+0x2150 on level 1
at ticks 96..120, and the guest's P2-view drawing never writes it. The range differs from tick 96 to the end. Yet the
checks agree from 96 to 1200 and again after 1920. So the sim hash does not read that range: if it did, every check
from 96 on would differ.

No part of the hash points there either. The pvars of both layouts are at 0x8731c0 and 0x1d2ad80 (the `[level]` lines).
The moby records are at 0x86f1c0 and 0x1cec780. The kList ranges and the collision's ranges are overlay addresses in
0x13c..0x197xxx.

So the dumps' one difference is a drawing buffer (each view its own, as expected). The bytes the checks of 1260..1920
disagree on are **outside EE memory**: player 2's context (`g.ctx`, the "p2:" parts, held on the host side while
player 1 runs) or the native collision state (the "coll" part). A RAM dump cannot show either. This fits the earlier
suspect (section 44): the arrival camera reads own-view leftovers, and player 2's camera ranges are in its context.

`RAC1_NET_PARTS=<from>-<to>` (dev_net_play) logs `[multihero] parts (tick, frame N; layout...)` at each checksum tick in
the window, at that tick on every machine. The "out of sync" parts line comes when the other machine's hash arrives,
which is a different tick on each machine, so it cannot be compared. The parts line now also prints the moby layout,
the particle pool and the game mode.

Rerun requested: net pv1 `GOTO=2@600`, guest on own view, `RAC1_NET_PARTS=1200-1980` on both machines; the parts lines
of both logs (14 lines each).

## 51. The arrival's parting is player 2's camera range, frozen one step apart

The parts run of a3e7c7e (`parts_a3e.txt`): exactly one part differs, `p2:166dc0` (player 2's "cameras: the view and
the fixed words", 0x166dc0..0x167020), at every check from 1260 to 1920. Everything matches at 1200 and at 1980. Over
the run, both machines step through the same 79 values of that part. The guest, which shows player 2's view, takes one
value past the host's last one and freezes there. Player 2 is not updated in the scene (mode 6), so the range keeps that
value until player 2 is placed on level 2 and its camera runs again.

Player 2's camera ranges are in EE memory on a guest at two moments outside player 2's own frame. Both happen only
where player 2's view is shown:

- the drawing (one_view in the Render stage), where `cameras_keep` already puts the bytes back;
- the host's picture (prepare / draw, `view_swap_one`). Here nothing was put back: any write into the camera ranges
  while the picture had them in place went into player 2's context at the out half.

In play, the next player-2 frame overwrites such a write, so it only shows when player 2 stops at a level exit.

Now the picture's swap keeps the camera ranges at the in half and puts them back before the out half (`g_picture_cams`).
Player 2's context leaves the picture as it entered. Each time bytes are dropped this way, the first 20 times print
`[multihero] game frame N: the picture changed n bytes of player 2's cameras (mode m): dropped`. If the run parts
again and no such line appears, the writer is elsewhere (the drawing's own put-back is the other place).

Rerun requested: net pv1 `GOTO=2@600`, guest on own view, `RAC1_NET_PARTS=1200-1980`: 0 desyncs, and any "picture
changed" lines.

Result (6344325 + rac-engine d955e15): net pv1 `GOTO=2@600` with the guest on own view gave 0 desyncs through tick 2399
on both machines. The guest logged one drop, at game frame 3409: 241 bytes in mode 6, the level exit. Windowed
heroes-own: 0 desyncs, 59.5/59.9 fps, the guest's window follows player 2. This is the network build (build-net-stable).

## 52. M4 done; next, more than two heroes

M4's rules hold over the network across a planet change: soft deaths, the nearest player's targeting, pickups,
scenes, the level change. The design for three and four heroes is [multi-hero-n.md](multi-hero-n.md). It needs no new
machinery. Each piece above becomes per extra player: N1 makes that refactor with no change of behaviour, N2 adds local
runs, N3 the network, N4 join and leave.

## 53. The parts of a context left behind in the moby pass (28 December 2026)

Section 36's rule changes the context about a hundred times in a pass on a busy level (Kerwan, two heroes: 117 changes a game frame), and since
sections 35 and 51 each change moved every range of `kList`, some 73 KB each way. A moby's update reads a few hundred bytes of them.

Now the ranges an update rarely reads are nine **parts** (`src/game/ovl/player_parts.h`): the hero's animation layers, the cameras, the
cameras' fixed words, the HUD's elements, the weapons' effects, the pad's history, the view's matrices, the ammo counts and the collision's
posed joints. Between two mobys' updates (`upd_switch_between`) they stay whose they are; only the rest changes hands: the hero's block, the
view's place, the inventory, the bolts and a few words. What reads or writes a part says so first:

    player_parts_need(kPartPose);  // (a test of one word when nothing is away: one player, or outside the pass)

The first call in an update whose player's part is away has `parts_take` exchange it (through player 1, as a whole change does). Everything
else finds a context whole: `upd_switch`, `swap_player`, the Vendor's start, `players_context_copy` and the end of the pass settle the parts
first. A mod's code reads the game's memory on its own (`api->ram`), so a callback in a moby's update has all of them asked for before it runs.
Every machine still computes the same bytes: the order of the exchanges is `kList`'s, and nothing that is away can be read.

**Which functions ask.** `RAC1_MP_PARTS=census` with `RAC1_BRIDGE_GUARD=census` leaves the changes whole and counts who reaches the parts in the
pass; `RAC1_MP_PARTS=trap RAC1_BRIDGE_GUARD=trap RAC1_BRIDGE_RANGES=tools/bridge/player_parts.txt` stops at the first access to a part that
is away. New code that a moby's update can call and that names an address of `player_parts.txt` (or goes through `cameras.h`, whose
accessors ask by themselves) needs the call; the trap finds one that is missing.

**Around the drawing** (section 23's isolation) the bytes put back are compared 32 at a time, and the view's block and the cameras are copied by
words: the same bytes put back, counted as before.

**Checked**: the whole of the game's memory after every step, against dev 0048d539: one hero with random pads for 2,000 game frames and two heroes
for 1,600, on the 19 levels, and two on Kerwan with the Suck Cannon, the Bomb Glove, the Devastator, the Blaster and the Pyrocitor: the same bytes.
The trap stops nowhere on Kerwan and Novalis; in the Wii U port's build of the same code, which watches the hero's block too, nowhere on the 19
levels, nor on Kerwan with fifteen weapons and gadgets. Rooms with a 0.9.2, 3,600 steps, hosting and joining, Co-op and Shared, and one Separate:
every step the same. (There before this, and as before: a PC of dev that joins a 0.9.2 host in the first seconds can differ at one fingerprint in
the second hero's zones, 12 bytes at 0x15f608 which the drawing writes, and is repaired by the next.)

**What it gives**: the main thread's own time a game frame, headless on the integrated GPU (Ryzen AI 9 HX 470, its fast cores), the middle of three
runs, before and after: two heroes on Kerwan 2.81 and 2.38 ms, Batalia 2.84 and 2.61, Kalebo III 2.20 and 1.97, Novalis 2.11 and 1.95; four heroes
on Kerwan 4.56 and 3.64, Kalebo III 2.70 and 2.39. One hero: as before (Kerwan 2.07 and 2.01, Batalia 1.84 and 1.91). `RAC1_MP_PARTS=0` is the
whole change of before.
