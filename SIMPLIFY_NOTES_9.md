# Round 9 — Abstractions & Patterns

Rounds 1–8 covered duplication (G1–G4), precomputation (round 7), theme values (round 6) and the GUI
layer itself (round 8). This round asks a different question: **where are the abstractions missing or
wrong, and which patterns the codebase already owns but does not apply consistently?**

The honest starting point is praise: the repo already contains three good patterns and reuses them —

- **Callback struct**: `TopBarCallbacks` (`src/ui/TopBar.hpp:29`) wired once via
  `topbar_.set_callbacks(std::move(cb))` (`src/app/AppCallbacks.cpp:35`).
- **State struct**: `TopBarState` (round 4), `NavigationState` (round 5, `src/app/NavigationState.hpp`).
- **Dispatcher chain**: the `handle_*_event(e, vp, needs_redraw)` family (`src/app/App.hpp:60-85`) and
  the render dispatchers (round-4 H1).

Round 9's job is to extend those to the places that still hand-roll.

---

## Findings

### F1 — The app↔view seam has no interface, yet three methods are perfectly uniform (execute)

All three views expose the **same three signatures**:

- `bool handle_event(const SDL_Event&, const Rect& viewport)` — `GalleryView.hpp:140`,
  `LightboxView.hpp:145`, `StripReaderView.hpp:86`
- `bool wants_hand_cursor() const noexcept` — `GalleryView.hpp:147`, `LightboxView.hpp:155`,
  `StripReaderView.hpp:96`
- `bool is_animating() const noexcept` — `GalleryView.hpp:142`, `LightboxView.hpp:147`,
  `StripReaderView.hpp:88`

And App hand-rolls a **three-way `view_state_` switch three times** for exactly these:

- `src/app/AppEvents.cpp:168-175` — pure dispatch, no per-view extras inside the branches
- `src/app/App.cpp:429-431` — `current_view_animating()`
- `src/app/App.cpp:716-723` — the hand-cursor chain feeding `ui::cursor_for` (round-8 G3)

