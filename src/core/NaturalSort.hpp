#pragma once

#include <string_view>

namespace kujira {

// Case-insensitive natural comparison where embedded numbers compare numerically:
// e.g. "2.webp" < "10.webp", "Chapter 2" < "Chapter 12".
int natural_compare(std::string_view a, std::string_view b) noexcept;

inline bool natural_less(std::string_view a, std::string_view b) noexcept {
    return natural_compare(a, b) < 0;
}

} // namespace kujira
