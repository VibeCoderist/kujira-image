#include "index/LibraryIndex.hpp"
#include "core/I18n.hpp"
#include "core/NaturalSort.hpp"
#include "core/ScanCache.hpp"
#include "core/Utf8.hpp"
#include "index/ZipArchive.hpp"
#include "media/Exif.hpp"
#include "platform/Platform.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <mutex>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace kujira {

namespace fs = std::filesystem;

namespace {

bool is_hidden_name(const std::string& name) {
    return !name.empty() && name[0] == '.';
}

// Skip common non-media code/build/package directories during nested subfolder inspection
// so folders like Downloads (with unpacked repos/SDKs) stay fast even on Wine/Windows.
bool is_ignored_nested_dir(const std::string& name) {
    if (name.empty()) return true;
    static const std::unordered_set<std::string> kSkip = {
        "node_modules", "__pycache__", "CMakeFiles", "site-packages",
        "venv", "dist-packages", "obj", "Debug", "Release", "x64",
        "AppData", "$RECYCLE.BIN", "System Volume Information",
    };
    return kSkip.count(name) > 0;
}

class SubdirInspectCache {
public:
    struct Cached {
        int64_t mtime = 0;
        int total_count = 0;
        std::vector<MediaKey> previews;
    };

    static SubdirInspectCache& instance() {
        static SubdirInspectCache cache;
        return cache;
    }

    bool lookup(const fs::path& dir,
                int64_t mtime,
                int max_inspect_depth,
                int& out_count,
                std::vector<MediaKey>& out_previews) {
        const std::string key = path_generic_utf8(dir) + "|" + std::to_string(max_inspect_depth);
        std::lock_guard<std::mutex> lock(mu_);
        auto it = map_.find(key);
        if (it != map_.end() && it->second.mtime == mtime) {
            out_count = it->second.total_count;
            out_previews = it->second.previews;
            return true;
        }
        return false;
    }

    void store(const fs::path& dir,
               int64_t mtime,
               int max_inspect_depth,
               int count,
               const std::vector<MediaKey>& previews) {
        const std::string key = path_generic_utf8(dir) + "|" + std::to_string(max_inspect_depth);
        std::lock_guard<std::mutex> lock(mu_);
        if (map_.size() > 8192) map_.clear();
        map_[key] = Cached{mtime, count, previews};
    }

    void clear() {
        std::lock_guard<std::mutex> lock(mu_);
        map_.clear();
    }

private:
    std::mutex mu_;
    std::unordered_map<std::string, Cached> map_;
};

// Fast mtime helper using directory_entry's already-cached OS metadata when available
// (avoids redundant _wstat64 / stat syscalls per file on Windows/Wine).
int64_t entry_mtime_seconds(const fs::directory_entry& entry) {
    std::error_code ec;
    auto ftime = entry.last_write_time(ec);
    if (ec) return platform::file_mtime_seconds(entry.path());
    auto sys_now = std::chrono::system_clock::now();
    auto file_now = fs::file_time_type::clock::now();
    auto sctp = std::chrono::time_point_cast<std::chrono::seconds>(
        sys_now + std::chrono::duration_cast<std::chrono::system_clock::duration>(ftime - file_now));
    return static_cast<int64_t>(sctp.time_since_epoch().count());
}

// Lightweight persistent cache mapping JPEG file path + (mtime, size) -> EXIF DateTimeOriginal epoch.
// Avoids re-opening thousands of JPEG headers when revisiting large photo libraries.
class ExifDateCache {
public:
    static ExifDateCache& instance() {
        static ExifDateCache cache;
        return cache;
    }

    int64_t lookup_or_read(const fs::path& p, int64_t mtime, uint64_t file_size) {
        const std::string key = path_generic_utf8(p);
        {
            std::lock_guard<std::mutex> lock(mu_);
            ensure_loaded_locked();
            auto it = entries_.find(key);
            if (it != entries_.end() &&
                it->second.mtime == mtime &&
                it->second.file_size == file_size) {
                return it->second.date_taken;
            }
        }

        // Read outside the lock so concurrent scans never stall on disk I/O
        ExifInfo ex = read_jpeg_exif(p);
        const int64_t date_taken = ex.date_taken_epoch;

        {
            std::lock_guard<std::mutex> lock(mu_);
            if (entries_.size() > 50000) {
                entries_.clear();
            }
            entries_[key] = Entry{mtime, file_size, date_taken};
            dirty_ = true;
        }
        return date_taken;
    }

    // Rewrites the whole cache file. Scans call this once per navigation, so debounce
    // it: at most one rewrite per kFlushMinIntervalSec unless forced (app shutdown).
    static constexpr int kFlushMinIntervalSec = 5;
    static inline unsigned flush_count_ = 0; // test hook: real cache-file rewrites

    void flush(bool force = false) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!dirty_) return;
        const auto now = std::chrono::steady_clock::now();
        if (!force && flushed_once_ &&
            now - last_flush_ < std::chrono::seconds(kFlushMinIntervalSec)) {
            return;
        }
        const fs::path cache_file = platform::cache_dir() / "exif_dates.cache";
        std::error_code ec;
        fs::create_directories(cache_file.parent_path(), ec);
        fs::path tmp = cache_file;
        tmp += ".tmp";
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return;
        for (const auto& [path_str, e] : entries_) {
            if (path_str.find('\n') != std::string::npos ||
                path_str.find('\t') != std::string::npos) {
                continue;
            }
            out << e.mtime << '\t' << e.file_size << '\t' << e.date_taken << '\t'
                << path_str << '\n';
        }
        out.close();
        if (out) {
            fs::rename(tmp, cache_file, ec);
            if (ec) {
                fs::remove(tmp, ec);
            } else {
                dirty_ = false;
                last_flush_ = now;
                flushed_once_ = true;
                ++flush_count_;
            }
        } else {
            fs::remove(tmp, ec);
        }
    }

