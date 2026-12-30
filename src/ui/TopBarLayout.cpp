#include "ui/TopBar.hpp"
#include "ui/TopBarInternal.hpp"
#include "core/I18n.hpp"
#include "core/Utf8.hpp"
#include "core/Version.hpp"
#include "ui/FontManager.hpp"
#include "ui/Theme.hpp"

#include <algorithm>

namespace kujira {

void TopBar::layout_edit_more_popover() {
    const int pop_w = 412;
    const int pop_x = std::clamp(btn_edit_more_.bounds().x - 160, 10, std::max(10, window_w_ - pop_w - 14));
    const int pop_y = kMainHeight + kEditStripHeight + 4;
    const int sl_h = 28;
    int cy = pop_y + 10;

    Slider* adv_sliders[] = {
        &slider_exposure_, &slider_shadows_, &slider_highlights_,
        &slider_sharpen_, &slider_vignette_, &slider_straighten_,
    };
    for (Slider* s : adv_sliders) {
        s->set_visible(true);
        s->set_bounds(Rect{pop_x + 12, cy, pop_w - 24, sl_h});
        cy += sl_h + 4;
    }

    // 2x3 preset pills
    cy += 6;
    const int pill_gap = 6;
    const int pill_w = (pop_w - 24 - pill_gap * 2) / 3;
    const int pill_h = 28;
    for (int i = 0; i < 6; ++i) {
        int r = i / 3;
        int c = i % 3;
        btn_preset_[i].set_visible(true);
        btn_preset_[i].set_bounds(Rect{pop_x + 12 + c * (pill_w + pill_gap),
                                       cy + r * (pill_h + pill_gap), pill_w, pill_h});
    }
    cy += pill_h * 2 + pill_gap + 10;

    // Bottom transform & history row: Rot CCW, Rot CW, Flip, Undo, Redo, Reset
    const int bh = 28;
    int lx = pop_x + 12;
    auto place_pop_btn = [&](Button& b, int w, int sp) {
        b.set_visible(true);
        b.set_bounds(Rect{lx, cy, w, bh});
        lx += w + sp;
    };
    place_pop_btn(btn_rot_ccw_, bh, 4);
    place_pop_btn(btn_rot_cw_, bh, 6);

    const int gap = 4;
    const int rem = (pop_x + pop_w - 12) - lx;
    const int bw = std::max(54, (rem - gap * 3) / 4);
    place_pop_btn(btn_flip_h_, bw, gap);
    place_pop_btn(btn_undo_, bw, gap);
    place_pop_btn(btn_redo_, bw, gap);
    place_pop_btn(btn_reset_edit_, std::max(bw, (pop_x + pop_w - 12) - lx), 0);
    cy += bh + 12;

    edit_more_rect_ = Rect{pop_x, pop_y, pop_w, cy - pop_y};
}

void TopBar::layout_import_opts_popover() {
    const int pop_w = 340;
    const int pop_x = std::clamp(btn_imp_opts_.bounds().x - 100, 10, std::max(10, window_w_ - pop_w - 14));
    const int pop_y = kMainHeight + 4;
    const int pop_h = 166;
    import_opts_rect_ = Rect{pop_x, pop_y, pop_w, pop_h};

    imp_dest_btn_rect_ = Rect{pop_x + pop_w - 92, pop_y + 12, 80, 28};
    imp_sub_toggle_rect_ = Rect{pop_x + 10, pop_y + 52, pop_w - 20, 34};

    const int gap = 6;
    const int bw = (pop_w - 24 - gap * 2) / 3;
    for (int i = 0; i < 3; ++i) {
        imp_naming_rects_[i] = Rect{pop_x + 12 + i * (bw + gap), pop_y + 116, bw, 32};
    }
}

void TopBar::layout(int window_w, FontManager& fonts) {
    window_w_ = std::max(540, window_w);
    const int bh = 32;
    const int by = (kMainHeight - bh) / 2;
    const int gap = 8;

    // Reset mode-specific widget visibility
    mode_widgets_.set_visible(false);

    btn_fullscreen_.set_visible(true);
    btn_theme_.set_visible(true);
    btn_menu_.set_visible(true);
    btn_win_min_.set_visible(true);
    btn_win_max_.set_visible(true);
    btn_win_close_.set_visible(true);

    int lx = 14;
    int rx = window_w_ - 10;

    auto place_main_bar = [&](int level) {
        const bool c1 = (level >= 1);
        const bool c2 = (level >= 2);

        btn_back_.set_icon_only(c2);
        btn_device_import_.set_icon_only(c1);
        btn_sort_.set_icon_only(c1);
        btn_expand_folders_.set_icon_only(c1);
        btn_file_manager_.set_icon_only(c1 || mode_ == TopBarMode::GalleryRoot ||
                                        mode_ == TopBarMode::GallerySubdir);
        btn_strip_mode_.set_icon_only(c1);
        btn_sel_copy_.set_icon_only(c1);
        btn_sel_move_.set_icon_only(c1);
        btn_sel_fav_.set_icon_only(c1);
        btn_sel_trash_.set_icon_only(c1);
        btn_imp_opts_.set_icon_only(c1);
        btn_imp_go_.set_icon_only(c2);
        btn_edit_.set_icon_only(c1);
        btn_reader_flow_.set_icon_only(c1);
        btn_reader_margin_.set_icon_only(c1);

        slider_thumb_size_.set_visible(false);
        slider_reader_zoom_.set_visible(false);
        btn_device_import_.set_visible(false);
        btn_root_switcher_.set_visible(false);
        btn_add_folder_.set_visible(false);
        btn_back_.set_visible(false);

        // Left section
        lx = 14;
        whale_rect_ = Rect{lx, (kMainHeight - 26) / 2, 26, 26};
        lx += 34;

        if (mode_ == TopBarMode::GalleryRoot) {
            btn_root_switcher_.set_visible(true);
            int max_rw = c2 ? 145 : (c1 ? 185 : 220);
            int rw = std::min(max_rw, btn_root_switcher_.preferred_width(fonts, bh));
            btn_root_switcher_.set_bounds(Rect{lx, by, rw, bh});
            lx += rw + gap;

            btn_add_folder_.set_visible(true);
            btn_add_folder_.set_bounds(Rect{lx, by, bh, bh});
            lx += bh + gap;

            if (!devices_.empty()) {
                btn_device_import_.set_visible(true);
                int dw = c1 ? bh : std::min(190, btn_device_import_.preferred_width(fonts, bh));
                btn_device_import_.set_bounds(Rect{lx, by, dw, bh});
                lx += dw + gap;
            }
        } else {
            btn_back_.set_visible(true);
            int bw = btn_back_.preferred_width(fonts, bh);
            btn_back_.set_bounds(Rect{lx, by, bw, bh});
            lx += bw + (c1 ? 8 : 12);

            if (mode_ == TopBarMode::GallerySubdir && !devices_.empty()) {
                btn_device_import_.set_visible(true);
                int dw = c1 ? bh : std::min(190, btn_device_import_.preferred_width(fonts, bh));
                btn_device_import_.set_bounds(Rect{lx, by, dw, bh});
                lx += dw + gap;
            }
        }

        // Persistent Right cluster: Window controls (Min / Max / Close) | App controls (Menu, Theme, Fullscreen)
        rx = window_w_ - 10;
        auto place_right = [&](Widget& w, int width, int space) {
            rx -= width;
            w.set_visible(true);
            w.set_bounds(Rect{rx, by, width, bh});
            rx -= space;
        };
        auto place_right_btn = [&](Button& b, int space) {
            place_right(b, b.preferred_width(fonts, bh), space);
        };

        place_right(btn_win_close_, bh, 4);
        place_right(btn_win_max_, bh, 4);
        place_right(btn_win_min_, bh, 8);
        win_sep_x_ = rx;
        rx -= 9;
        place_right(btn_menu_, bh, gap);
        place_right(btn_theme_, bh, gap);
        place_right(btn_fullscreen_, bh, gap);

        // Mode-specific right controls
        if (mode_ == TopBarMode::GalleryRoot || mode_ == TopBarMode::GallerySubdir) {
            if (!file_manager_mode_ && !c2) {
                int sw = c1 ? 104 : std::clamp(window_w_ / 5, 125, 205);
                place_right(slider_thumb_size_, sw, gap);
            }

            // Compact 64x64 File-Manager mode toggle (icon-only in main gallery)
            btn_file_manager_.set_label(tr("btn.file_manager", "Icons"));
            place_right(btn_file_manager_, bh, gap);
            place_right_btn(btn_sort_dir_, 4);
            place_right_btn(btn_sort_, gap);
            place_right_btn(btn_expand_folders_, gap);

            if (gallery_has_images_ || mode_ == TopBarMode::GallerySubdir) {
                place_right_btn(btn_strip_mode_, gap);
            }
        } else if (mode_ == TopBarMode::GallerySelect) {
            place_right_btn(btn_sel_trash_, 6);
            place_right_btn(btn_sel_fav_, 6);
            place_right_btn(btn_sel_move_, 6);
            place_right_btn(btn_sel_copy_, gap);
            place_right_btn(btn_imp_none_, 4);
            place_right_btn(btn_imp_all_, 4);
            btn_file_manager_.set_label(tr("btn.file_manager", "Icons"));
            place_right_btn(btn_file_manager_, gap);
        } else if (mode_ == TopBarMode::Import) {
            int go_w = c2 ? bh : std::max(108, btn_imp_go_.preferred_width(fonts, bh));
            place_right(btn_imp_go_, go_w, gap);
            place_right_btn(btn_imp_opts_, gap);
            btn_file_manager_.set_label(tr("btn.file_manager", "Icons"));
            place_right_btn(btn_file_manager_, gap);
            place_right_btn(btn_imp_none_, 4);
            place_right_btn(btn_imp_all_, 4);
            place_right_btn(btn_imp_new_, gap);
        } else if (mode_ == TopBarMode::Lightbox) {
            place_right_btn(btn_fit_, gap);
            place_right_btn(btn_edit_, gap);
            place_right(btn_info_, bh, 4);
            place_right(btn_fav_, bh, gap);
        } else if (mode_ == TopBarMode::StripReader) {
            place_right_btn(btn_dim_plus_, 4);
            place_right_btn(btn_dim_minus_, gap);

            if (!c2) {
                int zw = c1 ? 96 : std::clamp(window_w_ / 7, 115, 170);
                place_right(slider_reader_zoom_, zw, gap);
            }

            place_right_btn(btn_reader_margin_, 6);
            place_right_btn(btn_reader_flow_, gap);

            if (has_prev_chapter_ || has_next_chapter_) {
                btn_next_chapter_.set_enabled(has_next_chapter_);
                place_right_btn(btn_next_chapter_, 4);
                btn_prev_chapter_.set_enabled(has_prev_chapter_);
                place_right_btn(btn_prev_chapter_, gap);
            }
        }
    };

    // Preserve comfortable empty drag space in the middle of the bar (and room for titles).
    const int needed_gap = (mode_ == TopBarMode::GalleryRoot) ? 112 : 196;
    compact_level_ = 0;
    place_main_bar(0);
    if (rx - lx < needed_gap) {
        compact_level_ = 1;
        place_main_bar(1);
    }
    if (rx - lx < needed_gap) {
        compact_level_ = 2;
        place_main_bar(2);
    }

    if ((mode_ == TopBarMode::GalleryRoot || mode_ == TopBarMode::GallerySubdir ||
         mode_ == TopBarMode::GallerySelect) &&
        filter_open_) {
        const int fy = kMainHeight + 5;
        const int fh = kFilterStripHeight - 10;
        int pills_w = 0;
        int pw[4]{};
        for (int i = 0; i < 4; ++i) {
            pw[i] = btn_filter_kind_[i].preferred_width(fonts, fh);
            pills_w += pw[i] + 4;
        }
        const int fw = std::clamp(window_w_ - pills_w - 130, 180, 340);
        const int total_w = fw + 10 + pills_w;
        const int fx = std::max(14, (window_w_ - total_w - 64) / 2);
        filter_box_rect_ = Rect{fx, fy, fw, fh};
        btn_filter_clear_.set_visible(true);
        btn_filter_clear_.set_bounds(Rect{fx + fw - fh, fy + 2, fh - 4, fh - 4});

        int px = fx + fw + 10;
        for (int i = 0; i < 4; ++i) {
            btn_filter_kind_[i].set_visible(true);
            btn_filter_kind_[i].set_bounds(Rect{px, fy, pw[i], fh});
            px += pw[i] + 4;
        }
    } else {
        filter_box_rect_ = Rect{};
    }

    title_rect_ = Rect{lx, 0, std::max(0, rx - lx), kMainHeight};

    // Edit sub-bar (clean basic tools in bar + "More v" for next-level PhotoEngine dropdown)
    if (mode_ == TopBarMode::Lightbox && edit_open_) {
        const int ey = kMainHeight + (kEditStripHeight - 30) / 2;
        const int eh = 30;
        int erx = window_w_ - 14;
        auto place_edit_btn = [&](Button& b, int space) {
            int w = b.preferred_width(fonts, eh);
            erx -= w;
            b.set_visible(true);
            b.set_bounds(Rect{erx, ey, w, eh});
            erx -= space;
        };

        place_edit_btn(btn_save_copy_, 6);
        place_edit_btn(btn_compare_, 6);
        if (btn_crop_aspect_.visible()) {
            place_edit_btn(btn_crop_aspect_, 4);
        }
        place_edit_btn(btn_crop_, 6);
        place_edit_btn(btn_edit_more_, 6);
        place_edit_btn(btn_auto_enhance_, 10);

        int avail = std::max(220, erx - 14);
        int sw = std::clamp((avail - 24) / 4, 80, 185);
        int elx = 14;
        Slider* basic_sliders[] = {
            &slider_brightness_, &slider_contrast_, &slider_saturation_, &slider_warmth_,
        };
        for (Slider* s : basic_sliders) {
            s->set_visible(true);
            s->set_bounds(Rect{elx, ey, sw, eh});
            elx += sw + 8;
        }
    } else {
        edit_bar_widgets_.set_visible(false);
    }

    if (edit_more_open_) {
        layout_edit_more_popover();
    } else {
        edit_more_widgets_.set_visible(false);
    }

    if (root_dropdown_.open) rebuild_dropdown_rows();
    if (hamburger_.open) rebuild_menu_rows();
    if (import_opts_.open) layout_import_opts_popover();
}

} // namespace kujira
