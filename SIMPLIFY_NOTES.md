# Kujira Image — Simplification & Cleaner-Rewrite Notes

Second-pass review, taken **after** the `FIX_PLAN.md` execution (commits `10dbd1f`…`9074d3b`).
Scope: not bug-hunting (that pass is done) — this pass looks for **duplicated logic, oversized
functions, mirrored branches, and spots where a cleaner shape would make the next change safer**.

**Baseline:** `src/` ≈ 22,100 LOC; build `-Wall -Wextra -Wpedantic` 0 warnings; `ctest` 21/21;
ASan/UBSan CI job green. Every item below is behavior-preserving unless marked *(behavior note)*;
each ships with build + full test run, and gets a regression test where a rewrite touches math.

Sizes: **S** ≤ ~1 h · **M** half day · **L** day+. Risk is judged against the existing test net.

---

## A. Quick wins

### A1 — Finish the `Strings.hpp` consolidation (S, trivial risk) ✅ done `15ca785`
`src/core/Strings.hpp` (trim / ascii_lower / MTP predicate) landed in 4.1 but three files were
outside its reach:
- `src/platform/PlatformLinux.cpp:53` — local `trim()` (≈10 call sites) → `trim_whitespace`.
- `src/platform/PlatformLinux.cpp:1139` — local `to_lower_ascii()` (≈7 call sites) → `ascii_lower`.
- `src/platform/WpdWindows.cpp:250` — local `lower_ascii()` → `ascii_lower`.
- Extension lowercasing is re-implemented ad hoc in `LibraryIndex.cpp:241`, `PlatformWindows.cpp:190`,
  `ImageOps.cpp`, `GalleryView.cpp:1882`, `LightboxView.cpp:284`. Optional sugar: add
  `inline std::string lower_extension(const fs::path&)` to `Strings.hpp` (or `Utf8.hpp`) and use it
  in all five places.
**Done when:** no per-file trim/lower helpers remain outside `Strings.hpp`.

### A2 — Persistence call sites (S, small behavior note) ✅ done `e4550bd`
`App.cpp` calls `settings_.save(Settings::default_file_path())` **24×** and
`favorites_.save(Favorites::default_file_path())` **12×** inline, while a debounced mechanism
(`mark_settings_dirty()` + `flush_settings_if_due()`) already exists for slider writes.
- Introduce two tiny private helpers `persist_settings()` / `persist_favorites()` so the intent
  ("write now") is named and the path string exists once.
- *(behavior note)* Audit which of the 24 could ride the debounced flush instead of writing on
  every toggle — e.g. hover-adjacent settings. Deliberate immediate writes (window geometry on
  exit, rename commits) stay immediate.
**Done when:** ≤ 2 literal `default_file_path()` call sites remain in `App.cpp`.

### A3 — `scan_directory_*` wrapper sugar (S, optional)
`LibraryIndex::scan_directory_expanded/flat` are one-line delegations to the `*_roots_*` forms.
Harmless API sugar; only worth touching if C1 changes the call sites anyway. **No standalone action.**

---

## B. Structural splits (mechanical, zero behavior change)

### B1 — Split `App::wire_callbacks()` (~850 lines, `App.cpp:355–1205`) (M, trivial risk) ✅ done `7a511d2`
One function assembles a `TopBarCallbacks` struct of ~60 lambdas. Most are already perfect
one-line delegates (`cb.on_back = [this]{ navigate_back(); };`), but three are heavy inline bodies:
`on_remove_root` (:371, ~17 lines), `on_pin_temp_root` (:388, ~54), `on_add_folder` (:467, ~51),
`on_open_strip_reader` (:613, ~45), plus root-index juggling inside `on_select_root`.
- Extract each heavy body into a named private method (`remove_root(int)`, `pin_temp_root(int)`,
  `add_folder_via_picker()`, `open_strip_reader_from_button()`, `select_root(int)`), making **all**
  callbacks uniform thin delegates.
- Optionally split the assembly itself into `wire_root_callbacks(cb)` / `wire_gallery_callbacks(cb)` /
  `wire_import_callbacks(cb)` / `wire_lightbox_callbacks(cb)` / `wire_reader_callbacks(cb)`.
**Done when:** `wire_callbacks()` is ≤ ~120 lines and every lambda is a one-liner.

### B2 — Decompose the giant event handlers (M each, trivial risk) — the biggest recurring shape ✅ done `c93e61a` `c8e99b5` `46ba694` `839c055`
After the TopBar split, the same "one 300–600-line `handle_event`" pattern remains in four places:

| Handler | Span | ≈ lines |
|---|---|---|
| `GalleryView::handle_event` | `GalleryView.cpp:749–1322` | 574 |
| `App::process_event` | `App.cpp:3021–3489` | 469 |
| `LightboxView::handle_event` | `LightboxView.cpp:883–1267` | 385 |
| `StripReaderView::handle_event` | `StripReaderView.cpp:522–840` | 319 |

