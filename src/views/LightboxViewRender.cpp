#include "views/LightboxView.hpp"
#include "core/I18n.hpp"
#include "core/Strings.hpp"
#include "core/Utf8.hpp"
#include "index/ZipArchive.hpp"
#include "media/ThumbCache.hpp"
#include "ui/FontManager.hpp"
#include "ui/MenuModel.hpp"
#include "ui/MouseState.hpp"
#include "ui/Theme.hpp"

#include <SDL2/SDL_image.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace kujira {

namespace {

std::string format_file_size(uint64_t bytes) {
    char buf[32];
    if (bytes >= 1024ULL * 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else if (bytes >= 1024ULL) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

} // namespace

void LightboxView::render(SDL_Renderer* r,
                          const Rect& viewport,
                          const ThemePalette& theme,
                          FontManager& fonts,
                          ThumbCache& thumbs) {
    SDL_Rect clip = viewport.to_sdl();
    SDL_RenderSetClipRect(r, &clip);

    SDL_Texture* tex = (compare_original_ && original_texture_) ? original_texture_ : display_texture_;
    if (!edit_mode_ && !compare_original_ && anim_surfaces_.size() > 1 &&
        anim_frame_idx_ < anim_textures_.size() && anim_textures_[anim_frame_idx_]) {
        tex = anim_textures_[anim_frame_idx_];
    }
    int iw = (compare_original_ && full_surface_) ? full_surface_->w : tex_w_;
    int ih = (compare_original_ && full_surface_) ? full_surface_->h : tex_h_;

    if (!tex) {
        if (const MediaKey* mk = current_media()) {
            ThumbTexture thumb = thumbs.request_texture(*mk, 300);
            if (thumb.texture) {
                tex = thumb.texture;
                iw = thumb.width;
                ih = thumb.height;
                tex_w_ = iw;
                tex_h_ = ih;
            }
        }
    }

    render_image_pass(r, viewport, theme, fonts, tex, iw, ih);
    render_edge_nav(r, viewport, theme);
    render_info_popover(r, viewport, theme, fonts);
    render_context_menu(r, theme, fonts);

    SDL_RenderSetClipRect(r, nullptr);
}

void LightboxView::render_image_pass(SDL_Renderer* r, const Rect& viewport, const ThemePalette& theme, FontManager& fonts,
                         SDL_Texture* tex, int iw, int ih) {
    if (tex) {
        Rect img_rect = compute_image_screen_rect(viewport);
        if (compare_original_ && full_surface_) {
            const int pad = 24;
            Rect inner{viewport.x + pad, viewport.y + pad,
                       std::max(1, viewport.w - pad * 2), std::max(1, viewport.h - pad * 2)};
            img_rect = ui_draw::fit_aspect(iw, ih, inner);
        }
        SDL_Rect dst = img_rect.to_sdl();
        SDL_RenderCopy(r, tex, nullptr, &dst);

        if (compare_original_) {
            const std::string tag = tr("lightbox.original");
            int tw = 0, th = 0;
            fonts.measure(tag, 13, tw, th);
            Rect pill{viewport.x + (viewport.w - tw - 20) / 2, viewport.y + 14, tw + 20, th + 10};
            ui_draw::fill_rounded_rect(r, pill, 7, theme.badge_bg);
            ui_draw::draw_rounded_rect(r, pill, 7, theme.accent);
            fonts.draw_text(r, tag, pill.x + 10, pill.y + 5, 13, theme.badge_text);
        }

        // Slideshow smooth crossfade overlay of outgoing photo
        if (fade_texture_ && fade_alpha_ > 0.01) {
            const int pad = 24;
            Rect inner{viewport.x + pad, viewport.y + pad,
                       std::max(1, viewport.w - pad * 2), std::max(1, viewport.h - pad * 2)};
            Rect fdst = ui_draw::fit_aspect(fade_w_, fade_h_, inner);
            SDL_Rect sfdst = fdst.to_sdl();
            SDL_SetTextureAlphaMod(fade_texture_,
                                   static_cast<uint8_t>(std::clamp(fade_alpha_ * 255.0, 0.0, 255.0)));
            SDL_RenderCopy(r, fade_texture_, nullptr, &sfdst);
            SDL_SetTextureAlphaMod(fade_texture_, 255);
        }

        if (crop_mode_) {
            Rect cr = compute_crop_screen_rect(img_rect);
            Color veil{8, 14, 22, 165};
            ui_draw::fill_rect(r, Rect{img_rect.x, img_rect.y, img_rect.w, cr.y - img_rect.y}, veil);
            ui_draw::fill_rect(r, Rect{img_rect.x, cr.y + cr.h, img_rect.w,
                                       (img_rect.y + img_rect.h) - (cr.y + cr.h)}, veil);
            ui_draw::fill_rect(r, Rect{img_rect.x, cr.y, cr.x - img_rect.x, cr.h}, veil);
            ui_draw::fill_rect(r, Rect{cr.x + cr.w, cr.y, (img_rect.x + img_rect.w) - (cr.x + cr.w), cr.h},
                               veil);

            Color grid_c{235, 246, 255, 110};
            ui_draw::set_color(r, grid_c);
            SDL_RenderDrawLine(r, cr.x + cr.w / 3, cr.y, cr.x + cr.w / 3, cr.y + cr.h);
            SDL_RenderDrawLine(r, cr.x + (2 * cr.w) / 3, cr.y, cr.x + (2 * cr.w) / 3, cr.y + cr.h);
            SDL_RenderDrawLine(r, cr.x, cr.y + cr.h / 3, cr.x + cr.w, cr.y + cr.h / 3);
            SDL_RenderDrawLine(r, cr.x, cr.y + (2 * cr.h) / 3, cr.x + cr.w, cr.y + (2 * cr.h) / 3);

            ui_draw::draw_rect(r, cr, theme.accent);
            ui_draw::draw_rect(r, Rect{cr.x + 1, cr.y + 1, std::max(1, cr.w - 2), std::max(1, cr.h - 2)},
                               Color{255, 255, 255, 210});

            const int hs = 10;
            const int corners[4][2] = {
                {cr.x, cr.y},
                {cr.x + cr.w, cr.y},
                {cr.x, cr.y + cr.h},
                {cr.x + cr.w, cr.y + cr.h},
            };
            for (const auto& c : corners) {
                ui_draw::fill_rounded_rect(r, Rect{c[0] - hs / 2, c[1] - hs / 2, hs, hs}, 3,
                                           theme.accent);
                ui_draw::draw_rect(r, Rect{c[0] - hs / 2, c[1] - hs / 2, hs, hs},
                                   Color{255, 255, 255, 240});
            }

            if (full_surface_) {
                int cw = std::max(1, static_cast<int>(std::lround((edit_params_.crop_x1 - edit_params_.crop_x0) * full_surface_->w)));
                int ch = std::max(1, static_cast<int>(std::lround((edit_params_.crop_y1 - edit_params_.crop_y0) * full_surface_->h)));
                std::string dim = std::to_string(cw) + " x " + std::to_string(ch);
                int dw = 0, dh = 0;
                fonts.measure(dim, 12, dw, dh);
                Rect db{cr.x + (cr.w - dw - 14) / 2, cr.y + cr.h + 8, dw + 14, dh + 6};
                if (db.y + db.h > viewport.y + viewport.h - 6) db.y = cr.y + cr.h - db.h - 8;
                ui_draw::fill_rounded_rect(r, db, 5, theme.badge_bg);
                fonts.draw_text(r, dim, db.x + 7, db.y + 3, 12, theme.badge_text);
            }
        }
    } else {
        const std::string status = load_failed_
                                       ? tr("lightbox.load_failed", "Could not open image (check permissions)")
                                       : tr("lightbox.loading");
        int lw = 0, lh = 0;
        fonts.measure(status, 15, lw, lh);
        fonts.draw_text(r, status, viewport.x + (viewport.w - lw) / 2,
                        viewport.y + (viewport.h - lh) / 2, 15, theme.text_muted);
    }
}

void LightboxView::render_edge_nav(SDL_Renderer* r, const Rect& viewport, const ThemePalette& theme) {
    // Subtle edge prev/next buttons (hidden while cropping or in fullscreen slideshow auto-hide)
    if (!crop_mode_ && !chrome_hidden_) {
        const int bw = 44, bh = 72;
        prev_btn_rect_ = Rect{viewport.x + 16, viewport.y + (viewport.h - bh) / 2, bw, bh};
        next_btn_rect_ = Rect{viewport.x + viewport.w - bw - 16, viewport.y + (viewport.h - bh) / 2, bw, bh};

        if (index_ > 0) {
            Color bg = hover_prev_ ? theme.badge_bg : theme.badge_bg.with_alpha(95);
            ui_draw::fill_rounded_rect(r, prev_btn_rect_, 10, bg);
            int cx = prev_btn_rect_.x + bw / 2;
            int cy = prev_btn_rect_.y + bh / 2;
            ui_draw::set_color(r, hover_prev_ ? theme.accent : theme.badge_text);
            SDL_RenderDrawLine(r, cx + 6, cy - 12, cx - 6, cy);
            SDL_RenderDrawLine(r, cx - 6, cy, cx + 6, cy + 12);
            SDL_RenderDrawLine(r, cx + 5, cy - 12, cx - 7, cy);
            SDL_RenderDrawLine(r, cx - 7, cy, cx + 5, cy + 12);
        }

        if (index_ + 1 < images_.size()) {
            Color bg = hover_next_ ? theme.badge_bg : theme.badge_bg.with_alpha(95);
            ui_draw::fill_rounded_rect(r, next_btn_rect_, 10, bg);
            int cx = next_btn_rect_.x + bw / 2;
            int cy = next_btn_rect_.y + bh / 2;
            ui_draw::set_color(r, hover_next_ ? theme.accent : theme.badge_text);
            SDL_RenderDrawLine(r, cx - 6, cy - 12, cx + 6, cy);
            SDL_RenderDrawLine(r, cx + 6, cy, cx - 6, cy + 12);
            SDL_RenderDrawLine(r, cx - 5, cy - 12, cx + 7, cy);
            SDL_RenderDrawLine(r, cx + 7, cy, cx - 5, cy + 12);
        }
    } else {
        prev_btn_rect_ = Rect{};
        next_btn_rect_ = Rect{};
        hover_prev_ = false;
        hover_next_ = false;
    }
}

void LightboxView::render_info_popover(SDL_Renderer* r, const Rect& viewport, const ThemePalette& theme, FontManager& fonts) {
    // Photo Info Popover (bottom-right ocean-glass card)
    if (info_open_) {
        const MediaKey* mk = current_media();
        std::vector<std::pair<std::string, std::string>> rows;
        rows.emplace_back(tr("lightbox.info_file"), current_title());
        if (mk) {
            int64_t dt = current_exif_.date_taken_epoch > 0 ? current_exif_.date_taken_epoch : mk->mtime;
            rows.emplace_back(tr("lightbox.info_date"), format_date_human(dt));
            if (!current_exif_.camera_display().empty()) {
                rows.emplace_back(tr("lightbox.info_camera"), current_exif_.camera_display());
            }
            if (current_exif_.iso > 0 || current_exif_.f_number > 0.0 || current_exif_.focal_length > 0.0) {
                std::string shot;
                char b[32];
                if (current_exif_.focal_length > 0.0) {
                    std::snprintf(b, sizeof(b), "%.0fmm  ", current_exif_.focal_length);
                    shot += b;
                }
                if (current_exif_.f_number > 0.0) {
                    std::snprintf(b, sizeof(b), "f/%.1f  ", current_exif_.f_number);
                    shot += b;
                }
                if (current_exif_.exposure_time > 0.0) {
                    if (current_exif_.exposure_time < 0.5) {
                        std::snprintf(b, sizeof(b), "1/%.0fs  ", 1.0 / current_exif_.exposure_time);
                    } else {
                        std::snprintf(b, sizeof(b), "%.1fs  ", current_exif_.exposure_time);
                    }
                    shot += b;
                }
                if (current_exif_.iso > 0) {
                    shot += "ISO " + std::to_string(current_exif_.iso);
                }
                rows.emplace_back(tr("lightbox.info_shot"), shot);
            }
            if (full_surface_) {
                rows.emplace_back(tr("lightbox.info_size"),
                                  std::to_string(full_surface_->w) + " x " +
                                      std::to_string(full_surface_->h) + "  (" +
                                      format_file_size(mk->file_size) + ")");
            } else if (mk->file_size > 0) {
                rows.emplace_back(tr("lightbox.info_size"), format_file_size(mk->file_size));
            }
            rows.emplace_back(tr("lightbox.info_folder"),
                              path_filename_utf8(mk->file_path.parent_path()));
        }

        const int card_w = 310;
        const int row_h = 22;
        const int card_h = 24 + static_cast<int>(rows.size()) * row_h + 44;
        Rect card{viewport.x + viewport.w - card_w - 18,
                  viewport.y + viewport.h - card_h - 18, card_w, card_h};
        ui_draw::fill_rounded_rect(r, card, 10, theme.badge_bg);
        ui_draw::draw_rounded_rect(r, card, 10, theme.card_border);

        int cy = card.y + 14;
        for (const auto& [k, v] : rows) {
            fonts.draw_text(r, k, card.x + 14, cy, 12, theme.text_muted);
            fonts.draw_text_ellipsized(r, v, card.x + 80, cy, card_w - 94, 12, theme.badge_text);
            cy += row_h;
        }

        info_reveal_rect_ = Rect{card.x + 14, card.y + card.h - 36, card_w - 28, 26};
        ui_draw::fill_rounded_rect(r, info_reveal_rect_, 6,
                                   hover_info_reveal_ ? theme.accent : theme.button_bg);
        const std::string btn_txt = tr("menu.open_folder");
        int bw2 = 0, bh2 = 0;
        fonts.measure(btn_txt, 12, bw2, bh2);
        fonts.draw_text(r, btn_txt,
                        info_reveal_rect_.x + (info_reveal_rect_.w - bw2) / 2,
                        info_reveal_rect_.y + (info_reveal_rect_.h - bh2) / 2,
                        12, hover_info_reveal_ ? theme.text_on_accent : theme.text);
    } else {
        info_reveal_rect_ = Rect{};
        hover_info_reveal_ = false;
    }
}

void LightboxView::render_context_menu(SDL_Renderer* r, const ThemePalette& theme, FontManager& fonts) {
    // Floating Right-Click Context Menu
    if (ctx_open_ && !ctx_rows_.empty()) {
        ui::draw_menu(r, ctx_rect_, ctx_rows_, ctx_hover_, theme, fonts);
    }
}

} // namespace kujira
