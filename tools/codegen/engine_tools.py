# The generators the native ports share, from the engine (engine/tools/codegen): the VU programs' translators (vu2cpp, vu2cpp_fast,
# with vu_timing, the operands' waits), the R5900 disassembler (r5900dis) and the generated files' helpers (gen_common). Importing this
# module makes them importable by their names; a tool here imports it before them.
#
# They are loaded from that folder alone, which does not stay on the path: it has a vu_micro.py too, not this game's, and a source
# zip unpacked over an older version leaves the copies this folder had.
import importlib
import os
import sys

ENGINE = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'engine', 'tools', 'codegen'))
NAMES = ('r5900dis', 'vu_timing', 'vu2cpp', 'vu2cpp_fast', 'gen_common')

if not os.path.exists(os.path.join(ENGINE, 'vu2cpp.py')):
    sys.exit('%s is missing: engine/ (the submodule rac-engine) is empty or of another version; run ./setup.sh, or '
             'git submodule update --init' % os.path.join(ENGINE, 'vu2cpp.py'))
_path = list(sys.path)
sys.path.insert(0, ENGINE)
try:
    for _n in NAMES:
        importlib.import_module(_n)
finally:
    sys.path[:] = _path
