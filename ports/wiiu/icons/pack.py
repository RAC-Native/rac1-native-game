"""Rebuild buttons.abgr and gamepad.abgr, the Wii U pads' buttons and the GamePad (Help > Controls) compiled into the console's build,
after editing an SVG here. Requires CairoSVG.

The format is icons/playstation.abgr's (icons/pack.py): each picture 16 lines high at 8 times that size, 16 or 24 wide, one
after another in the order of wiiu_buttons.h's Picture; the GamePad is one picture, 768 x 400. `pack.py --check` says whether
the files are up to date.
"""
from io import BytesIO
from pathlib import Path
import sys

import cairocffi as cairo
import cairosvg

ROOT = Path(__file__).resolve().parent
SCALE = 8
NAMES = "a b x y l r zl zr stick-l stick-r stick-l-press stick-r-press plus minus dpad".split()
WIDE = ("l", "r", "zl", "zr")


def raster(name, width=None, height=16 * SCALE):
    width = width or (24 if name in WIDE else 16) * SCALE
    png = cairosvg.svg2png(url=str(ROOT / (name + ".svg")), output_width=width, output_height=height)
    surface = cairo.ImageSurface.create_from_png(BytesIO(png))
    assert surface.get_format() == cairo.FORMAT_ARGB32
    # Cairo premultiplies RGB. GS textures have straight RGB and 0x80 opaque.
    data = bytearray()
    for pixel in memoryview(surface.get_data()).cast("I"):
        a = pixel >> 24
        rgb = [(min(255, (((pixel >> shift) & 255) * 255 + a // 2) // max(a, 1))) for shift in (0, 8, 16)]
        data.extend(((a + 1) // 2, *rgb))
    return data


if __name__ == "__main__":
    files = {"buttons.abgr": b"".join(map(raster, NAMES)), "gamepad.abgr": bytes(raster("gamepad", 768, 400))}
    for name, data in files.items():
        if "--check" not in sys.argv:
            (ROOT / name).write_bytes(data)
        elif (ROOT / name).read_bytes() != data:
            sys.exit("Outdated picture of the Wii U's buttons: " + name)
