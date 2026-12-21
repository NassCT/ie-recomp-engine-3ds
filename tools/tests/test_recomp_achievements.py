# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Checks IE3 3DS Recomp Achievements Hub lists (SPEC v1) and runtime tile slug parity."""
from __future__ import annotations

import json
import re
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import recomp_achievements as ra_lists  # noqa: E402


def _extract_c_function_body(source: str, func_name: str) -> str:
    match = re.search(rf"\b{re.escape(func_name)}\s*\([^)]*\)\s*\{{", source)
    if not match:
        raise AssertionError(f"Could not locate function {func_name!r}")
    start = match.end()
    depth = 1
    i = start
    while i < len(source) and depth > 0:
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
        i += 1
    if depth != 0:
        raise AssertionError(f"Unbalanced braces in {func_name!r}")
    return source[start : i - 1]


class RecompAchievementsListsTest(unittest.TestCase):
    def test_check_flag_passes(self):
        self.assertEqual(ra_lists.main(["--check"]), 0)

    def test_exact_three_slugs_match_games_h_and_sdl_cpp(self):
        expected_slugs = {"ie3ogre", "ie3bomb", "ie3spark"}
        tool_slugs = {tile["slug"] for tile in ra_lists.TILES}
        self.assertEqual(tool_slugs, expected_slugs)

        out_files = {p.stem for p in (ROOT / "docs" / "recomp-achievements").glob("*.json")}
        self.assertEqual(out_files, expected_slugs)

        games_h = (ROOT / "runtime" / "src" / "frontend" / "games.h").read_text(encoding="utf-8")
        body = _extract_c_function_body(games_h, "ie_recomp_tile_slug")
        cpp_slugs = set(re.findall(r'return\s+"([^"]+)"\s*;', body))
        self.assertEqual(cpp_slugs, expected_slugs)

        # Ensure all 6 EU IE3 program IDs are handled in ie_recomp_tile_slug while ie_stem keeps -esit.
        for pid in (
            "0x00040000000F7B00ull",
            "0x00040000000F7C00ull",
            "0x00040000000F7D00ull",
            "0x00040000000F7E00ull",
            "0x00040000000F7F00ull",
            "0x00040000000F8000ull",
        ):
            self.assertIn(pid, body, f"ie_recomp_tile_slug missing {pid}")

        stem_body = _extract_c_function_body(games_h, "ie_stem")
        for esit_stem in ("ie3ogre-esit", "ie3bomb-esit", "ie3spark-esit"):
            self.assertIn(f'"{esit_stem}"', stem_body)

        sdl_cpp = (ROOT / "runtime" / "src" / "frontend" / "sdl.cpp").read_text(encoding="utf-8")
        self.assertIn("ie_recomp_tile_slug(program_id)", sdl_cpp)

    def test_spec_v1_schema_and_event_parity(self):
        raw_catalog = json.loads(
            (ROOT / "config" / "ie3_eur" / "achievements" / "achievements.json").read_text(encoding="utf-8")
        )
        raw_items = raw_catalog["achievements"]
        # Internal catalog: 32 achievements, 585 points (its own scale, not the SPEC v1 points).
        self.assertEqual(len(raw_items), 32)
        self.assertEqual(sum(a["points"] for a in raw_items), 585)
        raw_ids = [a["id"] for a in raw_items]

        for tile in ra_lists.TILES:
            slug = tile["slug"]
            path = ROOT / "docs" / "recomp-achievements" / f"{slug}.json"
            with self.subTest(slug=slug):
                doc = json.loads(path.read_text(encoding="utf-8"))
                self.assertEqual(ra_lists.validate_list(doc, tile), [])
                self.assertEqual(doc["format"], 1)
                self.assertEqual(doc["game"], f"ie-recomp--{slug}")
                self.assertEqual(doc["source"], "events")
                self.assertEqual(doc["console"], "3ds")
                self.assertEqual(doc["versions"], ">=0.1.0")

                items = doc["achievements"]
                self.assertEqual(len(items), 32)
                self.assertEqual([a["event"] for a in items], raw_ids)
                self.assertEqual([a["id"] for a in items], list(range(1, 33)))

                wins = [a for a in items if a.get("type") == "win"]
                self.assertGreaterEqual(len(wins), 1)
                self.assertEqual([w["event"] for w in wins], ["story_finished"])
                self.assertEqual(wins[0]["points"], 50)

                progs = {a["event"] for a in items if a.get("type") == "progression"}
                self.assertEqual(progs, ra_lists.PROGRESSION_IDS)

                for item in items:
                    self.assertIn(item["points"], ra_lists.VALID_POINTS)
                    if "type" in item:
                        self.assertIn(item["type"], ra_lists.VALID_TYPES)
                    icon = item["icon"]
                    parts = icon.split(":", 1)
                    self.assertIn(parts[0], ra_lists.VALID_ICONS)
                    self.assertEqual(len(parts), 2)
                    self.assertIn(parts[1], ra_lists.VALID_COLORS)

    def test_validate_list_rejects_spec_violations(self):
        tile = ra_lists.TILES[0]
        bad = ra_lists.build_list(tile)
        bad["achievements"][0]["points"] = 15  # invalid in SPEC v1
        bad["achievements"][1]["icon"] = "invalid_icon:neon"
        win_index = next(i for i, a in enumerate(bad["achievements"]) if a.get("type") == "win")
        bad["achievements"][win_index].pop("type", None)  # removes win
        bad["achievements"][19]["event"] = "unknown_event"
        problems = ra_lists.validate_list(bad, tile)
        self.assertTrue(any("invalid points" in p for p in problems), problems)
        self.assertTrue(any("invalid icon" in p for p in problems), problems)
        self.assertTrue(any("at least one 'win'" in p for p in problems), problems)
        self.assertTrue(any("do not match" in p for p in problems), problems)

    def test_readme_documents_all_three_lists_and_upload_gate(self):
        readme = (ROOT / "docs" / "recomp-achievements" / "README.md").read_text(encoding="utf-8")
        for slug in ("ie3ogre", "ie3bomb", "ie3spark"):
            self.assertIn(f"{slug}.json", readme)
        self.assertIn("RL_ACH_TEST", readme)
        self.assertIn("recompstore.com/hub", readme)
        self.assertIn("Do not upload", readme)


if __name__ == "__main__":
    unittest.main()
