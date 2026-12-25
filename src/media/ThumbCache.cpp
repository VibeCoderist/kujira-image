#include "media/ThumbCache.hpp"
#include "core/Strings.hpp"
#include "core/Utf8.hpp"

#include <SDL2/SDL_image.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iomanip>
#include <sstream>

namespace kujira {

namespace fs = std::filesystem;

namespace {

uint64_t fnv1a_64(const std::string& data) noexcept {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : data) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

} // namespace

ThumbCache::ThumbCache(fs::path cache_root, size_t max_gpu_textures, size_t worker_threads)
    : thumbs_dir_(std::move(cache_root) / "thumbs"),
      max_gpu_textures_(std::max<size_t>(16, max_gpu_textures)),
      pool_(worker_threads) {
    std::error_code ec;
    fs::create_directories(thumbs_dir_, ec);

    // Keep on-disk thumbnail cache bounded asynchronously at startup (low priority, gen 0).
    fs::path dir = thumbs_dir_;
    pool_.enqueue(-100, 0, [dir]() {
        (void)ThumbCache::prune_disk_cache(dir);
    });
}

size_t ThumbCache::prune_disk_cache(const fs::path& thumbs_dir,
                                    size_t max_bytes,
                                    size_t max_files) {
    std::error_code ec;
    if (!fs::is_directory(thumbs_dir, ec)) return 0;

    struct CachedFile {
        fs::path path;
        uint64_t size = 0;
        fs::file_time_type mtime{};
    };
    std::vector<CachedFile> files;
    uint64_t total_bytes = 0;

    for (const auto& entry :
         fs::directory_iterator(thumbs_dir, fs::directory_options::skip_permission_denied, ec)) {
        std::error_code eec;
        if (!entry.is_regular_file(eec)) continue;
        // Clean up abandoned temporary files from interrupted writes. A live worker may
        // be about to rename its fresh .tmp.jpg into place, so only prune stale ones.
        const std::string name = path_filename_utf8(entry.path());
        if (name.size() > 8 && name.rfind(".tmp.jpg") == name.size() - 8) {
            auto mt = entry.last_write_time(eec);
            if (!eec &&
                fs::file_time_type::clock::now() - mt < std::chrono::seconds(30)) {
                continue;
            }
            fs::remove(entry.path(), eec);
            continue;
        }
        uint64_t sz = entry.file_size(eec);
        if (eec) sz = 0;
        auto mt = entry.last_write_time(eec);
        total_bytes += sz;
        files.push_back(CachedFile{entry.path(), sz, mt});
    }

    if (files.size() <= max_files && total_bytes <= max_bytes) {
        return 0;
    }

    // Sort oldest first so we evict the least-recently-written thumbnails first
    std::sort(files.begin(), files.end(), [](const CachedFile& a, const CachedFile& b) {
        return a.mtime < b.mtime;
    });

    size_t removed = 0;
    size_t remaining = files.size();
    for (const auto& f : files) {
        if (remaining <= max_files && total_bytes <= max_bytes) break;
        std::error_code rec;
        fs::remove(f.path, rec);
        if (!rec) {
            ++removed;
            --remaining;
            total_bytes = (total_bytes >= f.size) ? (total_bytes - f.size) : 0;
        }
    }
    return removed;
}

ThumbCache::~ThumbCache() {
    pool_.shutdown();
    clear_gpu();
}

std::string ThumbCache::compute_disk_key(const MediaKey& key) {
    std::ostringstream oss;
    oss << key.unique_id() << "#" << key.mtime << "#" << key.file_size << "#" << kThumbMaxDim;
    uint64_t h = fnv1a_64(oss.str());
    std::ostringstream hex;
    hex << std::hex << std::setfill('0') << std::setw(16) << h;
    return hex.str();
}

fs::path ThumbCache::disk_thumb_path(const MediaKey& key) const {
    return thumbs_dir_ / (compute_disk_key(key) + ".jpg");
}

bool ThumbCache::has_disk_thumb(const MediaKey& key) const {
    std::error_code ec;
    return fs::exists(disk_thumb_path(key), ec);
}

SurfacePtr ThumbCache::load_or_build_thumb_surface(const MediaKey& key, bool save_to_disk) {
    const fs::path cached_path = disk_thumb_path(key);
    std::error_code ec;
    if (fs::exists(cached_path, ec)) {
        const std::string utf8_path = path_to_utf8(cached_path);
        SurfacePtr disk_surf(IMG_Load(utf8_path.c_str()));
        if (disk_surf) {
            return image_ops::to_rgba32(disk_surf.get());
        }
    }

    SurfacePtr full = image_ops::load_media_surface(key);
    if (!full) return nullptr;

    SurfacePtr thumb = image_ops::downscale_box(full.get(), kThumbMaxDim);
    if (!thumb) return nullptr;

    if (save_to_disk) {
        // Write to a temporary path then rename atomically so partial writes are never read
        fs::path tmp = cached_path;
        tmp += ".tmp.jpg";
        if (image_ops::save_surface(thumb.get(), tmp, 85)) {
            fs::rename(tmp, cached_path, ec);
            if (ec) {
                fs::remove(tmp, ec);
            }
        }
    }
    return thumb;
}

ThumbTexture ThumbCache::peek_texture(const MediaKey& key) {
    const std::string id = key.unique_id();
    if (auto it = lru_map_.find(id); it != lru_map_.end()) {
        lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
        return it->second->tex;
    }
    return {};
}

ThumbTexture ThumbCache::request_cached_only(const MediaKey& key, int priority) {
    const std::string id = key.unique_id();
    if (auto it = lru_map_.find(id); it != lru_map_.end()) {
        lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
        return it->second->tex;
    }

    const fs::path cached_path = disk_thumb_path(key);
    std::error_code ec;
    if (!fs::exists(cached_path, ec)) {
        return {};
    }

    const std::string fkey = id + "#" + std::to_string(key.mtime) + "#" + std::to_string(key.file_size);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // Cap only active viewport jobs (never let background pre-thumb jobs block cached thumbs!)
        if (in_flight_.size() > 160 || in_flight_.count(id) || failed_.count(fkey)) {
            return {};
        }
        in_flight_.insert(id);
    }

