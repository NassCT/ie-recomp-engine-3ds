# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Checks 6-language UI catalogues (ui_lang_{fr,it,ja,es,de}.h) for coverage, sorting, printf parity,
glossary compliance (glossaire-i18n.md), and embedded font glyph coverage."""
import re
import struct
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FRONTEND_DIR = ROOT / "runtime" / "src" / "frontend"
UI_DIR = FRONTEND_DIR / "ui"

ENTRY_RE = re.compile(r'\{"((?:[^"\\]|\\.)*)",\s*"((?:[^"\\]|\\.)*)"\},')
FMT_RE = re.compile(r"%(?:%|[0-9.\-+]*[dsfuxX])")


def unescape_c(text: str) -> str:
    out: list[str] = []
    i = 0
    while i < len(text):
        if text[i] == "\\" and i + 1 < len(text):
            nxt = text[i + 1]
            if nxt == "n":
                out.append("\n")
            elif nxt == "t":
                out.append("\t")
            elif nxt == '"':
                out.append('"')
            elif nxt == "\\":
                out.append("\\")
            else:
                out.append("\\" + nxt)
            i += 2
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def parse_catalogue(path: Path) -> list[tuple[str, str]]:
    text = path.read_text(encoding="utf-8")
    return [(unescape_c(en), unescape_c(tr)) for en, tr in ENTRY_RE.findall(text)]


def extract_frontend_ui_keys() -> set[str]:
    keys: set[str] = set()
    for cpp in sorted(FRONTEND_DIR.rglob("*.cpp")):
        text = cpp.read_text(encoding="utf-8")
        for m in re.finditer(r'ui::L\("((?:[^"\\]|\\.)*)"\)', text):
            keys.add(unescape_c(m.group(1)))

    # Dynamic label tables passed to ui::L(...) in pause_menu.cpp and settings.cpp.
    settings_cpp = (FRONTEND_DIR / "settings.cpp").read_text(encoding="utf-8")
    for m in re.finditer(r'\{"[a-z_]+",\s*"([^"]+)",\s*(?:BTN_|0)', settings_cpp):
        keys.add(unescape_c(m.group(1)))

    pause_cpp = (FRONTEND_DIR / "pause_menu.cpp").read_text(encoding="utf-8")
    for arr_name in ("kShortcutLabels", "kShortcutHints"):
        idx = pause_cpp.index(arr_name)
        blk = pause_cpp[idx : pause_cpp.index("};", idx)]
        for lit in re.findall(r'"((?:[^"\\]|\\.)*)"', blk):
            keys.add(unescape_c(lit))

    m_nav = re.search(r"kNavEntries\[[^\]]*\]", pause_cpp)
    assert m_nav is not None, "kNavEntries definition not found in pause_menu.cpp"
    nav_idx = m_nav.start()
    nav_blk = pause_cpp[nav_idx : pause_cpp.index("};", nav_idx)]
    for m in re.finditer(r'\{kPage\w+,\s*"((?:[^"\\]|\\.)*)"', nav_blk):
        keys.add(unescape_c(m.group(1)))

    return keys


def load_embedded_font_codepoints(array_name: str) -> set[int]:
    txt = (UI_DIR / "fonts_embedded.h").read_text(encoding="utf-8")
    m = re.search(rf"{array_name}\[\d+\]\s*=\s*\{{([^}}]+)\}}", txt, re.S)
    assert m is not None, f"{array_name} array not found in fonts_embedded.h"
    data = bytes(int(x, 0) for x in re.findall(r"\d+", m.group(1)))
    num_tables = struct.unpack(">H", data[4:6])[0]
    cmap_off = None
    for i in range(num_tables):
        tag, _, off, _ = struct.unpack(">4sIII", data[12 + i * 16 : 28 + i * 16])
        if tag == b"cmap":
            cmap_off = off
            break
    assert cmap_off is not None, f"cmap table missing from {array_name}"
    num_sub = struct.unpack(">H", data[cmap_off + 2 : cmap_off + 4])[0]
    cps: set[int] = set()
    for i in range(num_sub):
        _, _, soff = struct.unpack(">HHI", data[cmap_off + 4 + i * 8 : cmap_off + 12 + i * 8])
        sub = cmap_off + soff
        fmt = struct.unpack(">H", data[sub : sub + 2])[0]
        if fmt == 4:
            seg_count = struct.unpack(">H", data[sub + 6 : sub + 8])[0] // 2
            end_codes = struct.unpack(f">{seg_count}H", data[sub + 14 : sub + 14 + 2 * seg_count])
            start_codes = struct.unpack(
                f">{seg_count}H",
                data[sub + 16 + 2 * seg_count : sub + 16 + 4 * seg_count],
            )
            for start, end in zip(start_codes, end_codes):
                if start != 0xFFFF:
                    cps.update(range(start, end + 1))
        elif fmt == 12:
            n_groups = struct.unpack(">I", data[sub + 12 : sub + 16])[0]
            for g in range(n_groups):
                start, end, _ = struct.unpack(">III", data[sub + 16 + g * 12 : sub + 28 + g * 12])
                cps.update(range(start, end + 1))
    return cps


class I18nGlossaryTest(unittest.TestCase):
    def setUp(self):
        self.fr = parse_catalogue(UI_DIR / "ui_lang_fr.h")
        self.it = parse_catalogue(UI_DIR / "ui_lang_it.h")
        self.ja = parse_catalogue(UI_DIR / "ui_lang_ja.h")
        self.es = parse_catalogue(UI_DIR / "ui_lang_es.h")
        self.de = parse_catalogue(UI_DIR / "ui_lang_de.h")

    def test_catalogues_sorted_unique_and_aligned(self):
        for name, entries in (("fr", self.fr), ("it", self.it), ("ja", self.ja), ("es", self.es), ("de", self.de)):
            keys = [en for en, _ in entries]
            self.assertEqual(len(keys), len(set(keys)), f"Duplicate keys in {name}")
            self.assertEqual(
                keys,
                sorted(keys, key=lambda s: s.encode("utf-8")),
                f"Entries in ui_lang_{name}.h are not sorted in raw UTF-8 byte order",
            )
            for en, tr in entries:
                self.assertTrue(en and tr, f"Empty key or translation in {name}: {en!r} -> {tr!r}")
                self.assertEqual(
                    FMT_RE.findall(en),
                    FMT_RE.findall(tr),
                    f"printf format mismatch in {name} for {en!r}: {tr!r}",
                )

        self.assertEqual([k for k, _ in self.fr], [k for k, _ in self.it])
        self.assertEqual([k for k, _ in self.fr], [k for k, _ in self.ja])
        self.assertEqual([k for k, _ in self.fr], [k for k, _ in self.es])
        self.assertEqual([k for k, _ in self.fr], [k for k, _ in self.de])

    def test_all_pause_menu_and_frontend_keys_covered(self):
        used = extract_frontend_ui_keys()
        self.assertGreater(len(used), 100)
        for name, entries in (("fr", self.fr), ("it", self.it), ("ja", self.ja), ("es", self.es), ("de", self.de)):
            table_keys = {en for en, _ in entries}
            missing = sorted(used - table_keys)
            self.assertEqual(missing, [], f"Keys used in frontend but absent from ui_lang_{name}.h: {missing}")

    def test_glossary_compliance_all_six_languages(self):
        fr_map = dict(self.fr)
        it_map = dict(self.it)
        ja_map = dict(self.ja)
        es_map = dict(self.es)
        de_map = dict(self.de)

        # Canonical terms from docs/glossaire-i18n.md
        canonical = [
            ("Fullscreen", "Plein écran", "Schermo intero", "フルスクリーン", "Pantalla completa", "Vollbild"),
            ("Widescreen", "Écran large", "Schermo panoramico", "ワイドスクリーン", "Pantalla panorámica", "Breitbild"),
            ("VSync", "Synchro verticale", "VSync", "垂直同期", "Sincronización vertical", "VSync"),
            ("Auto", "Auto", "Auto", "自動", "Auto", "Auto"),
            ("On", "Activé", "Attivo", "オン", "Activado", "Ein"),
            ("Off", "Désactivé", "Disattivo", "オフ", "Desactivado", "Aus"),
            ("3D resolution", "Résolution 3D", "Risoluzione 3D", "3D解像度", "Resolución 3D", "3D-Auflösung"),
            ("Original DS", "DS d'origine", "DS originale", "DSオリジナル", "DS original", "Original-DS"),
            ("Original 3DS", "3DS d'origine", "3DS originale", "3DSオリジナル", "3DS original", "Original-3DS"),
            ("Screen filter", "Filtre d'écran", "Filtro schermo", "画面フィルター", "Filtro de pantalla", "Bildschirmfilter"),
            ("Renderer", "Moteur de rendu", "Motore di rendering", "レンダラー", "Motor de renderizado", "Renderer"),
            ("Screen layout", "Disposition des écrans", "Disposizione degli schermi", "画面レイアウト", "Disposición de pantallas", "Bildschirmanordnung"),
            ("Swap screens", "Inverser les écrans", "Scambia schermi", "画面を入れ替え", "Intercambiar pantallas", "Bildschirme tauschen"),
            ("Hybrid", "Hybride", "Ibrido", "ハイブリッド", "Híbrido", "Hybrid"),
            ("Cubic", "Cubique", "Cubico", "キュービック", "Cúbico", "Kubisch"),
            ("Quick save", "Sauvegarde rapide", "Salvataggio rapido", "クイックセーブ", "Guardado rápido", "Schnellspeicherung"),
            ("Restart", "Redémarrer", "Riavvia", "再起動", "Reiniciar", "Neu starten"),
            ("Pause menu", "Menu pause", "Menu pausa", "ポーズメニュー", "Menú de pausa", "Pausenmenü"),
            ("Controller", "Manette", "Controller", "コントローラー", "Mando", "Controller"),
            ("Button icons", "Icônes des boutons", "Icone dei pulsanti", "ボタンアイコン", "Iconos de botones", "Tastensymbole"),
            ("Cursor speed", "Vitesse du curseur", "Velocità del cursore", "カーソル速度", "Velocidad del cursor", "Zeigergeschwindigkeit"),
            ("Achievement notifications", "Notifications de succès", "Notifiche obiettivi", "実績通知", "Notificaciones de logros", "Erfolgsbenachrichtigungen"),
            ("Press a key…", "Appuie sur une touche…", "Premi un tasto…", "キーを押してください…", "Pulsa una tecla…", "Taste drücken…"),
            ("Stylus cursor", "Curseur du stylet", "Cursore dello stilo", "タッチペンのカーソル", "Cursor del lápiz táctil", "Touchpen-Zeiger"),
            ("Fast-forward (hold)", "Accélération (maintenir)", "Avanzamento rapido (tieni premuto)", "早送り（押している間）", "Avance rápido (mantener)", "Vorspulen (halten)"),
            ("Rewind", "Retour en arrière", "Riavvolgimento", "巻き戻し", "Rebobinado", "Zurückspulen"),
        ]
        for en, efr, eit, eja, ees, ede in canonical:
            self.assertEqual(fr_map.get(en), efr, f"FR mismatch for {en!r}")
            self.assertEqual(it_map.get(en), eit, f"IT mismatch for {en!r}")
            self.assertEqual(ja_map.get(en), eja, f"JA mismatch for {en!r}")
            self.assertEqual(es_map.get(en), ees, f"ES mismatch for {en!r}")
            self.assertEqual(de_map.get(en), ede, f"DE mismatch for {en!r}")

        # Forbidden patterns across all entries
        for en, tr in self.fr:
            self.assertNotRegex(en, r"(?i)\bfull screen\b|\bsavestate")
            self.assertNotIn("«", en)
            self.assertNotIn("»", en)
            self.assertNotIn("...", en)
            self.assertNotRegex(tr, r"(?i)\b(vous|votre|vos)\b")
            self.assertNotRegex(tr, r"(?i)\bsavestate")
            self.assertNotIn("anticrénelage", tr)
            self.assertNotIn("...", tr)

        for en, tr in self.it:
            self.assertNotRegex(tr, r"(?i)schermo\s+(largo|ampio)")
            self.assertNotRegex(tr, r"(?i)\bla\s+3d\b")
            self.assertNotRegex(tr, r"\b(Ibrida|Cubica)\b")
            self.assertNotRegex(tr, r"(?i)\bsavestate")
            self.assertNotRegex(tr, r"(?i)\b(il|questo|i|ai|dei|altri|nessun|un)\s+mod\b")
            self.assertNotRegex(tr, r"(?i)\bavanti veloce\b")
            self.assertNotRegex(tr, r"(?i)\bmenu di pausa\b")
            self.assertNotRegex(tr, r"(?i)\bsincronia verticale\b")
            self.assertNotIn("...", tr)

        for en, tr in self.ja:
            self.assertNotIn("ワイド画面", tr)
            self.assertNotIn("オート", tr)
            self.assertNotIn("ゲームパッド", tr)
            self.assertNotIn("まだ未対応", tr)
            self.assertNotIn("セーブステート", tr)
            self.assertNotIn("DS 本来", tr)
            self.assertNotIn("...", tr)

        for en, tr in self.es:
            self.assertNotRegex(tr, r"(?i)\bsavestate")
            self.assertNotRegex(tr, r"(?i)\bgamepad\b")
            self.assertNotRegex(tr, r"(?i)\busted(?:es)?\b")
            self.assertNotIn("...", tr)
            # Spanish questions must carry an opening inverted question mark.
            if "?" in tr:
                self.assertIn("¿", tr, f"Missing opening ¿ in ES translation for {en!r}: {tr!r}")
            if "!" in tr:
                self.assertIn("¡", tr, f"Missing opening ¡ in ES translation for {en!r}: {tr!r}")

        for en, tr in self.de:
            self.assertNotRegex(tr, r"(?i)\bsavestate")
            self.assertNotRegex(tr, r"(?i)\bgamepad\b")
            self.assertNotRegex(tr, r"\b(Ihr|Ihre|Ihrem|Ihren|Ihrer|Ihres|Ihnen)\b")
            self.assertNotIn("...", tr)
            self.assertNotIn("«", tr)
            self.assertNotIn("»", tr)

        # Check pause_menu.cpp & ie_config.cpp player-facing comments/strings
        for rel in ("pause_menu.cpp", "ie_config.cpp"):
            src = (FRONTEND_DIR / rel).read_text(encoding="utf-8")
            self.assertNotRegex(src, r"(?i)\bfull screen\b")
            self.assertNotIn("«", src)
            self.assertNotIn("»", src)

    def test_japanese_catalogue_glyphs_present_in_embedded_font(self):
        ja_cps = load_embedded_font_codepoints("kJapaneseFont")
        missing: list[tuple[str, str]] = []
        for en, tr in self.ja:
            for ch in tr:
                if ord(ch) >= 0x3000 and ord(ch) not in ja_cps:
                    missing.append((en, ch))
        self.assertEqual(missing, [], f"Japanese glyphs missing from kJapaneseFont: {missing}")

    def test_latin_catalogue_glyphs_present_in_embedded_fonts(self):
        for font_name in ("kTextFont", "kBoldFont", "kTitleFont", "kLabelFont"):
            cps = load_embedded_font_codepoints(font_name)
            for ch in "äöüÄÖÜß":
                self.assertIn(ord(ch), cps, f"German character {ch!r} missing from {font_name}")
            for lang_name, entries in (("fr", self.fr), ("it", self.it), ("es", self.es), ("de", self.de)):
                missing: list[tuple[str, str]] = []
                for en, tr in entries:
                    for ch in tr:
                        if ord(ch) >= 0x20 and ord(ch) not in cps:
                            missing.append((en, ch))
                self.assertEqual(
                    missing,
                    [],
                    f"Glyphs for {lang_name} missing from {font_name}: {missing[:10]}",
                )

    def test_achievements_catalogue_six_languages_and_font_glyphs(self):
        import json

        ach_path = ROOT / "config" / "ie3_eur" / "achievements" / "achievements.json"
        doc = json.loads(ach_path.read_text(encoding="utf-8"))
        items = doc.get("achievements", [])
        self.assertEqual(len(items), 20)
        self.assertEqual(sum(item.get("points", 0) for item in items), 335)
        win_items = [item for item in items if item.get("id") == "story_finished"]
        self.assertEqual(len(win_items), 1)
        self.assertEqual(win_items[0].get("type"), "win")

        ja_cps = load_embedded_font_codepoints("kJapaneseFont")
        latin_fonts = {
            name: load_embedded_font_codepoints(name)
            for name in ("kTextFont", "kBoldFont", "kTitleFont", "kLabelFont")
        }
        missing_ja: list[tuple[str, str, str]] = []
        missing_latin: list[tuple[str, str, str, str, str]] = []
        for item in items:
            aid = item["id"]
            for field in ("name", "description"):
                loc = item[field]
                for lang in ("en", "fr", "it", "ja", "es", "de"):
                    self.assertTrue(loc.get(lang), f"Missing {lang} {field} for {aid}")
                for ch in loc["ja"]:
                    if ord(ch) >= 0x3000 and ord(ch) not in ja_cps:
                        missing_ja.append((aid, field, ch))
                for lang in ("en", "fr", "it", "es", "de"):
                    for ch in loc[lang]:
                        if ord(ch) >= 0x20:
                            for fname, cps in latin_fonts.items():
                                if ord(ch) not in cps:
                                    missing_latin.append((aid, field, lang, fname, ch))
        self.assertEqual(missing_ja, [], f"Achievements JA glyphs missing from kJapaneseFont: {missing_ja}")
        self.assertEqual(missing_latin, [], f"Achievements Latin glyphs missing from embedded fonts: {missing_latin[:10]}")


if __name__ == "__main__":
    unittest.main()
