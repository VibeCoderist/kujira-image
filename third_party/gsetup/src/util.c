/* util.c - small Win32 helpers shared by gsetup-pack and the installer stub.
 * MIT License, see LICENSE.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "util.h"
#include <bcrypt.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#pragma comment(lib, "bcrypt.lib")

void *gsu_alloc(size_t n)
{
    void *p;
    if (n == 0) {
        n = 1;
    }
    p = malloc(n);
    if (!p) {
        fputs("gsetup: out of memory\n", stderr);
        ExitProcess(2);
    }
    return p;
}

void *gsu_realloc(void *p, size_t n)
{
    void *q;
    if (n == 0) {
        n = 1;
    }
    q = realloc(p, n);
    if (!q) {
        fputs("gsetup: out of memory\n", stderr);
        ExitProcess(2);
    }
    return q;
}

void gsu_free(void *p)
{
    free(p);
}

char *gsu_strdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = (char *)gsu_alloc(n);
    memcpy(p, s, n);
    return p;
}

wchar_t *gsu_utf8_to_w(const char *s)
{
    int cch;
    wchar_t *out;
    if (!s) {
        return NULL;
    }
    cch = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    if (cch <= 0) {
        cch = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    }
    if (cch <= 0) {
        return NULL;
    }
    out = (wchar_t *)gsu_alloc((size_t)cch * sizeof(wchar_t));
    if (!MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cch)) {
        MultiByteToWideChar(CP_ACP, 0, s, -1, out, cch);
    }
    return out;
}

char *gsu_w_to_utf8(const wchar_t *s)
{
    int cb;
    char *out;
    if (!s) {
        return NULL;
    }
    cb = WideCharToMultiByte(CP_UTF8, 0, s, -1, NULL, 0, NULL, NULL);
    if (cb <= 0) {
        return NULL;
    }
    out = (char *)gsu_alloc((size_t)cb);
    if (!WideCharToMultiByte(CP_UTF8, 0, s, -1, out, cb, NULL, NULL)) {
        gsu_free(out);
        return NULL;
    }
    return out;
}

void gsu_normalize_path(wchar_t *path)
{
    size_t i, j = 0;
    size_t len;
    BOOL unc;
    if (!path) {
        return;
    }
    len = wcslen(path);
    unc = (len >= 2 && path[0] == L'\\' && path[1] == L'\\');
    for (i = 0; i < len; i++) {
        wchar_t c = path[i];
        if (c == L'/') {
            c = L'\\';
        }
        if (c == L'\\') {
            if (j > 0 && path[j - 1] == L'\\') {
                continue; /* collapse duplicates */
            }
        }
        path[j++] = c;
    }
    path[j] = 0;
    (void)unc;
}

wchar_t *gsu_path_join(const wchar_t *dir, const wchar_t *name)
{
    size_t a, b;
    wchar_t *out;
    if (!dir || !*dir) {
        return name ? wcsdup_alloc(name) : NULL;
    }
    if (!name || !*name) {
        return wcsdup_alloc(dir);
    }
    if (gsu_path_is_absolute(name)) {
        return wcsdup_alloc(name);
    }
    a = wcslen(dir);
    b = wcslen(name);
    out = (wchar_t *)gsu_alloc((a + b + 2) * sizeof(wchar_t));
    memcpy(out, dir, a * sizeof(wchar_t));
    if (a > 0 && dir[a - 1] != L'\\' && dir[a - 1] != L'/') {
        out[a++] = L'\\';
    }
    memcpy(out + a, name, (b + 1) * sizeof(wchar_t));
    return out;
}

const wchar_t *gsu_path_basename(const wchar_t *path)
{
    const wchar_t *p, *last = path;
    if (!path) {
        return NULL;
    }
    for (p = path; *p; p++) {
        if (*p == L'\\' || *p == L'/') {
            last = p + 1;
        }
    }
    return last;
}

void gsu_path_strip_trailing_sep(wchar_t *path)
{
    size_t len;
    if (!path) {
        return;
    }
    len = wcslen(path);
    while (len > 0) {
        wchar_t c = path[len - 1];
        if (c != L'\\' && c != L'/') {
            break;
        }
        if (len == 3 && path[1] == L':') {
            break; /* keep "D:\" */
        }
        if (len <= 1) {
            break;
        }
        path[--len] = 0;
    }
}

