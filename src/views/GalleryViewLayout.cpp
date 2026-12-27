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

        if (hit_heart && !selection_mode_ && !file_manager_mode_ && is_media_kind(items_[idx].kind) &&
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

} // namespace kujira
