#pragma once

#include "core/AsyncJob.hpp"
#include "core/PeriodicGate.hpp"
#include "core/Favorites.hpp"
#include "core/FramePacer.hpp"
#include "core/ReadingProgress.hpp"
#include "core/Settings.hpp"
#include "core/ThreadPool.hpp"
#include "core/Types.hpp"
#include "core/ScanCache.hpp"
#include "index/DirectoryMonitor.hpp"
#include "index/Importer.hpp"
#include "index/LibraryIndex.hpp"
#include "media/ThumbCache.hpp"
#include "platform/Platform.hpp"
#include "ui/FontManager.hpp"
#include "ui/FrameStatsHud.hpp"
#include "ui/TopBar.hpp"
#include "views/GalleryView.hpp"
#include "views/LightboxView.hpp"
#include "views/StripReaderView.hpp"

#include <SDL2/SDL.h>

#include <atomic>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace kujira {

class App {
public:
    App() = default;
    ~App();

    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // cli_paths: optional directories or .cbz/image files passed on command line.
    // import_test_source: optional folder to immediately open in Camera Import mode.
    bool init(const std::vector<std::filesystem::path>& cli_paths,
              const std::filesystem::path& import_test_source = {});
    void set_frame_stats(bool enabled) noexcept {
        frame_stats_ = enabled;
        frame_stats_hud_.set_enabled(enabled);
    }
    int run();
    void shutdown();

    // Keyboard entry point (dispatched by process_event); public so the regression
    // test can pin one key per domain.
    bool handle_keyboard_event(const SDL_Event& e, Rect& content_vp, bool& needs_redraw);

private:
    // Per-frame display timing shared between the run loop and event handling.
    struct RunTiming {
        double target_dt = 1.0 / 60.0;
        double vsync_dt = 1.0 / 60.0;
        FramePacer pacer{1.0 / 60.0};
    };

    // Run-loop helpers (split out of App::run() for readability).
    double display_target_dt() const;
    bool import_active() const;
    void process_event(const SDL_Event& e, Rect& content_vp, bool& needs_redraw);

    // Event-handler domains (dispatched by process_event in order; true = consumed).
    bool handle_system_events(const SDL_Event& e, Rect& content_vp, bool& needs_redraw);
    bool handle_rename_dialog_event(const SDL_Event& e, Rect& content_vp, bool& needs_redraw);
    bool handle_global_click_event(const SDL_Event& e, Rect& content_vp, bool& needs_redraw);

    // Keyboard-handler domains (dispatched by handle_keyboard_event in order)
    bool handle_filter_bar_keys(const SDL_Event& e, bool ctrl);
    bool handle_strip_reader_keys(const SDL_Event& e, bool ctrl);
    bool handle_gallery_keys(const SDL_Event& e, bool ctrl);
    bool handle_lightbox_keys(const SDL_Event& e, bool ctrl);
    bool handle_pointer_drag_event(const SDL_Event& e, Rect& content_vp, bool& needs_redraw);
    void collect_async_results(double raw_dt, bool& needs_redraw);

    enum class ViewState {
        Gallery,
        Import,
        Lightbox,
        StripReader,
    };

    struct NavFrame {
        std::filesystem::path dir; // empty = root view
        double scroll_y = 0.0;
    };

    void wire_callbacks();

    // Callback wiring, split by area; every lambda is a thin one-line delegate.
    void wire_root_callbacks(TopBarCallbacks& cb);
    void wire_gallery_callbacks(TopBarCallbacks& cb);
    void wire_import_callbacks(TopBarCallbacks& cb);
    void wire_lightbox_callbacks(TopBarCallbacks& cb);
    void wire_reader_callbacks(TopBarCallbacks& cb);
    void wire_view_callbacks();

    // Root management
    void select_root(int root_idx);
    void remove_root(int root_idx);
    void pin_temp_root(int root_idx);
    void set_root_scan_depth(int root_idx, int depth);
    void add_folder_via_picker();

