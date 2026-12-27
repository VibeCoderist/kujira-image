#include "ui/Slider.hpp"
#include "ui/FontManager.hpp"
#include "ui/Theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace kujira {

Slider::Slider(float min_val, float max_val, float initial_val, std::string label)
    : min_val_(min_val),
      max_val_(max_val),
      value_(std::clamp(initial_val, min_val, max_val)),
      label_(std::move(label)) {}

void Slider::set_range(float min_val, float max_val) noexcept {
    min_val_ = min_val;
    max_val_ = std::max(min_val + 0.001f, max_val);
    value_ = std::clamp(value_, min_val_, max_val_);
}

void Slider::set_value(float val, bool notify) {
    float clamped = std::clamp(val, min_val_, max_val_);
    if (std::abs(clamped - value_) > 1e-4f) {
        value_ = clamped;
        if (notify && on_change_) on_change_(value_);
    }
}

Rect Slider::track_rect(FontManager* fonts) const {
    int left = bounds_.x + 8;
    int right = bounds_.x + bounds_.w - 8;
    if (!label_.empty() && fonts) {
        int lw = 0, lh = 0;
        fonts->measure(label_, 13, lw, lh);
        left += lw + 8;
    }
    if (show_value_) {
        right -= 34;
    }
    int w = std::max(24, right - left);
    int cy = bounds_.y + bounds_.h / 2;
    return Rect{left, cy - 2, w, 4};
}

void Slider::update_from_x(int mx) {
    float t = static_cast<float>(mx - cached_track_x_) /
              static_cast<float>(std::max(1, cached_track_w_));
    t = std::clamp(t, 0.0f, 1.0f);
    set_value(min_val_ + t * (max_val_ - min_val_), true);
}

bool Slider::handle_event(const SDL_Event& e) {
    if (!visible_ || !enabled_) {
        pointer_.reset();
        return false;
    }

    if (e.type == SDL_MOUSEMOTION) {
        pointer_.track_hover(bounds_, e.motion.x, e.motion.y);
        if (pointer_.dragging) {
            update_from_x(e.motion.x);
            return true;
        }
        return false;
    }

    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
        if (bounds_.contains(e.button.x, e.button.y)) {
            pointer_.begin_drag(0);
            update_from_x(e.button.x);
            return true;
        }
    }

    if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
        if (pointer_.dragging) {
            pointer_.end_drag();
            return true;
        }
    }

    return false;
}

void Slider::render(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    if (!visible_) return;

    if (!label_.empty()) {
        int lw = 0, lh = 0;
        fonts.measure(label_, 13, lw, lh);
        fonts.draw_text(r, label_, bounds_.x + 4, bounds_.y + (bounds_.h - lh) / 2, 13,
                        theme.text_muted);
    }

    Rect tr = track_rect(&fonts);
    cached_track_x_ = tr.x;
    cached_track_w_ = tr.w;

    // Background track
    ui_draw::fill_rounded_rect(r, tr, 2, theme.slider_track);

    // Active fill
    float t = (value_ - min_val_) / std::max(0.001f, max_val_ - min_val_);
    t = std::clamp(t, 0.0f, 1.0f);
    float knob_xf = static_cast<float>(tr.x) + t * static_cast<float>(tr.w);
    float knob_yf = static_cast<float>(tr.y) + static_cast<float>(tr.h) * 0.5f;
    int knob_x = static_cast<int>(std::lround(knob_xf));

    if (min_val_ < 0.0f && max_val_ > 0.0f) {
        // Bipolar slider (e.g., -100..+100): fill from zero center
        float zero_t = (0.0f - min_val_) / (max_val_ - min_val_);
        int zero_x = tr.x + static_cast<int>(std::lround(zero_t * tr.w));
        int x0 = std::min(zero_x, knob_x);
        int x1 = std::max(zero_x, knob_x);
        ui_draw::fill_rounded_rect(r, Rect{x0, tr.y, std::max(2, x1 - x0), tr.h}, 2, theme.accent);
        // Subtle center tick
        ui_draw::fill_rect(r, Rect{zero_x, tr.y - 2, 1, tr.h + 4}, theme.text_muted.with_alpha(120));
    } else {
        ui_draw::fill_rounded_rect(r, Rect{tr.x, tr.y, std::max(2, knob_x - tr.x), tr.h}, 2,
                                   theme.accent);
    }

    // Smooth anti-aliased thumb knob centered exactly on the track centerline
    float rad = (pointer_.hovering || pointer_.dragging) ? 7.5f : 6.0f;
    if (pointer_.hovering || pointer_.dragging) {
        ui_draw::fill_circle_f(r, knob_xf, knob_yf, rad + 3.0f, theme.accent.with_alpha(65));
    }
    ui_draw::fill_circle_f(r, knob_xf, knob_yf, rad,
                           pointer_.dragging ? theme.accent_hover : theme.accent);
    ui_draw::fill_circle_f(r, knob_xf, knob_yf, std::max(2.2f, rad - 3.0f), theme.topbar_bg);

    if (show_value_) {
        char buf[16];
        if (max_val_ - min_val_ <= 10.0f) {
            std::snprintf(buf, sizeof(buf), "%.1f", value_);
        } else {
            std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(std::lround(value_)));
        }
        int vw = 0, vh = 0;
        fonts.measure(buf, 12, vw, vh);
        fonts.draw_text(r, buf, bounds_.x + bounds_.w - vw - 4,
                        bounds_.y + (bounds_.h - vh) / 2, 12, theme.text_muted);
    }
}

} // namespace kujira
