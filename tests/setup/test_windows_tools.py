"""tools/setup.py windows_tools(): an update's setup runs the new version's tools/windows/toolchain.ps1 itself, then starts again.
Windows is faked: no PowerShell.
Run: python3 tests/setup/test_windows_tools.py"""
import contextlib
import hashlib
import importlib.util
import io
import os
import shutil
import sys
import tempfile
import types
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("rac_setup", ROOT / "tools/setup.py")
setup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(setup)


class Exited(BaseException):
    pass


class WindowsTools(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="rac-wintools-")).resolve()
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        self.python = self.dir / ".toolchain/msys64/clang64/bin/python.exe"
        self.python.parent.mkdir(parents=True)
        self.python.touch()
        script = self.dir / "tools/windows/toolchain.ps1"
        script.parent.mkdir(parents=True)
        script.write_text("new")
        self.stamp = self.dir / ".toolchain/toolchain-done.txt"
        self.stamp.write_text(hashlib.sha256(b"old").hexdigest().upper() + "\r\n")
        self.ran, self.result = [], [0, 0]
        for where, name, value in ((setup, "ROOT", self.dir), (setup, "WINDOWS", True), (sys, "executable", str(self.python)),
                                   (sys, "argv", ["setup.py", "--no-play", "-j", "4"]), (os, "_exit", self.exit),
                                   (setup, "subprocess", types.SimpleNamespace(run=self.run_program))):
            self.addCleanup(setattr, where, name, getattr(where, name))
            setattr(where, name, value)
        os.environ.pop("RAC1_TOOLS_CHECKED", None)

    def exit(self, code):
        raise Exited(code)

    def run_program(self, cmd, env=None, **_):
        self.ran.append((cmd, env))
        return types.SimpleNamespace(returncode=self.result[len(self.ran) - 1])

    def call(self):
        with contextlib.redirect_stdout(io.StringIO()):
            setup.windows_tools()

    def test_newer_script(self):
        for stamp in (True, False):  # (none: the previous version did not write it)
            if not stamp:
                self.stamp.unlink()
            self.ran.clear()
            self.result = [0, 7]
            with self.assertRaises(Exited) as e:
                self.call()
            self.assertEqual(e.exception.args[0], 7)  # (the exit status of the setup started again)
            (tools, _), (again, env) = self.ran
            self.assertEqual((tools[0], tools[-1]), ("powershell", str(self.dir / "tools/windows/toolchain.ps1")))
            self.assertEqual(again, [str(self.python), str(self.dir / "tools/setup.py"), "--no-play", "-j", "4"])
            self.assertEqual(env["RAC1_TOOLS_CHECKED"], "1")

    def test_nothing_to_do(self):
        os.environ["RAC1_TOOLS_CHECKED"] = "1"  # (the setup started again: once only, and not told to the game)
        self.call()
        self.assertNotIn("RAC1_TOOLS_CHECKED", os.environ)
        self.stamp.write_text(hashlib.sha256(b"new").hexdigest().upper() + "\r\n")  # (setup.cmd ran it)
        self.call()
        self.stamp.unlink()
        sys.executable = "/usr/bin/python3"  # (the player's own tools)
        self.call()
        self.assertEqual(self.ran, [])

    def test_failure_stops_the_setup(self):
        self.result = [1]
        with self.assertRaises(SystemExit):
            self.call()
        self.assertEqual(len(self.ran), 1)


if __name__ == "__main__":
    unittest.main()
