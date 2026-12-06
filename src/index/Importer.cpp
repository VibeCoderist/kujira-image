#include "index/Importer.hpp"
#include "core/NaturalSort.hpp"
#include "media/Exif.hpp"
#include "platform/Platform.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace kujira {

namespace fs = std::filesystem;

namespace {

std::string lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string make_sig(const std::string& filename, uint64_t size) {
    return lower_str(filename) + "#" + std::to_string(size);
}

bool is_slow_mtp_path(const fs::path& p) {
    const std::string s = path_generic_utf8(p);
    return s.find("/gvfs/mtp:") != std::string::npos ||
           s.find("/gvfs/gphoto2:") != std::string::npos ||
           s.find("/gvfs/afc:") != std::string::npos ||
           s.find("/kujira-mtp/") != std::string::npos;
}

// Case-insensitive lookup for a direct child directory (e.g. "DCIM", "Camera").
std::optional<fs::path> find_child_dir_ci(const fs::path& parent, const std::string& target_lower) {
    std::error_code ec;
    fs::directory_iterator it(parent, fs::directory_options::skip_permission_denied, ec);
    if (ec) return std::nullopt;
    for (; it != fs::directory_iterator(); ) {
        std::error_code eec;
        if (it->is_directory(eec) && !eec) {
            if (lower_str(path_filename_utf8(it->path())) == target_lower) {
                return it->path();
            }
        }
        std::error_code inc_ec;
        it.increment(inc_ec);
        if (inc_ec) break;
    }
    return std::nullopt;
}

// Resilient iterative stack walk for destination signature indexing.
std::unordered_set<std::string> build_dest_signatures(const fs::path& dest_root,
                                                      const std::atomic<bool>* cancel_flag) {
    std::unordered_set<std::string> sigs;
    std::error_code ec;
    if (dest_root.empty() || !fs::exists(dest_root, ec) || !fs::is_directory(dest_root, ec)) {
        return sigs;
    }

    struct StackItem {
        fs::path dir;
        int depth;
    };
    std::vector<StackItem> stack;
    stack.push_back(StackItem{dest_root, 0});

    while (!stack.empty()) {
        if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) break;
        auto cur = std::move(stack.back());
        stack.pop_back();

        std::error_code dec;
        fs::directory_iterator it(cur.dir, fs::directory_options::skip_permission_denied, dec);
        if (dec) continue;

        for (; it != fs::directory_iterator(); ) {
            if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) break;
            std::error_code eec;
            const fs::path p = it->path();
            const std::string fname = path_filename_utf8(p);
            if (!fname.empty() && fname[0] != '.') {
                if (it->is_regular_file(eec) && !eec) {
                    if (is_supported_media_extension(p)) {
                        uint64_t fsz = it->file_size(eec);
                        if (!eec) sigs.insert(make_sig(fname, fsz));
                    }
                } else {
                    eec.clear();
                    if (cur.depth < 4 && it->is_directory(eec) && !eec) {
                        stack.push_back(StackItem{p, cur.depth + 1});
                    }
                }
            }
            std::error_code inc_ec;
            it.increment(inc_ec);
            if (inc_ec) break;
        }
    }
    return sigs;
}

fs::path unique_dest_file(const fs::path& dir, const std::string& filename) {
    std::error_code ec;
    fs::path candidate = dir / utf8_to_path(filename);
    if (!fs::exists(candidate, ec)) return candidate;

    fs::path fn = utf8_to_path(filename);
    std::string stem = path_stem_utf8(fn);
    std::string ext = path_to_utf8(fn.extension());
    int n = 2;
    while (fs::exists(candidate, ec)) {
        candidate = dir / utf8_to_path(stem + "_" + std::to_string(n++) + ext);
    }
    return candidate;
}

} // namespace

const char* Importer::naming_label(ImportNaming naming) noexcept {
    switch (naming) {
        case ImportNaming::Flat:         return "Direct (no subfolder)";
        case ImportNaming::YearMonthDay: return "YYYY-MM-DD";
        case ImportNaming::YearMonth:    return "YYYY-MM";
        case ImportNaming::YearSlashYMD: return "YYYY/YYYY-MM-DD";
    }
    return "YYYY-MM-DD";
}

