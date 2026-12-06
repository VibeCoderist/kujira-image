#include "platform/Platform.hpp"
#include "core/I18n.hpp"
#include "core/Types.hpp"
#include "portable-file-dialogs.h"

#include <SDL2/SDL.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>

namespace kujira::platform {

namespace fs = std::filesystem;

namespace {

fs::path home_dir() {
    if (const char* h = std::getenv("HOME"); h && *h) {
        return fs::path(h);
    }
    return fs::current_path();
}

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

std::optional<fs::path> read_xdg_pictures_dir() {
    const fs::path home = home_dir();
    fs::path xdg_cfg = home / ".config";
    if (const char* c = std::getenv("XDG_CONFIG_HOME"); c && *c) {
        xdg_cfg = fs::path(c);
    }
    std::ifstream in(xdg_cfg / "user-dirs.dirs");
    if (!in) return std::nullopt;

    std::string line;
    const std::string key = "XDG_PICTURES_DIR=";
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.rfind(key, 0) == 0) {
            std::string val = line.substr(key.size());
            if (val.size() >= 2 && val.front() == '"' && val.back() == '"') {
                val = val.substr(1, val.size() - 2);
            }
            const std::string home_var = "$HOME";
            if (val.rfind(home_var, 0) == 0) {
                val = home.string() + val.substr(home_var.size());
            }
            if (!val.empty()) {
                return fs::path(val);
            }
        }
    }
    return std::nullopt;
}

struct PipeResult {
    int exit_code = -1;
    std::string output;
};

PipeResult run_pipe_command_status(const std::string& cmd) {
    PipeResult res;
    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) return res;
    std::array<char, 512> buf{};
    while (fgets(buf.data(), static_cast<int>(buf.size()), pipe) != nullptr) {
        res.output += buf.data();
    }
    int status = pclose(pipe);
    if (status != -1 && WIFEXITED(status)) {
        res.exit_code = WEXITSTATUS(status);
    }
    res.output = trim(res.output);
    return res;
}

std::optional<std::string> run_pipe_command(const std::string& cmd) {
    PipeResult res = run_pipe_command_status(cmd);
    if (res.exit_code != 0 || res.output.empty()) return std::nullopt;
    return res.output;
}

std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') {
            out += "'\\''";
        } else {
            out.push_back(c);
        }
    }
    out.push_back('\'');
    return out;
}

std::string url_encode_path(const std::string& path) {
    std::ostringstream oss;
    oss << std::hex << std::uppercase;
    for (unsigned char c : path) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '/' || c == '-' || c == '_' || c == '.' || c == '~') {
            oss << static_cast<char>(c);
        } else {
            oss << '%' << std::setw(2) << std::setfill('0') << static_cast<int>(c);
        }
    }
    return oss.str();
}

bool dir_has_any_media(const fs::path& dir, int max_depth = 3) {
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return false;
    int scanned = 0;
    for (auto it = fs::recursive_directory_iterator(
             dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it.depth() > max_depth) {
            it.disable_recursion_pending();
            continue;
        }
        if (++scanned > 400) break;
        std::error_code eec;
        if (it->is_regular_file(eec) && is_supported_image_extension(it->path())) {
            return true;
        }
    }
    return false;
}

// Only treat a mounted volume/partition as an auto-detected camera/SD import device
// if it contains a standard camera directory (DCIM, case-insensitive) with photos,
// preventing general external HDDs / USB drives from falsely triggering camera import.
std::optional<fs::path> find_standard_camera_dir(const fs::path& mount) {
    std::error_code ec;
    if (!fs::is_directory(mount, ec)) return std::nullopt;
    for (const auto& entry :
         fs::directory_iterator(mount, fs::directory_options::skip_permission_denied, ec)) {
        std::error_code eec;
        if (!entry.is_directory(eec)) continue;
        std::string name = entry.path().filename().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (name == "dcim") {
            return entry.path();
        }
    }
    return std::nullopt;
}

} // namespace

std::vector<fs::path> default_picture_dirs() {
    std::vector<fs::path> dirs;
    if (auto xdg_pic = read_xdg_pictures_dir()) {
        dirs.push_back(*xdg_pic);
    } else {
        dirs.push_back(home_dir() / "Pictures");
    }
    return dirs;
}

fs::path config_dir() {
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
        return fs::path(xdg) / "kujira";
    }
    return home_dir() / ".config" / "kujira";
}

fs::path cache_dir() {
    if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg) {
        return fs::path(xdg) / "kujira";
    }
    return home_dir() / ".cache" / "kujira";
}

