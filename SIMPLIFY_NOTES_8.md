# SIMPLIFY_NOTES_8.md — GUI-layer uplift, still homebrewed (round 8)

Question: where could a **better GUI layer** simplify and clean up the code, *while keeping our own
widgets* (no Dear ImGui / Qt / external framework)? The constraint is not nostalgia — the hand-rolled
layer is what makes the pixel-checksum guard, the zero-dependency build, the theme control and the
tiny binary possible, and rounds 6–7 (palette semantics, precompute) sit directly on top of it. So
"better GUI layer" here means **internal uplift**: move the GUI concerns that currently leak into the
views back into `src/ui/`.

---

## 1. What the layer already does well

`src/ui/` is 5,743 LOC. The assets that are working:

- **`ui_draw` primitives** (`Theme.hpp/.cpp`, 390 LOC) — rounded rects, circles, aspect fit/cover,
  autoscroll indicator; one vocabulary for every surface.
- **`ThemePalette`** — now with the round-6 semantic slots (danger family, `remove_hover`,
  `selection_fill`), defined once per palette.
- **`FontManager`** — measure memoization (`measure_cache_`), TTF lifecycle.
- **`Widget` base** (`Widget.hpp`, 44 LOC) — bounds/visible/enabled/hovered/pressed,
  `wants_hand_cursor()`, event/render virtuals; `Button` (182), `ScrollBar` (166), `Slider` (199)
  derive from it.
- **Shared UI state precedents** — `AutoScrollState` (used by Gallery + StripReader), `TouchTracker`,
  `MouseState` (N1), `FrameStatsHud`, `VectorIcons` (round-7 mask cache).

These are the seeds. The problem is what *doesn't* go through them.

## 2. Where the GUI layer leaks into the views

### L1 — Menu row models ×3 and row loops ×8 (the biggest leak)

- `GalleryView.hpp:212` and `LightboxView.hpp:199` declare **two structs with the same name and the
  same fields** (`action`, `label`, `icon`, `danger`, `separator_before`, `rect`) differing only in
  the action enum type. Their context-menu render blocks were byte-identical in the danger coloring
  (round 6: `GalleryViewRender.cpp:675-676` == `LightboxView.cpp:1556-1557`).
- `TopBar.hpp` adds three more row types: `MenuActionRow` (:240, id-based variant with
  `is_toggle`/`toggle_on`), `DropdownRow` (:231), `LangSubRow` (:249) — the latter two are
  legitimately TopBar-specific (root list, language codes).
- Row loops: **8** — `TopBarRender.cpp:195/430/465/495`, `GalleryViewRender.cpp:681`,
  `LightboxView.cpp:860` (geometry)/`:903` (hover)/`:1558` (render). Each carries its own
  hover-index state (`menu_hover_row_`, `ctx_hover_`, `dropdown_hover_remove_`,
  `root_ctx_hover_part_`).

### L2 — Pointer/drag state machines hand-rolled per widget and view

Press/drag site counts: `GalleryViewEvents.cpp` **62** (marquee + pan/zoom), `TopBarEvents.cpp` 10,
`StripReaderView.cpp` 17, `ScrollBar.cpp` 10, `Slider.cpp` 10, `LightboxView.cpp` 4, `Button.cpp` 5.
`ScrollBar.hpp:38-39` and `Slider.hpp:43` each own a private `dragging_` (+ `drag_grab_offset_`) —
the same grab-and-track logic twice, with no shared capture semantics. The `Widget` base exposes
`hovered()/pressed()` but no router, so views bypass it with raw bools.

### L3 — Cursor policy resolved per view, then sequenced in App

`wants_hand_cursor()` exists as a `Widget` virtual *and* per view (`TopBarEvents.cpp:518/549`,
Gallery, Lightbox, StripReader); `App.cpp:719-726` then resolves the hand cursor by checking the four
views in order, and `App.cpp:442` applies it. This is exactly the round-5 parked item #8
(`ui::cursor_for(view_state_, hover_hits)`) — it belongs to the GUI layer, not to App.

### L4 — Popover geometry and placement hand-rolled everywhere

