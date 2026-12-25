# SIMPLIFY_NOTES_7.md — precompute audit (round 7)

Continuation of round 6 ("find any other candidates where precomputing values would be worth
it"). This pass surveys every value the render/event paths recompute per frame and decides whether
it is already precomputed upstream, cheap enough to leave, animated (correctly per-frame), or worth
caching.

---

## Inventory and verdicts

### A. Whale-fluke rasterization — the one heavy per-frame raster (EXECUTE)

`draw_whale_fluke` (`src/ui/VectorIcons.cpp`) rasterizes the silhouette with **2×2 supersampling:
four `whale_fluke_coverage()` evaluations per pixel, float math, then one `SDL_RenderDrawPoint`
per pixel**. It runs **every frame** from two sites:

- `TopBarRender.cpp:34` — the top-bar logo, `whale_rect_ = Rect{lx, …, 26, 26}`
  (`TopBarLayout.cpp:179`) → 676 px × 4 coverage evals per frame;
- `GalleryViewRender.cpp:171` — the empty-library screen, 64×64 → 4,096 px × 4 evals per frame
  (the default state of a fresh library).

Coverage is **color-independent** (the tint is applied at draw time via `color.a`), so the same
supersampled mask serves every call. → Cache the coverage as `std::vector<float>` keyed by canvas
size (float, not quantized uint8, so the per-pixel output stays bit-identical to the old inline
rasterization — no checksum drift). Built once per size (26 and 64 in practice), then read per
frame.

### B. Font metrics — already precomputed upstream (NO ACTION)

`FontManager::measure` consults `measure_cache_` (`FontManager.hpp:80`) before touching TTF, with
eviction at `kMaxMetricEntries`. The 50 `fonts.measure(...)` call sites (Button:99 per frame,
TopBarRender title/subtitle/menu rows) are therefore **hash lookups per frame**, not font-metric
calls. Widget-level memoization would save a map lookup — not worth the invalidation surface
(`set_label`, font reloads). Verdict: the precompute already exists; leave the call sites.

### C. Static-alpha `with_alpha(...)` — cheap, semantics differ (NO ACTION)

32 sites; each is a four-channel integer multiply per frame. The only same-value pairs are
`accent.with_alpha(150)` (`GalleryViewRender.cpp:172` empty-state icon tint vs `:550` frameless
selection outline) and `accent.with_alpha(120)` (`Button.cpp:92` hover border vs
`GalleryViewRender.cpp:273` heart hover border) — same numbers, **different meanings**, so a shared
palette slot would conflate two semantics to save ~2 ns. Verdict: leave per-frame; record the pairs
as the only future dedupe candidates if a third site ever appears.

### D. Animated values — per-frame is correct (NO ACTION)

- `draw_swimming_whale` (`App.cpp:741/748`) — time-driven loader (`phase = time_sec * 2.6`);
- toast fade alphas (`App.cpp:873-876`) — `alpha` animates continuously;
- scrub-pill hover alphas (`GalleryViewRender.cpp:251`, `pill_hov ? 235 : 200`) — hover state.

### E. One-shot surface generation (NO ACTION)

The second supersample loop (`VectorIcons.cpp:461`, rounded-badge icon surface with ocean gradient)
builds a surface once — window-icon scale, not per-frame. Fine.

### F. Per-frame `tr()` string builds (FOLLOW-UP, not executed)

`TopBarRender.cpp:141/220/255/309/310/370` and `GalleryViewRender.cpp:175-178` build label strings
per frame (map lookup + copy) while a popover / the empty screen is visible. Cost is small next to
the fluke raster; the right fix is caching on state change (empty-screen headline depends on
`selection_mode_` / `import_device_hint_`; popover labels on open). Parked as the next precompute
candidate if frame time ever matters here.

### G. Layout cadence (NO ACTION)

`TopBar::layout` runs on resize/state change only (`App.cpp:598/775`, `AppEvents.cpp:255`), so
`preferred_width()` (which measures) is not per-frame. Grid/layout rects in the views are computed
in `layout()`, not in render loops. Fine.

---

## Shortlist

| # | Item | Verdict |
|---|---|---|
| P1 | Fluke coverage mask per size | **execute** (only heavy per-frame raster; pixel-identical by construction) |
| P2 | Font-metric memoization at widget level | already done upstream (`measure_cache_`) |
| P3 | Static-alpha slots | leave (cheap; same-value pairs have different semantics) |
| P4 | Per-frame `tr()` label builds | follow-up candidate |
| P5 | Animated values (whale loader, toast, hover alphas) | leave — per-frame is correct |

---

## Execution

_(appended as batches land)_