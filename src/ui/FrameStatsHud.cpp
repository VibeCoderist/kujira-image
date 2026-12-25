#include "ui/FrameStatsHud.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace kujira {

namespace {
// HUD chrome is dark-styled regardless of the active palette.
constexpr Color kHudTextMain{235, 244, 252, 245};
constexpr Color kHudTextDim{164, 188, 208, 235};
constexpr Color kHudThrottledBorder{240, 185, 80, 210};
constexpr Color kHudThrottledFps{255, 200, 92, 255};
} // namespace

FrameStatsHud::FrameStatsHud(double initial_target_dt) noexcept {
    const double ms = initial_target_dt * 1000.0;
    disp_avg_dt_ms_ = ms;
    disp_min_dt_ms_ = ms;
    disp_max_dt_ms_ = ms;
}

bool FrameStatsHud::handle_event(const SDL_Event& e) {
    if (!enabled_ || rect_.w <= 0 || rect_.h <= 0) return false;
    if (e.type == SDL_MOUSEMOTION) {
        hovered_ = rect_.contains(e.motion.x, e.motion.y);
        return false;
    }
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT &&
        rect_.contains(e.button.x, e.button.y)) {
        minimized_ = !minimized_;
        return true;
    }
    if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT &&
        rect_.contains(e.button.x, e.button.y)) {
        return true;
    }
    return false;
}

void FrameStatsHud::observe(double raw_dt, double cpu_sec, double upd_sec, double rnd_sec,
                            double present_sec, double step_dt, bool vsync_broken,
                            double target_fps, double native_fps) noexcept {
    stats_accum_sec_ += raw_dt;
    ++stats_frames_;
    stats_min_dt_ = std::min(stats_min_dt_, raw_dt);
    stats_max_dt_ = std::max(stats_max_dt_, raw_dt);
    stats_max_cpu_ = std::max(stats_max_cpu_, cpu_sec);
    stats_max_upd_ = std::max(stats_max_upd_, upd_sec);
    stats_max_rnd_ = std::max(stats_max_rnd_, rnd_sec);
    stats_max_present_ = std::max(stats_max_present_, present_sec);

    hud_accum_sec_ += raw_dt;
    ++hud_frames_;
    hud_min_dt_ = std::min(hud_min_dt_, raw_dt);
    hud_max_dt_ = std::max(hud_max_dt_, raw_dt);
    hud_max_cpu_ = std::max(hud_max_cpu_, cpu_sec);
    hud_max_upd_ = std::max(hud_max_upd_, upd_sec);
    hud_max_rnd_ = std::max(hud_max_rnd_, rnd_sec);
    hud_max_present_ = std::max(hud_max_present_, present_sec);
    disp_cap_fps_ = static_cast<int>(std::round(target_fps));
    disp_native_fps_ = static_cast<int>(std::round(native_fps));

    if (hud_accum_sec_ >= 0.25) {
        disp_fps_ = static_cast<double>(hud_frames_) / hud_accum_sec_;
        disp_avg_dt_ms_ = (hud_accum_sec_ / std::max(1, hud_frames_)) * 1000.0;
        disp_min_dt_ms_ = hud_min_dt_ * 1000.0;
        disp_max_dt_ms_ = hud_max_dt_ * 1000.0;
        disp_cpu_ms_ = hud_max_cpu_ * 1000.0;
        disp_upd_ms_ = hud_max_upd_ * 1000.0;
        disp_rnd_ms_ = hud_max_rnd_ * 1000.0;
        disp_present_ms_ = hud_max_present_ * 1000.0;
        disp_drops_ = hud_drops_;
        hud_accum_sec_ = 0.0;
        hud_frames_ = 0;
        hud_drops_ = 0;
        hud_min_dt_ = 1e9;
        hud_max_dt_ = 0.0;
        hud_max_cpu_ = 0.0;
        hud_max_upd_ = 0.0;
        hud_max_rnd_ = 0.0;
        hud_max_present_ = 0.0;
    }

    if (stats_accum_sec_ >= 1.0) {
        std::fprintf(stderr,
                     "[frame-stats] fps=%.1f cap=%d/%d vsync=%.2fms raw_dt=[%.2f/%.2f/%.2f]ms "
                     "max_cpu=%.2fms(upd=%.2f,rnd=%.2f) max_present=%.2fms paced=%d drops=%d\n",
                     static_cast<double>(stats_frames_) / stats_accum_sec_,
                     static_cast<int>(std::round(target_fps)),
                     static_cast<int>(std::round(native_fps)),
                     step_dt * 1000.0,
                     stats_min_dt_ * 1000.0,
                     (stats_accum_sec_ / std::max(1, stats_frames_)) * 1000.0,
                     stats_max_dt_ * 1000.0,
                     stats_max_cpu_ * 1000.0,
                     stats_max_upd_ * 1000.0,
                     stats_max_rnd_ * 1000.0,
                     stats_max_present_ * 1000.0,
                     vsync_broken ? 1 : 0,
                     stats_drops_);
        std::fflush(stderr);
        stats_accum_sec_ = 0.0;
        stats_frames_ = 0;
        stats_drops_ = 0;
        stats_min_dt_ = 1e9;
        stats_max_dt_ = 0.0;
        stats_max_cpu_ = 0.0;
        stats_max_upd_ = 0.0;
        stats_max_rnd_ = 0.0;
        stats_max_present_ = 0.0;
    }
}

