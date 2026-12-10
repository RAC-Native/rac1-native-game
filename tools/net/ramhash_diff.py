#!/usr/bin/env python3
"""Compare two RAC1_RAMHASH files frame by frame (testing: two machines of one online game, src/_devtools/dev_net_lobby.h).

Each file holds, per game frame, 8,196 little-endian u64: the hashes of the game's 32 MB of EE RAM in 4 KB pages, then of
the scratchpad's four pages (src/host/orig_main.cpp, ram_hash_frame). Prints the first frame that differs, how many
frames differ, and the pages that differ most often (as EE addresses).

  tools/net/ramhash_diff.py host.bin guest.bin [--from <frame>] [--top <n>]
"""
import argparse
import array
import collections
import sys

PAGES = 8192 + 4
FRAME = PAGES * 8


def page_name(p):
    return f"0x{p * 4096:08x}" if p < 8192 else f"scratchpad 0x{0x70000000 + (p - 8192) * 4096:08x}"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--from", dest="start", type=int, default=0, help="the first game frame compared (default 0)")
    ap.add_argument("--top", type=int, default=20, help="how many of the most often differing pages to list")
    args = ap.parse_args()
    with open(args.a, "rb") as fa, open(args.b, "rb") as fb:
        fa.seek(args.start * FRAME)
        fb.seek(args.start * FRAME)
        frame = args.start
        first = None
        differing = 0
        counts = collections.Counter()
        first_pages = []
        while True:
            x, y = fa.read(FRAME), fb.read(FRAME)
            if len(x) < FRAME or len(y) < FRAME:
                break
            if x != y:
                ha, hb = array.array("Q", x), array.array("Q", y)
                pages = [p for p in range(PAGES) if ha[p] != hb[p]]
                counts.update(pages)
                differing += 1
                if first is None:
                    first = frame
                    first_pages = pages
            frame += 1
    compared = frame - args.start
    if first is None:
        print(f"identical: {compared} frames compared (from frame {args.start})")
        return 0
    print(f"{differing} of {compared} frames differ (from frame {args.start}); the first is frame {first}, "
          f"{len(first_pages)} pages: {', '.join(page_name(p) for p in first_pages[:16])}{' ...' if len(first_pages) > 16 else ''}")
    print("the pages that differ most often:")
    for p, n in counts.most_common(args.top):
        print(f"  {page_name(p)}: {n} frames")
    return 1


if __name__ == "__main__":
    sys.exit(main())
