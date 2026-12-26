# Kujira Image — Codebase Architecture

This document is a concise guide to how **Kujira Image** is structured, how data flows through the application, and the key design invariants to preserve when making changes.

---

## 1. High-Level Overview

Kujira Image is a native **C++20 / SDL2** desktop application built as a single static core library (`kujira_core`, shared by both the `kujira` executable and `kujira_tests`) with zero heavy GUI framework dependencies. All UI chrome, vector icons, sliders, scrollbars, popovers, and smooth scrolling are rendered directly through `SDL_Renderer`.

```text
main.cpp
  └─ App (src/app/) — SDL event loop, state machine, frameless windowing, async orchestration
       ├─ TopBar & UI widgets (src/ui/) — single top bar, popovers, shared menu model, cursor policy, themes, vector icons, UTF-8 text
       ├─ Views (src/views/)
       │    ├─ GalleryView      — grid/split-section layout, scrollbar scrubbing, batch select, import grid
       │    ├─ LightboxView     — single-photo viewer, zoom/pan, slideshow, EXIF info, live Edit Studio
       │    └─ StripReaderView  — vertical / horizontal / manga RTL comic reader, windowed page cache
       ├─ Media pipeline (src/media/)
       │    ├─ ThumbCache       — two-tier GPU LRU + disk JPEG cache with prioritized worker pool
       │    ├─ ImageOps         — image decoding (disk, .cbz, WPD), rotate/crop/flip, PNG/JPEG export
       │    ├─ PhotoEngine      — non-destructive tone/color/sharpen/vignette/straighten/preset pipeline
       │    └─ Exif             — fast 16 KB JPEG header parser (DateTimeOriginal, camera/shot, orientation)
       ├─ Indexing & Import (src/index/)
       │    ├─ LibraryIndex     — directory scanning (Card & Expanded), nested inspect cache, EXIF cache
       │    ├─ ZipArchive       — miniz wrapper with cached entry lists for .cbz/.zip archives
       │    ├─ DirectoryMonitor — lightweight background polling for filesystem changes
       │    └─ Importer         — camera/SD/MTP streaming scan, deduplication, date-subfolder copy
       ├─ Core utilities (src/core/) — Types, Utf8, Settings, Favorites, ReadingProgress, I18n, NaturalSort, ThreadPool, ScanCache, AsyncJob, PeriodicGate, DateTime
       └─ Platform layer (src/platform/) — OS pickers, Trash, clipboard, wallpaper, WPD (Windows), GTK3 (Linux)
```

---

## 2. Module Guide

### `src/app/` — Application Coordinator
- **`App.hpp` / `App.cpp`**: Owns the SDL2 window/renderer, event loop, and the 4-state view machine (`Gallery`, `Import`, `Lightbox`, `StripReader`). `App.cpp` is split by responsibility into six translation units sharing the one public header: `App.cpp` (lifecycle: init/run/shutdown, window, async-result pump), `AppEvents.cpp` (event-domain dispatch + rename modal), `AppGalleryFlow.cpp` (scan cache, filtering, selection, batch ops, navigation, lightbox/edit actions), `AppImportFlow.cpp` (import pipeline + device polling), `AppCallbacks.cpp` (TopBar callback assembly and view-settings delegates) and `NavigationState.cpp` (nav-stack state + pure root derivations). Gallery items and their search index live in one `App::ItemSearchIndex` struct (items + parallel lowercase search/month vectors, `rebuild()`/`consistent()`), and recent scans in a `ScanCache` value class (`src/core/ScanCache.hpp`) owning the 256 MiB byte budget with oldest-first eviction. Scans are described by one `LibraryIndex::ScanRequest` dispatched through `LibraryIndex::scan_for()` — the same struct feeds the cache-key builder. The full cache-key grammar (mode prefix + sort/reversed flags + subdirectory or root list) lives in `src/index/ScanCacheKey.hpp` with its own unit test, and the where-the-user-is state (Back-stack, active root, current subdirectory) with its pure root derivations lives in `src/app/NavigationState.hpp/.cpp`; App keeps one-line delegate methods.
- **`WindowingState.hpp`**: The frameless/fullscreen flag cluster (fullscreen, maximized, vsync, manual drag, drag pending/dragging, fullscreen-topbar visibility) grouped once — the `TopBarState` / `NavigationState` pattern applied to App itself; the manual-drag coordinate bookkeeping stays in App (data, not flags).
  - **Idle-first loop**: Sleeps via `SDL_WaitEventTimeout` when idle so background CPU usage stays near 0%; wakes immediately on input, texture uploads, animations, or async job completion.
  - **Frameless windowing**: Uses `SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE` with `SDL_SetWindowHitTest` for 8-way native edge/corner resizing. On X11 and Windows/Wine, empty TopBar dragging and double-click Maximize/Restore are handled in-app (with an explicit self-resetting double-click tracker so repeated double-clicks in the same spot always work and single clicks never unmaximize). On Windows/Wine, maximizing sizes directly to `SDL_GetDisplayUsableBounds()` so the taskbar is respected and Wine `WS_POPUP` deadlocks are avoided.
  - **Gallery Scan Cache (`gallery_scan_cache_`)**: Caches recent folder scan results keyed by `(mode, sort, path/roots)` so switching `Cards` ↔ `Lines`, `Name` ↔ `Date`, or navigating `Back` is instantaneous. Bounded by an estimated-byte budget (~256 MiB) with oldest-first eviction, so very large libraries cannot grow it without limit. Automatically invalidated on filesystem changes (`monitor_dirty_`), folder add/remove, import, trash, or language change.