    const uint64_t gen = pool_.current_generation();
    pool_.enqueue(priority, gen, [this, cached_path, id]() {
        const std::string utf8_path = path_to_utf8(cached_path);
        SurfacePtr disk_surf(IMG_Load(utf8_path.c_str()));
        SurfacePtr surf = disk_surf ? image_ops::to_rgba32(disk_surf.get()) : nullptr;

        std::lock_guard<std::mutex> lock(mutex_);
        in_flight_.erase(id);
        if (surf) {
            ready_uploads_.push_back(ReadySurface{id, std::move(surf)});
        }
    });

    return {};
}

ThumbTexture ThumbCache::request_texture(const MediaKey& key, int priority) {
    const std::string id = key.unique_id();

    if (auto it = lru_map_.find(id); it != lru_map_.end()) {
        lru_list_.splice(lru_list_.begin(), lru_list_, it->second);
        return it->second->tex;
    }

    const bool is_mtp = key.is_wpd_object() || is_mtp_mount_path(id);

    // For single-channel USB MTP devices, allow only 1 active MTP read at a time so
    // worker threads never pile up blocked on USB I/O. Low-priority MTP requests drop
    // immediately; viewport requests reserve the slot atomically below so two concurrent
    // requests can never both slip through.
    if (is_mtp && priority < 150) {
        return {};
    }

    const std::string fkey = id + "#" + std::to_string(key.mtime) + "#" + std::to_string(key.file_size);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        // Don't flood with off-screen lookahead (use in_flight_ so background pre-thumbs never starve it!)
        if (priority < 150 && in_flight_.size() > 128) {
            return {};
        }
        if (in_flight_.count(id) || failed_.count(fkey)) {
            return {};
        }
        in_flight_.insert(id);
    }

    std::shared_ptr<void> mtp_guard;
    if (is_mtp) {
        int prev = mtp_in_flight_.load(std::memory_order_acquire);
        if (prev >= 1 ||
            !mtp_in_flight_.compare_exchange_strong(prev, prev + 1,
                                                    std::memory_order_acq_rel,
                                                    std::memory_order_acquire)) {
            return {}; // the single MTP channel is already busy
        }
        mtp_guard = std::shared_ptr<void>(nullptr, [this](void*) {
            mtp_in_flight_.fetch_sub(1, std::memory_order_acq_rel);
        });
    }

    const uint64_t gen = pool_.current_generation();
    pool_.enqueue(priority, gen, [this, key, id, fkey, mtp_guard = std::move(mtp_guard)]() {
        SurfacePtr surf = load_or_build_thumb_surface(key, true);
        // Only record a negative cache entry if the source file actually exists (avoid permanently
        // blacklisting temporarily trashed / moved files that may later be restored!).
        bool file_still_present = true;
        if (!surf && !key.is_archive_member() && !key.is_wpd_object()) {
            std::error_code ec;
            file_still_present = fs::exists(key.file_path, ec);
        }
        std::lock_guard<std::mutex> lock(mutex_);
        in_flight_.erase(id);
        if (surf) {
            ready_uploads_.push_back(ReadySurface{id, std::move(surf)});
        } else if (file_still_present) {
            failed_.insert(fkey);
        }
    });

    return {};
}

