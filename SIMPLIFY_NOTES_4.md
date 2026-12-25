# SIMPLIFY NOTES — Round 4 (post `779dc34`/`8853820`)

Fourth iteration after rounds 1–3 landed. Round 3 paid for *pattern* work (named sentinels,
shared job/timer types, one scrollbar helper); this round applies the same lens to what is
still left. Everything is anchored to current `file:line`, rated **(size, risk)**, with the
guardrail that proves it safe. Nothing here commits to memory or changes behavior unless a
`*(behavior note)*` says so.

Measurement context: `src/` + `tests/` ≈ **28.3k lines**; largest files unchanged since round 3
(`LightboxView.cpp` 1578, `AppGalleryFlow.cpp` 1285, `App.cpp` 1200); the suite is 21 groups.

---

## J — Apply the proven dispatcher pattern to the remaining monoliths

The B1/B2/B2d event dispatchers (dispatcher + verbatim domain helpers, `return false;` tails)
worked cleanly five times. Four functions outside `src/app`'s event path still predate it:

### J1 — `App::handle_keyboard_event` (201 lines, `src/app/AppEvents.cpp:355`)
A flat chain of 23 `return true;` sites: filter-bar typing, global toggles (`F`/`F11`), and
per-view keys (StripReader brackets, Gallery navigation, Lightbox shortcuts, Edit Studio).
Same shape as B2d. Carve into `handle_filter_keys()`, `handle_global_keys()`,
`handle_gallery_keys()`, `handle_strip_keys()`, `handle_lightbox_keys()`; bodies verbatim,
shared prologue (`ctrl` extraction) stays in the dispatcher.
**(S–M, low)** — guardrail: existing suite + a new regression test pinning one key per domain
(e.g. `F` toggles filter, `F11` fullscreen, `[` chapter-back) so the dispatch order is proven.

### J2 — `TopBar::handle_event` (488 lines, `src/ui/TopBarEvents.cpp:15`)
Six modes × floating popovers in one function. The shared tail (widget fallthrough loop at
`:448`/`:486`) stays in the dispatcher; each popover/mode block becomes a verbatim helper.
This is round-1's deferred **B3** territory approached from the input side instead of the
state side — do the input carve first, since it needs no TopBar API change.
**(M, low–medium)** — guardrail: pixel-identical render check (see J3) + suite.

### J3 — `TopBarRender::render` (541 lines, `src/ui/TopBarRender.cpp:15`)
One function drawing buttons, progress bars, three popovers and mode-specific chrome.
Carve per-popover draw helpers in original draw order (draw order is the contract).
**(M, low–medium)** — guardrail: **pixel checksum** of a rendered TopBar surface under the dummy
driver, captured before the carve and re-checked after (one-off script, not a permanent test —
or promote to a test if it stays cheap). Suite must stay green regardless.

### J4 — `GalleryView::render` (658 lines, `src/views/GalleryViewRender.cpp:33`)
The largest function in the codebase: section headers, collage cards, selection overlay,
scrollbar date pill, marquee, drop hints. Same per-block carve as J3, verbatim order.
**(M, low–medium)** — same pixel-checksum guardrail.

Carry-over parked item: **H1** (`LightboxView::render`, 277 lines) stays "only if it grows".

## K — Deduplicate the frame loop's motion predicates (`src/app/App.cpp`)

Three near-identical conjunctions computed in the same frame, already drifting:

- `App.cpp:468–469` — pre-update `animating` (toast fade + scan + whale + copy, plus per-view
  `is_animating()` at `:470–476`);
- `App.cpp:483–500` — `waiting_io` (thumbs + scan + prethumb + update-check + toast + settle +
  chrome);
- `App.cpp:878–880` — post-update `still_animating` (same terms **plus** `view_still_anim`,
  which the first copy lacks).

The toast-fade band `remaining > 0.0 && remaining <= 0.75` is written verbatim at `:468` and
`:878`. Fix: one `App::sample_motion()` (or two methods — `any_ui_motion()` / `waiting_on_io()`)
called at both points, so the two predicates cannot drift apart again; the toast band becomes a
single `toast_fading_now()` helper used by both.
**(S–M, low)** — pure extraction; guardrail is the suite plus the frame-stats smoke run
(idle CPU behaviour is the observable contract).

## L — Test-suite plumbing

### L1 — One group runner instead of 21 inline `[PASS]` prints
`std::printf("[PASS] <name>")` is hand-written inside every group (10 × test_index,
6 × test_media, 5 × test_views), and `test_main.cpp:55–75` re-lists the same names as a
hand-ordered call list. Two sources of truth for one fact. Replace with
`run_group("name", fn)` in `test_support.hpp` (prints `[PASS]`/bubbles failures) and a
`{name, fn}` table in `test_main.cpp`.
**(S, trivial)** — guardrail: `grep -c "[PASS]"` on the run output must still be exactly 21.

