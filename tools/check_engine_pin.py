#!/usr/bin/env python3
"""check_engine_pin.py - the engine this checkout pins must be a release of rac-engine (docs/branches.md).

engine/ (the submodule rac-engine) is pinned to a commit. That commit must carry a release tag vX.Y.Z of rac-engine,
the tag must be on the engine's dev branch, and CMakeLists.txt's RAC_GAME_ENGINE_VERSION must say the same X.Y.Z. A pin
on a commit between two releases, or on a branch other than dev, is how the four ports ended up on four different
engines (2026-12-19): this check refuses it.

    python3 tools/check_engine_pin.py [--ref <commit or branch>] [--offline]

--ref       check the pin of that commit (default HEAD), e.g. what is being pushed
--offline   do not fetch the engine's tags and dev from origin (the check then uses what engine/ already has)

Exit status 0: the pin is a release; 1: it is not (the reason on stderr); 2: the check could not run.
Used by tools/setup.py (before a build), the launcher's build, and tools/hooks/pre-push.
"""
import argparse
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TAG = re.compile(r"^v(\d+)\.(\d+)\.(\d+)$")


# (a hook runs with GIT_DIR and the like set to the game's repository: engine/'s commands must not inherit them, or
# they read the game's objects; a worktree's GIT_DIR is not ROOT/.git either)
_ENV = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}


def git(*args, cwd=ROOT):
    r = subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True, env=_ENV)
    return r.returncode, r.stdout.strip()


def pinned_commit(ref):
    rc, out = git("ls-tree", ref, "engine")
    m = re.match(r"^160000 commit ([0-9a-f]{40})\tengine$", out)
    return m.group(1) if rc == 0 and m else None


def game_engine_version(ref):
    rc, text = git("show", f"{ref}:CMakeLists.txt")
    if rc != 0:
        return None
    m = re.search(r"^\s*set\(RAC_GAME_ENGINE_VERSION\s+([0-9.]+)\s*\)", text, re.M)
    return m.group(1) if m else None


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--ref", default="HEAD")
    ap.add_argument("--offline", action="store_true")
    a = ap.parse_args()

    commit = pinned_commit(a.ref)
    if commit is None:
        print(f"[engine pin] {a.ref} pins no engine/ submodule", file=sys.stderr)
        return 2
    eng = os.path.join(ROOT, "engine")
    if git("rev-parse", "--git-dir", cwd=eng)[0] != 0:
        print("[engine pin] engine/ is not initialised: git submodule update --init", file=sys.stderr)
        return 2
    if not a.offline:
        git("fetch", "-q", "--tags", "origin", "+refs/heads/dev:refs/remotes/origin/dev", cwd=eng)
    if git("cat-file", "-e", f"{commit}^{{commit}}", cwd=eng)[0] != 0:
        print(f"[engine pin] engine commit {commit[:12]} is unknown to engine/ (not on GitHub?)", file=sys.stderr)
        return 1
    _, tags = git("tag", "--points-at", commit, cwd=eng)
    releases = [t for t in tags.split() if TAG.match(t)]
    if not releases:
        print(f"[engine pin] engine/ is pinned to {commit[:12]}, which is no release (vX.Y.Z tag of rac-engine). "
              "Pin a release: cd engine && git checkout vX.Y.Z, then set RAC_GAME_ENGINE_VERSION to X.Y.Z.", file=sys.stderr)
        return 1
    tag = sorted(releases, key=lambda t: tuple(int(x) for x in TAG.match(t).groups()))[-1]
    rc, _ = git("merge-base", "--is-ancestor", commit, "refs/remotes/origin/dev", cwd=eng)
    if rc != 0:
        print(f"[engine pin] the release {tag} ({commit[:12]}) is not on rac-engine's dev branch", file=sys.stderr)
        return 1
    want = game_engine_version(a.ref)
    if want != tag[1:]:
        print(f"[engine pin] engine/ is {tag} but CMakeLists.txt sets RAC_GAME_ENGINE_VERSION {want or '(none)'}",
              file=sys.stderr)
        return 1
    print(f"[engine pin] engine {tag} ({commit[:12]}), a release on rac-engine dev")
    return 0


if __name__ == "__main__":
    sys.exit(main())