std::vector<fs::path> Importer::resolve_camera_roots(const fs::path& source_dir) {
    std::vector<fs::path> roots;
    std::error_code ec;
    if (source_dir.empty() || !fs::exists(source_dir, ec) || !fs::is_directory(source_dir, ec)) {
        return roots;
    }

    // 1. Direct DCIM/Camera or DCIM under source_dir (e.g. SD card or mounted storage root)
    if (auto dcim = find_child_dir_ci(source_dir, "dcim")) {
        if (auto cam = find_child_dir_ci(*dcim, "camera")) {
            roots.push_back(*cam);
        } else {
            roots.push_back(*dcim);
        }
        return roots;
    }

    // 2. Android / MTP phone root has storage subfolders ("Internal shared storage", "SD card", etc.)
    //    Look strictly inside each storage's DCIM/Camera (or DCIM) instead of crawling the whole phone.
    fs::directory_iterator it(source_dir, fs::directory_options::skip_permission_denied, ec);
    if (!ec) {
        for (; it != fs::directory_iterator(); ) {
            std::error_code eec;
            if (it->is_directory(eec) && !eec) {
                const fs::path storage = it->path();
                const std::string sname = path_filename_utf8(storage);
                if (!sname.empty() && sname[0] != '.') {
                    if (auto dcim = find_child_dir_ci(storage, "dcim")) {
                        if (auto cam = find_child_dir_ci(*dcim, "camera")) {
                            roots.push_back(*cam);
                        } else {
                            roots.push_back(*dcim);
                        }
                    }
                }
            }
            std::error_code inc_ec;
            it.increment(inc_ec);
            if (inc_ec) break;
        }
    }

    if (!roots.empty()) {
        return roots;
    }

    // 3. Fallback: user manually selected a specific folder (e.g. DCIM/Camera itself or ./pics)
    roots.push_back(source_dir);
    return roots;
}

