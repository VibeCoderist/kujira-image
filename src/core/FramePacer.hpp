#pragma once

#include <algorithm>
#include <cmath>

namespace kujira {

// Adaptive Refresh-Divisor Pacer ("VSync gear-shifting") with asymmetric hysteresis.
//
// Under heavy CPU/GPU load from other applications, aiming for 1x VSync (e.g. 60 fps)
// causes frames to oscillate erratically between 16.7 ms and 33.3 ms (judder).
// Instead, FramePacer steps cleanly through integer divisors of the display refresh
// rate (60 -> 30 -> 20 fps on 60 Hz; 120 -> 60 -> 40 -> 30 fps on 120 Hz):
//   - Downshifts quickly (after ~2 missed beats) to lock onto an even cadence.
//   - Upshifts slowly (after sustained headroom) to avoid gear oscillation.
//   - Holds the current gear across brief idle gaps (< 2 s) between scroll flicks,
//     then resets to 1x once the system is idle longer.
class FramePacer {
public:
    explicit FramePacer(double base_dt = 1.0 / 60.0) noexcept {
        set_base_dt(base_dt);
    }

    void set_base_dt(double base_dt) noexcept {
        base_dt_ = std::clamp(base_dt, 1.0 / 360.0, 1.0 / 30.0);
        if (divisor_ > max_divisor()) {
            divisor_ = max_divisor();
        }
    }

    double base_dt() const noexcept { return base_dt_; }
    int divisor() const noexcept { return divisor_; }
    bool is_throttled() const noexcept { return divisor_ > 1; }

    // Maximum integer divisor: floors around ~20 fps on 60 Hz (3x) and ~30 fps on 120 Hz (4x).
    int max_divisor() const noexcept {
        return std::clamp(static_cast<int>(std::floor(0.052 / base_dt_)), 2, 4);
    }

    // Active target frame period (always an integer multiple of display VSync).
    double paced_dt() const noexcept {
        return base_dt_ * static_cast<double>(divisor_);
    }

    // Computes a clean, jitter-immune physics delta-time for the current frame.
    // Sets `out_missed_beat = true` when a genuinely dropped frame occurred.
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

        if (divisor_ == 1) {
            if (raw_dt < step * 1.75) {
                return step;
            }
            // Absorb triple-buffer pre-fill bounce (fast frame immediately followed by long wait)
            if (!vsync_broken && prev_raw_dt < step * 0.60 &&
                (prev_raw_dt + raw_dt) <= step * 2.40) {
                return step;
            }
            out_missed_beat = true;
            double refreshes = std::max(2.0, std::round(raw_dt / step));
            return std::clamp(refreshes * step, step, 0.10);
        }

        // Downshifted gear (2x, 3x, 4x): snap cleanly to paced_dt when on target.
        if (raw_dt < paced * 1.38) {
            return paced;
        }
        out_missed_beat = true;
        double refreshes = std::max(static_cast<double>(divisor_ + 1), std::round(raw_dt / step));
        return std::clamp(refreshes * step, paced, 0.12);
    }

    // How long to sleep BEFORE polling input & rendering the next frame when downshifted
    // under hardware VSync. Sleeping before input/render minimizes input latency while
    // ensuring SDL_RenderPresent() does not accidentally flip early on an intermediate VSync.
    double compute_pre_frame_sleep_sec(bool vsync_broken) const noexcept {
        if (divisor_ <= 1 || vsync_broken) return 0.0;
        // Skip (divisor_ - 1) intermediate VSync beats, waking ~1.5 ms past the last skipped
        // beat so present lands cleanly on beat `divisor_`. If CPU work itself exceeds half
        // a VSync interval, wake earlier so we don't blow past beat `divisor_`.
        const double skipped_beats = static_cast<double>(divisor_ - 1) * base_dt_;
        const double excess_cpu = std::max(0.0, ema_cpu_sec_ - base_dt_ * 0.50);
        return std::max(0.0, skipped_beats + 0.0015 - excess_cpu);
    }

