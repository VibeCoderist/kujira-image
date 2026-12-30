// View / UI test groups test groups — part of the kujira_tests suite (driver: tests/test_main.cpp).

#include "test_support.hpp"

#include "app/App.hpp"
#include "app/EventEffect.hpp"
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
#include "ui/Button.hpp"
#include "ui/CursorPolicy.hpp"
#include "ui/FontManager.hpp"
#include "ui/MenuModel.hpp"
#include "ui/PointerState.hpp"
#include "ui/ScrollBar.hpp"
#include "ui/Slider.hpp"
#include "ui/Theme.hpp"
#include "ui/TopBar.hpp"
#include "ui/VectorIcons.hpp"
#include "views/GalleryView.hpp"
#include "views/LightboxView.hpp"

#include <SDL2/SDL_image.h>
#include "views/StripReaderView.hpp"

#include "test_fixtures.hpp"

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


void test_strip_reader_anchored_zoom() {
    fs::path pics_dir = fixtures::library().root;
    auto pages = LibraryIndex::list_archive_images(pics_dir / "184.cbz");
    CHECK(pages.size() == 18);

    fixtures::RenderContext rc("strip_test", 1000, 800);
    CHECK(rc.valid());
    SDL_Renderer* ren = rc.renderer;

    {
        fixtures::TestFonts tfm;
        FontManager& fm = tfm.fonts;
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
        view.render(ren, vp, fixtures::dark_palette(), fm);
        int page_before = view.current_page_one_based();
        CHECK(page_before >= 5);

        // Zoom in sharply (1.0 -> 2.0) and verify we stay on the same page!
        view.set_zoom(2.0f, vp, vp.h * 0.35, false);
        view.render(ren, vp, fixtures::dark_palette(), fm);
        int page_after_in = view.current_page_one_based();
        CHECK(page_after_in == page_before);

        // Zoom out sharply (2.0 -> 0.55) and verify we STILL stay on the same page!
        view.set_zoom(0.55f, vp, vp.h * 0.35, false);
        view.render(ren, vp, fixtures::dark_palette(), fm);
        int page_after_out = view.current_page_one_based();
        CHECK(page_after_out == page_before);

        // Switch to Horizontal comic mode + custom 24px page margin and verify page stays anchored!
        view.set_page_margin(24);
        CHECK(view.page_margin() == 24);
        view.set_direction(StripDirection::Horizontal);
        CHECK(view.direction() == StripDirection::Horizontal);
        view.render(ren, vp, fixtures::dark_palette(), fm);
        int page_horiz = view.current_page_one_based();
        CHECK(page_horiz == page_before);

        // Anchored zoom in Horizontal mode preserves current page
        view.set_zoom(1.5f, vp, vp.w * 0.5, false);
        view.render(ren, vp, fixtures::dark_palette(), fm);
        CHECK(view.current_page_one_based() == page_horiz);

        // Right-to-Left (Manga) horizontal mode + jump_to_page
        view.set_direction(StripDirection::HorizontalRTL);
        CHECK(view.direction() == StripDirection::HorizontalRTL);
        view.jump_to_page(10);
        view.render(ren, vp, fixtures::dark_palette(), fm);
        CHECK(view.current_page_one_based() == 11);

        // Reverse scroll direction flips mouse-wheel movement in StripReaderView (Vertical + Horizontal)
        view.set_direction(StripDirection::Vertical);
        // Reverse scroll direction flips mouse-wheel movement. Both runs start from the
        // exact same settled page, so no momentum carries over between them. Undecoded
        // pages report a placeholder 2:3 size, so scroll well past one page to be safe.
        view.set_direction(StripDirection::Vertical);
        auto wheel_from_page = [&](int page, bool reverse) {
            view.jump_to_page(page);
            view.render(ren, vp, fixtures::dark_palette(), fm);
            SDL_Event wh{};
            wh.type = SDL_MOUSEWHEEL;
            wh.wheel.y = -8; // normal wheel down -> advances pages
            view.set_scroll_options(reverse, false);
            pump(12, [&](int) {
                view.handle_event(wh, vp);
                view.update(0.05, vp, ren);
            });
            for (int i = 0; i < 20; ++i) view.update(0.05, vp, ren);
            view.render(ren, vp, fixtures::dark_palette(), fm);
            return view.current_page_one_based();
        };
        view.jump_to_page(6);
        view.render(ren, vp, fixtures::dark_palette(), fm);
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
        view.render(ren, vp, fixtures::dark_palette(), fm);
        CHECK(view.current_page_one_based() >= 17);

        ke.key.keysym.sym = SDLK_HOME;
        view.handle_event(ke, vp);
        view.render(ren, vp, fixtures::dark_palette(), fm);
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

            view.render(ren, vp, fixtures::dark_palette(), fm);
            CHECK(view.queued_count() > 0);
            CHECK(view.queued_count() <= 16); // load window spans first_vis-3 .. last_vis+5

            pump(60, [&](int) {
                view.update(0.05, vp, ren);
                view.render(ren, vp, fixtures::dark_palette(), fm);
            });
            // Bounded top-up: worker decode throughput varies with machine load; the
            // invariant is "textures eventually arrive", not "arrive within 60 frames".
            for (int i = 0; i < 600 && view.live_texture_count() == 0; ++i) {
                view.update(0.05, vp, ren);
                view.render(ren, vp, fixtures::dark_palette(), fm);
            }
            CHECK(view.queued_count() <= 16);
            CHECK(view.live_texture_count() > 0);
            CHECK(view.live_texture_count() <= 660); // <= 1 upload per frame

            view.jump_to_page(500);
            view.render(ren, vp, fixtures::dark_palette(), fm);
            CHECK(view.queued_count() <= 16);
            pump(250, [&](int) {
                view.update(0.05, vp, ren);
                view.render(ren, vp, fixtures::dark_palette(), fm);
            });
            for (int i = 0; i < 600 && view.has_pending_pages(); ++i) {
                view.update(0.05, vp, ren);
                view.render(ren, vp, fixtures::dark_palette(), fm);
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
        fixtures::RenderContext rc("slide_test", 128, 128);
        CHECK(rc.valid());
        SDL_Renderer* ren = rc.renderer;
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
            fixtures::RenderContext rc("anim_test", 64, 64);
            CHECK(rc.valid());
            SDL_Renderer* ren = rc.renderer;
            LightboxView lb;
            lb.open({k_anim}, 0);
            for (int w = 0; w < 100 && lb.is_loading(); ++w) {
                lb.update(0.016, ren);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            lb.update(0.016, ren);
#if SDL_IMAGE_VERSION_ATLEAST(2, 6, 0)
            CHECK(lb.is_animating());
#else
            CHECK(!lb.is_loading());
#endif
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
        }
        // 2000x2000 frames (~16 MB RGBA each) must stop well before the 240-frame cap.
        CHECK(LightboxView::anim_frames_within_budget(240, 2000ULL * 2000ULL) == 37);
        CHECK(LightboxView::anim_frames_within_budget(10, 2000ULL * 2000ULL) == 10);
        CHECK(LightboxView::anim_frames_within_budget(5000, 1000ULL * 1000ULL) == 150);
        CHECK(LightboxView::anim_frames_within_budget(240, 0) == 240);
    }

    fs::remove_all(tmp_root, ec);
}


void test_strip_resize_and_root_dropdown_ctx() {
    fs::path pics_dir = fixtures::library().root;
    auto pages = LibraryIndex::list_archive_images(pics_dir / "184.cbz");
    CHECK(pages.size() == 18);

    fixtures::RenderContext rc("resize_ctx_test", 1000, 700);
    CHECK(rc.valid());
    SDL_Renderer* ren = rc.renderer;

    {
        fixtures::TestFonts tf;
        FontManager& fm = tf.fonts;
        const auto& theme = fixtures::dark_palette();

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
    bool ensured = false;
    GalleryViewCallbacks gcb;
    gcb.on_activate = [&](size_t idx, const GalleryItem&) { activated_idx = static_cast<int>(idx); };
    gcb.on_ensure_select_mode = [&]() {
        ensured = true;
        gv.set_selection_mode(true, false);
    };
    gv.set_callbacks(std::move(gcb));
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
        fixtures::RenderContext rc("tb", 900, 600);
        fixtures::TestFonts tf(platform::find_ui_font_path());
        if (rc.valid() && tf.ready) {
            FontManager& fm = tf.fonts;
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
        }
    }

}

// Keyboard dispatch (App::handle_keyboard_event): one key per reachable domain,
// plus the state-gated strip key proving its guard does not misfire elsewhere.
void test_keyboard_dispatch() {
    const fs::path cfg = fs::temp_directory_path() / "kujira_kb_cfg";
#ifdef _WIN32
    _putenv_s("XDG_CONFIG_HOME", cfg.string().c_str()); // sandbox any settings writes
#else
    setenv("XDG_CONFIG_HOME", cfg.string().c_str(), 1); // sandbox any settings writes
#endif

    App app;
    EventEffect fx;
    fx.content_vp = Rect{0, 54, 1000, 746};
    SDL_Event e{};
    e.type = SDL_KEYDOWN;

    // Global domain: F11 and F toggle fullscreen (null window under the dummy driver).
    e.key.keysym.sym = SDLK_F11;
    CHECK(app.handle_keyboard_event(e, fx));
    e.key.keysym.sym = SDLK_f;
    CHECK(app.handle_keyboard_event(e, fx));

    // Gallery domain (the default view state): F2 rename fires even on an empty gallery.
    e.key.keysym.sym = SDLK_F2;
    CHECK(app.handle_keyboard_event(e, fx));

    // Strip-reader domain is state-gated: `[` must NOT fire while browsing the gallery.
    e.key.keysym.sym = SDLK_LEFTBRACKET;
    CHECK(!app.handle_keyboard_event(e, fx));

    // Filter-bar domain: Ctrl+F opens the filter bar.
    e.key.keysym.mod = KMOD_CTRL;
    e.key.keysym.sym = SDLK_f;
    CHECK(app.handle_keyboard_event(e, fx));
}

void test_fluke_mask() {
    const std::vector<float>& m1 = vector_icons::fluke_coverage_mask(26);
    CHECK(m1.size() == 26u * 26u);
    // Cached per size: a second call returns the same object, built once.
    const std::vector<float>& m2 = vector_icons::fluke_coverage_mask(26);
    CHECK(m2.data() == m1.data());
    for (const float v : m1) CHECK(v >= 0.0f && v <= 1.0f);
    // Coverage concentrates on the fluke body, not the corners.
    CHECK(m1[13 * 26 + 13] > 0.0f);
    CHECK(m1[0] < 0.01f);
    const std::vector<float>& m64 = vector_icons::fluke_coverage_mask(64);
    CHECK(m64.size() == 64u * 64u);
}

void test_cursor_policy() {
    CHECK(!ui::cursor_for({}));
    CHECK(!ui::cursor_for({false, false}));
    CHECK(ui::cursor_for({false, true, false}));
    CHECK(ui::cursor_for({true, false})); // first hit wins
    CHECK(ui::cursor_for({true, true}));
}

void test_menu_layout() {
    std::vector<MenuItemRow> rows(3);
    rows[1].separator_before = true;
    Rect vp{0, 0, 1000, 800};

    // pad_y*2 + 3*row_h + sep_extra + 2*row_gap = 12 + 96 + 9 + 4 = 121
    Rect panel = ui::layout_menu(rows, 100, 100, 248, vp);
    CHECK(panel.x == 100 && panel.y == 100);
    CHECK(panel.w == 248);
    CHECK(panel.h == 121);

    // Row rects: first row starts at y + pad_y, inset 6, width w - 12.
    CHECK(rows[0].rect.x == 106 && rows[0].rect.y == 106);
    CHECK(rows[0].rect.w == 236 && rows[0].rect.h == 32);

    CHECK(ui::menu_hit_index(rows, rows[1].rect.x + 5, rows[1].rect.y + 5) == 1);
    CHECK(ui::menu_hit_index(rows, 5, 5) == -1);

    // Flip left/up near the edges, then clamp into the viewport.
    Rect panel2 = ui::layout_menu(rows, 990, 790, 248, vp);
    CHECK(panel2.x < 990 && panel2.x >= 8);
    CHECK(panel2.y < 790 && panel2.y >= 8);
    CHECK(panel2.x + panel2.w <= vp.x + vp.w - 8);
    CHECK(panel2.y + panel2.h <= vp.y + vp.h - 8);
}

void test_pointer_drag() {
    // Direct state-machine checks.
    ui::PointerState ps;
    const Rect bounds{10, 10, 100, 40};
    ps.track_hover(bounds, 50, 30);
    CHECK(ps.hovering);
    ps.track_hover(bounds, 500, 300);
    CHECK(!ps.hovering);
    ps.begin_drag(7);
    CHECK(ps.dragging && ps.grab_offset == 7);
    ps.end_drag();
    CHECK(!ps.dragging);
    ps.reset();
    CHECK(!ps.hovering && !ps.dragging && !ps.pressed);
    ps.press();
    CHECK(ps.pressed);
    CHECK(ps.release_press());
    CHECK(!ps.pressed);

    // Button: press + release over the widget fires the click; release outside does not.
    Button btn("Go");
    btn.set_bounds(Rect{0, 0, 100, 30});
    int clicks = 0;
    btn.set_on_click([&clicks]() { ++clicks; });
    SDL_Event be{};
    be.type = SDL_MOUSEBUTTONDOWN;
    be.button.button = SDL_BUTTON_LEFT;
    be.button.x = 50;
    be.button.y = 15;
    CHECK(btn.handle_event(be));
    be.type = SDL_MOUSEBUTTONUP;
    be.button.x = 50;
    be.button.y = 15;
    CHECK(btn.handle_event(be));
    CHECK(clicks == 1);
    be.type = SDL_MOUSEBUTTONDOWN;
    be.button.x = 50;
    be.button.y = 15;
    CHECK(btn.handle_event(be));
    be.type = SDL_MOUSEBUTTONUP;
    be.button.x = 500;
    be.button.y = 15;
    CHECK(!btn.handle_event(be));
    CHECK(clicks == 1);

    // ScrollBar: track click jumps, drag keeps moving, release clears.
    ScrollBar sb;
    sb.set_bounds(Rect{0, 0, 12, 400});
    sb.set_metrics(0.0, 400.0, 1200.0); // content > viewport → scrollable
    double last = -1.0;
    int calls = 0;
    sb.set_on_scroll([&](double v) { last = v; ++calls; });
    SDL_Event e{};
    e.type = SDL_MOUSEBUTTONDOWN;
    e.button.button = SDL_BUTTON_LEFT;
    e.button.x = 6;
    e.button.y = 380; // below the thumb → track click
    CHECK(sb.handle_event(e));
    CHECK(sb.dragging());
    CHECK(calls == 1);
    CHECK(last >= 0.0);
    e.type = SDL_MOUSEMOTION;
    e.motion.x = 6;
    e.motion.y = 390;
    CHECK(sb.handle_event(e));
    CHECK(calls == 2);
    e.type = SDL_MOUSEBUTTONUP;
    e.button.button = SDL_BUTTON_LEFT;
    e.button.x = 6;
    e.button.y = 390;
    CHECK(sb.handle_event(e));
    CHECK(!sb.dragging());

    // Slider: press left of centre, drag right, release. Render first so the
    // cached track geometry is real.
    fixtures::RenderContext rc("drag_test", 200, 30);
    fixtures::TestFonts tfm;
    CHECK(rc.valid());
    Slider sl(0.0f, 100.0f, 50.0f);
    sl.set_bounds(Rect{0, 0, 200, 30});
    sl.render(rc.renderer, fixtures::dark_palette(), tfm.fonts);
    float seen = -1.0f;
    int scalls = 0;
    sl.set_on_change([&](float v) { seen = v; ++scalls; });
    e.type = SDL_MOUSEBUTTONDOWN;
    e.button.button = SDL_BUTTON_LEFT;
    e.button.x = 40;
    e.button.y = 15;
    CHECK(sl.handle_event(e));
    CHECK(sl.dragging());
    CHECK(scalls == 1);
    CHECK(seen < 50.0f); // pressed left of the middle
    e.type = SDL_MOUSEMOTION;
    e.motion.x = 160;
    CHECK(sl.handle_event(e));
    CHECK(sl.value() > 50.0f); // dragged right of the middle
    e.type = SDL_MOUSEBUTTONUP;
    e.button.button = SDL_BUTTON_LEFT;
    e.button.x = 160;
    e.button.y = 15;
    CHECK(sl.handle_event(e));
    CHECK(!sl.dragging());
}


// Arrow-key navigation of the shared context menu: Down/Up walk the hover
// (skipping separators), Return activates the hovered row, Escape closes.
void test_menu_keyboard() {
    // Gallery: right-click over a tile opens the menu over that item.
    {
        std::vector<GalleryItem> items;
        for (int i = 0; i < 6; ++i) {
            GalleryItem it;
            it.kind = ItemKind::Image;
            it.name = "IMG_" + std::to_string(i + 1) + ".jpg";
            it.path = fs::path("/virtual/gallery") / it.name;
            it.date_taken = 1717200000 + i * 3600;
            it.mtime = it.date_taken;
            it.file_size = 100000 + i;
            items.push_back(std::move(it));
        }
        GalleryView gv;
        gv.set_items(items, true);
        int fired_action = -1;
        size_t fired_index = static_cast<size_t>(-1);
        GalleryViewCallbacks cb;
        cb.on_context_action = [&](size_t index, const GalleryItem&, GalleryContextAction a) {
            fired_index = index;
            fired_action = static_cast<int>(a);
        };
        gv.set_callbacks(std::move(cb));
        Rect vp{0, 0, 1000, 800};
        gv.update(0.05, vp);
        SDL_Event right{};
        right.type = SDL_MOUSEBUTTONDOWN;
        right.button.button = SDL_BUTTON_RIGHT;
        right.button.x = 60;
        right.button.y = 60;
        CHECK(gv.handle_event(right, vp));
        CHECK(gv.has_context_menu());
        SDL_Event down{};
        down.type = SDL_KEYDOWN;
        down.key.keysym.sym = SDLK_DOWN;
        CHECK(gv.handle_context_menu_key(down));
        CHECK(gv.context_menu_hover() == 0);
        CHECK(gv.handle_context_menu_key(down));
        CHECK(gv.context_menu_hover() > 0);
        SDL_Event up{};
        up.type = SDL_KEYDOWN;
        up.key.keysym.sym = SDLK_UP;
        CHECK(gv.handle_context_menu_key(up));
        CHECK(gv.context_menu_hover() == 0);
        SDL_Event enter{};
        enter.type = SDL_KEYDOWN;
        enter.key.keysym.sym = SDLK_RETURN;
        CHECK(gv.handle_context_menu_key(enter));
        CHECK(fired_action >= 0);
        CHECK(fired_index == 0);
        CHECK(!gv.has_context_menu());
        // Escape closes without firing anything.
        CHECK(gv.handle_event(right, vp));
        CHECK(gv.has_context_menu());
        SDL_Event esc{};
        esc.type = SDL_KEYDOWN;
        esc.key.keysym.sym = SDLK_ESCAPE;
        CHECK(gv.handle_context_menu_key(esc));
        CHECK(!gv.has_context_menu());
        CHECK(fired_action >= 0);
    }
    // Lightbox: same contract over the single-image viewport.
    {
        std::vector<MediaKey> imgs = LibraryIndex::list_directory_images(fixtures::library().root);
        CHECK(imgs.size() >= 1);
        LightboxView lb;
        lb.open(imgs, 0);
        int fired_action = -1;
        LightboxViewCallbacks cb;
        cb.on_context_action = [&](LightboxContextAction a) {
            fired_action = static_cast<int>(a);
        };
        lb.set_callbacks(std::move(cb));
        Rect vp{0, 0, 1000, 800};
        SDL_Event right{};
        right.type = SDL_MOUSEBUTTONDOWN;
        right.button.button = SDL_BUTTON_RIGHT;
        right.button.x = 500;
        right.button.y = 400;
        CHECK(lb.handle_event(right, vp));
        CHECK(lb.has_context_menu());
        SDL_Event down{};
        down.type = SDL_KEYDOWN;
        down.key.keysym.sym = SDLK_DOWN;
        CHECK(lb.handle_context_menu_key(down));
        CHECK(lb.context_menu_hover() == 0);
        SDL_Event enter{};
        enter.type = SDL_KEYDOWN;
        enter.key.keysym.sym = SDLK_RETURN;
        CHECK(lb.handle_context_menu_key(enter));
        CHECK(fired_action >= 0);
        CHECK(!lb.has_context_menu());
        CHECK(lb.handle_event(right, vp));
        SDL_Event esc{};
        esc.type = SDL_KEYDOWN;
        esc.key.keysym.sym = SDLK_ESCAPE;
        CHECK(lb.handle_context_menu_key(esc));
        CHECK(!lb.has_context_menu());

        // Regression: rows with separator_before=true (Rename, CopyImage, TrashItem/TrashImage)
        // must be reachable by both keyboard arrows and mouse click-release!
        {
            std::vector<GalleryItem> items;
            GalleryItem it;
            it.kind = ItemKind::Image;
            it.name = "IMG_1.jpg";
            it.path = fs::path("/virtual/gallery/IMG_1.jpg");
            it.date_taken = 1717200000;
            it.mtime = it.date_taken;
            it.file_size = 100000;
            items.push_back(std::move(it));

            GalleryView gv;
            gv.set_items(items, true);
            GalleryContextAction last_act = GalleryContextAction::Open;
            int fire_count = 0;
            GalleryViewCallbacks gcb;
            gcb.on_context_action = [&](size_t, const GalleryItem&, GalleryContextAction a) {
                last_act = a;
                ++fire_count;
            };
            gv.set_callbacks(std::move(gcb));
            Rect gvp{0, 0, 1000, 800};
            gv.update(0.05, gvp);

            SDL_Event gright{};
            gright.type = SDL_MOUSEBUTTONDOWN;
            gright.button.button = SDL_BUTTON_RIGHT;
            gright.button.x = 60;
            gright.button.y = 60;
            CHECK(gv.handle_event(gright, gvp));
            CHECK(gv.has_context_menu());

            // Up from initial hover (-1) wraps directly to the last row: TrashItem (separator_before=true)
            SDL_Event gup{};
            gup.type = SDL_KEYDOWN;
            gup.key.keysym.sym = SDLK_UP;
            CHECK(gv.handle_context_menu_key(gup));
            SDL_Event genter{};
            genter.type = SDL_KEYDOWN;
            genter.key.keysym.sym = SDLK_RETURN;
            CHECK(gv.handle_context_menu_key(genter));
            CHECK(fire_count == 1);
            CHECK(last_act == GalleryContextAction::TrashItem);
            CHECK(!gv.has_context_menu());

            // Click-release on last row (TrashItem): down alone does not activate; up activates cleanly.
            // Menu at (60, 60) has 8 rows with 2 separators -> last row y is around 60 + 6 + 7*34 + 18 = 322..354
            CHECK(gv.handle_event(gright, gvp));
            CHECK(gv.has_context_menu());
            SDL_Event ldown{};
            ldown.type = SDL_MOUSEBUTTONDOWN;
            ldown.button.button = SDL_BUTTON_LEFT;
            ldown.button.x = 120;
            ldown.button.y = 338;
            CHECK(gv.handle_event(ldown, gvp));
            CHECK(fire_count == 1);
            CHECK(gv.has_context_menu());
            SDL_Event lup = ldown;
            lup.type = SDL_MOUSEBUTTONUP;
            CHECK(gv.handle_event(lup, gvp));
            CHECK(fire_count == 2);
            CHECK(last_act == GalleryContextAction::TrashItem);
            CHECK(!gv.has_context_menu());

            // Multi-select context menu: selecting 3 items & right-clicking empty space opens
            // batch menu (Favorite, CopyTo, MoveTo, TrashItem) targeting the active selection.
            for (int k = 2; k <= 3; ++k) {
                GalleryItem extra;
                extra.kind = ItemKind::Image;
                extra.name = "IMG_" + std::to_string(k) + ".jpg";
                extra.path = fs::path("/virtual/gallery") / extra.name;
                extra.date_taken = 1717200000 + k * 60;
                extra.mtime = extra.date_taken;
                extra.file_size = 100000;
                items.push_back(std::move(extra));
            }
            gv.set_items(items, true);
            gv.set_selection_mode(true, false);
            gv.select_all();
            CHECK(gv.selected_count() == 3);
            gv.update(0.05, gvp);

            SDL_Event rbg{};
            rbg.type = SDL_MOUSEBUTTONDOWN;
            rbg.button.button = SDL_BUTTON_RIGHT;
            rbg.button.x = 900;
            rbg.button.y = 700;
            CHECK(gv.handle_event(rbg, gvp));
            CHECK(gv.has_context_menu());
            // Down once -> row 0 (ToggleFavorite), Down again -> row 1 (CopyTo), Enter fires CopyTo
            SDL_Event gdown{};
            gdown.type = SDL_KEYDOWN;
            gdown.key.keysym.sym = SDLK_DOWN;
            CHECK(gv.handle_context_menu_key(gdown));
            CHECK(gv.handle_context_menu_key(gdown));
            CHECK(gv.handle_context_menu_key(genter));
            CHECK(fire_count == 3);
            CHECK(last_act == GalleryContextAction::CopyTo);
            CHECK(!gv.has_context_menu());
        }

        // Lightbox: TrashImage (last row, separator_before=true) must activate via keyboard & click
        {
            LightboxContextAction last_lb_act = LightboxContextAction::ToggleInfo;
            int lb_fires = 0;
            LightboxViewCallbacks lcb;
            lcb.on_context_action = [&](LightboxContextAction a) {
                last_lb_act = a;
                ++lb_fires;
            };
            lb.set_callbacks(std::move(lcb));
            CHECK(lb.handle_event(right, vp));
            CHECK(lb.has_context_menu());
            SDL_Event lup_k{};
            lup_k.type = SDL_KEYDOWN;
            lup_k.key.keysym.sym = SDLK_UP;
            CHECK(lb.handle_context_menu_key(lup_k));
            CHECK(lb.handle_context_menu_key(enter));
            CHECK(lb_fires == 1);
            CHECK(last_lb_act == LightboxContextAction::TrashImage);
            CHECK(!lb.has_context_menu());
        }
    }
}

void test_ui_aa_and_middle_click_menus() {
    // 1. Rounded rect zero corner spill & SDF alignment across all four corners
    {
        SDL_Surface* surf = SDL_CreateRGBSurfaceWithFormat(0, 160, 120, 32, SDL_PIXELFORMAT_RGBA32);
        CHECK(surf != nullptr);
        SDL_Renderer* r = SDL_CreateSoftwareRenderer(surf);
        CHECK(r != nullptr);

        const Color bg{10, 20, 30, 255};
        const Rect box{20, 20, 120, 80};
        const int rad = 9;
        ui_draw::fill_rect(r, Rect{0, 0, 160, 120}, bg);
        ui_draw::fill_rounded_rect(r, box, rad, Color{250, 250, 250, 255});
        ui_draw::draw_rounded_rect(r, box, rad, Color{60, 160, 220, 255});
        SDL_RenderPresent(r);

        auto pixel_at = [&](int x, int y) {
            const uint8_t* p = static_cast<const uint8_t*>(surf->pixels) + y * surf->pitch + x * 4;
            return Color{p[0], p[1], p[2], p[3]};
        };

        // Every pixel strictly outside the rounded corner SDF (sd >= +0.5) in ALL FOUR corners
        // must remain exact untouched background color (zero pixel spill).
        const float rf = static_cast<float>(rad);
        int checked_outer = 0;
        for (int dy = 0; dy < rad; ++dy) {
            const float oy = rf - (static_cast<float>(dy) + 0.5f);
            for (int dx = 0; dx < rad; ++dx) {
                const float ox = rf - (static_cast<float>(dx) + 0.5f);
                const float sd = std::hypot(ox, oy) - rf;
                if (sd >= 0.5f) {
                    const int coords[4][2] = {
                        {box.x + dx, box.y + dy},
                        {box.x + box.w - 1 - dx, box.y + dy},
                        {box.x + dx, box.y + box.h - 1 - dy},
                        {box.x + box.w - 1 - dx, box.y + box.h - 1 - dy},
                    };
                    for (const auto& pt : coords) {
                        Color got = pixel_at(pt[0], pt[1]);
                        CHECK(got.r == bg.r && got.g == bg.g && got.b == bg.b);
                    }
                    ++checked_outer;
                }
            }
        }
        CHECK(checked_outer >= 10);

        // Regression check for the previously spilling pixel (dx=6, dy=0) in all 4 corners:
        // draw red fill + green border and confirm green border covers the corner rim.
        ui_draw::fill_rect(r, Rect{0, 0, 160, 120}, Color{0, 0, 0, 255});
        ui_draw::fill_rounded_rect(r, box, rad, Color{255, 0, 0, 255});
        ui_draw::draw_rounded_rect(r, box, rad, Color{0, 255, 0, 255});
        SDL_RenderPresent(r);
        const int rim_pts[4][2] = {
            {box.x + 6, box.y},
            {box.x + box.w - 1 - 6, box.y},
            {box.x + 6, box.y + box.h - 1},
            {box.x + box.w - 1 - 6, box.y + box.h - 1},
        };
        for (const auto& pt : rim_pts) {
            Color got = pixel_at(pt[0], pt[1]);
            CHECK(got.g > got.r);
        }

        // 2. Float-centered SDF circle anti-aliasing & 4-way symmetry
        ui_draw::fill_rect(r, Rect{0, 0, 160, 120}, Color{0, 0, 0, 255});
        ui_draw::fill_circle_f(r, 40.0f, 40.0f, 6.25f, Color{255, 255, 255, 255});
        SDL_RenderPresent(r);
        int aa_pixels = 0;
        int solid_pixels = 0;
        for (int py = 30; py < 50; ++py) {
            for (int px = 30; px < 50; ++px) {
                const uint8_t v = pixel_at(px, py).r;
                if (v == 255) ++solid_pixels;
                else if (v > 0) ++aa_pixels;
                // Exact 4-way symmetry around (40.0, 40.0)
                const int mx = 79 - px;
                const int my = 79 - py;
                CHECK(pixel_at(mx, py).r == v);
                CHECK(pixel_at(px, my).r == v);
                CHECK(pixel_at(mx, my).r == v);
            }
        }
        CHECK(solid_pixels >= 80);
        CHECK(aa_pixels >= 20);

        SDL_DestroyRenderer(r);
        SDL_FreeSurface(surf);
    }

    // 3. Middle-click closes any open menu (TopBar dropdown/hamburger, Gallery & Lightbox context)
    {
        auto mdown = [](Uint8 button, int x, int y) {
            SDL_Event e{};
            e.type = SDL_MOUSEBUTTONDOWN;
            e.button.button = button;
            e.button.x = x;
            e.button.y = y;
            return e;
        };
        auto mup = [](Uint8 button, int x, int y) {
            SDL_Event e{};
            e.type = SDL_MOUSEBUTTONUP;
            e.button.button = button;
            e.button.x = x;
            e.button.y = y;
            return e;
        };

        // TopBar root dropdown + hamburger menu
        {
            fixtures::TestFonts tf;
            TopBar bar;
            bar.set_callbacks({});
            bar.set_mode(TopBarMode::GalleryRoot);
            bar.set_roots({fs::path("/saved/one"), fs::path("/saved/two")}, {1, 1}, -1, 2, 0);
            bar.layout(1280, tf.fonts);

            // Open root dropdown, middle-click background -> closes & does not consume (allows autoscroll)
            CHECK(bar.handle_event(mdown(SDL_BUTTON_LEFT, 80, 27)));
            CHECK(bar.handle_event(mup(SDL_BUTTON_LEFT, 80, 27)));
            CHECK(bar.dropdown_open());
            CHECK(!bar.handle_event(mdown(SDL_BUTTON_MIDDLE, 900, 400)));
            CHECK(!bar.dropdown_open());

            // Open root dropdown, middle-click inside dropdown -> closes & consumes
            CHECK(bar.handle_event(mdown(SDL_BUTTON_LEFT, 80, 27)));
            CHECK(bar.handle_event(mup(SDL_BUTTON_LEFT, 80, 27)));
            CHECK(bar.dropdown_open());
            CHECK(bar.handle_event(mdown(SDL_BUTTON_MIDDLE, 100, 100)));
            CHECK(!bar.dropdown_open());
        }

        // GalleryView right-click context menu
        {
            std::vector<GalleryItem> items;
            for (int i = 0; i < 6; ++i) {
                GalleryItem it;
                it.kind = ItemKind::Image;
                it.name = "IMG_" + std::to_string(i + 1) + ".jpg";
                it.path = fs::path("/virtual/gallery") / it.name;
                it.date_taken = 1717200000 + i * 3600;
                it.mtime = it.date_taken;
                it.file_size = 100000 + i;
                items.push_back(std::move(it));
            }
            GalleryView gv;
            gv.set_items(items, true);
            Rect vp{0, 0, 1000, 800};
            gv.update(0.05, vp);

            // Right-click tile -> context menu opens
            CHECK(gv.handle_event(mdown(SDL_BUTTON_RIGHT, 60, 60), vp));
            CHECK(gv.has_context_menu());
            // Middle-click background -> closes context menu AND starts autoscroll immediately
            CHECK(gv.handle_event(mdown(SDL_BUTTON_MIDDLE, 800, 600), vp));
            CHECK(!gv.has_context_menu());
            CHECK(gv.is_autoscrolling());
            gv.cancel_autoscroll();

            // Middle-click inside context menu -> closes context menu WITHOUT starting autoscroll
            CHECK(gv.handle_event(mdown(SDL_BUTTON_RIGHT, 60, 60), vp));
            CHECK(gv.has_context_menu());
            CHECK(gv.handle_event(mdown(SDL_BUTTON_MIDDLE, 90, 90), vp));
            CHECK(!gv.has_context_menu());
            CHECK(!gv.is_autoscrolling());

            // File-manager mode: clicking top-left of a thumbnail must NOT toggle favorite
            int fav_toggles = 0;
            int activations = 0;
            GalleryViewCallbacks fm_cb;
            fm_cb.on_toggle_favorite = [&](size_t, const GalleryItem&) { ++fav_toggles; };
            fm_cb.on_activate = [&](size_t, const GalleryItem&) { ++activations; };
            gv.set_callbacks(std::move(fm_cb));
            gv.set_file_manager_mode(true);
            gv.set_selection_mode(false);
            gv.update(0.05, vp);
            CHECK(gv.handle_event(mdown(SDL_BUTTON_LEFT, 26, 26), vp));
            CHECK(gv.handle_event(mup(SDL_BUTTON_LEFT, 26, 26), vp));
            CHECK(fav_toggles == 0);
            CHECK(activations == 1);
        }

            // LightboxView right-click context menu & single-finger touch pan
        {
            std::vector<MediaKey> imgs = LibraryIndex::list_directory_images(fixtures::library().root);
            CHECK(!imgs.empty());
            LightboxView lb;
            lb.open(imgs, 0);
            Rect vp{0, 0, 1000, 800};
            CHECK(lb.handle_event(mdown(SDL_BUTTON_RIGHT, 500, 400), vp));
            CHECK(lb.has_context_menu());
            CHECK(lb.handle_event(mdown(SDL_BUTTON_MIDDLE, 200, 200), vp));
            CHECK(!lb.has_context_menu());

            // Zoom in via wheel, then drag with 1 finger while SDL also emits SDL_TOUCH_MOUSEID
            SDL_Event wheel{};
            wheel.type = SDL_MOUSEWHEEL;
            wheel.wheel.y = 4;
            CHECK(lb.handle_event(wheel, vp));
            CHECK(lb.zoom() > 1.02);

            const double pan_x0 = lb.pan_x();
            const double pan_y0 = lb.pan_y();

            SDL_Event fd{};
            fd.type = SDL_FINGERDOWN;
            fd.tfinger.fingerId = 1;
            fd.tfinger.x = 0.50f;
            fd.tfinger.y = 0.50f;
            lb.handle_event(fd, vp);

            SDL_Event synth_down = mdown(SDL_BUTTON_LEFT, 500, 400);
            synth_down.button.which = SDL_TOUCH_MOUSEID;
            lb.handle_event(synth_down, vp);

            SDL_Event fm{};
            fm.type = SDL_FINGERMOTION;
            fm.tfinger.fingerId = 1;
            fm.tfinger.x = 0.60f;
            fm.tfinger.y = 0.55f;
            CHECK(lb.handle_event(fm, vp));

            SDL_Event synth_mv{};
            synth_mv.type = SDL_MOUSEMOTION;
            synth_mv.motion.which = SDL_TOUCH_MOUSEID;
            synth_mv.motion.x = 600;
            synth_mv.motion.y = 440;
            lb.handle_event(synth_mv, vp);

            CHECK(lb.pan_x() > pan_x0 + 80.0);
            CHECK(lb.pan_y() > pan_y0 + 30.0);

            SDL_Event fu{};
            fu.type = SDL_FINGERUP;
            fu.tfinger.fingerId = 1;
            lb.handle_event(fu, vp);

            SDL_Event synth_up = mup(SDL_BUTTON_LEFT, 600, 440);
            synth_up.button.which = SDL_TOUCH_MOUSEID;
            lb.handle_event(synth_up, vp);

            // Reset zoom, then double-tap with a 25px finger offset -> zooms in
            lb.reset_zoom();
            CHECK(lb.zoom() <= 1.02);
            SDL_Event tap1 = mdown(SDL_BUTTON_LEFT, 500, 400);
            tap1.button.which = SDL_TOUCH_MOUSEID;
            lb.handle_event(tap1, vp);
            SDL_Event tap1_up = mup(SDL_BUTTON_LEFT, 500, 400);
            tap1_up.button.which = SDL_TOUCH_MOUSEID;
            lb.handle_event(tap1_up, vp);

            SDL_Event tap2 = mdown(SDL_BUTTON_LEFT, 520, 415);
            tap2.button.which = SDL_TOUCH_MOUSEID;
            lb.handle_event(tap2, vp);
            CHECK(lb.zoom() > 1.5);

            // Reset zoom, then swipe left -> next image, swipe right -> previous image
            lb.reset_zoom();
            if (imgs.size() >= 2) {
                CHECK(lb.current_index() == 0);
                SDL_Event sd{}; sd.type = SDL_FINGERDOWN; sd.tfinger.fingerId = 2;
                sd.tfinger.x = 0.65f; sd.tfinger.y = 0.50f;
                lb.handle_event(sd, vp);
                SDL_Event sm{}; sm.type = SDL_FINGERMOTION; sm.tfinger.fingerId = 2;
                sm.tfinger.x = 0.45f; sm.tfinger.y = 0.51f;
                CHECK(lb.handle_event(sm, vp));
                SDL_Event su{}; su.type = SDL_FINGERUP; su.tfinger.fingerId = 2;
                su.tfinger.x = 0.45f; su.tfinger.y = 0.51f;
                CHECK(lb.handle_event(su, vp));
                CHECK(lb.current_index() == 1);

                sd.tfinger.x = 0.35f; sd.tfinger.y = 0.50f;
                lb.handle_event(sd, vp);
                sm.tfinger.x = 0.55f; sm.tfinger.y = 0.50f;
                CHECK(lb.handle_event(sm, vp));
                su.tfinger.x = 0.55f; su.tfinger.y = 0.50f;
                CHECK(lb.handle_event(su, vp));
                CHECK(lb.current_index() == 0);
            }
        }
    }
}