private:
    struct Entry {
        int64_t mtime = 0;
        uint64_t file_size = 0;
        int64_t date_taken = 0;
    };

    void ensure_loaded_locked() {
        if (loaded_) return;
        loaded_ = true;
        const fs::path cache_file = platform::cache_dir() / "exif_dates.cache";
        std::ifstream in(cache_file);
        if (!in) return;
        std::string line;
        while (std::getline(in, line)) {
            size_t t1 = line.find('\t');
            if (t1 == std::string::npos) continue;
            size_t t2 = line.find('\t', t1 + 1);
            if (t2 == std::string::npos) continue;
            size_t t3 = line.find('\t', t2 + 1);
            if (t3 == std::string::npos) continue;
            try {
                int64_t mt = std::stoll(line.substr(0, t1));
                uint64_t sz = std::stoull(line.substr(t1 + 1, t2 - t1 - 1));
                int64_t dt = std::stoll(line.substr(t2 + 1, t3 - t2 - 1));
                std::string path_str = line.substr(t3 + 1);
                if (!path_str.empty()) {
                    entries_[std::move(path_str)] = Entry{mt, sz, dt};
                }
            } catch (...) {
            }
        }
    }

    std::mutex mu_;
    bool loaded_ = false;
    bool dirty_ = false;
    bool flushed_once_ = false;
    std::chrono::steady_clock::time_point last_flush_{};
    std::unordered_map<std::string, Entry> entries_;
};

GalleryItem make_image_item(const fs::path& p,
                            uint64_t fsz,
                            bool read_exif_date = true,
                            bool favorite = false,
                            int64_t known_mtime = -1) {
    GalleryItem item;
    item.kind = is_supported_video_extension(p) ? ItemKind::Video : ItemKind::Image;
    item.name = path_filename_utf8(p);
    item.path = p;
    item.mtime = (known_mtime >= 0) ? known_mtime : platform::file_mtime_seconds(p);
    item.date_taken = item.mtime;
    item.file_size = fsz;
    item.favorite = favorite;

    if (read_exif_date) {
        std::string ext = lower_extension(p);
        if (ext == ".jpg" || ext == ".jpeg") {
            int64_t dt = ExifDateCache::instance().lookup_or_read(p, item.mtime, item.file_size);
            if (dt > 0) item.date_taken = dt;
        }
    }

    item.item_count = 1;
    item.previews.push_back(MediaKey{p, {}, item.mtime, item.file_size});
    return item;
}

bool looks_like_date_name(const std::string& name) {
    // Matches YYYY-MM or YYYY-MM-DD prefix
    return name.size() >= 7 &&
           std::isdigit(static_cast<unsigned char>(name[0])) &&
           std::isdigit(static_cast<unsigned char>(name[1])) &&
           std::isdigit(static_cast<unsigned char>(name[2])) &&
           std::isdigit(static_cast<unsigned char>(name[3])) &&
           name[4] == '-' &&
           std::isdigit(static_cast<unsigned char>(name[5])) &&
           std::isdigit(static_cast<unsigned char>(name[6]));
}

// Parses a date-named import folder ("YYYY-MM-DD", "YYYY-MM", or "YYYY") into a local epoch
// timestamp (end of that day/month/year) so newly created import folders sort by their actual
// photo date rather than the filesystem creation timestamp!
int64_t parse_folder_date_name(const std::string& name) noexcept {
    int y = 0, mo = 0, d = 0;
    if (looks_like_date_name(name)) {
        y = std::stoi(name.substr(0, 4));
        mo = std::stoi(name.substr(5, 2));
        if (name.size() >= 10 && name[7] == '-' &&
            std::isdigit(static_cast<unsigned char>(name[8])) &&
            std::isdigit(static_cast<unsigned char>(name[9]))) {
            d = std::stoi(name.substr(8, 2));
        } else {
            d = 28; // End-ish of month for YYYY-MM folders
        }
    } else if (name.size() == 4 &&
               std::isdigit(static_cast<unsigned char>(name[0])) &&
               std::isdigit(static_cast<unsigned char>(name[1])) &&
               std::isdigit(static_cast<unsigned char>(name[2])) &&
               std::isdigit(static_cast<unsigned char>(name[3]))) {
        y = std::stoi(name);
        mo = 12;
        d = 31;
    } else {
        return 0;
    }
    if (y < 1970 || y > 2100 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    std::tm tm_val{};
    tm_val.tm_year = y - 1900;
    tm_val.tm_mon = mo - 1;
    tm_val.tm_mday = d;
    tm_val.tm_hour = 23;
    tm_val.tm_min = 59;
    tm_val.tm_sec = 59;
    tm_val.tm_isdst = -1;
    std::time_t t = std::mktime(&tm_val);
    return t > 0 ? static_cast<int64_t>(t) : 0;
}

std::optional<GalleryItem> make_archive_item(const fs::path& p,
                                             uint64_t fsz,
                                             int64_t known_mtime = -1) {
    auto zimgs = ZipArchive::list_images(p);
    if (zimgs.empty()) return std::nullopt;

    GalleryItem item;
    item.kind = ItemKind::Archive;
    item.name = path_stem_utf8(p);
    item.path = p;
    item.mtime = (known_mtime >= 0) ? known_mtime : platform::file_mtime_seconds(p);
    item.date_taken = item.mtime;
    item.file_size = fsz;
    item.item_count = static_cast<int>(zimgs.size());

    const size_t n = std::min(zimgs.size(), LibraryIndex::kMaxPreviewCount);
    item.previews.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        item.previews.push_back(MediaKey{p, zimgs[i].name, item.mtime, item.file_size});
    }
    return item;
}

