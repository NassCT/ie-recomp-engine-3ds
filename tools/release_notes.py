#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Release text of the 3DS kit, in every language: release-notes/<lang>.md, section "## X.Y.Z".

    python3 tools/release_notes.py 0.1.41 > notes.md
    python3 tools/release_notes.py --check

Writes one block per language, each after a marker line `<!-- lang:xx -->` (English first); the
launcher can show the block of the player's language (ie-recomp, src/lib/updates.ts). Fails
if the English notes have no section for this version, or an empty one: a release always says
what it changes. A language without the section is left out (the launcher falls back to English).
With --check, verifies all language files against en.md (no duplicate version headings, no unknown
versions, matching bullet counts per version, and valid notes for the current VERSION).
"""
import re
import sys
from pathlib import Path

NOTES = Path(__file__).resolve().parent.parent / "release-notes"
REQUIRED_LANGS = ("en", "fr", "it", "ja", "es", "de")


def section(text: str, version: str) -> str:
    lines = text.splitlines()
    try:
        start = next(i for i, l in enumerate(lines) if l.strip() == f"## {version}")
    except StopIteration:
        return ""
    out = []
    for line in lines[start + 1:]:
        if line.startswith("## "):
            break
        out.append(line)
    body = "\n".join(out).strip()
    return body if re.search(r"^- ", body, re.M) else ""


def _parse_versions(text: str) -> tuple[dict[str, int], list[str]]:
    counts: dict[str, int] = {}
    duplicates: list[str] = []
    current: str | None = None
    for line in text.splitlines():
        if line.startswith("## "):
            ver = line[3:].strip()
            if ver in counts:
                duplicates.append(ver)
            else:
                counts[ver] = 0
            current = ver
        elif current is not None and line.startswith("- "):
            counts[current] += 1
    return counts, duplicates


def check_notes(
    notes: Path = NOTES,
    version: str | None = None,
    required_langs: tuple[str, ...] | None = None,
) -> list[str]:
    """Checks release-notes/*.md for duplicates, missing sections, bullet parity, and 6-language coverage."""
    problems: list[str] = []
    en_path = notes / "en.md"
    if not en_path.exists():
        return [f"{en_path} does not exist"]
    en_counts, en_dups = _parse_versions(en_path.read_text(encoding="utf-8"))
    for ver in en_dups:
        problems.append(f"en.md: duplicate section ## {ver}")
    for ver, count in en_counts.items():
        if count == 0:
            problems.append(f"en.md: section ## {ver} has no entries")
    counts_by_lang: dict[str, dict[str, int]] = {"en": en_counts}
    for path in sorted(notes.glob("*.md")):
        if path.stem == "en":
            continue
        counts, dups = _parse_versions(path.read_text(encoding="utf-8"))
        counts_by_lang[path.stem] = counts
        for ver in dups:
            problems.append(f"{path.name}: duplicate section ## {ver}")
        for ver, count in counts.items():
            if ver not in en_counts:
                problems.append(f"{path.name}: section ## {ver} absent from en.md")
            elif count != en_counts[ver]:
                problems.append(f"{path.name}: section ## {ver} has {count} entries, en.md has {en_counts[ver]}")
    if version is None:
        version_file = notes.parent / "VERSION"
        if version_file.exists():
            version = version_file.read_text(encoding="utf-8").strip()
    if required_langs is None:
        required_langs = REQUIRED_LANGS if notes.resolve() == NOTES.resolve() else ()
    for lang in required_langs:
        if lang not in counts_by_lang:
            problems.append(f"{lang}.md: missing required language file")
        elif version and (version not in counts_by_lang[lang] or counts_by_lang[lang][version] == 0):
            problems.append(f"{lang}.md: no notes for current VERSION {version}")
    if version and "en" not in required_langs:
        if version not in en_counts or en_counts[version] == 0:
            problems.append(f"en.md: no notes for current VERSION {version}")
    return problems


def release_text(version: str, notes: Path = NOTES) -> str:
    langs = sorted(p.stem for p in notes.glob("*.md"))
    langs.sort(key=lambda l: l != "en")
    blocks = []
    for lang in langs:
        body = section((notes / f"{lang}.md").read_text(encoding="utf-8"), version)
        if body:
            blocks.append(f"<!-- lang:{lang} -->\n{body}\n")
        elif lang == "en":
            raise SystemExit(f"release-notes/en.md has no notes for {version}: write them first")
    return "\n".join(blocks)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: tools/release_notes.py <X.Y.Z | --check>")
    sys.stdout.reconfigure(encoding="utf-8")
    if sys.argv[1] == "--check":
        found = check_notes()
        if found:
            for item in found:
                print(item, file=sys.stderr)
            raise SystemExit(1)
        print("release-notes: OK")
    else:
        sys.stdout.write(release_text(sys.argv[1]))
