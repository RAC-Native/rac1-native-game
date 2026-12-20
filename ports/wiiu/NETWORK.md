# Online play on the Wii U

The state on 20/12/2026, on port/wiiu (engine v0.1.5).

## What is built in

- **The multiplayer and the debug tools.** The Wii U target compiles them as the PC's default build does (RAC1_NET_LOBBY, RAC1_DEVTOOLS):
  - src/game/net and src/_devtools are compiled, with the same definitions the PC's rac1-native target gives them.
  - The engine module `net` is linked.
- **Stubs.** What the PC's pages call of a desktop is stubbed in game/wiiu_desktop_stubs.cpp: the ImGui backends, GLFW's clock, clipboard and text input, and a child process.
- **The engine on the Wii U** (`__WIIU__`):
  - UDP is IPv4 only. wut has no IPv6, and lobby.cpp opens an IPv4 socket when the dual-stack one is refused.
  - random_bytes takes BLAKE2b over the timer's jitter, because wut has no system random source.
  - libdl is not linked.

## The security rule (docs/online.md 9.32 of the engine)

Without a real random source, a Wii U hosts **only LAN and by-address games**. Internet games, through the online list or a relay's code, are hosted by a PC.

The engine enforces it (v0.1.5):
- LobbyModel::host drops the relay on the Wii U, so no relay room is created.
- GameLobby::publish_locked never publishes.

A Wii U may still **join** a PC's game, by address, by code, or from the list.

## Byte order

EE RAM and the scratchpad on the Wii U are host-native 32-bit words (RAC_KNOB_EE_WORDS_BE 1): a PS2 byte at address a sits at a^3.

A join's pages go on the wire in the PS2's order, which is a PC's memory as it is. So the Wii U swaps each page's words going out and coming in.

The page hash reads the doubleword's halves as a PC does: `w = (w << 32) | (w >> 32)` after the native load. v0.1.5's bswap64 is wrong here.

That is engine branch fix/wiiu-ee-pages. It gets the v0.1.6 tag after a real Wii U-to-PC join test. tools/net_swap_test.cpp checks the logic on a PC:

    g++ -O2 -o /tmp/net_swap_test ports/wiiu/tools/net_swap_test.cpp && /tmp/net_swap_test

## How it is tested

- **The console's sockets.** Run with `RAC1_WIIU_UDP_PROBE=<port>` (game/wiiu_net_probe.cpp). 15 s after the start, it echoes datagrams for 40 s. The PC sends with the one-line Python in that file. Checked on 20/12: the echo works.
- **A pair.** Run `tools/net_pair.sh <tag> [Wii U settings]`. The Wii U hosts through bench.sh on Novalis, and a PC twin joins headless.
  - The twin must be built from the same game and engine sources. RAC1_SIM_ID hashes them, and a different build is refused by design.
  - The twin's build is /mnt/ProgettiNas/rac1-scratch/wiiu-dev-pc, with RAC_ENGINE_DIR set to the same engine checkout.

## Open

- **The lobby (Wii U host, PC guest).** The Wii U hosts, but the PC receives no packets, although two PC twins connect fine. Next: a packet trace in udp.cpp, kept local in rac1-scratch/wiiu-engine/udp-trace.patch.
- **The Directory over nlibcurl.** https.cpp has no Wii U path. It is for joining only.
- **Split screen, and the TV plus the GamePad.**
- **One controller per player.** The Pro Controller, the Classic Controller (Wii U and Wii, on a Wiimote) and Bloopair pads: KPAD/WPAD to rac::pad's Chooser.
