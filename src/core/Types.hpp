#pragma once

#include "core/Utf8.hpp"

#include <SDL2/SDL.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace kujira {

// Generic SDL surface ownership alias. Lives in core so UI and media share one
// definition without the UI layer depending on the media layer.
struct SurfaceDeleter {
    void operator()(SDL_Surface* s) const noexcept {
        if (s) SDL_FreeSurface(s);
    }
};

using SurfacePtr = std::unique_ptr<SDL_Surface, SurfaceDeleter>;

struct Color {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 255;

    constexpr SDL_Color to_sdl() const noexcept { return SDL_Color{r, g, b, a}; }
    constexpr Color with_alpha(uint8_t alpha) const noexcept { return Color{r, g, b, alpha}; }
};

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;

    constexpr bool contains(int px, int py) const noexcept {
        return px >= x && px < x + w && py >= y && py < y + h;
    }

    constexpr SDL_Rect to_sdl() const noexcept { return SDL_Rect{x, y, w, h}; }
};

struct FRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    constexpr bool contains(float px, float py) const noexcept {
        return px >= x && px < x + w && py >= y && py < y + h;
    }

    constexpr SDL_FRect to_sdl() const noexcept { return SDL_FRect{x, y, w, h}; }
};

enum class ThemeMode {
    DarkOcean,
    LightSeaMist,
};

enum class SortMode {
    Name,
    Date,
};

enum class FolderDisplayMode {
    Card = 0,
    Line = 1,
    Flat = 2,
};

enum class GalleryFilterKind {
    All = 0,
    Photos = 1,
    Videos = 2,
    Favorites = 3,
};

enum class StripDirection {
    Vertical,
    Horizontal,
    HorizontalRTL,
};

enum class ItemKind {
    Image,
    Video,
    Directory,
    Archive,
};

inline bool is_media_kind(ItemKind kind) noexcept {
    return kind == ItemKind::Image || kind == ItemKind::Video;
}

enum class ImportNaming {
    Flat,          // Straight into destination folder
    YearMonthDay,  // YYYY-MM-DD
    YearMonth,     // YYYY-MM
    YearSlashYMD,  // YYYY/YYYY-MM-DD
};

enum class PhotoPreset {
    Natural = 0,
    Vivid = 1,
    OceanCool = 2,
    GoldenWarm = 3,
    BWClassic = 4,
    SoftFilm = 5,
    Count = 6,
};

// Human-readable name for each one-click look preset. Vocabulary shared by the
// photo engine and the chrome that labels it, so neither depends on the other.
inline const char* preset_name(PhotoPreset preset) noexcept {
    switch (preset) {
        case PhotoPreset::Natural:    return "Natural";
        case PhotoPreset::Vivid:      return "Vivid";
        case PhotoPreset::OceanCool:  return "Ocean Cool";
        case PhotoPreset::GoldenWarm: return "Golden";
        case PhotoPreset::BWClassic:  return "B&W";
        case PhotoPreset::SoftFilm:   return "Soft Film";
        case PhotoPreset::Count:      return "Natural";
    }
    return "Natural";
}

struct MediaKey {
    std::filesystem::path file_path{};
    std::string archive_entry{}; // Empty for regular files; internal entry path for .cbz/.zip
    int64_t mtime = 0;
    uint64_t file_size = 0;
    std::string wpd_device_id{}; // Non-empty for Windows WPD (MTP/PTP) camera objects
    std::string wpd_object_id{};

    bool is_archive_member() const noexcept { return !archive_entry.empty(); }
    bool is_wpd_object() const noexcept { return !wpd_device_id.empty() && !wpd_object_id.empty(); }

    std::string unique_id() const {
        if (is_wpd_object()) {
            return "wpd://" + wpd_device_id + "|" + wpd_object_id;
        }
        std::string id = path_generic_utf8(file_path);
        if (!archive_entry.empty()) {
            id.push_back('|');
            id.append(archive_entry);
        }
        return id;
    }

    bool operator==(const MediaKey& other) const noexcept {
        return file_path == other.file_path && archive_entry == other.archive_entry &&
               wpd_device_id == other.wpd_device_id && wpd_object_id == other.wpd_object_id;
    }
};

