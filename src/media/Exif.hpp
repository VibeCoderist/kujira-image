#pragma once

#include "core/Types.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace kujira {

struct ExifTransform {
    int cw_rotations = 0; // 0, 1, 2, 3 (x 90 degrees clockwise)
    bool flip_h = false;
    bool flip_v = false;

    bool is_identity() const noexcept {
        return (cw_rotations % 4) == 0 && !flip_h && !flip_v;
    }
};

struct ExifInfo {
    int orientation = 1;
    std::string camera_make;
    std::string camera_model;
    std::string date_taken_str; // e.g. "2026:12:04 18:30:00"
    int64_t date_taken_epoch = 0; // Unix epoch seconds (0 if unavailable)
    int iso = 0;
    double f_number = 0.0;
    double exposure_time = 0.0; // seconds (e.g. 0.004 = 1/250s)
    double focal_length = 0.0;  // mm

    std::string camera_display() const;
};

// Parses full EXIF info (orientation, date taken, camera model, exposure) from JPEG bytes or file.
ExifInfo parse_jpeg_exif(const uint8_t* data, size_t size) noexcept;
ExifInfo read_jpeg_exif(const std::filesystem::path& path);

// Convenience orientation-only wrappers.
int parse_jpeg_exif_orientation(const uint8_t* data, size_t size) noexcept;
int read_jpeg_exif_orientation(const std::filesystem::path& path);

// Maps EXIF orientation (1..8) into clockwise 90-deg rotations + horizontal/vertical flip.
ExifTransform exif_orientation_to_transform(int orientation) noexcept;

// Date formatting helpers for timeline headers & import subfolder naming.
int64_t parse_exif_datetime_to_epoch(const std::string& dt) noexcept;
std::string format_month_year(int64_t epoch);
std::string format_date_human(int64_t epoch);
std::string format_import_subfolder(int64_t epoch, ImportNaming naming);

} // namespace kujira