### L2 — `fixtures::pump()` and a dark-palette accessor
13 × `view.update(dt, …); view.render(ren, vp, palette, fm);` pairs and 18 ×
`theme_palette(ThemeMode::DarkOcean)` in `tests/test_views.cpp` (1 more in test_media).
Update signatures differ per view (`update(dt, vp, ren)` vs `update(dt, ren)`), so a
template `pump(view, dt, frames, args…)` that forwards whatever the caller passes is the
only shape that fits; plus `fixtures::dark_theme()` for the palette.
**(S, trivial)** — guardrail: suite output identical, 21 PASS.

## M — Name the remaining timing/pacing literals (F-series continuation)

### M1 — Frame-delta clamp constants
`std::clamp(raw_dt, 0.001, 0.5)` appears 8 × in `App.cpp`; `FramePacer.hpp` clamps 4 ×.
`kDtClampMin = 0.001` / `kDtClampMax = 0.5` as named constants (FramePacer keeps its own or
shares one — it must stay header-only).
**(S, trivial)** — naming only.

### M2 — Pacing ladder and idle thresholds
`wait_ms = 10 : 50 : 250` at `App.cpp:500`; the 2.5 s slideshow fade idle (`:633` region);
the 0.75 s toast band (two sites, folded by K). Named constants at their use sites.
**(S, trivial)** — naming only.

### M3 — Toast pill chrome literals
`App.cpp:847–853`: `tw + 28`, `th + 14`, `win_h - ph - 22`, text insets `+ 14` / `+ 7`.
One site, pure readability: local named constants inside the draw block.
**(S, trivial)** — naming only.

## N — Small shared helpers (optional tier)

### N1 — One `SDL_GetMouseState` site
Four call sites (`App.cpp`, `GalleryViewEvents.cpp`, `StripReaderView.cpp`, `LightboxView.cpp`)
each unpack `x, y, buttons` by hand. A tiny `ui::mouse_state()` (x, y, buttons) removes the
repetition. Marginal — worth doing only alongside another change in those files. **(S, trivial)**

### N2 — Give date math one home
Epoch→Y/M/D and month labels are computed in `GalleryView.cpp` (×2), `GalleryViewRender.cpp`
(×2), `Exif.cpp` (×2) and `PlatformLinux.cpp` (×1). A `core/DateTime.hpp` with
`epoch_to_ymd()` / `epoch_to_month_label()` would centralize the tz arithmetic — **verify the
Exif uses first**: if they parse/format EXIF date *strings* rather than epochs, only the two
view sites unify and the item shrinks to a move. **(S–M, low)**

## I — Leave alone (round-4 verdicts, so they stop being re-flagged)

- **`memory_order_*` × 92 sites** — the correct idiom already; wrapping in helpers adds
  indirection without removing a mistake.
- **`I18n::load_builtin_english` (245 lines, `I18n.cpp:27`)** — a data table, not logic.
- **`App::init` (230 lines)** — linear one-time wiring; splitting buys nothing.
- **`collect_async_results` (190 lines)** — already decomposed by name; per-job pickup blocks
  are 10–20 lines each, below the carve threshold.
- **`PhotoEngine::process_color_and_tone` (154)** — pipeline stage (round-3 verdict stands).
- **Long test functions (239/179/155…)** — scenarios are deliberately sequential; splitting
  would add fixture plumbing, not clarity.
- **`automount_newly_connected_devices` (310)** — linear parse→mount device flow (round-3
  verdict extended to the whole devices file).
- **`std::lock_guard lock(job->mutex)` sites** — one short line each; `AsyncJob` already
  removed the structural duplication they used to hide.

## Suggested execution order

| # | Item | Size | Risk | Why there |
|---|------|------|------|-----------|
| 1 | L1 + L2 + M1 | S | trivial | test plumbing + literal naming; fastest green |
| 2 | K | S–M | low | kills the drifting motion predicates |
| 3 | J1 | S–M | low | proven B2d pattern, one file, one test |
| 4 | J4 | M | low–med | biggest function; pixel-checksum guardrail |
| 5 | J3, then J2 | M | low–med | TopBar render then events, one commit each |
| 6 | M2 + M3 | S | trivial | remainder of the literal work |
| 7 | N1 / N2 / H1 | optional | — | flagged, not scheduled |

**Done when (batches 1–5):** the four monoliths are dispatchers with verbatim domain helpers;
the frame loop samples motion once; `[PASS]` printing lives in exactly one runner; no bare
`0.001`/`0.5`/`10`/`50`/`250` pacing literals in `App.cpp`; every commit independently green
(0 warnings + 21/21 + smoke), with pixel checksums proving the render carves.

