"""Run with python3 tests/net/online_profiles.py BUILD/rac1-native ASSETS [--baseline DEV_BINARY].

Uses two actual game processes, a private LAN port, temporary cards and settings.
Requires a build with dev tools and the network lobby. GPU selection is inherited.
"""
import argparse
import filecmp
import os
from pathlib import Path
import re
import socket
import subprocess
import tempfile
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("game", type=Path)
parser.add_argument("assets", type=Path)
parser.add_argument("--baseline", type=Path)
parser.add_argument("--case", choices=["coop", "shared", "saves", "offline", "gaspar", "stall", "kill"])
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
        NET_PUNCH=0, MEMCARD_DIR=d / "card", SAVES_DIR=d / "saves").items()})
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


def pair(root, shared):
    host = "host-free" if shared else "host"
    udp = [port(), port()]
    while udp[0] == udp[1]:
        udp[1] = port()
    join = f"join:127.0.0.1:{udp[0]}"
    back = f"join:127.0.0.1:{udp[1]}"
    scripts = [f"2550:{host},4030:leave,4032:resume-solo,4780:{back},5520:leave",
               f"2750:{join},3040:room-menu,3940:escape-net,3942:resume-solo,4230:{host},5700:leave"]
    # Each simulated PC has a separate listen socket. Both processes continue
    # and exchange session roles. Seeds run once, at first entry only.
    procs = []
    try:
        for i in range(2):
            d = root / str(i)
            cfg = d / "conf/rac1-native"
            cfg.mkdir(parents=True)
            prefs = dict(zip(KEYS, bytes.fromhex(STYLE[i])))
            prefs.update(vibration=2*i, adaptive_triggers=i)
            (cfg / "advanced_options.txt").write_text("".join(f"{k} {v}\n" for k, v in prefs.items()))
            (cfg / "graphics_options.txt").write_text(f"grid_menus {i}\n")
            binding = "cross = key:" + ("x" if i else "space") + "\n"
            (d / "controls.txt").write_text(binding)
            opts = dict(SESSION_MEM=1, NET_TEST_PORT=udp[i], NET_NAME=f"peer{i}", MP_PAGE_SCRIPT=scripts[i],
                        NET_EXEC_TRACE=1, NET_PROFILE_TRACE=1, OWN_CAMERA=("0,0,0", "1,1,2")[i],
                        OWN_VOLUME=("800,500", "300,900")[i], CONTROLS_FILE=d / "controls.txt")
            if i:
                opts.update(NET_PART_AT=780, NET_PROFILE_EDIT=1)
            procs.append((launch(d, 5840, **opts), d, binding))
            if not i:
                time.sleep(0.6)
        diagnostics = []
        for i, (proc, d, binding) in enumerate(procs):
            log = finish(proc, d)
            check((d / "controls.txt").read_text() == binding, "bindings changed", log)
            for style, hero in [(STYLE[0], 1), (STYLE[1], 2), (EDIT, 2), (EDIT, 1), (STYLE[0], 2)]:
                check(f"applied hero={hero} style={style}" in log, f"missing hero {hero} style {style}", log)
            check(f"begin hero=1 style={STYLE[i]} rings={'00'*16} {DEVICE[i]}" in log, "bad seed", log)
            restored = f"style={EDIT if i else STYLE[0]} rings={'09' if i else '00'}{'00'*15} {CHANGED if i else DEVICE[0]}"
            for hero in (1, 2):
                check(f"restored hero={hero} {restored}" in log, "lost profile after exit", log)
            check("executed=780 " in log and "enqueue failed" not in log and "failed:" not in log, "network failure", log)
            mismatch = set(re.findall(r"out of sync at tick (\d+) with member \d+, the parts that differ: (.*)", log))
            check(len(mismatch) == 1 and next(iter(mismatch))[0] == "780" and "p1:13f350" in next(iter(mismatch))[1],
                  "unexpected divergence", log)
            diagnostics.append(mismatch)
            if i:
                check("the host's state taken again" in log and "emergency disconnect" in log, "missing repair or exit", log)
                if shared:
                    check("joining member 0" in log and "room 1 formed" in log, "missing room change", log)
            prefs = (d / "conf/rac1-native/advanced_options.txt").read_text()
            check(f"lock_speed {62 if i else 16}\n" in prefs, "lost preferences", log)
        assert diagnostics[0] == diagnostics[1]
    finally:
        for p, _, _ in procs:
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
    proc = launch(d, 3450, SESSION_MEM=1, NET_TEST_PORT=port(), SESSION_SAVE_AT="2780:2",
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
        assert not (d / "saves/save2.r1s").exists()
    else:
        log = finish(proc, d)
        check(target.is_file() and "save done (error 0)" in log, "no recovery", log)
    assert before == {p: p.read_bytes() for p in (d / "card").rglob("*") if p.is_file()}
    r = d / "relaunch"
    log = finish(launch(r, 3300, SESSION_MEM=1, SAVE_FORMAT="r1s", SAVES_DIR=recovery, SESSION_LOAD_AT="2610:2"), r)
    check("load test: loaded, the level left for level 1" in log, "recovery did not load", log)


def offline(d):
    assert args.baseline, "--baseline required"
    for name, binary in (("dev", args.baseline.resolve(strict=True)), ("new", game)):
        out = d / name
        finish(launch(out, 2830, binary, RAMHASH=out / "hash", RAMDUMP=f"2780,{out}/dump"), out)
    for name in ("hash", "dump"):
        assert (d / "dev" / name).stat().st_size == 8196 * (2830 * 8 if name == "hash" else 4096)
        assert filecmp.cmp(d / "dev" / name, d / "new" / name, shallow=False), name


with tempfile.TemporaryDirectory(prefix="rac1-profiles-") as tmp:
    cases = ["coop", "shared", "saves", "kill", "stall", "gaspar"] + (["offline"] if args.baseline else [])
    for case in [args.case] if args.case else cases:
        root = Path(tmp) / case
        root.mkdir()
        if case in ("coop", "shared"):
            pair(root, case == "shared")
        elif case == "offline":
            offline(root)
        elif case in ("saves", "kill"):
            saves(root, case == "kill")
        elif case == "stall":
            stall(root)
        elif case == "gaspar":
            gaspar(root)
        print(f"{case} passed", flush=True)
