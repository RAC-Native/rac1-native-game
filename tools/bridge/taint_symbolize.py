#!/usr/bin/env python3
"""The "[taint]" lines of RAC1_BRIDGE_TAINT=2 with their call stacks named (docs/multi-hero.md section 16).

  taint_symbolize.py <log> --binary build/rac1-native [--depth 6] > taint_reads.txt

Each line of the log is a word the drawing (render_frame) wrote last, read outside the drawing for the first time, with
its call stack as offsets from rac1_bridge_guard_anchor (src/game/bridge/guard.cpp). This adds the anchor's address from
`nm` and names each frame with `addr2line -f -C`, skipping the memory accessors, then groups the words by the first
named frame that is not an accessor: one block per reading function, its words and one sample stack.
"""
import argparse
import collections
import re
import subprocess
import sys

ACCESSORS = re.compile(r"ee_ram_ptr|ee_read|ee_write|\blw[uc1]?\b|\blh[u]?\b|\blb[u]?\b|\blq4?\b|\bld\b|bridge_|taint_|guard_")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log")
    ap.add_argument("--binary", required=True)
    ap.add_argument("--depth", type=int, default=6)
    a = ap.parse_args()
    nm = subprocess.run(["nm", "-C", a.binary], capture_output=True, text=True, check=True).stdout
    anchor = None
    for line in nm.splitlines():
        if line.endswith(" rac1_bridge_guard_anchor"):
            anchor = int(line.split()[0], 16)
    if anchor is None:
        sys.exit("rac1_bridge_guard_anchor not in the binary's symbols")
    reads = []  # (word, [offsets])
    for line in open(a.log, errors="replace"):
        # (tolerant: a line another thread's output cut into is skipped, or read up to the first word that is not a number)
        m = re.search(r"\[taint\] read (0x[0-9a-f]+):((?: [+-]\d+)*)", line)
        if m:
            offs = [int(x) for x in m.group(2).split()]
            if offs:
                reads.append((int(m.group(1), 16), offs))
    addrs = sorted({anchor + o - 1 for _, offs in reads for o in offs})  # (-1: inside the call, not after it)
    names = {}
    if addrs:
        out = subprocess.run(["addr2line", "-f", "-C", "-e", a.binary] + [hex(x) for x in addrs],
                             capture_output=True, text=True, check=True).stdout.splitlines()
        for k, x in enumerate(addrs):  # (two lines per address: the function, then file:line)
            fn, loc = out[2 * k], out[2 * k + 1]
            names[x] = [f"{fn} ({loc.split('/')[-1]})"]
    groups = collections.OrderedDict()
    for word, offs in reads:
        stack = [names.get(anchor + o - 1, ["?"])[0] for o in offs][: a.depth + 4]
        reader = next((f for f in stack if not ACCESSORS.search(f.split(" (")[0])), stack[0] if stack else "?")
        groups.setdefault(reader, []).append((word, stack))
    for reader, items in sorted(groups.items(), key=lambda kv: -len(kv[1])):
        words = sorted({w for w, _ in items})
        print(f"{len(words):6d} words  {reader}")
        print("        " + " ".join(f"{w:08x}" for w in words[:24]) + (" ..." if len(words) > 24 else ""))
        for f in items[0][1][: a.depth]:
            print(f"          {f}")


if __name__ == "__main__":
    main()
