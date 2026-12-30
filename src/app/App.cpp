#include "app/App.hpp"
#include "app/EventEffect.hpp"
#include "core/FramePacer.hpp"
#include "core/I18n.hpp"
#include "core/NaturalSort.hpp"
#include "core/Strings.hpp"
#include "core/Utf8.hpp"
#include "core/Version.hpp"
#include "index/LibraryIndex.hpp"
#include "media/Exif.hpp"
#include "platform/Platform.hpp"
#include "ui/CursorPolicy.hpp"
#include "ui/MouseState.hpp"
#include "ui/Theme.hpp"
#include "ui/VectorIcons.hpp"

#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>

namespace kujira {

namespace fs = std::filesystem;

namespace {
// Idle event-wait pacing ladder (milliseconds) for App::run's SDL_WaitEventTimeout:
// hot decode/settle work wakes every 10 ms, IO-bound idle every 50 ms, fully idle every 250 ms.
constexpr int kIdleWaitHotMs = 10;
constexpr int kIdleWaitIoMs = 50;
constexpr int kIdleWaitIdleMs = 250;

// Fullscreen slideshow chrome auto-hide: fade TopBar & cursor after this idle time.
constexpr double kSlideshowChromeHideSec = 2.5;
} // namespace

App::~App() {
    shutdown();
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
    std::vector<fs::path> direct_images;
    std::string cli_open_error;
    nav_.active_root_index_ = settings_.active_root_index;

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
                nav_.active_root_index_ = saved_idx;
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
            nav_.active_root_index_ = static_cast<int>(settings_.indexed_dirs.size()) + temp_idx;
        };

        const bool in_snap = (std::getenv("SNAP") != nullptr && *std::getenv("SNAP") != '\0');
        auto can_read_file = [](const fs::path& fp) {
            std::ifstream f(fp, std::ios::binary);
            return f.is_open();
        };
        auto record_cli_error = [&](const fs::path& bad_p, const std::string& reason) {
            std::fprintf(stderr, "Kujira: cannot access CLI path '%s': %s\n",
                         path_to_utf8(bad_p).c_str(), reason.c_str());
            std::fflush(stderr);
            if (!cli_open_error.empty()) return;
            if (in_snap) {
                cli_open_error = "Snap sandbox blocked " + path_filename_utf8(bad_p) +
                                 " — run: sudo snap connect kujira-image:removable-media (or use + Add Folder)";
            } else {
                cli_open_error = "Could not open " + path_filename_utf8(bad_p) + " (" + reason + ")";
            }
        };

        for (const auto& p : cli_paths) {
            ec.clear();
            if (fs::is_directory(p, ec)) {
                add_cli_dir(p, settings_.default_scan_depth);
            } else if (fs::is_regular_file(p, ec)) {
                if (!can_read_file(p)) {
                    record_cli_error(p, "permission denied");
                    continue;
                }
                if (is_supported_archive_extension(p) && direct_archive.empty()) {
                    std::error_code cec;
                    direct_archive = fs::weakly_canonical(p, cec);
                    if (cec) direct_archive = p;
                    // Opening a single file: list only direct files in its folder when going back
                    add_cli_dir(direct_archive.parent_path(), 0);
                } else if (is_supported_image_extension(p)) {
                    std::error_code cec;
                    fs::path resolved = fs::weakly_canonical(p, cec);
                    if (cec) resolved = p;
                    if (direct_image.empty()) {
                        direct_image = resolved;
                        // Opening an image file: depth 0 so going back never triggers a recursive scan
                        add_cli_dir(direct_image.parent_path(), 0);
                    }
                    direct_images.push_back(std::move(resolved));
                }
            } else if (!p.empty()) {
                std::error_code st_ec;
                (void)fs::status(p, st_ec);
                record_cli_error(p, st_ec ? st_ec.message() : "not accessible");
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
        windowing_.manual_drag = true;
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
            windowing_.vsync = (rinfo.flags & SDL_RENDERER_PRESENTVSYNC) != 0;
        }
    }

