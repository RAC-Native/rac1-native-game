"""Integration test for the first Co-op state transfer. Run in a prepared game checkout."""
import argparse
import os
from pathlib import Path
import re
import socket
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--modern-guest", action="store_true",
                        help="Enable enhancements and verify the host applies player 2's Modern profile")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        peers = {}
        try:
            for name, mode, volume in (("host", f"host:{port}", "1024,716"),
                                       ("guest", f"join:127.0.0.1:{port}", "200,0")):
                home = Path(tmp)/name
                home.mkdir()
                env = {k:v for k,v in os.environ.items() if not k.startswith("RAC1_")}
                env.update(HOME=str(home), XDG_CONFIG_HOME=str(home), XDG_DATA_HOME=str(home),
                           RAC1_MEMCARD_DIR=str(home/"cards"), RAC1_HEADLESS="1", RAC1_FRAMES="2800",
                           RAC1_NET_AUTO=mode, RAC1_NET_AUTO_DRIVER="heroes", RAC1_NET_AUTO_AT="1200",
                           RAC1_NET_AUTO_PLAYERS="2", RAC1_NET_SYNCED="1", RAC1_NET_DROP_IN="1",
                           RAC1_OWN_VOLUME=volume, RAC1_LANGUAGE="5", RAC1_NET_RELAY="")
                if args.modern_guest:
                    # Headless disables enhancements by default, including on connected devices.
                    prefs = home / "advanced_options.txt"
                    prefs.write_text("controls 1\nmovement 2\n" if name == "guest" else "controls 0\nmovement 0\n")
                    env.update(RAC1_ADVANCED="1", RAC1_ADVANCED_FILE=str(prefs), RAC1_NET_PROFILE_TRACE="1")
                # A headless game writes its screenshot into the working directory.
                for folder in ("assets", "data"):
                    (home/folder).symlink_to(Path(folder).resolve(), target_is_directory=True)
                with (home/"game.log").open("wb") as stream:
                    peers[name] = subprocess.Popen([args.binary.resolve()], cwd=home, env=env,
                                                   stdout=stream, stderr=subprocess.STDOUT)
            for name, peer in peers.items():
                status = peer.wait(timeout=120)
                lines = (Path(tmp)/name/"game.log").read_text(errors="replace").splitlines()
                net = [s for s in lines if s.startswith("[net]")]
                # The host can keep simulating alone after dropping a peer. Both
                # machines must commit and advance, especially the guest.
                if (status or not any("committed transfer" in s for s in net)
                        or not any("frames 1200," in s and "desyncs 0" in s for s in net)
                        or any(re.search(r"state mismatch|desyncs [1-9]|reverting transfer", s) for s in net)):
                    raise SystemExit(f"{name} did not stay synchronized (exit {status})\n" +
                                     "\n".join((net or lines)[-14:]))
                if args.modern_guest and name == "host":
                    for hero, style in ((1, "0000"), (2, "0102")):
                        if not any(s.startswith(f"[profile] applied hero={hero} style={style}") for s in lines):
                            raise SystemExit(f"Host did not apply hero {hero}'s control and movement profile")
                print(f"{name} committed the transfer and reached 1200 synchronized frames")
        finally:
            for peer in peers.values():
                if peer.poll() is None:
                    peer.kill()
                peer.wait()


if __name__ == "__main__":
    main()
