#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace kujira {

struct ZipEntryInfo {
    std::string name;
    uint32_t index = 0;
    uint64_t uncompressed_size = 0;
};

// Lightweight RAII wrapper around miniz for reading .cbz / .zip comic archives.
class ZipArchive {
public:
    ZipArchive() = default;
    ~ZipArchive();

    ZipArchive(const ZipArchive&) = delete;
    ZipArchive& operator=(const ZipArchive&) = delete;

    bool open(const std::filesystem::path& path);
    void close();
    bool is_open() const noexcept { return is_open_; }

    // Returns all image entries inside the archive, naturally sorted by entry path.
    std::vector<ZipEntryInfo> list_image_entries() const;

    // Extracts an entry by name into a memory buffer.
    bool extract_entry(const std::string& entry_name, std::vector<uint8_t>& out_bytes) const;

    // Convenience static helpers for one-off queries.
    static std::vector<ZipEntryInfo> list_images(const std::filesystem::path& archive_path);
    static bool extract_file(const std::filesystem::path& archive_path,
                             const std::string& entry_name,
                             std::vector<uint8_t>& out_bytes);

private:
    struct Impl;
    Impl* impl_ = nullptr;
    bool is_open_ = false;
};

} // namespace kujira
