#include "media/ImageOps.hpp"
#include "core/Strings.hpp"
#include "index/ZipArchive.hpp"
#include "media/Exif.hpp"
#include "media/PhotoEngine.hpp"
#include "platform/Platform.hpp"

#include <SDL2/SDL_image.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace kujira::image_ops {

namespace {

std::mutex& mtp_io_mutex() {
    static std::mutex m;
    return m;
}

inline uint8_t clamp_u8(float v) noexcept {
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return static_cast<uint8_t>(v + 0.5f);
}

SurfacePtr create_rgba32(int w, int h) {
    if (w <= 0 || h <= 0) return nullptr;
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
    return SurfacePtr(s);
}

bool looks_like_jpeg(const std::filesystem::path& p) {
    const std::string ext = ascii_lower(p.extension().string());
    return ext == ".jpg" || ext == ".jpeg";
}

} // namespace

SurfacePtr to_rgba32(SDL_Surface* src) {
    if (!src) return nullptr;
    SDL_Surface* conv = SDL_ConvertSurfaceFormat(src, SDL_PIXELFORMAT_RGBA32, 0);
    return SurfacePtr(conv);
}

SurfacePtr load_media_surface(const MediaKey& key) {
    SurfacePtr raw;
    int exif_orient = 1;

    if (key.is_wpd_object()) {
        std::unique_lock<std::mutex> mtp_lock(mtp_io_mutex());
        std::vector<uint8_t> bytes;
        if (!platform::read_wpd_thumbnail(key.wpd_device_id, key.wpd_object_id, bytes) ||
            bytes.empty()) {
            return nullptr;
        }
        exif_orient = parse_jpeg_exif_orientation(bytes.data(), bytes.size());
        SDL_RWops* rw = SDL_RWFromConstMem(bytes.data(), static_cast<int>(bytes.size()));
        if (!rw) return nullptr;
        raw.reset(IMG_Load_RW(rw, 1));
    } else if (key.is_archive_member()) {
        std::vector<uint8_t> bytes;
        if (!ZipArchive::extract_file(key.file_path, key.archive_entry, bytes) || bytes.empty()) {
            return nullptr;
        }
        exif_orient = parse_jpeg_exif_orientation(bytes.data(), bytes.size());
        SDL_RWops* rw = SDL_RWFromConstMem(bytes.data(), static_cast<int>(bytes.size()));
        if (!rw) return nullptr;
        raw.reset(IMG_Load_RW(rw, 1));
    } else if (is_supported_video_extension(key.file_path)) {
        std::unique_lock<std::mutex> mtp_lock;
        if (is_mtp_mount_path(path_generic_utf8(key.file_path))) {
            mtp_lock = std::unique_lock<std::mutex>(mtp_io_mutex());
        }
        int vw = 0, vh = 0;
        std::vector<uint8_t> rgba;
        if (!platform::extract_video_thumbnail(key.file_path, 400, vw, vh, rgba) ||
            vw <= 0 || vh <= 0 ||
            rgba.size() < static_cast<size_t>(vw) * static_cast<size_t>(vh) * 4) {
            return nullptr;
        }
        SurfacePtr out = create_rgba32(vw, vh);
        if (!out) return nullptr;
        const size_t row_bytes = static_cast<size_t>(vw) * 4;
        for (int y = 0; y < vh; ++y) {
            std::memcpy(static_cast<uint8_t*>(out->pixels) +
                            static_cast<size_t>(y) * static_cast<size_t>(out->pitch),
                        rgba.data() + static_cast<size_t>(y) * row_bytes,
                        row_bytes);
        }
        return out;
    } else {
        // MTP/PTP USB devices are single-channel: serialize reads so we never lock up the phone
        std::unique_lock<std::mutex> mtp_lock;
        if (is_mtp_mount_path(path_generic_utf8(key.file_path))) {
            mtp_lock = std::unique_lock<std::mutex>(mtp_io_mutex());
        }
        if (looks_like_jpeg(key.file_path)) {
            exif_orient = read_jpeg_exif_orientation(key.file_path);
        }
        raw.reset(IMG_Load(path_to_utf8(key.file_path).c_str()));
    }

    if (!raw) return nullptr;

    SurfacePtr rgba = to_rgba32(raw.get());
    if (!rgba) return nullptr;

    ExifTransform tr = exif_orientation_to_transform(exif_orient);
    if (!tr.is_identity()) {
        if (tr.cw_rotations != 0) {
            rgba = rotate_cw(rgba.get(), tr.cw_rotations);
        }
        if (rgba && (tr.flip_h || tr.flip_v)) {
            rgba = flip(rgba.get(), tr.flip_h, tr.flip_v);
        }
    }
    return rgba;
}