fs::path find_ui_font_path() {
    static const char* kCandidates[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
        "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
    };

    std::error_code ec;
    for (const char* path : kCandidates) {
        if (fs::exists(path, ec) && fs::is_regular_file(path, ec)) {
            return fs::path(path);
        }
    }

    if (auto res = run_pipe_command("fc-match -f '%{file}' sans 2>/dev/null")) {
        fs::path p(*res);
        if (fs::exists(p, ec)) return p;
    }

    return {};
}

namespace {

bool is_xfce_desktop() {
    static const char* kVars[] = {"XDG_CURRENT_DESKTOP", "XDG_SESSION_DESKTOP", "DESKTOP_SESSION"};
    for (const char* var : kVars) {
        if (const char* val = std::getenv(var); val && *val) {
            std::string s(val);
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            if (s.find("xfce") != std::string::npos || s.find("xubuntu") != std::string::npos) {
                return true;
            }
        }
    }
    return std::system("pgrep -x xfwm4 >/dev/null 2>&1") == 0;
}

// Runs the native GTK 3 GtkFileChooserDialog (the standard Xfce dialog used by Thunar, etc.)
// centered with a proper window-manager titlebar. Tries python3-gi first and falls back to
// calling libgtk-3.so.0 directly via ctypes so it works even when python3-gi is not installed.
// Returns true if the dialog opened (selected or cancelled); false only if GTK 3 is unavailable.
bool try_gtk3_folder_dialog(const std::string& qtitle,
                            const std::string& qstart,
                            std::optional<fs::path>& out_path) {
    if (std::system("command -v python3 >/dev/null 2>&1") != 0) {
        return false;
    }

    static const char* kGtk3Script =
        "import os, sys\n"
        "title = sys.argv[1] if len(sys.argv) > 1 else 'Select Folder'\n"
        "start = sys.argv[2] if len(sys.argv) > 2 else ''\n"
        "try:\n"
        "    import gi\n"
        "    gi.require_version('Gtk', '3.0')\n"
        "    from gi.repository import Gtk\n"
        "    if not Gtk.init_check(sys.argv)[0]:\n"
        "        sys.exit(42)\n"
        "    settings = Gtk.Settings.get_default()\n"
        "    if settings is not None:\n"
        "        settings.set_property('gtk-dialogs-use-header', False)\n"
        "    dlg = Gtk.FileChooserDialog(title=title, action=Gtk.FileChooserAction.SELECT_FOLDER)\n"
        "    dlg.add_buttons('_Cancel', Gtk.ResponseType.CANCEL, '_Open', Gtk.ResponseType.ACCEPT)\n"
        "    dlg.set_default_size(820, 520)\n"
        "    dlg.set_position(Gtk.WindowPosition.CENTER)\n"
        "    if start and os.path.isdir(start):\n"
        "        dlg.set_current_folder(start)\n"
        "    dlg.present()\n"
        "    resp = dlg.run()\n"
        "    out = dlg.get_filename() if resp == Gtk.ResponseType.ACCEPT else ''\n"
        "    dlg.destroy()\n"
        "    while Gtk.events_pending():\n"
        "        Gtk.main_iteration()\n"
        "    if out:\n"
        "        print(out)\n"
        "        sys.exit(0)\n"
        "    sys.exit(1)\n"
        "except SystemExit:\n"
        "    raise\n"
        "except Exception:\n"
        "    pass\n"
        "# Fallback: call libgtk-3.so.0 directly via ctypes (guaranteed present on Xfce)\n"
        "try:\n"
        "    import ctypes\n"
        "    gtk = ctypes.CDLL('libgtk-3.so.0')\n"
        "    gtk.gtk_init_check.argtypes = [ctypes.c_void_p, ctypes.c_void_p]\n"
        "    gtk.gtk_init_check.restype = ctypes.c_int\n"
        "    if not gtk.gtk_init_check(None, None):\n"
        "        sys.exit(42)\n"
        "    gtk.gtk_settings_get_default.restype = ctypes.c_void_p\n"
        "    s = gtk.gtk_settings_get_default()\n"
        "    if s:\n"
        "        gtk.g_object_set(ctypes.c_void_p(s), b'gtk-dialogs-use-header', ctypes.c_int(0), None)\n"
        "    gtk.gtk_file_chooser_dialog_new.restype = ctypes.c_void_p\n"
        "    dlg = gtk.gtk_file_chooser_dialog_new(\n"
        "        title.encode('utf-8'), None, ctypes.c_int(2),\n"
        "        b'_Cancel', ctypes.c_int(-6), b'_Open', ctypes.c_int(-3), None)\n"
        "    if not dlg:\n"
        "        sys.exit(42)\n"
        "    gtk.gtk_window_set_default_size.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int]\n"
        "    gtk.gtk_window_set_default_size(dlg, 820, 520)\n"
        "    gtk.gtk_window_set_position.argtypes = [ctypes.c_void_p, ctypes.c_int]\n"
        "    gtk.gtk_window_set_position(dlg, 1)\n"
        "    if start and os.path.isdir(start):\n"
        "        gtk.gtk_file_chooser_set_current_folder.argtypes = [ctypes.c_void_p, ctypes.c_char_p]\n"
        "        gtk.gtk_file_chooser_set_current_folder(dlg, start.encode('utf-8'))\n"
        "    gtk.gtk_window_present.argtypes = [ctypes.c_void_p]\n"
        "    gtk.gtk_window_present(dlg)\n"
        "    gtk.gtk_dialog_run.argtypes = [ctypes.c_void_p]\n"
        "    gtk.gtk_dialog_run.restype = ctypes.c_int\n"
        "    resp = gtk.gtk_dialog_run(dlg)\n"
        "    out = ''\n"
        "    if resp == -3:\n"
        "        gtk.gtk_file_chooser_get_filename.argtypes = [ctypes.c_void_p]\n"
        "        gtk.gtk_file_chooser_get_filename.restype = ctypes.c_void_p\n"
        "        ptr = gtk.gtk_file_chooser_get_filename(dlg)\n"
        "        if ptr:\n"
        "            out = ctypes.string_at(ptr).decode('utf-8', 'surrogateescape')\n"
        "            gtk.g_free.argtypes = [ctypes.c_void_p]\n"
        "            gtk.g_free(ptr)\n"
        "    gtk.gtk_widget_destroy.argtypes = [ctypes.c_void_p]\n"
        "    gtk.gtk_widget_destroy(dlg)\n"
        "    while gtk.gtk_events_pending():\n"
        "        gtk.gtk_main_iteration()\n"
        "    if out:\n"
        "        print(out)\n"
        "        sys.exit(0)\n"
        "    sys.exit(1)\n"
        "except SystemExit:\n"
        "    raise\n"
        "except Exception:\n"
        "    sys.exit(42)\n";

    auto res = run_pipe_command_status(
        "python3 -c " + shell_quote(kGtk3Script) + " " + qtitle + " " + qstart + " 2>/dev/null");
    if (res.exit_code == 42) {
        return false;
    }
    if (res.exit_code == 0 && !res.output.empty()) {
        std::error_code ec;
        fs::path p(res.output);
        if (fs::is_directory(p, ec)) out_path = std::move(p);
    }
    return true;
}

} // namespace

