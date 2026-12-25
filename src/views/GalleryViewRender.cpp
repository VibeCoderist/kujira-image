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

void GalleryView::render(SDL_Renderer* r,
                         const Rect& viewport,
                         const ThemePalette& theme,
                         FontManager& fonts,
                         ThumbCache& thumbs) {
    SDL_Rect clip = viewport.to_sdl();
    SDL_RenderSetClipRect(r, &clip);

    if (items_.empty()) {
        draw_empty_screen(r, viewport, theme, fonts);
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
        draw_section_header(r, sec, sidx, gl, viewport, theme, fonts);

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

                const double yf = static_cast<double>(viewport.y + sec.y_grid + row * row_step) - scroll_y_;
                draw_card(r, viewport, gl, theme, fonts, thumbs, idx, item, col, yf, priority, fast_scrolling);
            }
        }
    }

    // File-manager rectangle (marquee) selection overlay
        draw_marquee_overlay(r, viewport, gl, theme);
    // Compact hover filename + date tooltip bar at bottom-left in file-manager mode
        draw_fm_tooltip(r, viewport, gl, theme, fonts);

    scrollbar_.set_bounds(Rect{viewport.x + viewport.w - gl.scrollbar_w, viewport.y,
                               gl.scrollbar_w, viewport.h});
    scrollbar_.set_metrics(scroll_y_, viewport.h, gl.content_h);
    scrollbar_.render(r, theme, fonts);
    // Floating timeline date/section pill beside the scrollbar thumb while scrubbing
        draw_scrub_pill(r, viewport, gl, theme, fonts, row_step);

    if (autoscroll_.active) {
        const int dy = autoscroll_.cur_y - autoscroll_.origin_y;
        const int dir_y = (std::abs(dy) > 16) ? ((dy > 0) ? 1 : -1) : 0;
        ui_draw::draw_autoscroll_indicator(r, autoscroll_.origin_x, autoscroll_.origin_y,
                                           false, true, 0, dir_y, theme);
    }

    // Floating Right-Click Context Menu
        draw_context_menu(r, theme, fonts);
    SDL_RenderSetClipRect(r, nullptr);
}

void GalleryView::draw_empty_screen(SDL_Renderer* r, const Rect& viewport, const ThemePalette& theme, FontManager& fonts) {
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
}

void GalleryView::draw_section_header(SDL_Renderer* r, const Section& sec, size_t sidx, const GridLayout& gl, const Rect& viewport, const ThemePalette& theme, FontManager& fonts) {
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
}

void GalleryView::draw_card(SDL_Renderer* r, const Rect& viewport, const GridLayout& gl, const ThemePalette& theme, FontManager& fonts, ThumbCache& thumbs, size_t idx, const GalleryItem& item, int col, double yf, int priority, bool fast_scrolling) {
                int x = viewport.x + gl.pad_x + col * (gl.cell_w + gl.gap);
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

void GalleryView::draw_marquee_overlay(SDL_Renderer* r, const Rect& viewport, const GridLayout& gl, const ThemePalette& theme) {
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
}

void GalleryView::draw_fm_tooltip(SDL_Renderer* r, const Rect& viewport, const GridLayout& gl, const ThemePalette& theme, FontManager& fonts) {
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
}

void GalleryView::draw_scrub_pill(SDL_Renderer* r, const Rect& viewport, const GridLayout& gl, const ThemePalette& theme, FontManager& fonts, int row_step) {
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
}

void GalleryView::draw_context_menu(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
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
}

} // namespace kujira
