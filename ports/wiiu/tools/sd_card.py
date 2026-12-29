#!/usr/bin/env python3
"""Writes the Wii U's staged tree (wiiu_setup.py) onto a real SD card in the PC's reader, a card that also holds Aroma, other
programs, the player's saves, settings and mods:

  - it writes only under rac1-native/ and wiiu/apps/rac1-native/, and looks at nothing else on the card;
  - it replaces or removes a file only when the card's record says that it was put there by this script or by rac1-link, and its
    bytes are still those. Any other file in the way stops the run before anything is written (--keep-aside: such files are
    moved to rac1-native/kept-files/<date>/ first);
  - saves (memcard/), options (config/), mods/ and an existing run.cfg are never written, replaced or removed.

The record is rac1-link's own, rac1-native/.link/manifest.txt (link_server.c man_save), so a card made here is up to date for
rac1-link and the other way round. Each file is written to .link/pc-copy.tmp, checked against the manifest's SHA-1 while it is
copied, and renamed into place; the program is written last. A run that stopped half way goes on from there when run again.

    python3 ports/wiiu/tools/sd_card.py --tree build-wiiu/sd --manifest build-wiiu/sd-manifest.txt --card /media/me/WIIU
"""
import argparse
import hashlib
import os
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

GAME = "rac1-native"
RECORD = GAME + "/.link/manifest.txt"
TEMP = GAME + "/.link/pc-copy.tmp"
ASIDE = GAME + "/kept-files"
RPX = "wiiu/apps/rac1-native/rac1-native.rpx"
RUN_CFG = GAME + "/run.cfg"
# All that is ever written, and the only places a file of ours is removed from (run.cfg: written when there is none).
OURS = (GAME + "/assets/", GAME + "/shaders/", RPX)
FAT_MAX = (1 << 32) - 1
CHUNK = 4 << 20
CLUSTER = 64 << 10  # (the largest a FAT32 card has: the space asked for is never too little)
CANNOT_READ = {"exfat", "ntfs", "ntfs3", "fuseblk", "apfs", "hfs", "ext4", "btrfs", "xfs"}


class CardError(Exception):
    pass


class Conflicts(CardError):
    """Files on the card, where ours go, that nobody recorded as ours or that changed since."""

    def __init__(self, paths):
        self.paths = paths
        shown = "\n".join("    " + p for p in paths[:20]) + ("\n    ..." if len(paths) > 20 else "")
        super().__init__("%d file(s) on the card are in the way and were not put there by this program (or were changed "
                         "since):\n%s\nNothing was written. Move them away, or use --keep-aside to have them moved to "
                         "%s/ on the card." % (len(paths), shown, ASIDE))


def ours(rel):
    return rel == RPX or rel.startswith(OURS[:2])


def check_rel(rel):
    parts = rel.split("/")
    bad = any(p in ("", ".", "..") or p[0] == " " or p[-1] in " ." for p in parts) or \
        any(ord(c) < 32 or ord(c) > 126 or c in '\\:*?"<>|' for c in rel) or len(rel) > 240
    if bad or not (ours(rel) or rel == RUN_CFG):
        raise CardError("the manifest has a path that does not belong on the card: %r" % rel)


def sha1_of(path, tick=None):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(CHUNK), b""):
            h.update(b)
            if tick:
                tick(len(b))
    return h.hexdigest()


