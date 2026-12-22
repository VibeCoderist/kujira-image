#include "platform/Platform.hpp"
#include "core/I18n.hpp"
#include "core/Types.hpp"
#include "portable-file-dialogs.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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

std::atomic<bool> g_device_debug{false};
std::atomic<bool> g_video_debug{false};

fs::path home_dir() {
    if (const char* h = std::getenv("HOME"); h && *h) {
        return fs::path(h);
    }
    return fs::current_path();
}

// Inside a strict snap, HOME points to the sandboxed $SNAP_USER_DATA directory,
// while SNAP_REAL_HOME holds the user's actual home directory (accessible via the
// 'home' plug for non-hidden directories such as ~/Pictures).
fs::path real_home_dir() {
    if (const char* h = std::getenv("SNAP_REAL_HOME"); h && *h) {
        return fs::path(h);
    }
    return home_dir();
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
    if (const char* pic = std::getenv("XDG_PICTURES_DIR"); pic && *pic) {
        return fs::path(pic);
    }
    const fs::path home = real_home_dir();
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
        if (it->is_regular_file(eec) && is_supported_media_extension(it->path())) {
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
        dirs.push_back(real_home_dir() / "Pictures");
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
    std::error_code ec;
    // Inside a Snap package, prefer the font bundled in $SNAP so UI text always renders
    // cleanly under strict confinement without relying on host font paths.
    if (const char* snap = std::getenv("SNAP"); snap && *snap) {
        fs::path snap_font = fs::path(snap) / "usr/share/fonts/truetype/dejavu/DejaVuSans.ttf";
        if (fs::exists(snap_font, ec) && fs::is_regular_file(snap_font, ec)) {
            return snap_font;
        }
    }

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

// Opens the host desktop's native folder picker via org.freedesktop.portal.FileChooser
// using core24's built-in python3 + libgio-2.0 / libglib-2.0 (zero extra snap dependencies).
// Also grants strict-snap sandbox access to any selected directory via the document portal.
// Returns true if the portal dialog ran (accepted or cancelled); false if unavailable.
bool try_portal_folder_dialog(const std::string& qtitle,
                              const std::string& qstart,
                              std::optional<fs::path>& out_path) {
    if (std::system("command -v python3 >/dev/null 2>&1") != 0) {
        return false;
    }

    static const char* kPortalScript =
        "import ctypes, os, sys, urllib.parse\n"
        "title = sys.argv[1] if len(sys.argv) > 1 else 'Select Folder'\n"
        "start = sys.argv[2] if len(sys.argv) > 2 else ''\n"
        "try:\n"
        "    gio = ctypes.CDLL('libgio-2.0.so.0')\n"
        "    glib = ctypes.CDLL('libglib-2.0.so.0')\n"
        "    vp = ctypes.c_void_p\n"
        "    gio.g_bus_get_sync.argtypes = [ctypes.c_int, vp, vp]\n"
        "    gio.g_bus_get_sync.restype = vp\n"
        "    gio.g_dbus_connection_get_unique_name.argtypes = [vp]\n"
        "    gio.g_dbus_connection_get_unique_name.restype = ctypes.c_char_p\n"
        "    CB = ctypes.CFUNCTYPE(None, vp, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, vp, vp)\n"
        "    gio.g_dbus_connection_signal_subscribe.argtypes = [vp, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint, CB, vp, vp]\n"
        "    gio.g_dbus_connection_signal_subscribe.restype = ctypes.c_uint\n"
        "    gio.g_dbus_connection_signal_unsubscribe.argtypes = [vp, ctypes.c_uint]\n"
        "    gio.g_dbus_connection_call_sync.argtypes = [vp, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, vp, vp, ctypes.c_int, ctypes.c_int, vp, vp]\n"
        "    gio.g_dbus_connection_call_sync.restype = vp\n"
        "    glib.g_main_loop_new.argtypes = [vp, ctypes.c_int]\n"
        "    glib.g_main_loop_new.restype = vp\n"
        "    glib.g_main_loop_run.argtypes = [vp]\n"
        "    glib.g_main_loop_quit.argtypes = [vp]\n"
        "    glib.g_main_loop_unref.argtypes = [vp]\n"
        "    glib.g_variant_new_string.argtypes = [ctypes.c_char_p]\n"
        "    glib.g_variant_new_string.restype = vp\n"
        "    glib.g_variant_new_boolean.argtypes = [ctypes.c_int]\n"
        "    glib.g_variant_new_boolean.restype = vp\n"
        "    glib.g_variant_new_bytestring.argtypes = [ctypes.c_char_p]\n"
        "    glib.g_variant_new_bytestring.restype = vp\n"
        "    glib.g_variant_new_variant.argtypes = [vp]\n"
        "    glib.g_variant_new_variant.restype = vp\n"
        "    glib.g_variant_new_dict_entry.argtypes = [vp, vp]\n"
        "    glib.g_variant_new_dict_entry.restype = vp\n"
        "    glib.g_variant_new_array.argtypes = [vp, ctypes.POINTER(vp), ctypes.c_size_t]\n"
        "    glib.g_variant_new_array.restype = vp\n"
        "    glib.g_variant_new_tuple.argtypes = [ctypes.POINTER(vp), ctypes.c_size_t]\n"
        "    glib.g_variant_new_tuple.restype = vp\n"
        "    glib.g_variant_get_child_value.argtypes = [vp, ctypes.c_size_t]\n"
        "    glib.g_variant_get_child_value.restype = vp\n"
        "    glib.g_variant_get_string.argtypes = [vp, vp]\n"
        "    glib.g_variant_get_string.restype = ctypes.c_char_p\n"
        "    glib.g_variant_get_uint32.argtypes = [vp]\n"
        "    glib.g_variant_get_uint32.restype = ctypes.c_uint32\n"
        "    glib.g_variant_lookup_value.argtypes = [vp, ctypes.c_char_p, vp]\n"
        "    glib.g_variant_lookup_value.restype = vp\n"
        "    glib.g_variant_get_strv.argtypes = [vp, vp]\n"
        "    glib.g_variant_get_strv.restype = ctypes.POINTER(ctypes.c_char_p)\n"
        "    glib.g_variant_unref.argtypes = [vp]\n"
        "    glib.g_free.argtypes = [vp]\n"
        "    conn = gio.g_bus_get_sync(2, None, None)\n"
        "    if not conn:\n"
        "        sys.exit(42)\n"
        "    uniq = gio.g_dbus_connection_get_unique_name(conn)\n"
        "    if not uniq:\n"
        "        sys.exit(42)\n"
        "    sender = uniq.decode('ascii').lstrip(':').replace('.', '_')\n"
        "    token = f'kujira_{os.getpid()}'\n"
        "    req_path = f'/org/freedesktop/portal/desktop/request/{sender}/{token}'.encode('ascii')\n"
        "    loop = glib.g_main_loop_new(None, 0)\n"
        "    result = [1, '']\n"
        "    def on_response(c, s, o, iface, sig, params, ud):\n"
        "        try:\n"
        "            code_v = glib.g_variant_get_child_value(params, 0)\n"
        "            code = glib.g_variant_get_uint32(code_v)\n"
        "            glib.g_variant_unref(code_v)\n"
        "            if code == 0:\n"
        "                res_v = glib.g_variant_get_child_value(params, 1)\n"
        "                u_v = glib.g_variant_lookup_value(res_v, b'uris', None)\n"
        "                if u_v:\n"
        "                    strv = glib.g_variant_get_strv(u_v, None)\n"
        "                    if strv and strv[0]:\n"
        "                        uri = strv[0].decode('utf-8', 'surrogateescape')\n"
        "                        parsed = urllib.parse.urlparse(uri)\n"
        "                        if parsed.scheme == 'file':\n"
        "                            result[0] = 0\n"
        "                            result[1] = urllib.parse.unquote(parsed.path)\n"
        "                    if strv:\n"
        "                        glib.g_free(strv)\n"
        "                    glib.g_variant_unref(u_v)\n"
        "                glib.g_variant_unref(res_v)\n"
        "        finally:\n"
        "            glib.g_main_loop_quit(loop)\n"
        "    cb = CB(on_response)\n"
        "    sub_id = gio.g_dbus_connection_signal_subscribe(\n"
        "        conn, b'org.freedesktop.portal.Desktop', b'org.freedesktop.portal.Request',\n"
        "        b'Response', req_path, None, 0, cb, None, None)\n"
        "    def de(k, v):\n"
        "        return glib.g_variant_new_dict_entry(\n"
        "            glib.g_variant_new_string(k.encode('ascii')), glib.g_variant_new_variant(v))\n"
        "    entries = [\n"
        "        de('handle_token', glib.g_variant_new_string(token.encode('ascii'))),\n"
        "        de('directory', glib.g_variant_new_boolean(1)),\n"
        "        de('modal', glib.g_variant_new_boolean(1)),\n"
        "    ]\n"
        "    if start and os.path.isdir(start):\n"
        "        entries.append(de('current_folder', glib.g_variant_new_bytestring(os.fsencode(start))))\n"
        "    arr = (vp * len(entries))(*entries)\n"
        "    opts = glib.g_variant_new_array(None, arr, len(entries))\n"
        "    tup = (vp * 3)(glib.g_variant_new_string(b''), glib.g_variant_new_string(title.encode('utf-8')), opts)\n"
        "    params = glib.g_variant_new_tuple(tup, 3)\n"
        "    ret = gio.g_dbus_connection_call_sync(\n"
        "        conn, b'org.freedesktop.portal.Desktop', b'/org/freedesktop/portal/desktop',\n"
        "        b'org.freedesktop.portal.FileChooser', b'OpenFile', params, None, 0, 15000, None, None)\n"
        "    if not ret:\n"
        "        gio.g_dbus_connection_signal_unsubscribe(conn, sub_id)\n"
        "        glib.g_main_loop_unref(loop)\n"
        "        sys.exit(42)\n"
        "    ret_path_v = glib.g_variant_get_child_value(ret, 0)\n"
        "    actual_path = glib.g_variant_get_string(ret_path_v, None)\n"
        "    if actual_path and actual_path != req_path:\n"
        "        gio.g_dbus_connection_signal_unsubscribe(conn, sub_id)\n"
        "        sub_id = gio.g_dbus_connection_signal_subscribe(\n"
        "            conn, b'org.freedesktop.portal.Desktop', b'org.freedesktop.portal.Request',\n"
        "            b'Response', actual_path, None, 0, cb, None, None)\n"
        "    glib.g_variant_unref(ret_path_v)\n"
        "    glib.g_variant_unref(ret)\n"
        "    glib.g_main_loop_run(loop)\n"
        "    gio.g_dbus_connection_signal_unsubscribe(conn, sub_id)\n"
        "    glib.g_main_loop_unref(loop)\n"
        "    if result[0] == 0 and result[1]:\n"
        "        print(result[1])\n"
        "        sys.exit(0)\n"
        "    sys.exit(1)\n"
        "except SystemExit:\n"
        "    raise\n"
        "except Exception:\n"
        "    sys.exit(42)\n";

    auto res = run_pipe_command_status(
        "python3 -c " + shell_quote(kPortalScript) + " " + qtitle + " " + qstart + " 2>/dev/null");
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
    const fs::path user_home = real_home_dir();
    std::string start = initial_dir.empty() ? user_home.string() : initial_dir.string();
    if (!fs::is_directory(fs::path(start), ec)) {
        start = user_home.string();
    }

    const std::string qtitle = shell_quote(title);
    std::string start_slash = start;
    if (!start_slash.empty() && start_slash.back() != '/') start_slash.push_back('/');
    const std::string qstart = shell_quote(start);
    const std::string qstart_slash = shell_quote(start_slash);

    // Inside a Snap sandbox, always prefer xdg-desktop-portal first so the host's native
    // file chooser opens and automatically grants sandbox access to any selected folder.
    const bool in_snap = (std::getenv("SNAP") != nullptr && *std::getenv("SNAP") != '\0');
    if (in_snap) {
        std::optional<fs::path> out;
        if (try_portal_folder_dialog(qtitle, qstart, out)) {
            return out;
        }
    }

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

    // XDG Desktop Portal fallback on non-Snap systems (Wayland/Flatpak/etc.)
    if (!in_snap) {
        std::optional<fs::path> out;
        if (try_portal_folder_dialog(qtitle, qstart, out)) {
            return out;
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

bool open_with_default_app(const fs::path& path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) return false;
    std::string cmd = "xdg-open " + shell_quote(path.string()) + " >/dev/null 2>&1 &";
    return std::system(cmd.c_str()) == 0;
}

bool open_url(const std::string& url) {
    if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) return false;
    std::string cmd = "xdg-open " + shell_quote(url) + " >/dev/null 2>&1 &";
    return std::system(cmd.c_str()) == 0;
}

int compare_semver(const std::string& a, const std::string& b) noexcept {
    auto parse = [](const std::string& s) {
        std::array<int, 3> parts{0, 0, 0};
        size_t i = (!s.empty() && (s[0] == 'v' || s[0] == 'V')) ? 1 : 0;
        for (int p = 0; p < 3 && i < s.size(); ++p) {
            int val = 0;
            while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
                val = val * 10 + (s[i] - '0');
                ++i;
            }
            parts[static_cast<size_t>(p)] = val;
            if (i < s.size() && s[i] == '.') ++i;
            else break;
        }
        return parts;
    };
    auto pa = parse(a);
    auto pb = parse(b);
    for (size_t i = 0; i < 3; ++i) {
        if (pa[i] != pb[i]) return pa[i] < pb[i] ? -1 : 1;
    }
    return 0;
}

std::optional<std::string> fetch_latest_github_tag(const std::string& repo_slug) {
    if (repo_slug.empty()) return std::nullopt;
    const std::string url = "https://api.github.com/repos/" + repo_slug + "/releases/latest";

    std::string body;
    if (std::system("command -v curl >/dev/null 2>&1") == 0) {
        std::string cmd =
            "curl -fsSL --max-time 6 -H 'Accept: application/vnd.github+json' "
            "-H 'User-Agent: KujiraImage' " +
            shell_quote(url) + " 2>/dev/null";
        if (auto out = run_pipe_command(cmd)) body = std::move(*out);
    } else if (std::system("command -v wget >/dev/null 2>&1") == 0) {
        std::string cmd = "wget -qO- --timeout=6 " + shell_quote(url) + " 2>/dev/null";
        if (auto out = run_pipe_command(cmd)) body = std::move(*out);
    }
    if (body.empty()) return std::nullopt;

    const std::string needle = "\"tag_name\"";
    size_t pos = body.find(needle);
    if (pos == std::string::npos) return std::nullopt;
    pos = body.find(':', pos + needle.size());
    if (pos == std::string::npos) return std::nullopt;
    size_t q1 = body.find('"', pos + 1);
    if (q1 == std::string::npos) return std::nullopt;
    size_t q2 = body.find('"', q1 + 1);
    if (q2 == std::string::npos || q2 <= q1 + 1) return std::nullopt;
    return body.substr(q1 + 1, q2 - q1 - 1);
}

bool extract_video_thumbnail(const fs::path& video_path,
                             int max_dim,
                             int& out_w,
                             int& out_h,
                             std::vector<uint8_t>& out_rgba) {
    out_w = 0;
    out_h = 0;
    out_rgba.clear();

    const bool vdbg = g_video_debug.load(std::memory_order_relaxed);
    std::error_code ec;
    if (!fs::is_regular_file(video_path, ec)) {
        if (vdbg) {
            std::fprintf(stderr, "[video-debug] skip non-regular file: %s (ec=%s)\n",
                         video_path.c_str(), ec.message().c_str());
            std::fflush(stderr);
        }
        return false;
    }

    static const std::string snap_ffmpeg = []() -> std::string {
        if (const char* snap = std::getenv("SNAP"); snap && *snap) {
            std::error_code sec;
            fs::path p = fs::path(snap) / "usr/bin/ffmpeg";
            if (fs::is_regular_file(p, sec)) return p.string();
        }
        return {};
    }();
    // Actually execute `timeout 1 true` instead of `command -v timeout`: inside a strict
    // Snap sandbox, `/usr/bin/timeout` exists on PATH but AppArmor denies executing it (rc=126).
    static const bool has_timeout = (std::system("timeout 1 true >/dev/null 2>&1") == 0);
    static const bool has_ffmpegthumb = (std::system("command -v ffmpegthumbnailer >/dev/null 2>&1") == 0);
    static const bool has_ffmpeg =
        !snap_ffmpeg.empty() || (std::system("command -v ffmpeg >/dev/null 2>&1") == 0);
    static const bool has_totem = (std::system("command -v totem-video-thumbnailer >/dev/null 2>&1") == 0);
    static const bool has_mpv = (std::system("command -v mpv >/dev/null 2>&1") == 0);
    static const std::string ffmpeg_bin = snap_ffmpeg.empty() ? std::string("ffmpeg") : snap_ffmpeg;

    static std::atomic<bool> logged_env{false};
    if (vdbg && !logged_env.exchange(true, std::memory_order_relaxed)) {
        const char* snap_env = std::getenv("SNAP");
        const char* path_env = std::getenv("PATH");
        const char* tmp_env = std::getenv("TMPDIR");
        std::fprintf(stderr,
                     "[video-debug] env SNAP=%s TMPDIR=%s\n"
                     "[video-debug] PATH=%s\n"
                     "[video-debug] tools: timeout=%d ffmpegthumbnailer=%d ffmpeg=%d (%s) totem=%d mpv=%d\n",
                     snap_env ? snap_env : "(unset)",
                     tmp_env ? tmp_env : "(unset)",
                     path_env ? path_env : "(unset)",
                     has_timeout ? 1 : 0, has_ffmpegthumb ? 1 : 0, has_ffmpeg ? 1 : 0,
                     ffmpeg_bin.c_str(), has_totem ? 1 : 0, has_mpv ? 1 : 0);
        std::fflush(stderr);
    }

    if (!has_ffmpegthumb && !has_ffmpeg && !has_totem && !has_mpv) {
        if (vdbg) {
            std::fprintf(stderr, "[video-debug] no thumbnailer tool available for %s\n",
                         video_path.c_str());
            std::fflush(stderr);
        }
        return false;
    }

    auto wrap_to = [](const std::string& cmd) -> std::string {
        return has_timeout ? ("timeout 8 " + cmd) : cmd;
    };

    auto run_tool = [&](const std::string& label, const std::string& raw_cmd) -> bool {
        if (!vdbg) {
            return std::system((raw_cmd + " >/dev/null 2>&1").c_str()) == 0;
        }
        PipeResult pr = run_pipe_command_status(raw_cmd + " 2>&1");
        std::fprintf(stderr, "[video-debug] %s rc=%d cmd=%s\n",
                     label.c_str(), pr.exit_code, raw_cmd.c_str());
        if (!pr.output.empty()) {
            std::fprintf(stderr, "[video-debug] %s out: %s\n", label.c_str(), pr.output.c_str());
        }
        std::fflush(stderr);
        return pr.exit_code == 0;
    };

    static std::atomic<uint64_t> seq{1};
    const int dim = std::clamp(max_dim, 64, 640);
    const fs::path tmp_dir =
        fs::temp_directory_path(ec) /
        ("kujira_vthumb_" + std::to_string(static_cast<unsigned long>(getpid())) + "_" +
         std::to_string(seq.fetch_add(1, std::memory_order_relaxed)));
    if (ec) {
        if (vdbg) {
            std::fprintf(stderr, "[video-debug] temp_directory_path failed: %s\n", ec.message().c_str());
            std::fflush(stderr);
        }
        return false;
    }
    fs::create_directories(tmp_dir, ec);
    if (ec) {
        if (vdbg) {
            std::fprintf(stderr, "[video-debug] create_directories(%s) failed: %s\n",
                         tmp_dir.c_str(), ec.message().c_str());
            std::fflush(stderr);
        }
        return false;
    }

    struct CleanupDir {
        fs::path dir;
        ~CleanupDir() {
            std::error_code cec;
            fs::remove_all(dir, cec);
        }
    } cleanup{tmp_dir};

    auto decode_file = [&](const fs::path& img_path) -> bool {
        std::error_code iec;
        const bool exists = fs::is_regular_file(img_path, iec);
        const uintmax_t fsz = exists ? fs::file_size(img_path, iec) : 0;
        if (!exists || fsz == 0) {
            if (vdbg) {
                std::fprintf(stderr, "[video-debug] decode_file missing/empty: %s (exists=%d size=%llu)\n",
                             img_path.c_str(), exists ? 1 : 0, static_cast<unsigned long long>(fsz));
                std::fflush(stderr);
            }
            return false;
        }
        SDL_Surface* raw = IMG_Load(img_path.c_str());
        if (!raw) {
            if (vdbg) {
                std::fprintf(stderr, "[video-debug] IMG_Load(%s) failed: %s\n",
                             img_path.c_str(), IMG_GetError());
                std::fflush(stderr);
            }
            return false;
        }
        SDL_Surface* conv = SDL_ConvertSurfaceFormat(raw, SDL_PIXELFORMAT_RGBA32, 0);
        SDL_FreeSurface(raw);
        if (!conv) return false;

        out_w = conv->w;
        out_h = conv->h;
        out_rgba.resize(static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4);
        const auto* src = static_cast<const uint8_t*>(conv->pixels);
        const size_t row_bytes = static_cast<size_t>(out_w) * 4;
        for (int y = 0; y < out_h; ++y) {
            std::memcpy(out_rgba.data() + static_cast<size_t>(y) * row_bytes,
                        src + static_cast<size_t>(y) * static_cast<size_t>(conv->pitch),
                        row_bytes);
        }
        SDL_FreeSurface(conv);
        if (vdbg) {
            std::fprintf(stderr, "[video-debug] OK %s -> %dx%d (%llu bytes)\n",
                         video_path.c_str(), out_w, out_h, static_cast<unsigned long long>(fsz));
            std::fflush(stderr);
        }
        return out_w > 0 && out_h > 0;
    };

    const std::string qin = shell_quote(video_path.string());
    const fs::path out_jpg = tmp_dir / "thumb.jpg";
    const fs::path out_png = tmp_dir / "thumb.png";
    const std::string qjpg = shell_quote(out_jpg.string());
    const std::string qpng = shell_quote(out_png.string());

    if (has_ffmpegthumb) {
        std::string cmd = wrap_to("ffmpegthumbnailer -i " + qin + " -o " + qjpg +
                                  " -s " + std::to_string(dim) + " -q 8");
        if (run_tool("ffmpegthumbnailer", cmd) && decode_file(out_jpg)) return true;
    }

    if (has_ffmpeg) {
        const std::string qff = shell_quote(ffmpeg_bin);
        const std::string loglvl = vdbg ? "warning" : "error";
        std::string vf = "scale='min(" + std::to_string(dim) + ",iw)':'min(" +
                         std::to_string(dim) + ",ih)':force_original_aspect_ratio=decrease";
        std::string cmd1 = wrap_to(qff + " -nostdin -hide_banner -loglevel " + loglvl +
                                   " -y -ss 1 -i " + qin +
                                   " -an -sn -dn -frames:v 1 -update 1 -pix_fmt yuvj420p -vf " +
                                   shell_quote(vf) + " " + qjpg);
        if (run_tool("ffmpeg(-ss 1)", cmd1) && decode_file(out_jpg)) return true;

        std::string cmd0 = wrap_to(qff + " -nostdin -hide_banner -loglevel " + loglvl +
                                   " -y -ss 0 -i " + qin +
                                   " -an -sn -dn -frames:v 1 -update 1 -pix_fmt yuvj420p -vf " +
                                   shell_quote(vf) + " " + qjpg);
        if (run_tool("ffmpeg(-ss 0)", cmd0) && decode_file(out_jpg)) return true;
    }

    if (has_totem) {
        std::string cmd = wrap_to("totem-video-thumbnailer -s " + std::to_string(dim) + " " +
                                  qin + " " + qpng);
        if (run_tool("totem", cmd) && decode_file(out_png)) return true;
    }

    if (has_mpv) {
        auto try_mpv = [&](bool seek_1s) -> bool {
            std::string cmd = wrap_to(
                "mpv --no-config --no-audio --no-sub --no-terminal --really-quiet "
                "--vo=image --vo-image-format=jpg --vo-image-outdir=" +
                shell_quote(tmp_dir.string()) + " --frames=1 " +
                (seek_1s ? "--start=1 " : "") + qin);
            if (!run_tool("mpv", cmd)) return false;
            std::error_code dec;
            for (const auto& entry : fs::directory_iterator(tmp_dir, dec)) {
                if (!entry.is_regular_file(dec)) continue;
                if (decode_file(entry.path())) return true;
            }
            return false;
        };
        if (try_mpv(true) || try_mpv(false)) return true;
    }

    if (vdbg) {
        std::fprintf(stderr, "[video-debug] FAILED all tools for %s\n", video_path.c_str());
        std::fflush(stderr);
    }
    return false;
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
    std::string key;             // Stable identifier (activation_root or unix_device)
    std::string activation_root; // mtp://..., gphoto2://..., afc://...
    std::string unix_device;     // /dev/bus/usb/BBB/DDD
    bool mounted = false;
};

std::string to_lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool is_camera_gio_uri(const std::string& uri) {
    return uri.rfind("mtp://", 0) == 0 || uri.rfind("gphoto2://", 0) == 0 ||
           uri.rfind("afc://", 0) == 0;
}

std::vector<GioVolumeInfo> query_gio_camera_volumes() {
    std::vector<GioVolumeInfo> vols;
    static const bool has_gio = (std::system("command -v gio >/dev/null 2>&1") == 0);
    if (!has_gio) return vols;

    static bool logged_gio_err = false;
    PipeResult pr = run_pipe_command_status("gio mount -li 2>&1");
    if (pr.exit_code != 0) {
        if (!logged_gio_err || g_device_debug.load(std::memory_order_relaxed)) {
            logged_gio_err = true;
            std::fprintf(stderr, "[kujira] gio mount -li failed (rc=%d): %s\n",
                         pr.exit_code, pr.output.c_str());
            std::fflush(stderr);
        }
        return vols;
    }
    if (pr.output.empty()) return vols;

    std::istringstream iss(pr.output);
    std::string line;
    GioVolumeInfo cur;
    bool in_vol = false;
    size_t vol_indent = 0;
    bool type_is_camera = false;
    auto flush = [&]() {
        if (in_vol) {
            if (!cur.activation_root.empty()) {
                // Include unix_device in key so unplugging & replugging the same phone
                // within one poll interval gets a fresh key (new USB devnum) and mounts!
                cur.key = cur.unix_device.empty()
                              ? cur.activation_root
                              : (cur.activation_root + "@" + cur.unix_device);
                vols.push_back(std::move(cur));
            } else if (type_is_camera && !cur.unix_device.empty()) {
                cur.key = cur.unix_device;
                vols.push_back(std::move(cur));
            }
        }
        cur = GioVolumeInfo{};
        in_vol = false;
        vol_indent = 0;
        type_is_camera = false;
    };

    while (std::getline(iss, line)) {
        size_t indent = 0;
        while (indent < line.size() && (line[indent] == ' ' || line[indent] == '\t')) ++indent;
        std::string t = trim(line);
        if (t.empty()) continue;

        // Top-level Drive(, Volume(, or standalone Mount( (indent <= vol_indent) ends the current Volume!
        // Only a nested Mount( indented deeper than Volume( means THIS Volume is mounted.
        if (t.rfind("Volume(", 0) == 0 || t.rfind("Drive(", 0) == 0 ||
            (t.rfind("Mount(", 0) == 0 && (!in_vol || indent <= vol_indent))) {
            flush();
            if (t.rfind("Volume(", 0) == 0) {
                in_vol = true;
                vol_indent = indent;
            }
            continue;
        }
        if (!in_vol) continue;
        if (t.rfind("Mount(", 0) == 0 && indent > vol_indent) {
            cur.mounted = true;
            continue;
        }
        if (t.rfind("Type:", 0) == 0) {
            std::string tl = to_lower_ascii(t);
            if (tl.find("mtp") != std::string::npos || tl.find("gphoto2") != std::string::npos ||
                tl.find("afc") != std::string::npos) {
                type_is_camera = true;
            }
            continue;
        }
        const std::string ar_prefix = "activation_root=";
        if (t.rfind(ar_prefix, 0) == 0) {
            std::string uri = trim(t.substr(ar_prefix.size()));
            if (is_camera_gio_uri(uri)) {
                cur.activation_root = std::move(uri);
            }
            continue;
        }
        const std::string ud_prefix = "unix-device:";
        if (t.rfind(ud_prefix, 0) == 0) {
            std::string dev = trim(t.substr(ud_prefix.size()));
            if (dev.size() >= 2 && dev.front() == '\'' && dev.back() == '\'') {
                dev = dev.substr(1, dev.size() - 2);
            }
            if (dev.rfind("/dev/bus/usb/", 0) == 0) {
                cur.unix_device = std::move(dev);
            }
        }
    }
    flush();
    return vols;
}

std::string read_sysfs_small_file(const fs::path& p) {
    std::ifstream in(p);
    if (!in) return {};
    std::string line;
    std::getline(in, line);
    return trim(line);
}

struct UsbCameraDevice {
    std::string key;      // e.g. "usb:001,012"
    std::string state_key;// includes mode flags so Charging->MTP switch looks new
    std::string dev_node; // e.g. "/dev/bus/usb/001/012"
    std::string vid_pid;  // e.g. "04e8:6860"
    std::string product;
    std::string if_summary;
    bool is_mtp = false;
    bool is_ptp = false;
    bool is_afc = false;
};

bool is_known_mobile_vendor(const std::string& v) {
    static const std::unordered_set<std::string> kVendors = {
        "04e8", // Samsung
        "18d1", // Google
        "2717", // Xiaomi
        "2a70", // OnePlus
        "0fce", // Sony
        "22b8", // Motorola
        "12d1", // Huawei
        "0bb4", // HTC
        "22d9", // Oppo / Realme
        "2d95", // Vivo
        "05ac", // Apple
        "0421", // Nokia
        "1004", // LG
        "0b05", // Asus
        "2916", // Fairphone
        "326b", // Nothing
        "2ae5", // Nothing / CMF
        "0e8d", // MediaTek Android
        "05c6", // Qualcomm Android
    };
    return kVendors.count(v) > 0;
}

// Direct sysfs scan of USB MTP / PTP / Apple phones so devices work even if libmtp udev rules
// or gvfs-mtp-volume-monitor didn't classify the phone's VID/PID.
std::vector<UsbCameraDevice> query_sysfs_usb_cameras(
    std::vector<std::string>* all_usb_debug_summaries = nullptr) {
    std::vector<UsbCameraDevice> out;
    std::error_code ec;
    const fs::path usb_root("/sys/bus/usb/devices");
    if (!fs::is_directory(usb_root, ec)) return out;

    for (const auto& entry :
         fs::directory_iterator(usb_root, fs::directory_options::skip_permission_denied, ec)) {
        if (!entry.is_directory(ec)) continue;
        std::string dname = entry.path().filename().string();
        // Skip interfaces (contain ':') and root hubs ("usb1", "usb2", ...)
        if (dname.find(':') != std::string::npos || dname.rfind("usb", 0) == 0) continue;

        std::string bus_s = read_sysfs_small_file(entry.path() / "busnum");
        std::string dev_s = read_sysfs_small_file(entry.path() / "devnum");
        if (bus_s.empty() || dev_s.empty()) continue;
        int bus = 0, dev = 0;
        try {
            bus = std::stoi(bus_s);
            dev = std::stoi(dev_s);
        } catch (...) {
            continue;
        }
        if (bus <= 0 || bus > 999 || dev <= 0 || dev > 999) continue;

        std::string vendor = to_lower_ascii(read_sysfs_small_file(entry.path() / "idVendor"));
        std::string pid = to_lower_ascii(read_sysfs_small_file(entry.path() / "idProduct"));
        std::string product = read_sysfs_small_file(entry.path() / "product");
        const bool mobile_vendor = is_known_mobile_vendor(vendor);

        bool has_mtp = false;
        bool has_ptp = false;
        bool has_afc = false;
        std::string if_summary;

        std::error_code iec;
        for (const auto& sub :
             fs::directory_iterator(entry.path(), fs::directory_options::skip_permission_denied, iec)) {
            if (!sub.is_directory(iec)) continue;
            std::string sname = sub.path().filename().string();
            if (sname.rfind(dname + ":", 0) != 0) continue;

            std::string cls = to_lower_ascii(read_sysfs_small_file(sub.path() / "bInterfaceClass"));
            std::string subcls =
                to_lower_ascii(read_sysfs_small_file(sub.path() / "bInterfaceSubClass"));
            std::string proto =
                to_lower_ascii(read_sysfs_small_file(sub.path() / "bInterfaceProtocol"));
            std::string ifname = to_lower_ascii(read_sysfs_small_file(sub.path() / "interface"));

            if (!if_summary.empty()) if_summary += ", ";
            if_summary += cls + "/" + subcls + "/" + proto;
            if (!ifname.empty()) if_summary += "(" + ifname + ")";

            if (ifname.find("mtp") != std::string::npos) {
                has_mtp = true;
            }
            if (cls == "06") { // USB Still Imaging (PTP / MTP)
                has_ptp = true;
                if (vendor != "05ac" && ifname.find("ptp") == std::string::npos) {
                    has_mtp = true;
                }
            }
            // Known mobile phone vendor with vendor-specific MTP interface (skip pure ADB ff/42/01
            // and never match non-phone USB peripherals like fingerprint readers that also use ff/ff/00)
            if (mobile_vendor && vendor != "05ac" && cls == "ff" && subcls != "42") {
                has_mtp = true;
            }
            if (vendor == "05ac" && (cls == "06" || (cls == "ff" && subcls == "fe" && proto == "02"))) {
                has_afc = true;
            }
        }

        char key_buf[32];
        char node_buf[48];
        std::snprintf(key_buf, sizeof(key_buf), "usb:%03d,%03d", bus, dev);
        std::snprintf(node_buf, sizeof(node_buf), "/dev/bus/usb/%03d/%03d", bus, dev);

        if (all_usb_debug_summaries) {
            all_usb_debug_summaries->push_back(
                std::string(key_buf) + " [" + vendor + ":" + pid + "] \"" + product +
                "\" ifs=[" + if_summary + "]" +
                (has_mtp ? " MTP" : "") + (has_ptp ? " PTP" : "") + (has_afc ? " AFC" : ""));
        }

        if (!has_mtp && !has_ptp && !has_afc) continue;

        UsbCameraDevice cam;
        cam.key = key_buf;
        cam.state_key = std::string(key_buf) + "|" + (has_mtp ? "M" : "") +
                        (has_ptp ? "P" : "") + (has_afc ? "A" : "");
        cam.dev_node = node_buf;
        cam.vid_pid = vendor + ":" + pid;
        cam.product = std::move(product);
        cam.if_summary = std::move(if_summary);
        cam.is_mtp = has_mtp;
        cam.is_ptp = has_ptp;
        cam.is_afc = has_afc;
        out.push_back(std::move(cam));
    }
    return out;
}

std::vector<fs::path> collect_gvfs_mount_dirs() {
    std::vector<fs::path> dirs;
    std::unordered_set<std::string> seen;
    auto push_dir = [&](const fs::path& p) {
        if (p.empty()) return;
        std::error_code ec;
        if (!fs::is_directory(p, ec)) return;
        fs::path canon = fs::weakly_canonical(p, ec);
        std::string k = ec ? p.generic_string() : canon.generic_string();
        if (seen.insert(k).second) dirs.push_back(p);
    };
    if (const char* xdg = std::getenv("XDG_RUNTIME_DIR"); xdg && *xdg) {
        push_dir(fs::path(xdg) / "gvfs");
    }
    push_dir(fs::path("/run/user") / std::to_string(static_cast<unsigned long>(getuid())) / "gvfs");
    push_dir(home_dir() / ".gvfs");
    return dirs;
}

fs::path kujira_fuse_mtp_root() {
    if (const char* xdg = std::getenv("XDG_RUNTIME_DIR"); xdg && *xdg) {
        return fs::path(xdg) / "kujira-mtp";
    }
    return fs::path("/run/user") / std::to_string(static_cast<unsigned long>(getuid())) / "kujira-mtp";
}

bool gvfs_already_has_camera_mount(const std::string& usb_key = {}) {
    std::error_code ec;
    std::string alt_usb = usb_key; // e.g. "usb:001,012" -> also match "001,012"
    if (alt_usb.rfind("usb:", 0) == 0) alt_usb = alt_usb.substr(4);
    for (const auto& base : collect_gvfs_mount_dirs()) {
        for (const auto& entry :
             fs::directory_iterator(base, fs::directory_options::skip_permission_denied, ec)) {
            if (!entry.is_directory(ec)) continue;
            std::string fname = entry.path().filename().string();
            if (fname.rfind("mtp:", 0) == 0 || fname.rfind("gphoto2:", 0) == 0 ||
                fname.rfind("afc:", 0) == 0) {
                if (usb_key.empty() || fname.find(usb_key) != std::string::npos ||
                    (!alt_usb.empty() && fname.find(alt_usb) != std::string::npos)) {
                    return true;
                }
            }
        }
    }
    return false;
}

// Auto-mounts ONLY newly connected removable block devices (via udisksctl) and MTP/PTP/AFC phones
// (via gio mount or unprivileged FUSE fallback) that appear AFTER app startup.
// Pre-connected devices are baselined on first poll and never auto-mounted.
void automount_newly_connected_devices(std::vector<LsblkRow>& rows) {
    static std::mutex mu;
    static bool initialized = false;
    static std::unordered_set<std::string> known_block_devs;
    static std::unordered_set<std::string> attempted_block_mounts;
    static std::unordered_set<std::string> baseline_gio_keys;
    static std::unordered_set<std::string> handled_gio_keys;
    static std::unordered_map<std::string, int> gio_fail_counts;
    static std::unordered_set<std::string> baseline_usb_keys;
    static std::unordered_set<std::string> handled_usb_keys;
    static std::unordered_map<std::string, int> usb_fail_counts;
    static std::unordered_set<std::string> prev_debug_usb_lines;
    static bool warned_no_gvfs_fuse = false;

    std::lock_guard<std::mutex> lock(mu);
    const bool debug = g_device_debug.load(std::memory_order_relaxed);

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
    std::unordered_set<std::string> cur_gio_keys;
    for (const auto& v : gio_vols) {
        cur_gio_keys.insert(v.key);
    }

    std::vector<std::string> debug_usb_lines;
    auto usb_cams = query_sysfs_usb_cameras(debug ? &debug_usb_lines : nullptr);
    std::unordered_set<std::string> cur_usb_keys;
    for (const auto& u : usb_cams) {
        cur_usb_keys.insert(u.state_key);
    }

    if (debug) {
        std::unordered_set<std::string> cur_dbg(debug_usb_lines.begin(), debug_usb_lines.end());
        if (!initialized) {
            const char* xdg = std::getenv("XDG_RUNTIME_DIR");
            auto gdirs = collect_gvfs_mount_dirs();
            std::fprintf(stderr,
                         "[device-debug] startup baseline: XDG_RUNTIME_DIR=%s gvfs_dirs=%zu gio_vols=%zu usb_cams=%zu\n",
                         xdg ? xdg : "(unset)", gdirs.size(), gio_vols.size(), usb_cams.size());
            for (const auto& v : gio_vols) {
                std::fprintf(stderr, "[device-debug]   gio vol: key=%s dev=%s mounted=%d\n",
                             v.key.c_str(), v.unix_device.c_str(), v.mounted ? 1 : 0);
            }
            for (const auto& s : debug_usb_lines) {
                std::fprintf(stderr, "[device-debug]   usb: %s\n", s.c_str());
            }
            std::fflush(stderr);
        } else {
            for (const auto& s : debug_usb_lines) {
                if (!prev_debug_usb_lines.count(s)) {
                    std::fprintf(stderr, "[device-debug] NEW usb: %s\n", s.c_str());
                    std::fflush(stderr);
                }
            }
            for (const auto& v : gio_vols) {
                if (!baseline_gio_keys.count(v.key) && !handled_gio_keys.count(v.key)) {
                    std::fprintf(stderr, "[device-debug] NEW gio vol: key=%s dev=%s mounted=%d\n",
                                 v.key.c_str(), v.unix_device.c_str(), v.mounted ? 1 : 0);
                    std::fflush(stderr);
                }
            }
        }
        prev_debug_usb_lines = std::move(cur_dbg);
    }

    if (!initialized) {
        known_block_devs = std::move(cur_block_names);
        baseline_gio_keys = std::move(cur_gio_keys);
        baseline_usb_keys = std::move(cur_usb_keys);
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
    auto prune_set = [](std::unordered_set<std::string>& s,
                        const std::unordered_set<std::string>& cur) {
        for (auto it = s.begin(); it != s.end();) {
            if (!cur.count(*it)) it = s.erase(it);
            else ++it;
        }
    };
    auto prune_map = [](std::unordered_map<std::string, int>& m,
                        const std::unordered_set<std::string>& cur) {
        for (auto it = m.begin(); it != m.end();) {
            if (!cur.count(it->first)) it = m.erase(it);
            else ++it;
        }
    };
    prune_set(baseline_gio_keys, cur_gio_keys);
    prune_set(handled_gio_keys, cur_gio_keys);
    prune_map(gio_fail_counts, cur_gio_keys);
    prune_set(baseline_usb_keys, cur_usb_keys);
    prune_set(handled_usb_keys, cur_usb_keys);
    prune_map(usb_fail_counts, cur_usb_keys);

    // Actually execute `timeout 1 true` instead of `command -v timeout`: inside a strict
    // Snap sandbox, `/usr/bin/timeout` exists on PATH but AppArmor denies executing it (rc=126).
    static const bool has_timeout = (std::system("timeout 1 true >/dev/null 2>&1") == 0);
    auto wrap_timeout = [](const std::string& cmd, int sec) -> std::string {
        return has_timeout ? ("timeout " + std::to_string(sec) + " " + cmd) : cmd;
    };

    // 1. Removable USB / SD block devices via udisksctl (unprivileged)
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
        std::string cmd = wrap_timeout(
            "udisksctl mount -b " + shell_quote(dev_path) + " --no-user-interaction 2>&1", 8);
        PipeResult pr = run_pipe_command_status(cmd);
        if (pr.exit_code == 0) {
            mounted_any_block = true;
        } else if (!pr.output.empty()) {
            std::fprintf(stderr, "[kujira] udisksctl mount %s failed: %s\n",
                         dev_path.c_str(), pr.output.c_str());
        }
    }

    if (mounted_any_block) {
        rows = query_lsblk_rows();
    }

    // 2. GVFS camera / phone volumes (MTP, PTP/gphoto2, Apple AFC) — retries if phone is locked
    static const bool has_gio = (std::system("command -v gio >/dev/null 2>&1") == 0);
    constexpr int kMaxPhoneMountRetries = 24; // ~60s while user unlocks phone / taps Allow
    bool any_gio_handled_this_poll = false;
    for (const auto& v : gio_vols) {
        if (baseline_gio_keys.count(v.key) || handled_gio_keys.count(v.key)) continue;
        if (v.mounted) {
            handled_gio_keys.insert(v.key);
            any_gio_handled_this_poll = true;
            continue;
        }
        if (!has_gio) continue;
        int& fails = gio_fail_counts[v.key];
        if (fails >= kMaxPhoneMountRetries) continue;

        std::string mount_cmd;
        if (!v.activation_root.empty()) {
            mount_cmd = "gio mount " + shell_quote(v.activation_root) + " 2>&1";
        } else if (!v.unix_device.empty()) {
            mount_cmd = "gio mount -d " + shell_quote(v.unix_device) + " 2>&1";
        } else {
            continue;
        }
        PipeResult pr = run_pipe_command_status(wrap_timeout(mount_cmd, 8));
        if (pr.exit_code == 0) {
            handled_gio_keys.insert(v.key);
            any_gio_handled_this_poll = true;
            if (debug) {
                std::fprintf(stderr, "[device-debug] gio mount OK: %s\n", v.key.c_str());
                std::fflush(stderr);
            }
            if (!warned_no_gvfs_fuse && collect_gvfs_mount_dirs().empty()) {
                warned_no_gvfs_fuse = true;
                std::fprintf(stderr,
                             "[kujira] Mounted %s via gio, but GVFS FUSE directory ($XDG_RUNTIME_DIR/gvfs) "
                             "does not exist (install/enable gvfs-fuse).\n",
                             v.key.c_str());
                std::fflush(stderr);
            }
        } else {
            ++fails;
            if (fails == 1 || debug) {
                std::fprintf(stderr,
                             "[kujira] gio mount %s waiting/failed (rc=%d, try %d): %s\n",
                             v.key.c_str(), pr.exit_code, fails, pr.output.c_str());
                std::fflush(stderr);
            }
        }
    }

    // 3. Direct sysfs USB MTP/PTP/AFC fallback (catches phones missed by gvfs-mtp-volume-monitor)
    static const bool has_simple_mtpfs = (std::system("command -v simple-mtpfs >/dev/null 2>&1") == 0);
    static const bool has_jmtpfs = (std::system("command -v jmtpfs >/dev/null 2>&1") == 0);
    static const bool has_aft_mtp = (std::system("command -v aft-mtp-mount >/dev/null 2>&1") == 0);

    for (const auto& u : usb_cams) {
        if (baseline_usb_keys.count(u.state_key) || handled_usb_keys.count(u.state_key)) continue;
        if (any_gio_handled_this_poll || gvfs_already_has_camera_mount(u.key)) {
            handled_usb_keys.insert(u.state_key);
            continue;
        }
        // Skip if a gio volume already covers this exact unix device node
        bool covered_by_gio = false;
        for (const auto& v : gio_vols) {
            if (v.unix_device == u.dev_node) {
                covered_by_gio = true;
                break;
            }
        }
        if (covered_by_gio) continue;

        int& fails = usb_fail_counts[u.state_key];
        if (fails >= kMaxPhoneMountRetries) continue;

        // Check regular-user USB ACL before attempting mount (no sudo required when udev grants uaccess)
        if (::access(u.dev_node.c_str(), R_OK | W_OK) != 0) {
            ++fails;
            if (fails == 1 || debug) {
                std::fprintf(stderr,
                             "[kujira] USB phone/camera %s [%s] (%s) is not readable by current user "
                             "(check udev/libmtp rules; sudo is not required).\n",
                             u.dev_node.c_str(), u.vid_pid.c_str(), u.product.c_str());
                std::fflush(stderr);
            }
            continue;
        }

        bool mounted = false;
        std::string last_err;
        if (has_gio) {
            std::vector<std::string> uris;
            if (u.is_mtp) uris.push_back("mtp://[" + u.key + "]/");
            if (u.is_ptp) uris.push_back("gphoto2://[" + u.key + "]/");
            for (const auto& uri : uris) {
                PipeResult pr = run_pipe_command_status(
                    wrap_timeout("gio mount " + shell_quote(uri) + " 2>&1", 8));
                if (pr.exit_code == 0) {
                    mounted = true;
                    if (debug) {
                        std::fprintf(stderr, "[device-debug] sysfs gio mount OK: %s\n", uri.c_str());
                        std::fflush(stderr);
                    }
                    break;
                }
                if (!pr.output.empty()) last_err = pr.output;
            }
        }

        // Unprivileged FUSE fallback if GVFS MTP backend isn't installed/available
        if (!mounted && u.is_mtp && (has_simple_mtpfs || has_jmtpfs || has_aft_mtp)) {
            std::error_code fec;
            std::string safe_tag = u.key;
            std::replace(safe_tag.begin(), safe_tag.end(), ':', '_');
            std::replace(safe_tag.begin(), safe_tag.end(), ',', '_');
            fs::path mnt = kujira_fuse_mtp_root() / safe_tag;
            fs::create_directories(mnt, fec);
            if (!fec) {
                std::string fcmd;
                if (has_simple_mtpfs) {
                    fcmd = "simple-mtpfs " + shell_quote(mnt.string()) + " 2>&1";
                } else if (has_jmtpfs) {
                    fcmd = "jmtpfs " + shell_quote(mnt.string()) + " 2>&1";
                } else {
                    fcmd = "aft-mtp-mount " + shell_quote(mnt.string()) + " 2>&1";
                }
                PipeResult pr = run_pipe_command_status(wrap_timeout(fcmd, 8));
                if (pr.exit_code == 0) {
                    mounted = true;
                } else if (!pr.output.empty()) {
                    last_err = pr.output;
                }
            }
        }

        if (mounted) {
            handled_usb_keys.insert(u.state_key);
        } else {
            ++fails;
            if (fails == 1 || debug) {
                std::fprintf(stderr,
                             "[kujira] Auto-mount for USB phone/camera %s [%s] (%s) failed (try %d)%s%s\n",
                             u.key.c_str(), u.vid_pid.c_str(), u.product.c_str(), fails,
                             last_err.empty() ? "" : ": ", last_err.c_str());
                std::fflush(stderr);
            }
        }
    }
}

void set_device_debug_logging(bool enabled) {
    g_device_debug.store(enabled, std::memory_order_relaxed);
}

void set_video_debug_logging(bool enabled) {
    g_video_debug.store(enabled, std::memory_order_relaxed);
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

    // 2. GVFS MTP / PTP / AFC smartphone & camera mounts ($XDG_RUNTIME_DIR/gvfs, /run/user/$UID/gvfs, ~/.gvfs)
    for (const auto& gvfs_dir : collect_gvfs_mount_dirs()) {
        ec.clear();
        for (const auto& entry :
             fs::directory_iterator(gvfs_dir, fs::directory_options::skip_permission_denied, ec)) {
            std::error_code de_ec;
            if (!entry.is_directory(de_ec)) continue;
            std::string fname = entry.path().filename().string();
            if (fname.rfind("mtp:", 0) == 0 || fname.rfind("gphoto2:", 0) == 0 ||
                fname.rfind("afc:", 0) == 0) {
                std::error_code mec;
                fs::path canon = fs::weakly_canonical(entry.path(), mec);
                std::string key = mec ? entry.path().generic_string() : canon.generic_string();
                if (!seen_mounts.insert(key).second) continue;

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

    // 3. Unprivileged FUSE MTP mounts created by Kujira fallback ($XDG_RUNTIME_DIR/kujira-mtp/*)
    const fs::path fuse_root = kujira_fuse_mtp_root();
    ec.clear();
    if (fs::exists(fuse_root, ec) && fs::is_directory(fuse_root, ec)) {
        ec.clear();
        for (const auto& entry :
             fs::directory_iterator(fuse_root, fs::directory_options::skip_permission_denied, ec)) {
            std::error_code de_ec;
            if (!entry.is_directory(de_ec)) continue;
            std::error_code it_ec;
            auto it = fs::directory_iterator(
                entry.path(), fs::directory_options::skip_permission_denied, it_ec);
            if (it_ec || it == fs::directory_iterator()) continue; // Skip empty / unmounted dir
            if (!seen_mounts.insert(entry.path().generic_string()).second) continue;

            MediaDevice dev;
            dev.id = entry.path().generic_string();
            dev.kind = DeviceKind::UsbPhoneMtp;
            dev.name = device_display_name(dev);
            dev.mount_path = entry.path();
            dev.is_mtp = true;
            devices.push_back(std::move(dev));
        }
    }

    if (g_device_debug.load(std::memory_order_relaxed)) {
        static size_t prev_dev_count = static_cast<size_t>(-1);
        if (devices.size() != prev_dev_count) {
            prev_dev_count = devices.size();
            std::fprintf(stderr, "[device-debug] detected camera devices: %zu\n", devices.size());
            for (const auto& d : devices) {
                std::fprintf(stderr, "[device-debug]   dev: id=%s path=%s\n",
                             d.id.c_str(), d.mount_path.c_str());
            }
            std::fflush(stderr);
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
    fs::path desktop = app_dir / "kujira.desktop";
    // Remove legacy filename if present to avoid duplicate Open With entries
    fs::remove(app_dir / "kujira-image.desktop", ec);

    std::ofstream out(desktop, std::ios::trunc);
    if (!out) return false;

    out << "[Desktop Entry]\n"
        << "Version=1.0\n"
        << "Type=Application\n"
        << "Name=Kujira Image\n"
        << "GenericName=Photo Gallery & Comic Reader\n"
        << "Comment=A calm, offline photo gallery, comic reader and photo studio\n"
        << "TryExec=" << exe_buf << "\n"
        << "Exec=" << exe_buf << " %F\n"
        << "Icon=kujira\n"
        << "Terminal=false\n"
        << "StartupNotify=true\n"
        << "StartupWMClass=kujira\n"
        << "Categories=Graphics;Viewer;Photography;\n"
        << "MimeType=image/jpeg;image/jpg;image/pjpeg;image/png;image/x-png;image/webp;"
           "image/gif;image/bmp;image/x-bmp;image/x-ms-bmp;image/tiff;image/x-tga;"
           "image/x-targa;image/x-ico;image/vnd.microsoft.icon;image/x-portable-anymap;"
           "image/x-portable-bitmap;image/x-portable-graymap;image/x-portable-pixmap;"
           "image/qoi;application/vnd.comicbook+zip;application/x-cbz;application/zip;\n"
        << "Keywords=photos;gallery;comic;cbz;editor;\n";
    out.close();
    if (!out) return false;

    // Refresh desktop MIME caches so file managers immediately list Kujira in "Open With"
    run_pipe_command("update-desktop-database " + shell_quote(app_dir.string()) + " 2>/dev/null");
    run_pipe_command("(command -v kbuildsycoca6 >/dev/null 2>&1 && kbuildsycoca6) || "
                     "(command -v kbuildsycoca5 >/dev/null 2>&1 && kbuildsycoca5) 2>/dev/null");
    return true;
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
