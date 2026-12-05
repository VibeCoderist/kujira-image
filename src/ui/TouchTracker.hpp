#pragma once

#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace kujira {

// Direct multi-finger tracker built on SDL_FINGERDOWN/MOTION/UP.
// Computes 1:1 physical pinch scale ratios directly from active finger coordinates,
// so pinch-to-zoom works reliably on Windows WM_TOUCH and Linux even when SDL_MULTIGESTURE
// is unreliable or silent on a given digitizer driver.
class TouchTracker {
public:
    struct Finger {
        SDL_FingerID id = 0;
        float x = 0.0f;
        float y = 0.0f;
        uint32_t last_ms = 0;
        bool active = false;
    };

    void clear() noexcept {
        for (auto& f : fingers_) f.active = false;
        prev_pinch_dist_ = 0.0;
    }

    int active_count() const noexcept {
        int n = 0;
        for (const auto& f : fingers_) {
            if (f.active) ++n;
        }
        return n;
    }

    bool seen_any_finger() const noexcept { return seen_any_finger_; }

    int on_finger_down(SDL_FingerID id, float x, float y, int win_w, int win_h) noexcept {
        seen_any_finger_ = true;
        prune_stale();
        const uint32_t now = SDL_GetTicks();
        Finger* slot = find(id);
        if (!slot) slot = alloc_slot();
        if (slot) {
            slot->id = id;
            slot->x = x;
            slot->y = y;
            slot->last_ms = now;
            slot->active = true;
        }
        const int count = active_count();
        if (count >= 2) {
            double cx = 0.0, cy = 0.0;
            prev_pinch_dist_ = current_pair_span(win_w, win_h, cx, cy);
        } else {
            prev_pinch_dist_ = 0.0;
        }
        return count;
    }

    // Updates finger position and outputs its exact normalized delta (fallback when tfinger.dx/dy is 0).
    // Returns true if >= 2 fingers are active and a valid pinch scale step was produced.
    bool on_finger_motion(SDL_FingerID id,
                          float x,
                          float y,
                          float event_dx,
                          float event_dy,
                          int win_w,
                          int win_h,
                          double& out_dx_norm,
                          double& out_dy_norm,
                          double& out_scale,
                          double& out_cx_px,
                          double& out_cy_px) noexcept {
        seen_any_finger_ = true;
        prune_stale();
        const uint32_t now = SDL_GetTicks();
        Finger* slot = find(id);
        if (!slot) {
            slot = alloc_slot();
            if (slot) {
                slot->id = id;
                slot->x = x;
                slot->y = y;
                slot->last_ms = now;
                slot->active = true;
            }
            out_dx_norm = static_cast<double>(event_dx);
            out_dy_norm = static_cast<double>(event_dy);
        } else {
            const double tracked_dx = static_cast<double>(x - slot->x);
            const double tracked_dy = static_cast<double>(y - slot->y);
            slot->x = x;
            slot->y = y;
            slot->last_ms = now;
            // Prefer exact position delta when available (some Windows drivers emit 0 in tfinger.dx/dy)
            out_dx_norm = (std::abs(tracked_dx) > 1e-7 || std::abs(event_dx) <= 1e-7)
                              ? tracked_dx
                              : static_cast<double>(event_dx);
            out_dy_norm = (std::abs(tracked_dy) > 1e-7 || std::abs(event_dy) <= 1e-7)
                              ? tracked_dy
                              : static_cast<double>(event_dy);
        }

        out_scale = 1.0;
        out_cx_px = static_cast<double>(x) * static_cast<double>(std::max(1, win_w));
        out_cy_px = static_cast<double>(y) * static_cast<double>(std::max(1, win_h));

        if (active_count() >= 2) {
            double cx = 0.0, cy = 0.0;
            const double dist = current_pair_span(win_w, win_h, cx, cy);
            out_cx_px = cx;
            out_cy_px = cy;
            if (prev_pinch_dist_ > 8.0 && dist > 8.0) {
                const double ratio = dist / prev_pinch_dist_;
                prev_pinch_dist_ = dist;
                if (std::abs(ratio - 1.0) > 0.0008 && ratio > 0.4 && ratio < 2.5) {
                    out_scale = ratio;
                    return true;
                }
            } else if (dist > 8.0) {
                prev_pinch_dist_ = dist;
            }
        }
        return false;
    }

    int on_finger_up(SDL_FingerID id, int win_w, int win_h) noexcept {
        seen_any_finger_ = true;
        if (Finger* slot = find(id)) {
            slot->active = false;
        }
        prune_stale();
        const int count = active_count();
        if (count >= 2) {
            double cx = 0.0, cy = 0.0;
            prev_pinch_dist_ = current_pair_span(win_w, win_h, cx, cy);
        } else {
            prev_pinch_dist_ = 0.0;
        }
        return count;
    }

private:
    static constexpr int kMaxFingers = 8;

    Finger* find(SDL_FingerID id) noexcept {
        for (auto& f : fingers_) {
            if (f.active && f.id == id) return &f;
        }
        return nullptr;
    }

    Finger* alloc_slot() noexcept {
        for (auto& f : fingers_) {
            if (!f.active) return &f;
        }
        // Overwrite oldest slot if >8 simultaneous contacts
        Finger* oldest = &fingers_[0];
        for (int i = 1; i < kMaxFingers; ++i) {
            if (fingers_[i].last_ms < oldest->last_ms) oldest = &fingers_[i];
        }
        return oldest;
    }

    void prune_stale() noexcept {
        const uint32_t now = SDL_GetTicks();
        for (auto& f : fingers_) {
            if (f.active && (now - f.last_ms) > 8000) {
                f.active = false;
            }
        }
    }

    double current_pair_span(int win_w, int win_h, double& out_cx, double& out_cy) const noexcept {
        const Finger* a = nullptr;
        const Finger* b = nullptr;
        for (const auto& f : fingers_) {
            if (!f.active) continue;
            if (!a) a = &f;
            else {
                b = &f;
                break;
            }
        }
        if (!a || !b) return 0.0;
        const double w = static_cast<double>(std::max(1, win_w));
        const double h = static_cast<double>(std::max(1, win_h));
        const double x0 = static_cast<double>(a->x) * w;
        const double y0 = static_cast<double>(a->y) * h;
        const double x1 = static_cast<double>(b->x) * w;
        const double y1 = static_cast<double>(b->y) * h;
        out_cx = (x0 + x1) * 0.5;
        out_cy = (y0 + y1) * 0.5;
        return std::hypot(x1 - x0, y1 - y0);
    }

    Finger fingers_[kMaxFingers]{};
    double prev_pinch_dist_ = 0.0;
    bool seen_any_finger_ = false;
};

} // namespace kujira
