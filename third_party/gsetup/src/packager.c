/* packager.c - gsetup-pack: turn an existing folder into a single .exe installer.
 *
 * Usage:
 *   gsetup-pack.exe --folder <dir> [--output <setup.exe>] [options]
 *
 * The output executable is a copy of the gsetup installer stub with a
 * compressed payload, a UTF-8 metadata blob and a footer appended.
 *
 * MIT License, see LICENSE.  Windows built-in APIs only.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "gsetup.h"
#include "util.h"
#include "compress.h"

#include <shellapi.h>
#include <shlwapi.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")

#define PACK_MAX_ITEMS 2000000

typedef struct Options {
    wchar_t folder[GSU_MAX_PATH];
    wchar_t output[GSU_MAX_PATH];
    wchar_t stub[GSU_MAX_PATH];
    char    name[256];
    char    version[64];
    char    publisher[256];
    char    appid[256];
    char    descr[1024];
    char    dirname[128];
    char    launch[512];
    char    icon[512];
    BOOL    allUsers;
    BOOL    desktop;
    BOOL    noCompress;
    BOOL    verbose;
    BOOL    quiet;
    uint32_t algo;
    wchar_t **excludes;
    size_t  excludeCount;
} Options;

typedef struct ScanItem {
    wchar_t *rel;
    DWORD    attrs;
    uint64_t size;
    uint64_t mtime; /* FILETIME */
    BOOL     isDir;
} ScanItem;

typedef struct ScanList {
    ScanItem *items;
    size_t    count;
    size_t    cap;
} ScanList;

typedef struct OutBlock {
    uint64_t dataOffset;
    uint32_t origSize;
    uint32_t storedSize;
    uint32_t algo;
} OutBlock;

typedef struct OutFile {
    wchar_t  *rel;
    DWORD     attrs;
    uint64_t  mtime;
    uint64_t  size;
    uint8_t   sha256[32];
    uint32_t  firstBlock;
    uint32_t  blockCount;
    BOOL      isDir;
} OutFile;

static void die(const wchar_t *fmt, ...)
{
    va_list ap;
    wchar_t buf[4096];
    va_start(ap, fmt);
    _vsnwprintf_s(buf, 4096, _TRUNCATE, fmt, ap);
    va_end(ap);
    fwprintf(stderr, L"gsetup-pack: error: %ls\n", buf);
    ExitProcess(1);
}

static void usage(void)
{
    wprintf(L"gsetup-pack %ls - package a folder into a single Windows installer\n\n", GSU_PRODUCT_VERSION);
    wprintf(L"Usage:\n");
    wprintf(L"  gsetup-pack --folder <dir> [--output <setup.exe>] [options]\n\n");
    wprintf(L"Options:\n");
    wprintf(L"  -f, --folder <dir>       folder to package (required)\n");
    wprintf(L"  -o, --output <file>      output installer path (default: <folder>-setup.exe)\n");
    wprintf(L"      --stub <file>        installer stub (default: gsetup-stub.exe next to this exe)\n");
    wprintf(L"      --name <text>        display name (default: folder name)\n");
    wprintf(L"      --version <text>     version (default: 1.0.0)\n");
    wprintf(L"      --publisher <text>   publisher\n");
    wprintf(L"      --id <text>          application id for registry/shortcuts\n");
    wprintf(L"      --description <t>    one line description\n");
    wprintf(L"      --dirname <text>     sub folder name under Programs (default: name)\n");
    wprintf(L"      --launch <relpath>   exe to launch after install, relative to install dir\n");
    wprintf(L"      --icon <relpath>     icon file inside the payload to use for shortcuts\n");
    wprintf(L"      --all-users          install to Program Files for all users (needs admin)\n");
    wprintf(L"      --desktop            create a desktop shortcut by default in the GUI\n");
    wprintf(L"      --no-compress        store files without compression\n");
    wprintf(L"      --algo <mszip|xpress>  requested mode; blocks are stored as deflate (default: mszip)\n");
    wprintf(L"      --exclude <pattern>  skip files matching a wildcard (repeatable, comma ok)\n");
    wprintf(L"      --config <file>      read options from a key=value file first\n");
    wprintf(L"  -v, --verbose            print every packaged file\n");
    wprintf(L"  -q, --quiet              only print the summary line\n");
    wprintf(L"  -h, --help               show this help\n");
}

/* ------------------------------------------------------------------ */
/* options                                                            */
/* ------------------------------------------------------------------ */

static void set_utf8_field(char *dst, size_t dch, const wchar_t *src)
{
    char *u;
    if (!src) {
        dst[0] = 0;
        return;
    }
    u = gsu_w_to_utf8(src);
    if (!u) {
        dst[0] = 0;
        return;
    }
    strncpy_s(dst, dch, u, _TRUNCATE);
    gsu_free(u);
}

static void add_exclude(Options *o, const wchar_t *spec)
{
    wchar_t *copy;
    if (!spec || !*spec) {
        return;
    }
    copy = wcsdup_alloc(spec);
    o->excludes = (wchar_t **)gsu_realloc(o->excludes, (o->excludeCount + 1) * sizeof(wchar_t *));
    o->excludes[o->excludeCount++] = copy;
}

