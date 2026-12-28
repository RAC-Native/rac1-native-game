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

Only matching textures change. A skin for both forms should name the back
and playable hashes separately. Giant Clank shares the playable texture.
His other surfaces, the ship's own texture and the three packs keep their
originals when using the two Clank textures.

## Installing a skin

A mod can add `skins/<id>/skin.json` with `"game": "rac1"` and
`"character": "clank"`. Pick a unique folder name across both characters.
The engine uses the first matching ID in mod order, then the game's data
directory. The texture keys above use the [usual skin format](../engine/docs/skins.md).
Clank ignores `slot_default`. A missing choice always gives the original model.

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
A peer without the same Clank skin and stamp draws the original. Shared rooms
map the session slots to their current heroes as they do for Ratchet. A 0.9.x
host cannot relay Clank choices. Each new client still sees its own choice.
