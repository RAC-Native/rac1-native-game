#!/usr/bin/env python3
"""General command to build a local RAC1 detail-layers mod from any data file(s).

Delegates mask rasterisation, procedural/hand-painted layer generation, and
skin.json assembly to the engine's tools/skin/detail_recipe.py, then runs
rac1-details against the player's own texture dump.

Requires Python 3 with numpy and Pillow, an engine checkout with tools/skin/detail_recipe.py
(--engine or RAC_ENGINE_DIR), and a built rac1-details executable (unless --recipe-only).
"""
from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]


def _resolve_engine_dir(explicit: Path | None) -> Path:
    if explicit is not None:
        return explicit
    env = os.environ.get("RAC_ENGINE_DIR")
    if env:
        return Path(env)
    return REPO_ROOT / "engine"


def _write_materials_mod_json(mod_dir: Path) -> None:
    manifest = mod_dir / "mod.json"
    if manifest.exists():
        return
    manifest.write_text(
        json.dumps(
            {
                "name": "Local material regions",
                "author": "-",
                "description": "Locally generated per-region material masks and tables (no game pixels).",
                "priority": 0,
            },
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--spec", type=Path, action="append", required=True,
                        help="path to a detail-layers JSON data file (repeatable)")
    parser.add_argument("--out", type=Path, required=True,
                        help="output folder (new mod folder, or recipe folder with --recipe-only)")
    parser.add_argument("--dump", type=Path, default=None,
                        help="path to dumped textures directory (containing <hash>.png)")
    parser.add_argument("--generator", type=Path, default=None,
                        help="path to the rac1-details executable")
    parser.add_argument("--engine", type=Path, default=None,
                        help="path to rac-engine checkout (default: $RAC_ENGINE_DIR or engine/)")
    parser.add_argument("--scale", type=int, choices=range(1, 9), default=None,
                        help="override upscale factor (1..8) for all textures")
    parser.add_argument("--mask-scale", type=int, choices=range(1, 9), default=None,
                        help="override rasterisation scale (1..8) for material region masks (default: texture scale)")
    parser.add_argument("--shader-preset", type=Path, default=None,
                        help="optional JSON preset file overriding default shader parameters per material generator")
    parser.add_argument("--textures", nargs="+", default=None,
                        help="optional subset of 16-hex texture hashes to generate")
    parser.add_argument("--recipe-only", action="store_true",
                        help="write masks, layers, and skin.json to --out without running rac1-details")
    parser.add_argument("--materials-only", action="store_true",
                        help="write only standalone region masks and materials.json into --out (no dump or rac1-details needed)")
    parser.add_argument("--recipe-dir", type=Path, default=None,
                        help="keep generated recipe files in this directory instead of a temporary folder")
    args = parser.parse_args(argv)

    engine_dir = _resolve_engine_dir(args.engine)
    recipe_tool = engine_dir / "tools" / "skin" / "detail_recipe.py"
    make_layers = engine_dir / "tools" / "skin" / "make_layers.py"
    if not recipe_tool.is_file():
        parser.error(
            f"engine recipe tool not found: {recipe_tool} "
            "(pass --engine <path> or set RAC_ENGINE_DIR to an engine checkout with detail_recipe.py)"
        )

    def run_recipe(target_dir: Path, materials_out: Path | None = None, materials_only: bool = False) -> None:
        cmd = [sys.executable, str(recipe_tool), "--make-layers", str(make_layers)]
        if materials_only:
            cmd.extend(["--materials-only", "--materials-out", str(materials_out or target_dir)])
        else:
            cmd.extend(["--out", str(target_dir)])
            if materials_out is not None:
                cmd.extend(["--materials-out", str(materials_out)])
        for s in args.spec:
            cmd.extend(["--spec", str(s)])
        if args.scale is not None:
            cmd.extend(["--scale", str(args.scale)])
        if args.mask_scale is not None:
            cmd.extend(["--mask-scale", str(args.mask_scale)])
        if args.shader_preset is not None and (materials_only or materials_out is not None):
            cmd.extend(["--shader-preset", str(args.shader_preset)])
        if args.textures:
            cmd.append("--textures")
            cmd.extend(args.textures)
        subprocess.run(cmd, check=True)

    if args.materials_only:
        args.out.mkdir(parents=True, exist_ok=True)
        _write_materials_mod_json(args.out)
        run_recipe(args.out, materials_out=args.out / "detail" / "materials", materials_only=True)
        print(f"[detail-layers] wrote standalone material regions mod to {args.out}")
        return 0

    if args.recipe_only:
        run_recipe(args.out)
        print(f"[detail-layers] wrote recipe to {args.out}")
        return 0

    if args.dump is None or args.generator is None:
        parser.error("--dump and --generator are required unless --recipe-only or --materials-only is set")
    if not args.dump.is_dir():
        parser.error(f"dump folder not found: {args.dump}")
    if not args.generator.is_file():
        parser.error(f"rac1-details executable not found: {args.generator}")

    args.out.parent.mkdir(parents=True, exist_ok=True)
    if args.recipe_dir is not None:
        run_recipe(args.recipe_dir)
        subprocess.run([str(args.generator), str(args.recipe_dir), str(args.dump), str(args.out)], check=True)
    else:
        with tempfile.TemporaryDirectory(prefix="rac1-detail-recipe-") as tmp:
            recipe_dir = Path(tmp)
            run_recipe(recipe_dir)
            subprocess.run([str(args.generator), str(recipe_dir), str(args.dump), str(args.out)], check=True)

    # Write per-region masks and material tables alongside the composed mod (usable even with detail_layers 0).
    run_recipe(args.out, materials_out=args.out / "detail" / "materials", materials_only=True)
    print(f"[detail-layers] wrote local detail mod to {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