Recipe (same as `TopBarEvents.cpp`): split by domain into private helpers — e.g.
`handle_window_events`, `handle_modal_input` (rename dialog / context menus), `handle_keys`,
`handle_mouse`, `handle_wheel_touch`, then a short dispatcher preserving the exact early-return
order. The early-return chain *is* the semantics, so the split must keep it verbatim; no
reordering, no merging of branches.
**Done when:** each public `handle_event`/`process_event` is ≤ ~60 lines of dispatch.

### B3 — TopBar deep split (optional, S–M)
Bundle each popover's private state into its own nested struct (`RootContextMenu`,
`ImportPopover`, `EditMorePopover`, `ReaderSubmenu`) so `TopBarLayout/Events/Render` own data
instead of reaching into one member bag. Only worth doing if TopBar keeps growing.

---

## C. Logic consolidation (behavior-preserving, math-adjacent → needs the test net)

### C1 — One source of truth for the scan-mode dispatch (M, low risk) ✅ done `f6f056b` `65dac81`
`App::reload_gallery` (`App.cpp:1214–1324`) encodes the *same* mode selection **twice**:
1. the cache-key prefix builder (`"E|"/"F|"/"C|"`, `D|/N|`, `R|/A|`, roots vs subdir, :1242–1254), and
2. the 7-branch `folder_mode`/`is_favorites` dispatch inside the worker lambda (:1287–1305).
Add `LibraryIndex::scan_for(FolderDisplayMode, is_favorites, roots, fav_files, subdir,
subdir_is_archive, sub_depth, sort…)` returning items, and derive the cache-key prefix from the
same enum. Today a new mode must be edited in three places (App dispatch, key builder, and the
`GalleryScanJob` flags); afterwards it is one enum value plus one dispatcher branch.
**Guardrails:** existing scan-cache + gallery tests; add a tiny unit test that `scan_for` agrees
with the per-mode functions on the fixture library.

### C2 — StripReader axis abstraction (M, medium risk — guarded by new tests) ✅ done `b1affc8`
`StripReaderView` mirrors the same math vertically/horizontally in three places:
`render()` (:928+, two ~50-line branches), `sync_viewport()` (:322+, two ~35-line anchor loops),
`clamp_scroll()` (:388+, two ~20-line blocks). RTL adds a third variant.
Introduce axis-parameterized helpers — e.g. `axis_span(index)` (page height vs width),
`primary_scroll()/set_primary_scroll()`, and one generic
`anchor_preserving_resize(get_pos, get_size)` used by `sync_viewport`. Halves the mirrored code and
makes RTL a sign flip instead of a copy.
**Guardrails:** the 1000-page windowing test + `test_strip_reader_anchored_zoom` +
`test_strip_resize_and_root_dropdown_ctx` already pin the observable behavior; add one
horizontal-RTL anchor test before starting.

### C3 — Fold the parallel item caches into one struct (S–M, low risk) ✅ done `2118420`
`App` keeps `gallery_all_items_`, `all_item_search_keys_`, `all_item_month_labels_` as three
parallel vectors kept in sync by `rebuild_item_search_caches()` (with a defensive size-mismatch
rebuild in `apply_gallery_filter`). Wrap them in one `ItemSearchIndex { std::vector<GalleryItem> items;
std::vector<std::string> keys, months; void rebuild(const std::vector<GalleryItem>&); bool consistent() const; }`
so the invariant lives in one place and the defensive check becomes `consistent()`.

### C4 — `ScanCache` value class (S–M, low risk) ✅ done `29d76c4`
The Phase-2.1 scan-cache invariant is spread across three `App` members (`gallery_scan_cache_`,
`scan_cache_order_`, `scan_cache_bytes_`) plus inline eviction logic in `reload_gallery` and
`collect_async_results`. A tiny `ScanCache { put(key, items); get(key); invalidate(); }` class
(moving the ~256 MiB policy and `estimate_scan_bytes` accounting inside) makes the bound
self-contained and directly unit-testable without an `App`.

---

## D. Test-side polish

### D1 — Shared render context fixture (S, test-only) ✅ done — 0 raw `SDL_CreateRenderer` left in the suite
`SDL_CreateRenderer` appears 8× and `FontManager fm;` 5× across `test_index/test_media/test_views`,
each with its own window cleanup boilerplate. Add `fixtures::render_context()` (RAII: window +
software renderer + fonts + theme, cleans up on destruction). Pure test hygiene.
**Done when:** ≤ 1 raw `SDL_CreateRenderer` remains in the suite.

### D2 — Optional: keymap tables in `process_event` (only if B2 leaves it hot)
The gallery/lightbox keyboard sections are long `if` chains. An ordered `{modifier mask, sym,
handler}` table per view could replace them — **defer** unless B2's decomposition shows the chain
is genuinely hard to read afterwards.

---

## E. Looked at, deliberately not changed

- **TopBar `set_*` proliferation** (~25 small setters): each is 2–8 lines of obvious state sync —
  data-driving them would add indirection, not remove it.
- **`Settings` / `Favorites` / `I18n` / `ReadingProgress`**: already compact and single-purpose.
- **Platform camera detection triad** (`lsblk` + GIO volumes + sysfs USB, `PlatformLinux.cpp:1038–1900`):
  inherently multi-source; the merge logic is where real devices disagree, so flattening it would
  trade genuine complexity for fake simplicity.
