#include "ui/TopBar.hpp"
#include "core/I18n.hpp"
#include "core/Utf8.hpp"
#include "core/Version.hpp"
#include "index/Importer.hpp"
#include "media/PhotoEngine.hpp"
#include "ui/FontManager.hpp"
#include "ui/Theme.hpp"

#include <algorithm>

namespace kujira {

namespace {

enum MenuIds {
    kMenuImportFolder = 100,
    kMenuSlideshow = 101,
    kMenuSlideSpeed = 102,
    kMenuRememberLight = 103,
    kMenuDarkTheme = 104,
    kMenuLanguage = 109,
    kMenuComicMargin = 110,
    kMenuFilter = 111,
    kMenuSelectPhotos = 112,
    kMenuRegisterApp = 113,
    kMenuSaveEmail = 114,
    kMenuSetWallpaper = 115,
    kMenuComicScrollSub = 116,
    kMenuMangaRtl = 117,
    kMenuReverseScroll = 118,
    kMenuReverseZoom = 119,
    kMenuTouchMomentum = 120,
    kMenuFramelessTiles = 121,
    kMenuFileManager = 123,
    kMenuCheckUpdates = 122,
    kMenuCopyImage = 105,
    kMenuPrintImage = 106,
    kMenuRevealFolder = 107,
    kMenuTrashImage = 108,
    kMenuDeviceBase = 200,
};

} // namespace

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
                                    photo_engine::preset_name(static_cast<PhotoPreset>(i))));
    }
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
                                    photo_engine::preset_name(static_cast<PhotoPreset>(i))));
    }
    if (dropdown_open_) rebuild_dropdown_rows();
    if (menu_open_) rebuild_menu_rows();
}

void TopBar::clear_hover() noexcept {
    whale_hovered_ = false;
    Button* btns[] = {
        &btn_back_, &btn_root_switcher_, &btn_add_folder_, &btn_device_import_,
        &btn_sort_, &btn_sort_dir_, &btn_expand_folders_, &btn_file_manager_, &btn_strip_mode_,
        &btn_fullscreen_, &btn_theme_, &btn_menu_,
        &btn_win_min_, &btn_win_max_, &btn_win_close_,
        &btn_imp_new_, &btn_imp_all_, &btn_imp_none_, &btn_imp_opts_, &btn_imp_go_,
        &btn_fav_, &btn_info_, &btn_edit_, &btn_fit_,
        &btn_sel_copy_, &btn_sel_move_, &btn_sel_fav_, &btn_sel_trash_,
        &btn_prev_chapter_, &btn_next_chapter_, &btn_reader_flow_, &btn_reader_margin_,
        &btn_dim_minus_, &btn_dim_plus_,
    };
    for (Button* b : btns) {
        b->clear_hover();
    }
}

void TopBar::close_dropdown() noexcept {
    dropdown_open_ = false;
    close_root_context_menu();
    menu_open_ = false;
    lang_submenu_open_ = false;
    reader_submenu_open_ = false;
    edit_more_open_ = false;
    import_opts_open_ = false;
    btn_menu_.set_active(false);
    btn_edit_more_.set_active(false);
    btn_imp_opts_.set_active(false);
}

void TopBar::close_root_context_menu() noexcept {
    root_ctx_open_ = false;
    root_ctx_root_index_ = -1;
    root_ctx_is_temp_ = false;
    root_ctx_editing_ = false;
    root_ctx_edit_buf_.clear();
    root_ctx_hover_part_ = 0;
    root_ctx_rect_ = Rect{};
    root_ctx_depth_row_rect_ = Rect{};
    root_ctx_minus_rect_ = Rect{};
    root_ctx_val_rect_ = Rect{};
    root_ctx_plus_rect_ = Rect{};
    root_ctx_item_rect_ = Rect{};
}

void TopBar::open_root_context_menu(int root_index, bool is_temp, int depth, int mx, int my) {
    root_ctx_open_ = true;
    root_ctx_root_index_ = root_index;
    root_ctx_is_temp_ = is_temp;
    root_ctx_depth_ = std::clamp(depth, kMinScanDepth, kMaxScanDepth);
    root_ctx_editing_ = false;
    root_ctx_edit_buf_.clear();
    root_ctx_hover_part_ = 0;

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
    root_ctx_depth_ = clamped;
    root_ctx_editing_ = false;
    root_ctx_edit_buf_.clear();
    if (root_ctx_root_index_ >= 0 &&
        static_cast<size_t>(root_ctx_root_index_) < root_depths_.size()) {
        root_depths_[static_cast<size_t>(root_ctx_root_index_)] = clamped;
    }
    if (cb_.on_set_root_depth && root_ctx_root_index_ >= 0) {
        cb_.on_set_root_depth(root_ctx_root_index_, clamped);
    }
}

void TopBar::commit_root_ctx_depth_edit() {
    if (!root_ctx_editing_) return;
    if (!root_ctx_edit_buf_.empty()) {
        try {
            int parsed = std::stoi(root_ctx_edit_buf_);
            apply_root_ctx_depth(parsed);
            return;
        } catch (...) {}
    }
    root_ctx_editing_ = false;
    root_ctx_edit_buf_.clear();
}

