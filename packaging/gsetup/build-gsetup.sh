#!/usr/bin/env bash
# Builds the vendored gsetup tools (installer stub + packager) with MinGW-w64.
#
#   ./packaging/gsetup/build-gsetup.sh [out-dir] [--no-manifest]
#
# Works both on Linux (x86_64-w64-mingw32-gcc) and inside MSYS2/MINGW64 (gcc).
# The manifest-less stub is only needed for testing the installer under Wine.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="${ROOT}/third_party/gsetup/src"
OUT="${ROOT}/.cache/gsetup"
NO_MANIFEST=0

for arg in "$@"; do
    case "$arg" in
        --no-manifest) NO_MANIFEST=1 ;;
        -*) echo "unknown option: $arg" >&2; exit 1 ;;
        *) OUT="$arg" ;;
    esac
done

if [[ -n "${MSYSTEM:-}" ]]; then
    CC="${CC:-gcc}"
    RC="${RC:-windres}"
else
    CC="${CC:-x86_64-w64-mingw32-gcc}"
    RC="${RC:-x86_64-w64-mingw32-windres}"
fi

for tool in "${CC}" "${RC}"; do
    command -v "${tool}" >/dev/null 2>&1 || {
        echo "error: ${tool} not found (install mingw-w64 or use MSYS2)" >&2
        exit 1
    }
done

mkdir -p "${OUT}/minizinc"
cat > "${OUT}/minizinc/miniz_export.h" <<'HDR'
#ifndef MINIZ_EXPORT_H
#define MINIZ_EXPORT_H
#define MINIZ_EXPORT
#endif
HDR

RC_FILE="${SRC}/stub.rc"
if [[ "${NO_MANIFEST}" -eq 1 ]]; then
    RC_FILE="${OUT}/stub-nomanifest.rc"
    cat > "${RC_FILE}" <<'EOF'
#include <windows.h>
#include "resource.h"

#pragma code_page(65001)

IDI_APP ICON "app.ico"

1 VERSIONINFO
FILEVERSION 1,0,0,0
PRODUCTVERSION 1,0,0,0
FILEOS 0x40004
FILETYPE 0x1
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "080404b0"
        BEGIN
            VALUE "FileDescription", "Kujira Image setup"
            VALUE "ProductName", "Kujira Image"
            VALUE "LegalCopyright", "MIT License"
        END
    END
END
EOF
fi

# gsetup targets Windows 8+. Pinning the SDK level makes compressapi.h available
# regardless of the mingw-w64 headers' default NTDDI_VERSION (MSYS2 defaults lower).
CFLAGS=(-O2 -std=c11 -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN \
    -D_WIN32_WINNT=0x0602 -DWINVER=0x0602 -DNTDDI_VERSION=0x06020000 \
    -I"${SRC}" -w -municode)
# The vendored miniz replaces Cabinet.dll for compression (see compress.c).
MINIZ_SRC=("${ROOT}/third_party/miniz/miniz.c" "${ROOT}/third_party/miniz/miniz_tdef.c"
    "${ROOT}/third_party/miniz/miniz_tinfl.c")
MINIZ_INC=(-I"${ROOT}/third_party/miniz" -I"${OUT}/minizinc")

LIBS=(-luser32 -lgdi32 -lcomctl32 -lshell32 -lole32 -lshlwapi -ladvapi32 -lbcrypt -luuid)

echo ">> compiling installer stub"
"${RC}" -I "${SRC}" -i "${RC_FILE}" -o "${OUT}/stub.res.o"
"${CC}" "${CFLAGS[@]}" \
    "${SRC}/stub.c" "${SRC}/util.c" "${SRC}/compress.c" "${MINIZ_SRC[@]}" \
    "${OUT}/stub.res.o" -o "${OUT}/gsetup-stub.exe" -mwindows "${MINIZ_INC[@]}" "${LIBS[@]}"

echo ">> compiling packager"
"${CC}" "${CFLAGS[@]}" \
    "${SRC}/packager.c" "${SRC}/util.c" "${SRC}/compress.c" "${MINIZ_SRC[@]}" \
    -o "${OUT}/gsetup-pack.exe" "${MINIZ_INC[@]}" "${LIBS[@]}"

echo "OK: ${OUT}/gsetup-stub.exe, ${OUT}/gsetup-pack.exe"
