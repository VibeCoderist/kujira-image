#include "ui/FontManager.hpp"
#include "platform/PlatformSystem.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <vector>

namespace kujira {

FontManager::~FontManager() {
    shutdown();
}

bool FontManager::init(const std::filesystem::path& font_path) {
    shutdown();
    font_path_ = font_path.empty() ? platform::find_ui_font_path() : font_path;
    if (font_path_.empty()) return false;
    return get_font(15) != nullptr;
}

void FontManager::shutdown() {
    clear_texture_cache();
    measure_cache_.clear();
    ellipsize_cache_.clear();
    for (auto& [sz, font] : fonts_) {
        if (font) TTF_CloseFont(font);
    }
    fonts_.clear();
    font_path_.clear();
}

TTF_Font* FontManager::get_font(int pt_size) {
    pt_size = std::clamp(pt_size, 9, 48);
    if (auto it = fonts_.find(pt_size); it != fonts_.end()) {
        return it->second;
    }
    if (font_path_.empty()) return nullptr;

    TTF_Font* f = TTF_OpenFont(path_to_utf8(font_path_).c_str(), pt_size);
    if (!f) return nullptr;
    TTF_SetFontHinting(f, TTF_HINTING_LIGHT);
    fonts_[pt_size] = f;
    return f;
}

void FontManager::measure(const std::string& text, int pt_size, int& out_w, int& out_h) {
    out_w = 0;
    out_h = 0;
    if (text.empty()) return;
    pt_size = std::clamp(pt_size, 9, 48);

    std::string mkey;
    mkey.reserve(text.size() + 6);
    mkey.append(std::to_string(pt_size));
    mkey.push_back('|');
    mkey.append(text);

    if (auto it = measure_cache_.find(mkey); it != measure_cache_.end()) {
        out_w = it->second.w;
        out_h = it->second.h;
        return;
    }

    TTF_Font* f = get_font(pt_size);
    if (!f) return;
    TTF_SizeUTF8(f, text.c_str(), &out_w, &out_h);
    if (measure_cache_.size() >= kMaxMetricEntries) {
        measure_cache_.clear();
    }
    measure_cache_.emplace(std::move(mkey), CachedSize{out_w, out_h});
}

void FontManager::draw_text(SDL_Renderer* renderer,
                            const std::string& text,
                            int x,
                            int y,
                            int pt_size,
                            Color color) {
    draw_text_f(renderer, text, static_cast<float>(x), static_cast<float>(y), pt_size, color);
}

void FontManager::draw_text_f(SDL_Renderer* renderer,
                              const std::string& text,
                              float x,
                              float y,
                              int pt_size,
                              Color color) {
    if (!renderer || text.empty()) return;
    TTF_Font* f = get_font(pt_size);
    if (!f) return;

    // Cache key excludes alpha: textures are rendered at full alpha and the requested
    // alpha is applied per draw (SDL_SetTextureAlphaMod). Fading toasts therefore reuse
    // one texture per (size, rgb, text) instead of re-rendering per alpha step.
    std::string key;
    key.reserve(text.size() + 24);
    key.append(std::to_string(pt_size));
    key.push_back('|');
    key.append(std::to_string(color.r));
    key.push_back(',');
    key.append(std::to_string(color.g));
    key.push_back(',');
    key.append(std::to_string(color.b));
    key.push_back('|');
    key.append(text);

    auto it = cache_.find(key);
    if (it == cache_.end()) {
        if (cache_.size() >= kMaxCachedEntries) {
            clear_texture_cache();
        }
        SDL_Surface* raw = TTF_RenderUTF8_Blended(f, text.c_str(), [&color]() {
            Color full = color;
            full.a = 255;
            return full.to_sdl();
        }());
        if (!raw) {
            static bool logged_ttf_err = false;
            if (!logged_ttf_err) {
                logged_ttf_err = true;
                std::fprintf(stderr, "Kujira: TTF_RenderUTF8_Blended failed: %s\n", TTF_GetError());
            }
            return;
        }
        // Convert to standard RGBA32 (matching ThumbCache/Lightbox textures) for consistent
        // alpha blending across Linux OpenGL, Windows Direct3D, and Wine wined3d renderers.
        SDL_Surface* rgba = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
        SDL_Surface* upload = rgba ? rgba : raw;
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
        SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer, upload);
        int w = upload->w;
        int h = upload->h;
        if (rgba) SDL_FreeSurface(rgba);
        SDL_FreeSurface(raw);
        if (!tex) {
            static bool logged_tex_err = false;
            if (!logged_tex_err) {
                logged_tex_err = true;
                std::fprintf(stderr, "Kujira: Font texture creation failed: %s\n", SDL_GetError());
            }
            return;
        }
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        auto [inserted, _] = cache_.emplace(std::move(key), CachedText{tex, w, h});
        it = inserted;
    }

