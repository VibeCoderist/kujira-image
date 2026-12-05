#include "media/PhotoEngine.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace kujira::photo_engine {

namespace {

constexpr float kPi = 3.14159265358979323846f;

inline uint8_t clamp_u8(float v) noexcept {
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return static_cast<uint8_t>(v + 0.5f);
}

SurfacePtr create_rgba32(int w, int h) {
    if (w <= 0 || h <= 0) return nullptr;
    return SurfacePtr(SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32));
}

// Precomputed sRGB <-> linear-light lookup tables for fast photographic exposure.
struct ColorLuts {
    std::array<float, 256> srgb_to_lin{};
    std::array<float, 4097> lin_to_srgb{};

    ColorLuts() {
        for (int i = 0; i < 256; ++i) {
            float s = static_cast<float>(i) / 255.0f;
            srgb_to_lin[static_cast<size_t>(i)] =
                (s <= 0.04045f) ? (s / 12.92f) : std::pow((s + 0.055f) / 1.055f, 2.4f);
        }
        for (int i = 0; i <= 4096; ++i) {
            float l = static_cast<float>(i) / 4096.0f;
            float s = (l <= 0.0031308f)
                          ? (l * 12.92f)
                          : (1.055f * std::pow(l, 1.0f / 2.4f) - 0.055f);
            lin_to_srgb[static_cast<size_t>(i)] = std::clamp(s * 255.0f, 0.0f, 255.0f);
        }
    }

    inline float to_srgb_255(float lin) const noexcept {
        if (lin <= 0.0f) return 0.0f;
        if (lin >= 1.0f) return 255.0f;
        int idx = static_cast<int>(lin * 4096.0f + 0.5f);
        return lin_to_srgb[static_cast<size_t>(std::clamp(idx, 0, 4096))];
    }
};

const ColorLuts& luts() {
    static const ColorLuts instance;
    return instance;
}

// O(N) sliding-window separable 1D box blur (2 passes approximates Gaussian smoothly).
void box_blur_plane(const std::vector<float>& src,
                    std::vector<float>& dst,
                    std::vector<float>& tmp,
                    int w,
                    int h,
                    int radius) {
    if (radius <= 0 || w <= 1 || h <= 1) {
        dst = src;
        return;
    }
    const int rad = std::min(radius, std::min(w, h) - 1);
    const float inv = 1.0f / static_cast<float>(rad * 2 + 1);
    tmp.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
    dst.resize(static_cast<size_t>(w) * static_cast<size_t>(h));

    // Horizontal pass
    for (int y = 0; y < h; ++y) {
        const float* srow = src.data() + static_cast<size_t>(y) * w;
        float* trow = tmp.data() + static_cast<size_t>(y) * w;
        float acc = srow[0] * static_cast<float>(rad + 1);
        for (int x = 1; x <= rad; ++x) acc += srow[std::min(x, w - 1)];
        for (int x = 0; x < w; ++x) {
            trow[x] = acc * inv;
            int add_x = std::min(x + rad + 1, w - 1);
            int sub_x = std::max(x - rad, 0);
            acc += srow[add_x] - srow[sub_x];
        }
    }

    // Vertical pass
    for (int x = 0; x < w; ++x) {
        float acc = tmp[static_cast<size_t>(x)] * static_cast<float>(rad + 1);
        for (int y = 1; y <= rad; ++y) {
            acc += tmp[static_cast<size_t>(std::min(y, h - 1)) * w + x];
        }
        for (int y = 0; y < h; ++y) {
            dst[static_cast<size_t>(y) * w + x] = acc * inv;
            int add_y = std::min(y + rad + 1, h - 1);
            int sub_y = std::max(y - rad, 0);
            acc += tmp[static_cast<size_t>(add_y) * w + x] -
                   tmp[static_cast<size_t>(sub_y) * w + x];
        }
    }
}

