#!/usr/bin/env bash
# Packages a Windows build into dist/KujiraImage-win64.zip.
#
#   ./packaging/package-windows.sh [build-dir]
#
# Works for native MSVC/vcpkg builds (CMake install collects the runtime DLLs) as well
# as MinGW cross-builds from Linux (DLLs are taken from the build dir / win64-deps prefix).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-${ROOT}/build-win64}"
NAME="KujiraImage-win64"
DIST="${ROOT}/dist"
STAGE="${DIST}/.${NAME}.stage"

if [[ ! -f "${BUILD_DIR}/kujira.exe" ]]; then
    echo "error: ${BUILD_DIR}/kujira.exe not found (build first)" >&2
    exit 1
fi

echo ">> staging ${NAME}"
rm -rf "${STAGE}"
mkdir -p "${STAGE}"

# Executable, language files, fonts and license documents.
cmake --install "${BUILD_DIR}" --prefix "${STAGE}" >/dev/null

# Overlay any runtime DLLs that CMake did not copy itself (MinGW builds).
# Then walk the PE import table so no transitive DLL is left behind.
OBJDUMP_BIN="${OBJDUMP:-}"
if [[ -z "${OBJDUMP_BIN}" ]]; then
    for candidate in x86_64-w64-mingw32-objdump objdump; do
        if command -v "${candidate}" >/dev/null 2>&1; then OBJDUMP_BIN="${candidate}"; break; fi
    done
fi

DLL_DIRS=("${BUILD_DIR}" "${ROOT}/third_party/win64-deps/prefix/bin")
[[ -n "${WIN_DLL_DIR:-}" ]] && DLL_DIRS+=("${WIN_DLL_DIR}")
[[ -n "${MINGW_PREFIX:-}" && -d "${MINGW_PREFIX}/bin" ]] && DLL_DIRS+=("${MINGW_PREFIX}/bin")
[[ -d /ucrt64/bin ]] && DLL_DIRS+=("/ucrt64/bin")
[[ -d /mingw64/bin ]] && DLL_DIRS+=("/mingw64/bin")

if [[ -n "${OBJDUMP_BIN}" ]]; then
    declare -A seen=()
    queue=("${STAGE}/kujira.exe")
    while [[ ${#queue[@]} -gt 0 ]]; do
        current="${queue[0]}"
        queue=("${queue[@]:1}")
        while IFS= read -r dep; do
            [[ -z "${dep}" || -n "${seen[${dep}]:-}" ]] && continue
            seen["${dep}"]=1
            for dir in "${DLL_DIRS[@]}"; do
                if [[ -f "${dir}/${dep}" ]]; then
                    cp -f "${dir}/${dep}" "${STAGE}/"
                    queue+=("${STAGE}/${dep}")
                    break
                fi
            done
        done < <("${OBJDUMP_BIN}" -p "${current}" 2>/dev/null | awk '/DLL Name:/ {print $3}')
    done
fi

# SDL2_image loads its WebP/TIFF codecs dynamically at runtime, so they never show up
# in the PE import table. Copy them explicitly when the dependency prefix provides them.
for dir in "${DLL_DIRS[@]}"; do
    for dll in "${dir}"/libwebp*.dll "${dir}"/libtiff*.dll; do
        [[ -f "${dll}" ]] && cp -f "${dll}" "${STAGE}/"
    done
done

# The official SDL2 MinGW DLLs ship unstripped (SDL2_ttf is ~68 MB). Stripping is
# purely symbol removal and brings it back to ~1.8 MB.
STRIP_BIN="${STRIP:-}"
if [[ -z "${STRIP_BIN}" ]]; then
    for candidate in x86_64-w64-mingw32-strip strip; do
        if command -v "${candidate}" >/dev/null 2>&1; then STRIP_BIN="${candidate}"; break; fi
    done
fi
if [[ -n "${STRIP_BIN}" ]]; then
    for dll in "${STAGE}"/*.dll; do
        [[ -f "${dll}" ]] && "${STRIP_BIN}" --strip-unneeded "${dll}" 2>/dev/null || true
    done
fi

mkdir -p "${STAGE}/lang" "${STAGE}/fonts"
cp -f "${ROOT}"/assets/lang/*.lang "${STAGE}/lang/"
cp -f "${ROOT}"/assets/fonts/*.ttf "${STAGE}/fonts/"
cp -f "${ROOT}/LICENSE" "${ROOT}/THIRD_PARTY_LICENSES.md" "${ROOT}/README.md" "${STAGE}/"
cp -rf "${ROOT}/LICENSES" "${STAGE}/"
cat > "${STAGE}/README-portable.txt" <<'EOF'
Kujira Image (portable, 64-bit Windows)

1. Keep kujira.exe, the *.dll files, lang\ and fonts\ together in this folder.
2. Run kujira.exe. No installer or administrator rights required.
3. Open a folder from the menu, or drop a folder / .cbz file onto kujira.exe.

Windows may show a SmartScreen warning because the build is not code-signed yet.
Choose "More info" -> "Run anyway" if you trust the download source.

License: MIT (see LICENSE). Third-party notices: THIRD_PARTY_LICENSES.md.
EOF

echo ">> creating zip"
mkdir -p "${DIST}"
rm -rf "${DIST:?}/${NAME}"
mv "${STAGE}" "${DIST}/${NAME}"
(cd "${DIST}" && zip -qr -9 "${NAME}.zip" "${NAME}")

echo "OK: ${DIST}/${NAME}.zip ($(du -h "${DIST}/${NAME}.zip" | cut -f1))"
