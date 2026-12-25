#include "ui/TopBar.hpp"
#include "ui/TopBarInternal.hpp"
#include "core/I18n.hpp"
#include "core/Utf8.hpp"
#include "core/Version.hpp"
#include "index/Importer.hpp"
#include "media/PhotoEngine.hpp"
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
    btn_rot_ccw_.set_visible(true);
    btn_rot_ccw_.set_bounds(Rect{lx, cy, bh, bh});
    lx += bh + 4;

    btn_rot_cw_.set_visible(true);
    btn_rot_cw_.set_bounds(Rect{lx, cy, bh, bh});
    lx += bh + 6;

    const int gap = 4;
    const int rem = (pop_x + pop_w - 12) - lx;
    const int bw = std::max(54, (rem - gap * 3) / 4);

    btn_flip_h_.set_visible(true);
    btn_flip_h_.set_bounds(Rect{lx, cy, bw, bh});
    lx += bw + gap;

    btn_undo_.set_visible(true);
    btn_undo_.set_bounds(Rect{lx, cy, bw, bh});
    lx += bw + gap;

    btn_redo_.set_visible(true);
    btn_redo_.set_bounds(Rect{lx, cy, bw, bh});
    lx += bw + gap;

    btn_reset_edit_.set_visible(true);
    btn_reset_edit_.set_bounds(Rect{lx, cy, std::max(bw, (pop_x + pop_w - 12) - lx), bh});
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
    btn_back_.set_visible(false);
    btn_root_switcher_.set_visible(false);
    btn_add_folder_.set_visible(false);
    btn_device_import_.set_visible(false);
    btn_sort_.set_visible(false);
    btn_sort_dir_.set_visible(false);
    btn_expand_folders_.set_visible(false);
    btn_file_manager_.set_visible(false);
    btn_strip_mode_.set_visible(false);
    slider_thumb_size_.set_visible(false);

    btn_imp_new_.set_visible(false);
    btn_imp_all_.set_visible(false);
    btn_imp_none_.set_visible(false);
    btn_imp_opts_.set_visible(false);
    btn_imp_go_.set_visible(false);

    btn_fav_.set_visible(false);
    btn_info_.set_visible(false);
    btn_edit_.set_visible(false);
    btn_fit_.set_visible(false);

    btn_sel_copy_.set_visible(false);
    btn_sel_move_.set_visible(false);
    btn_sel_fav_.set_visible(false);
    btn_sel_trash_.set_visible(false);
    btn_filter_clear_.set_visible(false);
    for (int i = 0; i < 4; ++i) btn_filter_kind_[i].set_visible(false);

    btn_prev_chapter_.set_visible(false);
    btn_next_chapter_.set_visible(false);
    btn_reader_flow_.set_visible(false);
    btn_reader_margin_.set_visible(false);
    slider_reader_zoom_.set_visible(false);
    btn_dim_minus_.set_visible(false);
    btn_dim_plus_.set_visible(false);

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

        rx -= bh;
        btn_win_close_.set_bounds(Rect{rx, by, bh, bh});
        rx -= 4;

        rx -= bh;
        btn_win_max_.set_bounds(Rect{rx, by, bh, bh});
        rx -= 4;

        rx -= bh;
        btn_win_min_.set_bounds(Rect{rx, by, bh, bh});
        rx -= 8;

        win_sep_x_ = rx;
        rx -= 9;

        rx -= bh;
        btn_menu_.set_bounds(Rect{rx, by, bh, bh});
        rx -= gap;

        rx -= bh;
        btn_theme_.set_bounds(Rect{rx, by, bh, bh});
        rx -= gap;

        rx -= bh;
        btn_fullscreen_.set_bounds(Rect{rx, by, bh, bh});
        rx -= gap;

        // Mode-specific right controls
        if (mode_ == TopBarMode::GalleryRoot || mode_ == TopBarMode::GallerySubdir) {
            if (!file_manager_mode_ && !c2) {
                int sw = c1 ? 104 : std::clamp(window_w_ / 5, 125, 205);
                rx -= sw;
                slider_thumb_size_.set_visible(true);
                slider_thumb_size_.set_bounds(Rect{rx, by, sw, bh});
                rx -= gap;
            }

            // Compact 64x64 File-Manager mode toggle (icon-only in main gallery)
            btn_file_manager_.set_label(tr("btn.file_manager", "Icons"));
            rx -= bh;
            btn_file_manager_.set_visible(true);
            btn_file_manager_.set_bounds(Rect{rx, by, bh, bh});
            rx -= gap;

            int dir_w = btn_sort_dir_.preferred_width(fonts, bh);
            rx -= dir_w;
            btn_sort_dir_.set_visible(true);
            btn_sort_dir_.set_bounds(Rect{rx, by, dir_w, bh});
            rx -= 4;

            int sort_w = btn_sort_.preferred_width(fonts, bh);
            rx -= sort_w;
            btn_sort_.set_visible(true);
            btn_sort_.set_bounds(Rect{rx, by, sort_w, bh});
            rx -= gap;

            int exp_w = btn_expand_folders_.preferred_width(fonts, bh);
            rx -= exp_w;
            btn_expand_folders_.set_visible(true);
            btn_expand_folders_.set_bounds(Rect{rx, by, exp_w, bh});
            rx -= gap;

            if (gallery_has_images_ || mode_ == TopBarMode::GallerySubdir) {
                int strip_w = btn_strip_mode_.preferred_width(fonts, bh);
                rx -= strip_w;
                btn_strip_mode_.set_visible(true);
                btn_strip_mode_.set_bounds(Rect{rx, by, strip_w, bh});
                rx -= gap;
            }
        } else if (mode_ == TopBarMode::GallerySelect) {
            int trw = btn_sel_trash_.preferred_width(fonts, bh);
            rx -= trw;
            btn_sel_trash_.set_visible(true);
            btn_sel_trash_.set_bounds(Rect{rx, by, trw, bh});
            rx -= 6;

            int fw = btn_sel_fav_.preferred_width(fonts, bh);
            rx -= fw;
            btn_sel_fav_.set_visible(true);
            btn_sel_fav_.set_bounds(Rect{rx, by, fw, bh});
            rx -= 6;

            int mw = btn_sel_move_.preferred_width(fonts, bh);
            rx -= mw;
            btn_sel_move_.set_visible(true);
            btn_sel_move_.set_bounds(Rect{rx, by, mw, bh});
            rx -= 6;

            int cw = btn_sel_copy_.preferred_width(fonts, bh);
            rx -= cw;
            btn_sel_copy_.set_visible(true);
            btn_sel_copy_.set_bounds(Rect{rx, by, cw, bh});
            rx -= gap;

            int nw = btn_imp_none_.preferred_width(fonts, bh);
            rx -= nw;
            btn_imp_none_.set_visible(true);
            btn_imp_none_.set_bounds(Rect{rx, by, nw, bh});
            rx -= 4;

            int aw = btn_imp_all_.preferred_width(fonts, bh);
            rx -= aw;
            btn_imp_all_.set_visible(true);
            btn_imp_all_.set_bounds(Rect{rx, by, aw, bh});
            rx -= 4;

            btn_file_manager_.set_label(tr("btn.file_manager", "Icons"));
            int fmw = btn_file_manager_.preferred_width(fonts, bh);
            rx -= fmw;
            btn_file_manager_.set_visible(true);
            btn_file_manager_.set_bounds(Rect{rx, by, fmw, bh});
            rx -= gap;
        } else if (mode_ == TopBarMode::Import) {
            int go_w = c2 ? bh : std::max(108, btn_imp_go_.preferred_width(fonts, bh));
            rx -= go_w;
            btn_imp_go_.set_visible(true);
            btn_imp_go_.set_bounds(Rect{rx, by, go_w, bh});
            rx -= gap;

            int ow = btn_imp_opts_.preferred_width(fonts, bh);
            rx -= ow;
            btn_imp_opts_.set_visible(true);
            btn_imp_opts_.set_bounds(Rect{rx, by, ow, bh});
            rx -= gap;

            btn_file_manager_.set_label(tr("btn.file_manager", "Icons"));
            int fmw = btn_file_manager_.preferred_width(fonts, bh);
            rx -= fmw;
            btn_file_manager_.set_visible(true);
            btn_file_manager_.set_bounds(Rect{rx, by, fmw, bh});
            rx -= gap;

            int nw = btn_imp_none_.preferred_width(fonts, bh);
            rx -= nw;
            btn_imp_none_.set_visible(true);
            btn_imp_none_.set_bounds(Rect{rx, by, nw, bh});
            rx -= 4;

            int aw = btn_imp_all_.preferred_width(fonts, bh);
            rx -= aw;
            btn_imp_all_.set_visible(true);
            btn_imp_all_.set_bounds(Rect{rx, by, aw, bh});
            rx -= 4;

            int new_w = btn_imp_new_.preferred_width(fonts, bh);
            rx -= new_w;
            btn_imp_new_.set_visible(true);
            btn_imp_new_.set_bounds(Rect{rx, by, new_w, bh});
            rx -= gap;
        } else if (mode_ == TopBarMode::Lightbox) {
            int fit_w = btn_fit_.preferred_width(fonts, bh);
            rx -= fit_w;
            btn_fit_.set_visible(true);
            btn_fit_.set_bounds(Rect{rx, by, fit_w, bh});
            rx -= gap;

            int edit_w = btn_edit_.preferred_width(fonts, bh);
            rx -= edit_w;
            btn_edit_.set_visible(true);
            btn_edit_.set_bounds(Rect{rx, by, edit_w, bh});
            rx -= gap;

            rx -= bh;
            btn_info_.set_visible(true);
            btn_info_.set_bounds(Rect{rx, by, bh, bh});
            rx -= 4;

            rx -= bh;
            btn_fav_.set_visible(true);
            btn_fav_.set_bounds(Rect{rx, by, bh, bh});
            rx -= gap;
        } else if (mode_ == TopBarMode::StripReader) {
            int dp_w = btn_dim_plus_.preferred_width(fonts, bh);
            rx -= dp_w;
            btn_dim_plus_.set_visible(true);
            btn_dim_plus_.set_bounds(Rect{rx, by, dp_w, bh});
            rx -= 4;

            int dm_w = btn_dim_minus_.preferred_width(fonts, bh);
            rx -= dm_w;
            btn_dim_minus_.set_visible(true);
            btn_dim_minus_.set_bounds(Rect{rx, by, dm_w, bh});
            rx -= gap;

            if (!c2) {
                int zw = c1 ? 96 : std::clamp(window_w_ / 7, 115, 170);
                rx -= zw;
                slider_reader_zoom_.set_visible(true);
                slider_reader_zoom_.set_bounds(Rect{rx, by, zw, bh});
                rx -= gap;
            }

            int mw = btn_reader_margin_.preferred_width(fonts, bh);
            rx -= mw;
            btn_reader_margin_.set_visible(true);
            btn_reader_margin_.set_bounds(Rect{rx, by, mw, bh});
            rx -= 6;

            int fw = btn_reader_flow_.preferred_width(fonts, bh);
            rx -= fw;
            btn_reader_flow_.set_visible(true);
            btn_reader_flow_.set_bounds(Rect{rx, by, fw, bh});
            rx -= gap;

            if (has_prev_chapter_ || has_next_chapter_) {
                int ncw = btn_next_chapter_.preferred_width(fonts, bh);
                rx -= ncw;
                btn_next_chapter_.set_visible(true);
                btn_next_chapter_.set_enabled(has_next_chapter_);
                btn_next_chapter_.set_bounds(Rect{rx, by, ncw, bh});
                rx -= 4;

                int pcw = btn_prev_chapter_.preferred_width(fonts, bh);
                rx -= pcw;
                btn_prev_chapter_.set_visible(true);
                btn_prev_chapter_.set_enabled(has_prev_chapter_);
                btn_prev_chapter_.set_bounds(Rect{rx, by, pcw, bh});
                rx -= gap;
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

        int save_w = btn_save_copy_.preferred_width(fonts, eh);
        erx -= save_w;
        btn_save_copy_.set_visible(true);
        btn_save_copy_.set_bounds(Rect{erx, ey, save_w, eh});
        erx -= 6;

        int cmp_w = btn_compare_.preferred_width(fonts, eh);
        erx -= cmp_w;
        btn_compare_.set_visible(true);
        btn_compare_.set_bounds(Rect{erx, ey, cmp_w, eh});
        erx -= 6;

        if (btn_crop_aspect_.visible()) {
            int aw = btn_crop_aspect_.preferred_width(fonts, eh);
            erx -= aw;
            btn_crop_aspect_.set_bounds(Rect{erx, ey, aw, eh});
            erx -= 4;
        }

        int crop_w = btn_crop_.preferred_width(fonts, eh);
        erx -= crop_w;
        btn_crop_.set_visible(true);
        btn_crop_.set_bounds(Rect{erx, ey, crop_w, eh});
        erx -= 6;

        int more_w = btn_edit_more_.preferred_width(fonts, eh);
        erx -= more_w;
        btn_edit_more_.set_visible(true);
        btn_edit_more_.set_bounds(Rect{erx, ey, more_w, eh});
        erx -= 6;

        int auto_w = btn_auto_enhance_.preferred_width(fonts, eh);
        erx -= auto_w;
        btn_auto_enhance_.set_visible(true);
        btn_auto_enhance_.set_bounds(Rect{erx, ey, auto_w, eh});
        erx -= 10;

        int avail = std::max(220, erx - 14);
        int sw = std::clamp((avail - 24) / 4, 80, 185);
        int elx = 14;
        slider_brightness_.set_visible(true);
        slider_brightness_.set_bounds(Rect{elx, ey, sw, eh});
        elx += sw + 8;

        slider_contrast_.set_visible(true);
        slider_contrast_.set_bounds(Rect{elx, ey, sw, eh});
        elx += sw + 8;

        slider_saturation_.set_visible(true);
        slider_saturation_.set_bounds(Rect{elx, ey, sw, eh});
        elx += sw + 8;

        slider_warmth_.set_visible(true);
        slider_warmth_.set_bounds(Rect{elx, ey, sw, eh});
    } else {
        slider_brightness_.set_visible(false);
        slider_contrast_.set_visible(false);
        slider_saturation_.set_visible(false);
        slider_warmth_.set_visible(false);
        btn_auto_enhance_.set_visible(false);
        btn_edit_more_.set_visible(false);
        btn_crop_.set_visible(false);
        btn_crop_aspect_.set_visible(false);
        btn_compare_.set_visible(false);
        btn_save_copy_.set_visible(false);
    }

    if (edit_more_open_) {
        layout_edit_more_popover();
    } else {
        slider_exposure_.set_visible(false);
        slider_shadows_.set_visible(false);
        slider_highlights_.set_visible(false);
        slider_sharpen_.set_visible(false);
        slider_vignette_.set_visible(false);
        slider_straighten_.set_visible(false);
        for (int i = 0; i < 6; ++i) btn_preset_[i].set_visible(false);
        btn_rot_ccw_.set_visible(false);
        btn_rot_cw_.set_visible(false);
        btn_flip_h_.set_visible(false);
        btn_undo_.set_visible(false);
        btn_redo_.set_visible(false);
        btn_reset_edit_.set_visible(false);
    }

    if (dropdown_open_) rebuild_dropdown_rows();
    if (menu_open_) rebuild_menu_rows();
    if (import_opts_open_) layout_import_opts_popover();
}

} // namespace kujira