struct GalleryItem {
    ItemKind kind = ItemKind::Image;
    std::string name;
    std::filesystem::path path;
    int64_t mtime = 0;
    int64_t date_taken = 0; // EXIF DateTimeOriginal (falls back to mtime)
    uint64_t file_size = 0;
    int item_count = 0; // For Directory/Archive: total images inside
    bool favorite = false;
    bool already_imported = false; // Used in Import selection mode
    std::string section_header;    // Optional date/folder line separator header in expanded gallery view
    std::vector<MediaKey> previews; // 1 for Image; up to 4 for Directory/Archive
};

struct EditParams {
    // Basic adjustments (top bar)
    float brightness = 0.0f; // -100 .. +100
    float contrast = 0.0f;   // -100 .. +100
    float saturation = 0.0f; // -100 .. +100
    float warmth = 0.0f;     // -100 .. +100

    // Next-level PhotoEngine adjustments (More dropdown)
    float exposure = 0.0f;       // -2.0 .. +2.0 EV
    float shadows = 0.0f;        // -100 .. +100
    float highlights = 0.0f;     // -100 .. +100
    float sharpen = 0.0f;        // 0 .. 100
    float vignette = 0.0f;       // 0 .. 100
    float straighten_deg = 0.0f; // -15.0 .. +15.0 degrees
    PhotoPreset preset = PhotoPreset::Natural;

    // Geometry
    int rotation_steps = 0;  // 0, 1, 2, 3 (x 90 deg CW)
    bool flip_h = false;
    bool flip_v = false;
    bool crop_applied = false;
    float crop_x0 = 0.0f;
    float crop_y0 = 0.0f;
    float crop_x1 = 1.0f;
    float crop_y1 = 1.0f;

    bool has_color_edits() const noexcept {
        return std::abs(brightness) > 0.01f || std::abs(contrast) > 0.01f ||
               std::abs(saturation) > 0.01f || std::abs(warmth) > 0.01f ||
               std::abs(exposure) > 0.005f || std::abs(shadows) > 0.01f ||
               std::abs(highlights) > 0.01f || sharpen > 0.01f || vignette > 0.01f ||
               preset != PhotoPreset::Natural;
    }

    bool has_crop() const noexcept {
        return crop_x0 > 0.001f || crop_y0 > 0.001f || crop_x1 < 0.999f || crop_y1 < 0.999f;
    }

    bool is_identity() const noexcept {
        return !has_color_edits() && (rotation_steps % 4) == 0 && !flip_h && !flip_v &&
               std::abs(straighten_deg) < 0.01f && !has_crop();
    }

    bool operator==(const EditParams& o) const noexcept {
        auto eq = [](float a, float b) { return std::abs(a - b) < 1e-3f; };
        return eq(brightness, o.brightness) && eq(contrast, o.contrast) &&
               eq(saturation, o.saturation) && eq(warmth, o.warmth) &&
               eq(exposure, o.exposure) && eq(shadows, o.shadows) &&
               eq(highlights, o.highlights) && eq(sharpen, o.sharpen) &&
               eq(vignette, o.vignette) && eq(straighten_deg, o.straighten_deg) &&
               preset == o.preset && (rotation_steps % 4) == (o.rotation_steps % 4) &&
               flip_h == o.flip_h && flip_v == o.flip_v &&
               eq(crop_x0, o.crop_x0) && eq(crop_y0, o.crop_y0) &&
               eq(crop_x1, o.crop_x1) && eq(crop_y1, o.crop_y1);
    }

    bool operator!=(const EditParams& o) const noexcept { return !(*this == o); }

    void reset() noexcept { *this = EditParams{}; }
};

bool is_supported_image_extension(const std::filesystem::path& p);
bool is_supported_video_extension(const std::filesystem::path& p);
bool is_supported_media_extension(const std::filesystem::path& p);
bool is_supported_archive_extension(const std::filesystem::path& p);
bool is_supported_image_name(const std::string& name);
bool is_supported_video_name(const std::string& name);
bool is_supported_media_name(const std::string& name);

} // namespace kujira
