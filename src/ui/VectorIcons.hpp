#pragma once

#include "core/Types.hpp"

#include <SDL2/SDL.h>
#include <vector>

namespace kujira {

enum class IconKind {
    None,
    WhaleFluke,
    Back,
    Sun,
    Moon,
    Plus,
    Folder,
    BookCbz,
    Sort,
    StripMode,
    GridMode,
    CompactGrid,
    Edit,
    Crop,
    RotateCW,
    RotateCCW,
    FlipH,
    Save,
    Reset,
    Fullscreen,
    Settings,
    Camera,
    Heart,
    HeartFilled,
    Trash,
    Copy,
    Move,
    Info,
    Play,
    Sparkles,
    WinMinimize,
    WinMaximize,
    WinRestore,
    WinClose,
};

namespace vector_icons {

// Draws a crisp procedural icon centered inside `box`.
void draw(SDL_Renderer* r, IconKind kind, const Rect& box, Color color);

// Supersampled fluke coverage (0..1 per pixel, size×size), cached per canvas
// size. Color-independent, so one mask serves every tint; exposed so tests can
// pin it. The draw loop consumes it directly.
const std::vector<float>& fluke_coverage_mask(int size);

// Generates a 64x64 RGBA32 whale-fluke surface suitable for SDL_SetWindowIcon.
SurfacePtr create_whale_window_icon(int size = 64);

// Draws a graceful animated swimming whale loader centered at (cx, cy).
void draw_swimming_whale(SDL_Renderer* r,
                         int cx,
                         int cy,
                         double time_sec,
                         Color whale_color,
                         Color wave_color);

} // namespace vector_icons

} // namespace kujira
