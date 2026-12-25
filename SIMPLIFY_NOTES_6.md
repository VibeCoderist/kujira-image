# SIMPLIFY_NOTES_6.md — theme dedup & precompute audit (round 6)

Motivation (user-reported): render code re-derives semantic colors per frame instead of reading them
from the palette — e.g. `LightboxView.cpp`:

```cpp
const Color danger_fg = dark_theme ? Color{245, 115, 115, 255} : Color{195, 42, 48, 255};
const Color danger_hover = dark_theme ? Color{195, 55, 65, 58} : Color{220, 60, 70, 34};
```

This pass inventories every place a color (or a semantic boolean behind one) is re-checked in render
code, decides where each value belongs, and precomputes the theme-dependent ones once per palette.

---

## A. Conditional / literal colors inside render code

`grep` census: **5** `dark_theme ?` sites and **13** `? Color{ … : Color{` sites outside
`src/ui/Theme.cpp`, across four files. Full inventory:

| Site | Value(s) | Semantics | Verdict |
|---|---|---|---|
| `LightboxView.cpp:1556-1557` | `danger_fg` / `danger_hover` (dark/light pair) | context-menu destructive text + row hover | **palette slots** |
| `GalleryViewRender.cpp:675-676` | same pair, verbatim duplicate | context-menu destructive (gallery) | **palette slots** (dedup) |
| `GalleryViewRender.cpp:291` | `theme.accent.with_alpha(dark_theme ? 62 : 44)` | selection overlay tint, recomputed **per selected card per frame** | **palette slot `selection_fill`** (precomputed per palette) |
| `GalleryViewRender.cpp:450-451` | `Color{236,98,122,255}` ×2 branches | favorite heart tint (theme-independent) | **file-scope constant** |
| `TopBarRender.cpp:240` | `Color{235,100,100,255}` | removable-row "x" hover tint | **palette slot `remove_hover`** |
| `TopBarRender.cpp:313` | `Color{240,110,110,255}` | removable root label hover tint | **palette slot `remove_hover`** (unified; documented 5-unit shift) |
| `TopBarRender.cpp:434` | `Color{140,42,48,220}` | hovered danger row bg (hamburger menu) | **palette slot `danger_row_bg`** |
| `TopBarRender.cpp:437` | `Color{255,240,240,255}` / `Color{230,115,120,255}` | danger row text (hover / idle) | **palette slots `danger_row_text(_hover)`** |
| `FrameStatsHud.cpp:120,123` | `Color{240,185,80,210}` / `Color{255,200,92,255}` | throttled border / fps amber | **file-scope constants** (HUD is always dark-styled) |
| `Button.cpp:68-70` | `Color{206,62,70,255}` / `Color{255,248,248,255}` | danger-button hover bg/fg | **file-scope constants** (fixed, theme-independent) |
| `Button.cpp:72` | `Color{245,250,255,255}` | active-button fg | **file-scope constant** |

Palette-vs-constant rule: **theme-dependent → `ThemePalette` slot defined once per palette in
`Theme.cpp`; theme-independent → named `constexpr` constant at the single use site.** The danger
*family* goes to the palette even where today's two palettes share a value, because that is exactly
the family most likely to diverge per theme later.

## B. Semantic booleans re-derived per frame

`dark_theme = (theme.bg.r < 128)` — a luminance guess from the background red channel — appears
**3×**: `LightboxView.cpp:1549`, `GalleryViewRender.cpp:286`, `GalleryViewRender.cpp:668`. Consumers:

- `LightboxView.cpp:1549` and `GalleryViewRender.cpp:668` feed **only** the danger pair → both move
  to palette slots; the derivation becomes dead and is deleted.
- `GalleryViewRender.cpp:286` feeds the selection alpha (`:291`) → becomes `selection_fill`.

