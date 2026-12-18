#!/usr/bin/env python3
"""Thin RAC1 .mrpm UV geometry extractor for the engine's detail_uv_helper.py.

Reads ONLY UV coordinates, triangle strips/kicks, and texture dimensions from
RAC1 .mrpm moby model files (never reads texture pixels or .mrpt data). Exports
plain UV triangles per texture and optionally delegates directly to the engine's
`tools/skin/detail_uv_helper.py` to print starter polygons, render wireframe
plots, and check detail-layer specs for overlapping shapes or uncovered triangles.

Requires Python 3 (and numpy + Pillow when invoking detail_uv_helper.py).
"""
from __future__ import annotations

import argparse
import json
import os
import struct
import sys
from pathlib import Path
from typing import Any


MRPM_MAGIC = 0x4D50524D  # "MRPM"
MRPM_VERSION = 1


class _BinReader:
    def __init__(self, data: bytes):
        self.data = data
        self.off = 0

    def unpack(self, fmt: str) -> tuple[Any, ...]:
        sz = struct.calcsize(fmt)
        if self.off + sz > len(self.data):
            raise ValueError(f"unexpected EOF at offset {self.off} (need {sz} bytes)")
        vals = struct.unpack_from(fmt, self.data, self.off)
        self.off += sz
        return vals

    def u8(self) -> int:
        return self.unpack("<B")[0]

    def i8(self) -> int:
        return self.unpack("<b")[0]

    def u32(self) -> int:
        return self.unpack("<I")[0]

    def i32(self) -> int:
        return self.unpack("<i")[0]

    def skip(self, n: int) -> None:
        if self.off + n > len(self.data):
            raise ValueError(f"unexpected EOF skipping {n} bytes at {self.off}")
        self.off += n

    def bytes_blob(self) -> bytes:
        n = self.u32()
        if self.off + n > len(self.data):
            raise ValueError(f"unexpected EOF reading {n}-byte blob at {self.off}")
        b = self.data[self.off : self.off + n]
        self.off += n
        return b


