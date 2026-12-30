#pragma once

#include "core/ThreadPool.hpp"
#include "ui/AutoScrollState.hpp"
#include "core/Types.hpp"
#include "media/ImageOps.hpp"
#include "ui/ScrollBar.hpp"
#include "ui/TouchTracker.hpp"
#include "views/View.hpp"

#include <SDL2/SDL.h>

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace kujira {

inline constexpr int kScrollBarThicknessStrip = 14; // px reserved for the reader's scrollbar

class FontManager;
struct ThemePalette;

// Continuous vertical comic / manga reader preserving gimage.c's ergonomics
// (natural ordering, smooth wheel & touch scrolling, zoom, dimmer overlay)
// upgraded with windowed asynchronous page decoding and viewport-anchored zooming.
struct StripReaderCallbacks {
    std::function<void(float new_zoom)> on_zoom_changed;
    std::function<void(int new_dimmer)> on_dimmer_changed;
};

class StripReaderView : public View {
public:
    StripReaderView();
    ~StripReaderView();

    StripReaderView(const StripReaderView&) = delete;
    StripReaderView& operator=(const StripReaderView&) = delete;

    void open(std::string title,
              std::vector<MediaKey> pages,
              float initial_zoom = 1.0f,
              int initial_dimmer = 0,
              StripDirection initial_direction = StripDirection::Vertical,
              int initial_page_margin = 4);
    void close();
    void shutdown();

    const std::string& title() const noexcept { return title_; }
    size_t page_count() const noexcept { return pages_.size(); }
    int current_page_one_based() const noexcept { return current_page_ + 1; }
    std::string page_subtitle() const;

    void set_direction(StripDirection dir);
    StripDirection direction() const noexcept { return direction_; }
    bool is_horizontal() const noexcept {
        return direction_ == StripDirection::Horizontal ||
               direction_ == StripDirection::HorizontalRTL;
    }

    void set_page_margin(int margin_px);
    int page_margin() const noexcept { return page_margin_; }
    void set_scroll_options(bool reverse_scroll,
                            bool reverse_zoom,
                            float touch_momentum = 1.5f,
                            float wheel_speed = 1.5f,
                            float touchpad_speed = 0.3f,
                            float touchpad_accel = 0.6f) noexcept {
        reverse_scroll_ = reverse_scroll;
        reverse_zoom_ = reverse_zoom;
        touch_momentum_ = std::clamp(touch_momentum, 0.0f, 3.0f);
        wheel_speed_ = std::clamp(wheel_speed, 0.2f, 3.0f);
        touchpad_speed_ = std::clamp(touchpad_speed, 0.1f, 3.0f);
        touchpad_accel_ = std::clamp(touchpad_accel, 0.0f, 10.0f);
    }
    void jump_to_page(int zero_based_page);

    // Anchored zoom: keeps the current image/panel pinned at anchor_pos_in_vp
    // (Y in Vertical mode, X in Horizontal mode; viewport center if < 0).
    void set_zoom(float z, const Rect& viewport, double anchor_pos_in_vp = -1.0, bool notify = false);
    void set_zoom(float z);
    float zoom() const noexcept { return static_cast<float>(zoom_); }

    void set_dimmer(int alpha, bool notify = false) noexcept;
    void adjust_dimmer(int delta) noexcept;
    int dimmer_alpha() const noexcept { return dimmer_alpha_; }

    void set_callbacks(StripReaderCallbacks cb) { callbacks_ = std::move(cb); }

    bool handle_event(const SDL_Event& e, const Rect& viewport) override;
    bool update(double dt_seconds, const Rect& viewport, SDL_Renderer* r);
    bool is_animating() const noexcept override {
        return wheel_smooth_active_ || std::abs(scroll_vel_) > 0.5 || autoscroll_.active;
    }
    bool is_autoscrolling() const noexcept { return autoscroll_.active; }
    void cancel_autoscroll() noexcept { autoscroll_.active = false; }
    bool has_pending_pages() const;
    // Incremental window bookkeeping (main-thread only) — also used by tests to
    // assert the 1000-page windowed mode stays bounded without per-frame sweeps.
    int queued_count() const noexcept { return queued_count_; }
    int live_texture_count() const noexcept { return live_textures_; }
    bool wants_hand_cursor() const noexcept override;

    void render(SDL_Renderer* r,
                const Rect& viewport,
                const ThemePalette& theme,
                FontManager& fonts);

private:
    // Event-handler domains (dispatched by StripReaderView::handle_event in order).
    bool handle_chrome_input(const SDL_Event& e, const Rect& viewport);
    bool handle_wheel_pan_input(const SDL_Event& e, const Rect& viewport);
    bool handle_touch_input(const SDL_Event& e, const Rect& viewport);
    bool handle_key_input(const SDL_Event& e, const Rect& viewport);

    struct PageSlot {
        MediaKey key;
        SDL_Texture* texture = nullptr;
        int w = 900;
        int h = 1350;
        bool has_real_dims = false;
        bool queued = false;
        bool failed = false;
    };

    struct DecodedPage {
        size_t index = 0;
        uint64_t session = 0;
        SurfacePtr surface;
    };

    double base_page_width(const Rect& viewport) const noexcept;
    double base_page_height(const Rect& viewport) const noexcept;
    double page_height_at(size_t index, const Rect& viewport, double z) const noexcept;
    double page_width_at(size_t index, const Rect& viewport, double z) const noexcept;
    double page_top_at(size_t index, const Rect& viewport, double z) const noexcept;
    double page_left_at(size_t index, const Rect& viewport, double z) const noexcept;
    // Axis-generic accessors: extent of a page along the scroll axis and its origin there.
    double page_extent_at(size_t index, const Rect& viewport, double z) const noexcept {
        return is_horizontal() ? page_width_at(index, viewport, z)
                               : page_height_at(index, viewport, z);
    }
    double page_origin_at(size_t index, const Rect& viewport, double z) const noexcept {
        return is_horizontal() ? page_left_at(index, viewport, z)
                               : page_top_at(index, viewport, z);
    }
    double compute_total_height(const Rect& viewport) const noexcept;
    double compute_total_width(const Rect& viewport) const noexcept;
    void sync_scrollbar(const Rect& viewport, double pos, double total);
    void ensure_totals(const Rect& viewport) const noexcept;
    void sync_viewport(const Rect& viewport) noexcept;
    void clamp_scroll(const Rect& viewport) noexcept;
    int pump_decoded_pages(SDL_Renderer* r, const Rect& viewport);

    std::string title_;
    std::vector<PageSlot> pages_;

    // Windowed-loading bookkeeping: no per-frame O(pages) sweeps.
    int queued_count_ = 0;       // slots with a decode request in flight
    int live_textures_ = 0;      // slots currently owning an SDL_Texture
    std::set<size_t> live_tex_set_; // live-slot indices, for O(log n) eviction picks
    uint64_t layout_version_ = 0;   // bumped when page dims change (uploads/open/close)

    // Cached strip totals (valid while viewport base size, zoom, margin & layout_version match)
    mutable bool totals_valid_ = false;
    mutable double totals_bw_ = -1.0;
    mutable double totals_bh_ = -1.0;
    mutable double totals_zoom_ = -1.0;
    mutable double totals_margin_ = -1.0;
    mutable uint64_t totals_version_ = ~0ull;
    mutable double total_h_cache_ = 0.0;
    mutable double total_w_cache_ = 0.0;

    mutable std::mutex mutex_;
    std::deque<DecodedPage> ready_;
    std::atomic<uint64_t> session_id_{1};

    StripDirection direction_ = StripDirection::Vertical;
    int page_margin_ = 4;
    double scroll_x_ = 0.0;
    double scroll_y_ = 0.0;
    double scroll_vel_ = 0.0;
    bool wheel_smooth_active_ = false;
    double wheel_target_ = 0.0;
    double wheel_omega_ = 18.0;
    double zoom_ = 1.0;
    int dimmer_alpha_ = 0; // 0 = bright (no dimming), up to 210
    int current_page_ = 0;
    int last_first_vis_ = 0;
    int last_last_vis_ = 0;
    bool reverse_scroll_ = false;
    bool reverse_zoom_ = false;
    float touch_momentum_ = 1.5f;
    float wheel_speed_ = 1.5f;
    float touchpad_speed_ = 0.3f;
    float touchpad_accel_ = 0.6f;
    uint32_t tp_wheel_last_ms_ = 0;
    double tp_wheel_vel_ema_ = 0.0;
    bool touch_coasting_ = false;
    TouchTracker touch_tracker_;
    double touch_vel_ema_ = 0.0;
    uint32_t touch_last_ms_ = 0;
    bool pan_dragging_ = false;
    bool pan_drag_from_touch_ = false;
    int pan_last_x_ = 0;
    int pan_last_y_ = 0;
    AutoScrollState autoscroll_;  // shared drag-to-scroll state
    Rect last_viewport_{0, 54, 1280, 786};
    bool has_layout_viewport_ = false;
    ScrollBar scrollbar_;

    StripReaderCallbacks callbacks_;

    // Declared LAST so worker threads always stop & join before mutex_/ready_ destroy!
    ThreadPool pool_;
};

} // namespace kujira