std::optional<fs::path> pick_folder_dialog(const std::string& title, const fs::path& initial_dir) {
    std::error_code ec;
    std::string start = initial_dir.empty() ? home_dir().string() : initial_dir.string();
    if (!fs::is_directory(fs::path(start), ec)) {
        start = home_dir().string();
    }

    const std::string qtitle = shell_quote(title);
    std::string start_slash = start;
    if (!start_slash.empty() && start_slash.back() != '/') start_slash.push_back('/');
    const std::string qstart = shell_quote(start);
    const std::string qstart_slash = shell_quote(start_slash);

    const bool xfce = is_xfce_desktop();

    // On Xfce, prefer the native GTK 3 GtkFileChooserDialog first (same chooser as Thunar,
    // centered with standard xfwm4 titlebar — avoids GTK4/zenity CSD placement bugs or kdialog)
    if (xfce) {
        std::optional<fs::path> out;
        if (try_gtk3_folder_dialog(qtitle, qstart, out)) {
            return out;
        }
    }

    // portable-file-dialogs (supports zenity, matedialog, qarma, kdialog cleanly via fork/exec)
    if (pfd::settings::available()) {
        std::string chosen = pfd::select_folder(title, start).result();
        if (!chosen.empty()) {
            fs::path p(chosen);
            if (fs::is_directory(p, ec)) return p;
        }
        return std::nullopt; // Dialog ran and user cancelled
    }

    // yad (lightweight GTK dialog)
    if (std::system("command -v yad >/dev/null 2>&1") == 0) {
        auto res = run_pipe_command_status(
            "yad --file --directory --title=" + qtitle + " --filename=" + qstart_slash + " 2>/dev/null");
        if (res.exit_code == 0 && !res.output.empty()) {
            fs::path p(res.output);
            if (fs::is_directory(p, ec)) return p;
        }
        return std::nullopt;
    }

    // Native GTK 3 FileChooserDialog fallback on non-Xfce desktops
    if (!xfce) {
        std::optional<fs::path> out;
        if (try_gtk3_folder_dialog(qtitle, qstart, out)) {
            return out;
        }
    }

    // Final universal tkinter fallback
    if (std::system("command -v python3 >/dev/null 2>&1") == 0) {
        static const char* kTkScript =
            "import os, sys\n"
            "try:\n"
            "    import tkinter as tk\n"
            "    from tkinter import filedialog\n"
            "except Exception:\n"
            "    sys.exit(42)\n"
            "root = tk.Tk()\n"
            "root.withdraw()\n"
            "title = sys.argv[1] if len(sys.argv) > 1 else 'Select Folder'\n"
            "start = sys.argv[2] if len(sys.argv) > 2 else os.path.expanduser('~')\n"
            "out = filedialog.askdirectory(title=title, initialdir=start, mustexist=True)\n"
            "root.destroy()\n"
            "if out:\n"
            "    print(out)\n"
            "    sys.exit(0)\n"
            "sys.exit(1)\n";

        auto tk_res = run_pipe_command_status(
            "python3 -c " + shell_quote(kTkScript) + " " + qtitle + " " + qstart + " 2>/dev/null");
        if (tk_res.exit_code == 0 && !tk_res.output.empty()) {
            fs::path p(tk_res.output);
            if (fs::is_directory(p, ec)) return p;
        }
    }

    return std::nullopt;
}

