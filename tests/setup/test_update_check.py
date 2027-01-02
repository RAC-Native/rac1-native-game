"""tools/update_check.py against a GitHub made up here: what it writes, and the exit code and reason of each failure (GitHub
issue #325). No network but this machine's own. The certificates' tests need the openssl program (skipped without it).
Run: python3 tests/setup/test_update_check.py"""
import http.server
import json
import os
import shutil
import socket
import ssl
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


class Check(unittest.TestCase):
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


class UpdateCheck(Check):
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


# The check as on Windows, its store holding the certificates of STORE's file (they are in Python's own ssl module there)
AS_WINDOWS = """import os, runpy, ssl, sys, urllib.request  # (before sys.platform changes: they read it too)
def store(context, name, purpose):
    if name == "CA":
        context.load_verify_locations(os.environ["STORE"])
ssl.SSLContext._load_windows_store_certs = store
sys.platform = "win32"
sys.argv = sys.argv[1:]
runpy.run_path(sys.argv[0], run_name="__main__")
"""


@unittest.skipUnless(shutil.which("openssl"), "no openssl program")
class Certificates(Check):
    """A GitHub over HTTPS: root > middle > its own certificate. It sends the last two, the bundle has the root."""
    PAST, ENDED, FUTURE = "20200101000000Z", "20210101000000Z", "20991231000000Z"

    def setUp(self):
        super().setUp()
        (self.dir / "new").mkdir()
        (self.dir / "index").touch()
        (self.dir / "serial").write_text("01")
        (self.dir / "ca.cnf").write_text(
            "[ca]\ndefault_ca=d\n[d]\ndatabase=index\nserial=serial\nnew_certs_dir=new\ndefault_md=sha256\npolicy=p\n"
            "unique_subject=no\n[p]\ncommonName=supplied\n[req]\ndistinguished_name=n\n[n]\n"
            "[authority]\nbasicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign\n"
            "subjectKeyIdentifier=hash\nauthorityKeyIdentifier=keyid\n"
            "[server]\nsubjectAltName=DNS:localhost\nsubjectKeyIdentifier=hash\nauthorityKeyIdentifier=keyid\n")
        for name in ("root", "middle", "server", "other"):
            self.openssl("ecparam", "-genkey", "-name", "prime256v1", "-noout", "-out", f"{name}.key")
            self.openssl("req", "-new", "-config", "ca.cnf", "-key", f"{name}.key", "-subj", f"/CN={name}", "-out", f"{name}.csr")
        self.sign("root", "root", self.FUTURE, "-selfsign")
        self.sign("other", "other", self.FUTURE, "-selfsign")
        self.sign("middle", "middle", self.FUTURE, "-cert", "root.pem", by="root")
        self.sign("middle", "expired", self.ENDED, "-cert", "root.pem", by="root")
        self.sign("server", "server", self.FUTURE, "-cert", "middle.pem", by="middle")
        self.sign("server", "server-expired", self.ENDED, "-cert", "middle.pem", by="middle")
        self.compare(OLD, 3)

    def openssl(self, *args):
        r = subprocess.run(["openssl", *args], cwd=self.dir, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.assertEqual(r.returncode, 0, r.stdout)

    def sign(self, name, out, until, *args, by=None):
        self.openssl("ca", "-batch", "-notext", "-config", "ca.cnf", "-in", f"{name}.csr", "-keyfile", f"{by or name}.key", "-startdate",
                     self.PAST, "-enddate", until, "-extensions", "server" if name == "server" else "authority", "-out", f"{out}.pem", *args)

    def https(self, bundle="root", store="expired", server="server", host="localhost"):
        """The check's exit code: `store` in Windows' store, `bundle` Python's own, `server` sent (with middle)."""
        chain = self.dir / "chain.pem"
        chain.write_text((self.dir / f"{server}.pem").read_text() + (self.dir / "middle.pem").read_text())
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(chain, self.dir / "server.key")
        self.server.handle_error = lambda *a: None  # (the refused connections)
        # (the handshake in the connection's own thread)
        self.server.socket = context.wrap_socket(self.server.socket, server_side=True, do_handshake_on_connect=False)
        r = subprocess.run([sys.executable, "-c", AS_WINDOWS, str(ROOT / "tools/update_check.py"), "--out", str(self.out), "--channel",
                            "development", "--commit", OLD, "--installed", "0.9.2", "--api", f"https://{host}:{self.server.server_port}"],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=60,
                           env=dict(os.environ, NO_PROXY="*", no_proxy="*", STORE=str(self.dir / f"{store}.pem"),
                                    SSL_CERT_FILE=str(self.dir / f"{bundle}.pem"), SSL_CERT_DIR=str(self.dir / "new")))
        self.assertNotIn("Traceback", r.stdout)
        return r.returncode

    def refused(self, text, **kw):
        self.assertEqual(self.https(**kw), 13)
        self.assertIn(text, Path(str(self.out) + ".error").read_text())
        self.assertEqual(self.server.asked, [])

    def test_expired_copy_in_the_store(self):
        self.assertEqual(self.https(), 0)
        self.assertEqual(self.result()["commits"], "3")

    def test_store_alone_knows_the_server(self):  # (a company's or an antivirus' own authority: as before)
        self.assertEqual(self.https(bundle="other", store="root"), 0)

    def test_expired_server(self):
        self.refused("expired", server="server-expired", store="other")

    def test_expired_copy_and_an_unknown_server(self):  # (the first reason is the one written)
        self.refused("expired", bundle="other")

    def test_another_name(self):
        self.refused("127.0.0.1", host="127.0.0.1")


if __name__ == "__main__":
    unittest.main()
