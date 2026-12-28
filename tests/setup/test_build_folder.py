"""tools/setup.py's build() in a game folder that was moved or copied after a build: configured afresh in its own place, with the
player's build options and the downloaded libraries kept. A small project stands for the game.
Run: python3 tests/setup/test_build_folder.py (needs CMake, a C++ compiler; skipped without them)"""
import contextlib
import functools
import hashlib
import http.server
import importlib.util
import io
import shutil
import subprocess
import tempfile
import threading
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("rac1_setup", ROOT / "tools/setup.py")
setup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(setup)

PROJECT = """cmake_minimum_required(VERSION 3.20)
project(small CXX)
option(RAC1_NATIVE_ARCH "" OFF)
include(FetchContent)
FetchContent_Declare(dep URL "@DEP@" URL_HASH SHA256=@HASH@)
FetchContent_MakeAvailable(dep)
file(STRINGS "${dep_SOURCE_DIR}/dep.txt" dep)
add_executable(rac1-native main.cpp)
target_compile_definitions(rac1-native PRIVATE DEP="${dep}")
add_custom_target(rac1-runtime-dlls)  # (what the setup builds last on Windows)
"""


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


@unittest.skipUnless(shutil.which("cmake") and (shutil.which("c++") or shutil.which("clang++")), "no CMake or compiler")
class BuildFolder(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="rac1-build-")).resolve()
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        for name in ("ROOT", "BUILD_DIR", "BUILD_LOG", "EXE", "MACOS"):
            self.addCleanup(setattr, setup, name, getattr(setup, name))
        setup.MACOS = True  # (no Vulkan shaders asked for)
        (self.dir / "dep-files").mkdir()
        (self.dir / "dep-files/dep.txt").write_text("library\n")
        archive = Path(shutil.make_archive(str(self.dir / "web/dep"), "zip", self.dir / "dep-files"))
        handler = functools.partial(Quiet, directory=str(archive.parent))
        self.web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        threading.Thread(target=self.web.serve_forever, daemon=True).start()
        self.addCleanup(self.web.server_close)
        self.addCleanup(self.web.shutdown)
        self.first = self.dir / "first"
        self.first.mkdir()
        (self.first / "CMakeLists.txt").write_text(PROJECT.replace("@DEP@", f"http://127.0.0.1:{self.web.server_port}/dep.zip")
                                                   .replace("@HASH@", hashlib.sha256(archive.read_bytes()).hexdigest()))
        self.source(self.first, "one")

    def source(self, root, text):
        (root / "main.cpp").write_text(f'#include <cstdio>\nint main() {{ std::puts("{text} " DEP); }}\n')

    def build(self, root, arch=None):
        setup.ROOT, setup.BUILD_DIR = root, root / "build"
        setup.BUILD_LOG = setup.BUILD_DIR / "setup-build.log"
        setup.EXE = setup.BUILD_DIR / ("rac1-native.exe" if setup.WINDOWS else "rac1-native")
        with contextlib.redirect_stdout(io.StringIO()) as out:
            setup.build(2, arch)
        run = subprocess.run([str(setup.EXE)], capture_output=True, text=True, check=True).stdout.strip()
        return run, "Configuring it afresh" in out.getvalue()

    def test_moved_and_copied(self):
        self.assertEqual(self.build(self.first, "on"), ("one library", False))
        self.assertEqual(self.build(self.first), ("one library", False))
        self.web.shutdown()  # (what was downloaded is not downloaded again)
        self.web.server_close()

        copy = self.dir / "a copy"
        shutil.copytree(self.first, copy)
        self.source(copy, "two")
        self.assertEqual(self.build(copy), ("two library", True))  # (not the first folder's sources)
        self.assertIn("RAC1_NATIVE_ARCH:BOOL=ON", (copy / "build/CMakeCache.txt").read_text())
        self.assertEqual(self.build(copy), ("two library", False))

        moved = self.dir / "moved"
        self.first.rename(moved)
        self.assertEqual(self.build(moved), ("one library", True))

    def test_a_link_to_the_folder_is_not_a_move(self):
        self.build(self.first)
        link = self.dir / "link"
        try:
            link.symlink_to(self.first, target_is_directory=True)
        except OSError:
            self.skipTest("no links here")
        self.assertEqual(self.build(link), ("one library", False))


if __name__ == "__main__":
    unittest.main()