std::vector<GalleryItem> Importer::scan_source(const fs::path& source_dir,
                                               const fs::path& dest_root,
                                               const ScanProgressCallback& on_scan_progress,
                                               const std::atomic<bool>* cancel_flag,
                                               const BatchCallback& on_batch) {
    std::vector<GalleryItem> out;
    std::error_code ec;
    if (source_dir.empty() || !fs::exists(source_dir, ec) || !fs::is_directory(source_dir, ec)) {
        return out;
    }

    const bool fast_mtp = is_slow_mtp_path(source_dir);
    const auto existing = build_dest_signatures(dest_root, cancel_flag);
    const auto camera_roots = resolve_camera_roots(source_dir);

    struct StackItem {
        fs::path dir;
        int depth;
    };
    std::vector<StackItem> stack;
    for (auto rit = camera_roots.rbegin(); rit != camera_roots.rend(); ++rit) {
        stack.push_back(StackItem{*rit, 0});
    }

    std::vector<GalleryItem> pending_batch;
    bool sent_first_batch = false;

    auto flush_batch = [&]() {
        if (pending_batch.empty()) return;
        if (on_batch) {
            std::vector<GalleryItem> copy = pending_batch;
            on_batch(std::move(copy));
        }
        pending_batch.clear();
    };

    while (!stack.empty()) {
        if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) break;
        auto cur = std::move(stack.back());
        stack.pop_back();

        std::string cur_label = path_filename_utf8(cur.dir);
        if (on_scan_progress) {
            on_scan_progress(static_cast<int>(out.size()), cur_label);
        }

        std::error_code dec;
        fs::directory_iterator it(cur.dir, fs::directory_options::skip_permission_denied, dec);
        if (dec) continue;

        struct RawFileEntry {
            fs::path path;
            std::string name;
            uint64_t size = 0;
            int64_t mtime = 0;
        };
        std::vector<RawFileEntry> dir_files;
        std::vector<fs::path> subdirs;

        for (; it != fs::directory_iterator(); ) {
            if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) break;

            std::error_code eec;
            const fs::path p = it->path();
            const std::string fname = path_filename_utf8(p);

            if (!fname.empty() && fname[0] != '.') {
                bool is_file = it->is_regular_file(eec);
                if (!eec && is_file) {
                    if (is_supported_media_extension(p)) {
                        RawFileEntry rf;
                        rf.path = p;
                        rf.name = fname;
                        if (!fast_mtp) {
                            std::error_code fec;
                            rf.size = it->file_size(fec);
                            rf.mtime = platform::file_mtime_seconds(p);
                        }
                        dir_files.push_back(std::move(rf));
                    }
                } else {
                    eec.clear();
                    bool is_dir = it->is_directory(eec);
                    if (!eec && is_dir && cur.depth < 2 && lower_str(fname) != "thumbnails") {
                        subdirs.push_back(p);
                    }
                }
            }

            std::error_code inc_ec;
            it.increment(inc_ec);
            if (inc_ec) break;
        }

        // Order subdirs ascending so LIFO stack visits the newest folder (e.g. 102CANON > 100CANON) first
        std::sort(subdirs.begin(), subdirs.end(), [](const fs::path& a, const fs::path& b) {
            return natural_less(path_filename_utf8(a), path_filename_utf8(b));
        });
        for (auto& sd : subdirs) {
            stack.push_back(StackItem{std::move(sd), cur.depth + 1});
        }

        // Order files newest-first before stat/EXIF & streaming!
        // On fast local/SD storage: sort strictly by mtime descending;
        // On slow MTP: sort reverse-naturally by filename (PXL_20261204 / IMG_9999 first)
        // so today's latest shots stream into the gallery immediately without 2500 upfront stats!
        if (!fast_mtp) {
            std::sort(dir_files.begin(), dir_files.end(),
                      [](const RawFileEntry& a, const RawFileEntry& b) {
                          if (a.mtime != b.mtime) return a.mtime > b.mtime;
                          return natural_compare(b.name, a.name) < 0;
                      });
        } else {
            std::sort(dir_files.begin(), dir_files.end(),
                      [](const RawFileEntry& a, const RawFileEntry& b) {
                          return natural_compare(b.name, a.name) < 0;
                      });
        }

        for (auto& rf : dir_files) {
            if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) break;

            GalleryItem item;
            item.kind = is_supported_video_extension(rf.path) ? ItemKind::Video : ItemKind::Image;
            item.name = rf.name;
            item.path = rf.path;
            item.mtime = fast_mtp ? platform::file_mtime_seconds(rf.path) : rf.mtime;
            item.date_taken = item.mtime;

            if (!fast_mtp) {
                std::string ext = lower_str(path_to_utf8(rf.path.extension()));
                if (ext == ".jpg" || ext == ".jpeg") {
                    ExifInfo ex = read_jpeg_exif(rf.path);
                    if (ex.date_taken_epoch > 0) item.date_taken = ex.date_taken_epoch;
                }
                item.file_size = rf.size;
            } else {
                std::error_code fec;
                item.file_size = fs::file_size(rf.path, fec);
                if (fec) item.file_size = 0;
            }

            item.item_count = 1;
            item.already_imported = (existing.count(make_sig(rf.name, item.file_size)) > 0);
            item.previews.push_back(MediaKey{rf.path, {}, item.mtime, item.file_size});

            out.push_back(item);
            pending_batch.push_back(std::move(item));

            const size_t batch_threshold = sent_first_batch ? 32 : 3;
            if (pending_batch.size() >= batch_threshold) {
                sent_first_batch = true;
                flush_batch();
                if (on_scan_progress) {
                    on_scan_progress(static_cast<int>(out.size()), cur_label);
                }
            }
        }
    }

    flush_batch();

    std::sort(out.begin(), out.end(), [](const GalleryItem& a, const GalleryItem& b) {
        int64_t da = a.date_taken > 0 ? a.date_taken : a.mtime;
        int64_t db = b.date_taken > 0 ? b.date_taken : b.mtime;
        if (da != db) return da > db;
        return natural_less(a.name, b.name);
    });
    return out;
}

