#pragma once

// File-local helpers shared by PlatformLinux.cpp and PlatformLinuxDevices.cpp.
// Inline definitions inside an anonymous namespace keep a single entity per program.

#include "core/Strings.hpp"
#include "core/Types.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <sys/wait.h>

namespace kujira::platform {

namespace fs = std::filesystem;

namespace {

inline std::atomic<bool> g_device_debug{false};
inline std::atomic<bool> g_video_debug{false};

inline fs::path home_dir() {
    if (const char* h = std::getenv("HOME"); h && *h) {
        return fs::path(h);
    }
    return fs::current_path();
}

struct PipeResult {
    int exit_code = -1;
    std::string output;
};

inline PipeResult run_pipe_command_status(const std::string& cmd) {
    PipeResult res;
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return res;
    std::array<char, 512> buf{};
    while (fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
        res.output += buf.data();
    }
    int status = pclose(pipe);
    if (status != -1 && WIFEXITED(status)) {
        res.exit_code = WEXITSTATUS(status);
    }
    res.output = trim_whitespace(res.output);
    return res;
}

inline std::optional<std::string> run_pipe_command(const std::string& cmd) {
    PipeResult res = run_pipe_command_status(cmd);
    if (res.exit_code != 0 || res.output.empty()) return std::nullopt;
    return res.output;
}

inline std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') {
            out += "'\\''";
        } else {
            out.push_back(c);
        }
    }
    out.push_back('\'');
    return out;
}

inline bool dir_has_any_media(const fs::path& dir, int max_depth = 3) {
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return false;
    int scanned = 0;
    for (auto it = fs::recursive_directory_iterator(
             dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it.depth() > max_depth) {
            it.disable_recursion_pending();
            continue;
        }
        if (++scanned > 400) break;
        std::error_code eec;
        if (it->is_regular_file(eec) && is_supported_media_extension(it->path())) {
            return true;
        }
    }
    return false;
}

// Only treat a mounted volume/partition as an auto-detected camera/SD import device
// if it contains a standard camera directory (DCIM, case-insensitive) with photos,
// preventing general external HDDs / USB drives from falsely triggering camera import.
inline std::optional<fs::path> find_standard_camera_dir(const fs::path& mount) {
    std::error_code ec;
    if (!fs::is_directory(mount, ec)) return std::nullopt;
    for (const auto& entry :
         fs::directory_iterator(mount, fs::directory_options::skip_permission_denied, ec)) {
        std::error_code eec;
        if (!entry.is_directory(eec)) continue;
        std::string name = entry.path().filename().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (name == "dcim") {
            return entry.path();
        }
    }
    return std::nullopt;
}

} // namespace

} // namespace kujira::platform