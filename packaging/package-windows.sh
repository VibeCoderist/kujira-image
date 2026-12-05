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

# Overlay any runtime DLLs that CMake did not copy itself (MinGW cross-builds).
shopt -s nullglob
dlls=("${BUILD_DIR}"/*.dll)
dlls+=("${ROOT}/third_party/win64-deps/prefix/bin"/*.dll)
for dll in "${dlls[@]}"; do
    [[ -f "${dll}" ]] && cp -f "${dll}" "${STAGE}/"
done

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