// Collects up to max_previews naturally-sorted images from a subdirectory (direct images first,
// then recursively into nested subfolders / archives up to max_inspect_depth levels deep).
void inspect_subdirectory(const fs::path& dir,
                          size_t max_previews,
                          int& total_count,
                          std::vector<MediaKey>& previews,
                          int depth,
                          int max_inspect_depth,
                          int& dirs_visited) {
    static constexpr int kMaxDirsBudget = 32;
    static constexpr int kMaxEntriesPerDir = 600;
    if (depth > max_inspect_depth || dirs_visited >= kMaxDirsBudget) return;
    ++dirs_visited;

    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;

    std::vector<fs::directory_entry> img_entries;
    std::vector<fs::directory_entry> sub_dirs;
    std::vector<fs::directory_entry> archives;

    int seen_entries = 0;
    for (const auto& entry : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        const std::string fname = path_filename_utf8(entry.path());
        if (is_hidden_name(fname)) continue;

        std::error_code eec;
        if (entry.is_regular_file(eec)) {
            if (is_supported_media_extension(entry.path())) {
                img_entries.push_back(entry);
            } else if (is_supported_archive_extension(entry.path())) {
                archives.push_back(entry);
            }
        } else if (entry.is_directory(eec)) {
            if (!is_ignored_nested_dir(fname)) {
                sub_dirs.push_back(entry);
            }
        }
        if (depth > 0 && ++seen_entries >= kMaxEntriesPerDir &&
            (!img_entries.empty() || !archives.empty() || seen_entries >= kMaxEntriesPerDir)) {
            break;
        }
    }

    auto by_natural_name = [](const fs::directory_entry& a, const fs::directory_entry& b) {
        return natural_less(path_filename_utf8(a.path()), path_filename_utf8(b.path()));
    };

    std::sort(img_entries.begin(), img_entries.end(), by_natural_name);
    total_count += static_cast<int>(img_entries.size());

    for (const auto& e : img_entries) {
        if (previews.size() >= max_previews) break;
        std::error_code sec;
        MediaKey mk;
        mk.file_path = e.path();
        mk.mtime = entry_mtime_seconds(e);
        mk.file_size = e.file_size(sec);
        previews.push_back(std::move(mk));
    }

    if (!archives.empty()) {
        std::sort(archives.begin(), archives.end(), by_natural_name);
        // Pass 1: grab cover (1st image) from up to max_previews distinct archives so a
        // series folder displays diverse volume/chapter covers on its 2x2 card, while avoiding
        // opening dozens of software .zip archives in Downloads!
        std::vector<std::pair<fs::path, std::vector<ZipEntryInfo>>> opened_archives;
        int probed_zips = 0;
        for (const auto& ar : archives) {
            if (previews.size() < max_previews && probed_zips < 8) {
                ++probed_zips;
                auto zimgs = ZipArchive::list_images(ar.path());
                if (!zimgs.empty()) {
                    ++total_count;
                    std::error_code sec;
                    int64_t mt = entry_mtime_seconds(ar);
                    uint64_t fsz = ar.file_size(sec);
                    previews.push_back(MediaKey{ar.path(), zimgs[0].name, mt, fsz});
                    if (zimgs.size() > 1) {
                        opened_archives.emplace_back(ar.path(), std::move(zimgs));
                    }
                }
            } else if (previews.size() >= max_previews || probed_zips >= 8) {
                // Previews full or the per-folder probe budget spent: still count the
                // remaining archives (cheap, mirrors the previews-full branch) so folder
                // cards do not silently under-report.
                ++total_count;
            }
        }
        // Pass 2: if fewer than max_previews archives existed, fill remaining slots from opened ones
        for (const auto& [ar_path, zimgs] : opened_archives) {
            if (previews.size() >= max_previews) break;
            std::error_code sec;
            int64_t mt = platform::file_mtime_seconds(ar_path);
            uint64_t fsz = fs::file_size(ar_path, sec);
            for (size_t i = 1; i < zimgs.size() && previews.size() < max_previews; ++i) {
                previews.push_back(MediaKey{ar_path, zimgs[i].name, mt, fsz});
            }
        }
    }

    // If direct images or archives already filled all previews, skip deep nested recursion!
    if (depth < max_inspect_depth && !sub_dirs.empty() &&
        (previews.size() < max_previews || total_count == 0)) {
        std::sort(sub_dirs.begin(), sub_dirs.end(), by_natural_name);
        if (previews.size() < max_previews && sub_dirs.size() > 1) {
            std::vector<fs::path> non_empty_subs;
            // Grab 1 cover per distinct subfolder first so folders-of-folders show diverse covers
            for (const auto& sd : sub_dirs) {
                if (dirs_visited >= kMaxDirsBudget) break;
                int sub_count = 0;
                std::vector<MediaKey> sub_prev;
                inspect_subdirectory(sd.path(), 1, sub_count, sub_prev, depth + 1,
                                     max_inspect_depth, dirs_visited);
                if (sub_count > 0) {
                    total_count += sub_count;
                    non_empty_subs.push_back(sd.path());
                    if (!sub_prev.empty() && previews.size() < max_previews) {
                        previews.push_back(std::move(sub_prev[0]));
                    }
                }
                if (previews.size() >= max_previews && total_count > 0) {
                    break;
                }
            }
            // Only fill extra slots from subfolders already known to be non-empty (never re-walk empty ones!)
            if (previews.size() < max_previews && !non_empty_subs.empty()) {
                for (const auto& sp : non_empty_subs) {
                    if (previews.size() >= max_previews || dirs_visited >= kMaxDirsBudget) break;
                    int dummy_count = 0;
                    std::vector<MediaKey> sub_prev;
                    inspect_subdirectory(sp, max_previews, dummy_count, sub_prev, depth + 1,
                                         max_inspect_depth, dirs_visited);
                    for (auto& mk : sub_prev) {
                        if (previews.size() >= max_previews) break;
                        if (std::find(previews.begin(), previews.end(), mk) == previews.end()) {
                            previews.push_back(std::move(mk));
                        }
                    }
                }
            }
        } else {
            for (const auto& sd : sub_dirs) {
                if (dirs_visited >= kMaxDirsBudget) break;
                inspect_subdirectory(sd.path(), max_previews, total_count, previews, depth + 1,
                                     max_inspect_depth, dirs_visited);
                if (previews.size() >= max_previews && total_count > 0) {
                    break;
                }
            }
        }
    }
}

