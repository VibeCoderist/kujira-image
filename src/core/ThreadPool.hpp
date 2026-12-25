#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace kujira {

// Priority thread pool supporting generation-based cancellation for stale scroll jobs.
class ThreadPool {
public:
    explicit ThreadPool(size_t worker_count = 0);

    // Hardware-derived worker-count policy shared by every pool in the app
    // (App's background pool, ThumbCache's decode pool): half the logical
    // cores, clamped to [2, 6]. Pools constructed with 0 use it.
    static size_t recommended_workers() noexcept;
    ~ThreadPool();

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    // Higher priority runs first. Jobs with a non-zero generation that no longer
    // matches current_generation() are skipped automatically before execution.
    void enqueue(int priority, uint64_t generation, std::function<void()> task);

    // Bump generation to cancel queued jobs tied to older scroll/view generations.
    uint64_t bump_generation() noexcept;

    // Bumps generation and immediately purges all queued view jobs (generation != 0).
    uint64_t clear_view_jobs();
    uint64_t current_generation() const noexcept {
        return generation_.load(std::memory_order_acquire);
    }

    size_t pending_count() const;
    void shutdown();

private:
    struct Job {
        int priority = 0;
        uint64_t seq = 0;
        uint64_t generation = 0;
        std::function<void()> fn;

        bool operator<(const Job& other) const noexcept {
            if (priority != other.priority) return priority < other.priority;
            return seq > other.seq; // FIFO within same priority
        }
    };

    void worker_loop();

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::priority_queue<Job> queue_;
    std::vector<std::thread> workers_;
    uint64_t next_seq_ = 0;
    std::atomic<uint64_t> generation_{1};
    bool stopping_ = false;
};

} // namespace kujira
