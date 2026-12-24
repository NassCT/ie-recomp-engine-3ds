# IE Recomp engine 3DS: Inazuma Eleven 3

[![Build](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml)
[![Tests](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml)
[![Licenza: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](../../LICENSE)
[![Discord](https://img.shields.io/badge/Discord-IE%20Recomp-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWQhqh8KJU)

🌐 [English](../../README.md) · [Français](../../README.fr.md) · **Italiano** · [日本語](README.ja.md) · [Español](README.es.md) · [Deutsch](README.de.md)

<p align="center">
  <img src="../media/compare-ie3-future-3ds.webp" width="240" alt="Strada del futuro su Nintendo 3DS: mappa 2D sullo schermo superiore 400×240, scena 3D sullo schermo inferiore 320×240">
  <img src="../media/compare-ie3-future-recomp.webp" width="513" alt="La stessa scena in IE Recomp 3DS: 3D ×2 nitido in schermo panoramico 16:9 con la mappa nello schermo piccolo">
  <br><sub><b>A sinistra:</b> Nintendo 3DS (×1, entrambi gli schermi come su console). <b>A destra:</b> la stessa scena nel port: 3D ×2, texture pixel nitide, schermo panoramico 16:9 con schermo piccolo.</sub>
</p>

Un port nativo per PC di **Inazuma Eleven 3** (Nintendo 3DS, Europa: *Ogre all'attacco!*, *Fuoco Esplosivo* e *Lampo Folgorante*) tramite **ricompilazione statica**. Il codice ARM del gioco — eseguibile principale e moduli CRO — viene tradotto in C in anticipo e compilato nativamente per PC. I servizi di sistema del 3DS, la GPU (PICA200) e il processore audio (DSP) sono reimplementati attorno ad esso. Nessun emulatore, nessun firmware 3DS.

Questo repository ospita il motore 3DS del progetto IE Recomp. **Per giocare, scarica il [launcher IE Recomp](https://github.com/NassCT/ie-recomp/releases/latest)** ([repository](https://github.com/NassCT/ie-recomp)). I giochi Nintendo DS (*Inazuma Eleven* e *Inazuma Eleven 2*) hanno un motore dedicato.

> [!IMPORTANT]
> **Il gioco non è incluso.** Questo repository non contiene dati né codice del gioco. Usa il dump decifrato di una cartuccia che possiedi: il gioco viene estratto, ricompilato e compilato localmente sul tuo PC. Progetto amatoriale senza scopo di lucro, senza alcuna affiliazione con LEVEL-5 o Nintendo.

<p align="center">
  <img src="../media/compare-ie3-ch1-3ds.webp" width="185" alt="Capitolo 1 (via di Mark) su Nintendo 3DS alla risoluzione originale ×1">
  <img src="../media/compare-ie3-ch1-recomp.webp" width="575" alt="Capitolo 1 (via di Mark) in IE Recomp 3DS: 3D ×2 nitido in 16:9 accanto alla mappa in disposizione Ibrido">
  <br><sub>Capitolo 1 (via di Mark): Nintendo 3DS (×1) e port in disposizione <b>Ibrido</b> (3D ×2, texture pixel nitide, schermo inferiore 16:9 accanto alla mappa 5:3).</sub>
</p>

> [!NOTE]
> **Anteprima (`0.1.0`, non ancora pubblicata).** Tutte le **6 cartucce europee** (*Ogre all'attacco!*, *Fuoco Esplosivo* e *Lampo Folgorante* — edizioni `EN / FR / DE` e `EN / ES / IT`) sono verificate dal vivo con audio DSP dal logo Level-5 fino alla schermata del titolo localizzata, Nuova partita, inserimento del nome, inizializzazione del salvataggio e prime scene del Capitolo 1, senza alcun file `shared_font.bin` esterno (font di sistema SIL OFL 1.1 sintetizzato in memoria). La storia di *Team Ogre Attacks!* (`EN / FR / DE`) è stata giocata dall'inizio fino al capitolo 10, l'ultimo, ma non fino alla fine.
>
> Funzionalità già integrate:
> - **Video e PICA200:** **Schermo panoramico** dinamico (`Auto`, `16:10`, `16:9`, `21:9`, `Disattivo`) sullo schermo 3D inferiore in esplorazione e partita con promozione automatica dello schermo superiore in panoramico durante tecniche speciali 3D e filmati (menu 2D centrati in 4:3 e tocco preciso), texture pixel nitide predefinite (`smooth_textures = false`), shader GPU opachi Early-Z Vulkan e **Metal MSL 2.3** con buffer persistenti, decodifica ETC1 rapida e ripiego software PICA200 identico al bit, **Risoluzione 3D** fissa (`×1`–`×4`) o `Auto` per il 3D, benchmark 3D integrato (`--benchmark`), limite `30`/`60` fps, filtro schermo `LCD`, **schermo piccolo** trascinabile nascosto automaticamente quando è nero in schermo singolo, e **modalità seconda finestra**.
> - **Audio, runtime e comfort:** decodifica PCM16 limitata con ricampionamento DSP Catmull-Rom a 4 punti, `AudioPacer` adattivo privo di click (target 67 ms all'avvio, dissolvenze in overflow), coalescenza IRQ VBlank GSP, cache chiamate CRO e trasferimenti GSP/Y2R senza blocco, **Avanzamento rapido** ×2–×10 (`R2` / `Tab` tenuto premuto, `F2` attiva/disattiva) e screenshot PNG asincroni (`F12`).
> - **Menu pausa e comandi:** **Menu pausa** a due colonne navigabile interamente con il controller (parità DS: `LB`/`RB`, finestra di conferma) in **6 lingue** (EN / FR / IT / JA / ES / DE) con descrizioni per opzione, **schema interattivo del Nintendo 3DS** e assegnazioni multiple per tastiera e controller.
> - **Obiettivi, Discord e mod:** **20 obiettivi (335 pt)** in 6 lingue con lettura RAM a 10 Hz, verifica 4-CRC32 dei salvataggi (`ina3{O,B,S}_save.dat`), JSON atomico e ponte opzionale `RL_SESSION` per RecompLauncher; presenza Discord sempre attiva via IPC locale (schermata del titolo, Prologo / Capitolo 1–10 e luogo, punteggio in tempo reale di sfide 4v4 e partite 11v11, Crediti, Post-gioco); supporto per pacchetti di **texture HD** e per le mod RomFS (`hd/textures/`, `textures/`, `[mods] enabled`); integrazione CLI/INI per tutte le 6 edizioni (`ie3*.ini`) e creazione del kit (`tools/kit.py`).

## Dump accettati (6 cartucce europee verificate)

| Titolo della cartuccia | Regione · Lingue | Codice prodotto | Title ID | Stato |
|---|---|---|---|---|
| Inazuma Eleven 3: Team Ogre Attacks! *(Les Ogres attaquent ! / Team Oger greift an!)* | EUR · EN / FR / DE | `CTR-P-AXGP` | `00040000000F7F00` | **Anteprima** (storia giocata fino al cap. 10, non fino alla fine) |
| Inazuma Eleven 3: Ogre all'attacco! | EUR · EN / ES / IT | `CTR-P-AXGZ` | `00040000000F8000` | **Anteprima** (verificato fino al prologo cap. 1) |
| Inazuma Eleven 3: Bomb Blast *(Feu Explosif / Explosion)* | EUR · EN / FR / DE | `CTR-P-AXBP` | `00040000000F7B00` | **Anteprima** (verificato fino al prologo cap. 1) |
| Inazuma Eleven 3: Fuoco Esplosivo | EUR · EN / ES / IT | `CTR-P-AXBZ` | `00040000000F7C00` | **Anteprima** (verificato fino al prologo cap. 1) |
| Inazuma Eleven 3: Lightning Bolt *(Foudre Céleste / Kettenblitz)* | EUR · EN / FR / DE | `CTR-P-AXSP` | `00040000000F7D00` | **Anteprima** (verificato fino al prologo cap. 1) |
| Inazuma Eleven 3: Lampo Folgorante | EUR · EN / ES / IT | `CTR-P-AXSZ` | `00040000000F7E00` | **Anteprima** (verificato fino al prologo cap. 1) |

Ogni cartuccia mostra il titolo originale nella lingua attiva. Gli hash SHA-1 verificati sono in [`config/ie3_eur/dumps.json`](../../config/ie3_eur/dumps.json); la documentazione tecnica copre il confronto tra le 6 edizioni ([`docs/EDITIONS-IE3.md`](../EDITIONS-IE3.md)), il formato dei salvataggi e la RAM live ([`docs/IE3-SAVE.md`](../IE3-SAVE.md)) e le mod con pacchetti di texture HD ([`docs/MODS.md`](../MODS.md)); i dati di gioco (statistiche dei giocatori, supertecniche, squadre, `tools/ie3_data.py` con randomizzatore) sono in [`docs/IE3-DATA.md`](../IE3-DATA.md).

Per preparare il dump dalla tua cartuccia:
1. Estrai la cartuccia con GodMode9 (*Dump cart (trimmed)*).
2. Se è cifrato, decifralo (*Decrypt file*).
3. Copialo in `dump/`.

## Compilazione e comandi

Requisiti di compilazione: Rust, CMake 3.24+, Ninja, un compilatore C/C++ (Clang, GCC o MSVC) e SDL3. I passaggi completi di compilazione e tutti i comandi sono nel [README in inglese](../../README.md#controls) e in [`docs/development/DEVELOPMENT.md`](../development/DEVELOPMENT.md).

Comandi rapidi: menu pausa `Esc`, avanzamento rapido `Tab` / `R2` (tenere premuto) o `F2`, scambia schermi `F4`, schermo intero `F11`, screenshot `F12`.

## Crediti e note legali

- [Clockwork](https://github.com/watchmakerers/clockwork) (watchmakerers, MIT): ricompilatore statico, estrattore e runtime di partenza.
- [Zakuro](https://github.com/fearkov/zakuro) (fearkov, MIT): caricatore dei moduli CRO e servizio `ldr:ro`, portati in C++.
- [ctrnative](https://github.com/zeranemesis/ctrnative) (zeranemesis, MIT): riferimento per l'esecuzione dei moduli CRO di *Inazuma Eleven 3*.
- [SDL3](https://libsdl.org) (licenza zlib), [Dear ImGui](https://github.com/ocornut/imgui) (MIT) e matheus2x.

Il codice del motore è distribuito con [licenza MIT](../../LICENSE) (dettagli completi in [`THIRD_PARTY.md`](../../THIRD_PARTY.md)). *Inazuma Eleven* e i suoi personaggi appartengono a LEVEL-5 Inc. È necessaria una copia legittima del gioco; i file ricompilati contengono il codice del gioco e sono solo per uso personale.
