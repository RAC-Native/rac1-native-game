#!/usr/bin/env python3
"""Tests for Ratchet's procedural detail layers on synthetic (made-up) textures.

Verifies:
- Mask values are all declared region IDs and dimensions match base_size * scale.
- Determinism: two independent runs produce byte-identical masks, layers, and skin.json.
- Layers are transparent/neutral outside their target regions and work at scales 2 and 4.
- End-to-end compositing through rac1-details (when passed on the command line)
  on synthetic textures with matching FNV-1a hashes, with no game data required.
"""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
from pathlib import Path

try:
    import numpy as np
    from PIL import Image
except ImportError as exc:
    print(f"test_ratchet: skipped (requires numpy and Pillow: {exc})")
    raise SystemExit(77)

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from build_mod import build_recipe  # noqa: E402
from mask import DEFAULT_SPEC, load_spec, rasterise_texture_mask, validate_mask  # noqa: E402


def fnv1a_gs_hash(rgba: np.ndarray) -> int:
    """Compute rac1::texture_mods FNV-1a 64 hash using GS 0..128 alpha."""
    h_img, w_img, _ = rgba.shape
    h = 14695981039346656037
    h = ((h ^ w_img) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    h = ((h ^ h_img) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    r = rgba[..., 0].astype(np.uint32)
    g = rgba[..., 1].astype(np.uint32)
    b = rgba[..., 2].astype(np.uint32)
    a = (rgba[..., 3].astype(np.uint32) * 128 + 127) // 255
    words = (r | (g << 8) | (b << 16) | (a << 24)).ravel()
    for w in words.tolist():
        h = ((h ^ w) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def make_synthetic_texture(w: int, h: int, seed: int) -> np.ndarray:
    """Create a made-up colourful RGBA texture with opaque GS-reversible alpha."""
    yy, xx = np.mgrid[0:h, 0:w]
    rgba = np.empty((h, w, 4), dtype=np.uint8)
    rgba[..., 0] = ((xx * 3 + seed * 17) % 180 + 40).astype(np.uint8)
    rgba[..., 1] = ((yy * 5 + seed * 31) % 160 + 50).astype(np.uint8)
    rgba[..., 2] = (((xx + yy) * 2 + seed * 47) % 150 + 45).astype(np.uint8)
    rgba[..., 3] = 255
    return rgba


def test_masks_and_determinism(make_layers_script: Path) -> None:
    spec = load_spec(DEFAULT_SPEC)
    valid_regions = {int(k) for k in spec["region_names"]}

    # 1. Check masks at scales 2 and 4.
    for scale in (2, 4):
        for tex_hash, entry in spec["textures"].items():
            bw, bh = entry["base_size"]
            rmap, smap = rasterise_texture_mask(spec, tex_hash, scale=scale)
            assert rmap.shape == (bh * scale, bw * scale), f"bad mask shape for {tex_hash}"
            assert smap.shape == rmap.shape
            validate_mask(rmap, spec)
            present = {int(v) for v in np.unique(rmap)}
            assert present <= valid_regions
            # Every declared shape's region must appear in the rasterised mask.
            expected_regions = {int(s["region"]) for s in entry["shapes"]}
            assert expected_regions <= present, f"missing regions {expected_regions - present} in {tex_hash}"

    # 2. Check determinism across two independent runs (at scale 2 for speed, and body at scale 4).
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        run_a = root / "run_a"
        run_b = root / "run_b"
        build_recipe(run_a, scale=2, make_layers_script=make_layers_script)
        build_recipe(run_b, scale=2, make_layers_script=make_layers_script)

        files_a = sorted(p.name for p in run_a.iterdir())
        files_b = sorted(p.name for p in run_b.iterdir())
        assert files_a == files_b and "skin.json" in files_a
        for name in files_a:
            assert (run_a / name).read_bytes() == (run_b / name).read_bytes(), f"non-deterministic file: {name}"

        # Check layer sizes and region cleanliness.
        skin = json.loads((run_a / "skin.json").read_text(encoding="utf-8"))
        for tex_hash, recipe in skin["textures"].items():
            bw, bh = spec["textures"][tex_hash]["base_size"]
            expected_size = (bw * 2, bh * 2)
            mask_rgba = np.asarray(Image.open(run_a / recipe["mask"]).convert("RGBA"))
            assert mask_rgba.shape[:2] == (expected_size[1], expected_size[0])
            assert np.all(mask_rgba[..., 3] == 255)
            region_ids = mask_rgba[..., 0]
            for layer in recipe["overlay"]:
                l_rgba = np.asarray(Image.open(run_a / layer["file"]).convert("RGBA"))
                assert l_rgba.shape[:2] == (expected_size[1], expected_size[0])
                reg = layer["region"]
                # Outside the layer's target region, alpha must be 0 (transparent).
                outside_alpha = l_rgba[region_ids != reg, 3]
                assert np.all(outside_alpha == 0), f"{layer['file']} has non-zero alpha outside region {reg}"
                # Inside the layer's target region, it must actually add detail.
                assert np.any(l_rgba[region_ids == reg, 3] > 0), f"{layer['file']} is empty inside region {reg}"

        # Also check default scale (4) for the main body texture produces 1024x1024.
        run_s4 = root / "run_s4"
        body_hash = "14e3ea5766389479"
        build_recipe(run_s4, scale=4, textures=[body_hash], make_layers_script=make_layers_script)
        skin_s4 = json.loads((run_s4 / "skin.json").read_text(encoding="utf-8"))
        assert skin_s4["textures"][body_hash]["scale"] == 4
        with Image.open(run_s4 / skin_s4["textures"][body_hash]["mask"]) as im:
            assert im.size == (1024, 1024)


def test_end_to_end_synthetic(rac1_details_exe: Path, make_layers_script: Path) -> None:
    """Run build_mod.py + rac1-details on a synthetic spec with made-up textures."""
    spec = load_spec(DEFAULT_SPEC)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        dump_dir = root / "dump"
        dump_dir.mkdir()

        # Re-key a small synthetic spec (64x64 at scale 4 -> 256x256, and 32x32 at scale 2 -> 64x64)
        # reusing Ratchet's exact body and trousers UV polygons on made-up pixels!
        synth_textures = {}
        expected_sizes = {}
        for idx, (orig_hash, (sw, sh, sc)) in enumerate([
            ("14e3ea5766389479", (64, 64, 4)),
            ("e968945d2d9fbd6c", (32, 32, 2)),
        ]):
            rgba = make_synthetic_texture(sw, sh, seed=idx + 1)
            synth_hash = f"{fnv1a_gs_hash(rgba):016x}"
            Image.fromarray(rgba, mode="RGBA").save(dump_dir / f"{synth_hash}.png")
            entry = dict(spec["textures"][orig_hash])
            entry["base_size"] = [sw, sh]
            entry["default_scale"] = sc
            synth_textures[synth_hash] = entry
            expected_sizes[synth_hash] = (sw * sc, sh * sc)

        synth_spec = {
            "character": "ratchet_synth",
            "game": "rac1",
            "region_names": spec["region_names"],
            "textures": synth_textures,
        }
        synth_spec_path = root / "synth_regions.json"
        synth_spec_path.write_text(json.dumps(synth_spec, indent=2) + "\n", encoding="utf-8")

        mod_a = root / "mod_a"
        mod_b = root / "mod_b"
        for mod_out in (mod_a, mod_b):
            subprocess.run(
                [
                    sys.executable,
                    str(HERE / "build_mod.py"),
                    "--spec", str(synth_spec_path),
                    "--dump", str(dump_dir),
                    "--out", str(mod_out),
                    "--generator", str(rac1_details_exe),
                    "--make-layers", str(make_layers_script),
                ],
                check=True,
            )

        assert json.loads((mod_a / "mod.json").read_text(encoding="utf-8"))["name"]
        for synth_hash, exp_size in expected_sizes.items():
            out_a = mod_a / "detail" / "textures" / f"{synth_hash}.png"
            out_b = mod_b / "detail" / "textures" / f"{synth_hash}.png"
            assert out_a.is_file() and out_b.is_file()
            assert out_a.read_bytes() == out_b.read_bytes(), f"non-deterministic mod output for {synth_hash}"
            with Image.open(out_a) as im:
                assert im.size == exp_size, f"wrong output size {im.size} != {exp_size}"


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    rac1_details_exe = Path(args[0]) if len(args) >= 1 and args[0] else None
    tools_dir = Path(args[1]) if len(args) >= 2 and args[1] else HERE.parents[2] / "engine" / "tools"
    make_layers_script = tools_dir / "skin" / "make_layers.py"

    test_masks_and_determinism(make_layers_script)
    if rac1_details_exe is not None:
        test_end_to_end_synthetic(rac1_details_exe, make_layers_script)
    print("test_ratchet: all checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
