#pragma once

#include "core/Types.hpp"
#include "ui/VectorIcons.hpp"

#include <SDL2/SDL.h>
#include <string>
#include <vector>

namespace kujira {

class FontManager;
struct ThemePalette;

// One row of a floating context menu, shared by every view. The action id is
// the owning view's enum cast to int; the view maps it back on click.
struct MenuItemRow {
    int action = 0;
    std::string label;
    IconKind icon = IconKind::None;
    bool danger = false;
    bool separator_before = false;
    bool toggle = false;      // row renders as a toggle switch (TopBar menus); views leave it false
    bool checked = false;     // toggle state when toggle is true
    bool stepper = false;     // row renders [- value +] stepper controls on the right
    std::string value_text;   // displayed value when stepper is true
    bool accent_text = false; // renders label in theme.accent (e.g. device import rows)
    bool active = false;      // renders active row highlight & checkmark when no toggle
    Rect rect{};
};

namespace ui {

enum class MenuStyle {
    Context,  // View context menus (reserved icon column + danger_fg/danger_hover)
    Dropdown, // TopBar popovers (compact left margin, toggle switches, danger_row_*)
};

// Places the menu at (anchor_x, anchor_y) inside `viewport` — flip left/up near
// the edges, then clamp — fills each row's rect and returns the panel rect.
// `menu_w` is the panel width chosen by the owning view.
Rect layout_menu(std::vector<MenuItemRow>& rows, int anchor_x, int anchor_y,
                 int menu_w, const Rect& viewport);

// First row whose rect contains (x, y), or -1.
int menu_hit_index(const std::vector<MenuItemRow>& rows, int x, int y);

// For stepper rows: returns -1 for [-], +1 for [+], or 0 if outside both buttons.
int menu_stepper_hit(const MenuItemRow& row, int x, int y) noexcept;

// Renders shadow, panel and rows; hover/danger/separator styling comes from
// the palette (the round-6 semantic slots).
void draw_menu(SDL_Renderer* r, const Rect& panel, const std::vector<MenuItemRow>& rows,
               int hover_index, const ThemePalette& theme, FontManager& fonts,
               MenuStyle style = MenuStyle::Context);

} // namespace ui

} // namespace kujira