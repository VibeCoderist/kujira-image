#pragma once

#include <algorithm>
#include <cmath>

namespace kujira {

// Adaptive 10-FPS Step Frame Pacer with asymmetric hysteresis.
//
// Under heavy CPU/GPU load from other applications, instead of dropping abruptly
// from 60 -> 30 fps (which looks harsh), FramePacer steps down in subtle 10-fps
// increments (60 -> 50 -> 40 -> 30 -> 20 on 60 Hz; 120 -> 110 -> ... -> 30 on 120 Hz):
//   - Always computes wall-clock-accurate dt so scroll & autoscroll speed NEVER
//     changes regardless of the active FPS cap.
//   - Uses EMA frame-interval tracking so fractional caps like 50 fps or 40 fps
//     on a 60 Hz VSync panel don't falsely trigger cascading downshifts.
//   - Upshifts slowly (+10 fps) only after sustained headroom, and preserves the
//     current cap across short pauses (< 2 s) between scroll flicks.
class FramePacer {
public:
    static constexpr double kStepFps = 10.0;

    explicit FramePacer(double base_dt = 1.0 / 60.0) noexcept {
        set_base_dt(base_dt);
    }

    void set_base_dt(double base_dt) noexcept {
        base_dt_ = std::clamp(base_dt, 1.0 / 360.0, 1.0 / 30.0);
        const double new_native = std::max(30.0, std::round(1.0 / base_dt_));
        if (std::abs(new_native - native_fps_) > 0.5 || target_fps_ <= 0.0 || target_fps_ > new_native) {
            const bool was_full = (target_fps_ <= 0.0 || std::abs(target_fps_ - native_fps_) < 0.5);
            native_fps_ = new_native;
            if (was_full || target_fps_ > native_fps_) {
                target_fps_ = native_fps_;
            }
        }
        target_fps_ = std::clamp(target_fps_, min_fps(), native_fps_);
    }

    double base_dt() const noexcept { return base_dt_; }
    double native_fps() const noexcept { return native_fps_; }
    double target_fps() const noexcept { return target_fps_; }
    double min_fps() const noexcept { return (native_fps_ >= 100.0) ? 30.0 : 20.0; }
    bool is_throttled() const noexcept { return target_fps_ < native_fps_ - 0.5; }
    // 0 = native, 1 = mild throttle (-10 fps), 2+ = heavier throttle (-20+ fps)
    int throttle_level() const noexcept {
        if (!is_throttled()) return 0;
        return std::max(1, static_cast<int>(std::round((native_fps_ - target_fps_) / kStepFps)));
    }

    // Active target frame period in seconds (e.g. 20.0 ms at 50 fps, 25.0 ms at 40 fps).
    double paced_dt() const noexcept {
        return 1.0 / std::max(min_fps(), target_fps_);
    }

    // Computes a wall-clock-truthful physics delta-time for the current frame.
    // Never inflates dt above actual elapsed time, so autoscroll & momentum always
    // move at the exact same physical pixels/second at 60, 50, 40, 30, or 20 fps.
    double compute_dt(double raw_dt,
                      double prev_raw_dt,
                      bool was_animating,
                      bool vsync_broken,
                      bool& out_missed_beat) const noexcept {
        out_missed_beat = false;
        const double step = base_dt_;
        const double paced = paced_dt();

        if (!was_animating) {
            return std::clamp(raw_dt, 0.0, paced);
        }

        if (!is_throttled()) {
            // Native full rate: snap small VSync/compositor jitter within [0.65x, 1.45x]
            // without ever inflating short frames into fake extra time.
            if (raw_dt >= step * 0.65 && raw_dt <= step * 1.45) {
                return step;
            }
            // Absorb triple-buffer pre-fill bounce (short frame immediately followed by long wait)
            if (!vsync_broken && prev_raw_dt < step * 0.60 &&
                (prev_raw_dt + raw_dt) <= step * 2.40) {
                return step;
            }
            if (raw_dt > step * 1.45) {
                out_missed_beat = true;
            }
            return std::clamp(raw_dt, 0.001, 0.10);
        }

        // Throttled (e.g. 50/40/30 fps): always use true clamped wall-clock raw_dt!
        // On a 60 Hz VSync display running at 50 fps (20 ms avg), individual frames naturally
        // alternate 16.7 ms and 33.3 ms — using real raw_dt guarantees exact 1.0x scroll speed.
        const double max_expected_beat =
            vsync_broken ? paced : (std::ceil(paced / step - 1e-6) * step);
        if (raw_dt > max_expected_beat * 1.35) {
            out_missed_beat = true;
        }
        return std::clamp(raw_dt, 0.001, 0.12);
    }

