# SIMPLIFY_NOTES_5.md — architectural & design analysis (round 5)

Evidence base: ~29k LOC (`src/` 25.7k + tests), measured fresh for this pass; every claim below is
anchored to a `file:line`. This round operates above line level: module boundaries, state ownership,
threading, persistence and build engineering, rather than function shape.

---

## 1. System shape

Single process, single window, **one UI thread** doing all measurement, hit-testing, drawing and state
mutation; two worker pools behind it; retained-bounds widgets (`Button`, `Slider`, `ScrollBar`) over an
immediate-mode `SDL_Renderer`. Seven directories: `core` (2.2k), `index` (2.2k), `media` (1.9k),
`platform` (3.6k), `ui` (5.7k), `views` (5.7k), `app` (4.4k). This is the right machinery level for six
chrome modes and three full-screen views — a widget tree or layout engine would be over-engineering, and
none exists.

## 2. Layering: a disciplined spine with three leaks

The dependency direction is almost acyclic and mostly enforced: `views→app` = 0 includes,
`index→ui/views/app` = 0, `media→ui/views/app` = 0. Three violations:

- **`core→platform` ×3** (`Settings.cpp:4`, `Favorites.cpp:4`, `ReadingProgress.cpp:3` — all for
  `platform::config_dir()`). Defensible — platform is really a sub-foundation — but the doc tree should
  not call `core` the bottom layer. Either name `platform` as peer-foundation or invert with an injected
  path provider.
- **`ui→index/media` ×9** — the worst one. All four TopBar files include `index/Importer.hpp` and
  `media/PhotoEngine.hpp` (`TopBar.cpp:6-7`, `TopBarRender.cpp:6-7`, `TopBarEvents.cpp:6-7`,
  `TopBarLayout.cpp:6-7`), plus `VectorIcons.hpp:4 → media/ImageOps.hpp`. Investigation for this round:
  `ImportNaming` and `EditParams` both live in `core/Types.hpp` (`:91`, `:151`), so the eight
  TopBar includes are **vestigial** — the chrome only consumes core vocabulary. The genuine residue is
  `SurfacePtr`/`SurfaceDeleter`, defined in `media/ImageOps.hpp` and legitimately used by
  `VectorIcons::create_whale_window_icon`; a generic SDL surface alias does not belong to the media
  layer.
- **`platform` is the largest directory** (3.6k LOC; Linux alone is 1,080 + 892 device lines) behind a
  133-line / ~42-entry interface (`Platform.hpp`). Interface-segregation pressure: file system, device
  enumeration, trash, shell/email, fullscreen are one abstraction. Splitting into
  `PlatformFileSystem` / `PlatformDevices` / `PlatformShell` would let tests stub halves — worth doing
  when the next platform feature lands, not before.

**Verdict:** the spine is real; the TopBar leak is the one worth paying down now.

## 3. App: composition root, not a god object — but the flow layer is becoming one

`App.hpp` is 425 lines with **6 public methods** and ~91 private members; it owns everything by value
(`App.hpp:258-260`, `:306-314`) and views talk upward *only* through `std::function` callbacks
(`set_on_activate`, `set_on_changed`, …) with zero back-pointers. That is textbook composition-root
design and it tests well (an un-`init()`ed `App` is null-safe through `shutdown()`).

The problem is where the code went next. The responsibility split (`App.cpp` loop, `AppEvents.cpp`
input, `AppImportFlow.cpp`, `AppCallbacks.cpp`, `AppGalleryFlow.cpp`) is clean — except
**`AppGalleryFlow.cpp` is now the largest file in the app (1,283 lines)** and holds `nav_stack_`, scan
orchestration, cache-key assembly and view switching (`AppGalleryFlow.cpp:505-545`). Every navigation
feature will land there. Two concrete extractions:

1. A **NavigationState/Controller** (nav stack, active root, current subdir, root derivations) — the
   state that `sync_topbar` and the scan requests both read.
2. **Scan-cache key assembly** (`:526-545`: `"D|/N|/R|/A|S:path@depth"` string concatenation) is pure
   value math living in the wrong file — the grammar belongs next to `ScanCache`.

Also: every event handler threads `(const SDL_Event&, Rect& content_vp, bool& needs_redraw)` out-params
(`AppEvents.cpp:127→178→265→326→355`). It works, but ten handlers agreeing on two mutable out-params is
an effect channel in disguise; a small `EventEffect` struct would age better.