def read_mrpm_uv_triangles(path: Path, lod: int = 0) -> dict[str, Any]:
    """Read UV triangles grouped by local texture index from a RAC1 .mrpm file (geometry only)."""
    r = _BinReader(path.read_bytes())
    magic, version = r.unpack("<II")
    if magic != MRPM_MAGIC or version != MRPM_VERSION:
        raise ValueError(f"{path}: not an MRPM v1 file (magic={magic:#x}, version={version})")

    level = r.i32()
    o_class = r.i32()
    _gadget = r.u32()
    _header = r.bytes_blob()
    r.skip(2 + 2 + 2 + 2)  # lod_count[2], shadow_count/first, joints_hi/lo, tint_first[2]
    r.skip(4 + 16)         # scale, bsphere[4]
    r.skip(16)             # texture_remap[16]
    _joint_count = r.u32()
    n_inv = r.u32()
    r.skip(n_inv * 64)
    n_jb = r.u32()
    r.skip(n_jb * 16)

    n_packets = r.u32()
    tris_by_local: dict[int, list[list[list[float]]]] = {}
    size_by_local: dict[int, tuple[int, int]] = {}
    level_tex_by_local: dict[int, int] = {}
    # Texture state persists across packets within the same LOD (matches mrp_moby_renderer.cpp).
    cur_local = -1

    def wrap_tri(a: tuple[float, float], b: tuple[float, float], c: tuple[float, float]) -> list[list[float]]:
        cu = (a[0] + b[0] + c[0]) / 3.0
        cv = (a[1] + b[1] + c[1]) / 3.0
        du = float(int(cu // 1.0))
        dv = float(int(cv // 1.0))
        out = []
        for u, v in (a, b, c):
            out.append([min(1.0, max(0.0, u - du)), min(1.0, max(0.0, v - dv))])
        return out

    for _pi in range(n_packets):
        p_lod = r.u8()
        _idx_in_lod = r.u8()
        r.skip(16)  # entry
        _vif = r.bytes_blob()
        _vdata = r.bytes_blob()
        _n_slots = r.u32()

        n_uv = r.u32()
        uvs: list[tuple[float, float]] = []
        for _ in range(n_uv):
            su, sv = r.unpack("<hh")
            uvs.append((su / 4096.0, sv / 4096.0))

        r.skip(4)  # index_header
        n_indices = r.u32()
        r.skip(n_indices)

        n_tex = r.u32()
        tex_prims: list[dict[str, Any]] = []
        for _ in range(n_tex):
            r.skip(32)  # file[4] u64
            r.skip(4)   # reg[4] u8
            _next_secret = r.i8()
            local_tex = r.i32()
            level_tex = r.i32()
            r.skip(32)  # gs[4] u64
            _gs_known = r.u8()
            tex_entry = r.unpack("<16B")
            has_entry = r.u8() != 0
            w = tex_entry[4] | (tex_entry[5] << 8) if has_entry else 0
            h = tex_entry[6] | (tex_entry[7] << 8) if has_entry else 0
            tex_prims.append({"local_texture": local_tex, "texture": level_tex, "size": (w, h)})
            if local_tex >= 0:
                if w > 0 and h > 0 and local_tex not in size_by_local:
                    size_by_local[local_tex] = (w, h)
                if level_tex >= 0 and local_tex not in level_tex_by_local:
                    level_tex_by_local[local_tex] = level_tex

        n_strip = r.u32()
        strip: list[tuple[int, bool, int]] = []
        for _ in range(n_strip):
            slot = r.u8()
            adc = r.u8() != 0
            tprim = r.unpack("<h")[0]
            strip.append((slot, adc, tprim))

        n_kicks = r.u32()
        kicks: list[tuple[int, int, bool, int]] = []
        for _ in range(n_kicks):
            kind, _pos, _posq, _col, uv_slot, _uvq, _uvq2, adc_b, tprim = r.unpack("<BBBBBBBBh")
            kicks.append((kind, uv_slot, adc_b != 0, tprim))

        n_kicks_clip = r.u32()
        r.skip(n_kicks_clip * 10)
        _kicks_ok = r.u8()
        note_len = r.u32()
        r.skip(note_len)
        r.skip(2 + 2 + 2 + 4 + 4)  # vif_*_addr, vif_tex_off, stale_matrix_reads
        n_mt = r.u32()
        r.skip(n_mt * 2)
        n_verts = r.u32()
        # SkinVertex serialized layout: kind(1)+joint(1)+cache(2)+src(3)+weight(3)+store(1)+blend_store(1)+normal(2)+pos(6)+rgba(4)+raw(16) = 40
        r.skip(n_verts * 40)
        n_dup = r.u32()
        r.skip(n_dup * 10)  # uint16 duplicate + int32[2] duplicate_source

        if p_lod != lod:
            continue

        # Prefer decoded kicks when present (exact VU1 pipeline UV attribution), else fall back to strip.
        ring: list[tuple[float, float]] = []

        def emit_uv(uv_slot: int, adc: bool) -> None:
            if uv_slot == 0 or uv_slot > len(uvs):
                ring.clear()
                return
            pt = uvs[uv_slot - 1]
            ring.append(pt)
            if len(ring) > 3:
                ring.pop(0)
            if not adc and len(ring) == 3 and cur_local >= 0:
                a, b, c = ring
                tris_by_local.setdefault(cur_local, []).append(wrap_tri(a, b, c))

        if kicks:
            for kind, uv_slot, adc, tprim in kicks:
                if kind == 2:  # KickKind::Texture (does not reset strip)
                    if 0 <= tprim < len(tex_prims):
                        cur_local = tex_prims[tprim]["local_texture"]
                elif kind == 1:  # KickKind::Restart
                    ring.clear()
                else:  # KickKind::Vertex
                    emit_uv(uv_slot, adc)
        else:
            for slot, adc, tprim in strip:
                if tprim >= 0:
                    if tprim < len(tex_prims):
                        cur_local = tex_prims[tprim]["local_texture"]
                    ring.clear()
                emit_uv(slot, adc)

    return {
        "level": level,
        "o_class": o_class,
        "tris_by_local": tris_by_local,
        "size_by_local": size_by_local,
        "level_tex_by_local": level_tex_by_local,
    }


def _find_engine_skin_tools(engine_dir: Path | None) -> Path:
    candidates: list[Path] = []
    if engine_dir is not None:
        candidates.append(engine_dir / "tools" / "skin")
    env_engine = os.environ.get("RAC_ENGINE_DIR")
    if env_engine:
        candidates.append(Path(env_engine) / "tools" / "skin")
    repo_root = Path(__file__).resolve().parents[2]
    candidates.append(repo_root / "engine" / "tools" / "skin")
    for c in candidates:
        if (c / "detail_uv_helper.py").is_file():
            return c
    raise SystemExit("could not locate engine tools/skin/detail_uv_helper.py (pass --engine or set RAC_ENGINE_DIR)")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(
        description="Extract UV triangles from RAC1 .mrpm model(s) (geometry only) and run engine detail_uv_helper."
    )
    ap.add_argument("--mrpm", required=True, type=Path, help="Path to RAC1 .mrpm model file")
    ap.add_argument("--lod", type=int, default=0, help="LOD to inspect (default 0 = high)")
    ap.add_argument(
        "--hash-map",
        action="append",
        default=[],
        help="Optional mapping local_index=16hexhash (repeatable) to match a spec's texture keys",
    )
    ap.add_argument("--out-uv", type=Path, default=None, help="Optional path to write plain UV triangles JSON")
    ap.add_argument("--engine", type=Path, default=None, help="Path to engine checkout with detail_uv_helper.py")
    ap.add_argument("--out-plots", type=Path, default=None, help="Directory to write geometry-only wireframe PNG plots")
    ap.add_argument("--print-starters", action="store_true", help="Print simplified starter polygons per texture")
    ap.add_argument("--check-spec", type=Path, default=None, help="Detail-layer JSON spec to check for overlaps and uncovered triangles")
    ap.add_argument("--outline-mode", choices=("hull", "contour"), default="hull", help="Starter outline mode: 'hull' or non-convex 'contour'")
    ap.add_argument("--dump-dir", type=Path, default=None, help="Optional local texture dump directory for alignment inspection plots")
    ap.add_argument("--out-inspect", type=Path, default=None, help="Optional local directory for side-by-side mask alignment PNGs")
    ap.add_argument("--allow-nested", action="store_true", help="With --strict, allow nested sub-region overlaps")
    ap.add_argument("--strict", action="store_true", help="Exit non-zero if overlaps or uncovered triangles are found")
    args = ap.parse_args(argv)

    hash_map: dict[int, str] = {}
    for entry in args.hash_map:
        if "=" not in entry:
            raise SystemExit(f"bad --hash-map '{entry}' (expected local_index=hash)")
        k_str, h_str = entry.split("=", 1)
        hash_map[int(k_str)] = h_str.strip().lower()

    info = read_mrpm_uv_triangles(args.mrpm, lod=args.lod)
    textures_doc: dict[str, Any] = {}
    for local_idx in sorted(info["tris_by_local"]):
        key = hash_map.get(local_idx, f"local_{local_idx}")
        w, h = info["size_by_local"].get(local_idx, (0, 0))
        textures_doc[key] = {
            "local_texture": local_idx,
            "level_texture": info["level_tex_by_local"].get(local_idx, -1),
            "base_size": [w, h],
            "triangles": info["tris_by_local"][local_idx],
        }

    uv_doc = {
        "model": f"class_{info['o_class']}_level_{info['level']}",
        "textures": textures_doc,
    }

    if args.out_uv is not None:
        args.out_uv.parent.mkdir(parents=True, exist_ok=True)
        args.out_uv.write_text(json.dumps(uv_doc), encoding="utf-8")
        print(f"[extract-uv] wrote {args.out_uv} ({len(textures_doc)} texture(s))")

    if args.out_plots is not None or args.print_starters or args.check_spec is not None or args.out_uv is None:
        skin_dir = _find_engine_skin_tools(args.engine)
        sys.path.insert(0, str(skin_dir))
        import detail_uv_helper  # type: ignore

        import tempfile
        if args.out_uv is not None:
            uv_path = args.out_uv
            tmp_ctx = None
        else:
            tmp_ctx = tempfile.TemporaryDirectory()
            uv_path = Path(tmp_ctx.name) / "uv.json"
            uv_path.write_text(json.dumps(uv_doc), encoding="utf-8")
        try:
            helper_args = ["--uv", str(uv_path)]
            if args.out_plots is not None:
                helper_args += ["--out-plots", str(args.out_plots)]
            if args.print_starters:
                helper_args.append("--print-starters")
            if args.check_spec is not None:
                helper_args += ["--check-spec", str(args.check_spec)]
            if args.outline_mode != "hull":
                helper_args += ["--outline-mode", args.outline_mode]
            if args.dump_dir is not None:
                helper_args += ["--dump-dir", str(args.dump_dir)]
            if args.out_inspect is not None:
                helper_args += ["--out-inspect", str(args.out_inspect)]
            if args.allow_nested:
                helper_args.append("--allow-nested")
            if args.strict:
                helper_args.append("--strict")
            return detail_uv_helper.main(helper_args)
        finally:
            if tmp_ctx is not None:
                tmp_ctx.cleanup()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
