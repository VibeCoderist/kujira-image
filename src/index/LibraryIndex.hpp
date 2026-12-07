#pragma once

#include "core/Types.hpp"

#include <filesystem>
#include <vector>

namespace kujira {

class LibraryIndex {
public:
    static constexpr size_t kMaxPreviewCount = 4;

    // Scans a single directory (non-recursive for grid items; peeks inside subdirs and .cbz
    // to gather up to 4 natural-sorted preview thumbnails and total item count).
    static std::vector<GalleryItem> scan_directory(const std::filesystem::path& dir,
                                                   SortMode sort_mode,
                                                   bool sort_reversed = false);

    // Scans and merges multiple root directories into one sorted list.
    static std::vector<GalleryItem> scan_roots(const std::vector<std::filesystem::path>& roots,
                                               SortMode sort_mode,
                                               bool sort_reversed = false);

    // Expanded gallery mode: unfolds subfolders directly into the gallery separated by
    // date / folder separator headers (keeps .cbz archives compact as 2x2 book cards).
    static std::vector<GalleryItem> scan_directory_expanded(const std::filesystem::path& dir,
                                                            SortMode sort_mode,
                                                            bool sort_reversed = false);
    static std::vector<GalleryItem> scan_roots_expanded(
        const std::vector<std::filesystem::path>& roots,
        SortMode sort_mode,
        bool sort_reversed = false);

    // Flat gallery mode: recursively collects all media across subfolders into a single
    // continuous thumbnail grid with no folder cards or section header lines.
    static std::vector<GalleryItem> scan_directory_flat(const std::filesystem::path& dir,
                                                        SortMode sort_mode,
                                                        bool sort_reversed = false);
    static std::vector<GalleryItem> scan_roots_flat(
        const std::vector<std::filesystem::path>& roots,
        SortMode sort_mode,
        bool sort_reversed = false);

    // Scans all images inside a .zip / .cbz archive as GalleryItems (directory-style view).
    static std::vector<GalleryItem> scan_archive(const std::filesystem::path& archive_path,
                                                 SortMode sort_mode,
                                                 bool sort_reversed = false);

    // Builds sorted GalleryItems from an explicit list of image paths (e.g. Favorites view).
    static std::vector<GalleryItem> scan_file_list(const std::vector<std::filesystem::path>& files,
                                                   SortMode sort_mode,
                                                   bool sort_reversed = false);

    // Returns all naturally-sorted image MediaKeys directly inside a directory.
    static std::vector<MediaKey> list_directory_images(const std::filesystem::path& dir);

    // Returns all naturally-sorted image MediaKeys inside a .cbz/.zip archive.
    static std::vector<MediaKey> list_archive_images(const std::filesystem::path& archive_path);

    // Collects MediaKeys that should be pre-thumbnailed in the background for monitored roots:
    // all loose images + the first 4 preview images of every subdirectory and .cbz archive.
    static std::vector<MediaKey> collect_background_thumb_keys(
        const std::vector<std::filesystem::path>& roots);

    static void sort_items(std::vector<GalleryItem>& items,
                           SortMode sort_mode,
                           bool sort_reversed = false);

    // Clears the in-memory subdirectory inspection cache (e.g. when filesystem changes).
    static void clear_inspect_cache();
};

} // namespace kujira
