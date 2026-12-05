# Third-Party Licenses

Kujira Image itself is released under the [MIT License](LICENSE).
It bundles or links the following third-party components. Full license texts are in
[`LICENSES/`](LICENSES/).

## Vendored source

| Component | Location | License | Copyright |
|---|---|---|---|
| **miniz** (zip/`miniz.c`) | `third_party/miniz/` | MIT | © 2013-2014 RAD Game Tools & Valve Software; © 2010-2014 Rich Geldreich & Tenacious Software LLC |
| **Portable File Dialogs** | `third_party/pfd/portable-file-dialogs.h` | WTFPL v2 | © 2018–2022 Sam Hocevar |
| **Liberation Sans** | `assets/fonts/LiberationSans-Regular.ttf` | SIL Open Font License 1.1 | © 2010 Google Corporation (Arimo/Tinos/Cousine); © 2012 Red Hat, Inc. (Liberation) |
| **gsetup** (Windows installer builder) | `third_party/gsetup/` | MIT | © 2026 gsetup contributors |

- miniz license: same text as the MIT license, see `third_party/miniz/LICENSE`.
- Portable File Dialogs: [`LICENSES/WTFPL-2.txt`](LICENSES/WTFPL-2.txt).
- Liberation Sans: [`LICENSES/OFL-1.1.txt`](LICENSES/OFL-1.1.txt).
- gsetup: [`LICENSES/gsetup-MIT.txt`](LICENSES/gsetup-MIT.txt) (the installer stub compiled
  from it is embedded in `KujiraImage-setup.exe`).

## Linked / redistributed binaries

The Windows release bundle (`KujiraImage-win64.zip`) ships the following DLLs, and the
Linux build links against these libraries:

| Component | License | Copyright |
|---|---|---|
| **SDL2** (`SDL2.dll` / `libSDL2-2.0`) | zlib | © 1997-2024 Sam Lantinga |
| **SDL2_image** | zlib | © 1997-2024 Sam Lantinga |
| **SDL2_ttf** | zlib | © 1997-2024 Sam Lantinga |
| **libwebp / libwebpdemux** | BSD-3-Clause | © 2010 Google Inc. |

- SDL2 family: [`LICENSES/Zlib.txt`](LICENSES/Zlib.txt).
- libwebp: [`LICENSES/BSD-3-Clause.txt`](LICENSES/BSD-3-Clause.txt).

The Windows executable is built with MinGW-w64; the GCC runtime (`libstdc++`,
`libgcc`, `winpthread`) is linked statically under the GCC Runtime Library Exception.

## Build-only dependencies (not redistributed)

CMake, Ninja, GCC/Clang/MSVC and the SDL2 development packages are used to build
Kujira Image and are not part of the distributed binaries. On Linux the application
links against the distribution-provided SDL2 libraries (zlib license).