void inspect_subdirectory(const fs::path& dir,
                          size_t max_previews,
                          int& total_count,
                          std::vector<MediaKey>& previews,
                          int64_t known_mtime = -1,
                          int max_inspect_depth = 0) {
    max_inspect_depth = std::clamp(max_inspect_depth, 0, LibraryIndex::kMaxScanDepth);
    int64_t mt = (known_mtime >= 0) ? known_mtime : platform::file_mtime_seconds(dir);
    if (max_previews == LibraryIndex::kMaxPreviewCount &&
        SubdirInspectCache::instance().lookup(dir, mt, max_inspect_depth, total_count, previews)) {
        return;
    }
    int dirs_visited = 0;
    inspect_subdirectory(dir, max_previews, total_count, previews, 0, max_inspect_depth, dirs_visited);
    if (max_previews == LibraryIndex::kMaxPreviewCount) {
        SubdirInspectCache::instance().store(dir, mt, max_inspect_depth, total_count, previews);
    }
}

std::vector<ScanRoot> wrap_scan_roots(const std::vector<fs::path>& roots, int max_depth) {
    std::vector<ScanRoot> out;
    out.reserve(roots.size());
    int clamped = std::clamp(max_depth, 0, LibraryIndex::kMaxScanDepth);
    for (const auto& r : roots) {
        out.push_back(ScanRoot{r, clamped});
    }
    return out;
}

} // namespace

void LibraryIndex::sort_items(std::vector<GalleryItem>& items,
                              SortMode sort_mode,
                              bool sort_reversed) {
    std::sort(items.begin(), items.end(),
              [sort_mode, sort_reversed](const GalleryItem& a, const GalleryItem& b) {
        if (sort_mode == SortMode::Date) {
            int64_t da = a.date_taken > 0 ? a.date_taken : a.mtime;
            int64_t db = b.date_taken > 0 ? b.date_taken : b.mtime;
            if (da != db) return sort_reversed ? (da < db) : (da > db);
            return sort_reversed ? natural_less(b.name, a.name) : natural_less(a.name, b.name);
        }

        const bool a_container = !is_media_kind(a.kind);
        const bool b_container = !is_media_kind(b.kind);
        if (a_container != b_container) {
            return !a_container; // Media first, then folders & archives
        }
        return sort_reversed ? natural_less(b.name, a.name) : natural_less(a.name, b.name);
    });
}

std::vector<GalleryItem> LibraryIndex::scan_directory(const fs::path& dir,
                                                      SortMode sort_mode,
                                                      bool sort_reversed,
                                                      int max_depth) {
    std::vector<GalleryItem> items;
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) {
        return items;
    }
    max_depth = std::clamp(max_depth, 0, kMaxScanDepth);

    for (const auto& entry : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        const fs::path p = entry.path();
        const std::string fname = path_filename_utf8(p);
        if (is_hidden_name(fname)) continue;

        std::error_code eec;
        if (entry.is_regular_file(eec)) {
            if (is_supported_media_extension(p)) {
                items.push_back(make_image_item(p, entry.file_size(eec), sort_mode == SortMode::Date,
                                                false, entry_mtime_seconds(entry)));
            } else if (is_supported_archive_extension(p)) {
                if (auto ar = make_archive_item(p, entry.file_size(eec), entry_mtime_seconds(entry))) {
                    items.push_back(std::move(*ar));
                }
            }
        } else if (max_depth > 0 && entry.is_directory(eec)) {
            int count = 0;
            std::vector<MediaKey> previews;
            int64_t dir_mt = entry_mtime_seconds(entry);
            inspect_subdirectory(p, kMaxPreviewCount, count, previews, dir_mt, max_depth - 1);
            if (count == 0) continue;

            GalleryItem item;
            item.kind = ItemKind::Directory;
            item.name = fname;
            item.path = p;
            item.mtime = dir_mt;
            int64_t parsed_dir_date = parse_folder_date_name(fname);
            item.date_taken = (parsed_dir_date > 0) ? parsed_dir_date : item.mtime;
            item.item_count = count;
            item.previews = std::move(previews);
            items.push_back(std::move(item));
        }
    }

    ExifDateCache::instance().flush();
    sort_items(items, sort_mode, sort_reversed);
    return items;
}

