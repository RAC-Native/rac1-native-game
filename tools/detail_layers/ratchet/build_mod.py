#!/usr/bin/env python3
"""Build Ratchet's local detail-layers mod from a texture dump in one command.

Generates Ratchet's UV region masks and procedural detail layers into a staging
folder, writes skin.json using the engine's make_layers.py, and runs
rac1-details to composite them onto the player's own dumped textures.

Requires Python 3 with numpy and Pillow, plus a built rac1-details binary
(unless --recipe-only is given). No game data is committed or modified.
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
import tempfile
from pathlib import Path

from layers import generate_texture_assets
from mask import DEFAULT_SPEC, load_spec

REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_MAKE_LAYERS = REPO_ROOT / "engine" / "tools" / "skin" / "make_layers.py"


def build_recipe(
    out_dir: Path,
    spec_path: Path = DEFAULT_SPEC,
    scale: int | None = None,
    textures: list[str] | None = None,
    make_layers_script: Path = DEFAULT_MAKE_LAYERS,
) -> Path:
    """Generate masks, procedural layers, and skin.json into out_dir."""
    spec = load_spec(spec_path)
    selected = textures if textures is not None else list(spec["textures"].keys())
    if not selected:
        raise ValueError("No textures selected")

    out_dir.mkdir(parents=True, exist_ok=True)
    skin_path = out_dir / "skin.json"
    if skin_path.exists():
        skin_path.unlink()

    # Seed top-level metadata; make_layers.py populates "textures".
    meta = {
        "name": "Ratchet Detail Layers",
        "game": spec.get("game", "rac1"),
        "character": "hero",
        "textures": {},
    }
    skin_path.write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")

    for tex_hash in selected:
        if tex_hash not in spec["textures"]:
            raise ValueError(f"Unknown texture hash in spec: {tex_hash}")
        info = generate_texture_assets(spec, tex_hash, out_dir, scale=scale)
        bw, bh = info["base_size"]
        cmd = [
            sys.executable,
            str(make_layers_script),
            "--out", str(out_dir),
            "--texture", tex_hash,
            "--size", f"{bw}x{bh}",
            "--scale", str(info["scale"]),
            "--filter", "bilinear",
            "--mask", info["mask"],
        ]
        for layer in info["layers"]:
            cmd.extend([
                "--layer",
                f"{layer['file']}:{layer['blend']}:{layer['opacity']}:{layer['region']}",
            ])
        subprocess.run(cmd, check=True)

    return skin_path


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--spec", type=Path, default=DEFAULT_SPEC, help="path to regions.json")
    parser.add_argument("--scale", type=int, choices=(1, 2, 3, 4), default=None,
                        help="override upscale factor for all textures (default: spec's default_scale, 4)")
    parser.add_argument("--textures", nargs="+", default=None,
                        help="optional subset of 16-hex texture hashes to generate")
    parser.add_argument("--recipe-only", action="store_true",
                        help="write mask PNGs, layer PNGs, and skin.json to --out without running rac1-details")
    parser.add_argument("--recipe-dir", type=Path, default=None,
                        help="keep generated recipe files in this directory instead of a temporary folder")
    parser.add_argument("--dump", type=Path, default=None,
                        help="path to dumped textures directory (containing <hash>.png)")
    parser.add_argument("--out", type=Path, required=True,
                        help="output folder (new mod folder, or recipe folder with --recipe-only)")
    parser.add_argument("--generator", type=Path, default=None,
                        help="path to the rac1-details executable")
    parser.add_argument("--make-layers", type=Path, default=DEFAULT_MAKE_LAYERS,
                        help="path to engine/tools/skin/make_layers.py")
    args = parser.parse_args(argv)

    if args.recipe_only:
        build_recipe(
            args.out,
            spec_path=args.spec,
            scale=args.scale,
            textures=args.textures,
            make_layers_script=args.make_layers,
        )
        print(f"[ratchet-details] wrote recipe to {args.out}")
        return 0

    if args.dump is None or args.generator is None:
        parser.error("--dump and --generator are required unless --recipe-only is set")
    if not args.dump.is_dir():
        parser.error(f"dump folder not found: {args.dump}")
    if not args.generator.is_file():
        parser.error(f"rac1-details executable not found: {args.generator}")

    if args.recipe_dir is not None:
        build_recipe(
            args.recipe_dir,
            spec_path=args.spec,
            scale=args.scale,
            textures=args.textures,
            make_layers_script=args.make_layers,
        )
        subprocess.run([str(args.generator), str(args.recipe_dir), str(args.dump), str(args.out)], check=True)
    else:
        with tempfile.TemporaryDirectory(prefix="ratchet-recipe-") as tmp:
            recipe_dir = Path(tmp)
            build_recipe(
                recipe_dir,
                spec_path=args.spec,
                scale=args.scale,
                textures=args.textures,
                make_layers_script=args.make_layers,
            )
            subprocess.run([str(args.generator), str(recipe_dir), str(args.dump), str(args.out)], check=True)

    print(f"[ratchet-details] wrote local detail mod to {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
