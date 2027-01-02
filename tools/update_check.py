#!/usr/bin/env python3
"""rac1-native's update check (docs/settings.md, "Update check"): run by the game in the background at start,
never by the player. Python's standard library only.

Anonymous HTTPS requests to the GitHub API (one, at most three), for this repository only, and nothing else:
no identifier, no telemetry, nothing about the machine or the player is sent (a request carries a generic
User-Agent, which GitHub requires, and nothing more).

  Stable channel:      GET /repos/<repo>/releases/latest: its tag compared with the installed version.
  Development channel: GET /repos/<repo>/compare/<installed commit>...dev: the commits on the dev branch
                       (where the work goes first; merged into main from time to time) the installed build
                       does not have (GitHub issue #141: main alone missed them). Asked for its second page,
                       one commit long: the first carries every changed file, over 1 MB. With new commits,
                       GET /repos/<repo>/branches/dev too, for dev's own commit. An installed commit that
                       GitHub does not know (never pushed, or gone) is asked again as its version's tag.

The result is written to --out as "key value" lines, which the game reads (src/host/update_check.cpp):

  checked <unix time>        when GitHub was asked
  channel stable|development
  installed <version>        (stable) the installed version / (development) the installed commit
  status ok
  newer 0|1                  something newer than the installed build
  id <tag or commit>         what is newer: the release's tag / dev's commit (what "Skip Version" keeps)
  version <x.y.z>            (stable) the release's version
  commits <n>                (development) the commits on dev not in the installed build
  compared <tag>             (development) the version's tag compared, when GitHub does not know the commit
  notes <text>               (stable) the release notes in short: one line, plain ASCII

A result for the same channel and installed build younger than --max-age seconds is kept as it is,
without asking GitHub again. Exit code 0: --out holds a valid result. On a failure --out is left alone, the
reason is printed and written to "<--out>.error" (one line, for the game's log), and the exit code says what
the Updates page shows (issue #325: all of them used to be "Offline"):

  10  no answer from GitHub (no network, a timeout)
  11  GitHub's limit for anonymous requests (60 an hour for one address)
  12  GitHub knows neither the installed commit nor its version
  13  the secure connection was refused (a certificate: an antivirus or a proxy, or a wrong clock)
  14  anything else (another HTTP error, an answer that is not GitHub's, a result that cannot be written)

Testing by hand:
  python3 tools/update_check.py --out /tmp/u.txt --installed 0.0.9 --force     (an older version: a release found)
  python3 tools/update_check.py --out /tmp/u.txt --api https://127.0.0.1:9 --force  (unreachable: exit 10)
"""

import argparse
import http.client
import json
import re
import sys
import time
import unicodedata
import urllib.error
import urllib.request
from pathlib import Path

REPO = "RAC-Native/rac1-native-game"
DEV_BRANCH = "dev"  # the development channel's branch (tools/setup.py's too)
API = "https://api.github.com"
TIMEOUT = 10  # seconds, the connection and each read
NO_ANSWER, RATE_LIMIT, UNKNOWN_VERSION, CERTIFICATE, OTHER = 10, 11, 12, 13, 14  # exit codes (src/host/update_check.cpp's)
NOTES_MAX = 120  # characters of the release notes kept (the menu's help box scrolls slowly)


class CheckError(Exception):
    """A check that failed: the exit code and the reason, for the log."""

    def __init__(self, code, reason):
        super().__init__(reason)
        self.code = code


def version_tuple(v):
    """'v1.2.3' / '1.2' -> (1, 2, 3) / (1, 2, 0); None when it is not a version."""
    m = re.match(r"^v?(\d+)(?:\.(\d+))?(?:\.(\d+))?", v.strip())
    if not m:
        return None
    return tuple(int(x) if x else 0 for x in m.groups())


def plain_ascii(text):
    """Plain ASCII the game's font can draw: accents dropped, markdown's marks removed, no '%' (a button in the font)."""
    text = unicodedata.normalize("NFKD", text)
    text = text.replace("—", " - ").replace("–", "-").replace("’", "'").replace("‘", "'")
    text = text.replace("“", '"').replace("”", '"')
    text = text.encode("ascii", "ignore").decode("ascii")
    text = re.sub(r"!?\[([^\]]*)\]\([^)]*\)", r"\1", text)  # links and images: their text
    text = re.sub(r"[*_`#>|~]", "", text)
    text = text.replace("%", " percent")
    text = re.sub(r"[^ -~]", " ", text)
    return re.sub(r"\s+", " ", text).strip()