std::vector<GalleryItem> LibraryIndex::scan_roots(const std::vector<ScanRoot>& roots,
                                                  SortMode sort_mode,
                                                  bool sort_reversed) {
    if (roots.size() == 1) {
        return scan_directory(roots[0].path, sort_mode, sort_reversed, roots[0].max_depth);
    }

    std::vector<GalleryItem> all;
    std::unordered_set<std::string> seen;

    for (const auto& root : roots) {
        auto part = scan_directory(root.path, sort_mode, sort_reversed, root.max_depth);
        for (auto& item : part) {
            std::error_code ec;
            fs::path canon = fs::weakly_canonical(item.path, ec);
            std::string key = ec ? path_generic_utf8(item.path) : path_generic_utf8(canon);
            if (seen.insert(key).second) {
                all.push_back(std::move(item));
            }
        }
    }

    sort_items(all, sort_mode, sort_reversed);
    return all;
}

std::vector<GalleryItem> LibraryIndex::scan_roots(const std::vector<fs::path>& roots,
                                                  SortMode sort_mode,
                                                  bool sort_reversed,
                                                  int max_depth) {
    return scan_roots(wrap_scan_roots(roots, max_depth), sort_mode, sort_reversed);
}

std::vector<GalleryItem> LibraryIndex::scan_directory_expanded(const fs::path& dir,
                                                               SortMode sort_mode,
                                                               bool sort_reversed,
                                                               int max_depth) {
    return scan_roots_expanded({ScanRoot{dir, std::clamp(max_depth, 0, kMaxScanDepth)}},
                               sort_mode, sort_reversed);
}

std::vector<GalleryItem> LibraryIndex::scan_roots_expanded(const std::vector<fs::path>& roots,
                                                           SortMode sort_mode,
                                                           bool sort_reversed,
                                                           int max_depth) {
    return scan_roots_expanded(wrap_scan_roots(roots, max_depth), sort_mode, sort_reversed);
}

