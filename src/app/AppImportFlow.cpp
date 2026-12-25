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

fs::path App::default_import_dest() const {
    if (!import_dest_dir_.empty()) return import_dest_dir_;
    if (!settings_.indexed_dirs.empty()) return settings_.indexed_dirs.front();
    if (!temp_roots_.empty()) return temp_roots_.front().path;
    auto defs = platform::default_picture_dirs();
    return defs.empty() ? fs::current_path() : defs.front();
}

void App::open_device_import(const platform::MediaDevice& dev) {
    open_import_session(platform::device_display_name(dev), dev.mount_path, dev.wpd_device_id, true);
}

void App::open_folder_import() {
    auto picked = platform::pick_folder_dialog("Select Camera / SD Card / Folder to Import");
    if (!picked) {
        show_toast(tr("toast.no_import_source"));
        return;
    }
    open_import_session(path_filename_utf8(*picked), *picked, {}, false);
}

void App::choose_import_destination() {
    auto picked = platform::pick_folder_dialog("Select Import Destination Folder", default_import_dest());
    if (!picked) return;
    import_dest_dir_ = *picked;
    if (view_state_ == ViewState::Import &&
        (!import_source_dir_.empty() || !import_wpd_device_id_.empty())) {
        gallery_.set_items({}, true);
        start_async_import_scan();
    }
    sync_topbar();
    show_toast(tr_fmt("toast.import_dest", path_filename_utf8(import_dest_dir_)));
}

void App::toggle_import_subfolders() {
    settings_.import_use_subfolders = !settings_.import_use_subfolders;
    persist_settings();
    sync_topbar();
}

void App::set_import_naming(ImportNaming naming) {
    settings_.import_naming = naming;
    settings_.import_use_subfolders = (naming != ImportNaming::Flat);
    persist_settings();
    sync_topbar();
}

void App::open_import_session(const std::string& source_name,
                              const fs::path& source_dir,
                              const std::string& wpd_device_id,
                              bool is_device) {
    if (import_active()) return;
    saved_gallery_scroll_ = gallery_.scroll_y();
    import_source_name_ = source_name.empty() ? "Device" : source_name;
    import_source_dir_ = source_dir;
    import_wpd_device_id_ = wpd_device_id;
    import_source_is_device_ = is_device;
    import_empty_recheck_timer_ = 0.0;
    import_dest_dir_ = default_import_dest();

    view_state_ = ViewState::Import;
    import_auto_fm_triggered_ = false;
    gallery_.set_file_manager_mode(false);
    gallery_.set_use_item_sections(false);
    gallery_.set_group_by_date(true);
    gallery_.set_selection_mode(true);
    gallery_.set_import_device_hint(is_device);
    gallery_.set_items({}, true);
    start_async_import_scan();
    sync_topbar();
}

void App::toggle_file_manager_mode() {
    if (view_state_ != ViewState::Gallery && view_state_ != ViewState::Import) return;
    const bool next = !gallery_.file_manager_mode();
    gallery_.set_file_manager_mode(next);
    if (view_state_ == ViewState::Import) {
        // Respect user's explicit choice for the rest of this import session
        import_auto_fm_triggered_ = true;
    } else {
        gallery_file_manager_mode_ = next;
    }
    sync_topbar();
    show_toast(next ? tr("toast.file_manager_on", "File-manager mode (64px): drag to select")
                    : tr("toast.file_manager_off", "Standard gallery view"),
               2.4);
}

void App::maybe_auto_enable_import_file_manager() {
    constexpr int kAutoFileManagerThreshold = 200;
    if (view_state_ != ViewState::Import || !import_source_is_device_ ||
        import_auto_fm_triggered_ || gallery_.file_manager_mode()) {
        return;
    }
    if (gallery_.selected_count() > kAutoFileManagerThreshold) {
        import_auto_fm_triggered_ = true;
        gallery_.set_file_manager_mode(true);
        sync_topbar();
        show_toast(tr("toast.import_file_manager_auto",
                      "Over 200 items selected — switched to 64px file-manager mode (drag to select)"),
                   4.5);
    }
}

