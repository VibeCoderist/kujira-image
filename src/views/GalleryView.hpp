#pragma once

#include "core/Types.hpp"
#include "ui/AutoScrollState.hpp"
#include "ui/MenuModel.hpp"
#include "ui/ScrollBar.hpp"
#include "ui/TouchTracker.hpp"
#include "ui/VectorIcons.hpp"
#include "views/View.hpp"

#include <SDL2/SDL.h>

#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace kujira {

inline constexpr int kScrollBarThicknessGallery = 16; // px reserved for the gallery's scrollbar

class FontManager;
class ThumbCache;
struct ThemePalette;

enum class GalleryContextAction {
    Open,
    ReadAsComic,
    ToggleFavorite,
    SelectItem,
    Rename,
    CopyTo,
    MoveTo,
    RevealInFolder,
    TrashItem,
};

struct GalleryViewCallbacks {
    std::function<void(size_t index, const GalleryItem& item)> on_activate;
    std::function<void(int new_tile_size)> on_tile_size_changed;
    std::function<void(size_t index, const GalleryItem& item)> on_toggle_favorite;
    std::function<void(int selected_count)> on_selection_changed;
    std::function<void(size_t index, bool shift_range)> on_quick_select;
    std::function<void()> on_ensure_select_mode;
    std::function<void(size_t index, const GalleryItem& item, GalleryContextAction action)>
        on_context_action;
};

class GalleryView : public View {
public:
    GalleryView();

    void set_items(std::vector<GalleryItem> items, bool reset_scroll = true);
    void append_items(std::vector<GalleryItem> batch);
    void replace_items_preserving_selection(std::vector<GalleryItem> sorted_items);
    const std::vector<GalleryItem>& items() const noexcept { return items_; }
    std::vector<GalleryItem>& mutable_items() noexcept { return items_; }
    bool has_displayable_images() const noexcept { return has_displayable_images_; }
    bool is_scrollbar_dragging() const noexcept { return scrollbar_.dragging(); }
    bool is_scroll_settling() const noexcept { return scroll_settle_sec_ < kScrollSettleDelaySec; }

    void set_group_by_date(bool group) noexcept {
        if (group_by_date_ != group) {
            group_by_date_ = group;
            layout_dirty_ = true;
        }
    }
    bool group_by_date() const noexcept { return group_by_date_; }

    void set_use_item_sections(bool enabled) noexcept {
        if (use_item_sections_ != enabled) {
            use_item_sections_ = enabled;
            layout_dirty_ = true;
        }
    }
    bool use_item_sections() const noexcept { return use_item_sections_; }

    void toggle_section_collapsed(const std::string& header);
    bool is_section_collapsed(const std::string& header) const;
    void clear_collapsed_sections();
    void invalidate_layout() noexcept { layout_dirty_ = true; }

    // File-manager / compact 64x64 icon mode with mouse rectangle (marquee) selection
    void set_file_manager_mode(bool enabled) noexcept;
    bool file_manager_mode() const noexcept { return file_manager_mode_; }
    bool is_marquee_selecting() const noexcept { return marquee_active_; }
    void toggle_section_selection(size_t section_index);

    // Selection / Import & Gallery Multi-Select mode (reuses gallery grid with tick badges)
    void set_selection_mode(bool enabled, bool auto_select_new = true);
    bool selection_mode() const noexcept { return selection_mode_; }
    void set_import_device_hint(bool is_device) noexcept { import_device_hint_ = is_device; }
    void select_new_only();
    void select_all();
    void select_none();
    void toggle_selection(size_t index);
    void select_range_to(size_t index);
    void set_selection_anchor(int idx) noexcept { last_selected_index_ = idx; }
    const std::vector<bool>& selected_flags() const noexcept { return selected_; }
    int selected_count() const noexcept;
    int hovered_index() const noexcept { return hovered_index_; }
    void set_context_menu_enabled(bool enabled) noexcept {
        context_menu_enabled_ = enabled;
        if (!enabled) close_context_menu();
    }
    bool has_context_menu() const noexcept { return ctx_open_; }
    void close_context_menu() noexcept {
        ctx_open_ = false;
        ctx_hover_ = -1;
        ctx_pressed_ = -1;
        ctx_item_index_ = -1;
    }

    // Keyboard navigation of the open context menu: Down/Up walk every row,
    // Return activates, Escape closes. Returns true when the key was consumed.
    bool handle_context_menu_key(const SDL_Event& e);
    int context_menu_hover() const noexcept { return ctx_hover_; }

