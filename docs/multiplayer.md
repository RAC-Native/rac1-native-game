# Multiplayer: how to play together

A guide for players. It says what each mode is and how to start it from the game's menus. The design and the code
behind it are in the technical documents listed at the end.

> **New in 0.9.0.** Multiplayer is part of the game from 0.9.0 on. Some sections below were written while it was built
> (their dates say so) and may name development branches; the menus are as described.

**Where multiplayer starts.** The main menu has its own **Multiplayer** entry, between Load Game and Options (New Game
and Load Game there are for one player). It opens **Online** or **Local**:
- **Online > Host**: choose the mode, then **New Game** or **Load Game**: the game opens to friends once you play.
- **Online > Join**: pick a game from the list, or type its code; you go straight to the host's lobby and choose no game.
  When you leave, you choose whether to keep the progress in a slot of your own.
- **Local**: 2, 3 or 4 players, then **New Game** or **Load Game**, which starts it.

A game already in play opens to friends from the pause menu too: **Options** > **Multiplayer**.

## The modes

| Mode | In the menus | What is shared | Best for |
|------|--------------|----------------|----------|
| **Co-op** (synced) | Host > Co-op | Everything except health: one world, one planet at a time, the same progress, weapons, ammo and bolts. On one computer one player's pause menu or Vendor is shown to everyone; online each player's pause menu and Vendor are their own and the game goes on. | Split screen, or friends playing the story side by side |
| **Shared** | Host > Shared | The progress only: gold bolts, planets, gadgets, items, skill points and cheats unlocked by one are unlocked for all. Players can visit different planets. Pause menus and the Vendor are private, and the game never stops, even for a player alone on a planet. A cutscene does not stop anyone: players nearby watch it in the world. | Online, each at their own pace |
| **Separate** | Host > Separate | Nothing: each player keeps their own game and progress. Players see each other in the player list (who is on which planet). | Playing "next to" a friend |

Joining a **Shared** game: the host's campaign (its unlocks and progress) replaces yours for that game. Each player
keeps their own health.

## Online settings and recovery

Your aim, movement, lock-on, camera and quick-select choices follow your hero. You can change them
in your own pause menu while playing Co-op or sharing a planet. HD Menus, device bindings, vibration,
adaptive triggers and the volume mix stay on your machine. Use matching game builds on both PCs.

If the game is waiting for another player, press **Ctrl+Shift+F12** or **Start+Select+L1+R1** together
to leave. This also closes a game you host. The shortcut works while the game can still sample input,
including a held network tick.

The session host sets Skip Cutscenes, Buy All, Fades, Quick Select pause and mono/stereo.
Guests see these choices as locked. In Co-op the host can pause the world whenever
a player opens Quick Select. In Shared the world keeps running.

At the start of Co-op or Shared, pick your own destination with Up or Down and press
**Cross** twice to allow overwriting it. **Circle** plays without writing any files.
Each player chooses independently. **Options → Save Game** writes your local hero
to this slot immediately. Completed automatic saves use the same destination.
Every saved slot has a second copy under
`<saves directory>/multiplayer-recovery/saveN.r1s`.

To recover after a crash, open **Load Game**, highlight the corresponding slot and press
**Square** when the recovery hint appears. **Cross** still loads the normal save.
The recovery starts with autosave off. Use **Save Game** to choose a destination.
Recovery covers completed saves only. Joining, leaving and repairing a desync do not create checkpoints.

## Getting a build with multiplayer