static void add_excludes_csv(Options *o, const wchar_t *spec)
{
    wchar_t *copy = wcsdup_alloc(spec);
    wchar_t *p = copy;
    while (p && *p) {
        wchar_t *comma = wcschr(p, L',');
        if (comma) {
            *comma = 0;
        }
        while (*p == L' ' || *p == L'\t') {
            p++;
        }
        if (*p) {
            add_exclude(o, p);
        }
        if (!comma) {
            break;
        }
        p = comma + 1;
    }
    gsu_free(copy);
}

static BOOL parse_bool(const char *v)
{
    if (!v) {
        return FALSE;
    }
    if (!_stricmp(v, "1") || !_stricmp(v, "yes") || !_stricmp(v, "true") || !_stricmp(v, "on")) {
        return TRUE;
    }
    return FALSE;
}

static void trim_eol(char *s)
{
    size_t n;
    if (!s) {
        return;
    }
    n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) {
        s[--n] = 0;
    }
}

static void apply_config_value(Options *o, const char *key, const char *value)
{
    wchar_t *wv = gsu_utf8_to_w(value);
    if (!wv) {
        return;
    }
    if (!_stricmp(key, "folder")) {
        wcsncpy_s(o->folder, GSU_MAX_PATH, wv, _TRUNCATE);
    } else if (!_stricmp(key, "output")) {
        wcsncpy_s(o->output, GSU_MAX_PATH, wv, _TRUNCATE);
    } else if (!_stricmp(key, "stub")) {
        wcsncpy_s(o->stub, GSU_MAX_PATH, wv, _TRUNCATE);
    } else if (!_stricmp(key, "name")) {
        strncpy_s(o->name, sizeof(o->name), value, _TRUNCATE);
    } else if (!_stricmp(key, "version")) {
        strncpy_s(o->version, sizeof(o->version), value, _TRUNCATE);
    } else if (!_stricmp(key, "publisher")) {
        strncpy_s(o->publisher, sizeof(o->publisher), value, _TRUNCATE);
    } else if (!_stricmp(key, "id")) {
        strncpy_s(o->appid, sizeof(o->appid), value, _TRUNCATE);
    } else if (!_stricmp(key, "description")) {
        strncpy_s(o->descr, sizeof(o->descr), value, _TRUNCATE);
    } else if (!_stricmp(key, "dirname")) {
        strncpy_s(o->dirname, sizeof(o->dirname), value, _TRUNCATE);
    } else if (!_stricmp(key, "launch")) {
        strncpy_s(o->launch, sizeof(o->launch), value, _TRUNCATE);
    } else if (!_stricmp(key, "icon")) {
        strncpy_s(o->icon, sizeof(o->icon), value, _TRUNCATE);
    } else if (!_stricmp(key, "allusers")) {
        o->allUsers = parse_bool(value);
    } else if (!_stricmp(key, "desktop")) {
        o->desktop = parse_bool(value);
    } else if (!_stricmp(key, "compress")) {
        o->noCompress = parse_bool(value) ? FALSE : TRUE;
    } else if (!_stricmp(key, "algo")) {
        if (!_stricmp(value, "xpress")) {
            o->algo = GSU_ALGO_XPRESS_HUFF;
        } else if (!_stricmp(value, "store") || !_stricmp(value, "none")) {
            o->noCompress = TRUE;
        } else {
            o->algo = GSU_ALGO_MSZIP;
        }
    } else if (!_stricmp(key, "exclude")) {
        add_excludes_csv(o, wv);
    } else if (!_stricmp(key, "verbose")) {
        o->verbose = parse_bool(value);
    } else {
        fwprintf(stderr, L"gsetup-pack: warning: unknown config key '%hs'\n", key);
    }
    gsu_free(wv);
}

static void load_config(Options *o, const wchar_t *path)
{
    size_t len = 0;
    char *text = gsu_read_text_file(path, &len);
    char *line, *next;
    if (!text) {
        die(L"cannot read config file: %ls", path);
    }
    line = text;
    while (line && *line) {
        char *eq;
        next = strchr(line, '\n');
        if (next) {
            *next = 0;
            next++;
        }
        trim_eol(line);
        if (*line && *line != '#' && *line != ';' && *line != '[') {
            eq = strchr(line, '=');
            if (eq) {
                char *key = line;
                char *value = eq + 1;
                char *kend = eq;
                while (kend > key && (kend[-1] == ' ' || kend[-1] == '\t')) {
                    kend--;
                }
                *kend = 0;
                while (*value == ' ' || *value == '\t') {
                    value++;
                }
                while (*key == ' ' || *key == '\t') {
                    key++;
                }
                apply_config_value(o, key, value);
            }
        }
        line = next;
    }
    gsu_free(text);
}

/* ------------------------------------------------------------------ */
/* scanning                                                           */
/* ------------------------------------------------------------------ */

