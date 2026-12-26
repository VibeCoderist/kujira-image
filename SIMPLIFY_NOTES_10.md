# SIMPLIFY_NOTES_10 — parked-tier cleanup

Round 10 works the backlog that rounds 4–9 deliberately parked, everything except the
`v0.4.0` release commit (needs a networked machine per `RELEASING.md`). Same guardrails as
every round: warning-free build, 28-group suite, dummy-video smoke, and the 19-scene pixel
checksum (`/tmp/rc_base.txt`) re-checked at every commit.

## Scope and verdicts

| # | Item (origin) | Outcome |
|---|---------------|---------|
| 1 | `EventEffect` out-param struct (round 9 parked) | **Landed `7d06979`** — `src/app/EventEffect.hpp` bundles `(Rect& content_vp, bool& needs_redraw)`; the six handler signatures take one `EventEffect&`; `run()` carries one frame-scoped instance; the keyboard regression test drives one. `collect_async_results` keeps its single `bool&`. |
| 2 | `Platform.hpp` ISP split (round 9 parked) | **Landed `e3d3256`** — 133-line fat seam becomes an umbrella over four slices: `PlatformTypes.hpp`, `PlatformSystem.hpp`, `PlatformShell.hpp`, `PlatformDevices.hpp`. The 24 multi-domain consumers keep the umbrella; single-domain consumers now include precisely (FontManager/Settings/Favorites/ReadingProgress → System, TopBar.hpp → Types, TopBar.cpp → Devices). |
| 3 | clang + macOS CI jobs (round 9 parked) | **Landed `e071e96`** — `linux-clang` mirrors the GCC job without `-Werror` (clang diagnostics differ; vendored miniz builds with its own flags); `macos` points `PKG_CONFIG_PATH` at each brew formula's `lib/pkgconfig` (SDL2 discovery is pkg-config-first) plus `CMAKE_PREFIX_PATH` for the fallback. Unverified locally (no network). |
| 4 | Arrow-key menu navigation (round-8 L7) | **Landed `213a21c`** — `handle_context_menu_key` on both views (Down/Up walk the hover skipping separators, Return activates, Escape closes) + `activate_context_row` factored out of the click dispatch (separator guard included). App consults the menu first in both key handlers. New group `test_menu_keyboard` → 28 groups. |
| 5 | B3 TopBar per-popover sub-structs (round-1 origin, scope reduced by L6) | **Landed `17b77c8`** — 22 scattered interaction members → six named sub-structs (`RootDropdownState`, `RootContextState`, `HamburgerMenuState`, `LangSubmenuState`, `ReaderSubmenuState`, `ImportOptsState`); ~211 rename sites across four TUs + the header's public inline accessors. Layout `Rect`s stay flat; filter fields stay flat (they mirror `TopBarState`'s pushed values). |
| 6 | `LightboxView` carve (trigger met at 1,561 lines) | **Landed `bd6d909`** — three files by responsibility: `LightboxView.cpp` (797: lifecycle, async load, zoom/edit, crop, slideshow, saves, update, geometry), `LightboxViewEvents.cpp` (516: `open_context_menu` … `wants_hand_cursor`, incl. the L7 keyboard handler), `LightboxViewRender.cpp` (286: render dispatcher + passes + `format_file_size`). Brace-delta == 0 per region. |
| 7 | G5 label helper (round-8) | **Closed with a reason** — `FontManager::draw_text_ellipsized` is already the single home (Button + TopBar title/subtitle/filter pass) and the ~50 measure sites are cached by round-7 P2. A separate label helper would be a second vocabulary for the same job. |
| 8 | Submenu/dropdown convergence (round-8) | **Closed with a reason** — `DropdownRow` (remove buttons, temp-root flags) and `LangSubRow` (active flag, code/name pair) diverge structurally from `MenuItemRow`; L6 already unified the row *model and hit resolver* where the shapes coincide. Converging the row structs would be parameterisation machinery, not cleanup. |
| 9 | P4 per-frame `tr()` label builds (round-7 follow-up) | **Parked follow-up, re-anchored** — 28 `tr(` call sites across the three render TUs (TopBarRender 9, GalleryViewRender 9, LightboxViewRender 10). Cache on state change if frame time ever matters; nothing in the smoke run suggests it does yet. |

## Execution table

| Commit | Contents |
|--------|----------|
| `7d06979` | refactor: `EventEffect` bundles the event-handler out-params |
| `e3d3256` | refactor: `Platform.hpp` splits into four cohesive slices |
| `e071e96` | ci: add Linux-clang and macOS jobs |
| `213a21c` | feat: arrow-key navigation of the gallery/lightbox context menus (28 groups) |
| `17b77c8` | refactor: TopBar popover state grouped into sub-structs (B3) |
| `bd6d909` | refactor: `LightboxView` splits into core / events / render |
| (docs)   | this file + `ARCHITECTURE.md` LightboxView split bullet |

## Lessons

1. **Umbrella + slices beats cold-turbo rewiring.** Platform had 30 consumers; an umbrella keeps
   the historical single-include seam alive while four named slices let the unambiguous consumers
   depend on exactly one domain. Rewire only where a single domain is obvious — the rest prove the
   slices compile standalone by existing.
2. **Sweep every file in the family, not just the ones you counted.** B3's per-group counts were
   measured across the four `.cpp` files; the header's public inline accessors (`dropdown_open()`
   at `TopBar.hpp:196-199`) also referenced the old members and only the zero-remaining sweep
   caught them. The anchors prove you edited the right place; the sweep proves you edited it all.
3. **Carved files need their own namespace wrapper.** The first carve run emitted bare function
   bodies (468 errors) — the anchor region sits *inside* `namespace kujira` in the parent, so each
   carved file must re-open and close the namespace around its verbatim bodies.
4. **Move file-local helpers with their only callers.** `format_file_size` had exactly two call
   sites, both inside the render region; copying it into both carved files would have left an
   unused anonymous-namespace copy in the core — a `-Wunused-function` risk under `-Werror`.
   Move, don't duplicate.
5. **Feature work on a shared model is cheap once the model exists.** L7's arrow-key nav is ~40
   lines per view because `MenuItemRow` + `menu_hit_index` already abstract the menu; the only new
   logic is the separator-skipping stepper and the `activate_context_row` factoring.

## Guard coverage

- B3 is pixel-provable: topbar scenes 7/8 open the hamburger and the root context menu.
- The Lightbox carve is pixel-provable: lightbox scenes 1–6 render through the carved passes.
- L7 is covered by `test_menu_keyboard`, not checksums — no scene injects arrow keys.
- The CI jobs are unverified locally (no network); they mirror the existing job structure.
