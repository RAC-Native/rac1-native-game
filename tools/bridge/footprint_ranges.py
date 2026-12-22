#!/usr/bin/env python3
"""A stage's ranges from a hero footprint report, as a bridge guard ranges file (docs/multi-hero.md section 13).

  footprint_ranges.py <footprint.txt> [--stage render] [--level N] [--no-spr] [--min-bytes 1] > ranges.txt

The footprint probe (RAC1_HERO_FOOTPRINT, src/_devtools/dev_hero_footprint.h) lists the bytes each stage changed. This
writes one stage's (by default the drawing's, render_frame) as RAC1_BRIDGE_RANGES lines, so that a second run of the same
deterministic recipe with RAC1_BRIDGE_GUARD=census counts who reads them: a reader outside the drawing is a place where
the simulation reads what the drawing wrote (the reason two machines drawing different views part).

  ov:<lo>..<hi>    Veldin's overlay addresses: a translated range (`name lo hi`)
  main:<lo>..<hi>  below the overlay: absolute (`name! lo hi`)
  lv:<lo>..<hi>    a level's own data, absolute on that level only: kept for --level N (the level of the census run)
  scratchpad       the stage's scratchpad bytes are not in the report as ranges; with spr (the default) the scratchpad's
                   first 16 KB is one more absolute range, `spr! 0x70000000 0x70004000`
The moby records' bytes (by offset only in the report) are not written: their addresses differ per level.
"""
import argparse
import re
import sys

LINE = re.compile(r"(main|ov|lv|moby0|link):0x([0-9a-f]+)\.\.0x([0-9a-f]+)\s+(\d+)\s+(\d+)\s+(.*)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("report")
    ap.add_argument("--stage", default="render", help="the stage's name as its section starts (mobys, hero, camera, hud, render)")
    ap.add_argument("--level", type=int, default=None, help="keep a level's own data ranges (lv:) of this level")
    ap.add_argument("--no-spr", action="store_true", help="leave the scratchpad out")
    ap.add_argument("--min-bytes", type=int, default=1)
    a = ap.parse_args()
    out, section = [], None
    with open(a.report) as f:
        for line in f:
            if line.startswith("## "):
                section = line[3:].split()[0]
                continue
            if section != a.stage:
                continue
            m = LINE.match(line)
            if not m:
                continue
            place, lo, hi, n, label = m.group(1), int(m.group(2), 16), int(m.group(3), 16), int(m.group(4)), m.group(6)
            if n < a.min_bytes:
                continue
            if place == "ov":
                out.append(f"{a.stage}_ov {lo:#x} {hi:#x}")
            elif place == "main":
                out.append(f"{a.stage}_main! {lo:#x} {hi:#x}")
            elif place == "lv":
                lm = re.search(r"level (\d+) data", label)
                if a.level is not None and lm and int(lm.group(1)) == a.level:
                    out.append(f"{a.stage}_lv{a.level}! {lo:#x} {hi:#x}")
    if not a.no_spr:
        out.append(f"{a.stage}_spr! 0x70000000 0x70004000")
    if not out:
        sys.exit(f"no ranges for stage {a.stage!r} in {a.report}")
    print(f"# {len(out)} ranges: the {a.stage} stage's changed bytes, from {a.report} (tools/bridge/footprint_ranges.py)")
    print("\n".join(out))


if __name__ == "__main__":
    main()