## 4. Threading model — the strongest part of the design

- One drain point: `collect_async_results(raw_dt, needs_redraw)` (`App.cpp:989`), called once per frame
  (`App.cpp:611`). Every pool result crosses to the UI thread there — a real architectural invariant, not
  a convention.
- GPU uploads are pumped inside the loop with a time budget (`thumbs_->pump_uploads(renderer_,
  budget_ms)`, `App.cpp:628`), and the event wait is a named idle-pacing ladder (`App.cpp:30`, `:518`)
  rather than a busy spin.
- Destruction order is *documented in the type*: `ThumbCache.hpp:112-113` — "Declared LAST so workers
  always join before mutex_/in_flight_/ready_uploads destroy!" That comment is worth more than most tests.
- Concurrency-site density per directory: app 72, index 32, media 24, views 22, core 15, **ui 0** — the
  UI layer is provably thread-free.
- Jobs carry **surfaces, not renderers** (the `AsyncJob` payload pattern), which is what keeps
  "workers never touch SDL" true.

Critique: **two pools with inconsistent sizing policy** — `bg_pool_{3}` is hardcoded (`App.hpp:422`)
while `ThreadPool(0)` already derives `clamp(hardware_concurrency/2, 2, 6)` (`ThreadPool.cpp:9-10`) and
`ThumbCache` defaults to it (`ThumbCache.hpp:36`). Two scheduling domains with no shared backpressure:
a 4K import can starve thumbnail decoding or vice versa, and nothing in the design says who wins. One
hardware-derived policy shared by both (and one paragraph in `ARCHITECTURE.md` §3 about backpressure)
would close the gap cheaply.

## 5. Data pipeline & persistence

Pipeline: `ScanRequest` → `ScanCache` (byte-budgeted LRU) → `GalleryItem` vectors → views; two-tier
`ThumbCache` (GPU LRU + disk JPEG, FNV1a, startup prune); favorites/progress/settings all
AtomicFile-backed (all three users of `AtomicFile` ✓).

Critique:

- **First scan of a large library is synchronous on the UI thread.** The cache makes *revisits* instant;
  the first open is the biggest remaining perceived-performance cliff. (Not a bug — a design ceiling
  worth naming.)
- **The scan-cache key grammar is implicit.** `"E|"/"F|"/"C|"` from `LibraryIndex::scan_cache_prefix`
  (`LibraryIndex.cpp:1086`) plus `"D|"/"N|"/"R|"/"A|"/"S:path@depth"/"R:path@depth|"` assembled by string
  concatenation in `AppGalleryFlow.cpp:526-545` and consumed by `ScanCache`. A `ScanCacheKey` struct that
  owns `to_string()` and has a unit test would move the grammar into the component that depends on it.
- **Favorites are re-stamped onto every cache hit** (`gi.favorite = favorites_.is_favorite(...)` loop,
  `:544`) — O(n) per navigation, fine today, O(n) per favorite-toggle later.
- **Settings has no version key** (zero hits in `Settings.cpp`). The INI has ~25 fields
  (`Settings.hpp:16-41`) and *no schema-evolution mechanism at all*. The cheapest insurance is
  `version = N` plus a migrate hook, independent of format choice.

## 6. State ownership — three representations of "where the user is"

App's `view_state_`, TopBar's `mode_` + the 50-field `TopBarState` pushed via `apply()`, and each view's
own mode (`select_mode_`, `crop_mode_`, slideshow). The H2 push pattern made the TopBar side
single-source and deleted `sync_lightbox_topbar`, so drift risk is now low — but the *conceptual*
duplication remains, and the mapping still lives in `sync_topbar`.

The 50-field `TopBarState` is a wide value object: every chrome feature now touches three places (struct
field, `apply()`, `sync_topbar`). As a "formal parameters struct" it is defensible; per-popover
sub-structs (the parked B3 idea) are the way to shrink the blast radius if chrome keeps growing.
Verdict: acceptable now, watch it.

## 7. View architecture

