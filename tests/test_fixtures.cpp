#include "test_fixtures.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>

#include "miniz.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

namespace fixtures {

namespace fs = std::filesystem;

namespace {

// 160x120 lossless-ish WebP gradient (310 bytes) generated with Pillow.
const char* kWebpBase64 =
    "UklGRi4BAABXRUJQVlA4ICIBAABQCgCdASqgAHgAPpFIoUylpCMiIGgAsBIJaW7f/Agf7LrUGgrr"
    "sAPtF4zd56uIfQTsxs389957lL1Z//sm6Rd7dfqgFWTU2iLymVtcf9u6/VARPvLDDYmCqKOAAP7vBd"
    "F/V3ys9SZ3f3Q7F9A3j0A5Q5y9qaR+O+OkMqAhrbkcXwneZ9IZX+6rTSNXf6a9EM0WIg9foeCgk6"
    "Lo8T+abcF7Hj9Sg+FfChvjjSbSBtQylGhEa6sbg4Cq+nSaaqlbsohzT6OPyaHxQlwux9G6pqeWBs"
    "9JVL4bmlKvIAc4IHqxyOfSIuHkvRljalcI10eGbq7BQuVJOQ2xC4fD630JNwZzuOycamhGaE1J5c"
    "muQIif8nI8UreaQO+Au5egiaAmtAAAAA==";

std::vector<uint8_t> base64_decode(const std::string& in) {
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<uint8_t> out;
    out.reserve(in.size() * 3 / 4);
    int accum = 0;
    int bits = 0;
    for (char c : in) {
        if (c == '=') break;
        int v = value(c);
        if (v < 0) continue;
        accum = (accum << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((accum >> bits) & 0xFF));
        }
    }
    return out;
}

void write_bytes(const fs::path& path, const std::vector<uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
}

std::vector<uint8_t> read_bytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in),
                                std::istreambuf_iterator<char>());
}

// Renders a small gradient surface and encodes it as a real baseline JPEG.
std::vector<uint8_t> make_gradient_jpeg(const fs::path& scratch, int phase) {
    constexpr int kW = 320;
    constexpr int kH = 240;
    SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, kW, kH, 32, SDL_PIXELFORMAT_RGBA32);
    if (!surf) return {};
    auto* px = static_cast<uint8_t*>(surf->pixels);
    for (int y = 0; y < kH; ++y) {
        uint8_t* row = px + y * surf->pitch;
        for (int x = 0; x < kW; ++x) {
            row[x * 4 + 0] = static_cast<uint8_t>((x * 255) / (kW - 1));
            row[x * 4 + 1] = static_cast<uint8_t>((y * 255) / (kH - 1));
            row[x * 4 + 2] = static_cast<uint8_t>((80 + phase * 37) & 0xFF);
            row[x * 4 + 3] = 255;
        }
    }
    std::vector<uint8_t> bytes;
    if (IMG_SaveJPG(surf, scratch.string().c_str(), 90) == 0) {
        bytes = read_bytes(scratch);
    }
    SDL_FreeSurface(surf);
    std::error_code ec;
    fs::remove(scratch, ec);
    return bytes;
}