def notes_short(name, body):
    """The release's title (without "rac1-native x.y.z:") and its first paragraph, in short."""
    title = plain_ascii(re.sub(r"^\s*rac1-native\s+v?[\d.]+\s*[:\-]?\s*", "", name or ""))
    para = ""
    for block in re.split(r"\n\s*\n", (body or "").replace("\r", "")):
        b = block.strip()
        if not b or b.startswith("#") or b.startswith("```"):
            continue
        para = plain_ascii(b)
        if para:
            break
    text = title[:1].upper() + title[1:] if title else ""
    if para:
        text = f"{text}. {para}" if text and not text.endswith(".") else (f"{text} {para}" if text else para)
    if len(text) > NOTES_MAX:
        text = text[:NOTES_MAX].rsplit(" ", 1)[0].rstrip(",;:") + "..."
    return text


def http_failure(e):
    """The CheckError for GitHub's HTTP error `e`."""
    try:
        message = str(json.loads(e.read(4096)).get("message", ""))
    except (OSError, ValueError, AttributeError, http.client.HTTPException):
        message = ""
    if e.code == 429 or (e.code == 403 and (e.headers.get("X-RateLimit-Remaining") == "0" or "rate limit" in message.lower())):
        when = ""
        try:
            when = f", again in {max(1, round((int(e.headers['X-RateLimit-Reset']) - time.time()) / 60))} min"
        except (KeyError, TypeError, ValueError):
            pass
        return CheckError(RATE_LIMIT, f"GitHub's limit for anonymous requests was reached (HTTP {e.code}{when})")
    return CheckError(OTHER, f"GitHub answered HTTP {e.code} {e.reason}" + (f": {message}" if message else ""))


def certificate_refused(e):
    """True when the request failed because the server's certificate was refused (by name: a Python without ssl still says why)."""
    return type(getattr(e, "reason", None) or e).__name__ == "SSLCertVerificationError"


def open_url(req):
    """urlopen. On Windows Python trusts the certificates stored in Windows beside its own bundle (the setup's), and OpenSSL
    takes a stored one before the one the server sends: an expired copy left there refuses a good server (issue #325). A
    refused certificate is then checked once more, as strictly, with the bundle alone; refused again, the first reason stays."""
    try:
        return urllib.request.urlopen(req, timeout=TIMEOUT)
    except OSError as e:
        if sys.platform != "win32" or not certificate_refused(e):
            raise
        import ssl
        bundle = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)  # (the certificate and the host name are required)
        bundle.verify_flags = ssl.create_default_context().verify_flags
        bundle.set_default_verify_paths()
        try:
            return urllib.request.urlopen(req, timeout=TIMEOUT, context=bundle)
        except urllib.error.HTTPError:  # (the connection was good: GitHub's own answer)
            raise
        except OSError as again:
            if certificate_refused(again):
                raise e from None
            raise


def get_json(api, path):
    """GitHub's answer; None when it does not know what `path` names (404); CheckError on any other failure."""
    req = urllib.request.Request(api + path, headers={"Accept": "application/vnd.github+json",
                                                     "User-Agent": "rac1-native-update-check",
                                                     "X-GitHub-Api-Version": "2022-11-28"})
    try:
        with open_url(req) as r:
            answer = json.load(r)
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return None
        raise http_failure(e) from e
    except (OSError, http.client.HTTPException) as e:  # (URLError and the timeouts are OSErrors)
        cause = getattr(e, "reason", None) or e
        if certificate_refused(e):
            raise CheckError(CERTIFICATE, f"GitHub's certificate was refused: {cause}") from e
        raise CheckError(NO_ANSWER, f"no answer from {api}: {type(cause).__name__}: {cause}") from e
    except ValueError as e:
        raise CheckError(OTHER, f"the answer is not GitHub's: {e}") from e
    if not isinstance(answer, dict):
        raise CheckError(OTHER, "the answer is not GitHub's: not an object")
    return answer


def check_stable(args, installed):
    """The result's lines for the Stable channel."""
    rel = get_json(args.api, f"/repos/{REPO}/releases/latest")
    if rel is None:
        raise CheckError(OTHER, f"GitHub has no release of {REPO} (HTTP 404)")
    tag = str(rel.get("tag_name", ""))
    latest = version_tuple(tag)
    if latest is None:
        raise CheckError(OTHER, f"the latest release's tag is not a version: {tag!r}")
    # switching from Development (main or dev, ahead of the release tag) to Stable also offers the latest release
    on_dev_main = (args.branch in ("main", DEV_BRANCH) and bool(args.describe) and
                   args.describe != tag and args.describe != f"{tag}-dirty")
    newer = latest > version_tuple(installed) or on_dev_main
    return [f"newer {int(newer)}", f"id {plain_ascii(tag)}", "version " + ".".join(map(str, latest)),
            "notes " + notes_short(str(rel.get("name") or ""), str(rel.get("body") or ""))]