### `src/core/` — Core Data, Persistence & i18n
- **`Types.hpp`**: Fundamental value types (`Rect`, `Color`, `MediaKey`, `GalleryItem`, `EditParams`, `ThemeMode`, `SortMode`, `StripDirection`, `ImportNaming`, `PhotoPreset`) and extension predicates. Also owns `SurfacePtr`/`SurfaceDeleter` (generic SDL surface ownership) and `preset_name()` (PhotoPreset label vocabulary) so the UI layer never depends on `media/`.
  - `MediaKey` uniquely identifies any renderable image across three sources: regular disk files, `.cbz`/`.zip` archive members (`archive_entry`), and Windows WPD MTP/PTP camera objects (`wpd_device_id` + `wpd_object_id`).
- **`Utf8.hpp`**: Cross-platform UTF-8 ↔ `std::filesystem::path` helpers (`utf8_to_path`, `path_to_utf8`, `path_filename_utf8`, `path_stem_utf8`, `path_generic_utf8`). Always use these instead of `.string()` / `.u8string()` directly so non-ASCII filenames work identically on Linux and Windows MinGW/MSVC.
- **`Strings.hpp`**: Shared string helpers used across modules — `trim_whitespace`, `ascii_lower` (search/filter keys), and the `is_mtp_mount_path` predicate for GVFS MTP/PTP mounts.
- **`AtomicFile.hpp`**: Write-then-rename persistence with per-writer-unique temp names (`name.tmp.<pid>.<seq>`) so concurrent writers never clobber each other.
- **`Settings.hpp/.cpp`**: INI persistence (`settings.ini`) for indexed folders, theme, sort mode, language, thumbnail size, comic zoom/direction/manga RTL/margin/dimmer, reverse scroll/zoom, import naming, and window dimensions. Slider/zoom writes are debounced via `App::mark_settings_dirty()`. Files carry a `version = N` schema stamp (`Settings::kCurrentVersion`) with a `Settings::apply_migrations()` seam; pre-version files load leniently (known keys only, values clamped at parse time).
- **`Favorites.hpp/.cpp`**: Line-delimited list of favorited photo paths with O(1) empty short-circuit and parent-directory canonicalization cache (keeps large gallery reloads fast).
- **`ReadingProgress.hpp/.cpp`**: Persists last-read page index per comic book/folder path (`reading_progress.ini`).
- **`I18n.hpp/.cpp`**: Loads `assets/lang/*.lang` (`key = value` with `{0}`/`{1}` placeholder substitution via `tr()` / `tr_fmt()`), with built-in English fallback and first-launch OS language auto-detection.
- **`NaturalSort.hpp/.cpp`**: Case-insensitive natural string comparator (`2.jpg` before `10.jpg`).
- **`ThreadPool.hpp/.cpp`**: Priority worker pool supporting high-priority visible requests and cancellable background work.
- **`AsyncJob.hpp`**: Common lifecycle (cancel flag, completion flag, payload mutex) behind every pool-job struct in `App` and `LightboxView`; job-specific state stays in the derived struct.
- **`PeriodicGate.hpp`**: Frame-time timing gate covering the app's timer idioms — countdown (`arm`/`tick_down`, toasts, debounced settings save) and count-up (`advance`/`reached`, `tick_up`, device polling, chrome auto-hide).
- **`DateTime.hpp`**: One home for epoch→local-time conversion (`epoch_to_local_tm`): the non-positive-epoch guard plus the Windows `localtime_s` / POSIX `localtime_r` dispatch that used to be hand-rolled at every date site.

