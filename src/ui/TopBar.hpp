#pragma once

#include "core/Types.hpp"
#include "platform/PlatformTypes.hpp"
#include "ui/Button.hpp"
#include "ui/MenuModel.hpp"
#include "ui/Slider.hpp"
#include "ui/WidgetGroup.hpp"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace kujira {

class FontManager;
struct ThemePalette;
struct TopBarState;

enum class TopBarMode {
    GalleryRoot,
    GallerySubdir,
    GallerySelect,
    Import,
    Lightbox,
    StripReader,
};

enum class ScrollSpeedTarget {
    GalleryTouchpad,
    GalleryWheel,
    ComicTouchpad,
    ComicWheel,
    TouchpadAccel,
};

struct TopBarCallbacks {
    std::function<void()> on_back;
    std::function<void(int root_index)> on_select_root; // -1 = All, -3 = Favorites, >=0 = dir
    std::function<void(int root_index)> on_remove_root;
    std::function<void(int root_index)> on_pin_temp_root;
    std::function<void(int root_index, int depth)> on_set_root_depth;
    std::function<void()> on_add_folder;
    std::function<void()> on_toggle_sort;
    std::function<void()> on_toggle_sort_direction;
    std::function<void()> on_toggle_expand_folders;
    std::function<void(int thumb_size)> on_thumb_size_changed;
    std::function<void()> on_toggle_theme;
    std::function<void()> on_toggle_file_manager;
    std::function<void()> on_toggle_frameless_tiles;
    std::function<void()> on_toggle_remember_light_level;
    std::function<void(const std::string& lang_code)> on_select_language;
    std::function<void()> on_open_strip_reader;
    std::function<void()> on_toggle_filter;
    std::function<void()> on_clear_filter;
    std::function<void(GalleryFilterKind)> on_filter_kind_changed;
    std::function<void()> on_enter_select_mode;
    std::function<void()> on_batch_copy;
    std::function<void()> on_batch_move;
    std::function<void()> on_batch_favorite;
    std::function<void()> on_batch_trash;
    std::function<void()> on_register_default_app;
    std::function<void()> on_check_updates;

    // Import & Camera device callbacks
    std::function<void(const platform::MediaDevice&)> on_open_device_import;
    std::function<void()> on_open_folder_import;
    std::function<void()> on_import_select_new;
    std::function<void()> on_import_select_all;
    std::function<void()> on_import_select_none;
    std::function<void()> on_import_choose_dest;
    std::function<void()> on_import_toggle_subfolders;
    std::function<void(ImportNaming)> on_import_set_naming;
    std::function<void()> on_import_start;

    // Lightbox & Everyday actions
    std::function<void()> on_toggle_favorite;
    std::function<void()> on_toggle_info;
    std::function<void()> on_toggle_slideshow;
    std::function<void()> on_cycle_slideshow_speed;
    std::function<void()> on_copy_image;
    std::function<void()> on_print_image;
    std::function<void()> on_save_email_copy;
    std::function<void()> on_set_wallpaper;
    std::function<void()> on_reveal_in_folder;
    std::function<void()> on_trash_image;

    // Edit & PhotoEngine callbacks
    std::function<void()> on_rotate_ccw;
    std::function<void()> on_rotate_cw;
    std::function<void()> on_toggle_edit;
    std::function<void()> on_reset_zoom;
    std::function<void(const EditParams&)> on_edit_params_changed;
    std::function<void()> on_edit_commit_history;
    std::function<void()> on_auto_enhance;
    std::function<void(PhotoPreset)> on_select_preset;
    std::function<void()> on_undo_edit;
    std::function<void()> on_redo_edit;
    std::function<void()> on_toggle_compare;
    std::function<void()> on_toggle_crop;
    std::function<void()> on_cycle_crop_aspect;
    std::function<void()> on_flip_h;
    std::function<void()> on_reset_edits;
    std::function<void()> on_save_copy;

    // Strip / comic reader callbacks
    std::function<void(float zoom)> on_reader_zoom_changed;
    std::function<void(int delta)> on_reader_dim_delta;
    std::function<void()> on_toggle_reader_direction;
    std::function<void()> on_cycle_reader_margin;
    std::function<void()> on_toggle_manga_rtl;
    std::function<void()> on_toggle_reverse_scroll;
    std::function<void()> on_toggle_reverse_zoom;
    std::function<void()> on_cycle_touch_momentum;
    std::function<void(ScrollSpeedTarget, int delta)> on_scroll_speed_delta;
    std::function<void()> on_prev_chapter;
    std::function<void()> on_next_chapter;
    std::function<void()> on_toggle_fullscreen;
    std::function<void()> on_window_minimize;
    std::function<void()> on_window_toggle_maximize;
    std::function<void()> on_window_close;
};

