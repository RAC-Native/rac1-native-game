#!/usr/bin/env python3
"""Procedural detail layer generator for Ratchet (RAC1).

Generates deterministic, band-limited, region-masked RGBA detail layers from
scratch using UV polygon definitions (regions.json). No original game pixels
are ever read or referenced.

Requires Python 3 with numpy and Pillow.
"""
from __future__ import annotations

import hashlib
import math
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

from mask import DEFAULT_SPEC, load_spec, mask_to_rgba, rasterise_shapes, validate_mask


def _seed_from(*parts: str) -> int:
    h = hashlib.blake2b(":".join(parts).encode("utf-8"), digest_size=8).digest()
    return int.from_bytes(h, "little")


def _quintic(t: np.ndarray) -> np.ndarray:
    return t * t * t * (t * (t * 6.0 - 15.0) + 10.0)


def _value_noise(
    u: np.ndarray,
    v: np.ndarray,
    period_u: int,
    period_v: int,
    seed: int,
) -> np.ndarray:
    """Periodic 2D quintic-interpolated value noise in [-1, 1]."""
    rng = np.random.default_rng(seed)
    grid = rng.uniform(-1.0, 1.0, size=(period_v, period_u)).astype(np.float32)

    fu = np.mod(u, float(period_u))
    fv = np.mod(v, float(period_v))
    iu0 = np.floor(fu).astype(np.int32) % period_u
    iv0 = np.floor(fv).astype(np.int32) % period_v
    iu1 = (iu0 + 1) % period_u
    iv1 = (iv0 + 1) % period_v

    tu = _quintic(fu - np.floor(fu))
    tv = _quintic(fv - np.floor(fv))

    c00 = grid[iv0, iu0]
    c10 = grid[iv0, iu1]
    c01 = grid[iv1, iu0]
    c11 = grid[iv1, iu1]

    top = c00 + (c10 - c00) * tu
    bot = c01 + (c11 - c01) * tu
    return top + (bot - top) * tv


def _fbm_aniso(
    x: np.ndarray,
    y: np.ndarray,
    angle_deg: float,
    scale_along: float,
    scale_across: float,
    seed: int,
    warp_amp: float = 0.0,
    warp_scale: float = 32.0,
) -> np.ndarray:
    """Anisotropic smooth value noise rotated to angle_deg, with optional domain warp."""
    rad = math.radians(angle_deg)
    ca, sa = math.cos(rad), math.sin(rad)
    along = x * ca + y * sa
    across = -x * sa + y * ca

    if warp_amp > 0.0:
        pu = max(4, int(round(x.shape[1] / max(warp_scale, 1.0))))
        pv = max(4, int(round(x.shape[0] / max(warp_scale, 1.0))))
        w = _value_noise(x / warp_scale, y / warp_scale, pu, pv, seed ^ 0x5A3C)
        across = across + w * warp_amp

    p_along = max(8, int(round(max(x.shape) / max(scale_along, 1.0))) * 2)
    p_across = max(8, int(round(max(x.shape) / max(scale_across, 1.0))) * 2)
    return _value_noise(along / scale_along, across / scale_across, p_along, p_across, seed)


def _normalize_in_mask(field: np.ndarray, active: np.ndarray) -> np.ndarray:
    """Zero-mean, unit-RMS normalization inside active pixels so contrast is predictable."""
    if not np.any(active):
        return field
    vals = field[active]
    mean = float(vals.mean())
    std = float(vals.std())
    out = field.copy()
    if std > 1e-5:
        out[active] = (vals - mean) / std
    else:
        out[active] = 0.0
    return out


def _erode_binary(mask: np.ndarray, steps: int) -> np.ndarray:
    """4/8-alternating binary erosion for clean inset contour extraction."""
    cur = mask.copy()
    for step in range(steps):
        if not np.any(cur):
            break
        padded = np.pad(cur, 1, mode="constant", constant_values=False)
        nxt = (
            padded[1:-1, 1:-1]
            & padded[:-2, 1:-1]
            & padded[2:, 1:-1]
            & padded[1:-1, :-2]
            & padded[1:-1, 2:]
        )
        if step % 2 == 1:
            nxt &= padded[:-2, :-2] & padded[:-2, 2:] & padded[2:, :-2] & padded[2:, 2:]
        cur = nxt
    return cur


