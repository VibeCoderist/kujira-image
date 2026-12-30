#pragma once

#include "ui/Widget.hpp"

#include <initializer_list>
#include <vector>

namespace kujira {

// Lightweight non-owning composite of Widget pointers for mode-scoped toolbars,
// sub-bars, and popovers. Replaces manual flat arrays for visibility, event
// routing, rendering, and cursor-policy queries.
class WidgetGroup {
public:
    WidgetGroup() = default;
    WidgetGroup(std::initializer_list<Widget*> widgets) : widgets_(widgets) {}

    void add(Widget* w) {
        if (w) widgets_.push_back(w);
    }

    void clear() noexcept { widgets_.clear(); }

    void set_visible(bool v) noexcept {
        for (Widget* w : widgets_) {
            w->set_visible(v);
        }
    }

    bool handle_event(const SDL_Event& e) {
        for (Widget* w : widgets_) {
            if (w->handle_event(e)) return true;
        }
        return false;
    }

    void render(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
        for (Widget* w : widgets_) {
            if (w->visible()) {
                w->render(r, theme, fonts);
            }
        }
    }

    bool wants_hand_cursor() const noexcept {
        for (const Widget* w : widgets_) {
            if (w->wants_hand_cursor()) return true;
        }
        return false;
    }

    void clear_hover() noexcept {
        for (Widget* w : widgets_) {
            w->clear_hover();
        }
    }

    const std::vector<Widget*>& widgets() const noexcept { return widgets_; }

private:
    std::vector<Widget*> widgets_;
};

} // namespace kujira
