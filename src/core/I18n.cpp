#include "core/I18n.hpp"
#include "core/Utf8.hpp"

#include <algorithm>
#include <fstream>
#include <unordered_set>

namespace kujira {

namespace fs = std::filesystem;

namespace {

std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

} // namespace

I18n& I18n::instance() {
    static I18n inst;
    return inst;
}

I18n::I18n() {
    load_builtin_english();
    active_ = fallback_en_;
}

void I18n::load_builtin_english() {
    fallback_en_ = {
        {"_meta.code", "en"},
        {"_meta.name", "English"},

        // TopBar buttons & labels
        {"btn.back", "Back"},
        {"btn.all_folders", "All Folders"},
        {"btn.no_folders", "No Folders"},
        {"btn.add_folder", "+ Add Folder..."},
        {"btn.favorites", "Favorites"},
        {"btn.import", "Import"},
        {"btn.sort_name", "Name"},
        {"btn.sort_date", "Date"},
        {"btn.sort_new", "New"},
        {"btn.sort_old", "Old"},
        {"btn.folders_card", "Folders: Card"},
        {"btn.folders_line", "Folders: Line"},
        {"btn.folders_flat", "Folders: Flat"},
        {"btn.strip", "Comic"},
        {"btn.flow_vertical", "Vertical"},
        {"btn.flow_horizontal", "Horizontal"},
        {"btn.flow_rtl", "Manga (RTL)"},
        {"btn.gap", "Gap: {0}px"},
        {"btn.copy_to", "Copy to..."},
        {"btn.move_to", "Move to..."},
        {"btn.favorite", "Favorite"},
        {"btn.trash", "Trash"},
        {"btn.prev_ch", "< Ch"},
        {"btn.next_ch", "Ch >"},
        {"select.title", "{0} selected"},
        {"filter.placeholder", "Type to filter by name or date..."},
        {"filter.all", "All"},
        {"filter.photos", "Photos"},
        {"filter.videos", "Videos"},
        {"btn.size", "Size"},
        {"btn.zoom", "Zoom"},
        {"btn.edit", "Edit"},
        {"btn.fit", "Fit"},
        {"btn.auto", "Auto"},
        {"btn.more", "More v"},
        {"btn.crop", "Crop"},
        {"btn.compare", "Compare"},
        {"btn.save_copy", "Save Copy"},
        {"btn.flip", "Flip"},
        {"btn.undo", "Undo"},
        {"btn.redo", "Redo"},
        {"btn.reset", "Reset"},
        {"btn.new", "New"},
        {"btn.all", "All"},
        {"btn.none", "None"},
        {"btn.options", "Options v"},
        {"btn.change", "Change..."},
        {"btn.dim_minus", "Light-"},
        {"btn.dim_plus", "Light+"},

        // Edit sliders
        {"slider.bright", "Bright"},
        {"slider.contrast", "Contrast"},
        {"slider.sat", "Sat"},
        {"slider.warm", "Warm"},
        {"slider.exposure", "Exposure"},
        {"slider.shadows", "Shadows"},
        {"slider.highlights", "Highl."},
        {"slider.sharpen", "Sharpen"},
        {"slider.vignette", "Vignette"},
        {"slider.level", "Level"},

        // Presets
        {"preset.0", "Natural"},
        {"preset.1", "Vivid"},
        {"preset.2", "Ocean Cool"},
        {"preset.3", "Golden"},
        {"preset.4", "B&W"},
        {"preset.5", "Soft Film"},

        // Hamburger Menu
        {"menu.import_folder", "Import from Camera / Folder..."},
        {"menu.import_device", "Import: {0}"},
        {"menu.slideshow_start", "Start Slideshow (S)"},
        {"menu.slideshow_stop", "Stop Slideshow"},
        {"menu.slideshow_speed", "Slideshow interval: {0}s"},
        {"menu.copy_image", "Copy Image (Ctrl+C)"},
        {"menu.print_image", "Print / Open External (Ctrl+P)"},
        {"menu.open_folder", "Open in File Manager"},
        {"menu.trash_image", "Move to Trash (Del)"},
        {"menu.remember_light", "Remember light level"},
        {"menu.comic_scroll_sub", "Comic & Scroll"},
        {"menu.comic_margin", "Comic Margin: {0}px"},
        {"menu.manga_rtl", "Manga Mode (Right-to-Left)"},
        {"menu.reverse_scroll", "Reverse Scroll Direction"},
        {"menu.reverse_zoom", "Reverse Zoom Direction"},
        {"menu.touch_momentum", "Touch Momentum: {0}"},
        {"value.off", "Off"},
        {"menu.filter", "Search / Filter (Ctrl+F)"},
        {"menu.select_photos", "Select Photos"},
        {"menu.register_app", "Register as Default Photo App"},
        {"menu.check_updates", "Check for Updates..."},
        {"menu.save_email", "Save Smaller Copy (Email)"},
        {"menu.set_wallpaper", "Set as Desktop Wallpaper"},
        {"menu.dark_theme", "Dark Ocean theme"},
        {"menu.frameless_tiles", "Borderless gallery tiles"},
        {"menu.language", "Language: {0}"},
        {"device.usb_phone", "USB Phone / Camera"},
        {"device.usb_camera", "USB Camera"},
        {"device.camera_sd", "Camera / SD Card"},

        // Import Options & Status
        {"import.to", "To: {0}"},
        {"import.organize_subfolders", "Organize into date subfolders"},
        {"import.folder_naming", "Folder naming:"},
        {"import.direct_note", "Photos will be copied straight into the destination folder."},
        {"import.btn_count", "Import ({0})"},
        {"import.importing", "Importing {0}/{1}"},
        {"import.scanning_title", "Scanning {0}..."},
        {"import.scanning_found", "{0} photos found"},
        {"import.scanning_sub", "Scanning... {0} found"},
        {"import.selected_sub", "{0} selected / {1}"},
        {"import.badge_imported", "Imported"},

        // Gallery & Viewer labels
        {"gallery.items_count", "{0} items"},
        {"gallery.empty_title", "Quiet waters — no images here yet"},
        {"gallery.empty_sub", "Click + in the top bar to add a photo folder, or launch with a folder path."},
        {"gallery.import_empty_title", "No photos found on this device or folder"},
        {"gallery.import_empty_sub", "Connect a camera / SD card or choose another folder to import."},
        {"gallery.import_device_empty_sub",
         "Unlock your device and allow File Transfer (MTP) on its screen — photos will load automatically."},
        {"gallery.comics_section", "Comics & Archives"},
        {"gallery.photos_section", "Photos"},
        {"lightbox.loading", "Loading image..."},
        {"lightbox.original", "Original (Before)"},
        {"lightbox.info_file", "File"},
        {"lightbox.info_date", "Date"},
        {"lightbox.info_camera", "Camera"},
        {"lightbox.info_shot", "Shot"},
        {"lightbox.info_size", "Size"},
        {"lightbox.info_folder", "Folder"},
        {"strip.page", "Page {0} / {1}"},
        {"strip.loading_page", "Loading page {0}..."},
        {"strip.empty", "No readable pages found in this archive."},

        {"ctx.open", "Open"},
        {"ctx.play_video", "Play Video"},
        {"ctx.read_comic", "Read as Comic"},
        {"ctx.select", "Select"},
        {"ctx.rename", "Rename (F2)"},
        {"ctx.add_to_folders", "Add to Folder List"},
        {"ctx.remove_from_list", "Remove from List"},
        {"ctx.scan_depth", "Scan depth"},
        {"folder.temp_badge", "Temp"},
        {"dialog.rename_title", "Rename"},
        {"dialog.rename_ok", "Rename"},
        {"dialog.cancel", "Cancel"},

        // Toasts
        {"toast.sort_newest", "Sort: Newest first"},
        {"toast.sort_oldest", "Sort: Oldest first"},
        {"toast.sort_az", "Sort: A to Z"},
        {"toast.sort_za", "Sort: Z to A"},
        {"toast.folders_line", "Folders separated by date/folder lines"},
        {"toast.folders_flat", "All thumbnails shown flat across folders"},
        {"toast.comic_vertical", "Comic view: Vertical"},
        {"toast.comic_horizontal", "Comic view: Horizontal"},
        {"toast.comic_rtl", "Comic view: Manga (Right-to-Left)"},
        {"toast.comic_margin", "Comic page margin: {0}px"},
        {"toast.manga_rtl_on", "Manga mode (Right-to-Left): On"},
        {"toast.manga_rtl_off", "Manga mode (Right-to-Left): Off"},
        {"toast.reverse_scroll_on", "Reverse scroll direction: On"},
        {"toast.reverse_scroll_off", "Reverse scroll direction: Off"},
        {"toast.reverse_zoom_on", "Reverse zoom direction: On"},
        {"toast.reverse_zoom_off", "Reverse zoom direction: Off"},
        {"toast.touch_momentum", "Touch momentum: {0}"},
        {"toast.frameless_tiles_on", "Borderless gallery tiles: On"},
        {"toast.frameless_tiles_off", "Borderless gallery tiles: Off"},
        {"toast.resumed_page", "Resumed at page {0}"},
        {"toast.registered_app", "Kujira Image registered in Open With / Default Apps"},
        {"toast.register_app_failed", "Could not register file associations"},
        {"toast.saved_email_copy", "Saved email copy: {0}"},
        {"toast.wallpaper_set", "Desktop wallpaper updated"},
        {"toast.wallpaper_failed", "Could not set desktop wallpaper"},
        {"toast.batch_copied", "Copied {0} photo(s) to {1}"},
        {"toast.batch_moved", "Moved {0} item(s) to {1}"},
        {"toast.batch_favorited", "Added {0} photo(s) to Favorites"},
        {"toast.batch_trashed", "Moved {0} photo(s) to Trash"},
        {"toast.folders_card", "Folders shown as 2x2 cards"},
        {"toast.fav_added", "Added to Favorites"},
        {"toast.fav_removed", "Removed from Favorites"},
        {"toast.saved_copy", "Saved copy: {0}"},
        {"toast.save_failed", "Could not save edited copy"},
        {"toast.auto_enhanced", "Auto-Enhanced"},
        {"toast.edits_reset", "Edits reset"},
        {"toast.trash_moved", "Moved to Trash: {0}"},
        {"toast.imported_done", "Imported {0} photo(s)"},
        {"toast.language_set", "Language: {0}"},
        {"toast.camera_detected", "Camera / SD detected: {0} — click Import"},
        {"toast.folder_removed", "Removed folder from index"},
        {"toast.no_folder_selected", "No folder selected"},
        {"toast.folder_indexed", "Indexed folder: {0}"},
        {"toast.light_preserved", "Light level will be preserved"},
        {"toast.light_reset", "Light level will reset to default"},
        {"toast.no_import_source", "No import source selected"},
        {"toast.import_dest", "Import destination: {0}"},
        {"toast.clipboard_copied", "Image copied to clipboard"},
        {"toast.clipboard_unavailable", "Clipboard copy unavailable"},
        {"toast.sent_print", "Sent photo to system viewer / print"},
        {"toast.undo", "Undo"},
        {"toast.redo", "Redo"},
        {"toast.no_slideshow_images", "No images in this view for slideshow"},
        {"toast.slideshow_started", "Slideshow started (Space to pause, Esc to exit)"},
        {"toast.slideshow_stopped", "Slideshow stopped"},
        {"toast.trash_archive_err", "Cannot move archive pages to Trash"},
        {"toast.trash_failed", "Could not move file to Trash"},
        {"toast.no_strip_images", "No direct images in folder for strip reader"},
        {"toast.no_archive_images", "No readable images inside archive"},
        {"toast.cancelling_import", "Cancelling import..."},
        {"toast.found_photos", "Found {0} photos ({1} new)"},
        {"toast.allow_file_transfer",
         "No files found — unlock your device and allow File Transfer (MTP)"},
        {"toast.renamed", "Renamed to {0}"},
        {"toast.rename_invalid", "Invalid file or folder name"},
        {"toast.rename_exists", "An item with that name already exists"},
        {"toast.rename_failed", "Could not rename item"},
        {"toast.checking_updates", "Checking for updates..."},
        {"toast.up_to_date", "You're up to date (v{0})"},
        {"toast.update_available", "Update available: {0} — opening download page"},
        {"toast.update_failed", "Could not check for updates (offline?)"},
        {"toast.scan_depth_set", "Folder scan depth: {0}"},

        // Months (0..11)
        {"month.0", "January"},
        {"month.1", "February"},
        {"month.2", "March"},
        {"month.3", "April"},
        {"month.4", "May"},
        {"month.5", "June"},
        {"month.6", "July"},
        {"month.7", "August"},
        {"month.8", "September"},
        {"month.9", "October"},
        {"month.10", "November"},
        {"month.11", "December"},
        {"date.unknown", "Unknown Date"},
    };
}

bool I18n::parse_lang_file(const fs::path& path,
                           std::unordered_map<std::string, std::string>& out_map,
                           LanguageMeta* out_meta) const {
    std::ifstream in(path);
    if (!in) return false;

    std::string code = path_stem_utf8(path);
    std::string name = code;
    std::string line;
    bool first_line = true;

    while (std::getline(in, line)) {
        // Strip UTF-8 BOM if present
        if (first_line && line.size() >= 3 &&
            static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF) {
            line.erase(0, 3);
        }
        first_line = false;

        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;

        std::string k = trim(line.substr(0, eq));
        std::string v = trim(line.substr(eq + 1));
        if (k.empty()) continue;

        if (k == "_meta.code" && !v.empty()) code = v;
        else if (k == "_meta.name" && !v.empty()) name = v;
        out_map[k] = std::move(v);
    }

    if (out_meta) {
        out_meta->code = std::move(code);
        out_meta->name = std::move(name);
        out_meta->file_path = path;
    }
    return true;
}

void I18n::discover(const fs::path& exe_dir) {
    languages_.clear();
    std::unordered_set<std::string> seen_codes;

    std::vector<fs::path> search_dirs;
    if (!exe_dir.empty()) {
        fs::path clean_dir = exe_dir.lexically_normal();
        if (!clean_dir.empty() && clean_dir.filename().empty()) {
            clean_dir = clean_dir.parent_path();
        }
        search_dirs.push_back(clean_dir / "lang");
        search_dirs.push_back(clean_dir / "assets" / "lang");
        search_dirs.push_back(clean_dir.parent_path() / "share" / "kujira" / "lang");
        search_dirs.push_back(clean_dir.parent_path() / "assets" / "lang");
    }
#ifndef _WIN32
    search_dirs.push_back(fs::path("/usr/local/share/kujira/lang"));
    search_dirs.push_back(fs::path("/usr/share/kujira/lang"));
#endif
    search_dirs.push_back(fs::current_path() / "lang");
    search_dirs.push_back(fs::current_path() / "assets" / "lang");

    std::error_code ec;
    for (const auto& dir : search_dirs) {
        if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) continue;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            std::error_code eec;
            if (!entry.is_regular_file(eec)) continue;
            if (entry.path().extension() != ".lang") continue;

            std::unordered_map<std::string, std::string> dummy;
            LanguageMeta meta;
            if (parse_lang_file(entry.path(), dummy, &meta) &&
                seen_codes.insert(meta.code).second) {
                languages_.push_back(std::move(meta));
            }
        }
    }

    // Always ensure built-in English is present even if lang/ wasn't deployed
    if (seen_codes.insert("en").second) {
        languages_.push_back(LanguageMeta{"en", "English", {}});
    }

    std::sort(languages_.begin(), languages_.end(), [](const LanguageMeta& a, const LanguageMeta& b) {
        if (a.code == "en") return true;
        if (b.code == "en") return false;
        return a.name < b.name;
    });
}

