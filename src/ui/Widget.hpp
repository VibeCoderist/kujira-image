#pragma once

#include "core/Types.hpp"

#include <SDL2/SDL.h>
#include <string>

namespace kujira {

class FontManager;
struct ThemePalette;

// Base class for all custom Kujira UI widgets.
class Widget {
public:
    virtual ~Widget() = default;

    void set_bounds(const Rect& r) noexcept { bounds_ = r; }
    const Rect& bounds() const noexcept { return bounds_; }

    void set_visible(bool v) noexcept { visible_ = v; }
    bool visible() const noexcept { return visible_; }

    void set_enabled(bool e) noexcept { enabled_ = e; }
    bool enabled() const noexcept { return enabled_; }

    // Each widget answers its own cursor policy from its pointer state.
    virtual bool wants_hand_cursor() const noexcept = 0;

    virtual void clear_hover() noexcept {}
    virtual std::string effective_tooltip() const { return {}; }

    // Returns true if the event was consumed by this widget.
    virtual bool handle_event(const SDL_Event& e) = 0;

    virtual void render(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) = 0;

protected:
    Rect bounds_{};
    bool visible_ = true;
    bool enabled_ = true;
};

} // namespace kujira
