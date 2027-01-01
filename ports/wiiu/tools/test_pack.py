"""Small synthetic pack checks. No extracted game or third-party artwork required."""
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

from PIL import Image

import pack


class PackTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def picture(self, name, size, alpha):
        path = self.root / (name + '.png')
        Image.new('RGBA', size, (100, 80, 60, alpha)).save(path)
        return path

    def test_budget(self):
        small = self.picture('small', (128, 64), 128)
        large = self.picture('large', (1024, 512), 60)
        images = {(2, small): [(0, 0, 32, 16)], (2, large): [(1, 0, 256, 128)]}
        limit = pack.cost(128, 64, True, True) + pack.cost(256, 128, False, True)
        with patch.object(pack, 'BUDGET', limit):
            sizes, total = pack.fit(images)
        self.assertEqual(total, limit)
        self.assertEqual(sizes, {(2, small): (128, 64, True), (2, large): (256, 128, False)})

    def test_alpha_and_padding(self):
        path = self.picture('fade', (32, 8), 60)
        for group, alpha in [(2, 120), (3, 60), (4, 60)]:
            levels = pack.encode(path, group, 32, 8, False)
            self.assertEqual(len(levels), 6)
            for level in levels:
                self.assertEqual(len(level), 1024)
                self.assertEqual(level[:2], bytes([alpha, alpha]))

    def test_partial_block(self):
        im = Image.new('RGBA', (2, 1), (255, 0, 0, 0))
        im.putpixel((1, 0), (0, 0, 255, 128))
        block = pack.tiled(im, False)
        indices = int.from_bytes(block[2:8], 'little')
        self.assertNotEqual(indices & 7, (indices >> 3) & 7)
        self.assertEqual(indices & 7, (indices >> 6) & 7)

    def test_tile_order(self):
        im = Image.new('RGBA', (64, 32))
        for y in range(8):
            for x in range(16):
                im.paste((0, 0, 0, y*16+x), (x*4, y*4, x*4+4, y*4+4))
        data = pack.tiled(im, False)
        self.assertEqual(list(data[:128:16]), [0, 16, 1, 17, 2, 18, 3, 19])
        self.assertEqual(list(data[128:192:16]), [4, 20, 5, 21])
        self.assertEqual(list(pack.TILE_ORDER[True][:12]), [0, 1, 8, 9, 2, 3, 10, 11, 4, 5, 12, 13])
        self.assertEqual(data[1024], 8)

    def test_no_padding_layers(self):
        images = {(2, self.picture(str(i), (64, 64), 128)): [(0, i, 16, 16)] for i in range(7)}
        pack.write_level(self.root, 'SCUS-97199', 3, images, *pack.fit(images))
        data = (self.root / 'level3.tp').read_bytes()
        self.assertEqual(struct.unpack_from('>2I', data, 20), (3, 7))
        self.assertEqual([struct.unpack_from('>I', data, 48+24*i)[0] for i in range(3)], [4, 2, 1])

    def test_aliases_and_resume(self):
        path = self.picture('flat', (32, 32), 128)
        images = {(2, path): [(0, 3, 8, 8), (1, 7, 8, 8)], (3, path): [(3, 0, 8, 8)]}
        args = self.root, 'SCUS-97199', 3, images, *pack.fit(images)
        pack.write_level(*args)
        target = self.root / 'level3.tp'
        data = target.read_bytes()
        self.assertEqual(struct.unpack_from('>4I', data, 16), (3, 2, 3, len(data)-32-5*24))
        with patch.object(pack, 'encode', side_effect=AssertionError):
            pack.write_level(*args)
        target.write_bytes(data[:-1])
        pack.write_level(*args)
        self.assertEqual(target.read_bytes(), data)


if __name__ == '__main__':
    unittest.main()
