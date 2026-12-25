# Simplification & Pattern Notes — Round 3

Third analysis pass over the codebase after batches 1–7 (see `SIMPLIFY_NOTES.md` for the
first two rounds, all completed). Rounds 1–2 targeted duplicated logic, oversized functions and
mirrored branches; **round 3 targets patterns instead**: magic numbers that encode meaning,
identical small structs repeated across files, hand-rolled timing idioms, and the few remaining
long functions. Every item below is anchored to current `file:line`, rated (size, risk), and
carries a guardrail. Nothing here is committed to memory — sizes are measured, not recalled.

Current context: every source file ≤ 1,578 lines (`LightboxView.cpp` is the largest); all public
event handlers dispatch in ≤ ~50 lines; the suite is 21 groups / ~470 CHECKs, green on every commit.

---

## F — Name the magic numbers and sentinels (S, trivial)

### F1 — `kFavoritesRootIndex` and the root-index sentinels
`App.cpp:247` documents the encoding in a comment — `int active_root_index_ = -1; // -1=All saved,
-3=Favorites, 0..N-1=saved, N..=temp_roots_` — but the literals are compared bare at every use
site (`AppGalleryFlow.cpp:359`, `:519`, plus ~6 more across the five App translation units, e.g.
`if (active_root_index_ == -3)`). A reader must re-derive the sentinel table at each site.
**Fix:** `static constexpr int kRootAllSaved = -1; static constexpr int kRootFavorites = -3;`
(the `0..N-1`/`N..` split stays documented) and replace every comparison. Pure naming; zero
behavior change. *(behavior note: none.)*
**Guardrails:** existing gallery/favorites tests; grep `-3` afterwards must return nothing root-related.

### F2 — Named scrollbar thickness
The strip reader hardcodes **14** in eight places (`StripReaderView.cpp:404`, `:507`, `:513`,
`:517`, `:856`, `:857`, `:954`, `:961` — clamp usable area, autoscroll axis checks, two
`sb_size` declarations, two scrollbar bound builds), while the gallery lays out with
`scrollbar_w = 16` (`GalleryView.hpp:182`). Same concept, two numbers, ten literals.
**Fix:** named constants — `kScrollBarThicknessStrip = 14`, `kScrollBarThicknessGallery = 16`
(in the respective headers) — replacing every literal. Behavior-preserving. Unifying both to one
value is a **separate optional** item flagged `*(behavior note: ±2 px layout shift)*`; do not mix
it into the naming commit.
**Guardrails:** view tests that render at fixed viewport sizes; pixel-identical output expected.

### F3 — Remaining layout literals (optional)
`pad_x = 12`, `gap = 6`, `page_margin_` default 12, the `±60` visibility slack in
`GalleryViewRender.cpp`, `12.0` document-start offsets in the strip reader. These are per-view
design values, not shared invariants.
**Recommendation:** leave as-is or promote to per-view `constexpr` when touched; no dedicated
commit. Listed so the next pass doesn't re-flag them.

---

## G — Share the repeated small structures (S–M, low risk)

