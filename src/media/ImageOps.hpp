#pragma once

#include "core/Types.hpp"

#include <SDL2/SDL.h>

#include <filesystem>
#include <memory>

namespace kujira {

struct SurfaceDeleter {
    void operator()(SDL_Surface* s) const noexcept {
        if (s) SDL_FreeSurface(s);
    }
};

using SurfacePtr = std::unique_ptr<SDL_Surface, SurfaceDeleter>;

namespace image_ops {

// Ensures surface is in tightly packed RGBA32 format.
SurfacePtr to_rgba32(SDL_Surface* src);

// Allocates an empty tightly packed RGBA32 surface (nullptr when w or h <= 0).
SurfacePtr create_rgba32(int w, int h);

// Loads an image from disk or a .cbz/.zip archive into an RGBA32 surface with EXIF orientation applied.
SurfacePtr load_media_surface(const MediaKey& key);

// High-quality area-averaging downscale preserving aspect ratio so max(w, h) <= max_dim.
SurfacePtr downscale_box(SDL_Surface* src, int max_dim);

// Rotates RGBA32 surface clockwise by (steps % 4) * 90 degrees.
SurfacePtr rotate_cw(SDL_Surface* src, int steps);

// Flips RGBA32 surface horizontally and/or vertically.
SurfacePtr flip(SDL_Surface* src, bool flip_h, bool flip_v);

// Crops RGBA32 surface using normalized coordinates in [0, 1].
SurfacePtr crop_normalized(SDL_Surface* src, float x0, float y0, float x1, float y1);

// Applies brightness, contrast, saturation, and warmth adjustments to an RGBA32 surface.
SurfacePtr apply_color_adjustments(SDL_Surface* src, const EditParams& params);

// Applies the full edit pipeline (rotate -> flip -> crop -> color adjustments).
SurfacePtr apply_full_edits(SDL_Surface* src, const EditParams& params);

// Generates a non-destructive copy path next to original (e.g. photo_edited.jpg, photo_edited_2.jpg).
std::filesystem::path make_edited_copy_path(const std::filesystem::path& original);

// Saves surface as PNG or JPG based on extension.
bool save_surface(SDL_Surface* surf, const std::filesystem::path& out_path, int jpg_quality = 92);

} // namespace image_ops

} // namespace kujira