// Integer 2x box downscale (each output pixel averages its 2x2 source block; edge
// cells shrink instead of replicating). Cheap integer arithmetic, used only as a
// pre-filter for large downscale ratios; the exact box filter then runs on the small
// intermediate. Assumes an RGBA32 source.
static SurfacePtr downscale_half(SDL_Surface* src) {
    const int dw = (src->w + 1) / 2;
    const int dh = (src->h + 1) / 2;
    SurfacePtr dst = create_rgba32(dw, dh);
    if (!dst) return nullptr;
    const auto* sp = static_cast<const uint8_t*>(src->pixels);
    auto* dp = static_cast<uint8_t*>(dst->pixels);
    for (int y = 0; y < dh; ++y) {
        const int sy0 = y * 2;
        const int sy1 = std::min(sy0 + 2, src->h);
        uint8_t* dst_row = dp + y * dst->pitch;
        for (int x = 0; x < dw; ++x) {
            const int sx0 = x * 2;
            const int sx1 = std::min(sx0 + 2, src->w);
            uint32_t sr = 0, sg = 0, sb = 0, sa = 0;
            for (int sy = sy0; sy < sy1; ++sy) {
                const uint8_t* row = sp + sy * src->pitch;
                for (int sx = sx0; sx < sx1; ++sx) {
                    const uint8_t* px = row + sx * 4;
                    sr += px[0];
                    sg += px[1];
                    sb += px[2];
                    sa += px[3];
                }
            }
            const uint32_t n = static_cast<uint32_t>((sy1 - sy0) * (sx1 - sx0));
            uint8_t* out = dst_row + x * 4;
            out[0] = static_cast<uint8_t>((sr + n / 2) / n);
            out[1] = static_cast<uint8_t>((sg + n / 2) / n);
            out[2] = static_cast<uint8_t>((sb + n / 2) / n);
            out[3] = static_cast<uint8_t>((sa + n / 2) / n);
        }
    }
    return dst;
}

SurfacePtr downscale_box(SDL_Surface* src, int max_dim) {
    if (!src || max_dim <= 0) return nullptr;
    SurfacePtr owned_rgba;
    SDL_Surface* rgba = src;
    if (src->format->format != SDL_PIXELFORMAT_RGBA32) {
        owned_rgba = to_rgba32(src);
        if (!owned_rgba) return nullptr;
        rgba = owned_rgba.get();
    }

    const int sw = rgba->w;
    const int sh = rgba->h;
    if (sw <= max_dim && sh <= max_dim) {
        SurfacePtr copy = create_rgba32(sw, sh);
        if (!copy) return nullptr;
        for (int y = 0; y < sh; ++y) {
            std::memcpy(static_cast<uint8_t*>(copy->pixels) + y * copy->pitch,
                        static_cast<const uint8_t*>(rgba->pixels) + y * rgba->pitch,
                        static_cast<size_t>(sw) * 4);
        }
        return copy;
    }

    // Large ratios: pre-filter with cheap integer 2x box halving until within 2x of the
    // target, then run the exact box filter on the small intermediate. This keeps the
    // expensive pass O(target * small-window) instead of O(source pixels) for 24-100 MP
    // photos (thumbnails, lightbox previews).
    SDL_Surface* filtered = rgba;
    SurfacePtr step_owner;
    if (std::max(sw, sh) > max_dim * 2) {
        while (std::max(filtered->w, filtered->h) > max_dim * 2) {
            SurfacePtr half = downscale_half(filtered);
            if (!half) return nullptr;
            step_owner = std::move(half);
            filtered = step_owner.get();
        }
    }
    const int fw = filtered->w;
    const int fh = filtered->h;

    double scale = static_cast<double>(max_dim) / static_cast<double>(std::max(fw, fh));
    int dw = std::max(1, static_cast<int>(std::lround(fw * scale)));
    int dh = std::max(1, static_cast<int>(std::lround(fh * scale)));

    SurfacePtr dst = create_rgba32(dw, dh);
    if (!dst) return nullptr;

    const auto* sp = static_cast<const uint8_t*>(filtered->pixels);
    auto* dp = static_cast<uint8_t*>(dst->pixels);
    const double x_ratio = static_cast<double>(fw) / static_cast<double>(dw);
    const double y_ratio = static_cast<double>(fh) / static_cast<double>(dh);

    for (int y = 0; y < dh; ++y) {
        double sy0 = y * y_ratio;
        double sy1 = (y + 1) * y_ratio;
        int iy0 = std::clamp(static_cast<int>(std::floor(sy0)), 0, fh - 1);
        int iy1 = std::clamp(static_cast<int>(std::ceil(sy1)), iy0 + 1, fh);

        uint8_t* dst_row = dp + y * dst->pitch;
        for (int x = 0; x < dw; ++x) {
            double sx0 = x * x_ratio;
            double sx1 = (x + 1) * x_ratio;
            int ix0 = std::clamp(static_cast<int>(std::floor(sx0)), 0, fw - 1);
            int ix1 = std::clamp(static_cast<int>(std::ceil(sx1)), ix0 + 1, fw);

            double sum_r = 0.0, sum_g = 0.0, sum_b = 0.0, sum_a = 0.0;
            double weight_sum = 0.0;

            for (int sy = iy0; sy < iy1; ++sy) {
                double wy = std::min(sy1, static_cast<double>(sy + 1)) -
                            std::max(sy0, static_cast<double>(sy));
                if (wy <= 0.0) continue;
                const uint8_t* src_row = sp + sy * filtered->pitch;
                for (int sx = ix0; sx < ix1; ++sx) {
                    double wx = std::min(sx1, static_cast<double>(sx + 1)) -
                                std::max(sx0, static_cast<double>(sx));
                    double w = wx * wy;
                    const uint8_t* px = src_row + sx * 4;
                    sum_r += px[0] * w;
                    sum_g += px[1] * w;
                    sum_b += px[2] * w;
                    sum_a += px[3] * w;
                    weight_sum += w;
                }
            }

            const double inv = weight_sum > 0.0 ? (1.0 / weight_sum) : 0.0;
            uint8_t* out = dst_row + x * 4;
            out[0] = clamp_u8(static_cast<float>(sum_r * inv));
            out[1] = clamp_u8(static_cast<float>(sum_g * inv));
            out[2] = clamp_u8(static_cast<float>(sum_b * inv));
            out[3] = clamp_u8(static_cast<float>(sum_a * inv));
        }
    }

    return dst;
}

