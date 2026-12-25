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

std::vector<fs::path> App::all_combined_roots() const {
    std::vector<fs::path> all = settings_.indexed_dirs;
    all.reserve(all.size() + temp_roots_.size());
    for (const auto& t : temp_roots_) {
        all.push_back(t.path);
    }
    return all;
}

std::vector<int> App::all_combined_root_depths() const {
    std::vector<int> depths;
    depths.reserve(settings_.indexed_dirs.size() + temp_roots_.size());
    for (const auto& d : settings_.indexed_dirs) {
        depths.push_back(settings_.scan_depth_for(d));
    }
    for (const auto& t : temp_roots_) {
        depths.push_back(std::clamp(t.scan_depth, Settings::kMinScanDepth, Settings::kMaxScanDepth));
    }
    return depths;
}

std::vector<ScanRoot> App::all_combined_scan_roots() const {
    std::vector<ScanRoot> all;
    all.reserve(settings_.indexed_dirs.size() + temp_roots_.size());
    for (const auto& d : settings_.indexed_dirs) {
        all.push_back(ScanRoot{d, settings_.scan_depth_for(d)});
    }
    for (const auto& t : temp_roots_) {
        all.push_back(ScanRoot{t.path, std::clamp(t.scan_depth, Settings::kMinScanDepth, Settings::kMaxScanDepth)});
    }
    return all;
}

std::vector<ScanRoot> App::effective_scan_roots() const {
    const size_t saved_cnt = settings_.indexed_dirs.size();
    if (active_root_index_ >= 0 && active_root_index_ < static_cast<int>(saved_cnt)) {
        const fs::path& p = settings_.indexed_dirs[static_cast<size_t>(active_root_index_)];
        return {ScanRoot{p, settings_.scan_depth_for(p)}};
    }
    if (active_root_index_ >= static_cast<int>(saved_cnt) &&
        static_cast<size_t>(active_root_index_) < saved_cnt + temp_roots_.size()) {
        const auto& t = temp_roots_[static_cast<size_t>(active_root_index_) - saved_cnt];
        return {ScanRoot{t.path, std::clamp(t.scan_depth, Settings::kMinScanDepth, Settings::kMaxScanDepth)}};
    }
    std::vector<ScanRoot> out;
    if (!settings_.indexed_dirs.empty()) {
        out.reserve(settings_.indexed_dirs.size());
        for (const auto& d : settings_.indexed_dirs) {
            out.push_back(ScanRoot{d, settings_.scan_depth_for(d)});
        }
        return out;
    }
    out.reserve(temp_roots_.size());
    for (const auto& t : temp_roots_) {
        out.push_back(ScanRoot{t.path, std::clamp(t.scan_depth, Settings::kMinScanDepth, Settings::kMaxScanDepth)});
    }
    return out;
}

std::vector<fs::path> App::effective_roots() const {
    auto sroots = effective_scan_roots();
    std::vector<fs::path> out;
    out.reserve(sroots.size());
    for (auto& sr : sroots) out.push_back(std::move(sr.path));
    return out;
}

int App::active_root_scan_depth() const {
    const size_t saved_cnt = settings_.indexed_dirs.size();
    if (active_root_index_ >= 0 && active_root_index_ < static_cast<int>(saved_cnt)) {
        return settings_.scan_depth_for(settings_.indexed_dirs[static_cast<size_t>(active_root_index_)]);
    }
    if (active_root_index_ >= static_cast<int>(saved_cnt) &&
        static_cast<size_t>(active_root_index_) < saved_cnt + temp_roots_.size()) {
        return std::clamp(temp_roots_[static_cast<size_t>(active_root_index_) - saved_cnt].scan_depth,
                          Settings::kMinScanDepth, Settings::kMaxScanDepth);
    }
    return std::clamp(settings_.default_scan_depth, Settings::kMinScanDepth, Settings::kMaxScanDepth);
}

void App::open_strip_reader_from_button() {
    if (!current_subdir_.empty()) {
        if (is_supported_archive_extension(current_subdir_)) {
            open_archive_as_strip(current_subdir_);
        } else {
            open_folder_as_strip(current_subdir_);
        }
        return;
    }
    // In root gallery view, open the currently visible images as a comic strip
    std::vector<MediaKey> pages;
    for (const auto& gi : gallery_.items()) {
        if (gi.kind == ItemKind::Image && !gi.previews.empty()) {
            pages.push_back(gi.previews[0]);
        }
    }
    if (pages.empty()) {
        show_toast(tr("toast.no_strip_images"));
        return;
    }
    auto roots = effective_roots();
    std::string title = (roots.size() == 1 && !roots[0].filename().empty())
                            ? path_filename_utf8(roots[0])
                            : tr("btn.strip", "Comic");
    saved_gallery_scroll_ = gallery_.scroll_y();
    strip_chapters_.clear();
    strip_chapter_index_ = 0;
    strip_book_id_ = (roots.size() == 1) ? path_generic_utf8(roots[0]) : std::string{};
    view_state_ = ViewState::StripReader;
    strip_reader_.open(std::move(title),
                       std::move(pages),
                       settings_.strip_zoom,
                       settings_.remember_light_level ? settings_.strip_dimmer : 0,
                       effective_strip_direction(),
                       settings_.strip_page_margin);
    if (!strip_book_id_.empty()) {
        int saved_pg = reading_progress_.get_page(strip_book_id_);
        if (saved_pg > 0 && saved_pg < static_cast<int>(strip_reader_.page_count())) {
            strip_reader_.jump_to_page(saved_pg);
            show_toast(tr_fmt("toast.resumed_page", std::to_string(saved_pg + 1)), 2.2);
        }
    }
    sync_topbar();
}

void App::clear_gallery_filter() {
    filter_kind_ = GalleryFilterKind::All;
    toggle_filter_bar(false);
}

void App::set_gallery_filter_kind(GalleryFilterKind kind) {
    if (filter_kind_ != kind) {
        filter_kind_ = kind;
        apply_gallery_filter(true);
    }
}

void App::toggle_favorite_current() {
    if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
        bool now_fav = favorites_.toggle(mk->file_path);
        persist_favorites();
        topbar_.set_favorite_active(now_fav);
        lightbox_.set_favorite_active(now_fav);
        show_toast(now_fav ? tr("toast.fav_added") : tr("toast.fav_removed"), 1.8);
    }
}

