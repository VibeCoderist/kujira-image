#pragma once

#include "core/Types.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

#include <filesystem>
#include <string>
#include <unordered_map>

namespace kujira {

class FontManager {
public:
    FontManager() = default;
    ~FontManager();

    FontManager(const FontManager&) = delete;
    FontManager& operator=(const FontManager&) = delete;

    bool init(const std::filesystem::path& font_path = {});
    void shutdown();
    bool is_ready() const noexcept { return !font_path_.empty(); }
    const std::filesystem::path& font_path() const noexcept { return font_path_; }

    void measure(const std::string& text, int pt_size, int& out_w, int& out_h);

    void draw_text(SDL_Renderer* renderer,
                   const std::string& text,
                   int x,
                   int y,
                   int pt_size,
                   Color color);

    void draw_text_f(SDL_Renderer* renderer,
                     const std::string& text,
                     float x,
                     float y,
                     int pt_size,
                     Color color);

    // Draws text clipped with "..." if it exceeds max_width.
    void draw_text_ellipsized(SDL_Renderer* renderer,
                              const std::string& text,
                              int x,
                              int y,
                              int max_width,
                              int pt_size,
                              Color color);

    void draw_text_ellipsized_f(SDL_Renderer* renderer,
                                const std::string& text,
                                float x,
                                float y,
                                int max_width,
                                int pt_size,
                                Color color);

    void clear_texture_cache();

private:
    struct CachedText {
        SDL_Texture* texture = nullptr;
        int w = 0;
        int h = 0;
    };

    struct CachedSize {
        int w = 0;
        int h = 0;
    };

    TTF_Font* get_font(int pt_size);
    const std::string& ellipsize_cached(const std::string& text, int max_width, int pt_size);

    std::filesystem::path font_path_;
    std::unordered_map<int, TTF_Font*> fonts_;
    std::unordered_map<std::string, CachedText> cache_;
    std::unordered_map<std::string, CachedSize> measure_cache_;
    std::unordered_map<std::string, std::string> ellipsize_cache_;
    static constexpr size_t kMaxCachedEntries = 512;
    static constexpr size_t kMaxMetricEntries = 1024;
};

} // namespace kujira
