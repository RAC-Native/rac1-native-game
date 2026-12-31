"""The folders the game cannot be built in on Windows, said by the setup before anything is downloaded: tools/windows/toolchain.ps1
(run with PowerShell when there is one, stopped right after the check) and tools/setup.py's check of the system (Windows faked).
Run: python3 tests/setup/test_folder.py"""
import contextlib
import importlib.util
import io
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
PWSH = os.environ.get("PWSH") or shutil.which("pwsh") or shutil.which("powershell")
spec = importlib.util.spec_from_file_location("rac_setup", ROOT / "tools/setup.py")
setup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(setup)


class Toolchain(unittest.TestCase):
    @unittest.skipUnless(PWSH, "no PowerShell")
    def test_the_folder(self):
        top = Path(tempfile.mkdtemp(prefix="rac-folder-"))
        self.addCleanup(shutil.rmtree, top, ignore_errors=True)
        text = (ROOT / "tools/windows/toolchain.ps1").read_text(encoding="utf-8")
        first = "\nif (-not (Test-Path $Bash)) {\n"  # (what comes after the check, at a line's start: the download)
        self.assertIn(first, text)
        for name, bad in (("R&C (test)", "&"), ("a^b", "^"), ("a;b", ";"), ("a[b]", "["), ("a(b)", "("), ("a,b", ","), ("a=b", "="),
                          ("Jeux (été)", "letters"), ("a (b), c=d", None), ("O'Neil!%", None), ("GOOD OLD GAMES", None)):
            script = top / name / "tools/windows/toolchain.ps1"
            script.parent.mkdir(parents=True)
            script.write_text(text.replace(first, "\nexit 0" + first, 1), encoding="utf-8")
            r = subprocess.run([PWSH, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(script)], capture_output=True, text=True, errors="replace")
            self.assertEqual(r.returncode, 1 if bad else 0, name + r.stdout + r.stderr)
            self.assertIn(bad or "", r.stdout)
            self.assertFalse((top / name / ".toolchain").exists())


class SystemCheck(unittest.TestCase):
    """The setup's first check, the whole of it as on Windows; only the tools found, and the game's folder, are made up."""
    def check(self, folder="C:\\Games\\rac1-native", missing=()):
        system = setup
        tools = [(d[0], d[1], lambda found=d[0] not in missing: found, *d[3:]) for d in system.WINDOWS_DEPENDENCIES]
        out = io.StringIO()
        with mock.patch.multiple(system, WINDOWS=True, MACOS=False, ROOT=folder, WINDOWS_DEPENDENCIES=tools), \
                mock.patch("builtins.input", side_effect=EOFError), contextlib.redirect_stdout(out):
            try:
                system.check_system()
            except SystemExit as e:
                self.assertEqual(e.code, 1)
                return False, out.getvalue()
        return True, out.getvalue()

    def test_everything_there(self):
        for folder in ("C:\\Games\\rac1-native", "C:\\Program Files (x86)\\rac1", "C:\\Users\\O'Neil\\rac1"):
            passed, text = self.check(folder)
            self.assertTrue(passed, text)

    def test_a_tool_missing(self):
        name = next(d[0] for d in setup.WINDOWS_DEPENDENCIES if d[1])
        passed, text = self.check(missing=[name])
        self.assertFalse(passed)
        self.assertIn(name, text)

    def test_a_folder_the_build_cannot_be_in(self):
        for folder, bad in (("D:\\R&C (test)", "&"), ("D:\\a^b", "^"), ("D:\\a;b", ";"), ("D:\\a(b)", "("), ("D:\\a,b", ","), ("D:\\a=b", "=")):
            passed, text = self.check(folder)
            self.assertFalse(passed, folder)
            self.assertIn(f"cannot handle: {bad}\n", text)


if __name__ == "__main__":
    unittest.main()
