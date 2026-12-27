# Multiplayer menus: playing online without the debug tools (design, 2026-12-11)

Status: **design**, nothing built yet. It turns what the debug tools try today into menus a player can use:
- the Online tab (`src/_devtools/dev_net_lobby.*`, over rac-engine's `rac::net::LobbyModel`);
- the lockstep play (`dev_net_play.*`);
- the heroes (`dev_multi_hero.*`, [multi-hero.md](multi-hero.md), [multi-hero-n.md](multi-hero-n.md));
- the drop-in (multi-hero-n.md 14).

It follows rac-engine's `docs/online-ui.md` (the screens, the messages, the model) and fits it to RAC1's campaign.

## 1. The choice: open a running game, join from the menu

online-ui.md describes a lobby before the game: everyone gathers, everyone is ready, the host starts. For a
campaign, that is the wrong order now that drop-in works (multi-hero-n.md 14.26): the host must first be *in* a game
(a save, a planet), and friends come and go while it runs. So RAC1 does it the other way round:

- **The host plays, then opens the game.** Pause menu > **Multiplayer** > **Open to friends**. From then on, friends
  can join with the code or from the LAN list, at any time, and leave at any time. Closing the game sends them back
  to their main menu. The host's game is never held for a lobby; it pauses only for the join's state transfer.
- **A friend joins from the main menu.** Main menu > **Multiplayer** > **Join with code**, or **LAN games**. The friend
  picks their own save, which brings their player part: weapons, ammo, bolts, health ([multi-hero.md](multi-hero.md)
  M3). Then they connect, their game loads the host's planet, and they take the host's state and appear beside the
  host's hero.

A pre-game lobby (everyone ready, then start) is kept for later modes that need it: an arena, a race. `LobbyModel`
already has it, so it is not a dead end.

**Changed on 2026-12-14** (Daino): a game hosted from the main menu opens with a lobby before it starts; opening a
running game from the pause menu, and joining one, stay as they are. Section 11.

## 2. The pages

Each page is built from the game's own widgets, as Options > Advanced and the Mods page are:
- a copy of the Camera page;
- its settings widget, for the rows;
- a help label under it;
- the texts through the text lookup's own ids (`advanced_text` / `mods_text`, in the five launcher languages).

No new art.

**Main menu > Multiplayer** (a fourth entry after Options; its root page gets one row):
- **Join with code**: one row per character of `K7QM-2XA`. Up and down step the character through Crockford
  base32, left and right move between characters. A `@relay` suffix comes from Settings, or from a pasted code on PC.
  Cross joins.
- **LAN games**: `LanBrowser`'s rows: name, players `n / 4`, ping. A row is greyed with its reason ("Another
  version", "Full"). A running game is not greyed, because drop-in joins it.
- **Recent**: the last five codes and LAN hosts (online-ui.md 4).
- **Settings**: the player's name, the relay (`@host[:port]`, empty for the project's), local players on this machine
  (1..4, multi-hero-n.md 13).

Then **Choose your save**. The Load Game page is reused: the save's player part is sent at the join. An empty slot
means a new player: the default part.

Then a status line: "Finding the game…", "Connecting…", "Going to <planet>…", "Joining…". Each failure shows its own
message (online-ui.md 3) and goes back to the Multiplayer page.

