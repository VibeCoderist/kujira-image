#include "app/App.hpp"
#include "core/Utf8.hpp"
#include "core/Version.hpp"
#include "platform/Platform.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

std::vector<std::string> get_utf8_args(int argc, char* argv[]) {
    std::vector<std::string> out;
#ifdef _WIN32
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        out.reserve(static_cast<size_t>(wargc));
        for (int i = 0; i < wargc; ++i) {
            out.push_back(kujira::path_to_utf8(std::filesystem::path(wargv[i])));
        }
        LocalFree(wargv);
        return out;
    }
#endif
    out.reserve(static_cast<size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        out.emplace_back(argv[i] ? argv[i] : "");
    }
    return out;
}

} // namespace

int main(int argc, char* argv[]) {
    const auto args = get_utf8_args(argc, argv);
    std::vector<std::filesystem::path> cli_paths;
    std::filesystem::path import_test_source;
    bool frame_stats = false;

    for (size_t i = 1; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "-h" || arg == "--help") {
            std::printf("Kujira Image v%s — Simple cross-platform photo gallery, CBZ reader & editor\n",
                        kujira::kVersionString);
            std::printf("Usage: %s [--import-test <source_dir>] [--frame-stats] [--debug-devices] [folder_or_cbz_or_image ...]\n",
                        args.empty() ? "kujira" : args[0].c_str());
            std::printf("\nControls:\n");
            std::printf("  Mouse wheel / Arrows       Scroll gallery or comic strip\n");
            std::printf("  Ctrl + Mouse wheel         Zoom gallery tiles or comic strip\n");
            std::printf("  Left / Right (Lightbox)    Previous / Next photo\n");
            std::printf("  E / R / I / H (Lightbox)   Edit / Rotate / Info / Favorite\n");
            std::printf("  S                          Start / Stop Slideshow\n");
            std::printf("  Ctrl+Z / Ctrl+Y (Edit)     Undo / Redo edit\n");
            std::printf("  Hold Space (Edit)          Compare Original\n");
            std::printf("  Ctrl+C / Ctrl+P / Del      Copy / Print / Move to Trash\n");
            std::printf("  + / - (Strip Reader)       Adjust night-reading dimmer\n");
            std::printf("  F / F11                    Toggle fullscreen\n");
            std::printf("  Ctrl+T                     Toggle Dark Ocean / Light Sea-Mist theme\n");
            std::printf("  Esc / Backspace            Go back\n");
            return 0;
        }
        if (arg == "--import-test" && i + 1 < args.size()) {
            import_test_source = kujira::utf8_to_path(args[++i]);
            continue;
        }
        if (arg == "--frame-stats") {
            frame_stats = true;
            continue;
        }
        if (arg == "--debug-devices") {
            kujira::platform::set_device_debug_logging(true);
            continue;
        }
        cli_paths.push_back(kujira::utf8_to_path(arg));
    }

    kujira::App app;
    app.set_frame_stats(frame_stats);
    if (!app.init(cli_paths, import_test_source)) {
        return 1;
    }
    return app.run();
}