int64_t file_mtime_seconds(const fs::path& path) {
    struct stat st{};
    if (stat(path.c_str(), &st) == 0) {
        return static_cast<int64_t>(st.st_mtime);
    }
    return 0;
}

bool move_to_trash(const fs::path& path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) return false;

    fs::path abs_path = fs::weakly_canonical(path, ec);
    if (ec) abs_path = fs::absolute(path, ec);

    // XDG Trash specification: $XDG_DATA_HOME/Trash/{files,info}
    fs::path data_home = home_dir() / ".local" / "share";
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        data_home = fs::path(xdg);
    }
    fs::path trash_files = data_home / "Trash" / "files";
    fs::path trash_info = data_home / "Trash" / "info";
    fs::create_directories(trash_files, ec);
    fs::create_directories(trash_info, ec);
    if (ec) return false;

    std::string base = abs_path.filename().string();
    std::string stem = abs_path.stem().string();
    std::string ext = abs_path.extension().string();

    std::string dest_name = base;
    int suffix = 2;
    while (fs::exists(trash_files / dest_name, ec) ||
           fs::exists(trash_info / (dest_name + ".trashinfo"), ec)) {
        dest_name = stem + "_" + std::to_string(suffix++) + ext;
    }

    // Write .trashinfo metadata first
    std::time_t now = std::time(nullptr);
    std::tm tm_now{};
    localtime_r(&now, &tm_now);
    char dt_buf[80];
    std::snprintf(dt_buf, sizeof(dt_buf), "%04d-%02d-%02dT%02d:%02d:%02d",
                  tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                  tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);

    fs::path info_file = trash_info / (dest_name + ".trashinfo");
    {
        std::ofstream out(info_file, std::ios::trunc);
        if (!out) return false;
        out << "[Trash Info]\n";
        out << "Path=" << url_encode_path(abs_path.string()) << "\n";
        out << "DeletionDate=" << dt_buf << "\n";
    }

    fs::path dest_file = trash_files / dest_name;
    fs::rename(abs_path, dest_file, ec);
    if (ec) {
        // Cross-filesystem move fallback: copy then remove
        ec.clear();
        fs::copy(abs_path, dest_file, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            fs::remove(info_file, ec);
            return false;
        }
        fs::remove(abs_path, ec);
    }
    return true;
}

bool reveal_in_file_manager(const fs::path& path) {
    fs::path dir = fs::is_directory(path) ? path : path.parent_path();
    std::string cmd = "xdg-open " + shell_quote(dir.string()) + " >/dev/null 2>&1 &";
    return std::system(cmd.c_str()) == 0;
}

bool copy_image_to_clipboard(const fs::path& path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return false;

    std::string ext = path.extension().string();
    std::string mime = "image/png";
    if (ext == ".jpg" || ext == ".jpeg" || ext == ".JPG" || ext == ".JPEG") {
        mime = "image/jpeg";
    }

    std::string qpath = shell_quote(path.string());
    // Wayland (wl-copy) or X11 (xclip)
    std::string cmd =
        "(command -v wl-copy >/dev/null 2>&1 && wl-copy --type " + mime + " < " + qpath +
        ") || (command -v xclip >/dev/null 2>&1 && xclip -selection clipboard -t " + mime +
        " -i " + qpath + ") >/dev/null 2>&1";
    return std::system(cmd.c_str()) == 0;
}

