// Index / core-data test groups test groups — part of the kujira_tests suite (driver: tests/test_main.cpp).

#include "test_support.hpp"

#include "core/DateTime.hpp"
#include "core/Favorites.hpp"
#include "core/FramePacer.hpp"
#include "core/I18n.hpp"
#include "core/NaturalSort.hpp"
#include "core/PeriodicGate.hpp"
#include "core/ReadingProgress.hpp"
#include "core/ScanCache.hpp"
#include "core/Settings.hpp"
#include "core/Types.hpp"
#include "core/Utf8.hpp"
#include "index/DirectoryMonitor.hpp"
#include "index/Importer.hpp"
#include "index/LibraryIndex.hpp"
#include "index/ScanCacheKey.hpp"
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

    // Schema version: save() stamps kCurrentVersion; the file is loadable back.
    {
        std::ifstream in(tmp);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(text.find("version = " + std::to_string(Settings::kCurrentVersion)) != std::string::npos);
    }

    // Pre-version files (no `version` key) still load: defaults apply, known keys parse.
    {
        std::ofstream legacy(tmp);
        legacy << "# Kujira Image Settings\n[general]\ntheme = light\nthumb_size = 300\n";
        legacy.close(); // flush before load() reopens the path
        Settings legacy_s;
        CHECK(legacy_s.load(tmp));
        CHECK(legacy_s.theme == ThemeMode::LightSeaMist);
        CHECK(legacy_s.thumb_size == 300);
    }

    fs::remove(tmp, ec);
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

    // ScanCache: oldest-first eviction, replace-in-place, invalidate.
    {
        GalleryItem one_item; one_item.name = "x";
        std::vector<GalleryItem> one{one_item};
        const std::size_t per = LibraryIndex::estimate_scan_bytes(one);
        ScanCache cache(per * 2); // budget for exactly two entries
        std::vector<GalleryItem> out;
        cache.put("a", one);
        cache.put("b", one);
        CHECK(cache.get("a", out));
        cache.put("c", one); // over budget: evicts oldest ("a")
        CHECK(!cache.get("a", out));
        CHECK(cache.get("b", out));
        CHECK(cache.get("c", out));
        CHECK(cache.entry_count() == 2);
        cache.put("b", std::vector<GalleryItem>()); // replace-in-place
        CHECK(cache.entry_count() == 2);
        CHECK(cache.byte_count() == per);
        cache.invalidate();
        CHECK(cache.empty());
        CHECK(cache.byte_count() == 0);
    }

    // scan_cache_prefix pins the mode->key mapping used by App::reload_gallery.
    {
        ScanRequest r;
        r.folder_mode = FolderDisplayMode::Line;
        CHECK(LibraryIndex::scan_cache_prefix(r) == "E|");
        r.folder_mode = FolderDisplayMode::Flat;
        CHECK(LibraryIndex::scan_cache_prefix(r) == "F|");
        r.folder_mode = FolderDisplayMode::Card;
        CHECK(LibraryIndex::scan_cache_prefix(r) == "C|");
    }

    // scan_for must agree with the per-mode scan primitives it dispatches to.
    {
        ScanRequest r;
        r.subdir = pics_dir;
        r.sub_depth = 2;
        CHECK(LibraryIndex::scan_for(r).size() ==
              LibraryIndex::scan_directory(pics_dir, SortMode::Name, false, 2).size());
        r.folder_mode = FolderDisplayMode::Flat;
        CHECK(LibraryIndex::scan_for(r).size() ==
              LibraryIndex::scan_directory_flat(pics_dir, SortMode::Name, false, 2).size());
        r.subdir.clear();
        r.folder_mode = FolderDisplayMode::Card;
        r.scan_roots = {ScanRoot{pics_dir, 1}};
        CHECK(LibraryIndex::scan_for(r).size() ==
              LibraryIndex::scan_roots(r.scan_roots, SortMode::Name).size());
    }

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

    // core/DateTime.hpp: the shared epoch→local-time primitive's guard semantics
    // (time-zone independent: any local zone maps a valid epoch to a valid Y/M/D).
    {
        std::tm tm_val{};
        CHECK(!kujira::epoch_to_local_tm(0, tm_val));
        CHECK(!kujira::epoch_to_local_tm(-5, tm_val));
        CHECK(kujira::epoch_to_local_tm(1717200000, tm_val)); // 2024-06-01T00:00Z
        CHECK(tm_val.tm_year >= 70 && tm_val.tm_year <= 300); // tm_year is years-since-1900
        CHECK(tm_val.tm_mon >= 0 && tm_val.tm_mon <= 11);
        CHECK(tm_val.tm_mday >= 1 && tm_val.tm_mday <= 31);
    }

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
        fixtures::RenderContext rc("utf8_test", 200, 64);
        fixtures::TestFonts tf;
        if (rc.valid() && tf.ready) {
            SDL_Renderer* ren = rc.renderer;
            FontManager& fm = tf.fonts;
            const char* samples[] = {
                "Gjør om", "Tilbakestill", "Rückgängig", "Påske_Søndag_Åse", "Återställ", "Rétablir",
            };
            for (const char* s : samples) {
                for (int w = 9; w <= 90; w += 5) {
                    fm.draw_text_ellipsized(ren, s, 0, 0, w, 14, Color{255, 255, 255, 255});
                }
            }
        }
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

    // PeriodicGate: countdown ticks, crossing frame, idle-until-armed, count-up.
    {
        PeriodicGate g;
        g.arm(1.0);
        CHECK(!g.tick_down(0.5));
        CHECK(std::abs(g.remaining - 0.5) < 1e-9);
        CHECK(g.tick_down(0.6)); // fires on the frame crossing zero
        CHECK(g.remaining == 0.0);
        CHECK(!g.tick_down(0.5)); // idle until re-armed
        g.arm(0.2);
        CHECK(g.tick_down(0.2));
        g.clear();
        CHECK(g.remaining == 0.0 && g.elapsed == 0.0);

        PeriodicGate up;
        CHECK(!up.tick_up(1.0, 2.0));
        CHECK(std::abs(up.elapsed - 1.0) < 1e-9);
        CHECK(up.tick_up(1.5, 2.0)); // fires and zeroes
        CHECK(up.elapsed == 0.0);
        up.advance(2.5);
        CHECK(up.reached(2.0));
        CHECK(!up.reached(3.0));
        up.seed(3.0);
        CHECK(up.reached(2.5));
    }

}