    // Feed completed animating-frame timings to update the adaptive gear state.
    void observe_frame(double raw_dt,
                       double cpu_sec,
                       double active_sec,
                       bool missed_beat,
                       bool vsync_broken) noexcept {
        idle_sec_ = 0.0;
        const double clamped_cpu = std::clamp(cpu_sec, 0.0, 0.20);
        const double clamped_active = std::clamp(active_sec, 0.0, 0.20);
        ema_cpu_sec_ = (ema_cpu_sec_ <= 0.0) ? clamped_cpu : (0.80 * ema_cpu_sec_ + 0.20 * clamped_cpu);
        ema_active_sec_ =
            (ema_active_sec_ <= 0.0) ? clamped_active : (0.80 * ema_active_sec_ + 0.20 * clamped_active);

        const double paced = paced_dt();
        const bool heavy_cpu = (cpu_sec > paced * 0.85);
        const bool over_budget = missed_beat || heavy_cpu || (raw_dt > paced * 1.38);

        if (over_budget) {
            good_sec_ = 0.0;
            // Severe stalls (>2.5x paced) count double so we drop gear immediately.
            miss_score_ += (raw_dt > paced * 2.30) ? 2.0 : 1.0;
            if (miss_score_ >= 2.0 && divisor_ < max_divisor()) {
                const int target =
                    std::clamp(static_cast<int>(std::ceil(raw_dt / base_dt_ - 0.15)),
                               divisor_ + 1, max_divisor());
                divisor_ = target;
                miss_score_ = 0.0;
                good_sec_ = 0.0;
                hold_sec_ = 0.50;
            }
            return;
        }

        // Clean frame on target beat: decay leaky miss score slowly.
        miss_score_ = std::max(0.0, miss_score_ - 0.25);

        if (divisor_ <= 1) return;

        // Asymmetric hysteresis: hold new gear briefly before testing for upshift.
        if (hold_sec_ > 0.0) {
            hold_sec_ = std::max(0.0, hold_sec_ - paced);
            return;
        }

        // Require real CPU + GPU headroom for the faster gear before upshifting.
        const double faster_dt = base_dt_ * static_cast<double>(divisor_ - 1);
        const bool cpu_fits_faster = (ema_cpu_sec_ <= faster_dt * 0.60) && (cpu_sec <= faster_dt * 0.70);
        const bool frame_clean = (raw_dt <= paced * 1.15);
        // Under software pacing, active_sec is pure CPU+GPU work (no VSync wait);
        // under hardware VSync, active_sec <= base_dt_ * 1.08 means the GPU didn't spill a beat.
        const bool gpu_fits_faster =
            vsync_broken ? (ema_active_sec_ <= faster_dt * 0.72)
                         : (active_sec <= std::max(base_dt_ * 1.08, faster_dt * 0.90));

        if (cpu_fits_faster && frame_clean && gpu_fits_faster) {
            good_sec_ += paced;
            if (good_sec_ >= 0.85) {
                --divisor_;
                good_sec_ = 0.0;
                miss_score_ = 0.0;
                hold_sec_ = 0.40;
            }
        } else {
            good_sec_ = std::max(0.0, good_sec_ - paced * 0.5);
        }
    }

    // Called while idle (not animating): preserves gear across short pauses between
    // scroll flicks, then resets smoothly back to 1x after ~2 seconds of idle.
    void on_idle(double elapsed_sec) noexcept {
        if (elapsed_sec <= 0.0) return;
        idle_sec_ += elapsed_sec;
        miss_score_ = 0.0;
        if (idle_sec_ >= 2.0 && divisor_ > 1) {
            divisor_ = 1;
            good_sec_ = 0.0;
            hold_sec_ = 0.0;
            ema_cpu_sec_ = 0.0;
            ema_active_sec_ = 0.0;
        }
    }

    void reset() noexcept {
        divisor_ = 1;
        miss_score_ = 0.0;
        good_sec_ = 0.0;
        hold_sec_ = 0.0;
        idle_sec_ = 0.0;
        ema_cpu_sec_ = 0.0;
        ema_active_sec_ = 0.0;
    }

private:
    double base_dt_ = 1.0 / 60.0;
    int divisor_ = 1;
    double miss_score_ = 0.0;
    double good_sec_ = 0.0;
    double hold_sec_ = 0.0;
    double idle_sec_ = 0.0;
    double ema_cpu_sec_ = 0.0;
    double ema_active_sec_ = 0.0;
};

} // namespace kujira
