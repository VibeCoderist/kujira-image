#pragma once

#include <filesystem>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace kujira {

// Persistent set of favorite photo paths stored alongside settings.ini.
class Favorites {
public:
    bool load(const std::filesystem::path& file_path);
    bool save(const std::filesystem::path& file_path) const;

    bool is_favorite(const std::filesystem::path& path) const;
    bool toggle(const std::filesystem::path& path);
    void remove(const std::filesystem::path& path);

    std::vector<std::filesystem::path> all_existing() const;
    size_t count() const noexcept { return paths_.size(); }

    static std::filesystem::path default_file_path();

private:
    std::string normalize_key_fast(const std::filesystem::path& path) const;
    static std::string normalize_key(const std::filesystem::path& path);

    std::unordered_set<std::string> paths_;
    mutable std::unordered_map<std::string, std::string> dir_canon_cache_;
};

} // namespace kujira
