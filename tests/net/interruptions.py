"""Real LAN processes with a seeded choice of kill time at each transaction boundary."""
import argparse
import os
from pathlib import Path
import random
import re
import signal
import socket
import subprocess
import time


def run(root, shared, stage, rng):
    root.mkdir(parents=True)
    with socket.socket(type=socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    procs = {}
    join = f"join:127.0.0.1:{port}"
    host = "host-free" if shared else "host"
    count = 4 if stage == "fourth" else 3
    frame = rng.randrange(185, 345)
    scripts = [f"120:{host}", f"235:{join}", f"{frame}:{join}", f"{rng.randrange(140, 205)}:{join}"]
    delay = rng.uniform(.015, .27)

    def log(i):
        return (root / str(i) / "log").read_text(errors="replace")

    def wait(predicate, reason, seconds=38):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if predicate():
                return
            time.sleep(.025)
        raise AssertionError(reason)

    try:
        # Warm the fourth process before starting the admission. Stop at
        # frame 60, before it creates a connection. Loading the game itself
        # can take longer than the four-second transfer gate on a busy GPU.
        for i in ([0, 1, 3, 2] if count == 4 else [0, 1, 2]):
            d = root / str(i)
            d.mkdir()
            env = {k: v for k, v in os.environ.items() if not k.startswith("RAC1_") or k in
                   ("RAC1_GPU", "RAC1_RENDERER", "RAC1_GPU_WATCH")}
            env.update(HOME=str(d), XDG_CONFIG_HOME=str(d / "conf"), XDG_DATA_HOME=str(d / "data"))
            opts = dict(HEADLESS=1, NO_AUDIO=1, NO_MOVIES=1, WINDOW="640x360", ASSETS=args.assets,
                        FRAMES=14000, ADVANCED=1, BOOT=0, SIM_INPUT="shipskip", NET_SERVER="",
                        NET_PUNCH=0, TEST_SESSION_SLOT=-1, MEMCARD_DIR=d / "card", SAVES_DIR=d / "saves",
                        NET_TEST_PORT=port, SESSION_MEM=1, NET_TEST_HASH=1, NET_EXEC_TRACE=1, NET_NAME=f"peer{i}",
                        MP_PAGE_SCRIPT=scripts[i])
            if stage == "repair" and not i:
                opts.update(NET_TEST_REPAIR=1)
            if stage == "invalid" and i == 2:
                opts.update(NET_TEST_BAD_PART=1)
            elif i == (0 if stage == "before" else 2):
                opts.update(NET_TEST_GATE="during" if stage == "fourth" else stage)
            env.update({f"RAC1_{k}": str(v) for k, v in opts.items()})
            with (d / "log").open("w") as out:
                cmd = (["stdbuf", "-oL"] if i == 3 else []) + [args.game, "--debug-tools"]
                procs[i] = subprocess.Popen(cmd, cwd=d, env=env, stdout=out, stderr=out)
            if i == 0:
                wait(lambda: "playing (" in log(0) or "chat: on (shared" in log(0), "host not listening")
            elif i == 1:
                # A faster process can otherwise claim member 1 instead.
                wait(lambda: "committed transfer" in log(1), "first guest never joined")
                time.sleep(rng.uniform(.02, .24))
            elif i == 3:
                wait(lambda: "[orig] frame 60 " in log(3), "fourth process did not boot")
                procs[3].send_signal(signal.SIGSTOP)
                assert "MP_PAGE_SCRIPT join" not in log(3)

        if stage == "invalid":
            wait(lambda: "withdrew member 2" in log(0), "invalid inventory was not refused")
            fence = int(re.search(r"withdrew member 2 before tick (\d+)", log(0))[1])
        else:
            gate = 0 if stage == "before" else 2
            wait(lambda: "[net-test] gate " in log(gate), "stage not reached")
            fence = int(re.search(r"gate \w+ tick=(\d+)", log(gate))[1])
            assert "member=2 host=0" in log(2) and "member=1 host=0" in log(1)
            if count == 4:
                procs[3].send_signal(signal.SIGCONT)
                wait(lambda: "member 3 connected during transfer" in log(0), "fourth connection outside transfer", 4)
                time.sleep(delay)
                (root / "2/release.gate").touch()
                wait(lambda: "committed transfer" in log(3), "fourth never committed")
                fence = int(re.search(r"committed transfer \d+ before tick (\d+)", log(3))[1])
            else:
                time.sleep(delay)
                assert procs[2].poll() is None
                procs[2].kill()
                assert procs[2].wait() == -9
                if stage == "before":
                    (root / "0/release.gate").touch()
                if stage == "repair":
                    wait(lambda: log(0).count("committed transfer") == 3 and "member 2 left" in log(0), "repair stalled")
                else:
                    wait(lambda: "withdrew member 2" in log(0), "withdrawal missing")
        survivors = range(4 if count == 4 else 2)

        def hashes(i):
            return {int(t): h for t, h in re.findall(r"hash tick=(\d+) (\w+)", log(i)) if int(t) > fence}

        wait(lambda: all(len(hashes(i)) >= 3 for i in survivors), "survivors stalled", 15)
        if stage not in ("repair", "fourth"):
            assert f"withdrew member 2 before tick {fence}" in log(1)
            assert "prior RAM and virtual card restored=1" in log(0)
        reference = hashes(0)
        ticks = sorted(reference)[:3]
        for i in survivors:
            text = log(i)
            assert procs[i].poll() is None
            assert not any(x in text for x in ("out of sync", "failed:", "emergency disconnect", "alone again")), i
            if count == 4:
                assert "withdrew member" not in text and "reverting transfer" not in text
            assert all(hashes(i).get(t) == reference[t] for t in ticks), (i, ticks)
            executed = [int(x) for x in re.findall(r"executed=(\d+)", text) if fence <= int(x) <= ticks[-1]]
            assert executed == list(range(fence, ticks[-1] + 1)), (i, fence, executed[:3])
        return f"frame={frame} delay={delay:.3f} T={fence} checked_through={ticks[-1]}"
    finally:
        for proc in procs.values():
            if proc.poll() is None:
                proc.kill()
            proc.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("assets", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--rounds", type=int, default=5)
    parser.add_argument("--seed", type=int, default=231222)
    parser.add_argument("--stages", nargs="+", default=["before", "during", "installed", "ready", "fourth", "repair"])
    args = parser.parse_args()
    args.game = args.game.resolve(strict=True)
    args.assets = args.assets.resolve(strict=True)
    rng = random.Random(args.seed)
    failures = 0
    for repeat in range(args.rounds):
        for stage in args.stages:
            for shared in (False, True):
                label = f"{repeat}-{'shared' if shared else 'coop'}-{stage}"
                try:
                    result = run(args.output.resolve() / label, shared, stage, rng)
                    print(label, "PASS", result, flush=True)
                except (AssertionError, OSError, TypeError) as err:
                    failures += 1
                    print(label, "FAIL", repr(err), flush=True)
    raise SystemExit(bool(failures))