class TopBar {
public:
    static constexpr int kMainHeight = 54;
    static constexpr int kEditStripHeight = 46;
    static constexpr int kFilterStripHeight = 40;

    TopBar();

    void set_callbacks(TopBarCallbacks cb);
    void apply_language();
    void set_mode(TopBarMode mode);
    void set_theme_mode(ThemeMode theme);
    void set_sort_mode(SortMode sort, bool reversed = false);
    void set_folder_mode(FolderDisplayMode mode);
    void set_gallery_has_images(bool has_images) noexcept { gallery_has_images_ = has_images; }
    void set_thumb_size(int px);
    void set_title(std::string title, std::string subtitle = {});
    void set_roots(const std::vector<std::filesystem::path>& roots,
                   const std::vector<int>& root_depths,
                   int active_root_index,
                   size_t saved_root_count,
                   size_t favorites_count);

    // Camera / Import state
    void set_detected_devices(std::vector<platform::MediaDevice> devices);
    void set_import_state(int selected_count,
                          const std::filesystem::path& dest_dir,
                          bool use_subfolders,
                          ImportNaming naming,
                          bool importing,
                          int prog_done,
                          int prog_total,
                          bool scanning = false,
                          double anim_time = 0.0);

    // Lightbox & Edit state
    void set_favorite_active(bool fav);
    void set_info_active(bool open);
    void set_slideshow_state(bool active, int interval_sec);
    void set_edit_open(bool open);
    bool edit_open() const noexcept { return edit_open_; }
    void sync_edit_params(const EditParams& params);
    void set_compare_active(bool active) noexcept { btn_compare_.set_active(active); }
    void set_crop_state(bool active, std::string aspect_label);

    void set_reader_zoom(float zoom);
    void set_reader_options(StripDirection dir, int page_margin_px);
    void set_scroll_options(bool manga_rtl,
                            bool reverse_scroll,
                            bool reverse_zoom,
                            float touch_momentum,
                            float gallery_touchpad_speed = 0.2f,
                            float gallery_wheel_speed = 1.4f,
                            float comic_touchpad_speed = 0.3f,
                            float comic_wheel_speed = 1.5f,
                            float touchpad_accel = 0.6f);
    void set_chapter_nav(bool has_prev, bool has_next);
    void set_filter_state(bool open,
                          const std::string& query,
                          GalleryFilterKind kind,
                          size_t shown,
                          size_t total);
    void set_select_count(int selected_count);
    void set_remember_light_level(bool remember) noexcept { remember_light_level_ = remember; }
    void set_file_manager_mode(bool enabled) noexcept {
        file_manager_mode_ = enabled;
        btn_file_manager_.set_active(enabled);
        if (hamburger_.open) rebuild_menu_rows();
    }
    void set_frameless_tiles(bool frameless) noexcept {
        frameless_tiles_ = frameless;
        if (hamburger_.open) rebuild_menu_rows();
    }
    void set_fullscreen(bool fs) noexcept { btn_fullscreen_.set_active(fs); }
    void set_maximized(bool maximized) noexcept;
    bool is_draggable_point(int x, int y) const noexcept;

    int total_height() const noexcept {
        if (mode_ == TopBarMode::Lightbox && edit_open_) {
            return kMainHeight + kEditStripHeight;
        }
        if ((mode_ == TopBarMode::GalleryRoot || mode_ == TopBarMode::GallerySubdir ||
             mode_ == TopBarMode::GallerySelect) &&
            filter_open_) {
            return kMainHeight + kFilterStripHeight;
        }
        return kMainHeight;
    }

    bool dropdown_open() const noexcept {
        return root_dropdown_.open || hamburger_.open || edit_more_open_ || import_opts_.open;
    }
    bool has_root_context_menu() const noexcept { return root_dropdown_.open && root_ctx_.open; }
    void close_dropdown() noexcept;
    void clear_hover() noexcept;
    int middle_drag_gap() const noexcept { return title_rect_.w; }
    bool is_compact() const noexcept { return compact_level_ > 0; }

    void layout(int window_w, FontManager& fonts);
    bool handle_event(const SDL_Event& e);

    // Event-domain helpers (dispatched by TopBar::handle_event; each returns
    // true when the event was consumed, false to fall through)
    bool handle_root_dropdown(const SDL_Event& e);
    bool handle_hamburger_menu(const SDL_Event& e);
    bool handle_import_opts(const SDL_Event& e);
    bool handle_edit_more_popover(const SDL_Event& e);
    bool wants_hand_cursor() const noexcept;
    void render(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts);