Every build of 0.9.0 and later has it (the CMake option `RAC1_NET_LOBBY`, on by default, with the engine's `net` module).

Every player must use **the same build**: a game from another version is shown greyed in the list ("Another
version").

## Playing on one computer (split screen)

1. **Multiplayer** (main menu) > **Local** > 2, 3 or 4 players. With 2 players choose **Side by side**, **Top/bottom** or
   **Grid**; 3 and 4 players always use the grid. Then New Game or Load Game: the game starts.

Split screen works with both renderers, Vulkan and OpenGL.

**Controllers.** Player 1 has the keyboard and mouse and every controller nobody else took; players 2-4 take the next
free controllers. To change: pause > **Options** > **Multiplayer** > **Controllers**, Cross on a player, then press any
button on the controller that player should use (or a key, to give them the keyboard). It works at any time while
playing. A DualSense or DualShock 4 lights up in its player's colour: 1 blue, 2 red, 3 green, 4 pink.

The game chat, the players and their screens beside the game: [multiplayer-screens.md](multiplayer-screens.md).

**Chat** (online). One chat everywhere: the box at the bottom left, drawn over the finished picture at the window's
resolution, in the play, the loads, the menus, the lobby and the movies. It does not depend on Options > Display > HD Menus,
neither this machine's nor the host's. T (the **Chat** row of Options > Controls, Keyboard / Mouse) writes under the box, held it
opens the large window; Select held opens the one for the pad ([controls](multiplayer-hd.md)). Enter sends, Escape drops the line,
and the keyboard does not move Ratchet meanwhile. A message shows for 8 seconds. The messages go through the host's game
(rac-engine `docs/net-game.md` 2b): no server keeps them unless the host asks for it (below), nothing is saved, and who joins
later gets the last 20.

*21 December 2026, one chat instead of three.* There were an HD chat (only with the HD menus on; a guest follows the host's
menus, so it changed on entering a room), the older one in the HUD, and one drawn into the movie's 512 x 416 picture before it
was scaled. The last two are gone. While a load or a movie keeps the game in a blocking loop, `page_held` runs the chat alone.

*18 December 2026, the chat in Co-op.* The chat exists in every online mode from `net_play_start` (T works at once); only local
play (split screen, no session) has none: `net_play_chat_on()` is false without `g.chat` and a live session. Its hint ("T: write
to the others", 8 s) was shown on the first frame, which in Co-op is before the state transfer (seconds of a held game), so the
player never saw it. It now waits until this machine plays with the others (Co-op: phase "playing"; Shared and Separate: free
mode; not while a guest travels to the host's level or waits for a quiet frame) and is armed again when a machine joins while
nobody has written. The log says it: `[mp] chat: on (mode, host|guest)`, `hint shown`, `HD chat: small|large`.

*19 December 2026, the chat in the lobby.* The chat now lives as long as the lobby's session, not as long as the play: it is
made as soon as the lobby has a session (hosting, in the lobby as a guest, connecting) and dropped when that session ends or is
replaced (a guest that joins again after the host changed the mode gets a new session: a new chat, the earlier lines are not
carried over). `net_play_start` adopts it, with its lines (`[mp] chat: the lobby's goes on in the play (n lines)`), and a play
stopping no longer drops it. Until the play starts the lobby does the polling (`lobby_frame` in `net_lobby.cpp`: the lobby's own
update, its events to the chat, the others as `GameLobby::frame` takes them); from the play's start `pump_locked` does, never
both. T opens the box on the lobby page (not on another page of the title, not while a text field of the Multiplayer pages is
typed); the lobby's hint ("press T to write") is shown once a session, when the page is shown with another machine in it. The
box of the play shows there too. Commands: `/help`
works; `/respawn` and `/reload` answer "Not in a game with the others". The log says `[mp] chat: on (lobby, host|guest)`, then,
when the play starts, the play's own `[mp] chat: on (mode, host|guest)`.

**Each player's own menu and settings.** Any player's Start opens the pause menu on every view. Players 2-4 can open
their own **Help**, **Camera**, **Controls** and **Advanced** pages; the other entries belong to player 1 and are shown
dark.
- **Controls**: each player has their own buttons. Opened by player 2, 3 or 4, the page shows and changes that player's
  table, and it is kept for next time.
- **Vibration and adaptive triggers**: each player's own controller vibrates for their own hero, with their own
  settings, kept for next time.
- **Camera and Advanced** (aiming, movement, Quick Select rings): each player's own while you play; only player 1's are
  kept when the game closes, for now. The Advanced rows that change the whole game stay player 1's.

## Playing on a local network (LAN)

**Host**
1. **Multiplayer** (main menu) > **Online** > **Host**, then **Co-op**, **Shared** or **Separate**, then New Game or Load Game.
2. The game starts and is open to friends as soon as you are playing.

**Join**
1. **Multiplayer** (main menu) > **Online** > **Join**.
2. Pick the host's game in the list (games on your network first, then your recent games).
3. If you are on another planet, your game travels to the host's planet and joins by itself. In Co-op your hero
   appears beside the host's.

On one network no code is needed. **Code / IP** on the Join page also takes the host's address (for example
`192.168.1.20`).

## Playing over the internet (a code through a relay)

Over the internet two computers usually cannot reach each other directly (routers, NAT). They meet at a **relay**: a
small server anyone can run. It gives the host a **code** (like `K7QM-2XA`) and passes the game's data between players
who cannot reach each other. Once connected, the game tries a direct path between the players and uses the relay only
when that fails. The project's server (`rac.daino.dev`, the game's default) lists the open games online and relays; the
steps below are for running a relay of your own.

1. **Someone runs the relay** on a machine everyone can reach (a small rented server, or a home PC with UDP port
   47110 forwarded on its router): `rac-net-server --relay` (from rac-engine, `tools/net_server`; `--port N` for
   another port).
2. **Every player sets the relay once**: the line `relay <host>:<port>` in `multiplayer.txt`, in the game's settings
   folder (on Linux `~/.config/rac1-native/multiplayer.txt`). With the default port, `relay <host>` is enough.
3. **The host** hosts as on a LAN. The code is shown in pause > **Options** > **Multiplayer** > **Players**.
4. **A friend**: Join > **Code / IP**, and types the code. A code written as `K7QM-2XA@<host>:<port>` carries its relay,
   so a friend who has not set one can still join with it.

If a router blocks the direct path, playing still works through the relay, with a bit more lag.

## During a game

- **Pause (Co-op on one computer).** Any player's Start pauses the game for everyone ("Paused by player N") and that
  player drives the menu. If it stays open more than 5 seconds, the host's Start can take it over and close it.
- **Pause (Co-op online, Shared / Separate).** Your pause menu and the Vendor (Start or Triangle at it) are yours: the
  others keep playing, and your settings (graphics, sound) change on your computer only. In Co-op and Shared the game
  never stops, even while you are alone: a friend can come in at any moment, with a menu, the map or the Vendor open.
- **Arriving.** You come to a planet at its own starting point with full health, wherever the others are.
- **Sound online.** Each computer hears the world from its own player and camera.
- **The host's options**, pause > **Options** > **Multiplayer**: **Off** closes the game to friends; **Co-op** /
  **Shared** switch the mode (friends are carried over and join again by themselves); **Players** shows the code and the
  players, and Cross on a player removes them.
- **A friend's options**: pause > **Options** > **Multiplayer** > **Leave**: your game goes on alone.
- **Details**: Select in the pause menu opens the Multiplayer page (the connection's state, ping, the join's progress);
  Circle closes it.
- **Player names** come from your system's user name (or the computer's name). The `RAC1_NET_NAME` environment
  variable sets another.

## The chat on the server (20 December 2026)

For testers: the host may keep a copy of the game's chat on the network server (engine `rac/net/chat_archive.h`, the server's
"Chat logs"). Off by default; the host turns it on or off with R1 on the Lobby page (or the box in the Multiplayer window). The
server is the one of the host's settings. Turned on, the host first says the notice (`[chat saved on server] <server>`), which every
machine shows as the game's own line in its language ("This game's chat is saved on the server X."), and the lines from it on go to
the server; earlier lines do not. Turned off, the line `[chat no longer saved on server]` ends it. The chat itself is unchanged.

