"""tools/setup.py's messages into a pipe (the launcher's) under an encoding that cannot hold them, as Windows' code pages: UTF-8.
Run: python3 tests/setup/test_output.py"""
import os
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class Output(unittest.TestCase):
    def test_pipe_is_utf8(self):
        env = {k: v for k, v in os.environ.items() if k != "PYTHONUTF8"}
        env["PYTHONIOENCODING"] = "cp1252"
        name = "\u0418\u0433\u0440\u044b-\u30b2\u30fc\u30e0.iso"  # (a name in Cyrillic and Japanese)
        code = (f"import sys; sys.path.insert(0, {str(ROOT / 'tools')!r}); import setup; setup.utf8_output(); "
                f"print({ascii(name)}); print({ascii(name)}, file=sys.stderr)")
        r = subprocess.run([sys.executable, "-c", code], env=env, capture_output=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual([r.stdout.decode().strip(), r.stderr.decode().strip()], [name, name])


if __name__ == "__main__":
    unittest.main()
