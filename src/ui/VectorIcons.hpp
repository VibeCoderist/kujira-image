#pragma once

#include "core/Types.hpp"
#include "media/ImageOps.hpp"

#include <SDL2/SDL.h>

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
