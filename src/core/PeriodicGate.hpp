#pragma once

#include <algorithm>

namespace kujira {

// Frame-time timing gate for the app's periodic work. Two idioms live here:
//  - countdown (`remaining`): arm(sec), tick_down(dt) — used by toasts and the
//    debounced settings save;
//  - count-up (`elapsed`): advance/reached or tick_up — used by device polling,
//    the empty-import recheck, and the fullscreen chrome auto-hide.
struct PeriodicGate {
    double remaining = 0.0; // seconds left on a countdown (0 = idle)
    double elapsed = 0.0;   // seconds accumulated on a count-up

    void arm(double sec) noexcept { remaining = sec; }
    void clear() noexcept { remaining = 0.0; elapsed = 0.0; }
    void seed(double sec) noexcept { elapsed = sec; }

    // Count-down by dt, flooring at zero. Returns true on the frame it crosses zero.
    bool tick_down(double dt) noexcept {
        if (remaining <= 0.0) return false;
        const bool fired = (remaining - dt) <= 0.0;
        remaining = std::max(0.0, remaining - dt);
        return fired;
    }

    // Plain count-up accumulator (callers inspect `reached()` and reset themselves).
    void advance(double dt) noexcept { elapsed += dt; }
    bool reached(double threshold) const noexcept { return elapsed >= threshold; }

    // Count-up that zeroes `elapsed` on reaching the threshold.
    bool tick_up(double dt, double threshold) noexcept {
        elapsed += dt;
        if (elapsed >= threshold) {
            elapsed = 0.0;
            return true;
        }
        return false;
    }
};

} // namespace kujira