`LightboxView.cpp:852-866` computes menu metrics inline (`menu_w = 268`, `row_h = 32`,
`sep_extra = 9`, a `total_h` loop); Gallery does the same; TopBar maintains **four** independent
rects (`menu_rect_`, `lang_submenu_rect_`, `reader_submenu_rect_`, `root_ctx_rect_`) with manual
`contains()` chains (`TopBarEvents.cpp:271-429`). No shared place/clamp-to-viewport helper, no shared
row metrics.

### L5 — The `Widget` base is thin and bypassed

Views hold raw interaction bools instead of deriving from `Widget`. Either the base grows into the
home for L2 (a pointer router) or the widget/view split stays honest — but today it is neither: the
base exists, three widgets use it, and nobody else does.

### L6 — TopBar rows rebuilt per state change

`rebuild_menu_rows()` is called from six state-change sites (`TopBar.cpp:174/329/529/576/624/635`)
and `add()` (:799) hand-builds rows imperatively. A declarative menu spec (id, label, icon, danger,
checked, enabled, separator) built once per state change would replace the imperative rebuilds and
feeds G1 directly. (This is the concrete shape of the parked B3 item.)

### L7 — Keyboard navigation for menus is partial

Context menus are hover-driven only (`ctx_hover_`, `menu_hover_row_`); `TopBarEvents.cpp:77-93`
handles Return/arrows for one path, Gallery/Strip remap numpad keys for scrolling. A shared menu
model could add arrow/Enter navigation generically — a feature the homebrew layer is missing, not
just cleaning up.

## 3. Candidate abstractions (ranked)

