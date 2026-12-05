/* util.h - small Win32 helpers shared by gsetup-pack and the installer stub.
 * MIT License, see LICENSE.
 */
#ifndef GSU_UTIL_H
#define GSU_UTIL_H

#include <windows.h>
#include <stdint.h>

#define GSU_MAX_PATH 4096

void *gsu_alloc(size_t n);
void *gsu_realloc(void *p, size_t n);
void  gsu_free(void *p);
char *gsu_strdup(const char *s);

/* UTF-8 <-> UTF-16.  Returned buffers are allocated with gsu_alloc(). */
wchar_t *gsu_utf8_to_w(const char *s);
char    *gsu_w_to_utf8(const wchar_t *s);

/* Replace all '/' with '\\' and collapse duplicate separators (in place). */
void gsu_normalize_path(wchar_t *path);

wchar_t *wcsdup_alloc(const wchar_t *s);
wchar_t *gsu_path_join(const wchar_t *dir, const wchar_t *name);
const wchar_t *gsu_path_basename(const wchar_t *path);
/* Strip trailing separators (except for a bare drive root) in place. */
void gsu_path_strip_trailing_sep(wchar_t *path);
BOOL gsu_path_is_absolute(const wchar_t *path);

BOOL gsu_file_exists(const wchar_t *path);
BOOL gsu_dir_exists(const wchar_t *path);
/* Create a directory and all missing parents. */
BOOL gsu_ensure_dir(const wchar_t *path);
BOOL gsu_ensure_parent_dir(const wchar_t *filePath);

/* Read whole file, NUL terminated.  Returns NULL on failure. */
char *gsu_read_text_file(const wchar_t *path, size_t *outLen);
/* Create/overwrite a file with the given bytes. */
BOOL gsu_write_file(const wchar_t *path, const void *data, DWORD size);

uint32_t gsu_crc32(const void *data, size_t len, uint32_t seed);

/* Streaming SHA-256 (CNG bcrypt.dll, built into Windows). */
typedef struct GsuSha256 {
    void *hAlg;
    void *hHash;
    BOOL  ok;
} GsuSha256;

BOOL gsu_sha256_begin(GsuSha256 *ctx);
BOOL gsu_sha256_update(GsuSha256 *ctx, const void *data, size_t len);
BOOL gsu_sha256_end(GsuSha256 *ctx, uint8_t out[32]);
void gsu_sha256_abort(GsuSha256 *ctx);

void gsu_format_win_error(DWORD err, wchar_t *buf, size_t cch);
BOOL gsu_get_self_path(wchar_t *buf, size_t cch);

/* Get file size in bytes, returns -1 on failure. */
int64_t gsu_file_size(const wchar_t *path);

/* Simple UTF-8 log file writer; no-op when hLog == INVALID_HANDLE_VALUE. */
void gsu_log_line(HANDLE hLog, const wchar_t *fmt, ...);
HANDLE gsu_log_open(const wchar_t *path);
void gsu_log_close(HANDLE hLog);

#endif /* GSU_UTIL_H */
