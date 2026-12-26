#pragma once

#include "core/Types.hpp"

#include <SDL2/SDL.h>

namespace kujira {

// The uniform app↔view seam: every view answers these three identically, so App
// routes through one active_view() query instead of a three-way state switch.
// update/render stay view-owned on purpose — their signatures legitimately
// differ per view (gallery's update takes a viewport, lightbox's a renderer).
class View {
public:
    virtual ~View() = default;

    virtual bool handle_event(const SDL_Event& e, const Rect& viewport) = 0;
    virtual bool wants_hand_cursor() const noexcept = 0;
    virtual bool is_animating() const noexcept = 0;
};

} // namespace kujira