void TopBar::set_callbacks(TopBarCallbacks cb) {
    cb_ = std::move(cb);

    btn_back_.set_on_click([this]() {
        close_dropdown();
        if (cb_.on_back) cb_.on_back();
    });
    btn_root_switcher_.set_on_click([this]() {
        bool next = !dropdown_open_;
        close_dropdown();
        dropdown_open_ = next;
        if (dropdown_open_) rebuild_dropdown_rows();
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
        bool next = !menu_open_;
        close_dropdown();
        menu_open_ = next;
        btn_menu_.set_active(menu_open_);
        if (menu_open_) rebuild_menu_rows();
    });

    // Import bar buttons
    btn_imp_new_.set_on_click([this]() { if (cb_.on_import_select_new) cb_.on_import_select_new(); });
    btn_imp_all_.set_on_click([this]() { if (cb_.on_import_select_all) cb_.on_import_select_all(); });
    btn_imp_none_.set_on_click([this]() { if (cb_.on_import_select_none) cb_.on_import_select_none(); });
    btn_imp_opts_.set_on_click([this]() {
        bool next = !import_opts_open_;
        close_dropdown();
        import_opts_open_ = next;
        btn_imp_opts_.set_active(import_opts_open_);
        if (import_opts_open_) layout_import_opts_popover();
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
    if (root_ctx_open_ && root_ctx_root_index_ >= 0 &&
        static_cast<size_t>(root_ctx_root_index_) < root_depths_.size()) {
        root_ctx_depth_ = std::clamp(root_depths_[static_cast<size_t>(root_ctx_root_index_)],
                                     kMinScanDepth, kMaxScanDepth);
    }
    btn_root_switcher_.set_label(active_root_label());
    if (dropdown_open_) rebuild_dropdown_rows();
}

void TopBar::set_detected_devices(std::vector<platform::MediaDevice> devices) {
    devices_ = std::move(devices);
    if (!devices_.empty()) {
        btn_device_import_.set_label(
            tr_fmt("menu.import_device", platform::device_display_name(devices_.front())));
    }
    if (menu_open_) rebuild_menu_rows();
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
    if (menu_open_) rebuild_menu_rows();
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
    if (menu_open_) rebuild_menu_rows();
}

void TopBar::set_scroll_options(bool manga_rtl,
                                bool reverse_scroll,
                                bool reverse_zoom,
                                float touch_momentum) {
    manga_rtl_ = manga_rtl;
    reverse_scroll_ = reverse_scroll;
    reverse_zoom_ = reverse_zoom;
    touch_momentum_ = touch_momentum;
    if (menu_open_) rebuild_menu_rows();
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
    dropdown_rows_.clear();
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
        dropdown_rows_.push_back(std::move(all_row));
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
        dropdown_rows_.push_back(std::move(r));
        cy += row_h + 2;
    }

    // Favorites virtual root
    {
        DropdownRow fav_row;
        fav_row.root_index = -3;
        fav_row.label = tr("btn.favorites") + " (" + std::to_string(favorites_count_) + ")";
        fav_row.row_rect = Rect{x + 6, cy + 2, w - 12, row_h};
        dropdown_rows_.push_back(std::move(fav_row));
        cy += row_h + 4;
    }

    // Add folder action row
    DropdownRow add_row;
    add_row.root_index = -2;
    add_row.label = tr("btn.add_folder");
    add_row.row_rect = Rect{x + 6, cy + 2, w - 12, row_h};
    dropdown_rows_.push_back(std::move(add_row));
    cy += row_h + 8;

    dropdown_rect_ = Rect{x, y0, w, cy - y0};
}

void TopBar::rebuild_menu_rows() {
    menu_rows_.clear();
    const int pop_w = 290;
    const int anchor_right =
        btn_menu_.bounds().w > 0 ? (btn_menu_.bounds().x + btn_menu_.bounds().w) : (window_w_ - 14);
    const int pop_x = std::clamp(anchor_right - pop_w, 10, std::max(10, window_w_ - 14 - pop_w));
    const int pop_y = kMainHeight + 4;
    const int row_h = 34;
    int cy = pop_y + 8;

    auto add = [&](int id, std::string label, bool is_toggle = false, bool on = false, bool danger = false) {
        MenuActionRow row;
        row.rect = Rect{pop_x + 8, cy, pop_w - 16, row_h};
        row.id = id;
        row.label = std::move(label);
        row.is_toggle = is_toggle;
        row.toggle_on = on;
        row.danger = danger;
        menu_rows_.push_back(std::move(row));
        cy += row_h + 2;
    };

    // Detected camera / SD devices (always translated dynamically!)
    for (size_t i = 0; i < devices_.size(); ++i) {
        add(kMenuDeviceBase + static_cast<int>(i),
            tr_fmt("menu.import_device", platform::device_display_name(devices_[i])));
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
    reader_submenu_anchor_y_ = anchor_y;
    reader_submenu_rows_.clear();
    const int sub_w = 296;
    const int row_h = 34;
    const int sub_x = std::max(10, menu_rect_.x - sub_w - 6);
    const int sub_y = std::max(kMainHeight + 4, anchor_y - 6);
    int cy = sub_y + 6;

    auto add_sub = [&](int id, std::string label, bool is_toggle = false, bool on = false) {
        MenuActionRow r;
        r.rect = Rect{sub_x + 6, cy, sub_w - 12, row_h};
        r.id = id;
        r.label = std::move(label);
        r.is_toggle = is_toggle;
        r.toggle_on = on;
        reader_submenu_rows_.push_back(std::move(r));
        cy += row_h + 2;
    };

    auto format_momentum = [this]() -> std::string {
        if (touch_momentum_ <= 0.05f) return tr("value.off", "Off");
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "%.1fx", static_cast<double>(touch_momentum_));
        return std::string(buf);
    };

    add_sub(kMenuComicMargin, tr_fmt("menu.comic_margin", std::to_string(reader_page_margin_)));
    add_sub(kMenuTouchMomentum, tr_fmt("menu.touch_momentum", format_momentum()));
    add_sub(kMenuMangaRtl, tr("menu.manga_rtl"), true, manga_rtl_);
    add_sub(kMenuReverseScroll, tr("menu.reverse_scroll"), true, reverse_scroll_);
    add_sub(kMenuReverseZoom, tr("menu.reverse_zoom"), true, reverse_zoom_);

    reader_submenu_rect_ = Rect{sub_x, sub_y, sub_w, (cy + 6) - sub_y};
}

void TopBar::rebuild_lang_submenu_rows(int anchor_y) {
    lang_submenu_rows_.clear();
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
        lang_submenu_rows_.push_back(std::move(r));
        cy += row_h + 2;
    }
    lang_submenu_rect_ = Rect{sub_x, sub_y, sub_w, sub_h};
}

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

