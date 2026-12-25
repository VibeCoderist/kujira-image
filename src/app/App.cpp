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

// Upper bound (estimated bytes) for the recent-scan cache; oldest entries are evicted
// first once a new scan would exceed it (see the gallery-scan completion block).
constexpr std::size_t kScanCacheMaxBytes = 256ULL * 1024ULL * 1024ULL;

App::~App() {
    shutdown();
}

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

fs::path App::default_import_dest() const {
    if (!import_dest_dir_.empty()) return import_dest_dir_;
    if (!settings_.indexed_dirs.empty()) return settings_.indexed_dirs.front();
    if (!temp_roots_.empty()) return temp_roots_.front().path;
    auto defs = platform::default_picture_dirs();
    return defs.empty() ? fs::current_path() : defs.front();
}

bool App::init(const std::vector<fs::path>& cli_paths, const fs::path& import_test_source) {
    if (!settings_.load(Settings::default_file_path())) {
        // First launch: automatically greet the user in their OS language (e.g. Norsk on Norwegian Windows!)
        settings_.language = platform::detect_system_language();
    }
    settings_.ensure_defaults();
    favorites_.load(Favorites::default_file_path());
    reading_progress_.load(ReadingProgress::default_file_path());

    fs::path direct_archive;
    fs::path direct_image;
    active_root_index_ = settings_.active_root_index;

    if (!cli_paths.empty()) {
        std::error_code ec;
        auto find_in = [](const std::vector<fs::path>& list, const fs::path& needle) -> int {
            std::error_code nec;
            fs::path cn = fs::weakly_canonical(needle, nec);
            if (nec) cn = needle;
            const std::string key = path_generic_utf8(cn);
            for (size_t i = 0; i < list.size(); ++i) {
                std::error_code lec;
                fs::path lp = fs::weakly_canonical(list[i], lec);
                if (lec) lp = list[i];
                if (path_generic_utf8(lp) == key) return static_cast<int>(i);
            }
            return -1;
        };

        auto find_in_temp = [](const std::vector<TempRoot>& list, const fs::path& needle) -> int {
            std::error_code nec;
            fs::path cn = fs::weakly_canonical(needle, nec);
            if (nec) cn = needle;
            const std::string key = path_generic_utf8(cn);
            for (size_t i = 0; i < list.size(); ++i) {
                std::error_code lec;
                fs::path lp = fs::weakly_canonical(list[i].path, lec);
                if (lec) lp = list[i].path;
                if (path_generic_utf8(lp) == key) return static_cast<int>(i);
            }
            return -1;
        };

        auto add_cli_dir = [&](const fs::path& raw_dir, int temp_depth) {
            if (raw_dir.empty()) return;
            std::error_code cec;
            fs::path norm = fs::weakly_canonical(raw_dir, cec);
            if (cec) norm = raw_dir;
            int saved_idx = find_in(settings_.indexed_dirs, norm);
            if (saved_idx >= 0) {
                active_root_index_ = saved_idx;
                return;
            }
            int temp_idx = find_in_temp(temp_roots_, norm);
            if (temp_idx < 0) {
                temp_roots_.push_back(TempRoot{
                    norm,
                    std::clamp(temp_depth, Settings::kMinScanDepth, Settings::kMaxScanDepth),
                    false,
                });
                temp_idx = static_cast<int>(temp_roots_.size() - 1);
            }
            active_root_index_ = static_cast<int>(settings_.indexed_dirs.size()) + temp_idx;
        };

        for (const auto& p : cli_paths) {
            ec.clear();
            if (fs::is_directory(p, ec)) {
                add_cli_dir(p, settings_.default_scan_depth);
            } else if (fs::is_regular_file(p, ec)) {
                if (is_supported_archive_extension(p) && direct_archive.empty()) {
                    direct_archive = fs::weakly_canonical(p, ec);
                    if (ec) direct_archive = p;
                    // Opening a single file: list only direct files in its folder when going back
                    add_cli_dir(direct_archive.parent_path(), 0);
                } else if (is_supported_image_extension(p) && direct_image.empty()) {
                    direct_image = fs::weakly_canonical(p, ec);
                    if (ec) direct_image = p;
                    // Opening an image file: depth 0 so going back never triggers a recursive scan
                    add_cli_dir(direct_image.parent_path(), 0);
                }
            }
        }
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) < 0) {
        std::fprintf(stderr, "Kujira: SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }

    int img_flags = IMG_INIT_PNG | IMG_INIT_JPG | IMG_INIT_WEBP;
    if ((IMG_Init(img_flags) & (IMG_INIT_PNG | IMG_INIT_JPG)) == 0) {
        std::fprintf(stderr, "Kujira: IMG_Init warning: %s\n", IMG_GetError());
    }

    if (TTF_Init() < 0) {
        std::fprintf(stderr, "Kujira: TTF_Init failed: %s\n", TTF_GetError());
        return false;
    }

    // Discover pluggable .lang files next to executable or in assets/lang/ and apply saved language
    {
        fs::path exe_dir;
        if (char* base = SDL_GetBasePath()) {
            exe_dir = utf8_to_path(base);
            SDL_free(base);
        }
        I18n::instance().discover(exe_dir);
        I18n::instance().set_language(settings_.language);
        topbar_.apply_language();
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    normal_win_w_ = settings_.window_width;
    normal_win_h_ = settings_.window_height;
    window_ = SDL_CreateWindow("Kujira Image",
                               SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               settings_.window_width, settings_.window_height,
                               SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN |
                                   SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window_) {
        std::fprintf(stderr, "Kujira: Could not create window: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetWindowMinimumSize(window_, 640, 440);
    SDL_GetWindowPosition(window_, &normal_win_x_, &normal_win_y_);
    platform::configure_frameless_window(window_);
    SDL_RaiseWindow(window_);
    if (const char* drv = SDL_GetCurrentVideoDriver();
        drv && (std::string(drv) == "x11" || std::string(drv) == "windows")) {
        use_manual_drag_ = true;
    }
    SDL_SetWindowHitTest(window_, &App::window_hit_test, this);

    if (settings_.window_maximized) {
        toggle_maximize();
    }

    if (SurfacePtr icon = vector_icons::create_whale_window_icon(64)) {
        SDL_SetWindowIcon(window_, icon.get());
    }

    renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer_) {
        renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!renderer_) {
        std::fprintf(stderr, "Kujira: Could not create renderer: %s\n", SDL_GetError());
        return false;
    }
    {
        SDL_RendererInfo rinfo{};
        if (SDL_GetRendererInfo(renderer_, &rinfo) == 0) {
            has_vsync_ = (rinfo.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
        }
    }

    SDL_EventState(SDL_FINGERDOWN, SDL_ENABLE);
    SDL_EventState(SDL_FINGERUP, SDL_ENABLE);
    SDL_EventState(SDL_FINGERMOTION, SDL_ENABLE);
    SDL_EventState(SDL_MULTIGESTURE, SDL_ENABLE);

    cursor_arrow_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
    cursor_hand_ = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);

    if (!fonts_.init()) {
        std::fprintf(stderr, "Kujira: Warning: no system UI font found.\n");
    }
#ifdef _WIN32
    if (std::getenv("KUJIRA_DEBUG")) {
        SDL_RendererInfo rinfo{};
        SDL_GetRendererInfo(renderer_, &rinfo);
        std::fprintf(stderr, "Kujira: renderer=%s font_ok=%d font=%s\n",
                     rinfo.name ? rinfo.name : "?",
                     fonts_.is_ready() ? 1 : 0,
                     path_to_utf8(fonts_.font_path()).c_str());
        std::fflush(stderr);
    }
#endif

    // Keep up to 2000 thumbnails resident on GPU (~500 4-thumb folder collages or 2000 photos)
    // so scrolling down and back up never evicts and reloads recently seen folders.
    thumbs_ = std::make_unique<ThumbCache>(platform::cache_dir(), 2000);

    int ww = 0, wh = 0;
    SDL_GetWindowSize(window_, &ww, &wh);
    gallery_.set_tile_size(settings_.thumb_size, ww, std::max(1, wh - TopBar::kMainHeight));
    gallery_.set_frameless_tiles(settings_.frameless_gallery_tiles);
    gallery_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom,
                                settings_.touch_momentum);
    lightbox_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom);
    strip_reader_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom,
                                     settings_.touch_momentum);

    wire_callbacks();

    // Trigger initial async camera / SD device check (never blocks startup)
    // Trigger immediate startup baseline poll so pre-connected devices are recorded right at launch
    device_poll_timer_ = 2.5;
    poll_devices_if_due(0.0);

    reload_gallery(true);
    queue_background_thumbnails();

    monitor_.start(all_combined_roots(), [this]() {
        monitor_dirty_.store(true, std::memory_order_release);
    });

    if (!import_test_source.empty()) {
        open_import_session(path_filename_utf8(import_test_source), import_test_source);
    } else if (!direct_archive.empty()) {
        open_archive_as_strip(direct_archive);
    } else if (!direct_image.empty()) {
        auto imgs = LibraryIndex::list_directory_images(direct_image.parent_path());
        size_t idx = 0;
        for (size_t i = 0; i < imgs.size(); ++i) {
            if (imgs[i].file_path == direct_image) {
                idx = i;
                break;
            }
        }
        if (!imgs.empty()) {
            view_state_ = ViewState::Lightbox;
            lightbox_.open(std::move(imgs), idx);
            sync_topbar();
        }
    }

    return true;
}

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
    cb.on_prev_chapter = [this]() { open_sibling_chapter(-1); };
    cb.on_next_chapter = [this]() { open_sibling_chapter(1); };
    cb.on_cycle_reader_margin = [this]() { cycle_reader_margin(); };
    cb.on_toggle_fullscreen = [this]() { toggle_fullscreen(); };
    cb.on_window_minimize = [this]() { minimize_window(); };
    cb.on_window_toggle_maximize = [this]() { toggle_maximize(); };
    cb.on_window_close = [this]() { running_ = false; };
}

void App::wire_view_callbacks() {
    gallery_.set_on_activate([this](size_t index, const GalleryItem& item) { open_gallery_item(index, item); });
    gallery_.set_on_tile_size_changed([this](int px) { gallery_tile_size_changed(px); });
    gallery_.set_on_toggle_favorite([this](size_t index, const GalleryItem& item) { gallery_toggle_favorite(index, item); });
    gallery_.set_on_selection_changed([this](int /*count*/) { sync_topbar(); });
    gallery_.set_on_quick_select([this](size_t index, bool shift_range) { gallery_quick_select(index, shift_range); });
    gallery_.set_on_ensure_select_mode([this]() { ensure_gallery_select_mode(); });
    gallery_.set_on_context_action([this](size_t index, const GalleryItem& item, GalleryContextAction act) { handle_gallery_context_action(index, item, act); });

    strip_reader_.set_on_zoom_changed([this](float z) { reader_zoom_changed(z); });
    strip_reader_.set_on_dimmer_changed([this](int alpha) { reader_dimmer_changed(alpha); });

    lightbox_.set_on_changed([this]() { sync_lightbox_topbar(); });
    lightbox_.set_on_reveal_folder([](const fs::path& p) { platform::reveal_in_file_manager(p); });
    lightbox_.set_on_context_action([this](LightboxContextAction act) { handle_lightbox_context_action(act); });
}

