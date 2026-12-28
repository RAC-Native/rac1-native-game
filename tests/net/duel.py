"""The duel (/duel, docs/multiplayer.md) between real LAN processes: the invitation, the weapons, the score, the ends.

usage: duel.py <game> <assets> <out dir> [--mode coop|shared|both] [case ...]

Needs a build with dev tools and the network lobby. Each process has its own home, card and settings under <out dir>, which
keeps the logs. A case fails on an out of sync, a network failure, a crash, or when the machines' [duel] lines differ.
"""
import argparse
import filecmp
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import time

FIGHT = dict(MULTIHERO_DUEL=60)  # (at player 2's frame 60, accepted by all: no invitation)
GIVE = dict(GIVE_FRAME=2190, GIVE_ITEMS="10,11,13,15,16,17,18,19,20,24",
            AMMO="10:40,11:20,13:20,15:200,16:240,17:50,19:240,20:10,24:10")
# (item, how it is fired, distance): RAC1_MULTIHERO_DUEL_TRIALS, each from player 1 and from player 2
WEAPONS = {
    "wrench": [(8, "s", 2.2), (8, "j", 2.4)],
    "blaster": [(15, "o", 7), (15, "o", 15)],
    "bombglove": [(10, "o", 5), (10, "o", 8), (10, "o", 11)],
    "devastator": [(11, "o", 8)],
    "pyrocitor": [(16, "h", 3)],
    "tesla": [(19, "h", 5)],
    "walloper": [(18, "o", 3)],
    "visibomb": [(13, "o", 8), (13, "o", 20), (13, "o", 35)],
    "mineglove": [(17, "o", 4)],
    "doom": [(20, "o", 6)],
    "drone": [(24, "o", 2)],
}