std::vector<GalleryItem> LibraryIndex::scan_roots_expanded(const std::vector<ScanRoot>& roots,
                                                           SortMode sort_mode,
                                                           bool sort_reversed) {
    std::vector<GalleryItem> root_loose;
    std::vector<GalleryItem> root_archives;

    struct FolderSection {
        std::string name;
        fs::path path;
        int64_t latest_date = 0;
        std::vector<GalleryItem> items;
    };
    std::vector<FolderSection> folder_sections;
    std::unordered_set<std::string> seen_paths;

    const bool dedup_multi_root = (roots.size() > 1);
    std::error_code ec;
    for (const auto& root_cfg : roots) {
        const fs::path& root = root_cfg.path;
        const int max_depth = std::clamp(root_cfg.max_depth, 0, kMaxScanDepth);
        if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) continue;

        for (const auto& entry :
             fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
            const fs::path p = entry.path();
            const std::string fname = path_filename_utf8(p);
            if (is_hidden_name(fname)) continue;

            std::error_code eec;
            if (dedup_multi_root) {
                fs::path canon = fs::weakly_canonical(p, eec);
                std::string key = eec ? path_generic_utf8(p) : path_generic_utf8(canon);
                if (!seen_paths.insert(key).second) continue;
                eec.clear();
            }
            if (entry.is_regular_file(eec)) {
                if (is_supported_media_extension(p)) {
                    root_loose.push_back(make_image_item(p, entry.file_size(eec),
                                                         sort_mode == SortMode::Date, false,
                                                         entry_mtime_seconds(entry)));
                } else if (is_supported_archive_extension(p)) {
                    if (auto ar = make_archive_item(p, entry.file_size(eec), entry_mtime_seconds(entry))) {
                        root_archives.push_back(std::move(*ar));
                    }
                }
            } else if (max_depth > 0 && entry.is_directory(eec)) {
                FolderSection sec;
                sec.name = fname;
                sec.path = p;
                const int64_t dir_mt = entry_mtime_seconds(entry);
                // Compute latest_date strictly from actual child media dates (not directory creation
                // mtime, which would make newly-imported 2022 folders sort as "today"!).
                sec.latest_date = 0;

                for (const auto& sub :
                     fs::directory_iterator(p, fs::directory_options::skip_permission_denied, eec)) {
                    std::error_code sec_ec;
                    const fs::path sp = sub.path();
                    const std::string sname = path_filename_utf8(sp);
                    if (is_hidden_name(sname)) continue;

                    if (sub.is_regular_file(sec_ec)) {
                        if (is_supported_media_extension(sp)) {
                            GalleryItem img = make_image_item(
                                sp, sub.file_size(sec_ec), sort_mode == SortMode::Date, false,
                                entry_mtime_seconds(sub));
                            int64_t ts = img.date_taken > 0 ? img.date_taken : img.mtime;
                            if (ts > sec.latest_date) sec.latest_date = ts;
                            sec.items.push_back(std::move(img));
                        } else if (is_supported_archive_extension(sp)) {
                            if (auto ar = make_archive_item(sp, sub.file_size(sec_ec),
                                                            entry_mtime_seconds(sub))) {
                                if (ar->mtime > sec.latest_date) sec.latest_date = ar->mtime;
                                sec.items.push_back(std::move(*ar));
                            }
                        }
                    } else if (max_depth >= 2 && sub.is_directory(sec_ec)) {
                        int count = 0;
                        std::vector<MediaKey> previews;
                        int64_t sub_mt = entry_mtime_seconds(sub);
                        inspect_subdirectory(sp, kMaxPreviewCount, count, previews, sub_mt,
                                             max_depth - 2);
                        if (count == 0) continue;

                        GalleryItem sub_dir;
                        sub_dir.kind = ItemKind::Directory;
                        sub_dir.name = sname;
                        sub_dir.path = sp;
                        sub_dir.mtime = sub_mt;
                        int64_t sub_parsed = parse_folder_date_name(sname);
                        sub_dir.date_taken = (sub_parsed > 0) ? sub_parsed : sub_dir.mtime;
                        sub_dir.item_count = count;
                        sub_dir.previews = std::move(previews);
                        if (sub_dir.date_taken > sec.latest_date) sec.latest_date = sub_dir.date_taken;
                        sec.items.push_back(std::move(sub_dir));
                    }
                }

                if (!sec.items.empty()) {
                    if (sec.latest_date <= 0) {
                        int64_t parsed = parse_folder_date_name(fname);
                        sec.latest_date = (parsed > 0) ? parsed : dir_mt;
                    }
                    sort_items(sec.items, sort_mode, sort_reversed);
                    folder_sections.push_back(std::move(sec));
                }
            }
        }
    }

    ExifDateCache::instance().flush();
    sort_items(root_loose, sort_mode, sort_reversed);
    sort_items(root_archives, sort_mode, sort_reversed);

    std::vector<GalleryItem> result;
    result.reserve(root_loose.size() + root_archives.size() + folder_sections.size() * 16);

    if (sort_mode == SortMode::Date) {
        // Interleave root-level loose photos (grouped by Month/Year) and expanded subfolders
        // into ONE unified chronological timeline sorted newest-first by actual photo dates!
        struct TimelineSection {
            std::string header;
            std::string sort_name;
            int64_t latest_date = 0;
            std::vector<GalleryItem> items;
        };
        std::vector<TimelineSection> timeline;
        timeline.reserve(folder_sections.size() + 16);

        // Group sorted loose root photos into contiguous Month/Year sections
        size_t i = 0;
        while (i < root_loose.size()) {
            int64_t ts0 = root_loose[i].date_taken > 0 ? root_loose[i].date_taken : root_loose[i].mtime;
            std::string month_hdr = format_month_year(ts0);
            TimelineSection ts_sec;
            ts_sec.header = month_hdr;
            ts_sec.sort_name = month_hdr;
            ts_sec.latest_date = ts0;
            while (i < root_loose.size()) {
                int64_t tsi = root_loose[i].date_taken > 0 ? root_loose[i].date_taken : root_loose[i].mtime;
                if (format_month_year(tsi) != month_hdr) break;
                if (tsi > ts_sec.latest_date) ts_sec.latest_date = tsi;
                ts_sec.items.push_back(std::move(root_loose[i]));
                ++i;
            }
            timeline.push_back(std::move(ts_sec));
        }

        for (auto& sec : folder_sections) {
            std::string hdr = sec.name;
            if (!looks_like_date_name(sec.name) && sec.latest_date > 0) {
                hdr += "  -  " + format_month_year(sec.latest_date);
            }
            hdr += "  (" + std::to_string(sec.items.size()) + ")";
            TimelineSection ts_sec;
            ts_sec.header = std::move(hdr);
            ts_sec.sort_name = std::move(sec.name);
            ts_sec.latest_date = sec.latest_date;
            ts_sec.items = std::move(sec.items);
            timeline.push_back(std::move(ts_sec));
        }

        std::sort(timeline.begin(), timeline.end(),
                  [sort_reversed](const TimelineSection& a, const TimelineSection& b) {
                      if (a.latest_date != b.latest_date) {
                          return sort_reversed ? (a.latest_date < b.latest_date)
                                               : (a.latest_date > b.latest_date);
                      }
                      return sort_reversed ? natural_less(b.sort_name, a.sort_name)
                                           : natural_less(a.sort_name, b.sort_name);
                  });

        for (auto& ts_sec : timeline) {
            for (auto& item : ts_sec.items) {
                item.section_header = ts_sec.header;
                result.push_back(std::move(item));
            }
        }
    } else {
        std::sort(folder_sections.begin(), folder_sections.end(),
                  [sort_reversed](const FolderSection& a, const FolderSection& b) {
                      return sort_reversed ? natural_less(b.name, a.name)
                                           : natural_less(a.name, b.name);
                  });

        // 1. Loose root photos
        if (!root_loose.empty()) {
            std::string root_hdr = (roots.size() == 1 && !roots[0].path.filename().empty())
                                       ? path_filename_utf8(roots[0].path)
                                       : tr("gallery.photos_section", "Photos");
            std::string full_hdr = root_hdr + "  (" + std::to_string(root_loose.size()) + ")";
            for (auto& img : root_loose) {
                img.section_header = full_hdr;
                result.push_back(std::move(img));
            }
        }

        // 2. Expanded subfolders separated by crisp folder line headers
        for (auto& sec : folder_sections) {
            std::string hdr = sec.name;
            if (!looks_like_date_name(sec.name) && sec.latest_date > 0) {
                hdr += "  -  " + format_month_year(sec.latest_date);
            }
            hdr += "  (" + std::to_string(sec.items.size()) + ")";
            for (auto& item : sec.items) {
                item.section_header = hdr;
                result.push_back(std::move(item));
            }
        }
    }

    // 3. Comic .cbz archives stay tidy as 2x2 book cards in their own section
    if (!root_archives.empty()) {
        std::string hdr = tr("gallery.comics_section", "Comics & Archives") +
                          "  (" + std::to_string(root_archives.size()) + ")";
        for (auto& ar : root_archives) {
            ar.section_header = hdr;
            result.push_back(std::move(ar));
        }
    }

    return result;
}

