# IE Recomp Engine 3DS: Inazuma Eleven 3

[![Build](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml)
[![Tests](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml)
[![Lizenz: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](../../LICENSE)
[![Discord](https://img.shields.io/badge/Discord-IE%20Recomp-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWQhqh8KJU)

🌐 [English](../../README.md) · [Français](../../README.fr.md) · [Italiano](README.it.md) · [日本語](README.ja.md) · [Español](README.es.md) · **Deutsch**

<p align="center">
  <img src="../media/compare-ie3-future-3ds.webp" width="240" alt="Zukunftsstraße auf dem Nintendo 3DS: 2D-Karte auf dem oberen 400×240-Bildschirm, 3D-Straße auf dem unteren 320×240-Bildschirm">
  <img src="../media/compare-ie3-future-recomp.webp" width="513" alt="Dieselbe Szene in IE Recomp 3DS: scharfes 3D ×2 in 16:9-Breitbild mit Karte als Bild-in-Bild">
  <br><sub><b>Links:</b> Nintendo 3DS (×1, beide Bildschirme wie auf der Konsole). <b>Rechts:</b> dieselbe Szene im Port: 3D ×2, scharfe Pixel-Texturen, Breitbild 16:9 mit Bild-in-Bild.</sub>
</p>

Ein nativer PC-Port von **Inazuma Eleven 3** (Nintendo 3DS, Europa: *Team Oger greift an!*, *Explosion* und *Kettenblitz*) durch **statische Rekompilierung**. Der ARM-Code des Spiels — Hauptprogramm und CRO-Module — wird vorab in C übersetzt und nativ für den PC kompiliert. Die 3DS-Systemdienste, die GPU (PICA200) und der Tonprozessor (DSP) werden darum herum neu implementiert. Kein Emulator, keine 3DS-Firmware.

Dieses Repository enthält die 3DS-Engine des IE-Recomp-Projekts. **Zum Spielen lade den [IE Recomp Launcher](https://github.com/NassCT/ie-recomp/releases/latest) herunter** ([Repository](https://github.com/NassCT/ie-recomp)). Die Nintendo-DS-Spiele (*Inazuma Eleven* und *Inazuma Eleven 2*) verwenden eine eigene Engine.

> [!IMPORTANT]
> **Das Spiel ist nicht enthalten.** Dieses Repository enthält weder Spieldaten noch Spielcode. Verwende einen entschlüsselten Dump deines eigenen Spielmoduls: Das Spiel wird lokal auf deinem PC entpackt, rekompiliert und kompiliert. Nicht-kommerzielles Fanprojekt ohne Verbindung zu LEVEL-5 oder Nintendo.

<p align="center">
  <img src="../media/compare-ie3-ch1-3ds.webp" width="185" alt="Kapitel 1 (Marks Straße) auf dem Nintendo 3DS in Originalauflösung ×1">
  <img src="../media/compare-ie3-ch1-recomp.webp" width="575" alt="Kapitel 1 (Marks Straße) in IE Recomp 3DS: scharfes 3D ×2 in 16:9 neben der Karte in der Hybrid-Anordnung">
  <br><sub>Kapitel 1 (Marks Straße): Nintendo 3DS (×1) und der Port in der <b>Hybrid</b>-Anordnung (3D ×2, scharfe Pixel-Texturen, 16:9-Unterbildschirm neben der 5:3-Karte).</sub>
</p>

> [!NOTE]
> **Vorschau (`0.1.0`, noch nicht veröffentlicht).** Alle **6 europäischen Spielmodule** (*Team Oger greift an!*, *Explosion* und *Kettenblitz* — Ausgaben `EN / FR / DE` und `EN / ES / IT`) wurden live mit DSP-Ton vom Level-5-Logo über den lokalisierten Titelbildschirm, Neues Spiel, Namenseingabe und Spielstand-Anlage bis zu den ersten Szenen von Kapitel 1 getestet — ganz ohne externe `shared_font.bin` (im Speicher erzeugte SIL-OFL-1.1-Systemschrift). Die Story von *Team Oger greift an!* (`EN / FR / DE`) wurde vom Anfang bis ins letzte Kapitel 10 gespielt, aber noch nicht bis zum Ende.
>
> Bereits vorhandene Funktionen:
> - **Video und PICA200:** dynamisches **Breitbild** (`Auto`, `16:10`, `16:9`, `21:9`, `Aus`) auf dem unteren 3D-Bildschirm bei Erkundung und Spielen mit automatischer Umschaltung auf den oberen Bildschirm in Breitbild bei 3D-Spezialtechniken und Zwischensequenzen (2D-Menüs bleiben zentriert in 4:3 mit exakter Touch-Zuordnung), scharfe Pixel-Texturen als Standard (`smooth_textures = false`), opake Early-Z-Vulkan- und native **Metal-MSL-2.3**-Shader mit persistenten Puffern, schneller Block-ETC1-Dekodierung und bitidentischem Software-Fallback, feste (`×1`–`×4`) oder dynamische `Auto`-**3D-Auflösung**, integrierter 3D-Benchmark (`--benchmark`), `30`/`60`-fps-Grenze, `LCD`-Bildschirmfilter, verschiebbares **Bild-in-Bild** mit automatischem Ausblenden bei schwarzem Zweitbild im Einzelbild-Modus, sowie **Zweitfenster-Modus**.
> - **Ton, Runtime und Komfort:** begrenztes PCM16-Streaming mit 4-Tap-Catmull-Rom-DSP-Resampling, klickfreier adaptiver `AudioPacer` (67 ms Startziel und Überlauf-Fades), zusammengeführte GSP-VBlank-IRQs, CRO-Aufrufcache und entsperrte GSP/Y2R-Transfers, **Vorspulen** ×2–×10 (`R2` / `Tab` gedrückt halten, `F2` umschalten) sowie asynchrone **`F12`-PNG-Screenshots**.
> - **Pausenmenü und Steuerung:** zweispaltiges **Pausenmenü** mit vollständiger Controller-Navigation wie auf dem DS (`LB`/`RB`, Bestätigungsdialog) in **6 Sprachen** (EN / FR / IT / JA / ES / DE) mit Hilfetexten pro Option, **interaktivem Nintendo-3DS-Schaubild** und Mehrfachbelegungen für Tastatur und Controller.
> - **Erfolge, Discord und Mods:** **20 Erfolge (335 Pkt.)** in 6 Sprachen mit 10-Hz-Live-RAM-Abfrage, 4-CRC32-Spielstandprüfung (`ina3{O,B,S}_save.dat`), atomarer JSON-Speicherung und optionaler RecompLauncher-`RL_SESSION`-Anbindung; immer aktive, detailreiche Discord Rich Presence über lokales IPC (Titelbildschirm, Prolog / Kapitel 1–10 samt Ort, Live-Spielstand bei 4v4-Duellen und 11v11-Spielen, Abspann, Post-Game); Unterstützung für **HD-Texturpakete** und RomFS-Mods (`hd/textures/`, `textures/`, `[mods] enabled`); Launcher-CLI/INI-Integration für alle 6 Ausgaben (`ie3*.ini`) und Kit-Erstellung (`tools/kit.py`).

## Unterstützte Dumps (6 geprüfte europäische Module)

| Modultitel | Region · Sprachen | Produktcode | Title ID | Status |
|---|---|---|---|---|
| Inazuma Eleven 3: Team Oger greift an! | EUR · EN / FR / DE | `CTR-P-AXGP` | `00040000000F7F00` | **Vorschau** (Story bis Kap. 10 gespielt, nicht bis zum Ende) |
| Inazuma Eleven 3: Team Ogre Attacks! *(¡La amenaza del Ogro! / Ogre all'attacco!)* | EUR · EN / ES / IT | `CTR-P-AXGZ` | `00040000000F8000` | **Vorschau** (bis Kap.-1-Prolog geprüft) |
| Inazuma Eleven 3: Explosion | EUR · EN / FR / DE | `CTR-P-AXBP` | `00040000000F7B00` | **Vorschau** (bis Kap.-1-Prolog geprüft) |
| Inazuma Eleven 3: Bomb Blast *(Fuego Explosivo / Fuoco Esplosivo)* | EUR · EN / ES / IT | `CTR-P-AXBZ` | `00040000000F7C00` | **Vorschau** (bis Kap.-1-Prolog geprüft) |
| Inazuma Eleven 3: Kettenblitz | EUR · EN / FR / DE | `CTR-P-AXSP` | `00040000000F7D00` | **Vorschau** (bis Kap.-1-Prolog geprüft) |
| Inazuma Eleven 3: Lightning Bolt *(Rayo Celeste / Lampo Folgorante)* | EUR · EN / ES / IT | `CTR-P-AXSZ` | `00040000000F7E00` | **Vorschau** (bis Kap.-1-Prolog geprüft) |

Jedes Spielmodul nutzt seinen Originaltitel in der gewählten Modulsprache. Die geprüften SHA-1-Prüfsummen stehen in [`config/ie3_eur/dumps.json`](../../config/ie3_eur/dumps.json); die technische Dokumentation umfasst den Vergleich aller 6 Ausgaben ([`docs/EDITIONS-IE3.md`](../EDITIONS-IE3.md)), das Spielstandformat und die RAM-Adressen ([`docs/IE3-SAVE.md`](../IE3-SAVE.md)) sowie die Anleitung für Mods und HD-Texturpakete ([`docs/MODS.md`](../MODS.md)); die Spieldaten (Werte der Spieler, Spezialtechniken, Teams, `tools/ie3_data.py` mit Randomizer) stehen in [`docs/IE3-DATA.md`](../IE3-DATA.md).

So bereitest du den Dump deines eigenen Spielmoduls vor:
1. Modul mit GodMode9 auslesen (*Dump cart (trimmed)*).
2. Falls verschlüsselt, entschlüsseln (*Decrypt file*).
3. In `dump/` ablegen.

## Kompilierung und Steuerung

Voraussetzungen: Rust, CMake 3.24+, Ninja, ein C/C++-Compiler (Clang, GCC oder MSVC) und SDL3. Die vollständige Bauanleitung und alle Tasten stehen in der [englischen README](../../README.md#controls) sowie in [`docs/development/DEVELOPMENT.md`](../development/DEVELOPMENT.md).

Kurzbefehle: Pausenmenü `Esc`, Vorspulen `Tab` / `R2` (gedrückt halten) oder `F2`, Bildschirme tauschen `F4`, Vollbild `F11`, Screenshot `F12`.

## Danksagung und rechtliche Hinweise

- [Clockwork](https://github.com/watchmakerers/clockwork) (watchmakerers, MIT): Basis für statischen Rekompilierer, Dump-Entpacker und Runtime.
- [Zakuro](https://github.com/fearkov/zakuro) (fearkov, MIT): CRO-Modullader und `ldr:ro`-Dienst, nach C++ portiert.
- [ctrnative](https://github.com/zeranemesis/ctrnative) (zeranemesis, MIT): Referenz für die Ausführung der CRO-Module von *Inazuma Eleven 3*.
- [SDL3](https://libsdl.org) (zlib-Lizenz), [Dear ImGui](https://github.com/ocornut/imgui) (MIT) sowie matheus2x.

Der Code der Engine steht unter der [MIT-Lizenz](../../LICENSE) (vollständige Drittanbieter-Hinweise in [`THIRD_PARTY.md`](../../THIRD_PARTY.md)). *Inazuma Eleven* und seine Charaktere gehören LEVEL-5 Inc. Zum Spielen wird eine rechtmäßige Kopie des Spiels benötigt; rekompilierte Spielartefakte enthalten Spielcode und sind ausschließlich für den persönlichen Gebrauch bestimmt.
