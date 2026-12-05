/* stub.c - gsetup installer stub (GUI + silent install / uninstall).
 *
 * The same executable is:
 *   - the installer for a packaged folder (when it carries a GSU footer), and
 *   - the uninstaller (a copy truncated to the stub image, named uninstall.exe).
 *
 * MIT License, see LICENSE.  Windows built-in APIs only.
 */
#define _CRT_SECURE_NO_WARNINGS
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include "gsetup.h"
#include "util.h"
#include "compress.h"
#include "resource.h"

#include <commctrl.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <objbase.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "uuid.lib")

#define WM_GSU_PROGRESS (WM_APP + 1)
#define WM_GSU_DONE     (WM_APP + 2)
#define GSU_MAX_ENTRIES 4000000u

typedef struct AppMeta {
    wchar_t name[256];
    wchar_t version[64];
    wchar_t publisher[256];
    wchar_t appid[256];
    wchar_t descr[1024];
    wchar_t dirname[128];
    wchar_t launch[512];
    wchar_t icon[512];
    BOOL    allUsers;
    BOOL    desktopDefault;
} AppMeta;

typedef struct Package {
    wchar_t selfPath[GSU_MAX_PATH];
    HANDLE  hSelf;
    GsuFooter footer;
    char   *metaBlob;
    size_t  metaLen;
    uint8_t *index;
    size_t   indexLen;
    const uint8_t **filePtrs;
    const GsuBlockEntry *blocksBase;
    uint32_t fileCount;
    uint32_t blockCount;
    AppMeta  app;
} Package;

typedef struct Args {
    BOOL silent;
    BOOL uninstall;
    BOOL nolaunch;
    BOOL suppress;
    BOOL allUsers;
    BOOL allUsersSet;
    BOOL desktop;
    BOOL desktopSet;
    wchar_t dir[GSU_MAX_PATH];
    wchar_t logPath[GSU_MAX_PATH];
} Args;

typedef struct InstallCtx {
    Package *pkg;
    BOOL     uninstall;
    wchar_t  destDir[GSU_MAX_PATH];
    BOOL     desktopShortcut;
    BOOL     allUsers;
    HANDLE   hLog;
    volatile LONG cancel;
    uint64_t totalBytes;
    uint64_t doneBytes;
    int      errCode;
    wchar_t  errMsg[1024];
    void   (*progress)(void *user, int pct, const wchar_t *status);
    void    *progressUser;
} InstallCtx;

typedef struct Ui {
    HWND hwnd;
    int  page;
    BOOL uninstall;
    BOOL busy;
    HANDLE thread;
    InstallCtx ctx;
    wchar_t destDir[GSU_MAX_PATH];
    wchar_t installDir[GSU_MAX_PATH];
    wchar_t launchTarget[GSU_MAX_PATH];
    BOOL desktop;
    BOOL runApp;
    HFONT titleFont;
} Ui;

static HINSTANCE g_hInst;
static Package   g_pkg;
static Args      g_args;
static AppMeta   g_meta; /* used in uninstall mode (from gsetup.meta) */
static HANDLE    g_hLog = INVALID_HANDLE_VALUE;
static BOOL      g_uninstallMode;
static wchar_t   g_installDir[GSU_MAX_PATH];
static Ui        g_ui;
static CRITICAL_SECTION g_cs;
static wchar_t   g_status[512];

/* ------------------------------------------------------------------ */
/* generic helpers                                                    */
/* ------------------------------------------------------------------ */

static void set_error(InstallCtx *ctx, int code, const wchar_t *fmt, ...)
{
    va_list ap;
    wchar_t msg[1024];
    if (!ctx || ctx->errCode) {
        return;
    }
    va_start(ap, fmt);
    _vsnwprintf_s(msg, 1024, _TRUNCATE, fmt, ap);
    va_end(ap);
    ctx->errCode = code;
    wcsncpy_s(ctx->errMsg, 1024, msg, _TRUNCATE);
    gsu_log_line(ctx->hLog, L"ERROR: %ls", msg);
}

static void set_error_win32(InstallCtx *ctx, int code, const wchar_t *what, DWORD err)
{
    wchar_t detail[512];
    gsu_format_win_error(err, detail, 512);
    set_error(ctx, code, L"%ls\r\n%ls", what, detail);
}

static void show_error(const wchar_t *title, const wchar_t *msg)
{
    if (g_args.suppress || g_args.silent) {
        return;
    }
    MessageBoxW(NULL, msg, title, MB_OK | MB_ICONERROR);
}

static void trim_w(wchar_t *s)
{
    size_t n;
    wchar_t *p;
    if (!s) {
        return;
    }
    p = s;
    while (*p == L' ' || *p == L'\t') {
        p++;
    }
    if (p != s) {
        memmove(s, p, (wcslen(p) + 1) * sizeof(wchar_t));
    }
    n = wcslen(s);
    while (n > 0 && (s[n - 1] == L' ' || s[n - 1] == L'\t')) {
        s[--n] = 0;
    }
}

static BOOL rel_name_is_safe(const wchar_t *rel)
{
    wchar_t tmp[GSU_MAX_PATH];
    wchar_t *p, *next = NULL;
    if (!rel || !*rel) {
        return FALSE;
    }
    if (rel[0] == L'\\' || rel[0] == L'/') {
        return FALSE;
    }
    if (rel[0] && rel[1] == L':') {
        return FALSE;
    }
    if (wcslen(rel) >= GSU_MAX_PATH) {
        return FALSE;
    }
    wcsncpy_s(tmp, GSU_MAX_PATH, rel, _TRUNCATE);
    {
        wchar_t *q;
        for (q = tmp; *q; q++) {
            if (*q == L'/' || *q == L'\\') {
                *q = L'\\';
            }
        }
    }
    p = wcstok_s(tmp, L"\\", &next);
    while (p) {
        const wchar_t *bad = L"<>:\"|?*";
        if (!wcscmp(p, L".") || !wcscmp(p, L"..")) {
            return FALSE;
        }
        if (wcspbrk(p, bad)) {
            return FALSE;
        }
        p = wcstok_s(NULL, L"\\", &next);
    }
    return TRUE;
}

static void safe_file_name(const wchar_t *in, wchar_t *out, size_t cch)
{
    size_t i, j = 0;
    if (cch == 0) {
        return;
    }
    for (i = 0; in[i] && j + 1 < cch; i++) {
        wchar_t c = in[i];
        if (wcschr(L"<>:\"/\\|?*", c) || c < 32) {
            c = L'_';
        }
        out[j++] = c;
    }
    while (j > 0 && (out[j - 1] == L' ' || out[j - 1] == L'.')) {
        j--;
    }
    out[j] = 0;
    if (j == 0) {
        wcsncpy_s(out, cch, L"Application", _TRUNCATE);
    }
}

static BOOL is_process_elevated(void)
{
    HANDLE token = NULL;
    TOKEN_ELEVATION elev;
    DWORD ret = 0;
    BOOL result = FALSE;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        memset(&elev, 0, sizeof(elev));
        if (GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &ret)) {
            result = elev.TokenIsElevated ? TRUE : FALSE;
        }
        CloseHandle(token);
    }
    return result;
}

static BOOL relaunch_elevated(int *childExitCode)
{
    wchar_t self[GSU_MAX_PATH];
    SHELLEXECUTEINFOW sei;
    wchar_t *argsCopy;
    const wchar_t *args;
    if (childExitCode) {
        *childExitCode = 1;
    }
    if (!gsu_get_self_path(self, GSU_MAX_PATH)) {
        return FALSE;
    }
    args = PathGetArgsW(GetCommandLineW());
    argsCopy = wcsdup_alloc(args ? args : L"");
    memset(&sei, 0, sizeof(sei));
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = self;
    sei.lpParameters = argsCopy;
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        gsu_free(argsCopy);
        return FALSE;
    }
    gsu_free(argsCopy);
    if (sei.hProcess) {
        DWORD code = 1;
        DWORD wr = WaitForSingleObject(sei.hProcess, 5 * 60 * 1000);
        if (wr == WAIT_TIMEOUT) {
            /* never hang a scripted install forever (e.g. nobody can answer a UAC prompt) */
            TerminateProcess(sei.hProcess, 1);
            code = 1;
        } else if (GetExitCodeProcess(sei.hProcess, &code) && childExitCode) {
            *childExitCode = (int)code;
        }
        if (childExitCode && wr == WAIT_TIMEOUT) {
            *childExitCode = 1;
        }
        CloseHandle(sei.hProcess);
    }
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* command line                                                       */
/* ------------------------------------------------------------------ */

static void parse_args(void)
{
    int argc = 0;
    wchar_t **argv;
    int i;
    memset(&g_args, 0, sizeof(g_args));
    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        return;
    }
    for (i = 1; i < argc; i++) {
        wchar_t *a = argv[i];
        const wchar_t *p = a;
        if (a[0] != L'/' && a[0] != L'-') {
            continue;
        }
        p++;
        if (!_wcsicmp(p, L"S") || !_wcsicmp(p, L"SILENT") || !_wcsicmp(p, L"VERYSILENT")) {
            g_args.silent = TRUE;
        } else if (!_wcsicmp(p, L"SUPPRESSMSGBOXES")) {
            g_args.suppress = TRUE;
        } else if (!_wcsicmp(p, L"UNINSTALL")) {
            g_args.uninstall = TRUE;
        } else if (!_wcsicmp(p, L"NOLAUNCH")) {
            g_args.nolaunch = TRUE;
        } else if (!_wcsicmp(p, L"ALLUSERS")) {
            g_args.allUsers = TRUE;
            g_args.allUsersSet = TRUE;
        } else if (!_wcsicmp(p, L"CURRENTUSER")) {
            g_args.allUsers = FALSE;
            g_args.allUsersSet = TRUE;
        } else if (!_wcsicmp(p, L"DESKTOP")) {
            g_args.desktop = TRUE;
            g_args.desktopSet = TRUE;
        } else if (!_wcsicmp(p, L"NODESKTOP")) {
            g_args.desktop = FALSE;
            g_args.desktopSet = TRUE;
        } else if (!_wcsnicmp(p, L"DIR=", 4)) {
            wcsncpy_s(g_args.dir, GSU_MAX_PATH, p + 4, _TRUNCATE);
        } else if (!_wcsicmp(p, L"DIR") && i + 1 < argc) {
            wcsncpy_s(g_args.dir, GSU_MAX_PATH, argv[++i], _TRUNCATE);
        } else if (!_wcsnicmp(p, L"LOG=", 4)) {
            wcsncpy_s(g_args.logPath, GSU_MAX_PATH, p + 4, _TRUNCATE);
        } else if (!_wcsicmp(p, L"LOG") && i + 1 < argc) {
            wcsncpy_s(g_args.logPath, GSU_MAX_PATH, argv[++i], _TRUNCATE);
        }
    }
    LocalFree(argv);
    if (g_args.dir[0]) {
        if (g_args.dir[0] == L'"' && g_args.dir[wcslen(g_args.dir) - 1] == L'"') {
            wchar_t tmp[GSU_MAX_PATH];
            wcsncpy_s(tmp, GSU_MAX_PATH, g_args.dir + 1, _TRUNCATE);
            if (*tmp) {
                tmp[wcslen(tmp) - 1] = 0;
            }
            wcsncpy_s(g_args.dir, GSU_MAX_PATH, tmp, _TRUNCATE);
        }
    }
}

