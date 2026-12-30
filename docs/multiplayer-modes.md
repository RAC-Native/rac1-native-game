# RAC1: the two multiplayer modes, synced and free (design)

Status: design, 2026-12-11. Nothing here is built yet. It follows Daino's direction of 2026-12-11. The engine's side
is rac-engine `docs/online.md` 9.21. What exists today is in [multi-hero.md](multi-hero.md),
[multi-hero-n.md](multi-hero-n.md) and [multiplayer-menus.md](multiplayer-menus.md).

## 1. What Daino asked for

Two modes. The engine is to offer both to every game.

**Synced** (mainly local split screen, network kept). The guiding model is Deadlocked's co-op, brought to the other
chapters (Daino, 2026-12-11). The structure differs: only RAC3 has missions that reuse parts of a level with other
spawns; RAC1 and RAC2 follow the normal game's planets and story, played together. One world, every player in it, one level at a time. Everything is
shared: progress, and also weapons, ammo and bolts. When one player opens the pause menu everyone sees the pause; when
one opens the Vendor everyone sees the Vendor.

**Free** (mainly online). Progress is shared, but nothing blocks anyone:
- Players can be on different planets at the same time, each doing their own tasks. When one finishes something and
  unlocks it (a gold bolt, a gadget, a planet), it is unlocked for everyone.
- Nothing pauses the game: not the pause menu, not the Vendor, not the weapon quick-select (even when the settings ask
  it to pause).
- A cutscene does not stop the others. A player who is near it sees it happen in the world from their normal game
  camera: the characters' animations, the sounds and the voices, as a spectator in third person.

**Co-op for N players in the engine** (Daino, 2026-12-11): synced mode is played online as well as in split screen,
and is built in the engine for N players from the start (rac-engine `docs/online.md` 9.22). Deadlocked's own co-op
is adapted onto it later, keeping its original two-player experience and allowing more players. RAC1's players.cpp is
the model's first user.

## 2. Where today's work stands

Today's network play is one lockstep world: every machine runs the same game, only pad records travel, and every
player is on the host's level (multi-hero.md 2). It already has:
- up to four players, local and over the network, each a context swapped around the hero's stages;
- each player's own part: weapons, ammo, bolts, health (M3: the R1PP part, the guest's own save);
- drop-in and leaving (multi-hero-n.md 11, 14), a guest going to the host's level by itself (U2);
- split screen up to four views, each view's HUD;
- an extra player's pause menu and Vendor, full screen for them, the world held for everyone (S4);
- scenes started in an extra player's context, the others hidden (M4, 12.24).

