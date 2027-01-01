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

## Bench results for tp1

SCUS-97199, 13,200 files (1,350,712,512 bytes) to 19 streams
(1,089,295,744 bytes). 2,734 distinct source files matched, 10,303 were
unreferenced by these static tables and 163 names had unsupported regions.
For the six comparison scenes every distinct replacement logged on the PC
was present in the converter's matches. Blarg also had one unused sky entry.
The 64 MiB limit applies to image storage. The slot table, small allocations
and alignment are additional. Pack data replaces some existing GX2 uploads.

Use the bench with CHOP=1 and GQR=1 for **both** builds, including fresh
references. Without GQR the paired-single path showed broken poses and
inconsistent RAM hashes. With it, emu1.sh at 360 steps on 1, 3, 8:15, 12,
6 and 0 matched dn171r on every page of RAM and scratchpad every step,
both off and on. Raw dumps at frame 95 also matched byte for byte. At
frame 300 with the pack off, used heap matched within 2 KiB. Total available
heap was 20 KiB smaller. No level stream was opened. The four shared PC
translation units built with g++-13 matched e383fef2 byte for byte.

Peak malloc arena in KiB includes the entire small heap and live large
pages. This measures neither the whole process nor the hardware's MEM2
high water mark. The two emu1 columns compare like runs. The last two
columns come from separate Cemu picture runs with the pack enabled.
Timing is for opening, validating and uploading the pack on the emulator's
filesystem. Contention raised it to 127 ms in the RAM tests. Measure
SD latency, frame time and free memory in play on hardware.

Level | emu1 off | emu1 on | pictures on | stream ms
---|---:|---:|---:|---:
0 | 296391 | 319859 | 328103 | 22
1 | 395379 | 427767 | 443687 | 28
2 | — | — | 399123 | 24
3 | 378571 | 407027 | 427123 | 32
6 | 416407 | 447683 | 472239 | 24
8 | 346499 | 386011 | 397359 | 24
12 | 360823 | 382859 | 401071 | 23
13 | — | — | 400299 | 29
18 | — | — | 423147 | 29

Blarg to Kerwan and back in 1,900 frames peaked at 523959 KiB off and 547247 KiB on. Live pack
KiB went from 53108 to zero, 57229 to zero and back to 53108. On Kerwan,
a missing stream, a different serial and a short payload each logged one
fallback, ran with originals and returned to the menu.

At frames 180 and 300, pack off matched dn171r at every pixel on all six
levels. Comparison with PC pack captures showed matching surface assignments
and no new visible alpha or mip seams. Cemu also loses triangles near
the edges on dn171r. The result still needs checking on GX2.

For emu2.sh use two RPX names for the same build. Set AX=RAC1_WIIU_PACK=0
and BX="RAC1_WIIU_PACK=1 RAC1_MULTIHERO_SPLIT=2". Repeat with split
enabled on A too. On 3:walk:1 and 8:walk:1:15 all 360 steps matched in both
comparisons. The player hash parts matched 34/34 and 33/33. In the Batalia
logs, a sky timing print split one hash at player 2 frame 2. Rejoining
the two pieces resolved the parser mismatch. With both views enabled,
the peak arena on Kerwan went from 381527 to 409631 KiB and on Batalia
from 348719 to 388691 KiB.

The two-hero comparison against dn171r differs from steps 91 and 121.
The split branch already differs there. Against its sp2fr build, the
pack build matched every step and hash part in both levels. These are
offline checks of the state shared in multiplayer. They do not test
network admission between different build IDs. No compatibility alias
was added.

On Kerwan, Toasty stayed selected with and without the pack. The two
views showed Toasty and Pseudo-Rivet on the correct players with a single
387-slot level stream. Both the solo and split skin runs returned to the menu.
