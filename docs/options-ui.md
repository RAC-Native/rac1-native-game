# Options and Controls on native/1.0

The title and pause menus share the Options grid and the five Controls links. The current disc's list still owns every action. A visual index maps to its original 12-byte entry, keeping the help, picture and action indices in sync. Enable Grid menus in Advanced on the title screen and restart. The default is off. To revert use Game Version. The setting is global (grid_menus, id 17), outside the save.

## Pages

- Title uses nine entries by default. Camera stays in pause, where its game widget exists. Bug Fixes stays directly accessible. Mods adds a fourth row when installed. Updates also remains reachable from the root and goes back to the page that opened it.
- Pause preserves the original extra actions, including Save, Load and Quit. Its twelve entries plus title and button legend use all fourteen slots.
- Gameplay uses the existing per-game setting bytes. On title it has its own widget and list in the spare part of ADV at 0xf0800 through 0xf0a0f. Game Version holds the global rows. No save format, engine pin or input mapping has changed.
- Controls shows Controller, Style, Buttons, Mouse and Feedback. The current host supplies the chosen controller, device, bindings, rebinding status and mouse settings. Buttons scrolls ten rows at a time, keeping the device selector and reset in the same list. Adaptive triggers appear only when the existing host detects support.
- Style displays Modern, Third Person and Lock-Strafe. These map to stored aiming values 1, 0 and 2. Left/right on the tabs or L1/R1 changes style immediately. Down enters Movement. Original movement disables modern aiming in the base branch, so the two modern styles cycle between Strafing and RAC 3. Third Person allows all three. No additional aim settings are simulated.

## Geometry and animation

The menu draws in the existing GS surface, 512 units across, with a 416-high working area vertically centred in the actual screen height. Convert a GS rectangle to the design canvas by multiplying x and width by 640/512, then y (including the vertical offset) and height by 448/screen height. The renderer handles output scaling. A framebuffer-dependent margin adds up to 14 units of horizontal room to each grid column. The grid remains inside the central 4:3 viewport.

See `src/game/enhance/options_ui.hpp` for the responsive layout and directional navigation. `options_ui.cpp` uses the game font, sounds and highlight function. The metal rim uses flat GS rectangles. `pause_menu_draw.cpp` shares the actual panel surface pass for glints, interference and scanlines. The icon masks are original. No game screenshots or new game textures are shipped.

Stock pages keep their 3D panel animation. When entering the new grid the menu samples projected panel bounds halfway through the native 12-frame flight, then interpolates the extra boxes into place. On exit the boxes converge before the stock animation resumes. New subpages use 12 frames of interpolated screen rectangles with a depth scale. This is an approximation of the native movement. Special-purpose frame models and final Style preview art remain open.

## Verification

Build with `RAC1_UNIT_TESTS=ON` and run `ctest --test-dir build --output-on-failure`. The layout test checks containment, reachability and overlaps for 1 to 15 destinations across the whole margin range.

For visual checks use private config and card directories. Headless checks require `RAC1_HEADLESS=1 RAC1_ADVANCED=1 RAC1_NO_MOVIES=1 RAC1_VIEW_MODE=2`. Use `grid_menus 1` in the private preferences. Set `RAC1_WINDOW` for each output size. These input scripts use the US data set, no mods, and the default title order.

| Path | Environment | Expected result |
|---|---|---|
| Title | `RAC1_BOOT=1 RAC1_TITLE_WAIT=5 RAC1_SIM_INPUT=title:dddxxdxl RAC1_FRAMES=480` | Options, Controls, Style, Modern |
| Pause | `RAC1_BOOT=0 RAC1_MENU_AT=255 RAC1_SIM_INPUT=menu:uxxdx2 RAC1_FRAMES=525` | Pause, Options, Controls, Style, next tab |
| Return | `RAC1_BOOT=1 RAC1_TITLE_WAIT=5 RAC1_SIM_INPUT=title:dddxddrxt RAC1_FRAMES=520` | Updates returns to its grid tile |

A real pad is needed to validate controller discovery, rumble and adaptive trigger feedback. The keyboard and mouse bindings still use the host's pad abstraction. No new mouse hit testing is included.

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
Triangle retain the raw press. Single player only: the tap history and
the grid's state are one per machine, so with more players on (net play, split screen) both
rows have no effect and the menus are the stock lists (`mp::players_on()` in advanced.cpp).
A per hero history in the players' state would lift that.

## HUD accents

Enable HUD accents on the same global page (`hud_accents 1`, default 0).
The stock counters, health orbs, icons and focus animation remain in the HUD draw pass.
Small marks follow the Nanotech orbs, a glint follows the bolt animation, and the ammo
underline turns orange at one fifth capacity. The selected wheel icon has corner marks.
These use the existing GS packet range of each element so the Display HUD width still
controls placement. No files of the game are changed. This is a layout and readability
pass. It does not replace the original sprite art.

## Pause rendering regression check

In an isolated English profile with grid menus on, use the OpenGL renderer at 640x480,
boot 0, the modern view, `RAC1_MENU_AT=255` and `RAC1_SIM_INPUT=menu:uxxd`.
Record frames 430 and 431 with `RAC1_SKIP_DBG=1 RAC1_CHAIN_LOG=1`. The middle of
“Style” should remain visible on both frames. Check the crop at (190,178), 90 by 26
pixels. Before the fix a moby upload range survived a frame with no moby pass.
Reusing one of the two DMA buffers then dropped two glyphs on alternate frames.
Replaying an actual previous chain still uses the saved ranges after checking its hash.