BOOL gsu_path_is_absolute(const wchar_t *path)
{
    if (!path || !*path) {
        return FALSE;
    }
    if (path[0] == L'\\' && path[1] == L'\\') {
        return TRUE;
    }
    if (((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z')) &&
        path[1] == L':') {
        return TRUE;
    }
    return FALSE;
}

BOOL gsu_file_exists(const wchar_t *path)
{
    DWORD a = GetFileAttributesW(path);
    return (a != INVALID_FILE_ATTRIBUTES);
}

BOOL gsu_dir_exists(const wchar_t *path)
{
    DWORD a = GetFileAttributesW(path);
    return (a != INVALID_FILE_ATTRIBUTES) && (a & FILE_ATTRIBUTE_DIRECTORY);
}

BOOL gsu_ensure_dir(const wchar_t *path)
{
    wchar_t buf[GSU_MAX_PATH];
    size_t len, i, start;
    if (!path || !*path) {
        return FALSE;
    }
    if (wcslen(path) >= GSU_MAX_PATH) {
        return FALSE;
    }
    wcscpy_s(buf, GSU_MAX_PATH, path);
    gsu_normalize_path(buf);
    gsu_path_strip_trailing_sep(buf);
    len = wcslen(buf);
    start = 0;
    if (len >= 2 && buf[1] == L':') {
        start = 2;
    } else if (len >= 2 && buf[0] == L'\\' && buf[1] == L'\\') {
        start = 2; /* UNC: create \\server and \\server\share as we go */
    }
    for (i = start; i <= len; i++) {
        if (buf[i] == L'\\' || buf[i] == 0) {
            wchar_t saved = buf[i];
            buf[i] = 0;
            if (buf[0] != 0) {
                if (!CreateDirectoryW(buf, NULL)) {
                    DWORD err = GetLastError();
                    if (err != ERROR_ALREADY_EXISTS && err != ERROR_ACCESS_DENIED) {
                        if (!gsu_dir_exists(buf)) {
                            return FALSE;
                        }
                    }
                }
            }
            buf[i] = saved;
        }
    }
    return gsu_dir_exists(buf);
}

BOOL gsu_ensure_parent_dir(const wchar_t *filePath)
{
    wchar_t buf[GSU_MAX_PATH];
    wchar_t *p;
    if (!filePath || wcslen(filePath) >= GSU_MAX_PATH) {
        return FALSE;
    }
    wcscpy_s(buf, GSU_MAX_PATH, filePath);
    p = wcsrchr(buf, L'\\');
    if (!p) {
        p = wcsrchr(buf, L'/');
    }
    if (!p) {
        return TRUE; /* current directory */
    }
    *p = 0;
    if (!*buf) {
        return TRUE;
    }
    return gsu_ensure_dir(buf);
}

/* helper used by gsu_path_join */
wchar_t *wcsdup_alloc(const wchar_t *s)
{
    size_t n;
    wchar_t *out;
    if (!s) {
        return NULL;
    }
    n = wcslen(s) + 1;
    out = (wchar_t *)gsu_alloc(n * sizeof(wchar_t));
    memcpy(out, s, n * sizeof(wchar_t));
    return out;
}

char *gsu_read_text_file(const wchar_t *path, size_t *outLen)
{
    HANDLE h;
    LARGE_INTEGER size;
    char *buf;
    DWORD read = 0;
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    if (!GetFileSizeEx(h, &size) || size.QuadPart > 64 * 1024 * 1024) {
        CloseHandle(h);
        return NULL;
    }
    buf = (char *)gsu_alloc((size_t)size.QuadPart + 1);
    if (!ReadFile(h, buf, (DWORD)size.QuadPart, &read, NULL)) {
        CloseHandle(h);
        gsu_free(buf);
        return NULL;
    }
    CloseHandle(h);
    buf[read] = 0;
    if (outLen) {
        *outLen = read;
    }
    return buf;
}

BOOL gsu_write_file(const wchar_t *path, const void *data, DWORD size)
{
    HANDLE h;
    DWORD written = 0;
    BOOL ok = FALSE;
    if (!gsu_ensure_parent_dir(path)) {
        return FALSE;
    }
    h = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    if (size == 0 || WriteFile(h, data, size, &written, NULL)) {
        ok = (size == 0 || written == size);
    }
    CloseHandle(h);
    return ok;
}

int64_t gsu_file_size(const wchar_t *path)
{
    HANDLE h;
    LARGE_INTEGER size;
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        return -1;
    }
    if (!GetFileSizeEx(h, &size)) {
        CloseHandle(h);
        return -1;
    }
    CloseHandle(h);
    return (int64_t)size.QuadPart;
}

static uint32_t g_crc_table[256];
static BOOL g_crc_ready = FALSE;

static void crc32_init(void)
{
    uint32_t i, j, c;
    for (i = 0; i < 256; i++) {
        c = i;
        for (j = 0; j < 8; j++) {
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        g_crc_table[i] = c;
    }
    g_crc_ready = TRUE;
}

uint32_t gsu_crc32(const void *data, size_t len, uint32_t seed)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t c;
    size_t i;
    if (!g_crc_ready) {
        crc32_init();
    }
    c = seed ^ 0xFFFFFFFFu;
    for (i = 0; i < len; i++) {
        c = g_crc_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    }
    return c ^ 0xFFFFFFFFu;
}

BOOL gsu_sha256_begin(GsuSha256 *ctx)
{
    BCRYPT_ALG_HANDLE hAlg = NULL;
    BCRYPT_HASH_HANDLE hHash = NULL;
    ULONG cbHash = 0, cbData = 0, cbObj = 0;
    if (!ctx) {
        return FALSE;
    }
    memset(ctx, 0, sizeof(*ctx));
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, NULL, 0) < 0) {
        return FALSE;
    }
    if (BCryptGetProperty(hAlg, BCRYPT_HASH_LENGTH, (PUCHAR)&cbHash, sizeof(cbHash), &cbData, 0) < 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return FALSE;
    }
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, (PUCHAR)&cbObj, sizeof(cbObj), &cbData, 0) < 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return FALSE;
    }
    if (BCryptCreateHash(hAlg, &hHash, NULL, 0, NULL, 0, 0) < 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return FALSE;
    }
    ctx->hAlg = (void *)hAlg;
    ctx->hHash = (void *)hHash;
    ctx->ok = TRUE;
    (void)cbObj;
    return TRUE;
}

