# IE Recomp Engine 3DS: Inazuma Eleven 3

[![Build](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml)
[![Tests](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml)
[![Lizenz: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](../../LICENSE)
[![Discord](https://img.shields.io/badge/Discord-IE%20Recomp-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWQhqh8KJU)

🌐 [English](../../README.md) · [Français](../../README.fr.md) · [Italiano](README.it.md) · [日本語](README.ja.md) · [Español](README.es.md) · **Deutsch**

Ein nativer PC-Port von **Inazuma Eleven 3** (Nintendo 3DS, Europa: *Team Oger greift an!*, *Explosion* und *Kettenblitz*) durch **statische Rekompilierung**. Der ARM-Code des Spiels — Hauptprogramm und CRO-Module — wird vorab in C übersetzt und nativ für den PC kompiliert. Die 3DS-Systemdienste, die GPU (PICA200) und der Tonprozessor (DSP) werden darum herum neu implementiert. Kein Emulator, keine 3DS-Firmware.

Dieses Repository enthält die 3DS-Engine des IE-Recomp-Projekts. **Zum Spielen lade den [IE Recomp Launcher](https://github.com/NassCT/ie-recomp/releases/latest) herunter** ([Repository](https://github.com/NassCT/ie-recomp)). Die Nintendo-DS-Spiele (*Inazuma Eleven* und *Inazuma Eleven 2*) verwenden eine eigene Engine.

> [!IMPORTANT]
> **Das Spiel ist nicht enthalten.** Dieses Repository enthält weder Spieldaten noch Spielcode. Verwende einen entschlüsselten Dump deines eigenen Spielmoduls: Das Spiel wird lokal auf deinem PC entpackt, rekompiliert und kompiliert. Nicht-kommerzielles Fanprojekt ohne Verbindung zu LEVEL-5 oder Nintendo.

> [!NOTE]
> **Vorschau (`0.1.0`, noch nicht veröffentlicht).** Alle **6 europäischen Spielmodule** (*Team Oger greift an!*, *Explosion* und *Kettenblitz* — Ausgaben `EN / FR / DE` und `EN / ES / IT`) wurden live mit DSP-Ton vom Level-5-Logo über den lokalisierten Titelbildschirm, Neues Spiel, Namenseingabe und Spielstand-Anlage bis zu den ersten Szenen von Kapitel 1 getestet — ganz ohne externe `shared_font.bin` (im Speicher erzeugte SIL-OFL-1.1-Systemschrift).
>
> Bereits vorhandene Funktionen:
> - **Video und PICA200:** bitidentisch um ×3,15–×3,47 beschleunigter PICA200-Software-Rasterisierer, Vulkan/D3D12-SPIR-V- und native **Metal-MSL-2.3**-Shader mit abgesichertem Software-Fallback, **Breitbild** (`Auto`, `16:10`, `16:9`, `21:9`, `Aus`), feste (`×1`–`×4`) und dynamische `Auto`-**3D-Auflösung**, integrierter 3D-Leistungsbenchmark (`--benchmark` oder Pausenmenü), `30`/`60`-fps-Grenze, `LCD`-Bildschirmfilter, per Maus verschiebbares **Bild-in-Bild** und **Zweitfenster-Modus** (`second_window`).
> - **Ton und Komfort:** adaptiver `AudioPacer` mit Knack-Schutz-Fades und sauberen Protokollen, **Vorspulen** ×2–×10 (`R2` / `Tab` gedrückt halten, `F2` umschalten) mit Einblendung sowie asynchrone **`F12`-PNG-Screenshots**.
> - **Pausenmenü und Steuerung:** IE-Recomp-Pausenmenü in **6 Sprachen** (EN / FR / IT / JA / ES / DE) mit Hilfetexten pro Option, **interaktivem Nintendo-3DS-Schaubild** und Mehrfachbelegungen für Tastatur und Controller.
> - **Erfolge und Ökosystem:** Reiter **Erfolge** und Einblendungen mit atomarer JSON-Speicherung sowie optionaler RecompLauncher-`RL_SESSION`-Anbindung, immer aktive Discord Rich Presence über lokales IPC, Launcher-CLI/INI-Integration für alle 6 Ausgaben (`ie3*.ini`) und Kit-Erstellung (`tools/kit.py`).
>
> Screenshots folgen mit der ersten veröffentlichten Version.

## Unterstützte Dumps (6 geprüfte europäische Module)

| Modultitel | Region · Sprachen | Produktcode | Title ID | Status |
|---|---|---|---|---|
| Inazuma Eleven 3: Team Oger greift an! | EUR · EN / FR / DE | `CTR-P-AXGP` | `00040000000F7F00` | **Vorschau** (bis Kap.-1-Prolog geprüft) |
| Inazuma Eleven 3: Team Ogre Attacks! *(¡La amenaza del Ogro! / Ogre all'attacco!)* | EUR · EN / ES / IT | `CTR-P-AXGZ` | `00040000000F8000` | **Vorschau** (bis Kap.-1-Prolog geprüft) |
| Inazuma Eleven 3: Explosion | EUR · EN / FR / DE | `CTR-P-AXBP` | `00040000000F7B00` | **Vorschau** (bis Kap.-1-Prolog geprüft) |
| Inazuma Eleven 3: Bomb Blast *(Fuego Explosivo / Fuoco Esplosivo)* | EUR · EN / ES / IT | `CTR-P-AXBZ` | `00040000000F7C00` | **Vorschau** (bis Kap.-1-Prolog geprüft) |
| Inazuma Eleven 3: Kettenblitz | EUR · EN / FR / DE | `CTR-P-AXSP` | `00040000000F7D00` | **Vorschau** (bis Kap.-1-Prolog geprüft) |
| Inazuma Eleven 3: Lightning Bolt *(Rayo Celeste / Lampo Folgorante)* | EUR · EN / ES / IT | `CTR-P-AXSZ` | `00040000000F7E00` | **Vorschau** (bis Kap.-1-Prolog geprüft) |

Jedes Spielmodul nutzt seinen Originaltitel in der gewählten Modulsprache. Die geprüften SHA-1-Prüfsummen stehen in [`config/ie3_eur/dumps.json`](../../config/ie3_eur/dumps.json); der strukturelle Vergleich aller 6 Ausgaben ist in [`docs/EDITIONS-IE3.md`](../EDITIONS-IE3.md) dokumentiert.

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