def _trace_contours(mask: np.ndarray) -> list[list[tuple[int, int]]]:
    """Extract ordered boundary pixel loops of connected foreground regions."""
    padded = np.pad(mask, 1, mode="constant", constant_values=False)
    interior = (
        padded[1:-1, 1:-1]
        & padded[:-2, 1:-1]
        & padded[2:, 1:-1]
        & padded[1:-1, :-2]
        & padded[1:-1, 2:]
    )
    boundary = mask & ~interior
    ys, xs = np.where(boundary)
    if len(ys) == 0:
        return []

    bset = set(zip(xs.tolist(), ys.tolist()))
    visited: set[tuple[int, int]] = set()
    nbrs = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]
    loops: list[list[tuple[int, int]]] = []

    for start in sorted(bset):
        if start in visited:
            continue
        loop = [start]
        visited.add(start)
        cur = start
        prev_dir = 0
        while True:
            found = None
            for k in range(8):
                d = (prev_dir + k) % 8
                cand = (cur[0] + nbrs[d][0], cur[1] + nbrs[d][1])
                if cand in bset and cand not in visited:
                    found = (cand, d)
                    break
            if found is None:
                break
            cur, d = found
            visited.add(cur)
            loop.append(cur)
            prev_dir = (d + 5) % 8
        if len(loop) >= 12:
            loops.append(loop)
    return loops


