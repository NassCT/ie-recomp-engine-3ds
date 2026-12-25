"""Tests of tools/ie3_technique.py on synthetic effects, packs and titles (no game data)."""

from __future__ import annotations

import random
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie3_images as im
import ie3_technique as t


def make_effect(name: str, width: int, height: int) -> bytes:
    """A block laid out like a CGFX image texture in RGBA4, its pixels at the end."""
    b = bytearray(0x200)
    o = 0x44
    struct.pack_into("<I", b, o - 4, 0x20000011)
    b[o : o + 4] = b"TXOB"
    struct.pack_into("<I", b, o + 8, 0x180 - (o + 8))
    b[0x180 : 0x180 + len(name)] = name.encode()
    struct.pack_into("<II", b, o + 0x14, height, width)
    struct.pack_into("<I", b, o + 0x30, 4)
    p = o + 0x64
    struct.pack_into("<4I", b, p, height, width, width * height * 2, 0x200 - (p + 12))
    return bytes(b) + bytes(width * height * 2)


class Lz10(unittest.TestCase):
    def test_round_trip(self):
        r = random.Random(1)
        for data in (b"", b"a", b"abc" * 5000, bytes(9000), bytes(r.randrange(4) for _ in range(7000)), r.randbytes(5000)):
            self.assertEqual(t.lz10_decompress(t.lz10_compress(data)), data)

    def test_bad_data(self):
        for data in (b"", b"\x11\x04\0\0", b"\x10\x09\0\0\x00ab", b"\x10\x09\0\0\x80\x00\x05"):
            with self.assertRaises(ValueError):
                t.lz10_decompress(data)


class Pack(unittest.TestCase):
    def test_a_longer_entry_moves_the_next_ones(self):
        pkh = bytearray(b"PackNum".ljust(0x30, b"\0")) + bytes(24)
        pkh, pkb = t.write_pack(bytes(pkh), [(5, b"one"), (9, b"two" * 10)])
        pkh, pkb = t.write_pack(pkh, [(5, b"longer" * 9), (9, b"two" * 10)])
        self.assertEqual(t.read_pack(pkh, pkb), [(5, b"longer" * 9), (9, b"two" * 10)])
        self.assertEqual(struct.unpack_from("<I", pkh, 0x1C)[0], 64)


class Effect(unittest.TestCase):
    def test_a_texture_is_read_and_written_back(self):
        d = bytearray(make_effect("eff104140_02", 16, 8))
        [tex] = t.effect_textures(bytes(d))
        self.assertEqual((t.picture_name(tex), tex.width, tex.height, tex.fmt), ("02", 16, 8, 4))
        new = im.Image(16, 8, [(k % 16 * 17, 0, 255, 255) for k in range(128)])
        im.encode_texture(d, tex, new)
        self.assertEqual(im.decode_texture(bytes(d), tex).px, new.px)

    def test_a_cut_file_gives_no_texture(self):
        self.assertEqual(t.effect_textures(make_effect("a", 16, 8)[:-4]), [])

    def test_paint_keeps_the_shape(self):
        i = im.Image(2, 2, [(0, 0, 0, 255), (255, 255, 255, 128), (9, 9, 9, 0), (128, 128, 128, 255)])
        t.paint(i, (10, 20, 30), (210, 220, 230))
        self.assertEqual(i.px[:3], [(10, 20, 30, 255), (210, 220, 230, 128), (9, 9, 9, 0)])
        self.assertTrue(100 < i.px[3][0] < 120)

    def test_colour_paints_every_effect_that_has_the_picture(self):
        with tempfile.TemporaryDirectory() as tmp:
            for n in "12":
                (Path(tmp) / "effects" / n).mkdir(parents=True)
                im.write_png(Path(tmp) / "effects" / n / "02.png", im.Image(8, 8, [(0, 0, 255, 255)] * 64))
            self.assertEqual(t.main(["colour", tmp, "02", "#102030", "ffffff"]), 0)
            for n in "12":
                self.assertEqual(im.read_png(Path(tmp) / "effects" / n / "02.png").px[0], (16, 32, 48, 255))
            for bad in (["03", "102030", "ffffff"], ["02", "red", "ffffff"]):
                with self.assertRaises(SystemExit):
                    t.main(["colour", tmp, *bad])


class Title(unittest.TestCase):
    def test_a_new_name_is_written_with_known_letters(self):
        def title(rows):
            i = im.Image(64, 16)
            for y, row in enumerate(rows):
                for x, c in enumerate(row):
                    if c == "#":
                        i.put(x + 3, y + 4, (255, 255, 255, 255))
            return i

        # an L, an i with its dot, a T
        titles = [("L i", title(["#.....#", "#......", "##....#"])), ("T", title(["###", ".#.", ".#."]))]
        letters = t.title_letters(titles, "Tilt")
        self.assertEqual(set(letters), {"T", "i"})
        self.assertEqual(len(letters["i"]), 2)
        self.assertIsNone(t.draw_title("Tilt", letters, 64, 16))
        done = t.draw_title("Ti", letters, 64, 16)
        self.assertEqual(sum(p == (255, 255, 255, 255) for p in done.px), 7)
        self.assertIsNone(t.draw_title("Ti" * 20, letters, 64, 16))


if __name__ == "__main__":
    unittest.main()
