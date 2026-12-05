/* gsetup.h - on-disk package format shared by gsetup-pack and the installer stub.
 *
 * Layout of a gsetup installer executable:
 *
 *   [0 .. metaOffset)                 stub executable image (unchanged PE)
 *   [metaOffset .. +metaSize)         meta blob, UTF-8 "key=value\n" lines
 *   [dataOffset .. +)                 block data (concatenated compressed blocks)
 *   [indexOffset .. +indexSize)       GsuIndexHeader + files + blocks + names
 *   [fileSize - GSU_FOOTER_SIZE ..)   GsuFooter (fixed 72 bytes)
 *
 * All offsets are absolute file offsets.  All integers little endian.
 *
 * MIT License, see LICENSE.
 */
#ifndef GSETUP_H
#define GSETUP_H

#include <windows.h>
#include <stdint.h>

#define GSU_PRODUCT_NAME   L"gsetup"
#define GSU_PRODUCT_VERSION L"1.0.0"

/* Footer magic, exactly 8 bytes including terminator. */
#define GSU_FOOTER_MAGIC   "GSUFOOT"
#define GSU_FOOTER_MAGIC_LEN 8
#define GSU_INDEX_MAGIC    0x49585347u /* 'GSXI' */
#define GSU_FORMAT_VERSION 1u
#define GSU_FOOTER_SIZE    ((uint32_t)sizeof(GsuFooter))

/* Payload block size: every block is compressed independently. */
#define GSU_BLOCK_SIZE (4u * 1024u * 1024u)

/* Block compression algorithms (the "algo" field of GsuBlockEntry). */
#define GSU_ALGO_STORE       0u
#define GSU_ALGO_MSZIP       1u
#define GSU_ALGO_XPRESS_HUFF 2u
#define GSU_ALGO_LZMS        3u
#define GSU_ALGO_DEFLATE     4u /* local patch: miniz zlib deflate */

/* Footer flags. */
#define GSU_FLAG_COMPRESSED 0x00000001u

/* Meta keys (UTF-8 text blob, "key=value" lines). */
#define GSU_META_APP_NAME      "app.name"
#define GSU_META_APP_VERSION   "app.version"
#define GSU_META_APP_PUBLISHER "app.publisher"
#define GSU_META_APP_ID        "app.id"
#define GSU_META_APP_COPYRIGHT "app.copyright"
#define GSU_META_APP_DESCR     "app.description"
#define GSU_META_INSTALL_DIR   "install.dirname"
#define GSU_META_INSTALL_LAUNCH "install.launch"
#define GSU_META_INSTALL_ALLUSERS "install.allusers"
#define GSU_META_INSTALL_DESKTOP "install.desktop"
#define GSU_META_INSTALL_ICON  "install.icon"
#define GSU_META_SOURCE_FOLDER "source.folder"

#pragma pack(push, 1)

typedef struct GsuFooter {
    char     magic[GSU_FOOTER_MAGIC_LEN]; /* "GSUFOOT" */
    uint16_t formatVersion;
    uint16_t flags;
    uint32_t fileSize32;      /* low 32 bits of total file size, informational */
    uint32_t reserved0;
    uint64_t fileSize;        /* total installer exe size in bytes */
    uint64_t metaOffset;
    uint64_t metaSize;
    uint64_t dataOffset;
    uint64_t indexOffset;
    uint64_t indexSize;
    uint32_t crc32;           /* CRC-32 over meta blob followed by index blob */
    uint32_t reserved1;
} GsuFooter;

typedef struct GsuIndexHeader {
    uint32_t magic;      /* GSU_INDEX_MAGIC */
    uint32_t fileCount;  /* entries in this index (files and directories) */
    uint32_t blockCount; /* total blocks across all files */
    uint32_t reserved;
} GsuIndexHeader;

/* Followed immediately by "nameLen" bytes of UTF-8 relative path. */
typedef struct GsuFileEntry {
    uint32_t nameLen;
    uint32_t attrs;      /* FILE_ATTRIBUTE_* */
    uint32_t flags;      /* GSU_FILE_* */
    uint32_t firstBlock; /* index into block table */
    uint32_t blockCount;
    uint32_t reserved;
    uint64_t lastWrite;  /* FILETIME, UTC */
    uint64_t size;       /* uncompressed size in bytes */
    uint8_t  sha256[32]; /* SHA-256 of the uncompressed data (all zero for dirs) */
} GsuFileEntry;

typedef struct GsuBlockEntry {
    uint64_t dataOffset; /* relative to footer.dataOffset */
    uint32_t origSize;   /* uncompressed bytes in this block */
    uint32_t storedSize; /* bytes stored in the data area */
    uint32_t algo;       /* GSU_ALGO_* */
    uint32_t reserved;
} GsuBlockEntry;

#pragma pack(pop)

#define GSU_FILE_DIRECTORY 0x00000001u

#endif /* GSETUP_H */