def _draw_stitched_contours(
    shapes: list[dict],
    width: int,
    height: int,
    target_region: int,
    inset_px: int,
    pitch_px: float,
    dash_px: float,
    groove_width: float,
    stitch_width: float,
    edge_wear_width: float = 0.0,
) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Return (darken_alpha, stitch_hi_alpha, edge_wear_alpha) float arrays in [0, 1]."""
    dark_img = Image.new("L", (width, height), 0)
    hi_img = Image.new("L", (width, height), 0)
    wear_img = Image.new("L", (width, height), 0)
    dark_draw = ImageDraw.Draw(dark_img)
    hi_draw = ImageDraw.Draw(hi_img)
    wear_draw = ImageDraw.Draw(wear_img)

    for shape in shapes:
        if int(shape["region"]) != target_region or not shape.get("seams", False):
            continue
        poly = [(float(u) * width, float(v) * height) for u, v in shape["polygon"]]
        poly_img = Image.new("L", (width, height), 0)
        ImageDraw.Draw(poly_img).polygon(poly, fill=255)
        poly_mask = np.asarray(poly_img) > 0

        if edge_wear_width > 0.0:
            wear_pts = list(poly) + [poly[0]]
            wear_draw.line(wear_pts, fill=140, width=max(1, int(round(edge_wear_width))))

        shape_inset = max(2, int(round(inset_px * float(shape.get("seam_inset_scale", 1.0)))))
        inset_mask = _erode_binary(poly_mask, shape_inset)
        loops = _trace_contours(inset_mask)
        for loop in loops:
            pts = np.asarray(loop, dtype=np.float32)
            n = len(pts)
            if n < 16:
                continue
            sm = (
                np.roll(pts, -2, axis=0)
                + 2.0 * np.roll(pts, -1, axis=0)
                + 3.0 * pts
                + 2.0 * np.roll(pts, 1, axis=0)
                + np.roll(pts, 2, axis=0)
            ) / 9.0

            groove_pts = [(float(p[0]), float(p[1])) for p in sm]
            groove_pts.append(groove_pts[0])
            dark_draw.line(groove_pts, fill=135, width=max(1, int(round(groove_width))))

            diffs = np.diff(np.vstack([sm, sm[0:1]]), axis=0)
            seg_lens = np.hypot(diffs[:, 0], diffs[:, 1])
            cum = np.concatenate([[0.0], np.cumsum(seg_lens)])
            total = float(cum[-1])
            if total < pitch_px * 2.0:
                continue

            s = 0.0
            sw = max(1, int(round(stitch_width)))
            while s + dash_px < total:
                i0 = min(max(int(np.searchsorted(cum, s, side="right")) - 1, 0), n - 1)
                t0 = (s - cum[i0]) / max(float(seg_lens[i0]), 1e-5)
                p0 = sm[i0] + diffs[i0] * t0

                s1 = s + dash_px
                i1 = min(max(int(np.searchsorted(cum, s1, side="right")) - 1, 0), n - 1)
                t1 = (s1 - cum[i1]) / max(float(seg_lens[i1]), 1e-5)
                p1 = sm[i1] + diffs[i1] * t1

                dark_draw.line([(float(p0[0]), float(p0[1])), (float(p1[0]), float(p1[1]))], fill=235, width=sw)
                tang = p1 - p0
                tl = float(np.hypot(tang[0], tang[1]))
                if tl > 1e-3:
                    nx, ny = -tang[1] / tl, tang[0] / tl
                    off = max(0.9, sw * 0.70)
                    hi_draw.line(
                        [
                            (float(p0[0] + nx * off), float(p0[1] + ny * off)),
                            (float(p1[0] + nx * off), float(p1[1] + ny * off)),
                        ],
                        fill=225,
                        width=max(1, sw),
                    )
                s += pitch_px

    blur_r = max(0.45, width / 1200.0)
    dark_img = dark_img.filter(ImageFilter.GaussianBlur(radius=blur_r))
    hi_img = hi_img.filter(ImageFilter.GaussianBlur(radius=blur_r))
    wear_img = wear_img.filter(ImageFilter.GaussianBlur(radius=max(0.8, blur_r * 2.2)))
    return (
        np.asarray(dark_img, dtype=np.float32) / 255.0,
        np.asarray(hi_img, dtype=np.float32) / 255.0,
        np.asarray(wear_img, dtype=np.float32) / 255.0,
    )


def _draw_dashed_segment(
    dark_draw: ImageDraw.ImageDraw,
    hi_draw: ImageDraw.ImageDraw,
    p_start: tuple[float, float],
    p_end: tuple[float, float],
    pitch: float,
    dash: float,
    width_px: int,
) -> None:
    """Draw a recessed seam line with evenly spaced saddle-stitch dashes and highlight."""
    dx = p_end[0] - p_start[0]
    dy = p_end[1] - p_start[1]
    length = math.hypot(dx, dy)
    if length < pitch:
        return
    ux, uy = dx / length, dy / length
    nx, ny = -uy, ux
    dark_draw.line([p_start, p_end], fill=135, width=max(1, width_px))
    s = pitch * 0.5
    off = max(0.9, width_px * 0.75)
    while s + dash < length - pitch * 0.25:
        x0, y0 = p_start[0] + ux * s, p_start[1] + uy * s
        x1, y1 = p_start[0] + ux * (s + dash), p_start[1] + uy * (s + dash)
        dark_draw.line([(x0, y0), (x1, y1)], fill=235, width=width_px)
        hi_draw.line([(x0 + nx * off, y0 + ny * off), (x1 + nx * off, y1 + ny * off)], fill=220, width=width_px)
        s += pitch


def _make_overlay_rgba(delta: np.ndarray, active: np.ndarray, amplitude: float) -> Image.Image:
    """Pack a zero-mean float field into an RGBA overlay layer (neutral=128, transparent outside active)."""
    h, w = delta.shape
    rgba = np.zeros((h, w, 4), dtype=np.uint8)
    clipped = np.clip(delta * amplitude, -98.0, 98.0)
    vals = np.clip(np.rint(128.0 + clipped), 0, 255).astype(np.uint8)
    rgba[active, 0] = vals[active]
    rgba[active, 1] = vals[active]
    rgba[active, 2] = vals[active]
    rgba[active, 3] = 255
    return Image.fromarray(rgba, mode="RGBA")


def _make_tint_alpha_rgba(rgb: tuple[int, int, int], alpha_f: np.ndarray, active: np.ndarray) -> Image.Image:
    """Pack a constant RGB colour with spatially varying alpha (0..1) masked to active."""
    h, w = alpha_f.shape
    rgba = np.zeros((h, w, 4), dtype=np.uint8)
    a = np.clip(np.rint(alpha_f * 255.0), 0, 255).astype(np.uint8)
    a[~active] = 0
    nz = a > 0
    rgba[nz, 0] = rgb[0]
    rgba[nz, 1] = rgb[1]
    rgba[nz, 2] = rgb[2]
    rgba[nz, 3] = a[nz]
    return Image.fromarray(rgba, mode="RGBA")


def synth_fur_overlay(
    shapes: list[dict],
    region_map: np.ndarray,
    shape_map: np.ndarray,
    tex_hash: str,
    scale: int,
) -> Image.Image:
    """Directional band-limited Lombax fur tufts and fine strands aligned per UV island."""
    h, w = region_map.shape
    unit = min(w, h) / 1024.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    field = np.zeros((h, w), dtype=np.float32)

    for idx, shape in enumerate(shapes):
        if int(shape["region"]) != 1:
            continue
        smask = shape_map == idx
        if not np.any(smask):
            continue
        angle = float(shape.get("flow_deg", 90.0))
        strength = float(shape.get("strength", 0.90))
        s_base = _seed_from(tex_hash, "fur", shape.get("name", str(idx)))

        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        sub_x = xx[y0:y1, x0:x1]
        sub_y = yy[y0:y1, x0:x1]
        sub_m = smask[y0:y1, x0:x1]

        # Macro painterly Lombax fur locks (survive mip 1..2 at normal gameplay distance).
        tufts = _fbm_aniso(
            sub_x, sub_y, angle,
            scale_along=58.0 * unit,
            scale_across=13.0 * unit,
            seed=s_base,
            warp_amp=12.0 * unit,
            warp_scale=54.0 * unit,
        )
        # Fine directional fur strands nested inside the macro locks (crisp up close).
        strands = _fbm_aniso(
            sub_x, sub_y, angle + 2.5,
            scale_along=26.0 * unit,
            scale_across=5.4 * unit,
            seed=s_base ^ 0x1F2E3D4C,
            warp_amp=6.5 * unit,
            warp_scale=34.0 * unit,
        )
        # Subtle tuft clustering envelope.
        envelope = 0.72 + 0.28 * _fbm_aniso(
            sub_x, sub_y, angle,
            scale_along=84.0 * unit,
            scale_across=32.0 * unit,
            seed=s_base ^ 0x77119933,
        )
        combined = (0.62 * tufts + 0.38 * strands) * envelope
        combined = _normalize_in_mask(combined, sub_m) * strength
        field[y0:y1, x0:x1][sub_m] = combined[sub_m]

    active = region_map == 1
    return _make_overlay_rgba(field, active, amplitude=46.0)


def synth_cloth_layers(
    shapes: list[dict],
    region_map: np.ndarray,
    shape_map: np.ndarray,
    tex_hash: str,
    scale: int,
) -> list[tuple[str, str, float, int, Image.Image]]:
    """Diagonal canvas twill weave, soft cloth drape folds, and utility stitched seams."""
    h, w = region_map.shape
    active = region_map == 2
    if not np.any(active):
        return []

    unit = min(w, h) / 512.0  # Trousers are 128x128 -> 512x512 at scale 4.
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    seed = _seed_from(tex_hash, "cloth")

    # Band-limited 2/2 canvas twill weave (period ~6.0 px at 512px: crisp up close, mip-safe).
    period = max(3.2, 6.0 * unit)
    warp = np.cos(2.0 * math.pi * xx / period)
    weft = np.cos(2.0 * math.pi * yy / period)
    twill = np.cos(2.0 * math.pi * (xx + yy) / (period * 1.5))

    slub = 0.75 + 0.25 * _value_noise(xx / (20.0 * unit), yy / (20.0 * unit), 32, 32, seed ^ 0x11)
    weave = (0.38 * warp + 0.32 * weft + 0.38 * twill) * slub

    # Soft utility cloth folds running along the trouser leg (U is vertical along leg on tex 1).
    folds = _fbm_aniso(
        xx, yy, angle_deg=6.0,
        scale_along=72.0 * unit,
        scale_across=26.0 * unit,
        seed=seed ^ 0x4455,
        warp_amp=12.0 * unit,
        warp_scale=52.0 * unit,
    )
    combined = _normalize_in_mask(0.58 * weave + 0.52 * folds, active)
    weave_img = _make_overlay_rgba(combined, active, amplitude=44.0)

    inset = max(3, int(round(8.0 * unit)))
    pitch = max(6.0, 12.0 * unit)
    dash = max(3.0, 6.5 * unit)
    sw = max(1, int(round(2.0 * unit)))
    dark_a, hi_a, _ = _draw_stitched_contours(
        shapes, w, h, target_region=2,
        inset_px=inset,
        pitch_px=pitch,
        dash_px=dash,
        groove_width=max(1.2, 2.2 * unit),
        stitch_width=float(sw),
    )

    # Utility side-seam stitching along the trouser mid-leg (V=0.445) and ankle cuff hem.
    seam_img = Image.fromarray(np.clip(np.rint(dark_a * 255.0), 0, 255).astype(np.uint8), mode="L")
    sdraw = ImageDraw.Draw(seam_img)
    hi_img = Image.fromarray(np.clip(np.rint(hi_a * 255.0), 0, 255).astype(np.uint8), mode="L")
    hdraw = ImageDraw.Draw(hi_img)
    y_line = 0.445 * h
    _draw_dashed_segment(sdraw, hdraw, (0.04 * w, y_line), (0.94 * w, y_line), pitch, dash, sw)
    blur_r = max(0.45, w / 850.0)
    dark_a = np.asarray(seam_img.filter(ImageFilter.GaussianBlur(radius=blur_r)), dtype=np.float32) / 255.0
    hi_a = np.asarray(hi_img.filter(ImageFilter.GaussianBlur(radius=blur_r)), dtype=np.float32) / 255.0

    seams_dark = _make_tint_alpha_rgba((24, 24, 22), dark_a, active)
    seams_hi = _make_tint_alpha_rgba((210, 232, 230), hi_a, active)
    return [
        ("cloth_weave.png", "overlay", 0.40, 2, weave_img),
        ("cloth_seams.png", "multiply", 0.38, 2, seams_dark),
        ("cloth_stitch_hi.png", "screen", 0.24, 2, seams_hi),
    ]


def synth_leather_layers(
    shapes: list[dict],
    region_map: np.ndarray,
    shape_map: np.ndarray,
    tex_hash: str,
    scale: int,
) -> list[tuple[str, str, float, int, Image.Image]]:
    """Supple pebbled leather grain, flex creases, saddle stitching, and subtle edge wear."""
    h, w = region_map.shape
    active = region_map == 3
    if not np.any(active):
        return []

    unit = min(w, h) / 1024.0
    grain_unit = max(unit, 0.30)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    seed = _seed_from(tex_hash, "leather")

    # Pebbled leather grain (larger mip-safe pebble domes + softer secondary undulation).
    p1 = 10.5 * grain_unit
    n1 = _value_noise(xx / p1, yy / p1, max(16, int(round(w / p1))), max(16, int(round(h / p1))), seed)
    p2 = 20.0 * grain_unit
    n2 = _value_noise(xx / p2, yy / p2, max(12, int(round(w / p2))), max(12, int(round(h / p2))), seed ^ 0xA1B2)
    pebble = (1.0 - np.abs(n1)) * 0.68 + (1.0 - np.abs(n2)) * 0.32
    pebble = _normalize_in_mask(pebble, active)

    # Gentle directional flex creases across gloves, harness straps, belt, and cap.
    creases = np.zeros((h, w), dtype=np.float32)
    for idx, shape in enumerate(shapes):
        if int(shape["region"]) != 3:
            continue
        smask = shape_map == idx
        if not np.any(smask):
            continue
        angle = float(shape.get("flow_deg", 0.0)) + 90.0
        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        c = _fbm_aniso(
            xx[y0:y1, x0:x1], yy[y0:y1, x0:x1], angle,
            scale_along=52.0 * grain_unit,
            scale_across=17.0 * grain_unit,
            seed=_seed_from(tex_hash, "leather_crease", shape.get("name", str(idx))),
            warp_amp=7.0 * grain_unit,
            warp_scale=36.0 * grain_unit,
        )
        c = _normalize_in_mask(c, smask[y0:y1, x0:x1])
        creases[y0:y1, x0:x1][smask[y0:y1, x0:x1]] = c[smask[y0:y1, x0:x1]]

    grain_field = _normalize_in_mask(0.72 * pebble + 0.45 * creases, active)
    grain_img = _make_overlay_rgba(grain_field, active, amplitude=50.0)

    seam_unit = max(unit, 0.36)
    pitch = max(6.0, 14.0 * seam_unit)
    dash = max(3.0, 7.5 * seam_unit)
    sw = max(1, int(round(2.3 * seam_unit)))
    dark_a, hi_a, wear_a = _draw_stitched_contours(
        shapes, w, h, target_region=3,
        inset_px=max(2, int(round(7.5 * seam_unit))),
        pitch_px=pitch,
        dash_px=dash,
        groove_width=max(1.2, 2.5 * seam_unit),
        stitch_width=float(sw),
        edge_wear_width=max(1.5, 4.0 * seam_unit),
    )

    # Add gauntlet wrist-cuff stitched seams on body texture (glove_top / glove_palm).
    shape_names = {s.get("name") for s in shapes}
    if "glove_top" in shape_names or "glove_palm" in shape_names:
        seam_img = Image.fromarray(np.clip(np.rint(dark_a * 255.0), 0, 255).astype(np.uint8), mode="L")
        sdraw = ImageDraw.Draw(seam_img)
        hi_img = Image.fromarray(np.clip(np.rint(hi_a * 255.0), 0, 255).astype(np.uint8), mode="L")
        hdraw = ImageDraw.Draw(hi_img)
        if "glove_top" in shape_names:
            _draw_dashed_segment(sdraw, hdraw, (0.495 * w, 0.145 * h), (0.635 * w, 0.145 * h), pitch, dash, sw)
        if "glove_palm" in shape_names:
            _draw_dashed_segment(sdraw, hdraw, (0.448 * w, 0.568 * h), (0.592 * w, 0.568 * h), pitch, dash, sw)
        blur_r = max(0.45, w / 1200.0)
        dark_a = np.asarray(seam_img.filter(ImageFilter.GaussianBlur(radius=blur_r)), dtype=np.float32) / 255.0
        hi_a = np.asarray(hi_img.filter(ImageFilter.GaussianBlur(radius=blur_r)), dtype=np.float32) / 255.0

    # Combine warm saddle-stitch catchlights and gentle edge-wear sheen into one screen layer.
    combined_hi = np.clip(hi_a * 0.90 + wear_a * 0.32, 0.0, 1.0)
    seams_dark = _make_tint_alpha_rgba((26, 15, 8), dark_a, active)
    seams_hi = _make_tint_alpha_rgba((245, 208, 155), combined_hi, active)
    return [
        ("leather_grain.png", "overlay", 0.48, 3, grain_img),
        ("leather_seams.png", "multiply", 0.44, 3, seams_dark),
        ("leather_stitch_hi.png", "screen", 0.34, 3, seams_hi),
    ]


def synth_metal_layers(
    shapes: list[dict],
    region_map: np.ndarray,
    shape_map: np.ndarray,
    tex_hash: str,
    scale: int,
) -> list[tuple[str, str, float, int, Image.Image]]:
    """Brushed metal grain, crisp bevel catchlight, and fine wear scratches."""
    h, w = region_map.shape
    active = region_map == 4
    if not np.any(active):
        return []

    unit = min(w, h) / 1024.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    brush_field = np.zeros((h, w), dtype=np.float32)
    scratch_img = Image.new("L", (w, h), 0)
    sdraw = ImageDraw.Draw(scratch_img)

    for idx, shape in enumerate(shapes):
        if int(shape["region"]) != 4:
            continue
        smask = shape_map == idx
        if not np.any(smask):
            continue
        angle = float(shape.get("flow_deg", 0.0))
        s_base = _seed_from(tex_hash, "metal", shape.get("name", str(idx)))
        ys, xs = np.where(smask)
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        b = _fbm_aniso(
            xx[y0:y1, x0:x1], yy[y0:y1, x0:x1], angle,
            scale_along=32.0 * unit,
            scale_across=3.5 * unit,
            seed=s_base,
        )
        b = _normalize_in_mask(b, smask[y0:y1, x0:x1])
        brush_field[y0:y1, x0:x1][smask[y0:y1, x0:x1]] = b[smask[y0:y1, x0:x1]]

        rng = np.random.default_rng(s_base ^ 0xC0FFEE)
        for _ in range(16):
            cx = float(rng.uniform(x0, x1))
            cy = float(rng.uniform(y0, y1))
            ang = float(rng.uniform(0, math.pi))
            length = float(rng.uniform(10.0, 30.0)) * max(unit, 0.5)
            dx, dy = math.cos(ang) * length * 0.5, math.sin(ang) * length * 0.5
            sdraw.line(
                [(cx - dx, cy - dy), (cx + dx, cy + dy)],
                fill=int(rng.integers(140, 235)),
                width=max(1, int(round(1.4 * unit))),
            )

        poly = [(float(u) * w, float(v) * h) for u, v in shape["polygon"]]
        poly.append(poly[0])
        sdraw.line(poly, fill=215, width=max(1, int(round(3.0 * unit))))

    scratch_img = scratch_img.filter(ImageFilter.GaussianBlur(radius=max(0.45, 0.7 * unit)))
    scratch_a = np.asarray(scratch_img, dtype=np.float32) / 255.0

    brush_img = _make_overlay_rgba(brush_field, active, amplitude=54.0)
    scratches_hi = _make_tint_alpha_rgba((245, 248, 255), scratch_a, active)
    return [
        ("metal_brush.png", "overlay", 0.48, 4, brush_img),
        ("metal_scratches.png", "screen", 0.38, 4, scratches_hi),
    ]


def synth_pad_layers(
    shapes: list[dict],
    region_map: np.ndarray,
    shape_map: np.ndarray,
    tex_hash: str,
    scale: int,
) -> list[tuple[str, str, float, int, Image.Image]]:
    """Fine matte skin/pad stipple for Ratchet's nose tip and bare foot soles."""
    h, w = region_map.shape
    active = region_map == 5
    if not np.any(active):
        return []

    unit = min(w, h) / 1024.0
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    seed = _seed_from(tex_hash, "pad")

    p1 = max(2.8, 5.5 * unit)
    p2 = max(5.5, 11.0 * unit)
    n1 = _value_noise(xx / p1, yy / p1, max(16, int(round(w / p1))), max(16, int(round(h / p1))), seed)
    n2 = _value_noise(xx / p2, yy / p2, max(12, int(round(w / p2))), max(12, int(round(h / p2))), seed ^ 0x2233)
    stipple = _normalize_in_mask(0.65 * (1.0 - np.abs(n1)) + 0.35 * n2, active)
    grain_img = _make_overlay_rgba(stipple, active, amplitude=38.0)
    return [
        ("pad_grain.png", "overlay", 0.30, 5, grain_img),
    ]