void App::toggle_slideshow() {
    if (view_state_ == ViewState::Gallery) {
        start_slideshow_from_gallery();
    } else if (view_state_ == ViewState::Lightbox) {
        bool next = !lightbox_.slideshow_active();
        lightbox_.set_slideshow(next, static_cast<double>(settings_.slideshow_interval_sec));
        slideshow_idle_sec_ = 0.0;
        sync_topbar();
        show_toast(next ? tr("toast.slideshow_started") : tr("toast.slideshow_stopped"), 2.2);
    }
}

void App::cycle_slideshow_speed() {
    if (settings_.slideshow_interval_sec <= 3) settings_.slideshow_interval_sec = 5;
    else if (settings_.slideshow_interval_sec <= 5) settings_.slideshow_interval_sec = 8;
    else settings_.slideshow_interval_sec = 3;
    lightbox_.set_slideshow_interval(static_cast<double>(settings_.slideshow_interval_sec));
    persist_settings();
    topbar_.set_slideshow_state(lightbox_.slideshow_active(), settings_.slideshow_interval_sec);
}

void App::copy_current_image() {
    if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
        bool ok = platform::copy_image_to_clipboard(mk->file_path);
        show_toast(ok ? tr("toast.clipboard_copied") : tr("toast.clipboard_unavailable"));
    }
}

void App::print_current_image() {
    if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
        platform::print_image(mk->file_path);
        show_toast(tr("toast.sent_print"));
    }
}

void App::save_email_copy_of_current() {
    fs::path saved = lightbox_.save_email_copy(1920);
    if (!saved.empty()) {
        show_toast(tr_fmt("toast.saved_email_copy", path_filename_utf8(saved)), 3.6);
        monitor_.trigger_now();
        monitor_dirty_.store(true, std::memory_order_release);
    } else {
        show_toast(tr("toast.save_failed"), 3.0);
    }
}

void App::set_current_as_wallpaper() {
    if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
        bool ok = platform::set_desktop_wallpaper(mk->file_path);
        show_toast(ok ? tr("toast.wallpaper_set") : tr("toast.wallpaper_failed"), 3.0);
    }
}

void App::reveal_current_in_folder() {
    if (const MediaKey* mk = lightbox_.current_media()) {
        platform::reveal_in_file_manager(mk->file_path);
    }
}

void App::toggle_edit_mode() {
    bool next = !lightbox_.edit_mode();
    lightbox_.set_edit_mode(next);
    topbar_.set_edit_open(next);
    topbar_.sync_edit_params(lightbox_.edit_params());
    topbar_.set_crop_state(lightbox_.crop_mode(), lightbox_.crop_aspect_label());
    topbar_.set_compare_active(lightbox_.compare_original());
}

void App::apply_auto_enhance() {
    lightbox_.apply_auto_enhance();
    topbar_.sync_edit_params(lightbox_.edit_params());
    show_toast(tr("toast.auto_enhanced"), 1.8);
}

void App::undo_edit() {
    if (lightbox_.undo_edit()) {
        topbar_.sync_edit_params(lightbox_.edit_params());
        show_toast(tr("toast.undo"), 1.2);
    }
}

void App::redo_edit() {
    if (lightbox_.redo_edit()) {
        topbar_.sync_edit_params(lightbox_.edit_params());
        show_toast(tr("toast.redo"), 1.2);
    }
}

void App::toggle_compare_original() {
    bool next = !lightbox_.compare_original();
    lightbox_.set_compare_original(next);
    topbar_.set_compare_active(next);
}

void App::toggle_crop_mode() {
    lightbox_.set_crop_mode(!lightbox_.crop_mode());
    topbar_.set_crop_state(lightbox_.crop_mode(), lightbox_.crop_aspect_label());
}

void App::cycle_crop_aspect() {
    lightbox_.cycle_crop_aspect();
    topbar_.set_crop_state(lightbox_.crop_mode(), lightbox_.crop_aspect_label());
}

void App::reset_edits() {
    lightbox_.reset_edits();
    topbar_.sync_edit_params(lightbox_.edit_params());
    topbar_.set_crop_state(false, lightbox_.crop_aspect_label());
    topbar_.set_compare_active(false);
    show_toast(tr("toast.edits_reset"));
}

void App::save_edited_copy() {
    fs::path saved = lightbox_.save_edited_copy();
    if (!saved.empty()) {
        show_toast(tr_fmt("toast.saved_copy", path_filename_utf8(saved)), 3.8);
        monitor_.trigger_now();
        monitor_dirty_.store(true, std::memory_order_release);
    } else {
        show_toast(tr("toast.save_failed"), 3.0);
    }
}

void App::gallery_toggle_favorite(size_t index, const GalleryItem& item) {
    bool now_fav = favorites_.toggle(item.path);
    persist_favorites();
    if (index < gallery_.mutable_items().size()) {
        gallery_.mutable_items()[index].favorite = now_fav;
    }
    if (active_root_index_ == kRootFavorites && !now_fav) {
        invalidate_scan_cache();
        reload_gallery(false);
    } else {
        sync_topbar();
    }
    show_toast(now_fav ? tr("toast.fav_added") : tr("toast.fav_removed"), 1.8);
}

void App::gallery_quick_select(size_t index, bool shift_range) {
    if (view_state_ != ViewState::Gallery) return;
    if (!gallery_select_mode_) {
        gallery_select_mode_ = true;
        gallery_.set_selection_mode(true, false);
    }
    if (shift_range) {
        gallery_.select_range_to(index);
    } else {
        gallery_.toggle_selection(index);
    }
    sync_topbar();
}

void App::ensure_gallery_select_mode() {
    if (view_state_ != ViewState::Gallery || gallery_select_mode_) return;
    gallery_select_mode_ = true;
    gallery_.set_selection_mode(true, false);
    sync_topbar();
}

