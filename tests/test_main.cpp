#include "core/Favorites.hpp"
#include "core/FramePacer.hpp"
#include "core/I18n.hpp"
#include "core/NaturalSort.hpp"
#include "core/ReadingProgress.hpp"
#include "core/Settings.hpp"
#include "core/Types.hpp"
#include "core/Utf8.hpp"
#include "index/DirectoryMonitor.hpp"
#include "index/Importer.hpp"
#include "index/LibraryIndex.hpp"
#include "index/ZipArchive.hpp"
#include "media/Exif.hpp"
#include "media/ImageOps.hpp"
#include "media/PhotoEngine.hpp"
#include "media/ThumbCache.hpp"
#include "platform/Platform.hpp"
#include "ui/FontManager.hpp"
#include "ui/Theme.hpp"
#include "ui/TopBar.hpp"
#include "ui/VectorIcons.hpp"
#include "views/GalleryView.hpp"
#include "views/LightboxView.hpp"
#include "views/StripReaderView.hpp"

#include "test_fixtures.hpp"

#include "miniz.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace kujira;
namespace fs = std::filesystem;

namespace {

int g_failures = 0;

#define CHECK(expr)                                                                             \
    do {                                                                                        \
        if (!(expr)) {                                                                          \
            std::fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, #expr);              \
            ++g_failures;                                                                       \
        }                                                                                       \
    } while (0)

// Writes a zip/cbz with arbitrary (name, bytes) entries — used for edge-case archives.
bool write_zip_with_entries(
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
const char* kAnimGifBase64 =
    "R0lGODlhBAAEAIEAAP///wAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQACgAAACwAAAAABAAEAAAICQABCBxIsCCAgAAh"
    "+QQBCgABACwAAAAABAAEAIEAAAAAAAAAAAAAAAAICQABCBxIsCCAgAAh+QQBCgACACwAAAAABAAEAIH///8AAAAAAAAAAAA"
    "ICQABCBxIsCCAgAA7";

void test_natural_sort() {
    std::vector<std::string> names = {"10.webp", "2.webp", "1.webp", "20.webp", "3.webp", "11.webp"};
    std::sort(names.begin(), names.end(), natural_less);
    CHECK(names[0] == "1.webp");
    CHECK(names[1] == "2.webp");
    CHECK(names[2] == "3.webp");
    CHECK(names[3] == "10.webp");
    CHECK(names[4] == "11.webp");
    CHECK(names[5] == "20.webp");

    CHECK(natural_less("Chapter 2", "chapter 12"));
    CHECK(natural_less("img_009.jpg", "img_10.jpg"));
    CHECK(is_supported_image_name("whale.JPG"));
    CHECK(is_supported_image_name("page.webp"));
    CHECK(!is_supported_image_name("readme.txt"));
    CHECK(is_supported_archive_extension(fs::path("184.cbz")));
    CHECK(is_supported_archive_extension(fs::path("manga.ZIP")));
    std::printf("[PASS] test_natural_sort\n");
}

void test_settings_roundtrip() {
    fs::path tmp = fs::temp_directory_path() / "kujira_test_settings.ini";
    std::error_code ec;
    fs::remove(tmp, ec);

    Settings s;
    s.theme = ThemeMode::LightSeaMist;
    s.sort_mode = SortMode::Date;
    s.sort_reversed = true;
    s.language = "nb";
    s.folder_mode = FolderDisplayMode::Flat;
    s.frameless_gallery_tiles = true;
    s.thumb_size = 280;
    s.strip_zoom = 1.45f;
    s.strip_direction = StripDirection::Horizontal;
    s.strip_manga_rtl = true;
    s.strip_page_margin = 24;
    s.reverse_scroll = true;
    s.reverse_zoom = true;
    s.touch_momentum = 2.2f;
    s.remember_light_level = false;
    s.strip_dimmer = 90;
    s.window_width = 1440;
    s.window_height = 900;
    s.add_directory(fixtures::library().root);
    s.add_directory(fixtures::library().root); // duplicate ignored
    CHECK(s.indexed_dirs.size() == 1);
    s.add_directory(fs::temp_directory_path());
    CHECK(s.indexed_dirs.size() == 2);
    s.active_root_index = 1;
    CHECK(s.save(tmp));

    Settings loaded;
    CHECK(loaded.load(tmp));
    CHECK(loaded.theme == ThemeMode::LightSeaMist);
    CHECK(loaded.sort_mode == SortMode::Date);
    CHECK(loaded.sort_reversed == true);
    CHECK(loaded.language == "nb");
    CHECK(loaded.folder_mode == FolderDisplayMode::Flat);
    CHECK(loaded.frameless_gallery_tiles == true);
    CHECK(loaded.thumb_size == 280);
    CHECK(std::abs(loaded.strip_zoom - 1.45f) < 0.01f);
    CHECK(loaded.strip_direction == StripDirection::Horizontal);
    CHECK(loaded.strip_manga_rtl == true);
    CHECK(loaded.strip_page_margin == 24);
    CHECK(loaded.reverse_scroll == true);
    CHECK(loaded.reverse_zoom == true);
    CHECK(std::abs(loaded.touch_momentum - 2.2f) < 0.01f);
    CHECK(loaded.remember_light_level == false);
    CHECK(loaded.strip_dimmer == 0); // Not preserved when toggle is off
    CHECK(loaded.window_width == 1440);
    CHECK(loaded.window_height == 900);
    CHECK(loaded.indexed_dirs.size() == 2);
    CHECK(loaded.active_root_index == 1);

    // When remember_light_level is enabled, strip_dimmer IS preserved
    loaded.remember_light_level = true;
    loaded.strip_dimmer = 110;
    CHECK(loaded.save(tmp));
    Settings loaded2;
    CHECK(loaded2.load(tmp));
    CHECK(loaded2.remember_light_level == true);
    CHECK(loaded2.strip_dimmer == 110);

    CHECK(loaded.remove_directory(1));
    CHECK(loaded.indexed_dirs.size() == 1);
    CHECK(loaded.active_root_index == -1);

    fs::remove(tmp, ec);
    std::printf("[PASS] test_settings_roundtrip\n");
}

void test_strip_reader_anchored_zoom() {
    fs::path pics_dir = fixtures::library().root;
    auto pages = LibraryIndex::list_archive_images(pics_dir / "184.cbz");
    CHECK(pages.size() == 18);

    SDL_Window* win = SDL_CreateWindow("strip_test", 0, 0, 1000, 800, SDL_WINDOW_HIDDEN);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    CHECK(win && ren);

    {
        FontManager fm;
        StripReaderView view;
        Rect vp{0, 54, 1000, 746};
        view.open("184", pages, 1.0f, 0);

        // Scroll down to around page 7 using PageDown events
        SDL_Event kd{};
        kd.type = SDL_KEYDOWN;
        kd.key.keysym.sym = SDLK_PAGEDOWN;
        for (int i = 0; i < 14; ++i) {
            view.handle_event(kd, vp);
        }
        view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
        int page_before = view.current_page_one_based();
        CHECK(page_before >= 5);

        // Zoom in sharply (1.0 -> 2.0) and verify we stay on the same page!
        view.set_zoom(2.0f, vp, vp.h * 0.35, false);
        view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
        int page_after_in = view.current_page_one_based();
        CHECK(page_after_in == page_before);

        // Zoom out sharply (2.0 -> 0.55) and verify we STILL stay on the same page!
        view.set_zoom(0.55f, vp, vp.h * 0.35, false);
        view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
        int page_after_out = view.current_page_one_based();
        CHECK(page_after_out == page_before);

        // Switch to Horizontal comic mode + custom 24px page margin and verify page stays anchored!
        view.set_page_margin(24);
        CHECK(view.page_margin() == 24);
        view.set_direction(StripDirection::Horizontal);
        CHECK(view.direction() == StripDirection::Horizontal);
        view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
        int page_horiz = view.current_page_one_based();
        CHECK(page_horiz == page_before);

        // Anchored zoom in Horizontal mode preserves current page
        view.set_zoom(1.5f, vp, vp.w * 0.5, false);
        view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
        CHECK(view.current_page_one_based() == page_horiz);

        // Right-to-Left (Manga) horizontal mode + jump_to_page
        view.set_direction(StripDirection::HorizontalRTL);
        CHECK(view.direction() == StripDirection::HorizontalRTL);
        view.jump_to_page(10);
        view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
        CHECK(view.current_page_one_based() == 11);

        // Reverse scroll direction flips mouse-wheel movement in StripReaderView (Vertical + Horizontal)
        view.set_direction(StripDirection::Vertical);
        // Reverse scroll direction flips mouse-wheel movement. Both runs start from the
        // exact same settled page, so no momentum carries over between them. Undecoded
        // pages report a placeholder 2:3 size, so scroll well past one page to be safe.
        view.set_direction(StripDirection::Vertical);
        auto wheel_from_page = [&](int page, bool reverse) {
            view.jump_to_page(page);
            view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
            SDL_Event wh{};
            wh.type = SDL_MOUSEWHEEL;
            wh.wheel.y = -8; // normal wheel down -> advances pages
            view.set_scroll_options(reverse, false);
            for (int i = 0; i < 12; ++i) {
                view.handle_event(wh, vp);
                view.update(0.05, vp, ren);
            }
            for (int i = 0; i < 20; ++i) view.update(0.05, vp, ren);
            view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
            return view.current_page_one_based();
        };
        view.jump_to_page(6);
        view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
        const int p_base = view.current_page_one_based();
        const int p_down = wheel_from_page(6, false);
        const int p_up = wheel_from_page(6, true);
        CHECK(p_down > p_base);
        CHECK(p_up < p_base);

        // Home / End / PageUp / PageDown + Light- / Light+ direction check in StripReaderView
        SDL_Event ke{};
        ke.type = SDL_KEYDOWN;
        ke.key.keysym.sym = SDLK_END;
        view.handle_event(ke, vp);
        view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
        CHECK(view.current_page_one_based() >= 17);

        ke.key.keysym.sym = SDLK_HOME;
        view.handle_event(ke, vp);
        view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
        CHECK(view.current_page_one_based() == 1);

        // Light- ('-') darkens (higher dimmer alpha), Light+ ('+') brightens (lower dimmer alpha)
        view.set_dimmer(0, false);
        ke.key.keysym.sym = SDLK_MINUS;
        view.handle_event(ke, vp);
        CHECK(view.dimmer_alpha() > 0);
        int after_minus = view.dimmer_alpha();
        ke.key.keysym.sym = SDLK_PLUS;
        view.handle_event(ke, vp);
        CHECK(view.dimmer_alpha() < after_minus);

        // 1000-page windowing: incremental bookkeeping keeps queue & live-texture
        // counts bounded without per-frame full-library sweeps (huge comics)
        {
            std::vector<MediaKey> big;
            big.reserve(1000);
            for (int i = 0; i < 1000; ++i) big.push_back(pages[i % pages.size()]);
            view.open("big1000", std::move(big), 1.0f, 0);
            CHECK(view.page_count() == 1000);
            CHECK(!view.has_pending_pages());
            CHECK(view.queued_count() == 0);

            view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
            CHECK(view.queued_count() > 0);
            CHECK(view.queued_count() <= 16); // load window spans first_vis-3 .. last_vis+5

            for (int i = 0; i < 60; ++i) {
                view.update(0.05, vp, ren);
                view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
            }
            CHECK(view.queued_count() <= 16);
            CHECK(view.live_texture_count() > 0);
            CHECK(view.live_texture_count() <= 60); // <= 1 upload per frame

            view.jump_to_page(500);
            view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
            CHECK(view.queued_count() <= 16);
            for (int i = 0; i < 250; ++i) {
                view.update(0.05, vp, ren);
                view.render(ren, vp, theme_palette(ThemeMode::DarkOcean), fm);
            }
            CHECK(view.queued_count() <= 16);
            CHECK(!view.has_pending_pages()); // window fully decoded after settling

            view.close();
            CHECK(view.page_count() == 0);
            CHECK(view.queued_count() == 0);
            CHECK(view.live_texture_count() == 0);
        }

        // ReadingProgress persistence round-trip
        fs::path prog_file = fs::temp_directory_path() / "kujira_test_progress.ini";
        std::error_code ec;
        fs::remove(prog_file, ec);
        ReadingProgress rp;
        rp.set_page("books/184.cbz", 10);
        CHECK(rp.get_page("books/184.cbz") == 10);
        CHECK(rp.save(prog_file));
        ReadingProgress rp2;
        CHECK(rp2.load(prog_file));
        CHECK(rp2.get_page("books/184.cbz") == 10);
        rp2.clear_book("books/184.cbz");
        CHECK(rp2.get_page("books/184.cbz") == 0);
        fs::remove(prog_file, ec);
    }

    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    std::printf("[PASS] test_strip_reader_anchored_zoom\n");
}

void test_exif_dates_and_favorites() {
    int64_t ep = parse_exif_datetime_to_epoch("2026:12:04 18:30:00");
    CHECK(ep > 0);
    CHECK(format_month_year(ep) == "December 2026");
    CHECK(format_import_subfolder(ep, ImportNaming::Flat).empty());
    CHECK(format_import_subfolder(ep, ImportNaming::YearMonthDay) == "2026-12-04");
    CHECK(format_import_subfolder(ep, ImportNaming::YearMonth) == "2026-12");
    CHECK(format_import_subfolder(ep, ImportNaming::YearSlashYMD) == "2026/2026-12-04");

    // Favorites persistence round-trip
    fs::path fav_file = fs::temp_directory_path() / "kujira_test_favs.txt";
    fs::path whale = fixtures::library().loose_jpg;
    std::error_code ec;
    fs::remove(fav_file, ec);

    Favorites favs;
    CHECK(!favs.is_favorite(whale));
    CHECK(favs.toggle(whale) == true);
    CHECK(favs.is_favorite(whale));
    CHECK(favs.save(fav_file));

    Favorites loaded;
    CHECK(loaded.load(fav_file));
    CHECK(loaded.is_favorite(whale));
    CHECK(loaded.all_existing().size() == 1);
    CHECK(loaded.toggle(whale) == false);
    CHECK(!loaded.is_favorite(whale));
    fs::remove(fav_file, ec);

#ifndef _WIN32
    // Safe XDG Trash test using isolated XDG_DATA_HOME
    fs::path fake_xdg = fs::temp_directory_path() / "kujira_test_xdg_trash";
    fs::path victim = fs::temp_directory_path() / "kujira_trash_victim.jpg";
    fs::remove_all(fake_xdg, ec);
    {
        std::ofstream f(victim, std::ios::binary);
        f << "trashme";
    }
    const char* prev_xdg = std::getenv("XDG_DATA_HOME");
    std::string saved_xdg = prev_xdg ? prev_xdg : "";
    setenv("XDG_DATA_HOME", fake_xdg.c_str(), 1);

    CHECK(platform::move_to_trash(victim));
    CHECK(!fs::exists(victim));
    CHECK(fs::exists(fake_xdg / "Trash" / "files" / "kujira_trash_victim.jpg"));
    CHECK(fs::exists(fake_xdg / "Trash" / "info" / "kujira_trash_victim.jpg.trashinfo"));

    if (prev_xdg) setenv("XDG_DATA_HOME", saved_xdg.c_str(), 1);
    else unsetenv("XDG_DATA_HOME");
    fs::remove_all(fake_xdg, ec);
#endif

    // ExifDateCache flush is debounced: repeated scans within the interval rewrite the
    // cache file at most once; a forced flush (app shutdown) always persists pending data.
    {
        std::error_code tec;
        fs::path fdir = fs::temp_directory_path() / "kujira_exif_flush_test";
        fs::remove_all(fdir, tec);
        fs::create_directories(fdir, tec);
        auto write_fake_jpg = [](const fs::path& dst, int tag) {
            std::vector<uint8_t> jpg = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x04,
                                        0x4A, 0x46, 0x49, 0x46, 0x00};
            jpg.push_back(static_cast<uint8_t>(tag));
            std::ofstream out(dst, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(jpg.data()),
                      static_cast<std::streamsize>(jpg.size()));
        };

        unsigned c_base = LibraryIndex::exif_date_cache_flush_count();
        write_fake_jpg(fdir / "a.jpg", 1);
        LibraryIndex::scan_directory(fdir, SortMode::Date);
        unsigned c1 = LibraryIndex::exif_date_cache_flush_count();
        CHECK(c1 >= c_base + 1); // the scan's own (first, un-debounced) flush wrote

        LibraryIndex::flush_exif_dates(false); // nothing dirty -> no-op
        CHECK(LibraryIndex::exif_date_cache_flush_count() == c1);

        write_fake_jpg(fdir / "b.jpg", 2);
        LibraryIndex::scan_directory(fdir, SortMode::Date); // dirty, but debounced
        CHECK(LibraryIndex::exif_date_cache_flush_count() == c1);
        LibraryIndex::flush_exif_dates(false); // still within the interval
        CHECK(LibraryIndex::exif_date_cache_flush_count() == c1);

        LibraryIndex::flush_exif_dates(true); // forced: shutdown persists everything
        CHECK(LibraryIndex::exif_date_cache_flush_count() == c1 + 1);
        fs::remove_all(fdir, tec);
    }

    std::printf("[PASS] test_exif_dates_and_favorites\n");
}

void test_photo_engine_library() {
    // Low-contrast dim synthetic surface (values 55..85)
    SurfacePtr dim(SDL_CreateRGBSurfaceWithFormat(0, 64, 48, 32, SDL_PIXELFORMAT_RGBA32));
    CHECK(dim != nullptr);
    auto* dp = static_cast<uint8_t*>(dim->pixels);
    for (int y = 0; y < 48; ++y) {
        uint8_t* row = dp + y * dim->pitch;
        for (int x = 0; x < 64; ++x) {
            row[x * 4 + 0] = static_cast<uint8_t>(55 + (x % 30));
            row[x * 4 + 1] = static_cast<uint8_t>(60 + (y % 25));
            row[x * 4 + 2] = static_cast<uint8_t>(70);
            row[x * 4 + 3] = 255;
        }
    }

    // Auto-Enhance lifts exposure/contrast on dim photo
    EditParams auto_p = photo_engine::compute_auto_enhance(dim.get(), EditParams{});
    CHECK(auto_p.exposure > 0.1f);
    CHECK(auto_p.contrast > 5.0f);
    CHECK(auto_p.saturation > 0.0f);

    // Exposure +1.0 EV brightens midtones
    EditParams exp_p;
    exp_p.exposure = 1.0f;
    SurfacePtr exp_s = photo_engine::process_color_and_tone(dim.get(), exp_p);
    CHECK(exp_s != nullptr);
    const uint8_t* ep = static_cast<const uint8_t*>(exp_s->pixels);
    CHECK(ep[0] > dp[0] + 15);

    // Vignette darkens corners relative to center
    SurfacePtr flat(SDL_CreateRGBSurfaceWithFormat(0, 64, 64, 32, SDL_PIXELFORMAT_RGBA32));
    SDL_FillRect(flat.get(), nullptr, SDL_MapRGBA(flat->format, 180, 180, 180, 255));
    EditParams vig_p;
    vig_p.vignette = 100.0f;
    SurfacePtr vig_s = photo_engine::process_color_and_tone(flat.get(), vig_p);
    CHECK(vig_s != nullptr);
    const uint8_t* vp = static_cast<const uint8_t*>(vig_s->pixels);
    uint8_t corner_r = vp[0];
    uint8_t center_r = (vp + 32 * vig_s->pitch + 32 * 4)[0];
    CHECK(center_r > corner_r + 30);

    // Preset OceanCool boosts blue over red on neutral gray
    EditParams ocean_p;
    ocean_p.preset = PhotoPreset::OceanCool;
    SurfacePtr ocean_s = photo_engine::process_color_and_tone(flat.get(), ocean_p);
    CHECK(ocean_s != nullptr);
    const uint8_t* op = static_cast<const uint8_t*>(ocean_s->pixels);
    CHECK(op[2] > op[0] + 10);

    // Straighten +8.5 deg preserves size and has NO black corners (inscribed auto-crop)
    SurfacePtr str_s = photo_engine::straighten_surface(flat.get(), 8.5f);
    CHECK(str_s && str_s->w == 64 && str_s->h == 64);
    const uint8_t* stp = static_cast<const uint8_t*>(str_s->pixels);
    CHECK(stp[0] >= 175 && stp[1] >= 175 && stp[2] >= 175);

    // EditHistory Undo / Redo
    photo_engine::EditHistory hist;
    hist.reset(EditParams{});
    CHECK(!hist.can_undo() && !hist.can_redo());
    EditParams p1; p1.brightness = 25.0f;
    EditParams p2; p2.brightness = 25.0f; p2.saturation = 40.0f;
    hist.push(p1);
    hist.push(p2);
    CHECK(hist.can_undo() && !hist.can_redo());
    CHECK(hist.undo() == p1);
    CHECK(hist.can_redo());
    CHECK(hist.redo() == p2);

    std::printf("[PASS] test_photo_engine_library\n");
}

void test_camera_importer() {
    fs::path base = fs::temp_directory_path() / "kujira_test_import";
    fs::path cam_src = base / "DCIM" / "100KUJIR";
    fs::path dest = base / "Pictures";
    std::error_code ec;
    fs::remove_all(base, ec);
    fs::create_directories(cam_src, ec);
    fs::create_directories(dest, ec);

    // Copy 3 synthetic fixture photos into a fake camera DCIM, and pre-copy 1 into destination
    fs::path pics_dir = fixtures::library().root;
    fs::copy_file(pics_dir / "fin-whale-1.jpg", cam_src / "IMG_0001.jpg", ec);
    fs::copy_file(pics_dir / "pW5SuD.jpg", cam_src / "IMG_0002.jpg", ec);
    fs::copy_file(pics_dir / "552749.jpg", cam_src / "IMG_0003.jpg", ec);
    fs::copy_file(cam_src / "IMG_0001.jpg", dest / "IMG_0001.jpg", ec); // Already imported!

    auto scanned = Importer::scan_source(base / "DCIM", dest);
    CHECK(scanned.size() == 3);

    int already = 0;
    size_t already_idx = 0;
    size_t new_idx = 0;
    for (size_t i = 0; i < scanned.size(); ++i) {
        if (scanned[i].already_imported) {
            ++already;
            already_idx = i;
        } else {
            new_idx = i;
        }
    }
    CHECK(already == 1);

    // GalleryView selection mode auto-ticks only new photos, supports unticking & re-ticking!
    GalleryView gv;
    gv.set_selection_mode(true);
    gv.set_items(scanned, true);
    CHECK(gv.selected_count() == 2);
    CHECK(!gv.selected_flags()[already_idx]);

    // Untick one new photo, re-tick the auto-excluded photo
    gv.toggle_selection(new_idx);
    CHECK(gv.selected_count() == 1);
    gv.toggle_selection(already_idx);
    CHECK(gv.selected_count() == 2);
    CHECK(gv.selected_flags()[already_idx]);

    // Run import with YYYY-MM-DD subfolder organization
    int prog_calls = 0;
    ImportResult res = Importer::run_import(
        gv.items(), gv.selected_flags(), dest, ImportNaming::YearMonthDay,
        [&](int /*done*/, int /*tot*/) { ++prog_calls; });
    CHECK(res.imported_count == 2);
    CHECK(res.failed_count == 0);
    CHECK(prog_calls == 2);
    CHECK(fs::is_directory(res.last_dest_dir));
    CHECK(res.last_dest_dir != dest);

    // Run flat import directly into destination (verifies no clobbering!)
    gv.select_all();
    ImportResult flat_res = Importer::run_import(
        gv.items(), gv.selected_flags(), dest, ImportNaming::Flat);
    CHECK(flat_res.imported_count == 3);
    CHECK(flat_res.last_dest_dir == dest);
    CHECK(fs::exists(dest / "IMG_0001_2.jpg")); // Preserved original IMG_0001.jpg

    // Verify Android phone MTP layout strictly resolves DCIM/Camera (ignoring Sent/Downloads)
    fs::path phone = base / "fake_phone";
    fs::path cam_dir = phone / "Internal shared storage" / "DCIM" / "Camera";
    fs::path sent_dir = phone / "Internal shared storage" / "Messages" / "Sent";
    fs::create_directories(cam_dir, ec);
    fs::create_directories(sent_dir, ec);
    for (int i = 1; i <= 5; ++i) {
        fs::copy_file(pics_dir / "fin-whale-1.jpg",
                      cam_dir / ("PXL_" + std::to_string(i) + ".jpg"), ec);
    }
    fs::copy_file(pics_dir / "pW5SuD.jpg", sent_dir / "sent_msg.jpg", ec);

    auto resolved = Importer::resolve_camera_roots(phone);
    CHECK(resolved.size() == 1);
    CHECK(resolved[0].filename() == "Camera");

    // Verify live streaming emits first batch right at 3 photos, newest-first!
    std::vector<size_t> batch_sizes;
    std::vector<std::string> streamed_names;
    GalleryView stream_gv;
    stream_gv.set_selection_mode(true);
    auto all_phone = Importer::scan_source(
        phone, dest, {}, nullptr,
        [&](std::vector<GalleryItem>&& batch) {
            batch_sizes.push_back(batch.size());
            for (const auto& b : batch) streamed_names.push_back(b.name);
            stream_gv.append_items(std::move(batch));
        });
    CHECK(all_phone.size() == 5); // Only DCIM/Camera, NOT sent_msg.jpg!
    CHECK(batch_sizes.size() >= 2);
    CHECK(batch_sizes[0] == 3); // Swimming whale hands off after first 3 photos!
    CHECK(streamed_names[0] == "PXL_5.jpg"); // Newest entry streamed first!
    CHECK(stream_gv.items().size() == 5);
    // User unticks photo #0 during streaming, then final sort preserves that untick!
    std::string unticked_path = stream_gv.items()[0].path.generic_string();
    stream_gv.toggle_selection(0);
    stream_gv.replace_items_preserving_selection(all_phone);
    for (size_t i = 0; i < stream_gv.items().size(); ++i) {
        if (stream_gv.items()[i].path.generic_string() == unticked_path) {
            CHECK(!stream_gv.selected_flags()[i]);
        }
    }

    fs::remove_all(base, ec);
    std::printf("[PASS] test_camera_importer\n");
}

void test_scale_2500_images_and_whale_loader() {
    // Stress-test GalleryView layout, date grouping, selection, and hit-testing with 2,500 items
    std::vector<GalleryItem> many;
    many.reserve(2500);
    int64_t base_epoch = 1764800000; // Dec 2025..2026 range
    for (int i = 0; i < 2500; ++i) {
        GalleryItem gi;
        gi.kind = ItemKind::Image;
        gi.name = "IMG_" + std::to_string(i + 1) + ".jpg";
        gi.path = fs::path("/virtual/cam") / gi.name;
        gi.mtime = base_epoch - static_cast<int64_t>(i) * 36000; // Spread across ~30 months
        gi.date_taken = gi.mtime;
        gi.file_size = 2048000;
        gi.item_count = 1;
        gi.already_imported = (i % 5 == 0);
        gi.previews.push_back(MediaKey{gi.path, "", gi.mtime, gi.file_size});
        many.push_back(std::move(gi));
    }

    auto t0 = std::chrono::steady_clock::now();
    GalleryView gv;
    gv.set_group_by_date(true);
    gv.set_selection_mode(true);
    gv.set_items(std::move(many), true);
    CHECK(gv.items().size() == 2500);
    CHECK(gv.selected_count() == 2000); // 1/5 already imported -> 2000 auto-ticked

    // Rapid resize & scroll updates must stay sub-millisecond per call
    Rect vp{0, 54, 1280, 786};
    for (int sz = 140; sz <= 320; sz += 30) {
        gv.set_tile_size(sz, vp.w, vp.h, vp.h * 0.5);
    }
    // PageDown / PageUp / End / Home keyboard navigation in GalleryView (including numpad nav keys)
    {
        SDL_Event ke{};
        ke.type = SDL_KEYDOWN;
        ke.key.keysym.sym = SDLK_PAGEDOWN;
        CHECK(gv.handle_event(ke, vp));
        CHECK(gv.scroll_y() > 400.0);
        double after_pgdn = gv.scroll_y();

        ke.key.keysym.sym = SDLK_PAGEUP;
        CHECK(gv.handle_event(ke, vp));
        CHECK(gv.scroll_y() < after_pgdn);

        ke.key.keysym.sym = SDLK_END;
        CHECK(gv.handle_event(ke, vp));
        CHECK(gv.scroll_y() > 10000.0);

        ke.key.keysym.sym = SDLK_HOME;
        CHECK(gv.handle_event(ke, vp));
        CHECK(gv.scroll_y() == 0.0);

        // Numpad End (KP_1 with NumLock off)
        ke.key.keysym.sym = SDLK_KP_1;
        ke.key.keysym.mod = 0;
        CHECK(gv.handle_event(ke, vp));
        CHECK(gv.scroll_y() > 10000.0);

        ke.key.keysym.sym = SDLK_KP_7;
        CHECK(gv.handle_event(ke, vp));
        CHECK(gv.scroll_y() == 0.0);

        // Touch flick pan & significant coasting momentum in GalleryView
        gv.set_scroll_options(false, false, 2.2f);
        SDL_Event td{};
        td.type = SDL_FINGERDOWN;
        gv.handle_event(td, vp);
        SDL_Event tm{};
        tm.type = SDL_FINGERMOTION;
        tm.tfinger.dy = -0.08f; // brisk upward finger flick -> scrolls down
        gv.handle_event(tm, vp);
        gv.handle_event(tm, vp);
        double after_drag = gv.scroll_y();
        CHECK(after_drag > 80.0);
        SDL_Event tu{};
        tu.type = SDL_FINGERUP;
        gv.handle_event(tu, vp);
        for (int k = 0; k < 30; ++k) gv.update(0.03, vp);
        CHECK(gv.scroll_y() > after_drag + 400.0); // Significant flick glide!

        // Touch pinch-to-zoom resizes gallery tiles smoothly and never selects/highlights items
        int sel_before = gv.selected_count();
        int size_before = gv.tile_size();
        SDL_Event f1{}; f1.type = SDL_FINGERDOWN;
        SDL_Event f2{}; f2.type = SDL_FINGERDOWN;
        gv.handle_event(f1, vp);
        gv.handle_event(f2, vp);
        SDL_Event synth_down{};
        synth_down.type = SDL_MOUSEBUTTONDOWN;
        synth_down.button.button = SDL_BUTTON_LEFT;
        synth_down.button.which = SDL_TOUCH_MOUSEID;
        synth_down.button.x = 200;
        synth_down.button.y = 200;
        gv.handle_event(synth_down, vp);
        SDL_Event synth_mv{};
        synth_mv.type = SDL_MOUSEMOTION;
        synth_mv.motion.which = SDL_TOUCH_MOUSEID;
        synth_mv.motion.x = 200;
        synth_mv.motion.y = 200;
        gv.handle_event(synth_mv, vp);
        CHECK(!gv.wants_hand_cursor()); // Nothing hovered/highlighted during 2-finger pinch!

        SDL_Event pinch{};
        pinch.type = SDL_MULTIGESTURE;
        pinch.mgesture.numFingers = 2;
        pinch.mgesture.x = 0.5f;
        pinch.mgesture.y = 0.5f;
        pinch.mgesture.dDist = 0.15f;
        CHECK(gv.handle_event(pinch, vp));
        CHECK(gv.tile_size() > size_before);

        SDL_Event synth_up{};
        synth_up.type = SDL_MOUSEBUTTONUP;
        synth_up.button.button = SDL_BUTTON_LEFT;
        synth_up.button.which = SDL_TOUCH_MOUSEID;
        synth_up.button.x = 200;
        synth_up.button.y = 200;
        gv.handle_event(synth_up, vp);
        SDL_Event fu{}; fu.type = SDL_FINGERUP;
        gv.handle_event(fu, vp);
        gv.handle_event(fu, vp);
        CHECK(gv.selected_count() == sel_before); // Pinch never toggled selection!
    }
    SDL_Event mv{};
    mv.type = SDL_MOUSEMOTION;
    mv.motion.x = 300;
    mv.motion.y = 300;
    for (int k = 0; k < 100; ++k) {
        gv.handle_event(mv, vp);
    }
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(ms < 250.0); // 2500 items + 7 resizes + 100 hit-tests in well under 250ms!

    // Smoke-test swimming whale loader rendering under software renderer
    SDL_Window* win = SDL_CreateWindow("whale_test", 0, 0, 320, 240, SDL_WINDOW_HIDDEN);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    CHECK(win && ren);
    const auto& theme = theme_palette(ThemeMode::DarkOcean);
    vector_icons::draw_swimming_whale(ren, 160, 120, 1.25, theme.accent, theme.text_muted);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);

