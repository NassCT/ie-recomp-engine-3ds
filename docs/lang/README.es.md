# Motor IE Recomp 3DS: Inazuma Eleven 3

[![Build](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml)
[![Tests](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml)
[![Licencia: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](../../LICENSE)
[![Discord](https://img.shields.io/badge/Discord-IE%20Recomp-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWQhqh8KJU)

🌐 [English](../../README.md) · [Français](../../README.fr.md) · [Italiano](README.it.md) · [日本語](README.ja.md) · **Español** · [Deutsch](README.de.md)

<p align="center">
  <img src="../media/compare-ie3-future-3ds.webp" width="240" alt="Calle del futuro en Nintendo 3DS: mapa 2D en la pantalla superior 400×240 y calle 3D en la inferior 320×240">
  <img src="../media/compare-ie3-future-recomp.webp" width="513" alt="La misma escena en IE Recomp 3DS: 3D ×2 nítido en pantalla panorámica 16:9 con el mapa en pantalla pequeña">
  <br><sub><b>Izquierda:</b> Nintendo 3DS (×1, ambas pantallas como en la consola). <b>Derecha:</b> la misma escena en el port: 3D ×2, texturas píxel nítidas, pantalla panorámica 16:9 con pantalla pequeña.</sub>
</p>

Un port nativo para PC de **Inazuma Eleven 3** (Nintendo 3DS, Europa: *¡La amenaza del Ogro!*, *Fuego Explosivo* y *Rayo Celeste*) mediante **recompilación estática**. El código ARM del juego — tanto el ejecutable principal como sus módulos CRO — se traduce a C de antemano y se compila de forma nativa para tu ordenador. Los servicios del sistema de 3DS, la GPU (PICA200) y el procesador de sonido (DSP) se reimplementan a su alrededor. Sin emulador, sin firmware de 3DS.

Este repositorio aloja el motor 3DS del proyecto IE Recomp. **Para jugar, descarga el [lanzador IE Recomp](https://github.com/NassCT/ie-recomp/releases/latest)** ([repositorio](https://github.com/NassCT/ie-recomp)). Los juegos de Nintendo DS (*Inazuma Eleven* e *Inazuma Eleven 2*) cuentan con su propio motor.

> [!IMPORTANT]
> **El juego no está incluido.** Este repositorio no contiene datos ni código del juego. Usa el volcado descifrado de un cartucho que poseas: el juego se extrae, se recompila y se compila localmente en tu ordenador. Proyecto de fans sin ánimo de lucro y sin afiliación con LEVEL-5 ni Nintendo.

<p align="center">
  <img src="../media/compare-ie3-ch1-3ds.webp" width="185" alt="Capítulo 1 (calle de Mark) en Nintendo 3DS a la resolución original ×1">
  <img src="../media/compare-ie3-ch1-recomp.webp" width="575" alt="Capítulo 1 (calle de Mark) en IE Recomp 3DS: 3D ×2 nítido en 16:9 junto al mapa superior en disposición Híbrido">
  <br><sub>Capítulo 1 (calle de Mark): Nintendo 3DS (×1) y el port en disposición <b>Híbrido</b> (3D ×2, texturas píxel nítidas, pantalla inferior 16:9 junto al mapa 5:3).</sub>
</p>

> [!NOTE]
> **Vista previa (`0.1.0`, aún no publicada).** Los **6 cartuchos europeos** (*¡La amenaza del Ogro!*, *Fuego Explosivo* y *Rayo Celeste* — ediciones `EN / FR / DE` y `EN / ES / IT`) están verificados en directo con audio DSP desde el logotipo de Level-5 hasta la pantalla de título localizada, Nueva partida, introducción del nombre, creación de partida guardada y las primeras escenas del Capítulo 1, sin necesidad de ningún archivo `shared_font.bin` externo (fuente de sistema SIL OFL 1.1 sintetizada en memoria). La historia de *Team Ogre Attacks!* (`EN / FR / DE`) se ha jugado desde el principio hasta el capítulo 10, el último, pero no hasta el final.
>
> Funciones ya disponibles:
> - **Vídeo y PICA200:** **Pantalla panorámica** dinámica (`Automático`, `16:10`, `16:9`, `21:9`, `Desactivado`) en la pantalla 3D inferior durante la exploración y los partidos, con promoción automática de la pantalla superior en panorámico durante supertécnicas 3D y cinemáticas (manteniendo los menús 2D en 4:3 con táctil exacto), texturas píxel nítidas por defecto (`smooth_textures = false`), shaders GPU opacos Early-Z Vulkan y **Metal MSL 2.3** con búferes persistentes, decodificador ETC1 rápido y respaldo por software PICA200 bit a bit, **Resolución 3D** fija (`×1`–`×4`) o `Automático`, prueba de rendimiento 3D (`--benchmark`), límite de `30`/`60` fps, filtro `LCD`, **pantalla pequeña** arrastrable que se oculta automáticamente al quedar en negro en pantalla única, y **modo segunda ventana**.
> - **Audio, núcleo y comodidad:** decodificación PCM16 acotada con remuestreo DSP Catmull-Rom de 4 puntos, `AudioPacer` adaptativo sin clics (objetivo de 67 ms al iniciar y fundidos en desbordamiento), fusión de IRQ VBlank de GSP, caché de llamadas CRO y transferencias GSP/Y2R sin bloqueo, **Avance rápido** ×2–×10 (`R2` / `Tab` mantenido, `F2` alternar) y capturas PNG asíncronas (`F12`).
> - **Menú de pausa y controles:** **Menú de pausa** en dos columnas manejable al completo con mando (paridad DS: `LB`/`RB`, diálogo de confirmación) en **6 idiomas** (EN / FR / IT / JA / ES / DE) con ayuda por opción, **esquema interactivo de Nintendo 3DS** y asignaciones múltiples de teclado y mando.
> - **Logros, Discord y mods:** **20 logros (335 pts)** en 6 idiomas con lectura de RAM a 10 Hz, validación 4-CRC32 de partidas guardadas (`ina3{O,B,S}_save.dat`), JSON atómico y puente opcional `RL_SESSION` para RecompLauncher; presencia de Discord rica siempre activa por IPC local (pantalla de título, Prólogo / Capítulo 1–10 y ubicación, marcador en directo de duelos 4v4 y partidos 11v11, Créditos y Post-juego); compatibilidad con **paquetes de texturas HD** y mods de RomFS (`hd/textures/`, `textures/`, `[mods] enabled`); integración CLI/INI para las 6 ediciones (`ie3*.ini`) y empaquetado del kit (`tools/kit.py`).

## Volcados aceptados (6 cartuchos europeos verificados)

| Título del cartucho | Región · Idiomas | Código de producto | Title ID | Estado |
|---|---|---|---|---|
| Inazuma Eleven 3: Team Ogre Attacks! *(Les Ogres attaquent ! / Team Oger greift an!)* | EUR · EN / FR / DE | `CTR-P-AXGP` | `00040000000F7F00` | **Vista previa** (historia jugada hasta el cap. 10, no hasta el final) |
| Inazuma Eleven 3: ¡La amenaza del Ogro! | EUR · EN / ES / IT | `CTR-P-AXGZ` | `00040000000F8000` | **Vista previa** (verificado hasta el prólogo cap. 1) |
| Inazuma Eleven 3: Bomb Blast *(Feu Explosif / Explosion)* | EUR · EN / FR / DE | `CTR-P-AXBP` | `00040000000F7B00` | **Vista previa** (verificado hasta el prólogo cap. 1) |
| Inazuma Eleven 3: Fuego Explosivo | EUR · EN / ES / IT | `CTR-P-AXBZ` | `00040000000F7C00` | **Vista previa** (verificado hasta el prólogo cap. 1) |
| Inazuma Eleven 3: Lightning Bolt *(Foudre Céleste / Kettenblitz)* | EUR · EN / FR / DE | `CTR-P-AXSP` | `00040000000F7D00` | **Vista previa** (verificado hasta el prólogo cap. 1) |
| Inazuma Eleven 3: Rayo Celeste | EUR · EN / ES / IT | `CTR-P-AXSZ` | `00040000000F7E00` | **Vista previa** (verificado hasta el prólogo cap. 1) |

Cada cartucho conserva su título original según el idioma activo. Los hashes SHA-1 verificados figuran en [`config/ie3_eur/dumps.json`](../../config/ie3_eur/dumps.json); la documentación técnica cubre el análisis de las 6 ediciones ([`docs/EDITIONS-IE3.md`](../EDITIONS-IE3.md)), el formato de partida guardada y RAM ([`docs/IE3-SAVE.md`](../IE3-SAVE.md)) y la guía de mods y texturas HD ([`docs/MODS.md`](../MODS.md)); los datos del juego (estadísticas de los jugadores, supertécnicas, equipos, `tools/ie3_data.py` con aleatorizador) están en [`docs/IE3-DATA.md`](../IE3-DATA.md).

Para preparar el volcado de tu propio cartucho:
1. Vuelca el cartucho con GodMode9 (*Dump cart (trimmed)*).
2. Si está cifrado, descífralo (*Decrypt file*).
3. Colócalo en `dump/`.

## Compilación y controles

Requisitos de compilación: Rust, CMake 3.24+, Ninja, un compilador de C/C++ (Clang, GCC o MSVC) y SDL3. Los pasos completos de compilación y todos los controles están en el [README en inglés](../../README.md#controls) y en [`docs/development/DEVELOPMENT.md`](../development/DEVELOPMENT.md).

Atajos principales: menú de pausa `Esc`, avance rápido `Tab` / `R2` (mantener pulsado) o `F2`, intercambiar pantallas `F4`, pantalla completa `F11`, captura de pantalla `F12`.

## Créditos y aviso legal

- [Clockwork](https://github.com/watchmakerers/clockwork) (watchmakerers, MIT): recompilador estático, extractor de volcados y runtime base.
- [Zakuro](https://github.com/fearkov/zakuro) (fearkov, MIT): cargador de módulos CRO y servicio `ldr:ro`, portados a C++.
- [ctrnative](https://github.com/zeranemesis/ctrnative) (zeranemesis, MIT): referencia para ejecutar los módulos CRO de *Inazuma Eleven 3*.
- [SDL3](https://libsdl.org) (licencia zlib), [Dear ImGui](https://github.com/ocornut/imgui) (MIT) y matheus2x.

El código del motor se distribuye bajo [licencia MIT](../../LICENSE) (detalles completos en [`THIRD_PARTY.md`](../../THIRD_PARTY.md)). *Inazuma Eleven* y sus personajes pertenecen a LEVEL-5 Inc. Necesitas una copia legítima del juego; los archivos recompilados contienen código del juego y son exclusivamente para uso personal.
