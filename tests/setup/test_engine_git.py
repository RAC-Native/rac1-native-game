"""tools/setup.py's check of engine/ in a clone: a file manager's own files in it are not changes, everything else is.
Run: python3 tests/setup/test_engine_git.py (needs git)"""
import importlib.util
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("rac1_setup", ROOT / "tools/setup.py")
setup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(setup)


@unittest.skipUnless(shutil.which("git"), "no git")
class EngineGit(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="rac1-engine-git-"))
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        self.addCleanup(setattr, setup, "ROOT", setup.ROOT)
        self.addCleanup(setattr, setup, "load_state", setup.load_state)
        origin, game = self.dir / "origin", self.dir / "game"
        origin.mkdir()
        (origin / "CMakeLists.txt").write_text("engine")
        self.commit(origin)
        self.git(self.dir, "init", "-q", str(game))
        self.git(game, "-c", "protocol.file.allow=always", "submodule", "--quiet", "add", str(origin), "engine")
        self.commit(game)
        setup.ROOT, setup.load_state = game, dict
        self.engine = game / "engine"

    def git(self, cwd, *args):
        env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
        subprocess.run(["git", "-c", "user.name=test", "-c", "user.email=test@example.com", "-c", "commit.gpgsign=false", *args],
                       cwd=cwd, check=True, env=env)

    def commit(self, repo):
        if not (repo / ".git").exists():
            self.git(repo, "init", "-q")
        self.git(repo, "add", "-A")
        self.git(repo, "commit", "-q", "-m", "test")

    def test_file_manager_files(self):
        self.assertTrue(setup.engine_check()[0])
        for name in (".DS_Store", "Thumbs.db", "desktop.ini"):
            (self.engine / name).write_text("x")
        self.assertTrue(setup.engine_check()[0])
        (self.engine / "mine.cpp").write_text("x")
        self.assertFalse(setup.engine_check()[0])
        (self.engine / "mine.cpp").unlink()
        (self.engine / "CMakeLists.txt").write_text("changed")
        self.assertFalse(setup.engine_check()[0])


if __name__ == "__main__":
    unittest.main()
