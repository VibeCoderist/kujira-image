#include "views/StripReaderView.hpp"
#include "core/I18n.hpp"
#include "platform/Platform.hpp"
#include "ui/FontManager.hpp"
#include "ui/MouseState.hpp"
#include "ui/Theme.hpp"

#include <algorithm>
#include <cmath>

namespace kujira {

StripReaderView::StripReaderView() : pool_(2) {
    scrollbar_.set_on_scroll([this](double pos) {
        if (direction_ == StripDirection::HorizontalRTL) {
            double max_x = std::max(0.0, compute_total_width(last_viewport_) - last_viewport_.w);
            scroll_x_ = std::clamp(max_x - pos, 0.0, max_x);
        } else if (direction_ == StripDirection::Horizontal) {
            scroll_x_ = pos;
        } else {
            scroll_y_ = pos;
        }
        scroll_vel_ = 0.0;
        wheel_smooth_active_ = false;
    });
}

StripReaderView::~StripReaderView() {
    shutdown();
}

void StripReaderView::shutdown() {
    pool_.shutdown();
    close();
}

void StripReaderView::open(std::string title,
                           std::vector<MediaKey> pages,
                           float initial_zoom,
                           int initial_dimmer,
                           StripDirection initial_direction,
                           int initial_page_margin) {
    close();
    title_ = std::move(title);
    pages_.reserve(pages.size());
    for (auto& mk : pages) {
        PageSlot slot;
        slot.key = std::move(mk);
        pages_.push_back(std::move(slot));
    }
    direction_ = initial_direction;
    page_margin_ = std::clamp(initial_page_margin, 0, 120);
    scrollbar_.set_horizontal(is_horizontal());
    scroll_x_ = 0.0;
    scroll_y_ = 0.0;
    scroll_vel_ = 0.0;
    pan_dragging_ = false;
    autoscroll_.active = false;
    zoom_ = std::clamp(static_cast<double>(initial_zoom), 0.4, 2.5);
    dimmer_alpha_ = std::clamp(initial_dimmer, 0, 210);
    current_page_ = 0;
    last_first_vis_ = 0;
    last_last_vis_ = 0;
    has_layout_viewport_ = false;
}

void StripReaderView::close() {
    session_id_.fetch_add(1, std::memory_order_acq_rel);
    pool_.bump_generation();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ready_.clear();
    }
    for (auto& p : pages_) {
        if (p.texture) {
            SDL_DestroyTexture(p.texture);
            p.texture = nullptr;
        }
    }
    pages_.clear();
    queued_count_ = 0;
    live_textures_ = 0;
    live_tex_set_.clear();
    ++layout_version_;
    title_.clear();
    current_page_ = 0;
    last_first_vis_ = 0;
    last_last_vis_ = 0;
    pan_dragging_ = false;
    autoscroll_.active = false;
    has_layout_viewport_ = false;
}

void StripReaderView::set_direction(StripDirection dir) {
    if (direction_ == dir) return;
    int keep_page = std::clamp(current_page_, 0, std::max(0, static_cast<int>(pages_.size()) - 1));
    direction_ = dir;
    scrollbar_.set_horizontal(is_horizontal());
    scroll_vel_ = 0.0;
    pan_dragging_ = false;
    autoscroll_.active = false;
    jump_to_page(keep_page);
}

void StripReaderView::jump_to_page(int zero_based_page) {
    if (pages_.empty()) {
        scroll_x_ = 0.0;
        scroll_y_ = 0.0;
        current_page_ = 0;
        return;
    }
    int idx_i = std::clamp(zero_based_page, 0, static_cast<int>(pages_.size()) - 1);
    size_t idx = static_cast<size_t>(idx_i);
    current_page_ = idx_i;
    scroll_vel_ = 0.0;
    wheel_smooth_active_ = false;

    if (is_horizontal()) {
        scroll_y_ = 0.0;
        double dist = page_left_at(idx, last_viewport_, zoom_);
        double pw = page_width_at(idx, last_viewport_, zoom_);
        scroll_x_ = dist + pw * 0.5 - last_viewport_.w * 0.35;
    } else {
        scroll_x_ = 0.0;
        double top = page_top_at(idx, last_viewport_, zoom_);
        double ph = page_height_at(idx, last_viewport_, zoom_);
        scroll_y_ = top + ph * 0.5 - last_viewport_.h * 0.35;
    }
    clamp_scroll(last_viewport_);
    has_layout_viewport_ = true;
}

void StripReaderView::set_page_margin(int margin_px) {
    int clamped = std::clamp(margin_px, 0, 120);
    if (clamped == page_margin_) return;
    int keep_page = std::clamp(current_page_, 0, std::max(0, static_cast<int>(pages_.size()) - 1));
    double old_start = 0.0;
    if (!pages_.empty()) {
        old_start = is_horizontal()
                        ? page_left_at(static_cast<size_t>(keep_page), last_viewport_, zoom_)
                        : page_top_at(static_cast<size_t>(keep_page), last_viewport_, zoom_);
    }
    page_margin_ = clamped;
    if (!pages_.empty()) {
        double new_start = is_horizontal()
                               ? page_left_at(static_cast<size_t>(keep_page), last_viewport_, zoom_)
                               : page_top_at(static_cast<size_t>(keep_page), last_viewport_, zoom_);
        if (is_horizontal()) {
            scroll_x_ += (new_start - old_start);
        } else {
            scroll_y_ += (new_start - old_start);
        }
        clamp_scroll(last_viewport_);
    }
}

std::string StripReaderView::page_subtitle() const {
    if (pages_.empty()) return "0 / 0";
    return tr_fmt("strip.page", std::to_string(current_page_ + 1), std::to_string(pages_.size()));
}

double StripReaderView::base_page_width(const Rect& viewport) const noexcept {
    return std::min(static_cast<double>(std::max(320, viewport.w - 32)), 980.0);
}

double StripReaderView::base_page_height(const Rect& viewport) const noexcept {
    return static_cast<double>(std::max(240, viewport.h - 28));
}

double StripReaderView::page_height_at(size_t index, const Rect& viewport, double z) const noexcept {
    if (index >= pages_.size()) return 0.0;
    const auto& p = pages_[index];
    const double bw = base_page_width(viewport) * z;
    return bw * (static_cast<double>(p.h) / static_cast<double>(std::max(1, p.w)));
}

