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
