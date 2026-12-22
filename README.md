# Kujira Image

**A calm, fast offline photo & video gallery app, image viewer software, `.cbz` comic reader, and everyday photo studio for Windows and Linux.**
Completely offline, lightweight, open source (MIT), and written in C++20 with SDL2 — with a subtle
ocean / whale theme.

**[Website](https://vibecoderist.github.io/kujira-image/)** · **[Microsoft Store](https://apps.microsoft.com/detail/9nr7rrzt04gc)** · **[Snap Store](https://snapcraft.io/kujira-image)** · **[Download latest release](https://github.com/VibeCoderist/kujira-image/releases/latest)**

| Platform | Download |
|---|---|
| Windows (Microsoft Store) | [Get from Microsoft Store](https://apps.microsoft.com/detail/9nr7rrzt04gc) |
| Windows 64-bit installer | [`KujiraImage-setup.exe`](https://github.com/VibeCoderist/kujira-image/releases/latest/download/KujiraImage-setup.exe) |
| Windows 64-bit portable | [`KujiraImage-win64.zip`](https://github.com/VibeCoderist/kujira-image/releases/latest/download/KujiraImage-win64.zip) |
| Linux (Snap Store) | [`snapcraft.io/kujira-image`](https://snapcraft.io/kujira-image) (`sudo snap install kujira-image`) |
| Linux 64-bit portable `.zip` | [`KujiraImage-linux-x86_64.zip`](https://github.com/VibeCoderist/kujira-image/releases/latest/download/KujiraImage-linux-x86_64.zip) |
| Linux 64-bit portable `.tar.gz` | [`KujiraImage-linux-x86_64.tar.gz`](https://github.com/VibeCoderist/kujira-image/releases/latest/download/KujiraImage-linux-x86_64.tar.gz) |

The Windows installer is per-user (no administrator rights, easy uninstall from
“Apps & features”). The portable builds need no installation at all, and nothing ever needs
an account or sends telemetry.

![Kujira Image gallery screenshot](docs/img/gallery.jpg)

## Contents

- [Features](#features)
- [Running](#running)
- [Building on Linux](#building-on-linux)
- [Building on Windows](#building-on-windows)
- [Keyboard shortcuts](#keyboard-shortcuts)
- [Project layout](#project-layout)
- [License](#license)

## Features

### Frameless, single-bar interface
- Custom borderless window on Linux and Windows with integrated minimize / maximize-restore / close
  controls, 8-way edge and corner resizing, drag-to-move on empty top-bar space, and double-click to
  maximize/restore.
- **Dark Ocean** and **Light Sea Mist** themes (`Ctrl+T`), remembered between runs.

### Fast photo, video & comic gallery
- Aspect-preserving photo & video grid with smooth VSync momentum scrolling, **touch drag/flick inertia**,
  **middle-click autoscroll**, and `Ctrl + Scroll` / **touch pinch-to-zoom** tile scaling.
- Zero-bloat **video listing & cached thumbnails** (`.mp4`, `.mov`, `.mkv`, `.webm`, `.avi`, `.m4v`, `.wmv`, `.3gp`, etc.) interleaved right alongside photos with Play badges; clicking opens your OS default video player.
- Optional **Borderless gallery tiles** toggle (`≡`) for clean frameless tiles with tighter spacing.
- Three-way folder view toggle (**Card** / **Line** / **Flat**):
  - **Card** shows folders and `.cbz` archives as 2×2 preview collages with item counts.
  - **Line** unfolds folders inline under chronological date / folder headers.
  - **Flat** recursively collects all photos and videos across subfolders into one continuous thumbnail grid.
- Date timelines from EXIF `DateTimeOriginal` (fast header parsing + persistent cache), a floating
  timeline date pill while scrubbing the scrollbar, and a persistent LRU-pruned disk thumbnail cache.
- Favorites (`♥`), live inline search (`Ctrl+F`), and multi-select batch mode
  (copy to / move to / favorite / trash).
- **Compact 64×64 File-Manager mode** with mouse rectangle (marquee) selection, edge auto-scroll,
  one-click per-month group selection, and double-click Lightbox preview — toggleable anytime in
  Gallery or Import, and **automatically activated** when opening a device with over 200 items selected.
- Native folder pickers: Windows `IFileOpenDialog`; Linux GTK3 `GtkFileChooserDialog`,
  `portable-file-dialogs` (`zenity` / `kdialog` / `matedialog` / `qarma` / `yad`), and `tkinter`
  fallback.

### Comic / strip reader (`.cbz`, `.zip` & folder mode)
- Folders open in the gallery by default with an always-available **Comic** button; `.cbz`/`.zip`
  files open straight in the reader.
- Vertical and horizontal reading modes, configurable page margin (`0–40 px`), page-anchored wheel
  and **touch pinch-to-zoom** (with touch momentum scrolling and **middle-click autoscroll**),
  `Light-` / `Light+` dimmer overlay, and automatic reading-progress resume.
- `< Ch` / `Ch >` (`[` / `]`) sibling chapter navigation.
- Specialist settings live in `≡ → < Comic & Scroll`: page margin, **touch flick momentum**
  (`Off` / `0.8x` / `1.5x` / `2.2x` / `3.0x`), manga mode (right-to-left), reverse scroll direction,
  and an independent reverse-zoom direction.

### Lightbox & Kujira PhotoEngine
- Smooth wheel & **touch pinch-to-zoom** (anchored to cursor or pinch center), touch & mouse pan,
  **right-click context menu** (favorite, edit, info, rotate, copy, save email copy, print, wallpaper, reveal in folder, move to trash),
  EXIF info popover (`I`), fullscreen crossfade slideshow (`S`), copy to clipboard (`Ctrl+C`),
  print (`Ctrl+P`), save an email-sized copy (1920 px), set desktop wallpaper, and safe move to
  trash (`Del`).
- Non-destructive **Edit Studio**: brightness, contrast, saturation, warmth, auto-enhance, crop,
  compare original (hold `Space`), plus `More v` exposure / shadows / highlights / sharpen /
  vignette / horizon straighten, 6 presets, rotate/flip, and undo/redo.

### Camera, phone & SD card import
- Auto-detects removable SD drives, native Windows Portable Devices (WPD / MTP / PTP) on Windows,
  and auto-mounts newly plugged removable drives & MTP/PTP phones via `udisksctl` / `gio` on Linux (without `sudo`).
- Streams photos and videos into the gallery grid as they are found, auto-excludes already-imported items, and
  can organize imports into date subfolders (`YYYY-MM-DD`, `YYYY-MM`, `YYYY/YYYY-MM-DD`).

### Six languages, first-launch auto-detect
English (`en`), Norsk bokmål (`nb`), Svenska (`sv`), Deutsch (`de`), Français (`fr`) and Español
(`es`) in `assets/lang/*.lang`, plus one-click, user-level Windows “Open With” / Default Apps
registration (no administrator rights required).

## Running

Point Kujira at a folder, a `.cbz` archive, or an image:

```bash
kujira /path/to/photos
kujira /path/to/comic.cbz
kujira /path/to/photo.jpg
```

With no arguments it opens your configured / default Pictures folder. On Windows, drop a folder or
file onto `kujira.exe`, or use “Open With”.

### Windows

Run `KujiraImage-setup.exe` for a normal per-user installation with Start Menu and optional
desktop shortcuts, or unzip `KujiraImage-win64.zip` anywhere and run `kujira.exe` directly.
The installer also supports silent use:

```bat
KujiraImage-setup.exe /S /DIR="D:\Apps\Kujira Image" /NOLAUNCH /NODESKTOP
```

Uninstall through Windows “Apps & features” or `uninstall.exe` in the install folder.

### Linux release archive

```bash
unzip KujiraImage-linux-x86_64.zip       # or: tar xzf KujiraImage-linux-x86_64.tar.gz
cd KujiraImage-linux-x86_64
./kujira                                  # or ./install-desktop.sh for a menu entry
```

The portable archive is built on Ubuntu 22.04 and bundles its runtime libraries, so it runs on
Ubuntu 22.04+ and other current distributions without installing SDL2.

### Snap (Snap Store)

```bash
sudo snap install kujira-image
```

Available on the [Snap Store](https://snapcraft.io/kujira-image) with strict confinement (`home` and `removable-media` plugs, plus native XDG desktop portal folder selection). To grant access to external drives or SD cards:

```bash
sudo snap connect kujira-image:removable-media
```

## Building & Installing on Linux

Dependencies: `make`, CMake ≥ 3.20, a C++20 compiler, and SDL2 development packages (`ninja-build` is optional and used automatically when installed).

```bash
sudo apt install build-essential cmake ninja-build libsdl2-dev libsdl2-image-dev libsdl2-ttf-dev
make
sudo make install                         # installs to /usr/local (binary, icon, .desktop & languages)
```

For a per-user install without `sudo`, or to uninstall later:

```bash
make install PREFIX="$HOME/.local"
sudo make uninstall                       # or: make uninstall PREFIX="$HOME/.local"
```

You can also run `make test` to execute the unit tests, or invoke CMake directly (`cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build`). `miniz` is vendored in `third_party/miniz/`; no external zip library is required.

### Tests

The unit tests are fully self-contained: `tests/test_fixtures.cpp` generates a small synthetic media
library (JPEGs with EXIF dates, WebP folders and `.cbz` archives) in the OS temp directory, so
`ctest` passes on a fresh clone without any sample photos.

### Packaging

```bash
./packaging/package-linux.sh build                   # .tar.gz + .zip in dist/
./packaging/package-windows.sh build-win64           # portable .zip in dist/
./packaging/package-windows-installer.sh build-win64 # KujiraImage-setup.exe in dist/ (Wine)
snapcraft pack                                       # kujira-image_<version>_amd64.snap (core24)
```

The installer is built with the vendored [gsetup](https://github.com/steveriemannx/GenesisSetup)
packager. On Linux it runs under Wine with an uncompressed payload (Wine lacks the Cabinet
compression API); CI builds it natively on Windows with MSZIP compression.

## Building on Windows

### Option A: MSVC + vcpkg (recommended)

```powershell
vcpkg install sdl2 sdl2-image[libjpeg-turbo,libwebp] sdl2-ttf
cmake -B build -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake -DKUJIRA_WIN32_GUI=ON
cmake --build build --config Release
```

vcpkg copies the required DLLs next to `kujira.exe`; add `lang\` and `fonts\` from the build output
when distributing.

### Option B: MSYS2 (MinGW-w64)

```bash
pacman -S mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja mingw-w64-x86_64-gcc \
          mingw-w64-x86_64-SDL2 mingw-w64-x86_64-SDL2_image mingw-w64-x86_64-SDL2_ttf
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DKUJIRA_WIN32_GUI=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

### Option C: cross-compile from Linux (MinGW-w64 + Wine)

1. Install `mingw-w64` and Wine.
2. Fetch and prepare the official `libsdl-org` MinGW-w64 archives (`SDL2 2.30.10`,
   `SDL2_image 2.8.4` + WebP DLLs, and `SDL2_ttf 2.22.0`) into `third_party/win64-deps/prefix/`
   (git-ignored):

   ```bash
   ./packaging/fetch-win64-deps.sh
   ```

3. Configure and build:

   ```bash
   cmake -B build-win64 -G Ninja \
     -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake \
     -DCMAKE_PREFIX_PATH=$(pwd)/third_party/win64-deps/prefix \
     -DCMAKE_BUILD_TYPE=Release -DKUJIRA_WIN32_GUI=ON
   cmake --build build-win64
   WINEPREFIX=~/.wine SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
     /usr/lib/wine/wine64 build-win64/tests/kujira_tests.exe
   ./packaging/package-windows.sh build-win64
   # If your SDL2 prefix lives elsewhere, point the packager at its DLLs:
   #   WIN_DLL_DIR=$(pwd)/path/to/sdl2/bin ./packaging/package-windows.sh build-win64
   ```

## Keyboard shortcuts

| Shortcut | Action |
|---|---|
| Wheel / `↑` `↓` / `Space` | Scroll gallery or comic strip |
| `PageUp` `PageDown` / `Home` `End` | Page scroll or jump to start/end (Gallery, Reader & Lightbox) |
| `Ctrl` + Wheel | Zoom gallery tiles or comic strip (anchored) |
| Pinch gesture *(Gallery, Lightbox & Reader)* | Touch pinch-to-zoom anchored to the gesture center (+ touch flick inertia) |
| Wheel *(Lightbox)* | Zoom toward the cursor |
| `←` `→` *(Lightbox)* | Previous / next photo |
| `E` / `R` / `I` / `H` *(Lightbox)* | Edit / Rotate / Info / Favorite |
| `S` *(Lightbox)* | Start / stop slideshow |
| `Ctrl+Z` / `Ctrl+Y` *(Edit)* | Undo / redo |
| Hold `Space` *(Edit)* | Compare with original |
| `Ctrl+C` / `Ctrl+P` / `Del` | Copy / print / move to trash |
| `+` / `-` *(Reader)* | `Light+` / `Light-` (adjust page brightness / dimmer) |
| `[` / `]` *(Reader)* | Previous / next chapter |
| `Ctrl+F` | Search / filter the gallery |
| `F` / `F11` | Fullscreen |
| `Ctrl+T` | Dark Ocean / Light Sea Mist |
| `Esc` / `Backspace` | Back / close edit or crop mode |

## Project layout

See [`ARCHITECTURE.md`](ARCHITECTURE.md) for a full guide to the codebase modules, threading model, caching, and platform layer.

```
src/
  app/          application loop & state
  core/         settings, i18n, favorites, reading progress, natural sort, threads
  index/        library scanning, zip archives, importer, directory monitor
  media/        EXIF, image ops, photo engine, thumbnail cache
  platform/     Linux / Windows native integration (pickers, WPD, trash, wallpaper)
  ui/           theme, fonts, vector icons, widgets, top bar
  views/        gallery, lightbox, strip/comic reader
assets/         language files, Liberation Sans fallback font, Windows icon/manifest
tests/          self-contained unit tests + synthetic fixture generator
packaging/      release packaging scripts
snap/           snapcraft recipe
docs/           static website (GitHub Pages)
```

## License

Kujira Image is released under the [MIT License](LICENSE).
Bundled and linked third-party components are documented in
[`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md).