/* ------------------------------------------------------------------ */
/* package access                                                     */
/* ------------------------------------------------------------------ */

static BOOL read_self(const Package *p, uint64_t off, void *buf, DWORD size)
{
    LARGE_INTEGER li;
    DWORD got = 0;
    li.QuadPart = (LONGLONG)off;
    if (!SetFilePointerEx(p->hSelf, li, NULL, FILE_BEGIN)) {
        return FALSE;
    }
    if (!ReadFile(p->hSelf, buf, size, &got, NULL)) {
        return FALSE;
    }
    return got == size;
}

static BOOL meta_get_raw(const Package *p, const char *key, char *out, size_t outCap)
{
    size_t klen = strlen(key);
    size_t pos = 0;
    while (p && p->metaBlob && pos < p->metaLen) {
        const char *line = p->metaBlob + pos;
        const char *nl = (const char *)memchr(line, '\n', p->metaLen - pos);
        size_t llen = nl ? (size_t)(nl - line) : p->metaLen - pos;
        if (llen > klen && !memcmp(line, key, klen) && line[klen] == '=') {
            size_t vlen = llen - klen - 1;
            if (vlen >= outCap) {
                vlen = outCap - 1;
            }
            memcpy(out, line + klen + 1, vlen);
            out[vlen] = 0;
            return TRUE;
        }
        pos += nl ? llen + 1 : llen;
    }
    return FALSE;
}

static const uint8_t *entry_at(const Package *p, uint32_t i, uint32_t *nameLen)
{
    if (!p || i >= p->fileCount) {
        return NULL;
    }
    {
        const GsuFileEntry *fe = (const GsuFileEntry *)p->filePtrs[i];
        if (nameLen) {
            *nameLen = fe->nameLen;
        }
        return p->filePtrs[i];
    }
}

static BOOL package_open(Package *p, wchar_t *err, size_t errCch)
{
    int64_t size;
    GsuFooter f;
    GsuIndexHeader ih;
    size_t pos;
    uint32_t i;
    uint32_t crc;

    memset(p, 0, sizeof(*p));
    p->hSelf = INVALID_HANDLE_VALUE;
    if (!gsu_get_self_path(p->selfPath, GSU_MAX_PATH)) {
        swprintf_s(err, errCch, L"Cannot determine the installer path.");
        return FALSE;
    }
    p->hSelf = CreateFileW(p->selfPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (p->hSelf == INVALID_HANDLE_VALUE) {
        swprintf_s(err, errCch, L"Cannot open the installer file (error %lu).", (unsigned long)GetLastError());
        return FALSE;
    }
    size = gsu_file_size(p->selfPath);
    if (size < (int64_t)sizeof(GsuFooter)) {
        swprintf_s(err, errCch, L"This is not a gsetup installer.");
        return FALSE;
    }
    if (!read_self(p, (uint64_t)size - sizeof(f), &f, sizeof(f))) {
        swprintf_s(err, errCch, L"Failed to read the installer footer.");
        return FALSE;
    }
    if (memcmp(f.magic, GSU_FOOTER_MAGIC, GSU_FOOTER_MAGIC_LEN) != 0) {
        swprintf_s(err, errCch, L"This is not a gsetup installer (footer marker missing).");
        return FALSE;
    }
    if (f.formatVersion != GSU_FORMAT_VERSION) {
        swprintf_s(err, errCch, L"Unsupported installer format version %u.", (unsigned)f.formatVersion);
        return FALSE;
    }
    if (f.fileSize != (uint64_t)size) {
        swprintf_s(err, errCch, L"Installer size mismatch (file truncated or modified).");
        return FALSE;
    }
    if (f.metaOffset + f.metaSize > (uint64_t)size || f.indexOffset + f.indexSize > (uint64_t)size ||
        f.dataOffset > f.indexOffset || f.indexOffset > f.fileSize ||
        f.metaOffset < sizeof(GsuFooter)) {
        swprintf_s(err, errCch, L"Installer is corrupt (offset out of range).");
        return FALSE;
    }
    p->footer = f;
    p->metaBlob = (char *)gsu_alloc((size_t)f.metaSize + 1);
    if (!read_self(p, f.metaOffset, p->metaBlob, (DWORD)f.metaSize)) {
        swprintf_s(err, errCch, L"Failed to read installer metadata.");
        return FALSE;
    }
    p->metaBlob[f.metaSize] = 0;
    p->metaLen = (size_t)f.metaSize;
    p->index = (uint8_t *)gsu_alloc((size_t)f.indexSize + 1);
    if (!read_self(p, f.indexOffset, p->index, (DWORD)f.indexSize)) {
        swprintf_s(err, errCch, L"Failed to read the installer index.");
        return FALSE;
    }
    p->indexLen = (size_t)f.indexSize;
    crc = gsu_crc32(p->metaBlob, p->metaLen, 0);
    crc = gsu_crc32(p->index, p->indexLen, crc);
    if (crc != f.crc32) {
        swprintf_s(err, errCch, L"Installer checksum failed (data is corrupt).");
        return FALSE;
    }
    if (p->indexLen < sizeof(GsuIndexHeader)) {
        swprintf_s(err, errCch, L"Installer index is corrupt.");
        return FALSE;
    }
    memcpy(&ih, p->index, sizeof(ih));
    if (ih.magic != GSU_INDEX_MAGIC || ih.fileCount > GSU_MAX_ENTRIES ||
        ih.blockCount > GSU_MAX_ENTRIES) {
        swprintf_s(err, errCch, L"Installer index is corrupt (bad header).");
        return FALSE;
    }
    p->fileCount = ih.fileCount;
    p->blockCount = ih.blockCount;
    p->filePtrs = (const uint8_t **)gsu_alloc((size_t)ih.fileCount * sizeof(uint8_t *) + 1);
    pos = sizeof(GsuIndexHeader);
    for (i = 0; i < ih.fileCount; i++) {
        GsuFileEntry fe;
        if (pos + sizeof(fe) > p->indexLen) {
            swprintf_s(err, errCch, L"Installer index is corrupt (entry out of range).");
            return FALSE;
        }
        memcpy(&fe, p->index + pos, sizeof(fe));
        p->filePtrs[i] = p->index + pos;
        pos += sizeof(fe);
        if (pos + fe.nameLen > p->indexLen) {
            swprintf_s(err, errCch, L"Installer index is corrupt (name out of range).");
            return FALSE;
        }
        pos += fe.nameLen;
        if (fe.nameLen == 0 || fe.firstBlock + fe.blockCount > ih.blockCount) {
            swprintf_s(err, errCch, L"Installer index is corrupt (bad file record).");
            return FALSE;
        }
    }
    if (pos + (size_t)ih.blockCount * sizeof(GsuBlockEntry) > p->indexLen) {
        swprintf_s(err, errCch, L"Installer index is corrupt (block table out of range).");
        return FALSE;
    }
    p->blocksBase = (const GsuBlockEntry *)(p->index + pos);
    {
        uint64_t dataSize = p->footer.indexOffset - p->footer.dataOffset;
        for (i = 0; i < ih.blockCount; i++) {
            const GsuBlockEntry *be = &p->blocksBase[i];
            if (be->origSize == 0 || be->origSize > 512u * 1024u * 1024u ||
                be->storedSize > be->origSize + 128u * 1024u * 1024u ||
                be->dataOffset > dataSize || (uint64_t)be->storedSize > dataSize - be->dataOffset ||
                (be->algo != GSU_ALGO_STORE && be->algo != GSU_ALGO_MSZIP &&
                 be->algo != GSU_ALGO_XPRESS_HUFF && be->algo != GSU_ALGO_DEFLATE)) {
                swprintf_s(err, errCch, L"Installer index is corrupt (bad data block).");
                return FALSE;
            }
        }
    }
    /* metadata */
    {
        char tmp[2048];
        wchar_t *w;
        memset(&p->app, 0, sizeof(p->app));
        if (meta_get_raw(p, GSU_META_APP_NAME, tmp, sizeof(tmp))) {
            w = gsu_utf8_to_w(tmp);
            if (w) {
                wcsncpy_s(p->app.name, 256, w, _TRUNCATE);
                gsu_free(w);
            }
        }
        if (!p->app.name[0]) {
            wcsncpy_s(p->app.name, 256, L"Application", _TRUNCATE);
        }
        if (meta_get_raw(p, GSU_META_APP_VERSION, tmp, sizeof(tmp))) {
            w = gsu_utf8_to_w(tmp);
            if (w) {
                wcsncpy_s(p->app.version, 64, w, _TRUNCATE);
                gsu_free(w);
            }
        }
        if (meta_get_raw(p, GSU_META_APP_PUBLISHER, tmp, sizeof(tmp))) {
            w = gsu_utf8_to_w(tmp);
            if (w) {
                wcsncpy_s(p->app.publisher, 256, w, _TRUNCATE);
                gsu_free(w);
            }
        }
        if (meta_get_raw(p, GSU_META_APP_ID, tmp, sizeof(tmp))) {
            w = gsu_utf8_to_w(tmp);
            if (w) {
                wcsncpy_s(p->app.appid, 256, w, _TRUNCATE);
                gsu_free(w);
            }
        }
        if (meta_get_raw(p, GSU_META_APP_DESCR, tmp, sizeof(tmp))) {
            w = gsu_utf8_to_w(tmp);
            if (w) {
                wcsncpy_s(p->app.descr, 1024, w, _TRUNCATE);
                gsu_free(w);
            }
        }
        if (meta_get_raw(p, GSU_META_INSTALL_DIR, tmp, sizeof(tmp))) {
            w = gsu_utf8_to_w(tmp);
            if (w) {
                wcsncpy_s(p->app.dirname, 128, w, _TRUNCATE);
                gsu_free(w);
            }
        }
        if (meta_get_raw(p, GSU_META_INSTALL_LAUNCH, tmp, sizeof(tmp))) {
            w = gsu_utf8_to_w(tmp);
            if (w) {
                wcsncpy_s(p->app.launch, 512, w, _TRUNCATE);
                gsu_free(w);
            }
        }
        if (meta_get_raw(p, GSU_META_INSTALL_ICON, tmp, sizeof(tmp))) {
            w = gsu_utf8_to_w(tmp);
            if (w) {
                wcsncpy_s(p->app.icon, 512, w, _TRUNCATE);
                gsu_free(w);
            }
        }
        p->app.allUsers = meta_get_raw(p, GSU_META_INSTALL_ALLUSERS, tmp, sizeof(tmp)) &&
                          !strcmp(tmp, "1");
        p->app.desktopDefault = meta_get_raw(p, GSU_META_INSTALL_DESKTOP, tmp, sizeof(tmp)) &&
                                !strcmp(tmp, "1");
        if (!p->app.dirname[0]) {
            wcsncpy_s(p->app.dirname, 128, p->app.name, _TRUNCATE);
        }
        if (!p->app.appid[0]) {
            wcsncpy_s(p->app.appid, 256, p->app.dirname, _TRUNCATE);
        }
        if (!p->app.version[0]) {
            wcsncpy_s(p->app.version, 64, L"1.0.0", _TRUNCATE);
        }
    }
    return TRUE;
}

static void package_close(Package *p)
{
    if (p->hSelf != INVALID_HANDLE_VALUE && p->hSelf != NULL) {
        CloseHandle(p->hSelf);
    }
    gsu_free(p->metaBlob);
    gsu_free(p->index);
    gsu_free((void *)p->filePtrs);
    memset(p, 0, sizeof(*p));
    p->hSelf = INVALID_HANDLE_VALUE;
}

/* ------------------------------------------------------------------ */
/* shortcuts / registry                                               */
/* ------------------------------------------------------------------ */

static BOOL create_shortcut(const wchar_t *lnkPath, const wchar_t *target, const wchar_t *args,
                            const wchar_t *workDir, const wchar_t *desc, const wchar_t *icon)
{
    IShellLinkW *link = NULL;
    IPersistFile *file = NULL;
    HRESULT hr;
    HRESULT hrInit;
    BOOL ownApartment;
    BOOL ok = FALSE;
    /* Works from any thread: make sure this thread has a COM apartment. */
    hrInit = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    ownApartment = SUCCEEDED(hrInit) ? TRUE : FALSE;
    hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW,
                          (void **)&link);
    if (FAILED(hr) || !link) {
        if (ownApartment) {
            CoUninitialize();
        }
        return FALSE;
    }
    link->lpVtbl->SetPath(link, target);
    if (workDir && *workDir) {
        link->lpVtbl->SetWorkingDirectory(link, workDir);
    }
    if (args && *args) {
        link->lpVtbl->SetArguments(link, args);
    }
    if (desc && *desc) {
        link->lpVtbl->SetDescription(link, desc);
    }
    if (icon && *icon) {
        link->lpVtbl->SetIconLocation(link, icon, 0);
    }
    link->lpVtbl->SetShowCmd(link, SW_SHOWNORMAL);
    hr = link->lpVtbl->QueryInterface(link, &IID_IPersistFile, (void **)&file);
    if (SUCCEEDED(hr) && file) {
        hr = file->lpVtbl->Save(file, lnkPath, TRUE);
        ok = SUCCEEDED(hr);
        file->lpVtbl->Release(file);
    }
    link->lpVtbl->Release(link);
    if (ownApartment) {
        CoUninitialize();
    }
    return ok;
}