// ---- Actions invoked by the callbacks above (extracted for uniform wiring) ----

void App::select_root(int root_idx) {
    active_root_index_ = root_idx;
    if (root_idx < static_cast<int>(settings_.indexed_dirs.size())) {
        settings_.active_root_index = root_idx;
        persist_settings();
    }
    current_subdir_.clear();
    nav_stack_.clear();
    reload_gallery(true);
}

void App::remove_root(int root_idx) {
    if (root_idx < 0 || root_idx >= static_cast<int>(settings_.indexed_dirs.size())) return;
    const int old_active = active_root_index_;
    if (settings_.remove_directory(static_cast<size_t>(root_idx))) {
        if (old_active == root_idx) {
            active_root_index_ = -1;
        } else if (old_active > root_idx) {
            --active_root_index_;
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
    const bool was_active = (active_root_index_ == root_idx);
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
        active_root_index_ = new_idx;
        settings_.active_root_index = new_idx;
    } else if (active_root_index_ >= static_cast<int>(saved_cnt)) {
        // Adjust remaining temp root indices (saved grew by 1, temp erased at temp_idx)
        const size_t cur_t = static_cast<size_t>(active_root_index_) - saved_cnt;
        if (cur_t < temp_idx) {
            active_root_index_ = static_cast<int>(settings_.indexed_dirs.size() + cur_t);
        } else {
            active_root_index_ = static_cast<int>(settings_.indexed_dirs.size() + cur_t - 1);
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
        (active_root_index_ == root_idx || active_root_index_ == -1)) {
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
        active_root_index_ = idx;
    }
    monitor_.set_roots(all_combined_roots());
    persist_settings();
    nav_stack_.clear();
    current_subdir_.clear();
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

void App::register_default_app() {
    bool ok = platform::register_file_associations();
    show_toast(ok ? tr("toast.registered_app") : tr("toast.register_app_failed"), 3.8);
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
    topbar_.set_scroll_options(settings_.strip_manga_rtl, settings_.reverse_scroll,
                               settings_.reverse_zoom, settings_.touch_momentum);
    show_toast(settings_.strip_manga_rtl ? tr("toast.manga_rtl_on")
                                         : tr("toast.manga_rtl_off"),
               2.2);
}

void App::toggle_reverse_scroll() {
    settings_.reverse_scroll = !settings_.reverse_scroll;
    gallery_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom,
                                settings_.touch_momentum);
    lightbox_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom);
    strip_reader_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom,
                                     settings_.touch_momentum);
    persist_settings();
    topbar_.set_scroll_options(settings_.strip_manga_rtl, settings_.reverse_scroll,
                               settings_.reverse_zoom, settings_.touch_momentum);
    show_toast(settings_.reverse_scroll ? tr("toast.reverse_scroll_on")
                                        : tr("toast.reverse_scroll_off"),
               2.2);
}

void App::toggle_reverse_zoom() {
    settings_.reverse_zoom = !settings_.reverse_zoom;
    gallery_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom,
                                settings_.touch_momentum);
    lightbox_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom);
    strip_reader_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom,
                                     settings_.touch_momentum);
    persist_settings();
    topbar_.set_scroll_options(settings_.strip_manga_rtl, settings_.reverse_scroll,
                               settings_.reverse_zoom, settings_.touch_momentum);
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
    gallery_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom,
                                settings_.touch_momentum);
    strip_reader_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom,
                                     settings_.touch_momentum);
    persist_settings();
    topbar_.set_scroll_options(settings_.strip_manga_rtl, settings_.reverse_scroll,
                               settings_.reverse_zoom, settings_.touch_momentum);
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

void App::minimize_window() {
    if (window_) SDL_MinimizeWindow(window_);
}

void App::gallery_tile_size_changed(int px) {
    settings_.thumb_size = px;
    topbar_.set_thumb_size(px);
    mark_settings_dirty();
}

