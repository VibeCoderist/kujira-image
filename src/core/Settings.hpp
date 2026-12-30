#pragma once

#include "core/Types.hpp"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace kujira {

struct Settings {
    static constexpr int kMinScanDepth = 0;
    static constexpr int kMaxScanDepth = 10;
    static constexpr int kCurrentVersion = 1; // Schema version written by save(); see apply_migrations().

    std::vector<std::filesystem::path> indexed_dirs;
    int default_scan_depth = 1; // Default subdirectory scan depth (0 = root files only, 1..10 = subdir levels)
    std::unordered_map<std::string, int> dir_scan_depths; // normalized generic path -> depth (0..10)
    ThemeMode theme = ThemeMode::DarkOcean;
    SortMode sort_mode = SortMode::Name;
    bool sort_reversed = false; // False: A-Z / Newest first; True: Z-A / Oldest first
    std::string language = "en"; // Language code matching lang/<code>.lang
    FolderDisplayMode folder_mode = FolderDisplayMode::Card; // Card (2x2), Line (headers), or Flat (recursive grid)
    bool frameless_gallery_tiles = false; // Render gallery images without surrounding rounded card boxes and tighter spacing
    int thumb_size = 220; // Pixels per tile cell width/height (preserved)
    float strip_zoom = 1.0f; // Strip/comic reader zoom level (preserved)
    StripDirection strip_direction = StripDirection::Vertical; // Vertical or Horizontal comic flow
    bool strip_manga_rtl = false; // When horizontal, read Right-to-Left (manga)
    int strip_page_margin = 4; // Pixels of gap/margin between comic pages (0..120)
    bool reverse_scroll = false; // Invert mouse-wheel scroll direction (vertical & horizontal)
    bool reverse_zoom = false; // Invert mouse-wheel zoom direction
    float touch_momentum = 1.5f; // Touch flick inertia multiplier (0.0 = Off .. 3.0)
    float gallery_touchpad_speed = 0.2f; // Gallery touchpad scroll speed (0.1 .. 3.0)
    float gallery_wheel_speed = 1.4f;    // Gallery mouse-wheel scroll speed (0.2 .. 3.0)
    float comic_touchpad_speed = 0.3f;   // Comic/strip touchpad scroll speed (0.1 .. 3.0)
    float comic_wheel_speed = 1.5f;      // Comic/strip mouse-wheel scroll speed (0.2 .. 3.0)
    float touchpad_accel = 0.6f;         // Touchpad fast-swipe acceleration factor (0.0 .. 10.0)
    bool remember_light_level = false; // If true, preserve dimmer/light level across sessions/books
    int strip_dimmer = 0; // 0..210 night-reading dimmer overlay alpha
    bool import_use_subfolders = true; // Organize camera imports into date subfolders
    ImportNaming import_naming = ImportNaming::YearMonthDay;
    int slideshow_interval_sec = 5; // 3, 5, or 8 seconds
    int window_width = 1280;
    int window_height = 840;
    bool window_maximized = false;
    int active_root_index = -1; // -1 = All roots, >= 0 = specific indexed_dirs[i]

    // Populates indexed_dirs with platform defaults if empty.
    void ensure_defaults();

    // Adds a directory if not already present. Returns true if added.
    bool add_directory(const std::filesystem::path& dir);

    // Removes a directory by index.
    bool remove_directory(size_t index);

    // Returns configured scan depth (0..10) for a directory, falling back to default_scan_depth.
    int scan_depth_for(const std::filesystem::path& dir) const;

    // Sets a per-directory scan depth override (clamped 0..10).
    void set_scan_depth_for(const std::filesystem::path& dir, int depth);

    // Load from INI file. Returns true if file existed and was parsed.
    bool load(const std::filesystem::path& file_path);

    // Save to INI file (creating parent directories if needed).
    bool save(const std::filesystem::path& file_path) const;

    static std::filesystem::path default_file_path();

    // Migration seam for versioned INI files. `from_version == 0` means a
    // pre-versioning file; future schemas transform fields here. Files newer
    // than the app load leniently (known keys only, values clamped at parse
    // time), so no rollback path is required.
    static void apply_migrations(int from_version);
};

} // namespace kujira
