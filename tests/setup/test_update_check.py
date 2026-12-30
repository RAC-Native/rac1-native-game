"""tools/update_check.py against a GitHub made up here: what it writes, and the exit code and reason of each failure (GitHub
issue #325). No network but this machine's own.
Run: python3 tests/setup/test_update_check.py"""
import http.server
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPO = "/repos/RAC-Native/rac1-native-game"
OLD, NEW = "1" * 40, "2" * 40  # (a commit GitHub knows, and dev's)


class GitHub(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.server.asked.append(self.path)
        code, headers, body = self.server.answers.get(self.path.partition("?")[0], (404, {}, {"message": "Not Found"}))
        body = body if isinstance(body, bytes) else json.dumps(body).encode()
        self.send_response(code)
        for k, v in headers.items():
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class UpdateCheck(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="rac1-check-"))
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        self.out = self.dir / "update_check.txt"
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), GitHub)
        self.server.asked, self.server.answers = [], {}
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.api = f"http://127.0.0.1:{self.server.server_port}"

    def compare(self, base, ahead):
        self.server.answers[f"{REPO}/compare/{base}...dev"] = (200, {}, {"ahead_by": ahead, "commits": []})
        self.server.answers[f"{REPO}/branches/dev"] = (200, {}, {"commit": {"sha": NEW}})

    def check(self, *args, channel="development", commit=OLD, installed="0.9.2"):
        r = subprocess.run([sys.executable, str(ROOT / "tools/update_check.py"), "--out", str(self.out), "--channel", channel,
                            "--commit", commit, "--installed", installed, "--api", self.api, *args],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60,
                           env=dict(os.environ, NO_PROXY="127.0.0.1", no_proxy="127.0.0.1"))
        self.assertNotIn("Traceback", r.stdout)
        return r.returncode

    def result(self):
        return dict(line.partition(" ")[::2] for line in self.out.read_text().splitlines())

    def fails(self, code, text, *args, **kw):
        self.assertEqual(self.check(*args, **kw), code)
        reason = Path(str(self.out) + ".error").read_text()
        self.assertIn(text, reason)
        self.assertEqual(reason.count("\n"), 1)

    def test_new_commits(self):
        self.compare(OLD, 3)
        self.assertEqual(self.check(), 0)
        r = self.result()
        self.assertEqual((r["installed"], r["newer"], r["commits"], r["id"]), (OLD, "1", "3", NEW))
        self.assertNotIn("compared", r)
        self.assertIn("page=2", self.server.asked[0])  # (without the changed files)

    def test_latest(self):
        self.compare(OLD, 0)
        self.assertEqual(self.check(), 0)
        self.assertEqual((self.result()["newer"], self.result()["id"]), ("0", OLD))
        self.assertEqual(len(self.server.asked), 1)

    def test_unknown_commit_compared_by_its_version(self):
        self.compare("v0.9.2", 5)
        self.assertEqual(self.check(), 0)
        r = self.result()
        self.assertEqual((r["installed"], r["commits"], r["compared"]), (OLD, "5", "v0.9.2"))

    def test_zip(self):  # (no commit: the game gives the version's tag)
        self.compare("v0.9.2", 5)
        self.assertEqual(self.check(commit="v0.9.2"), 0)
        self.assertNotIn("compared", self.result())

    def test_unknown_version(self):
        self.fails(12, "v0.9.2")
        self.assertEqual(len(self.server.asked), 2)

    def test_rate_limit(self):
        self.server.answers[f"{REPO}/compare/{OLD}...dev"] = (
            403, {"X-RateLimit-Remaining": "0", "X-RateLimit-Reset": str(int(time.time()) + 600)}, {"message": "API rate limit exceeded"})
        self.fails(11, "10 min")
        self.assertEqual(len(self.server.asked), 1)

    def test_http_error(self):
        self.server.answers[f"{REPO}/compare/{OLD}...dev"] = (502, {}, b"<html>")
        self.fails(14, "HTTP 502")

    def test_not_github(self):  # (a hotel's sign-in page)
        self.server.answers[f"{REPO}/compare/{OLD}...dev"] = (200, {}, b"<html>sign in</html>")
        self.fails(14, "not GitHub's")

    def test_no_network(self):
        with socket.socket() as s:
            s.bind(("127.0.0.1", 0))
            port = s.getsockname()[1]
        self.fails(10, "no answer", "--api", f"http://127.0.0.1:{port}")

    def test_result_not_writable(self):
        self.compare(OLD, 0)
        self.out.mkdir()
        self.fails(14, "cannot be written")

    def test_failure_keeps_the_last_result_and_success_removes_the_reason(self):
        self.compare(OLD, 0)
        self.assertEqual(self.check(), 0)
        kept = self.out.read_text()
        self.server.answers.clear()
        self.fails(12, "does not know", "--force")
        self.assertEqual(self.out.read_text(), kept)
        self.compare(OLD, 0)
        self.assertEqual(self.check("--force"), 0)
        self.assertFalse(Path(str(self.out) + ".error").exists())

    def test_recent_result_asks_nothing(self):
        self.compare(OLD, 0)
        self.check()
        self.server.asked.clear()
        self.assertEqual(self.check(), 0)
        self.assertEqual(self.server.asked, [])

    def test_stable(self):
        self.server.answers[f"{REPO}/releases/latest"] = (200, {}, {"tag_name": "v0.9.3", "name": "rac1-native 0.9.3: x", "body": "y"})
        self.assertEqual(self.check(channel="stable"), 0)
        self.assertEqual((self.result()["newer"], self.result()["version"]), ("1", "0.9.3"))

    def test_stable_without_release(self):
        self.fails(14, "404", channel="stable")


if __name__ == "__main__":
    unittest.main()
