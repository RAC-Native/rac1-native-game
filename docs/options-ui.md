# HD Menus

The title and pause menus share the Options grid and the five Controls links. The current disc's list still owns every action. A visual index maps to its original 12-byte entry, keeping the help, picture and action indices in sync. The grids are on by default; Options > Display > **HD Menus** switches between the HD presentation and the original lists after a restart. The setting is this machine's (`grid_menus` in graphics_options.txt), outside the save. Until 2026-12-20 it was Advanced's row 17, off by default: that file's `grid_menus` line is ignored now, so everyone starts on the grids.

## Shared actions and terminology

The same switch is called HD Menus, Menus HD, HD-Menüs, Menús HD and Menu HD in RAC1, RAC2 and RAC3. The setting is independent of the window size and render scale. The key on disk remains `grid_menus`. A missing value enables HD. Existing choices of 0 and 1 still work. In a shared session the same rule as the Options grid applies (see below).

Cross opens links, changes values, detects a controller or assigns a binding. The prompt follows the selected control. Keyboard prompts use the player's first current binding for each action. Triangle goes back one level. In pause, Start resumes play. On Style, L1 and R1 change tabs. The mouse can click the legend and the value arrows. The game's own list handlers still apply settings, scroll the window and request a restart when necessary.

## Pages

- Title uses nine entries by default. Camera stays in pause, where its game widget exists. Bug Fixes stays directly accessible. Mods adds a fourth row when installed. Updates also remains reachable from the root and goes back to the page that opened it.
- Pause preserves the original extra actions, including Save, Load and Quit. Its thirteen entries, including Multiplayer, use fifteen slots with title and legend.
- Gameplay uses the existing per-game setting bytes. On title it has its own widget and list in the spare part of ADV at 0xf0800 through 0xf0a0f. Game Version holds the global rows. No save format, engine pin or input mapping has changed.
- Controls shows Controller, Style, Buttons, Mouse and Feedback (Vibrazione in Italian, as in RAC2 and RAC3). The current host supplies the chosen controller, device, bindings, rebinding status and mouse settings. Buttons scrolls ten rows at a time, keeping the device selector and reset in the same list. Adaptive triggers appear only when the existing host detects support.
- Style displays Modern, Third Person and Lock-Strafe, the mode of R&C 3 and Deadlocked ([Advanced](advanced.md)). The tabs are stored aiming values 1 or 2, 0 and 3: Modern's View row, Over the shoulder or Centred, is 1 or 2, its Aim distance goes from 2.5 to 6.0 by halves (Centred: from -0.5 to +3.0 off the follow camera's), its Side offset, over the shoulder alone, from 0.00 to 1.20, and its Aim height from -0.5 to +1.5 by tenths. Lock-Strafe has Buttons, Rotation speed (by fours, 0 to 64), Up/Down, Left/Right, Aim assist and Movement. Up/Down, Left/Right and their values are the disc's own words. Tab names follow the official short forms of R&C 3's Camera Mode (Italian "3a persona"). Left/right on the tabs or L1/R1 changes style immediately. Down enters Movement. Original movement disables modern aiming in the base branch, so Modern and Lock-Strafe cycle between Strafing and RAC 3. Third Person allows all three.

- Display and Graphics use the same metal frame, a scrolling list, a position counter, help and the current actions. A short scale marks continuous values. With Original graphics, only the mode switch is available, so it gets a single centred tile. The native widget handles selection. Under HD Menus Off the original widgets draw their own rows and explanations.
- Weapons, Gadgets, Items, the Quick Select editor and the in-game ring use newly drawn icons. The focused silhouette lights up yellow. The editor keeps the destination cursor on the ring while the selected source is lit in the grid. A gold rim identifies an upgraded weapon and a green check identifies an equipped item when the game requests that variant.

## Equipment art

The original vector drawings and their exporter live in [tools/equipment_icons.html](../tools/equipment_icons.html). Open it locally in Chromium to preview the silhouettes and save `src/game/render/equipment_masks.inc` after edits. Each mask is 128 × 128. Each 16-bit word stores a run length in the high byte and coverage in the low byte. The compiler checks the length of every mask. Item IDs map directly to cells. Goodies start at 40. Unsupported and special frames keep the disc texture. No external icon pack is required.

When an icon is emitted, the game thread records the sprite's DMA tag with its visual state. The original packets stay intact. The notes move with the current chain to the MRP worker, which tints each variant on first use. Both the pause menu and gameplay begin a new list of notes. The GS reference path, chain comparison mode and classic menus use the original textures.

## Geometry and animation

The menu draws in the existing GS surface, 512 units across, with a 416-high working area vertically centred in the actual screen height. Convert a GS rectangle to the design canvas by multiplying x and width by 640/512, then y (including the vertical offset) and height by 448/screen height. The renderer handles output scaling. A framebuffer-dependent margin adds up to 14 units of horizontal room to each grid column. The grid remains inside the central 4:3 viewport.

See `src/game/enhance/options_ui.hpp` for the responsive layout and directional navigation. `options_ui.cpp` uses the game font, sounds and highlight function. The metal rim uses flat GS rectangles. `pause_menu_draw.cpp` shares the actual panel surface pass for glints, interference and scanlines. The icon masks are original. No game screenshots or new game textures are shipped.