    // Render-domain helpers (dispatched by TopBar::render in draw order)
    void draw_main_bar(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts);
    void draw_import_progress(SDL_Renderer* r, const ThemePalette& theme);
    void draw_filter_bar(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts);
    void draw_edit_bar(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts);
    void draw_root_dropdown(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts);
    void draw_edit_more_popover(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts);
    void draw_import_opts_popover(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts);
    void draw_hamburger_menu(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts);

    // Single-call state push: App fills a TopBarState per view state and hands
    // it over once instead of chaining individual setters.
    void apply(const TopBarState& state);

private:
    struct DropdownRow {
        Rect row_rect;
        Rect remove_rect;
        int root_index = -1; // -1=All, -2=Add, -3=Favorites, >=0=root index
        std::string label;
        bool removable = false;
        bool is_temp = false;
    };

    struct LangSubRow {
        Rect rect;
        std::string code;
        std::string name;
        bool active = false;
    };

    // Interaction state for the floating popovers. Layout rects stay flat
    // beside the members; these carry open flags, hover indices and rows.
    struct RootDropdownState {
        bool open = false;
        std::vector<DropdownRow> rows;
        int hover_row = -1;
        bool hover_remove = false;
    };

    struct RootContextState {
        bool open = false;
        int root_index = -1;
        bool is_temp = false;
        int depth = 1;
        bool editing = false;
        std::string edit_buf;
        int hover_part = 0; // 0=none, 1=minus, 2=value box, 3=plus, 4=action item
    };

    struct HamburgerMenuState {
        bool open = false;
        std::vector<MenuItemRow> rows;
        int hover_row = -1;
    };

    struct LangSubmenuState {
        bool open = false;
        std::vector<LangSubRow> rows;
        int hover = -1;
    };

    struct ReaderSubmenuState {
        bool open = false;
        std::vector<MenuItemRow> rows;
        int hover = -1;
        int anchor_y = 0;
    };

    struct ImportOptsState {
        bool open = false;
        int hover = -1;
    };

    void rebuild_dropdown_rows();
    void open_root_context_menu(int root_index, bool is_temp, int depth, int mx, int my);
    void close_root_context_menu() noexcept;
    void commit_root_ctx_depth_edit();
    void apply_root_ctx_depth(int new_depth);
    void rebuild_menu_rows();
    void rebuild_lang_submenu_rows(int anchor_y);
    void rebuild_reader_submenu_rows(int anchor_y);
    void layout_edit_more_popover();
    void layout_import_opts_popover();
    std::string active_root_label() const;

    TopBarCallbacks cb_;
    TopBarMode mode_ = TopBarMode::GalleryRoot;
    ThemeMode theme_mode_ = ThemeMode::DarkOcean;
    SortMode sort_mode_ = SortMode::Name;
    bool sort_reversed_ = false;
    FolderDisplayMode folder_mode_ = FolderDisplayMode::Card;

    std::string title_;
    std::string subtitle_;
    std::vector<std::filesystem::path> roots_;
    std::vector<int> root_depths_;
    int active_root_index_ = -1;
    size_t saved_root_count_ = 0;
    size_t favorites_count_ = 0;

    std::vector<platform::MediaDevice> devices_;
    int import_selected_count_ = 0;
    std::filesystem::path import_dest_dir_;
    bool import_use_subfolders_ = true;
    ImportNaming import_naming_ = ImportNaming::YearMonthDay;
    bool importing_ = false;
    bool import_scanning_ = false;
    double import_anim_time_ = 0.0;
    int import_prog_done_ = 0;
    int import_prog_total_ = 0;

    bool slideshow_active_ = false;
    int slideshow_interval_sec_ = 5;

    int window_w_ = 1280;
    int compact_level_ = 0;
    Rect whale_rect_{};
    bool whale_hovered_ = false;
    Rect title_rect_{};

    // Main bar widgets
    Button btn_back_;
    Button btn_root_switcher_;
    Button btn_add_folder_;
    Button btn_device_import_;
    Button btn_sort_;
    Button btn_sort_dir_;
    Button btn_expand_folders_;
    Button btn_file_manager_;
    Button btn_strip_mode_;
    Slider slider_thumb_size_;
    Button btn_fullscreen_;
    Button btn_theme_;
    Button btn_menu_;
    Button btn_win_min_;
    Button btn_win_max_;
    Button btn_win_close_;
    int win_sep_x_ = 0;

