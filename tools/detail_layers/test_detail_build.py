#!/usr/bin/env python3
"""Tests for tools/detail_layers/build_mod.py, extract_uv.py, and data/detail_layers/*.json on synthetic data.

Validates all shipped data files (ratchet, crate, clank, wrench, bomb_glove,
veldin_toad, nanotech_crate) and optional shader presets without any game data:
- Determinism: two independent runs produce byte-identical recipes and generated mods.
- Valid region masks, exact dimensions, transparent layers outside target regions.
- Optional --shader-preset override leaves defaults unchanged when omitted and
  overrides shader parameters cleanly when supplied.
- End-to-end compositing through rac1-details on made-up RGBA textures whose hashes
  match re-keyed synthetic copies of the real data files.
- Synthetic .mrpm UV extraction + starter polygon + coverage/overlap check via extract_uv.py.
"""
from __future__ import annotations

import json
import struct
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

    all_specs = sorted(DATA_DIR.glob("*.json"))
    spec_names = [p.name for p in all_specs]
    for required in (
        "ratchet.json",
        "crate.json",
        "clank.json",
        "wrench.json",
        "bomb_glove.json",
        "veldin_toad.json",
        "nanotech_crate.json",
    ):
        assert required in spec_names, f"missing shipped spec {required}"
    stronger_preset = DATA_DIR / "presets" / "stronger_materials.json"
    assert stronger_preset.is_file()

    ratchet_spec = DATA_DIR / "ratchet.json"
    crate_spec = DATA_DIR / "crate.json"

    # 1. Recipe-only determinism & mask validation across ALL shipped data files at scale 2.
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        rec_a = root / "rec_a"
        rec_b = root / "rec_b"
        for out_dir in (rec_a, rec_b):
            cmd = [
                sys.executable,
                str(HERE / "build_mod.py"),
                "--engine", str(engine_dir),
                "--scale", "2",
                "--recipe-only",
                "--out", str(out_dir),
            ]
            for sp in all_specs:
                cmd.extend(["--spec", str(sp)])
            subprocess.run(cmd, check=True)

        files_a = sorted(p.name for p in rec_a.iterdir())
        files_b = sorted(p.name for p in rec_b.iterdir())
        assert files_a == files_b and "skin.json" in files_a
        for name in files_a:
            assert (rec_a / name).read_bytes() == (rec_b / name).read_bytes(), f"non-deterministic: {name}"

        skin = json.loads((rec_a / "skin.json").read_text(encoding="utf-8"))
        # 3 Ratchet + 1 crate + 2 Clank + 1 wrench + 2 bomb glove + 1 toad + 1 nanotech crate = 11 textures.
        assert len(skin["textures"]) == 11, f"expected 11 textures, got {len(skin['textures'])}"

        # Check every texture's mask & layer dimensions and region isolation.
        all_entries = {}
        for sp in all_specs:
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
                if "region" in layer:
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

        # 3. Standalone --materials-only build (all specs + optional stronger shader preset).
        mat_default = root / "mat_default"
        mat_stronger = root / "mat_stronger"
        for out_dir, preset in ((mat_default, None), (mat_stronger, stronger_preset)):
            cmd = [
                sys.executable,
                str(HERE / "build_mod.py"),
                "--engine", str(engine_dir),
                "--materials-only",
                "--mask-scale", "1",
                "--out", str(out_dir),
            ]
            for sp in all_specs:
                cmd.extend(["--spec", str(sp)])
            if preset is not None:
                cmd.extend(["--shader-preset", str(preset)])
            subprocess.run(cmd, check=True)
        assert (mat_default / "mod.json").is_file()
        assert not (mat_default / "detail" / "textures").exists()
        mo_default = json.loads((mat_default / "detail" / "materials" / "materials.json").read_text(encoding="utf-8"))
        mo_stronger = json.loads((mat_stronger / "detail" / "materials" / "materials.json").read_text(encoding="utf-8"))
        assert len(mo_default["textures"]) == 11
        assert len(mo_stronger["textures"]) == 11
        # Ratchet trousers must contain both cloth (id 2) and rubber knee pads (id 8).
        trousers_regs = {r["id"]: r["shader"] for r in mo_default["textures"]["e968945d2d9fbd6c"]["regions"]}
        assert 2 in trousers_regs and 8 in trousers_regs
        assert trousers_regs[8]["roughness"] < trousers_regs[2]["roughness"]
        # Stronger preset must raise Ratchet leather specular & fur rim_sheen above default.
        body_def = {r["id"]: r["shader"] for r in mo_default["textures"]["14e3ea5766389479"]["regions"]}
        body_str = {r["id"]: r["shader"] for r in mo_stronger["textures"]["14e3ea5766389479"]["regions"]}
        assert body_str[3]["specular"] > body_def[3]["specular"]
        assert body_str[1]["rim_sheen"] > body_def[1]["rim_sheen"]
        for tex_hash, tex_meta in mo_default["textures"].items():
            assert tex_meta["mask_size"] == tex_meta["base_size"]
            assert (mat_default / "detail" / "materials" / tex_meta["mask"]).is_file()
            assert (mat_default / "detail" / "materials" / tex_meta["aux"]).is_file()
        # Clank plain metal uses polished_metal (no colour grain overlay on region 1; height_strength > 0.8).
        clank_full = skin["textures"]["368f0441571e098a"]
        assert not any(l.get("region") == 1 for l in clank_full["overlay"]), "Clank polished metal must have zero grain overlays"
        clank_regs = {r["id"]: r["shader"] for r in mo_default["textures"]["368f0441571e098a"]["regions"]}
        assert clank_regs[1]["metallic"] > 0.9 and clank_regs[1]["roughness"] < 0.2
        assert clank_regs[1]["height_strength"] > 0.8

        # 4. Synthetic minimal .mrpm end-to-end test for tools/detail_layers/extract_uv.py (zero game data).
        synth_mrpm = root / "synth.mrpm"
        buf = bytearray()
        buf += struct.pack("<IIiiI", 0x4D50524D, 1, 0, 999, 0)  # magic, ver, level, o_class, gadget
        buf += struct.pack("<I", 0)  # empty header blob
        buf += b"\x00" * (8 + 20 + 16)  # lod_count/shadow/joints/tint + scale/bsphere + texture_remap
        buf += struct.pack("<III", 0, 0, 0)  # joint_count, n_inv, n_jb
        buf += struct.pack("<I", 1)  # n_packets = 1
        # Packet 0 (LOD 0)
        buf += struct.pack("<BB", 0, 0) + b"\x00" * 16  # lod, idx_in_lod, entry
        buf += struct.pack("<III", 0, 0, 4)  # vif blob len, vdata blob len, n_slots
        # 4 UV corners of a quad in [0.1..0.4, 0.2..0.6] (fixed-point * 4096)
        uv_pts = [(410, 819), (1638, 819), (410, 2458), (1638, 2458)]
        buf += struct.pack("<I", len(uv_pts))
        for su, sv in uv_pts:
            buf += struct.pack("<hh", su, sv)
        buf += struct.pack("<II", 0, 0)  # index_header, n_indices
        # 1 tex_prim: local_tex=0, level_tex=7, size=64x64
        buf += struct.pack("<I", 1)
        buf += b"\x00" * 32 + b"\x00" * 4 + struct.pack("<bii", 0, 0, 7) + b"\x00" * 32 + struct.pack("<B", 0)
        tex_entry = bytearray(16)
        struct.pack_into("<HH", tex_entry, 4, 64, 64)
        buf += bytes(tex_entry) + struct.pack("<B", 1)  # has_entry=1
        # Strip with 4 vertices (2 triangles) on tex_prim 0 (1-based UV slots; tprim=-1 keeps strip running)
        buf += struct.pack("<I", 4)
        for slot, adc, tprim in ((1, 1, 0), (2, 1, -1), (3, 0, -1), (4, 0, -1)):
            buf += struct.pack("<BBh", slot, adc, tprim)
        # n_kicks=0, n_kicks_clip=0, kicks_ok=0, note_len=0, tail(14), n_mt=0, n_verts=0, n_dup=0
        buf += struct.pack("<IIBI", 0, 0, 0, 0) + b"\x00" * 14 + struct.pack("<III", 0, 0, 0)
        synth_mrpm.write_bytes(bytes(buf))

        synth_spec = root / "synth_uv_spec.json"
        synth_spec.write_text(json.dumps({
            "name": "Synth UV Test",
            "materials": {"m": {"generator": "metal"}},
            "textures": {
                "0123456789abcdef": {
                    "label": "synth_quad",
                    "base_size": [64, 64],
                    "scale": 2,
                    "regions": [{"id": 1, "name": "m", "material": "m"}],
                    "shapes": [
                        {"name": "quad", "region": "m", "polygon": [[0.08, 0.18], [0.42, 0.18], [0.42, 0.62], [0.08, 0.62]]}
                    ],
                }
            },
        }), encoding="utf-8")
        plots_dir = root / "plots"
        uv_json = root / "uv_out.json"
        res = subprocess.run(
            [
                sys.executable,
                str(HERE / "extract_uv.py"),
                "--mrpm", str(synth_mrpm),
                "--engine", str(engine_dir),
                "--hash-map", "0=0123456789abcdef",
                "--out-uv", str(uv_json),
                "--out-plots", str(plots_dir),
                "--print-starters",
                "--check-spec", str(synth_spec),
                "--strict",
            ],
            capture_output=True,
            text=True,
            check=True,
        )
        assert "covered 2/2 triangles, 0 uncovered, 0 shape overlap(s)" in res.stdout, res.stdout
        assert uv_json.is_file()
        assert (plots_dir / "uv_0123456789abcdef.png").is_file()

    print("test_detail_build: all checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
