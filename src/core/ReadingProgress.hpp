#pragma once

#include <filesystem>
#include <string>
#include <unordered_map>

namespace kujira {

// Remembers the last 0-based page read per comic archive (.cbz) or folder.
class ReadingProgress {
public:
    bool load(const std::filesystem::path& file_path);
    bool save(const std::filesystem::path& file_path) const;

    int get_page(const std::string& book_id) const noexcept;
    void set_page(const std::string& book_id, int page_index);
    void clear_book(const std::string& book_id);

    static std::filesystem::path default_file_path();

private:
    std::unordered_map<std::string, int> pages_;
};

} // namespace kujira
