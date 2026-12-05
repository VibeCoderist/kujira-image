#!/usr/bin/env bash
# Builds the Windows installer (dist/KujiraImage-setup.exe) with the vendored gsetup.
#
#   ./packaging/package-windows-installer.sh [build-dir]
#
# On Linux the packager runs under Wine; Wine's Cabinet API is missing, so the local
# installer stores its payload uncompressed (still perfectly valid). The CI artifact is
# built natively on Windows and uses MSZIP compression.
#
# The per-user installer needs no administrator rights. It also supports silent install:
#   KujiraImage-setup.exe /S /DIR="D:\Apps\Kujira Image" /NOLAUNCH /NODESKTOP
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-${ROOT}/build-win64}"
APP_DIR="${ROOT}/dist/KujiraImage-win64"
OUT_FILE="${ROOT}/dist/KujiraImage-setup.exe"
TOOLS="${ROOT}/.cache/gsetup"
VERSION="$(sed -n 's/^project(kujira VERSION \([0-9][0-9.]*\).*/\1/p' "${ROOT}/CMakeLists.txt" | head -1)"
VERSION="${VERSION:-0.3.0}"

if [[ ! -f "${APP_DIR}/kujira.exe" ]]; then
    echo ">> portable package missing, building it first"
    "${ROOT}/packaging/package-windows.sh" "${BUILD_DIR}" >/dev/null
fi
if [[ ! -f "${APP_DIR}/kujira.exe" ]]; then
    echo "error: ${APP_DIR}/kujira.exe not found" >&2
    exit 1
fi

PACK_ARGS=(
    --name "Kujira Image"
    --version "${VERSION}"
    --publisher "Kujira Image contributors"
    --id "KujiraImage"
    --dirname "Kujira Image"
    --launch kujira.exe
    --icon kujira.exe
    --desktop
)

mkdir -p "${ROOT}/dist"

case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        echo ">> building gsetup tools (native)"
        "${ROOT}/packaging/gsetup/build-gsetup.sh" "${TOOLS}"
        echo ">> packaging installer"
        "${TOOLS}/gsetup-pack.exe" \
            --folder "$(cygpath -w "${APP_DIR}")" \
            --output "$(cygpath -w "${OUT_FILE}")" \
            "${PACK_ARGS[@]}"
        ;;
    *)
        WINE_BIN=""
        for candidate in "$(command -v wine64 2>/dev/null || true)" \
                         /usr/lib/wine/wine64 \
                         "$(command -v wine 2>/dev/null || true)"; do
            if [[ -n "${candidate}" && -x "${candidate}" ]]; then WINE_BIN="${candidate}"; break; fi
        done
        if [[ -z "${WINE_BIN}" ]]; then
            echo "warning: Wine not found; skipping Windows installer" >&2
            exit 0
        fi
        echo ">> building gsetup tools (manifest-less, for Wine)"
        "${ROOT}/packaging/gsetup/build-gsetup.sh" "${TOOLS}" --no-manifest

        export WINEPREFIX="${WINEPREFIX:-${HOME}/.wine}"
        # Wine 9's PE DLLs need zlib1.dll from its x86_64-windows directory.
        WINE_DLL_DIR=""
        for d in /usr/lib/x86_64-linux-gnu/wine/x86_64-windows \
                 /usr/lib64/wine/x86_64-windows \
                 /usr/lib/wine/x86_64-windows; do
            if [[ -f "${d}/kernel32.dll" ]]; then WINE_DLL_DIR="${d}"; break; fi
        done
        if [[ -z "${WINE_DLL_DIR}" ]]; then
            WINE_DLL_DIR="$(find /usr/lib /usr/lib64 -maxdepth 6 -type f \
                -path '*x86_64-windows/kernel32.dll' 2>/dev/null | head -1 | xargs -r dirname || true)"
        fi
        if [[ -n "${WINE_DLL_DIR}" ]]; then
            export WINEPATH="Z:${WINE_DLL_DIR//\//\\}"
        fi

        echo ">> packaging installer (Wine, uncompressed payload)"
        WIN_APP_DIR="$("${WINE_BIN}" winepath -w "${APP_DIR}" 2>/dev/null || echo "Z:${APP_DIR//\//\\}")"
        WIN_OUT_FILE="$("${WINE_BIN}" winepath -w "${OUT_FILE}" 2>/dev/null || echo "Z:${OUT_FILE//\//\\}")"
        "${WINE_BIN}" "${TOOLS}/gsetup-pack.exe" \
            --folder "${WIN_APP_DIR}" \
            --output "${WIN_OUT_FILE}" \
            --no-compress \
            "${PACK_ARGS[@]}"
        ;;
esac

if [[ ! -f "${OUT_FILE}" ]]; then
    echo "error: installer was not produced" >&2
    exit 1
fi
echo "OK: ${OUT_FILE} ($(du -h "${OUT_FILE}" | cut -f1))"
