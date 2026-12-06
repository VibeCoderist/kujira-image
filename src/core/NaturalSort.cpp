#include "core/NaturalSort.hpp"
#include "core/Types.hpp"

#include <algorithm>
#include <cctype>

namespace kujira {

namespace {

inline unsigned char to_lower_ascii(char c) noexcept {
    return static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(c)));
}

inline bool is_digit_ascii(char c) noexcept {
    return c >= '0' && c <= '9';
}

std::string lowercase_ext(const std::string& name) {
    auto dot = name.rfind('.');
    if (dot == std::string::npos) return {};
    std::string ext = name.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext;
}

} // namespace

int natural_compare(std::string_view a, std::string_view b) noexcept {
    size_t i = 0;
    size_t j = 0;
    const size_t na = a.size();
    const size_t nb = b.size();

    while (i < na && j < nb) {
        if (is_digit_ascii(a[i]) && is_digit_ascii(b[j])) {
            // Skip leading zeros while tracking run lengths
            size_t start_i = i;
            size_t start_j = j;
            while (i < na && a[i] == '0') ++i;
            while (j < nb && b[j] == '0') ++j;

            size_t nz_i = i;
            size_t nz_j = j;
            while (i < na && is_digit_ascii(a[i])) ++i;
            while (j < nb && is_digit_ascii(b[j])) ++j;

            size_t len_i = i - nz_i;
            size_t len_j = j - nz_j;
            if (len_i != len_j) {
                return len_i < len_j ? -1 : 1;
            }
            for (size_t k = 0; k < len_i; ++k) {
                if (a[nz_i + k] != b[nz_j + k]) {
                    return a[nz_i + k] < b[nz_j + k] ? -1 : 1;
                }
            }
            // Equal numeric values: tie-break by total digit run length (fewer leading zeros first)
            size_t total_i = i - start_i;
            size_t total_j = j - start_j;
            if (total_i != total_j) {
                return total_i < total_j ? -1 : 1;
            }
        } else {
            unsigned char ca = to_lower_ascii(a[i]);
            unsigned char cb = to_lower_ascii(b[j]);
            if (ca != cb) {
                return ca < cb ? -1 : 1;
            }
            ++i;
            ++j;
        }
    }

    if (i < na) return 1;
    if (j < nb) return -1;

    // Exact case-sensitive tie-breaker for deterministic ordering
    if (a != b) return a < b ? -1 : 1;
    return 0;
}

bool is_supported_image_name(const std::string& name) {
    const std::string ext = lowercase_ext(name);
    return ext == ".jpg" || ext == ".jpeg" || ext == ".png" ||
           ext == ".webp" || ext == ".bmp" || ext == ".gif" ||
           ext == ".tif" || ext == ".tiff";
}

bool is_supported_image_extension(const std::filesystem::path& p) {
    return is_supported_image_name(path_filename_utf8(p));
}

bool is_supported_video_name(const std::string& name) {
    const std::string ext = lowercase_ext(name);
    return ext == ".mp4" || ext == ".mov" || ext == ".mkv" || ext == ".webm" ||
           ext == ".avi" || ext == ".m4v" || ext == ".wmv" || ext == ".3gp" ||
           ext == ".mpg" || ext == ".mpeg" || ext == ".mts" || ext == ".m2ts" ||
           ext == ".ogv" || ext == ".flv";
}

bool is_supported_video_extension(const std::filesystem::path& p) {
    return is_supported_video_name(path_filename_utf8(p));
}

bool is_supported_media_name(const std::string& name) {
    return is_supported_image_name(name) || is_supported_video_name(name);
}

bool is_supported_media_extension(const std::filesystem::path& p) {
    return is_supported_media_name(path_filename_utf8(p));
}

bool is_supported_archive_extension(const std::filesystem::path& p) {
    const std::string ext = lowercase_ext(path_filename_utf8(p));
    return ext == ".cbz" || ext == ".zip";
}

} // namespace kujira
