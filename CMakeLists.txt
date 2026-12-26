cmake_minimum_required(VERSION 3.20)
project(kujira VERSION 0.4.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(KUJIRA_BUILD_TESTS "Build Kujira unit tests" ON)
option(KUJIRA_WIN32_GUI "Build Windows executable as GUI subsystem (no console)" OFF)

find_package(Threads REQUIRED)

# --- SDL2, SDL2_image, SDL2_ttf (Config-mode for Windows/vcpkg, PkgConfig fallback for Linux) ---
find_package(SDL2 CONFIG QUIET)
find_package(SDL2_image CONFIG QUIET)
find_package(SDL2_ttf CONFIG QUIET)

if(NOT SDL2_FOUND OR NOT SDL2_image_FOUND OR NOT SDL2_ttf_FOUND)
    find_package(PkgConfig REQUIRED)
    if(NOT SDL2_FOUND)
        pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
        add_library(kujira_sdl2 INTERFACE)
        target_link_libraries(kujira_sdl2 INTERFACE PkgConfig::SDL2)
    else()
        add_library(kujira_sdl2 INTERFACE)
        if(TARGET SDL2::SDL2)
            target_link_libraries(kujira_sdl2 INTERFACE SDL2::SDL2)
        else()
            target_link_libraries(kujira_sdl2 INTERFACE SDL2::SDL2-static)
        endif()
    endif()

    if(NOT SDL2_image_FOUND)
        pkg_check_modules(SDL2_IMAGE REQUIRED IMPORTED_TARGET SDL2_image)
        add_library(kujira_sdl2_image INTERFACE)
        target_link_libraries(kujira_sdl2_image INTERFACE PkgConfig::SDL2_IMAGE)
    else()
        add_library(kujira_sdl2_image INTERFACE)
        if(TARGET SDL2_image::SDL2_image)
            target_link_libraries(kujira_sdl2_image INTERFACE SDL2_image::SDL2_image)
        else()
            target_link_libraries(kujira_sdl2_image INTERFACE SDL2_image::SDL2_image-static)
        endif()
    endif()

    if(NOT SDL2_ttf_FOUND)
        pkg_check_modules(SDL2_TTF REQUIRED IMPORTED_TARGET SDL2_ttf)
        add_library(kujira_sdl2_ttf INTERFACE)
        target_link_libraries(kujira_sdl2_ttf INTERFACE PkgConfig::SDL2_TTF)
    else()
        add_library(kujira_sdl2_ttf INTERFACE)
        if(TARGET SDL2_ttf::SDL2_ttf)
            target_link_libraries(kujira_sdl2_ttf INTERFACE SDL2_ttf::SDL2_ttf)
        else()
            target_link_libraries(kujira_sdl2_ttf INTERFACE SDL2_ttf::SDL2_ttf-static)
        endif()
    endif()
else()
    add_library(kujira_sdl2 INTERFACE)
    if(TARGET SDL2::SDL2)
        target_link_libraries(kujira_sdl2 INTERFACE SDL2::SDL2)
    else()
        target_link_libraries(kujira_sdl2 INTERFACE SDL2::SDL2-static)
    endif()
    if(SDL2_INCLUDE_DIRS)
        target_include_directories(kujira_sdl2 INTERFACE ${SDL2_INCLUDE_DIRS})
    elseif(SDL2_INCLUDE_DIR)
        target_include_directories(kujira_sdl2 INTERFACE "${SDL2_INCLUDE_DIR}" "${SDL2_INCLUDE_DIR}/..")
    endif()

    add_library(kujira_sdl2_image INTERFACE)
    if(TARGET SDL2_image::SDL2_image)
        target_link_libraries(kujira_sdl2_image INTERFACE SDL2_image::SDL2_image)
    else()
        target_link_libraries(kujira_sdl2_image INTERFACE SDL2_image::SDL2_image-static)
    endif()

    add_library(kujira_sdl2_ttf INTERFACE)
    if(TARGET SDL2_ttf::SDL2_ttf)
        target_link_libraries(kujira_sdl2_ttf INTERFACE SDL2_ttf::SDL2_ttf)
    else()
        target_link_libraries(kujira_sdl2_ttf INTERFACE SDL2_ttf::SDL2_ttf-static)
    endif()
endif()

# --- Vendored miniz (clean static target, zero external zip dependency) ---
set(MINIZ_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/miniz")
file(MAKE_DIRECTORY "${MINIZ_GEN_DIR}")
file(WRITE "${MINIZ_GEN_DIR}/miniz_export.h"
    "#ifndef MINIZ_EXPORT_H\n#define MINIZ_EXPORT_H\n#define MINIZ_EXPORT\n#endif\n")

add_library(kujira_miniz STATIC
    third_party/miniz/miniz.c
    third_party/miniz/miniz_tdef.c
    third_party/miniz/miniz_tinfl.c
    third_party/miniz/miniz_zip.c
)
target_include_directories(kujira_miniz PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniz"
    "${MINIZ_GEN_DIR}"
)
if(MSVC)
    target_compile_options(kujira_miniz PRIVATE /W1)
    target_compile_definitions(kujira_miniz PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(kujira_miniz PRIVATE -w)
endif()

# --- Core Kujira Library ---
set(KUJIRA_CORE_SOURCES
    src/core/I18n.cpp
    src/core/NaturalSort.cpp
    src/core/Settings.cpp
    src/core/Favorites.cpp
    src/core/ReadingProgress.cpp
    src/core/ThreadPool.cpp
    src/index/ZipArchive.cpp
    src/index/LibraryIndex.cpp
    src/index/DirectoryMonitor.cpp
    src/index/Importer.cpp
    src/media/Exif.cpp
    src/media/PhotoEngine.cpp
    src/media/ImageOps.cpp
    src/media/ThumbCache.cpp
    src/ui/Theme.cpp
    src/ui/FontManager.cpp
    src/ui/FrameStatsHud.cpp
    src/ui/VectorIcons.cpp
    src/ui/Widget.cpp
    src/ui/Button.cpp
    src/ui/Slider.cpp
    src/ui/ScrollBar.cpp
    src/ui/MenuModel.cpp
    src/ui/TopBar.cpp
    src/ui/TopBarLayout.cpp
    src/ui/TopBarEvents.cpp
    src/ui/TopBarRender.cpp
    src/views/GalleryView.cpp
    src/views/GalleryViewLayout.cpp
    src/views/GalleryViewEvents.cpp
    src/views/GalleryViewRender.cpp
    src/views/LightboxView.cpp
    src/views/LightboxViewEvents.cpp
    src/views/LightboxViewRender.cpp
    src/views/StripReaderView.cpp
    src/app/App.cpp
    src/app/AppEvents.cpp
    src/app/AppGalleryFlow.cpp
    src/app/NavigationState.cpp
    src/app/AppImportFlow.cpp
    src/app/AppCallbacks.cpp
)

if(WIN32)
    list(APPEND KUJIRA_CORE_SOURCES
        src/platform/PlatformWindows.cpp
        src/platform/WpdWindows.cpp
    )
else()
    list(APPEND KUJIRA_CORE_SOURCES src/platform/PlatformLinux.cpp src/platform/PlatformLinuxDevices.cpp)
endif()

# --- Generated single-source version header & Win32 resource ---
set(KUJIRA_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/Version.hpp.in"
    "${KUJIRA_GEN_DIR}/core/Version.hpp"
    @ONLY
)
if(WIN32)
    set(KUJIRA_WIN_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets/win")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/win/kujira.rc.in"
        "${KUJIRA_GEN_DIR}/kujira.rc"
        @ONLY
    )
endif()

add_library(kujira_core STATIC ${KUJIRA_CORE_SOURCES})
target_include_directories(kujira_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${KUJIRA_GEN_DIR}"
)
target_include_directories(kujira_core SYSTEM PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pfd")
target_link_libraries(kujira_core PUBLIC
    kujira_sdl2
    kujira_sdl2_image
    kujira_sdl2_ttf
    kujira_miniz
)
if(MINGW)
    # Link winpthread statically without pulling its resource object into .rsrc
    target_link_libraries(kujira_core PUBLIC -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic)
else()
    target_link_libraries(kujira_core PUBLIC Threads::Threads)
endif()

if(WIN32)
    target_compile_definitions(kujira_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(kujira_core PUBLIC shell32 ole32 oleaut32 uuid gdi32 winhttp comdlg32 advapi32 portabledeviceguids)
endif()

if(MSVC)
    target_compile_options(kujira_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(kujira_core PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)
endif()

# --- Main Executable ---
set(KUJIRA_APP_SOURCES src/main.cpp)
if(WIN32)
    list(APPEND KUJIRA_APP_SOURCES "${KUJIRA_GEN_DIR}/kujira.rc")
endif()

if(WIN32 AND KUJIRA_WIN32_GUI)
    add_executable(kujira WIN32 ${KUJIRA_APP_SOURCES})
else()
    add_executable(kujira ${KUJIRA_APP_SOURCES})
endif()

target_link_libraries(kujira PRIVATE kujira_core)
if(WIN32 AND TARGET SDL2::SDL2main)
    target_link_libraries(kujira PRIVATE SDL2::SDL2main)
endif()
if(MINGW)
    # Bundle GCC/libstdc++/winpthread statically (without --whole-archive so .rsrc stays clean)
    target_link_options(kujira PRIVATE -static-libgcc -static-libstdc++ $<$<CONFIG:Release>:-s>)
    target_link_libraries(kujira PRIVATE -Wl,-Bstatic -lstdc++ -lwinpthread -Wl,-Bdynamic)
endif()

# --- Render-checksum harness (round-5, shortlist #5) ---
# Run from the repo root under SDL_VIDEODRIVER=dummy; diff the printed hashes
# before/after a render carve. Not part of the app or the test suite.
if(KUJIRA_BUILD_TESTS)
    add_executable(render_checksum
        tools/render_checksum.cpp
        tests/test_fixtures.cpp
    )
    target_include_directories(render_checksum PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    target_link_libraries(render_checksum PRIVATE kujira_core)
    if(WIN32 AND TARGET SDL2::SDL2main)
        target_link_libraries(render_checksum PRIVATE SDL2::SDL2main)
    endif()
    if(MINGW)
        target_link_options(render_checksum PRIVATE -static-libgcc -static-libstdc++)
        target_link_libraries(render_checksum PRIVATE -Wl,-Bstatic -lstdc++ -lwinpthread -Wl,-Bdynamic)
    endif()
    if(WIN32 AND CMAKE_CROSSCOMPILING)
        target_compile_definitions(render_checksum PRIVATE KUJIRA_SOURCE_DIR="Z:${CMAKE_SOURCE_DIR}")
    else()
        target_compile_definitions(render_checksum PRIVATE KUJIRA_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    endif()
    if(MSVC)
        target_compile_options(render_checksum PRIVATE /W4 /permissive-)
    else()
        target_compile_options(render_checksum PRIVATE -Wall -Wextra -Wpedantic -Wno-unused-parameter)
    endif()
endif()

# Copy pluggable language files next to the built executable
add_custom_command(TARGET kujira POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/lang"
        "$<TARGET_FILE_DIR:kujira>/lang"
    COMMENT "Copying language files to build output"
)

if(WIN32)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")
        add_custom_command(TARGET kujira POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
                "$<TARGET_FILE_DIR:kujira>/fonts"
            COMMENT "Copying fallback fonts to Windows build output"
        )
    endif()
    set(KUJIRA_WIN_DLL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/win64-deps/prefix/bin")
    if(EXISTS "${KUJIRA_WIN_DLL_DIR}")
        file(GLOB KUJIRA_WIN_DLLS "${KUJIRA_WIN_DLL_DIR}/*.dll")
        foreach(_dll ${KUJIRA_WIN_DLLS})
            add_custom_command(TARGET kujira POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_dll}" "$<TARGET_FILE_DIR:kujira>"
            )
        endforeach()
    endif()
endif()

# --- Install / packaging layout (shared by local packaging scripts & CI) ---
# Runtime DLLs are collected by packaging/package-windows.sh, which walks the PE
# import table (more reliable than CMake's resolver across MSYS2/vcpkg/MinGW).
install(TARGETS kujira RUNTIME DESTINATION .)
if(WIN32)
    install(DIRECTORY assets/fonts DESTINATION .)
endif()
install(DIRECTORY assets/lang DESTINATION .)
install(FILES LICENSE THIRD_PARTY_LICENSES.md README.md DESTINATION .)
install(DIRECTORY LICENSES DESTINATION .)

# --- Tests ---
if(KUJIRA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
