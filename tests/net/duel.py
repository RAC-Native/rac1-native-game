"""The duel (/duel, docs/multiplayer.md) between real LAN processes: the invitation, the weapons, the score, the ends.

usage: duel.py <game> <assets> <out dir> [--mode coop|shared|both] [case ...]

Needs a build with dev tools and the network lobby. Each process has its own home, card and settings under <out dir>, which
keeps the logs. A case fails on an out of sync, a network failure, a crash, or when the machines' [duel] lines differ.
"""
import argparse
import os
from pathlib import Path
import re
import socket
import subprocess
import sys
import time

FIGHT = dict(MULTIHERO_DUEL=60)  # (at player 2's frame 60, accepted by all: no invitation)
GIVE = dict(GIVE_FRAME=2190, GIVE_ITEMS="10,11,13,15,16,17,18,19,20,24",
            AMMO="10:40,11:20,13:20,15:200,16:240,17:50,19:240,20:10,24:10")
# (item, how it is fired, distance): RAC1_MULTIHERO_DUEL_TRIALS, each from player 1 and from player 2
WEAPONS = {
    "wrench": [(8, "s", 1.6), (8, "j", 1.6)],
    "blaster": [(15, "o", 7)],
    "bombglove": [(10, "o", 5), (10, "o", 8), (10, "o", 11)],
    "devastator": [(11, "o", 8)],
    "pyrocitor": [(16, "h", 3)],
    "tesla": [(19, "h", 5)],
    "walloper": [(18, "o", 3)],
    "visibomb": [(13, "o", 12)],
    "mineglove": [(17, "o", 4)],
    "doom": [(20, "o", 6)],
    "drone": [(24, "o", 2)],
}