def generate_texture_assets(
    spec: dict,
    tex_hash: str,
    out_dir: Path,
    scale: int | None = None,
) -> dict:
    """Generate mask and all applicable detail layers for one texture into out_dir.

    Returns metadata describing the generated mask and ordered layer specs for make_layers.py.
    """
    entry = spec["textures"][tex_hash]
    bw, bh = entry["base_size"]
    sc = int(scale if scale is not None else entry.get("default_scale", 4))
    width, height = bw * sc, bh * sc
    label = entry.get("label", tex_hash)

    region_map, shape_map = rasterise_shapes(
        entry["shapes"],
        width,
        height,
        pad_uv=float(entry.get("pad_uv", 0.0)),
    )
    validate_mask(region_map, spec)

    out_dir.mkdir(parents=True, exist_ok=True)
    mask_name = f"{label}_mask.png"
    mask_to_rgba(region_map).save(out_dir / mask_name, compress_level=6)

    layer_specs: list[dict] = []

    # 1. Fur (region 1)
    if np.any(region_map == 1):
        fur_img = synth_fur_overlay(entry["shapes"], region_map, shape_map, tex_hash, sc)
        fname = f"{label}_fur_strands.png"
        fur_img.save(out_dir / fname, compress_level=6)
        layer_specs.append({"file": fname, "blend": "overlay", "opacity": 0.44, "region": 1})

    # 2. Cloth (region 2)
    for suffix, blend, opacity, region, img in synth_cloth_layers(entry["shapes"], region_map, shape_map, tex_hash, sc):
        fname = f"{label}_{suffix}"
        img.save(out_dir / fname, compress_level=6)
        layer_specs.append({"file": fname, "blend": blend, "opacity": opacity, "region": region})

    # 3. Leather (region 3)
    for suffix, blend, opacity, region, img in synth_leather_layers(entry["shapes"], region_map, shape_map, tex_hash, sc):
        fname = f"{label}_{suffix}"
        img.save(out_dir / fname, compress_level=6)
        layer_specs.append({"file": fname, "blend": blend, "opacity": opacity, "region": region})

    # 4. Metal (region 4)
    for suffix, blend, opacity, region, img in synth_metal_layers(entry["shapes"], region_map, shape_map, tex_hash, sc):
        fname = f"{label}_{suffix}"
        img.save(out_dir / fname, compress_level=6)
        layer_specs.append({"file": fname, "blend": blend, "opacity": opacity, "region": region})

    # 5. Matte nose / paw pads (region 5)
    for suffix, blend, opacity, region, img in synth_pad_layers(entry["shapes"], region_map, shape_map, tex_hash, sc):
        fname = f"{label}_{suffix}"
        img.save(out_dir / fname, compress_level=6)
        layer_specs.append({"file": fname, "blend": blend, "opacity": opacity, "region": region})

    return {
        "texture": tex_hash,
        "label": label,
        "base_size": (bw, bh),
        "scale": sc,
        "mask": mask_name,
        "layers": layer_specs,
    }