bool print_image(const fs::path& path) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return false;
    std::string qpath = shell_quote(path.string());
    // Prefer opening in system print-capable viewer or CUPS lp if configured
    std::string cmd = "xdg-open " + qpath + " >/dev/null 2>&1 &";
    return std::system(cmd.c_str()) == 0;
}

struct LsblkRow {
    std::string name;
    std::string pkname;
    std::string type;
    bool rm = false;
    bool hotplug = false;
    std::string fstype;
    std::string mountpoint;
    std::string tran;
};

std::string unescape_lsblk_value(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 3 < raw.size() && raw[i + 1] == 'x') {
            auto hex_val = [](char ch) -> int {
                if (ch >= '0' && ch <= '9') return ch - '0';
                if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
                if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
                return -1;
            };
            int hi = hex_val(raw[i + 2]);
            int lo = hex_val(raw[i + 3]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 3;
                continue;
            }
        }
        out.push_back(raw[i]);
    }
    return out;
}

std::vector<LsblkRow> query_lsblk_rows() {
    std::vector<LsblkRow> rows;
    static const bool has_lsblk = (std::system("command -v lsblk >/dev/null 2>&1") == 0);
    if (!has_lsblk) return rows;

    auto out = run_pipe_command(
        "lsblk -P -n -o NAME,PKNAME,TYPE,RM,HOTPLUG,FSTYPE,MOUNTPOINT,TRAN 2>/dev/null");
    if (!out) return rows;

    std::istringstream iss(*out);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.empty()) continue;
        LsblkRow row;
        size_t pos = 0;
        while (pos < line.size()) {
            while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
            size_t eq = line.find('=', pos);
            if (eq == std::string::npos) break;
            std::string key = line.substr(pos, eq - pos);
            pos = eq + 1;
            std::string val;
            if (pos < line.size() && line[pos] == '"') {
                ++pos;
                size_t start = pos;
                while (pos < line.size() && line[pos] != '"') {
                    if (line[pos] == '\\' && pos + 1 < line.size()) ++pos;
                    ++pos;
                }
                val = unescape_lsblk_value(line.substr(start, pos - start));
                if (pos < line.size() && line[pos] == '"') ++pos;
            } else {
                size_t end = line.find(' ', pos);
                if (end == std::string::npos) end = line.size();
                val = line.substr(pos, end - pos);
                pos = end;
            }
            if (key == "NAME") row.name = std::move(val);
            else if (key == "PKNAME") row.pkname = std::move(val);
            else if (key == "TYPE") row.type = std::move(val);
            else if (key == "RM") row.rm = (val == "1");
            else if (key == "HOTPLUG") row.hotplug = (val == "1");
            else if (key == "FSTYPE") row.fstype = std::move(val);
            else if (key == "MOUNTPOINT") row.mountpoint = std::move(val);
            else if (key == "TRAN") row.tran = std::move(val);
        }
        if (!row.name.empty()) {
            rows.push_back(std::move(row));
        }
    }
    return rows;
}

bool is_safe_dev_name(const std::string& name) {
    if (name.empty() || name.size() > 64 || name[0] == '.') return false;
    for (unsigned char c : name) {
        if (!(std::isalnum(c) || c == '_' || c == '-' || c == '.')) return false;
    }
    return true;
}

bool is_mountable_fstype(const std::string& fstype) {
    if (fstype.empty()) return false;
    if (fstype == "swap" || fstype == "crypto_LUKS" || fstype == "LVM2_member" ||
        fstype == "squashfs" || fstype == "linux_raid_member" || fstype == "BitLocker") {
        return false;
    }
    return true;
}

struct GioVolumeInfo {
    std::string activation_root;
    bool mounted = false;
};

std::vector<GioVolumeInfo> query_gio_camera_volumes() {
    std::vector<GioVolumeInfo> vols;
    static const bool has_gio = (std::system("command -v gio >/dev/null 2>&1") == 0);
    if (!has_gio) return vols;

    auto out = run_pipe_command("gio mount -li 2>/dev/null");
    if (!out) return vols;

    std::istringstream iss(*out);
    std::string line;
    GioVolumeInfo cur;
    bool in_vol = false;
    auto flush = [&]() {
        if (in_vol && !cur.activation_root.empty()) {
            vols.push_back(std::move(cur));
        }
        cur = GioVolumeInfo{};
        in_vol = false;
    };

    while (std::getline(iss, line)) {
        std::string t = trim(line);
        if (t.rfind("Volume(", 0) == 0 || t.rfind("Drive(", 0) == 0) {
            flush();
            in_vol = (t.rfind("Volume(", 0) == 0);
            continue;
        }
        if (!in_vol) continue;
        if (t.rfind("Mount(", 0) == 0) {
            cur.mounted = true;
            continue;
        }
        const std::string prefix = "activation_root=";
        if (t.rfind(prefix, 0) == 0) {
            std::string uri = trim(t.substr(prefix.size()));
            if (uri.rfind("mtp://", 0) == 0 || uri.rfind("gphoto2://", 0) == 0) {
                cur.activation_root = std::move(uri);
            }
        }
    }
    flush();
    return vols;
}

