# Small compiler package for the launcher

The launcher builds the game on the player's PC. Instead of the whole w64devkit (414 MB unpacked) it downloads
`redux-toolchain-<n>.7z` from this folder, at the git tag of the release it installs (else from main): the same
w64devkit cut down to what the game's build uses (about 160 MB unpacked, 22 MB to download). It is left out of the
release zips (`.gitattributes`). If a build with it ever fails, the launcher fetches the
full w64devkit and builds again, and keeps using the full one on that PC.

- `make_toolchain.py` makes the package from `w64devkit-x64-2.12.0.7z.exe`. It traces the Windows headers the game
  includes (needs llvm-mingw's clang) and keeps those, the libraries the game links, gcc/g++/as/ld/make and the shell.
- `check_toolchain.sh` checks a package against the current source without a ROM: every source file preprocessed,
  C and C++ compiled, and a program linked against every library the game uses. The CI runs it on Windows.

A new package: make it as `redux-toolchain-<n+1>.7z` in this folder, delete the old one, and change `SLIM_TAG` and
`SLIM_PATH` in `tools/launcher/src/jobs.c` and the file name in `.github/workflows/build.yml`.