double StripReaderView::page_width_at(size_t index, const Rect& viewport, double z) const noexcept {
    if (index >= pages_.size()) return 0.0;
    const auto& p = pages_[index];
    const double bh = base_page_height(viewport) * z;
    return bh * (static_cast<double>(p.w) / static_cast<double>(std::max(1, p.h)));
}

double StripReaderView::page_top_at(size_t index, const Rect& viewport, double z) const noexcept {
    double cur_y = 12.0;
    const double gap = static_cast<double>(page_margin_);
    const size_t lim = std::min(index, pages_.size());
    for (size_t i = 0; i < lim; ++i) {
        cur_y += page_height_at(i, viewport, z) + gap;
    }
    return cur_y;
}

double StripReaderView::page_left_at(size_t index, const Rect& viewport, double z) const noexcept {
    double cur_x = 12.0;
    const double gap = static_cast<double>(page_margin_);
    const size_t lim = std::min(index, pages_.size());
    for (size_t i = 0; i < lim; ++i) {
        cur_x += page_width_at(i, viewport, z) + gap;
    }
    return cur_x;
}

void StripReaderView::set_zoom(float z) {
    set_zoom(z, last_viewport_, -1.0, false);
}

void StripReaderView::set_zoom(float z, const Rect& viewport, double anchor_pos_in_vp, bool notify) {
    sync_viewport(viewport);
    const double new_zoom = std::clamp(static_cast<double>(z), 0.4, 2.5);
    const double old_zoom = zoom_;
    if (std::abs(new_zoom - old_zoom) < 1e-5) return;

    if (pages_.empty()) {
        zoom_ = new_zoom;
        if (notify && callbacks_.on_zoom_changed) callbacks_.on_zoom_changed(static_cast<float>(zoom_));
        return;
    }

    const double gap = static_cast<double>(page_margin_);

    if (is_horizontal()) {
        const double raw_ax = (anchor_pos_in_vp >= 0.0)
                                  ? std::clamp(anchor_pos_in_vp, 0.0, static_cast<double>(std::max(1, viewport.w)))
                                  : static_cast<double>(viewport.w) * 0.5;
        const double ax = (direction_ == StripDirection::HorizontalRTL)
                              ? (static_cast<double>(viewport.w) - raw_ax)
                              : raw_ax;
        const double doc_x = scroll_x_ + ax;

        size_t anchor_idx = pages_.size() - 1;
        double anchor_frac = 1.0;
        double cur_x = 12.0;
        for (size_t i = 0; i < pages_.size(); ++i) {
            double pw = page_width_at(i, viewport, old_zoom);
            if (doc_x < cur_x + pw + gap || i + 1 == pages_.size()) {
                anchor_idx = i;
                anchor_frac = (doc_x - cur_x) / std::max(1.0, pw);
                break;
            }
            cur_x += pw + gap;
        }

        zoom_ = new_zoom;
        const double new_left = page_left_at(anchor_idx, viewport, new_zoom);
        const double new_pw = page_width_at(anchor_idx, viewport, new_zoom);
        scroll_x_ = new_left + anchor_frac * new_pw - ax;
        scroll_y_ *= (new_zoom / old_zoom);
        scroll_vel_ = 0.0;
        clamp_scroll(viewport);
    } else {
        const double ay = (anchor_pos_in_vp >= 0.0)
                              ? std::clamp(anchor_pos_in_vp, 0.0, static_cast<double>(std::max(1, viewport.h)))
                              : static_cast<double>(viewport.h) * 0.5;
        const double doc_y = scroll_y_ + ay;

        size_t anchor_idx = pages_.size() - 1;
        double anchor_frac = 1.0;
        double cur_y = 12.0;
        for (size_t i = 0; i < pages_.size(); ++i) {
            double ph = page_height_at(i, viewport, old_zoom);
            if (doc_y < cur_y + ph + gap || i + 1 == pages_.size()) {
                anchor_idx = i;
                anchor_frac = (doc_y - cur_y) / std::max(1.0, ph);
                break;
            }
            cur_y += ph + gap;
        }

        zoom_ = new_zoom;
        const double new_top = page_top_at(anchor_idx, viewport, new_zoom);
        const double new_ph = page_height_at(anchor_idx, viewport, new_zoom);
        scroll_y_ = new_top + anchor_frac * new_ph - ay;
        scroll_x_ *= (new_zoom / old_zoom);
        scroll_vel_ = 0.0;
        clamp_scroll(viewport);
    }

    if (notify && callbacks_.on_zoom_changed) {
        callbacks_.on_zoom_changed(static_cast<float>(zoom_));
    }
}

void StripReaderView::set_dimmer(int alpha, bool notify) noexcept {
    int clamped = std::clamp(alpha, 0, 210);
    if (clamped != dimmer_alpha_) {
        dimmer_alpha_ = clamped;
        if (notify && callbacks_.on_dimmer_changed) callbacks_.on_dimmer_changed(dimmer_alpha_);
    }
}

void StripReaderView::adjust_dimmer(int delta) noexcept {
    set_dimmer(dimmer_alpha_ + delta, true);
}

void StripReaderView::ensure_totals(const Rect& viewport) const noexcept {
    const double bw = base_page_width(viewport) * zoom_;
    const double bh = base_page_height(viewport) * zoom_;
    const double margin = static_cast<double>(page_margin_);
    if (totals_valid_ && totals_bw_ == bw && totals_bh_ == bh && totals_zoom_ == zoom_ &&
        totals_margin_ == margin && totals_version_ == layout_version_) {
        return;
    }
    double total_h = 12.0;
    double total_w = 12.0;
    for (size_t i = 0; i < pages_.size(); ++i) {
        const auto& p = pages_[i];
        total_h += bw * (static_cast<double>(p.h) / static_cast<double>(std::max(1, p.w)));
        total_w += bh * (static_cast<double>(p.w) / static_cast<double>(std::max(1, p.h)));
        if (i + 1 < pages_.size()) {
            total_h += margin;
            total_w += margin;
        }
    }
    total_h_cache_ = total_h + 12.0;
    total_w_cache_ = total_w + 12.0;
    totals_valid_ = true;
    totals_bw_ = bw;
    totals_bh_ = bh;
    totals_zoom_ = zoom_;
    totals_margin_ = margin;
    totals_version_ = layout_version_;
}