void put16le(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void put32le(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

// Inserts an APP1 Exif segment carrying DateTimeOriginal right after the JPEG SOI.
std::vector<uint8_t> add_exif_datetime(const std::vector<uint8_t>& jpeg,
                                       const std::string& datetime) {
    if (jpeg.size() < 2 || jpeg[0] != 0xFF || jpeg[1] != 0xD8) return jpeg;

    std::vector<uint8_t> tiff;
    tiff.push_back('I');
    tiff.push_back('I');
    put16le(tiff, 42);
    put32le(tiff, 8);          // IFD0 offset
    put16le(tiff, 1);          // IFD0 entry count
    put16le(tiff, 0x8769);     // Exif sub-IFD pointer
    put16le(tiff, 4);          // LONG
    put32le(tiff, 1);
    put32le(tiff, 26);         // ExifIFD offset
    put32le(tiff, 0);          // no next IFD
    put16le(tiff, 1);          // ExifIFD entry count
    put16le(tiff, 0x9003);     // DateTimeOriginal
    put16le(tiff, 2);          // ASCII
    put32le(tiff, static_cast<uint32_t>(datetime.size() + 1));
    put32le(tiff, 44);         // ASCII data offset
    put32le(tiff, 0);          // no next IFD
    tiff.insert(tiff.end(), datetime.begin(), datetime.end());
    tiff.push_back(0);

    const size_t payload_len = 6 + tiff.size(); // "Exif\0\0" + TIFF block
    const size_t seg_len = 2 + payload_len;
    if (seg_len > 0xFFFF) return jpeg;

    std::vector<uint8_t> out;
    out.reserve(jpeg.size() + seg_len + 2);
    out.push_back(0xFF);
    out.push_back(0xD8);
    out.push_back(0xFF);
    out.push_back(0xE1);
    out.push_back(static_cast<uint8_t>((seg_len >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>(seg_len & 0xFF));
    out.insert(out.end(), {'E', 'x', 'i', 'f', 0, 0});
    out.insert(out.end(), tiff.begin(), tiff.end());
    out.insert(out.end(), jpeg.begin() + 2, jpeg.end());
    return out;
}

// Writes a .cbz containing `pages` JPEG entries named "<prefix>/<n>.jpeg".
bool make_cbz(const fs::path& out_path,
              const std::string& prefix,
              int pages,
              const std::vector<uint8_t>& page_bytes) {
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) return false;

    bool ok = true;
    for (int i = 1; i <= pages && ok; ++i) {
        const std::string name = prefix + "/" + std::to_string(i) + ".jpeg";
        ok = mz_zip_writer_add_mem(&zip, name.c_str(), page_bytes.data(), page_bytes.size(),
                                   MZ_BEST_SPEED) == MZ_TRUE;
    }

    void* buffer = nullptr;
    size_t size = 0;
    if (ok) ok = mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size) == MZ_TRUE;
    if (ok && buffer && size > 0) {
        write_bytes(out_path,
                    std::vector<uint8_t>(static_cast<const uint8_t*>(buffer),
                                         static_cast<const uint8_t*>(buffer) + size));
    }
    if (buffer) mz_free(buffer);
    mz_zip_writer_end(&zip);
    return ok;
}

Library build() {
    Library lib;
    const fs::path base = fs::temp_directory_path() / "kujira_test_media";
    const fs::path scratch = base / "fixture_scratch.jpg";
    const fs::path webp_bytes_path = base / "fixture_webp.bin";

    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(base, ec);

    lib.root = base / "pics";
    fs::create_directories(lib.root, ec);

    // --- Loose JPEGs with real EXIF DateTimeOriginal values -------------------
    struct LooseFile {
        const char* name;
        const char* datetime;
    };
    const LooseFile loose[] = {
        {"fin-whale-1.jpg", "2024:05:04 10:00:00"},
        {"pW5SuD.jpg", "2024:05:05 11:00:00"},
        {"552749.jpg", "2024:06:01 09:30:00"},
        {"1558731.jpg", "2025:01:10 08:00:00"},
        {"1558811.jpg", "2025:01:11 08:00:00"},
        {"861963-most-popular-narwhal-wallpapers-1920x1080.jpg", "2025:02:20 12:00:00"},
        {"1072782-download-free-killer-whales-wallpaper-1920x1200.jpg", "2025:03:03 13:00:00"},
    };
    std::vector<uint8_t> jpeg;
    for (size_t i = 0; i < sizeof(loose) / sizeof(loose[0]); ++i) {
        jpeg = make_gradient_jpeg(scratch, static_cast<int>(i));
        if (jpeg.empty()) break;
        write_bytes(lib.root / loose[i].name, add_exif_datetime(jpeg, loose[i].datetime));
    }
    if (jpeg.empty()) {
        std::fprintf(stderr, "fixture error: SDL_image could not encode a JPEG\n");
        return lib;
    }

    // --- WebP fixture bytes (decoded once, reused for every image slot) -------
    const std::vector<uint8_t> webp_bytes = base64_decode(kWebpBase64);
    write_bytes(webp_bytes_path, webp_bytes);

    // 4 sub-folders, each with 17 naturally-sorted images (1.webp .. 17.webp).
    for (const char* dir_name : {"12", "13", "14", "15"}) {
        const fs::path dir = lib.root / dir_name;
        fs::create_directories(dir, ec);
        for (int i = 1; i <= 17; ++i) {
            write_bytes(dir / (std::to_string(i) + ".webp"), webp_bytes);
        }
    }

    // --- Four .cbz archives, 18 pages each -----------------------------------
    const std::vector<uint8_t> page = make_gradient_jpeg(scratch, 7);
    make_cbz(lib.root / "184.cbz", "184", 18, page);
    make_cbz(lib.root / "185.cbz", "185", 18, page);
    make_cbz(lib.root / "186.cbz", "186", 18, page);
    make_cbz(lib.root / "187.cbz", "187", 18, page);

    std::error_code cleanup_ec;
    fs::remove(scratch, cleanup_ec);
    fs::remove(webp_bytes_path, cleanup_ec);

    lib.loose_jpg = lib.root / loose[0].name;
    lib.loose_jpg2 = lib.root / loose[1].name;
    lib.loose_jpg3 = lib.root / loose[2].name;
    lib.webp = lib.root / "12" / "1.webp";
    lib.cbz = lib.root / "184.cbz";
    lib.cbz2 = lib.root / "185.cbz";
    lib.cbz_first_entry = "184/1.jpeg";
    return lib;
}

} // namespace

const Library& library() {
    static const Library lib = build();
    return lib;
}

void cleanup() {
    std::error_code ec;
    fs::remove_all(fs::temp_directory_path() / "kujira_test_media", ec);
}

} // namespace fixtures
