/* compress.c - block compression helpers (Windows Compression API).
 *
 * The Windows Compression API (compressapi.h / Cabinet.dll) has shipped with
 * Windows since Windows 8, so this needs no third-party library at all.
 * MIT License, see LICENSE.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "compress.h"
#include "gsetup.h"
#include "util.h"

#include <compressapi.h>
#include <string.h>

#pragma comment(lib, "cabinet.lib")

static int g_available = -1;

static BOOL algo_streamable(uint32_t algo)
{
    return algo == GSU_ALGO_MSZIP || algo == GSU_ALGO_XPRESS_HUFF;
}

BOOL gsu_compress_available(void)
{
    COMPRESSOR_HANDLE h = NULL;
    if (g_available < 0) {
        g_available = 0;
        if (CreateCompressor(COMPRESS_ALGORITHM_MSZIP, NULL, &h)) {
            CloseCompressor(h);
            g_available = 1;
        }
    }
    return g_available ? TRUE : FALSE;
}

static void store_copy(const void *in, uint32_t inLen, void **out, uint32_t *outLen,
                       uint32_t *outAlgo)
{
    void *copy = gsu_alloc(inLen ? inLen : 1);
    if (inLen) {
        memcpy(copy, in, inLen);
    }
    *out = copy;
    *outLen = inLen;
    *outAlgo = GSU_ALGO_STORE;
}

BOOL gsu_compress_alloc(const void *in, uint32_t inLen, void **out, uint32_t *outLen,
                        uint32_t *outAlgo, int allowCompress, uint32_t preferAlgo)
{
    COMPRESSOR_HANDLE h = NULL;
    DWORD winAlgo;
    void *buf;
    size_t cap;
    SIZE_T produced = 0;
    BOOL ok;

    if (!out || !outLen || !outAlgo) {
        return FALSE;
    }
    *out = NULL;
    *outLen = 0;
    *outAlgo = GSU_ALGO_STORE;

    if (inLen == 0 || !allowCompress || !gsu_compress_available() ||
        !algo_streamable(preferAlgo)) {
        store_copy(in, inLen, out, outLen, outAlgo);
        return TRUE;
    }

    winAlgo = (preferAlgo == GSU_ALGO_XPRESS_HUFF) ? COMPRESS_ALGORITHM_XPRESS_HUFF
                                                   : COMPRESS_ALGORITHM_MSZIP;
    if (!CreateCompressor(winAlgo, NULL, &h)) {
        store_copy(in, inLen, out, outLen, outAlgo);
        return TRUE;
    }

    cap = (size_t)inLen + (size_t)inLen / 8 + 65536;
    buf = gsu_alloc(cap);
    for (;;) {
        SIZE_T outSize = 0;
        ok = Compress(h, (LPCVOID)in, (SIZE_T)inLen, buf, (SIZE_T)cap, &outSize);
        if (ok) {
            produced = outSize;
            break;
        }
        if (GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
            cap = outSize + 65536;
            buf = gsu_realloc(buf, cap);
            continue;
        }
        CloseCompressor(h);
        gsu_free(buf);
        store_copy(in, inLen, out, outLen, outAlgo);
        return TRUE;
    }
    CloseCompressor(h);

    if (produced > 0 && produced < (SIZE_T)inLen) {
        *out = buf;
        *outLen = (uint32_t)produced;
        *outAlgo = preferAlgo;
    } else {
        gsu_free(buf);
        store_copy(in, inLen, out, outLen, outAlgo);
    }
    return TRUE;
}

BOOL gsu_decompress_block(const void *in, uint32_t inLen, void *out, uint32_t outLen,
                          uint32_t algo)
{
    DECOMPRESSOR_HANDLE h = NULL;
    DWORD winAlgo;
    SIZE_T produced = 0;
    BOOL ok;

    if (algo == GSU_ALGO_STORE) {
        if (inLen != outLen) {
            return FALSE;
        }
        if (outLen) {
            memcpy(out, in, outLen);
        }
        return TRUE;
    }
    if (!algo_streamable(algo) || outLen == 0) {
        return FALSE;
    }
    winAlgo = (algo == GSU_ALGO_XPRESS_HUFF) ? COMPRESS_ALGORITHM_XPRESS_HUFF
                                             : COMPRESS_ALGORITHM_MSZIP;
    if (!CreateDecompressor(winAlgo, NULL, &h)) {
        return FALSE;
    }
    ok = Decompress(h, (LPCVOID)in, (SIZE_T)inLen, out, (SIZE_T)outLen, &produced);
    CloseDecompressor(h);
    return ok && produced == (SIZE_T)outLen;
}

const wchar_t *gsu_algo_name(uint32_t algo)
{
    switch (algo) {
    case GSU_ALGO_STORE:
        return L"store";
    case GSU_ALGO_MSZIP:
        return L"mszip";
    case GSU_ALGO_XPRESS_HUFF:
        return L"xpress-huffman";
    case GSU_ALGO_LZMS:
        return L"lzms";
    default:
        return L"unknown";
    }
}
