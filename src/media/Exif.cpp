#include "media/Exif.hpp"
#include "core/I18n.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <vector>

namespace kujira {

namespace {

inline uint16_t read_u16(const uint8_t* p, bool le) noexcept {
    if (le) return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
    return (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]);
}

inline uint32_t read_u32(const uint8_t* p, bool le) noexcept {
    if (le) {
        return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
               (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
    }
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

std::string trim_nul_space(std::string s) {
    while (!s.empty() && (s.back() == '\0' || s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.pop_back();
    }
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}

std::string read_ascii_value(const uint8_t* tiff, size_t tiff_len,
                             const uint8_t* entry, uint32_t count, bool le) {
    if (count == 0) return {};
    const uint8_t* src = nullptr;
    if (count <= 4) {
        src = entry + 8;
    } else {
        uint32_t off = read_u32(entry + 8, le);
        if (off >= tiff_len) return {};
        count = std::min<uint32_t>(count, static_cast<uint32_t>(tiff_len - off));
        src = tiff + off;
    }
    std::string out(reinterpret_cast<const char*>(src), count);
    return trim_nul_space(std::move(out));
}

double read_rational_value(const uint8_t* tiff, size_t tiff_len,
                           const uint8_t* entry, bool le) noexcept {
    uint32_t off = read_u32(entry + 8, le);
    if (off > tiff_len || tiff_len - off < 8) return 0.0;
    uint32_t num = read_u32(tiff + off, le);
    uint32_t den = read_u32(tiff + off + 4, le);
    if (den == 0) return 0.0;
    return static_cast<double>(num) / static_cast<double>(den);
}

bool to_local_tm(int64_t epoch, std::tm& out) noexcept {
    if (epoch <= 0) return false;
    std::time_t t = static_cast<std::time_t>(epoch);
#ifdef _WIN32
    return localtime_s(&out, &t) == 0;
#else
    return localtime_r(&t, &out) != nullptr;
#endif
}

} // namespace

std::string ExifInfo::camera_display() const {
    if (camera_model.empty()) return camera_make;
    if (camera_make.empty()) return camera_model;
    // Avoid "Canon Canon EOS R5" duplication
    if (camera_model.rfind(camera_make, 0) == 0) return camera_model;
    return camera_make + " " + camera_model;
}

int64_t parse_exif_datetime_to_epoch(const std::string& dt) noexcept {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (std::sscanf(dt.c_str(), "%d:%d:%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) < 3) {
        if (std::sscanf(dt.c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) < 3) {
            return 0;
        }
    }
    if (y < 1970 || y > 2100 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    std::tm tm_val{};
    tm_val.tm_year = y - 1900;
    tm_val.tm_mon = mo - 1;
    tm_val.tm_mday = d;
    tm_val.tm_hour = std::clamp(h, 0, 23);
    tm_val.tm_min = std::clamp(mi, 0, 59);
    tm_val.tm_sec = std::clamp(s, 0, 59);
    tm_val.tm_isdst = -1;
    std::time_t t = std::mktime(&tm_val);
    return t > 0 ? static_cast<int64_t>(t) : 0;
}

ExifInfo parse_jpeg_exif(const uint8_t* data, size_t size) noexcept {
    ExifInfo info;
    if (!data || size < 12) return info;
    if (data[0] != 0xFF || data[1] != 0xD8) return info;

    // Walk markers until APP1/EXIF is found. Lengthless markers (TEM 0x01, RST
    // 0xD0-0xD7) are not handled; APP1 is effectively always the first marker in
    // camera exports, so exotic files placing one before APP1 may fail to parse.
    size_t pos = 2;
    while (pos + 4 <= size) {
        if (data[pos] != 0xFF) break;
        while (pos < size && data[pos] == 0xFF) ++pos;
        if (pos >= size) break;

        uint8_t marker = data[pos++];
        if (marker == 0xDA || marker == 0xD9) break;

        if (pos + 2 > size) break;
        uint16_t seg_len = static_cast<uint16_t>((data[pos] << 8) | data[pos + 1]);
        if (seg_len < 2 || pos + seg_len > size) break;

        if (marker == 0xE1 && seg_len >= 16) {
            const uint8_t* seg = data + pos + 2;
            const size_t payload_len = seg_len - 2;
            if (payload_len >= 14 && std::memcmp(seg, "Exif\0\0", 6) == 0) {
                const uint8_t* tiff = seg + 6;
                const size_t tiff_len = payload_len - 6;

                bool le = false;
                if (tiff[0] == 'I' && tiff[1] == 'I') le = true;
                else if (tiff[0] == 'M' && tiff[1] == 'M') le = false;
                else return info;

                if (read_u16(tiff + 2, le) != 42) return info;
                uint32_t ifd0_off = read_u32(tiff + 4, le);
                if (ifd0_off > tiff_len || tiff_len - ifd0_off < 2) return info;

                uint32_t exif_ifd_off = 0;
                std::string ifd0_datetime;

                uint16_t count0 = read_u16(tiff + ifd0_off, le);
                size_t ep = static_cast<size_t>(ifd0_off) + 2;
                for (uint16_t i = 0; i < count0; ++i, ep += 12) {
                    if (ep > tiff_len || tiff_len - ep < 12) break;
                    const uint8_t* entry = tiff + ep;
                    uint16_t tag = read_u16(entry, le);
                    uint16_t type = read_u16(entry + 2, le);
                    uint32_t cnt = read_u32(entry + 4, le);

                    if (tag == 0x0112 && type == 3 && cnt == 1) {
                        uint16_t ori = read_u16(entry + 8, le);
                        if (ori >= 1 && ori <= 8) info.orientation = static_cast<int>(ori);
                    } else if (tag == 0x010F && type == 2) {
                        info.camera_make = read_ascii_value(tiff, tiff_len, entry, cnt, le);
                    } else if (tag == 0x0110 && type == 2) {
                        info.camera_model = read_ascii_value(tiff, tiff_len, entry, cnt, le);
                    } else if (tag == 0x0132 && type == 2) {
                        ifd0_datetime = read_ascii_value(tiff, tiff_len, entry, cnt, le);
                    } else if (tag == 0x8769 && type == 4 && cnt == 1) {
                        exif_ifd_off = read_u32(entry + 8, le);
                    }
                }

                // Parse Exif sub-IFD for DateTimeOriginal, ISO, FNumber, Exposure, FocalLength
                if (exif_ifd_off > 0 && exif_ifd_off <= tiff_len && tiff_len - exif_ifd_off >= 2) {
                    uint16_t count_ex = read_u16(tiff + exif_ifd_off, le);
                    size_t xp = static_cast<size_t>(exif_ifd_off) + 2;
                    for (uint16_t i = 0; i < count_ex; ++i, xp += 12) {
                        if (xp > tiff_len || tiff_len - xp < 12) break;
                        const uint8_t* entry = tiff + xp;
                        uint16_t tag = read_u16(entry, le);
                        uint16_t type = read_u16(entry + 2, le);
                        uint32_t cnt = read_u32(entry + 4, le);

                        if ((tag == 0x9003 || (tag == 0x9004 && info.date_taken_str.empty())) && type == 2) {
                            info.date_taken_str = read_ascii_value(tiff, tiff_len, entry, cnt, le);
                        } else if (tag == 0x8827 && type == 3 && cnt >= 1) {
                            info.iso = static_cast<int>(read_u16(entry + 8, le));
                        } else if (tag == 0x829D && type == 5 && cnt == 1) {
                            info.f_number = read_rational_value(tiff, tiff_len, entry, le);
                        } else if (tag == 0x829A && type == 5 && cnt == 1) {
                            info.exposure_time = read_rational_value(tiff, tiff_len, entry, le);
                        } else if (tag == 0x920A && type == 5 && cnt == 1) {
                            info.focal_length = read_rational_value(tiff, tiff_len, entry, le);
                        }
                    }
                }

                if (info.date_taken_str.empty()) {
                    info.date_taken_str = std::move(ifd0_datetime);
                }
                if (!info.date_taken_str.empty()) {
                    info.date_taken_epoch = parse_exif_datetime_to_epoch(info.date_taken_str);
                }
                return info;
            }
        }

        pos += seg_len;
    }

    return info;
}

ExifInfo read_jpeg_exif(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};

    // Fast path: 99% of camera JPEGs put EXIF APP1 within the first 16 KB
    constexpr size_t kFastReadBytes = 16384;
    constexpr size_t kFullReadBytes = 65536;
    std::vector<uint8_t> buf(kFastReadBytes);
    in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(kFastReadBytes));
    std::streamsize got = in.gcount();
    if (got <= 0) return {};

    ExifInfo info = parse_jpeg_exif(buf.data(), static_cast<size_t>(got));
    if (static_cast<size_t>(got) == kFastReadBytes &&
        info.date_taken_str.empty() && info.camera_model.empty() &&
        info.camera_make.empty() && info.orientation == 1) {
        buf.resize(kFullReadBytes);
        in.read(reinterpret_cast<char*>(buf.data() + kFastReadBytes),
                static_cast<std::streamsize>(kFullReadBytes - kFastReadBytes));
        std::streamsize more = in.gcount();
        if (more > 0) {
            info = parse_jpeg_exif(buf.data(), kFastReadBytes + static_cast<size_t>(more));
        }
    }
    return info;
}

int parse_jpeg_exif_orientation(const uint8_t* data, size_t size) noexcept {
    return parse_jpeg_exif(data, size).orientation;
}

int read_jpeg_exif_orientation(const std::filesystem::path& path) {
    return read_jpeg_exif(path).orientation;
}

ExifTransform exif_orientation_to_transform(int orientation) noexcept {
    switch (orientation) {
        case 2: return ExifTransform{0, true, false};
        case 3: return ExifTransform{2, false, false};
        case 4: return ExifTransform{0, false, true};
        case 5: return ExifTransform{1, true, false};
        case 6: return ExifTransform{1, false, false};
        case 7: return ExifTransform{3, true, false};
        case 8: return ExifTransform{3, false, false};
        default: return ExifTransform{0, false, false};
    }
}

std::string format_month_year(int64_t epoch) {
    std::tm tm_val{};
    if (!to_local_tm(epoch, tm_val)) return tr("date.unknown", "Unknown Date");
    int m = std::clamp(tm_val.tm_mon, 0, 11);
    return tr("month." + std::to_string(m)) + " " + std::to_string(tm_val.tm_year + 1900);
}

std::string format_date_human(int64_t epoch) {
    std::tm tm_val{};
    if (!to_local_tm(epoch, tm_val)) return "Unknown";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d  %02d:%02d",
                  tm_val.tm_year + 1900, tm_val.tm_mon + 1, tm_val.tm_mday,
                  tm_val.tm_hour, tm_val.tm_min);
    return buf;
}

std::string format_import_subfolder(int64_t epoch, ImportNaming naming) {
    if (naming == ImportNaming::Flat) return {};
    std::tm tm_val{};
    if (!to_local_tm(epoch, tm_val)) {
        return "Unsorted";
    }
    char buf[64];
    int y = tm_val.tm_year + 1900;
    int m = tm_val.tm_mon + 1;
    int d = tm_val.tm_mday;
    switch (naming) {
        case ImportNaming::YearMonthDay:
            std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
            return buf;
        case ImportNaming::YearMonth:
            std::snprintf(buf, sizeof(buf), "%04d-%02d", y, m);
            return buf;
        case ImportNaming::YearSlashYMD:
            std::snprintf(buf, sizeof(buf), "%04d/%04d-%02d-%02d", y, y, m, d);
            return buf;
        case ImportNaming::Flat:
            return {};
    }
    return {};
}

} // namespace kujira
