/* compress.h - block compression helpers (local patch: miniz deflate).
 * MIT License, see LICENSE.
 */
#ifndef GSU_COMPRESS_H
#define GSU_COMPRESS_H

#include <windows.h>
#include <stdint.h>

/* Returns nonzero when block compression is usable (always true with miniz). */
BOOL gsu_compress_available(void);

/* Compress one buffer.
 * in/inLen     input data
 * out/outLen   allocated output (gsu_free() by caller)
 * outAlgo      GSU_ALGO_* actually used
 * allowCompress  pass 0 to force GSU_ALGO_STORE
 * preferAlgo   GSU_ALGO_MSZIP / GSU_ALGO_XPRESS_HUFF (used when compression is possible)
 * Returns TRUE on success (also when the data was stored uncompressed). */
BOOL gsu_compress_alloc(const void *in, uint32_t inLen, void **out, uint32_t *outLen,
                        uint32_t *outAlgo, int allowCompress, uint32_t preferAlgo);

/* Decompress one block.  outLen must be the exact original size. */
BOOL gsu_decompress_block(const void *in, uint32_t inLen, void *out, uint32_t outLen,
                          uint32_t algo);

const wchar_t *gsu_algo_name(uint32_t algo);

#endif /* GSU_COMPRESS_H */