**Release note:** unchanged — `v0.4.0` is version bump + changelog only (`RELEASING.md`), and
ships whenever a networked machine is available.

## Execution (done) — batches 1–6, one commit each, suite green per commit

| Batch | Items | Commit | Notes |
|---|---|---|---|
| 1 | L1 + L2 + M1 | `92b1397` | `run_group()` is the single `[PASS]` printer (21 groups via one `k_groups[]` table); `pump()` / `fixtures::dark_palette()` helpers replace the repeated update/render pairs and dark-palette sites; `kDtClampMin`/`kDtClampMax` replace the eight `std::clamp(raw_dt, …)` literals. |
| 2 | K | `4c16140` | `App::toast_fading_now()` + `App::current_view_animating()` — the idle-wait and post-update blocks share one motion sample; the duplicated `remaining > 0.0 && remaining <= 0.75` band is gone. |
| 3 | J1 | `9527e70` | `App::handle_keyboard_event` → dispatcher + `handle_filter_bar_keys` / `handle_strip_reader_keys` / `handle_gallery_keys` / `handle_lightbox_keys`; bodies verbatim, `return true;` per consumed domain. |
| 4 | J4 | `ee9b066` | `GalleryView::render` → dispatcher + 7 draw helpers (empty screen, section header, card, marquee overlay, FM tooltip, scrub pill, context menu); FNV-1a pixel checksum over 4 deterministic scenes identical before/after (a first attempt silently dropped `scrollbar_.render` — the checksum caught it). |
| 5 | J3 | `de8cd39` | `TopBar::render` → dispatcher + 8 draw helpers (main bar, import progress, filter bar, edit bar, root dropdown, edit-more, import options, hamburger menu); pixel checksum over 8 scenes (five modes + edit strip + filter strip + click-opened hamburger popover) identical before/after. |
| 5 | J2 | `91dfabd` | `TopBar::handle_event` → dispatcher + `handle_root_dropdown` / `handle_hamburger_menu` / `handle_import_opts` / `handle_edit_more_popover`; the widget fall-through tail stays in the dispatcher (round-1's B3 from the other end). |
| 6 | M2 + M3 | `e935e69` | `kIdleWaitHot/Io/IdleMs` pacing ladder, `kSlideshowChromeHideSec`, and the toast pill chrome constants (`kToastPadX/Y`, `kToastBottomMargin`, text insets). |
| — | J1 guardrail | `5d61523` | `test_keyboard_dispatch` pins F11/F (global), F2 (gallery), `[` (strip — state-gated, must not fire in gallery) and Ctrl+F (filter bar); `handle_keyboard_event` moved to public for the test. Suite now **22 groups**. |

## Optional tier (done) — one commit each, suite green per commit

| Item | Commit | Notes |
|---|---|---|
| N1 | `6d7015e` | `src/ui/MouseState.hpp` — `mouse_state()` unpacks `SDL_GetMouseState` once (x, y, button mask); all four hand-decoded sites (App, GalleryView, StripReader, Lightbox) share it. The two `SDL_GetGlobalMouseState` sites in `AppEvents.cpp` are screen coordinates for window dragging — deliberately left alone. |
| N2 | `d8a8aeb` | `src/core/DateTime.hpp` — `epoch_to_local_tm()` owns the non-positive-epoch guard + `localtime_s`/`localtime_r` dispatch. The Exif gate resolved as predicted: Exif parses/formats EXIF *strings*, but its file-local `to_local_tm` was byte-identical to the dispatch, so Exif, `epoch_to_month_key` and `format_short_ymd` all route through the shared primitive (guard semantics unit-tested in `test_exif_dates_and_favorites`; `tm_year` is years-since-1900). `PlatformLinux`'s trashinfo stamp stays a plain `localtime_r` (Linux-only, no dispatch to dedupe). |
| H2 | `2701002` | `src/ui/TopBarState.hpp` + `TopBar::apply(const TopBarState&)` — one value object, one push. `sync_topbar` fills the struct per view state; `sync_lightbox_topbar` is deleted and `lightbox_.set_on_changed` routes to `sync_topbar()` (its body was a strict subset). `set_mode` still runs first inside `apply()` so the edit-strip reset semantics are unchanged (`close_dropdown()` already clears the popovers). |
| H1 | `0b7c6ba` | `LightboxView::render` → dispatcher + `render_image_pass` / `render_edge_nav` / `render_info_popover` / `render_context_menu`; FNV-1a pixel checksum over 6 scenes (plain, info, crop, compare, right-click menu, loading) identical before/after. Harness lesson: the load loop must sleep between `update()` calls or the worker starves and the checksum drifts run-to-run — the suite's bounded top-up idiom applies here too. |

That closes every scheduled round-4 item; only the parked ones remain (H4/INI rewrite in `FIX_PLAN.md`, `v0.4.0` release per `RELEASING.md`).