### G1 — `AutoScrollState` shared by Gallery and StripReader
Both headers carry the **identical five-field block** —
`GalleryView.hpp:270–274` vs `StripReaderView.hpp:189+`: `autoscroll_active_`,
`autoscroll_origin_x_/y_`, `autoscroll_cur_x_/y_` — plus mirrored accessors
(`is_autoscrolling()`/`cancel_autoscroll()` at `GalleryView.hpp:141–142` and
`StripReaderView.hpp:86–87`), and `is_animating()`/`is_autoscrolling()` in `wants_*`/animation
gates on both. The drag-to-scroll input code is also near-parallel
(`GalleryViewEvents.cpp::handle_autoscroll_input` vs the strip's touch/drag handling).
**Fix:** one `struct AutoScrollState { bool active; int origin_x, origin_y, cur_x, cur_y;
void begin(...); bool dragging(...); }` in `core/` (or `ui/`), each view holds one instance and
keeps its own thin accessors. Sub-item (separate commit, behavior-preserving): share the
edge-drag *activation* logic once both call the shared state.
**Guardrails:** gallery + strip autoscroll/touch tests; identical drag-to-scroll feel.

### G2 — One `AsyncJob` base for the seven job structs
The same lifecycle boilerplate is hand-written seven times:
`DevicePollJob` (`App.hpp:336`), `ScanJob` (`:342`), `GalleryScanJob` (`:353`), `ImportJob`
(`:366`), `PrethumbJob` (`:378`), `UpdateCheckJob` (`:385`), and `LightboxView::LoadJob`
(`LightboxView.hpp:240`) — every one of them is `{ atomic cancel?, atomic running?, atomic
finished, mutex, payload }`. The cancel/finished/mutex triple is copy-paste; only payloads and
progress counters differ.
**Fix:** `struct AsyncJob { std::atomic<bool> cancel{false}; std::atomic<bool> finished{false};
std::mutex mutex; };` and make each job `struct XJob : AsyncJob { …payload… };` (keep per-job
`running`/`done`/`total` where they exist; `running` can join the base if all seven agree —
verify per job). Worker lambdas and `collect_async_results()` keep their exact code.
**Guardrails:** every async path is exercised by the run-loop smoke + the 1000-page strip test;
atomicity/ordering untouched.

### G3 — One `PeriodicGate` type for the countdown timers
Six hand-rolled "every N seconds / once due" idioms:
`device_poll_timer_` (`App.hpp:392`, ticked in `AppImportFlow.cpp:211`),
`import_empty_recheck_timer_` (`:403`), `toast_timer_` (`:411`, with a 0.75 s fade window at
`App.cpp:468`), `fs_topbar_hide_timer_` (`:279`, countdown at `App.cpp:663–666`),
the settings dirty-flush debounce (`App.cpp:401`, `:675`, `:961`), and — outside App — the
`ExifDateCache` 5-second flush guard (`LibraryIndex.cpp:143–151`) and the `DirectoryMonitor`
backoff (`DirectoryMonitor.cpp:135–148`).
**Fix:** `struct PeriodicGate { double elapsed = 0.0; double interval = 0.0;
bool due(double dt) { elapsed += dt; if (elapsed >= interval) { elapsed = 0.0; return true; } return false; }
void arm(double sec) { elapsed = sec; } bool active() const; };` — App's four timers adopt it
first (they share the frame-dt idiom); ExifDateCache and DirectoryMonitor use steady-clock/
backoff math and adopt **optionally** (or stay as documented exceptions).
**Guardrails:** toast fade timing, fullscreen chrome reveal, device polling cadence covered by
smoke runs; add a tiny unit test for `due()`/`arm()` in `test_index.cpp`.

### G4 — Deduplicate `create_rgba32`
Defined twice with identical semantics: `PhotoEngine.cpp:21` and `ImageOps.cpp:31` (both
file-local). The only cross-TU duplicate free helper left in the codebase.
**Fix:** publish `image_ops::create_rgba32(int, int)` in `media/ImageOps.hpp`; delete both local
copies. (Same family as round-2's A1 string helpers.)
**Guardrails:** every surface-producing path runs through it; media tests unchanged.

### G5 — `StripReaderView::sync_scrollbar()`
The scrollbar bounds+metrics pair is written **four times** with the two orientations:
`StripReaderView.cpp:513–518` (in `update`) and `:1105–1109` (in `render`) — each with an
horizontal and a vertical branch. The gallery has a single pair in
`GalleryViewRender.cpp:592–594` (plus one in `GalleryViewEvents.cpp:106–108` during scrub, which
is legitimately different: it feeds the scrub position back).
**Fix:** `void sync_scrollbar(const Rect& viewport, double pos, double total) const` on the strip
view, called from both sites; gallery keeps its single call. Pure dedup.
**Guardrails:** strip scroll tests; scrollbar geometry tests if added.

---

## H — Larger pattern moves (M, optional)

### H1 — Split `LightboxView::render` (277 lines, `LightboxView.cpp:1300`)
The last renderer above ~250 lines. The proven recipe applies: `render` dispatches to
`render_image_pass` / `render_chrome` / `render_panels` (crop overlay, info panel, slideshow
indicator). `LightboxView.cpp` is 1,578 lines — under the bar — so this is **optional** and only
worth doing if the render function grows again.
**Guardrails:** existing lightbox view tests + smoke runs.

### H2 — One TopBar state push instead of two sync functions
`App::sync_topbar` (88 lines, gallery/import states) and `App::sync_lightbox_topbar`
(`AppGalleryFlow.cpp`, 15 lines) both push view state into the TopBar by setter chains. A
`TopBarState` value struct filled per view state and pushed once would make the TopBar contract
one call — but it changes the TopBar API surface. **Optional; do only with the TopBar.**

### H3 — VectorIcons (`VectorIcons.cpp`, 470-line `draw` switch) — leave alone
Data-driving the icon table would add indirection for little gain (same reasoning as round 2's
TopBar setter decision). Documented so it stops being re-flagged.

### H4 — Settings persistence format — stays deferred
The INI-format rewrite remains parked in `FIX_PLAN.md` (deferred, no behavior need). Round 3
confirms nothing new pushed it up the priority list.

---

## I — Leave alone (round 3 verdicts)

- **`src/ui/` widget layer** (`Widget.hpp` base + Button/Slider/ScrollBar/Theme/FontManager): small,
  coherent, good base-class shape; no duplication found.
- **`I18n::tr` fallback chain** (`I18n.cpp:404–410`): three-level lookup is the intended design.
- **`PhotoEngine` pipeline** (`compute_auto_enhance`, `straighten_surface`, `process_color_and_tone`,
  LUTs): single-purpose, well-factored; only shared with ImageOps via `create_rgba32` (→ G4).
- **`ThreadPool`, `FramePacer`, `NaturalSort`, `AtomicFile`, `ScanCache`, `ItemSearchIndex`**: all
  reworked or verified in earlier rounds; no further findings.
- **Tests**: fixture usage is centralized (`test_support.hpp`); 28 `fixtures::` references across
  the three group files with zero duplicated setup code found.

---

## Suggested execution order

| # | Item | Size | Risk | Why there |
|---|------|------|------|-----------|
| 1 | F1 + F2 + G4 | S | trivial | pure naming/dedup, zero behavior change |
| 2 | G5 | S | trivial | four copies → one helper |
| 3 | G1 | S | low | one autoscroll state, two views |
| 4 | G2 | S–M | low | one job base, seven structs |
| 5 | G3 | S–M | low | one timer type, four App sites (+ tiny test) |
| 6 | H1 | M | low | only if LightboxView::render grows again |
| 7 | H2 / F3 / H3 | optional | — | flagged, not scheduled |

**Done when (batches 1–5):** no bare `-3`/`-1` root sentinels or scrollbar literals outside their
named constants; no duplicated free helper across translation units; one `AsyncJob` base behind all
seven job structs; App's countdown timers behind one `PeriodicGate`; every commit independently
green (0 warnings + 21/21 + smoke), with a unit test added wherever a new type carries math.

**Release note:** `v0.4.0` ships whenever a networked machine is available (`RELEASING.md`); the
release commit is version bump + changelog only — no code changes ride along.
## Execution (done) — batches 1–5, one commit each, suite green per commit

| Batch | Items | Commit | Notes |
|---|---|---|---|
| 1 | F1 + F2 + G4 | `5b67162` | `kRootAllSaved`/`kRootFavorites`, `kScrollBarThicknessStrip/Gallery`, `image_ops::create_rgba32` published once. |
| 2 | G5 | `5e3360a` | `StripReaderView::sync_scrollbar(viewport, pos, total)` replaces all four scrollbar-geometry copies (RTL stays a sign flip). |
| 3 | G1 | `6dec16d` | `src/ui/AutoScrollState.hpp`; the five autoscroll members in each view collapse into one struct member; `begin()/move()/cancel()` API kept for future activation unification. |
| 4 | G2 | `042cffd` | `src/core/AsyncJob.hpp` (`cancel`/`finished`/`mutex`) behind six `App` structs + `LightboxView::LoadJob`. `LoadJob`'s `cancelled`/`ready` renamed to the base names — the `exchange(false)` consume-once pattern in `handle_async_results` survives verbatim. |
| — | flake hardening | `13eeef3` | The two strip-decode timing checks (`live_texture_count() > 0`, `!has_pending_pages()`) flaked twice right after parallel rebuilds; bounded 600-frame top-up loops keep the invariant ("eventually decodes") without frame-count sensitivity. |
| 5 | G3 | `779dc34` | `src/core/PeriodicGate.hpp`; all five App timers converted (device-poll `seed`/`advance`/`reached`, settings-save + toast `arm`/`tick_down`, recheck + chrome-reveal `tick_up`/`clear`). Unit test for the tick math added to `test_settings_roundtrip`. |

Remaining round-3 items are the optional/parked ones: H1 (split `LightboxView::render`, only if it
grows), H2 (one TopBar state push), F3 (remaining layout literals), H3 (VectorIcons — leave alone),
H4 (INI rewrite — parked in `FIX_PLAN.md`).