void App::gallery_toggle_favorite(size_t index, const GalleryItem& item) {
    bool now_fav = favorites_.toggle(item.path);
    persist_favorites();
    if (index < gallery_.mutable_items().size()) {
        gallery_.mutable_items()[index].favorite = now_fav;
    }
    if (active_root_index_ == -3 && !now_fav) {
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
                for (auto& gi : gallery_all_items_) {
                    if (gi.path == item.path) gi.favorite = now_fav;
                }
                if ((active_root_index_ == -3 || filter_kind_ == GalleryFilterKind::Favorites) && !now_fav) {
                    invalidate_scan_cache();
                    if (active_root_index_ == -3) {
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
    gallery_scan_cache_.clear();
    scan_cache_order_.clear();
    scan_cache_bytes_ = 0;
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

    const bool is_favorites = (current_subdir_.empty() && active_root_index_ == -3);
    const FolderDisplayMode folder_mode =
        (is_favorites || subdir_is_archive) ? FolderDisplayMode::Card : settings_.folder_mode;
    const bool use_expanded = (folder_mode == FolderDisplayMode::Line);
    const bool use_flat = (folder_mode == FolderDisplayMode::Flat);
    const bool group_by_date =
        (!subdir_is_archive && folder_mode == FolderDisplayMode::Card &&
         settings_.sort_mode == SortMode::Date);
    const SortMode sort_mode = settings_.sort_mode;
    const bool sort_reversed = settings_.sort_reversed;
    const fs::path subdir = current_subdir_;
    const std::vector<ScanRoot> scan_roots = effective_scan_roots();
    const int sub_depth =
        std::clamp(std::max(1, active_root_scan_depth() - static_cast<int>(nav_stack_.size())),
                   1, Settings::kMaxScanDepth);

    // Cache recent scans so toggling Card <-> Line <-> Flat, Name <-> Date, or going Back is instant!
    std::string cache_key;
    if (!is_favorites) {
        cache_key = use_expanded ? "E|" : (use_flat ? "F|" : "C|");
        cache_key += (sort_mode == SortMode::Date ? "D|" : "N|");
        cache_key += (sort_reversed ? "R|" : "A|");
        if (!subdir.empty()) {
            cache_key += "S:" + path_generic_utf8(subdir) + "@" + std::to_string(sub_depth);
        } else {
            for (const auto& r : scan_roots) {
                cache_key += "R:" + path_generic_utf8(r.path) + "@" + std::to_string(r.max_depth) + "|";
            }
        }
        auto it = gallery_scan_cache_.find(cache_key);
        if (it != gallery_scan_cache_.end()) {
            std::vector<GalleryItem> cached = it->second;
            for (auto& gi : cached) {
                if (is_media_kind(gi.kind)) {
                    gi.favorite = favorites_.is_favorite(gi.path);
                }
            }
            gallery_.set_use_item_sections(use_expanded);
            gallery_.set_group_by_date(group_by_date);
            gallery_all_items_ = std::move(cached);
            rebuild_item_search_caches();
            apply_gallery_filter(reset_scroll, restore_scroll_y);
            sync_topbar();
            return;
        }
    }

    std::vector<fs::path> fav_files;
    if (is_favorites) {
        fav_files = favorites_.all_existing();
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

    bg_pool_.enqueue(100, 0, [job, subdir, subdir_is_archive, scan_roots, sub_depth,
                              fav_files = std::move(fav_files),
                              is_favorites, folder_mode, sort_mode, sort_reversed]() {
        if (job->cancel.load(std::memory_order_acquire)) {
            job->finished.store(true, std::memory_order_release);
            return;
        }
        std::vector<GalleryItem> items;
        if (subdir.empty()) {
            if (is_favorites) {
                items = LibraryIndex::scan_file_list(fav_files, sort_mode, sort_reversed);
            } else if (folder_mode == FolderDisplayMode::Line) {
                items = LibraryIndex::scan_roots_expanded(scan_roots, sort_mode, sort_reversed);
            } else if (folder_mode == FolderDisplayMode::Flat) {
                items = LibraryIndex::scan_roots_flat(scan_roots, sort_mode, sort_reversed);
            } else {
                items = LibraryIndex::scan_roots(scan_roots, sort_mode, sort_reversed);
            }
        } else if (subdir_is_archive) {
            items = LibraryIndex::scan_archive(subdir, sort_mode, sort_reversed);
        } else if (folder_mode == FolderDisplayMode::Line) {
            items = LibraryIndex::scan_directory_expanded(subdir, sort_mode, sort_reversed, sub_depth);
        } else if (folder_mode == FolderDisplayMode::Flat) {
            items = LibraryIndex::scan_directory_flat(subdir, sort_mode, sort_reversed, sub_depth);
        } else {
            items = LibraryIndex::scan_directory(subdir, sort_mode, sort_reversed, sub_depth);
        }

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
                                 gallery_all_items_.size());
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
    gallery_all_items_.erase(
        std::remove_if(gallery_all_items_.begin(), gallery_all_items_.end(),
                       [&](const GalleryItem& gi) { return gi.kind == ItemKind::Image && gi.path == target; }),
        gallery_all_items_.end());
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

void App::rebuild_item_search_caches() {
    // Parallel to gallery_all_items_: lowercase name+section key and lowercase month
    // label, so filtering per keystroke never re-lowercases or re-formats every item.
    all_item_search_keys_.clear();
    all_item_month_labels_.clear();
    all_item_search_keys_.reserve(gallery_all_items_.size());
    all_item_month_labels_.reserve(gallery_all_items_.size());
    for (const auto& it : gallery_all_items_) {
        std::string key = ascii_lower(it.name);
        key.push_back('\x1');
        key.append(ascii_lower(it.section_header));
        all_item_search_keys_.push_back(std::move(key));
        int64_t ts = it.date_taken > 0 ? it.date_taken : it.mtime;
        all_item_month_labels_.push_back(ts > 0 ? ascii_lower(format_month_year(ts)) : std::string());
    }
}

void App::apply_gallery_filter(bool reset_scroll, double restore_scroll_y) {
    if (filter_query_.empty() && filter_kind_ == GalleryFilterKind::All) {
        gallery_.set_items(gallery_all_items_, reset_scroll);
    } else {
        std::string needle = ascii_lower(filter_query_);
        if (all_item_search_keys_.size() != gallery_all_items_.size()) {
            rebuild_item_search_caches(); // defensive: keep the caches aligned
        }
        std::vector<GalleryItem> filtered;
        filtered.reserve(gallery_all_items_.size());
        for (size_t i = 0; i < gallery_all_items_.size(); ++i) {
            const auto& it = gallery_all_items_[i];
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
            if (all_item_search_keys_[i].find(needle) != std::string::npos) {
                filtered.push_back(it);
                continue;
            }
            int64_t ts = it.date_taken > 0 ? it.date_taken : it.mtime;
            if (ts > 0 && all_item_month_labels_[i].find(needle) != std::string::npos) {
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

void App::open_rename_dialog(const fs::path& target) {
    if (target.empty()) return;
    gallery_.close_context_menu();
    topbar_.close_dropdown();

    std::error_code ec;
    rename_is_dir_ = fs::is_directory(target, ec);
    rename_target_ = target;
    if (rename_is_dir_) {
        rename_stem_ = path_filename_utf8(target);
        rename_ext_.clear();
    } else {
        rename_stem_ = path_stem_utf8(target);
        rename_ext_ = path_to_utf8(target.extension());
        if (rename_stem_.empty()) {
            rename_stem_ = path_filename_utf8(target);
            rename_ext_.clear();
        }
    }
    rename_hover_btn_ = 0;
    rename_open_ = true;
    SDL_StartTextInput();
}

void App::close_rename_dialog() {
    rename_open_ = false;
    rename_hover_btn_ = 0;
    if (!filter_open_) {
        SDL_StopTextInput();
    }
}

void App::commit_rename_dialog() {
    if (!rename_open_) return;

    auto trim = [](std::string s) {
        size_t a = 0;
        while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) ++a;
        size_t b = s.size();
        while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
        return s.substr(a, b - a);
    };
    const std::string stem = trim(rename_stem_);
    auto is_invalid_name = [](const std::string& s) {
        if (s.empty() || s == "." || s == "..") return true;
        for (unsigned char c : s) {
            if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' ||
                c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
                return true;
            }
        }
        return false;
    };
    if (is_invalid_name(stem)) {
        show_toast(tr("toast.rename_invalid"), 2.8);
        return;
    }

    const std::string new_name = stem + rename_ext_;
    const std::string old_name = path_filename_utf8(rename_target_);
    if (new_name == old_name) {
        close_rename_dialog();
        return;
    }

    const fs::path new_path = rename_target_.parent_path() / utf8_to_path(new_name);
    std::error_code ec;
    if (fs::exists(new_path, ec)) {
        std::error_code eq_ec;
        if (!fs::equivalent(rename_target_, new_path, eq_ec) || eq_ec) {
            show_toast(tr("toast.rename_exists"), 2.8);
            return;
        }
    }

    ec.clear();
    fs::rename(rename_target_, new_path, ec);
    if (ec) {
        show_toast(tr("toast.rename_failed"), 3.0);
        return;
    }

    if (favorites_.is_favorite(rename_target_)) {
        favorites_.remove(rename_target_);
        if (!favorites_.is_favorite(new_path)) favorites_.toggle(new_path);
        persist_favorites();
    }
    if (thumbs_) thumbs_->invalidate(MediaKey{rename_target_, {}});
    invalidate_scan_cache();
    monitor_.trigger_now();

    const double old_y = gallery_.scroll_y();
    close_rename_dialog();
    if (view_state_ == ViewState::Gallery) {
        reload_gallery(false, old_y);
    }
    show_toast(tr_fmt("toast.renamed", new_name), 2.8);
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
        for (auto& it : gallery_all_items_) {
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

void App::toggle_fullscreen() {
    is_fullscreen_ = !is_fullscreen_;
    SDL_SetWindowFullscreen(window_, is_fullscreen_ ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    topbar_.set_fullscreen(is_fullscreen_);
    slideshow_idle_sec_ = 0.0;
    fs_topbar_visible_ = false;
    fs_topbar_hide_timer_ = 0.0;
    topbar_.clear_hover();
    if (!is_fullscreen_) {
        set_cursor_visible(true);
        slideshow_chrome_hidden_ = false;
        is_maximized_ = (SDL_GetWindowFlags(window_) & SDL_WINDOW_MAXIMIZED) != 0;
        topbar_.set_maximized(is_maximized_);
    }
}

void App::toggle_maximize() {
    if (!window_) return;
    if (is_fullscreen_) {
        toggle_fullscreen();
    }
#ifdef _WIN32
    // On Windows (and Wine), size borderless windows directly to the monitor's usable work area
    // so maximizing respects the taskbar and never hits Wine WS_POPUP/ShowWindow deadlocks.
    if (is_maximized_) {
        is_maximized_ = false;
        SDL_SetWindowSize(window_, normal_win_w_, normal_win_h_);
        SDL_SetWindowPosition(window_, normal_win_x_, normal_win_y_);
    } else {
        int wx = 0, wy = 0, ww = 0, wh = 0;
        SDL_GetWindowPosition(window_, &wx, &wy);
        SDL_GetWindowSize(window_, &ww, &wh);
        if (ww >= 640 && wh >= 440) {
            normal_win_x_ = wx;
            normal_win_y_ = wy;
            normal_win_w_ = ww;
            normal_win_h_ = wh;
        }
        int disp = std::max(0, SDL_GetWindowDisplayIndex(window_));
        SDL_Rect usable{};
        if (SDL_GetDisplayUsableBounds(disp, &usable) == 0 && usable.w > 0 && usable.h > 0) {
            is_maximized_ = true;
            SDL_SetWindowPosition(window_, usable.x, usable.y);
            SDL_SetWindowSize(window_, usable.w, usable.h);
        } else {
            is_maximized_ = true;
            SDL_MaximizeWindow(window_);
        }
    }
#else
    if (is_maximized_) {
        SDL_RestoreWindow(window_);
        is_maximized_ = false;
    } else {
        int wx = 0, wy = 0, ww = 0, wh = 0;
        SDL_GetWindowPosition(window_, &wx, &wy);
        SDL_GetWindowSize(window_, &ww, &wh);
        if (ww >= 640 && wh >= 440) {
            normal_win_x_ = wx;
            normal_win_y_ = wy;
            normal_win_w_ = ww;
            normal_win_h_ = wh;
        }
        SDL_MaximizeWindow(window_);
        is_maximized_ = true;
    }
#endif
    topbar_.set_maximized(is_maximized_);
    settings_.window_maximized = is_maximized_;
    mark_settings_dirty();
}

SDL_HitTestResult SDLCALL App::window_hit_test(SDL_Window* win,
                                               const SDL_Point* area,
                                               void* data) {
    auto* self = static_cast<App*>(data);
    if (!self || !win || !area) return SDL_HITTEST_NORMAL;
    if (self->is_fullscreen_ || self->topbar_.dropdown_open()) {
        return SDL_HITTEST_NORMAL;
    }

    int w = 0, h = 0;
    SDL_GetWindowSize(win, &w, &h);
    const int x = area->x;
    const int y = area->y;

    if (!self->is_maximized_) {
        constexpr int kEdge = 6;
        constexpr int kTopEdge = 4;
        constexpr int kCorner = 10;

        const bool left = (x < kEdge);
        const bool right = (x >= w - kEdge);
        const bool top = (y < kTopEdge);
        const bool bottom = (y >= h - kEdge);

        const bool c_left = (x < kCorner);
        const bool c_right = (x >= w - kCorner);
        const bool c_top = (y < kCorner);
        const bool c_bottom = (y >= h - kCorner);

        if ((top && c_left) || (left && c_top)) return SDL_HITTEST_RESIZE_TOPLEFT;
        if ((top && c_right) || (right && c_top)) return SDL_HITTEST_RESIZE_TOPRIGHT;
        if ((bottom && c_left) || (left && c_bottom)) return SDL_HITTEST_RESIZE_BOTTOMLEFT;
        if ((bottom && c_right) || (right && c_bottom)) return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
        if (top) return SDL_HITTEST_RESIZE_TOP;
        if (bottom) return SDL_HITTEST_RESIZE_BOTTOM;
        if (left) return SDL_HITTEST_RESIZE_LEFT;
        if (right) return SDL_HITTEST_RESIZE_RIGHT;
    }

    // Empty TopBar middle space drags the window (on Windows & Wayland via native OS hit-test;
    // on X11 we handle drag + double-click maximize in-app so double-click is never swallowed)
    if (!self->use_manual_drag_ && !self->is_fullscreen_ && self->is_topbar_shown() &&
        self->topbar_.is_draggable_point(x, y)) {
        return SDL_HITTEST_DRAGGABLE;
    }

    return SDL_HITTEST_NORMAL;
}

void App::mark_settings_dirty() {
    settings_dirty_ = true;
    settings_save_delay_ = 0.4;
}

void App::persist_settings() const {
    settings_.save(Settings::default_file_path());
}

void App::persist_favorites() const {
    favorites_.save(Favorites::default_file_path());
}

void App::flush_settings_if_due(double dt, bool force) {
    if (!settings_dirty_) return;
    settings_save_delay_ -= dt;
    if (force || settings_save_delay_ <= 0.0) {
        persist_settings();
        settings_dirty_ = false;
        settings_save_delay_ = 0.0;
    }
}

void App::show_toast(std::string message, double duration_sec) {
    toast_text_ = std::move(message);
    toast_timer_ = duration_sec;
}

void App::update_cursor(bool hand) {
    if (hand == using_hand_cursor_) return;
    using_hand_cursor_ = hand;
    SDL_SetCursor(hand ? cursor_hand_ : cursor_arrow_);
}

void App::set_cursor_visible(bool visible) {
    if (visible == cursor_visible_) return;
    cursor_visible_ = visible;
    SDL_ShowCursor(visible ? SDL_ENABLE : SDL_DISABLE);
}

int App::run() {
    running_ = true;
    using clock = std::chrono::steady_clock;
    auto prev_time = clock::now();
    bool needs_redraw = true;
    bool was_animating = false;

    timing_.target_dt = display_target_dt();
    timing_.vsync_dt = timing_.target_dt;
    double prev_raw_dt = timing_.target_dt;
    timing_.pacer = FramePacer(timing_.target_dt);
    int fast_present_streak = 0;
    bool vsync_broken = !has_vsync_;
    bool pace_active = false;
    clock::time_point pace_deadline = prev_time;
    bool throttle_pace_active = false;
    clock::time_point throttle_deadline = prev_time;
    clock::time_point last_present_end = prev_time;
    double steady_dt_sum = 0.0;
    double steady_dt_ref = 0.0;
    int steady_dt_count = 0;

    if (frame_stats_) {
        SDL_RendererInfo ri{};
        SDL_GetRendererInfo(renderer_, &ri);
        std::fprintf(stderr,
                     "[frame-stats] renderer=%s has_vsync=%d target_ms=%.3f\n",
                     ri.name ? ri.name : "?", has_vsync_ ? 1 : 0, timing_.target_dt * 1000.0);
        std::fflush(stderr);
    }

    while (running_) {
        const bool scan_active =
            (view_state_ == ViewState::Import && active_scan_ &&
             active_scan_->running.load(std::memory_order_acquire));
        const bool gallery_scan_active = (view_state_ == ViewState::Gallery && active_gallery_scan_ != nullptr);
        const bool gallery_whale_visible =
            gallery_scan_active && (app_time_sec_ - active_gallery_scan_->start_time_sec >= 0.14);
        const bool copy_active = import_active();

        const bool toast_fading = (toast_timer_ > 0.0 && toast_timer_ <= 0.75);
        bool animating = scan_active || gallery_whale_visible || copy_active || toast_fading;
        if (view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) {
            animating = animating || gallery_.is_animating();
        } else if (view_state_ == ViewState::Lightbox) {
            animating = animating || lightbox_.is_animating();
        } else if (view_state_ == ViewState::StripReader) {
            animating = animating || strip_reader_.is_animating();
        }

        const bool thumbs_ready = (thumbs_ && thumbs_->pending_upload_count() > 0);
        const bool thumbs_busy = (thumbs_ && thumbs_->has_active_work());
        const bool gallery_settling =
            ((view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) &&
             gallery_.is_scroll_settling());
        bool waiting_io = thumbs_busy ||
                          gallery_scan_active ||
                          (active_prethumb_ != nullptr) ||
                          (active_update_check_ != nullptr) ||
                          (toast_timer_ > 0.0) ||
                          gallery_settling ||
                          (is_fullscreen_ && fs_topbar_visible_ && !is_topbar_pinned_in_fullscreen()) ||
                          (view_state_ == ViewState::Lightbox &&
                           (lightbox_.is_loading() || lightbox_.slideshow_waiting())) ||
                          (view_state_ == ViewState::StripReader && strip_reader_.has_pending_pages());

        // Event-driven sleep when idle: drops CPU usage to ~0% instead of spinning every frame!
        // Never sleep when decoded thumbnails are already sitting in RAM ready to upload.
        SDL_Event first_event{};
        bool have_first_event = false;
        if (!needs_redraw && !animating && !thumbs_ready) {
            throttle_pace_active = false;
            int wait_ms = (thumbs_busy || gallery_settling) ? 10 : (waiting_io ? 50 : 250);
            if (SDL_WaitEventTimeout(&first_event, wait_ms) == 1) {
                have_first_event = true;
                needs_redraw = true;
            }
        } else if (was_animating && animating && timing_.pacer.is_throttled() && !vsync_broken) {
            // Adaptive 10-FPS step pacing: advance a continuous fractional deadline
            // (e.g. 20 ms for 50 fps, 25 ms for 40 fps, 33.3 ms for 30 fps) and sleep
            // BEFORE polling input & rendering so input stays snappy while yielding GPU/CPU.
            auto paced_dur = std::chrono::duration_cast<clock::duration>(
                std::chrono::duration<double>(timing_.pacer.paced_dt()));
            auto now = clock::now();
            if (!throttle_pace_active || throttle_deadline < now - paced_dur) {
                throttle_deadline = last_present_end + paced_dur;
                throttle_pace_active = true;
            } else {
                throttle_deadline += paced_dur;
            }
            auto wake_at = throttle_deadline - std::chrono::microseconds(3500);
            if (wake_at > now) {
                constexpr auto kSpinMargin = std::chrono::microseconds(1500);
                if (wake_at - now > kSpinMargin) {
                    std::this_thread::sleep_until(wake_at - kSpinMargin);
                }
                while (clock::now() < wake_at) {
                    std::this_thread::yield();
                }
            }
        } else {
            throttle_pace_active = false;
        }

        auto frame_start = clock::now();
        double raw_dt = std::chrono::duration<double>(frame_start - prev_time).count();
        prev_time = frame_start;

        // Self-calibrate timing_.vsync_dt gently to true display VSync period (only in 1x gear so
        // intentional 2x/3x pacing is never mistaken for a 30 Hz monitor!).
        if (was_animating && has_vsync_ && !vsync_broken && !timing_.pacer.is_throttled() &&
            raw_dt >= 0.0025 && raw_dt <= 0.04) {
            if (std::abs(raw_dt - timing_.vsync_dt) <= timing_.vsync_dt * 0.25) {
                timing_.vsync_dt = 0.98 * timing_.vsync_dt + 0.02 * raw_dt;
                steady_dt_count = 0;
            } else {
                if (steady_dt_count == 0 ||
                    std::abs(raw_dt - steady_dt_ref) > steady_dt_ref * 0.15) {
                    steady_dt_ref = raw_dt;
                    steady_dt_sum = raw_dt;
                    steady_dt_count = 1;
                } else {
                    steady_dt_sum += raw_dt;
                    ++steady_dt_count;
                    if (steady_dt_count >= 8) {
                        timing_.vsync_dt = steady_dt_sum / static_cast<double>(steady_dt_count);
                        timing_.target_dt = timing_.vsync_dt;
                        steady_dt_count = 0;
                    }
                }
            }
        }

        // Swap-queue-immune VSync dt with adaptive gear pacing
        const double step_dt = vsync_broken ? timing_.target_dt : timing_.vsync_dt;
        timing_.pacer.set_base_dt(step_dt);
        bool missed_beat = false;
        const double dt = timing_.pacer.compute_dt(raw_dt, prev_raw_dt, was_animating, vsync_broken, missed_beat);
        if (missed_beat && frame_stats_) {
            frame_stats_hud_.note_drop();
        }
        prev_raw_dt = raw_dt;
        app_time_sec_ += std::clamp(raw_dt, 0.0, 0.5);

        int win_w = 0, win_h = 0;
        SDL_GetWindowSize(window_, &win_w, &win_h);
        int out_w = 0, out_h = 0;
        SDL_GetRendererOutputSize(renderer_, &out_w, &out_h);
        if (win_w > 0 && win_h > 0 && out_w > 0 && out_h > 0) {
            SDL_RenderSetScale(renderer_,
                               static_cast<float>(out_w) / static_cast<float>(win_w),
                               static_cast<float>(out_h) / static_cast<float>(win_h));
        }
        topbar_.layout(win_w, fonts_);
        const int top_bar_h = is_fullscreen_ ? 0 : topbar_.total_height();
        Rect content_vp{0, top_bar_h, win_w, std::max(1, win_h - top_bar_h)};

        if (have_first_event) {
            process_event(first_event, content_vp, needs_redraw);
        }
        SDL_Event e;
        while (running_ && SDL_PollEvent(&e)) {
            process_event(e, content_vp, needs_redraw);
        }
        if (!running_) break;

        collect_async_results(raw_dt, needs_redraw);

        auto upd_start = clock::now();
        // Pause background gallery thumbnail GPU uploads during StripReader momentum, and keep
        // gallery upload budget ultra-tight during gallery coasting so VSync never stalls a frame.
        const bool strip_coasting =
            (view_state_ == ViewState::StripReader && strip_reader_.is_animating());
        const bool gallery_coasting =
            ((view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) &&
             gallery_.is_animating());
        // Shed GPU thumbnail upload work when downshifted under heavy system load
        const bool shed_uploads = (timing_.pacer.throttle_level() >= 3 && gallery_coasting);
        if (thumbs_ && !strip_coasting && !shed_uploads) {
            double budget_ms = gallery_coasting ? 2.5 : (animating ? 3.5 : 10.0);
            if (timing_.pacer.is_throttled()) {
                budget_ms = gallery_coasting ? 0.6 : (animating ? 1.4 : 4.0);
            }
            if (thumbs_->pump_uploads(renderer_, budget_ms) > 0) {
                needs_redraw = true;
            }
        }

        if (view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) {
            if (gallery_.update(dt, content_vp)) needs_redraw = true;
        } else if (view_state_ == ViewState::Lightbox) {
            if (lightbox_.update(dt, renderer_)) needs_redraw = true;
        } else if (view_state_ == ViewState::StripReader) {
            if (strip_reader_.update(dt, content_vp, renderer_)) {
                std::string sub = strip_reader_.page_subtitle();
                if (sub != last_strip_subtitle_) {
                    last_strip_subtitle_ = sub;
                    topbar_.set_title(strip_reader_.title(), sub);
                }
                needs_redraw = true;
            }
        }
        auto upd_end = clock::now();

        // Fullscreen slideshow auto-hide: fade out TopBar & cursor after 2.5s idle
        const bool in_fs_slideshow =
            (view_state_ == ViewState::Lightbox && lightbox_.slideshow_active() && is_fullscreen_);
        if (in_fs_slideshow && !topbar_.dropdown_open()) {
            slideshow_idle_sec_ += std::clamp(raw_dt, 0.0, 0.5);
            if (!slideshow_chrome_hidden_ && slideshow_idle_sec_ >= 2.5) {
                slideshow_chrome_hidden_ = true;
                set_cursor_visible(false);
                needs_redraw = true;
            }
        } else {
            slideshow_idle_sec_ = 0.0;
            if (slideshow_chrome_hidden_) {
                slideshow_chrome_hidden_ = false;
                set_cursor_visible(true);
                needs_redraw = true;
            }
        }
        lightbox_.set_chrome_hidden(slideshow_chrome_hidden_);

        // Fullscreen TopBar auto-hide: stays hidden until cursor approaches top edge; hides cleanly
        // 0.30s after cursor moves away (unless pinned by a dropdown, search bar, edit studio, or drag).
        if (is_fullscreen_ && fs_topbar_visible_) {
            if (is_topbar_pinned_in_fullscreen()) {
                fs_topbar_hide_timer_ = 0.0;
            } else {
                int mx = 0, my = 0;
                uint32_t mbtn = SDL_GetMouseState(&mx, &my);
                if (my <= topbar_.total_height() + 18 || (mbtn & SDL_BUTTON_LMASK) != 0) {
                    fs_topbar_hide_timer_ = 0.0;
                } else {
                    fs_topbar_hide_timer_ += std::clamp(raw_dt, 0.0, 0.5);
                    if (fs_topbar_hide_timer_ >= 0.30) {
                        fs_topbar_visible_ = false;
                        fs_topbar_hide_timer_ = 0.0;
                        topbar_.clear_hover();
                        needs_redraw = true;
                    }
                }
            }
        }

        // Flush debounced slider/zoom settings writes after brief idle
        flush_settings_if_due(std::clamp(raw_dt, 0.0, 0.5), false);

        if (toast_timer_ > 0.0) {
            const double prev_toast = toast_timer_;
            toast_timer_ = std::max(0.0, toast_timer_ - std::clamp(raw_dt, 0.0, 0.5));
            // Only force redraws while fading out (<= 0.75s) or on final disappearance
            if (toast_timer_ <= 0.75 || prev_toast <= 0.75) {
                needs_redraw = true;
            }
        }

        // Skip rendering completely when idle — keeps idle CPU at ~0%!
        if (!needs_redraw) {
            timing_.pacer.on_idle(std::clamp(raw_dt, 0.0, 0.5));
            was_animating = false;
            pace_active = false;
            throttle_pace_active = false;
            fast_present_streak = 0;
            steady_dt_count = 0;
            continue;
        }

        const bool show_top = is_topbar_shown();
        const int render_top_h = is_fullscreen_ ? 0 : topbar_.total_height();
        content_vp = Rect{0, render_top_h, win_w, std::max(1, win_h - render_top_h)};

        bool hand = false;
        if (frame_stats_hud_.hover()) {
            hand = true;
        } else if (rename_open_) {
            hand = (rename_hover_btn_ > 0);
        } else {
            hand = show_top && topbar_.wants_hand_cursor();
            if (!hand) {
                if (view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) {
                    hand = gallery_.wants_hand_cursor();
                } else if (view_state_ == ViewState::Lightbox) {
                    hand = lightbox_.wants_hand_cursor();
                } else if (view_state_ == ViewState::StripReader) {
                    hand = strip_reader_.wants_hand_cursor();
                }
            }
        }
        update_cursor(hand);

        auto rnd_start = clock::now();
        const ThemePalette& theme = theme_palette(settings_.theme);
        ui_draw::set_color(renderer_, theme.bg);
        SDL_RenderClear(renderer_);

        if (view_state_ == ViewState::Gallery && active_gallery_scan_ &&
            (app_time_sec_ - active_gallery_scan_->start_time_sec >= 0.14)) {
            int cx = content_vp.x + content_vp.w / 2;
            int cy = content_vp.y + content_vp.h / 2 - 20;
            vector_icons::draw_swimming_whale(renderer_, cx, cy, app_time_sec_,
                                              theme.accent, theme.text_muted);
        } else if (view_state_ == ViewState::Import && active_scan_ &&
            active_scan_->running.load(std::memory_order_acquire) &&
            gallery_.items().size() < 3) {
            int cx = content_vp.x + content_vp.w / 2;
            int cy = content_vp.y + content_vp.h / 2 - 20;
            vector_icons::draw_swimming_whale(renderer_, cx, cy, app_time_sec_,
                                              theme.accent, theme.text_muted);

            std::string cur_dir;
            {
                std::lock_guard<std::mutex> lock(active_scan_->mutex);
                cur_dir = active_scan_->current_folder;
            }
            std::string line1 = tr_fmt("import.scanning_title", import_source_name_);
            std::string line2 = tr_fmt("import.scanning_found",
                                       std::to_string(active_scan_->found_count.load()));
            if (!cur_dir.empty()) line2 += "  -  " + cur_dir;

            int w1 = 0, h1 = 0, w2 = 0, h2 = 0;
            fonts_.measure(line1, 17, w1, h1);
            fonts_.measure(line2, 13, w2, h2);
            fonts_.draw_text(renderer_, line1, cx - w1 / 2, cy + 62, 17, theme.text);
            fonts_.draw_text(renderer_, line2, cx - w2 / 2, cy + 88, 13, theme.text_muted);
        } else if (view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) {
            gallery_.render(renderer_, content_vp, theme, fonts_, *thumbs_);
        } else if (view_state_ == ViewState::Lightbox) {
            lightbox_.render(renderer_, content_vp, theme, fonts_, *thumbs_);
        } else if (view_state_ == ViewState::StripReader) {
            strip_reader_.render(renderer_, content_vp, theme, fonts_);
        }

        if (show_top) {
            topbar_.layout(win_w, fonts_);
            if (is_fullscreen_) {
                const int bar_h = topbar_.total_height();
                ui_draw::fill_rect(renderer_, Rect{0, bar_h, win_w, 2}, Color{0, 0, 0, 80});
                ui_draw::fill_rect(renderer_, Rect{0, bar_h + 2, win_w, 2}, Color{0, 0, 0, 42});
                ui_draw::fill_rect(renderer_, Rect{0, bar_h + 4, win_w, 2}, Color{0, 0, 0, 18});
            }
            topbar_.render(renderer_, theme, fonts_);
        }

        if (rename_open_) {
            ui_draw::fill_rect(renderer_, Rect{0, 0, win_w, win_h}, Color{5, 11, 18, 155});

            const int mw = std::min(460, std::max(280, win_w - 36));
            const int mh = 166;
            rename_modal_rect_ = Rect{(win_w - mw) / 2, (win_h - mh) / 2, mw, mh};
            ui_draw::fill_rounded_rect(renderer_,
                                       Rect{rename_modal_rect_.x + 2, rename_modal_rect_.y + 6,
                                            rename_modal_rect_.w, rename_modal_rect_.h},
                                       12, Color{0, 0, 0, 95});
            ui_draw::fill_rounded_rect(renderer_, rename_modal_rect_, 12, theme.topbar_bg);
            ui_draw::draw_rounded_rect(renderer_, rename_modal_rect_, 12, theme.accent);

            const std::string title = tr("dialog.rename_title", "Rename");
            fonts_.draw_text(renderer_, title, rename_modal_rect_.x + 20,
                             rename_modal_rect_.y + 18, 16, theme.text);

            Rect box{rename_modal_rect_.x + 20, rename_modal_rect_.y + 52, mw - 40, 38};
            ui_draw::fill_rounded_rect(renderer_, box, 8, theme.bg);
            ui_draw::draw_rounded_rect(renderer_, box, 8, theme.accent);

            int ext_w = 0, ext_h = 0;
            if (!rename_ext_.empty()) {
                fonts_.measure(rename_ext_, 14, ext_w, ext_h);
            }
            const int text_avail = std::max(40, box.w - 24 - (ext_w > 0 ? ext_w + 8 : 0));
            std::string shown_stem = rename_stem_;
            int sw = 0, sh = 0;
            fonts_.measure(shown_stem, 14, sw, sh);
            while (sw > text_avail && shown_stem.size() > 1) {
                size_t cut = 1;
                while (cut < shown_stem.size() &&
                       (static_cast<unsigned char>(shown_stem[cut]) & 0xC0) == 0x80) {
                    ++cut;
                }
                shown_stem.erase(0, cut);
                fonts_.measure(shown_stem, 14, sw, sh);
            }
            const int ty = box.y + (box.h - 16) / 2;
            fonts_.draw_text(renderer_, shown_stem, box.x + 12, ty, 14, theme.text);
            ui_draw::fill_rect(renderer_, Rect{box.x + 12 + sw + 1, box.y + 8, 2, box.h - 16},
                               theme.accent);
            if (!rename_ext_.empty()) {
                fonts_.draw_text(renderer_, rename_ext_, box.x + box.w - ext_w - 10, ty, 14,
                                 theme.text_muted);
            }

            const std::string ok_lbl = tr("dialog.rename_ok", "Rename");
            const std::string cancel_lbl = tr("dialog.cancel", "Cancel");
            int ow = 0, oh = 0, cw = 0, ch = 0;
            fonts_.measure(ok_lbl, 14, ow, oh);
            fonts_.measure(cancel_lbl, 14, cw, ch);
            const int btn_h = 34;
            const int ok_w = std::max(88, ow + 28);
            const int cancel_w = std::max(84, cw + 28);
            const int btn_y = rename_modal_rect_.y + mh - btn_h - 18;
            rename_ok_rect_ = Rect{rename_modal_rect_.x + mw - 20 - ok_w, btn_y, ok_w, btn_h};
            rename_cancel_rect_ = Rect{rename_ok_rect_.x - 10 - cancel_w, btn_y, cancel_w, btn_h};

            ui_draw::fill_rounded_rect(renderer_, rename_cancel_rect_, 8,
                                       rename_hover_btn_ == 1 ? theme.button_hover : theme.button_bg);
            ui_draw::draw_rounded_rect(renderer_, rename_cancel_rect_, 8, theme.topbar_border);
            fonts_.draw_text(renderer_, cancel_lbl,
                             rename_cancel_rect_.x + (rename_cancel_rect_.w - cw) / 2,
                             rename_cancel_rect_.y + (rename_cancel_rect_.h - ch) / 2,
                             14, theme.text);

            ui_draw::fill_rounded_rect(renderer_, rename_ok_rect_, 8,
                                       rename_hover_btn_ == 2 ? theme.accent_hover : theme.accent);
            fonts_.draw_text(renderer_, ok_lbl,
                             rename_ok_rect_.x + (rename_ok_rect_.w - ow) / 2,
                             rename_ok_rect_.y + (rename_ok_rect_.h - oh) / 2,
                             14, theme.text_on_accent);
        }

        if (toast_timer_ > 0.0 && !toast_text_.empty()) {
            int tw = 0, th = 0;
            fonts_.measure(toast_text_, 14, tw, th);
            int pw = tw + 28;
            int ph = th + 14;
            Rect pill{(win_w - pw) / 2, win_h - ph - 22, pw, ph};
            uint8_t alpha = static_cast<uint8_t>(std::clamp(toast_timer_ * 1.5, 0.0, 1.0) * 230.0);
            ui_draw::fill_rounded_rect(renderer_, pill, 9, theme.badge_bg.with_alpha(alpha));
            ui_draw::draw_rounded_rect(renderer_, pill, 9, theme.accent.with_alpha(alpha));
            fonts_.draw_text(renderer_, toast_text_, pill.x + 14, pill.y + 7, 14,
                             theme.badge_text.with_alpha(alpha));
        }

        frame_stats_hud_.render(renderer_, theme, fonts_, win_w, win_h);

        if (!is_maximized_ && !is_fullscreen_) {
            ui_draw::set_color(renderer_, theme.topbar_border);
            SDL_Rect border{0, 0, win_w, win_h};
            SDL_RenderDrawRect(renderer_, &border);
        }

        auto present_start = clock::now();
        SDL_RenderPresent(renderer_);
        auto present_end = clock::now();
        last_present_end = present_end;
        needs_redraw = false;

        // Track whether we're actively animating going into the NEXT frame (using post-update state
        // ONLY — never stale top-of-frame `animating`, so idle waits after a flick never look like drops!)
        const bool view_still_anim =
            ((view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) &&
             gallery_.is_animating()) ||
            (view_state_ == ViewState::Lightbox && lightbox_.is_animating()) ||
            (view_state_ == ViewState::StripReader && strip_reader_.is_animating());
        const bool toast_still_fading = (toast_timer_ > 0.0 && toast_timer_ <= 0.75);
        bool still_animating = scan_active || gallery_whale_visible || copy_active ||
                               toast_still_fading || view_still_anim;

        const double cpu_sec = std::chrono::duration<double>(present_start - frame_start).count();
        const double upd_sec = std::chrono::duration<double>(upd_end - upd_start).count();
        const double rnd_sec = std::chrono::duration<double>(present_start - rnd_start).count();
        const double present_sec = std::chrono::duration<double>(present_end - present_start).count();
        const double frame_sec = std::chrono::duration<double>(present_end - frame_start).count();

        if (was_animating) {
            timing_.pacer.observe_frame(raw_dt, cpu_sec, frame_sec, missed_beat, vsync_broken);
        }

        if (frame_stats_) {
            if (was_animating) {
                frame_stats_hud_.observe(raw_dt, cpu_sec, upd_sec, rnd_sec, present_sec,
                                         step_dt, vsync_broken,
                                         timing_.pacer.target_fps(),
                                         timing_.pacer.native_fps());
            } else {
                frame_stats_hud_.refresh_caps(timing_.pacer.target_fps(),
                                              timing_.pacer.native_fps());
            }
        }

        was_animating = still_animating;

        if (still_animating) {
            // Only fall back to software pacing if VSync is genuinely absent/non-blocking
            // (8 consecutive frames completing in < 2.5ms, impossible on <= 360Hz hardware VSync).
            // Never sleep after a working VSync present, which causes missed VSync beats!
            if (has_vsync_) {
                if (frame_sec < 0.0025) {
                    ++fast_present_streak;
                    if (fast_present_streak >= 8) {
                        vsync_broken = true;
                    }
                } else {
                    fast_present_streak = 0;
                    if (vsync_broken && present_sec >= timing_.target_dt * 0.55) {
                        vsync_broken = false;
                        pace_active = false;
                    }
                }
            }

            if (vsync_broken) {
                auto target_dur = std::chrono::duration_cast<clock::duration>(
                    std::chrono::duration<double>(timing_.pacer.paced_dt()));
                if (!pace_active || pace_deadline < present_end - target_dur) {
                    pace_deadline = frame_start + target_dur;
                    pace_active = true;
                } else {
                    pace_deadline += target_dur;
                }
                auto now = clock::now();
                if (pace_deadline > now) {
                    constexpr auto kSpinMargin = std::chrono::microseconds(1500);
                    if (pace_deadline - now > kSpinMargin) {
                        std::this_thread::sleep_until(pace_deadline - kSpinMargin);
                    }
                    while (clock::now() < pace_deadline) {
                        std::this_thread::yield();
                    }
                }
            } else {
                pace_active = false;
            }
        } else {
            fast_present_streak = 0;
            pace_active = false;
            steady_dt_count = 0;
        }
    }

    settings_.window_maximized = is_maximized_;
    save_current_reading_progress();
    set_cursor_visible(true);
    flush_settings_if_due(0.0, true);
    persist_settings();
    return 0;
}

double App::display_target_dt() const {
        SDL_DisplayMode dm{};
        int disp = window_ ? std::max(0, SDL_GetWindowDisplayIndex(window_)) : 0;
        if (SDL_GetCurrentDisplayMode(disp, &dm) == 0 &&
            dm.refresh_rate >= 30 && dm.refresh_rate <= 360) {
            return 1.0 / static_cast<double>(dm.refresh_rate);
        }
        return 1.0 / 60.0;
}

void App::process_event(const SDL_Event& e, Rect& content_vp, bool& needs_redraw) {
            needs_redraw = true;
            if (handle_system_events(e, content_vp, needs_redraw)) return;
            if (handle_rename_dialog_event(e, content_vp, needs_redraw)) return;

            // Collapsible on-screen --frame-stats HUD box (click to minimize / expand)
            if (frame_stats_hud_.handle_event(e)) return;

            if (handle_global_click_event(e, content_vp, needs_redraw)) return;
            if (handle_keyboard_event(e, content_vp, needs_redraw)) return;

            // Firefox-style middle-click autoscroll: clicking anywhere or pressing Esc exits cleanly,
            // and moving the cursor anywhere (including over TopBar) steers autoscroll smoothly.
            const bool gallery_auto =
                ((view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) &&
                 gallery_.is_autoscrolling());
            const bool strip_auto =
                (view_state_ == ViewState::StripReader && strip_reader_.is_autoscrolling());
            if (gallery_auto || strip_auto) {
                if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_FINGERDOWN ||
                    (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE)) {
                    gallery_.cancel_autoscroll();
                    strip_reader_.cancel_autoscroll();
                    return;
                }
                if (e.type == SDL_MOUSEMOTION) {
                    if (gallery_auto) gallery_.handle_event(e, content_vp);
                    if (strip_auto) strip_reader_.handle_event(e, content_vp);
                    return;
                }
            }

            if (handle_pointer_drag_event(e, content_vp, needs_redraw)) return;

            if (is_topbar_shown() && topbar_.handle_event(e)) {
                if (e.type == SDL_MOUSEBUTTONDOWN) {
                    if (view_state_ == ViewState::Lightbox) lightbox_.close_context_menu();
                    if (view_state_ == ViewState::Gallery) gallery_.close_context_menu();
                }
                return;
            }

            if (view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) {
                gallery_.handle_event(e, content_vp);
            } else if (view_state_ == ViewState::Lightbox) {
                lightbox_.handle_event(e, content_vp);
            } else if (view_state_ == ViewState::StripReader) {
                strip_reader_.handle_event(e, content_vp);
            }
}

bool App::handle_system_events(const SDL_Event& e, Rect& content_vp, bool& needs_redraw) {
            if (e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_KEYDOWN) {
                slideshow_idle_sec_ = 0.0;
                if (slideshow_chrome_hidden_) {
                    slideshow_chrome_hidden_ = false;
                    set_cursor_visible(true);
                }
            }
            if (is_fullscreen_ && e.type == SDL_MOUSEMOTION) {
                if (e.motion.y <= 14) {
                    fs_topbar_visible_ = true;
                    fs_topbar_hide_timer_ = 0.0;
                } else if (fs_topbar_visible_ && e.motion.y <= topbar_.total_height() + 18) {
                    fs_topbar_hide_timer_ = 0.0;
                }
            }
            if (e.type == SDL_DROPFILE) {
                if (e.drop.file) {
                    fs::path dropped = utf8_to_path(e.drop.file);
                    SDL_free(e.drop.file);
                    open_dropped_path(dropped);
                }
                return true;
            }
            if (e.type == SDL_QUIT) {
                running_ = false;
                return true;
            }
            if (e.type == SDL_WINDOWEVENT) {
                if (e.window.event == SDL_WINDOWEVENT_MAXIMIZED) {
                    is_maximized_ = true;
                    settings_.window_maximized = true;
                    mark_settings_dirty();
                    topbar_.set_maximized(true);
                    return true;
                }
                if (e.window.event == SDL_WINDOWEVENT_RESTORED) {
                    is_maximized_ = false;
                    settings_.window_maximized = false;
                    mark_settings_dirty();
                    topbar_.set_maximized(false);
                    return true;
                }
                if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST ||
                    e.window.event == SDL_WINDOWEVENT_LEAVE) {
                    topbar_.clear_hover();
                    if (is_fullscreen_ && !is_topbar_pinned_in_fullscreen()) {
                        fs_topbar_visible_ = false;
                        fs_topbar_hide_timer_ = 0.0;
                    }
                    if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                        gallery_.cancel_autoscroll();
                        strip_reader_.cancel_autoscroll();
                        if (win_dragging_) SDL_CaptureMouse(SDL_FALSE);
                        win_drag_pending_ = false;
                        win_dragging_ = false;
                    }
                    return true;
                }
                if (e.window.event == SDL_WINDOWEVENT_MOVED ||
                    e.window.event == SDL_WINDOWEVENT_DISPLAY_CHANGED) {
                    timing_.target_dt = display_target_dt();
                    timing_.vsync_dt = timing_.target_dt;
                    timing_.pacer.set_base_dt(timing_.target_dt);
                    timing_.pacer.reset();
                    return true;
                }
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    timing_.target_dt = display_target_dt();
                    timing_.vsync_dt = timing_.target_dt;
                    timing_.pacer.set_base_dt(timing_.target_dt);
                    if (!is_fullscreen_ && !is_maximized_) {
                        normal_win_w_ = e.window.data1;
                        normal_win_h_ = e.window.data2;
                        settings_.window_width = e.window.data1;
                        settings_.window_height = e.window.data2;
                    }
                    topbar_.layout(e.window.data1, fonts_);
                    int tbh = is_fullscreen_ ? 0 : topbar_.total_height();
                    content_vp = Rect{0, tbh, e.window.data1,
                                      std::max(1, e.window.data2 - tbh)};
                    return true;
                }
            }
    return false;
}

bool App::handle_rename_dialog_event(const SDL_Event& e, Rect& content_vp, bool& needs_redraw) {
            // Inline Rename modal intercepts all keyboard/text/mouse input while open
            if (rename_open_) {
                if (e.type == SDL_TEXTINPUT) {
                    for (const char* p = e.text.text; *p != '\0'; ++p) {
                        unsigned char c = static_cast<unsigned char>(*p);
                        if (c >= 0x20 && c != '/' && c != '\\' && c != ':' && c != '*' &&
                            c != '?' && c != '"' && c != '<' && c != '>' && c != '|') {
                            rename_stem_.push_back(*p);
                        }
                    }
                    return true;
                }
                if (e.type == SDL_KEYDOWN) {
                    if (e.key.keysym.sym == SDLK_ESCAPE) {
                        close_rename_dialog();
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_KP_ENTER) {
                        commit_rename_dialog();
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_BACKSPACE) {
                        if (!rename_stem_.empty()) {
                            while (!rename_stem_.empty() &&
                                   (static_cast<unsigned char>(rename_stem_.back()) & 0xC0) == 0x80) {
                                rename_stem_.pop_back();
                            }
                            if (!rename_stem_.empty()) rename_stem_.pop_back();
                        }
                        return true;
                    }
                    return true;
                }
                if (e.type == SDL_MOUSEMOTION) {
                    if (rename_ok_rect_.contains(e.motion.x, e.motion.y)) {
                        rename_hover_btn_ = 2;
                    } else if (rename_cancel_rect_.contains(e.motion.x, e.motion.y)) {
                        rename_hover_btn_ = 1;
                    } else {
                        rename_hover_btn_ = 0;
                    }
                    return true;
                }
                if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                    if (rename_ok_rect_.contains(e.button.x, e.button.y)) {
                        commit_rename_dialog();
                    } else if (rename_cancel_rect_.contains(e.button.x, e.button.y) ||
                               !rename_modal_rect_.contains(e.button.x, e.button.y)) {
                        close_rename_dialog();
                    }
                    return true;
                }
                if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP ||
                    e.type == SDL_MOUSEWHEEL) {
                    return true;
                }
            }
    return false;
}

bool App::handle_global_click_event(const SDL_Event& e, Rect& content_vp, bool& needs_redraw) {
            // Mouse side buttons (X1 = Back / Prev, X2 = Next in Lightbox)
            if (e.type == SDL_MOUSEBUTTONDOWN) {
                if (e.button.button == SDL_BUTTON_X1) {
                    if (view_state_ == ViewState::Lightbox) {
                        lightbox_.prev_image();
                    } else if (view_state_ == ViewState::StripReader ||
                               view_state_ == ViewState::Import ||
                               gallery_select_mode_ || !nav_stack_.empty()) {
                        navigate_back();
                    }
                    return true;
                }
                if (e.button.button == SDL_BUTTON_X2) {
                    if (view_state_ == ViewState::Lightbox) {
                        lightbox_.next_image();
                    }
                    return true;
                }
            }

            // Route keyboard input to folder right-click context menu (numeric scan depth 0..10)
            if (is_topbar_shown() && topbar_.has_root_context_menu() &&
                (e.type == SDL_KEYDOWN || e.type == SDL_TEXTINPUT)) {
                if (topbar_.handle_event(e)) return true;
            }
    return false;
}

bool App::handle_keyboard_event(const SDL_Event& e, Rect& content_vp, bool& needs_redraw) {
            if (e.type == SDL_TEXTINPUT && view_state_ == ViewState::Gallery && filter_open_) {
                if (e.text.text[0] != '\0') {
                    filter_query_.append(e.text.text);
                    apply_gallery_filter(true);
                }
                return true;
            }
            if (e.type == SDL_KEYDOWN) {
                const bool ctrl = (e.key.keysym.mod & KMOD_CTRL) != 0;
                if (view_state_ == ViewState::Gallery && ctrl && e.key.keysym.sym == SDLK_f) {
                    toggle_filter_bar(!filter_open_);
                    return true;
                }
                if (view_state_ == ViewState::Gallery && filter_open_) {
                    if (e.key.keysym.sym == SDLK_ESCAPE) {
                        toggle_filter_bar(false);
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_BACKSPACE) {
                        if (!filter_query_.empty()) {
                            // Erase full UTF-8 codepoint cleanly
                            while (!filter_query_.empty() &&
                                   (static_cast<unsigned char>(filter_query_.back()) & 0xC0) == 0x80) {
                                filter_query_.pop_back();
                            }
                            if (!filter_query_.empty()) filter_query_.pop_back();
                            apply_gallery_filter(true);
                        }
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_KP_ENTER) {
                        return true;
                    }
                    // Consume unmodified letter keys while typing in filter bar (so F/S don't trigger shortcuts)
                    if (!ctrl && e.key.keysym.sym >= SDLK_SPACE && e.key.keysym.sym <= SDLK_z) {
                        return true;
                    }
                }
                if (e.key.keysym.sym == SDLK_f || e.key.keysym.sym == SDLK_F11) {
                    toggle_fullscreen();
                    return true;
                }
                if (view_state_ == ViewState::StripReader && !ctrl) {
                    if (e.key.keysym.sym == SDLK_LEFTBRACKET) {
                        open_sibling_chapter(-1);
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_RIGHTBRACKET) {
                        open_sibling_chapter(1);
                        return true;
                    }
                }
                if (e.key.keysym.sym == SDLK_t && ctrl) {
                    settings_.theme = (settings_.theme == ThemeMode::DarkOcean)
                                          ? ThemeMode::LightSeaMist
                                          : ThemeMode::DarkOcean;
                    topbar_.set_theme_mode(settings_.theme);
                    persist_settings();
                    return true;
                }
                if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_BACKSPACE) {
                    if (view_state_ == ViewState::Gallery && gallery_.has_context_menu() &&
                        e.key.keysym.sym == SDLK_ESCAPE) {
                        gallery_.close_context_menu();
                    } else if (view_state_ == ViewState::Lightbox && lightbox_.has_context_menu() &&
                               e.key.keysym.sym == SDLK_ESCAPE) {
                        lightbox_.close_context_menu();
                    } else if (topbar_.dropdown_open()) {
                        topbar_.close_dropdown();
                    } else if (view_state_ != ViewState::Gallery || gallery_select_mode_ ||
                               !nav_stack_.empty()) {
                        navigate_back();
                    } else if (is_fullscreen_) {
                        toggle_fullscreen();
                    }
                    return true;
                }
                if (view_state_ == ViewState::Gallery && ctrl && e.key.keysym.sym == SDLK_a &&
                    gallery_select_mode_) {
                    gallery_.select_all();
                    sync_topbar();
                    return true;
                }
                if (view_state_ == ViewState::Gallery && !filter_open_ &&
                    e.key.keysym.sym == SDLK_F2) {
                    int target_idx = -1;
                    const auto& items = gallery_.items();
                    if (gallery_select_mode_ && gallery_.selected_count() == 1) {
                        const auto& flags = gallery_.selected_flags();
                        for (size_t i = 0; i < items.size() && i < flags.size(); ++i) {
                            if (flags[i]) {
                                target_idx = static_cast<int>(i);
                                break;
                            }
                        }
                    } else if (gallery_.hovered_index() >= 0 &&
                               gallery_.hovered_index() < static_cast<int>(items.size())) {
                        target_idx = gallery_.hovered_index();
                    }
                    if (target_idx >= 0) {
                        const auto& it = items[static_cast<size_t>(target_idx)];
                        const bool arch_member =
                            (!it.previews.empty() && it.previews[0].is_archive_member());
                        if (!arch_member) {
                            open_rename_dialog(it.path);
                        }
                    }
                    return true;
                }
                if (view_state_ == ViewState::Gallery && !filter_open_ &&
                    e.key.keysym.sym == SDLK_DELETE) {
                    if (gallery_select_mode_ && gallery_.selected_count() > 0) {
                        batch_trash_selected();
                    } else {
                        int hidx = gallery_.hovered_index();
                        const auto& items = gallery_.items();
                        if (hidx >= 0 && hidx < static_cast<int>(items.size())) {
                            const auto& it = items[static_cast<size_t>(hidx)];
                            const bool arch_member =
                                (!it.previews.empty() && it.previews[0].is_archive_member());
                            if (is_media_kind(it.kind) && !arch_member) {
                                std::string fname = path_filename_utf8(it.path);
                                if (platform::move_to_trash(it.path)) {
                                    favorites_.remove(it.path);
                                    persist_favorites();
                                    if (thumbs_ && !it.previews.empty()) {
                                        thumbs_->invalidate(it.previews[0]);
                                    }
                                    monitor_.trigger_now();
                                    invalidate_scan_cache();
                                    reload_gallery(false, gallery_.scroll_y());
                                    show_toast(tr_fmt("toast.trash_moved", fname), 3.0);
                                } else {
                                    show_toast(tr("toast.trash_failed"), 3.0);
                                }
                            }
                        }
                    }
                    return true;
                }
                if (view_state_ == ViewState::Gallery && e.key.keysym.sym == SDLK_s && !ctrl) {
                    start_slideshow_from_gallery();
                    return true;
                }
                if (view_state_ == ViewState::Lightbox) {
                    if (e.key.keysym.sym == SDLK_e && !ctrl) {
                        bool next = !lightbox_.edit_mode();
                        lightbox_.set_edit_mode(next);
                        topbar_.set_edit_open(next);
                        topbar_.sync_edit_params(lightbox_.edit_params());
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_r && !ctrl) {
                        lightbox_.rotate_cw();
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_i && !ctrl) {
                        lightbox_.toggle_info();
                        topbar_.set_info_active(lightbox_.info_open());
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_s && !ctrl && !lightbox_.edit_mode()) {
                        bool next = !lightbox_.slideshow_active();
                        lightbox_.set_slideshow(next, static_cast<double>(settings_.slideshow_interval_sec));
                        sync_topbar();
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_h && !ctrl) {
                        if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
                            bool fav = favorites_.toggle(mk->file_path);
                            persist_favorites();
                            topbar_.set_favorite_active(fav);
                            lightbox_.set_favorite_active(fav);
                            show_toast(fav ? tr("toast.fav_added") : tr("toast.fav_removed"), 1.8);
                        }
                        return true;
                    }
                    if (e.key.keysym.sym == SDLK_DELETE && !lightbox_.edit_mode()) {
                        trash_current_lightbox_image();
                        return true;
                    }
                    if (ctrl && e.key.keysym.sym == SDLK_c) {
                        if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
                            bool ok = platform::copy_image_to_clipboard(mk->file_path);
                            show_toast(ok ? tr("toast.clipboard_copied")
                                          : tr("toast.clipboard_unavailable"));
                        }
                        return true;
                    }
                    if (ctrl && e.key.keysym.sym == SDLK_p) {
                        if (const MediaKey* mk = lightbox_.current_media(); mk && !mk->is_archive_member()) {
                            platform::print_image(mk->file_path);
                            show_toast(tr("toast.sent_print"));
                        }
                        return true;
                    }
                }
            }
    return false;
}

bool App::handle_pointer_drag_event(const SDL_Event& e, Rect& content_vp, bool& needs_redraw) {
            // In-app TopBar window drag & double-click maximize/restore (X11 + Windows/Wine)
            if (use_manual_drag_ && !is_fullscreen_ && is_topbar_shown()) {
                if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT &&
                    topbar_.is_draggable_point(e.button.x, e.button.y)) {
                    const uint32_t now_ms = SDL_GetTicks();
                    int gx = 0, gy = 0;
                    SDL_GetGlobalMouseState(&gx, &gy);
                    const bool is_dbl =
                        (topbar_last_click_ms_ != 0 &&
                         (now_ms - topbar_last_click_ms_) <= 450 &&
                         std::abs(gx - topbar_last_click_gx_) <= 6 &&
                         std::abs(gy - topbar_last_click_gy_) <= 6);
                    if (is_dbl) {
                        topbar_last_click_ms_ = 0; // Reset immediately so next double-click in same spot works!
                        if (win_dragging_) SDL_CaptureMouse(SDL_FALSE);
                        win_drag_pending_ = false;
                        win_dragging_ = false;
                        toggle_maximize();
                        return true;
                    }
                    topbar_last_click_ms_ = now_ms;
                    topbar_last_click_gx_ = gx;
                    topbar_last_click_gy_ = gy;

                    // When maximized, single clicks never unmaximize or drag — always require double-click!
                    if (is_maximized_) {
                        return true;
                    }
                    win_drag_pending_ = true;
                    win_dragging_ = false;
                    win_drag_start_gx_ = gx;
                    win_drag_start_gy_ = gy;
                    SDL_GetWindowPosition(window_, &win_drag_orig_x_, &win_drag_orig_y_);
                    return true;
                }
                if (e.type == SDL_MOUSEMOTION && (win_drag_pending_ || win_dragging_)) {
                    int gx = 0, gy = 0;
                    SDL_GetGlobalMouseState(&gx, &gy);
                    int dx = gx - win_drag_start_gx_;
                    int dy = gy - win_drag_start_gy_;
                    if (!win_dragging_ && (std::abs(dx) > 4 || std::abs(dy) > 4)) {
                        win_dragging_ = true;
                        topbar_last_click_ms_ = 0; // Drag cancels pending double-click
                        SDL_CaptureMouse(SDL_TRUE);
                    }
                    if (win_dragging_) {
                        SDL_SetWindowPosition(window_, win_drag_orig_x_ + dx, win_drag_orig_y_ + dy);
                        return true;
                    }
                }
                if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT &&
                    (win_drag_pending_ || win_dragging_)) {
                    if (win_dragging_) SDL_CaptureMouse(SDL_FALSE);
                    win_drag_pending_ = false;
                    win_dragging_ = false;
                    return true;
                }
            }
    return false;
}