std::vector<GalleryItem> LibraryIndex::scan_directory_flat(const fs::path& dir,
                                                           SortMode sort_mode,
                                                           bool sort_reversed,
                                                           int max_depth) {
    return scan_roots_flat({ScanRoot{dir, std::clamp(max_depth, 0, kMaxScanDepth)}},
                           sort_mode, sort_reversed);
}

std::vector<GalleryItem> LibraryIndex::scan_roots_flat(const std::vector<fs::path>& roots,
                                                       SortMode sort_mode,
                                                       bool sort_reversed,
                                                       int max_depth) {
    return scan_roots_flat(wrap_scan_roots(roots, max_depth), sort_mode, sort_reversed);
}

std::vector<GalleryItem> LibraryIndex::scan_roots_flat(const std::vector<ScanRoot>& roots,
                                                       SortMode sort_mode,
                                                       bool sort_reversed) {
    std::vector<GalleryItem> items;
    std::unordered_set<std::string> seen_dirs;
    std::unordered_set<std::string> seen_files;

    struct Frame {
        fs::path dir;
        int depth = 0;
        int max_depth = kDefaultScanDepth;
    };
    std::vector<Frame> stack;
    std::error_code ec;

    for (auto it = roots.rbegin(); it != roots.rend(); ++it) {
        if (!fs::exists(it->path, ec) || !fs::is_directory(it->path, ec)) continue;
        stack.push_back(Frame{it->path, 0, std::clamp(it->max_depth, 0, kMaxScanDepth)});
    }

    while (!stack.empty()) {
        Frame cur = std::move(stack.back());
        stack.pop_back();

        ec.clear();
        fs::path dcanon = fs::weakly_canonical(cur.dir, ec);
        std::string dkey = ec ? path_generic_utf8(cur.dir) : path_generic_utf8(dcanon);
        if (!seen_dirs.insert(dkey).second) continue;

        ec.clear();
        fs::directory_iterator it(cur.dir, fs::directory_options::skip_permission_denied, ec);
        if (ec) continue;

        std::vector<fs::path> subdirs;
        for (; it != fs::directory_iterator(); ) {
            const fs::path p = it->path();
            const std::string fname = path_filename_utf8(p);
            if (!is_hidden_name(fname)) {
                std::error_code eec;
                if (it->is_regular_file(eec) && !eec) {
                    if (is_supported_media_extension(p) || is_supported_archive_extension(p)) {
                        std::error_code cec;
                        fs::path fcanon = fs::weakly_canonical(p, cec);
                        std::string fkey = cec ? path_generic_utf8(p) : path_generic_utf8(fcanon);
                        if (seen_files.insert(fkey).second) {
                            if (is_supported_media_extension(p)) {
                                items.push_back(make_image_item(p, it->file_size(eec),
                                                                sort_mode == SortMode::Date, false,
                                                                entry_mtime_seconds(*it)));
                            } else if (auto ar = make_archive_item(p, it->file_size(eec),
                                                                   entry_mtime_seconds(*it))) {
                                items.push_back(std::move(*ar));
                            }
                        }
                    }
                } else {
                    eec.clear();
                    if (cur.depth < cur.max_depth && it->is_directory(eec) && !eec &&
                        !is_ignored_nested_dir(fname)) {
                        subdirs.push_back(p);
                    }
                }
            }

            std::error_code inc_ec;
            it.increment(inc_ec);
            if (inc_ec) break;
        }

        for (auto sit = subdirs.rbegin(); sit != subdirs.rend(); ++sit) {
            stack.push_back(Frame{std::move(*sit), cur.depth + 1, cur.max_depth});
        }
    }

    ExifDateCache::instance().flush();
    sort_items(items, sort_mode, sort_reversed);
    return items;
}

