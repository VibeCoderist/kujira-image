#include "core/ThreadPool.hpp"

#include <algorithm>

namespace kujira {

size_t ThreadPool::recommended_workers() noexcept {
    const unsigned hc = std::thread::hardware_concurrency();
    return std::clamp<size_t>(hc > 1 ? hc / 2 : 2, 2, 6);
}

ThreadPool::ThreadPool(size_t worker_count) {
    if (worker_count == 0) {
        worker_count = recommended_workers();
    }
    workers_.reserve(worker_count);
    for (size_t i = 0; i < worker_count; ++i) {
        workers_.emplace_back([this]() { worker_loop(); });
    }
}

ThreadPool::~ThreadPool() {
    shutdown();
}

void ThreadPool::enqueue(int priority, uint64_t generation, std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) return;
        queue_.push(Job{priority, next_seq_++, generation, std::move(task)});
    }
    cv_.notify_one();
}

uint64_t ThreadPool::bump_generation() noexcept {
    return generation_.fetch_add(1, std::memory_order_acq_rel) + 1;
}

uint64_t ThreadPool::clear_view_jobs() {
    uint64_t next_gen = generation_.fetch_add(1, std::memory_order_acq_rel) + 1;
    std::lock_guard<std::mutex> lock(mutex_);
    std::priority_queue<Job> kept;
    while (!queue_.empty()) {
        Job j = std::move(const_cast<Job&>(queue_.top()));
        queue_.pop();
        if (j.generation == 0) {
            kept.push(std::move(j));
        }
    }
    queue_ = std::move(kept);
    return next_gen;
}

size_t ThreadPool::pending_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return queue_.size();
}

void ThreadPool::shutdown() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) return;
        stopping_ = true;
        while (!queue_.empty()) queue_.pop();
    }
    cv_.notify_all();
    for (auto& w : workers_) {
        if (w.joinable()) w.join();
    }
    workers_.clear();
}

void ThreadPool::worker_loop() {
    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
            if (stopping_) return;
            job = std::move(const_cast<Job&>(queue_.top()));
            queue_.pop();
        }

        if (job.generation != 0 &&
            job.generation != generation_.load(std::memory_order_acquire)) {
            continue;
        }

        if (job.fn) {
            job.fn();
        }
    }
}

} // namespace kujira
