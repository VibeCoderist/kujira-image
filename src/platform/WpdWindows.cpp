#include "platform/Platform.hpp"
#include "core/NaturalSort.hpp"
#include "core/Types.hpp"
#include "core/Version.hpp"

#ifdef _WIN32

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#if defined(_MSC_VER) && defined(__has_include) && \
    __has_include(<portabledeviceapi.h>) && __has_include(<portabledevice.h>)
#include <portabledevice.h>
#include <portabledeviceapi.h>
#else
// MinGW-w64 variants differ: some omit portabledeviceapi.h & portabledevice.h entirely and
// others ship the headers without the GUID symbols (portabledeviceguids). Use the exact
// Windows SDK COM vtables, CLSIDs, IIDs, and PROPERTYKEYs verified against Microsoft's Win32
// metadata so every MinGW build is self-contained.
#define KUJIRA_WPD_FALLBACK_DECLS 1
#include <portabledevicetypes.h>
#include <propidl.h>
#include <propkeydef.h>

#ifndef WPD_DEVICE_OBJECT_ID
#define WPD_DEVICE_OBJECT_ID L"DEVICE"
#endif

struct IPortableDeviceContent;
struct IPortableDeviceCapabilities;
struct IPortableDeviceEventCallback;
struct IPortableDeviceProperties;
struct IPortableDeviceResources;
struct IEnumPortableDeviceObjectIDs;

struct IEnumPortableDeviceObjectIDs : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Next(ULONG cObjects, LPWSTR* pObjIDs, ULONG* pcFetched) = 0;
    virtual HRESULT STDMETHODCALLTYPE Skip(ULONG cObjects) = 0;
    virtual HRESULT STDMETHODCALLTYPE Reset() = 0;
    virtual HRESULT STDMETHODCALLTYPE Clone(IEnumPortableDeviceObjectIDs** ppEnum) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
};

struct IPortableDeviceProperties : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetSupportedProperties(LPCWSTR pszObjectID,
                                                             IPortableDeviceKeyCollection** ppKeys) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyAttributes(LPCWSTR pszObjectID,
                                                            REFPROPERTYKEY Key,
                                                            IPortableDeviceValues** ppAttributes) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetValues(LPCWSTR pszObjectID,
                                                IPortableDeviceKeyCollection* pKeys,
                                                IPortableDeviceValues** ppValues) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetValues(LPCWSTR pszObjectID,
                                                IPortableDeviceValues* pValues,
                                                IPortableDeviceValues** ppResults) = 0;
    virtual HRESULT STDMETHODCALLTYPE Delete(LPCWSTR pszObjectID,
                                             IPortableDeviceKeyCollection* pKeys) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
};

struct IPortableDeviceResources : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetSupportedResources(LPCWSTR pszObjectID,
                                                            IPortableDeviceKeyCollection** ppKeys) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResourceAttributes(LPCWSTR pszObjectID,
                                                            REFPROPERTYKEY Key,
                                                            IPortableDeviceValues** ppResourceAttributes) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetStream(LPCWSTR pszObjectID,
                                                REFPROPERTYKEY Key,
                                                DWORD dwMode,
                                                DWORD* pdwOptimalBufferSize,
                                                IStream** ppStream) = 0;
    virtual HRESULT STDMETHODCALLTYPE Delete(LPCWSTR pszObjectID,
                                             IPortableDeviceKeyCollection* pKeys) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateResource(IPortableDeviceValues* pResourceAttributes,
                                                     IStream** ppData,
                                                     DWORD* pdwOptimalWriteBufferSize,
                                                     LPWSTR* ppszCookie) = 0;
};