**Pattern**: a minimal `src/views/View.hpp` interface over the uniform trio, plus
`App::active_view()` (Gallery/Import → gallery, Lightbox → lightbox, StripReader → strip reader,
else nullptr — the same mapping `App.cpp:429` already encodes). The three switches collapse to
`active_view()` queries. `update`/`render` stay per-view on purpose: their signatures legitimately
differ (gallery's `update(dt, vp)` vs lightbox's `update(dt, renderer)` vs strip's
`update(dt, vp, renderer)`; gallery's render takes the thumb cache) — an interface forced over them
would be the worst-case-signature trap.

Near-miss, left alone: `close_context_menu()` exists on gallery + lightbox but not strip
(`AppEvents.cpp:163-164` keeps its switch) — two of three is not a seam.

Guard note: the 19 checksum scenes construct **views directly**, so App-level routing is guarded by
the test suite + the dummy-video smoke run, not by pixel hashes. Recorded so nobody expects a hash move.

### F2 — Twelve loose view setters against one in-repo struct precedent (execute)

TopBar groups ~20 hooks into `TopBarCallbacks` and wires them once. The views instead carry
**twelve individual `set_on_*` setters**: gallery 7 (`GalleryView.hpp:127-135`), lightbox 3
(`LightboxView.hpp:135-137`), strip reader 2 (`StripReaderView.hpp:83-84`), wired by twelve lambdas
in `AppCallbacks.cpp:155-168`.

**Pattern**: mirror TopBar — `GalleryViewCallbacks`, `LightboxViewCallbacks`,
`StripReaderCallbacks`, each with `set_callbacks(...)` moving the struct into a member. Type safety is
preserved (the `std::function` members stay typed), the view headers lose ~6 setter lines each, and the
App wiring becomes three struct blocks instead of twelve lambda lines.

Bonus: gallery and lightbox currently declare **same-named `ContextActionCallback` typedefs over
different enums** (`GalleryView.hpp:135` takes `(size_t, GalleryItem, GalleryContextAction)`,
`LightboxView.hpp:137` takes `(LightboxContextAction)`). Struct-scoping gives each its own namespace —
the collision dissolves without a rename.

### F3 — App still hand-rolls a seven-flag windowing cluster (execute)

`src/app/App.hpp` carries `is_fullscreen_` (:264), `is_maximized_` (:265), `has_vsync_` (:266),
`use_manual_drag_` (:271), `win_drag_pending_` (:272), `win_dragging_` (:273), `fs_topbar_visible_`
(:287) — read and written together across the frameless/fullscreen paths (`App.cpp:283/292/347/357/
394/677-681`).

**Pattern**: `src/app/WindowingState.hpp` holding those seven flags, exactly the shape
`TopBarState` (round 4) and `NavigationState` (round 5) already established. Consumers rewrite
`is_fullscreen_` → `window_.fullscreen` etc.

Deliberately **excluded**: `using_hand_cursor_`/`cursor_visible_` (cursor bookkeeping, just reworked by
G3 — don't churn it), `frame_stats_` (debug toggle), `slideshow_chrome_hidden_` (slideshow-derived),
`settings_dirty_` (persistence). One flag each, no cluster.

### F4 — Generation/session tokens: three sites, three mechanics (leave alone)

The "stale work skips fast" idea appears three times with different mechanics: StripReader's
`session_id_` atomic counter (`StripReaderView.hpp:170`, four uses), ThumbCache's internal decode
generation behind `cancel_pending_view_jobs()` (`ThumbCache.hpp:60-61`), and Importer's caller-supplied
`const std::atomic<bool>* cancel_flag` (`Importer.cpp:42/172`) — a bool cancel, not a generation.
A shared `Generation` type would serve two counter sites and a thin abstraction at best. **Revisit
trigger: a fourth counter site.**

### F5 — The editor session is already a sound abstraction (leave alone)

`LightboxView` owns the edit session coherently: `EditParams` value type, `set_edit_mode` /
`edit_params()` / `commit_edit_history()` / `set_preset` (`LightboxView.hpp:93-104`), history state
private (:270). App only toggles (`App.cpp:180`). Nothing to lift.

### F6 — Leave-alones (documented, do not re-audit)

- `AppGalleryFlow.cpp` — already split by responsibility (root queries, slideshow, current-image
  actions, edit toggles); a "flow object" layer would be machinery.
- Settings debounce — `mark_settings_dirty()` ×7 + `flush_settings_if_due(dt, force)` is a clean
  debounce; RAII guards don't fit event-handler call sites.
- `collect_async_results` single drain — praised in round 5; still one point.
- `I18n` singleton, `ui_draw`/`VectorIcons` free functions — standing leave-alones (round 4/5 verdicts).
- Test plumbing (`CHECK`, fixtures) — sound.

### F7 — Parked carry-overs (unchanged)

`EventEffect` out-param struct (the `Rect&`/`bool&` threading visible across the eight
`handle_*_event` signatures, `App.hpp:60-85`), `Platform.hpp` ISP split, macOS + clang CI jobs,
arrow-key menu navigation, B3 TopBar sub-structs (scope reduced by L6), further `LightboxView` carves.

---

## Shortlist & sequencing

| # | Candidate | Pattern source | Effort | Risk | Guard |
|---|---|---|---|---|---|
| F1 | `views/View.hpp` + `App::active_view()`; collapse three 3-way switches | interface at the app↔view seam | medium | low | build + 27 tests + smoke (App-level routing is not in the 19 scenes) |
| F2 | per-view callback structs mirroring `TopBarCallbacks`; 12 setters → 3 | in-repo precedent | medium-high | low | 19 checksums + tests + smoke |
| F3 | `app/WindowingState.hpp`; 7-flag cluster | `TopBarState` / `NavigationState` precedent | medium | low | 19 checksums + tests + smoke |
| F4 | generation tokens | — | — | leave alone | revisit at a fourth counter site |
| F5 | editor session | — | — | leave alone | — |
| F6 | misc leave-alones | — | — | documented | — |

**Order: F1 → F2 → F3.** F1 touches the event loop and the view headers first (highest visibility,
smoke-guarded); F2 churns the same headers after F1's `override` keywords settle; F3 is independent
App-member regrouping and goes last. Every step keeps the standing loop: 0 warnings, 19/19 identical
checksums, full suite, dummy-video smoke.

## Execution

| # | Commit | Content | Guard result |
|---|---|---|---|
| F1 | `e1d3cfc` | `src/views/View.hpp` over the uniform trio; `App::active_view()`; the three 3-way switches collapse (event dispatch, animating query, cursor chain); `current_view_animating()` loses const — both callers sit in the frame loop | 19/19 identical; 0 warnings; 27/27; smoke 124 |
| F2 | `f904eea` | `GalleryViewCallbacks` / `LightboxViewCallbacks` / `StripReaderCallbacks` + `set_callbacks`; 12 setters → 3; 118 call sites → `callbacks_.on_*`; App wiring → three struct blocks; tests rewire | 19/19 identical; 0 warnings; 27/27; smoke 124 |
| F3 | `a3da897` | `src/app/WindowingState.hpp`; 7 flags grouped; 71 rename sites; instance named `windowing_` (App already owns `SDL_Window* window_`) | 19/19 identical; 0 warnings; 27/27; smoke 124 |
| Docs | (this commit) | `ARCHITECTURE.md`: app-section WindowingState bullet, views-section View/callback-struct bullet; this table | — |

### Lessons

- **Count per group, and keep the build in the loop.** The F2 migration script carried one
  `on_context_action_` count across two views (gallery and lightbox both have that name) and the raw
  totals hid substring artifacts (`on_selection_changed_` contains `on_changed_`). It asserted
  pre-state counts, died mid-rename, and left a half-renamed tree — the build caught it, and the fix
  was a corrected resume script with per-group counts. Anchors prove you edited the right place; only
  the build proves you edited it all.
- **Const-ness falls out of the seam.** Once `active_view()` is non-const, `current_view_animating()`
  loses its `const` qualifier — both of its callers sit in the non-const frame loop, and one non-const
  accessor serves all three collapsed sites. Chasing a const overload instead would have duplicated the
  mapping for no caller.
- **Name collisions are worth catching before the run.** `window_` was already the `SDL_Window*` member;
  the struct instance became `windowing_`. A two-word fix up front beats a compile-error loop.
- **Scope discipline mid-execution.** The manual-drag coordinate members (`win_drag_start_gx_` et al)
  sit right next to the seven-flag cluster but stayed in App — the analysis scoped the cluster to flags;
  widening it mid-commit would have muddied the diff.
- **The leave-alones held.** F4 (generation tokens — three sites, three mechanics) and F5 (the editor
  session — already coherent inside `LightboxView`) stayed put; audits should end in "leave alone" as
  often as in commits.