void test_scan_cache_key() {
    const fs::path root_a = fs::temp_directory_path() / "kujira_key_a";
    const fs::path root_b = fs::temp_directory_path() / "kujira_key_b";

    ScanRequest req;
    req.scan_roots = {ScanRoot{root_a, 1}};

    // Card + name + ascending: mode prefix, sort flags, root list.
    ScanCacheKey k = ScanCacheKey::from(req);
    CHECK(k.cacheable());
    CHECK(k.value.rfind("C|N|A|", 0) == 0);
    CHECK(k.value.find("R:" + path_generic_utf8(root_a) + "@1|") != std::string::npos);

    // Sort/reversed flags flip the key.
    ScanRequest rev = req;
    rev.sort_mode = SortMode::Date;
    rev.sort_reversed = true;
    ScanCacheKey k2 = ScanCacheKey::from(rev);
    CHECK(k2.value.rfind("C|D|R|", 0) == 0);
    CHECK(k2.value != k.value);

    // Mode prefixes for Line and Flat.
    ScanRequest line = req;
    line.folder_mode = FolderDisplayMode::Line;
    CHECK(ScanCacheKey::from(line).value.rfind("E|", 0) == 0);
    ScanRequest flat = req;
    flat.folder_mode = FolderDisplayMode::Flat;
    CHECK(ScanCacheKey::from(flat).value.rfind("F|", 0) == 0);

    // Subdirectory form replaces the root list.
    ScanRequest sub = req;
    sub.subdir = root_b / "inner";
    sub.sub_depth = 3;
    ScanCacheKey k3 = ScanCacheKey::from(sub);
    CHECK(k3.value.find("S:" + path_generic_utf8(sub.subdir) + "@3") != std::string::npos);
    CHECK(k3.value.find("R:") == std::string::npos);

    // Favorites bypass the cache entirely.
    ScanRequest fav = req;
    fav.is_favorites = true;
    CHECK(!ScanCacheKey::from(fav).cacheable());

    // Determinism: identical requests produce identical keys.
    CHECK(ScanCacheKey::from(req).value == k.value);
}