    // Per-draw alpha modulation (draws are sequential on the main thread, so the
    // per-texture alpha state is safe across cached entries with different alphas).
    SDL_SetTextureAlphaMod(it->second.texture, color.a);

    SDL_FRect dst{x, y, static_cast<float>(it->second.w), static_cast<float>(it->second.h)};
    SDL_RenderCopyF(renderer, it->second.texture, nullptr, &dst);
}

const std::string& FontManager::ellipsize_cached(const std::string& text,
                                                 int max_width,
                                                 int pt_size) {
    pt_size = std::clamp(pt_size, 9, 48);
    std::string ekey;
    ekey.reserve(text.size() + 14);
    ekey.append(std::to_string(pt_size));
    ekey.push_back('|');
    ekey.append(std::to_string(max_width));
    ekey.push_back('|');
    ekey.append(text);

    if (auto it = ellipsize_cache_.find(ekey); it != ellipsize_cache_.end()) {
        return it->second;
    }

    int w = 0, h = 0;
    measure(text, pt_size, w, h);
    std::string result;
    if (w <= max_width) {
        result = text;
    } else {
        // Collect valid UTF-8 codepoint boundary byte offsets so binary search
        // can never split a multi-byte sequence or stall with mid == lo.
        std::vector<size_t> cuts;
        cuts.reserve(text.size() + 1);
        cuts.push_back(0);
        for (size_t i = 1; i <= text.size(); ++i) {
            if (i == text.size() || (static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) {
                cuts.push_back(i);
            }
        }

        const std::string dots = "...";
        size_t lo = 0;
        size_t hi = cuts.size() - 1;
        while (lo < hi) {
            size_t mid = (lo + hi + 1) / 2;
            std::string cand = text.substr(0, cuts[mid]) + dots;
            int cw = 0, ch = 0;
            measure(cand, pt_size, cw, ch);
            if (cw <= max_width) {
                lo = mid;
            } else {
                hi = mid - 1;
            }
        }
        result = (lo > 0) ? (text.substr(0, cuts[lo]) + dots) : dots;
    }

    if (ellipsize_cache_.size() >= kMaxMetricEntries) {
        ellipsize_cache_.clear();
    }
    auto [inserted, _] = ellipsize_cache_.emplace(std::move(ekey), std::move(result));
    return inserted->second;
}

void FontManager::draw_text_ellipsized(SDL_Renderer* renderer,
                                       const std::string& text,
                                       int x,
                                       int y,
                                       int max_width,
                                       int pt_size,
                                       Color color) {
    draw_text_ellipsized_f(renderer, text, static_cast<float>(x), static_cast<float>(y),
                           max_width, pt_size, color);
}

void FontManager::draw_text_ellipsized_f(SDL_Renderer* renderer,
                                         const std::string& text,
                                         float x,
                                         float y,
                                         int max_width,
                                         int pt_size,
                                         Color color) {
    if (!renderer || text.empty() || max_width <= 8) return;
    const std::string& final_str = ellipsize_cached(text, max_width, pt_size);
    draw_text_f(renderer, final_str, x, y, pt_size, color);
}

void FontManager::clear_texture_cache() {
    for (auto& [k, v] : cache_) {
        if (v.texture) SDL_DestroyTexture(v.texture);
    }
    cache_.clear();
}

} // namespace kujira