void App::handle_gallery_context_action(size_t index, const GalleryItem& item, GalleryContextAction act) {
    const bool is_archive_member = (!item.previews.empty() && item.previews[0].is_archive_member());
    switch (act) {
        case GalleryContextAction::Open:
            open_gallery_item(index, item);
            break;
        case GalleryContextAction::ReadAsComic:
            if (item.kind == ItemKind::Directory) {
                open_folder_as_strip(item.path);
            } else if (item.kind == ItemKind::Archive) {
                open_archive_as_strip(item.path);
            }
            break;
        case GalleryContextAction::ToggleFavorite:
            if (is_media_kind(item.kind) && !is_archive_member) {
                bool now_fav = favorites_.toggle(item.path);
                persist_favorites();
                if (index < gallery_.mutable_items().size()) {
                    gallery_.mutable_items()[index].favorite = now_fav;
                }
                for (auto& gi : item_search_.items) {
                    if (gi.path == item.path) gi.favorite = now_fav;
                }
                if ((active_root_index_ == kRootFavorites || filter_kind_ == GalleryFilterKind::Favorites) && !now_fav) {
                    invalidate_scan_cache();
                    if (active_root_index_ == kRootFavorites) {
                        reload_gallery(false, gallery_.scroll_y());
                    } else {
                        apply_gallery_filter(false, gallery_.scroll_y());
                    }
                } else {
                    sync_topbar();
                }
                show_toast(now_fav ? tr("toast.fav_added") : tr("toast.fav_removed"), 1.8);
            }
            break;
        case GalleryContextAction::SelectItem:
            if (view_state_ == ViewState::Gallery) {
                if (!gallery_select_mode_) {
                    gallery_select_mode_ = true;
                    gallery_.set_selection_mode(true, false);
                }
                gallery_.toggle_selection(index);
                sync_topbar();
            }
            break;
        case GalleryContextAction::Rename:
            if (!is_archive_member) {
                open_rename_dialog(item.path);
            }
            break;
        case GalleryContextAction::CopyTo:
            if (is_media_kind(item.kind) && !is_archive_member) {
                copy_or_move_paths({item.path}, false);
            }
            break;
        case GalleryContextAction::MoveTo:
            if (is_media_kind(item.kind) && !is_archive_member) {
                copy_or_move_paths({item.path}, true);
            }
            break;
        case GalleryContextAction::RevealInFolder:
            platform::reveal_in_file_manager(item.path);
            break;
        case GalleryContextAction::TrashItem:
            if (is_media_kind(item.kind) && !is_archive_member) {
                std::string fname = path_filename_utf8(item.path);
                if (platform::move_to_trash(item.path)) {
                    favorites_.remove(item.path);
                    persist_favorites();
                    if (thumbs_ && !item.previews.empty()) thumbs_->invalidate(item.previews[0]);
                    monitor_.trigger_now();
                    invalidate_scan_cache();
                    reload_gallery(false, gallery_.scroll_y());
                    show_toast(tr_fmt("toast.trash_moved", fname), 3.0);
                } else {
                    show_toast(tr("toast.trash_failed"), 3.0);
                }
            }
            break;
    }
}

void App::sync_lightbox_topbar() {
    topbar_.set_title(lightbox_.current_title(), lightbox_.current_subtitle());
    topbar_.sync_edit_params(lightbox_.edit_params());
    topbar_.set_crop_state(lightbox_.crop_mode(), lightbox_.crop_aspect_label());
    topbar_.set_compare_active(lightbox_.compare_original());
    topbar_.set_slideshow_state(lightbox_.slideshow_active(), settings_.slideshow_interval_sec);
    if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
        bool fav = favorites_.is_favorite(mk->file_path);
        topbar_.set_favorite_active(fav);
        lightbox_.set_favorite_active(fav);
    } else {
        topbar_.set_favorite_active(false);
        lightbox_.set_favorite_active(false);
    }
}

void App::handle_lightbox_context_action(LightboxContextAction act) {
    switch (act) {
        case LightboxContextAction::ToggleFavorite:
            if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
                bool now_fav = favorites_.toggle(mk->file_path);
                persist_favorites();
                topbar_.set_favorite_active(now_fav);
                lightbox_.set_favorite_active(now_fav);
                show_toast(now_fav ? tr("toast.fav_added") : tr("toast.fav_removed"), 1.8);
            }
            break;
        case LightboxContextAction::ToggleEdit: {
            bool next = !lightbox_.edit_mode();
            lightbox_.set_edit_mode(next);
            topbar_.set_edit_open(next);
            topbar_.sync_edit_params(lightbox_.edit_params());
            topbar_.set_crop_state(lightbox_.crop_mode(), lightbox_.crop_aspect_label());
            topbar_.set_compare_active(lightbox_.compare_original());
            break;
        }
        case LightboxContextAction::ToggleInfo:
            lightbox_.toggle_info();
            topbar_.set_info_active(lightbox_.info_open());
            break;
        case LightboxContextAction::RotateCW:
            lightbox_.rotate_cw();
            break;
        case LightboxContextAction::CopyImage:
            if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
                bool ok = platform::copy_image_to_clipboard(mk->file_path);
                show_toast(ok ? tr("toast.clipboard_copied") : tr("toast.clipboard_unavailable"));
            }
            break;
        case LightboxContextAction::SaveEmailCopy: {
            fs::path saved = lightbox_.save_email_copy(1920);
            if (!saved.empty()) {
                show_toast(tr_fmt("toast.saved_email_copy", path_filename_utf8(saved)), 3.6);
                monitor_.trigger_now();
                monitor_dirty_.store(true, std::memory_order_release);
            } else {
                show_toast(tr("toast.save_failed"), 3.0);
            }
            break;
        }
        case LightboxContextAction::PrintImage:
            if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
                platform::print_image(mk->file_path);
                show_toast(tr("toast.sent_print"));
            }
            break;
        case LightboxContextAction::SetWallpaper:
            if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
                bool ok = platform::set_desktop_wallpaper(mk->file_path);
                show_toast(ok ? tr("toast.wallpaper_set") : tr("toast.wallpaper_failed"), 3.0);
            }
            break;
        case LightboxContextAction::RevealInFolder:
            if (const MediaKey* mk = lightbox_.current_media()) {
                platform::reveal_in_file_manager(mk->file_path);
            }
            break;
        case LightboxContextAction::TrashImage:
            trash_current_lightbox_image();
            break;
    }
}

void App::invalidate_scan_cache() {
    scan_cache_.invalidate();
    LibraryIndex::clear_inspect_cache();
    if (thumbs_) thumbs_->clear_failed();
}

