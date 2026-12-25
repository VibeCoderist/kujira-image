#pragma once

#include "core/Types.hpp"

#include <filesystem>
#include <vector>

namespace kujira {

struct ScanRoot {
    std::filesystem::path path;
    int max_depth = 1; // 0 = root files only, 1..10 = subdirectory levels
};

// Everything a single gallery scan needs; the one source of truth consumed by
// scan_for() and the cache-key prefix builder.
struct ScanRequest {
    bool is_favorites = false;
    std::vector<std::filesystem::path> fav_files;
    std::vector<ScanRoot> scan_roots;
    std::filesystem::path subdir; // empty = scan roots instead
    bool subdir_is_archive = false;
    FolderDisplayMode folder_mode = FolderDisplayMode::Card;
    SortMode sort_mode = SortMode::Name;
    bool sort_reversed = false;
    int sub_depth = 1;
};

class LibraryIndex {
public:
    static constexpr size_t kMaxPreviewCount = 4;
    static constexpr int kDefaultScanDepth = 1;
    static constexpr int kMaxScanDepth = 10;

    // Scans a single directory (Card mode).
    // max_depth = 0 lists only direct media/archives; >= 1 also includes immediate child
    // folders and peeks up to (max_depth - 1) levels inside them for 2x2 previews.
    static std::vector<GalleryItem> scan_directory(const std::filesystem::path& dir,
                                                   SortMode sort_mode,
                                                   bool sort_reversed = false,
                                                   int max_depth = kDefaultScanDepth);

    // Scans and merges multiple root directories (with per-root max_depth) into one sorted list.
    static std::vector<GalleryItem> scan_roots(const std::vector<ScanRoot>& roots,
                                               SortMode sort_mode,
                                               bool sort_reversed = false);
    static std::vector<GalleryItem> scan_roots(const std::vector<std::filesystem::path>& roots,
                                               SortMode sort_mode,
                                               bool sort_reversed = false,
                                               int max_depth = kDefaultScanDepth);

    // Expanded gallery mode (Line): unfolds subfolders directly into the gallery separated by
    // date / folder separator headers (keeps .cbz/.zip archives compact as 2x2 cards).
    static std::vector<GalleryItem> scan_directory_expanded(const std::filesystem::path& dir,
                                                            SortMode sort_mode,
                                                            bool sort_reversed = false,
                                                            int max_depth = kDefaultScanDepth);
    static std::vector<GalleryItem> scan_roots_expanded(const std::vector<ScanRoot>& roots,
                                                        SortMode sort_mode,
                                                        bool sort_reversed = false);
    static std::vector<GalleryItem> scan_roots_expanded(
        const std::vector<std::filesystem::path>& roots,
        SortMode sort_mode,
        bool sort_reversed = false,
        int max_depth = kDefaultScanDepth);

    // Flat gallery mode: collects all media across subfolders up to max_depth levels deep into
    // a single continuous thumbnail grid with no folder cards or section header lines.
    static std::vector<GalleryItem> scan_directory_flat(const std::filesystem::path& dir,
                                                        SortMode sort_mode,
                                                        bool sort_reversed = false,
                                                        int max_depth = kDefaultScanDepth);
    static std::vector<GalleryItem> scan_roots_flat(const std::vector<ScanRoot>& roots,
                                                    SortMode sort_mode,
                                                    bool sort_reversed = false);
    static std::vector<GalleryItem> scan_roots_flat(
        const std::vector<std::filesystem::path>& roots,
        SortMode sort_mode,
        bool sort_reversed = false,
        int max_depth = kDefaultScanDepth);

    // Scans all images inside a .zip / .cbz archive as GalleryItems (directory-style view).
    static std::vector<GalleryItem> scan_archive(const std::filesystem::path& archive_path,
                                                 SortMode sort_mode,
                                                 bool sort_reversed = false);

    // Builds sorted GalleryItems from an explicit list of image paths (e.g. Favorites view).
    static std::vector<GalleryItem> scan_file_list(const std::vector<std::filesystem::path>& files,
                                                   SortMode sort_mode,
                                                   bool sort_reversed = false);

    // Single dispatch: runs exactly one of the scan_* primitives for a request.
    static std::vector<GalleryItem> scan_for(const ScanRequest& req);

    // Cache-key mode prefix: "E|" expanded (Line), "F|" flat, "C|" cards.
    static std::string scan_cache_prefix(const ScanRequest& req);

    // Returns all naturally-sorted image MediaKeys directly inside a directory.
    static std::vector<MediaKey> list_directory_images(const std::filesystem::path& dir);

    // Returns all naturally-sorted image MediaKeys inside a .cbz/.zip archive.
    static std::vector<MediaKey> list_archive_images(const std::filesystem::path& archive_path);

    // Collects MediaKeys that should be pre-thumbnailed in the background for monitored roots.
    static std::vector<MediaKey> collect_background_thumb_keys(
        const std::vector<ScanRoot>& roots);
    static std::vector<MediaKey> collect_background_thumb_keys(
        const std::vector<std::filesystem::path>& roots,
        int max_depth = kDefaultScanDepth);

    static void sort_items(std::vector<GalleryItem>& items,
                           SortMode sort_mode,
                           bool sort_reversed = false);

    // Clears the in-memory subdirectory inspection cache (e.g. when filesystem changes).
    static void clear_inspect_cache();

    // Rough memory estimate of a scan result (item structs + preview payloads), used to
    // bound caches that keep recent scans around. Deliberately approximate.
    static std::size_t estimate_scan_bytes(const std::vector<GalleryItem>& items);

    // Persists pending EXIF-date cache entries. force bypasses the write debounce
    // (used at app shutdown); scans only flush with the default debounced call.
    static void flush_exif_dates(bool force = false);

    // Number of actual EXIF-date cache file rewrites so far (test hook).
    static unsigned exif_date_cache_flush_count();
};

} // namespace kujira