    void set_tile_size(int px, int viewport_w, int viewport_h, double anchor_y_in_vp = 0.0);
    int tile_size() const noexcept { return tile_size_; }
    void set_frameless_tiles(bool frameless) noexcept {
        if (frameless_tiles_ != frameless) {
            frameless_tiles_ = frameless;
            layout_dirty_ = true;
        }
    }
    bool frameless_tiles() const noexcept { return frameless_tiles_; }
    void set_scroll_options(bool reverse_scroll,
                            bool reverse_zoom,
                            float touch_momentum = 1.5f,
                            float wheel_speed = 1.4f,
                            float touchpad_speed = 0.2f,
                            float touchpad_accel = 0.6f) noexcept {
        reverse_scroll_ = reverse_scroll;
        reverse_zoom_ = reverse_zoom;
        touch_momentum_ = std::clamp(touch_momentum, 0.0f, 3.0f);
        wheel_speed_ = std::clamp(wheel_speed, 0.2f, 3.0f);
        touchpad_speed_ = std::clamp(touchpad_speed, 0.1f, 3.0f);
        touchpad_accel_ = std::clamp(touchpad_accel, 0.0f, 10.0f);
    }

    void set_callbacks(GalleryViewCallbacks cb) { callbacks_ = std::move(cb); }

    double scroll_y() const noexcept { return scroll_y_; }
    void set_scroll_y(double y) noexcept;

    bool handle_event(const SDL_Event& e, const Rect& viewport) override;
    bool update(double dt_seconds, const Rect& viewport);
    bool is_animating() const noexcept override {
        return wheel_smooth_active_ || std::abs(scroll_vel_) > 0.5 ||
               autoscroll_.active || marquee_active_;
    }
    bool is_autoscrolling() const noexcept { return autoscroll_.active; }
    void cancel_autoscroll() noexcept { autoscroll_.active = false; }
    bool wants_hand_cursor() const noexcept override;

    void render(SDL_Renderer* r,
                const Rect& viewport,
                const ThemePalette& theme,
                FontManager& fonts,
                ThumbCache& thumbs);


private:
    // Event-handler domains (dispatched by GalleryView::handle_event in order).
    bool handle_context_menu_input(const SDL_Event& e, const Rect& viewport);
    bool handle_autoscroll_input(const SDL_Event& e, const Rect& viewport);
    bool handle_middle_button_input(const SDL_Event& e, const Rect& viewport);
    bool handle_scroll_wheel_touch_input(const SDL_Event& e, const Rect& viewport);
    bool handle_pointer_motion_input(const SDL_Event& e, const Rect& viewport);
    bool handle_left_button_input(const SDL_Event& e, const Rect& viewport);
    bool handle_key_input(const SDL_Event& e, const Rect& viewport);
    void clear_pointer_highlights();

    struct Section {
        std::string header; // Empty when not grouped
        size_t start_index = 0;
        size_t count = 0;
        int y_header = 0;   // Document Y of header
        int y_grid = 0;     // Document Y of first tile row
        int rows = 0;
        bool collapsed = false;
    };

    struct GridLayout {
        int cols = 1;
        int cell_w = 200;
        int media_h = 180;
        int caption_h = 28;
        int cell_h = 208;
        int gap = 14;
        int pad_x = 18;
        int pad_y = 16;
        int header_h = 34;
        int scrollbar_w = kScrollBarThicknessGallery;
        double content_h = 0.0;
        std::vector<Section> sections;
    };

    const GridLayout& ensure_layout(const Rect& viewport) const;
    Rect item_card_rect(size_t idx, const GridLayout& gl, const Rect& viewport) const noexcept;
    Rect heart_rect_for_card(const Rect& card) const noexcept;
    Rect section_select_pill_rect(const Section& sec, const GridLayout& gl, const Rect& viewport) const noexcept;
    int hit_test_header(int mx, int my, const Rect& viewport, bool* hit_select_pill = nullptr) const;
    int hit_test_item(int mx, int my, const Rect& viewport, bool* hit_heart = nullptr) const;
    bool is_item_selectable(size_t idx) const noexcept;

    // Render-domain helpers (dispatched by GalleryView::render in draw order)
    void draw_empty_screen(SDL_Renderer* r, const Rect& viewport, const ThemePalette& theme, FontManager& fonts);
    void draw_section_header(SDL_Renderer* r, const Section& sec, size_t sidx, const GridLayout& gl, const Rect& viewport, const ThemePalette& theme, FontManager& fonts);
    void draw_card(SDL_Renderer* r, const Rect& viewport, const GridLayout& gl, const ThemePalette& theme, FontManager& fonts, ThumbCache& thumbs, size_t idx, const GalleryItem& item, int col, double yf, int priority, bool fast_scrolling);
    void draw_marquee_overlay(SDL_Renderer* r, const Rect& viewport, const GridLayout& gl, const ThemePalette& theme);
    void draw_fm_tooltip(SDL_Renderer* r, const Rect& viewport, const GridLayout& gl, const ThemePalette& theme, FontManager& fonts);
    void draw_scrub_pill(SDL_Renderer* r, const Rect& viewport, const GridLayout& gl, const ThemePalette& theme, FontManager& fonts, int row_step);
    void draw_context_menu(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts);
    void apply_marquee_selection(const Rect& viewport);
    void cancel_marquee() noexcept;
    void clamp_scroll(const Rect& viewport);
    void open_context_menu(size_t item_idx, int mx, int my, const Rect& viewport);
    void activate_context_row(int hit);

