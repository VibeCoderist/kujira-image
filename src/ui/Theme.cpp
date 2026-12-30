#include "ui/Theme.hpp"
#include "ui/FontManager.hpp"
#include "ui/VectorIcons.hpp"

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

namespace {

inline uint8_t scale_alpha(uint8_t base_a, float cov) noexcept {
    int a = static_cast<int>(
        std::lround(static_cast<float>(base_a) * std::clamp(cov, 0.0f, 1.0f)));
    return static_cast<uint8_t>(std::clamp(a, 0, 255));
}

struct CornerAA {
    int dx;
    int dy;
    uint8_t alpha;
};

} // namespace

void fill_rounded_rect(SDL_Renderer* r, const Rect& rect, int radius, Color c) {
    if (rect.w <= 0 || rect.h <= 0 || c.a == 0) return;
    int rad = std::clamp(radius, 0, std::min(rect.w, rect.h) / 2);
    if (rad <= 0) {
        fill_rect(r, rect, c);
        return;
    }

    set_color(r, c);

    // Center vertical body (100% inside)
    SDL_Rect mid{rect.x, rect.y + rad, rect.w, rect.h - 2 * rad};
    if (mid.h > 0) SDL_RenderFillRect(r, &mid);

    // Rounded top & bottom bands using exact rounded-box SDF centered on pixel centers
    // (px + 0.5, py + 0.5). Outer boundary sits at sd = 0.0 (cov = 0 for sd >= +0.5),
    // matching draw_rounded_rect pixel-for-pixel so fill never spills past the border.
    const float rf = static_cast<float>(rad);
    CornerAA aa_buf[128];
    int aa_count = 0;

    auto flush_aa = [&]() {
        if (aa_count == 0) return;
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        uint8_t last_a = 0;
        for (int i = 0; i < aa_count; ++i) {
            const CornerAA& p = aa_buf[i];
            if (p.alpha != last_a) {
                SDL_SetRenderDrawColor(r, c.r, c.g, c.b, p.alpha);
                last_a = p.alpha;
            }
            const int lx = rect.x + p.dx;
            const int rx = rect.x + rect.w - 1 - p.dx;
            const int ty = rect.y + p.dy;
            const int by = rect.y + rect.h - 1 - p.dy;
            const SDL_Point pts[4] = {{lx, ty}, {rx, ty}, {lx, by}, {rx, by}};
            SDL_RenderDrawPoints(r, pts, 4);
        }
        aa_count = 0;
    };

    for (int dy = 0; dy < rad; ++dy) {
        const float oy = rf - (static_cast<float>(dy) + 0.5f);
        int dx_inner = rad;
        for (int dx = 0; dx < rad; ++dx) {
            const float ox = rf - (static_cast<float>(dx) + 0.5f);
            const float sd = std::hypot(ox, oy) - rf;
            if (sd >= 0.5f) continue;
            if (sd <= -0.5f) {
                dx_inner = dx;
                break;
            }
            const uint8_t a = scale_alpha(c.a, 0.5f - sd);
            if (a > 0) {
                if (aa_count == 128) {
                    flush_aa();
                    set_color(r, c);
                }
                aa_buf[aa_count++] = CornerAA{dx, dy, a};
            }
        }

        const int span = rect.w - 2 * dx_inner;
        if (span > 0) {
            SDL_Rect top{rect.x + dx_inner, rect.y + dy, span, 1};
            SDL_Rect bot{rect.x + dx_inner, rect.y + rect.h - 1 - dy, span, 1};
            SDL_RenderFillRect(r, &top);
            SDL_RenderFillRect(r, &bot);
        }
    }

    flush_aa();
}