std::vector<GalleryItem> LibraryIndex::scan_archive(const fs::path& archive_path,
                                                    SortMode /*sort_mode*/,
                                                    bool sort_reversed) {
    std::vector<GalleryItem> items;
    auto imgs = list_archive_images(archive_path);
    if (sort_reversed) {
        std::reverse(imgs.begin(), imgs.end());
    }
    items.reserve(imgs.size());
    for (auto& mk : imgs) {
        GalleryItem item;
        item.kind = ItemKind::Image;
        auto slash = mk.archive_entry.rfind('/');
        item.name = (slash == std::string::npos) ? mk.archive_entry
                                                 : mk.archive_entry.substr(slash + 1);
        item.path = archive_path;
        item.mtime = mk.mtime;
        item.date_taken = mk.mtime;
        item.file_size = mk.file_size;
        item.item_count = 1;
        item.previews.push_back(std::move(mk));
        items.push_back(std::move(item));
    }
    return items;
}

std::vector<GalleryItem> LibraryIndex::scan_file_list(const std::vector<fs::path>& files,
                                                      SortMode sort_mode,
                                                      bool sort_reversed) {
    std::vector<GalleryItem> items;
    std::error_code ec;
    for (const auto& p : files) {
        if (!fs::is_regular_file(p, ec)) continue;
        if (!is_supported_media_extension(p)) continue;
        items.push_back(make_image_item(p, fs::file_size(p, ec), sort_mode == SortMode::Date, true));
    }
    ExifDateCache::instance().flush();
    sort_items(items, sort_mode, sort_reversed);
    return items;
}

std::vector<MediaKey> LibraryIndex::list_directory_images(const fs::path& dir) {
    std::vector<MediaKey> result;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return result;

    for (const auto& entry : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        std::error_code eec;
        if (!entry.is_regular_file(eec)) continue;
        const std::string fname = path_filename_utf8(entry.path());
        if (is_hidden_name(fname)) continue;
        if (!is_supported_image_extension(entry.path())) continue;

        MediaKey mk;
        mk.file_path = entry.path();
        mk.mtime = platform::file_mtime_seconds(entry.path());
        mk.file_size = entry.file_size(eec);
        result.push_back(std::move(mk));
    }

    std::sort(result.begin(), result.end(), [](const MediaKey& a, const MediaKey& b) {
        return natural_less(path_filename_utf8(a.file_path), path_filename_utf8(b.file_path));
    });
    return result;
}

std::vector<MediaKey> LibraryIndex::list_archive_images(const fs::path& archive_path) {
    std::vector<MediaKey> result;
    auto entries = ZipArchive::list_images(archive_path);
    if (entries.empty()) return result;

    std::error_code ec;
    const int64_t mt = platform::file_mtime_seconds(archive_path);
    const uint64_t fsz = fs::file_size(archive_path, ec);

    result.reserve(entries.size());
    for (const auto& e : entries) {
        result.push_back(MediaKey{archive_path, e.name, mt, fsz});
    }
    return result;
}

std::vector<MediaKey> LibraryIndex::collect_background_thumb_keys(const std::vector<ScanRoot>& roots) {
    std::vector<MediaKey> keys;
    std::unordered_set<std::string> seen;

    auto items = scan_roots(roots, SortMode::Name);
    for (const auto& item : items) {
        for (const auto& pk : item.previews) {
            if (seen.insert(pk.unique_id()).second) {
                keys.push_back(pk);
            }
        }
    }
    return keys;
}

std::vector<MediaKey> LibraryIndex::collect_background_thumb_keys(const std::vector<fs::path>& roots,
                                                                  int max_depth) {
    return collect_background_thumb_keys(wrap_scan_roots(roots, max_depth));
}

void LibraryIndex::clear_inspect_cache() {
    SubdirInspectCache::instance().clear();
}

std::size_t LibraryIndex::estimate_scan_bytes(const std::vector<GalleryItem>& items) {
    return estimate_scan_payload(items);
}

std::vector<GalleryItem> LibraryIndex::scan_for(const ScanRequest& req) {
    if (req.subdir.empty()) {
        if (req.is_favorites) {
            return scan_file_list(req.fav_files, req.sort_mode, req.sort_reversed);
        }
        if (req.folder_mode == FolderDisplayMode::Line) {
            return scan_roots_expanded(req.scan_roots, req.sort_mode, req.sort_reversed);
        }
        if (req.folder_mode == FolderDisplayMode::Flat) {
            return scan_roots_flat(req.scan_roots, req.sort_mode, req.sort_reversed);
        }
        return scan_roots(req.scan_roots, req.sort_mode, req.sort_reversed);
    }
    if (req.subdir_is_archive) {
        return scan_archive(req.subdir, req.sort_mode, req.sort_reversed);
    }
    if (req.folder_mode == FolderDisplayMode::Line) {
        return scan_directory_expanded(req.subdir, req.sort_mode, req.sort_reversed, req.sub_depth);
    }
    if (req.folder_mode == FolderDisplayMode::Flat) {
        return scan_directory_flat(req.subdir, req.sort_mode, req.sort_reversed, req.sub_depth);
    }
    return scan_directory(req.subdir, req.sort_mode, req.sort_reversed, req.sub_depth);
}

std::string LibraryIndex::scan_cache_prefix(const ScanRequest& req) {
    if (req.folder_mode == FolderDisplayMode::Line) return "E|";
    if (req.folder_mode == FolderDisplayMode::Flat) return "F|";
    return "C|";
}

void LibraryIndex::flush_exif_dates(bool force) {
    ExifDateCache::instance().flush(force);
}

unsigned LibraryIndex::exif_date_cache_flush_count() {
    return ExifDateCache::flush_count_;
}

} // namespace kujira
