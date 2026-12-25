"""tools/setup.py with no disc image and no one to ask for it. Windows takes NUL for a terminal, so the question is asked there and
ends at once. Run: python3 tests/setup/test_disc_question.py"""
import contextlib
import importlib.util
import io
import sys
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("rac1_setup", ROOT / "tools/setup.py")
setup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(setup)


class DiscQuestion(unittest.TestCase):
    def test_no_one_to_answer(self):
        for terminal in (False, True):
            with mock.patch.object(setup, "known_iso", return_value=None), \
                    mock.patch.object(sys, "stdin", mock.Mock(isatty=lambda: terminal)), \
                    mock.patch("builtins.input", side_effect=EOFError), \
                    contextlib.redirect_stdout(io.StringIO()) as out, self.assertRaises(SystemExit) as e:
                setup.find_iso(None)
            self.assertEqual(e.exception.code, 1)
            self.assertIn("--iso", out.getvalue())


if __name__ == "__main__":
    unittest.main()
