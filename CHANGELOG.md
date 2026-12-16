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
- **Accélération physique ×2 à ×10 (`fast_forward` + `kernel::set_speed`)** (`kernel.*`, `ie_config.*`, `settings.*`, `pause_menu.cpp`, `sdl.cpp`) :
  - Réglage `[game] fast_forward_speed` (`2..10`, défaut `4`) dans la page Général et raccourcis `fast_forward` (maintenir : `Tab` / `R2`) et `fast_forward_toggle` (`F2`) dans Commandes.
  - Accélération physique de l'horloge et des temporisateurs réels du noyau (`kernel::set_speed` / `kernel::speed`, bornée `[1, 10]`, ignorée en mode déterministe `YW2_FIXED_CLOCK=1`, remise à `1` en pause et à la sortie) couplée au saut des présentations intermédiaires, à l'indicateur de titre de fenêtre et aux fondus/coupures audio sans clic via `AudioPacer` (protection contre `Alt+Tab`).
- **Inspection JSON dans `ctrx`** (`tools/ctrx/src/main.rs`) : nouvelle sous-commande `ctrx inspect [--json] <dump>` affichant en texte par défaut ou en JSON échappé (`title_id`, `product_code`, `title`, `size`, `partition_size`, `code_compressed`, `code_size`, `romfs_size`, `romfs_files`, `cro_count`, `modules`) sans rien écrire sur disque, accompagnée de tests unitaires Rust.
- **Résolution 3D automatique (`resolution_3d = auto`, `pica::AutoResolution`)** (`runtime/src/video/res_auto.h`, `pica.*`, `gpu.cpp`, `sdl.cpp`, `pause_menu.cpp`, `test_res_auto`) :
  - Pilotage dynamique de l'échelle 3D (`×1` à `×4`, départ `×2`) par hystérésis douce alignée sur le moteur DS : fenêtres de 0,5 s, stabilisation 5 s au démarrage, montée lente après 10 fenêtres 3D confortables (délai 10 s), descente après 3 fenêtres au-dessus de 90 % du budget avec plancher `×2` sur pic court (8 fenêtres pour `×2 → ×1`) et blocage exponentiel anti-oscillation (30 s à 8 min).
  - Mesure des temps de rendu PICA/SDL hors attente VSync (avec détection des VBlank réellement manqués), préservation de `resolution_3d = auto` dans `ie3*.ini` avec affichage `Auto (×N)` dans le menu pause, désactivation en mode déterministe `YW2_FIXED_CLOCK=1`, sans fenêtre, en pause ou en accélération, et suite de tests unitaires dédiée (`test_res_auto`).