struct IPortableDeviceContent : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE EnumObjects(DWORD dwFlags,
                                                  LPCWSTR pszParentObjectID,
                                                  IPortableDeviceValues* pFilter,
                                                  IEnumPortableDeviceObjectIDs** ppEnum) = 0;
    virtual HRESULT STDMETHODCALLTYPE Properties(IPortableDeviceProperties** ppProperties) = 0;
    virtual HRESULT STDMETHODCALLTYPE Transfer(IPortableDeviceResources** ppResources) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateObjectWithPropertiesOnly(IPortableDeviceValues* pValues,
                                                                     LPWSTR* ppszObjectID) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateObjectWithPropertiesAndData(IPortableDeviceValues* pValues,
                                                                        IStream** ppData,
                                                                        DWORD* pdwOptimalWriteBufferSize,
                                                                        LPWSTR* ppszCookie) = 0;
    virtual HRESULT STDMETHODCALLTYPE Delete(DWORD dwOptions,
                                             IPortableDevicePropVariantCollection* pObjectIDs,
                                             IPortableDevicePropVariantCollection** ppResults) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetObjectIDsFromPersistentUniqueIDs(
        IPortableDevicePropVariantCollection* pPersistentUniqueIDs,
        IPortableDevicePropVariantCollection** ppObjectIDs) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE Move(IPortableDevicePropVariantCollection* pObjectIDs,
                                           LPCWSTR pszDestinationFolderObjectID,
                                           IPortableDevicePropVariantCollection** ppResults) = 0;
    virtual HRESULT STDMETHODCALLTYPE Copy(IPortableDevicePropVariantCollection* pObjectIDs,
                                           LPCWSTR pszDestinationFolderObjectID,
                                           IPortableDevicePropVariantCollection** ppResults) = 0;
};

struct IPortableDevice : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Open(LPCWSTR pszPnPDeviceID,
                                           IPortableDeviceValues* pClientInfo) = 0;
    virtual HRESULT STDMETHODCALLTYPE SendCommand(DWORD dwFlags,
                                                  IPortableDeviceValues* pParameters,
                                                  IPortableDeviceValues** ppResults) = 0;
    virtual HRESULT STDMETHODCALLTYPE Content(IPortableDeviceContent** ppContent) = 0;
    virtual HRESULT STDMETHODCALLTYPE Capabilities(IPortableDeviceCapabilities** ppCapabilities) = 0;
    virtual HRESULT STDMETHODCALLTYPE Cancel() = 0;
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
    virtual HRESULT STDMETHODCALLTYPE Advise(DWORD dwFlags,
                                             IPortableDeviceEventCallback* pCallback,
                                             IPortableDeviceValues* pParameters,
                                             LPWSTR* ppszCookie) = 0;
    virtual HRESULT STDMETHODCALLTYPE Unadvise(LPCWSTR pszCookie) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPnPDeviceID(LPWSTR* ppszPnPDeviceID) = 0;
};

struct IPortableDeviceManager : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetDevices(LPWSTR* pPnPDeviceIDs, DWORD* pcPnPDeviceIDs) = 0;
    virtual HRESULT STDMETHODCALLTYPE RefreshDeviceList() = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFriendlyName(LPCWSTR pszPnPDeviceID,
                                                            WCHAR* pDeviceFriendlyName,
                                                            DWORD* pcchDeviceFriendlyName) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceDescription(LPCWSTR pszPnPDeviceID,
                                                           WCHAR* pDeviceDescription,
                                                           DWORD* pcchDeviceDescription) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceManufacturer(LPCWSTR pszPnPDeviceID,
                                                            WCHAR* pDeviceManufacturer,
                                                            DWORD* pcchDeviceManufacturer) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceProperty(LPCWSTR pszPnPDeviceID,
                                                        LPCWSTR pszDevicePropertyName,
                                                        BYTE* pData,
                                                        DWORD* pcbData,
                                                        DWORD* pdwType) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPrivateDevices(LPWSTR* pPnPDeviceIDs,
                                                        DWORD* pcPnPDeviceIDs) = 0;
};

static const CLSID kujira_CLSID_PortableDeviceManager = {
    0x0af10cec, 0x2ecd, 0x4b92, {0x95, 0x81, 0x34, 0xf6, 0xae, 0x06, 0x37, 0xf3}};
static const IID kujira_IID_IPortableDeviceManager = {
    0xa1567595, 0x4c2f, 0x4574, {0xa6, 0xfa, 0xec, 0xef, 0x91, 0x7b, 0x9a, 0x40}};
static const CLSID kujira_CLSID_PortableDeviceFTM = {
    0xf7c0039a, 0x4762, 0x488a, {0xb4, 0xb3, 0x76, 0x0e, 0xf9, 0xa1, 0xba, 0x9b}};
