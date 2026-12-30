#include "app/App.hpp"
#include "core/FramePacer.hpp"
#include "core/I18n.hpp"
#include "core/NaturalSort.hpp"
#include "core/Strings.hpp"
#include "core/Utf8.hpp"
#include "core/Version.hpp"
#include "index/LibraryIndex.hpp"
#include "media/Exif.hpp"
#include "platform/Platform.hpp"
#include "ui/Theme.hpp"
#include "ui/VectorIcons.hpp"

#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace kujira {

namespace fs = std::filesystem;

void App::wire_callbacks() {
    TopBarCallbacks cb;
    wire_root_callbacks(cb);
    wire_gallery_callbacks(cb);
    wire_import_callbacks(cb);
    wire_lightbox_callbacks(cb);
    wire_reader_callbacks(cb);
    topbar_.set_callbacks(std::move(cb));
    wire_view_callbacks();
}

// ---- TopBar callback assembly, split by area (every lambda is a thin delegate) ----

void App::wire_root_callbacks(TopBarCallbacks& cb) {
    cb.on_back = [this]() { navigate_back(); };

    cb.on_select_root = [this](int root_idx) { select_root(root_idx); };

    cb.on_remove_root = [this](int root_idx) { remove_root(root_idx); };

    cb.on_pin_temp_root = [this](int root_idx) { pin_temp_root(root_idx); };

    cb.on_set_root_depth = [this](int root_idx, int depth) { set_root_scan_depth(root_idx, depth); };

    cb.on_add_folder = [this]() { add_folder_via_picker(); };
}

void App::wire_gallery_callbacks(TopBarCallbacks& cb) {

    cb.on_toggle_sort = [this]() { toggle_sort_mode(); };

    cb.on_toggle_sort_direction = [this]() { toggle_sort_direction(); };

    cb.on_toggle_expand_folders = [this]() { cycle_folder_display_mode(); };

    cb.on_select_language = [this](const std::string& code) { select_language(code); };

    cb.on_thumb_size_changed = [this](int px) { set_gallery_thumb_size(px); };

    cb.on_toggle_theme = [this]() { toggle_theme(); };

    cb.on_toggle_frameless_tiles = [this]() { toggle_frameless_tiles(); };

    cb.on_toggle_remember_light_level = [this]() { toggle_remember_light_level(); };

    cb.on_open_strip_reader = [this]() { open_strip_reader_from_button(); };

    cb.on_toggle_filter = [this]() { toggle_filter_bar(!filter_open_); };
    cb.on_clear_filter = [this]() { clear_gallery_filter(); };
    cb.on_filter_kind_changed = [this](GalleryFilterKind kind) { set_gallery_filter_kind(kind); };
    cb.on_enter_select_mode = [this]() { enter_gallery_select_mode(); };
    cb.on_toggle_file_manager = [this]() { toggle_file_manager_mode(); };
    cb.on_batch_copy = [this]() { batch_copy_selected(); };
    cb.on_batch_move = [this]() { batch_move_selected(); };
    cb.on_batch_favorite = [this]() { batch_favorite_selected(); };
    cb.on_batch_trash = [this]() { batch_trash_selected(); };
    cb.on_register_default_app = [this]() { register_default_app(); };
    cb.on_check_updates = [this]() { start_update_check(); };
}

void App::wire_import_callbacks(TopBarCallbacks& cb) {

    // Camera / Folder Import callbacks
    cb.on_open_device_import = [this](const platform::MediaDevice& dev) { open_device_import(dev); };
    cb.on_open_folder_import = [this]() { open_folder_import(); };
    cb.on_import_select_new = [this]() { gallery_.select_new_only(); sync_topbar(); };
    cb.on_import_select_all = [this]() { gallery_.select_all(); sync_topbar(); };
    cb.on_import_select_none = [this]() { gallery_.select_none(); sync_topbar(); };
    cb.on_import_choose_dest = [this]() { choose_import_destination(); };
    cb.on_import_toggle_subfolders = [this]() { toggle_import_subfolders(); };
    cb.on_import_set_naming = [this](ImportNaming naming) { set_import_naming(naming); };
    cb.on_import_start = [this]() { start_async_import(); };
}