void App::reload_gallery(bool reset_scroll, double restore_scroll_y) {
    if (active_gallery_scan_) {
        active_gallery_scan_->cancel.store(true, std::memory_order_release);
        active_gallery_scan_.reset();
    }
    if (thumbs_) thumbs_->cancel_pending_view_jobs();

    gallery_select_mode_ = false;
    gallery_.set_selection_mode(false);
    const bool subdir_is_archive =
        !current_subdir_.empty() && is_supported_archive_extension(current_subdir_);
    monitor_.set_extra_dir(subdir_is_archive ? current_subdir_.parent_path() : current_subdir_);

    const bool is_favorites = (current_subdir_.empty() && active_root_index_ == kRootFavorites);
    const FolderDisplayMode folder_mode =
        (is_favorites || subdir_is_archive) ? FolderDisplayMode::Card : settings_.folder_mode;
    const bool use_expanded = (folder_mode == FolderDisplayMode::Line);
    const bool group_by_date =
        (!subdir_is_archive && folder_mode == FolderDisplayMode::Card &&
         settings_.sort_mode == SortMode::Date);
    const fs::path subdir = current_subdir_;
    const int sub_depth =
        std::clamp(std::max(1, active_root_scan_depth() - static_cast<int>(nav_stack_.size())),
                   1, Settings::kMaxScanDepth);

    ScanRequest scan_request;
    scan_request.is_favorites = is_favorites;
    scan_request.fav_files = is_favorites ? favorites_.all_existing() : std::vector<fs::path>();
    scan_request.scan_roots = effective_scan_roots();
    scan_request.subdir = subdir;
    scan_request.subdir_is_archive = subdir_is_archive;
    scan_request.folder_mode = folder_mode;
    scan_request.sort_mode = settings_.sort_mode;
    scan_request.sort_reversed = settings_.sort_reversed;
    scan_request.sub_depth = sub_depth;

    // Cache recent scans so toggling Card <-> Line <-> Flat, Name <-> Date, or going Back is instant!
    std::string cache_key;
    if (!is_favorites) {
        cache_key = LibraryIndex::scan_cache_prefix(scan_request);
        cache_key += (scan_request.sort_mode == SortMode::Date ? "D|" : "N|");
        cache_key += (scan_request.sort_reversed ? "R|" : "A|");
        if (!subdir.empty()) {
            cache_key += "S:" + path_generic_utf8(subdir) + "@" + std::to_string(sub_depth);
        } else {
            for (const auto& r : scan_request.scan_roots) {
                cache_key += "R:" + path_generic_utf8(r.path) + "@" + std::to_string(r.max_depth) + "|";
            }
        }
        std::vector<GalleryItem> cached;
        if (scan_cache_.get(cache_key, cached)) {
            for (auto& gi : cached) {
                if (is_media_kind(gi.kind)) {
                    gi.favorite = favorites_.is_favorite(gi.path);
                }
            }
            gallery_.set_use_item_sections(use_expanded);
            gallery_.set_group_by_date(group_by_date);
            item_search_.items = std::move(cached);
            item_search_.rebuild();
            apply_gallery_filter(reset_scroll, restore_scroll_y);
            sync_topbar();
            return;
        }
    }

    auto job = std::make_shared<GalleryScanJob>();
    job->reset_scroll = reset_scroll;
    job->restore_scroll_y = restore_scroll_y;
    job->start_time_sec = app_time_sec_;
    job->use_expanded = use_expanded;
    job->group_by_date = group_by_date;
    job->cache_key = std::move(cache_key);
    active_gallery_scan_ = job;
    sync_topbar();

    bg_pool_.enqueue(100, 0, [job, req = std::move(scan_request)]() {
        if (job->cancel.load(std::memory_order_acquire)) {
            job->finished.store(true, std::memory_order_release);
            return;
        }
        std::vector<GalleryItem> items = LibraryIndex::scan_for(req);
        if (!job->cancel.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->items = std::move(items);
        }
        job->finished.store(true, std::memory_order_release);
    });
}

void App::queue_background_thumbnails() {
    if (!thumbs_) return;
    if (active_prethumb_) {
        active_prethumb_->cancel.store(true, std::memory_order_release);
        active_prethumb_.reset();
    }
    auto job = std::make_shared<PrethumbJob>();
    active_prethumb_ = job;
    auto roots = all_combined_scan_roots();
    bg_pool_.enqueue(20, 0, [job, roots = std::move(roots)]() {
        if (job->cancel.load(std::memory_order_acquire)) {
            job->finished.store(true, std::memory_order_release);
            return;
        }
        auto keys = LibraryIndex::collect_background_thumb_keys(roots);
        if (!job->cancel.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->keys = std::move(keys);
        }
        job->finished.store(true, std::memory_order_release);
    });
}

