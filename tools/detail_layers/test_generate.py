"""Generate an isolated mod from made-up RGBA data, including every GS alpha."""
from pathlib import Path
import json
import subprocess
import sys
import tempfile

exe, check, tools = sys.argv[1:]
sys.path.insert(0, str(Path(tools) / "skin"))
from make_recipe import load_rgba, png


def write(path, row):
    path.write_bytes(png.write(len(row) // 4, 1, [row], 6))


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    out = root / "new-mod"
    words = [129, 1] + [(a << 24) | 0x121212 for a in range(129)]
    h = 14695981039346656037
    for word in words:
        h = (h ^ word) * 1099511628211 % 2**64
    key = f"{h:016x}"
    original = root / (key + ".png")
    write(original, b"".join(bytes([18, 18, 18, a * 255 // 128]) for a in range(129)))
    write(root / "layer.png", bytes([11, 22, 33, 255]) * 129)
    subprocess.run([sys.executable, str(Path(tools) / "skin/make_layers.py"), "--texture", key,
                    "--size", "129x1", "--out", root, "--layer", "layer.png"], check=True)
    cmd = [exe, root, root, out]
    subprocess.run(cmd, check=True)
    assert json.loads((out / "mod.json").read_text())["name"]
    assert load_rgba(out / "detail/textures" / original.name) == (
        129, 1, b"".join(bytes([11, 22, 33, a * 255 // 128]) for a in range(129)))
    assert subprocess.run(cmd).returncode != 0 and (out / "mod.json").exists()
    for mode in ("off", "on", "override"):
        if mode == "override":
            (out / "textures").mkdir()
            (out / "textures" / original.name).write_bytes(original.read_bytes())
        subprocess.run([check, out, mode], check=True)
    write(original, bytes([0, 0, 0, 255]) * 129)
    assert subprocess.run(cmd[:-1] + [root / "bad"]).returncode != 0
    assert not (root / "bad").exists()