    std::printf("[PASS] test_scale_2500_images_and_whale_loader (%.1f ms)\n", ms);
}

void test_i18n_and_foldable_sections() {
    I18n& i18n = I18n::instance();
    i18n.discover(fs::path(KUJIRA_SOURCE_DIR));
    CHECK(i18n.available_languages().size() >= 6);

    int64_t dec_ep = parse_exif_datetime_to_epoch("2026:12:04 18:30:00");
    platform::MediaDevice phone_dev;
    phone_dev.kind = platform::DeviceKind::UsbPhoneMtp;

    CHECK(i18n.set_language("nb"));
    CHECK(tr("btn.back") == "Tilbake");
    CHECK(format_month_year(dec_ep) == "Desember 2026");
    CHECK(platform::device_display_name(phone_dev) == "USB-telefon / kamera");

    CHECK(i18n.set_language("de"));
    CHECK(tr("btn.back") == "Zurück");
    CHECK(format_month_year(dec_ep) == "Dezember 2026");
    CHECK(platform::device_display_name(phone_dev) == "USB-Telefon / Kamera");

    // Reset back to English
    CHECK(i18n.set_language("en"));
    CHECK(tr("btn.back") == "Back");
    CHECK(tr("btn.dim_minus") == "Light-");
    CHECK(tr("btn.dim_plus") == "Light+");
    CHECK(format_month_year(dec_ep) == "December 2026");
    CHECK(platform::device_display_name(phone_dev) == "USB Phone / Camera");

    // Verify LightboxView slideshow uses real wall-clock time (rapid update() calls never speed up slides)
    {
        SDL_Window* win = SDL_CreateWindow("slide_test", 0, 0, 128, 128, SDL_WINDOW_HIDDEN);
        SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        CHECK(win && ren);
        fs::path pics_dir = fixtures::library().root;
        auto imgs = LibraryIndex::list_directory_images(pics_dir);
        CHECK(imgs.size() >= 2);
        {
            LightboxView lb;
            lb.open(imgs, 0);
            // Wait briefly for first image async load
            for (int w = 0; w < 60 && lb.is_loading(); ++w) {
                lb.update(0.016, ren);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            lb.update(0.016, ren);
            lb.set_slideshow(true, 3.0);
            // Simulate 200 rapid frames in <5ms: must stay on index 0 (NOT skip ahead!)
            for (int k = 0; k < 200; ++k) {
                lb.update(0.05, ren);
            }
            CHECK(lb.current_index() == 0);

            // Touch pinch-to-zoom (SDL_MULTIGESTURE) zooms smoothly in and back out
            Rect lb_vp{0, 54, 800, 600};
            CHECK(std::abs(lb.zoom() - 1.0) < 0.01);
            SDL_Event pinch{};
            pinch.type = SDL_MULTIGESTURE;
            pinch.mgesture.numFingers = 2;
            pinch.mgesture.x = 0.5f;
            pinch.mgesture.y = 0.5f;
            pinch.mgesture.dDist = 0.25f;
            CHECK(lb.handle_event(pinch, lb_vp));
            CHECK(lb.zoom() > 1.8);
            double zoomed_in = lb.zoom();

            pinch.mgesture.dDist = -0.15f;
            CHECK(lb.handle_event(pinch, lb_vp));
            CHECK(lb.zoom() < zoomed_in);
        }
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
    }

    // Test folding / unfolding folder separator headers in GalleryView
    fs::path pics_dir = fixtures::library().root;
    auto expanded = LibraryIndex::scan_directory_expanded(pics_dir, SortMode::Name);
    CHECK(!expanded.empty());
    std::string first_hdr = expanded[0].section_header;
    CHECK(!first_hdr.empty());

    GalleryView gv;
    gv.set_use_item_sections(true);
    gv.set_items(expanded, true);
    CHECK(gv.has_displayable_images());

    // A card-only view (archive previews are archive members) has no displayable images
    GalleryItem archive_card_only;
    archive_card_only.kind = ItemKind::Directory;
    MediaKey ar_key;
    ar_key.file_path = "/x/1.cbz";
    ar_key.archive_entry = "1/1.jpeg";
    archive_card_only.previews.push_back(ar_key);
    gv.set_items({archive_card_only}, true);
    CHECK(!gv.has_displayable_images());

    CHECK(!gv.is_section_collapsed(first_hdr));
    gv.toggle_section_collapsed(first_hdr);
    CHECK(gv.is_section_collapsed(first_hdr));
    gv.toggle_section_collapsed(first_hdr);
    CHECK(!gv.is_section_collapsed(first_hdr));

    std::printf("[PASS] test_i18n_and_foldable_sections\n");
}

void test_zip_and_library_index() {
    fs::path pics_dir = fixtures::library().root;
    CHECK(fs::is_directory(pics_dir));

    // Check miniz CBZ reading on 184.cbz
    fs::path cbz184 = pics_dir / "184.cbz";
    CHECK(fs::is_regular_file(cbz184));
    auto zentries = ZipArchive::list_images(cbz184);
    CHECK(zentries.size() == 18);
    CHECK(zentries[0].name == "184/1.jpeg");
    CHECK(zentries[1].name == "184/2.jpeg");
    CHECK(zentries[9].name == "184/10.jpeg");

    std::vector<uint8_t> bytes;
    CHECK(ZipArchive::extract_file(cbz184, zentries[0].name, bytes));
    CHECK(bytes.size() > 1000);
    CHECK(bytes[0] == 0xFF && bytes[1] == 0xD8); // Valid JPEG SOI

    // Check LibraryIndex on pics/
    auto items = LibraryIndex::scan_directory(pics_dir, SortMode::Name);
    CHECK(!items.empty());
    CHECK(LibraryIndex::estimate_scan_bytes({}) == 0);
    CHECK(LibraryIndex::estimate_scan_bytes(items) > items.size() * sizeof(GalleryItem));

    int img_count = 0, dir_count = 0, cbz_count = 0;
    for (const auto& item : items) {
        if (item.kind == ItemKind::Image) {
            ++img_count;
            CHECK(item.previews.size() == 1);
        } else if (item.kind == ItemKind::Directory) {
            ++dir_count;
            // Sub-dirs must carry up to 4 naturally-sorted preview thumbnails
            CHECK(item.previews.size() == 4);
            CHECK(item.item_count >= 17);
            CHECK(item.previews[0].file_path.filename() == "1.webp");
            CHECK(item.previews[1].file_path.filename() == "2.webp");
            CHECK(item.previews[2].file_path.filename() == "3.webp");
            CHECK(item.previews[3].file_path.filename() == "4.webp");
        } else if (item.kind == ItemKind::Archive) {
            ++cbz_count;
            // CBZs must carry up to 4 naturally-sorted preview thumbnails
            CHECK(item.previews.size() == 4);
            CHECK(item.item_count >= 18);
            CHECK(item.previews[0].is_archive_member());
            CHECK(item.previews[0].archive_entry.find("1.jpeg") != std::string::npos);
            CHECK(item.previews[1].archive_entry.find("2.jpeg") != std::string::npos);
        }
    }
    CHECK(img_count == 7);
    CHECK(dir_count == 4);
    CHECK(cbz_count == 4);

    // Verify expanded folder-separator mode unfolds subdirs 12-15 into images with section headers
    // while keeping .cbz files as neat book cards
    auto expanded = LibraryIndex::scan_directory_expanded(pics_dir, SortMode::Name);
    int exp_imgs = 0, exp_dirs = 0, exp_cbz = 0;
    std::vector<std::string> unique_headers;
    for (const auto& it : expanded) {
        CHECK(!it.section_header.empty());
        if (unique_headers.empty() || unique_headers.back() != it.section_header) {
            unique_headers.push_back(it.section_header);
        }
        if (it.kind == ItemKind::Image) ++exp_imgs;
        else if (it.kind == ItemKind::Directory) ++exp_dirs;
        else if (it.kind == ItemKind::Archive) ++exp_cbz;
    }
    CHECK(exp_dirs == 0);          // All subfolders expanded inline!
    CHECK(exp_imgs > 70);          // 7 loose JPEGs + 4 x 17 WebP images from folders 12-15
    CHECK(exp_cbz == 4);           // .cbz archives stay compact as book cards
    CHECK(unique_headers.size() == 6); // Root pics + folders 12,13,14,15 + Comics & Archives

    // Nested manga library test:
    //  1) subfolder containing .cbz files (SeriesCbz/ch1.cbz, ch2.cbz)
    //  2) folder containing folders of images (SeriesFolders/Ch01/1.webp, Ch02/1.webp)
    //  3) deeply nested .cbz (DeepGroup/SubSeries/Vol01/ch1.cbz)
    //  4) empty folder (EmptyDir/) stays hidden
    {
        fs::path mroot = fs::temp_directory_path() / "kujira_test_manga_tree";
        std::error_code ec;
        fs::remove_all(mroot, ec);
        fs::create_directories(mroot / "SeriesCbz", ec);
        fs::create_directories(mroot / "SeriesFolders" / "Ch01", ec);
        fs::create_directories(mroot / "SeriesFolders" / "Ch02", ec);
        fs::create_directories(mroot / "DeepGroup" / "SubSeries" / "Vol01", ec);
        fs::create_directories(mroot / "EmptyDir", ec);

        fs::copy_file(pics_dir / "184.cbz", mroot / "SeriesCbz" / "ch1.cbz", ec);
        fs::copy_file(pics_dir / "185.cbz", mroot / "SeriesCbz" / "ch2.cbz", ec);
        fs::copy_file(pics_dir / "12" / "1.webp", mroot / "SeriesFolders" / "Ch01" / "1.webp", ec);
        fs::copy_file(pics_dir / "12" / "2.webp", mroot / "SeriesFolders" / "Ch02" / "1.webp", ec);
        fs::copy_file(pics_dir / "184.cbz",
                      mroot / "DeepGroup" / "SubSeries" / "Vol01" / "ch1.cbz", ec);

        // Card mode at depth 4: all 3 non-empty manga folders listed with previews; EmptyDir omitted
        auto card_items = LibraryIndex::scan_directory(mroot, SortMode::Name, false, 4);
        CHECK(card_items.size() == 3);
        for (const auto& ci : card_items) {
            CHECK(ci.kind == ItemKind::Directory);
            CHECK(!ci.previews.empty());
            CHECK(ci.name != "EmptyDir");
        }

        // Card mode at default depth 1: only SeriesCbz (has direct files) is listed, deep nested folders skipped
        auto card_d1 = LibraryIndex::scan_directory(mroot, SortMode::Name, false, 1);
        CHECK(card_d1.size() == 1);
        if (!card_d1.empty()) CHECK(card_d1[0].name == "SeriesCbz");

        // Card mode at depth 0: root files only (no subdirectories listed at all)
        auto card_d0 = LibraryIndex::scan_directory(mroot, SortMode::Name, false, 0);
        CHECK(card_d0.empty());

        // Expanded / Split mode at depth 4: lists .cbz chapters inside SeriesCbz AND sub-folders inside
        // SeriesFolders & DeepGroup cleanly under their folder headers!
        auto exp_items = LibraryIndex::scan_directory_expanded(mroot, SortMode::Name, false, 4);
        int found_cbz = 0, found_subdirs = 0;
        for (const auto& ei : exp_items) {
            if (ei.kind == ItemKind::Archive) ++found_cbz;
            if (ei.kind == ItemKind::Directory) ++found_subdirs;
            CHECK(!ei.previews.empty());
            CHECK(!ei.section_header.empty());
        }
        CHECK(found_cbz == 2);     // ch1.cbz + ch2.cbz under SeriesCbz
        CHECK(found_subdirs == 3); // Ch01 + Ch02 under SeriesFolders, SubSeries under DeepGroup

        fs::remove_all(mroot, ec);
    }

    // Check DirectoryMonitor signature changes when a new image appears
    fs::path mon_dir = fs::temp_directory_path() / "kujira_test_mon";
    std::error_code ec;
    fs::remove_all(mon_dir, ec);
    fs::create_directories(mon_dir, ec);

    uint64_t sig1 = DirectoryMonitor::compute_roots_signature({mon_dir});
    {
        std::ofstream f(mon_dir / "added.jpg", std::ios::binary);
        f << "fakejpg";
    }
    uint64_t sig2 = DirectoryMonitor::compute_roots_signature({mon_dir});
    CHECK(sig1 != sig2);
    fs::remove_all(mon_dir, ec);

    // Zero-byte and non-image zip entries are skipped at listing time, and
    // extracting a zero-byte entry fails instead of yielding a blank page.
    fs::path zedge_dir = fs::temp_directory_path() / "kujira_zip_edge_test";
    fs::remove_all(zedge_dir, ec);
    fs::create_directories(zedge_dir, ec);
    fs::path zedge = zedge_dir / "mixed.cbz";
    std::vector<uint8_t> page(64, 0x7F);
    CHECK(write_zip_with_entries(zedge, {
        {"book/1.jpeg", page},
        {"book/empty.jpeg", {}},
        {"readme.txt", std::vector<uint8_t>('x')},
    }));
    auto zedge_entries = ZipArchive::list_images(zedge);
    CHECK(zedge_entries.size() == 1);
    CHECK(zedge_entries[0].name == "book/1.jpeg");
    std::vector<uint8_t> extracted;
    CHECK(ZipArchive::extract_file(zedge, "book/1.jpeg", extracted) && !extracted.empty());
    CHECK(!ZipArchive::extract_file(zedge, "book/empty.jpeg", extracted));

    // Folder cards must count every archive even after the 8-archive probe budget is
    // spent on entries with no images (regression: imageless archives used to swallow
    // the count of later real archives).
    fs::path ucount_dir = fs::temp_directory_path() / "kujira_undercount_test";
    fs::remove_all(ucount_dir, ec);
    fs::create_directories(ucount_dir / "many_archives", ec);
    for (int i = 0; i < 8; ++i) {
        CHECK(write_zip_with_entries(
            ucount_dir / "many_archives" / ("empty_" + std::to_string(i) + ".zip"),
            {{"readme.txt", std::vector<uint8_t>('x')}}));
    }
    for (int i = 0; i < 4; ++i) {
        CHECK(write_zip_with_entries(
            ucount_dir / "many_archives" / ("vol_" + std::to_string(i) + ".cbz"),
            {{"vol/1.jpeg", page}}));
    }
    auto ucount_cards = LibraryIndex::scan_directory(ucount_dir, SortMode::Name);
    CHECK(ucount_cards.size() == 1);
    if (!ucount_cards.empty()) {
        CHECK(ucount_cards[0].kind == ItemKind::Directory);
        CHECK(ucount_cards[0].item_count == 4);
    }
    fs::remove_all(ucount_dir, ec);
    fs::remove_all(zedge_dir, ec);

    std::printf("[PASS] test_zip_and_library_index\n");
}

std::vector<uint8_t> make_synthetic_exif_jpeg(uint16_t orientation, bool little_endian) {
    // Minimal JPEG SOI + APP1 Exif header + 1 IFD0 entry for tag 0x0112 (Orientation)
    std::vector<uint8_t> buf;
    auto push16 = [&](uint16_t v) {
        if (little_endian) {
            buf.push_back(static_cast<uint8_t>(v & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        } else {
            buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
            buf.push_back(static_cast<uint8_t>(v & 0xFF));
        }
    };
    auto push32 = [&](uint32_t v) {
        if (little_endian) {
            buf.push_back(static_cast<uint8_t>(v & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
        } else {
            buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
            buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
            buf.push_back(static_cast<uint8_t>(v & 0xFF));
        }
    };

    buf.push_back(0xFF); buf.push_back(0xD8); // SOI
    buf.push_back(0xFF); buf.push_back(0xE1); // APP1
    // Length placeholder (big-endian)
    size_t len_pos = buf.size();
    buf.push_back(0); buf.push_back(0);

    // "Exif\0\0"
    buf.insert(buf.end(), {'E', 'x', 'i', 'f', 0, 0});
    // TIFF header
    if (little_endian) { buf.push_back('I'); buf.push_back('I'); }
    else               { buf.push_back('M'); buf.push_back('M'); }
    push16(42);
    push32(8); // IFD0 offset

    // IFD0: 1 entry
    push16(1);
    push16(0x0112); // Orientation tag
    push16(3);      // SHORT
    push32(1);      // count
    push16(orientation);
    push16(0);
    push32(0); // next IFD

    uint16_t seg_len = static_cast<uint16_t>(buf.size() - len_pos);
    buf[len_pos] = static_cast<uint8_t>((seg_len >> 8) & 0xFF);
    buf[len_pos + 1] = static_cast<uint8_t>(seg_len & 0xFF);

    buf.push_back(0xFF); buf.push_back(0xD9); // EOI
    return buf;
}

void test_exif_and_image_ops() {
    auto le6 = make_synthetic_exif_jpeg(6, true);
    auto be8 = make_synthetic_exif_jpeg(8, false);
    CHECK(parse_jpeg_exif_orientation(le6.data(), le6.size()) == 6);
    CHECK(parse_jpeg_exif_orientation(be8.data(), be8.size()) == 8);
    CHECK(exif_orientation_to_transform(6).cw_rotations == 1);
    CHECK(exif_orientation_to_transform(8).cw_rotations == 3);
    CHECK(exif_orientation_to_transform(1).is_identity());

    // Synthetic 80x40 RGBA surface (vivid red-teal half/half)
    SurfacePtr surf(SDL_CreateRGBSurfaceWithFormat(0, 80, 40, 32, SDL_PIXELFORMAT_RGBA32));
    CHECK(surf != nullptr);
    auto* px = static_cast<uint8_t*>(surf->pixels);
    for (int y = 0; y < 40; ++y) {
        uint8_t* row = px + y * surf->pitch;
        for (int x = 0; x < 80; ++x) {
            row[x * 4 + 0] = (x < 40) ? 200 : 40;
            row[x * 4 + 1] = 100;
            row[x * 4 + 2] = (x < 40) ? 50 : 200;
            row[x * 4 + 3] = 255;
        }
    }

    // Downscale preserving 2:1 aspect
    SurfacePtr ds = image_ops::downscale_box(surf.get(), 20);
    CHECK(ds && ds->w == 20 && ds->h == 10);

    // Large-ratio pre-filter path: a vertical gradient 2000x1500 -> 384 must keep row
    // means on the expected ramp (box averaging of a linear gradient is exact except
    // for edge rows), proving the integer halving pre-filter does not distort output.
    {
        SurfacePtr big(SDL_CreateRGBSurfaceWithFormat(0, 2000, 1500, 32, SDL_PIXELFORMAT_RGBA32));
        CHECK(big != nullptr);
        auto* bpx = static_cast<uint8_t*>(big->pixels);
        for (int y = 0; y < 1500; ++y) {
            uint8_t* row = bpx + y * big->pitch;
            const uint8_t v = static_cast<uint8_t>(255 * y / 1499);
            for (int x = 0; x < 2000; ++x) {
                row[x * 4 + 0] = v;
                row[x * 4 + 1] = v;
                row[x * 4 + 2] = v;
                row[x * 4 + 3] = 255;
            }
        }
        SurfacePtr bigds = image_ops::downscale_box(big.get(), 384);
        CHECK(bigds && bigds->w == 384 && bigds->h == 288);
        if (bigds) {
            const auto* dp = static_cast<const uint8_t*>(bigds->pixels);
            bool ok = true;
            for (int y = 0; y < 288 && ok; ++y) {
                const double expected = 255.0 * (y + 0.5) / 288.0;
                uint64_t sum = 0;
                const uint8_t* row = dp + y * bigds->pitch;
                for (int x = 0; x < 384; ++x) sum += row[x * 4 + 0];
                const double mean = static_cast<double>(sum) / 384.0;
                if (std::abs(mean - expected) > 3.0) ok = false;
            }
            CHECK(ok);
        }
    }

    // Rotate 90 CW swaps dimensions
    SurfacePtr rot = image_ops::rotate_cw(surf.get(), 1);
    CHECK(rot && rot->w == 40 && rot->h == 80);

    // Crop half width & half height
    SurfacePtr cropped = image_ops::crop_normalized(surf.get(), 0.25f, 0.25f, 0.75f, 0.75f);
    CHECK(cropped && cropped->w == 40 && cropped->h == 20);

    // Desaturate (-100) makes R == G == B
    EditParams gray_p;
    gray_p.saturation = -100.0f;
    SurfacePtr gray = image_ops::apply_color_adjustments(surf.get(), gray_p);
    CHECK(gray != nullptr);
    const uint8_t* gp = static_cast<const uint8_t*>(gray->pixels);
    CHECK(std::abs(static_cast<int>(gp[0]) - static_cast<int>(gp[1])) <= 1);
    CHECK(std::abs(static_cast<int>(gp[1]) - static_cast<int>(gp[2])) <= 1);

    // Brightness +50 increases pixel values
    EditParams bright_p;
    bright_p.brightness = 50.0f;
    SurfacePtr bright = image_ops::apply_color_adjustments(surf.get(), bright_p);
    CHECK(bright != nullptr);
    const uint8_t* bp = static_cast<const uint8_t*>(bright->pixels);
    CHECK(bp[0] > px[0] && bp[1] > px[1] && bp[2] > px[2]);

    // Save PNG & JPG round-trip
    fs::path tmp_png = fs::temp_directory_path() / "kujira_test_save.png";
    fs::path tmp_jpg = fs::temp_directory_path() / "kujira_test_save.jpg";
    CHECK(image_ops::save_surface(surf.get(), tmp_png));
    CHECK(image_ops::save_surface(surf.get(), tmp_jpg, 90));
    CHECK(fs::exists(tmp_png) && fs::file_size(tmp_png) > 50);
    CHECK(fs::exists(tmp_jpg) && fs::file_size(tmp_jpg) > 50);

    // Non-destructive copy naming
    fs::path copy1 = image_ops::make_edited_copy_path(tmp_jpg);
    CHECK(copy1.filename() == "kujira_test_save_edited.jpg");

    std::error_code ec;
    fs::remove(tmp_png, ec);
    fs::remove(tmp_jpg, ec);

    // Load synthetic fixture images (JPG, WebP, and inside CBZ!)
    fs::path pics_dir = fixtures::library().root;
    SurfacePtr whale = image_ops::load_media_surface(MediaKey{pics_dir / "fin-whale-1.jpg", "", 0, 0});
    CHECK(whale && whale->w > 100 && whale->h > 100);

    SurfacePtr webp = image_ops::load_media_surface(MediaKey{pics_dir / "12" / "1.webp", "", 0, 0});
    CHECK(webp && webp->w > 100 && webp->h > 100);

    SurfacePtr cbz_pg = image_ops::load_media_surface(MediaKey{pics_dir / "184.cbz", "184/1.jpeg", 0, 0});
    CHECK(cbz_pg && cbz_pg->w > 100 && cbz_pg->h > 100);

    // Whale window icon generation
    SurfacePtr icon = vector_icons::create_whale_window_icon(64);
    CHECK(icon && icon->w == 64 && icon->h == 64);

    // Aspect-preserving fit check (16:9 inside 200x200 stays 200x113 centered)
    Rect fit = ui_draw::fit_aspect(1920, 1080, Rect{0, 0, 200, 200});
    CHECK(fit.w == 200 && fit.h == 113 && fit.x == 0 && fit.y > 40);

    std::printf("[PASS] test_exif_and_image_ops\n");
}

void test_thumb_cache_and_lru() {
    fs::path cache_dir = fs::temp_directory_path() / "kujira_test_cache";
    std::error_code ec;
    fs::remove_all(cache_dir, ec);

    SDL_Window* win = SDL_CreateWindow("test", 0, 0, 64, 64, SDL_WINDOW_HIDDEN);
    CHECK(win != nullptr);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    CHECK(ren != nullptr);

    {
        ThumbCache cache(cache_dir, 16, 2);
        fs::path pics_dir = fixtures::library().root;
        MediaKey k1{pics_dir / "fin-whale-1.jpg", "", 1, 100};
        MediaKey k2{pics_dir / "184.cbz", "184/1.jpeg", 1, 100};

        (void)cache.request_texture(k1, 200);
        (void)cache.request_texture(k2, 200);

        // Wait up to 4 seconds for worker threads to finish decoding & disk-caching
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        while (cache.gpu_cached_count() < 2 && std::chrono::steady_clock::now() < deadline) {
            cache.pump_uploads(ren, 20.0);
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }

        CHECK(cache.gpu_cached_count() == 2);
        CHECK(fs::exists(cache.disk_thumb_path(k1)));
        CHECK(fs::exists(cache.disk_thumb_path(k2)));

        ThumbTexture t1 = cache.request_texture(k1, 200);
        CHECK(t1.texture != nullptr && t1.width > 0 && t1.height > 0);
        CHECK(std::max(t1.width, t1.height) <= ThumbCache::kThumbMaxDim);

        // request_cached_only returns disk-cached thumbnails without touching uncached items
        cache.clear_gpu();
        MediaKey uncached{pics_dir / "552749.jpg", "", 1, 100};
        CHECK(!fs::exists(cache.disk_thumb_path(uncached)));
        (void)cache.request_cached_only(uncached, 200);
        CHECK(!cache.has_active_work()); // Uncached item was NOT queued!

        (void)cache.request_cached_only(k1, 200); // Disk thumbnail exists for k1!
        auto deadline2 = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (cache.gpu_cached_count() < 1 && std::chrono::steady_clock::now() < deadline2) {
            cache.pump_uploads(ren, 20.0);
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
        CHECK(cache.gpu_cached_count() == 1);
    }

    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    fs::remove_all(cache_dir, ec);
    std::printf("[PASS] test_thumb_cache_and_lru\n");
}

void test_utf8_and_cache_prune() {
    // 1. UTF-8 path round-trip with Nordic / European characters
    const std::string utf8_name = "Påske_Søndag_Åse_2026.jpg";
    fs::path p = utf8_to_path("ferie_øyer/" + utf8_name);
    CHECK(path_filename_utf8(p) == utf8_name);
    CHECK(path_stem_utf8(p) == "Påske_Søndag_Åse_2026");
    CHECK(path_generic_utf8(p) == "ferie_øyer/" + utf8_name);

    // MediaKey WPD unique_id formatting
    MediaKey wpd_key;
    wpd_key.file_path = utf8_to_path("IMG_1234.JPG");
    wpd_key.wpd_device_id = "usb#vid_04a9";
    wpd_key.wpd_object_id = "o10023";
    CHECK(wpd_key.is_wpd_object());
    CHECK(wpd_key.unique_id() == "wpd://usb#vid_04a9|o10023");

    // 2. Bounded disk cache pruning evicts oldest files & abandoned .tmp.jpg files
    fs::path tmp_thumbs = fs::temp_directory_path() / "kujira_test_prune_thumbs";
    std::error_code ec;
    fs::remove_all(tmp_thumbs, ec);
    fs::create_directories(tmp_thumbs, ec);

    auto write_file_bytes = [](const fs::path& f, size_t nbytes, int age_offset_sec) {
        std::ofstream out(f, std::ios::binary);
        std::string data(nbytes, 'X');
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.close();
        std::error_code sec;
        auto now = fs::file_time_type::clock::now();
        fs::last_write_time(f, now + std::chrono::seconds(age_offset_sec), sec);
    };

    write_file_bytes(tmp_thumbs / "old_1.jpg", 2000, -300);
    write_file_bytes(tmp_thumbs / "old_2.jpg", 2000, -200);
    write_file_bytes(tmp_thumbs / "mid_3.jpg", 2000, -100);
    write_file_bytes(tmp_thumbs / "new_4.jpg", 2000, -10);
    write_file_bytes(tmp_thumbs / "stale.tmp.jpg", 500, -50);

    size_t removed = ThumbCache::prune_disk_cache(tmp_thumbs, 4500, 10);
    CHECK(removed == 2); // old_1 & old_2 pruned so total <= 4500 bytes (mid_3 + new_4 = 4000)
    CHECK(!fs::exists(tmp_thumbs / "old_1.jpg"));
    CHECK(!fs::exists(tmp_thumbs / "old_2.jpg"));
    CHECK(!fs::exists(tmp_thumbs / "stale.tmp.jpg"));
    CHECK(fs::exists(tmp_thumbs / "mid_3.jpg"));
    CHECK(fs::exists(tmp_thumbs / "new_4.jpg"));

    // Prune by max_files cap
    size_t removed2 = ThumbCache::prune_disk_cache(tmp_thumbs, 100000, 1);
    CHECK(removed2 == 1);
    CHECK(!fs::exists(tmp_thumbs / "mid_3.jpg"));
    CHECK(fs::exists(tmp_thumbs / "new_4.jpg"));

    // 3. Re-scanning a JPEG folder populates & hits persistent EXIF date cache cleanly
    fs::path pics_dir = fixtures::library().root;
    auto scan1 = LibraryIndex::scan_directory(pics_dir, SortMode::Date);
    auto scan2 = LibraryIndex::scan_directory(pics_dir, SortMode::Date);
    CHECK(scan1.size() == scan2.size());
    CHECK(!scan1.empty());
    CHECK(fs::exists(platform::cache_dir() / "exif_dates.cache"));

    // 4. Regression test: draw_text_ellipsized on multi-byte UTF-8 labels (e.g. "Gjør om",
    //    "Rückgängig", "Påske_Søndag_Åse") must always terminate cleanly at every width!
    {
        SDL_Window* win = SDL_CreateWindow("utf8_test", 0, 0, 200, 64, SDL_WINDOW_HIDDEN);
        SDL_Renderer* ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE) : nullptr;
        FontManager fm;
        if (ren && fm.init()) {
            const char* samples[] = {
                "Gjør om", "Tilbakestill", "Rückgängig", "Påske_Søndag_Åse", "Återställ", "Rétablir",
            };
            for (const char* s : samples) {
                for (int w = 9; w <= 90; w += 5) {
                    fm.draw_text_ellipsized(ren, s, 0, 0, w, 14, Color{255, 255, 255, 255});
                }
            }
        }
        if (ren) SDL_DestroyRenderer(ren);
        if (win) SDL_DestroyWindow(win);
    }

    // 5. Platform hooks smoke test (font discovery + WPD COM camera detection on Windows/Wine)
    {
        auto pics = platform::default_picture_dirs();
        CHECK(!pics.empty());
        CHECK(!platform::config_dir().empty());
        CHECK(!platform::cache_dir().empty());
        CHECK(!platform::find_ui_font_path().empty());
        FontManager fm_check;
        CHECK(fm_check.init());
        // Calling detect_camera_devices() repeatedly must stay fast & never spam WPD COM errors
        auto devs1 = platform::detect_camera_devices();
        auto devs2 = platform::detect_camera_devices();
        (void)devs1;
        (void)devs2;
        std::string sys_lang = platform::detect_system_language();
        CHECK(sys_lang.size() == 2);
    }

    // 6. Frameless TopBar: empty middle space is draggable, window control buttons trigger callbacks
    {
        FontManager fm;
        TopBar tb;
        int min_hits = 0, max_hits = 0, close_hits = 0;
        TopBarCallbacks tcb;
        tcb.on_window_minimize = [&]() { ++min_hits; };
        tcb.on_window_toggle_maximize = [&]() { ++max_hits; };
        tcb.on_window_close = [&]() { ++close_hits; };
        tb.set_callbacks(std::move(tcb));
        tb.set_mode(TopBarMode::GalleryRoot);
        tb.layout(1280, fm);

        // Middle of TopBar is empty & draggable; far-right close button is NOT draggable
        CHECK(tb.is_draggable_point(420, TopBar::kMainHeight / 2));
        CHECK(!tb.is_draggable_point(1280 - 20, TopBar::kMainHeight / 2));
        CHECK(!tb.is_draggable_point(420, TopBar::kMainHeight + 20));

        // Click Close, Maximize, Minimize buttons on far right (10px pad, 32px wide, 4px gap)
        auto click = [&](int x, int y) {
            SDL_Event dn{};
            dn.type = SDL_MOUSEBUTTONDOWN;
            dn.button.button = SDL_BUTTON_LEFT;
            dn.button.x = x;
            dn.button.y = y;
            tb.handle_event(dn);
            SDL_Event up{};
            up.type = SDL_MOUSEBUTTONUP;
            up.button.button = SDL_BUTTON_LEFT;
            up.button.x = x;
            up.button.y = y;
            tb.handle_event(up);
        };
        const int cy = TopBar::kMainHeight / 2;
        click(1280 - 10 - 16, cy);              // Close
        click(1280 - 10 - 32 - 4 - 16, cy);     // Maximize/Restore
        click(1280 - 10 - 64 - 8 - 16, cy);     // Minimize
        CHECK(close_hits == 1);
        CHECK(max_hits == 1);
        CHECK(min_hits == 1);
    }

    fs::remove_all(tmp_thumbs, ec);
    std::printf("[PASS] test_utf8_and_cache_prune\n");
}

void test_exif_overflow_and_atomic_saves() {
    // 1. Malformed EXIF with 32-bit unsigned overflow offsets must never crash or read OOB
    {
        // Minimal JPEG SOI + APP1 ("Exif\0\0" + Little-Endian TIFF with ifd0_off = 0xFFFFFFFF)
        const std::vector<uint8_t> bad_ifd0 = {
            0xFF, 0xD8,
            0xFF, 0xE1, 0x00, 0x12, // APP1, len=18
            'E', 'x', 'i', 'f', 0x00, 0x00,
            'I', 'I', 0x2A, 0x00,
            0xFF, 0xFF, 0xFF, 0xFF, // ifd0_off = 0xFFFFFFFF (wraps on +2 in uint32_t!)
        };
        ExifInfo info = parse_jpeg_exif(bad_ifd0.data(), bad_ifd0.size());
        CHECK(info.orientation == 1);
    }
    {
        // Malformed EXIF with Exif sub-IFD containing a rational offset of 0xFFFFFFFC (wraps on +8!)
        std::vector<uint8_t> bad_rat = {
            0xFF, 0xD8,
            0xFF, 0xE1, 0x00, 0x36, // APP1, len=54 (2 + 6 + 46)
            'E', 'x', 'i', 'f', 0x00, 0x00,
            // TIFF header (8 bytes)
            'I', 'I', 0x2A, 0x00, 0x08, 0x00, 0x00, 0x00,
            // IFD0 at offset 8: 1 entry (ExifIFDPointer 0x8769 -> offset 22)
            0x01, 0x00,
            0x69, 0x87, 0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0x16, 0x00, 0x00, 0x00,
            // Exif sub-IFD at offset 22: 1 entry (FNumber 0x829D, type 5 rational, offset 0xFFFFFFFC)
            0x01, 0x00,
            0x9D, 0x82, 0x05, 0x00, 0x01, 0x00, 0x00, 0x00, 0xFC, 0xFF, 0xFF, 0xFF,
            0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        };
        ExifInfo info = parse_jpeg_exif(bad_rat.data(), bad_rat.size());
        CHECK(info.f_number == 0.0);
    }

    // 2. Atomic saves overwrite cleanly without leaving `.tmp` artifacts behind
    std::error_code ec;
    fs::path tmp_dir = fs::temp_directory_path() / "kujira_atomic_test";
    fs::remove_all(tmp_dir, ec);
    fs::create_directories(tmp_dir, ec);

    fs::path ini_p = tmp_dir / "settings.ini";
    Settings s;
    s.thumb_size = 256;
    CHECK(s.save(ini_p));
    s.thumb_size = 310;
    CHECK(s.save(ini_p)); // Overwrite existing file atomically
    fs::path ini_tmp = ini_p;
    ini_tmp += ".tmp";
    CHECK(!fs::exists(ini_tmp, ec));
    Settings s2;
    CHECK(s2.load(ini_p));
    CHECK(s2.thumb_size == 310);

    fs::path rp_p = tmp_dir / "reading_progress.ini";
    ReadingProgress rp;
    rp.set_page("book_alpha", 7);
    CHECK(rp.save(rp_p));
    rp.set_page("book_alpha", 12);
    CHECK(rp.save(rp_p));
    fs::path rp_tmp = rp_p;
    rp_tmp += ".tmp";
    CHECK(!fs::exists(rp_tmp, ec));
    ReadingProgress rp2;
    CHECK(rp2.load(rp_p));
    CHECK(rp2.get_page("book_alpha") == 12);

    // Eviction at the cap is deterministic FIFO (oldest added first), and updating an
    // existing book does not re-queue it.
    ReadingProgress ev;
    for (int i = 0; i < static_cast<int>(ReadingProgress::kMaxBooks); ++i) {
        ev.set_page("book_" + std::to_string(i), i + 1);
    }
    CHECK(ev.get_page("book_0") == 1);
    CHECK(ev.get_page("book_499") == 500);
    ev.set_page("book_new", 5); // over cap: evicts book_0 (oldest added)
    CHECK(ev.get_page("book_0") == 0);
    CHECK(ev.get_page("book_1") == 2);
    CHECK(ev.get_page("book_499") == 500);
    CHECK(ev.get_page("book_new") == 5);
    ev.set_page("book_5", 9); // update keeps queue position
    ev.set_page("book_x", 1); // evicts book_1, not book_5
    CHECK(ev.get_page("book_1") == 0);
    CHECK(ev.get_page("book_5") == 9);

    fs::remove_all(tmp_dir, ec);
    std::printf("[PASS] test_exif_overflow_and_atomic_saves\n");
}

void test_expanded_date_interleaving() {
    // Verify Folders: Line mode sorted by Date interleaves loose root photos and newly-created
    // date subfolders strictly by actual photo EXIF dates (never putting old root photos above
    // newer imported folders, and never letting folder creation mtime override older EXIF dates).
    std::error_code ec;
    fs::path tmp_root = fs::temp_directory_path() / "kujira_expanded_date_test";
    fs::remove_all(tmp_root, ec);
    fs::create_directories(tmp_root / "2026-12-06", ec);
    fs::create_directories(tmp_root / "2021-05-10", ec);

    auto write_exif_jpg = [](const fs::path& dst, const std::string& exif_dt) {
        std::vector<uint8_t> jpg;
        jpg.push_back(0xFF); jpg.push_back(0xD8);
        // APP1 EXIF with DateTimeOriginal (0x9003) in Exif sub-IFD
        std::string dt_str = exif_dt;
        dt_str.push_back('\0');
        const uint32_t ifd0_off = 8;
        const uint32_t exif_ifd_off = 22;
        const uint32_t dt_off = 36;
        std::vector<uint8_t> tiff;
        auto push_u16 = [&](uint16_t v) {
            tiff.push_back(static_cast<uint8_t>(v & 0xFF));
            tiff.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        };
        auto push_u32 = [&](uint32_t v) {
            tiff.push_back(static_cast<uint8_t>(v & 0xFF));
            tiff.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
            tiff.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
            tiff.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
        };
        tiff.push_back('I'); tiff.push_back('I');
        push_u16(42);
        push_u32(ifd0_off);
        // IFD0 at 8 (14 bytes: 2 + 12)
        push_u16(1);
        push_u16(0x8769); push_u16(4); push_u32(1); push_u32(exif_ifd_off);
        // Exif IFD at 22 (14 bytes: 2 + 12)
        push_u16(1);
        push_u16(0x9003); push_u16(2); push_u32(static_cast<uint32_t>(dt_str.size())); push_u32(dt_off);
        for (char c : dt_str) tiff.push_back(static_cast<uint8_t>(c));

        const uint16_t seg_len = static_cast<uint16_t>(2 + 6 + tiff.size());
        jpg.push_back(0xFF); jpg.push_back(0xE1);
        jpg.push_back(static_cast<uint8_t>((seg_len >> 8) & 0xFF));
        jpg.push_back(static_cast<uint8_t>(seg_len & 0xFF));
        const char hdr[6] = {'E', 'x', 'i', 'f', '\0', '\0'};
        jpg.insert(jpg.end(), hdr, hdr + 6);
        jpg.insert(jpg.end(), tiff.begin(), tiff.end());
        jpg.push_back(0xFF); jpg.push_back(0xD9);

        std::ofstream out(dst, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(jpg.data()), static_cast<std::streamsize>(jpg.size()));
    };

    // Older loose photo in root (2023), newest imported folder (2026), oldest imported folder (2021)
    write_exif_jpg(tmp_root / "old_root.jpg", "2023:06:15 12:00:00");
    write_exif_jpg(tmp_root / "2026-12-06" / "newest_import.jpg", "2026:12:06 14:30:00");
    write_exif_jpg(tmp_root / "2021-05-10" / "oldest_import.jpg", "2021:05:10 09:15:00");

    auto items = LibraryIndex::scan_roots_expanded({tmp_root}, SortMode::Date);
    CHECK(items.size() == 3);
    if (items.size() == 3) {
        CHECK(items[0].name == "newest_import.jpg");
        CHECK(items[1].name == "old_root.jpg");
        CHECK(items[2].name == "oldest_import.jpg");
    }

    fs::remove_all(tmp_root, ec);
    std::printf("[PASS] test_expanded_date_interleaving\n");
}

void test_delete_restore_thumb_and_lightbox_sync() {
    std::error_code ec;
    fs::path tmp_root = fs::temp_directory_path() / "kujira_test_delete_restore";
    fs::remove_all(tmp_root, ec);
    fs::create_directories(tmp_root / "cache", ec);
    fs::create_directories(tmp_root / "trash", ec);

    SurfacePtr surf(SDL_CreateRGBSurfaceWithFormat(0, 64, 48, 32, SDL_PIXELFORMAT_RGBA32));
    CHECK(surf != nullptr);
    SDL_FillRect(surf.get(), nullptr, SDL_MapRGBA(surf->format, 40, 140, 210, 255));

    fs::path img1 = tmp_root / "photo1.png";
    fs::path img2 = tmp_root / "photo2.png";
    fs::path img3 = tmp_root / "photo3.png";
    CHECK(image_ops::save_surface(surf.get(), img1));
    CHECK(image_ops::save_surface(surf.get(), img2));
    CHECK(image_ops::save_surface(surf.get(), img3));

    auto make_key = [](const fs::path& p) {
        std::error_code kec;
        MediaKey mk;
        mk.file_path = p;
        mk.mtime = platform::file_mtime_seconds(p);
        mk.file_size = fs::file_size(p, kec);
        return mk;
    };

    MediaKey k1 = make_key(img1);
    MediaKey k2 = make_key(img2);
    MediaKey k3 = make_key(img3);

    // 1. Simulate trashing photo1, attempting a thumb decode while missing, then restoring it
    fs::path trashed = tmp_root / "trash" / "photo1.png";
    fs::rename(img1, trashed, ec);
    CHECK(!ec);

    {
        ThumbCache cache(tmp_root / "cache", 32, 1);
        (void)cache.request_texture(k1, 200);
        for (int i = 0; i < 100 && cache.has_active_work(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(cache.pending_upload_count() == 0);

        // Restore exact same file (same path, size, mtime)
        fs::rename(trashed, img1, ec);
        CHECK(!ec);

        (void)cache.request_texture(k1, 200);
        for (int i = 0; i < 200 && cache.pending_upload_count() == 0; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        // Restored file MUST NOT stay blacklisted in failed_!
        CHECK(cache.pending_upload_count() == 1);
    }

    // 2. Simulate deleting photo1 in Lightbox, then restoring it and syncing Lightbox list
    {
        LightboxView lb;
        lb.open({k1, k2, k3}, 0);
        CHECK(lb.image_count() == 3);
        CHECK(lb.current_media() && lb.current_media()->file_path == img1);

        CHECK(lb.remove_current_image());
        CHECK(lb.image_count() == 2);
        CHECK(lb.current_media() && lb.current_media()->file_path == img2);

        CHECK(lb.sync_image_list({k1, k2, k3}));
        CHECK(lb.image_count() == 3);
        CHECK(lb.current_index() == 1);
        CHECK(lb.current_media() && lb.current_media()->file_path == img2);
        CHECK(lb.prev_image());
        CHECK(lb.current_media() && lb.current_media()->file_path == img1);
        lb.shutdown();
    }

    // 3. Animated GIF: a multi-frame file loads through the view as an animation, and
    //    the frame-count / pixel budget policy keeps large animations bounded.
    {
        std::vector<uint8_t> gif_bytes = fixtures::base64_decode(kAnimGifBase64);
        {
            std::ofstream out(tmp_root / "anim.gif", std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(gif_bytes.data()),
                      static_cast<std::streamsize>(gif_bytes.size()));
            CHECK(out.good());
        }
        MediaKey k_anim = make_key(tmp_root / "anim.gif");
        {
            SDL_Window* win = SDL_CreateWindow("anim_test", 0, 0, 64, 64, SDL_WINDOW_HIDDEN);
            SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
            CHECK(win && ren);
            LightboxView lb;
            lb.open({k_anim}, 0);
            for (int w = 0; w < 100 && lb.is_loading(); ++w) {
                lb.update(0.016, ren);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            lb.update(0.016, ren);
            CHECK(lb.is_animating());
            lb.shutdown();

            // EXIF arrives with the async load (no synchronous read on the UI thread).
            {
                LightboxView lb2;
                lb2.open({make_key(fixtures::library().loose_jpg)}, 0);
                for (int w = 0; w < 100 && lb2.is_loading(); ++w) {
                    lb2.update(0.016, ren);
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                lb2.update(0.016, ren);
                CHECK(lb2.current_exif().date_taken_epoch > 0);
                lb2.shutdown();
            }
            SDL_DestroyRenderer(ren);
            SDL_DestroyWindow(win);
        }
        // 2000x2000 frames (~16 MB RGBA each) must stop well before the 240-frame cap.
        CHECK(LightboxView::anim_frames_within_budget(240, 2000ULL * 2000ULL) == 37);
        CHECK(LightboxView::anim_frames_within_budget(10, 2000ULL * 2000ULL) == 10);
        CHECK(LightboxView::anim_frames_within_budget(5000, 1000ULL * 1000ULL) == 150);
        CHECK(LightboxView::anim_frames_within_budget(240, 0) == 240);
    }

    fs::remove_all(tmp_root, ec);
    std::printf("[PASS] test_delete_restore_thumb_and_lightbox_sync\n");
}

void test_video_listing_and_import() {
    CHECK(is_supported_video_name("clip.mp4"));
    CHECK(is_supported_video_name("VID_20261206.MOV"));
    CHECK(is_supported_video_name("family.mkv"));
    CHECK(is_supported_video_name("sample.webm"));
    CHECK(!is_supported_video_name("photo.jpg"));
    CHECK(!is_supported_video_name("notes.txt"));
    CHECK(is_supported_media_name("clip.mp4"));
    CHECK(is_supported_media_name("photo.jpg"));

    std::error_code ec;
    fs::path tmp_root = fs::temp_directory_path() / "kujira_test_video";
    fs::path src_dir = tmp_root / "src" / "DCIM" / "Camera";
    fs::path dst_dir = tmp_root / "dst";
    fs::remove_all(tmp_root, ec);
    fs::create_directories(src_dir, ec);
    fs::create_directories(dst_dir, ec);

    SurfacePtr surf(SDL_CreateRGBSurfaceWithFormat(0, 32, 32, 32, SDL_PIXELFORMAT_RGBA32));
    CHECK(surf != nullptr);
    SDL_FillRect(surf.get(), nullptr, SDL_MapRGBA(surf->format, 60, 160, 220, 255));
    CHECK(image_ops::save_surface(surf.get(), src_dir / "IMG_001.jpg"));

    {
        std::ofstream vout(src_dir / "VID_002.mp4", std::ios::binary | std::ios::trunc);
        const char dummy_mp4[] = "fake-mp4-bytes-for-index-and-import-test";
        vout.write(dummy_mp4, sizeof(dummy_mp4));
    }

    // 1. Gallery scan lists both photo and video interleaved in the same folder
    auto items = LibraryIndex::scan_directory(src_dir, SortMode::Name);
    CHECK(items.size() == 2);
    if (items.size() == 2) {
        CHECK(items[0].kind == ItemKind::Image && items[0].name == "IMG_001.jpg");
        CHECK(items[1].kind == ItemKind::Video && items[1].name == "VID_002.mp4");
    }

    // 2. Camera Importer scans and imports both photo and video, and skips duplicates on rescan
    auto scan1 = Importer::scan_source(tmp_root / "src", dst_dir);
    CHECK(scan1.size() == 2);
    bool saw_video = false;
    for (const auto& it : scan1) {
        if (it.kind == ItemKind::Video && it.name == "VID_002.mp4") saw_video = true;
        CHECK(!it.already_imported);
    }
    CHECK(saw_video);

    std::vector<bool> sel(scan1.size(), true);
    ImportResult res = Importer::run_import(scan1, sel, dst_dir, ImportNaming::YearMonthDay);
    CHECK(res.imported_count == 2);
    CHECK(res.failed_count == 0);

    auto scan2 = Importer::scan_source(tmp_root / "src", dst_dir);
    CHECK(scan2.size() == 2);
    for (const auto& it : scan2) {
        CHECK(it.already_imported);
    }

    fs::remove_all(tmp_root, ec);
    std::printf("[PASS] test_video_listing_and_import\n");
}

void test_flat_folder_scan() {
    std::error_code ec;
    fs::path tmp_root = fs::temp_directory_path() / "kujira_test_flat_scan";
    fs::remove_all(tmp_root, ec);
    fs::create_directories(tmp_root / "trip_a", ec);
    fs::create_directories(tmp_root / "trip_b" / "nested", ec);

    SurfacePtr surf(SDL_CreateRGBSurfaceWithFormat(0, 16, 16, 32, SDL_PIXELFORMAT_RGBA32));
    CHECK(surf != nullptr);
    SDL_FillRect(surf.get(), nullptr, SDL_MapRGBA(surf->format, 90, 180, 220, 255));
    CHECK(image_ops::save_surface(surf.get(), tmp_root / "a_root.png"));

    auto write_dummy_video = [](const fs::path& p) {
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        const char data[] = "dummy-video-bytes";
        out.write(data, sizeof(data));
    };
    write_dummy_video(tmp_root / "trip_a" / "b_clip.mp4");
    write_dummy_video(tmp_root / "trip_b" / "nested" / "c_clip.mkv");

    // Depth 0: root files only (no subdirectories)
    auto flat_d0 = LibraryIndex::scan_directory_flat(tmp_root, SortMode::Name, false, 0);
    CHECK(flat_d0.size() == 1);
    if (!flat_d0.empty()) CHECK(flat_d0[0].name == "a_root.png");

    // Depth 1 (default): root + 1 level of subdirectories (skips trip_b/nested/)
    auto flat_d1 = LibraryIndex::scan_directory_flat(tmp_root, SortMode::Name);
    CHECK(flat_d1.size() == 2);
    if (flat_d1.size() == 2) {
        CHECK(flat_d1[0].name == "a_root.png");
        CHECK(flat_d1[1].name == "b_clip.mp4");
    }

    // Depth 2: includes nested grandchild folder trip_b/nested/c_clip.mkv
    auto flat = LibraryIndex::scan_directory_flat(tmp_root, SortMode::Name, false, 2);
    CHECK(flat.size() == 3);
    if (flat.size() == 3) {
        CHECK(flat[0].kind == ItemKind::Image && flat[0].name == "a_root.png");
        CHECK(flat[1].kind == ItemKind::Video && flat[1].name == "b_clip.mp4");
        CHECK(flat[2].kind == ItemKind::Video && flat[2].name == "c_clip.mkv");
        for (const auto& item : flat) {
            CHECK(item.section_header.empty());
            CHECK(item.kind != ItemKind::Directory);
        }
    }

    // Archives (.zip & .cbz) remain directory-like Archive cards even in Flat view,
    // and LibraryIndex::scan_archive() opens their pages as gallery items.
    const fs::path sample_cbz = fixtures::library().root / "archive_sample.cbz";
    const fs::path sample_zip = tmp_root / "trip_a" / "bundle.zip";
    if (fs::exists(sample_cbz, ec)) {
        fs::copy_file(sample_cbz, sample_zip, fs::copy_options::overwrite_existing, ec);
        CHECK(!ec);
        auto flat_with_zip = LibraryIndex::scan_directory_flat(tmp_root, SortMode::Name);
        bool saw_zip_card = false;
        for (const auto& it : flat_with_zip) {
            if (it.kind == ItemKind::Archive && it.path == sample_zip) {
                saw_zip_card = true;
            }
        }
        CHECK(saw_zip_card);

        auto arch_items = LibraryIndex::scan_archive(sample_zip, SortMode::Name);
        CHECK(!arch_items.empty());
        if (arch_items.size() >= 2) {
            CHECK(arch_items[0].kind == ItemKind::Image);
            CHECK(arch_items[0].previews[0].is_archive_member());
            CHECK(!(arch_items[0].previews[0] == arch_items[1].previews[0]));
        }
    }

    // Legacy settings migration: expand_folders = true without folder_mode loads as Line
    fs::path legacy_ini = tmp_root / "legacy.ini";
    {
        std::ofstream out(legacy_ini, std::ios::trunc);
        out << "[general]\nexpand_folders = true\n";
    }
    Settings legacy_s;
    CHECK(legacy_s.load(legacy_ini));
    CHECK(legacy_s.folder_mode == FolderDisplayMode::Line);

    fs::remove_all(tmp_root, ec);
    std::printf("[PASS] test_flat_folder_scan\n");
}

void test_sort_reverse_and_semver() {
    // Semver comparison for opt-in Check for Updates
    CHECK(platform::compare_semver("0.3.5", "v0.3.6") < 0);
    CHECK(platform::compare_semver("v0.3.5", "0.3.5") == 0);
    CHECK(platform::compare_semver("0.4.0", "v0.3.9") > 0);
    CHECK(platform::compare_semver("1.0.0", "0.9.99") > 0);
    CHECK(platform::compare_semver("0.3.5", "v0.3.5-beta1") == 0);

    // Reversed name & date sorting in LibraryIndex
    fs::path tmp = fs::temp_directory_path() / "kujira_test_sort_rev";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);
    fs::path sample = fixtures::library().root / "12" / "1.webp";
    fs::path fa = tmp / "a_first.webp";
    fs::path fb = tmp / "b_second.webp";
    fs::path fc = tmp / "c_third.webp";
    fs::copy_file(sample, fa, ec);
    fs::copy_file(sample, fb, ec);
    fs::copy_file(sample, fc, ec);
    auto now = fs::file_time_type::clock::now();
    fs::last_write_time(fa, now - std::chrono::hours(3), ec);
    fs::last_write_time(fb, now - std::chrono::hours(2), ec);
    fs::last_write_time(fc, now - std::chrono::hours(1), ec);

    auto name_asc = LibraryIndex::scan_directory(tmp, SortMode::Name, false);
    auto name_desc = LibraryIndex::scan_directory(tmp, SortMode::Name, true);
    CHECK(name_asc.size() == 3 && name_desc.size() == 3);
    CHECK(name_asc[0].name == "a_first.webp" && name_asc[2].name == "c_third.webp");
    CHECK(name_desc[0].name == "c_third.webp" && name_desc[2].name == "a_first.webp");

    auto date_new = LibraryIndex::scan_directory(tmp, SortMode::Date, false);
    auto date_old = LibraryIndex::scan_directory(tmp, SortMode::Date, true);
    CHECK(date_new.size() == 3 && date_old.size() == 3);
    CHECK(date_new[0].name == "c_third.webp" && date_new[2].name == "a_first.webp");
    CHECK(date_old[0].name == "a_first.webp" && date_old[2].name == "c_third.webp");

    // Shift-click range selection in GalleryView
    GalleryView gv;
    gv.set_items(name_asc, true);
    gv.set_selection_mode(true, false);
    gv.toggle_selection(0);
    gv.select_range_to(2);
    CHECK(gv.selected_count() == 3);

    fs::remove_all(tmp, ec);
    std::printf("[PASS] test_sort_reverse_and_semver\n");
}

void test_adaptive_frame_pacer() {
    // 60 Hz display: subtle 10-fps steps (60 -> 50 -> 40 -> 30 -> 20)
    const double dt60 = 1.0 / 60.0;
    FramePacer p60(dt60);
    CHECK(std::abs(p60.native_fps() - 60.0) < 0.1);
    CHECK(std::abs(p60.target_fps() - 60.0) < 0.1);
    CHECK(!p60.is_throttled());

    // Isolated 1-frame hiccup must NOT downshift
    bool missed = false;
    double dt = p60.compute_dt(0.0333, dt60, true, false, missed);
    CHECK(missed);
    CHECK(std::abs(dt - 0.0333) < 0.001);
    p60.observe_frame(0.0333, 0.004, 0.0333, missed, false);
    CHECK(std::abs(p60.target_fps() - 60.0) < 0.1);

    // 4 clean frames decay miss_score back down
    for (int i = 0; i < 4; ++i) {
        p60.observe_frame(dt60, 0.002, dt60, false, false);
    }
    CHECK(std::abs(p60.target_fps() - 60.0) < 0.1);

    // Sustained missed beats shift subtly by -10 fps: 60 -> 50 (NOT straight to 30!)
    p60.observe_frame(0.0333, 0.005, 0.0333, true, false);
    p60.observe_frame(0.0333, 0.005, 0.0333, true, false);
    CHECK(std::abs(p60.target_fps() - 50.0) < 0.1);
    CHECK(p60.is_throttled());
    CHECK(std::abs(p60.paced_dt() - 0.020) < 0.0005);

    // At 50 fps on 60 Hz VSync (5 frames per 100 ms: [33.33, 16.67, 16.67, 16.67, 16.67] ms):
    //   1) Total physics dt MUST equal exact wall-clock 100 ms (no autoscroll speedup!)
    //   2) Short 16.67 ms beats MUST return 16.67 ms, never inflated to 20/33 ms!
    //   3) Healthy 50 fps cadence MUST NOT false-trip down to 40 fps!
    const double pattern50[5] = {2.0 * dt60, dt60, dt60, dt60, dt60};
    double total_dt = 0.0;
    double prev = dt60;
    for (int cycle = 0; cycle < 3; ++cycle) {
        for (int k = 0; k < 5; ++k) {
            double rdt = pattern50[k];
            double fdt = p60.compute_dt(rdt, prev, true, false, missed);
            CHECK(!missed);
            CHECK(std::abs(fdt - rdt) < 0.0005);
            total_dt += fdt;
            p60.observe_frame(rdt, 0.003, 0.014, missed, false);
            prev = rdt;
        }
    }
    CHECK(std::abs(total_dt - 0.300) < 0.002);
    CHECK(std::abs(p60.target_fps() - 50.0) < 0.1);

    // Further overload after the 1.5s hold steps subtly 50 -> 40
    for (int i = 0; i < 65; ++i) {
        p60.observe_frame(0.035, 0.019, 0.035, false, false);
    }
    CHECK(std::abs(p60.target_fps() - 40.0) < 0.1);

    // Calm hysteresis: 3 seconds of healthy frames must NOT jump straight back to 60
    for (int i = 0; i < 120; ++i) {
        p60.observe_frame(p60.paced_dt(), 0.002, 0.012, false, false);
    }
    CHECK(std::abs(p60.target_fps() - 40.0) < 0.1);

    // Sustained headroom (~11s total) calmly upshifts 40 -> 50 -> 60
    for (int i = 0; i < 450; ++i) {
        p60.observe_frame(p60.paced_dt(), 0.002, 0.012, false, false);
    }
    CHECK(std::abs(p60.target_fps() - 60.0) < 0.1);

    // Bounce-back backoff: dropping right back down after an upshift increases recovery wait
    p60.observe_frame(0.0333, 0.005, 0.0333, true, false);
    p60.observe_frame(0.0333, 0.005, 0.0333, true, false);
    CHECK(std::abs(p60.target_fps() - 50.0) < 0.1);
    CHECK(p60.upshift_wait_sec() > FramePacer::kBaseUpshiftSec + 1.0);

    // Normal reading pause (< 10s) preserves cap, longer idle (>= 10s) resets to native 60
    p60.on_idle(4.0);
    CHECK(std::abs(p60.target_fps() - 50.0) < 0.1);
    p60.on_idle(7.0);
    CHECK(std::abs(p60.target_fps() - 60.0) < 0.1);

    // 120 Hz display steps down by 10 fps (120 -> 110) with 30 fps floor
    FramePacer p120(1.0 / 120.0);
    CHECK(std::abs(p120.native_fps() - 120.0) < 0.1);
    CHECK(std::abs(p120.min_fps() - 30.0) < 0.1);
    p120.observe_frame(0.018, 0.008, 0.018, true, false);
    p120.observe_frame(0.018, 0.008, 0.018, true, false);
    CHECK(std::abs(p120.target_fps() - 110.0) < 0.1);

    std::printf("[PASS] test_adaptive_frame_pacer\n");
}

void test_strip_resize_and_root_dropdown_ctx() {
    fs::path pics_dir = fixtures::library().root;
    auto pages = LibraryIndex::list_archive_images(pics_dir / "184.cbz");
    CHECK(pages.size() == 18);

    SDL_Window* win = SDL_CreateWindow("resize_ctx_test", 0, 0, 1000, 700, SDL_WINDOW_HIDDEN);
    SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    CHECK(win && ren);

    {
        FontManager fm;
        fm.init();
        const auto& theme = theme_palette(ThemeMode::DarkOcean);

        // 1. Horizontal strip reader stays anchored on the exact same page across
        //    windowed -> fullscreen -> windowed resize (both LTR and Manga RTL)
        StripReaderView view;
        Rect vp_win{0, 54, 1000, 646};
        Rect vp_full{0, 0, 1920, 1080};
        Rect vp_small{0, 54, 720, 480};

        view.open("184", pages, 1.0f, 0, StripDirection::Horizontal, 8);
        view.render(ren, vp_win, theme, fm);
        view.jump_to_page(8); // 1-based page 9
        view.render(ren, vp_win, theme, fm);
        const int h_page = view.current_page_one_based();
        CHECK(h_page == 9);

        view.render(ren, vp_full, theme, fm);
        CHECK(view.current_page_one_based() == h_page);
        view.render(ren, vp_win, theme, fm);
        CHECK(view.current_page_one_based() == h_page);

        // Manga RTL resize anchoring
        view.set_direction(StripDirection::HorizontalRTL);
        view.render(ren, vp_win, theme, fm);
        view.jump_to_page(10); // 1-based page 11
        view.render(ren, vp_win, theme, fm);
        const int rtl_page = view.current_page_one_based();
        CHECK(rtl_page == 11);
        view.render(ren, vp_full, theme, fm);
        CHECK(view.current_page_one_based() == rtl_page);

        // Vertical strip reader resize anchoring (windowed -> fullscreen -> small)
        view.set_direction(StripDirection::Vertical);
        view.render(ren, vp_win, theme, fm);
        view.jump_to_page(7); // 1-based page 8
        view.render(ren, vp_win, theme, fm);
        const int v_page = view.current_page_one_based();
        CHECK(v_page == 8);
        view.render(ren, vp_full, theme, fm);
        CHECK(view.current_page_one_based() == v_page);
        view.render(ren, vp_small, theme, fm);
        CHECK(view.current_page_one_based() == v_page);

        // 2. TopBar directory dropdown: right-click never passes through, opens context menu
        //    with numeric scan-depth input (0..10), "Add to Folder List" (temp), and "Remove from List" (saved)
        TopBar bar;
        int pinned_idx = -1;
        int removed_idx = -1;
        int depth_idx = -1;
        int depth_val = -1;
        TopBarCallbacks cb;
        cb.on_pin_temp_root = [&](int idx) { pinned_idx = idx; };
        cb.on_remove_root = [&](int idx) { removed_idx = idx; };
        cb.on_set_root_depth = [&](int idx, int d) {
            depth_idx = idx;
            depth_val = d;
        };
        bar.set_callbacks(std::move(cb));
        bar.set_mode(TopBarMode::GalleryRoot);
        bar.set_roots({fs::path("/saved/one"), fs::path("/saved/two"), fs::path("/tmp/opened")},
                      {1, 3, 0}, 2, 2, 0);
        bar.layout(1280, fm);

        auto click = [](Uint8 button, int x, int y) {
            SDL_Event e{};
            e.type = SDL_MOUSEBUTTONDOWN;
            e.button.button = button;
            e.button.x = x;
            e.button.y = y;
            return e;
        };
        auto release = [](Uint8 button, int x, int y) {
            SDL_Event e{};
            e.type = SDL_MOUSEBUTTONUP;
            e.button.button = button;
            e.button.x = x;
            e.button.y = y;
            return e;
        };
        auto keydown = [](SDL_Keycode sym) {
            SDL_Event e{};
            e.type = SDL_KEYDOWN;
            e.key.keysym.sym = sym;
            return e;
        };

        // Click the root switcher button (around x=80, y=27) to open dropdown
        CHECK(bar.handle_event(click(SDL_BUTTON_LEFT, 80, 27)));
        CHECK(bar.handle_event(release(SDL_BUTTON_LEFT, 80, 27)));
        CHECK(bar.dropdown_open());

        // Rows: 0=All(58..92), 1=saved/one(94..128), 2=saved/two(130..164), 3=tmp/opened(166..200)
        // Right-click temp folder row (row 3 -> y=180): must be consumed (no pass-through!)
        CHECK(bar.handle_event(click(SDL_BUTTON_RIGHT, 120, 180)));
        CHECK(bar.has_root_context_menu());
        // Context menu at x=120, y=180, w=230: depth row y=186..220 (plus btn x=316..340),
        // action row y=227..261.
        // Click '+' to bump temp folder depth from 0 -> 1
        CHECK(bar.handle_event(click(SDL_BUTTON_LEFT, 325, 200)));
        CHECK(depth_idx == 2 && depth_val == 1);
        // Type "1", "0", Enter to set depth to max limit 10
        CHECK(bar.handle_event(keydown(SDLK_1)));
        CHECK(bar.handle_event(keydown(SDLK_0)));
        CHECK(bar.handle_event(keydown(SDLK_RETURN)));
        CHECK(depth_idx == 2 && depth_val == 10);
        // Left-click "Add to Folder List" inside the context menu at (140, 244)
        CHECK(bar.handle_event(click(SDL_BUTTON_LEFT, 140, 244)));
        CHECK(pinned_idx == 2);

        // Right-click saved folder row 0 (row 1 -> y=110): must be consumed, then click "Remove from List"
        CHECK(bar.handle_event(click(SDL_BUTTON_RIGHT, 120, 110)));
        // Context menu at y=110 -> action row at y=157..191
        CHECK(bar.handle_event(click(SDL_BUTTON_LEFT, 140, 174)));
        CHECK(removed_idx == 0);

        // Right-click outside open dropdown must also be consumed & close dropdown
        CHECK(bar.dropdown_open());
        CHECK(bar.handle_event(click(SDL_BUTTON_RIGHT, 900, 400)));
        CHECK(!bar.dropdown_open());

        // 3. Settings scan_depth & per-directory dir_scan_depths INI persistence & clamping
        fs::path depth_ini = fs::temp_directory_path() / "kujira_test_depths.ini";
        std::error_code ec;
        fs::remove(depth_ini, ec);
        Settings ds;
        ds.default_scan_depth = 2;
        ds.add_directory(pics_dir);
        ds.add_directory(fs::temp_directory_path());
        ds.set_scan_depth_for(pics_dir, 99);                  // clamped to 10
        ds.set_scan_depth_for(fs::temp_directory_path(), -4); // clamped to 0
        CHECK(ds.save(depth_ini));

        Settings ds_loaded;
        CHECK(ds_loaded.load(depth_ini));
        CHECK(ds_loaded.default_scan_depth == 2);
        CHECK(ds_loaded.scan_depth_for(pics_dir) == 10);
        CHECK(ds_loaded.scan_depth_for(fs::temp_directory_path()) == 0);
        CHECK(ds_loaded.scan_depth_for(fs::path("/unconfigured/path")) == 2);
        fs::remove(depth_ini, ec);
    }

    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    std::printf("[PASS] test_strip_resize_and_root_dropdown_ctx\n");
}

void test_file_manager_mode_and_marquee_select() {
    GalleryView gv;
    gv.set_group_by_date(true);
    gv.set_selection_mode(true, true);

    // 25 items across two months: first 15 in Dec 2026, next 10 in Nov 2026
    std::vector<GalleryItem> items;
    items.reserve(25);
    const int64_t dec_ts = 1797292800; // 2026-12-15
    const int64_t nov_ts = 1794700800; // 2026-11-15
    for (int i = 0; i < 25; ++i) {
        GalleryItem it;
        it.kind = ItemKind::Image;
        it.name = "IMG_" + std::to_string(i + 1) + ".jpg";
        it.path = fs::path("/virtual/phone") / it.name;
        it.date_taken = (i < 15) ? dec_ts : nov_ts;
        it.mtime = it.date_taken;
        it.already_imported = false;
        it.previews.push_back(MediaKey{it.path, {}});
        items.push_back(std::move(it));
    }
    gv.set_items(std::move(items), true);
    CHECK(gv.selected_count() == 25);

    // Enable compact 64x64 file-manager mode
    gv.set_file_manager_mode(true);
    CHECK(gv.file_manager_mode());

    const Rect vp{0, 54, 960, 600};
    // Layout has pad_x=12, pad_y=10, header_h=30 -> first row starts at y = 54 + 10 + 30 = 94, cell_h=88
    // Drag a marquee over the first ~3 columns of row 0 (x=15..270, y=100..160) -> replaces all 25 with just those 3!
    auto send_mouse = [&](Uint32 type, int x, int y, Uint8 clicks = 1) {
        SDL_Event e{};
        e.type = type;
        if (type == SDL_MOUSEMOTION) {
            e.motion.x = x;
            e.motion.y = y;
        } else {
            e.button.button = SDL_BUTTON_LEFT;
            e.button.x = x;
            e.button.y = y;
            e.button.clicks = clicks;
        }
        gv.handle_event(e, vp);
    };

    send_mouse(SDL_MOUSEBUTTONDOWN, 14, 102);
    send_mouse(SDL_MOUSEMOTION, 260, 155);
    CHECK(gv.is_marquee_selecting());
    send_mouse(SDL_MOUSEBUTTONUP, 260, 155);
    CHECK(!gv.is_marquee_selecting());
    const int after_marquee = gv.selected_count();
    CHECK(after_marquee >= 2 && after_marquee <= 4);
    CHECK(gv.selected_flags()[0]);
    CHECK(gv.selected_flags()[1]);
    CHECK(!gv.selected_flags()[24]);

    // Section group-select: toggling section 0 selects all 15 Dec items; toggling again deselects them
    gv.toggle_section_selection(0);
    CHECK(gv.selected_count() == 15);
    gv.toggle_section_selection(0);
    CHECK(gv.selected_count() == 0);

    // Double-click in file-manager selection mode triggers on_activate without flipping item's selection
    int activated_idx = -1;
    gv.set_on_activate([&](size_t idx, const GalleryItem&) { activated_idx = static_cast<int>(idx); });
    gv.toggle_selection(0);
    CHECK(gv.selected_flags()[0]);
    send_mouse(SDL_MOUSEBUTTONDOWN, 40, 120, 1);
    send_mouse(SDL_MOUSEBUTTONUP, 40, 120, 1);
    send_mouse(SDL_MOUSEBUTTONDOWN, 40, 120, 2);
    send_mouse(SDL_MOUSEBUTTONUP, 40, 120, 2);
    CHECK(activated_idx == 0);
    CHECK(gv.selected_flags()[0]); // Restored to pre-click-1 state!

    // Marquee drag in normal gallery mode auto-triggers on_ensure_select_mode
    gv.set_selection_mode(false);
    bool ensured = false;
    gv.set_on_ensure_select_mode([&]() {
        ensured = true;
        gv.set_selection_mode(true, false);
    });
    send_mouse(SDL_MOUSEBUTTONDOWN, 14, 102);
    send_mouse(SDL_MOUSEMOTION, 180, 150);
    send_mouse(SDL_MOUSEBUTTONUP, 180, 150);
    CHECK(ensured);
    CHECK(gv.selection_mode());
    CHECK(gv.selected_count() >= 2);

    // Settings window_maximized roundtrip
    {
        fs::path max_ini = fs::temp_directory_path() / "kujira_test_maximized.ini";
        std::error_code ec;
        fs::remove(max_ini, ec);
        Settings s1;
        s1.window_width = 1100;
        s1.window_height = 720;
        s1.window_maximized = true;
        CHECK(s1.save(max_ini));

        Settings s2;
        CHECK(s2.load(max_ini));
        CHECK(s2.window_width == 1100);
        CHECK(s2.window_height == 720);
        CHECK(s2.window_maximized == true);
        fs::remove(max_ini, ec);
    }

    // Responsive TopBar: compresses text buttons into icons on narrow windows while preserving drag space
    {
        SDL_Window* win = SDL_CreateWindow("tb", 0, 0, 900, 600, SDL_WINDOW_HIDDEN);
        SDL_Renderer* ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE) : nullptr;
        if (win && ren) {
            FontManager fm;
            fm.init(platform::find_ui_font_path());
            TopBar tb;
            tb.set_mode(TopBarMode::GalleryRoot);
            tb.set_gallery_has_images(true);
            tb.layout(1400, fm);
            CHECK(!tb.is_compact());
            CHECK(tb.middle_drag_gap() >= 112);

            tb.layout(860, fm);
            CHECK(tb.is_compact());
            CHECK(tb.middle_drag_gap() >= 96);

            tb.set_mode(TopBarMode::GallerySelect);
            tb.layout(860, fm);
            CHECK(tb.is_compact());
            CHECK(tb.middle_drag_gap() >= 96);

            fm.shutdown();
        }
        if (ren) SDL_DestroyRenderer(ren);
        if (win) SDL_DestroyWindow(win);
    }

    std::printf("[PASS] test_file_manager_mode_and_marquee_select\n");
}

} // namespace

int main(int /*argc*/, char* /*argv*/[]) {
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG | IMG_INIT_WEBP);
    TTF_Init();

    test_natural_sort();
    test_settings_roundtrip();
    test_zip_and_library_index();
    test_exif_and_image_ops();
    test_thumb_cache_and_lru();
    test_strip_reader_anchored_zoom();
    test_exif_dates_and_favorites();
    test_photo_engine_library();
    test_camera_importer();
    test_scale_2500_images_and_whale_loader();
    test_i18n_and_foldable_sections();
    test_utf8_and_cache_prune();
    test_exif_overflow_and_atomic_saves();
    test_expanded_date_interleaving();
    test_delete_restore_thumb_and_lightbox_sync();
    test_video_listing_and_import();
    test_flat_folder_scan();
    test_sort_reverse_and_semver();
    test_adaptive_frame_pacer();
    test_strip_resize_and_root_dropdown_ctx();
    test_file_manager_mode_and_marquee_select();

    fixtures::cleanup();

    TTF_Quit();
    IMG_Quit();
    SDL_Quit();

    if (g_failures > 0) {
        std::fprintf(stderr, "TOTAL FAILURES: %d\n", g_failures);
        return 1;
    }
    std::printf("ALL KUJIRA UNIT TESTS PASSED!\n");
    return 0;
}