static const IID kujira_IID_IPortableDevice = {
    0x625e2df8, 0x6392, 0x4cf0, {0x9a, 0xd1, 0x3c, 0xfa, 0x5f, 0x17, 0x77, 0x5c}};
static const CLSID kujira_CLSID_PortableDeviceKeyCollection = {
    0xde2d022d, 0x2480, 0x43be, {0x97, 0xf0, 0xd1, 0xfa, 0x2c, 0xf9, 0x8f, 0x4f}};

static const GUID kujira_WPD_CONTENT_TYPE_FOLDER = {
    0x27e2e392, 0xa111, 0x48e0, {0xab, 0x0c, 0xe1, 0x77, 0x05, 0xa0, 0x5f, 0x85}};
static const GUID kujira_WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT = {
    0x99ed0160, 0x17ff, 0x4c44, {0x9d, 0x98, 0x1d, 0x7a, 0x6f, 0x94, 0x19, 0x21}};

static const PROPERTYKEY kujira_WPD_CLIENT_NAME = {
    {0x204d9f0c, 0x2292, 0x4080, {0x9f, 0x42, 0x40, 0x66, 0x4e, 0x70, 0xf8, 0x59}}, 2};
static const PROPERTYKEY kujira_WPD_CLIENT_MAJOR_VERSION = {
    {0x204d9f0c, 0x2292, 0x4080, {0x9f, 0x42, 0x40, 0x66, 0x4e, 0x70, 0xf8, 0x59}}, 3};
static const PROPERTYKEY kujira_WPD_CLIENT_MINOR_VERSION = {
    {0x204d9f0c, 0x2292, 0x4080, {0x9f, 0x42, 0x40, 0x66, 0x4e, 0x70, 0xf8, 0x59}}, 4};
static const PROPERTYKEY kujira_WPD_CLIENT_REVISION = {
    {0x204d9f0c, 0x2292, 0x4080, {0x9f, 0x42, 0x40, 0x66, 0x4e, 0x70, 0xf8, 0x59}}, 5};
static const PROPERTYKEY kujira_WPD_CLIENT_SECURITY_QUALITY_OF_SERVICE = {
    {0x204d9f0c, 0x2292, 0x4080, {0x9f, 0x42, 0x40, 0x66, 0x4e, 0x70, 0xf8, 0x59}}, 8};

static const PROPERTYKEY kujira_WPD_OBJECT_NAME = {
    {0xef6b490d, 0x5cd8, 0x437a, {0xaf, 0xfc, 0xda, 0x8b, 0x60, 0xee, 0x4a, 0x3c}}, 4};
static const PROPERTYKEY kujira_WPD_OBJECT_CONTENT_TYPE = {
    {0xef6b490d, 0x5cd8, 0x437a, {0xaf, 0xfc, 0xda, 0x8b, 0x60, 0xee, 0x4a, 0x3c}}, 7};
static const PROPERTYKEY kujira_WPD_OBJECT_SIZE = {
    {0xef6b490d, 0x5cd8, 0x437a, {0xaf, 0xfc, 0xda, 0x8b, 0x60, 0xee, 0x4a, 0x3c}}, 11};
static const PROPERTYKEY kujira_WPD_OBJECT_ORIGINAL_FILE_NAME = {
    {0xef6b490d, 0x5cd8, 0x437a, {0xaf, 0xfc, 0xda, 0x8b, 0x60, 0xee, 0x4a, 0x3c}}, 12};
static const PROPERTYKEY kujira_WPD_OBJECT_DATE_CREATED = {
    {0xef6b490d, 0x5cd8, 0x437a, {0xaf, 0xfc, 0xda, 0x8b, 0x60, 0xee, 0x4a, 0x3c}}, 18};
static const PROPERTYKEY kujira_WPD_OBJECT_DATE_MODIFIED = {
    {0xef6b490d, 0x5cd8, 0x437a, {0xaf, 0xfc, 0xda, 0x8b, 0x60, 0xee, 0x4a, 0x3c}}, 19};

