#include "core/ReadingProgress.hpp"
#include "core/AtomicFile.hpp"
#include "platform/PlatformSystem.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <vector>

namespace kujira {

namespace fs = std::filesystem;

bool ReadingProgress::load(const fs::path& file_path) {
    pages_.clear();
    order_.clear();
    std::ifstream in(file_path);
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        try {
            int page = std::stoi(line.substr(0, tab));
            std::string id = line.substr(tab + 1);
            if (!id.empty() && page >= 0) {
                if (pages_.find(id) == pages_.end()) order_.push_back(id);
                pages_[std::move(id)] = page;
            }
        } catch (...) {
        }
    }
    return true;
}

bool ReadingProgress::save(const fs::path& file_path) const {
    std::ostringstream out;
    out << "# Kujira Image Comic Reading Progress\n";
    for (const auto& [id, page] : pages_) {
        if (id.find('\n') != std::string::npos || id.find('\t') != std::string::npos) continue;
        if (page > 0) {
            out << page << '\t' << id << '\n';
        }
    }
    return atomic_write_text_file(file_path, out.str());
}

int ReadingProgress::get_page(const std::string& book_id) const noexcept {
    if (auto it = pages_.find(book_id); it != pages_.end()) {
        return it->second;
    }
    return 0;
}

void ReadingProgress::set_page(const std::string& book_id, int page_index) {
    if (book_id.empty()) return;
    if (page_index <= 0) {
        pages_.erase(book_id);
        auto it = std::find(order_.begin(), order_.end(), book_id);
        if (it != order_.end()) order_.erase(it);
        return;
    }
    if (pages_.find(book_id) == pages_.end()) {
        if (pages_.size() >= kMaxBooks && !order_.empty()) {
            // Evict the least recently added book (deterministic FIFO).
            const std::string& oldest = order_.front();
            pages_.erase(oldest);
            order_.pop_front();
        }
        order_.push_back(book_id);
    }
    pages_[book_id] = page_index;
}

void ReadingProgress::clear_book(const std::string& book_id) {
    pages_.erase(book_id);
    auto it = std::find(order_.begin(), order_.end(), book_id);
    if (it != order_.end()) order_.erase(it);
}

fs::path ReadingProgress::default_file_path() {
    return platform::config_dir() / "reading_progress.ini";
}

} // namespace kujira
