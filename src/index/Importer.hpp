#pragma once

#include "core/Types.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace kujira {

struct ImportResult {
    int imported_count = 0;
    int failed_count = 0;
    std::filesystem::path last_dest_dir;
};

class Importer {
public:
    using ProgressCallback = std::function<void(int done, int total)>;
    using ScanProgressCallback = std::function<void(int found_count, const std::string& folder_name)>;
    using BatchCallback = std::function<void(std::vector<GalleryItem>&& batch)>;

    // Resolves the focused camera directories inside a phone/camera/SD mount
    // (prefers <storage>/DCIM/Camera, then <storage>/DCIM, falling back to source_dir).
    static std::vector<std::filesystem::path> resolve_camera_roots(
        const std::filesystem::path& source_dir);

    // Scans a camera/SD/MTP/folder source, streaming discovered photos in batches
    // (first batch after 3 images, then ~32-image batches) so the UI displays them immediately.
    static std::vector<GalleryItem> scan_source(
        const std::filesystem::path& source_dir,
        const std::filesystem::path& dest_root,
        const ScanProgressCallback& on_scan_progress = {},
        const std::atomic<bool>* cancel_flag = nullptr,
        const BatchCallback& on_batch = {});

    // Scans a Windows Portable Device (MTP/PTP digital camera or phone) via WPD.
    static std::vector<GalleryItem> scan_wpd_device(
        const std::string& wpd_device_id,
        const std::filesystem::path& dest_root,
        const ScanProgressCallback& on_scan_progress = {},
        const std::atomic<bool>* cancel_flag = nullptr,
        const BatchCallback& on_batch = {});

    // Computes destination path for a single item given destination root and subfolder naming mode.
    static std::filesystem::path target_directory_for(const GalleryItem& item,
                                                      const std::filesystem::path& dest_root,
                                                      ImportNaming naming);

    // Copies all selected items into dest_root according to `naming` without clobbering existing files.
    static ImportResult run_import(const std::vector<GalleryItem>& items,
                                   const std::vector<bool>& selected,
                                   const std::filesystem::path& dest_root,
                                   ImportNaming naming,
                                   const ProgressCallback& on_progress = {},
                                   const std::atomic<bool>* cancel_flag = nullptr);

    static const char* naming_label(ImportNaming naming) noexcept;
};

} // namespace kujira