**Pause menu > Multiplayer** (one more entry in the pause page's list, only in a build with net):
- On a game that is not open: **Open to friends**: who can join (LAN only, or Friends with the code, the default),
  max players (2..4), **Host can pause** (on). Cross opens the game: the code appears.
- On an open game (host): the **code**, large; the **players** (name, couch icon for a second local player, ping,
  direct or relayed); **Kick** on a row; the same options, live; **Close the game** (asks first).
- On a guest: the players, and **Leave** (back to the main menu; the guest's player part is written to its own save
  first, multi-hero.md M3).

**In play**:
- banners, "Clank joined" and "Clank left";
- "Paused by the host" when the host pauses and Host can pause is on;
- "Out of sync" or "Connection to the host lost", then back to the main menu with the guest's part saved.

## 3. What is missing below the pages

1. **Out of _devtools.** The play over the network lives in `src/_devtools` and is compiled only with
   `-DRAC1_NET_LOBBY=ON`. The parts the menus need move to `src/game/net/`, still opt-in:
   - `dev_net_play`'s lockstep, transfer and drop-in;
   - `dev_multi_hero`'s players.
   The testing switches stay in `_devtools` as hooks over them. A build without net stays byte-identical, as now.
2. **A guest goes to the host's planet by itself.** Today a guest on another level is told to go there first (the
   Levels tab, or `RAC1_GOTO`). The host's answer (`kMsgRetry`) already names the host's level. The guest then:
   - starts a game from the chosen save, or a new one;
   - asks the game's own level change (`0x24d430`, the Levels tab's request) for that level;
   - asks for the transfer again once it is there and quiet.
   A save from earlier in the story may not have that planet yet. That is fine: the transfer brings the host's world
   anyway (world progress is the host's, multi-hero.md 2).
3. **The host opens a running game.** A Session and a Lockstep started mid-game on the host alone: one player, open
   slots. The first guest is then a drop-in (multi-hero-n.md 14) rather than a start, so the host's game is never held
   for a lobby. The engine needs `Session`/`Lockstep` to start with one member and `drop_in` on. That is already the
   drop-in configuration; it is to be checked.
4. **The player part both ways at the join and the leave.** It is sent today (multi-hero.md M3); writing it back to the
   guest's own save at the leave is built for the start's guests and is to be checked for a drop-in guest.
5. **Texts.** About 40 strings (the pages, the status lines, online-ui.md 3's messages) in the five languages, through
   the text lookup like Advanced's.

## 4. Order

| step | what | proof |
|---|---|---|
| U1 | (3.3) open a running game: host alone, guests drop in; the Online tab gets "Open this game" | headless: a host opens at frame N, two guests join later, 0 desyncs |
| U2 | (3.2) a guest from the main menu goes to the host's planet and joins | headless: a guest started on the title screen with `RAC1_NET_AUTO=join:` reaches the host's level and plays, 0 desyncs |
| U3 | (3.1) the play and the players moved to `src/game/net/`, the debug tools on top; nothing else changes | the drop-in runs of 14.26 clean again; single player RAMHASH unchanged; a build without net byte-identical |
| U4 | the pause menu's Multiplayer page (host and guest) | windowed: open, code shown, a friend joins, kick, close |
| U5 | the main menu's Multiplayer pages (join with code, LAN games, settings, choose your save) | windowed: two PCs, join by code and from the LAN list |
| U6 | texts in five languages, the banners, the messages | each message seen once (scripted failures) |

U1 and U2 come first: they are what a player can do, tried with the Online tab and the scripted runs; the move
(U3) is done once the pages (U4, U5) need the code outside the debug tools.

The launcher's shortcuts (`--join <code>`, `racnative://join/`) come after U5 (online-ui.md 6.4).

## 5. Built

### U1, open a running game (debug tools)

The Online tab (`dev_net_lobby.cpp`) has:
- **Open this game**: it hosts with two heroes and drop-in on, up to 4 players. Once the host is in its own lobby, it
  marks itself ready and starts alone at once. The game goes on in lockstep with one player, and every friend who
  joins later is a drop-in (multi-hero-n.md 14). This is the pause menu's "Open to friends" of section 2, before the page.
- **Drop-in (join a running game)**: on by default in the tab (off with `RAC1_NET_DROP_IN=0`). It is the sessions'
  offer: a host's games accept late joiners, and a joiner's session may join a running game. Changing it remakes the
  idle lobby, so the joins and the LAN list use it.

The scripted runs did this already: `RAC1_NET_AUTO=host RAC1_NET_AUTO_PLAYERS=1 RAC1_NET_DROP_IN=1` starts alone.

Runs requested (headless, every machine `RAC1_NET_DROP_IN=1 RAC1_NET_AUTO_DRIVER=heroes`):
- (o1) the host `RAC1_NET_AUTO=host RAC1_NET_AUTO_PLAYERS=1`; guest A `join:127.0.0.1` with
  `RAC1_NET_AUTO_AT=<host's AT + 300>`; guest B with `<host's AT + 900>`. Proof: the host starts alone (`started with 1
  players`), A and B each join the running game, 0 desyncs to 3000.
- (o2) the same, A leaving (`RAC1_NET_LEAVE_AT`) before B joins: B takes the freed slot.
- (o3) windowed: the Online tab's **Open this game** on one window, **Join address** 127.0.0.1 on a second, a while later.

Results (rac1 d967b1b, engine fed0bd3, headless): (o1) the host started with 1 player; A joined at game frame 1271,
B at 1803 as player 3; 0 desyncs (host to tick 3599). (o2) A joined at 1216 and left at 1500, B joined at 1845 in the
freed slot; 0 desyncs. (o3) could not be clicked on the PC (Wayland, no input tools): the buttons now have a test hook.

**Test hook for windowed runs.** `RAC1_NET_UI_OPEN_AT=<host frame>` presses **Open this game**, and
`RAC1_NET_UI_JOIN_AT=<host frame>:<address>` types the address and presses **Join address**. Both run the buttons'
own code (`open_this_game`, `join_typed_address` in `dev_net_lobby.cpp`); the frame counts the host frames of that
window. (o3) is then: window 1 `RAC1_NET_UI_OPEN_AT=600`, window 2 `RAC1_NET_UI_JOIN_AT=1500:127.0.0.1` (and a third
with `2400:127.0.0.1`), both on the same level.

### U2, a guest goes to the host's level by itself

The host's answer already names its level. Now the guest goes there (`RAC1_NET_TRAVEL=0` turns this off, and the old
"go there first" message is back):
- **At the start** (`kMsgRetry`): the guest goes to that level and asks again once it has been there, in play and
  quiet, for 60 game frames. Meanwhile its game plays alone and the host keeps waiting, as before (up to about a minute).
- **A drop-in newcomer** (`kMsgRefuse`): the running game is not held for a level load. The host refuses the newcomer
  but no longer kicks it at once, so the refusal (with the level) arrives; it kicks it only if it is still there after
  3 seconds. The guest leaves the session, goes there, and its lobby joins again the same way (the Online tab: the same
  address or code; `RAC1_NET_AUTO=join:`: the same address).
- **From the title screen**: the guest names no level (`0xffffffff`) and sends at once. The host's answer then makes it
  skip the boot to that level (the debug menu's skip, `boot_skip_to`). The game it plays is a new one; the transfer
  brings the host's world anyway. Choosing a save first is U5's page.

The level change is the game's own (`level_change_request` then `level_exit_to`, as the Levels tab and `RAC1_GOTO`),
asked once, before a game frame, only in play and quiet (game mode 0, no dialog stream), so never inside a cutscene.
`[net]` lines: `going to the host's level N (from M)`, `from the title to the host's level N`, `on the host's level N,
quiet`, `refused, the host on level N: going there, then joining again`, `joining the host again`.

Runs requested (headless, `RAC1_NET_AUTO_DRIVER=heroes`):
- (u1) start: host `RAC1_NET_AUTO=host RAC1_GOTO=2@100` (on Novalis); guest `join:127.0.0.1` on Veldin, both
  `RAC1_NET_AUTO_AT=600`. Proof: the guest goes to level 2, the transfer happens there, 0 desyncs to 3000.
- (u2) drop-in: as (u1) with `RAC1_NET_DROP_IN=1` and host `RAC1_NET_AUTO_PLAYERS=1`; guest AT 900. Proof: refused,
  goes there, joins again, 0 desyncs; the host never held longer than a moment.
- (u3) from the title: as (u2), the guest with `RAC1_BOOT=1` (the boot, no level asked) and AT 300. Proof: it skips to
  level 2 and joins, 0 desyncs.

Results (rac1 adac8c6, engine fed0bd3):
- (o3) windowed with the hooks: three windows, P2 joined at host tick 1163 and P3 at 1214, 0 desyncs, 59.9-60 fps,
  no audio underruns. Two issues: the guests drew player 1's view and HUD (only `RAC1_MULTIHERO_NET_VIEW=own` gave
  the own view), and the host was held ~780 frames at the first join while the newcomer waited for a quiet frame
  (`waiting for a quiet frame ... to send the hashes`).
- (u1) the guest went to level 2 by itself and joined there, 0 desyncs (to tick 1799, the run's cap).
- (u2) refused at 900, travelled, joined again at host tick 1774, 0 desyncs, the host held 0/24/68 around the join.
- (u3) from the title to level 2, joined at host tick 1220, 0 desyncs.

Changes after them:
- **Own view and HUD by default in a drop-in game** (the menus' way): `dev_multi_hero_net(..., own)`. Each machine
  draws its own player's view and HUD, as confirmed in N3's and drop-in's runs. `RAC1_MULTIHERO_NET_VIEW` and
  `RAC1_MULTIHERO_HUD` still choose when set (`1`: player 1's). A game without drop-in keeps player 1's by default.
- **A drop-in newcomer sends its hashes without waiting for a quiet frame**, only for the end of a level load: the
  running game is held for it from its join's tick, and the transfer replaces its whole state (a cutscene or dialog
  included). The start's guests keep the quiet wait.
- The `joining the host again` line shows the frame it is printed at.

Reruns requested: (o3) again (expect each window its own view and HUD, the host held only briefly at each join) and
(u2), (u3) (0 desyncs).

Rerun results (rac1 1682114): (o3) each window its own view and HUD, joins at host ticks 649 and 1411, the host held
15 and 30 frames at the joins (780 before), 0 desyncs, 59.9-60 fps, no underruns. (u2) joined again at host tick 1801,
0 desyncs. (u3) from the title, joined at 1296, 0 desyncs. The hooks count host frames, not game frames (by design: a
held frame is a host frame without a game frame).

**A level mod's level** (mods.md) has its base level's number in the game's memory, so the number alone sent the guest to
the original planet. Each machine says which level mod's level it is on with `kMsgLevelMod` (a hash of its `level.id`, 0 for
the game's own), before a guest's `kMsgProbe` and before the host's `kMsgRetry` or `kMsgRefuse`; the guest chooses that level
before it travels. In Shared the directory entry carries the same number (`info[2..5]`), and only machines on the same one form
a room. A guest that sends no `kMsgLevelMod` (0.9.2 and before) is removed by a Co-op host on a level mod's level. The Co-op
lobby still names only the level's number at the start, so its guests load the original planet first, then the mod's level. With an older host
only the number tells the two apart, as before: on a mod's level every machine needs this version. A Shared room removes
nobody: an older guest there is asked to retry, plays alone and asks again.

**A flight to a level mod's level, or from one to its base level**, chosen on the ship's map during an online game goes as
`kTripLevelOffer` (`room_menu.h`), which carries the level's number of `kMsgLevelMod` beside the planet's. The level is on the
ship's list whatever planets the save has unlocked, so only the game's own planets are checked against the unlocks. In Shared the
traveller alone needs the mod. In Co-op the offer is made only while every machine has the rule `mod-state`; a machine without that
mod on answers no, and everybody stays. A flight that does not leave is said in the chat on each machine it concerns.

### U3, the players and the play moved to `src/game/net/`

The extra heroes and the play over the network are out of the debug tools, so the menus (U4, U5) can use them:

| before | now |
|---|---|
| `src/_devtools/dev_multi_hero.{h,cpp}` | `src/game/net/players.{h,cpp}` |
| `src/_devtools/dev_net_play.{h,cpp}` | `src/game/net/net_play.{h,cpp}` |
| namespace `rac1::devtools` | namespace `rac1::mp` |
| `dev_multi_hero_<x>()` | `players_<x>()` |
| `dev_multi_hero()` | `players_frame()` |
| `dev_player_part_apply()` | `players_part_apply()` |
| `dev_net_game_frame()` | `net_game_frame()` |
| `net_play_draw()` (ImGui) | `net_play_status()`; the tab draws it (`dev_net_lobby.cpp`) |

The code is otherwise unchanged. What it asked of the debug tools is now two hooks the debug tools set at start:
- `g_host_frames(speed_one)` (`players.h`): the game frames on the main thread, and online the speed 1. `dev_menu.cpp`
  sets it (the menu's settings, as before).
- `g_auto_frame(game_frame)` (`net_play.h`): the scripted lobby before each frame (`RAC1_NET_AUTO`).
  `dev_net_lobby.cpp` sets it.

Build: the library `rac1_mp` (`src/game/net/CMakeLists.txt`) is still opt-in, built with the debug tools as before
(the hooks in `orig_main.cpp` stay under `RAC1_DEVTOOLS`), and `net_play.cpp` only with `RAC1_NET_LOBBY`. A build
without the debug tools has none of it, as before. A switch of its own for the multiplayer comes with the pages.

Checked in the cloud: builds with the net lobby on (engine `net`), with it off (the pinned engine), and without the
debug tools (compile only, no game data). Runs requested: single player RAMHASH equal to 1682114 (with
`RAC1_SIM_INPUT=shipwalk`), (o3) and (u2) again, 0 desyncs.

See also [multiplayer-modes.md](multiplayer-modes.md): the two modes (synced, free) the menus will offer.

### U4, first part: the lobby out of the debug tools

The lobby the Online tab drove is now `src/game/net/net_lobby.{h,cpp}` (`rac1::mp::Lobby`, `lobby()`,
`lobby_frame()`, `open_this_game`, `join_typed_address`, `join_typed_code`, and the settings and config helpers). The
tab (`dev_net_lobby.cpp`) draws it and keeps only what is testing: the scripted lobby (`RAC1_NET_AUTO`), the button
hooks (`RAC1_NET_UI_*`) and its ImGui page. Nothing else changed; the runs of U1-U3 cover it.

**How the pages are drawn (to decide).** The game's own pages (Advanced, Mods, Exit) are copies of the original's
widgets inside its pause and main menus. That fits a Multiplayer page in synced mode, where the pause menu holds the
world for everyone anyway. Free mode needs pages that do not pause (multiplayer-modes.md 6: the pause menu, the Vendor,
the quick-select). Those cannot live in the original's menus, which stop the world. Recommendation: one host-drawn
overlay in the game's style (its font and boxes), used by the Multiplayer page in both modes and by free mode's pause
and Vendor pages. The widget copies stay for the settings pages.

U3's runs (rac1 98aa285): single player shots at 600/1200/1800/2400 and the RAMHASH identical to 1682114; (o3) 0
desyncs, own view and HUD, ~60 fps, host held 11 and 27 at the joins; (u2) 0 desyncs.

### U4, second part: the Multiplayer page (first form)

`src/game/net/mp_page.{h,cpp}`: the page as a host-drawn overlay (agreed 2026-12-11). In the pause menu (game mode 3)
Select on pad 1 (or F4) opens it; Select, F4 or Back closes it. While it is open pad 1 reads idle for the game (the
packet is made idle before the record, so over the network every machine sees the same idle record). It shows the
lobby's state and the play's line, and:
- not connected: **Open to friends** (`open_this_game`) and an address to join;
- hosting: the code (with a relay) or the LAN port, the players (slot, name, ping), **Remove** for each guest (the
  session's kick, also while running), **Close to friends** (the session ends; the guests go on offline);
- a guest: the players and **Leave**.

First form: Dear ImGui through the debug tools' frame (so `--debug-tools` for now), styled as a dark rounded box with
grey text; the game's own font comes later. The game's world is never stopped by the page itself.

Testing: `RAC1_MP_PAGE_SCRIPT=<game frame>:<action>,...` (headless too): `open`, `close`, `host`, `join:<address>`,
`leave`, `kick:<member>`, each logged as `[mp] game frame N: RAC1_MP_PAGE_SCRIPT ...`; the page's own presses log
`[mp] the Multiplayer page: ...`.

Runs requested:
- (p1) headless: host `RAC1_MP_PAGE_SCRIPT=600:host`, two guests `RAC1_MP_PAGE_SCRIPT=1500:join:127.0.0.1` and
  `2400:join:127.0.0.1`, all `RAC1_NET_DROP_IN=1`; then the host `3300:kick:2`. Proof: both join (drop-in), 0
  desyncs, the kicked guest goes on offline, the others play on.
- (p2) windowed with `--debug-tools`: open the pause menu, press Select: the page shows; screenshot (the frame
  shots are taken before the overlays, so a screen grab). Press Open to friends with the pad.

Results (rac1 4a717ef, engine fed0bd3): (p1) windowed: A joined at tick 1092, B at 1978, each its own view and HUD;
B removed at 3300 went on offline; 0 desyncs. Headless the script's presses did nothing: the lobby was pumped only by
the debug menu's frame. Fixed: when no `lobby_frame` ran since the last game frame, `page_pad` runs it (not with
`RAC1_NET_AUTO`, which drives the same lobby its own way). (p2) windowed open / host / close / join in turn, each
logged, A joined the running game, 0 desyncs, 59.9-60 fps; no screen grab possible on the PC (Daino looks by hand).


### U5, first form: the Multiplayer page on the title, joining by code, LAN, recent (2026-12-11)

The same overlay page (`mp_page.cpp`) now opens on the title too (Select or F4 while the boot shows its menu), and its
"not connected" view is the main menu's Multiplayer page of section 2:
- **Join with code** (typed, upper case) and **Join address**;
- **LAN games**: the `LanBrowser` list (the lobby browses while nothing is joined), name, players `n / max`, ping; a game
  of another version or full is greyed with its reason; a running game is not (drop-in joins it);
- **Recent**: the last five codes and addresses joined, newest first;
- **Settings**: the player's name and the relay (`@host[:port]`, empty: the project's);
- in the pause menu only (a game must run to be opened): **Together** or **Free (each their own game)**, then **Open to
  friends**. Free opens with driver 3 (multiplayer-modes.md 12), together with the two heroes as before.

A guest joining from the title goes to the host's planet by itself (U2). **Your player** (on the title): "A new player"
(the default weapons, no bolts) or a save slot 1-5. A slot's player part (multi-hero.md M3: the inventory's four pieces,
the bolts, the health's most) is read from this machine's saves without loading the game (`players_part_of_slot`: the
card folder's `save<N>.bin` decoded, or the r1s form's `save<N>.r1s`; each section's bytes from the game list's record
whose addresses hold it, `save_items.h`; a section no record holds keeps the default). The part is what the guest sends
at its join (`players_set_own_part`), also through U2's trip to the host's planet; it is dropped once the guest is back
offline in a game. A guest already in a game brings that game's part, as before. Not yet: writing the earnings back
into the chosen slot at the leave (the save is the player's to make, from the pause menu, after the leave).

The settings and the recent list: `<config>/multiplayer.txt` (`~/.config/rac1-native/` on Linux; `RAC1_MP_FILE`
instead): `name`, `relay`, `recent code|address <what>` lines. `RAC1_NET_NAME` / `RAC1_NET_RELAY` still win.

Testing, new `RAC1_MP_PAGE_SCRIPT` actions: `host-free` (open in free mode), `code:<code>` (join with a code),
`lan-on` (browse the LAN now), `lan:<n>` (join the n-th LAN game listed), `save:<slot>` (0 .. 4, -1 a new player:
the save brought; logs `[multihero] slot N's player part: K of its sections from the save`).

Runs requested:
- (u5a) headless: host `RAC1_MP_PAGE_SCRIPT=600:host`; guest started on the title with
  `RAC1_MP_PAGE_SCRIPT=200:lan-on,400:lan:0` (and `RAC1_MP_FILE=/tmp/mp_guest.txt`): the guest finds the host on the
  LAN, goes to its planet, joins (0 desyncs); its file then holds `recent address ...`.
- (u5b) as u5a with the host's `600:host-free`: both in free mode (`[free]` lines, the directory of 12.5).
- (u5c) windowed with `--debug-tools`: on the title press Select: the page with the LAN list; Daino looks by hand.
- (u5d) as u5a with the guest's `100:save:0` (a slot with weapons and bolts on the guest's card): the slot line says
  6 of 6 sections; once joined, player 2 has that save's bolts and weapons on both machines (the 600-frame counters line).

Run u5a on cc4bd19 (host on Novalis, the guest's LAN join from level 0): refused for its level, the guest went to level 1
and was quiet there, but never joined again. The refusal ends the session inside the play (net_play leaves it while it
drives the session), so the LobbyModel still said running and `lobby_frame`'s rejoin waited for an ended or idle lobby
for ever; the scripted path (dev_net_lobby) does not look at the lobby's state. Fixed in `net_lobby.cpp`: a running lobby
whose session has ended counts as over. Rerun u5a as before: "joining again, on the host's level" after the quiet line,
then the join and 0 desync.

### U6, first part: the page's texts in five languages (2026-12-11)

`src/game/net/mp_texts.{h,cpp,inc}`: every text of the Multiplayer page (about 60) in English, French, German, Spanish
and Italian, one line per text in `mp_texts.inc` (`RAC1_MP_TXT(id, en, fr, de, es, it)`; a text with `%` fields keeps
them in the same order in every language: checked when the table was written). The language is the game's text
language (0x15ed88, the Language page's), read at each draw; `RAC1_MP_LANGUAGE=en|fr|de|es|it` forces one (testing).
The page's widgets keep their ids (`label##id`), so a language change keeps their state.

A lobby that ended now says why in the player's words (online-ui.md 3): removed by the host, the game full, already
started, closed by the host, another version, connection lost, not reachable, not a code, a code of a newer version, no
relay set, the relay not reachable, no game with that code, the port in use. The engine's detail stays under it in
grey (for a report). Leaving yourself says nothing.

In-play banners: "<name> joined" / "<name> left" at the top of the screen for 4 s (the page's look, fading out),
from the lobby's rows compared at each draw while a game is open or joined (not at this machine's own join or leave);
each logged `[mp] banner: ...`. Drawn with the page (windowed, `--debug-tools` for now).

"Paused by the host" / "Paused by player N": in two heroes (synced), while another machine's player holds every
machine in its pause menu (game mode 3; whose Start opened it: `players_menu_player`, the same on every machine), a
line at the top of the screen with a gold border, logged once per run `[mp] banner: Paused by ...`. The Vendor (mode 5)
is not marked yet.

The play's own words: `net_play` now says each player-facing wait or end as a `NetWord` and a number (going to the
host's planet, go there first, waiting for a quiet moment, removed at the start, the session ended, a joining player
removed, joining failed), which the page words in the language with the planet's name; the English line stays in
`NetPlayStatus::message` for the logs and the Online tab, and under a failure in grey.

Run requested: (u6a) windowed, `--debug-tools`, `RAC1_MP_LANGUAGE=it` (and `de`): the page on the title and in the
pause menu in that language, no missing glyph (accents); a guest joining and leaving shows both banners; Daino looks
by hand. (u6b) a join with a wrong code
(`RAC1_MP_PAGE_SCRIPT=300:open,400:code:ZZZZ-ZZZ`): the page says the code's failure in the language. (u6c) heroes
net, windowed guest: the host opens its pause menu: the guest shows "Paused by the host" (`RAC1_MP_LANGUAGE=it`: "In
pausa dall'host"); a guest started on the title says "La partita è su Novalis: ci si va, poi si entra..." while it
travels.

### Two windows on one PC (Daino's test, 2026-12-11)

Daino tried two windows on one PC: the pages could not be clicked (the cursor stayed captured by the game), one
controller drove both windows, and it was not clear how to host from the title. Fixed:

- **The mouse**: while the Multiplayer page, the room's pause page or the Vendor page is open, the window lets the cursor
  go (`page_wants_cursor`, as the debug menu does), so the page is clicked; the game sees an idle pad meanwhile.
- **The controllers**: `RAC1_PADS=all | focus | none` per window. Unset: every gamepad as before, but only the focused
  window reads them while a multiplayer lobby or game is on (`session_active`). The keyboard already went only to the
  focused window.
- **Hosting from the title**: the title's page (Select or F4) has Together / Free and **Host**: the game opens to friends
  by itself at the first frame in play (after New Game or a load). Script action `host-on-play`.

How to play two windows on one PC:
1. Window 1: on the title press F4 (or Select), pick Together or Free, press **Host**, then start or load a game.
   (In a game: Start, then Select in the pause menu, or F4: "Open to friends".)
2. Window 2: F4 on the title or in a game, type `127.0.0.1` under "Join address", press Join. Together: a guest on
   another planet travels to the host's by itself first.
3. Click in a window to play in it; its controller follows the focused window.


## 6. In the game's menus (G0-G5, Daino 2026-12-11)

Daino, 2026-12-11: multiplayer belongs to the game's real menus, not to a debug page. Decided:

- **Main menu**: a "Multiplayer" button between Load Game and Options. The column of buttons is centred vertically
  again (it fits at low resolutions too). Both the host and the guest start there.
- **Multiplayer** chooses **Local** (one machine, split screen) or **Online**.
  - Online: Host together / Host free (then the game's own New Game or Load Game, and the game opens to friends at the
    first frame in play), or Join (recent, LAN, a code or an address).
  - Local: the number of players (2-4), the split: side by side (default, landscape screens), top and bottom (portrait
    screens), or a 2x2 grid; then New Game or Load Game.
  - Local, devices: each player picks a device on the fly (controller 1 for player 1, the keyboard for player 2,
    controller 2 for player 3, any mix), and can change it while playing. A DualSense or DualShock 4 shows its player's
    colour on the lightbar (player 1 blue, player 2 red, ...) and the player LEDs where the pad has them.
- **Pause menu**: an entry for the host only: Multiplayer off / open together / open free, for the running game. A guest
  has no entry: it leaves and joins again as now.
- Drawn in the game's own menu look, texts in the five languages; no `--debug-tools` needed. A single player who never
  opens Multiplayer plays the original game byte for byte (RAMHASH check).

Steps: G0 the main menu's numbers (probe), G5 the pages without the debug tools, G1 the button and the centring, G2 the
Online window, G4 the pause entry, G3 the Local window (players, split, devices, lightbars).

### G0: the main menu probe (built)

`RAC1_MENU_PROBE=1` (testing): `title_menu_draw` prints each main menu page once it has settled (30 frames on it):
per slot its animation set, the menu moby's place, the box on the screen (x, y, w x h) and its world bounds, the button's widget, update and
draw code, up / down links, entry text id and action; once, the menu moby class's animations and their frame counts.
Then, once, slot 2's moby is posed at the first and last frame of every animation of its class and its box printed
(`[menu] set 0x.. frames n: f0 box x y w x h  f<n-1> box ...`; the moby put back after). These give the rows' screen
positions (the Updates row 0x13, Exit's 0x14, whether a row below exists) for G1's new row
and the column's centring. Reads only.

### G5: the Multiplayer pages without the debug tools (built)

ImGui's context used to exist only with `--debug-tools` (the debug menu's), so the Multiplayer page, the room's pause
page, the Vendor page and the joined / left banners drew nothing without it. Now, built with the Multiplayer pages
(`RAC1_NET_LOBBY`), `dev_menu_init` always creates the context (`g_overlay`); the debug menu, its stats and the profiler
overlay stay behind `--debug-tools` (`g_menu`). An ImGui frame is drawn only while a page is open, the room's pause or
Vendor page is up, or a session is on (its banners); otherwise nothing changes. The lobby is pumped by
`dev_menu_poll` without the debug menu too.

### G4: the pause menu's Multiplayer entry (built)

`src/game/enhance/mp_menu.{h,cpp}`. The pause menu's Options list gets **Multiplayer** after Advanced (the main menu's
Options does not: G1 is its button). It opens a page of ours, a copy of the Options page (title, help label, picture,
list) in EE block MPM (0xde000..0xdf000, unused low memory below the level mods' 0xdf000), texts 0x7900.. in five
languages:

- alone or hosting: **Off** / **Open: together** / **Open: free**, the current one selected. Cross gives the choice to the
  multiplayer code and goes back to Options. Off closes the game to friends (they go on alone); together / free open it
  (from the other mode: closed, then opened again in this one at the next frame).
- a guest: **Leave** alone; only the host opens or closes the game.

The list follows the state while shown (`mp_menu_list_frame`, at `menu_button_update`'s start); the choice is
`mp_menu_choice` (action 3, as the restart popup's). The multiplayer code gives `MpMenuHooks` (state, choose) from
`mp_page.cpp`; the choice is applied at the next game frame (`menu_choice_apply` in `page_pad`). Without the multiplayer
code, or with the enhancements off, nothing is added. The log says `[mp] pause menu: the Multiplayer page built` and
`[mp] pause menu: Multiplayer <choice> chosen`.

### G2: the main menu's Multiplayer pages (built; since G7 reached after the slot, not from a button)

`mp_menu_main_install` (from `graphics_main_menu_install`) builds, from the boot module's copy of the Options page, the
pages: **Multiplayer** (Online; Local once G3 is built) > **Online** (Host: together / Host: free / Join). Host goes
back to the main menu and the game opens to friends at its first frame in play, after New Game or Load Game (as the
title page's Host). Join opens the Multiplayer page on the title (recent, LAN, code, address: typed text needs it).
The Local pages (2 / 3 / 4 players, then Side by side / Top and bottom / Grid) are built too, shown once the
multiplayer code gives `local_setup` (G3). EE block MPM is now 0xdb000..0xdf000 (five pages, their lists, 32 texts;
0xda000..0xdf000 since the Online page's Independent entry, multiplayer-modes.md 16.1).

### Testing the player's window: RAC1_TESTING=1

Without `--debug-tools` every testing variable is dropped at start-up, so a player's window could not be driven by the
PC's runs. `RAC1_TESTING=1` keeps them (input scripts, shots, frame counts, `RAC1_MP_PAGE_SCRIPT`) without creating
the debug menu (docs/env-vars.md).

### G1: the main menu's Multiplayer button and the centred column (built, removed by G7)

The probe (206be42, 1280x720 and 800x600 alike: the boxes are in the menu's 640 x 448 space) gave the root page:
slots 2 New Game, 3 Load Game, 4 Options, 5 Updates, 7 Exit on the 7-frame sets 0x10..0x14, held at their first frame,
rows 49.5 apart from y 144 (x 155, 203 x 35); slot 1 off the screen (set 0x01, the empty widget, also on the Options
page); slots 0, 6, 8..13 the header and decorations. A page entered from the root plays its own sets from their first
frame (the root's rows) to their last (its places); the root comes back by playing them back.

- **The button**: slot 1 gets a copy of Options' button (`mp_menu.cpp` BUTTON, entry action 3 to the Multiplayer page,
  text "Multiplayer" in five languages) on Load Game's set 0x11; up / down go Load Game, Multiplayer, Options. Leaving
  the root forward, the page entered gets set 0x11 in slot 1 when it held it off the screen (0x01), so the button's box
  leaves with the others (`mp_menu_page_leave`), as Exit's slot 7 does.
- **Coming back**: back to the root from any page, the button's moby is set to set 0x11's last frame and played back
  (`mp_menu_page_back`, as Updates and Exit in `graphics_menu_back`). Without it, coming back from Load Game left the
  row empty (PC run on ae69aac: slot 1 held at 0x11's off-screen pose, box -153,124), because a page below the root's
  own children gives slot 1 its own set.
- **Choices that end on the root** (Host, Join, Local): their entries open the root page forward, which plays the
  root's sets to their last frame, every row off the screen (PC run g1d on ae69aac: rows gone, the page still taking
  input). `mp_menu_page_forward` plays the root's sets back to their first frame instead, as a return does.
- **The column**: each button's moby is raised (`mp_menu_title_frame`, before the mobys' update) so the six rows sit
  49.5 apart in a column centred on the 448 high screen (from y 83 with six rows; computed from the rows present). The
  lift is whole on the root page and nothing on the others, in between over a page change's 12 frames, so the boxes still
  travel to the other pages' places without a jump. World height per screen unit: 0.70 / 49.5 (the rows' bounds).
- Built only with the multiplayer code; without it the main menu is as before.

### G3: Local from the main menu (built, first part)

Multiplayer > **Local** (now shown): 2 / 3 / 4 players; two players then choose **Side by side** (left and right: each
view drawn at half the window's width and its full height), **Top and bottom** (as the testing split before) or
**Grid**; three or four players are always the 2x2 grid. Back to the main menu: New Game or Load Game, and from the
first frame in play the players are on (`players_local`: players 2..n each from the n-th gamepad present, player 1 the
keyboard and the first gamepad, as `RAC1_MULTIHERO_P<n>=pad`; the split as `RAC1_MULTIHERO_SPLIT`, with
`g_split_layout` choosing the parts: `SplitCompose::take`, the prepare's half-size view). With Vulkan each view is a
frame of its own that is not shown, the window's the composed picture (rac-engine's `vk::begin_view_frame`). Testing: `RAC1_MP_PAGE_SCRIPT=<frame>:local:<players>[:<layout>]`.

### G7: single player or multiplayer, asked once the game is chosen (built; replaces G1's button and G2's way in)

Daino's order (12 December): the main menu has New Game and Load Game, no Multiplayer button, and the pages follow the
slot chosen:

- **New Game** > the game's own slot page (a used slot still asks to overwrite) > Original / Modern > the graphics preset >
  **Players**: Single player / Multiplayer.
- **Load Game** > a save > **Players**.
- **Multiplayer** > Online (Host co-op / free / independent, Join) or Local (2 / 3 / 4 players, the split), as G2 and G3.

How: `save_menus.cpp` asks `game_start_ask` (graphics.cpp) where the original would take the slot (Cross on a free one, the
overwrite answered, Circle for a game without saving, Cross on a save). In the boot module it opens our pages instead, each
page's parent and the last choices' page (the slot page) given then (`mp_menu_start_pages`). The last choice
(`game_start_commit`) opens the slot page again, where `game_start_go` runs what was asked, so the original's own code
makes the save or reads it. New Game's windows are applied at that point, not before: backing out changes nothing. The pause menu's
Save and Load pages, the challenge mode's new game, and a run with the enhancements off are the original's. Without the
multiplayer code, New Game starts after the preset and Load Game at once.

- **Join** brings the player of the save chosen (`title_save`; after New Game a new player) and goes to the host's game from
  the title, as before. The slot chosen for a New Game is then not written.
- **Single player**, Host and Join drop what an earlier choice left: a host to open, local players (`players_local_end`).
- With no memory card, New Game's "Continue anyway?" starts the game without any of these pages (the original's way round
  the slot page). On PC the card is always there.

Runs (headless, on copies of saves): New Game over a used slot in single player; without saving; Triangle back from Players to the slot page;
a save loaded into local split screen, host co-op (the game opens once in play), Join up to the code page; Quit from a
local session, then the save loaded in single player (one hero, one view).

### G3b: a device per player, the pads in the players' colours (built)

- **Choosing**: with Local on, the Multiplayer page (Select) shows **Controllers**: each player's device and an
  **Assign** button; the player's next press (a gamepad button, or a key / mouse button for the keyboard) takes that
  device (10 s, then given up). A device another player had is swapped with it. Player 1 keeps the rest: the keyboard
  and mouse (unless a player took them) and every gamepad no other player has. Works while playing, at any time.
- **The keyboard as a player** (`players.cpp` Source::kKeyboard): `pad_packet` (orig_main) splits the sampled devices
  when `host_input::g_keyboard_reserved`: the keys, mouse buttons and mouse movement make their own packet
  (`g_keyboard_packet`, the player's bindings, the mouse as the right stick) and are left out of player 1's.
- **Lights** (engine `rac::pad_lights`, rac-engine cecc54c): each extra player's gamepad shows the player's colour
  (1 blue, 2 red, 3 green, 4 pink) on a DualSense or DualShock 4 light bar, and the number on a DualSense's player
  LEDs; a pad let go gets its own colour back. Player 1's pad is the rumble's (rumble Output.player = 1 in split screen).
  Needs rac1 built against an engine with pad_lights (`__has_include`): without it, no lights.
  Since multi-hero-n.md 20.6 the colours go with each pad's vibration (the engine's `rumble::set_pads`), when the engine has it.
- Testing: `RAC1_MP_PAGE_SCRIPT=<frame>:device:<player>:<kb|auto|pad<j>|listen>`; the log line
  "[multihero] player n's device: ...".
- **On the engine's chooser** (2026-12-15, rac-engine `rac/pad/choose.h`, docs/pad-choose.md; with an engine that has it):
  each player's gamepad is also the chooser's choice for that player, by GUID and place among pads of the model, not a
  joystick number. So a pad unplugged and plugged back (in any slot) is its player's again, Auto (a player's default) is
  the chooser's (the next free pad, kept while connected), and the choices are saved in `pads.txt` with the Controls
  page's **Controller** row, which is the same choice: on each player's own Controls page (split screen) that row shows
  and changes that player's pad (left / right through G3b, so a keyboard player is swapped as here; Cross = G3b's listen).
  Player 1 keeps every pad nobody has (the chooser's Auto), or the one pad chosen. The keyboard stays G3b's own
  (the chooser only deals gamepads: a keyboard player is its None).

### G4b: the shared pause menu (together over the network)

In together the pause menu is the world's: it runs in the simulation on every machine alike, driven by whoever opened it.
PC run g4 on 0de617a: rows chosen per machine (from each machine's idea of the opener) differed, the same Cross ran
different menu code, and the worlds parted. Now (`shared` hook): the Multiplayer page has the same three rows on every
machine (same targets, selection 0); each machine shows its own role's words in them (host: Off / Open: together /
Open: free; guest: Leave / The host's game is open / Keep playing; texts only, not in the sim hash). A chosen row is
acted on only by the machine whose own pad pressed Cross in the last 30 frames (`page_pad` sees this machine's pad before
the network's records): log "[mp] pause menu (shared): row n, this machine's Cross: acted on". No Controllers row there.

PC run on 7f33fe8: the guest never knew the page as ours. The pages live in EE memory and the guest gets them with the
host's state at its join, but "ours" was this machine's own flag (`g_built`, false where the page was never built), so
the guest neither rebuilt the rows nor logged its Cross, and the host's rebuild was the host's alone: the worlds parted
(pad 1's part at tick 4080). Now a page is ours when EE says so (`page_in_ee`: the page's list and the list's entries
where ours are), and whether the shared rows are there is read from EE too (the first entry's text id), so every machine
makes the same writes at the same frame. Each machine's words for the rows are made at its first lookup.

### G4c: the host's change of mode carries its guests

A host switching Together <-> Free closes its session and opens it again (the modes' sessions differ). PC run on b327de0:
the guests were dropped with "the host closed the session". Now the host first sends every guest kMsgMode (net_play,
reliable), closes 30 frames later and opens again at the next frame; a guest told so ends with the word "The host
switched to ... mode: joining again..." and 3 s after its session ended joins the same game again (its newest recent
game: the address or code it joined by). Logs: host "[mp] the Multiplayer page: the guests told of the change to <mode>
mode"; guest "[net] ... the host opens its game again in <mode> mode", "[mp] the host changed its game's mode: joining
<address> again". A relay code may change when the host opens again: then the guest's join by code fails (shown as
usual) and the new code must be typed.

### G6: the ImGui pages into the game's menus, first part (built)

Daino wants every multiplayer page to look like the game's own. First the two used most:

- **Join** (main menu: Multiplayer > Online > Join) is now a page of the game's: the games found on the local network
  (joinable ones: same protocol, not full; "name  players/max"), then the recent games (code or address, from
  `mp_prefs`), at most five, then **Code or address...**, which opens the old page for typing (a native text entry is
  later work). Choosing a game joins it and shows the old page for the join's progress. The list is made again while
  shown when the games change (the local network is looked at from the page's first showing). Hooks `join_games`,
  `join_pick` (mp_page.cpp); log "[mp] main menu: Join <game> chosen".
- **Controllers** (pause menu: Options > Multiplayer > Controllers, only while players share the screen): "Player n:
  <device>" for players 2..4; Cross makes that player take the next device pressed (G3b's listening; the entry shows
  "Press a button..."), the page stays. Player 1 keeps the rest. Hooks `local_players`, `device`, `device_listen`.
- Layout: lists now hold up to 6 entries (EE block 0xdb000: pages 0..0xe00, button 0xe00, lists 0xe80 + 0x100 each,
  texts 0xa0 each after them); texts with ids I_DYN.. are made at each showing (`g_dyn`).
- PC runs on 3b95163: the list's box holds about 12 letters (centred, clipped at both edges beyond). Every entry is now
  12 letters or fewer in all five languages: Together / Free became Co-op / Free ("Host co-op", "Host free"; the helps
  keep the long words), players' devices "P2: Keyboard" / "P2: Auto" / "P2: Pad 1" / "P2: Press...", LAN games the
  name's first 8 letters and the players, recent addresses without the port (their last 12 letters), "Code / IP".
- A join from the Join page closes the old page once the game plays together (it stays open on a failure).
- Testing the listen: `RAC1_SIM_KB` keys also count as a press for it.
- **Players** (pause menu: Options > Multiplayer > Players, while a game is open): four rows, always the same on every
  machine (the menu may be the world's, G4b): "P1 name" .. "P4 name" in this machine's words, "-" for an empty slot. The
  help shows the game's code to the host ("Code K7QM-2XA. Cross removes that player from the game."). The host's Cross on
  a guest's row removes it (only where the Cross was this machine's in a shared menu); the host's own row and a guest's
  Cross do nothing. Hooks `net_players`, `net_remove`. The pause Multiplayer page: Off / Co-op / Free (host) or Leave
  (guest), then Players, then Controllers (Local); in a shared menu the three role rows and Players.
- Not native yet: the free mode room's pause and Vendor pages. They show while the room plays on (no game pause, so the
  game's menu code cannot draw them: mode 3 would pause the room's world); they stay ImGui pages for now. Typing a code
  or an address also stays on the ImGui page.

## 7. By pad alone

Every multiplayer page works with a gamepad and no mouse (518359f and after):

- **The game's pages** (main menu Multiplayer, Online, Join, Local, Split; pause Multiplayer, Players, Controllers) are
  the game's own menus: D-pad / stick moves, Cross chooses, Triangle backs out, as everywhere in the game's menus.
- **The ImGui pages** (the Multiplayer page for typing a code and the join's progress, the room's pause, the room's
  Vendor): Select opens / closes the Multiplayer page (on the title and in the pause menu); D-pad / left stick moves,
  Cross presses, Circle or Triangle backs out of the page on top (Escape on the keyboard), not while a text field is
  being typed in. Every connected gamepad drives them (ImGui's GLFW backend reads only the first joystick: dev_menu feeds
  the others, their buttons OR'ed).
- Typing a code or an address needs a keyboard. By pad alone, join from the Join page's list: games on the local network
  and the recent games (a game joined once by its code or address is listed there afterwards).

## 8. Design: the room's pages drawn outside the game's pause

The room's pause and Vendor pages (free mode, F5) stay ImGui for now: they show while the room's world plays on, and the
game's menu code only runs in its own pause (game mode 3), which would pause the room's shared world on every machine. To
draw them in the game's style without pausing (not built):

1. **A host-side menu, not the game's menu code.** A small renderer of our own (`src/game/enhance/menu_draw.{h,cpp}`)
   draws the game's menu look from the same assets: the button boxes (the menu's moby class 0x472 sets, posed by us on a
   moby we own, not one of the 14 menu mobys), the game's font (the text renderer the HUD uses, already called outside the
   menus), the title and help label styles. It runs after the game frame, in the 2D pass, from this machine's state only.
2. **Never in the simulation.** Its state (page, selection, list) lives in host memory, not EE memory: the room's world,
   hashed and compared every 60 ticks, never sees it. The pad: this machine's own packet, read before the records go out
   (as `page_pad` does now), with Start / Select / Cross / Triangle taken from the record while the page is open (as the
   room pause strips Start and Select today), so the hero stands still and the room plays on.
3. **The Vendor**: the list from `free_vendor_list` (bolts, weapons, ammo), drawn as the game's Vendor rows (name,
   price, owned / ammo count); a purchase stays a room action (kVendorAction through the room host, F5b) applied at its
   tick on every machine.
4. **The room's pause**: Resume, Multiplayer (the native Multiplayer rows of section 6 drawn by the same renderer:
   Leave, Players), Options (the game's own, only when this machine is alone, out of a room).
5. **Order**: the renderer with a static test page (a probe like RAC1_MENU_PROBE checks its boxes against the real
   menu's), then the room pause, then the Vendor. A switch `RAC1_ROOM_PAGES=imgui` keeps today's pages.

Risks: the moby we pose must not be one the simulation updates (its own record outside the level's list, drawn only by
our pass); the HUD text renderer may hold state the game reads (the census tools, multi-hero.md 15, answer that before
the first build).

## 9. How to play multiplayer (from the game's menus)

Build: rac1 on branch `local/split-screen` with `-DRAC1_NET_LOBBY=ON` and rac-engine `split-views`. No debug tools
needed. Every machine needs the same build. The order of the menus is section 12's.

**Host a game (online or on your network)**
1. Main menu > **Multiplayer** > **Online** > **Host**: **Co-op** (one world, everything shared but health) or **Free** (each
   player on any planet, progress shared), and who may join (**Public** or **Friends only**).
2. **New Game** or **Load Game** (the save you play), then the lobby: who is in, who is ready, the game's code.
3. **Start** once everyone is ready: in co-op all begin together on your level. Friends can still join later.

**Join a friend's game**
1. Main menu > **Multiplayer** > **Online** > **Join**: pick the game from the list, or type its code (the keyboard, or the
   letters on the screen with a controller). You go straight to its lobby: there is no game or save to choose.
2. **Ready**. When the host starts, your game goes to the host's planet by itself.
3. When you leave, or the host ends the game, you are asked whether to keep the progress, and in which of your slots.

**Play on one computer (split screen)**
1. Main menu > **Multiplayer** > **Local** > 2, 3 or 4 players; for 2 players choose **Side by side**, **Top/bottom** or
   **Grid**. Then **New Game** or **Load Game**. The game starts.
2. Devices: player 1 has the keyboard and every controller nobody else has; players 2-4 take the next free controllers.
   To change: pause > **Options** > **Multiplayer** > **Controllers**, Cross on a player, then press any button on that
   player's controller (or a key, for the keyboard). DualSense / DualShock 4 light up in the player's colour (1 blue,
   2 red, 3 green, 4 pink).

**During the game**
- Any player's Start opens the pause menu for everyone in Co-op ("Paused by player N"); that player drives it. If it stays
  open more than 5 seconds, the host's Start takes it over (and closes it): a forgotten pause never locks the host out.
- Player names: RAC1_NET_NAME, else the system's user name, else this computer's name (so two machines differ).
- The host: pause > Options > Multiplayer > **Off** (close to friends), **Co-op** / **Free** (switch mode: friends are
  carried over and join again by themselves), **Players** (Cross on a player removes them).
- A friend: pause > Options > Multiplayer > **Leave**: the progress kept or not, then the main menu.
- If two games part, the host gives its state again by itself: a short stop, and a notice on every screen (multi-hero-n.md 25).
- Select (in the pause menu) opens the Multiplayer page with the details (state, ping, the join's progress); Circle
  closes it.

**Play over the internet (a code through a relay)**

On a local network friends see your game in their list. Over the internet the two computers usually cannot reach each
other directly (routers, NAT), so they meet at a **relay**: a small server anyone can run, `rac-net-server --relay`
(rac-engine `tools/net_server`, UDP port 47110 by default). It gives the host a code (like `K7QM-2XA`) and passes the
game's packets between players who cannot reach each other. Once two players are connected through it, the game tries a
direct path between them (hole punching) and uses the relay only if that fails.
1. Someone runs the relay on a machine the others can reach: a small rented server, or a home PC with UDP 47110
   forwarded on its router. `rac-net-server --relay [--port N]`.
2. Every player sets that relay once: the line `relay <host>:<port>` in `multiplayer.txt` (the game's config folder,
   e.g. `~/.config/rac1-native/multiplayer.txt`; or `RAC1_NET_RELAY=<host>:<port>`). With the default port, `<host>` is
   enough.
3. The host hosts as above: its code (shown in pause > Options > Multiplayer > Players) now works from anywhere. A code
   written `K7QM-2XA@<host>:<port>` carries its relay, so a friend without the setting can still join with it.
4. A friend: Join > **Code / IP**, types the code.
- `RAC1_NET_PUNCH=0`: no direct path tried, everything through the relay (slower, but works behind any router).
- The log says which path each player took: `[net] player NAME: direct|relayed, ping N ms` (the host, at the start of a
  scripted run).

**Testing it on one PC (scripted, headless)**: a relay, a host that writes its code to a file, a guest that joins with it.

    rac-net-server --relay --port 47110 &
    RAC1_NET_RELAY=127.0.0.1:47110 RAC1_NET_CODE_FILE=/tmp/rac1.code RAC1_NET_AUTO=host:7781 ... rac1-native   # host
    RAC1_NET_RELAY=127.0.0.1:47110 RAC1_NET_AUTO=join:code-file:/tmp/rac1.code ... rac1-native                 # guest

`RAC1_NET_AUTO=join:<code>` or `join:<code>@<relay>[:port]` joins a known code. With `RAC1_NET_PUNCH=0` on either side the
pair stays relayed (on one PC punching otherwise finds the direct path at once); real NATs are covered by rac-engine's
tests (`net_punch`: simulated NAT pairs, online.md 9.15; `net_lobby`: punching on and off, 9.24).

## 10. The online list (a RAC Native Network server)

Games open to everyone, kept by a [RAC Native Network](https://github.com/RAC-Native/rac-native-network) server and read with
the engine's `rac::net::Directory` (rac-engine docs/online.md 9.26). A server keeps one list per game, so RAC1 shows RAC1's games
only.

- **The game's menus** (Single player / Multiplayer > Online): a last row says whether a game opened here is for **Friends only**
  (joined with its code, the default) or **Public** (on the list); cross changes it, and the choice is kept. **Join** lists the
  public games after the local network's. Without an online list (a headless run, `RAC1_NET_SERVER` empty) there is no row.
- **The Multiplayer page**: the same choice, the list with each game's mode, level and players and why one cannot be joined
  (another version, full), and in Settings the **Server** field. Empty is the project's server (`rac::net::kDefaultDirectory`);
  a server with its own certificate is written with the `#sha256=...` it prints.
- **Codes**: without a relay of the player's own, the server's is used, so codes work with no setting. A game behind the player's
  own relay is not listed. The host's page shows the short code and copies the **full code** (`code@relay#key`): with the key
  only this host is accepted, whoever runs the relay (online.md 9.27). A listed game always carries its host's key.
- **Who may join**: the handshake requires `sim:<id>`, a hash of the simulation's sources made at each build
  (cmake/sim_id.cmake). Two builds that differ refuse each other with a message, and the list marks such games.
- **When the server is asked**: only while the list is looked at (every few seconds), a game is opened or a code without its
  relay is joined. A game to open waits up to 5 seconds for the server's relay, then opens without it (the local network works).
- Kept in `multiplayer.txt`: `server <address>`, `public 1` or `public 0`. Without a `public` line a game is **Public** (before, the
  line was written only when Public, and a game was Friends only until its host changed it: two players never saw each other's).
- Code: net_lobby.cpp (`network_*`), mp_page.cpp, mp_menu.cpp (`online_entries`).
- Testing on one PC: `rac-net-server --relay --port 47120`, the server with `-tls self-signed -listen 127.0.0.1:8471 -relay
  127.0.0.1:47120`, then `RAC1_NET_SERVER=https://127.0.0.1:8471#sha256=...` and `RAC1_MP_PAGE_SCRIPT` with `public`, `private`,
  `net-look` (logs the list) and `net:<n>` (joins its n-th game, from 0).

## 11. The lobby before the game, and no page outside the game's menus (design, 2026-12-14; 11.6: what was written)

What Daino asked for on 2026-12-14:
- a lobby before the game: the host makes the game, the others come in and are seen, all start together when the host says so;
  joining a game already running stays possible;
- everything typed can be typed with a pad: an on-screen keyboard, only for who is using a controller;
- an empty list of games says why it is empty;
- nothing that looks foreign to the game: the pages drawn with ImGui go, or are drawn with the game's own frames and letters.

### 11.1 The flow

**Host.** New Game or Load Game, the slot, Multiplayer, Online, Host (co-op, free, independent): the session opens now, on the
title, and the **Lobby** page comes up. The save is not loaded yet.

| Lobby page | host | guest |
|---|---|---|
| rows 1 to 4 | the players: name, and whether ready; Cross on a guest removes it | the same, Cross does nothing |
| row 5 | **Start** | **Ready** / **Not ready** |
| help line | the code and "Public" or "Friends only"; when Start cannot go yet, who is not ready | what the host has chosen: mode, planet |
| Triangle | closes the lobby for everyone, asked first when someone is in it | leaves |

- The host is always ready: pressing Start says so. Start goes when every guest is ready; alone, it goes at once.
- A guest is not ready when it comes in. A change of the host's settings makes nobody unready (there is nothing to change in
  the lobby but who may join).
- Six entries fit a page and a name's box holds about 12 letters, so the ready mark is a letter or sign the game's font has.

**Guest.** Online, Join, a game: the same Lobby page, first with "Connecting...", then the players, or why it failed. A game
already running skips the lobby and is joined as today.

**On the list** (local network and online) a game in its lobby shows as not started yet. Its planet comes from the save chosen:
0x15ed84, read today, is the game's only once in play.

### 11.2 Starting together

Found by reading `net_play.cpp`: with guests at the start, the host plays on alone until every guest has asked for the state
(`kHostWait`), and a guest on the title learns the host's level only from the host's answer (`kMsgRetry`). So the loads come one
after the other and the host runs ahead. For a start from the lobby:

1. The host's Start carries the level of its save (a new game: 0). Every machine loads at once: the host its save
   (`game_start_commit`), a guest that level (`boot_skip_to`).
2. **The gate.** Each machine plays what comes first by itself (the arrival scene), up to its first quiet frame, and says it is
   there. The host's game holds at its own first quiet frame until every guest is there.
3. The state goes over as today, and tick 0 is the same for all.
4. A guest that is not there after 60 s, or leaves, no longer holds the others. It comes in later as one who joins a running game.

While the gate is shut the waiting machines say "Waiting for <name>...". Free and independent games have no shared state: each
machine starts its own save at Start, with no gate.

To settle by trying: a new game's opening film and scenes, which each machine would see (and skip) by itself before the gate.

### 11.3 In the engine, for every game

Already there: the player table, each member's ready, `LobbyModel::start` refused until all are ready, the settings, remove, leave,
and joins of a running game. To add, on a branch from `net`:
- **`rac::net::StartGate`**: after the start, each member says "here"; the host opens the gate when all are, or after a time limit;
  who is missing can be asked, for the waiting line. No game's words in it. A test on the simulated network.
- **`LobbyModel`**: who is not ready (`not_ready()`), and the host's own readiness given by `start`.
- **`rac::net::TextPad`**, the on-screen keyboard's model without drawing: the keys of a kind of text (a code, an address, a name),
  the cursor, type, delete, done, the limits. Each game draws it.

RAC1's `open_now` branch of `lobby_frame`, which starts alone at once, stays for "open a running game" only.

### 11.4 The keyboard, and the pages that are ImGui today

The keyboard does not fit the menus' lists. It is drawn by the renderer of section 8 (the game's boxes and letters, this machine's
state only), which the room's pause and Vendor need too. D-pad or stick moves, Cross types, Square deletes, Start ends, Triangle
gives up. A code has its own short set of letters and puts in its dash by itself. Whether the grid shows follows the device used
last: with the keyboard, the same field alone, typed into directly.

| today in the ImGui page | goes to |
|---|---|
| typing a code or an address | Join, "Code / IP": the field above |
| connecting, and why it failed | the Lobby page |
| the online list's state | the Join page's help and first row: "Searching...", "No open games", "No answer from <server>: <why>" |
| copying the full code | the Lobby and Players pages: Square copies it |
| name, server, relay | a new page, Online, Settings |
| the player brought to a join | the slot already chosen before Multiplayer |
| the room's pause and Vendor | section 8 |

The ImGui page then stays only behind `--debug-tools`; F4 and Select no longer open it in a player's game.

**Room in memory.** The menus' block (0xda000..0xdf000) is nearly full: a fixed place for each text. The texts move to a small
set of places used in turn, which frees enough for the new pages.

### 11.5 Order and proof

| step | what | proof (headless, the menus worked by scripted keys) |
|---|---|---|
| L1 | engine: the gate, `not_ready`, the text pad's model | engine tests |
| L2 | the Lobby page; Host and Join come to it; the texts' room | host alone starts; a guest comes, is ready, leaves, comes back; the guest removed; pictures of the pages |
| L3 | the start together | guest and host play from tick 0, 0 desyncs, the host held meanwhile; a guest that never gets there; a late one joins the running game |
| L4 | the list says why it is empty; Settings; copying | server off, server empty, server with games |
| L5 | the renderer and the keyboard | a code, an address and a name typed by pad alone; pictures next to the game's own menus |
| L6 | the room's pause and Vendor; the ImGui page out of the player's game | the free mode's runs again |

L2 to L4 use the game's own pages only and come first.

### 11.6 As written (2026-12-14; proved in the game on 15 December: a loaded save, a new game of 19200 ticks, 0 desyncs)

Where it differs from the design above:
- **No gate in RAC1's start.** The engine's lobby stays a lobby until the host is in play. Start tells the guests (settings byte 6)
  and loads the host's save; on its level the host says which (byte 7) and the guests go there, not ready meanwhile, ready again
  once there. The host's game holds at its first quiet frame until all are ready, 60 s at most, then who is missing is removed
  (it comes in again by itself, as one who joins a running game) and the session starts. So the loads come one after the other,
  but nobody plays ahead. Byte 5 is the level of the save chosen, for the lists and the page. `StartGate` is for games whose
  machines load by themselves.
- **Free and independent:** the host does not wait; each guest's own game starts by itself from the Lobby page.
- **The keyboard is a page of the game's menus after all** (`P_KEYS`): the list's box, its update and drawing replaced
  (`mp_menu_keys_update` / `mp_menu_keys_draw`). With a keyboard, the field alone (`page_char` / `page_key` from the window).
  Section 8's renderer is still needed for the room's pause and Vendor.
- **Settings** (Online's last row): name, server, relay, typed on the same page. Square on the Lobby page copies the full code.
- **The texts' room:** each text's place is as long as its longest language (`TEXT_PLACES`), made by the compiler.
- **Join's list:** one row for a game seen on both lists (a tag in the local answer after the name, and in the directory's extra
  words), the host counted, and a first row that says why there is nothing to join.
  Games there are but none to join (another version, full, started and closed): its help says which (17 December).
- **F4** opens the ImGui page only with the debug tools on (17 December).

Testing: `RAC1_MP_LOBBY_WAIT=<n>` keeps Start away until n players are in. Closing a lobby with guests
in it asks first (17 December): the page stays, its help says so, a second press within 6 s closes it.

## 12. Multiplayer its own entry again (Daino, 2026-12-14; replaces G7's order)

Approved by Daino on 14 December, after his first test of the online menus: who joined was also asked for a new game or a save.

- **Main menu:** New Game and Load Game are single player only, as before multiplayer; Multiplayer is a button of its own (G1's).
- **Online > Host:** the mode (co-op or free) and Public / Friends only, then New Game or Load Game, then the lobby. Independent is not
  offered for now.
- **Online > Join:** the list or a code, then straight to the lobby. Who joins never chooses a game.
- **Local:** players and split, then New Game or Load Game.
- **The start:** a guest goes to the host's level as soon as the host presses Start, sees no scene of its own on the way
  (`g_scene_skip_hook`), and a machine that has to wait shows "Waiting for NAME..." over its last picture.
- **At the end, the guest chooses** whether to keep the progress. Leave, Quit Game or the host going away opens the pause menu's
  Save? page: Save game (the game's own Save page on the guest's own card, then the main menu) or Don't save. Before that page the
  autosave is switched off, as the slot it knows is the host's. A guest's Quit Game leaves the host's game for that guest alone.

## 12. The modes' names (15 December)

Daino, after the first game between two computers: free mode needs another name, and he did not find the independent one. It was
only on the F4 page. The Host page now has three modes: **Co-op**, **Shared** (free mode: one progress, each on any planet) and
**Separate** (independent: each his own game); in Italian Coop, Condivisa, Separata. Then the Public row. The pause menu keeps
Off / Co-op / Shared. In the code and the logs the names stay `free` and `independent`.
