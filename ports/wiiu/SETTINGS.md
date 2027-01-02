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
| `RAC1_MULTIHERO_SPLIT` | off | Set to 2 for a direct start with two TV views. Multiplayer > Local needs no settings (SPLIT.md) |
| `RAC1_MULTIHERO_SPLIT_LAYOUT` | 1 | 1 stacks the two views, 0 puts them side by side |
| `RAC1_WIIU_WIDE` | 1 | 0 selects 4:3. Stacked views then use 720 × 540 each, centred |
| `RAC1_MULTIHERO_P2` | pad in split | The second input. Use `walk`, `idle` or `mirror` for tests |
| `RAC1_MULTIHERO_SPLIT_HUD` | 1 | Give each player their own HUD in direct split tests |
| `RAC1_STEPS` | 1 | In fixed-step tests set to 2 to draw once per pair of game steps. Realtime Local gameplay pairs steps automatically |
| `RAC1_WIIU_PAD_CHAT` | 1 | Online, the chat and its button on the GamePad (NETWORK.md) |
| `RAC1_WIIU_MENU` | 1 | The debug menu on the GamePad (R3) |
| `RAC1_WIIU_CONFIG_DIR` | config | The folder of the options (`rac1-native/config/`), skins and language included: another one for a run that must leave the player's alone |
| `RAC1_CLOCK` | 0 | The console's own clock, for the saves' dates; a time in Unix seconds fixes it, for two runs to compare |
| `RAC1_WIIU_THREE`, `RAC1_WIIU_ROOM_CUTS`, `RAC1_WIIU_NET_THREAD`, `RAC1_WIIU_ROOM_PACE` | on | What makes a game for two light (NETWORK.md, Two players) |
| `RAC1_WIIU_HEAP_OWN` | 1 | The game thread's small blocks from lists of its own, without the system heap's lock (`game/wiiu_heap.cpp`) |
| `RAC1_WIIU_POSE_ASIDE` | 1 | The characters' joints worked out by all three cores (`src/game/render/mrp_scene.cpp`); 0: by the game's thread alone, 2: both ways, compared |
| `RAC1_WIIU_POSE_STREAM` | 1 | ... handed out while the drawing's loop still finds them, not after it; 0: after it, 2: both ways, compared |
| `RAC1_WIIU_DRAW_ASIDE`, `RAC1_WIIU_CULL_ASIDE` | 1 | The objects made ready, and the particles picked, by the other cores; 0: by the game's thread, 2: both ways, compared |
| `RAC1_WIIU_STEP_FAST` | 1 | The console's forms of the game's slowest routines (`src/game/ovl/step_fast.h`); 0: the game's, 2: both ways on the same state, compared to the bit |
| `RAC1_WIIU_CHAIN_PLACE` | 1 | The display chain read where the game wrote it, as the PS2's DMA did, not copied first (PERFORMANCE.md, The chain read where it lies); 0: copied, 2: copied as well, and compared once it is read |
| `RAC1_WIIU_CHAIN_RUNS` | 1 | What is still copied of it taken in runs; 0: piece by piece, 2: both ways, compared |
| `RAC1_WIIU_CHAIN_PRIO`, `RAC1_WIIU_PREP_PRIO`, `RAC1_WIIU_IOP_PRIO` | 14, 14, 15 | Who goes first on core 0, a lower number first: the display chain's reader, the world's preparation, the sound |
| `RAC1_WIIU_FX_CUT` | 1 | A particle drawn as the shape that holds its texture's visible part; 0: as its whole square |
| `RAC1_WIIU_SHADOWS_COARSE` | 1 | The drop shadows' darkening only near a shadow; 0: over the whole boxes of their characters |
| `RAC1_WIIU_AHEAD` | 127 | What of a level is read and made ready before it is needed (`game/wiiu_ahead.h`, a bit each); 0: nothing |
| `RAC1_WIIU_WATCH` | saver | The size a friend's shared screen is asked for, for the GamePad (NETWORK.md); `low`, `medium`: larger |
| `RAC1_WIIU_JOIN_PAGES` | 1 | Joining a 0.9.x PC, the pages the console has from its own disc are not sent (NETWORK.md) |
| `RAC1_WIIU_EXIT_GUARD` | 25 | Seconds after which an end that never comes is told in `exit.txt` |
| `RAC1_WIIU_EXIT_RESTART` | 1 | ... and the console restarted |
| `RAC1_WIIU_SLOW` | 1 | Core 2 watched: should its threads have it back late, what may help is tried and told in `slow.txt` (`game/wiiu_slow.cpp`); 0: not watched |
| `RAC1_WIIU_AWAKE` | 0 | What it tries first, a thread of core 2 that never rests, without waiting for a need: 1 always, 2 online |
| `RAC1_WIIU_NAPS` | 0 | Online, the game's thread waits for the others' inputs asleep (1), not on the clock |
| `RAC1_WIIU_STUCK` | 6 | Seconds without a frame after which every thread is told on the log; 0: never |
| `RAC1_WIIU_STUCK_RESTART` | 0 | Seconds without a frame after which the console is restarted; 0: never |
| `RAC1_STREAM_ASYNC`, `RAC1_IOP_STATE_ONLY` | on | Music and voices read by a thread of their own; the game's own sound processor kept in state only |

To measure and to test:

| Setting | |
| --- | --- |
| `RAC1_WIIU_FLIPS=1` | How long each picture stayed on the television, told at the end; costs nothing |
| `RAC1_WIIU_TIMING=1`, `RAC1_WIIU_GPU_TIME=1` | The threads' and the GPU's times on the log. They cost milliseconds: never with a speed to be believed |
| `RAC1_WIIU_GPU_OVER=<ms>` | With the GPU's times on, a line for each picture that took it that long, pass by pass |
| `RAC1_WIIU_LOG_TO=<address>` | The log sent to that machine alone and again when the socket is full: without it, it goes to the whole network and a test that writes much loses lines |
| `RAC1_WIIU_AUDIO_STATS=1` | The sound's gaps, and the least it had left to play |
| `RAC1_WIIU_AUDIO_LOG=1` | ... and whoever kept the system's mixer waiting |
| `RAC1_WIIU_MEM_PROBE=1` | The free memory, its largest piece and how far each thread's stack was used, at every level |
| `RAC1_STALL_LOG=<ms>`, `RAC1_LOAD_PROF=1` | Pictures that took longer; what a load was made of |
| `RAC1_WIIU_PMC=1` | With the times, the cores' own counters by zone |
| `RAC1_WIIU_TOUR=<first frame>:<frames a stop>:<stops>` | The hero put at places all over the level, one after the other |
| `RAC1_WIIU_SHOT=<frame>,...` | Pictures to `shot_<frame>.ppm`; `RAC1_WIIU_SHOT_HALF=1` at half the size, `RAC1_WIIU_SHOT_PAD=1` the GamePad's too |
| `RAC1_WIIU_PAD_TAPS=<frame>:tap:<x>,<y>;<frame>:type:<text>` | A finger on the GamePad's chat |
| `RAC1_WIIU_WATCHDOG=<seconds>` | Where the game's thread is, every so often |
| `RAC1_WIIU_SLOW_FAKE=<seconds>:<1 to 4>` | A lateness of core 2 made up after so long, and what puts it right (4: nothing); `RAC1_WIIU_SLOW_RESTART=1` a restart then |
| `RAC1_WIIU_EXIT_LOG=1` | Every end told in `exit.txt`, step by step |
