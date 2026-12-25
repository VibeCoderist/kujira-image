#include "ui/VectorIcons.hpp"
#include "ui/Theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

namespace kujira::vector_icons {

namespace {

void thick_line(SDL_Renderer* r, int x0, int y0, int x1, int y1) {
    SDL_RenderDrawLine(r, x0, y0, x1, y1);
    SDL_RenderDrawLine(r, x0 + 1, y0, x1 + 1, y1);
    SDL_RenderDrawLine(r, x0, y0 + 1, x1, y1 + 1);
}

// Signed-distance evaluation for a sleek geometric whale fluke rising above a gentle ripple.
// Coordinates (nx, ny) in [-1, 1] x [-1, 1], +y downward.
float whale_fluke_coverage(float nx, float ny) noexcept {
    // Symmetric around x = 0
    float ax = std::abs(nx);

    // Stem rising from water line (y = 0.50) up to tail notch (y = -0.02)
    float stem_half_w = 0.14f + 0.10f * std::clamp((ny - 0.0f) / 0.52f, 0.0f, 1.0f);
    bool in_stem = (ny >= -0.06f && ny <= 0.44f && ax <= stem_half_w);

    // Left & right swept fluke blades arching gracefully outward & upward
    // Top edge curve: dips at notch (0, -0.05), rises to (-0.65, -0.52), tips at (0.86, -0.34)
    // Bottom edge curve: from (0.12, 0.16) curving up to tip (0.86, -0.34)
    bool in_blade = false;
    if (ax >= 0.04f && ax <= 0.88f) {
        float t = (ax - 0.04f) / 0.84f; // 0..1 from notch to tip
        float y_top = -0.04f - 0.58f * std::sin(t * 2.55f) * (1.0f - 0.25f * t);
        float y_bot = 0.18f - 0.54f * std::pow(t, 1.35f);
        if (t > 0.78f) {
            // Taper gracefully to a pointed fluke tip
            float tip_t = (t - 0.78f) / 0.22f;
            float mid = 0.5f * (y_top + y_bot);
            y_top = y_top * (1.0f - tip_t) + mid * tip_t;
            y_bot = y_bot * (1.0f - tip_t) + mid * tip_t;
        }
        if (ny >= y_top && ny <= y_bot) {
            in_blade = true;
        }
    }

    // Subtle calm water wave beneath the fluke
    float wave_y = 0.62f + 0.045f * std::cos(nx * 5.2f);
    bool in_wave = (ax <= 0.76f && std::abs(ny - wave_y) <= 0.055f);

    return (in_stem || in_blade || in_wave) ? 1.0f : 0.0f;
}

void draw_whale_fluke(SDL_Renderer* r, const Rect& box, Color color) {
    const int s = std::min(box.w, box.h);
    const int ox = box.x + (box.w - s) / 2;
    const int oy = box.y + (box.h - s) / 2;
    if (s <= 4) return;

    // Supersampled coverage is cached per size (fluke_coverage_mask below);
    // this loop only scales it by the requested tint.
    const std::vector<float>& cov_mask = fluke_coverage_mask(s);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    for (int py = 0; py < s; ++py) {
        const float* row = cov_mask.data() + static_cast<size_t>(py) * static_cast<size_t>(s);
        for (int px = 0; px < s; ++px) {
            const float cov = row[px];
            if (cov > 0.01f) {
                uint8_t a = static_cast<uint8_t>(std::clamp(cov * color.a, 0.0f, 255.0f));
                SDL_SetRenderDrawColor(r, color.r, color.g, color.b, a);
                SDL_RenderDrawPoint(r, ox + px, oy + py);
            }
        }
    }
}

} // namespace

// Supersampled fluke coverage (0..1 per pixel), cached per canvas size.
// Coverage is color-independent, so one mask serves every tint; float values
// keep the draw loop bit-identical to the original inline rasterization.
const std::vector<float>& fluke_coverage_mask(int size) {
    static std::map<int, std::vector<float>> kMasks;
    auto it = kMasks.find(size);
    if (it != kMasks.end()) return it->second;

    std::vector<float> mask(static_cast<size_t>(size) * static_cast<size_t>(size), 0.0f);
    for (int py = 0; py < size; ++py) {
        for (int px = 0; px < size; ++px) {
            float cov = 0.0f;
            for (int sy = 0; sy < 2; ++sy) {
                for (int sx = 0; sx < 2; ++sx) {
                    float nx = ((px + (sx + 0.5f) * 0.5f) / static_cast<float>(size)) * 2.0f - 1.0f;
                    float ny = ((py + (sy + 0.5f) * 0.5f) / static_cast<float>(size)) * 2.0f - 1.0f;
                    cov += whale_fluke_coverage(nx, ny);
                }
            }
            mask[static_cast<size_t>(py) * static_cast<size_t>(size) + px] = cov * 0.25f;
        }
    }
    return kMasks.emplace(size, std::move(mask)).first->second;
}

void draw(SDL_Renderer* r, IconKind kind, const Rect& box, Color color) {
    if (!r || kind == IconKind::None) return;

    const int cx = box.x + box.w / 2;
    const int cy = box.y + box.h / 2;
    const int rad = std::max(4, std::min(box.w, box.h) / 2 - 2);

    ui_draw::set_color(r, color);

    switch (kind) {
        case IconKind::WhaleFluke:
            draw_whale_fluke(r, box, color);
            break;

        case IconKind::Back: {
            thick_line(r, cx + rad / 2, cy - rad / 2 - 1, cx - rad / 2, cy);
            thick_line(r, cx - rad / 2, cy, cx + rad / 2, cy + rad / 2 + 1);
            break;
        }

        case IconKind::Sun: {
            ui_draw::fill_circle(r, cx, cy, std::max(3, rad / 2 - 1), color);
            ui_draw::set_color(r, color);
            for (int i = 0; i < 8; ++i) {
                double ang = i * 3.14159265 / 4.0;
                int x0 = cx + static_cast<int>(std::lround(std::cos(ang) * (rad * 0.68)));
                int y0 = cy + static_cast<int>(std::lround(std::sin(ang) * (rad * 0.68)));
                int x1 = cx + static_cast<int>(std::lround(std::cos(ang) * rad));
                int y1 = cy + static_cast<int>(std::lround(std::sin(ang) * rad));
                SDL_RenderDrawLine(r, x0, y0, x1, y1);
            }
            break;
        }

        case IconKind::Moon: {
            // Crescent moon drawn via pixel test inside bounding box
            const float rf = static_cast<float>(rad);
            SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(r, color.r, color.g, color.b, color.a);
            for (int dy = -rad; dy <= rad; ++dy) {
                for (int dx = -rad; dx <= rad; ++dx) {
                    float d1 = std::hypot(static_cast<float>(dx), static_cast<float>(dy));
                    float d2 = std::hypot(static_cast<float>(dx) - rf * 0.42f,
                                          static_cast<float>(dy) + rf * 0.18f);
                    if (d1 <= rf && d2 >= rf * 0.78f) {
                        SDL_RenderDrawPoint(r, cx + dx, cy + dy);
                    }
                }
            }
            break;
        }

        case IconKind::Plus: {
            thick_line(r, cx - rad + 1, cy, cx + rad - 1, cy);
            thick_line(r, cx, cy - rad + 1, cx, cy + rad - 1);
            break;
        }

        case IconKind::Folder: {
            Rect tab{cx - rad, cy - rad + 1, rad, 3};
            Rect body{cx - rad, cy - rad + 4, rad * 2, rad * 2 - 5};
            ui_draw::fill_rect(r, tab, color);
            ui_draw::draw_rounded_rect(r, body, 2, color);
            break;
        }

        case IconKind::BookCbz: {
            Rect cover{cx - rad + 1, cy - rad, rad * 2 - 2, rad * 2};
            ui_draw::draw_rounded_rect(r, cover, 2, color);
            ui_draw::set_color(r, color);
            SDL_RenderDrawLine(r, cx - rad + 4, cy - rad, cx - rad + 4, cy + rad - 1);
            break;
        }

        case IconKind::Sort: {
            thick_line(r, cx - rad, cy - rad / 2, cx + rad, cy - rad / 2);
            thick_line(r, cx - rad, cy, cx + rad / 3, cy);
            thick_line(r, cx - rad, cy + rad / 2, cx - rad / 4, cy + rad / 2);
            break;
        }

        case IconKind::StripMode: {
            Rect r1{cx - rad + 1, cy - rad, rad * 2 - 2, rad - 1};
            Rect r2{cx - rad + 1, cy + 1, rad * 2 - 2, rad - 1};
            ui_draw::draw_rect(r, r1, color);
            ui_draw::draw_rect(r, r2, color);
            break;
        }

        case IconKind::GridMode: {
            int g = std::max(3, rad - 2);
            ui_draw::draw_rect(r, Rect{cx - g - 1, cy - g - 1, g, g}, color);
            ui_draw::draw_rect(r, Rect{cx + 1, cy - g - 1, g, g}, color);
            ui_draw::draw_rect(r, Rect{cx - g - 1, cy + 1, g, g}, color);
            ui_draw::draw_rect(r, Rect{cx + 1, cy + 1, g, g}, color);
            break;
        }

        case IconKind::CompactGrid: {
            // 3x3 compact icon grid representing 64x64 file-manager / marquee view
            const int cell = std::max(2, (rad * 2 - 4) / 3);
            const int step = cell + 2;
            const int start_x = cx - (step * 3 - 2) / 2;
            const int start_y = cy - (step * 3 - 2) / 2;
            for (int row = 0; row < 3; ++row) {
                for (int col = 0; col < 3; ++col) {
                    ui_draw::fill_rect(r, Rect{start_x + col * step, start_y + row * step, cell, cell},
                                       color);
                }
            }
            break;
        }

        case IconKind::Edit: {
            // Three horizontal slider lines with knobs
            int y1 = cy - rad / 2 - 1;
            int y2 = cy;
            int y3 = cy + rad / 2 + 1;
            SDL_RenderDrawLine(r, cx - rad, y1, cx + rad, y1);
            SDL_RenderDrawLine(r, cx - rad, y2, cx + rad, y2);
            SDL_RenderDrawLine(r, cx - rad, y3, cx + rad, y3);
            ui_draw::fill_circle(r, cx - rad / 3, y1, 2, color);
            ui_draw::fill_circle(r, cx + rad / 3, y2, 2, color);
            ui_draw::fill_circle(r, cx - rad / 5, y3, 2, color);
            break;
        }

        case IconKind::Crop: {
            int o = rad - 2;
            thick_line(r, cx - o, cy - o - 2, cx - o, cy + o);
            thick_line(r, cx - o, cy + o, cx + o + 2, cy + o);
            thick_line(r, cx - o - 2, cy - o, cx + o, cy - o);
            thick_line(r, cx + o, cy - o, cx + o, cy + o + 2);
            break;
        }

        case IconKind::RotateCW:
        case IconKind::RotateCCW: {
            const bool cw = (kind == IconKind::RotateCW);
            for (int deg = 30; deg <= 300; deg += 6) {
                double a = (cw ? deg : (180 - deg)) * 3.14159265 / 180.0;
                int x = cx + static_cast<int>(std::lround(std::cos(a) * (rad - 1)));
                int y = cy + static_cast<int>(std::lround(std::sin(a) * (rad - 1)));
                SDL_RenderDrawPoint(r, x, y);
                SDL_RenderDrawPoint(r, x + 1, y);
            }
            int ax = cw ? (cx + rad / 2) : (cx - rad / 2);
            int ay = cy - rad + 2;
            thick_line(r, ax, ay, ax + (cw ? -4 : 4), ay);
            thick_line(r, ax, ay, ax, ay + 4);
            break;
        }

        case IconKind::FlipH: {
            SDL_RenderDrawLine(r, cx, cy - rad, cx, cy + rad);
            thick_line(r, cx - 2, cy - rad / 2, cx - rad, cy);
            thick_line(r, cx - rad, cy, cx - 2, cy + rad / 2);
            thick_line(r, cx + 2, cy - rad / 2, cx + rad, cy);
            thick_line(r, cx + rad, cy, cx + 2, cy + rad / 2);
            break;
        }

        case IconKind::Save: {
            thick_line(r, cx - rad + 1, cy, cx - 1, cy + rad - 2);
            thick_line(r, cx - 1, cy + rad - 2, cx + rad, cy - rad + 2);
            break;
        }

        case IconKind::Reset: {
            thick_line(r, cx - rad + 2, cy - rad + 2, cx + rad - 2, cy + rad - 2);
            thick_line(r, cx + rad - 2, cy - rad + 2, cx - rad + 2, cy + rad - 2);
            break;
        }

        case IconKind::Fullscreen: {
            int o = rad - 1;
            int k = std::max(3, rad / 2);
            SDL_RenderDrawLine(r, cx - o, cy - o, cx - o + k, cy - o);
            SDL_RenderDrawLine(r, cx - o, cy - o, cx - o, cy - o + k);
            SDL_RenderDrawLine(r, cx + o, cy - o, cx + o - k, cy - o);
            SDL_RenderDrawLine(r, cx + o, cy - o, cx + o, cy - o + k);
            SDL_RenderDrawLine(r, cx - o, cy + o, cx - o + k, cy + o);
            SDL_RenderDrawLine(r, cx - o, cy + o, cx - o, cy + o - k);
            SDL_RenderDrawLine(r, cx + o, cy + o, cx + o - k, cy + o);
            SDL_RenderDrawLine(r, cx + o, cy + o, cx + o, cy + o - k);
            break;
        }

        case IconKind::Settings: {
            // Crisp hamburger menu icon (3 horizontal rounded bars)
            const int bar_w = std::max(10, rad * 2);
            const int x0 = cx - bar_w / 2;
            const int gap_y = std::max(4, rad / 2 + 1);
            ui_draw::fill_rounded_rect(r, Rect{x0, cy - gap_y - 1, bar_w, 2}, 1, color);
            ui_draw::fill_rounded_rect(r, Rect{x0, cy - 1, bar_w, 2}, 1, color);
            ui_draw::fill_rounded_rect(r, Rect{x0, cy + gap_y - 1, bar_w, 2}, 1, color);
            break;
        }

        case IconKind::Camera: {
            int w = rad * 2;
            int h = std::max(8, (rad * 3) / 2);
            Rect body{cx - w / 2, cy - h / 2 + 1, w, h};
            Rect top{cx - w / 4, body.y - 3, w / 2, 3};
            ui_draw::fill_rect(r, top, color);
            ui_draw::draw_rounded_rect(r, body, 3, color);
            ui_draw::fill_circle(r, cx, body.y + body.h / 2, std::max(2, h / 4), color);
            break;
        }

        case IconKind::Heart:
        case IconKind::HeartFilled: {
            const bool filled = (kind == IconKind::HeartFilled);
            const float rf = static_cast<float>(std::max(5, rad));
            SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(r, color.r, color.g, color.b, color.a);
            for (int dy = -rad - 1; dy <= rad + 1; ++dy) {
                for (int dx = -rad - 1; dx <= rad + 1; ++dx) {
                    // Implicit heart curve: (x^2 + y^2 - 1)^3 - x^2 * y^3 <= 0
                    float nx = (static_cast<float>(dx) / rf) * 1.28f;
                    float ny = (-static_cast<float>(dy) / rf) * 1.28f + 0.12f;
                    float a = nx * nx + ny * ny - 1.0f;
                    float f = a * a * a - nx * nx * ny * ny * ny;
                    if (filled ? (f <= 0.0f) : (f <= 0.0f && f >= -0.45f)) {
                        SDL_RenderDrawPoint(r, cx + dx, cy + dy);
                    }
                }
            }
            break;
        }

        case IconKind::Trash: {
            int w = std::max(8, rad * 2 - 4);
            int h = std::max(9, rad * 2 - 2);
            Rect lid{cx - w / 2 - 2, cy - h / 2, w + 4, 2};
            Rect handle{cx - 2, lid.y - 2, 4, 2};
            Rect bin{cx - w / 2, lid.y + 3, w, h - 3};
            ui_draw::fill_rect(r, handle, color);
            ui_draw::fill_rect(r, lid, color);
            ui_draw::draw_rounded_rect(r, bin, 2, color);
            ui_draw::set_color(r, color);
            SDL_RenderDrawLine(r, cx - 2, bin.y + 3, cx - 2, bin.y + bin.h - 3);
            SDL_RenderDrawLine(r, cx + 2, bin.y + 3, cx + 2, bin.y + bin.h - 3);
            break;
        }

        case IconKind::Copy: {
            const int w = std::max(7, rad + 2);
            const int h = std::max(8, rad + 4);
            ui_draw::draw_rect(r, Rect{cx - rad + 1, cy - rad + 1, w, h}, color);
            ui_draw::draw_rect(r, Rect{cx - rad + 5, cy - rad + 4, w, h}, color);
            break;
        }

        case IconKind::Move: {
            int top = cy - rad + 2;
            int bot = cy + rad - 1;
            ui_draw::draw_rect(r, Rect{cx - rad, top + 3, rad * 2 - 2, bot - top - 3}, color);
            ui_draw::set_color(r, color);
            SDL_RenderDrawLine(r, cx - rad, top + 3, cx - rad + 4, top);
            SDL_RenderDrawLine(r, cx - rad + 4, top, cx - 1, top);
            SDL_RenderDrawLine(r, cx - 1, top, cx + 1, top + 3);
            SDL_RenderDrawLine(r, cx - 2, cy + 1, cx + rad, cy + 1);
            SDL_RenderDrawLine(r, cx + rad - 3, cy - 2, cx + rad, cy + 1);
            SDL_RenderDrawLine(r, cx + rad - 3, cy + 4, cx + rad, cy + 1);
            break;
        }

        case IconKind::Info: {
            ui_draw::draw_rounded_rect(r, Rect{cx - rad, cy - rad, rad * 2, rad * 2}, rad, color);
            ui_draw::fill_rect(r, Rect{cx - 1, cy - rad / 2, 2, 2}, color);
            ui_draw::fill_rect(r, Rect{cx - 1, cy - 1, 2, rad / 2 + 2}, color);
            break;
        }

        case IconKind::Play: {
            int h = std::max(8, rad * 2 - 2);
            int x0 = cx - rad / 2;
            for (int dy = -h / 2; dy <= h / 2; ++dy) {
                float frac = 1.0f - std::abs(static_cast<float>(dy)) / static_cast<float>(std::max(1, h / 2));
                int len = std::max(1, static_cast<int>(std::lround(frac * (rad + 2))));
                SDL_RenderDrawLine(r, x0, cy + dy, x0 + len, cy + dy);
            }
            break;
        }

        case IconKind::Sparkles: {
            // 4-point star sparkle for Auto-Enhance
            thick_line(r, cx, cy - rad, cx, cy + rad);
            thick_line(r, cx - rad, cy, cx + rad, cy);
            SDL_RenderDrawLine(r, cx - rad / 2, cy - rad / 2, cx + rad / 2, cy + rad / 2);
            SDL_RenderDrawLine(r, cx + rad / 2, cy - rad / 2, cx - rad / 2, cy + rad / 2);
            break;
        }

        case IconKind::WinMinimize: {
            const int w = std::max(10, rad * 2 - 2);
            ui_draw::fill_rect(r, Rect{cx - w / 2, cy + 2, w, 2}, color);
            break;
        }

        case IconKind::WinMaximize: {
            const int sz = std::max(10, rad * 2 - 2);
            Rect sq{cx - sz / 2, cy - sz / 2, sz, sz};
            ui_draw::draw_rounded_rect(r, sq, 2, color);
            ui_draw::fill_rect(r, Rect{sq.x + 1, sq.y + 1, sq.w - 2, 2}, color);
            break;
        }

        case IconKind::WinRestore: {
            const int sz = std::max(8, rad * 2 - 5);
            // Back window outline peeking top-right
            Rect back{cx - sz / 2 + 2, cy - sz / 2 - 2, sz, sz};
            ui_draw::set_color(r, color);
            SDL_RenderDrawLine(r, back.x, back.y, back.x + back.w - 1, back.y);
            SDL_RenderDrawLine(r, back.x + back.w - 1, back.y, back.x + back.w - 1, back.y + back.h - 1);
            SDL_RenderDrawLine(r, back.x, back.y, back.x, back.y + 2);
            SDL_RenderDrawLine(r, back.x + back.w - 3, back.y + back.h - 1, back.x + back.w - 1, back.y + back.h - 1);
            // Front window square
            Rect front{cx - sz / 2 - 2, cy - sz / 2 + 2, sz, sz};
            ui_draw::draw_rounded_rect(r, front, 1, color);
            ui_draw::fill_rect(r, Rect{front.x + 1, front.y + 1, front.w - 2, 2}, color);
            break;
        }

        case IconKind::WinClose: {
            const int o = std::max(4, rad - 2);
            thick_line(r, cx - o, cy - o, cx + o, cy + o);
            thick_line(r, cx + o, cy - o, cx - o, cy + o);
            break;
        }

        case IconKind::None:
            break;
    }
}

SurfacePtr create_whale_window_icon(int size) {
    if (size < 16) size = 64;
    SurfacePtr surf(SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, SDL_PIXELFORMAT_RGBA32));
    if (!surf) return nullptr;

