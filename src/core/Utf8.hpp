#pragma once

#include <cctype>
#include <filesystem>
#include <string>

namespace kujira {

// Safe cross-platform UTF-8 conversions for std::filesystem::path.
// On Windows, path::string() uses the legacy ANSI codepage which corrupts non-ASCII
// filenames (e.g. æ/ø/å/ü/é) when passed to SDL2 / SDL2_image / SDL2_ttf (which expect UTF-8).

inline std::string path_to_utf8(const std::filesystem::path& p) {
    auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

inline std::string path_generic_utf8(const std::filesystem::path& p) {
    auto u8 = p.generic_u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

inline std::string path_filename_utf8(const std::filesystem::path& p) {
    return path_to_utf8(p.filename());
}

inline std::string path_stem_utf8(const std::filesystem::path& p) {
    return path_to_utf8(p.stem());
}

inline std::filesystem::path utf8_to_path(const std::string& s) {
    std::u8string u8(reinterpret_cast<const char8_t*>(s.data()), s.size());
    return std::filesystem::path(u8);
}

// Extension of `p`, UTF-8 and ASCII-lowercased (".JPG" -> ".jpg"), for extension comparisons.
inline std::string lower_extension(const std::filesystem::path& p) {
    std::string ext = path_to_utf8(p.extension());
    for (char& c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

} // namespace kujira