void App::wire_lightbox_callbacks(TopBarCallbacks& cb) {

    // Lightbox & Everyday actions
    cb.on_toggle_favorite = [this]() { toggle_favorite_current(); };
    cb.on_toggle_info = [this]() { lightbox_.toggle_info(); topbar_.set_info_active(lightbox_.info_open()); };
    cb.on_toggle_slideshow = [this]() { toggle_slideshow(); };
    cb.on_cycle_slideshow_speed = [this]() { cycle_slideshow_speed(); };
    cb.on_copy_image = [this]() { copy_current_image(); };
    cb.on_print_image = [this]() { print_current_image(); };
    cb.on_save_email_copy = [this]() { save_email_copy_of_current(); };
    cb.on_set_wallpaper = [this]() { set_current_as_wallpaper(); };
    cb.on_reveal_in_folder = [this]() { reveal_current_in_folder(); };
    cb.on_trash_image = [this]() { trash_current_lightbox_image(); };

    // Edit & PhotoEngine callbacks
    cb.on_rotate_ccw = [this]() { lightbox_.rotate_ccw(); };
    cb.on_rotate_cw = [this]() { lightbox_.rotate_cw(); };
    cb.on_toggle_edit = [this]() { toggle_edit_mode(); };
    cb.on_reset_zoom = [this]() { lightbox_.reset_zoom(); };
    cb.on_edit_params_changed = [this](const EditParams& p) { lightbox_.set_edit_params(p, false); };
    cb.on_edit_commit_history = [this]() { lightbox_.commit_edit_history(); };
    cb.on_auto_enhance = [this]() { apply_auto_enhance(); };
    cb.on_select_preset = [this](PhotoPreset preset) { lightbox_.set_preset(preset); };
    cb.on_undo_edit = [this]() { undo_edit(); };
    cb.on_redo_edit = [this]() { redo_edit(); };
    cb.on_toggle_compare = [this]() { toggle_compare_original(); };
    cb.on_toggle_crop = [this]() { toggle_crop_mode(); };
    cb.on_cycle_crop_aspect = [this]() { cycle_crop_aspect(); };
    cb.on_flip_h = [this]() { lightbox_.flip_h(); };
    cb.on_reset_edits = [this]() { reset_edits(); };
    cb.on_save_copy = [this]() { save_edited_copy(); };
}

void App::wire_reader_callbacks(TopBarCallbacks& cb) {

    // Strip / comic reader callbacks
    cb.on_reader_zoom_changed = [this](float z) { set_reader_zoom(z); };
    cb.on_reader_dim_delta = [this](int delta) { strip_reader_.adjust_dimmer(delta); };
    cb.on_toggle_reader_direction = [this]() { toggle_reader_direction(); };
    cb.on_toggle_manga_rtl = [this]() { toggle_manga_rtl(); };
    cb.on_toggle_reverse_scroll = [this]() { toggle_reverse_scroll(); };
    cb.on_toggle_reverse_zoom = [this]() { toggle_reverse_zoom(); };
    cb.on_cycle_touch_momentum = [this]() { cycle_touch_momentum(); };
    cb.on_scroll_speed_delta = [this](ScrollSpeedTarget target, int delta) {
        adjust_scroll_speed(target, delta);
    };
    cb.on_prev_chapter = [this]() { open_sibling_chapter(-1); };
    cb.on_next_chapter = [this]() { open_sibling_chapter(1); };
    cb.on_cycle_reader_margin = [this]() { cycle_reader_margin(); };
    cb.on_toggle_fullscreen = [this]() { toggle_fullscreen(); };
    cb.on_window_minimize = [this]() { minimize_window(); };
    cb.on_window_toggle_maximize = [this]() { toggle_maximize(); };
    cb.on_window_close = [this]() { running_ = false; };
}

void App::wire_view_callbacks() {
    GalleryViewCallbacks gallery_cb;
    gallery_cb.on_activate = [this](size_t index, const GalleryItem& item) { open_gallery_item(index, item); };
    gallery_cb.on_tile_size_changed = [this](int px) { gallery_tile_size_changed(px); };
    gallery_cb.on_toggle_favorite = [this](size_t index, const GalleryItem& item) { gallery_toggle_favorite(index, item); };
    gallery_cb.on_selection_changed = [this](int /*count*/) { sync_topbar(); };
    gallery_cb.on_quick_select = [this](size_t index, bool shift_range) { gallery_quick_select(index, shift_range); };
    gallery_cb.on_ensure_select_mode = [this]() { ensure_gallery_select_mode(); };
    gallery_cb.on_context_action = [this](size_t index, const GalleryItem& item, GalleryContextAction act) { handle_gallery_context_action(index, item, act); };
    gallery_.set_callbacks(std::move(gallery_cb));

    StripReaderCallbacks reader_cb;
    reader_cb.on_zoom_changed = [this](float z) { reader_zoom_changed(z); };
    reader_cb.on_dimmer_changed = [this](int alpha) { reader_dimmer_changed(alpha); };
    strip_reader_.set_callbacks(std::move(reader_cb));

    LightboxViewCallbacks lightbox_cb;
    lightbox_cb.on_changed = [this]() { sync_topbar(); };
    lightbox_cb.on_reveal_folder = [](const fs::path& p) { platform::reveal_in_file_manager(p); };
    lightbox_cb.on_context_action = [this](LightboxContextAction act) { handle_lightbox_context_action(act); };
    lightbox_.set_callbacks(std::move(lightbox_cb));
}

