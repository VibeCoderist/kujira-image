#include "ui/Theme.hpp"

#include <algorithm>
#include <cmath>

namespace kujira {

const ThemePalette& theme_palette(ThemeMode mode) noexcept {
    static const ThemePalette kDarkOcean{
        .bg                    = Color{13, 21, 32, 255},   // #0D1520 abyssal ocean
        .topbar_bg             = Color{18, 30, 45, 255},   // #121E2D deep midnight
        .topbar_border         = Color{34, 56, 80, 255},   // #223850 hairline
        .card_bg               = Color{21, 34, 51, 255},   // #152233
        .card_hover            = Color{29, 48, 71, 255},   // #1D3047
        .card_border           = Color{38, 60, 86, 255},   // #263C56
        .button_bg             = Color{26, 43, 64, 255},   // #1A2B40
        .button_hover          = Color{37, 61, 89, 255},   // #253D59
        .button_active         = Color{45, 118, 156, 255}, // #2D769C
        .accent                = Color{78, 168, 206, 255}, // #4EA8CE cerulean
        .accent_hover          = Color{106, 192, 227, 255},
        .text                  = Color{234, 243, 248, 255},// #EAF3F8 seafoam
        .text_muted            = Color{140, 167, 192, 255},// #8CA7C0
        .text_on_accent        = Color{10, 20, 30, 255},
        .badge_bg              = Color{10, 19, 30, 212},
        .badge_text            = Color{232, 244, 250, 255},
        .scrollbar_track       = Color{18, 30, 45, 120},
        .scrollbar_thumb       = Color{72, 108, 138, 175},
        .scrollbar_thumb_hover = Color{98, 162, 198, 230},
        .slider_track          = Color{38, 61, 86, 255},
        .placeholder_bg        = Color{25, 42, 62, 255},
        .danger_fg             = Color{245, 115, 115, 255},
        .danger_hover          = Color{195, 55, 65, 58},
        .danger_row_bg         = Color{140, 42, 48, 220},
        .danger_row_text       = Color{230, 115, 120, 255},
        .danger_row_text_hover = Color{255, 240, 240, 255},
        .remove_hover          = Color{235, 100, 100, 255},
        .selection_fill        = Color{78, 168, 206, 62}, // accent alpha-62 selection tint
    };

    static const ThemePalette kLightSeaMist{
        .bg                    = Color{240, 245, 249, 255},// #F0F5F9 sea mist
        .topbar_bg             = Color{252, 254, 255, 255},// #FCFEFF foam white
        .topbar_border         = Color{208, 223, 235, 255},// #D0DFEB
        .card_bg               = Color{255, 255, 255, 255},
        .card_hover            = Color{232, 242, 249, 255},
        .card_border           = Color{205, 220, 232, 255},
        .button_bg             = Color{233, 241, 247, 255},
        .button_hover          = Color{215, 230, 242, 255},
        .button_active         = Color{36, 123, 160, 255}, // #247BA0 ocean teal
        .accent                = Color{36, 123, 160, 255},
        .accent_hover          = Color{27, 102, 134, 255},
        .text                  = Color{20, 38, 54, 255},   // #142636 deep slate
        .text_muted            = Color{92, 118, 140, 255}, // #5C768C
        .text_on_accent        = Color{255, 255, 255, 255},
        .badge_bg              = Color{18, 35, 51, 208},
        .badge_text            = Color{242, 248, 252, 255},
        .scrollbar_track       = Color{215, 228, 238, 120},
        .scrollbar_thumb       = Color{135, 164, 186, 185},
        .scrollbar_thumb_hover = Color{36, 123, 160, 225},
        .slider_track          = Color{200, 218, 232, 255},
        .placeholder_bg        = Color{226, 236, 244, 255},
        .danger_fg             = Color{195, 42, 48, 255},
        .danger_hover          = Color{220, 60, 70, 34},
        .danger_row_bg         = Color{140, 42, 48, 220},
        .danger_row_text       = Color{230, 115, 120, 255},
        .danger_row_text_hover = Color{255, 240, 240, 255},
        .remove_hover          = Color{235, 100, 100, 255},
        .selection_fill        = Color{36, 123, 160, 44}, // accent alpha-44 selection tint
    };

    return mode == ThemeMode::LightSeaMist ? kLightSeaMist : kDarkOcean;
}

namespace ui_draw {

void set_color(SDL_Renderer* r, Color c) {
    SDL_SetRenderDrawBlendMode(r, c.a < 255 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

void fill_rect(SDL_Renderer* r, const Rect& rect, Color c) {
    if (rect.w <= 0 || rect.h <= 0) return;
    set_color(r, c);
    SDL_Rect sr = rect.to_sdl();
    SDL_RenderFillRect(r, &sr);
}

void draw_rect(SDL_Renderer* r, const Rect& rect, Color c) {
    if (rect.w <= 0 || rect.h <= 0) return;
    set_color(r, c);
    SDL_Rect sr = rect.to_sdl();
    SDL_RenderDrawRect(r, &sr);
}

void fill_rounded_rect(SDL_Renderer* r, const Rect& rect, int radius, Color c) {
    if (rect.w <= 0 || rect.h <= 0) return;
    int rad = std::clamp(radius, 0, std::min(rect.w, rect.h) / 2);
    if (rad <= 1) {
        fill_rect(r, rect, c);
        return;
    }

    set_color(r, c);

    // Center vertical body
    SDL_Rect mid{rect.x, rect.y + rad, rect.w, rect.h - 2 * rad};
    if (mid.h > 0) SDL_RenderFillRect(r, &mid);

    // Rounded top and bottom caps using horizontal scanlines
    const float rf = static_cast<float>(rad);
    for (int dy = 0; dy < rad; ++dy) {
        float y = rf - static_cast<float>(dy) - 0.5f;
        int dx = static_cast<int>(std::floor(rf - std::sqrt(std::max(0.0f, rf * rf - y * y))));
        int x0 = rect.x + dx;
        int x1 = rect.x + rect.w - 1 - dx;
        if (x1 >= x0) {
            SDL_RenderDrawLine(r, x0, rect.y + dy, x1, rect.y + dy);
            SDL_RenderDrawLine(r, x0, rect.y + rect.h - 1 - dy, x1, rect.y + rect.h - 1 - dy);
        }
    }
}

void draw_rounded_rect(SDL_Renderer* r, const Rect& rect, int radius, Color c) {
    if (rect.w <= 0 || rect.h <= 0) return;
    int rad = std::clamp(radius, 0, std::min(rect.w, rect.h) / 2);
    if (rad <= 1) {
        draw_rect(r, rect, c);
        return;
    }

    set_color(r, c);

    // Straight edges
    SDL_RenderDrawLine(r, rect.x + rad, rect.y, rect.x + rect.w - 1 - rad, rect.y);
    SDL_RenderDrawLine(r, rect.x + rad, rect.y + rect.h - 1, rect.x + rect.w - 1 - rad, rect.y + rect.h - 1);
    SDL_RenderDrawLine(r, rect.x, rect.y + rad, rect.x, rect.y + rect.h - 1 - rad);
    SDL_RenderDrawLine(r, rect.x + rect.w - 1, rect.y + rad, rect.x + rect.w - 1, rect.y + rect.h - 1 - rad);

    // Corner arcs
    const float rf = static_cast<float>(rad);
    int prev_dx = rad;
    for (int dy = 0; dy <= rad; ++dy) {
        float y = rf - static_cast<float>(dy);
        int dx = static_cast<int>(std::lround(rf - std::sqrt(std::max(0.0f, rf * rf - y * y))));
        int x_start = std::min(dx, prev_dx);
        int x_end = std::max(dx, prev_dx);
        for (int sx = x_start; sx <= x_end; ++sx) {
            SDL_RenderDrawPoint(r, rect.x + sx, rect.y + dy);
            SDL_RenderDrawPoint(r, rect.x + rect.w - 1 - sx, rect.y + dy);
            SDL_RenderDrawPoint(r, rect.x + sx, rect.y + rect.h - 1 - dy);
            SDL_RenderDrawPoint(r, rect.x + rect.w - 1 - sx, rect.y + rect.h - 1 - dy);
        }
        prev_dx = dx;
    }
}

void fill_rounded_rect_f(SDL_Renderer* r, float x, float y, float w, float h, int radius, Color c) {
    if (w <= 0.0f || h <= 0.0f) return;
    int rad = std::clamp(radius, 0, static_cast<int>(std::min(w, h) * 0.5f));
    set_color(r, c);
    if (rad <= 1) {
        SDL_FRect sr{x, y, w, h};
        SDL_RenderFillRectF(r, &sr);
        return;
    }

    const float rf = static_cast<float>(rad);
    SDL_FRect mid{x, y + rf, w, h - 2.0f * rf};
    if (mid.h > 0.0f) SDL_RenderFillRectF(r, &mid);

    for (int dy = 0; dy < rad; ++dy) {
        float cy = rf - static_cast<float>(dy) - 0.5f;
        float dx = std::floor(rf - std::sqrt(std::max(0.0f, rf * rf - cy * cy)));
        float x0 = x + dx;
        float span = w - 2.0f * dx;
        if (span > 0.0f) {
            SDL_FRect top{x0, y + static_cast<float>(dy), span, 1.0f};
            SDL_FRect bot{x0, y + h - 1.0f - static_cast<float>(dy), span, 1.0f};
            SDL_RenderFillRectF(r, &top);
            SDL_RenderFillRectF(r, &bot);
        }
    }
}

void draw_rounded_rect_f(SDL_Renderer* r, float x, float y, float w, float h, int radius, Color c) {
    if (w <= 0.0f || h <= 0.0f) return;
    int rad = std::clamp(radius, 0, static_cast<int>(std::min(w, h) * 0.5f));
    set_color(r, c);
    if (rad <= 1) {
        SDL_FRect sr{x, y, w, h};
        SDL_RenderDrawRectF(r, &sr);
        return;
    }

    const float rf = static_cast<float>(rad);
    SDL_RenderDrawLineF(r, x + rf, y, x + w - 1.0f - rf, y);
    SDL_RenderDrawLineF(r, x + rf, y + h - 1.0f, x + w - 1.0f - rf, y + h - 1.0f);
    SDL_RenderDrawLineF(r, x, y + rf, x, y + h - 1.0f - rf);
    SDL_RenderDrawLineF(r, x + w - 1.0f, y + rf, x + w - 1.0f, y + h - 1.0f - rf);

    int prev_dx = rad;
    for (int dy = 0; dy <= rad; ++dy) {
        float cy = rf - static_cast<float>(dy);
        int dx = static_cast<int>(std::lround(rf - std::sqrt(std::max(0.0f, rf * rf - cy * cy))));
        int x_start = std::min(dx, prev_dx);
        int x_end = std::max(dx, prev_dx);
        float dyf = static_cast<float>(dy);
        for (int sx = x_start; sx <= x_end; ++sx) {
            float sxf = static_cast<float>(sx);
            SDL_RenderDrawPointF(r, x + sxf, y + dyf);
            SDL_RenderDrawPointF(r, x + w - 1.0f - sxf, y + dyf);
            SDL_RenderDrawPointF(r, x + sxf, y + h - 1.0f - dyf);
            SDL_RenderDrawPointF(r, x + w - 1.0f - sxf, y + h - 1.0f - dyf);
        }
        prev_dx = dx;
    }
}

void fill_circle(SDL_Renderer* r, int cx, int cy, int radius, Color c) {
    if (radius <= 0) return;
    set_color(r, c);
    for (int dy = -radius; dy <= radius; ++dy) {
        int dx = static_cast<int>(std::floor(std::sqrt(static_cast<double>(radius * radius - dy * dy)) + 0.25));
        SDL_RenderDrawLine(r, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

void draw_autoscroll_indicator(SDL_Renderer* r,
                               int cx,
                               int cy,
                               bool allow_horiz,
                               bool allow_vert,
                               int dir_x,
                               int dir_y,
                               const ThemePalette& theme) {
    constexpr int kRad = 16;
    // Soft drop shadow + translucent disc
    fill_circle(r, cx + 1, cy + 2, kRad + 1, Color{0, 0, 0, 95});
    fill_circle(r, cx, cy, kRad, theme.topbar_bg.with_alpha(232));

    // Crisp outer ring
    set_color(r, (dir_x != 0 || dir_y != 0) ? theme.accent : theme.card_border);
    int prev_dx = kRad;
    for (int dy = 0; dy <= kRad; ++dy) {
        double fy = static_cast<double>(dy);
        int dx = static_cast<int>(std::lround(std::sqrt(std::max(0.0, static_cast<double>(kRad * kRad) - fy * fy))));
        int x0 = std::min(dx, prev_dx);
        int x1 = std::max(dx, prev_dx);
        for (int sx = x0; sx <= x1; ++sx) {
            SDL_RenderDrawPoint(r, cx + sx, cy + dy);
            SDL_RenderDrawPoint(r, cx - sx, cy + dy);
            SDL_RenderDrawPoint(r, cx + sx, cy - dy);
            SDL_RenderDrawPoint(r, cx - sx, cy - dy);
        }
        prev_dx = dx;
    }

    // Center dot
    fill_circle(r, cx, cy, 2, theme.accent);

    // Directional arrowheads (highlighted in accent when scrolling in that direction)
    if (allow_vert) {
        // Up triangle
        set_color(r, dir_y < 0 ? theme.accent_hover : theme.text_muted);
        for (int i = 0; i < 4; ++i) {
            SDL_RenderDrawLine(r, cx - i, cy - 11 + i, cx + i, cy - 11 + i);
        }
        // Down triangle
        set_color(r, dir_y > 0 ? theme.accent_hover : theme.text_muted);
        for (int i = 0; i < 4; ++i) {
            SDL_RenderDrawLine(r, cx - i, cy + 11 - i, cx + i, cy + 11 - i);
        }
    }
    if (allow_horiz) {
        // Left triangle
        set_color(r, dir_x < 0 ? theme.accent_hover : theme.text_muted);
        for (int i = 0; i < 4; ++i) {
            SDL_RenderDrawLine(r, cx - 11 + i, cy - i, cx - 11 + i, cy + i);
        }
        // Right triangle
        set_color(r, dir_x > 0 ? theme.accent_hover : theme.text_muted);
        for (int i = 0; i < 4; ++i) {
            SDL_RenderDrawLine(r, cx + 11 - i, cy - i, cx + 11 - i, cy + i);
        }
    }
}

Rect fit_aspect(int src_w, int src_h, const Rect& bounds) noexcept {
    if (src_w <= 0 || src_h <= 0 || bounds.w <= 0 || bounds.h <= 0) {
        return bounds;
    }
    double scale = std::min(static_cast<double>(bounds.w) / static_cast<double>(src_w),
                            static_cast<double>(bounds.h) / static_cast<double>(src_h));
    int w = std::max(1, static_cast<int>(std::lround(src_w * scale)));
    int h = std::max(1, static_cast<int>(std::lround(src_h * scale)));
    int x = bounds.x + (bounds.w - w) / 2;
    int y = bounds.y + (bounds.h - h) / 2;
    return Rect{x, y, w, h};
}

SDL_Rect cover_source_rect(int src_w, int src_h, int dst_w, int dst_h) noexcept {
    if (src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) {
        return SDL_Rect{0, 0, src_w, src_h};
    }
    double src_aspect = static_cast<double>(src_w) / static_cast<double>(src_h);
    double dst_aspect = static_cast<double>(dst_w) / static_cast<double>(dst_h);
    if (src_aspect > dst_aspect) {
        int crop_w = std::max(1, static_cast<int>(std::lround(src_h * dst_aspect)));
        return SDL_Rect{(src_w - crop_w) / 2, 0, crop_w, src_h};
    } else {
        int crop_h = std::max(1, static_cast<int>(std::lround(src_w / dst_aspect)));
        return SDL_Rect{0, (src_h - crop_h) / 2, src_w, crop_h};
    }
}

} // namespace ui_draw

} // namespace kujira
