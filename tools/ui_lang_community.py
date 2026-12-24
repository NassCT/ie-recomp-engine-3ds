#!/usr/bin/env python3
"""The pause menu's community languages (Brazilian Portuguese, Polish...), taken from the DS engine.

A player translates one file for the three games: runtime/ui/lang/<code>.tsv in the DS engine
(https://github.com/NassCT/ie-recomp-engine, docs/development/ADDING_A_LANGUAGE.md). This tool reads these
files and writes, for the texts this engine shows:

  runtime/src/frontend/ui/ui_lang_<code>.h   the translations
  runtime/src/frontend/ui/ui_languages.h     the list of every language, with the translators' names

    python3 tools/ui_lang_community.py ../ie-recomp-engine/runtime/ui/lang
    python3 tools/ui_lang_community.py ../ie-recomp-engine/runtime/ui/lang --check    # up to date?

The project's own languages (fr, it, ja, es, de) are not read from there: tools/ui_lang_add.py keeps them, complete.
A community language may be incomplete: what it lacks shows in English. So does a translation that loses a %d or a %s,
or that has a letter the menu's fonts do not draw. A language with nothing to show is left out.
"""
from __future__ import annotations

import argparse
import json
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
UI = ROOT / "runtime" / "src" / "frontend" / "ui"
ACHIEVEMENTS = ROOT / "config" / "ie3_eur" / "achievements" / "achievements.json"
# The project's languages: code -> (C++ table, its own name), in the menu's order after English.
PROJECT = {"fr": ("kUiFrench", "Français"), "it": ("kUiItalian", "Italiano"), "ja": ("kUiJapanese", "日本語"),
           "es": ("kUiSpanish", "Español"), "de": ("kUiGerman", "Deutsch")}
LATIN_FONTS = ("kTextFont", "kBoldFont", "kTitleFont", "kLabelFont")
_CODE = re.compile(r"[a-z]{2,3}(-[A-Za-z0-9]{2,8})*")
_ENTRY = re.compile(r'\{"((?:[^"\\]|\\.)*)",\s*"((?:[^"\\]|\\.)*)"\},')
_FORMAT = re.compile(r"%[-+ #0]*(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|z|j|t|L)?[diouxXeEfFgGaAcspn%]")


def unescape(text: str) -> str:
    return re.sub(r"\\(.)", lambda m: {"n": "\n", "t": "\t"}.get(m.group(1), m.group(1)), text)


def c_string(text: str) -> str:
    for a, b in (("\\", "\\\\"), ('"', '\\"'), ("\n", "\\n"), ("\t", "\\t")):
        text = text.replace(a, b)
    return f'"{text}"'


def read_language(path: Path) -> tuple[str, list[str], dict[str, str]]:
    """(its own name, its translators, English -> translation) of a community file."""
    if not _CODE.fullmatch(path.stem):
        raise ValueError(f"{path.name}: not a language code")
    head, texts = {}, {}
    for number, line in enumerate(path.read_text(encoding="utf-8-sig").splitlines(), 1):
        if m := re.match(r"#\s*(language|authors):\s*(.*)", line):
            head.setdefault(m.group(1), m.group(2).strip())
        if not line or line.startswith("#"):
            continue
        if line.count("\t") != 1:
            raise ValueError(f"{path.name}:{number}: expected English<TAB>translation")
        en, tr = (unescape(f) for f in line.split("\t"))
        texts[en] = tr
    authors = [a for a in re.split(r"[,\s]+", head.get("authors", "")) if a]
    if not head.get("language") or not authors:
        raise ValueError(f'{path.name}: it must start with "# language: " and "# authors: "')
    return head["language"], authors, texts


def already(code: str) -> dict[str, str]:
    """The translations of the header made last time."""
    header = UI / f"ui_lang_{code}.h"
    if not header.is_file():
        return {}
    return {unescape(en): unescape(tr) for en, tr in _ENTRY.findall(header.read_text(encoding="utf-8"))}


def menu_texts() -> list[str]:
    """The English of what this engine shows: the project's catalogues and the achievements."""
    fr = (UI / "ui_lang_fr.h").read_text(encoding="utf-8")
    out = [unescape(en) for en, _ in _ENTRY.findall(fr)]
    for item in json.loads(ACHIEVEMENTS.read_text(encoding="utf-8"))["achievements"]:
        out += [item[field]["en"] for field in ("name", "description")]
    return list(dict.fromkeys(out))


def font_characters(fonts: str, array: str) -> set[int]:
    """The characters of a font of fonts_embedded.h (its cmap table, formats 4 and 12)."""
    m = re.search(rf"{array}\[\d+\]\s*=\s*\{{([^}}]+)\}}", fonts)
    if not m:
        raise ValueError(f"fonts_embedded.h: no {array}")
    data = bytes(map(int, re.findall(r"\d+", m.group(1))))
    tables = [struct.unpack(">4sIII", data[12 + i * 16:28 + i * 16]) for i in range(struct.unpack(">H", data[4:6])[0])]
    cmap = next(off for tag, _, off, _ in tables if tag == b"cmap")
    out: set[int] = set()
    for i in range(struct.unpack(">H", data[cmap + 2:cmap + 4])[0]):
        sub = cmap + struct.unpack(">HHI", data[cmap + 4 + i * 8:cmap + 12 + i * 8])[2]
        kind = struct.unpack(">H", data[sub:sub + 2])[0]
        if kind == 4:
            n = struct.unpack(">H", data[sub + 6:sub + 8])[0] // 2
            ends = struct.unpack(f">{n}H", data[sub + 14:sub + 14 + 2 * n])
            starts = struct.unpack(f">{n}H", data[sub + 16 + 2 * n:sub + 16 + 4 * n])
            out.update(c for a, b in zip(starts, ends) if a != 0xFFFF for c in range(a, b + 1))
        elif kind == 12:
            for g in range(struct.unpack(">I", data[sub + 12:sub + 16])[0]):
                a, b, _ = struct.unpack(">III", data[sub + 16 + g * 12:sub + 28 + g * 12])
                out.update(range(a, b + 1))
    return out


