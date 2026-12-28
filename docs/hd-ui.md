# Scalable text and controller prompts

The modern 2D renderer draws the Oozla TrueType outlines with the first game's own spacing and shading. Each of the three sheets has a common baseline, cap height and scale for its letters and digits. The original bitmap identifies the face and supplies bounds for punctuation and separate accent marks. The game positions each sprite and controls wrapping. The rasterizer compensates for offsets already applied to descenders, so the bowl of a g lines up with an o. Explicit texture replacements take priority.

Build and run `rac1-font-test` to check the three faces at five densities. A synthetic halo around the I exercises the case where the width of the old bitmap includes shadow pixels.

The renderer chooses 2× to 8× the logical sheet size from viewport height, independently of 3D resolution. Resizing across a density boundary releases the previous CPU pages. The Vulkan and OpenGL upload caches see a fresh immutable texture ID per page. Movie subtitles use the same outlines with a 4× sheet, composited into the movie at its own resolution. The reference graphics path still uses the original game sprites.

The 22 Options and Controls symbols and 8 multiplayer symbols live in `icons/options.svg`. On the original flat rectangles, the otherwise unused Q field carries the mask index and first run's offset. The modern renderer substitutes a single alpha-masked sprite. The reference renderer keeps drawing the runs. The multiplayer painter uses the atlas directly. The outlines keep the original focus colours.

Set `RAC1_HD_TEXT=0` before launch to disable these replacements, independently of the HD Menus layout option. This keeps the original font sheets, button pictures and 16×16 tile masks.

## Assets

Rebuild the TTF with `python3 fonts/oozla.py` and fontTools. The two SVG packs use CairoSVG. Run `python3 icons/pack.py` and `python3 icons/options.py` after editing and commit the regenerated data. Both icon scripts accept `--check`. CMake embeds the checked-in assets without requiring a system font or a Python SVG renderer.

## Visual regression

Use separate capture directories, a private config and the same disc, backend and window size. These checks use the PAL data with Italian text. Set ROOT to the repository path.

```sh
export RAC1_ASSETS="$ROOT/assets" RAC1_TESTING=1 RAC1_HEADLESS=1 RAC1_BOOT=0
export RAC1_MODS=0 RAC1_PROGRESS=0 RAC1_LANGUAGE=5 RAC1_BOLTS=123456
export RAC1_WINDOW=5120x1440 RAC1_VIEW_MODE=2 RAC1_HUD=16:9 RAC1_RENDERER=vulkan
RAC1_SIM_INPUT='seq:45+4:st;230+50:l3;295+4:st' RAC1_SHOTS=265 RAC1_FRAMES=266 "$ROOT/build/rac1-native"
RAC1_ADVANCED=1 RAC1_MENU_AT=255 RAC1_SIM_INPUT=menu:ux..x..... RAC1_SHOTS=310,421,470 RAC1_FRAMES=475 "$ROOT/build/rac1-native"
```

Capture each command with `RAC1_HD_TEXT=0` and with the default. Run `python3 tools/check_hd_ui.py old_hud hud old_grid grid` with the resulting directories. Also inspect the gap between p and z in “Opzioni”, the two button legends and the controller preview.
