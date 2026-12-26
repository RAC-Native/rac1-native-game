# rac1-native

> **Current state (0.9.0):** every planet of the game is ported, from Veldin to the final fight with Drek, the credits and
> the end menu, and **the whole game has been played through to the end**. 0.9.0 moves the game onto
> [rac-engine](https://github.com/RAC-Native/rac-engine), the engine shared by the native ports, and brings
> **multiplayer** (Co-op, Shared and Separate, up to four players in split screen, on a local network or online), the HD
> menus with the mouse, Per-Pixel Lighting, Ratchet's fur, skins by Anya-Thoughtmane, and many fixes: see the
> [Changelog](CHANGELOG.md). 0.8.0 brought mods (a `mods/` folder with texture and sound swaps, new levels, and a native
> plugin SDK, with Daino's Arena as the complete example). Expect some bugs and glitches. See [Status](docs/status.md).

**Install it with the [RAC Native Launcher](https://github.com/RAC-Native/rac-native-launcher)**, or from source: the game
uses the git submodule `engine/` (clone with `--recurse-submodules`; for a zip download the setup fetches it). The
platform, the profiler, the job pool, the Vulkan device, the pad, the whole PS2 runtime and the online and split screen
play come from the engine; the game, the renderer and the setup stay here. See [The shared engine](docs/engine.md) and
[Branches](docs/branches.md): the releases are built from `main`, the work goes to `dev` first.

A native PC port of **Ratchet & Clank** (PlayStation 2, 2002), for Linux and Windows, and macOS on
Apple Silicon.

The game's own code is ported to C++, function by function, from the original North American release
(`SCUS-97199`), and each port is proved against the original code. The European PAL release
(`SCES-50916`) is supported too, both its first version and the Platinum re-release (version 2.00): each
goes through a table of where its build put the same code (see
[Setup](docs/setup.md#the-european-pal-disc)). The Japanese release (`SCPS-15037`) can be given as a data
disc beside the game's disc, for the Japanese voices (see [Setup](docs/setup.md)); as the game's disc it is
not supported yet (#64). It is not an emulator: all of the game's
code, the PS2's vector-unit microcode included, runs as native C++ while you play. The game is drawn by
a native renderer (Vulkan or OpenGL; Metal on macOS) from the game's own decisions, which
makes widescreen, high resolutions, full-detail textures and longer draw distances possible without
changing how the game behaves.

> **Mods.** The port supports mods: texture and sound swaps, new levels, and native plugins with their own code
> through the [mod SDK](docs/sdk.md). [Daino's Arena](examples/night-arena/README.md) is a complete example: an arena in
> a lava lake with challenge waves, grind rails and trips into other planets' worlds; its Blender scripts, its plugin and its README
> show how a mod is made. It comes with the game: the setup installs it, and you turn it on in Options > Mods. **Heads-up:** version 1.0 will make the game fully native
> ([#145](https://github.com/RAC-Native/rac1-native-game/issues/145)) and the SDK will change with it: mods made before
> 1.0 will very likely break and need updating. See [Mods](docs/mods.md).

<!-- Screenshot: to be added. -->

## How it works

1. **Setup, from your disc.** `./setup.sh` (`setup.cmd` on Windows) reads your own ISO. It extracts
   the assets (levels, textures, models, sounds) and, with the generators in `tools/codegen/`,
   translates the drawing code that is still generated into C++, instruction by instruction: 22 files
   from 7 units, the 20 MIPS functions of the skinning, the drop shadows and the world's culling and
   lighting, and the 10 vector-unit (VU) microprograms. Nothing from the disc is in this repository;
   the generated code stays in `assets/generated/`.
2. **The rest is ported by hand.** The engine's systems, the hero, the cameras, the menus, the levels'
   own code (the mobys' updates) and the code around the generated parts are C++ written in this
   repository, function by function. Each function carries the address of the original it replaces
   (`// orig: 0x...`). The hand-written headers declare the generated functions too, so both halves
   call each other directly.
3. **Built together, run natively.** CMake compiles the hand-written and the generated code into one
   program. While you play nothing is emulated or interpreted: the disc's files, which the setup
   extracts from your image, are only read for data (a level, streamed music and voices), and the PS2's hardware (DMA, GS, sound processor, memory card,
   pads) is replaced by host code in `runtime/`.
4. **A renderer of its own.** The game is not drawn by emulating the PS2's graphics chip. The game's
   code still produces its draw commands, and the renderer (Vulkan or OpenGL; Metal on macOS) interprets
   them natively: its objects, world, effects, water and lava, and the 2D (HUD, menus, text), with the
   game's own lighting and effects. A replica of the PS2's graphics chip is kept only as the faithful
   reference (see [Rendering](docs/rendering.md#what-the-mrp-is-and-what-it-is-not)). That is what makes widescreen, a wider HUD, high resolutions
   and the optional modern lighting possible, while the game's own logic stays unchanged.
5. **Proved against the original.** The oracle runs the original code in an R5900 interpreter beside
   each port and compares the results bit for bit; the reference images and per-frame RAM hashes
   catch any change in behaviour.

The details are in [Architecture](docs/architecture.md) (the generated code, the region layer for
the PAL disc), [Rendering](docs/rendering.md), [The oracle](docs/oracle.md) and the
[Port inventory](docs/port-inventory.md), with every function listed in the
[Port catalog](docs/catalog/README.md).

## Status

**Every planet of the game is ported (0.3.0), and almost all of its code (0.4.0).** Every level's
code is ported and proved against the original code, and **the whole game has been played through
to the end** on 0.4.0, from Veldin to the final fight with Drek, the credits and the end menu, with
the start of a New Game+ checked too. Veldin to Orxon have been played through many times; the
planets after Orxon have had one full playthrough so far (on Linux), so more playtesting by players
is welcome. 0.5.0 added the launcher, the Vulkan renderer (experimental then), the widescreen HUD, a
reworked modern lighting and 5.1 / 7.1 sound. 0.6.0 had the native renderer draw the whole game,
the GS replica no longer running beside it, and the setup extract the whole disc, which the game reads
instead of the image. 0.7.0 added the European Platinum disc as
the game's disc, data discs (the Japanese voices, the corrected texts), the later build's fixes as
options, Cut Content, reorganised Options, Water Reflections, grass, more of Anya-Thoughtmane's
lighting, a direct mouse and an experimental controller vibration, macOS on Apple Silicon (a contributor's Metal
renderer), a faster frame, and the fixes for the bugs reported on 0.6.0. 0.8.0 (see the
[Changelog](CHANGELOG.md)) adds mods (texture and sound swaps, level mods, a native plugin SDK and the open engine
behind it, Daino's Arena as the example), Vulkan as the default renderer, Anya-Thoughtmane's lighting batch 4, a
shorter frame, Quick Select Rings, movie subtitles, and the fixes for the bugs reported on 0.7.0. Of the
code the game runs, one function is left to port (see the [Port inventory](docs/port-inventory.md)).
The port as a whole still needs polishing. See [Status](docs/status.md) (which also maps the names
the code uses for the levels to the names in the game), the [Roadmap](docs/roadmap.md) and the
[History](docs/history.md).

### Tested on

The port is developed and tested mainly on one machine:

- **CPU:** AMD Ryzen AI 9 HX 470 (12 cores, 24 threads)
- **GPU:** the integrated AMD Radeon 890M
- **Memory:** 64 GB
- **System:** Ubuntu 26.04 LTS, Linux 7.0, Mesa 26.0 (radeonsi for OpenGL 4.6, RADV for Vulkan)

Windows is supported too: players have played through the game on it, and it is tested on a laptop (see [Windows](#windows)).

Other hardware, drivers and distributions should work, but they have not been tried yet. Reports
are welcome.

### Windows

The game builds and runs on Windows from the same sources, and players have played through it there;
the launcher installs and updates it with a double-click. Linux remains the main development platform,
so a bug that only Windows shows is still possible: reports are welcome. See
[Setup](docs/setup.md#on-windows) and [Platforms](docs/platforms.md).

### Modern lighting is optional

The modern lighting and the other graphics additions (sun shadows, per-pixel lights, ambient
occlusion, sun rays, emissive surfaces, surface materials, water reflections, grass, ambient
particles) are **optional**: Options > Graphics > Graphics is Original by default, and on Original
the picture is the original's, unchanged. Every level runs with them; most have been lit by hand,
level by level, in Anya-Thoughtmane's lighting batches, and a few still need a playtest. The sun is
the light the game itself lights Ratchet with in his current zone, turned by the level's own file
where needed. See [Lighting](docs/lighting.md), which lists how well it works on each level.

## Why C++ and OpenGL

This is a **port**: the game's own code, carried over to the PC and proved to behave the same. It is
not a recreation that copies how the game looks and feels. Remakes are a valid way to bring the game
to the PC, and some are very good, but they are a different thing. The choice of language and renderer
follows from that.

- **C++, because the original is C and C++.** The game was written in C and C++ and compiled for the
  PS2's processor. Porting it function by function means keeping its integer sizes, its
  wrap-around arithmetic, its structure layouts, and its data where the game expects it in memory.
  C++ does that directly, with nothing in between. It also gives control over the processor's
  floating point: the PS2 rounds toward zero, the PC normally to nearest, and differences that
  small hang the game ([Decisions](docs/decisions.md)). And it lets each port be compared with the
  original, side by side: the same inputs, the same memory, the same results.
- **OpenGL, because it is enough, and runs everywhere.** The renderer draws what the game's own code
  decides to draw. The costly work is in that code, not in talking to the graphics card, and the
  static world already sits on the GPU. OpenGL 4.6 covers what the renderer needs, compute shaders
  included, and it runs on every desktop GPU and Linux driver in use. The renderer is kept apart
  from the game code, so another graphics API can be added beside it: a
  [Vulkan](docs/vulkan.md) backend now is, the default (Options > Display > Renderer),
  drawing the same picture; OpenGL takes over when Vulkan cannot start.
- **Other platforms and graphics APIs.** A [Metal](docs/metal.md) renderer runs the game on macOS
  (Apple Silicon), a contributor's port; Direct3D may come in the future.
  The code is portable C++, but other devices need more than a renderer:
  - **Graphics API.** Phones and handhelds speak OpenGL ES or their own APIs, not desktop OpenGL 4.6.
  - **Processor.** The game's memory is little-endian, like the PS2 and the PC.
  - **Memory and speed.** The device must have enough of both.

  Each port to another device is its own project. A port to ARM64 (Android) is in progress on the
  `port/android` branch, not on `main` yet (#78).
- **Every choice is written down.** The big decisions, and the ones we reversed, are explained in
  [Decisions](docs/decisions.md) and [History](docs/history.md).

## Legal

- This repository contains **no game assets and none of the game's code**: no executable, no
  levels, textures, models, sounds or movies.
- To play, you need **your own copy** of the game, as an ISO image you made yourself: the North
  American PS2 disc `SCUS-97199`, or the European PAL disc `SCES-50916` (version 1.00 or the Platinum's
  2.00). Any of them alone is enough.
  The setup extracts and converts everything from it on your machine, including the part of the port
  that is a mechanical translation of the game's own code.
- One kind of file about the game is committed: the region tables, `data/regions/SCES-50916.txt` (and
  `SCES-50916-2.00.txt` for the Platinum). Each lists where a PAL build put the code and data of the North American build the port is written
  against. The rule (Daino's decision): addresses, and the shifts between two builds' addresses, may
  be committed like `orig:` annotations (the region table); never bytes of code, data or text. The
  table holds addresses, shifts and the PAL executable's checksum, nothing else.
- *Ratchet & Clank* is a trademark of Sony Interactive Entertainment. This project is not affiliated
  with, authorised or endorsed by Sony Interactive Entertainment or Insomniac Games.

## Quick start

You need Linux or [Windows](#windows) (x86-64), a GPU with OpenGL 4.6, and your ISO of the game
(the North American or the European PAL disc, 1.00 or the Platinum's 2.00). On the Steam Deck (SteamOS), Bazzite and other
immutable Linux systems the game is built in a distrobox container, which the launcher sets up: see
[Setup](docs/setup.md#steam-deck-bazzite-and-other-immutable-systems). The Vulkan renderer (the default) needs a
Vulkan 1.3 driver, and `glslc` when the game is built (the setup requires it): see
[Vulkan](docs/vulkan.md). On macOS (13 or later, Apple Silicon) the game is built from the source and
draws with Metal; there is no launcher for it: see [Metal](docs/metal.md).

**The easiest way, on Windows and Linux, is the launcher**: download `rac1-launcher.exe` (Windows) or
`rac1-launcher-linux-x64` (Linux, x86-64) from the
[latest release](https://github.com/RAC-Native/rac1-native-game/releases/latest), open it, click
**Install** and choose your disc image. It downloads the game, builds it from your disc, keeps it up
to date and manages your saves: see [The launcher](docs/launcher.md). (The launcher is attached to
the releases from 0.5.0 on.)

By hand, on Linux:

```bash
git clone https://github.com/RAC-Native/rac1-native-game.git
cd rac1-native-game
./setup.sh --iso /path/to/your/ratchet.iso
```

The setup checks your system (and tells you what to install), checks your disc, generates part of the
game's code from it, builds the game and generates the game's data. Run it again after a `git pull`: it redoes only what changed. Then play from the repository's root:

```bash
./build/rac1-native
```

The full guide, with requirements and troubleshooting: [Setup](docs/setup.md). On Windows without
the launcher, run `setup.cmd` from the repository's folder, then play with `play.cmd`: see
[Setup](docs/setup.md#on-windows).

When the main menu opens on the title screen, the game checks in the background whether a newer version is out, and
says so there (it downloads nothing; this is new and still a work in progress). That is one anonymous request to GitHub's
API, no telemetry; Main menu > Updates > Update Check turns it off. See [The update check](docs/settings.md#the-update-check).

## If the game crashes

A window says so and gives the path of a report: a text file in the `crash-reports` folder beside your saves. Attach it to an
[issue](https://github.com/RAC-Native/rac1-native-game/issues) and say what you were doing. It holds the versions, your graphics
card and driver, the level and where in the code the game stopped; your user name is taken out, and nothing is ever sent.

## Documentation

For players:

- [Setup](docs/setup.md): requirements, step by step, troubleshooting.
- [The launcher](docs/launcher.md): the one-file installer, updater and save manager, for Windows and Linux.
- [Settings](docs/settings.md): the Display, Graphics, Language, Controls and Advanced pages, New Game's Original / Modern
  choice and graphics preset, the update check, where settings are kept, the debug tools.
- [Input](docs/input.md): controllers, keyboard and mouse, rebinding.
- [Multiplayer](docs/multiplayer.md): playing together (development builds only for now): split screen, LAN, over the
  internet with a code; the Co-op, Free and Independent modes.
- [Mods](docs/mods.md): making a texture mod and a sound swap step by step, the limits, the log's lines, sharing a mod, the reference.
- [Custom levels: code](docs/custom-levels.md): a mod's own code (a native plugin): its callbacks and services, building, testing.
- [The mod SDK: reference](docs/sdk.md): every struct, service and callback of the mods' C interface, the level's own objects, sounds and triggers, versions, limits.
- [Movie subtitles](docs/movie-subtitles.md): subtitles over the movies, made by the setup from your disc (optional) or from a subtitles pack; editing them.
- [Saves](docs/saves.md): where your saves are. Saving and loading work, but the save files may still change: they have not been checked by hand yet.
- [Platforms](docs/platforms.md): Windows, macOS (Metal), ARM64 and Android in progress.
- [Advanced options](docs/advanced.md): the optional gameplay changes, including Ratchet & Clank 3
  movement, modern aiming, vibration, Skip Cutscenes, the later build's fixes and Cut Content.
- [Enhancements](docs/enhancements.md): the optional improvements, those available now and those
  planned after the faithful port.
- [Status](docs/status.md) (with the table of level names), [Roadmap](docs/roadmap.md) and
  [History](docs/history.md): how the project got here, in plain words.

For contributors, and for reverse-engineering and decompilation people:

- [Overview](docs/overview.md): the approach; port, emulation and decompilation; what "faithful"
  means; how a port is proved.
- [The oracle](docs/oracle.md): the proof of the ports against the original code; building and
  running it, adding a batch. Every change to ported game code ships with a batch.
- [Decisions](docs/decisions.md): the project's architectural decisions.
- [Architecture](docs/architecture.md): the source tree, the layers, the `// orig:` annotations, the
  per-level overlays.
- [The shared engine](docs/engine.md): `dev` on rac-engine: the modules and PS2 groups taken, what stays here,
  getting and updating `engine/`, how a change moves between the two.
- [Port inventory](docs/port-inventory.md): what is ported, what is left, what the game never runs.
- [The emulated memory](docs/emulated-memory.md): which of the game's state is native data now, what still
  lives in the original's emulated memory, and the stage of the 1.0 track that moves it.
- [Port catalog](docs/catalog/README.md): every function and moby class of the game, one by one, with its
  port and its oracle batches, and the host code that stands in for the PS2's hardware and libraries.
- [Game logic](docs/game-logic.md): the main loop, levels, mobys, the hero, the camera, cutscenes.
- [The open engine](docs/open-engine.md): work in progress towards custom levels on the game's own engine (sessions): their
  memory, the session heap, a level's engine and own data, the asset pool.
- [Rendering](docs/rendering.md): how a frame is drawn by the native renderer (the MRP).
- [Vulkan](docs/vulkan.md): the Vulkan backend of the same renderer, the default.
- [Metal](docs/metal.md): macOS's renderer, the Vulkan backend's code on a Metal layer.
- [Performance](docs/performance.md): where a frame's CPU time goes, the threads beside the game's, the switches to compare,
  how to measure and how a speed-up is proved to leave the game as it was.
- [Lighting](docs/lighting.md): the original lighting and the optional modern lighting.
- [Materials](docs/materials.md): the modern lighting's surface materials (Surface Detail) and how to tag them.
- [Ambient particles](docs/particles.md): the optional dust, embers, rain and snow of our own.
- [Audio](docs/audio.md): the 989snd sound driver, streams, movies.
- [File formats](docs/formats/README.md): the game's formats and their decoders.
- [Multiplayer menus](docs/multiplayer-menus.md), [Multiplayer modes](docs/multiplayer-modes.md), [Multi-hero](docs/multi-hero.md)
  and [Multi-hero, N players](docs/multi-hero-n.md): the design and the log of the multiplayer work (rac-engine's `rac::net`).
- [Environment variables](docs/env-vars.md): every `RAC1_*` variable, for players, debugging and
  automated tests.

## How we use AI

RAC Native is a fan project led by people and built with heavy use of AI coding tools, mainly Claude. AI writes much of the code. We decide what to build, set the direction and playtest the games. The code is public, so you can judge it for yourself.

## Licence

The project's own code is under the [MIT licence](LICENSE) (RAC-Native contributors, see [CREDITS.md](CREDITS.md)). The third-party components it uses are
listed, with their licences, in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Daino's Arena's music,
"Awaiting Challenge" by Anya-Thoughtmane and "Arena Fight" by Daino Selvatico (`examples/night-arena/music/`), is under
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/), not MIT.

## Acknowledgements

This project stands on OpenGOAL, Wrench, PCSX2, Ghidra and its Emotion Engine plugin, and the
libraries it uses. See [Acknowledgements](docs/acknowledgements.md).