// ---- Actions invoked by the callbacks above (extracted for uniform wiring) ----

void App::select_root(int root_idx) {
    nav_.active_root_index_ = root_idx;
    if (root_idx < static_cast<int>(settings_.indexed_dirs.size())) {
        settings_.active_root_index = root_idx;
        persist_settings();
    }
    nav_.current_subdir_.clear();
    nav_.nav_stack_.clear();
    reload_gallery(true);
}

void App::remove_root(int root_idx) {
    if (root_idx < 0 || root_idx >= static_cast<int>(settings_.indexed_dirs.size())) return;
    const int old_active = nav_.active_root_index_;
    if (settings_.remove_directory(static_cast<size_t>(root_idx))) {
        if (old_active == root_idx) {
            nav_.active_root_index_ = NavigationState::kRootAllSaved;
        } else if (old_active > root_idx) {
            --nav_.active_root_index_;
        }
        persist_settings();
        monitor_.set_roots(all_combined_roots());
        invalidate_scan_cache();
        reload_gallery(true);
        show_toast(tr("toast.folder_removed"));
    }
}

void App::pin_temp_root(int root_idx) {
    const size_t saved_cnt = settings_.indexed_dirs.size();
    if (root_idx < static_cast<int>(saved_cnt)) return;
    const size_t temp_idx = static_cast<size_t>(root_idx) - saved_cnt;
    if (temp_idx >= temp_roots_.size()) return;

    TempRoot tr_item = temp_roots_[temp_idx];
    fs::path dir = tr_item.path;
    const bool was_active = (nav_.active_root_index_ == root_idx);
    temp_roots_.erase(temp_roots_.begin() + static_cast<ptrdiff_t>(temp_idx));
    settings_.add_directory(dir);
    if (tr_item.depth_customized) {
        settings_.set_scan_depth_for(dir, tr_item.scan_depth);
    }

    // Find promoted index in settings_.indexed_dirs
    std::error_code ec;
    fs::path norm = fs::weakly_canonical(dir, ec);
    if (ec) norm = dir;
    const std::string key = path_generic_utf8(norm);
    int new_idx = static_cast<int>(settings_.indexed_dirs.size()) - 1;
    for (size_t i = 0; i < settings_.indexed_dirs.size(); ++i) {
        std::error_code lec;
        fs::path lp = fs::weakly_canonical(settings_.indexed_dirs[i], lec);
        if (lec) lp = settings_.indexed_dirs[i];
        if (path_generic_utf8(lp) == key) {
            new_idx = static_cast<int>(i);
            break;
        }
    }
    if (was_active) {
        nav_.active_root_index_ = new_idx;
        settings_.active_root_index = new_idx;
    } else if (nav_.active_root_index_ >= static_cast<int>(saved_cnt)) {
        // Adjust remaining temp root indices (saved grew by 1, temp erased at temp_idx)
        const size_t cur_t = static_cast<size_t>(nav_.active_root_index_) - saved_cnt;
        if (cur_t < temp_idx) {
            nav_.active_root_index_ = static_cast<int>(settings_.indexed_dirs.size() + cur_t);
        } else {
            nav_.active_root_index_ = static_cast<int>(settings_.indexed_dirs.size() + cur_t - 1);
        }
    }
    persist_settings();
    monitor_.set_roots(all_combined_roots());
    invalidate_scan_cache();
    if (was_active && view_state_ == ViewState::Gallery) {
        reload_gallery(false, gallery_.scroll_y());
    } else {
        sync_topbar();
    }
    queue_background_thumbnails();
    show_toast(tr_fmt("toast.folder_indexed", path_filename_utf8(dir)));
}

