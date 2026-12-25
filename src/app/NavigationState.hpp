#pragma once

#include "core/Settings.hpp"
#include "core/Types.hpp"
#include "index/LibraryIndex.hpp"

#include <filesystem>
#include <vector>

namespace kujira {

// One frame of App's Back stack.
struct NavFrame {
    std::filesystem::path dir; // empty = root view
    double scroll_y = 0.0;
};

// A CLI / Open With folder not yet saved: created by the import flow, read by
// the root switcher. App-owned (import-created), merely read by navigation.
struct TempRoot {
    std::filesystem::path path;
    int scan_depth = 1;
    bool depth_customized = false;
};

// Where-the-user-is state plus its pure derivations, extracted from
// AppGalleryFlow.cpp so the flow file keeps orchestration only. Settings and
// the temp-root list are passed in: Settings is a sibling of this state, and
// temp roots are import-owned and read-only here.
struct NavigationState {
    // active_root_index_ encodings: kRootAllSaved = every saved root merged, kRootFavorites =
    // the Favorites view, 0..N-1 = saved roots by index, N.. = temp root entries.
    static constexpr int kRootAllSaved = -1;
    static constexpr int kRootFavorites = -3;

    std::vector<NavFrame> nav_stack_;
    std::filesystem::path current_subdir_;
    int active_root_index_ = kRootAllSaved;

    std::vector<std::filesystem::path> all_combined_roots(const Settings& s,
                                                           const std::vector<TempRoot>& temp) const;
    std::vector<int> all_combined_root_depths(const Settings& s,
                                              const std::vector<TempRoot>& temp) const;
    std::vector<ScanRoot> all_combined_scan_roots(const Settings& s,
                                                  const std::vector<TempRoot>& temp) const;
    std::vector<ScanRoot> effective_scan_roots(const Settings& s,
                                               const std::vector<TempRoot>& temp) const;
    std::vector<std::filesystem::path> effective_roots(const Settings& s,
                                                        const std::vector<TempRoot>& temp) const;
    int active_root_scan_depth(const Settings& s, const std::vector<TempRoot>& temp) const;
};

} // namespace kujira