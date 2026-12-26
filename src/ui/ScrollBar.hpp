#pragma once

#include "ui/PointerState.hpp"
#include "ui/Widget.hpp"

#include <functional>

namespace kujira {

// Slim vertical or horizontal scrollbar with track click and thumb dragging.
class ScrollBar : public Widget {
public:
    using ScrollCallback = std::function<void(double new_scroll)>;

    void set_horizontal(bool horizontal) noexcept { horizontal_ = horizontal; }
    bool horizontal() const noexcept { return horizontal_; }

    void set_metrics(double scroll_pos, double viewport_span, double content_span) noexcept;
    void set_on_scroll(ScrollCallback cb) { on_scroll_ = std::move(cb); }

    bool dragging() const noexcept { return pointer_.dragging; }
    bool is_scrollable() const noexcept { return content_h_ > viewport_h_ + 1.0; }
    Rect thumb_rect() const noexcept;

    bool wants_hand_cursor() const noexcept override {
        return visible_ && is_scrollable() && (pointer_.hovering || pointer_.dragging);
    }

    bool handle_event(const SDL_Event& e) override;
    void render(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) override;

private:
    double scroll_from_thumb_start(int thumb_start) const noexcept;

    bool horizontal_ = false;
    double scroll_y_ = 0.0;
    double viewport_h_ = 1.0;
    double content_h_ = 1.0;
    ui::PointerState pointer_;
    ScrollCallback on_scroll_;
};

} // namespace kujira