void App::set_root_scan_depth(int root_idx, int depth) {
    const int clamped = std::clamp(depth, Settings::kMinScanDepth, Settings::kMaxScanDepth);
    const size_t saved_cnt = settings_.indexed_dirs.size();
    if (root_idx >= 0 && root_idx < static_cast<int>(saved_cnt)) {
        settings_.set_scan_depth_for(settings_.indexed_dirs[static_cast<size_t>(root_idx)], clamped);
        persist_settings();
    } else if (root_idx >= static_cast<int>(saved_cnt) &&
               static_cast<size_t>(root_idx) < saved_cnt + temp_roots_.size()) {
        auto& t = temp_roots_[static_cast<size_t>(root_idx) - saved_cnt];
        t.scan_depth = clamped;
        t.depth_customized = true;
    } else {
        return;
    }
    invalidate_scan_cache();
    if (view_state_ == ViewState::Gallery &&
        (nav_.active_root_index_ == root_idx || nav_.active_root_index_ == NavigationState::kRootAllSaved)) {
        reload_gallery(false, gallery_.scroll_y());
    } else {
        sync_topbar();
    }
    queue_background_thumbnails();
    show_toast(tr_fmt("toast.scan_depth_set", std::to_string(clamped)), 2.0);
}

void App::add_folder_via_picker() {
    fs::path start = settings_.indexed_dirs.empty() ? fs::path{} : settings_.indexed_dirs.front();
    auto picked = platform::pick_folder_dialog("Add Photo Folder — Kujira Image", start);
    if (!picked) {
        show_toast(tr("toast.no_folder_selected"));
        return;
    }
    std::error_code ec;
    fs::path norm = fs::weakly_canonical(*picked, ec);
    if (ec) norm = *picked;
    const std::string norm_key = path_generic_utf8(norm);

    auto find_root_idx = [&](const std::vector<fs::path>& list) -> int {
        for (size_t i = 0; i < list.size(); ++i) {
            std::error_code lec;
            fs::path lp = fs::weakly_canonical(list[i], lec);
            if (lec) lp = list[i];
            if (path_generic_utf8(lp) == norm_key) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };

    // If it was previously a temporary folder, remove the duplicate temp entry
    for (size_t i = 0; i < temp_roots_.size(); ++i) {
        std::error_code lec;
        fs::path lp = fs::weakly_canonical(temp_roots_[i].path, lec);
        if (lec) lp = temp_roots_[i].path;
        if (path_generic_utf8(lp) == norm_key) {
            temp_roots_.erase(temp_roots_.begin() + static_cast<ptrdiff_t>(i));
            break;
        }
    }
    settings_.add_directory(norm);
    int idx = find_root_idx(settings_.indexed_dirs);
    if (idx >= 0) {
        settings_.active_root_index = idx;
        nav_.active_root_index_ = idx;
    }
    monitor_.set_roots(all_combined_roots());
    persist_settings();
    nav_.nav_stack_.clear();
    nav_.current_subdir_.clear();
    view_state_ = ViewState::Gallery;
    invalidate_scan_cache();
    reload_gallery(true);
    queue_background_thumbnails();
    show_toast(tr_fmt("toast.folder_indexed", path_filename_utf8(norm)));
}

void App::toggle_sort_mode() {
    settings_.sort_mode = (settings_.sort_mode == SortMode::Name) ? SortMode::Date : SortMode::Name;
    persist_settings();
    reload_gallery(false);
}

void App::toggle_sort_direction() {
    settings_.sort_reversed = !settings_.sort_reversed;
    persist_settings();
    reload_gallery(false);
    if (settings_.sort_mode == SortMode::Date) {
        show_toast(settings_.sort_reversed ? tr("toast.sort_oldest") : tr("toast.sort_newest"), 2.0);
    } else {
        show_toast(settings_.sort_reversed ? tr("toast.sort_za") : tr("toast.sort_az"), 2.0);
    }
}

void App::cycle_folder_display_mode() {
    if (settings_.folder_mode == FolderDisplayMode::Card) {
        settings_.folder_mode = FolderDisplayMode::Line;
    } else if (settings_.folder_mode == FolderDisplayMode::Line) {
        settings_.folder_mode = FolderDisplayMode::Flat;
    } else {
        settings_.folder_mode = FolderDisplayMode::Card;
    }
    persist_settings();
    reload_gallery(true);
    if (settings_.folder_mode == FolderDisplayMode::Line) {
        show_toast(tr("toast.folders_line"), 2.2);
    } else if (settings_.folder_mode == FolderDisplayMode::Flat) {
        show_toast(tr("toast.folders_flat"), 2.2);
    } else {
        show_toast(tr("toast.folders_card"), 2.2);
    }
}

void App::select_language(const std::string& code) {
    if (I18n::instance().set_language(code)) {
        settings_.language = I18n::instance().current_code();
        persist_settings();
        topbar_.apply_language();
        invalidate_scan_cache();
        if (view_state_ == ViewState::Gallery) {
            double old_y = gallery_.scroll_y();
            reload_gallery(false, old_y);
        } else {
            gallery_.invalidate_layout();
            sync_topbar();
        }
        show_toast(tr_fmt("toast.language_set", I18n::instance().current_name()), 2.4);
    }
}

void App::set_gallery_thumb_size(int px) {
    settings_.thumb_size = px;
    int ww = 0, wh = 0;
    SDL_GetWindowSize(window_, &ww, &wh);
    int vh = std::max(1, wh - topbar_.total_height());
    gallery_.set_tile_size(px, ww, vh, vh * 0.25);
    mark_settings_dirty();
}

void App::toggle_theme() {
    settings_.theme = (settings_.theme == ThemeMode::DarkOcean)
                          ? ThemeMode::LightSeaMist
                          : ThemeMode::DarkOcean;
    topbar_.set_theme_mode(settings_.theme);
    persist_settings();
}

void App::toggle_frameless_tiles() {
    settings_.frameless_gallery_tiles = !settings_.frameless_gallery_tiles;
    gallery_.set_frameless_tiles(settings_.frameless_gallery_tiles);
    topbar_.set_frameless_tiles(settings_.frameless_gallery_tiles);
    persist_settings();
    show_toast(settings_.frameless_gallery_tiles ? tr("toast.frameless_tiles_on")
                                                 : tr("toast.frameless_tiles_off"),
               2.2);
}

void App::toggle_remember_light_level() {
    settings_.remember_light_level = !settings_.remember_light_level;
    if (settings_.remember_light_level) {
        if (view_state_ == ViewState::StripReader) {
            settings_.strip_dimmer = strip_reader_.dimmer_alpha();
        }
        show_toast(tr("toast.light_preserved"));
    } else {
        settings_.strip_dimmer = 0;
        show_toast(tr("toast.light_reset"));
    }
    topbar_.set_remember_light_level(settings_.remember_light_level);
    persist_settings();
}

void App::register_default_app() {
    bool ok = platform::register_file_associations();
    show_toast(ok ? tr("toast.registered_app") : tr("toast.register_app_failed"), 3.8);
}

void App::set_reader_zoom(float z) {
    strip_reader_.set_zoom(z);
    settings_.strip_zoom = strip_reader_.zoom();
    mark_settings_dirty();
}

void App::toggle_reader_direction() {
    settings_.strip_direction = (settings_.strip_direction == StripDirection::Vertical)
                                    ? StripDirection::Horizontal
                                    : StripDirection::Vertical;
    const StripDirection eff = effective_strip_direction();
    strip_reader_.set_direction(eff);
    persist_settings();
    topbar_.set_reader_options(settings_.strip_direction, settings_.strip_page_margin);
    const std::string msg =
        (eff == StripDirection::HorizontalRTL)
            ? tr("toast.comic_rtl")
            : (eff == StripDirection::Horizontal
                   ? tr("toast.comic_horizontal")
                   : tr("toast.comic_vertical"));
    show_toast(msg, 2.0);
}

void App::toggle_manga_rtl() {
    settings_.strip_manga_rtl = !settings_.strip_manga_rtl;
    if (view_state_ == ViewState::StripReader &&
        settings_.strip_direction != StripDirection::Vertical) {
        strip_reader_.set_direction(effective_strip_direction());
    }
    persist_settings();
    sync_scroll_options();
    show_toast(settings_.strip_manga_rtl ? tr("toast.manga_rtl_on")
                                         : tr("toast.manga_rtl_off"),
               2.2);
}

void App::sync_scroll_options() {
    gallery_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom,
                                settings_.touch_momentum, settings_.gallery_wheel_speed,
                                settings_.gallery_touchpad_speed, settings_.touchpad_accel);
    lightbox_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom);
    strip_reader_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom,
                                     settings_.touch_momentum, settings_.comic_wheel_speed,
                                     settings_.comic_touchpad_speed, settings_.touchpad_accel);
    topbar_.set_scroll_options(settings_.strip_manga_rtl, settings_.reverse_scroll,
                               settings_.reverse_zoom, settings_.touch_momentum,
                               settings_.gallery_touchpad_speed, settings_.gallery_wheel_speed,
                               settings_.comic_touchpad_speed, settings_.comic_wheel_speed,
                               settings_.touchpad_accel);
}

