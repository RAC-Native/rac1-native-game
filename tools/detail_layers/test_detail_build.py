#!/usr/bin/env python3
"""Tests for tools/detail_layers/build_mod.py and data/detail_layers/*.json on synthetic textures.

Validates all shipped data files (ratchet.json, crate.json) without any game data:
- Determinism: two independent runs produce byte-identical recipes and generated mods.
- Valid region masks, exact dimensions, transparent layers outside target regions.
- End-to-end compositing through rac1-details on made-up RGBA textures whose hashes
  match re-keyed synthetic copies of the real data files.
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
    print(f"test_detail_build: skipped (requires numpy and Pillow: {exc})")
    raise SystemExit(77)

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[1]
DATA_DIR = REPO_ROOT / "data" / "detail_layers"


def fnv1a_gs_hash(rgba: np.ndarray) -> int:
    h_img, w_img, _ = rgba.shape
    h = 14695981039346656037
    h = ((h ^ w_img) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    h = ((h ^ h_img) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    r = rgba[..., 0].astype(np.uint32)
    g = rgba[..., 1].astype(np.uint32)
    b = rgba[..., 2].astype(np.uint32)
    a = (rgba[..., 3].astype(np.uint32) * 128 + 127) // 255
    for w in (r | (g << 8) | (b << 16) | (a << 24)).ravel().tolist():
        h = ((h ^ w) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def make_synthetic_texture(w: int, h: int, seed: int) -> np.ndarray:
    yy, xx = np.mgrid[0:h, 0:w]
    rgba = np.empty((h, w, 4), dtype=np.uint8)
    rgba[..., 0] = ((xx * 3 + seed * 17) % 180 + 40).astype(np.uint8)
    rgba[..., 1] = ((yy * 5 + seed * 31) % 160 + 50).astype(np.uint8)
    rgba[..., 2] = (((xx + yy) * 2 + seed * 47) % 150 + 45).astype(np.uint8)
    rgba[..., 3] = 255
    return rgba


def main(argv: list[str] | None = None) -> int:
    args = sys.argv[1:] if argv is None else argv
    rac1_details_exe = Path(args[0]) if len(args) >= 1 and args[0] else None
    engine_dir = Path(args[1]) if len(args) >= 2 and args[1] else REPO_ROOT / "engine"

    recipe_tool = engine_dir / "tools" / "skin" / "detail_recipe.py"
    if not recipe_tool.is_file():
        print(f"test_detail_build: skipped (engine at {engine_dir} has no tools/skin/detail_recipe.py)")
        raise SystemExit(77)

    ratchet_spec = DATA_DIR / "ratchet.json"
    crate_spec = DATA_DIR / "crate.json"
    assert ratchet_spec.is_file() and crate_spec.is_file()

    # 1. Recipe-only determinism & mask validation across BOTH real data files at scale 2.
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        rec_a = root / "rec_a"
        rec_b = root / "rec_b"
        for out_dir in (rec_a, rec_b):
            subprocess.run(
                [
                    sys.executable,
                    str(HERE / "build_mod.py"),
                    "--spec", str(ratchet_spec),
                    "--spec", str(crate_spec),
                    "--engine", str(engine_dir),
                    "--scale", "2",
                    "--recipe-only",
                    "--out", str(out_dir),
                ],
                check=True,
            )

        files_a = sorted(p.name for p in rec_a.iterdir())
        files_b = sorted(p.name for p in rec_b.iterdir())
        assert files_a == files_b and "skin.json" in files_a
        for name in files_a:
            assert (rec_a / name).read_bytes() == (rec_b / name).read_bytes(), f"non-deterministic: {name}"

        skin = json.loads((rec_a / "skin.json").read_text(encoding="utf-8"))
        # 3 Ratchet textures + 1 bolt crate texture.
        assert len(skin["textures"]) == 4

        # Check every texture's mask & layer dimensions and region isolation.
        all_entries = {}
        for sp in (ratchet_spec, crate_spec):
            all_entries.update(json.loads(sp.read_text(encoding="utf-8"))["textures"])

        for tex_hash, recipe in skin["textures"].items():
            bw, bh = all_entries[tex_hash]["base_size"]
            expected_size = (bw * 2, bh * 2)
            mask_rgba = np.asarray(Image.open(rec_a / recipe["mask"]).convert("RGBA"))
            assert mask_rgba.shape[:2] == (expected_size[1], expected_size[0])
            assert np.all(mask_rgba[..., 3] == 255)
            valid_ids = {0} | {int(r["id"]) for r in all_entries[tex_hash]["regions"]}
            region_ids = mask_rgba[..., 0]
            assert {int(v) for v in np.unique(region_ids)} <= valid_ids
            for layer in recipe["overlay"]:
                l_rgba = np.asarray(Image.open(rec_a / layer["file"]).convert("RGBA"))
                assert l_rgba.shape[:2] == (expected_size[1], expected_size[0])
                reg = layer["region"]
                assert np.all(l_rgba[region_ids != reg, 3] == 0), f"leak outside region {reg} in {layer['file']}"

        # 2. End-to-end compositing via rac1-details on synthetic textures for both models.
        if rac1_details_exe is not None:
            dump_dir = root / "dump"
            dump_dir.mkdir()
            synth_specs = []
            expected_sizes = {}
            for s_idx, (sp, (sw, sh, sc)) in enumerate([
                (ratchet_spec, (64, 64, 4)),
                (crate_spec, (32, 32, 2)),
            ]):
                raw = json.loads(sp.read_text(encoding="utf-8"))
                first_key = next(iter(raw["textures"]))
                rgba = make_synthetic_texture(sw, sh, seed=s_idx + 1)
                shash = f"{fnv1a_gs_hash(rgba):016x}"
                Image.fromarray(rgba, mode="RGBA").save(dump_dir / f"{shash}.png")
                entry = dict(raw["textures"][first_key])
                entry["base_size"] = [sw, sh]
                entry["scale"] = sc
                raw["textures"] = {shash: entry}
                out_sp = root / f"synth_{s_idx}.json"
                out_sp.write_text(json.dumps(raw, indent=2), encoding="utf-8")
                synth_specs.append(out_sp)
                expected_sizes[shash] = (sw * sc, sh * sc)

            mod_a = root / "mod_a"
            mod_b = root / "mod_b"
            for mod_out in (mod_a, mod_b):
                cmd = [
                    sys.executable,
                    str(HERE / "build_mod.py"),
                    "--engine", str(engine_dir),
                    "--dump", str(dump_dir),
                    "--out", str(mod_out),
                    "--generator", str(rac1_details_exe),
                ]
                for sp in synth_specs:
                    cmd.extend(["--spec", str(sp)])
                subprocess.run(cmd, check=True)

            assert json.loads((mod_a / "mod.json").read_text(encoding="utf-8"))["name"]
            mat_json_a = mod_a / "detail" / "materials" / "materials.json"
            mat_json_b = mod_b / "detail" / "materials" / "materials.json"
            assert mat_json_a.is_file() and mat_json_b.is_file()
            assert mat_json_a.read_bytes() == mat_json_b.read_bytes()
            mat_manifest = json.loads(mat_json_a.read_text(encoding="utf-8"))
            assert mat_manifest["version"] == 1
            for shash, exp_sz in expected_sizes.items():
                fa = mod_a / "detail" / "textures" / f"{shash}.png"
                fb = mod_b / "detail" / "textures" / f"{shash}.png"
                assert fa.is_file() and fb.is_file()
                assert fa.read_bytes() == fb.read_bytes()
                with Image.open(fa) as im:
                    assert im.size == exp_sz
                assert shash in mat_manifest["textures"]
                ma = mod_a / "detail" / "materials" / mat_manifest["textures"][shash]["mask"]
                mb = mod_b / "detail" / "materials" / mat_manifest["textures"][shash]["mask"]
                assert ma.is_file() and ma.read_bytes() == mb.read_bytes()
                with Image.open(ma) as mim:
                    assert mim.size == exp_sz

        # 3. Standalone --materials-only build (no dump, no rac1-details, 1x mask scale).
        mat_only = root / "mat_only"
        subprocess.run(
            [
                sys.executable,
                str(HERE / "build_mod.py"),
                "--spec", str(ratchet_spec),
                "--spec", str(crate_spec),
                "--engine", str(engine_dir),
                "--materials-only",
                "--mask-scale", "1",
                "--out", str(mat_only),
            ],
            check=True,
        )
        assert (mat_only / "mod.json").is_file()
        assert not (mat_only / "detail" / "textures").exists()
        mo_manifest = json.loads((mat_only / "detail" / "materials" / "materials.json").read_text(encoding="utf-8"))
        assert len(mo_manifest["textures"]) == 4
        for tex_hash, tex_meta in mo_manifest["textures"].items():
            assert tex_meta["mask_size"] == tex_meta["base_size"]
            assert (mat_only / "detail" / "materials" / tex_meta["mask"]).is_file()

    print("test_detail_build: all checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
