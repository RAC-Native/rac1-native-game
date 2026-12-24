"""cmake/copy_runtime_dlls.cmake: the DLLs a Windows program needs beside it, as the compiler's folder has them. Made with MinGW's
cross compiler, so that it also runs on Linux.
Run: python3 tests/setup/test_runtime_dlls.py (needs CMake 3.21 and x86_64-w64-mingw32-gcc; skipped without them)"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CC, OBJDUMP = "x86_64-w64-mingw32-gcc", "x86_64-w64-mingw32-objdump"


@unittest.skipUnless(all(map(shutil.which, ("cmake", CC, OBJDUMP))), "no CMake or MinGW")
class RuntimeDlls(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="rac1-dlls-"))
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        self.tools, self.build = self.dir / "tools", self.dir / "build"
        self.tools.mkdir()
        self.build.mkdir()
        self.compile("c.dll", "__declspec(dllexport) int c() { return 1; }", "-shared")
        self.compile("b.dll", "int c(); __declspec(dllexport) int b() { return c(); }", "-shared", self.tools / "c.dll")
        self.compile("game.exe", "int b(); int main() { return b(); }", self.tools / "b.dll")
        (self.tools / "game.exe").rename(self.build / "game.exe")

    def compile(self, out, code, *args):
        src = self.dir / (out + ".c")
        src.write_text(code)
        subprocess.run([CC, "-o", self.tools / out, src, *args], check=True)

    def copy(self):
        env = dict(os.environ, SystemRoot=str(self.dir / "system"))
        system = self.dir / "system/System32"
        system.mkdir(parents=True, exist_ok=True)
        for name in ("KERNEL32.dll", "msvcrt.dll"):  # (Windows' own)
            (system / name).touch()
        return subprocess.run(["cmake", f"-DEXE={self.build / 'game.exe'}", f"-DSEARCH_DIR={self.tools}",
                               f"-DOBJDUMP={shutil.which(OBJDUMP)}", "-P", ROOT / "cmake/copy_runtime_dlls.cmake"],
                              env=env, capture_output=True, text=True)

    def test_missing_damaged_and_old(self):
        def right():
            r = self.copy()
            self.assertEqual(r.returncode, 0, r.stderr)
            for name in ("b.dll", "c.dll"):
                self.assertEqual((self.build / name).read_bytes(), (self.tools / name).read_bytes(), name)

        right()
        right()
        (self.build / "c.dll").write_bytes((self.tools / "c.dll").read_bytes()[:-512])  # (cut short, and newer)
        right()
        self.compile("c.dll", "__declspec(dllexport) int c() { return 2; }", "-shared")  # (the tools updated)
        right()
        (self.build / "own.dll").write_text("the player's")
        right()
        self.assertEqual((self.build / "own.dll").read_text(), "the player's")

    def test_one_found_nowhere_stops_the_build(self):
        (self.tools / "c.dll").unlink()
        r = self.copy()
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("c.dll", r.stderr)


if __name__ == "__main__":
    unittest.main()