SurfacePtr rotate_cw(SDL_Surface* src, int steps) {
    if (!src) return nullptr;
    steps = ((steps % 4) + 4) % 4;

    SurfacePtr owned_rgba;
    SDL_Surface* rgba = src;
    if (src->format->format != SDL_PIXELFORMAT_RGBA32) {
        owned_rgba = to_rgba32(src);
        if (!owned_rgba) return nullptr;
        rgba = owned_rgba.get();
    }

    const int sw = rgba->w;
    const int sh = rgba->h;
    const int dw = (steps % 2 == 0) ? sw : sh;
    const int dh = (steps % 2 == 0) ? sh : sw;

    SurfacePtr dst = create_rgba32(dw, dh);
    if (!dst) return nullptr;

    const auto* sp = static_cast<const uint8_t*>(rgba->pixels);
    auto* dp = static_cast<uint8_t*>(dst->pixels);

    for (int y = 0; y < sh; ++y) {
        const uint8_t* srow = sp + y * rgba->pitch;
        for (int x = 0; x < sw; ++x) {
            int dx = x;
            int dy = y;
            if (steps == 1) {
                dx = sh - 1 - y;
                dy = x;
            } else if (steps == 2) {
                dx = sw - 1 - x;
                dy = sh - 1 - y;
            } else if (steps == 3) {
                dx = y;
                dy = sw - 1 - x;
            }
            std::memcpy(dp + dy * dst->pitch + dx * 4, srow + x * 4, 4);
        }
    }
    return dst;
}

SurfacePtr flip(SDL_Surface* src, bool flip_h, bool flip_v) {
    if (!src) return nullptr;
    SurfacePtr owned_rgba;
    SDL_Surface* rgba = src;
    if (src->format->format != SDL_PIXELFORMAT_RGBA32) {
        owned_rgba = to_rgba32(src);
        if (!owned_rgba) return nullptr;
        rgba = owned_rgba.get();
    }

    const int w = rgba->w;
    const int h = rgba->h;
    SurfacePtr dst = create_rgba32(w, h);
    if (!dst) return nullptr;

    const auto* sp = static_cast<const uint8_t*>(rgba->pixels);
    auto* dp = static_cast<uint8_t*>(dst->pixels);

    for (int y = 0; y < h; ++y) {
        int dy = flip_v ? (h - 1 - y) : y;
        const uint8_t* srow = sp + y * rgba->pitch;
        uint8_t* drow = dp + dy * dst->pitch;
        if (!flip_h) {
            std::memcpy(drow, srow, static_cast<size_t>(w) * 4);
        } else {
            for (int x = 0; x < w; ++x) {
                std::memcpy(drow + (w - 1 - x) * 4, srow + x * 4, 4);
            }
        }
    }
    return dst;
}

