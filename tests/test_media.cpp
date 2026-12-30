// Media pipeline test groups test groups — part of the kujira_tests suite (driver: tests/test_main.cpp).

#include "test_support.hpp"

#include "core/Favorites.hpp"
#include "core/FramePacer.hpp"
#include "core/I18n.hpp"
#include "core/NaturalSort.hpp"
#include "core/ReadingProgress.hpp"
#include "core/Settings.hpp"
#include "core/ThreadPool.hpp"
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


// Minimal JPEG SOI + APP1 Exif header helper (orientation endianness).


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

}


void test_thumb_cache_and_lru() {
    // Pool-sizing policy: hardware-derived, clamped [2, 6], deterministic.
    CHECK(ThreadPool::recommended_workers() >= 2);
    CHECK(ThreadPool::recommended_workers() <= 6);
    CHECK(ThreadPool::recommended_workers() == ThreadPool::recommended_workers());

    fs::path cache_dir = fs::temp_directory_path() / "kujira_test_cache";
    std::error_code ec;
    fs::remove_all(cache_dir, ec);

    fixtures::RenderContext rc("test", 64, 64);
    CHECK(rc.valid());
    SDL_Renderer* ren = rc.renderer;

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

    fs::remove_all(cache_dir, ec);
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

        // Slow fractional touchpad wheel events use a sub-linear low-increment curve
        // while keeping normal swipes responsive, and respect gallery scroll_speed
        {
            SDL_Event pw{};
            pw.type = SDL_MOUSEWHEEL;
            pw.wheel.preciseY = -0.05f;
            double prev_y = gv.scroll_y();
            for (int k = 0; k < 10; ++k) {
                CHECK(gv.handle_event(pw, vp));
                gv.update(0.016, vp);
                CHECK(gv.scroll_y() > prev_y);
                prev_y = gv.scroll_y();
            }
            CHECK(gv.scroll_y() > 2.5 && gv.scroll_y() < 10.0); // default 0.2x touchpad speed + velocity accel
            gv.set_scroll_y(0.0);
        }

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
    fixtures::RenderContext rc("whale_test", 320, 240);
    CHECK(rc.valid());
    SDL_Renderer* ren = rc.renderer;
    const auto& theme = fixtures::dark_palette();
    vector_icons::draw_swimming_whale(ren, 160, 120, 1.25, theme.accent, theme.text_muted);

}

