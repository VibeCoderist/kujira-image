#include "ui/MenuModel.hpp"

#include "ui/FontManager.hpp"
#include "ui/Theme.hpp"
#include "ui/VectorIcons.hpp"

#include <algorithm>

namespace kujira::ui {

Rect layout_menu(std::vector<MenuItemRow>& rows, int anchor_x, int anchor_y,
                 int menu_w, const Rect& viewport) {
    const int pad_y = 6;
    const int row_h = 32;
    const int row_gap = 2;
    const int sep_extra = 9;

    int total_h = pad_y * 2;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].separator_before) total_h += sep_extra;
        total_h += row_h;
        if (i + 1 < rows.size()) total_h += row_gap;
    }

    int x = anchor_x;
    int y = anchor_y;
    if (x + menu_w > viewport.x + viewport.w - 8) x = anchor_x - menu_w;
    if (y + total_h > viewport.y + viewport.h - 8) y = anchor_y - total_h;
    x = std::clamp(x, viewport.x + 8, std::max(viewport.x + 8, viewport.x + viewport.w - menu_w - 8));
    y = std::clamp(y, viewport.y + 8, std::max(viewport.y + 8, viewport.y + viewport.h - total_h - 8));

    Rect panel{x, y, menu_w, total_h};
    int cy = y + pad_y;
    for (auto& row : rows) {
        if (row.separator_before) cy += sep_extra;
        row.rect = Rect{x + 6, cy, menu_w - 12, row_h};
        cy += row_h + row_gap;
    }
    return panel;
}

int menu_hit_index(const std::vector<MenuItemRow>& rows, int x, int y) {
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].rect.contains(x, y)) return static_cast<int>(i);
    }
    return -1;
}

void draw_menu(SDL_Renderer* r, const Rect& panel, std::vector<MenuItemRow>& rows,
               int hover_index, const ThemePalette& theme, FontManager& fonts) {
    ui_draw::fill_rounded_rect(
        r, Rect{panel.x + 2, panel.y + 4, panel.w, panel.h}, 9, Color{0, 0, 0, 115});
    ui_draw::fill_rounded_rect(r, panel, 9, theme.topbar_bg);
    ui_draw::draw_rounded_rect(r, panel, 9, theme.card_border);

    const Color& danger_fg = theme.danger_fg;
    const Color& danger_hover = theme.danger_hover;

    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        if (row.separator_before) {
            int sy = row.rect.y - 5;
            ui_draw::fill_rect(r, Rect{panel.x + 10, sy, panel.w - 20, 1},
                               theme.topbar_border);
        }

        const bool hovered = (static_cast<int>(i) == hover_index);
        if (hovered) {
            ui_draw::fill_rounded_rect(r, row.rect, 6,
                                       row.danger ? danger_hover : theme.button_hover);
        }

        Color fg = row.danger ? danger_fg : theme.text;
        Color icon_c = row.danger
                           ? danger_fg
                           : (row.icon == IconKind::HeartFilled ? theme.accent : theme.text_muted);
        if (row.icon != IconKind::None) {
            Rect ibox{row.rect.x + 10, row.rect.y + (row.rect.h - 15) / 2, 15, 15};
            vector_icons::draw(r, row.icon, ibox, icon_c);
        }

        int tx = row.rect.x + 34;
        int max_w = (row.rect.x + row.rect.w) - tx - 10;
        int tw = 0, th = 0;
        fonts.measure(row.label, 14, tw, th);
        fonts.draw_text_ellipsized(r, row.label, tx,
                                   row.rect.y + (row.rect.h - th) / 2, max_w, 14, fg);
    }
}

} // namespace kujira::ui