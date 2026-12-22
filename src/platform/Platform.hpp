#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

struct SDL_Window;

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

// Returns localized display name for a detected camera / phone / SD device.
std::string device_display_name(const MediaDevice& dev);

// Default user picture directories (e.g. ~/Pictures on Linux, My Pictures on Windows).
std::vector<std::filesystem::path> default_picture_dirs();

// Persistent config directory (created on demand).
std::filesystem::path config_dir();

// Persistent cache directory for thumbnails & metadata (created on demand).
std::filesystem::path cache_dir();

// Best available system sans-serif TrueType font path.
std::filesystem::path find_ui_font_path();

// Opens a native folder selection dialog. Returns std::nullopt if cancelled or unavailable.
std::optional<std::filesystem::path> pick_folder_dialog(
    const std::string& title,
    const std::filesystem::path& initial_dir = {});

// Portable modification time in seconds since Unix epoch (0 on error).
int64_t file_mtime_seconds(const std::filesystem::path& path);

// Safely moves a file to the OS Trash / Windows Recycle Bin (never permanent unlink).
bool move_to_trash(const std::filesystem::path& path);

// Opens the file's parent folder in the OS file manager (highlighting the file on Windows).
bool reveal_in_file_manager(const std::filesystem::path& path);

// Copies an image file to the OS clipboard (PNG/DIB or file drop).
bool copy_image_to_clipboard(const std::filesystem::path& path);

// Hands an image off to the OS print dialog / spooler.
bool print_image(const std::filesystem::path& path);

// Opens a file (e.g. a video) in the user's default OS application.
bool open_with_default_app(const std::filesystem::path& path);

// Opens an http(s) URL in the user's default browser.
bool open_url(const std::string& url);

// Opt-in only: queries GitHub Releases API for the latest tag (e.g. "0.3.6").
// Never called automatically; returns std::nullopt if offline or unavailable.
std::optional<std::string> fetch_latest_github_tag(const std::string& repo_slug);

// Compares dotted version strings ("0.3.5" vs "v0.3.6"): returns -1, 0, or +1.
int compare_semver(const std::string& a, const std::string& b) noexcept;

// Extracts a video frame thumbnail as tightly packed RGBA32 bytes using zero-bloat OS/system tools.
// Returns false if no thumbnail could be generated (caller renders a clean video placeholder).
bool extract_video_thumbnail(const std::filesystem::path& video_path,
                             int max_dim,
                             int& out_w,
                             int& out_h,
                             std::vector<uint8_t>& out_rgba);

// Sets an image file as the user's desktop wallpaper.
bool set_desktop_wallpaper(const std::filesystem::path& path);

// Detects the OS UI language code ("nb", "sv", "de", "fr", "es", or "en").
std::string detect_system_language();

// Registers Kujira Image in the user's OS "Open With" / Default Apps list (no admin required).
bool register_file_associations();

// Applies OS-specific frameless window polish (e.g. Windows taskbar-aware maximize & touch registration).
void configure_frameless_window(SDL_Window* window);

// Returns true if Ctrl is held (also detects Windows Precision Touchpad synthetic Ctrl-wheel pinch).
bool is_ctrl_pressed();

// Detects connected removable SD cards, USB cameras, and MTP/PTP phone mounts.
std::vector<MediaDevice> detect_camera_devices();

// Enables verbose device detection / auto-mount diagnostic logging to stderr.
void set_device_debug_logging(bool enabled);

// Enables verbose video thumbnail extraction diagnostic logging to stderr.
void set_video_debug_logging(bool enabled);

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
