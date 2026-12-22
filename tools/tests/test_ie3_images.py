"""Tests of tools/ie3_images.py on a synthetic font, synthetic pictures and a synthetic cartridge (no game data)."""

from __future__ import annotations

import io
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
import ie3_data as d  # noqa: E402
import ie3_images as im  # noqa: E402
from test_ie3_data import make_b123, make_cartridge, tables  # noqa: E402

CELL_W, CELL_H, BASE = 6, 9, 7
# 5x7 block letters (rows from the cap top), drawn at row 1 of the cell
LETTERS = {
    "H": ["#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    "A": [".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    "?": [".###.", "#...#", "...#.", "..#..", "..#..", ".....", "..#.."],
    " ": ["....."] * 7,
}


def make_bcfnt() -> bytes:
    """A CFNT with one A4 sheet (32x16, Morton tiles), the letters above, a width table and a scan map."""
    sw, sh, cols, rows = 32, 16, 4, 1
    sheet = bytearray(sw * sh // 2)
    order = list(LETTERS)
    for g, ch in enumerate(order):
        x0, y0 = (g % cols) * (CELL_W + 1) + 1, (g // cols) * (CELL_H + 1) + 1
        for y, row in enumerate(LETTERS[ch]):
            for x, c in enumerate(row):
                if c == "#":
                    px, py = x0 + x, y0 + 1 + y
                    tile = (py // 8) * (sw // 8) + px // 8
                    k = im._MORTON_INDEX[(px % 8, py % 8)]
                    i = tile * 64 + k
                    sheet[i >> 1] |= 0xF << (4 if i & 1 else 0)
    head = 0x14
    finf = head
    tglp = finf + 0x20
    data = tglp + 0x20
    data += -data % 0x80
    cwdh = data + len(sheet)
    cmap = cwdh + 16 + 3 * len(order)
    cmap += -cmap % 4
    out = bytearray(cmap + 20 + 2 + 4 * len(order))
    out[:4] = b"CFNT"
    struct.pack_into("<HH", out, 4, 0xFEFF, head)
    out[finf : finf + 4] = b"FINF"
    struct.pack_into("<IBBH3BBIII", out, finf + 4, 0x20, 1, CELL_H, 0, 0, CELL_W, CELL_W, 1, tglp + 8, cwdh + 8, cmap + 8)
    out[tglp : tglp + 4] = b"TGLP"
    struct.pack_into("<IBBBBIHHHHHHI", out, tglp + 4, 0x20, CELL_W, CELL_H, BASE, CELL_W, len(sheet), 1, 0x0B, cols,
                     rows, sw, sh, data)
    out[data : data + len(sheet)] = sheet
    out[cwdh : cwdh + 4] = b"CWDH"
    struct.pack_into("<IHHI", out, cwdh + 4, 16 + 3 * len(order), 0, len(order) - 1, 0)
    for g, ch in enumerate(order):
        struct.pack_into("<bBB", out, cwdh + 16 + 3 * g, 0, 5, 6)
    out[cmap : cmap + 4] = b"CMAP"
    struct.pack_into("<IHHHHIH", out, cmap + 4, 22 + 4 * len(order), 0, 0xFFFF, 2, 0, 0, len(order))
    for g, ch in enumerate(sorted(order, key=ord)):
        struct.pack_into("<HH", out, cmap + 22 + 4 * g, ord(ch), order.index(ch))
    return bytes(out)


def make_picture(w: int, h: int, pixels: list[tuple[int, int, int, int]], name: str = "pic.tga") -> bytes:
    """An ARCV holding one CTPK with one RGBA5551 texture."""
    tex = bytearray(w * h * 2)
    t = im.Texture(name, 2, w, h, 0, len(tex))
    im.encode_texture(tex, t, im.Image(w, h, pixels))
    ctpk = bytearray(0x80)
    ctpk[:4] = b"CTPK"
    struct.pack_into("<HHII", ctpk, 4, 1, 1, 0x80, len(tex))
    struct.pack_into("<IIIIHHBB", ctpk, 0x20, 0x44, len(tex), 0, 2, w, h, 1, 2)
    ctpk[0x44 : 0x44 + len(name) + 1] = name.encode() + b"\0"
    ctpk += tex
    arcv = bytearray(0x80)
    arcv[:4] = b"ARCV"
    struct.pack_into("<IIIII", arcv, 4, 1, 0x80 + len(ctpk), 0x80, len(ctpk), 0)
    return bytes(arcv + ctpk)


class Texels(unittest.TestCase):
    def test_formats_round_trip(self) -> None:
        for fmt, p in ((0, (10, 20, 30, 40)), (1, (10, 20, 30, 255)), (2, (255, 0, 132, 255)), (2, (8, 16, 24, 0)),
                       (3, (255, 255, 8, 255)), (4, (17, 34, 51, 68)), (8, (255, 255, 255, 77))):
            with self.subTest(fmt=fmt):
                self.assertEqual(im.decode_texel(fmt, im.encode_texel(fmt, p)), p)
        with self.assertRaises(ValueError):
            im.encode_texel(12, (0, 0, 0, 0))  # ETC1 is not written

    def test_texture_round_trip_through_morton_tiles(self) -> None:
        px = [((x * 8) & 0xF8, (y * 16) & 0xF8, 0x80, 255 if (x + y) % 3 else 0) for y in range(16) for x in range(16)]
        px = [p if p[3] else (0, 0, 0, 0) for p in px]
        b = bytearray(make_picture(16, 16, px))
        t = im.ctpk_textures(bytes(b))[0]
        self.assertEqual((t.name, t.fmt, t.width, t.height), ("pic.tga", 2, 16, 16))
        back = im.decode_texture(bytes(b), t)
        self.assertEqual([p[3] for p in back.px], [p[3] for p in px])
        self.assertEqual(back.get(5, 8)[:3], (41, 132, 132))  # 5-bit colours widen as the GPU does
        with self.assertRaises(ValueError):
            im.encode_texture(b, t, im.Image(8, 8))

    def test_png_round_trip(self) -> None:
        pic = im.Image(3, 2, [(1, 2, 3, 4), (5, 6, 7, 8), (9, 10, 11, 12), (0, 0, 0, 0), (255, 255, 255, 255), (7, 7, 7, 7)])
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "a.png"
            im.write_png(p, pic)
            self.assertEqual(im.read_png(p).px, pic.px)

    def test_not_a_container(self) -> None:
        with self.assertRaises(ValueError):
            im.arcv_files(b"NOPE" + bytes(16))


class Text(unittest.TestCase):
    def setUp(self) -> None:
        self.font = im.Font(make_bcfnt())

    def test_font(self) -> None:
        rows, left, gw, adv = self.font.glyph("H")
        self.assertEqual((left, gw, adv), (0, 5, 6))
        self.assertEqual("".join("#" if a else "." for a in rows[1]), "#...#")
        self.assertIsNone(self.font.glyph("Z"))

    def test_mask_tracking_bold_and_height(self) -> None:
        w, _, ink = im.text_mask(self.font, "HH", bold_x=0, tracking=2)
        self.assertEqual(w, 16)
        self.assertIn((8, 1), ink)  # second H starts after 6 + 2
        _, _, bold = im.text_mask(self.font, "H", bold_x=1)
        self.assertIn((5, 1), bold)
        _, _, tall = im.text_mask(self.font, "H", bold_x=0, tall=9)
        self.assertEqual(max(y for _, y in tall) - min(y for _, y in tall) + 1, 9)
        self.assertIn((2, 6), tall)  # the bar moves down with the rows below the doubled top

    def test_accents_and_unknown_letters(self) -> None:
        _, _, plain = im.text_mask(self.font, "A", bold_x=0)
        _, _, acute = im.text_mask(self.font, "\u00c1", bold_x=0)
        self.assertTrue(plain < acute)
        self.assertTrue(min(y for _, y in acute) < min(y for _, y in plain))
        self.assertEqual(im.text_mask(self.font, "Z", bold_x=0)[2], im.text_mask(self.font, "?", bold_x=0)[2])

    def test_squeeze(self) -> None:
        ink = {(x, 0) for x in range(20)}
        self.assertEqual(max(x for x, _ in im.squeeze(ink, 20, 10)), 9)
        self.assertEqual(im.squeeze(ink, 20, 30), ink)


def picture_of(font: im.Font, kind: str, text: str, w: int, h: int) -> bytes:
    """A picture in the game's style, made with the same drawing code (what the cartridge would hold)."""
    style = im.STYLES[kind]
    fill, edge, shadow = ((240, 8, 8, 255), (248, 248, 248, 255), (160, 160, 160, 255)) if style.shadow else \
        ((248, 248, 248, 255), (0, 0, 0, 255), None)
    look = im.Look(fill, edge, shadow, (4, 1, 4, 1), [])
    pic = im.draw_text(font, text, style, look, w, h, w, (0, 1))
    if style.align == "center":
        pic = im.draw_text(font, text, style, im.Look(fill, edge, shadow, (0, 1, w - 1, 1), []), w, h, w, (0, 1))
    return make_picture(w, h, pic.px)


class Cartridge(unittest.TestCase):
    def setUp(self) -> None:
        font = im.Font(make_bcfnt())
        files = {d.table_path("en", "inazuma3_ogre", n): b for n, b in tables().items()}
        files["font/FONT8.bcfnt"] = files["font/FONT12.bcfnt"] = make_bcfnt()
        for kind, n, text in (("command_technique", 3, "HAH"), ("command_technique_grey", 3, "HAH"),
                              ("vs_school_name", 1, "AH"), ("score_school", 1, "AH"), ("pk_school_name", 1, "AH")):
            files[im.picture_path("en", "inazuma3_ogre", kind, n)] = picture_of(font, kind, text, 64, 32)
        self.rom = make_cartridge({d.ARCHIVE: make_b123(files)})

    def arc(self) -> d.B123:
        return d.B123(d.RomFs(io.BytesIO(self.rom)))

    def test_look_is_read_back(self) -> None:
        pics = im.Pictures(self.arc(), "en", "inazuma3_ogre")
        b = self.arc().read(pics.path("command_technique", 3))
        look = im.read_look(im.decode_texture(b, im.ctpk_textures(b)[0]), im.STYLES["command_technique"])
        self.assertEqual(look.fill[:3], (247, 8, 8))
        self.assertEqual(look.edge[:3], (255, 255, 255))
        self.assertEqual(look.shadow[:3], (165, 165, 165))
        self.assertEqual(look.box[0], 4)

    def test_new_name_keeps_style_and_place(self) -> None:
        pics = im.Pictures(self.arc(), "en", "inazuma3_ogre")
        data, pic = pics.render("command_technique", 3, "HHHH", "HAH")
        t = im.ctpk_textures(data)[0]
        back = im.decode_texture(data, t)
        orig = self.arc().read(pics.path("command_technique", 3))
        style = im.STYLES["command_technique"]
        old = im.read_look(im.decode_texture(orig, im.ctpk_textures(orig)[0]), style)
        new = im.read_look(back, style)
        self.assertEqual(new.box[:2], old.box[:2])  # same left edge and top
        self.assertNotEqual(data, orig)
        # no wider than the widest name of the kind (here the old one: the longer name is narrowed)
        self.assertLessEqual(new.box[2] - new.box[0] + 1, pics.room("command_technique"))
        self.assertEqual({p[:3] for p in back.px if p[3]}, {(247, 8, 8), (255, 255, 255), (165, 165, 165)})
        self.assertEqual(len(data), len(self.arc().read(pics.path("command_technique", 3))))

    def test_short_name_on_the_penalty_screen(self) -> None:
        pics = im.Pictures(self.arc(), "en", "inazuma3_ogre")
        _, pic = pics.render("pk_school_name", 1, "AH HAHAHAHAHAHA", "AH")
        xs = [i % pic.width for i, p in enumerate(pic.px) if p[3]]
        self.assertLessEqual(max(xs) - min(xs) + 1, pics.room("pk_school_name"))

    def test_apply_draws_renamed_techniques_and_teams(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            rom = Path(tmp) / "game.3ds"
            rom.write_bytes(self.rom)
            edits = Path(tmp) / "edits.json"
            edits.write_text(json.dumps({"techniques": [{"id": 3, "name": "AHA"}, {"id": 4, "power": 50}],
                                         "teams": [{"id": 1, "name": "HAH"}]}))
            self.assertEqual(d.main(["apply", str(rom), str(edits), str(Path(tmp) / "mod")]), 0)
            got = sorted(p.relative_to(Path(tmp) / "mod/include").as_posix() for p in (Path(tmp) / "mod/include").rglob("*.arc"))
            self.assertEqual(got, sorted(im.picture_path("en", "inazuma3_ogre", k, n) for k, n in (
                ("command_technique", 3), ("command_technique_grey", 3), ("vs_school_name", 1), ("score_school", 1),
                ("pk_school_name", 1))))
            self.assertEqual(d.main(["apply", str(rom), str(edits), str(Path(tmp) / "bare"), "--no-pictures"]), 0)
            self.assertEqual(list((Path(tmp) / "bare/include").rglob("*.arc")), [])

    def test_command_line_export_import_draw(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            rom = Path(tmp) / "game.3ds"
            rom.write_bytes(self.rom)
            self.assertEqual(im.main(["export", str(rom), str(Path(tmp) / "png"), "--kind", "score_school"]), 0)
            png = Path(tmp) / "png/ie03o_score_school_td001.png"
            self.assertTrue(png.is_file())
            path = im.picture_path("en", "inazuma3_ogre", "score_school", 1)
            self.assertEqual(im.main(["import", str(rom), str(png), path, str(Path(tmp) / "mod")]), 0)
            self.assertEqual((Path(tmp) / "mod/include" / path).read_bytes(), self.arc().read(path))
            self.assertEqual(im.main(["draw", str(rom), "vs_school_name", "1", "HA", str(Path(tmp) / "a.png")]), 0)
            self.assertEqual(im.read_png(Path(tmp) / "a.png").width, 64)


if __name__ == "__main__":
    unittest.main()
