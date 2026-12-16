# Moteur IE Recomp 3DS : Inazuma Eleven 3

[![Build](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml)
[![Tests](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml)
[![Licence : MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Discord](https://img.shields.io/badge/Discord-IE%20Recomp-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWQhqh8KJU)

🌐 Langues : [English](README.md) · **Français**

Un portage natif pour PC d'**Inazuma Eleven 3** (Nintendo 3DS, Europe : *Feu Explosif* / *Bomb Blast*, *Foudre Céleste* / *Lightning Bolt* et *Les Ogres attaquent !* / *Team Ogre Attacks!*) par **recompilation statique**. Le code ARM du jeu (exécutable principal et modules CRO) est traduit en C à l'avance puis compilé pour le PC. Les services système de la 3DS, le GPU (PICA200) et le processeur sonore (DSP) sont réimplémentés autour. Aucun émulateur, aucun firmware 3DS.

Ce dépôt héberge le moteur 3DS du projet IE Recomp. **Le launcher est [IE Recomp](https://github.com/NassCT/ie-recomp)**. Les jeux Nintendo DS (*Inazuma Eleven 1* et *2*) disposent de leur propre moteur.

> [!IMPORTANT]
> **Le jeu n'est pas inclus.** Ce dépôt ne contient aucune donnée ni aucun code du jeu. Apportez le dump décrypté d'une cartouche que vous possédez : le jeu est extrait, recompilé et compilé localement sur votre PC. Projet de fans à but non lucratif, sans affiliation avec LEVEL-5 ni Nintendo.

> [!NOTE]
> **Travail en cours (0.1.0, non publiée).** Sur *Les Ogres attaquent !* (Europe : En/Fr/De), le jeu démarre et tourne avec le son à travers le logo Level-5, l'écran titre, Nouvelle partie, la saisie du nom et la première scène dans la rue — sans aucun fichier `shared_font.bin` externe requis (police système de secours SIL OFL synthétisée en mémoire).
>
> Principales fonctionnalités déjà en place :
> - Cadenceur audio adaptatif (`AudioPacer`) avec fondus anti-clic et journaux compatibles avec le dépannage RecompLauncher ;
> - Écran large (`Auto`, `16:10`, `16:9`, `21:9`, `Désactivé`), résolution 3D fixe (`×1` à `×4`) et automatique (`Auto`), plafond `30`/`60` i/s, filtre `LCD` et petit écran PiP déplaçable à la souris ;
> - Menu pause en jeu au style IE Recomp (EN/FR/IT/JA) avec phrases d'aide par option, raccourcis clavier/manette multi-liaisons (gâchettes et sticks) et accélération ×2 à ×10 (`R2` / `Tab` maintenu, `F2` bascule) ;
> - Présence Discord (RPC) toujours active par IPC local, intégration CLI/INI au launcher (`ie3ogre.ini`, `ie3bomb.ini`, `ie3spark.ini`) et empaquetage du kit (`tools/kit.py`).
>
> Des captures d'écran arriveront avec la première version publiée.

## Dumps acceptés

| Jeu | Code produit | Title ID | Avancement |
|---|---|---|---|
| Inazuma Eleven 3 : Team Ogre Attacks! (Europe, En/Fr/De) | `CTR-P-AXGP` | `00040000000F7F00` | première scène |
| Inazuma Eleven 3 : Bomb Blast (Europe, En/Fr/De) | `CTR-P-AXBP` | `00040000000F7B00` | non testé |
| Inazuma Eleven 3 : Lightning Bolt (Europe, En/Fr/De) | `CTR-P-AXSP` | `00040000000F7D00` | non testé |

Les cartouches anglais, espagnol et italien (`AXGZ`, `AXBZ`, `AXSZ`) viendront ensuite. La liste complète se trouve dans [`config/ie3_eur/dumps.json`](config/ie3_eur/dumps.json).

Pour préparer votre dump :
1. Copiez la cartouche avec GodMode9 (*Dump cart (trimmed)*).
2. Si le fichier est chiffré, décryptez-le (*Decrypt file*).
3. Placez-le dans `dump/`.

Autres langues : [English](README.md).

## Compilation

<details>
<summary><b>Étapes de compilation</b></summary>

Prérequis : Rust, CMake 3.24+, Ninja, un compilateur C/C++ (Clang, GCC ou MSVC), SDL3, libcurl et libarchive.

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

Tout ce qui est dans `build/` et `dump/` reste uniquement sur votre PC. [`docs/development/DEVELOPMENT.md`](docs/development/DEVELOPMENT.md) détaille l'architecture, les variables d'environnement et les points de contrôle d'empreintes d'images.

</details>

## Documentation

| Document | Contenu |
|---|---|
| [Développement](docs/development/DEVELOPMENT.md) | organisation, recompilateur, runtime, services HLE, PICA200, DSP, chargement CRO, tests |
| [Intégration launcher](docs/development/LAUNCHER.md) | contrat CLI/INI, police système SIL OFL de secours, création du kit et intégration au launcher IE Recomp |
| [Notes d'architecture Clockwork](docs/clockwork/ARCHITECTURE.md) | architecture et feuille de route du projet d'origine |
| [Journal des modifications](CHANGELOG.md) | historique des changements (en français) |
| [Code et licences tierces](THIRD_PARTY.md) | Clockwork, Zakuro, ctrnative, Dear ImGui, polices SIL OFL 1.1 et bibliothèques |

## Contribuer

- Ne commitez jamais aucun de ces éléments :
  - dumps de cartouche ;
  - fichiers extraits (RomFS, ExeFS, `code.bin`, `.cro`) ;
  - code C généré ;
  - sauvegardes ou sauvegardes rapides.

  `.gitignore` bloque les cas courants et `tools/check_package.py --git` vérifie le dépôt.
- Branches : `dev` reçoit le travail et les contributions ; `main` contient les versions publiées.
- Retours et rapports de bug sur le [Discord IE Recomp](https://discord.gg/wWQhqh8KJU).

## Crédits

- [Clockwork](https://github.com/watchmakerers/clockwork) (watchmakerers, MIT) : ce moteur part de son recompilateur statique, de son extracteur de dumps et de son runtime.
- [Zakuro](https://github.com/fearkov/zakuro) (fearkov, MIT) : le chargeur de modules CRO et `ldr:ro`, portés en C++.
- [ctrnative](https://github.com/zeranemesis/ctrnative) (zeranemesis, MIT) : référence pour l'exécution des modules d'*Inazuma Eleven 3*.
- [SDL3](https://libsdl.org) et [Dear ImGui](https://github.com/ocornut/imgui).
- Merci à matheus2x, dont les travaux sur *Inazuma Eleven 3* ont lancé le projet IE Recomp.

## Mentions légales

Le code du moteur est distribué sous [licence MIT](LICENSE). La mention de copyright de Clockwork est conservée, ainsi que celles des projets portés ([`THIRD_PARTY.md`](THIRD_PARTY.md)).

*Inazuma Eleven* et ses personnages appartiennent à LEVEL-5 Inc. Une copie légitime du jeu est requise pour jouer. Le jeu recompilé (code C généré, modules et exécutables du jeu) contient le code du jeu : il est strictement réservé à un usage personnel et ne doit pas être redistribué.
