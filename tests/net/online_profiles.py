"""Run with python3 tests/net/online_profiles.py BUILD/rac1-native ASSETS [--baseline DEV_BINARY].

Uses two or three actual game processes, a private LAN port, temporary cards and settings.
Requires a build with dev tools and the network lobby. GPU selection is inherited.
"""
import argparse
import filecmp
import os
from pathlib import Path
import re
import shutil
import socket
import struct
import subprocess
import tempfile
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("game", type=Path)
parser.add_argument("assets", type=Path)
parser.add_argument("--baseline", type=Path)
CONTACTS = ["g34-guest", "g34-host", "orxon-guest", "orxon-host"]
GIANT = ["giant-guest", "giant-host"]
WEAPON = ["same-weapon"]
LIFT = ["lift-host", "lift-guest"]
SOLO = ["lift-held"]
RESPAWNS = ["respawn-host", "respawn-guest"]
RACES = ["rilgar-pair", "rilgar-solo", "kalebo-pair", "kalebo-solo"]
ACTIVITIES = RACES + RESPAWNS + CONTACTS + ["rilgar-late", "shared-slot", "flight-guest", "flight-host", "ship-map", "scene", "kerwan", "movie"] + GIANT + WEAPON + LIFT + SOLO
TRAVEL = ["shared-flight-guest", "shared-flight-host", "shared-map-back", "guest-consent"]
NONSTOP = ["arrival", "arrival-coop", "vendor-own", "vendor-coop", "vendor-pda", "vendor-buy", "pause-alone", "pause-before", "room-merge"]
CASES = ACTIVITIES + TRAVEL + NONSTOP + [
    "bodies",
    "planet-order", "consent", "coop", "shared", "saves", "kill", "stall", "gaspar", "planet", "three",
    "coop-save", "shared-save", "shared-r1s", "cancel", "write-failure", "resume",
]
parser.add_argument("--old", type=Path, help="an earlier release's program for one side of the NONSTOP cases")
parser.add_argument("--shots", type=Path, help="keep the screenshots of the cases that take them in this directory")
parser.add_argument("--old-side", choices=["host", "guest"], default="guest")
parser.add_argument("--case", choices=CASES + ["offline"])
args = parser.parse_args()
game = args.game.resolve(strict=True)
assets = args.assets.resolve(strict=True)

STYLE = ("0101000010000000000000000000", "030201013d0101010c0605010102")
EDIT = "030201013e0101010c0605000102"
DEVICE = ("hd=0 vibration=0 triggers=0 fx=800 music=500", "hd=1 vibration=2 triggers=1 fx=300 music=900")
CHANGED = "hd=1 vibration=2 triggers=0 fx=150 music=450"
KEYS = """controls movement quick_select_rings lock_buttons lock_speed lock_up_down lock_left_right
lock_aim_assist aim_height aim_distance aim_side""".split()


def launch(d, frames, binary=game, **options):
    d.mkdir(exist_ok=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith("RAC1_") or k in
           ("RAC1_GPU", "RAC1_RENDERER", "RAC1_GPU_WATCH")}
    env.update(HOME=str(d), XDG_CONFIG_HOME=str(d / "conf"), XDG_DATA_HOME=str(d / "data"))
    env.update({f"RAC1_{k}": str(v) for k, v in dict(
        HEADLESS=1, NO_AUDIO=1, NO_MOVIES=1, WINDOW="640x360", ASSETS=assets,
        FRAMES=frames, ADVANCED=1, GOTO="1@100", SIM_INPUT="shipskip", NET_SERVER="",
        NET_PUNCH=0, TEST_SESSION_SLOT=-1, MEMCARD_DIR=d / "card", SAVES_DIR=d / "saves").items()})
    env.update({f"RAC1_{k}": str(v) for k, v in options.items()})
    with (d / "log").open("w") as log:
        return subprocess.Popen([binary, "--debug-tools"], cwd=d, env=env, stdout=log, stderr=log)


def finish(proc, d):
    try:
        assert proc.wait(timeout=210) == 0, (d, proc.returncode)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
    return (d / "log").read_text(errors="replace")


def check(ok, msg, log):
    if not ok:
        details = [line[:220] for line in log.splitlines() if
                   re.match(r"^\[(profile|net|free|mp|saves|session)\]", line) and
                   not re.search(r"owner hero|applied hero|executed=", line)]
        raise AssertionError(msg + "\n" + "\n".join(details[-40:]))


