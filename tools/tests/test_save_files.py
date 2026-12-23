# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""The project's own save file for Inazuma Eleven 3 (docs/SAVE-FILES.md): the table is up to date and the
Python tool gives every save back byte for byte. Made-up saves only.

IE3_LOCAL_SAVES=<folder> also reads the .dat files of that folder (never in the repository), and
IE3_SAVE_FILE=<test_save_file executable> hands them to the engine's own code.
"""
import json
import os
import random
import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

import ie3_layout
import ie_save


def seal(d: bytearray) -> bytes:
    for name, at, start, end in ie_save.checksums(bool(d[0x25])):
        struct.pack_into("<I", d, at, zlib.crc32(d[start:end]))
    return bytes(d)


def made_up(prestige: int = 77) -> bytes:
    d = bytearray(0x10000)
    d[4:0x14] = b"INAZUMA_ELEVEN3\0"
    d[0x24] = d[0x25] = 1
    struct.pack_into("<I", d, 0x4C, 0x5A68 - 0x40)
    d[0x4C8:0x4C8 + 9] = b"Stra{e\0ld"
    struct.pack_into("<I", d, 0x4E8, prestige)
    d[0x11F8 + 4], d[0x11F8 + 0x4A] = 1, 12
    d[0x0A14] = 0x5A
    return seal(d)


class SaveFiles(unittest.TestCase):
    def test_table_is_up_to_date(self):
        self.assertEqual(ie3_layout.TABLES.read_text(encoding="utf-8"), ie3_layout.tables())

    def test_every_image_comes_back(self):
        rng = random.Random(5)
        images = [bytes(0x10000), b"\xff" * 0x10000, made_up(), rng.randbytes(0x10000),
                  made_up()[:0x50] + rng.randbytes(0x10000 - 0x50)]
        for image in images:
            self.assertEqual(ie_save.decode(json.loads(ie_save.dump(ie_save.encode(image)))), image)

    def test_fields_and_seal(self):
        root = ie_save.encode(made_up())
        self.assertEqual(root["state"]["profile"]["name"], "Stra\u00dfe")
        self.assertEqual(root["state"]["players"][0]["level"], 12)
        root["state"]["profile"]["prestige"] = 1234
        with self.assertRaises(ie_save.SaveError):
            ie_save.decode(root)
        self.assertEqual(ie_save.compose(root, keep_wrong=False), made_up(1234))

    def test_command_line(self):
        with tempfile.TemporaryDirectory() as folder:
            dat, ours, back = (Path(folder) / n for n in ("ina3O_save.dat", "a.iesave", "back.dat"))
            dat.write_bytes(made_up())
            self.assertEqual(ie_save.main(["import", str(dat), str(ours)]), 0)
            self.assertEqual(ie_save.main(["check", str(ours)]), 0)
            self.assertEqual(ie_save.main(["export", str(ours), str(back)]), 0)
            self.assertEqual(back.read_bytes(), made_up())

    @unittest.skipUnless(os.environ.get("IE3_LOCAL_SAVES"), "no local saves")
    def test_local_saves(self):
        saves = sorted(Path(os.environ["IE3_LOCAL_SAVES"]).rglob("*.dat"))
        for save in saves:
            image = save.read_bytes()
            self.assertEqual(ie_save.decode(json.loads(ie_save.dump(ie_save.encode(image)))), image)
        if engine := os.environ.get("IE3_SAVE_FILE"):
            with tempfile.TemporaryDirectory() as folder:
                subprocess.run([engine, str(Path(folder) / "t"), *map(str, saves)], check=True)


if __name__ == "__main__":
    unittest.main()
