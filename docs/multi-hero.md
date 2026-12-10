# Two heroes: real multiplayer in RAC1 (design)

Work in progress, for developers. Nothing here changes the game unless a testing switch turns it on.

The online lockstep that exists now (`src/_devtools/dev_net_play.h`, rac-engine `docs/online.md`) keeps the same game in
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

M0 is in this branch now. The order after it follows what each milestone needs: M1 needs M0's list, M2 needs M1, M3 and M4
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