BOOL gsu_sha256_update(GsuSha256 *ctx, const void *data, size_t len)
{
    if (!ctx || !ctx->ok) {
        return FALSE;
    }
    if (len == 0) {
        return TRUE;
    }
    return BCryptHashData((BCRYPT_HASH_HANDLE)ctx->hHash, (PUCHAR)data, (ULONG)len, 0) >= 0;
}

BOOL gsu_sha256_end(GsuSha256 *ctx, uint8_t out[32])
{
    BOOL ok = FALSE;
    if (!ctx || !ctx->ok) {
        return FALSE;
    }
    if (BCryptFinishHash((BCRYPT_HASH_HANDLE)ctx->hHash, out, 32, 0) >= 0) {
        ok = TRUE;
    }
    gsu_sha256_abort(ctx);
    return ok;
}

void gsu_sha256_abort(GsuSha256 *ctx)
{
    if (!ctx) {
        return;
    }
    if (ctx->hHash) {
        BCryptDestroyHash((BCRYPT_HASH_HANDLE)ctx->hHash);
        ctx->hHash = NULL;
    }
    if (ctx->hAlg) {
        BCryptCloseAlgorithmProvider((BCRYPT_ALG_HANDLE)ctx->hAlg, 0);
        ctx->hAlg = NULL;
    }
    ctx->ok = FALSE;
}

void gsu_format_win_error(DWORD err, wchar_t *buf, size_t cch)
{
    DWORD flags = FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    DWORD n;
    if (!buf || cch == 0) {
        return;
    }
    n = FormatMessageW(flags, NULL, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                       buf, (DWORD)cch, NULL);
    if (n == 0) {
        swprintf_s(buf, cch, L"Windows error %lu", (unsigned long)err);
    } else {
        while (n > 0 && (buf[n - 1] == L'\r' || buf[n - 1] == L'\n' || buf[n - 1] == L' ')) {
            buf[--n] = 0;
        }
    }
    if (cch > 24) {
        wchar_t tmp[GSU_MAX_PATH];
        swprintf_s(tmp, GSU_MAX_PATH, L"%s (0x%08lx)", buf, (unsigned long)err);
        wcscpy_s(buf, cch, tmp);
    }
}

BOOL gsu_get_self_path(wchar_t *buf, size_t cch)
{
    DWORD n;
    if (!buf || cch == 0) {
        return FALSE;
    }
    n = GetModuleFileNameW(NULL, buf, (DWORD)cch);
    if (n == 0 || n >= cch) {
        return FALSE;
    }
    return TRUE;
}

HANDLE gsu_log_open(const wchar_t *path)
{
    HANDLE h;
    if (!path || !*path) {
        return INVALID_HANDLE_VALUE;
    }
    gsu_ensure_parent_dir(path);
    h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                    FILE_ATTRIBUTE_NORMAL, NULL);
    return h;
}

void gsu_log_close(HANDLE hLog)
{
    if (hLog != NULL && hLog != INVALID_HANDLE_VALUE) {
        CloseHandle(hLog);
    }
}

void gsu_log_line(HANDLE hLog, const wchar_t *fmt, ...)
{
    wchar_t wbuf[4096];
    char *utf8;
    SYSTEMTIME st;
    wchar_t stamp[64];
    DWORD written = 0;
    va_list ap;
    if (hLog == NULL || hLog == INVALID_HANDLE_VALUE) {
        return;
    }
    va_start(ap, fmt);
    _vsnwprintf_s(wbuf, 4096, _TRUNCATE, fmt, ap);
    va_end(ap);
    GetLocalTime(&st);
    swprintf_s(stamp, 64, L"[%04u-%02u-%02u %02u:%02u:%02u] ", st.wYear, st.wMonth,
               st.wDay, st.wHour, st.wMinute, st.wSecond);
    utf8 = gsu_w_to_utf8(stamp);
    if (utf8) {
        WriteFile(hLog, utf8, (DWORD)strlen(utf8), &written, NULL);
        gsu_free(utf8);
    }
    utf8 = gsu_w_to_utf8(wbuf);
    if (utf8) {
        WriteFile(hLog, utf8, (DWORD)strlen(utf8), &written, NULL);
        gsu_free(utf8);
    }
    WriteFile(hLog, "\r\n", 2, &written, NULL);
    FlushFileBuffers(hLog);
    OutputDebugStringW(wbuf);
    OutputDebugStringW(L"\n");
}