Uniform `render(r, viewport, theme, fonts, …)` shape across the three views
(`GalleryView.hpp`/`StripReaderView.hpp`/`LightboxView.hpp`, vs TopBar's viewport-less
`TopBar.hpp:214`), one-class-one-header, `.cpp` split by responsibility, internal headers
(`TopBarInternal.hpp`, `PlatformLinuxInternal.hpp`) for shared internals. The dispatcher pattern
(J1–J4, H1) is now applied uniformly to every monolith, and the render splits were guarded by pixel
checksums.

Critique:

- **Cursor/hover ownership is resolved by convention, not by a function.** Each view keeps hover flags
  and a `wants_hand_cursor()`; App picks a priority implicitly. A single `ui::cursor_for(view_state_,
  hover_hits)` would make the rule inspectable.
- **`LightboxView.cpp` is still the largest file (1,592)** — the H1 split improved readability, but the
  file still mixes load orchestration, EXIF, slideshow, crop and zoom/pan. `LightboxLoader` /
  `LightboxSlideshow` are the next carve candidates *if it grows* (the H1 verdict stands: only if it
  grows).
- **Hit-testing and drag logic are per-view** — `AutoScrollState.hpp` was the right extraction; expect
  one more shared type when the next dual-use interaction appears.

## 8. i18n, theming, fonts

`I18n` is the **only singleton** in the codebase (`I18n.hpp:20`) with free-function `tr()`/`tr_fmt()`
wrappers; `.lang` files, built-in English fallback, OS-language detection. Themes are compile-time
palettes injected per render call; fonts go through `FontManager` with alpha-mod fading (no per-alpha
glyph re-render). Dependency injection of theme/fonts into every render call is clean — no globals except
I18n.

Gaps, named: no pluralization; date/number formatting is hand-rolled (`format_date_human`,
`format_short_ymd` — now centralized by N2, which helped); themes are code, not assets. All fine for
scope; the ceiling is "one language family, two themes, no locale-aware formatting" — the likely next
ask from non-English users.

## 9. Error strategy — the most consistent cross-cutting decision

**0 `throw` sites, 120 `std::error_code` sites**, SDL errors surfaced as toasts, `AsyncJob` carries its
own error state. One error universe per layer, bridged exactly once (at the toast). This is the kind of
consistency that usually costs a round of cleanup later; here it's already true.

## 10. Build, CI, tests

- Build: one static `kujira_core` + two executables; vendored miniz as its own target; the
  `kujira_sdl2`/`_image`/`_ttf` **INTERFACE-target trick** (vendored vs `find_package`,
  `CMakeLists.txt:23-79`) keeps both build modes one-line-different.
- CI: `linux`, `linux-sanitizers` (Debug), `windows` MinGW (`ci.yml:13/30/59`). Gaps: **no macOS job**,
  no clang, and warnings are discipline-not-gate — the tree is warning-free under
  `-Wall -Wextra -Wpedantic` (`CMakeLists.txt:203`) but CI does not fail on a warning. Locking that in
  with `-Werror` on the GCC jobs is cheap insurance.
- Tests: 22 groups, one process, synthetic library in `temp_directory_path()`, dummy video driver,
  math-bearing helpers unit-tested (`NaturalSort`, `FramePacer`, `PeriodicGate`, `DateTime` guard). The
  **keyboard-dispatch group** is the first event-loop-level guardrail. Remaining gap: the
  **pixel-checksum harnesses live in /tmp** — they are throwaway. Promoting them into the repo (a
  `render_checksum` tool target, no golden hashes — per-platform font rendering makes goldens brittle)
  would make every future render refactor guardable instead of memory-guarded.

## 11. What is genuinely strong (earned praise)

1. The threading discipline: one drain point, budgeted uploads, documented join-before-mutex destruction,
   ui = 0 concurrency sites.
2. One-way data flow: callbacks up (`set_on_*`), state down (`apply(TopBarState)`, view setters), zero
   back-pointers.
3. Error strategy uniformity (0 throws / 120 error_code).
4. AtomicFile for every persistence file.
5. The now-uniform dispatcher pattern with pixel-checksum guardrails.
6. Test breadth that includes pure math and, since `5d61523`, event dispatch.

---

## Priority shortlist (design level, by leverage)

