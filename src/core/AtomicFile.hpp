#pragma once

#include <atomic>
#include <filesystem>
#include <fstream>
#include <string>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace kujira {

// Atomic text file write: writes full content to a unique sibling temp file,
// flushes, and atomically renames into place, so crashes never leave a 0-byte
// config file. The `.tmp.<pid>.<seq>` name keeps concurrent writers (or two app
// instances) from clobbering each other's temp file. No fsync: std::ofstream has
// no portable fd access; a power loss can leave a stale temp sibling behind, but
// the destination keeps either the old or the new content.
inline bool atomic_write_text_file(const std::filesystem::path& file_path,
                                   const std::string& content) {
    namespace fs = std::filesystem;
    if (file_path.empty()) return false;

    std::error_code ec;
    if (file_path.has_parent_path()) {
        fs::create_directories(file_path.parent_path(), ec);
    }

    static std::atomic<unsigned> temp_seq{0};
#ifdef _WIN32
    const unsigned pid = static_cast<unsigned>(_getpid());
#else
    const unsigned pid = static_cast<unsigned>(::getpid());
#endif

    fs::path tmp_path = file_path;
    tmp_path += ".tmp." + std::to_string(pid) + "." + std::to_string(temp_seq.fetch_add(1));

    {
        std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.flush();
        if (!out.good()) {
            out.close();
            fs::remove(tmp_path, ec);
            return false;
        }
    }

    ec.clear();
    fs::rename(tmp_path, file_path, ec);
    if (ec) {
        // Windows/Wine fallback when destination is briefly locked or replace semantics differ
        std::error_code rec;
        fs::remove(file_path, rec);
        ec.clear();
        fs::rename(tmp_path, file_path, ec);
        if (ec) {
            fs::remove(tmp_path, rec);
            return false;
        }
    }
    return true;
}

} // namespace kujira