static const PROPERTYKEY kujira_WPD_RESOURCE_DEFAULT = {
    {0xe81e79be, 0x34f0, 0x41bf, {0xb5, 0x3f, 0xf1, 0xa0, 0x6a, 0xe8, 0x78, 0x42}}, 0};
static const PROPERTYKEY kujira_WPD_RESOURCE_THUMBNAIL = {
    {0xc7c407ba, 0x98fa, 0x46b5, {0x99, 0x60, 0x23, 0xfe, 0xc1, 0x24, 0xcf, 0xde}}, 0};
#endif

#ifdef KUJIRA_WPD_FALLBACK_DECLS
// Internal copies retain internal linkage, so they never clash with the extern
// declarations that some MinGW headers (e.g. MSYS2's portabledevicetypes.h) add.
#define CLSID_PortableDeviceManager kujira_CLSID_PortableDeviceManager
#define IID_IPortableDeviceManager kujira_IID_IPortableDeviceManager
#define CLSID_PortableDeviceFTM kujira_CLSID_PortableDeviceFTM
#define IID_IPortableDevice kujira_IID_IPortableDevice
#define CLSID_PortableDeviceKeyCollection kujira_CLSID_PortableDeviceKeyCollection
#define WPD_CONTENT_TYPE_FOLDER kujira_WPD_CONTENT_TYPE_FOLDER
#define WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT kujira_WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT
#define WPD_CLIENT_NAME kujira_WPD_CLIENT_NAME
#define WPD_CLIENT_MAJOR_VERSION kujira_WPD_CLIENT_MAJOR_VERSION
#define WPD_CLIENT_MINOR_VERSION kujira_WPD_CLIENT_MINOR_VERSION
#define WPD_CLIENT_REVISION kujira_WPD_CLIENT_REVISION
#define WPD_CLIENT_SECURITY_QUALITY_OF_SERVICE kujira_WPD_CLIENT_SECURITY_QUALITY_OF_SERVICE
#define WPD_OBJECT_NAME kujira_WPD_OBJECT_NAME
#define WPD_OBJECT_CONTENT_TYPE kujira_WPD_OBJECT_CONTENT_TYPE
#define WPD_OBJECT_SIZE kujira_WPD_OBJECT_SIZE
#define WPD_OBJECT_ORIGINAL_FILE_NAME kujira_WPD_OBJECT_ORIGINAL_FILE_NAME
#define WPD_OBJECT_DATE_CREATED kujira_WPD_OBJECT_DATE_CREATED
#define WPD_OBJECT_DATE_MODIFIED kujira_WPD_OBJECT_DATE_MODIFIED
#define WPD_RESOURCE_DEFAULT kujira_WPD_RESOURCE_DEFAULT
#define WPD_RESOURCE_THUMBNAIL kujira_WPD_RESOURCE_THUMBNAIL
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace kujira::platform {

namespace {

std::wstring utf8_to_wide_wpd(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), len);
    return out;
}

std::string wide_to_utf8_wpd(const wchar_t* w) {
    if (!w || !*w) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::string lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

struct ScopedCom {
    bool inited = false;
    ScopedCom() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        inited = SUCCEEDED(hr);
    }
    ~ScopedCom() {
        if (inited) CoUninitialize();
    }
};

IPortableDeviceValues* create_client_info() {
    IPortableDeviceValues* info = nullptr;
    if (FAILED(CoCreateInstance(CLSID_PortableDeviceValues, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IPortableDeviceValues, reinterpret_cast<void**>(&info)))) {
        return nullptr;
    }
    info->SetStringValue(WPD_CLIENT_NAME, L"Kujira Image");
    info->SetUnsignedIntegerValue(WPD_CLIENT_MAJOR_VERSION, static_cast<ULONG>(kVersionMajor));
    info->SetUnsignedIntegerValue(WPD_CLIENT_MINOR_VERSION, static_cast<ULONG>(kVersionMinor));
    info->SetUnsignedIntegerValue(WPD_CLIENT_REVISION, static_cast<ULONG>(kVersionPatch));
    info->SetUnsignedIntegerValue(WPD_CLIENT_SECURITY_QUALITY_OF_SERVICE, SECURITY_IMPERSONATION);
    return info;
}

