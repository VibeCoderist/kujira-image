#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace fixtures {

// A deterministic, self-contained synthetic media library generated at test runtime.
// It mirrors the shape the unit tests expect (loose JPEGs with EXIF dates, image
// sub-folders, and .cbz archives) so no personal/sample photos are needed in the repo.
struct Library {
    std::filesystem::path root;        // "pics" root: loose JPEGs + folders 12..15 + 184..187.cbz
    std::filesystem::path loose_jpg;   // root/fin-whale-1.jpg (has EXIF DateTimeOriginal)
    std::filesystem::path loose_jpg2;  // root/pW5SuD.jpg
    std::filesystem::path loose_jpg3;  // root/552749.jpg
    std::filesystem::path webp;        // root/12/1.webp
    std::filesystem::path cbz;         // root/184.cbz (18 pages)
    std::filesystem::path cbz2;        // root/185.cbz (18 pages)
    std::string cbz_first_entry;       // "184/1.jpeg"
};

// Builds the library once (under the OS temp directory) and returns it.
const Library& library();

// Removes the generated fixture tree. Safe to call more than once.
void cleanup();

// Decodes standard base64 text (used for embedded synthetic media fixtures).
std::vector<uint8_t> base64_decode(const std::string& in);

} // namespace fixtures
