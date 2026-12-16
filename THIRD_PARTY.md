# Third-party code

Code in this repository that comes from, or is ported from, other projects, with their licences.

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

## Dear ImGui (MIT)

Vendored in `runtime/third_party/imgui`, with its own [licence](runtime/third_party/imgui/LICENSE.txt).

## Interface fonts (SIL OFL 1.1)

The in-game pause menu embeds Kanit, Barlow Semi Condensed, and a subset of Noto Sans JP in `runtime/src/frontend/ui/fonts_embedded.h`, under the SIL Open Font License 1.1 (`runtime/src/frontend/ui/fonts/OFL-*.txt`).