Offered only with an engine that has `chat_archive.h` (`__has_include`): with engine v0.1.4 the option is not shown and nothing
changes. Testing: `RAC1_CHAT_ARCHIVE=1` (and `RAC1_CHAT_ARCHIVE_SERVER`, `RAC1_CHAT_ARCHIVE_KEY`) at the host;
rac1-scratch/mp-audit/tests/chatarchive.sh against a local rac-native-network run with `-chat-dir`.

## Chat commands (18 December 2026)

A chat line that starts with `/` is a command: it is not sent to the others, and its answer (a line starting with `*`) shows in your
chat pane only. The command's name is not case sensitive. An unknown one answers "Unknown command. Try /help".

| Command | What it does |
|---|---|
| `/help` | Lists the commands (on your machine only). |
| `/respawn` | Puts your hero back in play as after a death, for when you are stuck (a scripted hold, a fall, under the world): at the last checkpoint, or beside another living player where the mode's rule puts a lost hero back; the camera and controls reset, the held and scripted states cleared, the health full. Weapons, ammo, bolts and progress are kept. |
| `/reload` | Loads the current planet again for everyone in your world, keeping all progress, as when one arrives on the planet (scripts, enemies, cameras and players made anew). Co-op: everyone. Shared: the players in your room (each loads, and the room forms again on arrival); players on another planet are not touched. Alone, or Separate: only you. Everybody's pane says who asked ("NAME reloaded the planet"). |
| `/duel` | Asks the other players in your world for a duel (Select + Cross accepts, Select + Circle declines, 10 seconds). After three seconds the players' own weapons hurt the others who accepted: one or two nanotech a hit, with the game's grace time. First to five defeats, five minutes at most. Typed again by a player in it, it ends the duel. Co-op and Shared have one inventory, so the weapons are the same for all. On any planet; made for Daino's Arena (#283). Testing: `RAC1_MULTIHERO_DUEL=<n>` starts one at player 2's frame n, accepted by all; the log's lines start with `[duel]`. |