    // Gallery chrome actions
    void toggle_sort_mode();
    void toggle_sort_direction();
    void cycle_folder_display_mode();
    void select_language(const std::string& code);
    void set_gallery_thumb_size(int px);
    void toggle_theme();
    void toggle_frameless_tiles();
    void toggle_remember_light_level();
    void open_strip_reader_from_button();
    void clear_gallery_filter();
    void set_gallery_filter_kind(GalleryFilterKind kind);
    void register_default_app();

    // Import session actions
    void open_device_import(const platform::MediaDevice& dev);
    void open_folder_import();
    void choose_import_destination();
    void toggle_import_subfolders();
    void set_import_naming(ImportNaming naming);

    // Lightbox & everyday actions
    void toggle_favorite_current();
    void toggle_slideshow();
    void cycle_slideshow_speed();
    void copy_current_image();
    void print_current_image();
    void save_email_copy_of_current();
    void set_current_as_wallpaper();
    void reveal_current_in_folder();
    void toggle_edit_mode();
    void apply_auto_enhance();
    void undo_edit();
    void redo_edit();
    void toggle_compare_original();
    void toggle_crop_mode();
    void cycle_crop_aspect();
    void reset_edits();
    void save_edited_copy();

    // Reader & window actions
    void set_reader_zoom(float z);
    void adjust_reader_dimmer(int delta);
    void toggle_reader_direction();
    void toggle_manga_rtl();
    void toggle_reverse_scroll();
    void toggle_reverse_zoom();
    void cycle_touch_momentum();
    void cycle_reader_margin();
    void minimize_window();

    // Actions originated by the views (gallery / reader / lightbox callbacks)
    void gallery_tile_size_changed(int px);
    void gallery_toggle_favorite(size_t index, const GalleryItem& item);
    void gallery_quick_select(size_t index, bool shift_range);
    void ensure_gallery_select_mode();
    void handle_gallery_context_action(size_t index, const GalleryItem& item,
                                       GalleryContextAction act);
    void reader_zoom_changed(float z);
    void reader_dimmer_changed(int alpha);
    void handle_lightbox_context_action(LightboxContextAction act);
    void reload_gallery(bool reset_scroll, double restore_scroll_y = -1.0);
    void invalidate_scan_cache();
    void queue_background_thumbnails();
    void sync_topbar();
    void navigate_back();
    void open_gallery_item(size_t index, const GalleryItem& item);
    void open_folder_as_strip(const std::filesystem::path& dir);
    void open_archive_as_strip(const std::filesystem::path& archive_path);
    void save_current_reading_progress();
    void open_sibling_chapter(int delta);
    void toggle_filter_bar(bool open);
    void apply_gallery_filter(bool reset_scroll, double restore_scroll_y = -1.0);
    void enter_gallery_select_mode();
    void exit_gallery_select_mode();
    void toggle_file_manager_mode();
    void maybe_auto_enable_import_file_manager();
    void batch_copy_selected();
    void batch_move_selected();
    void batch_favorite_selected();
    void batch_trash_selected();
    void copy_or_move_paths(const std::vector<std::filesystem::path>& chosen, bool move_files);
    void open_rename_dialog(const std::filesystem::path& target);
    void close_rename_dialog();
    void commit_rename_dialog();
    void start_update_check();
    void open_dropped_path(const std::filesystem::path& path);
    void open_import_session(const std::string& source_name,
                             const std::filesystem::path& source_dir,
                             const std::string& wpd_device_id = {},
                             bool is_device = false);
    void start_async_import_scan();
    void start_async_import();
    bool poll_devices_if_due(double dt);
    void start_slideshow_from_gallery();
    void trash_current_lightbox_image();
    void toggle_fullscreen();
    void toggle_maximize();
    static SDL_HitTestResult SDLCALL window_hit_test(SDL_Window* win,
                                                     const SDL_Point* area,
                                                     void* data);
    bool is_topbar_pinned_in_fullscreen() const noexcept {
        return topbar_.dropdown_open() || filter_open_ ||
               (view_state_ == ViewState::Lightbox && lightbox_.edit_mode()) ||
               view_state_ == ViewState::Import;
    }
    bool is_topbar_shown() const noexcept {
        if (slideshow_chrome_hidden_) return false;
        if (!is_fullscreen_) return true;
        return fs_topbar_visible_ || is_topbar_pinned_in_fullscreen();
    }
    void mark_settings_dirty();
    void flush_settings_if_due(double dt, bool force = false);

