#include "platform/Platform.hpp"
#include "core/I18n.hpp"
#include "core/Types.hpp"
#include "core/Utf8.hpp"

#ifdef _WIN32

#include <windows.h>
#include <knownfolders.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <sys/stat.h>
#include <winhttp.h>

#include <SDL2/SDL.h>
#include <SDL2/SDL_syswm.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <string>

namespace kujira::platform {

namespace fs = std::filesystem;

namespace {

std::optional<fs::path> known_folder(REFKNOWNFOLDERID rfid) {
    PWSTR wpath = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(rfid, 0, nullptr, &wpath)) && wpath) {
        fs::path result(wpath);
        CoTaskMemFree(wpath);
        return result;
    }
    return std::nullopt;
}

std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), len);
    return out;
}

std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), len, nullptr, nullptr);
    return out;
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

// Only treat a removable drive letter as an auto-detected camera/SD import device
// if it contains a standard camera directory (DCIM) with photos, preventing general
// external HDDs / USB flash drives from falsely triggering camera import.
std::optional<fs::path> find_standard_camera_dir(const fs::path& drive) {
    std::error_code ec;
    fs::path dcim = drive / "DCIM";
    if (fs::is_directory(dcim, ec)) {
        return dcim;
    }
    return std::nullopt;
}

} // namespace

std::vector<fs::path> default_picture_dirs() {
    std::vector<fs::path> dirs;
    if (auto pics = known_folder(FOLDERID_Pictures)) {
        dirs.push_back(*pics);
    }
    if (auto saved = known_folder(FOLDERID_SavedPictures)) {
        std::error_code ec;
        if (fs::exists(*saved, ec) && (dirs.empty() || *saved != dirs.front())) {
            std::string saved_str = path_generic_utf8(*saved);
            std::string pics_str = dirs.empty() ? "" : path_generic_utf8(dirs.front());
            if (pics_str.empty() || saved_str.rfind(pics_str, 0) != 0) {
                dirs.push_back(*saved);
            }
        }
    }
    if (dirs.empty()) {
        if (auto profile = known_folder(FOLDERID_Profile)) {
            dirs.push_back(*profile / "Pictures");
        }
    }
    return dirs;
}

fs::path config_dir() {
    if (auto roaming = known_folder(FOLDERID_RoamingAppData)) {
        return *roaming / "KujiraImage";
    }
    return fs::current_path() / ".kujira_config";
}

fs::path cache_dir() {
    if (auto local = known_folder(FOLDERID_LocalAppData)) {
        return *local / "KujiraImage" / "cache";
    }
    return fs::current_path() / ".kujira_cache";
}

