# Wii U port (branch `port/wiiu`)

The game on a Wii U with the Aroma environment, built with devkitPro (devkitPPC and wut). It lives on its own branch and is never
merged into `main`. **[STATUS.md](STATUS.md)** says how fast it runs, what is in and what is left.

## Build

It takes devkitPro with the `wiiu-dev` packages, CafeGLSL's compiler for the shaders, and a PC build of the same tree made first
(`./setup.sh`): its downloaded dependencies, and the game's data made from the player's own disc. No source of this build is generated from
the disc, and nothing of the game is in this repository.

```bash
python3 tools/setup.py --wiiu                  # the .rpx, and the card's tree in build-wiiu/sd (--sd <folder>: an empty one)
python3 tools/setup.py --wiiu --card <card>    # the same, then onto an SD card in this PC (its folder, or E:\ on Windows)
```

The tree in a folder is `tools/wiiu_setup.py`'s, the card is `tools/sd_card.py`'s. The card can be the one with Aroma and other programs
on it: only `rac1-native/` and `wiiu/apps/rac1-native/` are written; a file is replaced or removed only when the card's record
(`rac1-native/.link/manifest.txt`, shared with rac1-link) says this program put it there and it has not changed since; saves, options,
mods and an existing `run.cfg` are never touched. Another file where one of the game's goes stops it before anything is written
(exit code 3); `--keep-aside` moves such files to `rac1-native/kept-files/<date>/`. `--no-movies` leaves the movies out (2.9 of 4.6 GB),
`--verify` reads again what is already there. Stopped half way, it goes on when run again. The card must be FAT32.
Its tests need no disc: `python3 tests/setup/test_wiiu_card.py`.

The program alone:

```bash
/opt/devkitpro/portlibs/wiiu/bin/powerpc-eabi-cmake -S ports/wiiu/game -B build-wiiu
cmake --build build-wiiu -j 2
```

## Run

- The game reads `rac1-native/` on the SD card: `run.cfg` (the `RAC1_*` settings of docs/env-vars.md, one a line), `assets/`,
  `shaders/`, `mods/`, its saves in `memcard/` and its options in `config/`.
- `tools/wiiu-run.sh` sends an `.rpx` with `wiiload`, records its log (UDP, port 4405) and waits for its last line. It sends only when
  the console answers a ping, and never twice. Never look for wiiload's port (4299) or ftpiiu's (21) with a connection that is closed at once:
  the console then hangs at the next change of program.

  ```bash
  WIIU_IP=<console address> ports/wiiu/tools/wiiu-run.sh build-wiiu/rac1_wiiu.rpx
  ```

- `hello/` is a smoke test: it logs, writes `rac1-native/hello.txt` and goes back to the Wii U Menu by itself.
- Minus held for a second ends the game. If the end hangs, `rac1-native/exit.txt` says where, and the console restarts by itself after 25 s
  (`RAC1_WIIU_EXIT_RESTART=0`: it does not).
- A game that falls goes back to the Wii U Menu and leaves `rac1-native/crash.txt`: why, where from, the build, the log's last lines, without the network's
  addresses. It is what to send with a report. The one before it is `crash-before.txt`.
- Aroma beta-27 or newer, with the wiiload plugin. The SD card matters: a slow or failing one makes every launch stall.

## The other documents

| File | About |
| --- | --- |
| STATUS.md | Where the port stands |
| PERFORMANCE.md | The console's CPU and GPU, every measurement and what it changed |
| MRP_LITE.md | How the picture is made with GX2 |
| [PACKS.md](PACKS.md) | Converting and enabling PCSX2 texture replacements |
| GUARDED.md | What the port changes in the game's shared files |
| ENGINE_PLAN.md | What it needs from rac-engine |
| NETWORK.md | Online play, and the chat on the GamePad |
| NATIVE_WORLD.md | The level drawn by rac-engine's world renderer on GX2 |
| SETTINGS.md | The port's own settings |
| PLAN.md | The first plan, kept for its measurements |
