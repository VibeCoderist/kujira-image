#pragma once

#include "platform/PlatformTypes.hpp"

#include <filesystem>
#include <optional>
#include <string>

namespace kujira::platform {

// Opens a native folder selection dialog. Returns std::nullopt if cancelled or unavailable.
std::optional<std::filesystem::path> pick_folder_dialog(
    const std::string& title,
    const std::filesystem::path& initial_dir = {});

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

// Sets an image file as the user's desktop wallpaper.
bool set_desktop_wallpaper(const std::filesystem::path& path);

// Registers Kujira Image in the user's OS "Open With" / Default Apps list (no admin required).
bool register_file_associations();

// Opt-in only: queries GitHub Releases API for the latest tag (e.g. "0.3.6").
// Never called automatically; returns std::nullopt if offline or unavailable.
std::optional<std::string> fetch_latest_github_tag(const std::string& repo_slug);

// Compares dotted version strings ("0.3.5" vs "v0.3.6"): returns -1, 0, or +1.
int compare_semver(const std::string& a, const std::string& b) noexcept;

} // namespace kujira::platform
