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
BC1 for opaque native surfaces, BC3 for cutouts and all GS surfaces (even a
solid model needs constant alpha 128 for fades, BC1 supplies 255). Count a name
once per shader convention, with a separate sky array. Count names across tables
only once in the names column. This measures exact full-chain or base PCSX2
matches, excluding regions and dynamic GS draws. For example, all 310 distinct
model and world names logged by the PC on Kerwan matched here, plus two skies.

Level | names | full | 512 | 256 | 128 | 2x | tiled MiB
---|---:|---:|---:|---:|---:|---:|---:
0 | 308 | 81.72 | 62.47 | 24.15 | 6.51 | 20.44 | 63.89
1 | 344 | 91.49 | 81.74 | 30.55 | 8.07 | 22.88 | 63.77
2 | 307 | 107.18 | 89.68 | 28.05 | 7.52 | 26.80 | 63.81
3 | 312 | 83.70 | 73.20 | 24.07 | 6.73 | 20.93 | 63.92
4 | 291 | 74.74 | 62.24 | 24.61 | 6.64 | 18.69 | 63.70
5 | 269 | 64.72 | 53.22 | 22.34 | 6.18 | 16.18 | 54.56
6 | 246 | 69.24 | 62.24 | 22.74 | 6.17 | 17.31 | 63.58
7 | 231 | 72.24 | 58.74 | 19.36 | 5.27 | 18.06 | 59.88
8 | 319 | 90.72 | 78.91 | 27.27 | 7.42 | 22.69 | 63.79
9 | 231 | 69.28 | 56.78 | 19.66 | 5.38 | 17.33 | 57.96
10 | 283 | 75.47 | 65.72 | 24.03 | 6.42 | 18.87 | 63.88
11 | 296 | 80.07 | 68.32 | 24.13 | 6.65 | 20.02 | 63.79
12 | 348 | 83.22 | 69.16 | 26.95 | 7.78 | 20.81 | 63.87
13 | 305 | 96.26 | 84.26 | 26.51 | 6.95 | 24.07 | 63.77
14 | 272 | 69.55 | 60.05 | 22.42 | 6.08 | 17.39 | 61.37
15 | 318 | 84.49 | 75.99 | 28.36 | 7.58 | 21.13 | 63.89
16 | 303 | 86.18 | 75.43 | 25.74 | 7.01 | 21.55 | 63.98
17 | 266 | 79.15 | 67.15 | 22.90 | 6.15 | 19.79 | 63.99
18 | 357 | 102.09 | 84.72 | 32.00 | 8.63 | 25.53 | 63.86