| # | Abstraction | Absorbs | Effort | Risk | Guard |
|---|---|---|---|---|---|
| **G1** | `ui/MenuModel.hpp` + `ui/MenuRender.cpp` (+ `MenuInput`): one row model `{id, label, icon, danger, separator_before, checked, rect}`, one renderer, one hover/click router, optional arrow nav | L1, L4 (menu metrics), L6, L7 | high | medium | **all three surfaces are in the 19-scene tool**: topbar scene7 (hamburger), gallery scene4 (ctx), lightbox scene4 (ctx) → pixel-identical migration provable |
| **G2** | `ui/PointerState.hpp`: hover/press/drag/capture state machine + router | L2, L5 | medium-high | medium (marquee stays view-owned) | checksums + ScrollBar/Slider behaviour tests |
| **G3** | `ui/CursorPolicy` / `ui::cursor_for(...)`: resolve hand cursor from ordered per-view hover hits; App.cpp:719-726 collapses to one call | L3 (= round-5 #8) | **low** | low | unit CHECKs (cursor not visible under the dummy driver) |
| **G4** | `ui/PopoverLayout`: shared row metrics + clamp-to-viewport placement; G1 consumes it; TopBar's four rects and the views' `ctx_rect_` adopt it | L4 | low | low (clamp math moves verbatim) | checksums (placement is pixel-exact if verbatim) |
| **G5** | Label/text helper (measure+draw+ellipsis bundle) | — | low | low | parked: `draw_text_ellipsized` already exists and the 50 measure sites are cached (round 7 P2) |

**G1 migration order:** Gallery + Lightbox context menus first (their row models are identical today
and their renders are byte-identical in the danger path — the cleanest possible first cut), then
TopBar's hamburger via the id-based action path, then (optionally) the submenus; `DropdownRow` /
`LangSubRow` stay TopBar-specific unless they ever converge.

## 4. Sequencing

G3 (cheap, independent, closes a parked item) → G4 (cheap, feeds G1) → G1 (the big one, fully
guarded) → G2 (medium; do it after G1 so the menu input router doesn't get rewritten twice) →
G5 and the rest parked.

## 5. Shortlist

1. **G3** cursor policy — one commit, closes round-5 #8.
2. **G4** popover layout — one commit, verbatim clamp math.
3. **G1** menu model + renderer + input — the structural win; migrate gallery/lightbox ctx first.
4. **G2** pointer state — after G1.
5. Parked: G5 label helper, submenu/dropdown convergence, generic arrow-key menu nav (feature, in G1's scope).

---

## Execution

| # | Commit | Content | Guard result |
|---|---|---|---|
| G3 | `c603899` | `ui/CursorPolicy.hpp` — `cursor_for` first-hit priority; App's sequential chain becomes one call; `test_cursor_policy` (25 groups) | 19/19 identical; 0 warnings; 25/25; smoke 124 |
| G1+G4 | `a369ff7` | `ui/MenuModel.{hpp,cpp}` — `MenuItemRow` + `layout_menu` + `menu_hit_index` + `draw_menu`; GalleryView & LightboxView migrated (row structs, geometry blocks, hover/click loops, render bodies); **G4 folded in** (the clamp math is only consumed by the menu layout); `test_menu_layout` (26 groups) | 19/19 identical (render body moved verbatim); 0 warnings; 26/26; smoke 124 |
| G2 | `b87ced0` | `ui/PointerState.hpp` — ScrollBar & Slider adopt one hover/drag/capture state machine; write-only `Slider::pressed_` dropped; `test_pointer_drag` drives both widgets + the struct (27 groups) | 19/19 identical; 0 warnings; 27/27; smoke 124 |
| L5 | `5d9587c` | `PointerState` gains press semantics (`pressed` + `press()`/`release_press()`); Button adopts `pointer_` and answers its own `wants_hand_cursor()`; `Widget` sheds `hovered_`/`pressed_` and the default cursor policy — `wants_hand_cursor()` is now pure virtual; `test_pointer_drag` grows press/release checks + a Button click drive (27 groups, same file) | 19/19 identical; 0 warnings; 27/27; smoke 124 |
| L6 | `c96cb06` | `MenuItemRow` gains `toggle`/`checked`; TopBar's `MenuActionRow` deleted — hamburger + reader-submenu rows share the model, all three input loops resolve via `ui::menu_hit_index`; TopBar keeps its own renderer/layout (toggle pills, accent device rows, 34px rows, 105-alpha shadow) | 19/19 identical (topbar scene7 covers the open menu); 0 warnings; 27/27; smoke 124 |
| Docs | (this commit) | `ARCHITECTURE.md`: ui section bullets (MenuModel incl. TopBar sharing, CursorPolicy/PointerState incl. Button), tree line, 27 test groups; this table | — |

### Lessons

- **Identical duplicates are the best migration candidates.** The two context menus were byte-identical
  in render and geometry except `menu_w` (248 vs 268), so G1's first cut was pure verbatim movement —
  provable pixel-for-pixel by the checksum tool. When two implementations match exactly, unify first
  and parameterize later.
- **Fold the helper into its only consumer.** G4's popover placement existed only to serve the menu
  layout; a standalone `PopoverLayout` would have been a throwaway module. The shortlist sequencing
  (G4 before G1) was wrong in practice — recording it so the next round trusts the merge.
- **The build catches namespace placement.** `MenuItemRow` lives at `kujira::`, not `kujira::ui::`; the
  `ui::MenuItemRow` spellings in three places failed loudly. Keep the model at the layer namespace the
  views already use.
- **Adoption passes surface dead state.** `Slider::pressed_` was written but never read — the shared
  state machine made it visible and it was dropped.
- **Still open (documented, not done):** full `draw_menu` adoption for the TopBar hamburger needs a
  metrics/decoration parameter (toggle pills vs icons, 34px vs 32px rows, shadow alpha) — the model and
  hit resolver are shared, the renderers are not; keyboard navigation for menus (L7) is now cheap to add
  on the shared model. Everything else from the shortlist is parked.
- **Unify the model, not the renderer.** The hamburger's row decoration differs structurally from the
  view menu, so parameterizing `draw_menu` would have been machinery, not cleanup. The stable shared part
  is the row model + hit resolver; the renderer parameterization is explicitly the later step.
- **Assert the post-state, not just the pre-state.** The L6 migration script asserted its anchors but
  defined the replacement header without applying it — the build caught the missing substitution. Keep
  the build inside the loop; anchors prove you edited the right place, the build proves you edited it all.
- **Pure virtual beats a default in the widget base.** With all three widgets answering from their own
  pointer state, `Widget::wants_hand_cursor()` as a pure virtual removes the base's guess and forces every
  new widget to state its policy.

### Guard coverage note

All three menu surfaces are inside the 19-scene tool (topbar scene7 hamburger, gallery scene4 context
menu, lightbox scene4 context menu), so G1's migration is pixel-provable; the drag machines are covered
by `test_pointer_drag` rather than checksums (the scenes carry no pointer input).