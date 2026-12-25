#pragma once

// Epoch→calendar-date arithmetic in one home: the local-time dispatch
// (localtime_s on Windows, localtime_r elsewhere) plus the non-positive-epoch
// guard were hand-rolled at every date site, so they live here once.

#include <cstdint>
#include <ctime>

namespace kujira {

// Convert a POSIX epoch to local calendar time. False means "no date": either a
// non-positive epoch (the sentinel every caller treats as unknown) or a failed
// conversion.
inline bool epoch_to_local_tm(int64_t epoch, std::tm& out) noexcept {
    if (epoch <= 0) return false;
    std::time_t t = static_cast<std::time_t>(epoch);
#ifdef _WIN32
    return localtime_s(&out, &t) == 0;
#else
    return localtime_r(&t, &out) != nullptr;
#endif
}

} // namespace kujira