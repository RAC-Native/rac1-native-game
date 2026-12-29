#!/usr/bin/env python3
"""The Wii U's SD card (ports/wiiu/tools/sd_card.py) and its staged tree (wiiu_setup.py stage): what is not ours is never
written over, moved or removed. No disc, no console: small made-up trees in a temporary folder."""
import contextlib
import hashlib
import io
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "ports/wiiu/tools"))
import sd_card  # noqa: E402
import wiiu_setup  # noqa: E402

RPX = sd_card.RPX
DISC = "rac1-native/assets/disc/"
V1 = {RPX: b"program 1", "rac1-native/run.cfg": b"RAC1_FRAMES=0\n", "rac1-native/shaders/a.gsh": b"shader a",
      DISC + "toc/1a/row_1ac4.vag": b"sound", DISC + "levels/level03/hdr.pack": b"level three" * 1000,
      DISC + "toc/19/row_1960.pss": b"movie"}
# Everything a player's card holds that is not ours.
PLAYER = {"wiiu/environments/aroma/root.rpx": b"aroma", "wiiu/environments/aroma/modules/setup/x.rpx": b"module",
          "wiiu/apps/other/other.rpx": b"another program", "wiiu/apps/rac1-native-prev/rac1-native.rpx": b"program 0",
          "rac1-native/memcard/BASCUS-97199/save0.bin": b"a save", "rac1-native/config/options.txt": b"options",
          "rac1-native/mods/hat/mod.json": b"{}", "rac1-native/cacert.pem": b"certificates",
          "rac1-native/.link/pair.txt": b"123456", "photos/me.jpg": b"me", "rac1-native/assets/mine.txt": b"mine"}


def sha(b):
    return hashlib.sha1(b).hexdigest()


def comp_of(rel):
    return {"rpx": "game", "cfg": "config", "gsh": "shaders", "pss": "movies"}.get(rel.rsplit(".", 1)[1], "core")


def put(root, files):
    for rel, data in files.items():
        p = root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)


def contents(root):
    return {p.relative_to(root).as_posix(): p.read_bytes() for p in root.rglob("*") if p.is_file()}


