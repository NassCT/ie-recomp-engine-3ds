#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Generate and verify Recomp Achievements event lists for IE3 3DS (RecompLauncher SPEC v1).

Usage:
  python3 tools/recomp_achievements.py           # write docs/recomp-achievements/*.json
  python3 tools/recomp_achievements.py --check   # verify files match config/ie3_eur/achievements/

Each IE3 3DS edition tile (ie3ogre, ie3bomb, ie3spark) gets its own Recomp Achievements list
(source: "events", console: "3ds"), derived directly from config/ie3_eur/achievements/achievements.json
so event names stay in lockstep with the runtime (the internal catalog keeps its own point scale).
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "docs" / "recomp-achievements"

VALID_POINTS = frozenset({5, 10, 25, 50})
VALID_TYPES = frozenset({"progression", "win", "missable"})
VALID_ICONS = frozenset({
    "trophy", "star", "crown", "medal", "award", "flag", "done", "skull", "ghost",
    "swords", "sword", "shield", "heart", "target", "crosshair", "bomb", "flame",
    "bolt", "timer", "hourglass", "fast", "slow", "gem", "coins", "key", "unlock",
    "secret", "map", "compass", "mountain", "steps", "castle", "anchor", "rocket",
    "car", "controller", "puzzle", "book", "music", "fish", "leaf", "bug",
    "sparkles", "magic", "gift", "dice", "together", "build", "sun", "moon", "endless",
})
VALID_COLORS = frozenset({
    "gold", "orange", "red", "pink", "purple", "blue", "cyan", "green", "gray",
})

MIN_VERSION = ">=0.1.0"

PROGRESSION_IDS = frozenset({
    "kickoff_story",
    "first_save",
    "first_4v4_win",
    "first_11v11_win",
    "chapter_02",
    "chapter_03",
    "chapter_04",
    "chapter_05",
    "chapter_06",
    "chapter_07",
    "chapter_08",
    "chapter_09",
    "chapter_10",
    "win_australia",
    "asia_champions",
    "win_england",
    "win_usa",
    "win_italy",
    "win_brazil",
})

# Per-tile definitions shared across both EU cartridge releases (EN/FR/DE and EN/ES/IT).
TILES = (
    {
        "slug": "ie3ogre",
        "game_id": "ie-recomp--ie3ogre",
        "source_config": "ie3_eur",
        "configs": ("ie3_eur",),
        "title_overrides": {},
        "icons": {
            "first_launch": "controller:purple",
            "kickoff_story": "compass:gold",
            "first_save": "flag:purple",
            "first_4v4_win": "swords:orange",
            "first_11v11_win": "trophy:orange",
            "chapter": "book:purple",
            "match": "medal:purple",
            "asia_champions": "award:gold",
            "level": "mountain:purple",
            "members": "together:purple",
            "win": "crown:gold",
            "widescreen_match": "map:purple",
            "second_window_pro": "sparkles:purple",
            "speed_runner": "fast:gold",
            "photographer": "star:gold",
            "benchmarker": "timer:purple",
        },
        "win_id": "story_finished",
    },
    {
        "slug": "ie3bomb",
        "game_id": "ie-recomp--ie3bomb",
        "source_config": "ie3_eur",
        "configs": ("ie3_eur",),
        "title_overrides": {},
        "icons": {
            "first_launch": "controller:red",
            "kickoff_story": "compass:orange",
            "first_save": "flag:orange",
            "first_4v4_win": "swords:red",
            "first_11v11_win": "trophy:orange",
            "chapter": "book:red",
            "match": "medal:red",
            "asia_champions": "award:gold",
            "level": "mountain:red",
            "members": "together:red",
            "win": "bomb:red",
            "widescreen_match": "map:orange",
            "second_window_pro": "sparkles:red",
            "speed_runner": "fast:orange",
            "photographer": "star:gold",
            "benchmarker": "timer:red",
        },
        "win_id": "story_finished",
    },
    {
        "slug": "ie3spark",
        "game_id": "ie-recomp--ie3spark",
        "source_config": "ie3_eur",
        "configs": ("ie3_eur",),
        "title_overrides": {},
        "icons": {
            "first_launch": "controller:blue",
            "kickoff_story": "compass:cyan",
            "first_save": "flag:blue",
            "first_4v4_win": "swords:cyan",
            "first_11v11_win": "trophy:blue",
            "chapter": "book:cyan",
            "match": "medal:cyan",
            "asia_champions": "award:gold",
            "level": "mountain:cyan",
            "members": "together:cyan",
            "win": "bolt:gold",
            "widescreen_match": "map:cyan",
            "second_window_pro": "sparkles:blue",
            "speed_runner": "fast:cyan",
            "photographer": "star:gold",
            "benchmarker": "timer:blue",
        },
        "win_id": "story_finished",
    },
)

# Recomp Achievements SPEC v1 restricts points to {5, 10, 25, 50}.
POINTS_BY_ID = {
    "first_launch": 5,
    "kickoff_story": 5,
    "first_save": 5,
    "first_4v4_win": 5,
    "first_11v11_win": 10,
    "chapter_02": 5,
    "chapter_03": 5,
    "chapter_04": 5,
    "chapter_05": 5,
    "chapter_06": 10,
    "chapter_07": 10,
    "chapter_08": 10,
    "chapter_09": 10,
    "chapter_10": 25,
    "win_australia": 5,
    "asia_champions": 10,
    "win_england": 5,
    "win_usa": 10,
    "win_italy": 10,
    "win_brazil": 10,
    "story_finished": 50,
    "level_25": 5,
    "level_50": 10,
    "level_99": 25,
    "members_30": 5,
    "members_50": 10,
    "members_100": 25,
    "widescreen_match": 5,
    "second_window_pro": 5,
    "speed_runner": 5,
    "photographer": 5,
    "benchmarker": 5,
}


