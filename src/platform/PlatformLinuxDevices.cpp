#include "platform/Platform.hpp"
#include "platform/PlatformLinuxInternal.hpp"
#include "core/I18n.hpp"
#include "core/Strings.hpp"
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
        std::string t = trim_whitespace(line);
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
            std::string tl = ascii_lower(t);
            if (tl.find("mtp") != std::string::npos || tl.find("gphoto2") != std::string::npos ||
                tl.find("afc") != std::string::npos) {
                type_is_camera = true;
            }
            continue;
        }
        const std::string ar_prefix = "activation_root=";
        if (t.rfind(ar_prefix, 0) == 0) {
            std::string uri = trim_whitespace(t.substr(ar_prefix.size()));
            if (is_camera_gio_uri(uri)) {
                cur.activation_root = std::move(uri);
            }
            continue;
        }
        const std::string ud_prefix = "unix-device:";
        if (t.rfind(ud_prefix, 0) == 0) {
            std::string dev = trim_whitespace(t.substr(ud_prefix.size()));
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
    return trim_whitespace(line);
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

        std::string vendor = ascii_lower(read_sysfs_small_file(entry.path() / "idVendor"));
        std::string pid = ascii_lower(read_sysfs_small_file(entry.path() / "idProduct"));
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

            std::string cls = ascii_lower(read_sysfs_small_file(sub.path() / "bInterfaceClass"));
            std::string subcls =
                ascii_lower(read_sysfs_small_file(sub.path() / "bInterfaceSubClass"));
            std::string proto =
                ascii_lower(read_sysfs_small_file(sub.path() / "bInterfaceProtocol"));
            std::string ifname = ascii_lower(read_sysfs_small_file(sub.path() / "interface"));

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

} // namespace kujira::platform