// Auto-mounts ONLY newly connected removable block devices (via udisksctl) and MTP/PTP cameras
// (via gio mount) that appear AFTER app startup. Pre-connected devices are baselined and untouched.
void automount_newly_connected_devices(std::vector<LsblkRow>& rows) {
    static std::mutex mu;
    static bool initialized = false;
    static std::unordered_set<std::string> known_block_devs;
    static std::unordered_set<std::string> attempted_block_mounts;
    static std::unordered_set<std::string> known_gio_uris;
    static std::unordered_set<std::string> attempted_gio_mounts;

    std::lock_guard<std::mutex> lock(mu);

    // Map parent disk properties (lsblk puts TRAN=usb/mmc on the disk row, not child partitions)
    std::unordered_map<std::string, std::string> disk_tran;
    std::unordered_map<std::string, bool> disk_rm;
    std::unordered_set<std::string> cur_block_names;
    for (const auto& r : rows) {
        cur_block_names.insert(r.name);
        if (r.type == "disk") {
            disk_tran[r.name] = r.tran;
            disk_rm[r.name] = (r.rm || r.hotplug);
        }
    }

    auto gio_vols = query_gio_camera_volumes();
    std::unordered_set<std::string> cur_gio_uris;
    for (const auto& v : gio_vols) {
        cur_gio_uris.insert(v.activation_root);
    }

    if (!initialized) {
        known_block_devs = std::move(cur_block_names);
        known_gio_uris = std::move(cur_gio_uris);
        initialized = true;
        return; // Startup baseline: never auto-mount already-connected drives/devices!
    }

    // Forget unplugged devices so re-plugging them later triggers a fresh auto-mount
    for (auto it = known_block_devs.begin(); it != known_block_devs.end();) {
        if (!cur_block_names.count(*it)) {
            attempted_block_mounts.erase(*it);
            it = known_block_devs.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = known_gio_uris.begin(); it != known_gio_uris.end();) {
        if (!cur_gio_uris.count(*it)) {
            attempted_gio_mounts.erase(*it);
            it = known_gio_uris.erase(it);
        } else {
            ++it;
        }
    }

    static const bool has_udisksctl = (std::system("command -v udisksctl >/dev/null 2>&1") == 0);
    bool mounted_any_block = false;
    for (const auto& r : rows) {
        if (known_block_devs.count(r.name)) continue;

        if (!r.mountpoint.empty()) {
            known_block_devs.insert(r.name);
            continue;
        }
        // Wait for udev to populate FSTYPE before deciding on a brand-new partition
        if (r.fstype.empty()) continue;
        known_block_devs.insert(r.name);

        if (!has_udisksctl) continue;
        if (r.type != "part" && r.type != "disk") continue;
        if (!is_mountable_fstype(r.fstype)) continue;
        if (!is_safe_dev_name(r.name)) continue;

        const std::string& eff_tran = !r.tran.empty() ? r.tran : disk_tran[r.pkname];
        const bool is_external =
            r.rm || r.hotplug || disk_rm[r.pkname] || eff_tran == "usb" || eff_tran == "mmc";
        if (!is_external) continue;

        if (!attempted_block_mounts.insert(r.name).second) continue;
        std::string dev_path = "/dev/" + r.name;
        std::string cmd = "udisksctl mount -b " + shell_quote(dev_path) +
                          " --no-user-interaction >/dev/null 2>&1";
        if (std::system(cmd.c_str()) == 0) {
            mounted_any_block = true;
        }
    }

    if (mounted_any_block) {
        rows = query_lsblk_rows();
    }

    static const bool has_gio = (std::system("command -v gio >/dev/null 2>&1") == 0);
    for (const auto& v : gio_vols) {
        if (known_gio_uris.count(v.activation_root)) continue;
        known_gio_uris.insert(v.activation_root);
        if (!has_gio || v.mounted) continue;
        if (!attempted_gio_mounts.insert(v.activation_root).second) continue;

        std::string cmd = "gio mount " + shell_quote(v.activation_root) + " >/dev/null 2>&1";
        const int rc = std::system(cmd.c_str());
        (void)rc;
    }
}

std::vector<MediaDevice> detect_camera_devices() {
    std::vector<MediaDevice> devices;
    std::error_code ec;

    // Auto-mount newly hot-plugged removable drives / MTP cameras (never pre-connected ones)
    auto lsblk_rows = query_lsblk_rows();
    automount_newly_connected_devices(lsblk_rows);

    std::unordered_set<std::string> seen_mounts;
    auto probe_removable_mount = [&](const fs::path& mount) {
        if (mount.empty() || mount == "/") return;
        std::error_code mec;
        if (!fs::is_directory(mount, mec)) return;
        fs::path canon = fs::weakly_canonical(mount, mec);
        std::string key = mec ? mount.generic_string() : canon.generic_string();
        if (!seen_mounts.insert(key).second) return;

        auto cam_dir = find_standard_camera_dir(mount);
        if (cam_dir && dir_has_any_media(*cam_dir, 3)) {
            MediaDevice dev;
            dev.id = mount.generic_string();
            dev.name = mount.filename().string();
            dev.mount_path = *cam_dir;
            dev.is_mtp = false;
            dev.kind = DeviceKind::RemovableDrive;
            devices.push_back(std::move(dev));
        }
    };

    // 1a. Mounted removable / USB / MMC block devices reported by lsblk (catches any distro mount path)
    std::unordered_map<std::string, std::string> disk_tran;
    std::unordered_map<std::string, bool> disk_rm;
    for (const auto& r : lsblk_rows) {
        if (r.type == "disk") {
            disk_tran[r.name] = r.tran;
            disk_rm[r.name] = (r.rm || r.hotplug);
        }
    }
    for (const auto& r : lsblk_rows) {
        if (r.mountpoint.empty() || r.mountpoint == "/") continue;
        const std::string& eff_tran = !r.tran.empty() ? r.tran : disk_tran[r.pkname];
        const bool is_external =
            r.rm || r.hotplug || disk_rm[r.pkname] || eff_tran == "usb" || eff_tran == "mmc";
        if (!is_external) continue;
        probe_removable_mount(fs::path(r.mountpoint));
    }

    // 1b. Standard /media & /run/media fallback (for environments without lsblk)
    const char* user = std::getenv("USER");
    std::vector<fs::path> removable_bases;
    if (user && *user) {
        removable_bases.push_back(fs::path("/media") / user);
        removable_bases.push_back(fs::path("/run/media") / user);
    }
    removable_bases.push_back(fs::path("/media"));

    for (const auto& base : removable_bases) {
        if (!fs::exists(base, ec) || !fs::is_directory(base, ec)) continue;
        for (const auto& entry : fs::directory_iterator(base, fs::directory_options::skip_permission_denied, ec)) {
            if (!entry.is_directory(ec)) continue;
            fs::path mount = entry.path();
            if (user && mount.filename() == user) continue;
            probe_removable_mount(mount);
        }
    }

    // 2. GVFS MTP / PTP camera & smartphone mounts (/run/user/$UID/gvfs/mtp:* or gphoto2:*)
    fs::path gvfs_dir = fs::path("/run/user") / std::to_string(static_cast<unsigned long>(getuid())) / "gvfs";
    if (fs::exists(gvfs_dir, ec) && fs::is_directory(gvfs_dir, ec)) {
        for (const auto& entry : fs::directory_iterator(gvfs_dir, fs::directory_options::skip_permission_denied, ec)) {
            if (!entry.is_directory(ec)) continue;
            std::string fname = entry.path().filename().string();
            if (fname.rfind("mtp:", 0) == 0 || fname.rfind("gphoto2:", 0) == 0) {
                MediaDevice dev;
                dev.id = entry.path().generic_string();
                dev.kind = (fname.rfind("gphoto2:", 0) == 0) ? DeviceKind::UsbCameraPtp
                                                             : DeviceKind::UsbPhoneMtp;
                dev.name = device_display_name(dev);
                dev.mount_path = entry.path();
                dev.is_mtp = true;
                devices.push_back(std::move(dev));
            }
        }
    }

    return devices;
}

std::string device_display_name(const MediaDevice& dev) {
    if (dev.kind == DeviceKind::UsbCameraPtp) {
        return tr("device.usb_camera", "USB Camera");
    }
    if (dev.kind == DeviceKind::UsbPhoneMtp) {
        return tr("device.usb_phone", "USB Phone / Camera");
    }
    if (!dev.name.empty()) return dev.name;
    return tr("device.camera_sd", "Camera / SD Card");
}

std::string detect_system_language() {
    const char* env_vars[] = {"LC_ALL", "LC_MESSAGES", "LANG"};
    for (const char* name : env_vars) {
        const char* val = std::getenv(name);
        if (!val || !*val) continue;
        std::string s(val);
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (s.rfind("nb", 0) == 0 || s.rfind("no", 0) == 0 || s.rfind("nn", 0) == 0) return "nb";
        if (s.rfind("sv", 0) == 0) return "sv";
        if (s.rfind("de", 0) == 0) return "de";
        if (s.rfind("fr", 0) == 0) return "fr";
        if (s.rfind("es", 0) == 0) return "es";
        if (s.rfind("en", 0) == 0) return "en";
    }
    return "en";
}

bool set_desktop_wallpaper(const fs::path& path) {
    std::error_code ec;
    fs::path abs = fs::weakly_canonical(path, ec);
    if (ec) abs = path;
    if (!fs::is_regular_file(abs, ec)) return false;

    // Xfce: update all xfdesktop monitor/workspace last-image properties via xfconf-query
    if (is_xfce_desktop() && std::system("command -v xfconf-query >/dev/null 2>&1") == 0) {
        if (auto props = run_pipe_command("xfconf-query -c xfce4-desktop -l 2>/dev/null")) {
            std::istringstream iss(*props);
            std::string prop;
            bool any_set = false;
            while (std::getline(iss, prop)) {
                prop = trim(prop);
                const std::string suffix = "/last-image";
                if (prop.size() >= suffix.size() &&
                    prop.compare(prop.size() - suffix.size(), suffix.size(), suffix) == 0) {
                    std::string cmd = "xfconf-query -c xfce4-desktop -p " + shell_quote(prop) +
                                      " -s " + shell_quote(abs.string()) + " >/dev/null 2>&1";
                    if (std::system(cmd.c_str()) == 0) any_set = true;
                }
            }
            if (any_set) return true;
        }
    }

    std::string uri = "file://" + url_encode_path(abs.string());
    // Try GNOME / Cinnamon / MATE gsettings, then KDE plasma-apply-wallpaperimage
    if (std::system("command -v gsettings >/dev/null 2>&1") == 0) {
        std::string cmd1 = "gsettings set org.gnome.desktop.background picture-uri " +
                           shell_quote(uri) + " >/dev/null 2>&1";
        std::string cmd2 = "gsettings set org.gnome.desktop.background picture-uri-dark " +
                           shell_quote(uri) + " >/dev/null 2>&1";
        int r1 = std::system(cmd1.c_str());
        int r2 = std::system(cmd2.c_str());
        if (r1 == 0 || r2 == 0) return true;
    }
    if (std::system("command -v plasma-apply-wallpaperimage >/dev/null 2>&1") == 0) {
        std::string cmd = "plasma-apply-wallpaperimage " + shell_quote(abs.string()) + " >/dev/null 2>&1";
        if (std::system(cmd.c_str()) == 0) return true;
    }
    return false;
}

bool register_file_associations() {
    const char* home = std::getenv("HOME");
    if (!home || !*home) return false;

    char exe_buf[4096]{};
    ssize_t n = readlink("/proc/self/exe", exe_buf, sizeof(exe_buf) - 1);
    if (n <= 0) return false;
    exe_buf[n] = '\0';

    fs::path app_dir = fs::path(home) / ".local" / "share" / "applications";
    std::error_code ec;
    fs::create_directories(app_dir, ec);
    fs::path desktop = app_dir / "kujira-image.desktop";
    std::ofstream out(desktop, std::ios::trunc);
    if (!out) return false;

    out << "[Desktop Entry]\n"
        << "Type=Application\n"
        << "Name=Kujira Image\n"
        << "Comment=Calm Photo Gallery, Comic Reader & Editor\n"
        << "Exec=" << exe_buf << " %F\n"
        << "Terminal=false\n"
        << "Categories=Graphics;Photography;Viewer;\n"
        << "MimeType=image/jpeg;image/png;image/webp;image/bmp;image/gif;application/vnd.comicbook+zip;application/x-cbz;application/zip;\n";
    out.close();
    return static_cast<bool>(out);
}

void configure_frameless_window(SDL_Window* /*window*/) {}

bool is_ctrl_pressed() {
    return (SDL_GetModState() & KMOD_CTRL) != 0;
}

// WPD stubs on Linux (Linux uses gvfs MTP/PTP filesystem mounts instead)
std::vector<MediaDevice> detect_wpd_devices() { return {}; }
std::vector<WpdObjectInfo> enumerate_wpd_camera_images(
    const std::string&,
    const std::function<void(int, const std::string&)>&,
    const std::atomic<bool>*,
    const std::function<void(std::vector<WpdObjectInfo>&&)>&) {
    return {};
}
bool read_wpd_thumbnail(const std::string&, const std::string&, std::vector<uint8_t>&) {
    return false;
}
bool copy_wpd_object_to_file(const std::string&, const std::string&, const std::filesystem::path&) {
    return false;
}

} // namespace kujira::platform