Stock pages keep their 3D panel animation. When entering the new grid the menu samples projected panel bounds halfway through the native 12-frame flight, then interpolates the extra boxes into place. On exit the boxes converge before the stock animation resumes. New subpages use 12 frames of interpolated screen rectangles with a depth scale. This is an approximation of the native movement. Special-purpose frame models and final Style preview art remain open.

## Verification

Build with `RAC1_UNIT_TESTS=ON` and run `ctest --test-dir build --output-on-failure`. The layout test checks containment, reachability and overlaps for 1 to 15 destinations across the whole margin range.

For visual checks use private config and card directories. Headless checks require `RAC1_HEADLESS=1 RAC1_ADVANCED=1 RAC1_NO_MOVIES=1 RAC1_VIEW_MODE=2`. The grids are on unless the private graphics_options.txt says `grid_menus 0`. Set `RAC1_WINDOW` for each output size. These input scripts use the US data set, no mods, and the default title order.

| Path | Environment | Expected result |
|---|---|---|
| Title | `RAC1_BOOT=1 RAC1_TITLE_WAIT=5 RAC1_SIM_INPUT=title:dddxxdxl RAC1_FRAMES=480` | Options, Controls, Style, Modern |
| Pause | `RAC1_BOOT=0 RAC1_MENU_AT=255 RAC1_SIM_INPUT=menu:uxxdx2 RAC1_FRAMES=525` | Pause, Options, Controls, Style, next tab |
| Return | `RAC1_BOOT=1 RAC1_TITLE_WAIT=5 RAC1_SIM_INPUT=title:dddxddrxt RAC1_FRAMES=520` | Updates returns to its grid tile |

A real pad is needed to validate controller discovery, rumble and adaptive trigger feedback. The keyboard and mouse bindings still use the host's pad abstraction. The mouse works in the grids as in every menu: [The mouse in the menus](menu-mouse.md).

### Equipment and Display

Use identical private settings with `grid_menus 1` and `grid_menus 0` for the two presentations. On Veldin, set `RAC1_LEVEL=0 RAC1_GIVE_FRAME=60 RAC1_GIVE_ITEMS=0xa,0xc,0xf,0xb,0xd,0x10,0x13,0x11`.

- With `RAC1_SIM_INPUT="seq:90+4:st;130-235:t;150-190:ly=-1;194-235:lx=1;255+4:st;365+4:x;480+4:r"`, inspect frames 180, 218, 435 and 510. Compare the RAM hashes with a reference build at the same setting and the classic captures pixel for pixel.
- With `RAC1_MENU_AT=255 RAC1_SIM_INPUT=menu:ux..rrx..ddddddddddddddd`, check Options, Display and the last row in all five languages. Move either way on the value, restart, and check both the menu and the in-game wheel.

## Short Triangle press

The global Tap Triangle row on the title screen (Advanced, or Game Version with the grid)
selects Off, 2 or 3. In advanced_options.txt these are `quick_tap 0`, `quick_tap 1` and
`quick_tap 2` respectively. This is separate from the number of Quick Select rings.
Off keeps the original immediate wheel and double press. With the option on, release before
nine scaled ticks to cycle recent equipment, or hold to open the existing wheel. The active
item counts toward the limit. Until a second item is equipped there is no alternate.
Manual changes promote a new item. A quick switch rotates the list on observed equip.
History resets on overlay install and does not enter a save.

Both hero controllers make this decision at the existing wheel request so other uses of
Triangle retain the raw press. Single player only: the tap history is one per machine, so with
more players on (net play, split screen) the row has no effect (`mp::players_on()` in advanced.cpp).
A per hero history in the players' state would lift that.

## With more players

The grids are in every pause menu with more players too (from 2026-12-20, as in R&C 2 and 3): a split
screen's views, a room's player's own menu and the shared menus of Co-op. Their state (`options_ui_menu_state`)
is each menu's, kept with our other pages' (players.cpp `kMenuStates`, room_menu.cpp), and starts again at each
menu's opening (`menu_open` → `advanced_menu_install` → `options_ui::reset`). Whether they are on is a byte of the
EE's memory (advanced.cpp `GRID`, 0xf000f), written from Options > Display at each install while the game is played
alone: with more players it stays as it was when they joined, so online every machine has the host's (a guest has it
from the state transfer) and a shared menu runs the same everywhere. The mouse stays off in the menus with more
players, as before (menu_pointer.cpp).

## Pause rendering regression check

In an isolated English profile with HD Menus on, use the OpenGL renderer at 640x480,
boot 0, the modern view, `RAC1_MENU_AT=255` and `RAC1_SIM_INPUT=menu:uxxd`.
Record frames 430 and 431 with `RAC1_SKIP_DBG=1 RAC1_CHAIN_LOG=1`. The middle of
“Style” should remain visible on both frames. Check the crop at (190,178), 90 by 26
pixels. Before the fix a moby upload range survived a frame with no moby pass.
Reusing one of the two DMA buffers then dropped two glyphs on alternate frames.
Replaying an actual previous chain still uses the saved ranges after checking its hash.
