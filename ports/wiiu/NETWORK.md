# Online play on the Wii U

The state on 2 January 2027: from the game's own Multiplayer pages a Wii U joins a PC's game (the online list, a code, an address, a waiting room) or
hosts one at home by its address, and both stay in step. In play with a PC the console shows 59 to 60 pictures a second, in a room of three 58
(see Two players).

## What is built in

- **The multiplayer.** The Wii U target compiles src/game/net as the PC's default build does, with the same definitions
  (RAC1_NET_LOBBY), and links the engine's `net` module.
- **Stubs.** What the PC's pages call of a desktop is stubbed in game/wiiu_desktop_stubs.cpp: the ImGui backends, GLFW's clock,
  clipboard and text input, and a child process.
- **The engine on the Wii U** (`__WIIU__`):
  - UDP is IPv4 only: wut has no IPv6, and lobby.cpp opens an IPv4 socket when the dual-stack one is refused.
  - UDP's buffers are the largest the console takes (32 KB), not its 4 KB default. A guest gets the host's state in about 3 s; with
    the default it took 50 s.
  - A PC up to 0.9.2 also sends its own copy of the level's pictures, 15 MB of 17.6: 28 s on the console's Wi-Fi, and the PC gives a newcomer up after
    32. The copy comes from the disc alone, so the console makes the same one from its own before it joins (`game/wiiu_join_pages.cpp`,
    `RAC1_WIIU_JOIN_PAGES`), and only what differs is sent: it is in after 6 to 7 s. RAC1's dev leaves that copy out by itself.
  - random_bytes takes BLAKE2b over the timer's jitter, because wut has no system random source.
- **The online list** goes over HTTPS with devkitPro's wiiu-curl and wiiu-mbedtls, linked when they are installed
  (`dkp-pacman -S wiiu-curl wiiu-mbedtls`). The console's own NSSL cannot reach the list's server. The certificates are read from
  cacert.pem, next to the game on the SD card. Without the two libraries the list says it cannot be used; LAN and direct addresses
  still work.

## The pages

- The Multiplayer pages (`src/game/net/mp_page.cpp`, `mp_hd.inc`) are painted by `game/mrp_2d_gx2.cpp` over the finished picture: the PC's
  window code calls `mp::page_present`, here `game/wiiu_gfx.cpp` does. Their buttons are the pads' own pictures (STATUS.md, The buttons).
- Local starts two players on one TV, side by side or top and bottom (SPLIT.md). The online Host page offers no code and no public game (next section).
- The game's own questions of the title ("New game": overwrite?, Original or Modern) are drawn by the game: the page leaves the screen to them.
- While a level loads the game's thread is busy for up to nine seconds: `mp::lobby_aside` keeps the room's connection alive.

## The chat on the GamePad

- While an online game with a chat is on, the GamePad's screen has a small button in its corner. A touch goes from the game's picture to the chat and back,
  with the debug menu between them where it is shown (`game/wiiu_pad_chat.cpp`). An orange dot says that there are new lines.
- The chat's page: who is there, the lines (a finger scrolls them), what is being written, and a keyboard with letters, numbers and accents.
- Its picture is drawn where something in it changed, on the GamePad's colour buffer, which holds the rest. Measured in a game for two
  on Novalis: the GPU takes 0.23 ms a frame with the chat there, 1.03 with the game's picture and the button; the main thread 0.1 ms while nothing changes,
  0.2 to 0.5 on average while somebody types seven letters a second.
- `RAC1_WIIU_PAD_CHAT=0` turns it off. `RAC1_WIIU_PAD_TAPS` touches it by a script (the head of the file says how), `RAC1_WIIU_SHOT_PAD=1` saves the
  GamePad's picture next to the television's. Without a GamePad, or with the button left alone, R3 opens the chat on the television as on a PC.

## A friend's screen on the GamePad

