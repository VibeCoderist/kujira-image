#!/usr/bin/env bash
# Downloads and prepares the official libsdl-org MinGW-w64 (x86_64) development
# libraries and runtime DLLs needed to cross-compile Kujira Image for 64-bit
# Windows from Linux.
#
# Usage:
#   ./packaging/fetch-win64-deps.sh [target-prefix]
#
# Default target-prefix:
#   third_party/win64-deps/prefix
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREFIX="${1:-${ROOT}/third_party/win64-deps/prefix}"

SDL2_VER="2.30.10"
SDL2_IMAGE_VER="2.8.4"
SDL2_TTF_VER="2.22.0"

SDL2_URL="https://github.com/libsdl-org/SDL/releases/download/release-${SDL2_VER}/SDL2-devel-${SDL2_VER}-mingw.tar.gz"
SDL2_IMAGE_URL="https://github.com/libsdl-org/SDL_image/releases/download/release-${SDL2_IMAGE_VER}/SDL2_image-devel-${SDL2_IMAGE_VER}-mingw.tar.gz"
SDL2_IMAGE_WIN64_URL="https://github.com/libsdl-org/SDL_image/releases/download/release-${SDL2_IMAGE_VER}/SDL2_image-${SDL2_IMAGE_VER}-win32-x64.zip"
SDL2_TTF_URL="https://github.com/libsdl-org/SDL_ttf/releases/download/release-${SDL2_TTF_VER}/SDL2_ttf-devel-${SDL2_TTF_VER}-mingw.tar.gz"

# Pinned SHA-256 checksums of the official upstream libsdl-org release archives
SDL2_SHA256="a7763f9439ea25685b053e9257dac1eac012e5cd0824f1a801b27b1d92ebe321"
SDL2_IMAGE_SHA256="7c0b437c54919ec3899f3edf49f8f260f5f2703451ee32e61da77eccbc04f542"
SDL2_IMAGE_WIN64_SHA256="9c820822739e4f712b8769893c50c13be31b6a33e35d7107ad06bb1b00e794fb"
SDL2_TTF_SHA256="7e3edf46630bbfb1cb8bffd69a5456b037469ed7a20a75232caee0b1752dc65b"

fetch_file() {
    local url="$1"
    local out="$2"
    local expected_sha="$3"
    echo ">> downloading $(basename "${out}")"
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL --retry 3 -o "${out}" "${url}"
    elif command -v wget >/dev/null 2>&1; then
        wget -q -O "${out}" "${url}"
    else
        echo "error: curl or wget is required" >&2
        exit 1
    fi
    if [[ -n "${expected_sha}" ]] && command -v sha256sum >/dev/null 2>&1; then
        echo "${expected_sha}  ${out}" | sha256sum -c --status
    fi
}

TMPDIR_WORK="$(mktemp -d)"
trap 'rm -rf "${TMPDIR_WORK}"' EXIT

fetch_file "${SDL2_URL}"             "${TMPDIR_WORK}/SDL2.tar.gz"             "${SDL2_SHA256}"
fetch_file "${SDL2_IMAGE_URL}"       "${TMPDIR_WORK}/SDL2_image.tar.gz"       "${SDL2_IMAGE_SHA256}"
fetch_file "${SDL2_IMAGE_WIN64_URL}" "${TMPDIR_WORK}/SDL2_image-win64.zip"    "${SDL2_IMAGE_WIN64_SHA256}"
fetch_file "${SDL2_TTF_URL}"         "${TMPDIR_WORK}/SDL2_ttf.tar.gz"         "${SDL2_TTF_SHA256}"

echo ">> extracting x86_64-w64-mingw32 trees into ${PREFIX}"
mkdir -p "${PREFIX}"
tar -xzf "${TMPDIR_WORK}/SDL2.tar.gz"       -C "${TMPDIR_WORK}"
tar -xzf "${TMPDIR_WORK}/SDL2_image.tar.gz" -C "${TMPDIR_WORK}"
tar -xzf "${TMPDIR_WORK}/SDL2_ttf.tar.gz"   -C "${TMPDIR_WORK}"

cp -a "${TMPDIR_WORK}/SDL2-${SDL2_VER}/x86_64-w64-mingw32/."             "${PREFIX}/"
cp -a "${TMPDIR_WORK}/SDL2_image-${SDL2_IMAGE_VER}/x86_64-w64-mingw32/." "${PREFIX}/"
cp -a "${TMPDIR_WORK}/SDL2_ttf-${SDL2_TTF_VER}/x86_64-w64-mingw32/."     "${PREFIX}/"

# Extract optional WebP runtime DLLs from the official SDL2_image win32-x64 release zip
mkdir -p "${TMPDIR_WORK}/img_win64"
if command -v unzip >/dev/null 2>&1; then
    unzip -qo "${TMPDIR_WORK}/SDL2_image-win64.zip" -d "${TMPDIR_WORK}/img_win64"
else
    python3 -m zipfile -e "${TMPDIR_WORK}/SDL2_image-win64.zip" "${TMPDIR_WORK}/img_win64"
fi
for dll in libwebp-7.dll libwebpdemux-2.dll; do
    cp -f "${TMPDIR_WORK}/img_win64/optional/${dll}" "${PREFIX}/bin/${dll}"
done

# Upstream SDL2_ttf MinGW DLL includes ~7 MB of DWARF debug info; strip it if
# a compatible MinGW strip tool is available so the portable bundle stays small (~1.8 MB).
STRIP_BIN=""
if command -v x86_64-w64-mingw32-strip >/dev/null 2>&1; then
    STRIP_BIN="x86_64-w64-mingw32-strip"
elif [[ -n "${MSYSTEM:-}" || "$(uname -s)" == MINGW* || "$(uname -s)" == MSYS* ]] && command -v strip >/dev/null 2>&1; then
    STRIP_BIN="strip"
fi
if [[ -f "${PREFIX}/bin/SDL2_ttf.dll" && -n "${STRIP_BIN}" ]]; then
    echo ">> stripping debug symbols from SDL2_ttf.dll (${STRIP_BIN})"
    "${STRIP_BIN}" --strip-unneeded "${PREFIX}/bin/SDL2_ttf.dll"
fi

# Upstream SDL2 2.30.10 sdl2-config.cmake hardcodes /tmp/tardir/... build paths;
# relocate them to the extracted ${prefix} so CMake finds headers and libraries.
SDL2_CMAKE="${PREFIX}/lib/cmake/SDL2/sdl2-config.cmake"
if [[ -f "${SDL2_CMAKE}" ]]; then
    sed -i -E \
        -e 's|^set\(exec_prefix ".*"\)|set(exec_prefix "${prefix}")|' \
        -e 's|^set\(bindir ".*"\)|set(bindir "${prefix}/bin")|' \
        -e 's|^set\(libdir ".*"\)|set(libdir "${prefix}/lib")|' \
        -e 's|^set\(includedir ".*"\)|set(includedir "${prefix}/include")|' \
        "${SDL2_CMAKE}"
fi

echo ">> ready: ${PREFIX}"
ls -lh "${PREFIX}/bin/"*.dll