void draw_rounded_rect(SDL_Renderer* r, const Rect& rect, int radius, Color c) {
    if (rect.w <= 0 || rect.h <= 0 || c.a == 0) return;
    int rad = std::clamp(radius, 0, std::min(rect.w, rect.h) / 2);
    if (rad <= 0) {
        draw_rect(r, rect, c);
        return;
    }

    set_color(r, c);

    // Straight edges (exact 1px solid spans, disjoint from the 4 rad x rad corner quadrants)
    const int horiz_w = rect.w - 2 * rad;
    if (horiz_w > 0) {
        SDL_Rect top{rect.x + rad, rect.y, horiz_w, 1};
        SDL_RenderFillRect(r, &top);
        if (rect.h > 1) {
            SDL_Rect bot{rect.x + rad, rect.y + rect.h - 1, horiz_w, 1};
            SDL_RenderFillRect(r, &bot);
        }
    }
    const int vert_h = rect.h - 2 * rad;
    if (vert_h > 0) {
        SDL_Rect left{rect.x, rect.y + rad, 1, vert_h};
        SDL_RenderFillRect(r, &left);
        if (rect.w > 1) {
            SDL_Rect right{rect.x + rect.w - 1, rect.y + rad, 1, vert_h};
            SDL_RenderFillRect(r, &right);
        }
    }

    // Corner arcs using the identical SDF as fill_rounded_rect, with a 1px stroke
    // centered at sd = -0.5 (cov = clamp(1 - |sd + 0.5|, 0, 1)) so straight edges and
    // fill_rounded_rect outer edges meet seamlessly with zero corner spill.
    const float rf = static_cast<float>(rad);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    uint8_t last_a = 0;
    for (int dy = 0; dy < rad; ++dy) {
        const float oy = rf - (static_cast<float>(dy) + 0.5f);
        for (int dx = 0; dx < rad; ++dx) {
            const float ox = rf - (static_cast<float>(dx) + 0.5f);
            const float sd = std::hypot(ox, oy) - rf;
            if (sd >= 0.5f) continue;
            if (sd <= -1.5f) break;
            const uint8_t a = scale_alpha(c.a, 1.0f - std::abs(sd + 0.5f));
            if (a == 0) continue;
            if (a != last_a) {
                SDL_SetRenderDrawColor(r, c.r, c.g, c.b, a);
                last_a = a;
            }
            const int lx = rect.x + dx;
            const int rx = rect.x + rect.w - 1 - dx;
            const int ty = rect.y + dy;
            const int by = rect.y + rect.h - 1 - dy;
            const SDL_Point pts[4] = {{lx, ty}, {rx, ty}, {lx, by}, {rx, by}};
            SDL_RenderDrawPoints(r, pts, 4);
        }
    }
}

