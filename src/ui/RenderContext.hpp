#pragma once

struct SDL_Renderer;

namespace kujira {

class FontManager;
struct ThemePalette;

// Bundles the per-frame rendering dependencies threaded through UI helpers and widgets.
struct RenderContext {
    SDL_Renderer* renderer = nullptr;
    const ThemePalette& theme;
    FontManager& fonts;
};

} // namespace kujira
