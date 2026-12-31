# Moteur IE Recomp 3DS : Inazuma Eleven 3

[![Build](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml)
[![Tests](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml)
[![Licence : MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Discord](https://img.shields.io/badge/Discord-IE%20Recomp-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWQhqh8KJU)

🌐 [English](README.md) · **Français** · [Italiano](docs/lang/README.it.md) · [日本語](docs/lang/README.ja.md) · [Español](docs/lang/README.es.md) · [Deutsch](docs/lang/README.de.md)

<p align="center">
  <img src="docs/media/compare-ie3-future-3ds.webp" width="240" alt="Rue du futur sur Nintendo 3DS : la carte 2D sur l'écran du haut 400×240, la rue en 3D sur l'écran du bas 320×240">
  <img src="docs/media/compare-ie3-future-recomp.webp" width="513" alt="La même scène dans IE Recomp 3DS : rue en 3D ×2 nette en écran large 16:9 avec la carte en petit écran">
  <br><sub><b>À gauche :</b> la Nintendo 3DS (×1, les deux écrans comme sur la console). <b>À droite :</b> la même scène dans le portage : 3D ×2, textures pixel nettes, écran large 16:9 avec petit écran.</sub>
</p>

Un portage natif pour PC d'**Inazuma Eleven 3** (Nintendo 3DS, Europe : *Les Ogres attaquent !*, *Feu Explosif* et *Foudre Céleste*) par **recompilation statique**. Le code ARM du jeu — exécutable principal et modules CRO — est traduit en C à l'avance puis compilé nativement pour le PC. Les services système de la 3DS, le GPU (PICA200) et le processeur sonore (DSP) sont réimplémentés autour. Aucun émulateur, aucun firmware 3DS.

Ce dépôt héberge le moteur 3DS du projet IE Recomp. **Pour jouer, récupère le [launcher IE Recomp](https://github.com/NassCT/ie-recomp/releases/latest)** ([dépôt](https://github.com/NassCT/ie-recomp)). Les jeux Nintendo DS (*Inazuma Eleven* et *Inazuma Eleven 2*) disposent de leur propre moteur.

> [!IMPORTANT]
> **Le jeu n'est pas inclus.** Ce dépôt ne contient aucune donnée ni aucun code du jeu. Utilise le dump décrypté d'une cartouche que tu possèdes : le jeu est extrait, recompilé et compilé localement sur ton PC. Projet de fans à but non lucratif, sans affiliation avec LEVEL-5 ni Nintendo.

<p align="center">
  <img src="docs/media/compare-ie3-ch1-3ds.webp" width="185" alt="Chapitre 1 (rue de Mark) sur Nintendo 3DS à la résolution d'origine ×1">
  <img src="docs/media/compare-ie3-ch1-recomp.webp" width="575" alt="Chapitre 1 (rue de Mark) dans IE Recomp 3DS : 3D ×2 nette en écran large 16:9 à côté de la carte en disposition Hybride">
  <br><sub>Chapitre 1 (rue de Mark) : Nintendo 3DS (×1) et portage en disposition <b>Hybride</b> (3D ×2, textures pixel nettes, écran du bas 16:9 à côté de la carte 5:3).</sub>
</p>

> [!NOTE]
> **Première version : `0.1.0`.** Les **6 cartouches européennes** (*Les Ogres attaquent !*, *Feu Explosif* et *Foudre Céleste* — éditions `EN / FR / DE` et `EN / ES / IT`) sont vérifiées en direct avec l'audio DSP à travers le logo Level-5, l'écran titre localisé, Nouvelle partie, la saisie du nom, la création de sauvegarde et les premières scènes du chapitre 1, sans aucun fichier `shared_font.bin` externe requis (police système de secours SIL OFL 1.1 synthétisée en mémoire). L'histoire de *Les Ogres attaquent !* (`EN / FR / DE`) a été jouée du début jusqu'au générique de fin.
>
> Principales fonctionnalités déjà en place :
> - **Vidéo et PICA200 :** **Écran large** dynamique (`Auto`, `16:10`, `16:9`, `21:9`, `Désactivé`) ciblant l'écran 3D du bas en exploration/match et promouvant automatiquement l'écran du haut en écran large lors des supertechniques 3D et cinématiques (menus 2D centrés en 4:3 avec tactile exact), textures pixel nettes par défaut (`smooth_textures = false`), shaders GPU opaques Early-Z Vulkan et **Metal MSL 2.3** à tampons persistants, décodeur ETC1 rapide et repli logiciel PICA200 au bit près, **Résolution 3D** fixe (`×1`–`×4`) ou `Auto`, **test de performance 3D** (`--benchmark`), plafond `30`/`60` i/s, filtre `LCD`, **petit écran** déplaçable masqué automatiquement quand il est noir en mode Écran unique, et **mode deuxième fenêtre**.
> - **Audio, noyau et confort :** décodage PCM16 borné et rééchantillonnage DSP Catmull-Rom 4 points, cadenceur adaptatif `AudioPacer` sans clic (cible 67 ms au démarrage, fondus de débordement), coalescence des IRQ VBlank GSP, cache d'appels CRO et transferts GSP/Y2R sans verrou, **accélération** ×2–×10 (`R2` / `Tab` maintenu, `F2` bascule) et **captures PNG `F12`** asynchrones.
> - **Menu pause et commandes :** **Menu pause** à deux colonnes pilotable entièrement à la manette (comme sur DS : `LB`/`RB`, confirmation avant redémarrage/sortie) en **6 langues** (EN / FR / IT / JA / ES / DE), phrases d'aide par option, **schéma interactif 3DS** et raccourcis clavier/manette multi-liaisons.
> - **Succès, Discord et mods :** **32 succès (585 pts)** en 6 langues avec sondage RAM à 10 Hz, validation 4-CRC32 des sauvegardes (`ina3{O,B,S}_save.dat`), persistance JSON atomique et canal RecompLauncher `RL_SESSION` optionnel ; présence Discord (RPC) riche toujours active par IPC local (Écran titre, Prologue / Chapitre 1–10 + lieu, score en direct des défis 4v4 et matchs 11v11, Crédits, Après-jeu) ; prise en charge des **packs de textures HD** et mods RomFS (`hd/textures/`, `textures/`, `[mods] enabled`) ; intégration CLI/INI sur les 6 éditions (`ie3*.ini`) et empaquetage du kit (`tools/kit.py`).

## Dumps acceptés (6 cartouches européennes vérifiées)

| Titre de la cartouche | Région · Langues | Code produit | Title ID | État |
|---|---|---|---|---|
| Inazuma Eleven 3 : Les Ogres attaquent ! | EUR · EN / FR / DE | `CTR-P-AXGP` | `00040000000F7F00` | **Jouable** (histoire jouée jusqu'au bout) |
| Inazuma Eleven 3: Team Ogre Attacks! *(¡La amenaza del Ogro! / Ogre all'attacco!)* | EUR · EN / ES / IT | `CTR-P-AXGZ` | `00040000000F8000` | **Jouable** (premières scènes du ch. 1 jouées) |
| Inazuma Eleven 3 : Feu Explosif | EUR · EN / FR / DE | `CTR-P-AXBP` | `00040000000F7B00` | **Jouable** (premières scènes du ch. 1 jouées) |
| Inazuma Eleven 3: Bomb Blast *(Fuego Explosivo / Fuoco Esplosivo)* | EUR · EN / ES / IT | `CTR-P-AXBZ` | `00040000000F7C00` | **Jouable** (premières scènes du ch. 1 jouées) |
| Inazuma Eleven 3 : Foudre Céleste | EUR · EN / FR / DE | `CTR-P-AXSP` | `00040000000F7D00` | **Jouable** (premières scènes du ch. 1 jouées) |
| Inazuma Eleven 3: Lightning Bolt *(Rayo Celeste / Lampo Folgorante)* | EUR · EN / ES / IT | `CTR-P-AXSZ` | `00040000000F7E00` | **Jouable** (premières scènes du ch. 1 jouées) |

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

Menu pause : `Échap`. Accélération : `Tab` (maintenu), `R2` (maintenu) ou `F2` (bascule). Retour en arrière : `R` ou `L2` (maintenu). Sauvegarde rapide / chargement rapide : `F5` / `F9` dans l'emplacement choisi (`F6` / `F7` le changent ; six emplacements avec leur image dans `Menu pause › Sauvegardes rapides`). Inverser les écrans : `F4`. Plein écran : `F11`. Capture d'écran : `F12`. Tout est reconfigurable dans `Menu pause › Commandes` (avec le schéma interactif 3DS), le launcher ou `ie3*.ini`.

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
| [Format de sauvegarde et RAM IE3](docs/IE3-SAVE.md) | format 65 536 octets 4-CRC32 `ina3{O,B,S}_save.dat`, encodage texte EU/Shift-JIS et adresses RAM fixes d'`ina_main3ogre.cro` |
| [Ombres douces d'IE3](docs/IE3-SOFT-SHADOWS.md) | `[video] lighting = soft`, un essai : moins de lumière là où les surfaces sont proches, avec les deux rendus |
| [Noms en image d'IE3](docs/IE3-IMAGES.md) | les noms de supertechniques et d'équipes que le jeu montre en image ; `tools/ie3_images.py` : export, import, nouveaux noms dessinés dans le style du jeu |
| [Données du jeu IE3](docs/IE3-DATA.md) | statistiques et supertechniques des joueurs (`unitstat.dat` caché, décodé), `command.dat`, `team.pkb` ; `tools/ie3_data.py` : export, mod et randomiseur à graine |
| [Mods et packs de textures HD](docs/MODS.md) | export des textures (`YW2_DUMP_HD=1`), dossiers `hd/textures/` et `textures/`, `mod.ini`, intégration launcher `.zip` et `[mods] enabled`, cache/filtrage GPU |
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

Le code du moteur est distribué sous [licence MIT](LICENSE). La mention de copyright de Clockwork est conservée, ainsi que celles des composants portés ou intégrés ([`THIRD_PARTY.md`](THIRD_PARTY.md)). Les captures d'écran dans `docs/media/` montrent le jeu de LEVEL-5.

*Inazuma Eleven* et ses personnages appartiennent à LEVEL-5 Inc. Une copie légitime du jeu est requise pour jouer. Les artefacts du jeu recompilé (code C généré, modules et exécutables du jeu) contiennent le code du jeu : ils sont strictement réservés à un usage personnel et ne doivent pas être redistribués.
