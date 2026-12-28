# The port's own settings

Lines `NAME=value` of `rac1-native/run.cfg` on the SD card, with the `RAC1_*` settings of docs/env-vars.md. The defaults are those to play with: an
empty file is right. Many more switches of one drawing or one step are said where the code reads them, most with 0 for "as before".

| Setting | Default | |
| --- | --- | --- |
| `RAC1_NATIVE_WORLD` | draw | The level drawn by rac-engine's world renderer (NATIVE_WORLD.md); `off`: by the port |
| `RAC1_WIIU_PACKED` | 7 | The packed shaders: 1 the ties and shrubs, 2 the terrain, 4 the mobys, added up |
| `RAC1_WIIU_MOBY_CTX` | 1 | The mobys' meshes a second time, with one matrix a vertex |
| `RAC1_WIIU_3D_SCALE` | 1.0 | The 3D's resolution, a part of the television's (the debug menu changes it too) |
| `RAC1_WIIU_GAMEPAD` | 1 | The GamePad's picture: 1 the television's copied, 2 drawn again every other frame, 0 every frame |
| `RAC1_WIIU_PAD_CHAT` | 1 | Online, the chat and its button on the GamePad (NETWORK.md) |
| `RAC1_WIIU_MENU` | 1 | The debug menu on the GamePad (R3) |
| `RAC1_WIIU_EXIT_GUARD` | 25 | Seconds after which an end that never comes is told in `exit.txt` |
| `RAC1_WIIU_EXIT_RESTART` | 1 | ... and the console restarted |
| `RAC1_WIIU_STUCK` | 6 | Seconds without a frame after which every thread is told on the log; 0: never |
| `RAC1_STREAM_ASYNC`, `RAC1_IOP_STATE_ONLY` | on | Music and voices read by a thread of their own; the game's own sound processor kept in state only |

To measure and to test:

| Setting | |
| --- | --- |
| `RAC1_WIIU_FLIPS=1` | How long each picture stayed on the television, told at the end; costs nothing |
| `RAC1_WIIU_TIMING=1`, `RAC1_WIIU_GPU_TIME=1` | The threads' and the GPU's times on the log. They cost milliseconds: never with a speed to be believed |
| `RAC1_WIIU_PMC=1` | With the times, the cores' own counters by zone |
| `RAC1_WIIU_TOUR=<first frame>:<frames a stop>:<stops>` | The hero put at places all over the level, one after the other |
| `RAC1_WIIU_SHOT=<frame>,...` | Pictures to `shot_<frame>.ppm`; `RAC1_WIIU_SHOT_HALF=1` at half the size, `RAC1_WIIU_SHOT_PAD=1` the GamePad's too |
| `RAC1_WIIU_PAD_TAPS=<frame>:tap:<x>,<y>;<frame>:type:<text>` | A finger on the GamePad's chat |
| `RAC1_WIIU_WATCHDOG=<seconds>` | Where the game's thread is, every so often |
| `RAC1_WIIU_EXIT_LOG=1` | Every end told in `exit.txt`, step by step |
