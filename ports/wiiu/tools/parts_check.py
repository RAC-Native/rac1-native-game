#!/usr/bin/env python3
"""Who touches a part of a player's context without asking for it (src/game/ovl/player_parts.h).

    parts_check.py <the program's .elf, not stripped> [--maps <assets/generated/overlay_map>] [--all] [--list]

In the moby pass the parts of tools/bridge/player_parts.txt stay the last player's until something calls player_parts_need. A function that
reads one without the call reads another player's: with several players every machine then goes its own way. This looks through the whole program,
which a run of the game never does: every function that names an address of a part (through the linker's records of the overlays' addresses, or
as a constant of the code) and has no test of the part's bit. The ones that run outside the pass, where a context is whole, are in
parts_outside.txt beside this file, each with the parts it names. Anything else is printed, and the exit code is 1: give it the call, or, once it is
sure that no moby's update gets there, a line in that file. To be run after every merge of dev.

What it cannot see: an address that comes from the caller or from the game's memory, and a call made by the function's caller only (printed). The
PC's RAC1_BRIDGE_GUARD=trap sees those, on what a run gets to. --all prints the functions of parts_outside.txt as well, --list writes such a file
of all that is found."""
import argparse, bisect, collections, os, re, struct, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
HOST = 0x38000000  # (where the console has the game's memory: RAC_PS2_EE_DIRECT_BASE)
OVERLAYS = 0x15ef00  # (from here on each level has its own copy of the objects, at its own addresses)