### `src/index/` — Library Scanning, Archives & Camera Import
- **`LibraryIndex.hpp/.cpp`**:
  - `scan_directory` / `scan_roots` (**Card mode**): Loose images + 2×2 preview cards for folders and `.cbz` archives.
  - `scan_directory_expanded` / `scan_roots_expanded` (**Expanded / Split mode**): Unfolds subfolders inline under collapsible section headers (including direct images, `.cbz` archives, and nested media subfolders).
  - `inspect_subdirectory`: Discovers nested media up to 4 levels deep (budgeted at 32 dirs/folder, skipping common non-media code/build directories like `node_modules` and `CMakeFiles`), picks diverse covers across chapters/volumes, and caches results in `SubdirInspectCache` keyed by `(path, mtime)`.
  - `ExifDateCache`: Persistent cache (`exif_dates.cache`) keyed by `(path, mtime, size)` so Date-sorted libraries avoid re-reading JPEG headers. Writes are debounced (≥ 5 s between flushes, forced on shutdown) so repeated scans never rewrite the whole cache.
  - `ScanCacheKey.hpp` (header-only): Owns the scan-cache key grammar — `C|/E|/F|` mode prefix + `D|/N|` + `R|/A|` sort flags + either `S:path@depth` or per-root `R:path@depth|` entries; favorites bypass the cache (empty key, `cacheable() == false`). Unit-tested by `test_scan_cache_key`.
  - Uses `directory_entry::last_write_time()` (`entry_mtime_seconds`) to minimize redundant `stat` / `_wstat64` syscalls on Windows/Wine.
- **`ZipArchive.hpp/.cpp`**: RAII wrapper over vendored `third_party/miniz/` with cached naturally-sorted image entry lists per `(archive_path, mtime, size)` and safe on-demand entry extraction into memory.
- **`DirectoryMonitor.hpp/.cpp`**: Background polling thread that flags `monitor_dirty_` when monitored roots change. The poll interval backs off exponentially (2.5 s up to a 30 s cap) while the library is quiet and resets immediately on any detected change.
- **`Importer.hpp/.cpp`**: Resolves DCIM/Camera roots on SD cards and Android MTP mounts, streams discovered batches live into the UI, flags already-imported files by `(filename, size)`, and copies selected items into flat or date-organized destination folders without overwriting existing files.

### `src/media/` — Image Decoding, Thumbnails & Photo Editing
- **`ThumbCache.hpp/.cpp`**:
  - Two-tier cache: bounded GPU texture LRU (`SDL_Texture*`, uploaded exclusively on the main SDL thread via `pump_uploads()` with a per-frame time budget) + persistent disk JPEG cache (`cache/thumbs/*.jpg`), pruned by size and file count (`prune_disk_cache()`).
  - `request_cached_only()` serves already-cached disk thumbnails during fast scrollbar scrubbing without queueing expensive full decodes until scrolling settles (300 ms).
- **`ImageOps.hpp/.cpp`**: Decodes images from disk, `.cbz` memory buffers, or Windows WPD streams (converting to RGBA32 and applying EXIF orientation), performs 90° rotations, horizontal flip, normalized crop, aspect-preserving downscaling (e.g. 1920 px email copy), and PNG/JPEG saving.
- **`PhotoEngine.hpp/.cpp`**: Non-destructive pixel pipeline (exposure, brightness, contrast, shadows/highlights, saturation, warmth, 6 color presets, unsharp-mask sharpen, vignette, and auto-cropped horizon straighten), plus auto-enhance histogram analysis and undo/redo history.
- **`Exif.hpp/.cpp`**: Zero-dependency JPEG APP1/EXIF parser reading only the first 16 KB of a file to extract `DateTimeOriginal`, orientation, camera make/model, focal length, aperture, shutter speed, and ISO.