    // Feed completed animating-frame timings to update the adaptive 10-fps cap.
    void observe_frame(double raw_dt,
                       double cpu_sec,
                       double active_sec,
                       bool missed_beat,
                       bool vsync_broken) noexcept {
        idle_sec_ = 0.0;
        const double clamped_dt = std::clamp(raw_dt, 0.001, 0.25);
        const double clamped_cpu = std::clamp(cpu_sec, 0.0, 0.20);
        const double clamped_active = std::clamp(active_sec, 0.0, 0.20);
        const double paced = paced_dt();

        ema_dt_ = (ema_dt_ <= 0.0) ? clamped_dt : (0.75 * ema_dt_ + 0.25 * clamped_dt);
        ema_cpu_sec_ = (ema_cpu_sec_ <= 0.0) ? clamped_cpu : (0.80 * ema_cpu_sec_ + 0.20 * clamped_cpu);
        ema_active_sec_ =
            (ema_active_sec_ <= 0.0) ? clamped_active : (0.80 * ema_active_sec_ + 0.20 * clamped_active);

        if (hold_sec_ > 0.0) {
            hold_sec_ = std::max(0.0, hold_sec_ - clamped_dt);
        }

        const bool heavy_cpu = (cpu_sec > paced * 0.85);
        // At native rate, a single beat miss counts; when throttled at fractional FPS (e.g. 50/40),
        // also check sustained EMA drift above paced_dt so 5-on-1-off VSync cadence doesn't false-trip.
        const bool avg_behind = (ema_dt_ > paced * 1.16);
        const bool over_budget =
            missed_beat || heavy_cpu || (!is_throttled() ? (raw_dt > paced * 1.38) : avg_behind);

        if (over_budget) {
            good_sec_ = 0.0;
            if (hold_sec_ <= 0.0) {
                miss_score_ += (missed_beat || heavy_cpu) ? 1.0 : 0.65;
                if (miss_score_ >= 2.0 && target_fps_ > min_fps()) {
                    // Subtle -10 fps step (snapped to clean tens: 60->50->40->30->20, 75->70->60...)
                    const double next_fps =
                        std::floor((target_fps_ - 0.5) / kStepFps) * kStepFps;
                    target_fps_ = std::max(min_fps(), next_fps);
                    miss_score_ = 0.0;
                    good_sec_ = 0.0;
                    hold_sec_ = 0.45;
                    ema_dt_ = paced_dt();
                }
            }
            return;
        }

        // Healthy frame: decay leaky miss score.
        miss_score_ = std::max(0.0, miss_score_ - 0.25);

        if (!is_throttled() || hold_sec_ > 0.0) return;

        // Asymmetric hysteresis: require sustained headroom for target_fps_ + 10 before upshifting.
        const double faster_fps = std::min(native_fps_, target_fps_ + kStepFps);
        const double faster_dt = 1.0 / faster_fps;
        const bool dt_on_target = (ema_dt_ <= paced * 1.08);
        const bool cpu_fits_faster = (ema_cpu_sec_ <= faster_dt * 0.65) && (cpu_sec <= faster_dt * 0.75);
        const bool active_fits_faster =
            vsync_broken ? (ema_active_sec_ <= faster_dt * 0.78)
                         : (ema_active_sec_ <= std::max(base_dt_ * 1.15, faster_dt * 0.92));

        if (dt_on_target && cpu_fits_faster && active_fits_faster) {
            good_sec_ += clamped_dt;
            if (good_sec_ >= 0.90) {
                target_fps_ = faster_fps;
                good_sec_ = 0.0;
                miss_score_ = 0.0;
                hold_sec_ = 0.45;
                ema_dt_ = paced_dt();
            }
        } else {
            good_sec_ = std::max(0.0, good_sec_ - clamped_dt * 0.5);
        }
    }

    // Preserves the active cap across brief pauses (< 2 s) between scroll flicks,
    // then resets smoothly back to native refresh rate once idle longer.
    void on_idle(double elapsed_sec) noexcept {
        if (elapsed_sec <= 0.0) return;
        idle_sec_ += elapsed_sec;
        miss_score_ = 0.0;
        if (idle_sec_ >= 2.0 && is_throttled()) {
            target_fps_ = native_fps_;
            good_sec_ = 0.0;
            hold_sec_ = 0.0;
            ema_dt_ = 0.0;
            ema_cpu_sec_ = 0.0;
            ema_active_sec_ = 0.0;
        }
    }

    void reset() noexcept {
        target_fps_ = native_fps_;
        miss_score_ = 0.0;
        good_sec_ = 0.0;
        hold_sec_ = 0.0;
        idle_sec_ = 0.0;
        ema_dt_ = 0.0;
        ema_cpu_sec_ = 0.0;
        ema_active_sec_ = 0.0;
    }

private:
    double base_dt_ = 1.0 / 60.0;
    double native_fps_ = 60.0;
    double target_fps_ = 60.0;
    double miss_score_ = 0.0;
    double good_sec_ = 0.0;
    double hold_sec_ = 0.0;
    double idle_sec_ = 0.0;
    double ema_dt_ = 0.0;
    double ema_cpu_sec_ = 0.0;
    double ema_active_sec_ = 0.0;
};

} // namespace kujira
