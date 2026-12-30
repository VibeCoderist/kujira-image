#include "ui/TopBar.hpp"
#include "platform/PlatformDevices.hpp"
#include "ui/TopBarState.hpp"
#include "core/I18n.hpp"
#include "core/Utf8.hpp"
#include "core/Version.hpp"
#include "ui/FontManager.hpp"
#include "ui/MenuModel.hpp"
#include "ui/Theme.hpp"

#include <algorithm>
#include "ui/TopBarInternal.hpp"


namespace kujira {


TopBar::TopBar()
    : btn_back_("Back", IconKind::Back),
      btn_root_switcher_("All Folders", IconKind::Folder),
      btn_add_folder_("", IconKind::Plus),
      btn_device_import_("Import", IconKind::Camera),
      btn_sort_("Name", IconKind::Sort),
      btn_sort_dir_("A-Z", IconKind::None),
      btn_expand_folders_("Split", IconKind::GridMode),
      btn_file_manager_("Icons", IconKind::CompactGrid),
      btn_strip_mode_("Strip", IconKind::StripMode),
      slider_thumb_size_(110.0f, 400.0f, 220.0f, "Size"),
      btn_fullscreen_("", IconKind::Fullscreen),
      btn_theme_("", IconKind::Sun),
      btn_menu_("", IconKind::Settings),
      btn_win_min_("", IconKind::WinMinimize),
      btn_win_max_("", IconKind::WinMaximize),
      btn_win_close_("", IconKind::WinClose),
      btn_imp_new_("New", IconKind::None),
      btn_imp_all_("All", IconKind::None),
      btn_imp_none_("None", IconKind::None),
      btn_imp_opts_("Options v", IconKind::Folder),
      btn_imp_go_("Import", IconKind::Camera),
      btn_fav_("", IconKind::Heart),
      btn_info_("", IconKind::Info),
      btn_edit_("Edit", IconKind::Edit),
      btn_fit_("Fit", IconKind::None),
      slider_brightness_(-100.0f, 100.0f, 0.0f, "Bright"),
      slider_contrast_(-100.0f, 100.0f, 0.0f, "Contrast"),
      slider_saturation_(-100.0f, 100.0f, 0.0f, "Sat"),
      slider_warmth_(-100.0f, 100.0f, 0.0f, "Warm"),
      btn_auto_enhance_("Auto", IconKind::Sparkles),
      btn_edit_more_("More v", IconKind::None),
      btn_crop_("Crop", IconKind::Crop),
      btn_crop_aspect_("Free", IconKind::None),
      btn_compare_("Compare", IconKind::None),
      btn_save_copy_("Save Copy", IconKind::Save),
      slider_exposure_(-2.0f, 2.0f, 0.0f, "Exposure"),
      slider_shadows_(-100.0f, 100.0f, 0.0f, "Shadows"),
      slider_highlights_(-100.0f, 100.0f, 0.0f, "Highl."),
      slider_sharpen_(0.0f, 100.0f, 0.0f, "Sharpen"),
      slider_vignette_(0.0f, 100.0f, 0.0f, "Vignette"),
      slider_straighten_(-15.0f, 15.0f, 0.0f, "Level"),
      btn_rot_ccw_("", IconKind::RotateCCW),
      btn_rot_cw_("", IconKind::RotateCW),
      btn_flip_h_("Flip", IconKind::FlipH),
      btn_undo_("Undo", IconKind::None),
      btn_redo_("Redo", IconKind::None),
      btn_reset_edit_("Reset", IconKind::Reset),
      btn_sel_copy_("Copy to...", IconKind::Copy),
      btn_sel_move_("Move to...", IconKind::Move),
      btn_sel_fav_("Favorite", IconKind::Heart),
      btn_sel_trash_("Trash", IconKind::Trash),
      btn_filter_clear_("", IconKind::Reset),
      btn_filter_kind_{
          Button("All", IconKind::None),
          Button("Photos", IconKind::None),
          Button("Videos", IconKind::Play),
          Button("Favorites", IconKind::Heart),
      },
      btn_prev_chapter_("< Ch", IconKind::None),
      btn_next_chapter_("Ch >", IconKind::None),
      btn_reader_flow_("Vertical", IconKind::None),
      btn_reader_margin_("Gap: 4px", IconKind::None),
      slider_reader_zoom_(0.4f, 2.5f, 1.0f, "Zoom"),
      btn_dim_minus_("Light-", IconKind::None),
      btn_dim_plus_("Light+", IconKind::None) {
    btn_save_copy_.set_primary(true);
    btn_imp_go_.set_primary(true);
    btn_device_import_.set_primary(true);
    btn_win_close_.set_danger_hover(true);

    slider_brightness_.set_show_value(true);
    slider_contrast_.set_show_value(true);
    slider_saturation_.set_show_value(true);
    slider_warmth_.set_show_value(true);

    slider_exposure_.set_show_value(true);
    slider_shadows_.set_show_value(true);
    slider_highlights_.set_show_value(true);
    slider_sharpen_.set_show_value(true);
    slider_vignette_.set_show_value(true);
    slider_straighten_.set_show_value(true);

    for (int i = 0; i < 6; ++i) {
        btn_preset_[i].set_label(tr("preset." + std::to_string(i),
                                    preset_name(static_cast<PhotoPreset>(i))));
    }

    mode_widgets_ = {
        &btn_back_, &btn_root_switcher_, &btn_add_folder_, &btn_device_import_,
        &btn_sort_, &btn_sort_dir_, &btn_expand_folders_, &btn_file_manager_,
        &btn_strip_mode_, &slider_thumb_size_,
        &btn_imp_new_, &btn_imp_all_, &btn_imp_none_, &btn_imp_opts_, &btn_imp_go_,
        &btn_fav_, &btn_info_, &btn_edit_, &btn_fit_,
        &btn_sel_copy_, &btn_sel_move_, &btn_sel_fav_, &btn_sel_trash_,
        &btn_filter_clear_, &btn_filter_kind_[0], &btn_filter_kind_[1],
        &btn_filter_kind_[2], &btn_filter_kind_[3],
        &btn_prev_chapter_, &btn_next_chapter_, &btn_reader_flow_, &btn_reader_margin_,
        &slider_reader_zoom_, &btn_dim_minus_, &btn_dim_plus_,
    };
    main_bar_widgets_ = {
        &btn_back_, &btn_root_switcher_, &btn_add_folder_, &btn_device_import_,
        &btn_sort_, &btn_sort_dir_, &btn_expand_folders_, &btn_file_manager_,
        &btn_strip_mode_, &slider_thumb_size_,
        &btn_imp_new_, &btn_imp_all_, &btn_imp_none_, &btn_imp_opts_, &btn_imp_go_,
        &btn_fav_, &btn_info_, &btn_edit_, &btn_fit_,
        &btn_sel_copy_, &btn_sel_move_, &btn_sel_fav_, &btn_sel_trash_,
        &btn_prev_chapter_, &btn_next_chapter_, &btn_reader_flow_, &btn_reader_margin_,
        &slider_reader_zoom_, &btn_dim_minus_, &btn_dim_plus_,
        &btn_fullscreen_, &btn_theme_, &btn_menu_,
        &btn_win_min_, &btn_win_max_, &btn_win_close_,
    };
    edit_bar_widgets_ = {
        &slider_brightness_, &slider_contrast_, &slider_saturation_, &slider_warmth_,
        &btn_auto_enhance_, &btn_edit_more_, &btn_crop_, &btn_crop_aspect_,
        &btn_compare_, &btn_save_copy_,
    };
    edit_more_widgets_ = {
        &slider_exposure_, &slider_shadows_, &slider_highlights_,
        &slider_sharpen_, &slider_vignette_, &slider_straighten_,
        &btn_preset_[0], &btn_preset_[1], &btn_preset_[2],
        &btn_preset_[3], &btn_preset_[4], &btn_preset_[5],
        &btn_rot_ccw_, &btn_rot_cw_, &btn_flip_h_,
        &btn_undo_, &btn_redo_, &btn_reset_edit_,
    };
    filter_widgets_ = {
        &btn_filter_clear_, &btn_filter_kind_[0], &btn_filter_kind_[1],
        &btn_filter_kind_[2], &btn_filter_kind_[3],
    };
    for (Widget* w : main_bar_widgets_.widgets()) bar_event_widgets_.add(w);
    for (Widget* w : edit_bar_widgets_.widgets()) bar_event_widgets_.add(w);
    for (Widget* w : filter_widgets_.widgets()) bar_event_widgets_.add(w);
    for (Widget* w : bar_event_widgets_.widgets()) all_widgets_.add(w);
    for (Widget* w : edit_more_widgets_.widgets()) all_widgets_.add(w);

    apply_language();
}

void TopBar::apply_language() {
    btn_back_.set_label(tr("btn.back"));
    btn_strip_mode_.set_label(tr("btn.strip"));
    slider_thumb_size_.set_label(tr("btn.size"));
    slider_reader_zoom_.set_label(tr("btn.zoom"));
    btn_imp_new_.set_label(tr("btn.new"));
    btn_imp_all_.set_label(tr("btn.all"));
    btn_imp_none_.set_label(tr("btn.none"));
    btn_imp_opts_.set_label(tr("btn.options"));
    btn_edit_.set_label(tr("btn.edit"));
    btn_fit_.set_label(tr("btn.fit"));
    slider_brightness_.set_label(tr("slider.bright"));
    slider_contrast_.set_label(tr("slider.contrast"));
    slider_saturation_.set_label(tr("slider.sat"));
    slider_warmth_.set_label(tr("slider.warm"));
    btn_auto_enhance_.set_label(tr("btn.auto"));
    btn_edit_more_.set_label(tr("btn.more"));
    btn_crop_.set_label(tr("btn.crop"));
    btn_compare_.set_label(tr("btn.compare"));
    btn_save_copy_.set_label(tr("btn.save_copy"));
    slider_exposure_.set_label(tr("slider.exposure"));
    slider_shadows_.set_label(tr("slider.shadows"));
    slider_highlights_.set_label(tr("slider.highlights"));
    slider_sharpen_.set_label(tr("slider.sharpen"));
    slider_vignette_.set_label(tr("slider.vignette"));
    slider_straighten_.set_label(tr("slider.level"));
    btn_flip_h_.set_label(tr("btn.flip"));
    btn_undo_.set_label(tr("btn.undo"));
    btn_redo_.set_label(tr("btn.redo"));
    btn_reset_edit_.set_label(tr("btn.reset"));
    btn_dim_minus_.set_label(tr("btn.dim_minus"));
    btn_dim_plus_.set_label(tr("btn.dim_plus"));
    btn_sel_copy_.set_label(tr("btn.copy_to"));
    btn_sel_move_.set_label(tr("btn.move_to", "Move to..."));
    btn_sel_fav_.set_label(tr("btn.favorite"));
    btn_sel_trash_.set_label(tr("btn.trash"));
    btn_filter_kind_[0].set_label(tr("filter.all", "All"));
    btn_filter_kind_[1].set_label(tr("filter.photos", "Photos"));
    btn_filter_kind_[2].set_label(tr("filter.videos", "Videos"));
    btn_filter_kind_[3].set_label(tr("btn.favorites", "Favorites"));
    btn_prev_chapter_.set_label(tr("btn.prev_ch"));
    btn_next_chapter_.set_label(tr("btn.next_ch"));
    btn_reader_flow_.set_label(reader_direction_ == StripDirection::Vertical
                                   ? tr("btn.flow_vertical")
                                   : tr("btn.flow_horizontal"));
    btn_reader_margin_.set_label(tr_fmt("btn.gap", std::to_string(reader_page_margin_)));
    set_sort_mode(sort_mode_, sort_reversed_);
    set_folder_mode(folder_mode_);
    btn_root_switcher_.set_label(active_root_label());
    btn_add_folder_.set_tooltip(tr("menu.add_folder", "Add folder..."));
    btn_file_manager_.set_tooltip(tr("menu.file_manager", "File-manager mode (64px)"));
    btn_fullscreen_.set_tooltip("Fullscreen (F11)");
    btn_theme_.set_tooltip(tr("menu.dark_theme", "Dark theme"));
    btn_menu_.set_tooltip("Menu");
    btn_fav_.set_tooltip(tr("btn.favorite", "Favorite"));
    btn_info_.set_tooltip(tr("btn.info", "Info"));
    btn_win_min_.set_tooltip("Minimize");
    btn_win_max_.set_tooltip("Maximize");
    btn_win_close_.set_tooltip("Close");
    if (!devices_.empty()) {
        btn_device_import_.set_label(
            tr_fmt("menu.import_device", platform::device_display_name(devices_.front())));
    }
    for (int i = 0; i < 6; ++i) {
        btn_preset_[i].set_label(tr("preset." + std::to_string(i),
                                    preset_name(static_cast<PhotoPreset>(i))));
    }
    if (root_dropdown_.open) rebuild_dropdown_rows();
    if (hamburger_.open) rebuild_menu_rows();
}

void TopBar::clear_hover() noexcept {
    whale_hovered_ = false;
    all_widgets_.clear_hover();
}

void TopBar::close_dropdown() noexcept {
    root_dropdown_.open = false;
    close_root_context_menu();
    hamburger_.open = false;
    lang_submenu_.open = false;
    reader_submenu_.open = false;
    edit_more_open_ = false;
    import_opts_.open = false;
    btn_menu_.set_active(false);
    btn_edit_more_.set_active(false);
    btn_imp_opts_.set_active(false);
}

void TopBar::close_root_context_menu() noexcept {
    root_ctx_.open = false;
    root_ctx_.root_index = -1;
    root_ctx_.is_temp = false;
    root_ctx_.editing = false;
    root_ctx_.edit_buf.clear();
    root_ctx_.hover_part = 0;
    root_ctx_rect_ = Rect{};
    root_ctx_depth_row_rect_ = Rect{};
    root_ctx_minus_rect_ = Rect{};
    root_ctx_val_rect_ = Rect{};
    root_ctx_plus_rect_ = Rect{};
    root_ctx_item_rect_ = Rect{};
}

void TopBar::open_root_context_menu(int root_index, bool is_temp, int depth, int mx, int my) {
    root_ctx_.open = true;
    root_ctx_.root_index = root_index;
    root_ctx_.is_temp = is_temp;
    root_ctx_.depth = std::clamp(depth, kMinScanDepth, kMaxScanDepth);
    root_ctx_.editing = false;
    root_ctx_.edit_buf.clear();
    root_ctx_.hover_part = 0;

    const int w = 230;
    const int row_h = 34;
    const int sep_h = 7;
    const int h = row_h + sep_h + row_h + 12;
    int x = std::clamp(mx, 8, std::max(8, window_w_ - w - 8));
    int y = std::max(kMainHeight + 4, my);
    root_ctx_rect_ = Rect{x, y, w, h};
    root_ctx_depth_row_rect_ = Rect{x + 6, y + 6, w - 12, row_h};

    const int ctrl_h = 24;
    const int ctrl_y = root_ctx_depth_row_rect_.y + (row_h - ctrl_h) / 2;
    const int btn_w = 24;
    const int val_w = 34;
    int rx = root_ctx_depth_row_rect_.x + root_ctx_depth_row_rect_.w - 4;
    rx -= btn_w;
    root_ctx_plus_rect_ = Rect{rx, ctrl_y, btn_w, ctrl_h};
    rx -= (val_w + 4);
    root_ctx_val_rect_ = Rect{rx, ctrl_y, val_w, ctrl_h};
    rx -= (btn_w + 4);
    root_ctx_minus_rect_ = Rect{rx, ctrl_y, btn_w, ctrl_h};

    root_ctx_item_rect_ = Rect{x + 6, y + 6 + row_h + sep_h, w - 12, row_h};
}

void TopBar::apply_root_ctx_depth(int new_depth) {
    const int clamped = std::clamp(new_depth, kMinScanDepth, kMaxScanDepth);
    root_ctx_.depth = clamped;
    root_ctx_.editing = false;
    root_ctx_.edit_buf.clear();
    if (root_ctx_.root_index >= 0 &&
        static_cast<size_t>(root_ctx_.root_index) < root_depths_.size()) {
        root_depths_[static_cast<size_t>(root_ctx_.root_index)] = clamped;
    }
    if (cb_.on_set_root_depth && root_ctx_.root_index >= 0) {
        cb_.on_set_root_depth(root_ctx_.root_index, clamped);
    }
}

void TopBar::commit_root_ctx_depth_edit() {
    if (!root_ctx_.editing) return;
    if (!root_ctx_.edit_buf.empty()) {
        try {
            int parsed = std::stoi(root_ctx_.edit_buf);
            apply_root_ctx_depth(parsed);
            return;
        } catch (...) {}
    }
    root_ctx_.editing = false;
    root_ctx_.edit_buf.clear();
}

void TopBar::set_callbacks(TopBarCallbacks cb) {
    cb_ = std::move(cb);

    btn_back_.set_on_click([this]() {
        close_dropdown();
        if (cb_.on_back) cb_.on_back();
    });
    btn_root_switcher_.set_on_click([this]() {
        bool next = !root_dropdown_.open;
        close_dropdown();
        root_dropdown_.open = next;
        if (root_dropdown_.open) rebuild_dropdown_rows();
    });
    btn_add_folder_.set_on_click([this]() {
        close_dropdown();
        if (cb_.on_add_folder) cb_.on_add_folder();
    });
    btn_device_import_.set_on_click([this]() {
        close_dropdown();
        if (!devices_.empty() && cb_.on_open_device_import) {
            cb_.on_open_device_import(devices_.front());
        } else if (cb_.on_open_folder_import) {
            cb_.on_open_folder_import();
        }
    });
    btn_sort_.set_on_click([this]() { if (cb_.on_toggle_sort) cb_.on_toggle_sort(); });
    btn_sort_dir_.set_on_click([this]() {
        if (cb_.on_toggle_sort_direction) cb_.on_toggle_sort_direction();
    });
    btn_expand_folders_.set_on_click([this]() {
        if (cb_.on_toggle_expand_folders) cb_.on_toggle_expand_folders();
    });
    btn_file_manager_.set_on_click([this]() {
        if (cb_.on_toggle_file_manager) cb_.on_toggle_file_manager();
    });
    btn_strip_mode_.set_on_click([this]() { if (cb_.on_open_strip_reader) cb_.on_open_strip_reader(); });
    slider_thumb_size_.set_on_change([this](float v) {
        if (cb_.on_thumb_size_changed) cb_.on_thumb_size_changed(static_cast<int>(v + 0.5f));
    });
    btn_fullscreen_.set_on_click([this]() { if (cb_.on_toggle_fullscreen) cb_.on_toggle_fullscreen(); });
    btn_theme_.set_on_click([this]() { if (cb_.on_toggle_theme) cb_.on_toggle_theme(); });
    btn_menu_.set_on_click([this]() {
        bool next = !hamburger_.open;
        close_dropdown();
        hamburger_.open = next;
        btn_menu_.set_active(hamburger_.open);
        if (hamburger_.open) rebuild_menu_rows();
    });

    // Import bar buttons
    btn_imp_new_.set_on_click([this]() { if (cb_.on_import_select_new) cb_.on_import_select_new(); });
    btn_imp_all_.set_on_click([this]() { if (cb_.on_import_select_all) cb_.on_import_select_all(); });
    btn_imp_none_.set_on_click([this]() { if (cb_.on_import_select_none) cb_.on_import_select_none(); });
    btn_imp_opts_.set_on_click([this]() {
        bool next = !import_opts_.open;
        close_dropdown();
        import_opts_.open = next;
        btn_imp_opts_.set_active(import_opts_.open);
        if (import_opts_.open) layout_import_opts_popover();
    });
    btn_imp_go_.set_on_click([this]() {
        close_dropdown();
        if (cb_.on_import_start) cb_.on_import_start();
    });

    // Lightbox main bar
    btn_fav_.set_on_click([this]() { if (cb_.on_toggle_favorite) cb_.on_toggle_favorite(); });
    btn_info_.set_on_click([this]() { if (cb_.on_toggle_info) cb_.on_toggle_info(); });
    btn_edit_.set_on_click([this]() {
        edit_more_open_ = false;
        btn_edit_more_.set_active(false);
        if (cb_.on_toggle_edit) cb_.on_toggle_edit();
    });
    btn_fit_.set_on_click([this]() { if (cb_.on_reset_zoom) cb_.on_reset_zoom(); });

    // Basic & PhotoEngine sliders
    auto emit_edit = [this]() {
        if (cb_.on_edit_params_changed) cb_.on_edit_params_changed(edit_params_);
    };
    slider_brightness_.set_on_change([this, emit_edit](float v) { edit_params_.brightness = v; emit_edit(); });
    slider_contrast_.set_on_change([this, emit_edit](float v)   { edit_params_.contrast = v;   emit_edit(); });
    slider_saturation_.set_on_change([this, emit_edit](float v) { edit_params_.saturation = v; emit_edit(); });
    slider_warmth_.set_on_change([this, emit_edit](float v)     { edit_params_.warmth = v;     emit_edit(); });

    slider_exposure_.set_on_change([this, emit_edit](float v)   { edit_params_.exposure = v;       emit_edit(); });
    slider_shadows_.set_on_change([this, emit_edit](float v)    { edit_params_.shadows = v;        emit_edit(); });
    slider_highlights_.set_on_change([this, emit_edit](float v) { edit_params_.highlights = v;     emit_edit(); });
    slider_sharpen_.set_on_change([this, emit_edit](float v)    { edit_params_.sharpen = v;        emit_edit(); });
    slider_vignette_.set_on_change([this, emit_edit](float v)   { edit_params_.vignette = v;       emit_edit(); });
    slider_straighten_.set_on_change([this, emit_edit](float v) { edit_params_.straighten_deg = v; emit_edit(); });

    btn_auto_enhance_.set_on_click([this]() { if (cb_.on_auto_enhance) cb_.on_auto_enhance(); });
    btn_edit_more_.set_on_click([this]() {
        bool next = !edit_more_open_;
        close_dropdown();
        edit_more_open_ = next;
        btn_edit_more_.set_active(edit_more_open_);
        if (edit_more_open_) layout_edit_more_popover();
    });
    btn_crop_.set_on_click([this]() {
        edit_more_open_ = false;
        btn_edit_more_.set_active(false);
        if (cb_.on_toggle_crop) cb_.on_toggle_crop();
    });
    btn_crop_aspect_.set_on_click([this]() { if (cb_.on_cycle_crop_aspect) cb_.on_cycle_crop_aspect(); });
    btn_compare_.set_on_click([this]() { if (cb_.on_toggle_compare) cb_.on_toggle_compare(); });
    btn_save_copy_.set_on_click([this]() {
        edit_more_open_ = false;
        btn_edit_more_.set_active(false);
        if (cb_.on_save_copy) cb_.on_save_copy();
    });

    for (int i = 0; i < 6; ++i) {
        PhotoPreset pr = static_cast<PhotoPreset>(i);
        btn_preset_[i].set_on_click([this, pr]() {
            edit_params_.preset = pr;
            for (int j = 0; j < 6; ++j) btn_preset_[j].set_active(j == static_cast<int>(pr));
            if (cb_.on_select_preset) cb_.on_select_preset(pr);
        });
    }

    btn_rot_ccw_.set_on_click([this]() { if (cb_.on_rotate_ccw) cb_.on_rotate_ccw(); });
    btn_rot_cw_.set_on_click([this]() { if (cb_.on_rotate_cw) cb_.on_rotate_cw(); });
    btn_flip_h_.set_on_click([this]() { if (cb_.on_flip_h) cb_.on_flip_h(); });
    btn_undo_.set_on_click([this]() { if (cb_.on_undo_edit) cb_.on_undo_edit(); });
    btn_redo_.set_on_click([this]() { if (cb_.on_redo_edit) cb_.on_redo_edit(); });
    btn_reset_edit_.set_on_click([this]() { if (cb_.on_reset_edits) cb_.on_reset_edits(); });

    // Gallery batch-select & filter bar
    btn_sel_copy_.set_on_click([this]() { if (cb_.on_batch_copy) cb_.on_batch_copy(); });
    btn_sel_move_.set_on_click([this]() { if (cb_.on_batch_move) cb_.on_batch_move(); });
    btn_sel_fav_.set_on_click([this]() { if (cb_.on_batch_favorite) cb_.on_batch_favorite(); });
    btn_sel_trash_.set_on_click([this]() { if (cb_.on_batch_trash) cb_.on_batch_trash(); });
    btn_filter_clear_.set_on_click([this]() { if (cb_.on_clear_filter) cb_.on_clear_filter(); });
    for (int i = 0; i < 4; ++i) {
        btn_filter_kind_[i].set_on_click([this, i]() {
            if (cb_.on_filter_kind_changed) {
                cb_.on_filter_kind_changed(static_cast<GalleryFilterKind>(i));
            }
        });
    }

    // Strip / comic reader
    btn_prev_chapter_.set_on_click([this]() { if (cb_.on_prev_chapter) cb_.on_prev_chapter(); });
    btn_next_chapter_.set_on_click([this]() { if (cb_.on_next_chapter) cb_.on_next_chapter(); });
    btn_reader_flow_.set_on_click([this]() {
        if (cb_.on_toggle_reader_direction) cb_.on_toggle_reader_direction();
    });
    btn_reader_margin_.set_on_click([this]() {
        if (cb_.on_cycle_reader_margin) cb_.on_cycle_reader_margin();
    });
    slider_reader_zoom_.set_on_change([this](float v) {
        if (cb_.on_reader_zoom_changed) cb_.on_reader_zoom_changed(v);
    });
    btn_dim_minus_.set_on_click([this]() { if (cb_.on_reader_dim_delta) cb_.on_reader_dim_delta(20); });
    btn_dim_plus_.set_on_click([this]() { if (cb_.on_reader_dim_delta) cb_.on_reader_dim_delta(-20); });
    btn_win_min_.set_on_click([this]() {
        close_dropdown();
        if (cb_.on_window_minimize) cb_.on_window_minimize();
    });
    btn_win_max_.set_on_click([this]() {
        close_dropdown();
        if (cb_.on_window_toggle_maximize) cb_.on_window_toggle_maximize();
    });
    btn_win_close_.set_on_click([this]() {
        close_dropdown();
        if (cb_.on_window_close) cb_.on_window_close();
    });
}

void TopBar::set_mode(TopBarMode mode) {
    if (mode_ == mode) return;
    mode_ = mode;
    close_dropdown();
    if (mode_ != TopBarMode::Lightbox) {
        edit_open_ = false;
        btn_edit_.set_active(false);
    }
}

void TopBar::set_theme_mode(ThemeMode theme) {
    theme_mode_ = theme;
    btn_theme_.set_icon(theme == ThemeMode::DarkOcean ? IconKind::Sun : IconKind::Moon);
}

void TopBar::set_sort_mode(SortMode sort, bool reversed) {
    sort_mode_ = sort;
    sort_reversed_ = reversed;
    btn_sort_.set_label(sort == SortMode::Date ? tr("btn.sort_date") : tr("btn.sort_name"));
    if (sort == SortMode::Date) {
        btn_sort_dir_.set_label(reversed ? tr("btn.sort_old", "Old") : tr("btn.sort_new", "New"));
    } else {
        btn_sort_dir_.set_label(reversed ? "Z-A" : "A-Z");
    }
    btn_sort_dir_.set_active(reversed);
}

void TopBar::set_folder_mode(FolderDisplayMode mode) {
    folder_mode_ = mode;
    btn_expand_folders_.set_active(mode != FolderDisplayMode::Card);
    if (mode == FolderDisplayMode::Line) {
        btn_expand_folders_.set_label(tr("btn.folders_line"));
    } else if (mode == FolderDisplayMode::Flat) {
        btn_expand_folders_.set_label(tr("btn.folders_flat"));
    } else {
        btn_expand_folders_.set_label(tr("btn.folders_card"));
    }
}

void TopBar::set_thumb_size(int px) {
    slider_thumb_size_.set_value(static_cast<float>(px), false);
}

void TopBar::set_title(std::string title, std::string subtitle) {
    title_ = std::move(title);
    subtitle_ = std::move(subtitle);
}

void TopBar::set_roots(const std::vector<std::filesystem::path>& roots,
                       const std::vector<int>& root_depths,
                       int active_root_index,
                       size_t saved_root_count,
                       size_t favorites_count) {
    roots_ = roots;
    root_depths_ = root_depths;
    if (root_depths_.size() < roots_.size()) {
        root_depths_.resize(roots_.size(), 1);
    }
    active_root_index_ = active_root_index;
    saved_root_count_ = std::min(saved_root_count, roots_.size());
    favorites_count_ = favorites_count;
    if (root_ctx_.open && root_ctx_.root_index >= 0 &&
        static_cast<size_t>(root_ctx_.root_index) < root_depths_.size()) {
        root_ctx_.depth = std::clamp(root_depths_[static_cast<size_t>(root_ctx_.root_index)],
                                     kMinScanDepth, kMaxScanDepth);
    }
    btn_root_switcher_.set_label(active_root_label());
    if (root_dropdown_.open) rebuild_dropdown_rows();
}

void TopBar::set_detected_devices(std::vector<platform::MediaDevice> devices) {
    devices_ = std::move(devices);
    if (!devices_.empty()) {
        btn_device_import_.set_label(
            tr_fmt("menu.import_device", platform::device_display_name(devices_.front())));
    }
    if (hamburger_.open) rebuild_menu_rows();
}

void TopBar::set_import_state(int selected_count,
                              const std::filesystem::path& dest_dir,
                              bool use_subfolders,
                              ImportNaming naming,
                              bool importing,
                              int prog_done,
                              int prog_total,
                              bool scanning,
                              double anim_time) {
    import_selected_count_ = selected_count;
    import_dest_dir_ = dest_dir;
    import_use_subfolders_ = use_subfolders;
    import_naming_ = naming;
    importing_ = importing;
    import_scanning_ = scanning;
    import_anim_time_ = anim_time;
    import_prog_done_ = prog_done;
    import_prog_total_ = prog_total;

    if (importing_) {
        btn_imp_go_.set_label(tr_fmt("import.importing", std::to_string(prog_done),
                                     std::to_string(prog_total)));
        btn_imp_go_.set_enabled(false);
    } else if (scanning) {
        btn_imp_go_.set_label(tr_fmt("import.btn_count", std::to_string(selected_count)));
        btn_imp_go_.set_enabled(false);
    } else {
        btn_imp_go_.set_label(tr_fmt("import.btn_count", std::to_string(selected_count)));
        btn_imp_go_.set_enabled(selected_count > 0);
    }
}

void TopBar::set_favorite_active(bool fav) {
    btn_fav_.set_icon(fav ? IconKind::HeartFilled : IconKind::Heart);
    btn_fav_.set_active(fav);
}

void TopBar::set_info_active(bool open) {
    btn_info_.set_active(open);
}

void TopBar::set_slideshow_state(bool active, int interval_sec) {
    slideshow_active_ = active;
    slideshow_interval_sec_ = interval_sec;
    if (hamburger_.open) rebuild_menu_rows();
}

void TopBar::set_edit_open(bool open) {
    edit_open_ = open;
    btn_edit_.set_active(open);
    if (!open) {
        edit_more_open_ = false;
        btn_edit_more_.set_active(false);
    }
}

void TopBar::sync_edit_params(const EditParams& params) {
    edit_params_ = params;
    slider_brightness_.set_value(params.brightness, false);
    slider_contrast_.set_value(params.contrast, false);
    slider_saturation_.set_value(params.saturation, false);
    slider_warmth_.set_value(params.warmth, false);

    slider_exposure_.set_value(params.exposure, false);
    slider_shadows_.set_value(params.shadows, false);
    slider_highlights_.set_value(params.highlights, false);
    slider_sharpen_.set_value(params.sharpen, false);
    slider_vignette_.set_value(params.vignette, false);
    slider_straighten_.set_value(params.straighten_deg, false);

    for (int i = 0; i < 6; ++i) {
        btn_preset_[i].set_active(static_cast<int>(params.preset) == i);
    }
}

void TopBar::set_crop_state(bool active, std::string aspect_label) {
    btn_crop_.set_active(active);
    btn_crop_aspect_.set_visible(active);
    btn_crop_aspect_.set_label(std::move(aspect_label));
}

void TopBar::set_reader_zoom(float zoom) {
    slider_reader_zoom_.set_value(zoom, false);
}

void TopBar::set_reader_options(StripDirection dir, int page_margin_px) {
    reader_direction_ = dir;
    reader_page_margin_ = page_margin_px;
    btn_reader_flow_.set_label(dir == StripDirection::Vertical ? tr("btn.flow_vertical")
                                                               : tr("btn.flow_horizontal"));
    btn_reader_flow_.set_active(dir != StripDirection::Vertical);
    btn_reader_margin_.set_label(tr_fmt("btn.gap", std::to_string(page_margin_px)));
    if (hamburger_.open) rebuild_menu_rows();
}

void TopBar::set_scroll_options(bool manga_rtl,
                                bool reverse_scroll,
                                bool reverse_zoom,
                                float touch_momentum,
                                float gallery_touchpad_speed,
                                float gallery_wheel_speed,
                                float comic_touchpad_speed,
                                float comic_wheel_speed,
                                float touchpad_accel) {
    manga_rtl_ = manga_rtl;
    reverse_scroll_ = reverse_scroll;
    reverse_zoom_ = reverse_zoom;
    touch_momentum_ = touch_momentum;
    gallery_touchpad_speed_ = gallery_touchpad_speed;
    gallery_wheel_speed_ = gallery_wheel_speed;
    comic_touchpad_speed_ = comic_touchpad_speed;
    comic_wheel_speed_ = comic_wheel_speed;
    touchpad_accel_ = touchpad_accel;
    if (hamburger_.open) rebuild_menu_rows();
}

void TopBar::set_chapter_nav(bool has_prev, bool has_next) {
    has_prev_chapter_ = has_prev;
    has_next_chapter_ = has_next;
}

void TopBar::set_filter_state(bool open,
                              const std::string& query,
                              GalleryFilterKind kind,
                              size_t shown,
                              size_t total) {
    filter_open_ = open;
    filter_query_ = query;
    filter_kind_ = kind;
    filter_shown_ = shown;
    filter_total_ = total;
    for (int i = 0; i < 4; ++i) {
        btn_filter_kind_[i].set_active(static_cast<int>(kind) == i);
    }
}

void TopBar::set_select_count(int selected_count) {
    bool any = selected_count > 0;
    btn_sel_copy_.set_enabled(any);
    btn_sel_move_.set_enabled(any);
    btn_sel_fav_.set_enabled(any);
    btn_sel_trash_.set_enabled(any);
    btn_sel_copy_.set_primary(any);
}

void TopBar::set_maximized(bool maximized) noexcept {
    btn_win_max_.set_icon(maximized ? IconKind::WinRestore : IconKind::WinMaximize);
    btn_win_max_.set_tooltip(maximized ? "Restore" : "Maximize");
}

bool TopBar::is_draggable_point(int x, int y) const noexcept {
    if (y < 0 || y >= kMainHeight || x < 0 || x >= window_w_) return false;
    if (dropdown_open()) return false;

    const Widget* main_widgets[] = {
        &btn_back_, &btn_root_switcher_, &btn_add_folder_, &btn_device_import_,
        &btn_sort_, &btn_sort_dir_, &btn_expand_folders_, &btn_file_manager_, &btn_strip_mode_, &slider_thumb_size_,
        &btn_fullscreen_, &btn_theme_, &btn_menu_,
        &btn_win_min_, &btn_win_max_, &btn_win_close_,
        &btn_imp_new_, &btn_imp_all_, &btn_imp_none_, &btn_imp_opts_, &btn_imp_go_,
        &btn_fav_, &btn_info_, &btn_edit_, &btn_fit_,
        &btn_sel_copy_, &btn_sel_move_, &btn_sel_fav_, &btn_sel_trash_,
        &btn_prev_chapter_, &btn_next_chapter_,
        &btn_reader_flow_, &btn_reader_margin_,
        &slider_reader_zoom_, &btn_dim_minus_, &btn_dim_plus_,
    };
    for (const Widget* w : main_widgets) {
        if (w->visible() && w->bounds().contains(x, y)) return false;
    }
    return true;
}

std::string TopBar::active_root_label() const {
    if (active_root_index_ == -3) {
        return tr("btn.favorites") + " (" + std::to_string(favorites_count_) + ") v";
    }
    if (roots_.empty()) return tr("btn.no_folders");
    if (active_root_index_ >= 0 && active_root_index_ < static_cast<int>(roots_.size())) {
        std::string name = path_filename_utf8(roots_[static_cast<size_t>(active_root_index_)]);
        if (name.empty()) name = path_generic_utf8(roots_[static_cast<size_t>(active_root_index_)]);
        if (static_cast<size_t>(active_root_index_) >= saved_root_count_) {
            return name + " (" + tr("folder.temp_badge", "Temp") + ") v";
        }
        return name + " v";
    }
    if (saved_root_count_ == 1) {
        std::string name = path_filename_utf8(roots_[0]);
        if (name.empty()) name = path_generic_utf8(roots_[0]);
        return name + " v";
    }
    if (saved_root_count_ == 0 && roots_.size() == 1) {
        std::string name = path_filename_utf8(roots_[0]);
        if (name.empty()) name = path_generic_utf8(roots_[0]);
        return name + " (" + tr("folder.temp_badge", "Temp") + ") v";
    }
    const size_t all_cnt = (saved_root_count_ > 0) ? saved_root_count_ : roots_.size();
    return tr("btn.all_folders") + " (" + std::to_string(all_cnt) + ") v";
}

void TopBar::rebuild_dropdown_rows() {
    root_dropdown_.rows.clear();
    const int x = btn_root_switcher_.bounds().x;
    const int y0 = kMainHeight + 4;
    const int w = std::clamp(300, 230, std::max(230, window_w_ - x - 16));
    const int row_h = 34;
    int cy = y0 + 6;

    if (saved_root_count_ > 1) {
        DropdownRow all_row;
        all_row.root_index = -1;
        all_row.label = tr("btn.all_folders") + " (" + std::to_string(saved_root_count_) + ")";
        all_row.row_rect = Rect{x + 6, cy, w - 12, row_h};
        root_dropdown_.rows.push_back(std::move(all_row));
        cy += row_h + 2;
    }

    for (size_t i = 0; i < roots_.size(); ++i) {
        DropdownRow r;
        r.root_index = static_cast<int>(i);
        r.is_temp = (i >= saved_root_count_);
        std::string fn = path_filename_utf8(roots_[i]);
        if (fn.empty()) fn = path_generic_utf8(roots_[i]);
        r.label = fn;
        r.row_rect = Rect{x + 6, cy, w - 12, row_h};
        r.removable = (!r.is_temp && saved_root_count_ > 1);
        if (r.removable) {
            r.remove_rect = Rect{x + w - 34, cy + 5, 24, 24};
        }
        root_dropdown_.rows.push_back(std::move(r));
        cy += row_h + 2;
    }

    // Favorites virtual root
    {
        DropdownRow fav_row;
        fav_row.root_index = -3;
        fav_row.label = tr("btn.favorites") + " (" + std::to_string(favorites_count_) + ")";
        fav_row.row_rect = Rect{x + 6, cy + 2, w - 12, row_h};
        root_dropdown_.rows.push_back(std::move(fav_row));
        cy += row_h + 4;
    }

    // Add folder action row
    DropdownRow add_row;
    add_row.root_index = -2;
    add_row.label = tr("btn.add_folder");
    add_row.row_rect = Rect{x + 6, cy + 2, w - 12, row_h};
    root_dropdown_.rows.push_back(std::move(add_row));
    cy += row_h + 8;

    dropdown_rect_ = Rect{x, y0, w, cy - y0};
}

void TopBar::rebuild_menu_rows() {
    hamburger_.rows.clear();
    const int pop_w = 290;
    const int anchor_right =
        btn_menu_.bounds().w > 0 ? (btn_menu_.bounds().x + btn_menu_.bounds().w) : (window_w_ - 14);
    const int pop_x = std::clamp(anchor_right - pop_w, 10, std::max(10, window_w_ - 14 - pop_w));
    const int pop_y = kMainHeight + 4;
    const int row_h = 34;
    int cy = pop_y + 8;

    auto add = [&](int id, std::string label, bool is_toggle = false, bool on = false, bool danger = false) {
        MenuItemRow row;
        row.rect = Rect{pop_x + 8, cy, pop_w - 16, row_h};
        row.action = id;
        row.label = std::move(label);
        row.toggle = is_toggle;
        row.checked = on;
        row.danger = danger;
        hamburger_.rows.push_back(std::move(row));
        cy += row_h + 2;
    };

    // Detected camera / SD devices (always translated dynamically!)
    for (size_t i = 0; i < devices_.size(); ++i) {
        add(kMenuDeviceBase + static_cast<int>(i),
            tr_fmt("menu.import_device", platform::device_display_name(devices_[i])));
        hamburger_.rows.back().accent_text = true;
    }
    add(kMenuImportFolder, tr("menu.import_folder"));

    if (mode_ == TopBarMode::GalleryRoot || mode_ == TopBarMode::GallerySubdir) {
        add(kMenuFilter, tr("menu.filter"));
        if (gallery_has_images_) {
            add(kMenuSelectPhotos, tr("menu.select_photos"));
        }
    }

    if (mode_ == TopBarMode::GalleryRoot || mode_ == TopBarMode::GallerySubdir ||
        mode_ == TopBarMode::Lightbox) {
        add(kMenuSlideshow,
            slideshow_active_ ? tr("menu.slideshow_stop") : tr("menu.slideshow_start"));
        add(kMenuSlideSpeed,
            tr_fmt("menu.slideshow_speed", std::to_string(slideshow_interval_sec_)));
    }

    if (mode_ == TopBarMode::Lightbox) {
        cy += 4;
        add(kMenuCopyImage, tr("menu.copy_image"));
        add(kMenuSaveEmail, tr("menu.save_email"));
        add(kMenuSetWallpaper, tr("menu.set_wallpaper"));
        add(kMenuPrintImage, tr("menu.print_image"));
        add(kMenuRevealFolder, tr("menu.open_folder"));
        add(kMenuTrashImage, tr("menu.trash_image"), false, false, true);
    }

    cy += 4;
    int lang_y = cy;
    add(kMenuLanguage, "<  " + tr_fmt("menu.language", I18n::instance().current_name()));
    int reader_sub_y = cy;
    add(kMenuComicScrollSub, "<  " + tr("menu.comic_scroll_sub"));
    add(kMenuRememberLight, tr("menu.remember_light"), true, remember_light_level_);
    add(kMenuFileManager, tr("menu.file_manager", "File-manager mode (64px)"), true, file_manager_mode_);
    add(kMenuFramelessTiles, tr("menu.frameless_tiles"), true, frameless_tiles_);
    add(kMenuDarkTheme, tr("menu.dark_theme"), true, theme_mode_ == ThemeMode::DarkOcean);
    add(kMenuRegisterApp, tr("menu.register_app"));
    add(kMenuCheckUpdates, tr("menu.check_updates", "Check for Updates..."));

    menu_rect_ = Rect{pop_x, pop_y, pop_w, (cy + 6) - pop_y};
    rebuild_lang_submenu_rows(lang_y);
    rebuild_reader_submenu_rows(reader_sub_y);
}

void TopBar::rebuild_reader_submenu_rows(int anchor_y) {
    reader_submenu_.anchor_y = anchor_y;
    reader_submenu_.rows.clear();
    const int sub_w = 296;
    const int row_h = 34;
    const int sub_x = std::max(10, menu_rect_.x - sub_w - 6);
    const int sub_y = std::max(kMainHeight + 4, anchor_y - 6);
    int cy = sub_y + 6;

    auto add_sub = [&](int id, std::string label, bool is_toggle = false, bool on = false) {
        MenuItemRow r;
        r.rect = Rect{sub_x + 6, cy, sub_w - 12, row_h};
        r.action = id;
        r.label = std::move(label);
        r.toggle = is_toggle;
        r.checked = on;
        reader_submenu_.rows.push_back(std::move(r));
        cy += row_h + 2;
    };

    auto format_momentum = [this]() -> std::string {
        if (touch_momentum_ <= 0.05f) return tr("value.off", "Off");
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "%.1fx", static_cast<double>(touch_momentum_));
        return std::string(buf);
    };