def file_system(card):
    """The card's file system in lower case, or None when it cannot be told."""
    try:
        if os.name == "nt":
            import ctypes
            name = ctypes.create_unicode_buffer(64)
            root = os.path.splitdrive(str(card))[0] + "\\"
            ok = ctypes.windll.kernel32.GetVolumeInformationW(root, None, 0, None, None, None, name, 64)
            return name.value.lower() if ok else None
        if sys.platform == "darwin":
            lines = subprocess.run(["mount"], capture_output=True, text=True).stdout.splitlines()
            mounts = [(ln.split(" on ", 1)[1].rsplit(" (", 1)[0], ln.rsplit("(", 1)[1].split(",")[0].strip(")"))
                      for ln in lines if " on " in ln and "(" in ln]
        else:
            with open("/proc/self/mounts") as f:
                rows = [ln.split() for ln in f]
            mounts = [(r[1].encode().decode("unicode_escape"), r[2]) for r in rows]
    except (OSError, IndexError, ValueError):
        return None
    best = max((m for m in mounts if str(card) == m[0] or str(card).startswith(m[0].rstrip("/") + "/")),
               key=lambda m: len(m[0]), default=None)
    return best[1].lower() if best else None


class Card:
    def __init__(self, root):
        self.root = Path(root)
        self.record = {}  # path in lower case (FAT's names) -> (kind, size, sha1, path)
        self.dirs_ok = set()
        self.dirty = False
        self.saved = time.monotonic()
        try:
            with open(self.root / RECORD, encoding="utf-8", errors="surrogateescape", newline="\n") as f:
                for line in f:
                    v = line.rstrip("\r\n").split("\t", 3)
                    if len(v) == 4 and v[0] in "FP" and v[1].isdigit():
                        self.record[v[3].lower()] = (v[0], int(v[1]), v[2], v[3])
        except FileNotFoundError:
            pass

    def path(self, rel):
        """The file's place on the card; an error when a link would lead it somewhere else."""
        p = self.root / rel
        if p.parent not in self.dirs_ok:
            there = os.path.join(os.path.realpath(self.root), *rel.split("/")[:-1])
            if os.path.realpath(p.parent).lower() != there.lower():
                raise CardError("%s is a link to another place" % p.parent)
            for d in p.parents:
                if d == self.root:
                    break
                if d.exists() and not d.is_dir():
                    raise CardError("%s should be a folder" % d)
            self.dirs_ok.add(p.parent)
        if p.is_symlink():
            raise CardError("%s is a link" % p)
        return p

    def recorded(self, rel):
        r = self.record.get(rel.lower())
        return r if r and r[0] == "F" else None

    def set(self, rel, size, sha):
        self.record[rel.lower()] = ("F", size, sha, rel)
        self.dirty = True

    def forget(self, rel):
        self.dirty = self.record.pop(rel.lower(), None) is not None or self.dirty

    def save(self, every=0.0):
        if not self.dirty or time.monotonic() - self.saved < every:
            return
        if hasattr(os, "sync"):
            os.sync()  # (what the record says is there is on the card before the record is)
        p = self.path(RECORD)
        p.parent.mkdir(parents=True, exist_ok=True)
        new = p.with_name("manifest.new")
        with open(new, "w", encoding="utf-8", errors="surrogateescape", newline="\n") as f:
            f.writelines("%s\t%d\t%s\t%s\n" % r for r in self.record.values())
            f.flush()
            os.fsync(f.fileno())
        os.replace(new, p)
        self.dirty = False
        self.saved = time.monotonic()


