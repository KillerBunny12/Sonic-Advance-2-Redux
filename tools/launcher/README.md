# Redux Launcher

Installer and launcher for Sonic Advance 2 Redux (C + SDL2, one exe).

- Extracts the assets from the player's own ROM (`../redux_extract`), downloads the
  release source from GitHub, compiles it with w64devkit and keeps it updated.
- `res/` holds the embedded files: fonts (OFL, see `res/OFL.txt`), logo, Shadow sprite,
  music (`intro.ogg`, `loop.ogg`) and the background video (`background.mp4`).
- `build.sh` cross-compiles `Redux Launcher.exe` with llvm-mingw and a static SDL2.
- `Redux Launcher.exe --dev` builds from `redux_src_test.zip` next to the exe instead of GitHub.

Third-party code in `third/`: LZMA SDK (public domain), stb_truetype / stb_image /
stb_vorbis (public domain / MIT), nanosvg (zlib), sinfl (zlib/public domain).

Updating the launcher: attach the new exe to a GitHub release with its version in the file name,
e.g. `Redux.Launcher.1.1.0.exe`, and bump `LAUNCHER_VERSION` in `src/launcher.c` to match. A launcher that
finds a newer one on startup downloads it, swaps itself out and restarts.
