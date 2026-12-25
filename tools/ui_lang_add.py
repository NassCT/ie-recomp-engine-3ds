#!/usr/bin/env python3
"""Adds or updates strings of the pause menu's catalogues (runtime/src/frontend/ui/ui_lang_*.h).

Each catalogue is sorted by its English key in raw UTF-8 byte order (ui_lang.cpp searches it by
halves), and the five catalogues (fr, it, ja, es, de) list the same keys. The input is a JSON
file: {"<English>": {"fr": "...", "it": "...", "ja": "...", "es": "...", "de": "..."}, ...}.
Every language must be given (the six languages are all official).

    python3 tools/ui_lang_add.py strings.json
    python3 tools/ui_lang_add.py --check      # order and parity only
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
UI = ROOT / "runtime" / "src" / "frontend" / "ui"
LANGS = ["fr", "it", "ja", "es", "de"]
ENTRY = re.compile(r'    \{"((?:[^"\\]|\\.)*)",\n     "((?:[^"\\]|\\.)*)"\},\n')


def unescape(s):
    out, i = [], 0
    while i < len(s):
        c = s[i]
        if c == "\\" and i + 1 < len(s):
            n = s[i + 1]
            out.append({"n": "\n", "t": "\t", '"': '"', "\\": "\\"}.get(n, "\\" + n))
            i += 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def escape(s):
    return s.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n").replace("\t", "\\t")


def read(lang):
    text = (UI / f"ui_lang_{lang}.h").read_text(encoding="utf-8")
    start = text.index("[] = {\n") + len("[] = {\n")
    end = text.index("\n};", start) + 1
    body = text[start:end]
    entries = [(unescape(m.group(1)), unescape(m.group(2))) for m in ENTRY.finditer(body)]
    if "".join(f'    {{"{escape(a)}",\n     "{escape(b)}"}},\n' for a, b in entries) != body:
        raise SystemExit(f"ui_lang_{lang}.h: an entry is not in the expected two-line form")
    return text[:start], dict(entries), text[end:]


def write(lang, head, entries, tail):
    keys = sorted(entries, key=lambda k: k.encode("utf-8"))
    body = "".join(f'    {{"{escape(k)}",\n     "{escape(entries[k])}"}},\n' for k in keys)
    (UI / f"ui_lang_{lang}.h").write_text(head + body + tail, encoding="utf-8")


def main(argv):
    catalogues = {lang: read(lang) for lang in LANGS}
    if argv and argv[0] == "--check":
        keys = {lang: set(c[1]) for lang, c in catalogues.items()}
        if any(k != keys["fr"] for k in keys.values()):
            raise SystemExit("the catalogues do not list the same keys")
        for path in sorted(UI.glob("ui_lang_*.h")):  # the community ones too
            listed = [k.encode("utf-8") for k in read(path.stem[len("ui_lang_"):])[1]]
            if listed != sorted(listed):
                raise SystemExit(f"{path.name}: not in the order of its keys")
        print(f"{len(keys['fr'])} keys in each catalogue")
        return 0
    if len(argv) != 1:
        print(__doc__)
        return 2
    new = json.loads(Path(argv[0]).read_text(encoding="utf-8"))
    for en, tr in new.items():
        missing = [lang for lang in LANGS if not tr.get(lang)]
        if missing:
            raise SystemExit(f"{en!r}: no {', '.join(missing)}")
        for lang in LANGS:
            catalogues[lang][1][en] = tr[lang]
    for lang, (head, entries, tail) in catalogues.items():
        write(lang, head, entries, tail)
    print(f"{len(new)} strings written to {len(LANGS)} catalogues")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