void FrameStatsHud::render(SDL_Renderer* renderer, const ThemePalette& theme,
                           FontManager& fonts, int win_w, int win_h) {
    if (!enabled_) {
        rect_ = Rect{};
        hovered_ = false;
        return;
    }

    const bool throttled = (disp_cap_fps_ < disp_native_fps_);
    const Color bg_col = Color{8, 16, 26, hovered_ ? uint8_t{232} : uint8_t{206}};
    const Color border_col = hovered_
                                 ? theme.accent
                                 : (throttled ? kHudThrottledBorder : theme.topbar_border);
    const Color text_main = kHudTextMain;
    const Color text_dim = kHudTextDim;
    const Color fps_col = throttled ? kHudThrottledFps : theme.accent;

    if (minimized_) {
        char mini[64];
        if (disp_fps_ > 0.5) {
            if (throttled) {
                std::snprintf(mini, sizeof(mini), "%.0f/%d fps  [+]", disp_fps_, disp_cap_fps_);
            } else {
                std::snprintf(mini, sizeof(mini), "%.0f fps  [+]", disp_fps_);
            }
        } else {
            std::snprintf(mini, sizeof(mini), "Stats (%d)  [+]", disp_cap_fps_);
        }
        int tw = 0, th = 0;
        fonts.measure(mini, 12, tw, th);
        const int pw = tw + 18;
        const int ph = 26;
        rect_ = Rect{std::max(10, win_w - pw - 18), std::max(10, win_h - ph - 14), pw, ph};
        ui_draw::fill_rounded_rect(renderer, rect_, 7, bg_col);
        ui_draw::draw_rounded_rect(renderer, rect_, 7, border_col);
        fonts.draw_text(renderer, mini,
                        rect_.x + 9,
                        rect_.y + (ph - th) / 2,
                        12, fps_col);
    } else {
        const int bw = 252;
        const int bh = 104;
        rect_ = Rect{std::max(10, win_w - bw - 18), std::max(10, win_h - bh - 14), bw, bh};
        ui_draw::fill_rounded_rect(renderer, rect_, 9, bg_col);
        ui_draw::draw_rounded_rect(renderer, rect_, 9, border_col);

        const int lx = rect_.x + 11;
        int ly = rect_.y + 8;
        fonts.draw_text(renderer, "Frame Stats", lx, ly, 12, text_main);
        int mw = 0, mh = 0;
        fonts.measure("[-]", 12, mw, mh);
        fonts.draw_text(renderer, "[-]",
                        rect_.x + rect_.w - mw - 10, ly, 12,
                        hovered_ ? theme.accent : text_dim);
        ly += 19;

        char line1[96], line2[96], line3[96], line4[96];
        if (disp_fps_ > 0.5) {
            std::snprintf(line1, sizeof(line1), "FPS: %.1f  (cap %d / %d)",
                          disp_fps_, disp_cap_fps_, disp_native_fps_);
        } else {
            std::snprintf(line1, sizeof(line1), "FPS: idle  (cap %d / %d)",
                          disp_cap_fps_, disp_native_fps_);
        }
        std::snprintf(line2, sizeof(line2), "Frame: %.1f ms  (%.1f - %.1f)",
                      disp_avg_dt_ms_, disp_min_dt_ms_, disp_max_dt_ms_);
        std::snprintf(line3, sizeof(line3), "CPU: %.2f ms  (upd %.2f / rnd %.2f)",
                      disp_cpu_ms_, disp_upd_ms_, disp_rnd_ms_);
        std::snprintf(line4, sizeof(line4), "Present: %.1f ms   Drops: %d",
                      disp_present_ms_, disp_drops_);

        fonts.draw_text(renderer, line1, lx, ly, 12, fps_col);      ly += 18;
        fonts.draw_text(renderer, line2, lx, ly, 12, text_main);    ly += 18;
        fonts.draw_text(renderer, line3, lx, ly, 12, text_dim);     ly += 18;
        fonts.draw_text(renderer, line4, lx, ly, 12, text_dim);
    }
}

} // namespace kujira