IPortableDevice* open_wpd_device(const std::string& device_id) {
    IPortableDevice* dev = nullptr;
    if (FAILED(CoCreateInstance(CLSID_PortableDeviceFTM, nullptr, CLSCTX_INPROC_SERVER,
                                IID_IPortableDevice, reinterpret_cast<void**>(&dev)))) {
        return nullptr;
    }
    IPortableDeviceValues* info = create_client_info();
    std::wstring wid = utf8_to_wide_wpd(device_id);
    HRESULT hr = dev->Open(wid.c_str(), info);
    if (info) info->Release();
    if (FAILED(hr)) {
        dev->Release();
        return nullptr;
    }
    return dev;
}

int64_t ole_date_to_epoch(DATE d) {
    SYSTEMTIME st{};
    if (!VariantTimeToSystemTime(d, &st)) return 0;
    std::tm tm_val{};
    tm_val.tm_year = st.wYear - 1900;
    tm_val.tm_mon = st.wMonth - 1;
    tm_val.tm_mday = st.wDay;
    tm_val.tm_hour = st.wHour;
    tm_val.tm_min = st.wMinute;
    tm_val.tm_sec = st.wSecond;
    tm_val.tm_isdst = -1;
    std::time_t t = std::mktime(&tm_val);
    return t > 0 ? static_cast<int64_t>(t) : 0;
}

struct WpdChildMeta {
    std::wstring id;
    std::string name;
    bool is_folder = false;
    uint64_t size = 0;
    int64_t date = 0;
};

std::vector<WpdChildMeta> list_wpd_children(IPortableDeviceContent* content,
                                            IPortableDeviceProperties* props,
                                            const wchar_t* parent_id,
                                            const std::atomic<bool>* cancel_flag) {
    std::vector<WpdChildMeta> out;
    IEnumPortableDeviceObjectIDs* enum_ids = nullptr;
    if (FAILED(content->EnumObjects(0, parent_id, nullptr, &enum_ids)) || !enum_ids) {
        return out;
    }

    IPortableDeviceKeyCollection* keys = nullptr;
    CoCreateInstance(CLSID_PortableDeviceKeyCollection, nullptr, CLSCTX_INPROC_SERVER,
                     IID_IPortableDeviceKeyCollection, reinterpret_cast<void**>(&keys));
    if (keys) {
        keys->Add(WPD_OBJECT_NAME);
        keys->Add(WPD_OBJECT_ORIGINAL_FILE_NAME);
        keys->Add(WPD_OBJECT_CONTENT_TYPE);
        keys->Add(WPD_OBJECT_SIZE);
        keys->Add(WPD_OBJECT_DATE_CREATED);
        keys->Add(WPD_OBJECT_DATE_MODIFIED);
    }

    constexpr ULONG kBatch = 32;
    PWSTR ids[kBatch]{};
    ULONG fetched = 0;
    while (SUCCEEDED(enum_ids->Next(kBatch, ids, &fetched)) && fetched > 0) {
        for (ULONG i = 0; i < fetched; ++i) {
            if (!cancel_flag || !cancel_flag->load(std::memory_order_acquire)) {
                IPortableDeviceValues* vals = nullptr;
                if (keys && SUCCEEDED(props->GetValues(ids[i], keys, &vals)) && vals) {
                    WpdChildMeta m;
                    m.id = ids[i];

                    PWSTR fname = nullptr;
                    if (SUCCEEDED(vals->GetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME, &fname)) && fname) {
                        m.name = wide_to_utf8_wpd(fname);
                        CoTaskMemFree(fname);
                    }
                    if (m.name.empty()) {
                        PWSTR oname = nullptr;
                        if (SUCCEEDED(vals->GetStringValue(WPD_OBJECT_NAME, &oname)) && oname) {
                            m.name = wide_to_utf8_wpd(oname);
                            CoTaskMemFree(oname);
                        }
                    }

                    GUID ctype{};
                    if (SUCCEEDED(vals->GetGuidValue(WPD_OBJECT_CONTENT_TYPE, &ctype))) {
                        m.is_folder = (IsEqualGUID(ctype, WPD_CONTENT_TYPE_FOLDER) ||
                                       IsEqualGUID(ctype, WPD_CONTENT_TYPE_FUNCTIONAL_OBJECT));
                    }

                    ULONGLONG sz = 0;
                    if (SUCCEEDED(vals->GetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE, &sz))) {
                        m.size = static_cast<uint64_t>(sz);
                    }

                    PROPVARIANT pv;
                    PropVariantInit(&pv);
                    if (SUCCEEDED(vals->GetValue(WPD_OBJECT_DATE_CREATED, &pv)) && pv.vt == VT_DATE) {
                        m.date = ole_date_to_epoch(pv.date);
                    }
                    PropVariantClear(&pv);
                    if (m.date == 0) {
                        PropVariantInit(&pv);
                        if (SUCCEEDED(vals->GetValue(WPD_OBJECT_DATE_MODIFIED, &pv)) && pv.vt == VT_DATE) {
                            m.date = ole_date_to_epoch(pv.date);
                        }
                        PropVariantClear(&pv);
                    }

                    out.push_back(std::move(m));
                    vals->Release();
                }
            }
            CoTaskMemFree(ids[i]);
            ids[i] = nullptr;
        }
        if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) break;
    }

    if (keys) keys->Release();
    enum_ids->Release();
    return out;
}

