# Motor IE Recomp 3DS: Inazuma Eleven 3

[![Build](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/build.yml)
[![Tests](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml/badge.svg?branch=dev)](https://github.com/NassCT/ie-recomp-engine-3ds/actions/workflows/tests.yml)
[![Licencia: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](../../LICENSE)
[![Discord](https://img.shields.io/badge/Discord-IE%20Recomp-5865F2?logo=discord&logoColor=white)](https://discord.gg/wWQhqh8KJU)

🌐 [English](../../README.md) · [Français](../../README.fr.md) · [Italiano](README.it.md) · [日本語](README.ja.md) · **Español** · [Deutsch](README.de.md)

Un port nativo para PC de **Inazuma Eleven 3** (Nintendo 3DS, Europa: *¡La amenaza del Ogro!*, *Fuego Explosivo* y *Rayo Celeste*) mediante **recompilación estática**. El código ARM del juego — tanto el ejecutable principal como sus módulos CRO — se traduce a C de antemano y se compila de forma nativa para tu ordenador. Los servicios del sistema de 3DS, la GPU (PICA200) y el procesador de sonido (DSP) se reimplementan a su alrededor. Sin emulador, sin firmware de 3DS.

Este repositorio aloja el motor 3DS del proyecto IE Recomp. **Para jugar, descarga el [lanzador IE Recomp](https://github.com/NassCT/ie-recomp/releases/latest)** ([repositorio](https://github.com/NassCT/ie-recomp)). Los juegos de Nintendo DS (*Inazuma Eleven* e *Inazuma Eleven 2*) cuentan con su propio motor.

> [!IMPORTANT]
> **El juego no está incluido.** Este repositorio no contiene datos ni código del juego. Usa el volcado descifrado de un cartucho que poseas: el juego se extrae, se recompila y se compila localmente en tu ordenador. Proyecto de fans sin ánimo de lucro y sin afiliación con LEVEL-5 ni Nintendo.

> [!NOTE]
> **Vista previa (`0.1.0`, aún no publicada).** Los **6 cartuchos europeos** (*¡La amenaza del Ogro!*, *Fuego Explosivo* y *Rayo Celeste* — ediciones `EN / FR / DE` y `EN / ES / IT`) están verificados en directo con audio DSP desde el logotipo de Level-5 hasta la pantalla de título localizada, Nueva partida, introducción del nombre, creación de partida guardada y las primeras escenas del Capítulo 1, sin necesidad de ningún archivo `shared_font.bin` externo (fuente de sistema SIL OFL 1.1 sintetizada en memoria).
>
> Funciones ya disponibles:
> - **Vídeo y PICA200:** rasterizador por software PICA200 acelerado ×3,15–×3,47 bit a bit, shaders GPU SPIR-V Vulkan/D3D12 y **Metal MSL 2.3** nativos con respaldo por software seguro, **Pantalla panorámica** (`Automático`, `16:10`, `16:9`, `21:9`, `Desactivado`), **Resolución 3D** fija (`×1`–`×4`) o `Automático`, prueba de rendimiento 3D integrada (`--benchmark` o menú de pausa), límite de `30`/`60` fps, filtro `LCD`, pantalla pequeña arrastrable con el ratón y **modo segunda ventana** (`second_window`).
> - **Audio y comodidad:** `AudioPacer` adaptativo con fundidos anticlic y registros limpios, **Avance rápido** ×2–×10 (`R2` / `Tab` mantenido, `F2` alternar) con indicador en pantalla y capturas PNG asíncronas (`F12`).
> - **Menú de pausa y controles:** menú de pausa IE Recomp en **6 idiomas** (EN / FR / IT / JA / ES / DE) con ayuda por opción, **esquema interactivo de Nintendo 3DS** y asignaciones múltiples de teclado y mando.
> - **Logros y ecosistema:** pestaña **Logros** y avisos emergentes con guardado JSON atómico y puente opcional `RL_SESSION` para RecompLauncher, presencia de Discord siempre activa por IPC local, integración CLI/INI para las 6 ediciones (`ie3*.ini`) y empaquetado del kit (`tools/kit.py`).
>
> Las capturas de pantalla llegarán con la primera versión publicada.

## Volcados aceptados (6 cartuchos europeos verificados)

| Título del cartucho | Región · Idiomas | Código de producto | Title ID | Estado |
|---|---|---|---|---|
| Inazuma Eleven 3: Team Ogre Attacks! *(Les Ogres attaquent ! / Team Oger greift an!)* | EUR · EN / FR / DE | `CTR-P-AXGP` | `00040000000F7F00` | **Vista previa** (verificado hasta el prólogo cap. 1) |
| Inazuma Eleven 3: ¡La amenaza del Ogro! | EUR · EN / ES / IT | `CTR-P-AXGZ` | `00040000000F8000` | **Vista previa** (verificado hasta el prólogo cap. 1) |
| Inazuma Eleven 3: Bomb Blast *(Feu Explosif / Explosion)* | EUR · EN / FR / DE | `CTR-P-AXBP` | `00040000000F7B00` | **Vista previa** (verificado hasta el prólogo cap. 1) |
| Inazuma Eleven 3: Fuego Explosivo | EUR · EN / ES / IT | `CTR-P-AXBZ` | `00040000000F7C00` | **Vista previa** (verificado hasta el prólogo cap. 1) |
| Inazuma Eleven 3: Lightning Bolt *(Foudre Céleste / Kettenblitz)* | EUR · EN / FR / DE | `CTR-P-AXSP` | `00040000000F7D00` | **Vista previa** (verificado hasta el prólogo cap. 1) |
| Inazuma Eleven 3: Rayo Celeste | EUR · EN / ES / IT | `CTR-P-AXSZ` | `00040000000F7E00` | **Vista previa** (verificado hasta el prólogo cap. 1) |

Cada cartucho conserva su título original según el idioma activo. Los hashes SHA-1 verificados figuran en [`config/ie3_eur/dumps.json`](../../config/ie3_eur/dumps.json) y el análisis estructural de las 6 ediciones está en [`docs/EDITIONS-IE3.md`](../EDITIONS-IE3.md).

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
