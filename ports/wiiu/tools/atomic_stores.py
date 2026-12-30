#!/usr/bin/env python3
"""The atomic stores of a build made safe between the console's three cores.

    atomic_stores.py <rac1_wiiu.elf>        (after the link, before elf2rpl: the build does it by itself)

The Wii U's processor has a fault: the store that ends an atomic operation (stwcx.) can go through on a core whose copy of the memory is old, and
what another core had written there meanwhile is lost: a count, a flag, or whatever else lies in the same 32 bytes. The way round, in the console's
own system and in Linux on it, is a dcbst of the address just before the stwcx. GCC writes none, and neither do the libraries that come with it.

So every stwcx. of the program becomes a branch to three instructions of its own: the dcbst, the stwcx., the branch back. They go into the room that
game/wiiu_stubs.cpp keeps for them (rac1_wiiu_atomic_room), whose first word is their number: the game says it as it starts. A second run changes
nothing."""
import struct
import sys
from pathlib import Path

ROOM = 'rac1_wiiu_atomic_room'
HEAD = 32  # (the room's first bytes: the number)


def main():
    path = Path(sys.argv[1])
    d = bytearray(path.read_bytes())
    at, count, strings = struct.unpack_from('>I', d, 0x20)[0], *struct.unpack_from('>HH', d, 0x30)
    heads = [struct.unpack_from('>10I', d, at + i * 40) for i in range(count)]

    def text_at(o):
        return bytes(d[o:d.index(b'\0', o)]).decode()

    named = {text_at(heads[strings][4] + h[0]): h for h in heads}
    if '.symtab' not in named or '.text' not in named:
        sys.exit('%s: no .symtab or no .text (stripped?)' % path)
    table, text = named['.symtab'], named['.text']
    names = heads[table[6]][4]
    base, off, size = text[3], text[4], text[5]
    room = None
    for name, value, length, _, _, _ in struct.iter_unpack('>IIIBBH', bytes(d[table[4]:table[4] + table[5]])):
        if name and text_at(names + name) == ROOM:
            room = value, length
    if room is None:
        sys.exit('%s: no %s in it' % (path, ROOM))
    code = list(struct.unpack_from('>%dI' % (size // 4), d, off))
    first = (room[0] - base) // 4
    if code[first]:
        print('%s: %d atomic stores, done before' % (path.name, code[first]))
        return
    places, alone = [], 0
    for i, w in enumerate(code):
        if w & 0xfc0007ff != 0x7c00012d:  # stwcx.
            continue
        # (its lwarx is a few instructions before it, with the same address: anything else is no code)
        if not any(code[k] & 0xfc0007ff == 0x7c000028 and (code[k] ^ w) & 0x001ff800 == 0 for k in range(max(0, i - 64), min(len(code), i + 64))):
            alone += 1
            print('%x: a stwcx. without its lwarx near it: left' % (base + i * 4))
            continue
        places.append(i)
    if HEAD + 12 * len(places) > room[1]:
        sys.exit('%s: %d atomic stores, room for %d (wiiu_stubs.cpp)' % (path, len(places), (room[1] - HEAD) // 12))
    here = first + HEAD // 4
    for i in places:
        w = code[i]
        code[i] = 0x48000000 | ((here - i) * 4 & 0x03fffffc)
        code[here] = 0x7c00006c | (w & 0x001ff800)  # dcbst rA, rB
        code[here + 1] = w
        code[here + 2] = 0x48000000 | ((i + 1 - here - 2) * 4 & 0x03fffffc)
        here += 3
    code[first] = len(places)
    struct.pack_into('>%dI' % len(code), d, off, *code)
    path.write_bytes(d)
    print('%s: %d atomic stores with a dcbst before each%s' % (path.name, len(places), ', %d left' % alone if alone else ''))


if __name__ == '__main__':
    main()
