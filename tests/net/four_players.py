"""Four real LAN processes, long and mixed: drop-ins, a scene, player 2's Vendor (left with Triangle, Start right after),
a planet change, player 4 leaving (at a frame, or in the planet change's loading screen) and joining again on the new
planet. Every machine must end without an out of sync, a failure or a fatal error (#202 follow-ups, 23/12).

usage: four_players.py <game> <assets> <out dir> [--mode coop|shared] [--leave <frame>|in-load]
"""
import argparse
import os
from pathlib import Path
import re
import socket
import subprocess
import sys
import time

parser = argparse.ArgumentParser()
parser.add_argument("game", type=Path)
parser.add_argument("assets", type=Path)
parser.add_argument("root", type=Path)
parser.add_argument("--mode", choices=["coop", "shared", "both"], default="both")
parser.add_argument("--leave", default="6000", help="player 4's leave: a game frame, or in-load (the planet change's loading screen)")
parser.add_argument("--join4", default="3450", help="player 4's first join frame")
args = parser.parse_args()

END = 9000


def run(mode):
    root = args.root / mode
    root.mkdir(parents=True, exist_ok=True)
    with socket.socket(type=socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        udp = s.getsockname()[1]
    host = "host-free" if mode == "shared" else "host"
    leave = "4000:leave-in-load" if args.leave == "in-load" else f"{args.leave}:leave"
    scripts = [f"2550:{host},{END-200}:leave",
               f"2850:join:127.0.0.1:{udp},{END-280}:leave",
               f"3150:join:127.0.0.1:{udp},{END-360}:leave",
               f"{args.join4}:join:127.0.0.1:{udp},{leave},6700:join:127.0.0.1:{udp},{END-440}:leave"]
    procs = []
    for i, sc in enumerate(scripts):
        d = root / str(i)
        d.mkdir(exist_ok=True)
        env = {k: v for k, v in os.environ.items() if not k.startswith("RAC1_")}
        env.update(HOME=str(d), XDG_CONFIG_HOME=str(d / "conf"), XDG_DATA_HOME=str(d / "data"))
        opts = dict(HEADLESS=1, NO_AUDIO=1, NO_MOVIES=1, WINDOW="640x360", ASSETS=args.assets, FRAMES=END + 100, ADVANCED=1,
                    GOTO="1@100", SIM_INPUT="shipskip", NET_SERVER="", NET_PUNCH=0, TEST_SESSION_SLOT=-1,
                    MEMCARD_DIR=d / "card", SAVES_DIR=d / "saves", SESSION_MEM=1, NET_TEST_PORT=udp, NET_NAME=f"peer{i}",
                    MP_PAGE_SCRIPT=sc, MULTIHERO_SCENE_AT="1@500", MULTIHERO_VENDOR_AT="1100", MULTIHERO_GOTO="2@1900")
        if i == 1:  # (player 2 leaves its Vendor: Triangle a few times after it opened)
            opts.update(SIM_EXTRA=";".join(f"{f}+3:t" for f in range(4700, 5900, 150)))
        env.update({f"RAC1_{k}": str(v) for k, v in opts.items()})
        log = (d / "log").open("w")
        procs.append((subprocess.Popen([str(args.game), "--debug-tools"], cwd=d, env=env, stdout=log, stderr=log), d))
        time.sleep(0.65)
    bad = []
    for i, (p, d) in enumerate(procs):
        try:
            rc = p.wait(timeout=1500)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
            rc = "timeout"
        log = (d / "log").read_text(errors="replace")
        facts = dict(rc=rc, desync="out of sync" in log, failed="failed:" in log, fatal="[fatal]" in log,
                     placed=sorted(set(re.findall(r"player (\d) placed:", log))),
                     p4_placed=len(re.findall(r"player 4 placed: moby 0x[0-9a-f]+,", log)),
                     joins=len(re.findall(r"member 3 joins the running game", log)),
                     vendor="PDA Vendor" in log, level2="the level change to 2 asked" in log)
        ok = rc == 0 and not facts["desync"] and not facts["failed"] and not facts["fatal"] and facts["vendor"]
        if i == 0:  # (player 4 in, out and in again; the planet changed)
            ok = ok and facts["joins"] == 2 and facts["p4_placed"] == 2 and facts["level2"]
        if i == 3 and args.leave == "in-load":
            ok = ok and "RAC1_MP_PAGE_SCRIPT leave (in the level exit)" in log
        print(f"{mode} peer{i} {'OK' if ok else 'FAIL'} {facts}")
        if not ok:
            bad.append(i)
    print("FOUR", mode, "PASS" if not bad else f"FAIL {bad}")
    return not bad


modes = ["coop", "shared"] if args.mode == "both" else [args.mode]
sys.exit(0 if all([run(m) for m in modes]) else 1)