bool read_wpd_resource_to_buffer(IPortableDeviceResources* resources,
                                 const wchar_t* object_id,
                                 const PROPERTYKEY& resource_key,
                                 std::vector<uint8_t>& out_bytes) {
    out_bytes.clear();
    IStream* stream = nullptr;
    DWORD opt_buf = 0;
    if (FAILED(resources->GetStream(object_id, resource_key, STGM_READ, &opt_buf, &stream)) || !stream) {
        return false;
    }

    const DWORD chunk = std::clamp<DWORD>(opt_buf, 16384, 262144);
    std::vector<uint8_t> tmp(chunk);
    ULONG bytes_read = 0;
    while (SUCCEEDED(stream->Read(tmp.data(), chunk, &bytes_read)) && bytes_read > 0) {
        out_bytes.insert(out_bytes.end(), tmp.begin(), tmp.begin() + bytes_read);
        if (out_bytes.size() > 64 * 1024 * 1024) break;
    }
    stream->Release();
    return !out_bytes.empty();
}

} // namespace

std::vector<MediaDevice> detect_wpd_devices() {
    static std::atomic<bool> wpd_unavailable{false};
    std::vector<MediaDevice> devices;
    if (wpd_unavailable.load(std::memory_order_acquire)) {
        return devices;
    }

    // Check registry before CoCreateInstance so Wine / stripped Windows without WPD
    // never emit "err:ole:com_get_class_object class {0af10cec-...} not registered" on startup.
    {
        HKEY hk = nullptr;
        if (RegOpenKeyExW(HKEY_CLASSES_ROOT,
                          L"CLSID\\{0AF10CEC-2ECD-4B92-9581-34F6AE0637F3}",
                          0, KEY_READ, &hk) != ERROR_SUCCESS) {
            wpd_unavailable.store(true, std::memory_order_release);
            return devices;
        }
        RegCloseKey(hk);
    }

    ScopedCom com;

    IPortableDeviceManager* mgr = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_PortableDeviceManager, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IPortableDeviceManager, reinterpret_cast<void**>(&mgr));
    if (FAILED(hr) || !mgr) {
        // Under Wine or Windows without WPD, stop polling WPD so COM errors are never spammed
        if (hr == REGDB_E_CLASSNOTREG || hr == CLASS_E_CLASSNOTAVAILABLE || hr == E_NOINTERFACE) {
            wpd_unavailable.store(true, std::memory_order_release);
        }
        return devices;
    }

    DWORD count = 0;
    if (SUCCEEDED(mgr->GetDevices(nullptr, &count)) && count > 0) {
        std::vector<PWSTR> pnp_ids(count, nullptr);
        if (SUCCEEDED(mgr->GetDevices(pnp_ids.data(), &count))) {
            for (DWORD i = 0; i < count; ++i) {
                if (!pnp_ids[i]) continue;
                std::string dev_id = wide_to_utf8_wpd(pnp_ids[i]);

                // Skip regular drive-letter mass-storage volumes (already detected cleanly by drive loop)
                std::string low_id = lower_ascii(dev_id);
                bool looks_like_volume = (low_id.find("storage#volume") != std::string::npos);

                if (!looks_like_volume) {
                    DWORD name_len = 0;
                    std::string friendly;
                    if (SUCCEEDED(mgr->GetDeviceFriendlyName(pnp_ids[i], nullptr, &name_len)) &&
                        name_len > 0) {
                        std::wstring wname(name_len, L'\0');
                        if (SUCCEEDED(mgr->GetDeviceFriendlyName(pnp_ids[i], wname.data(), &name_len))) {
                            friendly = wide_to_utf8_wpd(wname.c_str());
                        }
                    }

                    MediaDevice md;
                    md.id = "wpd://" + dev_id;
                    md.wpd_device_id = dev_id;
                    md.name = friendly;
                    md.is_mtp = true;
                    md.kind = friendly.empty() ? DeviceKind::UsbCameraPtp : DeviceKind::RemovableDrive;
                    devices.push_back(std::move(md));
                }

                CoTaskMemFree(pnp_ids[i]);
            }
        }
    }

    mgr->Release();
    return devices;
}

