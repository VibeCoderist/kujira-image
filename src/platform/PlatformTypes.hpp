#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace kujira::platform {

enum class DeviceKind {
    RemovableDrive,
    UsbCameraPtp,
    UsbPhoneMtp,
};

struct MediaDevice {
    std::string id;
    std::string name; // Volume label or WPD friendly name
    std::filesystem::path mount_path; // Filesystem root/DCIM (empty for Windows WPD devices)
    std::string wpd_device_id;        // Non-empty for Windows Portable Devices (MTP/PTP)
    bool is_mtp = false;
    DeviceKind kind = DeviceKind::RemovableDrive;

    bool is_wpd() const noexcept { return !wpd_device_id.empty(); }
};

struct WpdObjectInfo {
    std::string object_id;
    std::string filename;
    uint64_t file_size = 0;
    int64_t date_taken = 0;
};

} // namespace kujira::platform
