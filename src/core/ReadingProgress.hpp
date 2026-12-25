#pragma once

#include <cstddef>
#include <deque>
#include <filesystem>
#include <string>
#include <unordered_map>

namespace kujira {

// Remembers the last 0-based page read per comic archive (.cbz) or folder.
// Beyond kMaxBooks, the least recently *added* book is evicted (insertion order,
// not recency of reads) so the file cannot grow without bound.
class ReadingProgress {
public:
    static constexpr std::size_t kMaxBooks = 500;

    bool load(const std::filesystem::path& file_path);
    bool save(const std::filesystem::path& file_path) const;

    int get_page(const std::string& book_id) const noexcept;
    void set_page(const std::string& book_id, int page_index);
    void clear_book(const std::string& book_id);

    static std::filesystem::path default_file_path();

private:
    std::unordered_map<std::string, int> pages_;
    std::deque<std::string> order_; // insertion order, parallel to pages_
};

} // namespace kujira
