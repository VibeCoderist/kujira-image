#pragma once

#include "core/AsyncJob.hpp"
#include "core/ThreadPool.hpp"
#include "core/Types.hpp"
#include "media/Exif.hpp"
#include "media/ImageOps.hpp"
#include "media/PhotoEngine.hpp"
#include "ui/MenuModel.hpp"
#include "ui/TouchTracker.hpp"
#include "ui/VectorIcons.hpp"
#include "views/View.hpp"

#include <SDL2/SDL.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace kujira {

class FontManager;
class ThumbCache;
struct ThemePalette;

enum class CropAspect {
    Free,
    Square1x1,
    Photo4x3,
    Wide16x9,
};

enum class LightboxContextAction {
    ToggleFavorite,
    ToggleEdit,
    ToggleInfo,
    RotateCW,
    CopyImage,
    SaveEmailCopy,
    PrintImage,
    SetWallpaper,
    RevealInFolder,
    TrashImage,
};

struct LightboxViewCallbacks {
    std::function<void()> on_changed;
    std::function<void(const std::filesystem::path&)> on_reveal_folder;
    std::function<void(LightboxContextAction)> on_context_action;
};

class LightboxView : public View {
public:
    // Animated-image decode policy: a hard frame-count cap plus a total-pixel budget,
    // so a 240-frame high-resolution GIF/WebP cannot grow unbounded (~4 bytes/pixel).
    static constexpr int kAnimMaxFrames = 240;
    static constexpr uint64_t kAnimPixelBudget = 150ULL * 1000ULL * 1000ULL;

    // How many frames of a uniform-size animation to decode: the smaller of the frame
    // cap and the pixel budget (always at least one frame when any fit).
    static int anim_frames_within_budget(int total_frames, uint64_t frame_pixels);

    LightboxView();
    ~LightboxView();

    LightboxView(const LightboxView&) = delete;
    LightboxView& operator=(const LightboxView&) = delete;

    void open(std::vector<MediaKey> images, size_t start_index);
    void close();
    void shutdown();

    bool next_image(bool wrap = false);
    bool prev_image();
    bool remove_current_image(); // Called after moving current image to Trash
    bool sync_image_list(std::vector<MediaKey> updated); // Updates list in-place on external add/restore/delete
    size_t current_index() const noexcept { return index_; }
    size_t image_count() const noexcept { return images_.size(); }
    const MediaKey* current_media() const noexcept;
    const ExifInfo& current_exif() const noexcept { return current_exif_; }
    std::string current_title() const;
    std::string current_subtitle() const;

    void reset_zoom();
    double zoom() const noexcept { return zoom_; }
    double pan_x() const noexcept { return pan_x_; }
    double pan_y() const noexcept { return pan_y_; }
    void rotate_cw();
    void rotate_ccw();
    void flip_h();

    // Edit, PhotoEngine & Crop controls
    void set_edit_mode(bool enabled);
    bool edit_mode() const noexcept { return edit_mode_; }
    void set_edit_params(const EditParams& params, bool push_history = false);
    const EditParams& edit_params() const noexcept { return edit_params_; }
    void commit_edit_history();
    bool undo_edit();
    bool redo_edit();
    bool can_undo() const noexcept { return history_.can_undo(); }
    bool can_redo() const noexcept { return history_.can_redo(); }
    void apply_auto_enhance();
    void set_preset(PhotoPreset preset);
    void set_compare_original(bool compare) noexcept { compare_original_ = compare; }
    bool compare_original() const noexcept { return compare_original_; }
    void reset_edits();

    void set_crop_mode(bool enabled);
    bool crop_mode() const noexcept { return crop_mode_; }
    void cycle_crop_aspect();
    std::string crop_aspect_label() const;

    // Slideshow & Photo Info
    void set_slideshow(bool active, double interval_sec = 5.0);
    bool slideshow_active() const noexcept { return slideshow_active_; }
    void set_slideshow_interval(double sec) noexcept { slideshow_interval_ = sec; }
    void toggle_info() noexcept { info_open_ = !info_open_; }
    void set_info_open(bool open) noexcept { info_open_ = open; }
    bool info_open() const noexcept { return info_open_; }