    // Frame-loop motion terms shared by the idle-wait and post-update predicates,
    // so the two cannot drift apart (toast fade band + per-view is_animating()).
    bool toast_fading_now() const;
    bool current_view_animating() const;
    void persist_settings() const;   // named "write-now" persistence for explicit commits
    void persist_favorites() const;
    void show_toast(std::string message, double duration_sec = 3.0);
    void update_cursor(bool hand);
    void set_cursor_visible(bool visible);
    std::vector<std::filesystem::path> all_combined_roots() const;
    std::vector<int> all_combined_root_depths() const;
    std::vector<ScanRoot> all_combined_scan_roots() const;
    std::vector<std::filesystem::path> effective_roots() const;
    std::vector<ScanRoot> effective_scan_roots() const;
    int active_root_scan_depth() const;
    std::filesystem::path default_import_dest() const;
    StripDirection effective_strip_direction() const noexcept {
        if (settings_.strip_direction != StripDirection::Vertical && settings_.strip_manga_rtl) {
            return StripDirection::HorizontalRTL;
        }
        return settings_.strip_direction;
    }

    struct TempRoot {
        std::filesystem::path path;
        int scan_depth = 1;
        bool depth_customized = false;
    };

    Settings settings_;
    Favorites favorites_;
    ReadingProgress reading_progress_;
    std::vector<TempRoot> temp_roots_; // CLI / Open With folders not yet saved
    // active_root_index_ encodings: kRootAllSaved = every saved root merged, kRootFavorites =
    // the Favorites view, 0..N-1 = saved roots by index, N.. = temp_roots_ entries.
    static constexpr int kRootAllSaved = -1;
    static constexpr int kRootFavorites = -3;

    // Frame-delta clamp bounds used across the frame loop and async-result pump.
    static constexpr double kDtClampMax = 0.5;    // ceiling: one long hitch never fast-forwards
    static constexpr double kDtClampMin = 0.001;  // floor: countdown/recheck accumulators always step
    int active_root_index_ = kRootAllSaved;

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Cursor* cursor_arrow_ = nullptr;
    SDL_Cursor* cursor_hand_ = nullptr;
    bool using_hand_cursor_ = false;
    bool cursor_visible_ = true;
    bool is_fullscreen_ = false;
    bool is_maximized_ = false;
    bool has_vsync_ = false;
    bool frame_stats_ = false;
    FrameStatsHud frame_stats_hud_{1.0 / 60.0};
    RunTiming timing_;
    std::string last_strip_subtitle_;
    bool use_manual_drag_ = false; // X11: handle TopBar drag + double-click maximize in-app
    bool win_drag_pending_ = false;
    bool win_dragging_ = false;
    int win_drag_start_gx_ = 0;
    int win_drag_start_gy_ = 0;
    int win_drag_orig_x_ = 0;
    int win_drag_orig_y_ = 0;
    uint32_t topbar_last_click_ms_ = 0;
    int topbar_last_click_gx_ = 0;
    int topbar_last_click_gy_ = 0;
    int normal_win_x_ = 100;
    int normal_win_y_ = 80;
    int normal_win_w_ = 1280;
    int normal_win_h_ = 820;
    double slideshow_idle_sec_ = 0.0;
    bool slideshow_chrome_hidden_ = false;
    bool fs_topbar_visible_ = false;
    PeriodicGate fs_topbar_reveal_;
    bool settings_dirty_ = false;
    PeriodicGate settings_save_;

    FontManager fonts_;
    std::unique_ptr<ThumbCache> thumbs_;
    DirectoryMonitor monitor_;
    std::atomic<bool> monitor_dirty_{false};

    TopBar topbar_;
    GalleryView gallery_;
    LightboxView lightbox_;
    StripReaderView strip_reader_;