std::vector<WpdObjectInfo> enumerate_wpd_camera_images(
    const std::string& device_id,
    const std::function<void(int found, const std::string& folder)>& on_progress,
    const std::atomic<bool>* cancel_flag,
    const std::function<void(std::vector<WpdObjectInfo>&&)>& on_batch) {
    ScopedCom com;
    std::vector<WpdObjectInfo> all;

    IPortableDevice* dev = open_wpd_device(device_id);
    if (!dev) return all;

    IPortableDeviceContent* content = nullptr;
    IPortableDeviceProperties* props = nullptr;
    if (FAILED(dev->Content(&content)) || !content || FAILED(content->Properties(&props)) || !props) {
        if (content) content->Release();
        dev->Release();
        return all;
    }

    // Locate DCIM/Camera or DCIM inside each storage object (just like Android/digital cameras)
    struct FolderNode {
        std::wstring id;
        std::string name;
        int depth = 0;
    };
    std::vector<FolderNode> camera_roots;

    auto top_storages = list_wpd_children(content, props, WPD_DEVICE_OBJECT_ID, cancel_flag);
    for (const auto& st : top_storages) {
        if (!st.is_folder) continue;
        auto lvl1 = list_wpd_children(content, props, st.id.c_str(), cancel_flag);
        for (const auto& f1 : lvl1) {
            if (!f1.is_folder) continue;
            if (lower_ascii(f1.name) == "dcim") {
                auto lvl2 = list_wpd_children(content, props, f1.id.c_str(), cancel_flag);
                bool found_cam = false;
                for (const auto& f2 : lvl2) {
                    if (f2.is_folder && lower_ascii(f2.name) == "camera") {
                        camera_roots.push_back(FolderNode{f2.id, f2.name, 0});
                        found_cam = true;
                        break;
                    }
                }
                if (!found_cam) {
                    camera_roots.push_back(FolderNode{f1.id, f1.name, 0});
                }
            }
        }
    }

    // Fallback: if camera exposes photos directly at storage root without DCIM
    if (camera_roots.empty()) {
        for (const auto& st : top_storages) {
            if (st.is_folder) camera_roots.push_back(FolderNode{st.id, st.name, 0});
        }
    }

    std::vector<FolderNode> stack(camera_roots.rbegin(), camera_roots.rend());
    std::vector<WpdObjectInfo> pending_batch;
    bool sent_first = false;

    auto flush = [&]() {
        if (pending_batch.empty()) return;
        if (on_batch) {
            auto copy = pending_batch;
            on_batch(std::move(copy));
        }
        pending_batch.clear();
    };

    while (!stack.empty()) {
        if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) break;
        auto cur = std::move(stack.back());
        stack.pop_back();

        if (on_progress) on_progress(static_cast<int>(all.size()), cur.name);

        auto children = list_wpd_children(content, props, cur.id.c_str(), cancel_flag);

        std::vector<FolderNode> subdirs;
        std::vector<WpdChildMeta> imgs;
        for (auto& ch : children) {
            if (ch.is_folder) {
                if (cur.depth < 2 && lower_ascii(ch.name) != "thumbnails") {
                    subdirs.push_back(FolderNode{std::move(ch.id), std::move(ch.name), cur.depth + 1});
                }
            } else if (is_supported_image_name(ch.name)) {
                imgs.push_back(std::move(ch));
            }
        }

        // Visit newest camera roll subfolder first (e.g. 102CANON > 100CANON)
        std::sort(subdirs.begin(), subdirs.end(), [](const FolderNode& a, const FolderNode& b) {
            return natural_less(a.name, b.name);
        });
        for (auto& sd : subdirs) stack.push_back(std::move(sd));

        // Stream newest photos first!
        std::sort(imgs.begin(), imgs.end(), [](const WpdChildMeta& a, const WpdChildMeta& b) {
            if (a.date != b.date) return a.date > b.date;
            return natural_compare(b.name, a.name) < 0;
        });

        for (auto& im : imgs) {
            if (cancel_flag && cancel_flag->load(std::memory_order_acquire)) break;
            WpdObjectInfo info;
            info.object_id = wide_to_utf8_wpd(im.id.c_str());
            info.filename = std::move(im.name);
            info.file_size = im.size;
            info.date_taken = im.date;
            all.push_back(info);
            pending_batch.push_back(std::move(info));

            size_t thresh = sent_first ? 32 : 3;
            if (pending_batch.size() >= thresh) {
                sent_first = true;
                flush();
                if (on_progress) on_progress(static_cast<int>(all.size()), cur.name);
            }
        }
    }

    flush();
    props->Release();
    content->Release();
    dev->Release();
    return all;
}

