# The Wii U port: where it stands

28 December 2026. `dev` merged up to bcf027ff (PRs 318 and 311), rac-engine v0.1.33.

The single player runs on the console at 1080p with the original game's picture; the GamePad shows the TV's. Online play works with a PC,
with the chat on the GamePad. The update runs on core 2, the drawing on core 1, the display chain's reader, the world's preparation and the sound
on core 0.

## Speed

Frames a second on the console. "Now" is a tour of the level (`RAC1_WIIU_TOUR=820:150:14`): fourteen places all over it, 150 frames in each, counted
at the television's own refreshes (`RAC1_WIIU_FLIPS=1`). "25 December" is the port before this work, from the landing on for 1,100 frames.

| Level | 25 December | Now | Now, the slowest place |
| --- | ---: | ---: | ---: |
| Veldin | 45 | 59.9 | 58.4 |
| Novalis | 29 | 60.0 | 60.0 |
| Aridia | 21 | 60.0 | 60.0 |
| Kerwan | 26 | 59.8 | 58.9 |
| Eudora | 27 | 59.9 | 58.8 |
| Rilgar | 29 | 59.7 | 58.0 |
| Blarg | 18 | 59.8 | 58.4 |
| Umbris | 29 | 60.0 | 60.0 |
| Batalia | 23 | 59.3 | 56.0 |
| Gaspar | 17 | 59.9 | 59.6 |
| Orxon | 27 | 60.0 | 59.6 |
| Pokitaru | 29 | 60.0 | 60.0 |
| Hoven | 28 | 59.8 | 58.8 |
| Gemlik | 34 | 59.9 | 59.6 |
| Oltanis | 28 | 59.9 | 59.6 |
| Quartu | 19 | 60.0 | 60.0 |
| Kalebo III | 24 | 59.9 | 58.7 |
| Flotta | 33 | 59.9 | 59.2 |
| Veldin 2 | 24 | 57.9 | 38.7 |
| **Mean** | **26** | **59.8** | |

The second Veldin's first place is the one that stands out: many of the level's characters move there at once.

## What came with `dev`

Everything up to bcf027ff: the title with Multiplayer, the options as a grid, the new font, the pause menu and its Weapons page with
their 3D models, the new game's version choice, Ratchet's skins, the game speed, the mods (Daino's Arena, its sections streamed in),
every fix of the game and of the online play.

## What stays out

| What | Why |
| --- | --- |
| Reactive water, leather, glass, metals, Ratchet's fur, the lamps' shadows, light per pixel | Written for the PC's renderers; they would cost frames |
| The Graphics page and the new game's graphics level | They only switch the above |
| FXAA | No GX2 version |
| The Mouse page | No mouse |
| Updates | The build is copied to the SD card by hand |
| 5.1 and 7.1 sound | The port's output is stereo |
| Shared screens, the players' tiles beside the chat | NETWORK.md says what a shared screen would cost |
| Crash reports | They use functions of a desktop system |

## What it uses of the engine

The world is drawn by the engine's native renderer on its GX2 device (`RAC1_NATIVE_WORLD=draw`). What is small in the picture is drawn in
plainer shapes made from its own mesh, half a pixel from it at most (`RAC1_NATIVE_GX2_STEPS`, hundredths of a pixel; 0: every thing as it
is). The EE's memory is reached without a call (`RAC1_WIIU_EE_DIRECT`), the sound's tick runs on a thread of its own, and the threads that
read the files on a core of choice.

## Changes outside `ports/wiiu`

Under `#if defined(__WIIU__)` or `RAC1_WIIU_VIEW` (GUARDED.md): the PC compiles what `dev` has.

## What is left

- **Crowded places.** Where many of a level's characters move at once the game's own step takes about 12 ms: the second Veldin's first
  place runs at about 39 frames a second. There the processor is what is slow, not the drawing.
- **Two players online**: in step with a PC, at 29 to 43 frames a second (NETWORK.md).
- A Classic Controller has no stick clicks: its map leaves L3 and R3 out; to try with a real one.
- The title's *Load* page runs at about 52 frames a second.
- Split screen.
