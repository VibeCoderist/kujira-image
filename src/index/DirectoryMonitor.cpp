#include "index/DirectoryMonitor.hpp"
#include "core/Types.hpp"
#include "core/Utf8.hpp"
#include "platform/Platform.hpp"

#include <algorithm>
#include <string>

namespace kujira {

namespace fs = std::filesystem;

namespace {

inline uint64_t fnv1a_mix(uint64_t h, uint64_t v) noexcept {
    h ^= v;
    h *= 1099511628211ULL;
    return h;
}

inline uint64_t fnv1a_str(uint64_t h, const std::string& s) noexcept {
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}

} // namespace

DirectoryMonitor::DirectoryMonitor() = default;

DirectoryMonitor::~DirectoryMonitor() {
    stop();
}

void DirectoryMonitor::start(std::vector<fs::path> roots,
                             ChangeCallback on_change,
                             std::chrono::milliseconds poll_interval) {
    stop();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        roots_ = std::move(roots);
        on_change_ = std::move(on_change);
        interval_ = poll_interval;
        last_signature_ = compute_roots_signature(roots_);
        running_ = true;
        force_check_ = false;
    }
    worker_ = std::thread([this]() { run_loop(); });
}

void DirectoryMonitor::set_roots(std::vector<fs::path> roots) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        roots_ = std::move(roots);
        last_signature_ = 0;
        force_check_ = true;
    }
    cv_.notify_one();
}

void DirectoryMonitor::set_extra_dir(fs::path dir) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (extra_dir_ == dir) return;
        extra_dir_ = std::move(dir);
        std::vector<fs::path> watched = roots_;
        if (!extra_dir_.empty()) watched.push_back(extra_dir_);
        last_signature_ = compute_roots_signature(watched);
    }
}

void DirectoryMonitor::trigger_now() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        force_check_ = true;
    }
    cv_.notify_one();
}

void DirectoryMonitor::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!running_) return;
        running_ = false;
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

uint64_t DirectoryMonitor::compute_roots_signature(const std::vector<fs::path>& roots) {
    std::vector<std::string> tokens;
    std::error_code ec;

    for (const auto& root : roots) {
        if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) continue;
        tokens.push_back("R:" + path_generic_utf8(root) + ":" +
                         std::to_string(platform::file_mtime_seconds(root)));

        for (const auto& entry : fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
            const fs::path p = entry.path();
            const std::string fname = path_filename_utf8(p);
            if (fname.empty() || fname[0] == '.') continue;

            std::error_code eec;
            if (entry.is_regular_file(eec)) {
                if (is_supported_media_extension(p) || is_supported_archive_extension(p)) {
                    tokens.push_back("F:" + path_generic_utf8(p) + ":" +
                                     std::to_string(platform::file_mtime_seconds(p)) + ":" +
                                     std::to_string(entry.file_size(eec)));
                }
            } else if (entry.is_directory(eec)) {
                tokens.push_back("D:" + path_generic_utf8(p) + ":" +
                                 std::to_string(platform::file_mtime_seconds(p)));
            }
        }
    }

    std::sort(tokens.begin(), tokens.end());
    uint64_t hash = 14695981039346656037ULL;
    for (const auto& t : tokens) {
        hash = fnv1a_str(hash, t);
        hash = fnv1a_mix(hash, 0xff);
    }
    return hash;
}

void DirectoryMonitor::run_loop() {
    // Back off exponentially after consecutive unchanged polls so a large library does
    // not pay a full re-stat every interval forever. A detected change or a forced check
    // (trigger_now / set_roots) resets the backoff to the base interval.
    unsigned quiet_streak = 0;
    constexpr auto kMaxPollDelay = std::chrono::milliseconds(30000);

    while (true) {
        std::vector<fs::path> roots_copy;
        ChangeCallback cb;
        uint64_t prev_sig = 0;
        bool forced = false;

        {
            std::unique_lock<std::mutex> lock(mutex_);
            const unsigned shift = std::min<unsigned>(quiet_streak, 3);
            std::chrono::milliseconds delay = interval_ * (1u << shift);
            if (delay > kMaxPollDelay) delay = kMaxPollDelay;
            cv_.wait_for(lock, delay, [this]() { return !running_ || force_check_; });
            if (!running_) return;
            forced = force_check_;
            force_check_ = false;
            roots_copy = roots_;
            if (!extra_dir_.empty()) {
                roots_copy.push_back(extra_dir_);
            }
            cb = on_change_;
            prev_sig = last_signature_;
        }

        uint64_t sig = compute_roots_signature(roots_copy);
        if (sig != prev_sig) {
            quiet_streak = 0;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                last_signature_ = sig;
            }
            if (cb) cb();
        } else if (forced) {
            quiet_streak = 0;
        } else {
            ++quiet_streak;
        }
    }
}

} // namespace kujira