- When somebody in the game shares their screen (dev's PR 305; the 0.9.2 cannot), the corner button has one more stop: the game, the chat, that player's
  screen, the debug menu where it is shown. The picture takes the whole GamePad, with the player's name for four seconds. A touch goes on to the next
  player who shares, or shows the name again. One screen at a time; the television shows nothing of it.
- It is off until somebody goes there: the screen is asked for only while the GamePad shows it, at the smallest size (320 x 180, 15 a second, 250 kbit/s;
  `RAC1_WIIU_WATCH=low|medium` asks for a larger one, to try). When the player stops sharing, the GamePad goes back to the game.
- The pictures are rebuilt by a thread of low priority (`game/wiiu_threads.cpp`), so what the game has to do comes first.
- Through the relay server the engine sends one size to everybody who watches, whatever they ask for: as many pixels as 480 x 270, 10 a second, 384 kbit/s
  at most.
- Measured in a game for two on Kerwan through the relay (2 January 2027): 60 pictures a second with the friend's screen on the GamePad, and the same
  without it over the same 25 seconds of play. A picture of 416 x 304 took that thread 9 to 14 ms, nine times a second, and none was lost.
- The console never offers its own screen: sending costs too much. The engine's codec, measured on one core of the console with pictures of the game:

| Picture | A second | To watch | To send |
| --- | --- | --- | --- |
| 320 x 176, 250 kbit/s | 15 | 6% of a core | 29% |
| 480 x 272, 600 kbit/s | 15 | 16% | 68% |
| 480 x 272, 900 kbit/s | 30 | 31% | 136%: too much |

## The security rule (docs/online.md 9.32 of the engine)

Without a real random source, a Wii U hosts **only LAN and by-address games**. Internet games, through the online list or a relay's
code, are hosted by a PC. The engine enforces it:
- LobbyModel::host drops the relay on the Wii U, so no relay room is created.
- GameLobby::publish_locked never publishes.

A Wii U may still **join** a PC's game, by address, by code, or from the list.

## Byte order

EE RAM and the scratchpad on the Wii U are host-native 32-bit words (RAC_KNOB_EE_WORDS_BE 1): a PS2 byte at address a sits at a^3.

A join's pages go on the wire in the PS2's order, which is a PC's memory as it is. So the Wii U swaps each page's words going out and
coming in, and hashes a page as a PC does. tools/net_swap_test.cpp checks the logic on a PC:

    g++ -O2 -o /tmp/net_swap_test ports/wiiu/tools/net_swap_test.cpp && /tmp/net_swap_test

Single bytes of the game's memory are read and written with `ee_host_byte` (src/game/net/wire_le.h).

## How it is tested

- **The console's sockets.** Run with `RAC1_WIIU_UDP_PROBE=<port>` (game/wiiu_net_probe.cpp). 15 s after the start, it echoes
  datagrams for 40 s. The PC sends with the one-line Python in that file.
- **A pair.** The Wii U hosts on Novalis and a PC twin joins headless. The twin is a PC build of the same tree and the same engine:
  RAC1_SIM_ID hashes their sources, and a different build is refused by design.
- **The list.** A PC publishes a game and the console joins it from the list.

What they gave:
- 20/12: the Wii U hosts, a PC joins, 840 game steps, 0 desyncs.
- 21/12: the console reads the online list, sees a PC's game and joins it through the relay, 0 desyncs.
- 27/12, after the merge with dev: the console joins a PC's game on Kerwan, 1,200 game steps with both players moving, 0 desyncs. A first
  try had two, both when a voice line started, because the two machines spoke different languages. Engine v0.1.31 puts that right, when both
  have it. A 0.9.x PC must keep its own voice in the language of its texts ("same", the default): 0.9.2 keeps the line of its voice's language in the
  game's memory, and with another one the two machines differ while somebody speaks (found on 28/12: a Japanese or Italian voice with English texts).
  They come back in step by themselves.
- 28/12, on the console with a 0.9.2 PC, everything by the pad: joined from the list (Novalis, 1,800 steps), by code (Kerwan, 1,800), through the
  PC's waiting room (Kerwan, 2,400); hosted from the title with a saved game (Kerwan, 1,800); left as guest and as host.
  Every game step matched in all of them, with dev's PRs 318 and 311 and engine v0.1.33 on the console's side alone.
- 29/12, on the console: a guest's own pause menu opened and closed 20 times on Kerwan, the PC's game stopped for one to two seconds 60 times meanwhile.
  8,400 game steps, every one matched, and a clean end.
- 30/12, on the console with a 0.9.2 PC on Kerwan: joined and hosted, every step matched. A long one with a PC of RAC1's dev, Kerwan and then Kalebo III,
  weapons and all: 42,837 steps, some twelve minutes, every one matched. The first room of three, two PCs and the console on Kerwan: 17,600 steps,
  every one matched on all three, 49 pictures a second.
- 2/1, on the console, after the merge with dev's bc6c867b: joined a 0.9.2 PC's game on Kerwan (4,800 steps) and hosted one for it (4,200, twice). A room
  of three, two PCs with the rules of dev and the console, 18,000 steps on Kerwan, 58 pictures a second. Every step matched in all of them.
- Two causes of a console that went out of step now and then and came back by itself, both the port's own: the room for a character's joints was smaller
  than the largest character, and the camera's touch of a crate was written with its bytes the wrong way round. Both are gone.

## Playing with a PC

The simulation must be the same to the bit. The console's own drawing, its faster forms of the game's steps and its native world leave
the game's memory as the PC's code does (PERFORMANCE.md says how each was compared). Two machines with different builds are refused
unless `cmake/sim_compat.txt` says that they play the same game. This branch has its line there since the tests of 28/12. The id is worked out
from `src/` and the engine's sources, comments too: a change in either takes a new line, after a proof with a PC.

A player's pause menu, map, Vendor and PDA open for that player alone, and the others play on, as on a PC. A PC keeps a second whole
memory for the menu; the Wii U has no room for it and exchanges only the places a menu writes (`src/game/net/room_menu_zones.cpp`).
Behind the menu stays the picture of the moment it was opened. In the emulator every screen left the game's memory as it was on Kerwan,
Gaspar, Kalebo III, Rilgar and Batalia. `RAC1_ROOM_MENU_CHECK=1` makes that comparison. Such a menu waits for its player's hero to be on the level:
opened before, what it writes in the hero's block stayed in the host's hero, one step out of step (found on the console, 28/12).

Whoever joins gets the host's memory, where a level's tables may lie at other addresses. The native world follows them in place, about 13 ms
(`follow` in `src/native/world_adapter_wiiu.inc`), instead of reading the level again.

A guest whose host closes the game, or is not heard for five seconds, goes on alone from where it is; a host keeps its game open when a guest leaves or
is lost. In the emulator, with a 0.9.2 PC on Kerwan (29/12): the console and the PC each leaving as a guest and closing as a host, and the PC's game killed.
Each time the console played on, and its game ended cleanly afterwards.

## Two players: what it costs, and how it was cut

The simulation runs one player at a time: what belongs to a player (some 73 KB of the game's memory) lies where the game looks for
it only while that player's own code runs, and changes hands about a hundred times a step. On 28/12 that was 12 of the 34 ms of a step on Kerwan. Now:

- **What is not looked at stays where it is.** The pose, the cameras, the HUD, the weapons, the pad, the view, the joints and the ammunition's counts
  follow the player only when something reads them (`src/game/ovl/player_parts.h`, `RAC1_MP_PARTS`; `trap` and `tools/bridge/player_parts.txt` find a
  reader that does not ask, `ports/wiiu/tools/parts_check.py` one in the console's own executable). The hero's block is read in its owner's copy.
- **Three cores for the big exchanges** (`rac1_wiiu_in_three`, `RAC1_WIIU_THREE=0`: one). `RAC1_WIIU_ROOM_CUTS` has the smaller ones, a bit each: 1 the
  whole exchanges in three, 2 the objects' copies beside the game, 4 a drawing call made once, 8 the network's fingerprint beside the game, 16 what a
  question marks, 32 the pages looked at one step in four while nothing is on them, and the five of the next line.
- **Around a drawing.** Whatever a drawing changes is put back after it, so that every machine goes on from the same bytes. The objects' records, up to
  330 KB, are copied before it and compared after it in pieces of 8 KB, each taken by the core that is free first (64); the shown player's cameras are lent
  to the drawing, not exchanged twice (128); of the collisions' posed joints only those written over are kept, not all 16 KB (256); the particles' marks
  are left alone (512); of a record only the three lines of eight that a drawing ever writes are copied and compared (1024).
- **The sockets on threads of their own** (`game/wiiu_net_thread.cpp`, `RAC1_WIIU_NET_THREAD=0`: as before). Each datagram read or sent cost the game's
  thread a call of the system's; now 0.1 ms a step where it was 2.5.
- **A room's pace.** Behind the others by more than a step, the console makes up one step every six pictures, not all of them at once
  (`RAC1_WIIU_ROOM_PACE=<behind>:<every>`, 1:6; 0: as before).
- **Every step of a room is drawn, where the drawing does a part of the game's work.** Alone, a step made up beside another is not drawn
  (`RAC1_DRAW_LAST_STEP`), and a room's were not either until 1 January. But a few draw callbacks work for the game: Batalia's banners (class 671) and
  the Snagglebeast's beam on Umbris (class 1106) make their sparks in them, and a ship fight's HUD picks the target the missiles take. A PC draws every
  step, so on Batalia the console's particles parted from a PC's at the first step made up. Now each step of a room is drawn on the five levels of those
  callbacks (Umbris, Batalia, Pokitaru, Gemlik, the fleet: `players_draw_every_step`, `src/game/net/players.cpp`). Elsewhere a drawing leaves nothing in
  the game and costs a third of a step with two Ratchets, under a menu for a picture that nobody sees.
- **The pause menu of a room** writes the GS's memory once, as it opens: 14 ms a picture less. It also sends its textures again every picture, 1 MB
  in 64 uploads, and to read all of it took 4.8 ms of the 6.4 before the game's step could begin. An upload that has been the same thirty times now has
  one part in eight of its bytes read, another each time (`RAC1_WIIU_UPLOADS_STILL`, `game/wiiu_gs_uploads.h`): 1 ms, and 2.3 in all. With the menu or
  the save's choice open the console held everybody at 44 steps a second and showed 32 pictures; with that, 51 and 39; without the world drawn under the
  menu, 58 and 58 (a room with a PC on Kerwan, the save's choice open for 1,700 steps, every one matched).
- **The Blaster's aim.** It looked at every object alive, some 370 on Kerwan, and worked out two angles for each before asking whether it can be aimed at
  and is near enough: 0.6 ms a step with two Blasters in hand, 1.1 with three. Now it asks first, one axis alone before the point to aim at is read
  (`blaster_auto_aim`, `src/game/ovl/blaster.cpp`): 0.14 and 0.3 ms, and what it finds is the same.
- **A change of player between two objects** moves some 36 pieces, 2.3 KB. They go by one flat list, made when the level's addresses are known, the large
  ones a cache line at a time: 1.47 ms a step with three Ratchets on Kerwan before, 1.15 after. On the console 780,000 changes were made both ways and
  compared: the same bytes.
- **Another player's own frame leaves what it has no use for** (2048, `src/game/ovl/player_layers.h`). It took all 73 KB in and out, twice for every other
  player. Now the keys of the animation layers that nobody has taken stay where they are (four or five of six, 5 KB each), and the weapons' part until
  something in the frame asks for it: 2.2 ms a step with two Ratchets before, 1.5 after; 4.1 and 2.8 with three.

What a room's pictures lacked until then (objects, the ground, the sky, now and then everything) had four causes: the camera of the wrong player where the
console joins, a picture made from a step that was never drawn, terrain picked with zones of a step before, and no sky in a picture made again from the
same step, which happens where the console waits for the others for more than a tenth of a second.

Pictures a second on the console, two Ratchets on one machine, the second walking (1,500 frames a level, no PC):

| Level | With the first three cuts | With all of them |
|---|---|---|
| Veldin | 59.8 | 59.7 |
| Novalis | 46.8 | 60.0 |
| Aridia | 51.1 | 59.6 |
| Kerwan | 42.6 | 59.9 |
| Eudora | 59.1 | 60.0 |
| Rilgar | 51.1 | 60.0 |
| Blarg | 55.6 | 60.0 |
| Batalia | 45.5 | 58.7 |
| Gaspar | 50.5 | 59.4 |
| Orxon | 55.8 | 60.0 |
| Pokitaru | 57.0 | 60.0 |
| Hoven | 58.4 | 58.7 |
| Gemlik | 58.0 | 59.6 |
| Oltanis | 59.1 | 59.3 |
| Quartu | 55.0 | 60.0 |
| Kalebo III | 50.2 | 59.3 |
| Flotta | 51.4 | 60.0 |
| Veldin, the second time | 57.5 | 59.4 |

(Umbris is not in the table: the second Ratchet does not enter there in this test.)

With a 0.9.2 PC on Kerwan, from step 1,200 on, no step out of step:

| The console | With the first five cuts | 30 December | 2 January | In play alone, 30 December | 2 January |
|---|---|---|---|---|---|
| joins the PC's game | 42.4 | 56.4 | 57.6 | 57.4 | 59.9 |
| hosts the game | 36.0 | 51.1 | 57.0 | 54.1 | 58.9 |

"In play alone" leaves out the seconds in which a player falls and the place is set up again. (Hosting on 30 December the console's Wi-Fi answered in
15 ms on average and in 102 at worst, on 2 January in 12 and in 55.)

Every cut was compared with the build before it, in the emulator: 420 steps on each level (900 on Hoven), two Ratchets, the whole of the game's memory
after every step, and on Kerwan with ten weapons and more. What differs is only what the level's load left behind and nobody writes.

Twelve thousand frames with ten weapons in both Ratchets' hands (30/12): 60.0 pictures a second on Kerwan, 59.9 on Batalia. All the nineteen levels
were played that way for 4,200 frames each, without a fall.

Three Ratchets on the one console with Blasters in their hands, 12,000 steps on Kerwan (1 and 2 January): 41.5 pictures a second before the last four
entries of the list above, 57.7 with them, and the game's own speed kept. Four: 39 before, 46 with them.

**Falls that are the game's own**, on a PC as here, found in these tests: a glove's bomb that comes back when its player holds something else, a PAL disc's
weapons in the second player's hands, and the first picture of a Shared room. They are in `dev` since PR 343, and in the console's build here. The first two are rules
of the room (`session_fix.h`) and need every machine in it to know them: with a 0.9.2 PC they can still happen.

## Open

- **Core 2 slowed down, once.** On 29/12, a guest's pause menu open and the PC's game stopped, each step took half a second and more from one moment to
  the next, and the console had to be switched off by hand. The threads of core 2, the game's among them, had their core back only every 16.09 ms after
  any wait; the two other cores were as ever. The cause is not known. It has not come back on the console: the same match with the PC stopped 60 times,
  the GamePad switched off and on in play, eleven minutes with the game's thread put to sleep and woken a million times. Since then the wait for the
  others does not sleep, the network's own threads stay off that core, and `game/wiiu_slow.cpp` watches it: should it happen again, the game tries to
  put it right and writes what it saw in `slow.txt`, next to the game on the SD card.
- **A PC that waits.** A step is taken by both machines together, so where the console falls behind the PC slows down with it.
- **Pauses.** Beside that the console waited for the network for 4 to 41 seconds in all of a test of about five minutes; its Wi-Fi is the suspect. To try with
  a LAN adapter.
- **Local on the TV.** The two views run on the console (SPLIT.md). To try: real controllers taken away and given back. The GamePad mirrors both views.
  Showing a separate view on the GamePad remains future work.
