#!/usr/bin/env python3
"""A copy of the Wii U build for the Cemu emulator (debugging only, never for the console): every conditional trap
instruction (tw / twi with a condition, e.g. libstdc++'s tweq on a shared_ptr's count overflow) made a nop, then the
.rpx made again with elf2rpl. Cemu 2.6 runs no conditional trap: its recompiler leaves to the interpreter at the
instruction, and the interpreter never steps past it, so a tw whose condition is false hangs the emulated thread. The
unconditional traps (twu, TO = 31: an abort) are kept. The same goes for the instructions that set the FPSCR's modes by
themselves (mtfsfi, mtfsb0, mtfsb1): Cemu keeps no rounding mode, so nothing is lost with them.
--rounding: those become two instructions the program never uses (mftbu / mftbl r2: toward zero, to the nearest), for a Cemu made to set the
host's rounding there; the game's arithmetic is then the console's.
(Cemu 2.6's recompiler also hands an mfcr the condition from before the last compare where the two are in different blocks:
nothing to do here for that, the emulator itself has to be corrected.)

    ports/wiiu/tools/cemu_rpx.py [--rounding] build-wiiu/rac1_wiiu.elf out.rpx
"""
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ELF2RPL = "/opt/devkitpro/tools/bin/elf2rpl"
NOP = 0x60000000
TOWARD_ZERO, TO_NEAREST = (31 << 26 | 2 << 21 | (spr & 31) << 16 | (spr >> 5) << 11 | 371 << 1 for spr in (269, 268))  # mftbu r2, mftbl r2


def text_section(data):
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 0x2E)
    names_off = struct.unpack_from(">I", data, shoff + shstrndx * shentsize + 16)[0]
    for i in range(shnum):
        name, _, _, _, off, size = struct.unpack_from(">IIIIII", data, shoff + i * shentsize)
        end = data.index(b"\0", names_off + name)
        if data[names_off + name:end] == b".text":
            return off, size
    raise SystemExit("no .text section")


def main():
    rounding = "--rounding" in sys.argv
    elf, out = (Path(a) for a in sys.argv[1:] if a != "--rounding")
    data = bytearray(elf.read_bytes())
    off, size = text_section(data)
    patched = modes = 0
    for at in range(off, off + size - 3, 4):
        w, = struct.unpack_from(">I", data, at)
        op, to = w >> 26, (w >> 21) & 31
        is_tw = op == 31 and ((w >> 1) & 0x3FF) == 4
        is_twi = op == 3
        if (is_tw or is_twi) and to != 31:
            struct.pack_into(">I", data, at, NOP)
            patched += 1
        elif op == 63 and ((w >> 1) & 0x3FF) in (134, 70, 38):
            new = NOP
            if rounding:  # (the last field alone: mtfsfi 7, n; mtfsb0 / mtfsb1 31, bit 30 being 0 always)
                xo = (w >> 1) & 0x3FF
                if xo == 134:
                    if (w >> 23) & 7 != 7 or (w >> 13) & 1:  # (RN 2, 3)
                        raise SystemExit(f"{at:x}: mtfsfi {(w >> 23) & 7}, {(w >> 12) & 15}: not known here")
                    new = TOWARD_ZERO if (w >> 12) & 1 else TO_NEAREST
                elif to == 31:
                    new = TOWARD_ZERO if xo == 38 else TO_NEAREST
                elif to != 30:
                    raise SystemExit(f"{at:x}: mtfsb {to}: not known here")
            struct.pack_into(">I", data, at, new)
            modes += 1
    with tempfile.TemporaryDirectory() as tmp:
        patched_elf = Path(tmp) / elf.name
        patched_elf.write_bytes(data)
        subprocess.run([ELF2RPL, str(patched_elf), str(out)], check=True, stdout=subprocess.DEVNULL)
    print(f"{patched} conditional traps and {modes} changes of the rounding made {'mftb r2' if rounding else 'nops'}; {out}")


if __name__ == "__main__":
    main()
