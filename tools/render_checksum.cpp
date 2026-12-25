// render_checksum — pixel-checksum harness for render refactors (round-5, shortlist #5).
//
// Renders deterministic scenes per view under the dummy driver and prints
// FNV-1a over the ARGB8888 pixel buffer, one line per scene:
//
//   SDL_VIDEODRIVER=dummy build/render_checksum [--view gallery|topbar|lightbox]
//
// Run from the repo root (font paths are relative). Hashes are machine- and
// font-dependent — use them as before/after comparisons around a render
// carve (restore the old source, rebuild, diff), never as golden values.
// Scene sets mirror the one-off harnesses from rounds J3/J4/H1:
//   gallery:   5 scenes (plain grid, 40 items, section headers, select+file-manager, context menu)
//   topbar:    8 scenes (all chrome modes, edit strip, filter strip, open hamburger)
//   lightbox:  6 scenes (plain, info, crop, compare, context menu, loading)
// (19 scenes total)

#include "views/GalleryView.hpp"
#include "views/LightboxView.hpp"
#include "ui/TopBar.hpp"
#include "index/LibraryIndex.hpp"
#include "media/ThumbCache.hpp"
#include "ui/Theme.hpp"
#include "ui/FontManager.hpp"
#include "core/Types.hpp"
#include "platform/Platform.hpp"

#include "test_support.hpp"
#include "test_fixtures.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using namespace kujira;
namespace fs = std::filesystem;

namespace kujira_test {
int g_failures = 0; // test_support.hpp declares it; this tool never runs CHECKs but keeps the link honest
}

static unsigned long long checksum(SDL_Renderer* r, int w, int h) {
    const int pitch = w * 4;
    std::vector<unsigned char> buf(static_cast<size_t>(pitch) * h);
    if (SDL_RenderReadPixels(r, nullptr, SDL_PIXELFORMAT_ARGB8888, buf.data(), pitch) != 0) {
        std::printf("READPIXELS-FAIL %s\n", SDL_GetError());
        return 0;
    }
    unsigned long long hsh = 1469598103934665603ULL;
    for (size_t i = 0; i < buf.size(); ++i) {
        hsh ^= buf[i];
        hsh *= 1099511628211ULL;
    }
    return hsh;
}

// ---------------------------------------------------------------- gallery --

static std::vector<GalleryItem> make_items(int n, bool with_headers) {
    std::vector<GalleryItem> items;
    for (int i = 0; i < n; ++i) {
        GalleryItem it;
        it.kind = ItemKind::Image;
        it.name = "IMG_" + std::to_string(i + 1) + ".jpg";
        it.path = fs::path("/virtual/gallery") / it.name;
        it.date_taken = 1717200000 + i * 3600;
        it.mtime = it.date_taken;
        it.file_size = 100000 + i;
        if (with_headers && i % 10 == 0) it.section_header = "June 2024";
        items.push_back(std::move(it)); // no previews -> deterministic placeholders
    }
    return items;
}

static void run_gallery() {
    SDL_Window* w = SDL_CreateWindow("cs", 0, 0, 1000, 800, SDL_WINDOW_HIDDEN);
    SDL_Renderer* r = SDL_CreateRenderer(w, -1, SDL_RENDERER_SOFTWARE);
    FontManager fm;
    fm.init("assets/fonts/LiberationSans-Regular.ttf");
    ThumbCache cache(fs::temp_directory_path() / "kujira_checksum_cache", 64, 2);
    const Rect vp{0, 54, 1000, 746};
    const ThemePalette& theme = theme_palette(ThemeMode::DarkOcean);

    // scene0: 4 items — fits the viewport, no scrollbar
    {
        GalleryView gv;
        gv.set_items(make_items(4, false), true);
        gv.update(0.05, vp);
        gv.render(r, vp, theme, fm, cache);
        std::printf("gallery scene0 %llu\n", checksum(r, 1000, 800));
    }
    // scene1: plain 40-item grid
    {
        GalleryView gv;
        gv.set_items(make_items(40, false), true);
        gv.update(0.05, vp);
        gv.render(r, vp, theme, fm, cache);
        std::printf("gallery scene1 %llu\n", checksum(r, 1000, 800));
    }
    // scene2: section headers enabled
    {
        GalleryView gv;
        gv.set_use_item_sections(true);
        gv.set_items(make_items(40, true), true);
        gv.update(0.05, vp);
        gv.render(r, vp, theme, fm, cache);
        std::printf("gallery scene2 %llu\n", checksum(r, 1000, 800));
    }
    // scene3: selection overlay + file-manager mode
    {
        GalleryView gv;
        gv.set_file_manager_mode(true);
        gv.set_items(make_items(25, false), true);
        gv.select_all();
        gv.update(0.05, vp);
        gv.render(r, vp, theme, fm, cache);
        std::printf("gallery scene3 %llu\n", checksum(r, 1000, 800));
    }
    // scene4: context menu open (right-click over an item) — danger-row colors
    {
        GalleryView gv;
        gv.set_items(make_items(40, false), true);
        gv.update(0.05, vp);
        SDL_Event e{};
        e.type = SDL_MOUSEBUTTONDOWN;
        e.button.button = SDL_BUTTON_RIGHT;
        e.button.x = 200;
        e.button.y = 200;
        gv.handle_event(e, vp);
        gv.render(r, vp, theme, fm, cache);
        std::printf("gallery scene4 %llu\n", checksum(r, 1000, 800));
    }

    fm.shutdown();
    SDL_DestroyRenderer(r);
    SDL_DestroyWindow(w);
}

