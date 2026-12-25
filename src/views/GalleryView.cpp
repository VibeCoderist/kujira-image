#include "views/GalleryView.hpp"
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

namespace {

int32_t epoch_to_month_key(int64_t epoch) noexcept {
    if (epoch <= 0) return -1;
    std::time_t t = static_cast<std::time_t>(epoch);
    std::tm tm_val{};
#ifdef _WIN32
    if (localtime_s(&tm_val, &t) != 0) return -1;
#else
    if (localtime_r(&t, &tm_val) == nullptr) return -1;
#endif
    return (tm_val.tm_year + 1900) * 12 + tm_val.tm_mon;
}

std::string format_short_ymd(int64_t epoch) {
    if (epoch <= 0) return {};
    std::time_t t = static_cast<std::time_t>(epoch);
    std::tm tm_val{};
#ifdef _WIN32
    if (localtime_s(&tm_val, &t) != 0) return {};
#else
    if (localtime_r(&t, &tm_val) == nullptr) return {};
#endif
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d",
                  tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday);
    return std::string(buf);
}

} // namespace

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
        autoscroll_active_ = false;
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
    if (on_selection_changed_) on_selection_changed_(selected_count());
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

    if (on_selection_changed_) on_selection_changed_(selected_count());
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
        } else if (on_selection_changed_) {
            on_selection_changed_(0);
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
    if (on_selection_changed_) on_selection_changed_(selected_count());
}

void GalleryView::select_all() {
    stream_sel_policy_ = StreamSelectionPolicy::All;
    selected_.assign(items_.size(), false);
    for (size_t i = 0; i < items_.size(); ++i) {
        if (is_media_kind(items_[i].kind)) selected_[i] = true;
    }
    if (on_selection_changed_) on_selection_changed_(selected_count());
}

void GalleryView::select_none() {
    stream_sel_policy_ = StreamSelectionPolicy::None;
    selected_.assign(items_.size(), false);
    if (on_selection_changed_) on_selection_changed_(selected_count());
}

void GalleryView::toggle_selection(size_t index) {
    if (index >= items_.size() || !is_media_kind(items_[index].kind)) return;
    if (selected_.size() != items_.size()) selected_.resize(items_.size(), false);
    selected_[index] = !selected_[index];
    last_selected_index_ = static_cast<int>(index);
    if (on_selection_changed_) on_selection_changed_(selected_count());
}

