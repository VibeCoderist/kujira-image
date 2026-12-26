#pragma once

#include "platform/PlatformTypes.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct SDL_Window;

namespace kujira::platform {

// Default user picture directories (e.g. ~/Pictures on Linux, My Pictures on Windows).
std::vector<std::filesystem::path> default_picture_dirs();

// Persistent config directory (created on demand).
std::filesystem::path config_dir();

// Persistent cache directory for thumbnails & metadata (created on demand).
std::filesystem::path cache_dir();

// Best available system sans-serif TrueType font path.
std::filesystem::path find_ui_font_path();

// Portable modification time in seconds since Unix epoch (0 on error).
int64_t file_mtime_seconds(const std::filesystem::path& path);

// Detects the OS UI language code ("nb", "sv", "de", "fr", "es", or "en").
std::string detect_system_language();

// Applies OS-specific frameless window polish (e.g. Windows taskbar-aware maximize & touch registration).
void configure_frameless_window(SDL_Window* window);

// Returns true if Ctrl is held (also detects Windows Precision Touchpad synthetic Ctrl-wheel pinch).
bool is_ctrl_pressed();

} // namespace kujira::platform
