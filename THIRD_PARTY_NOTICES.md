# Third-party software

Everything in `thirdparty/` is included with its git history removed. Each project keeps its own licence file.
The upstream `.gitignore` files are removed too: without the submodules' own repositories their rules would
keep sources the build needs (FFmpeg's `config.h`, SIMDe's NEON headers, SDL's shader sources, ...) out of a
commit. The SDK's build output (`thirdparty/rexglue-sdk/out/`) is ignored by the top-level `.gitignore`.
libmspack's `cabextract/mspack/` held symbolic links to its own `libmspack/mspack/` sources; they are
plain copies here, because Windows cannot always unpack or check out symbolic links.

Two small changes let the ReXGlue SDK configure without git metadata, both marked `NPlusRecomp:` in the source:
`thirdparty/rexglue-sdk/thirdparty/CMakeLists.txt` accepts a populated submodule folder without a `.git` entry, and
`thirdparty/rexglue-sdk/cmake/rex_version.cmake` reads the release version (0.13.1) from `REXGLUE_VERSION`.

| Component | Where | Licence |
|---|---|---|
| ReXGlue SDK | `thirdparty/rexglue-sdk` | BSD 3-Clause (`LICENSE`); parts derived from Xenia (BSD). The `rexglue` command-line tool links GNU binutils' PowerPC disassembler and is GPL-2.0-or-later as a whole; the SDK libraries and the games built with them do not link that code. |
| ReXGlue submodules | `thirdparty/rexglue-sdk/thirdparty/*` | Each under its own licence: SDL3 (zlib), Dear ImGui (MIT), FFmpeg (LGPL-2.1+, built as libavcodec/libavutil subsets), glslang (BSD/Apache-2.0), libmspack (LGPL-2.1), spdlog (MIT), toml++ (MIT), simde (MIT), xxHash (BSD-2), Catch2 (BSL-1.0), CLI11 (BSD-3), inja (MIT), Tracy (BSD-3), ExCrypt (see its folder), TLSF (BSD), Vulkan-Headers (Apache-2.0/MIT), Vulkan Memory Allocator (MIT) |
| Plume | `thirdparty/plume` | MIT (`LICENSE`); contrib: D3D12MemoryAllocator (MIT), VulkanMemoryAllocator (MIT), volk (MIT), Vulkan-Headers (Apache-2.0/MIT), metal-cpp (Apache-2.0) |
| DirectX Shader Compiler binaries | `thirdparty/dxc` | `dxc.exe`, `dxcompiler.dll`, `dxc-linux` and `libdxcompiler.so` are from Microsoft's DirectXShaderCompiler (University of Illinois/NCSA Open Source License); `dxil.dll` and `libdxil.so` are Microsoft's redistributable shader signing libraries. Taken from the `dxc-bin` package used by hedge-dev's XenosRecomp. |

## Code in this repository

The launcher, the recomp project sources (`project/src`), `tools/fxconv` and `tools/re` were
written for this project.

## Game content

No N+ game data, executables or shaders are included. N+ is © Metanet Software / Slick
Entertainment. The build reads your own copy of the game at build time, and the files it
generates from it (recompiled C++, converted shaders) stay on your machine.
