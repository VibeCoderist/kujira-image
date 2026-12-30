#include "platform/Platform.hpp"
#include "platform/PlatformLinuxInternal.hpp"
#include "core/I18n.hpp"
#include "core/Strings.hpp"
#include "core/Types.hpp"
#include "portable-file-dialogs.h"

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_syswm.h>
#include <X11/extensions/XInput2.h>
#ifdef None
#undef None
#endif
#ifdef Status
#undef Status
#endif
#ifdef Success
#undef Success
#endif

#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <atomic>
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
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <unordered_set>

namespace kujira::platform {

namespace fs = std::filesystem;

namespace {

// Inside a strict snap, HOME points to the sandboxed $SNAP_USER_DATA directory,
// while SNAP_REAL_HOME holds the user's actual home directory (accessible via the
// 'home' plug for non-hidden directories such as ~/Pictures).
fs::path real_home_dir() {
    if (const char* h = std::getenv("SNAP_REAL_HOME"); h && *h) {
        return fs::path(h);
    }
    return home_dir();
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
        line = trim_whitespace(line);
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

// Only treat a mounted volume/partition as an auto-detected camera/SD import device
// if it contains a standard camera directory (DCIM, case-insensitive) with photos,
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

// Moves a file to the host desktop's real Trash via org.freedesktop.portal.Trash.TrashFile.
// Essential inside a strict Snap where $HOME is sandboxed and document-portal paths
// (/run/user/<uid>/doc/...) live on a FUSE mount. Returns true only when the portal
// confirmed the file was trashed (result == 1).
bool try_portal_trash_file(const fs::path& abs_path) {
    if (std::system("command -v python3 >/dev/null 2>&1") != 0) {
        return false;
    }

    static const char* kPortalTrashScript =
        "import ctypes, os, sys\n"
        "path = sys.argv[1] if len(sys.argv) > 1 else ''\n"
        "if not path:\n"
        "    sys.exit(1)\n"
        "fd = -1\n"
        "try:\n"
        "    fd = os.open(path, os.O_RDONLY | getattr(os, 'O_CLOEXEC', 0))\n"
        "    gio = ctypes.CDLL('libgio-2.0.so.0')\n"
        "    glib = ctypes.CDLL('libglib-2.0.so.0')\n"
        "    gobj = ctypes.CDLL('libgobject-2.0.so.0')\n"
        "    vp = ctypes.c_void_p\n"
        "    gio.g_bus_get_sync.argtypes = [ctypes.c_int, vp, vp]\n"
        "    gio.g_bus_get_sync.restype = vp\n"
        "    gio.g_unix_fd_list_new.argtypes = []\n"
        "    gio.g_unix_fd_list_new.restype = vp\n"
        "    gio.g_unix_fd_list_append.argtypes = [vp, ctypes.c_int, vp]\n"
        "    gio.g_unix_fd_list_append.restype = ctypes.c_int\n"
        "    gio.g_dbus_connection_call_with_unix_fd_list_sync.argtypes = [\n"
        "        vp, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p,\n"
        "        vp, vp, ctypes.c_int, ctypes.c_int, vp, vp, vp, vp]\n"
        "    gio.g_dbus_connection_call_with_unix_fd_list_sync.restype = vp\n"
        "    glib.g_variant_new_handle.argtypes = [ctypes.c_int32]\n"
        "    glib.g_variant_new_handle.restype = vp\n"
        "    glib.g_variant_new_tuple.argtypes = [ctypes.POINTER(vp), ctypes.c_size_t]\n"
        "    glib.g_variant_new_tuple.restype = vp\n"
        "    glib.g_variant_get_child_value.argtypes = [vp, ctypes.c_size_t]\n"
        "    glib.g_variant_get_child_value.restype = vp\n"
        "    glib.g_variant_get_uint32.argtypes = [vp]\n"
        "    glib.g_variant_get_uint32.restype = ctypes.c_uint32\n"
        "    glib.g_variant_unref.argtypes = [vp]\n"
        "    gobj.g_object_unref.argtypes = [vp]\n"
        "    conn = gio.g_bus_get_sync(2, None, None)\n"
        "    if not conn:\n"
        "        sys.exit(2)\n"
        "    fd_list = gio.g_unix_fd_list_new()\n"
        "    idx = gio.g_unix_fd_list_append(fd_list, fd, None)\n"
        "    os.close(fd)\n"
        "    fd = -1\n"
        "    if idx < 0:\n"
        "        gobj.g_object_unref(fd_list)\n"
        "        sys.exit(2)\n"
        "    tup = (vp * 1)(glib.g_variant_new_handle(idx))\n"
        "    params = glib.g_variant_new_tuple(tup, 1)\n"
        "    ret = gio.g_dbus_connection_call_with_unix_fd_list_sync(\n"
        "        conn, b'org.freedesktop.portal.Desktop', b'/org/freedesktop/portal/desktop',\n"
        "        b'org.freedesktop.portal.Trash', b'TrashFile', params, None, 0, 10000,\n"
        "        fd_list, None, None, None)\n"
        "    gobj.g_object_unref(fd_list)\n"
        "    if not ret:\n"
        "        sys.exit(2)\n"
        "    res_v = glib.g_variant_get_child_value(ret, 0)\n"
        "    ok = glib.g_variant_get_uint32(res_v)\n"
        "    glib.g_variant_unref(res_v)\n"
        "    glib.g_variant_unref(ret)\n"
        "    sys.exit(0 if ok == 1 else 1)\n"
        "except SystemExit:\n"
        "    raise\n"
        "except Exception:\n"
        "    sys.exit(2)\n"
        "finally:\n"
        "    if fd >= 0:\n"
        "        try:\n"
        "            os.close(fd)\n"
        "        except Exception:\n"
        "            pass\n";

    auto res = run_pipe_command_status(
        "python3 -c " + shell_quote(kPortalTrashScript) + " " + shell_quote(abs_path.string()) + " 2>/dev/null");
    return res.exit_code == 0;
}

std::optional<fs::path> pick_folder_dialog_blocking(const std::string& title, const fs::path& initial_dir) {
    std::error_code ec;
    const fs::path user_home = real_home_dir();
    std::string start = initial_dir.empty() ? user_home.string() : initial_dir.string();
    // Never pass a snap document-portal FUSE path (/run/user/<uid>/doc/...) back as
    // current_folder to the host file chooser, as host GTK/portal choosers can stall on it.
    const bool is_portal_doc =
        (start.rfind("/run/user/", 0) == 0 && start.find("/doc/") != std::string::npos);
    if (is_portal_doc || !fs::is_directory(fs::path(start), ec)) {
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

} // namespace

std::optional<fs::path> pick_folder_dialog(const std::string& title, const fs::path& initial_dir) {
    if (!SDL_WasInit(SDL_INIT_VIDEO)) {
        return pick_folder_dialog_blocking(title, initial_dir);
    }

    // Release any active pointer capture and keep SDL's event loop pumped on the main thread
    // while the out-of-process chooser runs, avoiding X11 pointer-grab and Wayland ping freezes.
    SDL_CaptureMouse(SDL_FALSE);

    std::atomic<bool> done{false};
    std::optional<fs::path> result;
    std::thread worker([&]() {
        result = pick_folder_dialog_blocking(title, initial_dir);
        done.store(true, std::memory_order_release);
    });

    bool saw_quit = false;
    while (!done.load(std::memory_order_acquire)) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                saw_quit = true;
            }
        }
        SDL_Delay(16);
    }
    worker.join();

