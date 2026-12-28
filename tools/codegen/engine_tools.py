# Use the engine's R5900 disassembler and file helpers. Load from that
# folder alone, even if an upgrade left old copies of the tools here.
import importlib
import os
import sys

ENGINE = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'engine', 'tools', 'codegen'))
NAMES = ('r5900dis', 'gen_common')

if not os.path.exists(os.path.join(ENGINE, 'r5900dis.py')):
    sys.exit('%s is missing: engine/ (the submodule rac-engine) is empty or of another version; run ./setup.sh, or '
             'git submodule update --init' % os.path.join(ENGINE, 'r5900dis.py'))
_path = list(sys.path)
sys.path.insert(0, ENGINE)
try:
    for _n in NAMES:
        importlib.import_module(_n)
finally:
    sys.path[:] = _path