    SDL_EventState(SDL_FINGERDOWN, SDL_ENABLE);
    SDL_EventState(SDL_FINGERUP, SDL_ENABLE);
    SDL_EventState(SDL_FINGERMOTION, SDL_ENABLE);
    SDL_EventState(SDL_MULTIGESTURE, SDL_ENABLE);
    platform::init_scroll_source_tracker(window_);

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
                                settings_.touch_momentum, settings_.gallery_wheel_speed,
                                settings_.gallery_touchpad_speed, settings_.touchpad_accel);
    lightbox_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom);
    strip_reader_.set_scroll_options(settings_.reverse_scroll, settings_.reverse_zoom,
                                     settings_.touch_momentum, settings_.comic_wheel_speed,
                                     settings_.comic_touchpad_speed, settings_.touchpad_accel);

    wire_callbacks();

    // Trigger initial async camera / SD device check (never blocks startup)
    // Trigger immediate startup baseline poll so pre-connected devices are recorded right at launch
    device_poll_.seed(2.5);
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
        std::vector<MediaKey> imgs;
        size_t idx = 0;
        if (direct_images.size() > 1) {
            // Multiple image paths passed on CLI (e.g. multi-select open in Thunar/portal)
            imgs.reserve(direct_images.size());
            for (const auto& ip : direct_images) {
                std::error_code fec;
                MediaKey mk;
                mk.file_path = ip;
                mk.mtime = platform::file_mtime_seconds(ip);
                mk.file_size = fs::file_size(ip, fec);
                imgs.push_back(std::move(mk));
            }
        } else {
            imgs = LibraryIndex::list_directory_images(direct_image.parent_path());
            bool found = false;
            std::error_code dec;
            fs::path canon_target = fs::weakly_canonical(direct_image, dec);
            if (dec) canon_target = direct_image;
            for (size_t i = 0; i < imgs.size(); ++i) {
                std::error_code iec;
                fs::path canon_item = fs::weakly_canonical(imgs[i].file_path, iec);
                if (iec) canon_item = imgs[i].file_path;
                if (imgs[i].file_path == direct_image || canon_item == canon_target) {
                    idx = i;
                    found = true;
                    break;
                }
            }
            // Fallback for single-file portal mounts (/run/user/<uid>/doc/<hash>/file.jpg)
            // or non-enumerable parent directories where directory_iterator returns empty.
            if (!found) {
                std::error_code fec;
                MediaKey mk;
                mk.file_path = direct_image;
                mk.mtime = platform::file_mtime_seconds(direct_image);
                mk.file_size = fs::file_size(direct_image, fec);
                imgs.insert(imgs.begin(), std::move(mk));
                idx = 0;
            }
        }
        if (!imgs.empty()) {
            view_state_ = ViewState::Lightbox;
            lightbox_.open(std::move(imgs), idx);
            sync_topbar();
        }
    } else if (!cli_open_error.empty()) {
        show_toast(cli_open_error, 5.0);
    }

    return true;
}

void App::minimize_window() {
    if (window_) SDL_MinimizeWindow(window_);
}

void App::toggle_fullscreen() {
    windowing_.fullscreen = !windowing_.fullscreen;
    SDL_SetWindowFullscreen(window_, windowing_.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    topbar_.set_fullscreen(windowing_.fullscreen);
    slideshow_idle_sec_ = 0.0;
    windowing_.fs_topbar_visible = false;
    fs_topbar_reveal_.clear();
    topbar_.clear_hover();
    if (!windowing_.fullscreen) {
        set_cursor_visible(true);
        slideshow_chrome_hidden_ = false;
        windowing_.maximized = (SDL_GetWindowFlags(window_) & SDL_WINDOW_MAXIMIZED) != 0;
        topbar_.set_maximized(windowing_.maximized);
    }
}

void App::toggle_maximize() {
    if (!window_) return;
    if (windowing_.fullscreen) {
        toggle_fullscreen();
    }
#ifdef _WIN32
    // On Windows (and Wine), size borderless windows directly to the monitor's usable work area
    // so maximizing respects the taskbar and never hits Wine WS_POPUP/ShowWindow deadlocks.
    if (windowing_.maximized) {
        windowing_.maximized = false;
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
            windowing_.maximized = true;
            SDL_SetWindowPosition(window_, usable.x, usable.y);
            SDL_SetWindowSize(window_, usable.w, usable.h);
        } else {
            windowing_.maximized = true;
            SDL_MaximizeWindow(window_);
        }
    }
#else
    if (windowing_.maximized) {
        SDL_RestoreWindow(window_);
        windowing_.maximized = false;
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
        windowing_.maximized = true;
    }
#endif
    topbar_.set_maximized(windowing_.maximized);
    settings_.window_maximized = windowing_.maximized;
    mark_settings_dirty();
}

