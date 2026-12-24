"""Compare two runs' portable part hashes ([canon] lines, RAC1_SIM_CANON_LOG): per frame, the parts that differ.

usage: canon_diff.py <log a> <log b> [--first N]: the first frames where they differ, and per part the frame it first differs
"""
import re
import sys


def read(path):
    out = {}
    for line in open(path, errors="replace"):
        m = re.match(r"\[canon\] frame (\d+) level (\d+):(.*)", line)
        if m:
            out[int(m.group(1))] = (int(m.group(2)), dict(kv.split("=") for kv in m.group(3).split()))
    return out


a, b = read(sys.argv[1]), read(sys.argv[2])
first = {}
same = 0
for f in sorted(set(a) & set(b)):
    (la, pa), (lb, pb) = a[f], b[f]
    diff = [k for k in pa if pb.get(k) != pa[k]] + [k for k in pb if k not in pa]
    if not diff:
        same += 1
    for k in diff:
        first.setdefault(k, f)
print(f"frames compared {len(set(a) & set(b))}, equal {same}")
for k, f in sorted(first.items(), key=lambda kv: kv[1]):
    print(f"  {k}: first differs at frame {f}")
