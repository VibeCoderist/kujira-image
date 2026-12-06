#!/usr/bin/env bash
# Packages a Linux build into dist/KujiraImage-linux-x86_64.tar.gz.
#
#   ./packaging/package-linux.sh [build-dir] [--no-bundle]
#
# By default the archive is made self-contained with linuxdeploy: it bundles the SDL2
# runtime libraries next to the executable (set LINUXDEPLOY=/path/to/linuxdeploy to
# reuse a downloaded copy, otherwise it is fetched into .cache/). Use --no-bundle to
# ship just the binary and rely on system SDL2 packages instead.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${ROOT}/build"
BUNDLE=1
for arg in "$@"; do
    case "$arg" in
        --no-bundle) BUNDLE=0 ;;
        -*) echo "unknown option: $arg" >&2; exit 1 ;;
        *) BUILD_DIR="$arg" ;;
    esac
done

NAME="KujiraImage-linux-x86_64"
DIST="${ROOT}/dist"
STAGE="${DIST}/.${NAME}.appdir"

if [[ ! -x "${BUILD_DIR}/kujira" ]]; then
    echo "error: ${BUILD_DIR}/kujira not found (build first)" >&2
    exit 1
fi

echo ">> staging ${NAME}"
rm -rf "${STAGE}"
mkdir -p "${STAGE}/usr/bin" "${STAGE}/usr/share/applications" \
         "${STAGE}/usr/share/icons/hicolor/256x256/apps"

# Lay out runtime files next to the executable so lang/ and fonts/ are found.
cmake --install "${BUILD_DIR}" --prefix "${STAGE}/usr" >/dev/null
if [[ -f "${STAGE}/usr/kujira" ]]; then
    mv "${STAGE}/usr/kujira" "${STAGE}/usr/bin/kujira"
fi
mkdir -p "${STAGE}/usr/bin"
for d in lang fonts; do
    if [[ -d "${STAGE}/usr/${d}" ]]; then mv "${STAGE}/usr/${d}" "${STAGE}/usr/bin/${d}"; fi
done
for f in LICENSE THIRD_PARTY_LICENSES.md README.md; do
    if [[ -f "${STAGE}/usr/${f}" ]]; then mv "${STAGE}/usr/${f}" "${STAGE}/${f}"; fi
done
if [[ -d "${STAGE}/usr/LICENSES" ]]; then mv "${STAGE}/usr/LICENSES" "${STAGE}/LICENSES"; fi

cp "${ROOT}/assets/linux/kujira.png" "${STAGE}/usr/share/icons/hicolor/256x256/apps/kujira.png"
cat > "${STAGE}/usr/share/applications/kujira.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Kujira Image
GenericName=Photo Gallery & Comic Reader
Comment=A calm, offline photo gallery, comic reader and photo studio
Exec=kujira %F
Icon=kujira
Terminal=false
Categories=Graphics;Viewer;Photography;
MimeType=image/jpeg;image/png;image/webp;image/gif;image/bmp;application/vnd.comicbook+zip;application/x-cbz;application/zip;
Keywords=photos;gallery;comic;cbz;editor;
EOF

if [[ "${BUNDLE}" -eq 1 ]]; then
    LD_VER="1-alpha-20251107-1"
    LD_URL="https://github.com/linuxdeploy/linuxdeploy/releases/download/${LD_VER}/linuxdeploy-x86_64.AppImage"
    LD_SHA256="c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d"
    LD_BIN="${LINUXDEPLOY:-${ROOT}/.cache/linuxdeploy-x86_64.AppImage}"
    if [[ ! -x "${LD_BIN}" ]]; then
        echo ">> downloading linuxdeploy (${LD_VER})"
        mkdir -p "$(dirname "${LD_BIN}")"
        curl -fsSL -o "${LD_BIN}.tmp" "${LD_URL}"
        mv -f "${LD_BIN}.tmp" "${LD_BIN}"
        chmod +x "${LD_BIN}"
    fi
    if [[ -z "${LINUXDEPLOY:-}" ]]; then
        ACTUAL_SHA="$(sha256sum "${LD_BIN}" | awk '{print $1}')"
        if [[ "${ACTUAL_SHA}" != "${LD_SHA256}" ]]; then
            echo "error: linuxdeploy SHA-256 mismatch!" >&2
            echo "  expected: ${LD_SHA256}" >&2
            echo "  actual:   ${ACTUAL_SHA}" >&2
            rm -f "${LD_BIN}"
            exit 1
        fi
    fi
    echo ">> bundling runtime libraries with linuxdeploy"
    # --appimage-extract-and-run avoids needing FUSE (containers/CI).
    "${LD_BIN}" --appimage-extract-and-run --appdir "${STAGE}" \
        -e "${STAGE}/usr/bin/kujira" \
        -d "${STAGE}/usr/share/applications/kujira.desktop" \
        -i "${STAGE}/usr/share/icons/hicolor/256x256/apps/kujira.png" \
        >/dev/null
    # Remove AppImage-only root symlinks so .zip dereferencing never duplicates the ELF binary
    # (a copied root ELF breaks $ORIGIN/../lib RUNPATH and SDL_GetBasePath() lang/ discovery!).
    rm -f "${STAGE}/AppRun" "${STAGE}/kujira.desktop" "${STAGE}/kujira.png"
fi

# Always use a tiny launcher wrapper at archive root so both .tar.gz and .zip invoke
# usr/bin/kujira directly (preserving $ORIGIN/../lib RUNPATH and usr/bin/{lang,fonts}).
cat > "${STAGE}/kujira" <<'EOF'
#!/bin/sh
HERE=$(dirname "$(readlink -f "$0")")
exec "$HERE/usr/bin/kujira" "$@"
EOF
chmod +x "${STAGE}/kujira"

cat > "${STAGE}/install-desktop.sh" <<'EOF'
#!/bin/sh
# Adds Kujira Image to the application menu for the current user (no root needed).
set -e
HERE=$(dirname "$(readlink -f "$0")")
APPS="$HOME/.local/share/applications"
ICONS="$HOME/.local/share/icons/hicolor/256x256/apps"
mkdir -p "$APPS" "$ICONS"
cp "$HERE/usr/share/icons/hicolor/256x256/apps/kujira.png" "$ICONS/kujira.png"
sed "s|^Exec=kujira|Exec=\"$HERE/kujira\"|" "$HERE/usr/share/applications/kujira.desktop" > "$APPS/kujira.desktop"
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database "$APPS" || true
echo "Installed. Kujira Image should now appear in your application menu."
EOF
chmod +x "${STAGE}/install-desktop.sh"

echo ">> creating tarball"
mkdir -p "${DIST}"
rm -rf "${DIST:?}/${NAME}"
mv "${STAGE}" "${DIST}/${NAME}"
tar -C "${DIST}" -czf "${DIST}/${NAME}.tar.gz" "${NAME}"
echo "OK: ${DIST}/${NAME}.tar.gz ($(du -h "${DIST}/${NAME}.tar.gz" | cut -f1))"

# A .zip is friendlier for users who extract with a file manager; symlinks are
# dereferenced so every extractor produces a working folder.
if command -v zip >/dev/null 2>&1; then
    rm -f "${DIST}/${NAME}.zip"
    (cd "${DIST}" && zip -qr -9 "${NAME}.zip" "${NAME}")
    echo "OK: ${DIST}/${NAME}.zip ($(du -h "${DIST}/${NAME}.zip" | cut -f1))"
else
    echo "warning: zip not installed; skipping ${NAME}.zip" >&2
fi
