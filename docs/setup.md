# Setup

From a fresh clone and your own disc image to the game running.

> **The easy way, on Windows and Linux (x86-64), is the launcher**: one file from the latest release
> that downloads the game and does every step below by itself, in a window. See
> [The launcher](launcher.md). This page is the same by hand.

This repository contains none of the game's code or data. Everything the game needs is extracted
and generated from your own disc, on your machine: the game's data, and also part of the port's
source code, the files that are a mechanical translation of the game's own code (see
[Architecture](architecture.md#the-generated-code)).

## What you need

### Your game disc, as an ISO image

- **Ratchet & Clank**, North American release (NTSC-U), serial **`SCUS-97199`**, or the European
  release (PAL), serial **`SCES-50916`**: version 1.00, or version 2.00 (the "Platinum" re-release).
  Any of these discs alone is enough. PAL support is new and still being tested, the Platinum's most:
  see [The European PAL disc](#the-european-pal-disc).
- An unmodified ISO image of the disc. A good dump is 4,214,095,872 bytes for the North American
  disc, 4,213,997,568 bytes for the PAL disc 1.00 and 4,214,784,000 for the Platinum; a smaller image is
  accepted with a warning (it is checked fully later).
- The Japanese release, `SCPS-15037`, is not supported as the game's disc. It can be added beside it as a
  data disc, for its Japanese voices and the corrected texts: see [Data discs](#data-discs).

### A Linux system with

(Windows: see [On Windows](#on-windows) below.)

- **CMake** 3.20 or newer and a **C++20 compiler** (GCC 11 or newer, or Clang 13 or newer);
- **pkg-config**;
- **OpenGL**, **X11** and **Wayland** development files. The window library, GLFW, is built from
  source for both X11 and Wayland (it picks the one your desktop uses when the game starts), so it
  needs both: X11 with Xrandr, Xinerama, Xcursor, XInput and Xext, and Wayland with xkbcommon;
- **Python 3.8** or newer (the setup tool, the code generators and the overlay matcher are written
  in Python; no extra modules);
- optionally **FFmpeg** development files (`libavcodec`, `libavutil`), to play the game's movies.
  Without them the game runs and skips the movies;
- **glslc** (shaderc), to build the [Vulkan renderer](vulkan.md)'s shaders (`glslangValidator` works
  too: the `glslang-tools` package on Debian / Ubuntu releases without a `glslc` package);
- an internet connection for the first build (CMake downloads GLFW, GLM, Dear ImGui, TinyGLTF,
  miniaudio, Vulkan-Headers and volk);
- about 7.5 GB of free disk in the game's folder for a first setup, besides the disc image: the disc's
  files 4 GB (the game reads them instead of the image), the build up to 2 GB, the game's data 0.7 GB
  (the moby models and the world), the generated code 50 MB, and 0.5 GB of room; on Windows the
  build's tools (`.toolchain\`) take about 1 GB more, and the optional movie subtitles about 2 GB
  (`assets/stt/`: the speech to text and its model). The setup checks this before it writes anything
  ([Troubleshooting](#troubleshooting): "Not enough free disk space");
- a GPU and driver with **OpenGL 4.6** and, for the Vulkan renderer (the default), **Vulkan 1.3**:
  without it the game runs on OpenGL.

The setup tool checks all of this and tells you what is missing, with the command to install it on
Debian and Ubuntu (and their derivatives), Fedora, and Arch. It never installs anything without
asking. On SteamOS (the Steam Deck), Bazzite and the other immutable systems the packages go into a
container instead: see [Steam Deck, Bazzite and other immutable systems](#steam-deck-bazzite-and-other-immutable-systems). For reference, everything at once:

```bash
# Debian / Ubuntu
sudo apt install cmake build-essential pkg-config libgl-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxext-dev libwayland-dev libxkbcommon-dev python3 libavcodec-dev libavutil-dev glslc

# Fedora
sudo dnf install cmake gcc-c++ pkgconf-pkg-config mesa-libGL-devel libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel libXext-devel wayland-devel libxkbcommon-devel python3 ffmpeg-free-devel glslc

# Arch
sudo pacman -S --needed cmake base-devel pkgconf mesa libx11 libxrandr libxinerama libxcursor libxi libxext wayland libxkbcommon python ffmpeg shaderc
```

## Step by step

1. **Clone the repository:**

   ```bash
   git clone https://github.com/RAC-Native/rac1-native-game.git
   cd rac1-native-game
   ```

   On the branch `native/1.0` (the work toward 1.0, on the shared engine) clone with the engine too:
   `git clone -b native/1.0 --recurse-submodules https://github.com/RAC-Native/rac1-native-game.git`. The setup keeps
   `engine/` at the commit the branch pins (`git submodule update --init` at each run; in a zip download, which has no
   `engine/`, it downloads that commit from GitHub) and stops when it cannot. See [The shared engine](engine.md#getting-it-updating-it).

2. **Put your disc image in `assets/iso/` and run the setup:**

   ```bash
   mkdir -p assets/iso
   ln -s /path/to/your/ratchet.iso assets/iso/   # (a link; moving or copying the image there works too)
   ./setup.sh
   ```

   The setup looks at every disc image in `assets/iso/` and picks the game's disc and the data discs by itself
   (see [Which disc images](#which-disc-images)). Or give the image where it is: `./setup.sh --iso
   /path/to/your/ratchet.iso`. (With neither, it asks for the path.) It goes through six steps:

   1. **Checks your system** and lists anything missing, with the install command for your
      distribution. It offers to run that command for you (it asks for your password); say no to
      run it yourself.
   2. **Checks your disc image**: lists the images it found and what each one is for, then checks
      that the game's disc is Ratchet & Clank's North American or European (PAL) disc, and not smaller
      than a good dump.
   3. **Extracts your disc** into `assets/disc/`: every file on it, about 4 GB (see
      [The disc's files](#the-discs-files)). The game reads these files while it runs, not the image.
      Each file is checked after it is written: its size, and its bytes against the image. This takes
      about a minute on an SSD; it is done again only when the disc image changes.
   4. **Generates the game's code** from your disc, with Python only: it copies the game's boot
      executable from the disc, matches each level's code against the first level's (the overlay
      address maps), then translates the parts of the game's code the port takes over mechanically
      into C++ under `assets/generated/src/` (about 230 files). This takes one to two minutes and
      uses the same number of parallel jobs as the build.
   5. **Builds the game** with CMake, in RelWithDebInfo, from the repository's sources and the
      generated ones. The result is `build/rac1-native`. It uses one job per CPU core, fewer when
      memory is short (`-j` changes that).
   6. **Generates the game's data** into `assets/` from your disc, step by step, showing each level
      as it goes. This takes a few minutes. First it checks the disc image fully (that every level
      is inside it), and makes `assets/iso/rac1-ntsc-u.iso` (`assets/iso/rac1-pal.iso` for the PAL disc) point to your image (a link: nothing is
      copied), so that a later setup finds it. The first time after an extraction, it also has the game
      read every sector of the disc through its files and through the image, and compare the two.

   At the end it offers to start the game.

   **After the setup the game no longer needs your disc image**: it reads `assets/disc/`. Keep the
   image anyway (the setup never deletes it): an update that changes what is made from the disc
   (the generated code or data) needs it again, and the setup then asks for it. An update that only
   changes the game's own sources builds without it.

3. **Play.** From the repository's root:

   ```bash
   ./build/rac1-native
   ```

   The game finds `assets/` and its other files relative to the current directory (unless its data is
   elsewhere: [Where the data goes](#where-the-data-goes)). Started from a folder with neither
   `assets/` nor `data/`, it looks in the folder above its own, the repository's root.

## What the setup generates

All of it goes into `assets/`, which git ignores:

| Path | What |
|---|---|
| `assets/disc/` | the disc's files, which the game reads while it runs (about 4 GB): see [The disc's files](#the-discs-files) |
| `assets/iso/rac1-ntsc-u.iso` (`rac1-pal.iso` for the PAL disc) | a link to your disc image, for the setup's next runs (the game reads it only with `RAC1_READ_ISO=1`) |
| `assets/iso/disc-path.txt` | when the link cannot be made (Windows without Developer Mode, an exFAT or FAT32 drive): your disc image's path, which the setup reads instead |
| `assets/dumps/SCUS_971.99` (`SCES_509.16` for the PAL disc) | the game's executable, copied from the disc |
| `assets/generated/src/` | the generated part of the game's source code, and `generated_sources.cmake`, its list for the build (only the build reads it) |
| `assets/generated/mrp/moby/` | the moby models and textures for the renderer, per level |
| `assets/generated/mrp/world/` | the world's geometry and textures for the renderer, per level |
| `assets/generated/mrp/{moby,world}/flight/` | the loading screen's scene: the ship's flight between planets |
| `assets/generated/overlay_map/` | the per-level address maps (made by `tools/overlay_match/`; for the PAL disc also `region_level<n>.txt`, `region_boot.txt` and `codegen/`, and for the Platinum `region_core.txt`, see below) |
| `assets/setup-state.json` | what the setup generated, and from which code (so a re-run redoes only what changed) |

How these are made is described in [Rendering](rendering.md) and
[Architecture](architecture.md#per-level-overlays-and-the-ov-macros).

## Where the data goes

By default all of the above is in `assets/` in the repository, and the game reads it from `assets/` in the current
directory. The run-time part of it (everything but `assets/generated/src/`) can live elsewhere, for example on another
drive or on an SD card for a low-memory console:

```bash
./setup.sh --output-dir /mnt/sd/rac1 --remember      # the whole setup, its data in /mnt/sd/rac1
./build/rac1-native --setup --output-dir /mnt/sd/rac1 --step world   # one data step, there
```

`--output-dir <dir>` puts every run-time file into `<dir>` with the same layout as `assets/` (`disc/`, `iso/`, `dumps/`,
`generated/overlay_map/`, `generated/mrp/`, `generated/pool/`, `generated/mods/`, `data-discs.txt` and the data discs'
folders, `setup-state.json`), and every other option of that run reads and writes there too (the disc's files,
`--compare-disc`, `--pool`, `--level-mods`, `--status`). It does not move:

- `assets/generated/src/`, the generated sources: a build input, not run-time data; it stays in the repository's
  `assets/` (the build compiles it from there).
- `assets/update-version.txt` (the installed version of the sources).
- Python: the overlay maps step still runs `tools/overlay_match/` until the native 1.0 removes the maps.

The game (and its setup mode, `tools/setup.py`, the other Python tools through `tools/asset_root.py`, and the
launcher) chooses the folder once, at start, in this order (a tool's own path options still win):

1. **`RAC1_ASSETS`**, when set: the folder (a relative path is taken against the current directory and printed once:
   `[assets] the game's data: ...`).
2. **`assets.txt` next to the executable** (`build/assets.txt`): its first line that is not empty or a `#` comment
   names the folder (a relative path is taken against the executable's folder, so `../assets` makes a build start from
   anywhere). `--remember` writes it (an absolute path); `./build/rac1-native --setup --forget`, or deleting the file,
   goes back to the default.
3. **`assets`**, relative to the current directory: what the game always did; nothing changes for anyone who sets
   neither. (The Python tools take the repository's `assets/`, the launcher the game folder's: the same folder when the
   game runs from the repository's root, as `./setup.sh` and the launcher run it.)

With a folder other than the default one, the setup passes it on to the tools it runs (`RAC1_ASSETS`), `--output-dir`
included: the movie subtitles' speech to text (its `stt/`) and the subtitle files go there too.

Without `--remember`, run the game with `RAC1_ASSETS=<dir> ./build/rac1-native` (`./setup.sh` prints the line).
`./build/rac1-native --setup --status` shows the folder the game reads and where that choice came from.

A partial folder (one step made with `--output-dir`, the rest elsewhere) works when the rest is there too: the game
needs at least `disc/` (with `layout.txt`), `dumps/<boot executable>`, `generated/overlay_map/` and, for the modern
renderer, `generated/mrp/`. Links to another folder's parts are fine (the game only reads them).

## The disc's files

The game reads its disc by sector, at the sector numbers its own tables give: Insomniac's table of
contents at sector 1500, and each level's header. The disc's ISO 9660 file system names only three
files (`SYSTEM.CNF`, the boot executable and the IOP's modules); everything else lies in sectors only
those tables name. The setup (`tools/disc_extract.py`) cuts the whole image into files along them:

| Path in `assets/disc/` | What |
|---|---|
| `files/` | the ISO 9660 file system's files (`SYSTEM.CNF`, `SCUS_971.99` or `SCES_509.16`, `IOPRP243.IMG`) |
| `toc.bin` | the table of contents |
| `levels/levelNN/` | each level's `header.bin`, `data.wad` (its code and core data), `gameplay_ntsc.bin`, `gameplay_pal.bin`, `occlusion.bin`, and `hdr_XXXX.vag` / `.bin` / `.pss`: the sounds, music and scene data the level's header names (`XXXX`: where in the header, in hex) |
| `toc/row_XXXX.*` | what the table of contents names (`XXXX`: where in it): the movies (`.pss`), the dialogue and sounds (`.vag`), the front end's data (`.bin`) |
| `other/` | the few bytes no table names that are not zero (the ISO 9660 volume's own sectors) |
| `layout.txt` | where each file lies on the disc: the game maps every sector it reads to a file with it |

About 6,800 files, 3.9 GB. The bytes no file holds are zero, so a read of any sector gives exactly
what the image gives, across two files or outside every one. The extraction is checked twice: each
file against the image as it is written (its size and sha1), and then, once, the game's own reads
of every sector through both (`./build/rac1-native --setup --compare-disc`). Mods can put their own files in front of
these, by the same paths ([Mods](mods.md#disc-files)).

## The European PAL disc

The port is written against the North American build: every address in it is that build's. The PAL
release is the same game built five days later, with most of its code moved by a few bytes, a few
functions changed, and some data changed (its translations, some art, the collision of four levels).

**How it works.** The region table, `data/regions/SCES-50916.txt`, says where the PAL build put each
piece of the North American build's code and data: runs of addresses and their shifts, and nothing of
the game's bytes. With it, from the PAL disc alone:

- the setup makes the overlay maps from the table (`tools/overlay_match/region_maps.py apply`);
- the code generators rebuild each overlay's code at the North American addresses before they translate
  it (`tools/overlay_match/region_view.py`), so the generated sources are the same as from the North
  American disc;
- while the game runs, the addresses of the level-only and title code go through the table
  ([Architecture](architecture.md#the-region-layer)).

The game runs in the PAL game's own 60 Hz mode (its Options offer 50 Hz or 60 Hz). The 50 Hz mode is
not supported yet.

**The Platinum disc (version 2.00).** Both PAL discs boot the same `SCES_509.16`; the setup tells them
apart by that executable's sha1 and uses the Platinum's own table, `data/regions/SCES-50916-2.00.txt`.
The Platinum is a later build of the game (1.02, the Japanese release's engine with the PAL data): besides
moving the overlays' code, it moved the base executable's core, which the port reads at the North American
addresses. The game loads that core back at those addresses when it starts, and takes the disc's pointers
into it back too ([Architecture](architecture.md#the-region-layer)). Then, as for version 1.00:

- The build's changed functions (about a hundred in each level's copy of the engine: the hero's states and
  velocities, several weapons, the memory card and the save screens, the pause menu and the planet map, the
  text wrapping, the pad's reads...) run the North American port where the port has one by hand. The 1.02
  changes ported so far reach those functions through main menu > Options > Advanced > [1.02 Fixes](advanced.md#102-fixes)
  and [1.02 Gameplay](advanced.md#102-gameplay), as on the other discs; the rest are to come one by one.
- No code is generated from the Platinum's changed functions any more: the ones the setup used to translate
  from its own code as stand-ins (on Veldin the credits, the end menu's page, the vendor's screens and the
  Morph-o-Ray's chicken; per level the hero's horizontal velocity, the HUD counters...) are hand-written ports
  now, and none of the routines still generated is a function the Platinum changed. The hero's velocity
  functions run on every disc, the Platinum included, so R&C 3 movement's air braking and the strafe flip's
  speed act on its levels as on the other discs.
- The save folder is the same as version 1.00's (`BESCES-50916RATCHET`), as on a console. The saves are the
  port's, as from the other discs.
- The disc's Italian vendor lines (the voice language Italian) are the Japanese ones: the Platinum was mastered
  that way, and the game plays what the disc has.

**What differs from the North American disc.**

- The PAL disc's own data: its corrected French, German, Spanish and Italian texts, some re-exported
  art (for example Veldin's swaying plant, Kerwan's shrubs and textures, Eudora's tree), the collision
  of four levels.
- The save folder is the PAL game's (`BESCES-50916RATCHET`).
- The intro movie, the copyright screen and the title's attract movies are the North American ones
  (the Sony Computer Entertainment America logo). The game picks them by the video mode, not by the
  disc: the PAL disc carries both versions, and in its 60 Hz mode the PAL game plays the 60 Hz ones. A
  European PS2 starts the game at 50 Hz, so there the intro is the European one until the player
  switches to 60 Hz. Nothing of these movies is in the repository: they are read from your disc.

**Known gaps.** A few functions are different code in the PAL build:

- Where the port has a hand-written port of the North American function, that port runs in its place
  (the table maps one to the other). So the PAL fixes in these functions are missing: hero sound 1 on
  the hero's velocity, the PAL text wrapping, the PAL new game keeping two
  settings, and the removed developer profile.
- Ten functions that the setup used to translate from the PAL code as temporary stand-ins (the memory card /
  result screen, the hero's horizontal velocity on Rilgar, Blarg, Batalia and Pokitaru, the HUD counters on
  Rilgar (two), Blarg and Umbris, and Rilgar's class 918) are hand-written ports now: they run the port's
  code as the functions of the point above do, with the PAL change carried where the port has it (Rilgar's
  class 918: [1.02 Fixes](advanced.md#102-fixes) fix 22, taken on both PAL discs).

## Which disc images

Without `--iso`, the setup looks at every disc image it can find, tells each one apart by its boot
executable and that executable's sha1, and picks what to use. It looks at:

- every `.iso` file in `assets/iso/` (whatever its name; links count, and the setup's own links
  `rac1-ntsc-u.iso` / `rac1-pal.iso` are among them);
- the path in `assets/iso/disc-path.txt` (written when the setup cannot make a link);
- the paths listed in `assets/iso/more-discs.txt`, one a line (what the launcher's **Add a disc image**
  writes, so an image elsewhere is used where it is: nothing is copied; a data disc listed there is taken even
  after a removal, so remove its line too);
- the data discs' images the setup already recorded (`--data-iso`).

It then picks:

- **The game's disc**: the one already set up, when its image is still there (an image added later
  does not make the setup extract and generate everything again from another disc); else the North
  American disc (`SCUS-97199`); else the PAL disc 1.00 (`SCES-50916`); else the PAL disc 2.00 (the
  Platinum). The Japanese disc is not a game's disc yet: with only that, the setup stops and says so.
- **The data discs**: each image that gives something the game's disc lacks: the Japanese disc (its voices, and
  beside the North American disc the corrected texts), the PAL discs 1.00 and 2.00 beside the North American disc (the
  corrected texts): see [Data discs](#data-discs).
- **Not used**, with one line saying why: a PAL disc beside the PAL game's disc (the same release, or one that gives
  nothing it lacks), the pre-release builds (the June 2002 prototype, the August 2002 beta: they boot a
  development executable, `SCPS_000.00`), another game, an image smaller than a good dump, one whose
  boot executable is not a good dump's (a modified disc), and a second image of a release already
  taken (the first one by name is used, the line names it).

The choice is printed at step 2, for example:

```
  Disc images found (assets/iso/ and the ones the setup knows):
    data disc  assets/iso/Ratchet & Clank (Europe).iso: PAL SCES-50916 version 1.00 (the corrected texts)
    data disc  assets/iso/Ratchet & Clank (Japan).iso: NTSC-J SCPS-15037 version 1.02 (the Japanese voices, the corrected texts)
    game disc  assets/iso/Ratchet & Clank (USA).iso: NTSC-U SCUS-97199 version 1.00
```

An image added to `assets/iso/` later is picked up by the next setup (`./setup.sh --check`, and the
launcher's Play page, say so: "a new data disc"). Explicit options always win: `--iso <image>` (or
`RAC1_ISO`) is the game's disc whatever else is there, `--data-iso <image>` a data disc.
To switch the game's disc to another one found there, give it with `--iso` once; the setup keeps it.
`./setup.sh --discs` prints the choice without doing anything (one image a line, tab-separated: game,
data or unused; the image; what it is; why).

## Data discs

The game's disc (`--iso`) gives the game its code and data. Other releases' discs can be added beside it
as **data discs**, sources of data only: their own code never runs (Ratchet & Clank 3's port does the
same, its decision 14). For now that gives two things:

- the **Japanese voices**, from the Japanese disc;
- the **corrected texts** (main menu > Options > Advanced > Corrected Texts: [Advanced options](advanced.md#corrected-texts)),
  beside the North American disc only: its European texts as the later discs carry them, fixed. The PAL disc 1.00, the PAL
  disc 2.00 and the Japanese disc (whose European tables are the PAL disc 1.00's) each give them; with several, the
  PAL disc 2.00 comes first, then 1.00, then the Japanese disc.

The setup takes these discs by itself when their images are in `assets/iso/` (see
[Which disc images](#which-disc-images)); or give it where it is:

```bash
./setup.sh --data-iso /path/to/rac1-ntsc-j.iso
```

- Each disc is told apart by its boot executable and that executable's sha1 (the two PAL discs boot the
  same `SCES_509.16`; `SYSTEM.CNF`'s version says which), as the game's disc is. The setup stops with
  a message when a data disc is not Ratchet & Clank, is a release it does not know, is incomplete, or is
  the same release as the game's disc.
- The Japanese disc (`SCPS-15037`, version 1.02) is extracted as the game's disc is, by
  `tools/disc_extract.py`, into its own folder, `assets/disc-SCPS-15037-1.02/` (about 1.7 GB: its
  movies have one sound track and are not there twice, its dialogue is in one language), and listed in
  `assets/data-discs.txt`, which the game reads. Its image is not needed afterwards.
- A PAL disc (1.00 or 2.00) beside the North American disc gives only the corrected texts (the North American disc
  already carries all five European voices, the same recordings): only its levels' gameplay files are extracted, the
  19 `levels/levelNN/gameplay_pal.bin` (about 11 MB), into `assets/disc-SCES-50916-1.00/` or `-2.00/`; its
  `layout.txt` lists them alone, and the game reads every other sector of that disc as zero. Beside the PAL disc 1.00
  as the game's disc, a PAL disc gives nothing (its texts are the game's own) and is noted, not extracted; so is the
  Japanese disc's texts part (it is still taken for its voices).
- The data discs are kept in `assets/setup-state.json` (`data_discs`): a later `./setup.sh` keeps them
  without `--data-iso`, and extracts one again only when its folder is incomplete or the extractor
  changed (an image found again in `assets/iso/` is not extracted again). `--remove-data-disc SCPS-15037` (its serial,
  `SCES-50916-2.00` for one of the two PAL discs, or its image) forgets one and removes its folder; `--no-data-discs` forgets them all. A disc removed so is not taken from `assets/iso/` again
  (`data_discs_removed` in `assets/setup-state.json`) until it is given with `--data-iso`.

The game reads a data disc's sectors as it reads its own disc's, through the same disc layer
(`engine/src/rac/ps2/forms/disc/rac1/disc.cpp`): data disc *k* is seen at the sectors `(k + 1) x 0x400000` and up, past
the game's disc, so a sector number names one disc's sector. Which of its data the game reads is
the voice language's business ([Settings](settings.md#voice)); the corrected texts are read from the data discs'
gameplay files directly. Without a data disc, nothing changes.

## Running it again

- **Run `./setup.sh` again at any time**, for example after a `git pull`. It rebuilds only what
  changed (CMake recompiles only what needs it), generates the code again only when the generators
  (`tools/codegen/`), the overlay readers they use or the region tables changed, and redoes a data step
  only when the code that makes it changed, or when that step did not finish. A step whose files were deleted since
  (all of `assets/generated`, or part of it) is redone too: the setup says which files are missing, and the game says
  at start when the modern renderer's assets are missing. A step added by an update (such as the
  flight between planets) runs on its own, without redoing the others. It finds the disc image again (see [Which disc images](#which-disc-images)).
  It extracts the disc again only when the disc image changes (another disc, or another size), or when
  `assets/disc/` is incomplete; a new extraction first removes the old one.
  What was generated, and from which code, is recorded in `assets/setup-state.json`.
- **`./setup.sh --update`** (`setup.cmd --update` on Windows) fetches the latest release (or the `dev` branch,
  where the newest changes land before `main`, when Main menu > Updates > Update Channel is Development), then rebuilds and regenerates only what changed;
  the in-game update notice's **Update Now** button runs it and restarts the game when it finishes.
  A git clone is updated with git; a zip download, or a clone where git is not installed (or cannot read
  the clone), from the release's (or `dev`'s) source zip, which replaces the source files and leaves
  `assets/`, `build/`, `.git/` and files of your own alone. It asks before overwriting files you edited.
  After such an update git sees the replaced files as changes, so the next updates use the zip too, until
  the clone is put back in step with git (`git fetch`, then `git reset --hard origin/dev` or the release's tag).
- **`./setup.sh --force`** regenerates the code and all the data; **`./setup.sh --force moby,world`**
  only those steps.
- If you build with CMake yourself (`cmake -S . -B build && cmake --build build`), run `./setup.sh`
  once first: configuring stops with a message when the generated code is missing, or out of date
  after a `git pull`.
- **`./setup.sh --native-arch on`** builds the game for your own CPU (AVX2, AVX-512 where it has them):
  the game's own update takes about 8 % less CPU time, and plays exactly the same. The build then runs on
  this CPU only (do not copy it to an older machine); `--native-arch off` goes back.
- **`./build/rac1-native --setup --status`** shows where the data is and which parts of it are present.

### All the options

`./setup.sh` (which runs `tools/setup.py`):

| Option | Meaning |
|---|---|
| `--iso <path>` | your disc image (otherwise `$RAC1_ISO`, then the one picked among those found, see [Which disc images](#which-disc-images); then it asks) |
| `--data-iso <path>` | another release's disc, as a data disc (repeatable; kept for the next setups): see [Data discs](#data-discs) |
| `--no-data-discs` | forget the data discs and remove their extracted files; the images found are not taken as data discs again until given with `--data-iso` |
| `--remove-data-disc <disc>` | forget one data disc (its serial, `SCPS-15037`, or its image) and remove its files, then stop |
| `--discs` | print the disc images found and what each one is for, then stop |
| `--update` | fetch the latest release (or the `dev` branch on the Development channel), then rebuild what changed; on failure the previous build is kept |
| `--channel stable\|development` | with `--update`: override Main menu > Updates > Update Channel |
| `--force [steps]` | regenerate even if up to date: everything, or the steps given (`disc,elf,overlay,code,moby,world,flight`; `disc` extracts the disc again) |
| `-j <n>`, `--jobs <n>` | parallel jobs, for the code generation and the build |
| `--no-build` | skip the build |
| `--build-only` | only check the system and build (generating the code first if it is missing or out of date, which needs the disc) |
| `--play` | start the game when the setup finishes without asking |
| `--no-play` | do not offer to start the game at the end |
| `--check-system` | only check the system (step 1): exit status 0 when everything is there, 1 when something is missing, 20 when it is missing on an immutable system (build in a container, see [below](#steam-deck-bazzite-and-other-immutable-systems)) |
| `--movie-subtitles [languages]` | also make subtitles for the movies with speech to text on this machine: all the languages of the disc's movie sound tracks (`all`, the default), or those given (`en,it`; `en`, `fr`, `de`, `es`, `it`). It installs the speech to text in `assets/stt/` the first time (about 470 MB, and a 1.6 GB model) and takes about half an hour on a fast CPU; kept for the next setups, which make only what is missing; see [Movie subtitles](movie-subtitles.md). Without it, an interactive setup asks once |
| `--no-movie-subtitles` | stop making movie subtitles at each setup (the files made are kept) |
| `--stt-url <url>`, `--stt-model <name>` | with `--movie-subtitles`: an OpenAI-compatible speech to text server instead of the local one, the Whisper model (default `large-v3-turbo`) |
| `--output-dir <dir>` | put the game's run-time data into `<dir>` instead of `assets/` (the generated sources stay in `assets/generated/src/`): see [Where the data goes](#where-the-data-goes). `--check --output-dir <dir>` checks that folder |
| `--remember` | with `--output-dir`: write the folder into `build/assets.txt`, where the game looks for it |
| `--native-arch on\|off` | compile the game for this machine's CPU (`on`: AVX2 / AVX-512 where it has them, the game's own update about 8 % faster, its state the same bit for bit; the build then runs on this CPU only) or for any x86-64 CPU (`off`, the default); kept for the next builds, a change rebuilds everything |

`./build/rac1-native --setup` (the data generation on its own, run from the repository's root):

| Option | Meaning |
|---|---|
| `--iso <path>` | the disc image (default: `$RAC1_ISO`, then `iso/rac1-ntsc-u.iso` or `rac1-pal.iso` in the data's folder) |
| `--output-dir <dir>` | the data's folder for this run: every step, `--pool`, `--level-mods`, `--compare-disc` and `--status` write and read there (default: the game's own choice, `$RAC1_ASSETS`, then `assets.txt` next to the executable, then `assets`): see [Where the data goes](#where-the-data-goes) |
| `--assets <dir>` | the same as `--output-dir` (its older name) |
| `--remember` | with `--output-dir`: write the folder into `assets.txt` next to the executable, so that the game finds it from any directory |
| `--forget` | remove that `assets.txt` (the game reads `assets/` again), then stop |
| `--force` | regenerate even if present |
| `--step elf\|moby\|world\|flight\|overlay\|cache\|all` | run one step only |
| `--level <n>` | with `--step moby` or `--step world`: that level only (`0` to `18`, or `title`) |
| `--check-iso` | only check the disc image, and make the setup find it |
| `--compare-disc` | read every sector through the disc image and through the disc's files (`disc/` in the data's folder), and compare |
| `--status` | show the data's folder (and where that choice came from) and what is present |
| `--movie-tracks <pss>` | print a movie file's sound tracks (for `tools/movie_subtitles.py`) |
| `--movie-audio <pss> --track <n> --wav <out>` | one sound track of a movie file as a 16 kHz mono WAV (for speech to text) |
| `--pool` | make the asset pool from the game's disc (`assets/generated/pool/`: every level's moby classes, for custom-level sessions; made only when something needs it: [The open engine](open-engine.md)) |
| `--pool-report` | the asset pool per level and in all (made first when missing) |

On its own, `--setup` skips a file that exists without checking whether it is up to date; that is
what `./setup.sh` adds. `./setup.sh` makes the boot executable and the overlay maps itself, before
the build (the code generation needs the boot executable); the `elf` and `overlay` steps of `--setup` make
the same files.

The code generation on its own, from the repository's root (after `./setup.sh` has made the boot
executable):

```bash
python3 tools/codegen/generate_all.py --out assets/generated --no-insn-comments
```

`--list` shows its units, `--files` the files it writes, `--only <unit>` runs some of them. Without
`--no-insn-comments`, each translated line keeps the original instruction as a comment.

## Steam Deck, Bazzite and other immutable systems

SteamOS (the Steam Deck's system), Bazzite, Fedora Silverblue and Kinoite, Bluefin, Aurora and the
other "immutable" (atomic) systems have read-only system folders: the packages the build needs cannot
be installed with `pacman` or `dnf` there (on SteamOS the package database is read-only; on Bazzite
`dnf` clashes with Bazzite's own Mesa and FFmpeg). The game is built in a **container** instead, with
[distrobox](https://distrobox.it) (SteamOS 3.5 and newer and Bazzite have it already) or toolbox. The
container shares your home folder, the external drives (`/run/media`, `/media`, `/mnt`), the display,
the graphics card and the sound, so the game builds and runs in it as on any Linux, and the system
stays as it is. The container takes about 2 GB besides the game.

The setup finds out by itself: on an immutable system (`/etc/os-release`, `/run/ostree-booted`, a
read-only `/usr`) with packages missing, it prints the commands below instead of a package manager's,
and exits with status 20. Inside a container (`/run/.containerenv`, `/.dockerenv` or `CONTAINER_ID`
set) it works as usual: the packages install with the container's `dnf`.

**The launcher does all of it** (see [The launcher](launcher.md#steam-deck-bazzite-and-other-immutable-systems)):
it offers **Set up a build container** and then builds and starts the game in it.

**By hand**, in a terminal (Konsole in the Steam Deck's Desktop Mode), from the game's folder:

```bash
distrobox create -n rac1-native -i registry.fedoraproject.org/fedora-toolbox:44 --yes
distrobox enter rac1-native -- sudo dnf install -y cmake gcc-c++ pkgconf-pkg-config mesa-libGL-devel libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel libXext-devel wayland-devel libxkbcommon-devel ffmpeg-free-devel glslc python3 mesa-dri-drivers mesa-vulkan-drivers pulseaudio-libs alsa-lib
distrobox enter rac1-native -- ./setup.sh --iso /path/to/your/ratchet.iso
```

(`sudo` in a distrobox container asks for no password. With an NVIDIA card, add `--nvidia` to
`distrobox create`.) With toolbox instead: `toolbox create -y -i registry.fedoraproject.org/fedora-toolbox:44 rac1-native`,
then `toolbox run -c rac1-native` in place of `distrobox enter rac1-native --`. The package list is
the Fedora one above, Python, and what the game needs to run in the container: Mesa's OpenGL and
Vulkan drivers and the sound's client libraries (`tools/setup.py --container-info` prints it). Then
play from the same folder:

```bash
distrobox enter rac1-native -- ./build/rac1-native
```

After a `git pull`, run the setup again in the container the same way.

**In Gaming Mode** (the Steam Deck's, or Bazzite's), add the game to Steam as a non-Steam game: in
Desktop Mode, make a small script in the game's folder, for example `play-in-container.sh` (the
launcher writes this same file):

```sh
#!/bin/sh
cd "$(dirname "$(readlink -f "$0")")" || exit 1
exec distrobox enter rac1-native -- sh -c 'cd "$1" && shift && exec ./build/rac1-native "$@"' sh "$PWD" "$@"
```

make it executable (`chmod +x play-in-container.sh`), then in Steam: **Games > Add a Non-Steam Game
to My Library**, **Browse...**, choose the script, and **Add Selected Programs**. Back in Gaming
Mode it is in the library like any other game. (The launcher also adds an applications-menu entry,
"Ratchet & Clank (rac1-native, play)", which Steam's list shows directly.) Steam presents the Deck's
controls to the game as a gamepad (see [Input](input.md)). None of this has been tried on a Steam
Deck or on Bazzite yet: reports are welcome.

## On Windows

The Windows build is made with **clang** (or GCC) from **MSYS2**, not with Visual Studio's compiler
(see [Platforms](platforms.md)).

**The simplest way is the launcher**, `rac1-launcher.exe` from the latest release: it does all of
the steps below by itself, in a window. See [The launcher](launcher.md). What follows is the same by
hand.

1. Get the repository (with git, or as a zip), put your disc image in its `assets\iso\` folder, and
   **double-click `setup.cmd`** in its folder: the setup picks the disc images there as on Linux (see
   [Which disc images](#which-disc-images)). Or drop your disc image on `setup.cmd`, or run
   `setup.cmd --iso "C:\Users\you\Games\ratchet.iso"` (the quotes are needed when the path has spaces
   or characters such as `&`).

   Nothing needs to be installed first. The first time, the setup downloads the tools that build the
   game (about 1 GB, a few minutes): a private copy of [MSYS2](https://www.msys2.org) in the
   repository's `.toolchain\` folder, with Python, clang, CMake, Ninja and FFmpeg
   (`tools\windows\toolchain.ps1`). Nothing is installed elsewhere: deleting `.toolchain\` removes it.
   Then `tools/setup.py` runs, with the same steps as on Linux, and the result is
   `build\rac1-native.exe`.

   With your own MSYS2, the setup can also run from its **CLANG64** shell (`./setup.sh`, or
   `setup.cmd`): it then uses that shell's tools and tells you which packages to install.

   The private MSYS2 includes `glslc` (`mingw-w64-clang-x86_64-shaderc`, for the
   [Vulkan renderer](vulkan.md)'s shaders); a `.toolchain\` made by an older version gets it at the
   next setup.

2. **Play**: double-click **`play.cmd`** in the repository's folder. (`build\rac1-native.exe`
   works too, double-clicked or from a terminal, without `play.cmd`'s check below: it finds the
   repository's folder above its own. If it cannot start, a message says why.)

   `play.cmd` first checks that the setup is up to date (`tools/setup.py --check`, which changes
   nothing): after a new version is downloaded over this one, or when a setup did not finish, a
   window offers to run the setup again (**Run the setup**) or to start the game as it is (**Play
   anyway**).

What differs from Linux:

- **The disc image.** Windows only lets programs make links with Developer Mode on (or as an
  administrator). Without it, the setup writes your image's path into `assets/iso/disc-path.txt`
  instead, and its next runs read it from there. The game reads the disc's files (`assets\disc\`), as
  on Linux; no links are needed for them, and a long path to the game's folder works.
- **The settings and saves** are in `%APPDATA%\rac1-native\` (the settings files, `controls.txt`,
  and the memory card in `memcard\`), instead of `~/.config/rac1-native/` and
  `~/.local/share/rac1-native/`.
- **The DLLs.** Built without FFmpeg, the program needs only Windows' own DLLs (the C++ runtime is
  linked in). Built with FFmpeg (the movies), it uses MSYS2's DLLs: the build copies them into
  `build\`, beside the program.
- **The GPU.** On a laptop with two (an integrated one and an NVIDIA or AMD one), the program asks
  the drivers for the dedicated one (`src/host/gpu_preference_win32.cpp`). A choice made in Windows'
  Settings (System > Display > Graphics) or in the driver's control panel still wins.

## Troubleshooting

**"This is Ratchet & Clank's NTSC-J disc"**, or **"None of the disc images found can be the game's
disc"**: only the North American disc, `SCUS-97199`, and the European PAL discs, `SCES-50916` (versions
1.00 and 2.00), are supported as the game's disc for now. The message lists each image found and why it
is not used.

**"... is missing: the PAL disc needs it"**: the region table `data/regions/SCES-50916.txt` is part of
the repository; restore it (`git checkout data/regions`).

**"... is not the build the table was made from (sha1 differs)"**: the PAL disc image is not the
release the region table describes (another PAL edition, or a damaged dump). The PAL discs 1.00 and
2.00 (the Platinum) are supported, each with its own table.

**"not a PlayStation 2 disc image"** or **"This is not a disc image (ISO 9660)"**: the file is not a
plain ISO. Use an unmodified `.iso` dump, not a compressed format (`.chd`, `.cso`, `.gz`) or a
`.bin`/`.cue` pair.

**"This is another game"**: the image is a different PS2 game.

**"The disc image is damaged or incomplete"**: the image is cut short (an interrupted copy or
dump). Dump the disc again.

**A size warning**: the image is smaller than a good dump (4,214,095,872 bytes for the North American
disc, 4,213,997,568 for the PAL one) but looks complete. It may
still work; if the game misbehaves, check your dump against the Redump record.

**"the disc's files are missing (assets/disc/layout.txt)"** when starting the game: the game reads the
files the setup extracts from your disc, and they are not there: the setup was last run by an older
version (which let the game read the image itself), or `assets/disc/` was deleted. Run `./setup.sh`
(`setup.cmd` on Windows) again, with your disc image. **"[disc] ... is missing"** or **"damaged"**
while playing: a file in `assets/disc/` was deleted or changed since; run `./setup.sh --force disc`.

**"Something made from your disc must be made again"** during a setup: after an update that changes
the generated code or data, the setup needs your disc image again, even when the game itself no
longer reads it. Give it with `--iso <path>`.

**"Not enough free disk space for the setup in ..."**: before it writes anything (and again before the
build and before the game's data), the setup adds up what its steps still have to write, and stops
when the disk has less free: the message says how much is free, how much is needed and for what. Free
some space on that disk, or move the game's folder to a larger one, and run the setup again. Only what
is still to make counts: a step that is up to date writes nothing, and one made again (after an
update) rewrites its files in place, so a setup run again needs much less than the first (about 1 GB
for a rebuild and room). The sizes are in the [system requirements](#what-you-need). A data disc's
extraction checks its own space (the Japanese disc about 1.7 GB, another disc's texts 10 MB):
**"Extracting the data disc ... failed: not enough free disk space"**.

**"The disk is full: ... stopped for lack of space"**: the disk filled up during a step anyway
(another program wrote to it meanwhile, or the guess was short; GitHub issue #189: the moby
conversion failed with a generic error). Free some space and run the setup again: a step that did
not finish is not recorded as made, so the setup makes it again from the start. `play.cmd` and the
launcher see that step as still to do and offer the setup before the game starts; a game started
anyway (or directly) draws the levels without what is missing (a level without its world, say) and
says "the modern renderer's assets are missing" in its log. The same for
**"Extracting the disc failed: not enough free disk space"**: the disc's files take about 4 GB in
the game's folder.

**"The game's generated sources are missing"** or **"... are out of date"** when building: the build
needs the code that `./setup.sh` generates from your disc. Run `./setup.sh` (it generates the code,
then builds). If the code generation itself fails, its full output is in `build/setup-codegen.log`.

**"the game's data is missing"** when starting the game: it was started from another directory, or
the setup did not finish. Run it from the repository's root, and run `./setup.sh` again.

**"the modern renderer's assets are missing"** when starting the game: files under
`assets/generated/mrp/` were deleted since the setup (or all of `assets/generated`). The levels are then
drawn wrong or without their objects. Run `./setup.sh` (`setup.cmd` on Windows): it sees which of its
steps lost their files and makes them again.

**The build stops with "Failed to find wayland-scanner"**, or about missing X11 or XKB headers: the
Wayland or X11 development files are missing; install the packages above.

**The movies are skipped**: FFmpeg's development files were not found when the game was built.
Install them (the optional packages above), delete `build/CMakeCache.txt` so the build looks again,
and run `./setup.sh`.

**Windows: "error adding trust anchors" or "Problem with the SSL CA cert"** when the build downloads
GLFW: MSYS2's certificate files are empty (#79, #69, #63). MSYS2's CLANG64 certificate tool breaks
when the folder's path has a space in it, and leaves them empty. Since 0.5.0 `setup.cmd` (and the
launcher) make them again with MSYS2's own tool whenever they are missing or empty: run `setup.cmd`
again. No need to reinstall anything by hand.
A folder whose path has accents or other non-English letters (`C:\Jogos\Cabeça\...`) breaks it too, and
making them again does not help (#185): since 0.8.4 the setup stops at once and asks to move the game to a plain
path such as `C:\Games\rac1-native`.

**Windows: "The game's folder has a character the build tools cannot handle"**: an `&`, `^`, `;` or `[` anywhere in the
folder's path stops the build (`&` and `^` mean something to `cmd.exe`, which CMake runs the link with; `;` splits the list of
folders where programs are looked for; `[` is a wildcard for PowerShell). `(`, `,` and `=` do only when the path has no
space at all, so `Program Files (x86)` works. Move or rename the folder.

**Windows: "Fatal Python error" while generating the code** (#72): Python itself crashed in one of
the parallel jobs, not the generator. Since 0.5.0 a unit that crashes is run once more on its own;
if it still fails, run `setup.cmd -j 1` (or, in the launcher, Settings > Parallel jobs > 1).

**Windows: "clang.exe is still missing after installing it again"**, after pacman's warnings "could not get file
information for clang64/bin/clang.exe" and "Can't create '/clang64/bin/clang.exe'" (#126, #88): the game's folder is on
a drive that is not NTFS (exFAT or FAT32: an external drive or a USB stick, often). MSYS2's clang package holds
`clang.exe`, `clang-cpp.exe`, `x86_64-w64-mingw32-clang.exe` and `x86_64-w64-mingw32-clang++.exe` as hard links to
`clang++.exe`, and those drives cannot hold hard links, so pacman leaves them out. The setup (`tools\windows\toolchain.ps1`,
and the launcher before it runs it) now copies `clang++.exe` to the missing names (clang picks C or C++ by its own file
name, so a copy works the same), and does the same for the other packages' linked programs (`lld.exe`, `llvm-cov.exe`,
`unzip.exe`, `libdeflate-gzip.exe`); it says when the folder is not on an NTFS drive. Run `setup.cmd` (or the
launcher's Set up) again. If clang.exe is still missing after that, an antivirus may be removing it: see below. Moving
the game's folder to an NTFS drive (the one Windows is on) avoids the copies.

**Windows: "lld: error: unable to find library -lmsvcrt"** while CMake tests the C compiler (#140): a file of the
compiler's C runtime (`libmsvcrt.a`, MSYS2's `mingw-w64-clang-x86_64-crt` package) is missing from `.toolchain`, while
the package counts as installed (an antivirus that removed it, an update or an unpacking stopped halfway). The setup
(`tools\windows\toolchain.ps1`) now checks the files of the runtime packages (`crt`, `headers`, `winpthreads`,
`libc++`, `libunwind`, `compiler-rt`) with `pacman -Qk` and installs again any package that misses one: run
`setup.cmd` (or the launcher's Set up) again. If it says the files are still missing, look in the antivirus' protection
history, or delete the `.toolchain` folder and run the setup again. With your own MSYS2, in its CLANG64 shell:
`pacman -S mingw-w64-clang-x86_64-crt mingw-w64-clang-x86_64-headers`.

**Windows: "... rac1-native.exe is missing after the build, although the build finished"**: an
antivirus (Windows Security too) removed the newly built program, which it does not know. Look in
its protection history, allow the file (or exclude the game's folder), and run the setup again.

**A gamepad is not recognised**: see [Input](input.md#how-the-host-builds-the-packet) to add its
mapping. Gamepads can be connected while the game runs.