void apply_preset_grade(PhotoPreset preset, float& r, float& g, float& b) noexcept {
    switch (preset) {
        case PhotoPreset::Natural:
        case PhotoPreset::Count:
            return;

        case PhotoPreset::Vivid: {
            const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            r = (luma + (r - luma) * 1.28f - 128.0f) * 1.08f + 128.0f;
            g = (luma + (g - luma) * 1.28f - 128.0f) * 1.08f + 128.0f;
            b = (luma + (b - luma) * 1.28f - 128.0f) * 1.08f + 128.0f;
            return;
        }

        case PhotoPreset::OceanCool: {
            // Subtle Kujira ocean-slate cool grade: crisp blues/teals, gentle shadow depth
            r = r * 0.93f - 3.0f;
            g = g * 1.01f + 2.0f;
            b = b * 1.09f + 7.0f;
            return;
        }

        case PhotoPreset::GoldenWarm: {
            r = r * 1.08f + 8.0f;
            g = g * 1.03f + 3.0f;
            b = b * 0.90f - 5.0f;
            return;
        }

        case PhotoPreset::BWClassic: {
            // Warm monochrome with gentle S-curve contrast
            float luma = 0.299f * r + 0.587f * g + 0.114f * b;
            luma = (luma - 128.0f) * 1.16f + 128.0f;
            r = luma * 1.01f;
            g = luma;
            b = luma * 0.98f;
            return;
        }

        case PhotoPreset::SoftFilm: {
            // Lifted matte blacks, gentle warm midtones, softened contrast
            r = 14.0f + r * 0.91f + 3.0f;
            g = 13.0f + g * 0.91f + 1.0f;
            b = 16.0f + b * 0.89f;
            const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            r = luma + (r - luma) * 0.86f;
            g = luma + (g - luma) * 0.86f;
            b = luma + (b - luma) * 0.86f;
            return;
        }
    }
}

} // namespace

const char* preset_name(PhotoPreset preset) noexcept {
    switch (preset) {
        case PhotoPreset::Natural:    return "Natural";
        case PhotoPreset::Vivid:      return "Vivid";
        case PhotoPreset::OceanCool:  return "Ocean Cool";
        case PhotoPreset::GoldenWarm: return "Golden";
        case PhotoPreset::BWClassic:  return "B&W";
        case PhotoPreset::SoftFilm:   return "Soft Film";
        case PhotoPreset::Count:      return "Natural";
    }
    return "Natural";
}

EditParams compute_auto_enhance(SDL_Surface* src, const EditParams& current) {
    EditParams out = current;
    if (!src) return out;

    SurfacePtr owned;
    SDL_Surface* rgba = src;
    if (src->format->format != SDL_PIXELFORMAT_RGBA32) {
        owned = image_ops::to_rgba32(src);
        if (!owned) return out;
        rgba = owned.get();
    }

    std::array<uint64_t, 256> hist{};
    uint64_t total = 0;
    double luma_sum = 0.0;
    const auto* sp = static_cast<const uint8_t*>(rgba->pixels);
    const int step_y = std::max(1, rgba->h / 360);
    const int step_x = std::max(1, rgba->w / 360);

    for (int y = 0; y < rgba->h; y += step_y) {
        const uint8_t* row = sp + y * rgba->pitch;
        for (int x = 0; x < rgba->w; x += step_x) {
            const uint8_t* px = row + x * 4;
            int l = static_cast<int>(0.2126f * px[0] + 0.7152f * px[1] + 0.0722f * px[2] + 0.5f);
            l = std::clamp(l, 0, 255);
            ++hist[static_cast<size_t>(l)];
            luma_sum += l;
            ++total;
        }
    }
    if (total == 0) return out;

    auto percentile = [&](double p) -> int {
        uint64_t target = static_cast<uint64_t>(total * p);
        uint64_t acc = 0;
        for (int i = 0; i < 256; ++i) {
            acc += hist[static_cast<size_t>(i)];
            if (acc >= target) return i;
        }
        return 255;
    };

    const int p02 = percentile(0.02);
    const int p98 = percentile(0.98);
    const double mean = luma_sum / static_cast<double>(total);
    const double span = std::max(30.0, static_cast<double>(p98 - p02));

    // Gently stretch low-contrast histograms and balance exposure toward mid-tone
    double desired_contrast = std::clamp((220.0 / span - 1.0) * 42.0, 0.0, 38.0);
    double desired_exposure = std::clamp((126.0 - mean) / 145.0, -0.65, 0.85);
    double desired_shadows = (p02 < 24 && mean < 115.0) ? std::clamp((115.0 - mean) * 0.45, 0.0, 36.0) : 10.0;
    double desired_highlights = (p98 > 246) ? -18.0 : 0.0;

    out.exposure = static_cast<float>(std::round(desired_exposure * 20.0) / 20.0);
    out.contrast = static_cast<float>(std::round(desired_contrast));
    out.shadows = static_cast<float>(std::round(desired_shadows));
    out.highlights = static_cast<float>(std::round(desired_highlights));
    out.saturation = 14.0f;
    out.sharpen = 16.0f;
    out.brightness = 0.0f;
    return out;
}