class Elf:
    def __init__(self, path):
        self.d = d = Path(path).read_bytes()
        at, count, strings = struct.unpack_from('>I', d, 0x20)[0], *struct.unpack_from('>HH', d, 0x30)
        heads = [struct.unpack_from('>10I', d, at + i * 40) for i in range(count)]
        self.section = {self.text_at(heads[strings][4] + h[0]): (i, h) for i, h in enumerate(heads)}
        for need in ('.symtab', '.rela.text'):
            if need not in self.section:
                sys.exit('%s: no %s (linked without -q, or stripped)' % (path, need))
        table = self.section['.symtab'][1]
        names = heads[table[6]][4]
        self.symbols = [(self.text_at(names + s[0]) if s[0] else '', s) for s in struct.iter_unpack('>IIIBBH', d[table[4]:table[4] + table[5]])]
        number, text = self.section['.text']
        self.base, self.code = text[3], struct.unpack_from('>%dI' % (text[5] // 4), d, text[4])
        self.functions = sorted((s[1], s[2], n) for n, s in self.symbols if s[5] == number and s[3] & 15 == 2 and s[2])
        self.starts = [f[0] for f in self.functions]

    def text_at(self, o):
        return self.d[o:self.d.index(b'\0', o)].decode()

    def function(self, a):
        i = bisect.bisect_right(self.starts, a) - 1
        return self.functions[i][2] if i >= 0 and a < self.functions[i][0] + self.functions[i][1] else '?%x' % a

    def relocations(self):
        head = self.section['.rela.text'][1]
        for at, info, _ in struct.iter_unpack('>IIi', self.d[head[4]:head[4] + head[5]]):
            yield at & ~3, info >> 8


class Level:
    """A level's addresses: from Veldin's (OV) and from the disc's own on that level (LVL_ADDR), overlay_map/."""

    def __init__(self, maps, n):
        self.same, self.pieces, self.runs = {}, [], []
        for w in (l.split() for l in (maps / ('region_level%d.txt' % n)).open()):
            if len(w) == 4 and w[0] in ('code', 'data', 'gap', 'var') and w[3][0] in '+-':
                self.runs.append((int(w[1], 16), int(w[2], 16), int(w[3], 16)))
        for w in (l.split() for l in (maps / ('level%d.txt' % n)).open()):
            if w and w[0] == 'data':
                self.same[int(w[1], 16)] = int(w[2], 16)
        if n:
            for w in (l.split() for l in (maps / ('level%d.ext' % n)).open()):
                if w and w[0] == 'ext':
                    self.pieces.append((int(w[1], 16), int(w[2], 16), int(w[3], 16)))
        self.keys = sorted(self.same)

    def of_veldin(self, a):
        if a in self.same:
            return self.same[a]
        for veldin, here, size in self.pieces:
            if veldin <= a < veldin + size:
                return a - veldin + here
        i = bisect.bisect_right(self.keys, a) - 1
        return a - self.keys[i] + self.same[self.keys[i]] if i >= 0 else a

    def of_disc(self, a):
        return next((a + d for lo, hi, d in self.runs if lo <= a < hi), None)


def parts_and_ranges():
    bits = {n: int(v) for n, v in re.findall(r'kPart(\w+) = (\d+)', (ROOT / 'src/game/ovl/player_parts.h').read_text())}
    ranges = []
    for line in (ROOT / 'tools/bridge/player_parts.txt').open():
        w, _, part = line.partition('#')
        if w.strip() and part.strip():
            name, lo, hi = w.split()
            ranges.append((part.strip(), int(lo, 16), int(hi, 16)))
    return bits, ranges


def named(elf, ranges, maps):
    """{function: the parts it names an address of}"""
    out = collections.defaultdict(set)
    word = re.compile(r'6OvWordILi(n?\d+)ELj(\d+)EE1vE')
    words = {}
    for k, (n, _) in enumerate(elf.symbols):
        m = word.search(n) if 'OvWord' in n else None
        if m:
            words[k] = (int(m[1].replace('n', '-')), int(m[2]))
    levels = {}
    for at, k in elf.relocations():
        if k not in words or words[k][0] == 100:  # (100: a table of its own, no address of the game's)
            continue
        n, a = words[k]
        if n < 0:
            found = (p for p, lo, hi in ranges if lo <= a < hi)
        else:
            if n not in levels:
                levels[n] = Level(maps, n)
                levels[n].ranges = [(p, levels[n].of_veldin(lo), hi - lo) for p, lo, hi in ranges if lo >= OVERLAYS]
            here = levels[n].of_disc(a)
            found = (p for p, lo, size in levels[n].ranges if here is not None and lo <= here < lo + size)
        for p in found:
            out[elf.function(at)].add(p)
    # the base program's: lis, then an addi, a load or a store
    low = [r for r in ranges if r[1] < OVERLAYS]
    highs = {(x + b + 0x8000) >> 16 & 0xffff for _, lo, hi in low for x in range(lo & ~0xfff, hi + 0x1000, 0x1000) for b in (0, HOST)}
    here, half, whole, seen = None, {}, {}, set()
    linked = {at for at, _ in elf.relocations()}  # (an address of the program's own: the linker filled it in)

    def note(v, i):
        v &= 0xffffffff
        v -= HOST if v >= HOST else 0
        for p, lo, hi in low:
            if lo <= v < hi:
                out[elf.function(elf.base + i * 4)].add(p)

    for i, w in enumerate(elf.code):
        f = bisect.bisect_right(elf.starts, elf.base + i * 4)
        if f != here:
            here, half, whole, seen = f, {}, {}, set()
        op, rt, ra, im = w >> 26, w >> 21 & 31, w >> 16 & 31, w & 0xffff
        own = elf.base + i * 4 in linked
        si = im - 0x10000 if im & 0x8000 else im
        if op == 15 and (ra == 0 or im in highs):  # (lis, or addis over an index)
            whole.pop(rt, None)
            half.pop(rt, None)
            if im in highs and not own:
                half[rt] = im << 16
                seen.add(im << 16)
            continue
        new = None
        if ra and not own and (op == 14 or 32 <= op <= 55):
            for regs in (half, whole):
                if ra in regs:
                    note(regs[ra] + si, i)
                    new = regs[ra] + si if op == 14 else None
            if op == 14 and new is None and ra not in (1, 2, 13):  # (its upper half kept on the stack in between)
                for h in seen:
                    note(h + si, i)
        if op in (7, 8, 12, 13, 14, 32, 33, 34, 35, 40, 41, 42, 43):
            half.pop(rt, None)
            whole.pop(rt, None)
        if new is not None:
            whole[rt] = new
    return out


def asked(elf, bits):
    """{function: the bits of g_player_parts_away it tests}"""
    away = {k for k, (n, _) in enumerate(elf.symbols) if n == '_ZN4rac119g_player_parts_awayE'}
    out = collections.defaultdict(int)
    for at, k in elf.relocations():
        if k not in away:
            continue
        i = (at - elf.base) // 4
        w, f = elf.code[i], elf.function(at)
        if w >> 26 != 32:  # (its address, for a loop: the bits not read here)
            continue
        r = w >> 21 & 31
        for w in elf.code[i + 1:i + 40]:  # (andi. or rlwinm. of the word, wherever the compiler put it)
            if w >> 26 == 28 and w >> 21 & 31 == r:
                out[f] |= w & 0xffff
            elif w >> 26 == 21 and w >> 21 & 31 == r and w >> 11 & 31 == 0:
                first, last = w >> 6 & 31, w >> 1 & 31
                out[f] |= sum(1 << 31 - b for b in range(first, last + 1))
    return out


def short(name):
    """A function's name without its namespace and arguments; a lambda or a handler goes by the function it is in."""
    name = name.replace('(anonymous namespace)::', '').replace('rac1::', '')
    m = re.match(r'std::_Function_handler<.*?\), (.*)', name)
    return re.sub(r'\(.*| \[clone.*', '', m[1] if m else name).strip()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('elf')
    ap.add_argument('--maps', type=Path, default=ROOT / 'assets/generated/overlay_map')
    ap.add_argument('--all', action='store_true')
    ap.add_argument('--list', action='store_true')
    a = ap.parse_args()
    bits, ranges = parts_and_ranges()
    elf = Elf(a.elf)
    tested = asked(elf, bits)
    left = {f: {p for p in parts if not tested[f] & bits[p]} for f, parts in named(elf, ranges, a.maps).items()}
    order = sorted(f for f in left if left[f])
    tool = Path(os.environ.get('DEVKITPRO', '/opt/devkitpro')) / 'devkitPPC/bin/powerpc-eabi-c++filt'
    plain = subprocess.run([str(tool)], input='\n'.join(order), capture_output=True, text=True, check=True).stdout.split('\n')
    found = collections.defaultdict(set)
    for f, n in zip(order, plain):
        found[short(n)] |= left[f]
    if a.list:
        print('\n'.join('%-56s %s' % (n, ' '.join(sorted(found[n]))) for n in sorted(found)))
        return 0
    outside = collections.defaultdict(set)
    for line in (Path(__file__).with_name('parts_outside.txt')).open():
        line = line.split('#')[0].rstrip()
        if line:
            name, parts = re.match(r'(.*?)\s{2,}(.*)', line + ' ').groups()
            outside[name] |= set(parts.split())
    bad = {n: p - outside[n] for n, p in found.items() if p - outside[n]}
    for n in sorted(found if a.all else bad):
        print('%-56s %s' % (n, ' '.join(sorted(found[n] if a.all else bad[n]))))
    print('%d functions name a part without asking for it, %d of them not in parts_outside.txt' % (len(found), len(bad)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