### Corrigé
- **Écran tactile imprécis** : le jeu ne prend un appui qu'après l'avoir lu sur deux de ses images. Sur une machine lente (15 images par seconde), un clic rapide tombait entre deux images et le clavier du nom perdait des lettres (« 1makkk… »). Le verrouillage tactile (`TouchLatch`) est désormais strictement restreint aux modes sans fenêtre et scriptés (`--headless`, `YW2_HEADLESS`, `YW2_CONTROL`, `YW2_PRESS`), supprimant toute latence artificielle en jeu interactif tout en préservant 100 % la reproductibilité bit-à-bit de `name_entry.txt`.
- **Ouverture coupée ou sautée** sur une machine chargée : le jeu décode lui-même la vidéo et l'abandonne quand il prend du retard sur l'heure réelle, comme le ferait une console trop lente. Ce n'est pas un bug du moteur ; les essais automatiques utilisent l'horloge fixe.
- **Noyau, mémoire, fibres, journaux et chargeur CRO** :
  - Rupture du cycle `std::shared_ptr` dans `svcSetTimer` via `std::weak_ptr` (fin de la fuite mémoire sur chaque minuterie).
  - Chargeur CRO (`cro.cpp`, `ldr_ro.cpp`) : validation des en-têtes et segments avant mutation dans `rebase()`, restauration exacte de l'offset DATA dans `unrebase()`, nettoyage des pages copiées sur échec, application des relocations externes `.data` dans la copie en mémoire lors de `LoadCRO` et câblage de `LinkCRO`/`UnlinkCRO`.
  - Fibres de tâches (`task.cpp`) : libération des piles 8 Mio des tâches annulées ou sorties, interrogation dynamique de la taille de page hôte via `sysconf(_SC_PAGESIZE)` pour la page de garde et garde portable macOS ARM64.
  - Implémentation de `svcUnmapMemoryBlock`, bornes sur `svcWaitSynchronizationN`, retour immédiat `RESULT_TIMEOUT` sur `svcArbitrateAddress` avec délai nul, calcul 64 bits sans débordement dans `svcReleaseSemaphore`.
  - Table des pages validées (`memory.cpp`) passée en bitset atomique sans verrou, vérification des retours d'erreur de décommit et garde contre `recomp_mem == nullptr`.
  - Allocateur linéaire 64 Mio (`runtime/src/kernel/linear_alloc.h`, `svc.cpp`) remplacé par un allocateur à liste libre avec fusion des blocs adjacents, découpage exact des libérations partielles, borne stricte avant la police partagée (`0x18000000`), invalidation GPU à la libération et tests unitaires dédiés (`test_linear_alloc`).
  - Recyclage propre des threads terminés et des emplacements TLS (`TlsSlotAllocator`, décommit des pages > 0, désengagement `k().lock` via `pause_lock` + seqlock dans `ticks()`, atomiques sur `preempt_pending`, tests `test_kernel_fs`), durcissement FS (blocage traversées/NUL/contrôles, désactivation migration YW2 en mode IE Recomp) et libération du verrou noyau autour des appels réseau bloquants `soc:U`.
  - Journaux (`log.cpp`) : anneau récent SVC/IPC ramené de 32 Mio à 512 Kio, formatage et vidage `save_recent()` hors verrou, bornes sûres sur `snprintf`/`vsnprintf`.
  - Chargeur de dump et archives Level-5 (`dump.cpp`, `level5.cpp`) : fonction `parse_ivfc_level3` protégeant les décalages IVFC (`shift < 32`), contrôle `romfs_total >= level3` et taille réelle du fichier dump, `file_.clear()` avant seek, bornes anti-cycles sur les tables RomFS, gardes de débordement et plafond d'allocation dans `decompress()`, `read_arc0()` et `arc0_patch()`.