class Percent:
    def __init__(self, rep, total):
        self.rep, self.total, self.done, self.last = rep, max(total, 1), 0, -1

    def __call__(self, n):
        self.done += n
        pct = min(100, self.done * 100 // self.total)
        if pct != self.last:
            self.last = pct
            self.rep.percent(pct)


def copy_in(card, src, rel, size, sha, tick):
    """The staged file into its place, through the one temporary file."""
    dst, tmp = card.path(rel), card.path(TEMP)
    tmp.parent.mkdir(parents=True, exist_ok=True)
    dst.parent.mkdir(parents=True, exist_ok=True)
    h, n = hashlib.sha1(), 0
    with open(src, "rb") as f, open(tmp, "wb") as out:
        for b in iter(lambda: f.read(CHUNK), b""):
            h.update(b)
            out.write(b)
            n += len(b)
            tick(len(b))
        out.flush()
        if size >= 1 << 20 or not hasattr(os, "sync"):
            os.fsync(out.fileno())
    if n != size or h.hexdigest() != sha:
        tmp.unlink()
        raise CardError("%s is not what the manifest says: run the setup again" % src)
    os.replace(tmp, dst)
    if card.record.get(rel.lower(), ("",))[0] == "P":
        card.path(rel + ".part").unlink(missing_ok=True)  # (rac1-link's own, of a transfer that had not ended)
    card.set(rel, size, sha)


def write_card(rep, rows, tree, root, keep_aside=False, movies=True, verify=False):
    """Brings the card in `root` up to the manifest's rows [(path, size, sha1, component)], whose files are in `tree`."""
    root, tree = Path(os.path.abspath(root)), Path(tree)
    if not root.is_dir():
        raise CardError("no card in %s" % root)
    if os.path.realpath(root) == os.path.realpath(tree):
        raise CardError("%s is the staged tree itself, not a card" % root)
    fs = file_system(root)
    if fs in CANNOT_READ and os.path.ismount(root):
        raise CardError("the card in %s is %s: the Wii U reads FAT32 cards only" % (root, fs))
    names = {}
    for rel, size, _sha, _comp in rows:
        check_rel(rel)
        if names.setdefault(rel.lower(), rel) != rel:
            raise CardError("two files differ only by their capitals: %s, %s" % (names[rel.lower()], rel))
        if size > FAT_MAX:
            raise CardError("%s is too big for a FAT32 card" % rel)
    aroma = (root / "wiiu/environments/aroma").is_dir()
    rep.event("card", path=str(root), fs=fs, aroma=aroma)
    if not aroma:
        rep.info("no Aroma on this card (wiiu/environments/aroma): the game needs it to start")

    # What is there: nothing is written before all of it is known.
    card = Card(root)
    rows = [r for r in rows if movies or r[3] != "movies"]
    todo, conflicts, to_hash, replaced = [], [], [], 0
    for r in rows:
        rel, size, sha, _comp = r
        p = card.path(rel)
        if rel == RUN_CFG:
            if not os.path.lexists(p):
                todo.append(r)
            continue
        if not os.path.lexists(p):
            todo.append(r)
            continue
        if not p.is_file():
            raise CardError("%s on the card is not a file" % rel)
        have, rec = p.stat().st_size, card.recorded(rel)
        if rec and rec[1] == have and (size, sha) == (rec[1], rec[2]) and not verify:
            continue
        if have != size and (not rec or rec[1] != have):
            conflicts.append(rel)
        else:
            to_hash.append((r, p, have, rec))
    if to_hash:
        rep.info("reading %d file(s) already on the card" % len(to_hash))
    tick = Percent(rep, sum(t[2] for t in to_hash))
    for r, p, have, rec in to_hash:
        rel, size, sha, _comp = r
        got = sha1_of(p, tick)
        if (have, got) == (size, sha):
            card.set(rel, size, sha)
        elif rec and got == rec[2]:
            todo.append(r)
            replaced += have
        else:
            conflicts.append(rel)
    if conflicts and not keep_aside:
        raise Conflicts(sorted(conflicts))
    missing = [r[0] for r in todo + [r for r in rows if r[0] in conflicts]
               if not (tree / r[0]).is_file() or (tree / r[0]).stat().st_size != r[1]]
    if missing:
        raise CardError("the staged tree does not match its manifest (%d files, e.g. %s): run the setup again" % (
            len(missing), missing[0]))
    todo += [r for r in rows if r[0] in conflicts]
    todo.sort(key=lambda r: r[3] == "game")  # (the program last: a card half made does not start)
    need = sum(-(-r[1] // CLUSTER) * CLUSTER for r in todo) - replaced + (max((r[1] for r in todo), default=0) if replaced
                                                                         else 0) + (1 << 20)
    free = shutil.disk_usage(root).free
    if todo and need > free:
        raise CardError("the card is too full: %.0f MiB to write, %.0f MiB free" % (need / 2**20, free / 2**20))

    old_handler = None
    try:
        old_handler = signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))  # (stopped by the launcher: the record is kept)
    except ValueError:
        pass  # (not the main thread)
    removed = 0
    try:
        card.path(TEMP).unlink(missing_ok=True)  # (a run that was stopped)
        stamp = time.strftime("%Y%m%d-%H%M%S")
        for rel in sorted(conflicts):
            aside = card.path("%s/%s/%s" % (ASIDE, stamp, rel))
            aside.parent.mkdir(parents=True, exist_ok=True)
            os.rename(card.path(rel), aside)
            card.forget(rel)
        if conflicts:
            rep.info("%d file(s) moved to %s/%s on the card" % (len(conflicts), ASIDE, stamp))
        tick = Percent(rep, sum(r[1] for r in todo))
        for rel, size, sha, _comp in todo:
            copy_in(card, tree / rel, rel, size, sha, tick)
            if rel == RUN_CFG:
                card.forget(rel)  # (the player's from now on)
            card.save(every=10.0)
        # what an earlier version put there and this one does not have
        for kind, size, sha, rel in list(card.record.values()):
            if kind != "F" or rel.lower() in names or not ours(rel):
                continue
            try:
                check_rel(rel)
                p = card.path(rel)
            except CardError:
                continue
            if p.is_file():
                if p.stat().st_size != size or sha1_of(p) != sha:
                    rep.info("kept: %s (changed since it was put there)" % rel)
                    card.forget(rel)
                    continue
                p.unlink()
                removed += 1
                d = p.parent
                while d not in (root / GAME, root / "wiiu/apps") and not os.listdir(d):
                    d.rmdir()
                    d = d.parent
            card.forget(rel)
    finally:
        try:
            card.save()
        finally:
            if old_handler is not None:
                signal.signal(signal.SIGTERM, old_handler)
    if hasattr(os, "sync"):
        os.sync()
    counts = {"written": len(todo), "kept": len(rows) - len(todo), "removed": removed, "aside": len(conflicts),
              "bytes": sum(r[1] for r in todo)}
    rep.info("the card is ready: %d file(s) written (%.1f MiB), %d already there, %d of an earlier version removed" % (
        counts["written"], counts["bytes"] / 2**20, counts["kept"], removed))
    return counts