void App::sync_topbar() {
    topbar_.set_theme_mode(settings_.theme);
    topbar_.set_sort_mode(settings_.sort_mode, settings_.sort_reversed);
    topbar_.set_folder_mode(settings_.folder_mode);
    gallery_.set_context_menu_enabled(view_state_ == ViewState::Gallery);
    topbar_.set_thumb_size(settings_.thumb_size);
    topbar_.set_reader_options(settings_.strip_direction, settings_.strip_page_margin);
    topbar_.set_scroll_options(settings_.strip_manga_rtl, settings_.reverse_scroll,
                               settings_.reverse_zoom, settings_.touch_momentum);
    topbar_.set_frameless_tiles(settings_.frameless_gallery_tiles);
    topbar_.set_remember_light_level(settings_.remember_light_level);
    bool has_imgs = gallery_.has_displayable_images();
    topbar_.set_gallery_has_images(has_imgs);
    topbar_.set_file_manager_mode(gallery_.file_manager_mode());
    topbar_.set_slideshow_state(lightbox_.slideshow_active(), settings_.slideshow_interval_sec);
    topbar_.set_roots(all_combined_roots(),
                      all_combined_root_depths(),
                      active_root_index_,
                      settings_.indexed_dirs.size(),
                      favorites_.count());

    if (view_state_ == ViewState::Gallery) {
        topbar_.set_edit_open(false);
        topbar_.set_filter_state(filter_open_, filter_query_, filter_kind_, gallery_.items().size(),
                                 item_search_.items.size());
        if (gallery_select_mode_) {
            topbar_.set_mode(TopBarMode::GallerySelect);
            int sel = gallery_.selected_count();
            topbar_.set_select_count(sel);
            topbar_.set_title(tr_fmt("select.title", std::to_string(sel)),
                              tr_fmt("gallery.items_count",
                                     std::to_string(gallery_.items().size())));
        } else if (current_subdir_.empty()) {
            topbar_.set_mode(TopBarMode::GalleryRoot);
            std::string count_txt = tr_fmt("gallery.items_count",
                                           std::to_string(gallery_.items().size()));
            topbar_.set_title("Kujira", count_txt);
        } else {
            topbar_.set_mode(TopBarMode::GallerySubdir);
            std::string sub = tr_fmt("gallery.items_count",
                                     std::to_string(gallery_.items().size()));
            topbar_.set_title(path_filename_utf8(current_subdir_), sub);
        }
    } else if (view_state_ == ViewState::Import) {
        topbar_.set_mode(TopBarMode::Import);
        const bool scanning = active_scan_ && active_scan_->running.load(std::memory_order_acquire);
        int sel = gallery_.selected_count();
        int total = static_cast<int>(gallery_.items().size());
        if (scanning) {
            int found = std::max(total, active_scan_->found_count.load(std::memory_order_acquire));
            topbar_.set_title(tr_fmt("menu.import_device", import_source_name_),
                              tr_fmt("import.scanning_sub", std::to_string(found)));
            topbar_.set_import_state(sel, default_import_dest(), settings_.import_use_subfolders,
                                     settings_.import_naming, false, 0, 0, true, app_time_sec_);
        } else {
            topbar_.set_title(tr_fmt("menu.import_device", import_source_name_),
                              tr_fmt("import.selected_sub", std::to_string(sel), std::to_string(total)));
            topbar_.set_import_state(sel, default_import_dest(), settings_.import_use_subfolders,
                                     settings_.import_naming, import_active(),
                                     active_import_ ? active_import_->done.load() : 0,
                                     active_import_ ? active_import_->total.load() : 0,
                                     false, app_time_sec_);
        }
    } else if (view_state_ == ViewState::Lightbox) {
        topbar_.set_mode(TopBarMode::Lightbox);
        topbar_.set_title(lightbox_.current_title(), lightbox_.current_subtitle());
        topbar_.set_edit_open(lightbox_.edit_mode());
        topbar_.sync_edit_params(lightbox_.edit_params());
        topbar_.set_crop_state(lightbox_.crop_mode(), lightbox_.crop_aspect_label());
        topbar_.set_compare_active(lightbox_.compare_original());
        topbar_.set_info_active(lightbox_.info_open());
        if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
            bool fav = favorites_.is_favorite(mk->file_path);
            topbar_.set_favorite_active(fav);
            lightbox_.set_favorite_active(fav);
        } else {
            topbar_.set_favorite_active(false);
            lightbox_.set_favorite_active(false);
        }
    } else if (view_state_ == ViewState::StripReader) {
        topbar_.set_mode(TopBarMode::StripReader);
        topbar_.set_title(strip_reader_.title(), strip_reader_.page_subtitle());
        topbar_.set_reader_zoom(strip_reader_.zoom());
        topbar_.set_chapter_nav(strip_chapters_.size() > 1 && strip_chapter_index_ > 0,
                                strip_chapters_.size() > 1 &&
                                    strip_chapter_index_ + 1 < strip_chapters_.size());
    }
}

void App::start_slideshow_from_gallery() {
    std::vector<MediaKey> imgs;
    for (const auto& gi : gallery_.items()) {
        if (gi.kind == ItemKind::Image && !gi.previews.empty()) {
            imgs.push_back(gi.previews[0]);
        }
    }
    if (imgs.empty()) {
        show_toast(tr("toast.no_slideshow_images"));
        return;
    }
    saved_gallery_scroll_ = gallery_.scroll_y();
    view_state_ = ViewState::Lightbox;
    slideshow_idle_sec_ = 0.0;
    lightbox_.open(std::move(imgs), 0);
    lightbox_.set_slideshow(true, static_cast<double>(settings_.slideshow_interval_sec));
    sync_topbar();
    show_toast(tr("toast.slideshow_started"), 2.8);
}

void App::trash_current_lightbox_image() {
    const MediaKey* mk = lightbox_.current_media();
    if (!mk || mk->is_archive_member()) {
        show_toast(tr("toast.trash_archive_err"));
        return;
    }

    fs::path target = mk->file_path;
    std::string fname = path_filename_utf8(target);
    if (!platform::move_to_trash(target)) {
        show_toast(tr("toast.trash_failed"));
        return;
    }

    favorites_.remove(target);
    persist_favorites();
    if (thumbs_) thumbs_->invalidate(*mk);

    // Immediately remove the trashed item from the in-memory gallery list so exiting
    // Lightbox never flashes a deleted ghost tile or caches a thumbnail miss for it.
    item_search_.items.erase(
        std::remove_if(item_search_.items.begin(), item_search_.items.end(),
                       [&](const GalleryItem& gi) { return gi.kind == ItemKind::Image && gi.path == target; }),
        item_search_.items.end());
    item_search_.rebuild();
    apply_gallery_filter(false, saved_gallery_scroll_);

    monitor_.trigger_now();
    monitor_dirty_.store(true, std::memory_order_release);
    invalidate_scan_cache();

    if (!lightbox_.remove_current_image()) {
        view_state_ = ViewState::Gallery;
        reload_gallery(false, saved_gallery_scroll_);
    }
    sync_topbar();
    show_toast(tr_fmt("toast.trash_moved", fname), 3.0);
}

void App::open_gallery_item(size_t /*index*/, const GalleryItem& item) {
    if (item.kind == ItemKind::Image) {
        std::vector<MediaKey> imgs;
        size_t start_idx = 0;
        for (const auto& gi : gallery_.items()) {
            if (gi.kind == ItemKind::Image && !gi.previews.empty()) {
                if (!item.previews.empty() && gi.previews[0] == item.previews[0]) {
                    start_idx = imgs.size();
                }
                imgs.push_back(gi.previews[0]);
            }
        }
        if (imgs.empty()) return;

        lightbox_return_state_ = view_state_;
        if (view_state_ == ViewState::Import) {
            saved_import_scroll_ = gallery_.scroll_y();
        } else {
            saved_gallery_scroll_ = gallery_.scroll_y();
        }
        view_state_ = ViewState::Lightbox;
        lightbox_.open(std::move(imgs), start_idx);
        sync_topbar();
    } else if (item.kind == ItemKind::Video) {
        platform::open_with_default_app(item.path);
    } else if (item.kind == ItemKind::Directory || item.kind == ItemKind::Archive) {
        nav_stack_.push_back(NavFrame{current_subdir_, gallery_.scroll_y()});
        current_subdir_ = item.path;
        reload_gallery(true);
    }
}

