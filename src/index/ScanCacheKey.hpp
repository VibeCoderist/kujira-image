#pragma once

#include "core/Types.hpp"
#include "core/Utf8.hpp"
#include "index/LibraryIndex.hpp"

#include <string>

namespace kujira {

// Owns the scan-cache key grammar: mode prefix + sort/reversed flags + either
// the current subdirectory ("S:path@depth") or the full root list
// ("R:path@depth|" per root). Lives next to ScanCache and ScanRequest so the
// grammar has one home and one unit test (test_scan_cache_key).
//
// Favorites bypass the cache entirely — favorite stamps are re-applied per
// cache hit — so their key stays empty and cacheable() is false.
struct ScanCacheKey {
    std::string value; // Empty = not cacheable (favorites view)

    static ScanCacheKey from(const ScanRequest& req) {
        ScanCacheKey k;
        if (req.is_favorites) return k;
        k.value = LibraryIndex::scan_cache_prefix(req);
        k.value += (req.sort_mode == SortMode::Date ? "D|" : "N|");
        k.value += (req.sort_reversed ? "R|" : "A|");
        if (!req.subdir.empty()) {
            k.value += "S:" + path_generic_utf8(req.subdir) + "@" + std::to_string(req.sub_depth);
        } else {
            for (const auto& r : req.scan_roots) {
                k.value += "R:" + path_generic_utf8(r.path) + "@" + std::to_string(r.max_depth) + "|";
            }
        }
        return k;
    }

    bool cacheable() const noexcept { return !value.empty(); }
};

} // namespace kujira