def load_config_achievements(config: str) -> list[dict]:
    path = ROOT / "config" / config / "achievements" / "achievements.json"
    doc = json.loads(path.read_text(encoding="utf-8"))
    return doc["achievements"]


def _icon_for(ach_id: str, tile: dict) -> str:
    icons = tile["icons"]
    if ach_id == tile["win_id"]:
        return icons["win"]
    if ach_id in icons:
        return icons[ach_id]
    if ach_id.startswith("chapter_"):
        return icons["chapter"]
    if ach_id.startswith("win_"):
        return icons["match"]
    if ach_id.startswith("level_"):
        return icons["level"]
    if ach_id.startswith("members_"):
        return icons["members"]
    return "star:gold"


def build_list(tile: dict) -> dict:
    raw = load_config_achievements(tile["source_config"])
    achievements = []
    for index, item in enumerate(raw, start=1):
        ach_id = item["id"]
        if ach_id not in POINTS_BY_ID:
            raise ValueError(f"no point value configured for achievement {ach_id!r}")
        title = tile["title_overrides"].get(ach_id, item["name"]["en"])
        description = item["description"]["en"]
        is_win = ach_id == tile["win_id"]
        points = 50 if is_win else POINTS_BY_ID[ach_id]
        entry: dict = {
            "id": index,
            "title": title,
            "description": description,
            "points": points,
        }
        if is_win:
            entry["type"] = "win"
        elif ach_id in PROGRESSION_IDS:
            entry["type"] = "progression"
        entry["icon"] = _icon_for(ach_id, tile)
        entry["event"] = ach_id
        achievements.append(entry)

    return {
        "format": 1,
        "game": tile["game_id"],
        "source": "events",
        "console": "3ds",
        "versions": MIN_VERSION,
        "achievements": achievements,
    }


def validate_list(doc: dict, tile: dict) -> list[str]:
    problems: list[str] = []
    if doc.get("format") != 1:
        problems.append("format must be 1")
    if doc.get("source") != "events":
        problems.append("source must be 'events'")
    if doc.get("console") != "3ds":
        problems.append("console must be '3ds'")
    if not doc.get("game"):
        problems.append("game id is empty")
    if not doc.get("versions"):
        problems.append("versions is empty")

    seen_ids: set[int] = set()
    seen_events: set[str] = set()
    wins = 0
    for item in doc.get("achievements", []):
        aid = item.get("id")
        if not isinstance(aid, int) or aid <= 0 or aid in seen_ids:
            problems.append(f"invalid or repeated id: {aid!r}")
        else:
            seen_ids.add(aid)
        if not item.get("title") or not item.get("description"):
            problems.append(f"achievement #{aid} has empty title or description")
        if item.get("points") not in VALID_POINTS:
            problems.append(f"achievement #{aid} has invalid points {item.get('points')!r}")
        atype = item.get("type")
        if atype is not None and atype not in VALID_TYPES:
            problems.append(f"achievement #{aid} has invalid type {atype!r}")
        if atype == "win":
            wins += 1
        icon = item.get("icon")
        if icon is not None:
            parts = icon.split(":", 1)
            if parts[0] not in VALID_ICONS or (len(parts) == 2 and parts[1] not in VALID_COLORS):
                problems.append(f"achievement #{aid} has invalid icon {icon!r}")
        event = item.get("event")
        if not isinstance(event, str) or not event or event in seen_events:
            problems.append(f"achievement #{aid} has invalid or repeated event {event!r}")
        else:
            seen_events.add(event)

    if wins == 0:
        problems.append("list must have at least one 'win' achievement for Beaten")

    for config in tile["configs"]:
        expected = {a["id"] for a in load_config_achievements(config)}
        if seen_events != expected:
            problems.append(f"events do not match config/{config}/achievements/achievements.json")
    return problems


def render(doc: dict) -> str:
    return json.dumps(doc, indent=2, ensure_ascii=False) + "\n"


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="verify generated lists are up to date")
    args = parser.parse_args(argv)

    if not args.check:
        OUT_DIR.mkdir(parents=True, exist_ok=True)

    ok = True
    for tile in TILES:
        doc = build_list(tile)
        problems = validate_list(doc, tile)
        if problems:
            for p in problems:
                print(f"{tile['slug']}: {p}", file=sys.stderr)
            ok = False
            continue
        text = render(doc)
        target = OUT_DIR / f"{tile['slug']}.json"
        if args.check:
            if not target.exists():
                print(f"{target}: file does not exist (run python3 tools/recomp_achievements.py)", file=sys.stderr)
                ok = False
            elif target.read_text(encoding="utf-8") != text:
                print(f"{target}: out of date (run python3 tools/recomp_achievements.py)", file=sys.stderr)
                ok = False
        else:
            target.write_text(text, encoding="utf-8")
            print(f"wrote {target.relative_to(ROOT)} ({len(doc['achievements'])} achievements)")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