- **`natural_less` character folds** in `NaturalSort.cpp` / `LibraryIndex.cpp`: char-level `tolower`
  inside comparators is not the same thing as string-level `ascii_lower` — left alone.
- **`FramePacer` / `run()` pacing block**: reworked in 4.2; reads well now.

---

## Suggested execution order

| # | Item | Size | Risk | Why here |
|---|------|------|------|-----------|
| 1 | A1 + A2 (+ D1) ✅ | S | trivial | pure dedup/hygiene, no math |
| 2 | B1 ✅ | M | trivial | kills the last 800-line function in App |
| 3 | B2 (GalleryView → Lightbox → StripReader → App) ✅ | 4×M | trivial | biggest navigability win; TopBar recipe reused |
| 4 | C3 + C4 ✅ | S–M | low | make the phase-2/3.4 invariants self-contained |
| 5 | C1 ✅ | M | low | one source of truth for scan modes |
| 6 | C2 ✅ | M | medium | half the mirrored StripReader math; test-first |
| 7 | B3 / D2 | optional | — | only if growth demands it |

**All batches 1–6 complete.** Remaining optional items: B3 (per-popover state structs in TopBar)
and D2 (table-driven key maps) — deferred until growth demands them.

---

## Batch 7 — split the remaining oversized files (done)

After batches 1–6 the only files still above the ~1,600-line bar were `App.cpp` (3,843) and
`GalleryView.cpp` (2,131). Neither had file-local state that complicated a split: `App.cpp` has
zero static/anon-namespace helpers (everything is a class member), and GalleryView's two
anonymous-namespace date helpers are each used by exactly one destination file, so they stay
file-local there (`epoch_to_month_key` → state file, `format_short_ymd` → render file). No
internal headers were needed; the linker proved no definition duplicated or dropped.

**`App.cpp` → five translation units, one public header** (`6422c1e`), carved by a script that
bucketed all 125 method definitions by name and moved them verbatim, in original order:

| File | Lines | Contents |
|---|---|---|
| `App.cpp` | 1,206 | lifecycle: ctor/dtor, `init`, `run`, `shutdown`, window (maximize/fullscreen/cursor/hit-test), `collect_async_results`, toast + settings-persistence plumbing |
| `AppEvents.cpp` | 619 | `process_event` dispatcher, the five event-domain helpers, rename-modal open/commit/close |
| `AppGalleryFlow.cpp` | 1,285 | root/scan accessors, `ItemSearchIndex::rebuild`, scan cache, filtering, selection + batch ops, `copy_or_move_paths`, navigation (`navigate_back`, `open_*`), lightbox actions, edit ops |
| `AppImportFlow.cpp` | 265 | import session, async scan/run, file-manager mode, device polling |
| `AppCallbacks.cpp` | 579 | TopBar `wire_*` assemblers, root-management delegates, view-settings toggles |

**`GalleryView.cpp` → four translation units, one public header** (`261de5c`), same recipe:

| File | Lines | Contents |
|---|---|---|
| `GalleryView.cpp` | 558 | state: items model, selection ops, section state, scroll physics (`update`) |
| `GalleryViewLayout.cpp` | 218 | `ensure_layout`, hit tests, card/pill rects |
| `GalleryViewEvents.cpp` | 712 | `handle_event` + the seven event-domain helpers, context menu |
| `GalleryViewRender.cpp` | 692 | `render` |

Both splits verified the same way as the TopBar split: exact-anchor dry runs (no unbucketed
methods, no top-level residue), clean rebuild with `-Wall -Wextra -Wpedantic` → 0 warnings,
21/21 tests, dummy-video smoke run.

**`PlatformLinux.cpp` (2,027) → two files** (`5be47db`): the camera/SD device subsystem
(`lsblk` + GIO volumes + sysfs USB + GVFS automount + `detect_camera_devices`, lines 1016–1882 —
verified to have zero identifier use outside the region) moved to `PlatformLinuxDevices.cpp`
(892 lines); the seven helpers it shares with the rest (`run_pipe_command*`, `shell_quote`,
`home_dir`, `dir_has_any_media`, `find_standard_camera_dir`, the two debug atomics) were promoted
to `src/platform/PlatformLinuxInternal.hpp` as inline anonymous-namespace definitions, exactly the
`TopBarInternal.hpp` pattern. `PlatformLinux.cpp` is now 1,079 lines.

**Every source file in the project is now ≤ ~1,300 lines.**

**Post-B2 state:** every public event handler ≤ ~50 lines of dispatch; the largest remaining
functions are `GalleryView::render` (658), `App::run` (537) and `App::collect_async_results` (214) —
rendering decomposition, if ever wanted, would follow the same domain-split recipe.

**Done when (batch 1–3):** every file ≤ ~1,600 lines, every public event handler ≤ ~60 lines,
no per-file string helpers, and `git log` shows one behavior-preserving commit per item with the
suite green after each.