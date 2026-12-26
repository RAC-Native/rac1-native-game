# Status

*State as of November 2026.*

**Every planet of the game is ported (0.3.0), and almost all of its code (0.4.0).** Milestone 1, the
game complete up to Umbris, was reached first (Veldin, Novalis, Aridia, Kerwan, Eudora, Rilgar,
Blarg / Nebula G34 and Umbris; see [Roadmap](roadmap.md)); Batalia, Gaspar and Orxon followed in
0.2.0, and the rest of the game, from Pokitaru to the Veldin finale, the credits and the end menu, in
0.3.0. 0.4.0 fixes the bugs reported on 0.3.0 (see the [Changelog](../CHANGELOG.md)), and of the code
the game runs, one function is left to port (see the [Port inventory](port-inventory.md)). The
whole game has been played through to the end on 0.4.0 (Linux), and the start of a New Game+
checked; the planets after Orxon have had one full playthrough so far, so expect some bugs and
glitches there; the port as a whole still needs polishing. 0.5.0 added the launcher for Windows and
Linux, a Vulkan renderer (opt-in, experimental then), a widescreen HUD option, a reworked modern
lighting, 5.1 / 7.1 sound and a faster game update. Windows is no longer experimental: players have
played through the game on it. 0.6.0 (see the [Changelog](../CHANGELOG.md#060)) has the native
renderer draw the whole game itself, the HUD and menus and the levels' water, lava and sand seas
included, with the GS replica no longer running beside it; the setup extracts the whole disc, and
the game reads those files instead of the image. It adds emissive surfaces, surface materials
(Surface Detail), the mobys lit by the point lights and new level suns from Anya-Thoughtmane's
lighting passes (#90, #101, #102, #110), optional ambient particles, the Vendor's Buy All Ammo
option, the game's update on a thread of its own beside the drawing (about a fifth less per game
frame) and less GPU time, the setup on the Steam Deck, Bazzite and other immutable Linux systems
(#108), `progress.json` for the RAC Native launcher (#107), and fixes (#104, #112); it has been
playtested on Linux. 0.7.0 (see the [Changelog](../CHANGELOG.md#070)) runs from the European
Platinum disc (PAL 2.00) too (#64, #127); the setup finds the disc images in `assets/iso/` by itself,
and other releases' discs can be added as data discs (the Japanese voices, the later discs'
corrected texts). It adds optional rows for the later build's own fixes (1.02 Fixes, 1.02 Gameplay)
and for Cut Content (Kerwan's citizens, Eudora's Transport Ships, #128); reorganised Options
(Display, Graphics with one Original / Enhanced switch and a preset, Language with a voice language
apart from the text); Water Reflections, with ray-traced values on Vulkan; grass, MXAO and
Anya-Thoughtmane's lighting batches 1 to 3 (#102, #120); a direct mouse, the mouse wheel and weapon
cycling (#117, #61), aiming without the zoom (#70), controller vibration with the DualSense's
adaptive triggers (experimental, #10) and Skip Cutscenes; macOS on Apple Silicon with a Metal renderer, a
contributor's port (#116, #119); a cheaper frame; and fixes (#111, #113, #114, #115, #126). The Vulkan
renderer is no longer experimental: it is an optional renderer, OpenGL still the default. 0.7.0
has been playtested on Linux. 0.8.0 (see the [Changelog](../CHANGELOG.md#080)) is the release of mods: a
`mods/` folder with texture and sound swaps and a Mods menu, level mods (new levels the ship flies to) with a native
plugin SDK (ABI 19), and the open engine behind them (sessions, sections and portals, other planets' worlds, bosses,
grind rails, Clank, Giant Clank and the hoverboard), with Daino's Arena as the one complete example (see
[Mods](mods.md) and [The mod SDK](sdk.md)); mods made before 1.0 will very likely break then (#145). Vulkan is the default
renderer, with OpenGL where it cannot start. It adds Anya-Thoughtmane's lighting batch 4, a frame 17 to 41 % shorter at the
default 4:3 and a cheaper widened view, Quick Select Rings, a Bug Fixes page, movie subtitles, a high precision sound
mix, Graphics: Enhanced with the original's lighting (#138), and fixes (#82, #129, #131, #132, #136, #137, #140, #141,
#142, #144).

Every planet of the milestone has its own classes ported and proved against the original code, and
runs on its own overlay. The gaps that remain on them are listed below as **known issues**; they are
bugs to fix, not missing parts of the milestone.

## Level names

The code and the game's data name the levels by their folder on the disc (`levels/<n>_<name>`),
and some of those names differ from the planet or location the player sees in the game. This table
is the one place that maps them; other pages link here.

| Level | Name in the code | Name in the game |
|---|---|---|
| boot module | the boot module (not a level) | The start of the game: intro movie, title screen, main menu, New Game, story cards |
| 0 | Veldin (tutorial) | Veldin |
| 1 | Novalis | Novalis |
| 2 | Aridia | Aridia |
| 3 | Kerwan | Kerwan (its city is called Metropolis) |
| 4 | Eudora | Eudora |
| 5 | Rilgar | Rilgar (its city is Blackwater City, where the hoverboard race is) |
| 6 | Nebula G34 | Blarg's station in the Nebula G34 galaxy |
| 7 | Umbris | Umbris |
| 8 | Batalia | Batalia |
| 9 | Gaspar | Gaspar |
| 10 | Orxon | Orxon |
| 11 | Pokitaru | Pokitaru |
| 12 | Hoven | Hoven |
| 13 | Oltanis Orbit | Gemlik Base |
| 14 | Oltanis | Oltanis |
| 15 | Quartu | Quartu |
| 16 | Kalebo III | Kalebo III |
| 17 | Veldin Orbit | Drek's fleet |
| 18 | Veldin, the finale | Veldin, the return at the end of the game (called "Veldin II" in some notes; unverified) |

The rest of this page uses the in-game name first and the code's name in brackets where they differ.

## The planets

Levels 0 to 7 are Milestone 1, and the whole milestone has been played through from Veldin to Umbris (included): apart from a few small bugs and glitches it plays without major problems. Batalia, Gaspar and Orxon (0.2.0) have been played through too.

> **The planets after Orxon (0.3.0; played through for 0.4.0):** Pokitaru, Hoven, Gemlik Base, Oltanis, Quartu, Kalebo III, Drek's fleet and the Veldin finale have their own code ported and proved against the original, and automated runs on each of them reach no unported code of the level. The crashes reported on 0.3.0 (under water on Quartu, Kalebo III's landing scene) are fixed in 0.4.0, and the whole game has been played through by hand to the end on 0.4.0 (Linux), the start of a New Game+ included. It is one playthrough so far, so expect some bugs and glitches. Bug reports are welcome.

Every one of the game's 19 levels (0 to 18) loads and runs on its own overlay (the level's own build of the
engine, see [Architecture](architecture.md#per-level-overlays-and-the-ov-macros)), without crashing,
in automated runs that idle, walk and attack. What differs from planet to planet is how much of its
own code is ported. Code that is not ported yet is a `TODO_PORT` stub: it logs once and does
nothing, so an object whose class is not ported stands still or does not appear.

| # | Planet | State | Known gaps |
|---|---|---|---|
| 0 | Veldin | Complete: boot, intro movie, title screen, the opening, the tutorial and the ending movie to Novalis. | |
| 1 | Novalis | Complete. | |
| 2 | Aridia | Complete. | |
| 3 | Kerwan | Complete. | |
| 4 | Eudora | Complete. | |
| 5 | Rilgar | Complete, including the hoverboard race. | |
| 6 | Nebula G34 (Blarg's station; see [names](#level-names)) | Complete, including the boss fight. | |
| 7 | Umbris | Complete, including the Snagglebeast. | |
| 8 | Batalia | Ported: its own classes and their draw callbacks (the turret's sights and radars, the Trespasser puzzle, the Sandmouse), the rain, the Metal Detector's HUD element. Its exits (the Commando to Orxon, the deserter to Gaspar, the ship) reached in automated runs. Played through. | The turret challenge has not been won in an automated run. A few of its classes are never placed on the level, so the original could not be compared with them. |
| 9 | Gaspar | Its own classes ported, with their draw callbacks (the lava's animated texture, the background ships' glows, the Visibomb's static) and the Pilot's Helmet pickup. Played through. | |
| 10 | Orxon | Its own classes ported, with their draw callbacks: Clank's section, and Ratchet's part once he has the O2 mask. Played through. | |
| 11 | Pokitaru | Its own classes, hero code, sound emitters and camera hook ported; the weapons and gadgets fire there without unported code; the PDA's call of the vendor screens (hero item 0x20) is no longer a stub there. Played through (also by a tester on 0.3.0, #48). | The Jet Fighter section and the Thruster-Pack lock have not been reached in an automated run. A few of its classes are never placed on the level, so the original could not be compared with them. |
| 12 | Hoven | Its own classes (with their draw callbacks), its own build of the hero code, sound emitters, camera hook and class hooks ported. No unported code of its own met in automated runs next to each of its classes. Played through (also by a tester on 0.3.0, #48). | A few of its classes are never placed on the level, so the original could not be compared with them. |
| 13 | Gemlik Base (code: Oltanis Orbit) | Its own code ported: its 60 classes with their draw callbacks, Qwark's space fight (the player's ship, Qwark's ship and his health bar), camera type 0x13, its sound emitter, the camera mode hook, class 63's carry hooks; particle type 0x44 (shared, the ship's engines). Played through (also by a tester on 0.3.0, #48). | Qwark has not been beaten in an automated run (the fight runs; no scripted run aimed the ship's lasers at him). |
| 14 | Oltanis | Its own code ported: its own build of the hero controller (24 functions, with the RAC 3 movement hook points), its 59 classes with their draw callbacks, camera types 0x13 / 0x14 / 0x15, four sound emitter types, the camera mode hook, class 252's carry hooks, the arrival scene's extras. Played through (also by a tester on 0.3.0, #48). | Not played through end to end in an automated run yet. |
| 15 | Quartu | Its own code ported: its own build of the hero controller (with the RAC 3 movement options), its classes and the callbacks they install (the draw callbacks among them), its camera types, sound emitters and class hooks, and particle type 0x47 (shared: the drek-veldin work's port, also proved on Quartu's copy). Giant Clank's section played in automated runs. Played through for 0.4.0. | A few of its classes are not placed on the level (spawned by others or by scenes): proved on mobys the check spawns. |
| 16 | Kalebo III | Its own code ported: its own build of the hero controller (the hoverboard's, with the RAC 3 movement options), its classes and the callbacks they install, its camera types, sound emitters and class hooks. The hoverboard race and the Gadgetron headquarters reached in automated runs. Played through for 0.4.0. | The race has not been finished in an automated run. |
| 17 | Drek's fleet (code: Veldin Orbit) | Ported: its own build of the hero's code (12 functions), its own classes (59) with their draw callbacks, its camera type, sound emitter, class hooks and camera hook; generated from the disc; proved by the oracle (batches 260, 261, 271 and the hero batches 44 .. 55). Played through for 0.4.0. | |
| 18 | Veldin, the finale | Ported: its own build of the hero's code (26 functions), its own classes (51) with their draw callbacks, its camera type, sound emitters, class hooks and camera hook, the final boss (Drek's robot) and its health bar; the end of the game: the credits, the last movie and the menu after them (new game with the weapons and bolts kept, or back to before the fight). Generated from the disc; proved by the oracle (batches 270, 261, 271 and the hero batches 44 .. 55). Played through for 0.4.0. | The fight itself has only been reached by setting the boss's state in automated runs. |

### Fixed since the first playtest

- RAC 3 movement (Advanced): the wrench can no longer be thrown again before it is back in Ratchet's hand.

- The flight between planets: the loading screen shows the ship flying through space to the next
  planet, then the planet and its name (it was a dark screen with only the sound).
- The pause menu's 3D models: Ratchet holding the selected weapon or gadget, and the item models on
  the menus' pages, are drawn.
- The Trespasser puzzle (Aridia, Eudora) is drawn, takes its input and can be solved.
- The Suck Cannon pulls enemies in and stores them as ammo, on every level.
- Objects whose drawing the port had skipped are drawn: the Visibomb's out-of-range static, the
  Sandmouse's glows and the Thruster-Pack's jets.
- In widescreen, effects such as the ship's canopy glass and the glows no longer drift sideways as
  the camera turns.
- The Advanced page's movement options (RAC 3 movement, the strafe, modern aiming) now work fully on
  every level, including those with their own build of the hero's code.
- Cutscene subtitles are drawn when Options > Subtitles is on, in every language the disc carries.
- Clank's Gadgebot command menu (the ring opened with triangle while playing as Clank) is drawn and
  its commands reach the Gadgebots, on Nebula G34 and Orxon.

## Engine and PC features

| Area | State |
|---|---|
| Boot, intro movie, title screen, main menu, New Game and the story cards and movies to Veldin | Ported. |
| Quit Game (the pause menu's Options): back to the title screen and its main menu, as the original (the boot module read back from the disc, without the intro movie) | Ported; playtested. |
| Memory card, save and load, the save on planet change | Works, but may still change: the save files' format, location and size have not been checked by hand yet. See [Saves](saves.md). |
| Pause menu (with its 3D models), HUD, Vendor, the ship's planet menu, the loading screen's flight | Ported. Known issue: the planet menu's information panels draw empty. |
| Sound and music (989snd), dialogue streams, movies; 5.1 and 7.1 output | Working; see [Audio](audio.md). The sound mirror keeps music and sounds playing through loads, on by default (`RAC1_IOP_MIRROR=0` turns it off; see [Decisions](decisions.md#13-the-iops-sound-runs-twice)). |
| Rendering (the MRP) | The default renderer; it draws the whole game itself: all of the 3D in play, the levels' water, lava and sand seas included, and the 2D (HUD, text, menus, fades), with the GS replica no longer running beside it (it stays the faithful reference, `RAC1_MRP=0`); see [Rendering](rendering.md). |
| The Vulkan renderer (Options > Display > Renderer) | The default since 0.8.0 (OpenGL until 0.7.x): the same picture as OpenGL, which takes over when Vulkan cannot start and stays a choice in the row; see [Vulkan](vulkan.md). |
| Modern lighting and the graphics additions (Options > Graphics: Enhanced) | Working, optional, off by default (Graphics: Original); with surface materials (Surface Detail), emissive surfaces, water reflections and grass; see [Lighting](lighting.md) and [Materials](materials.md). |
| Water Reflections Medium (RT) and High (RT) | New, optional; they need the Vulkan renderer on a GPU with ray queries; measured on one GPU so far; see [Rendering](rendering.md#water-reflections-medium-rt). |
| Ambient particles (optional) | Working, off by default, on seven levels; see [Ambient particles](particles.md). |
| Options > Display (including Texture Detail and the widescreen HUD), Graphics (one Original / Enhanced switch and a preset over every addition), Controls, Advanced; New Game's Original / Modern choice and graphics preset | Implemented, known issues may remain; see [Settings](settings.md). |
| Data discs (found in `assets/iso/`, or `--data-iso`): the Japanese disc's voices beside the game's disc, and a voice language apart from the text (Options > Language > Voice); the later discs' corrected texts | New, experimental; the Japanese efforts of Ratchet only partly checked. Known issue: with the Japanese voices the intro movie's sound is out of sync (the Japanese disc's movie sound over the North American picture: later sound heard early, and the sound ends before the picture); minor, being fixed. See [Setup](setup.md#data-discs) and [Settings](settings.md). |
| Advanced: Corrected Texts, 1.02 Fixes, 1.02 Gameplay, Cut Content (main menu, global); Quick Select Rings and the Bug Fixes page (new in 0.8.0) | New, off by default; 1.02 Fixes is a first batch of the later build's fixes; see [Advanced options](advanced.md). |
| Keyboard, mouse and controller mapping, remapping in Options > Controls | Implemented, known issues may remain; see [Input](input.md). |
| Debug tools behind `--debug-tools` (with the Profiler and Unlocks tabs) | Implemented; see [Settings](settings.md#debug-tools). |
| The launcher (Windows and Linux x86-64): install, update, play, saves | New in 0.5.0; on the Steam Deck, Bazzite and other immutable Linux systems it builds the game in a container (new in 0.6.0); Settings > Disc images lists the disc images and what each one is for (new in 0.7.0); see [The launcher](launcher.md). |
| Mods: a `mods/` folder (disc file and texture replacement), level mods, native plugins (the mod SDK, ABI 19; ABI 20 on `dev`) and the open engine behind them | New in 0.8.0, experimental; Daino's Arena (`examples/night-arena`) is the one complete example. The SDK will change with 1.0: mods made before it will very likely break (#145). See [Mods](mods.md), [The mod SDK](sdk.md), [The open engine](open-engine.md). |
| The shared engine (`dev` only, not the 0.8.x releases) | The platform, profiler, job pool, Vulkan device, pad, audio limiter and the PS2 runtime (`rac::ps2`) come from rac-engine, the submodule `engine/`; the editor's edit mode (`rac::edit`) and the mods' file system (`rac::content`) too. See [The shared engine](engine.md). |

## Not done yet

- **Playtesting and polishing the second half of the game.** Every level's own code is ported and
  the game has been played through to the end once; the planets after Orxon need more playthroughs.
- **The code left to port.** Every level still reaches a few `TODO_PORT` stubs that are not its
  own code: some kernel and DMA calls the host does not need. The [Port inventory](port-inventory.md)
  (generated by `tools/inventory/port_inventory.py` from the call graph of the disc's code and a
  headless tour) counts about 4,250 unique functions behind the 43,500 copies of the boot module and
  the 19 overlays: all but one of those the game can reach are ported, replaced by host code on
  purpose (hardware, DMA, the movie library) or debug features (the one left is the boot module's
  copy of a help page's focus-in, to review). About 200 unique functions are not connected to anything
  (cut content and dead code), listed there too.
- **The renderer's limits.** The native renderer draws the whole game, the 2D included; the level's
  baked shadow meshes are still cut at the sides of a widened view, and the mobys' flattened shadow
  meshes are not drawn yet (see [Rendering](rendering.md#limits)).
- **One approximation kept on purpose.** With the modern lighting, the world's second alpha-tested pass skips the
  pixels its first pass drew, for about 0.5 to 1.5 ms of GPU a frame; a few single pixels on foliage differ. It stays on
  until it shows worse effects (see [Performance](performance.md#gpu-round-3)).
- **Widescreen menus.** Options > Display > HUD spreads the HUD over a widened view; the menus, the
  pause screen and the Vendor stay 4:3 in the middle (see [Settings](settings.md#display)).
- **Platforms.** Linux x86-64; Windows x86-64; macOS on Apple Silicon, with a Metal renderer, built
  from the source (a contributor's port, #116, #119; no launcher; see [Metal](metal.md) and
  [Platforms](platforms.md)). A port to ARM64 and Android is in progress on the `port/android`
  branch (#78); the CI has a Linux ARM64 job, not blocking yet. A Vulkan renderer is in,
  optional ([Vulkan](vulkan.md)); Direct3D may come later.
- **Regions.** The North American disc (`SCUS-97199`) is the reference. The European PAL disc
  (`SCES-50916`) can now be used on its own, through its region table: the setup, the generated code
  and the game run from it, in the PAL game's 60 Hz mode. The Platinum re-release (version 2.00, a later
  build) is supported as the game's disc too, through its own table (#64, #127); its changed functions run
  the North American port, with the 1.02 rows' fixes as on the other discs (some taken there whatever the row). The Japanese disc is not a game's disc yet, only a data disc. Still to do
  for PAL: the functions the PAL build changed run as the North American port, unless a 1.02 row ports the change; the 50 Hz mode; the
  levels after Umbris have not been tried. See [Setup](setup.md#the-european-pal-disc).