def port():
    with socket.socket(type=socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def with_data(d):
    """The game reads its own data (the enemies' profiles, the lights) from data/ in the folder it is started in."""
    if not (d / "data" / "pool").exists():
        (d / "data").symlink_to(Path(__file__).resolve().parents[2] / "data")
    return d


def run(args, name, mode, peers, common=None, end=6000, binary=None):
    """`peers`: each process's own options (OPEN: the host's opening frame, JOIN: a guest's join's, LEAVE: its leave's). Returns the logs."""
    root = args.root / f"{name}-{mode}"
    root.mkdir(parents=True, exist_ok=True)
    udp, procs = port(), []
    try:
        for i, own in enumerate(peers):
            own = dict(own)
            d = root / str(i)
            d.mkdir(exist_ok=True)
            env = {k: v for k, v in os.environ.items() if not k.startswith("RAC1_") or k in ("RAC1_GPU", "RAC1_RENDERER", "RAC1_GPU_WATCH")}
            env.update(HOME=str(d), XDG_CONFIG_HOME=str(d / "conf"), XDG_DATA_HOME=str(d / "share"))
            join = own.pop("JOIN", 2750 + 300 * (i - 1))
            leave = own.pop("LEAVE", end - 100 - 80 * i)
            opened = own.pop("OPEN", 2550)
            script = f"{opened}:{'host-free' if mode == 'shared' else 'host'}" if i == 0 else f"{join}:join:127.0.0.1:{udp}"
            opts = dict(HEADLESS=1, NO_AUDIO=1, NO_MOVIES=1, AUDIO_DEVICE="null", WINDOW="640x360", ASSETS=args.assets, FRAMES=end, ADVANCED=1,
                        GOTO="1@100", SIM_INPUT="shipskip", NET_SERVER="", NET_PUNCH=0, NET_PORTMAP=0, TEST_SESSION_SLOT=-1,
                        MEMCARD_DIR=d / "card", SAVES_DIR=d / "saves", SESSION_MEM=1, NET_TEST_PORT=udp, NET_NAME=f"peer{i}",
                        MP_PAGE_SCRIPT=f"{script},{leave}:leave") | (common or {}) | own
            env.update({f"RAC1_{k}": str(v) for k, v in opts.items()})
            log = (d / "log").open("w")
            procs.append((subprocess.Popen([str(binary or args.game), "--debug-tools"], cwd=with_data(d), env=env, stdout=log, stderr=log), d))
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
    out = []
    for line in log.splitlines():
        if re.search(r"member \d left|the game joined is over|the session ended", line):
            break  # (a run's end: the machines do not leave together)
        if line.startswith("[duel]"):
            out.append(line)
    return out


def faults(logs, same=True):
    out = []
    for i, log in enumerate(logs):
        n = len(set(re.findall(r"out of sync at tick (\d+)", log)))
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
    for o in options:  # (what each player sees: the question, then the count)
        o.update(WINDOW="1280x720", SHOTS="3600,3660,3720,3780,3840,3880,3920,3960,4100,4300")
    if "none" not in name:
        # (Shared: the room is formed at another frame on each machine, so the question comes later on one: answered twice)
        options[1 - asker]["SIM_EXTRA"] = ";".join(f"{at}+4:se+{'o' if 'declined' in name else 'x'}" for at in ((3900, 4150) if mode == "shared" else (3900,)))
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
    logs = run(args, name, mode, [{}, {}], dict(FIGHT, **GIVE, MULTIHERO_DUEL_TRIALS=trials), end=4300 + 370 * n)
    lines = [line for line in logs[0].splitlines() if "[duel] trial by=" in line]
    bad = [] if len(lines) == n else ["trials missing"]
    for by in (1, 2):  # (at one distance at least each of the two is hurt by the other, and the shooter never)
        lost = [tuple(map(int, line.split(": lost ")[1].split(",")[0].split())) for line in lines if f"by={by} " in line]
        bad += [] if any(hurt[2 - by] for hurt in lost) else [f"player {by}'s never hurt the other"]
        bad += [f"player {by} hurt himself"] if any(hurt[by - 1] for hurt in lost) else []
    return logs, bad


def score(args, name, mode):
    """Five defeats, one blow each (health 1): the match ends by itself, with the right winner."""
    by = 1 if "host" in name else 2
    trials = ",".join([f"{by}:8:s@2.2/1"] * 5)
    logs = run(args, name, mode, [{}, {}], dict(FIGHT, MULTIHERO_DUEL_TRIALS=trials, WINDOW="1280x720",
                                                SHOTS=",".join(str(f) for f in range(3100, 9000, 150))), end=9000)
    result = f"[duel] phase 4 winner {by} score " + ("5 0" if by == 1 else "0 5")
    return logs, have(logs, result, "[duel] phase 0 ")


def falls(args, name, mode):
    """Player 2 hit, then lost: a point. Lost again unprovoked, then player 1 too: none. The clock ends it ("draw": no hit at all)."""
    draw = name == "draw"
    logs = run(args, name, mode, [{}, {}], dict(FIGHT, MULTIHERO_DUEL_TRIALS=f"1:8:{'n' if draw else 's'}@2.2",
                                                MULTIHERO_KILL="2:420;2:2200;1:3400"), end=22500)
    return logs, have(logs, "[duel] phase 4 winner " + ("0 score 0 0" if draw else "1 score 1 0"))


def both_down(args, name, mode):
    """Player 2 hit, then everyone lost together: the level restarts, the duel goes on with its score to player 1's fifth point."""
    how = ":die" if "die" in name else ""
    logs = run(args, name, mode, [{}, {}], dict(FIGHT, MULTIHERO_KILL=f"1:420{how};2:421{how}",
                                                MULTIHERO_DUEL_TRIALS=",".join(["1:8:s@2.2"] + ["1:8:s@2.2/1"] * 4)), end=10500)
    return logs, have(logs, *(["every player down"] if mode == "coop" else []), "[duel] phase 4 winner 1 score 5 0") + \
        (["asked again"] if logs[0].count("asks, waiting") > 1 else [])


def again(args, name, mode):
    ender = 0 if "host" in name else 1
    options = [dict(SIM_CHAT="3600:/duel"), dict(SIM_EXTRA="3700+4:se+x")]
    options[ender]["SIM_CHAT"] = ("3600:/duel;" if ender == 0 else "") + "4300:/duel"
    logs = run(args, name, mode, options, end=5000)
    return logs, have(logs, "[duel] phase 3", f"[duel] ended by player {ender + 1}")


def quits(args, name, mode):
    gone = 0 if "host" in name else 1
    options = [{}, {}]
    options[gone]["LEAVE"] = 4300
    logs = run(args, name, mode, options, dict(FIGHT), end=5500)
    # (the host's leave closes the session: the guest plays on alone, with no duel)
    return logs, have([logs[1 - gone]], "[duel] phase 3", *(["goes on alone"] if gone == 0 else
                      ["[duel] player 2 left: phase 4 winner 1", "[duel] phase 0 "]))


def third(args, name, mode):
    """A third player comes in during the duel: nothing changes for the two, and all three agree to the end."""
    trials = ",".join(["1:8:s@2.2/1"] * 5)
    logs = run(args, name, mode, [{}, {}, dict(JOIN=4300)], dict(FIGHT, MULTIHERO_DUEL_TRIALS=trials), end=10000)
    a, c = duel_lines(logs[0]), [line for line in duel_lines(logs[2]) if " trial " not in line]
    a = [line for line in a if " trial " not in line]
    bad = [] if duel_lines(logs[0]) == duel_lines(logs[1]) else ["the first two machines' [duel] lines differ"]
    bad += [] if c and a[-len(c):] == c else ["the third machine's [duel] lines are not the end of the first's"]
    return logs, bad + have(logs, "[duel] phase 4 winner 1 score 5 0")


def resync(args, name, mode):
    """One machine's world made to part during the duel: repaired, and the duel goes on."""
    trials = ",".join(["1:8:s@2.2/1"] * 5)
    logs = run(args, name, mode, [{}, dict(NET_PART_AT=1000)], dict(FIGHT, MULTIHERO_DUEL_TRIALS=trials), end=9500)
    bad = [] if all(set(re.findall(r"out of sync at tick (\d+)", log)) == {"1020"} for log in logs) else ["not the one parting made, repaired"]
    return logs, bad + have(logs, "[duel] phase 4 winner 1 score 5 0") + have([logs[1]], "RAC1_NET_PART_AT")


def no_duel(args, name, mode):
    """The same run without a duel on this build and on --baseline: the whole RAM, frame by frame. One player, then two."""
    assert args.baseline, "--baseline required"
    bad, frames = [], 4200
    presses = ";".join(f"{f}+4:{b}" for f, b in zip(range(2300, frames - 100, 45), "osxo" * 20))
    options = {"single": {}, "two": dict(MULTIHERO=2, MULTIHERO_P2="walk"),
               "mirror-shared": dict(MULTIHERO=2, MULTIHERO_P2="mirror", MULTIHERO_SHARED=1, MULTIHERO_COUNTDOWN=600,
                                     MULTIHERO_KILL="2:900;1:1700")}
    for kind, own in options.items():
        out = {}
        for tag, binary in (("base", args.baseline), ("new", args.game)):
            d = args.root / f"{name}-{kind}-{tag}"
            d.mkdir(parents=True, exist_ok=True)
            env = {k: v for k, v in os.environ.items() if not k.startswith("RAC1_") or k in ("RAC1_GPU", "RAC1_RENDERER", "RAC1_GPU_WATCH")}
            env.update(HOME=str(d), XDG_CONFIG_HOME=str(d / "conf"), XDG_DATA_HOME=str(d / "share"))
            opts = dict(HEADLESS=1, NO_AUDIO=1, NO_MOVIES=1, AUDIO_DEVICE="null", WINDOW="640x360", ASSETS=args.assets, FRAMES=frames, ADVANCED=1,
                        GOTO="1@100", SIM_INPUT="shipskip", SIM_EXTRA=presses, NET_SERVER="", TEST_SESSION_SLOT=-1, MEMCARD_DIR=d / "card",
                        SAVES_DIR=d / "saves", RAMHASH=d / "hash", RAMDUMP=f"{frames - 50},{d}/dump", **GIVE, **own)
            env.update({f"RAC1_{k}": str(v) for k, v in opts.items()})
            with (d / "log").open("w") as log:
                rc = subprocess.run([str(binary), "--debug-tools"], cwd=with_data(d), env=env, stdout=log, stderr=log, timeout=args.timeout).returncode
            if rc != 0:
                bad.append(f"{kind} {tag}: exit {rc}")
            out[tag] = d
        for f in ("hash", "dump"):
            a, b = out["base"] / f, out["new"] / f
            same = a.exists() and b.exists() and a.stat().st_size > 0 and filecmp.cmp(a, b, shallow=False)
            print(f"    {kind} {f}: {'same' if same else 'DIFFERENT'} ({a.stat().st_size if a.exists() else 0} bytes)")
            if same:
                a.unlink(), b.unlink()  # (hundreds of MB)
            else:
                bad.append(f"{kind}: {f} differs")
    return [(args.root / f"{name}-single-new" / "log").read_text(errors="replace")], bad


def arena(args, name, mode):
    """A level mod (Daino's Arena) with its code on both machines: together in it, a duel; "far": the guest comes from another level;
    "challenge": the mod's own challenge 0 running (its test hook starts it, at the plugin's frame 420 of each machine)."""
    assert args.mods, "--mods required"
    options = [dict(GOTO="night-arena@100"), dict(GOTO="1@100" if "far" in name else "night-arena@100")]
    common = dict(FIGHT, MODS=1, MOD_CODE=1, MODS_DIR=args.mods.resolve(strict=True), MULTIHERO_DUEL_TRIALS=",".join(["1:8:s@2.2/1"] * 5),
                  WINDOW="1280x720", SHOTS="2400,3400,3800,5000,6500")
    if "far" in name:  # (the host, alone in there, runs hundreds of frames a second: it must still be there when the guest joins)
        options[0].update(LEAVE=29900, FRAMES=30000)
    if "challenge" in name:
        common["MOD_TEST"] = "arena_hub0"
        # (on the flat floor: the wave can leave player 1, where the trials are else, on the hub's edge, and player 2 1.5 lower, out of
        # reach. More trials than points: an enemy may stop a blow)
        common["MULTIHERO_DUEL_AT"] = "176.0,168.0,104.0,1.57"
        common["MULTIHERO_DUEL_TRIALS"] = ",".join(["1:8:s@2.2/1"] * 12)
    logs = run(args, name, mode, options, common, end=11000 if "challenge" in name else 9000)
    return logs, have(logs, "player 2 placed:", "[duel] phase 4 winner 1 score 5 0")


def arena_menu(args, name, mode):
    """The guest's own pause menu in the Arena, its buttons pressed over several of the hash's ticks (60): the mods keep the session's pad."""
    assert args.mods, "--mods required"
    presses = ["3600+4:st"] + [f"{t}+20:d" for t in range(3660, 4000, 40)] + ["4060+4:st"]
    logs = run(args, name, mode, [dict(GOTO="night-arena@100"), dict(GOTO="night-arena@100", SIM_EXTRA=";".join(presses))],
               dict(MODS=1, MOD_CODE=1, MODS_DIR=args.mods.resolve(strict=True)), end=6000)
    return logs, have(logs[1:], "own pause menu opened", "'s menu closed")


def fly(args, name, mode):
    """The ship's own map, by simulated pads: from Novalis to the Arena, whose base level (16) the save has not unlocked. "guest":
    player 2 chooses it; "nomod": the other machine has no mods on, so
    it cannot join in Co-op; "off": the other answers no. In Shared only the one who chose it goes."""
    assert args.mods, "--mods required"
    who = 1 if "guest" in name else 0
    shared, stay = mode == "shared", mode == "coop" and ("nomod" in name or "off" in name)
    common = dict(MODS=1, MOD_CODE=1, MODS_DIR=args.mods.resolve(strict=True), UNLOCK_PLANETS="1,2", WINDOW="1280x720",
                  FREE_BOARD_AT=f"{who + 1}@650", SHOTS="3440,3540,3620,3700,4000,4100,4200,4320,4600,5600,7000")
    options = [{}, {}]
    # (host frames differ by hundreds between the machines: the guest's map opens earlier in its own count, tests/net/online_profiles.py)
    at = 3390 if who else 3900
    options[who]["SIM_EXTRA"] = f"{at}+3:d;{at + 40}+3:d;{at + 90}+3:x;{at + 180}+3:x"
    if not shared and "nomod" not in name:
        options[1 - who]["SIM_EXTRA"] = ";".join(f"{t}+4:se+{'o' if 'off' in name else 'x'}" for t in (4300, 4530))
    if "nomod" in name:
        options[1 - who]["MODS"] = 0
    logs = run(args, name, mode, options, common, end=9000)
    if "nomod" in name and not shared:  # (never in the play: Co-op asks for the same mods as the host's at the join)
        return logs, have(logs[1:], "missing capability: x.mods")
    bad = []
    for i, log in enumerate(logs):
        there = "Daino's Arena" in "".join(re.findall(r"^\[levels\] level 16's header.*", log, re.M))
        if there != (not stay and (not shared or i == who)):
            bad.append(f"peer{i}: {'in the Arena' if there else 'not in the Arena'}")
        if re.search(r"world: level 16 entered", log) and not there:
            bad.append(f"peer{i}: on Kalebo III")
        if stay and "[flight] said here: " not in log:
            bad.append(f"peer{i}: no word that the flight is off")
    if not shared and not stay:  # (once, as they arrive: each loaded the level with its own past)
        bad += have(logs[1:], "the level mod's state taken:")
    return logs, bad


def fly_back(args, name, mode):
    """The ship's own map in the Arena, by simulated pads: from there to Novalis, an original planet. "guest": player 2 chooses it.
    In Shared only the one who chose it goes."""
    assert args.mods, "--mods required"
    who, shared = 1 if "guest" in name else 0, mode == "shared"
    common = dict(GOTO="night-arena@100", MODS=1, MOD_CODE=1, MODS_DIR=args.mods.resolve(strict=True), UNLOCK_PLANETS="1,2", WINDOW="1280x720",
                  FREE_BOARD_AT=f"{who + 1}@650", SHOTS=",".join(str(f) for f in range(3300, 5000, 100)) + ",5600,7000,8500")
    options = [{}, {}]
    at = 3760 if who else 3900  # (after the map has opened, at tick 650: up to frame 3640 of the guest's own count)
    options[who]["SIM_EXTRA"] = f"{at}+3:u;{at + 40}+3:u;{at + 90}+3:x;{at + 180}+3:x"
    if not shared:
        options[1 - who]["SIM_EXTRA"] = ";".join(f"{t}+4:se+x" for t in (4300, 4530))
    logs = run(args, name, mode, options, common, end=9000)
    bad = have(logs, "player 2 placed:", "[orig] level 16 started")
    for i, log in enumerate(logs):
        there = "[orig] level 1 started" in log
        if there != (not shared or i == who):
            bad.append(f"peer{i}: {'on Novalis' if there else 'not on Novalis'}")
    return logs, bad


def fresh_assets(assets, to):
    """`assets` through links, as a machine that never played there has them: without the planets' level data the game makes (pool/leveldata)."""
    shutil.rmtree(to, ignore_errors=True)
    here, out = assets, to
    for deeper in ("generated", "pool", None):
        out.mkdir(parents=True)
        for f in here.iterdir():
            if f.name not in (deeper, "leveldata" if deeper is None else None):
                (out / f.name).symlink_to(f.resolve())
        if deeper:
            here, out = here / deeper, out / deeper
    return to


def arena_join(args, name, mode):
    """Two machines that do not have the same behind them meet in the Arena: "fresh": the guest never played there; "late": the host was
    alone there for long; "crates-host", "crates-guest": that one loads slot 1 of --crates-card, a save made there with its crates broken."""
    assert args.mods, "--mods required"
    options, end = [dict(GOTO="night-arena@100"), dict(GOTO="night-arena@100")], 6000
    if "late" in name:
        options[0]["OPEN"], options[1]["JOIN"], end = 9500, 9900, 14000
    elif "fresh" in name:
        options[1]["ASSETS"] = fresh_assets(args.assets, args.root / f"{name}-{mode}" / "assets")
    else:
        assert args.crates_card, "--crates-card required"
        card = args.root / f"{name}-{mode}" / "card-crates"  # (a copy: the game writes in it)
        shutil.rmtree(card, ignore_errors=True)
        shutil.copytree(args.crates_card, card)
        options["guest" in name].update(MEMCARD_DIR=card, SESSION_LOAD_AT="900:1")
    logs = run(args, name, mode, options, dict(MODS=1, MOD_CODE=1, MODS_DIR=args.mods.resolve(strict=True)), end=end)
    bad = have(logs[1:], "the level mod's state taken:")
    bad += [f"peer{i}: {line[:160]}" for i, log in enumerate(logs) for line in log.splitlines() if "does not fit" in line]
    if "crates" in name:
        kept = [re.findall(r"the arrival: (\d+) placed objects kept", log)[-1:] for log in logs]
        print("    placed objects kept at the arrival:", kept)
        if kept[0] == kept[1]:
            bad.append("both machines placed the same objects: nothing tried")
    return logs, bad


# (cases whose machines rightly tell different things: judged by the case itself)
APART = ("quit-host", "quit-guest", "third", "resync")
CASES = {**{n: invite for n in ("ask-host", "ask-guest", "ask-host-declined", "ask-guest-declined", "ask-host-none", "ask-guest-none")},
         "alone": alone, **{n: weapon for n in WEAPONS}, "score-host": score, "score-guest": score, "falls": falls, "draw": falls,
         "both-down": both_down, "both-down-die": both_down, "again-host": again, "again-guest": again, "quit-host": quits, "quit-guest": quits,
         "third": third, "resync": resync, "no-duel": no_duel,
         **{n: arena for n in ("arena", "arena-far", "arena-challenge")},
         **{n: fly_back for n in ("fly-back-arena-host", "fly-back-arena-guest")},
         **{n: fly for n in ("fly-arena-host", "fly-arena-guest", "fly-arena-nomod", "fly-arena-off")},
         **{n: arena_join for n in ("arena-fresh", "arena-late", "arena-crates-host", "arena-crates-guest")},
         "arena-menu": arena_menu}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("game", type=Path)
    parser.add_argument("assets", type=Path)
    parser.add_argument("root", type=Path)
    parser.add_argument("cases", nargs="*", default=[c for c in CASES if c != "no-duel" and "arena" not in c])
    parser.add_argument("--mods", type=Path, help="arena, fly-arena: the mods folder (its composed data in <assets>/generated/mods)")
    parser.add_argument("--crates-card", type=Path, help="arena-crates-*: a memory card folder (it holds BASCUS-97199RATCHET), its save 1 made in the Arena, crates broken")
    parser.add_argument("--baseline", type=Path, help="no-duel: the build to compare with")
    parser.add_argument("--mode", choices=["coop", "shared", "both"], default="coop")
    parser.add_argument("--timeout", type=int, default=600)
    args = parser.parse_args()
    args.game, args.assets, args.root = args.game.resolve(strict=True), args.assets.resolve(strict=True), args.root.resolve()
    failed = 0
    for name in args.cases:
        for mode in ("coop", "shared") if args.mode == "both" else (args.mode,):
            logs, bad = CASES[name](args, name, mode)
            bad = [f for f in faults(logs, name not in APART) if name != "resync" or "out of sync" not in f] + bad
            failed += bool(bad)
            print(f"{name} {mode}: {'FAIL ' + '; '.join(bad) if bad else 'pass'}")
            for line in duel_lines(logs[0]):
                if " trial by=" in line or "phase" in line:
                    print("   ", line)
            sys.stdout.flush()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