static BOOL manifest_line(HANDLE h, wchar_t tag, const wchar_t *text)
{
    wchar_t line[GSU_MAX_PATH + 8];
    char *utf8;
    DWORD written = 0;
    if (h == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    swprintf_s(line, GSU_MAX_PATH + 8, L"%c|%ls\r\n", tag, text);
    utf8 = gsu_w_to_utf8(line);
    if (!utf8) {
        return FALSE;
    }
    if (!WriteFile(h, utf8, (DWORD)strlen(utf8), &written, NULL)) {
        gsu_free(utf8);
        return FALSE;
    }
    gsu_free(utf8);
    return TRUE;
}

static BOOL set_file_time_ft(const wchar_t *path, uint64_t ft)
{
    HANDLE h;
    FILETIME t;
    BOOL ok;
    h = CreateFileW(path, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    t.dwLowDateTime = (DWORD)(ft & 0xFFFFFFFFu);
    t.dwHighDateTime = (DWORD)(ft >> 32);
    ok = SetFileTime(h, &t, &t, &t);
    CloseHandle(h);
    return ok;
}

static BOOL resolve_launch_target(const AppMeta *app, const wchar_t *installDir, wchar_t *out,
                                  size_t cch)
{
    if (app && app->launch[0]) {
        wchar_t rel[GSU_MAX_PATH];
        wchar_t *full;
        wcsncpy_s(rel, GSU_MAX_PATH, app->launch, _TRUNCATE);
        {
            wchar_t *q;
            for (q = rel; *q; q++) {
                if (*q == L'/') {
                    *q = L'\\';
                }
            }
        }
        full = gsu_path_join(installDir, rel);
        if (full && gsu_file_exists(full)) {
            wcsncpy_s(out, cch, full, _TRUNCATE);
            gsu_free(full);
            return TRUE;
        }
        gsu_free(full);
    }
    wcsncpy_s(out, cch, installDir, _TRUNCATE);
    return FALSE;
}

static void resolve_icon_path(const AppMeta *app, const wchar_t *installDir, const wchar_t *target,
                              wchar_t *out, size_t cch)
{
    out[0] = 0;
    if (app && app->icon[0]) {
        wchar_t rel[GSU_MAX_PATH];
        wchar_t *full;
        wcsncpy_s(rel, GSU_MAX_PATH, app->icon, _TRUNCATE);
        {
            wchar_t *q;
            for (q = rel; *q; q++) {
                if (*q == L'/') {
                    *q = L'\\';
                }
            }
        }
        full = gsu_path_join(installDir, rel);
        if (full) {
            if (gsu_file_exists(full)) {
                wcsncpy_s(out, cch, full, _TRUNCATE);
            }
            gsu_free(full);
        }
        return;
    }
    if (target && *target && gsu_file_exists(target) &&
        (wcsstr(target, L".exe") || wcsstr(target, L".EXE"))) {
        wcsncpy_s(out, cch, target, _TRUNCATE);
    }
}

static BOOL register_uninstall(InstallCtx *ctx, const wchar_t *installDir, uint64_t installedSize)
{
    HKEY root = ctx->allUsers ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    wchar_t subkey[1024];
    HKEY hKey = NULL;
    LONG rc;
    wchar_t tmp[GSU_MAX_PATH];
    DWORD dword;
    SYSTEMTIME st;
    int ok = 1;
    const AppMeta *app = ctx->pkg ? &ctx->pkg->app : &g_meta;

    swprintf_s(subkey, 1024, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\%ls",
               app->appid[0] ? app->appid : app->dirname);
    rc = RegCreateKeyExW(root, subkey, 0, NULL, 0, KEY_WRITE, NULL, &hKey, NULL);
    if (rc != ERROR_SUCCESS) {
        set_error(ctx, ERROR_ACCESS_DENIED, L"Cannot write the uninstall registry key (error %ld). Administrator rights are required.", (long)rc);
        return FALSE;
    }
#define REG_STRING(name, value) \
    do { \
        if (RegSetValueExW(hKey, name, 0, REG_SZ, (const BYTE *)(value), \
                           (DWORD)((wcslen(value) + 1) * sizeof(wchar_t))) != ERROR_SUCCESS) { \
            ok = 0; \
        } \
    } while (0)
    REG_STRING(L"DisplayName", app->name);
    REG_STRING(L"DisplayVersion", app->version);
    if (app->publisher[0]) {
        REG_STRING(L"Publisher", app->publisher);
    }
    REG_STRING(L"InstallLocation", installDir);
    resolve_launch_target(app, installDir, tmp, GSU_MAX_PATH);
    REG_STRING(L"DisplayIcon", tmp);
    swprintf_s(tmp, GSU_MAX_PATH, L"\"%ls\\uninstall.exe\"", installDir);
    REG_STRING(L"UninstallString", tmp);
    swprintf_s(tmp, GSU_MAX_PATH, L"\"%ls\\uninstall.exe\" /S", installDir);
    REG_STRING(L"QuietUninstallString", tmp);
    GetLocalTime(&st);
    swprintf_s(tmp, GSU_MAX_PATH, L"%04u%02u%02u", st.wYear, st.wMonth, st.wDay);
    REG_STRING(L"InstallDate", tmp);
    dword = 1;
    RegSetValueExW(hKey, L"NoModify", 0, REG_DWORD, (const BYTE *)&dword, sizeof(dword));
    RegSetValueExW(hKey, L"NoRepair", 0, REG_DWORD, (const BYTE *)&dword, sizeof(dword));
    dword = (DWORD)(installedSize / 1024);
    RegSetValueExW(hKey, L"EstimatedSize", 0, REG_DWORD, (const BYTE *)&dword, sizeof(dword));
#undef REG_STRING
    RegCloseKey(hKey);
    if (!ok) {
        set_error(ctx, ERROR_WRITE_FAULT, L"Failed to write the uninstall registry key.");
        return FALSE;
    }
    return TRUE;
}

static BOOL create_shortcuts(InstallCtx *ctx, HANDLE hLinks, const wchar_t *installDir,
                             BOOL allUsers, BOOL desktopShortcut)
{
    const AppMeta *app = ctx->pkg ? &ctx->pkg->app : &g_meta;
    wchar_t programs[GSU_MAX_PATH];
    wchar_t groupDir[GSU_MAX_PATH];
    wchar_t lnk[GSU_MAX_PATH];
    wchar_t target[GSU_MAX_PATH];
    wchar_t icon[GSU_MAX_PATH];
    wchar_t safeName[256];
    wchar_t uninstExe[GSU_MAX_PATH];
    int csf = allUsers ? CSIDL_COMMON_PROGRAMS : CSIDL_PROGRAMS;

    if (SHGetFolderPathW(NULL, csf | CSIDL_FLAG_CREATE, NULL, 0, programs) != S_OK) {
        set_error(ctx, ERROR_PATH_NOT_FOUND, L"Cannot locate the Start Menu folder.");
        return FALSE;
    }
    safe_file_name(app->name, safeName, 256);
    swprintf_s(groupDir, GSU_MAX_PATH, L"%ls\\%ls", programs, safeName);
    if (!gsu_ensure_dir(groupDir)) {
        set_error_win32(ctx, ERROR_PATH_NOT_FOUND, L"Cannot create the Start Menu folder", GetLastError());
        return FALSE;
    }
    manifest_line(hLinks, L'R', groupDir);

    resolve_launch_target(app, installDir, target, GSU_MAX_PATH);
    resolve_icon_path(app, installDir, target, icon, GSU_MAX_PATH);
    swprintf_s(lnk, GSU_MAX_PATH, L"%ls\\%ls.lnk", groupDir, safeName);
    if (create_shortcut(lnk, target, NULL, installDir, app->name, icon)) {
        manifest_line(hLinks, L'L', lnk);
    } else {
        DWORD err = GetLastError();
        gsu_log_line(g_hLog, L"warning: cannot create shortcut %ls (error %lu)", lnk,
                     (unsigned long)err);
    }

    swprintf_s(uninstExe, GSU_MAX_PATH, L"%ls\\uninstall.exe", installDir);
    if (gsu_file_exists(uninstExe)) {
        swprintf_s(lnk, GSU_MAX_PATH, L"%ls\\Uninstall %ls.lnk", groupDir, safeName);
        if (create_shortcut(lnk, uninstExe, NULL, installDir, L"Uninstall", uninstExe)) {
            manifest_line(hLinks, L'L', lnk);
        }
    }

    if (desktopShortcut) {
        wchar_t desktop[GSU_MAX_PATH];
        int dcsf = allUsers ? CSIDL_COMMON_DESKTOPDIRECTORY : CSIDL_DESKTOPDIRECTORY;
        if (SHGetFolderPathW(NULL, dcsf | CSIDL_FLAG_CREATE, NULL, 0, desktop) == S_OK) {
            swprintf_s(lnk, GSU_MAX_PATH, L"%ls\\%ls.lnk", desktop, safeName);
            if (create_shortcut(lnk, target, NULL, installDir, app->name, icon)) {
                manifest_line(hLinks, L'L', lnk);
            }
        }
    }
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* install                                                            */
/* ------------------------------------------------------------------ */

static char *entry_name_utf8(const uint8_t *rawEntry, const GsuFileEntry *fe)
{
    char *name = (char *)gsu_alloc((size_t)fe->nameLen + 1);
    memcpy(name, rawEntry + sizeof(GsuFileEntry), fe->nameLen);
    name[fe->nameLen] = 0;
    return name;
}

static void report_progress(InstallCtx *ctx, const wchar_t *status)
{
    if (ctx->progress) {
        int pct = ctx->totalBytes ? (int)(ctx->doneBytes * 100 / ctx->totalBytes) : 100;
        if (pct > 100) {
            pct = 100;
        }
        ctx->progress(ctx->progressUser, pct, status);
    }
}

static BOOL meta_file_get(const wchar_t *metaPath, const char *key, char *out, size_t outCap)
{
    size_t len = 0;
    char *text = gsu_read_text_file(metaPath, &len);
    BOOL found = FALSE;
    size_t klen = strlen(key);
    size_t pos = 0;
    size_t total;
    (void)len;
    if (!text) {
        return FALSE;
    }
    total = strlen(text);
    while (pos < total) {
        const char *line = text + pos;
        const char *nl = strchr(line, '\n');
        size_t llen = nl ? (size_t)(nl - line) : strlen(line);
        if (llen > klen && !memcmp(line, key, klen) && line[klen] == '=') {
            size_t vlen = llen - klen - 1;
            if (vlen >= outCap) {
                vlen = outCap - 1;
            }
            memcpy(out, line + klen + 1, vlen);
            out[vlen] = 0;
            found = TRUE;
            break;
        }
        pos += nl ? llen + 1 : llen;
    }
    gsu_free(text);
    return found;
}

static void delete_file_force(const wchar_t *path)
{
    DWORD attrs = GetFileAttributesW(path);
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
        SetFileAttributesW(path, FILE_ATTRIBUTE_NORMAL);
    }
    DeleteFileW(path);
}

static void delete_manifest_entries(const wchar_t *installDir, const wchar_t *manifestPath);

static BOOL write_installed_meta(const Package *pkg, const wchar_t *metaPath, BOOL allUsers)
{
    char *out;
    size_t cap = pkg->metaLen + 128;
    size_t n = 0;
    size_t pos = 0;
    out = (char *)gsu_alloc(cap);
    while (pos < pkg->metaLen) {
        const char *line = pkg->metaBlob + pos;
        const char *nl = (const char *)memchr(line, '\n', pkg->metaLen - pos);
        size_t llen = nl ? (size_t)(nl - line) + 1 : pkg->metaLen - pos;
        if (!(llen >= 17 && !memcmp(line, "install.allusers=", 17))) {
            if (n + llen + 64 > cap) {
                cap = (n + llen + 64) * 2;
                out = (char *)gsu_realloc(out, cap);
            }
            memcpy(out + n, line, llen);
            n += llen;
        }
        pos += llen;
    }
    {
        const char *tmp = allUsers ? "install.allusers=1\n" : "install.allusers=0\n";
        size_t tlen = strlen(tmp);
        if (n + tlen + 1 > cap) {
            cap = n + tlen + 64;
            out = (char *)gsu_realloc(out, cap);
        }
        memcpy(out + n, tmp, tlen);
        n += tlen;
    }
    {
        BOOL ok = gsu_write_file(metaPath, out, (DWORD)n);
        gsu_free(out);
        return ok;
    }
}

static void do_install(InstallCtx *ctx)
{
    Package *pkg = ctx->pkg;
    uint32_t i, b;
    HANDLE hFiles = INVALID_HANDLE_VALUE, hLinks = INVALID_HANDLE_VALUE;
    wchar_t filesPath[GSU_MAX_PATH];
    wchar_t linksPath[GSU_MAX_PATH];
    uint64_t installedSize = 0;
    BYTE *blockBuf = NULL;
    DWORD blockCap = 0;
    BYTE *compBuf = NULL;
    DWORD compCap = 0;

    gsu_normalize_path(ctx->destDir);
    gsu_path_strip_trailing_sep(ctx->destDir);

    for (i = 0; i < pkg->fileCount; i++) {
        uint32_t nl = 0;
        const uint8_t *ep = entry_at(pkg, i, &nl);
        GsuFileEntry fe;
        memcpy(&fe, ep, sizeof(fe));
        if (!(fe.flags & GSU_FILE_DIRECTORY)) {
            ctx->totalBytes += fe.size;
        }
    }
    ctx->doneBytes = 0;
    gsu_log_line(ctx->hLog, L"installing '%ls' %ls to %ls (%u files, %llu bytes)", pkg->app.name,
                 pkg->app.version, ctx->destDir, (unsigned)pkg->fileCount,
                 (unsigned long long)ctx->totalBytes);

    if (!gsu_ensure_dir(ctx->destDir)) {
        set_error_win32(ctx, ERROR_CREATE_FAILED, L"Cannot create the install folder", GetLastError());
        return;
    }
    swprintf_s(filesPath, GSU_MAX_PATH, L"%ls\\gsetup.files", ctx->destDir);
    swprintf_s(linksPath, GSU_MAX_PATH, L"%ls\\gsetup.links", ctx->destDir);
    hFiles = CreateFileW(filesPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFiles == INVALID_HANDLE_VALUE) {
        set_error_win32(ctx, ERROR_WRITE_FAULT, L"Cannot write the install manifest", GetLastError());
        return;
    }
    hLinks = CreateFileW(linksPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hLinks == INVALID_HANDLE_VALUE) {
        set_error_win32(ctx, ERROR_WRITE_FAULT, L"Cannot write the shortcut manifest", GetLastError());
        CloseHandle(hFiles);
        return;
    }

    for (i = 0; i < pkg->fileCount; i++) {
        uint32_t nl = 0;
        const uint8_t *ep = entry_at(pkg, i, &nl);
        GsuFileEntry fe;
        char *nameUtf8;
        wchar_t *rel;
        wchar_t *full;
        memcpy(&fe, ep, sizeof(fe));
        nameUtf8 = entry_name_utf8(ep, &fe);
        rel = gsu_utf8_to_w(nameUtf8);
        gsu_free(nameUtf8);
        if (!rel) {
            set_error(ctx, ERROR_INVALID_NAME, L"Installer contains an invalid file name (UTF-8 decoding failed).");
            break;
        }
        if (!rel_name_is_safe(rel)) {
            set_error(ctx, ERROR_INVALID_NAME, L"Installer contains an unsafe path: %ls", rel);
            gsu_free(rel);
            break;
        }
        full = gsu_path_join(ctx->destDir, rel);
        if (!full) {
            set_error(ctx, ERROR_OUTOFMEMORY, L"Out of memory.");
            gsu_free(rel);
            break;
        }
        if (ctx->cancel) {
            set_error(ctx, ERROR_CANCELLED, L"Installation cancelled.");
            gsu_free(rel);
            gsu_free(full);
            break;
        }
        if (fe.flags & GSU_FILE_DIRECTORY) {
            if (!gsu_ensure_dir(full)) {
                set_error_win32(ctx, ERROR_CREATE_FAILED, L"Cannot create folder", GetLastError());
                gsu_free(rel);
                gsu_free(full);
                break;
            }
            manifest_line(hFiles, L'D', rel);
            gsu_free(rel);
            gsu_free(full);
            continue;
        }
        if (!gsu_ensure_parent_dir(full)) {
            set_error_win32(ctx, ERROR_CREATE_FAILED, L"Cannot create the parent folder", GetLastError());
            gsu_free(rel);
            gsu_free(full);
            break;
        }
        {
            wchar_t tmpPath[GSU_MAX_PATH + 16];
            HANDLE hOut;
            GsuSha256 sha;
            BOOL fileOk = TRUE;
            swprintf_s(tmpPath, GSU_MAX_PATH + 16, L"%ls.gstmp", full);
            hOut = CreateFileW(tmpPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if (hOut == INVALID_HANDLE_VALUE) {
                set_error_win32(ctx, ERROR_WRITE_FAULT, L"Cannot create file", GetLastError());
                gsu_free(rel);
                gsu_free(full);
                break;
            }
            if (!gsu_sha256_begin(&sha)) {
                set_error(ctx, ERROR_INTERNAL_ERROR, L"SHA-256 initialization failed.");
                CloseHandle(hOut);
                DeleteFileW(tmpPath);
                gsu_free(rel);
                gsu_free(full);
                break;
            }
            for (b = 0; b < fe.blockCount && fileOk; b++) {
                const GsuBlockEntry *be = &pkg->blocksBase[fe.firstBlock + b];
                DWORD written = 0;
                if (be->origSize > blockCap) {
                    blockCap = be->origSize;
                    blockBuf = (BYTE *)gsu_realloc(blockBuf, blockCap);
                }
                if (be->storedSize > compCap) {
                    compCap = be->storedSize;
                    compBuf = (BYTE *)gsu_realloc(compBuf, compCap);
                }
                if (!read_self(pkg, pkg->footer.dataOffset + be->dataOffset, compBuf, be->storedSize)) {
                    set_error_win32(ctx, ERROR_READ_FAULT, L"Failed to read installer data", GetLastError());
                    fileOk = FALSE;
                    break;
                }
                if (!gsu_decompress_block(compBuf, be->storedSize, blockBuf, be->origSize, be->algo)) {
                    set_error(ctx, ERROR_INVALID_DATA, L"Failed to decompress data: %ls", rel);
                    fileOk = FALSE;
                    break;
                }
                if (!gsu_sha256_update(&sha, blockBuf, be->origSize)) {
                    set_error(ctx, ERROR_INTERNAL_ERROR, L"SHA-256 update failed.");
                    fileOk = FALSE;
                    break;
                }
                if (!WriteFile(hOut, blockBuf, be->origSize, &written, NULL) || written != be->origSize) {
                    set_error_win32(ctx, ERROR_WRITE_FAULT, L"Failed to write file", GetLastError());
                    fileOk = FALSE;
                    break;
                }
                ctx->doneBytes += be->origSize;
                report_progress(ctx, rel);
            }
            if (fileOk) {
                uint8_t hash[32];
                if (!gsu_sha256_end(&sha, hash)) {
                    set_error(ctx, ERROR_INTERNAL_ERROR, L"SHA-256 finalization failed.");
                    fileOk = FALSE;
                } else if (memcmp(hash, fe.sha256, 32) != 0) {
                    set_error(ctx, ERROR_CRC, L"File verification failed: %ls", rel);
                    fileOk = FALSE;
                }
            } else {
                gsu_sha256_abort(&sha);
            }
            CloseHandle(hOut);
            if (fileOk) {
                set_file_time_ft(tmpPath, fe.lastWrite);
                if (!MoveFileExW(tmpPath, full, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                    set_error_win32(ctx, ERROR_WRITE_FAULT, L"Cannot rename the temporary file", GetLastError());
                    DeleteFileW(tmpPath);
                    fileOk = FALSE;
                } else {
                    DWORD attrs = fe.attrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN |
                                              FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE);
                    if (attrs) {
                        SetFileAttributesW(full, attrs);
                    }
                    manifest_line(hFiles, L'F', rel);
                    installedSize += fe.size;
                    if (ctx->hLog) {
                        gsu_log_line(ctx->hLog, L"  file %ls (%llu bytes)", rel,
                                     (unsigned long long)fe.size);
                    }
                }
            }
            if (!fileOk) {
                DeleteFileW(tmpPath);
                gsu_free(rel);
                gsu_free(full);
                break;
            }
        }
        gsu_free(rel);
        gsu_free(full);
    }

    if (ctx->errCode == 0 && ctx->cancel) {
        set_error(ctx, ERROR_CANCELLED, L"Installation cancelled.");
    }

    if (ctx->errCode == 0) {
        wchar_t selfPath[GSU_MAX_PATH];
        wchar_t uninstPath[GSU_MAX_PATH];
        HANDLE hSelf = INVALID_HANDLE_VALUE;
        HANDLE hUninst = INVALID_HANDLE_VALUE;
        uint64_t copyLeft = pkg->footer.metaOffset;
        if (!gsu_get_self_path(selfPath, GSU_MAX_PATH)) {
            set_error(ctx, ERROR_FILE_NOT_FOUND, L"Cannot locate the installer executable.");
        } else {
            swprintf_s(uninstPath, GSU_MAX_PATH, L"%ls\\uninstall.exe", ctx->destDir);
            hSelf = CreateFileW(selfPath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, NULL);
            if (hSelf == INVALID_HANDLE_VALUE) {
                set_error_win32(ctx, ERROR_READ_FAULT, L"Cannot read the installer executable", GetLastError());
            } else {
                hUninst = CreateFileW(uninstPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, NULL);
                if (hUninst == INVALID_HANDLE_VALUE) {
                    set_error_win32(ctx, ERROR_WRITE_FAULT, L"Cannot write the uninstaller", GetLastError());
                } else {
                    BYTE buf[64 * 1024];
                    while (copyLeft > 0) {
                        DWORD chunk = copyLeft > sizeof(buf) ? (DWORD)sizeof(buf) : (DWORD)copyLeft;
                        DWORD got = 0, written = 0;
                        if (!ReadFile(hSelf, buf, chunk, &got, NULL) || got != chunk ||
                            !WriteFile(hUninst, buf, got, &written, NULL) || written != got) {
                            set_error_win32(ctx, ERROR_WRITE_FAULT, L"Failed to copy the uninstaller", GetLastError());
                            break;
                        }
                        copyLeft -= got;
                    }
                    CloseHandle(hUninst);
                    if (ctx->errCode == 0) {
                        wchar_t metaPath[GSU_MAX_PATH];
                        swprintf_s(metaPath, GSU_MAX_PATH, L"%ls\\gsetup.meta", ctx->destDir);
                        write_installed_meta(pkg, metaPath, ctx->allUsers);
                    }
                }
                CloseHandle(hSelf);
            }
        }
    }
    if (ctx->errCode == 0) {
        if (!create_shortcuts(ctx, hLinks, ctx->destDir, ctx->allUsers, ctx->desktopShortcut)) {
            if (ctx->errCode == 0) {
                set_error(ctx, ERROR_WRITE_FAULT, L"Failed to create shortcuts.");
            }
        }
    }
    if (ctx->errCode == 0) {
        if (!register_uninstall(ctx, ctx->destDir, installedSize)) {
            if (ctx->errCode == 0) {
                set_error(ctx, ERROR_WRITE_FAULT, L"Failed to write the uninstall registry key.");
            }
        }
    }
    CloseHandle(hFiles);
    CloseHandle(hLinks);
    gsu_free(blockBuf);
    gsu_free(compBuf);

    if (ctx->errCode != 0) {
        gsu_log_line(ctx->hLog, L"install failed: %ls", ctx->errMsg);
        delete_manifest_entries(ctx->destDir, filesPath);
        DeleteFileW(filesPath);
        DeleteFileW(linksPath);
        {
            wchar_t metaPath[GSU_MAX_PATH];
            wchar_t uninstPath[GSU_MAX_PATH];
            swprintf_s(metaPath, GSU_MAX_PATH, L"%ls\\gsetup.meta", ctx->destDir);
            swprintf_s(uninstPath, GSU_MAX_PATH, L"%ls\\uninstall.exe", ctx->destDir);
            DeleteFileW(metaPath);
            DeleteFileW(uninstPath);
        }
    } else {
        gsu_log_line(ctx->hLog, L"install completed: %llu bytes", (unsigned long long)installedSize);
    }
}

static void delete_manifest_entries(const wchar_t *installDir, const wchar_t *manifestPath)
{
    size_t len = 0;
    char *text = gsu_read_text_file(manifestPath, &len);
    size_t pos;
    wchar_t **dirs = NULL;
    size_t dirCount = 0, dirCap = 0;
    (void)len;
    if (!text) {
        return;
    }
    /* pass 1: files */
    for (pos = 0; pos < strlen(text);) {
        const char *line = text + pos;
        const char *nl = strchr(line, '\n');
        size_t llen = nl ? (size_t)(nl - line) : strlen(line);
        if (llen > 2 && line[1] == '|' && line[0] == 'F') {
            char value[GSU_MAX_PATH * 3];
            size_t vlen = llen - 2;
            if (vlen >= sizeof(value)) {
                vlen = sizeof(value) - 1;
            }
            memcpy(value, line + 2, vlen);
            value[vlen] = 0;
            while (vlen > 0 && (value[vlen - 1] == '\r' || value[vlen - 1] == ' ')) {
                value[--vlen] = 0;
            }
            {
                wchar_t *w = gsu_utf8_to_w(value);
                if (w) {
                    wchar_t *full = gsu_path_join(installDir, w);
                    if (full) {
                        delete_file_force(full);
                        gsu_free(full);
                    }
                    gsu_free(w);
                }
            }
        }
        pos += nl ? llen + 1 : llen;
    }
    /* pass 2: collect directories, then remove them deepest first */
    for (pos = 0; pos < strlen(text);) {
        const char *line = text + pos;
        const char *nl = strchr(line, '\n');
        size_t llen = nl ? (size_t)(nl - line) : strlen(line);
        if (llen > 2 && line[1] == '|' && line[0] == 'D') {
            char value[GSU_MAX_PATH * 3];
            size_t vlen = llen - 2;
            if (vlen >= sizeof(value)) {
                vlen = sizeof(value) - 1;
            }
            memcpy(value, line + 2, vlen);
            value[vlen] = 0;
            while (vlen > 0 && (value[vlen - 1] == '\r' || value[vlen - 1] == ' ')) {
                value[--vlen] = 0;
            }
            {
                wchar_t *w = gsu_utf8_to_w(value);
                if (w) {
                    wchar_t *full = gsu_path_join(installDir, w);
                    if (full) {
                        if (dirCount == dirCap) {
                            dirCap = dirCap ? dirCap * 2 : 64;
                            dirs = (wchar_t **)gsu_realloc(dirs, dirCap * sizeof(wchar_t *));
                        }
                        dirs[dirCount++] = full;
                    }
                    gsu_free(w);
                }
            }
        }
        pos += nl ? llen + 1 : llen;
    }
    while (dirCount > 0) {
        dirCount--;
        RemoveDirectoryW(dirs[dirCount]);
        gsu_free(dirs[dirCount]);
    }
    gsu_free(dirs);
    gsu_free(text);
}

static void delete_links_manifest(const wchar_t *linksPath)
{
    size_t len = 0;
    char *text = gsu_read_text_file(linksPath, &len);
    size_t pos = 0;
    (void)len;
    if (!text) {
        return;
    }
    while (pos < strlen(text)) {
        const char *line = text + pos;
        const char *nl = strchr(line, '\n');
        size_t llen = nl ? (size_t)(nl - line) : strlen(line);
        if (llen > 2 && line[1] == '|' && line[0] == 'L') {
            char value[GSU_MAX_PATH * 3];
            size_t vlen = llen - 2;
            if (vlen >= sizeof(value)) {
                vlen = sizeof(value) - 1;
            }
            memcpy(value, line + 2, vlen);
            value[vlen] = 0;
            while (vlen > 0 && (value[vlen - 1] == '\r' || value[vlen - 1] == ' ')) {
                value[--vlen] = 0;
            }
            {
                wchar_t *w = gsu_utf8_to_w(value);
                if (w) {
                    delete_file_force(w);
                    gsu_free(w);
                }
            }
        }
        pos += nl ? llen + 1 : llen;
    }
    gsu_free(text);
}

static void remove_links_dirs(const wchar_t *linksPath)
{
    size_t len = 0;
    char *text = gsu_read_text_file(linksPath, &len);
    size_t pos = 0;
    (void)len;
    if (!text) {
        return;
    }
    while (pos < strlen(text)) {
        const char *line = text + pos;
        const char *nl = strchr(line, '\n');
        size_t llen = nl ? (size_t)(nl - line) : strlen(line);
        if (llen > 2 && line[1] == '|' && line[0] == 'R') {
            char value[GSU_MAX_PATH * 3];
            size_t vlen = llen - 2;
            if (vlen >= sizeof(value)) {
                vlen = sizeof(value) - 1;
            }
            memcpy(value, line + 2, vlen);
            value[vlen] = 0;
            while (vlen > 0 && (value[vlen - 1] == '\r' || value[vlen - 1] == ' ')) {
                value[--vlen] = 0;
            }
            {
                wchar_t *w = gsu_utf8_to_w(value);
                if (w) {
                    RemoveDirectoryW(w);
                    gsu_free(w);
                }
            }
        }
        pos += nl ? llen + 1 : llen;
    }
    gsu_free(text);
}

static void schedule_self_delete(const wchar_t *exePath, const wchar_t *dirToRemove)
{
    wchar_t cmd[GSU_MAX_PATH * 2 + 256];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    if (dirToRemove && *dirToRemove) {
        swprintf_s(cmd, GSU_MAX_PATH * 2 + 256,
                   L"cmd.exe /c ping -n 2 127.0.0.1 >nul & del /f /q \"%ls\" & rd \"%ls\"",
                   exePath, dirToRemove);
    } else {
        swprintf_s(cmd, GSU_MAX_PATH * 2 + 256,
                   L"cmd.exe /c ping -n 2 127.0.0.1 >nul & del /f /q \"%ls\"", exePath);
    }
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    memset(&pi, 0, sizeof(pi));
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        MoveFileExW(exePath, NULL, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
}

static void do_uninstall(InstallCtx *ctx)
{
    wchar_t filesPath[GSU_MAX_PATH];
    wchar_t linksPath[GSU_MAX_PATH];
    wchar_t metaPath[GSU_MAX_PATH];
    size_t len = 0;
    char *filesText = NULL;
    uint64_t total = 0;
    size_t pos;
    const wchar_t *dir = ctx->destDir;
    char tmp[2048];
    BOOL allUsers = FALSE;
    wchar_t appid[256];

    appid[0] = 0;
    swprintf_s(filesPath, GSU_MAX_PATH, L"%ls\\gsetup.files", dir);
    swprintf_s(linksPath, GSU_MAX_PATH, L"%ls\\gsetup.links", dir);
    swprintf_s(metaPath, GSU_MAX_PATH, L"%ls\\gsetup.meta", dir);

    if (meta_file_get(metaPath, GSU_META_INSTALL_ALLUSERS, tmp, sizeof(tmp))) {
        allUsers = !strcmp(tmp, "1");
    }
    if (meta_file_get(metaPath, GSU_META_APP_ID, tmp, sizeof(tmp))) {
        wchar_t *w = gsu_utf8_to_w(tmp);
        if (w) {
            wcsncpy_s(appid, 256, w, _TRUNCATE);
            gsu_free(w);
        }
    }
    gsu_log_line(ctx->hLog, L"uninstalling from %ls", dir);

    filesText = gsu_read_text_file(filesPath, &len);
    if (filesText) {
        for (pos = 0; pos < strlen(filesText);) {
            const char *line = filesText + pos;
            const char *nl = strchr(line, '\n');
            size_t llen = nl ? (size_t)(nl - line) : strlen(line);
            if (llen > 2 && line[0] == 'F' && line[1] == '|') {
                total++;
            }
            pos += nl ? llen + 1 : llen;
        }
        gsu_free(filesText);
        filesText = NULL;
    }
    ctx->totalBytes = total ? total : 1;
    ctx->doneBytes = 0;
    report_progress(ctx, L"Deleting files...");

    if (gsu_file_exists(filesPath)) {
        delete_manifest_entries(dir, filesPath);
    }
    if (gsu_file_exists(linksPath)) {
        delete_links_manifest(linksPath);
        remove_links_dirs(linksPath);
    }
    /* remove registry entry (try both hives: the install scope is not always known) */
    if (appid[0]) {
        wchar_t subkey[1024];
        LONG rcHkcu, rcHklm;
        swprintf_s(subkey, 1024, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\%ls", appid);
        rcHkcu = RegDeleteTreeW(HKEY_CURRENT_USER, subkey);
        rcHklm = RegDeleteTreeW(HKEY_LOCAL_MACHINE, subkey);
        gsu_log_line(ctx->hLog, L"registry delete %ls: hkcu=%ld hklm=%ld", appid, (long)rcHkcu,
                     (long)rcHklm);
        if (rcHkcu != ERROR_SUCCESS && rcHklm != ERROR_SUCCESS && rcHkcu != ERROR_FILE_NOT_FOUND &&
            rcHklm != ERROR_FILE_NOT_FOUND) {
            set_error(ctx, ERROR_ACCESS_DENIED, L"Cannot remove the uninstall registry key (administrator rights required).");
        }
    }
    /* support files */
    DeleteFileW(linksPath);
    DeleteFileW(filesPath);
    {
        wchar_t uninst[GSU_MAX_PATH];
        swprintf_s(uninst, GSU_MAX_PATH, L"%ls\\uninstall.exe", dir);
        if (gsu_file_exists(uninst)) {
            schedule_self_delete(uninst, dir);
        } else {
            RemoveDirectoryW(dir);
        }
    }
    DeleteFileW(metaPath);
    ctx->doneBytes = total;
    report_progress(ctx, L"Uninstall complete");
    gsu_log_line(ctx->hLog, L"uninstall completed");
}

/* ------------------------------------------------------------------ */
/* default locations                                                  */
/* ------------------------------------------------------------------ */

static BOOL default_install_dir(const AppMeta *app, BOOL allUsers, wchar_t *out, size_t cch)
{
    wchar_t base[GSU_MAX_PATH];
    int csf = allUsers ? CSIDL_PROGRAM_FILES : CSIDL_LOCAL_APPDATA;
    if (SHGetFolderPathW(NULL, csf, NULL, 0, base) != S_OK) {
        return FALSE;
    }
    if (!allUsers) {
        wcsncat_s(base, GSU_MAX_PATH, L"\\Programs", _TRUNCATE);
    }
    swprintf_s(out, cch, L"%ls\\%ls", base, app->dirname);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* silent mode                                                        */
/* ------------------------------------------------------------------ */

static int run_silent_install(void)
{
    InstallCtx ctx;
    wchar_t dest[GSU_MAX_PATH];
    int code;
    memset(&ctx, 0, sizeof(ctx));
    ctx.pkg = &g_pkg;
    ctx.hLog = g_hLog;
    ctx.allUsers = g_args.allUsersSet ? g_args.allUsers : g_pkg.app.allUsers;
    ctx.desktopShortcut = g_args.desktopSet ? g_args.desktop : g_pkg.app.desktopDefault;
    if (g_args.dir[0]) {
        wcsncpy_s(dest, GSU_MAX_PATH, g_args.dir, _TRUNCATE);
    } else if (!default_install_dir(&g_pkg.app, ctx.allUsers, dest, GSU_MAX_PATH)) {
        return 1;
    }
    gsu_normalize_path(dest);
    gsu_path_strip_trailing_sep(dest);
    wcsncpy_s(ctx.destDir, GSU_MAX_PATH, dest, _TRUNCATE);
    gsu_log_line(g_hLog, L"silent install to %ls (allUsers=%d, desktop=%d)", ctx.destDir,
                 ctx.allUsers, ctx.desktopShortcut);
    do_install(&ctx);
    code = ctx.errCode ? 1 : 0;
    if (ctx.errCode) {
        gsu_log_line(g_hLog, L"silent install failed: %ls", ctx.errMsg);
    } else {
        gsu_log_line(g_hLog, L"silent install OK");
        if (!g_args.nolaunch) {
            wchar_t target[GSU_MAX_PATH];
            if (resolve_launch_target(&g_pkg.app, ctx.destDir, target, GSU_MAX_PATH) &&
                gsu_file_exists(target)) {
                ShellExecuteW(NULL, L"open", target, NULL, ctx.destDir, SW_SHOWNORMAL);
            }
        }
    }
    return code;
}

static int run_silent_uninstall(void)
{
    InstallCtx ctx;
    int code;
    memset(&ctx, 0, sizeof(ctx));
    ctx.uninstall = TRUE;
    ctx.hLog = g_hLog;
    if (g_args.allUsersSet) {
        ctx.allUsers = g_args.allUsers;
    }
    if (!gsu_get_self_path(ctx.destDir, GSU_MAX_PATH)) {
        return 1;
    }
    {
        wchar_t *p = wcsrchr(ctx.destDir, L'\\');
        if (p) {
            *p = 0;
        }
    }
    do_uninstall(&ctx);
    code = ctx.errCode ? 1 : 0;
    return code;
}

/* ------------------------------------------------------------------ */
/* GUI                                                                */
/* ------------------------------------------------------------------ */

static void ui_progress_cb(void *user, int pct, const wchar_t *status)
{
    static DWORD lastTick = 0;
    static int lastPct = -1;
    DWORD now;
    (void)user;
    now = GetTickCount();
    EnterCriticalSection(&g_cs);
    wcsncpy_s(g_status, 512, status ? status : L"", _TRUNCATE);
    LeaveCriticalSection(&g_cs);
    if (g_ui.hwnd && (now - lastTick > 40 || pct != lastPct)) {
        lastTick = now;
        lastPct = pct;
        PostMessageW(g_ui.hwnd, WM_GSU_PROGRESS, (WPARAM)pct, 0);
    }
}

static DWORD WINAPI worker_thread(LPVOID param)
{
    InstallCtx *ctx = (InstallCtx *)param;
    /* The worker thread creates IShellLink shortcuts (COM); an STA has to be
       initialised here because the dialog thread's apartment is not shared. */
    HRESULT hrInit = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (ctx->uninstall) {
        do_uninstall(ctx);
    } else {
        do_install(ctx);
    }
    if (SUCCEEDED(hrInit)) {
        CoUninitialize();
    }
    PostMessageW(g_ui.hwnd, WM_GSU_DONE, 0, 0);
    return 0;
}

static HFONT make_title_font(HWND hwnd)
{
    HFONT base = (HFONT)SendMessageW(hwnd, WM_GETFONT, 0, 0);
    LOGFONTW lf;
    memset(&lf, 0, sizeof(lf));
    if (!base || !GetObjectW(base, sizeof(lf), &lf)) {
        lf.lfHeight = -21;
        lf.lfWeight = FW_BOLD;
        wcscpy_s(lf.lfFaceName, LF_FACESIZE, L"Microsoft YaHei UI");
    } else {
        if (lf.lfHeight < 0) {
            lf.lfHeight = lf.lfHeight * 3 / 2;
        } else {
            lf.lfHeight = lf.lfHeight * 3 / 2;
        }
        lf.lfWeight = FW_BOLD;
    }
    return CreateFontIndirectW(&lf);
}

static void center_window(HWND hwnd)
{
    RECT rc, wa;
    HMONITOR mon;
    MONITORINFO mi;
    GetWindowRect(hwnd, &rc);
    mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY);
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        wa = mi.rcWork;
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    }
    SetWindowPos(hwnd, NULL,
                 wa.left + ((wa.right - wa.left) - (rc.right - rc.left)) / 2,
                 wa.top + ((wa.bottom - wa.top) - (rc.bottom - rc.top)) / 2,
                 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void add_font(HWND hwnd)
{
    g_ui.titleFont = make_title_font(hwnd);
    if (g_ui.titleFont) {
        SendDlgItemMessageW(hwnd, IDC_TITLE, WM_SETFONT, (WPARAM)g_ui.titleFont, TRUE);
    }
}

static void ui_set_welcome_text(HWND hwnd)
{
    wchar_t text[2048];
    if (g_ui.uninstall) {
        SetWindowTextW(GetDlgItem(hwnd, IDC_TITLE), L"Uninstall");
        swprintf_s(text, 2048, L"Ready to uninstall from:\r\n%ls\r\n\r\nClick \"Uninstall\" to continue.",
                   g_ui.installDir);
        SetWindowTextW(GetDlgItem(hwnd, IDC_SUBTITLE), text);
    } else {
        const AppMeta *app = &g_pkg.app;
        SetWindowTextW(GetDlgItem(hwnd, IDC_TITLE), app->name);
        if (app->publisher[0]) {
            swprintf_s(text, 2048, L"Version %ls    Publisher: %ls\r\n\r\nInstall to the following folder:",
                       app->version, app->publisher);
        } else {
            swprintf_s(text, 2048, L"Version %ls\r\n\r\nInstall to the following folder:", app->version);
        }
        SetWindowTextW(GetDlgItem(hwnd, IDC_SUBTITLE), text);
    }
}

static void ui_show_page(HWND hwnd, int page)
{
    BOOL install = !g_ui.uninstall;
    HWND h;
    g_ui.page = page;
#define SHOW(id, vis) \
    do { \
        h = GetDlgItem(hwnd, id); \
        if (h) { \
            ShowWindow(h, (vis) ? SW_SHOW : SW_HIDE); \
        } \
    } while (0)
    SHOW(IDC_TITLE, TRUE);
    SHOW(IDC_SUBTITLE, TRUE);
    SHOW(IDC_DIRLABEL, page == 0 && install);
    SHOW(IDC_DIREDIT, page == 0 && install);
    SHOW(IDC_BROWSE, page == 0 && install);
    SHOW(IDC_PROGRESS, page == 1);
    SHOW(IDC_STATUS, page == 1);
    SHOW(IDC_DESKTOP, page == 0 && install);
    SHOW(IDC_RUN, page == 0 && install);
    {
        wchar_t text[64];
        if (page == 2) {
            wcscpy_s(text, 64, L"Finish");
        } else if (g_ui.uninstall) {
            wcscpy_s(text, 64, L"Uninstall");
        } else {
            wcscpy_s(text, 64, L"Install");
        }
        SetWindowTextW(GetDlgItem(hwnd, IDC_NEXT), text);
    }
    EnableWindow(GetDlgItem(hwnd, IDC_NEXT), !g_ui.busy);
    EnableWindow(GetDlgItem(hwnd, IDCANCEL), TRUE);
    if (page != 0) {
        SetWindowTextW(GetDlgItem(hwnd, IDC_TITLE), g_ui.uninstall ? L"Uninstalling" : L"Installing");
    } else {
        ui_set_welcome_text(hwnd);
    }
#undef SHOW
}

static BOOL browse_folder(HWND hwnd, wchar_t *out, size_t cch)
{
    BROWSEINFOW bi;
    LPITEMIDLIST pidl;
    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = hwnd;
    bi.lpszTitle = L"Select install folder";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    pidl = SHBrowseForFolderW(&bi);
    if (!pidl) {
        return FALSE;
    }
    if (!SHGetPathFromIDListW(pidl, out)) {
        CoTaskMemFree(pidl);
        return FALSE;
    }
    CoTaskMemFree(pidl);
    return TRUE;
}

static void ui_start(HWND hwnd)
{
    if (g_ui.busy) {
        return;
    }
    if (!g_ui.uninstall) {
        GetDlgItemTextW(hwnd, IDC_DIREDIT, g_ui.destDir, GSU_MAX_PATH);
        trim_w(g_ui.destDir);
        gsu_normalize_path(g_ui.destDir);
        gsu_path_strip_trailing_sep(g_ui.destDir);
        if (!g_ui.destDir[0] || !gsu_path_is_absolute(g_ui.destDir) ||
            (wcslen(g_ui.destDir) == 3 && g_ui.destDir[1] == L':')) {
            MessageBoxW(hwnd, L"Please enter a valid install folder (for example D:\\Apps\\MyApp).", L"Install",
                        MB_OK | MB_ICONWARNING);
            return;
        }
    }
    memset(&g_ui.ctx, 0, sizeof(g_ui.ctx));
    g_ui.busy = TRUE;
    g_ui.ctx.pkg = g_uninstallMode ? NULL : &g_pkg;
    g_ui.ctx.uninstall = g_ui.uninstall;
    g_ui.ctx.hLog = g_hLog;
    g_ui.ctx.progress = ui_progress_cb;
    g_ui.ctx.allUsers = g_args.allUsersSet ? g_args.allUsers
                      : (g_ui.uninstall ? g_meta.allUsers : g_pkg.app.allUsers);
    if (g_ui.uninstall) {
        wcsncpy_s(g_ui.ctx.destDir, GSU_MAX_PATH, g_ui.installDir, _TRUNCATE);
    } else {
        wcsncpy_s(g_ui.ctx.destDir, GSU_MAX_PATH, g_ui.destDir, _TRUNCATE);
        g_ui.ctx.desktopShortcut = IsDlgButtonChecked(hwnd, IDC_DESKTOP) == BST_CHECKED;
        g_ui.runApp = IsDlgButtonChecked(hwnd, IDC_RUN) == BST_CHECKED;
    }
    ui_show_page(hwnd, 1);
    SetDlgItemTextW(hwnd, IDC_STATUS, g_ui.uninstall ? L"Deleting files..." : L"Extracting files...");
    SendDlgItemMessageW(hwnd, IDC_PROGRESS, PBM_SETPOS, 0, 0);
    SetWindowTextW(GetDlgItem(hwnd, IDCANCEL), L"Cancel");
    g_ui.thread = CreateThread(NULL, 0, worker_thread, &g_ui.ctx, 0, NULL);
    if (!g_ui.thread) {
        g_ui.busy = FALSE;
        MessageBoxW(hwnd, L"Failed to start the installation thread.", L"Install", MB_OK | MB_ICONERROR);
        ui_show_page(hwnd, 0);
    }
}

static void ui_finish(HWND hwnd)
{
    if (!g_ui.uninstall && g_ui.runApp && g_ui.launchTarget[0] && gsu_file_exists(g_ui.launchTarget)) {
        ShellExecuteW(NULL, L"open", g_ui.launchTarget, NULL, g_ui.destDir, SW_SHOWNORMAL);
    }
    EndDialog(hwnd, 0);
}

static void set_window_icon(HWND hwnd)
{
    HICON icon;
    icon = (HICON)LoadImageW(g_hInst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 0, 0,
                             LR_DEFAULTSIZE);
    if (!icon) {
        icon = LoadIconW(NULL, IDI_APPLICATION);
    }
    SendMessageW(hwnd, WM_SETICON, ICON_BIG, (LPARAM)icon);
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)icon);
}

static INT_PTR CALLBACK dlg_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    (void)lParam;
    switch (msg) {
    case WM_INITDIALOG:
        g_ui.hwnd = hwnd;
        set_window_icon(hwnd);
        add_font(hwnd);
        SendDlgItemMessageW(hwnd, IDC_PROGRESS, PBM_SETRANGE32, 0, 1000);
        SendDlgItemMessageW(hwnd, IDC_PROGRESS, PBM_SETPOS, 0, 0);
        g_ui.page = 0;
        g_ui.busy = FALSE;
        if (g_ui.uninstall) {
            wchar_t title[512];
            swprintf_s(title, 512, L"Uninstall %ls", g_meta.name[0] ? g_meta.name : L"Program");
            SetWindowTextW(hwnd, title);
        } else {
            SetWindowTextW(hwnd, g_pkg.app.name);
            SetDlgItemTextW(hwnd, IDC_DIREDIT, g_ui.destDir);
            if (g_pkg.app.desktopDefault) {
                CheckDlgButton(hwnd, IDC_DESKTOP, BST_CHECKED);
            }
            if (g_pkg.app.launch[0] && !g_args.nolaunch) {
                CheckDlgButton(hwnd, IDC_RUN, BST_CHECKED);
            }
        }
        ui_show_page(hwnd, 0);
        center_window(hwnd);
        SetFocus(GetDlgItem(hwnd, g_ui.uninstall ? IDC_NEXT : IDC_DIREDIT));
        return FALSE;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDC_NEXT:
        case IDOK:
            if (g_ui.page == 0) {
                ui_start(hwnd);
            } else if (g_ui.page == 2) {
                ui_finish(hwnd);
            }
            return TRUE;
        case IDCANCEL:
            if (g_ui.busy) {
                InterlockedExchange(&g_ui.ctx.cancel, 1);
                EnableWindow(GetDlgItem(hwnd, IDCANCEL), FALSE);
                SetDlgItemTextW(hwnd, IDC_STATUS, L"Cancelling...");
            } else {
                EndDialog(hwnd, 1);
            }
            return TRUE;
        case IDC_BROWSE:
            if (browse_folder(hwnd, g_ui.destDir, GSU_MAX_PATH)) {
                SetDlgItemTextW(hwnd, IDC_DIREDIT, g_ui.destDir);
            }
            return TRUE;
        default:
            break;
        }
        return FALSE;
    case WM_GSU_PROGRESS:
        SendDlgItemMessageW(hwnd, IDC_PROGRESS, PBM_SETPOS, (WPARAM)(wParam * 10), 0);
        {
            wchar_t status[512];
            EnterCriticalSection(&g_cs);
            wcsncpy_s(status, 512, g_status, _TRUNCATE);
            LeaveCriticalSection(&g_cs);
            SetDlgItemTextW(hwnd, IDC_STATUS, status);
        }
        return TRUE;
    case WM_GSU_DONE:
        g_ui.busy = FALSE;
        if (g_ui.ctx.errCode == ERROR_CANCELLED) {
            EndDialog(hwnd, 1);
            return TRUE;
        }
        if (g_ui.ctx.errCode) {
            wchar_t title[128];
            wcsncpy_s(title, 128, g_ui.uninstall ? L"Uninstall failed" : L"Install failed", _TRUNCATE);
            MessageBoxW(hwnd, g_ui.ctx.errMsg, title, MB_OK | MB_ICONERROR);
            if (g_ui.uninstall) {
                EndDialog(hwnd, 1);
            } else {
                ui_show_page(hwnd, 0);
            }
            return TRUE;
        }
        if (g_ui.thread) {
            CloseHandle(g_ui.thread);
            g_ui.thread = NULL;
        }
        if (g_ui.uninstall) {
            SetWindowTextW(GetDlgItem(hwnd, IDC_TITLE), L"Uninstall complete");
            SetWindowTextW(GetDlgItem(hwnd, IDC_SUBTITLE),
                           L"The program has been removed from this computer.\r\nClick \"Finish\" to close.");
            ui_show_page(hwnd, 2);
            SetWindowTextW(GetDlgItem(hwnd, IDC_TITLE), L"Uninstall complete");
        } else {
            wchar_t text[1024];
            resolve_launch_target(&g_pkg.app, g_ui.ctx.destDir, g_ui.launchTarget, GSU_MAX_PATH);
            if (g_ui.runApp && g_ui.launchTarget[0] && gsu_file_exists(g_ui.launchTarget) &&
                !g_args.nolaunch) {
                swprintf_s(text, 1024, L"Installation complete.\r\nClick \"Finish\" to run %ls now.",
                           g_pkg.app.name);
            } else {
                wcsncpy_s(text, 1024, L"Installation complete. Click \"Finish\" to close.", _TRUNCATE);
            }
            SetWindowTextW(GetDlgItem(hwnd, IDC_SUBTITLE), text);
            ui_show_page(hwnd, 2);
            SetWindowTextW(GetDlgItem(hwnd, IDC_TITLE), L"Installation complete");
        }
        SetFocus(GetDlgItem(hwnd, IDC_NEXT));
        return TRUE;
    case WM_CLOSE:
        if (g_ui.busy) {
            InterlockedExchange(&g_ui.ctx.cancel, 1);
        } else {
            EndDialog(hwnd, 1);
        }
        return TRUE;
    case WM_DESTROY:
        if (g_ui.thread) {
            WaitForSingleObject(g_ui.thread, 3000);
            CloseHandle(g_ui.thread);
            g_ui.thread = NULL;
        }
        if (g_ui.titleFont) {
            DeleteObject(g_ui.titleFont);
            g_ui.titleFont = NULL;
        }
        g_ui.hwnd = NULL;
        return TRUE;
    default:
        break;
    }
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* startup                                                            */
/* ------------------------------------------------------------------ */

static void read_uninstall_meta(void)
{
    wchar_t metaPath[GSU_MAX_PATH];
    char tmp[2048];
    wchar_t *w;
    memset(&g_meta, 0, sizeof(g_meta));
    swprintf_s(metaPath, GSU_MAX_PATH, L"%ls\\gsetup.meta", g_installDir);
    g_meta.allUsers = FALSE;
    if (meta_file_get(metaPath, GSU_META_INSTALL_ALLUSERS, tmp, sizeof(tmp))) {
        g_meta.allUsers = !strcmp(tmp, "1");
    }
    if (meta_file_get(metaPath, GSU_META_APP_NAME, tmp, sizeof(tmp))) {
        w = gsu_utf8_to_w(tmp);
        if (w) {
            wcsncpy_s(g_meta.name, 256, w, _TRUNCATE);
            gsu_free(w);
        }
    }
    if (meta_file_get(metaPath, GSU_META_APP_ID, tmp, sizeof(tmp))) {
        w = gsu_utf8_to_w(tmp);
        if (w) {
            wcsncpy_s(g_meta.appid, 256, w, _TRUNCATE);
            gsu_free(w);
        }
    }
    if (meta_file_get(metaPath, GSU_META_APP_VERSION, tmp, sizeof(tmp))) {
        w = gsu_utf8_to_w(tmp);
        if (w) {
            wcsncpy_s(g_meta.version, 64, w, _TRUNCATE);
            gsu_free(w);
        }
    }
    if (!g_meta.name[0]) {
        wcsncpy_s(g_meta.name, 256, L"Application", _TRUNCATE);
    }
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, PWSTR cmdLine, int nCmdShow)
{
    wchar_t err[1024];
    wchar_t selfPath[GSU_MAX_PATH];
    const wchar_t *base;
    BOOL opened;
    INITCOMMONCONTROLSEX icc;
    int rc = 0;

    (void)hPrev;
    (void)cmdLine;
    (void)nCmdShow;
    g_hInst = hInst;
    memset(&g_pkg, 0, sizeof(g_pkg));
    g_pkg.hSelf = INVALID_HANDLE_VALUE;
    memset(&g_ui, 0, sizeof(g_ui));
    InitializeCriticalSection(&g_cs);

    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);
    OleInitialize(NULL);

    parse_args();

    if (!gsu_get_self_path(selfPath, GSU_MAX_PATH)) {
        return 2;
    }
    base = gsu_path_basename(selfPath);
    wcsncpy_s(g_ui.installDir, GSU_MAX_PATH, selfPath, _TRUNCATE);
    {
        wchar_t *p = wcsrchr(g_ui.installDir, L'\\');
        if (p) {
            *p = 0;
        }
    }

    opened = package_open(&g_pkg, err, 1024);
    g_uninstallMode = g_args.uninstall || !_wcsicmp(base, L"uninstall.exe") || !opened;

    if (g_args.logPath[0]) {
        g_hLog = gsu_log_open(g_args.logPath);
    }
    gsu_log_line(g_hLog, L"gsetup stub %ls", GSU_PRODUCT_VERSION);
    gsu_log_line(g_hLog, L"self=%ls uninstall=%d silent=%d", selfPath, g_uninstallMode,
                 g_args.silent);

    if (g_uninstallMode && !opened && !g_args.uninstall &&
        _wcsicmp(base, L"uninstall.exe") != 0) {
        wchar_t metaPath[GSU_MAX_PATH];
        swprintf_s(metaPath, GSU_MAX_PATH, L"%ls\\gsetup.meta", g_ui.installDir);
        if (!gsu_file_exists(metaPath)) {
            show_error(L"gsetup installer", L"This executable is not a valid gsetup installer.");
            if (g_hLog != INVALID_HANDLE_VALUE) {
                gsu_log_close(g_hLog);
            }
            package_close(&g_pkg);
            return 1;
        }
    }
    if (!g_uninstallMode && !opened) {
        show_error(L"Install failed", err);
        if (g_hLog != INVALID_HANDLE_VALUE) {
            gsu_log_close(g_hLog);
        }
        return 1;
    }
    if (g_uninstallMode && !opened) {
        read_uninstall_meta();
    }

    /* elevation: required for per-machine installs / uninstalls */
    {
        BOOL needElevation = FALSE;
        if (g_uninstallMode) {
            needElevation = g_meta.allUsers || (g_args.allUsersSet && g_args.allUsers);
        } else {
            BOOL allUsers = g_args.allUsersSet ? g_args.allUsers : g_pkg.app.allUsers;
            needElevation = allUsers;
        }
        if (needElevation && !is_process_elevated()) {
            int childRc = 0;
            if (relaunch_elevated(&childRc)) {
                gsu_log_line(g_hLog, L"relaunched elevated, child exit %d", childRc);
                if (g_hLog != INVALID_HANDLE_VALUE) {
                    gsu_log_close(g_hLog);
                }
                package_close(&g_pkg);
                OleUninitialize();
                DeleteCriticalSection(&g_cs);
                return childRc;
            }
        }
    }

    if (g_uninstallMode) {
        if (g_args.silent) {
            rc = run_silent_uninstall();
        } else {
            INT_PTR dlgResult;
            g_ui.uninstall = TRUE;
            wcsncpy_s(g_ui.destDir, GSU_MAX_PATH, g_ui.installDir, _TRUNCATE);
            dlgResult = DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_INSTALLER), NULL, dlg_proc, 0);
            rc = (dlgResult == 0) ? 0 : 1;
        }
    } else {
        if (g_args.silent) {
            rc = run_silent_install();
        } else {
            {
                wchar_t dest[GSU_MAX_PATH];
                BOOL allUsers = g_args.allUsersSet ? g_args.allUsers : g_pkg.app.allUsers;
                if (g_args.dir[0]) {
                    wcsncpy_s(dest, GSU_MAX_PATH, g_args.dir, _TRUNCATE);
                } else if (!default_install_dir(&g_pkg.app, allUsers, dest, GSU_MAX_PATH)) {
                    show_error(L"Install failed", L"Cannot determine the default install folder.");
                    if (g_hLog != INVALID_HANDLE_VALUE) {
                        gsu_log_close(g_hLog);
                    }
                    return 1;
                }
                gsu_normalize_path(dest);
                gsu_path_strip_trailing_sep(dest);
                wcsncpy_s(g_ui.destDir, GSU_MAX_PATH, dest, _TRUNCATE);
            }
            {
                INT_PTR dlgResult = DialogBoxParamW(g_hInst, MAKEINTRESOURCEW(IDD_INSTALLER),
                                                    NULL, dlg_proc, 0);
                rc = (dlgResult == 0) ? 0 : 1;
            }
        }
    }
    gsu_log_line(g_hLog, L"exit %d", rc);
    if (g_hLog != INVALID_HANDLE_VALUE) {
        gsu_log_close(g_hLog);
    }
    package_close(&g_pkg);
    OleUninitialize();
    DeleteCriticalSection(&g_cs);
    return rc;
}
