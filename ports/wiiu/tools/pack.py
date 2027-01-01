"""Plan GX2 texture arrays from the player's extracted assets and PCSX2 replacements."""
import argparse
import ctypes
import functools
from pathlib import Path
import re
import struct
import subprocess

import numpy as np
from PIL import Image

MIB = 1 << 20
BUDGET = 64 * MIB
KINDS = ('tfrag', 'tie', 'shrub', 'moby', 'sky')
xxh = ctypes.CDLL('libxxhash.so.0').XXH3_64bits
xxh.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
xxh.restype = ctypes.c_uint64


def digest(data):
    return xxh(data, len(data))


def textures(path):
    data = path.read_bytes()
    magic, version, count = struct.unpack_from('<4sII', data)
    if (magic, version) != (b'MRPT', 1):
        raise ValueError(path)
    at = 12
    for _ in range(count):
        _, w, h = struct.unpack_from('<III', data, at)
        pal = data[at+12:at+1036]
        n, = struct.unpack_from('<I', data, at+1036)
        at += 1040
        levels = []
        for _ in range(n):
            size, = struct.unpack_from('<I', data, at)
            levels.append(data[at+4:at+4+size])
            at += size+4
        yield w, h, pal, levels
    if at != len(data):
        raise ValueError(path)


def models(root, folder):
    yield from textures(root / folder / 'textures.mrpt')
    for k in range(4):
        for _, _, _, (raw, *_) in textures(root / 'armor' / f'{k}.mrpt'):
            w, h = struct.unpack_from('<II', raw, 24)
            at, levels = 0x430, []
            for l in range(4):
                size = (w >> l) * (h >> l)
                if at + size > len(raw):
                    break
                levels.append(raw[at:at+size])
                at += size
            yield w, h, raw[48:0x430], levels


def sky(helper, assets, level):
    wad = assets / 'disc' / 'levels' / f'level{level:02d}' / 'data.wad'
    data = subprocess.check_output([helper, wad])
    if data:
        count, table, base = struct.unpack_from('<H2xII', data, 12)
        for i in range(count):
            p, t, w, h = struct.unpack_from('<4I', data, table + i*16)
            yield w, h, data[base+p:base+p+1024], [data[base+t:base+t+w*h]]


# Engine texture_packs/packs.cpp identify(): T8 blocks and CSM1 CLUT order.
y, x = np.indices((16, 16))
ORDER = np.argsort(((y//4)*64 + (x&1)*4 + (x&2)*8 + ((x ^ y ^ (y<<1)) & 4)*8
                   + (x//8)*2 + ((y>>1)&1) + (y&1)*8).ravel())
CLUT = [i ^ 24 if (i & 24) in (8, 16) else i for i in range(256)]


def keys(w, h, pal, levels):
    if not (0 < w <= 1024 and 0 < h <= 1024) or w & (w-1) or h & (h-1):
        return []
    bits = 19 | ((w.bit_length()-1) << 6) | ((h.bit_length()-1) << 10)
    clut = digest(np.frombuffer(pal, 'V4')[CLUT].tobytes())
    data = bytearray()
    for rows in levels[:4]:
        if not w or not h or len(rows) != w*h:
            break
        if min(w, h) >= 16:
            blocks = np.frombuffer(rows, 'u1').reshape(h//16, 16, w//16, 16)
            rows = blocks.transpose(0, 2, 1, 3).reshape(-1, 256)[:, ORDER].tobytes()
        data.extend(rows)
        if len(data) == len(rows):
            base = digest(rows), clut, bits
        w //= 2
        h //= 2
    return [(digest(bytes(data)), clut, bits), base] if data else []


@functools.cache
def info(path):
    try:
        with Image.open(path) as im:
            w, h = im.size
            if max(w, h) <= 8192 and not (w & (w-1) or h & (h-1)):
                return w, h, im.convert('RGBA').getchannel('A').getextrema()[0] >= 128
    except (OSError, ValueError, NotImplementedError):
        pass
    print('skip unreadable or unsupported', path)


def sources(pack):
    files = {}
    for p in sorted((pack / 'replacements').rglob('*')):
        if not p.is_file():
            continue
        m = re.fullmatch(r'([\da-f]{1,16})-([\da-f]{1,16})-([\da-f]{1,8})\.(?:dds|png)', p.name.lower())
        if not m:
            print('skip unsupported name', p)
            continue
        a, b, c = (int(s, 16) for s in m.groups())
        key = a, b, c & ~0x4000
        if key in files:
            print('skip duplicate', p)
        else:
            files[key] = p
    if not files:
        raise ValueError('no PCSX2 T8 replacements')
    return files


def match(args, files, level):
    root = args.assets / 'generated/mrp'
    folder = f'level{level}'
    tables = [textures(root / 'world' / folder / f'textures_{k}.mrpt') for k in KINDS[:3]]
    tables += [models(root / 'moby', folder), sky(args.sky, args.assets, level)]
    images = {}
    for kind, table in enumerate(tables):
        for i, (w, h, pal, levels) in enumerate(table):
            path = next((files[k] for k in keys(w, h, pal, levels) if k in files), None)
            if path and info(path):
                # Native world uses normalized alpha. Moby and sky use raw GS alpha.
                group = max(2, kind)
                slot = i
                if kind == 4:
                    slot = 2166136261
                    for v in pal + levels[0]:
                        slot = ((slot ^ v) * 16777619) & 0xffffffff
                images.setdefault((group, path), []).append((kind, slot, w, h))
    return images


def chain(w, h):
    while True:
        yield w, h
        if w == h == 1:
            return
        w, h = max(1, w//2), max(1, h//2)


def cost(w, h, bc1, tiled):
    unit = 32 if tiled else 4
    return sum(((x+unit-1)//unit)*((y+unit-1)//unit) * (unit//4)**2 * (8 if bc1 else 16)
               for x, y in chain(w, h))


def plan(images, cap):
    sizes = {}
    for key, slots in images.items():
        group, path = key
        w, h, opaque = info(path)
        a, b = (2*slots[0][2], 2*slots[0][3]) if cap == '2x' else (cap, cap)
        x, y = next((x, y) for x, y in chain(w, h) if x <= a and y <= b)
        sizes[key] = x, y, opaque and group == 2
    return sizes


def fit(images):
    sizes = plan(images, 512)
    total = sum(cost(*s, True) for s in sizes.values())
    while total > BUDGET:
        key = max(sizes, key=lambda k: (cost(*sizes[k], True), str(k)))
        x, y, bc1 = sizes[key]
        if max(x, y) == 1:
            raise ValueError('too many images')
        total -= cost(x, y, bc1, True)
        sizes[key] = max(1, x//2), max(1, y//2), bc1
        total += cost(*sizes[key], True)
    return sizes, total


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('assets', type=Path)
    parser.add_argument('pack', type=Path)
    parser.add_argument('--sky', type=Path, required=True)
    args = parser.parse_args()
    files = sources(args.pack)
    used = set()
    print('Level | names | full | 512 | 256 | 128 | 2x | tiled MiB')
    for level in range(19):
        images = match(args, files, level)
        names = {path for _, path in images}
        used.update(names)
        costs = []
        for cap in (8192, 512, 256, 128, '2x'):
            sizes = plan(images, cap)
            costs.append(sum(cost(*s, False) for s in sizes.values()) / MIB)
        sizes, total = fit(images)
        print(level, len(names), *(f'{c:.2f}' for c in [*costs, total/MIB]), sep=' | ', flush=True)
    print(f'{len(used)} matched, {len(files)-len(used)} unused')


if __name__ == '__main__':
    main()