def main(argv=None):
    import wiiu_setup
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--tree", required=True, help="the staged tree (setup.py --wiiu's sd/)")
    ap.add_argument("--manifest", required=True, help="its manifest (sd-manifest.txt)")
    ap.add_argument("--card", required=True, help="the card's folder or drive")
    add_options(ap)
    ap.add_argument("--json", action="store_true", help="JSON lines on stdout")
    args = ap.parse_args(argv)
    rep = wiiu_setup.Report(args.json)
    try:
        c = write_card(rep, wiiu_setup.read_manifest(args.manifest), args.tree, args.card, args.keep_aside,
                       not args.no_movies, args.verify)
        rep.event("done", **c)
        return 0
    except (CardError, wiiu_setup.SetupError, OSError) as e:
        return failed(rep, e)


def add_options(ap):
    ap.add_argument("--keep-aside", action="store_true", help="move files that are in the way, and are not ours, to "
                    "%s/<date>/ on the card" % ASIDE)
    ap.add_argument("--no-movies", action="store_true", help="leave the movies out (those on the card stay)")
    ap.add_argument("--verify", action="store_true", help="read again every file already on the card")


def failed(rep, e):
    """Reports the error; 3 for files in the way (a person decides), else 1."""
    conflicts = getattr(e, "paths", None)
    rep.event("error", text=str(e), **({"conflicts": conflicts} if conflicts else {}))
    if not rep.json:
        print("\nerror: %s" % e, file=sys.stderr)
    return 3 if conflicts else 1


if __name__ == "__main__":
    sys.exit(main())
