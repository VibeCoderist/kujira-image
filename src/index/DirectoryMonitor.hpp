#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace kujira {

// Monitors configured root directories in the background and notifies listeners
// whenever files/folders/archives are added, modified, or removed.
class DirectoryMonitor {
public:
    using ChangeCallback = std::function<void()>;

    DirectoryMonitor();
    ~DirectoryMonitor();

    DirectoryMonitor(const DirectoryMonitor&) = delete;
    DirectoryMonitor& operator=(const DirectoryMonitor&) = delete;

    void start(std::vector<std::filesystem::path> roots,
               ChangeCallback on_change,
               std::chrono::milliseconds poll_interval = std::chrono::milliseconds(2500));

    void set_roots(std::vector<std::filesystem::path> roots);
    void set_extra_dir(std::filesystem::path dir);
    void trigger_now();
    void stop();

    static uint64_t compute_roots_signature(const std::vector<std::filesystem::path>& roots);

private:
    void run_loop();

    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<std::filesystem::path> roots_;
    std::filesystem::path extra_dir_;
    ChangeCallback on_change_;
    std::chrono::milliseconds interval_{2500};
    uint64_t last_signature_ = 0;
    bool running_ = false;
    bool force_check_ = false;
    std::thread worker_;
};

} // namespace kujira
