#!/usr/bin/env python3
# Generate the exact and fast forms of the moby VU1 program.
# gen_moby_vu_fast.py [vu1_micro.bin] [--elf ELF] [--out DIR] [--mutate latency|qready] [--debug-file FILE]
# Read VU1 memory from the boot ELF by default. Keep accepting the old positional
# pair of VU0 and VU1 captures for developer scripts, ignoring the first file.
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import engine_tools  # noqa: F401 (the next ones, from engine/tools/codegen)
import vu2cpp
import vu2cpp_fast
import vu_micro

HEAD = '''// Ported {what} micro code, fast form (tools/codegen/gen_moby_vu_fast.py: engine/tools/codegen/vu2cpp.py --fast): the same
// programs as {exact}, as basic blocks in one function, the flags kept only where a later
// instruction (or the caller) can read them, the float ops on four lanes at once (runtime/vu/
// vu_native_fast.h). Observably identical to the exact port and to the VU interpreter (
// the state compared where it can be seen -- block exits, kicks, the program's end); the exact one
// stays for debugging (RAC1_VU_EXACT=1).
#include <game/ovl/{hdr}.h>

#include <runtime/vu/vu_native.h>
#include <runtime/vu/vu_native_fast.h>

namespace rac1 {{

'''


HEAD_EXACT1 = '''// Ported VU1 micro code (engine/tools/codegen/vu2cpp.py, instruction by instruction): the moby programs the
// moby pass's chain starts (MPG at 0x10faa0, lhu 0x10fa90 quadwords: micro 0x000..0x507, the
// vertex transform / lighting / clipping / GIF packet build of each moby submesh). Each step runs
// the instruction at the pipeline's pc exactly as the VU interpreter does (runtime/vu/
// vu_native.h); proved against the interpreter on the uploaded original.
// (tools/codegen/gen_moby_vu_fast.py; the run and registration: moby_vu1_run.cpp)
#include <game/ovl/moby_vu1.h>

#include <runtime/vu/vu_native.h>

namespace rac1 {

'''


def write(path, text):
    import gen_common
    gen_common.write_if_changed(path, text)


def main():
    vu2cpp.HAZARD = vu2cpp.JR_MASK = False  # (the moby ports predate the integer branch hazard / JR mask: see vu2cpp.HAZARD)
    pos = [a for a in sys.argv[1:] if not a.startswith('--')]
    for k in ('--elf', '--out', '--mutate', '--debug-file'):
        if k in sys.argv:
            pos.remove(sys.argv[sys.argv.index(k) + 1])
    if pos:
        with open(pos[1] if len(pos) >= 2 else pos[0], 'rb') as capture:
            vu1 = capture.read()
    else:
        elf = vu_micro.Elf(sys.argv[sys.argv.index('--elf') + 1] if '--elf' in sys.argv else vu_micro.ELF_DEFAULT)
        vu1 = vu_micro.moby_vu1(elf)
    out = sys.argv[sys.argv.index('--out') + 1] if '--out' in sys.argv else pos[2] if len(pos) > 2 else 'src/game/ovl'
    e1 = HEAD_EXACT1 + '// orig: 0x0010faa8 (micro 0x000..0x507, the MPGs of the chain at 0x10fa90)\n'
    e1 += vu2cpp.gen(vu1, 0x000, 0x507, 'moby_vu1_step') + '\n\n}  // namespace rac1\n'
    write(os.path.join(out, 'moby_vu1.cpp'), e1)
    mutate = sys.argv[sys.argv.index('--mutate') + 1] if '--mutate' in sys.argv else None  # (testing the proof: see vu2cpp_fast.py)
    f1 = HEAD.format(what='VU1', exact='moby_vu1.cpp', hdr='moby_vu1')
    f1 += '// orig: 0x0010faa8 (micro 0x000..0x507: the moby programs)\n'
    f1 += vu2cpp_fast.gen_fast(vu1, 0x000, 0x507, 'moby_vu1_fast', [0x000, 0x00a, 0x00c, 0x00e, 0x014], 'moby_vu1_step', False, 2048, False, mutate) + '\n\n}  // namespace rac1\n'
    write(os.path.join(out, 'moby_vu1_fast.cpp'), f1)
    if '--debug-file' in sys.argv:
        # debugging the proof (not committed): the VU1 port with an exit at every block boundary, so that the oracle
        # (ORACLE_VU1_DBG=1) compares the state there and names the first block that goes wrong
        path = sys.argv[sys.argv.index('--debug-file') + 1]
        d = '#include <game/ovl/moby_vu1.h>\n#include <runtime/vu/vu_native.h>\n#include <runtime/vu/vu_native_fast.h>\nnamespace rac1 {\n'
        d += vu2cpp_fast.gen_fast(vu1, 0x000, 0x507, 'moby_vu1_fast_dbg', [0x000, 0x00a, 0x00c, 0x00e, 0x014], 'moby_vu1_step', False, 2048, True) + '\n}\n'
        open(path, 'w').write(d)


main()