static void scan_push(ScanList *list, const wchar_t *rel, DWORD attrs, uint64_t size,
                      uint64_t mtime, BOOL isDir)
{
    if (list->count >= PACK_MAX_ITEMS) {
        die(L"too many files to package");
    }
    if (list->count == list->cap) {
        list->cap = list->cap ? list->cap * 2 : 256;
        list->items = (ScanItem *)gsu_realloc(list->items, list->cap * sizeof(ScanItem));
    }
    list->items[list->count].rel = wcsdup_alloc(rel);
    list->items[list->count].attrs = attrs;
    list->items[list->count].size = size;
    list->items[list->count].mtime = mtime;
    list->items[list->count].isDir = isDir;
    list->count++;
}

static BOOL is_excluded(const Options *o, const wchar_t *rel)
{
    size_t i;
    const wchar_t *base = gsu_path_basename(rel);
    for (i = 0; i < o->excludeCount; i++) {
        const wchar_t *pat = o->excludes[i];
        size_t plen;
        if (PathMatchSpecW(rel, pat) || PathMatchSpecW(base, pat)) {
            return TRUE;
        }
        plen = wcslen(pat);
        if (plen > 0 && wcsncmp(rel, pat, plen) == 0 && (rel[plen] == L'\\' || rel[plen] == 0)) {
            return TRUE;
        }
    }
    return FALSE;
}

static int cmp_rel(const void *a, const void *b)
{
    const ScanItem *x = (const ScanItem *)a;
    const ScanItem *y = (const ScanItem *)b;
    return _wcsicmp(x->rel, y->rel);
}

