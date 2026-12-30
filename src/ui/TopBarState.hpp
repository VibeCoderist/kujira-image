#pragma once

// One value object describing everything the TopBar renders: App fills it per
// view state and pushes it with a single TopBar::apply() call instead of
// chaining ~30 individual setters per sync.

#include "ui/TopBar.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace kujira {

struct TopBarState {
    // Mode & global chrome
    TopBarMode mode = TopBarMode::GalleryRoot;
    ThemeMode theme = ThemeMode::DarkOcean;
    SortMode sort = SortMode::Name;
    bool sort_reversed = false;
    FolderDisplayMode folder_mode = FolderDisplayMode::Card;
    int thumb_size = 160;
    StripDirection strip_direction = StripDirection::Horizontal;
    int strip_page_margin = 12;
    bool manga_rtl = false;
    bool reverse_scroll = false;
    bool reverse_zoom = false;
    float touch_momentum = 0.0f;
    float gallery_touchpad_speed = 0.2f;
    float gallery_wheel_speed = 1.4f;
    float comic_touchpad_speed = 0.3f;
    float comic_wheel_speed = 1.5f;
    float touchpad_accel = 0.6f;
    bool frameless_tiles = false;
    bool remember_light_level = false;
    bool gallery_has_images = false;
    bool file_manager_mode = false;
    bool slideshow_active = false;
    int slideshow_interval_sec = 5;

    // Root switcher
    std::vector<std::filesystem::path> roots;
    std::vector<int> root_depths;
    int active_root_index = 0;
    size_t saved_root_count = 0;
    size_t favorites_count = 0;

    // Gallery filter bar & selection
    bool filter_open = false;
    std::string filter_query;
    GalleryFilterKind filter_kind = GalleryFilterKind::All;
    size_t filter_shown = 0;
    size_t filter_total = 0;
    int select_count = 0;

    // Title block
    std::string title;
    std::string subtitle;

    // Lightbox-owned controls
    bool edit_open = false;
    EditParams edit_params;
    bool crop_active = false;
    std::string crop_aspect_label;
    bool compare_active = false;
    bool info_open = false;
    bool favorite_active = false;

    // Strip reader
    float reader_zoom = 1.0f;
    bool chapter_has_prev = false;
    bool chapter_has_next = false;

    // Import
    int import_selected = 0;
    std::filesystem::path import_dest;
    bool import_use_subfolders = false;
    ImportNaming import_naming = ImportNaming::YearMonthDay;
    bool importing = false;
    int import_prog_done = 0;
    int import_prog_total = 0;
    bool import_scanning = false;
    double import_anim_time = 0.0;
};

} // namespace kujira