    std::vector<GalleryItem> items_;
    std::vector<int32_t> item_month_keys_; // Precomputed (year*12 + month) for O(N) fast grouping
    bool has_displayable_images_ = false;   // Any non-archive media item present (TopBar state)
    void refresh_has_displayable_images();  // Recomputes has_displayable_images_ from items_
    std::vector<bool> selected_;
    std::unordered_set<std::string> collapsed_sections_;
    bool group_by_date_ = false;
    bool use_item_sections_ = false;
    bool selection_mode_ = false;
    bool import_device_hint_ = false;
    enum class StreamSelectionPolicy { NewOnly, All, None };
    StreamSelectionPolicy stream_sel_policy_ = StreamSelectionPolicy::NewOnly;
    bool frameless_tiles_ = false;
    bool file_manager_mode_ = false;

    // File-manager rectangle (marquee) selection state (anchor stored in document Y for edge autoscroll)
    enum class MarqueeMode { Replace, Add, Toggle };
    bool marquee_armed_ = false;
    bool marquee_active_ = false;
    MarqueeMode marquee_mode_ = MarqueeMode::Replace;
    int marquee_start_x_ = 0;
    double marquee_start_doc_y_ = 0.0;
    int marquee_cur_x_ = 0;
    int marquee_cur_y_ = 0;
    std::vector<bool> marquee_base_selected_;
    int last_fm_click_index_ = -1;
    bool last_fm_click_prev_sel_ = false;
    uint32_t last_fm_click_ms_ = 0;

    mutable GridLayout cached_layout_{};
    mutable int cached_layout_w_ = -1;
    mutable bool layout_dirty_ = true;

    static constexpr double kScrollSettleDelaySec = 0.12;
    static constexpr double kFastScrollSpeedPxPerSec = 1100.0;
    static constexpr double kFastScrollJumpPx = 96.0;

    int tile_size_ = 220;
    double tile_size_f_ = 220.0;
    double scroll_y_ = 0.0;
    double last_frame_scroll_y_ = 0.0;
    double last_thumb_scroll_y_ = 0.0;
    double scroll_vel_ = 0.0;
    bool wheel_smooth_active_ = false;
    double wheel_target_y_ = 0.0;
    double wheel_omega_ = 18.0;
    double pan_vel_y_ = 0.0; // Signed smoothed scroll velocity (px/s) for directional thumb prefetch
    double scroll_settle_sec_ = kScrollSettleDelaySec;
    bool reverse_scroll_ = false;
    bool reverse_zoom_ = false;
    float touch_momentum_ = 1.5f;
    float wheel_speed_ = 1.4f;
    float touchpad_speed_ = 0.2f;
    float touchpad_accel_ = 0.6f;
    uint32_t tp_wheel_last_ms_ = 0;
    double tp_wheel_vel_ema_ = 0.0;
    bool touch_coasting_ = false;
    TouchTracker touch_tracker_;
    bool touch_pinching_ = false;
    uint32_t touch_pinch_end_ms_ = 0;
    bool touch_dragging_ = false;
    double touch_total_move_ = 0.0;
    double touch_vel_ema_ = 0.0;
    uint32_t touch_last_ms_ = 0;
    bool mouse_drag_armed_ = false;
    bool mouse_dragging_ = false;
    int mouse_drag_start_y_ = 0;
    int mouse_drag_last_y_ = 0;
    double mouse_vel_ema_ = 0.0;
    uint32_t mouse_last_ms_ = 0;
    AutoScrollState autoscroll_;  // shared drag-to-scroll state
    int hovered_header_ = -1;
    bool hover_header_select_ = false;
    int pressed_header_ = -1;
    bool pressed_header_select_ = false;
    int hovered_index_ = -1;
    bool hover_heart_ = false;
    int pressed_index_ = -1;
    bool pressed_heart_ = false;
    int last_selected_index_ = -1;
    bool context_menu_enabled_ = true;
    bool ctx_open_ = false;
    int ctx_item_index_ = -1;
    int ctx_hover_ = -1;
    int ctx_pressed_ = -1;
    Rect ctx_rect_{};
    std::vector<MenuItemRow> ctx_rows_;
    ScrollBar scrollbar_;

    GalleryViewCallbacks callbacks_;
};

} // namespace kujira
