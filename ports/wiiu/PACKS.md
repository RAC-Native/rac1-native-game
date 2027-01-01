# Texture packs on Wii U

## Budget

Use 64 MiB for one planet's tiled payload. On hardware the app sees 914 MB of MEM2
(OSGetMemBound, PERFORMANCE.md). Even taking the reported 746 MB Blarg peak
against that limit leaves 168 MB. More directly, the port's heap counters in the
Blarg tour (yp_6, frame 2700) still show 232114 KiB free, largest piece 218976 KiB.
The two-hero sv2t runs bottom out at 250605 KiB sampled. Those are samples,
not peak guarantees. Keep roughly 100 MB of the smaller estimate for fragmentation,
transitions, network and a second view. Both players use the same arrays.

Measured with the SCUS-97199 MRP tables, four armors and the sky records in each
level WAD. Each column includes a chain down to 1x1, rounding to whole BC blocks.
Full through 2x are tight MiB, 2x caps each axis at twice the disc dimension.
The last column includes GX2 8x8-block microtiles. Start at longest side 512,
halve the most expensive remaining chain until it fits. No match is evicted.
BC1 for opaque native surfaces (including flat 128 planes with DXT5 ringing
within 126–130 that reach 128), BC3 for cutouts and all GS surfaces (even a
solid model needs constant alpha 128 for fades, BC1 supplies 255). Count a name
once per shader convention, with a separate sky array. Count names across tables
only once in the names column. This measures exact full-chain or base PCSX2
matches, excluding regions and dynamic GS draws. For example, all 310 distinct
model and world names logged by the PC on Kerwan matched here, plus two skies.

Level | names | full | 512 | 256 | 128 | 2x | tiled MiB
---|---:|---:|---:|---:|---:|---:|---:
0 | 308 | 66.09 | 46.84 | 18.03 | 4.89 | 16.53 | 47.91
1 | 344 | 69.66 | 59.91 | 23.10 | 6.15 | 17.42 | 61.28
2 | 307 | 85.31 | 68.31 | 22.06 | 5.93 | 21.33 | 63.85
3 | 312 | 65.19 | 54.69 | 19.19 | 5.44 | 16.30 | 55.89
4 | 291 | 61.14 | 48.64 | 19.02 | 5.17 | 15.29 | 49.79
5 | 269 | 54.49 | 42.99 | 17.49 | 4.89 | 13.63 | 44.05
6 | 246 | 57.77 | 50.77 | 18.52 | 5.05 | 14.45 | 51.86
7 | 231 | 61.09 | 47.59 | 16.09 | 4.43 | 15.28 | 48.55
8 | 319 | 73.45 | 61.64 | 21.50 | 5.84 | 18.37 | 62.93
9 | 231 | 57.67 | 45.17 | 15.92 | 4.32 | 14.42 | 46.11
10 | 283 | 62.03 | 52.28 | 19.59 | 5.23 | 15.51 | 53.43
11 | 296 | 63.07 | 51.32 | 18.76 | 5.21 | 15.77 | 52.48
12 | 348 | 65.00 | 50.93 | 20.11 | 5.84 | 16.25 | 52.22
13 | 305 | 74.88 | 62.88 | 20.51 | 5.41 | 18.73 | 63.81
14 | 272 | 55.63 | 46.13 | 17.26 | 4.69 | 13.91 | 47.15
15 | 318 | 65.62 | 57.12 | 21.62 | 5.84 | 16.41 | 58.39
16 | 303 | 69.61 | 58.86 | 20.79 | 5.72 | 17.41 | 60.13
17 | 266 | 64.28 | 53.78 | 18.78 | 5.06 | 16.07 | 54.88
18 | 357 | 84.56 | 67.19 | 25.22 | 6.82 | 21.15 | 63.93

## Converting your own pack

Run from the root of a Linux checkout after setup has extracted your disc and
generated its MRP tables. Use Python 3 with numpy, Pillow with DDS DXT writing
(tested with 12.2), the system libxxhash.so.0 and a C++20 compiler.

```sh
g++ -std=c++20 -O2 -Isrc ports/wiiu/tools/pack_sky.cpp src/formats/level_core.cpp src/formats/scene_wad.cpp -o /tmp/pack-sky
python3 ports/wiiu/tools/pack.py assets /path/to/SCUS-97199 --sky /tmp/pack-sky --out /path/to/output
```

Choose the serial folder for your disc, containing replacements/ with PCSX2
T8 DDS or PNG files (GS alpha, power-of-two dimensions). Unzip archives first.
Omit --out for the survey. An interrupted conversion can be run again. It checks
input and output digests before reusing a complete level. Only put the 19
levelN.tp files in rac1-native/packs/ on your own card. Keep the .sha256
receipts on the PC. Never distribute the converted artwork.

The converter reports unsupported files and the number of unreferenced keys.
Names with a region, including UI crops, are outside the level tables. Names
for alternate mip ranges or palettes do not stand in for unmatched textures.

## Playing

At the title, open Options > Mods > HD texture pack. The row appears when
the packs directory exists. A change takes effect on the next launch, like
the other mods. The choice defaults to off and lives in config/texture_pack.txt.
RAC1_WIIU_PACK=1 or 0 overrides it for one launch.

Each TP02 file starts with the disc serial, level number and bounded counts.
All metadata words are big endian. Array descriptors carry the renderer group,
dimensions, format, depth and payload length. The slot table maps (table,
index) to an array slice and checks the original dimensions. Sky entries use
a fingerprint of the original palette and indices taken only on a cache miss.
The stream after the tables is mip-major with each slice in GX2 1D thin tiles.
The port checks sizes against GX2 before reading directly into aligned storage.
A failed load discards the entire level's replacements.

Only the native world, the model renderer (including armors) and cached sky
buckets participate. The flight, title, mods with custom levels, far shrub
billboards, particles, animated GS uploads, 2D and render targets retain
their existing paths. Region replacement would need a separate dynamic GS
matcher. Player skins still substitute their own buckets after model lookup.
With the option on, file read-ahead continues but model and native geometry
construction waits for the level's array assignments. The pack load timer
covers validation, reading and cache writeback. Measure the whole transition
as well to see the cost of the deferred work.
