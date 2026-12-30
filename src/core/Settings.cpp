#include "core/Settings.hpp"
#include "core/AtomicFile.hpp"
#include "core/Strings.hpp"
#include "platform/PlatformSystem.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>

namespace kujira {

namespace fs = std::filesystem;

namespace {

fs::path normalize_path(const fs::path& p) {
    std::error_code ec;
    fs::path abs = fs::weakly_canonical(p, ec);
    if (ec) return p.lexically_normal();
    return abs;
}

} // namespace

void Settings::ensure_defaults() {
    if (indexed_dirs.empty()) {
        for (const auto& d : platform::default_picture_dirs()) {
            add_directory(d);
        }
    }
    thumb_size = std::clamp(thumb_size, 110, 400);
    default_scan_depth = std::clamp(default_scan_depth, kMinScanDepth, kMaxScanDepth);
    for (auto& [k, v] : dir_scan_depths) {
        v = std::clamp(v, kMinScanDepth, kMaxScanDepth);
    }
    strip_zoom = std::clamp(strip_zoom, 0.4f, 2.5f);
    strip_page_margin = std::clamp(strip_page_margin, 0, 120);
    strip_dimmer = std::clamp(strip_dimmer, 0, 210);
    slideshow_interval_sec = std::clamp(slideshow_interval_sec, 2, 30);
    window_width = std::clamp(window_width, 640, 3840);
    window_height = std::clamp(window_height, 480, 2160);
    if (active_root_index >= static_cast<int>(indexed_dirs.size())) {
        active_root_index = -1;
    }
}

bool Settings::add_directory(const fs::path& dir) {
    if (dir.empty()) return false;
    fs::path norm = normalize_path(dir);
    for (const auto& existing : indexed_dirs) {
        if (normalize_path(existing) == norm) {
            return false;
        }
    }
    indexed_dirs.push_back(norm);
    return true;
}

bool Settings::remove_directory(size_t index) {
    if (index >= indexed_dirs.size()) return false;
    const std::string key = path_generic_utf8(normalize_path(indexed_dirs[index]));
    dir_scan_depths.erase(key);
    indexed_dirs.erase(indexed_dirs.begin() + static_cast<ptrdiff_t>(index));
    if (active_root_index == static_cast<int>(index)) {
        active_root_index = -1;
    } else if (active_root_index > static_cast<int>(index)) {
        --active_root_index;
    }
    return true;
}

int Settings::scan_depth_for(const fs::path& dir) const {
    if (dir.empty()) return std::clamp(default_scan_depth, kMinScanDepth, kMaxScanDepth);
    const std::string key = path_generic_utf8(normalize_path(dir));
    if (auto it = dir_scan_depths.find(key); it != dir_scan_depths.end()) {
        return std::clamp(it->second, kMinScanDepth, kMaxScanDepth);
    }
    return std::clamp(default_scan_depth, kMinScanDepth, kMaxScanDepth);
}

void Settings::set_scan_depth_for(const fs::path& dir, int depth) {
    if (dir.empty()) return;
    const std::string key = path_generic_utf8(normalize_path(dir));
    dir_scan_depths[key] = std::clamp(depth, kMinScanDepth, kMaxScanDepth);
}

void Settings::apply_migrations(int from_version) {
    // v1 is the first versioned schema. Pre-version files (from_version == 0)
    // and v1 files need no transformation; newer versions load leniently,
    // known-keys-only with every value clamped at parse time.
    (void)from_version;
}

bool Settings::load(const fs::path& file_path) {
    std::ifstream in(file_path);
    if (!in) return false;

    std::vector<fs::path> loaded_dirs;
    std::unordered_map<std::string, int> loaded_depths;
    bool saw_folder_mode = false;
    int loaded_version = 0; // 0 = pre-versioning file
    std::string line;
    while (std::getline(in, line)) {
        line = trim_whitespace(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;

        std::string key = trim_whitespace(line.substr(0, eq));
        std::string val = trim_whitespace(line.substr(eq + 1));

        if (key == "dir" && !val.empty()) {
            loaded_dirs.push_back(utf8_to_path(val));
        } else if (key == "dir_depth" && !val.empty()) {
            auto bar = val.find('|');
            if (bar != std::string::npos && bar > 0 && bar + 1 < val.size()) {
                try {
                    int d = std::clamp(std::stoi(val.substr(0, bar)), kMinScanDepth, kMaxScanDepth);
                    fs::path p = normalize_path(utf8_to_path(val.substr(bar + 1)));
                    loaded_depths[path_generic_utf8(p)] = d;
                } catch (...) {}
            }
        } else if (key == "scan_depth") {
            try {
                default_scan_depth = std::clamp(std::stoi(val), kMinScanDepth, kMaxScanDepth);
            } catch (...) {}
        } else if (key == "theme") {
            theme = (val == "light") ? ThemeMode::LightSeaMist : ThemeMode::DarkOcean;
        } else if (key == "sort") {
            sort_mode = (val == "date") ? SortMode::Date : SortMode::Name;
        } else if (key == "sort_reversed") {
            sort_reversed = (val == "true" || val == "1" || val == "yes");
        } else if (key == "language" && !val.empty()) {
            language = val;
        } else if (key == "folder_mode") {
            saw_folder_mode = true;
            if (val == "line" || val == "1") folder_mode = FolderDisplayMode::Line;
            else if (val == "flat" || val == "2") folder_mode = FolderDisplayMode::Flat;
            else folder_mode = FolderDisplayMode::Card;
        } else if (key == "expand_folders") {
            if (!saw_folder_mode) {
                folder_mode = (val == "true" || val == "1" || val == "yes")
                                  ? FolderDisplayMode::Line
                                  : FolderDisplayMode::Card;
            }
        } else if (key == "frameless_gallery_tiles") {
            frameless_gallery_tiles = (val == "true" || val == "1" || val == "yes");
        } else if (key == "thumb_size") {
            try { thumb_size = std::clamp(std::stoi(val), 110, 400); } catch (...) {}
        } else if (key == "strip_zoom") {
            try { strip_zoom = std::clamp(std::stof(val), 0.4f, 2.5f); } catch (...) {}
        } else if (key == "strip_direction") {
            if (val == "horizontal_rtl") {
                strip_direction = StripDirection::Horizontal;
                strip_manga_rtl = true;
            } else if (val == "horizontal") {
                strip_direction = StripDirection::Horizontal;
            } else {
                strip_direction = StripDirection::Vertical;
            }
        } else if (key == "strip_manga_rtl") {
            strip_manga_rtl = (val == "true" || val == "1" || val == "yes");
        } else if (key == "strip_page_margin") {
            try { strip_page_margin = std::clamp(std::stoi(val), 0, 120); } catch (...) {}
        } else if (key == "reverse_scroll") {
            reverse_scroll = (val == "true" || val == "1" || val == "yes");
        } else if (key == "reverse_zoom") {
            reverse_zoom = (val == "true" || val == "1" || val == "yes");
        } else if (key == "touch_momentum") {
            try { touch_momentum = std::clamp(std::stof(val), 0.0f, 3.0f); } catch (...) {}
        } else if (key == "gallery_touchpad_speed") {
            try { gallery_touchpad_speed = std::clamp(std::stof(val), 0.1f, 3.0f); } catch (...) {}
        } else if (key == "gallery_wheel_speed" || key == "gallery_scroll_speed") {
            try { gallery_wheel_speed = std::clamp(std::stof(val), 0.2f, 3.0f); } catch (...) {}
        } else if (key == "comic_touchpad_speed") {
            try { comic_touchpad_speed = std::clamp(std::stof(val), 0.1f, 3.0f); } catch (...) {}
        } else if (key == "comic_wheel_speed" || key == "comic_scroll_speed") {
            try { comic_wheel_speed = std::clamp(std::stof(val), 0.2f, 3.0f); } catch (...) {}
        } else if (key == "touchpad_accel") {
            try { touchpad_accel = std::clamp(std::stof(val), 0.0f, 10.0f); } catch (...) {}
        } else if (key == "remember_light_level") {
            remember_light_level = (val == "true" || val == "1" || val == "yes");
        } else if (key == "strip_dimmer") {
            try { strip_dimmer = std::clamp(std::stoi(val), 0, 210); } catch (...) {}
        } else if (key == "import_use_subfolders") {
            import_use_subfolders = (val == "true" || val == "1" || val == "yes");
        } else if (key == "import_naming") {
            if (val == "flat") import_naming = ImportNaming::Flat;
            else if (val == "ym") import_naming = ImportNaming::YearMonth;
            else if (val == "y_ymd") import_naming = ImportNaming::YearSlashYMD;
            else import_naming = ImportNaming::YearMonthDay;
        } else if (key == "slideshow_interval") {
            try { slideshow_interval_sec = std::clamp(std::stoi(val), 2, 30); } catch (...) {}
        } else if (key == "window_width") {
            try { window_width = std::clamp(std::stoi(val), 640, 3840); } catch (...) {}
        } else if (key == "window_height") {
            try { window_height = std::clamp(std::stoi(val), 480, 2160); } catch (...) {}
        } else if (key == "window_maximized") {
            window_maximized = (val == "true" || val == "1" || val == "yes");
        } else if (key == "active_root_index") {
            try { active_root_index = std::stoi(val); } catch (...) {}
        } else if (key == "version") {
            try { loaded_version = std::stoi(val); } catch (...) {}
        }
    }

    apply_migrations(loaded_version);

    if (!loaded_dirs.empty()) {
        indexed_dirs.clear();
        for (const auto& d : loaded_dirs) {
            add_directory(d);
        }
    }
    dir_scan_depths = std::move(loaded_depths);
    if (!remember_light_level) {
        strip_dimmer = 0;
    }
    ensure_defaults();
    return true;
}

bool Settings::save(const fs::path& file_path) const {
    std::ostringstream out;
    out << "# Kujira Image Settings\n";
    out << "version = " << kCurrentVersion << "\n";
    out << "[general]\n";
    out << "theme = " << (theme == ThemeMode::LightSeaMist ? "light" : "dark") << "\n";
    out << "sort = " << (sort_mode == SortMode::Date ? "date" : "name") << "\n";
    out << "sort_reversed = " << (sort_reversed ? "true" : "false") << "\n";
    out << "language = " << language << "\n";
    const char* fm_str = "card";
    if (folder_mode == FolderDisplayMode::Line) fm_str = "line";
    else if (folder_mode == FolderDisplayMode::Flat) fm_str = "flat";
    out << "folder_mode = " << fm_str << "\n";
    out << "scan_depth = " << std::clamp(default_scan_depth, kMinScanDepth, kMaxScanDepth) << "\n";
    out << "expand_folders = " << (folder_mode == FolderDisplayMode::Line ? "true" : "false") << "\n";
    out << "frameless_gallery_tiles = " << (frameless_gallery_tiles ? "true" : "false") << "\n";
    out << "thumb_size = " << thumb_size << "\n";
    out << "strip_zoom = " << strip_zoom << "\n";
    const char* dir_str = (strip_direction == StripDirection::Vertical) ? "vertical" : "horizontal";
    out << "strip_direction = " << dir_str << "\n";
    out << "strip_manga_rtl = " << (strip_manga_rtl ? "true" : "false") << "\n";
    out << "strip_page_margin = " << strip_page_margin << "\n";
    out << "reverse_scroll = " << (reverse_scroll ? "true" : "false") << "\n";
    out << "reverse_zoom = " << (reverse_zoom ? "true" : "false") << "\n";
    out << "touch_momentum = " << touch_momentum << "\n";
    out << "gallery_touchpad_speed = " << gallery_touchpad_speed << "\n";
    out << "gallery_wheel_speed = " << gallery_wheel_speed << "\n";
    out << "comic_touchpad_speed = " << comic_touchpad_speed << "\n";
    out << "comic_wheel_speed = " << comic_wheel_speed << "\n";
    out << "touchpad_accel = " << touchpad_accel << "\n";
    out << "remember_light_level = " << (remember_light_level ? "true" : "false") << "\n";
    if (remember_light_level) {
        out << "strip_dimmer = " << strip_dimmer << "\n";
    }
    out << "import_use_subfolders = " << (import_use_subfolders ? "true" : "false") << "\n";
    const char* naming_str = "ymd";
    if (import_naming == ImportNaming::Flat) naming_str = "flat";
    else if (import_naming == ImportNaming::YearMonth) naming_str = "ym";
    else if (import_naming == ImportNaming::YearSlashYMD) naming_str = "y_ymd";
    out << "import_naming = " << naming_str << "\n";
    out << "slideshow_interval = " << slideshow_interval_sec << "\n";
    out << "window_width = " << window_width << "\n";
    out << "window_height = " << window_height << "\n";
    out << "window_maximized = " << (window_maximized ? "true" : "false") << "\n";
    out << "active_root_index = " << active_root_index << "\n";
    out << "\n[directories]\n";
    for (const auto& d : indexed_dirs) {
        const std::string g = path_generic_utf8(d);
        out << "dir = " << g << "\n";
        const std::string norm_key = path_generic_utf8(normalize_path(d));
        if (auto it = dir_scan_depths.find(norm_key); it != dir_scan_depths.end()) {
            out << "dir_depth = " << std::clamp(it->second, kMinScanDepth, kMaxScanDepth)
                << "|" << g << "\n";
        }
    }
    return atomic_write_text_file(file_path, out.str());
}

fs::path Settings::default_file_path() {
    return platform::config_dir() / "settings.ini";
}

} // namespace kujira