// ----------------------------------------------------------------- topbar --

static void shoot_topbar(SDL_Renderer* r, TopBar& tb, FontManager& fm, const ThemePalette& theme,
                         int w, int scene) {
    tb.layout(w, fm);
    tb.render(r, theme, fm);
    std::printf("topbar scene%d %llu\n", scene, checksum(r, w, 160));
}

// Click-sweep until a popover opens (buttons live at layout-derived positions).
static void open_menu_by_click(TopBar& tb, int w) {
    for (int x = w - 8; x > 0; x -= 8) {
        SDL_Event down{};
        down.type = SDL_MOUSEBUTTONDOWN;
        down.button.x = x;
        down.button.y = 27;
        down.button.button = SDL_BUTTON_LEFT;
        SDL_Event up = down;
        up.type = SDL_MOUSEBUTTONUP;
        tb.handle_event(down);
        tb.handle_event(up);
        if (tb.dropdown_open()) return;
    }
}

static void run_topbar() {
    SDL_Window* w = SDL_CreateWindow("cs", 0, 0, 1280, 160, SDL_WINDOW_HIDDEN);
    SDL_Renderer* r = SDL_CreateRenderer(w, -1, SDL_RENDERER_SOFTWARE);
    FontManager fm;
    fm.init("assets/fonts/LiberationSans-Regular.ttf");
    const ThemePalette& theme = theme_palette(ThemeMode::DarkOcean);
    const int W = 1280;
    int scene = 0;

    // scene0: GalleryRoot baseline
    {
        TopBar tb;
        tb.set_mode(TopBarMode::GalleryRoot);
        tb.set_title("Kujira", "42 items");
        tb.set_sort_mode(SortMode::Name, false);
        tb.set_folder_mode(FolderDisplayMode::Card);
        tb.set_gallery_has_images(true);
        tb.set_roots({"/vault/pics", "/vault/archive"}, {2, 3}, 0, 2, 1);
        shoot_topbar(r, tb, fm, theme, W, scene++);
    }
    // scene1: GallerySelect with selections
    {
        TopBar tb;
        tb.set_mode(TopBarMode::GallerySelect);
        tb.set_title("Kujira", "42 items");
        tb.set_select_count(3);
        tb.set_sort_mode(SortMode::Date, true);
        shoot_topbar(r, tb, fm, theme, W, scene++);
    }
    // scene2: Import with progress + devices
    {
        TopBar tb;
        tb.set_mode(TopBarMode::Import);
        platform::MediaDevice dev;
        dev.id = "dev1";
        dev.name = "SD CARD";
        dev.mount_path = "/run/media/sd";
        tb.set_detected_devices({dev});
        tb.set_import_state(5, "/vault/imported", true, ImportNaming::YearMonthDay,
                            true, 3, 10, false, 0.0);
        shoot_topbar(r, tb, fm, theme, W, scene++);
    }
    // scene3: Lightbox
    {
        TopBar tb;
        tb.set_mode(TopBarMode::Lightbox);
        tb.set_title("fin-whale-1.jpg", "2024-06-01");
        tb.set_favorite_active(true);
        tb.set_info_active(false);
        tb.set_slideshow_state(false, 5);
        shoot_topbar(r, tb, fm, theme, W, scene++);
    }
    // scene4: Lightbox with edit strip open
    {
        TopBar tb;
        tb.set_mode(TopBarMode::Lightbox);
        tb.set_edit_open(true);
        EditParams params;
        params.brightness = 10.0f;
        tb.sync_edit_params(params);
        shoot_topbar(r, tb, fm, theme, W, scene++);
    }
    // scene5: StripReader
    {
        TopBar tb;
        tb.set_mode(TopBarMode::StripReader);
        tb.set_title("184.cbz", "page 3 / 18");
        tb.set_reader_zoom(1.5f);
        tb.set_reader_options(StripDirection::HorizontalRTL, 12);
        tb.set_chapter_nav(true, true);
        shoot_topbar(r, tb, fm, theme, W, scene++);
    }
    // scene6: GalleryRoot with filter strip
    {
        TopBar tb;
        tb.set_mode(TopBarMode::GalleryRoot);
        tb.set_title("Kujira", "42 items");
        tb.set_filter_state(true, "whale", GalleryFilterKind::Photos, 7, 42);
        shoot_topbar(r, tb, fm, theme, W, scene++);
    }
    // scene7: GalleryRoot with hamburger menu popover open
    {
        TopBar tb;
        tb.set_mode(TopBarMode::GalleryRoot);
        tb.set_title("Kujira", "42 items");
        tb.layout(W, fm); // button rects must exist before clicking
        open_menu_by_click(tb, W);
        shoot_topbar(r, tb, fm, theme, W, scene++);
    }

    fm.shutdown();
    SDL_DestroyRenderer(r);
    SDL_DestroyWindow(w);
}