void fill_rounded_rect_f(SDL_Renderer* r, float x, float y, float w, float h, int radius, Color c) {
    if (w <= 0.0f || h <= 0.0f || c.a == 0) return;
    int rad = std::clamp(radius, 0, static_cast<int>(std::min(w, h) * 0.5f));
    if (rad <= 0) {
        set_color(r, c);
        SDL_FRect sr{x, y, w, h};
        SDL_RenderFillRectF(r, &sr);
        return;
    }

    set_color(r, c);
    const float rf = static_cast<float>(rad);
    SDL_FRect mid{x, y + rf, w, h - 2.0f * rf};
    if (mid.h > 0.0f) SDL_RenderFillRectF(r, &mid);

    CornerAA aa_buf[128];
    int aa_count = 0;
    auto flush_aa = [&]() {
        if (aa_count == 0) return;
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        uint8_t last_a = 0;
        for (int i = 0; i < aa_count; ++i) {
            const CornerAA& p = aa_buf[i];
            if (p.alpha != last_a) {
                SDL_SetRenderDrawColor(r, c.r, c.g, c.b, p.alpha);
                last_a = p.alpha;
            }
            const float lx = x + static_cast<float>(p.dx);
            const float rx = x + w - 1.0f - static_cast<float>(p.dx);
            const float ty = y + static_cast<float>(p.dy);
            const float by = y + h - 1.0f - static_cast<float>(p.dy);
            const SDL_FRect q[4] = {
                {lx, ty, 1.0f, 1.0f},
                {rx, ty, 1.0f, 1.0f},
                {lx, by, 1.0f, 1.0f},
                {rx, by, 1.0f, 1.0f},
            };
            SDL_RenderFillRectsF(r, q, 4);
        }
        aa_count = 0;
    };

    for (int dy = 0; dy < rad; ++dy) {
        const float oy = rf - (static_cast<float>(dy) + 0.5f);
        int dx_inner = rad;
        for (int dx = 0; dx < rad; ++dx) {
            const float ox = rf - (static_cast<float>(dx) + 0.5f);
            const float sd = std::hypot(ox, oy) - rf;
            if (sd >= 0.5f) continue;
            if (sd <= -0.5f) {
                dx_inner = dx;
                break;
            }
            const uint8_t a = scale_alpha(c.a, 0.5f - sd);
            if (a > 0) {
                if (aa_count == 128) {
                    flush_aa();
                    set_color(r, c);
                }
                aa_buf[aa_count++] = CornerAA{dx, dy, a};
            }
        }

        const float span = w - 2.0f * static_cast<float>(dx_inner);
        if (span > 0.0f) {
            const float x0 = x + static_cast<float>(dx_inner);
            SDL_FRect top{x0, y + static_cast<float>(dy), span, 1.0f};
            SDL_FRect bot{x0, y + h - 1.0f - static_cast<float>(dy), span, 1.0f};
            SDL_RenderFillRectF(r, &top);
            SDL_RenderFillRectF(r, &bot);
        }
    }

    flush_aa();
}

void draw_rounded_rect_f(SDL_Renderer* r, float x, float y, float w, float h, int radius, Color c) {
    if (w <= 0.0f || h <= 0.0f || c.a == 0) return;
    int rad = std::clamp(radius, 0, static_cast<int>(std::min(w, h) * 0.5f));
    if (rad <= 0) {
        set_color(r, c);
        SDL_FRect sr{x, y, w, h};
        SDL_RenderDrawRectF(r, &sr);
        return;
    }

    set_color(r, c);
    const float rf = static_cast<float>(rad);
    const float horiz_w = w - 2.0f * rf;
    if (horiz_w > 0.0f) {
        SDL_FRect top{x + rf, y, horiz_w, 1.0f};
        SDL_RenderFillRectF(r, &top);
        if (h > 1.0f) {
            SDL_FRect bot{x + rf, y + h - 1.0f, horiz_w, 1.0f};
            SDL_RenderFillRectF(r, &bot);
        }
    }
    const float vert_h = h - 2.0f * rf;
    if (vert_h > 0.0f) {
        SDL_FRect left{x, y + rf, 1.0f, vert_h};
        SDL_RenderFillRectF(r, &left);
        if (w > 1.0f) {
            SDL_FRect right{x + w - 1.0f, y + rf, 1.0f, vert_h};
            SDL_RenderFillRectF(r, &right);
        }
    }

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    uint8_t last_a = 0;
    for (int dy = 0; dy < rad; ++dy) {
        const float oy = rf - (static_cast<float>(dy) + 0.5f);
        for (int dx = 0; dx < rad; ++dx) {
            const float ox = rf - (static_cast<float>(dx) + 0.5f);
            const float sd = std::hypot(ox, oy) - rf;
            if (sd >= 0.5f) continue;
            if (sd <= -1.5f) break;
            const uint8_t a = scale_alpha(c.a, 1.0f - std::abs(sd + 0.5f));
            if (a == 0) continue;
            if (a != last_a) {
                SDL_SetRenderDrawColor(r, c.r, c.g, c.b, a);
                last_a = a;
            }
            const float lx = x + static_cast<float>(dx);
            const float rx = x + w - 1.0f - static_cast<float>(dx);
            const float ty = y + static_cast<float>(dy);
            const float by = y + h - 1.0f - static_cast<float>(dy);
            const SDL_FRect q[4] = {
                {lx, ty, 1.0f, 1.0f},
                {rx, ty, 1.0f, 1.0f},
                {lx, by, 1.0f, 1.0f},
                {rx, by, 1.0f, 1.0f},
            };
            SDL_RenderFillRectsF(r, q, 4);
        }
    }
}