double StripReaderView::compute_total_height(const Rect& viewport) const noexcept {
    ensure_totals(viewport);
    return total_h_cache_;
}

double StripReaderView::compute_total_width(const Rect& viewport) const noexcept {
    ensure_totals(viewport);
    return total_w_cache_;
}

void StripReaderView::sync_scrollbar(const Rect& viewport, double pos, double total) {
    const bool horiz = is_horizontal();
    scrollbar_.set_horizontal(horiz);
    const int sb = kScrollBarThicknessStrip;
    if (horiz) {
        const double max_x = std::max(0.0, total - viewport.w);
        const double sb_pos = (direction_ == StripDirection::HorizontalRTL) ? (max_x - pos) : pos;
        scrollbar_.set_bounds(Rect{viewport.x, viewport.y + viewport.h - sb, viewport.w, sb});
        scrollbar_.set_metrics(sb_pos, viewport.w, total);
    } else {
        scrollbar_.set_bounds(Rect{viewport.x + viewport.w - sb, viewport.y, sb, viewport.h});
        scrollbar_.set_metrics(pos, viewport.h, total);
    }
}

void StripReaderView::sync_viewport(const Rect& viewport) noexcept {
    if (viewport.w <= 0 || viewport.h <= 0) return;
    if (!has_layout_viewport_) {
        last_viewport_ = viewport;
        has_layout_viewport_ = true;
        return;
    }
    if (viewport.w == last_viewport_.w && viewport.h == last_viewport_.h) {
        last_viewport_ = viewport;
        return;
    }

    if (!pages_.empty()) {
        const Rect old_vp = last_viewport_;
        const bool horiz = is_horizontal();
        const double gap = static_cast<double>(page_margin_);
        const double old_axis = static_cast<double>(horiz ? old_vp.w : old_vp.h) * 0.5;
        const double new_axis = static_cast<double>(horiz ? viewport.w : viewport.h) * 0.5;
        const double doc_pos = (horiz ? scroll_x_ : scroll_y_) + old_axis;

        size_t anchor_idx = pages_.size() - 1;
        double anchor_frac = 1.0;
        double cur = 12.0;
        for (size_t i = 0; i < pages_.size(); ++i) {
            const double ext = page_extent_at(i, old_vp, zoom_);
            if (doc_pos < cur + ext + gap || i + 1 == pages_.size()) {
                anchor_idx = i;
                anchor_frac = (doc_pos - cur) / std::max(1.0, ext);
                break;
            }
            cur += ext + gap;
        }

        const double new_origin = page_origin_at(anchor_idx, viewport, zoom_);
        const double new_ext = page_extent_at(anchor_idx, viewport, zoom_);
        if (horiz) {
            scroll_x_ = new_origin + anchor_frac * new_ext - new_axis;
        } else {
            scroll_y_ = new_origin + anchor_frac * new_ext - new_axis;
        }
        const double old_bc = horiz ? base_page_height(old_vp) : base_page_width(old_vp);
        const double new_bc = horiz ? base_page_height(viewport) : base_page_width(viewport);
        if (old_bc > 1.0) {
            if (horiz) {
                scroll_y_ *= (new_bc / old_bc);
            } else {
                scroll_x_ *= (new_bc / old_bc);
            }
        }
    }

    last_viewport_ = viewport;
    clamp_scroll(viewport);
}

void StripReaderView::clamp_scroll(const Rect& viewport) noexcept {
    const bool horiz = is_horizontal();

    // Primary axis: full-range scroll over the whole strip.
    const double total = horiz ? compute_total_width(viewport) : compute_total_height(viewport);
    const int vp_main = horiz ? viewport.w : viewport.h;
    const double max_main = std::max(0.0, total - vp_main);
    if (horiz) {
        scroll_x_ = std::clamp(scroll_x_, 0.0, max_main);
    } else {
        scroll_y_ = std::clamp(scroll_y_, 0.0, max_main);
    }

    // Cross axis: pan the single oversized page around the viewport centre.
    const int vp_cross = horiz ? viewport.h : viewport.w;
    const double content_cross =
        (horiz ? base_page_height(viewport) : base_page_width(viewport)) * zoom_;
    const double usable_cross = std::max(1.0, static_cast<double>(vp_cross - kScrollBarThicknessStrip));
    double& cross = horiz ? scroll_y_ : scroll_x_;
    if (content_cross <= usable_cross) {
        cross = 0.0;
    } else {
        const double max_cross = (content_cross - usable_cross) * 0.5;
        cross = std::clamp(cross, -max_cross, max_cross);
    }
}

int StripReaderView::pump_decoded_pages(SDL_Renderer* r, const Rect& viewport) {
    if (!r) return 0;
    const bool coasting = (std::abs(scroll_vel_) > 0.5);
    // Never upload more than 1 full page per frame (prevents 30-47ms multi-upload VSync stalls)
    const int max_uploads = 1;
    const int vis_lo = std::max(0, last_first_vis_);
    const int vis_hi = last_last_vis_;
    std::deque<DecodedPage> deferred;
    int uploaded = 0;
    while (uploaded < max_uploads) {
        DecodedPage dp;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (ready_.empty()) break;
            dp = std::move(ready_.front());
            ready_.pop_front();
        }
        if (dp.session != session_id_.load(std::memory_order_acquire) ||
            dp.index >= pages_.size()) continue;
        // While momentum coasting, only upload pages actually visible on screen right now;
        // off-screen prefetched pages stay decoded in RAM and upload 1/frame once settled!
        if (coasting) {
            const int idx_i = static_cast<int>(dp.index);
            if (idx_i < vis_lo || idx_i > vis_hi) {
                deferred.push_back(std::move(dp));
                continue;
            }
        }
        auto& slot = pages_[dp.index];
        slot.queued = false;
        --queued_count_;
        if (!dp.surface) {
            slot.failed = true;
            continue;
        }

        const bool horiz = is_horizontal();
        const double old_pos = horiz ? page_left_at(dp.index, viewport, zoom_)
                                     : page_top_at(dp.index, viewport, zoom_);
        const double old_span = horiz ? page_width_at(dp.index, viewport, zoom_)
                                      : page_height_at(dp.index, viewport, zoom_);

        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        SDL_Texture* tex = SDL_CreateTextureFromSurface(r, dp.surface.get());
        if (tex) {
            if (slot.texture) {
                SDL_DestroyTexture(slot.texture);
                live_tex_set_.erase(dp.index);
                --live_textures_;
            }
            slot.texture = tex;
            slot.w = dp.surface->w;
            slot.h = dp.surface->h;
            slot.has_real_dims = true;
            ++live_textures_;
            live_tex_set_.insert(dp.index);
            ++layout_version_; // real page dims changed → invalidate cached strip totals

            // Keep viewport steady if a page before the current view changed size on load
            const double new_span = horiz ? page_width_at(dp.index, viewport, zoom_)
                                          : page_height_at(dp.index, viewport, zoom_);
            if (horiz) {
                if (old_pos + old_span <= scroll_x_ + viewport.w * 0.35 &&
                    std::abs(new_span - old_span) > 0.5) {
                    scroll_x_ += (new_span - old_span);
                    clamp_scroll(viewport);
                }
            } else {
                if (old_pos + old_span <= scroll_y_ + viewport.h * 0.35 &&
                    std::abs(new_span - old_span) > 0.5) {
                    scroll_y_ += (new_span - old_span);
                    clamp_scroll(viewport);
                }
            }
            ++uploaded;
        } else {
            slot.failed = true;
        }
    }
    if (!deferred.empty()) {
        std::lock_guard<std::mutex> lock(mutex_);
        while (!deferred.empty()) {
            ready_.push_front(std::move(deferred.back()));
            deferred.pop_back();
        }
    }
    return uploaded;
}