bool TopBar::handle_event(const SDL_Event& e) {
    if (e.type == SDL_MOUSEMOTION) {
        Rect hit{whale_rect_.x - 4, whale_rect_.y - 4, whale_rect_.w + 8, whale_rect_.h + 8};
        whale_hovered_ = (!dropdown_open() && hit.contains(e.motion.x, e.motion.y));
    }

    // 1. Root Switcher Dropdown (+ item right-click context menu with numeric scan depth 0..10)
    if (dropdown_open_) {
        if (root_ctx_open_ && e.type == SDL_KEYDOWN) {
            const SDL_Keycode sym = e.key.keysym.sym;
            if (sym == SDLK_ESCAPE) {
                if (root_ctx_editing_) {
                    root_ctx_editing_ = false;
                    root_ctx_edit_buf_.clear();
                } else {
                    close_root_context_menu();
                }
                return true;
            }
            if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                commit_root_ctx_depth_edit();
                return true;
            }
            if (sym == SDLK_BACKSPACE) {
                if (!root_ctx_editing_) {
                    root_ctx_editing_ = true;
                    root_ctx_edit_buf_ = std::to_string(root_ctx_depth_);
                }
                if (!root_ctx_edit_buf_.empty()) root_ctx_edit_buf_.pop_back();
                return true;
            }
            if (sym == SDLK_LEFT || sym == SDLK_DOWN || sym == SDLK_MINUS || sym == SDLK_KP_MINUS) {
                apply_root_ctx_depth(root_ctx_depth_ - 1);
                return true;
            }
            if (sym == SDLK_RIGHT || sym == SDLK_UP || sym == SDLK_PLUS || sym == SDLK_EQUALS ||
                sym == SDLK_KP_PLUS) {
                apply_root_ctx_depth(root_ctx_depth_ + 1);
                return true;
            }
            int digit = -1;
            if (sym >= SDLK_0 && sym <= SDLK_9) digit = static_cast<int>(sym - SDLK_0);
            else if (sym >= SDLK_KP_1 && sym <= SDLK_KP_9) digit = 1 + static_cast<int>(sym - SDLK_KP_1);
            else if (sym == SDLK_KP_0) digit = 0;
            if (digit >= 0) {
                if (!root_ctx_editing_) {
                    root_ctx_editing_ = true;
                    root_ctx_edit_buf_.clear();
                }
                if (root_ctx_edit_buf_.size() < 2) {
                    root_ctx_edit_buf_.push_back(static_cast<char>('0' + digit));
                } else {
                    root_ctx_edit_buf_.assign(1, static_cast<char>('0' + digit));
                }
                return true;
            }
            return true;
        }

        if (e.type == SDL_MOUSEMOTION) {
            if (root_ctx_open_) {
                root_ctx_hover_part_ = 0;
                if (root_ctx_minus_rect_.contains(e.motion.x, e.motion.y)) {
                    root_ctx_hover_part_ = 1;
                } else if (root_ctx_val_rect_.contains(e.motion.x, e.motion.y)) {
                    root_ctx_hover_part_ = 2;
                } else if (root_ctx_plus_rect_.contains(e.motion.x, e.motion.y)) {
                    root_ctx_hover_part_ = 3;
                } else if (root_ctx_item_rect_.contains(e.motion.x, e.motion.y)) {
                    root_ctx_hover_part_ = 4;
                }
                if (root_ctx_rect_.contains(e.motion.x, e.motion.y)) return true;
            }
            dropdown_hover_row_ = -1;
            dropdown_hover_remove_ = false;
            for (size_t i = 0; i < dropdown_rows_.size(); ++i) {
                if (dropdown_rows_[i].row_rect.contains(e.motion.x, e.motion.y)) {
                    dropdown_hover_row_ = static_cast<int>(i);
                    dropdown_hover_remove_ =
                        dropdown_rows_[i].removable &&
                        dropdown_rows_[i].remove_rect.contains(e.motion.x, e.motion.y);
                    break;
                }
            }
            if (dropdown_rect_.contains(e.motion.x, e.motion.y)) return true;
        } else if (e.type == SDL_MOUSEBUTTONDOWN) {
            if (root_ctx_open_) {
                if (e.button.button == SDL_BUTTON_LEFT) {
                    if (root_ctx_minus_rect_.contains(e.button.x, e.button.y)) {
                        apply_root_ctx_depth(root_ctx_depth_ - 1);
                        return true;
                    }
                    if (root_ctx_plus_rect_.contains(e.button.x, e.button.y)) {
                        apply_root_ctx_depth(root_ctx_depth_ + 1);
                        return true;
                    }
                    if (root_ctx_val_rect_.contains(e.button.x, e.button.y)) {
                        root_ctx_editing_ = true;
                        root_ctx_edit_buf_.clear();
                        return true;
                    }
                    if (root_ctx_item_rect_.contains(e.button.x, e.button.y)) {
                        commit_root_ctx_depth_edit();
                        const int target_idx = root_ctx_root_index_;
                        const bool target_temp = root_ctx_is_temp_;
                        close_root_context_menu();
                        if (target_temp) {
                            if (cb_.on_pin_temp_root) cb_.on_pin_temp_root(target_idx);
                        } else {
                            if (cb_.on_remove_root) cb_.on_remove_root(target_idx);
                        }
                        return true;
                    }
                }
                if (root_ctx_rect_.contains(e.button.x, e.button.y)) {
                    commit_root_ctx_depth_edit();
                    return true;
                }
                // Right-clicking another directory row immediately moves the context menu there
                if (e.button.button == SDL_BUTTON_RIGHT &&
                    dropdown_rect_.contains(e.button.x, e.button.y)) {
                    commit_root_ctx_depth_edit();
                    for (const auto& row : dropdown_rows_) {
                        if (row.row_rect.contains(e.button.x, e.button.y) && row.root_index >= 0) {
                            int cur_d = (static_cast<size_t>(row.root_index) < root_depths_.size())
                                            ? root_depths_[static_cast<size_t>(row.root_index)]
                                            : 1;
                            open_root_context_menu(row.root_index, row.is_temp, cur_d,
                                                   e.button.x, e.button.y);
                            return true;
                        }
                    }
                    close_root_context_menu();
                    return true;
                }
                commit_root_ctx_depth_edit();
                close_root_context_menu();
                if (!dropdown_rect_.contains(e.button.x, e.button.y) &&
                    !btn_root_switcher_.bounds().contains(e.button.x, e.button.y)) {
                    close_dropdown();
                }
                return true;
            }

            if (e.button.button == SDL_BUTTON_RIGHT) {
                if (dropdown_rect_.contains(e.button.x, e.button.y)) {
                    for (const auto& row : dropdown_rows_) {
                        if (row.row_rect.contains(e.button.x, e.button.y)) {
                            if (row.root_index >= 0) {
                                int cur_d = (static_cast<size_t>(row.root_index) < root_depths_.size())
                                                ? root_depths_[static_cast<size_t>(row.root_index)]
                                                : 1;
                                open_root_context_menu(row.root_index, row.is_temp, cur_d,
                                                       e.button.x, e.button.y);
                            }
                            return true;
                        }
                    }
                    return true;
                }
                close_dropdown();
                return true;
            }

            if (e.button.button == SDL_BUTTON_LEFT) {
                if (dropdown_rect_.contains(e.button.x, e.button.y)) {
                    for (const auto& row : dropdown_rows_) {
                        if (row.row_rect.contains(e.button.x, e.button.y)) {
                            if (row.removable && row.remove_rect.contains(e.button.x, e.button.y)) {
                                if (cb_.on_remove_root) cb_.on_remove_root(row.root_index);
                            } else if (row.root_index == -2) {
                                close_dropdown();
                                if (cb_.on_add_folder) cb_.on_add_folder();
                            } else {
                                close_dropdown();
                                if (cb_.on_select_root) cb_.on_select_root(row.root_index);
                            }
                            return true;
                        }
                    }
                    return true;
                } else if (!btn_root_switcher_.bounds().contains(e.button.x, e.button.y)) {
                    close_dropdown();
                    return true;
                }
            } else {
                // Consume middle/other clicks so nothing passes through the open directory list
                if (!dropdown_rect_.contains(e.button.x, e.button.y)) {
                    close_dropdown();
                }
                return true;
            }
        } else if (e.type == SDL_MOUSEBUTTONUP) {
            if (dropdown_rect_.contains(e.button.x, e.button.y) ||
                (root_ctx_open_ && root_ctx_rect_.contains(e.button.x, e.button.y))) {
                return true;
            }
        } else if (e.type == SDL_MOUSEWHEEL) {
            if (root_ctx_open_ && e.wheel.y != 0) {
                apply_root_ctx_depth(root_ctx_depth_ + (e.wheel.y > 0 ? 1 : -1));
            }
            return true;
        }
    }

    // 2. Hamburger Menu Popover (+ Language & Comic/Scroll Sub-Menus)
    if (menu_open_) {
        if (e.type == SDL_MOUSEMOTION) {
            lang_submenu_hover_ = -1;
            reader_submenu_hover_ = -1;
            if (lang_submenu_open_ && lang_submenu_rect_.contains(e.motion.x, e.motion.y)) {
                for (size_t i = 0; i < lang_submenu_rows_.size(); ++i) {
                    if (lang_submenu_rows_[i].rect.contains(e.motion.x, e.motion.y)) {
                        lang_submenu_hover_ = static_cast<int>(i);
                        break;
                    }
                }
                return true;
            }
            if (reader_submenu_open_ && reader_submenu_rect_.contains(e.motion.x, e.motion.y)) {
                for (size_t i = 0; i < reader_submenu_rows_.size(); ++i) {
                    if (reader_submenu_rows_[i].rect.contains(e.motion.x, e.motion.y)) {
                        reader_submenu_hover_ = static_cast<int>(i);
                        break;
                    }
                }
                return true;
            }

            menu_hover_row_ = -1;
            for (size_t i = 0; i < menu_rows_.size(); ++i) {
                if (menu_rows_[i].rect.contains(e.motion.x, e.motion.y)) {
                    menu_hover_row_ = static_cast<int>(i);
                    if (menu_rows_[i].id == kMenuLanguage) {
                        lang_submenu_open_ = true;
                        reader_submenu_open_ = false;
                        rebuild_lang_submenu_rows(menu_rows_[i].rect.y);
                    } else if (menu_rows_[i].id == kMenuComicScrollSub) {
                        reader_submenu_open_ = true;
                        lang_submenu_open_ = false;
                        rebuild_reader_submenu_rows(menu_rows_[i].rect.y);
                    } else {
                        lang_submenu_open_ = false;
                        reader_submenu_open_ = false;
                    }
                    break;
                }
            }
            if (menu_rect_.contains(e.motion.x, e.motion.y)) return true;
        } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            if (lang_submenu_open_ && lang_submenu_rect_.contains(e.button.x, e.button.y)) {
                for (const auto& lrow : lang_submenu_rows_) {
                    if (lrow.rect.contains(e.button.x, e.button.y)) {
                        std::string code = lrow.code;
                        close_dropdown();
                        if (cb_.on_select_language) cb_.on_select_language(code);
                        return true;
                    }
                }
                return true;
            }
            if (reader_submenu_open_ && reader_submenu_rect_.contains(e.button.x, e.button.y)) {
                for (const auto& rrow : reader_submenu_rows_) {
                    if (rrow.rect.contains(e.button.x, e.button.y)) {
                        int rid = rrow.id;
                        if (rid == kMenuComicMargin) {
                            if (cb_.on_cycle_reader_margin) cb_.on_cycle_reader_margin();
                        } else if (rid == kMenuMangaRtl) {
                            if (cb_.on_toggle_manga_rtl) cb_.on_toggle_manga_rtl();
                        } else if (rid == kMenuReverseScroll) {
                            if (cb_.on_toggle_reverse_scroll) cb_.on_toggle_reverse_scroll();
                        } else if (rid == kMenuReverseZoom) {
                            if (cb_.on_toggle_reverse_zoom) cb_.on_toggle_reverse_zoom();
                        } else if (rid == kMenuTouchMomentum) {
                            if (cb_.on_cycle_touch_momentum) cb_.on_cycle_touch_momentum();
                        }
                        rebuild_reader_submenu_rows(reader_submenu_anchor_y_);
                        return true;
                    }
                }
                return true;
            }

            if (menu_rect_.contains(e.button.x, e.button.y)) {
                for (const auto& row : menu_rows_) {
                    if (row.rect.contains(e.button.x, e.button.y)) {
                        int id = row.id;
                        if (id >= kMenuDeviceBase) {
                            size_t di = static_cast<size_t>(id - kMenuDeviceBase);
                            close_dropdown();
                            if (di < devices_.size() && cb_.on_open_device_import) {
                                cb_.on_open_device_import(devices_[di]);
                            }
                        } else if (id == kMenuImportFolder) {
                            close_dropdown();
                            if (cb_.on_open_folder_import) cb_.on_open_folder_import();
                        } else if (id == kMenuSlideshow) {
                            close_dropdown();
                            if (cb_.on_toggle_slideshow) cb_.on_toggle_slideshow();
                        } else if (id == kMenuSlideSpeed) {
                            if (cb_.on_cycle_slideshow_speed) cb_.on_cycle_slideshow_speed();
                            rebuild_menu_rows();
                        } else if (id == kMenuFilter) {
                            close_dropdown();
                            if (cb_.on_toggle_filter) cb_.on_toggle_filter();
                        } else if (id == kMenuSelectPhotos) {
                            close_dropdown();
                            if (cb_.on_enter_select_mode) cb_.on_enter_select_mode();
                        } else if (id == kMenuRegisterApp) {
                            close_dropdown();
                            if (cb_.on_register_default_app) cb_.on_register_default_app();
                        } else if (id == kMenuCheckUpdates) {
                            close_dropdown();
                            if (cb_.on_check_updates) cb_.on_check_updates();
                        } else if (id == kMenuSaveEmail) {
                            close_dropdown();
                            if (cb_.on_save_email_copy) cb_.on_save_email_copy();
                        } else if (id == kMenuSetWallpaper) {
                            close_dropdown();
                            if (cb_.on_set_wallpaper) cb_.on_set_wallpaper();
                        } else if (id == kMenuLanguage) {
                            lang_submenu_open_ = !lang_submenu_open_;
                            if (lang_submenu_open_) {
                                reader_submenu_open_ = false;
                                rebuild_lang_submenu_rows(row.rect.y);
                            }
                        } else if (id == kMenuComicScrollSub) {
                            reader_submenu_open_ = !reader_submenu_open_;
                            if (reader_submenu_open_) {
                                lang_submenu_open_ = false;
                                rebuild_reader_submenu_rows(row.rect.y);
                            }
                        } else if (id == kMenuRememberLight) {
                            if (cb_.on_toggle_remember_light_level) cb_.on_toggle_remember_light_level();
                            rebuild_menu_rows();
                        } else if (id == kMenuFileManager) {
                            if (cb_.on_toggle_file_manager) cb_.on_toggle_file_manager();
                            rebuild_menu_rows();
                        } else if (id == kMenuFramelessTiles) {
                            if (cb_.on_toggle_frameless_tiles) cb_.on_toggle_frameless_tiles();
                            rebuild_menu_rows();
                        } else if (id == kMenuDarkTheme) {
                            if (cb_.on_toggle_theme) cb_.on_toggle_theme();
                            rebuild_menu_rows();
                        } else if (id == kMenuCopyImage) {
                            close_dropdown();
                            if (cb_.on_copy_image) cb_.on_copy_image();
                        } else if (id == kMenuPrintImage) {
                            close_dropdown();
                            if (cb_.on_print_image) cb_.on_print_image();
                        } else if (id == kMenuRevealFolder) {
                            close_dropdown();
                            if (cb_.on_reveal_in_folder) cb_.on_reveal_in_folder();
                        } else if (id == kMenuTrashImage) {
                            close_dropdown();
                            if (cb_.on_trash_image) cb_.on_trash_image();
                        }
                        return true;
                    }
                }
                return true;
            } else if (!btn_menu_.bounds().contains(e.button.x, e.button.y)) {
                close_dropdown();
                return true;
            }
        } else if (e.type == SDL_MOUSEBUTTONDOWN) {
            if (!menu_rect_.contains(e.button.x, e.button.y) &&
                !(lang_submenu_open_ && lang_submenu_rect_.contains(e.button.x, e.button.y)) &&
                !(reader_submenu_open_ && reader_submenu_rect_.contains(e.button.x, e.button.y))) {
                close_dropdown();
            }
            return true;
        }
    }

    // 3. Import Options Popover
    if (import_opts_open_) {
        if (e.type == SDL_MOUSEMOTION) {
            imp_opts_hover_ = -1;
            if (imp_dest_btn_rect_.contains(e.motion.x, e.motion.y)) imp_opts_hover_ = 0;
            else if (imp_sub_toggle_rect_.contains(e.motion.x, e.motion.y)) imp_opts_hover_ = 1;
            else {
                for (int i = 0; i < 3; ++i) {
                    if (imp_naming_rects_[i].contains(e.motion.x, e.motion.y)) imp_opts_hover_ = 2 + i;
                }
            }
            if (import_opts_rect_.contains(e.motion.x, e.motion.y)) return true;
        } else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            if (import_opts_rect_.contains(e.button.x, e.button.y)) {
                if (imp_dest_btn_rect_.contains(e.button.x, e.button.y)) {
                    if (cb_.on_import_choose_dest) cb_.on_import_choose_dest();
                } else if (imp_sub_toggle_rect_.contains(e.button.x, e.button.y)) {
                    if (cb_.on_import_toggle_subfolders) cb_.on_import_toggle_subfolders();
                } else if (import_use_subfolders_) {
                    static const ImportNaming kOpts[3] = {
                        ImportNaming::YearMonthDay,
                        ImportNaming::YearMonth,
                        ImportNaming::YearSlashYMD,
                    };
                    for (int i = 0; i < 3; ++i) {
                        if (imp_naming_rects_[i].contains(e.button.x, e.button.y)) {
                            if (cb_.on_import_set_naming) cb_.on_import_set_naming(kOpts[i]);
                            break;
                        }
                    }
                }
                return true;
            } else if (!btn_imp_opts_.bounds().contains(e.button.x, e.button.y)) {
                close_dropdown();
                return true;
            }
        } else if (e.type == SDL_MOUSEBUTTONDOWN) {
            if (!import_opts_rect_.contains(e.button.x, e.button.y)) {
                close_dropdown();
            }
            return true;
        }
    }

    // 4. PhotoEngine "More v" Popover
    if (edit_more_open_) {
        Widget* adv_widgets[] = {
            &slider_exposure_, &slider_shadows_, &slider_highlights_,
            &slider_sharpen_, &slider_vignette_, &slider_straighten_,
            &btn_preset_[0], &btn_preset_[1], &btn_preset_[2],
            &btn_preset_[3], &btn_preset_[4], &btn_preset_[5],
            &btn_rot_ccw_, &btn_rot_cw_, &btn_flip_h_,
            &btn_undo_, &btn_redo_, &btn_reset_edit_,
        };
        bool was_dragging_adv = slider_exposure_.dragging() || slider_shadows_.dragging() ||
                                slider_highlights_.dragging() || slider_sharpen_.dragging() ||
                                slider_vignette_.dragging() || slider_straighten_.dragging();
        for (Widget* w : adv_widgets) {
            if (w->handle_event(e)) {
                if (was_dragging_adv && e.type == SDL_MOUSEBUTTONUP && cb_.on_edit_commit_history) {
                    cb_.on_edit_commit_history();
                }
                return true;
            }
        }
        if (e.type == SDL_MOUSEBUTTONDOWN) {
            if (edit_more_rect_.contains(e.button.x, e.button.y)) return true;
            if (!btn_edit_more_.bounds().contains(e.button.x, e.button.y)) {
                close_dropdown();
                return true;
            }
        }
    }

    // 5. Regular TopBar & Edit Sub-Bar Widgets
    bool was_dragging_basic = slider_brightness_.dragging() || slider_contrast_.dragging() ||
                              slider_saturation_.dragging() || slider_warmth_.dragging();

    Widget* widgets[] = {
        &btn_back_, &btn_root_switcher_, &btn_add_folder_, &btn_device_import_,
        &btn_sort_, &btn_sort_dir_, &btn_expand_folders_, &btn_file_manager_, &btn_strip_mode_, &slider_thumb_size_,
        &btn_fullscreen_, &btn_theme_, &btn_menu_,
        &btn_win_min_, &btn_win_max_, &btn_win_close_,
        &btn_imp_new_, &btn_imp_all_, &btn_imp_none_, &btn_imp_opts_, &btn_imp_go_,
        &btn_fav_, &btn_info_, &btn_edit_, &btn_fit_,
        &slider_brightness_, &slider_contrast_, &slider_saturation_, &slider_warmth_,
        &btn_auto_enhance_, &btn_edit_more_, &btn_crop_, &btn_crop_aspect_,
        &btn_compare_, &btn_save_copy_,
        &btn_sel_copy_, &btn_sel_move_, &btn_sel_fav_, &btn_sel_trash_, &btn_filter_clear_,
        &btn_filter_kind_[0], &btn_filter_kind_[1], &btn_filter_kind_[2], &btn_filter_kind_[3],
        &btn_prev_chapter_, &btn_next_chapter_,
        &btn_reader_flow_, &btn_reader_margin_,
        &slider_reader_zoom_, &btn_dim_minus_, &btn_dim_plus_,
    };

    for (Widget* w : widgets) {
        if (w->handle_event(e)) {
            if (was_dragging_basic && e.type == SDL_MOUSEBUTTONUP && cb_.on_edit_commit_history) {
                cb_.on_edit_commit_history();
            }
            return true;
        }
    }

    // Consume mouse-DOWN inside non-draggable top bar chrome (edit/filter strips, etc.),
    // while leaving empty main-bar drag space open for window dragging & double-click maximize!
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.y < total_height() &&
        !is_draggable_point(e.button.x, e.button.y)) {
        return true;
    }

    return false;
}