fs::path find_ui_font_path() {
    std::error_code ec;
    auto is_usable_font = [&ec](const fs::path& p) {
        ec.clear();
        if (!fs::is_regular_file(p, ec) || ec) return false;
        auto sz = fs::file_size(p, ec);
        return !ec && sz > 16384;
    };

    // 1. Prefer native Windows 10/11 system UI fonts (Segoe UI / Arial / Calibri)
    fs::path fonts_dir = "C:\\Windows\\Fonts";
    if (auto f = known_folder(FOLDERID_Fonts)) {
        fonts_dir = *f;
    }
    static const char* kPrimarySystem[] = {
        "segoeui.ttf",
        "arial.ttf",
        "calibri.ttf",
    };
    for (const char* name : kPrimarySystem) {
        fs::path p = fonts_dir / name;
        if (is_usable_font(p)) return p;
    }

    // 2. Bundled open-source fallback font next to kujira.exe (checked BEFORE Wine's built-in
    //    tahoma/marlett fonts so Wine always gets crisp Liberation Sans with full Nordic glyphs!)
    wchar_t exe_buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        fs::path exe_dir = fs::path(exe_buf).parent_path();
        static const char* kBundled[] = {
            "fonts\\LiberationSans-Regular.ttf",
            "fonts\\DejaVuSans.ttf",
            "..\\assets\\fonts\\LiberationSans-Regular.ttf",
        };
        for (const char* rel : kBundled) {
            fs::path p = exe_dir / rel;
            if (is_usable_font(p)) return p;
        }
    }

    // 3. Secondary Windows fonts (Tahoma / Verdana) or any .ttf/.otf in Windows Fonts folder
    static const char* kSecondarySystem[] = {
        "tahoma.ttf",
        "verdana.ttf",
        "LiberationSans-Regular.ttf",
        "DejaVuSans.ttf",
    };
    for (const char* name : kSecondarySystem) {
        fs::path p = fonts_dir / name;
        if (is_usable_font(p)) return p;
    }

    // 3. Any .ttf/.otf font inside Windows Fonts folder
    if (fs::is_directory(fonts_dir, ec)) {
        for (const auto& entry :
             fs::directory_iterator(fonts_dir, fs::directory_options::skip_permission_denied, ec)) {
            std::error_code eec;
            if (!entry.is_regular_file(eec)) continue;
            std::string ext = lower_extension(entry.path());
            if (ext == ".ttf" || ext == ".otf") {
                return entry.path();
            }
        }
    }

    // 4. Wine host fallback (Linux fonts mapped under Z:)
    static const char* kWineFallbacks[] = {
        "Z:\\usr\\share\\fonts\\truetype\\liberation\\LiberationSans-Regular.ttf",
        "Z:\\usr\\share\\fonts\\truetype\\dejavu\\DejaVuSans.ttf",
        "Z:\\usr\\share\\fonts\\truetype\\noto\\NotoSans-Regular.ttf",
    };
    for (const char* wf : kWineFallbacks) {
        fs::path p(wf);
        if (fs::exists(p, ec)) return p;
    }

    return {};
}

std::optional<fs::path> pick_folder_dialog(const std::string& title, const fs::path& initial_dir) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool com_inited = SUCCEEDED(hr);

    std::optional<fs::path> result;
    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL,
                                   IID_IFileOpenDialog, reinterpret_cast<void**>(&dialog)))) {
        DWORD opts = 0;
        dialog->GetOptions(&opts);
        dialog->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM);

        std::wstring wtitle = utf8_to_wide(title);
        if (!wtitle.empty()) dialog->SetTitle(wtitle.c_str());

        if (!initial_dir.empty()) {
            IShellItem* start_item = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(initial_dir.wstring().c_str(), nullptr,
                                                      IID_PPV_ARGS(&start_item)))) {
                dialog->SetFolder(start_item);
                start_item->Release();
            }
        }

        if (SUCCEEDED(dialog->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item)) && item) {
                PWSTR psz = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                    result = fs::path(psz);
                    CoTaskMemFree(psz);
                }
                item->Release();
            }
        }
        dialog->Release();
    }

    if (com_inited) {
        CoUninitialize();
    }
    return result;
}

int64_t file_mtime_seconds(const fs::path& path) {
    struct _stat64 st{};
    if (_wstat64(path.wstring().c_str(), &st) == 0) {
        return static_cast<int64_t>(st.st_mtime);
    }
    return 0;
}