### `src/ui/` — Custom UI Chrome & Rendering
- **`Theme.hpp/.cpp`**: `DarkOcean` and `LightSeaMist` palettes. Semantic state colors (the danger family, `remove_hover`, `selection_fill`) are defined once per palette here and read directly by render code — no per-frame dark/light re-derivation in views. Plus rounded-rect, circle, and aspect-fit/cover drawing primitives (`ui_draw`).
- **`FontManager.hpp/.cpp`**: `SDL_ttf` glyph/string texture cache with UTF-8 codepoint-safe binary-search ellipsization (`draw_text_ellipsized`) and RGBA32 surface normalization (ensures clean rendering under Wine/Direct3D). Per-draw alpha is applied via `SDL_SetTextureAlphaMod`, so fading text (toasts) never re-renders glyphs per alpha step.
- **`FrameStatsHud.hpp/.cpp`**: Collapsible `--frame-stats` on-screen HUD — per-frame accumulators, a 0.25 s display snapshot, a 1 s stderr dump, and hover/minimize interaction. Zero cost when disabled.
- **`VectorIcons.hpp/.cpp`**: Procedural vector icon renderer (brand whale fluke, swimming whale loader, navigation/editing icons, and frameless window Min/Max/Restore/Close glyphs). The supersampled fluke coverage is cached per canvas size (`fluke_coverage_mask`) — color-independent, so the per-frame logo and empty-screen draws only scale a precomputed mask.
- **`Widget`, `Button`, `Slider`, `ScrollBar`**: Lightweight retained-bounds widgets; `ScrollBar` supports both vertical and horizontal orientations.
- **`MenuModel.hpp/.cpp`**: The shared floating context menu — one `MenuItemRow` model, `ui::layout_menu` (flip + clamp + row rects), `ui::menu_hit_index` and `ui::draw_menu`; GalleryView and LightboxView both consume it instead of carrying their own row structs and render blocks. TopBar's hamburger and reader submenus share the same row model and hit resolver (their renderer keeps TopBar-owned metrics and toggle pills). GalleryView and LightboxView also answer arrow-key navigation through `handle_context_menu_key` (Down/Up walk the hover skipping separators, Return activates, Escape closes).
- **`CursorPolicy.hpp` / `PointerState.hpp`**: `ui::cursor_for` resolves the hand cursor by priority (first hit wins, called from App); `PointerState` owns the hover/drag/capture transitions of the pointer-driven widgets (Button, ScrollBar, Slider) — position mapping stays widget-owned, and `Widget::wants_hand_cursor()` is pure virtual so each widget states its own policy.
- **`AutoScrollState.hpp`**: Shared drag-to-scroll state (press origin + live pointer position) used by `GalleryView` and `StripReaderView`.
- **`MouseState.hpp`**: `mouse_state()` unpacks `SDL_GetMouseState` once (x, y, button mask) — shared by the app loop and every view that zooms or reveal-tests under the cursor.
- **`TopBarState.hpp`**: One value object describing everything TopBar renders; `TopBar::apply(const TopBarState&)` pushes it in a single call instead of chaining ~30 setters per sync.
- **`TopBar.hpp/.cpp`**: Single persistent chrome bar adapting to 6 modes (`GalleryRoot`, `GallerySubdir`, `GallerySelect`, `Import`, `Lightbox`, `StripReader`), plus floating popovers (root switcher, `≡` hamburger menu, `< Language` and `< Comic & Scroll` flyout sub-menus, `More v` PhotoEngine popover, Import options popover) and `is_draggable_point()` for frameless window dragging. Implementation is split by responsibility: `TopBar.cpp` (state, setters, menu rows), `TopBarLayout.cpp` (layout & popover geometry), `TopBarEvents.cpp` (input routing), `TopBarRender.cpp` (drawing), with `TopBarInternal.hpp` holding the shared menu identifiers. State pushes go through the one `TopBar::apply(const TopBarState&)` call; the former `sync_lightbox_topbar` partial push was folded into `sync_topbar`.