bool StripReaderView::handle_event(const SDL_Event& e, const Rect& viewport) {
    sync_viewport(viewport);
    if (is_horizontal()) {
        sync_scrollbar(viewport, scroll_x_, compute_total_width(viewport));
    } else {
        sync_scrollbar(viewport, scroll_y_, compute_total_height(viewport));
    }

    if (handle_chrome_input(e, viewport)) return true;
    if (handle_wheel_pan_input(e, viewport)) return true;
    if (handle_touch_input(e, viewport)) return true;
    if (handle_key_input(e, viewport)) return true;
    return false;
}

bool StripReaderView::handle_chrome_input(const SDL_Event& e, const Rect& viewport) {
    if (autoscroll_.active) {
        if (e.type == SDL_MOUSEMOTION) {
            autoscroll_.cur_x = e.motion.x;
            autoscroll_.cur_y = e.motion.y;
            return true;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_FINGERDOWN) {
            autoscroll_.active = false;
            return true;
        }
        if (e.type == SDL_MOUSEWHEEL) {
            autoscroll_.active = false;
        }
    }

    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_MIDDLE &&
        viewport.contains(e.button.x, e.button.y)) {
        autoscroll_.active = true;
        autoscroll_.origin_x = e.button.x;
        autoscroll_.origin_y = e.button.y;
        autoscroll_.cur_x = e.button.x;
        autoscroll_.cur_y = e.button.y;
        scroll_vel_ = 0.0;
        touch_coasting_ = false;
        pan_dragging_ = false;
        pan_drag_from_touch_ = false;
        return true;
    }

    if (scrollbar_.handle_event(e)) {
        return true;
    }
    return false;
}