SDL_HitTestResult SDLCALL App::window_hit_test(SDL_Window* win,
                                               const SDL_Point* area,
                                               void* data) {
    auto* self = static_cast<App*>(data);
    if (!self || !win || !area) return SDL_HITTEST_NORMAL;
    if (self->windowing_.fullscreen || self->topbar_.dropdown_open()) {
        return SDL_HITTEST_NORMAL;
    }

    int w = 0, h = 0;
    SDL_GetWindowSize(win, &w, &h);
    const int x = area->x;
    const int y = area->y;

    if (!self->windowing_.maximized) {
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
    if (!self->windowing_.manual_drag && !self->windowing_.fullscreen && self->is_topbar_shown() &&
        self->topbar_.is_draggable_point(x, y)) {
        return SDL_HITTEST_DRAGGABLE;
    }

    return SDL_HITTEST_NORMAL;
}

void App::mark_settings_dirty() {
    settings_dirty_ = true;
    settings_save_.arm(0.4);
}

void App::persist_settings() const {
    settings_.save(Settings::default_file_path());
}

void App::persist_favorites() const {
    favorites_.save(Favorites::default_file_path());
}

void App::flush_settings_if_due(double dt, bool force) {
    if (!settings_dirty_) return;
    settings_save_.tick_down(dt);
    if (force || settings_save_.remaining <= 0.0) {
        persist_settings();
        settings_dirty_ = false;
        settings_save_.clear();
    }
}

bool App::toast_fading_now() const {
    return toast_.remaining > 0.0 && toast_.remaining <= 0.75;
}

bool App::current_view_animating() {
    View* const view = active_view();
    return view != nullptr && view->is_animating();
}

void App::show_toast(std::string message, double duration_sec) {
    toast_text_ = std::move(message);
    toast_.arm(duration_sec);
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
    EventEffect effect;
    effect.needs_redraw = true;
    bool was_animating = false;

    timing_.target_dt = display_target_dt();
    timing_.vsync_dt = timing_.target_dt;
    double prev_raw_dt = timing_.target_dt;
    timing_.pacer = FramePacer(timing_.target_dt);
    int fast_present_streak = 0;
    bool vsync_broken = !windowing_.vsync;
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
                     ri.name ? ri.name : "?", windowing_.vsync ? 1 : 0, timing_.target_dt * 1000.0);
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

        bool animating = scan_active || gallery_whale_visible || copy_active ||
                         toast_fading_now() || current_view_animating();

        const bool thumbs_ready = (thumbs_ && thumbs_->pending_upload_count() > 0);
        const bool thumbs_busy = (thumbs_ && thumbs_->has_active_work());
        const bool gallery_settling =
            ((view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) &&
             gallery_.is_scroll_settling());
        bool waiting_io = thumbs_busy ||
                          gallery_scan_active ||
                          (active_prethumb_ != nullptr) ||
                          (active_update_check_ != nullptr) ||
                          (toast_.remaining > 0.0) ||
                          gallery_settling ||
                          (windowing_.fullscreen && windowing_.fs_topbar_visible && !is_topbar_pinned_in_fullscreen()) ||
                          (view_state_ == ViewState::Lightbox &&
                           (lightbox_.is_loading() || lightbox_.slideshow_waiting())) ||
                          (view_state_ == ViewState::StripReader && strip_reader_.has_pending_pages());

        // Event-driven sleep when idle: drops CPU usage to ~0% instead of spinning every frame!
        // Never sleep when decoded thumbnails are already sitting in RAM ready to upload.
        SDL_Event first_event{};
        bool have_first_event = false;
        if (!effect.needs_redraw && !animating && !thumbs_ready) {
            throttle_pace_active = false;
            int wait_ms = (thumbs_busy || gallery_settling) ? kIdleWaitHotMs
                                         : (waiting_io ? kIdleWaitIoMs : kIdleWaitIdleMs);
            if (SDL_WaitEventTimeout(&first_event, wait_ms) == 1) {
                have_first_event = true;
                effect.needs_redraw = true;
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
        if (was_animating && windowing_.vsync && !vsync_broken && !timing_.pacer.is_throttled() &&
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
        app_time_sec_ += std::clamp(raw_dt, 0.0, kDtClampMax);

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
        const int top_bar_h = windowing_.fullscreen ? 0 : topbar_.total_height();
        effect.content_vp = Rect{0, top_bar_h, win_w, std::max(1, win_h - top_bar_h)};

        if (have_first_event) {
            process_event(first_event, effect);
        }
        SDL_Event e;
        while (running_ && SDL_PollEvent(&e)) {
            process_event(e, effect);
        }
        if (!running_) break;

        collect_async_results(raw_dt, effect.needs_redraw);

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
                effect.needs_redraw = true;
            }
        }

        if (view_state_ == ViewState::Gallery || view_state_ == ViewState::Import) {
            if (gallery_.update(dt, effect.content_vp)) effect.needs_redraw = true;
        } else if (view_state_ == ViewState::Lightbox) {
            if (lightbox_.update(dt, renderer_)) effect.needs_redraw = true;
        } else if (view_state_ == ViewState::StripReader) {
            if (strip_reader_.update(dt, effect.content_vp, renderer_)) {
                std::string sub = strip_reader_.page_subtitle();
                if (sub != last_strip_subtitle_) {
                    last_strip_subtitle_ = sub;
                    topbar_.set_title(strip_reader_.title(), sub);
                }
                effect.needs_redraw = true;
            }
        }
        auto upd_end = clock::now();

        // Fullscreen slideshow auto-hide: fade out TopBar & cursor after 2.5s idle
        const bool in_fs_slideshow =
            (view_state_ == ViewState::Lightbox && lightbox_.slideshow_active() && windowing_.fullscreen);
        if (in_fs_slideshow && !topbar_.dropdown_open()) {
            slideshow_idle_sec_ += std::clamp(raw_dt, 0.0, kDtClampMax);
            if (!slideshow_chrome_hidden_ && slideshow_idle_sec_ >= kSlideshowChromeHideSec) {
                slideshow_chrome_hidden_ = true;
                set_cursor_visible(false);
                effect.needs_redraw = true;
            }
        } else {
            slideshow_idle_sec_ = 0.0;
            if (slideshow_chrome_hidden_) {
                slideshow_chrome_hidden_ = false;
                set_cursor_visible(true);
                effect.needs_redraw = true;
            }
        }
        lightbox_.set_chrome_hidden(slideshow_chrome_hidden_);

        // Fullscreen TopBar auto-hide: stays hidden until cursor approaches top edge; hides cleanly
        // 0.30s after cursor moves away (unless pinned by a dropdown, search bar, edit studio, or drag).
        if (windowing_.fullscreen && windowing_.fs_topbar_visible) {
            if (is_topbar_pinned_in_fullscreen()) {
                fs_topbar_reveal_.clear();
            } else {
                const MouseState mouse = mouse_state();
                if (mouse.y <= topbar_.total_height() + 18 || (mouse.buttons & SDL_BUTTON_LMASK) != 0) {
                    fs_topbar_reveal_.clear();
                } else if (fs_topbar_reveal_.tick_up(std::clamp(raw_dt, 0.0, kDtClampMax), 0.30)) {
                    windowing_.fs_topbar_visible = false;
                    topbar_.clear_hover();
                    effect.needs_redraw = true;
                }
            }
        }

        // Flush debounced slider/zoom settings writes after brief idle
        flush_settings_if_due(std::clamp(raw_dt, 0.0, kDtClampMax), false);

        if (toast_.remaining > 0.0) {
            const double prev_toast = toast_.remaining;
            toast_.tick_down(std::clamp(raw_dt, 0.0, kDtClampMax));
            // Only force redraws while fading out (<= 0.75s) or on final disappearance
            if (toast_.remaining <= 0.75 || prev_toast <= 0.75) {
                effect.needs_redraw = true;
            }
        }

        // Skip rendering completely when idle — keeps idle CPU at ~0%!
        if (!effect.needs_redraw) {
            timing_.pacer.on_idle(std::clamp(raw_dt, 0.0, kDtClampMax));
            was_animating = false;
            pace_active = false;
            throttle_pace_active = false;
            fast_present_streak = 0;
            steady_dt_count = 0;
            continue;
        }

        const bool show_top = is_topbar_shown();
        const int render_top_h = windowing_.fullscreen ? 0 : topbar_.total_height();
        effect.content_vp = Rect{0, render_top_h, win_w, std::max(1, win_h - render_top_h)};

        // Cursor priority lives in ui::cursor_for (first hit wins): HUD, then
        // the rename dialog, then the top bar, then the active view.
        View* const view = active_view();
        const bool view_hit = view != nullptr && view->wants_hand_cursor();
        const bool hand = ui::cursor_for({frame_stats_hud_.hover(),
                                          rename_open_ && rename_hover_btn_ > 0,
                                          show_top && topbar_.wants_hand_cursor(),
                                          view_hit});
        update_cursor(hand);

        auto rnd_start = clock::now();
        const ThemePalette& theme = theme_palette(settings_.theme);
        ui_draw::set_color(renderer_, theme.bg);
        SDL_RenderClear(renderer_);

        if (view_state_ == ViewState::Gallery && active_gallery_scan_ &&
            (app_time_sec_ - active_gallery_scan_->start_time_sec >= 0.14)) {
            int cx = effect.content_vp.x + effect.content_vp.w / 2;
            int cy = effect.content_vp.y + effect.content_vp.h / 2 - 20;
            vector_icons::draw_swimming_whale(renderer_, cx, cy, app_time_sec_,
                                              theme.accent, theme.text_muted);
        } else if (view_state_ == ViewState::Import && active_scan_ &&
            active_scan_->running.load(std::memory_order_acquire) &&
            gallery_.items().size() < 3) {
            int cx = effect.content_vp.x + effect.content_vp.w / 2;
            int cy = effect.content_vp.y + effect.content_vp.h / 2 - 20;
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
            gallery_.render(renderer_, effect.content_vp, theme, fonts_, *thumbs_);
        } else if (view_state_ == ViewState::Lightbox) {
            lightbox_.render(renderer_, effect.content_vp, theme, fonts_, *thumbs_);
        } else if (view_state_ == ViewState::StripReader) {
            strip_reader_.render(renderer_, effect.content_vp, theme, fonts_);
        }

        if (show_top) {
            topbar_.layout(win_w, fonts_);
            if (windowing_.fullscreen) {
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

        if (toast_.remaining > 0.0 && !toast_text_.empty()) {
            // Toast pill chrome: total text padding, bottom margin and label insets.
            constexpr int kToastPadX = 28;          // horizontal padding around the label
            constexpr int kToastPadY = 14;          // vertical padding around the label
            constexpr int kToastBottomMargin = 22;  // gap between pill and window bottom
            constexpr int kToastTextInsetX = 14;
            constexpr int kToastTextInsetY = 7;
            int tw = 0, th = 0;
            fonts_.measure(toast_text_, 14, tw, th);
            int pw = tw + kToastPadX;
            int ph = th + kToastPadY;
            Rect pill{(win_w - pw) / 2, win_h - ph - kToastBottomMargin, pw, ph};
            uint8_t alpha = static_cast<uint8_t>(std::clamp(toast_.remaining * 1.5, 0.0, 1.0) * 230.0);
            ui_draw::fill_rounded_rect(renderer_, pill, 9, theme.badge_bg.with_alpha(alpha));
            ui_draw::draw_rounded_rect(renderer_, pill, 9, theme.accent.with_alpha(alpha));
            fonts_.draw_text(renderer_, toast_text_, pill.x + kToastTextInsetX,
                             pill.y + kToastTextInsetY, 14, theme.badge_text.with_alpha(alpha));
        }

        frame_stats_hud_.render(renderer_, theme, fonts_, win_w, win_h);

        if (!windowing_.maximized && !windowing_.fullscreen) {
            ui_draw::set_color(renderer_, theme.topbar_border);
            SDL_Rect border{0, 0, win_w, win_h};
            SDL_RenderDrawRect(renderer_, &border);
        }

        auto present_start = clock::now();
        SDL_RenderPresent(renderer_);
        auto present_end = clock::now();
        last_present_end = present_end;
        effect.needs_redraw = false;

        // Track whether we're actively animating going into the NEXT frame (using post-update state
        // ONLY — never stale top-of-frame `animating`, so idle waits after a flick never look like
        // drops!). Both predicates share toast_fading_now()/current_view_animating().
        const bool still_animating = scan_active || gallery_whale_visible || copy_active ||
                                     toast_fading_now() || current_view_animating();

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
            if (windowing_.vsync) {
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

    settings_.window_maximized = windowing_.maximized;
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

void App::collect_async_results(double raw_dt, bool& needs_redraw) {
        // Poll connected cameras / SD cards periodically (non-blocking)
        if (poll_devices_if_due(std::clamp(raw_dt, kDtClampMin, kDtClampMax))) {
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
            if (import_recheck_.tick_up(std::clamp(raw_dt, kDtClampMin, kDtClampMax), 2.0)) {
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
                // Bound the scan cache by estimated bytes (LRU eviction inside ScanCache).
                scan_cache_.put(done_job->cache_key, scanned);
            }
            for (auto& it : scanned) {
                if (is_media_kind(it.kind)) {
                    it.favorite = favorites_.is_favorite(it.path);
                }
            }
            if (view_state_ == ViewState::Gallery) {
                gallery_.set_use_item_sections(done_job->use_expanded);
                gallery_.set_group_by_date(done_job->group_by_date);
                item_search_.items = std::move(scanned);
                item_search_.rebuild();
                apply_gallery_filter(done_job->reset_scroll, done_job->restore_scroll_y);
                needs_redraw = true;
            } else if (view_state_ == ViewState::Lightbox) {
                // Keep gallery AND active Lightbox image list in sync when files are externally
                // restored, added, or deleted while viewing single-image mode!
                gallery_.set_use_item_sections(done_job->use_expanded);
                gallery_.set_group_by_date(done_job->group_by_date);
                item_search_.items = std::move(scanned);
                item_search_.rebuild();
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