(This section is the state of 11 December 2026. Since then, 22 December 2026, ac7a7b5f: in **Co-op** (synced) weapons,
ammo and bolts are one inventory, `items_shared`, section 8; in **Shared** (free) they are shared too, live and between
planets, by progress events: weapons and gold weapons OR-ed, bolts and ammo kept by each member's gain and spend
counters, `progress_map.cpp`, Daino, 20 December 2026. Only health, the hero and the quick-select ring stay each
player's.)

## 3. The state, split in three

Every byte of the game's state belongs to one of three parts. The modes differ only in who owns each part and how it
travels.

| part | what it is in RAC1 | synced | free |
|---|---|---|---|
| **Progress** | the campaign: gold bolts, planets and their coordinates, gadgets and items got, infobots, story and level flags (what the level change writes into the save game, 0x24d430), skill points, unlocked options | one copy, in the world | one copy per machine, kept equal by merging events (section 5) |
| **Player** | position and hero state; health; the quick-select ring | the player's context; weapons, ammo and bolts shared (one inventory) | the player's own, in their own save; weapons, ammo and bolts shared by progress events (section 5) |
| **World** | the level being played: mobys, enemies, particles, the camera's scene, sound | one world, lockstep | one world per level that has players (a room, section 4) |

The first probe (F0) writes this table down byte by byte: which EE ranges are progress. The save game's block
(0x13d290, the one the host's card carries at a join) and the level-state records are the start.

## 4. Free mode: rooms

RAC1 has one EE memory, so a machine runs one level. Players on different planets therefore run different worlds,
each on its own machine. Players on the same planet share that planet's world.

**A room is the players on one level.** A room is today's synced play, with its lockstep, its drop-in and its leave:
- A player who travels to a planet with nobody on it plays alone: a room of one, no lockstep, no waiting for anyone.
- A player who arrives where others are joins their room by drop-in (the state at tick T, U2's travel first). The
  room's host is its first player; if it leaves, the next takes over (a new room host means a new lockstep: the room
  is formed again from the old host's last state, as a drop-in of everyone at one tick).
- A player who leaves for another planet leaves the room (N4) and loads the new level alone.

So free mode reuses all of today's lockstep for the players who share a planet, and needs no lockstep between planets.
Between rooms only two things travel: progress (section 5) and presence (who is where, for the menus).

**Local players in free mode.** Players on one machine share its one world. They are always in the same room. A
machine's split screen therefore cannot show two planets; free mode is one planet per machine. That is fine for
Daino's use (free mode is mainly online).

## 5. Free mode: progress shared by events

Progress only grows: a gold bolt once got stays got, a planet once open stays open. So it can be shared without
anyone waiting:
- Each machine watches its progress ranges (F0's map) after each game frame. A change is a **progress event**: (kind,
  id, value), for example (gold bolt, planet 3 bolt 2, got).
- Events go to the session's host, which keeps the campaign's log (it numbers them and stores them in its save) and
  sends each to every machine.
- Merging never conflicts. Each kind has a rule: a flag is OR, a counter is max, a set is union. Two players who get
  the same thing at the same moment make one event in effect.
- A machine applies an event:
  - to the save game's bytes at once (what the next level load reads);
  - to the level being played when the event is about it, by a per-kind applier (the gold bolt moby removed, the
    planet's coordinates on the ship's list). Kinds without an applier take effect at the next load.
- In a room, an event is applied at a tick every member agrees on (it rides in the room's lockstep stream as a world
  record), so the room stays in sync.
- A machine that joins the session gets the log (or its merged state) before its first frame, like the card today.

**What the player keeps.** Health and the player's own options stay theirs (the R1PP part, written to their own save
at the end). Gadgets (the Swingshot, the Hydrodisplacer...) are progress: once one player gets one, everyone has it
(Daino, 2026-12-11). Since 20 December 2026 (Daino) weapons, ammo and bolts are everyone's too, also between planets:
`progress_map.cpp` kinds kWeapons and kGold (OR) and kGain/kSpend (each member's counters of bolts and ammo[slot] that
came in and went out, applied by every machine). Two players may hold the same weapon; they draw on the one count.

## 6. Free mode: nothing pauses

In a room, the world runs for every member, so no player's menu may hold it. Alone, a player could pause their own
world, but the rule is the same for simplicity and for when someone arrives.

- **Weapon quick-select**: the wheel opens without slowing or stopping the world (the setting is ignored in free mode).
  It reads the player's own inventory.
  (18 December 2026: with more than one player on, split screen or network, the setting is ignored in every mode, synced
  included: `advanced_world_paused` reads pad 1 and holds player 1's frame alone, so the other heroes went on and player 1
  hung in the air. `advanced_world_paused` is false while `players_on()`, the same on every machine.)
- **Pause menu and Vendor**: the original menus stop the world (game mode 5). In free mode they are drawn as an overlay
  for the player who opened them while the world runs. That player's hero stands idle (its records are zero while the
  menu is open), and the menu's input is local. Two ways to build it:
  - (a) run the original menu code in the player's context each frame while the world's frame runs too. It writes
    the game's global menu words, so it must be isolated like the views' drawings.
  - (b) native pages: a pause page (resume, options, leave) and a Vendor page over the game's own tables (the prices,
    the purchase function writing the player's inventory). These are host-drawn like the Multiplayer pages.
  The recommendation is (b): the menus' pages (U4) are native anyway, and (a) fights the original's single mode.
- Saving from the pause menu writes the player's save (their part plus the shared progress).

## 7. Free mode: cutscenes in the world

Today a scene (game mode 2 or 6) stops gameplay for everyone in the world: input, camera and HUD all switch.

In free mode, a scene belongs to the player who started it. The others keep playing in the same world:
- **The scene's player**: the scene as now: its camera, letterbox, no control, the dialog. Their records are ignored
  while it runs.
- **Everyone else in the room**: game mode stays 0 for them. The scene's actors (mobys it animates), its sounds and
  its voices play in the world, heard positionally from where the player stands. The camera stays theirs.
- At the end, the world is as the scene leaves it, for everyone (a door opened, an enemy spawned): the world is shared.

**Two scenes stay shared** (Daino, 2026-12-11): the start on Veldin, where the planet cannot be left yet and Ratchet
meeting Clank is everyone's, and the finale. These are played as in synced mode for every player in the room.

This needs the game mode, the camera and the HUD to become per player while the scene's actors stay world state.
Today's player contexts already hold the camera; M4's scenes started in another player's context are the start. The
second probe (F4) maps what mode 2 and 6 change: the scene's moby updates, the camera, input, HUD, the dialog stream,
the music. Expected hard parts: scenes that move the hero (the scene's player teleported), scenes that load or change
level, and the dialog stream heard positionally instead of full volume.

## 7b. Free mode: the end of the game

The finale ends the game for everyone (Daino, 2026-12-11):
- The players on the finale's planet see the final scene together (a shared scene, above).
- The others do not see the final scene. Every player then sees the credits, which can be loaded from anywhere.
- After the credits, the New Game+ question (yes / no) is asked of the host (or of the player who finished the game).
  The others see the same box with "<name> is choosing..." in place of the buttons, and follow the answer.

## 8. Synced mode: shared inventory, shared menus

Synced is today's play with two changes:
- **One inventory.** Weapons, ammo and bolts are shared: the player contexts stop swapping the inventory pieces and
  the bolts; each player keeps their own hero, position, health and camera. A pickup by anyone fills the one
  inventory; a weapon bought by anyone is everyone's. Health stays per hero (Daino, 2026-12-11).
- **Menus for all.** The pause menu and the Vendor opened by any player are shown to everyone: the world holds, every
  view shows the menu, and the player who opened it drives it (S4 already lets them drive it; the other views showing
  it is the new part).

**Deaths: a countdown** (synced only; Daino, 2026-12-11, as Deadlocked's Gladiator co-op). When a player dies, a
countdown starts and is shown to everyone. If another player is still alive when it ends, the dead player comes back
beside them (today's revive). If every player is dead before it ends, the level is soft reset: everyone starts again
from the last checkpoint, as the original's death does with one hero. Free mode keeps today's rules (a dead player
comes back beside another player in the room, or at the checkpoint when alone).

Online nothing pauses Co-op either since 26 December 2026 (section 17): the session's rules never carry the host's
Quick Select pause, which stays its own preference. Local split screen keeps its existing behavior.

## 9. Milestones

| step | what | proof |
|---|---|---|
| F0 | probe: the progress map (save block and level records: which ranges are progress, player, world; each item sorted) | a table in this document from a PC run across three planets |
| S1 | synced: one inventory and bolts (a switch on the contexts' swap list), menus shown to everyone | split screen and net: a pickup by P2 shows in P1's inventory; P2's pause shows in every view; 0 desyncs |
| S2 | synced: the death countdown (revive beside a living player when it ends, the level's soft reset when everyone died) | local and net: P2 dies, P1 survives: P2 back after the countdown; both die: soft reset; 0 desyncs |
| F1 | engine: progress events (rac-engine online.md 9.21: kinds, merge rules, the host's log, the join's snapshot) | engine tests: four machines, events at random, every machine's merged state equal |
| F2 | engine: rooms (a lockstep over a subset of the session's members; several at once) | engine tests: two rooms, a member moving between them |
| F3 | rac1 free mode: each machine on its own planet, progress events for gold bolts, planets, items applied at load | two PCs on two planets: a gold bolt got on one is in the other's save and menu |
| F4 | rac1 rooms: same planet = today's lockstep by drop-in; travel = leave, load, join | two players meet on a planet, play, one leaves |
| F5 | free mode menus: quick-select without pause, native pause and Vendor pages | in a room, one opens the Vendor and buys while the other fights; 0 desyncs |
| F6 | live appliers (a gold bolt vanishing in the world when another player gets it), events at a tick in rooms | the bolt disappears in front of a player |
| F7 | probe and build of in-world cutscenes (section 7), the Veldin start and the finale kept shared | the other player walks around while the scene plays, sees and hears it |
| F8 | the end of the game for everyone (7b): the credits on every machine, New Game+ asked of the host, "is choosing" elsewhere | the finale on one planet, the other player elsewhere: both see the credits and the answer |

Order: F0 and S1 first (small, and S1 finishes synced, which the split screen needs). Then F1-F4, the base of free
mode. F5-F7 after. The menus (U4-U6) gain the mode choice when they are built: U4 can start in parallel with F0.

## 10. Answered (Daino, 2026-12-11)

- Synced: health is per hero.
- Free: gadgets count for everyone.
- Free: the ending triggers for everyone (7b).
- Free: a short hold when a room's host leaves is fine.
- Shared scenes in free mode: only the Veldin start and the finale.
- New: synced mode's death countdown (section 8, S2).

## 11. Built

### S1, first half: one inventory and bolts (synced)

`RAC1_MULTIHERO_SHARED=1` (`src/game/net/players.cpp`, `items_shared`): the contexts leave out the inventory's ammo,
owned and gold pieces (player part sections 1-3) and the bolts (section 5). Every player then uses the game's one copy:
a pickup by anyone fills it, ammo spent by anyone is spent, a weapon bought by anyone is everyone's. Each player keeps
their own hero block (the held weapon is in it), health (section 6) and quick-select ring (section 4, the inventory's
fourth piece). The 600-frame `[multihero]` line prints the one bolts count for each player. A guest's own part brings
nothing of the shared sections; the host's inventory is the game's. Over the network every machine must set the switch
alike for now; the lobby's mode setting comes with the menus (U4, U5).

The second half, menus shown to everyone: today a pause menu or Vendor opened by any player (S4) is full screen and the
world holds. In split screen every view is under it already. Over the network each machine draws its own view, and
whether every window shows the menu is to be checked (run s1c).

Runs requested:
- (s1a) local, `RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=mirror RAC1_MULTIHERO_SHARED=1`, shipwalk with `RAC1_GOTO=2@600`:
  the bolts line shows the same count for both players and it grows with either's pickups; no crash; single player
  (switch off) RAMHASH unchanged.
- (s1b) net headless, two machines both with `RAC1_MULTIHERO_SHARED=1`, `RAC1_NET_AUTO_DRIVER=heroes`: 0 desyncs.
- (s1c) windowed net: the guest opens the pause menu (`RAC1_MULTIHERO_P2_START`-style press, or by hand): does the
  host's window show it too?

Results (rac1 18ba6fa, engine fed0bd3): single player with the switch off identical to 98aa285 (shots and RAMHASH).
(s1a) no crash; the pickups land in the one copy, but the 600-frame lines printed player 2's own (empty) section:
fixed to print the one count (the HUD reads the one copy: the shared sections are never exchanged). (s1b) 0 desyncs to
tick 2999. (s1c) the guest's pause menu shows on the host too (both machines in mode 3, 0 desyncs); behind the menu
the host shows player 2's view (the menu runs with its opener's context in place, so the picture behind is drawn from
its camera): to be made each machine's own later.

### F0: the progress map probe

`RAC1_SAVE_MAP=<path>` (`src/_devtools/dev_save_map.{h,cpp}`): the save's two lists (`save_items.h`: the game's items,
and each level's items in 20 copies) are read at the start and after each level load, and after each game frame every
item's bytes are compared with the frame before. A change is one line: the frame, the level, the game mode, the list
(and level copy), the item id and size, and the first 12 bytes that changed (`+offset old>new`). It only reads; the
RAMHASH must not change.

Run requested (f0): windowed or headless across three planets (Veldin, then levels 1 and 2: `RAC1_GOTO=1@N1,2@N2`), with
some play on each (bolts, a gold bolt if reachable, a gadget or weapon bought). Send the file and a note of what was done
at which frame. From it the table of section 3 is written item by item.

### S2, first form: the death countdown (synced)

`RAC1_MULTIHERO_COUNTDOWN=<game frames>` (`players.cpp`, `deaths_countdown`; 0, the default, keeps today's put back at
once). A lost player stays down for that many game frames (`[multihero] game frame N: player P down: back in F frames
if another player lives`). If a player is alive when it ends, the lost one is put back beside a living player (the
same revive as before; player 1 beside an extra player with the roles exchanged). If every player is down first, the
level restarts as the original's death does (`every player down: the level restarts`). Player 1's respawn flag (hero
+0x20b1, which overlay_frame_end reads to restart the level) is held back each frame while player 1 is down and someone
lives, so its hero lies as its death left it. Only simulation bytes: the same on every machine. Not shown on screen yet
(a countdown line on the HUD comes with the overlay).

Runs requested (s2a-s2c, with `RAC1_MULTIHERO_COUNTDOWN=600`):
- (s2a) local `RAC1_MULTIHERO=2 RAC1_MULTIHERO_P2=mirror RAC1_MULTIHERO_KILL=2:<n>`: player 2 down at n, back beside
  player 1 600 frames later.
- (s2b) the same with `RAC1_MULTIHERO_KILL=1:<n>`: player 1 down, no level restart, back beside player 2 after 600;
  watch that its hero lying down does nothing odd meanwhile (the open question of this first form).
- (s2c) both killed within the countdown (`RAC1_MULTIHERO_KILL` twice if it takes a list, or `RAC1_DIE_AT` for player 1
  plus KILL for player 2): the level restarts, both placed again.
- Over the network (heroes, both machines the same switch): 0 desyncs through s2a's case.

Results of s2a-s2c on 202f713 (PC): s2a right (player 2 down, back beside player 1 after 600); s2n over the network 0
desyncs. s2b: the countdown ran and the level did not restart, but player 1 never looked down: `RAC1_MULTIHERO_KILL`
only set the respawn flag (the death's end), so its hero stood in state 0 with its health. s2c: the restart came, but
"player 2 down" was told every frame until it (the all-down branch cleared the marks each frame, and they were made
again), the parts lines came again after the restart's placing, and the KILL fired a second time (it counts the
player's frames since its placing, which start again after the restart).

Changed after them:
- `RAC1_MULTIHERO_KILL=<player>:<n>:die` does the game's own death (as the debug menu's Kill Ratchet,
  `dev_kill_apply`: health 0 and the death state 0x3d, Clank's 0x47; another player's under its context in place);
  its animation ends in hero_lost, which sets the flag. Without `:die`, as before (the flag only). The KILL fires once.
- Every player down: player 1's flag is given back once and the countdown waits for the original's restart (the flag
  cleared by the game and player 1's health back) before it clears its marks (`the level restarted: every player's
  countdown cleared`); nothing is marked or told meanwhile.
- The parts lines after a placing come after the first and after each one on another level, not after a restart of
  the same level.

Runs of 1fcc3e5 (PC): s2a2 and s2c2 right (one "every player down", one "the level restarted", the KILL once);
s2b2's countdown right (die 1679, down 1787, back beside player 2 at 2387, no restart, no fade), but player 1's hero
did not stay down: its state stayed 0x3d (61) with health 0 while it stood up swinging, lay down and stood again (the
death state's end, run again each frame with the flag cleared). One stray "player 1 down" line one frame before the
restart (s2c2: player 1's own flag came with no one alive, and was marked before the all-down branch).

Changed after them:
- Player 1 held down: when its flag comes while someone lives, its hero block, its moby record (its pvars word kept) and
  the animation layers (0x186d40..0x18ecc0, as kList) are kept, and put back each frame of its countdown after the
  updates, before the flag is cleared; the revive or the restart ends it. `RAC1_MULTIHERO_DOWN_HOLD=0` turns it off.
- A player is marked down only while another lives (the last one down is the restart's).
- The split HUD with `RAC1_MULTIHERO_SHARED=0` shows no HUD in player 2's half either: not S1's (cause found below).

Runs of fb88729 (PC): s2b3 right (player 1 lies still from 1787 to 2387, then stands beside player 2 and plays on;
the camera held still meanwhile), s2b3n 0 desyncs, s2c3 right. S2's first form is done; its HUD line comes with the
overlay.

The split HUD: player 2's L3 never reached its half because the game reads the HUD button in gameplay_frame from pad 1
only (game_frame.cpp: `pressed(0x200)` asks the bolts' and the other elements, held 0xb4 frames), before the mobys,
and hud_update reads no button: 1d86020's pad exchange around a view's hud_update gave it nothing to read. It was never
seen before because the earlier runs pressed L3 for player 1 only. Now each extra player's view makes the same
requests when its pad's pressed word has 0x200 (`split_hud_button`, with its pad and part in place, inside the view's
journal). The own HUD over the network without split (`RAC1_MULTIHERO_HUD=own`) has the same gap: left for the overlay's
HUD work.

The rerun on a68656f showed no HUD in either half, but its press never fired: `P2_PRESS` counts player 2's frames since
its placing (placed at game frame 2007, so 3100 fell past the run's end). `RAC1_MULTIHERO_P<n>_PRESS` now takes
`g<n>` for a game frame, and logs each press (`buttons 0x0200 pressed`) and each view's L3 requests (`player 2's L3
asked its view's HUD elements`).

The f295be3 rerun: the press fired (game frame 3100) but the view never asked: the view read the pad's pressed word
(+0x1a4), which is the last game frame's edge, and a game frame's drawing can come after the next frame's pad reading,
where the held button is no longer an edge. The view now makes its own edge from the held word (+0x1a0) view to view
(`Player::view_held`). The press line is printed once a game frame.

### F0's first results (rac1 18ba6fa; runs f0 and f0b, headless, Veldin, Novalis, Aridia)

The game list has 47 items, the level list 11 (each in 20 level copies). What changed, and the first reading:

| item | what changed | reading |
|---|---|---|
| game 1 | the bolts total | player (synced: shared) |
| level[n] 4000 | bolts collected on planet n | player's count of a world event; free mode: per player |
| game 3, game 1003 | +1 each frame | timers (play time): neither |
| level[n] 3007 | on arrival +0 0>1, +2 a start value then +1 each 600 frames, +4 2 or 4, +7 0x80; level[8]'s +0 counts wrench presses | per-planet statistics: neither (or the player's) |
| game 17 | +0 rises in play, +2 / +4 step at arrivals | statistics: to read |
| game 14 | one byte per planet, set on arrival | planets visited: progress |
| game 20, level[n] 3001, level[n] 3004 (00>ff) | set on arrival | visited / the planet's own flags: progress |
| game 5 +f, game 12 +1 (ff>10) | on Novalis | to read |
| level[0] 3002 (0x800 bytes) | filled 0xff at the start, ~77 bytes rewritten when Veldin is left | the level's map or a mask of what is done: world state saved per planet (progress) |
| game 1004, level[0] 4001 | a Veldin event at frame 1224 | hit counts, confirmed in hero_input.cpp |
| game 16 +1f 80>00, game 1005, level[2] 4002, level[2] 3005 | a scripted Aridia event (the same in both runs) | 1005 and 4002 count deaths, 3005 tracks objects |
| level[2] 3006 +e4..+fc | set on arrival | the planet's state: progress |
| game 4, game 15 | written once at the start | the new game's settings |

Still missing: a gold bolt and a purchase (Daino's hand-played run), to find the gold bolts' and the items' rows.

### S3: synced mode's rules from the menus (2026-12-11)

Until now S1 (one inventory) and S2 (the countdown) were switches for runs only, so the menus' Co-op played with
neither. Now the menus' Co-op is synced mode, as Daino asked:

- `players_synced_rules(on, why)` (players.cpp): one inventory and bolts on, the death countdown 600 frames (10 s).
  `RAC1_MULTIHERO_SHARED` and `RAC1_MULTIHERO_COUNTDOWN`, when set, still win. Off puts the variables' values back,
  so a later session does not keep the rules.
- Over the network: setting byte 4 = 1 (`settings_of(driver, drop_in, synced)`, `synced_of`), given by "Open this
  game" in Co-op (the pause menu, the main menu's Host co-op). `net_play_start(..., synced)` sets the rules on every
  machine before any player is placed, so they agree. The scripted runs' heroes keep byte 4 at 0 (`RAC1_NET_SYNCED=1`
  turns it on), so earlier runs are unchanged.
- Locally: the main menu's Local turns the rules on.
- On screen (mp_page `down_draw`): "NAME is down: back in N s" (or "Player N ..."), one line per player down, for
  everyone, in 5 languages. It only reads `players_down_left`.
- Log: `[multihero] synced mode's rules (why): one inventory and bolts on, death countdown 600 frames`.

Runs: (s3a) net headless heroes with `RAC1_NET_SYNCED=1` on the host, `RAC1_MULTIHERO_KILL=2:<n>:die`: the rules line
on both machines, player 2 back after 600 frames, one bolts count for both, 0 desyncs; (s3b) the same without
`RAC1_NET_SYNCED`: no rules line, as before; (s3c) windowed, Daino: main menu > Multiplayer > Online > Host co-op, a
guest joins, one player dies: the countdown line on both windows; Local 2 players: the same in split screen; (s3d)
single player's hash as before.

## 12. F3: free mode on rac1, first form (design, 2026-12-11)

F3's proof (section 9): two machines on two planets; a gold bolt got on one is in the other's memory, its pause menu
and its next save. The engine's part is built (rac-engine online.md 9.21: `rac::net::Progress`, F1; rooms, F2). This is
the game's part: which bytes are progress, how a change becomes an event, how an event is applied, and the session
around it. Rooms (two machines on one planet) are F4; until then each machine plays its own planet alone.

### 12.1 The progress map (kinds)

The addresses are those the game's own code writes (`src/_devtools/dev_unlocks.cpp` lists them with the code that
writes each). Every kind below only grows in the original, so its rule is OR (a byte or a bit once set stays set):

| kind | bytes | id | rule | in free mode |
|---|---|---|---|---|
| 0 gold bolts | 0x14bec0[level * 4 + k] | level * 4 + k | OR | shared |
| 1 planets visited | 0x13dd40[level], with the visit order 0x13d510 kept by the applier (level_mark_visited) | level | OR | shared |
| 2 gadgets and items owned | 0x13d4c0[item], for the Gadgets and Items pages' ids (not the weapons) | item | OR | shared (Daino: gadgets for all) |
| 3 goodies | 0x13d388[i] (Zoomerator 0, Raritanium 1, CodeBot 2; the nanotech 4, 5 is the player's: its health maximum) | i | OR | shared |
| 4 skill points | 0x13d408[0..29] | point | OR | shared |
| 5 cheats unlocked | 0x15edc0[n] | n | OR | shared |
| 6 story and level flags (initial proposal) | See section 15.23 for the current classification of items 3001, 3004, 3005 and 3006 | by row | by row | shared |
| 7 gold weapons | 0x13e520[item] | item | OR | the player's (a weapon is the player's); listed to keep it out |

Not progress: the bolts, the weapons and their ammo, the health maximum (the player's part, R1PP); the timers and
statistics (game 3, 1003, 17; level[n] 3007); level[0] 3002 (it was rewritten, not only grown: F0 saw it filled then 77
bytes rewritten, so it is not OR-safe; it stays each machine's until it is read). A row is added to kind 6 only once a
probe shows it never clears a bit: F3a.

### 12.2 Steps

- **F3a, the map checked.** `RAC1_SAVE_MAP` (dev_save_map) also reports, per item, any bit that went from 1 to 0 (a
  row that is not OR-safe), and a hand-played run (Daino) takes a gold bolt, buys a gadget, gets a skill point and an
  infobot, so the kinds above are seen changing. The table in 12.1 is corrected from it.
- **F3b, the free session.** A net driver "free" (lobby Driver, `RAC1_NET_AUTO_DRIVER=free`): the session starts
  with `engine.progress` required and no Lockstep; every machine plays its own game from its own save, no extra heroes,
  no state transfer. Leaving and joining are the session's.
- **F3c, the watcher** (`src/game/net/progress_map.{h,cpp}`): the kinds' bytes kept as a shadow; after each game frame
  (in play and in menus, not during a load) each byte that differs from the shadow is recorded (`Progress::record(kind,
  id, byte)`) and the shadow updated. Only growth is recorded: a byte that lost bits (a new game, a load of an older
  save) is not an event.
- **F3d, the appliers.** An event polled is OR'ed into the game's bytes at once (all kinds above are global state, not a
  level's copy), the shadow updated first so the watcher does not send it back. Kind 1 goes through level_mark_visited
  (the visit order, the ship's map); kind 2 through item_give_quiet (what the Unlocks tab uses: the item's "seen" byte
  and its arrival message left out). Kind 6's level rows for the level being played are held until this machine leaves
  it (its live state would write over them at the level's exit), then OR'ed into that level's copy. Live effects (the
  gold bolt moby vanishing, a door opening) are F6.
- **F3e, the join.** First form (built): the union. Each machine's first look records every progress byte it already
  has, so the campaigns merge (what Progress does by itself). The option below waits for Daino's answer (12.3).
  The other way, the host's campaign wins: a guest asks for the state (Progress does at its start), its own
  progress bytes are cleared once (kinds 0-6), then every event is applied. Its player part (bolts, weapons, ammo,
  health maximum) stays its own, as M3 does. When the guest saves, its save has the campaign's progress and its own
  player part.
- **Testing hook.** `RAC1_PROGRESS_POKE=frame:kind:id:value` sets a progress byte as the game's code would (no game data
  in the cloud, and a gold bolt needs a hand), so the two-process headless run can prove F3: host on Novalis, guest sent
  to Aridia (`RAC1_GOTO`), the host's poke of gold bolt (1, 0) at frame 1200; the guest's 0x14bec0[4] is 1 within a
  second, and in its pause menu's gold bolt count.

### 12.3 Open questions (for Daino, not blocking F3)

- A guest's own campaign: today the host's wins at a join (12.2 F3e). Should a guest who joins keep what it had (the
  union of both campaigns) instead? The union is what Progress does naturally; the choice is only whether F3e clears.
  **Answered (Daino, 2026-12-11): the host's campaign replaces the guest's** (built: 15.5).
- The skill points and the cheats: shared like the rest of progress, or each player's own trophies?
  **Answered (Daino, 2026-12-11): shared** (kinds 4 and 5, as built).

### 12.4 Built: F3b-F3d, first form (rac1, with rac-engine f7da9d0 or later)

- `NetDriver::kFree` (lobby Driver "Free (own games)", setting byte 3; `RAC1_NET_AUTO_DRIVER=free`): `net_play_start`
  makes a `rac::net::Progress` instead of a Lockstep, phase "free"; no state transfer, no held frame; the session is
  pumped each frame (Progress takes its messages). The lobby's Hello requires `engine.progress` and `progress:rac1-1`.
- `src/game/net/progress_map.{h,cpp}`: kinds 0-5 of 12.1 (kind 6 waits for F3a). Before each game frame in play (not on
  the title, not while a level loads): the polled events applied (gold bolts, goodies, skill points, cheats by their
  byte; planets through level_mark_visited; gadgets and items through item_give, the HUD message kept only where the
  level's text has it), then each byte that grew since the last look recorded. Lines: `[free] game frame N: recorded
  kind K id I value V`, `applied ... (from another machine)`. The Online tab shows the counts.
- `RAC1_PROGRESS_POKE=frame:kind:id:value` sets a watched byte as the game would, once.

Runs requested (headless, two processes, `RAC1_NET_AUTO_DRIVER=free`):
- (f3a) host on the default start, guest with `RAC1_GOTO=2@600`; host `RAC1_PROGRESS_POKE=1500:0:4:1` (Novalis's
  first gold bolt, level 1 * 4 + 0). Expect on the host `recorded kind 0 id 4`, on the guest `applied kind 0 id 4` a
  moment later, and the guest's 0x14bec0+4 = 1 (RAC1_RAMHASH or a dump); both start with their own `recorded` lines
  for Veldin's visit.
- (f3b) the same with the poke on the guest (`2400:1:5:1`, a planet visited): the host applies it (level_mark_visited).
- (f3c) single player unchanged (no lobby): RAC1_RAMHASH equal to the previous build.


### 12.5 Built: where everyone is (rac1, with rac-engine 7ed3da1 or later)

- Free mode makes a `rac::net::Presence` beside its Progress (online.md 9.21, "Built (presence)"); the lobby's Hello
  requires `engine.presence` too (every lobby: an older engine or game cannot join).
- Each free game frame this machine sets its entry: room 0 (rooms come with F4), its level (0x15ed84; -1 on the title or
  while a level loads), its game mode (0x15f5c4: 0 playing, 2 / 6 a scene, 5 the Vendor, others a menu). Only changes
  are sent.
- A line `[free] game frame N: where everyone is (version V): member M level L mode S; ...` each time the directory
  changes; the Online tab lists every member's players with their planet and what they are doing.

Run requested: (f3d) as f3a (host on Novalis, guest `RAC1_GOTO=2@600`): both print the directory with the host on
level 1 and the guest on level -1 during its load, then 2; a third machine joining (drop-in) sees both at once.

### 12.6 Built: the campaign kept over a save load

f3a found that a slot loaded (`RAC1_SESSION_LOAD_AT`) put the slot's own older bytes back (a gold bolt got online gone
again), and nothing sent it again: the shadow followed the byte down. Now each look compares a byte that changed with the
merged state: missing bits are given back as an event from another machine is applied (`[free] ... re-applied kind K id
I value V (the byte had B: a save loaded)`), once per change (a give the game refuses is not retried every frame). The
Online tab's counts are unchanged; `ProgressMapStats::reapplied` counts them.

Run requested: (f3e) f3a, then on the guest `RAC1_SESSION_LOAD_AT` of a slot without that gold bolt after it was
applied: the re-applied line, and 0x14bec4 = 1 again.

## 13. The Advanced settings in a session (2026-12-11)

### 13.1 Why

The Advanced page's gameplay rows (Movement = RAC 3, Controls = Modern, the 1.02 fixes, the quick select's pause and
rings, the Bug Fixes) change the simulation. A headless run turns every enhancement off (`g_advanced_disabled`, the
preferences file not read); a windowed one reads `~/.config/rac1-native/advanced_options.txt`. So a windowed host and a
headless guest (or two players with different files) played two different games: the "P1 freeze" runs (w1 / w2) showed
the difference between windowed and headless was the settings, not split screen.

### 13.2 Online ownership and diagnostics

Co-op and Shared rooms use three distinct sources of settings.

| Source | Contents | Lifetime |
| --- | --- | --- |
| Local device | HD Menus, physical bindings, vibration, adaptive triggers, music and effects | Stays on this machine. Only the resulting inputs cross the network. The audio mirror scales the reference mix. |
| Hero | Aim style and offsets, movement, ring count, lock layout, speed, inversion and assist, both camera axes and camera speed, rings two and three | Joining and profile edits send 14 choice bytes and 16 ring slots. The primary ring is part of the player's inventory. |
| World | Skip Cutscenes, Buy All, Fades, Quick Select pause and mono/stereo | The session host changes these. Guests see locked rows. Independent games have separate worlds. |

`src/game/net/profile.cpp` captures the owner before accepting pages. A private menu updates the
owner each frame. `apply_records` maps each confirmed input slot to a hero using the current room
leader. The slot exchange also moves direct mouse input and weapon key edges. The lock camera's
spring state travels with its hero.

The required `rac1.devplay` capability is now version 2. A pad is 15 bytes. With four slots,
16 ticks fit in a 1,024-byte message after the 10-byte header. A joining member supplies one
profile per local pad. The roster assigns the heroes. A changed profile travels reliably to the
leader, which includes it in a numbered event. The lead pad's sequence selects the first tick
that uses it. A peer missing the event holds that tick. A join includes the last applied sequence
and pending events. The confirmed profiles enter the simulation checksum and version 8 join
snapshots. Repair compares a checksum of confirmed profiles and omits the profile block when
they agree. A private edit waiting for its tick stays with its owner.

In Shared the session host sends the rule mask to each member. Each room leader schedules
that value on its own clock. A player outside a room takes it at a frame boundary. During
Quick Select pause the HUD and pad handlers keep running for all heroes so any wheel can close.

The temporary card answers simulation reads. Each machine pins its own local destination
at session start. A completed write exports the local profile, including the console
language, to this slot and its recovery copy. Circle opts out of both. The private
pause menu serializes its local hero directly. A room leader change never changes
the physical destination. On exit both machines disarm automatic saves.
Loading recovery temporarily uses the existing R1S loader, including its backup handling,
and leaves autosave disabled until the player chooses a slot.

On a held tick the input loop remains live. The playing watchdog allows 15 seconds without tick progress,
the transfer phases 60 seconds each, and travel or lobby holds 90 seconds. A room can leave earlier when
its existing presence check detects a missing leader. These limits operate between frames. A blocked
driver call or a process crash still requires relaunch. See [online recovery](multiplayer.md#online-settings-and-recovery).
A completed local card operation is the durability boundary. A recovery copy has no distributed commit or
automatic host election.

The log records required capabilities, game version, commit, simulation ID, room leader, member, slot map
and phase duration. Set `RAC1_NET_EXEC_TRACE=1` for executed ticks and `RAC1_NET_PROFILE_TRACE=1` for
applied hero settings. On a mismatch each side sends the components for the reported tick as reliable
blocks. The default comparison interval is 60 ticks.

Run `python3 tests/net/online_profiles.py BUILD/rac1-native ASSETS --baseline DEV_BINARY` from the
game checkout with local game data and debug tools. The paired cases start two processes on loopback,
force a mismatch at tick 780, and swap hosting roles in a new session. The edit fixture exercises the
private menu's state capture directly. The Gaspar case sends hero two's Pilot's Helmet request through
the ordinary numbered action path. Use `--case` to run a single case. See the
[validation log](net-player-validation.md) for the commands, baselines and coverage.

### 13.3 Each hero's own controls state

The modern controls and R&C 3's movement keep host state across frames (advanced.cpp: the aim's button, heading and
pitch, the release's frames, the shoulder view, the strafe's flip, the legs' twist and the run's kept frames, the
mouse's pitch; quick_rings.cpp: pad 1's last held buttons and the shoulder buttons kept from the game). With two or more
heroes every player's frame ran on the same statics: player 2's frame left its aim and its flip to player 1's next frame
and the other way round. That is the suspect for the windowed two-hero freeze (player 1 held in state 0x68, the sinking
ground's bounce, at 198.14 183.60 23.54 on Novalis, with Daino's options: Movement 2, Controls 1).

- `advanced_hero_swap(slot)` / `quick_rings_hero_swap(slot)`: the statics exchanged with the player's own slot; called
  from `swap_player` (players.cpp), so they go in and out with the player's context, its own inverse as the rest.
- `advanced_hero_reset(slot)` when a player is placed.
- The strafe's lower-body twist is applied per hero (18 December 2026). `advanced_pose_hook` (after each skinned moby's
  pose) used to turn the legs of every 111-joint record by the twist of whichever player's statics were in place at the
  drawing, so one player's Modern aim moved the other's feet and a player never showed his own twist. With more than one
  player on, the hook takes the record's moby (`mrp_scene_pose_slot`), its player (`players_hero_number`, with moby 0
  corrected for the player in place, `players_in_place`) and that player's twist (`leg_twist_of`: the globals for the
  one in place, else his slot, remembering the exchange with player 1's); a Ratchet that is no player's hero is not turned.
  The pose memo keeps the matrices before the hook, so it never carries a twist. Outside play the hook drops every
  player's twist and backpedal, the slots' too.
- The controls state over the network (18 December 2026). These statics drive the simulation but are outside the emulated memory,
  so a machine that joined a running game or was resynced kept its own (stale or zero) while the host's were live, and the checksum
  did not see them. `advanced_heroes_state` / `advanced_heroes_set_state` (advanced.cpp) and `quick_rings_heroes_state` /
  `quick_rings_heroes_set_state` (quick_rings.cpp) write and read, in little endian 32-bit words (a version word and the counts first,
  a refused form changes nothing), the hero in place's statics, every slot's, and the globals no slot holds (the PC weapon keys' edge,
  the combo table kept, the quick tap's list; rings 2 and 3, the pause page's ring, the challenge's kept rings). `players_net_state`
  appends both at its end (version 5): the arrangement is raw, as the contexts' (with another player in place, `g.upd_player`
  travels with the state and his slot holds player 1's). Left out: the legs' twist and backpedal and the icons' fade (drawing), and
  the lock-strafe's springs (rac::control::Lock's private words, the engine's). The checksum has a new part "controls" (the same
  bytes) on the parts line only, not in `players_sim_hash`: to be folded in once two-machine runs show it equal before and after a join.
- Left as this machine's player 1's: the PC's next / previous weapon keys (`items_frame`, once a gameplay frame) and the
  mouse's look (taken once, by player 1's camera; over the net player 1's record carries it).
- Not covered yet: hero_modes.cpp's hoverboard rule state (`g_board_*`), only on the race levels; to do if a two-hero
  race shows it.

Runs requested:
- (a1) windowed host, headless guest, `RAC1_NET_AUTO_DRIVER=heroes`: 0 desync; the guest logs nothing about its file.
- (a2) the reverse (headless host, windowed guest): 0 desync; the guest's preferences file unchanged after the run.
- (a3) the windowed two-hero local run that froze (Daino's options, `RAC1_MULTIHERO=2`, P2 mirror or idle): player 1 not
  held in state 0x68; if it still is, the hero's state and position each 60 frames around it (the freeze line).
- (a4) single player RAC1_RAMHASH equal to the previous build (headless).

### 13.4 Run a3: still held (cc4bd19), the hold line

a3 (windowed, Daino's options, `RAC1_MULTIHERO=2`, P2 idle, `RAC1_MULTIHERO_ISOLATE=1`, shipwalk, GOTO 2@600): player 1
enters 0x68 on Aridia's sand near frame 2580 and is frozen from 2760 at 198.14 183.60 23.54 to 3240 (camera still,
update time 6 -> 12 ms from 2820); player 2 health 4 state 0. Alone, with the same options, the hero passes 0x68 at the same
spot and walks on. So the per-hero statics (13.3) were not the cause.

Reading the rules: 0x68 lets the hero jump out (0x69) on a jump press after 15 + 25 * bounces frames, and after 170
frames in the state (or 1.2 under the sand's height +0x2f4) the hero is lost (`lost_timer` -> `hero_lost`: a screen fade,
the respawn flag). 2580 + 170 is about the frame the freeze starts, and a fade run each frame would explain the time
rise; but a lost player 1 with player 2 alive is put back beside player 2 at once (`deaths_check`, M4), and nothing moved
him. Not known yet which of the two failed: the line below says it.

- The hold line (`players.cpp hold_line`, any run with the heroes on): every 30 game frames while player 1 is in 0x68 /
  0x69 / 0x7b or has its respawn flag, and once when it leaves them: `[multihero] game frame N: player 1 hold: state ...
  for F frames, bounces, z, sand height, vel z, move z, respawn, health, quicksand, lava; hero_lost K, fades J since;
  deaths of player 1 D`. Host counters only (`g_hero_lost_calls`, `g_screen_fades`): no simulation byte changes.

Runs requested: (a3b) a3 again on this build, the hold lines and every `[multihero]` line from 2400 to 3300; (a3c) the
same with `RAC1_MULTIHERO_TARGET=p1` (the mobys updated with player 1's context only: the sand's own mobys, if any, then
see only player 1, as alone).

## 14. F4: rooms on rac1 (design, 2026-12-11)

Free mode (section 12) plays each machine alone. F4 lets two or more machines on the same planet play there together,
as the two heroes do (one world, lockstep, each its own hero), and part again when one travels. The engine's pieces are
built: rooms (online.md 9.21 F2: a Lockstep over some members, `room`, `room_host`, `room_join`, `admit`, `dismiss`),
the presence directory (12.5), and blocks between guests through the session's host (engine.session 3, for a room
host that is a guest).

### 13.5 Run a3b-a3d: the down hero lost again every frame (fixed)

a3b/a3d (3b95163): player 1 enters 0x68 in Aridia's sand, sinks 1.2 under the sand's height and is lost (`lost_timer`);
the countdown (S2) holds it down, its hero block put back each frame as it lay. The held block is still in 0x68 under the
sand, so the state's test fired again every frame: `hero_lost` counted the death and faded the screen each frame (1026
fades by 3270; the level's and the game's death counters climbing, update time doubled), until the countdown put it
back beside player 2 (3357). a3c (TARGET=p1) the same: not the moby context. Its second fall at 3520 is play: put back
1.5 units beside an idle player 2 at the sand's edge.

Fix (`frame_stages.h` HeroLostHook, set while the heroes are on): `hero_lost` asks the players' code first. A hero already
down (the countdown marked it) gets only its respawn flag (2): no count, no fade. A hero lost while another player lives
is counted and flagged but not faded (1): the screen is the living player's too. The fade comes when every player is down
(the level restarts: deaths_countdown, deaths_check's "no living player" line). Single player: no hook, the original's.

### 14.1 The rules

- **One room per planet**: room id = the hosting member + 1 (1 .. 255; 0 is "no room"). No allocation, no clash: a member
  hosts at most one room. (The first draft said level + 1; the member's id is used since F4b, so a room keeps its id
  while its planet changes and two rooms never share one during a re-form.)
- **Who hosts**: the member that was on the planet first. A member alone on a planet is a room of one without a
  Lockstep (it plays as in F3). The presence entry says it: room 0 and alone, or the room's id; `info[0]` = 1 for the
  room's host.
- **Arriving**: a machine whose level load is done and quiet looks at the directory. Nobody on its planet: it stays
  alone. Someone there: it asks that member (the room's host, or the one alone, which becomes the host and makes its
  Lockstep with itself as `room_host`) to join: the heroes' drop-in path (the arriving guest's page hashes and its
  player part to the room host, the room's state back as a block, `admit` at a tick, `release` after the transfer).
  The arriving machine's own world on that planet is replaced by the room's (what it did there alone is in the
  progress, which is shared anyway).
- **Hero numbers**: hero 1 (the game's own Ratchet and pad 1) is the room host's player. The engine's slots are the
  session's; the room host's slot and slot 0 trade places (`g_lead_slot`, F4a, built): every machine of the room maps
  the same way.
- **Leaving**: a machine that starts a trip (the ship's level change) leaves its room first: its own hero becomes its
  hero 1 again (its context put in place of player 1's, the others dropped), its Lockstep ends, its presence says level
  -1. The room host sees the move in the directory and calls `dismiss`: the hero is retired as N4's leaving player.
- **The room host leaving**: the room ends for everyone (each machine keeps its own hero as hero 1, as a member leaving
  does), and the ones still on the planet form it again by the arriving rule (the lowest member id hosts, the others
  join): a short hold, the same code as an arrival.
- **Progress inside a room**: every machine of a room sees the same growth (one world), so each records it (Progress
  merges duplicates). Events from other rooms must change the world at the same tick on every machine of the room: the
  room host applies what it polls through its own records (an "apply" item in its record tail at tick T), the room's
  guests do not apply polled events themselves. F4d.
- **Menus**: inside a room the pause menu and the Vendor hold the room (synced rules) until F5.

### 14.2 Steps

| step | what | proof |
|---|---|---|
| F4a | hero numbers from the lead slot (built: identity while the lead is slot 0) | the heroes runs unchanged (0 desync, same hashes) |
| F4b | rooms formed and joined: free mode makes a room's Lockstep when two machines share a planet; the join's transfer by block through the session's host | two machines, guest `RAC1_GOTO` to the host's planet: they meet, both heroes on both screens, 0 desync |
| F4c | leaving: own hero to hero 1, dismiss; the room host's leave and the room formed again | one travels away, both go on alone; then the host travels and the other two re-form |
| F4d | progress at a tick inside a room | a third machine elsewhere gets a gold bolt: both machines of the room apply it at the same tick, 0 desync |

### 14.3 Built: F4a (rac1)

`net_play.cpp`: `g_lead_slot` (0 for now), `hero_of_slot` / `slot_of_hero`; the records, `my_player`, `member_player`,
the split list and the drop-in's rejoins go through them. With the lead at slot 0 every mapping is the identity, so
nothing changes: the heroes runs prove it (any of o3 / u2 / d1 again: 0 desync).

### 14.4 Built: F4b (rac1)

Needs rac-engine b9308dd or later (engine.session 3: blocks between guests through the session's host, for a room
host that is a guest; a joiner that would need it with an older host logs `needs blocks between guests` and stays
alone).

- `net_play.cpp`: free mode keeps `free_mode`; `room`, `room_host`, `room_members` describe this machine's room
  (0 = alone). The heroes' code serves the room through `lead()` (the room's host, or the session's host outside rooms)
  and `lead_member()`: the hashes go to the room host, the join, release and clock messages come from it, guest-side
  messages are taken only from it (`from_lead`). A room host takes a `kMsgHashes` from a non-member as an arrival:
  `admit` + the drop-in's serve.
- Arrival rule (`room_step`, each frame while alone): on a planet in play (no load, mode 0) for 60 frames, with the
  directory showing this machine there: a room host on the same level (`room` != 0, `info[0]` = 1) is joined
  (`room_join`, which also takes the session's Advanced switch); else, others there alone, the lowest member id forms
  the room (since 26 December 2026 a machine alone forms one too: section 17) (`room_form`: Lockstep with itself, heroes on, hero 1 its own), and the others join it a few frames later.
  `RAC1_FREE_ROOMS=0` turns the rule off (free mode as F3).
- Ending (`room_end` in an event, done at the next frame boundary by `room_end_now`): the room host left the session,
  or it refused / asked a retry (another level). `players_go_alone(hero)` (players.cpp) puts this machine's hero in
  player 1's place for good, retires the others, turns the heroes off; free mode goes on alone and the arrival rule
  looks again from scratch.
- Progress and presence keep running in a room (`progress_map_frame(..., apply = false)`: inside a room events from
  elsewhere are recorded but not applied until F4d; the room's own growth is recorded by every member).
- First form: a level change inside a room (the ship) moves the whole room, as the heroes do (synced); leaving on
  travel is F4c.
- Logs: `[free] game frame N: room R formed on level L, this machine its host`, `joining member M's room R on level L`,
  `room R left (why): alone again, hero H this machine's`; the heroes' usual `[net]` join lines between them.

Run f4b (two headless machines, free mode): host `RAC1_NET_AUTO=host RAC1_NET_AUTO_DRIVER=free`, guest
`RAC1_NET_AUTO=join:127.0.0.1 RAC1_GOTO=<host's level>`; expected: `room 1 formed` on the host, `joining member 0's
room 1` on the guest, the heroes' join, two heroes on both, 0 desync to the end. A second run with
`RAC1_FREE_ROOMS=0`: both alone as in F3.

### 14.5 Boarding and travelling in a room

The ship sets 0x15f630. `players_boarder()` identifies the hero whose
context was active. After hashing that tick all peers clear the request.
The traveller opens a private copy of the stock galactic map while the
simulation continues. Returning to the current planet closes the map
and keeps the room intact.

* In Co-op, a different destination requires a unanimous vote. See
  [player activities](net-player-activities.md).
* In Shared, only the traveller queues a destination locally. At a frame
  boundary after any transfer, check the current planet, play mode and
  unlocks again in live RAM. Only then leave the room and load the planet.
  The existing room teardown restores the departing player's hero and
  notifies the other members. If the leader travels, the remaining
  members continue on their planet and form a new room by the arrival rule.
* Story exits and developer level changes follow their existing routes.
  `RAC1_FREE_BOARD_AT=<hero>@<tick>` requests the private map. A flight
  test also needs to select and confirm a destination. See
  `tests/net/online_profiles.py` for the controller sequence.

#### Earlier tests with immediate departure on boarding

Runs: (f4c1) f4b's two machines plus `RAC1_FREE_BOARD_AT=2@1500` on both: the guest leaves and its ship takes off, the
host plays on with one hero, 0 desync until the guest left; (f4c2) the same with `1@1500`: the host boards, the guest
plays on alone (`room 1 left`); (f4c3) three machines on one planet, `1@1500`: the two guests form room 2 or 3 after about
60 frames and play on together.

f4c3 on b765ca8 and 7f85fa8: the two guests' room formed, then both timed out together ("heard 500x ms ago") while the
session's host, alone on the ship, logged nothing more. 7f85fa8 already keeps the session pumped by the keepalive
thread when the game does not; the likely rest is the scripted host itself ending at its `RAC1_FRAMES` (the old g4 case:
a process that exits goes silent, its guests time out 5 s later). Since then (net_play.cpp):

- At exit a machine leaves the session (`[net] left the session on the way out`), so its members see it close at once
  (`net_play_at_exit`, called by orig_main.cpp before its `std::_Exit`, which runs no atexit handler: a531952's atexit
  form never ran, f4c3 rerun).
- Every machine notes, from the keepalive thread, each peer silent for a second (`[net] game frame N, phase P: peer K
  silent for T ms (... this machine sent it S since, ... game last pumped G ms ago ...)`) and `heard again after`.
  Both ends' lines tell which side went quiet, and whether the game still pumped.
- The keepalive thread's lines (game not pumped, lock held, the process exits) go to stdout with the rest.

In free mode a session's guests rely on its host for everything (presence, progress, the relay between rooms'
guests), so a scripted host should run longer than its guests.

### 14.6 Built: F4d, progress inside a room (rac1)

Inside a room every machine plays the same world, so an event from elsewhere must change it at the same tick everywhere.

- Only the room's host polls the events (Progress) while in a room (`room_give_events`): each gets a number 1..31 (round),
  goes to every member as `kMsgApply` (u8 number, u16 kind, u32 id, u64 value; reliable, relayed by the session's host
  between guests), and the room host's records carry the last number given (record byte 6, bits 2..6; bits 0, 1 and 7
  keep their meaning). At most 24 in flight; the rest wait in Progress.
- Every machine (the room host too), after a tick's records: the events from its last applied number up to the one the
  room host's record carries are applied in order (`room_seq_take` -> `progress_map_apply`, which also takes the byte's
  look so it is not recorded back). An event not arrived yet holds that tick (its records kept, the frame not run) until
  it has.
- A member's first records in a room only take the number (what came before is in the state it received). A newly
  admitted member is sent the events numbered and not applied yet.
- The other members do not poll while in the room: their queue is applied when they are alone again (OR merges: an event
  applied twice changes nothing).

Run (f4d): f4b's two machines in one room plus a third machine elsewhere (another planet, alone) with
`RAC1_PROGRESS_POKE=1800:0:4:1`: the room's two machines log `applied kind 0 id 4 value 1 (from another room, at the
room's tick)` at the same game frame relative to their tick, 0 desync, 0x14bec4 = 1 on all three.

## 15. F5: free mode's menus (design and first part, 2026-12-11)

Free mode's rule (section 6): nothing pauses the world. In a room the world is every member's, so no player's menu may
hold it; alone the world is only that player's.

### 15.1 Choices

- **Alone** (since 26 December 2026): as in a room, because this machine makes one for itself (section 17). Before, the
  original's menus stopped the world there, and whoever arrived waited until they were closed.
- **In a room**: Start and Select never reach the world (each machine strips them from its own pad before its record
  is made, so the room's world never opens the pause menu or the map). Start opens this machine's own pause page (F5a);
  the Vendor gets a native page whose purchases reach every machine at one tick (F5b); saving in a room (F5c).
- **Quick Select** never pauses Shared play.
- Other menus the world can open by itself (the card's screen 0x15eeb4, the tutorial page menu(5), the level 15
  ship's menu(4)) still hold the room as in synced mode: rare, left for later.

### 15.2 Built: F5a (rac1)

- `advanced_world_pause_off(bool)` (advanced.h): set by net_play at a free start, cleared at the end.
- `mp_page.cpp page_pad`: in a room in game mode 0, Start's edge opens or closes the room's pause page, and the packet's
  Start and Select bits are released before the record is made; while the page is open the packet is idle (the hero
  stands; the world, and everyone else, go on). Out of a room the page closes by itself.
- The page (`page_draw`): "PAUSE", a line saying the world goes on, where everyone is (the directory), Resume, and the
  Multiplayer page. Texts in the five languages (mp_texts.inc: kRoomPaused, kRoomPausedHelp, kResume,
  kMultiplayerPage, kInRoom).
- `NetPlayStatus` gains `free_mode` and `room`. Script actions `room-pause` / `room-resume` (RAC1_MP_PAGE_SCRIPT).
- Logs: `[mp] the room's pause page opened (Start)` / `closed (Resume)`.

Runs: (f5a1) the f4b pair, the guest with `RAC1_MP_PAGE_SCRIPT=2000:room-pause,2600:room-resume`: the page lines, the
host's world never in game mode 3, 0 desync; (f5a2) windowed, Daino at the guest: Start opens the page, the host keeps
playing, Start again closes it.

### 15.3 Next: F5b, the Vendor in a room

- At the Vendor (the hero in its box, the same test as game_frame.cpp's `vendor`), Start opens a native Vendor page on
  that machine instead (the original's Vendor is game mode 5, the world's).
- The page lists what the original's Vendor sells (its weapon table and prices, the ammo), from the player's own
  inventory and bolts.
- A purchase is an action at a tick: the machine sends it to the room's host, which numbers it as F4d's events
  (kMsgApply's numbers shared) and every machine runs the purchase at that tick in the buyer's context (players.cpp: the
  buyer's context in place, the game's own purchase code, the context back). Alone: at once.

### 15.4 Built: F5b, the Vendor in a room (rac1)

- `src/game/net/free_vendor.{h,cpp}`: `free_vendor_list(player)` builds what the Vendor sells as `item_list_build`
  does (the planet's list 0x15edd0: a weapon not owned, or the ammo of an owned one; then every owned item with rounds
  sold), with the prices (0x1c40b0: the weapon's price, the second one once 0x13d4e3 is set; a round's price; the most
  ammo) and the name in the game's language, read in the player's own context (`players_run_as`). `free_vendor_buy`
  makes the purchase as `purchase_buy` does (a weapon: its price, `item_give` equipped, the drone device's flag; ammo:
  clamped to the most, `ammo_add`, the ammo bought counted, the rounds got paid), nothing when the bolts fall short; no
  remark, sound or sign (the original Vendor's screens are not open).
- A purchase is a room action: `net_play_room_action(kVendorAction = 0x100, player << 16 | item << 8 | ammo, count)`.
  A member sends it to the room's host (`kMsgAction`; the host takes only the sender's own player's), which numbers it
  with F4d's events (actions first) and every machine runs it at that tick in the buyer's context.
- `mp_page`: in a room, Start with this machine's hero at a Vendor (`players_hero_at_vendor`: sub-state 9, state 0x32,
  its +0x15f0 moby of class 0x45 / 0x563 / 0x4da) opens the Vendor page instead of the pause page; the hero idle while
  open. The page: the bolts, each row's name and Buy (weapon, its price) or "+n ammo (price)" (as many rounds as fit and
  the bolts pay), Back. Texts in five languages (kVendor, kBolts, kBuyWeapon, kBuyAmmo). Script actions `vendor-open`,
  `vendor-close`, `buy:<item>:w`, `buy:<item>:a<count>`.
- Logs: `[mp] the room's Vendor page opened (...)`, `[mp] game frame N: Vendor purchase asked: ...`, and on every machine
  `[free] game frame N: player P's Vendor purchase: item I, weapon|ammo xC: the weapon|ammo|nothing`.

Runs: (f5b1) the f4b pair, the guest with `RAC1_MP_PAGE_SCRIPT=2000:vendor-open,2010:buy:<item>:a10,2100:vendor-close`
(an owned weapon's id, e.g. 0x10 = 16 for the Blaster if owned): both machines log the purchase at the same frame
relative to their ticks, the guest's ammo and bolts change, 0 desync; (f5b2) windowed: at a Vendor in a room, Start opens
the page, a purchase, the other player keeps fighting.

### 15.5 Built (section 12): F3e, the host's campaign replaces a joining guest's (Daino, 2026-12-11)

- `progress_map_set_replace(true)` on a guest at a free start: its first look, once Progress has the session's state,
  writes each watched byte to the session's value: its own bits the session has not are cleared (the planet it stands
  on stays visited), the session's are set as the game sets them; nothing it had is recorded. The session's host records
  its own as before. `RAC1_PROGRESS_JOIN=union` keeps the first form (the union).
- Log: `[free] game frame N: this machine took the session's campaign (K bytes changed)`.
- Run f3f: f3e's pair with a guest slot that has a gold bolt the host has not: after the join the guest's byte is 0
  and the host's bytes are the guest's; with `RAC1_PROGRESS_JOIN=union` the first form's result.

### 15.6 Built: F6, first applier: a gold bolt taken elsewhere leaves the world (rac1)

Until now an event from another machine only set the progress byte: a gold bolt someone else took stayed in this
world, spinning, until the next load (its update then finds it taken and retires it). Now `progress_map.cpp`'s
`set_byte`, the one path every applied event takes (alone at a frame boundary, in a room at the room's tick, F3e's
replace, the testing poke), also retires that bolt at once when it is on this level: class 1134, its index (pvar +0)
the event's, still spinning (state 1; a bolt in its own scene here, state 2, is left to it). It is the same retire its
own update does for a bolt found taken. Log: `[free] gold bolt I of level L taken elsewhere: gone from this world`.

Other kinds need no world change today: planets and goodies show in menus, items and skill points are read when
used. Later appliers (a weapon taken from a Vendor's list, a door opened by an item) come with the cases that need them.

Runs: (f6a) the free pair with `RAC1_FREE_ROOMS=0`, both on Novalis (`RAC1_GOTO=1@100`), the guest with
`RAC1_PROGRESS_POKE=1200:0:4:1` (Novalis's first bolt): the gone line on both machines (the guest's own world too),
0 crashes; the same with ids 5-7 if 4 logs no moby; (f6b) the same with rooms on (a room forms): the event applied at
the room's tick, the gone line on both, 0 desyncs; (f6c) single player's hash as before.

Run f6b2 on 361100c (the poke inside a room, guest frame 3000): the poking guest retired its bolt at its poke (room
tick 670), the room applied the event at 692 on the host: out of sync from 720. The poke stands for this machine's own
game taking the bolt, so it no longer moves the world (`set_byte(..., live = false)`); `progress_map_apply` retires
the bolt once, also when the byte was set already, so in a room every machine does it at the room's tick. The room's
apply line now reads "a progress event, at the room's tick" (it was "from another room", also for the room's own).

### 15.7 Built: F8, first part: the credits for everyone (rac1)

Section 7b, its first two points. The New Game+ question for everyone: 15.8.

- `g_finale_credits_hook` (frame_stages.h): called by the finale (veldin_finale_boss.cpp, step 9) just before its
  `credits_start_tr`; null unless free mode (not independent) is on, so single player is unchanged.
- The machine whose game ended tells every other one, once a session: a guest sends `kMsgEnding` (u8 its member) to the
  host, and the host sends it to every guest. Each machine of the finale's room runs the finale itself; the first call
  counts.
- A machine that hears it (`ending_take`):
  - Alone: starts the credits at its next frame in play (game mode 0, no load).
  - In a room: its host adds a room action `kEndingAction` (0x101, id = the member), numbered with F4d's events, and
    every machine of the room starts the credits at that tick. A room inside a scene or menu at that tick skips it.
- After the credits each machine is back in its game (the original's credits exit to game mode 0).
- Testing: `RAC1_FREE_ENDING_AT=<game frame>`: that machine's game ends there (the hook, then its credits).
- Logs:
  - `[free] game frame N: this machine's game ended (the finale's credits): every other machine told`
  - `member M's game ended (the finale's credits)[: to the room's tick]`
  - `member M's game ended: the credits[, at the room's tick]`

Runs:
- (f8a) The free pair, rooms off (`RAC1_FREE_ROOMS=0`), the guest with `RAC1_FREE_ENDING_AT=2000`: the guest's credits
  at 2000, the host's lines and its credits at its next frame in play; both back in play after them.
- (f8b) The same with the host as the finisher.
- (f8c) Three machines: a and b in room 1 on one planet, c alone on another with `RAC1_FREE_ENDING_AT`: a and b start
  the credits at the same room tick, 0 desyncs.
- (f8d) Single player's hash as before.
- (f8e) Daino, by hand: the real finale with a guest elsewhere.

Runs of 6e0fa12: the events travelled (f8c: both room machines at the same tick, 0 desyncs), but no credits were seen.
The scripted input `shipwalk` presses Start every 20 frames in any mode but 0 and 3, and the original's credits end on
Start (pad 1's pressed word 0x13cae4, bit 0x800): they ended at their first frame. Also, `RAC1_FREE_ENDING_AT` fell in
a scene and never fired. Since then: `RAC1_FREE_ENDING_AT` fires at the first frame in play from that frame;
`RAC1_SIM_SKIP_UNTIL=<frame>` stops shipwalk's skipping from that frame; `[free] game frame N: the credits ended after
F frames` is logged at their end (with "skipped: Start pressed?" under a second). Reruns with
`RAC1_SIM_SKIP_UNTIL=2900` on both machines.

Runs of 4f1efb1: the credits show on every machine and in the room at one tick (f8a-c), single player unchanged (f8d).
Two notes from them:
- `RAC1_SIM_SKIP_UNTIL` stops the skipping only from that frame, so `RAC1_FREE_ENDING_AT` must come after it (for
  example 2900 and 3000); with 2900 and 2000 the credits at 2000 were still skipped at 2021. With shipwalk the
  arrival scene is skipped too, so game mode 0 at 2000 is expected; the firing now logs both mode words
  (`RAC1_FREE_ENDING_AT fired (game mode 0x15f5c4 M, 0x15f570 L)`).
- The music under the credits is the machine's own level track. The original starts no music for them: neither
  `credits_start_tr` nor the finale (step 9) nor the pause menu's Credits entry calls the music code, and the music's
  sectors come only from the current level header's table (0x13a628). In the original the credits play over Veldin's
  track, which is the finale's level; a machine on Novalis plays Novalis's track (stream 04000002), and a pause-menu
  Credits there does the same. Kept as it is: playing Veldin's track elsewhere needs that level's header.

### 15.8 Built: F8, second part: the end menu's answer for everyone (rac1)

Section 7b, its last point. The original's end menu (menu state 0x21, page 0x1b71f0, after the credits and movie
0xb) asks: Circle "Challenge Mode" (a new game keeping the items, `challenge_game_image`, then Veldin) or Cross
"Timewarp" (the save read again, back before Drek). In free mode:

- **Who chooses**: the player whose game ended (`kMsgEnding`; the host's word is final, so every machine names the
  same one). A machine in the finale's room shares its end menu through the room's lockstep: the room's own pad
  word (as the shared pause, G4b).
- **The others**: after their credits each opens the end menu itself (`menu_open(0x21)`), with its buttons off
  (`g_end_choice_hook` gives the row a pad word of 0) and the banner "NAME is choosing..." (mp_page,
  `kChoosingName`, 5 languages). In a room this happens at the same frame on every machine (the credits started at
  a tick).
- **The answer** (`g_end_chosen_hook`, called just before the original acts on it): a guest's goes to the host, the
  host takes the first it hears and sends `kMsgEndChoice` (u8 member, u8 answer) to every guest. A machine that did
  not answer follows: alone at once, in a room at a tick (`kEndChoiceAction` 0x102, numbered with F4d's events).
  - Challenge Mode: every end menu acts as if Circle was pressed (each machine its own new game, keeping its own
    items, all to Veldin; a room moves together). The session's progress begins again: each machine makes a new
    `Progress` (a guest's asks the host's again), the map's shadow cleared, no join replace; nothing is recorded until
    the machine has loaded its new game and is in play (otherwise the old campaign's bytes would come back by the
    OR merge). The host resets before it tells the guests, so a guest's question finds the new one.
  - Timewarp: the chooser's own save read again, as the original. The others have no such save of the moment
    before Drek: they leave the end menu (or never open it) and play on. The session's progress stays.
- A second machine that ends the game on its own later answers its own menu as the original if the session's
  answer is not there yet; once it is, its menu follows it.
- Single player: both hooks null, the row reads the pad as before.
- Logs: `this machine's end menu answered A: every other machine told`, `member M answered the end menu: A`,
  `the end menu opened: member M chooses`, `the end menu here follows member M's answer: A`, `member M chose
  Timewarp: no end menu here, this machine plays on`, `the session's progress begins again (Challenge Mode)`,
  `the new game is in play: the session's progress recorded again`, `[mp] banner: NAME is choosing...`.
- Testing: `RAC1_FREE_ENDING_AT` now also opens that machine's own end menu after its credits;
  `RAC1_FREE_END_CHOICE=challenge|timewarp` answers it.

Runs:
- (f8f) The free pair, rooms off, `RAC1_SIM_SKIP_UNTIL=2900` on both; the guest `RAC1_FREE_ENDING_AT=3000
  RAC1_FREE_END_CHOICE=challenge`: the host's credits, its end menu waiting (the banner), then both on Veldin in a
  new game; both print the progress lines.
- (f8g) The same with `timewarp`: the guest reads its save again (or, without one, whatever the original does), the
  host has no end menu or leaves it, plays on.
- (f8h) Three machines, a and b in a room, c the chooser elsewhere with challenge: a and b follow at one tick,
  0 desyncs, the room on Veldin.
- (f8i) Single player's hash as before.

Runs of 405f544 (headless; the credits last 10467 frames): f8f and f8i pass. (f8g) the answer travels, nobody
loads: as the original. Timewarp is not a level change: it reads the save blocks back from the menu's image
(`save_blocks_read` of 0x1b9cf0+0xe0, whatever the game last saved or loaded into it; on the real finale the moment
before Drek), then `level_change_request(0, -1)` is the autosave of that state, then the hero respawns on the same
level. A guest ended by `RAC1_FREE_ENDING_AT` on Novalis has no such moment, so nothing visible changes; the real
check is (f8e). (f8h) crashed after the new game's load in the room ("Pointer resolution out of bounds"), the room
and its extra heroes still on over the new game. Since then an answer met in a room (the room's own pad, or another
player's answer at the room's tick, the same frame on every machine of it) is held back: the room ends at the next
frame boundary (`the end menu answered in room R: the room ends first`), and each machine then acts on it alone
(`alone now: the end menu acts on the answer met in the room`), as a machine outside a room does; the arrival rule
forms the room again on Veldin. Timewarp followed in a room only closes the menu, so the room stays.

### 15.9 Built: F7, first part: the others play on in a room's scene (rac1)

Section 7. Alone a machine's scenes were already its own (its own world). In a room (one world in lockstep) a scene
used to hold every player: game mode 2 runs `cutscene_update` in place of `gameplay_frame`, so the extra heroes did
not run, were hidden (parked, multi-hero.md 37) and put beside player 1 after it. Now, in free mode's rooms:

- `g_scene_heroes_hook` (frame_stages.h), called by `cutscene_update` after the scene's hero frame: every placed
  player but the one in the hero slot runs its hero frame and camera in its own context, with its own packet
  (`scene_heroes`, players.cpp), as `extra_heroes` does in play. A scene started in an extra player's frame keeps
  that player in the slot (vendor_begin, 12.24) and player 1's context in that player's record: that record is driven
  by player 1's own packet (kept by `players_pad` before pad 1 is given to the scene's player).
- Not parked, not moved after the scene (`scene_mode()` false for a live scene).
- Drawing: a machine whose player is an extra player draws its own view in a scene started by player 1 (or by the
  world in player 1's context), as in play (`one_view`). In a scene started by an extra player every machine still
  draws the scene's view (the slot), player 1's machine too (since 15.13: every machine but the scene's own draws its
  player's view).
- Mode 6 (the ship's sequences) and the two shared scenes (Veldin's start, level 0; the finale, level 18) hold
  everyone as before. Synced mode (Co-op, heroes outside free mode) unchanged. `RAC1_FREE_SCENES=0` keeps rooms'
  scenes shared. Set on every machine of a room at its start (`players_scene_play`), off when it ends.
- Enemies and other mobys follow the game's own rules for mode 2 (most hold while a scene plays): the world is the
  scene's for everyone, only the heroes go on.
- Logs: `[multihero] ... scenes in the world: the other players play on (F7)`, `a scene in the room (player N's):
  the other players play on`, `the scene in the room ended after F frames: K other hero frames run`.

Not yet (F7 next parts): the letterbox, subtitles and the missing HUD still show on the others' machines (the drawing
is mode 2's); the dialog stream is heard at full volume everywhere, not from where each player stands; player 1's
machine in another player's scene shows that scene.

Runs:
- (f7a) The free pair in a room on Novalis; the guest's player walks (`RAC1_MULTIHERO_P2=walk` or sim input), the
  host starts a scene with `RAC1_MULTIHERO_SCENE_AT=<scene>@<n>`: the scene lines, other hero frames about the
  scene's length, 0 desyncs; the guest's hero moved during the scene (its position before and after).
- (f7b) The same with `:2` (the scene started in player 2's frame): 0 desyncs, player 1's hero moved.
- (f7c) `RAC1_FREE_SCENES=0`: as before (parked, put beside after).
- (f7d) Single player's hash; synced mode (heroes, not free) scene run as before.
- (f7e) Daino, windowed: the guest walks around while the host's scene plays.

Runs of cba0440 / a4abe1e: f7a-f7d pass (`RAC1_MULTIHERO_SCENE_AT` on every machine: it is the simulation's). In f7a
player 2 moved in the scene (159.50 186.01 39.92 to 153.06 194.45 33.30, the same on both machines), 838 other hero
frames in the 838 frames of the scene, 0 desyncs.

### 15.10 Built: F7, second part: the others' screens in a scene (rac1)

A machine drawing its own player's view in another player's scene (15.9) drew it as mode 2 does: the scene's bars
(letterbox), the subtitles, no HUD. Now (`g_draw_as_play`, frame_stages.h, set by the players' render stage around
that drawing only):
- the HUD is drawn as in play: `hud_draw` with the scene flag 0x15f404 cleared for the call; the HUD's elements and
  state (0x17dc50..0x17e510) put back after it, so the simulation sees the bytes the other machines (no HUD drawn in
  the scene) have;
- no scene bars: `screen_bars(false)` keeps the bars' counter 0x15f408 as the original moves it, draws nothing;
- no subtitles.
Single player and the scene's own machine: the flag is false, the drawing as before.

Runs:
- (f7f) f7a again: 0 desyncs (the put-back keeps the HUD bytes alike).
- (f7g) Daino, windowed: the guest's window shows its HUD and no bars while the host's scene plays; the host's shows
  the scene as before.

Runs of 13949ce: f7f (headless) 0 desyncs, f7d identical. f7g (windowed, shipwalk on both): no bars nor subtitles on
the guest, as meant, but no HUD either: the scene's start takes the HUD's elements away (they are built again in
play), so `hud_draw` has none to draw; showing them needs the HUD's update run for that player in the scene (later).
Also f7g split: the host's scene skipped after 29 frames (Start), the guest's ran on; under bisection (FREE_SCENES=0,
shipwalk on one machine, tick dumps 1212..1230).

### 15.11 Fix: a guest in a room took every enhancement off (rac1)

f7g (windowed, a room's scene) parted from the scene's first frame: player 1's hero tint phase (0x140978, 1.02 fix 7)
moved on the host only, and the host's scene was skipped by Start (Advanced's skip on) while the guest's ran its 838
frames. The PC found the cause with gdb: `room_join` and `net_play_start` read the session's "every enhancement off"
switch as `roster().settings[2]`, but the roster carries the game's settings in the lobby's envelope (version 1, flags,
then the game's bytes; `rac::net::LobbyModel::game_settings` strips the two): byte 2 raw is the game's byte 0, the
driver (3 free, 2 heroes), never 0, so every guest called `advanced_net_begin(true)`. Headless runs have the
enhancements off on every machine and hid it. Now both read the game's bytes (`game_settings_of`, the lobby's rule).
Fixed for Co-op's windowed guests too (`net_play_start`). A first try (759d311: timer 1 taken as 0 at the frame's end
in lockstep) was not the cause and is reverted.

Runs: (f7g) windowed, Advanced on: 0 desyncs, the scene skipped at the same tick on both; (f7d) single player's hash;
(s3c-like) a windowed Co-op pair with Advanced on (the guest keeps the host's enhancements: 0 desyncs); one headless
net run (s3a) as before.

### 15.12 Built: F7, third part: the scene's voices from where each player stands (rac1)

On a machine drawing its own player in another player's scene (15.9/15.10), the scene's dialogue is heard by
distance from the scene's hero: whole within 10 units, fading linearly to nothing at 60. Only the sound this machine
plays: `snd989_dialog_gain` (runtime/iop/snd989_stream.h) scales the voices of the dialogue streams (volume group 2)
over the game's own volume, in the game's IOP and the audio mirror alike; no EE byte and no IOP reply changes, so
the room's machines stay in step. Set each drawing by the players' render stage (`scene_dialog_gain`), 1 again out of
such a scene. The scene's own machine and single player: gain 1, as before. Music and the other sounds unchanged
(sounds placed in the world are already heard from the listener, the drawn view's camera).
Logs: `the scene's voices heard from where this machine's player stands` / `heard whole again`.

Runs: (f7i) f7a again: 0 desyncs, the guest's lines at the scene's start and end; (f7j) Daino, windowed: the guest
walks away during the host's scene, the voice fades.

### 15.13 Built: F7, fourth part: player 1's machine in another player's scene (rac1)

A scene started in an extra player's frame keeps that player in the hero slot and player 1's context in that player's
record (vendor_begin, 12.24); player 1's hero already plays on from it (15.9, player 1's own packet). Its machine
drew the slot, the scene. Now the record a machine's drawing shows is picked by `shown()`: its own player's record,
except in such a scene: the scene's own machine shows the slot (the scene), player 1's machine the scene player's
record (player 1's context, its cameras updated in `scene_heroes`), the other extra players their own as before.
`one_view` exchanges that record's cameras in and the same record back out; the HUD and bars rule (15.10) and the
voices by distance (15.12, from the shown context's hero) follow it. Nothing in the simulation changes.

Runs: (f7k) f7b again (`RAC1_MULTIHERO_SCENE_AT=...:2`, the scene player 2's), headless: 0 desyncs, the host's
voices line; (f7l) Daino windowed: the host walks on while the guest's scene plays, its HUD and no bars.

### 15.14 Fix: nobody pulled to the scene's hero at the end of an in-world scene (rac1)

The f7k run (3ddcf8c, player 2's scene in a room) logged on both machines "player 2's scene ended: player 1's context
back (player 1 put beside it)". `vendor_end_check` (players.cpp) puts player 1 beside the hero of a scene another player
started when player 1 is more than 8 units away: right for M4's parked scenes (multi-hero.md 37), where everyone waits in
the scene, but wrong for F7, where the others play on where they are. A host that walked away during a guest's scene
jumped back to it at the scene's end, visibly since part 4 (15.13). Older than F7's later parts: cba0440's f7b has it.

Now `vendor_begin` notes whether the scene plays in the world (`moment_live` = `scene_live()` at its start: a room with
F7 on, game mode 2, not Veldin's start or the finale) and `vendor_end_check` skips the put-beside for such a scene; its
end line says "(in the world: player 1 stays where it is)". The extra players' own put-back after a scene
(`after_scene`) already ran only for parked scenes (`scene_mode()` leaves live ones out). The flag travels in the
players' net state as bit 1 of the moment word (an older host sends 0: the old behaviour). Parked scenes, the shared
scenes and single player are unchanged.

### 15.15 The engine's pad record, page state and co-op slots (rac1 on rac-engine 9.23)

The N0 record (`make_record`, `make_record_of_packet`, `apply_records`' decode and co-pilot merge), the page hash, the
desync hash and the join transfer's hash list, blocks and apply, and the slot <-> hero table (`hero_of_slot`,
`slot_of_hero`) are now rac-engine's `rac::net` pieces (`pad_record.h`, `state_sync.h`, `coop.h`; rac-engine
`docs/online.md` 9.23, PR #6), moved from here unchanged; `net_play.cpp` calls them through two `StateSource`s (the
transfer's: every RAM page then the scratchpad; the desync hash's: the first 32 MB then the scratchpad). The bytes on the
wire and every hash are the same (the engine's tests check its code against this file's old code). The deaths' countdown
keeps its own timer here until co-op step C2. Building with `-DRAC1_NET_LOBBY=ON` needs `RAC_ENGINE_DIR` at an engine
checkout with PR #6.

### 15.16 Built: the game's own pause menu in a room (rac1, 15 December)

Daino, after the first game between two computers: in free mode Start must open the game's pause menu (the options, the quick
select, the gadgets), without pausing anyone. F5a's page (15.2) had none of that; it stays only for where the menu cannot open.

- **Where it runs** (`room_menu.{h,cpp}`): on this machine alone, on a copy of the game's memory made as it opens
  (`ee_ram_aside_take` / `_swap`, ee_memory.h: the two blocks change places, no copy a frame). The copy's world stands still; the
  real one is updated before it each frame, this player's hero idle, as with F5a. The player's context is written over player 1's
  in the copy, so the menu shows his weapons.
- **Its frame**: after the world's update and before the host prepares the menu's frame, one menu update a pad read; that frame
  is drawn as the game's menu is. The GS memory is put back as the menu closes.
- **The world behind it, live** (18 December 2026, `orig_main.cpp`): the menu no longer sits over a still picture. Each host frame
  with the menu open first makes the world's own picture, in the world's memory before the menu's is swapped in: this player's
  view and HUD, prepared as a gameplay frame (not pipelined, not extrapolated) and drawn as a frame that is not shown (a view
  frame in Vulkan, as a split screen's views; no debug menu, no screenshots), then copied (a GPU copy) into `last_shown`. The
  menu's frame, run and drawn as before, draws over that `last_shown` (`g_room_live_bg`, ahead of the picture the menu's start
  stored). One picture is presented a host frame, as before. `RAC1_ROOM_MENU_LIVE=0` (read once) keeps the old still picture.
  A local split screen (two or more views) keeps the still picture too.
- **What it changes**: compared at its close, a word at a time, in the places a menu writes: the hero's slot requests (what was
  equipped), the quick select, the options the save keeps, the enhancements' settings. Each word goes to the room's host
  (`kMenuAction`, as a Vendor purchase does) and is written on every machine at one tick, in that player's context. The options are
  the session's, as before. A word outside those places is refused.
- **The volumes** are each machine's (`snd989_own_volume`: the part heard, on the mirror only).
- **Its sounds** are the mirror's alone (`snd989_menu_commands`); the world's are not paused.
- **Left out**: the card's screens (Save, Load), the movies, the credits. Quit Game leaves the room (a guest, then its Save?
  page) or closes it and goes to the main menu (the host). A scene or another menu of the world, or the room's end, drops the menu and what it had changed.

### 15.17 Built: F7, fifth part: a movie is its player's (rac1, 19 December 2026; not run yet)

Off by default (`RAC1_FREE_MOVIES=1` on every machine of the room turns it on, for tests): until the other players' machines draw their
own view during the movie they would play blind on a held picture, so a movie stays everybody's for now.

The report (Novalis, the president): player 2's scene started for player 2 alone, as it should, and then the movie that
follows it (game mode 1, `movie_play` from the talk's next record, `talk_step`: a record flagged 4 plays the next one's movie)
held everybody: player 1's screen turned into the movie, its sound too, its pad was the movie's skip. The log
(online1-nuovo.log): scene end at game frame 69712, `[movie] sector 88105` at 69714. Game mode 1 runs only
`movie_mode_update` (overlay_entry.cpp `overlay_movie_pass`): no hero, camera, moby or draw stage, and the host shows
`fd.movie_pic` whole.

What is built (only in a room with F7 on: `g.scene_play`, not Veldin's start (level 0) nor the finale (18); single player,
local split screen and Co-op are untouched):
- **Whose it is**, decided at the movie's first game frame (`movie_step` / `movie_decide`, players.cpp; from the game mode,
  the contexts and the frame loop only, so the same on every machine). In this order: (1) the player whose context the game
  stood in when the movie began (`vendor_player`: a scene that ends straight into the movie, or a pause menu's movie); (2) the
  player whose scene ended up to 300 game frames before (`scene_last`, kept by `movie_step` from the scene's own frames: the
  log shows the context was already back at 69712, two frames before the movie); (3) the context in place where the movie
  was asked for (`movie_origin_note`: the moby update that ran last in the moby pass, a player's own hero frame, player 1's
  hero frame); (4) nobody: it stays everybody's, as before (a movie nothing says whose, or its owner not placed). 1 to 3 say
  "the trigger's player" where it can be told; 4 is the user's "no scene precedes" default.
- **The owner's context** is put in place as for a scene it started (vendor_begin's state: `upd_switch`, `vendor_player`,
  `menu_player`), so pad 1 is its packet (players_pad's existing hand-over) and the movie's skip test, which reads pad 1 only
  (`movie_skip_test`: `pad_update`, Start / the four shoulders), reads only the owner's. Put back at the movie's end by
  `vendor_end_check`, as a scene's.
- **The others play on** (`g_movie_heroes_hook`, frame_stages.h, called by `overlay_movie_pass` before the movie player's
  frame; `movie_heroes`): as `cutscene_update` does after a scene's hero: the draw lists emptied, every other player's hero
  and camera in its own context with its own packet (as `scene_heroes`), `particles_update`, `frame_counters_advance`. The
  world's mobys hold, as the game's mode 1 holds them. The movie itself is untouched: decoded and timed inside the lockstep.
- **The others' machines do not show it nor hear it**: `players_movie_mine()` is false there. orig_main.cpp: `fd.movie_hold`,
  the frame stays a movie's frame in every way (no chain is drawn, as for the owner) but the picture drawn is the last world
  picture held (`last_shown`, as a fade's held frame), not the movie; `vsync_passed` takes the movie's samples as before (the
  player's clock) and mixes them with gain 0. Back at the movie's end, or the room's (`players_go_alone`, `players_scene_play(false)`).
- **Logs** (stderr): `a movie in the room is player P's (why); pad 1 is its packet, only its Start skips it` (+ `this machine
  neither shows it nor hears it`), `a movie in the room (player P's): the other players play on`, `player P's movie ended
  after F frames: K other hero frames run`; `shared, everybody's (as before)` / `no player's` / `not placed` for the rest.
- **Joining mid-movie**: the owner, the last scene's player and its age travel in the moment word of the players' net state (bits
  2..35; an older host sends 0).
- **Testing switch**: `RAC1_MULTIHERO_MOVIE_AT=<movie>@<n>[:2]` (every machine): `movie_play(<movie>)` at player 2's n-th
  frame, in player 1's context, or `:2` in player 2's own frame (the movie's owner then player 2). The table of
  `movie_play`: Novalis' president is the movie the talk script of the scene names; `movie_play(3)` is Novalis' (novalis_infobot).

What is not built, in order of weight:
1. **The others' picture is the last world picture, held, not their live view.** Game mode 1 builds no world chain and a world
   drawing made there is not safe: `movie_mode_end` stores the GS's local memory (13 images 128 x 128 PSMCT24 and 17 of 64 x 64 at
   `*(0x15ee88)` / `*(0x15ee78)`) into the game's memory (`*(0x161058)`), which the desync hash reads; a world drawing on some
   machines only writes that memory (texture uploads, frames). The way to do it is the room menu's (15.16): the world drawn on
   an aside copy of the memory (`ee_ram_aside_take` / `_swap`), the GS's memory kept and put back, from the movie's hook on the
   non-owner machines only; not done, it needs a run to try.
2. The others' sounds: nothing of the world's sound runs in mode 1 (`sound_frame` is not called by the hook): their steps and
   shots make no sound during the movie, their sound slots are not freed meanwhile. `movie_mode_begin` stops every machine's
   sounds and music (the game's own), so the others' music is off until the movie ends.
3. Their HUD's update, the world's mobys and the frame counter 0x15f3f8 hold in mode 1 (the game's own rule).
4. Story movies of the level exit (`movie_start(k)` in level_exit.cpp, in the loops, not game mode 1) are not touched.
5. The silence is the host's mix gain (`movie_gl` / `movie_gr`), not `snd989_own_volume(5, ...)`: that scales the mirror's
   group master volume (command 0x09), and the movie's samples do not pass through it (they are added by `movie_hw_audio_add`
   with the IRX's gains), so it would not silence them.

Runs to make (headless pair, Shared mode, Novalis, level 1; `room_run` of tests/lib.sh):
- (f7m) `RAC1_MULTIHERO_MOVIE_AT=3@600:2` on both machines: the owner line `player 2's`, `the other players play on`, the
  end line with K near the movie's frames, 0 desyncs; player 1's hero moved during the movie (its position before and after).
- (f7n) the same without `:2` (player 1's): owner 1, player 2 plays on, pad 1 untouched.
- (f7o) the natural one: Novalis' president scene with player 2 (`RAC1_MULTIHERO_SCENE_AT=<scene>@<n>:2` then the talk's
  movie): owner by rule 1 or 2, as in the log of 19 December.
- (f7p) Start of the other player during the movie: the movie goes on; the owner's Start: it ends (`[movie] end ... (skipped)`).
- (f7q) skip on the owner's machine while the other plays: no desync; (f7r) `RAC1_FREE_SCENES=0`: the movie everybody's as
  before; (f7s) single player's hash and a Co-op pair as before.
- (f7t) Daino, windowed: player 2 sees its movie and hears it; player 1 sees the last picture held and hears nothing of the movie.

### 15.19 Built: a room's movie shown, the game goes on (rac1, 20 December 2026; a prototype)

Daino's ask (20.12): an Infobot's movie in a room should not stop everybody; the other players see it on the Infobot. Done for
`movie_play`'s movies asked for by an object (the Infobots' after their scene, the ship's) in free mode's rooms with F7 on;
`RAC1_ROOM_MOVIES=0` on every machine turns it off. Single player, local split screen and Co-op are untouched (`spsame` alike).

- **No game mode 1.** `g_movie_play_hook` (frame_stages.h, from `movie_play` before `movie_start`) takes the movie: no sound or
  music stopped, no fade, no GS memory stored, the game goes on in mode 0 for every player.
- **Whose it is**: as 15.17: the player in whose context the game stood, else the player whose scene ended up to 300 frames
  before (the Infobot's scene), else the one whose context asked for it (the moby pass's nearest player).
- **What waits**: the object that asked for it (`g_moby_held`: the visible pass leaves it out, as mode 1 holds it), so its next
  step (the Infobot's second scene) comes at the movie's end; the owner's hero: its packets idle (`room_movie_input`). The owner's
  Start pressed again skips it, for everybody, at the next frame.
- **Its length**: the last GOP time code of the PSS (`movie_hw_last_time_code`) plus half a second, at 60 game frames a second:
  the same on every machine. The decoder's own end is not used (a machine's decoding never decides anything).
- **The host's part**: every machine opens the movie (`movie_player_open`) and decodes the pictures due. The owner's machine
  shows them whole (`movie_hw_show`: its frame is a movie's) and lowers the world's sound under it (x 0.3). The others' draw
  the picture over the world, facing the view, 2 x 1.5 units round the object (1.2 above it; the testing switch's: 2.5 above the
  owner's hero), not past 60 units (`players_room_screen`, orig_main), with its sound by the distance (whole within 6, nothing
  past 40).
- **Joining mid-movie**: the movie (owner, object, disc place, length, frames gone, Start state) is in the players' net state
  (version 6). Who joins holds the same, decodes up to now and lets the sound before now go.

Logs: `movie N is player P's (why), shown in the room: F frames, the game goes on`, `player P's Start skips its movie`,
`player P's movie N (shown in the room) ended after E of F frames: why`, `joined mid-movie: ...`.

Test: rac1-scratch/mp-audit/tests/roommovie.sh (`RAC1_MULTIHERO_MOVIE_AT=3@300[:2]`; `BJOIN=` a third machine joins during it).
Runs of 20.12: player 1's and player 2's movie, 2895 frames on both, same end, the other player walking and jumping through it,
0 desyncs; a third machine joined 39 frames in and ended it with the others.

Not done: the picture is drawn over everything (no depth test: seen through walls within 60 units) and is a flat rectangle facing
the view, not the Infobot's own hologram; a talk's movie (Novalis' president, `talk_step` at its end) and the level exit's story
movies go on as before; the owner's hero can still be hit while it waits.


### 15.20 Fixed: the map in a room (rac1, 20 December 2026)

Daino: in a Shared game, R3 and Select opened the map and paused the game. The game opens its map (screen 0xa) on Select or R3
(pressed 0x500, game_frame.cpp); in a room only Start and Select were taken off the record, so R3 reached the world and its map
held everyone. Now Select and R3 open this player's own map as the room's pause menu does (room_menu_open(player, 0xa): the
game's map in the player's context, the world goes on), and Start, Select and R3 never reach the room's world. Alone (no room),
the map is the original's, as before. Test: rac1-scratch/mp-audit/tests/roommap.sh (RAC1_MP_PAGE_SCRIPT action `room-map`).


### 15.21 Built: Shared mode's one inventory, on any planet (rac1, 20 December 2026)

Daino, after the game with Ania (her Suck Cannon got on Eudora never reached him on Aridia): in Shared mode weapons (bought
ones too), ammo, bolts, gadgets and items are everyone's, and kept equal at once on any planet, not only in one room.
Section 5's "what the player keeps" no longer holds in Shared (Independent, 16, is the mode where each keeps their own).

- Weapons and gold weapons are two more progress kinds (6: owned[item] of the ids not in the Items pages, 7: 0x13e520), OR as
  the others; applied by setting owned and given (not item_give: its ammo would be counted twice).
- Bolts (0x15ed98) and each item's ammo are counters: kinds 8 and 9 (Merge kMax), id `member << 6 | slot` (0 bolts, n ammo[n]),
  each member's total of what came in and went out. Each frame the slots' change since the last look is counted: alone by
  this machine under its own member; in a room by every member alike under the room host's member, which alone records it.
  Another member's count grown is applied as the difference (never below 0). The session's first (the host) records what it
  has as its own; a guest takes the session's (sum of all) with its campaign (F3e).
- In a room, the inventory and bolts are the game's one copy (`players_items_shared`, synced mode's S1); what each machine has
  applied of every member's count travels with the room's state (players net state 7, `progress_map_state`).
- `RAC1_SHARED_OWN_ITEMS=1`: the old way. Testing: `RAC1_BOLTS_POKE=<frame>:<delta>,...`; rac1-scratch/mp-audit/tests/sharedinv.sh
  (apart: two planets; room: a room of two and a third machine on Aridia). Both: equal bolts everywhere, the weapon on all, 0 desyncs.
- The initial kind 10 experiment used OR on bytes from several save rows.
  The original external `sharedflags.sh` used hit counters as test data.
  Section 15.23 describes the revised rules. Run `planet-order` and
  `shared-flight-host` / `shared-flight-guest` for the current behaviour.

## 16. A later mode: independent (Daino, 2026-12-11)

Each player plays their own game: their own progress, weapons, bolts, everything. Nothing is shared. Players only see
each other: in the lobby and the directory (who is on which planet), and in the world when they happen to be on the same
planet (optional: rooms as F4).

- Cost on top of free mode: small. It is free mode with Progress off: no `rac::net::Progress` (or one with no kinds),
  `progress_map` not run, F3e's replace off. The directory (Presence), the arrival rule and rooms stay as they are.
- In a room each machine still plays one world (lockstep): what differs is only that the world is the room host's at
  the join (its progress on that planet, its doors, its gold bolts) while each player keeps their own player part
  (as the heroes already do, M3). Leaving the room, the machine's own world comes back from its own save of that
  planet: the room's changes to the world are not taken home (or, simpler, rooms off in this mode: players see each
  other only in the directory). To decide when it is built.
- The lobby gains a third choice (Together / Free / Independent), the setting byte 0 a new driver value; a guest of an
  older build refuses it by the Hello's requirements.

### 16.1 Built: I1 (rac1)

Chosen when built (2026-12-11): rooms off in this mode, and the mode carried by a new setting byte instead of a new
driver value, so that nothing of anyone's campaign can cross:

- Setting byte 3 = 1 with byte 0 = 3 (free): `settings_of(kIndependentDriver)`, `independent_of()` (net_lobby).
  `net_play_start(..., independent)`: Presence only. No `Progress`, so `progress_map` is not run, nothing is recorded
  or applied, and there is no F3e replace. `room_step` does nothing, so there are no rooms. The pause menu, the
  Vendor, the quick select and the ship are each machine's own, as when alone in free mode (`advanced_world_pause_off`).
- A guest of an older build reads byte 0 (free) only. It runs its own Progress, but the host runs none, so no event
  reaches it and its campaign stays its own: it plays independent too, without knowing it (no refusal needed).
- Menus: the Multiplayer page's mode radio has a third choice, Independent. On the main menu, Online offers
  Host co-op / Host free / Independent / Join. The pause menu's host rows stay Off / Co-op / Free: choosing Free in
  an independent game switches it to free (G4c's notice, the guests join again). Script action `host-independent`;
  `RAC1_NET_AUTO_DRIVER=independent`. `NetPlayStatus::independent`.
- mp_menu's EE block MPM grew to 0xda000..0xdf000 for the two new texts.
- Logs: `[free] independent mode: each machine its own campaign, nothing shared, no rooms`.

Runs: (i1) two machines, `RAC1_NET_AUTO_DRIVER=independent` on both, both on one planet, a gold-bolt poke on the
guest (`RAC1_PROGRESS_POKE=1200:0:4:1`): the directory lines show both members, no room forms ("arrival" lines
absent), the host's log has no event for the poke; (i2) the same with `RAC1_NET_AUTO_DRIVER=free` as the control
(the poke reaches the host); (i3) single player's hash as before; (i4) windowed: Multiplayer > Online >
Independent, New Game, a guest joins from the Join page.


### 15.22 Built: entering a room at the flight's end (rac1, 20 December 2026)

Daino asked for the room's state to come over while the ship flies, not after arrival. The level is built only after the
flight: the loading screen reads the files and the sound bank, then the overlay's start makes the level. A state taken
during the flight would replace a load still in progress, so the transfer stays at the first frames in play. What changed:

- A machine arriving on a level where a room already plays enters it after 2 frames in play (`RAC1_ROOM_JOIN_AFTER`,
  testing). Before, it waited a second and played on alone, then jumped into the room's world. Forming a new room still
  waits a second.
- A room's state sent from one guest to another is packed too (`RAC1_PACK_GUESTS=0` turns that off). Every member runs
  the same build (the sim capability), so a guest that packs for the host also reads packed blocks. tests/guestroom.sh:
  356 pages in 574 KB, where 465 pages took 1861 KB raw.
- Not changed: the room's host still spends about 50 to 170 ms of one frame serving the state. That time goes to the
  pages' hashes and the packing.

### 15.23 Built: the levels' rows as the world's facts (rac1, 20 December 2026)

Phase 2 of the shared world (the engine's docs/world.md; phase 0's scan in rac1-scratch/flag-readers). Rows 3004, 3005 and 3006
of every level are no longer kind 10's bytes. They are `rac::world::Facts` rows, one Progress kind each:

| Kind | Row | Rule | What |
| --- | --- | --- | --- |
| 11 | 3004 at 0x14c050, 16 B a level | kGrow | a level's doors, items, checkpoints (0xff: done) |
| 12 | 3005 at 0x14c190, 256 B a level | kBits | a bit a placement uid: gone for good. 655, 1038 and Quartu's 233 / 491 clear bits again |
| 13 | 3006 at 0x14d590, 256 B a level | kGrow | a level's group counts |

**Planet progress, 22 December.** Kind 1 carries unlocks (game item 14).
Item 20 holds an ordered, zero-terminated list of planet IDs. A guest
rebuilds the list when taking the session campaign, keeping the relative
order of surviving destinations and the planet currently occupied.
Subsequent unlocks use `level_mark_visited`. Combining list entries with
bitwise OR could turn IDs 1 and 2 into an unrelated destination 3.

Kind 10 retains the existing IDs of level item 3001 and uses maximum.
A planet can be unseen (0), reached (1) or complete (2). The active
planet receives remote completion at departure. In particular, reloading
an older stage must never combine 1 and 2 into 3. Umbris tests for 2
explicitly in `level_exit.cpp`.

Game items 1004/1005 and level items 4001/4002 count hits and deaths.
See `hero_input.cpp`. They stay out of interplanetary progress events.
A room still shares its simulation snapshot. The save format is unchanged.

- **No working copy in the store.** The game writes all three rows in their save place at once. 0x15fc88 is 3004's slice as
  it was when the level loaded: level_setup_body copies it, and class 830, the doors and the infobot compare it with the
  row to tell "done during this visit". 0x1ba4d0 holds the 3005 bits set during this visit: the level's setup clears it, and
  moby_drop_bolts, the checkpoints and the floor switches set it with the row. So a fact from elsewhere is written in the
  row alone. On the loaded level, the readers that compare take it as done during this visit, and a 3005 bit goes to
  0x1ba4d0 as well (`world_live`).
- **When.** Alone, a fact is applied when it is polled. In a room, it is applied at the room's tick (F4d), and only the
  room's host records the room's own facts. A state taken from another machine (a join, a room, a resync) rebases the store
  (`progress_map_state_taken`), so the rows that came with it are no one's new facts.
- **The session's start.** The host gives every word it has. A joining guest takes the session's words (F3e), its own that
  the session lacks cleared.
- **Leaving a level.** `Leave::kKeep`: the store's words stay in the row.
- **Classes that read their row only when they spawn** (phase 0's 12). Now, on the loaded level, the Veldin finale's
  breakable 885 and Umbris's lava platform 1069 are retired when their byte becomes 0xff elsewhere. The others show it at
  the next visit: the Blarg bridge 1028, the cut ships, the Batalia shuttle, Rilgar 855, Clank's pad, switch 1038, pickup 437,
  the sandmouse, mover 631 and walker 857. Their spawn code builds children or picks a route, so doing it again live needs
  each class's own reaction.
- **Testing:** `RAC1_WORLD_POKE=<frame>:<row>:<level>:<n>:<value>` writes a row as the game would. tests/worldfacts.sh: three
  players on Novalis, Kerwan and Aridia.

### 15.24 Fixed: a guest left waiting when the room's host leaves (rac1, 21 December 2026)

Daino and Anya, 21 December: the host boarded the ship on Rilgar, the guest left the room, joined the same room again 2 frames
later and waited for its state for ever. The directory still showed the room: the host's own entry was one round trip away
(about 67 ms, against 33 ms of `room_join_after`). An earlier boarding in the same game went well: a race.

- `room_stale`: the entry of the room just left is not trusted until it changes, or for 10 s (`kRoomGoneUs`).
- `room_wait_check`: a guest waiting for a room's state goes on alone when the directory says that the host is not in that room
  any more, or when nothing came from it for 20 s (`kRoomAnswerUs`; the host lets it go at `kMsgRoomGone`).
- A machine asked for a room it does not host, or on another planet, answers with `kMsgRetry` at once.
- A guest that leaves the room while it waits in a resync keeps its own hero (`players_go_alone` by the ticks played).
- An out of sync names its parts in both logs: each side sends its hashes by part at that tick (`kMsgParts2`), "the parts that
  differ: ...". The lines before were taken when the report arrived, not at the tick, and could not be compared.
- tests/hostleave.sh: the host boards over a network with 40 ms each way (udpdelay.py).
- Each machine's own camera options (0x15eddc / 0x15ede0) back at the room's end (`own_options_restore`): the room's state held the
  room host's, and alone they were taken from it as this machine's own (Daino's camera Normal again after each room, 21/12).
- `fail` writes its reason in the log (`[net] ... failed: ...`): on Batalia (21/12) a resync's apply failed with no line, the guest
  joined the room again and waited 148 s for a host whose game had stopped.

## 17. Online the game never stops, and a newcomer's own start (Daino, 2026-12-26)

Asked after a playtest in two windows: in Co-op and Shared nothing stops the game, not even for a player alone on a
planet; the Vendor opens for its player only; who arrives where another player is keeps nothing of that player's hero.

**Alone in Shared.** `room_step` forms a room after 60 frames in play even with nobody else on the planet, so Start, the
map and the Vendor are the private ones and an arrival joins at once. A lower member that should form it and does not is
waited for 300 frames. Until the room exists (`NetPlayStatus::arriving`, 600 frames at most) `page_pad` keeps Start,
Select, R3 and Triangle at a Vendor from the world and opens the private menu once the room is there. The original's pause
menu already open when the session starts is closed, and the host's private one opens in its place. The input delay is
the one a Co-op host alone already had, 3 ticks.

**Two rooms on one planet** (two machines that arrive together): `room_merge`. A machine alone in its room, at a quiet
moment, leaves it for the other's: the higher member at once, the lower after 180 frames.

**Arrival** (`SessionFix::kArrivalStart`, `players.cpp arrive()`): `place()` builds the hero from player 1's bytes; then
the newcomer goes to the planet's landing point (0x13e090 / 0x13e0a0, or 1.5 units aside when a hero stands there) with
its own full health. A machine that was already playing on that planet in the session sends its place with its part (R1PP
section 7, skipped by older builds) and stays there. Log: `[arrival] ... source=start|beside the start|own|beside its own`.

**Vendor** (`SessionFix::kOwnVendor`, `vendor_own()`): Triangle at a Vendor opens the private page before the record is
made; `vendor_reach` is the Vendor's own test, so the page opens exactly where the original's screens would. A press that
reaches the world anyway, and the PDA, are answered by `g_vendor_own_hook`: no game mode 5, the page opens on the
player's machine (the PDA's with ammo only, at its prices). Purchases go through `kVendorAction` as before.

What opens are the game's own Vendor screens, run as the private pause menu is (`room_menu.cpp`, `kVendorScreens` /
`kVendorPda`): game mode 5's start, update and draw on the private copy of the memory (`g_vendor_private`). They are placed as
the PDA's screens are, a Vendor made in front of the camera, over the world's live picture (its HUD left out) instead of a stored one. A
purchase is done in the copy at once and asked of the room (`g_vendor_bought_hook`); once the room has done it, or refused
it, the copy takes the player's bolts, ammo and weapons again before each update, so a partner's spending from the shared
bolts shows too. Left out: the Vendor's voice (a stream, which the private memory's sound commands cannot start), the opening
and closing at the Vendor (the world's passes run in them) and the weapon's demo after a purchase. The plain list page stays
for scripted tests (`vendor-open`).

With a 0.9.x player in the session both fixes are off (their simulation has neither); the private page at a Vendor, the
room of one and the rules without the pause need nothing from the others.

Tests: `tests/net/online_profiles.py --case arrival | arrival-coop | vendor-own | vendor-coop | vendor-pda | vendor-buy | pause-alone |
pause-before | room-merge`.

## 18. The players' bodies (Daino, 2026-12-26)

Two Clanks stop at each other because Clank's class has a collision mesh (moby +0x94), which the hero's capsule query meets.
Ratchet's class has none, so two Ratchets passed through each other. A mesh would be met by every query (shots, enemies'
sight, cameras), so his body is only `player_bodies()` (`players.cpp`, `SessionFix::kPlayerBodies`), called at the head of
`hero_collide_resolve`, after the hero's move and before the game resolves its walls and floor:

- a hero does not end nearer another than its last frame ended, inside 0.8 of their two radii and 1 unit of height: who
  walks into a standing player stops, who stands is not moved;
- two that overlap already (an arrival, a respawn) drift apart by 0.03 units a frame, on the ground only towards floor;
- heroes on a board, a rail, the Swingshot, Magneboots, in the ship, down, or Giant Clank have no body.

It reads only the simulation's bytes, so every machine moves them alike. Off with a 0.9.x player in the session.
Test: `tests/net/online_profiles.py --case bodies` (`RAC1_MULTIHERO_BODIES=1`).

## 19. What a glove holds (2026-12-30)

The Bomb Glove, the Mine Glove and the Glove of Doom name the thing in their hand in their pvars +0x50. Every frame they write
its throw's speed (the thing's pvars +0) and its place, and they drop the word only when they find the thing retired (+0x20 0xfd
or 0xfe). One hero's glove runs every frame and a retired moby's slot stays empty for two, so that is enough. With more heroes:

- **A glove that comes back to a slot taken meanwhile.** A bomb in the hand is no hero's item, so its update runs with the nearest
  living hero's context, and `bomb_update` retires a bomb in the hand when that hero holds no Bomb Glove: while its own is down, or
  another stands nearer. Its slot goes to the next moby made, and a glove that did not run in those frames writes a bomb's speed
  into that one's pvars.
- **A copied glove.** The items of a hero placed, or put back beside a living one, are copies with their pvars (`moby_copy`): the
  copy names the other hero's bomb. Two hands hold it, and whoever throws first throws the other's.

Seen in a Co-op of 25,600 ticks on Kerwan between a Wii U and a 0.9.2 PC: four frames after player 2 came back, a puff behind a taxi
(class 235, whose first word names its taxi) held 0x33111110 there, the x of a bomb's speed (`cos_vu` of a quarter turn, by 8.5, by a
60th). Both machines fell at the puff's next update, in the same step. Then with two heroes in one game on Kerwan, player 2 lost again
and again with the glove in hand (`RAC1_MULTIHERO_KILL`): the glove does not run while its player is down, and at each of nine returns,
601 frames later, its word named a retired slot (3), a puff (5) or a thing of class 898 (1). With the fix the same nine returns leave
every other moby alone.

The fix (`held_thing_lost`, `src/game/enhance/held_thing.h`, `SessionFix::kHeldThing`): before anything is written, a thing that is not of
the glove's class, or names another glove as its own, is let go as a retired one is, and the glove makes a new one. With one hero the
test never finds anything. Off with a 0.9.x player in the session, where the old behaviour stays, and its fall with it.

## 20. Each player's loaded item on a PAL disc (2026-12-30)

The game has one item class loaded at a time, in one of two buffers of 0x18000 bytes: which one, and in which buffer, are the words
0x16000c and 0x160010, the buffers are at *0x173e10. Each extra player has its own of all three (`kItemLoaded`, `kItemBuffers`,
`item_class_own`), so that one player's change of weapon is not loaded over the model another player's hand is drawn from.

On a PAL disc the first range was missing. `translate()` took a range as whole when its first and its last byte move alike, and the
region table (`data/regions/SCES-50916.txt`, and 2.00's) has a run of one address there, `00160012 00160012 +0`: a constant of the code
that the matching took for an address. The range's last byte, 0x160013, moved with that one, and the range was left out on every level
(`[multihero] range 0x0016000c (item class: the one loaded and its buffer) not whole on this level: left out`). The Suck Cannon's cone,
0x1e5f30, was left out on 17 of the 19: no code names its last words, so they had no translation.

With one word for which buffer is in use, player 2's weapon was loaded into player 1's buffers. After two changes of player 1's weapon
player 2's was drawn from another class's bytes, and the pose read joints that are not there. Two Ratchets with ten weapons and pads at
random for 4,200 frames, on SCES-50916: 5 of the 19 levels fell (Kerwan, Blarg, Hoven, Gemlik, Quartu). `RAC1_MULTIHERO_ITEMS_CHECK=1`
says it before the fall: "drawn from buffer ..., which holds class ...". On the NTSC-U disc every range is whole.

The fix (`ovl_xlate_object`, `SessionFix::kRegionRanges`): a range that is not whole by its two ends is still taken when every word of it
that the level's code names moves as its first does. A range that was whole stays as it was, so nothing changes on the NTSC-U disc. The
contexts travel in the players' state and are in the session's hash, so it is a rule of the session, off with a 0.9.x player: when one
joins a play that had it, the two ranges leave every player's context at the join's tick, before the state is taken
(`players_region_ranges`).

## 21. The first pictures after the host's state (2026-12-30)

`guest_apply` puts the host's memory on this machine between two steps, when it enters and at every repair of a desync, and the window can
draw again before the next step runs: once or twice on one PC, more with a network between the two. The world's notes of the last step
were dropped there already (`mrpw::scene_begin_update`), the mobys' were not. Those pictures drew this machine's last mobys and read
their classes in the host's memory.

Most classes stand at the same address on both machines. A held item's does not: it is in one of the two item buffers, whichever this
machine loaded last, and on the host nothing may have been unpacked into that one yet. On Blarg with the SCES-50916 disc the host's
unused buffer held the load's leftovers. The first word of the "class" was read as 0x1e241e1e and the game stopped at "Pointer
resolution out of bounds: 0x1e241e1e" (`class_of`, mrp_moby_renderer.cpp). 0.9.2 has it too.

The mobys' notes are now dropped with the world's (`mrp_scene_begin_frame`), in `guest_apply` and where a refused state is taken back.
It is drawing only: no rule of the session, and a machine that has it plays with one that has not.