bool move_to_trash(const fs::path& path) {
    std::wstring wpath = path.wstring();
    if (wpath.empty()) return false;
    // Double null-terminated string required by SHFileOperationW
    wpath.push_back(L'\0');

    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = wpath.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

bool reveal_in_file_manager(const fs::path& path) {
    std::wstring param = L"/select,\"" + path.wstring() + L"\"";
    HINSTANCE res = ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(res) > 32;
}

bool copy_image_to_clipboard(const fs::path& path) {
    std::wstring wpath = path.wstring();
    if (wpath.empty()) return false;

    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();

    // Put CF_HDROP so Explorer, Word, WhatsApp, Paint, and Email clients accept the pasted photo
    const size_t bytes = sizeof(DROPFILES) + (wpath.size() + 2) * sizeof(wchar_t);
    HGLOBAL hmem = GlobalAlloc(GHND, bytes);
    bool ok = false;
    if (hmem) {
        auto* df = static_cast<DROPFILES*>(GlobalLock(hmem));
        if (df) {
            df->pFiles = sizeof(DROPFILES);
            df->fWide = TRUE;
            auto* dst = reinterpret_cast<wchar_t*>(reinterpret_cast<uint8_t*>(df) + sizeof(DROPFILES));
            std::memcpy(dst, wpath.c_str(), wpath.size() * sizeof(wchar_t));
            dst[wpath.size()] = L'\0';
            dst[wpath.size() + 1] = L'\0';
            GlobalUnlock(hmem);
            ok = (SetClipboardData(CF_HDROP, hmem) != nullptr);
        }
        if (!ok) GlobalFree(hmem);
    }
    CloseClipboard();
    return ok;
}

bool print_image(const fs::path& path) {
    HINSTANCE res = ShellExecuteW(nullptr, L"print", path.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(res) > 32;
}

bool open_with_default_app(const fs::path& path) {
    HINSTANCE res = ShellExecuteW(nullptr, L"open", path.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(res) > 32;
}

bool open_url(const std::string& url) {
    if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) return false;
    std::wstring wurl = utf8_to_wide(url);
    HINSTANCE res = ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(res) > 32;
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
    HINTERNET hSession = WinHttpOpen(L"KujiraImage/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return std::nullopt;
    WinHttpSetTimeouts(hSession, 5000, 5000, 5000, 5000);

    HINTERNET hConnect = WinHttpConnect(hSession, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    std::string body;
    if (hConnect) {
        std::wstring wpath = utf8_to_wide("/repos/" + repo_slug + "/releases/latest");
        HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", wpath.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            WINHTTP_FLAG_SECURE);
        if (hReq) {
            LPCWSTR hdrs = L"Accept: application/vnd.github+json\r\n";
            if (WinHttpSendRequest(hReq, hdrs, static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0,
                                   0, 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                DWORD status_code = 0;
                DWORD sc_size = sizeof(status_code);
                if (WinHttpQueryHeaders(hReq,
                                        WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                        WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sc_size,
                                        WINHTTP_NO_HEADER_INDEX) &&
                    status_code == 200) {
                    DWORD avail = 0;
                    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0 &&
                           body.size() < 262144) {
                        std::string chunk(avail, '\0');
                        DWORD read_bytes = 0;
                        if (WinHttpReadData(hReq, chunk.data(), avail, &read_bytes) && read_bytes > 0) {
                            body.append(chunk.data(), read_bytes);
                        } else {
                            break;
                        }
                    }
                }
            }
            WinHttpCloseHandle(hReq);
        }
        WinHttpCloseHandle(hConnect);
    }
    WinHttpCloseHandle(hSession);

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

    std::error_code ec;
    if (!fs::is_regular_file(video_path, ec)) return false;
    fs::path abs_path = fs::absolute(video_path, ec);
    if (ec) abs_path = video_path;

    HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool com_owned = (com_hr == S_OK || com_hr == S_FALSE);
    if (FAILED(com_hr) && com_hr != RPC_E_CHANGED_MODE) {
        return false;
    }
    struct ComGuard {
        bool owned;
        ~ComGuard() {
            if (owned) CoUninitialize();
        }
    } com_guard{com_owned};

    IShellItemImageFactory* factory = nullptr;
    HRESULT hr = SHCreateItemFromParsingName(abs_path.wstring().c_str(), nullptr,
                                             IID_IShellItemImageFactory,
                                             reinterpret_cast<void**>(&factory));
    if (FAILED(hr) || !factory) return false;

    const int dim = std::clamp(max_dim, 64, 640);
    HBITMAP hbmp = nullptr;
    hr = factory->GetImage(SIZE{dim, dim}, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &hbmp);
    factory->Release();
    if (FAILED(hr) || !hbmp) return false;

    BITMAP bm{};
    bool ok = false;
    if (GetObjectW(hbmp, sizeof(bm), &bm) != 0 && bm.bmWidth > 0 && bm.bmHeight > 0) {
        const int w = bm.bmWidth;
        const int h = bm.bmHeight;
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h; // Top-down DIB
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        std::vector<uint8_t> bgra(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        HDC hdc = GetDC(nullptr);
        int lines = hdc ? GetDIBits(hdc, hbmp, 0, static_cast<UINT>(h), bgra.data(), &bmi, DIB_RGB_COLORS)
                        : 0;
        if (hdc) ReleaseDC(nullptr, hdc);

        if (lines == h) {
            out_w = w;
            out_h = h;
            out_rgba.resize(bgra.size());
            const size_t px_count = static_cast<size_t>(w) * static_cast<size_t>(h);
            for (size_t i = 0; i < px_count; ++i) {
                out_rgba[i * 4 + 0] = bgra[i * 4 + 2]; // R
                out_rgba[i * 4 + 1] = bgra[i * 4 + 1]; // G
                out_rgba[i * 4 + 2] = bgra[i * 4 + 0]; // B
                out_rgba[i * 4 + 3] = 255;             // Opaque video frame
            }
            ok = true;
        }
    }
    DeleteObject(hbmp);
    return ok;
}

std::string detect_system_language() {
    LANGID lid = GetUserDefaultUILanguage();
    switch (PRIMARYLANGID(lid)) {
        case LANG_NORWEGIAN: return "nb";
        case LANG_SWEDISH:   return "sv";
        case LANG_GERMAN:    return "de";
        case LANG_FRENCH:    return "fr";
        case LANG_SPANISH:   return "es";
        default:             return "en";
    }
}

bool set_desktop_wallpaper(const fs::path& path) {
    std::error_code ec;
    fs::path abs = fs::weakly_canonical(path, ec);
    if (ec) abs = path;
    if (!fs::is_regular_file(abs, ec)) return false;

    std::wstring wpath = abs.wstring();
    return SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0,
                                 const_cast<wchar_t*>(wpath.c_str()),
                                 SPIF_UPDATEINIFILE | SPIF_SENDCHANGE) != FALSE;
}

bool register_file_associations() {
    wchar_t exe_buf[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;
    const std::wstring exe(exe_buf, n);
    const std::wstring open_cmd = L"\"" + exe + L"\" \"%1\"";
    const std::wstring icon_loc = L"\"" + exe + L"\",0";

    auto set_reg_sz = [](const wchar_t* subkey, const wchar_t* value_name, const std::wstring& val) -> bool {
        HKEY hk = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, subkey, 0, nullptr, 0, KEY_WRITE, nullptr, &hk, nullptr) !=
            ERROR_SUCCESS) {
            return false;
        }
        DWORD bytes = static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t));
        LONG rc = RegSetValueExW(hk, value_name, 0, REG_SZ,
                                 reinterpret_cast<const BYTE*>(val.c_str()), bytes);
        RegCloseKey(hk);
        return rc == ERROR_SUCCESS;
    };

    bool ok = true;
    ok &= set_reg_sz(L"Software\\Classes\\KujiraImage.Photo", nullptr, L"Kujira Image Photo");
    ok &= set_reg_sz(L"Software\\Classes\\KujiraImage.Photo\\DefaultIcon", nullptr, icon_loc);
    ok &= set_reg_sz(L"Software\\Classes\\KujiraImage.Photo\\shell\\open\\command", nullptr, open_cmd);

    ok &= set_reg_sz(L"Software\\Classes\\Applications\\kujira.exe", L"FriendlyAppName", L"Kujira Image");
    ok &= set_reg_sz(L"Software\\Classes\\Applications\\kujira.exe\\DefaultIcon", nullptr, icon_loc);
    ok &= set_reg_sz(L"Software\\Classes\\Applications\\kujira.exe\\shell\\open\\command", nullptr, open_cmd);

    // Register Capabilities & RegisteredApplications so Windows Default Apps lists Kujira Image!
    ok &= set_reg_sz(L"Software\\KujiraImage\\Capabilities", L"ApplicationName", L"Kujira Image");
    ok &= set_reg_sz(L"Software\\KujiraImage\\Capabilities", L"ApplicationDescription",
                     L"Calm, fast photo gallery, comic reader, and photo editor.");
    ok &= set_reg_sz(L"Software\\RegisteredApplications", L"KujiraImage",
                     L"Software\\KujiraImage\\Capabilities");

    static const wchar_t* kExts[] = {L".jpg", L".jpeg", L".png", L".webp", L".bmp", L".gif", L".cbz"};
    for (const wchar_t* ext : kExts) {
        std::wstring owp = std::wstring(L"Software\\Classes\\") + ext + L"\\OpenWithProgids";
        set_reg_sz(owp.c_str(), L"KujiraImage.Photo", L"");
        set_reg_sz(L"Software\\KujiraImage\\Capabilities\\FileAssociations", ext, L"KujiraImage.Photo");
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}

std::vector<MediaDevice> detect_camera_devices() {
    std::vector<MediaDevice> devices;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1U << i))) continue;
        wchar_t root[4] = {static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0'};
        UINT dtype = GetDriveTypeW(root);
        if (dtype != DRIVE_REMOVABLE) continue;

        fs::path drive(root);
        std::error_code ec;
        if (!fs::exists(drive, ec)) continue;

        auto cam_dir = find_standard_camera_dir(drive);
        if (!cam_dir || !dir_has_any_media(*cam_dir, 3)) continue;
        fs::path scan_target = *cam_dir;

        wchar_t vol_name[MAX_PATH] = {};
        GetVolumeInformationW(root, vol_name, MAX_PATH, nullptr, nullptr, nullptr, nullptr, 0);
        std::string label = wide_to_utf8(vol_name);
        if (label.empty()) label = tr("device.camera_sd", "Camera / SD Card");
        label += " (" + std::string(1, static_cast<char>('A' + i)) + ":)";

        MediaDevice dev;
        dev.id = path_generic_utf8(drive);
        dev.name = std::move(label);
        dev.mount_path = scan_target;
        dev.is_mtp = false;
        dev.kind = DeviceKind::RemovableDrive;
        devices.push_back(std::move(dev));
    }

    // Also include native Windows Portable Devices (MTP/PTP digital cameras & phones!)
    auto wpd_devs = detect_wpd_devices();
    for (auto& wd : wpd_devs) {
        devices.push_back(std::move(wd));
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

void configure_frameless_window(SDL_Window* window) {
    if (!window) return;
    SDL_SysWMinfo wm{};
    SDL_VERSION(&wm.version);
    if (!SDL_GetWindowWMInfo(window, &wm) || wm.subsystem != SDL_SYSWM_WINDOWS) {
        return;
    }
    HWND hwnd = wm.info.win.window;
    if (!hwnd) return;

    // Enable standard taskbar minimize & system menu without adding a titlebar or subclassing WNDPROC
    // (avoids Wine WS_POPUP / WM_NCLBUTTONDBLCLK re-entrancy freezes while keeping native taskbar actions).
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    style |= (WS_MINIMIZEBOX | WS_SYSMENU);
    SetWindowLongPtrW(hwnd, GWL_STYLE, style);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    // Ensure Win32 WM_TOUCH multi-touch registration is active after borderless style updates.
    using RegisterTouchWindowFn = BOOL(WINAPI*)(HWND, ULONG);
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        auto reg_touch = reinterpret_cast<RegisterTouchWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "RegisterTouchWindow")));
        if (reg_touch) {
            constexpr ULONG kTwfFineTouch = 0x00000001;
            constexpr ULONG kTwfWantPalm = 0x00000002;
            reg_touch(hwnd, kTwfFineTouch | kTwfWantPalm);
        }
    }
}

bool is_ctrl_pressed() {
    return ((SDL_GetModState() & KMOD_CTRL) != 0) || ((GetKeyState(VK_CONTROL) & 0x8000) != 0);
}

void init_scroll_source_tracker(SDL_Window* /*window*/) {}
void process_scroll_source_event(const SDL_Event& /*e*/) {}
ScrollInputSource current_scroll_source() noexcept { return ScrollInputSource::Unknown; }

void set_device_debug_logging(bool /*enabled*/) {}
void set_video_debug_logging(bool /*enabled*/) {}

} // namespace kujira::platform

#endif