### `src/views/` — Main Workspace Views
- **`View.hpp`**: The uniform app↔view seam — `handle_event(e, viewport)`, `wants_hand_cursor()` and `is_animating()` are identical across all three views, so App routes through one `active_view()` query instead of a three-way state switch (update/render stay view-owned: their signatures legitimately differ). Each view also groups its upward hooks into one callback struct (`GalleryViewCallbacks`, `LightboxViewCallbacks`, `StripReaderCallbacks`) wired once via `set_callbacks`, mirroring `TopBarCallbacks`.
- **`GalleryView.hpp/.cpp`**: Virtualized grid layout with collapsible section headers, 2×2 folder/archive collage cards, fast-scroll settle detection (immediate settle on `PageUp`/`PageDown`/`Home`/`End`), floating scrollbar timeline date pill, batch selection mode, and anchored `Ctrl+Wheel` tile resizing. Like `TopBar`, the implementation is split by responsibility across four files sharing the one public header: `GalleryView.cpp` (state, selection model, scroll physics), `GalleryViewLayout.cpp` (grid geometry + hit tests), `GalleryViewEvents.cpp` (event-domain dispatch) and `GalleryViewRender.cpp` (drawing).
- **`LightboxView.hpp/.cpp`**: Async high-res photo loader with smooth cursor-anchored zoom/pan, EXIF overlay, wall-clock slideshow with crossfade, live PhotoEngine preview + before/after compare, interactive crop handles with aspect ratios, and non-destructive save copy / email copy. Like `TopBar` and `GalleryView`, the implementation is split by responsibility across three files sharing the one public header: `LightboxView.cpp` (state, async load, edit session, geometry), `LightboxViewEvents.cpp` (event-domain dispatch, including the keyboard context-menu handler) and `LightboxViewRender.cpp` — `render` is a dispatcher over four draw helpers in draw order (image pass incl. crop overlay, edge prev/next buttons, info popover, context menu).
- **`StripReaderView.hpp/.cpp`**: Continuous strip/comic reader supporting `Vertical`, `Horizontal` (LTR), and `HorizontalRTL` (Manga) flow, configurable page margin, windowed async page decoding with incremental window bookkeeping (queue/live-texture counters and an O(log n) eviction set — no per-frame full-library sweeps on long `.cbz` files), viewport-anchored zoom & direction switching, `Light-`/`Light+` dimmer overlay, and reverse scroll/zoom options.

### `src/platform/` — OS Integration
- **`Platform.hpp`**: Umbrella over four cohesive slices — `PlatformTypes.hpp` (`DeviceKind`/`MediaDevice`/`WpdObjectInfo`), `PlatformSystem.hpp` (picture/config/cache dirs, font discovery, mtime, system language, frameless window setup, Ctrl query), `PlatformShell.hpp` (folder picker, OS Trash, reveal in file manager, clipboard image copy, print, desktop wallpaper, default-app registration, update-check helpers) and `PlatformDevices.hpp` (camera/SD detection, WPD helpers, video thumbnails, device logging). Multi-domain consumers keep the single umbrella include; single-domain consumers include the precise slice.
- **`PlatformLinux.cpp`**: XDG user dirs/Trash, `xdg-open`, `wl-copy`/`xclip`, GVFS MTP/PTP mounts, `gsettings`/`plasma-apply-wallpaperimage`, `.desktop` registration, and a desktop-aware folder picker:
  - On **Xfce** (detected via `XDG_CURRENT_DESKTOP`/`DESKTOP_SESSION` or running `xfwm4`): opens the native GTK 3 `GtkFileChooserDialog` centered with a standard `xfwm4` titlebar (`python3-gi` with a direct `ctypes` `libgtk-3.so.0` fallback).
  - On other desktops: uses vendored `portable-file-dialogs.h` (`zenity`/`kdialog`/`matedialog`/`qarma`), falling back to `yad` → GTK 3 → `tkinter`.
