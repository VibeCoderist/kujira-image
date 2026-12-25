# Kujira Image — Code Review Fix Plan

Companion to the code review of v0.3.9. Every work item below maps to a numbered
finding in the review; sizes are **S** (≤ ~1 h), **M** (half day), **L** (day+).

**Baseline (verified):** fresh CMake configure + build with `-Wall -Wextra -Wpedantic`
→ 0 warnings; `ctest` → 1/1 pass (21 groups, ~456 checks). Keep both green after every
phase; add/extend tests wherever a behavior changes.

**Status (execution):** Phases 0–4 complete, build and tests green after every step.
Done: 0.1–0.2, 1.1–1.9, 2.1–2.5, 3.1–3.5, 4.1–4.5 (including the optional 4.3
TopBar split: state / layout / events / render files + shared TopBarInternal.hpp).
Phase 5 complete on Linux: gcc `-Wall -Wextra -Wpedantic` + ctest, smoke runs, docs sync,
and a CI job running the suite under ASan/UBSan. The Windows MinGW `/W4` build check
remains as the only documented follow-up (no MinGW toolchain here).

**Guiding principles**

- Behavior-preserving refactors first; feature-level changes get their own commits.
- Every correctness fix ships with a regression test (the suite is fixture-driven, so
  most fixes are testable without a display — `SDL_VIDEODRIVER=dummy` in CI).
- No new dependencies; stay within C++20 + SDL2 + vendored third-party.
- Each phase ends in a buildable, testable, shippable state (no cross-phase locksteps).

---

## Phase 0 — Repo hygiene (before anything else)

| # | Task | Detail | Size |
|---|------|--------|------|
| 0.1 | Fix file-mode noise | Working tree reports ~193 "modified" files because everything is mode `775`. Either `git config core.fileMode false` locally or normalize modes (`git ls-files -z | xargs -0 chmod 644`, keep `755` for `*.sh`, `packaging/*`). Commit once, clean tree. | S |
| 0.2 | Sync stale docs | `ARCHITECTURE.md` §4 says "12 test groups"; there are 21. Update the number and the group list while touching the file. | S |

**Done when:** `git status` is clean on a fresh clone and docs match reality.

---

## Phase 1 — Correctness quick wins (small, low-risk diffs)

| # | Task | Where | Fix | Size |
|---|------|-------|-----|------|
| 1.1 | Fix idle-wait return check | `src/app/App.cpp:2566` | `SDL_WaitEventTimeout(...) != 0` → `== 1` so an error (`-1`) never processes a stale/zero event. | S |
| 1.2 | Remove duplicate statement | `src/app/App.cpp:1890-1891` | `exit_gallery_select_mode()` sets `gallery_select_mode_ = false` twice; delete the second line. | S |
| 1.3 | Archive undercount in folder cards | `src/index/LibraryIndex.cpp:384` | In `inspect_subdirectory`, when `probed_zips >= 8` and previews are *not* full, archives fall into neither branch and are never counted. Add the missing `else { ++total_count; }`. Regression test: folder with 12 archives + few images → `item_count` includes all. | S |
| 1.4 | Move-with-delete-failure accounting | `src/app/App.cpp` `copy_or_move_paths()` | If fallback `copy_file` succeeds but `remove(src)` fails, the item currently counts as *failed* while a copy exists. Count it as moved (or add `partial_count` + toast wording) so no silent duplicate + wrong toast. Test via `run_import`-style fixtures if feasible; otherwise a small unit test on the helper. | S |
| 1.5 | AtomicFile hardening | `src/core/AtomicFile.hpp` | (a) Unique temp name (append PID/counter, e.g. `name.<pid>.tmp`) so two writers/instances don't clobber each other. (b) Optionally `fsync` the fd before rename — decide and document; if skipped, soften the "crash-safe" comment to "process-crash safe". | S |
| 1.6 | ReadingProgress eviction | `src/core/ReadingProgress.cpp:62` | `pages_.erase(pages_.begin())` evicts an arbitrary `unordered_map` bucket. Make it deterministic: keep insertion order (e.g. side `std::deque` of keys or an ordered index) and evict the oldest; or store a last-written timestamp and evict the oldest. Test: insert 501 books, assert the first inserted is gone and a recently written one survives. | M |
| 1.7 | Zero-byte zip entries | `src/index/ZipArchive.cpp:134` | Decision: keep rejecting `m_uncomp_size == 0` (empty pages are useless in a comic reader) but **document it**, and add the ratio guard: reject when `m_uncomp_size / m_comp_size > ~200` at listing time so lying central directories can't drive big decompressions. Keep the existing post-extract `out_size` cap. Test with a crafted zip. | S |
| 1.8 | Gate Windows stderr debug line | `src/app/App.cpp:290` | Unconditional `renderer=… font_ok=…` print on every Windows launch → move behind `--debug-video`/a debug flag (or `#ifdef` + env var). | S |
| 1.9 | Exif marker-walk note | `src/media/Exif.cpp` | Lengthless markers (TEM/RST) can mis-parse exotic JPEGs; APP1 is virtually always first. **Document only** (comment), no code change. | S |

