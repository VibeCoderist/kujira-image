#pragma once

#include "platform/PlatformTypes.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace kujira::platform {

// Returns localized display name for a detected camera / phone / SD device.
std::string device_display_name(const MediaDevice& dev);

// Detects connected removable SD cards, USB cameras, and MTP/PTP phone mounts.
std::vector<MediaDevice> detect_camera_devices();

// Enables verbose device detection / auto-mount diagnostic logging to stderr.
void set_device_debug_logging(bool enabled);

// Enables verbose video thumbnail extraction diagnostic logging to stderr.
void set_video_debug_logging(bool enabled);

// Extracts a video frame thumbnail as tightly packed RGBA32 bytes using zero-bloat OS/system tools.
// Returns false if no thumbnail could be generated (caller renders a clean video placeholder).
bool extract_video_thumbnail(const std::filesystem::path& video_path,
                             int max_dim,
                             int& out_w,
                             int& out_h,
                             std::vector<uint8_t>& out_rgba);

// Windows Portable Devices (MTP/PTP) helpers (no-op stubs on Linux).
std::vector<MediaDevice> detect_wpd_devices();
std::vector<WpdObjectInfo> enumerate_wpd_camera_images(
    const std::string& device_id,
    const std::function<void(int found, const std::string& folder)>& on_progress,
    const std::atomic<bool>* cancel_flag,
    const std::function<void(std::vector<WpdObjectInfo>&&)>& on_batch);
bool read_wpd_thumbnail(const std::string& device_id,
                        const std::string& object_id,
                        std::vector<uint8_t>& out_bytes);
bool copy_wpd_object_to_file(const std::string& device_id,
                             const std::string& object_id,
                             const std::filesystem::path& dest_path);

} // namespace kujira::platform