bool StripReaderView::handle_wheel_pan_input(const SDL_Event& e, const Rect& viewport) {
    const bool horiz = is_horizontal();
    const bool rtl = (direction_ == StripDirection::HorizontalRTL);
    if (e.type == SDL_MOUSEWHEEL) {
        const double raw_wy = (e.wheel.preciseY != 0.0f)
                                  ? static_cast<double>(e.wheel.preciseY)
                                  : static_cast<double>(e.wheel.y);
        const double raw_wx = (e.wheel.preciseX != 0.0f)
                                  ? static_cast<double>(e.wheel.preciseX)
                                  : static_cast<double>(e.wheel.x);
        if (platform::is_ctrl_pressed()) {
            if (std::abs(raw_wy) > 1e-6) {
                const MouseState mouse = mouse_state();
                const double wy = reverse_zoom_ ? -raw_wy : raw_wy;
                const double factor = std::pow(1.14, wy);
                double anchor = horiz ? static_cast<double>(mouse.x - viewport.x)
                                      : static_cast<double>(mouse.y - viewport.y);
                set_zoom(static_cast<float>(zoom_ * factor), viewport, anchor, true);
            }
            return true;
        }
        // Normal vertical wheel advances smoothly along the reading direction (down / right / left-for-RTL)
        double delta = 0.0;
        if (rtl) {
            delta = -raw_wx - raw_wy;
        } else if (horiz) {
            delta = raw_wx - raw_wy;
        } else {
            delta = -raw_wy;
        }
        if (reverse_scroll_) delta = -delta;
        const bool has_fractional =
            (std::abs(raw_wy - std::round(raw_wy)) > 1e-4) ||
            (std::abs(raw_wx - std::round(raw_wx)) > 1e-4) ||
            (std::abs(raw_wy) > 0.0 && std::abs(raw_wy) < 0.99) ||
            (std::abs(raw_wx) > 0.0 && std::abs(raw_wx) < 0.99);
        const bool is_touchpad =
            (platform::current_scroll_source() == platform::ScrollInputSource::Touchpad) ||
            has_fractional;
        const double total = horiz ? compute_total_width(viewport) : compute_total_height(viewport);
        const int vp_main = horiz ? viewport.w : viewport.h;
        const double max_main = std::max(0.0, total - vp_main);
        const double cur_main = horiz ? scroll_x_ : scroll_y_;
        if (!wheel_smooth_active_) {
            wheel_target_ = cur_main;
            scroll_vel_ = 0.0;
        }
        double step_px = 0.0;
        if (is_touchpad) {
            // Velocity-based acceleration + fast 48 rad/s spring to smooth X11-to-VSync event cadence
            // without perceptible momentum.
            const uint32_t now_ms = SDL_GetTicks();
            const uint32_t gap_ms = (tp_wheel_last_ms_ > 0 && now_ms >= tp_wheel_last_ms_)
                                        ? (now_ms - tp_wheel_last_ms_)
                                        : 200;
            if (gap_ms > 180) tp_wheel_vel_ema_ = 0.0;
            const double dt = std::clamp(static_cast<double>(gap_ms) / 1000.0, 0.005, 0.25);
            tp_wheel_last_ms_ = now_ms;
            const double inst_v = std::abs(delta) / dt;
            tp_wheel_vel_ema_ = (tp_wheel_vel_ema_ < 0.01)
                                    ? inst_v
                                    : (0.55 * tp_wheel_vel_ema_ + 0.45 * inst_v);
            constexpr double kAccelKnee = 6.0;
            const double accel_gain =
                (tp_wheel_vel_ema_ > kAccelKnee)
                    ? (1.0 + static_cast<double>(touchpad_accel_) * ((tp_wheel_vel_ema_ - kAccelKnee) / 24.0))
                    : 1.0;
            step_px = delta * accel_gain * 68.0 * static_cast<double>(touchpad_speed_);
            wheel_omega_ = 48.0;
        } else {
            step_px = delta * 128.0 * static_cast<double>(wheel_speed_);
            wheel_omega_ = 18.0;
        }
        wheel_target_ = std::clamp(wheel_target_ + step_px, 0.0, max_main);
        wheel_smooth_active_ = true;
        touch_coasting_ = false;
        return true;
    }

    const bool native_touch_owns_mouse =
        (touch_tracker_.active_count() > 0 || touch_tracker_.seen_any_finger());

    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT &&
        !(e.button.which == SDL_TOUCH_MOUSEID && native_touch_owns_mouse) &&
        viewport.contains(e.button.x, e.button.y)) {
        pan_dragging_ = true;
        pan_drag_from_touch_ = (e.button.which == SDL_TOUCH_MOUSEID);
        pan_last_x_ = e.button.x;
        pan_last_y_ = e.button.y;
        scroll_vel_ = 0.0;
        wheel_smooth_active_ = false;
        touch_coasting_ = false;
        touch_vel_ema_ = 0.0;
        touch_last_ms_ = SDL_GetTicks();
        return true;
    }

    if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
        if (pan_dragging_) {
            const bool from_touch = pan_drag_from_touch_;
            pan_dragging_ = false;
            pan_drag_from_touch_ = false;
            const uint32_t now_ms = SDL_GetTicks();
            const bool fresh = (touch_last_ms_ == 0 || (now_ms - touch_last_ms_) <= 140);
            const double min_vel = from_touch ? 60.0 : 120.0;
            if (fresh && touch_momentum_ > 0.05f && std::abs(touch_vel_ema_) > min_vel) {
                scroll_vel_ = std::clamp(
                    touch_vel_ema_ * static_cast<double>(touch_momentum_) * 1.22,
                    -18000.0, 18000.0);
                touch_coasting_ = true;
            }
            touch_vel_ema_ = 0.0;
            return true;
        }
    }

    if (e.type == SDL_MOUSEMOTION && pan_dragging_ &&
        !(e.motion.which == SDL_TOUCH_MOUSEID && native_touch_owns_mouse)) {
        int dx = e.motion.x - pan_last_x_;
        int dy = e.motion.y - pan_last_y_;
        pan_last_x_ = e.motion.x;
        pan_last_y_ = e.motion.y;
        scroll_x_ += rtl ? dx : -dx;
        scroll_y_ -= dy;
        const double primary_delta = horiz ? static_cast<double>(rtl ? dx : -dx)
                                           : static_cast<double>(-dy);
        const uint32_t now_ms = SDL_GetTicks();
        const double dt = (touch_last_ms_ > 0 && now_ms > touch_last_ms_)
                              ? std::clamp(static_cast<double>(now_ms - touch_last_ms_) / 1000.0,
                                           0.004, 0.08)
                              : 0.016;
        touch_last_ms_ = now_ms;
        const double inst_v = primary_delta / dt;
        touch_vel_ema_ = (std::abs(touch_vel_ema_) < 1.0)
                             ? inst_v
                             : (0.40 * touch_vel_ema_ + 0.60 * inst_v);
        clamp_scroll(viewport);
        return true;
    }
    return false;
}

bool StripReaderView::handle_touch_input(const SDL_Event& e, const Rect& viewport) {
    const bool horiz = is_horizontal();
    const bool rtl = (direction_ == StripDirection::HorizontalRTL);
    const int win_w = viewport.x + viewport.w;
    const int win_h = viewport.y + viewport.h;

    if (e.type == SDL_FINGERDOWN) {
        touch_tracker_.on_finger_down(e.tfinger.fingerId, e.tfinger.x, e.tfinger.y, win_w, win_h);
        scroll_vel_ = 0.0;
        wheel_smooth_active_ = false;
        touch_coasting_ = false;
        pan_dragging_ = false;
        pan_drag_from_touch_ = false;
        touch_vel_ema_ = 0.0;
        touch_last_ms_ = SDL_GetTicks();
        return true;
    }

    if (e.type == SDL_FINGERMOTION) {
        double dx_norm = 0.0, dy_norm = 0.0, scale = 1.0, cx_px = 0.0, cy_px = 0.0;
        const bool got_pinch = touch_tracker_.on_finger_motion(
            e.tfinger.fingerId, e.tfinger.x, e.tfinger.y, e.tfinger.dx, e.tfinger.dy,
            win_w, win_h, dx_norm, dy_norm, scale, cx_px, cy_px);
        if (touch_tracker_.active_count() >= 2) {
            scroll_vel_ = 0.0;
            touch_coasting_ = false;
            touch_vel_ema_ = 0.0;
            if (got_pinch) {
                double anchor = horiz ? (cx_px - viewport.x) : (cy_px - viewport.y);
                set_zoom(static_cast<float>(zoom_ * scale), viewport, anchor, true);
            }
            return true;
        }
        const double dx_px = dx_norm * static_cast<double>(win_w);
        const double dy_px = dy_norm * static_cast<double>(win_h);
        scroll_x_ += rtl ? dx_px : -dx_px;
        scroll_y_ -= dy_px;

        const double primary_delta = horiz ? (rtl ? dx_px : -dx_px) : -dy_px;
        const uint32_t now_ms = SDL_GetTicks();
        const double dt = (touch_last_ms_ > 0 && now_ms > touch_last_ms_)
                              ? std::clamp(static_cast<double>(now_ms - touch_last_ms_) / 1000.0,
                                           0.004, 0.08)
                              : 0.016;
        touch_last_ms_ = now_ms;
        const double inst_v = primary_delta / dt;
        touch_vel_ema_ = (std::abs(touch_vel_ema_) < 1.0)
                             ? inst_v
                             : (0.40 * touch_vel_ema_ + 0.60 * inst_v);
        clamp_scroll(viewport);
        return true;
    }

    if (e.type == SDL_FINGERUP) {
        const int count = touch_tracker_.on_finger_up(e.tfinger.fingerId, win_w, win_h);
        if (count == 0) {
            const uint32_t now_ms = SDL_GetTicks();
            const bool fresh = (touch_last_ms_ == 0 || (now_ms - touch_last_ms_) <= 140);
            if (fresh && touch_momentum_ > 0.05f && std::abs(touch_vel_ema_) > 60.0) {
                scroll_vel_ = std::clamp(
                    touch_vel_ema_ * static_cast<double>(touch_momentum_) * 1.22,
                    -18000.0, 18000.0);
                touch_coasting_ = true;
            }
            touch_vel_ema_ = 0.0;
        }
        return true;
    }

    if (e.type == SDL_MULTIGESTURE) {
        // Fallback for devices that emit SDL_MULTIGESTURE without individual SDL_FINGER* contacts
        if (touch_tracker_.active_count() < 2 &&
            e.mgesture.numFingers >= 2 && std::abs(e.mgesture.dDist) > 0.0005f) {
            scroll_vel_ = 0.0;
            touch_coasting_ = false;
            touch_vel_ema_ = 0.0;
            double anchor = horiz ? (static_cast<double>(e.mgesture.x) * win_w - viewport.x)
                                  : (static_cast<double>(e.mgesture.y) * win_h - viewport.y);
            double next_zoom = zoom_ + e.mgesture.dDist * zoom_ * 4.5;
            set_zoom(static_cast<float>(next_zoom), viewport, anchor, true);
        }
        return true;
    }
    return false;
}