    // Import mode main bar widgets
    Button btn_imp_new_;
    Button btn_imp_all_;
    Button btn_imp_none_;
    Button btn_imp_opts_;
    Button btn_imp_go_;

    // Lightbox main bar widgets
    Button btn_fav_;
    Button btn_info_;
    Button btn_edit_;
    Button btn_fit_;

    // Edit sub-bar widgets (basic controls stay clean in bar)
    bool edit_open_ = false;
    EditParams edit_params_{};
    Slider slider_brightness_;
    Slider slider_contrast_;
    Slider slider_saturation_;
    Slider slider_warmth_;
    Button btn_auto_enhance_;
    Button btn_edit_more_;
    Button btn_crop_;
    Button btn_crop_aspect_;
    Button btn_compare_;
    Button btn_save_copy_;

    // Next-level PhotoEngine "More v" dropdown widgets
    bool edit_more_open_ = false;
    Rect edit_more_rect_{};
    Slider slider_exposure_;
    Slider slider_shadows_;
    Slider slider_highlights_;
    Slider slider_sharpen_;
    Slider slider_vignette_;
    Slider slider_straighten_;
    Button btn_preset_[6];
    Button btn_rot_ccw_;
    Button btn_rot_cw_;
    Button btn_flip_h_;
    Button btn_undo_;
    Button btn_redo_;
    Button btn_reset_edit_;

    // Gallery batch-select & filter bar widgets
    Button btn_sel_copy_;
    Button btn_sel_move_;
    Button btn_sel_fav_;
    Button btn_sel_trash_;
    bool filter_open_ = false;
    std::string filter_query_;
    GalleryFilterKind filter_kind_ = GalleryFilterKind::All;
    size_t filter_shown_ = 0;
    size_t filter_total_ = 0;
    Rect filter_box_rect_{};
    Button btn_filter_clear_;
    Button btn_filter_kind_[4];

    // Strip / comic reader widgets
    bool gallery_has_images_ = false;
    bool has_prev_chapter_ = false;
    bool has_next_chapter_ = false;
    StripDirection reader_direction_ = StripDirection::Vertical;
    int reader_page_margin_ = 4;
    Button btn_prev_chapter_;
    Button btn_next_chapter_;
    Button btn_reader_flow_;
    Button btn_reader_margin_;
    Slider slider_reader_zoom_;
    Button btn_dim_minus_;
    Button btn_dim_plus_;

    // Root switcher dropdown & item right-click context menu (with numeric scan-depth input 0..10)
    static constexpr int kMinScanDepth = 0;
    static constexpr int kMaxScanDepth = 10;
    RootDropdownState root_dropdown_;
    Rect dropdown_rect_{};
    RootContextState root_ctx_;
    Rect root_ctx_rect_{};
    Rect root_ctx_depth_row_rect_{};
    Rect root_ctx_minus_rect_{};
    Rect root_ctx_val_rect_{};
    Rect root_ctx_plus_rect_{};
    Rect root_ctx_item_rect_{};

    // Hamburger menu popover + Language & Comic/Scroll sub-menus
    bool remember_light_level_ = false;
    bool file_manager_mode_ = false;
    bool frameless_tiles_ = false;
    bool manga_rtl_ = false;
    bool reverse_scroll_ = false;
    bool reverse_zoom_ = false;
    float touch_momentum_ = 1.5f;
    float gallery_touchpad_speed_ = 0.2f;
    float gallery_wheel_speed_ = 1.4f;
    float comic_touchpad_speed_ = 0.3f;
    float comic_wheel_speed_ = 1.5f;
    float touchpad_accel_ = 0.6f;
    HamburgerMenuState hamburger_;
    Rect menu_rect_{};
    LangSubmenuState lang_submenu_;
    Rect lang_submenu_rect_{};
    ReaderSubmenuState reader_submenu_;
    Rect reader_submenu_rect_{};

    // Import options dropdown
    ImportOptsState import_opts_;
    Rect import_opts_rect_{};
    Rect imp_dest_btn_rect_{};
    Rect imp_sub_toggle_rect_{};
    Rect imp_naming_rects_[3]{};

    // Composite widget groups (populated in TopBar::TopBar)
    WidgetGroup mode_widgets_;
    WidgetGroup main_bar_widgets_;
    WidgetGroup edit_bar_widgets_;
    WidgetGroup edit_more_widgets_;
    WidgetGroup filter_widgets_;
    WidgetGroup bar_event_widgets_;
    WidgetGroup all_widgets_;
};

} // namespace kujira