bool read_wpd_thumbnail(const std::string& device_id,
                        const std::string& object_id,
                        std::vector<uint8_t>& out_bytes) {
    ScopedCom com;
    IPortableDevice* dev = open_wpd_device(device_id);
    if (!dev) return false;

    IPortableDeviceContent* content = nullptr;
    IPortableDeviceResources* resources = nullptr;
    bool ok = false;
    if (SUCCEEDED(dev->Content(&content)) && content &&
        SUCCEEDED(content->Transfer(&resources)) && resources) {
        std::wstring oid = utf8_to_wide_wpd(object_id);
        // Prefer embedded camera thumbnail (instant!), fall back to full photo stream
        ok = read_wpd_resource_to_buffer(resources, oid.c_str(), WPD_RESOURCE_THUMBNAIL, out_bytes);
        if (!ok) {
            ok = read_wpd_resource_to_buffer(resources, oid.c_str(), WPD_RESOURCE_DEFAULT, out_bytes);
        }
    }
    if (resources) resources->Release();
    if (content) content->Release();
    dev->Release();
    return ok;
}

bool copy_wpd_object_to_file(const std::string& device_id,
                             const std::string& object_id,
                             const std::filesystem::path& dest_path) {
    ScopedCom com;
    IPortableDevice* dev = open_wpd_device(device_id);
    if (!dev) return false;

    IPortableDeviceContent* content = nullptr;
    IPortableDeviceResources* resources = nullptr;
    IStream* stream = nullptr;
    bool ok = false;

    if (SUCCEEDED(dev->Content(&content)) && content &&
        SUCCEEDED(content->Transfer(&resources)) && resources) {
        std::wstring oid = utf8_to_wide_wpd(object_id);
        DWORD opt_buf = 0;
        if (SUCCEEDED(resources->GetStream(oid.c_str(), WPD_RESOURCE_DEFAULT, STGM_READ,
                                           &opt_buf, &stream)) &&
            stream) {
            std::ofstream out(dest_path, std::ios::binary | std::ios::trunc);
            if (out) {
                const DWORD chunk = std::clamp<DWORD>(opt_buf, 32768, 262144);
                std::vector<uint8_t> buf(chunk);
                ULONG got = 0;
                ok = true;
                while (SUCCEEDED(stream->Read(buf.data(), chunk, &got)) && got > 0) {
                    out.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(got));
                    if (!out) {
                        ok = false;
                        break;
                    }
                }
            }
            stream->Release();
        }
    }

    if (resources) resources->Release();
    if (content) content->Release();
    dev->Release();
    return ok;
}

} // namespace kujira::platform

#endif
