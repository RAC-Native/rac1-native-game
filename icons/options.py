"""Regenerate the single-channel option atlas from the 8 by 4 SVG grid."""
from io import BytesIO
from pathlib import Path
import sys
import cairocffi as cairo
import cairosvg

base = Path(__file__).parent
png = cairosvg.svg2png(url=str(base / 'options.svg'))
surface = cairo.ImageSurface.create_from_png(BytesIO(png))
alpha = bytes(((p >> 24) + 1) // 2 for p in memoryview(surface.get_data()).cast('I'))
assert len(alpha) == 1024 * 512
path = base / 'options.alpha'
if '--check' in sys.argv:
    if path.read_bytes() != alpha:
        sys.exit('Stale Options atlas')
else:
    path.write_bytes(alpha)
