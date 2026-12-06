#pragma once

#include "core/ThreadPool.hpp"
#include "core/Types.hpp"
#include "media/ImageOps.hpp"

#include <SDL2/SDL.h>

#include <deque>
#include <filesystem>
#include <list>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kujira {

struct ThumbTexture {
    SDL_Texture* texture = nullptr;
    int width = 0;
    int height = 0;
};

// Async thumbnail pipeline with:
//  - Persistent disk cache (~/.cache/kujira/thumbs or %LOCALAPPDATA%\KujiraImage\cache\thumbs)
//  - Background pre-thumbnailing for monitored directories
//  - Main-thread budgeted GPU texture uploads (no frame drops while scrolling)
//  - Bounded LRU GPU texture cache
class ThumbCache {
public:
    static constexpr int kThumbMaxDim = 384;

    ThumbCache(std::filesystem::path cache_root,
               size_t max_gpu_textures = 420,
               size_t worker_threads = 0);
    ~ThumbCache();

    ThumbCache(const ThumbCache&) = delete;
    ThumbCache& operator=(const ThumbCache&) = delete;

    // Look up a GPU thumbnail texture. If not yet resident, queues an async decode job
    // with the given priority (higher = sooner) and returns {nullptr, 0, 0}.
    ThumbTexture request_texture(const MediaKey& key, int priority = 100);

    // Non-queueing lookup: returns resident GPU texture if cached, without starting any decode job.
    ThumbTexture peek_texture(const MediaKey& key);

    // Fast-scroll lookup: returns resident GPU texture immediately, or queues a fast decode ONLY
    // if a pre-generated thumbnail already exists on disk (never reads full-res photos or USB/MTP).
    ThumbTexture request_cached_only(const MediaKey& key, int priority = 200);

    // Pre-generate thumbnails on disk in the background (low priority, no GPU upload).
    void queue_background_prethumb(const std::vector<MediaKey>& keys);

    // Uploads ready CPU surfaces to SDL_Texture on the main thread within time_budget_ms.
    // Returns number of textures uploaded this frame.
    int pump_uploads(SDL_Renderer* renderer, double time_budget_ms = 4.5);

    // Bump decode generation when navigating to a new folder so stale view jobs skip quickly.
    void cancel_pending_view_jobs();

    // Evicts and destroys all GPU textures (e.g. on renderer reset or shutdown).
    void clear_gpu();

    // Invalidates a specific item in GPU & disk cache (e.g. after overwriting a photo).
    void invalidate(const MediaKey& key);

    // Clears cached decode failures so restored or modified files retry thumbnail generation.
    void clear_failed();

    // Exposes cache key hashing, disk path & cache pruning for tests.
    static std::string compute_disk_key(const MediaKey& key);
    std::filesystem::path disk_thumb_path(const MediaKey& key) const;
    static size_t prune_disk_cache(const std::filesystem::path& thumbs_dir,
                                   size_t max_bytes = 250ULL * 1024ULL * 1024ULL,
                                   size_t max_files = 8000);

    size_t gpu_cached_count() const noexcept { return lru_map_.size(); }
    size_t pending_upload_count() const;
    bool has_active_work() const;

private:
    struct LruEntry {
        std::string id;
        ThumbTexture tex;
    };

    struct ReadySurface {
        std::string id;
        SurfacePtr surface;
    };

    void evict_if_needed();
    bool has_disk_thumb(const MediaKey& key) const;
    SurfacePtr load_or_build_thumb_surface(const MediaKey& key, bool save_to_disk);

    std::filesystem::path thumbs_dir_;
    size_t max_gpu_textures_ = 420;

    // Main-thread GPU LRU cache (most-recent at front)
    std::list<LruEntry> lru_list_;
    std::unordered_map<std::string, std::list<LruEntry>::iterator> lru_map_;

    // Shared between workers and main thread
    mutable std::mutex mutex_;
    std::unordered_set<std::string> in_flight_;
    std::unordered_set<std::string> failed_;
    std::deque<ReadySurface> ready_uploads_;
    std::atomic<int> mtp_in_flight_{0};

    // Declared LAST so workers always join before mutex_/in_flight_/ready_uploads_ destroy!
    ThreadPool pool_;
};

} // namespace kujira
