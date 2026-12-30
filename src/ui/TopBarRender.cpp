#include "ui/TopBar.hpp"
#include "ui/TopBarInternal.hpp"
#include "core/I18n.hpp"
#include "core/Utf8.hpp"
#include "core/Version.hpp"
#include "ui/FontManager.hpp"
#include "ui/MenuModel.hpp"
#include "ui/Theme.hpp"

#include <algorithm>

namespace kujira {

void TopBar::render(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    draw_main_bar(r, theme, fonts);
    draw_import_progress(r, theme);
    draw_filter_bar(r, theme, fonts);
    draw_edit_bar(r, theme, fonts);
    draw_root_dropdown(r, theme, fonts);
    draw_edit_more_popover(r, theme, fonts);
    draw_import_opts_popover(r, theme, fonts);
    draw_hamburger_menu(r, theme, fonts);
}

void TopBar::draw_main_bar(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    // Main bar background
    ui_draw::fill_rect(r, Rect{0, 0, window_w_, kMainHeight}, theme.topbar_bg);
    ui_draw::fill_rect(r, Rect{0, kMainHeight - 1, window_w_, 1}, theme.topbar_border);

    // Subtle whale fluke brand mark (with hover highlight)
    if (whale_hovered_ && !dropdown_open()) {
        Rect hbox{whale_rect_.x - 4, whale_rect_.y - 4, whale_rect_.w + 8, whale_rect_.h + 8};
        ui_draw::fill_rounded_rect(r, hbox, 7, theme.button_hover);
    }
    vector_icons::draw(r, IconKind::WhaleFluke, whale_rect_,
                       (whale_hovered_ && !dropdown_open()) ? theme.accent_hover : theme.accent);

    // Title & subtitle
    if (title_rect_.w > 30) {
        int tx = title_rect_.x;
        if (!title_.empty()) {
            int tw = 0, th = 0;
            fonts.measure(title_, 16, tw, th);
            int max_tw = subtitle_.empty() ? title_rect_.w : std::max(40, title_rect_.w - 110);
            fonts.draw_text_ellipsized(r, title_, tx, (kMainHeight - th) / 2, max_tw, 16,
                                       theme.text);
            tx += std::min(tw, max_tw) + 10;
        }
        if (!subtitle_.empty() && tx + 24 < title_rect_.x + title_rect_.w) {
            int sw = 0, sh = 0;
            fonts.measure(subtitle_, 13, sw, sh);
            fonts.draw_text_ellipsized(r, subtitle_, tx, (kMainHeight - sh) / 2 + 1,
                                       title_rect_.x + title_rect_.w - tx, 13, theme.text_muted);
        }
    }

    // Main bar controls
    if (win_sep_x_ > 0) {
        ui_draw::fill_rect(r, Rect{win_sep_x_, (kMainHeight - 20) / 2, 1, 20}, theme.topbar_border);
    }
    main_bar_widgets_.render(r, theme, fonts);
}

void TopBar::draw_import_progress(SDL_Renderer* r, const ThemePalette& theme) {
    // Thick, clearly visible progress bar along bottom of top bar (import copy or live streaming scan)
    if (mode_ == TopBarMode::Import && importing_ && import_prog_total_ > 0) {
        const int bar_h = 8;
        const int bar_y = kMainHeight - bar_h;
        double frac = std::clamp(static_cast<double>(import_prog_done_) /
                                     static_cast<double>(import_prog_total_),
                                 0.0, 1.0);
        ui_draw::fill_rect(r, Rect{0, bar_y, window_w_, bar_h}, theme.slider_track);
        int fill_w = std::max(6, static_cast<int>(window_w_ * frac));
        ui_draw::fill_rect(r, Rect{0, bar_y, fill_w, bar_h}, theme.accent);
        ui_draw::fill_rect(r, Rect{0, bar_y, fill_w, 2}, theme.accent_hover);
    } else if (mode_ == TopBarMode::Import && import_scanning_) {
        const int bar_h = 8;
        const int bar_y = kMainHeight - bar_h;
        ui_draw::fill_rect(r, Rect{0, bar_y, window_w_, bar_h}, theme.slider_track);
        const int seg_w = std::max(120, window_w_ / 4);
        double cycle = std::fmod(import_anim_time_ * 0.65, 1.0);
        int seg_x = static_cast<int>((window_w_ + seg_w) * cycle) - seg_w;
        int x0 = std::max(0, seg_x);
        int x1 = std::min(window_w_, seg_x + seg_w);
        if (x1 > x0) {
            ui_draw::fill_rect(r, Rect{x0, bar_y, x1 - x0, bar_h}, theme.accent);
            ui_draw::fill_rect(r, Rect{x0, bar_y, x1 - x0, 2}, theme.accent_hover);
        }
    }
}

void TopBar::draw_filter_bar(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    // Inline Search / Filter sub-bar (shown on Ctrl+F or Menu -> Search)
    if ((mode_ == TopBarMode::GalleryRoot || mode_ == TopBarMode::GallerySubdir ||
         mode_ == TopBarMode::GallerySelect) &&
        filter_open_) {
        ui_draw::fill_rect(r, Rect{0, kMainHeight, window_w_, kFilterStripHeight}, theme.topbar_bg);
        ui_draw::fill_rect(r, Rect{0, kMainHeight + kFilterStripHeight - 1, window_w_, 1},
                           theme.topbar_border);

        ui_draw::fill_rounded_rect(r, filter_box_rect_, 7, theme.card_bg);
        ui_draw::draw_rounded_rect(r, filter_box_rect_, 7, theme.accent);

        int tx = filter_box_rect_.x + 12;
        int max_tw = std::max(40, filter_box_rect_.w - 44);
        if (filter_query_.empty()) {
            const std::string ph = tr("filter.placeholder", "Type to filter by name or date...");
            int pw = 0, phh = 0;
            fonts.measure(ph, 14, pw, phh);
            fonts.draw_text_ellipsized(r, ph, tx, filter_box_rect_.y + (filter_box_rect_.h - phh) / 2,
                                       max_tw, 14, theme.text_muted);
        } else {
            int qw = 0, qh = 0;
            fonts.measure(filter_query_, 14, qw, qh);
            int ty = filter_box_rect_.y + (filter_box_rect_.h - qh) / 2;
            fonts.draw_text_ellipsized(r, filter_query_, tx, ty, max_tw, 14, theme.text);
            int cx = std::min(tx + qw + 2, filter_box_rect_.x + filter_box_rect_.w - 34);
            ui_draw::fill_rect(r, Rect{cx, ty + 1, 2, std::max(12, qh - 2)}, theme.accent);
        }
        filter_widgets_.render(r, theme, fonts);

        int count_x = btn_filter_kind_[3].bounds().x + btn_filter_kind_[3].bounds().w + 10;
        std::string cnt = std::to_string(filter_shown_) + " / " + std::to_string(filter_total_);
        int cw = 0, ch = 0;
        fonts.measure(cnt, 13, cw, ch);
        fonts.draw_text(r, cnt, count_x,
                        filter_box_rect_.y + (filter_box_rect_.h - ch) / 2, 13, theme.text_muted);
    }
}

void TopBar::draw_edit_bar(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    // Edit sub-bar
    if (mode_ == TopBarMode::Lightbox && edit_open_) {
        ui_draw::fill_rect(r, Rect{0, kMainHeight, window_w_, kEditStripHeight}, theme.topbar_bg);
        ui_draw::fill_rect(r, Rect{0, kMainHeight + kEditStripHeight - 1, window_w_, 1},
                           theme.topbar_border);

        edit_bar_widgets_.render(r, theme, fonts);
    }
}

void TopBar::draw_root_dropdown(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    // Floating Popover 1: Root Switcher Dropdown
    if (root_dropdown_.open) {
        ui_draw::draw_panel(r, dropdown_rect_, 9, theme.topbar_bg, theme.card_border, 95);

        for (size_t i = 0; i < root_dropdown_.rows.size(); ++i) {
            const auto& row = root_dropdown_.rows[i];
            const bool is_hover = (static_cast<int>(i) == root_dropdown_.hover_row);
            const bool is_selected = (row.root_index == active_root_index_ &&
                                      !(roots_.size() == 1 && row.root_index == -1));

            if (is_hover) {
                ui_draw::fill_rounded_rect(r, row.row_rect, 6, theme.button_hover);
            } else if (is_selected) {
                ui_draw::fill_rounded_rect(r, row.row_rect, 6, theme.button_active.with_alpha(95));
            }

            Color tc = (row.root_index == -2) ? theme.accent : theme.text;
            int tx = row.row_rect.x + 10;
            if (row.root_index == -3) {
                vector_icons::draw(r, IconKind::HeartFilled,
                                   Rect{tx, row.row_rect.y + 10, 14, 14}, Color{236, 98, 122, 255});
                tx += 20;
            }
            int tw = 0, th = 0;
            fonts.measure(row.label, 14, tw, th);
            int right_pad = 10;
            std::string temp_badge;
            int badge_w = 0, badge_h = 0;
            if (row.is_temp) {
                temp_badge = tr("folder.temp_badge", "Temp");
                fonts.measure(temp_badge, 11, badge_w, badge_h);
                right_pad = badge_w + 22;
            } else if (row.removable) {
                right_pad = 34;
            }
            int max_w = std::max(24, (row.row_rect.x + row.row_rect.w) - tx - right_pad);
            fonts.draw_text_ellipsized(r, row.label, tx,
                                       row.row_rect.y + (row.row_rect.h - th) / 2, max_w, 14, tc);

            if (row.is_temp) {
                const int pw = badge_w + 12;
                const int ph = 18;
                Rect pill{row.row_rect.x + row.row_rect.w - pw - 6,
                          row.row_rect.y + (row.row_rect.h - ph) / 2, pw, ph};
                ui_draw::fill_rounded_rect(r, pill, 5, theme.accent.with_alpha(40));
                ui_draw::draw_rounded_rect(r, pill, 5, theme.accent.with_alpha(150));
                fonts.draw_text(r, temp_badge, pill.x + 6, pill.y + (ph - badge_h) / 2, 11,
                                theme.accent);
            } else if (row.removable) {
                Color xc = (is_hover && root_dropdown_.hover_remove) ? theme.remove_hover
                                                                : theme.text_muted;
                vector_icons::draw(r, IconKind::Reset,
                                   Rect{row.remove_rect.x + 5, row.remove_rect.y + 5, 14, 14}, xc);
            }
        }

        if (root_ctx_.open) {
            ui_draw::draw_panel(r, root_ctx_rect_, 8, theme.topbar_bg, theme.accent.with_alpha(160), 115);

            // Row 1: Numeric Scan Depth control (0..10)
            const std::string depth_lbl = tr("ctx.scan_depth", "Scan depth");
            int dlw = 0, dlh = 0;
            fonts.measure(depth_lbl, 13, dlw, dlh);
            int dl_max = std::max(40, root_ctx_minus_rect_.x - (root_ctx_depth_row_rect_.x + 10) - 6);
            fonts.draw_text_ellipsized(
                r, depth_lbl, root_ctx_depth_row_rect_.x + 10,
                root_ctx_depth_row_rect_.y + (root_ctx_depth_row_rect_.h - dlh) / 2,
                dl_max, 13, theme.text);

            const bool can_dec = (root_ctx_.depth > kMinScanDepth);
            const bool can_inc = (root_ctx_.depth < kMaxScanDepth);
            ui_draw::fill_rounded_rect(
                r, root_ctx_minus_rect_, 5,
                (can_dec && root_ctx_.hover_part == 1) ? theme.button_hover : theme.button_bg);
            ui_draw::draw_rounded_rect(r, root_ctx_minus_rect_, 5, theme.topbar_border);
            ui_draw::draw_text_centered(r, fonts, "-", root_ctx_minus_rect_, 14,
                                        can_dec ? theme.text : theme.text_muted.with_alpha(110), -1);

            ui_draw::fill_rounded_rect(r, root_ctx_val_rect_, 5, theme.bg);
            ui_draw::draw_rounded_rect(
                r, root_ctx_val_rect_, 5,
                (root_ctx_.editing || root_ctx_.hover_part == 2) ? theme.accent : theme.topbar_border);
            const std::string val_txt =
                root_ctx_.editing ? (root_ctx_.edit_buf + "|") : std::to_string(root_ctx_.depth);
            ui_draw::draw_text_centered(r, fonts, val_txt, root_ctx_val_rect_, 13,
                                        root_ctx_.editing ? theme.accent : theme.text);

            ui_draw::fill_rounded_rect(
                r, root_ctx_plus_rect_, 5,
                (can_inc && root_ctx_.hover_part == 3) ? theme.button_hover : theme.button_bg);
            ui_draw::draw_rounded_rect(r, root_ctx_plus_rect_, 5, theme.topbar_border);
            ui_draw::draw_text_centered(r, fonts, "+", root_ctx_plus_rect_, 14,
                                        can_inc ? theme.text : theme.text_muted.with_alpha(110), -1);

            // Hairline divider
            const int sep_y = root_ctx_depth_row_rect_.y + root_ctx_depth_row_rect_.h + 3;
            ui_draw::fill_rect(r, Rect{root_ctx_rect_.x + 10, sep_y, root_ctx_rect_.w - 20, 1},
                               theme.topbar_border);

            // Row 2: Add to Folder List (temp) or Remove from List (saved)
            if (root_ctx_.hover_part == 4) {
                Color hbg = root_ctx_.is_temp ? theme.button_hover : Color{195, 68, 68, 55};
                ui_draw::fill_rounded_rect(r, root_ctx_item_rect_, 6, hbg);
            }
            const std::string lbl = root_ctx_.is_temp
                                        ? tr("ctx.add_to_folders", "Add to Folder List")
                                        : tr("ctx.remove_from_list", "Remove from List");
            const Color lcol = root_ctx_.is_temp
                                   ? theme.accent
                                   : (root_ctx_.hover_part == 4 ? theme.remove_hover : theme.text);
            int lw = 0, lh = 0;
            fonts.measure(lbl, 13, lw, lh);
            fonts.draw_text_ellipsized(r, lbl, root_ctx_item_rect_.x + 10,
                                       root_ctx_item_rect_.y + (root_ctx_item_rect_.h - lh) / 2,
                                       root_ctx_item_rect_.w - 16, 13, lcol);
        }
    }
}

void TopBar::draw_edit_more_popover(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    // Floating Popover 2: PhotoEngine "More v" Advanced Editing Dropdown
    if (edit_more_open_) {
        ui_draw::draw_panel(r, edit_more_rect_, 10, theme.topbar_bg, theme.card_border, 110);

        edit_more_widgets_.render(r, theme, fonts);
    }
}

void TopBar::draw_import_opts_popover(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    // Floating Popover 3: Import Options Dropdown
    if (import_opts_.open) {
        ui_draw::draw_panel(r, import_opts_rect_, 10, theme.topbar_bg, theme.card_border, 110);

        // Destination folder row
        std::string dest_name = import_dest_dir_.filename().empty()
                                    ? path_generic_utf8(import_dest_dir_)
                                    : path_filename_utf8(import_dest_dir_);
        std::string dest_label = tr_fmt("import.to", dest_name);
        fonts.draw_text_ellipsized(r, dest_label, import_opts_rect_.x + 14,
                                   import_opts_rect_.y + 18,
                                   import_opts_rect_.w - 114, 14, theme.text);

        ui_draw::fill_rounded_rect(r, imp_dest_btn_rect_, 6,
                                   import_opts_.hover == 0 ? theme.button_hover : theme.button_bg);
        ui_draw::draw_rounded_rect(r, imp_dest_btn_rect_, 6, theme.card_border);
        ui_draw::draw_text_centered(r, fonts, tr("btn.change"), imp_dest_btn_rect_, 13, theme.text);

        // Organize into subfolders tick box row
        if (import_opts_.hover == 1) {
            ui_draw::fill_rounded_rect(r, imp_sub_toggle_rect_, 6, theme.button_hover);
        }
        Rect chk{imp_sub_toggle_rect_.x + 6, imp_sub_toggle_rect_.y + 7, 20, 20};
        ui_draw::draw_checkbox(r, chk, 5, import_use_subfolders_, Color{}, theme.text_muted, theme);
        fonts.draw_text(r, tr("import.organize_subfolders"), chk.x + 28,
                        imp_sub_toggle_rect_.y + 9, 14, theme.text);

        // Naming convention pills (or direct note when unchecked)
        if (import_use_subfolders_) {
            fonts.draw_text(r, tr("import.folder_naming"), import_opts_rect_.x + 14,
                            import_opts_rect_.y + 94, 12, theme.text_muted);
            static const char* kLabels[3] = {"YYYY-MM-DD", "YYYY-MM", "YYYY/Y-M-D"};
            static const ImportNaming kModes[3] = {
                ImportNaming::YearMonthDay, ImportNaming::YearMonth, ImportNaming::YearSlashYMD
            };
            for (int i = 0; i < 3; ++i) {
                bool sel = (import_naming_ == kModes[i]);
                bool hov = (import_opts_.hover == 2 + i);
                Color bg = sel ? theme.accent : (hov ? theme.button_hover : theme.button_bg);
                Color fg = sel ? theme.text_on_accent : theme.text;
                ui_draw::fill_rounded_rect(r, imp_naming_rects_[i], 6, bg);
                ui_draw::draw_text_centered(r, fonts, kLabels[i], imp_naming_rects_[i], 12, fg);
            }
        } else {
            fonts.draw_text_ellipsized(r, tr("import.direct_note"),
                                       import_opts_rect_.x + 14, import_opts_rect_.y + 114,
                                       import_opts_rect_.w - 28, 12, theme.text_muted);
        }
    }
}

void TopBar::draw_hamburger_menu(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    // Floating Popover 4: Hamburger Menu
    if (hamburger_.open) {
        ui::draw_menu(r, menu_rect_, hamburger_.rows, hamburger_.hover_row, theme, fonts,
                      ui::MenuStyle::Dropdown);

        // Language Sub-Menu anchored cleanly to the left of the Hamburger Menu
        if (lang_submenu_.open) {
            ui_draw::draw_panel(r, lang_submenu_rect_, 9, theme.topbar_bg, theme.card_border, 110);

            for (size_t i = 0; i < lang_submenu_.rows.size(); ++i) {
                const auto& lr = lang_submenu_.rows[i];
                const bool lhov = (static_cast<int>(i) == lang_submenu_.hover);
                if (lhov) {
                    ui_draw::fill_rounded_rect(r, lr.rect, 6, theme.button_hover);
                } else if (lr.active) {
                    ui_draw::fill_rounded_rect(r, lr.rect, 6, theme.button_active.with_alpha(90));
                }
                if (lr.active) {
                    vector_icons::draw(r, IconKind::Save,
                                       Rect{lr.rect.x + 8, lr.rect.y + 9, 14, 14}, theme.accent);
                }
                int lw = 0, lh = 0;
                fonts.measure(lr.name, 14, lw, lh);
                fonts.draw_text_ellipsized(r, lr.name, lr.rect.x + 28,
                                           lr.rect.y + (lr.rect.h - lh) / 2,
                                           lr.rect.w - 36, 14,
                                           lr.active ? theme.accent : theme.text);
            }
        }

        // Comic & Scroll Sub-Menu anchored cleanly to the left of the Hamburger Menu
        if (reader_submenu_.open) {
            ui::draw_menu(r, reader_submenu_rect_, reader_submenu_.rows, reader_submenu_.hover,
                          theme, fonts, ui::MenuStyle::Dropdown);
        }
    }

    // Hover hint bubbles (whale icon version info OR any icon-only / compressed top-bar button)
    if (!dropdown_open()) {
        auto draw_hint_bubble = [&](const Rect& anchor, const std::string& tip_text) {
            if (tip_text.empty() || anchor.w <= 0) return;
            int vw = 0, vh = 0;
            fonts.measure(tip_text, 13, vw, vh);
            const int pad_x = 12;
            const int pad_y = 7;
            const int bw = vw + pad_x * 2;
            const int bh = vh + pad_y * 2;
            const int target_cx = anchor.x + anchor.w / 2;
            const int bx = std::clamp(target_cx - bw / 2, 8, std::max(8, window_w_ - bw - 8));
            const int by = kMainHeight + 6;
            Rect bubble{bx, by, bw, bh};

            ui_draw::draw_panel(r, bubble, 8, theme.topbar_bg, theme.card_border, 105, 2, 3);

            const int cx = std::clamp(target_cx, bx + 10, bx + bw - 10);
            ui_draw::set_color(r, theme.topbar_bg);
            for (int dy = 0; dy < 5; ++dy) {
                SDL_RenderDrawLine(r, cx - dy, by - 5 + dy, cx + dy, by - 5 + dy);
            }
            ui_draw::set_color(r, theme.card_border);
            SDL_RenderDrawLine(r, cx, by - 5, cx - 5, by);
            SDL_RenderDrawLine(r, cx, by - 5, cx + 5, by);

            fonts.draw_text(r, tip_text, bx + pad_x, by + pad_y, 13, theme.text);
        };

        if (whale_hovered_ && whale_rect_.w > 0) {
            draw_hint_bubble(whale_rect_, std::string("Kujira Image v") + kVersionString);
        } else {
            for (const Widget* w : main_bar_widgets_.widgets()) {
                const auto* b = dynamic_cast<const Button*>(w);
                if (!b || !b->visible() || !b->hovering()) continue;
                // Show hint bubble for icon-only buttons (either permanently icon-only or dynamically compressed)
                if (b->icon_only() || b->label().empty()) {
                    std::string tip = b->effective_tooltip();
                    if (!tip.empty()) {
                        draw_hint_bubble(b->bounds(), tip);
                        break;
                    }
                }
            }
        }
    }
}
} // namespace kujira
