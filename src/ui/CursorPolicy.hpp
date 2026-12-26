#pragma once

#include <initializer_list>

namespace kujira::ui {

// Priority-ordered hand-cursor resolution: the first hit wins, everything
// else gets the arrow. Keeping the ordering here — instead of a sequential
// if-chain in App — makes the cursor policy inspectable and unit-testable.
inline bool cursor_for(std::initializer_list<bool> hits) noexcept {
    for (const bool hit : hits) {
        if (hit) return true;
    }
    return false;
}

} // namespace kujira::ui