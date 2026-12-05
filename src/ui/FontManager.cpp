#include "ui/FontManager.hpp"
#include "platform/Platform.hpp"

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
    TTF_Font* f = get_font(pt_size);
    if (!f) return;
    TTF_SizeUTF8(f, text.c_str(), &out_w, &out_h);
}

void FontManager::draw_text(SDL_Renderer* renderer,
                            const std::string& text,
                            int x,
                            int y,
                            int pt_size,
                            Color color) {
    if (!renderer || text.empty()) return;
    TTF_Font* f = get_font(pt_size);
    if (!f) return;

    std::string key;
    key.reserve(text.size() + 24);
    key.append(std::to_string(pt_size));
    key.push_back('|');
    key.append(std::to_string(color.r));
    key.push_back(',');
    key.append(std::to_string(color.g));
    key.push_back(',');
    key.append(std::to_string(color.b));
    key.push_back(',');
    key.append(std::to_string(color.a));
    key.push_back('|');
    key.append(text);

    auto it = cache_.find(key);
    if (it == cache_.end()) {
        if (cache_.size() >= kMaxCachedEntries) {
            clear_texture_cache();
        }
        SDL_Surface* raw = TTF_RenderUTF8_Blended(f, text.c_str(), color.to_sdl());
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
        if (color.a < 255) {
            SDL_SetTextureAlphaMod(tex, color.a);
        }
        auto [inserted, _] = cache_.emplace(std::move(key), CachedText{tex, w, h});
        it = inserted;
    }

    SDL_Rect dst{x, y, it->second.w, it->second.h};
    SDL_RenderCopy(renderer, it->second.texture, nullptr, &dst);
}

void FontManager::draw_text_ellipsized(SDL_Renderer* renderer,
                                       const std::string& text,
                                       int x,
                                       int y,
                                       int max_width,
                                       int pt_size,
                                       Color color) {
    if (!renderer || text.empty() || max_width <= 8) return;
    int w = 0, h = 0;
    measure(text, pt_size, w, h);
    if (w <= max_width) {
        draw_text(renderer, text, x, y, pt_size, color);
        return;
    }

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

    std::string final_str = (lo > 0) ? (text.substr(0, cuts[lo]) + dots) : dots;
    draw_text(renderer, final_str, x, y, pt_size, color);
}

void FontManager::clear_texture_cache() {
    for (auto& [k, v] : cache_) {
        if (v.texture) SDL_DestroyTexture(v.texture);
    }
    cache_.clear();
}

} // namespace kujira