bool TopBar::wants_hand_cursor() const noexcept {
    if (dropdown_open_ && root_ctx_open_ && root_ctx_hover_part_ > 0) return true;
    if (dropdown_open_ && dropdown_hover_row_ >= 0) return true;
    if (menu_open_ && menu_hover_row_ >= 0) return true;
    if (menu_open_ && lang_submenu_open_ && lang_submenu_hover_ >= 0) return true;
    if (menu_open_ && reader_submenu_open_ && reader_submenu_hover_ >= 0) return true;
    if (import_opts_open_ && imp_opts_hover_ >= 0) return true;

    const Widget* widgets[] = {
        &btn_back_, &btn_root_switcher_, &btn_add_folder_, &btn_device_import_,
        &btn_sort_, &btn_sort_dir_, &btn_expand_folders_, &btn_file_manager_, &btn_strip_mode_, &slider_thumb_size_,
        &btn_fullscreen_, &btn_theme_, &btn_menu_,
        &btn_win_min_, &btn_win_max_, &btn_win_close_,
        &btn_imp_new_, &btn_imp_all_, &btn_imp_none_, &btn_imp_opts_, &btn_imp_go_,
        &btn_fav_, &btn_info_, &btn_edit_, &btn_fit_,
        &slider_brightness_, &slider_contrast_, &slider_saturation_, &slider_warmth_,
        &btn_auto_enhance_, &btn_edit_more_, &btn_crop_, &btn_crop_aspect_,
        &btn_compare_, &btn_save_copy_,
        &slider_exposure_, &slider_shadows_, &slider_highlights_,
        &slider_sharpen_, &slider_vignette_, &slider_straighten_,
        &btn_preset_[0], &btn_preset_[1], &btn_preset_[2],
        &btn_preset_[3], &btn_preset_[4], &btn_preset_[5],
        &btn_rot_ccw_, &btn_rot_cw_, &btn_flip_h_,
        &btn_undo_, &btn_redo_, &btn_reset_edit_,
        &btn_sel_copy_, &btn_sel_move_, &btn_sel_fav_, &btn_sel_trash_, &btn_filter_clear_,
        &btn_filter_kind_[0], &btn_filter_kind_[1], &btn_filter_kind_[2], &btn_filter_kind_[3],
        &btn_prev_chapter_, &btn_next_chapter_,
        &btn_reader_flow_, &btn_reader_margin_,
        &slider_reader_zoom_, &btn_dim_minus_, &btn_dim_plus_,
    };
    for (const Widget* w : widgets) {
        if (w->wants_hand_cursor()) return true;
    }
    return false;
}

