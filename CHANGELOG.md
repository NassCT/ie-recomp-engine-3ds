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
- **Cadenceur audio adaptatif 3DS (`AudioPacer`)** (`runtime/src/audio/audio_pacer.h`, `sdl.cpp`, `dsp.cpp`) :
  - Profondeur de file adaptative basée sur `[audio] latency` (50 / 67 / 100 ms), ajustement fin de vitesse (±0,5 %) contre la dérive d'horloge, croissance douce sur coupure et redescente progressive après lecture propre prolongée.
  - Fondus linéaires 4–5 ms à l'ouverture du menu pause, à la reprise et après coupure (plus queue miroir anti-clic sur vidage du flux) afin d'éviter tout craquement.
  - Journal périodique des statistiques audio activé par `YW2_AUDIO_LOG=1` (ou en cas de coupure), formulé en « ms of silence » sans aucun mot déclencheur RecompLauncher.
  - Suite de tests unitaires C++ dédiée (`test_audio_pacer`) couvrant rampes, transitions pause/reprise, adaptation de file et mixage mono/stéréo.
- **Police système 3DS de secours en mémoire (SIL OFL)** (`runtime/src/hle/shared_font.cpp`, `apt.cpp`, `test_shared_font`) : synthèse BCFNT embarquée ne nécessitant aucun fichier `shared_font.bin` externe pour lancer et jouer à Inazuma Eleven 3 (un fichier `sysdata/shared_font.bin` fourni par le joueur reste prioritaire s'il est présent).
- **Ergonomie du menu pause, affichage 16:10 et plafond 30/60 i/s** (`pause_menu.cpp`, `sdl.cpp`, `ie_config.cpp`) :
  - Phrases d'aide par option en EN/FR/IT/JA, encart jaune sous « Petit écran », glisser-déposer (clic droit), redimensionnement à la molette et réinitialisation par double-clic droit du petit écran PiP, alignement terminologique IT/JA/FR.
  - Format écran large `16:10` (en plus de `Auto`, `16:9`, `21:9` et `Désactivé`), plafond de présentation `fps_cap` (`60` ou `30` i/s), sélection d'API vidéo (`video_api`), filtre `lcd`, icônes de boutons adaptatives (`button_icons`) et bascule `achievement_popups`.
- **Accélération ×4 (`fast_forward`)** (`ie_config.*`, `settings.*`, `pause_menu.cpp`, `sdl.cpp`) :
  - Réglage `[game] fast_forward_speed` (`2..10`, défaut `4`) dans la page Général et raccourcis `fast_forward` (maintenir : `Tab` / `R2`) et `fast_forward_toggle` (`F2`) dans Commandes.
  - Saut des présentations intermédiaires, indicateur de titre de fenêtre et fondus/coupure audio sans clic à l'entrée et à la sortie via `AudioPacer` (protection contre `Alt+Tab`).

### Corrigé
- **Écran tactile imprécis** : le jeu ne prend un appui qu'après l'avoir lu sur deux de ses images. Sur une machine lente (15 images par seconde), un clic rapide tombait entre deux images et le clavier du nom perdait des lettres (« 1makkk… »). Le verrouillage tactile (`TouchLatch`) est désormais limité aux modes sans fenêtre et scriptés (`YW2_HEADLESS`, `YW2_CONTROL`, `YW2_PRESS`) afin de supprimer toute latence en jeu interactif.
- **Ouverture coupée ou sautée** sur une machine chargée : le jeu décode lui-même la vidéo et l'abandonne quand il prend du retard sur l'heure réelle, comme le ferait une console trop lente. Ce n'est pas un bug du moteur ; les essais automatiques utilisent l'horloge fixe.
- **Noyau, mémoire et chargeur CRO** :
  - Rupture du cycle `std::shared_ptr` dans `svcSetTimer` via `std::weak_ptr` (fin de la fuite mémoire sur chaque minuterie).
  - Restauration exacte de l'offset original du segment DATA lors de `cro::unrebase`.
  - Implémentation de `svcUnmapMemoryBlock`, bornes sur `svcWaitSynchronizationN`, retour immédiat `RESULT_TIMEOUT` sur `svcArbitrateAddress` avec délai nul, calcul 64 bits sans débordement dans `svcReleaseSemaphore`.
  - Table des pages validées (`memory.cpp`) passée en bitset atomique sans verrou, vérification des retours d'erreur de décommit et garde contre `recomp_mem == nullptr`.
  - Allocateur linéaire 64 Mio (`runtime/src/kernel/linear_alloc.h`, `svc.cpp`) remplacé par un allocateur à liste libre avec fusion des blocs adjacents, découpage exact des libérations partielles, borne stricte avant la police partagée (`0x18000000`), invalidation GPU à la libération et tests unitaires dédiés (`test_linear_alloc`).
  - Recyclage propre des threads terminés et des emplacements TLS (`TlsSlotAllocator`, décommit des pages > 0, désengagement `k().lock` via `pause_lock` + seqlock dans `ticks()`, atomiques sur `preempt_pending`, tests `test_kernel_fs`), durcissement FS (blocage traversées/NUL/contrôles, désactivation migration YW2 en mode IE Recomp) et libération du verrou noyau autour des appels réseau bloquants `soc:U`.
  - Bornes sûres sur `snprintf` dans `log.cpp`, vérifications de décalages IVFC et tailles de dump dans `dump.cpp`, plafond de décompression dans `level5.cpp`.
- **Services HLE (FS, GSP, APT, CFG, FRD)** :
  - Vidage systématique des flux de sauvegarde (`hle::fs::flush_all()`) sur écriture, `ControlArchive` et avant tout `std::_Exit`, avec contrôle d'erreur `!host.fail()`.
  - Blocage de `\` et `:` dans les chemins FS, interdiction de supprimer la racine d'une archive, `std::error_code` sur tous les appels filesystem, migration des anciennes sauvegardes réservée à YW2.
  - Dépilement atomique de la file GX dans `gsp::process_queue` avant de relâcher le verrou noyau, prise en charge des 4 threads dans `apply_swaps`, implémentation de `SetLcdForceBlack`, garde `size >= 4` dans `WriteHWRegs`.
  - Recherche de `sysdata/shared_font.bin` dans `<data>/sysdata/`, à côté de l'exécutable et dans `<kit>/sysdata/` avec repli en mémoire SIL OFL, garde `body >= ADDRESS` et enregistrement dans `regions`.
  - Prise en compte du réglage `mono` dans `cfg`, conversion `uint8_t` UTF-16 dans `frd`, bornes et vérification de pages sur les tampons statiques IPC (`service.cpp`).
- **Vidéo** :
  - Boucles de pages 64 bits (`pica::phys`, `any_ptr`), calcul exact des plages dans `texture_copy`, borne `immediate_count < 16`.
  - Gardes `std::isfinite` sur les tables de brouillard/éclairage et `MOVA`, vérifications nulles sur `SDL_MapGPUTransferBuffer`, fermeture de fichier en erreur dans `dump_texture`, destruction propre du pool de threads du rastériseur.
  - Synchronisation du cycle de vie des textures GPU LCD (`gpu.cpp`, `sdl.cpp`) : retrait différé libéré sur le thread SDL après détachement des wrappers (suppression de la fuite VRAM dans `invalidate()` et du use-after-free inter-threads), et file d'invalidation différée sans course sur `surfaces`.
  - Prise en charge réelle de l'écran large `16:10` et `21:9` (marge 80 colonnes) et conservation de `resolution_3d = auto` avec libellé natif 3DS.
- **Audio** :
  - Endianness DSP middle-endian sur les bus AUX, alignement 2 octets pour le PCM16 mono et garde anti-débordement, calculs 64 bits dans les filtres, gestion modulaire `uint16_t` des IDs de tampons et du compteur d'images DSP.
  - Durcissement complet du décodeur BCSTM (tests C++ dédiés `test_audio_bcstm`), arrêt propre dans `UnloadComponent` + implémentation de `GetPipeReadableSize`, copie des chemins avant le thread `menu_music`, tampon pile pour le mixage mono dans `play_audio`.
- **Tests C++ et qualité de compilation** :
  - Remplacement de `assert()` par une macro inconditionnelle `CHECK(...)` active en build Release (`-DNDEBUG`) dans toutes les suites C++ (`test_ie_config`, `test_audio_bcstm`, `test_shared_font`, `test_audio_pacer`, `test_linear_alloc`, `test_kernel_fs`).
  - Extension de `test_ie_config` (multi-liaisons aller-retour, échappement Windows `quote_win_arg` et propagation CLI `build_play_args`, bornes `fast_forward_speed` `2..10`, hygiène JSON/UTF-8 Discord).
  - Suppression des deux derniers avertissements compilateur dans `clockwork` (`put32` inutilisée dans `uds.cpp` et initialiseurs manquants sur `level5::Piece` dans `level5.cpp` — 0 avertissement sur toute la compilation Release).
- **Interface, raccourcis, Discord, marque et sécurité** :
  - Cadencement de la boucle principale quand la VSync est désactivée, séparation `apply_layout()` / `relayout()` hors de `frame_lock`, sauvegarde unique après `sync_effective_display()`, respect de `smart_layout` et `keys_by_position`, propagation des commandes aux fichiers frères `ie3*.ini`, sauvegarde atomique `.tmp` + renommage, `localtime_r`/`localtime_s`.
  - Verrouillage de `audio_lock` au changement de focus, raccourcis manette complets sur gâchettes et sticks analogiques (avec hystérésis par manette et capture d'axes dans le menu pause), préservation intégrale des multi-liaisons séparées par virgules (avec bouton `+` d'ajout), et désactivation des touches de débogage `F5`–`F10` en mode IE Recomp et sur IE3.
  - Présence Discord (toujours active, sans option de désactivation) durcie : découpe UTF-8 sûre, délais 2 s sur tubes nommés Windows `OVERLAPPED` et sockets POSIX (avant `connect()`, gestion `EINTR` et `FD_CLOEXEC`), reconnexion exponentielle sans verrouillage permanent, aucune journalisation de pseudo et aucun faux champ `party`/`secrets.join`.
  - Propagation de `--data-dir`, `--shots-dir`, `--config`, `--module-dir` et échappement d'arguments Windows conforme à `CommandLineToArgvW` dans `handoff::play_in`.
  - Remplacement des mentions résiduelles « Clockwork » visibles par le joueur dans les titres de fenêtres, dialogues et écrans par « Inazuma Eleven 3 » / « IE Recomp », et mise à jour de `README.md` et `docs/development/LAUNCHER.md`.
  - Désactivation complète en mode IE Recomp du moteur de mise à jour Clockwork, du client en ligne Youmakai et du téléchargement tiers Real-ESRGAN.
  - Hygiène des journaux : `svcOutputDebugString` borné et réservé au mode diagnostic, journaux normaux SDL/fallback CPU exempts de faux positifs RecompLauncher (`tools/tests/test_log_hygiene.py`).
- **Recompilateur et extracteur Rust (`recomp`, `ctrx`) & outils** :
  - Validation de `LDREXD`/`STREXD` (registres pairs `< 14`, bits SBO) et correction du registre d'adresse écrasé (`rn == rt`), rejet de `S31`/`D>=16` dans `VmovPair`, arithmétique non signée dans `MulHigh`, vérification `BlockMode::Ia` sur `pop {pc}`, échappement C des noms CRO, bornes `exheader`.
  - Durcissement de `ctrx` (exheader tronqué, régions tronquées en erreur, blocage des traversées de chemin ExeFS, détection de cycles et calculs vérifiés dans RomFS/BLZ, extensions CRO/CRS/CRR insensibles à la casse).
  - Extension de `tools/check_package.py` (`.sad`, `cro_*.h`, `ie3_eur_upd`, `yw*`), licence ImGui dans `tools/kit.py`, correction de `tap-until` dans `tools/ie3_play.py`, ajout des tests C++ dans `.github/workflows/tests.yml` et upload du kit 3DS dans `.github/workflows/build.yml`.

### Modifié
- Le texte de l'agrandissement des textures nomme Real-ESRGAN.
- Les notes de conception de Clockwork sont déplacées dans `docs/clockwork/`.
- Le workflow de publication de Clockwork est retiré : les versions du moteur se publient avec le feu vert du porteur.