**Done when:** Phase 1 tests added; full suite green; no behavior regressions in the
manual smoke list (Phase 5).

---

## Phase 2 — Memory & scaling caps

| # | Task | Where | Fix | Size |
|---|------|-------|-----|------|
| 2.1 | Bound `gallery_scan_cache_` | `src/app/App.cpp:3245` | Replace "clear-all at 16 entries" with: per-entry estimated byte budget (items × avg payload), global cap (e.g. 256 MB), oldest-first eviction. Estimate size cheaply (`items.size() * sizeof(GalleryItem) + previews`), no deep measurement needed. Test: force > cap entries, assert eviction order and cap honored. | M |
| 2.2 | Animated GIF/WebP pixel budget | `src/views/LightboxView.cpp:299` | 240-frame cap is per-frame-count only; a 1500×1500 GIF → >1 GB. Add a total-pixel budget (e.g. 150 MP across all frames): while accumulating frames, once the budget is exceeded, downscale remaining frames (box to fit) or stop appending. Keep `anim->count` cap. Test: synthetic multi-frame surface load respects budget. | M |
| 2.3 | Debounce `ExifDateCache::flush()` | `src/index/LibraryIndex.cpp` | Full cache rewrite (up to 50k lines) after *every* scan. Flush on: app shutdown, every N seconds of wall time, or every M scans — whichever is cheapest to wire (recommend: time-based, checked in `flush()` itself via `steady_clock`). Ensure a final flush in `App::shutdown()` so nothing is lost. Test: repeated scans don't rewrite per call; shutdown flush persists entries. | M |
| 2.4 | Async EXIF in Lightbox | `src/views/LightboxView.cpp:126/146/162…` | `load_current_exif()` does a synchronous 16–64 KB disk read per navigation on the main thread. Fold EXIF parsing into the existing `LoadJob` worker (it already loads the file) and publish `ExifInfo` through `job->mutex`; UI shows previous/blank info until ready. Guard: archive/WPD members keep current behavior. | M |
| 2.5 | MTP admission-counter race | `src/media/ThumbCache.cpp` `request_texture()` | Check-then-`fetch_add` can admit 2 concurrent MTP reads. Make admission a single CAS loop on `mtp_in_flight_` (or move the check under `mutex_`). Impact is currently nil (ImageOps serializes MTP I/O anyway) — do it for correctness of the counter. | S |

**Done when:** large-library probes (see Phase 5) show bounded cache memory and no
per-scan cache rewrites; suite green.

---

## Phase 3 — Performance