    auto format_speed = [](float v) -> std::string {
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "%.1fx", static_cast<double>(v));
        return std::string(buf);
    };
    auto add_stepper = [&](int id, std::string label, float val) {
        MenuItemRow r;
        r.rect = Rect{sub_x + 6, cy, sub_w - 12, row_h};
        r.action = id;
        r.label = std::move(label);
        r.stepper = true;
        r.value_text = format_speed(val);
        reader_submenu_.rows.push_back(std::move(r));
        cy += row_h + 2;
    };

    add_sub(kMenuComicMargin, tr_fmt("menu.comic_margin", std::to_string(reader_page_margin_)));
    add_sub(kMenuTouchMomentum, tr_fmt("menu.touch_momentum", format_momentum()));
    add_stepper(kMenuGalleryTouchpadSpeed,
                tr("menu.gallery_touchpad_speed", "Gallery touchpad"), gallery_touchpad_speed_);
    add_stepper(kMenuGalleryWheelSpeed,
                tr("menu.gallery_wheel_speed", "Gallery wheel"), gallery_wheel_speed_);
    add_stepper(kMenuComicTouchpadSpeed,
                tr("menu.comic_touchpad_speed", "Comic touchpad"), comic_touchpad_speed_);
    add_stepper(kMenuComicWheelSpeed,
                tr("menu.comic_wheel_speed", "Comic wheel"), comic_wheel_speed_);
    add_stepper(kMenuTouchpadAccel,
                tr("menu.touchpad_accel", "Touchpad accel"), touchpad_accel_);
    add_sub(kMenuMangaRtl, tr("menu.manga_rtl"), true, manga_rtl_);
    add_sub(kMenuReverseScroll, tr("menu.reverse_scroll"), true, reverse_scroll_);
    add_sub(kMenuReverseZoom, tr("menu.reverse_zoom"), true, reverse_zoom_);

    reader_submenu_rect_ = Rect{sub_x, sub_y, sub_w, (cy + 6) - sub_y};
}

