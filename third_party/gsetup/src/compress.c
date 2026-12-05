/* compress.c - block compression helpers (miniz deflate).
 *
 * Local Kujira patch: gsetup upstream uses the Windows Compression API
 * (compressapi.h / Cabinet.dll). Wine's Cabinet.dll does not implement
 * CreateCompressor, and its stub aborts the whole process instead of returning
 * an error, so an MSZIP-compressed installer cannot even start under Wine.
 * We compress blocks with the already-vendored miniz instead: same ratio for
 * this payload, no system dependency, and decompression works everywhere.
 *
 * MIT License, see LICENSE.
 */
#define _CRT_SECURE_NO_WARNINGS
#include "compress.h"
#include "gsetup.h"
#include "util.h"

#include "miniz.h"

#include <string.h>

static int algo_streamable(uint32_t algo)
{
    return algo == GSU_ALGO_DEFLATE || algo == GSU_ALGO_MSZIP ||
           algo == GSU_ALGO_XPRESS_HUFF;
}

BOOL gsu_compress_available(void)
{
    return TRUE;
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
    mz_ulong cap;
    mz_ulong produced;
    void *buf;
    int status;

    if (!out || !outLen || !outAlgo) {
        return FALSE;
    }
    *out = NULL;
    *outLen = 0;
    *outAlgo = GSU_ALGO_STORE;

    if (inLen == 0 || !allowCompress || !algo_streamable(preferAlgo)) {
        store_copy(in, inLen, out, outLen, outAlgo);
        return TRUE;
    }

    cap = mz_compressBound((mz_ulong)inLen);
    if (cap == 0 || cap > 0xFFFFFFFFu) {
        store_copy(in, inLen, out, outLen, outAlgo);
        return TRUE;
    }
    buf = gsu_alloc((size_t)cap);
    produced = cap;
    status = mz_compress2((unsigned char *)buf, &produced,
                          (const unsigned char *)in, (mz_ulong)inLen,
                          MZ_DEFAULT_COMPRESSION);

    if (status == MZ_OK && produced > 0 && produced < (mz_ulong)inLen) {
        *out = buf;
        *outLen = (uint32_t)produced;
        *outAlgo = GSU_ALGO_DEFLATE;
    } else {
        gsu_free(buf);
        store_copy(in, inLen, out, outLen, outAlgo);
    }
    return TRUE;
}

BOOL gsu_decompress_block(const void *in, uint32_t inLen, void *out, uint32_t outLen,
                          uint32_t algo)
{
    mz_ulong destLen;

    if (algo == GSU_ALGO_STORE) {
        if (inLen != outLen) {
            return FALSE;
        }
        if (outLen) {
            memcpy(out, in, outLen);
        }
        return TRUE;
    }
    if (algo != GSU_ALGO_DEFLATE || outLen == 0) {
        return FALSE;
    }
    destLen = (mz_ulong)outLen;
    return mz_uncompress((unsigned char *)out, &destLen,
                         (const unsigned char *)in, (mz_ulong)inLen) == MZ_OK &&
           destLen == (mz_ulong)outLen;
}

const wchar_t *gsu_algo_name(uint32_t algo)
{
    switch (algo) {
    case GSU_ALGO_STORE:
        return L"store";
    case GSU_ALGO_DEFLATE:
        return L"deflate";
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