void App::collect_async_results(double raw_dt, bool& needs_redraw) {
        // Poll connected cameras / SD cards periodically (non-blocking)
        if (poll_devices_if_due(std::clamp(raw_dt, 0.001, 0.5))) {
            needs_redraw = true;
        }

        // Stream incoming import batches live into GalleryView (deferring only during active scrollbar scrub)
        if (view_state_ == ViewState::Import && active_scan_ && !gallery_.is_scrollbar_dragging()) {
            std::deque<std::vector<GalleryItem>> arrived;
            {
                std::lock_guard<std::mutex> lock(active_scan_->mutex);
                arrived.swap(active_scan_->batches);
            }
            bool got_any = !arrived.empty();
            while (!arrived.empty()) {
                gallery_.append_items(std::move(arrived.front()));
                arrived.pop_front();
            }
            if (got_any) {
                maybe_auto_enable_import_file_manager();
            }
            if (got_any || active_scan_->running.load(std::memory_order_acquire)) {
                sync_topbar();
                needs_redraw = true;
            }

            if (active_scan_->finished.load(std::memory_order_acquire)) {
                std::vector<GalleryItem> scanned;
                {
                    std::lock_guard<std::mutex> lock(active_scan_->mutex);
                    scanned = std::move(active_scan_->results);
                }
                active_scan_.reset();
                gallery_.replace_items_preserving_selection(std::move(scanned));
                maybe_auto_enable_import_file_manager();
                sync_topbar();
                needs_redraw = true;
                if (gallery_.items().empty() && import_source_is_device_) {
                    show_toast(tr("toast.allow_file_transfer"), 6.0);
                } else {
                    show_toast(tr_fmt("toast.found_photos",
                                      std::to_string(gallery_.items().size()),
                                      std::to_string(gallery_.selected_count())),
                               3.2);
                }
            }
        }

        // If an auto-mounted phone initially appeared empty (locked / charging-only), watch for
        // storage folders to appear once the user taps "Allow File Transfer" and rescan automatically.
        if (view_state_ == ViewState::Import && import_source_is_device_ &&
            gallery_.items().empty() && !active_scan_ && !import_active() &&
            !import_source_dir_.empty()) {
            import_empty_recheck_timer_ += std::clamp(raw_dt, 0.001, 0.5);
            if (import_empty_recheck_timer_ >= 2.0) {
                import_empty_recheck_timer_ = 0.0;
                std::error_code ec;
                auto it = fs::directory_iterator(
                    import_source_dir_, fs::directory_options::skip_permission_denied, ec);
                if (!ec && it != fs::directory_iterator()) {
                    start_async_import_scan();
                    sync_topbar();
                    needs_redraw = true;
                }
            }
        }

        // Update async import progress & handle completion
        if (view_state_ == ViewState::Import && import_active()) {
            sync_topbar();
            needs_redraw = true;
        }
        if (active_import_ && active_import_->finished.load(std::memory_order_acquire)) {
            auto done_import = std::move(active_import_);
            ImportResult res;
            {
                std::lock_guard<std::mutex> lock(done_import->mutex);
                res = std::move(done_import->result);
            }
            monitor_.trigger_now();
            invalidate_scan_cache();
            LibraryIndex::clear_inspect_cache();
            view_state_ = ViewState::Gallery;
            gallery_.set_file_manager_mode(gallery_file_manager_mode_);
            // Always return to the exact gallery the user was viewing before entering Import mode
            // (so imports spread across multiple date folders are all visible instead of drilling
            // into only the single last_dest_dir!).
            reload_gallery(false, saved_gallery_scroll_);
            queue_background_thumbnails();
            std::string msg = tr_fmt("toast.imported_done", std::to_string(res.imported_count));
            if (res.failed_count > 0) {
                msg += " (" + std::to_string(res.failed_count) + " failed)";
            }
            show_toast(msg, 4.0);
            needs_redraw = true;
        }

        // Complete async gallery folder scan (zero UI thread blocking when switching folders!)
        if (active_gallery_scan_ && active_gallery_scan_->finished.load(std::memory_order_acquire)) {
            auto done_job = std::move(active_gallery_scan_);
            std::vector<GalleryItem> scanned;
            {
                std::lock_guard<std::mutex> lock(done_job->mutex);
                scanned = std::move(done_job->items);
            }
            if (!done_job->cache_key.empty()) {
                // Bound the scan cache by estimated bytes, evicting oldest entries first,
                // so very large libraries cannot grow it without limit.
                auto old_it = gallery_scan_cache_.find(done_job->cache_key);
                if (old_it != gallery_scan_cache_.end()) {
                    scan_cache_bytes_ -= LibraryIndex::estimate_scan_bytes(old_it->second);
                    gallery_scan_cache_.erase(old_it);
                    auto oit = std::find(scan_cache_order_.begin(), scan_cache_order_.end(),
                                         done_job->cache_key);
                    if (oit != scan_cache_order_.end()) scan_cache_order_.erase(oit);
                }
                std::size_t entry_bytes = LibraryIndex::estimate_scan_bytes(scanned);
                while (scan_cache_bytes_ + entry_bytes > kScanCacheMaxBytes &&
                       !scan_cache_order_.empty()) {
                    const std::string& oldest = scan_cache_order_.front();
                    auto eit = gallery_scan_cache_.find(oldest);
                    if (eit != gallery_scan_cache_.end()) {
                        scan_cache_bytes_ -= LibraryIndex::estimate_scan_bytes(eit->second);
                        gallery_scan_cache_.erase(eit);
                    }
                    scan_cache_order_.pop_front();
                }
                gallery_scan_cache_[done_job->cache_key] = scanned;
                scan_cache_bytes_ += entry_bytes;
                scan_cache_order_.push_back(done_job->cache_key);
            }
            for (auto& it : scanned) {
                if (is_media_kind(it.kind)) {
                    it.favorite = favorites_.is_favorite(it.path);
                }
            }
            if (view_state_ == ViewState::Gallery) {
                gallery_.set_use_item_sections(done_job->use_expanded);
                gallery_.set_group_by_date(done_job->group_by_date);
                gallery_all_items_ = std::move(scanned);
                rebuild_item_search_caches();
                apply_gallery_filter(done_job->reset_scroll, done_job->restore_scroll_y);
                needs_redraw = true;
            } else if (view_state_ == ViewState::Lightbox) {
                // Keep gallery AND active Lightbox image list in sync when files are externally
                // restored, added, or deleted while viewing single-image mode!
                gallery_.set_use_item_sections(done_job->use_expanded);
                gallery_.set_group_by_date(done_job->group_by_date);
                gallery_all_items_ = std::move(scanned);
                rebuild_item_search_caches();
                apply_gallery_filter(false, saved_gallery_scroll_);

                const MediaKey* cur_mk = lightbox_.current_media();
                if (cur_mk && !cur_mk->is_archive_member()) {
                    std::vector<MediaKey> imgs;
                    for (const auto& gi : gallery_.items()) {
                        if (gi.kind == ItemKind::Image && !gi.previews.empty()) {
                            imgs.push_back(gi.previews[0]);
                        }
                    }
                    if (!imgs.empty()) {
                        if (!lightbox_.sync_image_list(std::move(imgs))) {
                            view_state_ = ViewState::Gallery;
                        }
                        sync_topbar();
                        needs_redraw = true;
                    }
                }
            }
        }

        // Complete async background pre-thumbnail key collection
        if (active_prethumb_ && active_prethumb_->finished.load(std::memory_order_acquire)) {
            auto done_pre = std::move(active_prethumb_);
            if (thumbs_) {
                std::vector<MediaKey> keys;
                {
                    std::lock_guard<std::mutex> lock(done_pre->mutex);
                    keys = std::move(done_pre->keys);
                }
                thumbs_->queue_background_prethumb(keys);
            }
        }

        // Complete opt-in GitHub release update check
        if (active_update_check_ && active_update_check_->finished.load(std::memory_order_acquire)) {
            auto done_upd = std::move(active_update_check_);
            std::optional<std::string> latest;
            {
                std::lock_guard<std::mutex> lock(done_upd->mutex);
                latest = std::move(done_upd->latest_tag);
            }
            if (!latest) {
                show_toast(tr("toast.update_failed"), 3.5);
            } else if (platform::compare_semver(kVersionString, *latest) < 0) {
                show_toast(tr_fmt("toast.update_available", *latest), 5.0);
                platform::open_url("https://github.com/VibeCoderist/kujira-image/releases/latest");
            } else {
                show_toast(tr_fmt("toast.up_to_date", std::string(kVersionString)), 3.5);
            }
            needs_redraw = true;
        }

        // Background directory monitor refresh (live-syncs both Gallery and Lightbox!)
        if ((view_state_ == ViewState::Gallery ||
             (view_state_ == ViewState::Lightbox && !lightbox_.edit_mode() && !lightbox_.crop_mode())) &&
            monitor_dirty_.exchange(false, std::memory_order_acq_rel)) {
            double old_y = (view_state_ == ViewState::Gallery) ? gallery_.scroll_y() : saved_gallery_scroll_;
            invalidate_scan_cache();
            reload_gallery(false, old_y);
            queue_background_thumbnails();
            needs_redraw = true;
        }
}