- **Services HLE (FS, GSP, Y2R, APT, CFG, FRD)** :
  - Vidage systématique des flux de sauvegarde (`hle::fs::flush_all()`) sur écriture, `ControlArchive` et avant tout `std::_Exit`, avec contrôle d'erreur `!host.fail()`.
  - Blocage de `\` et `:` dans les chemins FS, interdiction de supprimer la racine d'une archive, `std::error_code` sur tous les appels filesystem, migration des anciennes sauvegardes réservée à YW2.
  - Service GSP (`gsp.cpp`) : dépilement atomique de la file GX avant relâchement du verrou noyau, prise en charge bornée à 4 threads dans `apply_swaps`/`raise`, implémentation de `SetLcdForceBlack`, validation des plages DMA/`memory_fill`/mémoire partagée et garde `0 < size <= 0x80` dans `WriteHWRegs`/`WriteHWRegsWithMask`.
  - Service Y2R (`y2r.cpp`) : bornage des dimensions impaires ou surdimensionnées, boucles de pages 64 bits dans `Buffer::each_run`, conversion YUV-vers-RGB exécutée hors `k().lock` avec invalidation GPU différée sûre entre threads.
  - Service APT (`apt.cpp`, `shared_font.cpp`) : recherche de `sysdata/shared_font.bin` avec borne de taille, repli automatique vers la police BCFNT SIL OFL en cas de fichier absent ou corrompu, enregistrement de la plage dans `k().regions`, et gardes strictes `body >= ADDRESS` et anti-débordement avant tout accès tampon.
  - Prise en compte du réglage `mono` dans `cfg`, conversion `uint8_t` UTF-16 dans `frd`, bornes et vérification de pages sur les tampons statiques IPC (`service.cpp`).
- **Vidéo** :
  - Boucles de pages et tailles 64 bits (`pica::phys`, `any_ptr`, `transfer.cpp`), calcul exact des plages dans `texture_copy`, borne `immediate_count < 16`.
  - Gardes `std::isfinite` et écrêtage des flottants extrêmes avant indexation des tables de brouillard/éclairage et `MOVA`, vérifications nulles sur `SDL_MapGPUTransferBuffer`/`SDL_AcquireGPUCommandBuffer`/clôtures GPU, plafond LRU 128 Mio / 1024 entrées sur `hd_loaded`, fermeture de fichier en erreur dans `dump_texture`.
  - Pool de threads réutilisable sans interblocage (`runtime/src/pool.h`) partagé par `raster.cpp` et `pica.cpp` pour une destruction propre sans use-after-free.
  - Synchronisation du cycle de vie des textures GPU LCD (`gpu.cpp`, `sdl.cpp`) : retrait différé libéré sur le thread SDL après détachement des wrappers (suppression de la fuite VRAM dans `invalidate()` et du use-after-free inter-threads), et file d'invalidation différée sans course sur `surfaces`.
  - Prise en charge réelle de l'écran large `16:10` et `21:9` (marge 80 colonnes) et conservation de `resolution_3d = auto` avec libellé natif 3DS.
- **Audio** :
  - Découplage complet du mixage DSP et de la poussée SDL/WAV hors de `kernel::k().lock` (`dsp.cpp`, `dsp_hle.cpp`), avec réutilisation de tampons persistants de décodage et de mixage (suppression des ~410 allocations/s sous verrou noyau) et garde `std::isfinite` sur les gains et vitesses.
  - Endianness DSP middle-endian sur les bus AUX, alignement 2 octets pour le PCM16 mono et garde anti-débordement, calculs 64 bits dans les filtres, comparaison modulaire signée 16 bits (`int16_t(a - b)`) pour le wraparound des IDs de tampons et `region1_is_current`.
  - Durcissement complet du décodeur BCSTM (gardes anti-débordement 64 bits sur le nombre d'échantillons et la foulée de blocs, tests C++ dédiés `test_audio_bcstm`), arrêt propre (`running = false`) dans `UnloadComponent` + commande IPC `0x000F` (`GetPipeReadableSize`).
  - Synchronisation des réglages dans `menu_music.cpp` (copie avant thread, respect de `mute`, `audio_device` et bascule `mono` en direct), tampon pile pour le mixage mono dans `play_audio`, et verrouillage + vidage final (`frontend::flush_audio()`) de `WavDump` avant toute sortie.
- **Tests C++ et qualité de compilation** :
  - Remplacement de `assert()` par une macro inconditionnelle `CHECK(...)` active en build Release (`-DNDEBUG`) dans toutes les suites C++ (`test_ie_config`, `test_audio_bcstm`, `test_shared_font`, `test_audio_pacer`, `test_linear_alloc`, `test_kernel_fs`, `test_video_cro`, `test_wave4_hle`).
  - Nouveaux tests unitaires C++ couvrant `kernel::set_speed`, `hid` interactif vs headless/scripté, `dsp` (`GetPipeReadableSize`, `UnloadComponent`, découplage de `k().lock`, wraparound 16 bits), `dump.cpp`/`level5.cpp`, `apt` (région police partagée), GPU/CRO/fibres/Y2R/GSP/log/pool et `test_ie_config`.
  - Garde `-fwrapv` par compilateur dans `CMakeLists.txt` (GCC/Clang/clang-cl/MSVC) et 0 avertissement sur toute la compilation Release.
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
  - Durcissement de `ctrx` (exheader tronqué, régions tronquées en erreur, blocage des traversées de chemin ExeFS, détection de cycles et calculs vérifiés dans RomFS/BLZ, extensions CRO/CRS/CRR insensibles à la casse, commande `inspect --json`).
  - Extension de `tools/check_package.py` (`.sad`, `cro_*.h`, `ie3_eur_upd`, `yw*`), licence ImGui dans `tools/kit.py`, correction de `tap-until` dans `tools/ie3_play.py`, ajout des tests C++ dans `.github/workflows/tests.yml` et upload du kit 3DS dans `.github/workflows/build.yml`.
- **Finition audio/focus/dialogues, surfaces GPU, noyau/CLI/stubs HLE et CI** :
  - Verrouillage uniforme de tous les accès à `audio_stream` par `audio_lock` (`sdl.cpp`), exécution garantie de `SDL_ShowSimpleMessageBox` sur le thread principal uniquement via passage de témoin sans verrou dans `show_fatal()`, et mixage mono/fondus par tranches bornées sur tampon persistant (`audio::for_each_audio_chunk`, zéro troncature au-delà de 512 échantillons, couvert par `test_audio_pacer`).
  - Sélection exacte des surfaces GPU par `(scale, margin)` actif et `last_used` dans `find_color_surface`/`display_transfer` avec nettoyage des surfaces d'anciennes échelles après `flush()` lors des transitions dynamiques de résolution 3D (`gpu.cpp`).
  - Calcul exact du décalage horaire local dans `DATETIME_0`/`DATETIME_1` (sans ambiguïté DST `mktime`, `kernel.cpp`), durcissement du parseur CLI dans `main.cpp` (rejet propre des options inconnues ou sans valeur tout en préservant toutes les options du launcher/`ie3_play.py`/`handoff.cpp`), validation des plages mémoire dans `cfg:u::GetConfigInfoBlk2`, gardes `last_handle`/jeton et réponses nominales complétées dans `frd:u`, gardes de bornes IPC dans `service.h`/`service.cpp` (couverts par `test_wave4_hle` et `test_kernel_fs`).
  - Durcissement de `.github/workflows/tests.yml` (`concurrency`, `timeout-minutes: 15`, `permissions: { contents: read }`, `persist-credentials: false`, tous les CTest `CLOCKWORK_TESTS_ONLY=ON`, `cargo test --workspace`, `unittest` Python dont `test_log_hygiene.py`, `check_package.py --git`, sans runner macOS) et compilation complète des cibles CTest dans `build.yml` ; enrichissement de `tools/tests/test_kit.py` (incluant un test bout en bout de `ctrx inspect --json` sur NCCH synthétique) et `tools/tests/test_ie3_play.py`.
- **Exécution sans shell dans `autobuild`, durcissement recompilateur/runtime (`recomp.h`) et documentation** :
  - Suppression complète de `_popen`/`popen` et de toute commande shell (`sh -c` / `cmd.exe`) dans `runtime/src/frontend/autobuild.cpp` via `runtime/src/frontend/proc_exec.{h,cpp}` (`pipe` + `fork` + `dup2` + `execvp` + `waitpid` `EINTR` sous POSIX ; `CreatePipe` non héritable + `CreateProcessW` avec échappement `CommandLineToArgvW` partagé avec `handoff.h` et découverte directe de MSVC/Windows SDK sans `vcvars64.bat`/`cmd.exe` sous Windows), validée par la suite CTest active en Release `test_proc_exec` (métacaractères shell transmis littéralement sans exécution).
  - Durcissement de `tools/package.sh` (validation des arguments et du nom de paquet, garde `ldd`, licences embarquées, nettoyage des archives existantes, contrôle `check_package.py`) et `tools/check_package.py` (rejet des traversées d'archives, normalisation des séparateurs Windows, règles `.nds`/`.dsv`/`.bcsar`/`romfs.bin`/`exefs.bin`/`banner.bin`/`icon.bin`/`ie3*`).
  - Recompilateur et runtime `recomp.h` : suivi du moniteur exclusif (`LDREX`/`STREX`/`CLREX`, invalidé sur `CLREX`, `SVC`, changement de fibre et préemption noyau, passage de `CLOCKWORK_MODULE_VERSION` à `3`), prise en compte du mode d'arrondi `FPSCR[23:22]` dans `vfp_to_s32`/`vfp_to_u32` (indépendant du `fenv` hôte), restriction de `VMRS APSR_nzcv` au registre `FPSCR`, échappement C octal à 3 chiffres dans `cro_lookup.c`, alignement `BlockMode::Ia && !psr` dans `discover.rs`, arithmétique vérifiée et validation des segments CRO dans `image.rs`/`cro.rs`, détection de tâches contiguë depuis `entry` avec contrôle des littéraux dans `tasks.rs` (tests Cargo et `test_kernel_fs`).
  - Documentation : création de `README.fr.md` à la racine avec lien croisé vers `README.md`, complétion de `THIRD_PARTY.md` (mention explicite de la police SIL OFL 1.1 Barlow Semi Condensed pour le secours `shared_font`, `imstb_truetype.h` et bibliothèques externes).

### Modifié
- Le texte de l'agrandissement des textures nomme Real-ESRGAN.
- Les notes de conception de Clockwork sont déplacées dans `docs/clockwork/`.
- Le workflow de publication de Clockwork est retiré : les versions du moteur se publient avec le feu vert du porteur.