bool StripReaderView::handle_key_input(const SDL_Event& e, const Rect& viewport) {
    const bool horiz = is_horizontal();
    const bool rtl = (direction_ == StripDirection::HorizontalRTL);

    if (e.type == SDL_KEYDOWN) {
        SDL_Keycode sym = e.key.keysym.sym;
        if ((e.key.keysym.mod & KMOD_NUM) == 0) {
            switch (sym) {
                case SDLK_KP_8: sym = SDLK_UP; break;
                case SDLK_KP_2: sym = SDLK_DOWN; break;
                case SDLK_KP_4: sym = SDLK_LEFT; break;
                case SDLK_KP_6: sym = SDLK_RIGHT; break;
                case SDLK_KP_9: sym = SDLK_PAGEUP; break;
                case SDLK_KP_3: sym = SDLK_PAGEDOWN; break;
                case SDLK_KP_7: sym = SDLK_HOME; break;
                case SDLK_KP_1: sym = SDLK_END; break;
                default: break;
            }
        }
        switch (sym) {
            case SDLK_DOWN:
                if (horiz) {
                    scroll_y_ += 80.0;
                    clamp_scroll(viewport);
                } else {
                    scroll_vel_ += 1120.0;
                }
                return true;
            case SDLK_UP:
                if (horiz) {
                    scroll_y_ -= 80.0;
                    clamp_scroll(viewport);
                } else {
                    scroll_vel_ -= 1120.0;
                }
                return true;
            case SDLK_LEFT:
                if (rtl) {
                    scroll_vel_ += 1120.0; // Advance forward in manga RTL
                } else if (horiz) {
                    scroll_vel_ -= 1120.0;
                } else {
                    scroll_x_ -= 80.0;
                    clamp_scroll(viewport);
                }
                return true;
            case SDLK_RIGHT:
                if (rtl) {
                    scroll_vel_ -= 1120.0; // Step backward in manga RTL
                } else if (horiz) {
                    scroll_vel_ += 1120.0;
                } else {
                    scroll_x_ += 80.0;
                    clamp_scroll(viewport);
                }
                return true;
            case SDLK_SPACE:
            case SDLK_PAGEDOWN:
                if (horiz) scroll_x_ += viewport.w * 0.85;
                else scroll_y_ += viewport.h * 0.85;
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                return true;
            case SDLK_PAGEUP:
                if (horiz) scroll_x_ -= viewport.w * 0.85;
                else scroll_y_ -= viewport.h * 0.85;
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                return true;
            case SDLK_HOME:
                if (horiz) scroll_x_ = 0.0;
                else scroll_y_ = 0.0;
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                return true;
            case SDLK_END:
                if (horiz) scroll_x_ = std::max(0.0, compute_total_width(viewport) - viewport.w);
                else scroll_y_ = std::max(0.0, compute_total_height(viewport) - viewport.h);
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                return true;
            case SDLK_PLUS:
            case SDLK_EQUALS:
            case SDLK_KP_PLUS:
                adjust_dimmer(-15); // Light+: brighter (less dark overlay)
                return true;
            case SDLK_MINUS:
            case SDLK_KP_MINUS:
                adjust_dimmer(15); // Light-: dimmer (more dark overlay)
                return true;
            default:
                break;
        }
    }
    return false;
}