void App::start_async_import_scan() {
    // Cancel any previous scan without EVER calling .join() on the UI thread!
    if (active_scan_) {
        active_scan_->cancel.store(true, std::memory_order_release);
        active_scan_.reset();
    }
    if (thumbs_) thumbs_->cancel_pending_view_jobs();

    auto job = std::make_shared<ScanJob>();
    active_scan_ = job;

    fs::path src = import_source_dir_;
    std::string wpd_id = import_wpd_device_id_;
    fs::path dst = default_import_dest();
    bg_pool_.enqueue(90, 0, [job, src, wpd_id, dst]() {
        auto progress_cb = [job](int found, const std::string& folder) {
            job->found_count.store(found, std::memory_order_release);
            std::lock_guard<std::mutex> lock(job->mutex);
            job->current_folder = folder;
        };
        auto batch_cb = [job](std::vector<GalleryItem>&& batch) {
            if (job->cancel.load(std::memory_order_acquire)) return;
            std::lock_guard<std::mutex> lock(job->mutex);
            job->batches.push_back(std::move(batch));
        };

        std::vector<GalleryItem> items;
        if (!job->cancel.load(std::memory_order_acquire)) {
            if (!wpd_id.empty()) {
                items = Importer::scan_wpd_device(wpd_id, dst, progress_cb, &job->cancel, batch_cb);
            } else {
                items = Importer::scan_source(src, dst, progress_cb, &job->cancel, batch_cb);
            }
        }
        if (!job->cancel.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->results = std::move(items);
        }
        job->running.store(false, std::memory_order_release);
        job->finished.store(true, std::memory_order_release);
    });
}

void App::start_async_import() {
    if (import_active()) return;
    int total = gallery_.selected_count();
    if (total <= 0) return;

    auto items_copy = gallery_.items();
    auto sel_copy = gallery_.selected_flags();
    fs::path dest = default_import_dest();
    ImportNaming naming = settings_.import_use_subfolders ? settings_.import_naming : ImportNaming::Flat;

    auto job = std::make_shared<ImportJob>();
    job->total.store(total, std::memory_order_release);
    active_import_ = job;
    sync_topbar();

    bg_pool_.enqueue(95, 0, [this, job, items_copy = std::move(items_copy),
                             sel_copy = std::move(sel_copy), dest, naming]() {
        ImportResult res = Importer::run_import(
            items_copy, sel_copy, dest, naming,
            [job](int done, int /*tot*/) {
                job->done.store(done, std::memory_order_release);
            },
            &job->cancel);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->result = std::move(res);
        }
        job->running.store(false, std::memory_order_release);
        job->finished.store(true, std::memory_order_release);
    });
}

bool App::import_active() const {
    return active_import_ && active_import_->running.load(std::memory_order_acquire);
}

bool App::poll_devices_if_due(double dt) {
    bool changed = false;
    // Pick up results from completed background poll (zero UI blocking)
    if (active_device_poll_ && active_device_poll_->finished.load(std::memory_order_acquire)) {
        std::vector<platform::MediaDevice> next;
        {
            std::lock_guard<std::mutex> lock(active_device_poll_->mutex);
            next = std::move(active_device_poll_->devices);
        }
        active_device_poll_.reset();

        bool newly_added = false;
        std::string new_name;
        for (const auto& d : next) {
            auto it = std::find_if(detected_devices_.begin(), detected_devices_.end(),
                                   [&](const platform::MediaDevice& old) { return old.id == d.id; });
            if (it == detected_devices_.end()) {
                newly_added = true;
                new_name = platform::device_display_name(d);
                break;
            }
        }

        if (next.size() != detected_devices_.size() || newly_added) {
            detected_devices_ = std::move(next);
            topbar_.set_detected_devices(detected_devices_);
            changed = true;
            if (newly_added && app_time_sec_ > 1.5) {
                show_toast(tr_fmt("toast.camera_detected", new_name), 4.0);
            }
        }
    }

    device_poll_timer_ += dt;
    if (device_poll_timer_ < 2.5 || active_device_poll_) return changed;
    if ((active_scan_ && active_scan_->running.load(std::memory_order_acquire)) ||
        import_active()) {
        return changed;
    }

    device_poll_timer_ = 0.0;
    auto job = std::make_shared<DevicePollJob>();
    active_device_poll_ = job;
    bg_pool_.enqueue(10, 0, [job]() {
        auto found = platform::detect_camera_devices();
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->devices = std::move(found);
        }
        job->finished.store(true, std::memory_order_release);
    });
    return changed;
}

} // namespace kujira