    auto* px = static_cast<uint8_t*>(surf->pixels);
    const float rad = size * 0.48f;
    const float half = size * 0.5f;

    for (int y = 0; y < size; ++y) {
        uint8_t* row = px + y * surf->pitch;
        for (int x = 0; x < size; ++x) {
            float dx = (x + 0.5f) - half;
            float dy = (y + 0.5f) - half;
            // Rounded square badge background
            float corner = size * 0.22f;
            float qx = std::abs(dx) - (rad - corner);
            float qy = std::abs(dy) - (rad - corner);
            float dist = std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) - corner;

            uint8_t* out = row + x * 4;
            if (dist > 1.0f) {
                out[0] = out[1] = out[2] = out[3] = 0;
                continue;
            }
            float bg_alpha = std::clamp(1.0f - dist, 0.0f, 1.0f);

            // Subtle deep ocean vertical gradient (#13273D -> #0D1928)
            float gy = static_cast<float>(y) / static_cast<float>(size);
            float r = 20.0f * (1.0f - gy) + 12.0f * gy;
            float g = 46.0f * (1.0f - gy) + 25.0f * gy;
            float b = 72.0f * (1.0f - gy) + 42.0f * gy;

            // Fluke silhouette in cerulean-seafoam (#68C2E8)
            float cov = 0.0f;
            for (int sy = 0; sy < 2; ++sy) {
                for (int sx = 0; sx < 2; ++sx) {
                    float nx = ((x + (sx + 0.5f) * 0.5f) / static_cast<float>(size) - 0.5f) * 2.55f;
                    float ny = ((y + (sy + 0.5f) * 0.5f) / static_cast<float>(size) - 0.5f) * 2.55f;
                    cov += whale_fluke_coverage(nx, ny);
                }
            }
            cov *= 0.25f;

            r = r * (1.0f - cov) + 114.0f * cov;
            g = g * (1.0f - cov) + 206.0f * cov;
            b = b * (1.0f - cov) + 240.0f * cov;

            out[0] = static_cast<uint8_t>(std::clamp(r, 0.0f, 255.0f));
            out[1] = static_cast<uint8_t>(std::clamp(g, 0.0f, 255.0f));
            out[2] = static_cast<uint8_t>(std::clamp(b, 0.0f, 255.0f));
            out[3] = static_cast<uint8_t>(std::clamp(bg_alpha * 255.0f, 0.0f, 255.0f));
        }
    }
    return surf;
}