    SDL_PumpEvents();
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) {
            saw_quit = true;
        }
    }
    if (saw_quit) {
        SDL_Event q{};
        q.type = SDL_QUIT;
        SDL_PushEvent(&q);
    }
    return result;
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

    // Inside a strict Snap sandbox, prefer org.freedesktop.portal.Trash.TrashFile so
    // files (including document-portal /run/user/<uid>/doc/... mounts) move cleanly into
    // the host desktop's real Trash instead of the sandboxed $SNAP_USER_DATA directory.
    const bool in_snap = (std::getenv("SNAP") != nullptr && *std::getenv("SNAP") != '\0');
    if (in_snap && try_portal_trash_file(abs_path)) {
        return true;
    }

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
        if (ec) {
            std::error_code cec;
            fs::remove_all(dest_file, cec);
            fs::remove(info_file, cec);
            return false;
        }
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

void set_device_debug_logging(bool enabled) {
    g_device_debug.store(enabled, std::memory_order_relaxed);
}

void set_video_debug_logging(bool enabled) {
    g_video_debug.store(enabled, std::memory_order_relaxed);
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
                prop = trim_whitespace(prop);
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

namespace {

struct Xi2ScrollTracker {
    bool initialized = false;
    bool active = false;
    int xi_opcode = -1;
    std::atomic<ScrollInputSource> current{ScrollInputSource::Unknown};
    std::unordered_map<int, ScrollInputSource> device_cache;

    // Dynamically resolved X11 / libXi symbols (no hard link dependency on -lXi).
    using XQueryExtensionFn = Bool(*)(Display*, const char*, int*, int*, int*);
    using XInternAtomFn = Atom(*)(Display*, const char*, Bool);
    using XFreeFn = int(*)(void*);
    using XGetEventDataFn = Bool(*)(Display*, XGenericEventCookie*);
    using XFreeEventDataFn = void(*)(Display*, XGenericEventCookie*);
    using XSyncFn = int(*)(Display*, Bool);
    using XSetErrorHandlerFn = XErrorHandler(*)(XErrorHandler);
    using XISelectEventsFn = int(*)(Display*, Window, XIEventMask*, int);
    using XIGetSelectedEventsFn = XIEventMask*(*)(Display*, Window, int*);
    using XIQueryDeviceFn = XIDeviceInfo*(*)(Display*, int, int*);
    using XIFreeDeviceInfoFn = void(*)(XIDeviceInfo*);
    using XIGetClientPointerFn = Bool(*)(Display*, Window, int*);
    using XIGetPropertyFn = int(*)(Display*, int, Atom, long, long, Bool, Atom,
                                   Atom*, int*, unsigned long*, unsigned long*, unsigned char**);

    XQueryExtensionFn pXQueryExtension = nullptr;
    XInternAtomFn pXInternAtom = nullptr;
    XFreeFn pXFree = nullptr;
    XGetEventDataFn pXGetEventData = nullptr;
    XFreeEventDataFn pXFreeEventData = nullptr;
    XSyncFn pXSync = nullptr;
    XSetErrorHandlerFn pXSetErrorHandler = nullptr;
    XISelectEventsFn pXISelectEvents = nullptr;
    XIGetSelectedEventsFn pXIGetSelectedEvents = nullptr;
    XIQueryDeviceFn pXIQueryDevice = nullptr;
    XIFreeDeviceInfoFn pXIFreeDeviceInfo = nullptr;
    XIGetClientPointerFn pXIGetClientPointer = nullptr;
    XIGetPropertyFn pXIGetProperty = nullptr;

    Atom atom_libinput_tap = 0;
    Atom atom_synaptics_tap = 0;

    bool has_prop(Display* dpy, int deviceid, Atom prop) const {
        if (!prop || !pXIGetProperty) return false;
        Atom actual_type = 0;
        int actual_fmt = 0;
        unsigned long nitems = 0;
        unsigned long bytes_after = 0;
        unsigned char* data = nullptr;
        int rc = pXIGetProperty(dpy, deviceid, prop, 0, 0, False, AnyPropertyType,
                                &actual_type, &actual_fmt, &nitems, &bytes_after, &data);
        if (data && pXFree) pXFree(data);
        return (rc == 0 && actual_type != 0);
    }

    ScrollInputSource classify(Display* dpy, int deviceid) {
        auto it = device_cache.find(deviceid);
        if (it != device_cache.end()) return it->second;

        ScrollInputSource res = ScrollInputSource::MouseWheel;
        if (has_prop(dpy, deviceid, atom_libinput_tap) ||
            has_prop(dpy, deviceid, atom_synaptics_tap)) {
            res = ScrollInputSource::Touchpad;
        } else if (pXIQueryDevice && pXIFreeDeviceInfo) {
            int n = 0;
            if (XIDeviceInfo* info = pXIQueryDevice(dpy, deviceid, &n)) {
                if (n > 0 && info[0].name) {
                    std::string low(info[0].name);
                    for (char& ch : low) {
                        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    }
                    if (low.find("touchpad") != std::string::npos ||
                        low.find("trackpad") != std::string::npos ||
                        low.find("synaptics") != std::string::npos ||
                        low.find("elan") != std::string::npos ||
                        low.find("alps") != std::string::npos ||
                        low.find("bcm5974") != std::string::npos) {
                        res = ScrollInputSource::Touchpad;
                    }
                }
                pXIFreeDeviceInfo(info);
            }
        }
        device_cache[deviceid] = res;
        return res;
    }
};

Xi2ScrollTracker& xi2_tracker() {
    static Xi2ScrollTracker t;
    return t;
}

} // namespace

void init_scroll_source_tracker(SDL_Window* window) {
    Xi2ScrollTracker& t = xi2_tracker();
    if (t.initialized || !window) return;
    t.initialized = true;

    SDL_SysWMinfo wm{};
    SDL_VERSION(&wm.version);
    if (!SDL_GetWindowWMInfo(window, &wm) || wm.subsystem != SDL_SYSWM_X11) {
        return;
    }

    void* x11 = dlopen("libX11.so.6", RTLD_LAZY);
    void* xi = dlopen("libXi.so.6", RTLD_LAZY);
    if (!x11 || !xi) return;

    t.pXQueryExtension = reinterpret_cast<Xi2ScrollTracker::XQueryExtensionFn>(
        dlsym(x11, "XQueryExtension"));
    t.pXInternAtom = reinterpret_cast<Xi2ScrollTracker::XInternAtomFn>(
        dlsym(x11, "XInternAtom"));
    t.pXFree = reinterpret_cast<Xi2ScrollTracker::XFreeFn>(dlsym(x11, "XFree"));
    t.pXGetEventData = reinterpret_cast<Xi2ScrollTracker::XGetEventDataFn>(
        dlsym(x11, "XGetEventData"));
    t.pXFreeEventData = reinterpret_cast<Xi2ScrollTracker::XFreeEventDataFn>(
        dlsym(x11, "XFreeEventData"));
    t.pXSync = reinterpret_cast<Xi2ScrollTracker::XSyncFn>(dlsym(x11, "XSync"));
    t.pXSetErrorHandler = reinterpret_cast<Xi2ScrollTracker::XSetErrorHandlerFn>(
        dlsym(x11, "XSetErrorHandler"));
    t.pXISelectEvents = reinterpret_cast<Xi2ScrollTracker::XISelectEventsFn>(
        dlsym(xi, "XISelectEvents"));
    t.pXIGetSelectedEvents = reinterpret_cast<Xi2ScrollTracker::XIGetSelectedEventsFn>(
        dlsym(xi, "XIGetSelectedEvents"));
    t.pXIQueryDevice = reinterpret_cast<Xi2ScrollTracker::XIQueryDeviceFn>(
        dlsym(xi, "XIQueryDevice"));
    t.pXIFreeDeviceInfo = reinterpret_cast<Xi2ScrollTracker::XIFreeDeviceInfoFn>(
        dlsym(xi, "XIFreeDeviceInfo"));
    t.pXIGetClientPointer = reinterpret_cast<Xi2ScrollTracker::XIGetClientPointerFn>(
        dlsym(xi, "XIGetClientPointer"));
    t.pXIGetProperty = reinterpret_cast<Xi2ScrollTracker::XIGetPropertyFn>(
        dlsym(xi, "XIGetProperty"));

    if (!t.pXQueryExtension || !t.pXInternAtom || !t.pXISelectEvents || !t.pXFree) {
        return;
    }

    Display* dpy = wm.info.x11.display;
    int first_ev = 0, first_err = 0;
    if (!t.pXQueryExtension(dpy, "XInputExtension", &t.xi_opcode, &first_ev, &first_err)) {
        return;
    }

    t.atom_libinput_tap = t.pXInternAtom(dpy, "libinput Tapping Enabled", True);
    t.atom_synaptics_tap = t.pXInternAtom(dpy, "Synaptics Tap Action", True);

    // Preserve SDL2's existing XInput2 mask on this window (e.g. XI_Touch*) by merging
    // XI_DeviceChangedMask into XIAllMasterDevices, and guard against X errors.
    static bool x_err_seen = false;
    x_err_seen = false;
    auto err_handler = [](Display*, XErrorEvent*) -> int {
        x_err_seen = true;
        return 0;
    };
    XErrorHandler prev_handler = t.pXSetErrorHandler ? t.pXSetErrorHandler(err_handler) : nullptr;

    std::vector<unsigned char> merged_mask(XIMaskLen(XI_LASTEVENT), 0);
    if (t.pXIGetSelectedEvents) {
        int num_masks = 0;
        if (XIEventMask* existing = t.pXIGetSelectedEvents(dpy, wm.info.x11.window, &num_masks)) {
            for (int i = 0; i < num_masks; ++i) {
                if (existing[i].deviceid == XIAllMasterDevices && existing[i].mask_len > 0 &&
                    existing[i].mask) {
                    if (static_cast<size_t>(existing[i].mask_len) > merged_mask.size()) {
                        merged_mask.resize(static_cast<size_t>(existing[i].mask_len), 0);
                    }
                    std::memcpy(merged_mask.data(), existing[i].mask,
                                static_cast<size_t>(existing[i].mask_len));
                    break;
                }
            }
            t.pXFree(existing);
        }
    }
    XISetMask(merged_mask.data(), XI_DeviceChanged);
    XISetMask(merged_mask.data(), XI_Motion);

    XIEventMask evmask{};
    evmask.deviceid = XIAllMasterDevices;
    evmask.mask_len = static_cast<int>(merged_mask.size());
    evmask.mask = merged_mask.data();

    t.pXISelectEvents(dpy, wm.info.x11.window, &evmask, 1);
    if (t.pXSync) t.pXSync(dpy, False);
    if (t.pXSetErrorHandler) t.pXSetErrorHandler(prev_handler);
    if (x_err_seen) return;

    SDL_EventState(SDL_SYSWMEVENT, SDL_ENABLE);
    t.active = true;

    // Seed initial scroll source: if a touchpad is present and no physical mouse slave exists,
    // default to Touchpad immediately; otherwise XI_Motion updates it on the very first move.
    if (t.pXIQueryDevice && t.pXIFreeDeviceInfo) {
        int n = 0;
        if (XIDeviceInfo* devs = t.pXIQueryDevice(dpy, XIAllDevices, &n)) {
            bool any_touchpad = false;
            bool any_mouse = false;
            for (int i = 0; i < n; ++i) {
                if (devs[i].use != XISlavePointer || !devs[i].enabled) continue;
                if (devs[i].name && std::strstr(devs[i].name, "XTEST")) continue;
                if (t.classify(dpy, devs[i].deviceid) == ScrollInputSource::Touchpad) {
                    any_touchpad = true;
                } else {
                    any_mouse = true;
                }
            }
            if (any_touchpad && !any_mouse) {
                t.current.store(ScrollInputSource::Touchpad, std::memory_order_relaxed);
            }
            t.pXIFreeDeviceInfo(devs);
        }
    }
}

void process_scroll_source_event(const SDL_Event& e) {
    Xi2ScrollTracker& t = xi2_tracker();
    if (!t.active || e.type != SDL_SYSWMEVENT || !e.syswm.msg) return;
    if (e.syswm.msg->subsystem != SDL_SYSWM_X11) return;

    XEvent xev = e.syswm.msg->msg.x11.event;
    if (xev.type != GenericEvent || xev.xcookie.extension != t.xi_opcode) return;

    Display* dpy = xev.xany.display;
    bool need_free = false;
    if (!xev.xcookie.data && t.pXGetEventData && dpy) {
        need_free = t.pXGetEventData(dpy, &xev.xcookie);
    }
    if (xev.xcookie.data && dpy) {
        if (xev.xcookie.evtype == XI_DeviceChanged) {
            const auto* dce = static_cast<const XIDeviceChangedEvent*>(xev.xcookie.data);
            t.current.store(t.classify(dpy, dce->sourceid), std::memory_order_relaxed);
        } else if (xev.xcookie.evtype == XI_Motion) {
            const auto* de = static_cast<const XIDeviceEvent*>(xev.xcookie.data);
            t.current.store(t.classify(dpy, de->sourceid), std::memory_order_relaxed);
        }
    }
    if (need_free && t.pXFreeEventData && dpy) {
        t.pXFreeEventData(dpy, &xev.xcookie);
    }
}

ScrollInputSource current_scroll_source() noexcept {
    return xi2_tracker().current.load(std::memory_order_relaxed);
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