Both refuse with "Not now: wait for the scene to end" while the world is not in play (a scene, a menu, the Vendor, a load, or your
hero already lost), and with "Not in a game with the others" before the game has started together. Nothing is lost by asking
twice. (Respawn does not help in a scene that never ends: the game has to be in play.)

How they travel: Co-op carries the command in the asking machine's pad record (five spare bits of its flags byte), so every machine
reads it at the same tick; a Shared room carries it as an action numbered with the progress events (the way a Vendor purchase is);
alone it runs at the next frame. Code: `src/game/net/chat_commands.{h,cpp}` (the parser and the registry, plain C++: adding a command is
one entry), `net_play.cpp` (the carrying and what the commands do to the game).

## Two game windows on one PC (for testing)

Each window reads the controllers only while it has the focus, and the keyboard always goes to the focused window. Click
in a window to play in it. In window 2, join with the address `127.0.0.1`.

## Known limits (2026-12-13)

- Not in a release; development builds only (above).
- Up to 4 players.
- Split screen: players 2-4's Camera and Advanced choices are not kept after the game closes yet.
- No public relay yet.

## Technical documents

- [Multiplayer menus](multiplayer-menus.md): the menus' design and every step built (U1-U6, G0-G6), the scripted tests.
- [Multiplayer modes](multiplayer-modes.md): synced, free and independent modes: rules, rooms, shared progress, milestones.
- [Multi-hero](multi-hero.md) and [Multi-hero, N players](multi-hero-n.md): several Ratchets in one world, split screen,
  drop-in.
- [Environment variables](env-vars.md): every `RAC1_NET_*` and `RAC1_MULTIHERO_*` switch.
- rac-engine `docs/online.md` (the network layer, `rac::net`) and `docs/online-ui.md` (the screens shared by every game).
