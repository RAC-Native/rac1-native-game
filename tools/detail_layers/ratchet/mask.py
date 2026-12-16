#!/usr/bin/env python3
"""Rasterise UV polygon region definitions into flat RGBA region masks.

Requires Python 3 with numpy and Pillow.
The red channel of each mask pixel holds the integer region ID (0..255) as
expected by rac::skin. No game pixels are read.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

DEFAULT_SPEC = Path(__file__).with_name("regions.json")

# Preview colours for optional human inspection (never used by rac::skin).
PREVIEW_PALETTE = {
    0: (24, 24, 28),
    1: (230, 165, 65),   # fur
    2: (70, 145, 225),   # cloth
    3: (165, 95, 55),    # leather
    4: (205, 210, 220),  # metal
    5: (85, 85, 95),     # rubber
    6: (80, 215, 110),   # eye
    7: (215, 80, 115),   # mouth
}


def load_spec(path: Path = DEFAULT_SPEC) -> dict:
    return json.loads(path.read_text(encoding="utf-8"))


def _dilate_into_background(mask: np.ndarray, radius_px: int) -> np.ndarray:
    """Pad non-zero regions into background (0) by up to radius_px pixels.

    Existing non-zero regions are never overwritten, preventing bleed across
    adjacent islands of different materials while giving clean mipmap margins.
    """
    if radius_px <= 0:
        return mask
    out = mask.copy()
    # 8-connected iterative dilation into zero pixels only; deterministic order.
    shifts = [(-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (-1, 1), (1, -1), (1, 1)]
    for _ in range(radius_px):
        zero = out == 0
        if not np.any(zero):
            break
        fill = np.zeros_like(out)
        for dy, dx in shifts:
            shifted = np.zeros_like(out)
            ys = slice(max(0, dy), out.shape[0] + min(0, dy))
            xs = slice(max(0, dx), out.shape[1] + min(0, dx))
            yt = slice(max(0, -dy), out.shape[0] + min(0, -dy))
            xt = slice(max(0, -dx), out.shape[1] + min(0, -dx))
            shifted[yt, xt] = out[ys, xs]
            take = (fill == 0) & (shifted != 0)
            fill[take] = shifted[take]
        out[zero] = fill[zero]
    return out


def rasterise_shapes(
    shapes: list[dict],
    width: int,
    height: int,
    pad_uv: float = 0.0,
) -> tuple[np.ndarray, np.ndarray]:
    """Rasterise shapes into (region_id_map, shape_index_map).

    region_id_map: uint8 (H, W) with region IDs (0..255).
    shape_index_map: int16 (H, W) with 0-based shape index, or -1 for background.
    """
    reg_img = Image.new("L", (width, height), 0)
    reg_draw = ImageDraw.Draw(reg_img)
    shape_map = np.full((height, width), -1, dtype=np.int16)

    for idx, shape in enumerate(shapes):
        region = int(shape["region"])
        if not 0 <= region <= 255:
            raise ValueError(f"Shape {shape.get('name', idx)}: region {region} outside 0..255")
        poly = [(float(u) * width, float(v) * height) for u, v in shape["polygon"]]
        if len(poly) < 3:
            raise ValueError(f"Shape {shape.get('name', idx)}: polygon needs at least 3 vertices")
        reg_draw.polygon(poly, fill=region)
        tmp = Image.new("L", (width, height), 0)
        ImageDraw.Draw(tmp).polygon(poly, fill=255)
        shape_map[np.asarray(tmp) > 0] = idx

    region_map = np.asarray(reg_img, dtype=np.uint8)
    pad_px = max(0, int(round(pad_uv * min(width, height))))
    if pad_px > 0:
        region_map = _dilate_into_background(region_map, pad_px)
        # Dilate shape_map identically into background (-1) for per-island flow/seams.
        padded_idx = _dilate_into_background((shape_map + 1).astype(np.uint16), pad_px)
        shape_map = padded_idx.astype(np.int16) - 1
    return region_map, shape_map


def rasterise_texture_mask(
    spec: dict,
    texture_hash: str,
    scale: int | None = None,
) -> tuple[np.ndarray, np.ndarray]:
    entry = spec["textures"][texture_hash]
    bw, bh = entry["base_size"]
    sc = int(scale if scale is not None else entry.get("default_scale", 4))
    if not 1 <= sc <= 8:
        raise ValueError(f"Scale {sc} outside 1..8")
    return rasterise_shapes(
        entry["shapes"],
        bw * sc,
        bh * sc,
        pad_uv=float(entry.get("pad_uv", 0.0)),
    )


def mask_to_rgba(region_map: np.ndarray) -> Image.Image:
    """Convert uint8 (H, W) region map to RGBA PNG (R=G=B=region_id, A=255)."""
    h, w = region_map.shape
    rgba = np.empty((h, w, 4), dtype=np.uint8)
    rgba[..., 0] = region_map
    rgba[..., 1] = region_map
    rgba[..., 2] = region_map
    rgba[..., 3] = 255
    return Image.fromarray(rgba, mode="RGBA")


def mask_to_preview(region_map: np.ndarray) -> Image.Image:
    h, w = region_map.shape
    rgb = np.zeros((h, w, 3), dtype=np.uint8)
    for rid, col in PREVIEW_PALETTE.items():
        rgb[region_map == rid] = col
    return Image.fromarray(rgb, mode="RGB")


def validate_mask(region_map: np.ndarray, spec: dict) -> None:
    valid = {int(k) for k in spec["region_names"]}
    present = {int(v) for v in np.unique(region_map)}
    unknown = present - valid
    if unknown:
        raise ValueError(f"Mask contains undeclared region IDs: {sorted(unknown)}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--spec", type=Path, default=DEFAULT_SPEC)
    parser.add_argument("--out", type=Path, required=True, help="directory for mask PNGs")
    parser.add_argument("--scale", type=int, default=None, help="override scale (1..8)")
    parser.add_argument("--preview", action="store_true", help="also write colourised previews")
    args = parser.parse_args(argv)

    spec = load_spec(args.spec)
    args.out.mkdir(parents=True, exist_ok=True)
    for tex_hash, entry in spec["textures"].items():
        rmap, _ = rasterise_texture_mask(spec, tex_hash, scale=args.scale)
        validate_mask(rmap, spec)
        label = entry.get("label", tex_hash)
        mask_to_rgba(rmap).save(args.out / f"mask_{label}.png")
        if args.preview:
            mask_to_preview(rmap).save(args.out / f"preview_{label}.png")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
