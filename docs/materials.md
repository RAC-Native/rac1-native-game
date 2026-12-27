# Materials

With the [modern lighting](lighting.md) on, a level's light file can give a texture a **material**: the
texture as the PS2 painted it is kept, and the material lights and animates it. Metal catches the sun,
the lamps and the sky at grazing angles; wet ground darkens and shines; puddles mirror the scene and
ripple in the rain; water gets a sun glint, Fresnel and moving ripples over the game's own water
animation; lava glows, pulses and flows slowly; mud and quicksand drift. It is our art, data only: the
game's state is never touched, and with Surface Detail Off (the default) nothing of it is drawn.

The code: the materials are the engine's (its `src/rac/look/`, shared with RAC3): their lines in
`look.h`, the shaders' table in `material_table.h`, the GLSL in `material_glsl.h` (one text for
OpenGL and, read by `tools/gen_vk_shaders.py`, for Vulkan). Ours: `src/game/render/mrp_lighting.cpp`
(`material_uniforms`, `mrp_shadow_fs`), the water's reflection and the grass shells' vertices in
`src/game/render/mrp_materials_glsl.inc`, the slots in the world's and the mobys' draws in
`mrp_world_renderer.cpp` and `mrp_moby_renderer.cpp`.

## Surface Detail

Options > Graphics > Surface Detail (`surface_detail` in the preferences, item 51 of a save's block):

| Value | What is drawn |
|---|---|
| Off (default) | nothing: the tagged textures are drawn as before (emissive surfaces still glow) |
| Low | every material: specular, wetness, puddles, ripples, rain, the lava's pulse, the slow flow |
| High | Low, plus the reflections of puddles and polished metal taken from the last frame's picture, and the lava's heat shimmer |

What the water mirrors is a row of its own, Water Reflections ([below](#water-reflections)): no longer the last frame's picture.

It works only with Graphics: Enhanced (Options > Graphics), like the rest of the modern lighting. `RAC1_SURFACE_DETAIL=0|1|2`
(testing) overrides the row.

## Tagging a texture

In the level's light file (`data/lights/level<N>.txt`):

```
material <tfrag|tie|shrub|moby|surface> <class> tex <n> <type> [a] [b] [c] [pixel <roughness> <strength> [lacquer] | leather <roughness> <strength>] [glow <strength> [threshold]]
rain on
sky <r> <g> <b>
```

- `<kind> <class> tex <n>` names the texture exactly as an `emissive` line does (see
  [Emissive surfaces](lighting.md#emissive-surfaces)): a tie's texture prim, a shrub's or a moby's local
  texture, a tfrag's level texture (`tfrag 0 tex <n>`). A tie's or a shrub's texture is the level's,
  so every class that uses it gets the material; a moby's is its class's alone.
- `<type>` and its parameters (left out: the default; each is clamped to its range):

| Type | a | b | c | What it does |
|---|---|---|---|---|
| `emissive` | strength 1 (0..4) | threshold 0 (0..1) | | the same as an `emissive` line (Save writes it as one) |
| `metal` | roughness 0.35 (0.03..1) | strength 1 (0..2) | | roughness 0 is a polished mirror, 1 brushed. Blinn-Phong specular of the sun (where it is not in shadow) and of the point lights, energy-normalised, with an exponent from a GGX-like roughness (a small, very bright highlight when polished, a broad dull one when rough); Schlick Fresnel with the texture as the metal's colour; a mirror of the level's sky over the ground's shade, its horizon sharper (up to four times) and its share larger the lower the roughness (up to 1.5 times the Fresnel), as bright as the place is lit and dimmed to 35 % where the sun does not reach (its shadow, the faces turned from it); on High, below roughness 0.45 and not on a moby, the last frame's picture along the reflected ray, blurred above roughness 0.05 and fully mixed in only toward it; the painted colour dimmed by 25 % (rough) to 55 % (polished) |
| `wet` | wetness 0.6 (0..1) | roughness 0.45 (0.05..1) | | darker (up to 40 %), a broad glossy specular, a little sky |
| `puddle` | coverage 0.4 (0..1) | scale 0.3 (0.02..4) | wetness 0.6 (0..1) | `wet`, and on the flat ground facing up (normal within some 15 degrees of up) puddles where a world-space noise (its frequency `scale` per unit) is above 1 - coverage: they stay in place whatever the camera does, the same with OpenGL and Vulkan on any GPU (an integer noise). In a puddle: dark, a near mirror (Fresnel from 15 % looking down to 90 % at grazing), small waves; rain rings when the level rains |
| `lava` | strength 1.3 (0..4) | pulse 0.15 (0..1) | threshold 0 (0..1) | emissive (the original's colour x strength, as an emissive surface; texels whose brightest channel is under the threshold lit as before), a slow brightness pulse whose phase changes across the world, the texture pushed slowly to and fro, the crust's slow relief lit by the sun (two normal maps drifting slowly in world space); High: the heat shimmer; with Ambient Particles, embers rising from it ([Particles](particles.md#from-the-lava-material)) |
| `water` | strength 1 (0..2) | ripples 1 (0..3) | | a sharp sun / lamp glint, Fresnel, procedural ripples (three crossing wave trains and a fine noise, animated) and, when it rains, rain rings; the reflection is Water Reflections' ([below](#water-reflections)). Added on top of the game's water: its scrolling and its tints are its own. A sea (`surface`) rises and falls smoothly (a river is held still), and is opaque where nothing lies under it ([below](#the-water-held-still)) |
| `mud` | wetness 0.5 (0..1) | drift 1 (0..3) | | a wet glossy sheen and a very slow, viscous drift of the texture |
| `quicksand` | drift 1 (0..3) | gloss 0.3 (0..1) | | the drift, a dull sheen over a slow relief (lava's normal maps, slower) |
| `glass` | strength 1 (0..2) | roughness 0.12 (0.03..1) | | mobys only, with [Per-Pixel Lighting](lighting.md#per-pixel-lighting) on: a half-transparent pane reflects the sky and the ground, more at grazing angles, where less is seen through it, and has the sun's glint of that roughness. Texels of full alpha (a frame) or none (a hole) stay as they were |
| `grass` | height 0.05 (0.01..0.3) | density 18 (2..40) | bend 0.6 (0..2) | Options > Graphics > Grass, tfrag textures only: the blades ([below](#grass)) |

Until the Water row was removed, `water`, `lava` and `quicksand` lines could carry `tint r g b`, `waves <scale> <speed>`, `foam f`
and `depth d` for it; a line that still has them is read, and they are ignored.

- `rain on` (default off): the puddles' and the water's rain rings on this level, only under the open sky (none under a roof:
  the ambient particles' sky grid, [Under a roof](particles.md#under-a-roof)). Batalia's is on.
- `sky r g b` (0..2; default 0.52 0.58 0.68): the colour a reflection shows where it finds nothing, and the
  metals' sheen. The ground's side of it is the same colour at 30 %.

A moby's metal can have a second roughness and strength, `pixel <roughness> <strength> [lacquer]`, used in place of the first two while
[Per-Pixel Lighting](lighting.md#per-pixel-lighting) is on; with it off the line is the metal it always was (strength 0: none).
On the smooth normal a metal can be more polished without whole faces flashing, so this one mirrors a sharper picture of the
level: the sky, brightest toward the horizon, over a ground darkest right under it. Its brightest part is eased, never a flat
white, and a strongly coloured texel (paint) keeps its colour with a quarter of the effect. With a `lacquer` (0 to 1, default 0) that paint shines instead as if under a coat of varnish: a
reflection and a highlight with no colour of their own, strongest at grazing angles, over the paint undarkened.

`data/lights/classes.txt` gives it to Clank and his three packs (moby 601, 607 to 609) and to what Ratchet holds: the OmniWrench
(71), the fifteen weapons, the Swingshot, the Hydrodisplacer, the Trespasser, the Metal Detector, and the Magneboots and Grindboots.
Each of them has one texture for all its parts, steel, paint and rubber together, so the texel's colour decides: grey is metal, a
strong colour is lacquered paint, and black, which reflects little, reads as rubber. The ones that were no metal before have a first
strength of 0: with Per-Pixel Lighting off they are drawn as they always were.

So have the machines of all 19 levels: the metal crates, the ammo cans and the fuel drums, the robots with the pieces they break into,
the ships and the vehicles with their wrecks, the mines (some 460 lines in `classes.txt`, chosen by looking at every moby class of the
game). Wood, glass, lamps, flesh and cloth are left out, and so is a texture that covers less than 8 % of its model: the slots are 254 a
level (Gemlik Base, the fullest, has 244). A line that was metal already keeps its first two numbers. A level's own line for the same
texture wins over `classes.txt`, so the `pixel` part is on that line too.

The half-transparent panes, domes and tubes of the levels (31 classes in
`classes.txt`) are `glass`. Energy, force fields, slime, smoke and splashes have such textures too and are left out.

`leather <roughness> <strength>`, in place of `pixel`, is for one texture that holds hide next to fur and cloth (Ratchet's): with
Per-Pixel Lighting on, its dark texels of little colour - gloves, boots, straps, belt, the helmet's leather - get a sheen of the
light's own colour, wider toward the edges and broken up by the creases painted in the texture. The rest of the texture keeps the
line's first two numbers, and so does all of it with Per-Pixel Lighting off. Texels near black (a pupil, a deep shade) are left out.
Ratchet's body and helmet (moby 0, textures 0 and 2) have it, on Veldin's own lines too.

A texture is either emissive or one material: one line per texture. A material (not lava, emissive by itself) can **glow** besides:
`glow <strength> [threshold]` at the end of its line is an [emissive](lighting.md#emissive-surfaces) strength and threshold on the same
texture, applied after the material (a metal lamp whose bulb is painted in the same texture; Anya-Thoughtmane's "metal objects can't
also be emissive", #102 batch 1). A level's file or `classes.txt` with an `emissive` line and a `material` line for the same texture
is read as one entry, the glowing material (before, the later line's slot won and the other was not drawn); the editor's Save
writes it as one line. The glow is drawn with Surface Detail Off too (the glow alone, as an emissive surface). Emissive surfaces and
materials share the level's 254 slots, in the file's order, the level's own lines first and then the `classes.txt` ones for the
classes the level has (30 slots until #102's batch 1: with batch 1's lines for every level the slots were full on every level and the
lines past the 30th were dropped - "metal rendering just gives up after a set number of marked metals"; Novalis had 71 lines, Rilgar
73. 126 until #121: with Anya-Thoughtmane's batches 2 and 3, `classes.txt` alone had 73 lines, each taking a slot on every level,
and seven levels lost lines - Gemlik 76 of 202).

### How to find a texture (for Anya)

In the debug menu's Lights tab, "Emissive surfaces and materials": aim the crosshair at the surface
(the line under it says its kind, class and texture, the level's texture too); tick Preview to see which
texture pulses magenta and step with the arrows if the class has several; pick a type in the combo and
press "Give the material"; then the type and its parameters act live, and **Glow** / **Glow threshold** give the
material an emissive glow besides; Surface Detail and "Rain on this level" are there too. A sea (water, lava, sand: below) is
found along the view: aimed or clicked at, the tab says "a sea: surface <class> tex <n>" and follows it (or **Take the sea**); the
Textures tab lists the seas the level has drawn ("Seas drawn") above its grid. Save writes `material` lines with the rest of the file, in place. A headless run
finds them too: `RAC1_PICK_SCREEN=u,v;u,v;...` prints the surface under each point of the picture, and
`RAC1_LIGHTS_TRACE=1` lists every texture of the level with its mean colour and the classes using it (the
red ones for lava, and so on).

## How it is drawn

- **The slot.** `emissive_refresh` / `moby_emissive_refresh` give each listed texture a slot (1 to 254, a byte: 0 none, 255 the
  editor's preview), carried in the world draw's texture word (bits 24..31; bits 25..31 until #121), in the mobys' draw command's
  fourth word (until #102's batch 1 their texture word's bits 27..31: five bits, 30 slots) and in the seas' vertices, as for the
  emissive surfaces. With Surface Detail
  Off a material gets no slot (those draws are the original's), unless it glows.
- **The slots' table.** Per slot `uEmis[s]` (strength, threshold - a material's glow -, the type in z), `uMat[s]` (a, b, c with
  the defaults filled in) and `uMat2` (the grass's: [0] the hero, [255] the wind), 256 of each (255 the editor's preview and the options); `uMat[0]`
  holds Surface Detail, the clock (frames / 60, so a headless run is deterministic), the rain and whether the last frame's picture
  is ready. One storage buffer of 12 KB (`RacMatTable`): OpenGL binding 12, sent when it changes; Vulkan binding 7 of the lighting's
  descriptor set. Until #121 uniforms of 128 (OpenGL: the programs' uniforms; Vulkan: in the lighting's uniform buffer, 11776 bytes,
  5632 now - at 256 slots it would have passed the 16 KB `maxUniformBufferRange` every device must give). The
  reflections' picture and its depth: Vulkan bindings 2 and 5. The rain rings' sky (`sm_sky`): the ambient particles' sky grid window, an R32F
  texture whose last row holds its place (OpenGL unit 30, Vulkan binding 6; none: open sky everywhere).
- **The shading** (`sh_material`, after `sh_emissive`, in the world's `SH_POINTS` and the mobys' `SH_SPLIT`
  variants). The normal is the face normal the lighting already has (flat on each triangle); ripples and rain
  bend it. The texel (x 255 / 128) is the albedo; the lit vertex colour is how much light the place has, and
  scales every reflection (a puddle in a dark room stays dark). The flow of lava, mud and quicksand moves the
  texture coordinates (`sh_mat_uv`) by two broad waves across the world, bounded (a few texels): a
  texture's clamping is never reached.
- **High: the last frame's picture** (the puddles', the polished metals', the lava's shimmer; the water's reflections are
  [Water Reflections](#water-reflections)' since 2026-11-03 and read only the depth under it). After the world, the mobys, the ambient occlusion and the sun rays
  (`mrp_lighting_material_capture`, at the end of `mrp_lighting_ao_pass`), the 3D's colour and depth are copied
  (OpenGL: a blit; Vulkan: an image copy), with the view they were drawn with, only when the level has a
  puddle, water, lava or a polished metal (roughness under 0.45; 0.6 before #102's batch 1) and Surface Detail is High - or Low too
  when the level has water: the depth under it ([the water held still](#the-water-held-still)). The next frame's puddles march their
  reflected ray through that depth in world space (20 steps, growing), reprojected with the old view; a hit
  shows the old picture there (faded near its edges), a miss the sky colour. The lava's shimmer reads the old
  picture around the pixel, displaced by a rising noise. The copy is used only the frame right after it.

### Metal's roughness

Before 0.6.0 a metal's roughness seemed reversed (#101): low values gave a highlight so narrow that, on the flat faces of the PS2's
models, it was hardly ever seen, and the sky's sheen was the same whatever the roughness, so a "polished" metal looked no shinier
than a rough one (Veldin's start with its ground as metal at 0.05, 0.5 and 0.9: three nearly equal pictures, 0.9 a little brighter).
The sheen is now a mirror whose sharpness and strength follow the roughness: at 0.05 the ground mirrors the sky and, on High, the
cliffs and the ship; at 0.5 a soft sheen; at 0.9 a dull, brushed look.

In #102's batch 1 Anya-Thoughtmane found that "metal rendering freaks out on reflecting lower than 0.40 roughness in some levels",
and that metals "stay reflective in the shadow". Below 0.4 the last frame's picture came in almost whole (from 0.6 down, all of it
from 0.25), sharp, with a loose test for a hit (a ray passing up to three times 0.3 + 5 % of its length behind an object counted):
on Veldin's ground made metal 0.30 the cliffs' reflection was crisp and changed shape from frame to frame as the camera moved, and
on Aridia the landing pad (0.34 and 0.43) showed its surroundings as a lake. On a moby the old picture holds the moby itself a frame
earlier (a spinning bolt, metal 0.35 in `classes.txt`, would mirror its own last pose). Now: the picture only below roughness 0.45,
mixed in from nothing at 0.45 to all of it at 0.05 and blurred above 0.05 (four more taps, up to about 1 % of the picture apart); a
hit only within 0.15 + 2 % of the ray's length of the old surface, faded out by twice that (the puddles and the water keep the old
test); never on a moby (its sky and ground mirror alone); the sky's horizon at most four times sharper (six before: whole flat
faces flipped between sky and ground). Where the sun does not reach - its shadow, and the faces turned from it - the mirror (the
sky's and the picture's) is dimmed to 35 % (the sun's highlight was already hidden there; the ambient occlusion, drawn after,
darkens all of it).

## Shipped

- **Batalia (8)**, the pilot, `rain on`, a stormy sky: the railings' posts (tie 338 `tex 2`) and the military
  buildings' walls (tie 297 `tex 5`) as metal; since Anya-Thoughtmane's batch 2 (#120) the landing platform's deck
  (tie 391 `tex 3`) and the paved ground below it (tfrag texture 11, puddles before) are metal too.
- **Umbris (7)**: the swampy ground where the walk starts (tfrag texture 9) as mud.

## The levels' seas and pools

The levels' large water, lava and sand-sea surfaces are VU1 program 7's (Novalis's and Rilgar's water, Aridia's sand sea, Gaspar's
lava sea, Hoven's water...), drawn by the MRP from the program's input ([Rendering](rendering.md#vu1-program-7s-surfaces)). They
take a material as a `surface` line, named as an `emissive surface` line names them (see
[Emissive surfaces](lighting.md#emissive-surfaces)): `RAC1_LIGHTS_TRACE=1` prints each one with its class and texture, e.g.

```
material surface 761 tex 44 water       # Novalis's river: effect texture 44
material surface 879 tex 13040 water    # Rilgar's harbour: a level texture, its GS block
```

The `tex` of a sea is its **effect texture** (the index in the level's table of effect textures, the one `effect_tex0` takes) when
its texture is one, as most seas' are; else the GS memory block its texture is read from (TEX0's TBP). The effect textures have no
fixed block: a texture block gives them blocks in the order it first asks for them (from the same start each block), so the block a
sea's texture lands in depends on what was drawn before it - on Novalis the river's water was at 13347, 13483 or 13619 depending on
which of the level's water was in view, and after a save's load the order can be another one for good. Until playtest round 2 the
lines named that block (`surface 761 tex 13347`): the material was there in some frames and not in others, or not at all - Daino's
"Novalis's water looks untouched" (the river untagged a quarter of the frames of a headless walk, the cave's columns a third, Rilgar's
canals a third). Now the host notes which effect texture each block holds (`effect_tex0`, reset by `texture_block_begin`) and keys
the seas by it; the trace says which of the two a `tex` is. A line still naming a block (a file saved before) keeps working as it
did, where the block happens to be the one named.

Their normal is the face's (the seas are mostly flat: the ripples and the glint do the rest). Novalis, Rilgar, Pokitaru and Hoven ship
such lines ([Tagging](#tagging-anya)).

In the editor (since #102's batch 1: "couldn't target water ... as it is a particle") the seas are found along the view, not by the
depth the pick reads: they are drawn after it, so a click on the water read the bottom under it. The menu sends the ray from the
eye toward the picked point (`mrp_fx_surface_pick`); the next frames test the seas' triangles as they are built (`build_vu7`) and
keep the nearest hit, with its class and texture. The Textures tab lists every sea the level has drawn (`mrp_fx_surfaces_seen`).

### The water held still

With Surface Detail on (Low or High; Graphics: Enhanced), a sea tagged `water` - and the game's other blended layers of the same
class, untagged (Pokitaru's additive highlights, textures 40 and 41 of class 1111; Novalis's tiles' second layers, 40 and 42 of 751;
Hoven's 48 of 1901) - is drawn without the GS's steps of depth. The game moves Pokitaru's and Rilgar's whole seas up and down
(Pokitaru 222.75 to 223.25, Rilgar's harbour 59.25 to 59.75: a sine of 360 frames, smooth from frame to frame) and the rivers' points
with its waves. The game's seas are drawn with the GS's depth (its integer Z), whose steps are a tenth of a unit of height some 40
units away and half a unit at 100: the waterline on the shores and the posts moved in steps, now and then, as the swell crossed them -
the "flashing" (lampeggio) Daino chased through four rounds of the Water option. With Surface Detail Off the water is drawn so, as
the PS2 does.

- **A flat sea** (all of a piece's points at one height: Pokitaru's, Rilgar's) keeps the game's height, with the view's depth: it
  rises and falls smoothly, and Ratchet, his wake and the rings stay on it.
- **Another sea** (a river) is held **still** point by point (by its place to a 16th of a unit), at the middle of the heights the
  point has been seen at since the level started, with the GS's depth of its still points (with the view's, the thin film of
  Novalis's stream came through its bed). A point seen over more than a unit keeps the game's height (Novalis's tiles at many heights,
  a waterfall's foot and top).

The picture only (`build_vu7` in `mrp_fx.cpp`): the game's sea, its collision and Ratchet's swimming keep the game's heights
(`RAC1_RAMHASH` the same). Flat seas were held still too until 0.9.1: for half of the 6 seconds Ratchet's wake and the rings were
under the sea, and Ratchet himself at its lowest.

**Pokitaru's clear trapezoids.** The sea around each of Pokitaru's islands is its own pieces of class 1111 (effect texture 22, the
tagged `water`), blended by its texture's alpha (ALPHA 0x44); past the islands' skirts of sand there is nothing under it but what the
game draws behind the sea, so seen through, the skirts' edges showed as lighter, hard-edged trapezoids around the far islands' feet
(the game's own: the same with Lighting Original and the GS replica). Such a tagged sea now carries its texture's average colour
(`tex_average`: weighted by the alpha when the texture's alpha is its blend's, else the plain mean; flag 27, packed with the atlas
layer and the texture's size, `kV7Fs` / `MRP_VU7_FS`), and is drawn over that colour instead of over what lies behind it
(`sm_w_open` in `sm_material`):
- where nothing of the 3D lies under it in this frame's picture (the 3D's depth copied after the mobys, as for High's reflections - on
  a level with water also with Surface Detail Low): opaque over its average;
- far away, where a pixel covers more than half a unit of the water (from 0.35 to 0.9): more and more so - what lies under the far
  water is a thin sliver, the skirts a hair under the surface, drawn or not from one frame to the next.
The seas the GS blends with a fixed alpha (Rilgar's harbour, Novalis's water, Hoven's) and those drawn before the copy are not
changed.

**The Water option (removed).** From #118 to 2026-11-02 Options > Graphics had a Water row (Off, Low, High: our own water - normal
maps, a depth tint, foam, a soft edge, High the scene's reflection and a refraction - over or in place of the game's, lava's and
quicksand's relief and seam). Four rounds of playtests did not make it look better than Surface Detail's water over the game's own
(Daino after Novalis and Rilgar: the water is nicer with Water Off). The row, its preferences key `water` and save item 52 (both
still read and ignored; 52 stays reserved), `RAC1_WATER`, its profiler stage and its shading are gone; what it fixed that Surface
Detail's water had too is kept above: the water held still, and Pokitaru's trapezoids. Lava's and quicksand's relief is Surface
Detail's now (the seam at their shore, which needed the depth under them, is gone).

**Pokitaru's sea from the dock (playtest round 3).** Daino, Surface Detail High, 32:9, at the start's dock looking out to
sea: "that ugly effect near the collisions is still there, like a flash" - lighter, hard-edged trapezoids around the far islands'
feet and by the rock, changing from frame to frame. What flashed was our shading of the tagged pieces, far away and at a grazing
angle (headless, the game's camera still but for the hair it drifts, 12 frames, the second difference over 8 less the same with
Surface Detail Off):
- the picture's reflection (High): a ray from the far water passes the islands' and the rocks' feet at a hair's height, and the game's
  waves - lifting the sea a few thousandths a frame - and the camera's drift turned whole stretches of it from a hit (the island's
  colour) to a miss (the sky's) and back. Tracing it along the flat water's mirror ray, finer marching, or leaving out the hits under
  the water did not change it; the reflection is now faded to the sky's where a pixel covers more than about half a unit of the water
  (from 0.35 to 0.9 units: the far sea; near water keeps it), and not marched where it is faded out;
- Surface Detail's ripples (three wave trains and a noise) were drawn whole at any distance: far away they sparkled. Each train now
  fades by the pixel's footprint (the point's `fwidth`), from 0.15 to 0.45 of a wave a pixel, the glint widened by the slope lost, so
  far water has a soft sheen.

The far sea's band (the islands' feet), pixels flashing, Vulkan / OpenGL: 14533 / 14564 -> 1578 / 1562; the whole picture, more than
with Surface Detail Off: 21420 / 21437 -> 7623 / 7632 (the band keeps 1889 with Surface Detail Off: the flying ships' shadows; the
whole picture about 5000 of the bolts spinning with their metal).

**Measured (the Water row's removal, 2026-11-02).** Pokitaru's island beach, still camera, 120 consecutive frames, 1280 x 720
(`RAC1_GOTO=11@60 RAC1_SIM_INPUT=shipskip RAC1_HERO_AT=-1@2400,495,430,231,1.98 RAC1_VIEW_AT=497,425,234,487,448,229`, frames
2620..2739): the beach's sand pixels moved by 35.2 a frame on average before (the waterline stepping, 19519..20227 over the run) and
by 11.2 now (23175..23246: the ships' shadows and the ripples), Surface Detail Low and High alike. Against the water as it was
(Surface Detail's water over the game's moving sea), the pictures at Rilgar's harbour, Novalis's stream and gorge differ in under 1 %
of the pixels (the waterlines), Hoven's in 2 % (its far waterline, held higher than in that frame), Pokitaru's dock in 4 % (the
trapezoids gone, the far sea even) and Pokitaru swimming among the posts in 5 to 8 % (the waterline on the posts); OpenGL and Vulkan
the same. `RAC1_RAMHASH` through Novalis, Rilgar, Pokitaru and Hoven with Surface Detail High: the same hashes.

## Water reflections

Options > Graphics > Water Reflections (Low, Medium, Medium (RT), High (RT); `water_reflections` in the preferences;
`RAC1_WATER_REFLECTIONS=1..4` for testing, 0 none) is what Surface Detail's water mirrors, with Surface Detail on and Graphics:
Enhanced. Until 2026-11-03 the water took the last frame's picture along its reflected ray (Surface Detail High, the sky colour on
Low): pretty while standing still, broken as soon as anything moved - in Daino's words at Rilgar's harbour, by the Vendor, "belle
solo se stai immobile, appena ti muovi tra lampeggio e glitch la magia si rompe": under Ratchet, and under every object in front of
the water, a hole with no reflection (the ray passing behind him found no picture), worst in a jump, and the reflection flashing as
the camera moved (hits turning to misses). The water no longer reads that picture for its reflection (Surface Detail High keeps it
for the puddles, the polished metals and the lava's shimmer; the water reads its depth for [what lies under it](#the-water-held-still)).
The code: `src/game/render/mrp_reflect.cpp`, the shading in `sm_water_refl` (`mrp_materials_glsl.inc`).

| Value | The reflection |
|---|---|
| Low | cube maps from fixed probes, one per zone of the level and body of water, of the sky and the far scenery (no mobys: nothing that moves); they never move on their own |
| Medium | the planar view: the frame's world, sky and mobys mirrored about the water - Ratchet reflected, moving with him -, the cube map where the planar view has nothing |
| Medium (RT) | the reflection ray traced (an inline ray query) through the level's static world - ties, shrubs, tfrags - and shaded from the hit's own triangle (its texture, its lit vertex colours, the world's fog), at half resolution; no mobys. Vulkan with ray queries only: [Rendering](rendering.md#ray-tracing-phase-2) |
| High (RT) | Medium (RT) with the frame's mobys in the trace too - Ratchet, the ships, Pokitaru's airships, every moving object the frame drew in the world's view or kept as a shadow caster -, shaded from the moby's texture and its lit vertex colours; see-through texels left out, additive glows not in it: [Rendering](rendering.md#ray-tracing-phase-3-the-mobys) |

Medium (RT) and High (RT) are shown only where the renderer can trace (Vulkan, a device with VK_KHR_acceleration_structure, VK_KHR_ray_query,
bufferDeviceAddress and non-uniform sampled-image indexing); a saved RT value played on OpenGL or another GPU plays as Medium, said
once in the log (`[reflect] Water Reflections High (RT): ... played as Medium`). The device's ray queries are turned on whenever
it has them, so the value can be picked during play: the level's acceleration structures are made at the frame it is picked (some
tens of milliseconds) and kept until the next level; a level loaded with another value makes none. The presets: Low in Low, Medium in Medium and High ([Settings](settings.md#presets)).
A row of its own rather than Surface Detail's levels: Surface Detail High is the puddles' and metals' picture (and its cost), and the
water's reflections are wanted without it, or the other way round.

**The planar view (Medium).** After the world is drawn (`mrp_reflect_pass`, `orig_main.cpp`), when a sea tagged `water` was drawn
still and flat the frame before (`build_vu7` notes each such batch's height and its share of the view: `mrp_reflect_note_water`) and
the camera is above it: the frame is drawn again into a target of half the 3D's size, through the view times the mirror about the
plane z = h (the flat height with the largest share of the view; one plane a frame), cut at the water (a clip plane 0.02 below it:
the posts' feet meet their reflection). It is the shadow pass's way (`sh_clip`): the world point is taken back from the view's clip
coordinates and drawn through another matrix, `uShPass` 2 (the sky's directions 3, drawn at infinity), so the same batches - tfrag,
tie, shrub, the sky and the mobys - are drawn again without being made again (`mrp_world_draw_reflect`, `mrp_moby_draw_reflect`; no
materials, no grass shells in it). Lighter since 2026-11-03 (Daino: Medium "very nice, but a bit heavy"), at the same look:
- it is drawn unlit (the game's own colours, no modern lighting: blurred in the water the two could not be told apart at Rilgar's
  harbour, Pokitaru or Rilgar's dock; the shadows and point lights alone cost nothing measurable there, the lighting as a whole a
  quarter of the stage);
- only the rectangle of the view the plane's water covers (its batches' triangles, cut at the eye's plane, this frame's and the frame
  before's, 0.12 of the view wider) is drawn - the projection cropped to it, the rest of the target left empty; about 40 % of the view
  at Rilgar's harbour and Pokitaru's dock;
- the ties' and shrubs' instances outside that cropped mirrored view, or wholly under the water, are left out (each instance's world
  box: its packets' templates' vertex boxes through its rows; the same culling for the probes' faces) - a quarter to a third of their
  draws.
Each of these pictures is the same as before to the pixel except the lighting (`RAC1_REFLECT_CULL=0` draws the whole view and every
instance, to compare). The water reads the planar view as a premultiplied picture (its empty texels weigh in as nothing); whatever was drawn in a texel counts as there whatever its alpha (`sm_refl_planar`, #176: the sky's layers leave the last one's alpha in the target, 0 over the haze above the horizon, and the far sea added that sky over the cube map, an over-bright band that changed with the clouds). The water reads it at its own pixel - the mirror makes the reflection of a point of the plane fall on that point's own
pixel - moved by the ripples (a gentler slope than the glint's: the finer trains glittered over the reflected lights), less far away,
over six taps of the half-size picture. Where the water does not lie at the plane (another body, a stream's slope: over 0.08 to 0.35
units off it, or a face not flat) or the planar view drew nothing there, the cube map.

**The cube maps (Low, and Medium's fallback): fixed probes.** Until 2026-11-03 the cube map was drawn from the camera and drawn
again over itself as the view turned or moved. Daino at Rilgar's dock by the harbour (the yellow sign post beside Ratchet, looking out):
"not bad on its own, but it moves and is built wrong" - a cube map seen from the camera holds the post a few units away, and the water
reads it as if it were as far as the sky: the yellow post lay on the water far out, left of the post itself; and each new drawing, from
another place, moved the whole reflection at once. Now:

- **Where a probe is: the level's own grid, not the camera.** The ground plan is cut into zones of 128 x 128 units (the world's
  coordinates: zone `floor(x / 128)`, `floor(y / 128)`), and each body of water is its held-still height (`build_vu7`'s notes, the flat
  water covering the most of the view, as the planar view's plane). A probe sits at the middle of its zone, 6 units above that height.
  The zone the camera is in picks the probe (kept until the camera is 16 units past the zone's edge: no back and forth on a border; a
  body 3 units higher or lower is another probe). Eight probes are kept (the least recently used one is made anew), so walking back into
  a zone draws nothing again; a new level starts with none.
- **What a probe holds: the far scenery.** Each face is drawn with its near plane 48 units out, so nothing within a cube of 48 units
  around the probe is in it - posts, crates, the dock, Ratchet's surroundings; no mobys. The sky has six faces of its own (the sky
  lies at no distance: one for every probe), read along the reflected ray itself.
- **When it is drawn: once, then filled in, never drawn over.** A probe is made the first time its zone is the camera's (the world
  above its water, as the frame holds it). The game's view holds only what it sees, so when the view has turned more than 40 degrees or
  moved more than 25 units since the probe's last drawing (20 frames apart at least) the frame's world is drawn into it again with its
  depth kept and the new depth pushed 3 % further back: it lands only where the probe held nothing (or something farther), so what is
  there never changes - the reflection does not move by itself; it can only gain what was not seen yet. The sky's faces take the
  frame's sky at the same moments.
- **How the water reads it** (`sm_refl_probe`, `sm_refl_cube`): the reflected ray from the water's point is met with a sphere of 160
  units around the probe, and the probe is read toward that point - the scenery is taken as lying at that distance, so it stays in its
  place on the water as the camera moves, instead of following the camera. Where the probe has nothing, the sky's faces; where they have
  nothing, the level's sky colour (`sky` in its file), as before.
- **The far sea on Low** (2026-11-05; Daino on Pokitaru, 5120 x 1440: "Low lontano: il mare diventa una texture uniforme molto
  brutta"). Two things made the far sea a flat, dark patchwork with stepped edges where Medium shows the sky:
  - the sky's faces were read by their alpha, which is not what they hold: the sky's layers are blended over each other and the last
    one's alpha is left in the face - 0 over the lower sky and the horizon's haze, partial between the clouds. The far sea mirrors
    the sky just above the horizon, so it took the sea's own dark environment colour there. Whatever was drawn in a sky face now
    counts as held (`sm_refl_sky`; the faces are cleared to black);
  - past the probe's sphere the ray is read from the probe as it is, and the probe's few rows around its horizon - the islands' and
    the shores' silhouettes seen from 6 units above the water - were spread over the whole far sea (all its reflected rays rise by a
    hair): bands of the islands' colours, the cube's 256 texels magnified many times. Scenery the probe holds there lies nearer the
    probe than the water point itself, and no reflection of it can reach that point: the probe is faded out from 3/4 of its sphere
    to its edge (`sm_refl_probe_w`), the sky's faces left.
  The reflected ray is also kept above the horizon, as the trace's is. Medium's cube map (its fallback where the planar view has
  nothing) is read as before: Medium's picture is the same to the pixel. Medium (RT) and High (RT), where a ray hits nothing, also
  read the cube map as before: read as Low now does, their far sea mirrored the bright sky as Medium's does, and flickered two to
  four times as much ([Rendering](rendering.md#the-flickering-line-under-pokitarus-far-islands)).

Cost: nothing a frame (the stage's 0.01 to 0.02 ms: picking the probe); a frame that makes or fills in a probe draws the world five or
six times at 256 x 256 (a few ms, once). Its 54 faces of 256 x 256 (eight probes' and the sky's), colour and depth: 27 MB of video memory.

**What the game's culling leaves out.** The game culls the world, the sky and the mobys by its own camera: the mirrored view can only
draw what the frame holds. Measured with `RAC1_REFLECT_DEBUG=1` (the water green where the planar view gave it, red where the planar
view had nothing, blue the cube map), 25 frames 8 apart while Ratchet walks and jumps (`RAC1_SIM_INPUT=shipwalk`), 1280 x 360:

| Place | Planar view | Planar view empty | Cube map (not at the plane) |
|---|---|---|---|
| Rilgar's beach by the start (338, 111, 63) | 96.6 % | 3.3 % | 0.0 % |
| Rilgar's harbour by the Vendor | 88.0 % | 10.9 % | 1.1 % |
| Pokitaru's dock, looking down at the sea | 65.9 % | 34.1 % | 0.0 % |
| Novalis's stream (not flat) | 1.2 % | 5.0 % | 93.9 % |
What is missing is the part of the mirrored view above the top of the game's view (a camera looking down sees, in the near water, the
reflection of what is high above): at all three places the sky - the sky's shells are drawn only where the game's view sees them.
Adding the world the shadow maps alone draw (outside the view, `RAC1_REFLECT_CASTERS=1`) filled none of it (10.86 -> 10.86 %, 34.13 ->
33.95 %): it is not the world that is missing there. Those pixels show the cube map, or the level's sky colour. Drawing them would
need the game's sky and world passes run again for the mirrored view (as the LOD slider's and the widened view's shadow runs do,
`mrp_lod.cpp`, on a journal of the game's memory): not done.

**Measured.**
The flicker metric (the second difference of each pixel over 60 consecutive frames, 1280 x 360, the pixels where it exceeds a
baseline's by more than 8), OpenGL, Surface Detail High; SSR the binary before (6826450), "plain" the water with no reflection but
the sky colour (`RAC1_WATER_REFLECTIONS=0`), Off Surface Detail Off:

| Rilgar's harbour by the Vendor | SSR | Low | Medium |
|---|---|---|---|
| Ratchet jumping in front of the water (`RAC1_SIM_INPUT=jump`), against plain water | 564 | 11 | 2 |
| the same, against Off | 881 | 324 | 291 |
| walking along the harbour, the camera panning (`seq:2330-2470:lx=-1;2350+5:x;2410+5:x`), against plain water | 3758 | 10327 | 6214 |
| the same: pixels flashing (up then down by more than 16) a frame, in the whole picture (plain water 15568) | 16140 | 16681 | 16190 |

Standing still and jumping, the hole under Ratchet and its flashing are gone. With the camera moving, the metric counts the
reflection itself moving with the view: there the SSR found almost nothing (its rays left the picture: the water showed the sky
colour), Low and Medium show the city; the pixels that flash are as many as with the SSR (Medium) or a few more (Low, whose cube map
sampled with the ripples glittered: 16219 before the gentler slope, 10327 after). The pictures: OpenGL and Vulkan the same.

GPU time of the Water reflections stage (the profiler's mean over 120 frames, `RAC1_PROFILER_DUMP=120`; integrated Radeon 890M),
and the frame's GPU time against the SSR before:

| | Low | Medium | GPU busy SSR -> Low / Medium |
|---|---|---|---|
| Rilgar's harbour, Vulkan 5120 x 1440 | 0.02 | 1.13 | 8.02 -> 6.23 / 7.32 |
| Rilgar's harbour, Vulkan 1920 x 1080 | 0.01 | 0.59 | 3.36 -> 3.07 / 3.58 |
| Rilgar's harbour, OpenGL 5120 x 1440 | 0.02 | 1.92 | 12.16 -> 7.09 / 11.05 |
| Rilgar's harbour, OpenGL 1920 x 1080 | 0.01 | 0.78 | 3.62 -> 3.35 / 4.12 |
| Pokitaru's dock, Vulkan 5120 x 1440 | 0.02 | 0.63 | 6.19 -> 5.51 / 6.37 |
| Pokitaru's dock, Vulkan 1920 x 1080 | 0.01 | 0.28 | 2.86 -> 2.74 / 3.07 |
| Pokitaru's dock, OpenGL 5120 x 1440 | 0.12 | 1.55 | 9.27 -> 8.26 / 8.84 |
| Pokitaru's dock, OpenGL 1920 x 1080 | 0.08 | 0.25 | 3.39 -> 3.26 / 3.41 |

The water's own shading got cheaper (its 20 steps through the picture gone: the effects stage 2.5 -> 1.1 ms at Rilgar, 5120 x 1440),
so Medium costs about what the SSR did and Low less. A frame that draws the cube map again costs a few ms once (the stage's maximum:
2 to 9 ms).

`RAC1_RAMHASH` through Novalis, Rilgar, Pokitaru and Hoven with Surface Detail High, Low and Medium, OpenGL and Vulkan: the same
hashes as the binary before.

**Medium made lighter (2026-11-03).** Where the planar view's time went, Vulkan 5120 x 1440 (the stage's mean, ms; each part left
out in turn): at Rilgar's harbour of 1.15, the ties and shrubs 0.69, the mobys 0.16, the sky 0.08, the tfrags almost nothing, the sun's
shadows and the point lights nothing measurable; at Pokitaru's dock of 0.63, the ties and shrubs 0.25, the sky 0.23, the mobys 0.07.
Half the pixels again (1/4) took 0.41 off at Rilgar, so about half is per pixel. Each change, Vulkan 5120 x 1440:

| Change | Rilgar's harbour | Pokitaru's dock |
|---|---|---|
| before | 1.15 | 0.62 |
| the water's rectangle alone and the instances outside it or under the water left out (the same picture) | 1.11 | 0.58 |
| drawn unlit | 0.85 | 0.48 |
| (not done: the planar view at 1/3 - the debug menu's Enhancements tab, `RAC1_REFLECT_SCALE=3`; the same look at Rilgar's dock and harbour) | 0.68 | |

The sky was not taken out of the planar view (read from the probes' sky faces instead it changed Pokitaru's near water). Before
(2aea13d) and after, the stage and the frame's GPU time (the profiler's mean over 120 frames; another program used the GPU at times
during these runs, so the frame's time is noisy):

| | Medium: the stage | Medium: GPU busy | Low: the stage | Low: GPU busy |
|---|---|---|---|---|
| Rilgar's harbour, Vulkan 5120 x 1440 | 1.15 -> 0.85 (-26 %) | 7.74 -> 7.62 | 0.02 -> 0.00 | 6.64 -> 6.74 |
| Rilgar's harbour, Vulkan 1920 x 1080 | 0.70 -> 0.52 (-25 %) | 3.87 -> 3.57 | 0.01 -> 0.00 | 3.37 -> 3.29 |
| Rilgar's harbour, OpenGL 5120 x 1440 | 1.35 -> 0.99 (-27 %) | 9.25 -> 10.84 | 0.02 -> 0.01 | 9.38 -> 7.52 |
| Rilgar's harbour, OpenGL 1920 x 1080 | 0.73 -> 0.56 (-24 %) | 4.23 -> 4.08 | 0.02 -> 0.01 | 4.88 -> 4.91 |
| Pokitaru's dock, Vulkan 5120 x 1440 | 0.65 -> 0.48 (-26 %) | 6.47 -> 6.29 | 0.02 -> 0.00 | 5.84 -> 5.89 |
| Pokitaru's dock, Vulkan 1920 x 1080 | 0.28 -> 0.28 | 3.09 -> 3.76 | 0.01 -> 0.00 | 3.07 -> 3.42 |
| Pokitaru's dock, OpenGL 5120 x 1440 | 1.25 -> 0.96 (-23 %) | 8.47 -> 8.25 | 0.02 -> 0.05 | 7.76 -> 7.81 |
| Pokitaru's dock, OpenGL 1920 x 1080 | 0.65 -> 0.49 (-25 %) | 4.73 -> 5.07 | 0.01 -> 0.01 | 3.44 -> 3.89 |

A quarter off, not the third asked: what is left is mostly the visible ties' own drawing at half resolution.

**Limits.** One plane a frame (the flat water covering the most of the view; other bodies at other heights get the cube map); no
reflection of the effects and particles (drawn after it) or of the water itself; a stream or a sloping sea (Novalis's stream, its
waterfalls) gets the cube map; the probes hold the far scenery alone (a shore within 48 units of a probe is not in it: on Low the water
near it shows the sky there) and read it as if it lay 160 units away (nearer or farther scenery sits a little off on the water); a
probe gains what the game's view had not seen as the view turns (the water there turns from the sky to that scenery once); passing
into another zone changes the probe at once; under the water, the cube map. The planar view is unlit.

## Reactive water

Options > Graphics > Reactive Water (Off, On; default Off; `reactive_water` in the preferences, `RAC1_REACTIVE_WATER=0/1` for
testing) gives Surface Detail's water the waves of what moves in it. It needs Surface Detail on and Graphics: Enhanced. The idea is
the water of the Insomniac Museum in Ratchet & Clank 2; the formula is written anew in the engine, nothing of the disc is used.

- **The waves** are the engine's (`rac::water`, its docs/water.md): a square of 256 x 256 heights (and the foam on them), 0.125 units a cell, so 32 units
  a side, around Ratchet (before the camera when he is far from it, in a cutscene). One step a game frame; a paused game's waves
  stand still. A ring spreads at 4 units a second and loses half its height in 0.9 s.
- **What makes them**: every moby the frame draws, as an upright capsule inside its class's bounding sphere, where the sea's surface
  cuts it: walking draws a wake, falling in and jumping out make a ring, standing still makes nothing, and a small thing (a shot)
  hardly shows. Mobys with a sphere over 4 units (ships, platforms) are left out. Where the game makes its own splash - its moby
  0x307, put on the surface where a bomb, a mine or an enemy goes in - a ring starts there, whatever fell and however small; not at
  Ratchet's own, who has made his. An explosion is a new point light of the game with a radius
  of 4 or more, near the surface. How high the sea stands comes from its own triangles as drawn, so only the seas
  ([above](#the-levels-seas-and-pools)) have waves, not a tfrag's painted pool.
- **On a sea that rises and falls** (Rilgar's, Pokitaru's) the waves go up and down with it: the grid holds only how far the water is
  from its own level, and its place is Ratchet's x and y alone, so the sea's motion neither moves nor restarts it. A body standing
  still in it makes no wave of its own.
- **How they show**: their slope is added to the water's ripples, so the sun's glint, the Fresnel and all of
  [Water Reflections](#water-reflections)' values move with them. What lies under is taken from the frame's picture along the ray
  bent into the water (index 1.33, at 0.6 of the bend, over 3 units of depth at most, less towards the screen's edges, never from what
  stands over the water), and the water hides up to 0.6 more of it at the flattest angle. Slopes fade out where a pixel covers more
  than 0.08 to 0.3 units, so that far rings do not glitter.
- **On dark water** (Rilgar's harbour at night) there is nothing to mirror nor to bend, and in the first game pictures the waves
  could hardly be seen. So they show by themselves too: a band of light along the crests, brighter on the side towards the sun or
  moon, in the colour of the sky or of the light there and never darker than a night's shine; fine foam where a crest is steep (a
  splash, a fast swim), which builds up, trails behind the wave and fades in about a second, only a little brighter than the water as
  lit, so dark at night (the first one, hard white patches on and off with each stroke, drew the eye at Rilgar); and, for the glints and reflections, slopes up to 2.5 times as steep around Ratchet, back to their own some
  10 units away. One value moves all three: `RAC1_REACTIVE_WATER_STRENGTH` in percent (100), also in the debug menu.
- **On every tagged sea, however the GS blends it.** Pokitaru's class 1111 is blended by its texture's alpha (ALPHA 0x44); the
  oceans and rivers (Rilgar's harbour and canals, Novalis's, Hoven's) by a fixed one (0x64), through the GS's own blend state. The
  first version put the light, the foam and the bent bottom on the 0x44 seas alone, so at Rilgar only the glints moved. With the
  option on, a 0x64 sea is composed in the shader too (flags 28 and 29 of `kV7Fs`, the alpha in FOGCOL's top byte): the same picture
  to 1 of 255. A class with several tagged textures over one another (the canals' and the rivers' two layers) gives each a part of the
  light and leaves the bottom unbent (flag 30). Other blends keep the GS's state, without waves.
- **Ratchet is always a body**, drawn or not: falling in, he was missing from the drawn mobys for some nine frames just at the surface,
  and his splash with him. The others go on from their last place when they are not seen for up to 30 frames.
- **Drawing only.** It reads the drawing's copy of the frame and writes nothing the game reads: `RAC1_RAMHASH` is the same, and online
  each player sees their own ripples. In split screen the waves are around the first view's player.
- **Off** nothing is read, made or uploaded, and the shader's new terms are behind a 0: the pictures are the same.
- OpenGL, Vulkan, Direct3D 12 and Metal have it: the heights are texture unit 31 in OpenGL, binding 10 of the lighting's set
  elsewhere. The code: `src/game/render/mrp_waves.cpp`; the shader's part `rac/look/water_glsl.h` in the engine.

**Checked** without the game only (2026-12-25): the sea's shader on software OpenGL, with the option off the same pixels as before
on three views; on, the picture's change from a frame to the next stays under one level of 255 on average at every distance. The
strengths were chosen on those pictures and are still to be judged in the game, and its cost measured on an integrated GPU.

## Grass

An option of Options > Graphics, Off (the default), Low or High, on the tfrag textures a level's file tags `grass`, with Graphics:
Enhanced only (`grass` in the preferences; item 54 of a save's block; `RAC1_GRASS` for testing). It starts from the game's own
textures - their colours stay the texture's - and adds relief and motion; a texture pack replacing those textures later gets the same
treatment. Nothing of the game's state changes (proved with `RAC1_RAMHASH`: Novalis with it on, OpenGL and Vulkan, the same hashes as
with it off).

The `grass` material on a tfrag texture with Grass on. Kept small, as the tester Anya-Thoughtmane and Daino asked: closer to what a
detail or parallax map does to give the ground depth than to a field.

- **Low: no geometry.** The ground's texel is shaded by a field of blades (one per cell, `density` a unit across, a random offset and
  height): darker between them, lighter on their tips, the tufts turned by the sun - a detail normal map computed in the shader. Its mean
  brightness is the texture's.
- **High: a few very low shells** besides: the tagged tfrags drawn again 4 times (`RAC1_GRASS_SHELLS`, the Enhancements tab), each lifted
  k / 4 of `height` (0.05 units: a few centimetres), only the blades' pixels kept. The blades are Low's own (its first grid: the same
  cells, offsets, directions and heights, 80 % of them), so a shell grows out of a tuft the relief already shows and where the shells
  fade only the relief is left: no seam between the two. Each blade is narrow and tapers to its tip, its root the ground's colour and its
  tip lighter. The blades lean with the wind and away from Ratchet's feet (`bend`). Daino's playtest asked for something between the
  first High and Low: High was made subtler (the first one drew round, darker dots, 0.45 of a cell wide at the root), not a Medium added -
  with the shells sharing Low's tufts, one step between Low and High reads as a single option growing, and a fourth value would have
  needed a new item in the saves and the preferences for little difference.
- **Only where the grass is the ground seen.** A level paints its paths over the meadow: on Novalis the dirt path is another tfrag
  texture laid on the grass's own triangles (the same depth, drawn after, blended at its edges by the vertices' alpha). Lifted, the
  shells came through it (green dots on the dirt). Now, before the shells, the tfrags are drawn again in the world's order into the
  stencil alone (no colour, no depth, a little toward the camera to pass on their own depth): the grass's pixels set it, every other
  texture's pixels clear it - a blended one (the GS's usual alpha blend, ALPHA 0x44) with the probability of its alpha, dithered on the
  screen, so a path's soft edge thins the blades out instead of cutting them; an additive one hides nothing and leaves it. The shells
  are drawn only where it is set. The grass painted into the path's own texture is not the tagged texture: it gets neither the relief
  nor the shells.
- **Fading, not culling.** Both fade per pixel with the distance (`RAC1_GRASS_DIST`, 40 units; the shells from 30 % of it: shorter and
  fewer until none) and where a blade would be under a pixel or so (no shimmering; at 2560 x 1440 that is before the distance). The
  vertex shader drops only the vertices 16 units past the distance: a triangle reaching inside it is drawn whole (before, a vertex past
  the distance + 6 dropped its triangles: a straight edge could fall where blades still stood). The straight cut Daino saw on the right
  of the dirt path was the path texture's own edge: the dots showed only through the path (on the grass they have the grass's colour)
  and stopped where its triangles end - the same with the distance at 200. The stencil removed it with the dots. The pop-in while
  walking was the old fade, from 14 to 24 units, close enough to see.
- The shells are drawn after the world and before the occlusion: the sun's shadows, the point lights and the occlusion fall on them.
  The game's drop shadows (the volumes cut to a slab around the ground) do not reach the shells' tops. A shell's pixel without a blade
  is not lit (its lighting skipped before it is discarded), nor are the stencil's.

### Tagging (Anya)

As any material: the Lights tab's surface in hand (the crosshair, a click) or the Textures tab, the type in the combo (`grass`,
`water`), its sliders live. A warning says when the option that draws the type is Off. The debug menu's **Enhancements** tab switches
every enhancement live, with its profiler stage's time (Grass: "Grass shells").

Seeded: Veldin (0) the plain's dry grass (tfrag texture 3); Novalis (1) the meadow's grass (tfrag 8); Kerwan (3) the lawn of the start's
garden (tfrag 23); Rilgar (5) the harbour (surface 879 tex 13040, a level texture) and the canals by the start (surface 831, effect
textures 42 and 41); Pokitaru (11) the sea (surface 1111 tex 22); Hoven (12) the water (surface 1901 tex 47); Novalis (1) all its water,
VU1 program 7's strips and tiles (`novalis_water.cpp`): the water at the bottom of the gorge below the start's cliffs with its waterfall
(surface 676), the river along the first walk (761) and the basins behind the railings at z 82 (678), all effect texture 44; the stream
and pools of water tiles south-west of the landing pad (751: its two base layers, 43 and 41; their second layers, 42 and 40, left as the
game draws them); the three round water columns in the blue cave (1225, tex 43). The class-0 program-7 surfaces at the landing pad are
shadow meshes, not water. (The first lines named blocks: 761's 13483 and 13619, 1225's 13483, taken then for second layers, were the
same water in another block.) Novalis's waterfalls are part of their water's strips.

## Limits

- Normals are the faces' (flat): a highlight is one facet's, coarse on round low-polygon objects.
- The puddles' and the metals' reflections are of the last frame (one frame late when the camera turns fast) and of what is on
  screen; off it, the sky colour. The water's: [Water Reflections](#water-reflections).
- No reflections of the effects and particles drawn after the world (the copy is taken before them).
- At most 254 emissive surfaces and materials a level, the `classes.txt` lines for the level's classes included (the log says so
  when there are more).
- The heat shimmer moves the picture on the lava itself (and a few pixels around its edge), not the air
  above it.

## Performance

GPU time per frame (`RAC1_FRAME_PROF=2`, the profiler's "gpu ms/frame", the mean of its last four reports;
960 x 720, Lighting on, integrated Radeon 890M), standing at the level's start:

| Place | Off | Low | High |
|---|---|---|---|
| Batalia, the start (the platform's metal, the ground's puddles far below) | 5.62 | 5.61 | 6.58 |
| Batalia, the base's ground (puddles over a fifth of the picture; `RAC1_VIEW_AT=196,186,42,214,193,36`) | 4.64 | 4.08 | 5.01 |
| Umbris, the start (the mud) | 6.56 | 6.51 | 6.79 |

The machine was shared with other GPU work while measuring: the numbers move by about half a millisecond between
runs (Low below Off is that noise). Low costs nothing measurable; High about 0.4 to 1 ms, most of it the copies of
the picture (colour and depth at the 3D's resolution) and the reflections' 20 steps where puddles fill the screen.

### Grass

GPU time per frame from the profiler's stages (`RAC1_PROFILER_DUMP=120`, the last 120 frames; integrated Radeon 890M, Lighting Medium,
the widened view filling the window): Kerwan's garden at the start (`RAC1_GOTO=3@60 RAC1_SIM_INPUT=shipskip`, frame 2640; the lawn
fills half of the picture).

| | Vulkan 2560 x 1440 | Vulkan 5120 x 1440 | OpenGL 2560 x 1440 | OpenGL 5120 x 1440 |
|---|---|---|---|---|
| Grass Low (World, against Off) | about +0.4 | within the noise | within the noise | within the noise |
| Grass High (Grass shells, 4), first version | 2.65 | 3.86 | 2.60 | 3.82 |
| Grass High, the stencil and 40 units (Grass shells) | 2.43 (2.13 before this change, measured alongside) | 4.30 (3.62) | | |
| Grass High on Novalis's start meadow (Grass shells) | 2.25 (2.28 before) | 3.20 (3.16) | 2.20 (2.22) | 3.65 (3.25) |

The machine was shared while measuring (the OpenGL numbers moved by a millisecond between runs). The grass shells cost by the
pixels of grass near the camera (each shell is shaded where it covers, its cut-outs discarded) and by the tfrags' vertices, run again per shell (4 shells cost little less than 6 did: 3.2 ms). The stencil's two passes over the tfrags
near the camera and the range pushed from 24 to 40 units cost about as much as skipping the lighting of the shells' empty pixels saves:
on Novalis (`RAC1_GOTO=1@60 RAC1_SIM_INPUT=shipskip`, frame 2640, the meadow) the same as before within the noise, on Kerwan's lawn
+0.3 ms at 2560 x 1440 and +0.7 at 5120 x 1440 (Vulkan; the OpenGL numbers of the second measure moved by more than that).