void GalleryView::select_range_to(size_t index) {
    if (index >= items_.size()) return;
    if (selected_.size() != items_.size()) selected_.resize(items_.size(), false);
    if (last_selected_index_ < 0 || static_cast<size_t>(last_selected_index_) >= items_.size()) {
        if (is_media_kind(items_[index].kind)) {
            selected_[index] = true;
            last_selected_index_ = static_cast<int>(index);
            if (on_selection_changed_) on_selection_changed_(selected_count());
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
    if (on_selection_changed_) on_selection_changed_(selected_count());
}

int GalleryView::selected_count() const noexcept {
    int c = 0;
    for (bool b : selected_) {
        if (b) ++c;
    }
    return c;
}

const GalleryView::GridLayout& GalleryView::ensure_layout(const Rect& viewport) const {
    if (!layout_dirty_ && cached_layout_w_ == viewport.w) {
        return cached_layout_;
    }

    GridLayout gl;
    if (file_manager_mode_) {
        gl.gap = 6;
        gl.pad_x = 12;
        gl.pad_y = 10;
        gl.header_h = 30;
        gl.media_h = 70;   // 64x64 compact icon + 3px vertical breathing room
        gl.caption_h = 18; // Compact 1-line truncated filename
        gl.cell_h = gl.media_h + gl.caption_h;
        int usable_w = std::max(84, viewport.w - gl.pad_x * 2 - gl.scrollbar_w);
        gl.cols = std::max(1, (usable_w + gl.gap) / (86 + gl.gap));
        gl.cell_w = std::clamp((usable_w - (gl.cols - 1) * gl.gap) / gl.cols, 76, 108);
    } else {
        if (frameless_tiles_) {
            gl.gap = 6;
            gl.pad_x = 10;
            gl.pad_y = 10;
            gl.caption_h = 24;
        }
        int usable_w = std::max(120, viewport.w - gl.pad_x * 2 - gl.scrollbar_w);
        gl.cols = std::max(1, (usable_w + gl.gap) / (tile_size_ + gl.gap));
        gl.cell_w = std::max(90, (usable_w - (gl.cols - 1) * gl.gap) / gl.cols);
        gl.media_h = static_cast<int>(std::lround(gl.cell_w * 0.82));
        gl.cell_h = gl.media_h + gl.caption_h;
    }

    if (items_.empty()) {
        gl.content_h = gl.pad_y * 2;
        cached_layout_ = std::move(gl);
        cached_layout_w_ = viewport.w;
        layout_dirty_ = false;
        return cached_layout_;
    }

    int cur_y = gl.pad_y;

    if (use_item_sections_) {
        size_t i = 0;
        while (i < items_.size()) {
            const std::string& label = items_[i].section_header;
            size_t start = i;
            while (i < items_.size() && items_[i].section_header == label) {
                ++i;
            }
            Section sec;
            sec.header = label;
            sec.start_index = start;
            sec.count = i - start;
            sec.collapsed = !sec.header.empty() && (collapsed_sections_.count(sec.header) > 0);
            sec.y_header = cur_y;
            if (!sec.header.empty()) cur_y += gl.header_h;
            sec.y_grid = cur_y;
            if (sec.collapsed) {
                sec.rows = 0;
                cur_y += 6;
            } else {
                sec.rows = static_cast<int>((sec.count + gl.cols - 1) / gl.cols);
                cur_y += sec.rows * gl.cell_h + std::max(0, sec.rows - 1) * gl.gap + 14;
            }
            gl.sections.push_back(std::move(sec));
        }
    } else if (!group_by_date_) {
        Section sec;
        sec.start_index = 0;
        sec.count = items_.size();
        sec.y_header = cur_y;
        sec.y_grid = cur_y;
        sec.rows = static_cast<int>((items_.size() + gl.cols - 1) / gl.cols);
        cur_y += sec.rows * gl.cell_h + std::max(0, sec.rows - 1) * gl.gap;
        gl.sections.push_back(std::move(sec));
    } else {
        size_t i = 0;
        while (i < items_.size()) {
            const int32_t mkey = item_month_keys_[i];
            int64_t ts = items_[i].date_taken > 0 ? items_[i].date_taken : items_[i].mtime;
            std::string label = format_month_year(ts);
            size_t start = i;
            while (i < items_.size() && item_month_keys_[i] == mkey) {
                ++i;
            }
            Section sec;
            sec.header = std::move(label);
            sec.start_index = start;
            sec.count = i - start;
            sec.collapsed = !sec.header.empty() && (collapsed_sections_.count(sec.header) > 0);
            sec.y_header = cur_y;
            cur_y += gl.header_h;
            sec.y_grid = cur_y;
            if (sec.collapsed) {
                sec.rows = 0;
                cur_y += 6;
            } else {
                sec.rows = static_cast<int>((sec.count + gl.cols - 1) / gl.cols);
                cur_y += sec.rows * gl.cell_h + std::max(0, sec.rows - 1) * gl.gap + 14;
            }
            gl.sections.push_back(std::move(sec));
        }
    }

    gl.content_h = static_cast<double>(cur_y + gl.pad_y);
    cached_layout_ = std::move(gl);
    cached_layout_w_ = viewport.w;
    layout_dirty_ = false;
    return cached_layout_;
}

Rect GalleryView::item_card_rect(size_t idx, const GridLayout& gl, const Rect& viewport) const noexcept {
    for (const auto& sec : gl.sections) {
        if (idx >= sec.start_index && idx < sec.start_index + sec.count) {
            size_t local = idx - sec.start_index;
            int row = static_cast<int>(local / gl.cols);
            int col = static_cast<int>(local % gl.cols);
            int x = viewport.x + gl.pad_x + col * (gl.cell_w + gl.gap);
            int y = viewport.y + sec.y_grid + row * (gl.cell_h + gl.gap) -
                    static_cast<int>(std::lround(scroll_y_));
            return Rect{x, y, gl.cell_w, gl.cell_h};
        }
    }
    return Rect{};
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
    scroll_settle_sec_ = kScrollSettleDelaySec;
}

void GalleryView::clamp_scroll(const Rect& viewport) {
    const GridLayout& gl = ensure_layout(viewport);
    double max_y = std::max(0.0, gl.content_h - viewport.h);
    scroll_y_ = std::clamp(scroll_y_, 0.0, max_y);
}

Rect GalleryView::section_select_pill_rect(const Section& sec,
                                           const GridLayout& gl,
                                           const Rect& viewport) const noexcept {
    const int pill_w = 88;
    const int pill_h = 22;
    const int bar_right = viewport.x + viewport.w - gl.scrollbar_w - gl.pad_x;
    const int hy = viewport.y + sec.y_header - static_cast<int>(std::lround(scroll_y_));
    return Rect{bar_right - pill_w, hy + (gl.header_h - pill_h) / 2, pill_w, pill_h};
}

int GalleryView::hit_test_header(int mx, int my, const Rect& viewport, bool* hit_select_pill) const {
    if (hit_select_pill) *hit_select_pill = false;
    if (!viewport.contains(mx, my) || items_.empty()) return -1;
    const GridLayout& gl = ensure_layout(viewport);
    if (mx < viewport.x + gl.pad_x || mx >= viewport.x + viewport.w - gl.scrollbar_w - gl.pad_x) {
        return -1;
    }
    double doc_y = (my - viewport.y) + scroll_y_;
    for (size_t i = 0; i < gl.sections.size(); ++i) {
        const auto& sec = gl.sections[i];
        if (sec.header.empty()) continue;
        if (doc_y >= sec.y_header && doc_y < sec.y_header + gl.header_h) {
            if (hit_select_pill && selection_mode_) {
                Rect pill = section_select_pill_rect(sec, gl, viewport);
                if (pill.contains(mx, my)) {
                    *hit_select_pill = true;
                }
            }
            return static_cast<int>(i);
        }
    }
    return -1;
}

int GalleryView::hit_test_item(int mx, int my, const Rect& viewport, bool* hit_heart) const {
    if (hit_heart) *hit_heart = false;
    if (!viewport.contains(mx, my) || items_.empty()) return -1;
    const GridLayout& gl = ensure_layout(viewport);
    if (mx >= viewport.x + viewport.w - gl.scrollbar_w) return -1;

    int local_x = mx - viewport.x - gl.pad_x;
    double doc_y = (my - viewport.y) + scroll_y_;
    if (local_x < 0 || doc_y < 0.0) return -1;

    int col_step = gl.cell_w + gl.gap;
    int col = local_x / col_step;
    if (col < 0 || col >= gl.cols || (local_x % col_step) >= gl.cell_w) return -1;

    int row_step = gl.cell_h + gl.gap;
    for (const auto& sec : gl.sections) {
        if (sec.collapsed || sec.rows <= 0) continue;
        double rel_y = doc_y - sec.y_grid;
        if (rel_y < 0.0) continue;
        int row = static_cast<int>(rel_y) / row_step;
        if (row < 0 || row >= sec.rows) continue;
        if (static_cast<int>(rel_y) % row_step >= gl.cell_h) return -1;

        size_t local_idx = static_cast<size_t>(row) * gl.cols + static_cast<size_t>(col);
        if (local_idx >= sec.count) return -1;
        size_t idx = sec.start_index + local_idx;

        if (hit_heart && !selection_mode_ && is_media_kind(items_[idx].kind) &&
            !( !items_[idx].previews.empty() && items_[idx].previews[0].is_archive_member() )) {
            Rect card = item_card_rect(idx, gl, viewport);
            if (heart_rect_for_card(card).contains(mx, my)) {
                *hit_heart = true;
            }
        }
        return static_cast<int>(idx);
    }

    return -1;
}

void GalleryView::open_context_menu(size_t item_idx, int mx, int my, const Rect& viewport) {
    if (item_idx >= items_.size()) {
        close_context_menu();
        return;
    }
    const auto& item = items_[item_idx];
    const bool is_archive_member =
        (!item.previews.empty() && item.previews[0].is_archive_member());
    const bool is_media = is_media_kind(item.kind);
    const bool is_container = (item.kind == ItemKind::Directory || item.kind == ItemKind::Archive);

    ctx_rows_.clear();
    auto add = [&](GalleryContextAction act, std::string label, IconKind icon,
                   bool danger = false, bool sep = false) {
        ContextMenuRow row;
        row.action = act;
        row.label = std::move(label);
        row.icon = icon;
        row.danger = danger;
        row.separator_before = sep;
        ctx_rows_.push_back(std::move(row));
    };

    add(GalleryContextAction::Open,
        item.kind == ItemKind::Video ? tr("ctx.play_video", "Play Video")
                                     : tr("ctx.open", "Open"),
        item.kind == ItemKind::Video ? IconKind::Play : IconKind::Folder);

    if (is_container) {
        add(GalleryContextAction::ReadAsComic, tr("ctx.read_comic", "Read as Comic"),
            IconKind::StripMode);
    }
    if (is_media && !is_archive_member) {
        add(GalleryContextAction::ToggleFavorite, tr("btn.favorite"),
            item.favorite ? IconKind::HeartFilled : IconKind::Heart);
        if (!selection_mode_) {
            add(GalleryContextAction::SelectItem, tr("ctx.select", "Select"), IconKind::Save);
        }
    }

    if (!is_archive_member) {
        add(GalleryContextAction::Rename, tr("ctx.rename", "Rename (F2)"), IconKind::Edit, false, true);
        if (is_media) {
            add(GalleryContextAction::CopyTo, tr("btn.copy_to"), IconKind::Folder);
            add(GalleryContextAction::MoveTo, tr("btn.move_to", "Move to..."), IconKind::Folder);
        }
    }
    add(GalleryContextAction::RevealInFolder, tr("menu.open_folder"), IconKind::Folder, false,
        is_archive_member);

    if (is_media && !is_archive_member) {
        add(GalleryContextAction::TrashItem, tr("menu.trash_image"), IconKind::Trash, true, true);
    }

    const int menu_w = 248;
    const int pad_y = 6;
    const int row_h = 32;
    const int row_gap = 2;
    const int sep_extra = 9;

    int total_h = pad_y * 2;
    for (size_t i = 0; i < ctx_rows_.size(); ++i) {
        if (ctx_rows_[i].separator_before) total_h += sep_extra;
        total_h += row_h;
        if (i + 1 < ctx_rows_.size()) total_h += row_gap;
    }

    int x = mx;
    int y = my;
    if (x + menu_w > viewport.x + viewport.w - 8) x = mx - menu_w;
    if (y + total_h > viewport.y + viewport.h - 8) y = my - total_h;
    x = std::clamp(x, viewport.x + 8, std::max(viewport.x + 8, viewport.x + viewport.w - menu_w - 8));
    y = std::clamp(y, viewport.y + 8, std::max(viewport.y + 8, viewport.y + viewport.h - total_h - 8));

    ctx_rect_ = Rect{x, y, menu_w, total_h};
    int cy = y + pad_y;
    for (auto& row : ctx_rows_) {
        if (row.separator_before) cy += sep_extra;
        row.rect = Rect{x + 6, cy, menu_w - 12, row_h};
        cy += row_h + row_gap;
    }
    ctx_open_ = true;
    ctx_item_index_ = static_cast<int>(item_idx);
    ctx_hover_ = -1;
}

bool GalleryView::handle_event(const SDL_Event& e, const Rect& viewport) {
    const GridLayout& gl = ensure_layout(viewport);
    scrollbar_.set_bounds(Rect{viewport.x + viewport.w - gl.scrollbar_w, viewport.y,
                           gl.scrollbar_w, viewport.h});
    scrollbar_.set_metrics(scroll_y_, viewport.h, gl.content_h);

    if (handle_context_menu_input(e, viewport)) return true;
    if (handle_autoscroll_input(e, viewport)) return true;
    if (handle_middle_button_input(e, viewport)) return true;
    if (handle_scroll_wheel_touch_input(e, viewport)) return true;
    if (handle_pointer_motion_input(e, viewport)) return true;
    if (handle_left_button_input(e, viewport)) return true;
    if (handle_key_input(e, viewport)) return true;
    return false;
}

bool GalleryView::handle_context_menu_input(const SDL_Event& e, const Rect& viewport) {
    if (ctx_open_) {
        if (e.type == SDL_MOUSEMOTION) {
            ctx_hover_ = -1;
            for (size_t i = 0; i < ctx_rows_.size(); ++i) {
                if (ctx_rows_[i].rect.contains(e.motion.x, e.motion.y)) {
                    ctx_hover_ = static_cast<int>(i);
                    break;
                }
            }
            return ctx_rect_.contains(e.motion.x, e.motion.y);
        }
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            for (const auto& row : ctx_rows_) {
                if (row.rect.contains(e.button.x, e.button.y)) {
                    GalleryContextAction act = row.action;
                    int ti = ctx_item_index_;
                    close_context_menu();
                    if (ti >= 0 && static_cast<size_t>(ti) < items_.size() && on_context_action_) {
                        on_context_action_(static_cast<size_t>(ti),
                                           items_[static_cast<size_t>(ti)], act);
                    }
                    return true;
                }
            }
            close_context_menu();
            return true;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_RIGHT) {
            int idx = hit_test_item(e.button.x, e.button.y, viewport, nullptr);
            if (context_menu_enabled_ && idx >= 0) {
                open_context_menu(static_cast<size_t>(idx), e.button.x, e.button.y, viewport);
            } else {
                close_context_menu();
            }
            return true;
        }
        if (e.type == SDL_MOUSEWHEEL || e.type == SDL_FINGERDOWN) {
            close_context_menu();
        }
    }

    if (context_menu_enabled_ && e.type == SDL_MOUSEBUTTONDOWN &&
        e.button.button == SDL_BUTTON_RIGHT && viewport.contains(e.button.x, e.button.y)) {
        int idx = hit_test_item(e.button.x, e.button.y, viewport, nullptr);
        if (idx >= 0) {
            autoscroll_active_ = false;
            cancel_marquee();
            mouse_drag_armed_ = false;
            mouse_dragging_ = false;
            hovered_index_ = idx;
            open_context_menu(static_cast<size_t>(idx), e.button.x, e.button.y, viewport);
            return true;
        }
    }
    return false;
}

bool GalleryView::handle_autoscroll_input(const SDL_Event& e, const Rect& viewport) {
    if (autoscroll_active_) {
        if (e.type == SDL_MOUSEMOTION) {
            autoscroll_cur_x_ = e.motion.x;
            autoscroll_cur_y_ = e.motion.y;
            return true;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_FINGERDOWN) {
            autoscroll_active_ = false;
            return true;
        }
        if (e.type == SDL_MOUSEWHEEL) {
            autoscroll_active_ = false;
        }
    }
    return false;
}

bool GalleryView::handle_middle_button_input(const SDL_Event& e, const Rect& viewport) {
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_MIDDLE &&
        viewport.contains(e.button.x, e.button.y)) {
        autoscroll_active_ = true;
        autoscroll_origin_x_ = e.button.x;
        autoscroll_origin_y_ = e.button.y;
        autoscroll_cur_x_ = e.button.x;
        autoscroll_cur_y_ = e.button.y;
        scroll_vel_ = 0.0;
        touch_coasting_ = false;
        mouse_drag_armed_ = false;
        mouse_dragging_ = false;
        hovered_index_ = -1;
        hovered_header_ = -1;
        hover_heart_ = false;
        pressed_index_ = -1;
        pressed_header_ = -1;
        pressed_heart_ = false;
        return true;
    }
    return false;
}