    // Applies edits at full resolution and saves a non-destructive copy.
    std::filesystem::path save_edited_copy();

    // Saves a lightweight resized JPEG copy (default max 1920px, q=85) ready for email/sharing.
    std::filesystem::path save_email_copy(int max_dim = 1920);

    // Hides overlay chrome (prev/next edge arrows) during fullscreen slideshow auto-hide.
    void set_chrome_hidden(bool hidden) noexcept { chrome_hidden_ = hidden; }
    void set_scroll_options(bool reverse_scroll, bool reverse_zoom) noexcept {
        reverse_scroll_ = reverse_scroll;
        reverse_zoom_ = reverse_zoom;
    }

    void set_callbacks(LightboxViewCallbacks cb) { callbacks_ = std::move(cb); }
    void set_favorite_active(bool fav) noexcept { is_favorite_ = fav; }
    bool has_context_menu() const noexcept { return ctx_open_; }
    void close_context_menu() noexcept {
        ctx_open_ = false;
        ctx_hover_ = -1;
        ctx_pressed_ = -1;
    }

    // Keyboard navigation of the open context menu: Down/Up walk every row,
    // Return activates, Escape closes. Returns true when the key was consumed.
    bool handle_context_menu_key(const SDL_Event& e);
    int context_menu_hover() const noexcept { return ctx_hover_; }

    bool handle_event(const SDL_Event& e, const Rect& viewport) override;
    bool update(double dt_seconds, SDL_Renderer* r);
    bool is_animating() const noexcept override {
        return fade_texture_ != nullptr ||
               (anim_surfaces_.size() > 1 && !edit_mode_ && !compare_original_);
    }
    bool slideshow_waiting() const noexcept {
        return slideshow_active_ && !slideshow_paused_ && images_.size() > 1;
    }
    bool is_loading() const noexcept { return active_load_ != nullptr; }
    bool wants_hand_cursor() const noexcept override;

    void render(SDL_Renderer* r,
                const Rect& viewport,
                const ThemePalette& theme,
                FontManager& fonts,
                ThumbCache& thumbs);

private:
    // Event-handler domains (dispatched by LightboxView::handle_event in order).
    bool handle_context_menu_input(const SDL_Event& e, const Rect& viewport);
    bool handle_info_panel_input(const SDL_Event& e, const Rect& viewport);
    bool handle_crop_input(const SDL_Event& e, const Rect& viewport);
    bool handle_scroll_touch_input(const SDL_Event& e, const Rect& viewport);
    bool handle_button_input(const SDL_Event& e, const Rect& viewport);
    bool handle_key_input(const SDL_Event& e, const Rect& viewport);

    // Render-domain helpers (dispatched by LightboxView::render in draw order)
    void render_image_pass(SDL_Renderer* r, const Rect& viewport, const ThemePalette& theme,
                           FontManager& fonts, SDL_Texture* tex, int iw, int ih);
    void render_edge_nav(SDL_Renderer* r, const Rect& viewport, const ThemePalette& theme);
    void render_info_popover(SDL_Renderer* r, const Rect& viewport, const ThemePalette& theme,
                             FontManager& fonts);
    void render_context_menu(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts);

    enum class CropHandle {
        None,
        TopLeft,
        TopRight,
        BottomLeft,
        BottomRight,
        Move,
    };

    void start_async_load(bool keep_crossfade = false);
    void rebuild_preview_texture(SDL_Renderer* r);
    void zoom_at(double new_zoom, int screen_x, int screen_y, const Rect& viewport);
    Rect compute_image_screen_rect(const Rect& viewport) const noexcept;
    Rect compute_crop_screen_rect(const Rect& img_rect) const noexcept;
    CropHandle hit_test_crop(int mx, int my, const Rect& img_rect) const noexcept;
    void enforce_crop_aspect(CropHandle anchor);
    void destroy_textures(bool keep_fade = false);
    void reset_current_exif();
    void open_context_menu(int mx, int my, const Rect& viewport);
    void activate_context_row(int hit);

    std::vector<MediaKey> images_;
    size_t index_ = 0;