def port():
    with socket.socket(type=socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def run(args, name, mode, peers, common=None, end=6000, binary=None):
    """`peers`: each process's own options (JOIN: its join's frame, LEAVE: its leave's). Returns the logs."""
    root = args.root / f"{name}-{mode}"
    root.mkdir(parents=True, exist_ok=True)
    udp, procs = port(), []
    try:
        for i, own in enumerate(peers):
            own = dict(own)
            d = root / str(i)
            d.mkdir(exist_ok=True)
            env = {k: v for k, v in os.environ.items() if not k.startswith("RAC1_") or k in ("RAC1_GPU", "RAC1_RENDERER", "RAC1_GPU_WATCH")}
            env.update(HOME=str(d), XDG_CONFIG_HOME=str(d / "conf"), XDG_DATA_HOME=str(d / "data"))
            join = own.pop("JOIN", 2750 + 300 * (i - 1))
            leave = own.pop("LEAVE", end - 100 - 80 * i)
            script = f"2550:{'host-free' if mode == 'shared' else 'host'}" if i == 0 else f"{join}:join:127.0.0.1:{udp}"
            opts = dict(HEADLESS=1, NO_AUDIO=1, NO_MOVIES=1, AUDIO_DEVICE="null", WINDOW="640x360", ASSETS=args.assets, FRAMES=end, ADVANCED=1,
                        GOTO="1@100", SIM_INPUT="shipskip", NET_SERVER="", NET_PUNCH=0, NET_PORTMAP=0, TEST_SESSION_SLOT=-1,
                        MEMCARD_DIR=d / "card", SAVES_DIR=d / "saves", SESSION_MEM=1, NET_TEST_PORT=udp, NET_NAME=f"peer{i}",
                        MP_PAGE_SCRIPT=f"{script},{leave}:leave", **{**(common or {}), **own})
            env.update({f"RAC1_{k}": str(v) for k, v in opts.items()})
            log = (d / "log").open("w")
            procs.append((subprocess.Popen([str(binary or args.game), "--debug-tools"], cwd=d, env=env, stdout=log, stderr=log), d))
            time.sleep(0.65)
        logs = []
        for p, d in procs:
            try:
                rc = p.wait(timeout=args.timeout)
            except subprocess.TimeoutExpired:
                rc = "timeout"
            log = (d / "log").read_text(errors="replace")
            logs.append(log)
            if rc != 0:
                logs[-1] += f"\n[fatal] exit {rc}\n"
        return logs
    finally:
        for p, _ in procs:
            if p.poll() is None:
                p.kill()
                p.wait()


def duel_lines(log):
    return [line for line in log.splitlines() if line.startswith("[duel]")]


def faults(logs, same=True):
    out = []
    for i, log in enumerate(logs):
        n = len(re.findall(r"out of sync at", log))
        if n:
            out.append(f"peer{i}: {n} out of sync")
        for word in ("[fatal]", "failed:", "enqueue failed"):
            if word in log:
                out.append(f"peer{i}: {word} {next(line for line in log.splitlines() if word in line)[:160]}")
    if same and any(duel_lines(log) != duel_lines(logs[0]) for log in logs[1:]):
        out.append("the machines' [duel] lines differ")
    return out


def have(logs, *texts):
    return [f"peer{i}: no '{t}'" for i, log in enumerate(logs) for t in texts if t not in log]


def invite(args, name, mode):
    """The real path: the chat's line, the pad's answer."""
    asker = 0 if "host" in name else 1
    options = [{}, {}]
    options[asker]["SIM_CHAT"] = "3600:/duel"
    if "none" not in name:
        options[1 - asker]["SIM_EXTRA"] = f"3700+4:se+{'o' if 'declined' in name else 'x'}"
    logs = run(args, name, mode, options, end=5000)
    a, b = asker + 1, 2 - asker
    if "declined" in name or "none" in name:
        want = ["[duel] phase 0 "] + ([f"[duel] player {b} accepted=0"] if "declined" in name else [])
        bad = [f"peer{i}: a duel began" for i, log in enumerate(logs) if "[duel] phase 2" in log]
    else:
        want, bad = [f"[duel] player {b} accepted=1", "[duel] phase 2", "[duel] phase 3"], []
    return logs, bad + have(logs, f"[duel] player {a} asks, waiting={1 << (b - 1)}", *want)


def alone(args, name, mode):
    logs = run(args, name, mode, [dict(SIM_CHAT="3000:/duel")], end=3600)
    return logs, ([] if "[cmd] a line here:" in logs[0] and "asks" not in logs[0] else ["not refused"])


def weapon(args, name, mode):
    trials = ",".join(f"{by}:{item}:{how}@{far}" for item, how, far in WEAPONS[name] for by in (1, 2))
    n = trials.count(",") + 1
    logs = run(args, name, mode, [{}, {}], dict(FIGHT, **GIVE, MULTIHERO_DUEL_TRIALS=trials), end=3900 + 370 * n)
    return logs, [] if logs[0].count("[duel] trial by=") == n else ["trials missing"]


CASES = {**{n: invite for n in ("ask-host", "ask-guest", "ask-host-declined", "ask-guest-declined", "ask-host-none", "ask-guest-none")},
         "alone": alone, **{n: weapon for n in WEAPONS}}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("game", type=Path)
    parser.add_argument("assets", type=Path)
    parser.add_argument("root", type=Path)
    parser.add_argument("cases", nargs="*", default=list(CASES))
    parser.add_argument("--mode", choices=["coop", "shared", "both"], default="coop")
    parser.add_argument("--timeout", type=int, default=600)
    args = parser.parse_args()
    args.game, args.assets, args.root = args.game.resolve(strict=True), args.assets.resolve(strict=True), args.root.resolve()
    failed = 0
    for name in args.cases:
        for mode in ("coop", "shared") if args.mode == "both" else (args.mode,):
            logs, bad = CASES[name](args, name, mode)
            bad = faults(logs) + bad
            failed += bool(bad)
            print(f"{name} {mode}: {'FAIL ' + '; '.join(bad) if bad else 'pass'}")
            for line in duel_lines(logs[0]):
                if " trial by=" in line or "phase" in line:
                    print("   ", line)
            sys.stdout.flush()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