void GalleryView::clear_pointer_highlights() {
    hovered_index_ = -1;
    hovered_header_ = -1;
    hover_header_select_ = false;
    hover_heart_ = false;
    pressed_index_ = -1;
    pressed_header_ = -1;
    pressed_header_select_ = false;
    pressed_heart_ = false;
}

bool GalleryView::handle_scroll_wheel_touch_input(const SDL_Event& e, const Rect& viewport) {
    if (scrollbar_.handle_event(e)) {
        return true;
    }

    if (e.type == SDL_MOUSEWHEEL) {
        const double raw_wy = (e.wheel.preciseY != 0.0f)
                                  ? static_cast<double>(e.wheel.preciseY)
                                  : static_cast<double>(e.wheel.y);
        if (std::abs(raw_wy) < 1e-6) return true;
        if (platform::is_ctrl_pressed()) {
            if (file_manager_mode_) {
                return true; // Fixed 64x64 compact icon size in file-manager mode
            }
            int mx = 0, my = 0;
            SDL_GetMouseState(&mx, &my);
            const double wy = reverse_zoom_ ? -raw_wy : raw_wy;
            tile_size_f_ = std::clamp(tile_size_f_ + wy * 24.0, 110.0, 400.0);
            int next_size = static_cast<int>(std::lround(tile_size_f_));
            if (next_size != tile_size_) {
                set_tile_size(next_size, viewport.w, viewport.h,
                              static_cast<double>(my - viewport.y));
                if (on_tile_size_changed_) on_tile_size_changed_(tile_size_);
            }
            return true;
        }
        double wy = reverse_scroll_ ? -raw_wy : raw_wy;
        touch_coasting_ = false;
        scroll_vel_ -= wy * 840.0;
        scroll_vel_ = std::clamp(scroll_vel_, -6400.0, 6400.0);
        return true;
    }

    const int win_w = viewport.x + viewport.w;
    const int win_h = viewport.y + viewport.h;

    if (e.type == SDL_FINGERDOWN) {
        const int count = touch_tracker_.on_finger_down(
            e.tfinger.fingerId, e.tfinger.x, e.tfinger.y, win_w, win_h);
        scroll_vel_ = 0.0;
        touch_coasting_ = false;
        mouse_drag_armed_ = false;
        mouse_dragging_ = false;
        if (count == 1 && !touch_pinching_) {
            touch_dragging_ = false;
            touch_total_move_ = 0.0;
            touch_vel_ema_ = 0.0;
            touch_last_ms_ = SDL_GetTicks();
            return false; // Allow single-finger tap to resolve unless dragged or 2nd finger joins
        }
        // Two or more fingers on screen: enter pinch mode and cancel ALL highlight/selection!
        touch_pinching_ = true;
        touch_dragging_ = false;
        touch_vel_ema_ = 0.0;
        clear_pointer_highlights();
        tile_size_f_ = static_cast<double>(tile_size_);
        return true;
    }

    if (e.type == SDL_FINGERMOTION) {
        double dx_norm = 0.0, dy_norm = 0.0, scale = 1.0, cx_px = 0.0, cy_px = 0.0;
        const bool got_pinch = touch_tracker_.on_finger_motion(
            e.tfinger.fingerId, e.tfinger.x, e.tfinger.y, e.tfinger.dx, e.tfinger.dy,
            win_w, win_h, dx_norm, dy_norm, scale, cx_px, cy_px);
        if (touch_tracker_.active_count() >= 2 || touch_pinching_) {
            touch_pinching_ = true;
            touch_dragging_ = false;
            scroll_vel_ = 0.0;
            touch_coasting_ = false;
            touch_vel_ema_ = 0.0;
            clear_pointer_highlights();
            if (got_pinch) {
                tile_size_f_ = std::clamp(tile_size_f_ * scale, 110.0, 400.0);
                int next_size = static_cast<int>(std::lround(tile_size_f_));
                if (next_size != tile_size_) {
                    const double anchor_y = std::clamp(
                        cy_px - static_cast<double>(viewport.y),
                        0.0, static_cast<double>(viewport.h));
                    set_tile_size(next_size, viewport.w, viewport.h, anchor_y);
                    if (on_tile_size_changed_) on_tile_size_changed_(tile_size_);
                }
            }
            return true;
        }
        const double dy = dy_norm * static_cast<double>(win_h);
        scroll_y_ -= dy;
        clamp_scroll(viewport);
        touch_total_move_ += std::abs(dy);
        if (touch_total_move_ > 8.0) {
            touch_dragging_ = true;
            clear_pointer_highlights();
        }
        const uint32_t now_ms = SDL_GetTicks();
        const double dt = (touch_last_ms_ > 0 && now_ms > touch_last_ms_)
                              ? std::clamp(static_cast<double>(now_ms - touch_last_ms_) / 1000.0,
                                           0.004, 0.08)
                              : 0.016;
        touch_last_ms_ = now_ms;
        const double inst_v = (-dy) / dt;
        touch_vel_ema_ = (std::abs(touch_vel_ema_) < 1.0)
                             ? inst_v
                             : (0.40 * touch_vel_ema_ + 0.60 * inst_v);
        return true;
    }

    if (e.type == SDL_FINGERUP) {
        const int count = touch_tracker_.on_finger_up(e.tfinger.fingerId, win_w, win_h);
        if (touch_pinching_) {
            clear_pointer_highlights();
            touch_dragging_ = false;
            touch_vel_ema_ = 0.0;
            if (count == 0) {
                touch_pinching_ = false;
                touch_pinch_end_ms_ = SDL_GetTicks();
            }
            return true;
        }
        if (count == 0) {
            const bool was_drag = touch_dragging_;
            touch_dragging_ = false;
            if (was_drag) {
                clear_pointer_highlights();
                const uint32_t now_ms = SDL_GetTicks();
                const bool fresh = (touch_last_ms_ == 0 || (now_ms - touch_last_ms_) <= 140);
                if (fresh && touch_momentum_ > 0.05f && std::abs(touch_vel_ema_) > 60.0) {
                    scroll_vel_ = std::clamp(
                        touch_vel_ema_ * static_cast<double>(touch_momentum_) * 1.22,
                        -16000.0, 16000.0);
                    touch_coasting_ = true;
                }
                touch_vel_ema_ = 0.0;
                return true;
            }
            touch_vel_ema_ = 0.0;
        }
        return false;
    }

    if (e.type == SDL_MULTIGESTURE) {
        if (e.mgesture.numFingers >= 2) {
            touch_pinching_ = true;
            touch_dragging_ = false;
            scroll_vel_ = 0.0;
            touch_coasting_ = false;
            touch_vel_ema_ = 0.0;
            clear_pointer_highlights();

            // Fallback for devices that emit SDL_MULTIGESTURE without individual SDL_FINGER* contacts
            if (touch_tracker_.active_count() < 2 && std::abs(e.mgesture.dDist) > 0.0005f) {
                tile_size_f_ = std::clamp(
                    tile_size_f_ * (1.0 + static_cast<double>(e.mgesture.dDist) * 3.8),
                    110.0, 400.0);
                int next_size = static_cast<int>(std::lround(tile_size_f_));
                if (next_size != tile_size_) {
                    const double anchor_y = std::clamp(
                        static_cast<double>(e.mgesture.y) * static_cast<double>(win_h) - viewport.y,
                        0.0, static_cast<double>(viewport.h));
                    set_tile_size(next_size, viewport.w, viewport.h, anchor_y);
                    if (on_tile_size_changed_) on_tile_size_changed_(tile_size_);
                }
            }
        }
        return true;
    }
    return false;
}

