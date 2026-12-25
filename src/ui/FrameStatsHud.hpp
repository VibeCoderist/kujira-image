#pragma once

#include "core/Types.hpp"
#include "ui/FontManager.hpp"
#include "ui/Theme.hpp"

#include <SDL2/SDL.h>

namespace kujira {

// Collapsible bottom-right --frame-stats HUD: per-frame accumulators, the 0.25 s
// on-screen snapshot, the 1 s stderr dump, and hover/minimize interaction.
// Zero cost when disabled (App gates every call site behind frame_stats_).
class FrameStatsHud {
public:
    explicit FrameStatsHud(double initial_target_dt) noexcept;

    void set_enabled(bool enabled) noexcept { enabled_ = enabled; }
    bool enabled() const noexcept { return enabled_; }

    // Event interaction: hover tracking on motion, click toggles minimize/expand.
    // Returns true when the event was consumed by the HUD box.
    bool handle_event(const SDL_Event& e);
    bool hover() const noexcept { return hovered_; }

    // Count a missed VSync beat (both the stderr and on-screen drop counters).
    void note_drop() noexcept {
        ++stats_drops_;
        ++hud_drops_;
    }

    // Refresh the displayed cap/native FPS counters on non-animating frames.
    void refresh_caps(double target_fps, double native_fps) noexcept {
        disp_cap_fps_ = static_cast<int>(std::round(target_fps));
        disp_native_fps_ = static_cast<int>(std::round(native_fps));
    }

    // Feed one completed animating frame. Accumulates both the 1 s stderr window
    // and the 0.25 s on-screen window, flushing whichever is due.
    void observe(double raw_dt, double cpu_sec, double upd_sec, double rnd_sec,
                 double present_sec, double step_dt, bool vsync_broken,
                 double target_fps, double native_fps) noexcept;

    // Draw the HUD box (bottom-right) and update the click/hit rect.
    void render(SDL_Renderer* renderer, const ThemePalette& theme, FontManager& fonts,
                int win_w, int win_h);

private:
    bool enabled_ = false;
    bool minimized_ = false;
    bool hovered_ = false;
    Rect rect_{};

    // 1-second stderr window
    double stats_accum_sec_ = 0.0;
    int stats_frames_ = 0;
    int stats_drops_ = 0;
    double stats_min_dt_ = 1e9;
    double stats_max_dt_ = 0.0;
    double stats_max_cpu_ = 0.0;
    double stats_max_upd_ = 0.0;
    double stats_max_rnd_ = 0.0;
    double stats_max_present_ = 0.0;

    // 0.25-second on-screen window
    double hud_accum_sec_ = 0.0;
    int hud_frames_ = 0;
    int hud_drops_ = 0;
    double hud_min_dt_ = 1e9;
    double hud_max_dt_ = 0.0;
    double hud_max_cpu_ = 0.0;
    double hud_max_upd_ = 0.0;
    double hud_max_rnd_ = 0.0;
    double hud_max_present_ = 0.0;

    // Displayed (snapshot) values
    double disp_fps_ = 0.0;
    double disp_avg_dt_ms_ = 0.0;
    double disp_min_dt_ms_ = 0.0;
    double disp_max_dt_ms_ = 0.0;
    double disp_cpu_ms_ = 0.0;
    double disp_upd_ms_ = 0.0;
    double disp_rnd_ms_ = 0.0;
    double disp_present_ms_ = 0.0;
    int disp_drops_ = 0;
    int disp_cap_fps_ = 0;
    int disp_native_fps_ = 0;
};

} // namespace kujira