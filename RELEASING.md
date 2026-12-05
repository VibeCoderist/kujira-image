# Releasing Kujira Image

The release workflow (`.github/workflows/release.yml`) builds and attaches every download
when a `v*` tag is pushed. This file lists the small manual steps around it.

## 1. Bump the version

Update these together so the website, snap and build metadata agree:

- `CMakeLists.txt` → `project(kujira VERSION x.y.z ...)`
- `snap/snapcraft.yaml` → `version: 'x.y.z'`
- `README.md` → download table (`kujira-image_x.y.z_amd64.snap`) and footer version
- `docs/index.html` → eyebrow, snap link name, footer version
- `src/main.cpp` → `--help` banner version

## 2. Check before tagging

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./packaging/package-linux.sh build                   # optional local smoke test
./packaging/package-windows.sh build-win64           # portable zip
./packaging/package-windows-installer.sh build-win64 # .exe installer (Wine locally)
```

The repository must stay free of `pics/`, `dist/`, `build*/`, `third_party/win64-deps/`
and personal screenshots — all git-ignored. Tests generate their own synthetic fixtures.

## 3. Tag and push

```bash
git tag -a v0.3.0 -m "Kujira Image v0.3.0 beta"
git push origin main
git push origin v0.3.0
```

The tag starts the release workflow:

| Artifact | Built on |
|---|---|
| `KujiraImage-setup.exe` | `windows-latest` (gsetup, per-user installer) |
| `KujiraImage-win64.zip` | `windows-latest` (MSYS2 / MinGW-w64) |
| `KujiraImage-linux-x86_64.zip` | `ubuntu-22.04` (bundled SDL2 runtime) |
| `KujiraImage-linux-x86_64.tar.gz` | `ubuntu-22.04` (bundled SDL2 runtime) |
| `kujira-image_0.3.0_amd64.snap` | `ubuntu-24.04` (snapcraft, base core24) |
| `SHA256SUMS.txt` | checksums of the above |

The Windows job also silently installs and uninstalls the freshly built `.exe` as a smoke test.

Watch progress under **Actions → Release**. If a job fails, fix it and re-run the job;
to retry after changing code, delete and re-push the tag:

```bash
git tag -d v0.3.0 && git push origin :refs/tags/v0.3.0
git tag -a v0.3.0 -m "Kujira Image v0.3.0 beta" && git push origin v0.3.0
```

## 4. Snap Store (optional)

The release attaches an unsigned `.snap` that users can install with
`snap install --dangerous`. To publish it properly you need a Snap Store account and
manual review, because the snap uses classic confinement (needed to open any photo
folder, SD card and camera mount):

```bash
sudo snap install snapcraft --classic
snapcraft login
snapcraft pack
snapcraft upload --release=beta kujira-image_0.3.0_amd64.snap
```

## 5. GitHub Pages (one-time setup)

**Settings → Pages → Build and deployment → Source: Deploy from a branch →
Branch: `main`, folder: `/docs` → Save.**

The site is then available at `https://vibecoderist.github.io/kujira-image/`.
There are no CDNs, trackers or cookies; everything is plain HTML/CSS with a tiny
theme-toggle script.

## 6. After the release

- Open the release page and check that all four assets are listed.
- Click the website download buttons; they point at
  `.../releases/latest/download/<asset>` and should start immediately.
- Update `docs/img/*.jpg` if the UI changed, then commit the new screenshots.
