#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>

namespace kujira {

// Small shared string helpers — single implementations so per-file variants cannot
// drift apart (settings parser, i18n parser, import signatures, MTP detection...).

// Trims ASCII whitespace (' ', '\t', '\r', '\n') from both ends.
inline std::string trim_whitespace(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    std::size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' ||
                      s[b - 1] == '\n')) {
        --b;
    }
    return s.substr(a, b - a);
}

// ASCII-only lowercase copy (locale-independent; matches natural-sort semantics).
inline std::string ascii_lower(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

// ASCII-only lowercase, in place.
inline void ascii_lower_inplace(std::string& s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
}

// True for virtual filesystem mounts that speak MTP/PTP over USB (gvfs mtp/gphoto2/afc
// mounts and Kujira's own MTP bridge paths). Such drives are slow and single-channel,
// so thumbnail/import code treats them specially.
inline bool is_mtp_mount_path(const std::string& s) {
    return s.find("/gvfs/mtp:") != std::string::npos ||
           s.find("/gvfs/gphoto2:") != std::string::npos ||
           s.find("/gvfs/afc:") != std::string::npos ||
           s.find("/kujira-mtp/") != std::string::npos;
}

} // namespace kujira
