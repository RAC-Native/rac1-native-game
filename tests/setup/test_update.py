"""tools/setup.py --update in a folder without git (source zips): what a failed or interrupted update leaves behind. GitHub and the
updated setup are faked: no network, no build.
Run: python3 tests/setup/test_update.py"""
import argparse
import contextlib
import importlib.util
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import types
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("rac1_setup", ROOT / "tools/setup.py")
setup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(setup)

ARGS = argparse.Namespace(channel="development", iso=None, jobs=None, force=set(), native_arch=None, play=False, no_play=True)
OLD = 1_600_000_000  # (when the sources of before were written)


class Killed(BaseException):
    pass


class Update(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="rac1-update-")).resolve()
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        d = self.dir
        self.child, self.ran = lambda: 0, []
        fake = types.SimpleNamespace(run=self.run_child)
        for name, value in dict(ROOT=d, BUILD_DIR=d / "build", EXE=d / "build/rac1-native", STATE_FILE=d / "assets/setup-state.json",
                                CODE_ROOT=d / "assets/generated", GEN_SRC=d / "assets/generated/src",
                                UPDATE_VERSION_FILE=d / "assets/update-version.txt", subprocess=fake,
                                github_get_json=lambda path: {"sha": "a" * 40}, configured_channel=lambda c: c,
                                wait_for_exe=lambda: None, config_dir=lambda: d / "config", ask=lambda q, default: default,
                                BUILD_INPUTS=["src", "assets/generated/src"]).items():
            self.addCleanup(setattr, setup, name, getattr(setup, name))
            setattr(setup, name, value)
        self.addCleanup(setattr, setup.urllib.request, "urlopen", setup.urllib.request.urlopen)
        setup.urllib.request.urlopen = self.urlopen
        self.files = {"src/a.cpp": "a1", "src/b.cpp": "b1"}
        for rel, text in {**self.files, "assets/generated/src/g.cpp": "g1", "assets/generated/src/h.cpp": "h1"}.items():
            self.write(rel, text)
        self.write("build/rac1-native", "program 1", OLD + 100)

    def write(self, rel, text, time=OLD):
        p = self.dir / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)
        os.utime(p, (time, time))

    def read(self, rel):
        return (self.dir / rel).read_text()

    def time(self, rel):
        return (self.dir / rel).stat().st_mtime

    def run_child(self, cmd, **_):
        self.ran.append(cmd)
        return types.SimpleNamespace(returncode=self.child())

    def urlopen(self, req, timeout=None):
        data = io.BytesIO()
        with zipfile.ZipFile(data, "w") as z:
            for rel, text in self.files.items():
                z.writestr(f"rac1-native-game/{rel}", text)
        data.seek(0)
        return contextlib.closing(data)

    def update(self):
        with contextlib.redirect_stdout(io.StringIO()):
            try:
                setup.run_update(ARGS)
            except SystemExit as e:
                return e.code
        return None

    def test_failed_update_leaves_nothing_newer_than_its_objects(self):
        """The updated setup compiles the new sources, then fails: the sources put back must look changed to the build."""
        def child():
            self.write("assets/generated/src/g.cpp", "g2")
            self.write("build/rac1-native", "program 2")
            return 1

        self.child = child
        self.files = {"src/a.cpp": "a2", "src/b.cpp": "b1", "src/new.cpp": "n2"}
        self.assertEqual(self.update(), 1)
        self.assertEqual([self.read(f) for f in ("src/a.cpp", "src/b.cpp", "assets/generated/src/g.cpp", "build/rac1-native")],
                         ["a1", "b1", "g1", "program 1"])
        self.assertFalse((self.dir / "src/new.cpp").exists())
        for changed, same in (("src/a.cpp", "src/b.cpp"), ("assets/generated/src/g.cpp", "assets/generated/src/h.cpp")):
            self.assertGreater(self.time(changed), OLD + 1000)
            self.assertEqual(self.time(same), OLD)  # (never changed: not compiled again)
        # (the program put back is the one of these sources: nothing is due)
        self.assertGreaterEqual(self.time("build/rac1-native"), setup.newest_mtime(setup.BUILD_INPUTS))

    def test_program_that_was_due_stays_due(self):
        self.write("src/a.cpp", "a1", OLD + 200)  # (newer than the program: not built yet)
        self.files, self.child = {"src/a.cpp": "a2"}, lambda: 1
        self.assertEqual(self.update(), 1)
        self.assertLess(self.time("build/rac1-native"), setup.newest_mtime(setup.BUILD_INPUTS))

    def test_interrupted_update_is_not_a_local_change(self):
        self.files = {f"src/{n}.cpp": n + "2" for n in "abcd"}
        self.assertIsNone(self.update())
        real, copied = shutil.copy2, []

        def copy2(src, dst, **kw):
            if "update-unpack" in str(src):
                copied.append(dst)
                if len(copied) == 3:
                    raise Killed()
            return real(src, dst, **kw)

        self.files = {f"src/{n}.cpp": n + "3" for n in "abcd"}
        shutil.copy2 = copy2
        try:
            with self.assertRaises(Killed):
                self.update()
        finally:
            shutil.copy2 = real
        self.assertEqual({self.read(f"src/{n}.cpp")[1] for n in "abcd"}, {"2", "3"})
        self.files = {f"src/{n}.cpp": n + "4" for n in "abcd"}
        self.assertIsNone(self.update())
        self.assertEqual({self.read(f"src/{n}.cpp")[1] for n in "abcd"}, {"4"})
        self.assertNotIn("source_hashes_begun", json.loads(self.read("assets/setup-state.json")))
        self.write("src/a.cpp", "the player's own")
        self.assertEqual(self.update(), 1)  # (a real change still stops it)
        self.assertEqual(self.read("src/a.cpp"), "the player's own")

    def test_data_elsewhere_stays_there(self):
        self.addCleanup(setattr, setup, "ASSETS_DIR", setup.ASSETS_DIR)
        self.update()
        self.assertNotIn("--output-dir", self.ran[-1])
        setup.ASSETS_DIR = self.dir / "other drive"
        self.update()
        self.assertEqual(self.ran[-1][-2:], ["--output-dir", str(self.dir / "other drive")])

    @unittest.skipUnless(sys.platform == "win32", "Windows only")
    def test_both_ways_msys2_python_writes_paths(self):
        """With MSYSTEM set (an MSYS2 shell, Git Bash) MSYS2's Python writes paths with /, otherwise with \\."""
        for msystem in ("", "MINGW64"):
            r = subprocess.run([sys.executable, __file__, "Update.test_interrupted_update_is_not_a_local_change"],
                               env=dict(os.environ, MSYSTEM=msystem), capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, f"MSYSTEM={msystem}\n{r.stderr}")


if __name__ == "__main__":
    unittest.main()