void TopBar::render(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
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
    btn_back_.render(r, theme, fonts);
    btn_root_switcher_.render(r, theme, fonts);
    btn_add_folder_.render(r, theme, fonts);
    btn_device_import_.render(r, theme, fonts);
    btn_sort_.render(r, theme, fonts);
    btn_sort_dir_.render(r, theme, fonts);
    btn_expand_folders_.render(r, theme, fonts);
    btn_file_manager_.render(r, theme, fonts);
    btn_strip_mode_.render(r, theme, fonts);
    slider_thumb_size_.render(r, theme, fonts);
    btn_imp_new_.render(r, theme, fonts);
    btn_imp_all_.render(r, theme, fonts);
    btn_imp_none_.render(r, theme, fonts);
    btn_imp_opts_.render(r, theme, fonts);
    btn_imp_go_.render(r, theme, fonts);
    btn_fav_.render(r, theme, fonts);
    btn_info_.render(r, theme, fonts);
    btn_edit_.render(r, theme, fonts);
    btn_fit_.render(r, theme, fonts);
    btn_sel_copy_.render(r, theme, fonts);
    btn_sel_move_.render(r, theme, fonts);
    btn_sel_fav_.render(r, theme, fonts);
    btn_sel_trash_.render(r, theme, fonts);
    btn_prev_chapter_.render(r, theme, fonts);
    btn_next_chapter_.render(r, theme, fonts);
    btn_reader_flow_.render(r, theme, fonts);
    btn_reader_margin_.render(r, theme, fonts);
    slider_reader_zoom_.render(r, theme, fonts);
    btn_dim_minus_.render(r, theme, fonts);
    btn_dim_plus_.render(r, theme, fonts);
    btn_fullscreen_.render(r, theme, fonts);
    btn_theme_.render(r, theme, fonts);
    btn_menu_.render(r, theme, fonts);
    if (win_sep_x_ > 0) {
        ui_draw::fill_rect(r, Rect{win_sep_x_, (kMainHeight - 20) / 2, 1, 20}, theme.topbar_border);
    }
    btn_win_min_.render(r, theme, fonts);
    btn_win_max_.render(r, theme, fonts);
    btn_win_close_.render(r, theme, fonts);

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
        btn_filter_clear_.render(r, theme, fonts);
        for (int i = 0; i < 4; ++i) btn_filter_kind_[i].render(r, theme, fonts);

        int count_x = btn_filter_kind_[3].bounds().x + btn_filter_kind_[3].bounds().w + 10;
        std::string cnt = std::to_string(filter_shown_) + " / " + std::to_string(filter_total_);
        int cw = 0, ch = 0;
        fonts.measure(cnt, 13, cw, ch);
        fonts.draw_text(r, cnt, count_x,
                        filter_box_rect_.y + (filter_box_rect_.h - ch) / 2, 13, theme.text_muted);
    }

    // Edit sub-bar
    if (mode_ == TopBarMode::Lightbox && edit_open_) {
        ui_draw::fill_rect(r, Rect{0, kMainHeight, window_w_, kEditStripHeight}, theme.topbar_bg);
        ui_draw::fill_rect(r, Rect{0, kMainHeight + kEditStripHeight - 1, window_w_, 1},
                           theme.topbar_border);

        slider_brightness_.render(r, theme, fonts);
        slider_contrast_.render(r, theme, fonts);
        slider_saturation_.render(r, theme, fonts);
        slider_warmth_.render(r, theme, fonts);
        btn_auto_enhance_.render(r, theme, fonts);
        btn_edit_more_.render(r, theme, fonts);
        btn_crop_.render(r, theme, fonts);
        btn_crop_aspect_.render(r, theme, fonts);
        btn_compare_.render(r, theme, fonts);
        btn_save_copy_.render(r, theme, fonts);
    }

    // Floating Popover 1: Root Switcher Dropdown
    if (dropdown_open_) {
        ui_draw::fill_rounded_rect(
            r, Rect{dropdown_rect_.x + 2, dropdown_rect_.y + 4, dropdown_rect_.w, dropdown_rect_.h},
            9, Color{0, 0, 0, 95});
        ui_draw::fill_rounded_rect(r, dropdown_rect_, 9, theme.topbar_bg);
        ui_draw::draw_rounded_rect(r, dropdown_rect_, 9, theme.card_border);

        for (size_t i = 0; i < dropdown_rows_.size(); ++i) {
            const auto& row = dropdown_rows_[i];
            const bool is_hover = (static_cast<int>(i) == dropdown_hover_row_);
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
                Color xc = (is_hover && dropdown_hover_remove_) ? Color{235, 100, 100, 255}
                                                                : theme.text_muted;
                vector_icons::draw(r, IconKind::Reset,
                                   Rect{row.remove_rect.x + 5, row.remove_rect.y + 5, 14, 14}, xc);
            }
        }

        if (root_ctx_open_) {
            ui_draw::fill_rounded_rect(
                r, Rect{root_ctx_rect_.x + 2, root_ctx_rect_.y + 4, root_ctx_rect_.w, root_ctx_rect_.h},
                8, Color{0, 0, 0, 115});
            ui_draw::fill_rounded_rect(r, root_ctx_rect_, 8, theme.topbar_bg);
            ui_draw::draw_rounded_rect(r, root_ctx_rect_, 8, theme.accent.with_alpha(160));

            // Row 1: Numeric Scan Depth control (0..10)
            const std::string depth_lbl = tr("ctx.scan_depth", "Scan depth");
            int dlw = 0, dlh = 0;
            fonts.measure(depth_lbl, 13, dlw, dlh);
            int dl_max = std::max(40, root_ctx_minus_rect_.x - (root_ctx_depth_row_rect_.x + 10) - 6);
            fonts.draw_text_ellipsized(
                r, depth_lbl, root_ctx_depth_row_rect_.x + 10,
                root_ctx_depth_row_rect_.y + (root_ctx_depth_row_rect_.h - dlh) / 2,
                dl_max, 13, theme.text);

            const bool can_dec = (root_ctx_depth_ > kMinScanDepth);
            const bool can_inc = (root_ctx_depth_ < kMaxScanDepth);
            ui_draw::fill_rounded_rect(
                r, root_ctx_minus_rect_, 5,
                (can_dec && root_ctx_hover_part_ == 1) ? theme.button_hover : theme.button_bg);
            ui_draw::draw_rounded_rect(r, root_ctx_minus_rect_, 5, theme.topbar_border);
            int mw = 0, mh = 0;
            fonts.measure("-", 14, mw, mh);
            fonts.draw_text(r, "-", root_ctx_minus_rect_.x + (root_ctx_minus_rect_.w - mw) / 2,
                            root_ctx_minus_rect_.y + (root_ctx_minus_rect_.h - mh) / 2 - 1,
                            14, can_dec ? theme.text : theme.text_muted.with_alpha(110));

            ui_draw::fill_rounded_rect(r, root_ctx_val_rect_, 5, theme.bg);
            ui_draw::draw_rounded_rect(
                r, root_ctx_val_rect_, 5,
                (root_ctx_editing_ || root_ctx_hover_part_ == 2) ? theme.accent : theme.topbar_border);
            const std::string val_txt =
                root_ctx_editing_ ? (root_ctx_edit_buf_ + "|") : std::to_string(root_ctx_depth_);
            int vw = 0, vh = 0;
            fonts.measure(val_txt, 13, vw, vh);
            fonts.draw_text(r, val_txt, root_ctx_val_rect_.x + (root_ctx_val_rect_.w - vw) / 2,
                            root_ctx_val_rect_.y + (root_ctx_val_rect_.h - vh) / 2,
                            13, root_ctx_editing_ ? theme.accent : theme.text);

            ui_draw::fill_rounded_rect(
                r, root_ctx_plus_rect_, 5,
                (can_inc && root_ctx_hover_part_ == 3) ? theme.button_hover : theme.button_bg);
            ui_draw::draw_rounded_rect(r, root_ctx_plus_rect_, 5, theme.topbar_border);
            int pw = 0, ph = 0;
            fonts.measure("+", 14, pw, ph);
            fonts.draw_text(r, "+", root_ctx_plus_rect_.x + (root_ctx_plus_rect_.w - pw) / 2,
                            root_ctx_plus_rect_.y + (root_ctx_plus_rect_.h - ph) / 2 - 1,
                            14, can_inc ? theme.text : theme.text_muted.with_alpha(110));

            // Hairline divider
            const int sep_y = root_ctx_depth_row_rect_.y + root_ctx_depth_row_rect_.h + 3;
            ui_draw::fill_rect(r, Rect{root_ctx_rect_.x + 10, sep_y, root_ctx_rect_.w - 20, 1},
                               theme.topbar_border);

            // Row 2: Add to Folder List (temp) or Remove from List (saved)
            if (root_ctx_hover_part_ == 4) {
                Color hbg = root_ctx_is_temp_ ? theme.button_hover : Color{195, 68, 68, 55};
                ui_draw::fill_rounded_rect(r, root_ctx_item_rect_, 6, hbg);
            }
            const std::string lbl = root_ctx_is_temp_
                                        ? tr("ctx.add_to_folders", "Add to Folder List")
                                        : tr("ctx.remove_from_list", "Remove from List");
            const Color lcol = root_ctx_is_temp_
                                   ? theme.accent
                                   : (root_ctx_hover_part_ == 4 ? Color{240, 110, 110, 255} : theme.text);
            int lw = 0, lh = 0;
            fonts.measure(lbl, 13, lw, lh);
            fonts.draw_text_ellipsized(r, lbl, root_ctx_item_rect_.x + 10,
                                       root_ctx_item_rect_.y + (root_ctx_item_rect_.h - lh) / 2,
                                       root_ctx_item_rect_.w - 16, 13, lcol);
        }
    }

    // Floating Popover 2: PhotoEngine "More v" Advanced Editing Dropdown
    if (edit_more_open_) {
        ui_draw::fill_rounded_rect(
            r, Rect{edit_more_rect_.x + 2, edit_more_rect_.y + 4, edit_more_rect_.w, edit_more_rect_.h},
            10, Color{0, 0, 0, 110});
        ui_draw::fill_rounded_rect(r, edit_more_rect_, 10, theme.topbar_bg);
        ui_draw::draw_rounded_rect(r, edit_more_rect_, 10, theme.card_border);

        slider_exposure_.render(r, theme, fonts);
        slider_shadows_.render(r, theme, fonts);
        slider_highlights_.render(r, theme, fonts);
        slider_sharpen_.render(r, theme, fonts);
        slider_vignette_.render(r, theme, fonts);
        slider_straighten_.render(r, theme, fonts);
        for (int i = 0; i < 6; ++i) btn_preset_[i].render(r, theme, fonts);
        btn_rot_ccw_.render(r, theme, fonts);
        btn_rot_cw_.render(r, theme, fonts);
        btn_flip_h_.render(r, theme, fonts);
        btn_undo_.render(r, theme, fonts);
        btn_redo_.render(r, theme, fonts);
        btn_reset_edit_.render(r, theme, fonts);
    }

    // Floating Popover 3: Import Options Dropdown
    if (import_opts_open_) {
        ui_draw::fill_rounded_rect(
            r, Rect{import_opts_rect_.x + 2, import_opts_rect_.y + 4,
                    import_opts_rect_.w, import_opts_rect_.h},
            10, Color{0, 0, 0, 110});
        ui_draw::fill_rounded_rect(r, import_opts_rect_, 10, theme.topbar_bg);
        ui_draw::draw_rounded_rect(r, import_opts_rect_, 10, theme.card_border);

        // Destination folder row
        std::string dest_name = import_dest_dir_.filename().empty()
                                    ? path_generic_utf8(import_dest_dir_)
                                    : path_filename_utf8(import_dest_dir_);
        std::string dest_label = tr_fmt("import.to", dest_name);
        fonts.draw_text_ellipsized(r, dest_label, import_opts_rect_.x + 14,
                                   import_opts_rect_.y + 18,
                                   import_opts_rect_.w - 114, 14, theme.text);

        ui_draw::fill_rounded_rect(r, imp_dest_btn_rect_, 6,
                                   imp_opts_hover_ == 0 ? theme.button_hover : theme.button_bg);
        ui_draw::draw_rounded_rect(r, imp_dest_btn_rect_, 6, theme.card_border);
        const std::string chg_lbl = tr("btn.change");
        int cw = 0, ch = 0;
        fonts.measure(chg_lbl, 13, cw, ch);
        fonts.draw_text(r, chg_lbl,
                        imp_dest_btn_rect_.x + (imp_dest_btn_rect_.w - cw) / 2,
                        imp_dest_btn_rect_.y + (imp_dest_btn_rect_.h - ch) / 2, 13, theme.text);

        // Organize into subfolders tick box row
        if (imp_opts_hover_ == 1) {
            ui_draw::fill_rounded_rect(r, imp_sub_toggle_rect_, 6, theme.button_hover);
        }
        Rect chk{imp_sub_toggle_rect_.x + 6, imp_sub_toggle_rect_.y + 7, 20, 20};
        if (import_use_subfolders_) {
            ui_draw::fill_rounded_rect(r, chk, 5, theme.accent);
            vector_icons::draw(r, IconKind::Save, Rect{chk.x + 3, chk.y + 3, 14, 14},
                               theme.text_on_accent);
        } else {
            ui_draw::draw_rounded_rect(r, chk, 5, theme.text_muted);
        }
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
                bool hov = (imp_opts_hover_ == 2 + i);
                Color bg = sel ? theme.accent : (hov ? theme.button_hover : theme.button_bg);
                Color fg = sel ? theme.text_on_accent : theme.text;
                ui_draw::fill_rounded_rect(r, imp_naming_rects_[i], 6, bg);
                int lw = 0, lh = 0;
                fonts.measure(kLabels[i], 12, lw, lh);
                fonts.draw_text(r, kLabels[i],
                                imp_naming_rects_[i].x + (imp_naming_rects_[i].w - lw) / 2,
                                imp_naming_rects_[i].y + (imp_naming_rects_[i].h - lh) / 2,
                                12, fg);
            }
        } else {
            fonts.draw_text_ellipsized(r, tr("import.direct_note"),
                                       import_opts_rect_.x + 14, import_opts_rect_.y + 114,
                                       import_opts_rect_.w - 28, 12, theme.text_muted);
        }
    }

    // Floating Popover 4: Hamburger Menu
    if (menu_open_) {
        ui_draw::fill_rounded_rect(
            r, Rect{menu_rect_.x + 2, menu_rect_.y + 4, menu_rect_.w, menu_rect_.h},
            9, Color{0, 0, 0, 105});
        ui_draw::fill_rounded_rect(r, menu_rect_, 9, theme.topbar_bg);
        ui_draw::draw_rounded_rect(r, menu_rect_, 9, theme.card_border);

        for (size_t i = 0; i < menu_rows_.size(); ++i) {
            const auto& row = menu_rows_[i];
            const bool hov = (static_cast<int>(i) == menu_hover_row_);
            if (hov) {
                Color hbg = row.danger ? Color{140, 42, 48, 220} : theme.button_hover;
                ui_draw::fill_rounded_rect(r, row.rect, 6, hbg);
            }
            Color tc = row.danger ? (hov ? Color{255, 240, 240, 255} : Color{230, 115, 120, 255})
                                  : (row.id >= kMenuDeviceBase ? theme.accent : theme.text);
            int tw = 0, th = 0;
            fonts.measure(row.label, 14, tw, th);
            int max_w = row.rect.w - (row.is_toggle ? 56 : 18);
            fonts.draw_text_ellipsized(r, row.label, row.rect.x + 10,
                                       row.rect.y + (row.rect.h - th) / 2, max_w, 14, tc);

            if (row.is_toggle) {
                const int sw = 36, sh = 18;
                Rect pill{row.rect.x + row.rect.w - sw - 10, row.rect.y + (row.rect.h - sh) / 2,
                          sw, sh};
                ui_draw::fill_rounded_rect(r, pill, sh / 2,
                                           row.toggle_on ? theme.accent : theme.slider_track);
                int kx = row.toggle_on ? (pill.x + pill.w - sh / 2) : (pill.x + sh / 2);
                ui_draw::fill_circle(r, kx, pill.y + sh / 2, 6, Color{248, 252, 255, 255});
            }
        }

        // Language Sub-Menu anchored cleanly to the left of the Hamburger Menu
        if (lang_submenu_open_) {
            ui_draw::fill_rounded_rect(
                r, Rect{lang_submenu_rect_.x + 2, lang_submenu_rect_.y + 4,
                        lang_submenu_rect_.w, lang_submenu_rect_.h},
                9, Color{0, 0, 0, 110});
            ui_draw::fill_rounded_rect(r, lang_submenu_rect_, 9, theme.topbar_bg);
            ui_draw::draw_rounded_rect(r, lang_submenu_rect_, 9, theme.card_border);

            for (size_t i = 0; i < lang_submenu_rows_.size(); ++i) {
                const auto& lr = lang_submenu_rows_[i];
                const bool lhov = (static_cast<int>(i) == lang_submenu_hover_);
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
        if (reader_submenu_open_) {
            ui_draw::fill_rounded_rect(
                r, Rect{reader_submenu_rect_.x + 2, reader_submenu_rect_.y + 4,
                        reader_submenu_rect_.w, reader_submenu_rect_.h},
                9, Color{0, 0, 0, 110});
            ui_draw::fill_rounded_rect(r, reader_submenu_rect_, 9, theme.topbar_bg);
            ui_draw::draw_rounded_rect(r, reader_submenu_rect_, 9, theme.card_border);

            for (size_t i = 0; i < reader_submenu_rows_.size(); ++i) {
                const auto& rr = reader_submenu_rows_[i];
                const bool rhov = (static_cast<int>(i) == reader_submenu_hover_);
                if (rhov) {
                    ui_draw::fill_rounded_rect(r, rr.rect, 6, theme.button_hover);
                }
                int rw = 0, rh = 0;
                fonts.measure(rr.label, 14, rw, rh);
                int max_w = rr.rect.w - (rr.is_toggle ? 56 : 18);
                fonts.draw_text_ellipsized(r, rr.label, rr.rect.x + 10,
                                           rr.rect.y + (rr.rect.h - rh) / 2, max_w, 14,
                                           theme.text);

                if (rr.is_toggle) {
                    const int sw = 36, sh = 18;
                    Rect pill{rr.rect.x + rr.rect.w - sw - 10, rr.rect.y + (rr.rect.h - sh) / 2,
                              sw, sh};
                    ui_draw::fill_rounded_rect(r, pill, sh / 2,
                                               rr.toggle_on ? theme.accent : theme.slider_track);
                    int kx = rr.toggle_on ? (pill.x + pill.w - sh / 2) : (pill.x + sh / 2);
                    ui_draw::fill_circle(r, kx, pill.y + sh / 2, 6, Color{248, 252, 255, 255});
                }
            }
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

            ui_draw::fill_rounded_rect(r, Rect{bx + 2, by + 3, bw, bh}, 8, Color{0, 0, 0, 105});
            ui_draw::fill_rounded_rect(r, bubble, 8, theme.topbar_bg);
            ui_draw::draw_rounded_rect(r, bubble, 8, theme.card_border);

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
            const Button* tip_btns[] = {
                &btn_back_, &btn_add_folder_, &btn_device_import_,
                &btn_sort_, &btn_expand_folders_, &btn_file_manager_, &btn_strip_mode_,
                &btn_sel_copy_, &btn_sel_move_, &btn_sel_fav_, &btn_sel_trash_,
                &btn_imp_opts_, &btn_imp_go_,
                &btn_fav_, &btn_info_, &btn_edit_,
                &btn_reader_flow_, &btn_reader_margin_,
                &btn_fullscreen_, &btn_theme_, &btn_menu_,
                &btn_win_min_, &btn_win_max_, &btn_win_close_,
            };
            for (const Button* b : tip_btns) {
                if (!b->visible() || !b->hovered()) continue;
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