After the moves, **no consumer remains**, so no `is_dark` field is needed on the palette — the
semantic boolean dissolves with its last consumer. (Recording the negative result: the "add
`theme.is_dark()`" instinct was unnecessary once the values were precomputed.)

## C. Other per-frame recomputations audited

- `with_alpha(` census: **32** sites. Only `GalleryViewRender.cpp:291` is theme-conditional (→ slot).
  `GalleryViewRender.cpp:246` (`pill_hov ? 235 : 200`) is hover-state driven — correctly per-frame.
  `Button.cpp:84` (`accent.with_alpha(120)`) is a static alpha — fine.
- `FrameStatsHud.cpp:121-122` re-declares `text_main` / `text_dim` literals **every frame** → hoist
  to file-scope `constexpr` (Class A rule; same fix as the amber constants).
- Checked and left alone: `theme_palette()` returns a static reference (no per-frame construction);
  `fonts.measure` sites are all state-dependent labels; `compute_image_screen_rect` runs once per
  render; `SDL_GetMouseState` sites were already unified (N1, `6d7015e`).
- Theme *state* conditionals (not colors) stay as they are: the settings toggle
  (`AppEvents.cpp:372`, `AppCallbacks.cpp:394`), the Sun/Moon icon (`TopBar.cpp:465`) and the menu
  checkmark (`TopBar.cpp:837`) — those select modes, not palette values.

---

## Execution plan

| Step | Content | Guard |
|---|---|---|
| 0 | `render_checksum`: add a gallery context-menu scene (right-click) so the gallery danger pair is covered | baseline capture, determinism |
| 1 | 7 palette slots (`danger_fg`, `danger_hover`, `danger_row_bg`, `danger_row_text`, `danger_row_text_hover`, `remove_hover`, `selection_fill`) in `Theme.hpp` + both palettes; rewire LightboxView, GalleryViewRender, TopBarRender; delete the 3 `dark_theme` derivations | pixel checksums across all views |
| 2 | File-scope constants: Button danger/active, FrameStatsHud text + amber, GalleryView heart | pixel checksums (HUD not in tool scenes — tests + smoke) |
| 3 | Docs: `ARCHITECTURE.md` theme bullet + this file's execution table | — |

Expected pixel results: every replaced value is pixel-identical except `TopBarRender.cpp:313`
(240,110,110 → 235,100,100 on the root-label hover tint), which no tool scene exercises — documented
in the commit.

---

## Execution

| Step | Commit | Content | Guard result |
|---|---|---|---|
| 0 | `be36913` | `render_checksum` gallery context-menu scene (scene 4; 19 scenes total) | deterministic; baseline `/tmp/rc_base.txt` captured |
| 1 | `3e09f7b` | 7 palette slots (`danger_fg`, `danger_hover`, `danger_row_bg`, `danger_row_text`, `danger_row_text_hover`, `remove_hover`, `selection_fill`); LightboxView / GalleryViewRender / TopBarRender rewired; all 3 `dark_theme` derivations deleted | **19/19 checksums identical**; 0 warnings; 23/23 tests; smoke 124 |
| 2 | `809358a` | Named constants: Button danger/active, FrameStatsHud text + throttled amber, GalleryView heart | **19/19 identical**; 0 warnings; 23/23; smoke 124 |
| 3 | (this commit) | Docs: `ARCHITECTURE.md` theme + render_checksum lines; this table | — |

### Lessons

- **The semantic boolean dissolved.** The instinct was to add `ThemePalette::is_dark()` to replace
  `theme.bg.r < 128`; once every consumer read a precomputed palette value, no consumer of the
  boolean remained, so no field was needed. Precompute the values and the conditional disappears.
- **Palette-vs-constant rule** (applied consistently): theme-dependent → `ThemePalette` slot defined
  once per palette in `Theme.cpp`; theme-independent → file-scope `constexpr` at the single use site.
  The danger family went to the palette even where both palettes share today's values, because that
  is the family most likely to diverge later.
- **One documented pixel change**: `TopBarRender.cpp:313` root-label hover unified from
  `Color{240,110,110,255}` to the shared `remove_hover` `Color{235,100,100,255}` (5-unit shift). No
  tool scene exercises that hover state, so no hash moved; recorded here deliberately.
- **`selection_fill` bought two things**: the theme ternary *and* the per-selected-card
  `accent.with_alpha(...)` recomputation — the precomputed palette Color is both correct and cheaper.
- Guard coverage note: hover-only states (remove-X hover, danger-row hover fill) are not exercised by
  any checksum scene; they were verified by value-identity of the slot assignments and by the tests.