void draw_swimming_whale(SDL_Renderer* r,
                         int cx,
                         int cy,
                         double time_sec,
                         Color whale_color,
                         Color wave_color) {
    if (!r) return;

    // Gentle vertical glide & subtle pitch bob
    const float phase = static_cast<float>(time_sec * 2.6);
    const float bob_y = std::sin(phase) * 7.0f;
    const float tail_wave = std::sin(phase * 1.45f) * 0.22f;

    // Bounding canvas for the swimming whale (~180 x 84 logical px)
    const int half_w = 88;
    const int half_h = 44;
    const int oy = cy + static_cast<int>(std::lround(bob_y)) - 8;

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    // Analytic sleek whale silhouette facing right: nx in [-1, 1] (tail at -0.92, head at +0.78)
    for (int px = -half_w; px <= half_w; ++px) {
        const float nx = static_cast<float>(px) / static_cast<float>(half_w);

        // Smooth swimming undulation strongest near the tail
        const float flex = std::max(0.0f, (0.25f - nx) / 1.25f);
        const float spine_y = tail_wave * flex * flex;

        float y_top = 1.0f;
        float y_bot = -1.0f;
        bool has_body = false;

        if (nx >= -0.72f && nx <= 0.76f) {
            // Normalized position along body from tailstock (-0.72) to snout (+0.76)
            float u = (nx + 0.72f) / 1.48f; // 0 = tailstock, 1 = snout
            // Graceful humpback/blue whale profile: slender tail tapering smoothly to rounded head
            float arch = std::sin(std::pow(u, 0.72f) * 3.14159265f);
            float belly = std::sin(std::pow(u, 0.88f) * 3.14159265f);
            y_top = spine_y - 0.34f * arch - 0.04f;
            y_bot = spine_y + 0.25f * belly + 0.03f;

            // Gentle dorsal ridge bump around u ~ 0.34
            float dorsal = std::exp(-((u - 0.34f) * (u - 0.34f)) / 0.0045f);
            y_top -= 0.09f * dorsal;

            // Pectoral fin sweeping smoothly below belly around u ~ 0.56..0.68
            if (u >= 0.48f && u <= 0.68f) {
                float fu = (u - 0.48f) / 0.20f;
                float fin = std::sin(fu * 3.14159265f);
                y_bot += 0.22f * fin * (1.0f - 0.35f * fu);
            }
            has_body = (y_bot > y_top);
        } else if (nx >= -0.98f && nx < -0.72f) {
            // Swept tail fluke oscillating gracefully up & down
            float t = (-0.72f - nx) / 0.26f; // 0 at peduncle -> 1 at fluke tips
            float spread = 0.07f + 0.36f * std::pow(t, 0.75f);
            float tip_pinch = (t > 0.78f) ? (1.0f - (t - 0.78f) / 0.22f) : 1.0f;
            float fluke_center = spine_y + tail_wave * 0.28f;
            y_top = fluke_center - spread * (0.4f + 0.6f * tip_pinch);
            y_bot = fluke_center + spread * (0.4f + 0.6f * tip_pinch);
            // Subtle trailing notch at the far back of the fluke
            has_body = (y_bot > y_top);
        }

        if (has_body) {
            int iy0 = oy + static_cast<int>(std::lround(y_top * half_h));
            int iy1 = oy + static_cast<int>(std::lround(y_bot * half_h));
            if (iy1 >= iy0) {
                SDL_SetRenderDrawColor(r, whale_color.r, whale_color.g, whale_color.b, whale_color.a);
                SDL_RenderDrawLine(r, cx + px, iy0, cx + px, iy1);
            }
        }
    }

    // Subtle soft eye dot near the head
    int eye_x = cx + static_cast<int>(0.54f * half_w);
    int eye_y = oy + static_cast<int>((0.02f) * half_h);
    ui_draw::fill_circle(r, eye_x, eye_y, 2, Color{15, 28, 42, 210});

    // Gentle rising bubbles / ocean spray dots above the head
    for (int i = 0; i < 3; ++i) {
        float bt = std::fmod(static_cast<float>(time_sec * 0.85) + i * 0.33f, 1.0f);
        int bx = cx + static_cast<int>(0.58f * half_w + std::sin(bt * 5.0f + i) * 6.0f - bt * 14.0f);
        int by = oy - 16 - static_cast<int>(bt * 24.0f);
        uint8_t ba = static_cast<uint8_t>((1.0f - bt) * 165.0f);
        ui_draw::fill_circle(r, bx, by, (i == 0) ? 3 : 2, whale_color.with_alpha(ba));
    }

    // Two calm rippling ocean wave lines below the whale
    for (int w = 0; w < 2; ++w) {
        const int wave_w = 128 - w * 26;
        const int base_y = cy + 30 + w * 11;
        const uint8_t wa = static_cast<uint8_t>(w == 0 ? 150 : 90);
        SDL_SetRenderDrawColor(r, wave_color.r, wave_color.g, wave_color.b, wa);
        int prev_x = cx - wave_w;
        int prev_y = base_y;
        for (int dx = -wave_w; dx <= wave_w; dx += 3) {
            float t = static_cast<float>(dx) * 0.055f - phase * (1.25f + w * 0.25f);
            float env = 1.0f - std::pow(static_cast<float>(dx) / static_cast<float>(wave_w), 2.0f);
            int wy = base_y + static_cast<int>(std::lround(std::sin(t) * 3.8f * env));
            if (dx > -wave_w) {
                SDL_RenderDrawLine(r, prev_x, prev_y, cx + dx, wy);
                SDL_RenderDrawLine(r, prev_x, prev_y + 1, cx + dx, wy + 1);
            }
            prev_x = cx + dx;
            prev_y = wy;
        }
    }
}

} // namespace kujira::vector_icons