bool StripReaderView::update(double dt_seconds, const Rect& viewport, SDL_Renderer* r) {
    sync_viewport(viewport);
    int uploaded = pump_decoded_pages(r, viewport);

    bool animating = (uploaded > 0);
    if (autoscroll_.active) {
        constexpr double kDeadzone = 16.0;
        const bool horiz = is_horizontal();
        const bool rtl = (direction_ == StripDirection::HorizontalRTL);
        const bool can_x = horiz || (base_page_width(viewport) * zoom_ > std::max(1.0, static_cast<double>(viewport.w - kScrollBarThicknessStrip)) + 1.0);
        const bool can_y = !horiz || (base_page_height(viewport) * zoom_ > std::max(1.0, static_cast<double>(viewport.h - kScrollBarThicknessStrip)) + 1.0);
        const double dx = can_x ? static_cast<double>(autoscroll_.cur_x - autoscroll_.origin_x) : 0.0;
        const double dy = can_y ? static_cast<double>(autoscroll_.cur_y - autoscroll_.origin_y) : 0.0;
        const double dist = std::hypot(dx, dy);
        if (dist > kDeadzone) {
            const double off = dist - kDeadzone;
            const double speed = std::min(4500.0, off * 2.2 + off * off * 0.045);
            const double vx = (dx / dist) * speed;
            const double vy = (dy / dist) * speed;
            if (can_x) {
                scroll_x_ += (rtl ? -vx : vx) * dt_seconds;
            }
            if (can_y) {
                scroll_y_ += vy * dt_seconds;
            }
            clamp_scroll(viewport);
        }
        animating = true;
    } else if (wheel_smooth_active_) {
        const bool horiz = is_horizontal();
        const double total = horiz ? compute_total_width(viewport) : compute_total_height(viewport);
        const int vp_main = horiz ? viewport.w : viewport.h;
        const double max_main = std::max(0.0, total - vp_main);
        wheel_target_ = std::clamp(wheel_target_, 0.0, max_main);
        double& cur_main = horiz ? scroll_x_ : scroll_y_;
        const double omega = wheel_omega_;
        const double disp = cur_main - wheel_target_;
        if (std::abs(disp) <= 0.25 && std::abs(scroll_vel_) <= 1.0) {
            cur_main = wheel_target_;
            scroll_vel_ = 0.0;
            wheel_smooth_active_ = false;
        } else {
            const double decay = std::exp(-omega * dt_seconds);
            const double temp = (scroll_vel_ + omega * disp) * dt_seconds;
            scroll_vel_ = (scroll_vel_ - omega * temp) * decay;
            cur_main = wheel_target_ + (disp + temp) * decay;
            animating = true;
        }
        clamp_scroll(viewport);
    } else if (std::abs(scroll_vel_) > 0.5) {
        // Viscous + constant kinetic (Coulomb) friction: dv/dt = -k*v - c*sign(v)
        // Gives a generous high-speed glide and a crisp, finite-time stop without a long
        // sub-pixel crawl tail where <1 px/frame LCD pixel-boundary stepping becomes visible.
        const double k = touch_coasting_ ? 2.1 : 7.5;
        const double c = touch_coasting_ ? 700.0 : 720.0;
        const double dir = (scroll_vel_ >= 0.0) ? 1.0 : -1.0;
        const double v0 = std::abs(scroll_vel_);
        const double ratio = c / k;
        const double t_stop = std::log(1.0 + v0 / ratio) / k;

        double step = 0.0;
        if (dt_seconds >= t_stop) {
            step = dir * ((v0 - ratio * std::log(1.0 + v0 / ratio)) / k);
            scroll_vel_ = 0.0;
            touch_coasting_ = false;
        } else {
            const double decay = std::exp(-k * dt_seconds);
            step = dir * (((v0 + ratio) * (1.0 - decay) / k) - ratio * dt_seconds);
            const double next_v = (v0 + ratio) * decay - ratio;
            if (next_v <= 0.5) {
                scroll_vel_ = 0.0;
                touch_coasting_ = false;
            } else {
                scroll_vel_ = dir * next_v;
            }
        }

        const double prev_primary = is_horizontal() ? scroll_x_ : scroll_y_;
        if (is_horizontal()) {
            scroll_x_ += step;
        } else {
            scroll_y_ += step;
        }
        clamp_scroll(viewport);
        const double cur_primary = is_horizontal() ? scroll_x_ : scroll_y_;
        if (std::abs(cur_primary - prev_primary) < 1e-6 && std::abs(step) > 0.01) {
            scroll_vel_ = 0.0;
            touch_coasting_ = false;
        }
        animating = true;
    } else {
        scroll_vel_ = 0.0;
        touch_coasting_ = false;
        clamp_scroll(viewport);
    }
    return animating;
}

bool StripReaderView::has_pending_pages() const {
    if (queued_count_ > 0) return true;
    std::lock_guard<std::mutex> lock(mutex_);
    return !ready_.empty();
}

bool StripReaderView::wants_hand_cursor() const noexcept {
    return scrollbar_.wants_hand_cursor() || pan_dragging_;
}

