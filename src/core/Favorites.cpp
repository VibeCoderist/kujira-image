#include "core/Favorites.hpp"
#include "core/AtomicFile.hpp"
#include "core/Utf8.hpp"
#include "platform/PlatformSystem.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace kujira {

namespace fs = std::filesystem;

std::string Favorites::normalize_key(const fs::path& path) {
    std::error_code ec;
    fs::path canon = fs::weakly_canonical(path, ec);
    return ec ? path_generic_utf8(path.lexically_normal()) : path_generic_utf8(canon);
}

std::string Favorites::normalize_key_fast(const fs::path& path) const {
    // Canonicalize ONLY the parent directory once (cached in-memory) so checking
    // thousands of photos in a folder never does per-file Win32/POSIX canonicalization syscalls!
    fs::path parent = path.parent_path();
    std::string pkey = path_generic_utf8(parent.lexically_normal());
    auto it = dir_canon_cache_.find(pkey);
    if (it == dir_canon_cache_.end()) {
        if (dir_canon_cache_.size() > 512) dir_canon_cache_.clear();
        std::error_code ec;
        fs::path cp = fs::weakly_canonical(parent, ec);
        std::string cstr = ec ? pkey : path_generic_utf8(cp);
        it = dir_canon_cache_.emplace(std::move(pkey), std::move(cstr)).first;
    }
    const std::string& cdir = it->second;
    const std::string fname = path_filename_utf8(path);
    if (cdir.empty()) return fname;
    if (cdir.back() == '/') return cdir + fname;
    return cdir + "/" + fname;
}

bool Favorites::load(const fs::path& file_path) {
    paths_.clear();
    dir_canon_cache_.clear();
    std::ifstream in(file_path);
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        if (!line.empty() && line[0] != '#') {
            paths_.insert(normalize_key(utf8_to_path(line)));
        }
    }
    return true;
}

bool Favorites::save(const fs::path& file_path) const {
    std::ostringstream out;
    out << "# Kujira Image Favorites\n";
    std::vector<std::string> sorted(paths_.begin(), paths_.end());
    std::sort(sorted.begin(), sorted.end());
    for (const auto& s : sorted) {
        out << s << "\n";
    }
    return atomic_write_text_file(file_path, out.str());
}

bool Favorites::is_favorite(const fs::path& path) const {
    if (paths_.empty()) return false;
    return paths_.count(normalize_key_fast(path)) > 0;
}

bool Favorites::toggle(const fs::path& path) {
    std::string k = normalize_key(path);
    if (auto it = paths_.find(k); it != paths_.end()) {
        paths_.erase(it);
        return false;
    }
    paths_.insert(std::move(k));
    return true;
}

void Favorites::remove(const fs::path& path) {
    paths_.erase(normalize_key(path));
}

std::vector<fs::path> Favorites::all_existing() const {
    std::vector<fs::path> out;
    std::error_code ec;
    for (const auto& k : paths_) {
        fs::path p = utf8_to_path(k);
        if (fs::exists(p, ec) && fs::is_regular_file(p, ec)) {
            out.push_back(std::move(p));
        }
    }
    return out;
}

fs::path Favorites::default_file_path() {
    return platform::config_dir() / "favorites.txt";
}

} // namespace kujira