std::vector<GalleryItem> Importer::scan_wpd_device(const std::string& wpd_device_id,
                                                   const fs::path& dest_root,
                                                   const ScanProgressCallback& on_scan_progress,
                                                   const std::atomic<bool>* cancel_flag,
                                                   const BatchCallback& on_batch) {
    std::vector<GalleryItem> out;
    if (wpd_device_id.empty()) return out;

    const auto existing = build_dest_signatures(dest_root, cancel_flag);

    auto convert = [&](const platform::WpdObjectInfo& obj) {
        GalleryItem item;
        item.kind = is_supported_video_name(obj.filename) ? ItemKind::Video : ItemKind::Image;
        item.name = obj.filename;
        item.path = utf8_to_path("wpd://" + wpd_device_id + "/" + obj.object_id + "/" + obj.filename);
        item.mtime = obj.date_taken;
        item.date_taken = obj.date_taken;
        item.file_size = obj.file_size;
        item.item_count = 1;
        item.already_imported = (existing.count(make_sig(obj.filename, obj.file_size)) > 0);

        MediaKey mk;
        mk.file_path = item.path;
        mk.wpd_device_id = wpd_device_id;
        mk.wpd_object_id = obj.object_id;
        mk.mtime = obj.date_taken;
        mk.file_size = obj.file_size;
        item.previews.push_back(std::move(mk));
        return item;
    };

    auto objs = platform::enumerate_wpd_camera_images(
        wpd_device_id, on_scan_progress, cancel_flag,
        [&](std::vector<platform::WpdObjectInfo>&& wbatch) {
            if (!on_batch) return;
            std::vector<GalleryItem> gbatch;
            gbatch.reserve(wbatch.size());
            for (const auto& o : wbatch) gbatch.push_back(convert(o));
            on_batch(std::move(gbatch));
        });

    out.reserve(objs.size());
    for (const auto& o : objs) out.push_back(convert(o));

    std::sort(out.begin(), out.end(), [](const GalleryItem& a, const GalleryItem& b) {
        int64_t da = a.date_taken > 0 ? a.date_taken : a.mtime;
        int64_t db = b.date_taken > 0 ? b.date_taken : b.mtime;
        if (da != db) return da > db;
        return natural_less(a.name, b.name);
    });
    return out;
}

fs::path Importer::target_directory_for(const GalleryItem& item,
                                        const fs::path& dest_root,
                                        ImportNaming naming) {
    if (naming == ImportNaming::Flat) return dest_root;
    int64_t epoch = item.date_taken > 0 ? item.date_taken : item.mtime;
    std::string sub = format_import_subfolder(epoch, naming);
    if (sub.empty()) return dest_root;
    return dest_root / fs::path(sub);
}

ImportResult Importer::run_import(const std::vector<GalleryItem>& items,
                                  const std::vector<bool>& selected,
                                  const fs::path& dest_root,
                                  ImportNaming naming,
                                  const ProgressCallback& on_progress,
                                  const std::atomic<bool>* cancel_flag) {
    ImportResult result;
    int total = 0;
    for (size_t i = 0; i < items.size() && i < selected.size(); ++i) {
        if (selected[i]) ++total;
    }
    if (total == 0) return result;

    int done = 0;
    for (size_t i = 0; i < items.size() && i < selected.size(); ++i) {
        if (!selected[i]) continue;
        if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) break;

        const auto& item = items[i];
        fs::path target_dir = target_directory_for(item, dest_root, naming);
        std::error_code ec;
        fs::create_directories(target_dir, ec);
        if (ec) {
            ++result.failed_count;
        } else {
            fs::path dst = unique_dest_file(target_dir, item.name);
            bool copied = false;
            if (!item.previews.empty() && item.previews[0].is_wpd_object()) {
                copied = platform::copy_wpd_object_to_file(
                    item.previews[0].wpd_device_id, item.previews[0].wpd_object_id, dst);
            } else {
                fs::copy_file(item.path, dst, fs::copy_options::none, ec);
                copied = !ec;
            }
            if (!copied) {
                ++result.failed_count;
            } else {
                ++result.imported_count;
                result.last_dest_dir = target_dir;
            }
        }
        ++done;
        if (on_progress) on_progress(done, total);
    }

    return result;
}

} // namespace kujira