// --------------------------------------------------------------- lightbox --

static void run_lightbox() {
    fixtures::library();
    fixtures::RenderContext rc("lb_cs", 1000, 800);
    if (!rc.valid()) return;
    fixtures::TestFonts tfm;
    const ThemePalette& theme = theme_palette(ThemeMode::DarkOcean);
    const Rect vp{0, 0, 1000, 800};
    ThumbCache cache(std::filesystem::temp_directory_path() / "lb_cs_cache", 32, 1);

    auto imgs = LibraryIndex::list_directory_images(fixtures::library().root);

    // Sleep between updates or the decode worker starves and the checksum
    // drifts run-to-run (the lesson from the H1 harness).
    auto load_all = [](LightboxView& lb, SDL_Renderer* ren) {
        for (int w = 0; w < 120 && lb.is_loading(); ++w) {
            lb.update(0.016, ren);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        lb.update(0.016, ren);
    };
    int scene = 0;

    // scene0: plain loaded image
    {
        LightboxView lb;
        lb.open(imgs, 0);
        load_all(lb, rc.renderer);
        lb.render(rc.renderer, vp, theme, tfm.fonts, cache);
        std::printf("lightbox scene%d %llu\n", scene++, checksum(rc.renderer, vp.w, vp.h));
    }
    // scene1: info popover open
    {
        LightboxView lb;
        lb.open(imgs, 0);
        load_all(lb, rc.renderer);
        lb.set_info_open(true);
        lb.render(rc.renderer, vp, theme, tfm.fonts, cache);
        std::printf("lightbox scene%d %llu\n", scene++, checksum(rc.renderer, vp.w, vp.h));
    }
    // scene2: crop mode
    {
        LightboxView lb;
        lb.open(imgs, 0);
        load_all(lb, rc.renderer);
        lb.set_crop_mode(true);
        lb.render(rc.renderer, vp, theme, tfm.fonts, cache);
        std::printf("lightbox scene%d %llu\n", scene++, checksum(rc.renderer, vp.w, vp.h));
    }
    // scene3: compare original
    {
        LightboxView lb;
        lb.open(imgs, 0);
        load_all(lb, rc.renderer);
        lb.set_compare_original(true);
        lb.render(rc.renderer, vp, theme, tfm.fonts, cache);
        std::printf("lightbox scene%d %llu\n", scene++, checksum(rc.renderer, vp.w, vp.h));
    }
    // scene4: context menu open
    {
        LightboxView lb;
        lb.open(imgs, 0);
        load_all(lb, rc.renderer);
        SDL_Event e{};
        e.type = SDL_MOUSEBUTTONDOWN;
        e.button.button = SDL_BUTTON_RIGHT;
        e.button.x = 500;
        e.button.y = 400;
        lb.handle_event(e, vp);
        lb.render(rc.renderer, vp, theme, tfm.fonts, cache);
        std::printf("lightbox scene%d %llu\n", scene++, checksum(rc.renderer, vp.w, vp.h));
    }
    // scene5: nothing loaded — "loading" text only
    {
        LightboxView lb;
        lb.render(rc.renderer, vp, theme, tfm.fonts, cache);
        std::printf("lightbox scene%d %llu\n", scene++, checksum(rc.renderer, vp.w, vp.h));
    }

    fixtures::cleanup();
    tfm.fonts.shutdown(); // before TTF_Quit: ~TestFonts would close fonts on a closed lib
}

// ------------------------------------------------------------------- main --

int main(int argc, char* argv[]) {
    std::string view = "all";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--view" && i + 1 < argc) view = argv[++i];
    }

    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    IMG_Init(IMG_INIT_JPG | IMG_INIT_PNG);
    TTF_Init();

    if (view == "gallery" || view == "all") run_gallery();
    if (view == "topbar" || view == "all") run_topbar();
    if (view == "lightbox" || view == "all") run_lightbox();

    TTF_Quit();
    SDL_Quit();
    return 0;
}