SurfacePtr crop_normalized(SDL_Surface* src, float x0, float y0, float x1, float y1) {
    if (!src) return nullptr;
    SurfacePtr owned_rgba;
    SDL_Surface* rgba = src;
    if (src->format->format != SDL_PIXELFORMAT_RGBA32) {
        owned_rgba = to_rgba32(src);
        if (!owned_rgba) return nullptr;
        rgba = owned_rgba.get();
    }

    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    x0 = std::clamp(x0, 0.0f, 1.0f);
    x1 = std::clamp(x1, 0.0f, 1.0f);
    y0 = std::clamp(y0, 0.0f, 1.0f);
    y1 = std::clamp(y1, 0.0f, 1.0f);

    int px0 = std::clamp(static_cast<int>(std::lround(x0 * rgba->w)), 0, rgba->w - 1);
    int py0 = std::clamp(static_cast<int>(std::lround(y0 * rgba->h)), 0, rgba->h - 1);
    int px1 = std::clamp(static_cast<int>(std::lround(x1 * rgba->w)), px0 + 1, rgba->w);
    int py1 = std::clamp(static_cast<int>(std::lround(y1 * rgba->h)), py0 + 1, rgba->h);

    int cw = px1 - px0;
    int ch = py1 - py0;
    SurfacePtr dst = create_rgba32(cw, ch);
    if (!dst) return nullptr;

    const auto* sp = static_cast<const uint8_t*>(rgba->pixels);
    auto* dp = static_cast<uint8_t*>(dst->pixels);
    for (int y = 0; y < ch; ++y) {
        std::memcpy(dp + y * dst->pitch,
                    sp + (py0 + y) * rgba->pitch + px0 * 4,
                    static_cast<size_t>(cw) * 4);
    }
    return dst;
}

SurfacePtr apply_color_adjustments(SDL_Surface* src, const EditParams& params) {
    return photo_engine::process_color_and_tone(src, params);
}

SurfacePtr apply_full_edits(SDL_Surface* src, const EditParams& params) {
    if (!src) return nullptr;
    SurfacePtr cur = to_rgba32(src);
    if (!cur) return nullptr;

    if ((params.rotation_steps % 4) != 0) {
        cur = rotate_cw(cur.get(), params.rotation_steps);
        if (!cur) return nullptr;
    }
    if (params.flip_h || params.flip_v) {
        cur = flip(cur.get(), params.flip_h, params.flip_v);
        if (!cur) return nullptr;
    }
    if (std::abs(params.straighten_deg) >= 0.02f) {
        cur = photo_engine::straighten_surface(cur.get(), params.straighten_deg);
        if (!cur) return nullptr;
    }
    if (params.has_crop()) {
        cur = crop_normalized(cur.get(), params.crop_x0, params.crop_y0,
                              params.crop_x1, params.crop_y1);
        if (!cur) return nullptr;
    }
    if (params.has_color_edits()) {
        cur = photo_engine::process_color_and_tone(cur.get(), params);
    }
    return cur;
}

std::filesystem::path make_edited_copy_path(const std::filesystem::path& original) {
    namespace fs = std::filesystem;
    fs::path parent = original.parent_path();
    std::string stem = path_stem_utf8(original);
    std::string ext = path_to_utf8(original.extension());
    const std::string ext_lower = ascii_lower(ext);
    if (ext_lower != ".jpg" && ext_lower != ".jpeg" && ext_lower != ".png") {
        ext = ".png";
    }

    std::error_code ec;
    fs::path candidate = parent / utf8_to_path(stem + "_edited" + ext);
    int n = 2;
    while (fs::exists(candidate, ec)) {
        candidate = parent / utf8_to_path(stem + "_edited_" + std::to_string(n++) + ext);
    }
    return candidate;
}

bool save_surface(SDL_Surface* surf, const std::filesystem::path& out_path, int jpg_quality) {
    if (!surf || out_path.empty()) return false;
    const std::string ext = ascii_lower(path_to_utf8(out_path.extension()));
    const std::string utf8_out = path_to_utf8(out_path);

    if (ext == ".jpg" || ext == ".jpeg") {
        SurfacePtr rgb(SDL_ConvertSurfaceFormat(surf, SDL_PIXELFORMAT_RGB24, 0));
        if (!rgb) return false;
        return IMG_SaveJPG(rgb.get(), utf8_out.c_str(), std::clamp(jpg_quality, 50, 100)) == 0;
    }
    return IMG_SavePNG(surf, utf8_out.c_str()) == 0;
}

} // namespace kujira::image_ops
