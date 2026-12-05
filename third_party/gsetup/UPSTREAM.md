# gsetup (vendored)

[gsetup](https://github.com/steveriemannx/GenesisSetup) is a tiny MIT-licensed Windows
installer builder written in plain C with the Win32 API. Kujira Image uses it to produce
`KujiraImage-setup.exe`.

- Upstream commit: `62ae2860229260bd5cff0485521ce0f64f3ad503` (2026-11-27)
- Vendored files: `src/` and `LICENSE` (upstream `README.md` is worth reading for the
  installer options and file format: https://github.com/steveriemannx/GenesisSetup#readme)
- License: MIT (see `LICENSE` here), documented in `THIRD_PARTY_LICENSES.md`

## Local modifications

Three small patches, all in the name of making the installer work under Wine while
keeping it native on Windows:

1. **`src/compress.c`, `src/gsetup.h`, `src/stub.c` — miniz instead of Cabinet.dll.**
   Upstream compresses blocks with the Windows Compression API. Wine 9 exposes
   `Cabinet.dll!CreateCompressor` as an unimplemented stub that *aborts the process*
   instead of returning an error, so an MSZIP installer cannot even start under Wine.
   Blocks are now zlib-deflated with the miniz library already vendored in this repo
   (`GSU_ALGO_DEFLATE`), and the stub accepts that block type. Windows and Wine both
   decompress them with the code compiled into the installer, so no system codec is
   needed at all. `packaging/gsetup/build-gsetup.sh` compiles miniz into both tools.
2. **`src/app.manifest` — no Common-Controls 6 dependency.** Wine 9 cannot resolve the
   `Microsoft.Windows.Common-Controls` side-by-side assembly and refuses to load the
   executable. The DPI, trust and compatibility sections are kept; the wizard uses the
   classic Win32 control style (no visual styles).
3. **`src/packager.c`** — help/output text now says deflate. `--algo mszip|xpress` is
   still accepted as an alias for “compress”.

`packaging/gsetup/build-gsetup.sh` builds with MinGW-w64 (`-municode` is needed because
the sources use `wWinMain`/`wmain`).
