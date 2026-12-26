#pragma once

#include "core/Types.hpp"

namespace kujira::ui {

// Pointer interaction state for the drag-capable widgets: hover tracking,
// press-to-drag capture and the reset-on-invisible rule. Position mapping
// stays widget-owned — the scrollbar preserves a grab offset, the slider maps
// the pointer absolutely — while this owns the state transitions.
struct PointerState {
    bool hovering = false;
    bool dragging = false;
    bool pressed = false; // press held on the widget (click semantics)
    int grab_offset = 0; // pointer offset from the dragged element's leading edge

    void track_hover(const Rect& bounds, int x, int y) noexcept {
        hovering = bounds.contains(x, y);
    }
    void reset() noexcept { hovering = false; dragging = false; pressed = false; }
    void press() noexcept { pressed = true; }
    bool release_press() noexcept {
        const bool was = pressed;
        pressed = false;
        return was;
    }
    void begin_drag(int grab) noexcept { dragging = true; grab_offset = grab; }
    void end_drag() noexcept { dragging = false; }
};

} // namespace kujira::ui