def menu_characters() -> set[int]:
    """What every font of the menu draws."""
    fonts = (UI / "fonts_embedded.h").read_text(encoding="utf-8")
    latin = set.intersection(*(font_characters(fonts, a) for a in LATIN_FONTS))
    return latin | font_characters(fonts, "kJapaneseFont") | {ord("\n"), ord("\t")}


def keeps_formats(en: str, tr: str) -> bool:
    """Whether the translation takes the English's values, in the same order; a date may change its order."""
    if "%Y" in en:
        return sorted(re.findall("%.", en)) == sorted(re.findall("%.", tr))
    return _FORMAT.findall(en) == _FORMAT.findall(tr) and _FORMAT.sub("", en).count("%") == _FORMAT.sub("", tr).count("%")


def same_words(en: str, other: str) -> bool:
    """Whether two English texts differ only by capitals inside ("Team Level 25", "Team level 25"): one translation
    fits both. "SHORTCUTS" and "Shortcuts" need two."""
    en, other = en.strip(), other.strip()
    return en.casefold() == other.casefold() and en[:1] == other[:1] and en.isupper() == other.isupper()


def shown(texts: dict[str, str], wanted: list[str], characters: set[int]) -> dict[str, str]:
    """The translations the menu can show, with the spaces of the English around (many are glued to a name)."""
    out = {}
    folded: dict[str, list[str]] = {}
    for en in texts:
        folded.setdefault(en.strip().casefold(), []).append(en)
    for en in wanted:
        tr = texts.get(en, "")
        if not tr.strip():  # the DS games may write it with other capitals
            tr = next((texts[o] for o in folded.get(en.strip().casefold(), ()) if same_words(en, o)), "")
        if tr.strip() and keeps_formats(en, tr) and all(ord(c) in characters for c in tr):
            out[en] = en[:len(en) - len(en.lstrip(" "))] + tr.strip(" ") + en[len(en.rstrip(" ")):]
    return out


def table_name(code: str) -> str:
    return "kUi" + "".join(part.capitalize() for part in code.split("-"))


def render_language(code: str, texts: dict[str, str]) -> str:
    rows = [f"    {{{c_string(en)},\n     {c_string(texts[en])}}},\n" for en in sorted(texts, key=lambda t: t.encode())]
    return (f"// Made by tools/ui_lang_community.py from {code}.tsv of the DS engine: do not edit.\n"
            "// Sorted by the English key in raw UTF-8 byte order (ui_lang.cpp binary-searches it).\n"
            "#pragma once\n\n#include \"ui_text.h\"\n\nnamespace ntr {\n\n"
            f"inline constexpr UiText {table_name(code)}[] = {{\n" + "".join(rows)
            + "};\n\n} // namespace ntr\n")


def render_list(community: dict[str, tuple[str, list[str]]]) -> str:
    rows = [("en", "English", "{}", "")]
    rows += [(code, name, table, "") for code, (table, name) in PROJECT.items()]
    rows += [(code, name, table_name(code), ", ".join(authors)) for code, (name, authors) in sorted(community.items())]
    return ("// Made by tools/ui_lang_community.py: do not edit.\n"
            "// The menu's languages: English, the project's, then the ones players translated.\n#pragma once\n\n"
            + "".join(f'#include "ui_lang_{code}.h"\n' for code in sorted([*PROJECT, *community])) + '#include "ui_text.h"\n\n'
            "namespace ntr {\n\ninline constexpr UiLanguage kUiLanguages[] = {\n"
            + "".join(f"    {{{c_string(code)}, {c_string(name)}, {table}, {c_string(authors)}}},\n"
                      for code, name, table, authors in rows)
            + "};\n\n} // namespace ntr\n")


def render(folder: Path) -> tuple[dict[str, str], list[str]]:
    """({file name: its text}, one line of report a language)."""
    paths = sorted(p for p in folder.glob("*.tsv") if p.stem not in PROJECT)
    if not paths:
        raise ValueError(f"no community language in {folder}")
    wanted, characters = menu_texts(), menu_characters()
    files, community, report = {}, {}, []
    for path in paths:
        name, authors, texts = read_language(path)
        # the DS engine drops a text its own menu no longer says: what is already translated here stays
        texts = {**already(path.stem), **{en: tr for en, tr in texts.items() if tr.strip()}}
        kept = shown(texts, wanted, characters)
        if not kept:
            report.append(f"{path.stem}: left out, nothing the menu can show")
            continue
        community[path.stem] = (name, authors)
        files[f"ui_lang_{path.stem}.h"] = render_language(path.stem, kept)
        report.append(f"{path.stem}: {len(kept)} of {len(wanted)} texts, by {', '.join(authors)}")
    files["ui_languages.h"] = render_list(community)
    return files, report


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    ap.add_argument("folder", type=Path, help="runtime/ui/lang of the DS engine")
    ap.add_argument("--check", action="store_true", help="only say if the files here are up to date")
    args = ap.parse_args(argv)
    try:
        files, report = render(args.folder)
    except ValueError as e:
        print(f"error: {e}")
        return 1
    print("\n".join(report))
    if args.check:
        old = [n for n, text in files.items() if not (UI / n).is_file() or (UI / n).read_text(encoding="utf-8") != text]
        print(f"out of date: {', '.join(old)}" if old else "up to date")
        return 1 if old else 0
    for name, text in files.items():
        (UI / name).write_text(text, encoding="utf-8", newline="\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
