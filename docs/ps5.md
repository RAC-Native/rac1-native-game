# The PS5 (branch `port/ps5`)

rac1-native as a program of the launcher's app on a console that already runs homebrew (rac-native-launcher's `ps5/README.md`). No
Sony SDK, key or game data is here. It runs on a console (a PS5 Pro, firmware 14.40).

The game draws with Vulkan (Mesa's RADV for the PS5, linked in). GLFW, miniaudio and volk's loader are the engine's own small ones
(`engine/tools/ps5/title`): the display, AudioOut and the player's DualSense. The movies are decoded by FFmpeg's MPEG-2 decoder. The
engine's part is on its branch `port/ps5-0.1.24, from the release this game is pinned to`; the pin in the repository does not move.

```sh
python3 tools/setup.py --ps5 --out ~/Desktop            # build it; the console's files in ~/Desktop/PPSA99402
python3 tools/setup.py --ps5 --send 192.168.1.20        # or sent to the console by FTP: only what changed
```

After `./setup.sh`, on any system with Docker (`engine/tools/ps5/ps5_setup.py`, `--help`; `--here` on Linux without it). The desktop
launcher's *PS5* page runs the same two. The first time builds the tools and the Vulkan driver too (up to half an hour), kept for every game.

The program alone, on Linux with the tools at hand: `engine/tools/ps5/title/build.sh . rac1`.
`APP=<the launcher's dist/ps5/PPSA99402>` puts it in the app: `games/rac1/rac1.bin`, with `assets/` beside it as the game finds it here.
Its settings, saves, shaders' cache and log (`game.txt`) are in the app's `data/rac1/`; `env.txt` there sets its variables, `NAME=value` a
line. The touchpad and OPTIONS held for a second, or the menu's Exit, go back to the launcher.

The menus leave out what a console has not: the window, the monitor, the GPU, the mouse and the keyboard. What is built holds code and
assets made from your disc: do not share it.