void App::toggle_reverse_scroll() {
    settings_.reverse_scroll = !settings_.reverse_scroll;
    persist_settings();
    sync_scroll_options();
    show_toast(settings_.reverse_scroll ? tr("toast.reverse_scroll_on")
                                        : tr("toast.reverse_scroll_off"),
               2.2);
}

void App::toggle_reverse_zoom() {
    settings_.reverse_zoom = !settings_.reverse_zoom;
    persist_settings();
    sync_scroll_options();
    show_toast(settings_.reverse_zoom ? tr("toast.reverse_zoom_on")
                                      : tr("toast.reverse_zoom_off"),
               2.2);
}

void App::cycle_touch_momentum() {
    static constexpr float kPresets[] = {0.0f, 0.8f, 1.5f, 2.2f, 3.0f};
    float next = kPresets[0];
    for (float p : kPresets) {
        if (p > settings_.touch_momentum + 0.05f) {
            next = p;
            break;
        }
    }
    settings_.touch_momentum = next;
    persist_settings();
    sync_scroll_options();
    std::string label;
    if (next <= 0.05f) {
        label = tr("value.off", "Off");
    } else {
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "%.1fx", static_cast<double>(next));
        label = buf;
    }
    show_toast(tr_fmt("toast.touch_momentum", label), 2.2);
}

