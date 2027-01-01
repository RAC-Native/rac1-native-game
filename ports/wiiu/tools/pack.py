"""Plan GX2 texture arrays from the player's extracted assets and PCSX2 replacements."""
import argparse
import ctypes
import functools
import hashlib
import io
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
                lo, hi = im.convert('RGBA').getchannel('A').getextrema()
                # DXT5 ringing around a flat GS 0x80 alpha plane. Only the native
                # opaque pass discards alpha. Never flatten a cutout or a fade.
                return w, h, lo >= 128 or (lo >= 126 and 128 <= hi <= 130), lo, hi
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
        w, h, opaque, _, _ = info(path)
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


def tiled(im, bc1):
    """GX2 1D thin colour microtiles, no byte swap."""
    w, h = im.size
    if w < 4 or h < 4:
        # A partial BC block still uses its upper left texels. Repeat the
        # tiny mip to fill the block without stretching the active rectangle.
        im = Image.fromarray(np.tile(np.asarray(im), (max(4//h, 1), max(4//w, 1), 1)))
    out = io.BytesIO()
    im.save(out, 'DDS', pixel_format='DXT1' if bc1 else 'DXT5')
    blocks = np.frombuffer(out.getvalue(), 'V8' if bc1 else 'V16', offset=128)
    a, b = max(w//4, 1), max(h//4, 1)
    padded = np.zeros(((b+7)&~7, (a+7)&~7), dtype=blocks.dtype)
    padded[:b, :a] = blocks.reshape(b, a)
    tiles = padded.reshape(-1, 8, padded.shape[1]//8, 8).transpose(0, 2, 1, 3)
    return tiles.reshape(-1, 64)[:, TILE_ORDER[bc1]].tobytes()


# Each pair of rows fills 16 consecutive blocks. For 64-bit BC1 the
# adjacent pair in X comes first, for 128-bit BC3 the pair in Y does.
_rows = np.arange(64).reshape(4, 2, 4, 2)
TILE_ORDER = {True: _rows.transpose(0, 2, 1, 3).ravel(),
              False: _rows.transpose(0, 2, 3, 1).ravel()}


def encode(path, group, w, h, bc1):
    with Image.open(path) as src:
        im = src.convert('RGBA')
    # PCSX2 stores GS alpha directly. Filter straight RGB as for PC pack mips.
    if group == 2:
        im.putalpha(im.getchannel('A').point(lambda a: min(255, a*2)))
    result = []
    for x, y in chain(w, h):
        if im.size != (x, y):
            im = Image.merge('RGBA', [band.resize((x, y), Image.Resampling.BOX) for band in im.split()])
        result.append(tiled(im, bc1))
    return result


def write_level(folder, serial, level, images, sizes, total):
    # Header, array descriptors, slot index, then each array in GPU order (mip, slice).
    # Sky buckets have one layer. Other buckets share equal-sized surfaces.
    groups = {}
    stamp = hashlib.sha256(Path(__file__).read_bytes())
    for key, size in sizes.items():
        group, path = key
        groups.setdefault((group, *size, path if group == 4 else None), []).append(key)
        stamp.update(repr((key, images[key], size)).encode())
        stamp.update(path.read_bytes())
    # GX2 rounds array depth up on lower mips. Binary decomposition keeps
    # every slice occupied and every mip exactly the length on disk.
    chunks = {}
    for (group, w, h, bc1, _), members in groups.items():
        while members:
            n = 1 << (len(members).bit_length()-1)
            chunks[group, w, h, bc1, len(chunks)] = members[:n]
            members = members[n:]
    groups = chunks
    index, arrays = bytearray(), bytearray()
    for n, ((group, w, h, bc1, _), keys_in_array) in enumerate(groups.items()):
        arrays.extend(struct.pack('>6I', group, w, h, int(bc1), len(keys_in_array), cost(w, h, bc1, True)*len(keys_in_array)))
        for layer, key in enumerate(keys_in_array):
            for kind, slot, ow, oh in images[key]:
                lo, hi = info(key[1])[-2:]
                index.extend(struct.pack('>5IHBB', kind, slot, ow, oh, n, layer, lo, hi))
    header = struct.pack('>4s12s4I', b'TP02', serial.encode(), level, len(groups), len(index)//24, total)
    target = folder / f'level{level}.tp'
    receipt = target.with_suffix('.sha256')
    stamp.update(header + arrays + index)
    if target.exists() and receipt.exists():
        if receipt.read_text() == stamp.hexdigest() + ' ' + hashlib.sha256(target.read_bytes()).hexdigest():
            print('resume', target)
            return
    tmp = target.with_suffix('.part')
    with tmp.open('wb') as f:
        f.write(header + arrays + index)
        start = f.tell()
        for (group, w, h, bc1, _), members in groups.items():
            chains = [encode(path, group, w, h, bc1) for _, path in members]
            for slices in zip(*chains, strict=True):
                f.writelines(slices)
        if f.tell() - start != total:
            raise ValueError('unexpected encoded length')
    tmp.replace(target)
    receipt.write_text(stamp.hexdigest() + ' ' + hashlib.sha256(target.read_bytes()).hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('assets', type=Path)
    parser.add_argument('pack', type=Path)
    parser.add_argument('--sky', type=Path, required=True)
    parser.add_argument('--out', type=Path, help='write .tp files (default: report only)')
    args = parser.parse_args()
    serial = args.pack.name.upper()
    if serial not in ('SCUS-97199', 'SCES-50916', 'SCPS-15037'):
        parser.error('expected a RAC1 serial directory')
    elf = serial[:4] + '_' + serial[5:8] + '.' + serial[8:]
    if not (args.assets / 'disc' / 'files' / elf).is_file():
        parser.error('pack and disc serials differ')
    if args.out:
        args.out.mkdir(exist_ok=True, parents=True)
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
        if args.out:
            write_level(args.out, serial, level, images, sizes, total)
    print(f'{len(used)} matched, {len(files)-len(used)} unused')


if __name__ == '__main__':
    main()
