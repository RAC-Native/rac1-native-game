"""tools/setup.py when the disc image is gone after the setup (moved, deleted, an external drive not plugged in): the game does
not need it any more, so --check and the setup go by the record of the disc that was extracted.
Run: python3 tests/setup/test_disc_gone.py"""
import contextlib
import importlib.util
import io
import unittest
from unittest import mock
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("rac1_setup", ROOT / "tools/setup.py")
setup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(setup)


class BuildOnly(unittest.TestCase):
    def test_build_without_installation(self):
        def unexpected(*args):
            self.fail("A build-only run looked for disc data")

        with mock.patch("sys.argv", ["setup.py", "--build-only", "-j", "2"]), \
                mock.patch.multiple(setup, utf8_output=mock.DEFAULT, windows_tools=mock.DEFAULT,
                                    check_system=mock.DEFAULT, engine_update=mock.DEFAULT, build=mock.DEFAULT,
                                    current_disc=unexpected, pick_discs=unexpected, load_state=unexpected,
                                    prepare_runtime_data=unexpected, generate=unexpected) as calls, \
                mock.patch("os.chdir"), contextlib.redirect_stdout(io.StringIO()):
            setup.main()
        calls["build"].assert_called_once_with(2, None)


class DiscGone(unittest.TestCase):
    def setUp(self):
        self.state = {}
        self.addCleanup(setattr, setup, "load_state", setup.load_state)
        setup.load_state = lambda: self.state

    def table(self, disc, iso=None):
        self.state = {"disc_image": disc}
        table = setup.region_table(iso)
        return table and table.name

    def test_region_from_the_record(self):
        for iso in (None, Path("/not/there.iso")):
            self.assertIsNone(self.table("SCUS_971.99:4214095872", iso))
            self.assertEqual(self.table("SCES_509.16:4213997568", iso), "SCES-50916.txt")
            self.assertEqual(self.table("SCES_509.16:4214784000", iso), "SCES-50916-2.00.txt")  # (the same boot file's name)

    def test_what_is_due_is_told(self):
        for r in setup.KNOWN_DISCS:
            if r.supported:
                disc = f"{r.boot}:{r.good_size}"
                self.state = {"disc_image": disc}
                self.state["overlay"] = next(f"{disc}:{setup.sources_fingerprint(p)}"
                                             for n, _, p in setup.INSTALL_STEPS if n == "overlay")
                self.assertTrue(setup.disc_steps_due(None, disc))

    def test_nothing_recorded(self):
        with contextlib.redirect_stdout(io.StringIO()) as out, self.assertRaises(SystemExit):
            self.table("")
        self.assertIn("--iso", out.getvalue())


if __name__ == "__main__":
    unittest.main()
