#include "app/NavigationState.hpp"

#include <algorithm>

namespace kujira {

namespace fs = std::filesystem;

std::vector<fs::path> NavigationState::all_combined_roots(const Settings& s,
                                                           const std::vector<TempRoot>& temp) const {
    std::vector<fs::path> all = s.indexed_dirs;
    all.reserve(all.size() + temp.size());
    for (const auto& t : temp) {
        all.push_back(t.path);
    }
    return all;
}

std::vector<int> NavigationState::all_combined_root_depths(const Settings& s,
                                                            const std::vector<TempRoot>& temp) const {
    std::vector<int> depths;
    depths.reserve(s.indexed_dirs.size() + temp.size());
    for (const auto& d : s.indexed_dirs) {
        depths.push_back(s.scan_depth_for(d));
    }
    for (const auto& t : temp) {
        depths.push_back(std::clamp(t.scan_depth, Settings::kMinScanDepth, Settings::kMaxScanDepth));
    }
    return depths;
}

std::vector<ScanRoot> NavigationState::all_combined_scan_roots(const Settings& s,
                                                                const std::vector<TempRoot>& temp) const {
    std::vector<ScanRoot> all;
    all.reserve(s.indexed_dirs.size() + temp.size());
    for (const auto& d : s.indexed_dirs) {
        all.push_back(ScanRoot{d, s.scan_depth_for(d)});
    }
    for (const auto& t : temp) {
        all.push_back(ScanRoot{t.path, std::clamp(t.scan_depth, Settings::kMinScanDepth, Settings::kMaxScanDepth)});
    }
    return all;
}

std::vector<ScanRoot> NavigationState::effective_scan_roots(const Settings& s,
                                                             const std::vector<TempRoot>& temp) const {
    const size_t saved_cnt = s.indexed_dirs.size();
    if (active_root_index_ >= 0 && active_root_index_ < static_cast<int>(saved_cnt)) {
        const fs::path& p = s.indexed_dirs[static_cast<size_t>(active_root_index_)];
        return {ScanRoot{p, s.scan_depth_for(p)}};
    }
    if (active_root_index_ >= static_cast<int>(saved_cnt) &&
        static_cast<size_t>(active_root_index_) < saved_cnt + temp.size()) {
        const auto& t = temp[static_cast<size_t>(active_root_index_) - saved_cnt];
        return {ScanRoot{t.path, std::clamp(t.scan_depth, Settings::kMinScanDepth, Settings::kMaxScanDepth)}};
    }
    std::vector<ScanRoot> out;
    if (!s.indexed_dirs.empty()) {
        out.reserve(s.indexed_dirs.size());
        for (const auto& d : s.indexed_dirs) {
            out.push_back(ScanRoot{d, s.scan_depth_for(d)});
        }
        return out;
    }
    out.reserve(temp.size());
    for (const auto& t : temp) {
        out.push_back(ScanRoot{t.path, std::clamp(t.scan_depth, Settings::kMinScanDepth, Settings::kMaxScanDepth)});
    }
    return out;
}

std::vector<fs::path> NavigationState::effective_roots(const Settings& s,
                                                        const std::vector<TempRoot>& temp) const {
    auto sroots = effective_scan_roots(s, temp);
    std::vector<fs::path> out;
    out.reserve(sroots.size());
    for (auto& sr : sroots) out.push_back(std::move(sr.path));
    return out;
}

int NavigationState::active_root_scan_depth(const Settings& s,
                                            const std::vector<TempRoot>& temp) const {
    const size_t saved_cnt = s.indexed_dirs.size();
    if (active_root_index_ >= 0 && active_root_index_ < static_cast<int>(saved_cnt)) {
        return s.scan_depth_for(s.indexed_dirs[static_cast<size_t>(active_root_index_)]);
    }
    if (active_root_index_ >= static_cast<int>(saved_cnt) &&
        static_cast<size_t>(active_root_index_) < saved_cnt + temp.size()) {
        return std::clamp(temp[static_cast<size_t>(active_root_index_) - saved_cnt].scan_depth,
                          Settings::kMinScanDepth, Settings::kMaxScanDepth);
    }
    return std::clamp(s.default_scan_depth, Settings::kMinScanDepth, Settings::kMaxScanDepth);
}

} // namespace kujira