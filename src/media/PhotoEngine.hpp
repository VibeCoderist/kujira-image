#pragma once

#include "core/Types.hpp"
#include "media/ImageOps.hpp"

#include <SDL2/SDL.h>

#include <string>
#include <vector>

namespace kujira::photo_engine {

// Human-readable name for each one-click look preset.
const char* preset_name(PhotoPreset preset) noexcept;

// Computes a one-click Auto-Enhance parameter set by analyzing the image's luminance histogram.
EditParams compute_auto_enhance(SDL_Surface* src, const EditParams& current);

// Bilinear-interpolated horizon straighten (-15..+15 deg) with automatic inscribed-rect crop
// so output never contains black corners.
SurfacePtr straighten_surface(SDL_Surface* src, float degrees);

// Full photographic color & tone pipeline:
//   - Linear-light Exposure (sRGB LUT)
//   - Local Shadows & Highlights recovery (fast O(N) separable blur luminance mask)
//   - Brightness, Contrast, Saturation, Warmth
//   - One-click Color Presets
//   - Unsharp Mask Sharpening / Clarity
//   - Radial Vignette
SurfacePtr process_color_and_tone(SDL_Surface* src, const EditParams& params);

// Clean Undo / Redo stack for non-destructive EditParams snapshots.
class EditHistory {
public:
    void reset(const EditParams& initial = EditParams{});
    void push(const EditParams& state);

    bool can_undo() const noexcept { return cursor_ > 0; }
    bool can_redo() const noexcept { return cursor_ + 1 < states_.size(); }

    const EditParams& undo();
    const EditParams& redo();
    const EditParams& current() const noexcept;

private:
    static constexpr size_t kMaxStates = 64;
    std::vector<EditParams> states_{EditParams{}};
    size_t cursor_ = 0;
};

} // namespace kujira::photo_engine