void App::open_folder_as_strip(const fs::path& dir) {
    auto pages = LibraryIndex::list_directory_images(dir);
    if (pages.empty()) {
        show_toast(tr("toast.no_strip_images"));
        return;
    }
    saved_gallery_scroll_ = gallery_.scroll_y();
    strip_chapters_.clear();
    strip_chapter_index_ = 0;
    strip_book_id_ = path_generic_utf8(dir);
    view_state_ = ViewState::StripReader;
    strip_reader_.open(path_filename_utf8(dir),
                       std::move(pages),
                       settings_.strip_zoom,
                       settings_.remember_light_level ? settings_.strip_dimmer : 0,
                       effective_strip_direction(),
                       settings_.strip_page_margin);
    int saved_pg = reading_progress_.get_page(strip_book_id_);
    if (saved_pg > 0 && saved_pg < static_cast<int>(strip_reader_.page_count())) {
        strip_reader_.jump_to_page(saved_pg);
        show_toast(tr_fmt("toast.resumed_page", std::to_string(saved_pg + 1)), 2.2);
    }
    sync_topbar();
}

void App::open_archive_as_strip(const fs::path& archive_path_ref) {
    // Copy by value so clearing strip_chapters_ below never aliases/invalidates the path!
    const fs::path archive_path = archive_path_ref;
    auto pages = LibraryIndex::list_archive_images(archive_path);
    if (pages.empty()) {
        show_toast(tr("toast.no_archive_images"));
        return;
    }
    if (view_state_ != ViewState::StripReader) {
        saved_gallery_scroll_ = gallery_.scroll_y();
    }

    // Discover naturally-sorted sibling comic archives in the same folder for Next/Prev Chapter!
    strip_chapters_.clear();
    strip_chapter_index_ = 0;
    std::error_code ec;
    fs::path parent = archive_path.parent_path();
    if (!parent.empty() && fs::is_directory(parent, ec)) {
        for (const auto& entry :
             fs::directory_iterator(parent, fs::directory_options::skip_permission_denied, ec)) {
            std::error_code eec;
            if (entry.is_regular_file(eec) && is_supported_archive_extension(entry.path())) {
                strip_chapters_.push_back(entry.path());
            }
        }
        std::sort(strip_chapters_.begin(), strip_chapters_.end(),
                  [](const fs::path& a, const fs::path& b) {
                      return natural_less(path_filename_utf8(a), path_filename_utf8(b));
                  });
        const std::string target_name = path_filename_utf8(archive_path);
        for (size_t i = 0; i < strip_chapters_.size(); ++i) {
            if (path_filename_utf8(strip_chapters_[i]) == target_name) {
                strip_chapter_index_ = i;
                break;
            }
        }
    }

    strip_book_id_ = path_generic_utf8(archive_path);
    view_state_ = ViewState::StripReader;
    strip_reader_.open(path_stem_utf8(archive_path),
                       std::move(pages),
                       settings_.strip_zoom,
                       settings_.remember_light_level ? settings_.strip_dimmer : 0,
                       effective_strip_direction(),
                       settings_.strip_page_margin);
    int saved_pg = reading_progress_.get_page(strip_book_id_);
    if (saved_pg > 0 && saved_pg < static_cast<int>(strip_reader_.page_count())) {
        strip_reader_.jump_to_page(saved_pg);
        show_toast(tr_fmt("toast.resumed_page", std::to_string(saved_pg + 1)), 2.2);
    }
    sync_topbar();
}

void App::save_current_reading_progress() {
    if (view_state_ != ViewState::StripReader || strip_book_id_.empty()) return;
    int page_zero = std::max(0, strip_reader_.current_page_one_based() - 1);
    // If on the very last page of a multi-page book, reset progress so next read starts fresh
    if (strip_reader_.page_count() > 2 &&
        page_zero + 1 >= static_cast<int>(strip_reader_.page_count())) {
        reading_progress_.clear_book(strip_book_id_);
    } else {
        reading_progress_.set_page(strip_book_id_, page_zero);
    }
    reading_progress_.save(ReadingProgress::default_file_path());
}

void App::open_sibling_chapter(int delta) {
    if (view_state_ != ViewState::StripReader || strip_chapters_.size() <= 1) return;
    int next_idx = static_cast<int>(strip_chapter_index_) + delta;
    if (next_idx < 0 || next_idx >= static_cast<int>(strip_chapters_.size())) return;
    fs::path next_archive = strip_chapters_[static_cast<size_t>(next_idx)];
    save_current_reading_progress();
    open_archive_as_strip(next_archive);
}

void App::toggle_filter_bar(bool open) {
    filter_open_ = open;
    if (filter_open_) {
        SDL_StartTextInput();
    } else {
        if (!rename_open_) SDL_StopTextInput();
        if (!filter_query_.empty() || filter_kind_ != GalleryFilterKind::All) {
            filter_query_.clear();
            filter_kind_ = GalleryFilterKind::All;
            apply_gallery_filter(true);
        }
    }
    sync_topbar();
}

void App::ItemSearchIndex::rebuild() {
    // Derives the two parallel vectors from items: lowercase name+section key and lowercase
    // month label, so filtering per keystroke never re-lowercases or re-formats every item.
    search_keys.clear();
    month_labels.clear();
    search_keys.reserve(items.size());
    month_labels.reserve(items.size());
    for (const auto& it : items) {
        std::string key = ascii_lower(it.name);
        key.push_back('\x1');
        key.append(ascii_lower(it.section_header));
        search_keys.push_back(std::move(key));
        int64_t ts = it.date_taken > 0 ? it.date_taken : it.mtime;
        month_labels.push_back(ts > 0 ? ascii_lower(format_month_year(ts)) : std::string());
    }
}