void TopBar::rebuild_lang_submenu_rows(int anchor_y) {
    lang_submenu_.rows.clear();
    const auto& langs = I18n::instance().available_languages();
    const std::string& cur = I18n::instance().current_code();
    const int sub_w = 190;
    const int row_h = 32;
    const int sub_h = 12 + static_cast<int>(langs.size()) * (row_h + 2);
    const int sub_x = std::max(10, menu_rect_.x - sub_w - 6);
    const int sub_y = std::max(kMainHeight + 4, anchor_y - 6);

    int cy = sub_y + 6;
    for (const auto& lang : langs) {
        LangSubRow r;
        r.rect = Rect{sub_x + 6, cy, sub_w - 12, row_h};
        r.code = lang.code;
        r.name = lang.name;
        r.active = (lang.code == cur);
        lang_submenu_.rows.push_back(std::move(r));
        cy += row_h + 2;
    }
    lang_submenu_rect_ = Rect{sub_x, sub_y, sub_w, sub_h};
}

void TopBar::apply(const TopBarState& state) {
    set_mode(state.mode);
    set_theme_mode(state.theme);
    set_sort_mode(state.sort, state.sort_reversed);
    set_folder_mode(state.folder_mode);
    set_thumb_size(state.thumb_size);
    set_reader_options(state.strip_direction, state.strip_page_margin);
    set_scroll_options(state.manga_rtl, state.reverse_scroll, state.reverse_zoom,
                       state.touch_momentum, state.gallery_touchpad_speed,
                       state.gallery_wheel_speed, state.comic_touchpad_speed,
                       state.comic_wheel_speed, state.touchpad_accel);
    set_frameless_tiles(state.frameless_tiles);
    set_remember_light_level(state.remember_light_level);
    set_gallery_has_images(state.gallery_has_images);
    set_file_manager_mode(state.file_manager_mode);
    set_slideshow_state(state.slideshow_active, state.slideshow_interval_sec);
    set_roots(state.roots, state.root_depths, state.active_root_index,
              state.saved_root_count, state.favorites_count);
    set_filter_state(state.filter_open, state.filter_query, state.filter_kind,
                      state.filter_shown, state.filter_total);
    set_select_count(state.select_count);
    set_import_state(state.import_selected, state.import_dest, state.import_use_subfolders,
                      state.import_naming, state.importing, state.import_prog_done,
                      state.import_prog_total, state.import_scanning, state.import_anim_time);
    set_edit_open(state.edit_open);
    sync_edit_params(state.edit_params);
    set_crop_state(state.crop_active, state.crop_aspect_label);
    set_compare_active(state.compare_active);
    set_info_active(state.info_open);
    set_favorite_active(state.favorite_active);
    set_title(state.title, state.subtitle);
    set_reader_zoom(state.reader_zoom);
    set_chapter_nav(state.chapter_has_prev, state.chapter_has_next);
}

} // namespace kujira
