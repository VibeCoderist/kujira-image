// Test-suite entry point: SDL bootstrap, group registry, and failure summary.
// Group definitions live in test_index.cpp, test_media.cpp and test_views.cpp.

#include "test_support.hpp"

#include "test_fixtures.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>

#include <cstdio>

using namespace kujira_test;

namespace kujira_test {
int g_failures = 0;
}

// tests/test_index.cpp
void test_natural_sort();
void test_settings_roundtrip();
void test_zip_and_library_index();
void test_exif_dates_and_favorites();
void test_camera_importer();
void test_utf8_and_cache_prune();
void test_expanded_date_interleaving();
void test_flat_folder_scan();
void test_sort_reverse_and_semver();
void test_adaptive_frame_pacer();
void test_scan_cache_key();

// tests/test_media.cpp
void test_exif_and_image_ops();
void test_thumb_cache_and_lru();
void test_photo_engine_library();
void test_exif_overflow_and_atomic_saves();
void test_video_listing_and_import();
void test_scale_2500_images_and_whale_loader();

// tests/test_views.cpp
void test_strip_reader_anchored_zoom();
void test_i18n_and_foldable_sections();
void test_delete_restore_thumb_and_lightbox_sync();
void test_strip_resize_and_root_dropdown_ctx();
void test_file_manager_mode_and_marquee_select();
void test_keyboard_dispatch();
void test_fluke_mask();
void test_cursor_policy();
void test_menu_layout();
void test_pointer_drag();
void test_menu_keyboard();
void test_ui_aa_and_middle_click_menus();

namespace {

struct TestGroup {
    const char* name;
    void (*fn)();
};

// Single source of truth for group names and run order: run_group() prints the
// [PASS] line, so no group file carries its own print.
const TestGroup k_groups[] = {
    {"test_natural_sort", test_natural_sort},
    {"test_settings_roundtrip", test_settings_roundtrip},
    {"test_zip_and_library_index", test_zip_and_library_index},
    {"test_exif_and_image_ops", test_exif_and_image_ops},
    {"test_thumb_cache_and_lru", test_thumb_cache_and_lru},
    {"test_strip_reader_anchored_zoom", test_strip_reader_anchored_zoom},
    {"test_exif_dates_and_favorites", test_exif_dates_and_favorites},
    {"test_photo_engine_library", test_photo_engine_library},
    {"test_camera_importer", test_camera_importer},
    {"test_scale_2500_images_and_whale_loader", test_scale_2500_images_and_whale_loader},
    {"test_i18n_and_foldable_sections", test_i18n_and_foldable_sections},
    {"test_utf8_and_cache_prune", test_utf8_and_cache_prune},
    {"test_exif_overflow_and_atomic_saves", test_exif_overflow_and_atomic_saves},
    {"test_expanded_date_interleaving", test_expanded_date_interleaving},
    {"test_delete_restore_thumb_and_lightbox_sync", test_delete_restore_thumb_and_lightbox_sync},
    {"test_video_listing_and_import", test_video_listing_and_import},
    {"test_flat_folder_scan", test_flat_folder_scan},
    {"test_sort_reverse_and_semver", test_sort_reverse_and_semver},
    {"test_adaptive_frame_pacer", test_adaptive_frame_pacer},
    {"test_strip_resize_and_root_dropdown_ctx", test_strip_resize_and_root_dropdown_ctx},
    {"test_file_manager_mode_and_marquee_select", test_file_manager_mode_and_marquee_select},
    {"test_keyboard_dispatch", test_keyboard_dispatch},
    {"test_scan_cache_key", test_scan_cache_key},
    {"test_fluke_mask", test_fluke_mask},
    {"test_cursor_policy", test_cursor_policy},
    {"test_menu_layout", test_menu_layout},
    {"test_pointer_drag", test_pointer_drag},
    {"test_menu_keyboard", test_menu_keyboard},
    {"test_ui_aa_and_middle_click_menus", test_ui_aa_and_middle_click_menus},
};

} // namespace

int main(int /*argc*/, char* /*argv*/[]) {
    if (SDL_Init(SDL_INIT_VIDEO) < 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG | IMG_INIT_WEBP);
    TTF_Init();

    for (const auto& group : k_groups) run_group(group.name, group.fn);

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