void App::apply_gallery_filter(bool reset_scroll, double restore_scroll_y) {
    if (filter_query_.empty() && filter_kind_ == GalleryFilterKind::All) {
        gallery_.set_items(item_search_.items, reset_scroll);
    } else {
        std::string needle = ascii_lower(filter_query_);
        if (item_search_.search_keys.size() != item_search_.items.size()) {
            item_search_.rebuild(); // defensive: keep the index aligned
        }
        std::vector<GalleryItem> filtered;
        filtered.reserve(item_search_.items.size());
        for (size_t i = 0; i < item_search_.items.size(); ++i) {
            const auto& it = item_search_.items[i];
            if (filter_kind_ == GalleryFilterKind::Photos && it.kind != ItemKind::Image) {
                continue;
            }
            if (filter_kind_ == GalleryFilterKind::Videos && it.kind != ItemKind::Video) {
                continue;
            }
            if (filter_kind_ == GalleryFilterKind::Favorites &&
                (!is_media_kind(it.kind) || !it.favorite)) {
                continue;
            }
            if (needle.empty()) {
                filtered.push_back(it);
                continue;
            }
            if (item_search_.search_keys[i].find(needle) != std::string::npos) {
                filtered.push_back(it);
                continue;
            }
            int64_t ts = it.date_taken > 0 ? it.date_taken : it.mtime;
            if (ts > 0 && item_search_.month_labels[i].find(needle) != std::string::npos) {
                filtered.push_back(it);
            }
        }
        gallery_.set_items(std::move(filtered), reset_scroll);
    }
    if (gallery_select_mode_) {
        gallery_.set_selection_mode(true, false);
    }
    if (restore_scroll_y >= 0.0) {
        gallery_.set_scroll_y(restore_scroll_y);
    }
    sync_topbar();
}

void App::enter_gallery_select_mode() {
    if (view_state_ != ViewState::Gallery) return;
    gallery_select_mode_ = true;
    gallery_.set_selection_mode(true, false);
    sync_topbar();
}

void App::exit_gallery_select_mode() {
    gallery_select_mode_ = false;
    gallery_.set_selection_mode(false);
    monitor_.set_extra_dir(current_subdir_);
    sync_topbar();
}

void App::copy_or_move_paths(const std::vector<fs::path>& chosen, bool move_files) {
    if (chosen.empty()) return;

    const std::string dlg_title =
        move_files ? tr("btn.move_to", "Move to...") : tr("btn.copy_to", "Copy to...");
    auto dest = platform::pick_folder_dialog(dlg_title, default_import_dest());
    if (!dest) return;

    int done_count = 0;
    int kept_count = 0; // cross-device moves whose source delete failed (copy remains)
    bool fav_changed = false;
    std::error_code ec;
    fs::create_directories(*dest, ec);
    for (const auto& src : chosen) {
        ec.clear();
        if (move_files && fs::equivalent(src.parent_path(), *dest, ec) && !ec) {
            continue;
        }
        ec.clear();
        std::string fname = path_filename_utf8(src);
        fs::path out = *dest / utf8_to_path(fname);
        if (fs::exists(out, ec)) {
            std::string stem = path_stem_utf8(src);
            std::string ext = path_to_utf8(src.extension());
            int n = 2;
            while (fs::exists(out, ec)) {
                out = *dest / utf8_to_path(stem + "_" + std::to_string(n++) + ext);
            }
        }
        ec.clear();
        bool ok = false;
        if (move_files) {
            fs::rename(src, out, ec);
            if (!ec) {
                ok = true;
            } else {
                // Cross-device move: copy then delete the source. Even if the delete
                // fails, a valid copy exists at the destination, so count it as moved
                // (the original stays behind instead of being reported as a failure).
                ec.clear();
                if (fs::copy_file(src, out, fs::copy_options::none, ec) && !ec) {
                    ok = true;
                    std::error_code rem_ec;
                    fs::remove(src, rem_ec);
                    if (rem_ec) ++kept_count;
                }
            }
        } else {
            ok = fs::copy_file(src, out, fs::copy_options::none, ec) && !ec;
        }
        if (ok) {
            ++done_count;
            if (move_files) {
                if (favorites_.is_favorite(src)) {
                    favorites_.remove(src);
                    if (!favorites_.is_favorite(out)) favorites_.toggle(out);
                    fav_changed = true;
                }
                if (thumbs_) thumbs_->invalidate(MediaKey{src, {}});
            }
        }
    }
    if (fav_changed) {
        persist_favorites();
    }
    const double old_y = gallery_.scroll_y();
    if (gallery_select_mode_) {
        exit_gallery_select_mode();
    }
    monitor_.trigger_now();
    if (move_files && done_count > 0) {
        invalidate_scan_cache();
        if (view_state_ == ViewState::Gallery) {
            reload_gallery(false, old_y);
        }
    }
    std::string move_msg = tr_fmt(move_files ? "toast.batch_moved" : "toast.batch_copied",
                                  std::to_string(done_count), path_filename_utf8(*dest));
    if (kept_count > 0) {
        move_msg += "  (" + std::to_string(kept_count) + " originals kept in place)";
    }
    show_toast(move_msg, 3.5);
}

void App::batch_copy_selected() {
    std::vector<fs::path> chosen;
    const auto& items = gallery_.items();
    const auto& flags = gallery_.selected_flags();
    for (size_t i = 0; i < items.size() && i < flags.size(); ++i) {
        if (flags[i] && is_media_kind(items[i].kind) &&
            !(!items[i].previews.empty() && items[i].previews[0].is_archive_member())) {
            chosen.push_back(items[i].path);
        }
    }
    copy_or_move_paths(chosen, false);
}

void App::batch_move_selected() {
    std::vector<fs::path> chosen;
    const auto& items = gallery_.items();
    const auto& flags = gallery_.selected_flags();
    for (size_t i = 0; i < items.size() && i < flags.size(); ++i) {
        if (flags[i] && is_media_kind(items[i].kind) &&
            !(!items[i].previews.empty() && items[i].previews[0].is_archive_member())) {
            chosen.push_back(items[i].path);
        }
    }
    copy_or_move_paths(chosen, true);
}

