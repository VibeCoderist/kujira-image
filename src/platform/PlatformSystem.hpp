#pragma once

#include "platform/PlatformTypes.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct SDL_Window;
union SDL_Event;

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

enum class ScrollInputSource {
    Unknown,
    Touchpad,
    MouseWheel,
};

// Subscribes to platform pointer-device change notifications (X11 XInput2 on Linux).
void init_scroll_source_tracker(SDL_Window* window);

// Processes SDL_SYSWMEVENT to track whether a touchpad or mouse is currently active.
void process_scroll_source_event(const SDL_Event& e);

// Returns the currently active scroll input device class, or Unknown if unavailable.
ScrollInputSource current_scroll_source() noexcept;

} // namespace kujira::platform