void App::adjust_scroll_speed(ScrollSpeedTarget target, int delta) {
    float* field = &settings_.gallery_touchpad_speed;
    float min_v = 0.1f;
    float max_v = 3.0f;
    switch (target) {
    case ScrollSpeedTarget::GalleryTouchpad: field = &settings_.gallery_touchpad_speed; min_v = 0.1f; break;
    case ScrollSpeedTarget::GalleryWheel:    field = &settings_.gallery_wheel_speed;    min_v = 0.2f; break;
    case ScrollSpeedTarget::ComicTouchpad:   field = &settings_.comic_touchpad_speed;   min_v = 0.1f; break;
    case ScrollSpeedTarget::ComicWheel:      field = &settings_.comic_wheel_speed;      min_v = 0.2f; break;
    case ScrollSpeedTarget::TouchpadAccel:   field = &settings_.touchpad_accel;         min_v = 0.0f; max_v = 10.0f; break;
    }
    float next = std::round((*field + static_cast<float>(delta) * 0.1f) * 10.0f) / 10.0f;
    *field = std::clamp(next, min_v, max_v);
    persist_settings();
    sync_scroll_options();
}

void App::cycle_reader_margin() {
    static constexpr int kMargins[] = {0, 4, 12, 24, 40};
    int next = kMargins[0];
    for (int m : kMargins) {
        if (m > settings_.strip_page_margin) {
            next = m;
            break;
        }
    }
    settings_.strip_page_margin = next;
    strip_reader_.set_page_margin(next);
    persist_settings();
    topbar_.set_reader_options(settings_.strip_direction, settings_.strip_page_margin);
    show_toast(tr_fmt("toast.comic_margin", std::to_string(next)), 2.0);
}

void App::gallery_tile_size_changed(int px) {
    settings_.thumb_size = px;
    topbar_.set_thumb_size(px);
    mark_settings_dirty();
}

void App::reader_zoom_changed(float z) {
    settings_.strip_zoom = z;
    topbar_.set_reader_zoom(z);
    mark_settings_dirty();
}

void App::reader_dimmer_changed(int alpha) {
    if (settings_.remember_light_level) {
        settings_.strip_dimmer = alpha;
        mark_settings_dirty();
    }
}

void App::start_update_check() {
    if (active_update_check_) {
        show_toast(tr("toast.checking_updates"), 2.2);
        return;
    }
    auto job = std::make_shared<UpdateCheckJob>();
    active_update_check_ = job;
    show_toast(tr("toast.checking_updates"), 2.5);
    bg_pool_.enqueue(50, 0, [job]() {
        auto tag = platform::fetch_latest_github_tag("VibeCoderist/kujira-image");
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->latest_tag = std::move(tag);
        }
        job->finished.store(true, std::memory_order_release);
    });
}

} // namespace kujira
