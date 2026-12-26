#include "ui/ScrollBar.hpp"
#include "ui/Theme.hpp"

#include <algorithm>
#include <cmath>

namespace kujira {

void ScrollBar::set_metrics(double scroll_y, double viewport_h, double content_h) noexcept {
    viewport_h_ = std::max(1.0, viewport_h);
    content_h_ = std::max(viewport_h_, content_h);
    double max_scroll = std::max(0.0, content_h_ - viewport_h_);
    scroll_y_ = std::clamp(scroll_y, 0.0, max_scroll);
}

Rect ScrollBar::thumb_rect() const noexcept {
    if (horizontal_) {
        if (!is_scrollable() || bounds_.w <= 8) {
            return Rect{bounds_.x, bounds_.y, 0, bounds_.h};
        }
        const int pad = 3;
        const int track_w = std::max(1, bounds_.w - pad * 2);
        const double ratio = viewport_h_ / content_h_;
        const int thumb_w = std::clamp(static_cast<int>(std::lround(track_w * ratio)), 32, track_w);
        const double max_scroll = std::max(1.0, content_h_ - viewport_h_);
        const double frac = std::clamp(scroll_y_ / max_scroll, 0.0, 1.0);
        const int thumb_x = bounds_.x + pad + static_cast<int>(std::lround(frac * (track_w - thumb_w)));
        const int vis_h = std::clamp(bounds_.h - 6, 6, 10);
        const int vis_y = bounds_.y + (bounds_.h - vis_h) / 2;
        return Rect{thumb_x, vis_y, thumb_w, vis_h};
    }

    if (!is_scrollable() || bounds_.h <= 8) {
        return Rect{bounds_.x, bounds_.y, bounds_.w, 0};
    }
    const int pad = 3;
    const int track_h = std::max(1, bounds_.h - pad * 2);
    const double ratio = viewport_h_ / content_h_;
    const int thumb_h = std::clamp(static_cast<int>(std::lround(track_h * ratio)), 32, track_h);
    const double max_scroll = std::max(1.0, content_h_ - viewport_h_);
    const double frac = std::clamp(scroll_y_ / max_scroll, 0.0, 1.0);
    const int thumb_y = bounds_.y + pad + static_cast<int>(std::lround(frac * (track_h - thumb_h)));
    const int vis_w = std::clamp(bounds_.w - 6, 6, 10);
    const int vis_x = bounds_.x + (bounds_.w - vis_w) / 2;
    return Rect{vis_x, thumb_y, vis_w, thumb_h};
}

double ScrollBar::scroll_from_thumb_start(int thumb_start) const noexcept {
    const int pad = 3;
    const Rect tr = thumb_rect();
    if (horizontal_) {
        const int track_w = std::max(1, bounds_.w - pad * 2);
        const int movable = std::max(1, track_w - tr.w);
        const double frac = std::clamp(
            static_cast<double>(thumb_start - (bounds_.x + pad)) / static_cast<double>(movable),
            0.0, 1.0);
        return frac * std::max(0.0, content_h_ - viewport_h_);
    }
    const int track_h = std::max(1, bounds_.h - pad * 2);
    const int movable = std::max(1, track_h - tr.h);
    const double frac = std::clamp(
        static_cast<double>(thumb_start - (bounds_.y + pad)) / static_cast<double>(movable),
        0.0, 1.0);
    return frac * std::max(0.0, content_h_ - viewport_h_);
}

bool ScrollBar::handle_event(const SDL_Event& e) {
    if (!visible_ || !is_scrollable()) {
        pointer_.reset();
        return false;
    }

    if (e.type == SDL_MOUSEMOTION) {
        pointer_.track_hover(bounds_, e.motion.x, e.motion.y);
        if (pointer_.dragging) {
            int pos = horizontal_ ? e.motion.x : e.motion.y;
            double next = scroll_from_thumb_start(pos - pointer_.grab_offset);
            scroll_y_ = next;
            if (on_scroll_) on_scroll_(next);
            return true;
        }
        return false;
    }

    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
        if (bounds_.contains(e.button.x, e.button.y)) {
            Rect tr = thumb_rect();
            if (tr.contains(e.button.x, e.button.y)) {
                pointer_.begin_drag(horizontal_ ? (e.button.x - tr.x) : (e.button.y - tr.y));
            } else {
                pointer_.begin_drag(horizontal_ ? (tr.w / 2) : (tr.h / 2));
                int pos = horizontal_ ? e.button.x : e.button.y;
                double next = scroll_from_thumb_start(pos - pointer_.grab_offset);
                scroll_y_ = next;
                if (on_scroll_) on_scroll_(next);
            }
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

void ScrollBar::render(SDL_Renderer* r, const ThemePalette& theme, FontManager& /*fonts*/) {
    if (!visible_ || !is_scrollable()) return;

    ui_draw::fill_rect(r, bounds_, theme.scrollbar_track);
    Rect tr = thumb_rect();
    Color c = (pointer_.hovering || pointer_.dragging)
                  ? theme.scrollbar_thumb_hover
                  : theme.scrollbar_thumb;
    int radius = horizontal_ ? (tr.h / 2) : (tr.w / 2);
    ui_draw::fill_rounded_rect(r, tr, radius, c);
}

} // namespace kujira