void fill_circle_f(SDL_Renderer* r, float cx, float cy, float radius, Color c) {
    if (radius <= 0.0f || c.a == 0) return;

    const float r_out = radius + 0.5f;
    const float r_in = radius - 0.5f;
    const int y0 = static_cast<int>(std::floor(cy - r_out));
    const int y1 = static_cast<int>(std::floor(cy + r_out));

    // Pass 1: solid interior horizontal spans
    if (r_in > 0.0f) {
        set_color(r, c);
        for (int py = y0; py <= y1; ++py) {
            const float dy = (static_cast<float>(py) + 0.5f) - cy;
            const float ady = std::abs(dy);
            if (ady >= r_in) continue;
            const float half_in = std::sqrt(r_in * r_in - ady * ady);
            const int sx0 = static_cast<int>(std::ceil(cx - half_in - 0.5f));
            const int sx1 = static_cast<int>(std::floor(cx + half_in - 0.5f));
            if (sx1 >= sx0) {
                SDL_Rect span{sx0, py, sx1 - sx0 + 1, 1};
                SDL_RenderFillRect(r, &span);
            }
        }
    }

    // Pass 2: smooth sub-pixel anti-aliased 1px rim
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    uint8_t last_a = 0;
    auto plot_aa = [&](int px, int py, float dy) {
        const float dx = (static_cast<float>(px) + 0.5f) - cx;
        const float sd = std::hypot(dx, dy) - radius;
        if (sd >= 0.5f || sd <= -0.5f) return;
        const uint8_t a = scale_alpha(c.a, 0.5f - sd);
        if (a == 0) return;
        if (a != last_a) {
            SDL_SetRenderDrawColor(r, c.r, c.g, c.b, a);
            last_a = a;
        }
        SDL_RenderDrawPoint(r, px, py);
    };

    for (int py = y0; py <= y1; ++py) {
        const float dy = (static_cast<float>(py) + 0.5f) - cy;
        const float ady = std::abs(dy);
        if (ady >= r_out) continue;
        const float half_out = std::sqrt(r_out * r_out - ady * ady);
        const int x_left = static_cast<int>(std::floor(cx - half_out - 0.5f));
        const int x_right = static_cast<int>(std::floor(cx + half_out + 0.5f));

        if (r_in > 0.0f && ady < r_in) {
            const float half_in = std::sqrt(r_in * r_in - ady * ady);
            const int sx0 = static_cast<int>(std::ceil(cx - half_in - 0.5f));
            const int sx1 = static_cast<int>(std::floor(cx + half_in - 0.5f));
            if (sx1 >= sx0) {
                for (int px = x_left; px < sx0; ++px) plot_aa(px, py, dy);
                for (int px = sx1 + 1; px <= x_right; ++px) plot_aa(px, py, dy);
                continue;
            }
        }
        for (int px = x_left; px <= x_right; ++px) plot_aa(px, py, dy);
    }
}

