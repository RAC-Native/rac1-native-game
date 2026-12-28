# Online play on the Wii U

The state on 28/12/2026: from the game's own Multiplayer pages a Wii U joins a PC's game (the online list, a code, an address, a waiting room) or
hosts one at home by its address, and both stay in step. With two players it ran at 29 to 43 pictures a second in the tests, loading included.

## What is built in

- **The multiplayer.** The Wii U target compiles src/game/net as the PC's default build does, with the same definitions
  (RAC1_NET_LOBBY), and links the engine's `net` module.
- **Stubs.** What the PC's pages call of a desktop is stubbed in game/wiiu_desktop_stubs.cpp: the ImGui backends, GLFW's clock,
  clipboard and text input, and a child process.
- **The engine on the Wii U** (`__WIIU__`):
  - UDP is IPv4 only: wut has no IPv6, and lobby.cpp opens an IPv4 socket when the dual-stack one is refused.
  - UDP's buffers are the largest the console takes (32 KB), not its 4 KB default. A guest gets the host's state in about 3 s; with
    the default it took 50 s.
  - random_bytes takes BLAKE2b over the timer's jitter, because wut has no system random source.
- **The online list** goes over HTTPS with devkitPro's wiiu-curl and wiiu-mbedtls, linked when they are installed
  (`dkp-pacman -S wiiu-curl wiiu-mbedtls`). The console's own NSSL cannot reach the list's server. The certificates are read from
  cacert.pem, next to the game on the SD card. Without the two libraries the list says it cannot be used; LAN and direct addresses
  still work.

## The pages

- The Multiplayer pages (`src/game/net/mp_page.cpp`, `mp_hd.inc`) are painted by `game/mrp_2d_gx2.cpp` over the finished picture: the PC's
  window code calls `mp::page_present`, here `game/wiiu_gfx.cpp` does. They show the PS2's button names: Cross is B, Circle A, Square Y, Triangle X.
- There is no Local entry (one view is drawn) and the Host page offers no code and no public game (next section).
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

## Shared screens

The friends' shared screens (dev's PR 305) are not shown or sent here. The engine's codec, measured on one core of the console with pictures of the game:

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
  have it: with a 0.9.x PC both need the same voice language.
- 28/12, on the console with a 0.9.2 PC, everything by the pad: joined from the list (Novalis, 1,800 steps), by code (Kerwan, 1,800), through the
  PC's waiting room (Kerwan, 2,400); hosted from the title with a saved game (Kerwan, 1,800); left as guest and as host.
  Every game step matched in all of them, with dev's PRs 318 and 311 and engine v0.1.33 on the console's side alone.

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

## Open

- **Speed with two players.** Half of a core goes into exchanging the two players' data, about 155 times a game step.
- **Split screen, and the TV plus the GamePad.** A first form ran at 5 fps on 21/12; it is kept aside, not in this branch.
- **One controller per player.** The Pro Controller, the Classic Controllers and Bloopair pads: KPAD/WPAD to rac::pad's Chooser.