| # | Task | Where | Fix | Size |
|---|------|-------|-----|------|
| 3.1 | DirectoryMonitor backoff | `src/index/DirectoryMonitor.cpp` | Every 2.5 s the worker re-`stat`s every file of every root — a constant I/O floor proportional to library size. **Step 1 (do now):** adaptive interval — after K consecutive unchanged signatures, back off exponentially (2.5 s → 5 → 10 → … → 30 s cap); reset to base on `trigger_now()`/`set_roots()`/change. **Step 2 (stretch, separate PR):** native watchers — `inotify` recursive on Linux, `ReadDirectoryChangesW` per root on Windows, polling only as fallback. | M / L |
| 3.2 | Faster `downscale_box` for big ratios | `src/media/ImageOps.cpp` | Exact box filter is O(source pixels) in `double` — seconds for 24–100 MP first-time thumbnails (worker-side, then disk-cached). Add a fast path when `max(sw,sh)/max_dim > 4`: progressive halving (repeated 2× box or `SDL_ScaleSurface` chain) then exact box for the final step. Verify output against the current implementation within a small tolerance on fixtures; keep exact path as the reference in tests. | M |
| 3.3 | Toast font-cache churn | `src/ui/FontManager.cpp` `draw_text_f` | Cache key includes exact RGBA; toast fade creates a texture per alpha value and repeatedly clears the whole cache. Key by `(size, rgb, text)` only, render at full alpha, and apply `SDL_SetTextureAlphaMod(tex, color.a)` at draw time (draws are sequential on the main thread, so per-texture alpha state is safe). Preserve `measure`/ellipsization behavior. | S |
| 3.4 | Filter search cost | `src/app/App.cpp` `apply_gallery_filter` + `GalleryView` | Per keystroke: full-vector copy + per-item `tolower` allocation. Add a precomputed lowercase-name cache (mirroring `item_month_keys_`) rebuilt in `set_items`/`append_items`; filter against it. Also cache `has_imgs` for `sync_topbar()` (update on `set_items`/favorite changes) instead of an O(n) scan per call. | M |
| 3.5 | StripReader window scan | `src/views/StripReaderView.cpp` `sync_viewport`-driven queue | O(pages) per frame for queueing + `live_textures` counting. Maintain incremental first/last queued indices and a live-texture counter updated on queue/upload/evict instead of full scans. Only worth it for very long books — do last, with a 1000-page fixture test. | M |

**Done when:** idle CPU probe on a large library drops (3.1); first-open of a 50 MP
JPEG thumbnail measurably faster (3.2); no cache clears during toast fades (3.3).

---

## Phase 4 — Structural refactors (behavior-preserving)

| # | Task | Where | Fix | Size |
|---|------|-------|-----|------|
| 4.1 | Shared string helpers | new `src/core/Strings.hpp` | Consolidate duplicated `trim()` (`Settings.cpp`, `I18n.cpp`, `ReadingProgress.cpp`), `lower_str`/ASCII-fold (`Importer.cpp`, `ImageOps.cpp`, `App.cpp` filter), and the MTP-path predicate duplicated in `ImageOps.cpp`, `Importer.cpp`, `ThumbCache.cpp` (+ inline App uses). One header, all call sites switched. | M |
| 4.2 | Split `App::run()` | `src/app/App.cpp` (1,384-line loop) | Extract, without behavior change: (a) frame-stats HUD render + accumulators → `src/ui/FrameStatsHud.{hpp,cpp}`; (b) async-job completion polling (scan/prethumb/update-check/import/monitor blocks) → `App::collect_async_results()`; (c) input routing lambda → `App::process_event()` member function. Keep `run()` as pacing + orchestration only. Lean on tests + Phase 5 smoke list; diff-driven review. | L |
| 4.3 | Split `TopBar.cpp` | `src/ui/TopBar.cpp` (2,566 lines) | Same treatment, lower priority: per-popover handlers (root switcher, hamburger, flyouts, import options) into their own TUs or a `TopBarImpl`. Do only if 4.2 lands cleanly. | L |
| 4.4 | Unify import threading | `src/app/App.cpp` `import_thread_`, `start_async_import` | Import is the one raw `std::thread`; everything else is `shared_ptr` job + atomics. Convert to an `ImportJob` shared_ptr polled in `collect_async_results()` (from 4.2), keeping the `import_running_/cancel/finished/done/total` atomics as-is. Removes the special-case `.join()` on the UI thread. | M |
| 4.5 | Test file split (optional) | `tests/test_main.cpp` (~1,900 lines) | Split per-area files (`test_index.cpp`, `test_media.cpp`, `test_views.cpp`, …) keeping one `kujira_tests` binary and one ctest entry. Pure organization; do only if the suite keeps growing. | M |

