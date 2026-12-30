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

namespace {
void stepper_rects(const Rect& row_rect, Rect& minus_r, Rect& val_r, Rect& plus_r) noexcept {
    const int btn_s = std::max(20, row_rect.h - 10);
    const int py = row_rect.y + (row_rect.h - btn_s) / 2;
    plus_r = Rect{row_rect.x + row_rect.w - btn_s - 6, py, btn_s, btn_s};
    val_r = Rect{plus_r.x - 44, py, 40, btn_s};
    minus_r = Rect{val_r.x - btn_s - 4, py, btn_s, btn_s};
}
} // namespace

int menu_stepper_hit(const MenuItemRow& row, int x, int y) noexcept {
    if (!row.stepper) return 0;
    Rect minus_r, val_r, plus_r;
    stepper_rects(row.rect, minus_r, val_r, plus_r);
    if (minus_r.contains(x, y)) return -1;
    if (plus_r.contains(x, y)) return +1;
    return 0;
}

void draw_menu(SDL_Renderer* r, const Rect& panel, const std::vector<MenuItemRow>& rows,
               int hover_index, const ThemePalette& theme, FontManager& fonts,
               MenuStyle style) {
    ui_draw::draw_panel(r, panel, 9, theme.topbar_bg, theme.card_border,
                        style == MenuStyle::Context ? 115 : 105);

    const bool is_dropdown = (style == MenuStyle::Dropdown);

    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        if (row.separator_before) {
            int sy = row.rect.y - 5;
            ui_draw::fill_rect(r, Rect{panel.x + 10, sy, panel.w - 20, 1},
                               theme.topbar_border);
        }

        const bool hovered = (static_cast<int>(i) == hover_index);
        if (hovered) {
            Color hbg = row.danger
                            ? (is_dropdown ? theme.danger_row_bg : theme.danger_hover)
                            : theme.button_hover;
            ui_draw::fill_rounded_rect(r, row.rect, 6, hbg);
        } else if (row.active) {
            ui_draw::fill_rounded_rect(r, row.rect, 6, theme.button_active.with_alpha(90));
        }

        Color fg = theme.text;
        if (row.danger) {
            fg = is_dropdown
                     ? (hovered ? theme.danger_row_text_hover : theme.danger_row_text)
                     : theme.danger_fg;
        } else if (row.accent_text || row.active) {
            fg = theme.accent;
        }

        int tx = row.rect.x + 10;
        if (is_dropdown) {
            if (row.icon != IconKind::None) {
                Rect ibox{row.rect.x + 8, row.rect.y + (row.rect.h - 14) / 2, 14, 14};
                vector_icons::draw(r, row.icon, ibox, fg);
                tx = row.rect.x + 28;
            }
        } else {
            Color icon_c = row.danger
                               ? theme.danger_fg
                               : (row.icon == IconKind::HeartFilled ? theme.accent : theme.text_muted);
            if (row.icon != IconKind::None) {
                Rect ibox{row.rect.x + 10, row.rect.y + (row.rect.h - 15) / 2, 15, 15};
                vector_icons::draw(r, row.icon, ibox, icon_c);
            }
            tx = row.rect.x + 34;
        }

        const int right_pad = row.stepper ? 104 : (row.toggle ? 56 : (is_dropdown ? 8 : 10));
        const int max_w = (row.rect.x + row.rect.w) - tx - right_pad;
        int tw = 0, th = 0;
        fonts.measure(row.label, 14, tw, th);
        fonts.draw_text_ellipsized(r, row.label, tx,
                                   row.rect.y + (row.rect.h - th) / 2, max_w, 14, fg);

        if (row.stepper) {
            Rect minus_r, val_r, plus_r;
            stepper_rects(row.rect, minus_r, val_r, plus_r);
            ui_draw::fill_rounded_rect(r, minus_r, 5, theme.button_bg);
            ui_draw::draw_rounded_rect(r, minus_r, 5, theme.card_border);
            ui_draw::draw_text_centered(r, fonts, "-", minus_r, 14, theme.text, -1);

            ui_draw::draw_text_centered(r, fonts, row.value_text, val_r, 13, theme.accent);

            ui_draw::fill_rounded_rect(r, plus_r, 5, theme.button_bg);
            ui_draw::draw_rounded_rect(r, plus_r, 5, theme.card_border);
            ui_draw::draw_text_centered(r, fonts, "+", plus_r, 14, theme.text, -1);
        } else if (row.toggle) {
            const int sw = 36, sh = 18;
            Rect pill{row.rect.x + row.rect.w - sw - 10, row.rect.y + (row.rect.h - sh) / 2,
                      sw, sh};
            ui_draw::draw_toggle_switch(r, pill, row.checked, theme);
        }
    }
}

} // namespace kujira::ui