SurfacePtr straighten_surface(SDL_Surface* src, float degrees) {
    if (!src) return nullptr;
    SurfacePtr owned;
    SDL_Surface* rgba = src;
    if (src->format->format != SDL_PIXELFORMAT_RGBA32) {
        owned = image_ops::to_rgba32(src);
        if (!owned) return nullptr;
        rgba = owned.get();
    }

    degrees = std::clamp(degrees, -15.0f, 15.0f);
    if (std::abs(degrees) < 0.02f) {
        return image_ops::to_rgba32(rgba);
    }

    const int w = rgba->w;
    const int h = rgba->h;
    const float rad = degrees * (kPi / 180.0f);
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    const float ac = std::abs(c);
    const float as = std::abs(s);

    // Exact maximal inscribed same-aspect rectangle scaling factor (zero black corners)
    const float fw = static_cast<float>(w);
    const float fh = static_cast<float>(h);
    const float k = std::min(fw / (fw * ac + fh * as), fh / (fw * as + fh * ac));

    SurfacePtr dst = create_rgba32(w, h);
    if (!dst) return nullptr;

    const auto* sp = static_cast<const uint8_t*>(rgba->pixels);
    auto* dp = static_cast<uint8_t*>(dst->pixels);
    const float cx = (fw - 1.0f) * 0.5f;
    const float cy = (fh - 1.0f) * 0.5f;

    for (int y = 0; y < h; ++y) {
        uint8_t* drow = dp + y * dst->pitch;
        const float dy = (static_cast<float>(y) - cy) * k;
        for (int x = 0; x < w; ++x) {
            const float dx = (static_cast<float>(x) - cx) * k;
            // Inverse rotate back into source image
            const float sx = cx + dx * c + dy * s;
            const float sy = cy - dx * s + dy * c;

            const int x0 = std::clamp(static_cast<int>(std::floor(sx)), 0, w - 1);
            const int y0 = std::clamp(static_cast<int>(std::floor(sy)), 0, h - 1);
            const int x1 = std::min(x0 + 1, w - 1);
            const int y1 = std::min(y0 + 1, h - 1);
            const float fx = std::clamp(sx - static_cast<float>(x0), 0.0f, 1.0f);
            const float fy = std::clamp(sy - static_cast<float>(y0), 0.0f, 1.0f);

            const uint8_t* p00 = sp + y0 * rgba->pitch + x0 * 4;
            const uint8_t* p10 = sp + y0 * rgba->pitch + x1 * 4;
            const uint8_t* p01 = sp + y1 * rgba->pitch + x0 * 4;
            const uint8_t* p11 = sp + y1 * rgba->pitch + x1 * 4;

            const float w00 = (1.0f - fx) * (1.0f - fy);
            const float w10 = fx * (1.0f - fy);
            const float w01 = (1.0f - fx) * fy;
            const float w11 = fx * fy;

            uint8_t* out = drow + x * 4;
            for (int ch = 0; ch < 4; ++ch) {
                float v = p00[ch] * w00 + p10[ch] * w10 + p01[ch] * w01 + p11[ch] * w11;
                out[ch] = clamp_u8(v);
            }
        }
    }

    return dst;
}