void draw_circle_f(SDL_Renderer* r, float cx, float cy, float radius, Color c) {
    if (radius <= 0.0f || c.a == 0) return;

    const float r_out = radius + 0.5f;
    const float r_hole = std::max(0.0f, radius - 1.5f);
    const int y0 = static_cast<int>(std::floor(cy - r_out));
    const int y1 = static_cast<int>(std::floor(cy + r_out));

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    uint8_t last_a = 0;
    auto plot_ring = [&](int px, int py, float dy) {
        const float dx = (static_cast<float>(px) + 0.5f) - cx;
        const float sd = std::hypot(dx, dy) - radius;
        if (sd >= 0.5f || sd <= -1.5f) return;
        const uint8_t a = scale_alpha(c.a, 1.0f - std::abs(sd + 0.5f));
        if (a == 0) return;
        if (a != last_a) {
            SDL_SetRenderDrawColor(r, c.r, c.g, c.b, a);
            last_a = a;
        }
        SDL_RenderDrawPoint(r, px, py);
    };

    for (int py = y0; py <= y1; ++py) {
        const float dy = (static_cast<float>(py) + 0.5f) - cy;
        const float ady = std::abs(dy);
        if (ady >= r_out) continue;
        const float half_out = std::sqrt(r_out * r_out - ady * ady);
        const int x_left = static_cast<int>(std::floor(cx - half_out - 0.5f));
        const int x_right = static_cast<int>(std::floor(cx + half_out + 0.5f));

        if (r_hole > 0.0f && ady < r_hole) {
            const float half_hole = std::sqrt(r_hole * r_hole - ady * ady);
            const int hx0 = static_cast<int>(std::ceil(cx - half_hole - 0.5f));
            const int hx1 = static_cast<int>(std::floor(cx + half_hole - 0.5f));
            if (hx1 >= hx0) {
                for (int px = x_left; px < hx0; ++px) plot_ring(px, py, dy);
                for (int px = hx1 + 1; px <= x_right; ++px) plot_ring(px, py, dy);
                continue;
            }
        }
        for (int px = x_left; px <= x_right; ++px) plot_ring(px, py, dy);
    }
}

void fill_circle(SDL_Renderer* r, int cx, int cy, int radius, Color c) {
    if (radius <= 0) return;
    fill_circle_f(r, static_cast<float>(cx) + 0.5f, static_cast<float>(cy) + 0.5f,
                  static_cast<float>(radius), c);
}

