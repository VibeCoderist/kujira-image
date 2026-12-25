#pragma once

// Shared test-suite plumbing: failure counter, CHECK macro, and small helpers
// used across the group files (test_index.cpp / test_media.cpp / test_views.cpp).

#include "miniz.h"
#include "ui/FontManager.hpp"
#include "ui/Theme.hpp"

#include <SDL2/SDL.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace kujira_test {
extern int g_failures; // defined in test_main.cpp
}
namespace fs = std::filesystem;

#define CHECK(expr)                                                                             \
    do {                                                                                        \
        if (!(expr)) {                                                                        \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #expr);           \
            ++kujira_test::g_failures;                                                       \
        }                                                                                   \
    } while (0)

// Run one test group and report it. The [PASS] line is printed unconditionally
// (matching the historical per-group printf); CHECK counts failures independently.
inline void run_group(const char* name, void (*fn)()) {
    fn();
    std::printf("[PASS] %s\n", name);
}

// The suite's pump idiom: run `frames` iterations of `step` (view update/render loops).
template <typename Fn>
void pump(int frames, Fn&& step) {
    for (int i = 0; i < frames; ++i) step(i);
}

namespace fixtures {

// RAII hidden window + software renderer for tests that exercise view rendering.
struct RenderContext {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;

    RenderContext(const char* name, int w, int h) {
        window = SDL_CreateWindow(name, 0, 0, w, h, SDL_WINDOW_HIDDEN);
        if (window) {
            renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
        }
    }
    ~RenderContext() {
        if (renderer) SDL_DestroyRenderer(renderer);
        if (window) SDL_DestroyWindow(window);
    }
    RenderContext(const RenderContext&) = delete;
    RenderContext& operator=(const RenderContext&) = delete;

    bool valid() const noexcept { return window && renderer; }
};

// RAII FontManager: init() runs in the constructor, shutdown happens on destruction.
struct TestFonts {
    kujira::FontManager fonts;
    bool ready = false;

    explicit TestFonts(const std::filesystem::path& font_path = {}) {
        ready = fonts.init(font_path);
    }
};

// The dark palette used by nearly every render test — named once, here.
inline const kujira::ThemePalette& dark_palette() {
    return kujira::theme_palette(kujira::ThemeMode::DarkOcean);
}

} // namespace fixtures

// Writes a zip/cbz with arbitrary (name, bytes) entries — used for edge-case archives.
inline bool write_zip_with_entries(
    const fs::path& out_path,
    const std::vector<std::pair<std::string, std::vector<uint8_t>>>& entries) {
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) return false;
    bool ok = true;
    for (const auto& [name, bytes] : entries) {
        ok = mz_zip_writer_add_mem(&zip, name.c_str(), bytes.data(), bytes.size(),
                                   MZ_BEST_SPEED) == MZ_TRUE;
        if (!ok) break;
    }
    void* buffer = nullptr;
    size_t size = 0;
    if (ok) ok = mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size) == MZ_TRUE;
    if (ok && buffer && size > 0) {
        std::ofstream out(out_path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(buffer), static_cast<std::streamsize>(size));
        ok = out.good();
    }
    if (buffer) mz_free(buffer);
    mz_zip_writer_end(&zip);
    return ok;
}

// 4x4 animated GIF (3 frames, 100 ms each) generated with Pillow, embedded as base64.
inline constexpr const char* kAnimGifBase64 =
    "R0lGODlhBAAEAIEAAP///wAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQACgAAACwAAAAABAAEAAAICQABCBxIsCCAgAAh"
    "+QQBCgABACwAAAAABAAEAIEAAAAAAAAAAAAAAAAICQABCBxIsCCAgAAh+QQBCgACACwAAAAABAAEAIH///8AAAAAAAAAAAA"
    "ICQABCBxIsCCAgAA7";