class Base(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.tmp = Path(t.name)
        self.card = self.tmp / "card"
        self.card.mkdir()
        self.rep = wiiu_setup.Report(True)

    def write(self, files, **kw):
        tree = Path(tempfile.mkdtemp(dir=self.tmp))
        put(tree, files)
        rows = [(rel, len(b), sha(b), comp_of(rel)) for rel, b in files.items()]
        with contextlib.redirect_stdout(io.StringIO()) as out:
            try:
                return sd_card.write_card(self.rep, rows, tree, self.card, **kw)
            finally:
                self.out = out.getvalue()

    def assertPlayers(self, files=PLAYER):
        now = contents(self.card)
        for rel, data in files.items():
            self.assertEqual(now.get(rel), data, rel)

    def assertCard(self, files):
        now = contents(self.card)
        for rel, data in files.items():
            self.assertEqual(now.get(rel), data, rel)
        self.assertNotIn(sd_card.TEMP, now)


class CardTest(Base):
    def test_first_and_again(self):
        put(self.card, PLAYER)
        self.assertEqual(self.write(V1)["written"], len(V1))
        self.assertCard(V1)
        self.assertPlayers()
        self.assertEqual(set(contents(self.card)), set(V1) | set(PLAYER) | {sd_card.RECORD})
        self.assertEqual(self.write(V1)["written"], 0)
        self.assertEqual(self.write(V1, verify=True)["written"], 0)

    def test_update_removes_only_its_own(self):
        put(self.card, PLAYER)
        self.write(V1)
        (self.card / "rac1-native/run.cfg").write_bytes(b"RAC1_FRAMES=1\n")  # (the player's own settings)
        v2 = dict(V1)
        v2[RPX] = b"program 2"
        del v2["rac1-native/shaders/a.gsh"], v2[DISC + "levels/level03/hdr.pack"]
        c = self.write(v2)
        self.assertEqual((c["written"], c["removed"]), (1, 2))
        self.assertPlayers()
        self.assertEqual((self.card / "rac1-native/run.cfg").read_bytes(), b"RAC1_FRAMES=1\n")
        self.assertEqual((self.card / RPX).read_bytes(), b"program 2")
        self.assertFalse((self.card / DISC / "levels").exists())

    def test_removed_only_if_unchanged(self):
        self.write(V1)
        (self.card / "rac1-native/shaders/a.gsh").write_bytes(b"SHADER A")
        v2 = {k: v for k, v in V1.items() if not k.endswith(".gsh")}
        self.assertEqual(self.write(v2)["removed"], 0)
        self.assertEqual((self.card / "rac1-native/shaders/a.gsh").read_bytes(), b"SHADER A")

    def test_recorded_player_files_stay(self):
        # (rac1-link's `send` can put a file anywhere under rac1-native/: recorded, not part of the game)
        put(self.card, PLAYER)
        rel = "rac1-native/mods/hat/mod.json"
        put(self.card, {sd_card.RECORD: ("F\t2\t%s\t%s\n" % (sha(b"{}"), rel)).encode()})
        self.write(V1)
        self.assertPlayers()

    def test_file_in_the_way(self):
        for theirs in (b"their own program", b"PROGRAM 1"):  # (another size, the same size)
            with self.subTest(theirs):
                put(self.card, dict(PLAYER, **{RPX: theirs}))
                before = contents(self.card)
                with self.assertRaises(sd_card.Conflicts) as e:
                    self.write(V1)
                self.assertEqual(e.exception.paths, [RPX])
                self.assertEqual(contents(self.card), before)
        self.assertEqual(self.write(V1, keep_aside=True)["aside"], 1)
        self.assertCard(V1)
        self.assertPlayers()
        kept = list((self.card / sd_card.ASIDE).rglob("*.rpx"))
        self.assertEqual([p.read_bytes() for p in kept], [b"PROGRAM 1"])

    def test_changed_since(self):
        self.write(V1)
        (self.card / RPX).write_bytes(b"patched 1")
        with self.assertRaises(sd_card.Conflicts):
            self.write(dict(V1, **{RPX: b"program 2"}))
        self.assertEqual((self.card / RPX).read_bytes(), b"patched 1")

    def test_filled_by_hand(self):
        put(self.card, {k: v for k, v in V1.items() if not k.endswith(".cfg")})
        self.assertEqual(self.write(V1)["written"], 1)  # (only run.cfg: the rest is the same and is now recorded)
        self.assertEqual(self.write({RPX: b"program 2"})["removed"], 4)

    def test_stopped_and_resumed(self):
        put(self.card, PLAYER)
        real, n = os.replace, [0]

        def replace(a, b):
            if str(a).endswith("pc-copy.tmp"):
                n[0] += 1
                if n[0] == 3:
                    raise SystemExit(143)
            return real(a, b)
        with mock.patch.object(sd_card.os, "replace", replace), self.assertRaises(SystemExit):
            self.write(V1)
        self.assertFalse((self.card / RPX).exists())  # (the program is last)
        self.assertEqual(self.write(V1)["written"], len(V1) - 2)
        self.assertCard(V1)
        self.assertPlayers()

    def test_no_movies(self):
        movie = DISC + "toc/19/row_1960.pss"
        self.write(V1, movies=False)
        self.assertFalse((self.card / movie).exists())
        self.write(V1)
        self.write(V1, movies=False)
        self.assertTrue((self.card / movie).exists())

    def test_full(self):
        put(self.card, PLAYER)
        with mock.patch.object(sd_card.shutil, "disk_usage", return_value=mock.Mock(free=1000)), \
                self.assertRaisesRegex(sd_card.CardError, "too full"):
            self.write(V1)
        self.assertEqual(contents(self.card), PLAYER)

    def test_bad_paths(self):
        for rel in ("../x.txt", "rac1-native/memcard/save0.bin", "wiiu/environments/aroma/root.rpx", "rac1-native/assets/../a.b",
                    "/etc/a.b", "rac1-native/assets/a:b.c", "wiiu/apps/rac1-native/other.rpx"):
            with self.subTest(rel), self.assertRaises(sd_card.CardError):
                sd_card.check_rel(rel)
        with self.assertRaises(sd_card.CardError):
            self.write({"rac1-native/assets/A.txt": b"1", "rac1-native/assets/a.txt": b"2"})

    def test_links_and_folders(self):
        out = self.tmp / "elsewhere"
        out.mkdir()
        (self.card / "rac1-native").mkdir()
        try:
            os.symlink(out, self.card / "rac1-native/assets")
        except OSError:
            self.skipTest("no links here")
        with self.assertRaises(sd_card.CardError):
            self.write(V1)
        self.assertEqual(contents(out), {})
        os.unlink(self.card / "rac1-native/assets")
        put(self.card, {"rac1-native/assets": b"a file"})
        with self.assertRaises(sd_card.CardError):
            self.write(V1)
        self.assertEqual(contents(self.card), {"rac1-native/assets": b"a file"})

    def test_wrong_staged_file(self):
        tree = self.tmp / "tree"
        put(tree, {RPX: b"program 1"})
        with contextlib.redirect_stdout(io.StringIO()), self.assertRaises(sd_card.CardError):
            sd_card.write_card(self.rep, [(RPX, 9, sha(b"program 2"), "game")], tree, self.card)
        self.assertFalse((self.card / RPX).exists())

    def test_not_fat32(self):
        with mock.patch.object(sd_card, "file_system", return_value="exfat"), \
                mock.patch.object(sd_card.os.path, "ismount", return_value=True), self.assertRaises(sd_card.CardError):
            self.write(V1)


class StageTest(Base):
    def setUp(self):
        super().setUp()
        self.src = self.tmp / "src"
        self.build = self.tmp / "build"
        self.build.mkdir()

    def stage(self, files, sd):
        put(self.src, files)
        return wiiu_setup.stage(self.rep, {r: (self.src / r, "core") for r in files}, sd, self.build)

    def test_own_folder(self):
        sd = self.build / "sd"
        put(sd, {"rac1-native/shaders/old.gsh": b"from before there was a record"})
        self.stage(V1, sd)
        self.assertEqual(contents(sd), V1)
        put(sd, {"note.txt": b"mine"})
        v2 = {RPX: V1[RPX]}
        self.stage(v2, sd)
        self.assertEqual(contents(sd), dict(v2, **{"note.txt": b"mine"}))
        self.assertFalse((sd / "rac1-native").exists())

    def test_card_or_full_folder_refused(self):
        for files in (PLAYER, {"photos/me.jpg": b"me"}):
            put(self.card, files)
            before = contents(self.card)
            with self.assertRaises(wiiu_setup.SetupError):
                self.stage(V1, self.card)
            self.assertEqual(contents(self.card), before)

    def test_file_added_where_ours_goes(self):
        sd = self.tmp / "sd"
        self.stage({RPX: V1[RPX]}, sd)
        put(sd, {"rac1-native/shaders/a.gsh": b"mine"})
        with self.assertRaises(wiiu_setup.SetupError):
            self.stage(V1, sd)
        self.assertEqual((sd / "rac1-native/shaders/a.gsh").read_bytes(), b"mine")


if __name__ == "__main__":
    unittest.main()