def check_development(args, installed):
    """The result's lines for the Development channel."""
    bases = [installed] if re.fullmatch(r"[0-9a-f]{7,40}|v\d+(?:\.\d+)*", installed) else []
    if version_tuple(args.installed) is not None:
        tag = "v" + args.installed.strip().lstrip("v")
        if tag not in bases:
            bases.append(tag)
    for base in bases:
        # (page 2: the files changed are only on the first; ahead_by counts every commit on any page)
        cmp = get_json(args.api, f"/repos/{REPO}/compare/{base}...{DEV_BRANCH}?per_page=1&page=2")
        if cmp is not None:
            break
    else:
        raise CheckError(UNKNOWN_VERSION, f"GitHub does not know {' or '.join(bases) or repr(installed)}, or has no branch {DEV_BRANCH}")
    if not isinstance(cmp.get("ahead_by"), int):
        raise CheckError(OTHER, "the answer is not GitHub's: no ahead_by in the comparison")
    ahead = cmp["ahead_by"]  # (dev's commits the installed build lacks)
    head = installed
    if ahead > 0:
        tip = (get_json(args.api, f"/repos/{REPO}/branches/{DEV_BRANCH}") or {}).get("commit")
        head = str(tip.get("sha", "")) if isinstance(tip, dict) else ""
        if not re.fullmatch(r"[0-9a-f]{40}", head):
            raise CheckError(OTHER, f"GitHub did not say which commit {DEV_BRANCH} is at")
    lines = [f"newer {int(ahead > 0)}", f"id {head}", f"commits {ahead}"]
    if base != installed:
        lines.append(f"compared {base}")
    return lines


def read_result(path):
    out = {}
    try:
        for line in path.read_text(encoding="ascii", errors="replace").splitlines():
            k, _, v = line.partition(" ")
            out[k] = v
    except OSError:
        return {}
    return out


def error_file(out):
    return out.with_name(out.name + ".error")


def main():
    ap = argparse.ArgumentParser(description="rac1-native's update check (run by the game).")
    ap.add_argument("--out", required=True, help="the result's file")
    ap.add_argument("--channel", choices=("stable", "development"), default="stable")
    ap.add_argument("--installed", default="", help="the installed version (x.y.z); development: compared when GitHub does not know --commit")
    ap.add_argument("--describe", default="", help="stable: git describe of the installed build (detects switching from main to stable)")
    ap.add_argument("--branch", default="", help="stable: git branch of the installed build (main or dev: ahead of the release)")
    ap.add_argument("--commit", default="", help="development: the installed commit or v<version> tag")
    ap.add_argument("--max-age", type=int, default=6 * 3600, help="seconds a result is kept without asking again")
    ap.add_argument("--force", action="store_true", help="ask GitHub even when the result is recent")
    ap.add_argument("--api", default=API, help="testing: another API's address")
    args = ap.parse_args()
    out = Path(args.out)
    installed = args.commit if args.channel == "development" else args.installed
    old = read_result(out)
    now = int(time.time())
    try:
        age = now - int(old.get("checked", "0"))
    except ValueError:
        age = -1
    if (not args.force and old.get("status") == "ok" and old.get("channel") == args.channel and
            old.get("installed") == installed and old.get("describe", "") == args.describe and 0 <= age < args.max_age):
        return 0  # (recent: GitHub not asked)

    lines = [f"checked {now}", f"channel {args.channel}", f"installed {installed}", f"describe {args.describe}", "status ok"]
    try:
        if args.channel == "stable":
            if version_tuple(installed) is None:
                raise CheckError(UNKNOWN_VERSION, f"the installed version is not one: {installed!r}")
            lines += check_stable(args, installed)
        else:
            lines += check_development(args, installed)
        try:
            out.parent.mkdir(parents=True, exist_ok=True)
            tmp = out.with_suffix(out.suffix + ".tmp")
            tmp.write_text("\n".join(lines) + "\n", encoding="ascii")
            tmp.replace(out)
            error_file(out).unlink(missing_ok=True)
        except OSError as e:
            raise CheckError(OTHER, f"the result cannot be written: {e}") from e
    except Exception as e:
        if isinstance(e, CheckError):
            code, reason = e.code, str(e)
        else:
            code, reason = OTHER, f"{type(e).__name__}: {e}"
        reason = re.sub(r"\s+", " ", reason)[:400].encode("ascii", "backslashreplace").decode("ascii")
        print(f"update check: {reason}")
        try:
            error_file(out).write_text(reason + "\n", encoding="ascii")
        except OSError:
            pass
        return code
    return 0


if __name__ == "__main__":
    sys.exit(main())