void App::batch_favorite_selected() {
    const auto& items = gallery_.items();
    const auto& flags = gallery_.selected_flags();
    int toggled = 0;
    for (size_t i = 0; i < items.size() && i < flags.size(); ++i) {
        if (flags[i] && is_media_kind(items[i].kind)) {
            if (!favorites_.is_favorite(items[i].path)) {
                favorites_.toggle(items[i].path);
            }
            ++toggled;
        }
    }
    if (toggled > 0) {
        persist_favorites();
        for (auto& it : item_search_.items) {
            if (is_media_kind(it.kind)) it.favorite = favorites_.is_favorite(it.path);
        }
        for (auto& it : gallery_.mutable_items()) {
            if (is_media_kind(it.kind)) it.favorite = favorites_.is_favorite(it.path);
        }
        exit_gallery_select_mode();
        show_toast(tr_fmt("toast.batch_favorited", std::to_string(toggled)), 2.5);
    }
}

void App::batch_trash_selected() {
    const auto& items = gallery_.items();
    const auto& flags = gallery_.selected_flags();
    std::vector<GalleryItem> targets;
    for (size_t i = 0; i < items.size() && i < flags.size(); ++i) {
        if (flags[i] && is_media_kind(items[i].kind)) {
            targets.push_back(items[i]);
        }
    }
    if (targets.empty()) return;

    int moved = 0;
    for (const auto& t : targets) {
        if (platform::move_to_trash(t.path)) {
            favorites_.remove(t.path);
            if (thumbs_ && !t.previews.empty()) thumbs_->invalidate(t.previews[0]);
            ++moved;
        }
    }
    if (moved > 0) {
        persist_favorites();
        monitor_.trigger_now();
        invalidate_scan_cache();
        double old_y = gallery_.scroll_y();
        exit_gallery_select_mode();
        reload_gallery(false, old_y);
        show_toast(tr_fmt("toast.batch_trashed", std::to_string(moved)), 3.2);
    } else {
        show_toast(tr("toast.trash_failed"), 3.0);
    }
}

void App::open_dropped_path(const fs::path& raw_path) {
    std::error_code ec;
    fs::path p = fs::weakly_canonical(raw_path, ec);
    if (ec) p = raw_path;

    if (fs::is_directory(p, ec)) {
        if (view_state_ == ViewState::Lightbox) lightbox_.close();
        if (view_state_ == ViewState::StripReader) strip_reader_.close();
        if (view_state_ == ViewState::Import) {
            if (active_scan_) {
                active_scan_->cancel.store(true, std::memory_order_release);
                active_scan_.reset();
            }
            gallery_.set_file_manager_mode(gallery_file_manager_mode_);
        }
        nav_stack_.push_back(NavFrame{current_subdir_, gallery_.scroll_y()});
        current_subdir_ = p;
        view_state_ = ViewState::Gallery;
        reload_gallery(true);
        return;
    }

    if (fs::is_regular_file(p, ec)) {
        if (is_supported_archive_extension(p)) {
            if (view_state_ == ViewState::Lightbox) lightbox_.close();
            open_archive_as_strip(p);
            return;
        }
        if (is_supported_video_extension(p)) {
            platform::open_with_default_app(p);
            return;
        }
        if (is_supported_image_extension(p)) {
            if (view_state_ == ViewState::StripReader) strip_reader_.close();
            auto imgs = LibraryIndex::list_directory_images(p.parent_path());
            size_t idx = 0;
            for (size_t i = 0; i < imgs.size(); ++i) {
                if (imgs[i].file_path == p) {
                    idx = i;
                    break;
                }
            }
            if (!imgs.empty()) {
                saved_gallery_scroll_ = gallery_.scroll_y();
                view_state_ = ViewState::Lightbox;
                lightbox_.open(std::move(imgs), idx);
                sync_topbar();
            }
        }
    }
}

void App::navigate_back() {
    if (view_state_ == ViewState::Import) {
        if (active_scan_) {
            active_scan_->cancel.store(true, std::memory_order_release);
            active_scan_.reset();
        }
        if (import_active()) {
            active_import_->cancel.store(true, std::memory_order_release);
            show_toast(tr("toast.cancelling_import"));
            return;
        }
        view_state_ = ViewState::Gallery;
        gallery_.set_file_manager_mode(gallery_file_manager_mode_);
        reload_gallery(false, saved_gallery_scroll_);
        return;
    }

    if (view_state_ == ViewState::Lightbox) {
        if (lightbox_.slideshow_active()) {
            lightbox_.set_slideshow(false);
            sync_topbar();
            return;
        }
        if (lightbox_.crop_mode()) {
            lightbox_.set_crop_mode(false);
            topbar_.set_crop_state(false, lightbox_.crop_aspect_label());
            return;
        }
        if (lightbox_.edit_mode()) {
            lightbox_.set_edit_mode(false);
            topbar_.set_edit_open(false);
            return;
        }
        lightbox_.close();
        if (lightbox_return_state_ == ViewState::Import) {
            lightbox_return_state_ = ViewState::Gallery;
            view_state_ = ViewState::Import;
            gallery_.set_scroll_y(saved_import_scroll_);
            sync_topbar();
            return;
        }
        view_state_ = ViewState::Gallery;
        if (monitor_dirty_.exchange(false, std::memory_order_acq_rel)) {
            invalidate_scan_cache();
            reload_gallery(false, saved_gallery_scroll_);
            queue_background_thumbnails();
        } else {
            // Return instantly to the already-loaded gallery (only update favorite badges in-memory)
            for (auto& it : gallery_.mutable_items()) {
                if (is_media_kind(it.kind)) {
                    it.favorite = favorites_.is_favorite(it.path);
                }
            }
            gallery_.set_scroll_y(saved_gallery_scroll_);
            sync_topbar();
        }
    } else if (view_state_ == ViewState::StripReader) {
        save_current_reading_progress();
        strip_reader_.close();
        strip_chapters_.clear();
        strip_book_id_.clear();
        view_state_ = ViewState::Gallery;
        gallery_.set_scroll_y(saved_gallery_scroll_);
        sync_topbar();
    } else if (view_state_ == ViewState::Gallery && gallery_select_mode_) {
        exit_gallery_select_mode();
    } else if (!nav_stack_.empty()) {
        NavFrame prev = nav_stack_.back();
        nav_stack_.pop_back();
        current_subdir_ = prev.dir;
        reload_gallery(true, prev.scroll_y);
    }
}

} // namespace kujira