| # | Change | Why it's first |
|---|---|---|
| 1 | **Kill the `ui→index/media` leak**: drop the vestigial TopBar includes; move `SurfacePtr` to core | Largest layering violation; mostly deletion work |
| 2 | **`ScanCacheKey` struct owning the key grammar + unit test** | Pure value work; moves the `"E\|F\|C\|"`+`"D\|N\|R\|A\|S:\|R:"` grammar into the component that owns it; unblocks #4 |
| 3 | **Settings `version = N` + migrate hook** | Cheapest insurance before the INI grows more keys; supersedes the H4 format debate |
| 4 | **Extract NavigationState from `AppGalleryFlow.cpp`** | The app's only growing god-file (1,283 lines); do it before it passes 1.5k |
| 5 | **Promote the pixel-checksum harness into the repo** (`render_checksum` tool) | Render refactors become repo-guarded; the harnesses already exist and pass |
| 6 | **One hardware-derived pool-sizing policy** (`ThreadPool::recommended_workers()`, App `bg_pool_{}`) + documented backpressure | Removes the two-pool inconsistency (§4) |
| 7 | **CI gates**: `-Werror` on the GCC jobs; macOS + Platform ISP split when they matter | Locks in the 0-warning state |
| 8 | **`ui::cursor_for(...)`** cursor ownership | Small, optional — parked |

Parked (unchanged verdicts): H4 INI rewrite (superseded by #3's versioning), B3 TopBar per-popover
sub-structs, `LightboxView::render` growth carves, `Platform.hpp` ISP split, macOS/clang CI jobs,
`EventEffect` out-param struct, `ui::cursor_for`.

---

## Execution

| # | Item | Commit | Notes |
|---|---|---|---|
| 3 | Settings `version = N` + migrate hook | `43cd968` | `kCurrentVersion = 1`; `save()` stamps the file, `load()` parses it and calls `Settings::apply_migrations()`; pre-version files load leniently. Test: version line present + legacy-file load. First run caught an unflushed `ofstream` being reopened by `load()` — closed before reading. |
| 6 | One pool-sizing policy | `434088c` | `ThreadPool::recommended_workers()` (hardware-derived, clamp [2, 6]) is now the ctor default and `App`'s `bg_pool_{3}` hardcode is gone; CHECKs in `test_thumb_cache_and_lru`; `ARCHITECTURE.md` §3 invariant 5 documents the two-domain backpressure story. |
| 1 | Kill the `ui→index/media` leak | `5c66db7` | All eight TopBar includes dropped (vestigial — `ImportNaming`/`EditParams` were already core vocabulary); `SurfaceDeleter`/`SurfacePtr` moved to `core/Types.hpp`; `preset_name()` moved there as an inline; `VectorIcons.hpp` drops `media/ImageOps.hpp`. `ui→index/media\|views\|app` = 0. TopBar pixel checksums identical across 8 scenes (stash/rebuild guard). |
| 2 | `ScanCacheKey` owns the key grammar | `0636b9b` | `src/index/ScanCacheKey.hpp` — `from(ScanRequest)` + `cacheable()`; AppGalleryFlow's string concatenation replaced by one call; new group `test_scan_cache_key` → **23 groups**. |
| 4 | `NavigationState` extraction | `a0d1671` | `src/app/NavigationState.hpp/.cpp` owns `nav_stack_`/`current_subdir_`/`active_root_index_` + the six root derivations (Settings and temp roots passed in; temp roots stay App-owned); `NavFrame`/`TempRoot`/`kRoot*` relocated to the header; App keeps one-line delegates; ~60 member sites renamed. AppGalleryFlow 1,283 → 1,218. |
| 5 | `render_checksum` tool | `c0755d4` | `tools/render_checksum.cpp` merges the J3/J4/H1 harnesses (18 scenes, `--view` selector) as a CMake target built by CI; the rebuild reproduces all three historical baselines exactly (gallery == J4 hashes, topbar scene7 == J3 hamburger value, lightbox == pre-H1). |
| 7 | CI `-Werror` gate | `a8bc661` | `-DCMAKE_CXX_FLAGS=-Werror` on `linux` + `linux-sanitizers`; proven locally with a throwaway Release configure (0 warnings, 23/23). Windows `/W4` left ungated for now. |

Every shortlist item except the parked ones (#8 `ui::cursor_for`, Platform ISP split, macOS/clang CI
jobs, `EventEffect` out-param struct, B3 TopBar sub-structs) is now landed. The `v0.4.0` release commit
(version bump + changelog per `RELEASING.md`) remains the only pending work.