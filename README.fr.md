# Moteur IE Recomp 3DS : Inazuma Eleven 3

[![Build](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml)
[![Tests](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml)
[![Licence : MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Discord](https://img.shields.io/badge/Discord-IE%20Recomp-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWQhqh8KJU)

🌐 [English](README.md) · **Français** · [Italiano](docs/lang/README.it.md) · [日本語](docs/lang/README.ja.md) · [Español](docs/lang/README.es.md) · [Deutsch](docs/lang/README.de.md)

Un portage natif pour PC d'**Inazuma Eleven 3** (Nintendo 3DS, Europe : *Les Ogres attaquent !*, *Feu Explosif* et *Foudre Céleste*) par **recompilation statique**. Le code ARM du jeu — exécutable principal et modules CRO — est traduit en C à l'avance puis compilé nativement pour le PC. Les services système de la 3DS, le GPU (PICA200) et le processeur sonore (DSP) sont réimplémentés autour. Aucun émulateur, aucun firmware 3DS.

Ce dépôt héberge le moteur 3DS du projet IE Recomp. **Pour jouer, récupère le [launcher IE Recomp](https://github.com/NassCT/ie-recomp/releases/latest)** ([dépôt](https://github.com/NassCT/ie-recomp)). Les jeux Nintendo DS (*Inazuma Eleven* et *Inazuma Eleven 2*) disposent de leur propre moteur.

> [!IMPORTANT]
> **Le jeu n'est pas inclus.** Ce dépôt ne contient aucune donnée ni aucun code du jeu. Utilise le dump décrypté d'une cartouche que tu possèdes : le jeu est extrait, recompilé et compilé localement sur ton PC. Projet de fans à but non lucratif, sans affiliation avec LEVEL-5 ni Nintendo.

> [!NOTE]
> **Aperçu (`0.1.0`, non publiée).** Les **6 cartouches européennes** (*Les Ogres attaquent !*, *Feu Explosif* et *Foudre Céleste* — éditions `EN / FR / DE` et `EN / ES / IT`) sont vérifiées en direct avec l'audio DSP à travers le logo Level-5, l'écran titre localisé, Nouvelle partie, la saisie du nom, la création de sauvegarde et les premières scènes du chapitre 1, sans aucun fichier `shared_font.bin` externe requis (police système de secours SIL OFL 1.1 synthétisée en mémoire).
>
> Principales fonctionnalités déjà en place :
> - **Vidéo et PICA200 :** rastériseur logiciel PICA200 accéléré ×3,15 à ×3,47 au bit près, shaders GPU SPIR-V Vulkan/D3D12 et **Metal MSL 2.3** natifs avec repli logiciel durci, écran large (`Auto`, `16:10`, `16:9`, `21:9`, `Désactivé`), résolution 3D fixe (`×1` à `×4`) et automatique (`Auto`), **test de performance 3D** intégré (`--benchmark` ou menu pause), plafond `30`/`60` i/s, filtre `LCD`, petit écran déplaçable à la souris et **mode deuxième fenêtre** (`second_window`).
> - **Audio et confort :** cadenceur adaptatif (`AudioPacer`) avec fondus anti-clic et journaux propres, **accélération** ×2 à ×10 (`R2` / `Tab` maintenu, `F2` bascule) avec indicateur en incrustation et **captures d'écran PNG `F12`** asynchrones.
> - **Menu pause et commandes :** menu pause IE Recomp en **6 langues** (EN / FR / IT / JA / ES / DE) avec phrases d'aide par option, **schéma interactif de la console 3DS** et raccourcis clavier/manette multi-liaisons (gâchettes et sticks).
> - **Succès et écosystème :** onglet **Succès** et notifications coulissantes avec persistance JSON atomique et prise en charge optionnelle du canal RecompLauncher `RL_SESSION`, présence Discord (RPC) toujours active par IPC local, intégration CLI/INI au launcher sur les 6 éditions (`ie3*.ini`) et empaquetage du kit (`tools/kit.py`).
>
> Des captures d'écran arriveront avec la première version publiée.

## Dumps acceptés (6 cartouches européennes vérifiées)

| Titre de la cartouche | Région · Langues | Code produit | Title ID | État |
|---|---|---|---|---|
| Inazuma Eleven 3 : Les Ogres attaquent ! | EUR · EN / FR / DE | `CTR-P-AXGP` | `00040000000F7F00` | **Aperçu** (vérifié jusqu'au prologue ch. 1) |
| Inazuma Eleven 3: Team Ogre Attacks! *(¡La amenaza del Ogro! / Ogre all'attacco!)* | EUR · EN / ES / IT | `CTR-P-AXGZ` | `00040000000F8000` | **Aperçu** (vérifié jusqu'au prologue ch. 1) |
| Inazuma Eleven 3 : Feu Explosif | EUR · EN / FR / DE | `CTR-P-AXBP` | `00040000000F7B00` | **Aperçu** (vérifié jusqu'au prologue ch. 1) |
| Inazuma Eleven 3: Bomb Blast *(Fuego Explosivo / Fuoco Esplosivo)* | EUR · EN / ES / IT | `CTR-P-AXBZ` | `00040000000F7C00` | **Aperçu** (vérifié jusqu'au prologue ch. 1) |
| Inazuma Eleven 3 : Foudre Céleste | EUR · EN / FR / DE | `CTR-P-AXSP` | `00040000000F7D00` | **Aperçu** (vérifié jusqu'au prologue ch. 1) |
| Inazuma Eleven 3: Lightning Bolt *(Rayo Celeste / Lampo Folgorante)* | EUR · EN / ES / IT | `CTR-P-AXSZ` | `00040000000F7E00` | **Aperçu** (vérifié jusqu'au prologue ch. 1) |

Chaque cartouche affiche son titre d'origine dans sa langue active. Les empreintes SHA-1 vérifiées se trouvent dans [`config/ie3_eur/dumps.json`](config/ie3_eur/dumps.json) et la parité technique des 6 éditions est détaillée dans [`docs/EDITIONS-IE3.md`](docs/EDITIONS-IE3.md).

Pour préparer ton dump depuis ta propre cartouche :
1. Copie la cartouche avec GodMode9 (*Dump cart (trimmed)*).
2. Si le fichier est chiffré, décrypte-le (*Decrypt file*).
3. Place-le dans `dump/`.

<a id="commandes"></a>
<details>
<summary><b>Commandes par défaut</b></summary>

| 3DS | Clavier (positions AZERTY) | Manette |
|---|---|---|
| Pad circulaire | `Z Q S D` | Stick gauche |
| Croix directionnelle | Flèches | Croix directionnelle |
| `A` / `B` / `X` / `Y` | `V` / `C` / `X` / `W` | Boutons par position (disposition Nintendo) |
| `L` / `R` · `ZL` / `ZR` | `A` / `E` · `1` / `3` | Gâchettes hautes · Gâchettes basses |
| Start / Select | `Entrée` / `Maj` ou `Retour arrière` | Start / Back |
| Écran tactile | Souris sur l'écran du bas | — |

Menu pause : `Échap`. Accélération : `Tab` (maintenu), `R2` (maintenu) ou `F2` (bascule). Inverser les écrans : `F4`. Plein écran : `F11`. Capture d'écran : `F12`. Tout est reconfigurable dans `Menu pause › Commandes` (avec le schéma interactif 3DS), le launcher ou `ie3*.ini`.

</details>

## Compilation

<details>
<summary><b>Étapes de compilation</b></summary>

Prérequis : Rust, CMake 3.24+, Ninja, un compilateur C/C++ (Clang, GCC ou MSVC) et SDL3.

```sh
cargo run --release -p ctrx -- --code-only dump/ie3.3ds build/extracted-ie3   # code.bin, exheader, modules CRO
cargo run --release -p recomp -- emit build/extracted-ie3 build/generated-ie3_eur
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target ie3_eur
./build/ie3_eur --play dump/ie3.3ds

ctest --test-dir build --output-on-failure               # tests unitaires C++ (sans dump)
cargo test --workspace                                   # tests unitaires Rust (sans dump)
python3 -m unittest discover -s tools/tests -t tools     # tests Python (sans dump)
python3 tools/check_package.py --git                     # aucune donnée du jeu dans le dépôt
```

Tout ce qui est dans `build/` et `dump/` reste uniquement sur ton PC. [`docs/development/DEVELOPMENT.md`](docs/development/DEVELOPMENT.md) détaille l'architecture, les variables d'environnement et les points de contrôle d'empreintes d'images.

</details>

## Documentation

| Document | Contenu |
|---|---|
| [Développement](docs/development/DEVELOPMENT.md) | organisation, recompilateur, runtime, services HLE, PICA200, DSP, chargement CRO, tests |
| [Intégration launcher](docs/development/LAUNCHER.md) | contrat CLI/INI, police système SIL OFL de secours, création du kit et intégration au launcher IE Recomp |
| [Parité des 6 éditions IE3](docs/EDITIONS-IE3.md) | analyse structurelle vérifiée des 6 cartouches européennes (`code.bin`, modules CRO, `iz::PACKAGE`, sauvegardes) |
| [Notes d'architecture Clockwork](docs/clockwork/ARCHITECTURE.md) | architecture et feuille de route du projet d'origine (référence) |
| [Journal des modifications](CHANGELOG.md) | historique détaillé des changements (en français) |
| [Code et licences tierces](THIRD_PARTY.md) | Clockwork, Zakuro, ctrnative, Dear ImGui, stb, polices SIL OFL 1.1, SDL3 et crates Rust |

## Contribuer

- Ne commite jamais de dumps, fichiers extraits (RomFS, ExeFS, `code.bin`, `.cro`), code C généré, sauvegardes ni sauvegardes rapides. `.gitignore` bloque les cas courants et `tools/check_package.py --git` vérifie les fichiers suivis.
- Branches : `dev` reçoit le travail et les contributions ; `main` contient les versions publiées.
- Retours et rapports de bug : [Discord IE Recomp](https://discord.gg/wWQhqh8KJU).

## Crédits

- [Clockwork](https://github.com/watchmakerers/clockwork) (watchmakerers, MIT) : recompilateur statique, extracteur de dumps et runtime de départ.
- [Zakuro](https://github.com/fearkov/zakuro) (fearkov, MIT) : chargeur de modules CRO et service `ldr:ro`, portés en C++.
- [ctrnative](https://github.com/zeranemesis/ctrnative) (zeranemesis, MIT) : référence pour l'exécution des modules CRO d'*Inazuma Eleven 3*.
- [SDL3](https://libsdl.org) (licence zlib) et [Dear ImGui](https://github.com/ocornut/imgui) (MIT).
- Merci à matheus2x, dont les travaux sur *Inazuma Eleven 3* ont lancé le projet IE Recomp.

## Mentions légales

Le code du moteur est distribué sous [licence MIT](LICENSE). La mention de copyright de Clockwork est conservée, ainsi que celles des composants portés ou intégrés ([`THIRD_PARTY.md`](THIRD_PARTY.md)).

*Inazuma Eleven* et ses personnages appartiennent à LEVEL-5 Inc. Une copie légitime du jeu est requise pour jouer. Les artefacts du jeu recompilé (code C généré, modules et exécutables du jeu) contiennent le code du jeu : ils sont strictement réservés à un usage personnel et ne doivent pas être redistribués.
