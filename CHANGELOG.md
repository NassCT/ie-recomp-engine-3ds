# Journal des modifications : moteur IE Recomp 3DS (Inazuma Eleven 3)

Ce fichier liste les modifications notables du moteur 3DS. Il est tenu au format [Keep a Changelog](https://keepachangelog.com/fr/) ; les versions suivent [SemVer](https://semver.org/lang/fr/).

Le point de départ est [Clockwork](https://github.com/watchmakerers/clockwork) (licence MIT), commit `422e07e`. La feuille de route, les décisions et les règles de travail sont dans le dépôt chapeau, [NassCT/ie-recomp-projet](https://github.com/NassCT/ie-recomp-projet) (point 7.1).

## [Non publié]

### Ajouté
- **Inazuma Eleven 3 (Europe)** : nouvel exécutable `ie3_eur` pour les cartouches anglais, français et allemand de *Bomb Blast*, *Lightning Bolt* et *Team Ogre Attacks!*. Il les reconnaît par leur title ID (`games.h`, `config/ie3_eur/dumps.json`). *Team Ogre Attacks!* va jusqu'à la première scène :
  - logo Level-5 ;
  - écran titre ;
  - Nouvelle partie ;
  - saisie du nom ;
  - rue du futur.
- **Modules CRO** : le jeu charge son code principal (`ina_main3ogre`) et ses menus (`ina_menu`) comme modules.
  - `ctrx --code-only` garde les modules de la RomFS.
  - `recomp` les traduit en C indépendant de la position. Chaque module est compilé comme s'il était chargé à 0, et le C passe par un pointeur de base.
  - Le runtime a un service `ldr:ro` : LoadCRO, UnloadCRO, relocations, imports et exports entre modules, `__aeabi_atexit` lié à `nnroAeabiAtexit_`. Le chargeur vient de Zakuro (MIT, `THIRD_PARTY.md`).
- **Système de tâches de Level-5** : le jeu change de pile pour passer d'une tâche à l'autre. `recomp` reconnaît ses fonctions et le runtime fait tourner chaque tâche dans une fibre (`ucontext` ; fibres Win32 sous Windows).
- **Préemption dans les boucles** : une boucle qui attend un autre thread rend la main quand un thread plus prioritaire est prêt. Avant, le jeu restait bloqué après le chargement d'`ina_menu`.
- **ControlMemory MAP et UNMAP** : utilisés par le jeu pour les piles de ses threads.
- **APT** : réponses à GetStartupArgument et GetSharedFont.
- **Empreintes d'images** : `YW2_FRAME_HASHES=fichier[:n]` écrit une empreinte de chaque écran toutes les n images. `tools/check_hashes.py` vérifie les points de contrôle de `config/ie3_eur/checkpoints.json` : écran noir au démarrage, puis écran titre avant l'image 3000.
- **Son** : la musique et les effets d'Inazuma Eleven 3 passent par le DSP émulé.
  - Le jeu mélange tout sur le processeur, dans un anneau de 1920 échantillons que le DSP joue en boucle.
  - L'horloge du DSP attend maintenant que le jeu ait répondu à l'image audio précédente avant de jouer la suivante, puis rattrape son retard. Avant, quand le thread du son du jeu répondait en retard, la musique sautait 1920 échantillons toutes les quelques secondes.
  - Vérifié sans carte son, sur un enregistrement (`YW2_DUMP_AUDIO`) : le jingle Level-5, la chanson d'ouverture et la musique de l'écran titre suivent les fichiers du jeu, et 42 secondes de musique titre passent sans saut.
- **`tools/check_audio.py`** : vérifie le son d'un essai à partir de son WAV (niveau, silence, spectre, durée comparée aux images jouées) et, avec numpy, le compare à un enregistrement du même morceau pour trouver les sauts. Testé sur des sons fabriqués, sans données du jeu.
- **Organisation du dépôt**, comme le moteur DS :
  - `VERSION` ;
  - `tools/check_package.py` (aucune donnée du jeu dans un paquet ni dans le dépôt) ;
  - tests `tools/tests` et `cargo test` ;
  - CI de compilation et de tests sous Linux et Windows (macOS seulement avec la variable `MACOS_KIT`) ;
  - README en anglais et en français ;
  - `docs/development/DEVELOPMENT.md`.

- **Jeu scripté sans fenêtre** : `YW2_CONTROL` marche aussi sans fenêtre (captures des deux écrans). Les durées peuvent se compter en images dessinées par le jeu (`3g`) ; `until` attend qu'un écran ait une empreinte donnée, `mark` note les empreintes des deux écrans. `tools/ie3_play.py` joue un script avec une sauvegarde neuve et vérifie les empreintes attendues ; premier script : `config/ie3_eur/scripts/name_entry.txt` (Nouvelle partie, nom « Mark », Valider).

- **Horloge fixe pour les tests** (`YW2_FIXED_CLOCK=1`) : l'horloge du système est celle du jeu. Elle avance de 1 µs à chaque SVC et de 40 cycles à chaque tour de boucle du code du jeu ; les minuteries (VBlank, HID, DSP, attentes du jeu) se déclenchent là où en est le thread qui tourne ; quand tous les threads attendent, elle saute à la minuterie suivante. Trois essais lancés en même temps sur une machine chargée donnent les mêmes empreintes d'images, à l'octet près, et l'ouverture complète (écran titre à l'image 6848).

- **Plan d'intégration au launcher** (`docs/development/LAUNCHER.md`) : reconnaissance du dump (NCSD, décrypté, title ID, complet), compilation sur le PC du joueur avec le kit, lancement avec `ie3ogre.ini`, sauvegardes, police système, ce qui reste à écrire dans le moteur.
- **Intégration au launcher IE Recomp** :
  - Options CLI et variables d'environnement compatibles avec le launcher (`--data-dir` / `NTR_DATA_DIR`, `--shots-dir` / `NTR_SHOTS_DIR`, `--config` / `NTR_CONFIG`, `--module-dir` / `IE3_MODULE_DIR`, `NTR_RESTART_EXIT_CODE`) et sauvegardes rangées dans `saves/<stem>/`.
  - Configuration INI IE Recomp (`ie3ogre.ini`, `ie3bomb.ini`, `ie3spark.ini`) avec réglages par défaut harmonisés, détection automatique écran large / VSync, préservation des commentaires et clés inconnues, et tests unitaires C++ (`test_ie_config`).
  - Menu pause en jeu au style IE Recomp (Dear ImGui, polices Kanit / Barlow / Noto Sans JP, icônes vectorielles, 4 langues EN/FR/IT/JA, pause propre du noyau et du son, réattribution clavier/manette, redémarrage et fermeture).
  - Présence Discord (RPC) toujours active via IPC local, sans option de désactivation.
  - Outil d'empaquetage de kit 3DS (`tools/kit.py` et tests `tools/tests/test_kit.py`), vérifié par `tools/check_package.py`.

### Corrigé
- **Écran tactile imprécis** : le jeu ne prend un appui qu'après l'avoir lu sur deux de ses images. Sur une machine lente (15 images par seconde), un clic rapide tombait entre deux images et le clavier du nom perdait des lettres (« 1makkk… »). Un appui dure maintenant au moins trois images du jeu, et un relâchement deux (0,4 s au plus) : 62 appuis d'une seule image ont tous tapé leur lettre.
- **Ouverture coupée ou sautée** sur une machine chargée : le jeu décode lui-même la vidéo et l'abandonne quand il prend du retard sur l'heure réelle, comme le ferait une console trop lente. Ce n'est pas un bug du moteur ; les essais automatiques utilisent l'horloge fixe.

### Modifié
- Le texte de l'agrandissement des textures nomme Real-ESRGAN.
- Les notes de conception de Clockwork sont déplacées dans `docs/clockwork/`.
- Le workflow de publication de Clockwork est retiré : les versions du moteur se publient avec le feu vert du porteur.
