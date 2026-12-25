#pragma once

#include <atomic>
#include <mutex>

namespace kujira {

// Common lifecycle for every pool job: cancel flag, completion flag, and the
// mutex guarding the payload handed back to the UI thread. Job-specific state
// (progress counters, running flags, results) stays in the derived struct.
struct AsyncJob {
    std::atomic<bool> cancel{false};
    std::atomic<bool> finished{false};
    std::mutex mutex;
};

} // namespace kujira