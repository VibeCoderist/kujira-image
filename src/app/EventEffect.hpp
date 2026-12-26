#pragma once

#include "core/Types.hpp"

namespace kujira {

// Mutable per-event frame context threaded through the event-handler domains:
// the adjusted content viewport and the redraw flag. Bundling the two keeps the
// handler signatures at (event, effect) instead of (event, out-param, out-param).
struct EventEffect {
    Rect content_vp{};
    bool needs_redraw = false;
};

} // namespace kujira