bool GalleryView::handle_pointer_motion_input(const SDL_Event& e, const Rect& viewport) {
    const uint32_t now_ms = SDL_GetTicks();
    const bool pinch_blocked =
        (touch_tracker_.active_count() >= 2 || touch_pinching_ ||
         (touch_pinch_end_ms_ != 0 && (now_ms - touch_pinch_end_ms_) < 160));
    const bool native_touch_owns_mouse =
        (touch_tracker_.active_count() > 0 || touch_dragging_ || touch_tracker_.seen_any_finger());
    if (e.type == SDL_MOUSEMOTION) {
        if (pinch_blocked ||
            (e.motion.which == SDL_TOUCH_MOUSEID && native_touch_owns_mouse)) {
            hovered_header_ = -1;
            hover_header_select_ = false;
            hovered_index_ = -1;
            hover_heart_ = false;
            cancel_marquee();
            mouse_drag_armed_ = false;
            mouse_dragging_ = false;
            return false;
        }
        if (marquee_armed_) {
            const int start_screen_y =
                viewport.y + static_cast<int>(std::lround(marquee_start_doc_y_ - scroll_y_));
            const int dx = e.motion.x - marquee_start_x_;
            const int dy = e.motion.y - start_screen_y;
            if (!marquee_active_ && (dx * dx + dy * dy) > 25) {
                marquee_active_ = true;
                clear_pointer_highlights();
                if (!selection_mode_ && on_ensure_select_mode_) {
                    on_ensure_select_mode_();
                }
                if (selected_.size() != items_.size()) {
                    selected_.assign(items_.size(), false);
                }
                marquee_base_selected_ = selected_;
                if (marquee_mode_ == MarqueeMode::Replace) {
                    stream_sel_policy_ = StreamSelectionPolicy::None;
                }
            }
            if (marquee_active_) {
                marquee_cur_x_ = e.motion.x;
                marquee_cur_y_ = e.motion.y;
                apply_marquee_selection(viewport);
                return true;
            }
        }
        if (mouse_drag_armed_) {
            if (!mouse_dragging_ && std::abs(e.motion.y - mouse_drag_start_y_) > 10) {
                mouse_dragging_ = true;
                clear_pointer_highlights();
                mouse_drag_last_y_ = e.motion.y;
                mouse_last_ms_ = SDL_GetTicks();
                mouse_vel_ema_ = 0.0;
                return true;
            }
            if (mouse_dragging_) {
                const double dy = static_cast<double>(e.motion.y - mouse_drag_last_y_);
                mouse_drag_last_y_ = e.motion.y;
                scroll_y_ -= dy;
                clamp_scroll(viewport);
                const uint32_t t_ms = SDL_GetTicks();
                const double dt = (mouse_last_ms_ > 0 && t_ms > mouse_last_ms_)
                                      ? std::clamp(static_cast<double>(t_ms - mouse_last_ms_) / 1000.0,
                                                   0.004, 0.08)
                                      : 0.016;
                mouse_last_ms_ = t_ms;
                const double inst_v = (-dy) / dt;
                mouse_vel_ema_ = (std::abs(mouse_vel_ema_) < 1.0)
                                     ? inst_v
                                     : (0.40 * mouse_vel_ema_ + 0.60 * inst_v);
                return true;
            }
        }
        bool hsel = false;
        hovered_header_ = hit_test_header(e.motion.x, e.motion.y, viewport, &hsel);
        hover_header_select_ = hsel;
        bool hh = false;
        hovered_index_ = (hovered_header_ >= 0)
                             ? -1
                             : hit_test_item(e.motion.x, e.motion.y, viewport, &hh);
        hover_heart_ = hh;
        return false;
    }
    return false;
}

bool GalleryView::handle_left_button_input(const SDL_Event& e, const Rect& viewport) {
    const GridLayout& gl = ensure_layout(viewport);
    const uint32_t now_ms = SDL_GetTicks();
    const bool pinch_blocked =
        (touch_tracker_.active_count() >= 2 || touch_pinching_ ||
         (touch_pinch_end_ms_ != 0 && (now_ms - touch_pinch_end_ms_) < 160));
    const bool native_touch_owns_mouse =
        (touch_tracker_.active_count() > 0 || touch_dragging_ || touch_tracker_.seen_any_finger());
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
        if (pinch_blocked ||
            (e.button.which == SDL_TOUCH_MOUSEID &&
             (touch_tracker_.active_count() >= 2 || touch_dragging_))) {
            clear_pointer_highlights();
            cancel_marquee();
            mouse_drag_armed_ = false;
            mouse_dragging_ = false;
            return true;
        }
        bool hsel = false;
        int hdr = hit_test_header(e.button.x, e.button.y, viewport, &hsel);
        if (hdr >= 0) {
            pressed_header_ = hdr;
            pressed_header_select_ = hsel;
            return true;
        }
        if (viewport.contains(e.button.x, e.button.y) &&
            !(e.button.which == SDL_TOUCH_MOUSEID && native_touch_owns_mouse)) {
            if (file_manager_mode_) {
                marquee_armed_ = true;
                marquee_active_ = false;
                marquee_start_x_ = e.button.x;
                marquee_start_doc_y_ = static_cast<double>(e.button.y - viewport.y) + scroll_y_;
                marquee_cur_x_ = e.button.x;
                marquee_cur_y_ = e.button.y;
                const SDL_Keymod mods = SDL_GetModState();
                if (platform::is_ctrl_pressed()) {
                    marquee_mode_ = MarqueeMode::Toggle;
                } else if ((mods & KMOD_SHIFT) != 0) {
                    marquee_mode_ = MarqueeMode::Add;
                } else {
                    marquee_mode_ = MarqueeMode::Replace;
                }
                scroll_vel_ = 0.0;
                touch_coasting_ = false;
            } else {
                mouse_drag_armed_ = true;
                mouse_dragging_ = false;
                mouse_drag_start_y_ = e.button.y;
                mouse_drag_last_y_ = e.button.y;
                mouse_vel_ema_ = 0.0;
                mouse_last_ms_ = SDL_GetTicks();
                scroll_vel_ = 0.0;
                touch_coasting_ = false;
            }
        }
        bool hh = false;
        int idx = hit_test_item(e.button.x, e.button.y, viewport, &hh);
        if (idx >= 0) {
            pressed_index_ = idx;
            pressed_heart_ = hh;
            return true;
        }
        if (file_manager_mode_ && marquee_armed_) {
            return true;
        }
    }

    if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) {
        const bool was_marquee = marquee_active_;
        const bool was_mouse_drag = mouse_dragging_;
        cancel_marquee();
        mouse_drag_armed_ = false;
        mouse_dragging_ = false;
        if (pinch_blocked) {
            clear_pointer_highlights();
            return true;
        }
        if (was_marquee) {
            clear_pointer_highlights();
            if (on_selection_changed_) on_selection_changed_(selected_count());
            return true;
        }
        if (was_mouse_drag) {
            clear_pointer_highlights();
            const uint32_t t_ms = SDL_GetTicks();
            const bool fresh = (mouse_last_ms_ == 0 || (t_ms - mouse_last_ms_) <= 140);
            if (fresh && touch_momentum_ > 0.05f && std::abs(mouse_vel_ema_) > 60.0) {
                scroll_vel_ = std::clamp(
                    mouse_vel_ema_ * static_cast<double>(touch_momentum_) * 1.22,
                    -16000.0, 16000.0);
                touch_coasting_ = true;
            }
            mouse_vel_ema_ = 0.0;
            return true;
        }
        if (pressed_header_ >= 0) {
            bool hsel = false;
            int hdr = hit_test_header(e.button.x, e.button.y, viewport, &hsel);
            int was_hdr = pressed_header_;
            bool was_sel = pressed_header_select_;
            pressed_header_ = -1;
            pressed_header_select_ = false;
            if (hdr >= 0 && hdr == was_hdr &&
                static_cast<size_t>(hdr) < gl.sections.size()) {
                if (was_sel && hsel && selection_mode_) {
                    toggle_section_selection(static_cast<size_t>(hdr));
                } else {
                    toggle_section_collapsed(gl.sections[static_cast<size_t>(hdr)].header);
                    clamp_scroll(viewport);
                }
                return true;
            }
            return true;
        }
        bool hh = false;
        int idx = hit_test_item(e.button.x, e.button.y, viewport, &hh);
        int was_pressed = pressed_index_;
        bool was_heart = pressed_heart_;
        pressed_index_ = -1;
        pressed_heart_ = false;
        if (idx >= 0 && idx == was_pressed) {
            size_t ui = static_cast<size_t>(idx);
            const SDL_Keymod mods = SDL_GetModState();
            const bool shift_held = (mods & KMOD_SHIFT) != 0;
            const bool ctrl_held = platform::is_ctrl_pressed();
            const bool selectable_media = is_item_selectable(ui);
            if (selection_mode_) {
                const uint32_t click_ms = SDL_GetTicks();
                const bool is_double_click =
                    file_manager_mode_ && !shift_held && !ctrl_held &&
                    (e.button.clicks >= 2 ||
                     (last_fm_click_index_ == idx && last_fm_click_ms_ != 0 &&
                      (click_ms - last_fm_click_ms_) <= 420));
                if (is_double_click && on_activate_) {
                    if (last_fm_click_index_ == idx && ui < selected_.size()) {
                        selected_[ui] = last_fm_click_prev_sel_;
                        if (on_selection_changed_) on_selection_changed_(selected_count());
                    }
                    last_fm_click_index_ = -1;
                    last_fm_click_ms_ = 0;
                    on_activate_(ui, items_[ui]);
                } else if (shift_held && last_selected_index_ >= 0) {
                    last_fm_click_index_ = -1;
                    select_range_to(ui);
                } else {
                    last_fm_click_index_ = idx;
                    last_fm_click_prev_sel_ = (ui < selected_.size()) ? selected_[ui] : false;
                    last_fm_click_ms_ = click_ms;
                    toggle_selection(ui);
                }
            } else if ((ctrl_held || shift_held) && selectable_media && on_quick_select_) {
                on_quick_select_(ui, shift_held);
            } else if (was_heart && hh) {
                if (on_toggle_favorite_) on_toggle_favorite_(ui, items_[ui]);
            } else {
                if (on_activate_) on_activate_(ui, items_[ui]);
            }
            return true;
        }
    }
    return false;
}

