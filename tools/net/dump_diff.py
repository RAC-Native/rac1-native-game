#!/usr/bin/env python3
"""Compare two EE memory dumps written by RAC1_NET_DUMP_TICKS (EE RAM, then the 16 KB scratchpad).

Prints each differing range (merged when closer than --gap bytes) with its size and the first differing words, so a
desync's bytes can be named against the game's map. Usage: dump_diff.py host1380.bin guest1380.bin [--gap 64] [--max 200]
"""
import argparse
import struct
import sys

SPR = 16 * 1024


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--gap", type=int, default=64, help="merge differences closer than this many bytes")
    ap.add_argument("--max", type=int, default=200, help="ranges printed at most")
    args = ap.parse_args()
    a = open(args.a, "rb").read()
    b = open(args.b, "rb").read()
    if len(a) != len(b):
        print(f"sizes differ: {len(a)} vs {len(b)}")
        return 1
    ram = len(a) - SPR
    n = len(a)
    # (the differing bytes, found page by page: a byte loop over 32 MB is slow in Python)
    diffs = []
    for p in range(0, n, 4096):
        if a[p:p + 4096] != b[p:p + 4096]:
            diffs.extend(k for k in range(p, min(p + 4096, n)) if a[k] != b[k])
    ranges = []
    for k in diffs:
        if ranges and k - ranges[-1][1] < args.gap:
            ranges[-1][1] = k + 1
        else:
            ranges.append([k, k + 1])
    total = sum(e - s for s, e in ranges)
    print(f"{len(ranges)} differing ranges, {total} bytes in all")
    for s, e in ranges[: args.max]:
        where = f"EE 0x{s:07x}" if s < ram else f"SPR 0x{s - ram:04x}"
        w0 = s & ~3
        wa = " ".join(f"{struct.unpack_from('<I', a, k)[0]:08x}" for k in range(w0, min(w0 + 16, n - 3), 4))
        wb = " ".join(f"{struct.unpack_from('<I', b, k)[0]:08x}" for k in range(w0, min(w0 + 16, n - 3), 4))
        print(f"{where} +{e - s:<6} a: {wa}\n{'':20}b: {wb}")
    if len(ranges) > args.max:
        print(f"... {len(ranges) - args.max} more")
    return 0


if __name__ == "__main__":
    sys.exit(main())