void draw_autoscroll_indicator(SDL_Renderer* r,
                               int cx,
                               int cy,
                               bool allow_horiz,
                               bool allow_vert,
                               int dir_x,
                               int dir_y,
                               const ThemePalette& theme) {
    constexpr float kRad = 16.0f;
    const float cxf = static_cast<float>(cx) + 0.5f;
    const float cyf = static_cast<float>(cy) + 0.5f;
    // Soft drop shadow + translucent disc
    fill_circle_f(r, cxf + 1.0f, cyf + 2.0f, kRad + 1.0f, Color{0, 0, 0, 95});
    fill_circle_f(r, cxf, cyf, kRad, theme.topbar_bg.with_alpha(232));

    // Crisp anti-aliased outer ring matching the disc boundary pixel-for-pixel
    draw_circle_f(r, cxf, cyf, kRad,
                  (dir_x != 0 || dir_y != 0) ? theme.accent : theme.card_border);

    // Center dot
    fill_circle_f(r, cxf, cyf, 2.2f, theme.accent);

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

void draw_panel(SDL_Renderer* r,
                const Rect& rect,
                int radius,
                Color bg,
                Color border,
                uint8_t shadow_alpha,
                int shadow_dx,
                int shadow_dy) {
    if (shadow_alpha > 0) {
        fill_rounded_rect(r,
                          Rect{rect.x + shadow_dx, rect.y + shadow_dy, rect.w, rect.h},
                          radius,
                          Color{0, 0, 0, shadow_alpha});
    }
    fill_rounded_rect(r, rect, radius, bg);
    draw_rounded_rect(r, rect, radius, border);
}

void draw_toggle_switch(SDL_Renderer* r,
                        const Rect& pill,
                        bool checked,
                        const ThemePalette& theme) {
    fill_rounded_rect(r, pill, pill.h / 2, checked ? theme.accent : theme.slider_track);
    const float half_h = static_cast<float>(pill.h) * 0.5f;
    const float kx = checked ? (static_cast<float>(pill.x + pill.w) - half_h)
                             : (static_cast<float>(pill.x) + half_h);
    const float ky = static_cast<float>(pill.y) + half_h;
    fill_circle_f(r, kx, ky, 6.25f, Color{248, 252, 255, 255});
}

void draw_checkbox(SDL_Renderer* r,
                   const Rect& rect,
                   int radius,
                   bool checked,
                   Color unchecked_bg,
                   Color unchecked_border,
                   const ThemePalette& theme,
                   bool fill_unchecked) {
    if (checked) {
        fill_rounded_rect(r, rect, radius, theme.accent);
        const int inset = std::max(2, rect.w / 5);
        vector_icons::draw(r, IconKind::Save,
                           Rect{rect.x + inset, rect.y + inset,
                                std::max(1, rect.w - inset * 2), std::max(1, rect.h - inset * 2)},
                           theme.text_on_accent);
    } else {
        if (fill_unchecked) {
            fill_rounded_rect(r, rect, radius, unchecked_bg);
        }
        draw_rounded_rect(r, rect, radius, unchecked_border);
    }
}

void draw_chevron(SDL_Renderer* r,
                  int cx,
                  int cy,
                  ChevronDir dir,
                  int half_w,
                  int half_h,
                  Color c) {
    set_color(r, c);
    switch (dir) {
    case ChevronDir::Right:
        SDL_RenderDrawLine(r, cx - half_w, cy - half_h, cx + half_w, cy);
        SDL_RenderDrawLine(r, cx + half_w, cy, cx - half_w, cy + half_h);
        SDL_RenderDrawLine(r, cx - half_w + 1, cy - half_h, cx + half_w + 1, cy);
        SDL_RenderDrawLine(r, cx + half_w + 1, cy, cx - half_w + 1, cy + half_h);
        break;
    case ChevronDir::Left:
        SDL_RenderDrawLine(r, cx + half_w, cy - half_h, cx - half_w, cy);
        SDL_RenderDrawLine(r, cx - half_w, cy, cx + half_w, cy + half_h);
        SDL_RenderDrawLine(r, cx + half_w - 1, cy - half_h, cx - half_w - 1, cy);
        SDL_RenderDrawLine(r, cx - half_w - 1, cy, cx + half_w - 1, cy + half_h);
        break;
    case ChevronDir::Down:
        SDL_RenderDrawLine(r, cx - half_w, cy - half_h, cx, cy + half_h);
        SDL_RenderDrawLine(r, cx, cy + half_h, cx + half_w, cy - half_h);
        SDL_RenderDrawLine(r, cx - half_w, cy - half_h + 1, cx, cy + half_h + 1);
        SDL_RenderDrawLine(r, cx, cy + half_h + 1, cx + half_w, cy - half_h + 1);
        break;
    case ChevronDir::Up:
        SDL_RenderDrawLine(r, cx - half_w, cy + half_h, cx, cy - half_h);
        SDL_RenderDrawLine(r, cx, cy - half_h, cx + half_w, cy + half_h);
        SDL_RenderDrawLine(r, cx - half_w, cy + half_h - 1, cx, cy - half_h - 1);
        SDL_RenderDrawLine(r, cx, cy - half_h - 1, cx + half_w, cy + half_h - 1);
        break;
    }
}

void draw_text_centered(SDL_Renderer* r,
                        FontManager& fonts,
                        const std::string& text,
                        const Rect& bounds,
                        int font_size,
                        Color c,
                        int y_offset) {
    int tw = 0, th = 0;
    fonts.measure(text, font_size, tw, th);
    fonts.draw_text(r, text,
                    bounds.x + (bounds.w - tw) / 2,
                    bounds.y + (bounds.h - th) / 2 + y_offset,
                    font_size, c);
}

} // namespace ui_draw

} // namespace kujira