void StripReaderView::render(SDL_Renderer* r,
                             const Rect& viewport,
                             const ThemePalette& theme,
                             FontManager& fonts) {
    sync_viewport(viewport);
    SDL_Rect clip = viewport.to_sdl();
    SDL_RenderSetClipRect(r, &clip);

    if (pages_.empty()) {
        const std::string msg = tr("strip.empty");
        int mw = 0, mh = 0;
        fonts.measure(msg, 16, mw, mh);
        fonts.draw_text(r, msg, viewport.x + (viewport.w - mw) / 2,
                        viewport.y + (viewport.h - mh) / 2, 16, theme.text_muted);
        SDL_RenderSetClipRect(r, nullptr);
        return;
    }

    const bool horiz = is_horizontal();
    const bool rtl = (direction_ == StripDirection::HorizontalRTL);
    const int sb_size = kScrollBarThicknessStrip;
    const double gap = static_cast<double>(page_margin_);
    int first_vis = -1;
    int last_vis = -1;

    // Axis-generic layout: pages advance along the scroll axis (x when horizontal,
    // y when vertical); the cross axis is centred with the secondary scroll as pan.
    const double usable_cross = std::max(1.0, static_cast<double>((horiz ? viewport.h : viewport.w) - sb_size));
    const double cross_base = (horiz ? base_page_height(viewport) : base_page_width(viewport)) * zoom_;
    const double cross_off = static_cast<double>(horiz ? viewport.x : viewport.y);
    const double cross_origin = static_cast<double>(horiz ? viewport.y : viewport.x)
                              + (usable_cross - cross_base) * 0.5 - (horiz ? scroll_y_ : scroll_x_);
    const double axis_len = static_cast<double>(horiz ? viewport.w : viewport.h);
    const double view_mid = (horiz ? scroll_x_ : scroll_y_) + axis_len * 0.35;

    double cur = 12.0;
    for (size_t i = 0; i < pages_.size(); ++i) {
        auto& p = pages_[i];
        const double aspect = horiz
                                  ? static_cast<double>(p.w) / static_cast<double>(std::max(1, p.h))
                                  : static_cast<double>(p.h) / static_cast<double>(std::max(1, p.w));
        const double ext = cross_base * aspect;
        const double screen_main =
            horiz ? (rtl ? cross_off + viewport.w - cur - ext + scroll_x_
                         : cross_off + cur - scroll_x_)
                  : (viewport.y + cur - scroll_y_);

        if (cur <= view_mid && cur + ext >= view_mid) {
            current_page_ = static_cast<int>(i);
        }

        const bool visible = (screen_main + ext >= cross_off - 60 &&
                              screen_main <= cross_off + axis_len + 60);
        if (visible) {
            if (first_vis < 0) first_vis = static_cast<int>(i);
            last_vis = static_cast<int>(i);

            SDL_FRect dst{
                static_cast<float>(horiz ? screen_main : cross_origin),
                static_cast<float>(horiz ? cross_origin : screen_main),
                static_cast<float>(horiz ? ext : cross_base),
                static_cast<float>(horiz ? cross_base : ext),
            };

            if (p.texture) {
                SDL_RenderCopyF(r, p.texture, nullptr, &dst);
            } else {
                Rect box{static_cast<int>(dst.x), static_cast<int>(dst.y),
                         static_cast<int>(dst.w), static_cast<int>(dst.h)};
                ui_draw::fill_rounded_rect(r, box, 6, theme.placeholder_bg);
                std::string label = tr_fmt("strip.loading_page", std::to_string(i + 1));
                int lw = 0, lh = 0;
                fonts.measure(label, 14, lw, lh);
                fonts.draw_text(r, label, box.x + (box.w - lw) / 2, box.y + (box.h - lh) / 2,
                                14, theme.text_muted);
            }
        }

        cur += ext;
        if (i + 1 < pages_.size()) cur += gap;
    }
    const double total_span = cur + 12.0;

    // Windowed loading & unloading around visible pages
    if (first_vis < 0) {
        first_vis = current_page_;
        last_vis = current_page_;
    }
    last_first_vis_ = first_vis;
    last_last_vis_ = last_vis;

    int load_lo = std::max(0, first_vis - 3);
    int load_hi = std::min(static_cast<int>(pages_.size()) - 1, last_vis + 5);
    int keep_lo = std::max(0, first_vis - 12);
    int keep_hi = std::min(static_cast<int>(pages_.size()) - 1, last_vis + 14);

    // Defer synchronous glDeleteTextures eviction while actively coasting unless VRAM budget is high,
    // and destroy at most 1 texture per frame to prevent GPU pipeline flushes.
    const bool allow_evict = (std::abs(scroll_vel_) <= 0.5 && !pan_dragging_) || live_textures_ > 32;
    int evicted_this_frame = 0;

    const uint64_t gen = pool_.current_generation();
    const uint64_t sess = session_id_.load(std::memory_order_acquire);

    // Incremental windowing: only the small load window is inspected (never a full
    // per-page sweep), and eviction targets come from the live-texture index set.
    for (int ii = load_lo; ii <= load_hi; ++ii) {
        auto& slot = pages_[static_cast<size_t>(ii)];
        if (!slot.texture && !slot.queued && !slot.failed) {
            slot.queued = true;
            ++queued_count_;
            MediaKey mk = slot.key;
            int prio = (ii >= first_vis && ii <= last_vis) ? 200 : 100;
            pool_.enqueue(prio, gen, [this, mk, ii, sess]() {
                SurfacePtr surf = image_ops::load_media_surface(mk);
                // Downscale huge multi-megapixel photos on the worker thread so GPU texture
                // uploads stay fast (<3ms) instead of stalling VSync for 15-45ms!
                constexpr int kMaxStripTexDim = 2048;
                if (surf && (surf->w > kMaxStripTexDim || surf->h > kMaxStripTexDim)) {
                    if (SurfacePtr scaled = image_ops::downscale_box(surf.get(), kMaxStripTexDim)) {
                        surf = std::move(scaled);
                    }
                }
                std::lock_guard<std::mutex> lock(mutex_);
                // Drop decodes belonging to an older session (book was closed/reopened
                // while this worker was running) instead of polluting the new one.
                if (session_id_.load(std::memory_order_acquire) != sess) return;
                ready_.push_back(DecodedPage{static_cast<size_t>(ii), sess, std::move(surf)});
            });
        }
    }

    if (allow_evict) {
        auto evict_index = [this](size_t idx) {
            auto& slot = pages_[idx];
            if (slot.texture) {
                SDL_DestroyTexture(slot.texture);
                slot.texture = nullptr;
                --live_textures_;
                live_tex_set_.erase(idx);
            }
        };
        if (keep_lo > 0) {
            auto below = live_tex_set_.lower_bound(static_cast<size_t>(keep_lo));
            if (below != live_tex_set_.begin()) {
                auto it = std::prev(below);
                if (*it < static_cast<size_t>(keep_lo)) {
                    evict_index(*it);
                    ++evicted_this_frame;
                }
            }
        }
        if (evicted_this_frame < 1 && keep_hi + 1 < static_cast<int>(pages_.size())) {
            auto above = live_tex_set_.upper_bound(static_cast<size_t>(keep_hi));
            if (above != live_tex_set_.end()) {
                evict_index(*above);
                ++evicted_this_frame;
            }
        }
    }

    // Optional night-reading dimming overlay
    if (dimmer_alpha_ > 0) {
        ui_draw::fill_rect(r, viewport, Color{0, 0, 0, static_cast<uint8_t>(dimmer_alpha_)});
    }

    // Scrollbar (bottom horizontal in Horizontal/RTL mode, right vertical in Vertical mode)
    if (horiz) {
        sync_scrollbar(viewport, scroll_x_, total_span);
    } else {
        sync_scrollbar(viewport, scroll_y_, total_span);
    }
    scrollbar_.render(r, theme, fonts);

    if (autoscroll_.active) {
        const bool can_x = horiz || (base_page_width(viewport) * zoom_ > std::max(1.0, static_cast<double>(viewport.w - sb_size)) + 1.0);
        const bool can_y = !horiz || (base_page_height(viewport) * zoom_ > std::max(1.0, static_cast<double>(viewport.h - sb_size)) + 1.0);
        const int dx = can_x ? (autoscroll_.cur_x - autoscroll_.origin_x) : 0;
        const int dy = can_y ? (autoscroll_.cur_y - autoscroll_.origin_y) : 0;
        const bool outside = (std::hypot(static_cast<double>(dx), static_cast<double>(dy)) > 16.0);
        const int dir_x = (outside && std::abs(dx) > 6) ? ((dx > 0) ? 1 : -1) : 0;
        const int dir_y = (outside && std::abs(dy) > 6) ? ((dy > 0) ? 1 : -1) : 0;
        ui_draw::draw_autoscroll_indicator(r, autoscroll_.origin_x, autoscroll_.origin_y,
                                           can_x, can_y, dir_x, dir_y, theme);
    }

    SDL_RenderSetClipRect(r, nullptr);
}

} // namespace kujira