SurfacePtr process_color_and_tone(SDL_Surface* src, const EditParams& params) {
    if (!src) return nullptr;
    SurfacePtr owned;
    SDL_Surface* rgba = src;
    if (src->format->format != SDL_PIXELFORMAT_RGBA32) {
        owned = image_ops::to_rgba32(src);
        if (!owned) return nullptr;
        rgba = owned.get();
    }

    const int w = rgba->w;
    const int h = rgba->h;
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    const auto* sp = static_cast<const uint8_t*>(rgba->pixels);

    const bool use_exposure = std::abs(params.exposure) > 0.005f;
    const bool use_sh = (std::abs(params.shadows) > 0.5f || std::abs(params.highlights) > 0.5f);
    const bool use_sharpen = params.sharpen > 0.5f;
    const bool use_vignette = params.vignette > 0.5f;

    // Step 1: Optional luminance plane for local Shadows/Highlights & Unsharp Mask
    std::vector<float> luma_plane;
    std::vector<float> blur_sh;
    std::vector<float> blur_sharp;
    std::vector<float> scratch;

    if (use_sh || use_sharpen) {
        luma_plane.resize(n);
        for (int y = 0; y < h; ++y) {
            const uint8_t* srow = sp + y * rgba->pitch;
            float* lrow = luma_plane.data() + static_cast<size_t>(y) * w;
            for (int x = 0; x < w; ++x) {
                const uint8_t* px = srow + x * 4;
                lrow[x] = 0.2126f * px[0] + 0.7152f * px[1] + 0.0722f * px[2];
            }
        }
        if (use_sh) {
            int r_sh = std::clamp(std::max(w, h) / 64, 4, 24);
            box_blur_plane(luma_plane, blur_sh, scratch, w, h, r_sh);
        }
        if (use_sharpen) {
            int r_sp = std::clamp(std::max(w, h) / 500, 1, 3);
            box_blur_plane(luma_plane, blur_sharp, scratch, w, h, r_sp);
        }
    }

    SurfacePtr dst = create_rgba32(w, h);
    if (!dst) return nullptr;
    auto* dp = static_cast<uint8_t*>(dst->pixels);

    const ColorLuts& lut = luts();
    const float exp_mult = use_exposure ? std::pow(2.0f, std::clamp(params.exposure, -2.0f, 2.0f)) : 1.0f;
    const float bright = params.brightness * 1.28f;
    const float c_norm = std::clamp(params.contrast / 100.0f, -1.0f, 1.0f);
    const float contrast_factor = (c_norm >= 0.0f) ? (1.0f + c_norm * 1.5f) : (1.0f + c_norm * 0.85f);
    const float sat_factor = 1.0f + std::clamp(params.saturation / 100.0f, -1.0f, 1.0f);
    const float warm = std::clamp(params.warmth / 100.0f, -1.0f, 1.0f);
    const float warm_r = warm * 28.0f;
    const float warm_g = warm * 6.0f;
    const float warm_b = -warm * 28.0f;
    const float sh_amt = std::clamp(params.shadows / 100.0f, -1.0f, 1.0f);
    const float hi_amt = std::clamp(params.highlights / 100.0f, -1.0f, 1.0f);
    const float sharp_amt = std::clamp(params.sharpen / 100.0f, 0.0f, 1.0f) * 1.65f;
    const float vig_amt = std::clamp(params.vignette / 100.0f, 0.0f, 1.0f) * 0.72f;

    const float inv_hw = 2.0f / static_cast<float>(std::max(1, w));
    const float inv_hh = 2.0f / static_cast<float>(std::max(1, h));

    for (int y = 0; y < h; ++y) {
        const uint8_t* srow = sp + y * rgba->pitch;
        uint8_t* drow = dp + y * dst->pitch;
        const size_t row_off = static_cast<size_t>(y) * w;
        const float ny = (static_cast<float>(y) + 0.5f) * inv_hh - 1.0f;

        for (int x = 0; x < w; ++x) {
            const uint8_t* px = srow + x * 4;
            float r = static_cast<float>(px[0]);
            float g = static_cast<float>(px[1]);
            float b = static_cast<float>(px[2]);

            // 1. Linear-light photographic exposure
            if (use_exposure) {
                r = lut.to_srgb_255(lut.srgb_to_lin[px[0]] * exp_mult);
                g = lut.to_srgb_255(lut.srgb_to_lin[px[1]] * exp_mult);
                b = lut.to_srgb_255(lut.srgb_to_lin[px[2]] * exp_mult);
            }

            // 2. Local Shadows & Highlights recovery
            if (use_sh) {
                float bl = blur_sh[row_off + x] / 255.0f; // 0 (deep shadow) .. 1 (bright highlight)
                float shadow_mask = (1.0f - bl) * (1.0f - bl);
                float high_mask = bl * bl;
                float delta = shadow_mask * sh_amt * 72.0f + high_mask * hi_amt * 72.0f;
                r += delta;
                g += delta;
                b += delta;
            }

            // 3. Brightness & Warmth
            r += bright + warm_r;
            g += bright + warm_g;
            b += bright + warm_b;

            // 4. Contrast around mid-gray
            r = (r - 128.0f) * contrast_factor + 128.0f;
            g = (g - 128.0f) * contrast_factor + 128.0f;
            b = (b - 128.0f) * contrast_factor + 128.0f;

            // 5. Saturation
            if (std::abs(sat_factor - 1.0f) > 0.0001f) {
                const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
                r = luma + (r - luma) * sat_factor;
                g = luma + (g - luma) * sat_factor;
                b = luma + (b - luma) * sat_factor;
            }

            // 6. One-click Color Preset
            if (params.preset != PhotoPreset::Natural) {
                apply_preset_grade(params.preset, r, g, b);
            }

            // 7. Unsharp Mask Sharpening
            if (use_sharpen) {
                float detail = luma_plane[row_off + x] - blur_sharp[row_off + x];
                // Subtle threshold to avoid amplifying flat noise
                if (std::abs(detail) > 2.0f) {
                    float boost = detail * sharp_amt;
                    r += boost;
                    g += boost;
                    b += boost;
                }
            }

            // 8. Smooth radial vignette
            if (use_vignette) {
                const float nx = (static_cast<float>(x) + 0.5f) * inv_hw - 1.0f;
                const float r2 = std::min(2.0f, nx * nx + ny * ny);
                const float falloff = std::max(0.0f, r2 - 0.35f) / 1.65f;
                const float mult = 1.0f - vig_amt * falloff * falloff;
                r *= mult;
                g *= mult;
                b *= mult;
            }

            uint8_t* out = drow + x * 4;
            out[0] = clamp_u8(r);
            out[1] = clamp_u8(g);
            out[2] = clamp_u8(b);
            out[3] = px[3];
        }
    }

    return dst;
}

void EditHistory::reset(const EditParams& initial) {
    states_.clear();
    states_.push_back(initial);
    cursor_ = 0;
}

void EditHistory::push(const EditParams& state) {
    if (!states_.empty() && states_[cursor_] == state) return;
    if (cursor_ + 1 < states_.size()) {
        states_.erase(states_.begin() + static_cast<ptrdiff_t>(cursor_ + 1), states_.end());
    }
    states_.push_back(state);
    if (states_.size() > kMaxStates) {
        states_.erase(states_.begin());
    }
    cursor_ = states_.size() - 1;
}

const EditParams& EditHistory::undo() {
    if (cursor_ > 0) --cursor_;
    return states_[cursor_];
}

const EditParams& EditHistory::redo() {
    if (cursor_ + 1 < states_.size()) ++cursor_;
    return states_[cursor_];
}

const EditParams& EditHistory::current() const noexcept {
    return states_[cursor_];
}

} // namespace kujira::photo_engine
