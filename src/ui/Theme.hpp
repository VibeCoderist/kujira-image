#pragma once

#include "core/Types.hpp"

#include <SDL2/SDL.h>

namespace kujira {

struct ThemePalette {
    Color bg;             // Main canvas background
    Color topbar_bg;      // Top bar surface
    Color topbar_border;  // Hairline divider under top bar
    Color card_bg;        // Tile / container surface
    Color card_hover;     // Hovered tile surface
    Color card_border;    // Subtle tile outline
    Color button_bg;      // Idle button surface
    Color button_hover;   // Hovered button surface
    Color button_active;  // Active / toggled button surface
    Color accent;         // Cerulean whale-ocean accent
    Color accent_hover;   // Brighter accent
    Color text;           // Primary readable text
    Color text_muted;     // Secondary metadata text
    Color text_on_accent; // Text on solid accent fills
    Color badge_bg;       // Overlay pill for folder/CBZ badges
    Color badge_text;     // Text inside overlay pills
    Color scrollbar_track;
    Color scrollbar_thumb;
    Color scrollbar_thumb_hover;
    Color slider_track;
    Color placeholder_bg; // Subtle shimmer while thumb decodes

    // Semantic state colors — defined once per palette in Theme.cpp and read
    // directly by render code (no per-frame dark/light re-derivation).
    Color danger_fg;              // Destructive-action text (context-menu rows)
    Color danger_hover;           // Destructive-row hover fill
    Color danger_row_bg;          // Hovered danger row in the hamburger menu
    Color danger_row_text;        // Danger-row label, idle
    Color danger_row_text_hover;  // Danger-row label, hovered
    Color remove_hover;           // Removable-row "x"/label hover tint
    Color selection_fill;         // Selection overlay tint (accent pre-alphaed per palette)
};

const ThemePalette& theme_palette(ThemeMode mode) noexcept;

namespace ui_draw {

void set_color(SDL_Renderer* r, Color c);
void fill_rect(SDL_Renderer* r, const Rect& rect, Color c);
void draw_rect(SDL_Renderer* r, const Rect& rect, Color c);
void fill_rounded_rect(SDL_Renderer* r, const Rect& rect, int radius, Color c);
void draw_rounded_rect(SDL_Renderer* r, const Rect& rect, int radius, Color c);
void fill_rounded_rect_f(SDL_Renderer* r, float x, float y, float w, float h, int radius, Color c);
void draw_rounded_rect_f(SDL_Renderer* r, float x, float y, float w, float h, int radius, Color c);
void fill_circle(SDL_Renderer* r, int cx, int cy, int radius, Color c);
void fill_circle_f(SDL_Renderer* r, float cx, float cy, float radius, Color c);
void draw_circle_f(SDL_Renderer* r, float cx, float cy, float radius, Color c);
void draw_autoscroll_indicator(SDL_Renderer* r,
                               int cx,
                               int cy,
                               bool allow_horiz,
                               bool allow_vert,
                               int dir_x,
                               int dir_y,
                               const ThemePalette& theme);

// Computes aspect-preserving destination rect centered inside `bounds`.
Rect fit_aspect(int src_w, int src_h, const Rect& bounds) noexcept;

// Computes aspect-filling source crop rect (for neat 2x2 collage cells).
SDL_Rect cover_source_rect(int src_w, int src_h, int dst_w, int dst_h) noexcept;

} // namespace ui_draw

} // namespace kujira