**Done when:** `run()` and TopBar are navigable; zero new warnings; suite green;
manual smoke passes.

---

## Phase 5 — Verification & release checklist

Run after each phase; full run before tagging:

1. **Builds:** Linux gcc `-Wall -Wextra -Wpedantic` and Windows MinGW `/W4` (CI jobs) — 0 warnings.
2. **Tests:** `ctest --output-on-failure` green; new regression tests from Phases 1–3 included.
3. **Optional CI addition:** an ASan/UBSan build-and-test job (the suite is hermetic and runs under `SDL_VIDEODRIVER=dummy`, so it should port directly) — recommended alongside Phases 2/4.
4. **Manual smoke list** (all views + the touched paths):
   - Gallery: scroll/flick inertia, `Ctrl+Wheel` zoom, Card/Line/Flat toggles, Name/Date sorts, search filter, select mode, marquee (64 px) mode.
   - Comic reader: vertical/horizontal/manga RTL, zoom anchoring, chapter next/prev, resume page, dimmer.
   - Lightbox: next/prev, zoom/pan, slideshow, EXIF info, edit studio (rotate/flip/crop/presets, undo/redo, save copy, email copy), trash, favorite, clipboard, wallpaper.
   - Import: folder + (if available) MTP device scan, batch import, cancel mid-import, empty-device recheck.
   - Windowing: frameless drag, double-click maximize/restore, fullscreen + auto-hide top bar, resize, drop-file open, CLI open with folder/cbz/image.
   - Persistence: settings/favorites/reading-progress survive restart; corrupted INI tolerated.
5. **Probes:**
   - Memory: open a >10k-item library, toggle modes repeatedly → `gallery_scan_cache_` stays under the Phase 2.1 cap; open a large animated GIF → RSS bounded (2.2).
   - CPU: idle on a large library → DirectoryMonitor poll frequency decays (3.1); no steady ~2.5 s stat storms in `top`/`perf`.
   - Latency: first thumbnail of a 50 MP JPEG on a worker thread (3.2) — record before/after.

---

## Explicitly deferred / not planned

- `mktime` thread-safety in `Exif.cpp` — glibc/MSVC lock internally; note only.
- Rename rejecting `:` on POSIX — harmless strictness; leave.
- `file(GLOB)` for Windows DLLs in CMake — configure-time globbing is an accepted tradeoff.
- INI format replacement, ASan-by-default, and native FS watchers (3.1 step 2) — stretch goals, separate PRs.
- `App::copy_or_move_paths` / batch trash running on the UI thread — currently fine for
  typical batches; moving them to `bg_pool_` with a progress toast is a possible follow-up
  if large batches ever freeze visibly (not in review scope).

## Suggested commit / PR sequence

1. `chore: file modes + ARCHITECTURE test-group count` (Phase 0)
2. `fix: review quick wins` — items 1.1–1.9 (one PR, small commits each)
3. `perf: bound scan cache, GIF budget, EXIF flush debounce, async lightbox EXIF, MTP CAS` (Phase 2)
4. `perf: monitor backoff, downscale fast path, toast alpha, filter caches` (Phase 3; 3.1-step-2 and 3.5 optional)
5. `refactor: shared string helpers` (4.1)
6. `refactor: split App::run + import job unification` (4.2 + 4.4)
7. `refactor: split TopBar` (4.3, only if desired)
8. `ci: add ASan/UBSan job` (Phase 5.3)