void App::shutdown() {
    if (active_scan_) {
        active_scan_->cancel.store(true, std::memory_order_release);
        active_scan_.reset();
    }
    if (active_gallery_scan_) {
        active_gallery_scan_->cancel.store(true, std::memory_order_release);
        active_gallery_scan_.reset();
    }
    if (active_prethumb_) {
        active_prethumb_->cancel.store(true, std::memory_order_release);
        active_prethumb_.reset();
    }
    active_device_poll_.reset();
    active_update_check_.reset();
    if (active_import_) active_import_->cancel.store(true, std::memory_order_release);
    bg_pool_.shutdown();
    monitor_.stop();
    LibraryIndex::flush_exif_dates(true); // persist pending EXIF cache before the app exits
    lightbox_.shutdown();
    strip_reader_.shutdown();
    if (thumbs_) {
        thumbs_->clear_gpu();
        thumbs_.reset();
    }
    fonts_.shutdown();

    if (cursor_arrow_) { SDL_FreeCursor(cursor_arrow_); cursor_arrow_ = nullptr; }
    if (cursor_hand_)  { SDL_FreeCursor(cursor_hand_);  cursor_hand_ = nullptr; }
    if (renderer_)     { SDL_DestroyRenderer(renderer_); renderer_ = nullptr; }
    if (window_)       { SDL_DestroyWindow(window_);     window_ = nullptr; }

    TTF_Quit();
    IMG_Quit();
    SDL_Quit();
}

} // namespace kujira