bool I18n::set_language(const std::string& code) {
    active_ = fallback_en_;
    current_code_ = "en";

    for (const auto& lang : languages_) {
        if (lang.code == code) {
            current_code_ = lang.code;
            if (!lang.file_path.empty()) {
                parse_lang_file(lang.file_path, active_, nullptr);
            }
            return true;
        }
    }
    return code == "en";
}

std::string I18n::current_name() const {
    for (const auto& lang : languages_) {
        if (lang.code == current_code_) return lang.name;
    }
    return "English";
}

std::string I18n::cycle_language() {
    if (languages_.size() <= 1) return current_code_;
    size_t idx = 0;
    for (size_t i = 0; i < languages_.size(); ++i) {
        if (languages_[i].code == current_code_) {
            idx = i;
            break;
        }
    }
    const auto& next = languages_[(idx + 1) % languages_.size()];
    set_language(next.code);
    return current_code_;
}

std::string I18n::tr(const std::string& key, const std::string& fallback) const {
    if (auto it = active_.find(key); it != active_.end()) {
        return it->second;
    }
    if (auto it = fallback_en_.find(key); it != fallback_en_.end()) {
        return it->second;
    }
    return fallback.empty() ? key : fallback;
}

std::string I18n::tr_fmt(const std::string& key,
                         const std::string& arg0,
                         const std::string& arg1) const {
    std::string out = tr(key);
    auto replace_all = [&](const std::string& tok, const std::string& val) {
        size_t pos = 0;
        while ((pos = out.find(tok, pos)) != std::string::npos) {
            out.replace(pos, tok.size(), val);
            pos += val.size();
        }
    };
    replace_all("{0}", arg0);
    replace_all("{1}", arg1);
    return out;
}

} // namespace kujira
