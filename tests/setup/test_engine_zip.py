"""tools/setup.py in a folder without git (a source zip, which has no submodule): engine/ downloaded at the commit the zip's
own commit pins, kept when it is right, replaced when the sources are another version's. GitHub is faked: no network.
Run: python3 tests/setup/test_engine_zip.py"""
import contextlib
import importlib.util
import io
import shutil
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("rac1_setup", ROOT / "tools/setup.py")
setup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(setup)

SRC1, SRC2, SRC3 = "a" * 40, "b" * 40, "c" * 40
ENG1, ENG2 = "1" * 40, "2" * 40
PINS = {SRC1: ENG1, SRC2: ENG2, SRC3: ENG2}


class EngineZip(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="rac1-engine-"))
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        self.online, self.asked, self.downloaded, self.state = True, [], [], {}
        for name, value in dict(ROOT=self.dir, BUILD_DIR=self.dir / "build", ENGINE_STAMP=self.dir / "engine/.setup-engine-commit",
                                SOURCE_COMMIT_FILE=self.dir / "source-commit.txt", load_state=lambda: self.state,
                                github_get_json=self.api).items():
            old = getattr(setup, name)
            setattr(setup, name, value)
            self.addCleanup(setattr, setup, name, old)
        old_open = setup.urllib.request.urlopen
        setup.urllib.request.urlopen = self.urlopen
        self.addCleanup(setattr, setup.urllib.request, "urlopen", old_open)
        (self.dir / "engine").mkdir()  # (as GitHub's zip has it: empty)

    def api(self, path):
        if not self.online:
            raise OSError("offline")
        self.asked.append(path)
        return {"type": "submodule", "sha": PINS[path.split("ref=")[1]]}

    def urlopen(self, req, timeout=None):
        if not self.online:
            raise OSError("offline")
        commit = req.full_url.rsplit("/", 1)[1][:-len(".zip")]
        self.downloaded.append(commit)
        data = io.BytesIO()
        with zipfile.ZipFile(data, "w") as z:
            z.writestr(f"rac-engine-{commit}/CMakeLists.txt", commit)
        data.seek(0)
        return contextlib.closing(data)

    def source(self, text):
        (self.dir / "source-commit.txt").write_text(text + "\n")

    def update(self):
        with contextlib.redirect_stdout(io.StringIO()):
            try:
                setup.engine_update()
            except SystemExit as e:
                return e.code
        return None

    def engine(self):
        return (self.dir / "engine/CMakeLists.txt").read_text()

    def test_fetched_once_and_replaced_with_the_sources(self):
        self.source(SRC1)
        self.assertFalse(setup.engine_check()[0])
        self.assertIsNone(self.update())
        self.assertEqual(self.engine(), ENG1)
        self.assertIsNone(self.update())
        self.assertEqual((len(self.asked), self.downloaded), (1, [ENG1]))  # (the second run asks nothing)
        self.source(SRC2)  # (new sources unpacked over these)
        self.assertFalse(setup.engine_check()[0])
        self.assertIsNone(self.update())
        self.assertEqual(self.engine(), ENG2)
        self.assertEqual((self.dir / "build/engine-previous/CMakeLists.txt").read_text(), ENG1)
        self.source(SRC3)  # (the same engine: not downloaded again)
        self.assertIsNone(self.update())
        self.assertEqual(self.downloaded, [ENG1, ENG2])
        self.assertTrue(setup.engine_check()[0])

    def test_offline_stops_and_keeps_what_is_there(self):
        self.source(SRC1)
        self.update()
        self.source(SRC2)
        self.online = False
        self.assertTrue(self.update())
        self.assertEqual(self.engine(), ENG1)
        self.online = True
        self.assertIsNone(self.update())
        self.assertEqual(self.engine(), ENG2)

    def test_a_package_with_its_engine_is_left_alone(self):
        self.source("$Format:%H$")
        (self.dir / "engine/CMakeLists.txt").write_text("packaged")
        self.assertIsNone(self.update())
        self.assertEqual((self.engine(), self.asked), ("packaged", []))

    def test_a_clone_updated_from_the_zip(self):
        (self.dir / ".git").mkdir()
        self.state = {"zip_over_git": True}
        self.source(SRC1)
        self.assertIsNone(self.update())
        self.assertEqual(self.engine(), ENG1)


if __name__ == "__main__":
    unittest.main()
