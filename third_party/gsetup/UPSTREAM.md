# gsetup (vendored)

[gsetup](https://github.com/steveriemannx/GenesisSetup) is a tiny MIT-licensed Windows
installer builder written in plain C with the Win32 API. Kujira Image uses it to produce
`KujiraImage-setup.exe`.

- Upstream commit: `62ae2860229260bd5cff0485521ce0f64f3ad503` (2026-11-27)
- Vendored files: `src/` and `LICENSE` (upstream `README.md` is worth reading for the
  installer options and file format: https://github.com/steveriemannx/GenesisSetup#readme)
- License: MIT (see `LICENSE` here), documented in `THIRD_PARTY_LICENSES.md`

## Local modifications

None to the C sources. `packaging/gsetup/build-gsetup.sh` builds it with MinGW-w64
(`-municode` is needed because the sources use `wWinMain`/`wmain`) and can optionally
generate a **manifest-less** stub, because Wine cannot resolve the Common-Controls 6
side-by-side assembly that `src/app.manifest` requests. The released installer uses the
normal manifest (built natively on Windows), so the wizard keeps its modern look.
