#include "views/GalleryView.hpp"
#include "core/DateTime.hpp"
#include "core/I18n.hpp"
#include "core/Strings.hpp"
#include "core/Utf8.hpp"
#include "media/Exif.hpp"
#include "media/ThumbCache.hpp"
#include "platform/Platform.hpp"
#include "ui/FontManager.hpp"
#include "ui/Theme.hpp"
#include "ui/VectorIcons.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <unordered_map>

namespace kujira {
int32_t epoch_to_month_key(int64_t epoch) noexcept {
    std::tm tm_val{};
    if (!epoch_to_local_tm(epoch, tm_val)) return -1;
    return (tm_val.tm_year + 1900) * 12 + tm_val.tm_mon;
}

GalleryView::GalleryView() {
    scrollbar_.set_on_scroll([this](double y) {
        scroll_y_ = y;
        scroll_vel_ = 0.0;
    });
}

void GalleryView::refresh_has_displayable_images() {
    has_displayable_images_ = false;
    for (const auto& gi : items_) {
        if (is_media_kind(gi.kind) &&
            !(!gi.previews.empty() && gi.previews[0].is_archive_member())) {
            has_displayable_images_ = true;
            break;
        }
    }
}

void GalleryView::set_items(std::vector<GalleryItem> items, bool reset_scroll) {
    items_ = std::move(items);
    item_month_keys_.resize(items_.size());
    for (size_t i = 0; i < items_.size(); ++i) {
        int64_t ts = items_[i].date_taken > 0 ? items_[i].date_taken : items_[i].mtime;
        item_month_keys_[i] = epoch_to_month_key(ts);
    }
    refresh_has_displayable_images();
    layout_dirty_ = true;
    selected_.assign(items_.size(), false);
    if (selection_mode_) {
        select_new_only();
    }
    hovered_index_ = -1;
    hover_heart_ = false;
    pressed_index_ = -1;
    pressed_heart_ = false;
    last_selected_index_ = -1;
    cancel_marquee();
    close_context_menu();
    if (reset_scroll) {
        scroll_y_ = 0.0;
        last_frame_scroll_y_ = 0.0;
        last_thumb_scroll_y_ = 0.0;
        scroll_vel_ = 0.0;
        pan_vel_y_ = 0.0;
        scroll_settle_sec_ = kScrollSettleDelaySec;
        autoscroll_.active = false;
    }
}

void GalleryView::append_items(std::vector<GalleryItem> batch) {
    if (batch.empty()) return;
    items_.reserve(items_.size() + batch.size());
    item_month_keys_.reserve(items_.size() + batch.size());
    if (selection_mode_) {
        selected_.reserve(selected_.size() + batch.size());
    }

    for (auto& item : batch) {
        int64_t ts = item.date_taken > 0 ? item.date_taken : item.mtime;
        item_month_keys_.push_back(epoch_to_month_key(ts));
        if (!has_displayable_images_ && is_media_kind(item.kind) &&
            !(!item.previews.empty() && item.previews[0].is_archive_member())) {
            has_displayable_images_ = true;
        }
        if (selection_mode_) {
            bool sel = false;
            if (is_media_kind(item.kind)) {
                if (stream_sel_policy_ == StreamSelectionPolicy::All) sel = true;
                else if (stream_sel_policy_ == StreamSelectionPolicy::NewOnly) sel = !item.already_imported;
            }
            selected_.push_back(sel);
        }
        items_.push_back(std::move(item));
    }
    layout_dirty_ = true;
}

void GalleryView::replace_items_preserving_selection(std::vector<GalleryItem> sorted_items) {
    auto item_sel_key = [](const GalleryItem& item) -> std::string {
        if (!item.previews.empty()) return item.previews[0].unique_id();
        return path_generic_utf8(item.path);
    };
    std::unordered_map<std::string, bool> prev_sel;
    if (selection_mode_ && selected_.size() == items_.size()) {
        prev_sel.reserve(items_.size());
        for (size_t i = 0; i < items_.size(); ++i) {
            prev_sel[item_sel_key(items_[i])] = selected_[i];
        }
    }

    items_ = std::move(sorted_items);
    item_month_keys_.resize(items_.size());
    for (size_t i = 0; i < items_.size(); ++i) {
        int64_t ts = items_[i].date_taken > 0 ? items_[i].date_taken : items_[i].mtime;
        item_month_keys_[i] = epoch_to_month_key(ts);
    }
    refresh_has_displayable_images();

    if (selection_mode_) {
        selected_.resize(items_.size(), false);
        for (size_t i = 0; i < items_.size(); ++i) {
            auto it = prev_sel.find(item_sel_key(items_[i]));
            if (it != prev_sel.end()) {
                selected_[i] = it->second;
            } else if (is_media_kind(items_[i].kind)) {
                if (stream_sel_policy_ == StreamSelectionPolicy::All) selected_[i] = true;
                else if (stream_sel_policy_ == StreamSelectionPolicy::NewOnly) selected_[i] = !items_[i].already_imported;
                else selected_[i] = false;
            }
        }
    } else {
        selected_.clear();
    }
    layout_dirty_ = true;
}

void GalleryView::toggle_section_collapsed(const std::string& header) {
    if (header.empty()) return;
    if (auto it = collapsed_sections_.find(header); it != collapsed_sections_.end()) {
        collapsed_sections_.erase(it);
    } else {
        collapsed_sections_.insert(header);
    }
    layout_dirty_ = true;
}

bool GalleryView::is_section_collapsed(const std::string& header) const {
    return collapsed_sections_.count(header) > 0;
}

void GalleryView::clear_collapsed_sections() {
    if (!collapsed_sections_.empty()) {
        collapsed_sections_.clear();
        layout_dirty_ = true;
    }
}

void GalleryView::set_file_manager_mode(bool enabled) noexcept {
    if (file_manager_mode_ == enabled) return;
    file_manager_mode_ = enabled;
    cancel_marquee();
    mouse_drag_armed_ = false;
    mouse_dragging_ = false;
    hovered_index_ = -1;
    hovered_header_ = -1;
    hover_header_select_ = false;
    hover_heart_ = false;
    pressed_index_ = -1;
    pressed_header_ = -1;
    pressed_header_select_ = false;
    pressed_heart_ = false;
    last_fm_click_index_ = -1;
    close_context_menu();
    layout_dirty_ = true;
}

bool GalleryView::is_item_selectable(size_t idx) const noexcept {
    if (idx >= items_.size()) return false;
    if (!is_media_kind(items_[idx].kind)) return false;
    if (!items_[idx].previews.empty() && items_[idx].previews[0].is_archive_member()) return false;
    return true;
}

void GalleryView::cancel_marquee() noexcept {
    marquee_armed_ = false;
    marquee_active_ = false;
    marquee_base_selected_.clear();
}

void GalleryView::toggle_section_selection(size_t section_index) {
    if (!selection_mode_ || section_index >= cached_layout_.sections.size()) return;
    const auto& sec = cached_layout_.sections[section_index];
    if (selected_.size() != items_.size()) selected_.resize(items_.size(), false);

    bool any_selectable = false;
    bool all_selected = true;
    const size_t end = std::min(items_.size(), sec.start_index + sec.count);
    for (size_t i = sec.start_index; i < end; ++i) {
        if (!is_item_selectable(i)) continue;
        any_selectable = true;
        if (!selected_[i]) {
            all_selected = false;
            break;
        }
    }
    if (!any_selectable) return;

    const bool target = !all_selected;
    for (size_t i = sec.start_index; i < end; ++i) {
        if (is_item_selectable(i)) {
            selected_[i] = target;
        }
    }
    stream_sel_policy_ = StreamSelectionPolicy::None;
    if (callbacks_.on_selection_changed) callbacks_.on_selection_changed(selected_count());
}

void GalleryView::apply_marquee_selection(const Rect& viewport) {
    if (!marquee_active_ || !selection_mode_) return;
    const GridLayout& gl = ensure_layout(viewport);
    if (selected_.size() != items_.size()) selected_.resize(items_.size(), false);
    if (marquee_base_selected_.size() != items_.size()) {
        marquee_base_selected_.assign(items_.size(), false);
    }

    const double cur_doc_y = static_cast<double>(marquee_cur_y_ - viewport.y) + scroll_y_;
    const int rx0 = std::min(marquee_start_x_, marquee_cur_x_);
    const int rx1 = std::max(marquee_start_x_, marquee_cur_x_);
    const double ry0 = std::min(marquee_start_doc_y_, cur_doc_y);
    const double ry1 = std::max(marquee_start_doc_y_, cur_doc_y);

    if (marquee_mode_ == MarqueeMode::Replace) {
        std::fill(selected_.begin(), selected_.end(), false);
    } else {
        selected_ = marquee_base_selected_;
    }

    const int col_step = gl.cell_w + gl.gap;
    const int row_step = gl.cell_h + gl.gap;
    const int grid_left = viewport.x + gl.pad_x;

    int c0 = std::max(0, static_cast<int>(std::floor(static_cast<double>(rx0 - grid_left) / col_step)));
    int c1 = std::min(gl.cols - 1,
                      static_cast<int>(std::floor(static_cast<double>(rx1 - grid_left) / col_step)));

    if (rx1 >= grid_left && c0 <= c1) {
        for (const auto& sec : gl.sections) {
            if (sec.collapsed || sec.rows <= 0) continue;
            const double sec_top = static_cast<double>(sec.y_grid);
            const double sec_bot = sec_top + static_cast<double>(sec.rows * row_step - gl.gap);
            if (ry1 < sec_top || ry0 > sec_bot) continue;

            int r0 = std::max(0, static_cast<int>(std::floor((ry0 - sec_top) / row_step)));
            int r1 = std::min(sec.rows - 1,
                              static_cast<int>(std::floor((ry1 - sec_top) / row_step)));
            for (int r = r0; r <= r1; ++r) {
                const double cell_y0 = sec_top + static_cast<double>(r * row_step);
                const double cell_y1 = cell_y0 + static_cast<double>(gl.cell_h);
                if (ry1 < cell_y0 || ry0 > cell_y1) continue;

                for (int c = c0; c <= c1; ++c) {
                    const int cell_x0 = grid_left + c * col_step;
                    const int cell_x1 = cell_x0 + gl.cell_w;
                    if (rx1 < cell_x0 || rx0 > cell_x1) continue;

                    const size_t local = static_cast<size_t>(r) * gl.cols + static_cast<size_t>(c);
                    if (local >= sec.count) break;
                    const size_t idx = sec.start_index + local;
                    if (!is_item_selectable(idx)) continue;

                    if (marquee_mode_ == MarqueeMode::Toggle) {
                        selected_[idx] = !marquee_base_selected_[idx];
                    } else {
                        selected_[idx] = true;
                    }
                    last_selected_index_ = static_cast<int>(idx);
                }
            }
        }
    }

    if (callbacks_.on_selection_changed) callbacks_.on_selection_changed(selected_count());
}

void GalleryView::set_selection_mode(bool enabled, bool auto_select_new) {
    selection_mode_ = enabled;
    last_selected_index_ = -1;
    if (!enabled) cancel_marquee();
    close_context_menu();
    stream_sel_policy_ = auto_select_new ? StreamSelectionPolicy::NewOnly : StreamSelectionPolicy::None;
    if (selection_mode_) {
        selected_.assign(items_.size(), false);
        if (auto_select_new) {
            select_new_only();
        } else if (callbacks_.on_selection_changed) {
            callbacks_.on_selection_changed(0);
        }
    } else {
        selected_.clear();
    }
}

void GalleryView::select_new_only() {
    stream_sel_policy_ = StreamSelectionPolicy::NewOnly;
    selected_.resize(items_.size(), false);
    for (size_t i = 0; i < items_.size(); ++i) {
        selected_[i] = (is_media_kind(items_[i].kind) && !items_[i].already_imported);
    }
    if (callbacks_.on_selection_changed) callbacks_.on_selection_changed(selected_count());
}

void GalleryView::select_all() {
    stream_sel_policy_ = StreamSelectionPolicy::All;
    selected_.assign(items_.size(), false);
    for (size_t i = 0; i < items_.size(); ++i) {
        if (is_media_kind(items_[i].kind)) selected_[i] = true;
    }
    if (callbacks_.on_selection_changed) callbacks_.on_selection_changed(selected_count());
}

void GalleryView::select_none() {
    stream_sel_policy_ = StreamSelectionPolicy::None;
    selected_.assign(items_.size(), false);
    if (callbacks_.on_selection_changed) callbacks_.on_selection_changed(selected_count());
}

void GalleryView::toggle_selection(size_t index) {
    if (index >= items_.size() || !is_media_kind(items_[index].kind)) return;
    if (selected_.size() != items_.size()) selected_.resize(items_.size(), false);
    selected_[index] = !selected_[index];
    last_selected_index_ = static_cast<int>(index);
    if (callbacks_.on_selection_changed) callbacks_.on_selection_changed(selected_count());
}

void GalleryView::select_range_to(size_t index) {
    if (index >= items_.size()) return;
    if (selected_.size() != items_.size()) selected_.resize(items_.size(), false);
    if (last_selected_index_ < 0 || static_cast<size_t>(last_selected_index_) >= items_.size()) {
        if (is_media_kind(items_[index].kind)) {
            selected_[index] = true;
            last_selected_index_ = static_cast<int>(index);
            if (callbacks_.on_selection_changed) callbacks_.on_selection_changed(selected_count());
        }
        return;
    }
    size_t a = std::min(static_cast<size_t>(last_selected_index_), index);
    size_t b = std::max(static_cast<size_t>(last_selected_index_), index);
    for (size_t i = a; i <= b; ++i) {
        if (is_media_kind(items_[i].kind) &&
            !(!items_[i].previews.empty() && items_[i].previews[0].is_archive_member())) {
            selected_[i] = true;
        }
    }
    last_selected_index_ = static_cast<int>(index);
    if (callbacks_.on_selection_changed) callbacks_.on_selection_changed(selected_count());
}

int GalleryView::selected_count() const noexcept {
    int c = 0;
    for (bool b : selected_) {
        if (b) ++c;
    }
    return c;
}

Rect GalleryView::heart_rect_for_card(const Rect& card) const noexcept {
    return Rect{card.x + 10, card.y + 10, 26, 26};
}

void GalleryView::set_tile_size(int px, int viewport_w, int viewport_h, double anchor_y_in_vp) {
    px = std::clamp(px, 110, 400);
    if (px == tile_size_) return;

    Rect vp{0, 0, std::max(1, viewport_w), std::max(1, viewport_h)};
    double ay = std::clamp(anchor_y_in_vp, 0.0, static_cast<double>(vp.h));
    const GridLayout& old_gl = ensure_layout(vp);

    // Find anchor item & fractional vertical offset inside its row near scroll_y_ + ay
    size_t anchor_idx = 0;
    double anchor_row_frac = 0.0;
    double doc_y = scroll_y_ + ay;
    for (const auto& sec : old_gl.sections) {
        int row_step = old_gl.cell_h + old_gl.gap;
        int sec_end = sec.y_grid + sec.rows * row_step;
        if (doc_y <= sec_end) {
            int r = std::clamp(static_cast<int>((doc_y - sec.y_grid) / std::max(1, row_step)),
                               0, std::max(0, sec.rows - 1));
            double row_top = static_cast<double>(sec.y_grid + r * row_step);
            anchor_row_frac = std::clamp((doc_y - row_top) / static_cast<double>(std::max(1, row_step)),
                                         0.0, 1.0);
            anchor_idx = std::min(items_.empty() ? 0 : items_.size() - 1,
                                  sec.start_index + static_cast<size_t>(r) * old_gl.cols);
            break;
        }
        if (sec.count > 0) anchor_idx = sec.start_index + sec.count - 1;
    }

    tile_size_ = px;
    if (!touch_pinching_) {
        tile_size_f_ = static_cast<double>(px);
    }
    layout_dirty_ = true;

    if (!items_.empty()) {
        const GridLayout& new_gl = ensure_layout(vp);
        const int new_row_step = new_gl.cell_h + new_gl.gap;
        for (const auto& sec : new_gl.sections) {
            if (anchor_idx >= sec.start_index && anchor_idx < sec.start_index + sec.count) {
                int r = static_cast<int>((anchor_idx - sec.start_index) / new_gl.cols);
                scroll_y_ = static_cast<double>(sec.y_grid + r * new_row_step) +
                            anchor_row_frac * new_row_step - ay;
                break;
            }
        }
        clamp_scroll(vp);
        last_frame_scroll_y_ = scroll_y_;
        scroll_settle_sec_ = kScrollSettleDelaySec;
    }
}

void GalleryView::set_scroll_y(double y) noexcept {
    scroll_y_ = std::max(0.0, y);
    last_frame_scroll_y_ = scroll_y_;
    scroll_vel_ = 0.0;
    wheel_smooth_active_ = false;
    scroll_settle_sec_ = kScrollSettleDelaySec;
}

void GalleryView::clamp_scroll(const Rect& viewport) {
    const GridLayout& gl = ensure_layout(viewport);
    double max_y = std::max(0.0, gl.content_h - viewport.h);
    scroll_y_ = std::clamp(scroll_y_, 0.0, max_y);
}

bool GalleryView::update(double dt_seconds, const Rect& viewport) {
    bool animating = false;
    double auto_vel = 0.0;
    if (marquee_active_) {
        constexpr int kEdgeZone = 44;
        const int top_limit = viewport.y + kEdgeZone;
        const int bot_limit = viewport.y + viewport.h - kEdgeZone;
        double edge_vel = 0.0;
        if (marquee_cur_y_ < top_limit) {
            const double depth = static_cast<double>(top_limit - marquee_cur_y_);
            edge_vel = -std::min(1500.0, 220.0 + depth * 12.0);
        } else if (marquee_cur_y_ > bot_limit) {
            const double depth = static_cast<double>(marquee_cur_y_ - bot_limit);
            edge_vel = std::min(1500.0, 220.0 + depth * 12.0);
        }
        if (std::abs(edge_vel) > 1.0) {
            const double prev_y = scroll_y_;
            scroll_y_ += edge_vel * dt_seconds;
            clamp_scroll(viewport);
            if (scroll_y_ != prev_y) {
                auto_vel = edge_vel;
                apply_marquee_selection(viewport);
                animating = true;
            }
        }
    } else if (autoscroll_.active) {
        constexpr double kDeadzone = 16.0;
        const double dy = static_cast<double>(autoscroll_.cur_y - autoscroll_.origin_y);
        const double abs_dy = std::abs(dy);
        if (abs_dy > kDeadzone) {
            const double off = abs_dy - kDeadzone;
            const double speed = std::min(4500.0, off * 2.2 + off * off * 0.045);
            auto_vel = ((dy >= 0.0) ? 1.0 : -1.0) * speed;
            scroll_y_ += auto_vel * dt_seconds;
        }
        animating = true;
    } else if (wheel_smooth_active_) {
        const GridLayout& gl = ensure_layout(viewport);
        const double max_y = std::max(0.0, gl.content_h - viewport.h);
        wheel_target_y_ = std::clamp(wheel_target_y_, 0.0, max_y);
        const double omega = wheel_omega_;
        const double disp = scroll_y_ - wheel_target_y_;
        if (std::abs(disp) <= 0.25 && std::abs(scroll_vel_) <= 1.0) {
            scroll_y_ = wheel_target_y_;
            scroll_vel_ = 0.0;
            wheel_smooth_active_ = false;
        } else {
            const double decay = std::exp(-omega * dt_seconds);
            const double temp = (scroll_vel_ + omega * disp) * dt_seconds;
            scroll_vel_ = (scroll_vel_ - omega * temp) * decay;
            scroll_y_ = wheel_target_y_ + (disp + temp) * decay;
            animating = true;
        }
    } else if (std::abs(scroll_vel_) > 0.5) {
        // Viscous + constant kinetic (Coulomb) friction: dv/dt = -k*v - c*sign(v)
        // Eliminates the long exponential <1 px/frame crawl tail while landing cleanly at zero.
        const double k = touch_coasting_ ? 2.1 : 8.0;
        const double c = touch_coasting_ ? 700.0 : 720.0;
        const double dir = (scroll_vel_ >= 0.0) ? 1.0 : -1.0;
        const double v0 = std::abs(scroll_vel_);
        const double ratio = c / k;
        const double t_stop = std::log(1.0 + v0 / ratio) / k;

        if (dt_seconds >= t_stop) {
            scroll_y_ += dir * ((v0 - ratio * std::log(1.0 + v0 / ratio)) / k);
            scroll_vel_ = 0.0;
            touch_coasting_ = false;
        } else {
            const double decay = std::exp(-k * dt_seconds);
            scroll_y_ += dir * (((v0 + ratio) * (1.0 - decay) / k) - ratio * dt_seconds);
            const double next_v = (v0 + ratio) * decay - ratio;
            if (next_v <= 0.5) {
                scroll_vel_ = 0.0;
                touch_coasting_ = false;
            } else {
                scroll_vel_ = dir * next_v;
            }
        }
        animating = true;
    } else {
        scroll_vel_ = 0.0;
        touch_coasting_ = false;
    }

    double prev = scroll_y_;
    clamp_scroll(viewport);
    if (scroll_y_ != prev) {
        scroll_vel_ = 0.0;
        touch_coasting_ = false;
    }

    // Track signed panning velocity across flicks, drag, autoscroll, and wheel for
    // directional predictive thumbnail pre-loading.
    const double signed_delta = scroll_y_ - last_frame_scroll_y_;
    const double scroll_delta = std::abs(signed_delta);
    last_frame_scroll_y_ = scroll_y_;
    // Floor dt to 16ms so sub-millisecond mouse event bursts don't create false speed spikes
    const double inst_vel = signed_delta / std::max(dt_seconds, 0.016);
    const double inst_speed = std::abs(inst_vel);

    if (autoscroll_.active) {
        pan_vel_y_ = auto_vel;
    } else if (wheel_smooth_active_) {
        const GridLayout& gl = ensure_layout(viewport);
        const double max_y = std::max(0.0, gl.content_h - viewport.h);
        wheel_target_y_ = std::clamp(wheel_target_y_, 0.0, max_y);
        const double omega = wheel_omega_;
        const double disp = scroll_y_ - wheel_target_y_;
        if (std::abs(disp) <= 0.25 && std::abs(scroll_vel_) <= 1.0) {
            scroll_y_ = wheel_target_y_;
            scroll_vel_ = 0.0;
            wheel_smooth_active_ = false;
        } else {
            const double decay = std::exp(-omega * dt_seconds);
            const double temp = (scroll_vel_ + omega * disp) * dt_seconds;
            scroll_vel_ = (scroll_vel_ - omega * temp) * decay;
            scroll_y_ = wheel_target_y_ + (disp + temp) * decay;
            animating = true;
        }
    } else if (std::abs(scroll_vel_) > 0.5) {
        pan_vel_y_ = scroll_vel_;
    } else if (scroll_delta > 0.25) {
        pan_vel_y_ = (std::abs(pan_vel_y_) < 1.0)
                         ? inst_vel
                         : (0.45 * pan_vel_y_ + 0.55 * inst_vel);
    } else {
        pan_vel_y_ *= std::exp(-12.0 * dt_seconds);
        if (std::abs(pan_vel_y_) < 10.0) pan_vel_y_ = 0.0;
    }

    if (scroll_delta > kFastScrollJumpPx || inst_speed > kFastScrollSpeedPxPerSec) {
        scroll_settle_sec_ = 0.0;
        animating = true; // Keep ticking until settle delay finishes!
    } else if (scroll_settle_sec_ < kScrollSettleDelaySec) {
        scroll_settle_sec_ += dt_seconds;
        if (scroll_settle_sec_ >= kScrollSettleDelaySec) {
            scroll_settle_sec_ = kScrollSettleDelaySec;
        }
        animating = true; // Keep ticking / trigger settled redraw
    }

    return animating;
}

bool GalleryView::wants_hand_cursor() const noexcept {
    if (ctx_open_) return ctx_hover_ >= 0;
    return hovered_header_ >= 0 || hovered_index_ >= 0 || scrollbar_.wants_hand_cursor();
}

} // namespace kujira
