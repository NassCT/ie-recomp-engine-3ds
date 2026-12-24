"""Tests of tools/ie3_data.py on synthetic tables and a synthetic cartridge (no game data)."""

from __future__ import annotations

import io
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ie3_data as d  # noqa: E402


def make_b123(files: dict[str, bytes]) -> bytes:
    """A small B123 archive: one directory per distinct folder, laid out as the game's."""
    dirs: dict[str, list[tuple[str, bytes]]] = {}
    for path, data in files.items():
        folder, _, name = path.rpartition("/")
        dirs.setdefault(folder + "/" if folder else "", []).append((name, data))
    names = bytearray()
    dir_tab = bytearray()
    file_tab = bytearray()
    blob = bytearray()
    first = 0
    for folder, entries in dirs.items():
        own = len(names)
        names += folder.encode() + b"\0"
        fstart = len(names)
        dir_tab += struct.pack("<IHHIIII", 0, len(entries), 0, fstart, first, 0, own)
        for name, data in entries:
            noff = len(names) - fstart
            names += name.encode() + b"\0"
            file_tab += struct.pack("<IIII", 0, noff, len(blob), len(data))
            blob += data + bytes(-len(data) % 16)
        first += len(entries)
    dirs_off = 0x48
    files_off = dirs_off + len(dir_tab)
    names_off = files_off + len(file_tab)
    data_off = names_off + len(names)
    head = bytearray(0x48)
    head[:4] = b"B123"
    struct.pack_into("<IIIII", head, 4, dirs_off, 0, files_off, names_off, data_off)
    struct.pack_into("<HH", head, 0x18, len(dirs), 0)
    struct.pack_into("<I", head, 0x1C, len(file_tab) // 16)
    return bytes(head + dir_tab + file_tab + names + blob)


def make_cartridge(romfs_files: dict[str, bytes]) -> bytes:
    """NCSD -> NCCH (NoCrypto) -> IVFC RomFS with a flat root of files."""
    fmeta = bytearray()
    fdata = bytearray()
    names = list(romfs_files)
    offs = []
    for n in names:
        offs.append(len(fmeta))
        u = n.encode("utf-16-le")
        fmeta += struct.pack("<IIQQII", 0, 0xFFFFFFFF, len(fdata), len(romfs_files[n]), 0xFFFFFFFF, len(u))
        fmeta += u + bytes(-len(u) % 4)
        fdata += romfs_files[n] + bytes(-len(romfs_files[n]) % 16)
    for i in range(len(names) - 1):
        struct.pack_into("<I", fmeta, offs[i] + 4, offs[i + 1])
    dmeta = struct.pack("<IIIIII", 0, 0xFFFFFFFF, 0xFFFFFFFF, 0 if names else 0xFFFFFFFF, 0xFFFFFFFF, 0)
    l3h = 0x28
    dmeta_off = l3h
    fmeta_off = dmeta_off + len(dmeta)
    data_off = fmeta_off + len(fmeta)
    data_off += -data_off % 16
    level3 = bytearray(l3h)
    struct.pack_into("<IIIIIIIIII", level3, 0, l3h, 0, 0, dmeta_off, len(dmeta), 0, 0, fmeta_off, len(fmeta), data_off)
    level3 += dmeta + fmeta
    level3 += bytes(data_off - len(level3)) + fdata
    ivfc = bytearray(0x60)
    ivfc[:4] = b"IVFC"
    struct.pack_into("<I", ivfc, 0x08, 0x20)  # master hash size
    struct.pack_into("<I", ivfc, 0x4C, 12)  # level 3 block: 4 KiB
    romfs = bytes(ivfc) + bytes(0x1000 - 0x60) + bytes(level3)
    romfs += bytes(-len(romfs) % 0x200)
    ncch = bytearray(0x200)
    ncch[0x100:0x104] = b"NCCH"
    ncch[0x18F] = 0x4
    ncch[0x150:0x15A] = b"CTR-P-AXGP"
    struct.pack_into("<II", ncch, 0x1B0, 1, len(romfs) // 0x200)
    ncsd = bytearray(0x200)
    ncsd[0x100:0x104] = b"NCSD"
    struct.pack_into("<II", ncsd, 0x120, 1, 1 + len(romfs) // 0x200)
    return bytes(ncsd + ncch + romfs)


def unit_record(name: str, short: str, pos: int, elem: int, sex: int = 1) -> bytes:
    r = bytearray(d.UNIT)
    r[: len(name)] = name.encode("latin-1")
    r[d.SHORT_OFF : d.SHORT_OFF + len(short)] = short.encode("latin-1")
    r[d.CURVE_OFF] = 3
    r[d.SEX_OFF] = sex
    r[d.POS_OFF] = pos << 4 | 0x0E
    r[d.ELEM_OFF] = elem
    return bytes(r)


def stat_record(**values: int) -> bytes:
    plain = bytearray(d.STAT)
    for k, v in values.items():
        plain[d.STAT_FIELDS[k]] = v
    return bytes(d.stat_raw(b) for b in plain)


def command_record(kind: int, tp: int, power: int, elem: int, name_idx: int, partners: int = 0) -> bytes:
    r = bytearray(d.COMMAND)
    r[0] = kind
    struct.pack_into("<HHB", r, 4, tp, power, elem)
    r[0x0A] = partners
    struct.pack_into("<H", r, 0x18, name_idx)
    return bytes(r)


def tables() -> dict[str, bytes]:
    unit = bytes(d.UNIT) + unit_record("Mark Evans", "Mark", 2, 4) + unit_record("Axel Blaze", "Axel", 8, 3)
    keeper = dict(fp=47, fp99=125, tp=94, tp99=135, kick=13, kick99=53, guard=25, guard99=80)
    stat = bytearray(stat_record() + stat_record(**keeper) + stat_record(fp=69, fp99=133, kick=28, kick99=78))
    # Mark: technique 3 (a catch) learnt at level 1; Axel: technique 4 (a shoot) at level 1, 5 at 12.
    for rec, techs in ((1, [(3, 1)]), (2, [(4, 1), (5, 12)])):
        for (lo, hi, lv, _), (tid, level) in zip(d.STAT_TECHS, techs):
            base = rec * d.STAT
            stat[base + lo] = d.stat_raw(tid & 0xFF)
            stat[base + hi] = d.stat_raw(tid >> 8)
            stat[base + lv] = d.stat_raw(level)
    strs = bytearray(d.COMMAND_STR * 6)
    for i, n in enumerate(["", "", "", "God Hand", "Fire Tornado", "Spark Wind"]):
        strs[i * d.COMMAND_STR : i * d.COMMAND_STR + len(n)] = n.encode()
    cmd = (
        bytes(d.COMMAND * 3)
        + command_record(8, 22, 11, 4, 3)
        + command_record(7, 25, 28, 3, 4)
        + command_record(7, 30, 40, 1, 5)
    )
    team = bytearray(d.TEAM * 2)
    team[d.TEAM : d.TEAM + 6] = b"Raimon"
    struct.pack_into("<HH", team, d.TEAM + 0x20, 1, 1)
    struct.pack_into("<H", team, d.TEAM + 0x2E, 1)
    struct.pack_into("<HBB", team, d.TEAM + 0x40, 1, 1, 1)
    struct.pack_into("<HBB", team, d.TEAM + 0x48, 10, 10, 2)
    return {"unitbase.dat": unit, "unitstat.dat": bytes(stat), "command.dat": cmd, "command.STR": bytes(strs),
            "team.pkb": bytes(team)}


class HiddenBytes(unittest.TestCase):
    def test_round_trip(self) -> None:
        for v in range(256):
            self.assertEqual(d.stat_byte(d.stat_raw(v)), v)
        self.assertEqual(d.stat_raw(0), 0xAD)  # a zero reads 0xAD, as in item.dat

    def test_layout_has_no_overlap(self) -> None:
        offs = list(d.STAT_FIELDS.values()) + list(d.STAT_CURVES.values()) + [o for t in d.STAT_TECHS for o in t]
        self.assertEqual(len(offs), len(set(offs)))
        self.assertTrue(all(0 <= o < d.STAT for o in offs))

    def test_layout_is_the_games_own_record(self) -> None:
        """The game shuffles the bytes back before reading: groups of 3, 5 and 7 change ends, then pairs."""
        at = list(range(d.STAT))
        for size in (3, 5, 7, 2):
            for i in range(0, d.STAT // size * size, size):
                at[i], at[i + size - 1] = at[i + size - 1], at[i]
        # The record it reads then: level 1, level 99, curve; words for FP and TP, bytes for the others.
        for k, stat in enumerate(("fp", "tp")):
            got = (d.STAT_FIELDS[stat], d.STAT_FIELDS[stat + "99"], d.STAT_CURVES[stat])
            self.assertEqual(got, (at[8 * k], at[8 * k + 2], at[8 * k + 4]), stat)
        for k, stat in enumerate(("kick", "body", "guard", "control", "speed", "guts", "stamina")):
            got = (d.STAT_FIELDS[stat], d.STAT_FIELDS[stat + "99"], d.STAT_CURVES[stat])
            self.assertEqual(got, tuple(at[16 + 4 * k : 19 + 4 * k]), stat)
        self.assertEqual({tuple(t) for t in d.STAT_TECHS}, {tuple(at[i : i + 4]) for i in range(44, 60, 4)})

    def test_curves_by_name_or_as_the_older_list(self) -> None:
        unit, stat = bytearray(2 * d.UNIT), bytearray(d.stat_raw(0) for _ in range(2 * d.STAT))
        curves = lambda: d.read_players(bytes(unit), bytes(stat))[1]["curves"]
        d.write_player(unit, stat, {"id": 1, "curves": [1, 2, 3, 4, 5, 1, 2, 3, 4]})
        first = {"fp": 2, "tp": 1, "kick": 3, "body": 4, "control": 1, "guard": 5, "speed": 3, "stamina": 4, "guts": 2}
        self.assertEqual(curves(), first)
        d.write_player(unit, stat, {"id": 1, "curves": {"kick": 5}})
        self.assertEqual(curves(), first | {"kick": 5})
        for bad in ({"kick": 6}, {"kick": -1}, {"luck": 1}):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                d.write_player(unit, stat, {"id": 1, "curves": bad})


class Letters(unittest.TestCase):
    def test_game_letters_round_trip(self) -> None:
        for text in ("Feint", "\u00c9clair pulv\u00e9risant", "Int\u2019l Redux", "Gro\u00df", "Hache du b\u00fbcheron"):
            with self.subTest(text=text):
                self.assertEqual(d.dec_name(d.enc_name(text, 32)), text)
        self.assertEqual(d.enc_name("\u00e9", 4), b"\xba")  # what the French cartridge stores
        self.assertEqual(d.dec_name(b"Int\x81fl\0junk"), "Int\u2019l")
        for bad in ("x" * 32, "tab\there", "\U0001f600"):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                d.enc_name(bad, 32)


class Sszl(unittest.TestCase):
    def test_literals_and_back_reference(self) -> None:
        # "abcabcabc": 3 literals, then a copy of 6 from ring position 0xFEE.
        body = bytes([0b0000_0111]) + b"abc" + bytes([0xEE, 0xF3])
        raw = b"SSZL" + bytes(8) + struct.pack("<I", 9) + body
        self.assertEqual(d.sszl_decompress(raw), b"abcabcabc")


class Cartridge(unittest.TestCase):
    def setUp(self) -> None:
        files = {d.table_path("en", "inazuma3_ogre", n): b for n, b in tables().items()}
        self.rom = make_cartridge({d.ARCHIVE: make_b123(files)})

    def arc(self) -> d.B123:
        return d.B123(d.RomFs(io.BytesIO(self.rom)))

    def test_finds_the_archive_of_each_edition(self) -> None:
        files = {d.table_path("en", "inazuma3", n): b for n, b in tables().items()}
        rom = make_cartridge({"archive_bp.fa": make_b123(files)})
        arc = d.B123(d.RomFs(io.BytesIO(rom)))
        self.assertEqual(arc.path, "archive_bp.fa")
        self.assertIn(d.table_path("en", "inazuma3", "unitbase.dat"), arc.files)

    def test_reads_tables_through_romfs_and_b123(self) -> None:
        t = d.Tables.load(self.arc(), "en", "inazuma3_ogre")
        out = t.export()
        mark = out["players"][1]
        self.assertEqual((mark["name"], mark["short"], mark["position"], mark["element"]), ("Mark Evans", "Mark", "GK", "earth"))
        self.assertEqual((mark["fp"], mark["fp99"], mark["tp"], mark["tp99"], mark["guard99"]), (47, 125, 94, 135, 80))
        self.assertEqual(mark["techniques"][0], {"id": 3, "level": 1})
        god = out["techniques"][3]
        self.assertEqual((god["name"], god["kind"], god["tp"], god["power"], god["element"]), ("God Hand", "catch", 22, 11, "earth"))

    def test_rejects_encrypted_dump(self) -> None:
        rom = bytearray(self.rom)
        rom[0x200 + 0x18F] = 0
        with self.assertRaises(ValueError):
            d.RomFs(io.BytesIO(bytes(rom)))

    def test_apply_writes_only_changed_tables_and_keeps_other_bytes(self) -> None:
        base = d.Tables.load(self.arc(), "en", "inazuma3_ogre")
        edits = {"players": [{"id": 1, "kick99": 99, "techniques": [{"id": 4}], "name": "Marc"}]}
        with tempfile.TemporaryDirectory() as tmp:
            written = d.build_mod(base, edits, Path(tmp))
            self.assertEqual(sorted(written), [
                "include/en/inazuma3_ogre/data_iz/logic/unitbase.dat",
                "include/en/inazuma3_ogre/data_iz/logic/unitstat.dat",
            ])
            unit = (Path(tmp) / written[0]).read_bytes()
            stat = (Path(tmp) / written[1]).read_bytes()
            self.assertTrue((Path(tmp) / "mod.ini").read_text().count("game = AXGP"))
            self.assertEqual(json.loads((Path(tmp) / "ie3_data.json").read_text()), edits)
        players = d.read_players(unit, stat)
        self.assertEqual((players[1]["name"], players[1]["kick99"], players[1]["kick"]), ("Marc", 99, 13))
        self.assertEqual(players[1]["techniques"][0], {"id": 4, "level": 1})
        diff = [i for i in range(len(stat)) if stat[i] != base.stat[i]]
        self.assertEqual(len(diff), 2)  # kick99 and the technique's low byte

    def test_bad_values_are_refused(self) -> None:
        base = d.Tables.load(self.arc(), "en", "inazuma3_ogre")
        for bad in ({"id": 1, "kick": 300}, {"id": 1, "techniques": [{"id": 600}]}, {"id": 9},
                    {"id": 1, "position": "XX"}, {"id": 1, "name": "x" * 40}):
            with self.subTest(bad=bad), tempfile.TemporaryDirectory() as tmp, self.assertRaises(ValueError):
                d.build_mod(base, {"players": [bad]}, Path(tmp))

    def test_technique_name(self) -> None:
        base = d.Tables.load(self.arc(), "en", "inazuma3_ogre")
        with tempfile.TemporaryDirectory() as tmp:
            written = d.build_mod(base, {"techniques": [{"id": 4, "name": "Tornade de feu"}]}, Path(tmp))
            self.assertEqual(written, ["include/en/inazuma3_ogre/data_iz/logic/command.STR"])
            strs = (Path(tmp) / written[0]).read_bytes()
        names = [t["name"] for t in d.read_techniques(base.command, strs)]
        self.assertEqual(names[3:6], ["God Hand", "Tornade de feu", "Spark Wind"])
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(ValueError):
            d.build_mod(base, {"techniques": [{"id": 9, "name": "x"}]}, Path(tmp))

    def test_technique_fields(self) -> None:
        base = d.Tables.load(self.arc(), "en", "inazuma3_ogre")
        with tempfile.TemporaryDirectory() as tmp:
            written = d.build_mod(base, {"techniques": [{"id": 4, "power": 99, "element": "wind"}]}, Path(tmp))
            cmd = (Path(tmp) / written[0]).read_bytes()
        t = d.read_techniques(cmd, base.strs)[4]
        self.assertEqual((t["power"], t["element"], t["tp"]), (99, "wind", 25))

    def test_teams(self) -> None:
        base = d.Tables.load(self.arc(), "en", "inazuma3_ogre")
        raimon = base.export()["teams"][1]
        self.assertEqual((raimon["name"], raimon["number"], raimon["captain"]), ("Raimon", 1, 1))
        self.assertEqual(raimon["players"], [{"uid": 1, "shirt": 1}, {"uid": 10, "shirt": 10}])
        edits = {"teams": [{"id": 1, "name": "Inazuma Japan", "captain": 10,
                            "players": [{"uid": 10, "shirt": 9}, {"uid": 1, "shirt": 1}, {"uid": 2}]}]}
        with tempfile.TemporaryDirectory() as tmp:
            written = d.build_mod(base, edits, Path(tmp))
            team = (Path(tmp) / written[0]).read_bytes()
        t = d.read_teams(team)[1]
        self.assertEqual((t["name"], t["captain"]), ("Inazuma Japan", 10))
        self.assertEqual(t["players"], [{"uid": 10, "shirt": 9}, {"uid": 1, "shirt": 1}, {"uid": 2, "shirt": 3}])
        self.assertEqual(team[d.TEAM + 0x40 + 16 + 3], 3)  # the new place is numbered
        with tempfile.TemporaryDirectory() as tmp, self.assertRaises(ValueError):
            d.build_mod(base, {"teams": [{"id": 1, "players": [{"uid": 1}] * 37}]}, Path(tmp))

    def test_randomizer_is_seeded_and_keeps_kinds(self) -> None:
        data = d.Tables.load(self.arc(), "en", "inazuma3_ogre").export()
        a, b, c = d.randomize(data, 7), d.randomize(data, 7), d.randomize(data, 8)
        self.assertEqual(a, b)
        self.assertNotEqual(a, c)
        kinds = {t["id"]: t["kind"] for t in data["techniques"]}
        for e in a["players"]:
            before = data["players"][e["id"]]["techniques"]
            for old, new in zip(before, e["techniques"]):
                if old["id"] in (4, 5):
                    self.assertEqual(kinds[new["id"]], kinds[old["id"]])
            self.assertIn(e["element"], d.ELEMENTS.values())
        axel = next(e for e in a["players"] if e["id"] == 2)
        self.assertEqual(sorted(t["id"] for t in axel["techniques"][:2]), [4, 5])  # two shoots, no repeat


class CommandLine(unittest.TestCase):
    def test_export_apply_randomize(self) -> None:
        files = {d.table_path("en", "inazuma3_ogre", n): b for n, b in tables().items()}
        with tempfile.TemporaryDirectory() as tmp:
            rom = Path(tmp) / "game.3ds"
            rom.write_bytes(make_cartridge({d.ARCHIVE: make_b123(files)}))
            out = Path(tmp) / "out.json"
            self.assertEqual(d.main(["export", str(rom), str(out)]), 0)
            data = json.loads(out.read_text())
            self.assertEqual(data["players"][2]["name"], "Axel Blaze")
            edits = Path(tmp) / "edits.json"
            edits.write_text(json.dumps({"players": [{"id": 2, "element": "wood"}]}))
            self.assertEqual(d.main(["apply", str(rom), str(edits), str(Path(tmp) / "mod")]), 0)
            self.assertTrue((Path(tmp) / "mod/include/en/inazuma3_ogre/data_iz/logic/unitbase.dat").is_file())
            self.assertEqual(d.main(["randomize", str(rom), str(Path(tmp) / "rnd"), "--seed", "3"]), 0)
            self.assertIn("seed 3", (Path(tmp) / "rnd/mod.ini").read_text())


if __name__ == "__main__":
    unittest.main()
