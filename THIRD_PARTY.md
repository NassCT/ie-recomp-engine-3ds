# Third-party code

Code, fonts, and libraries in this repository — or linked/packaged into kits (`licenses/`) — that come from or are ported from other projects, together with their licences.

The project and runtime dependencies listed here use permissive open-source licences. The Android preparation kit additionally bundles a native compiler and Rust library dependencies; its exact supplied license texts and outstanding audit gaps must be reviewed before public distribution.

## Summary

| Component | Version / Source | Licence | Location / Kit staging |
|---|---|---|---|
| **Clockwork** | Upstream `422e07e4e86895edb8a7f9af00c1cb95d28326ee` ([watchmakerers/clockwork](https://github.com/watchmakerers/clockwork)) | MIT License | Base engine (`tools/ctrx`, `tools/recomp`, `runtime/`); copyright kept in [`LICENSE`](LICENSE) |
| **Zakuro** | [fearkov/zakuro](https://github.com/fearkov/zakuro) | MIT License | Ported CRO loader and `ldr:ro` (`runtime/src/hle/{cro,ldr_ro}.cpp`, `tools/recomp/src/cro.rs`) |
| **AMD FidelityFX Super Resolution 1 (FSR 1)** | `ffx_fsr1.h` ([GPUOpen-Effects/FidelityFX-FSR](https://github.com/GPUOpen-Effects/FidelityFX-FSR)), Copyright (c) 2021 Advanced Micro Devices, Inc. | MIT License | [`runtime/src/video/post/shaders/easu.frag.hlsl`](runtime/src/video/post/shaders/easu.frag.hlsl), [`rcas.frag.hlsl`](runtime/src/video/post/shaders/rcas.frag.hlsl), [`LICENSE-fidelityfx-fsr.txt`](runtime/src/video/post/shaders/LICENSE-fidelityfx-fsr.txt); compiled in `runtime/src/video/post/shaders_embedded.h` (taken from the IE Recomp DS engine) |
| **SMAA (Enhanced Subpixel Morphological Antialiasing)** | [iryoku/smaa](https://www.iryoku.com/smaa/), Copyright (C) 2013 Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro, Diego Gutierrez | MIT License | [`runtime/src/video/post/shaders/smaa/SMAA.hlsl`](runtime/src/video/post/shaders/smaa/SMAA.hlsl), its lookup tables in `shaders_embedded.h`, [`LICENSE-smaa.txt`](runtime/src/video/post/shaders/LICENSE-smaa.txt) |
| **FXAA** | Clean-room HLSL implementation following Timothy Lottes' FXAA 3.11 algorithm (NVIDIA), from the IE Recomp DS engine | MIT License (engine) | [`runtime/src/video/post/shaders/fxaa.frag.hlsl`](runtime/src/video/post/shaders/fxaa.frag.hlsl) |
| **ctrnative** | [zeranemesis/ctrnative](https://github.com/zeranemesis/ctrnative) | MIT License | Design reference for IE3 CRO startup (`__aeabi_atexit` → `nnroAeabiAtexit_`); no files copied |
| **Dear ImGui** | `v1.92.2` ([ocornut/imgui](https://github.com/ocornut/imgui)) | MIT License | Vendored in `runtime/third_party/imgui` ([`LICENSE.txt`](runtime/third_party/imgui/LICENSE.txt), kit `licenses/LICENSE-imgui.txt`) |
| **stb headers** | Bundled with Dear ImGui (`imstb_truetype.h`, `imstb_rectpack.h`, `imstb_textedit.h`, Sean Barrett) | MIT / Public Domain | `runtime/third_party/imgui/imstb_*.h`; `imstb_truetype.h` also rasterizes the in-memory `shared_font` fallback |
| **Barlow Semi Condensed** | Copyright 2017 The Barlow Project Authors ([jpt/barlow](https://github.com/jpt/barlow)) | SIL OFL 1.1 | `fonts_embedded.h`, [`OFL-BarlowSemiCondensed.txt`](runtime/src/frontend/ui/fonts/OFL-BarlowSemiCondensed.txt) |
| **Inter** (outlines of its letters) | Copyright 2016 The Inter Project Authors ([rsms/inter](https://github.com/rsms/inter)) | SIL OFL 1.1 | `runtime/src/video/game_font.inc`, [`OFL-Inter.txt`](runtime/src/frontend/ui/fonts/OFL-Inter.txt) |
| **Kanit** | Copyright 2020 The Kanit Project Authors ([cadsondemak/kanit](https://github.com/cadsondemak/kanit)) | SIL OFL 1.1 | `fonts_embedded.h`, [`OFL-Kanit.txt`](runtime/src/frontend/ui/fonts/OFL-Kanit.txt) |
| **Noto Sans JP** (subset) | Copyright 2014–2021 Adobe (with Reserved Font Name 'Source') | SIL OFL 1.1 | `fonts_embedded.h`, [`OFL-NotoSansJP.txt`](runtime/src/frontend/ui/fonts/OFL-NotoSansJP.txt) |
| **SDL3** | `3.4.16` in Linux CI, `3.4.22` in Windows CI ([libsdl.org](https://libsdl.org)) | zlib License | Linked at build time; staged in kits (`licenses/LICENSE-SDL3.txt`) |
| **`memmap2`** | `0.9.11` (`Cargo.lock`) | MIT OR Apache-2.0 | Rust dependency of `tools/ctrx` (memory-mapped dump reading) |
| **`libc`** | `0.2.191` (`Cargo.lock`) | MIT OR Apache-2.0 | Transitive Unix FFI dependency of `memmap2` in `tools/ctrx` |

> **Offline shader build tools (not linked or bundled):** `tools/build-shaders.sh` optionally uses `glslangValidator` (Apache-2.0 / BSD-3-Clause) and `spirv-cross` (Apache-2.0 / MIT) at development time to regenerate SPIR-V and Metal MSL 2.3 sources in `runtime/src/video/gpu/shaders.inc`. `tools/recomp` has zero external Rust crate dependencies.

## Clockwork (MIT)

This engine starts from [Clockwork](https://github.com/watchmakerers/clockwork) (upstream commit
`422e07e4e86895edb8a7f9af00c1cb95d28326ee`): the recompiler (`tools/recomp`), the dump unpacker
(`tools/ctrx`) and the runtime (`runtime/`). Its licence is the repository's [LICENSE](LICENSE), which keeps
its copyright line.

## Zakuro (MIT)

The CRO module support (the `ldr:ro` service in `runtime/src/hle/ldr_ro.cpp`, the module loader in
`runtime/src/hle/cro.cpp`, and the module format read by `tools/recomp/src/cro.rs`) is ported from
[Zakuro](https://github.com/fearkov/zakuro) (`zakuro-core/src/cro`, `zakuro-core/src/services/ldr_ro.rs`).

```
MIT License

Copyright (c) 2026 fearkov

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## ctrnative (MIT)

[ctrnative](https://github.com/zeranemesis/ctrnative) was the reference for running Inazuma Eleven 3's
modules: binding a module's `__aeabi_atexit` to the static module's `nnroAeabiAtexit_`, as `ldr:ro`
does. No file of it is copied; its `sysdata` files are not used.

```
MIT License

Copyright (c) 2026 zeranemesis

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Dear ImGui (MIT) & stb headers (MIT / Public Domain)

Dear ImGui `v1.92.2` (core plus SDL3 and `SDL_Renderer3` backends) is vendored unmodified in `runtime/third_party/imgui`, with its own [licence](runtime/third_party/imgui/LICENSE.txt).

Dear ImGui bundles Sean Barrett's single-file `stb` libraries (`imstb_truetype.h`, `imstb_rectpack.h`, `imstb_textedit.h`, dual-licensed MIT / Public Domain). `imstb_truetype.h` is also used directly by `runtime/src/hle/shared_font.cpp` to rasterize the clean-room 3DS shared font fallback in memory.

## Embedded fonts (SIL Open Font License 1.1)

Three open-source font families are embedded in `runtime/src/frontend/ui/fonts_embedded.h` under the **SIL Open Font License 1.1**, with their full licence texts stored in `runtime/src/frontend/ui/fonts/` and copied into kits (`licenses/`):

- **Barlow Semi Condensed** (Copyright 2017 The Barlow Project Authors — [`OFL-BarlowSemiCondensed.txt`](runtime/src/frontend/ui/fonts/OFL-BarlowSemiCondensed.txt)): used for body text in the in-game pause menu **and** rasterized in memory by `runtime/src/hle/shared_font.cpp` as the clean-room 3DS `shared_font` fallback (removing any requirement for an external Nintendo `shared_font.bin`).
- **Inter** (Copyright 2016 The Inter Project Authors — [`OFL-Inter.txt`](runtime/src/frontend/ui/fonts/OFL-Inter.txt)): the outlines fitted on the letters of the player's cartridge when « Game font » is in HD.
- **Kanit** (Copyright 2020 The Kanit Project Authors — [`OFL-Kanit.txt`](runtime/src/frontend/ui/fonts/OFL-Kanit.txt)): used for headings in the in-game pause menu.
- **Noto Sans JP** (subset; Copyright 2014–2021 Adobe, with Reserved Font Name 'Source' — [`OFL-NotoSansJP.txt`](runtime/src/frontend/ui/fonts/OFL-NotoSansJP.txt)): used for Japanese interface labels and achievements in the in-game pause menu.

## External libraries (linked at build time)

- **SDL3** (`3.4.16` in Linux CI, `3.4.22` in Windows CI, [zlib License](https://libsdl.org/license.php)): windowing, `SDL_GPU` / `SDL_Renderer` backend, audio output, and controller input.
- **`memmap2`** `0.9.11` (MIT OR Apache-2.0): memory-mapped dump reading in `tools/ctrx`.
- **`libc`** `0.2.191` (MIT OR Apache-2.0): transitive Unix FFI crate used by `memmap2` in `tools/ctrx`.

### SDL3 (zlib License)

```
Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not
   be misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```

## Android phone preparation (`ie3-phone`)

The local `ie3-phone` package is part of this MIT-licensed repository. The following registry
packages are present in its Android-target Cargo metadata (including build-time dependencies).
Their declared licenses below are metadata, not an assertion that every text is available or every package is linked.

| Crate | Version | Declared license |
|---|---|---|
| `block-buffer` | 0.10.4 | MIT OR Apache-2.0 |
| `bytes` | 1.12.2 | MIT |
| `cesu8` | 1.1.0 | Apache-2.0/MIT |
| `cfg-if` | 1.0.5 | MIT OR Apache-2.0 |
| `combine` | 4.6.9 | MIT |
| `cpufeatures` | 0.2.17 | MIT OR Apache-2.0 |
| `crypto-common` | 0.1.7 | MIT OR Apache-2.0 |
| `digest` | 0.10.7 | MIT OR Apache-2.0 |
| `generic-array` | 0.14.7 | MIT |
| `itoa` | 1.0.19 | MIT OR Apache-2.0 |
| `jni` | 0.21.1 | MIT/Apache-2.0 |
| `jni-sys` | 0.3.1 | MIT OR Apache-2.0 |
| `jni-sys` | 0.4.1 | MIT OR Apache-2.0 |
| `jni-sys-macros` | 0.4.1 | MIT OR Apache-2.0 |
| `libc` | 0.2.191 | MIT OR Apache-2.0 |
| `log` | 0.4.35 | MIT OR Apache-2.0 |
| `memchr` | 2.8.4 | Unlicense OR MIT |
| `memmap2` | 0.9.11 | MIT OR Apache-2.0 |
| `proc-macro2` | 1.0.107 | MIT OR Apache-2.0 |
| `quote` | 1.0.47 | MIT OR Apache-2.0 |
| `same-file` | 1.0.6 | Unlicense/MIT |
| `serde_core` | 1.0.230 | MIT OR Apache-2.0 |
| `serde_json` | 1.0.157 | MIT OR Apache-2.0 |
| `sha2` | 0.10.9 | MIT OR Apache-2.0 |
| `syn` | 2.0.119 | MIT OR Apache-2.0 |
| `thiserror` | 1.0.69 | MIT OR Apache-2.0 |
| `thiserror-impl` | 1.0.69 | MIT OR Apache-2.0 |
| `typenum` | 1.20.1 | MIT OR Apache-2.0 |
| `unicode-ident` | 1.0.27 | (MIT OR Apache-2.0) AND Unicode-3.0 |
| `version_check` | 0.9.5 | MIT/Apache-2.0 |
| `walkdir` | 2.5.1 | Unlicense/MIT |
| `zmij` | 1.0.23 | MIT |

The workspace lockfile also covers non-Android target/development resolution: `serde`,
`serde_derive`, an additional `syn` version, `winapi-util`, `windows-link`, `windows-sys`,
`windows-targets`, `windows_aarch64_gnullvm`, `windows_aarch64_msvc`, `windows_i686_gnu`,
`windows_i686_msvc`, `windows_x86_64_gnu`, `windows_x86_64_gnullvm`, and
`windows_x86_64_msvc`. These are not in the Android-target metadata inventory; audit the
actual target before distributing other builds.

Android preparation uses LLVM/Clang/LLD 21.1.8 (Apache-2.0 with LLVM exception),
Android NDK r29 (multiple notices), and Rust standard-library notices for the exact toolchain.
Collect supplied license notices with `tools/phone_notices.py`; the generated index explicitly
records outstanding gaps, including the absent `cesu8` referenced LICENSE-RUST.txt and
standalone `jni-sys-macros` license text in the audited crate distribution. No new toolchain
or external file is fetched by this inventory.