void ThumbCache::queue_background_prethumb(const std::vector<MediaKey>& keys) {
    for (const auto& key : keys) {
        if (has_disk_thumb(key)) continue;
        // Generation 0 = background job (not cancelled by viewport scrolling)
        pool_.enqueue(-50, 0, [this, key]() {
            if (has_disk_thumb(key)) return;
            (void)load_or_build_thumb_surface(key, true);
        });
    }
}

int ThumbCache::pump_uploads(SDL_Renderer* renderer, double time_budget_ms) {
    if (!renderer) return 0;

    using clock = std::chrono::steady_clock;
    const auto start = clock::now();
    int uploaded = 0;

    while (true) {
        ReadySurface item;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (ready_uploads_.empty()) break;
            item = std::move(ready_uploads_.front());
            ready_uploads_.pop_front();
        }

        if (!item.surface) continue;
        if (lru_map_.count(item.id)) continue;

        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer, item.surface.get());
        if (tex) {
            SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
            lru_list_.push_front(LruEntry{
                item.id,
                ThumbTexture{tex, item.surface->w, item.surface->h},
            });
            lru_map_[item.id] = lru_list_.begin();
            evict_if_needed();
            ++uploaded;
        }

        double elapsed_ms =
            std::chrono::duration<double, std::milli>(clock::now() - start).count();
        if (elapsed_ms >= time_budget_ms) {
            break;
        }
    }

    return uploaded;
}

void ThumbCache::cancel_pending_view_jobs() {
    pool_.clear_view_jobs();
    std::lock_guard<std::mutex> lock(mutex_);
    in_flight_.clear();
    ready_uploads_.clear();
}

void ThumbCache::clear_gpu() {
    for (auto& entry : lru_list_) {
        if (entry.tex.texture) {
            SDL_DestroyTexture(entry.tex.texture);
            entry.tex.texture = nullptr;
        }
    }
    lru_list_.clear();
    lru_map_.clear();
    std::lock_guard<std::mutex> lock(mutex_);
    in_flight_.clear();
    failed_.clear();
    ready_uploads_.clear();
}

void ThumbCache::invalidate(const MediaKey& key) {
    const std::string id = key.unique_id();
    if (auto it = lru_map_.find(id); it != lru_map_.end()) {
        if (it->second->tex.texture) {
            SDL_DestroyTexture(it->second->tex.texture);
        }
        lru_list_.erase(it->second);
        lru_map_.erase(it);
    }

    std::error_code ec;
    fs::remove(disk_thumb_path(key), ec);

    std::lock_guard<std::mutex> lock(mutex_);
    const std::string prefix = id + "#";
    for (auto it = failed_.begin(); it != failed_.end();) {
        if (*it == id || it->rfind(prefix, 0) == 0) {
            it = failed_.erase(it);
        } else {
            ++it;
        }
    }
}

void ThumbCache::clear_failed() {
    std::lock_guard<std::mutex> lock(mutex_);
    failed_.clear();
}

size_t ThumbCache::pending_upload_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return ready_uploads_.size();
}

bool ThumbCache::has_active_work() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return !ready_uploads_.empty() || !in_flight_.empty();
}

void ThumbCache::evict_if_needed() {
    while (lru_list_.size() > max_gpu_textures_) {
        auto& oldest = lru_list_.back();
        if (oldest.tex.texture) {
            SDL_DestroyTexture(oldest.tex.texture);
        }
        lru_map_.erase(oldest.id);
        lru_list_.pop_back();
    }
}

} // namespace kujira