    // Full-resolution image loaded asynchronously
    SurfacePtr full_surface_;
    SurfacePtr preview_base_; // Downscaled working copy (~1440px) for instant filter preview
    SDL_Texture* display_texture_ = nullptr;
    SDL_Texture* original_texture_ = nullptr; // Used for instant Compare Original
    int tex_w_ = 0;
    int tex_h_ = 0;

    // Animated GIF / WebP playback frames (lazily uploaded to GPU textures)
    std::vector<SurfacePtr> anim_surfaces_;
    std::vector<int> anim_delays_ms_;
    std::vector<SDL_Texture*> anim_textures_;
    size_t anim_frame_idx_ = 0;
    double anim_accum_ms_ = 0.0;

    // Crossfade transition texture for Slideshow
    SDL_Texture* fade_texture_ = nullptr;
    int fade_w_ = 0;
    int fade_h_ = 0;
    double fade_alpha_ = 0.0;

    // EXIF metadata for Photo Info popover
    ExifInfo current_exif_{};
    bool info_open_ = false;
    Rect info_reveal_rect_{};
    bool hover_info_reveal_ = false;

    // Slideshow state (real steady_clock wall time so interval is always exact)
    bool slideshow_active_ = false;
    bool slideshow_paused_ = false;
    bool chrome_hidden_ = false;
    bool reverse_scroll_ = false;
    bool reverse_zoom_ = false;
    double slideshow_interval_ = 5.0;
    std::chrono::steady_clock::time_point slideshow_slide_start_{};
    bool slideshow_timer_armed_ = false;

    // Async loader job (non-blocking: rapid navigation never stalls on .join())
    struct LoadJob : AsyncJob {
        SurfacePtr surface;
        std::vector<SurfacePtr> anim_frames;
        std::vector<int> anim_delays_ms;
        ExifInfo exif; // parsed on the worker so navigation never blocks on disk reads
    };
    std::shared_ptr<LoadJob> active_load_;
    bool load_failed_ = false;

    // Zoom & pan state
    double zoom_ = 1.0;
    double pan_x_ = 0.0;
    double pan_y_ = 0.0;
    bool panning_ = false;
    int pan_last_x_ = 0;
    int pan_last_y_ = 0;
    TouchTracker touch_tracker_;
    bool touch_swipe_active_ = false;
    double touch_swipe_dx_ = 0.0;
    double touch_swipe_dy_ = 0.0;
    uint32_t touch_swipe_start_ms_ = 0;

    // Explicit double-click state (avoids SDL2 cumulative clicks==3 single-click zoom bug)
    bool has_last_click_ = false;
    uint32_t last_click_ticks_ = 0;
    int last_click_x_ = 0;
    int last_click_y_ = 0;

    // Hover navigation chevrons
    Rect prev_btn_rect_{};
    Rect next_btn_rect_{};
    bool hover_prev_ = false;
    bool hover_next_ = false;

    // Edit & crop state
    bool edit_mode_ = false;
    bool crop_mode_ = false;
    bool compare_original_ = false;
    CropAspect crop_aspect_ = CropAspect::Free;
    EditParams edit_params_{};
    photo_engine::EditHistory history_;
    bool preview_dirty_ = false;
    CropHandle active_crop_handle_ = CropHandle::None;
    CropHandle hover_crop_handle_ = CropHandle::None;
    int crop_drag_start_x_ = 0;
    int crop_drag_start_y_ = 0;
    float crop_start_x0_ = 0.0f;
    float crop_start_y0_ = 0.0f;
    float crop_start_x1_ = 1.0f;
    float crop_start_y1_ = 1.0f;

    LightboxViewCallbacks callbacks_;

    // Right-click context menu state
    bool is_favorite_ = false;
    bool ctx_open_ = false;
    Rect ctx_rect_{};
    std::vector<MenuItemRow> ctx_rows_;
    int ctx_hover_ = -1;
    int ctx_pressed_ = -1;

    // Declared LAST so the loader worker always joins before mutex/state members destroy.
    ThreadPool loader_pool_{1};
};

} // namespace kujira