    ViewState view_state_ = ViewState::Gallery;
    ViewState lightbox_return_state_ = ViewState::Gallery;
    std::vector<NavFrame> nav_stack_;
    std::filesystem::path current_subdir_;
    double saved_gallery_scroll_ = 0.0;
    double saved_import_scroll_ = 0.0;

    // Gallery live filter & batch-select state
    struct ItemSearchIndex {
        std::vector<GalleryItem> items;         // canonical scan result
        std::vector<std::string> search_keys;   // lower(name \x1 section) per item
        std::vector<std::string> month_labels;  // lower month label per item ("" when undated)

        void rebuild();  // derive both parallel vectors from items
        bool consistent() const {
            return search_keys.size() == items.size() && month_labels.size() == items.size();
        }
    };
    ItemSearchIndex item_search_;
    bool filter_open_ = false;
    std::string filter_query_;
    GalleryFilterKind filter_kind_ = GalleryFilterKind::All;
    bool gallery_select_mode_ = false;
    bool gallery_file_manager_mode_ = false;
    bool import_auto_fm_triggered_ = false;

    // Inline Rename modal dialog state
    bool rename_open_ = false;
    std::filesystem::path rename_target_;
    bool rename_is_dir_ = false;
    std::string rename_stem_;
    std::string rename_ext_;
    Rect rename_modal_rect_{};
    Rect rename_ok_rect_{};
    Rect rename_cancel_rect_{};
    int rename_hover_btn_ = 0; // 0=none, 1=cancel, 2=ok

    // Comic chapter & reading progress tracking
    std::string strip_book_id_;
    std::vector<std::filesystem::path> strip_chapters_;
    size_t strip_chapter_index_ = 0;

    // Camera detection & async scan / import state (detached shared_ptr jobs: zero UI .join() stalls)
    struct DevicePollJob : AsyncJob {
        std::vector<platform::MediaDevice> devices;
    };

    struct ScanJob : AsyncJob {
        std::atomic<bool> running{true};
        std::atomic<int> found_count{0};
        std::string current_folder;
        std::deque<std::vector<GalleryItem>> batches;
        std::vector<GalleryItem> results;
    };

    struct GalleryScanJob : AsyncJob {
        bool reset_scroll = true;
        double restore_scroll_y = -1.0;
        double start_time_sec = 0.0;
        bool use_expanded = false;
        bool group_by_date = false;
        std::string cache_key;
        std::vector<GalleryItem> items;
    };

    struct ImportJob : AsyncJob {
        std::atomic<bool> running{true};
        std::atomic<int> done{0};
        std::atomic<int> total{0};
        ImportResult result{};
    };

    ScanCache scan_cache_; // byte-budgeted LRU of recent gallery scans

    struct PrethumbJob : AsyncJob {
        std::vector<MediaKey> keys;
    };

    struct UpdateCheckJob : AsyncJob {
        std::optional<std::string> latest_tag;
    };

    double app_time_sec_ = 0.0;
    PeriodicGate device_poll_;
    std::vector<platform::MediaDevice> detected_devices_;
    std::shared_ptr<DevicePollJob> active_device_poll_;
    std::shared_ptr<GalleryScanJob> active_gallery_scan_;
    std::shared_ptr<PrethumbJob> active_prethumb_;
    std::shared_ptr<UpdateCheckJob> active_update_check_;

    std::string import_source_name_;
    std::filesystem::path import_source_dir_;
    std::string import_wpd_device_id_;
    bool import_source_is_device_ = false;
    PeriodicGate import_recheck_;
    std::filesystem::path import_dest_dir_;
    std::shared_ptr<ScanJob> active_scan_;

    // Async file copy import (shared_ptr job — same pattern as every other async job)
    std::shared_ptr<ImportJob> active_import_;

    std::string toast_text_;
    PeriodicGate toast_;
    bool running_ = false;

    // Declared LAST so background scan/poll workers always join cleanly on shutdown.
    // Worker count follows ThreadPool::recommended_workers() (hardware-derived) —
    // the same policy ThumbCache's decode pool uses.
    ThreadPool bg_pool_;
};

} // namespace kujira
