# Clank skins

These are the NTSC-U moby classes and texture dump hashes. To check them, use the
[texture dump](mods.md#making-a-texture-pack-the-dump) and match each class's
packet textures to the level's moby texture table. The table covers the models
on all 19 levels. The dump checks used Novalis, Orxon, Quartu and the final Veldin.

| Model | Class | Texture hashes |
|---|---|---|
| Clank on Ratchet's back, pause panel | 601 (0x259) | `74fb09cd39135adc` |
| Heli-Pack | 607 (0x25f) | `af4717f0339fc763`, `dc6fb3f8b2b60356` |
| Thruster-Pack | 608 (0x260) | `b8284d126e287ef3` |
| Hydro-Pack | 609 (0x261) | `48eb02ab8935e874` |
| Playable Clank on Orxon and the Blarg Station | 87 | `368f0441571e098a` |
| Giant Clank on Quartu and Veldin, giant scene actor | 419 (0x1a3) | `368f0441571e098a`, `2eda6052746d6547`, `8ee6049de00a53a8`, `5ca9bdf9bb1fdefe` |
| Ship sequence and cutscene Clank | 10 | `368f0441571e098a` |
| Veldin ship and scene models | 834, 1365 (0x555) | `368f0441571e098a`, `a54196996bd1552f` |

## Whose Clank

* In play, `hero_slot_mobys_update` attaches two mobys in slot 3. The first is
  the pack and the second is Clank. Match the live pointers in each player's
  hero block, as `players_hero_number` does for equipment. A pack change can
  replace the first pointer. The glow and jet effects have separate draws.
* `hero_mode_enter` makes the playable or giant model the active hero moby
  in that player's context. Match that pointer even when the ordinary Ratchet
  record is still present. A giant on a pad has no player until mounted.
* `arrival.cpp` puts class 10 on the ship. `cutscene.cpp` also handles 419
  and 1365. These shared actors and Veldin's ship have no individual controller.
  Use the local player's choice, like the scene's Ratchet. Prerendered movies
  have no mobys.
* `menu_hero_focus_in` spawns 601 in the pause panel. The player who opened
  the menu owns this view, including on split screen.

A texture replacement affects only its matching hash. A skin for both
forms should name the back and playable hashes separately. Giant Clank
shares the playable texture.
His other surfaces, the ship's own texture and the three packs keep their
originals when using the two Clank textures.

## Installing a skin

Start in the game folder, beside `assets/`. For a local full-texture mod,
use this complete layout with your own PNG files. The folder directly
inside `mods/` is the mod. Each folder inside its `skins/` is a separate choice.

```text
mods/
└── my-robots/
    ├── mod.json
    └── skins/
        └── blue-clank/
            ├── skin.json
            ├── back.png
            └── playable.png
```

Save this minimal `mods/my-robots/mod.json`.

```json
{"name": "My robots", "version": "1.0"}
```

Save this complete `mods/my-robots/skins/blue-clank/skin.json`.

```json
{
  "name": "Blue Clank",
  "game": "rac1",
  "character": "clank",
  "eyes": "#3aa0ff",
  "textures": {
    "74fb09cd39135adc": "back.png",
    "368f0441571e098a": "playable.png"
  }
}
```

Each hash needs a filename or a [recipe](../engine/docs/skins.md). An empty
recipe for a hash gives a “changes nothing” error. The loader doesn't search for
files named after hashes. You can point both keys at the same PNG or omit
a key to leave that surface alone. Export WebP images as PNG before use.
Keep any textures containing game artwork local.

Enable the mod under Options > Mods, restart the game, and open Options >
Skins with the default renderer. Pick a Clank row, then press left or right.
The pause menu shows the current player's two choices. Check the `[mods]`
and `[skins]` lines in the [log](mods.md#before-you-start) if a choice is
missing. Use lowercase `clank` for Clank and `hero` for Ratchet. Choose a
unique folder ID across both characters. The first matching ID wins in mod
order, followed by the game's data directory. Clank ignores `slot_default`
and defaults to Original.

## Eye colour

`eyes` sets the brightest point of the pulse. Use a `#` followed by six hex
digits for red, green and blue, in either case. Omit it for the original
green. An invalid value gets one `[skins]` warning and leaves the textures
working. The blink and the warnings for low health and hits still come
from the game. Red eyes can make those warnings harder to see.

For a colour alone, the whole `skin.json` can be this small.

```json
{"name":"Blue Clank","game":"rac1","character":"clank","eyes":"#3aa0ff","textures":{}}
```

With a valid colour you can leave out `textures`. Keep the empty object
for older versions with Clank skins. They load the skin and ignore `eyes`.

On Ratchet's back only the eyes change. Playable Clank, Giant Clank and
Clank in the cockpit share the tint with the solid antenna tip. Its red halo
stays red. The pause preview shows the chosen colour at full brightness.
A Giant without a player on the pad keeps his original look. Scene actors
follow the same local choice as their textures. The ship model (834) has
no tinted eye surface. The separate Clank riding the ship (10) does.
On Veldin (1365), his closed eyelids hide almost all the colour.

Both Graphics settings use skins with the modern renderer. The legacy
renderer (`RAC1_MRP=0`) draws no skins. Choose Original or turn skins off
to restore the game's colours.

## Online

`rac1.clank` version 1 is optional. The session's Ratchet look stays unchanged.
The reliable game message `kMsgClankLook` contains a one-byte roster slot (0–3),
a one-byte length (0–96) and exactly that many bytes. Zero clears the choice.
Otherwise the text is 16 lowercase hex digits of the skin's file stamp, a colon
and its local catalog ID. There are no images, downloads or filesystem lookups
from received IDs.

A guest sends its own slots to the session host. The host checks ownership and
forwards choices to peers that agreed to this capability, even if the host
doesn't have the skin. A guest accepts remote choices only from the host.
The stamp includes `skin.json`, so changing only `eyes` changes the stamp.
A peer without the same Clank skin and stamp draws the original green eyes.
Shared rooms map the session slots to their current heroes as they do for
Ratchet. A 0.9.x host cannot relay Clank choices. Each new client still
sees its own choice.

The existing session check for active mods still applies. Both machines need
the same enabled mod folders and versions in the same order. Their skin
files can differ. To test fallback, keep the same mod enabled and omit a
skin subfolder on one machine.
