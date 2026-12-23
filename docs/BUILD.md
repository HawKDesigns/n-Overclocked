# Building by hand

The launcher runs these steps for you. This page is for building from a terminal
or an IDE.

All commands run from an **x64 Native Tools / Developer PowerShell** for Visual Studio,
with Clang 20+ on `PATH` (Visual Studio's `VC\Tools\Llvm\x64\bin`, or LLVM's installer).

## 1. ReXGlue SDK

```
cd thirdparty\rexglue-sdk
cmake --preset win-amd64
cmake --build out\build\win-amd64 --config Release --target install
```

This installs to `thirdparty\rexglue-sdk\out\install\win-amd64`, which the project's
`CMakePresets.json` already points `CMAKE_PREFIX_PATH` at.

## 2. Game files

```
thirdparty\rexglue-sdk\out\install\win-amd64\bin\rexglue.exe vfs dump <STFS package> project\assets
```

The STFS package is the extension-less file inside the game zip
(`5841085C\000D0000\<hash>`). `project\assets` must end up holding `default.xex`,
`Data0.zip`, `Data1.zip` and the rest.

## 3. Shaders

Configure once, build `fxconv`, then convert:

```
cd project
cmake --preset win-amd64
cmake --build out\build\win-amd64 --config Release --target fxconv
tar -xf assets\Data0.zip -C ..\work\data0
out\build\win-amd64\Release\fxconv.exe --data ..\work\data0 --out shaders_out ^
    --dxc ..\thirdparty\dxc\bin\x64\dxc.exe --all ..\work\data0\Shaders
```

`fxconv` writes one `.hlsl`, `.json` and a `.dxil`/`.spv` pair per entry point for
each effect, plus `index.json`. The build copies `shaders_out` next to `nplus.exe`
as `shaders\`.

## 4. The game

```
cmake --build --preset win-amd64-release
```

The first build runs `rexglue codegen` (about 10 seconds), then compiles about 200
generated C++ files. The program is `project\out\build\win-amd64\Release\nplus.exe`,
next to the SDK libraries.

Options:

| CMake option | Default | Meaning |
|---|---|---|
| `NPLUS_XENOS_FALLBACK` | `ON` | Ship ReXGlue's Xenos GPU drivers as a runtime fallback |

## 5. Settings

`nplus.exe` reads `nplus.toml` from its own folder. The launcher writes the file; a
minimal hand-written one:

```toml
[title]
game_root = "C:/path/to/NPlusRecomp/project/assets"

[app]
user_root = "C:/path/to/NPlusRecomp/user"

[kernel]
license_mask = 4294967295   # full game rather than the XBLA trial

[gpu]
driver = "d3d12"            # "null" with [nplus] renderer = "native"

[nplus]
renderer = "xenos"          # or "native"
```

DLC packages go in `<user_root>\0000000000000000\5841085C\00000002\` as the
extension-less STFS files from the level pack zips.

## Linux (development only)

The project also builds on Linux with Clang 20 (`linux-amd64` presets). The native
renderer uses Plume's Vulkan backend there. This is how the code in this repository
was compile-tested; Windows 11 is the target.

## Making a release

Push a tag that looks like `v1.0` or `v1.2.3`:

```
git tag v1.0
git push origin v1.0
```

`.github/workflows/release.yml` then runs on GitHub's Windows machine:

1. `git archive` makes `NPlusOverclocked-source-v1.0.zip` from the tagged commit, and its SHA-256 is taken.
2. The launcher is built with `-DNPLUS_RELEASE=ON`, the version, and that zip's download address and
   SHA-256. The C++ runtime is linked in and the build machine's folder names are left out, so
   `NPlusLauncher.exe` is a single file.
3. Both files are attached to the GitHub release for the tag (created with `.github/release-notes.md`
   plus GitHub's generated change list, or added to a release you already drafted).

A release launcher only ever installs the source of its own release, and refuses a download whose
SHA-256 differs. To rebuild a tag, run the workflow by hand (Actions → Release → Run workflow).

To try a release launcher locally, point it at any zip of the source tree:

```
cmake -S launcher -B launcher\build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DNPLUS_RELEASE=ON ^
  -DNPLUS_VERSION=0.0.1 -DNPLUS_SOURCE_URL=file:///C:/path/to/source.zip -DNPLUS_SOURCE_SHA256=<sha256>
```

Run the result from outside the source tree (a launcher inside a source tree builds that tree instead).