static void scan_dir(ScanList *list, const Options *o, const wchar_t *rootAbs,
                     const wchar_t *relDir, const wchar_t *outAbs)
{
    wchar_t pattern[GSU_MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    if (relDir && *relDir) {
        swprintf_s(pattern, GSU_MAX_PATH, L"%ls\\%ls\\*", rootAbs, relDir);
    } else {
        swprintf_s(pattern, GSU_MAX_PATH, L"%ls\\*", rootAbs);
    }
    h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        wchar_t rel[GSU_MAX_PATH];
        wchar_t full[GSU_MAX_PATH];
        uint64_t mtime;
        LARGE_INTEGER li;
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) {
            continue;
        }
        if (relDir && *relDir) {
            swprintf_s(rel, GSU_MAX_PATH, L"%ls\\%ls", relDir, fd.cFileName);
        } else {
            wcsncpy_s(rel, GSU_MAX_PATH, fd.cFileName, _TRUNCATE);
        }
        swprintf_s(full, GSU_MAX_PATH, L"%ls\\%ls", rootAbs, rel);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            fwprintf(stderr, L"gsetup-pack: warning: skipping reparse point %ls\n", rel);
            continue;
        }
        if (_wcsicmp(full, outAbs) == 0) {
            continue; /* never package the output installer itself */
        }
        if (is_excluded(o, rel)) {
            if (o->verbose) {
                wprintf(L"  exclude %ls\n", rel);
            }
            continue;
        }
        li.LowPart = fd.ftLastWriteTime.dwLowDateTime;
        li.HighPart = (LONG)fd.ftLastWriteTime.dwHighDateTime;
        mtime = (uint64_t)li.QuadPart;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            scan_push(list, rel, fd.dwFileAttributes, 0, mtime, TRUE);
            scan_dir(list, o, rootAbs, rel, outAbs);
        } else {
            uint64_t size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            scan_push(list, rel, fd.dwFileAttributes, size, mtime, FALSE);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* ------------------------------------------------------------------ */
/* packaging helpers                                                  */
/* ------------------------------------------------------------------ */

static const wchar_t *find_stub(const Options *o, wchar_t *buf, size_t cch)
{
    wchar_t self[GSU_MAX_PATH];
    wchar_t dir[GSU_MAX_PATH];
    wchar_t cand[GSU_MAX_PATH];
    wchar_t *p;
    if (o->stub[0]) {
        wcsncpy_s(buf, cch, o->stub, _TRUNCATE);
        return buf;
    }
    if (!gsu_get_self_path(self, GSU_MAX_PATH)) {
        die(L"cannot determine own path");
    }
    wcsncpy_s(dir, GSU_MAX_PATH, self, _TRUNCATE);
    p = wcsrchr(dir, L'\\');
    if (p) {
        *p = 0;
    }
    swprintf_s(cand, GSU_MAX_PATH, L"%ls\\gsetup-stub.exe", dir);
    if (gsu_file_exists(cand)) {
        wcsncpy_s(buf, cch, cand, _TRUNCATE);
        return buf;
    }
    swprintf_s(cand, GSU_MAX_PATH, L"%ls\\gsetup-setup.exe", dir);
    if (gsu_file_exists(cand)) {
        wcsncpy_s(buf, cch, cand, _TRUNCATE);
        return buf;
    }
    die(L"installer stub not found (looked for gsetup-stub.exe next to gsetup-pack.exe); "
        L"use --stub <file>");
    return NULL;
}

static void append_utf8_line(char **buf, size_t *len, size_t *cap, const char *key,
                             const char *value)
{
    size_t need;
    char *clean;
    size_t i, j, vl;
    if (!value) {
        value = "";
    }
    /* meta is a simple line format: newlines in values are not allowed */
    vl = strlen(value);
    clean = (char *)gsu_alloc(vl + 1);
    for (i = 0, j = 0; i < vl; i++) {
        clean[j++] = (value[i] == '\r' || value[i] == '\n') ? ' ' : value[i];
    }
    clean[j] = 0;
    need = strlen(key) + j + 2;
    if (*len + need + 1 > *cap) {
        *cap = (*cap + need + 1) * 2 + 64;
        *buf = (char *)gsu_realloc(*buf, *cap);
    }
    memcpy(*buf + *len, key, strlen(key));
    *len += strlen(key);
    (*buf)[(*len)++] = '=';
    memcpy(*buf + *len, clean, j);
    *len += j;
    (*buf)[(*len)++] = '\n';
    gsu_free(clean);
}

static void build_meta(char **outBuf, size_t *outLen, const Options *o)
{
    char *buf = NULL;
    size_t len = 0, cap = 0;
    append_utf8_line(&buf, &len, &cap, GSU_META_APP_NAME, o->name);
    append_utf8_line(&buf, &len, &cap, GSU_META_APP_VERSION, o->version);
    append_utf8_line(&buf, &len, &cap, GSU_META_APP_PUBLISHER, o->publisher);
    append_utf8_line(&buf, &len, &cap, GSU_META_APP_ID, o->appid);
    append_utf8_line(&buf, &len, &cap, GSU_META_APP_DESCR, o->descr);
    append_utf8_line(&buf, &len, &cap, GSU_META_INSTALL_DIR, o->dirname);
    append_utf8_line(&buf, &len, &cap, GSU_META_INSTALL_LAUNCH, o->launch);
    append_utf8_line(&buf, &len, &cap, GSU_META_INSTALL_ICON, o->icon);
    append_utf8_line(&buf, &len, &cap, GSU_META_INSTALL_ALLUSERS, o->allUsers ? "1" : "0");
    append_utf8_line(&buf, &len, &cap, GSU_META_INSTALL_DESKTOP, o->desktop ? "1" : "0");
    *outBuf = buf;
    *outLen = len;
}

static void write_all(HANDLE h, const void *data, DWORD size, const wchar_t *what)
{
    DWORD written = 0;
    if (size == 0) {
        return;
    }
    if (!WriteFile(h, data, size, &written, NULL) || written != size) {
        die(L"write failed (%ls, error %lu)", what, (unsigned long)GetLastError());
    }
}

static void copy_file_to(HANDLE dst, const wchar_t *srcPath)
{
    HANDLE src;
    BYTE buf[256 * 1024];
    DWORD got = 0;
    src = CreateFileW(srcPath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                      FILE_ATTRIBUTE_NORMAL, NULL);
    if (src == INVALID_HANDLE_VALUE) {
        die(L"cannot open stub %ls (error %lu)", srcPath, (unsigned long)GetLastError());
    }
    while (ReadFile(src, buf, sizeof(buf), &got, NULL) && got > 0) {
        write_all(dst, buf, got, L"stub copy");
    }
    CloseHandle(src);
}

static wchar_t *temp_data_path(void)
{
    wchar_t tmp[GSU_MAX_PATH];
    wchar_t path[GSU_MAX_PATH];
    DWORD n = GetTempPathW(GSU_MAX_PATH, tmp);
    if (n == 0 || n >= GSU_MAX_PATH) {
        wcsncpy_s(tmp, GSU_MAX_PATH, L".\\", _TRUNCATE);
    }
    swprintf_s(path, GSU_MAX_PATH, L"%lsgsetup-%lu-%lu.dat", tmp,
               (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    return wcsdup_alloc(path);
}

static uint64_t now_ms(void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1000.0 / (double)f.QuadPart);
}

static void progress_dot(const Options *o, uint64_t done, uint64_t total)
{
    static int lastPct = -1;
    int pct;
    if (o->quiet || o->verbose || total == 0) {
        return;
    }
    pct = (int)(done * 100 / total);
    if (pct >= 0 && pct <= 100 && pct / 10 > lastPct / 10) {
        wprintf(L"%d%% ", pct);
        fflush(stdout);
        lastPct = pct;
    }
}

int wmain(int argc, wchar_t **argv_ref)
{
    Options o;
    ScanList list;
    OutBlock *blocks = NULL;
    size_t blockCount = 0, blockCap = 0;
    OutFile *outFiles = NULL;
    size_t outFileCount = 0;
    wchar_t stubPath[GSU_MAX_PATH] = {0};
    wchar_t outAbs[GSU_MAX_PATH] = {0};
    wchar_t folderAbs[GSU_MAX_PATH] = {0};
    wchar_t tempPath[GSU_MAX_PATH] = {0};
    HANDLE hTemp = INVALID_HANDLE_VALUE;
    uint64_t tempDataSize = 0;
    int i;
    int argi;
    wchar_t **argv;
    wchar_t *configPath = NULL;
    uint64_t totalOrig = 0, totalStored = 0, totalBytes = 0;
    uint64_t started;
    char *meta = NULL;
    size_t metaLen = 0;

    (void)argv_ref;
    /* make sure UTF-8 (Chinese) paths print correctly when stdout is a pipe */
    SetConsoleOutputCP(CP_UTF8);
    _setmode(_fileno(stdout), _O_U8TEXT);
    _setmode(_fileno(stderr), _O_U8TEXT);
    argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        return 2;
    }
    memset(&o, 0, sizeof(o));
    memset(&list, 0, sizeof(list));
    strncpy_s(o.version, sizeof(o.version), "1.0.0", _TRUNCATE);
    o.algo = GSU_ALGO_MSZIP;

    /* first pass: --config */
    for (argi = 1; argi < argc; argi++) {
        const wchar_t *a = argv[argi];
        if (!_wcsicmp(a, L"--config") || !_wcsicmp(a, L"-c")) {
            if (argi + 1 < argc) {
                configPath = wcsdup_alloc(argv[++argi]);
            }
        } else if (!_wcsnicmp(a, L"--config=", 9)) {
            configPath = wcsdup_alloc(a + 9);
        }
    }
    if (configPath) {
        load_config(&o, configPath);
        gsu_free(configPath);
    }

    /* second pass: command line, overriding config */
    for (argi = 1; argi < argc; argi++) {
        const wchar_t *arg = argv[argi];
        const wchar_t *name = arg;
        const wchar_t *val = NULL;
        wchar_t nameBuf[256];
        if (arg[0] == L'-' && arg[1] == L'-') {
            const wchar_t *eqp = wcschr(arg, L'=');
            if (eqp) {
                size_t n = (size_t)(eqp - arg);
                if (n < 256) {
                    memcpy(nameBuf, arg, n * sizeof(wchar_t));
                    nameBuf[n] = 0;
                    name = nameBuf;
                    val = eqp + 1;
                }
            }
        }
#define NEED_VALUE() \
    do { \
        if (!val) { \
            if (argi + 1 < argc) { val = argv[++argi]; } \
            else { die(L"missing value for %ls", name); } \
        } \
    } while (0)
#define IS(x) (!_wcsicmp(name, x))
        if (IS(L"--help") || IS(L"-h") || IS(L"-?")) {
            usage();
            return 0;
        } else if (IS(L"--folder") || IS(L"-f")) {
            NEED_VALUE();
            wcsncpy_s(o.folder, GSU_MAX_PATH, val, _TRUNCATE);
        } else if (IS(L"--output") || IS(L"-o")) {
            NEED_VALUE();
            wcsncpy_s(o.output, GSU_MAX_PATH, val, _TRUNCATE);
        } else if (IS(L"--stub")) {
            NEED_VALUE();
            wcsncpy_s(o.stub, GSU_MAX_PATH, val, _TRUNCATE);
        } else if (IS(L"--name")) {
            NEED_VALUE();
            set_utf8_field(o.name, sizeof(o.name), val);
        } else if (IS(L"--version")) {
            NEED_VALUE();
            set_utf8_field(o.version, sizeof(o.version), val);
        } else if (IS(L"--publisher")) {
            NEED_VALUE();
            set_utf8_field(o.publisher, sizeof(o.publisher), val);
        } else if (IS(L"--id")) {
            NEED_VALUE();
            set_utf8_field(o.appid, sizeof(o.appid), val);
        } else if (IS(L"--description")) {
            NEED_VALUE();
            set_utf8_field(o.descr, sizeof(o.descr), val);
        } else if (IS(L"--dirname")) {
            NEED_VALUE();
            set_utf8_field(o.dirname, sizeof(o.dirname), val);
        } else if (IS(L"--launch")) {
            NEED_VALUE();
            set_utf8_field(o.launch, sizeof(o.launch), val);
        } else if (IS(L"--icon")) {
            NEED_VALUE();
            set_utf8_field(o.icon, sizeof(o.icon), val);
        } else if (IS(L"--all-users")) {
            o.allUsers = TRUE;
        } else if (IS(L"--desktop")) {
            o.desktop = TRUE;
        } else if (IS(L"--no-compress")) {
            o.noCompress = TRUE;
        } else if (IS(L"--algo")) {
            NEED_VALUE();
            if (!_wcsicmp(val, L"xpress")) {
                o.algo = GSU_ALGO_XPRESS_HUFF;
            } else if (!_wcsicmp(val, L"store") || !_wcsicmp(val, L"none")) {
                o.noCompress = TRUE;
            } else {
                o.algo = GSU_ALGO_MSZIP;
            }
        } else if (IS(L"--exclude")) {
            NEED_VALUE();
            add_excludes_csv(&o, val);
        } else if (IS(L"--config") || IS(L"-c")) {
            if (!val && argi + 1 < argc) {
                argi++; /* already loaded in the first pass */
            }
        } else if (IS(L"--verbose") || IS(L"-v")) {
            o.verbose = TRUE;
        } else if (IS(L"--quiet") || IS(L"-q")) {
            o.quiet = TRUE;
        } else if (arg[0] == L'-' && arg[1] != 0 && !val) {
            die(L"unknown option: %ls (try --help)", arg);
        } else if (val) {
            die(L"unknown option: %ls (try --help)", name);
        } else {
            if (!o.folder[0]) {
                wcsncpy_s(o.folder, GSU_MAX_PATH, arg, _TRUNCATE);
            } else if (!o.output[0]) {
                wcsncpy_s(o.output, GSU_MAX_PATH, arg, _TRUNCATE);
            } else {
                die(L"unexpected argument: %ls", arg);
            }
        }
#undef NEED_VALUE
#undef IS
    }
    LocalFree(argv);

    if (!o.folder[0]) {
        usage();
        return 2;
    }
    gsu_normalize_path(o.folder);
    gsu_path_strip_trailing_sep(o.folder);
    if (!gsu_dir_exists(o.folder)) {
        die(L"source folder does not exist: %ls", o.folder);
    }
    if (!GetFullPathNameW(o.folder, GSU_MAX_PATH, folderAbs, NULL)) {
        die(L"cannot resolve folder path: %ls", o.folder);
    }
    gsu_path_strip_trailing_sep(folderAbs);

    if (!o.name[0]) {
        set_utf8_field(o.name, sizeof(o.name), gsu_path_basename(folderAbs));
    }
    if (!o.dirname[0]) {
        strncpy_s(o.dirname, sizeof(o.dirname), o.name, _TRUNCATE);
    }
    if (!o.appid[0]) {
        strncpy_s(o.appid, sizeof(o.appid), o.dirname, _TRUNCATE);
    }
    if (!o.output[0]) {
        wchar_t parent[GSU_MAX_PATH];
        wcsncpy_s(parent, GSU_MAX_PATH, folderAbs, _TRUNCATE);
        {
            wchar_t *p = wcsrchr(parent, L'\\');
            if (p) {
                *p = 0;
            }
        }
        {
            const wchar_t *base = gsu_path_basename(folderAbs);
            if (parent[0]) {
                swprintf_s(o.output, GSU_MAX_PATH, L"%ls\\%ls-setup.exe", parent, base);
            } else {
                swprintf_s(o.output, GSU_MAX_PATH, L"%ls-setup.exe", base);
            }
        }
    }
    gsu_normalize_path(o.output);
    if (!GetFullPathNameW(o.output, GSU_MAX_PATH, outAbs, NULL)) {
        die(L"cannot resolve output path: %ls", o.output);
    }
    wcsncpy_s(o.output, GSU_MAX_PATH, outAbs, _TRUNCATE);

    find_stub(&o, stubPath, GSU_MAX_PATH);
    if (!gsu_file_exists(stubPath)) {
        die(L"installer stub not found: %ls", stubPath);
    }
    /* reject a stub that already carries a payload */
    {
        HANDLE hs = CreateFileW(stubPath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, NULL);
        if (hs != INVALID_HANDLE_VALUE) {
            int64_t sz = gsu_file_size(stubPath);
            if (sz > (int64_t)sizeof(GsuFooter)) {
                GsuFooter f;
                DWORD got = 0;
                LARGE_INTEGER pos;
                pos.QuadPart = sz - (int64_t)sizeof(f);
                SetFilePointerEx(hs, pos, NULL, FILE_BEGIN);
                if (ReadFile(hs, &f, sizeof(f), &got, NULL) && got == sizeof(f) &&
                    !memcmp(f.magic, GSU_FOOTER_MAGIC, GSU_FOOTER_MAGIC_LEN)) {
                    CloseHandle(hs);
                    die(L"stub already contains a payload: %ls", stubPath);
                }
            }
            CloseHandle(hs);
        }
    }

    started = now_ms();
    if (!o.quiet) {
        wprintf(L"gsetup-pack %ls\n", GSU_PRODUCT_VERSION);
        wprintf(L"  source : %ls\n", folderAbs);
        wprintf(L"  output : %ls\n", outAbs);
        wprintf(L"  stub   : %ls\n", stubPath);
        if (o.noCompress) {
            wprintf(L"  compress: none\n");
        } else {
            wprintf(L"  compress: %ls (%ls)\n", gsu_algo_name(o.algo),
                    gsu_compress_available() ? L"miniz deflate" : L"unavailable, storing");
        }
    }

    /* scan */
    scan_dir(&list, &o, folderAbs, L"", outAbs);
    qsort(list.items, list.count, sizeof(ScanItem), cmp_rel);
    {
        size_t totalFiles = 0, totalDirs = 0;
        for (i = 0; i < (int)list.count; i++) {
            if (list.items[i].isDir) {
                totalDirs++;
            } else {
                totalFiles++;
                totalBytes += list.items[i].size;
            }
        }
        if (!o.quiet) {
            wprintf(L"  items  : %llu files, %llu folders (%llu bytes)\n",
                    (unsigned long long)totalFiles, (unsigned long long)totalDirs,
                    (unsigned long long)totalBytes);
        }
    }

    /* build payload data */
    {
        wchar_t *tp = temp_data_path();
        wcsncpy_s(tempPath, GSU_MAX_PATH, tp, _TRUNCATE);
        gsu_free(tp);
    }
    hTemp = CreateFileW(tempPath, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (hTemp == INVALID_HANDLE_VALUE) {
        die(L"cannot create temporary payload file (%ls, error %lu)", tempPath,
            (unsigned long)GetLastError());
    }

    outFiles = (OutFile *)gsu_alloc(list.count * sizeof(OutFile));
    outFileCount = list.count;
    memset(outFiles, 0, list.count * sizeof(OutFile));

    for (i = 0; i < (int)list.count; i++) {
        ScanItem *it = &list.items[i];
        OutFile *of = &outFiles[i];
        of->rel = it->rel;
        of->attrs = it->attrs;
        of->mtime = it->mtime;
        of->size = it->size;
        of->firstBlock = (uint32_t)blockCount;
        of->isDir = it->isDir;
        if (!it->isDir) {
            wchar_t full[GSU_MAX_PATH];
            HANDLE hSrc;
            GsuSha256 sha;
            swprintf_s(full, GSU_MAX_PATH, L"%ls\\%ls", folderAbs, it->rel);
            if (o.verbose) {
                wprintf(L"  + %ls (%llu bytes)\n", it->rel, (unsigned long long)it->size);
            }
            hSrc = CreateFileW(full, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, NULL);
            if (hSrc == INVALID_HANDLE_VALUE) {
                die(L"cannot open %ls (error %lu)", full, (unsigned long)GetLastError());
            }
            if (!gsu_sha256_begin(&sha)) {
                die(L"SHA-256 init failed");
            }
            {
                uint8_t *ioBuf = (uint8_t *)gsu_alloc(GSU_BLOCK_SIZE);
                for (;;) {
                    DWORD got = 0;
                    if (!ReadFile(hSrc, ioBuf, GSU_BLOCK_SIZE, &got, NULL)) {
                        die(L"read failed: %ls", full);
                    }
                    if (got == 0) {
                        break;
                    }
                    if (!gsu_sha256_update(&sha, ioBuf, got)) {
                        die(L"SHA-256 update failed");
                    }
                    {
                        void *comp = NULL;
                        uint32_t compLen = 0, algo = GSU_ALGO_STORE;
                        if (!gsu_compress_alloc(ioBuf, got, &comp, &compLen, &algo,
                                                o.noCompress ? 0 : 1, o.algo)) {
                            die(L"compression failed");
                        }
                        if (blockCount == blockCap) {
                            blockCap = blockCap ? blockCap * 2 : 256;
                            blocks = (OutBlock *)gsu_realloc(blocks, blockCap * sizeof(OutBlock));
                        }
                        blocks[blockCount].dataOffset = tempDataSize;
                        blocks[blockCount].origSize = got;
                        blocks[blockCount].storedSize = compLen;
                        blocks[blockCount].algo = algo;
                        write_all(hTemp, comp, compLen, L"payload");
                        tempDataSize += compLen;
                        totalOrig += got;
                        totalStored += compLen;
                        blockCount++;
                        gsu_free(comp);
                    }
                    progress_dot(&o, totalOrig, totalBytes);
                }
                gsu_free(ioBuf);
            }
            CloseHandle(hSrc);
            if (!gsu_sha256_end(&sha, of->sha256)) {
                die(L"SHA-256 finalize failed");
            }
            of->blockCount = (uint32_t)blockCount - of->firstBlock;
        }
    }
    if (!o.quiet && !o.verbose) {
        wprintf(L"\n");
    }

    /* write the installer */
    {
        size_t indexCap = sizeof(GsuIndexHeader) + outFileCount * (sizeof(GsuFileEntry) + 64) +
                          blockCount * sizeof(GsuBlockEntry) + 1024;
        uint8_t *index = (uint8_t *)gsu_alloc(indexCap);
        size_t pos = sizeof(GsuIndexHeader);
        GsuIndexHeader ih;
        GsuFooter footer;
        HANDLE hOut;
        uint64_t filePos = 0;
        uint64_t metaOff, dataOff, idxOff, idxSize;
        LARGE_INTEGER li;

        for (i = 0; i < (int)outFileCount; i++) {
            OutFile *of = &outFiles[i];
            char *nameUtf8 = gsu_w_to_utf8(of->rel);
            size_t nameLen;
            GsuFileEntry fe;
            if (!nameUtf8) {
                die(L"cannot convert file name to UTF-8: %ls", of->rel);
            }
            nameLen = strlen(nameUtf8);
            while (pos + sizeof(GsuFileEntry) + nameLen + 8 > indexCap) {
                indexCap *= 2;
                index = (uint8_t *)gsu_realloc(index, indexCap);
            }
            memset(&fe, 0, sizeof(fe));
            fe.nameLen = (uint32_t)nameLen;
            fe.attrs = of->attrs;
            fe.flags = of->isDir ? GSU_FILE_DIRECTORY : 0;
            fe.firstBlock = of->firstBlock;
            fe.blockCount = of->blockCount;
            fe.lastWrite = of->mtime;
            fe.size = of->size;
            memcpy(fe.sha256, of->sha256, 32);
            memcpy(index + pos, &fe, sizeof(fe));
            pos += sizeof(fe);
            memcpy(index + pos, nameUtf8, nameLen);
            pos += nameLen;
            gsu_free(nameUtf8);
        }
        for (i = 0; i < (int)blockCount; i++) {
            GsuBlockEntry be;
            memset(&be, 0, sizeof(be));
            be.dataOffset = blocks[i].dataOffset;
            be.origSize = blocks[i].origSize;
            be.storedSize = blocks[i].storedSize;
            be.algo = blocks[i].algo;
            if (pos + sizeof(be) > indexCap) {
                indexCap = indexCap * 2 + sizeof(be);
                index = (uint8_t *)gsu_realloc(index, indexCap);
            }
            memcpy(index + pos, &be, sizeof(be));
            pos += sizeof(be);
        }
        ih.magic = GSU_INDEX_MAGIC;
        ih.fileCount = (uint32_t)outFileCount;
        ih.blockCount = (uint32_t)blockCount;
        ih.reserved = 0;
        memcpy(index, &ih, sizeof(ih));

        build_meta(&meta, &metaLen, &o);

        hOut = CreateFileW(outAbs, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
        if (hOut == INVALID_HANDLE_VALUE) {
            die(L"cannot create output file %ls (error %lu)", outAbs,
                (unsigned long)GetLastError());
        }
        copy_file_to(hOut, stubPath);
        li.QuadPart = 0;
        {
            LARGE_INTEGER cur;
            cur.QuadPart = 0;
            SetFilePointerEx(hOut, li, &cur, FILE_CURRENT);
            filePos = (uint64_t)cur.QuadPart;
        }

        metaOff = filePos;
        write_all(hOut, meta, (DWORD)metaLen, L"meta");
        filePos = metaOff + metaLen;

        dataOff = filePos;
        if (tempDataSize > 0) {
            LARGE_INTEGER zero;
            BYTE buf[256 * 1024];
            DWORD got = 0;
            zero.QuadPart = 0;
            SetFilePointerEx(hTemp, zero, NULL, FILE_BEGIN);
            while (ReadFile(hTemp, buf, sizeof(buf), &got, NULL) && got > 0) {
                write_all(hOut, buf, got, L"data");
            }
        }
        filePos = dataOff + tempDataSize;

        idxOff = filePos;
        idxSize = (uint64_t)pos;
        write_all(hOut, index, (DWORD)pos, L"index");
        filePos = idxOff + idxSize;

        memset(&footer, 0, sizeof(footer));
        memcpy(footer.magic, GSU_FOOTER_MAGIC, GSU_FOOTER_MAGIC_LEN);
        footer.formatVersion = (uint16_t)GSU_FORMAT_VERSION;
        footer.flags = 0;
        footer.fileSize32 = (uint32_t)(filePos + sizeof(footer));
        footer.fileSize = filePos + sizeof(footer);
        footer.metaOffset = metaOff;
        footer.metaSize = metaLen;
        footer.dataOffset = dataOff;
        footer.indexOffset = idxOff;
        footer.indexSize = idxSize;
        footer.crc32 = gsu_crc32(meta, metaLen, 0);
        footer.crc32 = gsu_crc32(index, pos, footer.crc32);
        write_all(hOut, &footer, (DWORD)sizeof(footer), L"footer");
        FlushFileBuffers(hOut);
        CloseHandle(hOut);
        CloseHandle(hTemp);
        hTemp = INVALID_HANDLE_VALUE;
        DeleteFileW(tempPath);
        gsu_free(index);

        if (o.quiet) {
            wprintf(L"%ls\n", outAbs);
        } else {
            wprintf(L"  packed : %llu files, %llu -> %llu bytes (%.1f%%)\n",
                    (unsigned long long)outFileCount, (unsigned long long)totalOrig,
                    (unsigned long long)totalStored,
                    totalOrig ? (100.0 * (double)totalStored / (double)totalOrig) : 0.0);
            wprintf(L"  output : %ls (%llu bytes, %llu ms)\n", outAbs,
                    (unsigned long long)footer.fileSize,
                    (unsigned long long)(now_ms() - started));
        }
    }
    if (hTemp != INVALID_HANDLE_VALUE) {
        CloseHandle(hTemp);
    }
    gsu_free(meta);
    for (i = 0; i < (int)list.count; i++) {
        gsu_free(list.items[i].rel);
    }
    gsu_free(list.items);
    gsu_free(outFiles);
    gsu_free(blocks);
    for (i = 0; i < (int)o.excludeCount; i++) {
        gsu_free(o.excludes[i]);
    }
    gsu_free(o.excludes);
    return 0;
}