bool GalleryView::handle_key_input(const SDL_Event& e, const Rect& viewport) {
    const GridLayout& gl = ensure_layout(viewport);
    if (marquee_active_ && e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
        if (marquee_base_selected_.size() == items_.size()) {
            selected_ = marquee_base_selected_;
            if (on_selection_changed_) on_selection_changed_(selected_count());
        }
        cancel_marquee();
        return true;
    }

    if (e.type == SDL_KEYDOWN) {
        SDL_Keycode sym = e.key.keysym.sym;
        if ((e.key.keysym.mod & KMOD_NUM) == 0) {
            switch (sym) {
                case SDLK_KP_8: sym = SDLK_UP; break;
                case SDLK_KP_2: sym = SDLK_DOWN; break;
                case SDLK_KP_9: sym = SDLK_PAGEUP; break;
                case SDLK_KP_3: sym = SDLK_PAGEDOWN; break;
                case SDLK_KP_7: sym = SDLK_HOME; break;
                case SDLK_KP_1: sym = SDLK_END; break;
                default: break;
            }
        }
        switch (sym) {
            case SDLK_DOWN:
                scroll_vel_ += 1040.0;
                return true;
            case SDLK_UP:
                scroll_vel_ -= 1040.0;
                return true;
            case SDLK_PAGEDOWN:
            case SDLK_SPACE:
                scroll_y_ += viewport.h * 0.85;
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                last_frame_scroll_y_ = scroll_y_;
                scroll_settle_sec_ = kScrollSettleDelaySec;
                return true;
            case SDLK_PAGEUP:
                scroll_y_ -= viewport.h * 0.85;
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                last_frame_scroll_y_ = scroll_y_;
                scroll_settle_sec_ = kScrollSettleDelaySec;
                return true;
            case SDLK_HOME:
                scroll_y_ = 0.0;
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                last_frame_scroll_y_ = scroll_y_;
                scroll_settle_sec_ = kScrollSettleDelaySec;
                return true;
            case SDLK_END:
                scroll_y_ = std::max(0.0, gl.content_h - viewport.h);
                scroll_vel_ = 0.0;
                clamp_scroll(viewport);
                last_frame_scroll_y_ = scroll_y_;
                scroll_settle_sec_ = kScrollSettleDelaySec;
                return true;
            default:
                break;
        }
    }
    return false;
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
    } else if (autoscroll_active_) {
        constexpr double kDeadzone = 16.0;
        const double dy = static_cast<double>(autoscroll_cur_y_ - autoscroll_origin_y_);
        const double abs_dy = std::abs(dy);
        if (abs_dy > kDeadzone) {
            const double off = abs_dy - kDeadzone;
            const double speed = std::min(4500.0, off * 2.2 + off * off * 0.045);
            auto_vel = ((dy >= 0.0) ? 1.0 : -1.0) * speed;
            scroll_y_ += auto_vel * dt_seconds;
        }
        animating = true;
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

    if (autoscroll_active_) {
        pan_vel_y_ = auto_vel;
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

void GalleryView::render(SDL_Renderer* r,
                         const Rect& viewport,
                         const ThemePalette& theme,
                         FontManager& fonts,
                         ThumbCache& thumbs) {
    SDL_Rect clip = viewport.to_sdl();
    SDL_RenderSetClipRect(r, &clip);

    if (items_.empty()) {
        int cx = viewport.x + viewport.w / 2;
        int cy = viewport.y + viewport.h / 2 - 24;
        vector_icons::draw(r, IconKind::WhaleFluke, Rect{cx - 32, cy - 32, 64, 64},
                           theme.accent.with_alpha(150));

        const std::string headline = selection_mode_
            ? tr("gallery.import_empty_title")
            : tr("gallery.empty_title");
        const std::string sub = selection_mode_
            ? (import_device_hint_ ? tr("gallery.import_device_empty_sub")
                                   : tr("gallery.import_empty_sub"))
            : tr("gallery.empty_sub");
        int hw = 0, hh = 0, sw = 0, sh = 0;
        fonts.measure(headline, 18, hw, hh);
        fonts.measure(sub, 14, sw, sh);
        const int max_w = std::max(120, viewport.w - 48);
        fonts.draw_text_ellipsized(r, headline, std::max(viewport.x + 24, cx - hw / 2), cy + 44,
                                   max_w, 18, theme.text);
        fonts.draw_text_ellipsized(r, sub, std::max(viewport.x + 24, cx - sw / 2), cy + 72,
                                   max_w, 14,
                                   (selection_mode_ && import_device_hint_) ? theme.accent
                                                                            : theme.text_muted);

        SDL_RenderSetClipRect(r, nullptr);
        return;
    }

    const GridLayout& gl = ensure_layout(viewport);
    clamp_scroll(viewport);

    const bool dragging_bar = scrollbar_.dragging();
    const bool fast_scrolling = (scroll_settle_sec_ < kScrollSettleDelaySec);

    // If user jumped far across a huge 2500+ gallery and has settled (even while holding scrollbar),
    // drop stale off-screen jobs so the newly settled viewport loads immediately.
    if (!fast_scrolling &&
        std::abs(scroll_y_ - last_thumb_scroll_y_) > static_cast<double>(viewport.h) * 2.5) {
        thumbs.cancel_pending_view_jobs();
        last_thumb_scroll_y_ = scroll_y_;
    }

    const int row_step = std::max(1, gl.cell_h + gl.gap);
    const double vis_top = scroll_y_;
    const double vis_bot = scroll_y_ + viewport.h;
    const bool do_lookahead = !dragging_bar;
    const bool lookahead_cached_only = (fast_scrolling || std::abs(pan_vel_y_) > 450.0);

    // Directional velocity-based lookahead: predict ~0.55s ahead in the direction of motion
    // (up to 12 extra rows) so thumbnails are already decoded & uploaded before entering the viewport!
    int rows_above = 2;
    int rows_below = 3;
    if (do_lookahead && std::abs(pan_vel_y_) > 40.0) {
        const double ahead_px = std::clamp(std::abs(pan_vel_y_) * 0.55,
                                           0.0, static_cast<double>(viewport.h) * 3.5);
        const int extra_rows = std::clamp(
            static_cast<int>(std::ceil(ahead_px / static_cast<double>(row_step))),
            1, 12);
        if (pan_vel_y_ > 0.0) {
            rows_above = 1;
            rows_below = 3 + extra_rows;
        } else {
            rows_above = 3 + extra_rows;
            rows_below = 1;
        }
    }
    const double pre_top = do_lookahead ? (vis_top - static_cast<double>(row_step) * rows_above) : vis_top;
    const double pre_bot = do_lookahead ? (vis_bot + static_cast<double>(row_step) * rows_below) : vis_bot;

    for (size_t sidx = 0; sidx < gl.sections.size(); ++sidx) {
        const auto& sec = gl.sections[sidx];
        // Fast section culling
        double sec_end = static_cast<double>(sec.y_grid + sec.rows * row_step);
        if (sec_end < pre_top) continue;
        if (static_cast<double>(sec.y_header) > pre_bot) break;

        // Draw foldable section header bar (click to fold / unfold folder or date group!)
        if (!sec.header.empty()) {
            const float hyf = static_cast<float>(static_cast<double>(viewport.y + sec.y_header) - scroll_y_);
            int hy = static_cast<int>(std::lround(hyf));
            const float h_sub_dy = hyf - static_cast<float>(hy);
            if (hy + gl.header_h >= viewport.y && hy <= viewport.y + viewport.h) {
                const bool hhov = (static_cast<int>(sidx) == hovered_header_);
                int bar_x = viewport.x + gl.pad_x;
                int bar_w = viewport.w - gl.pad_x * 2 - gl.scrollbar_w;
                if (hhov) {
                    ui_draw::fill_rounded_rect_f(r, static_cast<float>(bar_x - 6), hyf + 1.0f,
                                                 static_cast<float>(bar_w + 12),
                                                 static_cast<float>(gl.header_h - 4),
                                                 6, theme.card_hover);
                }

                // Crisp chevron: ">" when folded, "v" when expanded
                int chev_cx = bar_x + 7;
                int chev_cy = hy + gl.header_h / 2 - 1;
                ui_draw::set_color(r, hhov ? theme.accent_hover : theme.accent);
                if (sec.collapsed) {
                    SDL_RenderDrawLine(r, chev_cx - 3, chev_cy - 5, chev_cx + 3, chev_cy);
                    SDL_RenderDrawLine(r, chev_cx + 3, chev_cy, chev_cx - 3, chev_cy + 5);
                    SDL_RenderDrawLine(r, chev_cx - 2, chev_cy - 5, chev_cx + 4, chev_cy);
                    SDL_RenderDrawLine(r, chev_cx + 4, chev_cy, chev_cx - 2, chev_cy + 5);
                } else {
                    SDL_RenderDrawLine(r, chev_cx - 5, chev_cy - 3, chev_cx, chev_cy + 3);
                    SDL_RenderDrawLine(r, chev_cx, chev_cy + 3, chev_cx + 5, chev_cy - 3);
                    SDL_RenderDrawLine(r, chev_cx - 5, chev_cy - 2, chev_cx, chev_cy + 4);
                    SDL_RenderDrawLine(r, chev_cx, chev_cy + 4, chev_cx + 5, chev_cy - 2);
                }

                int hw = 0, hh = 0;
                fonts.measure(sec.header, 15, hw, hh);
                fonts.draw_text_f(r, sec.header, static_cast<float>(bar_x + 22),
                                  static_cast<float>(hy + (gl.header_h - hh) / 2 - 1) + h_sub_dy,
                                  15, hhov ? theme.accent : theme.text);

                int line_x = bar_x + 22 + hw + 14;
                int line_right = bar_x + bar_w;
                if (selection_mode_) {
                    Rect sp = section_select_pill_rect(sec, gl, viewport);
                    line_right = sp.x - 10;

                    bool any_sel_item = false;
                    bool all_sel = true;
                    const size_t sec_end = std::min(items_.size(), sec.start_index + sec.count);
                    for (size_t k = sec.start_index; k < sec_end; ++k) {
                        if (!is_item_selectable(k)) continue;
                        any_sel_item = true;
                        if (k >= selected_.size() || !selected_[k]) {
                            all_sel = false;
                            break;
                        }
                    }
                    if (any_sel_item) {
                        const bool pill_hov = hhov && hover_header_select_;
                        Color pbg = all_sel
                                        ? theme.accent.with_alpha(pill_hov ? 235 : 200)
                                        : (pill_hov ? theme.button_hover : theme.button_bg);
                        Color pfg = all_sel ? theme.text_on_accent : theme.text_muted;
                        ui_draw::fill_rounded_rect(r, sp, 6, pbg);
                        ui_draw::draw_rounded_rect(r, sp, 6,
                                                   (all_sel || pill_hov) ? theme.accent : theme.card_border);
                        std::string plabel = all_sel
                                                 ? tr("gallery.deselect_group", "Deselect")
                                                 : tr("gallery.select_group", "Select");
                        int pw = 0, ph = 0;
                        fonts.measure(plabel, 12, pw, ph);
                        fonts.draw_text_ellipsized(r, plabel,
                                                   sp.x + std::max(6, (sp.w - pw) / 2),
                                                   sp.y + (sp.h - ph) / 2,
                                                   sp.w - 10, 12, pfg);
                    }
                }
                int line_w = line_right - line_x;
                if (line_w > 20) {
                    SDL_FRect hline{static_cast<float>(line_x),
                                    hyf + static_cast<float>(gl.header_h) * 0.5f - 1.0f,
                                    static_cast<float>(line_w), 1.0f};
                    ui_draw::set_color(r, hhov ? theme.accent.with_alpha(120) : theme.card_border);
                    SDL_RenderFillRectF(r, &hline);
                }
            }
        }

        if (sec.collapsed || sec.rows <= 0) continue;

        // Jump straight to visible/prefetch row range inside this section (O(visible), not O(N))
        int first_row = std::max(0, static_cast<int>(std::floor((pre_top - sec.y_grid) / row_step)));
        int last_row = std::min(sec.rows - 1,
                                static_cast<int>(std::ceil((pre_bot - sec.y_grid) / row_step)));

        for (int row = first_row; row <= last_row; ++row) {
            double row_doc_y = static_cast<double>(sec.y_grid + row * row_step);
            if (row_doc_y + gl.cell_h < pre_top || row_doc_y > pre_bot) continue;

            const bool is_visible = (row_doc_y + gl.cell_h >= vis_top && row_doc_y <= vis_bot);
            int priority = 200;
            if (!is_visible) {
                const double dist_px = (row_doc_y > vis_bot)
                                           ? (row_doc_y - vis_bot)
                                           : (vis_top - (row_doc_y + gl.cell_h));
                const int rows_away = std::max(0, static_cast<int>(dist_px / row_step));
                priority = std::max(80, 145 - rows_away * 5);
            }

            for (int col = 0; col < gl.cols; ++col) {
                size_t local = static_cast<size_t>(row) * gl.cols + static_cast<size_t>(col);
                if (local >= sec.count) break;
                size_t idx = sec.start_index + local;
                const auto& item = items_[idx];

                if (!is_visible) {
                    if (do_lookahead) {
                        for (const auto& pk : item.previews) {
                            if (lookahead_cached_only) {
                                (void)thumbs.request_cached_only(pk, priority);
                            } else {
                                (void)thumbs.request_texture(pk, priority);
                            }
                        }
                    }
                    continue;
                }

                int x = viewport.x + gl.pad_x + col * (gl.cell_w + gl.gap);
                const double yf = static_cast<double>(viewport.y + sec.y_grid + row * row_step) - scroll_y_;
                int y = static_cast<int>(std::lround(yf));
                const float sub_dy = static_cast<float>(yf - static_cast<double>(y));
                const bool is_hover = (static_cast<int>(idx) == hovered_index_);
                const bool is_selected = (selection_mode_ && idx < selected_.size() && selected_[idx]);

                Rect card{x, y, gl.cell_w, gl.cell_h};
                const bool compact_fm = file_manager_mode_;
                const bool frameless_img = (!compact_fm && frameless_tiles_ && is_media_kind(item.kind));
                if (compact_fm) {
                    const bool dark_theme = (theme.bg.r < 128);
                    if (is_selected) {
                        ui_draw::fill_rounded_rect_f(
                            r, static_cast<float>(x), static_cast<float>(yf),
                            static_cast<float>(gl.cell_w), static_cast<float>(gl.cell_h), 7,
                            theme.accent.with_alpha(dark_theme ? 62 : 44));
                    } else if (is_hover) {
                        ui_draw::fill_rounded_rect_f(
                            r, static_cast<float>(x), static_cast<float>(yf),
                            static_cast<float>(gl.cell_w), static_cast<float>(gl.cell_h), 7,
                            theme.card_hover);
                    }
                } else if (!frameless_img) {
                    ui_draw::fill_rounded_rect_f(r, static_cast<float>(x), static_cast<float>(yf),
                                                 static_cast<float>(gl.cell_w),
                                                 static_cast<float>(gl.cell_h),
                                                 frameless_tiles_ ? 6 : 10,
                                                 is_hover ? theme.card_hover : theme.card_bg);
                }

                const int inset = frameless_img ? 0 : (frameless_tiles_ ? 3 : 6);
                Rect media_box = compact_fm
                                     ? Rect{x + (gl.cell_w - 64) / 2, y + 4, 64, 64}
                                     : Rect{x + inset, y + inset, gl.cell_w - inset * 2,
                                            gl.media_h - inset};

                if (is_media_kind(item.kind)) {
                    ThumbTexture tex{};
                    if (!item.previews.empty()) {
                        tex = fast_scrolling
                                  ? thumbs.request_cached_only(item.previews[0], priority)
                                  : thumbs.request_texture(item.previews[0], priority);
                    }
                    Rect img_bounds = media_box;
                    if (tex.texture) {
                        Rect dst = ui_draw::fit_aspect(tex.width, tex.height, media_box);
                        img_bounds = dst;
                        SDL_FRect fdst{
                            static_cast<float>(dst.x),
                            static_cast<float>(dst.y) + sub_dy,
                            static_cast<float>(dst.w),
                            static_cast<float>(dst.h),
                        };
                        // Gently dim unselected photos during import so ticked ones pop clearly
                        if (selection_mode_ && !is_selected) {
                            SDL_SetTextureAlphaMod(tex.texture, 135);
                        } else {
                            SDL_SetTextureAlphaMod(tex.texture, 255);
                        }
                        SDL_RenderCopyF(r, tex.texture, nullptr, &fdst);
                        SDL_SetTextureAlphaMod(tex.texture, 255);
                    } else {
                        ui_draw::fill_rounded_rect(r, media_box, frameless_img ? 3 : 6,
                                                   theme.placeholder_bg);
                        if (item.kind == ItemKind::Video) {
                            // Crisp ocean-themed Play emblem when video thumb is loading or unavailable
                            const int psize = std::clamp(std::min(media_box.w, media_box.h) / 3, 28, 48);
                            Rect pcirc{media_box.x + (media_box.w - psize) / 2,
                                       media_box.y + (media_box.h - psize) / 2, psize, psize};
                            ui_draw::fill_rounded_rect(r, pcirc, psize / 2,
                                                       theme.badge_bg.with_alpha(200));
                            ui_draw::draw_rounded_rect(r, pcirc, psize / 2, theme.accent);
                            int icon_sz = std::max(14, psize / 2);
                            vector_icons::draw(r, IconKind::Play,
                                               Rect{pcirc.x + (psize - icon_sz) / 2 + 2,
                                                    pcirc.y + (psize - icon_sz) / 2,
                                                    icon_sz, icon_sz},
                                               theme.accent);
                        }
                    }

                    // Video play badge pill (bottom-right) so videos stand out cleanly among photos
                    if (item.kind == ItemKind::Video) {
                        if (compact_fm) {
                            Rect vdot{media_box.x + media_box.w - 18,
                                      media_box.y + media_box.h - 18, 16, 16};
                            ui_draw::fill_rounded_rect(r, vdot, 8, theme.badge_bg.with_alpha(225));
                            vector_icons::draw(r, IconKind::Play,
                                               Rect{vdot.x + 3, vdot.y + 3, 10, 10}, theme.accent);
                        } else {
                            std::string vtag = path_to_utf8(item.path.extension());
                            if (!vtag.empty() && vtag[0] == '.') vtag.erase(0, 1);
                            for (char& ch : vtag) {
                                ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                            }
                            if (vtag.empty() || vtag.size() > 5) vtag = "VID";

                            int vtw = 0, vth = 0;
                            fonts.measure(vtag, 11, vtw, vth);
                            const int bh = 21;
                            const int bw = 18 + vtw + 10;
                            Rect vbadge{img_bounds.x + img_bounds.w - bw - 6,
                                        img_bounds.y + img_bounds.h - bh - 6, bw, bh};
                            if (vbadge.x >= img_bounds.x + 2 && vbadge.y >= img_bounds.y + 2) {
                                ui_draw::fill_rounded_rect(r, vbadge, 6, theme.badge_bg.with_alpha(215));
                                vector_icons::draw(r, IconKind::Play,
                                                   Rect{vbadge.x + 6, vbadge.y + 4, 12, 12},
                                                   theme.accent);
                                fonts.draw_text(r, vtag, vbadge.x + 21, vbadge.y + (bh - vth) / 2,
                                                11, theme.badge_text);
                            }
                        }
                    }

                    if (frameless_img && (is_selected || is_hover)) {
                        ui_draw::set_color(r, theme.accent);
                        SDL_Rect b1 = img_bounds.to_sdl();
                        SDL_RenderDrawRect(r, &b1);
                        if (is_selected && b1.w > 2 && b1.h > 2) {
                            SDL_Rect b2{b1.x + 1, b1.y + 1, b1.w - 2, b1.h - 2};
                            SDL_RenderDrawRect(r, &b2);
                        }
                    }

                    // Selection / Import tick overlay
                    if (selection_mode_) {
                        if (compact_fm) {
                            Rect chk{x + 4, y + 4, 16, 16};
                            if (is_selected) {
                                ui_draw::fill_rounded_rect(r, chk, 4, theme.accent);
                                vector_icons::draw(r, IconKind::Save,
                                                   Rect{chk.x + 2, chk.y + 2, 12, 12},
                                                   theme.text_on_accent);
                            } else if (is_hover) {
                                ui_draw::fill_rounded_rect(r, chk, 4, theme.badge_bg.with_alpha(210));
                                ui_draw::draw_rounded_rect(r, chk, 4, theme.accent);
                            }
                            if (item.already_imported) {
                                Rect dot{x + gl.cell_w - 14, y + 5, 9, 9};
                                ui_draw::fill_rounded_rect(r, dot, 4, theme.text_muted.with_alpha(190));
                            }
                        } else {
                            Rect chk{frameless_img ? (img_bounds.x + 6) : (x + 12),
                                     frameless_img ? (img_bounds.y + 6) : (y + 12), 24, 24};
                            if (is_selected) {
                                ui_draw::fill_rounded_rect(r, chk, 6, theme.accent);
                                vector_icons::draw(r, IconKind::Save,
                                                   Rect{chk.x + 4, chk.y + 4, 16, 16},
                                                   theme.text_on_accent);
                            } else {
                                ui_draw::fill_rounded_rect(r, chk, 6, theme.badge_bg);
                                ui_draw::draw_rounded_rect(r, chk, 6,
                                                           is_hover ? theme.accent : theme.badge_text);
                            }

                            if (item.already_imported) {
                                const std::string imp_txt = tr("import.badge_imported", "Imported");
                                int iw = 0, ih = 0;
                                fonts.measure(imp_txt, 11, iw, ih);
                                Rect badge{img_bounds.x + img_bounds.w - iw - 14, img_bounds.y + 6,
                                           iw + 12, 20};
                                ui_draw::fill_rounded_rect(r, badge, 5, theme.badge_bg);
                                fonts.draw_text(r, imp_txt, badge.x + 6, badge.y + (20 - ih) / 2, 11,
                                                theme.text_muted);
                            }
                        }
                    } else if (!compact_fm && (item.favorite || is_hover) &&
                               !(!item.previews.empty() && item.previews[0].is_archive_member())) {
                        // Subtle Favorites heart button top-left of image
                        Rect hbox = heart_rect_for_card(card);
                        ui_draw::fill_rounded_rect(
                            r, hbox, 7,
                            item.favorite ? theme.badge_bg : theme.badge_bg.with_alpha(150));
                        Color hc = item.favorite
                            ? Color{236, 98, 122, 255}
                            : ((is_hover && hover_heart_) ? Color{236, 98, 122, 255}
                                                          : theme.badge_text);
                        vector_icons::draw(r, item.favorite ? IconKind::HeartFilled : IconKind::Heart,
                                           Rect{hbox.x + 5, hbox.y + 5, 16, 16}, hc);
                    }
                } else {
                    // Sub-directory or .cbz archive: 2x2 collage of first 4 images
                    const size_t n = std::min<size_t>(item.previews.size(), 4);
                    const int g = 3;
                    Rect slots[4]{};
                    if (n <= 1) {
                        slots[0] = media_box;
                    } else if (n == 2) {
                        int hw = (media_box.w - g) / 2;
                        slots[0] = Rect{media_box.x, media_box.y, hw, media_box.h};
                        slots[1] = Rect{media_box.x + hw + g, media_box.y, media_box.w - hw - g, media_box.h};
                    } else if (n == 3) {
                        int hw = (media_box.w - g) / 2;
                        int hh = (media_box.h - g) / 2;
                        slots[0] = Rect{media_box.x, media_box.y, hw, media_box.h};
                        slots[1] = Rect{media_box.x + hw + g, media_box.y, media_box.w - hw - g, hh};
                        slots[2] = Rect{media_box.x + hw + g, media_box.y + hh + g, media_box.w - hw - g,
                                        media_box.h - hh - g};
                    } else {
                        int hw = (media_box.w - g) / 2;
                        int hh = (media_box.h - g) / 2;
                        slots[0] = Rect{media_box.x, media_box.y, hw, hh};
                        slots[1] = Rect{media_box.x + hw + g, media_box.y, media_box.w - hw - g, hh};
                        slots[2] = Rect{media_box.x, media_box.y + hh + g, hw, media_box.h - hh - g};
                        slots[3] = Rect{media_box.x + hw + g, media_box.y + hh + g, media_box.w - hw - g,
                                        media_box.h - hh - g};
                    }

                    for (size_t s = 0; s < n; ++s) {
                        ThumbTexture tex = fast_scrolling
                            ? thumbs.request_cached_only(item.previews[s], priority)
                            : thumbs.request_texture(item.previews[s], priority);
                        if (tex.texture) {
                            SDL_Rect src = ui_draw::cover_source_rect(tex.width, tex.height,
                                                                      slots[s].w, slots[s].h);
                            SDL_FRect fdst{
                                static_cast<float>(slots[s].x),
                                static_cast<float>(slots[s].y) + sub_dy,
                                static_cast<float>(slots[s].w),
                                static_cast<float>(slots[s].h),
                            };
                            SDL_RenderCopyF(r, tex.texture, &src, &fdst);
                        } else {
                            ui_draw::fill_rounded_rect_f(r, static_cast<float>(slots[s].x),
                                                         static_cast<float>(slots[s].y) + sub_dy,
                                                         static_cast<float>(slots[s].w),
                                                         static_cast<float>(slots[s].h),
                                                         4, theme.placeholder_bg);
                        }
                    }

                    bool is_zip = false;
                    if (item.kind == ItemKind::Archive) {
                        const std::string ext = lower_extension(item.path);
                        is_zip = (ext == ".zip");
                    }
                    IconKind badge_icon = (item.kind == ItemKind::Archive && !is_zip)
                                              ? IconKind::BookCbz
                                              : IconKind::Folder;
                    if (compact_fm) {
                        Rect fdot{media_box.x + media_box.w - 18,
                                  media_box.y + media_box.h - 18, 17, 17};
                        ui_draw::fill_rounded_rect(r, fdot, 5, theme.badge_bg.with_alpha(230));
                        vector_icons::draw(r, badge_icon,
                                           Rect{fdot.x + 3, fdot.y + 3, 11, 11}, theme.accent);
                    } else {
                        std::string badge_txt =
                            (item.kind == ItemKind::Archive ? (is_zip ? "ZIP " : "CBZ ") : "") +
                            std::to_string(item.item_count);
                        int btw = 0, bth = 0;
                        fonts.measure(badge_txt, 12, btw, bth);
                        int badge_w = 18 + btw + 10;
                        int badge_h = 22;
                        Rect badge{media_box.x + media_box.w - badge_w - 6, media_box.y + 6,
                                   badge_w, badge_h};
                        ui_draw::fill_rounded_rect(r, badge, 6, theme.badge_bg);
                        vector_icons::draw(r, badge_icon,
                                           Rect{badge.x + 5, badge.y + 4, 13, 13}, theme.accent);
                        fonts.draw_text(r, badge_txt, badge.x + 21, badge.y + (badge_h - bth) / 2, 12,
                                        theme.badge_text);
                    }
                }

                // Card border highlight (omitted for frameless photo tiles)
                if (compact_fm) {
                    if (is_selected || is_hover) {
                        ui_draw::draw_rounded_rect_f(r, static_cast<float>(x), static_cast<float>(yf),
                                                     static_cast<float>(gl.cell_w),
                                                     static_cast<float>(gl.cell_h), 7,
                                                     is_selected ? theme.accent
                                                                 : theme.accent.with_alpha(150));
                    }
                } else if (!frameless_img) {
                    const int radius = frameless_tiles_ ? 6 : 10;
                    Color border_c = (is_selected || is_hover) ? theme.accent : theme.card_border;
                    ui_draw::draw_rounded_rect_f(r, static_cast<float>(x), static_cast<float>(yf),
                                                 static_cast<float>(gl.cell_w),
                                                 static_cast<float>(gl.cell_h),
                                                 radius, border_c);
                    if (is_selected) {
                        ui_draw::draw_rounded_rect_f(
                            r, static_cast<float>(x + 1), static_cast<float>(yf) + 1.0f,
                            static_cast<float>(gl.cell_w - 2), static_cast<float>(gl.cell_h - 2),
                            radius - 1, theme.accent);
                    }
                }

                // Caption beneath media
                if (compact_fm) {
                    float text_yf = static_cast<float>(y + gl.media_h + 1) + sub_dy;
                    const int pad = 4;
                    int tw = 0, th = 0;
                    fonts.measure(item.name, 11, tw, th);
                    const int avail = gl.cell_w - pad * 2;
                    float tx = static_cast<float>(x + pad + std::max(0, (avail - tw) / 2));
                    fonts.draw_text_ellipsized_f(r, item.name, tx, text_yf, avail, 11,
                                                 (is_hover || is_selected) ? theme.text
                                                                           : theme.text_muted);
                } else {
                    float text_yf = static_cast<float>(y + gl.media_h + (frameless_tiles_ ? 4 : 6)) + sub_dy;
                    int text_pad = frameless_img ? 4 : 10;
                    fonts.draw_text_ellipsized_f(r, item.name, static_cast<float>(x + text_pad), text_yf,
                                                 gl.cell_w - text_pad * 2, 13,
                                                 (is_hover || is_selected) ? theme.text : theme.text_muted);
                }
            }
        }
    }

    // File-manager rectangle (marquee) selection overlay
    if (marquee_active_) {
        const int start_sy =
            viewport.y + static_cast<int>(std::lround(marquee_start_doc_y_ - scroll_y_));
        const int x0 = std::clamp(std::min(marquee_start_x_, marquee_cur_x_),
                                  viewport.x, viewport.x + viewport.w - gl.scrollbar_w);
        const int x1 = std::clamp(std::max(marquee_start_x_, marquee_cur_x_),
                                  viewport.x, viewport.x + viewport.w - gl.scrollbar_w);
        const int y0 = std::clamp(std::min(start_sy, marquee_cur_y_),
                                  viewport.y, viewport.y + viewport.h);
        const int y1 = std::clamp(std::max(start_sy, marquee_cur_y_),
                                  viewport.y, viewport.y + viewport.h);
        if (x1 > x0 && y1 > y0) {
            Rect mbox{x0, y0, x1 - x0, y1 - y0};
            ui_draw::fill_rect(r, mbox, theme.accent.with_alpha(52));
            ui_draw::draw_rect(r, mbox, theme.accent.with_alpha(230));
        }
    }

    // Compact hover filename + date tooltip bar at bottom-left in file-manager mode
    if (file_manager_mode_ && !marquee_active_ && !ctx_open_ &&
        hovered_index_ >= 0 && static_cast<size_t>(hovered_index_) < items_.size()) {
        const auto& hi = items_[static_cast<size_t>(hovered_index_)];
        std::string tip = hi.name;
        const int64_t ts = hi.date_taken > 0 ? hi.date_taken : hi.mtime;
        const std::string ymd = format_short_ymd(ts);
        if (!ymd.empty()) tip += "  ·  " + ymd;
        if (hi.already_imported) tip += "  ·  " + tr("import.badge_imported", "Imported");
        int tw = 0, th = 0;
        fonts.measure(tip, 12, tw, th);
        const int max_w = std::max(120, viewport.w - gl.scrollbar_w - 36);
        const int bw = std::min(max_w, tw + 20);
        const int bh = th + 10;
        Rect pill{viewport.x + 12, viewport.y + viewport.h - bh - 10, bw, bh};
        ui_draw::fill_rounded_rect(r, pill, 6, theme.badge_bg.with_alpha(230));
        ui_draw::draw_rounded_rect(r, pill, 6, theme.card_border);
        fonts.draw_text_ellipsized(r, tip, pill.x + 10, pill.y + 5, bw - 20, 12, theme.badge_text);
    }

    scrollbar_.set_bounds(Rect{viewport.x + viewport.w - gl.scrollbar_w, viewport.y,
                               gl.scrollbar_w, viewport.h});
    scrollbar_.set_metrics(scroll_y_, viewport.h, gl.content_h);
    scrollbar_.render(r, theme, fonts);

    // Floating timeline date/section pill beside the scrollbar thumb while scrubbing
    if (scrollbar_.dragging() && scrollbar_.is_scrollable() && !gl.sections.empty()) {
        std::string pill_label;
        const double probe_y = scroll_y_ + viewport.h * 0.15;
        for (const auto& sec : gl.sections) {
            double sec_end = static_cast<double>(sec.y_grid + sec.rows * row_step);
            if (probe_y <= sec_end || &sec == &gl.sections.back()) {
                if (!sec.header.empty()) {
                    pill_label = sec.header;
                } else if (sec.count > 0) {
                    int r_idx = std::clamp(
                        static_cast<int>((probe_y - sec.y_grid) / std::max(1, row_step)),
                        0, std::max(0, sec.rows - 1));
                    size_t idx = std::min(sec.start_index + sec.count - 1,
                                          sec.start_index + static_cast<size_t>(r_idx) * gl.cols);
                    const auto& it = items_[idx];
                    int64_t ts = it.date_taken > 0 ? it.date_taken : it.mtime;
                    pill_label = (ts > 0) ? format_month_year(ts) : it.name;
                }
                break;
            }
        }
        if (!pill_label.empty()) {
            int pw = 0, ph = 0;
            fonts.measure(pill_label, 14, pw, ph);
            int box_w = std::min(260, pw + 24);
            int box_h = ph + 14;
            Rect tr = scrollbar_.thumb_rect();
            int py = std::clamp(tr.y + (tr.h - box_h) / 2,
                                viewport.y + 8,
                                std::max(viewport.y + 8, viewport.y + viewport.h - box_h - 8));
            Rect pill{viewport.x + viewport.w - gl.scrollbar_w - box_w - 10, py, box_w, box_h};
            ui_draw::fill_rounded_rect(r, Rect{pill.x + 2, pill.y + 3, pill.w, pill.h}, 8,
                                       Color{0, 0, 0, 95});
            ui_draw::fill_rounded_rect(r, pill, 8, theme.badge_bg);
            ui_draw::draw_rounded_rect(r, pill, 8, theme.accent);
            fonts.draw_text_ellipsized(r, pill_label, pill.x + 12, pill.y + 7, box_w - 24, 14,
                                       theme.badge_text);
        }
    }

    if (autoscroll_active_) {
        const int dy = autoscroll_cur_y_ - autoscroll_origin_y_;
        const int dir_y = (std::abs(dy) > 16) ? ((dy > 0) ? 1 : -1) : 0;
        ui_draw::draw_autoscroll_indicator(r, autoscroll_origin_x_, autoscroll_origin_y_,
                                           false, true, 0, dir_y, theme);
    }

    // Floating Right-Click Context Menu
    if (ctx_open_ && !ctx_rows_.empty()) {
        const bool dark_theme = (theme.bg.r < 128);
        ui_draw::fill_rounded_rect(
            r, Rect{ctx_rect_.x + 2, ctx_rect_.y + 4, ctx_rect_.w, ctx_rect_.h},
            9, Color{0, 0, 0, 115});
        ui_draw::fill_rounded_rect(r, ctx_rect_, 9, theme.topbar_bg);
        ui_draw::draw_rounded_rect(r, ctx_rect_, 9, theme.card_border);

        const Color danger_fg = dark_theme ? Color{245, 115, 115, 255} : Color{195, 42, 48, 255};
        const Color danger_hover = dark_theme ? Color{195, 55, 65, 58} : Color{220, 60, 70, 34};

        for (size_t i = 0; i < ctx_rows_.size(); ++i) {
            const auto& row = ctx_rows_[i];
            if (row.separator_before) {
                int sy = row.rect.y - 5;
                ui_draw::fill_rect(r, Rect{ctx_rect_.x + 10, sy, ctx_rect_.w - 20, 1},
                                   theme.topbar_border);
            }

            const bool hovered = (static_cast<int>(i) == ctx_hover_);
            if (hovered) {
                ui_draw::fill_rounded_rect(r, row.rect, 6,
                                           row.danger ? danger_hover : theme.button_hover);
            }

            Color fg = row.danger ? danger_fg : theme.text;
            Color icon_c = row.danger
                               ? danger_fg
                               : (row.icon == IconKind::HeartFilled ? theme.accent : theme.text_muted);
            if (row.icon != IconKind::None) {
                Rect ibox{row.rect.x + 10, row.rect.y + (row.rect.h - 15) / 2, 15, 15};
                vector_icons::draw(r, row.icon, ibox, icon_c);
            }

            int tx = row.rect.x + 34;
            int max_w = (row.rect.x + row.rect.w) - tx - 10;
            int tw = 0, th = 0;
            fonts.measure(row.label, 14, tw, th);
            fonts.draw_text_ellipsized(r, row.label, tx,
                                       row.rect.y + (row.rect.h - th) / 2, max_w, 14, fg);
        }
    }

    SDL_RenderSetClipRect(r, nullptr);
}

} // namespace kujira
