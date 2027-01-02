# The Wii U port: where it stands

2 January 2027. `dev` merged up to bc6c867b, rac-engine v0.1.38.

The single player runs on the console at 1080p with the original game's picture, from an American disc or a European one; the GamePad shows the TV's.
Online play works with a PC, with the chat on the GamePad. The update runs on core 2, the drawing on core 1, the display chain's reader, the world's
preparation and the sound on core 0.

Multiplayer > Local starts two players on the TV, side by side or top and bottom: the game at its own speed, 24 to 30 pictures a second (SPLIT.md, which
also says who gets which controller).

The first start is in the language of the console's System Settings, until the player chooses one, and a saved game carries the console's date and time.

## Speed

Frames a second on the console. "Now" is a tour of the level (`RAC1_WIIU_TOUR=820:150:14`): fourteen places all over it, 150 frames in each, counted
at the television's own refreshes (`RAC1_WIIU_FLIPS=1`). "25 December" is the port before this work, from the landing on for 1,100 frames.

| Level | 25 December | Now | Now, the slowest place |
| --- | ---: | ---: | ---: |
| Veldin | 45 | 60.0 | 60.0 |
| Novalis | 29 | 60.0 | 60.0 |
| Aridia | 21 | 60.0 | 60.0 |
| Kerwan | 26 | 60.0 | 59.6 |
| Eudora | 27 | 60.0 | 59.1 |
| Rilgar | 29 | 60.0 | 59.1 |
| Blarg | 18 | 60.0 | 59.6 |
| Umbris | 29 | 60.0 | 59.6 |
| Batalia | 23 | 60.0 | 60.0 |
| Gaspar | 17 | 60.0 | 60.0 |
| Orxon | 27 | 60.0 | 60.0 |
| Pokitaru | 29 | 60.0 | 60.0 |
| Hoven | 28 | 60.0 | 59.6 |
| Gemlik | 34 | 59.9 | 59.2 |
| Oltanis | 28 | 60.0 | 59.6 |
| Quartu | 19 | 59.9 | 58.8 |
| Kalebo III | 24 | 60.0 | 60.0 |
| Flotta | 33 | 60.0 | 60.0 |
| Veldin 2 | 24 | 60.0 | 60.0 |
| **Mean** | **26** | **60.0** | |

These are the tours of 2 January with the game's default options, 259 places. With the Level of Detail at Maximum the nineteen planets are at 59.7 to 60.0,
and so they are with a European disc (59.6 to 60.0). What was slow until 30 December is in PERFORMANCE.md (The last slow places).

A planet's load took 12 seconds, now under 3, from the last picture that moves to the first (PERFORMANCE.md, The loads).

## What came with `dev`

Everything up to bc6c867b: the last translated routines and VU0 programs in native C++, the title with Multiplayer, the options as a grid, the new font, the pause menu and its Weapons page with
their 3D models, the new game's version choice, Ratchet's skins and Clank's (each made when somebody wears it: PERFORMANCE.md) with the colour of his eyes, the
game speed, the mods (Daino's Arena, its sections streamed in), the sound's steps without the mix nobody hears, every fix of the game and of the online play.

## The buttons

The game's texts, messages and menus show the pads' own buttons: A, B, X, Y, L, R, ZL, ZR, plus, minus, the sticks and the D-pad, where the PC shows the
PlayStation's. The pictures are ours (`ports/wiiu/icons`, SVG; `pack.py` makes the strip the build compiles in), and `game/wiiu_buttons.h` says how
they reach the texts: the font's own characters for the buttons, and the words START, SELECT, R1.. that the disc's texts have for the others. A
picture follows Options > Controls > Buttons: jump moved to Y, every "jump" shows Y. That page says what each control does, as the pads have
no Cross and no Triangle, and Help > Controls shows the GamePad. `RAC1_HD_TEXT=0` gives the disc's own font and its PlayStation buttons back.

## What stays out

| What | Why |
| --- | --- |
| Reactive water, leather, glass, metals, Ratchet's fur, the lamps' shadows, light per pixel | Written for the PC's renderers; they would cost frames |
| The Graphics page and the new game's graphics level | They only switch the above |
| Pictures above 60 a second | The television takes 60 |
| FXAA | No GX2 version |
| The Mouse page | No mouse |
| Updates | The build is copied to the SD card by hand |
| 5.1 and 7.1 sound | The port's output is stereo |
| Sharing the console's own screen, the players' tiles beside the chat | Sending costs a third of a core or more; a friend's screen can be watched on the GamePad (NETWORK.md) |
| Crash reports | They use functions of a desktop system |
| PCSX2's texture packs | Written for the PC's renderers; their pictures, looked up by the GS's memory, are more than this memory holds |

## What it uses of the engine

The world is drawn by the engine's native renderer on its GX2 device (`RAC1_NATIVE_WORLD=draw`). What is small in the picture is drawn in
plainer shapes made from its own mesh, half a pixel from it at most (`RAC1_NATIVE_GX2_STEPS`, hundredths of a pixel; 0: every thing as it
is). The EE's memory is reached without a call (`RAC1_WIIU_EE_DIRECT`), the sound's tick runs on a thread of its own, and the threads that
read the files on a core of choice.

## Changes outside `ports/wiiu`

Under `#if defined(__WIIU__)` or `RAC1_WIIU_VIEW` (GUARDED.md): the PC compiles what `dev` has.

## What is left

- **The thick of an explosion.** A cloud or a blast that fills the screen twenty times over takes the graphics chip up to 22 ms a picture: one or two
  pictures in it come late (PERFORMANCE.md, The card's own limit).
- **Online**: in step with a PC, at 59 to 60 pictures a second in play with one and at 58 with two (NETWORK.md, Two players). All the machines take every
  step together: where the console falls behind, the others slow down with it.
- A Classic Controller has no stick clicks: its map leaves L3 and R3 out; to try with a real one.
- The title's *Load* page runs at about 52 frames a second.
- Local: 24 to 29 pictures a second on nine planets, for 30. Real controllers taken away and given back in play, to try.
