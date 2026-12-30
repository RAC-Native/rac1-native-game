# PCSX2 texture packs in RAC1

## Playing with a PCSX2 pack

In the launcher, open the game's **Settings > Textures**. Choose the folder named
after the disc, its `replacements` directory or the ZIP. It stays in place and starts
enabled. **Options > Mods** shares that switch. Removing a launcher selection leaves
its files alone. No pack is included. Missing images use the game's own textures.

Manual installation is also supported. Keep the pack's original names. For example, put the folder at
`mods/textures/SCUS-97199/replacements/` or drop `SCUS-97199.zip` in `mods/`.
Use the serial on your own pack. The game recognizes its supported regions separately.
A named folder above `textures` lets you install several packs for one serial.
Upper and lower case both work. No setup or conversion is required.

Open **Options > Mods** from the title, switch on the PCSX2 row and restart. Manually installed packs start off.
For each key the first enabled pack in folder order with a readable file wins. Broken or unmatched
entries leave the original in place when no other entry matches. PNG and DDS work. Keep the
game's HD fonts and icons selected to use them. Different disc regions, mip choices and animated
palettes can leave some surfaces unchanged. Large packs use smaller mip levels to limit memory.
See the [engine report](../engine/docs/pcsx2-packs.md) for limits and diagnostic results.

## Original investigation


Source map and observations at 484870d9. These observations predate the integration.

## From the disc to the renderer

* `src/formats/level_file.h` describes the four TextureRecord tables. Width, height, mip count, texel
  offset and palette page survive together. The asset data supplies T8 indices and the VRAM image supplies
  CSM1 CT32 palettes in 256-byte units and later mips. The texture rows in `src/formats/level_textures.cpp`
  are usable **before** `texel_colours` repairs short palettes and widens alpha. For the host GL tools,
  `src/game/render/texture_loader.cpp` has the same inputs before registration. In
  `runtime/gs/gs_renderer.cpp`, use the header, original palette and bytes before `decode_psmt8/4`.
  The registration's type can be a mip count. Confirm PSM from the format or TEX0.
* In the modern path, `src/game/render/mrp_world_renderer.cpp` reads tfrag, tie and shrub MRPT tables.
  `mrp_moby_renderer.cpp` reads character and object MRPTs and unpacks two PIF2 blocks per armor file.
  A zero-size armor record wraps the real dimensions at +0x18/+0x1c, palette at +0x30 and indices at
  +0x430. Capture each original table entry before palette expansion, guest imports, skins, replacements
  and array grouping. Keep the table and slot for class remaps. Include the preload path.
* `sky_texture` still has TEX0 and the image and palette addresses in EE memory. The sky can use T4
  as well as T8. `vram_texture` takes shrub billboards from GS memory and MIPTBP1. Resolve each before
  `add_bucket`. The WAD also has particle and effect banks with their own palette and image offsets.
  Look up the live picture before `mrp_particles.cpp` puts effects into an atlas. The disc alone cannot
  describe a blended palette, rendered reflection or newly assembled image.
* `src/game/ovl/texture_upload.h` and `world_textures.cpp` patch mip addresses. In the engine's
  `src/rac/ps2/forms/gs_emu/rac1`, take draw state in `gs_emu.cpp` and the raw bytes in
  `gs_memory.cpp::LocalMemory::texture_at_kick`. The modern `mrp_chain.cpp` also calls the local memory
  directly. Both paths need the original CLAMP and mip selection before TEX0 is moved. Pass the key to
  `runtime/gs/gs_draw.cpp` or `mrp_2d.cpp` with the snapshot. Never identify an image by TBP alone.
* `mrp_2d.cpp::font_page` builds host glyphs and button icons. Leave those, host menu graphics and
  render targets alone. The original menu and HUD draws can match by sheet or region. Keep
  `texture_mods.cpp`'s existing word-based FNV keys separate. Its PNG alpha conversion is for native
  mods. Generated detail textures stay behind explicit artwork.
* `runtime/kernel/mods.cpp` has its own manifest reader and uses shared choices. Add a data-only pack
  source to this list before the missing-manifest check. Never turn arbitrary folders into code mods.

## Reproduction

The engine prototype's `census.py` accepts `--mrp assets/generated/mrp --levels assets/disc/levels`.
The US tables accounted for 9,117 distinct names in a local SCUS-97199 pack. The level banks raised
that to 9,295 of 11,412. A PAL 2.00 table control accounted for 8,950 before adding any banks.
All eight armor records matched, representing five different keys. These are possible single-level and
mip-range identities. At draw time a smaller mip match alone must never replace a larger source.

Use the engine diagnostic patch only in a scratch build. Compare a level, title, mixed HUD, distant
shrubs and animated effects on both paths. Check the original and HD interface independently.

The separate in-bounds font check recovered 169 more region keys from three 256×128 effect sheets.
In six headless GS and modern samples on Veldin, with pause input and at the title, 201 of 340 distinct
GS names matched. Four were additional to the offline result. A modern draw using native arrays bypasses
this probe. No replacement was displayed.
