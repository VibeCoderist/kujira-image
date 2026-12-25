#pragma once

// Byte-budgeted LRU cache of recent gallery scans, keyed by the scan-mode string
// built in App::reload_gallery. Header-only so tests can exercise it directly.

#include "core/Types.hpp"

#include <algorithm>
#include <cstddef>
#include <deque>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kujira {

// Approximate: item struct plus slack for inline strings, plus per-preview payload.
inline std::size_t estimate_scan_payload(const std::vector<GalleryItem>& items) {
    std::size_t bytes = items.size() * (sizeof(GalleryItem) + 256);
    for (const auto& item : items) {
        bytes += item.previews.size() * 256;
    }
    return bytes;
}

class ScanCache {
public:
    static constexpr std::size_t kMaxBytes = 256ULL * 1024ULL * 1024ULL;

    explicit ScanCache(std::size_t max_bytes = kMaxBytes) : max_bytes_(max_bytes) {}

    // Copy of the cached scan for `key`, if present.
    bool get(const std::string& key, std::vector<GalleryItem>& out) const {
        auto it = entries_.find(key);
        if (it == entries_.end()) return false;
        out = it->second;
        return true;
    }

    // Insert (replacing any prior entry for `key`), evicting oldest entries first
    // until the estimated payload fits the budget.
    void put(const std::string& key, const std::vector<GalleryItem>& items) {
        erase_entry(key);
        const std::size_t entry_bytes = estimate_scan_payload(items);
        while (bytes_ + entry_bytes > max_bytes_ && !order_.empty()) {
            auto eit = entries_.find(order_.front());
            if (eit != entries_.end()) bytes_ -= estimate_scan_payload(eit->second);
            entries_.erase(order_.front());
            order_.pop_front();
        }
        entries_.emplace(key, items);
        bytes_ += entry_bytes;
        order_.push_back(key);
    }

    void invalidate() {
        entries_.clear();
        order_.clear();
        bytes_ = 0;
    }

    std::size_t byte_count() const noexcept { return bytes_; }
    bool empty() const noexcept { return entries_.empty(); }
    std::size_t entry_count() const noexcept { return entries_.size(); }

private:
    void erase_entry(const std::string& key) {
        auto it = entries_.find(key);
        if (it == entries_.end()) return;
        bytes_ -= estimate_scan_payload(it->second);
        entries_.erase(it);
        auto oit = std::find(order_.begin(), order_.end(), key);
        if (oit != order_.end()) order_.erase(oit);
    }

    std::unordered_map<std::string, std::vector<GalleryItem>> entries_;
    std::deque<std::string> order_; // insertion order, for oldest-first eviction
    std::size_t bytes_ = 0;         // estimated payload of cached scans
    std::size_t max_bytes_;
};

} // namespace kujira