def port():
    with socket.socket(type=socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def check_decisions(root, peers, expected):
    decisions = []
    for i in range(peers):
        log = (root / str(i) / "log").read_text(errors="replace")
        commits = re.findall(r"committed transfer (\d+) before tick (\d+)", log)
        check("reverting transfer" not in log and len(commits) == (1 if i == 2 else expected),
              f"unexpected commit history {commits}", log)
        check(len(set(commits)) == len(commits), "duplicate decision", log)
        decisions.append(commits)
    assert decisions[0] == decisions[1], decisions
    if peers == 3:
        assert decisions[2] == decisions[0][-1:], decisions


def pair(root, shared):
    host = "host-free" if shared else "host"
    udp = [port(), port()]
    while udp[0] == udp[1]:
        udp[1] = port()
    join = f"join:127.0.0.1:{udp[0]}"
    back = f"join:127.0.0.1:{udp[1]}"
    # The two game frame counters can differ by hundreds of frames. Leave
    # room for the guest's emergency exit before the original host closes.
    scripts = [f"2550:{host},3160:room-menu,4470:leave,4472:resume-solo,4860:{back},6090:leave",
               f"2750:{join},3040:room-menu,3940:escape-net,3942:resume-solo,4230:{host},6750:leave"]
    # Each simulated PC has a separate listen socket. Both processes continue
    # and exchange session roles. Seeds run once, at first entry only.
    procs = []
    try:
        for i in range(2):
            d = root / str(i)
            cfg = d / "conf/rac1-native"
            cfg.mkdir(parents=True)
            prefs = dict(zip(KEYS, bytes.fromhex(STYLE[i])))
            prefs.update(vibration=2*i, adaptive_triggers=i, voice_language=("en", "it")[i])
            (cfg / "advanced_options.txt").write_text("".join(f"{k} {v}\n" for k, v in prefs.items()))
            (cfg / "graphics_options.txt").write_text(f"grid_menus {i}\n")
            binding = "cross = key:" + ("x" if i else "space") + "\n"
            (d / "controls.txt").write_text(binding)
            opts = dict(SESSION_MEM=1, LANGUAGE=5*i, NET_TEST_PORT=udp[i], NET_NAME=f"peer{i}", MP_PAGE_SCRIPT=scripts[i],
                        NET_EXEC_TRACE=1, NET_PROFILE_TRACE=1, NET_RULES_EDIT=1, OWN_STEREO=i, OWN_SUBTITLES=1-i, OWN_CAMERA=("0,0,0", "1,1,2")[i],
                        OWN_VOLUME=("800,500", "300,900")[i], CONTROLS_FILE=d / "controls.txt")
            if i:
                opts.update(NET_PART_AT=780, NET_PROFILE_EDIT=1)
            procs.append((launch(d, 6860, **opts), d, binding))
            if not i:
                time.sleep(0.6)
        diagnostics = []
        events = []
        for i, (proc, d, binding) in enumerate(procs):
            log = finish(proc, d)
            check((d / "controls.txt").read_text() == binding, "bindings changed", log)
            for style, hero in [(STYLE[0], 1), (STYLE[1], 2), (EDIT, 2), (EDIT, 1), (STYLE[0], 2)]:
                check(f"applied hero={hero} style={style}" in log, f"missing hero {hero} style {style}", log)
            check(f"begin hero=1 style={STYLE[i]} rings={'00'*16} {DEVICE[i]} stereo={i} subtitles={1-i}" in log, "bad seed", log)
            restored = f"style={EDIT if i else STYLE[0]} rings={'09' if i else '00'}{'00'*15} {CHANGED if i else DEVICE[0]}"
            for hero in (1, 2):
                check(f"restored hero={hero} {restored} stereo={1-i} subtitles=1" in log, "lost profile after exit", log)
            check(" record=15 " in log and "executed=780 " in log, "missing tick or wrong record size", log)
            errors = [line[:180] for line in log.splitlines() if "enqueue failed" in line or "failed:" in line]
            check(not errors, f"network failure {errors[:3]}", log)
            mismatch = set(re.findall(r"out of sync at tick (\d+) with member \d+, the parts that differ: (.*)", log))
            check(len(mismatch) == 1 and next(iter(mismatch))[0] == "780" and "p1:13f350" in next(iter(mismatch))[1],
                  "unexpected divergence", log)
            diagnostics.append(mismatch)
            changes = re.findall(r"\[net\] (?:rules tick=\d+ mask=\d+|profile tick=\d+ hero=\d+ bytes=30)", log)
            check(len(changes) == 2 and sum("hero=2" in e for e in changes) == 1, f"wrong edit events {changes}", log)
            check(f"rules edit host={1-i} locked={i} changed={0 if i else 15}" in log, "incorrect world rule ownership", log)
            mask = int(re.search(r"mask=(\d+)", " ".join(changes))[1])
            # (online the quick select never stops the world: bit 3 stays the host's preference and is never sent)
            check(mask & 8 == 0, "the quick select's pause sent as a rule", log)
            check(f"rules={mask ^ 7} locked={i}" in log and f"rules={mask} locked={i}" in log, "rules not applied", log)
            events.append(changes)
            if not i:
                check("repair member=1 profile_bytes=0" in log, "unchanged profiles resent on repair", log)
            if i:
                check("the host's state taken again" in log and "emergency disconnect" in log, "missing repair or exit", log)
                if shared:
                    check("joining member 0" in log and "room 1 formed" in log, "missing room change", log)
            prefs = (d / "conf/rac1-native/advanced_options.txt").read_text()
            check(("voice_language it" if i else "voice_language en") in prefs, "lost voice preference", log)
            check(f"lock_speed {62 if i else 16}\n" in prefs, "lost preferences", log)
        assert events[0] == events[1]
        assert diagnostics[0] == diagnostics[1]
        check_decisions(root, 2, 3)
    finally:
        for p, _, _ in procs:
            if p.poll() is None:
                p.kill()
                p.wait()


def travel_or_three(root, travel):
    udp = port()
    procs = []
    styles = [*STYLE, "0201010020000000000000010001"]
    cameras = ["0,0,0", "1,1,2", "1,0,1"]
    if travel:
        styles.pop()
    try:
        for i, style in enumerate(styles):
            d = root / str(i)
            cfg = d / "conf/rac1-native"
            cfg.mkdir(parents=True)
            prefs = dict(zip(KEYS, bytes.fromhex(style)))
            (cfg / "advanced_options.txt").write_text("".join(f"{k} {v}\n" for k, v in prefs.items()))
            script = "2550:host" if not i else f"{2550+300*i}:join:127.0.0.1:{udp}"
            end = 5800 if travel else 4380
            opts = dict(SESSION_MEM=1, NET_TEST_PORT=udp, NET_NAME=f"peer{i}",
                        MP_PAGE_SCRIPT=f"{script},{end - i*80}:leave",
                        NET_PROFILE_TRACE=1, NET_EXEC_TRACE=1, OWN_CAMERA=cameras[i])
            if travel:
                opts.update(MULTIHERO_GOTO="2@350")
            elif i == 2:
                opts.update(NET_PROFILE_EDIT=1, MP_PAGE_SCRIPT=f"{script},3560:room-menu,4150:leave")
            procs.append((launch(d, end + 100, **opts), d))
            time.sleep(0.65)
        edits = set()
        for i, (p, d) in enumerate(procs):
            log = finish(p, d)
            check("out of sync" not in log and "failed:" not in log, "network divergence", log)
            # Peer three receives the already placed second hero in its snapshot.
            if i < 2:
                check("player 2 placed:" in log, "first drop-in failed", log)
            for n, style in enumerate(styles):
                check(f"applied hero={n+1} style={style}" in log, f"missing profile {n+1}", log)
            if travel:
                check("the level change to 2 asked" in log and " level=2 rules=" in log, "no planet change", log)
                after = log.split(" level=2 rules=", 1)[1]
                check("player 2 placed:" in log.split("the level change to 2 asked", 1)[1], "no new placement", log)
                check(f"owner hero={i+1} style={styles[i]}" in after, "lost profile on load", log)
            else:
                ticks = re.findall(r"profile tick=(\d+) hero=3 bytes=30", log)
                check("player 3 placed:" in log and len(ticks) == 1, "third edit missing", log)
                edits.update(ticks)
                check("applied hero=3 style=0201010021000000000000000001" in log, "third profile lost", log)
        check_decisions(root, len(procs), 1 if travel else 2)
        if not travel:
            assert len(edits) == 1, edits
    finally:
        for p, _ in procs:
            if p.poll() is None:
                p.kill()
                p.wait()


def gaspar(d):
    udp = port()
    processes = []
    try:
        for i, script in enumerate(("2550:host,4160:leave",
                                    f"2750:join:127.0.0.1:{udp},3250:pilot-helmet,3820:leave")):
            peer = d / str(i)
            p = launch(peer, 4300, NET_TEST_PORT=udp, GOTO="9@100", SESSION_MEM=1,
                       GIVE_FRAME=2200, GIVE_ITEMS=7, MULTIHERO_ITEMS_CHECK=1,
                       NET_EXEC_TRACE=1, MP_PAGE_SCRIPT=script)
            processes.append((p, peer))
            if not i:
                time.sleep(0.6)
        for p, peer in processes:
            log = finish(p, peer)
            check("player 2's menu: 0141410 = 00000007" in log, "no helmet action", log)
            check("out of sync" not in log and "failed:" not in log, "Gaspar mismatch", log)
    finally:
        for p, _ in processes:
            if p.poll() is None:
                p.kill()
                p.wait()


def stall(d):
    # No simulated tick or pad record advances during the 15 second hold.
    log = finish(launch(d, 2870, SESSION_MEM=1, NET_TEST_PORT=port(), NET_PROFILE_TRACE=1,
                        NET_TEST_STALL=30, MP_PAGE_SCRIPT="2550:host"), d)
    for expected in ("timeout in playing", "emergency disconnect", "restored hero=1", "phase 'off'"):
        check(expected in log, "stalled simulation did not release: " + expected, log)


def saves(d, kill=False):
    # The PS2 overwrite operation expects an existing file.
    for region in ("BESCES-50916RATCHET", "BASCUS-97199RATCHET"):
        c = d / "card" / region
        c.mkdir(parents=True)
        (c / "save2.bin").touch()
        (c / "save3.pc").write_bytes(b"untouched")
    before = {p: p.read_bytes() for p in d.rglob("*") if p.is_file()}
    recovery = d / "saves/multiplayer-recovery"
    target = recovery / "save2.r1s"
    if not kill:
        # Decline via a real Circle edge. Even a completed virtual write
        # must leave all local slots, including recovery, untouched.
        skipped = finish(launch(d, 3370, SESSION_MEM=1, NET_TEST_PORT=port(), SESSION_SAVE_AT="2780:2",
                                TEST_SESSION_SLOT="pad", SIM_EXTRA="2650+3:o", SAVE_FORMAT="card",
                                MP_PAGE_SCRIPT="2550:host,3300:leave"), d)
        check("own slot choice opened" in skipped and "local session destination -1" in skipped and
              "save done (error 0)" in skipped,
              "no-save selection failed", skipped)
        assert not recovery.exists()
        assert {p: p.read_bytes() for p in (d / "card").rglob("*") if p.is_file()} == before
    proc = launch(d, 3450, SESSION_MEM=1, NET_TEST_PORT=port(), SESSION_SAVE_AT="2780:2", TEST_SESSION_SLOT="pad",
                  SIM_EXTRA="2630+3:d;2650+3:d;2670+3:x;2690+3:d;2710+3:x",
                  SAVE_FORMAT="r1s" if kill else "card", MP_PAGE_SCRIPT="2550:host,3300:leave")
    if kill:
        try:
            until = time.monotonic() + 180
            while proc.poll() is None and not target.exists() and time.monotonic() < until:
                time.sleep(0.01)
            check(proc.poll() is None and target.exists(), "no recovery before kill", (d / "log").read_text(errors="replace"))
        finally:
            proc.kill()
            proc.wait()
        assert (d / "saves/save2.r1s").stat().st_size > 0
    else:
        log = finish(proc, d)
        check(target.is_file() and "save done (error 0)" in log, "no recovery", log)
    if not kill:
        assert any(p.stat().st_size for p in (d / "card").rglob("save2.bin"))
        assert any(p.stat().st_size for p in (d / "card").rglob("save2.pc"))
    for p, original in before.items():
        if kill or p.name != "save2.bin":
            assert p.read_bytes() == original
    original = {p: p.read_bytes() for p in d.rglob("*") if p.is_file() and p.suffix in (".bin", ".pc", ".r1s")}
    r = d / "relaunch"
    log = finish(launch(r, 3300, SESSION_MEM=1, SAVES_DIR=d / "saves", SESSION_RECOVERY=1, SESSION_LOAD_AT="2610:2"), r)
    check("loading multiplayer recovery slot 2" in log, "normal slot selected", log)
    for p, data in original.items():
        assert p.read_bytes() == data
    check("load test: loaded, the level left for level 1" in log, "recovery did not load", log)


def paired_save(root, shared, r1s=False, blocked=False):
    if r1s:
        # Seed the guest's actual slot via a normal offline operation.
        guest = root / "1"
        seed = finish(launch(guest, 3100, SESSION_MEM=1, SESSION_SAVE_AT="2620:2", SAVE_FORMAT="r1s"), guest)
        check("save done (error 0)" in seed, "guest seed failed", seed)
        private = (guest / "saves/save2.r1s").read_bytes()
    udp = port()
    procs = []
    try:
        for i in range(2):
            d = root / str(i)
            for region in ("BESCES-50916RATCHET", "BASCUS-97199RATCHET"):
                card = d / "card" / region
                card.mkdir(parents=True)
                if not r1s:
                    (card / "save2.bin").write_bytes(b"guest original" if i else b"")
                    (card / "save2.pc").write_bytes(b"private")
                    if blocked and i:
                        (card / "save3.bin").mkdir()  # a real host replacement failure
            before = {p: p.read_bytes() for p in (d / "card").rglob("*") if p.is_file()}
            cfg = d / "conf/rac1-native"
            cfg.mkdir(parents=True, exist_ok=True)
            (cfg / "graphics_options.txt").write_text("grid_menus 0\n")
            (cfg / "console.txt").write_text(f"language {5*i}\n")
            host = "host-free" if shared else "host"
            # Real pad edges in the private menu. Up to Options, Cross,
            # Down to Save Game, Cross. No direct call to the exporter.
            start = 3100 if i else 3250
            script = f"2750:join:127.0.0.1:{udp},3100:room-menu,4100:leave" if i else f"2550:{host},3250:room-menu,4400:leave"
            keys = ";".join(f"{start+76+30*n}+3:{k}" for n, k in enumerate("ux..dx...s") if k != ".")
            proc = launch(d, 4500 if not i else 4200, NET_TEST_PORT=udp, SIM_EXTRA=keys, SESSION_MEM=1, LANGUAGE=5*i, TEST_SESSION_SLOT=2+i, SESSION_SAVE_TICK="720:2",
                          SAVE_FORMAT="r1s" if r1s else "card",
                          NET_PROFILE_TRACE=1, MP_PAGE_SCRIPT=script)
            procs.append((proc, d, before))
            if not i:
                time.sleep(0.6)
        for i, (p, d, before) in enumerate(procs):
            log = finish(p, d)
            check("save done (error 0)" in log and "out of sync" not in log, "paired save failed", log)
            if not i:
                # The host opens at 3250, before tick 720 even with no stalls.
                opened = log.find("own pause menu opened")
                check(0 <= opened < log.index("save done (error 0)"), "private pause missed the write", log)
            if blocked and i:
                check("cannot update local slot 3" in log and "local notice Salvataggio locale" in log,
                      "guest not notified of failed export", log)
                check((d / "saves/multiplayer-recovery/save3.r1s").is_file(), "missing recovery", log)
                assert {p: p.read_bytes() for p in (d / "card").rglob("*") if p.is_file()} == before
                continue
            check("local notice" not in log, "spurious local error", log)
            check(f"pause Save Game slot {2+i} saved" in log, "online Save Game failed", log)
            check((d / f"saves/multiplayer-recovery/save{2+i}.r1s").is_file(), "missing recovery", log)
            after = {p: p.read_bytes() for p in (d / "card").rglob("*") if p.is_file()}
            normal = d / "saves/save2.r1s"
            if i:
                check("this machine's own 5 again" in log, "guest language was not restored", log)
                assert (d / "conf/rac1-native/console.txt").read_text() == "language 5\n"
                r = d / "verify-language"
                loaded = finish(launch(r, 3300, SESSION_MEM=1, LANGUAGE=5, SAVES_DIR=d / "saves",
                                       SESSION_RECOVERY=1, SESSION_LOAD_AT="2610:3"), r)
                check("level 1, language 5" in loaded, "recovery changed guest language", loaded)
                if r1s:
                    assert normal.read_bytes() == private
                    assert (d / "saves/save3.r1s").stat().st_size > 0
                    r = d / "verify-normal"
                    loaded = finish(launch(r, 3300, SESSION_MEM=1, LANGUAGE=5, SAVES_DIR=d / "saves",
                                           SAVE_FORMAT="r1s", SESSION_LOAD_AT="2610:3"), r)
                    check("level 1, language 5" in loaded, "normal save changed guest language", loaded)
                else:
                    for path, data in before.items():
                        assert after[path] == data
                    assert any(p.name == "save3.bin" and len(data) > 1024 for p, data in after.items())
            elif r1s:
                assert normal.stat().st_size > 0
            else:
                assert any(p.name == "save2.bin" and len(data) > 1024 for p, data in after.items())
            check(f"solo autosave destination {2+i}" in log, "session slot lost", log)
            check("keep its progress?" not in log, "second destination prompt", log)
    finally:
        for p, _, _ in procs:
            if p.poll() is None:
                p.kill()
                p.wait()


def resume(root):
    # No online export. A newly selected slot has no file to update.
    for fmt in ("card", "r1s"):
        for slot in (3, -1):
            d = root / f"{fmt}-{slot}"
            d.mkdir()
            for region in ("BESCES-50916RATCHET", "BASCUS-97199RATCHET"):
                c = d / "card" / region
                c.mkdir(parents=True)
                (c / "save1.bin").write_bytes(b"other campaign")
            log = finish(launch(d, 1040, BOOT=0, GOTO="", NET_TEST_PORT=port(), SESSION_MEM=1,
                                MP_PAGE_SCRIPT="175:host,520:leave", SESSION_AUTOSAVE_AT=690,
                                SIM_EXTRA="380+3:o" if slot < 0 else "", TEST_SESSION_SLOT="pad" if slot < 0 else slot,
                                SAVE_FORMAT=fmt), d)
            check(f"solo autosave destination {slot}" in log, "no solo destination", log)
            for path in (d / "card").glob("*/save1.bin"):
                assert path.read_bytes() == b"other campaign"
            targets = list((d / "card").glob("*/save3.bin")) + list((d / "saves").glob("save3.r1s"))
            if slot < 0:
                check("solo request port=-1 slot=-1 enabled=0 op=-1" in log and "Autosave is off" in log,
                      "Circle did not disarm autosave", log)
                assert not targets
            else:
                check("solo request port=0 slot=3 enabled=1 op=15" in log and "solo autosave done (error 0)" in log,
                      "solo autosave failed", log)
                assert len(targets) == 1 and targets[0].stat().st_size > 1024
                r = d / "verify"
                loaded = finish(launch(r, 3310, SESSION_MEM=1, MEMCARD_DIR=d / "card", SAVES_DIR=d / "saves",
                                       SAVE_FORMAT=fmt, SESSION_LOAD_AT="2610:3"), r)
                check("load test: loaded, the level left for level 0" in loaded, "new slot not loadable", loaded)


def cancel(root):
    udp = port()
    procs = []
    try:
        for i, script in enumerate(("2550:host", f"2750:join:127.0.0.1:{udp}")):
            d = root / str(i)
            options = dict(NET_TEST_ABORT=1) if i else {}
            procs.append((launch(d, 3700, NET_TEST_PORT=udp if not i else port(), NET_EXEC_TRACE=1,
                                 SESSION_MEM=1, MP_PAGE_SCRIPT=script, **options), d))
            if not i:
                time.sleep(0.6)
        ticks = []
        for proc, d in procs:
            log = finish(proc, d)
            match = re.search(r"reverting transfer before tick (\d+) \((.+)\)", log)
            check(match and "committed transfer" not in log, "partial transaction", log)
            ticks.append(int(match[1]))
            executed = [int(t) for t in re.findall(r"executed=(\d+)", log)]
            if len(ticks) == 1:
                check("withdrew member" in log and executed.count(ticks[-1]) == 1 and max(executed) > ticks[-1],
                      "host did not resume at the withdrawn tick", log)
            else:
                check(all(t < ticks[-1] for t in executed), "newcomer ran uncommitted tick", log)
            check("prior RAM and virtual card restored=1" in log and "cannot restore" not in log, "failed to restore", log)
        assert ticks[0] == ticks[1] and "injected abort after install" in log
    finally:
        for proc, _ in procs:
            if proc.poll() is None:
                proc.kill()
                proc.wait()


def activity(root, case):
    """Both peers run the same object scripts, with different local views."""
    udp = port()
    if case == "rilgar-late":
        # The third process enters after the on-foot guest declined.
        # Its initial hero is seeded from a player already on a board.
        procs = []
        try:
            for i, start in enumerate((2550, 2760, 3340)):
                d = root / str(i)
                script = "2550:host" if not i else f"{start}:join:127.0.0.1:{udp}"
                procs.append((launch(d, 4650, GOTO="5@100", MULTIHERO_RACE="1L", SESSION_MEM=1,
                                     NET_TEST_PORT=udp, NET_NAME=f"peer{i}", NET_EXEC_TRACE=1,
                                     MP_PAGE_SCRIPT=f"{script},{4530-i*100}:leave"), d))
                time.sleep(.65)
            for proc, d in procs:
                log = finish(proc, d)
                check("out of sync" not in log and "failed:" not in log and
                      "[race] late arrival=3 mode=0 board=0" in log,
                      "late join inherited the host's board or failed to install", log)
        finally:
            for proc, _ in procs:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait()
        return
    if case == "lift-held":
        # Kerwan (#202), one machine, three heroes: player 2's scene holds the others (no room); hero 1 on the lift rides it
        # through the scene and after it, once a frame (its height the lift's), hero 3 on the ground stays where it is
        log = finish(launch(root, 5300, GOTO="3@100", SESSION_MEM=1, MULTIHERO=3, MULTIHERO_P2="idle",
                            MULTIHERO_SCENE_AT="0@300:2", MULTIHERO_LIFT=1), root)
        rows = [tuple(map(float, r)) for r in re.findall(
            r"\[lift\] game frame (\d+) mode (\d+) lift (\S+) hero1 \S+ \S+ (\S+) hero2 \S+ \S+ \S+ hero3 \S+ \S+ (\S+)", log)]
        off = [r for r in rows if abs(r[3] - r[2]) > 0.3]
        check(rows and any(r[1] == 2 for r in rows) and any(r[1] == 0 and r[0] > min(x[0] for x in rows if x[1] == 2) for r in rows)
              and not off and len({r[4] for r in rows}) == 1, f"the held rider left the lift, or the other moved: {off[:3]}", log)
        return
    if case == "shared-slot":
        # Shared starts before meeting anyone on this planet.
        log = finish(launch(root, 3310, NET_TEST_PORT=udp, SESSION_MEM=1, TEST_SESSION_SLOT="pad",
                            SIM_EXTRA="2660+3:d;2690+3:x", MP_PAGE_SCRIPT="2550:host-free,3180:leave"), root)
        check("own slot choice opened" in log and "local session destination 1" in log and
              "solo autosave destination 1" in log, "missing pre-room destination", log)
        return
    procs = []
    end = {"scene": 6200, "kerwan": 6900, "movie": 7500, "giant-guest": 7800, "giant-host": 7800, "lift-host": 7000, "lift-guest": 7000}.get(case, 3970)
    pilot = 2 if case == "flight-guest" else 1
    visitor = 1 if case.endswith("-host") else 2
    if case in RESPAWNS:
        end = 4280
    if case in RACES:
        end = 6800
    pair = case.endswith("-pair")
    proposer = 1 if case in ("rilgar-solo", "kalebo-pair") else 2
    try:
        for i in range(2):
            d = root / str(i)
            script = "2550:host" if i == 0 else f"2760:join:127.0.0.1:{udp}"
            options = {}
            if case in RACES:
                if i == 0 and not pair:
                    script = "2550:host-free"
                options.update(GOTO="5@100" if case.startswith("rilgar-") else "16@100",
                               MULTIHERO_RACE=f"{proposer}{'+' if pair else '-'}")
            elif case in RESPAWNS:
                if i == 0 and visitor == 2:
                    script = "2550:host-free"
                options.update(GOTO="1@100", MULTIHERO_CHECKPOINT=visitor, MULTIHERO_COUNTDOWN=25,
                               MULTIHERO_KILL=f"{visitor}:400:die")
            elif case in CONTACTS:
                if i == 0 and visitor == 2:
                    script = "2550:host-free"
                options.update(GOTO="6@100" if case.startswith("g34-") else "10@100",
                               MULTIHERO_CONTACT=visitor, MULTIHERO_SCENE_AT="0@100:2" if visitor == 1 else "0@100")
            elif case in WEAPON:
                options.update(GIVE_FRAME=2190, GIVE_ITEMS="0xf", MULTIHERO_SAME_WEAPON=15)
            elif case in GIANT:
                if i == 0 and visitor == 2:
                    script = "2550:host-free"
                # the replay presses Triangle for the visitor on the pad, later for the other (refused: one Giant Clank)
                options.update(GOTO="15@100", MULTIHERO_CONTACT=visitor)
            elif case.startswith("flight-"):
                options.update(GOTO="11@100", MULTIHERO_POKITARU=pilot, GIVE_FRAME=2190, GIVE_ITEMS="7")
            elif case == "movie":
                options.update(MULTIHERO_MOVIE_DECODE=1, MULTIHERO_MOVIE_AT="1@100:2")
            elif case in ("scene", "kerwan"):
                options.update(MULTIHERO_SCENE_AT="0@100:2", GOTO="3@100" if case == "kerwan" else "1@100")
            elif case in LIFT:
                # Kerwan (#202): a hero on the lift by the ship, player 2's scene while it rides; the other off it
                options.update(MULTIHERO_SCENE_AT="0@300:2", GOTO="3@100", MULTIHERO_LIFT=1 if case == "lift-host" else 2)
            else:
                options.update(FREE_BOARD_AT="2@550", UNLOCK_PLANETS="1,2")
            procs.append((launch(d, end + 80, SESSION_MEM=1, NET_TEST_PORT=udp, NET_NAME=f"peer{i}",
                                 NET_EXEC_TRACE=1, MP_PAGE_SCRIPT=f"{script},{end-i*110}:leave", **options), d))
            time.sleep(.65)
        for i, (proc, d) in enumerate(procs):
            log = finish(proc, d)
            check("out of sync" not in log and "failed:" not in log and "player 2 placed:" in log,
                  "activity diverged or player missing", log)
            if case in RACES:
                riders = {1, 2} if pair else {proposer}
                live = re.findall(r"tick=170 player=(\d) mode=22 frames=([1-9]\d*) board=([0-9a-f]+)", log)
                check(f"[race] player={3-proposer} accepted={int(pair)}" in log and
                      {int(n) for n, _, _ in live} == riders and len({m for _, _, m in live}) == len(riders) and
                      sorted(int(n) for n in re.findall(r"\[race\] finished=(\d)", log)) == sorted(riders) and
                      log.count("[race] returned player=") == 1 and
                      f"[race] finished={proposer} place=1 prize={proposer}" in log and
                      f"scene actor={proposer} audience=everyone" in log and
                      log.count("the scene in the room ended") == 1 and
                      re.search(r"ended after ([1-9]\d*) frames: \1 other hero frames run; \1 world ticks", log) and
                      re.findall(r"tick=280 player=(\d) mode=0 frames=\d+ board=0 hp=[1-9]", log) == ["1", "2"],
                      "wrong race participation, shared board, duplicate result or stalled return", log)
                if pair:
                    check(f"[race] finished={3-proposer} place=2 prize={proposer}" in log,
                          "the second finish changed the prize owner or rank", log)
                else:
                    check(f"tick=170 player={3-proposer} mode=0 frames=0 board=0 hp=4" in log,
                          "the bystander was drawn into the race", log)
            elif case in RESPAWNS:
                marks = dict(re.findall(r"\[respawn\] record=(\d) at=([\d.,-]+)", log))
                restored = re.findall(rf"\[respawn\] player={visitor} source=(\S+) at=([\d.,-]+) health=[1-9] state=0", log)
                check(len(marks) == 2 and marks["1"] != marks["2"] and
                      restored[:2] == [("checkpoint", marks[str(visitor)]), ("partner", marks[str(3-visitor)])] and
                      len(restored) == 3 and f"player {visitor} made die" in log and
                      log.count(f"[respawn] settled={visitor} alive=1 grounded=1 input=1") == 3,
                      "wrong personal checkpoint or unsafe airborne fallback", log)
            elif case in CONTACTS:
                actor = 3 - visitor
                check(f"scene actor={actor} audience=everyone" in log and "applied=0" not in log,
                      "wrong scene actor or missing contact effect", log)
                if case.startswith("g34-"):
                    response = rf"response player=(\d) class=1035 form=1 scene=(\d) original={actor} applied=1"
                    check(re.findall(response, log) == [(str(visitor), "0"), (str(visitor), "1")] and
                          re.search(rf"hero={visitor} form=1 moby=\w+ health=3", log),
                          "the farther Clank missed a wall contact", log)
                else:
                    # On the first normal tick after the script the actor
                    # can still be standing on the source pad.
                    start, _, scene = log.partition("[boundary] scene=1 level=10")
                    transfer = r"response player=(\d) class=1301 form=1 scene={} original=(\d) applied=1 ease=[1-9]\d*"
                    first = list(re.finditer(transfer.format(0), start))
                    check([m.groups() for m in first] == [("1", str(actor)), ("2", str(actor))] and
                          "[net] executed=" not in start[first[0].end():first[1].start()] and
                          re.findall(transfer.format(1), scene) == [(str(visitor), str(actor))],
                          "expected both at first, then just the hero outside the script", log)
            elif case in WEAPON:
                late = [(h, a) for t, h, a in re.findall(r"\[weapon\] since=(\d+) hero=(\d) hand=(\d+)", log) if int(t) >= 600]
                check(late and all(a == ("15" if h == "1" else "8") for h, a in late),
                      "one weapon held by two heroes, or the lower number lost it", log)
            elif case in GIANT:
                forms = re.findall(r"\[giant\] since=(\d+) hero=(\d) form=(\d)", log)
                check("[fatal]" not in log and re.search(r"\[boundary\] scene=0 level=15 pad=[1-9a-f]", log) and
                      any(h == str(visitor) and f == "2" for _, h, f in forms) and
                      not any(h == str(3 - visitor) and f == "2" for _, h, f in forms),
                      "the visitor did not become Giant Clank alone", log)
                # then the visitor leaves Giant Clank (the crash Anya met: a light set past the scratchpad)
                check(forms and forms[-1][1:] in [(str(visitor), "0"), (str(3 - visitor), "0")] and
                      [f for _, h, f in forms if h == str(visitor)][-1] == "0",
                      "the visitor did not leave Giant Clank", log)
            elif case.startswith("flight-"):
                check(f"[actor] player={pilot} class=1242 started" in log and
                      f"[actor] ship view={i+1} pilot={pilot} hud={int(pilot == i+1)}" in log,
                      "wrong cockpit owner", log)
                visible = "0,1" if pilot == 2 else "1,0"
                check(f"[actor] player={3-pilot} class=318 arrived" in log and
                      f"[actor] player={3-pilot} class=318 released state=1" in log and
                      re.search(rf"replay frame=600 .* hidden={visible}", log),
                      "teleport did not restore the passenger's visibility", log)
            elif case in ("scene", "kerwan"):
                check("scene actor=2 audience=everyone" in log and "player 1 stays where it is" in log,
                      "wrong audience or actor", log)
                # Exactly one other hero and one world update on each of the scene's ticks.
                check(re.search(r"ended after ([1-9]\d+) frames: \1 other hero frames run; \1 world ticks;", log),
                      "the world or second hero stopped or ran twice during the scene", log)
            elif case in LIFT:
                rider = 1 if case == "lift-host" else 2
                rows = [tuple(map(float, r)) for r in re.findall(
                    r"\[lift\] game frame (\d+) mode (\d+) lift (\S+) hero1 \S+ \S+ (\S+) hero2 \S+ \S+ (\S+)", log)]
                # the rider on the lift every row (its height the lift's), during the scene and after it
                off = [r for r in rows if abs((r[3] if rider == 1 else r[4]) - r[2]) > 0.3]
                check(rows and any(r[1] == 2 for r in rows) and not off, f"the rider left the lift: {off[:3]}", log)
            elif case == "movie":
                check("movie 1 is player 2's" in log and "shown whole here" in log and
                      re.search(r"shown in the room\) ended after (\d+) of \1 frames: its length \([1-9]\d+ pictures", log),
                      "movie did not decode to completion in the world", log)
            else:
                check(("own ship map opened" in log) == bool(i) and "executed=1000 " in log,
                      "ship map escaped its owner's view or stalled the world", log)
    finally:
        for proc, _ in procs:
            if proc.poll() is None:
                proc.kill()
                proc.wait()


ARRIVAL = re.compile(r"\[arrival\] game frame \d+: player (\d) source=(.+?) at=(\S+) health=(\d+)/(\d+) partner=(\S+) health=(\d+)")
NOVALIS_VENDOR = "11@2500,2,0,0.5,3.14159"


def nonstop(root, case):
    """Over the network the world never stops, and a newcomer has its own place and full health."""
    udp = port()
    coop = case in ("arrival-coop", "vendor-coop")
    host = "host" if coop else "host-free"
    join = f"join:127.0.0.1:{udp}"
    end = 4300
    options = [{}, {}]
    if case == "arrival":
        # The visitor plays on another planet, then flies to the one where the host, hurt, stands in its pause menu.
        end = 7600
        scripts = [f"2550:{host},2900:hurt,3000:room-menu", f"2760:{join},3300:trip:1"]
        options[1].update(GOTO="2@100", UNLOCK_PLANETS="1,2")
        options[0].update(UNLOCK_PLANETS="1,2", HERO_AT=NOVALIS_VENDOR)
    elif case == "arrival-coop":
        scripts = [f"2550:{host},2580:hurt,2600:room-menu", f"2900:{join}"]
        options[0].update(HERO_AT=NOVALIS_VENDOR)
    elif case.startswith("vendor"):
        # Real Triangle at a real Vendor, with the guest coming in while the page is open.
        scripts = [f"2550:{host}", f"3000:{join}"]
        options[0].update(HERO_AT=NOVALIS_VENDOR, SIM_INPUT="shipskip", SHOTS="2800,3200,3360,3500")
        if case == "vendor-pda":
            scripts[0] = f"2550:{host},2700:pda"
            options[0].update(SIM_EXTRA="3700+4:t")
        else:
            # The next entry, bought (Cross, then Cross in its box), and Triangle to leave.
            options[0].update(SIM_EXTRA="2700+4:t;3300+4:x;3400+4:x;3700+4:t")
            if case == "vendor-buy":
                options[0].update(BOLTS=5000, GIVE_FRAME=2600)
    elif case == "pause-alone":
        # Real Start alone in Shared, then the guest.
        scripts = [f"2550:{host}", f"3000:{join}"]
        options[0].update(SIM_EXTRA="2700+4:st")
    elif case == "pause-before":
        # The original's menu is up when the session opens.
        scripts = [f"2550:{host}", f"3000:{join}"]
        options[0].update(SIM_EXTRA="2500+4:st")
    else:
        scripts = [f"2550:{host}", f"2760:{join}"]
        options[1].update(NET_TEST_ROOM_ALONE=1)
    procs = []
    try:
        for i in range(2):
            d = root / str(i)
            binary = args.old.resolve(strict=True) if args.old and (i == 0) == (args.old_side == "host") else game
            procs.append((launch(d, end + 80, binary, SESSION_MEM=1, NET_TEST_PORT=udp, NET_NAME=f"peer{i}", NET_EXEC_TRACE=1,
                                 MP_PAGE_SCRIPT=f"{scripts[i]},{end-i*110}:leave",
                                 **{**dict(SIM_INPUT="shipskip"), **options[i]}), d))
            time.sleep(.65)
        logs = [finish(proc, d) for proc, d in procs]
    finally:
        for proc, _ in procs:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
    for shot in root.glob("*/shot_*.ppm") if args.shots else ():
        args.shots.mkdir(parents=True, exist_ok=True)
        shutil.copy(shot, args.shots / f"{case}-{shot.parent.name}-{shot.name}")
    for log in logs:
        check("out of sync" not in log and "failed:" not in log and "player 2 placed:" in log, "diverged or player missing", log)
        if args.old:  # (the released arrival, and both machines in step)
            check("[arrival]" not in log, "the new arrival with an earlier release in the session", log)
            continue
        found = ARRIVAL.findall(log)
        check(len(found) == 1, f"one arrival expected: {found}", log)
        who, source, at, health, most, partner, other = found[0]
        distance = sum((float(a) - float(b)) ** 2 for a, b in zip(at.split(","), partner.split(","))) ** .5
        print(f"  player {who} source={source} at={at} health={health}/{most} partner={partner} health={other} distance={distance:.1f}")
        check(who == "2" and health == most, "the newcomer is not at full health", log)
        check(source in (("own", "beside its own") if case in ("arrival", "room-merge") else ("start", "beside the start")), "wrong place", log)
        check(distance > 1, "two heroes in one place", log)
        if case.startswith("arrival"):
            check(other == "1" and distance > 3, "the newcomer took the other hero's place or health", log)
    if args.old and args.old_side == "host":
        return
    assert args.old or len({tuple(ARRIVAL.findall(log)[0]) for log in logs}) == 1
    if case.startswith("vendor"):
        opening = "own PDA opened" if case == "vendor-pda" else "own Vendor opened"
        check(logs[0].count(opening) == 1 and opening not in logs[1],
              "the Vendor did not open for its player alone", logs[0])
        opened, placed = logs[0].index(opening), logs[0].index("player 2 placed:")
        check(opened < placed < logs[0].index("'s Vendor closed"), "nobody could come in with the Vendor open", logs[0])
        if case == "vendor-buy":
            # Bought in the buyer's own screens, had by the session once, paid from the shared bolts on both machines.
            for log in logs:
                got = re.findall(r"player 1's Vendor purchase: item (\d+), weapon x\d+: (.*)", log)
                check(len(got) == 1 and got[0][1] == "the weapon", f"purchases {got}", log)
                left = [int(b) for b in re.findall(r"\[free\] game frame \d+: shared bolts (\d+)", log)]
                print(f"  item {got[0][0]}, bolts {max(left)} then {left[-1]}")
                check(left[-1] == 2500, "the shared bolts did not pay the weapon", log)
    elif case.startswith("pause") or case == "arrival":
        check(logs[0].index("own pause menu opened") < logs[0].index("player 2 placed:"), "nobody could come in with the menu open", logs[0])
    elif case == "room-merge":
        check("another room on this planet" in "".join(logs), "two rooms stayed apart", logs[1])


def bodies(root):
    """One walks into the other and stops; one put on the other drifts apart; both machines alike (Co-op)."""
    udp = port()
    procs = []
    try:
        for i, script in enumerate(("2550:host,4300:leave", f"2760:join:127.0.0.1:{udp},4190:leave")):
            d = root / str(i)
            procs.append((launch(d, 4380, SESSION_MEM=1, NET_TEST_PORT=udp, NET_NAME=f"peer{i}", MULTIHERO_BODIES=1,
                                 SIM_INPUT="shipskip", MP_PAGE_SCRIPT=script,
                                 **({} if i else dict(HERO_AT=NOVALIS_VENDOR, SIM_EXTRA="2600-4200:ly=-1"))), d))
            time.sleep(.65)
        logs = [finish(proc, d) for proc, d in procs]
    finally:
        for proc, _ in procs:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
    rows = []
    for log in logs:
        check("out of sync" not in log and "failed:" not in log and "player 2 placed:" in log, "diverged", log)
        rows.append(re.findall(r"\[bodies\] since=(\d+) distance=(\S+) (.*)", log))
    assert rows[0] and rows[0] == rows[1], (rows[0][:2], rows[1][:2])
    for since, distance, rest in rows[0]:
        print(f"  {since} {distance} {rest}")
    height = lambda rest: abs(float(rest.split()[0].split(",")[2]) - float(rest.split()[1].split(",")[2]))
    near = [float(d) for s, d, r in rows[0] if 0 < int(s) < 150 and height(r) < 1]
    apart = [float(d) for s, d, r in rows[0] if int(s) > 210 and height(r) < 1]
    assert .6 < min(near) < 1 and min(apart) > .6, (min(near), min(apart))  # (met, and never inside each other)


def planet_order(root):
    """Join a different campaign away from the host, then trade unlocks."""
    udp = port()
    procs = []
    try:
        for i in range(2):
            d = root / str(i)
            script = "2550:host-free" if not i else f"2760:join:127.0.0.1:{udp}"
            procs.append((launch(d, 4580, SESSION_MEM=1, NET_TEST_PORT=udp, NET_NAME=f"peer{i}",
                                 UNLOCK_PLANETS="2,5,6" if i else "1,3", GOTO=f"{i+1}@100",
                                 RAMHASH=os.devnull, RAMDUMP=f"3850,{d}/dump",
                                 PROGRESS_POKE="3050:1:8:1" if i else "3450:1:7:1",  # (the host may run 300 frames ahead: after the guest is in)
                                 WORLD_POKE=f"{3010 if i else 3400}:3004:{i+1}:12:255",
                                 MP_PAGE_SCRIPT=f"{script},{4490-i*110}:leave"), d))
            time.sleep(.65)
        for i, (proc, d) in enumerate(procs):
            log = finish(proc, d)
            check("out of sync" not in log and "failed:" not in log and
                  f"applied kind 1 id {8-i} value 1" in log, "unlock did not cross planets", log)
            check(f"world fact row 3004 level {2-i} word 3 value 00000000000000ff applied" in log,
                  "missing collection event from the other planet", log)
            for key, value in re.findall(r"recorded kind 10 id (\d+) value (\d+)", log):
                assert int(key) & 0xfffff == 0x3000 and int(value) in (1, 2), (key, value)
            with (d / "dump").open("rb") as ram:
                ram.seek(0x13d510)
                order = struct.unpack("<20I", ram.read(80))
                ram.seek(0x13dd40)
                flags = {n for n, flag in enumerate(ram.read(20)) if flag}
                ram.seek(0x15ed84)
                assert struct.unpack("<I", ram.read(4))[0] == i + 1
            expected = {1, 3, 7, 8} | ({2} if i else set())
            assert flags == expected, (i, flags)
            assert set(order[:len(flags)]) == flags and not any(order[len(flags):]), (i, flags, order)
    finally:
        for proc, _ in procs:
            if proc.poll() is None:
                proc.kill()
                proc.wait()


def flight(root, case):
    """Request boarding, then drive the stock map and vote with simulated pads."""
    udp = port()
    procs = []
    shared = case != "guest-consent"
    back = case == "shared-map-back"
    traveller = 1 if case in ("shared-flight-host", "shared-map-back") else 2
    end = 4900 if back else 6650
    decisions = []
    try:
        for i in range(2):
            d = root / str(i)
            script = "2550:host-free" if shared else "2550:host"
            if i:
                script = f"2760:join:127.0.0.1:{udp}"
            presses = ""
            if traveller == i + 1:
                if back:
                    presses = "3900+3:d;3960+3:x;4050+3:st"
                    script += ",4350:room-menu"
                else:
                    presses = "3900+3:d;3960+3:x;4050+3:x"
            elif not shared:
                presses = "4530+4:se+x"
            procs.append((launch(d, end + 80, SESSION_MEM=1, NET_TEST_PORT=udp, NET_NAME=f"peer{i}",
                                 NET_PROFILE_TRACE=1, NET_EXEC_TRACE=1, UNLOCK_PLANETS="1,2",
                                 FREE_BOARD_AT=f"{traveller}@650", SIM_EXTRA=presses,
                                 MP_PAGE_SCRIPT=f"{script},{end-i*110}:leave"), d))
            time.sleep(.65)
        for i, (proc, d) in enumerate(procs):
            log = finish(proc, d)
            mine = traveller == i + 1
            # (the guest the host left is player 1 of a room of its own then, and RAC1_FREE_BOARD_AT is every room's: it boards there)
            check("out of sync" not in log and "failed:" not in log and "player 2 placed:" in log and
                  (("own ship map opened" in log) == mine or (case == "shared-flight-host" and not mine)) and "executed=1000 " in log,
                  "ship selection disrupted the room", log)
            events = re.findall(r"^\[trip\].*", log, re.M)
            if back:
                check(not events and "executed=1500 " in log and
                      (not mine or "own pause menu opened" in log) and "world: level 2 entered" not in log,
                      "closing the ship map caused a departure or left it open", log)
            elif shared:
                check(len(events) == int(mine) and (not mine or f"hero={traveller} from=1 to=2" in events[0]) and
                      ("world: level 2 entered" in log) == mine,
                      "wrong independent departure", log)
                # Item 3001 of Novalis must advance from reached (1) to
                # completed (2), even on a machine that already knows 1.
                verb = "recorded" if mine else "applied"
                check(f"{verb} kind 10 id 1060864 value 2" in log and "kind 10 id 1060864 value 3" not in log,
                      "bad Novalis completion state", log)
            else:
                check(len(events) == 3 and "player=2 proposed=2 electorate=3" in events[0] and
                      "player=1 vote=1" in events[1] and "unanimous" in events[2] and
                      " level=2 rules=" in log and "player 2 placed:" in log.split(events[2], 1)[1],
                      "guest proposal did not carry both players", log)
                decisions.append(events)
        if not shared:
            assert decisions[0] == decisions[1]
    finally:
        for proc, _ in procs:
            if proc.poll() is None:
                proc.kill()
                proc.wait()


def consent(root):
    udp = port()
    procs = []
    try:
        # Board as the guest and choose the next planet on the real map.
        # The host vetoes, then proposes again. Use pad chords for both
        # answers so a binding swallowed by the private menu fails here.
        for i, script in enumerate(("2550:host,4500:trip:2,6600:leave",
                                    f"2760:join:127.0.0.1:{udp},6420:leave")):
            d = root / str(i)
            presses = "3390+3:d;3450+3:x;3540+3:x;4880+4:se+x" if i else "4120+4:se+o"
            procs.append((launch(d, 6700, SESSION_MEM=1, NET_TEST_PORT=udp, NET_NAME=f"peer{i}",
                                 NET_PROFILE_TRACE=1, UNLOCK_PLANETS="1,2", FREE_BOARD_AT="2@650",
                                 SIM_EXTRA=presses, MP_PAGE_SCRIPT=script), d))
            time.sleep(0.65)
        decisions = []
        for proc, d in procs:
            log = finish(proc, d)
            check("out of sync" not in log and "failed:" not in log, "trip divergence", log)
            events = re.findall(r"^\[trip\].*", log, re.M)
            check(len(events) == 6 and "player=2 proposed=2 electorate=3" in events[0] and
                  "cancelled" in events[2] and "player=1 proposed=2 electorate=3" in events[3] and
                  "unanimous" in events[5] and " level=2 rules=" in log, f"trip events {events}", log)
            decisions.append(events)
        assert decisions[0] == decisions[1]
    finally:
        for proc, _ in procs:
            if proc.poll() is None:
                proc.kill()
                proc.wait()


def offline(d):
    assert args.baseline, "--baseline required"
    for name, binary in (("dev", args.baseline.resolve(strict=True)), ("new", game)):
        out = d / name
        finish(launch(out, 2830, binary, RAMHASH=out / "hash", RAMDUMP=f"2780,{out}/dump"), out)
    for name in ("hash", "dump"):
        assert (d / "dev" / name).stat().st_size == 8196 * (2830 * 8 if name == "hash" else 4096)
        assert filecmp.cmp(d / "dev" / name, d / "new" / name, shallow=False), name


# (NET_TEST_KEEP=1: the machines' folders and logs are left in TMPDIR)
with tempfile.TemporaryDirectory(prefix="rac1-profiles-", delete="NET_TEST_KEEP" not in os.environ) as tmp:
    cases = CASES + (["offline"] if args.baseline else [])
    for case in [args.case] if args.case else cases:
        root = Path(tmp) / case
        root.mkdir()
        if case in ("coop", "shared"):
            pair(root, case == "shared")
        elif case in ACTIVITIES:
            activity(root, case)
        elif case in NONSTOP:
            nonstop(root, case)
        elif case == "bodies":
            bodies(root)
        elif case == "planet-order":
            planet_order(root)
        elif case in TRAVEL:
            flight(root, case)
        elif case == "consent":
            consent(root)
        elif case in ("planet", "three"):
            travel_or_three(root, case == "planet")
        elif case in ("coop-save", "shared-save", "shared-r1s"):
            paired_save(root, case != "coop-save", case == "shared-r1s")
        elif case == "resume":
            resume(root)
        elif case == "write-failure":
            paired_save(root, False, blocked=True)
        elif case == "cancel":
            cancel(root)
        elif case == "offline":
            offline(root)
        elif case in ("saves", "kill"):
            saves(root, case == "kill")
        elif case == "stall":
            stall(root)
        elif case == "gaspar":
            gaspar(root)
        print(f"{case} passed", flush=True)