- **`PlatformLinuxDevices.cpp`**: The camera/SD device subsystem — `lsblk` probing, GIO camera-volume queries, sysfs USB PTP detection, GVFS automount pruning and `detect_camera_devices()`. Helpers shared with `PlatformLinux.cpp` (pipe-runner, shell quoting, DCIM detection, debug atomics) live in `src/platform/PlatformLinuxInternal.hpp` as inline anonymous-namespace definitions.
- **`PlatformWindows.cpp` & `WpdWindows.cpp`**: Win32 `IFileOpenDialog`, Recycle Bin (`SHFileOperationW`), `CF_DIB` clipboard, `ShellExecuteW`, HKCU Open With / Default Apps registration (no UAC/admin needed), `SystemParametersInfoW` wallpaper, and native **Windows Portable Devices (WPD)** COM interfaces for MTP/PTP cameras (with a registry pre-check on `CLSID_PortableDeviceManager` so Wine/stripped Windows without WPD never log COM errors).

---

## 3. Threading & Safety Invariants

1. **SDL2 Renderer Thread Affinity**: All `SDL_Texture` creation, rendering, and destruction happen **strictly on the main thread**. Worker threads decode into CPU `SDL_Surface` (`SurfacePtr`) or byte buffers and hand them over via mutex-protected queues (`ThumbCache::pump_uploads`, `StripReaderView::pump_decoded_pages`, `LightboxView::update`).
2. **Non-Blocking Detached Async Jobs**: Folder scans (`GalleryScanJob`), device polling (`DevicePollJob`), background pre-thumbnail discovery (`PrethumbJob`), camera scans (`ScanJob`), and file-copy imports (`ImportJob`) all use `std::shared_ptr<Job>` with `std::atomic<bool> cancel` flags so switching views or closing the app never stalls the UI waiting on `.join()`.
3. **Warning-Free Cross-Platform Builds**: Both Linux (`-Wall -Wextra -Wpedantic`) and Windows MinGW-w64 / MSVC (`/W4`) builds are kept at **0 compiler and linker warnings** — and CI now fails on any warning (`-DCMAKE_CXX_FLAGS=-Werror` on both GCC jobs). Third-party headers (`third_party/miniz`, `third_party/pfd`) are isolated as system includes or compiled with suppressed warnings.
4. **Value-Copy on Chapter/Navigation Transitions**: Callbacks that replace owned collections (such as `App::open_archive_as_strip` clearing `strip_chapters_`) take or copy paths by value to prevent reference invalidation.
5. **One Pool-Sizing Policy, Two Scheduling Domains**: every pool takes its worker count from `ThreadPool::recommended_workers()` (half the logical cores, clamped to [2, 6]) — `App`'s background pool and `ThumbCache`'s decode pool alike. The two pools share no backpressure: a heavy import can starve thumbnail decoding and vice versa; the frame-loop upload pump (`ThumbCache::pump_uploads`, time-budgeted) is the only cross-domain coupling.

---

## 4. Tests & Packaging

- **`tests/`**: Self-contained unit test suite (28 test groups) — driver `test_main.cpp`, group files `test_index.cpp` / `test_media.cpp` / `test_views.cpp`, shared plumbing `test_support.hpp` (CHECK macro, helpers), and `test_fixtures.cpp` generating synthetic JPEGs (with EXIF), WebP folders, and `.cbz` archives in the OS temp directory so `ctest` passes on any clean checkout (Linux native and Windows PE64 under `wine64`); CI additionally runs the same suite under ASan/UBSan (Debug build, halt-on-error).
- **`tools/render_checksum.cpp`**: Pixel-checksum harness for render refactors — 19 deterministic scenes across gallery (5, incl. a right-click context menu), TopBar (8) and Lightbox (6), selectable with `--view`. Run from the repo root under `SDL_VIDEODRIVER=dummy` and diff the printed hashes before/after a render carve (restore the old source, rebuild, compare). Hashes are machine- and font-dependent, so they are comparisons, not goldens; the rebuild reproduces the J3/J4/H1-era baselines exactly.
- **`packaging/`**:
  - `fetch-win64-deps.sh`: Downloads, SHA-256 verifies, strips, and prepares the official `libsdl-org` MinGW-w64 libraries and DLLs into `third_party/win64-deps/prefix/`.
  - `package-linux.sh`: Stages portable Linux `.tar.gz` and `.zip` archives.
  - `package-windows.sh` & `package-windows-installer.sh`: Stages `KujiraImage-win64.zip` and builds the per-user `KujiraImage-setup.exe` installer via vendored `gsetup`.
